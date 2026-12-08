#include "build_run.h"
#include "app_config.h"
#include "app_paths.h"
#include "build_artifacts.h"
#include "build_config.h"
#include "child_process.h"
#include "editor_frame.h"
#include "completion_manager.h"
#include <wx/config.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/notebook.h>
#include <wx/splitter.h>
#include <wx/regex.h>
#include <wx/settings.h>
#include <wx/tokenzr.h>
#include <wx/utils.h>
#include <algorithm>
#include <filesystem>
#include <functional>
#include <chrono>
#include <thread>

namespace {
wxString FindExecutable(const wxString& name) {
    if (name.empty()) return {};
    if (wxFileName(name).IsAbsolute() || name.Find('/') != wxNOT_FOUND || name.Find('\\') != wxNOT_FOUND) {
        if (!wxFileName::IsFileExecutable(name)) return {};
        wxFileName file(name); file.MakeAbsolute(); return file.GetFullPath();
    }
    wxString path, found; wxGetEnv(wxS("PATH"), &path);
    if (wxFindFileInPath(&found, path, name) && wxFileName::IsFileExecutable(found)) return found;
#ifdef __WXMSW__
    if (wxFindFileInPath(&found, path, name + wxS(".exe")) && wxFileName::IsFileExecutable(found)) return found;
#endif
    return {};
}
void AddLines(wxArrayString& result, const wxString& lines) {
    wxStringTokenizer tokens(lines, wxS("\r\n"), wxTOKEN_STRTOK);
    while (tokens.HasMoreTokens()) { wxString item = tokens.GetNextToken(); item.Trim().Trim(false); if (!item.empty()) result.Add(item); }
}
wxString DisplayCommand(const wxArrayString& args) {
    wxString result;
    for (const auto& arg : args) {
        if (!result.empty()) result += wxS(" ");
        wxString escaped = arg; escaped.Replace(wxS("\\"), wxS("\\\\")); escaped.Replace(wxS("\""), wxS("\\\""));
        result += wxS("\"") + escaped + wxS("\"");
    }
    return result;
}
// Keep incomplete UTF-8 sequences across pipe reads. Invalid bytes are
// replaced individually so malformed output cannot hide the rest of the text.
wxString DecodeUtf8(std::string& pending, const std::string& bytes, bool final) {
    pending += bytes;
    wxString result;
    size_t i = 0;
    while (i < pending.size()) {
        const auto c = static_cast<unsigned char>(pending[i]);
        unsigned code = 0; size_t count = 0;
        if (c < 0x80) { code = c; count = 1; }
        else if (c >= 0xc2 && c <= 0xdf) { code = c & 0x1f; count = 2; }
        else if (c >= 0xe0 && c <= 0xef) { code = c & 0x0f; count = 3; }
        else if (c >= 0xf0 && c <= 0xf4) { code = c & 0x07; count = 4; }
        else { result += wxUniChar(0xfffd); ++i; continue; }
        if (i + count > pending.size()) { if (!final) break; result += wxUniChar(0xfffd); ++i; continue; }
        bool valid = true;
        for (size_t j = 1; j < count; ++j) {
            const auto next = static_cast<unsigned char>(pending[i + j]);
            if ((next & 0xc0) != 0x80) { valid = false; break; }
            code = (code << 6) | (next & 0x3f);
        }
        if ((count == 3 && code < 0x800) || (count == 4 && code < 0x10000) ||
            (code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff) valid = false;
        if (!valid) { result += wxUniChar(0xfffd); ++i; continue; }
        result += wxUniChar(code); i += count;
    }
    pending.erase(0, i); return result;
}
void RemoveOldDirectoriesLater() {
    const wxString tempDirectory = wxFileName::GetTempDir();
    std::thread([tempDirectory] { RemoveStaleBuildArtifacts(tempDirectory, std::chrono::hours(24)); }).detach();
}
void RemoveLater(wxString path) {
    if (path.empty()) return;
    std::thread([path] { std::error_code error; std::filesystem::remove_all(std::filesystem::u8path(path.ToUTF8().data()), error); }).detach();
}
}

struct BuildRunManager::Impl : wxEvtHandler {
    enum class Stage { Idle, Probe, Compile, Run };
    EditorFrame* frame;
    wxNotebook* notebook;
    wxSplitterWindow* splitter;
    int outputHeight = 0;
    wxPanel* compilePanel;
    wxStyledTextCtrl* compileText;
    wxPanel* runPanel;
    wxStyledTextCtrl* runText;
    wxButton *compileStop, *runStop, *endInput, *compilerSettings, *fileSettings;
    wxStaticText *buildTruncated, *runTruncated;
    wxDialog* runWindow = nullptr;
    ChildProcess process;
    wxTimer timer;
    Stage stage = Stage::Idle;
    bool startRun = false, changed = false, inputOpen = false, editingOutput = false, hasRunOutput = false;
    int inputStart = 0, probeIndex = 0;
    wxString source, directory, executable, compiler, probeFile, outputLog;
    std::string utf8Pending[2];
    wxArrayString standards;
    struct Diagnostic { int position; int length; wxString message; };
    std::vector<Diagnostic> diagnostics;
    BuildConfig config;
    SyntaxLanguage language = SyntaxLanguage::PlainText;
    long outputLimit = 1048576, buildLimit = 1048576, exitMode = 0, runMode = 0;
    explicit Impl(EditorFrame* f) : frame(f), timer(this) {
        auto* outer = new wxBoxSizer(wxVERTICAL);
        splitter = new wxSplitterWindow(frame, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                        wxSP_LIVE_UPDATE | wxSP_NOBORDER);
        splitter->SetMinimumPaneSize(f->FromDIP(60));
        splitter->SetSashGravity(1.0);
        frame->editor_->Reparent(splitter);
        splitter->Initialize(frame->editor_);
        outputHeight = f->FromDIP(190);
        notebook = new wxNotebook(splitter, wxID_ANY, wxDefaultPosition, f->FromDIP(wxSize(640, 190)));
        compilePanel = new wxPanel(notebook);
        auto* compileLayout = new wxBoxSizer(wxVERTICAL);
        buildTruncated = new wxStaticText(compilePanel, wxID_ANY, _("Earlier output was truncated."));
        compileLayout->Add(buildTruncated, 0, wxEXPAND | wxALL, f->FromDIP(4)); buildTruncated->Hide();
        compileText = new wxStyledTextCtrl(compilePanel, wxID_ANY);
        compileText->SetReadOnly(true); compileText->SetMarginWidth(0, 0); compileText->SetWrapMode(wxSTC_WRAP_NONE);
        compileLayout->Add(compileText, 1, wxEXPAND);
        auto* compileButtons = new wxBoxSizer(wxHORIZONTAL);
        compileStop = new wxButton(compilePanel, wxID_ANY, _("Stop"));
        auto* compileClose = new wxButton(compilePanel, wxID_ANY, _("Close"));
        compilerSettings = new wxButton(compilePanel, wxID_ANY, _("Language and Build..."));
        compilerSettings->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { frame->completion_->Settings(); });
        fileSettings = new wxButton(compilePanel, wxID_ANY, _("Current File..."));
        fileSettings->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { frame->OnFileBuildSettings(); });
        compileButtons->Add(compileStop, 0, wxALL, f->FromDIP(4)); compileButtons->Add(compilerSettings, 0, wxALL, f->FromDIP(4)); compileButtons->Add(fileSettings, 0, wxALL, f->FromDIP(4)); compilerSettings->Hide(); fileSettings->Hide(); compileButtons->AddStretchSpacer(); compileButtons->Add(compileClose, 0, wxALL, f->FromDIP(4));
        compileLayout->Add(compileButtons, 0, wxEXPAND); compilePanel->SetSizer(compileLayout);
        notebook->AddPage(compilePanel, _("Build Output"));
        runPanel = new wxPanel(notebook);
        auto* runLayout = new wxBoxSizer(wxVERTICAL);
        runTruncated = new wxStaticText(runPanel, wxID_ANY, _("Earlier output was truncated."));
        runLayout->Add(runTruncated, 0, wxEXPAND | wxALL, f->FromDIP(4)); runTruncated->Hide();
        runText = new wxStyledTextCtrl(runPanel, wxID_ANY);
        runText->SetMarginWidth(0, 0); runText->SetUndoCollection(false); runText->SetWrapMode(wxSTC_WRAP_WORD);

