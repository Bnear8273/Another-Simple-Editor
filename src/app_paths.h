#pragma once

#include <wx/filename.h>
#include <wx/log.h>
#include <wx/stdpaths.h>
#include <wx/string.h>
#include <wx/utils.h>

// Creates a unique path for a temporary file or directory that the caller will
// create itself.
//
// The system temporary directory is used first. When it is not writable (for
// example when the editor runs inside a restricted sandbox) a "tmp" directory
// next to the executable is used instead, so that completion and build features
// keep working without raising a modal error dialog.
inline wxString CreateEditorTempPath(const wxString& prefix) {
    wxString path;
    {
        wxLogNull silent;
        path = wxFileName::CreateTempFileName(prefix);
    }
    if (!path.empty()) return path;

    const wxString executableDir =
        wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath();
    const wxString fallbackDir = executableDir + wxS("/tmp");
    if (!wxFileName::DirExists(fallbackDir) &&
        !wxFileName::Mkdir(fallbackDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL)) {
        return {};
    }
    for (int attempt = 0; attempt < 1000; ++attempt) {
        const wxString candidate =
            wxString::Format(wxS("%s/%s%lu-%d"), fallbackDir, prefix,
                             static_cast<unsigned long>(wxGetProcessId()), attempt);
        if (!wxFileName::Exists(candidate)) return candidate;
    }
    return {};
}
