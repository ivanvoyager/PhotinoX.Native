#ifdef __APPLE__

#import <Cocoa/Cocoa.h>

#include "Photino.Application.h"
#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.Menu.h"
#include "Photino.Mac.State.h"
#include "Photino.Mac.WindowDelegate.h"
#include "Photino.Strings.h"
#include "Photino.h"
#include "version.h"

#include <atomic>
#include <cassert>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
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

    // Only when the bundle has no version: otherwise the option would hide the application's own.
    // An empty string counts as no version too: a bundle that ships CFBundleShortVersionString as
    // <string></string> has nothing to show, and without this the panel would print the build only.
    NSString* bundleVersion = [[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleShortVersionString"];

    if (bundleVersion.length == 0)
        [options setObject:[NSString stringWithFormat:@"PhotinoX %s", VER_STR]
                    forKey:NSAboutPanelOptionApplicationVersion];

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
    // State of the framework default application menu.
    struct DefaultMenuState final
    {
        std::string applicationName;      // name used to retitle the default items; empty until known
        NSMenuItem* appItem = nil;        // default items retitled with the application name
        NSMenuItem* aboutItem = nil;
        NSMenuItem* hideItem = nil;
        NSMenuItem* quitItem = nil;

        // True while the default menu owns the menu bar.
        bool IsApplied() const noexcept { return applied.load(); }

        // Marks the default menu as installed.
        void Attach() noexcept { applied.store(true); }

        // The default menu items are retitled by UpdateApplicationMenuTitles, so they are kept
        // only while the default menu is the one on screen. Dropping the pointers together with
        // the "applied" flag is what keeps that state consistent.
        void Detach() noexcept
        {
            applied.store(false);
            ClearPointers();
        }

        // Drops the default menu state before a new run.
        void Reset() noexcept
        {
            Detach();
            applicationName.clear();
        }

    private:
        std::atomic<bool> applied{false}; // default menu is installed and owns the menu bar

        // Drops the retitled item pointers.
        void ClearPointers() noexcept
        {
            appItem = nil;
            aboutItem = nil;
            hideItem = nil;
            quitItem = nil;
        }
    };

    // Set while a menu built from the model owns the menu bar. The default menu is installed from
    // the window constructor, which can run after SetMainMenu has already been called, so it must
    // not replace a custom menu.
    struct CustomMenuState final
    {
        MenuModel Model; // application menu model; empty when no custom menu is set

        // True while a model-built application menu owns the menu bar.
        bool IsApplied() const noexcept { return applied; }

        // Marks the model-built application menu as installed.
        void Attach() noexcept { applied = true; }

        // Drops the model and the applied flag.
        void Detach() noexcept
        {
            applied = false;
            ClearMenuModel(Model);
        }

        // Restores the applied flag without touching the model.
        void SetApplied(bool value) noexcept { applied = value; }

    private:
        bool applied = false; // a model-built application menu owns the menu bar
    };

    // Per-item state of the model-driven menu: NSMenuItem.tag carries the commandId, so
    // everything else the dispatcher needs is looked up by it.
    struct CustomMenuItemInfo final
    {
        bool enabled = true; // what validateMenuItem: reports for the item
        PhotinoMenuItemRole role = PhotinoMenuItemRole::None; // role run by the dispatcher; None = plain command
    };

    // What is on screen right now: which window's model (nullptr for the application menu),
    // whether the default menu is shown, the model revision it was built from, and the per-item
    // state of that presented tree. Rebuilding on every key window change is wasteful when the
    // owner and the model did not change.
    struct MenuPresentationState final
    {
        Photino* Window = nullptr;        // window whose menu is shown; nullptr for the application menu
        bool DefaultMenuShown = false;    // the default application menu is shown
        uint64_t BuiltRevision = 0;       // ModelRevision value the shown menu was built from

        // Owned by the presented tree; cleared when it is rebuilt.
        std::unordered_map<int32_t, CustomMenuItemInfo> CustomMenuItemInfos; // per-item state by commandId
        std::unordered_map<int32_t, NSMenuItem*> LiveMenuItems;              // live items by commandId

        // Drops the per-item state of the shown tree.
        void ClearItems() noexcept
        {
            CustomMenuItemInfos.clear();
            LiveMenuItems.clear();
        }

        // Forgets the shown menu and its per-item state.
        void Reset() noexcept
        {
            Window = nullptr;
            DefaultMenuShown = false;
            BuiltRevision = 0;
            ClearItems();
        }

        // Records the tree that was just installed.
        void SetBuilt(Photino* window, bool defaultMenuShown, uint64_t revision) noexcept
        {
            Window = window;
            DefaultMenuShown = defaultMenuShown;
            BuiltRevision = revision;
        }

        // True when the shown tree is still the one to keep.
        bool Matches(Photino* window, bool defaultMenuShown, uint64_t revision) const noexcept
        {
            return Window == window && DefaultMenuShown == defaultMenuShown && BuiltRevision == revision;
        }
    };

    // One process-global block for everything the AppKit menu bar keeps between calls. It is
    // deliberately not part of MacApplicationState: the menu bar is process-wide and can be
    // touched from the window constructor or from AppKit callbacks before the application object
    // exists.
    struct MacMenuState final
    {
        DefaultMenuState DefaultMenu;          // framework default application menu
        CustomMenuState CustomMenu;            // model-built application menu
        MenuPresentationState MenuPresentation; // what is on screen right now
        uint64_t ModelRevision = 0;            // bumped whenever a menu model changes
    };

    // One process-global state for the AppKit menu bar.
    MacMenuState& MacMenu()
    {
        static MacMenuState state;
        return state;
    }

    DefaultMenuState& DefaultMenu() { return MacMenu().DefaultMenu; }
    CustomMenuState& CustomMenu() { return MacMenu().CustomMenu; }
    MenuPresentationState& MenuPresentation() { return MacMenu().MenuPresentation; }
    uint64_t& ModelRevision() { return MacMenu().ModelRevision; }
    std::unordered_map<int32_t, CustomMenuItemInfo>& CustomMenuItemInfos() { return MacMenu().MenuPresentation.CustomMenuItemInfos; }
    std::unordered_map<int32_t, NSMenuItem*>& LiveMenuItems() { return MacMenu().MenuPresentation.LiveMenuItems; }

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

    const PhotinoMenuItemInvokedCallbackState subscription =
        PhotinoApplication::Instance().MenuItemInvokedCallback();
    if (!subscription.callback)
        return;

    // The presented tree belongs to one window, or to the application menu when it is null.
    Photino* const owner = MenuPresentation().Window;
    subscription.callback(static_cast<int32_t>(sender.tag), owner ? owner->CallbackState() : nullptr, subscription.state);
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    const auto& infos = CustomMenuItemInfos();
    const auto found = infos.find(static_cast<int32_t>(item.tag));

    // Items outside the model (there are none today) stay available.
    if (found == infos.end())
        return YES;

    const PhotinoMenuItemRole role = found->second.role;
    if (IsNavigationRole(role))
    {
        // Only offer navigation actions that the active window can actually perform: content
        // loaded from a string cannot be reloaded, and history may have no entry in that direction.
        Photino* window = KeyWindowPhotino();
        if (!window || !IsNavigationRoleAvailable(*window, role))
            return NO;
    }

    return found->second.enabled ? YES : NO;
}
@end

namespace
{
    // Defined next to the menu model code; declared here because the default menu path needs
    // it to rebuild the tree when the application name becomes known.
    Photino* KeyWindowPhotino();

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

    // ---- building from the model ---------------------------------------------------

    using CustomMenuItemInfoMap = std::unordered_map<int32_t, CustomMenuItemInfo>;
    using LiveMenuItemMap = std::unordered_map<int32_t, NSMenuItem*>;

    NSMenuItem* CreateModelItem(const PhotinoMenuItemInitParams& item,
                                CustomMenuItemInfoMap& infos,
                                LiveMenuItemMap& liveItems)
    {
        if (item.Type == PhotinoMenuItemType::Separator)
            return [NSMenuItem separatorItem];

        NSString* const text = item.Text && *item.Text ? ToNSString(ToPlatformString(item.Text)) : @"";

        if (item.Type == PhotinoMenuItemType::Submenu)
        {
            NSMenuItem* menuItem = [[[NSMenuItem alloc] initWithTitle:text action:nil keyEquivalent:@""] autorelease];
            [menuItem setSubmenu:[[[NSMenu alloc] initWithTitle:text] autorelease]];
            [menuItem setTag:item.CommandId];
            liveItems[item.CommandId] = menuItem;

            return menuItem;
        }

        NSString* const title = text;

        const PhotinoMenuRoleShortcut effective = EffectiveShortcut(item);
        NSString* const keyEquivalent = ShortcutKeyEquivalent(effective.Key);
        const PhotinoMenuShortcutModifiers modifiers = effective.Modifiers;

        SEL action = nil;
        id target = nil;
        bool enabled = item.Enabled;

        if (!IsRoleSupported(item.Role))
            enabled = false;

        if (item.Role == PhotinoMenuItemRole::None || IsFrameworkRole(item.Role))
        {
            action = @selector(handleMenuItem:);
            target = MenuItemDispatcher();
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
            infos[item.CommandId] = CustomMenuItemInfo{enabled, item.Role};
            [menuItem setEnabled:enabled];
        }

        liveItems[item.CommandId] = menuItem;
        return menuItem;
    }

    // Builds the menu bar from the model. Returns nil only when a parent index points at a
    // node without a submenu, which the validator already rejects.
    NSMenu* BuildMenuTree(const PhotinoMenuItemInitParams* items, int32_t count, NSString* appName, NSMenu** windowMenu, NSMenu** helpMenu,
                          CustomMenuItemInfoMap& infos, LiveMenuItemMap& liveItems)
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

            NSMenuItem* menuItem = CreateModelItem(items[index], infos, liveItems);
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

            NSMenuItem* menuItem = CreateModelItem(item, infos, liveItems);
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

        DefaultMenu().appItem = appItem;
        DefaultMenu().aboutItem = appMenuItems.About;
        DefaultMenu().hideItem = appMenuItems.Hide;
        DefaultMenu().quitItem = appMenuItems.Quit;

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
        DefaultMenu().applicationName = [appName UTF8String];

        [NSApp setWindowsMenu:windowMenu];
        [NSApp setMainMenu:mainMenu];
    }

    // The menu already exists: rename only the items that contain the app name.
    // Rebuilding with setMainMenu: would drop item state and flicker the menu bar.
    void UpdateApplicationMenuTitles(NSString* appName)
    {
        [DefaultMenu().appItem setTitle:appName];
        [DefaultMenu().aboutItem setTitle:[@"About " stringByAppendingString:appName]];
        [DefaultMenu().hideItem setTitle:[@"Hide " stringByAppendingString:appName]];
        [DefaultMenu().quitItem setTitle:[@"Quit " stringByAppendingString:appName]];

        SetAboutPanelApplicationName(appName);
        DefaultMenu().applicationName = [appName UTF8String];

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
        if (CustomMenu().IsApplied())
        {
            // The name can become known after the model menu was installed: the window
            // constructor runs before Run reads the init params. Rebuilding the tree is what
            // retitles the generated application menu inside it, and nothing keeps pointers
            // into a menu that may already be gone.
            const std::string resolvedName = [appName UTF8String];
            if (DefaultMenu().applicationName != resolvedName)
            {
                DefaultMenu().applicationName = resolvedName;

                // The revision forces the rebuild: the owner and the model did not change, but
                // the generated application menu inside them has to pick the name up.
                ++ModelRevision();

                ApplyMenuForWindow(KeyWindowPhotino());
            }

            return;
        }

        if (DefaultMenu().IsApplied())
        {
            if (DefaultMenu().applicationName == [appName UTF8String])
                return;

            UpdateApplicationMenuTitles(appName);
            return;
        }

        ApplyDefaultMenu(appName);

        // Marked only after the menu is really installed: a failed build must not
        // silently look "applied" on the next call.
        DefaultMenu().Attach();
    }
}

