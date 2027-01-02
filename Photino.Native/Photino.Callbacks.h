#pragma once

#include "Photino.Enums.h"
#include "Photino.Geometry.h"
#include "Photino.Strings.h"

#include <cstdint>

namespace PhotinoX::Native
{
    using VoidStateCallback = void (*)(void* state);

    using InvokeStateCallback = VoidStateCallback;
    using ReleaseStateCallback = VoidStateCallback;

    // window-level callbacks
    using CreatedCallback = void (*)(void* instance, bool registered, void* state);
    using ClosingCallback = bool (*)(void* state);
    using ClosedCallback = VoidStateCallback;
    using FocusInCallback = VoidStateCallback;
    using FocusOutCallback = VoidStateCallback;
    using ResizedCallback = void (*)(int width, int height, void* state);
    using MovedCallback = void (*)(int x, int y, void* state);
    using MaximizedCallback = VoidStateCallback;
    using RestoredCallback = VoidStateCallback;
    using MinimizedCallback = VoidStateCallback;
    using FullScreenChangedCallback = void (*)(bool fullScreen, void* state);
    using StateChangedCallback = void (*)(PhotinoWindowState oldState, PhotinoWindowState newState, void* state);
    // Web message from WebView content. ABI 14 adds origin, the serialized security origin of the
    // sending document ("scheme://host[:port]"), the literal string "null" for a confirmed opaque
    // origin (sandboxed iframe, data: document), or nullptr when the engine cannot report a
    // trustworthy origin (currently always on Windows). origin is never derived from uri: see the
    // platform notes in ARCHITECTURE.md. All strings are UTF-8 and valid only during the callback.
    using WebMessageReceivedCallback = void (*)(Utf8String message, Utf8String uri, Utf8String origin, void* state);
    using CustomSchemeCallback = void* (*)(Utf8String url, int* numBytes, Utf8String* contentType, void* state);
    using NavigationStartingCallback = bool (*)(Utf8String uri, void* state); // returns true to cancel
    using NewWindowRequestedCallback = bool (*)(Utf8String uri, void* state); // returns true when handled
    using ContentLoadingCallback = void (*)(Utf8String uri, void* state);
    using ContentLoadedCallback = void (*)(Utf8String uri, void* state);
    // A navigation failed to load (cancelled navigations are not reported). All strings are UTF-8
    // and valid only during the callback; uri and errorMessage may be nullptr when the platform
    // does not provide them. errorDomain is the platform error domain string and errorCode the
    // platform error code (NSError.code is 64-bit on macOS). Added in ABI 12.
    using ContentLoadFailedCallback = void (*)(Utf8String uri, Utf8String errorDomain, int64_t errorCode, Utf8String errorMessage, void* state);
    // The WebView2 attach sequence failed after the window already existed, so the window will
    // never have content. error is the first HRESULT that went wrong (never E_ABORT: that one
    // means the window was closed on purpose). Only the Windows backend reports it.
    using WebViewAttachFailedCallback = void (*)(int errorCode, void* state);
    // The page zoom factor changed: by user input, by the page itself, or through SetZoom.
    // zoom is the engine's current zoom in percent (25..500, rounded like GetZoom).
    using ZoomChangedCallback = void (*)(int zoom, void* state);

    using GetAllMonitorsCallback = bool (*)(const Monitor*, void* state);

    // application-level callbacks
    using StartupCallback = VoidStateCallback;
    using ShutdownRequestedCallback = bool (*)(PhotinoShutdownRequestReason reason, void* state);
    using ExitCallback = int (*)(int exitCode, void* state);

    using WindowCollectionChangedCallback = void (*)(NotifyCollectionChangedAction action, void* const* newItems, int newItemsCount, void* const* oldItems, int oldItemsCount, void* state);

    using NotificationActivatedCallback = void (*)(int notificationId, void* notificationState, void* state);
    using NotificationActionActivatedCallback = void (*)(int notificationId, int actionIndex, void* notificationState, void* state);
    using NotificationInputActivatedCallback = void (*)(int notificationId, Utf8String response, void* notificationState, void* state);
    using NotificationDismissedCallback = void (*)(int notificationId, PhotinoNotificationDismissalReason reason, void* notificationState, void* state);
    using NotificationFailedCallback = void (*)(int notificationId, void* notificationState, void* state);

    // Same order as the notification callbacks: what happened, where it happened, who is
    // subscribed. commandId names the item, windowState is the window that reported it
    // (nullptr for the application menu), state is the context the caller passed to
    // Photino_SetMenuItemInvokedCallback (Exports.Menu.cpp) and is always last:
    // the export stores it as is and returns it unchanged on every invocation.
    using PhotinoMenuItemInvokedCallback = void (*)(int32_t commandId, void* windowState, void* state);

    // ExecuteScript terminal callback. Added in ABI 13. Invoked exactly once for an accepted
    // operation, on the UI thread, regardless of the outcome (Ok, JavaScriptException, Closed,
    // NotSupported, NotAvailable). Strings are UTF-8 and valid only during the callback:
    // resultJson is non-null only for Ok; exceptionJson carries the JavaScript exception for
    // JavaScriptException and a diagnostic message for NotSupported, and is null otherwise.
    // state is the pointer passed to Photino_ExecuteScript. After this callback returns Native
    // never touches state again, so the caller may free it here. An immediate rejection (any
    // Photino_ExecuteScript return value other than Ok) does not invoke the callback and the
    // caller frees state itself.
    using ScriptCompletedCallback = void (*)(PhotinoScriptStatus status, Utf8String resultJson, Utf8String exceptionJson, void* state);
}
