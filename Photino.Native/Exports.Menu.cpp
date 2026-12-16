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
    // A null window selects the application menu; a non-null window selects the menu of that
    // window. Both return false when the tree is rejected: the menu already on screen stays
    // unchanged. items == nullptr with count == 0 removes the selected menu.
    //
    // count is the length of the items array. The callee trusts it: a value larger than the
    // real array is undefined behaviour, a smaller one silently drops part of the tree. This
    // is the one place where correctness depends entirely on the calling wrapper. items is
    // ignored when count is 0.
    //
    // The bool exports catch everything: an exception must not cross the C ABI boundary, and
    // false keeps the menu on screen unchanged.
    PHOTINO_EXPORT bool Photino_SetMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        try
        {
            return window ? SetWindowMenu(window, items, count) : SetApplicationMenu(items, count);
        }
        catch (...)
        {
            return false;
        }
#else
        (void)window;
        (void)items;
        (void)count;

        return false;
#endif
    }

    // Runtime state of one node, addressed by commandId. false means the id is unknown or the
    // node cannot take that state (a container role, or a platform-owned role). A null window
    // updates the application menu; a non-null window updates the menu the window shows.
    PHOTINO_EXPORT bool Photino_SetMenuItemEnabled(Photino* window, int32_t commandId, bool enabled)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        try
        {
            return window ? SetWindowMenuItemEnabled(window, commandId, enabled)
                          : SetApplicationMenuItemEnabled(commandId, enabled);
        }
        catch (...)
        {
            return false;
        }
#else
        (void)window;
        (void)commandId;
        (void)enabled;

        return false;
#endif
    }

    PHOTINO_EXPORT bool Photino_SetMenuItemChecked(Photino* window, int32_t commandId, bool checked)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        try
        {
            return window ? SetWindowMenuItemChecked(window, commandId, checked)
                          : SetApplicationMenuItemChecked(commandId, checked);
        }
        catch (...)
        {
            return false;
        }
#else
        (void)window;
        (void)commandId;
        (void)checked;

        return false;
#endif
    }

    PHOTINO_EXPORT bool Photino_SetMenuItemText(Photino* window, int32_t commandId, const char* text)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        try
        {
            return window ? SetWindowMenuItemText(window, commandId, text)
                          : SetApplicationMenuItemText(commandId, text);
        }
        catch (...)
        {
            return false;
        }
#else
        (void)window;
        (void)commandId;
        (void)text;

        return false;
#endif
    }

    // Returns whether the current platform can execute the role's action. Invalid role values
    // return false; container roles are not actions and return true.
    PHOTINO_EXPORT bool Photino_IsMenuItemRoleSupported(PhotinoMenuItemRole role)
    {
        return IsRoleSupported(role);
    }

    // Fills one flags value per role from a caller-owned roles array. Both arrays must hold
    // roleCount elements; roleCount may be 0. Unknown role values are not an error and produce
    // flags == 0. Returns false only for invalid arguments.
    PHOTINO_EXPORT bool Photino_GetMenuItemRoleFlags(const PhotinoMenuItemRole* roles, int32_t roleCount, PhotinoMenuItemRoleFlags* flags)
    {
        if (roleCount < 0 || (roleCount > 0 && (!roles || !flags)))
            return false;

        for (int32_t index = 0; index < roleCount; ++index)
            flags[index] = GetMenuItemRoleFlags(roles[index]);

        return true;
    }

    // callback == nullptr removes the subscription. state is stored as is and arrives as the last
    // argument of every PhotinoMenuItemInvokedCallback invocation (Photino.Callbacks.h).
    PHOTINO_EXPORT void Photino_SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
    {
#if defined(__APPLE__) || defined(_WIN32) || defined(__linux__)
        PhotinoApplication::Instance().SetMenuItemInvokedCallback(callback, state);
#else
        MenuItemInvokedCallbackStorage = callback;
        MenuItemInvokedCallbackStateStorage = state;
#endif
    }
}
