#pragma once

#include "Photino.Enums.h"
#include "Photino.Callbacks.h"
#include "Photino.InitParams.h"
#include "Photino.Options.h"
#include "Photino.Strings.h"
#include "Photino.Geometry.h"

#include <memory>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

struct ICoreWebView2;
struct ICoreWebView2Environment;
struct ICoreWebView2EnvironmentOptions;
struct ICoreWebView2Controller;
struct ICoreWebView2WebMessageReceivedEventArgs;
struct ICoreWebView2Frame;
struct ICoreWebView2FrameCreatedEventArgs;
struct ICoreWebView2ContentLoadingEventArgs;
struct ICoreWebView2NavigationCompletedEventArgs;
struct ICoreWebView2NavigationStartingEventArgs;
struct ICoreWebView2NewWindowRequestedEventArgs;
struct ICoreWebView2WebResourceRequestedEventArgs;
struct ICoreWebView2PermissionRequestedEventArgs;
struct ICoreWebView2AcceleratorKeyPressedEventArgs;
#endif

namespace PhotinoX::Native
{
#ifdef _WIN32
    struct WindowsState;
#elif defined(__linux__)
    struct LinuxState;
#elif defined(__APPLE__)
    struct MacState;
#endif

    class PhotinoDialog;
    class JavaScriptExecutor;

    class Photino
    {
    private:
#ifdef _WIN32
        std::unique_ptr<WindowsState> platform_;
#elif defined(__linux__)
        std::unique_ptr<LinuxState> platform_;
#elif defined(__APPLE__)
        std::unique_ptr<MacState> platform_;
#endif
        // Pending ExecuteScript operations of this window. Declared after platform_ so it is
        // destroyed before the platform state; the close paths call CloseJavaScriptExecutor()
        // explicitly before the engine is released.
        std::unique_ptr<JavaScriptExecutor> javaScriptExecutor_;
        CreatedCallback createdCallback_ = nullptr;
        ClosingCallback closingCallback_ = nullptr;
        ClosedCallback closedCallback_ = nullptr;
        FocusInCallback focusInCallback_ = nullptr;
        FocusOutCallback focusOutCallback_ = nullptr;
        ResizedCallback resizedCallback_ = nullptr;
        MovedCallback movedCallback_ = nullptr;
        MaximizedCallback maximizedCallback_ = nullptr;
        RestoredCallback restoredCallback_ = nullptr;
        MinimizedCallback minimizedCallback_ = nullptr;
        FullScreenChangedCallback fullScreenChangedCallback_ = nullptr;
        StateChangedCallback stateChangedCallback_ = nullptr;
        WebMessageReceivedCallback webMessageReceivedCallback_ = nullptr;
        CustomSchemeCallback customSchemeCallback_ = nullptr;
        NavigationStartingCallback navigationStartingCallback_ = nullptr;
        NewWindowRequestedCallback newWindowRequestedCallback_ = nullptr;
        ContentLoadingCallback contentLoadingCallback_ = nullptr;
        ContentLoadedCallback contentLoadedCallback_ = nullptr;
        ContentLoadFailedCallback contentLoadFailedCallback_ = nullptr;
        WebViewAttachFailedCallback webViewAttachFailedCallback_ = nullptr;
        ZoomChangedCallback zoomChangedCallback_ = nullptr;

        void* callbackState_ = nullptr;

        std::vector<PlatformString> customSchemeNames_;

        PhotinoOptions options_;
        Photino* parent_ = nullptr;
        PhotinoDialog* dialog_ = nullptr;

        // Last zoom in percent passed to managed code through ZoomChanged. Engine events,
        // SetZoom and navigation sync all share this value so a change is reported once.
        int lastReportedZoom_ = 0;

        bool suppressWindowStateCallbacks_ = false;
        bool suppressRestoredCallback_ = false;

        mutable bool isClosing_ = false;

        void InitializeFromInitParams(const PhotinoInitParams* initParams);
        void InitializeOptions(const PhotinoInitParams* initParams);
        void InitializeCallbacks(const PhotinoInitParams* initParams);
        void InitializeCustomSchemes(const PhotinoInitParams* initParams);

