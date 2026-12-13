#include "editor_frame.h"
#include "build_run.h"
#include "build_config.h"

#include <wx/file.h>
#include <wx/filedlg.h>
#include <wx/filename.h>

bool EditorFrame::ConfirmSaveChanges() {
    if (!editor_->GetModify()) {
        return true;
    }

    const int answer = wxMessageBox(
        _("This document has unsaved changes. Save them first?"),
        _("Unsaved Changes"), wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
    if (answer == wxCANCEL || answer == wxID_CANCEL) {
        return false;
    }
    if (answer == wxYES || answer == wxID_YES) {
        return SaveCurrentFile();
    }
    return true;
}

bool EditorFrame::OpenPath(const wxString& path) {
    loading_ = true;
    const bool loaded = editor_->LoadFile(path);
    loading_ = false;
    if (!loaded) {
        return false;
    }

    BuildConfigStore::ClearUntitled();
    filePath_ = path;
    if (buildRun_) buildRun_->DocumentChanged();
    manualLanguageSelection_ = false;
    UpdateSyntaxLanguage(filePath_);
    editor_->EmptyUndoBuffer();
    editor_->SetSavePoint();
    editor_->SetInsertionPoint(0);
    UpdateLineNumberWidth();
    UpdateTitle();
    return true;
}

void EditorFrame::OnOpen(wxCommandEvent&) {
    if (!ConfirmSaveChanges()) {
        return;
    }

    wxFileDialog dialog(this, _("Open Text File"), wxEmptyString,
                        wxEmptyString, _("All files (*.*)|*.*"),
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() != wxID_OK) {
        return;
    }

    if (!OpenPath(dialog.GetPath())) {
        wxMessageBox(_("Could not read the selected file."), _("Open Failed"),
                     wxOK | wxICON_ERROR, this);
    }
}

void EditorFrame::OnSave(wxCommandEvent&) { SaveCurrentFile(); }

void EditorFrame::OnSaveAs(wxCommandEvent&) { SaveFileAs(); }

bool EditorFrame::SaveCurrentFile() {
    if (filePath_.empty()) {
        return SaveFileAs();
    }
    return WriteFile(filePath_);
}

bool EditorFrame::SaveFileAs() {
    wxFileDialog dialog(this, _("Save As"), wxEmptyString, wxEmptyString,
                        _("Text files (*.txt)|*.txt|All files (*.*)|*.*"),
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) {
        return false;
    }
    wxString path = dialog.GetPath();
    if (dialog.GetFilterIndex() == 0 && !wxFileName(path).HasExt()) {
        path += wxS(".txt");
        if (wxFileName::FileExists(path) &&
            wxMessageBox(wxString::Format(_("The file %s already exists. Replace it?"),
                                          wxFileName(path).GetFullName()),
                         _("Confirm Overwrite"),
                         wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) != wxYES) {
            return false;
        }
    }
    return WriteFile(path);
}

bool EditorFrame::WriteFile(const wxString& path) {
    const wxScopedCharBuffer utf8 = editor_->GetText().utf8_str();
    wxFile file(path, wxFile::write);
    const bool ok = file.IsOpened() &&
                    (utf8.length() == 0 || file.Write(utf8.data(), utf8.length()) == utf8.length()) &&
                    file.Close();
    if (!ok) {
        wxMessageBox(_("Could not save to the selected location.") +
                         wxString::Format(wxS("\n%s"), wxSysErrorMsg()),
                     _("Save Failed"), wxOK | wxICON_ERROR, this);
        return false;
    }

    BuildConfigStore::Copy(filePath_, path);
    filePath_ = path;
    UpdateSyntaxLanguage(filePath_);
    editor_->SetSavePoint();
    UpdateTitle();
    return true;
}
