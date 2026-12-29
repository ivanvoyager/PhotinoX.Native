#include "Photino.JavaScriptExecutor.h"

#include "Photino.Application.h"
#include "Photino.h"
#include "Photino.Linux.Internal.h"
#include "Photino.Linux.State.h"

#include <JavaScriptCore/JavaScript.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

#include <memory>
#include <new>
#include <string>

namespace PhotinoX::Native
{
    // WebKitGTK has no destroy-notify for the evaluate_javascript userdata, so the heap holder
    // owns the native operation reference and is freed in the callback. When the view is
    // destroyed the callback still arrives (the close path has already completed the operation
    // with Closed, so the late completion is ignored there).
    struct LinuxScriptCallbackData final
    {
        std::shared_ptr<ScriptOperation> operation;
    };

    static void script_evaluated(GObject* object, GAsyncResult* result, gpointer userdata)
    {
        std::unique_ptr<LinuxScriptCallbackData> data(static_cast<LinuxScriptCallbackData*>(userdata));
        if (!data || !data->operation)
            return;

        const std::shared_ptr<ScriptOperation>& operation = data->operation;

        try
        {
            GError* rawError = nullptr;
            GObjectPtr<JSCValue> value(webkit_web_view_evaluate_javascript_finish(
                WEBKIT_WEB_VIEW(object), result, &rawError));
            std::unique_ptr<GError, decltype(&g_error_free)> error(rawError, &g_error_free);

            if (error)
            {
                const bool unsupportedResult = g_error_matches(error.get(), WEBKIT_JAVASCRIPT_ERROR, WEBKIT_JAVASCRIPT_ERROR_INVALID_RESULT);
                const bool scriptFailed = g_error_matches(error.get(), WEBKIT_JAVASCRIPT_ERROR, WEBKIT_JAVASCRIPT_ERROR_SCRIPT_FAILED);
                const std::string message = error->message != nullptr ? error->message : "JavaScript exception";

                if (unsupportedResult)
                {
                    // The engine cannot represent the result (DOM node, function, Promise).
                    const std::string diagnostic = BuildScriptDiagnosticJson("the engine cannot represent this JavaScript result type");
                    JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::NotSupported, nullptr, diagnostic.c_str(), true);
                    return;
                }

                if (scriptFailed)
                {
                    // The GError message carries the whole "<uri>:<line>[:<col>]: <text>" text;
                    // it is not parsed in v1, so line and column stay unknown.
                    const std::string exceptionJson = BuildScriptExceptionJson({}, message, 0, 0, {});
                    JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::JavaScriptException, nullptr, exceptionJson.c_str(), true);
                    return;
                }

                JavaScriptExecutor::FailOperation(operation);
                return;
            }

            std::string resultJson = "null";
            if (value)
            {
                // undefined gives no JSON (jsc_value_to_json returns NULL) and a cyclic object
                // gives NULL as well; both are documented as "null", like WebView2 reports them.
                if (!jsc_value_is_undefined(value.get()))
                {
                    gchar* rawJson = jsc_value_to_json(value.get(), 0);
                    if (rawJson != nullptr)
                    {
                        std::unique_ptr<gchar, decltype(&g_free)> jsonText(rawJson, &g_free);
                        resultJson = rawJson;
                    }
                }
            }

            JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::Ok, resultJson.c_str(), nullptr, true);
        }
        catch (...)
        {
            // Result preparation allocates (GError text, JSON serialization, exception payload):
            // complete through the single failure path instead of letting a C++ exception cross
            // the GLib callback boundary.
            JavaScriptExecutor::FailOperation(operation);
        }
    }

    PhotinoScriptStatus JavaScriptExecutor::BeginExecute(const std::shared_ptr<ScriptOperation>& operation,
        const PlatformString& script) noexcept
    {
        try
        {
            // GTK/WebKit must be called on the GTK main thread. The C ABI requires the UI thread,
            // so reject a non-main caller instead of invoking WebKitGTK from an arbitrary thread.
            // IsMainThread checks the thread identity itself; PhotinoApplication::CheckAccess()
            // only reports an active Run() loop and would reject the main thread before Run
            // starts.
            if (!PhotinoApplication::IsMainThread())
                return PhotinoScriptStatus::WrongThread;

            LinuxState& platform = window_.Platform();
            if (!platform.webview)
                return PhotinoScriptStatus::NotAvailable;

            auto data = std::unique_ptr<LinuxScriptCallbackData>(
                new (std::nothrow) LinuxScriptCallbackData{operation});
            if (!data)
                return PhotinoScriptStatus::NotAvailable;

            webkit_web_view_evaluate_javascript(
                WEBKIT_WEB_VIEW(platform.webview),
                script.c_str(),
                -1,
                nullptr,
                nullptr,
                nullptr,
                script_evaluated,
                data.get());

            data.release();
            return PhotinoScriptStatus::Ok;
        }
        catch (...)
        {
            return PhotinoScriptStatus::NotAvailable;
        }
    }
}