        void Uninitialize();

        bool IsCustomSchemeRegistered(const PlatformString& scheme) const;
        bool RegisterCustomSchemeName(const PlatformString& scheme);

        // Common state
        PhotinoWindowState GetPlatformWindowState() const noexcept;
        bool ChangeWindowState(PhotinoWindowState state) noexcept;

        // Updates options_.zoom and raises ZoomChanged when the value actually changed.
        void NotifyZoomChanged(int zoom);

#ifdef _WIN32
        PlatformString BuildStartupString() const;
        HRESULT CompleteWebViewInitialization();
        HRESULT HandleScriptAddedOnDocumentCreated(HRESULT result, LPCWSTR id);
        HRESULT HandleWebMessageReceived(ICoreWebView2* webview, ICoreWebView2WebMessageReceivedEventArgs* args);
        HRESULT HandleWebMessageReceivedCore(ICoreWebView2WebMessageReceivedEventArgs* args);
        HRESULT HandleFrameCreated(ICoreWebView2* webview, ICoreWebView2FrameCreatedEventArgs* args);
        HRESULT HandleChildFrameCreated(ICoreWebView2Frame* parent, ICoreWebView2FrameCreatedEventArgs* args);
        HRESULT HandleFrameWebMessageReceived(ICoreWebView2Frame* frame, ICoreWebView2WebMessageReceivedEventArgs* args);
        HRESULT SubscribeFrame(ICoreWebView2Frame* frame);
        HRESULT HandleNavigationStarting(ICoreWebView2* webview, ICoreWebView2NavigationStartingEventArgs* args);
        HRESULT HandleNewWindowRequested(ICoreWebView2* webview, ICoreWebView2NewWindowRequestedEventArgs* args);
        HRESULT HandleContentLoading(ICoreWebView2* webview, ICoreWebView2ContentLoadingEventArgs* args);
        HRESULT HandleNavigationCompleted(ICoreWebView2* webview, ICoreWebView2NavigationCompletedEventArgs* args);
        HRESULT HandleWebResourceRequested(ICoreWebView2* webview, ICoreWebView2WebResourceRequestedEventArgs* args);
        HRESULT HandlePermissionRequested(ICoreWebView2* webview, ICoreWebView2PermissionRequestedEventArgs* args);
        HRESULT HandleAcceleratorKeyPressed(ICoreWebView2Controller* sender,
                                            ICoreWebView2AcceleratorKeyPressedEventArgs* args);
        HRESULT HandleZoomFactorChanged(ICoreWebView2Controller* sender, IUnknown* args);
        HRESULT HandleWebViewControllerCreated(HRESULT result, ICoreWebView2Controller* controller);
        HRESULT HandleWebViewEnvironmentCreated(HRESULT result, ICoreWebView2Environment* environment);
        HRESULT ConfigureCustomSchemeRegistrations(ICoreWebView2EnvironmentOptions* options) const;

        HRESULT ApplyWebView2Settings();

        void AttachWebView();
        bool EnsureWebViewAttached();
        static bool TryGetWebView2RuntimeVersion(PlatformString& version);
        static bool InstallWebView2();
        void NotifyWebView2WindowMove() const;

        bool SaveFullScreenRestoreState();
        bool RestoreFullScreenRestoreState();
        void ResetFullScreenRestoreState();
        bool SkipFullScreenChange(bool fullScreen) const noexcept;
        bool EnterFullScreen();
        bool ExitFullScreen();
        bool ShowWindowAfterFullScreenExit(int showCommand);
        void UpdateWebViewVisibilityForWindowState() noexcept;

#elif defined(__linux__)
        void ApplyGeometryHints();

        void ApplyPendingStateAfterFullScreenExit();
        void CompleteFullScreenTransition();

        void SaveNormalGeometry();
        void RestoreNormalGeometry();
        void ScheduleRestoreNormalGeometry();

        bool EnsureWebViewAttached();
        void AddCustomSchemeHandlers();
        void SetWebKitSettings();

#elif defined(__APPLE__)
        std::vector<Monitor> GetMonitors() const;

