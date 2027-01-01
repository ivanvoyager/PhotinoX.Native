#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

#import "Photino.Mac.NavigationDelegate.h"
#import "Photino.Mac.UiDelegate.h"
#import "Photino.Mac.UrlSchemeHandler.h"

#include "Photino.h"
#include "Photino.Callbacks.h"
#include "Photino.Strings.h"
#include "Photino.Mac.State.h"

#include <algorithm>
#include <cassert>

#include "Dependencies/json.hpp"

using json = nlohmann::json;
using namespace PhotinoX::Native;

// Unique KVO context so notifications from WebKit's own observations of the same key path are
// passed to super instead of being consumed as ours.
static void* kPhotinoZoomKVOContext = &kPhotinoZoomKVOContext;

// WKWebView subclass for macOS mouse side buttons: button 3 is Back, button 4 is Forward.
// Both events are forwarded to WKWebView first so the page keeps receiving its DOM
// mousedown/mouseup/auxclick events with button=3/4. Navigation runs on release, after the
// forwarded mouseup/auxclick, and only when the engine actually has a history entry.
//
// It also observes pageZoom (KVO) and turns trackpad pinch into page zoom, gated by ZoomEnabled.
// Optical magnification is disabled (allowsMagnification = NO) because pageZoom must reflow the
// page like WebView2 ZoomFactor and WebKitGTK zoom level do.
__attribute__((visibility("hidden")))
@interface PhotinoWKWebView : WKWebView
{
    @public
        PhotinoX::Native::Photino* photino;
        BOOL observingZoom;
}

- (void)configureZoomObserver:(PhotinoX::Native::Photino*)value;
- (void)detachZoomObserver;
@end

@implementation PhotinoWKWebView

- (void)configureZoomObserver:(PhotinoX::Native::Photino*)value
{
    photino = value;

    if (!observingZoom)
    {
        [self addObserver:self
               forKeyPath:@"pageZoom"
                  options:NSKeyValueObservingOptionNew
                  context:kPhotinoZoomKVOContext];
        observingZoom = YES;
    }
}

- (void)detachZoomObserver
{
    photino = nullptr;

    if (observingZoom)
    {
        [self removeObserver:self forKeyPath:@"pageZoom" context:kPhotinoZoomKVOContext];
        observingZoom = NO;
    }
}

- (void)dealloc
{
    [self detachZoomObserver];
    [super dealloc];
}

- (void)observeValueForKeyPath:(NSString*)keyPath ofObject:(id)object change:(NSDictionary*)change context:(void*)context
{
    if (context == kPhotinoZoomKVOContext)
    {
        if (photino)
            photino->HandleWebViewZoomChanged();
        return;
    }

    [super observeValueForKeyPath:keyPath ofObject:object change:change context:context];
}

// allowsMagnification is kept NO, so the web view does not change magnification optically and the
// pinch event reaches this responder. ZoomEnabled decides whether it changes pageZoom.
- (void)magnifyWithEvent:(NSEvent*)event
{
    if (!photino || !event)
        return;

    photino->ApplyZoomFactor(1.0 + static_cast<double>([event magnification]));
}

- (void)otherMouseDown:(NSEvent*)event
{
    [super otherMouseDown:event];
}

- (void)otherMouseUp:(NSEvent*)event
{
    [super otherMouseUp:event];

    if (event.buttonNumber == 3)
    {
        if (self.canGoBack)
            [self goBack];
    }
    else if (event.buttonNumber == 4)
    {
        if (self.canGoForward)
            [self goForward];
    }
}

@end

namespace
{
    bool SetPreference(WKWebViewConfiguration* configuration, NSString* key, NSNumber* value)
    {
        assert(configuration && key && value);
        if (!configuration || !key || !value) return false;

        @try
        {
            [configuration.preferences setValue:value forKey:key];
            return true;
        }
        @catch (NSException* exception)
        {
            return false;
        }
    }

