#pragma once

#include <memory>
#include <wx/event.h>
#include <wx/string.h>

class wxStyledTextCtrl;
class wxStyledTextEvent;

enum class SyntaxLanguage { PlainText, C, Cpp, Rust };
enum class TokenContext { Unknown, Code, Comment, String };

// Owns the TextMate syntax layer. A future semantic layer can consume the same
// document independently and combine its token ranges with these styles.
class TextMateHighlighter {
public:
    explicit TextMateHighlighter(wxStyledTextCtrl* editor);
    ~TextMateHighlighter();

    static void Preload(const wxString& themeFile);
    static bool IsThemeReady(const wxString& themeFile);
    static bool IsThemeFailed(const wxString& themeFile);
    bool SetLanguage(SyntaxLanguage language, const wxString& themeFile, bool dark);
    void InvalidateFrom(int position);
    void StyleNeeded(wxStyledTextEvent& event);
    TokenContext ContextAt(int position);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
