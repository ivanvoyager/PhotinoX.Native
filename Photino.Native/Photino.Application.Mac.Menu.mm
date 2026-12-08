#ifdef __APPLE__

#import <Cocoa/Cocoa.h>

#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.Menu.h"
#include "Photino.Mac.State.h"
#include "Photino.Mac.WindowDelegate.h"
#include "Photino.Strings.h"
#include "Photino.h"

#include <atomic>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

using namespace PhotinoX::Native;

// orderFrontStandardAboutPanel: takes the application name from the bundle, and a
// framework-hosted app usually has no bundle. Keeping the name from the init params
// here makes the About panel show the same name as the menu item.
@interface PhotinoAboutPanelAction : NSObject
{
  @public
    NSString* applicationName;
}
- (void)showAboutPanel:(id)sender;
@end

@implementation PhotinoAboutPanelAction
- (void)showAboutPanel:(id)sender
{
    NSMutableDictionary* options = [NSMutableDictionary dictionary];

    if (applicationName)
        [options setObject:applicationName forKey:NSAboutPanelOptionApplicationName];

    [NSApp orderFrontStandardAboutPanelWithOptions:options];
}
@end

// Target of the items that come from the menu model. AppKit roles keep a nil target and
// are validated through the responder chain; model items point here, so the dispatcher
// is the one place that reports their state and forwards the invocation to the caller.
@interface PhotinoMenuItemDispatcher : NSObject
- (void)handleMenuItem:(NSMenuItem*)sender;
- (BOOL)validateMenuItem:(NSMenuItem*)item;
@end

namespace
{
    // Subscription installed through PhotinoApplication_SetMenuItemInvokedCallback.
    // Main thread only: written from the export, read from PhotinoMenuItemDispatcher.
    struct MenuInvokedCallbackState final
    {
        PhotinoMenuItemInvokedCallback callback = nullptr;
        void* state = nullptr;
    };

    MenuInvokedCallbackState& MenuInvokedCallback()
    {
        static MenuInvokedCallbackState value;
        return value;
    }

    // Per-item state of the model-driven menu: NSMenuItem.tag carries the commandId, so
    // everything else the dispatcher needs is looked up by it.
    struct CustomMenuItemInfo final
    {
        bool enabled = true;
        PhotinoMenuItemRole role = PhotinoMenuItemRole::None;
    };

    std::unordered_map<int32_t, CustomMenuItemInfo>& CustomMenuItemInfos()
    {
        static std::unordered_map<int32_t, CustomMenuItemInfo> value;
        return value;
    }

    // Defined with the menu model code below; declared here for the dispatcher.
    Photino* KeyWindowPhotino();
    void ExecuteFrameworkRole(PhotinoMenuItemRole role, Photino& window);

    // One dispatcher for the process lifetime; it carries no per-menu state.
    PhotinoMenuItemDispatcher* MenuItemDispatcher()
    {
        static PhotinoMenuItemDispatcher* dispatcher = [[PhotinoMenuItemDispatcher alloc] init];
        return dispatcher;
    }
}

@implementation PhotinoMenuItemDispatcher
- (void)handleMenuItem:(NSMenuItem*)sender
{
    const auto& infos = CustomMenuItemInfos();
    const auto found = infos.find(static_cast<int32_t>(sender.tag));
    if (found == infos.end())
        return;

    if (found->second.role != PhotinoMenuItemRole::None)
    {
        // Web view roles have no selector to send, so the active window performs the action
        // here. AppKit roles never reach the dispatcher because they keep a nil target.
        Photino* window = KeyWindowPhotino();
        if (window)
            ExecuteFrameworkRole(found->second.role, *window);

        return;
    }

    MenuInvokedCallbackState& subscription = MenuInvokedCallback();
    if (!subscription.callback)
        return;

    subscription.callback(subscription.state, nullptr, static_cast<int32_t>(sender.tag));
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    const auto& infos = CustomMenuItemInfos();
    const auto found = infos.find(static_cast<int32_t>(item.tag));

    // Items outside the model (there are none today) stay available.
    if (found == infos.end())
        return YES;

    if (found->second.role == PhotinoMenuItemRole::Reload)
    {
        // Content loaded from a string cannot be fetched again, so the item is greyed out
        // instead of doing nothing when clicked.
        Photino* window = KeyWindowPhotino();
        if (!window || !window->CanReloadWebView())
            return NO;
    }

    return found->second.enabled ? YES : NO;
}
@end

namespace
{
    // Process-global on purpose: NSApp.mainMenu outlives a PhotinoApplication
    // instance, and the menu is installed from the window constructor, which can run
    // before the application object exists. Main thread only — enforced by the assert
    // in the entry point.
    struct DefaultMenuState final
    {
        std::atomic<bool> applied{false};
        std::string applicationName;
        NSMenuItem* appItem = nil;
        NSMenuItem* aboutItem = nil;
        NSMenuItem* hideItem = nil;
        NSMenuItem* quitItem = nil;
    };

    DefaultMenuState& MenuState()
    {
        static DefaultMenuState state;
        return state;
    }

    // Set while a menu built from the model owns the menu bar. The default menu is
    // installed from the window constructor, which can run after SetMainMenu has already
    // been called, so it must not replace a custom menu.
    struct CustomMenuState final
    {
        bool applied = false;
        MenuModel Model;
    };

    CustomMenuState& CustomMenu()
    {
        static CustomMenuState state;
        return state;
    }