    bool SetPreference(WKWebViewConfiguration* configuration, NSString* key, NSString* value)
    {
        assert(configuration && key && value);
        if (!configuration || !key || !value) return false;

        @try
        {
            [configuration.preferences setValue:value forKey:key];
            return true;
        }
        @catch (NSException* exception)
        {
            return false;
        }
    }

    bool SetWebViewDrawsBackground(WKWebView* webView, bool drawsBackground)
    {
        assert(webView);
        if (!webView) return false;

        @try
        {
            [webView setValue:@(drawsBackground) forKey:@"drawsBackground"];
            return true;
        }
        @catch (NSException*)
        {
            return false;
        }
    }

} // namespace

void Photino::ConfigureWebViewPreferences()
{
    SetPreference(platform_->webViewConfiguration, @"developerExtrasEnabled", options_.devToolsEnabled ? @YES : @NO);
    SetPreference(platform_->webViewConfiguration, @"allowFileAccessFromFileURLs", options_.fileSystemAccessEnabled ? @YES : @NO);
    SetPreference(platform_->webViewConfiguration, @"webSecurityEnabled", options_.webSecurityEnabled ? @YES : @NO);
    SetPreference(platform_->webViewConfiguration, @"javaScriptCanAccessClipboard", options_.javascriptClipboardAccessEnabled ? @YES : @NO);
    SetPreference(platform_->webViewConfiguration, @"mediaStreamEnabled", options_.mediaStreamEnabled ? @YES : @NO);

    SetPreference(platform_->webViewConfiguration, @"mediaDevicesEnabled", @YES);
    SetPreference(platform_->webViewConfiguration, @"mediaCaptureRequiresSecureConnection", @NO);

    if ([NSProcessInfo.processInfo isOperatingSystemAtLeastVersion:NSOperatingSystemVersion({13, 3, 0})])
    {
        SetPreference(platform_->webViewConfiguration, @"notificationEventEnabled", @YES);
    }

    SetPreference(platform_->webViewConfiguration, @"notificationsEnabled", @YES);
    SetPreference(platform_->webViewConfiguration, @"screenCaptureEnabled", @YES);

    if (options_.browserControlInitParameters.empty())
        return;

    json wkPreferences = json::parse(options_.browserControlInitParameters, nullptr, false);
    if (wkPreferences.is_discarded() || !wkPreferences.is_object())
        std::abort();

    for (json::iterator it = wkPreferences.begin(); it != wkPreferences.end(); ++it)
    {
        std::string key = it.key();
        json value = it.value();

        NSString* preferenceKey = [NSString stringWithUTF8String:key.c_str()];
        if (!preferenceKey) continue;

        if (value.is_number_integer())
        {
            SetPreference(platform_->webViewConfiguration, preferenceKey, [NSNumber numberWithInt:value.get<int>()]);
        }
        else if (value.is_number_float())
        {
            SetPreference(platform_->webViewConfiguration, preferenceKey, [NSNumber numberWithDouble:value.get<double>()]);
        }
        else if (value.is_boolean())
        {
            SetPreference(platform_->webViewConfiguration, preferenceKey, [NSNumber numberWithBool:value.get<bool>()]);
        }
        else if (value.is_string())
        {
            std::string stringValue = value.get<std::string>();
            NSString* preferenceValue = [[NSString alloc] initWithUTF8String:stringValue.c_str()];
            if (preferenceValue)
            {
                SetPreference(platform_->webViewConfiguration, preferenceKey, preferenceValue);
                [preferenceValue release];
            }
        }
    }
}

void Photino::GetTransparentEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.transparentEnabled;
}

void Photino::SetTransparentEnabled(bool enabled)
{
    assert(platform_->window && platform_->webView);
    if (!platform_->window || !platform_->webView) return;

    if (!SetWebViewDrawsBackground(platform_->webView, false))
        return;

    [platform_->window setOpaque:NO];
    [platform_->window setBackgroundColor:enabled ? [NSColor clearColor] : [NSColor windowBackgroundColor]];
    [platform_->window displayIfNeeded];
    [platform_->window invalidateShadow];

    options_.transparentEnabled = enabled;
}

