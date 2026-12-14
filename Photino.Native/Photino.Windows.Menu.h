#pragma once

#ifdef _WIN32

// Win32 menu backend.
//
// Builds an HMENU (and the accelerator table that goes with it) from the shared menu model,
// dispatches WM_COMMAND back to the caller and executes the roles the framework owns.
//
// Every window gets its own HMENU even when it shows the application menu: an HMENU cannot be
// shared, because the first window destroyed would destroy the menu for the others.

#include "Photino.Callbacks.h"
#include "Photino.Menu.h"

#include <Windows.h>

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

    // WM_COMMAND from WindowProc. Returns true when the id belongs to the menu of this window,
    // in which case the message is consumed.
    bool HandleMenuCommand(Photino* window, int32_t commandId);

    // TranslateAccelerator for the message loop. Returns true when the message was translated
    // and dispatched, so the loop must skip TranslateMessage and DispatchMessage for it.
    bool TranslateMenuAccelerator(MSG& message);

    // Matches a key pressed inside the WebView2 window against the accelerators of this window
    // and posts the same WM_COMMAND a click produces. Such keys never reach the message loop
    // because the focused window belongs to the WebView2 process, so this is the only path that
    // can serve them. A repeat (the key was already down) is claimed but not run again, so holding
    // a shortcut cannot fire roles like Quit or ToggleFullScreen several times.
    bool PostMenuAccelerator(Photino* window, WORD virtualKey, bool control, bool alt, bool shift, bool repeat);

    // Releases the menu, the accelerator table and the role lookup of the window. The menu is
    // not detached here: callers that own a live window detach it themselves, because changing
    // the menu of a window that is being destroyed fires move/size callbacks.
    void DestroyWindowMenu(Photino* window) noexcept;

} // namespace PhotinoX::Native

#endif