    // What is on screen right now: which window's model (nullptr for the application menu),
    // whether the default menu is shown, and the model revision it was built from. Rebuilding
    // on every key window change is wasteful when the owner and the model did not change.
    struct MenuPresentationState final
    {
        Photino* Window = nullptr;
        bool Default = false;
        uint64_t Revision = 0;
    };

    MenuPresentationState& MenuPresentation()
    {
        static MenuPresentationState state;
        return state;
    }

    // Bumped whenever a model changes; the presentation is rebuilt only when it differs.
    uint64_t& MenuRevision()
    {
        static uint64_t revision = 0;
        return revision;
    }

    // Defined next to the menu model code; declared here because the default menu path needs
    // it to rebuild the tree when the application name becomes known.
    Photino* KeyWindowPhotino();
    void ClearDefaultMenuPointers();

    // One action object for the process lifetime; it only carries the app name.
    PhotinoAboutPanelAction* AboutPanelAction()
    {
        static PhotinoAboutPanelAction* action = [[PhotinoAboutPanelAction alloc] init];
        return action;
    }


    void SetAboutPanelApplicationName(NSString* applicationName)
    {
        PhotinoAboutPanelAction* action = AboutPanelAction();

        [action->applicationName release];
        action->applicationName = [applicationName copy];
    }

    // Empty request means "the name is not known yet", which happens when the menu
    // is installed from the window constructor, before Run() reads the init params.
    NSString* ResolveApplicationName(std::string_view requestedName)
    {
        if (!requestedName.empty())
            return ToNSString(std::string(requestedName));

        return [[NSProcessInfo processInfo] processName];
    }

