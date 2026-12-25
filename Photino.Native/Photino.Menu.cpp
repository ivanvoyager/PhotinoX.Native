#include "Photino.Menu.Model.h"
#include "Photino.h"

#include <cassert>
#include <string>
#include <unordered_map>

using namespace PhotinoX::Native;

namespace
{
    // One printable character that needs no Shift on the US layout.
    bool IsAllowedShortcutCharacter(char value) noexcept
    {
        if (value >= 'a' && value <= 'z')
            return true;
        if (value >= '0' && value <= '9')
            return true;

        switch (value)
        {
            case '`': case '-': case '=': case '[': case ']': case '\\':
            case ';': case '\'': case ',': case '.': case '/':
                return true;
            default:
                return false;
        }
    }

    // Closed list shared by the backends, compared without regard to case.
    bool IsNamedShortcut(const std::string& value)
    {
        static const char* const names[] = {
            "enter", "tab", "escape", "space", "backspace", "delete", "insert",
            "left", "right", "up", "down", "home", "end", "pageup", "pagedown",
            "plus", "minus",
        };

        for (const char* name : names)
        {
            if (EqualsAsciiIgnoreCase(value, name))
                return true;
        }

        if (value.size() >= 2 && LowerAscii(value[0]) == 'f')
        {
            if (value[1] == '0')
                return false;

            int number = 0;
            for (size_t index = 1; index < value.size(); ++index)
            {
                if (value[index] < '0' || value[index] > '9')
                    return false;

                number = (number * 10) + (value[index] - '0');
                if (number > 24)
                    return false;
            }

            return number >= 1;
        }

        return false;
    }

    bool IsValidRole(PhotinoMenuItemRole role) noexcept
    {
        switch (role)
        {
            case PhotinoMenuItemRole::None:
            case PhotinoMenuItemRole::About:
            case PhotinoMenuItemRole::Quit:
            case PhotinoMenuItemRole::Hide:
            case PhotinoMenuItemRole::HideOthers:
            case PhotinoMenuItemRole::ShowAll:
            case PhotinoMenuItemRole::BringAllToFront:
            case PhotinoMenuItemRole::Undo:
            case PhotinoMenuItemRole::Redo:
            case PhotinoMenuItemRole::Cut:
            case PhotinoMenuItemRole::Copy:
            case PhotinoMenuItemRole::Paste:
            case PhotinoMenuItemRole::Delete:
            case PhotinoMenuItemRole::SelectAll:
            case PhotinoMenuItemRole::MinimizeWindow:
            case PhotinoMenuItemRole::CloseWindow:
            case PhotinoMenuItemRole::ToggleFullScreen:
            case PhotinoMenuItemRole::Reload:
            case PhotinoMenuItemRole::OpenDevTools:
            case PhotinoMenuItemRole::ZoomIn:
            case PhotinoMenuItemRole::ZoomOut:
            case PhotinoMenuItemRole::ResetZoom:
            case PhotinoMenuItemRole::MaximizeWindow:
            case PhotinoMenuItemRole::GoBack:
            case PhotinoMenuItemRole::GoForward:
            // Special
            case PhotinoMenuItemRole::AppMenu:
            case PhotinoMenuItemRole::WindowMenu:
            case PhotinoMenuItemRole::HelpMenu:
                return true;
            default:
                return false;
        }
    }

    bool IsValidShortcutModifiers(PhotinoMenuShortcutModifiers modifiers) noexcept
    {
        constexpr int32_t all =
            static_cast<int32_t>(PhotinoMenuShortcutModifiers::Control) |
            static_cast<int32_t>(PhotinoMenuShortcutModifiers::Alt) |
            static_cast<int32_t>(PhotinoMenuShortcutModifiers::Shift) |
            static_cast<int32_t>(PhotinoMenuShortcutModifiers::Meta) |
            static_cast<int32_t>(PhotinoMenuShortcutModifiers::Primary);

        const int32_t value = static_cast<int32_t>(modifiers);
        return value >= 0 && (value & ~all) == 0;
    }

    // Shortcut contract: null or empty means "no shortcut", otherwise one printable character
    // without Shift on the US layout, or a name from the closed list (enter, tab, escape,
    // space, backspace, delete, insert, arrows, home, end, pageup, pagedown, plus, minus, f1..f24).
    bool IsValidShortcutKey(Utf8String key)
    {
        if (!key || *key == '\0')
            return true;

        const std::string value(key);
        if (value.size() == 1)
            return IsAllowedShortcutCharacter(LowerAscii(value[0]));

        return IsNamedShortcut(value);
    }
}

