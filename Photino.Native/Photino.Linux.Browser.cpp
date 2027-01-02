#include "Photino.h"
#include "Photino.Linux.Internal.h"
#include "Photino.Linux.State.h"
#include "Photino.Callbacks.h"
#include "Photino.Memory.h"
#include "Photino.Menu.Backend.h"
#include "Photino.Strings.h"

#include "Dependencies/json.hpp"
#include <JavaScriptCore/JavaScript.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#include <cassert>
#include <csignal>
#include <cstdlib>

using json = nlohmann::json;
using namespace PhotinoX::Native;

namespace
{
    class SigchldActionGuard
    {
      public:
        SigchldActionGuard()
        {
            hasOldAction_ = sigaction(SIGCHLD, nullptr, &oldAction_) == 0;
        }

        ~SigchldActionGuard()
        {
            if (hasOldAction_)
                sigaction(SIGCHLD, &oldAction_, nullptr);
        }

        SigchldActionGuard(const SigchldActionGuard&) = delete;
        SigchldActionGuard& operator=(const SigchldActionGuard&) = delete;

      private:
        struct sigaction oldAction_{};
        bool hasOldAction_ = false;
    };

    void SetWebKitCustomSettings(WebKitSettings* settings, const PlatformString& browserControlInitParameters)
    {
        assert(settings);
        if (!settings) return;

        json data = json::parse(browserControlInitParameters, nullptr, false);
        if (data.is_discarded() || !data.is_object())
        {
            GtkWidget* dialog = gtk_message_dialog_new(
                nullptr, GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Invalid WebKit custom settings JSON.");
            gtk_dialog_run(GTK_DIALOG(dialog));
            gtk_widget_destroy(dialog);
            std::abort();
        }

        for (auto it = data.begin(); it != data.end(); ++it)
        {
            // Use g_object_set_property to set the property on the settings object
            // instead of relying on the webkit2gtk API to set the properties.
            // https://docs.gtk.org/gobject/method.Object.set_property.html
            std::string propertyName = it.key();
            const json& value = it.value();

            GValue propertyValue = G_VALUE_INIT;

            if (value.is_string())
            {
                g_value_init(&propertyValue, G_TYPE_STRING);
                g_value_set_string(&propertyValue, value.get<std::string>().c_str());
            }
            else if (value.is_boolean())
            {
                g_value_init(&propertyValue, G_TYPE_BOOLEAN);
                g_value_set_boolean(&propertyValue, value.get<bool>());
            }
            else if (value.is_number_integer())
            {
                g_value_init(&propertyValue, G_TYPE_INT);
                g_value_set_int(&propertyValue, value.get<int>());
            }
            else if (value.is_number_float())
            {
                g_value_init(&propertyValue, G_TYPE_DOUBLE);
                g_value_set_double(&propertyValue, value.get<double>());
            }
            else
            {
                // Throw an error
                GtkWidget* dialog = gtk_message_dialog_new(
                    nullptr, GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Invalid value type for key: %s", propertyName.c_str());
                gtk_dialog_run(GTK_DIALOG(dialog));
                gtk_widget_destroy(dialog);
                std::abort();
            }

            g_object_set_property(G_OBJECT(settings), propertyName.c_str(), &propertyValue);
            g_value_unset(&propertyValue);
        }
    }

    void FreeNativeMemory(gpointer data)
    {
        FreeMemory(data);
    }

    void FinishCustomSchemeRequestWithError(WebKitURISchemeRequest* request, const char* message)
    {
        GError* error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_FAILED, message);
        webkit_uri_scheme_request_finish_error(request, error);
        g_error_free(error);
    }

    void HandleCustomSchemeRequest(WebKitURISchemeRequest* request, gpointer userData)
    {
        assert(request);
        if (!request) return;

        auto photino = static_cast<Photino*>(userData);
        if (!photino)
        {
            FinishCustomSchemeRequestWithError(request, "Custom scheme callback is not registered.");
            return;
        }

        const gchar* uri = webkit_uri_scheme_request_get_uri(request);
        if (!uri || *uri == '\0')
        {
            FinishCustomSchemeRequestWithError(request, "Custom scheme request URI is empty.");
            return;
        }

        int numBytes = 0;
        Utf8String contentType = nullptr;
        void* responseData = photino->InvokeCustomScheme(uri, &numBytes, &contentType);

        if (!responseData || numBytes <= 0)
        {
            FreeMemory(responseData);
            FreeString(const_cast<char*>(contentType));

            FinishCustomSchemeRequestWithError(request, "Custom scheme response is empty.");
            return;
        }

        GObjectPtr<GInputStream> stream(g_memory_input_stream_new_from_data(responseData, numBytes, FreeNativeMemory));
        if (!stream)
        {
            FreeMemory(responseData);
            FreeString(const_cast<char*>(contentType));

            FinishCustomSchemeRequestWithError(request, "Failed to create custom scheme response stream.");
            return;
        }

        webkit_uri_scheme_request_finish(
            request,
            stream.get(),
            numBytes,
            contentType);

        FreeString(const_cast<char*>(contentType));
    }

    PlatformString GetRawWebViewUri(WebKitWebView* webView)
    {
        if (!webView)
            return {};

        const gchar* uri = webkit_web_view_get_uri(webView);
        return uri && *uri ? PlatformString(uri) : PlatformString();
    }

    PlatformString GetCurrentWebViewUri(WebKitWebView* webView)
    {
        PlatformString uri = GetRawWebViewUri(webView);
        return uri.empty() ? PlatformString("about:blank") : uri;
    }

    void ExecutePendingNavigation(Photino* instance)
    {
        if (!instance) return;

        auto& state = instance->Platform();
        auto& pending = state.pendingNavigation;
        if (!pending.HasPending()) return;

        if (!state.webview)
        {
            pending.Clear();
            return;
        }

        const auto kind = pending.kind;
        const PlatformString value = pending.value;
        pending.Clear();

        auto* webView = WEBKIT_WEB_VIEW(state.webview);
        switch (kind)
        {
        case PendingNavigationState::Kind::Url:
            if (!value.empty())
                webkit_web_view_load_uri(webView, value.c_str());
            break;
        case PendingNavigationState::Kind::String:
            webkit_web_view_load_html(webView, value.c_str(), nullptr);
            break;
        case PendingNavigationState::Kind::Reload:
            if (instance->CanReloadWebView())
                webkit_web_view_reload(webView);
            break;
        case PendingNavigationState::Kind::Back:
            if (instance->CanGoBack())
                webkit_web_view_go_back(webView);
            break;
        case PendingNavigationState::Kind::Forward:
            if (instance->CanGoForward())
                webkit_web_view_go_forward(webView);
            break;
        case PendingNavigationState::Kind::None:
            break;
        }
    }

    bool IsCancelledLoadError(const GError* error)
    {
        if (!error)
            return false;

        if (error->domain == WEBKIT_NETWORK_ERROR && error->code == WEBKIT_NETWORK_ERROR_CANCELLED)
            return true; // stopLoading() or a superseded navigation
        if (error->domain == WEBKIT_POLICY_ERROR && error->code == WEBKIT_POLICY_ERROR_FRAME_LOAD_INTERRUPTED_BY_POLICY_CHANGE)
            return true; // frame load interrupted by policy change

        return false;
    }

    constexpr const char* WebMessageHostWorld = "PhotinoHost";
    constexpr const char* WebMessageHandlerName = "PhotinoWebMessage";

    // WebKitGTK does not report the sending frame to script-message handlers, so the page world
    // dispatches a DOM event and the isolated-world relay below posts the sender URL, origin and
    // message. The page world cannot call PhotinoWebMessage directly.
    void HandleWebMessage(WebKitUserContentManager*, WebKitJavascriptResult* jsResult, gpointer arg)
    {
        auto instance = static_cast<Photino*>(arg);
        if (!instance || !jsResult) return;

        JSCValue* jsValue = webkit_javascript_result_get_js_value(jsResult);
        if (!jsValue || !jsc_value_is_array(jsValue)) return;

        JSCValue* hrefValue = jsc_value_object_get_property_at_index(jsValue, 0);
        JSCValue* originValue = jsc_value_object_get_property_at_index(jsValue, 1);
        JSCValue* messageValue = jsc_value_object_get_property_at_index(jsValue, 2);

        if (hrefValue && originValue && messageValue &&
            jsc_value_is_string(hrefValue) &&
            jsc_value_is_string(originValue) &&
            jsc_value_is_string(messageValue))
        {
            gchar* href = jsc_value_to_string(hrefValue);
            gchar* origin = jsc_value_to_string(originValue);
            gchar* message = jsc_value_to_string(messageValue);

            // origin is the isolated world's window.origin for this frame: "null" for an opaque
            // origin, otherwise the serialized security origin. All three values are already UTF-8.
            if (href && message)
                instance->InvokeWebMessageReceived(message, href, origin);

            g_free(href);
            g_free(origin);
            g_free(message);
        }

        if (hrefValue) g_object_unref(hrefValue);
        if (originValue) g_object_unref(originValue);
        if (messageValue) g_object_unref(messageValue);
    }

    PlatformString GetNavigationActionUri(WebKitNavigationAction* navigationAction)
    {
        if (!navigationAction)
            return "about:blank";

        WebKitURIRequest* request = webkit_navigation_action_get_request(navigationAction);
        if (!request)
            return "about:blank";

        const gchar* uri = webkit_uri_request_get_uri(request);
        return uri && *uri ? PlatformString(uri) : PlatformString("about:blank");
    }

    PlatformString GetPolicyDecisionUri(WebKitPolicyDecision* decision)
    {
        if (!decision || !WEBKIT_IS_NAVIGATION_POLICY_DECISION(decision))
            return "about:blank";

        WebKitNavigationPolicyDecision* navigationDecision =
            WEBKIT_NAVIGATION_POLICY_DECISION(decision);

        return GetNavigationActionUri(webkit_navigation_policy_decision_get_navigation_action(navigationDecision));
    }

    gboolean on_webview_decide_policy(WebKitWebView* webView, WebKitPolicyDecision* decision, WebKitPolicyDecisionType decisionType, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance || !decision)
            return FALSE;

        switch (decisionType)
        {
        case WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION:
        {
            PlatformString uri = GetPolicyDecisionUri(decision);

            if (instance->InvokeNavigationStarting(uri))
            {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }

            // The internal error page never goes through the policy decision, so an accepted
            // navigation here is a real one: it ends the previous failure cycle. A decision that
            // was cancelled above must leave the failure state intact, otherwise the error page
            // would report ContentLoading/ContentLoaded. The deferred request is kept and
            // replayed after this navigation finishes.
            instance->Platform().contentLoadFailure.Clear();

            return FALSE;
        }

        case WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION:
        {
            PlatformString uri = GetPolicyDecisionUri(decision);

            instance->InvokeNewWindowRequested(uri);

            // PhotinoX does not create browser-controlled popup windows.
            webkit_policy_decision_ignore(decision);
            return TRUE;
        }

        default:
            return FALSE;
        }
    }

