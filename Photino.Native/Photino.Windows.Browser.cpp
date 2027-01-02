#include "Photino.h"
#include "Photino.Memory.h"
#include "Photino.Strings.h"
#include "Photino.Windows.Menu.h"
#include "Photino.Windows.State.h"
#include "Photino.Windows.WebView2Environment.h"

#include <WebView2.h>
#include <Shlwapi.h>
#include <WebView2EnvironmentOptions.h>
#include <Windows.h>
#include <wrl.h>
#include <comdef.h>

#include <algorithm>
#include <cassert>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#pragma comment(lib, "Urlmon.lib")

using namespace Microsoft::WRL;
using namespace PhotinoX::Native;

namespace
{
    PlatformString g_webview2RuntimePath;
    bool g_allowWebView2RuntimeInstall = false;

    // WebView2 completes its asynchronous calls after they return, and the completion can
    // arrive when the window that started it is already destroyed. The handler only keeps a
    // weak token: Photino resets the owning pointer when it dies, and the expired token tells
    // the handler to drop the result instead of writing into freed memory.
    //
    // This works only because completions are delivered on the thread that created the window —
    // the same thread that destroys it. The token carries that thread id so the assumption is
    // checked instead of being implied.
    using WebView2AttachWeakToken = std::weak_ptr<const WebView2AttachToken>;

    // Locking keeps the token alive for the duration of the call: a token that is still
    // there means the window was alive when the check ran. A live token also means the
    // callback arrived on the thread that created the window and will destroy it.
    std::shared_ptr<const WebView2AttachToken> LockWebView2AttachToken(const WebView2AttachWeakToken& token) noexcept
    {
        const std::shared_ptr<const WebView2AttachToken> locked = token.lock();
        assert(!locked || locked->ThreadId == GetCurrentThreadId());
        return locked;
    }

    template <typename THandler, typename TResult>
    class WebView2CompletionHandler final
        : public RuntimeClass<RuntimeClassFlags<ClassicCom>, FtmBase, THandler>
    {
    public:
        WebView2CompletionHandler(WebView2AttachWeakToken token, std::function<HRESULT(HRESULT, TResult*)> callback)
            : token_(std::move(token))
            , callback_(std::move(callback))
        {
        }

        STDMETHOD(Invoke)(HRESULT result, TResult* value) override
        {
            const std::shared_ptr<const WebView2AttachToken> token = LockWebView2AttachToken(token_);
            if (!token || !callback_)
                return result;

            return callback_(result, value);
        }

    private:
        WebView2AttachWeakToken token_;
        std::function<HRESULT(HRESULT, TResult*)> callback_;
    };

    // Completion of CreateCoreWebView2Controller: the window got its WebView2 controller, or
    // the creation was aborted because the window was gone before it existed.
    ComPtr<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler> MakeControllerCompletedHandler(
        WebView2AttachWeakToken token, std::function<HRESULT(HRESULT, ICoreWebView2Controller*)> callback)
    {
        return Make<WebView2CompletionHandler<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler, ICoreWebView2Controller>>(
            std::move(token), std::move(callback));
    }

    // Completion of CreateCoreWebView2EnvironmentWithOptions: the environment is ready and
    // creating the controller is the next step.
    ComPtr<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler> MakeEnvironmentCompletedHandler(
        WebView2AttachWeakToken token, std::function<HRESULT(HRESULT, ICoreWebView2Environment*)> callback)
    {
        return Make<WebView2CompletionHandler<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler, ICoreWebView2Environment>>(
            std::move(token), std::move(callback));
    }

    // Completion of AddScriptToExecuteOnDocumentCreated. TResult is the pointee, so
    // "const wchar_t" makes the handler report the script id as LPCWSTR.
    ComPtr<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler> MakeScriptAddedCompletedHandler(
        WebView2AttachWeakToken token, std::function<HRESULT(HRESULT, const wchar_t*)> callback)
    {
        return Make<WebView2CompletionHandler<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler, const wchar_t>>(
            std::move(token), std::move(callback));
    }

    // Event handlers are subscribed on WebView2 objects, which can still hold a reference to the
    // handler while the window is being torn down. Keep the same weak-token guard as for
    // completion handlers: after the Photino object is gone, an event is dropped instead of
    // calling a stale `this`. A live token also means the event arrived on the window thread,
    // which is the thread that destroys the window and resets the token.
    template <typename THandler, typename TCallbackObject, typename... TArgs>
    ComPtr<THandler> MakeWebView2EventHandler(
        WebView2AttachWeakToken token,
        TCallbackObject* object,
        HRESULT (TCallbackObject::* method)(TArgs...))
    {
        return Callback<THandler>(
            [token, object, method](auto&&... args) -> HRESULT
            {
                const std::shared_ptr<const WebView2AttachToken> locked = LockWebView2AttachToken(token);
                if (!locked)
                    return S_OK;

                return (object->*method)(args...);
            });
    }

    // The first failure wins: the later steps fail because an earlier one already did.
    // E_ABORT means the window went away before the call completed, which is a cancellation and
    // not something to report.
    //
    // Recording and reporting happen together: the attach is asynchronous, so this callback is
    // the only moment at which managed code can learn that the window will stay empty.
    void RecordWebViewAttachErrorCode(Photino& window, HRESULT result) noexcept
    {
        WindowsState& platform = window.Platform();

        if (SUCCEEDED(result) || result == E_ABORT || platform.webViewAttachErrorCode != S_OK)
            return;

        platform.webViewAttachErrorCode = result;
        window.InvokeWebViewAttachFailed(static_cast<int>(result));
    }

    // Identifies the browser process an environment belongs to: WebView2 shares a process and
    // its cache only between windows with the same runtime path and the same user data folder.
    WebView2EnvironmentSharingKey BuildWebView2EnvironmentSharingKey(const PlatformString& runtimePath, const PlatformString& userDataFolder)
    {
        WebView2EnvironmentSharingKey key;
        key.runtimePath = runtimePath;
        key.userDataFolder = userDataFolder;
        return key;
    }

    // Describes how a shared environment must be configured. Browser arguments and custom
    // schemes are fixed at creation, so a second window with the same sharing key but a
    // different environment key is a conflict: the configuration that started first wins.
    WebView2EnvironmentKey BuildWebView2EnvironmentKey(const PlatformString& additionalBrowserArguments, const std::vector<PlatformString>& customSchemeNames)
    {
        WebView2EnvironmentKey key;

        key.additionalBrowserArguments = additionalBrowserArguments;
        key.customSchemes.reserve(customSchemeNames.size());

        for (const auto& scheme : customSchemeNames)
        {
            if (scheme.empty())
                continue;

            WebView2CustomSchemeKey schemeKey;
            schemeKey.name = scheme;
            schemeKey.hasAuthorityComponent = true;
            schemeKey.treatAsSecure = true;

            key.customSchemes.push_back(std::move(schemeKey));
        }

        Normalize(key);
        return key;
    }

} // namespace

void Photino::GetTransparentEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.transparentEnabled;

    if (!platform_->hWnd || !platform_->webViewController)
        return;

    const LONG_PTR extendedStyle = GetWindowLongPtrW(platform_->hWnd, GWL_EXSTYLE);
    const bool windowTransparent = (extendedStyle & WS_EX_LAYERED) != 0;

    wil::com_ptr<ICoreWebView2Controller2> controller2;
    if (FAILED(platform_->webViewController->QueryInterface(&controller2)) || !controller2)
        return;

    COREWEBVIEW2_COLOR backgroundColor{};
    if (FAILED(controller2->get_DefaultBackgroundColor(&backgroundColor)))
        return;

    *enabled = windowTransparent && backgroundColor.A == 0;
}

