#include "Photino.Application.WindowCollection.h"
#include "Photino.Application.h"
#include "Photino.Memory.h"
#include "Photino.h"

#include <algorithm>
#include <cassert>

using namespace PhotinoX::Native;

namespace
{
    // Before the loop starts there is no dispatcher thread and the list belongs to the caller,
    // which is why a window shown before Run() can also be closed before Run(). Inside the loop
    // the list belongs to the dispatcher thread.
    bool CanAccessList(const PhotinoApplication& application) noexcept
    {
        return PhotinoApplication::CheckAccess() || !application.IsRunning();
    }
}

WindowCollection::WindowCollection(PhotinoApplication& application) noexcept
    : application_(application)
{
}

bool WindowCollection::Register(Photino* photino)
{
    assert(CanAccessList(application_));
    assert(photino);
    if (!photino)
        return false;

    const auto iterator = std::find(items_.begin(), items_.end(), photino);
    assert(iterator == items_.end());

    if (iterator != items_.end())
        return true;

    items_.push_back(photino);

    void* newItem = photino->CallbackState();

    return application_.InvokeWindowCollectionChanged(NotifyCollectionChangedAction::Add, &newItem, 1, nullptr, 0);
}

void WindowCollection::Unregister(Photino* photino) noexcept
{
    assert(CanAccessList(application_));
    assert(photino);
    if (!photino)
        return;

    const auto iterator = std::find(items_.begin(), items_.end(), photino);
    assert(iterator != items_.end());

    if (iterator == items_.end())
        return;

    void* oldItem = photino->CallbackState();

    items_.erase(iterator);

    application_.InvokeWindowCollectionChanged(NotifyCollectionChangedAction::Remove, nullptr, 0, &oldItem, 1);

    // CompleteShutdown belongs to a running loop: after Run() returned the application is
    // stopped, and a window created and closed afterwards must simply leave the list.
    // isShuttingDown_ stays true until the next Run(), so the flag alone is not enough here.
    if (application_.IsInMainLoop() && application_.IsShuttingDown() && items_.empty())
        application_.CompleteShutdown();
}

void WindowCollection::CloseAll() noexcept
{
    assert(PhotinoApplication::CheckAccess());

    const auto items = items_;

    for (auto iterator = items.rbegin(); iterator != items.rend(); ++iterator)
    {
        if (*iterator)
            (*iterator)->Close();
    }
}

bool WindowCollection::Get(void** states, int* count) const
{
    const bool hasAccess = CanAccessList(application_);

    assert(hasAccess);
    assert(states);
    assert(count);

    if (!states || !count || !hasAccess)
        return false;

    *states = nullptr;
    *count = 0;

    const auto windowCount = items_.size();

    if (windowCount == 0)
        return true;

    const auto size = windowCount * sizeof(void*);

    auto values = static_cast<void**>(AllocateMemory(static_cast<int>(size)));

    if (!values)
        return false;

    for (std::size_t i = 0; i < windowCount; ++i)
        values[i] = items_[i]->CallbackState();

    *states = values;
    *count = static_cast<int>(windowCount);

    return true;
}