    NSMenuItem* AddItem(NSMenu* menu, NSString* title, SEL action, NSString* keyEquivalent)
    {
        NSMenuItem* item = [[[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:keyEquivalent] autorelease];
        [menu addItem:item];
        return item;
    }

    NSMenuItem* AddItem(NSMenu* menu, NSString* title, SEL action)
    {
        return AddItem(menu, title, action, @"");
    }

    void AddSeparator(NSMenu* menu)
    {
        [menu addItem:[NSMenuItem separatorItem]];
    }

    // Top-level menu with a submenu; the title of the top-level item is what the
    // menu bar shows, the title of the submenu is what AppKit uses internally.
    NSMenu* AddSubmenu(NSMenu* parentMenu, NSString* title)
    {
        NSMenuItem* item = [[[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""] autorelease];
        NSMenu* submenu = [[[NSMenu alloc] initWithTitle:title] autorelease];

        [item setSubmenu:submenu];
        [parentMenu addItem:item];

        return submenu;
    }

    // ---- shortcuts ---------------------------------------------------------------

    char LowerAscii(char value)
    {
        if (value >= 'A' && value <= 'Z')
            return static_cast<char>(value - 'A' + 'a');

        return value;
    }

    bool EqualsAsciiIgnoreCase(const std::string& value, const char* literal)
    {
        const size_t length = std::strlen(literal);
        if (value.size() != length)
            return false;

        for (size_t index = 0; index < length; ++index)
        {
            if (LowerAscii(value[index]) != LowerAscii(literal[index]))
                return false;
        }

        return true;
    }

    // One printable character that needs no Shift on the US layout.
    bool IsAllowedShortcutCharacter(char value)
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

    // Closed list shared with the other backends, compared without regard to case.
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

    bool IsValidShortcut(Utf8String key)
    {
        if (!key || *key == '\0')
            return true;

        const std::string value(key);
        if (value.size() == 1)
            return IsAllowedShortcutCharacter(LowerAscii(value[0]));

        return IsNamedShortcut(value);
    }

    NSString* CharacterString(unichar value)
    {
        return [NSString stringWithCharacters:&value length:1];
    }

    // nil when the key is valid for the contract but has no macOS equivalent (Insert).
    NSString* ShortcutKeyEquivalent(Utf8String key)
    {
        if (!key || *key == '\0')
            return nil;

        const std::string value(key);
        if (value.size() == 1)
            return [NSString stringWithFormat:@"%c", LowerAscii(value[0])];

        if (EqualsAsciiIgnoreCase(value, "enter")) return @"\r";
        if (EqualsAsciiIgnoreCase(value, "tab")) return @"\t";
        if (EqualsAsciiIgnoreCase(value, "escape")) return CharacterString(0x1B);
        if (EqualsAsciiIgnoreCase(value, "space")) return @" ";
        // The names come from Windows: "delete" is forward delete (VK_DELETE), "backspace"
        // is VK_BACK. AppKit names the same keys the other way round: the key labelled delete
        // on a Mac keyboard (⌫) sends NSDeleteCharacter (0x7F), forward delete sends
        // NSDeleteFunctionKey (0xF728).
        if (EqualsAsciiIgnoreCase(value, "backspace")) return CharacterString(NSDeleteCharacter);
        if (EqualsAsciiIgnoreCase(value, "delete")) return CharacterString(NSDeleteFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "left")) return CharacterString(NSLeftArrowFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "right")) return CharacterString(NSRightArrowFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "up")) return CharacterString(NSUpArrowFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "down")) return CharacterString(NSDownArrowFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "home")) return CharacterString(NSHomeFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "end")) return CharacterString(NSEndFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "pageup")) return CharacterString(NSPageUpFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "pagedown")) return CharacterString(NSPageDownFunctionKey);
        if (EqualsAsciiIgnoreCase(value, "plus")) return @"+";
        if (EqualsAsciiIgnoreCase(value, "minus")) return @"-";

        if (value.size() >= 2 && LowerAscii(value[0]) == 'f' && value[1] != '0')
        {
            const int number = std::atoi(value.c_str() + 1);
            if (number >= 1 && number <= 24)
                return CharacterString(static_cast<unichar>(NSF1FunctionKey + number - 1));
        }

        return nil;
    }

    NSEventModifierFlags ShortcutModifierFlags(PhotinoMenuShortcutModifiers modifiers)
    {
        NSEventModifierFlags flags = 0;

        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Primary))
            flags |= NSEventModifierFlagCommand;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Meta))
            flags |= NSEventModifierFlagCommand;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Control))
            flags |= NSEventModifierFlagControl;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Alt))
            flags |= NSEventModifierFlagOption;
        if (HasModifier(modifiers, PhotinoMenuShortcutModifiers::Shift))
            flags |= NSEventModifierFlagShift;

        return flags;
    }

    // ---- roles -------------------------------------------------------------------

    bool IsFrameworkRole(PhotinoMenuItemRole role)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::Reload:
            case PhotinoMenuItemRole::ToggleDevTools:
            case PhotinoMenuItemRole::ZoomIn:
            case PhotinoMenuItemRole::ZoomOut:
            case PhotinoMenuItemRole::ResetZoom:
                return true;
            default:
                return false;
        }
    }

    // nil for framework roles and for None: those are handled by the dispatcher.
    SEL AppKitRoleSelector(PhotinoMenuItemRole role)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::About: return @selector(showAboutPanel:);
            case PhotinoMenuItemRole::Quit: return @selector(terminate:);
            case PhotinoMenuItemRole::Hide: return @selector(hide:);
            case PhotinoMenuItemRole::HideOthers: return @selector(hideOtherApplications:);
            case PhotinoMenuItemRole::ShowAll: return @selector(unhideAllApplications:);
            case PhotinoMenuItemRole::BringAllToFront: return @selector(arrangeInFront:);
            case PhotinoMenuItemRole::Undo: return @selector(undo:);
            case PhotinoMenuItemRole::Redo: return @selector(redo:);
            case PhotinoMenuItemRole::Cut: return @selector(cut:);
            case PhotinoMenuItemRole::Copy: return @selector(copy:);
            case PhotinoMenuItemRole::Paste: return @selector(paste:);
            case PhotinoMenuItemRole::Delete: return @selector(delete:);
            case PhotinoMenuItemRole::SelectAll: return @selector(selectAll:);
            case PhotinoMenuItemRole::MinimizeWindow: return @selector(performMiniaturize:);
            case PhotinoMenuItemRole::CloseWindow: return @selector(performClose:);
            case PhotinoMenuItemRole::ToggleFullScreen: return @selector(toggleFullScreen:);
            default: return nil;
        }
    }

    struct RoleShortcut final
    {
        const char* Key = nullptr;
        PhotinoMenuShortcutModifiers Modifiers = PhotinoMenuShortcutModifiers::None;
    };

    // Defaults from the plan. ToggleFullScreen has none on macOS: the system already adds
    // "Enter Full Screen" with ⌃⌘F to the Window menu, and a duplicate key equivalent
    // would make the choice depend on the order of the menus.
    RoleShortcut DefaultRoleShortcut(PhotinoMenuItemRole role)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::Quit:
                return {"q", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Undo:
                return {"z", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Redo:
                return {"z", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Shift};
            case PhotinoMenuItemRole::Cut:
                return {"x", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Copy:
                return {"c", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Paste:
                return {"v", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::SelectAll:
                return {"a", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::CloseWindow:
                return {"w", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::Reload:
                return {"r", PhotinoMenuShortcutModifiers::Primary};
            case PhotinoMenuItemRole::ToggleDevTools:
                return {"i", PhotinoMenuShortcutModifiers::Primary | PhotinoMenuShortcutModifiers::Alt};
            default:
                return {};
        }
    }

    // ---- default application menu ------------------------------------------------

    struct DefaultAppMenuItems final
    {
        NSMenuItem* About = nil;
        NSMenuItem* Hide = nil;
        NSMenuItem* Quit = nil;
    };

    // Application menu in the HIG order. outItems is optional: the caller needs the item
    // pointers only to retitle them when the application name changes.
    NSMenu* BuildDefaultAppMenu(NSString* appName, DefaultAppMenuItems* outItems = nullptr)
    {
        NSMenu* appMenu = [[[NSMenu alloc] initWithTitle:appName] autorelease];

        NSMenuItem* aboutItem = AddItem(appMenu, [@"About " stringByAppendingString:appName], @selector(showAboutPanel:));
        [aboutItem setTarget:AboutPanelAction()];

        AddSeparator(appMenu);
        NSMenuItem* hideItem = AddItem(appMenu, [@"Hide " stringByAppendingString:appName], @selector(hide:), @"h");

        NSMenuItem* hideOthersItem = AddItem(appMenu, @"Hide Others", @selector(hideOtherApplications:), @"h");
        [hideOthersItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];

        AddItem(appMenu, @"Show All", @selector(unhideAllApplications:));

        AddSeparator(appMenu);
        NSMenuItem* quitItem = AddItem(appMenu, [@"Quit " stringByAppendingString:appName], @selector(terminate:), @"q");

        if (outItems)
        {
            outItems->About = aboutItem;
            outItems->Hide = hideItem;
            outItems->Quit = quitItem;
        }

        return appMenu;
    }

    // ---- validation ---------------------------------------------------------------

    // Full check before anything is built: a rejected tree must leave the menu on screen
    // untouched, so this function has no side effects at all.
    bool ValidateMenuTree(const PhotinoMenuItemInitParams* items, int32_t count)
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
                    // Submenus carry a command of their own: runtime updates address every
                    // node by commandId, including "disable the File menu". The id identifies
                    // the node as well, and the text becomes the menu bar title, so it is
                    // required even for the container macOS retitles.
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
                    if (!IsValidShortcut(item.ShortcutKey))
                        return false;

                    // The title always comes from the model; an empty one would be an
                    // invisible item.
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

    // ---- building from the model ---------------------------------------------------

    NSMenuItem* CreateModelItem(const PhotinoMenuItemInitParams& item)
    {
        if (item.Type == PhotinoMenuItemType::Separator)
            return [NSMenuItem separatorItem];

        NSString* const text = item.Text && *item.Text ? ToNSString(ToPlatformString(item.Text)) : @"";

        if (item.Type == PhotinoMenuItemType::Submenu)
        {
            NSMenuItem* menuItem = [[[NSMenuItem alloc] initWithTitle:text action:nil keyEquivalent:@""] autorelease];
            [menuItem setSubmenu:[[[NSMenu alloc] initWithTitle:text] autorelease]];
            [menuItem setTag:item.CommandId];

            return menuItem;
        }

        NSString* const title = text;

        NSString* keyEquivalent = ShortcutKeyEquivalent(item.ShortcutKey);
        PhotinoMenuShortcutModifiers modifiers = item.ShortcutModifiers;

        if (!item.ShortcutKey || *item.ShortcutKey == '\0')
        {
            const RoleShortcut roleShortcut = DefaultRoleShortcut(item.Role);
            if (roleShortcut.Key)
            {
                keyEquivalent = ShortcutKeyEquivalent(roleShortcut.Key);
                modifiers = roleShortcut.Modifiers;
            }
        }

        SEL action = nil;
        id target = nil;
        bool enabled = item.Enabled;

        if (item.Role == PhotinoMenuItemRole::None || IsFrameworkRole(item.Role))
        {
            action = @selector(handleMenuItem:);
            target = MenuItemDispatcher();

            // ToggleDevTools has no macOS implementation in v1: WKWebView cannot open the
            // Web Inspector programmatically, so the item is created disabled instead of
            // pretending to work.
            if (item.Role == PhotinoMenuItemRole::ToggleDevTools)
                enabled = false;
        }
        else
        {
            action = AppKitRoleSelector(item.Role);
            target = item.Role == PhotinoMenuItemRole::About ? (id)AboutPanelAction() : nil;
        }

        NSMenuItem* menuItem = [[[NSMenuItem alloc] initWithTitle:title
                                                          action:action
                                                   keyEquivalent:keyEquivalent ? keyEquivalent : @""] autorelease];
        [menuItem setTarget:target];
        [menuItem setTag:item.CommandId];
        [menuItem setKeyEquivalentModifierMask:ShortcutModifierFlags(modifiers)];
        [menuItem setState:item.Checked ? NSControlStateValueOn : NSControlStateValueOff];

        if (target == MenuItemDispatcher())
        {
            // AppKit asks the dispatcher for the state of these items; for AppKit roles the
            // responder chain owns it, so the model flag is ignored there.
            CustomMenuItemInfos()[item.CommandId] = CustomMenuItemInfo{enabled, item.Role};
            [menuItem setEnabled:enabled];
        }

        return menuItem;
    }

    // Builds the menu bar from the model. Returns nil only when a parent index points at a
    // node without a submenu, which the validator already rejects.
    NSMenu* BuildMenuTree(const PhotinoMenuItemInitParams* items, int32_t count, NSString* appName, NSMenu** windowMenu, NSMenu** helpMenu)
    {
        NSMenu* mainMenu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
        std::vector<NSMenu*> submenus(static_cast<size_t>(count), nil);

        *windowMenu = nil;
        *helpMenu = nil;

        // Top level first: the application menu is forced to the front, Help to the end,
        // everything else keeps the order of the array.
        int32_t appMenuIndex = -1;
        int32_t helpMenuIndex = -1;

        for (int32_t index = 0; index < count; ++index)
        {
            if (items[index].ParentIndex != -1)
                continue;

            if (items[index].Role == PhotinoMenuItemRole::AppMenu)
                appMenuIndex = index;
            else if (items[index].Role == PhotinoMenuItemRole::HelpMenu)
                helpMenuIndex = index;
        }

        auto addTopLevelItem = [&](int32_t index)
        {
            if (index < 0)
                return;

            NSMenuItem* menuItem = CreateModelItem(items[index]);
            [mainMenu addItem:menuItem];

            if (items[index].Type == PhotinoMenuItemType::Submenu)
                submenus[static_cast<size_t>(index)] = [menuItem submenu];
        };

        if (appMenuIndex >= 0)
        {
            addTopLevelItem(appMenuIndex);
        }
        else
        {
            // The application menu is part of every menu bar: without it the app loses About
            // and Quit, so the default one is inserted when the model has none.
            NSMenuItem* appItem = [[[NSMenuItem alloc] initWithTitle:appName action:nil keyEquivalent:@""] autorelease];
            [appItem setSubmenu:BuildDefaultAppMenu(appName)];
            [mainMenu addItem:appItem];
        }

        for (int32_t index = 0; index < count; ++index)
        {
            if (items[index].ParentIndex != -1 || index == appMenuIndex || index == helpMenuIndex)
                continue;

            addTopLevelItem(index);
        }

        addTopLevelItem(helpMenuIndex);

        // Children in array order: preorder guarantees the parent exists by now.
        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = items[index];
            if (item.ParentIndex < 0)
                continue;

            NSMenu* parentMenu = submenus[static_cast<size_t>(item.ParentIndex)];
            if (!parentMenu)
                return nil;

            NSMenuItem* menuItem = CreateModelItem(item);
            [parentMenu addItem:menuItem];

            if (item.Type == PhotinoMenuItemType::Submenu)
                submenus[static_cast<size_t>(index)] = [menuItem submenu];
        }

        for (int32_t index = 0; index < count; ++index)
        {
            if (items[index].Role == PhotinoMenuItemRole::WindowMenu)
                *windowMenu = submenus[static_cast<size_t>(index)];
            else if (items[index].Role == PhotinoMenuItemRole::HelpMenu)
                *helpMenu = submenus[static_cast<size_t>(index)];
        }

        return mainMenu;
    }

    // Default application menu, macOS HIG layout: the application menu first, Edit
    // next, Window last. Help is not created while it has no items, and Preferences
    // is not offered until there is a handler.
    //
    //   <AppName>              About <AppName>
    //                          ─────────────────────────────
    //                          Hide <AppName>            ⌘H
    //                          Hide Others              ⌘⌥H
    //                          Show All
    //                          ─────────────────────────────
    //                          Quit <AppName>            ⌘Q
    //
    //   Edit                   Undo                      ⌘Z
    //                          Redo                     ⇧⌘Z
    //                          ─────────────────────────────
    //                          Cut                       ⌘X
    //                          Copy                      ⌘C
    //                          Paste                     ⌘V
    //                          Delete
    //                          Select All                ⌘A
    //
    //   Window                 Minimize                  ⌘M
    //                          Zoom
    //                          ─────────────────────────────
    //                          Close                     ⌘W
    //                          ─────────────────────────────
    //                          Bring All to Front
    //
    // Standard items keep a nil target on purpose: AppKit routes them through the
    // responder chain and validates enabled/disabled state on its own, so the
    // menu follows the focused control instead of our bookkeeping. The Window menu
    // is also registered with [NSApp setWindowsMenu:], which makes macOS append the
    // list of open windows to it.
    //
    // appName is applied to the items that carry it (About/Hide/Quit). The label of
    // the application menu itself is drawn by macOS from the bundle/executable name
    // and ignores this item's title, so for a framework-hosted app without a bundle
    // the bar keeps showing the process name while the items show the configured one.
    void ApplyDefaultMenu(NSString* appName)
    {
        NSMenu* mainMenu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

        NSMenuItem* appItem = [[[NSMenuItem alloc] initWithTitle:appName action:nil keyEquivalent:@""] autorelease];
        DefaultAppMenuItems appMenuItems;
        [appItem setSubmenu:BuildDefaultAppMenu(appName, &appMenuItems)];
        [mainMenu addItem:appItem];

        MenuState().appItem = appItem;
        MenuState().aboutItem = appMenuItems.About;
        MenuState().hideItem = appMenuItems.Hide;
        MenuState().quitItem = appMenuItems.Quit;

        NSMenu* editMenu = AddSubmenu(mainMenu, @"Edit");
        AddItem(editMenu, @"Undo", @selector(undo:), @"z");
        NSMenuItem* redoItem = AddItem(editMenu, @"Redo", @selector(redo:), @"z");
        [redoItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagShift];
        AddSeparator(editMenu);
        AddItem(editMenu, @"Cut", @selector(cut:), @"x");
        AddItem(editMenu, @"Copy", @selector(copy:), @"c");
        AddItem(editMenu, @"Paste", @selector(paste:), @"v");
        AddItem(editMenu, @"Delete", @selector(delete:));
        AddItem(editMenu, @"Select All", @selector(selectAll:), @"a");

        NSMenu* windowMenu = AddSubmenu(mainMenu, @"Window");
        AddItem(windowMenu, @"Minimize", @selector(performMiniaturize:), @"m");
        AddItem(windowMenu, @"Zoom", @selector(performZoom:));
        AddSeparator(windowMenu);
        AddItem(windowMenu, @"Close", @selector(performClose:), @"w");
        AddSeparator(windowMenu);
        AddItem(windowMenu, @"Bring All to Front", @selector(arrangeInFront:));

        SetAboutPanelApplicationName(appName);
        MenuState().applicationName = [appName UTF8String];

        [NSApp setWindowsMenu:windowMenu];
        [NSApp setMainMenu:mainMenu];
    }

    // The menu already exists: rename only the items that contain the app name.
    // Rebuilding with setMainMenu: would drop item state and flicker the menu bar.
    void UpdateApplicationMenuTitles(NSString* appName)
    {
        [MenuState().appItem setTitle:appName];
        [MenuState().aboutItem setTitle:[@"About " stringByAppendingString:appName]];
        [MenuState().hideItem setTitle:[@"Hide " stringByAppendingString:appName]];
        [MenuState().quitItem setTitle:[@"Quit " stringByAppendingString:appName]];

        SetAboutPanelApplicationName(appName);
        MenuState().applicationName = [appName UTF8String];

        // Only the item titles change here: macOS keeps drawing the menu bar title
        // from the application name (bundle name), not from the app item's title.
    }
}

void PhotinoX::Native::ApplyDefaultApplicationMenu(std::string_view applicationName)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    @autoreleasepool
    {
        // Do not rely on the caller having created NSApplication already.
        EnsureApplication();

        // EnsureApplication() guarantees NSApplication; keep the runtime guard for
        // release builds and do not mark the menu as applied when NSApp is missing.
        assert(NSApp);
        if (!NSApp)
            return;

        NSString* appName = ResolveApplicationName(applicationName);

        // A menu built from the model owns the menu bar. The default menu is installed from
        // the window constructor, which can run after SetMainMenu has already been called,
        // so remembering the name is all that is left to do here.
        if (CustomMenu().applied)
        {
            // The name can become known after the model menu was installed: the window
            // constructor runs before Run reads the init params. Rebuilding the tree is what
            // retitles the generated application menu inside it, and nothing keeps pointers
            // into a menu that may already be gone.
            const std::string resolvedName = [appName UTF8String];
            if (MenuState().applicationName != resolvedName)
            {
                MenuState().applicationName = resolvedName;

                // The revision forces the rebuild: the owner and the model did not change, but
                // the generated application menu inside them has to pick the name up.
                ++MenuRevision();

                ApplyMenuForWindow(KeyWindowPhotino());
            }

            return;
        }

        if (MenuState().applied.load())
        {
            if (MenuState().applicationName == [appName UTF8String])
                return;

            UpdateApplicationMenuTitles(appName);
            return;
        }

        ApplyDefaultMenu(appName);

        // Marked only after the menu is really installed: a failed build must not
        // silently look "applied" on the next call.
        MenuState().applied.store(true);
    }
}

void PhotinoX::Native::ResetDefaultApplicationMenuState()
{
    MenuState().applied.store(false);
    MenuState().applicationName.clear();

    ClearDefaultMenuPointers();

    // A new run starts from the default menu, and the model items of the previous run are
    // gone together with it.
    CustomMenu().applied = false;
    CustomMenuItemInfos().clear();

    MenuPresentation() = MenuPresentationState{};
    ++MenuRevision();

    SetAboutPanelApplicationName(nil);
}

void PhotinoX::Native::SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state)
{
    MenuInvokedCallback().callback = callback;
    MenuInvokedCallback().state = state;
}

namespace
{
    void ClearMenuModel(MenuModel& model)
    {
        model.Items.clear();
        model.Strings.clear();
    }

    // The default menu items are retitled by UpdateApplicationMenuTitles, so they are kept
    // only while the default menu is the one on screen. Dropping the pointers together with
    // the "applied" flag is what keeps that state consistent.
    void ClearDefaultMenuPointers()
    {
        MenuState().appItem = nil;
        MenuState().aboutItem = nil;
        MenuState().hideItem = nil;
        MenuState().quitItem = nil;
    }

    // Copies the tree and every string it points at. Room for all strings is reserved up
    // front, so the pointers stored in Items stay valid and the caller memory is free after
    // the call.
    void FillMenuModel(MenuModel& model, const PhotinoMenuItemInitParams* items, int32_t count)
    {
        ClearMenuModel(model);

        if (!items || count <= 0)
            return;

        const size_t itemCount = static_cast<size_t>(count);

        // Pass 1: every string. The vector is sized before the items point into it, so no
        // reallocation can invalidate those pointers afterwards.
        for (int32_t index = 0; index < count; ++index)
        {
            const PhotinoMenuItemInitParams& item = items[index];

            if (item.Id && *item.Id)
                model.Strings.emplace_back(item.Id);
            if (item.Text && *item.Text)
                model.Strings.emplace_back(item.Text);
            if (item.ShortcutKey && *item.ShortcutKey)
                model.Strings.emplace_back(item.ShortcutKey);
        }

        // Pass 2: the items, pointing at the strings stored above in the same order. If a
        // string field is added to the ABI, both loops have to learn about it — nothing else.
        model.Items.reserve(itemCount);
        size_t stringIndex = 0;

        for (int32_t index = 0; index < count; ++index)
        {
            PhotinoMenuItemInitParams item = items[index];

            if (item.Id && *item.Id)
                item.Id = model.Strings[stringIndex++].c_str();
            if (item.Text && *item.Text)
                item.Text = model.Strings[stringIndex++].c_str();
            if (item.ShortcutKey && *item.ShortcutKey)
                item.ShortcutKey = model.Strings[stringIndex++].c_str();

            model.Items.push_back(item);
        }

        assert(stringIndex == model.Strings.size());
    }

    Photino* PhotinoForWindow(NSWindow* window)
    {
        if (!window)
            return nullptr;

        id delegate = [window delegate];
        if (![delegate isKindOfClass:[WindowDelegate class]])
            return nullptr;

        return static_cast<WindowDelegate*>(delegate)->photino;
    }

    // The window that owns the menu bar right now, or nullptr when there is none. Before the
    // run loop starts there is no key window yet, so the main window is the best candidate:
    // that is the window the menu will belong to as soon as the application activates.
    Photino* KeyWindowPhotino()
    {
        Photino* window = PhotinoForWindow([NSApp keyWindow]);
        if (window)
            return window;

        return PhotinoForWindow([NSApp mainWindow]);
    }

    void ApplyMenuModel(const MenuModel& model)
    {
        NSMenu* windowMenu = nil;
        NSMenu* helpMenu = nil;
        NSMenu* mainMenu = BuildMenuTree(model.Items.data(), static_cast<int32_t>(model.Items.size()),
                                         ResolveApplicationName(MenuState().applicationName), &windowMenu, &helpMenu);
        if (!mainMenu)
            return;

        // Register first: AppKit reads the windows and help menus while the main menu is
        // being installed, and nil clears a registration left by a previous tree.
        [NSApp setWindowsMenu:windowMenu];
        [NSApp setHelpMenu:helpMenu];
        [NSApp setMainMenu:mainMenu];

        // The default menu is gone from the screen together with its item pointers.
        MenuState().applied.store(false);
        ClearDefaultMenuPointers();
    }

    void ExecuteFrameworkRole(PhotinoMenuItemRole role, Photino& window)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::Reload:
                window.ReloadWebView();
                break;

            case PhotinoMenuItemRole::ZoomIn:
            {
                int zoom = 100;
                window.GetZoom(&zoom);
                window.SetZoom(zoom + 10);
                break;
            }

            case PhotinoMenuItemRole::ZoomOut:
            {
                int zoom = 100;
                window.GetZoom(&zoom);
                window.SetZoom(zoom - 10);
                break;
            }

            case PhotinoMenuItemRole::ResetZoom:
                window.SetZoom(100);
                break;

            default:
                // ToggleDevTools is created disabled on macOS: WKWebView cannot open the Web
                // Inspector programmatically, so this branch is unreachable by design.
                break;
        }
    }
}

