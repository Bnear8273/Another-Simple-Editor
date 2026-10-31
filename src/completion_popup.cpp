#include "completion_popup.h"

#include <wx/stc/stc.h>

#ifdef __WXGTK__
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#endif

bool PositionCompletionPopup(wxStyledTextCtrl& editor) {
#if defined(__WXGTK__) && defined(GDK_WINDOWING_WAYLAND)
#if GTK_CHECK_VERSION(3, 22, 0)
#define ASE_WAYLAND_POPUP 1
#endif
#endif

#ifdef ASE_WAYLAND_POPUP
    if (!GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())) return true;

    GtkWidget* editorWidget = GTK_WIDGET(editor.GetHandle());
    if (!editorWidget) return false;
    GtkWidget* parentWidget = gtk_widget_get_toplevel(editorWidget);
    if (!GTK_IS_WINDOW(parentWidget)) return false;

    // wxStyledTextCtrl owns its completion popup as a direct child. Locate the
    // mapped transient window without depending on its private class or name.
    GtkWidget* popup = nullptr;
    for (wxWindow* child : editor.GetChildren()) {
        GtkWidget* widget = GTK_WIDGET(child->GetHandle());
        if (!widget || !GTK_IS_WINDOW(widget) || !gtk_widget_get_mapped(widget) ||
            gtk_window_get_window_type(GTK_WINDOW(widget)) != GTK_WINDOW_POPUP ||
            gtk_window_get_transient_for(GTK_WINDOW(widget)) != GTK_WINDOW(parentWidget)) continue;
        if (popup) return false;
        popup = widget;
    }
    if (!popup) return false;
    GdkWindow* window = gtk_widget_get_window(popup);
    if (!window) return false;

    const int position = editor.GetCurrentPos();
    const wxPoint caret = editor.PointFromPosition(position);
    gint x = 0, y = 0;
    if (!gtk_widget_translate_coordinates(editorWidget, parentWidget, caret.x, caret.y, &x, &y)) return false;
    GdkRectangle anchor{x, y, 1, editor.TextHeight(editor.LineFromPosition(position))};

    // wxWidgets 3.2 clamps its Scintilla popup to desktop-global monitor
    // coordinates, whereas Wayland expects coordinates relative to the parent.
    // GTK must remap the popup for the new anchor to take effect.
    gtk_widget_hide(popup);
    gdk_window_move_to_rect(window, &anchor, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST,
                            static_cast<GdkAnchorHints>(GDK_ANCHOR_FLIP_Y | GDK_ANCHOR_SLIDE_X |
                                                        GDK_ANCHOR_SLIDE_Y), 0, 0);
    gtk_widget_show(popup);
#else
    (void)editor;
#endif
    return true;
}
