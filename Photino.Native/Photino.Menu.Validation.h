#pragma once

// Menu tree validation shared by every backend.
//
// The rules have to be identical everywhere, otherwise the same tree would be accepted on one
// platform and rejected on another. Backends call ValidateMenuTree before they build anything
// and leave what is on screen untouched when it returns false.

#include "Photino.Menu.h"

namespace PhotinoX::Native
{
    // Full check of the flat ABI array: ABI size and version of every node, parent links,
    // per-type field rules, unique commandId (1..65535) and unique Id, container roles only on
    // top-level submenus with at most one AppMenu/WindowMenu/HelpMenu.
    //
    // No side effects at all: it only reads the array.
    bool ValidateMenuTree(const PhotinoMenuItemInitParams* items, int32_t count);

    // Shortcut contract: null or empty means "no shortcut", otherwise one printable character
    // without Shift on the US layout, or a name from the closed list (enter, tab, escape,
    // space, backspace, delete, insert, arrows, home, end, pageup, pagedown, plus, minus, f1..f24).
    bool IsValidShortcutKey(Utf8String key);

} // namespace PhotinoX::Native
