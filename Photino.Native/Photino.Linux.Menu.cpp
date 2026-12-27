#include "Photino.Linux.Menu.h"

#ifdef __linux__

#include "Photino.Application.h"
#include "Photino.Application.Linux.State.h"
#include "Photino.Linux.Internal.h"
#include "Photino.Linux.State.h"
#include "Photino.Menu.Backend.h"
#include "Photino.Menu.Model.h"
#include "Photino.Strings.h"
#include "Photino.h"
#include "version.h"

#include <string>
#include <unordered_map>
#include <utility>
#include <set>
#include <vector>

using namespace PhotinoX::Native;

namespace
{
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

    gboolean ShowAboutDialogIdle(gpointer data)
    {
        auto* request = static_cast<AboutRequest*>(data);

        // No explicit title: GTK uses the localized default of the dialog, so the window is not
        // stuck with an English "About" next to a translated body.
        //
        // VER_STR is the framework version, not the application's, and GTK shows "version" as the
        // program's own, so it goes to "comments" labelled like the Windows details line.
        const std::string frameworkVersion = std::string("PhotinoX ") + VER_STR;

        gtk_show_about_dialog(request->parent,
                              "program-name", request->name.c_str(),
                              "comments", frameworkVersion.c_str(),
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
        // dialog and macOS shows the bundle name, so Linux uses the same value.
        const PlatformString& applicationName = PhotinoApplication::Instance().GetApplicationName();
        request->name = !applicationName.empty() ? applicationName : "PhotinoX";

        if (!g_idle_add(ShowAboutDialogIdle, request))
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

    // Marks a screen that already received the menu bar background provider.
    constexpr char MenuBarBackgroundKey[] = "photinox-menubar-background";

    // Points a top-level Command to the one-item wrapper the menu bar created for it.
    constexpr char TopLevelCommandContainerKey[] = "photinox-top-level-command-container";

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

    const char* ItemText(const PhotinoMenuItemInitParams& item) noexcept
    {
        return item.Text ? item.Text : "";
    }

    // ---- building ----------------------------------------------------------------

    using UsedAccelerators = std::set<std::pair<guint, guint>>;

    void ApplyItemState(GtkWidget* widget, const PhotinoMenuItemInitParams& item) noexcept
    {
        gtk_widget_set_sensitive(widget, item.Enabled && IsRoleSupported(item.Role) ? TRUE : FALSE);
    }

    void ConnectActivation(GtkWidget* widget, Photino* window, int32_t commandId)
    {
        auto* context = new ActivationContext{window, commandId};
        g_object_set_data_full(G_OBJECT(widget), ActivationContextKey, context, DestroyActivationContext);
        g_signal_connect(widget, "activate", G_CALLBACK(OnMenuItemActivated), nullptr);
    }

    // The menu bar sits above the web view, so it receives the presses and motion that the
    // chromeless resize handlers on the window never see. Asking the shared hit-test first keeps
    // the edge and corner strips resizable and leaves the rest of the menu bar to GTK. Events
    // aimed at a menu item (the border strips overlap the top of the first item) stay with GTK
    // so clicking a label still opens the menu.
    bool IsMenuBarBackgroundEvent(GtkWidget* widget, GdkEvent* event) noexcept
    {
        return gtk_get_event_widget(event) == widget;
    }

    gboolean OnMenuBarButtonPress(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        auto* window = static_cast<Photino*>(self);
        if (!IsMenuBarBackgroundEvent(widget, reinterpret_cast<GdkEvent*>(event)))
            return FALSE;

        if (TryBeginWindowResizeFromChild(window, widget, event))
            return TRUE;

        // The strip acts as a title bar: GTK already moves the window from it, so the double
        // click has to toggle the window state here, the same way the drag region of the web
        // view does.
        if (event->type == GDK_2BUTTON_PRESS)
        {
            if (window->IsMaximized())
                window->Restore();
            else
                window->Maximize();

            return TRUE;
        }

        return FALSE;
    }

    gboolean OnMenuBarMotion(GtkWidget* widget, GdkEventMotion* event, gpointer self)
    {
        if (!IsMenuBarBackgroundEvent(widget, reinterpret_cast<GdkEvent*>(event)))
            return FALSE;

        TryUpdateWindowResizeCursorFromChild(static_cast<Photino*>(self), widget, event);
        return FALSE;
    }

    void AddAccelerator(GtkWidget* widget, const PhotinoMenuItemInitParams& item,
                        GtkAccelGroup* accelGroup, UsedAccelerators& used)
    {
        if (!accelGroup)
            return;

        const PhotinoMenuRoleShortcut effective = EffectiveShortcut(item);
        const char* key = effective.Key;
        if (!key || *key == '\0')
            return;

        const guint keyval = ShortcutKeyval(key);
        if (!keyval)
            return;

        const guint modifiers = ShortcutModifiers(effective.Modifiers);

        // GTK complains about a second widget bound to the same combination, and the model does
        // not forbid duplicates: keep the first one, the same way an accelerator table would.
        if (!used.emplace(keyval, modifiers).second)
            return;

        gtk_widget_add_accelerator(widget, "activate", accelGroup, keyval,
                                   static_cast<GdkModifierType>(modifiers), GTK_ACCEL_VISIBLE);
    }

    void OnMenuMap(GtkWidget*, gpointer self)
    {
        if (auto* window = static_cast<Photino*>(self))
            RefreshNavigationRoleStates(*window);
    }

    GtkWidget* BuildCommandItem(const PhotinoMenuItemInitParams& item, Photino* window,
                                std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                                std::unordered_map<int32_t, GtkWidget*>& items,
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
        items[item.CommandId] = widget;
        ConnectActivation(widget, window, item.CommandId);
        AddAccelerator(widget, item, accelGroup, used);

        return widget;
    }

    void AppendChildren(GtkWidget* menu, const MenuModel& model, int32_t parentIndex, Photino* window,
                        std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                        std::unordered_map<int32_t, GtkWidget*>& items,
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
                    g_signal_connect(submenu, "map", G_CALLBACK(OnMenuMap), window);

                    AppendChildren(submenu, model, index, window, roles, items, accelGroup, used);

                    gtk_menu_item_set_submenu(GTK_MENU_ITEM(submenuItem), submenu);
                    ApplyItemState(submenuItem, item);
                    roles[item.CommandId] = item.Role;
                    items[item.CommandId] = submenuItem;
                    gtk_menu_shell_append(GTK_MENU_SHELL(menu), submenuItem);
                    break;
                }

                case PhotinoMenuItemType::Command:
                    gtk_menu_shell_append(GTK_MENU_SHELL(menu),
                                          BuildCommandItem(item, window, roles, items, accelGroup, used));
                    break;

                default:
                    break;
            }
        }
    }

    GtkWidget* BuildMenuBar(const MenuModel& model, Photino* window,
                            std::unordered_map<int32_t, PhotinoMenuItemRole>& roles,
                            std::unordered_map<int32_t, GtkWidget*>& items,
                            GtkAccelGroup* accelGroup)
    {
        GtkWidget* menuBar = gtk_menu_bar_new();
        if (!menuBar)
            return nullptr;

        EnsureMenuBarBackground(gtk_widget_get_screen(menuBar));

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
                g_signal_connect(submenu, "map", G_CALLBACK(OnMenuMap), window);

                AppendChildren(submenu, model, index, window, roles, items, accelGroup, used);

                gtk_menu_item_set_submenu(GTK_MENU_ITEM(menuItem), submenu);
                ApplyItemState(menuItem, item);
                roles[item.CommandId] = item.Role;
                items[item.CommandId] = menuItem;
                gtk_menu_shell_append(GTK_MENU_SHELL(menuBar), menuItem);
                continue;
            }

            // A menu bar has no clickable top-level button: a top-level Command becomes a
            // one-item submenu with the same text, id and role, so the item still runs and keeps
            // its accelerator. Same choice as the Win32 backend.
            GtkWidget* menuItem = gtk_menu_item_new_with_label(ItemText(item));
            GtkWidget* submenu = gtk_menu_new();
            g_signal_connect(submenu, "map", G_CALLBACK(OnMenuMap), window);
            GtkWidget* commandWidget = BuildCommandItem(item, window, roles, items, accelGroup, used);

            gtk_menu_shell_append(GTK_MENU_SHELL(submenu), commandWidget);
            gtk_menu_item_set_submenu(GTK_MENU_ITEM(menuItem), submenu);
            g_object_set_data(G_OBJECT(commandWidget), TopLevelCommandContainerKey, menuItem);
            ApplyItemState(menuItem, item);
            gtk_menu_shell_append(GTK_MENU_SHELL(menuBar), menuItem);
        }

        return menuBar;
    }

    // ---- runtime state -----------------------------------------------------------

    // A top-level Command is shown as a one-item submenu: the menu bar draws the container's
    // label and sensitivity, while the command itself lives inside. Returns the container for
    // such a command, or nullptr for any other item.
    GtkWidget* TopLevelCommandContainer(GtkWidget* widget)
    {
        if (!widget)
            return nullptr;

        // Only the command recorded by BuildMenuBar() owns a wrapper: an ordinary command
        // inside a top-level submenu must update on its own.
        GtkWidget* container = static_cast<GtkWidget*>(
            g_object_get_data(G_OBJECT(widget), TopLevelCommandContainerKey));

        if (!container || !GTK_IS_MENU_ITEM(container))
            return nullptr;

        return container;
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
} // namespace

