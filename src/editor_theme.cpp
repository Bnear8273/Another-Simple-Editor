#include "editor_theme.h"

#include <wx/intl.h>
#include <wx/settings.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

const std::vector<EditorTheme>& AvailableEditorThemes() {
    static const std::vector<EditorTheme> themes = {
        {wxS("system"), _("Follow system"), wxEmptyString, false},
        {wxS("2026-dark"), _("VS Code 2026 Dark"), wxS("2026-dark-combined.json"), true},
        {wxS("2026-light"), _("VS Code 2026 Light"), wxS("light_modern-combined.json"), false}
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

bool IsSystemDarkMode() {
#ifdef __WXMSW__
    // Classic Win32 applications always report a light SYS_COLOUR_WINDOW, so
    // read the personalization setting directly.
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_READ, &key) == ERROR_SUCCESS) {
        DWORD lightTheme = 1;
        DWORD size = sizeof(lightTheme);
        const LONG status = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, nullptr,
                                             reinterpret_cast<LPBYTE>(&lightTheme), &size);
        RegCloseKey(key);
        if (status == ERROR_SUCCESS) return lightTheme == 0;
    }
#endif
    const wxColour background = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOW);
    return background.Red() + background.Green() + background.Blue() < 384;
}