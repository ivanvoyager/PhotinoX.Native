#include "Photino.Windows.Menu.h"

#ifdef _WIN32

#include "Photino.Application.h"
#include "Photino.Application.Windows.State.h"
#include "Photino.Menu.Model.h"
#include "Photino.Menu.Validation.h"
#include "Photino.Strings.h"
#include "Photino.Windows.State.h"
#include "Photino.h"
#include "version.h"

#include <Windows.h>
#include <shellapi.h>

#include <cassert>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "Shell32.lib")

using namespace PhotinoX::Native;

namespace
{
    UINT MenuItemFlags(const PhotinoMenuItemInitParams& item) noexcept
    {
        UINT flags = 0;

        if (!item.Enabled || IsRoleUnsupported(item.Role))
            flags |= MF_GRAYED;
        if (item.Checked)
            flags |= MF_CHECKED;

        return flags;
    }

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

    void AppendItems(HMENU menu, const MenuModel& model, int32_t parentIndex,
                     std::unordered_map<int32_t, PhotinoMenuItemRole>& roles)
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
                    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
                    break;

                case PhotinoMenuItemType::Submenu:
                {
                    const HMENU submenu = CreatePopupMenu();
                    if (!submenu)
                        break;

                    AppendItems(submenu, model, index, roles);

                    const PlatformString text = ToPlatformString(item.Text);
                    AppendMenuW(menu, MF_POPUP | MenuItemFlags(item),
                                reinterpret_cast<UINT_PTR>(submenu), text.c_str());
                    roles[item.CommandId] = item.Role;
                    break;
                }

                case PhotinoMenuItemType::Command:
                {
                    const PlatformString text = CommandText(item);
                    AppendMenuW(menu, MF_STRING | MenuItemFlags(item),
                                static_cast<UINT_PTR>(item.CommandId), text.c_str());
                    roles[item.CommandId] = item.Role;
                    break;
                }

                default:
                    break;
            }
        }
    }

    HMENU BuildMenuBar(const MenuModel& model, std::unordered_map<int32_t, PhotinoMenuItemRole>& roles)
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
                continue;

            UINT barFlags = MF_POPUP;

            if (item.Type == PhotinoMenuItemType::Submenu)
            {
                AppendItems(popup, model, index, roles);
                barFlags |= MenuItemFlags(item);
            }
            else
            {
                // Win32 has no clickable menu bar item: a top-level Command would be drawn and
                // then ignore every click. It becomes a one-item popup with the same text, id
                // and role, so the item still runs and its accelerator still works.
                const PlatformString commandText = CommandText(item);
                AppendMenuW(popup, MF_STRING | MenuItemFlags(item),
                            static_cast<UINT_PTR>(item.CommandId), commandText.c_str());
                barFlags |= MenuItemFlags(item);
            }

            roles[item.CommandId] = item.Role;

            const PlatformString text = ToPlatformString(item.Text);
            AppendMenuW(menuBar, barFlags, reinterpret_cast<UINT_PTR>(popup), text.c_str());
        }

        return menuBar;
    }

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

    // Finds the item anywhere in the menu tree: GetMenuItemInfo and GetMenuState only look at the
    // items of the menu they are given, and commands live in submenus. The state is read from the
    // live menu, so enabling an item later needs no rebuild of the accelerator table. The result is
    // true only when the item is there and neither it nor any submenu above it is disabled: the
    // keyboard must not run what the menu would not offer.
    bool TryGetMenuItemEnabled(HMENU menu, int32_t commandId, bool& enabled)
    {
        const int count = GetMenuItemCount(menu);

        for (int index = 0; index < count; ++index)
        {
            MENUITEMINFOW info{};
            info.cbSize = sizeof(info);
            info.fMask = MIIM_ID | MIIM_STATE | MIIM_SUBMENU;

            if (!GetMenuItemInfoW(menu, static_cast<UINT>(index), TRUE, &info))
                continue;

            const bool thisEnabled = (info.fState & MFS_DISABLED) == 0;

            if (info.hSubMenu && TryGetMenuItemEnabled(info.hSubMenu, commandId, enabled))
            {
                enabled = enabled && thisEnabled;
                return true;
            }

            if (info.wID == static_cast<UINT>(commandId))
            {
                enabled = thisEnabled;
                return true;
            }
        }

        return false;
    }

    // ---- roles -------------------------------------------------------------------

    void ExecuteRole(PhotinoMenuItemRole role, Photino& window)
    {
        const HWND hwnd = window.GetHwnd();

        switch (role)
        {
            case PhotinoMenuItemRole::About:
            {
                // The system dialog, per the plan: no custom About box. Everything it draws except
                // the caption and the middle line describes Windows, so the application identity
                // and the framework version go there: the product name from the init params (the
                // same value the macOS About panel shows), not the window title.
                const PlatformString& applicationName = PhotinoApplication::Instance().GetApplicationName();
                const PlatformString& caption = applicationName.empty() ? window.GetTitle() : applicationName;
                const std::string version = std::string("PhotinoX ") + VER_STR;
                const PlatformString details = ToPlatformString(version.c_str());

                ShellAboutW(hwnd, caption.empty() ? L"PhotinoX" : caption.c_str(), details.c_str(), nullptr);
                break;
            }

            case PhotinoMenuItemRole::Quit:
                PhotinoApplication::Instance().Shutdown(0);
                break;

            case PhotinoMenuItemRole::CloseWindow:
                window.Close();
                break;

            case PhotinoMenuItemRole::MinimizeWindow:
                window.Minimize();
                break;

            case PhotinoMenuItemRole::ToggleFullScreen:
                window.SetFullScreen(!window.IsFullScreen());
                break;

            case PhotinoMenuItemRole::Reload:
                window.ReloadWebView();
                break;

            case PhotinoMenuItemRole::OpenDevTools:
                window.OpenDevTools();
                break;

            case PhotinoMenuItemRole::ZoomIn:
            {
                int zoom = 100;
                window.GetZoom(&zoom);
                window.SetZoom(zoom + 10);
                break;
            }

            case PhotinoMenuItemRole::ZoomOut:
            {
                int zoom = 100;
                window.GetZoom(&zoom);
                window.SetZoom(zoom - 10);
                break;
            }

            case PhotinoMenuItemRole::ResetZoom:
                window.SetZoom(100);
                break;

            default:
                // Every other role is either a plain command or created greyed out by
                // IsRoleUnsupported, so it never reaches this function.
                break;
        }
    }
}


