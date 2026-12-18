#pragma once

#include <filesystem>

namespace AppPaths {

// Resolves the single authoritative data directory using the executable's directory (exeDir):
//   1. exeDir / "data"
//   2. exeDir.parent_path() / "data"
//   3. exeDir.parent_path().parent_path() / "data"
//   4. If none exist, creates and returns exeDir / "data"
const std::filesystem::path& getDataDir();

std::filesystem::path getImageryDir();
std::filesystem::path getCacheDir();
std::filesystem::path getExampleDir();
std::filesystem::path getSettingsPath();

// Returns <dataDir>/example if it exists, otherwise <dataDir>
std::filesystem::path getIgcBrowseDir();

// Returns <dataDir>/korea-terrain-rtin/layer.json if present,
// otherwise <dataDir>/korea-terrain/layer.json if present, else empty path
std::filesystem::path findLocalKoreaLayerJson();

} // namespace AppPaths
