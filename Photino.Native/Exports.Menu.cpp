#include "Photino.Export.h"
#include "Photino.Menu.h"

#if defined(__APPLE__)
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

    PHOTINO_EXPORT void PhotinoApplication_SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        SetMenuItemInvokedCallback(callback, state);
#else
        MenuItemInvokedCallbackStorage = callback;
        MenuItemInvokedCallbackStateStorage = state;
#endif
    }
}
