#pragma once

#include <wx/string.h>
#include <vector>

// A theme is a registered TextMate theme plus the editor surface colors that
// wxStyledTextCtrl does not obtain from TextMate. Add future themes here.
struct EditorTheme {
    wxString id;
    wxString label;
    wxString textMateFile;
    bool dark;
};

const std::vector<EditorTheme>& AvailableEditorThemes();

// True when the desktop is using its dark appearance.
bool IsSystemDarkMode();
const EditorTheme& ResolveEditorTheme(const wxString& id, bool systemDark);