    GtkWidget * on_webview_create(WebKitWebView* webView, WebKitNavigationAction * navigationAction, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance) return nullptr;

        instance->InvokeNewWindowRequested(GetNavigationActionUri(navigationAction));

        // PhotinoX does not create browser-controlled popup windows.
        return nullptr;
    }

    void on_webview_load_changed(WebKitWebView* webView, WebKitLoadEvent loadEvent, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance)
            return;

        auto& state = instance->Platform();
        auto& failure = state.contentLoadFailure;

        switch (loadEvent)
        {
        case WEBKIT_LOAD_STARTED:
            if (failure.errorPageSuppression)
            {
                // The internal error page starts with the same failing URI and without a policy
                // decision; any other URI is a new navigation that bypassed the decision.
                if (GetRawWebViewUri(webView) != failure.errorPageUri)
                    state.contentLoadFailure.Clear();
                else
                    failure.startedSinceFailure = true;
            }
            break;

        case WEBKIT_LOAD_COMMITTED:
            if (!failure.errorPageSuppression)
                instance->InvokeContentLoading(GetCurrentWebViewUri(webView));
            break;

        case WEBKIT_LOAD_FINISHED:
            if (failure.errorPageSuppression)
            {
                // FINISHED arrives both for the failed navigation (before the error page starts)
                // and for the error page itself; neither is a successful ContentLoaded.
                if (failure.startedSinceFailure)
                {
                    failure.Clear();
                    ExecutePendingNavigation(instance);
                }
                else
                    failure.suppressFinish = false;
            }
            else if (failure.suppressFinish)
            {
                failure.Clear();
                ExecutePendingNavigation(instance);
            }
            else
            {
                instance->InvokeContentLoaded(GetCurrentWebViewUri(webView));

                // A deferred request kept across a real navigation replays when that navigation
                // finishes; normally ExecutePendingNavigation runs from the suppression branches.
                if (state.pendingNavigation.HasPending())
                    ExecutePendingNavigation(instance);
            }
            break;

        default:
            break;
        }

        // Reload availability depends on the committed URL; history availability follows the
        // WebKit back-forward list, which reports its own changes separately.
        RefreshNavigationRoleStates(*instance);
    }

    void on_back_forward_list_changed(WebKitBackForwardList* list, WebKitBackForwardListItem* itemAdded,
                                      gpointer itemsRemoved, gpointer self)
    {
        (void)list;
        (void)itemAdded;
        (void)itemsRemoved;

        if (auto* instance = static_cast<Photino*>(self))
            RefreshNavigationRoleStates(*instance);
    }

    gboolean on_webview_load_failed(WebKitWebView* webView, WebKitLoadEvent loadEvent, const gchar* failingUri, GError* error, gpointer self)
    {
        (void)webView;
        (void)loadEvent;

        auto instance = static_cast<Photino*>(self);
        if (!instance)
            return FALSE;

        auto& failure = instance->Platform().contentLoadFailure;

        if (IsCancelledLoadError(error))
        {
            // Cancelled loads (stop_loading, superseded navigation) are not failures, but they
            // still end with WEBKIT_LOAD_FINISHED and must not raise ContentLoaded.
            failure.BeginCancelled();
            return FALSE;
        }

        PlatformString uri = (failingUri && *failingUri) ? PlatformString(failingUri) : PlatformString();
        const PlatformString* uriPtr = uri.empty() ? nullptr : &uri;
        const char* domain = error ? g_quark_to_string(error->domain) : nullptr;
        const int64_t code = error ? static_cast<int64_t>(error->code) : 0;
        const char* message = error ? error->message : nullptr;

        // Set the state before the user callback: the callback may start a new navigation right
        // away, and its reset must not be overwritten when the callback returns.
        failure.BeginFailure(uri);

        instance->InvokeContentLoadFailed(uriPtr, domain, code, message);

        // Returning FALSE propagates the signal so WebKitGTK shows its stock error page. Returning
        // TRUE marks the failure as handled and suppresses that page, leaving the previous document
        // in place and the failure-cycle state waiting for a page that never starts.
        return FALSE;
    }

    void on_webview_zoom_level_changed(GObject* object, GParamSpec* pspec, gpointer self)
    {
        (void)object;
        (void)pspec;

        auto instance = static_cast<Photino*>(self);
        if (!instance)
            return;

        instance->HandleWebViewZoomChanged();
    }

    gboolean on_webview_context_menu(WebKitWebView* web_view, GtkWidget* default_menu, WebKitHitTestResult* hit_test_result,
                                     gboolean triggered_with_keyboard, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance) return FALSE;

        bool contextMenuEnabled = false;
        instance->GetContextMenuEnabled(&contextMenuEnabled);
        return !contextMenuEnabled ? TRUE : FALSE;
    }

    gboolean on_permission_request(WebKitWebView* web_view, WebKitPermissionRequest* request, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance || !request) return FALSE;

        bool grantBrowserPermissions = false;
        instance->GetGrantBrowserPermissions(&grantBrowserPermissions);

        if (!grantBrowserPermissions)
            return FALSE;

        // GtkWidget *dialog = gtk_message_dialog_new(
        //	nullptr, GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Permission Requested - Allowing!");
        // gtk_dialog_run(GTK_DIALOG(dialog));
        //  gtk_widget_destroy(dialog);

        webkit_permission_request_allow(request);
        return TRUE;
    }

    // GDK delivers the extra mouse buttons as 8 (Back) and 9 (Forward) on X11 and Wayland. The
    // web view has to consume both the press and the release: WebKitGTK maps them to no
    // WebMouseEvent button, which otherwise reaches the page as button = 0 / buttons = 0.
    // Other buttons are left to the web view and to the chromeless handlers in Photino.Linux.cpp.
    constexpr guint GdkButtonBack = 8;
    constexpr guint GdkButtonForward = 9;

    gboolean on_webview_side_button_press(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        auto instance = static_cast<Photino*>(self);
        if (!instance || !widget || !event)
            return FALSE;

        guint button = 0;
        if (!gdk_event_get_button(reinterpret_cast<GdkEvent*>(event), &button))
            return FALSE;

        if (button != GdkButtonBack && button != GdkButtonForward)
            return FALSE;

        if (event->type == GDK_BUTTON_PRESS)
        {
            if (button == GdkButtonBack)
                instance->GoBack();
            else
                instance->GoForward();
        }

        return TRUE;
    }

    gboolean on_webview_side_button_release(GtkWidget* widget, GdkEventButton* event, gpointer self)
    {
        if (!widget || !event)
            return FALSE;

        guint button = 0;
        if (!gdk_event_get_button(reinterpret_cast<GdkEvent*>(event), &button))
            return FALSE;

        return button == GdkButtonBack || button == GdkButtonForward;
    }
} // namespace

