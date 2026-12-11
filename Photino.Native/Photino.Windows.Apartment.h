#pragma once

#include <Windows.h>

#include <cstdlib>

namespace PhotinoX::Native
{
    // Windows windows, WebView2 and the file dialogs require a single-threaded apartment, and an
    // apartment cannot be changed once it is initialized. The apartment is owned by the binding
    // (the managed run loop thread or PhotinoX.Cpp Application), so the native layer only
    // verifies it. The check aborts explicitly because assert() does not stop a process that hosts
    // this library without a debugger attached.
    inline void VerifySingleThreadedApartment() noexcept
    {
#ifdef _DEBUG
        APTTYPE apartmentType{};
        APTTYPEQUALIFIER qualifier{};

        if (FAILED(CoGetApartmentType(&apartmentType, &qualifier)))
            std::abort();

        if (apartmentType != APTTYPE_STA && apartmentType != APTTYPE_MAINSTA)
            std::abort();
#endif
    }
}
