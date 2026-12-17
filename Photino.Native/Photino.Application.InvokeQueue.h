#pragma once

#include "Photino.Callbacks.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace PhotinoX::Native
{
    class PhotinoApplication;

    // The calls waiting for the dispatcher thread. An entry is accepted only while the
    // application runs and is not shutting down, and every accepted entry is either invoked
    // by the dispatcher or released, never both and never neither.
    class InvokeQueue final
    {
      private:
        struct PendingInvoke final
        {
            InvokeStateCallback callback = nullptr;
            ReleaseStateCallback release = nullptr;
            void* state = nullptr;
        };

        PhotinoApplication& application_;
        mutable std::mutex mutex_;
        std::deque<PendingInvoke> items_;

      public:
        explicit InvokeQueue(PhotinoApplication& application) noexcept;

        InvokeQueue(const InvokeQueue&) = delete;
        InvokeQueue& operator=(const InvokeQueue&) = delete;

        // Delivers the call on the dispatcher thread and waits for it: inline when the caller
        // already is that thread, through the queue otherwise. False when the application is
        // shutting down or the entry was released before the dispatcher ran it.
        bool Invoke(InvokeStateCallback callback, void* state);

        // Background-caller path for synchronous delivery bound to one prepared or active run
        // generation. False when the generation is no longer active, shutdown is in progress,
        // or the entry is released before the dispatcher ran it. The dispatcher-thread inline
        // path is handled by PhotinoApplication::InvokePrepared() before calling in.
        bool InvokePrepared(std::uint64_t runGeneration, InvokeStateCallback callback, void* state);

        // False when the entry is not accepted: null callbacks, a stopped or shutting down
        // application, or an allocation failure.
        bool Push(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept;

        // Same storage as Push, but the caller has already validated the current run lifecycle
        // (preparing or running with a matching generation). Only callback validity and
        // allocation can fail.
        bool PushPrepared(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept;

        // True while entries are waiting. Callers use it to decide whether posting another
        // dispatch pass is worth it at all.
        bool HasPending() const noexcept;

#ifndef NDEBUG
        // Number of entries currently waiting for the dispatcher thread. Diagnostic only: the
        // smoke harness uses it to wait until a prepared call is accepted before aborting.
        std::size_t PendingCount() const noexcept;
#endif

        // Runs the queued entries until shutdown and releases the ones left over. False when
        // the call did not happen on the dispatcher thread, so nothing was touched.
        bool Process() noexcept;

        // Releases everything still queued without invoking it.
        void ReleaseAll() noexcept;

      private:
        bool PushCore(InvokeStateCallback callback, ReleaseStateCallback release, void* state, bool requireRunning) noexcept;
    };
} // namespace PhotinoX::Native