void Photino::GetTransparentEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.transparentEnabled;

    if (!platform_->webview) return;

    GdkRGBA color{};
    webkit_web_view_get_background_color(WEBKIT_WEB_VIEW(platform_->webview), &color);
    *enabled = color.alpha == 0.0;
}

void Photino::SetTransparentEnabled(bool enabled)
{
    assert(platform_->webview);
    if (!platform_->webview) return;

    GdkRGBA color{};
    webkit_web_view_get_background_color(WEBKIT_WEB_VIEW(platform_->webview), &color);
    color.alpha = enabled ? 0.0 : 1.0;
    webkit_web_view_set_background_color(WEBKIT_WEB_VIEW(platform_->webview), &color);

    options_.transparentEnabled = enabled;
}

void Photino::ClearBrowserAutoFill() const
{
    // TODO
}

void Photino::NavigateToString(const PlatformString& content) const
{
    assert(platform_->webview);
    if (!platform_->webview) return;

    // A load started while a failure cycle is still open (for example from a ContentLoadFailed
    // handler) is replayed once the failed navigation's FINISHED and the internal error page are
    // over; otherwise WebKitGTK lets the error page replace it and the stale FINISHED leaks events.
    if (platform_->contentLoadFailure.HasOpenCycle())
    {
        platform_->pendingNavigation.Defer(PendingNavigationState::Kind::String, content);
        return;
    }

    platform_->ResetForNavigation();
    webkit_web_view_load_html(WEBKIT_WEB_VIEW(platform_->webview), content.c_str(), nullptr);
}