void Photino::SetTransparentEnabled(const bool enabled)
{
    assert(platform_->hWnd);
    assert(platform_->webViewController);
    if (!platform_->hWnd || !platform_->webViewController)
        return;

    if (enabled)
    {
        if (!options_.chromeless)
            return;

        const LONG_PTR extendedStyle = GetWindowLongPtrW(platform_->hWnd, GWL_EXSTYLE);

        if ((extendedStyle & WS_EX_LAYERED) == 0)
            return;
    }

    wil::com_ptr<ICoreWebView2Controller2> controller2;
    if (FAILED(platform_->webViewController->QueryInterface(&controller2)) || !controller2)
        return;

    COREWEBVIEW2_COLOR backgroundColor{};
    if (FAILED(controller2->get_DefaultBackgroundColor(&backgroundColor)))
        return;

    backgroundColor.A = enabled ? 0 : 255;
    if (FAILED(controller2->put_DefaultBackgroundColor(backgroundColor)))
        return;

    options_.transparentEnabled = enabled;
    RedrawWindow(platform_->hWnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void Photino::ClearBrowserAutoFill() const
{
    if (!platform_->webViewWindow) return;

    auto webview15 = platform_->webViewWindow.try_query<ICoreWebView2_15>();
    if (!webview15)
        return;

    wil::com_ptr<ICoreWebView2Profile> profile;
    HRESULT hr = webview15->get_Profile(&profile);
    if (FAILED(hr) || !profile)
        return;

    auto profile2 = profile.try_query<ICoreWebView2Profile2>();
    if (!profile2)
        return;

    COREWEBVIEW2_BROWSING_DATA_KINDS dataKinds =
        COREWEBVIEW2_BROWSING_DATA_KINDS_GENERAL_AUTOFILL |
        COREWEBVIEW2_BROWSING_DATA_KINDS_PASSWORD_AUTOSAVE;

    hr = profile2->ClearBrowsingData(dataKinds,
                                     Callback<ICoreWebView2ClearBrowsingDataCompletedHandler>(
                                         [](HRESULT error) -> HRESULT
                                         {
                                             assert(SUCCEEDED(error));
                                             return S_OK;
                                         })
                                         .Get());
    assert(SUCCEEDED(hr));
}

/*
 * The htmlContent parameter may not be larger than 2 MB (2 * 1024 * 1024 bytes) in total size.
 * The origin of the new page is about:blank.
 */
void Photino::NavigateToString(const PlatformString& content) const
{
    assert(platform_->webViewWindow);
    if (!platform_->webViewWindow) return;

    const HRESULT hr = platform_->webViewWindow->NavigateToString(content.c_str());
    assert(SUCCEEDED(hr));
}

void Photino::NavigateToUrl(const PlatformString& url) const
{
    assert(platform_->webViewWindow);
    if (!platform_->webViewWindow || url.empty()) return;

    const HRESULT hr = platform_->webViewWindow->Navigate(url.c_str());
    assert(SUCCEEDED(hr));
}

void Photino::SendWebMessage(const PlatformString& message) const
{
    assert(platform_->webViewWindow);
    if (!platform_->webViewWindow) return;

    const HRESULT hr = platform_->webViewWindow->PostWebMessageAsString(message.c_str());
    assert(SUCCEEDED(hr));
}

void Photino::GetContextMenuEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.contextMenuEnabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings->get_AreDefaultContextMenusEnabled(&value)))
        *enabled = (value == TRUE);
}

void Photino::SetContextMenuEnabled(const bool enabled)
{
    options_.contextMenuEnabled = enabled;
    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    const HRESULT hr = settings->put_AreDefaultContextMenusEnabled(enabled ? TRUE : FALSE);
    if (FAILED(hr)) return;

    ReloadWebView();
}

void Photino::GetZoomEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.zoomEnabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings->get_IsZoomControlEnabled(&value)))
        *enabled = (value == TRUE);
}

void Photino::SetZoomEnabled(const bool enabled)
{
    const bool previousEnabled = options_.zoomEnabled;
    options_.zoomEnabled = enabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
    {
        options_.zoomEnabled = previousEnabled;
        return;
    }

    const auto settings5 = settings.try_query<ICoreWebView2Settings5>();

    // Zoom settings only take effect from the next navigation, so the already loaded page
    // keeps its current user zoom until it is reloaded; skip the reload when the settings
    // already match the requested value.
    BOOL zoomControl = FALSE;
    const bool hasZoomControl = SUCCEEDED(settings->get_IsZoomControlEnabled(&zoomControl));
    BOOL pinchZoom = FALSE;
    const bool hasPinchZoom = settings5 && SUCCEEDED(settings5->get_IsPinchZoomEnabled(&pinchZoom));
    if (hasZoomControl && (zoomControl == TRUE) == enabled &&
        (!hasPinchZoom || (pinchZoom == TRUE) == enabled))
        return;

    const HRESULT hr = settings->put_IsZoomControlEnabled(enabled ? TRUE : FALSE);
    if (FAILED(hr))
    {
        options_.zoomEnabled = previousEnabled;
        return;
    }

    if (settings5)
    {
        const HRESULT pinchHr = settings5->put_IsPinchZoomEnabled(enabled ? TRUE : FALSE);
        if (FAILED(pinchHr))
        {
            // Do not leave the two settings half applied: restore the previous value and skip
            // the reload so the page keeps its current user zoom until the next call.
            settings->put_IsZoomControlEnabled(hasZoomControl ? zoomControl : (previousEnabled ? TRUE : FALSE));
            options_.zoomEnabled = previousEnabled;
            return;
        }
    }

    ReloadWebView();
}

void Photino::GetZoom(int* zoom) const
{
    assert(zoom);
    if (!zoom) return;

    *zoom = options_.zoom;

    if (!platform_->webViewController) return;

    double rawValue = 0.0;
    if (FAILED(platform_->webViewController->get_ZoomFactor(&rawValue))) return;

    rawValue = (rawValue * 100.0) + 0.5; // rounding
    *zoom = static_cast<int>(rawValue);
}

void Photino::SetZoom(int zoom)
{
    if (zoom < 25)
        zoom = 25;
    else if (zoom > 500)
        zoom = 500;

    options_.zoom = zoom;

    assert(platform_->webViewController);
    if (!platform_->webViewController) return;

    double newZoom = static_cast<double>(zoom) / 100.0;
    const HRESULT hr = platform_->webViewController->put_ZoomFactor(newZoom);
    assert(SUCCEEDED(hr));

    // put_ZoomFactor does not raise ZoomFactorChanged, so the programmatic change is reported
    // here from the applied value (WebView2 may normalize an out-of-range factor).
    if (SUCCEEDED(hr))
    {
        double appliedValue = newZoom;
        if (FAILED(platform_->webViewController->get_ZoomFactor(&appliedValue)))
            appliedValue = newZoom;
        NotifyZoomChanged(static_cast<int>((appliedValue * 100.0) + 0.5));
    }
}

void Photino::GetDevToolsEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.devToolsEnabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings->get_AreDevToolsEnabled(&value)))
        *enabled = (value == TRUE);
}

void Photino::SetDevToolsEnabled(const bool enabled)
{
    options_.devToolsEnabled = enabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    HRESULT hr = settings->put_AreDevToolsEnabled(enabled ? TRUE : FALSE);
    if (FAILED(hr)) return;

    ReloadWebView();
}

void Photino::GetStatusBarEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.statusBarEnabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings->get_IsStatusBarEnabled(&value)))
        *enabled = (value == TRUE);
}

void Photino::SetStatusBarEnabled(const bool enabled)
{
    options_.statusBarEnabled = enabled;

    if (!platform_->webViewWindow) return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings) return;

    HRESULT hr = settings->put_IsStatusBarEnabled(enabled ? TRUE : FALSE);
    if (FAILED(hr)) return;

    ReloadWebView();
}

void Photino::GetBrowserAcceleratorKeysEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled)
        return;

    *enabled = options_.browserAcceleratorKeysEnabled;
    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings3 = settings.try_query<ICoreWebView2Settings3>();
    if (!settings3)
        return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings3->get_AreBrowserAcceleratorKeysEnabled(&value)))
        *enabled = value == TRUE;
}

void Photino::SetBrowserAcceleratorKeysEnabled(const bool enabled)
{
    options_.browserAcceleratorKeysEnabled = enabled;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;

    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings3 = settings.try_query<ICoreWebView2Settings3>();

    if (!settings3)
        return;

    const HRESULT hr = settings3->put_AreBrowserAcceleratorKeysEnabled(enabled ? TRUE : FALSE);
    assert(SUCCEEDED(hr));
    if (FAILED(hr))
        return;

    ReloadWebView();
}

void Photino::GetGeneralAutofillEnabled(bool* enabled) const
{
    assert(enabled);

    if (!enabled)
        return;

    *enabled = options_.generalAutofillEnabled;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;

    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings4 = settings.try_query<ICoreWebView2Settings4>();

    if (!settings4)
        return;

    BOOL value = FALSE;

    if (SUCCEEDED(settings4->get_IsGeneralAutofillEnabled(&value)))
        *enabled = value == TRUE;
}

