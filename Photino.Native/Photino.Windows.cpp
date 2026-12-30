#include "Photino.h"
#include "Photino.JavaScriptExecutor.h"
#include "Photino.Dialog.h"
#include "Photino.Enums.h"
#include "Photino.Menu.Backend.h"
#include "Photino.Windows.Apartment.h"
#include "Photino.Windows.DarkMode.h"
#include "Photino.Windows.Menu.h"
#include "Photino.Windows.State.h"
#include "Photino.Application.h"

#include <algorithm>
#include <cassert>
#include <memory>

#include <Windows.h>

using namespace PhotinoX::Native;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam);

namespace
{
    constexpr LPCWSTR CLASS_NAME = L"PhotinoX";

    HINSTANCE g_hInstance = nullptr;

    Photino* GetPhotino(const HWND hwnd) noexcept
    {
        return reinterpret_cast<Photino*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

}

const HBRUSH darkBrush = CreateSolidBrush(RGB(0, 0, 0));
const HBRUSH lightBrush = CreateSolidBrush(RGB(255, 255, 255));

void Photino::Register()
{
    assert(GetModuleHandleW(nullptr));

    static std::once_flag flag;
    std::call_once(flag, []
    {
        const HINSTANCE hInstance = GetModuleHandleW(nullptr);

        InitDarkModeSupport();
        g_hInstance = hInstance;

        WNDCLASSEXW wcx{};
        wcx.cbSize = sizeof(WNDCLASSEXW);
        wcx.style = CS_HREDRAW | CS_VREDRAW;
        wcx.lpfnWndProc = WindowProc;
        wcx.hInstance = hInstance;
        wcx.hIcon = LoadIconW(hInstance, IDI_APPLICATION);
        wcx.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wcx.hbrBackground = IsDarkModeEnabled() ? darkBrush : lightBrush;
        wcx.lpszMenuName = nullptr;
        wcx.lpszClassName = CLASS_NAME;
        wcx.hIconSm = LoadIconW(hInstance, IDI_APPLICATION);

        if (!RegisterClassExW(&wcx) &&
            GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            std::abort();
        }

        const DPI_AWARENESS_CONTEXT previous =
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

        assert(previous != nullptr);
     });
}

Photino::Photino(PhotinoInitParams* initParams)
    : platform_(std::make_unique<WindowsState>()),
      javaScriptExecutor_(std::make_unique<JavaScriptExecutor>(*this))
{
    VerifySingleThreadedApartment();

    Register();

    assert(initParams);
    if (!initParams)
        std::abort();

    if (initParams->Size != sizeof(PhotinoInitParams) ||
        initParams->AbiVersion != PhotinoInitParams::NativeAbiVersion)
    {
        wchar_t msg[256];

        swprintf(
            msg,
            256,
            L"Window initial parameters ABI mismatch. Passed size: %i bytes, expected size: %zu bytes. Passed ABI version: %i, expected ABI version: %i.",
            initParams->Size,
            sizeof(PhotinoInitParams),
            initParams->AbiVersion,
            PhotinoInitParams::NativeAbiVersion);

        MessageBoxW(nullptr, msg, L"Native Initialization Failed", MB_OK);
        std::abort();
    }

    InitializeFromInitParams(initParams);

    platform_->initialWindowState = options_.windowState;
    options_.windowState = PhotinoWindowState::Normal;

    platform_->sizeLimits.minWidth = (std::max)(0, initParams->Geometry.MinWidth);
    platform_->sizeLimits.minHeight = (std::max)(0, initParams->Geometry.MinHeight);
    platform_->sizeLimits.maxWidth = (std::max)(0, initParams->Geometry.MaxWidth);
    platform_->sizeLimits.maxHeight = (std::max)(0, initParams->Geometry.MaxHeight);

    if (platform_->sizeLimits.maxWidth > 0 && platform_->sizeLimits.minWidth > platform_->sizeLimits.maxWidth)    platform_->sizeLimits.maxWidth = platform_->sizeLimits.minWidth;
    if (platform_->sizeLimits.maxHeight > 0 && platform_->sizeLimits.minHeight > platform_->sizeLimits.maxHeight) platform_->sizeLimits.maxHeight = platform_->sizeLimits.minHeight;

    if (initParams->Geometry.UseOsDefaultSize)
    {
        initParams->Geometry.Width = CW_USEDEFAULT;
        initParams->Geometry.Height = CW_USEDEFAULT;
    }
    else
    {
        if (initParams->Geometry.Width < 0) initParams->Geometry.Width = CW_USEDEFAULT;
        if (initParams->Geometry.Height < 0) initParams->Geometry.Height = CW_USEDEFAULT;
    }

    if (initParams->Geometry.UseOsDefaultLocation)
    {
        initParams->Geometry.Left = CW_USEDEFAULT;
        initParams->Geometry.Top = CW_USEDEFAULT;
    }

    if (options_.chromeless)
    {
        //CW_USEDEFAULT CAN NOT BE USED ON POPUP WINDOWS
        if (initParams->Geometry.Left == CW_USEDEFAULT && initParams->Geometry.Top == CW_USEDEFAULT) initParams->Geometry.CenterOnInitialize = true;
        if (initParams->Geometry.Left == CW_USEDEFAULT) initParams->Geometry.Left = 0;
        if (initParams->Geometry.Top == CW_USEDEFAULT) initParams->Geometry.Top = 0;
        if (initParams->Geometry.Height == CW_USEDEFAULT) initParams->Geometry.Height = 600;
        if (initParams->Geometry.Width == CW_USEDEFAULT) initParams->Geometry.Width = 800;
    }

    if (initParams->Geometry.Height > initParams->Geometry.MaxHeight && initParams->Geometry.MaxHeight > 0) initParams->Geometry.Height = initParams->Geometry.MaxHeight;
    if (initParams->Geometry.Height < initParams->Geometry.MinHeight && initParams->Geometry.MinHeight > 0) initParams->Geometry.Height = initParams->Geometry.MinHeight;
    if (initParams->Geometry.Width > initParams->Geometry.MaxWidth && initParams->Geometry.MaxWidth > 0) initParams->Geometry.Width = initParams->Geometry.MaxWidth;
    if (initParams->Geometry.Width < initParams->Geometry.MinWidth && initParams->Geometry.MinWidth > 0) initParams->Geometry.Width = initParams->Geometry.MinWidth;

    HWND ownerHwnd = initParams->Window.UseNativeWindowOwner && parent_ ? parent_->GetHwnd() : nullptr;

    const DWORD windowStyle = options_.chromeless ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    const DWORD extendedStyle = options_.transparentEnabled && options_.chromeless ? WS_EX_LAYERED : 0;

    assert(options_.chromeless == initParams->Window.Chromeless);

    //wprintf(L"Chromeless: %d, Transparent: %d, Style: 0x%08X, ExStyle: 0x%08X\n", options_.chromeless, options_.transparentEnabled, windowStyle, extendedStyle);

    int left = initParams->Geometry.Left;
    int top = initParams->Geometry.Top;
    int width = initParams->Geometry.Width;
    int height = initParams->Geometry.Height;

    ScaleInitialSize(left, top, width, height);

    HWND hWnd = CreateWindowExW(extendedStyle, CLASS_NAME, options_.windowTitle.c_str(), windowStyle,
                                left, top, width, height, // Window position and size
                                ownerHwnd,                // Parent window handle
                                nullptr,                  // Menu
                                g_hInstance,              // Instance handle
                                this                      // Additional application data
    );

    if (!hWnd)
        std::abort();

    assert(platform_->hWnd == hWnd);
    platform_->hWnd = hWnd;

    RefreshWindowIconsForDpi(0);

    if (initParams->Geometry.CenterOnInitialize)
        Center();

    switch (platform_->initialWindowState)
    {
    case PhotinoWindowState::Maximized:
        platform_->initialShowCommand = SW_SHOWMAXIMIZED;
        break;
    case PhotinoWindowState::Minimized:
        platform_->initialShowCommand = SW_SHOWMINIMIZED;
        break;
    default:
        platform_->initialShowCommand = SW_SHOWDEFAULT;
        break;
    }

    SetResizable(initParams->Geometry.Resizable);

    if (initParams->Geometry.Topmost)
        SetTopmost(true);

    dialog_ = new PhotinoDialog(this);

    suppressWindowStateCallbacks_ = true;

    // The menu belongs to the window from the start: it changes the client area, so installing
    // it before the first Show avoids a visible jump of the WebView2 child.
    ApplyMenuForWindow(this);

    if (initParams->Window.ShowOnInitialize)
    {
        Show();
        UpdateWindowState();
    }

    if (!EnsureWebViewAttached())
        std::abort();

    suppressWindowStateCallbacks_ = false;
    platform_->suppressWindowCallbacks = false;

    InvokeCreated();
}

Photino::~Photino()
{
    // A window closed outside the WM_DESTROY path must not leave pending script operations
    // behind: complete them with Closed before the native operation state goes away.
    CloseJavaScriptExecutor();

    // Nothing asynchronous may come back to a window that no longer exists.
    platform_->webView2AttachToken.reset();

    delete dialog_;
    dialog_ = nullptr;

    if (platform_->ownedSmallIcon)
    {
        DestroyIcon(platform_->ownedSmallIcon);
        platform_->ownedSmallIcon = nullptr;
    }

    if (platform_->ownedBigIcon)
    {
        DestroyIcon(platform_->ownedBigIcon);
        platform_->ownedBigIcon = nullptr;
    }

    Uninitialize();
}

LRESULT CALLBACK WindowProc(const HWND hwnd, const UINT uMsg, const WPARAM wParam, const LPARAM lParam)
{
    switch (uMsg)
    {

    case WM_NCCREATE:
    {
        const auto createStruct = reinterpret_cast<CREATESTRUCTW*>(lParam);
        if (!createStruct)
            return FALSE;

        auto photino = static_cast<Photino*>(createStruct->lpCreateParams);
        if (!photino)
            return FALSE;

        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(photino));

        photino->Platform().hWnd = hwnd;

        break;
    }

    case WM_CREATE: {
        EnableDarkMode(hwnd, true);
        if (IsDarkModeEnabled())
            RefreshNonClientArea(hwnd);
        return 0;
    }

    case WM_DPICHANGED:
    {
        //UINT dpiX = LOWORD(wParam);
        //UINT dpiY = HIWORD(wParam);

        const auto newWindowRect = reinterpret_cast<const RECT*>(lParam);

        SetWindowPos(
            hwnd,
            nullptr,
            newWindowRect->left,
            newWindowRect->top,
            newWindowRect->right - newWindowRect->left,
            newWindowRect->bottom - newWindowRect->top,
            SWP_NOZORDER | SWP_NOACTIVATE
            );

        if (const auto photino = GetPhotino(hwnd))
            photino->RefreshWindowIconsForDpi(LOWORD(wParam));

        return 0;
    }

    case WM_SETTINGCHANGE:
    {
        if (IsColorSchemeChange(lParam))
            SendMessageW(hwnd, WM_THEMECHANGED, 0, 0);

        return 0;
    }

    case WM_THEMECHANGED:
    {
        EnableDarkMode(hwnd, IsDarkModeEnabled());
        RefreshNonClientArea(hwnd);
        InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    }

    case WM_NCHITTEST:
    {
        const auto photino = GetPhotino(hwnd);
        if (photino)
        {
            const POINT cursor{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            LRESULT hitTest = HTNOWHERE;
            if (TryHitTestChromelessMenuBar(photino, cursor, hitTest))
                return hitTest;
        }

        break;
    }

    case WM_NCLBUTTONDBLCLK:
    {
        if (wParam == HTCAPTION)
        {
            const auto photino = GetPhotino(hwnd);
            if (photino && photino->IsChromeless())
            {
                if (photino->IsMaximized())
                    photino->Restore();
                else
                    photino->Maximize();

                return 0;
            }
        }

        break;
    }

    case WM_PAINT:
    {
        PAINTSTRUCT ps{};
        if (const HDC hdc = BeginPaint(hwnd, &ps))
        {
            // Fill the background with the current theme color
            FillRect(hdc, &ps.rcPaint, IsDarkModeEnabled() ? darkBrush : lightBrush);

            // Draw some text
            // SetBkMode(hdc, TRANSPARENT);
            // TextOut(hdc, 10, 10, L"Hello, World! (Dynamic Theme)", 31);

            EndPaint(hwnd, &ps);
        }
        return 0;
    }

    case WM_ACTIVATE:
    {
        auto photino = GetPhotino(hwnd);
        if (!photino)
            return 0;

        if (photino->Platform().suppressWindowCallbacks)
            return 0;

        if (LOWORD(wParam) == WA_INACTIVE)
        {
            photino->InvokeFocusOut();
        }
        else
        {
            photino->FocusWebView2();
            photino->InvokeFocusIn();
        }

        return 0;
    }

    case WM_COMMAND:
    {
        // A menu item reports 0 in the high word and an accelerator reports 1; anything else is
        // a control notification and not ours.
        if (HIWORD(wParam) > 1)
            break;

        auto photino = GetPhotino(hwnd);
        if (photino && HandleMenuCommand(photino, static_cast<int32_t>(LOWORD(wParam))))
            return 0;

        break;
    }

    case WM_INITMENUPOPUP:
    {
        // Navigation roles depend on the live WebView history/reload state: refresh them before
        // the popup is shown so the menu reflects whether Back, Forward and Reload are available.
        if (auto photino = GetPhotino(hwnd))
            RefreshNavigationRoleStates(*photino);

        return 0;
    }

    // Teardown order below: WM_CLOSE -> WM_DESTROY -> WM_NCDESTROY
    case WM_CLOSE:
    {
        auto photino = GetPhotino(hwnd);
        if (!photino)
            break;

        if (!PhotinoApplication::Instance().IsShuttingDown())
        {
            if (photino->InvokeClosing())
                return 0;
        }

        photino = nullptr;
        DestroyWindow(hwnd); // This will trigger WM_DESTROY and WM_NCDESTROY messages

        return 0;
    }

    case WM_DESTROY:
    {
        auto photino = GetPhotino(hwnd);
        if (photino)
        {
            photino->CloseWebView();
            photino->InvokeClosed();
        }

        return 0;
    }

    case WM_NCDESTROY:
    {
        auto photino = GetPhotino(hwnd);

        // The HMENU and the accelerator table belong to this window: release them before the
        // Photino object goes away.
        DestroyWindowMenu(photino);

        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);

        delete photino;
        return 0;
    }

    case WM_GETMINMAXINFO:
    {
        auto photino = GetPhotino(hwnd);
        if (photino)
            photino->ApplySizeLimits(*reinterpret_cast<MINMAXINFO*>(lParam));

        return 0;
    }

    case WM_WINDOWPOSCHANGED:
    {
        auto photino = GetPhotino(hwnd);
        if (photino)
            photino->UpdateWindowState();

        break;
    }

    case WM_SIZE:
    {
        auto photino = GetPhotino(hwnd);
        if (!photino) return 0;

        photino->UpdateWindowState();
        photino->RefitContent();

        if (photino->Platform().suppressWindowCallbacks)
            return 0;

        int width = 0, height = 0;
        photino->GetSize(&width, &height);
        photino->InvokeResize(width, height);

        return 0;
    }

    case WM_MOVE:
    {
        auto photino = GetPhotino(hwnd);
        if (!photino) return 0;

        if (photino->Platform().suppressWindowCallbacks)
            return 0;

        // photino->NotifyWebView2WindowMove();
        // photino->RefitContent();

        int x = 0, y = 0;
        photino->GetPosition(&x, &y);
        photino->InvokeMove(x, y);

        return 0;
    }

    }

    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}