void Photino::NavigateToUrl(const PlatformString& url) const
{
    assert(platform_->webview);
    if (!platform_->webview || url.empty()) return;

    if (platform_->contentLoadFailure.HasOpenCycle())
    {
        platform_->pendingNavigation.Defer(PendingNavigationState::Kind::Url, url);
        return;
    }

    platform_->ResetForNavigation();
    webkit_web_view_load_uri(WEBKIT_WEB_VIEW(platform_->webview), url.c_str());
}

bool Photino::CanReloadWebView() const
{
    if (!platform_->webview) return false;

    // Content loaded from a string has no URL of its own: WebKitGTK reports about:blank or no
    // URI at all, and reloading it would replace the page with an empty document. Same rule as
    // on macOS, whose CanReloadWebView also requires a document with a URL.
    const PlatformString uri = GetRawWebViewUri(WEBKIT_WEB_VIEW(platform_->webview));

    return !uri.empty() && uri != "about:blank";
}

void Photino::ReloadWebView() const
{
    if (!platform_->webview) return;

    if (platform_->contentLoadFailure.HasOpenCycle())
    {
        platform_->pendingNavigation.Defer(PendingNavigationState::Kind::Reload);
        return;
    }

    if (!CanReloadWebView()) return;

    platform_->ResetForNavigation();
    webkit_web_view_reload(WEBKIT_WEB_VIEW(platform_->webview));
}