void Photino::SetGeneralAutofillEnabled(const bool enabled)
{
    options_.generalAutofillEnabled = enabled;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings4 = settings.try_query<ICoreWebView2Settings4>();
    if (!settings4)
        return;

    const HRESULT hr = settings4->put_IsGeneralAutofillEnabled(enabled ? TRUE : FALSE);
    assert(SUCCEEDED(hr));
}

void Photino::GetPasswordAutosaveEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled)
        return;

    *enabled = options_.passwordAutosaveEnabled;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings4 = settings.try_query<ICoreWebView2Settings4>();
    if (!settings4)
        return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings4->get_IsPasswordAutosaveEnabled(&value)))
        *enabled = value == TRUE;
}

void Photino::SetPasswordAutosaveEnabled(const bool enabled)
{
    options_.passwordAutosaveEnabled = enabled;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings4 = settings.try_query<ICoreWebView2Settings4>();
    if (!settings4)
        return;

    const HRESULT hr = settings4->put_IsPasswordAutosaveEnabled(enabled ? TRUE : FALSE);
    assert(SUCCEEDED(hr));
}

void Photino::GetReputationCheckingRequired(bool* required) const
{
    assert(required);
    if (!required)
        return;

    *required = options_.reputationCheckingRequired;
    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings8 = settings.try_query<ICoreWebView2Settings8>();
    if (!settings8)
        return;

    BOOL value = FALSE;
    if (SUCCEEDED(settings8->get_IsReputationCheckingRequired(&value)))
        *required = value == TRUE;
}

void Photino::SetReputationCheckingRequired(const bool required)
{
    options_.reputationCheckingRequired = required;

    if (!platform_->webViewWindow)
        return;

    wil::com_ptr<ICoreWebView2Settings> settings;
    if (FAILED(platform_->webViewWindow->get_Settings(&settings)) || !settings)
        return;

    const auto settings8 = settings.try_query<ICoreWebView2Settings8>();
    if (!settings8)
        return;

    const HRESULT hr = settings8->put_IsReputationCheckingRequired(required ? TRUE : FALSE);
    assert(SUCCEEDED(hr));
    if (FAILED(hr))
        return;

    ReloadWebView();
}


void Photino::GetGrantBrowserPermissions(bool* grant) const
{
    assert(grant);
    if (!grant) return;

    *grant = options_.grantBrowserPermissions;
}

void Photino::GetMediaAutoplayEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.mediaAutoplayEnabled;
}

void Photino::GetFileSystemAccessEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.fileSystemAccessEnabled;
}

void Photino::GetWebSecurityEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.webSecurityEnabled;
}

void Photino::GetJavascriptClipboardAccessEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.javascriptClipboardAccessEnabled;
}

void Photino::GetMediaStreamEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.mediaStreamEnabled;
}

void Photino::GetSmoothScrollingEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.smoothScrollingEnabled;
}

void Photino::GetIgnoreCertificateErrorsEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.ignoreCertificateErrorsEnabled;
}

PlatformString Photino::BuildStartupString() const
{
    // TODO: Implement special startup strings.
    // https://peter.sh/experiments/chromium-command-line-switches/
    // https://learn.microsoft.com/en-us/dotnet/api/microsoft.web.webview2.core.corewebview2environmentoptions.additionalbrowserarguments?view=webview2-dotnet-1.0.1938.49&viewFallbackFrom=webview2-dotnet-1.0.1901.177view%3Dwebview2-1.0.1901.177
    // https://www.chromium.org/developers/how-tos/run-chromium-with-flags/
    // Add together all 7 special startup strings, plus the generic one passed by the user to make one big string. Try not to duplicate anything. Separate with spaces.

    PlatformString startupString;

    if (!options_.userAgent.empty())
    {
        PlatformString userAgent = options_.userAgent;
        std::ranges::replace(userAgent, L'"', L'\'');
        startupString += L"--user-agent=\"" + userAgent + L"\" ";
    }

    if (options_.mediaAutoplayEnabled)
        startupString += L"--autoplay-policy=no-user-gesture-required ";

    if (options_.fileSystemAccessEnabled)
        startupString += L"--allow-file-access-from-files ";

    if (!options_.webSecurityEnabled)
        startupString += L"--disable-web-security ";

    if (options_.javascriptClipboardAccessEnabled)
        startupString += L"--enable-javascript-clipboard-access ";

    if (options_.mediaStreamEnabled)
        startupString += L"--enable-usermedia-screen-capturing ";

    if (!options_.smoothScrollingEnabled)
        startupString += L"--disable-smooth-scrolling ";

    if (options_.ignoreCertificateErrorsEnabled)
        startupString += L"--ignore-certificate-errors ";

    if (!options_.browserControlInitParameters.empty())
    {
        if (!startupString.empty() && startupString.back() != L' ')
            startupString += L' ';
        startupString += options_.browserControlInitParameters; // e.g.--hide-scrollbars
    }

    return startupString;
}

HRESULT Photino::CompleteWebViewInitialization()
{
    assert(!platform_->webViewInitialized);
    if (platform_->webViewInitialized)
        return S_OK;

    platform_->webViewInitialized = true;

    // Settings must be applied before the first navigation. They take effect for
    // it, and the setters skip their reload while initialNavigationIssued is
    // false - reloading here would discard the navigation started below before it
    // has committed.
    if (options_.transparentEnabled == true)
        SetTransparentEnabled(true);

    if (options_.zoom != 100)
        SetZoom(options_.zoom);

    if (!options_.startUrl.empty())
    {
        NavigateToUrl(options_.startUrl);
    }
    else if (!options_.startString.empty())
    {
        NavigateToString(options_.startString);
    }
    else
    {
        MessageBoxW(nullptr, L"Neither StartUrl nor StartString was specified", L"Native Initialization Failed", MB_OK);
        std::abort();
    }

    platform_->initialNavigationIssued = true;

    RefitContent();

    if (platform_->isAlreadyShown)
        FocusWebView2();

    return S_OK;
}

HRESULT Photino::HandleScriptAddedOnDocumentCreated(HRESULT result, LPCWSTR id)
{
    // A failed injection costs the window its window.external bridge, so it is recorded as an
    // attach failure as well. Same rule as the completions above: the failure is reported, not
    // shown — a dialog from a callback would block the UI thread.
    if (FAILED(result))
    {
        RecordWebViewAttachErrorCode(*this, result);
        return result;
    }

    platform_->injectedScriptId = id ? id : L"";

    return CompleteWebViewInitialization();
}

HRESULT Photino::HandleWebMessageReceivedCore(ICoreWebView2WebMessageReceivedEventArgs* args)
{
    if (!args) return E_POINTER;

    wil::unique_cotaskmem_string message;
    HRESULT hr = args->TryGetWebMessageAsString(&message);
    if (FAILED(hr))
        return hr;

    wil::unique_cotaskmem_string sourceUri;
    hr = args->get_Source(&sourceUri);
    if (FAILED(hr))
        return hr;

    // WebView2 does not expose the sending frame's security origin to the message callback and
    // get_Source() is only a document URL, so the origin is reported as unknown. The strings arrive
    // as UTF-16, so they are converted to UTF-8 here.
    const std::string utf8Message = ToUtf8String(message ? PlatformString(message.get()) : PlatformString());
    const std::string utf8Uri = ToUtf8String(
        sourceUri && sourceUri.get()[0] ? PlatformString(sourceUri.get()) : PlatformString(L"about:blank"));
    InvokeWebMessageReceived(utf8Message.c_str(), utf8Uri.c_str(), nullptr);

    return S_OK;
}

// WebView2 raises CoreWebView2.WebMessageReceived only for the main document; a message from an
// iframe is delivered to that frame's own WebMessageReceived. Both sources run this one path.
HRESULT Photino::HandleWebMessageReceived(ICoreWebView2* webview, ICoreWebView2WebMessageReceivedEventArgs* args)
{
    if (!webview) return E_POINTER;
    return HandleWebMessageReceivedCore(args);
}

