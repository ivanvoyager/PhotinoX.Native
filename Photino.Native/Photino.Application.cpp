#include "Photino.Application.h"
#include "Photino.Application.InitParams.h"
#include "Photino.Application.Notifications.h"

#include "Photino.h"

#include <cassert>
#include <cstdlib>
#include <stdexcept>

using namespace PhotinoX::Native;

namespace
{
    // Set for the dispatcher thread for the whole Run(): the token every dispatcher-thread-only
    // operation checks instead of touching the loop state itself.
    thread_local bool g_hasDispatcherAccess = false;
}

PhotinoApplication& PhotinoApplication::Instance()
{
    static PhotinoApplication application;
    return application;
}

PhotinoMenuItemInvokedCallbackState PhotinoApplication::MenuItemInvokedCallback() const noexcept
{
    return menuItemInvokedCallbackState_;
}

void PhotinoApplication::SetMenuItemInvokedCallback(PhotinoMenuItemInvokedCallback callback, void* state) noexcept
{
    menuItemInvokedCallbackState_ = PhotinoMenuItemInvokedCallbackState{ callback, state };
}

// Initialization

void PhotinoApplication::InitializeFromInitParams(const PhotinoApplicationInitParams* initParams)
{
    ValidateInitParams(initParams);

    InitializeOptions(initParams);
    InitializeCallbacks(initParams);
    InitializeNotificationCallbacks(initParams);
}

void PhotinoApplication::InitializeOptions(const PhotinoApplicationInitParams* initParams)
{
    options_.applicationName = ToPlatformString(initParams->Options.ApplicationName);
    options_.applicationIconPath = ToPlatformString(initParams->Options.ApplicationIconPath);
    options_.notificationRegistrationId = ToPlatformString(initParams->Options.NotificationRegistrationId);

    // A binding may leave the name unset, so the executable name is the shared default: it feeds
    // the Windows AppUserModelId, the Linux desktop-entry hint and the default macOS menu. Both
    // fields fall back independently, the same way managed defaults its name and registration id.
    if (options_.applicationName.empty() || options_.notificationRegistrationId.empty())
    {
        const PlatformString executableName = GetExecutableName();

        if (options_.applicationName.empty())
            options_.applicationName = executableName;

        if (options_.notificationRegistrationId.empty())
            options_.notificationRegistrationId = executableName;
    }

    notificationsEnabled_.store(initParams->Options.NotificationsEnabled, std::memory_order_release);
}

void PhotinoApplication::InitializeCallbacks(const PhotinoApplicationInitParams* initParams)
{
    startupCallback_ = initParams->Callbacks.StartupHandler;
    shutdownRequestedCallback_ = initParams->Callbacks.ShutdownRequestedHandler;
    exitCallback_ = initParams->Callbacks.ExitHandler;
    windowCollectionChangedCallback_ = initParams->Callbacks.WindowCollectionChangedHandler;

    callbackState_ = initParams->Callbacks.CallbackState;
}

void PhotinoApplication::InitializeNotificationCallbacks(const PhotinoApplicationInitParams* initParams)
{
    notificationActivatedCallback_ = initParams->NotificationCallbacks.NotificationActivatedHandler;
    notificationActionActivatedCallback_ = initParams->NotificationCallbacks.NotificationActionActivatedHandler;
    notificationInputActivatedCallback_ = initParams->NotificationCallbacks.NotificationInputActivatedHandler;
    notificationDismissedCallback_ = initParams->NotificationCallbacks.NotificationDismissedHandler;
    notificationFailedCallback_ = initParams->NotificationCallbacks.NotificationFailedHandler;
}

void PhotinoApplication::Uninitialize()
{
    startupCallback_ = nullptr;
    shutdownRequestedCallback_ = nullptr;
    exitCallback_ = nullptr;
    windowCollectionChangedCallback_ = nullptr;

    callbackState_ = nullptr;

    notificationActivatedCallback_ = nullptr;
    notificationActionActivatedCallback_ = nullptr;
    notificationInputActivatedCallback_ = nullptr;
    notificationDismissedCallback_ = nullptr;
    notificationFailedCallback_ = nullptr;

    options_.applicationName.clear();
    options_.applicationIconPath.clear();
    options_.notificationRegistrationId.clear();
}

// Properties

bool PhotinoApplication::IsRunning() const noexcept
{
    return isRunning_.load(std::memory_order_acquire);
}

bool PhotinoApplication::IsInMainLoop() const noexcept
{
    return isInMainLoop_.load(std::memory_order_acquire);
}

bool PhotinoApplication::IsShuttingDown() const noexcept
{
    return isShuttingDown_.load(std::memory_order_acquire);
}

// Main loop