void PhotinoX::Native::ResetDefaultApplicationMenuState()
{
    DefaultMenu().Reset();

    // A new run starts from the default menu, and the model items of the previous run are
    // gone together with it.
    CustomMenu().Detach();

    MenuPresentation().Reset();
    ++ModelRevision();

    SetAboutPanelApplicationName(nil);
}


namespace
{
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

    bool ApplyMenuModel(const MenuModel& model)
    {
        CustomMenuItemInfoMap infos;
        LiveMenuItemMap liveItems;

        NSMenu* windowMenu = nil;
        NSMenu* helpMenu = nil;
        NSMenu* mainMenu = BuildMenuTree(model.Items.data(), static_cast<int32_t>(model.Items.size()),
                                         ResolveApplicationName(DefaultMenu().applicationName), &windowMenu, &helpMenu,
                                         infos, liveItems);
        if (!mainMenu)
            return false;

        // Swapped before installation so any validation AppKit runs while installing the
        // menu sees the new tree.
        MenuPresentation().CustomMenuItemInfos = std::move(infos);
        MenuPresentation().LiveMenuItems = std::move(liveItems);

        // Register first: AppKit reads the windows and help menus while the main menu is
        // being installed, and nil clears a registration left by a previous tree.
        [NSApp setWindowsMenu:windowMenu];
        [NSApp setHelpMenu:helpMenu];
        [NSApp setMainMenu:mainMenu];

        // The default menu is gone from the screen together with its item pointers.
        DefaultMenu().Detach();
        return true;
    }

