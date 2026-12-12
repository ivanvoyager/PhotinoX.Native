#pragma once

#ifdef __linux__

#include <memory>

#include <glib-object.h>
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>

struct GObjectDeleter
{
    void operator()(gpointer object) const noexcept
    {
        if (object)
            g_object_unref(object);
    }
};

template <typename T>
using GObjectPtr = std::unique_ptr<T, GObjectDeleter>;

struct WebKitUserScriptDeleter
{
    void operator()(WebKitUserScript* script) const noexcept
    {
        if (script)
            webkit_user_script_unref(script);
    }
};

using WebKitUserScriptPtr = std::unique_ptr<WebKitUserScript, WebKitUserScriptDeleter>;

namespace PhotinoX::Native
{
    class Photino;

    // Edge of the chromeless resize border under a point given in window coordinates, or -1 when
    // the point is not on the border. Shared so that the window handlers and the widgets stacked
    // above the web view hit-test the border the same way.
    inline int ChromelessResizeEdge(int x, int y, int width, int height, int border) noexcept
    {
        const bool top = y < border;
        const bool bottom = y >= height - border;
        const bool left = x < border;
        const bool right = x >= width - border;

        if (top && left) return GDK_WINDOW_EDGE_NORTH_WEST;
        if (top && right) return GDK_WINDOW_EDGE_NORTH_EAST;
        if (bottom && left) return GDK_WINDOW_EDGE_SOUTH_WEST;
        if (bottom && right) return GDK_WINDOW_EDGE_SOUTH_EAST;
        if (top) return GDK_WINDOW_EDGE_NORTH;
        if (bottom) return GDK_WINDOW_EDGE_SOUTH;
        if (left) return GDK_WINDOW_EDGE_WEST;
        if (right) return GDK_WINDOW_EDGE_EAST;

        return -1;
    }

    // Cursor for a border edge, or nullptr when the edge is not a resize edge.
    inline const char* ChromelessResizeCursorName(int edge) noexcept
    {
        switch (edge)
        {
            case GDK_WINDOW_EDGE_NORTH: return "n-resize";
            case GDK_WINDOW_EDGE_SOUTH: return "s-resize";
            case GDK_WINDOW_EDGE_WEST: return "w-resize";
            case GDK_WINDOW_EDGE_EAST: return "e-resize";
            case GDK_WINDOW_EDGE_NORTH_WEST: return "nw-resize";
            case GDK_WINDOW_EDGE_NORTH_EAST: return "ne-resize";
            case GDK_WINDOW_EDGE_SOUTH_WEST: return "sw-resize";
            case GDK_WINDOW_EDGE_SOUTH_EAST: return "se-resize";
            default: return nullptr;
        }
    }

    // Chromeless resize hit-testing for widgets stacked above the web view. The window-level
    // handlers never see a press that a child consumes, so the menu bar asks the same code
    // whether the press belongs to the resize border and only then takes the press over.
    // Coordinates are translated from the child into window space before the edge is chosen.
    bool TryBeginWindowResizeFromChild(Photino* instance, GtkWidget* child, GdkEventButton* event);
    void TryUpdateWindowResizeCursorFromChild(Photino* instance, GtkWidget* child, GdkEventMotion* event);
} // namespace PhotinoX::Native

#endif