namespace PhotinoX::Native
{
    void RefreshNavigationRoleStates(Photino& window)
    {
        LinuxState& platform = window.Platform();
        if (!platform.menuBar)
            return;

        for (const auto& entry : platform.menuRoles)
        {
            const PhotinoMenuItemRole role = entry.second;
            if (!IsNavigationRole(role))
                continue;

            const auto widget = platform.menuItems.find(entry.first);
            if (widget == platform.menuItems.end() || !widget->second || !GTK_IS_WIDGET(widget->second))
                continue;

            const PhotinoMenuItemInitParams* item = FindMenuModelItem(platform.menuModel, entry.first);
            const bool baseEnabled = !item || (item->Enabled && IsRoleSupported(role));
            const bool available = IsNavigationRoleAvailable(window, role);
            const gboolean sensitive = baseEnabled && available ? TRUE : FALSE;
            gtk_widget_set_sensitive(widget->second, sensitive);

            if (GtkWidget* container = TopLevelCommandContainer(widget->second))
                gtk_widget_set_sensitive(container, sensitive);
        }
    }

    void UpdateLiveMenuItemEnabled(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        LinuxState& platform = window.Platform();
        if (!platform.menuBar)
            return;

        const auto found = platform.menuItems.find(commandId);
        if (found == platform.menuItems.end() || !found->second)
            return;

        const gboolean sensitive = item.Enabled && IsRoleSupported(item.Role) ? TRUE : FALSE;
        gtk_widget_set_sensitive(found->second, sensitive);

        if (GtkWidget* container = TopLevelCommandContainer(found->second))
            gtk_widget_set_sensitive(container, sensitive);
    }

