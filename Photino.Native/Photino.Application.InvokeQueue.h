#pragma once

#include "Photino.Callbacks.h"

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

        // False when the entry is not accepted: null callbacks, a stopped or shutting down
        // application, or an allocation failure.
        bool Push(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept;

        // True while entries are waiting. Callers use it to decide whether posting another
        // dispatch pass is worth it at all.
        bool HasPending() const noexcept;

        // Runs the queued entries until shutdown and releases the ones left over. False when
        // the call did not happen on the dispatcher thread, so nothing was touched.
        bool Process() noexcept;

        // Releases everything still queued without invoking it.
        void ReleaseAll() noexcept;
    };
} // namespace PhotinoX::Native
