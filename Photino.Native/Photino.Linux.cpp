#include "Photino.h"
#include "Photino.Dialog.h"
#include "Photino.Application.h"
#include "Photino.Geometry.h"
#include "Photino.Linux.Debug.h"
#include "Photino.Linux.Internal.h"
#include "Photino.Linux.Menu.h"
#include "Photino.Linux.State.h"

#include <algorithm>
#include <cassert>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <string>

#include <X11/Xlib.h>
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif

#ifdef __GLIBC__
#include <gnu/libc-version.h>
#endif

using namespace PhotinoX::Native;

namespace
{
    gboolean on_configure_event(GtkWidget* widget, GdkEvent* event, gpointer self)
    {
        if (!event) return FALSE;

        if (event->type == GDK_CONFIGURE)
        {
            auto instance = static_cast<Photino*>(self);
            if (!instance) return FALSE;

            PHOTINO_LINUX_LOG(
                "[linux-event] configure x=%d y=%d width=%d height=%d\n",
                event->configure.x,
                event->configure.y,
                event->configure.width,
                event->configure.height);

            instance->HandleConfigureEvent(
                event->configure.x,
                event->configure.y,
                event->configure.width,
                event->configure.height);
        }

        return FALSE;
    }

    gboolean on_window_state_event(GtkWidget* widget, GdkEventWindowState* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance || !event) return FALSE;

        PHOTINO_LINUX_LOG(
            "[linux-event] window-state changed=0x%x new=0x%x\n",
            static_cast<unsigned int>(event->changed_mask),
            static_cast<unsigned int>(event->new_window_state));

        if (event->changed_mask & (GDK_WINDOW_STATE_FULLSCREEN |
                                   GDK_WINDOW_STATE_MAXIMIZED |
                                   GDK_WINDOW_STATE_ICONIFIED |
                                   GDK_WINDOW_STATE_FOCUSED))
        {
            instance->HandleWindowStateEvent();
        }

