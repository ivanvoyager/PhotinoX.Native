#include "Photino.Windows.Menu.h"

#ifdef _WIN32

#include "Photino.Application.h"
#include "Photino.Application.Windows.State.h"
#include "Photino.Menu.Backend.h"
#include "Photino.Menu.Model.h"
#include "Photino.Strings.h"
#include "Photino.Windows.State.h"
#include "Photino.h"
#include "version.h"

#include <Windows.h>
#include <shellapi.h>

#include <cassert>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#pragma comment(lib, "Shell32.lib")

using namespace PhotinoX::Native;

namespace
{
    // ---- accelerators ------------------------------------------------------------

    WORD ShortcutVirtualKey(const std::string& value)
    {
        if (value.empty())
            return 0;

        if (value.size() == 1)
        {
            const char key = LowerAscii(value[0]);

            if (key >= 'a' && key <= 'z')
                return static_cast<WORD>(key - 'a' + 'A');
            if (key >= '0' && key <= '9')
                return static_cast<WORD>(key);

            switch (key)
            {
                case '`': return VK_OEM_3;
                case '-': return VK_OEM_MINUS;
                case '=': return VK_OEM_PLUS;
                case '[': return VK_OEM_4;
                case ']': return VK_OEM_6;
                case '\\': return VK_OEM_5;
                case ';': return VK_OEM_1;
                case '\'': return VK_OEM_7;
                case ',': return VK_OEM_COMMA;
                case '.': return VK_OEM_PERIOD;
                case '/': return VK_OEM_2;
                default: return 0;
            }
        }

        if (EqualsAsciiIgnoreCase(value, "enter")) return VK_RETURN;
        if (EqualsAsciiIgnoreCase(value, "tab")) return VK_TAB;
        if (EqualsAsciiIgnoreCase(value, "escape")) return VK_ESCAPE;
        if (EqualsAsciiIgnoreCase(value, "space")) return VK_SPACE;
        if (EqualsAsciiIgnoreCase(value, "backspace")) return VK_BACK;
        if (EqualsAsciiIgnoreCase(value, "delete")) return VK_DELETE;
        if (EqualsAsciiIgnoreCase(value, "insert")) return VK_INSERT;
        if (EqualsAsciiIgnoreCase(value, "left")) return VK_LEFT;
        if (EqualsAsciiIgnoreCase(value, "right")) return VK_RIGHT;
        if (EqualsAsciiIgnoreCase(value, "up")) return VK_UP;
        if (EqualsAsciiIgnoreCase(value, "down")) return VK_DOWN;
        if (EqualsAsciiIgnoreCase(value, "home")) return VK_HOME;
        if (EqualsAsciiIgnoreCase(value, "end")) return VK_END;
        if (EqualsAsciiIgnoreCase(value, "pageup")) return VK_PRIOR;
        if (EqualsAsciiIgnoreCase(value, "pagedown")) return VK_NEXT;
        if (EqualsAsciiIgnoreCase(value, "plus")) return VK_OEM_PLUS;
        if (EqualsAsciiIgnoreCase(value, "minus")) return VK_OEM_MINUS;

        // f1..f24: the validator already rejected everything else, so this cannot overflow.
        if (value.size() >= 2 && LowerAscii(value[0]) == 'f')
        {
            int number = 0;
            for (size_t index = 1; index < value.size(); ++index)
                number = (number * 10) + (value[index] - '0');

            if (number >= 1 && number <= 24)
                return static_cast<WORD>(VK_F1 + number - 1);
        }

        return 0;
    }

