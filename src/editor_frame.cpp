#include "editor_frame.h"
#include "build_run.h"
#include "editor_theme.h"
#include "completion_manager.h"

#include <wx/filename.h>
#include <wx/settings.h>
#include <algorithm>

namespace {
constexpr int ID_OPEN = wxID_HIGHEST + 1;
constexpr int ID_SAVE = wxID_HIGHEST + 2;
constexpr int ID_SAVE_AS = wxID_HIGHEST + 3;
constexpr int ID_UNDO = wxID_HIGHEST + 4;
constexpr int ID_REDO = wxID_HIGHEST + 5;
constexpr int ID_FIND = wxID_HIGHEST + 6;
constexpr int ID_FIND_NEXT = wxID_HIGHEST + 7;
constexpr int ID_FIND_PREVIOUS = wxID_HIGHEST + 8;
constexpr int ID_EDITOR_SETTINGS = wxID_HIGHEST + 9;
constexpr int ID_COMPLETION_SETTINGS = wxID_HIGHEST + 10;
constexpr int ID_FILE_BUILD_SETTINGS = wxID_HIGHEST + 11;
constexpr int ID_BUILD = wxID_HIGHEST + 12;
constexpr int ID_RUN = wxID_HIGHEST + 13;
constexpr int ID_VIEW_OUTPUT = wxID_HIGHEST + 14;
struct LanguageOption {
    SyntaxLanguage id;
    wxString label;
    std::vector<wxString> extensions;
};

const std::vector<LanguageOption>& LanguageOptions() {
    static const std::vector<LanguageOption> options = {
        {SyntaxLanguage::PlainText, _("Plain Text"), {}},
        {SyntaxLanguage::C, wxS("C"), {wxS("c")}},
        {SyntaxLanguage::Cpp, wxS("C++"),
         {wxS("h"), wxS("cc"), wxS("hh"), wxS("cpp"), wxS("hpp"),
          wxS("cxx"), wxS("hxx"), wxS("c++"), wxS("h++")}},
        {SyntaxLanguage::Rust, wxS("Rust"), {wxS("rs")}}
    };
    return options;
}

SyntaxLanguage DetectSyntaxLanguage(const wxString& path) {
    const wxString ext = wxFileName(path).GetExt().Lower();
    for (const auto& option : LanguageOptions()) {
        if (std::find(option.extensions.begin(), option.extensions.end(), ext) != option.extensions.end())
            return option.id;
    }
    return SyntaxLanguage::PlainText;
}
}


