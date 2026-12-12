#include "Photino.Linux.Menu.h"

#ifdef __linux__

#include "Photino.Application.h"
#include "Photino.Application.Linux.State.h"
#include "Photino.Linux.Internal.h"
#include "Photino.Linux.State.h"
#include "Photino.Menu.Model.h"
#include "Photino.Menu.Validation.h"
#include "Photino.Strings.h"
#include "Photino.h"
#include "version.h"

#include <string>
#include <unordered_map>
#include <utility>
#include <set>

using namespace PhotinoX::Native;

namespace
{
    // Subscription installed through PhotinoApplication_SetMenuItemInvokedCallback.
    // Main thread only: written from the export, read from HandleMenuCommand.
    struct MenuInvokedCallbackState final
    {
        PhotinoMenuItemInvokedCallback callback = nullptr;
        void* state = nullptr;
    };

    MenuInvokedCallbackState& MenuInvokedCallback()
    {
        static MenuInvokedCallbackState value;
        return value;
    }

    // Roles GTK cannot execute in v1. Editing roles could go through
    // webkit_web_view_execute_editing_command, but the menu does not track document state yet,
    // so — exactly like on Windows — they are created greyed out instead of silently doing
    // nothing. Hide/HideOthers/ShowAll/BringAllToFront are macOS concepts and ToggleDevTools is
    // not implemented on any backend.
    bool IsRoleUnsupportedOnLinux(PhotinoMenuItemRole role) noexcept
    {
        switch (role)
        {
            case PhotinoMenuItemRole::Undo:
            case PhotinoMenuItemRole::Redo:
            case PhotinoMenuItemRole::Cut:
            case PhotinoMenuItemRole::Copy:
            case PhotinoMenuItemRole::Paste:
            case PhotinoMenuItemRole::Delete:
            case PhotinoMenuItemRole::SelectAll:
            case PhotinoMenuItemRole::Hide:
            case PhotinoMenuItemRole::HideOthers:
            case PhotinoMenuItemRole::ShowAll:
            case PhotinoMenuItemRole::BringAllToFront:
            case PhotinoMenuItemRole::ToggleDevTools:// TODO
                return true;
            default:
                return false;
        }
    }

    struct ActivationContext final
    {
        Photino* window = nullptr;
        int32_t commandId = 0;
    };

    // About is shown from an idle callback rather than inside the menu item's activate
    // emission: at that moment the menu still holds its popup grab, and a window created then
    // comes up without its decorations or content. The parent is kept alive across the deferral.
    struct AboutRequest final
    {
        GtkWindow* parent = nullptr;
        std::string name;
    };

    gboolean ShowAboutDialog(gpointer data)
    {
        auto* request = static_cast<AboutRequest*>(data);

        // No explicit title: GTK uses the localized default of the dialog, so the window is not
        // stuck with an English "About" next to a translated body.
        gtk_show_about_dialog(request->parent,
                              "program-name", request->name.c_str(),
                              "version", VER_STR,
                              nullptr);

        if (request->parent)
            g_object_unref(request->parent);

        delete request;
        return G_SOURCE_REMOVE;
    }

    void ScheduleAboutDialog(Photino& window)
    {
        GtkWidget* gtkWindow = window.Platform().window;

        auto* request = new AboutRequest();
        request->parent = gtkWindow ? GTK_WINDOW(g_object_ref(gtkWindow)) : nullptr;

        // The product identity, not the window title: Windows shows Application.Name in its About
        // dialog and macOS shows the bundle name, so Linux uses the same value. The window title
        // stays as the fallback for a caller that left the application name empty.
        const PlatformString& applicationName = PhotinoApplication::Instance().GetApplicationName();
        request->name = !applicationName.empty() ? applicationName : window.GetTitle();

        if (request->name.empty())
            request->name = "PhotinoX";

        if (!g_idle_add(ShowAboutDialog, request))
        {
            if (request->parent)
                g_object_unref(request->parent);
            delete request;
        }
    }

    // Kept on the widget itself rather than in the signal closure: GTK destroys the handlers of
    // a widget being finalized, and a destroy notify in the closure runs after the instance has
    // already lost its class pointer.
    constexpr char ActivationContextKey[] = "photinox-menu-activation";

    void DestroyActivationContext(gpointer data) noexcept
    {
        delete static_cast<ActivationContext*>(data);
    }

