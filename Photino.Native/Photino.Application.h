#pragma once

#include "Photino.Callbacks.h"
#include "Photino.Enums.h"
#include "Photino.Strings.h"
#include "Photino.Application.InitParams.h"
#include "Photino.Application.Options.h"
#include "Photino.Application.Notifications.h"
#include "Photino.Application.InvokeQueue.h"
#include "Photino.Application.WindowCollection.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace PhotinoX::Native
{
#ifdef _WIN32
    struct WindowsApplicationState;
#elif defined(__linux__)
    struct LinuxApplicationState;
#elif defined(__APPLE__)
    struct MacApplicationState;
#endif
    class Photino;

    // Subscription installed through Photino_SetMenuItemInvokedCallback: the export
    // writes it, the backend reads it when a command is handled, both on the dispatcher thread.
    struct PhotinoMenuItemInvokedCallbackState final
    {
        PhotinoMenuItemInvokedCallback callback = nullptr;
        void* state = nullptr;
    };

    class PhotinoApplication final
    {
      private:
#ifdef _WIN32
        std::unique_ptr<WindowsApplicationState> platform_;
#elif defined(__linux__)
        std::unique_ptr<LinuxApplicationState> platform_;
#elif defined(__APPLE__)
        std::unique_ptr<MacApplicationState> platform_;
#endif
        StartupCallback startupCallback_ = nullptr;
        ShutdownRequestedCallback shutdownRequestedCallback_ = nullptr;
        ExitCallback exitCallback_ = nullptr;
        WindowCollectionChangedCallback windowCollectionChangedCallback_ = nullptr;
        void* callbackState_ = nullptr;

        NotificationActivatedCallback notificationActivatedCallback_ = nullptr;
        NotificationActionActivatedCallback notificationActionActivatedCallback_ = nullptr;
        NotificationInputActivatedCallback notificationInputActivatedCallback_ = nullptr;
        NotificationDismissedCallback notificationDismissedCallback_ = nullptr;
        NotificationFailedCallback notificationFailedCallback_ = nullptr;

        PhotinoMenuItemInvokedCallbackState menuItemInvokedCallbackState_{};

        PhotinoApplicationOptions options_;

        WindowCollection windows_;
        InvokeQueue pendingInvokes_;

        std::mutex lifecycleMutex_;

        std::atomic<std::uint64_t> activeRunGeneration_{0};
        std::atomic<std::uint64_t> nextRunGeneration_{0};

        std::atomic_bool isRunning_{false};
        std::atomic_bool isPreparing_{false};
        std::atomic_bool isCleaningUp_{false};
        std::atomic_bool isInMainLoop_{false};
        std::atomic_bool isShuttingDown_{false};
        std::atomic_bool shutdownCompleted_{false};

        // A shutdown requested before Run() had a loop to shut down. The main window is created
        // before the loop, so a request coming from its callbacks is kept here and taken by the
        // next Run(), which honors it once startup has run.
        std::atomic_bool pendingShutdown_{false};
        std::atomic_bool pendingShutdownForce_{false};
        std::atomic_int pendingShutdownExitCode_{0};

        std::atomic_int exitCode_{0};

        mutable bool isShutdownRequested_ = false;

        std::atomic_bool notificationsInitialized_{false};
        std::atomic_bool notificationsEnabled_{false};

        PhotinoApplication();
        ~PhotinoApplication();

        void ValidateInitParams(const PhotinoApplicationInitParams* initParams);
        void InitializeFromInitParams(const PhotinoApplicationInitParams* initParams);
        void InitializeOptions(const PhotinoApplicationInitParams* initParams);
        void InitializeCallbacks(const PhotinoApplicationInitParams* initParams);
        void InitializeNotificationCallbacks(const PhotinoApplicationInitParams* initParams);
        void Uninitialize(); // Invoked from Run() -> StopRunning()

        bool InitializeNotifications();
        void UninitializeNotifications() noexcept;
        int ShowNotificationCore(int notificationId, const PlatformString& title, const PlatformString& body, const PlatformString& iconPath, void* callbackState);

#ifdef __APPLE__
        bool IsAppBundleProcess() const;
#endif
        // Name of the running executable without its extension. Used when the caller leaves the
        // application name or the notification registration id empty; never throws, falls back
        // to "PhotinoX" when the executable path cannot be read.
        PlatformString GetExecutableName() const noexcept;

        // --- Methods invoked from Run()

        // Core platform-specific
        bool InitializeCore() noexcept;
        int RunCore() noexcept;
        void UninitializeCore() noexcept;

        void EnterRunningState();
        void EnterStoppingState() noexcept;         // + invoked from HandleShutdown(), NotifySessionEnding()
        void StopRunning();

        void RequestPendingInvokes() noexcept;      // + invoked from ProcessPendingInvokes()
        void ReleasePendingInvokes() noexcept;      // via StopRunning(), + invoked from AbortPreparedRun()

        // --- End methods invoked from Run()

        // Core platform-specific
        void RequestPendingInvokesCore() noexcept;  // Invoked from RequestPendingInvokes(), BeginInvoke(), BeginInvokePrepared()
        void RequestShutdownCore(int exitCode, bool force) noexcept;// Invoked from Shutdown()
        void CompleteShutdownCore(int exitCode) noexcept;           // Invoked from CompleteShutdown()

      public:
        static PhotinoApplication& Instance();

        PhotinoApplication(const PhotinoApplication&) = delete;
        PhotinoApplication& operator=(const PhotinoApplication&) = delete;

        // The application name from the init params, or the executable name when the caller left
        // it empty. The About role shows it, so both backends report the same identity.
        const PlatformString& GetApplicationName() const noexcept { return options_.applicationName; }

#ifdef _WIN32
        WindowsApplicationState& Platform() noexcept { return *platform_; }
        const WindowsApplicationState& Platform() const noexcept { return *platform_; }
#elif defined(__linux__)
        LinuxApplicationState& Platform() noexcept { return *platform_; }
        const LinuxApplicationState& Platform() const noexcept { return *platform_; }
#elif defined(__APPLE__)
        MacApplicationState& Platform() noexcept { return *platform_; }
        const MacApplicationState& Platform() const noexcept { return *platform_; }
        void StopApplicationLoop() noexcept;
#endif

        // True from the start of Run() until the loop stops. A window created before Run() — the
        // usual case for the main window — sees false here, which is why the lifecycle checks
        // lean on !IsRunning() instead of on the dispatcher.
        bool IsRunning() const noexcept;

        // True while RunCore() is looping. Callers use it to tell "the loop is alive" from
        // "Run() already returned": the flag is cleared once the loop exits, while isShuttingDown_
        // survives until the next Run().
        bool IsInMainLoop() const noexcept;

        // True once shutdown was requested, until the next Run() resets it. Unlike
        // IsInMainLoop() it outlives the loop, so it answers "is the application on its way out",
        // not "is the loop alive".
        bool IsShuttingDown() const noexcept;

        int Run(const PhotinoApplicationInitParams* initParams);

        void NotifySessionEnding() noexcept;
        void Shutdown(int exitCode = 0, bool force = false) noexcept;

        void HandleShutdown(int exitCode, bool force) noexcept;
        void CompleteShutdown() noexcept;

        // Thread-local dispatcher access. Static so that querying it never constructs the
        // singleton, even when called from an arbitrary thread before Run().
        static bool CheckAccess() noexcept;

        // Process main-thread check for Run(). Static for the same reason as CheckAccess():
        // the managed binding queries it before Run() starts and must not construct the
        // singleton or initialize platform UI state. Windows has no main-thread requirement
        // (the binding hops to an STA thread), so its implementation reports true.
        static bool IsMainThread() noexcept;

        bool Invoke(InvokeStateCallback callback, void* state);
        bool InvokePrepared(std::uint64_t runGeneration, InvokeStateCallback callback, void* state);

        bool BeginInvoke(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept;
        bool BeginInvokePrepared(std::uint64_t runGeneration, InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept;

        bool IsRunGenerationActive(std::uint64_t runGeneration) noexcept;

#ifndef NDEBUG
        // Number of queued entries waiting for the dispatcher thread. Diagnostic only: the
        // smoke harness uses it to wait for queue acceptance before aborting a prepared run.
        std::size_t PendingInvokeCount() const noexcept;
#endif

        // Opens the preparing phase for a future Run() and returns its generation. The
        // public BeginInvoke() keeps rejecting operations until Run() starts, while
        // BeginInvokePrepared() accepts operations for this generation during preparation
        // and the running loop. AbortPreparedRun() invalidates the generation and releases
        // operations that never ran.
        bool PrepareRun(std::uint64_t* runGeneration) noexcept;
        bool AbortPreparedRun(std::uint64_t runGeneration) noexcept;

        void ProcessPendingInvokes() noexcept;

        // Notifications
        int ShowNotification(const PhotinoNotificationShowParams* showParams);

        void GetNotificationsEnabled(bool* enabled) const noexcept;
        void SetNotificationsEnabled(bool enabled);

        // Menu command subscription: nullptr removes it, state is passed back unchanged. The menu
        // backends read the same subscription, so installing it here is enough for every window.
        PhotinoMenuItemInvokedCallbackState MenuItemInvokedCallback() const noexcept;
        void SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state) noexcept;

        // Windows
        bool RegisterWindow(Photino* photino);
        void UnregisterWindow(Photino* photino) noexcept;

        const std::vector<Photino*>& Windows() const noexcept { return windows_.Items(); }
        std::size_t WindowCount() const noexcept { return windows_.Size(); }
        bool GetWindows(void** states, int* count) const;

        // Callback invokers
        void InvokeStartup() const;
        bool InvokeShutdownRequested(PhotinoShutdownRequestReason reason) const;
        int InvokeExit(int exitCode) const;
        bool InvokeWindowCollectionChanged(NotifyCollectionChangedAction action,
                                           void* const* newItems, int newItemsCount, void* const* oldItems, int oldItemsCount) const;

        void InvokeNotificationActivated(int notificationId, void* state) const;
        void InvokeNotificationActionActivated(int notificationId, int actionIndex, void* state) const;
        void InvokeNotificationInputActivated(int notificationId, Utf8String response, void* state) const;
        void InvokeNotificationDismissed(int notificationId, PhotinoNotificationDismissalReason reason, void* state) const;
        void InvokeNotificationFailed(int notificationId, void* state) const;

    };
} // namespace PhotinoX::Native