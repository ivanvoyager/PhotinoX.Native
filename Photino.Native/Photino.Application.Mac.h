#pragma once

#ifdef __APPLE__
#import <Cocoa/Cocoa.h>

namespace PhotinoX::Native
{
    // Returns the shared NSApplication instance, creating it on the first call, and
    // applies the Regular activation policy. The policy is applied once per process.
    NSApplication* EnsureApplication();
}
#endif
