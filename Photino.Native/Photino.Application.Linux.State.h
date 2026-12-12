#pragma once

#ifdef __linux__

#include "Photino.Menu.Model.h"

#include <vector>

namespace PhotinoX::Native
{
    struct LinuxNotificationState;

    struct LinuxApplicationState
    {
        std::vector<LinuxNotificationState*> notifications;

        // Menu installed through PhotinoApplication_SetMainMenu. Empty means windows have no
        // menu unless they install one of their own. Every window gets its own GtkMenuBar built
        // from this model, because a GtkWidget cannot have two parents.
        MenuModel mainMenuModel;
    };
} // namespace PhotinoX::Native

#endif