    void OnMenuItemActivated(GtkMenuItem* item, gpointer)
    {
        const auto* context = static_cast<const ActivationContext*>(
            g_object_get_data(G_OBJECT(item), ActivationContextKey));

        if (!context || !context->window)
            return;

        HandleMenuCommand(context->window, context->commandId);
    }

    // ---- accelerators ------------------------------------------------------------

    guint ShortcutKeyval(const std::string& value) noexcept
    {
        if (value.empty())
            return 0;

        if (value.size() == 1)
            return gdk_unicode_to_keyval(static_cast<guint32>(static_cast<unsigned char>(LowerAscii(value[0]))));

        if (EqualsAsciiIgnoreCase(value, "enter")) return GDK_KEY_Return;
        if (EqualsAsciiIgnoreCase(value, "tab")) return GDK_KEY_Tab;
        if (EqualsAsciiIgnoreCase(value, "escape")) return GDK_KEY_Escape;
        if (EqualsAsciiIgnoreCase(value, "space")) return GDK_KEY_space;
        if (EqualsAsciiIgnoreCase(value, "backspace")) return GDK_KEY_BackSpace;
        if (EqualsAsciiIgnoreCase(value, "delete")) return GDK_KEY_Delete;
        if (EqualsAsciiIgnoreCase(value, "insert")) return GDK_KEY_Insert;
        if (EqualsAsciiIgnoreCase(value, "left")) return GDK_KEY_Left;
        if (EqualsAsciiIgnoreCase(value, "right")) return GDK_KEY_Right;
        if (EqualsAsciiIgnoreCase(value, "up")) return GDK_KEY_Up;
        if (EqualsAsciiIgnoreCase(value, "down")) return GDK_KEY_Down;
        if (EqualsAsciiIgnoreCase(value, "home")) return GDK_KEY_Home;
        if (EqualsAsciiIgnoreCase(value, "end")) return GDK_KEY_End;
        if (EqualsAsciiIgnoreCase(value, "pageup")) return GDK_KEY_Page_Up;
        if (EqualsAsciiIgnoreCase(value, "pagedown")) return GDK_KEY_Page_Down;
        if (EqualsAsciiIgnoreCase(value, "plus")) return GDK_KEY_plus;
        if (EqualsAsciiIgnoreCase(value, "minus")) return GDK_KEY_minus;

        // f1..f24: the validator already rejected everything else, so this cannot overflow.
        if (value.size() >= 2 && LowerAscii(value[0]) == 'f')
        {
            guint number = 0;
            for (size_t index = 1; index < value.size(); ++index)
                number = (number * 10) + static_cast<guint>(value[index] - '0');

            if (number >= 1 && number <= 24)
                return static_cast<guint>(GDK_KEY_F1) + number - 1;
        }

        return 0;
    }