        return FALSE;
    }

    gboolean on_widget_deleted(GtkWidget* widget, GdkEvent* event, gpointer self)
    {
        if (PhotinoApplication::Instance().IsShuttingDown()) return FALSE;

        auto instance = static_cast<Photino*>(self);
        if (!instance) return FALSE;

        bool doNotClose = instance->InvokeClosing();
        return doNotClose ? TRUE : FALSE;
    }

    void on_widget_destroyed(GtkWidget* widget, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance) return;

        instance->InvokeClosed();

        delete instance;
    }

    gboolean on_focus_in_event(GtkWidget* widget, GdkEvent* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance) return FALSE;

        if (!instance->Platform().suppressWindowCallbacks)
            instance->InvokeFocusIn();

        return FALSE;
    }

    gboolean on_focus_out_event(GtkWidget* widget, GdkEvent* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance) return FALSE;

        if (!instance->Platform().suppressWindowCallbacks)
            instance->InvokeFocusOut();

        return FALSE;
    }

    void on_webview_size_allocate(GtkWidget* widget, GdkRectangle* allocation, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);

        if (!instance || !widget || !allocation)
            return;

        instance->UpdateWebViewInputShape();
    }

    bool IsInChromelessDragRegion(Photino* instance, GtkWidget* widget, GdkEventButton* event)
    {
        if (!instance || !widget || !event)
            return false;

        const int webViewWidth = gtk_widget_get_allocated_width(widget);
        const int webViewHeight = gtk_widget_get_allocated_height(widget);
        const int x = static_cast<int>(event->x);
        const int y = static_cast<int>(event->y);

        const auto& settings = instance->Platform().chromelessSettings;

        const int resizeBorder = instance->CanBeginResize()
                                     ? (std::max)(0, settings.ResizeBorderThickness)
                                     : 0;

        if (x < resizeBorder || x >= webViewWidth - resizeBorder ||
            y < resizeBorder || y >= webViewHeight - resizeBorder)
        {
            return false;
        }

        if (IsInAnyLayoutRegion(settings.Regions.NoDrag, x, y, webViewWidth, webViewHeight))
            return false;

        return IsInAnyLayoutRegion(settings.Regions.Drag, x, y, webViewWidth, webViewHeight);
    }

    gboolean on_webview_button_press_event(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);

        if (!instance || !widget || !event)
            return FALSE;

        if (event->button != GDK_BUTTON_PRIMARY)
            return FALSE;

        if (!IsInChromelessDragRegion(instance, widget, event))
            return FALSE;

        if (event->type == GDK_2BUTTON_PRESS)
        {
            if (instance->IsMaximized())
                instance->Restore();
            else
                instance->Maximize();

            return TRUE;
        }

        if (!instance->CanBeginDrag())
            return FALSE;

        auto& platform = instance->Platform();

        gtk_window_begin_move_drag(
            GTK_WINDOW(platform.window),
            event->button,
            static_cast<int>(event->x_root),
            static_cast<int>(event->y_root),
            event->time);

        return TRUE;
    }

    gboolean on_button_press_event(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);

        if (!instance || !widget || !event)
            return FALSE;

        if (event->button != GDK_BUTTON_PRIMARY)
            return FALSE;

        if (!instance->CanBeginResize())
            return FALSE;

        const int width = gtk_widget_get_allocated_width(widget);
        const int height = gtk_widget_get_allocated_height(widget);

        auto& platform = instance->Platform();

        // Events can arrive from a child with its own GdkWindow (menu entries), where event->x/y
        // are local to that window. Root coordinates give real window coordinates.
        GdkWindow* widgetWindow = gtk_widget_get_window(widget);
        gint originX = 0;
        gint originY = 0;
        if (widgetWindow)
            gdk_window_get_origin(widgetWindow, &originX, &originY);

        const int pointerX = static_cast<int>(event->x_root) - originX;
        const int pointerY = static_cast<int>(event->y_root) - originY;

        const int edge = ChromelessResizeEdge(pointerX, pointerY, width, height, platform.chromelessSettings.ResizeBorderThickness);

        if (edge < 0)
            return FALSE;

        gtk_window_begin_resize_drag(GTK_WINDOW(widget),
            static_cast<GdkWindowEdge>(edge), event->button,
            static_cast<int>(event->x_root),
            static_cast<int>(event->y_root),
            event->time);

        return TRUE;
    }

    gboolean on_motion_notify_event(GtkWidget* widget, GdkEventMotion* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);

        if (!instance || !widget || !event)
            return FALSE;

        auto gdkWindow = gdk_event_get_window(reinterpret_cast<GdkEvent*>(event));
        if (!gdkWindow)
            return FALSE;

        if (!instance->CanBeginResize())
        {
            // NULL means "inherit", which keeps the last resize cursor on a toplevel window.
            GdkDisplay* display = gdk_window_get_display(gdkWindow);
            GdkCursor* defaultCursor = gdk_cursor_new_from_name(display, "default");
            gdk_window_set_cursor(gdkWindow, defaultCursor);
            if (defaultCursor)
                g_object_unref(defaultCursor);
            return FALSE;
        }

        const int width = gtk_widget_get_allocated_width(widget);
        const int height = gtk_widget_get_allocated_height(widget);

        auto& platform = instance->Platform();

        GdkWindow* widgetWindow = gtk_widget_get_window(widget);
        gint originX = 0;
        gint originY = 0;
        if (widgetWindow)
            gdk_window_get_origin(widgetWindow, &originX, &originY);

        const int edge = ChromelessResizeEdge(
            static_cast<int>(event->x_root) - originX,
            static_cast<int>(event->y_root) - originY,
            width,
            height,
            platform.chromelessSettings.ResizeBorderThickness);

        const char* cursorName = ChromelessResizeCursorName(edge);
        if (!cursorName)
        {
            GdkDisplay* display = gdk_window_get_display(gdkWindow);
            GdkCursor* defaultCursor = gdk_cursor_new_from_name(display, "default");
            gdk_window_set_cursor(gdkWindow, defaultCursor);
            if (defaultCursor)
                g_object_unref(defaultCursor);
            return FALSE;
        }

        auto display = gdk_window_get_display(gdkWindow);
        auto cursor = gdk_cursor_new_from_name(display, cursorName);

        gdk_window_set_cursor(gdkWindow, cursor);

        if (cursor)
            g_object_unref(cursor);

        return FALSE;
    }

    gboolean on_leave_notify_event(GtkWidget* widget, GdkEventCrossing* event, gpointer self)
    {
        if (!widget)
            return FALSE;

        auto gdkWindow = gtk_widget_get_window(widget);
        if (gdkWindow)
            gdk_window_set_cursor(gdkWindow, nullptr);

        return FALSE;
    }

    void ConfigureWindowVisual(GtkWidget* widget)
    {
        assert(widget);

        GdkScreen* screen = gtk_widget_get_screen(widget);
        if (!screen) return;

        GdkVisual* visual = gdk_screen_get_rgba_visual(screen);
        if (!visual) return;

        gtk_widget_set_visual(widget, visual);
        gtk_widget_set_app_paintable(widget, TRUE);
    }

    void WindowScreenChanged(GtkWidget* widget, GdkScreen*, gpointer)
    {
        ConfigureWindowVisual(widget);
    }

} //namespace


