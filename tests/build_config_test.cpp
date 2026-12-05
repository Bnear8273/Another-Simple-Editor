// Verifies the global/current-file build settings store without a display.
#include "../src/build_config.h"

#include <wx/config.h>
#include <wx/filename.h>
#include <wx/init.h>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace {
int failures = 0;

void Check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::printf("FAIL %s:%d: %s\n", __FILE__, line, expression);
        ++failures;
    }
}

void CheckEqual(const wxString& actual, const wxString& expected, const char* what, int line) {
    if (actual != expected) {
        std::printf("FAIL %s:%d: %s: expected [%s], got [%s]\n", __FILE__, line, what,
                    expected.utf8_str().data(), actual.utf8_str().data());
        ++failures;
    }
}

void CheckEqual(const std::optional<wxString>& actual, const wxString& expected, const char* what, int line) {
    if (!actual || *actual != expected) {
        std::printf("FAIL %s:%d: %s: expected [%s], got [%s]\n", __FILE__, line, what,
                    expected.utf8_str().data(), actual ? actual->utf8_str().data() : "(unset)");
        ++failures;
    }
}

void CheckUnset(const std::optional<wxString>& actual, const char* what, int line) {
    if (actual) {
        std::printf("FAIL %s:%d: %s: expected unset, got [%s]\n", __FILE__, line, what,
                    actual->utf8_str().data());
        ++failures;
    }
}

FileBuildConfig FullOverride(const wxString& prefix) {
    FileBuildConfig value;
    value.compiler = prefix + wxS(" compiler");
    value.standard = prefix + wxS(" standard");
    value.flags = prefix + wxS(" flags");
    value.arguments = prefix + wxS(" arguments");
    value.workingDirectory = prefix + wxS(" directory");
    return value;
}
}
#define CHECK(x) Check((x), #x, __LINE__)
#define CHECK_EQ(a, b, w) CheckEqual((a), (b), (w), __LINE__)
#define CHECK_UNSET(a, w) CheckUnset((a), (w), __LINE__)