    guint ShortcutModifiers(PhotinoMenuShortcutModifiers modifiers) noexcept
    {
        guint result = 0;

        // Primary is Control on Linux, like on Windows.
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Control) ||
            HasModifier(modifiers, PhotinoMenuShortcutModifiers::Primary))
            result |= GDK_CONTROL_MASK;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Shift))
            result |= GDK_SHIFT_MASK;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Alt))
            result |= GDK_MOD1_MASK;

        // Meta is not mapped: on Wayland Super belongs to the compositor, on X11 it may be
        // grabbed as well, so an accelerator with it would be a promise the backend cannot keep.

        return result;
    }

    PhotinoMenuShortcutModifiers EffectiveShortcutModifiers(const PhotinoMenuItemInitParams& item) noexcept
    {
        if (item.ShortcutKey && *item.ShortcutKey)
            return item.ShortcutModifiers;

        return DefaultRoleShortcut(item.Role).Modifiers;
    }

    const char* EffectiveShortcutKey(const PhotinoMenuItemInitParams& item) noexcept
    {
        if (item.ShortcutKey && *item.ShortcutKey)
            return item.ShortcutKey;

        return DefaultRoleShortcut(item.Role).Key;
    }

    // ---- building ----------------------------------------------------------------

    using UsedAccelerators = std::set<std::pair<guint, guint>>;

    void ApplyItemState(GtkWidget* widget, const PhotinoMenuItemInitParams& item) noexcept
    {
        if (!item.Enabled || IsRoleUnsupportedOnLinux(item.Role))
            gtk_widget_set_sensitive(widget, FALSE);
    }

    void ConnectActivation(GtkWidget* widget, Photino* window, int32_t commandId)
    {
        auto* context = new ActivationContext{window, commandId};
        g_object_set_data_full(G_OBJECT(widget), ActivationContextKey, context, DestroyActivationContext);
        g_signal_connect(widget, "activate", G_CALLBACK(OnMenuItemActivated), nullptr);
    }

    // The menu bar sits above the web view, so it receives the presses and motion that the
    // chromeless resize handlers on the window never see. Asking the shared hit-test first keeps
    // the edge and corner strips resizable and leaves the rest of the menu bar to GTK.
    gboolean OnMenuBarButtonPress(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        auto* window = static_cast<Photino*>(self);
        return TryBeginWindowResizeFromChild(window, widget, event) ? TRUE : FALSE;
    }

    gboolean OnMenuBarMotion(GtkWidget* widget, GdkEventMotion* event, gpointer self)
    {
        TryUpdateWindowResizeCursorFromChild(static_cast<Photino*>(self), widget, event);
        return FALSE;
    }

    void AddAccelerator(GtkWidget* widget, const PhotinoMenuItemInitParams& item,
                        GtkAccelGroup* accelGroup, UsedAccelerators& used)
    {
        if (!accelGroup)
            return;

        const char* key = EffectiveShortcutKey(item);
        if (!key || *key == '\0')
            return;

        const guint keyval = ShortcutKeyval(key);
        if (!keyval)
            return;

        const guint modifiers = ShortcutModifiers(EffectiveShortcutModifiers(item));

        // GTK complains about a second widget bound to the same combination, and the model does
        // not forbid duplicates: keep the first one, the same way an accelerator table would.
        if (!used.emplace(keyval, modifiers).second)
            return;

        gtk_widget_add_accelerator(widget, "activate", accelGroup, keyval,
                                   static_cast<GdkModifierType>(modifiers), GTK_ACCEL_VISIBLE);
    }

    const char* ItemText(const PhotinoMenuItemInitParams& item) noexcept
    {
        return item.Text ? item.Text : "";
    }

    GtkWidget* BuildCommandItem(const PhotinoMenuItemInitParams& item, Photino* window,
                                std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                                GtkAccelGroup* accelGroup, UsedAccelerators& used)
    {
        GtkWidget* widget = nullptr;

        if (item.Checked)
        {
            widget = gtk_check_menu_item_new_with_label(ItemText(item));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(widget), TRUE);
        }
        else
        {
            widget = gtk_menu_item_new_with_label(ItemText(item));
        }

        ApplyItemState(widget, item);
        roles[item.CommandId] = item.Role;
        ConnectActivation(widget, window, item.CommandId);
        AddAccelerator(widget, item, accelGroup, used);

        return widget;
    }

    void AppendChildren(GtkWidget* menu, const MenuModel& model, int32_t parentIndex, Photino* window,
                        std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                        GtkAccelGroup* accelGroup, UsedAccelerators& used)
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
                    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
                    break;

                case PhotinoMenuItemType::Submenu:
                {
                    GtkWidget* submenuItem = gtk_menu_item_new_with_label(ItemText(item));
                    GtkWidget* submenu = gtk_menu_new();

                    AppendChildren(submenu, model, index, window, roles, accelGroup, used);

                    gtk_menu_item_set_submenu(GTK_MENU_ITEM(submenuItem), submenu);
                    ApplyItemState(submenuItem, item);
                    roles[item.CommandId] = item.Role;
                    gtk_menu_shell_append(GTK_MENU_SHELL(menu), submenuItem);
                    break;
                }

                case PhotinoMenuItemType::Command:
                    gtk_menu_shell_append(GTK_MENU_SHELL(menu),
                                          BuildCommandItem(item, window, roles, accelGroup, used));
                    break;

                default:
                    break;
            }
        }
    }

    GtkWidget* BuildMenuBar(const MenuModel& model, Photino* window,
                            std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                            GtkAccelGroup* accelGroup)
    {
        GtkWidget* menuBar = gtk_menu_bar_new();
        if (!menuBar)
            return nullptr;

        UsedAccelerators used;
        const int32_t count = static_cast<int32_t>(model.Items.size());

        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = model.Items[index];
            if (item.ParentIndex != -1)
                continue;

            // A separator has no meaning in a menu bar.
            if (item.Type == PhotinoMenuItemType::Separator)
                continue;

            if (item.Type == PhotinoMenuItemType::Submenu)
            {
                GtkWidget* menuItem = gtk_menu_item_new_with_label(ItemText(item));
                GtkWidget* submenu = gtk_menu_new();

                AppendChildren(submenu, model, index, window, roles, accelGroup, used);

                gtk_menu_item_set_submenu(GTK_MENU_ITEM(menuItem), submenu);
                ApplyItemState(menuItem, item);
                roles[item.CommandId] = item.Role;
                gtk_menu_shell_append(GTK_MENU_SHELL(menuBar), menuItem);
                continue;
            }

            // A menu bar has no clickable top-level button: a top-level Command becomes a
            // one-item submenu with the same text, id and role, so the item still runs and keeps
            // its accelerator. Same choice as the Win32 backend.
            GtkWidget* menuItem = gtk_menu_item_new_with_label(ItemText(item));
            GtkWidget* submenu = gtk_menu_new();

            gtk_menu_shell_append(GTK_MENU_SHELL(submenu),
                                  BuildCommandItem(item, window, roles, accelGroup, used));

            gtk_menu_item_set_submenu(GTK_MENU_ITEM(menuItem), submenu);
            ApplyItemState(menuItem, item);
            gtk_menu_shell_append(GTK_MENU_SHELL(menuBar), menuItem);
        }

        return menuBar;
    }

    // ---- container ---------------------------------------------------------------

    // The menu bar needs a container next to the web view. It is created on demand so a window
    // without a menu keeps the web view as the direct child of the window, which is what the
    // chromeless drag/resize code and the transparency setup were written against.
    bool EnsureMenuContainer(Photino& window)
    {
        LinuxState& platform = window.Platform();

        if (platform.menuContainer)
            return true;

        if (!platform.window || !platform.webview)
            return false;

        GtkWidget* container = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        if (!container)
            return false;

        // The window owns the only reference to the web view: removing it from the container
        // finalizes the widget and leaves platform.webview dangling. Keep it alive while it
        // changes parents.
        GtkWidget* webview = platform.webview;
        const bool reparenting = gtk_widget_get_parent(webview) == platform.window;

        if (reparenting)
        {
            g_object_ref(webview);
            gtk_container_remove(GTK_CONTAINER(platform.window), webview);
        }

        gtk_container_add(GTK_CONTAINER(platform.window), container);
        gtk_box_pack_start(GTK_BOX(container), webview, TRUE, TRUE, 0);

        if (reparenting)
            g_object_unref(webview);

        if (gtk_widget_get_visible(platform.window))
        {
            gtk_widget_show(container);
            gtk_widget_show(webview);
        }

        platform.menuContainer = container;
        return true;
    }

    // Puts the web view back as the direct child of the window once no menu is left, so the
    // hierarchy returns to the one windows without a menu always have.
    void ReleaseMenuContainer(Photino& window)
    {
        LinuxState& platform = window.Platform();

        if (!platform.menuContainer || !platform.window || !platform.webview)
            return;

        GtkWidget* container = platform.menuContainer;
        GtkWidget* webview = platform.webview;

        // Both widgets lose their parent here, and the parent holds the only reference: the box
        // would be finalized by the removal from the window before it can be destroyed.
        g_object_ref(container);
        g_object_ref(webview);

        if (gtk_widget_get_parent(webview) == container)
            gtk_container_remove(GTK_CONTAINER(container), webview);

        if (gtk_widget_get_parent(container) == platform.window)
            gtk_container_remove(GTK_CONTAINER(platform.window), container);

        gtk_container_add(GTK_CONTAINER(platform.window), webview);

        if (gtk_widget_get_visible(platform.window))
            gtk_widget_show(webview);

        // The web view changed parents, so the window has to lay the hierarchy out again.
        gtk_widget_queue_resize(platform.window);

        g_object_unref(webview);

        gtk_widget_destroy(container);
        g_object_unref(container);

        platform.menuContainer = nullptr;
    }

    // ---- roles -------------------------------------------------------------------

    void ExecuteRole(PhotinoMenuItemRole role, Photino& window)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::About:
                // The toolkit dialog, per the plan: no custom About window. Windows uses the
                // window title for the same purpose, so Linux does too.
                ScheduleAboutDialog(window);
                break;

            case PhotinoMenuItemRole::Quit:
                PhotinoApplication::Instance().Shutdown(0);
                break;

            case PhotinoMenuItemRole::CloseWindow:
                window.Close();
                break;

            case PhotinoMenuItemRole::MinimizeWindow:
                // Through the window method, not gtk_window_iconify directly: Minimize() also
                // records the logical state, which IsMinimized() reports while the compositor
                // has not delivered the iconified state yet.
                window.Minimize();
                break;

            case PhotinoMenuItemRole::ToggleFullScreen:
            {
                bool fullScreen = false;
                window.GetFullScreen(&fullScreen);
                window.SetFullScreen(!fullScreen);
                break;
            }

            case PhotinoMenuItemRole::Reload:
                window.ReloadWebView();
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
                // IsRoleUnsupportedOnLinux, so it never reaches this function.
                break;
        }
    }
}

