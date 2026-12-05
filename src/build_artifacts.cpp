#include "build_artifacts.h"
#include <wx/process.h>
#include <chrono>
#include <filesystem>
#include <fstream>

int RemoveStaleBuildArtifacts(const wxString& root, std::chrono::hours minAge) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    const auto rootUtf8 = root.ToUTF8();
    const std::string rootPath(rootUtf8.data(), rootUtf8.length());
    int removed = 0;
    for (fs::directory_iterator it(fs::u8path(rootPath), ec), end; !ec && it != end; it.increment(ec)) {
        const auto entry = *it;
        if (!entry.is_directory(ec) || ec || entry.path().filename().u8string().rfind("ase-build-", 0) != 0) { ec.clear(); continue; }
        const auto modified = entry.last_write_time(ec);
        if (ec || now - modified < minAge) { ec.clear(); continue; }
        std::ifstream marker(entry.path() / ".ase-owner");
        std::string magic; long pid = 0;
        if (!(marker >> magic >> pid) || magic != "another-simple-editor" || pid <= 0 || wxProcess::Exists(pid)) continue;
        fs::remove_all(entry.path(), ec);
        if (!ec) ++removed;
        ec.clear();
    }
    return removed;
}