void Photino::ClearBrowserAutoFill() const
{
    //TODO
}

void Photino::NavigateToString(const PlatformString& content) const
{
    assert(platform_->webView);
    if (!platform_->webView) return;

    NSString* nsContent = ToNSString(content);
    if (!nsContent) return;

    [platform_->webView loadHTMLString:nsContent baseURL:nil];
}

void Photino::NavigateToUrl(const PlatformString& url) const
{
    assert(platform_->webView);
    if (!platform_->webView || url.empty()) return;

    NSString* nsUrlString = ToNSString(url);
    if (!nsUrlString) return;

    NSURL* nsUrl = [NSURL URLWithString:nsUrlString];
    if (!nsUrl) return;

    NSURLRequest* nsRequest = [NSURLRequest requestWithURL:nsUrl];
    if (!nsRequest) return;

    [platform_->webView loadRequest:nsRequest];
}

void Photino::SendWebMessage(const PlatformString& message) const
{
    assert(platform_->webView);
    if (!platform_->webView) return;

    PlatformString script;
    script.append("__dispatchMessageCallback(");
    script.append(json(message).dump(-1, ' ', false, json::error_handler_t::replace));
    script.append(")");

    NSString* javaScriptToEval = ToNSString(script);
    if (!javaScriptToEval) return;

    [platform_->webView evaluateJavaScript:javaScriptToEval completionHandler:nil];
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

    //! Not supported on macOS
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

    // Trackpad pinch is handled by PhotinoWKWebView (magnifyWithEvent:) and gated by this flag;
    // allowsMagnification stays NO so WKWebView does not apply optical magnification to pageZoom.
}

void Photino::GetZoom(int* zoom) const
{
    assert(zoom);
    if (!zoom) return;

    *zoom = options_.zoom;

    if (!platform_->webView) return;

    CGFloat rawValue = [platform_->webView pageZoom];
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

    if (!platform_->webView) return;

    // pageZoom reflows the page like WebView2 ZoomFactor and WebKitGTK zoom level; magnification
    // would only stretch the rendered page. macOS 11+ has pageZoom and our minimum is macOS 12.
    CGFloat newZoom = static_cast<CGFloat>(zoom) / 100.0;
    [platform_->webView setPageZoom:newZoom];

    // KVO reports the change as well; the shared dedup makes the direct call and KVO produce
    // one event even when their order differs.
    int appliedZoom = zoom;
    GetZoom(&appliedZoom);
    NotifyZoomChanged(appliedZoom);
}

void Photino::HandleWebViewZoomChanged()
{
    if (!platform_->webView)
        return;

    int zoom = 0;
    GetZoom(&zoom);
    NotifyZoomChanged(zoom);
}

void Photino::ApplyZoomFactor(const double factor)
{
    if (!options_.zoomEnabled || !platform_->webView)
        return;

    if (!(factor > 0.0))
        return;

    // Scale the engine's fractional pageZoom directly: rounding every pinch step to whole
    // percent would make slow gestures stall (100% * 1.003 stays 100% after rounding). The
    // public value and ZoomChanged stay integer.
    double newZoom = static_cast<double>([platform_->webView pageZoom]) * factor;
    newZoom = std::clamp(newZoom, 0.25, 5.0);
    [platform_->webView setPageZoom:static_cast<CGFloat>(newZoom)];

    NotifyZoomChanged(static_cast<int>((newZoom * 100.0) + 0.5));
}

void Photino::DetachZoomObserver()
{
    if (!platform_->webView)
        return;

    [static_cast<PhotinoWKWebView*>(platform_->webView) detachZoomObserver];
}


bool Photino::CanReloadWebView() const
{
    if (!platform_->webView) return false;

    // A document loaded with LoadString has no URL of its own: WKWebView reports about:blank,
    // and reload() would navigate there, leaving an empty window.
    NSURL* const url = [platform_->webView URL];
    if (!url) return false;

    return ![[url absoluteString] isEqualToString:@"about:blank"];
}

