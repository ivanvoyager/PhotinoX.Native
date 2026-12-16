#pragma once

#ifdef _WIN32

#include "Photino.Menu.Model.h"

namespace PhotinoX::Native
{
    struct WindowsApplicationState
    {
        // Menu installed through Photino_SetMenu with a null window. Empty means windows have no
        // menu unless they install one of their own. Every window gets its own HMENU built
        // from this model, so the model outlives any single window.
        MenuModel mainMenuModel;
    };
} // namespace PhotinoX::Native

#endif
