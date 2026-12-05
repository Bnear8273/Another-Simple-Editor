#pragma once
#include <wx/string.h>
#include <chrono>

// Removes temporary build directories left behind by this editor under `root`.
// A directory named "ase-build-*" is removed when it is older than `minAge`,
// carries a matching metadata file, and the process recorded in it is gone.
// Returns the number of removed directories.
int RemoveStaleBuildArtifacts(const wxString& root, std::chrono::hours minAge);