bool Photino::CanGoBack() const
{
    if (!platform_->webview) return false;

    return webkit_web_view_can_go_back(WEBKIT_WEB_VIEW(platform_->webview));
}

void Photino::GoBack() const
{
    if (!platform_->webview) return;

    if (platform_->contentLoadFailure.HasOpenCycle())
    {
        platform_->pendingNavigation.Defer(PendingNavigationState::Kind::Back);
        return;
    }

    if (!CanGoBack()) return;

    platform_->ResetForNavigation();
    webkit_web_view_go_back(WEBKIT_WEB_VIEW(platform_->webview));
}

bool Photino::CanGoForward() const
{
    if (!platform_->webview) return false;

    return webkit_web_view_can_go_forward(WEBKIT_WEB_VIEW(platform_->webview));
}

void Photino::GoForward() const
{
    if (!platform_->webview) return;

    if (platform_->contentLoadFailure.HasOpenCycle())
    {
        platform_->pendingNavigation.Defer(PendingNavigationState::Kind::Forward);
        return;
    }

    if (!CanGoForward()) return;

    platform_->ResetForNavigation();
    webkit_web_view_go_forward(WEBKIT_WEB_VIEW(platform_->webview));
}

PlatformString Photino::GetCurrentUrl() const
{
    if (!platform_->webview) return {};

    return GetRawWebViewUri(WEBKIT_WEB_VIEW(platform_->webview));
}

bool Photino::CanOpenDevTools() const
{
    // Dev tools can be switched off at runtime and a window without a web view has no inspector;
    // both leave the role with nothing to do.
    return options_.devToolsEnabled && platform_->webview != nullptr;
}

void Photino::OpenDevTools() const
{
    // WebKitGTK could also close the inspector, but the role is shared with Windows, where
    // WebView2 has no API for that, so it only opens. A second activation brings the inspector
    // that is already open to the front.
    if (!CanOpenDevTools()) return;

    WebKitWebInspector* const inspector = webkit_web_view_get_inspector(WEBKIT_WEB_VIEW(platform_->webview));
    if (!inspector) return;

    webkit_web_inspector_show(inspector);
}

static void webview_eval_finished(GObject* object, GAsyncResult* result, gpointer userdata)
{
    GError* error = nullptr;
    JSCValue* value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(object), result, &error);

    if (error)
    {
        g_warning("Failed to dispatch message to WebView: %s", error->message);
        g_error_free(error);
    }

    if (value)
        g_object_unref(value);
}

void Photino::SendWebMessage(const PlatformString& message) const
{
    assert(platform_->webview);
    if (!platform_->webview) return;

    PlatformString js;
    js.append("__dispatchMessageCallback(");
    js.append(json(message).dump(-1, ' ', false, json::error_handler_t::replace));
    js.append(")");

    webkit_web_view_evaluate_javascript(
        WEBKIT_WEB_VIEW(platform_->webview),
        js.c_str(),
        -1,
        nullptr,
        nullptr,
        nullptr,
        webview_eval_finished,
        nullptr);
}

void Photino::GetContextMenuEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.contextMenuEnabled;
}

void Photino::SetContextMenuEnabled(bool enabled)
{
    options_.contextMenuEnabled = enabled;
}

void Photino::GetZoomEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.zoomEnabled;
}

void Photino::SetZoomEnabled(bool enabled)
{
    options_.zoomEnabled = enabled;
    //! Not implemented (supported?) on Linux
}

