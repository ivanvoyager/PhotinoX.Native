#pragma once

#ifdef __linux__

#include "Photino.Geometry.h"
#include "Photino.Enums.h"
#include "Photino.Menu.Model.h"
#include "Photino.Strings.h"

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

    // ContentLoadFailed lifecycle: suppressFinish drops ContentLoaded for a cancelled or
    // failed load; errorPageSuppression drops ContentLoading/ContentLoaded for the internal
    // error page of a real failure.
    struct ContentLoadFailureState
    {
        bool suppressFinish = false;
        bool errorPageSuppression = false;
        bool startedSinceFailure = false;
        PlatformString errorPageUri;

        void Clear() noexcept
        {
            suppressFinish = false;
            errorPageSuppression = false;
            startedSinceFailure = false;
            errorPageUri.clear();
        }

        bool HasOpenCycle() const noexcept
        {
            return errorPageSuppression || suppressFinish;
        }

        void BeginCancelled() noexcept
        {
            suppressFinish = true;
            errorPageSuppression = false;
            startedSinceFailure = false;
            errorPageUri.clear();
        }

        void BeginFailure(const PlatformString& uri)
        {
            suppressFinish = true;
            errorPageSuppression = true;
            startedSinceFailure = false;
            errorPageUri = uri;
        }
    };

    // Navigation requested through the public API while a failure cycle is still open
    // (load-failed -> FINISHED -> internal error page). WebKitGTK lets the error page replace a
    // load started inside the failure callback, and the failed navigation's FINISHED would
    // otherwise leak ContentLoaded into the new navigation, so the request is replayed after
    // the cycle completes.
    struct PendingNavigationState
    {
        enum class Kind
        {
            None,
            Url,
            String,
            Reload,
            Back,
            Forward
        };

        Kind kind = Kind::None;
        PlatformString value;

        void Clear() noexcept
        {
            kind = Kind::None;
            value.clear();
        }

        bool HasPending() const noexcept
        {
            return kind != Kind::None;
        }

        void Defer(Kind newKind, const PlatformString& newValue = {})
        {
            kind = newKind;
            value = newValue;
        }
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

        ContentLoadFailureState contentLoadFailure;
        PendingNavigationState pendingNavigation;

        // An explicit navigation requested through the public API: the newest request supersedes
        // both an open failure cycle and a deferred request.
        void ResetForNavigation() noexcept
        {
            contentLoadFailure.Clear();
            pendingNavigation.Clear();
        }
    };
}

#endif