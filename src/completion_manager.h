#pragma once

#include "lsp_session.h"
#include "textmate_highlighter.h"
#include <wx/stc/stc.h>
#include <wx/timer.h>
#include <wx/filename.h>
#include <wx/process.h>

class EditorFrame;
class CompletionPopup;

class CompilerProbe final : public wxProcess {
public:
    void OnTerminate(int, int code) override {
        exitCode = code; done = true;
        if (deleteWhenTerminated_) delete this;
    }
    void Retire() {
        Detach();
        if (done) delete this;
        else deleteWhenTerminated_ = true;
    }
    bool done = false;
    int exitCode = -1;
private:
    bool deleteWhenTerminated_ = false;
};

class CompletionManager final : public wxEvtHandler {
public:
    CompletionManager(EditorFrame* frame, wxStyledTextCtrl* editor);
    ~CompletionManager() override;
    void SetDocument(SyntaxLanguage language, const wxString& path);
    void Modified(const wxStyledTextEvent& event);
    void CursorMoved();
    bool KeyDown(wxKeyEvent& event);
    bool Character(wxKeyEvent& event);
    void Settings();
    void UpdateStatus();
private:
    void Start();
    void Stop();
    void StartProbe();
    void LaunchClangd();
    void QueueCompletion();
    void Request(bool manual);
    void Show(std::vector<lsp::CompletionItem> items, int caret, int prefixStart);
    void RefreshVisible(int caret, int prefixStart);
    void Accept(int index);
    void ClosePopup();
    void OnTimer(wxTimerEvent&);
    void OnFrameActivate(wxActivateEvent&);
    void OnEditorFocusLost(wxFocusEvent&);
    void Load();
    void Save();
    wxString CompilerPath() const;
    wxString FindExecutable(const wxString& name) const;
    std::string Configuration(const wxString& filename, const wxString& compiler) const;
    std::string CurrentText() const;
    bool SupportsService() const;
    void SetStatus(const wxString& status);

    EditorFrame* frame_;
    wxStyledTextCtrl* editor_;
    wxTimer timer_;
    lsp::Session session_;
    std::unique_ptr<CompletionPopup> popup_;
    SyntaxLanguage language_ = SyntaxLanguage::PlainText;
    wxString path_, temporaryDirectory_, clangd_, compilerC_, compilerCpp_, standardC_, standardCpp_;
    wxString flagsC_, flagsCpp_;
    wxString resolvedStandard_, probeFile_, activeFilename_, activeCompiler_, activeClangd_;
    wxArrayString probeStandards_;
    size_t probeIndex_ = 0;
    long probePid_ = 0;
    std::unique_ptr<CompilerProbe> probe_;
    int mode_ = 0;
    bool addIncludes_ = true, changing_ = false, resultsStale_ = false;
    bool compilerMissing_ = false, requestedDuringStartup_ = false;
    bool completionQueued_ = false, completionDispatchPending_ = false;
    int retryCount_ = 0, requestCaret_ = -1, prefixStart_ = -1, dismissedStart_ = -1;
    std::vector<lsp::CompletionItem> items_, cachedItems_;
    std::string pendingKey_;
    std::vector<wxString> labels_;
    std::vector<std::pair<int, int>> placeholders_;
    std::size_t placeholderIndex_ = 0;
};