HRESULT Photino::HandleFrameWebMessageReceived(ICoreWebView2Frame* frame, ICoreWebView2WebMessageReceivedEventArgs* args)
{
    if (!frame) return E_POINTER;
    return HandleWebMessageReceivedCore(args);
}

HRESULT Photino::SubscribeFrame(ICoreWebView2Frame* frame)
{
    if (!frame) return E_POINTER;

    // The subscription belongs to the frame, not to its document: an iframe navigation keeps the
    // frame and its handler, so messages are neither lost nor duplicated. The attach token makes
    // the handler a no-op once the window has gone away.
    wil::com_ptr<ICoreWebView2Frame2> frame2;
    if (FAILED(frame->QueryInterface(IID_PPV_ARGS(&frame2))) || !frame2)
        return S_OK; // WebView2 runtime without frame web messages

    EventRegistrationToken webMessageToken = {};
    if (FAILED(frame2->add_WebMessageReceived(
            MakeWebView2EventHandler<ICoreWebView2FrameWebMessageReceivedEventHandler>(
                platform_->webView2AttachToken, this, &Photino::HandleFrameWebMessageReceived)
                .Get(),
            &webMessageToken)))
        return S_OK;

    // An iframe created inside another frame raises FrameCreated on its parent frame, not on the
    // WebView2, so nested frames are subscribed from the frame that created them.
    EventRegistrationToken childFrameToken = {};
    bool hasChildFrameSubscription = false;
    wil::com_ptr<ICoreWebView2Frame7> frame7;
    if (SUCCEEDED(frame->QueryInterface(IID_PPV_ARGS(&frame7))) && frame7)
    {
        hasChildFrameSubscription = SUCCEEDED(frame7->add_FrameCreated(
            MakeWebView2EventHandler<ICoreWebView2FrameChildFrameCreatedEventHandler>(
                platform_->webView2AttachToken, this, &Photino::HandleChildFrameCreated)
                .Get(),
            &childFrameToken));
    }

    // Release both handlers when the frame itself is destroyed. The destroyed callback takes the
    // frame from its sender argument, so it keeps no reference to the frame it is attached to.
    EventRegistrationToken destroyedToken = {};
    if (FAILED(frame->add_Destroyed(
            Callback<ICoreWebView2FrameDestroyedEventHandler>(
                [webMessageToken, childFrameToken, hasChildFrameSubscription](
                    ICoreWebView2Frame* destroyedFrame, IUnknown*) -> HRESULT
                {
                    if (!destroyedFrame) return S_OK;

                    wil::com_ptr<ICoreWebView2Frame2> destroyedFrame2;
                    if (SUCCEEDED(destroyedFrame->QueryInterface(IID_PPV_ARGS(&destroyedFrame2))) && destroyedFrame2)
                        destroyedFrame2->remove_WebMessageReceived(webMessageToken);

                    if (hasChildFrameSubscription)
                    {
                        wil::com_ptr<ICoreWebView2Frame7> destroyedFrame7;
                        if (SUCCEEDED(destroyedFrame->QueryInterface(IID_PPV_ARGS(&destroyedFrame7))) && destroyedFrame7)
                            destroyedFrame7->remove_FrameCreated(childFrameToken);
                    }
                    return S_OK;
                }).Get(),
            &destroyedToken)))
    {
        // Without the Destroyed subscription the handlers could not be released with the frame, so
        // the frame stays unsubscribed instead of leaving a handler that nothing removes.
        if (hasChildFrameSubscription)
            frame7->remove_FrameCreated(childFrameToken);
        frame2->remove_WebMessageReceived(webMessageToken);
    }

    return S_OK;
}

HRESULT Photino::HandleFrameCreated(ICoreWebView2* webview, ICoreWebView2FrameCreatedEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    wil::com_ptr<ICoreWebView2Frame> frame;
    if (FAILED(args->get_Frame(&frame)) || !frame)
        return S_OK;

    return SubscribeFrame(frame.get());
}

HRESULT Photino::HandleChildFrameCreated(ICoreWebView2Frame* parent, ICoreWebView2FrameCreatedEventArgs* args)
{
    if (!parent || !args) return E_POINTER;

    wil::com_ptr<ICoreWebView2Frame> frame;
    if (FAILED(args->get_Frame(&frame)) || !frame)
        return S_OK;

    return SubscribeFrame(frame.get());
}

HRESULT Photino::HandleNavigationStarting(ICoreWebView2* webview, ICoreWebView2NavigationStartingEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    wil::unique_cotaskmem_string uri;
    HRESULT hr = args->get_Uri(&uri);
    if (FAILED(hr))
        return hr;

    PlatformString navigationUri = uri.get() && uri.get()[0] ? PlatformString(uri.get()) : PlatformString(L"about:blank");

    if (InvokeNavigationStarting(navigationUri))
    {
        hr = args->put_Cancel(TRUE);
        if (FAILED(hr))
            return hr;
    }

    return S_OK;
}

HRESULT Photino::HandleNewWindowRequested(ICoreWebView2* webview, ICoreWebView2NewWindowRequestedEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    wil::unique_cotaskmem_string uri;
    HRESULT hr = args->get_Uri(&uri);
    if (FAILED(hr))
        return hr;

    PlatformString requestedUri = uri.get() && uri.get()[0] ? PlatformString(uri.get()) : PlatformString(L"about:blank");

    InvokeNewWindowRequested(requestedUri);

    // PhotinoX does not create browser-controlled popup windows.
    // Applications can handle this event and open the URI externally if needed.
    hr = args->put_Handled(TRUE);
    if (FAILED(hr))
        return hr;

    return S_OK;
}

HRESULT Photino::HandleContentLoading(ICoreWebView2* webview, ICoreWebView2ContentLoadingEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    // The internal error page is not content the application asked to load: it must not raise
    // ContentLoading. The failure itself is reported through ContentLoadFailed.
    BOOL isErrorPage = FALSE;
    if (SUCCEEDED(args->get_IsErrorPage(&isErrorPage)) && isErrorPage)
        return S_OK;

    wil::unique_cotaskmem_string sourceUri;
    HRESULT hr = webview->get_Source(&sourceUri);
    if (FAILED(hr))
        return hr;

    InvokeContentLoading(sourceUri && sourceUri.get()[0] ? PlatformString(sourceUri.get()) : PlatformString(L"about:blank"));

    return S_OK;
}

HRESULT Photino::HandleNavigationCompleted(ICoreWebView2* webview, ICoreWebView2NavigationCompletedEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    BOOL isSuccess = FALSE;
    HRESULT hr = args->get_IsSuccess(&isSuccess);
    if (FAILED(hr))
        return hr;

    if (!isSuccess)
    {
        // Cancelled and superseded navigations report OPERATION_CANCELED / CONNECTION_ABORTED and
        // are not load failures. Everything else is reported through ContentLoadFailed with the
        // original WebErrorStatus (UNKNOWN is possible for real failures).
        COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
        if (SUCCEEDED(args->get_WebErrorStatus(&status)) &&
            status != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED &&
            status != COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED)
        {
            wil::unique_cotaskmem_string sourceUri;
            PlatformString uri;
            const PlatformString* uriPtr = nullptr;
            if (SUCCEEDED(webview->get_Source(&sourceUri)) && sourceUri && sourceUri.get()[0])
            {
                uri = PlatformString(sourceUri.get());
                uriPtr = &uri;
            }

            InvokeContentLoadFailed(uriPtr, "CoreWebView2.WebErrorStatus", static_cast<int64_t>(status), nullptr);
        }

        return S_OK;
    }

    // Zoom can change during a navigation (per-site zoom, or the reset that follows changing
    // ZoomEnabled) without raising ZoomFactorChanged; report what the engine actually applied.
    if (platform_->webViewController)
    {
        double rawValue = 0.0;
        if (SUCCEEDED(platform_->webViewController->get_ZoomFactor(&rawValue)))
            NotifyZoomChanged(static_cast<int>((rawValue * 100.0) + 0.5));
    }

    wil::unique_cotaskmem_string sourceUri;
    hr = webview->get_Source(&sourceUri);
    if (FAILED(hr))
        return hr;

    InvokeContentLoaded(sourceUri && sourceUri.get()[0] ? PlatformString(sourceUri.get()) : PlatformString(L"about:blank"));

    return S_OK;
}