void Photino::GetZoom(int* zoom) const
{
    assert(zoom);
    if (!zoom) return;

    *zoom = options_.zoom;

    if (!platform_->webview) return;

    double rawValue = webkit_web_view_get_zoom_level(WEBKIT_WEB_VIEW(platform_->webview));
    rawValue = (rawValue * 100.0) + 0.5;
    *zoom = static_cast<int>(rawValue);
}

void Photino::SetZoom(int zoom)
{
    if (zoom < 25)
        zoom = 25;
    else if (zoom > 500)
        zoom = 500;

    options_.zoom = zoom;

    if (!platform_->webview) return;

    double newZoom = static_cast<double>(zoom) / 100.0;
    webkit_web_view_set_zoom_level(WEBKIT_WEB_VIEW(platform_->webview), newZoom);

    // notify::zoom-level reports the change as well; the shared dedup makes the direct call and
    // the signal produce one event even when their order differs.
    int appliedZoom = zoom;
    GetZoom(&appliedZoom);
    NotifyZoomChanged(appliedZoom);
}

void Photino::HandleWebViewZoomChanged()
{
    if (!platform_->webview)
        return;

    int zoom = 0;
    GetZoom(&zoom);
    NotifyZoomChanged(zoom);
}

void Photino::GetDevToolsEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.devToolsEnabled;

    if (!platform_->webview) return;

    WebKitSettings* settings = webkit_web_view_get_settings(WEBKIT_WEB_VIEW(platform_->webview));
    if (!settings)
        return;

    *enabled = webkit_settings_get_enable_developer_extras(settings) ? true : false;
}

void Photino::SetDevToolsEnabled(const bool enabled)
{
    options_.devToolsEnabled = enabled;

    if (!platform_->webview) return;

    WebKitSettings* settings = webkit_web_view_get_settings(WEBKIT_WEB_VIEW(platform_->webview));
    if (!settings) return;

    webkit_settings_set_enable_developer_extras(settings, enabled);
}

void Photino::GetStatusBarEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.statusBarEnabled;
}

void Photino::SetStatusBarEnabled(const bool enabled)
{
    options_.statusBarEnabled = enabled;
}

void Photino::GetBrowserAcceleratorKeysEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.browserAcceleratorKeysEnabled;
}

void Photino::SetBrowserAcceleratorKeysEnabled(const bool enabled)
{
    options_.browserAcceleratorKeysEnabled = enabled;
}

void Photino::GetGeneralAutofillEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.generalAutofillEnabled;
}

void Photino::SetGeneralAutofillEnabled(const bool enabled)
{
    options_.generalAutofillEnabled = enabled;
}

void Photino::GetPasswordAutosaveEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.passwordAutosaveEnabled;
}

void Photino::SetPasswordAutosaveEnabled(const bool enabled)
{
    options_.passwordAutosaveEnabled = enabled;
}

void Photino::GetReputationCheckingRequired(bool* required) const
{
    assert(required);
    if (!required) return;

    *required = options_.reputationCheckingRequired;
}

