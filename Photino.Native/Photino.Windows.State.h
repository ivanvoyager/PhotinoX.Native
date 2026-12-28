#pragma once

#ifdef _WIN32

#include "Photino.Geometry.h"
#include "Photino.Menu.Model.h"
#include "Photino.Windows.WebView2Environment.h"

#include <WebView2.h>
#include <Windows.h>
#include <wil/com.h>

#include <memory>
#include <unordered_map>
#include <vector>

namespace PhotinoX::Native
{
    // Asynchronous WebView2 calls report back after the call returns and can outlive the
    // window. The completing handler keeps a weak reference to this token: an expired token
    // means the window is gone and the result must be dropped instead of written into it.
    //
    // It also carries the thread the window was created on, because the whole scheme only works
    // while completions are delivered there: that is the thread which destroys the window and
    // resets the token, so no completion can run in the middle of ~Photino.
    struct WebView2AttachToken final
    {
        const DWORD ThreadId;

        explicit WebView2AttachToken(DWORD threadId) noexcept : ThreadId(threadId) {}
    };

    struct MenuItemLocation final
    {
        HMENU Parent = nullptr;
        UINT Position = 0;
        bool ShortcutText = false;
        bool TopLevelCommand = false; // the item is a one-item popup in the menu bar
    };

    // Mirrors the Linux chromeless settings shape. No public initialization parameter exists
    // for Windows yet: when one is added, fill this field from initParams in the window
    // constructor the same way the Linux backend does.
    struct ChromelessSettings
    {
        int ResizeBorderThickness = 8;
    };

    struct WindowsState
    {
        // --- window ---
        HWND hWnd = nullptr;

        HICON ownedSmallIcon = nullptr;
        HICON ownedBigIcon = nullptr;

        // --- geometry ---
        WindowSizeLimits sizeLimits;
        int initialShowCommand = SW_SHOWDEFAULT;

        ChromelessSettings chromelessSettings;

        // --- window state ---
        PhotinoWindowState initialWindowState = PhotinoWindowState::Normal;
        bool initialWindowStateApplied = false;

        bool isAlreadyShown = false;
        bool suppressWindowCallbacks = true;

        LONG_PTR fullScreenStyle = 0;
        WINDOWPLACEMENT fullScreenPlacement{sizeof(WINDOWPLACEMENT)};
        bool hasFullScreenRestoreState = false;

        // --- WebView2 ---
        std::shared_ptr<WebView2AttachToken> webView2AttachToken =
            std::make_shared<WebView2AttachToken>(GetCurrentThreadId());

        wil::com_ptr<ICoreWebView2Environment> webViewEnvironment;
        wil::com_ptr<ICoreWebView2Controller> webViewController;
        wil::com_ptr<ICoreWebView2> webViewWindow;

        WebView2EnvironmentSharingKey webView2EnvironmentSharingKey;
        WebView2EnvironmentKey webView2EnvironmentKey;

        // Id of the bridge script injected into every document (AddScriptToExecuteOnDocumentCreated).
        PlatformString injectedScriptId;

        bool webViewInitialized = false;

        // Set once the first navigation has been issued. Until then there is no document to
        // reload, so the Set*Enabled methods must not reload: doing so would discard a
        // still-pending navigation.
        bool initialNavigationIssued = false;

        // True while the WebView2 controller is hidden because the window is minimized.
        // Hide()/Initialize() keep the WebView rendering, so only our own hide is undone.
        bool webViewHiddenForMinimize = false;

        // First failure of the WebView2 attach sequence, S_OK while everything is fine. The
        // attach is asynchronous, so a broken environment or controller leaves a window without
        // content and no other trace; managed code reads it through Photino_GetWebViewAttachErrorCode
        // instead of getting an empty window with no reason.
        HRESULT webViewAttachErrorCode = S_OK;

        // --- menu ---
        // Menu installed through Photino_SetMenu. Empty means the window shows the
        // application menu instead.
        MenuModel menuModel;

        // Live Win32 menu of this window and its accelerators. The HMENU is per window on
        // purpose: a shared handle would be destroyed by the first window that closes.
        HMENU hMenu = nullptr;
        HACCEL hAccelerators = nullptr;

        // Parsed copy of the accelerator table. Keys pressed while WebView2 has focus never reach
        // the thread message loop, so TranslateAccelerator cannot see them; the WebView2 callback
        // matches them against this list instead of trying to read the HACCEL back.
        std::vector<ACCEL> accelerators;

        // Role of every commandId in the menu currently installed, so WM_COMMAND can tell a
        // framework role from a plain command without walking the model.
        std::unordered_map<int32_t, PhotinoMenuItemRole> menuRoles;

        // Position of every menu node in the live HMENU, so runtime state updates reach the
        // item without walking the model tree.
        std::unordered_map<int32_t, MenuItemLocation> menuItemLocations;
    };
}

#endif
