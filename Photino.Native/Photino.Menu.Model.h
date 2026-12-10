#pragma once

// Owned copy of a menu tree described by the ABI array.
//
// The ABI strings live in the caller memory only for the duration of the Set* call, while a
// menu keeps them for as long as it is on screen, so every backend copies the tree before it
// builds anything. The copy is deliberately platform-neutral (UTF-8, like the ABI): Windows
// converts to UTF-16 when it builds an HMENU.

#include "Photino.Menu.h"

#include <string>
#include <vector>

namespace PhotinoX::Native
{
    struct MenuModel final
    {
        // Pointers inside Items point into Strings. The model is filled in two passes — all
        // strings first, then the items that point at them — so the vector never grows while
        // those pointers exist and the number of string fields per item does not matter.
        std::vector<PhotinoMenuItemInitParams> Items;
        std::vector<std::string> Strings;

        MenuModel() = default;
        ~MenuModel() = default;

        // Copying would keep pointers into the source Strings; models live in place (the
        // application state and the window state), so both copy and move are disabled on
        // purpose: an accidental copy is a compile error instead of dangling pointers.
        MenuModel(const MenuModel&) = delete;
        MenuModel& operator=(const MenuModel&) = delete;
        MenuModel(MenuModel&&) = delete;
        MenuModel& operator=(MenuModel&&) = delete;

        bool Empty() const noexcept { return Items.empty(); }
    };

    // Drops the tree and the strings it points at.
    void ClearMenuModel(MenuModel& model) noexcept;

    // Copies the tree and every string it points at. Room for all strings is reserved up
    // front, so the pointers stored in Items stay valid and the caller memory is free after
    // the call. An empty request (nullptr with count 0) leaves the model empty.
    void FillMenuModel(MenuModel& model, const PhotinoMenuItemInitParams* items, int32_t count);

} // namespace PhotinoX::Native
