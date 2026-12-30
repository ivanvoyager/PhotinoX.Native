[![PhotinoX Logo](https://raw.githubusercontent.com/ivanvoyager/PhotinoX/refs/heads/master/assets/photinox-logo.png)](https://github.com/ivanvoyager/PhotinoX)

# PhotinoX.Native

[![NuGet Version](https://img.shields.io/nuget/v/PhotinoX.Native.svg)](https://www.nuget.org/packages/PhotinoX.Native)
[![Ask DeepWiki](https://img.shields.io/badge/Ask-DeepWiki-blue)](https://deepwiki.com/ivanvoyager/PhotinoX.Native)
[![Build (Windows)](https://github.com/ivanvoyager/PhotinoX.Native/actions/workflows/build-native-win.yml/badge.svg)](https://github.com/ivanvoyager/PhotinoX.Native/actions/workflows/build-native-win.yml)
[![Build (Unix)](https://github.com/ivanvoyager/PhotinoX.Native/actions/workflows/build-native-unix.yml/badge.svg)](https://github.com/ivanvoyager/PhotinoX.Native/actions/workflows/build-native-unix.yml)
[![License](https://img.shields.io/github/license/ivanvoyager/PhotinoX.Native?label=license)](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/LICENSE)
[![NuGet Downloads](https://img.shields.io/nuget/dt/PhotinoX.Native.svg)](https://www.nuget.org/packages/PhotinoX.Native)

**PhotinoX.Native** is an independent fork of [`tryphotino/photino.Native`](https://github.com/tryphotino/photino.Native) licensed under **Apache-2.0**.  
This project is **not affiliated** with the original Photino organization.

This fork maintains and improves the native cross-platform host for:
- **Windows x64 / ARM64**
- **Linux x64 / arm64**
- **macOS x64 / arm64 (Universal)**

PhotinoX.Native is a lightweight native desktop host for hybrid applications whose UI is rendered by the platform WebView. It creates and manages OS-native windows, embeds the platform WebView, owns the application message loop, and provides the interop and window-state infrastructure used by higher-level frameworks.

- **Windows:** Microsoft Edge WebView2 Runtime  
  https://learn.microsoft.com/microsoft-edge/webview2/
- **macOS:** WKWebView (system WebKit)  
  https://developer.apple.com/documentation/webkit/wkwebview/
- **Linux:** WebKitGTK 4.1 (runtime + dev packages)  
  https://webkitgtk.org/

## Runtime support (RID matrix)

Binaries included in this package:

| OS      | Architecture | RID              | Files                                       |
|---------|--------------|------------------|---------------------------------------------|
| Windows | x64          | `win-x64`        | `PhotinoX.Native.dll`, `WebView2Loader.dll` |
| Windows | ARM64        | `win-arm64`      | `PhotinoX.Native.dll`, `WebView2Loader.dll` |
| Linux   | x64          | `linux-x64`      | `PhotinoX.Native.so`                        |
| Linux   | arm64        | `linux-arm64`    | `PhotinoX.Native.so`                        |
| macOS   | x64          | `osx-x64`        | `PhotinoX.Native.dylib` (universal)         |
| macOS   | arm64        | `osx-arm64`      | `PhotinoX.Native.dylib` (universal)         |

All files follow the standard NuGet `runtimes/<rid>/native/` layout.

Linux native artifacts are built for glibc 2.35-based systems such as Ubuntu 22.04 to avoid newer glibc symbols such as `GLIBC_2.38`, while newer systems with compatible GTK/WebKitGTK runtime libraries remain supported.

macOS native artifacts are built against the macOS 12 Monterey baseline, the minimum macOS supported by .NET 9 and .NET 10. This keeps packaged `osx-x64` and `osx-arm64` binaries loadable on macOS 12 and newer.

## Architecture

PhotinoX.Native provides a per-window `Photino_*` API, an application lifetime object (`PhotinoApplication`) that owns the native message loop, application callbacks and the shared dispatch queue, application notifications, a cross-platform native menu model and isolated Windows/macOS/Linux backends behind one ABI. The managed `PhotinoX` wrapper and `PhotinoX.Cpp` sit on top of this native ABI.

See [`ARCHITECTURE.md`](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md) for the application model, prepared application dispatch, native menu contract, browser navigation and mouse side buttons, script execution, ABI conventions, contract checks and the implementation details behind the upstream comparison.

## Core (ecosystem)

These repositories provide the framework surface around the native binaries:

- [**PhotinoX**](https://github.com/ivanvoyager/PhotinoX) - managed .NET wrapper around the native layer.
- [**PhotinoX.Cpp**](https://github.com/ivanvoyager/PhotinoX.Cpp) - a modern cross-platform C++20 desktop application framework built on native OS WebViews.
- [**PhotinoX.App**](https://github.com/ivanvoyager/PhotinoX.App) - application composition layer for PhotinoX desktop applications.
- [**PhotinoX.Blazor**](https://github.com/ivanvoyager/PhotinoX.Blazor) - Blazor integration for native desktop apps.
- [**PhotinoX.Server**](https://github.com/ivanvoyager/PhotinoX.Server) - optional local static-file server for SPA/static assets.
- [**PhotinoX.Samples**](https://github.com/ivanvoyager/PhotinoX.Samples) - sample projects showcasing common scenarios.

This package is intended for developers building desktop applications with web-based UI frameworks such as Blazor, React, Vue, or Angular, while keeping the native host lightweight and dependency-minimal.

> If you are looking for the main project, see:
> https://github.com/ivanvoyager/PhotinoX

### Photino (upstream) vs PhotinoX (fork)

| Aspect                                   | Photino (upstream)                                                                                                                                                                   | PhotinoX (fork)                                                                                                                                                                                                                                                                                                       |
|------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| **Concept / architecture**               | Lightweight alternative to Electron: native window + system WebViews (Windows: WebView2, macOS: WKWebView, Linux: WebKitGTK).                                                        | Same lightweight architecture, with fork-specific improvements in native stability, packaging, interop, and long-running application scenarios.                                                                                                                                                                       |
| **Native layer structure**               | Central `Photino` class mixes public API, callbacks, platform headers, platform state, and platform-specific implementation details.                                                 | Keeps the same native foundation but separates callbacks, init parameters, options, strings, monitors, exports, and platform state into focused components, reducing cross-platform coupling.                                                                                                                         |
| **ABI versioning and validation**        | Raw init structs with `Size` at the end of `PhotinoInitParams` and no `AbiVersion`; a version mismatch can make the size field itself read from the wrong offset.                    | Versioned standard-layout structs with `Size` and `AbiVersion` first, `static_assert` layout checks and validation before use.                                                                                                                                                                                        |
| **Platform isolation**                   | Platform-specific headers, fields, and methods are mixed directly into the main `Photino` declaration.                                                                               | Uses platform state objects (`WindowsState`, `LinuxState`, `MacState`) and platform-specific implementation sections to keep Windows, Linux, and macOS concerns isolated.                                                                                                                                             |
| **Native memory ownership**              | Uses pointer-based string conversion and implicit ownership across several native interop paths, including custom-scheme/resource responses.                                         | Uses explicit native allocation/free helpers, owned `PlatformString` values, and non-owning `Utf8String` ABI inputs. String conversion and response buffers crossing the managed/native boundary now have predictable native ownership to reduce leak-prone paths in long-running applications.                       |
| **Application / message loop model**     | Uses global native wait/invoke helpers around the native window/message loop.                                                                                                        | Introduces `PhotinoApplication` as the native application lifetime object, with explicit run/shutdown semantics, lifecycle callbacks, check-access support, and sync/async dispatch.                                                                                                                                  |
| **Application dispatch API**             | Uses older global invoke/wait helpers without a consistent state-carrying callback ABI.                                                                                              | Provides application-level `Invoke` and `BeginInvoke` entry points using a state-aware callback shape (`callback + state`). Synchronous and asynchronous invocation share an application-owned dispatch queue, providing consistent execution and shutdown handling across platforms.                                 |
| **Native menus**                         | No cross-platform menu API: Windows and Linux have no menu bar, while macOS creates a fixed default menu without an ABI to define or update items.                                   | Adds a platform-independent menu model and ABI (`Photino_SetMenu`, runtime state setters, invocation callback), native menu bars on Windows, macOS and Linux, roles, shortcuts, checkable items and runtime state updates.                                                                                            |
| **Native notifications**                 | Notifications are tied to the older window-oriented native model.                                                                                                                    | Moves native notifications to `PhotinoApplication` with explicit initialization, enable/disable state, and callback dispatch.                                                                                                                                                                                         |
| **Runtime diagnostics and handles**      | Exposes only the Windows HWND through `Photino_getHwnd_win32`; no native version or WebView runtime diagnostics.                                                                     | Adds cross-platform `Photino_GetWindowHandle`, `GetNativeVersion`, `GetRuntimeInfo` (WebView engine/runtime, GTK/glibc/WebKit versions) and `GetWebViewAttachErrorCode`.                                                                                                                                              |
| **Window lifecycle callbacks**           | Provides the original window callback set.                                                                                                                                           | Extends native callbacks with closed, fullscreen, unified state-change, navigation starting, new-window requests, content loading/loaded and WebView attach failure reporting.                                                                                                                                        |
| **Window state model**                   | Window state handling is spread across platform-specific callbacks and legacy minimized/maximized/fullscreen paths, which can produce transient or duplicate restored notifications. | Uses a unified native-driven `PhotinoWindowState` model (`Normal`, `Minimized`, `Maximized`, `FullScreen`) with `StateChanged` as the primary transition event. Legacy state callbacks are derived from actual state transitions, avoiding misleading `Restored` notifications from transient resize/native messages. |
| **Startup window state**                 | Startup minimized/maximized/fullscreen handling is platform-specific and tied to older separate state flags.                                                                         | Startup state is normalized through the unified `PhotinoWindowState` model and applied during native construction without user-visible state callbacks.                                                                                                                                                               |
| **Window initialization and visibility** | Native window creation and initial display are coupled to the original startup path.                                                                                                 | Supports initializing the native window and WebView without showing the top-level window, while preserving the existing show-on-initialization path. Initial window state is applied when the window is first shown, and initialized windows can be hidden and shown without being destroyed.                         |
| **Chromeless drag and resize**           | `Chromeless` is only a window flag; there is no native drag/resize ABI.                                                                                                              | Adds `BeginWindowDrag`, `BeginWindowResize` and Linux drag/no-drag regions plus resize-border configuration.                                                                                                                                                                                                          |
| **Window size units**                    | On Windows, window size and size-constraint values use physical pixels, producing inconsistent effective sizes at non-default display scaling levels.                                | On Windows, window size and size-constraint values use 96-DPI logical units and are converted to physical pixels using the window DPI for consistent sizing across scaling levels.                                                                                                                                    |
| **Browser/WebView controls**             | Only the older browser flags from the original init params; no user data folder or zoom/status-bar/accelerator/autofill/password/reputation controls.                                | Adds per-window controls for zoom, status bar, browser accelerator keys, autofill, password autosave and reputation checking, plus user data folder configuration.                                                                                                                                                    |
| **Browser zoom**                         | Zoom is an init-param value plus `GetZoom`/`SetZoom`; macOS uses optical `magnification` (no reflow) and ignores the startup zoom; no setting to disable user zoom; no change events.| Adds `ZoomEnabled` per platform (Windows zoom control and pinch zoom, macOS trackpad pinch via `pageZoom`, Linux stored only) and the `ZoomChanged` callback reporting engine zoom changes in percent without the startup zoom.                                                                                       |
| **Browser load failures**                | Failed top-level navigations are not exposed; internal error pages raise the same content events as real pages on Windows and Linux.                                                 | Adds the `ContentLoadFailed` callback (ABI 12) with a backend error domain, a 64-bit error code, an optional message and URI; cancelled and superseded navigations are not reported and internal error pages no longer raise `ContentLoading`/`ContentLoaded`.                                                        |
| **Navigation history and reload API**    | No native API for the WebView history or reload; back/forward state and the current URL are not exposed.                                                                             | Adds cross-platform `Photino_CanGoBack`/`Photino_CanGoForward`, `Photino_GoBack`/`Photino_GoForward`, `Photino_CanReload`/`Photino_Reload` and `Photino_GetCurrentUrl`; mouse Back/Forward side buttons navigate history on all platforms.                                                                            |
| **JavaScript execution with result**     | No native API to run JavaScript and read its result; web messages are fire-and-forget.                                                                                               | Adds `Photino_ExecuteScript` (ABI 13): a per-call terminal callback returning JSON text, JavaScript exception details and unsupported-result errors.                                                                                                                                                                  |
| **Windows fullscreen handling**          | Fullscreen behavior follows the older platform-specific path.                                                                                                                        | Windows fullscreen is restore-aware: the previous style and placement are saved before entering fullscreen and restored when leaving fullscreen, with transitions integrated into the unified state machine.                                                                                                          |
| **Windows WebView2 environment**         | WebView2 environment creation follows the older per-window initialization path; runtime path is set with a Windows-only setter.                                                      | Reuses compatible WebView2 environments, detects conflicting configuration for the same user data folder, and adds runtime availability/install controls, runtime path setting and attach error reporting.                                                                                                            |
| **Linux documentation**                  | README still documents Ubuntu 18.04/20.04 and WebKitGTK 4.0 build dependencies.                                                                                                      | README and CI build notes target the current WebKitGTK 4.1 toolchain.                                                                                                                                                                                                                                                 |
| **Linux binary compatibility**           | Current Linux binaries require newer glibc symbols such as `GLIBC_2.38`, causing load failures on glibc 2.35-based systems.                                                          | Linux x64 and arm64 artifacts are built against the glibc 2.35 baseline (for example, Ubuntu 22.04).                                                                                                                                                                                                                  |
| **macOS binary compatibility**           | The macOS dylib is built for macOS 14 Sonoma, so it does not load on Monterey or Ventura.                                                                                            | macOS x64 and arm64 artifacts target macOS 12 Monterey, so they load on Monterey and newer.                                                                                                                                                                                                                           |
| **RID packaging**                        | Uses standard `runtimes/<rid>/native/` layout in NuGet packages.                                                                                                                     | Same standard RID layout; emphasis on keeping all target RIDs green in CI (win-x64/arm64, linux-x64/arm64, osx-x64/arm64).                                                                                                                                                                                            |

### History

Photino succeeded Steve Sanderson’s experimental [WebWindow](https://github.com/SteveSandersonMS/WebWindow) project, which explored native OS windows hosting web UI for .NET applications on Windows, macOS, and Linux. Photino continued this idea as an Electron-inspired open-source .NET project backed by the CODE Magazine team and the open-source community, while using the OS-provided WebView stack instead of bundling Chromium.

Upstream’s last public `Photino.Native` release is dated January 23, 2025 (v4.0.22). `PhotinoX.Native` continues the native-window model with independently maintained binaries and standard RID packaging. The fork focuses on clearer platform isolation, explicit native memory ownership, WebView navigation and content loading callbacks, unified window state tracking, state-aware dispatch APIs, an application-oriented native message-loop model, and native menus across Windows, macOS and Linux.

# Building (Windows / Linux / macOS)

PhotinoX.Native builds with MSBuild on Windows and the included makefile on Linux and macOS.

> **Toolset note:** The project targets **MSVC v145** (Visual Studio 2026).  
> CI also uses **v145**.

> CI: see  
> - [`.github/workflows/build-native-win.yml`](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/.github/workflows/build-native-win.yml) (build + pack + upload `win-x64`/`win-ARM64`)  
> - [`.github/workflows/build-native-unix.yml`](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/.github/workflows/build-native-unix.yml) (build + pack + upload `linux-x64`/`linux-arm64` and `osx-x64`/`osx-arm64`)

### Assertions and release builds (Linux and macOS)

Local Unix builds keep the native `assert` checks enabled by default; package binaries are built with `RELEASE=1` (`NDEBUG`) and CI rejects binaries that still reference `__assert_rtn`/`__assert_fail`. See [`ARCHITECTURE.md`](https://github.com/ivanvoyager/PhotinoX.Native/blob/master/ARCHITECTURE.md#contract-checks-and-build-modes) for the full contract checks, including the Windows single-threaded apartment check.

## Windows

Requirements:
- **Visual Studio 2026** (includes support for **MSVC Toolset v145**)
- Workload: **Desktop Development with C++**
- WebView2 Runtime (required by the Windows backend)
- Build configurations:
  - `Release | x64`
  - `Release | ARM64`

To build manually with MSVC Toolset v145:

```powershell
msbuild .\Photino.Native\Photino.Native.vcxproj ^
  /p:Configuration=Release ^
  /p:Platform=x64 ^
  /p:PlatformToolset=v145
```
or for ARM64:
```powershell
msbuild .\Photino.Native\Photino.Native.vcxproj ^
  /p:Configuration=Release ^
  /p:Platform=ARM64 ^
  /p:PlatformToolset=v145
```

## Linux

```sh
sudo apt-get update
sudo apt-get install \
    build-essential \
    libgtk-3-dev \
    libwebkit2gtk-4.1-dev \
    libnotify-dev
make linux-x64       # or linux-arm64
```

## macOS

Requirements:
- Xcode 15+ (macOS 14/15/16 toolchains)
- clang with Objective-C++ support
- WKWebView available system-wide

```sh
make mac-universal
```

## Known limitations

- **Linux Wayland:** top-level window position is compositor-controlled. Move notifications and position restore are best-effort; state and size tracking remain supported.
- **Linux chromeless drag/resize:** native chromeless drag, resize, and titlebar double-click handling use GTK event-driven hit testing over configured drag and resize regions. The generic `BeginWindowDrag` / `BeginWindowResize` entry points remain no-ops on Linux because GTK/Wayland require the original trusted native pointer event.

## Contributing

Issues and PRs are welcome. Keep changes minimal and performance-conscious.

## Contributors

<a href="https://github.com/ivanvoyager/PhotinoX.Native/graphs/contributors">
  <img src="https://contrib.rocks/image?repo=ivanvoyager/PhotinoX.Native" />
</a>

## License

PhotinoX.Native is licensed under **Apache-2.0**.
