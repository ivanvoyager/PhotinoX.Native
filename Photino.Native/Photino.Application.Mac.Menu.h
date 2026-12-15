#pragma once

// macOS application menu plumbing.
//
// Mac-only internal header: it is intentionally not exposed through Photino.h,
// because none of this is part of the public native API or of the ABI.

#include "Photino.Callbacks.h"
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
}
