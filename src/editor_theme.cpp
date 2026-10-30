#include "editor_theme.h"

#include <wx/intl.h>

const std::vector<EditorTheme>& AvailableEditorThemes() {
    static const std::vector<EditorTheme> themes = {
        {wxS("system"), _("Follow system"), wxEmptyString, false},
        {wxS("2026-dark"), wxS("VS Code 2026 Dark"), wxS("2026-dark-combined.json"), true},
        {wxS("2026-light"), wxS("VS Code 2026 Light"), wxS("light_modern-combined.json"), false}
    };
    return themes;
}

const EditorTheme& ResolveEditorTheme(const wxString& id, bool systemDark) {
    const auto& themes = AvailableEditorThemes();
    for (const auto& theme : themes) {
        if (theme.id == id && theme.id != wxS("system")) return theme;
    }
    // The system choice resolves to one of the registered themes. Keep that
    // mapping here so adding themes does not spread appearance logic around.
    return themes[systemDark ? 1 : 2];
}
