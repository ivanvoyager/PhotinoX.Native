# PhotinoX.Native architecture

This document describes the native architecture, ABI contracts and implementation invariants of PhotinoX.Native for wrapper authors and contributors. For runtime support, package layout, upstream differences and build commands see the [README](README.md).

## Goals

- Provide a lightweight cross-platform hybrid desktop host around the OS WebView implementations (WebView2, WKWebView, WebKitGTK): native shell, window, menu and notification services with content rendered by the platform WebView, without bundling a browser runtime. The target is desktop Windows, macOS and Linux; it is not a browser, mobile or server-side UI framework.
- Own the application lifetime and platform message loop so wrappers do not have to implement windowing, run/shutdown sequencing or dispatcher threading per platform.
- Expose one platform-neutral C ABI for language wrappers, with explicit ABI versioning, validated struct layouts and predictable native memory ownership.
- Keep platform-specific window, WebView and menu details behind isolated backends while sharing the same application, window, menu, notification and dispatch contracts across Windows, macOS and Linux.
- Support both synchronous and asynchronous cross-thread application dispatch, including safe startup/shutdown behavior and generation-bound prepared dispatch for synchronization contexts.
- Package consistent native binaries for all supported RIDs, with documented runtime compatibility baselines.

## Layers

PhotinoX.Native exposes the API on two levels from the same native library:

- **Window API** — the `Photino_*` exports and the `Photino` window class, derived from the upstream window-centric API. A window object owns the platform window and its WebView, receives window callbacks and handles per-window state and browser operations.
- **Application model** — `PhotinoApplication`, the application lifetime object that owns the message loop, application options and callbacks, the window collection, application notifications, application-level menu selection and the shared dispatch queue.
- **Platform backends** — Windows (`Photino.Windows.*`), macOS (`Photino.Mac.*`) and Linux (`Photino.Linux.*`) isolate OS and WebView details behind platform state objects; shared ABI types, callbacks and state structures live in platform-neutral headers.
- **Menus** — a platform-independent menu model (`Photino.Menu*`) implemented natively on top of `HMENU`, `NSMenu`/`NSApp.mainMenu` and `GtkMenuBar`.

## ABI conventions

- Exports are `extern "C"` and use the `PHOTINO_EXPORT` macro. Fallible exports catch exceptions at the C ABI boundary and report failure (`false`, `-1`) instead of letting an exception cross into the host.
- Structs that cross the ABI carry `Size` and `AbiVersion` (for example `PhotinoInitParams`, `PhotinoApplicationInitParams`, `PhotinoMenuItemInitParams` and notification parameters). The native layer validates them and rejects a mismatch before using the struct, so wrappers must keep the matching layout and version.
- State-carrying callbacks receive a `void* state` argument and the native layer stores and returns it unchanged.
- String inputs use the non-owning `Utf8String` ABI; strings and arrays returned across the ABI are allocated by the native library and released with the explicit memory exports (`Photino_FreeString`, `Photino_FreeStringArray`, `Photino_FreeMemory`).
- Validation is layered: `Photino_SetMenu` validates the whole menu tree and leaves the current menu unchanged when it rejects the tree, while application and window init params are validated on entry to `Run`/window creation.

## Application model