void Photino::Register()
{
    static std::once_flag flag;
    std::call_once(flag, []() {
        XInitThreads();
        gtk_init(0, nullptr);
    });
}

Photino::Photino(PhotinoInitParams* initParams) : platform_(std::make_unique<LinuxState>())
{
    Register();

    assert(initParams);
    if (!initParams)
        std::abort();

    if (initParams->Size != sizeof(PhotinoInitParams) ||
        initParams->AbiVersion != PhotinoInitParams::NativeAbiVersion)
    {
        GtkWidget* dialog = gtk_message_dialog_new(
            nullptr,
            GTK_DIALOG_DESTROY_WITH_PARENT,
            GTK_MESSAGE_ERROR,
            GTK_BUTTONS_CLOSE,
            "Window initial parameters ABI mismatch. Passed size: %i bytes, expected size: %zu bytes. Passed ABI version: %i, expected ABI version: %i.",
            initParams->Size,
            sizeof(PhotinoInitParams),
            initParams->AbiVersion,
            PhotinoInitParams::NativeAbiVersion);

        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        std::abort();
    }

    InitializeFromInitParams(initParams);

    platform_->initialWindowState = options_.windowState;
    options_.windowState = PhotinoWindowState::Normal;

    platform_->sizeLimits.minWidth = (std::max)(0, initParams->Geometry.MinWidth);
    platform_->sizeLimits.minHeight = (std::max)(0, initParams->Geometry.MinHeight);
    platform_->sizeLimits.maxWidth = (std::max)(0, initParams->Geometry.MaxWidth);
    platform_->sizeLimits.maxHeight = (std::max)(0, initParams->Geometry.MaxHeight);

    if (platform_->sizeLimits.maxWidth > 0 && platform_->sizeLimits.minWidth > platform_->sizeLimits.maxWidth)    platform_->sizeLimits.maxWidth = platform_->sizeLimits.minWidth;
    if (platform_->sizeLimits.maxHeight > 0 && platform_->sizeLimits.minHeight > platform_->sizeLimits.maxHeight) platform_->sizeLimits.maxHeight = platform_->sizeLimits.minHeight;


    platform_->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    if (!platform_->window)
        std::abort();

    g_signal_connect(platform_->window, "screen-changed", G_CALLBACK(WindowScreenChanged), nullptr);
    ConfigureWindowVisual(platform_->window);

    dialog_ = new PhotinoDialog();

    if (initParams->Geometry.UseOsDefaultSize)
    {
        gtk_window_set_default_size(GTK_WINDOW(platform_->window), -1, -1);
    }
    else
    {
        // Ensure that the default size does not exceed any set min/max dimension
        if (platform_->sizeLimits.maxWidth > 0 && initParams->Geometry.Width > platform_->sizeLimits.maxWidth)
            initParams->Geometry.Width = platform_->sizeLimits.maxWidth;
        if (platform_->sizeLimits.maxHeight > 0 && initParams->Geometry.Height > platform_->sizeLimits.maxHeight)
            initParams->Geometry.Height = platform_->sizeLimits.maxHeight;
        if (platform_->sizeLimits.minWidth > 0 && initParams->Geometry.Width < platform_->sizeLimits.minWidth)
            initParams->Geometry.Width = platform_->sizeLimits.minWidth;
        if (platform_->sizeLimits.minHeight > 0 && initParams->Geometry.Height < platform_->sizeLimits.minHeight)
            initParams->Geometry.Height = platform_->sizeLimits.minHeight;

        if (initParams->Geometry.Width < 0) initParams->Geometry.Width = -1;
        if (initParams->Geometry.Height < 0) initParams->Geometry.Height = -1;
        gtk_window_set_default_size(GTK_WINDOW(platform_->window), initParams->Geometry.Width, initParams->Geometry.Height);
    }

    SetMinSize(platform_->sizeLimits.minWidth, platform_->sizeLimits.minHeight);
    SetMaxSize(platform_->sizeLimits.maxWidth, platform_->sizeLimits.maxHeight);

    if (initParams->Geometry.UseOsDefaultLocation)
        gtk_window_set_position(GTK_WINDOW(platform_->window), GTK_WIN_POS_NONE);
    else if (initParams->Geometry.CenterOnInitialize)
        gtk_window_set_position(GTK_WINDOW(platform_->window), GTK_WIN_POS_CENTER);
    else
        gtk_window_move(GTK_WINDOW(platform_->window), initParams->Geometry.Left, initParams->Geometry.Top);

    SetTitle(options_.windowTitle);

    if (options_.chromeless)
    {
        gtk_window_set_decorated(GTK_WINDOW(platform_->window), FALSE);

        // On Wayland, GTK3 asks compositors that offer server-side decorations (KWin, for one)
        // to draw the frame of any window it doesn't decorate itself, undecorated or not.
        // An empty custom titlebar makes GTK decorate the window itself, so nothing is drawn.
#ifdef GDK_WINDOWING_WAYLAND
        if (GDK_IS_WAYLAND_DISPLAY(gtk_widget_get_display(platform_->window)))
            gtk_window_set_titlebar(GTK_WINDOW(platform_->window), gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0));
#endif

        if (initParams->LinuxChromeless.DragRegionHeight > 0)
        {
            platform_->chromelessSettings.Regions.Drag.push_back(
            {
                .width = 0,
                .height = initParams->LinuxChromeless.DragRegionHeight,
                .margin =
                {
                    .left = initParams->LinuxChromeless.DragRegionLeftInset,
                    .top = initParams->LinuxChromeless.DragRegionTopInset,
                    .right = initParams->LinuxChromeless.DragRegionRightInset,
                    .bottom = 0
                },
                .horizontalAlignment = HorizontalAlignment::Stretch,
                .verticalAlignment = VerticalAlignment::Top
            });
        }

        platform_->chromelessSettings.ResizeBorderThickness = initParams->LinuxChromeless.ResizeBorderThickness;
    }

    SetIconFile(options_.iconFileName);

    if (!initParams->Geometry.Resizable)
        SetResizable(false);

    if (initParams->Geometry.Topmost)
        SetTopmost(true);

    // g_signal_connect(platform_->window, "size-allocate",
    //	G_CALLBACK(on_size_allocate),
    //	this);

    g_signal_connect(platform_->window, "configure-event",    G_CALLBACK(on_configure_event), this);
    g_signal_connect(platform_->window, "window-state-event", G_CALLBACK(on_window_state_event), this);
    g_signal_connect(platform_->window, "focus-in-event", G_CALLBACK(on_focus_in_event), this);
    g_signal_connect(platform_->window, "focus-out-event", G_CALLBACK(on_focus_out_event), this);
    g_signal_connect(platform_->window, "delete-event", G_CALLBACK(on_widget_deleted), this);
    g_signal_connect(platform_->window, "destroy", G_CALLBACK(on_widget_destroyed), this);

    if (!EnsureWebViewAttached())
        std::abort();

    // The menu is installed before the window is shown and before the chromeless handlers are
    // connected, so the container it may create is already in place when drag regions are first
    // measured. A window without a menu keeps the web view as the direct child of the window.
    ApplyMenuForWindow(this);

    if (options_.chromeless)
    {
        gtk_widget_add_events(platform_->window, GDK_POINTER_MOTION_MASK | GDK_BUTTON_PRESS_MASK | GDK_LEAVE_NOTIFY_MASK);
        gtk_widget_add_events(platform_->webview, GDK_BUTTON_PRESS_MASK);

        g_signal_connect(platform_->window, "motion-notify-event", G_CALLBACK(on_motion_notify_event), this);
        g_signal_connect(platform_->window, "button-press-event", G_CALLBACK(on_button_press_event), this);
        g_signal_connect(platform_->window, "leave-notify-event", G_CALLBACK(on_leave_notify_event), this);

        g_signal_connect(platform_->webview, "button-press-event", G_CALLBACK(on_webview_button_press_event), this);
        g_signal_connect(platform_->webview, "size-allocate", G_CALLBACK(on_webview_size_allocate), this);
    }

    suppressWindowStateCallbacks_ = true;

    if (initParams->Window.ShowOnInitialize)
    {
        Show();
        UpdateWindowState();
    }

    if (options_.transparentEnabled)
        SetTransparentEnabled(true);

    suppressWindowStateCallbacks_ = false;

    if (options_.zoom != 100.0)
        SetZoom(options_.zoom);

    platform_->suppressWindowCallbacks = false;

    InvokeCreated();
}

Photino::~Photino()
{
    // Runs while the window is being destroyed: the accelerator group has to go back before the
    // window drops the last reference to it, the widgets are left to GTK.
    ReleaseWindowMenu(this);

    delete dialog_;
    dialog_ = nullptr;

    Uninitialize();
}

const char* Photino::GetGtkVersion()
{
    static const std::string version =
        std::to_string(gtk_get_major_version()) + "." +
        std::to_string(gtk_get_minor_version()) + "." +
        std::to_string(gtk_get_micro_version());

    return version.c_str();
}

const char* Photino::GetGlibcVersion()
{
#ifdef __GLIBC__
    return gnu_get_libc_version();
#else
    return nullptr;
#endif
}