        void ApplyPendingStateAfterFullScreenExit();
        void ResetLogicalMaximizedState() const noexcept;
        void RestoreLogicalMaximizedState() const noexcept;
        void StopInteractiveWindowOperation() const noexcept;

        void AttachWebView();
        void AddCustomSchemeHandlers();

        void SetUserAgent(const PlatformString& userAgent);
        void ConfigureWebViewPreferences();

#endif
    public:
        static void Register();
#ifdef _WIN32
        void ApplySizeLimits(MINMAXINFO& info) const noexcept;
        void ScaleInitialSize(int left, int top, int& width, int& height) const noexcept;
        void RefitContent() const;
        void FocusWebView2() const;
        void CloseWebView();
        bool RefreshWindowIconsForDpi(UINT dpi);
#elif defined(__linux__)
        void HandleConfigureEvent(int x, int y, int width, int height);
        void HandleWindowStateEvent();
        void HandleWebViewZoomChanged();

        void CompleteScheduledRestoreNormalGeometry();

        void UpdateWebViewInputShape() const noexcept;
        void SetLinuxChromelessDragRegions(const LayoutRegion* dragRegions, int dragRegionCount, 
                                           const LayoutRegion* noDragRegions, int noDragRegionCount);
        void SetLinuxChromelessResizeBorderThickness(int thickness);
#elif defined(__APPLE__)
        void HandleFullScreenExitCompleted() noexcept;
        void HandleMiniaturizeStarted() noexcept;
        void HandleMiniaturizeCompleted() noexcept;
        bool HasPendingStateAfterFullScreenExit() const noexcept;
        bool IsFullScreenTransitioning() const noexcept;
        void SetFullScreenTransitioning(bool value) noexcept;
        __attribute__((visibility("hidden"))) void HandleWebViewZoomChanged();
        __attribute__((visibility("hidden"))) void ApplyZoomFactor(double factor);
        __attribute__((visibility("hidden"))) void DetachZoomObserver();
#endif
        Photino(PhotinoInitParams* initParams);
        ~Photino();

        void* CallbackState() const noexcept { return callbackState_; }

#ifdef _WIN32
        static void SetWebView2RuntimePath(const PlatformString& pathToWebView2);
        static void SetWebView2RuntimeInstallAllowed(bool allowed);
        static const char* GetWebView2RuntimeVersion();
        static bool IsWebView2RuntimeAvailable();
        static bool EnsureWebView2RuntimeAvailable();
#elif defined(__linux__)
        static const char* GetGtkVersion();
        static const char* GetGlibcVersion();
        static const char* GetWebKitGtkRuntimeVersion();
#elif defined(__APPLE__)
        static const char* GetWebKitVersion();
#endif
        // Platform handles
#ifdef _WIN32
        HWND GetHwnd() const noexcept;
        WindowsState& Platform() noexcept { return *platform_; }
        const WindowsState& Platform() const noexcept { return *platform_; }

        // First failure of the WebView2 attach sequence as an HRESULT, S_OK while everything is
        // fine. Needed because the attach is asynchronous: the failure happens after the caller
        // has already received a window.
        int GetWebViewAttachErrorCode() const noexcept;
#elif defined(__linux__)
        void* GetGtkWidget() const noexcept;
        LinuxState& Platform() noexcept { return *platform_; }
        const LinuxState& Platform() const noexcept { return *platform_; }
#elif defined(__APPLE__)
        void* GetNSWindow() const noexcept;
        MacState& Platform() noexcept { return *platform_; }
        const MacState& Platform() const noexcept { return *platform_; }
#endif
        // Browser operations the framework roles drive. Declared once because every backend answers
        // the same questions and only the bodies differ.
        //
        // ReloadWebView fetches the document again. CanReloadWebView is false when there is nothing
        // to fetch: content loaded from a string has no URL, and a window whose WebView2 never
        // attached has no controller.
        bool CanReloadWebView() const;
        void ReloadWebView() const;

