#include "Photino.Application.h"
#include "Photino.Application.InitParams.h"
#include "Photino.Application.NotificationDispatch.h"
#include "Photino.Application.Mac.h"
#include "Photino.Application.Mac.State.h"
#include "Photino.Application.Mac.Menu.h"
#include "Photino.Strings.h"

#import <UserNotifications/UserNotifications.h>
#import <Cocoa/Cocoa.h>

#import "Photino.Application.Mac.AppDelegate.h"
#import "Photino.Application.Mac.NotificationDelegate.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>

#include <mach-o/dyld.h>

using namespace PhotinoX::Native;

namespace
{
    NSString* const PhotinoNotificationCategoryIdentifier = @"PhotinoX.Notification";
}

// Returns the shared NSApplication instance and applies the Regular activation
// policy once per process. This is the only place that creates NSApplication.
NSApplication* PhotinoX::Native::EnsureApplication()
{
    assert([NSThread isMainThread]);

    NSApplication* application = [NSApplication sharedApplication];

    static std::once_flag policyFlag;
    std::call_once(policyFlag, [application]
    {
        [application setActivationPolicy:NSApplicationActivationPolicyRegular];

        // Photino windows are not tabbable: AppKit would otherwise add "Show Tab Bar",
        // "Merge All Windows" and friends to the Window menu and let the user combine
        // two PhotinoWindow instances into one NSWindow.
        [NSWindow setAllowsAutomaticWindowTabbing:NO];
    });

    return application;
}

PhotinoApplication::PhotinoApplication()
    : platform_(std::make_unique<MacApplicationState>()), windows_(*this), pendingInvokes_(*this)
{
    // AppKit is initialized on the main thread by Photino::Register(), menu operations and
    // InitializeCore(). Instance() may be reached from a background thread through dispatcher
    // state queries, and creating NSApplication there would violate AppKit threading.
}

PhotinoApplication::~PhotinoApplication()
{
    if (platform_->appDelegate)
    {
        if (NSApp.delegate == platform_->appDelegate)
            NSApp.delegate = nil;

        [platform_->appDelegate release];
        platform_->appDelegate = nil;
    }

    if (platform_->notificationDelegate)
    {
        UNUserNotificationCenter* center = [UNUserNotificationCenter currentNotificationCenter];

        if (center.delegate == platform_->notificationDelegate)
            center.delegate = nil;

        platform_->notificationDelegate->app = nullptr;
        [platform_->notificationDelegate release];
        platform_->notificationDelegate = nil;
    }
}

PlatformString PhotinoApplication::GetExecutableName() const noexcept
{
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);

    std::string path(size, '\0');

    if (_NSGetExecutablePath(path.data(), &size) != 0)
        return "PhotinoX";

    path.resize(std::char_traits<char>::length(path.c_str()));
    return std::filesystem::path(path).stem().string();
}

bool PhotinoApplication::IsMainThread() noexcept
{
    return [NSThread isMainThread];
}

void PhotinoApplication::ValidateInitParams(const PhotinoApplicationInitParams* initParams)
{
    if (!initParams)
        std::abort();

    if (initParams->Size != sizeof(PhotinoApplicationInitParams) ||
        initParams->AbiVersion != PhotinoApplicationInitParams::NativeAbiVersion)
    {
        NSAlert* alert = [[[NSAlert alloc] init] autorelease];

        [alert setMessageText:@"Native Initialization Failed"];
        [alert setInformativeText:[NSString stringWithFormat:
            @"Application initial parameters ABI mismatch. Passed size: %d bytes, expected size: %zu bytes. Passed ABI version: %d, expected ABI version: %d.",
            initParams->Size,
            sizeof(PhotinoApplicationInitParams),
            initParams->AbiVersion,
            PhotinoApplicationInitParams::NativeAbiVersion]];

        [alert runModal];

        std::abort();
    }
}

bool PhotinoApplication::InitializeCore() noexcept
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        return false;

    // A window may have been created before Run(), so NSApplication can already exist. The
    // delegate is owned by this application and must be attached before the loop starts; keep
    // it across repeated Run() calls instead of replacing it every time.
    NSApplication* application = EnsureApplication();
    if (!platform_->appDelegate)
    {
        platform_->appDelegate = [[AppDelegate alloc] init];
        [application setDelegate:platform_->appDelegate];
    }

    return true;
}