void PhotinoX::Native::SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
{
    MenuInvokedCallback().callback = callback;
    MenuInvokedCallback().state = state;
}

bool PhotinoX::Native::SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count)
{
    LinuxApplicationState& application = PhotinoApplication::Instance().Platform();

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

    LinuxState& platform = window->Platform();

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

    LinuxState& platform = window->Platform();

    DestroyWindowMenu(window);

    const MenuModel& source = !platform.menuModel.Empty()
                                  ? platform.menuModel
                                  : PhotinoApplication::Instance().Platform().mainMenuModel;

    if (source.Empty() || !platform.window)
    {
        ReleaseMenuContainer(*window);
        return;
    }

    if (!EnsureMenuContainer(*window))
        return;

    GtkAccelGroup* accelGroup = gtk_accel_group_new();
    if (!accelGroup)
        return;

    GtkWidget* menuBar = BuildMenuBar(source, window, platform.menuRoles, accelGroup);
    if (!menuBar)
    {
        g_object_unref(accelGroup);
        return;
    }

    gtk_box_pack_start(GTK_BOX(platform.menuContainer), menuBar, FALSE, FALSE, 0);
    gtk_box_reorder_child(GTK_BOX(platform.menuContainer), menuBar, 0);
    gtk_widget_show_all(menuBar);

    // Connected unconditionally: the window is not visible yet when the menu is installed for
    // the first time, so CanBeginResize() is still false here. Both handlers re-check it and
    // otherwise leave the event to GTK.
    gtk_widget_add_events(menuBar, GDK_BUTTON_PRESS_MASK | GDK_POINTER_MOTION_MASK);
    g_signal_connect(menuBar, "button-press-event", G_CALLBACK(OnMenuBarButtonPress), window);
    g_signal_connect(menuBar, "motion-notify-event", G_CALLBACK(OnMenuBarMotion), window);

    gtk_window_add_accel_group(GTK_WINDOW(platform.window), accelGroup);

    platform.accelGroup = accelGroup;
    platform.menuBar = menuBar;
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

    const LinuxState& platform = window->Platform();

    const auto found = platform.menuRoles.find(commandId);
    if (found == platform.menuRoles.end())
        return false;

    if (found->second != PhotinoMenuItemRole::None)
    {
        ExecuteRole(found->second, *window);
        return true;
    }

    const MenuInvokedCallbackState& subscription = MenuInvokedCallback();
    if (subscription.callback)
        subscription.callback(subscription.state, window->CallbackState(), commandId);

    return true;
}

