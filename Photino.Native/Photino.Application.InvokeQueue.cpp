#include "Photino.Application.InvokeQueue.h"
#include "Photino.Application.h"

#include <cassert>

using namespace PhotinoX::Native;

InvokeQueue::InvokeQueue(PhotinoApplication& application) noexcept
    : application_(application)
{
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
    assert(application_.CheckAccess());

    if (!application_.CheckAccess())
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
