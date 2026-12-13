#pragma once

#include "Photino.Strings.h"

#include <cstddef>
#include <cstdint>
#include <type_traits>

// Menu contract shared by the application and the window APIs.
// This header carries types and export declarations only; the implementations live in
// the owning translation units (Photino.Application.Mac.Menu.mm on macOS,
// Photino.Windows.Menu.cpp and Photino.Linux.Menu.cpp later).
namespace PhotinoX::Native
{
    class Photino;

    enum class PhotinoMenuItemType : int32_t
    {
        Command = 0,
        Separator = 1,
        Submenu = 2
    };

    // What a menu item does.
    // 0        - no role: the framework sends PhotinoMenuItemInvoked for the item
    // 1..99    - actions: AppKit runs them on macOS, the framework on Windows/Linux
    // 100..102 - containers marking a top-level submenu as special
    // Numbers are fixed: new roles take the next free value, existing ones never move.
    enum class PhotinoMenuItemRole : int32_t
    {
        None = 0,

        About = 1,
        Quit = 2,
        Hide = 3,
        HideOthers = 4,
        ShowAll = 5,
        BringAllToFront = 6,

        Undo = 7,
        Redo = 8,
        Cut = 9,
        Copy = 10,
        Paste = 11,
        Delete = 12,
        SelectAll = 13,
        MinimizeWindow = 14,
        CloseWindow = 15,
        ToggleFullScreen = 16,

        // No AppKit selector exists for these, the framework executes them itself.
        // OpenDevTools opens the platform developer tools and never closes them: WebView2 has no
        // API for that, and a role must not promise what the platform cannot do. macOS cannot
        // open the Web Inspector programmatically at all, so the item is created disabled there.
        Reload = 17,
        OpenDevTools = 18,
        ZoomIn = 19,
        ZoomOut = 20,
        ResetZoom = 21,

        AppMenu = 100,
        WindowMenu = 101,
        HelpMenu = 102
    };

    // Primary is Command on macOS and Control on Windows/Linux.
    enum class PhotinoMenuShortcutModifiers : int32_t
    {
        None = 0,
        Control = 1 << 0,
        Alt = 1 << 1,
        Shift = 1 << 2,
        Meta = 1 << 3,
        Primary = 1 << 4
    };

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
    // the backend calls back into Photino (reload, zoom, WebView2 dev tools). Platform roles
    // (About, Quit, Cut and so on) are handled by the system and are not part of this set.
    constexpr bool IsFrameworkRole(PhotinoMenuItemRole role) noexcept
    {
        return role == PhotinoMenuItemRole::Reload
            || role == PhotinoMenuItemRole::OpenDevTools
            || role == PhotinoMenuItemRole::ZoomIn
            || role == PhotinoMenuItemRole::ZoomOut
            || role == PhotinoMenuItemRole::ResetZoom;
    }

    // One node of the menu tree. The tree travels as a flat array in preorder:
    // ParentIndex points at the index of the parent node in the same array.
    //
    // Text carries the final title and is never generated by the native side: a caller that
    // wants "About <AppName>" builds that string itself. The single title the platform
    // ignores is the application menu container, because macOS draws it from the bundle or
    // executable name; the text is still required there, Windows and Linux use it.
    struct PhotinoMenuItemInitParams
    {
        static constexpr int32_t NativeAbiVersion = 1;

        int32_t Size;                                   // #1  offset 0, must be set on every node
        int32_t AbiVersion;                             // #2  offset 4
        int32_t CommandId;                              // #3  offset 8, 1..65535, 0 only for Separator
        int32_t ParentIndex;                            // #4  offset 12, -1 for the top level
        Utf8String Id;                                  // #5  offset 16, required and unique except Separator
        Utf8String Text;                                // #6  offset 24, required for every item except Separator
        Utf8String ShortcutKey;                         // #7  offset 32, null means no shortcut
        PhotinoMenuShortcutModifiers ShortcutModifiers; // #8  offset 40, None, Control, Alt, Shift, Meta, Primary
        PhotinoMenuItemType Type;                       // #9  offset 44, Command = 0, Separator = 1, Submenu = 2
        PhotinoMenuItemRole Role;                       // #10 offset 48, None, About, Quit, Hide, ...
        bool Enabled;                                   // #11 offset 52, one byte; ignored for AppKit roles
        bool Checked;                                   // #12 offset 53, one byte; the system may overwrite it for AppKit roles
    };

    // Fields are grouped by alignment and meaning: header, tree link, strings, behaviour, flags.
    // Three pointers, seven 32-bit fields and two bytes fill 54 bytes, so only the two trailing
    // padding bytes of the 8-byte array stride stay empty and two more 1-byte flags fit for free.
    static_assert(std::is_standard_layout_v<PhotinoMenuItemInitParams>,
                  "PhotinoMenuItemInitParams must remain standard-layout for managed/native interop.");
    static_assert(offsetof(PhotinoMenuItemInitParams, CommandId) == 8, "PhotinoMenuItemInitParams.CommandId offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ParentIndex) == 12, "PhotinoMenuItemInitParams.ParentIndex offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Id) == 16, "PhotinoMenuItemInitParams.Id offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Text) == 24, "PhotinoMenuItemInitParams.Text offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ShortcutKey) == 32, "PhotinoMenuItemInitParams.ShortcutKey offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ShortcutModifiers) == 40, "PhotinoMenuItemInitParams.ShortcutModifiers offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Type) == 44, "PhotinoMenuItemInitParams.Type offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Role) == 48, "PhotinoMenuItemInitParams.Role offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Enabled) == 52, "PhotinoMenuItemInitParams.Enabled offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Checked) == 53, "PhotinoMenuItemInitParams.Checked offset changed.");
    static_assert(sizeof(PhotinoMenuItemInitParams) == 56,
                  "PhotinoMenuItemInitParams size changed. Update the managed ABI layout and size validation.");

    // Roles Windows and Linux cannot execute. Editing roles have no command on either backend:
    // WebView2 handles editing through its own browser accelerators and there is no API to run
    // "Copy" on the focused document; on Linux the role could go through
    // webkit_web_view_execute_editing_command, but the menu does not track the document state yet.
    // Hide/HideOthers/ShowAll/BringAllToFront are macOS concepts. Such items are created greyed out
    // instead of silently doing nothing when clicked. macOS keeps its own rules: there the editing
    // roles go through the responder chain, and OpenDevTools is created disabled separately,
    // because WKWebView cannot open the Web Inspector programmatically.
    bool IsRoleUnsupported(PhotinoMenuItemRole role) noexcept;

    // Shortcut of a menu item as the backends see it: an explicit shortcut wins, otherwise the
    // conventional shortcut of the role, so a role means the same accelerator on every platform.
    PhotinoMenuRoleShortcut EffectiveShortcut(const PhotinoMenuItemInitParams& item) noexcept;
} // namespace PhotinoX::Native
