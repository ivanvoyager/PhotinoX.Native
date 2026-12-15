#pragma once

// Owned copy of a menu tree described by the ABI array.
//
// The ABI strings live in the caller memory only for the duration of the Set* call, while a
// menu keeps them for as long as it is on screen, so every backend copies the tree before it
// builds anything. The copy is deliberately platform-neutral (UTF-8, like the ABI): Windows
// converts to UTF-16 when it builds an HMENU.

#include "Photino.Menu.h"

#include <deque>
#include <string>
#include <vector>

namespace PhotinoX::Native
{
    // Owned copy of one menu tree: the flat ABI items plus the strings they point at. Lives in
    // place in the application or window state and is never copied or moved.
    struct MenuModel final
    {
        // Pointers inside Items point into Strings. The model is filled in two passes — all
        // strings first, then the items that point at them — so the number of string fields per
        // item does not matter. A deque keeps pointers to existing strings valid when a runtime
        // text update appends another one.
        std::vector<PhotinoMenuItemInitParams> Items;
        std::deque<std::string> Strings;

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

        // Swaps the tree and the strings it points at with another model. Both containers move
        // together, so the pointers stored in Items stay valid.
        void Swap(MenuModel& other) noexcept
        {
            Items.swap(other.Items);
            Strings.swap(other.Strings);
        }
    };

    // Drops the tree and the strings it points at.
    void ClearMenuModel(MenuModel& model) noexcept;

    // Copies the tree and every string it points at. Room for all strings is reserved up
    // front, so the pointers stored in Items stay valid and the caller memory is free after
    // the call. An empty request (nullptr with count 0) leaves the model empty. The model is
    // replaced only after the copy succeeds, so a failed allocation leaves the old tree intact.
    void FillMenuModel(MenuModel& model, const PhotinoMenuItemInitParams* items, int32_t count);

    // Finds the node of the model that owns the commandId, or nullptr when there is none.
    // Separators carry 0 and are never found.
    PhotinoMenuItemInitParams* FindMenuModelItem(MenuModel& model, int32_t commandId) noexcept;

    // Replaces the title of the node with a copy stored in the model. An empty or null text is
    // rejected, matching the validation of the tree.
    bool SetMenuModelItemText(MenuModel& model, PhotinoMenuItemInitParams& item, const char* text);

} // namespace PhotinoX::Native
