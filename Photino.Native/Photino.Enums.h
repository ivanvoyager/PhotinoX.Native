#pragma once

namespace PhotinoX::Native
{
    // Shutdown request reason. The numeric values are the ABI contract with
    // the managed PhotinoShutdownRequestReason enum and must stay in sync.
    enum class PhotinoShutdownRequestReason : int
    {
        Unknown = 0,
        Application = 1,
        SessionLogoff = 2,
        SystemShutdown = 3
    };

    static_assert(sizeof(PhotinoShutdownRequestReason) == sizeof(int),
                  "PhotinoShutdownRequestReason must remain int-sized for managed/native interop.");

    // Which edge or corner a resize drag operates on. The ordering is the ABI
    // contract with the managed PhotinoWindowEdge enum and must stay in sync.
    enum class PhotinoWindowEdge : int
    {
        Top,
        Bottom,
        Left,
        Right,
        TopLeft,
        TopRight,
        BottomLeft,
        BottomRight
    };

    static_assert(sizeof(PhotinoWindowEdge) == sizeof(int),
                  "PhotinoWindowEdge must remain int-sized for managed/native interop.");

    // Native window state. The ordering is the ABI contract with the managed
    // PhotinoWindowState enum and must stay in sync.
    enum class PhotinoWindowState : int
    {
        Normal,
        Minimized,
        Maximized,
        FullScreen
    };

    static_assert(sizeof(PhotinoWindowState) == sizeof(int),
                  "PhotinoWindowState must remain int-sized for managed/native interop.");

    // Notification dismissal reason. The numeric values are the ABI contract with
    // the managed NotificationDismissalReason enum and must stay in sync.
    enum class PhotinoNotificationDismissalReason : int
    {
        Unknown = 0,
        UserCanceled = 1,
        ApplicationHidden = 2,
        TimedOut = 3
    };
    static_assert(sizeof(PhotinoNotificationDismissalReason) == sizeof(int),
                  "PhotinoNotificationDismissalReason must remain int-sized for managed/native interop.");

    enum class HorizontalAlignment : int
    {
        Left = 0,
        Center = 1,
        Right = 2,
        Stretch = 3
    };
    static_assert(sizeof(HorizontalAlignment) == sizeof(int),
                  "HorizontalAlignment must remain int-sized for managed/native interop.");

    enum class VerticalAlignment : int
    {
        Top = 0,
        Center = 1,
        Bottom = 2,
        Stretch = 3
    };
    static_assert(sizeof(VerticalAlignment) == sizeof(int),
                  "VerticalAlignment must remain int-sized for managed/native interop.");

    enum class NotifyCollectionChangedAction : int
    {
        Add = 0,
        Remove = 1,
        Replace = 2,
        Move = 3,
        Reset = 4
    };
    static_assert(sizeof(NotifyCollectionChangedAction) == sizeof(int),
                  "NotifyCollectionChangedAction must remain int-sized for managed/native interop.");

    // Outcome of one Photino_ExecuteScript operation. The numeric values are the ABI contract with
    // the managed PhotinoScriptStatus enum and must stay in sync. Ok, JavaScriptException, Closed,
    // NotSupported and NotAvailable are reported through ScriptCompletedCallback for an accepted
    // operation; Closed, NotSupported, NotAvailable, InvalidArgument and WrongThread are also
    // returned synchronously by Photino_ExecuteScript when the call is rejected before the engine
    // takes it (no callback in that case).
    enum class PhotinoScriptStatus : int
    {
        Ok = 0,                    // script returned; resultJson holds its JSON text
        JavaScriptException = 1,   // script threw; exceptionJson holds message and location
        Closed = 2,                // window closed or closing; no result
        NotSupported = 3,          // engine cannot represent the result type or lacks ExecuteScriptWithResult
        NotAvailable = 4,          // web view or engine call is not available right now
        InvalidArgument = 5,       // null instance, script or callback
        WrongThread = 6            // call was made outside the window's UI thread
    };
    static_assert(sizeof(PhotinoScriptStatus) == sizeof(int),
                  "PhotinoScriptStatus must remain int-sized for managed/native interop.");

} // namespace PhotinoX::Native
