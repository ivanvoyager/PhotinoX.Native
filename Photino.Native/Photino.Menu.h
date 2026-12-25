#pragma once

#include "Photino.Menu.InitParams.h"

#include <cstdint>

// Menu contract shared by the application and the window APIs.
// The ABI types live in Photino.Menu.InitParams.h; the implementations live in
// Photino.Menu.Runtime.cpp on Windows and Linux and in Photino.Application.Mac.Menu.mm on macOS.
namespace PhotinoX::Native
{
    class Photino;

    constexpr PhotinoMenuShortcutModifiers operator|(PhotinoMenuShortcutModifiers left,
                                                     PhotinoMenuShortcutModifiers right) noexcept
    {
        return static_cast<PhotinoMenuShortcutModifiers>(static_cast<int32_t>(left) | static_cast<int32_t>(right));
    }

    constexpr bool HasModifier(PhotinoMenuShortcutModifiers value, PhotinoMenuShortcutModifiers flag) noexcept
    {
        return (static_cast<int32_t>(value) & static_cast<int32_t>(flag)) != 0;
    }

    constexpr bool IsContainerRole(PhotinoMenuItemRole role) noexcept
    {
        return role == PhotinoMenuItemRole::AppMenu
            || role == PhotinoMenuItemRole::WindowMenu
            || role == PhotinoMenuItemRole::HelpMenu;
    }

    // Default shortcut of a role, shared so that the same role means the same key on every
    // platform. Primary is Command on macOS and Control on Windows/Linux, which is exactly
    // what the per-platform conventions ask for.
    struct PhotinoMenuRoleShortcut final
    {
        const char* Key = nullptr;
        PhotinoMenuShortcutModifiers Modifiers = PhotinoMenuShortcutModifiers::None;
    };

    // ToggleFullScreen has no default: macOS adds "Enter Full Screen" with ⌃⌘F to the Window
    // menu itself, and a duplicate key equivalent would make the choice depend on the order of
    // the menus.
    constexpr PhotinoMenuRoleShortcut DefaultRoleShortcut(PhotinoMenuItemRole role) noexcept
    {
        switch (role)
        {
            case PhotinoMenuItemRole::Quit:             return {"q", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Undo:             return {"z", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Redo:             return {"z", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Shift};
            case PhotinoMenuItemRole::Cut:              return {"x", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Copy:             return {"c", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Paste:            return {"v", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::SelectAll:        return {"a", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::CloseWindow:      return {"w", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Reload:           return {"r", PhotinoMenuShortcutModifiers::Primary};
            // The browser combination: ⌘⌥I on macOS, Ctrl+Shift+I on Windows and Linux.
            case PhotinoMenuItemRole::OpenDevTools:
#if defined(__APPLE__)
                return {"i", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Alt};
#else
                return {"i", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Shift};
#endif
            default:
                return {};
        }
    }

    // Roles the framework executes itself: neither AppKit nor Win32 has a command for them, so
    // the backend calls back into Photino (reload, history navigation, zoom, WebView2 dev tools,
    // maximize). Maximize is a framework role on every platform because AppKit's zoom: toggles
    // the window instead of only maximizing it. Platform roles (About, Quit, Cut and so on) are
    // handled by the system and are not part of this set.
    constexpr bool IsFrameworkRole(PhotinoMenuItemRole role) noexcept
    {
        return role == PhotinoMenuItemRole::Reload
            || role == PhotinoMenuItemRole::OpenDevTools
            || role == PhotinoMenuItemRole::ZoomIn
            || role == PhotinoMenuItemRole::ZoomOut
            || role == PhotinoMenuItemRole::ResetZoom
            || role == PhotinoMenuItemRole::MaximizeWindow
            || role == PhotinoMenuItemRole::GoBack
            || role == PhotinoMenuItemRole::GoForward;
    }

    constexpr bool IsNavigationRole(PhotinoMenuItemRole role) noexcept
    {
        return role == PhotinoMenuItemRole::Reload
            || role == PhotinoMenuItemRole::GoBack
            || role == PhotinoMenuItemRole::GoForward;
    }

    // Availability of a navigation role for the current WebView state: CanReloadWebView for Reload,
    // CanGoBack for GoBack and CanGoForward for GoForward. Other roles return true.
    bool IsNavigationRoleAvailable(const Photino& window, PhotinoMenuItemRole role) noexcept;

    // Returns true when the current platform can execute the role's action. Container roles are not
    // actions and return true; invalid role values return false.
    //
    // Windows and Linux cannot execute native editing roles: WebView2 handles editing through its
    // own browser accelerators and there is no API to run "Copy" on the focused document; on Linux
    // the role could go through webkit_web_view_execute_editing_command, but the menu does not
    // track the document state yet. Hide/HideOthers/ShowAll/BringAllToFront are macOS concepts.
    // Such items are created greyed out instead of silently doing nothing when clicked. On macOS
    // editing roles go through the responder chain, and OpenDevTools is created disabled because
    // WKWebView cannot open the Web Inspector programmatically.
    bool IsRoleSupported(PhotinoMenuItemRole role) noexcept;

    // Full classification of a role in one value: Known, Supported, Container and Framework bits.
    // Invalid role values return None.
    PhotinoMenuItemRoleFlags GetMenuItemRoleFlags(PhotinoMenuItemRole role) noexcept;

    // Shortcut of a menu item as the backends see it: an explicit shortcut wins, otherwise the
    // conventional shortcut of the role, so a role means the same accelerator on every platform.
    PhotinoMenuRoleShortcut EffectiveShortcut(const PhotinoMenuItemInitParams& item) noexcept;

    // Full check of the flat ABI array: ABI size and version of every node, known Type, Role
    // and ShortcutModifiers values, parent links, per-type field rules, unique commandId
    // (1..65535) and unique Id, container roles only on top-level submenus with at most one
    // AppMenu/WindowMenu/HelpMenu.
    //
    // No side effects at all: it only reads the array.
    bool ValidateMenuTree(const PhotinoMenuItemInitParams* items, int32_t count);

    // ---- backend contract ---------------------------------------------------------
    // Implemented by Photino.Menu.Runtime.cpp on Windows and Linux and by
    // Photino.Application.Mac.Menu.mm on macOS. The declarations are shared so the backends
    // cannot drift apart.

    // Installs a menu built from the model. Both return false when the tree is rejected or the
    // new menu cannot be installed; the menu on screen stays unchanged for the window that
    // failed. An empty request (nullptr with count 0) removes the application/window menu and
    // falls back to the other one, or to no menu at all.
    bool SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count);
    bool SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count);

    // Runtime state of a node, addressed by commandId. Unknown ids and container roles are
    // rejected (false). The node is updated in the model and, for a live menu, in place without
    // rebuilding it.
    bool SetWindowMenuItemEnabled(Photino* window, int32_t commandId, bool enabled);
    bool SetWindowMenuItemChecked(Photino* window, int32_t commandId, bool checked);
    bool SetWindowMenuItemText(Photino* window, int32_t commandId, const char* text);
    bool SetApplicationMenuItemEnabled(int32_t commandId, bool enabled);
    bool SetApplicationMenuItemChecked(int32_t commandId, bool checked);
    bool SetApplicationMenuItemText(int32_t commandId, const char* text);

    // Rebuilds and installs the menu that belongs to the window: its own model when it has one,
    // otherwise the application model, otherwise nothing (macOS: the default menu). Called when
    // the window is created, when a menu is set and for every window when the application menu
    // changes. Returns false when the new tree could not be built; the menu on screen stays
    // unchanged.
    bool ApplyMenuForWindow(Photino* window);
} // namespace PhotinoX::Native