HRESULT Photino::HandleWebResourceRequested(ICoreWebView2* webview, ICoreWebView2WebResourceRequestedEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    wil::com_ptr<ICoreWebView2WebResourceRequest> request;
    HRESULT hr = args->get_Request(&request);
    if (FAILED(hr)) return hr;
    if (!request) return E_POINTER;

    wil::unique_cotaskmem_string uri;
    hr = request->get_Uri(&uri);
    if (FAILED(hr)) return hr;
    if (!uri) return E_POINTER;

    PlatformString uriString(uri.get());
    size_t colonPos = uriString.find(L':');

    if (colonPos == PlatformString::npos || colonPos == 0)
        return S_OK;

    PlatformString scheme = uriString.substr(0, colonPos);

    if (!customSchemeCallback_ || !IsCustomSchemeRegistered(scheme))
        return S_OK;

    std::string uriUtf8 = ToUtf8String(uriString);

    int numBytes = 0;
    Utf8String contentType = nullptr;
    void* responseData = InvokeCustomScheme(uriUtf8.c_str(), &numBytes, &contentType);

    if (!platform_->webViewEnvironment)
    {
        FreeMemory(responseData);
        FreeString(const_cast<char*>(contentType));
        return E_POINTER;
    }

    HRESULT responseResult = S_OK;
    if (!responseData || numBytes <= 0)
    {
        wil::com_ptr<IStream> emptyStream;
        emptyStream.attach(SHCreateMemStream(nullptr, 0));

        if (!emptyStream)
        {
            FreeMemory(responseData);
            FreeString(const_cast<char*>(contentType));
            return E_OUTOFMEMORY;
        }

        wil::com_ptr<ICoreWebView2WebResourceResponse> response;
        responseResult = platform_->webViewEnvironment->CreateWebResourceResponse(
            emptyStream.get(),
            404,
            L"Not Found",
            nullptr,
            &response);

        if (SUCCEEDED(responseResult))
            responseResult = args->put_Response(response.get());
    }
    else
    {
        PlatformString headers;

        if (contentType && *contentType)
            headers = L"Content-Type: " + ToPlatformString(contentType);

        wil::com_ptr<IStream> dataStream;
        dataStream.attach(SHCreateMemStream(static_cast<const BYTE*>(responseData), static_cast<UINT>(numBytes)));

        if (dataStream)
        {
            wil::com_ptr<ICoreWebView2WebResourceResponse> response;
            responseResult = platform_->webViewEnvironment->CreateWebResourceResponse(
                dataStream.get(),
                200,
                L"OK",
                headers.empty() ? nullptr : headers.c_str(),
                &response);

            if (SUCCEEDED(responseResult))
                responseResult = args->put_Response(response.get());
        }
        else
        {
            responseResult = E_OUTOFMEMORY;
        }
    }

    FreeMemory(responseData);
    FreeString(const_cast<char*>(contentType));

    return responseResult;
}

HRESULT Photino::HandlePermissionRequested(ICoreWebView2* webview, ICoreWebView2PermissionRequestedEventArgs* args)
{
    if (!webview || !args) return E_POINTER;

    if (options_.grantBrowserPermissions)
        return args->put_State(COREWEBVIEW2_PERMISSION_STATE_ALLOW);

    return S_OK;
}

HRESULT Photino::HandleAcceleratorKeyPressed(ICoreWebView2Controller* sender,
                                             ICoreWebView2AcceleratorKeyPressedEventArgs* args)
{
    (void)sender;

    if (!args) return E_POINTER;

    COREWEBVIEW2_KEY_EVENT_KIND kind = COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN;
    if (FAILED(args->get_KeyEventKind(&kind))) return S_OK;

    if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN &&
        kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN)
        return S_OK;

    UINT virtualKey = 0;
    if (FAILED(args->get_VirtualKey(&virtualKey))) return S_OK;

    // The modifiers are not part of the event: WebView2 reports the key and lets the host read
    // the state of the modifier keys.
    const bool control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

    // A held key arrives again with WasKeyDown already set: the command must run once, while the
    // repeat still belongs to the menu and not to the browser.
    COREWEBVIEW2_PHYSICAL_KEY_STATUS physicalStatus{};
    const bool repeat = SUCCEEDED(args->get_PhysicalKeyStatus(&physicalStatus)) && physicalStatus.WasKeyDown != FALSE;

    if (!PhotinoX::Native::PostMenuAccelerator(this, static_cast<WORD>(virtualKey), control, alt, shift, repeat))
        return S_OK;

    // Claim the key, otherwise WebView2 runs its own handler on it: Ctrl+Shift+I would open the
    // browser inspector instead of the menu item.
    return args->put_Handled(TRUE);
}

HRESULT Photino::HandleZoomFactorChanged(ICoreWebView2Controller* sender, IUnknown* args)
{
    (void)args;

    ICoreWebView2Controller* controller = sender ? sender : platform_->webViewController.get();
    if (!controller)
        return S_OK;

    double rawValue = 100.0;
    if (FAILED(controller->get_ZoomFactor(&rawValue)))
        return S_OK;

    NotifyZoomChanged(static_cast<int>((rawValue * 100.0) + 0.5));

    return S_OK;
}

HRESULT Photino::HandleWebViewControllerCreated(HRESULT result, ICoreWebView2Controller* controller)
{
    // The failure is only reported to the caller and to the attach state: this runs inside a
    // WebView2 completion callback, where a modal message box would block the UI thread.
    if (FAILED(result))
    {
        RecordWebViewAttachErrorCode(*this, result);
        return result;
    }

    if (!controller) return E_POINTER;

    HRESULT hr = controller->QueryInterface(&platform_->webViewController);
    if (FAILED(hr)) return hr;

    // Keep the WebView rendering while its parent window remains hidden.
    hr = platform_->webViewController->put_IsVisible(TRUE);
    if (FAILED(hr)) return hr;

    hr = platform_->webViewController->get_CoreWebView2(&platform_->webViewWindow);
    if (FAILED(hr)) return hr;
    if (!platform_->webViewWindow) return E_POINTER;

    // The startup zoom is applied below as part of initialization and is not a change to
    // report; starting from it keeps the first ZoomChanged tied to a real change.
    lastReportedZoom_ = options_.zoom;

    hr = ApplyWebView2Settings();
    if (FAILED(hr))
        return hr;

    EventRegistrationToken webMessageToken;
    hr = platform_->webViewWindow->add_WebMessageReceived(
        MakeWebView2EventHandler<ICoreWebView2WebMessageReceivedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleWebMessageReceived)
            .Get(),
        &webMessageToken);
    if (FAILED(hr)) return hr;

    // Messages from an iframe never reach CoreWebView2.WebMessageReceived: they are raised on the
    // frame's own event, so every frame is subscribed when WebView2 creates it.
    wil::com_ptr<ICoreWebView2_4> webview4;
    if (SUCCEEDED(platform_->webViewWindow->QueryInterface(IID_PPV_ARGS(&webview4))) && webview4)
    {
        EventRegistrationToken frameCreatedToken;
        hr = webview4->add_FrameCreated(
            MakeWebView2EventHandler<ICoreWebView2FrameCreatedEventHandler>(
                platform_->webView2AttachToken, this, &Photino::HandleFrameCreated)
                .Get(),
            &frameCreatedToken);
        if (FAILED(hr)) return hr;
    }

    EventRegistrationToken navigationStartingToken;
    hr = platform_->webViewWindow->add_NavigationStarting(
        MakeWebView2EventHandler<ICoreWebView2NavigationStartingEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleNavigationStarting)
            .Get(),
        &navigationStartingToken);
    if (FAILED(hr)) return hr;

    EventRegistrationToken newWindowRequestedToken;
    hr = platform_->webViewWindow->add_NewWindowRequested(
        MakeWebView2EventHandler<ICoreWebView2NewWindowRequestedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleNewWindowRequested)
            .Get(),
        &newWindowRequestedToken);
    if (FAILED(hr)) return hr;

    EventRegistrationToken contentLoadingToken;
    hr = platform_->webViewWindow->add_ContentLoading(
        MakeWebView2EventHandler<ICoreWebView2ContentLoadingEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleContentLoading)
            .Get(),
        &contentLoadingToken);
    if (FAILED(hr)) return hr;

    EventRegistrationToken navigationCompletedToken;
    hr = platform_->webViewWindow->add_NavigationCompleted(
        MakeWebView2EventHandler<ICoreWebView2NavigationCompletedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleNavigationCompleted)
            .Get(),
        &navigationCompletedToken);
    if (FAILED(hr)) return hr;

    wil::com_ptr<ICoreWebView2_22> webview22;
    hr = platform_->webViewWindow->QueryInterface(IID_PPV_ARGS(&webview22));
    if (SUCCEEDED(hr) && webview22)
    {
        hr = webview22->AddWebResourceRequestedFilterWithRequestSourceKinds(
            L"*",
            COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL,
            COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL);
    }
    else
    {
        hr = platform_->webViewWindow->AddWebResourceRequestedFilter(
            L"*",
            COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    }
    if (FAILED(hr)) return hr;

    EventRegistrationToken webResourceRequestedToken;
    hr = platform_->webViewWindow->add_WebResourceRequested(
        MakeWebView2EventHandler<ICoreWebView2WebResourceRequestedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleWebResourceRequested)
            .Get(),
        &webResourceRequestedToken);
    if (FAILED(hr)) return hr;

    EventRegistrationToken permissionRequestedToken;
    hr = platform_->webViewWindow->add_PermissionRequested(
        MakeWebView2EventHandler<ICoreWebView2PermissionRequestedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandlePermissionRequested)
            .Get(),
        &permissionRequestedToken);
    if (FAILED(hr)) return hr;

    // Menu accelerators: while the page has focus the keys belong to the WebView2 window, which
    // lives in another process, so the thread message loop never sees them.
    EventRegistrationToken acceleratorKeyPressedToken;
    hr = platform_->webViewController->add_AcceleratorKeyPressed(
        MakeWebView2EventHandler<ICoreWebView2AcceleratorKeyPressedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleAcceleratorKeyPressed)
            .Get(),
        &acceleratorKeyPressedToken);
    if (FAILED(hr)) return hr;

    // Zoom changes from user input and from SetZoom all arrive here, so managed code sees the
    // same value that GetZoom reports.
    EventRegistrationToken zoomFactorChangedToken;
    hr = platform_->webViewController->add_ZoomFactorChanged(
        MakeWebView2EventHandler<ICoreWebView2ZoomFactorChangedEventHandler>(
            platform_->webView2AttachToken, this, &Photino::HandleZoomFactorChanged)
            .Get(),
        &zoomFactorChangedToken);
    if (FAILED(hr)) return hr;

    hr = platform_->webViewWindow->AddScriptToExecuteOnDocumentCreated(
        L"window.external = { sendMessage: function(message) { window.chrome.webview.postMessage(message); }, receiveMessage: function(callback) { window.chrome.webview.addEventListener('message', function(e) { callback(e.data); }); } };",
        MakeScriptAddedCompletedHandler(
            platform_->webView2AttachToken,
            [this](HRESULT scriptResult, const wchar_t* scriptId)
            {
                return HandleScriptAddedOnDocumentCreated(scriptResult, scriptId);
            })
            .Get());
    if (FAILED(hr)) return hr;

    // The window may already be minimized while the controller is being created.
    UpdateWebViewVisibilityForWindowState();

    return S_OK;
}

