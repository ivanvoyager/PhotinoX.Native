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

bool InvokeQueue::Push(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept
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
        if (!application_.IsRunning() || application_.IsShuttingDown())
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
        iterator->release(iterator->state);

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
        pendingInvoke.release(pendingInvoke.state);
}