EditorFrame::EditorFrame()
    : wxFrame(nullptr, wxID_ANY, _("Another Simple Editor"), wxDefaultPosition,
              wxSize(960, 680)),
      syntaxWarmupTimer_(this) {
    auto* fileMenu = new wxMenu;
    fileMenu->Append(ID_OPEN, _("Open...") + wxS("\tCtrl+O"));
    fileMenu->Append(ID_SAVE, _("Save") + wxS("\tCtrl+S"));
    fileMenu->Append(ID_SAVE_AS, _("Save As...") + wxS("\tCtrl+Shift+S"));
    fileMenu->AppendSeparator();
    fileMenu->Append(wxID_EXIT, _("Exit"));

    auto* menuBar = new wxMenuBar;
    menuBar->Append(fileMenu, _("File"));

    auto* editMenu = new wxMenu;
    editMenu->Append(ID_UNDO, _("Undo") + wxS("\tCtrl+Z"));
    editMenu->Append(ID_REDO, _("Redo") + wxS("\tCtrl+Y"));
    editMenu->AppendSeparator();
    editMenu->Append(ID_FIND, _("Find...") + wxS("\tCtrl+F"));
    editMenu->Append(ID_FIND_NEXT, _("Find Next") + wxS("\tF3"));
    editMenu->Append(ID_FIND_PREVIOUS, _("Find Previous") + wxS("\tShift+F3"));
    menuBar->Append(editMenu, _("Edit"));

    auto* viewMenu = new wxMenu;
    viewMenu->Append(ID_VIEW_OUTPUT, _("Output"));
    menuBar->Append(viewMenu, _("View"));

    auto* runMenu = new wxMenu;
    runMenu->Append(ID_BUILD, _("Build"));
    runMenu->Append(ID_RUN, _("Run") + wxS("\tF5"));
    runMenu->AppendSeparator();
    runMenu->Append(ID_FILE_BUILD_SETTINGS, _("Current File..."));
    menuBar->Append(runMenu, _("Run"));

    auto* settingsMenu = new wxMenu;
    settingsMenu->Append(ID_EDITOR_SETTINGS, _("Editor Settings..."));
    settingsMenu->Append(ID_COMPLETION_SETTINGS, _("Language and Build..."));
    menuBar->Append(settingsMenu, _("Settings"));
    SetMenuBar(menuBar);

    editor_ = new wxStyledTextCtrl(this, wxID_ANY);
    highlighter_ = std::make_unique<TextMateHighlighter>(editor_);
    editor_->SetUseTabs(false);
    editorFont_ = wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
    LoadEditorSettings();
    const bool systemDark = IsSystemDarkMode();
    TextMateHighlighter::Preload(ResolveEditorTheme(themeId_, systemDark).textMateFile);

    auto* statusBar = CreateStatusBar(3);
    cursorStatusWidth_ = FromDIP(120);
    UpdateStatusBarWidths();
    documentStatusLabel_ = new wxStaticText(statusBar, wxID_ANY, wxEmptyString,
        wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
    wxArrayString languageLabels;
    for (const auto& option : LanguageOptions()) languageLabels.Add(option.label);
    languageChoice_ = new wxChoice(statusBar, wxID_ANY, wxDefaultPosition,
                                   wxDefaultSize, languageLabels);
    UpdateLanguageChoice();
    statusBar->SetMinHeight(languageChoice_->GetBestSize().GetHeight());
    ApplySystemAppearance();
    statusBar->Bind(wxEVT_SIZE, [this](wxSizeEvent& event) {
        event.Skip();
        CallAfter(&EditorFrame::UpdateLanguageChoicePosition);
        CallAfter(&EditorFrame::UpdateDocumentStatusPosition);
    });
    CallAfter(&EditorFrame::UpdateLanguageChoicePosition);
    CallAfter(&EditorFrame::UpdateDocumentStatusPosition);
    UpdateCursorPosition();

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { OnFileBuildSettings(); }, ID_FILE_BUILD_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { buildRun_->Start(false); }, ID_BUILD);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { buildRun_->Start(true); }, ID_RUN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { buildRun_->ShowOutputs(); }, ID_VIEW_OUTPUT);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(syntaxLanguage_ == SyntaxLanguage::C || syntaxLanguage_ == SyntaxLanguage::Cpp); }, ID_BUILD);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) { e.Enable(syntaxLanguage_ == SyntaxLanguage::C || syntaxLanguage_ == SyntaxLanguage::Cpp); }, ID_RUN);
    Bind(wxEVT_MENU, &EditorFrame::OnOpen, this, ID_OPEN);
    Bind(wxEVT_MENU, &EditorFrame::OnSave, this, ID_SAVE);
    Bind(wxEVT_MENU, &EditorFrame::OnSaveAs, this, ID_SAVE_AS);
    Bind(wxEVT_MENU, &EditorFrame::OnUndo, this, ID_UNDO);
    Bind(wxEVT_MENU, &EditorFrame::OnRedo, this, ID_REDO);
    Bind(wxEVT_MENU, &EditorFrame::OnFind, this, ID_FIND);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { FindText(true); }, ID_FIND_NEXT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { FindText(false); }, ID_FIND_PREVIOUS);
    Bind(wxEVT_MENU, &EditorFrame::OnEditorSettings, this, ID_EDITOR_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { completion_->Settings(); }, ID_COMPLETION_SETTINGS);
    Bind(wxEVT_CHOICE, &EditorFrame::OnLanguageChoice, this, languageChoice_->GetId());
    Bind(wxEVT_TIMER, &EditorFrame::OnSyntaxWarmupTimer, this, syntaxWarmupTimer_.GetId());
    Bind(wxEVT_FIND, &EditorFrame::OnFindDialogSearch, this);
    Bind(wxEVT_FIND_NEXT, &EditorFrame::OnFindDialogSearch, this);
    Bind(wxEVT_FIND_CLOSE, &EditorFrame::OnFindDialogClose, this);
    Bind(wxEVT_UPDATE_UI, &EditorFrame::OnUpdateUndo, this, ID_UNDO);
    Bind(wxEVT_UPDATE_UI, &EditorFrame::OnUpdateRedo, this, ID_REDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(); }, wxID_EXIT);
    Bind(wxEVT_STC_SAVEPOINTLEFT, &EditorFrame::OnSavePointChanged, this,
         editor_->GetId());
    Bind(wxEVT_STC_SAVEPOINTREACHED, &EditorFrame::OnSavePointChanged, this,
         editor_->GetId());
    Bind(wxEVT_STC_MODIFIED, &EditorFrame::OnEditorModified, this,
         editor_->GetId());
    Bind(wxEVT_STC_STYLENEEDED, [this](wxStyledTextEvent& event) {
        highlighter_->StyleNeeded(event);
    }, editor_->GetId());
    Bind(wxEVT_STC_UPDATEUI, [this](wxStyledTextEvent& event) {
        UpdateCursorPosition();
        if (completion_) completion_->CursorMoved();
        event.Skip();
    }, editor_->GetId());
    Bind(wxEVT_STC_ZOOM, [this](wxStyledTextEvent& event) {
        CallAfter(&EditorFrame::UpdateLineNumberWidth);
        event.Skip();
    }, editor_->GetId());
    editor_->Bind(wxEVT_KEY_DOWN, &EditorFrame::OnEditorKeyDown, this);
    editor_->Bind(wxEVT_CHAR, &EditorFrame::OnEditorChar, this);
    editor_->Bind(wxEVT_MOUSEWHEEL, &EditorFrame::OnEditorMouseWheel, this);
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        ApplySystemAppearance();
        event.Skip();
    });
    Bind(wxEVT_CLOSE_WINDOW, &EditorFrame::OnClose, this);

    completion_ = std::make_unique<CompletionManager>(this, editor_, highlighter_.get());
    buildRun_ = std::make_unique<BuildRunManager>(this);
    UpdateTitle();
}