HRESULT Photino::HandleWebViewEnvironmentCreated(HRESULT result, ICoreWebView2Environment* environment)
{
    // Same rule as the controller completion: no dialog from a callback, the failure goes back
    // to the caller and into the attach state.
    if (FAILED(result))
    {
        RecordWebViewAttachErrorCode(*this, result);
        return result;
    }

    if (!environment)
        return E_POINTER;

    Microsoft::WRL::ComPtr<ICoreWebView2Environment> environmentToUse;

    WebView2EnvironmentCache::Result cacheResult = WebView2EnvironmentCache::Instance().Store(
        platform_->webView2EnvironmentSharingKey, platform_->webView2EnvironmentKey, environment, environmentToUse);

    if (cacheResult == WebView2EnvironmentCache::Result::Conflict)
    {
        // The one error worth a dialog: the developer must see it, and this is a configuration
        // mistake rather than a race with a window being destroyed.
        MessageBoxW(
            platform_->hWnd,
            L"Conflicting WebView2 environment configuration for the same runtime path and user data folder.",
            L"Error configuring webview",
            MB_OK);

        return E_FAIL;
    }

    assert(environmentToUse);
    if (!environmentToUse)
        return E_POINTER;

    HRESULT hr = environmentToUse->QueryInterface(&platform_->webViewEnvironment);
    if (FAILED(hr))
        return hr;

    hr = environmentToUse->CreateCoreWebView2Controller(
        platform_->hWnd,
        MakeControllerCompletedHandler(
            platform_->webView2AttachToken,
            [this](HRESULT controllerResult, ICoreWebView2Controller* controller)
            {
                return HandleWebViewControllerCreated(controllerResult, controller);
            })
            .Get());

    // A rejected call never reaches the completion handler, so this is the only place the
    // failure shows up. It is recorded and returned, never shown.
    if (FAILED(hr))
        RecordWebViewAttachErrorCode(*this, hr);

    return hr;
}

//https://learn.microsoft.com/en-us/microsoft-edge/webview2/reference/winrt/microsoft_web_webview2_core/corewebview2customschemeregistration?view=webview2-winrt-1.0.4022.49
//https://learn.microsoft.com/ru-ru/microsoft-edge/webview2/reference/win32/icorewebview2environmentoptions4?view=webview2-1.0.4078.44
HRESULT Photino::ConfigureCustomSchemeRegistrations(ICoreWebView2EnvironmentOptions* options) const
{
    if (!options)
        return E_POINTER;

    if (platform_->webView2EnvironmentKey.customSchemes.empty())
        return S_OK;

    ComPtr<ICoreWebView2EnvironmentOptions4> options4;
    HRESULT hr = options->QueryInterface(IID_PPV_ARGS(&options4));
    if (FAILED(hr))
        return hr;

    std::vector<ComPtr<CoreWebView2CustomSchemeRegistration>> registrations;
    std::vector<ICoreWebView2CustomSchemeRegistration*> rawRegistrations;

    registrations.reserve(platform_->webView2EnvironmentKey.customSchemes.size());
    rawRegistrations.reserve(platform_->webView2EnvironmentKey.customSchemes.size());

    for (const auto& scheme : platform_->webView2EnvironmentKey.customSchemes)
    {
        if (scheme.name.empty())
            continue;

        auto registration = Make<CoreWebView2CustomSchemeRegistration>(scheme.name.c_str());
        if (!registration)
            return E_OUTOFMEMORY;

        hr = registration->put_HasAuthorityComponent(scheme.hasAuthorityComponent ? TRUE : FALSE);
        if (FAILED(hr))
            return hr;

        hr = registration->put_TreatAsSecure(scheme.treatAsSecure ? TRUE : FALSE);
        if (FAILED(hr))
            return hr;

        rawRegistrations.push_back(registration.Get());
        registrations.push_back(std::move(registration));
    }

    if (rawRegistrations.empty())
        return S_OK;

    return options4->SetCustomSchemeRegistrations(
        static_cast<UINT32>(rawRegistrations.size()),
        rawRegistrations.data());
}

