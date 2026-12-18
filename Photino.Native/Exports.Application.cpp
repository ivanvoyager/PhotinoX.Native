#include "Photino.Application.h"
#include "Photino.Application.InitParams.h"
#include "Photino.Export.h"

using namespace PhotinoX::Native;

extern "C"
{
    // Runs the application and blocks until the message loop exits. initParams supplies the
    // application options and callbacks and must match the ABI size and version. Returns the
    // application exit code, or -1 when Run throws before entering the loop.
    PHOTINO_EXPORT int PhotinoApplication_Run(const PhotinoApplicationInitParams* initParams)
    {
        try
        {
            return PhotinoApplication::Instance().Run(initParams);
        }
        catch (...)
        {
            return -1;
        }
    }

    // Requests application shutdown. exitCode is returned by Run; force bypasses cancellable
    // ShutdownRequested handling. Safe to call from any thread and before Run, where the request
    // is stored for the next run.
    PHOTINO_EXPORT void PhotinoApplication_Shutdown(const int exitCode, bool force)
    {
        PhotinoApplication::Instance().Shutdown(exitCode, force);
    }

    // Returns true while Run is active. False before Run starts and after it returns.
    PHOTINO_EXPORT bool PhotinoApplication_IsRunning()
    {
        return PhotinoApplication::Instance().IsRunning();
    }

    // Returns true once shutdown has been requested and until the next Run resets it.
    PHOTINO_EXPORT bool PhotinoApplication_IsShuttingDown()
    {
        return PhotinoApplication::Instance().IsShuttingDown();
    }

    // Returns true when the calling thread currently has dispatcher access. Static on purpose:
    // querying access never constructs the application singleton, so it is safe from any thread
    // before Run.
    PHOTINO_EXPORT bool PhotinoApplication_CheckAccess()
    {
        return PhotinoApplication::CheckAccess();
    }

    // Returns true when the calling thread satisfies Run()'s thread requirement. Static on
    // purpose: the managed binding checks it before Run(), without constructing the singleton
    // or initializing platform UI state.
    PHOTINO_EXPORT bool PhotinoApplication_IsMainThread()
    {
        return PhotinoApplication::IsMainThread();
    }

    // Executes callback synchronously on the dispatcher thread and waits for it. Returns false
    // when the application is shutting down, cannot accept the entry, or releases it before it
    // was invoked.
    PHOTINO_EXPORT bool PhotinoApplication_Invoke(const InvokeStateCallback callback, void* state)
    {
        return PhotinoApplication::Instance().Invoke(callback, state);
    }

    // Executes callback synchronously on the dispatcher thread for one run generation. The
    // generation is validated together with queue acceptance; returns false when the generation
    // is stale, shutdown is in progress, or the waiting entry is released.
    PHOTINO_EXPORT bool PhotinoApplication_InvokePrepared(const std::uint64_t runGeneration,
        const InvokeStateCallback callback, void* state)
    {
        return PhotinoApplication::Instance().InvokePrepared(runGeneration, callback, state);
    }

    // Queues callback for asynchronous execution on the dispatcher thread. release is called
    // exactly once if the entry is discarded before running, and never together with callback.
    // Returns false when the entry is not accepted (application not running, shutting down, or
    // allocation failure).
    PHOTINO_EXPORT bool PhotinoApplication_BeginInvoke(const InvokeStateCallback callback, const ReleaseStateCallback release, void* state)
    {
        return PhotinoApplication::Instance().BeginInvoke(callback, release, state);
    }

    // Opens the preparing phase for a future Run and writes its nonzero generation to
    // runGeneration. Returns false when runGeneration is null, another preparation or run is
    // active, or queued operations remain. While preparing, public BeginInvoke still rejects
    // entries, while BeginInvokePrepared accepts them for this generation.
    PHOTINO_EXPORT bool PhotinoApplication_PrepareRun(std::uint64_t* runGeneration)
    {
        return PhotinoApplication::Instance().PrepareRun(runGeneration);
    }

    // Cancels the preparing phase identified by runGeneration, invalidates that generation, and
    // releases entries queued for it without invoking them. Returns false when runGeneration is
    // zero or no longer matches the active preparing phase.
    PHOTINO_EXPORT bool PhotinoApplication_AbortPreparedRun(const std::uint64_t runGeneration)
    {
        return PhotinoApplication::Instance().AbortPreparedRun(runGeneration);
    }

    // Returns true while runGeneration is the active prepared or running generation and the
    // application is not cleaning up or shutting down.
    PHOTINO_EXPORT bool PhotinoApplication_IsRunGenerationActive(const std::uint64_t runGeneration)
    {
        return PhotinoApplication::Instance().IsRunGenerationActive(runGeneration);
    }

#ifndef NDEBUG
    // Diagnostic for the synchronization-context smoke harness: number of entries waiting in
    // the invoke queue. Debug builds only; not part of the shipped public API.
    PHOTINO_EXPORT int PhotinoApplication_GetPendingInvokeCount()
    {
        return static_cast<int>(PhotinoApplication::Instance().PendingInvokeCount());
    }
#endif

    // Queues callback for asynchronous execution on the dispatcher thread for a specific
    // runGeneration. Accepted during the preparing phase and while that run is active and not
    // shutting down; release runs exactly once if the entry is discarded before execution.
    // Returns false when the generation is stale or invalid, shutdown is in progress, or the
    // entry cannot be stored.
    PHOTINO_EXPORT bool PhotinoApplication_BeginInvokePrepared(const std::uint64_t runGeneration,
        const InvokeStateCallback callback, const ReleaseStateCallback release, void* state)
    {
        return PhotinoApplication::Instance().BeginInvokePrepared(runGeneration, callback, release, state);
    }

    // Writes a newly allocated array of native window callback state pointers to *states and its
    // length to *count; free the array with Photino_FreeMemory. Sets *states to null and *count
    // to 0 when there are no windows. Returns false for invalid arguments, missing window-list
    // access, or allocation failure.
    PHOTINO_EXPORT bool PhotinoApplication_GetWindows(void** states, int* count)
    {
        return PhotinoApplication::Instance().GetWindows(states, count);
    }
}