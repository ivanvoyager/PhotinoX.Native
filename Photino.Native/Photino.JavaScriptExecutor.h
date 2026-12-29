#pragma once

#include "Photino.Callbacks.h"
#include "Photino.Enums.h"
#include "Photino.Strings.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace PhotinoX::Native
{
    class Photino;

    // Native state of one accepted ExecuteScript operation; defined in
    // Photino.JavaScriptExecutor.cpp. The executor's pending list and the engine completion
    // callback keep the shared_ptr alive; engine callbacks only pass the pointer through to
    // CompleteOperation()/FailOperation() and never touch the fields.
    struct ScriptOperation;

    // Per-window owner of ExecuteScript operations: the pending list, the terminal callback
    // lifetime and the closed state. Photino owns one instance and calls Close() before the web
    // view is destroyed, so pending operations finish while managed callbacks are still valid.
    // Engine callbacks capture only the shared_ptr of their operation, never this object or the
    // window, so a late completion cannot reach a destroyed executor or Photino.
    class JavaScriptExecutor final
    {
    public:
        explicit JavaScriptExecutor(Photino& window) noexcept;
        ~JavaScriptExecutor();

        JavaScriptExecutor(const JavaScriptExecutor&) = delete;
        JavaScriptExecutor& operator=(const JavaScriptExecutor&) = delete;

        // Accepts the operation and starts it on the platform web view. Returns Ok when the
        // terminal completion callback will follow (it may already have been delivered by a
        // reentrant Close()); any other status is an immediate rejection with no callback and
        // state stays owned by the caller.
        PhotinoScriptStatus Execute(const PlatformString& script,
            ScriptCompletedCallback completed,
            void* state) noexcept;

        // Completes every pending operation with Closed and rejects new ones. Called by Photino on
        // window close before the engine is released; safe to call more than once.
        void Close() noexcept;

        // Delivers the single terminal callback of an operation. Platform callbacks call this
        // with the outcome they produced; a reentrant or late call only finds the operation
        // completed and does nothing. Callback exceptions are contained, and after the callback
        // returns Native never touches state again.
        static void CompleteOperation(const std::shared_ptr<ScriptOperation>& operation,
            PhotinoScriptStatus status,
            Utf8String resultJson,
            Utf8String exceptionJson,
            bool detachFromExecutor) noexcept;

        // Failure path for an accepted operation whose result cannot be prepared (allocation
        // failure or an engine error without exception details): Completion with NotAvailable.
        // Never throws and is a no-op when the operation is already completed.
        static void FailOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept;

    private:
        // Platform start: implemented in Photino.Windows.JavaScriptExecutor.cpp,
        // Photino.Mac.JavaScriptExecutor.mm and Photino.Linux.JavaScriptExecutor.cpp.
        // Hands an accepted operation to the platform web view. Returns Ok when the engine took
        // the call; the completion callback then follows and may even run before this returns,
        // so the executor must not touch the operation after Ok. Any other status means the
        // engine refused the call; Execute() then either rejects the operation or, when a
        // reentrant Close() already completed it, lets that completion stand and reports Ok.
        PhotinoScriptStatus BeginExecute(const std::shared_ptr<ScriptOperation>& operation, const PlatformString& script) noexcept;

        // Claims an operation that BeginExecute refused. Returns true when the rejection won:
        // the operation is marked completed so neither Close() nor a late engine callback
        // invokes the callback, and the caller keeps ownership of state. Returns false when the
        // operation was already completed (Close() owns it), so Execute() must report Ok.
        bool TryRejectOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept;

        // Drops the executor's pending reference to an operation that has already completed or
        // was rejected before the engine took it. Safe to call when the operation is not listed.
        void RemoveOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept;

        Photino& window_;
        std::mutex mutex_;
        std::vector<std::shared_ptr<ScriptOperation>> operations_;
        bool closed_ = false;
    };

    // Builds the JSON object passed to managed as exceptionJson for JavaScriptException. message
    // is always present; name, line, column and detail are included only when the engine provided
    // them (name/detail when non-empty, line/column when greater than zero). Invalid UTF-8 in the
    // engine text is replaced instead of failing serialization; allocations can still throw, so
    // callers run it inside their failure-path try/catch.
    std::string BuildScriptExceptionJson(const std::string& name,
        const std::string& message,
        int line,
        int column,
        const std::string& detail);

    // Builds the JSON object passed to managed as exceptionJson for NotSupported: a diagnostic
    // message only, with the same invalid UTF-8 replacement; allocations can still throw, so
    // callers run it inside their failure-path try/catch.
    std::string BuildScriptDiagnosticJson(const std::string& message);
}
