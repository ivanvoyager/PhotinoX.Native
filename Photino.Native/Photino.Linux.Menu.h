#pragma once

#ifdef __linux__

// GTK menu backend.
//
// Builds a GtkMenuBar (and the GtkAccelGroup that goes with it) from the shared menu model,
// dispatches item activation back to the caller and executes the roles the framework owns.
//
// Every window gets its own GtkMenuBar even when it shows the application menu: a GtkWidget
// cannot have two parents, so a shared widget would move from window to window.
//
// The menu bar lives in a GtkBox that also holds the web view. The box is created on demand,
// the first time a menu is installed, so windows without a menu keep their original hierarchy.

#include "Photino.Menu.h"

namespace PhotinoX::Native
{
    class Photino;

    // Installs a menu built from the model (see Photino.Menu.h).
    // Both return false when the tree is rejected: the menu on screen stays unchanged.
    // An empty request (nullptr with count 0) removes the application/window menu and falls
    // back to the other one, or to no menu at all.
    bool SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count);
    bool SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count);

    // Rebuilds and installs the menu that belongs to the window: its own model when it has
    // one, otherwise the application model, otherwise nothing. Called when the window is
    // created, when a menu is set and for every window when the application menu changes.
    void ApplyMenuForWindow(Photino* window);
    void ApplyApplicationMenuToWindows();

    // Activation of a menu item. Returns true when the commandId belongs to the menu of this
    // window, in which case it is consumed.
    bool HandleMenuCommand(Photino* window, int32_t commandId);

    // Releases the menu bar, the accelerator group and the role lookup of the window. Only the
    // resources this translation unit owns are touched: the widgets themselves are destroyed by
    // GTK together with the window.
    void DestroyWindowMenu(Photino* window) noexcept;

    // Same cleanup for a window that is being destroyed: the accelerator group is released, but
    // the widgets are left to GTK, which is already tearing the window down.
    void ReleaseWindowMenu(Photino* window) noexcept;

    // Subscription reported for plain Command items; nullptr removes it.
    void SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state);

} // namespace PhotinoX::Native

#endif
