// Verifies that stale build directories are removed only when it is safe.
#include "../src/build_artifacts.h"

#include <wx/init.h>
#include <wx/process.h>
#include <wx/utils.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace {
namespace fs = std::filesystem;
int failures = 0;

void Check(bool condition, const char* expression, int line) {
    if (!condition) {
        std::printf("FAIL %s:%d: %s\n", __FILE__, line, expression);
        ++failures;
    }
}

void MakeDirectory(const fs::path& root, const char* name, std::chrono::hours age, const char* marker) {
    const fs::path directory = root / name;
    fs::create_directories(directory);
    if (marker) {
        std::ofstream file(directory / ".ase-owner");
        file << marker;
    }
    fs::last_write_time(directory, fs::file_time_type::clock::now() - age);
}

void MakeFile(const fs::path& root, const char* name, std::chrono::hours age) {
    const fs::path file = root / name;
    std::ofstream output(file);
    output << "not a directory";
    output.close();
    fs::last_write_time(file, fs::file_time_type::clock::now() - age);
}
}
#define CHECK(x) Check((x), #x, __LINE__)

int main() {
    wxInitializer init;
    if (!init.IsOk()) { std::printf("FAIL: wx initialization\n"); return 1; }

    char directory[] = "/tmp/ase-artifacts-test-XXXXXX";
    if (!mkdtemp(directory)) return 1;
    const fs::path root(directory);

    const char* dead = "another-simple-editor 999999\n";
    const long livePid = wxGetProcessId();
    const std::string live = "another-simple-editor " + std::to_string(livePid) + "\n";
    CHECK(!wxProcess::Exists(999999));

    MakeDirectory(root, "ase-build-stale", std::chrono::hours(30), dead);
    MakeDirectory(root, "ase-build-fresh", std::chrono::hours(2), dead);
    MakeDirectory(root, "ase-build-live", std::chrono::hours(30), live.c_str());
    MakeDirectory(root, "ase-build-no-marker", std::chrono::hours(30), nullptr);
    MakeDirectory(root, "ase-build-bad-magic", std::chrono::hours(30), "some-other-editor 999999\n");
    MakeDirectory(root, "ase-build-zero-pid", std::chrono::hours(30), "another-simple-editor 0\n");
    MakeDirectory(root, "ase-build-empty-marker", std::chrono::hours(30), "");
    MakeDirectory(root, "other-directory", std::chrono::hours(30), dead);
    MakeFile(root, "ase-build-file", std::chrono::hours(30));

    const int removed = RemoveStaleBuildArtifacts(wxString::FromUTF8(root.string()), std::chrono::hours(24));

    CHECK(removed == 1);
    CHECK(!fs::exists(root / "ase-build-stale"));
    CHECK(fs::exists(root / "ase-build-fresh"));
    CHECK(fs::exists(root / "ase-build-live"));
    CHECK(fs::exists(root / "ase-build-no-marker"));
    CHECK(fs::exists(root / "ase-build-bad-magic"));
    CHECK(fs::exists(root / "ase-build-zero-pid"));
    CHECK(fs::exists(root / "ase-build-empty-marker"));
    CHECK(fs::exists(root / "other-directory"));
    CHECK(fs::exists(root / "ase-build-file"));

    std::error_code error;
    fs::remove_all(root, error);
    const int result = failures ? 1 : 0;
    if (result == 0) std::printf("PASS: only stale build directories are removed\n");
    return result;
}
