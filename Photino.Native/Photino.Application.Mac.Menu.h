#pragma once

// macOS application menu plumbing.
//
// Mac-only internal header: it is intentionally not exposed through Photino.h,
// because none of this is part of the public native API or of the ABI.

#include "Photino.Menu.h"
#include "Photino.Menu.Model.h"

#include <string>
#include <string_view>

namespace PhotinoX::Native
{
    // Installs the framework default application menu, or updates the items that
    // contain the application name when the menu already exists.
    //
    // applicationName is the name from the application init params. An empty value
    // means "not known yet" and falls back to the process name, because the menu is
    // installed from the window constructor, which can run before Run() reads the
    // init params.
    void ApplyDefaultApplicationMenu(std::string_view applicationName = {});

    // Allows the default application menu to be installed again on the next run.
    void ResetDefaultApplicationMenuState();

    // Installs a menu built from the flat model (see Photino.Menu.h).
    //
    // Both return false when the tree is rejected: in that case the menu on screen stays
    // unchanged, including when it is the default one. An empty request (nullptr with
    // count 0) removes the custom menu and falls back to the default.
    bool SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count);
    bool SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count);

    // Applies the menu that belongs to the window: its own model when it has one, otherwise
    // the application menu, otherwise the default menu. nullptr means "no key window" and
    // is used when the application menu changes while no window owns the menu bar.
    void ApplyMenuForWindow(Photino* window);

    // Subscription reported by the menu item dispatcher; nullptr removes it.
    void SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state);
}
