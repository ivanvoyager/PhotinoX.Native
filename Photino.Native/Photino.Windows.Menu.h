#pragma once

#ifdef _WIN32

// Win32 menu backend.
//
// Builds an HMENU (and the accelerator table that goes with it) from the shared menu model,
// dispatches WM_COMMAND back to the caller and executes the roles the framework owns.
//
// Every window gets its own HMENU even when it shows the application menu: an HMENU cannot be
// shared, because the first window destroyed would destroy the menu for the others.

#include <Windows.h>

namespace PhotinoX::Native
{
    class Photino;

    // TranslateAccelerator for the message loop. Returns true when the message was translated
    // and dispatched, so the loop must skip TranslateMessage and DispatchMessage for it.
    bool TranslateMenuAccelerator(MSG& message);

    // Hit test for the menu bar of a chromeless window: border strips resize, the rest of the
    // empty bar drags like a caption, and points over menu items keep the default handling so
    // clicking a label still opens the menu.
    bool TryHitTestChromelessMenuBar(const Photino* window, POINT screenPoint, LRESULT& hitTest) noexcept;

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
