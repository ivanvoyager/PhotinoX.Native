#include "Photino.JavaScriptExecutor.h"

#include "Photino.h"
#include "Photino.Strings.h"
#include "Photino.Windows.State.h"

#include <WebView2.h>
#include <Windows.h>
#include <wrl.h>

#include <memory>
#include <string>

using namespace Microsoft::WRL;

namespace PhotinoX::Native
{
    namespace
    {
        std::string WideToUtf8String(const wchar_t* value)
        {
            if (value == nullptr)
                return {};

            return ToUtf8String(PlatformString(value));
        }

        // Completes one ExecuteScript operation from the WebView2 ExecuteScriptWithResult
        // callback. The callback may arrive after the window closed: the close path already
        // completed the operation with Closed, so CompleteOperation() ignores this late result
        // and only drops the engine's reference to the native operation.
        void CompleteWindowsScriptOperation(const std::shared_ptr<ScriptOperation>& operation, HRESULT result,
            ICoreWebView2ExecuteScriptResult* scriptResult) noexcept
        {
            if (!operation)
                return;

            try
            {
                if (FAILED(result) || scriptResult == nullptr)
                {
                    JavaScriptExecutor::FailOperation(operation);
                    return;
                }

                BOOL succeeded = FALSE;
                scriptResult->get_Succeeded(&succeeded);

                if (succeeded)
                {
                    wil::unique_cotaskmem_string json;
                    std::string resultJson = "null";
                    if (SUCCEEDED(scriptResult->get_ResultAsJson(&json)) && json)
                        resultJson = WideToUtf8String(json.get());

                    JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::Ok, resultJson.c_str(), nullptr, true);
                    return;
                }

                std::string name;
                std::string message;
                std::string detail;
                UINT32 line = 0;
                UINT32 column = 0;

                wil::com_ptr<ICoreWebView2ScriptException> exception;
                if (SUCCEEDED(scriptResult->get_Exception(&exception)) && exception)
                {
                    wil::unique_cotaskmem_string exceptionName;
                    wil::unique_cotaskmem_string exceptionMessage;
                    wil::unique_cotaskmem_string exceptionDetail;

                    exception->get_Name(&exceptionName);
                    exception->get_Message(&exceptionMessage);
                    exception->get_LineNumber(&line);
                    exception->get_ColumnNumber(&column);
                    exception->get_ToJson(&exceptionDetail);

                    name = WideToUtf8String(exceptionName.get());
                    message = WideToUtf8String(exceptionMessage.get());
                    detail = WideToUtf8String(exceptionDetail.get());
                }

                // message is required in exceptionJson. throw "str" has an empty Name and
                // Message with the value only in ToJson, and a completion that failed without
                // an exception object has no fields at all.
                if (message.empty())
                    message = name.empty() ? "JavaScript exception" : name;

                const std::string exceptionJson = BuildScriptExceptionJson(
                    name, message, static_cast<int>(line), static_cast<int>(column), detail);

                JavaScriptExecutor::CompleteOperation(operation, PhotinoScriptStatus::JavaScriptException, nullptr, exceptionJson.c_str(), true);
            }
            catch (...)
            {
                // Result preparation allocates (UTF-16 to UTF-8, JSON): complete through the
                // single failure path instead of letting an exception escape the noexcept
                // callback.
                JavaScriptExecutor::FailOperation(operation);
            }
        }
    }

    PhotinoScriptStatus JavaScriptExecutor::BeginExecute(const std::shared_ptr<ScriptOperation>& operation,
        const PlatformString& script) noexcept
    {
        try
        {
            WindowsState& platform = window_.Platform();
            // The window thread is the UI thread WebView2 is bound to. CheckAccess() only tracks
            // an active Run() loop and would be false before Run or on a different dispatcher
            // thread than the one that created the window.
            if (platform.hWnd && GetWindowThreadProcessId(platform.hWnd, nullptr) != GetCurrentThreadId())
                return PhotinoScriptStatus::WrongThread;

            if (!platform.webViewController || !platform.webViewWindow)
                return PhotinoScriptStatus::NotAvailable;

            const auto webViewWithResult = platform.webViewWindow.try_query<ICoreWebView2_21>();
            if (!webViewWithResult)
                return PhotinoScriptStatus::NotSupported;

            // The completion handler keeps the native operation alive, not the caller state:
            // after the window closes the caller state is already released, so a late callback
            // only finds a completed operation and does nothing.
            const HRESULT hr = webViewWithResult->ExecuteScriptWithResult(script.c_str(),
                Callback<ICoreWebView2ExecuteScriptWithResultCompletedHandler>(
                    [operation](HRESULT result, ICoreWebView2ExecuteScriptResult* scriptResult) -> HRESULT
                    {
                        CompleteWindowsScriptOperation(operation, result, scriptResult);
                        return S_OK;
                    }).Get());

            if (FAILED(hr))
            {
                // WebView2 refused the call synchronously (0x8007139F after the controller
                // closed, for example): the engine did not take the operation, so this is an
                // immediate rejection unless a reentrant Close() already completed it.
                return hr == HRESULT_FROM_WIN32(ERROR_INVALID_STATE)
                    ? PhotinoScriptStatus::Closed
                    : PhotinoScriptStatus::NotAvailable;
            }

            return PhotinoScriptStatus::Ok;
        }
        catch (...)
        {
            // Handler creation can allocate; report a rejection so Execute() runs the single
            // failure path instead of terminating inside noexcept.
            return PhotinoScriptStatus::NotAvailable;
        }
    }
}