    void ExecuteFrameworkRole(PhotinoMenuItemRole role, Photino& window)
    {
        switch (role)
        {
            case PhotinoMenuItemRole::MaximizeWindow:
                window.Maximize();
                break;

            case PhotinoMenuItemRole::Reload:
                window.ReloadWebView();
                break;

            case PhotinoMenuItemRole::GoBack:
                window.GoBack();
                break;

            case PhotinoMenuItemRole::GoForward:
                window.GoForward();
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
                // OpenDevTools is created disabled on macOS: WKWebView cannot open the Web
                // Inspector programmatically, so this branch is unreachable by design.
                break;
        }
    }

    // ---- runtime state -----------------------------------------------------------

    // AppKit roles (About, Quit, Cut and so on) take their enabled state from the responder
    // chain, so enabling them is refused. Framework roles (Reload, zoom, ...) and plain
    // commands are driven by validateMenuItem:, submenus are set directly.
    bool IsAppKitRole(PhotinoMenuItemRole role) noexcept
    {
        return role != PhotinoMenuItemRole::None && !IsFrameworkRole(role);
    }

    void ApplyLiveMenuItemEnabled(int32_t commandId, bool enabled)
    {
        const auto found = LiveMenuItems().find(commandId);
        if (found == LiveMenuItems().end() || !found->second)
            return;

        NSMenuItem* menuItem = found->second;
        [menuItem setEnabled:enabled ? YES : NO];

        const auto info = CustomMenuItemInfos().find(commandId);
        if (info != CustomMenuItemInfos().end())
            info->second.enabled = enabled;
    }

