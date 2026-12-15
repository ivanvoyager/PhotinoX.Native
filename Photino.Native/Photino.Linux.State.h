#pragma once

#ifdef __linux__

#include "Photino.Geometry.h"
#include "Photino.Enums.h"
#include "Photino.Menu.Model.h"

#include <gtk/gtk.h>

#include <unordered_map>
#include <vector>

namespace PhotinoX::Native
{
    struct ChromelessRegions
    {
        std::vector<LayoutRegion> Drag;
        std::vector<LayoutRegion> NoDrag;
    };

    struct ChromelessSettings
    {
        ChromelessRegions Regions;
        int ResizeBorderThickness = 8;
    };

    struct LinuxState
    {
        GtkWidget* window = nullptr;
        GtkWidget* webview = nullptr;

        // Vertical box that holds the menu bar and the web view. Created on demand, the first
        // time a menu is installed: windows without a menu keep the web view as a direct child
        // of the window, exactly as before.
        GtkWidget* menuContainer = nullptr;

        // Menu installed through Photino_SetMenu. Empty means the window shows the
        // application menu instead.
        MenuModel menuModel;

        // Live widgets of the menu currently installed: the GtkMenuBar, the accelerator group
        // added to the window and the role of every commandId, so an activation can tell a
        // framework role from a plain command without walking the model.
        GtkWidget* menuBar = nullptr;
        GtkAccelGroup* accelGroup = nullptr;
        std::unordered_map<int32_t, PhotinoMenuItemRole> menuRoles;

        // Live widget of every commandId of the menu bar, so a runtime state update reaches the
        // node without walking the widget tree.
        std::unordered_map<int32_t, GtkWidget*> menuItems;

        GdkGeometry hints{};

        ChromelessSettings chromelessSettings;

        WindowSizeLimits sizeLimits;

        PhotinoWindowState initialWindowState = PhotinoWindowState::Normal;
        bool initialWindowStateApplied = false;

        WindowGeometry lastGeometry;
        WindowGeometry normalGeometry;
        bool hasNormalGeometry = false;
        bool restoreNormalGeometryAfterUnmaximize = false;
        bool restoreNormalGeometryScheduled = false;

        bool suppressWindowCallbacks = true;

        bool isFullScreenTransitioning = false;
        bool isExitingFullScreen = false;
        PhotinoWindowState pendingStateAfterFullScreenExit = PhotinoWindowState::Normal;
        bool logicalMinimized = false;
    };
}

#endif