#include "Photino.Export.h"
#include "Photino.Application.h"
#include "Photino.Menu.h"

#ifdef __APPLE__
#include "Photino.Application.Mac.Menu.h"
#elif defined(_WIN32)
#include "Photino.Windows.Menu.h"
#elif defined(__linux__)
#include "Photino.Linux.Menu.h"
#endif

// Platforms without a menu backend still export the functions: the managed side resolves them
// while loading the library and fails with EntryPointNotFoundException otherwise.
#if !defined(__APPLE__) && !defined(_WIN32) && !defined(__linux__)
#define PHOTINOX_NO_MENU_BACKEND 1
#endif

using namespace PhotinoX::Native;

namespace
{
#ifdef PHOTINOX_NO_MENU_BACKEND
    [[maybe_unused]] PhotinoMenuItemInvokedCallback MenuItemInvokedCallbackStorage = nullptr;
    [[maybe_unused]] void* MenuItemInvokedCallbackStateStorage = nullptr;
#endif
}

extern "C"
{
    // Both return false when the tree is rejected: the menu already on screen stays unchanged.
    // items == nullptr with count == 0 removes the application/window menu.
    //
    // count is the length of the items array. The callee trusts it: a value larger than the
    // real array is undefined behaviour, a smaller one silently drops part of the tree. This
    // is the one place where correctness depends entirely on the calling wrapper. items is
    // ignored when count is 0.
    PHOTINO_EXPORT bool PhotinoApplication_SetMainMenu(const PhotinoMenuItemInitParams* items, int32_t count)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        return SetApplicationMenu(items, count);
#else
        (void)items;
        (void)count;

        return false;
#endif
    }

    PHOTINO_EXPORT bool PhotinoWindow_SetMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        return SetWindowMenu(window, items, count);
#else
        (void)window;
        (void)items;
        (void)count;

        return false;
#endif
    }

    // callback == nullptr removes the subscription. state is stored as is and arrives as the last
    // argument of every PhotinoMenuItemInvokedCallback invocation (Photino.Callbacks.h).
    PHOTINO_EXPORT void PhotinoApplication_SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        PhotinoApplication::Instance().SetMenuItemInvokedCallback(callback, state);
#else
        MenuItemInvokedCallbackStorage = callback;
        MenuItemInvokedCallbackStateStorage = state;
#endif
    }
}
