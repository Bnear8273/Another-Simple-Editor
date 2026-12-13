#pragma once

#include <wx/wx.h>
#include <wx/fdrepdlg.h>
#include <wx/stc/stc.h>
#include <wx/timer.h>
#include <memory>
#include "textmate_highlighter.h"

class CompletionManager;
class BuildRunManager;

class EditorFrame final : public wxFrame {
public:
    EditorFrame();
    ~EditorFrame() override;

    // Opens a file chosen outside the frame (command line, tests).
    bool OpenPath(const wxString& path);
    void SetLanguageServiceStatus(const wxString& status);

private:
    friend class BuildRunManager;
    friend class BuildRunTest;
    wxStyledTextCtrl* editor_ = nullptr;
    std::unique_ptr<TextMateHighlighter> highlighter_;
    std::unique_ptr<CompletionManager> completion_;
    std::unique_ptr<BuildRunManager> buildRun_;
    wxTimer syntaxWarmupTimer_;
    int syntaxWarmupAttempts_ = 0;
    wxFont editorFont_;
    wxArrayString fontFamilies_;
    wxArrayString pixelFontFamilies_;
    wxString themeId_ = wxS("system");
    int extraLineSpacing_ = 0;
    int tabWidth_ = 4;
    bool autoClosePairs_ = true;
    bool pixelFontRendering_ = false;
    wxString languageServiceStatus_;
    int cursorStatusWidth_ = 0;
    wxString filePath_;
    bool loading_ = false;
    bool previousEditWasWhitespace_ = false;
    int wheelZoomRemainder_ = 0;
    wxFindReplaceData findData_;
    wxFindReplaceDialog* findDialog_ = nullptr;
    wxStaticText* documentStatusLabel_ = nullptr;
    wxChoice* languageChoice_ = nullptr;
    SyntaxLanguage syntaxLanguage_ = SyntaxLanguage::PlainText;
    bool manualLanguageSelection_ = false;

    void ApplySystemAppearance();
    void UpdateSyntaxLanguage(const wxString& path);
    void ApplySyntaxHighlighting();
    void OnSyntaxWarmupTimer(wxTimerEvent& event);
    void LoadEditorSettings();
    void SaveEditorSettings();
    int EffectiveFontSize() const;
    void SetEffectiveFontSize(int pointSize);
    static wxChar ClosingCharacter(wxChar opening);
    static bool IsMatchingPair(wxChar opening, wxChar closing);
    static bool IsClosingCharacter(wxChar character);
    wxString IndentationBefore(int position) const;
    wxString LineEnding() const;
    bool InsertIndentedNewline();
    bool InsertBraceNewline();
    void OnEditorKeyDown(wxKeyEvent& event);
    void OnEditorChar(wxKeyEvent& event);
    void OnEditorMouseWheel(wxMouseEvent& event);
#ifdef __WXGTK__
    void ApplyPixelFontRendering();
#endif
    void OnSavePointChanged(wxStyledTextEvent& event);
    void OnEditorModified(wxStyledTextEvent& event);
    void UpdateLineNumberWidth();
    void UpdateCursorPosition();
    void UpdateTitle();
    bool ConfirmSaveChanges();
    void OnOpen(wxCommandEvent& event);
    void OnSave(wxCommandEvent& event);
    void OnSaveAs(wxCommandEvent& event);
    void OnUndo(wxCommandEvent& event);
    void OnRedo(wxCommandEvent& event);
    void OnUpdateUndo(wxUpdateUIEvent& event);
    void OnUpdateRedo(wxUpdateUIEvent& event);
    void OnFind(wxCommandEvent& event);
    void OnEditorSettings(wxCommandEvent& event);
    void OnFileBuildSettings();
    void OnLanguageChoice(wxCommandEvent& event);
    void SetSyntaxLanguage(SyntaxLanguage language, bool manual);
    void UpdateLanguageChoice();
    void UpdateStatusBarWidths();
    void UpdateLanguageChoicePosition();
    void UpdateDocumentStatusPosition();
    void OnFindDialogSearch(wxFindDialogEvent& event);
    void OnFindDialogClose(wxFindDialogEvent& event);
    void FindText(bool forward, int flags = -1);
    bool SaveCurrentFile();
    bool SaveFileAs();
    bool WriteFile(const wxString& path);
    void OnClose(wxCloseEvent& event);
};
