#ifdef __APPLE__

#import <Cocoa/Cocoa.h>

#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.Menu.h"

#include <atomic>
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
}

void PhotinoX::Native::ApplyDefaultApplicationMenuIfNeeded()
{
    // Do not rely on the caller having created NSApplication already.
    EnsureApplication();

    if (defaultApplicationMenuApplied.exchange(true))
        return;

    LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: entered");

    if (!NSApp)
    {
        std::fprintf(
            stderr,
            "PhotinoX:menu: WARNING NSApplication is nil at ApplyDefaultApplicationMenuIfNeeded(); [NSApp setMainMenu:] will be ignored.\n");
        std::fflush(stderr);

        // Allow a later call (after NSApplication exists) to try again.
        defaultApplicationMenuApplied.store(false);
        return;
    }

    @autoreleasepool
    {
        NSString* appName = [[NSProcessInfo processInfo] processName];

        NSMenu* mainMenu = [[[NSMenu alloc] init] autorelease];

        NSMenuItem* mainMenuItem = [[[NSMenuItem alloc] init] autorelease];
        [mainMenu addItem: mainMenuItem];

        NSMenu* mainSubMenu = [[[NSMenu alloc] init] autorelease];
        [mainMenuItem setSubmenu:mainSubMenu];

        // Add SelectAll, Cut, Copy & Paste Menu items to new edit menu
        // NSMenuItem *editMenuItem = [[
        //     [NSMenuItem alloc]
        //     initWithTitle: @"Edit"
        //     action: nil
        //     keyEquivalent: @""
        // ] autorelease];
        // [mainMenu addItem: editMenuItem];

        // NSMenu *editSubMenu = [[NSMenu new] autorelease];
        // [editMenuItem setSubmenu: editSubMenu];

        NSMenuItem* selectMenuItem = [[[NSMenuItem alloc]
            initWithTitle:@"Select All"
            action:@selector(selectAll:)
            keyEquivalent:@"a"] autorelease];
        // [editSubMenu addItem: selectMenuItem];
        [mainSubMenu addItem:selectMenuItem];

        NSMenuItem* cutMenuItem = [[[NSMenuItem alloc]
            initWithTitle:@"Cut"
            action:@selector(cut:)
            keyEquivalent:@"x"] autorelease];
        // [editSubMenu addItem: cutMenuItem];
        [mainSubMenu addItem:cutMenuItem];

        NSMenuItem* copyMenuItem = [[[NSMenuItem alloc]
            initWithTitle:@"Copy"
            action:@selector(copy:)
            keyEquivalent:@"c"] autorelease];
        // [editSubMenu addItem: copyMenuItem];
        [mainSubMenu addItem:copyMenuItem];

        NSMenuItem* pasteMenuItem = [[[NSMenuItem alloc]
            initWithTitle:@"Paste"
            action:@selector(paste:)
            keyEquivalent:@"v"] autorelease];
        // [editSubMenu addItem: pasteMenuItem];
        [mainSubMenu addItem:pasteMenuItem];

        // Add Quit Menu Item
        NSMenuItem* quitMenuItem = [[[NSMenuItem alloc]
            initWithTitle:[@"Quit " stringByAppendingString:appName]
            action:@selector(terminate:)
            keyEquivalent:@"q"] autorelease];
        [mainSubMenu addItem:quitMenuItem];

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: before setMainMenu");

        [NSApp setMainMenu:mainMenu];

        LogMenuStage("ApplyDefaultApplicationMenuIfNeeded: applied");
    }
}

void PhotinoX::Native::ResetDefaultApplicationMenuState()
{
    defaultApplicationMenuApplied.store(false);
}

#endif