    bool ApplyMenuItemEnabled(MenuModel& model, int32_t commandId, bool enabled, bool live)
    {
        PhotinoMenuItemInitParams* item = FindMenuModelItem(model, commandId);
        if (!item || IsContainerRole(item->Role) || IsAppKitRole(item->Role))
            return false;

        // WKWebView cannot open the Web Inspector programmatically: the item is created
        // disabled and refusing to enable it keeps that honest.
        if (enabled && !IsRoleSupported(item->Role))
            return false;

        item->Enabled = enabled;
        if (live)
            ApplyLiveMenuItemEnabled(commandId, enabled);
        return true;
    }

    bool ApplyMenuItemChecked(MenuModel& model, int32_t commandId, bool checked, bool live)
    {
        PhotinoMenuItemInitParams* item = FindMenuModelItem(model, commandId);
        if (!item || IsContainerRole(item->Role))
            return false;

        item->Checked = checked;

        if (live)
        {
            const auto found = LiveMenuItems().find(commandId);
            if (found != LiveMenuItems().end() && found->second)
                [found->second setState:checked ? NSControlStateValueOn : NSControlStateValueOff];
        }

        return true;
    }

    bool ApplyMenuItemText(MenuModel& model, int32_t commandId, const char* text, bool live)
    {
        PhotinoMenuItemInitParams* item = FindMenuModelItem(model, commandId);
        if (!item || IsContainerRole(item->Role))
            return false;

        if (!SetMenuModelItemText(model, *item, text))
            return false;

        if (live)
        {
            const auto found = LiveMenuItems().find(commandId);
            if (found != LiveMenuItems().end() && found->second)
            {
                NSMenuItem* menuItem = found->second;
                NSString* const title = ToNSString(ToPlatformString(item->Text));
                [menuItem setTitle:title];
                if ([menuItem submenu])
                    [[menuItem submenu] setTitle:title];
            }
        }

        return true;
    }
}