int PhotinoApplication::RunCore() noexcept
{
    assert([NSThread isMainThread]);
    if (![NSThread isMainThread])
        return -1;

    @autoreleasepool
    {
        // The init params are applied by now, so the real application name is known.
        ApplyDefaultApplicationMenu(options_.applicationName);

        [NSApp run];

        return exitCode_.load(std::memory_order_acquire);
    }
}

void PhotinoApplication::UninitializeCore() noexcept
{
    ResetDefaultApplicationMenuState();
}

void PhotinoApplication::StopApplicationLoop() noexcept
{
    [NSApp stop:nil];

    NSEvent* event = [NSEvent otherEventWithType:NSEventTypeApplicationDefined
                                        location:NSZeroPoint
                                   modifierFlags:0
                                       timestamp:0
                                    windowNumber:0
                                         context:nil
                                         subtype:0
                                           data1:0
                                           data2:0];

    [NSApp postEvent:event atStart:NO];
}

void PhotinoApplication::RequestShutdownCore(int exitCode, bool force) noexcept
{
    auto shutdown = ^{
        HandleShutdown(exitCode, force);
    };

    if ([NSThread isMainThread])
    {
        shutdown();
        return;
    }

    dispatch_async(dispatch_get_main_queue(), shutdown);
}

void PhotinoApplication::CompleteShutdownCore(int) noexcept
{
    StopApplicationLoop();
}

void PhotinoApplication::RequestPendingInvokesCore() noexcept
{
    PhotinoApplication* application = this;

    dispatch_async(dispatch_get_main_queue(), ^{
        application->ProcessPendingInvokes();
    });
}

bool PhotinoApplication::IsAppBundleProcess() const
{
    NSBundle* mainBundle = [NSBundle mainBundle];
    if (!mainBundle)
        return false;

    NSURL* bundleURL = [mainBundle bundleURL];
    if (!bundleURL)
        return false;

    NSString* extension = [bundleURL pathExtension];
    return extension && [extension caseInsensitiveCompare:@"app"] == NSOrderedSame;
}