bool PhotinoX::Native::SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count)
{
    WindowsApplicationState& application = PhotinoApplication::Instance().Platform();

    if (count == 0)
    {
        // Dropping the application menu leaves every window with its own menu, or with none.
        ClearMenuModel(application.mainMenuModel);
        ApplyApplicationMenuToWindows();
        return true;
    }

    if (!ValidateMenuTree(items, count))
        return false;

    FillMenuModel(application.mainMenuModel, items, count);
    ApplyApplicationMenuToWindows();

    return true;
}

bool PhotinoX::Native::SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
{
    if (!window)
        return false;

    WindowsState& platform = window->Platform();

    if (count == 0)
    {
        ClearMenuModel(platform.menuModel);
        ApplyMenuForWindow(window);
        return true;
    }

    if (!ValidateMenuTree(items, count))
        return false;

    FillMenuModel(platform.menuModel, items, count);
    ApplyMenuForWindow(window);

    return true;
}

void PhotinoX::Native::ApplyMenuForWindow(Photino* window)
{
    if (!window)
        return;

    WindowsState& platform = window->Platform();

    // Detach on a live window first: DestroyWindowMenu only frees the handles and also runs
    // from WM_NCDESTROY, so the window has to stop showing the menu before that.
    if (platform.hMenu && platform.hWnd && IsWindow(platform.hWnd))
        SetMenu(platform.hWnd, nullptr);

    DestroyWindowMenu(window);

    const MenuModel& source = !platform.menuModel.Empty()
                                  ? platform.menuModel
                                  : PhotinoApplication::Instance().Platform().mainMenuModel;

    if (source.Empty() || !platform.hWnd || !IsWindow(platform.hWnd))
        return;

    platform.hMenu = BuildMenuBar(source, platform.menuRoles);
    if (!platform.hMenu)
        return;

    platform.accelerators = BuildAccelerators(source);
    platform.hAccelerators = platform.accelerators.empty()
                                 ? nullptr
                                 : CreateAcceleratorTableW(platform.accelerators.data(),
                                                           static_cast<int>(platform.accelerators.size()));

    SetMenu(platform.hWnd, platform.hMenu);

    // SetMenu does not always recalculate the client area: force it, otherwise the WebView2
    // child keeps the old bounds and the menu bar covers the top of the page.
    SetWindowPos(platform.hWnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    DrawMenuBar(platform.hWnd);
}

void PhotinoX::Native::ApplyApplicationMenuToWindows()
{
    for (Photino* window : PhotinoApplication::Instance().Windows())
        ApplyMenuForWindow(window);
}

bool PhotinoX::Native::HandleMenuCommand(Photino* window, int32_t commandId)
{
    if (!window)
        return false;

    const WindowsState& platform = window->Platform();

    const auto found = platform.menuRoles.find(commandId);
    if (found == platform.menuRoles.end())
        return false;

    // An accelerator reaches this path for a greyed or missing item, while a click never does: the
    // menu reports neither. The state is read from the live menu, so enabling an item later needs
    // no rebuild of the accelerator table, and a command that is not in the menu does not run.
    bool enabled = false;
    if (!platform.hMenu || !TryGetMenuItemEnabled(platform.hMenu, commandId, enabled) || !enabled)
        return true;

    if (found->second != PhotinoMenuItemRole::None)
    {
        ExecuteRole(found->second, *window);
        return true;
    }

    const PhotinoMenuItemInvokedCallbackState subscription =
        PhotinoApplication::Instance().MenuItemInvokedCallback();
    if (subscription.callback)
        subscription.callback(commandId, window->CallbackState(), subscription.state);

    return true;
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
}

#endif
