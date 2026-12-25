#include "Photino.Menu.Backend.h"

#if defined(_WIN32) || defined(__linux__)

#include "Photino.Application.h"
#include "Photino.Menu.Model.h"
#include "Photino.h"

#ifdef _WIN32
#include "Photino.Application.Windows.State.h"
#include "Photino.Windows.State.h"
#else
#include "Photino.Application.Linux.State.h"
#include "Photino.Linux.State.h"
#endif

#include <utility>
#include <vector>

using namespace PhotinoX::Native;

namespace
{
#ifdef _WIN32
    using PlatformMenuState = WindowsState;
    using PlatformApplicationState = WindowsApplicationState;

    // Finds the item anywhere in the menu tree: GetMenuItemInfo only looks at the items of the
    // menu it is given, and commands live in submenus. The state is read from the live menu, so
    // enabling an item later needs no rebuild of the accelerator table. The result is true only
    // when the item is there and neither it nor any submenu above it is disabled: the keyboard
    // must not run what the menu would not offer.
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
#else
    using PlatformMenuState = LinuxState;
    using PlatformApplicationState = LinuxApplicationState;
#endif

    // Applies source to every window that shows the application menu. On failure only the
    // windows that already took the new menu are put back on fallback; the rollback is best
    // effort and its own failure is not reported.
    bool ApplyApplicationMenu(const MenuModel& source, const MenuModel& fallback)
    {
        std::vector<Photino*> appliedWindows;
        appliedWindows.reserve(PhotinoApplication::Instance().Windows().size());

        for (Photino* window : PhotinoApplication::Instance().Windows())
        {
            const PlatformMenuState& platform = window->Platform();
            if (!platform.menuModel.Empty())
                continue;

            if (!ApplyMenu(window, source))
            {
                for (Photino* applied : appliedWindows)
                    ApplyMenu(applied, fallback);

                return false;
            }

            appliedWindows.push_back(window);
        }

        return true;
    }

    void ExecuteRole(PhotinoMenuItemRole role, Photino& window)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::About:
                ShowAboutDialog(window);
                break;

            case PhotinoMenuItemRole::Quit:
                PhotinoApplication::Instance().Shutdown(0);
                break;

            case PhotinoMenuItemRole::CloseWindow:
                window.Close();
                break;

            case PhotinoMenuItemRole::MinimizeWindow:
                window.Minimize();
                break;

            case PhotinoMenuItemRole::MaximizeWindow:
                window.Maximize();
                break;

            case PhotinoMenuItemRole::ToggleFullScreen:
                window.SetFullScreen(!window.IsFullScreen());
                break;

            case PhotinoMenuItemRole::Reload:
                window.ReloadWebView();
                break;

            case PhotinoMenuItemRole::GoBack:
                window.GoBack();
                break;

            case PhotinoMenuItemRole::GoForward:
                window.GoForward();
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
} // namespace

bool PhotinoX::Native::HandleMenuCommand(Photino* window, int32_t commandId)
{
    if (!window)
        return false;

    const PlatformMenuState& platform = window->Platform();

    const auto found = platform.menuRoles.find(commandId);
    if (found == platform.menuRoles.end())
        return false;

    if (IsNavigationRole(found->second))
        RefreshNavigationRoleStates(*window);

#ifdef _WIN32
    // An accelerator reaches this path for a greyed or missing item, while a click never does: the
    // menu reports neither. The state is read from the live menu, so enabling an item later needs
    // no rebuild of the accelerator table, and a command that is not in the menu does not run.
    bool enabled = false;
    if (!platform.hMenu || !TryGetMenuItemEnabled(platform.hMenu, commandId, enabled) || !enabled)
        return true;
#endif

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

bool PhotinoX::Native::SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count)
{
    PlatformApplicationState& application = PhotinoApplication::Instance().Platform();

    if (count == 0)
    {
        // Dropping the application menu leaves every window with its own menu, or with none.
        MenuModel old;
        old.Swap(application.mainMenuModel);

        try
        {
            if (!ApplyApplicationMenu(application.mainMenuModel, old))
            {
                application.mainMenuModel.Swap(old);
                return false;
            }
        }
        catch (...)
        {
            application.mainMenuModel.Swap(old);
            return false;
        }

        return true;
    }

    if (!ValidateMenuTree(items, count))
        return false;

    MenuModel replacement;
    FillMenuModel(replacement, items, count);

    application.mainMenuModel.Swap(replacement);

    try
    {
        if (!ApplyApplicationMenu(application.mainMenuModel, replacement))
        {
            application.mainMenuModel.Swap(replacement);
            return false;
        }
    }
    catch (...)
    {
        application.mainMenuModel.Swap(replacement);
        return false;
    }

    return true;
}