bool PhotinoApplication::InitializeNotifications()
{
    bool expected = false;
    if (!notificationsInitialized_.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return true;

    //NSBundle* mainBundle = [NSBundle mainBundle];
    //NSLog(@"PhotinoX: macOS notification bundle id: %@", [mainBundle bundleIdentifier]);
    //NSLog(@"PhotinoX: macOS notification bundle url: %@", [mainBundle bundleURL]);

    if (!IsAppBundleProcess())
    {
        NSLog(@"PhotinoX: macOS native notifications require an .app bundle. Current process is not running from an application bundle.");
        notificationsInitialized_.store(false, std::memory_order_release);
        return false;
    }

    UNUserNotificationCenter* center = nil;

    @try
    {
        center = [UNUserNotificationCenter currentNotificationCenter];
    }
    @catch (NSException* exception)
    {
        NSLog(@"PhotinoX: Failed to initialize macOS native notifications: %@", exception);
        notificationsInitialized_.store(false, std::memory_order_release);
        return false;
    }

    if (!center)
    {
        NSLog(@"PhotinoX: Failed to initialize macOS native notifications: current notification center is nil.");
        notificationsInitialized_.store(false, std::memory_order_release);
        return false;
    }

    if (!platform_->notificationDelegate)
        platform_->notificationDelegate = [[NotificationDelegate alloc] init];

    platform_->notificationDelegate->app = this;
    center.delegate = platform_->notificationDelegate;

    UNNotificationCategory* category =
        [UNNotificationCategory categoryWithIdentifier:PhotinoNotificationCategoryIdentifier
                                               actions:@[]
                                     intentIdentifiers:@[]
                                               options:UNNotificationCategoryOptionCustomDismissAction];

    [center setNotificationCategories:[NSSet setWithObject:category]];

    [center requestAuthorizationWithOptions:(UNAuthorizationOptionAlert |
                                             UNAuthorizationOptionSound |
                                             UNAuthorizationOptionBadge)
                          completionHandler:^(BOOL granted, NSError* error) {
                              if (error)
                              {
                                  NSLog(@"PhotinoX: macOS notification authorization request failed: %@", error);
                                  return;
                              }

                              if (!granted)
                              {
                                  NSLog(@"PhotinoX: macOS notification authorization was not granted.");
                                  return;
                              }

                              /*NSLog(@"PhotinoX: macOS notification authorization granted: %@", granted ? @"YES" : @"NO");

                              [[UNUserNotificationCenter currentNotificationCenter]
                                  getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
                                      NSLog(@"PhotinoX: macOS notification settings: authorizationStatus=%ld alertSetting=%ld soundSetting=%ld notificationCenterSetting=%ld",
                                            (long)settings.authorizationStatus,
                                            (long)settings.alertSetting,
                                            (long)settings.soundSetting,
                                            (long)settings.notificationCenterSetting);
                                  }];*/
                          }];

    return true;
}

void PhotinoApplication::UninitializeNotifications() noexcept
{
    if (!notificationsInitialized_.exchange(false, std::memory_order_acq_rel))
        return;

    if (!platform_->notificationDelegate)
        return;

    UNUserNotificationCenter* center = [UNUserNotificationCenter currentNotificationCenter];

    if (center.delegate == platform_->notificationDelegate)
        center.delegate = nil;

    platform_->notificationDelegate->app = nullptr;
}

int PhotinoApplication::ShowNotificationCore(int notificationId, const PlatformString& title, const PlatformString& body, const PlatformString& iconPath, void* callbackState)
{
    NSString* nsTitle = ToNSString(title);
    if (!nsTitle)
        return -1;

    NSString* nsBody = ToNSString(body);
    if (!nsBody)
        return -1;

    UNMutableNotificationContent* content = [[[UNMutableNotificationContent alloc] init] autorelease];
    content.title = nsTitle;
    content.body = nsBody;
    content.sound = [UNNotificationSound defaultSound];
    content.categoryIdentifier = PhotinoNotificationCategoryIdentifier;

    if (@available(macOS 12.0, *))
    {
        content.interruptionLevel = UNNotificationInterruptionLevelActive;
    }

    content.userInfo =
    @{
        @"notificationId": @(notificationId),
        @"callbackState": @((unsigned long long)(uintptr_t)callbackState)
    };

    if (!iconPath.empty())
    {
        NSString* nsImagePath = ToNSString(iconPath);
        if (nsImagePath)
        {
            NSURL* imageUrl = [NSURL fileURLWithPath:nsImagePath];
            NSError* attachmentError = nil;

            UNNotificationAttachment* attachment =
                [UNNotificationAttachment attachmentWithIdentifier:@"icon"
                                                               URL:imageUrl
                                                           options:nil
                                                             error:&attachmentError];

            if (attachment)
                content.attachments = @[attachment];
        }
    }

    NSString* identifier = [NSString stringWithFormat:@"%d-%@", notificationId, [[NSUUID UUID] UUIDString]];

    UNNotificationRequest* request =
        [UNNotificationRequest requestWithIdentifier:identifier
                                             content:content
                                             trigger:nil];

    PhotinoApplication* app = this;

    UNUserNotificationCenter* center = [UNUserNotificationCenter currentNotificationCenter];

    [center getNotificationSettingsWithCompletionHandler:^(UNNotificationSettings* settings) {
        if (!settings || settings.authorizationStatus == UNAuthorizationStatusDenied)
        {
            NotificationDispatch::ScheduleNotificationFailed(app, notificationId, callbackState);
            return;
        }

        [center addNotificationRequest:request
                 withCompletionHandler:^(NSError* error) {
                     if (error)
                     {
                         NSLog(@"PhotinoX: Failed to show macOS notification: %@", error);
                         NotificationDispatch::ScheduleNotificationFailed(app, notificationId, callbackState);
                         return;
                     }

                     //NSLog(@"PhotinoX: macOS notification request added: notificationId=%d requestId=%@", notificationId, identifier);
                 }];
    }];

    return notificationId;
}