EditorFrame::~EditorFrame() = default;

void EditorFrame::OnSavePointChanged(wxStyledTextEvent&) {
    if (!loading_) {
        // Scintilla sends save-point notifications during the transition.
        // Read the final state after the notification has completed.
        CallAfter(&EditorFrame::UpdateTitle);
    }
}

void EditorFrame::UpdateSyntaxLanguage(const wxString& path) {
    if (!manualLanguageSelection_) {
        SetSyntaxLanguage(DetectSyntaxLanguage(path), false);
    }
    ApplySyntaxHighlighting();
    if (completion_) completion_->SetDocument(syntaxLanguage_, filePath_);
}

void EditorFrame::ApplySyntaxHighlighting() {
    const bool systemDark = IsSystemDarkMode();
    const auto& theme = ResolveEditorTheme(themeId_, systemDark);
    // Apply the built-in lexers immediately; the TextMate theme replaces them
    // once its background build finishes.
    if (syntaxLanguage_ != SyntaxLanguage::PlainText &&
        !TextMateHighlighter::IsThemeReady(theme.textMateFile) &&
        !TextMateHighlighter::IsThemeFailed(theme.textMateFile)) {
        TextMateHighlighter::Preload(theme.textMateFile);
        if (!syntaxWarmupTimer_.IsRunning()) {
            syntaxWarmupAttempts_ = 0;
            syntaxWarmupTimer_.Start(250);
        }
    }
    highlighter_->SetLanguage(syntaxLanguage_, theme.textMateFile, theme.dark);
    if (completion_ && syntaxLanguage_ != SyntaxLanguage::PlainText) completion_->SyntaxReady();
}

void EditorFrame::OnSyntaxWarmupTimer(wxTimerEvent&) {
    const bool systemDark = IsSystemDarkMode();
    const auto& theme = ResolveEditorTheme(themeId_, systemDark);
    if (TextMateHighlighter::IsThemeReady(theme.textMateFile) ||
        TextMateHighlighter::IsThemeFailed(theme.textMateFile)) {
        syntaxWarmupTimer_.Stop();
        ApplySyntaxHighlighting();
        if (completion_) completion_->SyntaxReady();
    } else if (++syntaxWarmupAttempts_ > 20) {
        // Give up after a few seconds and keep the built-in lexers.
        syntaxWarmupTimer_.Stop();
    }
}

void EditorFrame::OnLanguageChoice(wxCommandEvent&) {
    const int selection = languageChoice_->GetSelection();
    if (selection < 0 || static_cast<size_t>(selection) >= LanguageOptions().size()) return;
    SetSyntaxLanguage(LanguageOptions()[selection].id, true);
    ApplySyntaxHighlighting();
    if (completion_) completion_->SetDocument(syntaxLanguage_, filePath_);
}

void EditorFrame::SetSyntaxLanguage(SyntaxLanguage language, bool manual) {
    for (const auto& option : LanguageOptions()) {
        if (option.id == language) {
            syntaxLanguage_ = option.id;
            if (manual) manualLanguageSelection_ = true;
            UpdateLanguageChoice();
            return;
        }
    }
}

