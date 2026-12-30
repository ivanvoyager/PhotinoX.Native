#include "Photino.Export.h"
#include "Photino.Strings.h"
#include "Photino.h"

#include <cassert>

using namespace PhotinoX::Native;

extern "C"
{
    // Runs JavaScript in the document the engine picks at execution time and reports the result
    // through the per-call terminal callback. Added in ABI 13. Must be called on the UI thread
    // that owns the window (the Windows STA/message-loop thread, the macOS main thread or the
    // Linux GTK main thread); onCompleted is invoked on that same thread. Wrappers marshal calls
    // there through the application dispatcher; a direct call from another thread is not
    // supported and is rejected with PhotinoScriptStatus::WrongThread before the platform WebView
    // API is called. The instance pointer must remain valid for the duration of the call;
    // WrongThread protects a live window from a wrong-thread call and does not make a destroyed
    // pointer callable. Returns PhotinoScriptStatus_Ok (0) when the operation is accepted:
    // onCompleted is invoked exactly once regardless of the outcome (resultJson for Ok,
    // exceptionJson for JavaScriptException and a diagnostic message for NotSupported; both are
    // null for Closed and NotAvailable), possibly before this call returns, and after it returns
    // Native never touches state again. Any other return value is an immediate rejection: no
    // callback is invoked and state stays owned by the caller.
    PHOTINO_EXPORT int Photino_ExecuteScript(Photino* instance, Utf8String script,
        const ScriptCompletedCallback onCompleted, void* state)
    {
        assert(instance);
        if (!instance || !script || !onCompleted)
            return static_cast<int>(PhotinoScriptStatus::InvalidArgument);

        return static_cast<int>(instance->ExecuteScript(ToPlatformString(script), onCompleted, state));
    }

    PHOTINO_EXPORT void Photino_GetTransparentEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetTransparentEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetTransparentEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetTransparentEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_ClearBrowserAutoFill(const Photino* instance)
    {
        assert(instance);
        if (!instance) return;

        instance->ClearBrowserAutoFill();
    }


    PHOTINO_EXPORT void Photino_NavigateToString(const Photino* instance, Utf8String content)
    {
        assert(instance);
        if (!instance || !content) return;

        instance->NavigateToString(ToPlatformString(content));
    }

    PHOTINO_EXPORT void Photino_NavigateToUrl(const Photino* instance, Utf8String url)
    {
        assert(instance);
        if (!instance || !url) return;

        instance->NavigateToUrl(ToPlatformString(url));
    }


    PHOTINO_EXPORT bool Photino_CanGoBack(const Photino* instance)
    {
        assert(instance);
        if (!instance) return false;

        return instance->CanGoBack();
    }

    PHOTINO_EXPORT bool Photino_CanGoForward(const Photino* instance)
    {
        assert(instance);
        if (!instance) return false;

        return instance->CanGoForward();
    }

    PHOTINO_EXPORT void Photino_GoBack(const Photino* instance)
    {
        assert(instance);
        if (!instance) return;

        instance->GoBack();
    }

    PHOTINO_EXPORT void Photino_GoForward(const Photino* instance)
    {
        assert(instance);
        if (!instance) return;

        instance->GoForward();
    }

    PHOTINO_EXPORT bool Photino_CanReload(const Photino* instance)
    {
        assert(instance);
        if (!instance) return false;

        return instance->CanReloadWebView();
    }

    PHOTINO_EXPORT void Photino_Reload(const Photino* instance)
    {
        assert(instance);
        if (!instance) return;

        instance->ReloadWebView();
    }

    PHOTINO_EXPORT char* Photino_GetCurrentUrl(const Photino* instance)
    {
        assert(instance);
        if (!instance) return nullptr;

        const PlatformString currentUrl = instance->GetCurrentUrl();
        if (currentUrl.empty()) return nullptr;

        std::string value = ToUtf8String(currentUrl);
        return CopyUtf8String(value);
    }


    PHOTINO_EXPORT void Photino_SendWebMessage(const Photino* instance, Utf8String message)
    {
        assert(instance);
        if (!instance || !message) return;

        instance->SendWebMessage(ToPlatformString(message));
    }


    PHOTINO_EXPORT bool Photino_AddCustomSchemeName(Photino* instance, Utf8String scheme)
    {
        assert(instance);
        if (!instance || !scheme) return false;
        return instance->AddCustomSchemeName(scheme);
    }


    PHOTINO_EXPORT void Photino_GetContextMenuEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetContextMenuEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetContextMenuEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetContextMenuEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetZoomEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetZoomEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetZoomEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetZoomEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetStatusBarEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetStatusBarEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetStatusBarEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetStatusBarEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetZoom(const Photino* instance, int* zoom)
    {
        assert(instance);
        if (!instance || !zoom) return;

        instance->GetZoom(zoom);
    }

    PHOTINO_EXPORT void Photino_SetZoom(Photino* instance, const int zoom)
    {
        assert(instance);
        if (!instance) return;
        instance->SetZoom(zoom);
    }


    PHOTINO_EXPORT void Photino_GetDevToolsEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetDevToolsEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetDevToolsEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetDevToolsEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetBrowserAcceleratorKeysEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetBrowserAcceleratorKeysEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetBrowserAcceleratorKeysEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetBrowserAcceleratorKeysEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetGeneralAutofillEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetGeneralAutofillEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetGeneralAutofillEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetGeneralAutofillEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetPasswordAutosaveEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetPasswordAutosaveEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_SetPasswordAutosaveEnabled(Photino* instance, const bool enabled)
    {
        assert(instance);
        if (!instance) return;

        instance->SetPasswordAutosaveEnabled(enabled);
    }


    PHOTINO_EXPORT void Photino_GetReputationCheckingRequired(const Photino* instance, bool* required)
    {
        assert(instance);
        if (!instance || !required) return;

        instance->GetReputationCheckingRequired(required);
    }

    PHOTINO_EXPORT void Photino_SetReputationCheckingRequired(Photino* instance, const bool required)
    {
        assert(instance);
        if (!instance) return;

        instance->SetReputationCheckingRequired(required);
    }


    PHOTINO_EXPORT void Photino_GetGrantBrowserPermissions(const Photino* instance, bool* grant)
    {
        assert(instance);
        if (!instance || !grant) return;

        instance->GetGrantBrowserPermissions(grant);
    }

    PHOTINO_EXPORT char* Photino_GetUserAgent(const Photino* instance)
    {
        assert(instance);
        if (!instance) return nullptr;

        std::string value = ToUtf8String(instance->GetUserAgent());
        return CopyUtf8String(value);
    }

    PHOTINO_EXPORT void Photino_GetMediaAutoplayEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetMediaAutoplayEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetFileSystemAccessEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetFileSystemAccessEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetWebSecurityEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetWebSecurityEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetJavascriptClipboardAccessEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetJavascriptClipboardAccessEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetMediaStreamEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetMediaStreamEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetSmoothScrollingEnabled(const Photino* instance, bool* enabled)
    {
        assert(instance);
        if (!instance || !enabled) return;

        instance->GetSmoothScrollingEnabled(enabled);
    }

    PHOTINO_EXPORT void Photino_GetIgnoreCertificateErrorsEnabled(const Photino* instance, bool* disabled)
    {
        assert(instance);
        if (!instance || !disabled) return;

        instance->GetIgnoreCertificateErrorsEnabled(disabled);
    }

    PHOTINO_EXPORT bool Photino_SetWebView2RuntimePath(Utf8String webView2RuntimePath)
    {
#ifdef _WIN32
        Photino::SetWebView2RuntimePath(ToPlatformString(webView2RuntimePath));
        return true;
#else
        return false;
#endif
    }

    PHOTINO_EXPORT void Photino_SetWebView2RuntimeInstallAllowed(bool allowed)
    {
#ifdef _WIN32
        Photino::SetWebView2RuntimeInstallAllowed(allowed);
#endif
    }

    PHOTINO_EXPORT bool Photino_IsWebView2RuntimeAvailable()
    {
#ifdef _WIN32
        return Photino::IsWebView2RuntimeAvailable();
#else
        return false;
#endif
    }

    PHOTINO_EXPORT bool Photino_EnsureWebView2RuntimeAvailable()
    {
#ifdef _WIN32
        return Photino::EnsureWebView2RuntimeAvailable();
#else
        return false;
#endif
    }

    // 0 while the WebView2 attach sequence is fine, otherwise the first HRESULT that went wrong.
    // The attach is asynchronous, so this is also the only way to learn about a failure that
    // happens after the window is already shown.
    PHOTINO_EXPORT int Photino_GetWebViewAttachErrorCode(const Photino* instance)
    {
        assert(instance);
        if (!instance) return 0;

#ifdef _WIN32
        return instance->GetWebViewAttachErrorCode();
#else
        // Only the Windows backend attaches a WebView2 controller.
        return 0;
#endif
    }
}