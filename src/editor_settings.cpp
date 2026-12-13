#include "editor_frame.h"
#include "app_config.h"
#include "build_run.h"
#include "editor_theme.h"

#include <wx/settings.h>
#include <wx/config.h>
#include <wx/checkbox.h>
#include <wx/fontenum.h>
#include <wx/fontdlg.h>
#include <wx/listbox.h>
#include <wx/notebook.h>
#include <wx/choice.h>
#include <wx/display.h>
#include <wx/scrolwin.h>
#include <wx/spinctrl.h>
#include <wx/statline.h>
#include <wx/splitter.h>
#include <wx/panel.h>
#include <functional>
#include <memory>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#include <uxtheme.h>
#include <wx/fontutil.h>
#endif
#ifdef __WXGTK__
#include <gtk/gtk.h>
#include <pango/pangocairo.h>
#include "pixel_font_rendering.h"
#endif

namespace {
#ifdef __WXMSW__
// Classic Win32 frames keep a light title bar unless asked otherwise.
void ApplyDarkTitleBar(wxWindow* window, bool dark) {
    using DwmSetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
    static const auto setAttribute = [] {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        return module ? reinterpret_cast<DwmSetWindowAttributeFn>(
                            GetProcAddress(module, "DwmSetWindowAttribute"))
                      : nullptr;
    }();
    if (!setAttribute || !window) return;
    const BOOL value = dark ? TRUE : FALSE;
    HWND hwnd = static_cast<HWND>(window->GetHWND());
    setAttribute(hwnd, 20, &value, sizeof(value));
    // DWMWA_BORDER_COLOR: keep the Windows 11 resize border dark as well.
    const COLORREF border = dark ? RGB(32, 32, 32) : 0xFFFFFFFF;
    setAttribute(hwnd, 34, &border, sizeof(border));
}
#else
void ApplyDarkTitleBar(wxWindow*, bool) {}
#endif
}  // namespace

void EditorFrame::ApplySystemAppearance() {
    const EditorTheme& activeTheme = ResolveEditorTheme(themeId_, IsSystemDarkMode());
    const bool dark = activeTheme.dark;
    const wxColour systemBackground = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
#if wxCHECK_VERSION(3, 3, 0)
    // wxWidgets 3.3 paints its own dark chrome; reuse its surface colour so the
    // status bar does not stand out as a darker box.
    const wxColour background = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
    const wxColour foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
#else
    const wxColour background = dark ? wxColour(30, 30, 30) : systemBackground;
    const wxColour foreground = dark ? wxColour(212, 212, 212)
                                     : wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
#endif
    constexpr double gutterTint = 0.16;
    const wxColour gutter(
        static_cast<unsigned char>(background.Red() * (1.0 - gutterTint) +
                                   foreground.Red() * gutterTint),
        static_cast<unsigned char>(background.Green() * (1.0 - gutterTint) +
                                   foreground.Green() * gutterTint),
        static_cast<unsigned char>(background.Blue() * (1.0 - gutterTint) +
                                   foreground.Blue() * gutterTint));
    editor_->StyleSetFont(wxSTC_STYLE_DEFAULT, editorFont_);
#ifdef __WXGTK__
    if (!fontFamilies_.empty()) {
        editor_->StyleSetFaceName(wxSTC_STYLE_DEFAULT, wxJoin(fontFamilies_, ','));
    }
#endif
#if defined(__WXMSW__)
    editor_->SetFontQuality(pixelFontRendering_
        ? wxSTC_EFF_QUALITY_NON_ANTIALIASED
        : wxSTC_EFF_QUALITY_DEFAULT);
#endif
    editor_->StyleSetBackground(wxSTC_STYLE_DEFAULT, background);
    editor_->StyleSetForeground(wxSTC_STYLE_DEFAULT, foreground);
    editor_->StyleClearAll();
    ApplySyntaxHighlighting();
    editor_->StyleSetForeground(wxSTC_STYLE_LINENUMBER, foreground);
    editor_->StyleSetBackground(wxSTC_STYLE_LINENUMBER, gutter);
    editor_->SetBackgroundColour(background);
    editor_->SetCaretForeground(foreground);
    editor_->SetSelBackground(true,
        wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT));
    editor_->SetSelForeground(true,
        wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT));
    for (int margin = 0; margin < editor_->GetMarginCount(); ++margin) {
        editor_->SetMarginWidth(margin, 0);
    }
    editor_->SetMarginType(0, wxSTC_MARGIN_NUMBER);
    editor_->SetMarginBackground(0, gutter);
    UpdateLineNumberWidth();
    editor_->SetMarginLeft(FromDIP(4));
    editor_->SetExtraDescent(FromDIP(extraLineSpacing_));
    editor_->SetTabWidth(tabWidth_);
    editor_->SetIndent(tabWidth_);
