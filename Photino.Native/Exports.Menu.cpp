#include "Photino.Export.h"
#include "Photino.Menu.h"

#if defined(__APPLE__)
#include "Photino.Application.Mac.Menu.h"
#endif

using namespace PhotinoX::Native;

namespace
{
#if !defined(__APPLE__)
    // macOS stores the subscription in the menu module, which is the consumer. On Windows
    // and Linux the menu does not exist yet (stages 3 and 6), so the pointer is kept here
    // and nothing calls it: the export has to exist on every platform, otherwise the
    // managed side fails while loading the library with EntryPointNotFoundException.
    [[maybe_unused]] PhotinoMenuItemInvokedCallback MenuItemInvokedCallbackStorage = nullptr;
    [[maybe_unused]] void* MenuItemInvokedCallbackStateStorage = nullptr;
#endif
}

extern "C"
{
    PHOTINO_EXPORT bool PhotinoApplication_SetMainMenu(const PhotinoMenuItemInitParams* items, int32_t count)
    {
#if defined(__APPLE__)
        return SetApplicationMenu(items, count);
#else
        (void)items;
        (void)count;

        return false;
#endif
    }

    PHOTINO_EXPORT bool PhotinoWindow_SetMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
    {
#if defined(__APPLE__)
        return SetWindowMenu(window, items, count);
#else
        (void)window;
        (void)items;
        (void)count;

        return false;
#endif
    }

    PHOTINO_EXPORT void PhotinoApplication_SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
    {
#if defined(__APPLE__)
        SetMenuItemInvokedCallback(callback, state);
#else
        MenuItemInvokedCallbackStorage = callback;
        MenuItemInvokedCallbackStateStorage = state;
#endif
    }
}
