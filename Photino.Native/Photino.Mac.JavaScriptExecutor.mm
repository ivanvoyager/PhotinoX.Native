#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

#include "Photino.JavaScriptExecutor.h"

#include "Photino.h"
#include "Photino.Strings.h"
#include "Photino.Mac.State.h"

#include <cassert>
#include <memory>
#include <string>
#include <unordered_set>

namespace PhotinoX::Native
{
    namespace
    {
        // WebKit does not expose public constants for these userInfo keys; the keys are the
        // literal strings below (verified on macOS 26.6.2 / WebKit 21624.5.1.11.3).
        NSString* const kMacJavaScriptExceptionMessage = @"WKJavaScriptExceptionMessage";
        NSString* const kMacJavaScriptExceptionLineNumber = @"WKJavaScriptExceptionLineNumber";
        NSString* const kMacJavaScriptExceptionColumnNumber = @"WKJavaScriptExceptionColumnNumber";
        NSString* const kMacJavaScriptExceptionSourceURL = @"WKJavaScriptExceptionSourceURL";

        // WKWebView hands cyclic objects over as successful results, and NSJSONSerialization
        // (like -description) recurses into them until the process crashes, so the graph is
        // walked with identity checks before serialization. The depth limit catches graphs that
        // are too deep to serialize even without a cycle. Both cases fall back to "null", like
        // WebView2 reports them.
        bool MacValueHasCycle(id value, std::unordered_set<const void*>& path, NSUInteger depth)
        {
            if (depth > 128)
                return true;

            if (![value isKindOfClass:[NSArray class]] && ![value isKindOfClass:[NSDictionary class]])
                return false;

            const void* identity = (const void*)value;
            if (!path.insert(identity).second)
                return true;

            bool cyclic = false;
            if ([value isKindOfClass:[NSArray class]])
            {
                for (id item in (NSArray*)value)
                {
                    if (MacValueHasCycle(item, path, depth + 1))
                    {
                        cyclic = true;
                        break;
                    }
                }
            }
            else
            {
                NSDictionary* dictionary = (NSDictionary*)value;
                for (id key in dictionary)
                {
                    if (MacValueHasCycle([dictionary objectForKey:key], path, depth + 1))
                    {
                        cyclic = true;
                        break;
                    }
                }
            }

            path.erase(identity);
            return cyclic;
        }

        std::string MacStringFromNSString(NSString* value)
        {
            if (value == nil)
                return {};

            const char* utf8 = [value UTF8String];
            return utf8 != nullptr ? std::string(utf8) : std::string();
        }

        std::string MacJsonFromResult(id result)
        {
            if (result == nil || result == [NSNull null])
                return "null";

            std::unordered_set<const void*> path;
            if (MacValueHasCycle(result, path, 0))
                return "null";

            // NSJSONSerialization needs an array or dictionary at the top level; wrapping the
            // value in a one-element array covers every scalar and every supported macOS
            // version. The outer brackets are stripped afterwards.
            @try
            {
                NSData* data = [NSJSONSerialization dataWithJSONObject:@[result] options:0 error:nil];
                if (data == nil || data.length < 2)
                    return "null";

                const std::string wrapped(static_cast<const char*>(data.bytes), data.length);
                return wrapped.substr(1, wrapped.size() - 2);
            }
            @catch (NSException* exception)
            {
                return "null";
            }
        }

