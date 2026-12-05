#include "editor_frame.h"
#include "build_config.h"
#include "completion_manager.h"
#include <wx/notebook.h>
#include <wx/scrolwin.h>
#include <wx/statline.h>

namespace {
struct Field {
    wxCheckBox* overrideValue;
    wxWindow* control;
    std::optional<wxString> original;
};
struct Page {
    Field compiler, standard, flags, arguments, workingDirectory;
};
}
void EditorFrame::OnFileBuildSettings() {
    wxDialog dialog(this, wxID_ANY, _("Current File Settings"), wxDefaultPosition, FromDIP(wxSize(650, 540)), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* outer = new wxBoxSizer(wxVERTICAL);
    auto* book = new wxNotebook(&dialog, wxID_ANY);
    auto createPage = [&](SyntaxLanguage language, const wxString& title) {
        const auto global = BuildConfigStore::Global(language);
        const auto settings = BuildConfigStore::File(filePath_, language);
        auto* panel = new wxScrolledWindow(book, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxTAB_TRAVERSAL);
        panel->SetScrollRate(0, FromDIP(12));
        auto* layout = new wxBoxSizer(wxVERTICAL);
        auto add = [&](const wxString& title, const std::optional<wxString>& current, const wxString& inherited, bool multiline, bool standard, bool automatic = false, bool directory = false) {
            wxString display = inherited.empty() ? (automatic ? _("Automatic") : _("None")) : inherited;
            display.Replace(wxS("\r"), wxS(" ")); display.Replace(wxS("\n"), wxS(" "));
            if (display.length() > 60) display = display.Left(57) + wxS("...");
            auto* checkbox = new wxCheckBox(panel, wxID_ANY, title + wxS(" — ") + wxString::Format(_("Inherit: %s"), display));
            checkbox->SetValue(current.has_value());
            layout->Add(checkbox, 0, wxEXPAND | wxTOP, FromDIP(8));
            wxWindow* control;
            if (standard) {
                auto* choice = new wxChoice(panel, wxID_ANY);
                choice->Append(_("Automatic (highest supported)"));
                const char* c[] = {"c23", "c2x", "c17", "c18", "c11", "c99", "c90", "c89"};
                const char* cpp[] = {"c++26", "c++2c", "c++23", "c++2b", "c++20", "c++2a", "c++17", "c++14", "c++11", "c++03", "c++98"};
                if (language == SyntaxLanguage::C) for (auto* v : c) choice->Append(wxString::FromUTF8(v));
                else for (auto* v : cpp) choice->Append(wxString::FromUTF8(v));
                wxString value = current.value_or(inherited);
                int selected = value.empty() ? 0 : choice->FindString(value);
                if (selected == wxNOT_FOUND) { choice->Append(value); selected = choice->GetCount() - 1; }
                choice->SetSelection(selected); control = choice;
            } else {
                control = new wxTextCtrl(panel, wxID_ANY, current.value_or(directory ? wxString() : inherited), wxDefaultPosition,
                    multiline ? FromDIP(wxSize(-1, 65)) : wxDefaultSize, multiline ? wxTE_MULTILINE : 0);
            }
            control->Enable(current.has_value());
            checkbox->Bind(wxEVT_CHECKBOX, [checkbox, control](wxCommandEvent&) { control->Enable(checkbox->GetValue()); });
            layout->Add(control, 0, wxEXPAND | wxTOP, FromDIP(4));
            return Field{checkbox, control, current};
        };
        Page page;
        page.compiler = add(_("Compiler (override)"), settings.compiler, global.compiler, false, false, true);
        page.standard = add(_("Standard (override)"), settings.standard, global.standard, false, true, true);
        page.flags = add(_("Compiler arguments (one per line, override)"), settings.flags, global.flags, true, false);
        page.arguments = add(_("Program arguments (one per line, override)"), settings.arguments, global.arguments, true, false);
        page.workingDirectory = add(_("Working directory (override)"), settings.workingDirectory, _("Source file directory"), false, false, false, true);
        panel->SetSizer(layout); layout->SetMinSize(FromDIP(wxSize(450, -1)));
        book->AddPage(panel, title, syntaxLanguage_ == language);
        return page;
    };
    Page c = createPage(SyntaxLanguage::C, wxS("C"));
    Page cpp = createPage(SyntaxLanguage::Cpp, wxS("C++"));
    outer->Add(book, 1, wxEXPAND | wxALL, FromDIP(12));
    outer->Add(new wxStaticLine(&dialog), 0, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(12));
    outer->Add(dialog.CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxEXPAND | wxALL, FromDIP(12));
    dialog.SetSizer(outer); dialog.CentreOnParent();
    if (dialog.ShowModal() != wxID_OK) return;
    auto value = [](const Field& field, bool standard = false) -> std::optional<wxString> {
        if (!field.overrideValue->GetValue()) return std::nullopt;
        if (standard) { auto* choice = static_cast<wxChoice*>(field.control); return choice->GetSelection() == 0 ? wxString() : choice->GetStringSelection(); }
        return static_cast<wxTextCtrl*>(field.control)->GetValue();
    };
    auto save = [&](SyntaxLanguage language, const Page& page) {
        FileBuildConfig result;
        result.compiler = value(page.compiler); result.standard = value(page.standard, true);
        result.flags = value(page.flags); result.arguments = value(page.arguments); result.workingDirectory = value(page.workingDirectory);
        BuildConfigStore::SetFile(filePath_, language, result);
    };
    save(SyntaxLanguage::C, c); save(SyntaxLanguage::Cpp, cpp);
    if (completion_) completion_->RestartForConfiguration();
}
