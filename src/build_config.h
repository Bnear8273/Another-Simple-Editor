#pragma once
#include "textmate_highlighter.h"
#include <wx/string.h>
#include <optional>
struct BuildConfig { wxString compiler, standard, flags, arguments, workingDirectory; };
struct FileBuildConfig { std::optional<wxString> compiler, standard, flags, arguments, workingDirectory; };
class BuildConfigStore {
public:
    static BuildConfig Global(SyntaxLanguage language);
    static FileBuildConfig File(const wxString& path, SyntaxLanguage language);
    static BuildConfig Effective(const wxString& path, SyntaxLanguage language);
    static void SetFile(const wxString& path, SyntaxLanguage language, const FileBuildConfig& settings);
    static void Copy(const wxString& from, const wxString& to);
    static void ClearUntitled();
};
