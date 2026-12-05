#include "build_config.h"
#include <wx/config.h>
#include <wx/filename.h>
#include <cstdint>
namespace {
FileBuildConfig untitledC, untitledCpp;
wxString Group(const wxString& path, SyntaxLanguage language) {
    wxFileName filename(path); filename.MakeAbsolute();
    const wxString fullPath = filename.GetFullPath();
    const auto bytes = fullPath.utf8_str();
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < bytes.length(); ++i) { hash ^= static_cast<unsigned char>(bytes.data()[i]); hash *= UINT64_C(1099511628211); }
    return wxString::Format(wxS("/FileSettings/%016llx/%s/"), static_cast<unsigned long long>(hash), language == SyntaxLanguage::C ? wxS("C") : wxS("Cpp"));
}
void ReadOptional(wxConfig& config, const wxString& key, std::optional<wxString>& result) {
    wxString value; if (config.Read(key, &value)) result = value;
}
void WriteOptional(wxConfig& config, const wxString& key, const std::optional<wxString>& value) {
    if (value) config.Write(key, *value); else config.DeleteEntry(key, false);
}
}
BuildConfig BuildConfigStore::Global(SyntaxLanguage language) {
    wxConfig config(wxS("SingleCode")); const wxString prefix = language == SyntaxLanguage::C ? wxS("C") : wxS("Cpp");
    BuildConfig result;
    config.Read(wxS("/Completion/") + prefix + wxS("Compiler"), &result.compiler);
    config.Read(wxS("/Completion/") + prefix + wxS("Standard"), &result.standard);
    config.Read(wxS("/Completion/") + prefix + wxS("Flags"), &result.flags);
    config.Read(wxS("/Run/") + prefix + wxS("Arguments"), &result.arguments);
    return result;
}
FileBuildConfig BuildConfigStore::File(const wxString& path, SyntaxLanguage language) {
    if (path.empty()) return language == SyntaxLanguage::C ? untitledC : untitledCpp;
    wxConfig config(wxS("SingleCode")); const auto group = Group(path, language); FileBuildConfig result;
    ReadOptional(config, group + wxS("Compiler"), result.compiler); ReadOptional(config, group + wxS("Standard"), result.standard);
    ReadOptional(config, group + wxS("Flags"), result.flags); ReadOptional(config, group + wxS("Arguments"), result.arguments);
    ReadOptional(config, group + wxS("WorkingDirectory"), result.workingDirectory); return result;
}
BuildConfig BuildConfigStore::Effective(const wxString& path, SyntaxLanguage language) {
    auto result = Global(language); const auto file = File(path, language);
    if (file.compiler) result.compiler = *file.compiler; if (file.standard) result.standard = *file.standard;
    if (file.flags) result.flags = *file.flags; if (file.arguments) result.arguments = *file.arguments;
    if (file.workingDirectory) result.workingDirectory = *file.workingDirectory; return result;
}
void BuildConfigStore::SetFile(const wxString& path, SyntaxLanguage language, const FileBuildConfig& value) {
    if (path.empty()) { (language == SyntaxLanguage::C ? untitledC : untitledCpp) = value; return; }
    wxConfig config(wxS("SingleCode")); const auto group = Group(path, language);
    WriteOptional(config, group + wxS("Compiler"), value.compiler); WriteOptional(config, group + wxS("Standard"), value.standard);
    WriteOptional(config, group + wxS("Flags"), value.flags); WriteOptional(config, group + wxS("Arguments"), value.arguments);
    WriteOptional(config, group + wxS("WorkingDirectory"), value.workingDirectory); config.Flush();
}
void BuildConfigStore::Copy(const wxString& from, const wxString& to) {
    if (from == to || to.empty()) return;
    for (auto language : {SyntaxLanguage::C, SyntaxLanguage::Cpp}) SetFile(to, language, File(from, language));
    if (from.empty()) ClearUntitled();
}
void BuildConfigStore::ClearUntitled() { untitledC = {}; untitledCpp = {}; }
