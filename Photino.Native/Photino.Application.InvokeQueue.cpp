#include "Photino.Application.InvokeQueue.h"
#include "Photino.Application.h"

#include <cassert>
#include <condition_variable>

using namespace PhotinoX::Native;

namespace
{
    struct SyncInvokeRecord final
    {
        InvokeStateCallback callback = nullptr;
        void* state = nullptr;
        std::mutex mutex;
        std::condition_variable completionNotifier;
        bool completed = false;
        bool canceled = false;
    };

    // The waiter keeps the record on its stack and only returns after this thread
    // releases the mutex, so signalling must be the last access to the record
    // (see tryphotino/photino.Native#186).
    void RunSyncInvoke(void* data)
    {
        auto record = static_cast<SyncInvokeRecord*>(data);
        assert(record);

        record->callback(record->state);

        {
            std::scoped_lock guard(record->mutex);
            record->completed = true;
            record->completionNotifier.notify_one();
        }
    }

    void ReleaseSyncInvoke(void* data)
    {
        auto record = static_cast<SyncInvokeRecord*>(data);
        assert(record);

        {
            std::scoped_lock guard(record->mutex);
            record->canceled = true;
            record->completed = true;
            record->completionNotifier.notify_one();
        }
    }
} // namespace

InvokeQueue::InvokeQueue(PhotinoApplication& application) noexcept
    : application_(application)
{
}

bool InvokeQueue::Invoke(InvokeStateCallback callback, void* state)
{
    assert(callback);

    if (!callback || application_.IsShuttingDown())
        return false;

    if (PhotinoApplication::CheckAccess())
    {
        callback(state);
        return true;
    }

    // An accepted entry gets exactly one of RunSyncInvoke/ReleaseSyncInvoke. The mutex is
    // locked before enqueueing, and the wait does not return until the dispatcher has completed
    // its last access to this stack-owned record (see tryphotino/photino.Native#186).
    SyncInvokeRecord record{callback, state};
    std::unique_lock lock(record.mutex);

    if (!application_.BeginInvoke(RunSyncInvoke, ReleaseSyncInvoke, &record))
        return false;

    record.completionNotifier.wait(lock, [&record]
    {
        return record.completed;
    });

    return !record.canceled;
}

bool InvokeQueue::InvokePrepared(const std::uint64_t runGeneration, InvokeStateCallback callback, void* state)
{
    assert(callback);

    if (!callback || runGeneration == 0)
        return false;

    // Background path only: PhotinoApplication::InvokePrepared() handles dispatcher-thread
    // inline delivery after validating the generation, so this path must not execute inline.
    // BeginInvokePrepared() validates the generation and shutdown state and queues the entry
    // atomically under the application lifecycle lock, and shutdown or abort releases the
    // waiting record through ReleaseSyncInvoke().
    SyncInvokeRecord record{callback, state};
    std::unique_lock lock(record.mutex);

    if (!application_.BeginInvokePrepared(runGeneration, RunSyncInvoke, ReleaseSyncInvoke, &record))
        return false;

    record.completionNotifier.wait(lock, [&record]
    {
        return record.completed;
    });

    return !record.canceled;
}

bool InvokeQueue::Push(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept
{
    return PushCore(callback, release, state, true);
}

bool InvokeQueue::PushPrepared(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept
{
    return PushCore(callback, release, state, false);
}

bool InvokeQueue::PushCore(InvokeStateCallback callback, ReleaseStateCallback release, void* state, const bool requireRunning) noexcept
{
    assert(callback);
    assert(release);

    if (!callback || !release)
        return false;

    try
    {
        std::scoped_lock lock(mutex_);

        // Checked under the lock as well: the application can stop between the caller's check
        // and the enqueue, and an entry accepted after that would never be invoked or released.
        // The prepared path validates the current run/generation under lifecycleMutex_ before
        // calling in; Invalidating that generation and ReleaseAll are serialized with that lock.
        if (requireRunning && (!application_.IsRunning() || application_.IsShuttingDown()))
            return false;

        items_.push_back({callback, release, state});
    }
    catch (...)
    {
        return false;
    }

    return true;
}

bool InvokeQueue::HasPending() const noexcept
{
    std::scoped_lock lock(mutex_);
    return !items_.empty();
}

#ifndef NDEBUG
std::size_t InvokeQueue::PendingCount() const noexcept
{
    std::scoped_lock lock(mutex_);
    return items_.size();
}
#endif

bool InvokeQueue::Process() noexcept
{
    assert(PhotinoApplication::CheckAccess());

    if (!PhotinoApplication::CheckAccess())
        return false;

    std::deque<PendingInvoke> pendingInvokes;

    {
        std::scoped_lock lock(mutex_);
        pendingInvokes.swap(items_);
    }

    auto iterator = pendingInvokes.begin();

    for (; iterator != pendingInvokes.end(); ++iterator)
    {
        if (application_.IsShuttingDown())
            break;

        iterator->callback(iterator->state);
    }

    for (; iterator != pendingInvokes.end(); ++iterator)
    {
        try
        {
            iterator->release(iterator->state);
        }
        catch (...)
        {
            // Release callbacks must not escape a noexcept cleanup path or leave the
            // application lifecycle stuck in a cleanup state.
        }
    }

    return true;
}

void InvokeQueue::ReleaseAll() noexcept
{
    std::deque<PendingInvoke> pendingInvokes;

    {
        std::scoped_lock lock(mutex_);
        pendingInvokes.swap(items_);
    }

    for (const auto& pendingInvoke : pendingInvokes)
    {
        try
        {
            pendingInvoke.release(pendingInvoke.state);
        }
        catch (...)
        {
            // Release callbacks must not escape a noexcept cleanup path or leave the
            // application lifecycle stuck in a cleanup state.
        }
    }
}