void Photino::ReloadWebView() const
{
    if (!CanReloadWebView()) return;

    [platform_->webView reload];
}

bool Photino::CanGoBack() const
{
    if (!platform_->webView) return false;

    return [platform_->webView canGoBack];
}

void Photino::GoBack() const
{
    if (!CanGoBack()) return;

    [platform_->webView goBack];
}

bool Photino::CanGoForward() const
{
    if (!platform_->webView) return false;

    return [platform_->webView canGoForward];
}

void Photino::GoForward() const
{
    if (!CanGoForward()) return;

    [platform_->webView goForward];
}

PlatformString Photino::GetCurrentUrl() const
{
    if (!platform_->webView) return {};

    NSURL* const url = [platform_->webView URL];
    if (!url) return {};

    NSString* const absoluteString = [url absoluteString];
    if (!absoluteString) return {};

    const char* const utf8 = [absoluteString UTF8String];
    if (!utf8 || !*utf8) return {};

    return PlatformString(utf8);
}

bool Photino::CanOpenDevTools() const
{
    // WKWebView has no public API to open the Web Inspector, so the menu backend creates the
    // OpenDevTools item disabled and the role never reaches OpenDevTools().
    return false;
}

void Photino::OpenDevTools() const
{
    // Unreachable by design: CanOpenDevTools() is false, so the item is created disabled.
    assert(false);
}

void Photino::GetDevToolsEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = options_.devToolsEnabled;
}

void Photino::SetDevToolsEnabled(const bool enabled)
{
    options_.devToolsEnabled = enabled;

    SetPreference(platform_->webViewConfiguration, @"developerExtrasEnabled", enabled ? @YES : @NO);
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
    //! Not supported on macOS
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
    //! Not supported on macOS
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
    //! Not supported on macOS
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
    //! Not supported on macOS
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
    //! Not supported on macOS
}

void Photino::GetGrantBrowserPermissions(bool* grant) const
{
    assert(grant);
    if (!grant) return;

    *grant = options_.grantBrowserPermissions;
}

//! Always enabled on macOS. This is always true.
void Photino::GetMediaAutoplayEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = true;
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

//! Not supported on macOS. This is always false.
void Photino::GetSmoothScrollingEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

    *enabled = false;
}

void Photino::GetIgnoreCertificateErrorsEnabled(bool* enabled) const
{
    assert(enabled);
    if (!enabled) return;

	*enabled = options_.ignoreCertificateErrorsEnabled;
}

void Photino::SetUserAgent(const PlatformString& userAgent)
{
    options_.userAgent = userAgent;

    if (!platform_->webView) return;

    NSString* nsUserAgent = ToNSString(userAgent);
    if (!nsUserAgent) return;

    [platform_->webView setCustomUserAgent:nsUserAgent];
}

void Photino::AddCustomSchemeHandlers()
{
    assert(!platform_->webView);
    if (platform_->webView) return;

    assert(platform_->webViewConfiguration);
    if (!platform_->webViewConfiguration || !customSchemeCallback_) return;

    for (const auto& scheme : customSchemeNames_)
    {
        NSString* nsScheme = ToNSString(scheme);
        if (!nsScheme) continue;

        UrlSchemeHandler* schemeHandler = [[UrlSchemeHandler alloc] init];
        if (!schemeHandler) continue;

        schemeHandler->photino = this;

        @try
        {
            [platform_->webViewConfiguration setURLSchemeHandler:schemeHandler forURLScheme:nsScheme];
        }
        @catch (NSException* exception)
        {
            [schemeHandler release];
            continue;
        }

        [schemeHandler release];
    }
}

bool Photino::RegisterCustomSchemeName(const PlatformString& scheme)
{
    if (scheme.empty())
        return false;

    if (!platform_->webViewConfiguration)
        return true;

    return platform_->webView == nil;
}