    BYTE ShortcutVirtualFlags(PhotinoMenuShortcutModifiers modifiers) noexcept
    {
        BYTE flags = FVIRTKEY;

        // Primary is Control on Windows. Meta has no equivalent in an accelerator table, so it
        // is ignored: the model may carry it, the Win32 accelerator cannot.
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Control) ||
            HasModifier(modifiers, PhotinoMenuShortcutModifiers::Primary))
            flags |= FCONTROL;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Alt))
            flags |= FALT;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Shift))
            flags |= FSHIFT;

        return flags;
    }

    PlatformString ShortcutKeyDisplayText(const std::string& value)
    {
        if (value.size() == 1)
            return PlatformString(1, static_cast<wchar_t>(LowerAscii(value[0]) >= 'a' && LowerAscii(value[0]) <= 'z'
                                                              ? LowerAscii(value[0]) - 'a' + 'A'
                                                              : value[0]));

        if (EqualsAsciiIgnoreCase(value, "enter")) return L"Enter";
        if (EqualsAsciiIgnoreCase(value, "tab")) return L"Tab";
        if (EqualsAsciiIgnoreCase(value, "escape")) return L"Esc";
        if (EqualsAsciiIgnoreCase(value, "space")) return L"Space";
        if (EqualsAsciiIgnoreCase(value, "backspace")) return L"Backspace";
        if (EqualsAsciiIgnoreCase(value, "delete")) return L"Del";
        if (EqualsAsciiIgnoreCase(value, "insert")) return L"Ins";
        if (EqualsAsciiIgnoreCase(value, "left")) return L"Left";
        if (EqualsAsciiIgnoreCase(value, "right")) return L"Right";
        if (EqualsAsciiIgnoreCase(value, "up")) return L"Up";
        if (EqualsAsciiIgnoreCase(value, "down")) return L"Down";
        if (EqualsAsciiIgnoreCase(value, "home")) return L"Home";
        if (EqualsAsciiIgnoreCase(value, "end")) return L"End";
        if (EqualsAsciiIgnoreCase(value, "pageup")) return L"PgUp";
        if (EqualsAsciiIgnoreCase(value, "pagedown")) return L"PgDn";
        if (EqualsAsciiIgnoreCase(value, "plus")) return L"+";
        if (EqualsAsciiIgnoreCase(value, "minus")) return L"-";

        return PlatformString(value.begin(), value.end());
    }

    // Item text with the shortcut appended after a tab, which is how Win32 renders the
    // accelerator column of a menu item.
    PlatformString CommandText(const PhotinoMenuItemInitParams& item)
    {
        PlatformString text = ToPlatformString(item.Text);

        const PhotinoMenuRoleShortcut effective = EffectiveShortcut(item);
        const char* key = effective.Key;
        if (!key || *key == '\0')
            return text;

        const PhotinoMenuShortcutModifiers modifiers = effective.Modifiers;

        PlatformString shortcut;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Control) ||
            HasModifier(modifiers, PhotinoMenuShortcutModifiers::Primary))
            shortcut += L"Ctrl+";
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Shift))
            shortcut += L"Shift+";
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Alt))
            shortcut += L"Alt+";

        shortcut += ShortcutKeyDisplayText(key);

        text += L'\t';
        text += shortcut;
        return text;
    }

    // ---- building ----------------------------------------------------------------

    std::vector<ACCEL> BuildAccelerators(const MenuModel& model)
    {
        std::vector<ACCEL> entries;
        entries.reserve(model.Items.size());

        for (const PhotinoMenuItemInitParams& item : model.Items)
        {
            if (item.Type != PhotinoMenuItemType::Command)
                continue;

            // Disabled items stay in the table on purpose: their state can change later, and the
            // state is checked when the command runs, not when the table is built.

            const PhotinoMenuRoleShortcut effective = EffectiveShortcut(item);
            const char* key = effective.Key;
            if (!key || *key == '\0')
                continue;

            const WORD virtualKey = ShortcutVirtualKey(key);
            if (!virtualKey)
                continue;

            ACCEL entry{};
            entry.fVirt = ShortcutVirtualFlags(effective.Modifiers);
            entry.key = virtualKey;
            entry.cmd = static_cast<WORD>(item.CommandId);
            entries.push_back(entry);
        }

        return entries;
    }

    UINT MenuItemFlags(const PhotinoMenuItemInitParams& item) noexcept
    {
        UINT flags = 0;

        if (!item.Enabled || !IsRoleSupported(item.Role))
            flags |= MF_GRAYED;
        if (item.Checked)
            flags |= MF_CHECKED;

        return flags;
    }

    bool AppendItems(HMENU menu, const MenuModel& model, int32_t parentIndex,
                     std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                     std::unordered_map<int32_t, MenuItemLocation>& locations)
    {
        const int32_t count = static_cast<int32_t>(model.Items.size());

        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = model.Items[index];
            if (item.ParentIndex != parentIndex)
                continue;

            switch (item.Type)
            {
                case PhotinoMenuItemType::Separator:
                    if (!AppendMenuW(menu, MF_SEPARATOR, 0, nullptr))
                        return false;
                    break;

                case PhotinoMenuItemType::Submenu:
                {
                    const HMENU submenu = CreatePopupMenu();
                    if (!submenu)
                        return false;

                    if (!AppendItems(submenu, model, index, roles, locations))
                    {
                        DestroyMenu(submenu);
                        return false;
                    }

                    const int position = GetMenuItemCount(menu);
                    if (position < 0)
                    {
                        DestroyMenu(submenu);
                        return false;
                    }

                    const PlatformString text = ToPlatformString(item.Text);
                    if (!AppendMenuW(menu, MF_POPUP | MenuItemFlags(item),
                                     reinterpret_cast<UINT_PTR>(submenu), text.c_str()))
                    {
                        DestroyMenu(submenu);
                        return false;
                    }

                    roles[item.CommandId] = item.Role;
                    locations[item.CommandId] = MenuItemLocation{menu, static_cast<UINT>(position), false};
                    break;
                }

                case PhotinoMenuItemType::Command:
                {
                    const int position = GetMenuItemCount(menu);
                    if (position < 0)
                        return false;

                    const PlatformString text = CommandText(item);
                    if (!AppendMenuW(menu, MF_STRING | MenuItemFlags(item),
                                     static_cast<UINT_PTR>(item.CommandId), text.c_str()))
                        return false;

                    roles[item.CommandId] = item.Role;
                    locations[item.CommandId] = MenuItemLocation{menu, static_cast<UINT>(position), true};
                    break;
                }

                default:
                    break;
            }
        }

        return true;
    }

    HMENU BuildMenuBar(const MenuModel& model, std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                       std::unordered_map<int32_t, MenuItemLocation>& locations)
    {
        const HMENU menuBar = CreateMenu();
        if (!menuBar)
            return nullptr;

        const int32_t count = static_cast<int32_t>(model.Items.size());

        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = model.Items[index];
            if (item.ParentIndex != -1)
                continue;

            // A separator has no meaning in a menu bar.
            if (item.Type == PhotinoMenuItemType::Separator)
                continue;

            const HMENU popup = CreatePopupMenu();
            if (!popup)
            {
                DestroyMenu(menuBar);
                return nullptr;
            }

            UINT barFlags = MF_POPUP;

            if (item.Type == PhotinoMenuItemType::Submenu)
            {
                if (!AppendItems(popup, model, index, roles, locations))
                {
                    DestroyMenu(popup);
                    DestroyMenu(menuBar);
                    return nullptr;
                }
                barFlags |= MenuItemFlags(item);
            }
            else
            {
                // Win32 has no clickable menu bar item: a top-level Command would be drawn and
                // then ignore every click. It becomes a one-item popup with the same text, id
                // and role, so the item still runs and its accelerator still works.
                const PlatformString commandText = CommandText(item);
                if (!AppendMenuW(popup, MF_STRING | MenuItemFlags(item),
                                 static_cast<UINT_PTR>(item.CommandId), commandText.c_str()))
                {
                    DestroyMenu(popup);
                    DestroyMenu(menuBar);
                    return nullptr;
                }
                barFlags |= MenuItemFlags(item);
            }

            roles[item.CommandId] = item.Role;

            const int barPosition = GetMenuItemCount(menuBar);
            if (barPosition < 0)
            {
                DestroyMenu(popup);
                DestroyMenu(menuBar);
                return nullptr;
            }

            const PlatformString text = ToPlatformString(item.Text);
            if (!AppendMenuW(menuBar, barFlags, reinterpret_cast<UINT_PTR>(popup), text.c_str()))
            {
                DestroyMenu(popup);
                DestroyMenu(menuBar);
                return nullptr;
            }

            locations[item.CommandId] = MenuItemLocation{menuBar, static_cast<UINT>(barPosition), false,
                                                         item.Type == PhotinoMenuItemType::Command};
        }

        return menuBar;
    }

    // ---- runtime state -----------------------------------------------------------

    bool EffectiveMenuItemEnabled(const PhotinoMenuItemInitParams& item) noexcept
    {
        return item.Enabled && IsRoleSupported(item.Role);
    }
} // namespace