int PhotinoApplication::Run(const PhotinoApplicationInitParams* initParams)
{
    EnterRunningState();

    // Taken before any operation that can fail, so that a failed initialization cannot leak
    // a request recorded before this Run() into the next one.
    const int pendingShutdownExitCode = pendingShutdownExitCode_.load(std::memory_order_acquire);
    const bool pendingShutdown = pendingShutdown_.exchange(false, std::memory_order_acq_rel);
    const bool pendingShutdownForce = pendingShutdownForce_.load(std::memory_order_acquire);

    bool applicationLoopInitialized = false;
    g_hasDispatcherAccess = true;

    try
    {
        Photino::Register();

        InitializeFromInitParams(initParams);

        shutdownCompleted_.store(false, std::memory_order_release);
        isShuttingDown_.store(false, std::memory_order_release);
        isInMainLoop_.store(false, std::memory_order_release);
        exitCode_.store(0, std::memory_order_release);

        if (notificationsEnabled_.load(std::memory_order_acquire))
            InitializeNotifications();

        if (!InitializeCore())
        {
            EnterStoppingState();
            windows_.CloseAll();
            StopRunning();
            return -1;
        }
        applicationLoopInitialized = true;

        InvokeStartup();

        // A request made before this Run() existed is honored only now: startup callbacks and
        // the windows they create run first, and then the shutdown takes the same path as one
        // requested from inside the loop.
        if (pendingShutdown)
            HandleShutdown(pendingShutdownExitCode, pendingShutdownForce);

        if (IsShuttingDown() && windows_.Empty())
        {
            int exitCode = exitCode_.load(std::memory_order_acquire);
            exitCode = InvokeExit(exitCode);
            exitCode_.store(exitCode, std::memory_order_release);

            UninitializeCore();
            applicationLoopInitialized = false;

            StopRunning();
            return exitCode;
        }

        isInMainLoop_.store(true, std::memory_order_release);
        RequestPendingInvokes();

        int exitCode = RunCore();
        isInMainLoop_.store(false, std::memory_order_release);

        exitCode = InvokeExit(exitCode);
        exitCode_.store(exitCode, std::memory_order_release);

        UninitializeCore();
        applicationLoopInitialized = false;

        StopRunning();

        return exitCode;
    }
    catch (...)
    {
        isInMainLoop_.store(false, std::memory_order_release);

        if (!windows_.Empty())
        {
            EnterStoppingState();
            windows_.CloseAll();
        }

        if (applicationLoopInitialized)
            UninitializeCore();

        StopRunning();
        throw;
    }
}

void PhotinoApplication::EnterRunningState()
{
    std::scoped_lock lock(lifecycleMutex_);

    if (isCleaningUp_.load(std::memory_order_acquire))
        throw std::logic_error("The application is still cleaning up the previous run.");

    if (isRunning_.load(std::memory_order_acquire))
        throw std::logic_error("The application is already running.");

    if (isPreparing_.load(std::memory_order_acquire))
    {
        if (activeRunGeneration_.load(std::memory_order_acquire) == 0)
            throw std::logic_error("The prepared run has no generation.");

        isPreparing_.store(false, std::memory_order_release);
    }
    else
    {
        if (activeRunGeneration_.load(std::memory_order_acquire) != 0)
            throw std::logic_error("The application is already running.");

        std::uint64_t generation = nextRunGeneration_.fetch_add(1, std::memory_order_relaxed) + 1;
        if (generation == 0)
            generation = nextRunGeneration_.fetch_add(1, std::memory_order_relaxed) + 1;

        activeRunGeneration_.store(generation, std::memory_order_release);
    }

    isRunning_.store(true, std::memory_order_release);
}

void PhotinoApplication::EnterStoppingState() noexcept
{
    std::scoped_lock lock(lifecycleMutex_);
    isShuttingDown_.store(true, std::memory_order_release);
    activeRunGeneration_.store(0, std::memory_order_release);
    isPreparing_.store(false, std::memory_order_release);
}

void PhotinoApplication::StopRunning()
{
    assert(windows_.Empty());

    {
        std::scoped_lock lock(lifecycleMutex_);
        isShuttingDown_.store(true, std::memory_order_release);
        activeRunGeneration_.store(0, std::memory_order_release);
        isPreparing_.store(false, std::memory_order_release);
        isCleaningUp_.store(true, std::memory_order_release);
    }

    try
    {
        ReleasePendingInvokes();
        UninitializeNotifications();
        Uninitialize();
        g_hasDispatcherAccess = false;
    }
    catch (...)
    {
        g_hasDispatcherAccess = false;

        std::scoped_lock lock(lifecycleMutex_);
        isRunning_.store(false, std::memory_order_release);
        isCleaningUp_.store(false, std::memory_order_release);
        throw;
    }

    {
        std::scoped_lock lock(lifecycleMutex_);
        isRunning_.store(false, std::memory_order_release);
        isCleaningUp_.store(false, std::memory_order_release);
    }
}