void PhotinoX::Native::ApplyMenuForWindow(Photino* window)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    @autoreleasepool
    {
        EnsureApplication();

        assert(NSApp);
        if (!NSApp)
            return;

        Photino* const owner = window != nullptr && !window->Platform().menuModel.Empty() ? window : nullptr;
        const bool useDefault = owner == nullptr && !(CustomMenu().applied && !CustomMenu().Model.Empty());

        MenuPresentationState& presentation = MenuPresentation();
        const uint64_t revision = MenuRevision();

        // Switching between two windows that have no menus of their own lands on the same
        // menu, so the rebuild is skipped instead of walking the tree again.
        if (presentation.Window == owner && presentation.Default == useDefault && presentation.Revision == revision)
            return;

        // The map describes the tree that is on screen, so it is rebuilt together with it.
        CustomMenuItemInfos().clear();

        if (owner)
        {
            ApplyMenuModel(owner->Platform().menuModel);
            presentation = MenuPresentationState{owner, false, revision};
            return;
        }

        if (!useDefault)
        {
            ApplyMenuModel(CustomMenu().Model);
            presentation = MenuPresentationState{nullptr, false, revision};
            return;
        }

        // Nothing owns the menu bar, so the default menu does.
        MenuState().applied.store(false);
        ApplyDefaultApplicationMenu(MenuState().applicationName);
        presentation = MenuPresentationState{nullptr, true, revision};
    }
}