        // History navigation uses the engine's own back/forward list. CanGoBack/CanGoForward are
        // false before the WebView is attached or when no transition is available; GoBack/GoForward
        // do nothing in those states. GetCurrentUrl returns the actual top-level URL reported by
        // the WebView, or an empty string when the WebView reports no URL. about:blank is returned
        // as a regular URL when the engine reports it.
        bool CanGoBack() const;
        void GoBack() const;
        bool CanGoForward() const;
        void GoForward() const;
        PlatformString GetCurrentUrl() const;

        // OpenDevTools opens the platform developer tools. WebView2 offers OpenDevToolsWindow() and
        // nothing else, so the role opens and never closes. CanOpenDevTools is false while dev tools
        // are disabled, and always false on macOS: WKWebView cannot open the Web Inspector
        // programmatically, so that backend implements OpenDevTools as unreachable.
        void OpenDevTools() const;
        bool CanOpenDevTools() const;

        // Common platform state predicates
        bool IsChromeless() const noexcept { return options_.chromeless; }
        bool IsFullScreen() const noexcept;
        bool IsMinimized() const noexcept;
        bool IsMaximized() const noexcept;
        bool IsVisible() const noexcept;

        bool UpdateWindowState() noexcept;

        bool Show();
        bool Hide() const;
        bool Activate() const;
        bool Center() const;
        bool Maximize();
        bool Minimize();
        bool Restore();
        void Close() const;

        // Window metadata
        const PlatformString& GetTitle() const noexcept { return options_.windowTitle; }
        void SetTitle(const PlatformString& title);

        const PlatformString& GetIconFile() const noexcept { return options_.iconFileName; }
        void SetIconFile(const PlatformString& filename);

        // Window geometry
        void GetPosition(int* x, int* y) const;
        void SetPosition(int x, int y);

        void GetSize(int* width, int* height) const;
        void SetSize(int width, int height);

        void SetMinSize(int width, int height);
        void SetMaxSize(int width, int height);

        bool CanBeginResize() const noexcept;
        bool CanBeginDrag() const noexcept;
        void BeginWindowDrag();
        void BeginWindowResize(PhotinoWindowEdge edge) const;

        unsigned int GetScreenDpi() const;
        bool GetAllMonitors(GetAllMonitorsCallback callback, void* state) const noexcept;
        bool GetWindowMonitor(Monitor& monitor) const noexcept;

        // Window state
        void GetWindowState(PhotinoWindowState* state) const;
        void SetWindowState(const PhotinoWindowState state);

        void GetFullScreen(bool* fullScreen) const;
        void SetFullScreen(bool fullScreen);

        void GetMaximized(bool* isMaximized) const;
        void SetMaximized(bool maximized);

        void GetMinimized(bool* isMinimized) const;
        void SetMinimized(bool minimized);

        void GetResizable(bool* resizable) const;
        void SetResizable(bool resizable);

        void GetTopmost(bool* topmost) const;
        void SetTopmost(bool topmost);

        // Misc
        PhotinoDialog* GetDialog() const noexcept { return dialog_; }

        // Browser / Navigation / Messaging
        void GetTransparentEnabled(bool* enabled) const;
        void SetTransparentEnabled(bool enabled);

        void ClearBrowserAutoFill() const;

        void NavigateToString(const PlatformString& content) const;
        void NavigateToUrl(const PlatformString& url) const;

        // Delivers a message from native to the page bridge installed in the current document:
        // WebView2 posts it as a web message string, while macOS and Linux call the injected
        // __dispatchMessageCallback with the JSON-escaped text. Does nothing before a web view
        // is attached; must be called on the UI thread.
        void SendWebMessage(const PlatformString& message) const;

        // ExecuteScript runs script in the document the engine chooses at execution time and
        // reports the result through the per-call terminal callback: onCompleted is invoked
        // exactly once for an accepted operation, and after it returns Native never touches state
        // again. Must be called on the UI thread of the window (Windows STA/message-loop thread,
        // macOS main thread, Linux GTK main thread); the callback is invoked on that same thread,
        // and a call from another thread returns WrongThread before the platform WebView API is
        // called. The window must stay valid for the duration of the call. Returns Ok when the
        // operation is accepted (the callback follows, possibly before the call returns); any
        // other status is an immediate rejection with no callback, and state stays owned by the
        // caller.
        PhotinoScriptStatus ExecuteScript(const PlatformString& script,
            ScriptCompletedCallback onCompleted, void* state) noexcept;