bool PhotinoX::Native::SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
{
    if (!window)
        return false;

    PlatformMenuState& platform = window->Platform();

    if (count == 0)
    {
        MenuModel old;
        old.Swap(platform.menuModel);

        const MenuModel& fallback = PhotinoApplication::Instance().Platform().mainMenuModel;
        try
        {
            if (!ApplyMenu(window, fallback))
            {
                platform.menuModel.Swap(old);
                return false;
            }
        }
        catch (...)
        {
            platform.menuModel.Swap(old);
            return false;
        }

        return true;
    }

    if (!ValidateMenuTree(items, count))
        return false;

    MenuModel replacement;
    FillMenuModel(replacement, items, count);

    platform.menuModel.Swap(replacement);

    try
    {
        if (!ApplyMenu(window, platform.menuModel))
        {
            platform.menuModel.Swap(replacement);
            return false;
        }
    }
    catch (...)
    {
        platform.menuModel.Swap(replacement);
        return false;
    }

    return true;
}

bool PhotinoX::Native::SetWindowMenuItemEnabled(Photino* window, int32_t commandId, bool enabled)
{
    if (!window)
        return false;

    PlatformMenuState& platform = window->Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(platform.menuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    item->Enabled = enabled;
    UpdateLiveMenuItemEnabled(*window, commandId, *item);
    return true;
}

bool PhotinoX::Native::SetWindowMenuItemChecked(Photino* window, int32_t commandId, bool checked)
{
    if (!window)
        return false;

    PlatformMenuState& platform = window->Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(platform.menuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    item->Checked = checked;
    UpdateLiveMenuItemChecked(*window, commandId, *item);
    return true;
}

bool PhotinoX::Native::SetWindowMenuItemText(Photino* window, int32_t commandId, const char* text)
{
    if (!window)
        return false;

    PlatformMenuState& platform = window->Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(platform.menuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    if (!SetMenuModelItemText(platform.menuModel, *item, text))
        return false;

    UpdateLiveMenuItemText(*window, commandId, *item);
    return true;
}

bool PhotinoX::Native::SetApplicationMenuItemEnabled(int32_t commandId, bool enabled)
{
    PlatformApplicationState& application = PhotinoApplication::Instance().Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(application.mainMenuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    item->Enabled = enabled;

    for (Photino* window : PhotinoApplication::Instance().Windows())
    {
        const PlatformMenuState& platform = window->Platform();
        if (!platform.menuModel.Empty())
            continue;

        UpdateLiveMenuItemEnabled(*window, commandId, *item);
    }

    return true;
}

bool PhotinoX::Native::SetApplicationMenuItemChecked(int32_t commandId, bool checked)
{
    PlatformApplicationState& application = PhotinoApplication::Instance().Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(application.mainMenuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    item->Checked = checked;

    for (Photino* window : PhotinoApplication::Instance().Windows())
    {
        const PlatformMenuState& platform = window->Platform();
        if (!platform.menuModel.Empty())
            continue;

        UpdateLiveMenuItemChecked(*window, commandId, *item);
    }

    return true;
}

bool PhotinoX::Native::SetApplicationMenuItemText(int32_t commandId, const char* text)
{
    PlatformApplicationState& application = PhotinoApplication::Instance().Platform();
    PhotinoMenuItemInitParams* item = FindMenuModelItem(application.mainMenuModel, commandId);
    if (!item || IsContainerRole(item->Role))
        return false;

    if (!SetMenuModelItemText(application.mainMenuModel, *item, text))
        return false;

    for (Photino* window : PhotinoApplication::Instance().Windows())
    {
        const PlatformMenuState& platform = window->Platform();
        if (!platform.menuModel.Empty())
            continue;

        UpdateLiveMenuItemText(*window, commandId, *item);
    }

    return true;
}

bool PhotinoX::Native::ApplyMenuForWindow(Photino* window)
{
    if (!window)
        return false;

    PlatformMenuState& platform = window->Platform();
    const MenuModel& source = !platform.menuModel.Empty()
                                  ? platform.menuModel
                                  : PhotinoApplication::Instance().Platform().mainMenuModel;

    return ApplyMenu(window, source);
}

#endif