// Applies the menu that belongs to the window: its own model when it has one, otherwise
// the application menu, otherwise the default menu. nullptr means "no key window" and
// is used when the application menu changes while no window owns the menu bar.
bool PhotinoX::Native::ApplyMenuForWindow(Photino* window)
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        std::abort();

    @autoreleasepool
    {
        EnsureApplication();

        assert(NSApp);
        if (!NSApp)
            return false;

        Photino* const owner = window != nullptr && !window->Platform().menuModel.Empty() ? window : nullptr;
        const bool useDefault = owner == nullptr && !CustomMenu().IsApplied();

        MenuPresentationState& presentation = MenuPresentation();
        const uint64_t revision = ModelRevision();

        // Switching between two windows that have no menus of their own lands on the same
        // menu, so the rebuild is skipped instead of walking the tree again.
        if (presentation.Matches(owner, useDefault, revision))
            return true;

        if (owner)
        {
            if (ApplyMenuModel(owner->Platform().menuModel))
            {
                presentation.SetBuilt(owner, false, revision);
                return true;
            }
            return false;
        }

        if (!useDefault)
        {
            if (ApplyMenuModel(CustomMenu().Model))
            {
                presentation.SetBuilt(nullptr, false, revision);
                return true;
            }
            return false;
        }

        // Nothing owns the menu bar, so the default menu does.
        DefaultMenu().Detach();
        ApplyDefaultApplicationMenu(DefaultMenu().applicationName);
        presentation.ClearItems();
        presentation.SetBuilt(nullptr, true, revision);
        return true;
    }
}