    void UpdateLiveMenuItemChecked(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        LinuxState& platform = window.Platform();
        if (!platform.menuBar)
            return;

        const auto found = platform.menuItems.find(commandId);
        if (found == platform.menuItems.end() || !found->second)
            return;

        if (GTK_IS_CHECK_MENU_ITEM(found->second))
        {
            // gtk_check_menu_item_set_active() emits "activate" as well as "toggled": without
            // blocking our handler a programmatic check update re-enters the item command.
            g_signal_handlers_block_by_func(found->second,
                                            reinterpret_cast<gpointer>(OnMenuItemActivated), nullptr);
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(found->second), item.Checked ? TRUE : FALSE);
            g_signal_handlers_unblock_by_func(found->second,
                                              reinterpret_cast<gpointer>(OnMenuItemActivated), nullptr);
            return;
        }

        if (!item.Checked)
            return;

        // A plain GtkMenuItem cannot draw a check mark: the menu is rebuilt from the model,
        // which creates the check item for the new state.
        ApplyMenuForWindow(&window);
    }

    void UpdateLiveMenuItemText(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item)
    {
        LinuxState& platform = window.Platform();
        if (!platform.menuBar)
            return;

        const auto found = platform.menuItems.find(commandId);
        if (found == platform.menuItems.end() || !found->second)
            return;

        gtk_menu_item_set_label(GTK_MENU_ITEM(found->second), ItemText(item));

        if (GtkWidget* container = TopLevelCommandContainer(found->second))
            gtk_menu_item_set_label(GTK_MENU_ITEM(container), ItemText(item));
    }

    void ShowAboutDialog(Photino& window)
    {
        // The toolkit dialog, per the plan: no custom About window. Windows uses the
        // window title for the same purpose, so Linux does too.
        ScheduleAboutDialog(window);
    }

    // Builds the menu from source and installs it on the window. The old menu is replaced only
    // after the new tree is complete, so a failed build leaves the menu on screen untouched.
    bool ApplyMenu(Photino* window, const MenuModel& source)
    {
        if (!window)
            return false;

        LinuxState& platform = window->Platform();

        if (source.Empty() || !platform.window)
        {
            DestroyWindowMenu(window);
            ReleaseMenuContainer(*window);
            return true;
        }

        const bool hadContainer = platform.menuContainer != nullptr;

        if (!EnsureMenuContainer(*window))
            return false;

        GtkAccelGroup* accelGroup = gtk_accel_group_new();
        if (!accelGroup)
        {
            if (!hadContainer)
                ReleaseMenuContainer(*window);
            return false;
        }

        std::unordered_map<int32_t, PhotinoMenuItemRole> roles;
        std::unordered_map<int32_t, GtkWidget*> items;

        GtkWidget* menuBar = BuildMenuBar(source, window, roles, items, accelGroup);
        if (!menuBar)
        {
            g_object_unref(accelGroup);
            if (!hadContainer)
                ReleaseMenuContainer(*window);
            return false;
        }

        // The new tree is complete: only now the old menu is replaced, so a failed build leaves
        // the menu on screen untouched.
        DestroyWindowMenu(window);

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
        platform.menuRoles = std::move(roles);
        platform.menuItems = std::move(items);
        RefreshNavigationRoleStates(*window);
        return true;
    }
}

void PhotinoX::Native::EnsureMenuBarBackground(GdkScreen* screen)
{
    if (!screen)
        return;

    if (g_object_get_data(G_OBJECT(screen), MenuBarBackgroundKey))
        return;

    // Themes are free to leave the menu bar unpainted (Yaru does), and then a chromeless window
    // has no surface behind the strip: the items float over the page. Fallback priority keeps the
    // theme's own styling and an application's provider ahead of this one, and only the background
    // is set, so the menu height does not change.
    static GtkCssProvider* const provider = []() noexcept
    {
        GtkCssProvider* created = gtk_css_provider_new();
        gtk_css_provider_load_from_data(created, "menubar { background-color: @theme_bg_color; }",
                                        -1, nullptr);
        return created;
    }();

    gtk_style_context_add_provider_for_screen(screen, GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_FALLBACK);
    g_object_set_data(G_OBJECT(screen), MenuBarBackgroundKey, GINT_TO_POINTER(1));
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
    platform.menuItems.clear();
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
    platform.menuItems.clear();
}

#endif