namespace PhotinoX::Native
{
    void RefreshNavigationRoleStates(Photino& window)
    {
        WindowsState& platform = window.Platform();
        if (!platform.hMenu)
            return;

        for (const auto& entry : platform.menuRoles)
        {
            const int32_t commandId = entry.first;
            const PhotinoMenuItemRole role = entry.second;
            if (!IsNavigationRole(role))
                continue;

            const auto location = platform.menuItemLocations.find(commandId);
            if (location == platform.menuItemLocations.end())
                continue;

            const PhotinoMenuItemInitParams* item = FindMenuModelItem(platform.menuModel, commandId);
            const bool baseEnabled = !item || item->Enabled;
            const bool enabled = baseEnabled && IsRoleSupported(role) && IsNavigationRoleAvailable(window, role);
            const UINT flags = MF_BYPOSITION | (enabled ? MF_ENABLED : MF_GRAYED);

            EnableMenuItem(location->second.Parent, location->second.Position, flags);

            if (location->second.TopLevelCommand)
            {
                const HMENU popup = GetSubMenu(location->second.Parent, static_cast<int>(location->second.Position));
                if (popup)
                    EnableMenuItem(popup, 0, flags);
            }
        }
    }

    void UpdateLiveMenuItemEnabled(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        WindowsState& platform = window.Platform();
        if (!platform.hMenu)
            return;

        const auto found = platform.menuItemLocations.find(commandId);
        if (found == platform.menuItemLocations.end())
            return;

        const UINT flags = MF_BYPOSITION | (EffectiveMenuItemEnabled(item) ? MF_ENABLED : MF_GRAYED);
        EnableMenuItem(found->second.Parent, found->second.Position, flags);

        if (found->second.TopLevelCommand)
        {
            const HMENU popup = GetSubMenu(found->second.Parent, static_cast<int>(found->second.Position));
            if (popup)
                EnableMenuItem(popup, 0, flags);
        }

        DrawMenuBar(window.GetHwnd());
    }