        // Completes one ExecuteScript operation from the evaluateJavaScript completion block.
        // The block may run after the window closed (WebKit delivers it even after the WKWebView
        // was deallocated); the close path has already completed the operation with Closed, so
        // the late result is ignored there and only drops the engine's reference.
        void CompleteMacScriptOperation(const std::shared_ptr<ScriptOperation>& operation, id result, NSError* error) noexcept
        {
            if (!operation)
                return;

            try
            {
                if (error != nil)
                {
                    if ([[error domain] isEqualToString:WKErrorDomain] && [error code] == WKErrorJavaScriptResultTypeIsUnsupported)
                    {
                        const std::string diagnostic = BuildScriptDiagnosticJson("the engine cannot represent this JavaScript result type");
                        JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::NotSupported, nullptr, diagnostic.c_str(), true);
                        return;
                    }

                    if ([[error domain] isEqualToString:WKErrorDomain] && [error code] == WKErrorJavaScriptExceptionOccurred)
                    {
                        NSDictionary* userInfo = [error userInfo];
                        id messageValue = [userInfo objectForKey:kMacJavaScriptExceptionMessage];
                        NSString* message = [messageValue isKindOfClass:[NSString class]] ? (NSString*)messageValue : nil;
                        if (message == nil)
                            message = [error localizedDescription];

                        id lineValue = [userInfo objectForKey:kMacJavaScriptExceptionLineNumber];
                        id columnValue = [userInfo objectForKey:kMacJavaScriptExceptionColumnNumber];
                        NSNumber* line = [lineValue isKindOfClass:[NSNumber class]] ? (NSNumber*)lineValue : nil;
                        NSNumber* column = [columnValue isKindOfClass:[NSNumber class]] ? (NSNumber*)columnValue : nil;

                        id sourceValue = [userInfo objectForKey:kMacJavaScriptExceptionSourceURL];
                        NSString* source = nil;
                        if ([sourceValue isKindOfClass:[NSURL class]])
                            source = [(NSURL*)sourceValue absoluteString];
                        else if ([sourceValue isKindOfClass:[NSString class]])
                            source = (NSString*)sourceValue;

                        const std::string exceptionJson = BuildScriptExceptionJson(
                            {},
                            MacStringFromNSString(message),
                            line != nil ? [line intValue] : 0,
                            column != nil ? [column intValue] : 0,
                            MacStringFromNSString(source));

                        JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::JavaScriptException, nullptr, exceptionJson.c_str(), true);
                        return;
                    }

                    JavaScriptExecutor::FailOperation(operation);
                    return;
                }

                const std::string resultJson = MacJsonFromResult(result);
                JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::Ok, resultJson.c_str(), nullptr, true);
            }
            catch (...)
            {
                // Result preparation allocates (NSJSONSerialization wrapper, exception JSON):
                // complete through the single failure path instead of letting a C++ exception
                // escape the Objective-C block.
                JavaScriptExecutor::FailOperation(operation);
            }
        }
    }

    PhotinoScriptStatus JavaScriptExecutor::BeginExecute(const std::shared_ptr<ScriptOperation>& operation,
        const PlatformString& script) noexcept
    {
        try
        {
            // WKWebView terminates the process when evaluateJavaScript runs off the main thread
            // (crashDueToApplicationCallingMainThreadOnlyWebKitAPIFromBackgroundThread). The C
            // ABI requires the UI thread, so reject a non-main caller in release builds too
            // instead of letting WebKit abort the process. IsMainThread checks the thread
            // identity itself; PhotinoApplication::CheckAccess() only reports an active Run()
            // loop and would reject the main thread before Run starts.
            if (![NSThread isMainThread])
                return PhotinoScriptStatus::WrongThread;

            MacState& platform = window_.Platform();
            if (!platform.webView)
                return PhotinoScriptStatus::NotAvailable;

            NSString* javaScript = ToNSString(script);
            if (javaScript == nil)
                return PhotinoScriptStatus::InvalidArgument;

            // The block keeps the native operation alive. It must capture a copy of the
            // shared_ptr by value: a block capturing the const std::shared_ptr<...>& parameter
            // captures the reference itself (Clang blocks do not copy the referent of a C++
            // reference), which dangles once this function returns. After the window closes the
            // operation is already completed with Closed, so a late completion is a no-op and
            // only releases the reference when WebKit drops the block.
            const std::shared_ptr<ScriptOperation> capturedOperation = operation;
            [platform.webView evaluateJavaScript:javaScript completionHandler:^(id result, NSError* error) {
                CompleteMacScriptOperation(capturedOperation, result, error);
            }];

            return PhotinoScriptStatus::Ok;
        }
        catch (...)
        {
            return PhotinoScriptStatus::NotAvailable;
        }
    }
}
