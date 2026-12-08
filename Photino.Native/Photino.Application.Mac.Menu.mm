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

    std::atomic<bool> defaultApplicationMenuApplied{false};

    // Name the installed menu was built with, and the items that contain it. The
    // menu is owned by NSApp, so these pointers stay valid until the menu is
    // replaced; ResetDefaultApplicationMenuState() drops them.
    std::string appliedApplicationName;
    NSMenuItem* appMenuItem = nil;
    NSMenuItem* aboutMenuItem = nil;
    NSMenuItem* hideMenuItem = nil;
    NSMenuItem* quitMenuItem = nil;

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
        appMenuItem = [mainMenu itemAtIndex:0];

        aboutMenuItem = AddItem(appMenu, [@"About " stringByAppendingString:appName], @selector(showAboutPanel:));
        [aboutMenuItem setTarget:AboutPanelAction()];

        AddSeparator(appMenu);
        hideMenuItem = AddItem(appMenu, [@"Hide " stringByAppendingString:appName], @selector(hide:), @"h");

        NSMenuItem* hideOthersItem = AddItem(appMenu, @"Hide Others", @selector(hideOtherApplications:), @"h");
        [hideOthersItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];

        AddItem(appMenu, @"Show All", @selector(unhideAllApplications:));

        AddSeparator(appMenu);
        quitMenuItem = AddItem(appMenu, [@"Quit " stringByAppendingString:appName], @selector(terminate:), @"q");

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
        appliedApplicationName = [appName UTF8String];

        // Temporary diagnostics: proves the expected structure and the effective
        // name without opening menus by hand.
        std::fprintf(
            stderr,
            "PhotinoX:menu: default menu | appItems=%ld | editItems=%ld | windowItems=%ld | applicationName=%s\n",
            static_cast<long>([appMenu numberOfItems]),
            static_cast<long>([editMenu numberOfItems]),
            static_cast<long>([windowMenu numberOfItems]),
            appliedApplicationName.c_str());
        std::fflush(stderr);

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: before setMainMenu");

        [NSApp setWindowsMenu:windowMenu];
        [NSApp setMainMenu:mainMenu];
    }

    // The menu already exists: rename only the items that contain the app name.
    // Rebuilding with setMainMenu: would drop item state and flicker the menu bar.
    void UpdateApplicationMenuTitles(NSString* appName)
    {
        [appMenuItem setTitle:appName];
        [aboutMenuItem setTitle:[@"About " stringByAppendingString:appName]];
        [hideMenuItem setTitle:[@"Hide " stringByAppendingString:appName]];
        [quitMenuItem setTitle:[@"Quit " stringByAppendingString:appName]];

        SetAboutPanelApplicationName(appName);
        appliedApplicationName = [appName UTF8String];

        // The item titles are updated, but macOS keeps drawing the menu bar title
        // from the application name (bundle name), not from this item's title.
        std::fprintf(stderr, "PhotinoX:menu: default menu | applicationName=%s\n", appliedApplicationName.c_str());
        std::fflush(stderr);
    }
}

void PhotinoX::Native::ApplyDefaultApplicationMenuIfNeeded(std::string_view applicationName)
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

        if (defaultApplicationMenuApplied.load())
        {
            if (appliedApplicationName == [appName UTF8String])
                return;

            UpdateApplicationMenuTitles(appName);
            LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: titles updated");
            return;
        }

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: entered");

        ApplyDefaultMenu(appName);

        // Marked only after the menu is really installed: a failed build must not
        // silently look "applied" on the next call.
        defaultApplicationMenuApplied.store(true);

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: applied");
    }
}

void PhotinoX::Native::ResetDefaultApplicationMenuState()
{
    defaultApplicationMenuApplied.store(false);
    appliedApplicationName.clear();

    appMenuItem = nil;
    aboutMenuItem = nil;
    hideMenuItem = nil;
    quitMenuItem = nil;

    SetAboutPanelApplicationName(nil);
}

#endif
