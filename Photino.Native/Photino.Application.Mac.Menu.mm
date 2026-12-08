#ifdef __APPLE__

#import <Cocoa/Cocoa.h>

#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.Menu.h"

#include <atomic>
#include <cassert>
#include <cstdio>

using namespace PhotinoX::Native;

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
    // <AppName> is the process name until the application name from the init params
    // is plumbed through (see the follow-up commit for it).
    NSMenu* ApplyDefaultMenu(NSString* appName)
    {
        NSMenu* mainMenu = [[[NSMenu alloc] initWithTitle:@""] autorelease];

        NSMenu* appMenu = AddSubmenu(mainMenu, appName);
        AddItem(appMenu, [@"About " stringByAppendingString:appName], @selector(orderFrontStandardAboutPanel:));
        AddSeparator(appMenu);
        AddItem(appMenu, [@"Hide " stringByAppendingString:appName], @selector(hide:), @"h");
        NSMenuItem* hideOthersItem = AddItem(appMenu, @"Hide Others", @selector(hideOtherApplications:), @"h");
        [hideOthersItem setKeyEquivalentModifierMask:NSEventModifierFlagCommand | NSEventModifierFlagOption];
        AddItem(appMenu, @"Show All", @selector(unhideAllApplications:));
        AddSeparator(appMenu);
        AddItem(appMenu, [@"Quit " stringByAppendingString:appName], @selector(terminate:), @"q");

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

        // Temporary diagnostics: proves the expected structure without opening menus.
        std::fprintf(
            stderr,
            "PhotinoX:menu: default menu structure | appItems=%ld | editItems=%ld | windowItems=%ld | appTitle=%s\n",
            static_cast<long>([appMenu numberOfItems]),
            static_cast<long>([editMenu numberOfItems]),
            static_cast<long>([windowMenu numberOfItems]),
            [[mainMenu itemAtIndex:0].title UTF8String]);
        std::fflush(stderr);

        [NSApp setWindowsMenu:windowMenu];
        [NSApp setMainMenu:mainMenu];

        return mainMenu;
    }
}

void PhotinoX::Native::ApplyDefaultApplicationMenuIfNeeded()
{
    // Do not rely on the caller having created NSApplication already.
    EnsureApplication();

    if (defaultApplicationMenuApplied.load())
        return;

    LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: entered");

    // EnsureApplication() guarantees NSApplication; fail loudly if that changes.
    assert(NSApp);

    @autoreleasepool
    {
        NSString* appName = [[NSProcessInfo processInfo] processName];

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: before setMainMenu");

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
}

#endif
