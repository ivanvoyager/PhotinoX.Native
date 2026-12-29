#include "Photino.JavaScriptExecutor.h"

#include "Photino.h"

#include "Dependencies/json.hpp"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

using json = nlohmann::json;

namespace PhotinoX::Native
{
    // Native state of one ExecuteScript operation. The executor's pending list and the engine
    // completion callback keep the shared_ptr alive. All fields are read under `mutex`, so a
    // reentrant Close() or a late engine callback sees a consistent state. `completed` is claimed
    // exactly once either by CompleteOperation() (the terminal callback follows) or by
    // TryRejectOperation() (the callback never runs and the caller keeps ownership of state).
    struct ScriptOperation final
    {
        std::mutex mutex;                          // guards the fields below
        JavaScriptExecutor* executor = nullptr;    // executor to detach from on completion
        ScriptCompletedCallback onCompleted = nullptr;
        void* state = nullptr;                     // caller state passed to Photino_ExecuteScript
        bool completed = false;                    // claimed once by completion or rejection

        // Claims the single logical outcome of the operation: marks it completed and clears the
        // callback fields so a second completion or rejection sees completed and does nothing.
        // Returns true when this call won. The caller must hold mutex.
        bool TryClaim() noexcept
        {
            if (completed)
                return false;

            completed = true;
            executor = nullptr;
            onCompleted = nullptr;
            state = nullptr;
            return true;
        }
    };

    namespace
    {
        // Invalid UTF-8 from an engine message must not throw across the callback: replace bad
        // bytes instead of failing the whole completion.
        std::string DumpJson(const json& payload)
        {
            return payload.dump(-1, ' ', false, json::error_handler_t::replace);
        }
    }

    JavaScriptExecutor::JavaScriptExecutor(Photino& window) noexcept
        : window_(window)
    {
    }

    JavaScriptExecutor::~JavaScriptExecutor()
    {
        Close();
    }

    PhotinoScriptStatus JavaScriptExecutor::Execute(const PlatformString& script,
        const ScriptCompletedCallback onCompleted,
        void* state) noexcept
    {
        if (onCompleted == nullptr)
            return PhotinoScriptStatus::InvalidArgument;

        std::shared_ptr<ScriptOperation> operation;
        try
        {
            operation = std::make_shared<ScriptOperation>();
        }
        catch (...)
        {
            return PhotinoScriptStatus::NotAvailable;
        }

        operation->executor = this;
        operation->onCompleted = onCompleted;
        operation->state = state;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closed_)
                return PhotinoScriptStatus::Closed;

            try
            {
                operations_.push_back(operation);
            }
            catch (...)
            {
                return PhotinoScriptStatus::NotAvailable;
            }
        }

        const PhotinoScriptStatus status = BeginExecute(operation, script);
        if (status == PhotinoScriptStatus::Ok)
            return status;

        // BeginExecute failed. A reentrant Close() may already have completed the operation while
        // it was in the pending list: its callback ran (or is running) and Native no longer owns
        // state, so returning an error would make the caller free it a second time.
        // TryRejectOperation claims the operation only when no completion won the race.
        if (!TryRejectOperation(operation))
            return PhotinoScriptStatus::Ok;

        return status;
    }

    void JavaScriptExecutor::Close() noexcept
    {
        std::vector<std::shared_ptr<ScriptOperation>> pending;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
            pending.swap(operations_);
        }

        for (const std::shared_ptr<ScriptOperation>& operation : pending)
            CompleteOperation(operation, PhotinoScriptStatus::Closed, nullptr, nullptr, false);
    }

    void JavaScriptExecutor::CompleteOperation(const std::shared_ptr<ScriptOperation>& operation,
        const PhotinoScriptStatus status,
        const Utf8String resultJson,
        const Utf8String exceptionJson,
        const bool detachFromExecutor) noexcept
    {
        if (!operation)
            return;

        JavaScriptExecutor* executor = nullptr;
        ScriptCompletedCallback onCompleted = nullptr;
        void* state = nullptr;

        {
            std::lock_guard<std::mutex> lock(operation->mutex);
            if (operation->completed)
                return;

            executor = operation->executor;
            onCompleted = operation->onCompleted;
            state = operation->state;

            operation->TryClaim();
        }

        // The executor is only touched outside the operation mutex: Close() swaps the pending list
        // out under the executor mutex and then calls back into the operation, so the two locks are
        // never held at the same time.
        if (detachFromExecutor && executor != nullptr)
            executor->RemoveOperation(operation);

        if (onCompleted != nullptr)
        {
            try
            {
                // The caller owns state as soon as the callback is entered and frees it before
                // returning; Native never touches it again.
                onCompleted(status, resultJson, exceptionJson, state);
            }
            catch (...)
            {
                // The callback crossed the C ABI; an exception must not escape the noexcept
                // completion path.
            }
        }
    }

    void JavaScriptExecutor::FailOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept
    {
        CompleteOperation(operation, PhotinoScriptStatus::NotAvailable, nullptr, nullptr, true);
    }

    bool JavaScriptExecutor::TryRejectOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept
    {
        if (!operation)
            return false;

        bool claimed = false;
        {
            std::lock_guard<std::mutex> lock(operation->mutex);
            // Claiming marks completed, which makes rejection and completion mutually exclusive:
            // CompleteOperation() sees completed and never invokes the callback, so the caller
            // gets the error and frees state exactly once.
            claimed = operation->TryClaim();
        }

        // Same lock order as CompleteOperation(): the operation mutex is released before the
        // executor mutex is taken.
        if (claimed)
            RemoveOperation(operation);

        return claimed;
    }

    void JavaScriptExecutor::RemoveOperation(const std::shared_ptr<ScriptOperation>& operation) noexcept
    {
        std::lock_guard<std::mutex> lock(mutex_);
        operations_.erase(
            std::remove(operations_.begin(), operations_.end(), operation),
            operations_.end());
    }

    std::string BuildScriptExceptionJson(const std::string& name,
        const std::string& message,
        const int line,
        const int column,
        const std::string& detail)
    {
        json payload = json::object();
        if (!name.empty())
            payload["name"] = name;
        payload["message"] = message;
        if (line > 0)
            payload["line"] = line;
        if (column > 0)
            payload["column"] = column;
        if (!detail.empty())
            payload["detail"] = detail;

        return DumpJson(payload);
    }

    std::string BuildScriptDiagnosticJson(const std::string& message)
    {
        json payload = json::object();
        payload["message"] = message;
        return DumpJson(payload);
    }

    PhotinoScriptStatus Photino::ExecuteScript(const PlatformString& script,
        const ScriptCompletedCallback onCompleted,
        void* state) noexcept
    {
        if (!javaScriptExecutor_)
            return PhotinoScriptStatus::InvalidArgument;

        return javaScriptExecutor_->Execute(script, onCompleted, state);
    }

    void Photino::CloseJavaScriptExecutor() noexcept
    {
        if (javaScriptExecutor_)
            javaScriptExecutor_->Close();
    }
}
