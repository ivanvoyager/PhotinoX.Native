#pragma once

#if defined(_WIN32) || defined(__linux__)

// Internal contract between the shared menu runtime (Photino.Menu.Runtime.cpp) and the
// platform menu backend (Photino.Windows.Menu.cpp, Photino.Linux.Menu.cpp). macOS keeps its
// own runtime in Photino.Application.Mac.Menu.mm and does not include this header.

#include "Photino.Menu.Model.h"

namespace PhotinoX::Native
{
    class Photino;

    // Builds the menu from source and installs it on the window. The old menu is replaced only
    // after the new tree is complete, so a failed build leaves the menu on screen untouched.
    bool ApplyMenu(Photino* window, const MenuModel& source);

    // Runtime state of a node in the live menu of the window, addressed by commandId.
    void UpdateLiveMenuItemEnabled(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item);
    void UpdateLiveMenuItemChecked(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item);
    void UpdateLiveMenuItemText(Photino& window, int32_t commandId, const PhotinoMenuItemInitParams& item);

    // Recomputes the live enabled state of Reload, GoBack and GoForward from the current WebView
    // state (CanReloadWebView, CanGoBack, CanGoForward) without changing the model's Enabled flag.
    // Called when a menu popup opens and before a navigation role runs from an accelerator.
    void RefreshNavigationRoleStates(Photino& window);

    // Dispatches a menu command: runs the role or raises the application callback. Returns true
    // when the commandId belongs to the menu of this window, in which case it is consumed.
    bool HandleMenuCommand(Photino* window, int32_t commandId);

    // Platform-specific About dialog, called by ExecuteRole.
    void ShowAboutDialog(Photino& window);
}

#endif
