#ifdef __APPLE__

#import <Cocoa/Cocoa.h>

#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.Menu.h"
#include "Photino.Strings.h"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>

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

// Scaffolding for model-driven menu items. Nothing is attached to it yet: standard
// items keep a nil target so AppKit validates them through the responder chain.
// On the ABI stage custom items will point here (target = dispatcher,
// action = handleMenuItem:) and report their tag/commandId; validateMenuItem: then
// becomes the place for enabled/checked state instead of rebuilding the menu.
@interface PhotinoMenuItemDispatcher : NSObject
- (void)handleMenuItem:(NSMenuItem*)sender;
- (BOOL)validateMenuItem:(NSMenuItem*)item;
@end

@implementation PhotinoMenuItemDispatcher
- (void)handleMenuItem:(NSMenuItem*)sender
{
    // Temporary diagnostics: shows the target/action path once items are attached.
    std::fprintf(
        stderr,
        "PhotinoX:menu: dispatcher | handleMenuItem | tag=%ld | title=%s\n",
        static_cast<long>([sender tag]),
        [[sender title] UTF8String]);
    std::fflush(stderr);
}

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
    // Temporary diagnostics: here the future enabled/checked state will be applied.
    std::fprintf(
        stderr,
        "PhotinoX:menu: dispatcher | validateMenuItem | tag=%ld | title=%s\n",
        static_cast<long>([item tag]),
        [[item title] UTF8String]);
    std::fflush(stderr);

    return YES;
}
@end

namespace
{
    // Temporary diagnostics for the native menu work: shows when the default
    // application menu is (or is not) applied and whether NSApp already exists.
    void LogMenuStage(const char* stage)
    {
        NSMenu* mainMenu = [NSApp mainMenu];

        std::fprintf(
            stderr,
            "PhotinoX:menu: %s | threadIsMain=%d | NSApp=%p | NSApp.mainMenu=%s | topLevelItems=%ld\n",
            stage,
            [NSThread isMainThread] ? 1 : 0,
            (__bridge void*)NSApp,
            mainMenu ? "set" : "null",
            mainMenu ? static_cast<long>([mainMenu numberOfItems]) : 0L);
        std::fflush(stderr);
    }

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

        NSMenu* appMenu = AddSubmenu(mainMenu, appName);
        MenuState().appItem = [mainMenu itemAtIndex:0];

        MenuState().aboutItem = AddItem(appMenu, [@"About " stringByAppendingString:appName], @selector(showAboutPanel:));
        [MenuState().aboutItem setTarget:AboutPanelAction()];

        AddSeparator(appMenu);
        MenuState().hideItem = AddItem(appMenu, [@"Hide " stringByAppendingString:appName], @selector(hide:), @"h");

        NSMenuItem* hideOthersItem = AddItem(appMenu, @"Hide Others", @selector(hideOtherApplications:), @"h");
        [hideOthersItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];

        AddItem(appMenu, @"Show All", @selector(unhideAllApplications:));

        AddSeparator(appMenu);
        MenuState().quitItem = AddItem(appMenu, [@"Quit " stringByAppendingString:appName], @selector(terminate:), @"q");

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

        // Temporary diagnostics: proves the expected structure and the effective
        // name without opening menus by hand.
        std::fprintf(
            stderr,
            "PhotinoX:menu: default menu | appItems=%ld | editItems=%ld | windowItems=%ld | applicationName=%s\n",
            static_cast<long>([appMenu numberOfItems]),
            static_cast<long>([editMenu numberOfItems]),
            static_cast<long>([windowMenu numberOfItems]),
            MenuState().applicationName.c_str());
        std::fflush(stderr);

        LogMenuStage("ApplyDefaultApplicationMenu: before setMainMenu");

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

        // The item titles are updated, but macOS keeps drawing the menu bar title
        // from the application name (bundle name), not from this item's title.
        std::fprintf(stderr, "PhotinoX:menu: default menu | applicationName=%s\n", MenuState().applicationName.c_str());
        std::fflush(stderr);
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

        if (MenuState().applied.load())
        {
            if (MenuState().applicationName == [appName UTF8String])
                return;

            UpdateApplicationMenuTitles(appName);
            LogMenuStage("ApplyDefaultApplicationMenu: titles updated");
            return;
        }

        LogMenuStage("ApplyDefaultApplicationMenu: entered");

        ApplyDefaultMenu(appName);

        // Marked only after the menu is really installed: a failed build must not
        // silently look "applied" on the next call.
        MenuState().applied.store(true);

        LogMenuStage("ApplyDefaultApplicationMenu: applied");
    }
}

void PhotinoX::Native::ResetDefaultApplicationMenuState()
{
    MenuState().applied.store(false);
    MenuState().applicationName.clear();

    MenuState().appItem = nil;
    MenuState().aboutItem = nil;
    MenuState().hideItem = nil;
    MenuState().quitItem = nil;

    SetAboutPanelApplicationName(nil);
}

#endif