HRESULT Photino::ApplyWebView2Settings()
{
    assert(platform_->webViewWindow);
    if (!platform_->webViewWindow)
        return E_POINTER;

    wil::com_ptr<ICoreWebView2Settings> settings;
    HRESULT hr = platform_->webViewWindow->get_Settings(&settings);

    if (FAILED(hr))
        return hr;

    if (!settings)
        return E_POINTER;

    hr = settings->put_AreHostObjectsAllowed(TRUE);
    if (FAILED(hr))
        return hr;

    hr = settings->put_IsScriptEnabled(TRUE);
    if (FAILED(hr))
        return hr;

    hr = settings->put_AreDefaultScriptDialogsEnabled(TRUE);
    if (FAILED(hr))
        return hr;

    hr = settings->put_IsWebMessageEnabled(TRUE);
    if (FAILED(hr))
        return hr;

    //SetContextMenuEnabled
    hr = settings->put_AreDefaultContextMenusEnabled(options_.contextMenuEnabled ? TRUE : FALSE);
    if (FAILED(hr))
        return hr;

    //SetZoomEnabled
    hr = settings->put_IsZoomControlEnabled(options_.zoomEnabled ? TRUE : FALSE);
    if (FAILED(hr))
        return hr;

    if (const auto settings5 = settings.try_query<ICoreWebView2Settings5>())
        settings5->put_IsPinchZoomEnabled(options_.zoomEnabled ? TRUE : FALSE);

    //SetDevToolsEnabled
    hr = settings->put_AreDevToolsEnabled(options_.devToolsEnabled ? TRUE : FALSE);
    if (FAILED(hr))
        return hr;

    //SetStatusBarEnabled
    hr = settings->put_IsStatusBarEnabled(options_.statusBarEnabled ? TRUE : FALSE);
    if (FAILED(hr))
        return hr;

    const auto settings3 = settings.try_query<ICoreWebView2Settings3>();

    if (settings3)
    {
        hr = settings3->put_AreBrowserAcceleratorKeysEnabled(options_.browserAcceleratorKeysEnabled ? TRUE : FALSE);

        if (FAILED(hr))
            return hr;
    }

    const auto settings4 = settings.try_query<ICoreWebView2Settings4>();

    if (settings4)
    {
        hr = settings4->put_IsGeneralAutofillEnabled(options_.generalAutofillEnabled ? TRUE : FALSE);

        if (FAILED(hr))
            return hr;

        hr = settings4->put_IsPasswordAutosaveEnabled(options_.passwordAutosaveEnabled ? TRUE : FALSE);

        if (FAILED(hr))
            return hr;
    }

    const auto settings8 = settings.try_query<ICoreWebView2Settings8>();

    if (settings8)
    {
        hr = settings8->put_IsReputationCheckingRequired(options_.reputationCheckingRequired ? TRUE : FALSE);

        if (FAILED(hr))
            return hr;
    }

    return S_OK;
}

void Photino::AttachWebView()
{
    PlatformString startupString = BuildStartupString();
    PlatformString userDataFolder = options_.userDataFolder;

    platform_->webView2EnvironmentSharingKey = BuildWebView2EnvironmentSharingKey(g_webview2RuntimePath, userDataFolder);
    platform_->webView2EnvironmentKey = BuildWebView2EnvironmentKey(startupString, customSchemeNames_);

    Microsoft::WRL::ComPtr<ICoreWebView2Environment> cachedEnvironment;

    WebView2EnvironmentCache::Result cacheResult = WebView2EnvironmentCache::Instance().TryGet(
        platform_->webView2EnvironmentSharingKey, platform_->webView2EnvironmentKey, cachedEnvironment);

    if (cacheResult == WebView2EnvironmentCache::Result::Conflict)
    {
        MessageBoxW(
            platform_->hWnd,
            L"AttachWebView: Conflicting WebView2 environment configuration for the same runtime path and user data folder.",
            L"Error configuring webview",
            MB_OK | MB_ICONERROR);

        return;
    }

    if (cacheResult == WebView2EnvironmentCache::Result::Hit)
    {
        HRESULT hr = cachedEnvironment->QueryInterface(&platform_->webViewEnvironment);
        if (FAILED(hr))
        {
            _com_error err(hr);
            MessageBoxW(platform_->hWnd, err.ErrorMessage(), L"AttachWebView: Error getting cached webview environment", MB_OK);
            return;
        }

        hr = cachedEnvironment->CreateCoreWebView2Controller(
            platform_->hWnd,
            MakeControllerCompletedHandler(
                platform_->webView2AttachToken,
                [this](HRESULT controllerResult, ICoreWebView2Controller* controller)
                {
                    return HandleWebViewControllerCreated(controllerResult, controller);
                })
                .Get());

        if (FAILED(hr))
        {
            _com_error err(hr);
            MessageBoxW(platform_->hWnd, err.ErrorMessage(), L"AttachWebView: Error creating webview controller", MB_OK);
        }

        return;
    }

    // Existing create-new-environment path continues here.
    assert(cacheResult == WebView2EnvironmentCache::Result::Miss);

    auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
    if (!options)
    {
        MessageBoxW(platform_->hWnd, L"AttachWebView: Failed to allocate WebView2 environment options.", L"Error configuring webview", MB_OK);
        return;
    }

    if (!startupString.empty())
    {
        HRESULT hr = options->put_AdditionalBrowserArguments(startupString.c_str());
        if (FAILED(hr))
        {
            _com_error err(hr);
            MessageBoxW(platform_->hWnd, err.ErrorMessage(), L"AttachWebView: Error configuring webview", MB_OK);
            return;
        }
    }

    HRESULT hr = ConfigureCustomSchemeRegistrations(options.Get());
    if (FAILED(hr))
    {
        _com_error err(hr);
        MessageBoxW(platform_->hWnd, err.ErrorMessage(), L"AttachWebView: Error configuring custom schemes", MB_OK);
        return;
    }

    PCWSTR runtimePath = g_webview2RuntimePath.empty() ? nullptr : g_webview2RuntimePath.c_str();
    PCWSTR userDataFolderPath = userDataFolder.empty() ? nullptr : userDataFolder.c_str();

    HRESULT envResult = CreateCoreWebView2EnvironmentWithOptions(runtimePath, userDataFolderPath, options.Get(),
                        MakeEnvironmentCompletedHandler(
                            platform_->webView2AttachToken,
                            [this](HRESULT environmentResult, ICoreWebView2Environment* environment)
                            {
                                return HandleWebViewEnvironmentCreated(environmentResult, environment);
                            })
                        .Get());

    if (FAILED(envResult))
    {
        _com_error err(envResult);
        LPCTSTR errMsg = err.ErrorMessage();
        MessageBoxW(platform_->hWnd, errMsg, L"AttachWebView: Error instantiating webview", MB_OK);
    }
}

void Photino::UpdateWebViewVisibilityForWindowState() noexcept
{
    if (!platform_->hWnd || !platform_->webViewController)
        return;

    if (IsMinimized())
    {
        if (platform_->webViewHiddenForMinimize)
            return;

        if (SUCCEEDED(platform_->webViewController->put_IsVisible(FALSE)))
            platform_->webViewHiddenForMinimize = true;
        return;
    }

    // Hide()/Initialize() keep the WebView rendering; restore visibility only for a
    // controller hidden by our own minimize, and only while the window is actually visible.
    if (!platform_->webViewHiddenForMinimize || !IsVisible())
        return;

    if (SUCCEEDED(platform_->webViewController->put_IsVisible(TRUE)))
        platform_->webViewHiddenForMinimize = false;
}

void Photino::RefitContent() const
{
    if (!platform_->webViewController || !platform_->hWnd)
        return;

    RECT bounds{};
    if (!GetClientRect(platform_->hWnd, &bounds))
        return;

    /*BOOL webViewVisible = FALSE;
    RECT webViewBounds{};

    HRESULT visibleResult = platform_->webViewController->get_IsVisible(&webViewVisible);
    HRESULT boundsResult = platform_->webViewController->get_Bounds(&webViewBounds);
    assert(SUCCEEDED(visibleResult));
    assert(SUCCEEDED(boundsResult));

    auto str = "WebView2 visible: " + std::to_string(webViewVisible) +
        ", bounds: " +
        std::to_string(webViewBounds.left) + "," +
        std::to_string(webViewBounds.top) + " " +
        std::to_string(webViewBounds.right - webViewBounds.left) + "x" +
        std::to_string(webViewBounds.bottom - webViewBounds.top);*/

    HRESULT hr = platform_->webViewController->put_Bounds(bounds);
    assert(SUCCEEDED(hr));

    /*visibleResult = platform_->webViewController->get_IsVisible(&webViewVisible);
    boundsResult = platform_->webViewController->get_Bounds(&webViewBounds);
    assert(SUCCEEDED(visibleResult));
    assert(SUCCEEDED(boundsResult));

    auto str1 = "WebView2 visible: " + std::to_string(webViewVisible) +
        ", bounds: " +
        std::to_string(webViewBounds.left) + "," +
        std::to_string(webViewBounds.top) + " " +
        std::to_string(webViewBounds.right - webViewBounds.left) + "x" +
        std::to_string(webViewBounds.bottom - webViewBounds.top);*/
}

void Photino::FocusWebView2() const
{
    if (platform_->webViewController)
    {
        platform_->webViewController->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }
}

void Photino::NotifyWebView2WindowMove() const
{
    if (platform_->webViewController)
    {
        // MessageBox(nullptr, L"NotifyWebView2WindowMove() was called!", L"", MB_OK);
        platform_->webViewController->NotifyParentWindowPositionChanged();
    }
}