// Shutdown

void PhotinoApplication::NotifySessionEnding() noexcept
{
    EnterStoppingState();
}

void PhotinoApplication::Shutdown(int exitCode, bool force) noexcept
{
    if (!IsRunning())
    {
        // No loop to post to: the window asking for the shutdown is usually created right now,
        // before Run(). The request is kept for the next Run() instead, whatever the application
        // did before — between runs the rule is the same as before the first one.
        pendingShutdownExitCode_.store(exitCode, std::memory_order_release);
        pendingShutdownForce_.store(force, std::memory_order_release);
        pendingShutdown_.store(true, std::memory_order_release);

        return;
    }

    if (CheckAccess())
    {
        HandleShutdown(exitCode, force);
        return;
    }

    RequestShutdownCore(exitCode, force);
}

void PhotinoApplication::HandleShutdown(int exitCode, bool force) noexcept
{
    assert(CheckAccess());

    if (!CheckAccess() || IsShuttingDown())
        return;

    if (!force && InvokeShutdownRequested(PhotinoShutdownRequestReason::Application))
        return;

    exitCode_.store(exitCode, std::memory_order_release);
    EnterStoppingState();

    windows_.CloseAll();

    if (windows_.Empty())
        CompleteShutdown();
}

void PhotinoApplication::CompleteShutdown() noexcept
{
    assert(CheckAccess());
    assert(IsShuttingDown());
    assert(windows_.Empty());

    if (!IsInMainLoop())
        return;

    bool expected = false;
    if (!shutdownCompleted_.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return;

    CompleteShutdownCore(exitCode_.load(std::memory_order_acquire));
}

// Dispatcher

bool PhotinoApplication::CheckAccess() noexcept
{
    return g_hasDispatcherAccess;
}

bool PhotinoApplication::Invoke(InvokeStateCallback callback, void* state)
{
    return pendingInvokes_.Invoke(callback, state);
}

bool PhotinoApplication::InvokePrepared(const std::uint64_t runGeneration, InvokeStateCallback callback, void* state)
{
    assert(callback);

    if (!callback || runGeneration == 0)
        return false;

    if (CheckAccess())
    {
        // Dispatcher-thread inline path: validate the generation, then invoke without building
        // a synchronous queue record.
        if (!IsRunGenerationActive(runGeneration))
            return false;

        callback(state);
        return true;
    }

    return pendingInvokes_.InvokePrepared(runGeneration, callback, state);
}

bool PhotinoApplication::BeginInvoke(InvokeStateCallback callback, ReleaseStateCallback release, void* state) noexcept
{
    if (!pendingInvokes_.Push(callback, release, state))
        return false;

    if (IsInMainLoop())
        RequestPendingInvokesCore();

    return true;
}

bool PhotinoApplication::BeginInvokePrepared(const std::uint64_t runGeneration,
                                             const InvokeStateCallback callback,
                                             const ReleaseStateCallback release,
                                             void* state) noexcept
{
    if (runGeneration == 0)
        return false;

    bool accepted = false;

    {
        std::scoped_lock lock(lifecycleMutex_);

        if (isCleaningUp_.load(std::memory_order_acquire) ||
            isShuttingDown_.load(std::memory_order_acquire) ||
            activeRunGeneration_.load(std::memory_order_acquire) != runGeneration)
        {
            return false;
        }

        if (!isPreparing_.load(std::memory_order_acquire) &&
            !isRunning_.load(std::memory_order_acquire))
        {
            return false;
        }

        accepted = pendingInvokes_.PushPrepared(callback, release, state);
    }

    if (accepted && IsInMainLoop())
        RequestPendingInvokesCore();

    return accepted;
}

bool PhotinoApplication::IsRunGenerationActive(const std::uint64_t runGeneration) noexcept
{
    if (runGeneration == 0)
        return false;

    std::scoped_lock lock(lifecycleMutex_);

    if (isCleaningUp_.load(std::memory_order_acquire) ||
        isShuttingDown_.load(std::memory_order_acquire) ||
        activeRunGeneration_.load(std::memory_order_acquire) != runGeneration)
    {
        return false;
    }

    return isPreparing_.load(std::memory_order_acquire) ||
           isRunning_.load(std::memory_order_acquire);
}

bool PhotinoApplication::PrepareRun(std::uint64_t* runGeneration) noexcept
{
    if (!runGeneration)
        return false;

    *runGeneration = 0;

    std::scoped_lock lock(lifecycleMutex_);

    if (isCleaningUp_.load(std::memory_order_acquire) ||
        isPreparing_.load(std::memory_order_acquire) ||
        isRunning_.load(std::memory_order_acquire) ||
        activeRunGeneration_.load(std::memory_order_acquire) != 0 ||
        pendingInvokes_.HasPending())
    {
        return false;
    }

    std::uint64_t generation = nextRunGeneration_.fetch_add(1, std::memory_order_relaxed) + 1;
    if (generation == 0)
        generation = nextRunGeneration_.fetch_add(1, std::memory_order_relaxed) + 1;

    activeRunGeneration_.store(generation, std::memory_order_release);
    isPreparing_.store(true, std::memory_order_release);
    isShuttingDown_.store(false, std::memory_order_release);
    isInMainLoop_.store(false, std::memory_order_release);
    shutdownCompleted_.store(false, std::memory_order_release);

    *runGeneration = generation;
    return true;
}

bool PhotinoApplication::AbortPreparedRun(const std::uint64_t runGeneration) noexcept
{
    if (runGeneration == 0)
        return false;

    {
        std::scoped_lock lock(lifecycleMutex_);

        if (!isPreparing_.load(std::memory_order_acquire) ||
            activeRunGeneration_.load(std::memory_order_acquire) != runGeneration)
        {
            return false;
        }

        isPreparing_.store(false, std::memory_order_release);
        activeRunGeneration_.store(0, std::memory_order_release);
        isCleaningUp_.store(true, std::memory_order_release);
    }

    try
    {
        ReleasePendingInvokes();
    }
    catch (...)
    {
    }

    {
        std::scoped_lock lock(lifecycleMutex_);
        isCleaningUp_.store(false, std::memory_order_release);
    }

    return true;
}

void PhotinoApplication::ProcessPendingInvokes() noexcept
{
    // Another pass only while the application still runs: after a shutdown starts, whatever is
    // left in the queue is released by Process() and nothing new is dispatched.
    if (pendingInvokes_.Process() && !IsShuttingDown())
        RequestPendingInvokes();
}

#ifndef NDEBUG
std::size_t PhotinoApplication::PendingInvokeCount() const noexcept
{
    return pendingInvokes_.PendingCount();
}
#endif

void PhotinoApplication::RequestPendingInvokes() noexcept
{
    if (pendingInvokes_.HasPending())
        RequestPendingInvokesCore();
}

void PhotinoApplication::ReleasePendingInvokes() noexcept
{
    pendingInvokes_.ReleaseAll();
}

// Notifications

void PhotinoApplication::GetNotificationsEnabled(bool* enabled) const noexcept
{
    if (!enabled) return;

    *enabled = notificationsEnabled_.load(std::memory_order_acquire);
}

void PhotinoApplication::SetNotificationsEnabled(bool enabled)
{
    notificationsEnabled_.store(enabled, std::memory_order_release);

    if (!IsRunning() || IsShuttingDown())
        return;

    if (enabled && !notificationsInitialized_.load(std::memory_order_acquire))
        InitializeNotifications();
}

/*  Contract:
    > 0  request accepted/tracked; callbacks may follow
      0  not shown by policy/state; no callback
     -1  invalid request / ABI / precondition failure; no callback
     -2  native notification backend initialization failure; no callback
     -3  native notification show failure; no callback
 */
int PhotinoApplication::ShowNotification(const PhotinoNotificationShowParams* showParams)
{
    if (!showParams)
        return -1;

    if (showParams->Size != sizeof(PhotinoNotificationShowParams) ||
        showParams->AbiVersion != PhotinoNotificationShowParams::NativeAbiVersion)
    {
        return -1;
    }

    if (!notificationsEnabled_.load(std::memory_order_acquire))
        return 0;

    if (!IsRunning() || IsShuttingDown())
        return 0;

    if (!notificationsInitialized_.load(std::memory_order_acquire))
    {
        if (!InitializeNotifications())
            return -2;
    }

    const auto title = ToPlatformString(showParams->Title);
    const auto body = ToPlatformString(showParams->Body);

    auto iconPath = ToPlatformString(showParams->IconPath);
    if (iconPath.empty())
        iconPath = options_.applicationIconPath;

    return ShowNotificationCore(showParams->NotificationId, title, body, iconPath, showParams->CallbackState);
}

// Windows

bool PhotinoApplication::RegisterWindow(Photino* photino)
{
    return windows_.Register(photino);
}

void PhotinoApplication::UnregisterWindow(Photino* photino) noexcept
{
    windows_.Unregister(photino);
}

bool PhotinoApplication::GetWindows(void** states, int* count) const
{
    return windows_.Get(states, count);
}
