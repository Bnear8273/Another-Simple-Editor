#include "completion_popup.h"

#include <wx/listbox.h>
#include <wx/popupwin.h>
#include <wx/stc/stc.h>
#include <wx/sizer.h>
#include <wx/settings.h>

#ifdef __WXGTK__
#include <gtk/gtk.h>
#ifdef GDK_WINDOWING_WAYLAND
#include <gdk/gdkwayland.h>
#endif
#endif

struct CompletionPopup::Impl {
    wxStyledTextCtrl* editor;
    wxPopupWindow* window;
    wxListBox* list;
    std::function<void(int)> accept;
    std::vector<wxString> labels;
    bool manuallySelected = false;

    Impl(wxStyledTextCtrl* e, std::function<void(int)> a) : editor(e), accept(std::move(a)) {
        window = new wxPopupWindow(editor, wxBORDER_SIMPLE);
        window->SetName("CompletionPopup");
        list = new wxListBox(window, wxID_ANY, wxDefaultPosition, wxDefaultSize, 0, nullptr, wxLB_SINGLE);
        list->SetFont(editor->StyleGetFont(wxSTC_STYLE_DEFAULT));
        auto* sizer = new wxBoxSizer(wxVERTICAL);
        sizer->Add(list, 1, wxEXPAND);
        window->SetSizer(sizer);
        list->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& event) {
            const int index = list->HitTest(event.GetPosition());
            if (index != wxNOT_FOUND) accept(index);
            else event.Skip();
        });
    }
    ~Impl() { window->Destroy(); }

    bool Anchor(int prefixStart) {
        const wxPoint caret = editor->PointFromPosition(prefixStart);
        const int height = editor->TextHeight(editor->LineFromPosition(prefixStart));
        window->Position(editor->ClientToScreen(caret), wxSize(0, height));
        window->Show();
#if defined(__WXGTK__) && defined(GDK_WINDOWING_WAYLAND)
#if GTK_CHECK_VERSION(3, 22, 0)
        if (GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default())) {
            GtkWidget* editorWidget = GTK_WIDGET(editor->GetHandle());
            GtkWidget* parentWidget = gtk_widget_get_toplevel(editorWidget);
            GtkWidget* popup = GTK_WIDGET(window->GetHandle());
            if (!GTK_IS_WINDOW(parentWidget) || !GTK_IS_WINDOW(popup)) return false;
            GdkWindow* gdkWindow = gtk_widget_get_window(popup);
            gint x = 0, y = 0;
            if (!gdkWindow || !gtk_widget_translate_coordinates(editorWidget, parentWidget, caret.x, caret.y, &x, &y)) return false;
            GdkRectangle anchor{x, y, 1, height};
            gtk_widget_hide(popup);
            gdk_window_move_to_rect(gdkWindow, &anchor, GDK_GRAVITY_SOUTH_WEST, GDK_GRAVITY_NORTH_WEST,
                static_cast<GdkAnchorHints>(GDK_ANCHOR_FLIP_Y | GDK_ANCHOR_SLIDE_X | GDK_ANCHOR_SLIDE_Y), 0, 0);
            gtk_widget_show(popup);
        }
#endif
#endif
        return true;
    }
};

CompletionPopup::CompletionPopup(wxStyledTextCtrl* editor, std::function<void(int)> accept)
    : impl_(std::make_unique<Impl>(editor, std::move(accept))) {}
CompletionPopup::~CompletionPopup() = default;
bool CompletionPopup::Active() const { return impl_->window->IsShown(); }
bool CompletionPopup::OwnsFocus() const {
    for (wxWindow* focus = wxWindow::FindFocus(); focus; focus = focus->GetParent())
        if (focus == impl_->window) return true;
    return false;
}
int CompletionPopup::Selected() const { return impl_->list->GetSelection(); }
void CompletionPopup::Hide() { impl_->window->Hide(); impl_->labels.clear(); impl_->manuallySelected = false; }
void CompletionPopup::MoveSelection(int amount) {
    const int count = static_cast<int>(impl_->labels.size());
    if (!count) return;
    int index = Selected();
    const int next = wxClip(index + amount, 0, count - 1);
    if (next != index) impl_->manuallySelected = true;
    index = next;
    impl_->list->SetSelection(index);
    impl_->list->EnsureVisible(index);
}
bool CompletionPopup::Update(const std::vector<wxString>& labels, int prefixStart) {
    if (labels.empty()) { Hide(); return false; }
    if (Active() && labels == impl_->labels) return true;
    int selected = Selected();
    wxString previous;
    if (impl_->manuallySelected && selected >= 0 && static_cast<size_t>(selected) < impl_->labels.size()) previous = impl_->labels[selected];
    impl_->labels = labels;
    wxArrayString values;
    for (const auto& label : labels) values.Add(label);
    impl_->list->Freeze();
    impl_->list->Set(values);
    int index = previous.empty() ? wxNOT_FOUND : values.Index(previous);
    if (index == wxNOT_FOUND) { index = 0; impl_->manuallySelected = false; }
    impl_->list->SetSelection(index);
    impl_->list->Thaw();
    wxFont font = impl_->editor->StyleGetFont(wxSTC_STYLE_DEFAULT);
    const int zoomedSize = wxMax(6, font.GetPointSize() + impl_->editor->GetZoom());
    if (font.GetPointSize() != zoomedSize) font.SetPointSize(zoomedSize);
    if (impl_->list->GetFont() != font) impl_->list->SetFont(font);
    const int lineHeight = wxMax(impl_->editor->TextHeight(impl_->editor->LineFromPosition(prefixStart)),
        impl_->list->GetCharHeight() + impl_->editor->FromDIP(4));
    const int rows = wxMin(8, static_cast<int>(labels.size()));
    int maxTextWidth = 0;
    const size_t sampleCount = wxMin<size_t>(25, labels.size());
    for (size_t i = 0; i < sampleCount; ++i)
        maxTextWidth = wxMax(maxTextWidth, impl_->list->GetTextExtent(labels[i]).GetWidth());
    const int scrollWidth = wxMax(0, wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, impl_->list));
    const int width = wxClip(maxTextWidth + scrollWidth + impl_->editor->FromDIP(24),
        impl_->editor->FromDIP(320), impl_->editor->FromDIP(720));
    const int height = wxMax(impl_->editor->FromDIP(40), lineHeight * rows + impl_->editor->FromDIP(12));
    impl_->window->SetSize(width, height);
    impl_->window->Layout();
    if (!Active()) {
        if (!impl_->Anchor(prefixStart)) { Hide(); return false; }
    }
    return true;
}