bool PhotinoX::Native::SetApplicationMenu(const PhotinoMenuItemInitParams* items, int32_t count)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    @autoreleasepool
    {
        // The menu can be installed before the application exists (the window constructor
        // runs first), so the shared application is created here too.
        EnsureApplication();

        assert(NSApp);
        if (!NSApp)
            return false;

        if (count == 0)
        {
            // Removing the custom menu drops its model: whatever the active window owns, or
            // the default menu, takes over.
            ClearMenuModel(CustomMenu().Model);
            CustomMenu().applied = false;

            ++MenuRevision();

            MenuState().applied.store(false);
            ApplyMenuForWindow(KeyWindowPhotino());

            return true;
        }

        if (!ValidateMenuTree(items, count))
            return false;

        FillMenuModel(CustomMenu().Model, items, count);
        CustomMenu().applied = true;

        ++MenuRevision();

        // Remembered because the tree is rebuilt on every key window change, and the
        // generated application menu title comes from it.
        MenuState().applicationName = [ResolveApplicationName(MenuState().applicationName) UTF8String];

        ApplyMenuForWindow(KeyWindowPhotino());

        return true;
    }
}

bool PhotinoX::Native::SetWindowMenu(Photino* window, const PhotinoMenuItemInitParams* items, int32_t count)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    if (!window)
        return false;

    @autoreleasepool
    {
        EnsureApplication();

        MacState& platform = window->Platform();

        if (count == 0)
        {
            ClearMenuModel(platform.menuModel);

            ++MenuRevision();

            if ([platform.window isKeyWindow])
                ApplyMenuForWindow(window);

            return true;
        }

        if (!ValidateMenuTree(items, count))
            return false;

        FillMenuModel(platform.menuModel, items, count);

        ++MenuRevision();

        // A menu of a window that is not active yet is applied when it becomes key.
        if ([platform.window isKeyWindow])
            ApplyMenuForWindow(window);

        return true;
    }
}

