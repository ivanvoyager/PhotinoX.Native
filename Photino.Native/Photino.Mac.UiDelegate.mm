#ifdef __APPLE__
#import "Photino.Mac.UiDelegate.h"

#include "Photino.h"

using namespace PhotinoX::Native;

namespace
{
    // Serializes the engine-reported security origin the way window.origin does: the default port
    // of the scheme is omitted, an opaque origin is reported as the literal "null" by the caller.
    std::string FormatSecurityOrigin(NSString* protocol, NSString* host, NSInteger port)
    {
        std::string origin = protocol ? protocol.UTF8String : "";
        origin += "://";
        origin += host ? host.UTF8String : "";

        NSInteger defaultPort = 0;
        if ([protocol caseInsensitiveCompare:@"http"] == NSOrderedSame ||
            [protocol caseInsensitiveCompare:@"ws"] == NSOrderedSame)
            defaultPort = 80;
        else if ([protocol caseInsensitiveCompare:@"https"] == NSOrderedSame ||
                 [protocol caseInsensitiveCompare:@"wss"] == NSOrderedSame)
            defaultPort = 443;
        else if ([protocol caseInsensitiveCompare:@"ftp"] == NSOrderedSame)
            defaultPort = 21;

        if (port > 0 && port != defaultPort)
        {
            origin += ':';
            origin += std::to_string(static_cast<long long>(port));
        }
        return origin;
    }
}

@implementation UiDelegate

- (id)init
{
    self = [super init];
    if (self)
    {
        window = nil;
        photino = nullptr;
    }

    return self;
}

- (void)userContentController:(WKUserContentController*)userContentController
        didReceiveScriptMessage:(WKScriptMessage*)message
{
    if (!photino) return;

    if (![message.body isKindOfClass:[NSString class]]) return;

    NSString* body = (NSString*)message.body;
    const char* messageUtf8 = [body UTF8String];
    if (!messageUtf8) return;

    NSURL* url = message.frameInfo.request.URL;
    NSString* uri = url.absoluteString;
    const char* uriUtf8 = uri ? [uri UTF8String] : nullptr;

    // The origin comes from the sending frame's WKSecurityOrigin. An existing origin object with an
    // empty protocol or host is a confirmed opaque origin ("null"); a missing frame info or security
    // origin stays unknown (nullptr). It is never derived from the URL.
    std::string origin;
    const char* originUtf8 = nullptr;
    WKFrameInfo* frameInfo = message.frameInfo;
    if (frameInfo)
    {
        WKSecurityOrigin* securityOrigin = frameInfo.securityOrigin;
        if (securityOrigin)
        {
            NSString* originProtocol = [securityOrigin protocol];
            NSString* originHost = [securityOrigin host];
            if (originProtocol.length == 0 || originHost.length == 0)
                origin = "null";
            else
                origin = FormatSecurityOrigin(originProtocol, originHost, [securityOrigin port]);
            originUtf8 = origin.c_str();
        }
    }

    // The strings are already UTF-8 and stay alive for the duration of the callback.
    photino->InvokeWebMessageReceived(
        messageUtf8,
        uriUtf8 && *uriUtf8 ? uriUtf8 : "about:blank",
        originUtf8);
}

- (WKWebView*)webView:(WKWebView*)webView
    createWebViewWithConfiguration:(WKWebViewConfiguration*)configuration
    forNavigationAction:(WKNavigationAction*)navigationAction
    windowFeatures:(WKWindowFeatures*)windowFeatures
{
    if (!navigationAction)
        return nil;

    NSURL* url = navigationAction.request.URL;
    NSString* uri = url.absoluteString;
    const char* uriUtf8 = uri ? [uri UTF8String] : nullptr;

    if (photino)
    {
        photino->InvokeNewWindowRequested(
            uriUtf8 && *uriUtf8 ? PlatformString(uriUtf8) : PlatformString("about:blank"));
    }

    // PhotinoX does not create browser-controlled popup windows.
    // Applications can handle this event and open the URI externally if needed.
    return nil;
}

