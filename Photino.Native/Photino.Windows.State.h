#pragma once

#ifdef _WIN32

#include "Photino.Geometry.h"
#include "Photino.Windows.WebView2Environment.h"

#include <WebView2.h>
#include <Windows.h>
#include <wil/com.h>

#include <memory>

namespace PhotinoX::Native
{
    // Asynchronous WebView2 calls report back after the call returns and can outlive the
    // window. The completing handler keeps a weak reference to this token: an expired token
    // means the window is gone and the result must be dropped instead of written into it.
    struct WebView2AttachToken final {};

    struct WindowsState
    {
        HWND hWnd = nullptr;

        std::shared_ptr<WebView2AttachToken> webView2AttachToken = std::make_shared<WebView2AttachToken>();

        wil::com_ptr<ICoreWebView2Environment> webViewEnvironment;
        wil::com_ptr<ICoreWebView2Controller> webViewController;
        wil::com_ptr<ICoreWebView2> webViewWindow;

        WebView2EnvironmentSharingKey webView2EnvironmentSharingKey;
        WebView2EnvironmentKey webView2EnvironmentKey;

        PlatformString scriptId;

        HICON ownedSmallIcon = nullptr;
        HICON ownedBigIcon = nullptr;

        WindowSizeLimits sizeLimits;
        int initialShowCommand = SW_SHOWDEFAULT;

        PhotinoWindowState initialWindowState = PhotinoWindowState::Normal;
        bool initialWindowStateApplied = false;

        bool isAlreadyShown = false;
        bool suppressWindowCallbacks = true;
        bool webViewInitialized = false;
        // Set once the first navigation has been issued. Until then there is no
        // document to reload, so the Set*Enabled methods must not reload: doing so
        // would discard a still-pending navigation.
        bool initialNavigationIssued = false;

        LONG_PTR fullScreenStyle = 0;
        WINDOWPLACEMENT fullScreenPlacement{sizeof(WINDOWPLACEMENT)};
        bool hasFullScreenRestoreState = false;
    };
}

#endif