// TEMPORARY smoke check for the stage 2 acceptance run. Removed as soon as the stage is
// accepted: it exists only because the managed menu API arrives in stage 4.
void PhotinoX::Native::RunMenuSmoke(Photino* window)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    auto makeItem = [](const char* id, int32_t commandId, const char* text, PhotinoMenuItemType type,
                       PhotinoMenuItemRole role, int32_t parentIndex)
    {
        PhotinoMenuItemInitParams item{};
        item.Size = static_cast<int32_t>(sizeof(PhotinoMenuItemInitParams));
        item.AbiVersion = PhotinoMenuItemInitParams::NativeAbiVersion;
        item.CommandId = commandId;
        item.Id = id;
        item.Text = text;
        item.Type = type;
        item.Role = role;
        item.Enabled = true;
        item.ParentIndex = parentIndex;
        return item;
    };

    std::vector<PhotinoMenuItemInitParams> mainMenuItems;
    mainMenuItems.push_back(makeItem("smoke.app", 100, "PhotinoX Menu demo", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::AppMenu, -1));
    mainMenuItems.push_back(makeItem("smoke.app.about", 101, "About PhotinoX Menu demo", PhotinoMenuItemType::Command, PhotinoMenuItemRole::About, 0));
    mainMenuItems.push_back(makeItem("smoke.app.quit", 102, "Quit PhotinoX Menu demo", PhotinoMenuItemType::Command, PhotinoMenuItemRole::Quit, 0));
    mainMenuItems.push_back(makeItem("smoke.file", 103, "File", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::None, -1));
    mainMenuItems.push_back(makeItem("smoke.file.reload", 104, "Reload", PhotinoMenuItemType::Command, PhotinoMenuItemRole::Reload, 3));
    mainMenuItems.push_back(makeItem("smoke.test", 105, "Smoke item", PhotinoMenuItemType::Command, PhotinoMenuItemRole::None, 3));
    mainMenuItems.push_back(makeItem("smoke.edit", 106, "Edit", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::None, -1));
    mainMenuItems.push_back(makeItem("smoke.edit.copy", 107, "Copy", PhotinoMenuItemType::Command, PhotinoMenuItemRole::Copy, 6));
    mainMenuItems.push_back(makeItem("smoke.window", 108, "Window", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::WindowMenu, -1));
    mainMenuItems.push_back(makeItem("smoke.window.close", 109, "Close", PhotinoMenuItemType::Command, PhotinoMenuItemRole::CloseWindow, 8));

    std::vector<PhotinoMenuItemInitParams> windowMenuItems;
    windowMenuItems.push_back(makeItem("smoke.own", 200, "Window menu", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::None, -1));
    windowMenuItems.push_back(makeItem("smoke.own.item", 201, "From window menu", PhotinoMenuItemType::Command, PhotinoMenuItemRole::None, 0));
    windowMenuItems.push_back(makeItem("smoke.own.window", 202, "Window", PhotinoMenuItemType::Submenu, PhotinoMenuItemRole::WindowMenu, -1));
    windowMenuItems.push_back(makeItem("smoke.own.close", 203, "Close", PhotinoMenuItemType::Command, PhotinoMenuItemRole::CloseWindow, 2));

    // "window" makes the smoke install a window menu too: the bar then shows the window
    // tree instead of the application tree, which is what the key window rule is about.
    const char* const mode = std::getenv("PHOTINOX_MENU_SMOKE");
    const bool withWindowMenu = mode != nullptr && std::strcmp(mode, "window") == 0;

    // "url" loads a page that has a URL, so the Reload role has something it can fetch
    // again; the page prints the current time, which makes the reload visible.
    if (mode != nullptr && std::strcmp(mode, "url") == 0 && window != nullptr)
    {
        NSString* const html = @"<html><body style=\"font:20px -apple-system\">reload test "
            "<span id=\"t\"></span><script>document.getElementById('t').textContent = "
            "new Date().toLocaleTimeString()</script></body></html>";
        NSString* const dataUrl = [@"data:text/html;base64,"
            stringByAppendingString:[[html dataUsingEncoding:NSUTF8StringEncoding]
                base64EncodedStringWithOptions:0]];

        window->NavigateToUrl([dataUrl UTF8String]);
    }

    int iterations = 1;
    if (const char* value = std::getenv("PHOTINOX_MENU_SMOKE_ITERATIONS"))
    {
        const int parsed = std::atoi(value);
        if (parsed > 0)
            iterations = parsed;
    }

    // Rebuilding the whole tree many times is what the leak check looks at.
    for (int index = 0; index < iterations - 1; ++index)
    {
        SetApplicationMenu(mainMenuItems.data(), static_cast<int32_t>(mainMenuItems.size()));

        if (withWindowMenu)
            SetWindowMenu(window, windowMenuItems.data(), static_cast<int32_t>(windowMenuItems.size()));

        SetApplicationMenu(nullptr, 0);

        if (withWindowMenu)
            SetWindowMenu(window, nullptr, 0);
    }

    SetMenuItemInvokedCallback([](void*, void*, int32_t commandId) {
        std::fprintf(stderr, "PhotinoX:menu-smoke: invoked commandId=%d\n", commandId);
    }, nullptr);

    SetApplicationMenu(mainMenuItems.data(), static_cast<int32_t>(mainMenuItems.size()));

    if (withWindowMenu)
        SetWindowMenu(window, windowMenuItems.data(), static_cast<int32_t>(windowMenuItems.size()));

    std::fprintf(stderr, "PhotinoX:menu-smoke: installed iterations=%d windowMenu=%d\n",
                 iterations, withWindowMenu && window != nullptr ? 1 : 0);
}

#endif