- (void)webView:(WKWebView*)webView
        runJavaScriptAlertPanelWithMessage:(NSString*)message
        initiatedByFrame:(WKFrameInfo*)frame
        completionHandler:(void (^)(void))completionHandler
{
    if (!completionHandler) return;

    NSAlert* alert = [[NSAlert alloc] init];

    [alert setMessageText:@"Alert"];
    [alert setInformativeText:message ?: @""];
    [alert addButtonWithTitle:@"OK"];

    NSWindow* targetWindow = window ?: [webView window];
    if (!targetWindow)
    {
        completionHandler();
        [alert release];
        return;
    }

    [alert beginSheetModalForWindow:targetWindow completionHandler:^(NSModalResponse response) {
        completionHandler();
        [alert release];
    }];
}

- (void)webView:(WKWebView*)webView
        runJavaScriptConfirmPanelWithMessage:(NSString*)message
        initiatedByFrame:(WKFrameInfo*)frame
        completionHandler:(void (^)(BOOL result))completionHandler
{
    if (!completionHandler) return;

    NSAlert* alert = [[NSAlert alloc] init];

    [alert setMessageText:@"Confirm"];
    [alert setInformativeText:message ?: @""];
    
    [alert addButtonWithTitle:@"OK"];
    [alert addButtonWithTitle:@"Cancel"];

    NSWindow* targetWindow = window ?: [webView window];
    if (!targetWindow)
    {
        completionHandler(NO);
        [alert release];
        return;
    }

    [alert beginSheetModalForWindow:targetWindow completionHandler:^(NSModalResponse response) {
        completionHandler(response == NSAlertFirstButtonReturn);
        [alert release];
    }];
}

- (void)webView:(WKWebView*)webView
        runJavaScriptTextInputPanelWithPrompt:(NSString*)prompt
        defaultText:(NSString*)defaultText
        initiatedByFrame:(WKFrameInfo*)frame
        completionHandler:(void (^)(NSString*result))completionHandler
{
    if (!completionHandler) return;

    NSAlert* alert = [[NSAlert alloc] init];

    [alert setMessageText:@"Prompt"];
    [alert setInformativeText:prompt ?: @""];
    
    [alert addButtonWithTitle:@"OK"];
    [alert addButtonWithTitle:@"Cancel"];
    
    NSTextField* input = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 200, 24)];
    [input setStringValue:defaultText ?: @""];
    [alert setAccessoryView:input];

    NSWindow* targetWindow = window ?: [webView window];
    if (!targetWindow)
    {
        completionHandler(nil);
        [input release];
        [alert release];
        return;
    }

    [alert beginSheetModalForWindow:targetWindow completionHandler:^(NSModalResponse response) {
        [input validateEditing];
        NSString* result = response == NSAlertFirstButtonReturn
            ? [[[input stringValue] retain] autorelease]
            : nil;

        completionHandler(result);

        [input release];
        [alert release];
    }];
}

- (void)webView:(WKWebView*)webView 
        runOpenPanelWithParameters:(WKOpenPanelParameters*)parameters 
        initiatedByFrame:(WKFrameInfo*)frame 
        completionHandler:(void (^)(NSArray<NSURL *> *URLs))completionHandler
{
    if (!completionHandler) return;

    if (!parameters)
    {
        completionHandler(nil);
        return;
    }

    NSOpenPanel* openDlg = [NSOpenPanel openPanel];
    [openDlg setCanChooseFiles:![parameters allowsDirectories]];
    [openDlg setCanChooseDirectories:[parameters allowsDirectories]];
    openDlg.allowsMultipleSelection = [parameters allowsMultipleSelection];
    [openDlg setPrompt:NSLocalizedString(@"OK", nil)];

    NSWindow* targetWindow = window ?: [webView window];
    if (!targetWindow)
    {
        completionHandler(nil);
        return;
    }

    [openDlg beginSheetModalForWindow:targetWindow completionHandler:^(NSModalResponse response) {
        completionHandler(response == NSModalResponseOK ? [openDlg URLs] : nil);
    }];
}

- (void)webView:(WKWebView*)webView 
        requestMediaCapturePermissionForOrigin:(WKSecurityOrigin*)origin 
        initiatedByFrame:(WKFrameInfo*)frame 
        type:(WKMediaCaptureType)type 
        decisionHandler:(void (^)(WKPermissionDecision decision))decisionHandler
{
    if (!decisionHandler) return;

    if (!photino)
    {
        decisionHandler(WKPermissionDecisionPrompt);
        return;
    }

    bool grantPermissions = false;
    photino->GetGrantBrowserPermissions(&grantPermissions);

    decisionHandler(grantPermissions ? WKPermissionDecisionGrant : WKPermissionDecisionPrompt);
}

@end

#endif