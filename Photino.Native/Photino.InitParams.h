#pragma once

#include "Photino.Strings.h"
#include "Photino.Callbacks.h"
#include "Photino.Enums.h"

#include <cstddef>
#include <type_traits>

namespace PhotinoX::Native
{
    struct PhotinoInitCallbacks
    {
        CreatedCallback CreatedHandler;                         // #1
        ClosingCallback ClosingHandler;                         // #2
        ClosedCallback ClosedHandler;                           // #3
        FocusInCallback FocusInHandler;                         // #4
        FocusOutCallback FocusOutHandler;                       // #5
        ResizedCallback ResizedHandler;                         // #6
        MovedCallback MovedHandler;                             // #7
        MaximizedCallback MaximizedHandler;                     // #8
        RestoredCallback RestoredHandler;                       // #9
        MinimizedCallback MinimizedHandler;                     // #10
        FullScreenChangedCallback FullScreenChangedHandler;     // #11
        StateChangedCallback StateChangedHandler;               // #12
        WebMessageReceivedCallback WebMessageReceivedHandler;   // #13
        CustomSchemeCallback CustomSchemeHandler;               // #14
        NavigationStartingCallback NavigationStartingHandler;   // #15
        NewWindowRequestedCallback NewWindowRequestedHandler;   // #16
        ContentLoadingCallback ContentLoadingHandler;           // #17
        ContentLoadedCallback ContentLoadedHandler;             // #18
        // Added in ABI 10.
        WebViewAttachFailedCallback WebViewAttachFailedHandler; // #19
        // Added in ABI 11.
        ZoomChangedCallback ZoomChangedHandler;                 // #20
        // Added in ABI 12.
        ContentLoadFailedCallback ContentLoadFailedHandler;     // #21

        // Passed to every handler above as its last argument.
        void* CallbackState;                                    // #22
    };
    static_assert(std::is_standard_layout_v<PhotinoInitCallbacks>,
                  "PhotinoInitCallbacks must remain standard-layout for managed/native interop.");
    static_assert(sizeof(PhotinoInitCallbacks) == 176,
                  "PhotinoInitCallbacks size changed. Update the managed ABI layout and size validation.");

    struct PhotinoInitWindowParams
    {
        Utf8String Title;           // #1
        Utf8String IconFile;        // #2

        bool Chromeless;            // #3
        bool Transparent;           // #4
        bool UseNativeWindowOwner;  // #5
        bool ShowOnInitialize;      // #6
    };
    static_assert(std::is_standard_layout_v<PhotinoInitWindowParams>,
                  "PhotinoInitWindowParams must remain standard-layout for managed/native interop.");
    static_assert(sizeof(PhotinoInitWindowParams) == 24,
                  "PhotinoInitWindowParams size changed. Update the managed ABI layout and size validation.");

    struct PhotinoInitLinuxChromelessOptions
    {
        int DragRegionHeight;      // #1
        int DragRegionLeftInset;   // #2
        int DragRegionTopInset;    // #3
        int DragRegionRightInset;  // #4
        int ResizeBorderThickness; // #5
    };
    static_assert(std::is_standard_layout_v<PhotinoInitLinuxChromelessOptions>,
                  "PhotinoInitLinuxChromelessOptions must remain standard-layout for managed/native interop.");
    static_assert(sizeof(PhotinoInitLinuxChromelessOptions) == 20,
                  "PhotinoInitLinuxChromelessOptions size changed. Update the managed ABI layout and size validation.");

    struct PhotinoInitGeometry
    {
        int Left;                       // #1
        int Top;                        // #2
        int Width;                      // #3
        int Height;                     // #4
        int MinWidth;                   // #5
        int MinHeight;                  // #6
        int MaxWidth;                   // #7
        int MaxHeight;                  // #8

        PhotinoWindowState WindowState; // #9

