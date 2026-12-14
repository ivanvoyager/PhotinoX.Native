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

#include "Photino.Callbacks.h"
#include "Photino.Menu.h"

#include <gtk/gtk.h>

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

    // Drops the menu of a window that stays alive: the menu bar is destroyed, the accelerator
    // group is detached from the window and its reference released, and the role lookup is
    // cleared, so the next menu starts from nothing.
    void DestroyWindowMenu(Photino* window) noexcept;

    // Same cleanup for a window that is being destroyed: only the reference taken by
    // gtk_accel_group_new is released, while the menu bar and its container are left to GTK,
    // which is already tearing the window down.
    void ReleaseWindowMenu(Photino* window) noexcept;

    // Gives the menu bar a background on themes that do not paint one, so the strip has a surface
    // in chromeless windows. The provider sits at fallback priority: a theme or an application
    // that styles the menu bar keeps its own look. Safe to call often: a screen is prepared once.
    void EnsureMenuBarBackground(GdkScreen* screen);

} // namespace PhotinoX::Native

#endif
