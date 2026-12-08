#pragma once

// macOS application menu plumbing.
//
// Mac-only internal header: it is intentionally not exposed through Photino.h,
// because none of this is part of the public native API or of the ABI.

namespace PhotinoX::Native
{
    // Installs the framework default application menu. No-op when the menu has
    // already been applied for the current application run, and also when
    // NSApplication does not exist yet.
    void ApplyDefaultApplicationMenuIfNeeded();

    // Allows the default application menu to be installed again on the next run.
    void ResetDefaultApplicationMenuState();
}