bool Photino::CanReloadWebView() const
{
    // Both conditions matter: without a document there is nothing to fetch again, and without a
    // live controller there is nobody to ask. A window whose WebView2 never attached fails the
    // second one, so the Reload item is greyed out instead of doing nothing.
    return platform_->initialNavigationIssued && platform_->webViewWindow != nullptr;
}

void Photino::ReloadWebView() const
{
    if (!CanReloadWebView())
        return;

    HRESULT hr = platform_->webViewWindow->Reload();
    assert(SUCCEEDED(hr));
}

bool Photino::CanGoBack() const
{
    if (!platform_->webViewWindow)
        return false;

    BOOL canGoBack = FALSE;
    const HRESULT hr = platform_->webViewWindow->get_CanGoBack(&canGoBack);
    assert(SUCCEEDED(hr));
    return SUCCEEDED(hr) && canGoBack != FALSE;
}

void Photino::GoBack() const
{
    if (!CanGoBack())
        return;

    const HRESULT hr = platform_->webViewWindow->GoBack();
    assert(SUCCEEDED(hr));
}

bool Photino::CanGoForward() const
{
    if (!platform_->webViewWindow)
        return false;

    BOOL canGoForward = FALSE;
    const HRESULT hr = platform_->webViewWindow->get_CanGoForward(&canGoForward);
    assert(SUCCEEDED(hr));
    return SUCCEEDED(hr) && canGoForward != FALSE;
}

void Photino::GoForward() const
{
    if (!CanGoForward())
        return;

    const HRESULT hr = platform_->webViewWindow->GoForward();
    assert(SUCCEEDED(hr));
}

PlatformString Photino::GetCurrentUrl() const
{
    if (!platform_->webViewWindow)
        return {};

    wil::unique_cotaskmem_string sourceUri;
    const HRESULT hr = platform_->webViewWindow->get_Source(&sourceUri);
    assert(SUCCEEDED(hr));

    if (FAILED(hr) || !sourceUri || !sourceUri.get()[0])
        return {};

    return PlatformString(sourceUri.get());
}

bool Photino::CanOpenDevTools() const
{
    // Dev tools can be switched off at runtime, and a window whose WebView2 never attached has no
    // browser to open them in; both leave the role with nothing to do.
    return options_.devToolsEnabled && platform_->webViewWindow != nullptr;
}

void Photino::OpenDevTools() const
{
    // WebView2 has no way to close the DevTools window, so the role only opens: a second
    // activation brings the window that is already open to the front. Closing it through Win32
    // was considered and rejected — WebView2 shares one browser process between windows that pass
    // the same user data folder (WebView2EnvironmentCache), so a DevTools window found by process
    // id cannot be attributed to this web view.
    if (!CanOpenDevTools())
        return;

    const HRESULT hr = platform_->webViewWindow->OpenDevToolsWindow();
    assert(SUCCEEDED(hr));
}

void Photino::CloseWebView()
{
    // Pending script operations complete before the engine is released: the state is freed here
    // and any completion WebView2 still delivers during Close becomes a no-op.
    CloseJavaScriptExecutor();

    // The WebView controls are being released: invalidate the token first so queued events or
    // completions see that the window no longer has a WebView and return without touching it.
    platform_->webView2AttachToken.reset();

    if (platform_->webViewWindow != nullptr)
    {
        platform_->webViewWindow->Stop();
        platform_->webViewWindow = nullptr;
    }

    if (platform_->webViewController != nullptr)
    {
        platform_->webViewController->Close();
        platform_->webViewController = nullptr;
    }

    if (platform_->webViewEnvironment != nullptr)
    {
        platform_->webViewEnvironment = nullptr;
    }

    platform_->webViewInitialized = false;
    platform_->initialNavigationIssued = false;
    platform_->webViewHiddenForMinimize = false;
    platform_->injectedScriptId.clear();
}

bool Photino::RegisterCustomSchemeName(const PlatformString& scheme)
{
    return !platform_->webViewEnvironment &&
           !platform_->webViewController &&
           !platform_->webViewWindow &&
           !platform_->webViewInitialized;
}

bool Photino::EnsureWebViewAttached()
{
    if (platform_->webViewController)
        return true;

    if (g_webview2RuntimePath.empty() && !EnsureWebView2RuntimeAvailable())
        return false;

    AttachWebView();
    return true;
}

int Photino::GetWebViewAttachErrorCode() const noexcept
{
    return static_cast<int>(platform_->webViewAttachErrorCode);
}

void Photino::SetWebView2RuntimePath(const PlatformString& pathToWebView2)
{
    g_webview2RuntimePath = pathToWebView2;
}

void Photino::SetWebView2RuntimeInstallAllowed(bool allowed)
{
    g_allowWebView2RuntimeInstall = allowed;
}

const char* Photino::GetWebView2RuntimeVersion()
{
    thread_local std::string version;
    PlatformString platformVersion;

    if (!TryGetWebView2RuntimeVersion(platformVersion))
    {
        version.clear();
        return nullptr;
    }

    version = ToUtf8String(platformVersion);
    return version.empty() ? nullptr : version.c_str();
}

bool Photino::TryGetWebView2RuntimeVersion(PlatformString& version)
{
    version.clear();

    PCWSTR runtimePath = g_webview2RuntimePath.empty() ? nullptr : g_webview2RuntimePath.c_str();

    LPWSTR versionInfo = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(runtimePath, &versionInfo);

    if (SUCCEEDED(hr) && versionInfo)
        version = versionInfo;

    if (versionInfo)
        CoTaskMemFree(versionInfo);

    return !version.empty();
}

bool Photino::IsWebView2RuntimeAvailable()
{
    PCWSTR runtimePath = g_webview2RuntimePath.empty() ? nullptr : g_webview2RuntimePath.c_str();

    LPWSTR versionInfo = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(runtimePath, &versionInfo);

    const bool available = SUCCEEDED(hr) && versionInfo && *versionInfo;

    if (versionInfo)
        CoTaskMemFree(versionInfo);

    return available;
}

bool Photino::EnsureWebView2RuntimeAvailable()
{
    if (IsWebView2RuntimeAvailable())
        return true;

    if (!g_allowWebView2RuntimeInstall)
        return false;

    return InstallWebView2() && IsWebView2RuntimeAvailable();
}

bool Photino::InstallWebView2()
{
    const wchar_t* srcUrl = L"https://go.microsoft.com/fwlink/p/?LinkId=2124703";

    wchar_t tempPath[MAX_PATH]{};

    DWORD tempPathLength = GetTempPathW(_countof(tempPath), tempPath);
    if (tempPathLength == 0 || tempPathLength >= _countof(tempPath))
        return false;

    wchar_t tempFile[MAX_PATH]{};
    if (GetTempFileNameW(tempPath, L"wv2", 0, tempFile) == 0)
        return false;

    std::wstring destFile(tempFile);
    destFile += L".exe";

    DeleteFileW(tempFile);

    if (URLDownloadToFileW(nullptr, srcUrl, destFile.c_str(), 0, nullptr) != S_OK)
    {
        DeleteFileW(destFile.c_str());
        return false;
    }

    std::wstring command = L"\"" + destFile + L"\"";
    std::vector commandLine(command.begin(), command.end());
    commandLine.push_back(L'\0');

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};

    BOOL success = CreateProcessW(
        nullptr,            // No module name (use command line)
        commandLine.data(), // Command line
        nullptr,            // Process handle not inheritable
        nullptr,            // Thread handle not inheritable
        FALSE,              // Set handle inheritance to FALSE
        0,                  // No creation flags
        nullptr,            // Use parent's environment block
        nullptr,            // Use parent's starting directory
        &si,                // Pointer to STARTUPINFO structure
        &pi);               // Pointer to PROCESS_INFORMATION structure

    if (!success)
    {
        DeleteFileW(destFile.c_str());
        return false;
    }

    DWORD waitResult = WaitForSingleObject(pi.hProcess, INFINITE);

    DWORD exitCode = 0;
    BOOL gotExitCode = waitResult == WAIT_OBJECT_0 &&
                       GetExitCodeProcess(pi.hProcess, &exitCode);

    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);

    DeleteFileW(destFile.c_str());

    return gotExitCode && exitCode == 0;
}