void Photino::SetReputationCheckingRequired(const bool required)
{
    options_.reputationCheckingRequired = required;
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

void Photino::SetWebKitSettings()
{
    assert(platform_->webview);
    if (!platform_->webview) return;

    // Rely on webkit_settings_new_with_settings to set the default settings
    // instead of using the webkit2gtk API to set the properties.
    // https://webkitgtk.org/reference/webkitgtk/stable/ctor.Settings.new_with_settings.html
    GObjectPtr<WebKitSettings> settings(webkit_settings_new_with_settings(
        // Set Photino-specific default settings
        "allow_modal_dialogs", TRUE,                       // default: FALSE
        "allow_top_navigation_to_data_urls", TRUE,         // default: FALSE
        "allow_universal_access_from_file_urls", TRUE,     // default: FALSE
        "enable_back_forward_navigation_gestures", TRUE,   // default: FALSE
        "enable_media_capabilities", TRUE,                 // default: FALSE
        "enable_mock_capture_devices", TRUE,               // default: FALSE
        "enable_page_cache", TRUE,                         // default: FALSE
        "enable_webrtc", TRUE,                             // default: FALSE
        "javascript_can_open_windows_automatically", TRUE, // default: FALSE

        // Set user-defined settings
        "allow_file_access_from_file_urls", options_.fileSystemAccessEnabled,           // default: FALSE
        "disable_web_security", !options_.webSecurityEnabled,                           // default: FALSE
        "enable_developer_extras", options_.devToolsEnabled,                            // default: FALSE
        "enable_media_stream", options_.mediaStreamEnabled,                             // default: FALSE
        "enable_smooth_scrolling", options_.smoothScrollingEnabled,                     // default: TRUE
        "javascript_can_access_clipboard", options_.javascriptClipboardAccessEnabled,   // default: FALSE
        "media_playback_requires_user_gesture", !options_.mediaAutoplayEnabled,         // default: FALSE
        "user_agent", !options_.userAgent.empty() ? options_.userAgent.c_str() : nullptr,   // default: None

        // Other available settings for reference
        // "default_charset", "iso-8859-1",										// default: iso-8859-1
        // "cursive_font_family", "serif",										// default: serif
        // "default_font_family", "sans-serif",									// default: sans-serif
        // "fantasy_font_family", "serif",										// default: serif
        // "monospace_font_family", "monospace",								// default: monospace
        // "pictograph_font_family", "serif",									// default: serif
        // "sans_serif_font_family", "sans-serif",								// default: sans-serif
        // "minimum_font_size", 0,												// default: 0
        // "default_font_size", 16,												// default: 16
        // "default_monospace_font_size", 13,									// default: 13
        // "auto_load_images", TRUE,											// default: TRUE
        // "enable_fullscreen", TRUE,											// default: TRUE
        // "enable_html5_database", TRUE,										// default: TRUE
        // "enable_html5_local_storage", TRUE,									// default: TRUE
        // "enable_hyperlink_auditing", TRUE,									// default: TRUE
        // "enable_javascript", TRUE,											// default: TRUE
        // "enable_javascript_markup", TRUE,									// default: TRUE
        // "enable_media", TRUE,												// default: TRUE
        // "enable_mediasource", TRUE,											// default: TRUE
        // "enable_offline_web_application_cache", TRUE,						// default: TRUE
        // "enable_resizable_text_areas", TRUE,									// default: TRUE
        // "enable_site_specific_quirks", TRUE,									// default: TRUE
        // "enable_tabs_to_links", TRUE,										// default: TRUE
        // "enable_webaudio", TRUE,												// default: TRUE
        // "enable_webgl", TRUE,												// default: TRUE
        // "enable_xss_auditor", TRUE,											// default: TRUE
        // "media_playback_allows_inline", TRUE,								// default: TRUE
        // "print_backgrounds", TRUE,											// default: TRUE
        // "draw_compositing_indicators", FALSE,								// default: FALSE
        // "enable_accelerated_2d_canvas", FALSE,								// default: FALSE
        // "enable_caret_browsing", FALSE,										// default: FALSE
        // "enable_dns_prefetching", FALSE,										// default: FALSE
        // "enable_encrypted_media", FALSE,										// default: FALSE
        // "enable_frame_flattening", FALSE,									// default: FALSE
        // "enable_java", FALSE,												// default: FALSE
        // "enable_plugins", FALSE,												// default: FALSE
        // "enable_private_browsing", FALSE,									// default: FALSE
        // "enable_spatial_navigation", FALSE,									// default: FALSE
        // "enable_write_console_messages_to_stdout", FALSE,					// default: FALSE
        // "load_icons_ignoring_image_load_setting", FALSE,						// default: FALSE
        // "zoom_text_only", FALSE, 											// default: FALSE
        // "media_content_types_requiring_hardware_support", None,				// default: None
        // "hardware_acceleration_policy", WEBKIT_HARDWARE_ACCELERATION_POLICY_ALWAYS,	// default: WEBKIT_HARDWARE_ACCELERATION_POLICY_ALWAYS
        nullptr)); // NULL terminates the list
    if (!settings)
        std::abort();

    if (!options_.browserControlInitParameters.empty())
        SetWebKitCustomSettings(settings.get(), options_.browserControlInitParameters); // if any custom init parameters were passed, set them now.

    WebKitWebsiteDataManager* manager = webkit_web_view_get_website_data_manager(WEBKIT_WEB_VIEW(platform_->webview));
    if (manager)
    {
        webkit_website_data_manager_set_tls_errors_policy(manager,
                                                          options_.ignoreCertificateErrorsEnabled ? WEBKIT_TLS_ERRORS_POLICY_IGNORE : WEBKIT_TLS_ERRORS_POLICY_FAIL);
    }

    webkit_web_view_set_settings(WEBKIT_WEB_VIEW(platform_->webview), settings.get()); // apply the settings to the webview
}

void Photino::AddCustomSchemeHandlers()
{
    assert(platform_->webview);
    if (!platform_->webview || !customSchemeCallback_) return;

    WebKitWebContext* context = webkit_web_view_get_context(WEBKIT_WEB_VIEW(platform_->webview));
    if (!context) return;

    for (const auto& scheme : customSchemeNames_)
    {
        webkit_web_context_register_uri_scheme(
            context,
            scheme.c_str(),
            HandleCustomSchemeRequest,
            this,
            nullptr);
    }
}

bool Photino::RegisterCustomSchemeName(const PlatformString& scheme)
{
    if (scheme.empty())
        return false;

    if (!platform_->webview)
        return true;

    if (!customSchemeCallback_)
        return false;

    WebKitWebContext* context = webkit_web_view_get_context(WEBKIT_WEB_VIEW(platform_->webview));
    if (!context)
        return false;

    webkit_web_context_register_uri_scheme(
        context,
        scheme.c_str(),
        HandleCustomSchemeRequest,
        this,
        nullptr);

    return true;
}

bool Photino::EnsureWebViewAttached()
{
    if (platform_->webview)
        return true;

    SigchldActionGuard sigchldGuard;

    GObjectPtr<WebKitUserContentManager> contentManager(webkit_user_content_manager_new());
    if (!contentManager)
        return false;

    platform_->webview = webkit_web_view_new_with_user_content_manager(contentManager.get());
    if (!platform_->webview)
        return false;

    SetWebKitSettings();

    gtk_container_add(GTK_CONTAINER(platform_->window), platform_->webview);
    gtk_widget_show(platform_->webview);

    WebKitUserScriptPtr pageScript(webkit_user_script_new(
        "window.__receiveMessageCallbacks = [];"
        "window.__dispatchMessageCallback = function(message) {"
        "	window.__receiveMessageCallbacks.forEach(function(callback) { callback(message); });"
        "};"
        "window.external = {"
        "	sendMessage: function(message) {"
        "		window.dispatchEvent(new CustomEvent('photino-host-message', { detail: message }));"
        "	},"
        "	receiveMessage: function(callback) {"
        "		window.__receiveMessageCallbacks.push(callback);"
        "	}"
        "};",
        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
        nullptr,
        nullptr));

    if (!pageScript)
        return false;

    webkit_user_content_manager_add_script(contentManager.get(), pageScript.get());

    // The relay runs in the isolated world in every frame, so the sender URL and origin are read
    // from that frame's own location instead of from the event payload. Page-world script can
    // dispatch the same event on purpose, which only lets it send a message tagged with its own
    // URL - the same power window.external.sendMessage already gives it.
    WebKitUserScriptPtr relayScript(webkit_user_script_new_for_world(
        "window.addEventListener('photino-host-message', function(event) {"
        "	if (event.target !== window || typeof event.detail !== 'string') return;"
        "	window.webkit.messageHandlers.PhotinoWebMessage.postMessage([window.location.href, window.origin, event.detail]);"
        "});",
        WEBKIT_USER_CONTENT_INJECT_ALL_FRAMES,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START,
        WebMessageHostWorld,
        nullptr,
        nullptr));

    if (!relayScript)
        return false;

    webkit_user_content_manager_add_script(contentManager.get(), relayScript.get());

    g_signal_connect(contentManager.get(), "script-message-received::PhotinoWebMessage",
                     G_CALLBACK(HandleWebMessage),
                     this);

    g_signal_connect(platform_->webview, "decide-policy",
                     G_CALLBACK(on_webview_decide_policy),
                     this);

    g_signal_connect(platform_->webview, "create",
                     G_CALLBACK(on_webview_create),
                     this);

    g_signal_connect(platform_->webview, "load-changed",
                     G_CALLBACK(on_webview_load_changed),
                     this);

    g_signal_connect(platform_->webview, "load-failed",
                     G_CALLBACK(on_webview_load_failed),
                     this);

    if (WebKitBackForwardList* backForwardList = webkit_web_view_get_back_forward_list(WEBKIT_WEB_VIEW(platform_->webview)))
    {
        g_signal_connect(backForwardList, "changed",
                         G_CALLBACK(on_back_forward_list_changed),
                         this);
    }

    g_signal_connect(platform_->webview, "notify::zoom-level",
                     G_CALLBACK(on_webview_zoom_level_changed),
                     this);

    if (!webkit_user_content_manager_register_script_message_handler_in_world(
            contentManager.get(), WebMessageHandlerName, WebMessageHostWorld))
        return false;

    g_signal_connect(platform_->webview, "context-menu",
                     G_CALLBACK(on_webview_context_menu),
                     this);

    g_signal_connect(platform_->webview, "permission-request",
                     G_CALLBACK(on_permission_request),
                     this);

    // Connected before the chromeless button-press handler in the Photino constructor: this
    // handler consumes only side buttons and returns FALSE for every other button, so the
    // chromeless drag/resize logic still sees primary clicks in the same order as before. Like
    // the other webview handlers, these are bound to the widget lifetime and GTK drops them when
    // the webview is destroyed.
    gtk_widget_add_events(platform_->webview, GDK_BUTTON_PRESS_MASK | GDK_BUTTON_RELEASE_MASK);
    g_signal_connect(platform_->webview, "button-press-event",
                     G_CALLBACK(on_webview_side_button_press),
                     this);
    g_signal_connect(platform_->webview, "button-release-event",
                     G_CALLBACK(on_webview_side_button_release),
                     this);

    AddCustomSchemeHandlers();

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
        GtkWidget* dialog = gtk_message_dialog_new(
            nullptr, GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "Neither StartUrl nor StartString was specified");
        gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        std::abort();
    }

    return true;
}

const char* Photino::GetWebKitGtkRuntimeVersion()
{
    static const std::string version =
        std::to_string(webkit_get_major_version()) + "." +
        std::to_string(webkit_get_minor_version()) + "." +
        std::to_string(webkit_get_micro_version());

    return version.c_str();
}