Upstream [`Photino.Native`](https://github.com/tryphotino/photino.Native) is window-centric: a window is created with `Photino_ctor`, `Photino_WaitForExit` owns the platform loop for that window, and cross-thread work is per-window (`Photino_Invoke`). There is no application object, no application-level startup/shutdown/exit callbacks, no `CheckAccess`/`IsMainThread` query and no application-owned dispatch queue.

PhotinoX.Native keeps the `Photino_*` window API and adds `PhotinoApplication` as the native application lifetime object. It owns the message loop, application options and callbacks, the window collection, application notifications, the application-level menu (selected with a null window in the menu functions) and the dispatch queue.

The application ABI is declared in `Photino.Application.InitParams.h` (`PhotinoApplicationInitParams` with `Size` and `AbiVersion`, `PhotinoApplicationInitCallbacks` for startup, shutdown-requested, exit and window-collection-changed, `PhotinoApplicationInitOptions` for application name, icon path, notification registration id and notifications enabled, and `PhotinoNotificationCallbacks`). `PhotinoApplication_Run` validates the ABI size and version and blocks until the loop exits, returning the application exit code or `-1` when the run fails before entering the loop. A wrapper typically creates the main window and any other windows through the `Photino_*` API before calling `Run` and wires the application callbacks. `PhotinoApplication_Shutdown(exitCode, force)` is safe from any thread and before `Run`; a pre-`Run` request is kept for the next `Run`, and `force` bypasses the cancellable shutdown-requested path. `PhotinoApplication_IsRunning` reports an active `Run`, `PhotinoApplication_IsShuttingDown` reports a requested shutdown until the next `Run` resets it, `PhotinoApplication_CheckAccess` reports whether the calling thread is the dispatcher thread (static, so it never constructs the application), and `PhotinoApplication_IsMainThread` reports whether the calling thread satisfies `Run`'s thread requirement so a wrapper can check before calling `Run`. `PhotinoApplication_GetWindows` returns the current windows as native window callback state pointers (free the array with `Photino_FreeMemory`). Application notifications use `PhotinoApplication_ShowNotification`, `PhotinoApplication_GetNotificationsEnabled` and `PhotinoApplication_SetNotificationsEnabled`.

`PhotinoApplication_Invoke` and `PhotinoApplication_BeginInvoke` are the application-owned dispatch entry points shared by all platforms: `Invoke` executes synchronously on the dispatcher thread and waits, while `BeginInvoke` queues an entry with `callback + state` and a `release` callback that runs exactly once if the entry is discarded before execution. All dispatch entries share one FIFO queue: a queued synchronous `Invoke` waits behind previously queued asynchronous `BeginInvoke` entries, calls on the dispatcher thread may execute inline, and no priority-based scheduling is provided. Shutdown releases queued entries instead of leaking them. A caller that does not need prepared-run semantics uses these entry points as-is; the window API and ordinary application lifecycle work without any extra preparation.

### Prepared application dispatch

The prepared-run exports exist for wrapper authors who build a dispatcher or synchronization context on top of the native queue. A `SynchronizationContext` must be able to queue continuations during the preparing phase opened by `PrepareRun`, before `Run` enters its running state — for example, inside windows created and shown by a wrapper before calling `PhotinoApplication_Run`, where ordinary `BeginInvoke` still reports `false` because `IsRunning` is not set yet — and must ensure that work belonging to a failed or finished run cannot leak into a later run. Once `Run` enters its running state, ordinary `BeginInvoke` also accepts entries; entries queued before the message loop starts are drained when the loop begins.

The application dispatch queue therefore exposes `PhotinoApplication_PrepareRun`, `PhotinoApplication_AbortPreparedRun`, `PhotinoApplication_IsRunGenerationActive`, `PhotinoApplication_BeginInvokePrepared` and `PhotinoApplication_InvokePrepared`. `PrepareRun` opens a preparing phase for a future `Run()` and returns a monotonic run generation. `PhotinoApplication_BeginInvoke` keeps its existing contract and still returns `false` until `Run()` enters its running state; meanwhile `BeginInvokePrepared` accepts entries carrying the active generation during preparation and while the loop is running. `InvokePrepared` provides synchronous generation-bound delivery through the same queue, unblocking the waiting thread if shutdown releases the entry, and `IsRunGenerationActive` reports whether a generation is still preparing or running and has not entered shutdown or cleanup. `Run()` adopts the prepared generation and wakes queued entries once the message loop starts. `AbortPreparedRun` invalidates the generation and releases queued entries without invoking them, and a generation from an old run is rejected so its continuations and sends cannot enter a later run.

Prepared dispatch is optional; callers that do not call `PrepareRun` keep the ordinary `Run`/`BeginInvoke` behavior. It is intended for wrappers that build a synchronization context or dispatcher on top of the native queue — the managed `PhotinoX` wrapper uses it for that purpose, while `PhotinoX.Cpp` currently uses only the ordinary `PhotinoApplication_Invoke` and `PhotinoApplication_BeginInvoke` exports and does not implement prepared-run dispatch.

## Native menus

The native library defines a cross-platform menu model in `Photino.Menu.InitParams.h` (`PhotinoMenuItemInitParams`, item types, roles, role flags and shortcut modifiers) and exposes it through `Photino_SetMenu`, `Photino_SetMenuItemEnabled`, `Photino_SetMenuItemChecked`, `Photino_SetMenuItemText`, `Photino_SetMenuItemInvokedCallback`, `Photino_IsMenuItemRoleSupported` and `Photino_GetMenuItemRoleFlags`. Passing a null `window` to the menu functions selects the application menu; a non-null pointer selects that window's menu. The tree is a flat preorder array of `PhotinoMenuItemInitParams`: `ParentIndex` points to the parent node, `CommandId` is 1..65535 (0 only for separators), and identifiers are unique within the tree. `Photino_SetMenu` validates the whole tree and returns `false` without changing the current menu when the tree is rejected. `Photino_GetMenuItemRoleFlags` fills `Known`, `Supported`, `Container` and `Framework` flags for a caller-supplied array of roles in one call, and `Photino_IsMenuItemRoleSupported` is the single-role convenience for platform support, so wrappers do not duplicate platform capability rules or role classification.

Menus are built natively on Windows (`HMENU`), macOS (`NSMenu` / `NSApp.mainMenu`) and Linux (`GtkMenuBar` in a container above the WebView). Roles are executed by the platform and do not raise the command callback; command items report their `CommandId` through `Photino_SetMenuItemInvokedCallback`. The state setters update the live menu without rebuilding it and return `false` for an unknown command ID, container roles, and on macOS for the enabled state of AppKit roles. On macOS a window menu is presented through the shared application menu bar and appears when the window becomes key; on Linux the menu bar belongs to the window. Global desktop menu integration is not provided.

Role metadata and shortcut validation are shared by all backends:

- Role numbers are fixed in the ABI (`None = 0`, action roles `1..22`, container roles `100..102`) so new roles do not shift existing values. `Photino_GetMenuItemRoleFlags` classifies a role as `Known`, `Supported`, `Container` or `Framework`. Container roles (`AppMenu`, `WindowMenu`, `HelpMenu`) mark top-level submenus, are limited to one of each and are not actions.
- Framework roles (`Reload`, `OpenDevTools`, `ZoomIn`, `ZoomOut`, `ResetZoom`, `MaximizeWindow`) are executed by PhotinoX itself rather than by an OS menu action. AppKit-only roles (`Hide`, `HideOthers`, `ShowAll`, `BringAllToFront`, and `Undo`, `Redo`, `Cut`, `Copy`, `Paste`, `Delete`, `SelectAll`) report `Supported = false` on Windows and Linux, where the menu backend creates them disabled instead of letting them act as silent no-ops. `OpenDevTools` is supported on Windows and Linux and disabled on macOS, where WKWebView cannot open the Web Inspector programmatically.
- `DefaultRoleShortcut` covers `Quit`, the editing roles, `CloseWindow`, `Reload` and `OpenDevTools`; `ZoomIn`, `ZoomOut`, `ResetZoom`, `MaximizeWindow` and `ToggleFullScreen` have no shared default shortcut, so keyboard zoom needs an explicit `MenuShortcut` (for example `Primary` with `=`, `-` and `0`).
- `PhotinoMenuShortcutModifiers` are flags `Control`, `Alt`, `Shift`, `Meta` and `Primary`: `Primary` is Command on macOS and Control on Windows/Linux, while `Meta` is the physical OS key (Command on macOS, Windows key on Windows, Super on Linux) and is not a synonym for `Primary`. `ShortcutKey` must be one printable character that needs no Shift on the US layout (`a`–`z`, `0`–`9`, the backtick, `-`, `=`, `[`, `]`, `\`, `;`, `'`, `,`, `.` or `/`) or a case-insensitive named key: `Enter`, `Tab`, `Escape`, `Space`, `Backspace`, `Delete`, `Insert`, `Left`, `Right`, `Up`, `Down`, `Home`, `End`, `PageUp`, `PageDown`, `Plus`, `Minus`, or `F1`–`F24`. An explicit shortcut overrides the shared role default (`EffectiveShortcut`); an invalid key, invalid modifiers, or a shortcut on a separator or submenu makes `ValidateMenuTree` reject the whole tree.
- Menu resolution is a fallback chain: a non-empty window model wins, otherwise a non-empty application model applies, otherwise macOS shows the default App/Edit/Window menu and Windows/Linux show no menu bar. An empty request (`count == 0`) clears the host's own model and falls back to that chain. AppKit always presents an application menu bar, so the macOS default menu is installed even without a custom application menu.

Linux window menus are drawn as a `GtkMenuBar` inside the window, above the web view. Two consequences for chromeless windows: the menu bar is not a drag handle (dragging works only inside the configured drag regions, which are measured against the web view, so they start below the menu bar), and the window's top few pixels stay a resize border, forwarded from the menu bar so the top edge remains resizable.

## Notifications

Notifications are owned by the application, not by a window. The ABI has `PhotinoApplication_ShowNotification`, `PhotinoApplication_GetNotificationsEnabled` and `PhotinoApplication_SetNotificationsEnabled`; `PhotinoApplicationInitParams` supplies `PhotinoApplicationInitOptions.NotificationsEnabled`, `ApplicationName`, `ApplicationIconPath` and `NotificationRegistrationId`, plus `PhotinoNotificationCallbacks` for activated, action-activated, input-activated, dismissed and failed events.

`PhotinoNotificationShowParams` carries `Size`, `AbiVersion`, `NotificationId`, `Title`, `Body`, `IconPath` and `CallbackState` (`NativeAbiVersion = 1`). `ShowNotification` returns `> 0` when the request is accepted and returns the notification id; callbacks may follow asynchronously. It returns `0` when notifications are disabled or the application is not running or is shutting down, `-1` for invalid arguments or an ABI mismatch, `-2` when the notification backend cannot initialize, and `-3` when showing fails. An empty `IconPath` falls back to `PhotinoApplicationInitOptions.ApplicationIconPath`. Notification backends initialize lazily when notifications are enabled during `Run`, or when `SetNotificationsEnabled` enables them while the application is running, and uninitialize on shutdown; enabling notifications while the application is stopped only records the flag for the next `Run`.

Backend callbacks are not invoked on arbitrary OS threads. Each backend converts the platform signal into an application dispatch entry through `NotificationDispatch` (`BeginInvoke` plus a release callback), so the callback runs on the dispatcher thread with the original `CallbackState` passed through unchanged, or is released without running if the application shuts down first. `PhotinoNotificationDismissalReason` is the ABI enum `Unknown`, `UserCanceled`, `ApplicationHidden`, `TimedOut`.

Platform backends:

- **Windows:** WinToast. The application name and AUMI come from the init options (`NotificationRegistrationId`, falling back to the application name); the toast template uses title/body and an optional image. The WinToast handler maps activation, dismissal and failure to the application callbacks.
- **macOS:** `UNUserNotificationCenter`. Native notifications require the process to run from an `.app` bundle and request user authorization during initialization. The notification delegate maps activation, text input, dismissal and show failure to callbacks, and the icon is attached as a file attachment; the presentation handler shows banner/list/sound while the app is active.
- **Linux:** `libnotify`. Initialization uses `notify_init` with the application name, `NotificationRegistrationId` becomes the `desktop-entry` hint, and `IconPath` is passed as the `image-path` hint. The default action and close signal produce activated or dismissed callbacks; a synchronous show failure returns `-3` directly.

## Browser navigation and history

The window API exposes the engine's own back/forward list through `Photino_CanGoBack`, `Photino_CanGoForward`, `Photino_GoBack`, `Photino_GoForward` and `Photino_GetCurrentUrl`; PhotinoX.Native does not maintain a separate history.

- `Photino_CanGoBack` and `Photino_CanGoForward` return `false` before the WebView is attached, when the engine has no entry in that direction, or on failure. `Photino_GoBack` and `Photino_GoForward` request the transition and do nothing when the corresponding query is `false`. They return `void`: the transition is asynchronous; completion and URL changes must be observed according to the underlying WebView's navigation semantics, which may differ for same-document navigation.
- `Photino_GetCurrentUrl` returns the URL reported by the engine as a native-owned UTF-8 string (copy it and release it with `Photino_FreeString`), or `nullptr` when the WebView is absent or reports no URL. The native `Photino::GetCurrentUrl()` returns `PlatformString`; an empty string means no URL. The value is returned as-is: `about:blank` is a valid URL and is not normalized to empty/`nullptr`.
- Backend mapping: WebView2 `ICoreWebView2::get_CanGoBack`/`get_CanGoForward`/`GoBack`/`GoForward`/`get_Source`; WebKitGTK `webkit_web_view_can_go_back`/`can_go_forward`/`go_back`/`go_forward`/`get_uri`; WKWebView `canGoBack`/`canGoForward`/`goBack`/`goForward`/`URL`.
- Threading: these calls have the same UI-thread affinity as other WebView operations. Wrappers marshal them through the application dispatcher; a direct WebView2 call from a non-UI thread fails with the WebView2 thread-affinity error (`0x802A000C`).
- Lifecycle: before WebView attachment the getters return `false`/`nullptr` and the navigation calls are no-ops. After the window is closed the native window object is gone; wrappers own the closed-window contract (managed getters return `false`/`null` and methods throw `InvalidOperationException`; C++ getters return `false`/empty and methods throw `std::logic_error`).

`CanReloadWebView()` and the navigation/content callbacks use different rules and are not changed by the history API: `CanReloadWebView()` treats missing URL and `about:blank` as non-reloadable because string content has no URL of its own and reloading it can replace the page with an empty document, while event callbacks may normalize a missing event URI to `about:blank` as a fallback. `GetCurrentUrl()` only reports what the engine reports.

### Mouse Back/Forward side buttons

Mouse side buttons use the same engine history and install no separate history stack:

- **Windows:** WebView2 handles XButton1/XButton2 natively and keeps delivering DOM `pointer`/`mouse`/`auxclick` events with `button = 3/4`; PhotinoX.Native installs no second handler, so there is no double navigation.
- **macOS:** a hidden `WKWebView` subclass forwards `otherMouseDown:`/`otherMouseUp:` to WebKit first and, on button 3/4 release, calls `goBack`/`goForward` only when `canGoBack`/`canGoForward` is true. DOM `mousedown`/`mouseup`/`auxclick` with `button = 3/4` remain intact.
- **Linux:** WebKitGTK maps GDK 8/9 to no WebMouseEvent button, so the page would receive `button = 0`/`buttons = 0`. Handlers on the `WebKitWebView` read the button with `gdk_event_get_button`, call the history operations for GDK 8/9 and consume both press and release; ordinary buttons and chromeless drag/resize handlers are unaffected. Suppressing 8/9 is a temporary workaround until [WebKit Bug 337176](https://bugs.webkit.org/show_bug.cgi?id=337176) is fixed; PhotinoX does not synthesize DOM `button = 3/4` on Linux.

There is no setting to disable side-button navigation in 5.8.0.

## Browser zoom

Window zoom is exposed through `Photino_GetZoom`/`Photino_SetZoom` and the `PhotinoInitBrowserParams::Zoom` startup value in percent; the startup value is clamped to 25..500 when the init params are read, so an out-of-range startup zoom cannot produce a spurious change event. Zoom is layout zoom with page reflow on every platform: WebView2 `ZoomFactor`, WKWebView `pageZoom` and WebKitGTK `zoom_level`.

`ZoomChanged` is reported through `PhotinoInitCallbacks::ZoomChangedHandler` (`ZoomChangedCallback`, `void (*)(int zoom, void* state)`); adding it extended `PhotinoInitCallbacks` and moved `PhotinoInitParams` to `NativeAbiVersion = 11`, so wrappers built for ABI 10 must be updated. The reported value is the zoom the engine actually applied, as a whole percent rounded like `GetZoom`; the startup zoom is not reported, and `Photino::NotifyZoomChanged` deduplicates repeated values through the shared `lastReportedZoom_` before invoking the callback on the UI thread. `ZoomEnabled` gates user-initiated zoom only and never blocks `GetZoom`/`SetZoom`.

- **Windows:** `add_ZoomFactorChanged` reports user zoom. WebView2 does not raise that event for a programmatic `put_ZoomFactor`, so `SetZoom` reads `get_ZoomFactor` back and reports the change itself, and `HandleNavigationCompleted` reconciles the zoom after each completed navigation. `SetZoomEnabled` drives `IsZoomControlEnabled` and `IsPinchZoomEnabled`; both apply from the next top-level navigation, so changing the setting reloads the page, and a failed `put_IsPinchZoomEnabled` rolls `IsZoomControlEnabled` and the stored option back instead of reloading.
- **macOS:** `GetZoom`/`SetZoom` use WKWebView `pageZoom`; `allowsMagnification` stays `NO`, so the view never optically magnifies the page. Trackpad pinch is handled in `PhotinoWKWebView -magnifyWithEvent:` and changes `pageZoom` through `ApplyZoomFactor` only while `ZoomEnabled` is set. KVO on `pageZoom` (with a private context pointer) reports engine changes, and the observer is detached in `~Photino`/`dealloc` so a late change cannot call into a destroyed native window.
- **Linux:** `notify::zoom-level` reports changes of `webkit_web_view_set_zoom_level`. WebKitGTK has no setting that disables user zoom, so `ZoomEnabled` is stored only; keyboard and menu zoom for applications comes from the `ZoomIn`/`ZoomOut`/`ResetZoom` framework roles with an explicit `MenuShortcut`, which work while the WebView has focus.

## Contract checks and build modes

The makefile keeps the native `assert` checks enabled by default, so a local build reports a broken native contract instead of silently ignoring it. The binaries that go into the NuGet package are built with `RELEASE=1`, which defines `NDEBUG`:

```sh
make mac-universal            # local build, assertions enabled (default)
make mac-universal RELEASE=1  # release build, assertions compiled out
make linux-x64 RELEASE=1      # same for Linux (also linux-arm64)
```

Every make build prints which mode it uses (`Assertion checks: enabled|disabled`). The Unix CI workflows pass `RELEASE=1` and additionally fail the job if the produced binary still references `__assert_rtn`/`__assert_fail`, because assertion failures must not terminate the host process in release builds.

Windows is unaffected: the `Release` configuration in `Photino.Native.vcxproj` already defines `NDEBUG`.

On Windows, window and file-dialog creation verifies that the calling thread is in an initialized single-threaded apartment. The check is an explicit `abort()` rather than `assert()`, because an assertion does not stop a host process that loaded the library without a debugger. Debug builds abort when the thread has no single-threaded apartment, which would leave the window without a working WebView2; `Release` builds compile the check out and WebView2 reports `RPC_E_CHANGED_MODE` through the attach-error channel. Bindings that own the apartment (managed `PhotinoX`, `PhotinoX.Cpp`) pass this check by construction; a host that creates windows through the native API directly must provide the apartment itself.