int main() {
    char home[] = "/tmp/ase-build-config-test-XXXXXX";
    if (!mkdtemp(home)) return 1;
    setenv("HOME", home, 1);
    setenv("XDG_CONFIG_HOME", home, 1);

    int result = 1;
    {
        wxInitializer init;
        if (!init.IsOk()) { std::printf("FAIL: wx initialization\n"); return 1; }

        wxConfig cleanup(wxS("SingleCode"));
        cleanup.DeleteAll();
        cleanup.Flush();

        const wxString source = wxFileName::CreateTempFileName(wxS("ase-config-source-"));
        const wxString target = wxFileName::CreateTempFileName(wxS("ase-config-target-"));
        const wxString untouched = wxFileName::CreateTempFileName(wxS("ase-config-untouched-"));
        CHECK(!source.empty() && !target.empty() && !untouched.empty());

        // Global settings are the ones written by Language and Build settings.
        {
            wxConfig config(wxS("SingleCode"));
            config.Write(wxS("/Completion/CCompiler"), wxS("gcc-global"));
            config.Write(wxS("/Completion/CStandard"), wxS("c17"));
            config.Write(wxS("/Completion/CFlags"), wxS("-Wall"));
            config.Write(wxS("/Run/CArguments"), wxS("--global-arg"));
            config.Write(wxS("/Completion/CppCompiler"), wxS("g++-global"));
            config.Write(wxS("/Completion/CppStandard"), wxS("c++20"));
            config.Write(wxS("/Completion/CppFlags"), wxS("-Wextra"));
            config.Write(wxS("/Run/CppArguments"), wxS("--cpp-arg"));
            config.Flush();
        }
        const auto globalC = BuildConfigStore::Global(SyntaxLanguage::C);
        CHECK_EQ(globalC.compiler, wxS("gcc-global"), "C global compiler");
        CHECK_EQ(globalC.standard, wxS("c17"), "C global standard");
        CHECK_EQ(globalC.flags, wxS("-Wall"), "C global flags");
        CHECK_EQ(globalC.arguments, wxS("--global-arg"), "C global arguments");
        const auto globalCpp = BuildConfigStore::Global(SyntaxLanguage::Cpp);
        CHECK_EQ(globalCpp.compiler, wxS("g++-global"), "C++ global compiler");
        CHECK_EQ(globalCpp.standard, wxS("c++20"), "C++ global standard");

        // With no current-file overrides the effective values are the global ones.
        auto effective = BuildConfigStore::Effective(source, SyntaxLanguage::C);
        CHECK_EQ(effective.compiler, wxS("gcc-global"), "effective compiler inherits");
        CHECK_EQ(effective.arguments, wxS("--global-arg"), "effective arguments inherit");
        CHECK(effective.workingDirectory.empty());

        // File settings override each field and stay separated per language.
        BuildConfigStore::SetFile(source, SyntaxLanguage::C, FullOverride(wxS("source-C")));
        effective = BuildConfigStore::Effective(source, SyntaxLanguage::C);
        CHECK_EQ(effective.compiler, wxS("source-C compiler"), "file compiler override");
        CHECK_EQ(effective.standard, wxS("source-C standard"), "file standard override");
        CHECK_EQ(effective.flags, wxS("source-C flags"), "file flags override");
        CHECK_EQ(effective.arguments, wxS("source-C arguments"), "file arguments override");
        CHECK_EQ(effective.workingDirectory, wxS("source-C directory"), "file working directory override");
        CHECK_EQ(BuildConfigStore::Effective(source, SyntaxLanguage::Cpp).compiler,
                 wxS("g++-global"), "C++ setting is independent from C");

        // Only the overridden fields replace the inherited values.
        FileBuildConfig partial;
        partial.standard = wxS("c11");
        BuildConfigStore::SetFile(source, SyntaxLanguage::C, partial);
        effective = BuildConfigStore::Effective(source, SyntaxLanguage::C);
        CHECK_EQ(effective.standard, wxS("c11"), "partial override standard");
        CHECK_EQ(effective.compiler, wxS("gcc-global"), "partial override keeps inherited compiler");
        CHECK_EQ(effective.flags, wxS("-Wall"), "partial override keeps inherited flags");

        // Another path is not affected.
        CHECK_EQ(BuildConfigStore::Effective(untouched, SyntaxLanguage::C).compiler,
                 wxS("gcc-global"), "unrelated path stays global");

        // Save As copies both languages and overwrites the target, keeping the source.
        BuildConfigStore::SetFile(source, SyntaxLanguage::C, FullOverride(wxS("copy-C")));
        BuildConfigStore::SetFile(source, SyntaxLanguage::Cpp, FullOverride(wxS("copy-Cpp")));
        BuildConfigStore::SetFile(target, SyntaxLanguage::C, FullOverride(wxS("old-target")));
        BuildConfigStore::Copy(source, target);
        const auto copiedC = BuildConfigStore::File(target, SyntaxLanguage::C);
        const auto copiedCpp = BuildConfigStore::File(target, SyntaxLanguage::Cpp);
        CHECK_EQ(copiedC.compiler, wxS("copy-C compiler"), "copy C compiler");
        CHECK_EQ(copiedC.workingDirectory, wxS("copy-C directory"), "copy C working directory");
        CHECK_EQ(copiedCpp.compiler, wxS("copy-Cpp compiler"), "copy C++ compiler");
        CHECK_EQ(BuildConfigStore::File(source, SyntaxLanguage::C).compiler,
                 wxS("copy-C compiler"), "source settings survive save as");

        // Saving over the same path must not disturb the settings.
        BuildConfigStore::Copy(target, target);
        CHECK_EQ(BuildConfigStore::File(target, SyntaxLanguage::C).compiler,
                 wxS("copy-C compiler"), "copying onto itself keeps settings");

        // Settings for an untitled document live for the session and move to the
        // first saved path; other paths and untitled state are unaffected.
        BuildConfigStore::SetFile(wxString(), SyntaxLanguage::Cpp, FullOverride(wxS("untitled")));
        const auto untitled = BuildConfigStore::File(wxString(), SyntaxLanguage::Cpp);
        CHECK_EQ(untitled.compiler, wxS("untitled compiler"), "untitled setting stored");
        CHECK_UNSET(BuildConfigStore::File(wxString(), SyntaxLanguage::C).compiler, "untitled C stays empty");
        BuildConfigStore::Copy(wxString(), untouched);
        CHECK_EQ(BuildConfigStore::File(untouched, SyntaxLanguage::Cpp).compiler,
                 wxS("untitled compiler"), "untitled settings move on first save");
        CHECK_UNSET(BuildConfigStore::File(wxString(), SyntaxLanguage::Cpp).compiler,
                    "untitled settings cleared after first save");

        // Clearing an override restores inheritance for the next decision.
        FileBuildConfig empty;
        BuildConfigStore::SetFile(target, SyntaxLanguage::C, empty);
        CHECK_UNSET(BuildConfigStore::File(target, SyntaxLanguage::C).compiler, "empty override reads as unset");
        CHECK_EQ(BuildConfigStore::Effective(target, SyntaxLanguage::C).compiler,
                 wxS("gcc-global"), "empty override inherits global");

        std::error_code ignored;
        std::filesystem::remove(source.ToUTF8().data(), ignored);
        std::filesystem::remove(target.ToUTF8().data(), ignored);
        std::filesystem::remove(untouched.ToUTF8().data(), ignored);
        result = failures ? 1 : 0;
    }
    std::error_code error;
    std::filesystem::remove_all(home, error);
    if (result == 0) std::printf("PASS: build settings inheritance, overrides and save-as copy\n");
    return result;
}