void PhotinoX::Native::ClearMenuModel(MenuModel& model) noexcept
{
    model.Items.clear();
    model.Strings.clear();
}

PhotinoMenuItemInitParams* PhotinoX::Native::FindMenuModelItem(MenuModel& model, int32_t commandId) noexcept
{
    if (commandId <= 0)
        return nullptr;

    for (PhotinoMenuItemInitParams& item : model.Items)
    {
        if (item.Type != PhotinoMenuItemType::Separator && item.CommandId == commandId)
            return &item;
    }

    return nullptr;
}

bool PhotinoX::Native::SetMenuModelItemText(MenuModel& model, PhotinoMenuItemInitParams& item, const char* text)
{
    if (!text || *text == '\0')
        return false;

    // The deque keeps pointers to the strings already in the model valid, so the copy can be
    // appended without touching any other node.
    model.Strings.emplace_back(text);
    item.Text = model.Strings.back().c_str();
    return true;
}

void PhotinoX::Native::FillMenuModel(MenuModel& model, const PhotinoMenuItemInitParams* items, int32_t count)
{
    // Built aside and swapped in at the end: a failed allocation leaves the old model intact.
    MenuModel replacement;

    if (items && count > 0)
    {
        const size_t itemCount = static_cast<size_t>(count);

        // Pass 1: every string. The vector is sized before the items point into it, so no
        // reallocation can invalidate those pointers afterwards.
        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = items[index];

            if (item.Id && *item.Id)
                replacement.Strings.emplace_back(item.Id);
            if (item.Text && *item.Text)
                replacement.Strings.emplace_back(item.Text);
            if (item.ShortcutKey && *item.ShortcutKey)
                replacement.Strings.emplace_back(item.ShortcutKey);
        }

        // Pass 2: the items, pointing at the strings stored above in the same order. If a string
        // field is added to the ABI, both loops have to learn about it — nothing else.
        replacement.Items.reserve(itemCount);
        size_t stringIndex = 0;

        for (int32_t index = 0; index < count; ++index)
        {
            PhotinoMenuItemInitParams item = items[index];

            if (item.Id && *item.Id)
                item.Id = replacement.Strings[stringIndex++].c_str();
            if (item.Text && *item.Text)
                item.Text = replacement.Strings[stringIndex++].c_str();
            if (item.ShortcutKey && *item.ShortcutKey)
                item.ShortcutKey = replacement.Strings[stringIndex++].c_str();

            replacement.Items.push_back(item);
        }

        assert(stringIndex == replacement.Strings.size());
    }

    // Swapping both containers together keeps the pointers in Items pointing at the same
    // strings, now owned by model.
    model.Swap(replacement);
}