void Photino::AttachWebView()
{
    assert(platform_->window && platform_->webViewConfiguration);
    if (!platform_->window || !platform_->webViewConfiguration)
        std::abort();

    NSString* initScriptSource = @"window.__receiveMessageCallbacks = [];"
			"window.__dispatchMessageCallback = function(message) {"
			"	window.__receiveMessageCallbacks.forEach(function(callback) { callback(message); });"
			"};"
			"window.external = {"
			"	sendMessage: function(message) {"
			"		window.webkit.messageHandlers.photinointerop.postMessage(message);"
			"	},"
			"	receiveMessage: function(callback) {"
			"		window.__receiveMessageCallbacks.push(callback);"
			"	}"
			"};";

    // window.external is the documented way for WebView content to reach the host, so it is
    // injected into every frame; a message from an iframe arrives with that frame's
    // frameInfo.request.URL as the sender URI.
    WKUserScript* initScript = [[WKUserScript alloc]
        initWithSource: initScriptSource
        injectionTime: WKUserScriptInjectionTimeAtDocumentStart
        forMainFrameOnly:NO];
    if (!initScript)
        std::abort();

    WKUserContentController* userContentController = [WKUserContentController new];
    if (!userContentController)
        std::abort();

    [userContentController addUserScript:initScript];
    [initScript release];

    platform_->uiDelegate = [[UiDelegate alloc] init];
    if (!platform_->uiDelegate)
        std::abort();

    platform_->uiDelegate->photino = this;
    platform_->uiDelegate->window = platform_->window;

    [userContentController addScriptMessageHandler:platform_->uiDelegate name:@"photinointerop"];

    platform_->webViewConfiguration.userContentController = userContentController;
    [userContentController release];

    platform_->webView = [[PhotinoWKWebView alloc]
        initWithFrame: platform_->window.contentView.frame
        configuration: platform_->webViewConfiguration];
    if (!platform_->webView)
        std::abort();

    platform_->navigationDelegate = [[NavigationDelegate alloc] init];
    if (!platform_->navigationDelegate)
        std::abort();

    platform_->navigationDelegate->photino = this;
    platform_->navigationDelegate->window = platform_->window;

    platform_->webView.UIDelegate = platform_->uiDelegate;
    platform_->webView.navigationDelegate = platform_->navigationDelegate;

    [platform_->webView setAutoresizingMask: NSViewWidthSizable | NSViewHeightSizable];
    [platform_->window.contentView addSubview: platform_->webView];
    [platform_->window.contentView setAutoresizesSubviews:true];

    // Configure zoom state before KVO is connected so the startup zoom is applied silently:
    // lastReportedZoom_ already equals options_.zoom when SetZoom runs below.
    [platform_->webView setAllowsMagnification:NO];
    lastReportedZoom_ = options_.zoom;
    [(PhotinoWKWebView*)platform_->webView configureZoomObserver:this];

    // Apply the startup zoom before the first navigation so the first rendered frame already
    // uses the requested scale, matching the Windows and Linux backends.
    if (options_.zoom != 100)
        SetZoom(options_.zoom);

    SetTransparentEnabled(options_.transparentEnabled);

    SetUserAgent(options_.userAgent);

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
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];
        [alert setMessageText:@"Neither StartUrl nor StartString was specified"];
        [alert runModal];
        std::abort();
    }
}

const char* Photino::GetWebKitVersion()
{
    static std::string version;

    @autoreleasepool
    {
        NSBundle* bundle = [NSBundle bundleForClass:[WKWebView class]];
        if (!bundle)
        {
            version.clear();
            return nullptr;
        }

        id value = [bundle objectForInfoDictionaryKey:@"CFBundleVersion"];
        if (![value isKindOfClass:[NSString class]] || [value length] == 0)
        {
            version.clear();
            return nullptr;
        }

        version = [static_cast<NSString*>(value) UTF8String];
        return version.empty() ? nullptr : version.c_str();
    }
}