    void UpdateLiveMenuItemChecked(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        WindowsState& platform = window.Platform();
        if (!platform.hMenu)
            return;

        const auto found = platform.menuItemLocations.find(commandId);
        if (found == platform.menuItemLocations.end())
            return;

        const UINT flags = MF_BYPOSITION | (item.Checked ? MF_CHECKED : MF_UNCHECKED);
        CheckMenuItem(found->second.Parent, found->second.Position, flags);

        if (found->second.TopLevelCommand)
        {
            const HMENU popup = GetSubMenu(found->second.Parent, static_cast<int>(found->second.Position));
            if (popup)
                CheckMenuItem(popup, 0, flags);
        }

        DrawMenuBar(window.GetHwnd());
    }

    void UpdateLiveMenuItemText(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        WindowsState& platform = window.Platform();
        if (!platform.hMenu)
            return;

        const auto found = platform.menuItemLocations.find(commandId);
        if (found == platform.menuItemLocations.end())
            return;

        PlatformString text = found->second.ShortcutText
                                  ? CommandText(item)
                                  : ToPlatformString(item.Text);

        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_STRING;
        info.dwTypeData = text.data();
        info.cch = static_cast<UINT>(text.size());
        SetMenuItemInfoW(found->second.Parent, found->second.Position, TRUE, &info);

        if (found->second.TopLevelCommand)
        {
            const HMENU popup = GetSubMenu(found->second.Parent, static_cast<int>(found->second.Position));
            if (popup)
            {
                PlatformString commandText = CommandText(item);
                MENUITEMINFOW commandInfo{};
                commandInfo.cbSize = sizeof(commandInfo);
                commandInfo.fMask = MIIM_STRING;
                commandInfo.dwTypeData = commandText.data();
                commandInfo.cch = static_cast<UINT>(commandText.size());
                SetMenuItemInfoW(popup, 0, TRUE, &commandInfo);
            }
        }

        DrawMenuBar(window.GetHwnd());
    }

    void ShowAboutDialog(Photino& window)
    {
        // The system dialog, per the plan: no custom About box. Everything it draws except
        // the caption and the middle line describes Windows, so the application identity
        // and the framework version go there: the product name from the init params (the
        // same value the macOS About panel shows), not the window title.
        const HWND hwnd = window.GetHwnd();
        const PlatformString& applicationName = PhotinoApplication::Instance().GetApplicationName();
        const PlatformString& caption = applicationName.empty() ? window.GetTitle() : applicationName;
        const std::string version = std::string("PhotinoX ") + VER_STR;
        const PlatformString details = ToPlatformString(version.c_str());

        ShellAboutW(hwnd, caption.empty() ? L"PhotinoX" : caption.c_str(), details.c_str(), nullptr);
    }