// Installs a menu built from the flat model (see Photino.Menu.h).
//
// Both return false when the tree is rejected or the new menu cannot be installed; the menu
// on screen stays unchanged for the window that failed. An empty request (nullptr with
// count 0) removes the custom menu and falls back to the default.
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
            const bool wasApplied = CustomMenu().IsApplied();
            MenuModel old;
            old.Swap(CustomMenu().Model);
            CustomMenu().SetApplied(false);

            ++ModelRevision();

            if (!ApplyMenuForWindow(KeyWindowPhotino()))
            {
                CustomMenu().Model.Swap(old);
                CustomMenu().SetApplied(wasApplied);
                return false;
            }

            return true;
        }

        if (!ValidateMenuTree(items, count))
            return false;

        MenuModel replacement;
        FillMenuModel(replacement, items, count);

        const bool wasApplied = CustomMenu().IsApplied();
        const std::string previousApplicationName = DefaultMenu().applicationName;

        CustomMenu().Model.Swap(replacement);
        CustomMenu().Attach();

        ++ModelRevision();

        // Remembered because the tree is rebuilt on every key window change, and the
        // generated application menu title comes from it.
        DefaultMenu().applicationName = [ResolveApplicationName(DefaultMenu().applicationName) UTF8String];

        if (!ApplyMenuForWindow(KeyWindowPhotino()))
        {
            CustomMenu().Model.Swap(replacement);
            CustomMenu().SetApplied(wasApplied);
            DefaultMenu().applicationName = previousApplicationName;
            return false;
        }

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
            MenuModel old;
            old.Swap(platform.menuModel);

            ++ModelRevision();

            if ([platform.window isKeyWindow] && !ApplyMenuForWindow(window))
            {
                platform.menuModel.Swap(old);
                return false;
            }

            return true;
        }

        if (!ValidateMenuTree(items, count))
            return false;

        MenuModel replacement;
        FillMenuModel(replacement, items, count);

        platform.menuModel.Swap(replacement);

        ++ModelRevision();

        // A menu of a window that is not active yet is applied when it becomes key.
        if ([platform.window isKeyWindow] && !ApplyMenuForWindow(window))
        {
            platform.menuModel.Swap(replacement);
            return false;
        }

        return true;
    }
}

bool PhotinoX::Native::SetWindowMenuItemEnabled(Photino* window, int32_t commandId, bool enabled)
{
    if (!window)
        return false;

    MacState& platform = window->Platform();
    if (platform.menuModel.Empty())
        return false;

    const bool live = MenuPresentation().Window == window;
    return ApplyMenuItemEnabled(platform.menuModel, commandId, enabled, live);
}

bool PhotinoX::Native::SetWindowMenuItemChecked(Photino* window, int32_t commandId, bool checked)
{
    if (!window)
        return false;

    MacState& platform = window->Platform();
    if (platform.menuModel.Empty())
        return false;

    const bool live = MenuPresentation().Window == window;
    return ApplyMenuItemChecked(platform.menuModel, commandId, checked, live);
}

bool PhotinoX::Native::SetWindowMenuItemText(Photino* window, int32_t commandId, const char* text)
{
    if (!window)
        return false;

    MacState& platform = window->Platform();
    if (platform.menuModel.Empty())
        return false;

    const bool live = MenuPresentation().Window == window;
    return ApplyMenuItemText(platform.menuModel, commandId, text, live);
}

bool PhotinoX::Native::SetApplicationMenuItemEnabled(int32_t commandId, bool enabled)
{
    if (!CustomMenu().IsApplied())
        return false;

    const bool live = MenuPresentation().Window == nullptr && !MenuPresentation().DefaultMenuShown;
    return ApplyMenuItemEnabled(CustomMenu().Model, commandId, enabled, live);
}

bool PhotinoX::Native::SetApplicationMenuItemChecked(int32_t commandId, bool checked)
{
    if (!CustomMenu().IsApplied())
        return false;

    const bool live = MenuPresentation().Window == nullptr && !MenuPresentation().DefaultMenuShown;
    return ApplyMenuItemChecked(CustomMenu().Model, commandId, checked, live);
}

bool PhotinoX::Native::SetApplicationMenuItemText(int32_t commandId, const char* text)
{
    if (!CustomMenu().IsApplied())
        return false;

    const bool live = MenuPresentation().Window == nullptr && !MenuPresentation().DefaultMenuShown;
    return ApplyMenuItemText(CustomMenu().Model, commandId, text, live);
}

#endif