        bool CenterOnInitialize;        // #10
        bool Resizable;                 // #11
        bool Topmost;                   // #12
        bool UseOsDefaultLocation;      // #13
        bool UseOsDefaultSize;          // #14
    };
    static_assert(std::is_standard_layout_v<PhotinoInitGeometry>,
                  "PhotinoInitGeometry must remain standard-layout for managed/native interop.");
    static_assert(sizeof(PhotinoInitGeometry) == 44,
                  "PhotinoInitGeometry size changed. Update the managed ABI layout and size validation.");

    inline constexpr int PhotinoMaxCustomSchemeNames = 16;

    struct PhotinoInitBrowserParams
    {
        // Initial content: at least one of StartString/StartUrl must be set. When both carry a
        // value the backends navigate to StartUrl and ignore StartString.
        Utf8String StartString;                                     // #1
        Utf8String StartUrl;                                        // #2

        Utf8String UserDataFolder;                                  // #3
        Utf8String UserAgent;                                       // #4
        Utf8String ControlInitParameters;                           // #5
        Utf8String CustomSchemeNames[PhotinoMaxCustomSchemeNames];  // #6

        int Zoom;                                                   // #7
        bool ZoomEnabled;                                           // #8
        bool ContextMenuEnabled;                                    // #9
        bool StatusBarEnabled;                                      // #10
        bool DevToolsEnabled;                                       // #11

        bool GrantBrowserPermissions;                               // #12
        bool MediaAutoplayEnabled;                                  // #13
        bool FileSystemAccessEnabled;                               // #14
        bool WebSecurityEnabled;                                    // #15
        bool JavascriptClipboardAccessEnabled;                      // #16
        bool MediaStreamEnabled;                                    // #17
        bool SmoothScrollingEnabled;                                // #18
        bool IgnoreCertificateErrorsEnabled;                        // #19

        bool BrowserAcceleratorKeysEnabled;                         // #20
        bool GeneralAutofillEnabled;                                // #21
        bool PasswordAutosaveEnabled;                               // #22
        bool ReputationCheckingRequired;                            // #23
    };
    static_assert(std::is_standard_layout_v<PhotinoInitBrowserParams>,
                  "PhotinoInitBrowserParams must remain standard-layout for managed/native interop.");
    static_assert(sizeof(PhotinoInitBrowserParams) == 192,
                  "PhotinoInitBrowserParams size changed. Update the managed ABI layout and size validation.");

    class Photino;

    // Windows: every window, its WebView2 environment and the native dialogs live on a thread that
    // owns a single-threaded apartment with a message loop. The hosting binding initializes the
    // apartment before the first window is created; the native layer only verifies it in Debug.
    // Other platforms have no such requirement.
    struct PhotinoInitParams
    {
        // ABI 14 extends the web message callback with the sender's security origin.
        static constexpr int NativeAbiVersion = 14;

        int Size;                                           // #1
        int AbiVersion;                                     // #2

        Photino* ParentInstance;                            // #3

        PhotinoInitCallbacks Callbacks;                     // #4
        PhotinoInitWindowParams Window;                     // #5
        PhotinoInitLinuxChromelessOptions LinuxChromeless;  // #6
        PhotinoInitGeometry Geometry;                       // #7
        PhotinoInitBrowserParams Browser;                   // #8
    };
    static_assert(std::is_standard_layout_v<PhotinoInitParams>,
        "PhotinoInitParams must remain standard-layout for managed/native interop.");

    static_assert(offsetof(PhotinoInitParams, Callbacks) == 16, "PhotinoInitParams.Callbacks offset changed.");
    static_assert(offsetof(PhotinoInitParams, Window) == 192, "PhotinoInitParams.Window offset changed.");
    static_assert(offsetof(PhotinoInitParams, LinuxChromeless) == 216,"PhotinoInitParams.LinuxChromeless offset changed.");
    static_assert(offsetof(PhotinoInitParams, Geometry) == 236, "PhotinoInitParams.Geometry offset changed.");
    static_assert(offsetof(PhotinoInitParams, Browser) == 280, "PhotinoInitParams.Browser offset changed.");

    static_assert(sizeof(PhotinoInitParams) == 472,
        "PhotinoInitParams size changed. Update the managed ABI layout and size validation.");
}