void EditorFrame::UpdateLanguageChoice() {
    for (size_t i = 0; i < LanguageOptions().size(); ++i) {
        if (LanguageOptions()[i].id == syntaxLanguage_) {
            languageChoice_->SetSelection(static_cast<int>(i));
            return;
        }
    }
}

void EditorFrame::UpdateStatusBarWidths() {
    auto* bar = GetStatusBar();
    if (!bar) return;
    const int langWidth = FromDIP(112);
    const int cursorWidth = wxMax(cursorStatusWidth_, FromDIP(100));
    if (languageServiceStatus_.empty()) {
        if (bar->GetFieldsCount() != 3) bar->SetFieldsCount(3);
        const int widths[] = {-1, langWidth, cursorWidth};
        bar->SetStatusWidths(3, widths);
    } else {
        if (bar->GetFieldsCount() != 4) bar->SetFieldsCount(4);
        const int widths[] = {-1, FromDIP(160), langWidth, cursorWidth};
        bar->SetStatusWidths(4, widths);
    }
}

void EditorFrame::SetLanguageServiceStatus(const wxString& status) {
    auto* bar = GetStatusBar();
    if (!bar) return;
    const bool hadStatus = !languageServiceStatus_.empty();
    const bool hasStatus = !status.empty();
    languageServiceStatus_ = status;
    if (hadStatus != hasStatus) {
        UpdateStatusBarWidths();
        UpdateLanguageChoicePosition();
        UpdateDocumentStatusPosition();
        UpdateCursorPosition();
    }
    if (hasStatus && bar->GetFieldsCount() == 4) bar->SetStatusText(status, 1);
    bar->SendSizeEvent();
}

void EditorFrame::UpdateLanguageChoicePosition() {
    wxRect field;
    const int index = languageServiceStatus_.empty() ? 1 : 2;
    if (GetStatusBar() && languageChoice_ && GetStatusBar()->GetFieldRect(index, field)) {
        field.Deflate(FromDIP(2), 0);
        const int height = std::min(languageChoice_->GetBestSize().GetHeight(), field.height);
        field.y += (field.height - height) / 2;
        field.height = height;
        languageChoice_->SetSize(field);
    }
}

void EditorFrame::UpdateDocumentStatusPosition() {
    wxRect field;
    if (GetStatusBar() && documentStatusLabel_ && GetStatusBar()->GetFieldRect(0, field)) {
        field.Deflate(FromDIP(4), 0);
        wxRect labelRect = field;
        const int height = std::min(documentStatusLabel_->GetBestSize().GetHeight(), field.height);
        labelRect.y += (field.height - height) / 2;
        labelRect.height = height;
        documentStatusLabel_->SetSize(labelRect);
    }
}

void EditorFrame::UpdateLineNumberWidth() {
    int digits = 1;
    for (int lines = editor_->GetLineCount(); lines >= 10; lines /= 10) {
        ++digits;
    }
    wxString sample;
    for (int i = 0; i < digits; ++i) {
        sample += wxS('9');
    }
    editor_->SetMarginWidth(
        0, editor_->TextWidth(wxSTC_STYLE_LINENUMBER, sample) + FromDIP(8));
}

void EditorFrame::UpdateCursorPosition() {
    auto* bar = GetStatusBar();
    if (!bar) return;
    const wxString text = wxString::Format(
        _("Line %d, Column %d"), editor_->GetCurrentLine() + 1,
        editor_->GetColumn(editor_->GetCurrentPos()) + 1);
    const int needed = bar->GetTextExtent(text).GetWidth() + FromDIP(28);
    if (needed != cursorStatusWidth_) {
        cursorStatusWidth_ = needed;
        UpdateStatusBarWidths();
        UpdateLanguageChoicePosition();
        UpdateDocumentStatusPosition();
    }
    bar->SetStatusText(text, bar->GetFieldsCount() - 1);
}

void EditorFrame::UpdateTitle() {
    const wxString name = filePath_.empty()
                              ? _("Untitled")
                              : wxFileName(filePath_).GetFullName();
    const bool unsaved = editor_->GetModify();
    SetTitle((unsaved ? wxS("*") : wxString()) + name);
    documentStatusLabel_->SetLabel((unsaved ? wxS("*") : wxString()) + name);
    wxFont statusFont = GetStatusBar()->GetFont();
    if (unsaved) statusFont.MakeItalic();
    documentStatusLabel_->SetFont(statusFont);
    UpdateDocumentStatusPosition();
}

void EditorFrame::OnClose(wxCloseEvent& event) {
    if (ConfirmSaveChanges()) {
        SaveEditorSettings();
        event.Skip();
    } else {
        event.Veto();
    }
}