bool PhotinoX::Native::ValidateMenuTree(const PhotinoMenuItemInitParams* items, int32_t count)
{
    if (count < 0)
        return false;
    if (count > 0 && !items)
        return false;

    std::unordered_map<int32_t, int32_t> commandIds;
    std::unordered_map<std::string, int32_t> ids;
    int32_t appMenuCount = 0;
    int32_t windowMenuCount = 0;
    int32_t helpMenuCount = 0;

    for (int32_t index = 0; index < count; ++index)
    {
        const PhotinoMenuItemInitParams& item = items[index];

        if (item.Size != static_cast<int32_t>(sizeof(PhotinoMenuItemInitParams)))
            return false;
        if (item.AbiVersion != PhotinoMenuItemInitParams::NativeAbiVersion)
            return false;

        if (!IsValidRole(item.Role))
            return false;
        if (!IsValidShortcutModifiers(item.ShortcutModifiers))
            return false;

        if (item.ParentIndex < -1 || item.ParentIndex >= index)
            return false;
        if (item.ParentIndex >= 0 && items[item.ParentIndex].Type != PhotinoMenuItemType::Submenu)
            return false;

        switch (item.Type)
        {
            case PhotinoMenuItemType::Separator:
            {
                if (item.Role != PhotinoMenuItemRole::None)
                    return false;
                if (item.CommandId != 0)
                    return false;
                if (item.Id && *item.Id)
                    return false;
                if (item.Text && *item.Text)
                    return false;
                if (item.ShortcutKey && *item.ShortcutKey)
                    return false;

                break;
            }

            case PhotinoMenuItemType::Submenu:
            {
                // Submenus carry a command of their own: runtime updates address every node by
                // commandId, including "disable the File menu". The id identifies the node as
                // well, and the text becomes the menu bar title, so it is required even for the
                // container Apple retitles from the bundle name.
                if (item.CommandId < 1 || item.CommandId > 65535)
                    return false;
                if (!commandIds.emplace(item.CommandId, index).second)
                    return false;
                if (!item.Text || *item.Text == '\0')
                    return false;
                if (!item.Id || *item.Id == '\0')
                    return false;
                if (!ids.emplace(item.Id, index).second)
                    return false;
                if (item.ShortcutKey && *item.ShortcutKey)
                    return false;

                if (!IsContainerRole(item.Role))
                {
                    if (item.Role != PhotinoMenuItemRole::None)
                        return false;

                    break;
                }

                if (item.ParentIndex != -1)
                    return false;

                switch (item.Role)
                {
                    case PhotinoMenuItemRole::AppMenu: ++appMenuCount; break;
                    case PhotinoMenuItemRole::WindowMenu: ++windowMenuCount; break;
                    case PhotinoMenuItemRole::HelpMenu: ++helpMenuCount; break;
                    default: return false;
                }

                if (appMenuCount > 1 || windowMenuCount > 1 || helpMenuCount > 1)
                    return false;

                break;
            }

            case PhotinoMenuItemType::Command:
            {
                if (IsContainerRole(item.Role))
                    return false;
                if (item.CommandId < 1 || item.CommandId > 65535)
                    return false;
                if (!commandIds.emplace(item.CommandId, index).second)
                    return false;
                if (!item.Id || *item.Id == '\0')
                    return false;
                if (!ids.emplace(item.Id, index).second)
                    return false;
                if (!IsValidShortcutKey(item.ShortcutKey))
                    return false;

                // The title always comes from the model; an empty one would be an invisible item.
                if (!item.Text || *item.Text == '\0')
                    return false;

                break;
            }

            default:
                return false;
        }
    }

    return true;
}

bool PhotinoX::Native::IsRoleSupported(PhotinoMenuItemRole role) noexcept
{
    if (!IsValidRole(role))
        return false;

#if defined(__APPLE__)
    return role != PhotinoMenuItemRole::OpenDevTools;
#elif defined(_WIN32) || defined(__linux__)
    switch (role)
    {
        case PhotinoMenuItemRole::Undo:
        case PhotinoMenuItemRole::Redo:
        case PhotinoMenuItemRole::Cut:
        case PhotinoMenuItemRole::Copy:
        case PhotinoMenuItemRole::Paste:
        case PhotinoMenuItemRole::Delete:
        case PhotinoMenuItemRole::SelectAll:
        case PhotinoMenuItemRole::Hide:
        case PhotinoMenuItemRole::HideOthers:
        case PhotinoMenuItemRole::ShowAll:
        case PhotinoMenuItemRole::BringAllToFront:
            return false;
        default:
            return true;
    }
#else
    return false;
#endif
}

PhotinoMenuItemRoleFlags PhotinoX::Native::GetMenuItemRoleFlags(PhotinoMenuItemRole role) noexcept
{
    if (!IsValidRole(role))
        return PhotinoMenuItemRoleFlags::None;

    uint32_t flags = static_cast<uint32_t>(PhotinoMenuItemRoleFlags::Known);

    if (IsRoleSupported(role))
        flags |= static_cast<uint32_t>(PhotinoMenuItemRoleFlags::Supported);

    if (IsContainerRole(role))
        flags |= static_cast<uint32_t>(PhotinoMenuItemRoleFlags::Container);

    if (IsFrameworkRole(role))
        flags |= static_cast<uint32_t>(PhotinoMenuItemRoleFlags::Framework);

    return static_cast<PhotinoMenuItemRoleFlags>(flags);
}

PhotinoX::Native::PhotinoMenuRoleShortcut PhotinoX::Native::EffectiveShortcut(const PhotinoMenuItemInitParams& item) noexcept
{
    if (item.ShortcutKey && *item.ShortcutKey)
        return {item.ShortcutKey, item.ShortcutModifiers};

    return DefaultRoleShortcut(item.Role);
}

bool PhotinoX::Native::IsNavigationRoleAvailable(const Photino& window, PhotinoMenuItemRole role) noexcept
{
    switch (role)
    {
        case PhotinoMenuItemRole::Reload:
            return window.CanReloadWebView();
        case PhotinoMenuItemRole::GoBack:
            return window.CanGoBack();
        case PhotinoMenuItemRole::GoForward:
            return window.CanGoForward();
        default:
            return true;
    }
}