void PhotinoX::Native::DestroyWindowMenu(Photino* window) noexcept
{
    if (!window)
        return;

    LinuxState& platform = window->Platform();

    // The widgets go first: GTK detaches the accelerator closures of a destroyed item, so the
    // group does not hold accelerators that point at widgets already gone.
    if (platform.menuBar && GTK_IS_WIDGET(platform.menuBar))
        gtk_widget_destroy(platform.menuBar);

    platform.menuBar = nullptr;

    if (platform.accelGroup)
    {
        if (platform.window && GTK_IS_WINDOW(platform.window))
            gtk_window_remove_accel_group(GTK_WINDOW(platform.window), platform.accelGroup);

        // The window holds its own reference; this one was taken when the group was created.
        g_object_unref(platform.accelGroup);
        platform.accelGroup = nullptr;
    }

    platform.menuRoles.clear();
}

void PhotinoX::Native::ReleaseWindowMenu(Photino* window) noexcept
{
    if (!window)
        return;

    LinuxState& platform = window->Platform();

    // No widget work here: the window and its children are being destroyed and GTK owns them.
    // Only the reference taken by gtk_accel_group_new() has to go back; the window releases its
    // own one while it is finalized, so the group must not be detached from it here.
    if (platform.accelGroup)
    {
        g_object_unref(platform.accelGroup);
        platform.accelGroup = nullptr;
    }

    platform.menuBar = nullptr;
    platform.menuContainer = nullptr;
    platform.menuRoles.clear();
}

#endif