        // Closes the per-window executor: completes every pending ExecuteScript operation with
        // Closed and rejects new ones until the instance is gone. The window close paths call it
        // before releasing the engine, so managed tasks finish at close and a late engine
        // completion becomes a no-op.
        void CloseJavaScriptExecutor() noexcept;

        bool AddCustomSchemeName(Utf8String scheme);

        void GetContextMenuEnabled(bool* enabled) const;
        void SetContextMenuEnabled(bool enabled);

        void GetZoomEnabled(bool* enabled) const;
        void SetZoomEnabled(bool enabled);

        void GetZoom(int* zoom) const;
        void SetZoom(int zoom);

        void GetDevToolsEnabled(bool* enabled) const;
        void SetDevToolsEnabled(bool enabled);

        void GetStatusBarEnabled(bool* enabled) const;
        void SetStatusBarEnabled(bool enabled);

        void GetBrowserAcceleratorKeysEnabled(bool* enabled) const;
        void SetBrowserAcceleratorKeysEnabled(bool enabled);

        void GetGeneralAutofillEnabled(bool* enabled) const;
        void SetGeneralAutofillEnabled(bool enabled);

        void GetPasswordAutosaveEnabled(bool* enabled) const;
        void SetPasswordAutosaveEnabled(bool enabled);

        void GetReputationCheckingRequired(bool* required) const;
        void SetReputationCheckingRequired(bool required);

        void GetGrantBrowserPermissions(bool* grant) const;
        const PlatformString& GetUserAgent() const noexcept { return options_.userAgent; }
        void GetMediaAutoplayEnabled(bool* enabled) const;
        void GetFileSystemAccessEnabled(bool* enabled) const;
        void GetWebSecurityEnabled(bool* enabled) const;
        void GetJavascriptClipboardAccessEnabled(bool* enabled) const;
        void GetMediaStreamEnabled(bool* enabled) const;
        void GetSmoothScrollingEnabled(bool* enabled) const;
        void GetIgnoreCertificateErrorsEnabled(bool* enabled) const;

        // Callback invokers
        void InvokeCreated() const;
        bool InvokeClosing() const noexcept;
        void InvokeClosed() const noexcept;
        void InvokeFocusIn() const noexcept;
        void InvokeFocusOut() const noexcept;
        void InvokeMove(int x, int y) const noexcept;
        void InvokeResize(int width, int height) const noexcept;
        void InvokeMaximized() const noexcept;
        void InvokeRestored() const noexcept;
        void InvokeMinimized() const noexcept;
        void InvokeFullScreenChanged(bool fullScreen) const noexcept;
        void InvokeStateChanged(PhotinoWindowState oldState, PhotinoWindowState newState) const noexcept;
        // All three strings are UTF-8 owned by the caller for the duration of the call; the platform
        // backend converts to UTF-8 before calling. origin is the serialized security origin of the
        // sending document ("null" for a confirmed opaque origin) or nullptr when the engine cannot
        // report one; see Photino.Callbacks.h.
        void InvokeWebMessageReceived(Utf8String message, Utf8String uri, Utf8String origin) const noexcept;
        void* InvokeCustomScheme(Utf8String url, int* numBytes, Utf8String* contentType) const noexcept;
        bool InvokeNavigationStarting(const PlatformString& uri) const noexcept;
        bool InvokeNewWindowRequested(const PlatformString& uri) const noexcept;
        void InvokeContentLoading(const PlatformString& uri) const noexcept;
        void InvokeContentLoaded(const PlatformString& uri) const noexcept;
        // uri may be nullptr when the platform has no reliable failing URL; errorDomain and
        // errorMessage are UTF-8 or nullptr and are only valid during the callback.
        void InvokeContentLoadFailed(const PlatformString* uri, Utf8String errorDomain, int64_t errorCode, Utf8String errorMessage) const noexcept;
        void InvokeWebViewAttachFailed(int errorCode) const noexcept;
        void InvokeZoomChanged(int zoom) const noexcept;
    };

} // namespace PhotinoX::Native