    // Builds the menu from source and installs it on the window. The old menu is replaced only
    // after the new tree is complete, so a failed build leaves the menu on screen untouched.
    bool ApplyMenu(Photino* window, const MenuModel& source)
    {
        if (!window)
            return false;

        WindowsState& platform = window->Platform();

        if (source.Empty() || !platform.hWnd || !IsWindow(platform.hWnd))
        {
            if (platform.hMenu && platform.hWnd && IsWindow(platform.hWnd))
            {
                if (!SetMenu(platform.hWnd, nullptr))
                    return false;
            }

            DestroyWindowMenu(window);
            return true;
        }

        std::unordered_map<int32_t, PhotinoMenuItemRole> roles;
        std::unordered_map<int32_t, MenuItemLocation> locations;

        HMENU menu = BuildMenuBar(source, roles, locations);
        if (!menu)
            return false;

        std::vector<ACCEL> accelerators = BuildAccelerators(source);
        HACCEL hAccelerators = nullptr;
        if (!accelerators.empty())
        {
            hAccelerators = CreateAcceleratorTableW(accelerators.data(), static_cast<int>(accelerators.size()));
            if (!hAccelerators)
            {
                DestroyMenu(menu);
                return false;
            }
        }

        // Publish the new state before SetMenu: the window may send messages while the menu is
        // being installed, and a reentrant callback must see the new tree. Roll back on failure.
        const HMENU oldMenu = platform.hMenu;
        const HACCEL oldAccelerators = platform.hAccelerators;

        platform.hMenu = menu;
        platform.hAccelerators = hAccelerators;
        platform.accelerators.swap(accelerators);
        platform.menuRoles.swap(roles);
        platform.menuItemLocations.swap(locations);

        if (!SetMenu(platform.hWnd, menu))
        {
            platform.hMenu = oldMenu;
            platform.hAccelerators = oldAccelerators;
            platform.accelerators.swap(accelerators);
            platform.menuRoles.swap(roles);
            platform.menuItemLocations.swap(locations);

            if (hAccelerators)
                DestroyAcceleratorTable(hAccelerators);
            DestroyMenu(menu);
            return false;
        }

        if (oldAccelerators)
            DestroyAcceleratorTable(oldAccelerators);
        if (oldMenu)
            DestroyMenu(oldMenu);

        RefreshNavigationRoleStates(*window);

        // SetMenu does not always recalculate the client area: force it, otherwise the WebView2
        // child keeps the old bounds and the menu bar covers the top of the page.
        SetWindowPos(platform.hWnd, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        DrawMenuBar(platform.hWnd);
        return true;
    }
}

bool PhotinoX::Native::TryHitTestChromelessMenuBar(const Photino* window, POINT screenPoint, LRESULT& hitTest) noexcept
{
    hitTest = HTNOWHERE;

    if (!window || !window->IsChromeless())
        return false;

    const HWND hwnd = window->GetHwnd();
    if (!hwnd || !IsWindow(hwnd))
        return false;

    const HMENU menu = GetMenu(hwnd);
    if (!menu)
        return false;

    MENUBARINFO menuBar{};
    menuBar.cbSize = sizeof(menuBar);
    if (!GetMenuBarInfo(hwnd, OBJID_MENU, 0, &menuBar) || !PtInRect(&menuBar.rcBar, screenPoint))
        return false;

    // Points over a top-level item belong to the menu. The border strips overlap the top of the
    // first item, so checking the item rectangles first keeps labels clickable.
    const int itemCount = GetMenuItemCount(menu);
    for (int index = 0; index < itemCount; ++index)
    {
        RECT itemRect{};
        if (GetMenuItemRect(hwnd, menu, static_cast<UINT>(index), &itemRect) &&
            PtInRect(&itemRect, screenPoint))
            return false;
    }

    if (window->CanBeginResize())
    {
        RECT windowRect{};
        if (GetWindowRect(hwnd, &windowRect))
        {
            const int thickness = window->Platform().chromelessSettings.ResizeBorderThickness;
            UINT dpi = GetDpiForWindow(hwnd);
            if (dpi == 0)
                dpi = USER_DEFAULT_SCREEN_DPI;

            const int border = thickness > 0
                ? MulDiv(thickness, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI)
                : 0;
            if (border > 0)
            {
                const bool onTop = screenPoint.y < windowRect.top + border;
                const bool onLeft = screenPoint.x < windowRect.left + border;
                const bool onRight = screenPoint.x >= windowRect.right - border;

                if (onTop && onLeft)
                {
                    hitTest = HTTOPLEFT;
                    return true;
                }
                if (onTop && onRight)
                {
                    hitTest = HTTOPRIGHT;
                    return true;
                }
                if (onTop)
                {
                    hitTest = HTTOP;
                    return true;
                }
                if (onLeft)
                {
                    hitTest = HTLEFT;
                    return true;
                }
                if (onRight)
                {
                    hitTest = HTRIGHT;
                    return true;
                }
            }
        }
    }

    // The empty part of the menu bar behaves like a caption strip, so the OS runs its normal
    // move loop and handles double-click maximize without any extra mouse handling.
    if (window->CanBeginDrag())
    {
        hitTest = HTCAPTION;
        return true;
    }

    return false;
}

bool PhotinoX::Native::TranslateMenuAccelerator(MSG& message)
{
    if (!message.hwnd)
        return false;

    // The key goes to the focused window, which may be a child, so the window is resolved by
    // its root instead of comparing the message handle with the frame handle directly.
    const HWND root = GetAncestor(message.hwnd, GA_ROOT);
    if (!root)
        return false;

    Photino* window = nullptr;

    for (Photino* candidate : PhotinoApplication::Instance().Windows())
    {
        if (candidate->GetHwnd() == root)
        {
            window = candidate;
            break;
        }
    }

    if (!window)
        return false;

    const HACCEL accelerators = window->Platform().hAccelerators;
    if (!accelerators)
        return false;

    // A held key repeats, and TranslateAccelerator would run the command again each time. A repeat
    // that belongs to the menu is swallowed here, exactly as the WebView2 path does it: matching
    // first keeps the repeats of keys the menu does not use out of this branch.
    if ((message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) &&
        (message.lParam & (1LL << 30)) != 0)
    {
        const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
        const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

        return PostMenuAccelerator(window, static_cast<WORD>(message.wParam), control, alt, shift, true);
    }

    return TranslateAcceleratorW(window->GetHwnd(), accelerators, &message) != 0;
}

bool PhotinoX::Native::PostMenuAccelerator(Photino* window, WORD virtualKey, bool control, bool alt, bool shift,
                                           bool repeat)
{
    if (!window || !virtualKey)
        return false;

    for (const ACCEL& entry : window->Platform().accelerators)
    {
        // Character accelerators are not used, but the flag is checked so a key code can never
        // be matched against an entry that means a character.
        if ((entry.fVirt & FVIRTKEY) == 0 || entry.key != virtualKey)
            continue;

        if (((entry.fVirt & FCONTROL) != 0) != control)
            continue;
        if (((entry.fVirt & FALT) != 0) != alt)
            continue;
        if (((entry.fVirt & FSHIFT) != 0) != shift)
            continue;

        // The key belongs to the menu either way, so a repeat is claimed as well: a held shortcut
        // must not fire roles like Quit or ToggleFullScreen again and again, and leaving the
        // repeat to WebView2 would run the browser action instead.
        if (repeat)
            return true;

        // The same WM_COMMAND a menu click produces, so roles and the managed event take the one
        // path that is already tested. Posting rather than calling the handler keeps the command
        // out of the WebView2 callback, which must not run our UI code reentrantly.
        return PostMessageW(window->GetHwnd(), WM_COMMAND, MAKEWPARAM(entry.cmd, 0), 0) != FALSE;
    }

    return false;
}

void PhotinoX::Native::DestroyWindowMenu(Photino* window) noexcept
{
    if (!window)
        return;

    WindowsState& platform = window->Platform();

    if (platform.hAccelerators)
    {
        DestroyAcceleratorTable(platform.hAccelerators);
        platform.hAccelerators = nullptr;
    }

    platform.accelerators.clear();

    // No SetMenu here on purpose: this also runs from WM_NCDESTROY, where changing the menu
    // would fire move/size callbacks for a window the managed side has already released.
    if (platform.hMenu)
    {
        DestroyMenu(platform.hMenu);
        platform.hMenu = nullptr;
    }

    platform.menuRoles.clear();
    platform.menuItemLocations.clear();
}

#endif