        runLayout->Add(runText, 1, wxEXPAND);
        auto* runButtons = new wxBoxSizer(wxHORIZONTAL);
        runStop = new wxButton(runPanel, wxID_ANY, _("Stop"));
        endInput = new wxButton(runPanel, wxID_ANY, _("End Input"));
        auto* runClose = new wxButton(runPanel, wxID_ANY, _("Close"));
        runButtons->Add(runStop, 0, wxALL, f->FromDIP(4)); runButtons->Add(endInput, 0, wxALL, f->FromDIP(4));
        runButtons->AddStretchSpacer(); runButtons->Add(runClose, 0, wxALL, f->FromDIP(4));
        runLayout->Add(runButtons, 0, wxEXPAND); runPanel->SetSizer(runLayout);
        runPanel->Hide();
        notebook->SetMinSize(wxSize(-1, f->FromDIP(90)));
        notebook->Hide();
        outer->Add(splitter, 1, wxEXPAND);
        f->SetSizer(outer); f->Layout();
        splitter->Bind(wxEVT_SPLITTER_SASH_POS_CHANGED, [this](wxSplitterEvent& event) {
            if (splitter->IsSplit()) outputHeight = splitter->GetClientSize().GetHeight() - event.GetSashPosition();
            event.Skip();
        });
        splitter->Bind(wxEVT_SPLITTER_DOUBLECLICKED, [](wxSplitterEvent& event) { event.Veto(); });
        compileText->Bind(wxEVT_LEFT_UP, [this](wxMouseEvent& event) {
            event.Skip();
            if (changed || source != frame->filePath_) return;
            const int position = compileText->PositionFromPoint(event.GetPosition());
            if (position < 0) return;
            int line = 0, column = 0; bool warning = false; wxString message;
            if (!ParseDiagnostic(compileText->GetLine(compileText->LineFromPosition(position)), line, column, warning, message)) return;
            auto* editor = frame->editor_;
            const int target = editor->FindColumn(line - 1, column - 1);
            editor->GotoPos(target); editor->EnsureCaretVisible(); editor->SetFocus();
        });
        frame->editor_->SetMouseDwellTime(600);
        frame->editor_->Bind(wxEVT_STC_DWELLSTART, &Impl::OnDwellStart, this);
        frame->editor_->Bind(wxEVT_STC_DWELLEND, &Impl::OnDwellEnd, this);
        compileStop->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Stop(); });
        runStop->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Stop(); });
        endInput->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndInput(); });
        compileClose->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { HideOutput(); });
        runClose->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (stage == Stage::Run) Stop(); HideRun(); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Tick(); }, timer.GetId());
        runText->Bind(wxEVT_STC_UPDATEUI, [this](wxStyledTextEvent& event) { UpdateEditable(); event.Skip(); });
        runText->Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& event) { Key(event); });
        timer.Start(25);
        RemoveOldDirectoriesLater(); ApplyAppearance(); EnableButtons();
    }
    ~Impl() override {
        frame->editor_->Unbind(wxEVT_STC_DWELLSTART, &Impl::OnDwellStart, this);
        frame->editor_->Unbind(wxEVT_STC_DWELLEND, &Impl::OnDwellEnd, this);
        timer.Stop(); process.Stop(); RemoveLater(directory);
    }
    void OnDwellStart(wxStyledTextEvent& event) {
        if (changed) return;
        for (const auto& d : diagnostics) if (event.GetPosition() >= d.position && event.GetPosition() < d.position + d.length) {
            frame->editor_->CallTipShow(d.position, d.message); break;
        }
    }
    void OnDwellEnd(wxStyledTextEvent&) { if (frame->editor_->CallTipActive()) frame->editor_->CallTipCancel(); }
    void ApplyAppearance() {
        const auto background = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
        const auto foreground = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
        const bool dark = background.Red() + background.Green() + background.Blue() < 384;
        for (auto* control : {compileText, runText}) {
            control->StyleSetFont(wxSTC_STYLE_DEFAULT, frame->editorFont_);
            control->StyleSetBackground(wxSTC_STYLE_DEFAULT, background);
            control->StyleSetForeground(wxSTC_STYLE_DEFAULT, foreground);
            control->StyleClearAll(); control->SetCaretForeground(foreground);
            control->SetSelBackground(true, wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT));
            control->SetSelForeground(true, wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHTTEXT));
            control->StyleSetForeground(1, dark ? wxColour(255, 125, 125) : wxColour(170, 20, 20));
        }
    }
    void EnableButtons() {
        compileStop->Enable(stage == Stage::Probe || stage == Stage::Compile);
        runStop->Enable(stage == Stage::Run); endInput->Enable(stage == Stage::Run && inputOpen);
        UpdateEditable();
    }
    void UpdateEditable() {
        if (editingOutput) return;
        runText->SetReadOnly(!inputOpen || runText->GetSelectionStart() < inputStart);
    }
    void ShowOutput() {
        if (!splitter->IsSplit()) {
            notebook->Show();
            splitter->SplitHorizontally(frame->editor_, notebook, -outputHeight);
        }
    }
    void HideOutput() {
        if (splitter->IsSplit()) {
            outputHeight = splitter->GetClientSize().GetHeight() - splitter->GetSashPosition();
            splitter->Unsplit(notebook);
        }
    }
    void ShowBuild() {
        if (notebook->FindPage(compilePanel) == wxNOT_FOUND) notebook->InsertPage(0, compilePanel, _("Build Output"));
        ShowOutput(); notebook->SetSelection(notebook->FindPage(compilePanel));
    }
    void HideRun() {
        if (runWindow && runPanel->GetParent() == runWindow) { runWindow->Hide(); return; }
        int index = notebook->FindPage(runPanel);
        if (index != wxNOT_FOUND) { notebook->RemovePage(index); runPanel->Hide(); }
        if (notebook->GetPageCount() == 0 || !compilePanel->IsShown()) HideOutput();
    }
    void ShowRun() {
        EDITOR_CONFIG(settings); settings.Read(wxS("/Run/Mode"), &runMode, 0L);
        if (runMode == 1) {
            int index = notebook->FindPage(runPanel);
            if (index != wxNOT_FOUND) notebook->RemovePage(index);
            if (!runWindow) {
                runWindow = new wxDialog(frame, wxID_ANY, _("Run Output"), wxDefaultPosition, frame->FromDIP(wxSize(750, 450)), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
                runWindow->SetSizer(new wxBoxSizer(wxVERTICAL));
                runWindow->Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event) { runWindow->Hide(); if (stage == Stage::Run) Stop(); event.Veto(); });
            }
            if (runPanel->GetParent() != runWindow) { runPanel->Reparent(runWindow); runWindow->GetSizer()->Add(runPanel, 1, wxEXPAND); }
            runPanel->Show(); runWindow->Show(); runWindow->Raise(); runWindow->Layout();
        } else {
            if (runWindow && runPanel->GetParent() == runWindow) { runWindow->GetSizer()->Detach(runPanel); runPanel->Reparent(notebook); runWindow->Hide(); }
            if (notebook->FindPage(runPanel) == wxNOT_FOUND) notebook->AddPage(runPanel, _("Run"));
            runPanel->Show(); ShowOutput(); notebook->SetSelection(notebook->FindPage(runPanel));
        }
    }
    void Append(wxStyledTextCtrl* control, const wxString& text, bool error = false) {
        if (text.empty()) return;
        const bool isRun = control == runText;
        editingOutput = true; control->SetReadOnly(false);
        int selectionStart = control->GetSelectionStart(), selectionEnd = control->GetSelectionEnd();
        const int position = isRun ? inputStart : control->GetTextLength();
        control->InsertText(position, text);
        const int length = static_cast<int>(text.utf8_str().length());
        if (isRun) {
            control->StartStyling(position); control->SetStyling(length, error ? 1 : 0);
            inputStart += length;
            if (selectionStart >= position) selectionStart += length;
            if (selectionEnd >= position) selectionEnd += length;
        }
        const long limit = isRun ? outputLimit : buildLimit;
        int excess = control->GetTextLength() - static_cast<int>(limit);
        if (excess > 0) {
            (isRun ? runTruncated : buildTruncated)->Show();
            (isRun ? runPanel : compilePanel)->Layout();
            if (isRun) excess = std::min(excess, inputStart);
            while (excess < control->GetTextLength() && (control->GetCharAt(excess) & 0xc0) == 0x80) ++excess;
            control->DeleteRange(0, excess);
            if (isRun) { inputStart -= excess; selectionStart = std::max(0, selectionStart - excess); selectionEnd = std::max(0, selectionEnd - excess); }
        }
        if (isRun) {
            // Restoring the selection on a hidden window makes GTK map the
            // separate run window again right after it was closed.
            if (control->IsShownOnScreen()) control->SetSelection(selectionStart, selectionEnd);
        } else control->GotoPos(control->GetTextLength());
        editingOutput = false;
        if (isRun) UpdateEditable(); else control->SetReadOnly(true);
    }
    void ClearRun() {
        editingOutput = true; runText->SetReadOnly(false); runText->ClearAll(); inputStart = 0; editingOutput = false; runTruncated->Hide(); runPanel->Layout(); UpdateEditable();
    }
    void Key(wxKeyEvent& event) {
        if (stage != Stage::Run || !inputOpen) { event.Skip(); return; }
#ifdef __WXMSW__
        const int eof = 'Z';
#else
        const int eof = 'D';
#endif
        if (event.ControlDown() && !event.AltDown() && event.GetKeyCode() == eof) { EndInput(); return; }
        if (event.GetKeyCode() == WXK_BACK && runText->GetSelectionStart() == runText->GetSelectionEnd()) {
            const int caret = runText->GetCurrentPos();
            if (caret <= inputStart || (event.ControlDown() && runText->WordStartPosition(caret, true) < inputStart)) return;
        }
        if (!event.ControlDown() && !event.AltDown() && (event.GetKeyCode() == WXK_RETURN || event.GetKeyCode() == WXK_NUMPAD_ENTER)) {
            const wxString line = runText->GetTextRange(inputStart, runText->GetTextLength());
            const wxString input = line + wxS("\n");
            const auto bytes = input.utf8_str();
            if (process.Send(std::string(bytes.data(), bytes.length()))) { inputStart = runText->GetTextLength(); Append(runText, wxS("\n")); inputStart = runText->GetTextLength(); runText->GotoPos(inputStart); }
            return;
        }
        event.Skip();
    }
    void EndInput() {
        if (!inputOpen) return;
        editingOutput = true; runText->SetReadOnly(false); runText->DeleteRange(inputStart, runText->GetTextLength() - inputStart); editingOutput = false;
        inputOpen = false; process.EndInput(); EnableButtons();
    }
    void Stop() {
        const bool running = stage == Stage::Run;
        process.Stop(); stage = Stage::Idle; inputOpen = false;
        if (running) Append(runText, wxS("\n") + _("Program stopped.") + wxS("\n"));
        else Append(compileText, wxS("\n") + _("Build stopped.") + wxS("\n"));
        RemoveLater(directory); directory.clear(); EnableButtons();
    }
    bool ParseDiagnostic(const wxString& text, int& line, int& column, bool& warning, wxString& message) const {
        wxRegEx pattern(wxS("^(.+):([0-9]+):([0-9]+):[[:space:]]*(fatal error|error|warning):[[:space:]]*(.*)$"));
        if (!pattern.IsValid() || !pattern.Matches(text)) return false;
        wxFileName reported(pattern.GetMatch(text, 1));
        if (!reported.IsAbsolute()) reported.MakeAbsolute(wxFileName(source).GetPath());
        wxFileName original(source); original.MakeAbsolute();
        if (!reported.SameAs(original)) return false;
        long l = 0, c = 0;
        if (!pattern.GetMatch(text, 2).ToLong(&l) || !pattern.GetMatch(text, 3).ToLong(&c) || l < 1 || c < 1 || l > frame->editor_->GetLineCount()) return false;
        line = static_cast<int>(l); column = static_cast<int>(c);
        warning = pattern.GetMatch(text, 4) == wxS("warning"); message = pattern.GetMatch(text, 5); return true;
    }
    void ApplyDiagnostics() {
        if (changed || source != frame->filePath_) return;
        diagnostics.clear();
        auto* editor = frame->editor_;
        editor->IndicatorSetStyle(8, wxSTC_INDIC_SQUIGGLE); editor->IndicatorSetForeground(8, wxColour(230, 70, 70));
        editor->IndicatorSetStyle(9, wxSTC_INDIC_SQUIGGLE); editor->IndicatorSetForeground(9, wxColour(220, 175, 30));
        wxStringTokenizer lines(outputLog, wxS("\r\n"), wxTOKEN_STRTOK);
        while (lines.HasMoreTokens()) {
            int line = 0, column = 0; bool warning = false; wxString message;
            if (!ParseDiagnostic(lines.GetNextToken(), line, column, warning, message)) continue;
            const int position = editor->FindColumn(line - 1, column - 1);
            const int lineEnd = editor->GetLineEndPosition(line - 1);
            const int start = position < lineEnd ? position : std::max(editor->PositionFromLine(line - 1), lineEnd - 1);
            const int end = std::min(lineEnd, std::max(start + 1, editor->WordEndPosition(start, true)));
            if (end <= start) continue;
            editor->SetIndicatorCurrent(warning ? 9 : 8); editor->IndicatorFillRange(start, end - start);
            diagnostics.push_back({start, end - start, message});
        }
    }
    void Start(bool run) {
        if (frame->syntaxLanguage_ != SyntaxLanguage::C && frame->syntaxLanguage_ != SyntaxLanguage::Cpp) return;
        if (!frame->SaveCurrentFile()) return;
        if (stage != Stage::Idle) Stop();
        process.Stop(); RemoveLater(directory); directory.clear();
        inputOpen = false; hasRunOutput = false; ClearRun(); HideRun();
        compileText->SetReadOnly(false); compileText->ClearAll(); compileText->SetReadOnly(true); buildTruncated->Hide(); compilerSettings->Hide(); fileSettings->Hide(); compilePanel->Layout();
        frame->editor_->SetIndicatorCurrent(8); frame->editor_->IndicatorClearRange(0, frame->editor_->GetTextLength());
        frame->editor_->SetIndicatorCurrent(9); frame->editor_->IndicatorClearRange(0, frame->editor_->GetTextLength());
        source = frame->filePath_; language = frame->syntaxLanguage_; config = BuildConfigStore::Effective(source, language);
        startRun = run; changed = false; outputLog.clear(); diagnostics.clear(); utf8Pending[0].clear(); utf8Pending[1].clear();
        EDITOR_CONFIG(settings); settings.Read(wxS("/Run/Mode"), &runMode, 0L); settings.Read(wxS("/Run/ExitMode"), &exitMode, 0L);
        settings.Read(wxS("/Run/OutputLimit"), &outputLimit, 1048576L); settings.Read(wxS("/Run/BuildLimit"), &buildLimit, 1048576L);
        outputLimit = wxClip(outputLimit, 65536L, 104857600L); buildLimit = wxClip(buildLimit, 65536L, 104857600L);
        compiler = FindExecutable(config.compiler);
        if (config.compiler.empty()) {
            compiler = FindExecutable(language == SyntaxLanguage::C ? wxS("gcc") : wxS("g++"));
            if (compiler.empty()) compiler = FindExecutable(language == SyntaxLanguage::C ? wxS("clang") : wxS("clang++"));
        }
        ShowBuild();
        if (compiler.empty()) { Append(compileText, _("Compiler unavailable. Check Language and Build Settings.") + wxS("\n")); compilerSettings->Show(); fileSettings->Show(); compilePanel->Layout(); EnableButtons(); return; }
        directory = CreateEditorTempPath(wxS("ase-build-"));
        if (directory.empty()) { Append(compileText, _("Could not create a temporary directory.") + wxS("\n")); return; }
        wxRemoveFile(directory);
        if (!wxFileName::Mkdir(directory, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) { Append(compileText, _("Could not create a temporary directory.") + wxS("\n")); directory.clear(); return; }
        {
            wxFile owner(wxFileName(directory, wxS(".ase-owner")).GetFullPath(), wxFile::write);
            if (owner.IsOpened()) owner.Write(wxString::Format(wxS("another-simple-editor %ld\n"), wxGetProcessId()));
        }
#ifdef __WXMSW__
        executable = wxFileName(directory, wxS("program.exe")).GetFullPath();
#else
        executable = wxFileName(directory, wxS("program")).GetFullPath();
#endif
        if (config.standard.empty()) {
            standards.Clear();
            // Probe finalized standards only; experimental names (c2x, c++2c, ...) stay
            // available for manual selection in the settings dialog.
            if (language == SyntaxLanguage::C) for (const auto* v : {"c23", "c17", "c11", "c99", "c90"}) standards.Add(wxString::FromUTF8(v));
            else for (const auto* v : {"c++26", "c++23", "c++20", "c++17", "c++14", "c++11", "c++98"}) standards.Add(wxString::FromUTF8(v));
            probeFile = wxFileName(directory, language == SyntaxLanguage::C ? wxS("probe.c") : wxS("probe.cpp")).GetFullPath();
            wxFile file(probeFile, wxFile::write); if (file.IsOpened()) { file.Close(); probeIndex = 0; Probe(); return; }
        }
        Compile();
    }
    void Probe() {
        if (probeIndex >= static_cast<int>(standards.size())) { Compile(); return; }
        wxArrayString args; args.Add(compiler); args.Add(wxS("-std=") + standards[probeIndex]); args.Add(wxS("-fsyntax-only")); args.Add(probeFile);
        stage = Stage::Probe; EnableButtons();
        if (!process.Start(args, wxFileName(source).GetPath())) { stage = Stage::Idle; Append(compileText, _("Could not start compiler.") + wxS("\n")); RemoveLater(directory); directory.clear(); EnableButtons(); }
        else process.EndInput();
    }
    void Compile() {
        wxArrayString args; args.Add(compiler); args.Add(wxS("-x")); args.Add(language == SyntaxLanguage::C ? wxS("c") : wxS("c++"));
        if (!config.standard.empty()) args.Add(wxS("-std=") + config.standard);
        AddLines(args, config.flags); args.Add(source); args.Add(wxS("-o")); args.Add(executable);
        Append(compileText, DisplayCommand(args) + wxS("\n\n"));
        stage = Stage::Compile; EnableButtons();
        if (!process.Start(args, wxFileName(source).GetPath())) { stage = Stage::Idle; Append(compileText, _("Could not start compiler.") + wxS("\n")); RemoveLater(directory); directory.clear(); EnableButtons(); }
        else process.EndInput();
    }
    void Launch() {
        wxArrayString args; args.Add(executable); AddLines(args, config.arguments);
        const wxString cwd = config.workingDirectory.empty() ? wxFileName(source).GetPath() : config.workingDirectory;
        stage = Stage::Run;
        if (!process.Start(args, cwd)) { stage = Stage::Idle; Append(compileText, _("Could not start program. Check the working directory.") + wxS("\n")); RemoveLater(directory); directory.clear(); EnableButtons(); return; }
        inputOpen = true; hasRunOutput = true; ShowRun(); EnableButtons(); runText->SetFocus();
    }
    void Tick() {
        if (stage == Stage::Idle) return;
        const auto data = process.Poll();
        for (const auto& chunk : data) {
            if (stage == Stage::Probe) continue;
            wxString text = DecodeUtf8(utf8Pending[chunk.error ? 1 : 0], chunk.bytes, false);
            if (stage == Stage::Compile) { Append(compileText, text, chunk.error); outputLog += text; if (outputLog.length() > static_cast<size_t>(buildLimit)) outputLog = outputLog.Right(buildLimit); }
            else Append(runText, text, chunk.error);
        }
        if (!process.Finished() || !data.empty()) return;
        const int exitCode = process.ExitCode(); const Stage completed = stage;
        if (stage == Stage::Compile || stage == Stage::Run) {
            for (int i = 0; i < 2; ++i) {
                const auto tail = DecodeUtf8(utf8Pending[i], {}, true);
                if (stage == Stage::Compile) { Append(compileText, tail, i == 1); outputLog += tail; }
                else Append(runText, tail, i == 1);
            }
        }
        process.Stop();
        if (completed == Stage::Probe) {
            if (exitCode == 0) { config.standard = standards[probeIndex]; Compile(); }
            else { ++probeIndex; Probe(); }
        } else if (completed == Stage::Compile) {
            stage = Stage::Idle;
            ApplyDiagnostics();
            Append(compileText, wxString::Format(_("\nBuild finished with exit code %d.\n"), exitCode));
            if (exitCode == 0 && startRun) Launch();
            else { RemoveLater(directory); directory.clear(); EnableButtons(); }
        } else {
            stage = Stage::Idle; inputOpen = false;
            if (exitMode == 1 || (exitMode == 0 && exitCode != 0)) Append(runText, wxString::Format(_("\nProgram exited with code %d.\n"), exitCode));
            RemoveLater(directory); directory.clear(); EnableButtons();
        }
    }
};
BuildRunManager::BuildRunManager(EditorFrame* frame) : impl_(std::make_unique<Impl>(frame)) {}
BuildRunManager::~BuildRunManager() = default;
void BuildRunManager::Start(bool run) { impl_->Start(run); }
void BuildRunManager::ShowOutputs() {
    impl_->ShowBuild();
    if (impl_->hasRunOutput) impl_->ShowRun();
}
void BuildRunManager::Modified(const wxStyledTextEvent& event) {
    if (event.GetModificationType() & (wxSTC_MOD_INSERTTEXT | wxSTC_MOD_DELETETEXT)) {
        impl_->changed = true; impl_->diagnostics.clear();
        auto* editor = impl_->frame->editor_;
        editor->SetIndicatorCurrent(8); editor->IndicatorClearRange(0, editor->GetTextLength());
        editor->SetIndicatorCurrent(9); editor->IndicatorClearRange(0, editor->GetTextLength());
    }
}
void BuildRunManager::DocumentChanged() { impl_->changed = true; impl_->diagnostics.clear(); }

void BuildRunManager::ApplyAppearance() { impl_->ApplyAppearance(); }