#if defined(__WXGTK__)
    ApplyPixelFontRendering();
#endif
    editor_->Refresh();
#ifdef __WXMSW__
    HWND editorHwnd = static_cast<HWND>(editor_->GetHWND());
    SetWindowTheme(editorHwnd, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    // Scintilla paints its own scrollbars; theme that child window too.
    if (HWND scintilla = ::FindWindowExW(editorHwnd, nullptr, L"Scintilla", nullptr)) {
        SetWindowTheme(scintilla, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    }
    SetWindowTheme(static_cast<HWND>(GetHWND()),
                   dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
#endif
    SetBackgroundColour(background);
    if (wxWindow* parent = editor_->GetParent()) parent->SetBackgroundColour(background);
    for (wxWindow* child : GetChildren()) {
        if (wxDynamicCast(child, wxPanel) || wxDynamicCast(child, wxSplitterWindow)) {
            child->SetBackgroundColour(background);
            child->Refresh();
        }
    }
    if (wxStatusBar* bar = GetStatusBar()) {
        bar->SetBackgroundColour(background);
        bar->SetForegroundColour(foreground);
#if defined(__WXMSW__) && !wxCHECK_VERSION(3, 3, 0)
        SetWindowTheme(static_cast<HWND>(bar->GetHWND()),
                       dark ? L"" : L"Explorer", dark ? L"" : nullptr);
#endif
        for (wxWindow* child : bar->GetChildren()) {
            child->SetBackgroundColour(background);
            child->SetForegroundColour(foreground);
            child->Refresh();
        }
        bar->Refresh();
    }
    ApplyDarkTitleBar(this, dark);
    if (buildRun_) buildRun_->ApplyAppearance();
}

void EditorFrame::LoadEditorSettings() {
    EDITOR_CONFIG(config);
    wxString faceName;
    wxString fontInfo;
    long pointSize = editorFont_.IsOk() ? editorFont_.GetPointSize() : 10;
    long lineSpacing = 0;
    long tabWidth = 4;
    bool pixelFontRendering = false;
    config.Read(wxS("/Editor/Font"), &fontInfo);
    config.Read(wxS("/Editor/FontFace"), &faceName);
    config.Read(wxS("/Editor/FontSize"), &pointSize, pointSize);
    config.Read(wxS("/Editor/LineSpacing"), &lineSpacing, 0L);
    config.Read(wxS("/Editor/TabWidth"), &tabWidth, 4L);
    config.Read(wxS("/Editor/AutoClosePairs"), &autoClosePairs_, true);
    config.Read(wxS("/Editor/PixelFontRendering"), &pixelFontRendering,
                false);
    config.Read(wxS("/Editor/Theme"), &themeId_, wxS("system"));
    if (themeId_ == wxS("modern-light")) themeId_ = wxS("2026-light");
    bool knownTheme = false;
    for (const auto& theme : AvailableEditorThemes()) knownTheme |= theme.id == themeId_;
    if (!knownTheme) themeId_ = wxS("system");

    if (!fontInfo.empty()) {
        wxFont configuredFont;
        if (configuredFont.SetNativeFontInfo(fontInfo)) {
            editorFont_ = configuredFont;
        }
    }
    if (pointSize >= 6 && pointSize <= 72) {
        editorFont_.SetPointSize(static_cast<int>(pointSize));
    }
    if (!faceName.empty() && wxFontEnumerator::IsValidFacename(faceName)) {
        editorFont_.SetFaceName(faceName);
    }
    long familyCount = 0;
    config.Read(wxS("/Editor/FontFamilies/Count"), &familyCount, 0L);
    for (long i = 0; i < wxMin(familyCount, 100L); ++i) {
        wxString family;
        if (config.Read(wxString::Format(wxS("/Editor/FontFamilies/%ld"), i), &family) &&
            !family.empty() && fontFamilies_.Index(family, false) == wxNOT_FOUND) {
            fontFamilies_.Add(family);
        }
    }
    if (fontFamilies_.empty()) {
        fontFamilies_.Add(editorFont_.GetFaceName());
    }
    for (size_t i = 0; i < fontFamilies_.size(); ++i) {
        bool disabled = pixelFontRendering;
        config.Read(wxString::Format(wxS("/Editor/FontAntialias/%zu"), i), &disabled, pixelFontRendering);
        if (disabled) pixelFontFamilies_.Add(fontFamilies_[i]);
    }
    extraLineSpacing_ = static_cast<int>(wxClip(lineSpacing, 0L, 30L));
    tabWidth_ = static_cast<int>(wxClip(tabWidth, 1L, 16L));
    pixelFontRendering_ = pixelFontFamilies_.Index(fontFamilies_[0], false) != wxNOT_FOUND;
}

void EditorFrame::SaveEditorSettings() {
    EDITOR_CONFIG(config);
    config.DeleteGroup(wxS("/Editor/FontFamilies"));
    config.Write(wxS("/Editor/FontFamilies/Count"), static_cast<long>(fontFamilies_.size()));
    for (size_t i = 0; i < fontFamilies_.size(); ++i) {
        config.Write(wxString::Format(wxS("/Editor/FontFamilies/%zu"), i), fontFamilies_[i]);
    }
    config.DeleteGroup(wxS("/Editor/FontAntialias"));
    for (size_t i = 0; i < fontFamilies_.size(); ++i) {
        config.Write(wxString::Format(wxS("/Editor/FontAntialias/%zu"), i),
                     pixelFontFamilies_.Index(fontFamilies_[i], false) != wxNOT_FOUND);
    }
    config.Write(wxS("/Editor/Font"), editorFont_.GetNativeFontInfoDesc());
    config.Write(wxS("/Editor/FontFace"), editorFont_.GetFaceName());
    config.Write(wxS("/Editor/FontSize"), EffectiveFontSize());
    config.Write(wxS("/Editor/LineSpacing"), extraLineSpacing_);
    config.Write(wxS("/Editor/TabWidth"), tabWidth_);
    config.Write(wxS("/Editor/AutoClosePairs"), autoClosePairs_);
    config.Write(wxS("/Editor/PixelFontRendering"), pixelFontRendering_);
    config.Write(wxS("/Editor/Theme"), themeId_);
    config.Flush();
}

int EditorFrame::EffectiveFontSize() const {
    return static_cast<int>(wxClip(
        editorFont_.GetPointSize() + editor_->GetZoom(), 6, 72));
}

void EditorFrame::SetEffectiveFontSize(int pointSize) {
    const int clampedSize = static_cast<int>(wxClip(pointSize, 6, 72));
    editor_->SetZoom(clampedSize - editorFont_.GetPointSize());
}

#ifdef __WXGTK__
void EditorFrame::ApplyPixelFontRendering() {
    // wxGTK draws wxStyledTextCtrl text through wxCairoContext, which creates
    // Pango layouts using the thread's default font map, not the widget's map.
    PangoFontMap* fontMap = pango_cairo_font_map_get_default();
    if (fontMap && PANGO_IS_FC_FONT_MAP(fontMap)) {
        SetPixelFontRendering(PANGO_FC_FONT_MAP(fontMap), pixelFontFamilies_, true);
        pango_context_changed(gtk_widget_get_pango_context(GTK_WIDGET(editor_->GetHandle())));
    }
}
#endif

void EditorFrame::OnEditorSettings(wxCommandEvent&) {
    wxDialog dialog(this, wxID_ANY, _("Editor Settings"), wxDefaultPosition,
                    wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* notebook = new wxNotebook(&dialog, wxID_ANY);
    auto* scroll = new wxScrolledWindow(notebook, wxID_ANY, wxDefaultPosition,
                                         wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
    scroll->SetScrollRate(0, FromDIP(12));
    auto* content = new wxBoxSizer(wxVERTICAL);
    auto addHeading = [scroll, content, this](const wxString& text) {
        auto* heading = new wxStaticText(scroll, wxID_ANY, text);
        wxFont font = heading->GetFont();
        font.MakeBold();
        heading->SetFont(font);
        content->Add(heading, 0, wxBOTTOM, FromDIP(8));
    };

    addHeading(_("Appearance"));
    auto* appearanceGrid = new wxFlexGridSizer(2, FromDIP(10), FromDIP(10));
    appearanceGrid->AddGrowableCol(1, 1);
    appearanceGrid->Add(new wxStaticText(scroll, wxID_ANY, _("Color theme")),
                        0, wxALIGN_CENTER_VERTICAL);
    wxArrayString themeLabels;
    int selectedTheme = 0;
    const auto& themes = AvailableEditorThemes();
    for (size_t i = 0; i < themes.size(); ++i) {
        themeLabels.Add(themes[i].label);
        if (themes[i].id == themeId_) selectedTheme = static_cast<int>(i);
    }
    auto* themeChoice = new wxChoice(scroll, wxID_ANY, wxDefaultPosition,
                                     wxDefaultSize, themeLabels);
    themeChoice->SetSelection(selectedTheme);
    appearanceGrid->Add(themeChoice, 0, wxEXPAND);
    content->Add(appearanceGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(18));

#ifdef __WXGTK__
    const wxString fontLabel = _("Fonts (drag to reorder)");
#else
    const wxString fontLabel = _("Font");
#endif
    addHeading(fontLabel);
    auto* list = new wxListBox(scroll, wxID_ANY, wxDefaultPosition,
                               FromDIP(wxSize(320, 110)), fontFamilies_, wxLB_SINGLE);
    content->Add(list, 0, wxEXPAND | wxBOTTOM, FromDIP(8));
    auto* actions = new wxBoxSizer(wxHORIZONTAL);
    auto* add = new wxButton(scroll, wxID_ANY, _("Add..."));
    auto* remove = new wxButton(scroll, wxID_ANY, _("Remove"));
    actions->Add(add, 0, wxRIGHT, FromDIP(8));
    actions->Add(remove);
    content->Add(actions, 0, wxBOTTOM, FromDIP(12));

#ifndef __WXGTK__
    add->SetLabel(_("Change..."));
    content->Add(new wxStaticText(scroll, wxID_ANY,
        _("Ordered font fallback is currently available on GTK only.")),
        0, wxBOTTOM, FromDIP(12));
#endif

    auto* grid = new wxFlexGridSizer(2, FromDIP(10), FromDIP(10));
    grid->AddGrowableCol(1, 1);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Font size")),
              0, wxALIGN_CENTER_VERTICAL);
    auto* size = new wxSpinCtrl(scroll, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                wxDefaultSize, wxSP_ARROW_KEYS, 6, 72, EffectiveFontSize());
    grid->Add(size, 0, wxEXPAND);
    grid->Add(new wxStaticText(scroll, wxID_ANY, _("Line spacing (extra pixels)")),
              0, wxALIGN_CENTER_VERTICAL);
    auto* spacing = new wxSpinCtrl(scroll, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                   wxDefaultSize, wxSP_ARROW_KEYS, 0, 30, extraLineSpacing_);
    grid->Add(spacing, 0, wxEXPAND);
    content->Add(grid, 0, wxBOTTOM | wxEXPAND, FromDIP(12));

    auto disabledFamilies = std::make_shared<wxArrayString>(pixelFontFamilies_);
    auto* pixelFontRendering = new wxCheckBox(
        scroll, wxID_ANY, _("Disable anti-aliasing for selected font"));
    pixelFontRendering->SetValue(pixelFontRendering_);
#if !defined(__WXGTK__) && !defined(__WXMSW__)
    pixelFontRendering->Disable();
#endif
    content->Add(pixelFontRendering, 0, wxBOTTOM, FromDIP(18));

    addHeading(_("Preview"));
    auto* preview = new wxStyledTextCtrl(scroll, wxID_ANY, wxDefaultPosition,
                                         FromDIP(wxSize(320, 150)), wxBORDER_SIMPLE);
    // Wide literal: a narrow one is decoded with the current locale encoding on
    // Windows (GBK), which both breaks the catalog lookup and shows mojibake.
    preview->SetText(_(wxS("Aa Bb 0123 中文")));
    for (int i = 0; i < preview->GetMarginCount(); ++i) preview->SetMarginWidth(i, 0);
#ifdef __WXGTK__
    PangoFontMap* previewFontMap = pango_cairo_font_map_get_default();
    if (previewFontMap != nullptr && !PANGO_IS_FC_FONT_MAP(previewFontMap)) {
        previewFontMap = nullptr;
    }
#endif
    auto lastPreviewFamilies = std::make_shared<wxArrayString>();
    auto previewInitialized = std::make_shared<bool>(false);
    auto updatePreview = [=]() {
        wxFont font = editorFont_;
        if (list->GetCount() > 0) font.SetFaceName(list->GetString(0));
        font.SetPointSize(wxClip(size->GetValue(), 6, 72));
        preview->StyleSetFont(wxSTC_STYLE_DEFAULT, font);
        preview->StyleSetBackground(wxSTC_STYLE_DEFAULT,
            wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW));
        preview->StyleSetForeground(wxSTC_STYLE_DEFAULT,
            wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
#ifdef __WXGTK__
        wxArrayString families;
        for (unsigned int i = 0; i < list->GetCount(); ++i) families.Add(list->GetString(i));
        preview->StyleSetFaceName(wxSTC_STYLE_DEFAULT, wxJoin(families, ','));
        if (previewFontMap != nullptr && (!*previewInitialized || *lastPreviewFamilies != *disabledFamilies)) {
            SetPixelFontRendering(PANGO_FC_FONT_MAP(previewFontMap), *disabledFamilies, true);
            pango_context_changed(gtk_widget_get_pango_context(GTK_WIDGET(preview->GetHandle())));
            *lastPreviewFamilies = *disabledFamilies;
            *previewInitialized = true;
        }
#elif defined(__WXMSW__)
        preview->SetFontQuality(pixelFontRendering->GetValue()
            ? wxSTC_EFF_QUALITY_NON_ANTIALIASED : wxSTC_EFF_QUALITY_DEFAULT);
#endif
        preview->StyleClearAll();
        preview->SetExtraDescent(FromDIP(spacing->GetValue()));
        preview->Refresh();
        remove->Enable(list->GetSelection() != wxNOT_FOUND && list->GetCount() > 1);
    };
    if (list->GetCount()) list->SetSelection(0);
    auto updateSelection = [=]() {
        const int selected = list->GetSelection();
        pixelFontRendering->SetValue(selected != wxNOT_FOUND &&
            disabledFamilies->Index(list->GetString(selected), false) != wxNOT_FOUND);
        updatePreview();
    };
    list->Bind(wxEVT_LISTBOX, [updateSelection](wxCommandEvent&) { updateSelection(); });
    add->Bind(wxEVT_BUTTON, [&, updateSelection](wxCommandEvent&) {
        wxFontData data;
        data.SetInitialFont(editorFont_);
        wxFontDialog picker(&dialog, data);
        if (picker.ShowModal() != wxID_OK) return;
        const wxString family = picker.GetFontData().GetChosenFont().GetFaceName();
        if (family.empty()) return;
        const int existing = list->FindString(family, false);
#ifdef __WXGTK__
        if (existing == wxNOT_FOUND) {
            list->Append(family);
            list->SetSelection(list->GetCount() - 1);
        } else {
            list->SetSelection(existing);
        }
#else
        (void)existing;
        list->Clear();
        list->Append(family);
        list->SetSelection(0);
#endif
        updateSelection();
    });
    remove->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) {
        const int selected = list->GetSelection();
        if (selected != wxNOT_FOUND && list->GetCount() > 1) {
            const int disabledIndex = disabledFamilies->Index(list->GetString(selected), false);
            if (disabledIndex != wxNOT_FOUND) disabledFamilies->RemoveAt(disabledIndex);
            list->Delete(selected);
            list->SetSelection(wxMin(selected, static_cast<int>(list->GetCount()) - 1));
            updateSelection();
        }
    });
#ifdef __WXGTK__
    gtk_tree_view_set_reorderable(list->m_treeview, TRUE);
    list->Bind(wxEVT_CHAR_HOOK, [=](wxKeyEvent& event) {
        const int selected = list->GetSelection();
        const int direction = event.GetKeyCode() == WXK_UP ? -1 :
                              event.GetKeyCode() == WXK_DOWN ? 1 : 0;
        const int target = selected + direction;
        if (!event.AltDown() || direction == 0 || selected == wxNOT_FOUND ||
            target < 0 || target >= static_cast<int>(list->GetCount())) {
            event.Skip();
            return;
        }
        const wxString family = list->GetString(selected);
        list->Delete(selected);
        list->Insert(family, target);
        list->SetSelection(target);
        updateSelection();
    });
    g_signal_connect_data(
        list->m_treeview, "drag-end",
        G_CALLBACK(+[](GtkWidget*, GdkDragContext*, gpointer data) {
            (*static_cast<std::function<void()>*>(data))();
        }),
        new std::function<void()>(updateSelection),
        +[](gpointer data, GClosure*) { delete static_cast<std::function<void()>*>(data); },
        GConnectFlags(0));
#endif
    size->Bind(wxEVT_SPINCTRL, [updatePreview](wxSpinEvent&) { updatePreview(); });
    size->Bind(wxEVT_TEXT, [updatePreview](wxCommandEvent&) { updatePreview(); });
    spacing->Bind(wxEVT_SPINCTRL, [updatePreview](wxSpinEvent&) { updatePreview(); });
    spacing->Bind(wxEVT_TEXT, [updatePreview](wxCommandEvent&) { updatePreview(); });
    pixelFontRendering->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) {
        const int selected = list->GetSelection();
        if (selected == wxNOT_FOUND) return;
        const wxString family = list->GetString(selected);
        const int index = disabledFamilies->Index(family, false);
        if (pixelFontRendering->GetValue() && index == wxNOT_FOUND) disabledFamilies->Add(family);
        if (!pixelFontRendering->GetValue() && index != wxNOT_FOUND) disabledFamilies->RemoveAt(index);
        updatePreview();
    });
    updateSelection();
    content->Add(preview, 0, wxEXPAND | wxBOTTOM, FromDIP(4));
    scroll->SetSizer(content);
    notebook->AddPage(scroll, _("Font"));

    auto* editPage = new wxScrolledWindow(notebook, wxID_ANY, wxDefaultPosition,
                                           wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
    editPage->SetScrollRate(0, FromDIP(12));
    auto* editContent = new wxBoxSizer(wxVERTICAL);
    auto* indentGrid = new wxFlexGridSizer(2, FromDIP(10), FromDIP(10));
    indentGrid->AddGrowableCol(1, 1);
    indentGrid->Add(new wxStaticText(editPage, wxID_ANY, _("Tab width")),
                    0, wxALIGN_CENTER_VERTICAL);
    auto* tabWidth = new wxSpinCtrl(editPage, wxID_ANY, wxEmptyString, wxDefaultPosition,
                                    wxDefaultSize, wxSP_ARROW_KEYS, 1, 16, tabWidth_);
    indentGrid->Add(tabWidth, 0, wxEXPAND);
    editContent->Add(indentGrid, 0, wxEXPAND | wxBOTTOM, FromDIP(18));
    auto* autoClosePairs = new wxCheckBox(editPage, wxID_ANY,
                                           _("Automatically close brackets and quotes"));
    autoClosePairs->SetValue(autoClosePairs_);
    editContent->Add(autoClosePairs, 0, wxBOTTOM, FromDIP(8));
    auto* editOuter = new wxBoxSizer(wxVERTICAL);
    editOuter->Add(editContent, 0, wxALL | wxEXPAND, FromDIP(12));
    editPage->SetSizer(editOuter);
    notebook->AddPage(editPage, _("Edit"));
    outer->Add(notebook, 1, wxALL | wxEXPAND, FromDIP(12));
    outer->Add(new wxStaticLine(&dialog), 0, wxLEFT | wxRIGHT | wxEXPAND, FromDIP(12));
    outer->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL),
               0, wxALL | wxEXPAND, FromDIP(12));
    dialog.SetSizer(outer);
    dialog.SetMinSize(FromDIP(wxSize(390, 350)));
    // Measure the page and native notebook chrome, then let the dialog sizer
    // account for its actual margins, separator, and buttons.
    notebook->SetMinSize(notebook->CalcSizeFromPage(content->CalcMin()));
    const wxSize initialClientSize = outer->CalcMin();
    notebook->SetMinSize(wxDefaultSize);
    wxSize initialSize = dialog.ClientToWindowSize(initialClientSize);
    const int displayIndex = wxDisplay::GetFromWindow(this);
    if (displayIndex != wxNOT_FOUND) {
        const wxSize available = wxDisplay(displayIndex).GetClientArea().GetSize();
        initialSize.x = wxMin(initialSize.x, available.x);
        initialSize.y = wxMin(initialSize.y, available.y);
    }
    dialog.SetSize(initialSize);
    dialog.CentreOnParent();
    if (dialog.ShowModal() != wxID_OK) {
#ifdef __WXGTK__
        // The preview uses the same Pango map as the editor. Restore the
        // saved settings when the dialog is cancelled.
        ApplyPixelFontRendering();
        editor_->Refresh();
#endif
        return;
    }
    if (themeChoice->GetSelection() != wxNOT_FOUND)
        themeId_ = themes[static_cast<size_t>(themeChoice->GetSelection())].id;
    fontFamilies_.Clear();
    for (unsigned int i = 0; i < list->GetCount(); ++i) fontFamilies_.Add(list->GetString(i));
    if (!fontFamilies_.empty()) editorFont_.SetFaceName(fontFamilies_[0]);
    editorFont_.SetPointSize(size->GetValue());
    editor_->SetZoom(0);
    extraLineSpacing_ = spacing->GetValue();
    tabWidth_ = tabWidth->GetValue();
    autoClosePairs_ = autoClosePairs->GetValue();
    pixelFontFamilies_ = *disabledFamilies;
    pixelFontRendering_ = pixelFontFamilies_.Index(fontFamilies_[0], false) != wxNOT_FOUND;
    ApplySystemAppearance();
    SaveEditorSettings();
}
