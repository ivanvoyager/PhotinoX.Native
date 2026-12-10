#pragma once

#include "Photino.Export.h"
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
        Submenu = 2,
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
        // ToggleDevTools is not supported on macOS in v1: WKWebView cannot open the
        // Web Inspector programmatically, so the item is created disabled there.
        Reload = 17,
        ToggleDevTools = 18,
        ZoomIn = 19,
        ZoomOut = 20,
        ResetZoom = 21,

        AppMenu = 100,
        WindowMenu = 101,
        HelpMenu = 102,
    };

    // Primary is Command on macOS and Control on Windows/Linux.
    enum class PhotinoMenuShortcutModifiers : int32_t
    {
        None = 0,
        Control = 1 << 0,
        Alt = 1 << 1,
        Shift = 1 << 2,
        Meta = 1 << 3,
        Primary = 1 << 4,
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
            case PhotinoMenuItemRole::Quit:
                return {"q", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Undo:
                return {"z", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Redo:
                return {"z", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Shift};
            case PhotinoMenuItemRole::Cut:
                return {"x", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Copy:
                return {"c", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Paste:
                return {"v", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::SelectAll:
                return {"a", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::CloseWindow:
                return {"w", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Reload:
                return {"r", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::ToggleDevTools:
                return {"i", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Alt};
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
            || role == PhotinoMenuItemRole::ToggleDevTools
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
        Utf8String Id;                                  // #4  offset 16, required and unique except Separator
        Utf8String Text;                                // #5  offset 24, required for every item except Separator
        PhotinoMenuItemType Type;                       // #6  offset 32
        PhotinoMenuItemRole Role;                       // #7  offset 36
        bool Enabled;                                   // #8  offset 40, one byte (UnmanagedType.I1); ignored for AppKit roles
        bool Checked;                                   // #9  offset 41, one byte (UnmanagedType.I1); the system may overwrite it for AppKit roles
        PhotinoMenuShortcutModifiers ShortcutModifiers; // #10 offset 44
        Utf8String ShortcutKey;                         // #11 offset 48, null means no shortcut
        int32_t ParentIndex;                            // #12 offset 56, -1 for the top level
    };

    static_assert(std::is_standard_layout_v<PhotinoMenuItemInitParams>,
                  "PhotinoMenuItemInitParams must remain standard-layout for managed/native interop.");
    static_assert(offsetof(PhotinoMenuItemInitParams, CommandId) == 8, "PhotinoMenuItemInitParams.CommandId offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Id) == 16, "PhotinoMenuItemInitParams.Id offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Text) == 24, "PhotinoMenuItemInitParams.Text offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Type) == 32, "PhotinoMenuItemInitParams.Type offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Role) == 36, "PhotinoMenuItemInitParams.Role offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, Enabled) == 40, "PhotinoMenuItemInitParams.Enabled offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ShortcutModifiers) == 44, "PhotinoMenuItemInitParams.ShortcutModifiers offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ShortcutKey) == 48, "PhotinoMenuItemInitParams.ShortcutKey offset changed.");
    static_assert(offsetof(PhotinoMenuItemInitParams, ParentIndex) == 56, "PhotinoMenuItemInitParams.ParentIndex offset changed.");
    static_assert(sizeof(PhotinoMenuItemInitParams) == 64,
                  "PhotinoMenuItemInitParams size changed. Update the managed ABI layout and size validation.");

    // windowState is the window whose menu produced the command, nullptr for a main menu command.
    using PhotinoMenuItemInvokedCallback = void (*)(void* callbackState, void* windowState, int32_t commandId);

} // namespace PhotinoX::Native

extern "C"
{
    // Both return false when the tree is rejected: the menu already on screen stays unchanged.
    // items == nullptr with count == 0 removes the application/window menu.
    //
    // count is the length of the items array. The callee trusts it: a value larger than the
    // real array is undefined behaviour, a smaller one silently drops part of the tree. This
    // is the one place where correctness depends entirely on the calling wrapper. items is
    // ignored when count is 0.
    PHOTINO_EXPORT bool PhotinoApplication_SetMainMenu(const PhotinoX::Native::PhotinoMenuItemInitParams* items, int32_t count);
    PHOTINO_EXPORT bool PhotinoWindow_SetMenu(PhotinoX::Native::Photino* window, const PhotinoX::Native::PhotinoMenuItemInitParams* items, int32_t count);

    // callback == nullptr removes the subscription.
    PHOTINO_EXPORT void PhotinoApplication_SetMenuItemInvokedCallback(PhotinoX::Native::PhotinoMenuItemInvokedCallback callback, void* state);
}
