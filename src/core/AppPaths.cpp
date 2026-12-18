#include "core/AppPaths.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

#include <mutex>

namespace fs = std::filesystem;

namespace {

fs::path getExecutableDirectory() {
#ifdef _WIN32
    wchar_t buf[MAX_PATH] = {};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len > 0 && len < MAX_PATH) {
        return fs::path(buf).parent_path();
    }
#endif
    std::error_code ec;
    return fs::current_path(ec);
}

fs::path resolveAuthoritativeDataDir() {
    const fs::path exeDir = getExecutableDirectory();
    const fs::path parent1 = exeDir.parent_path();
    const fs::path parent2 = parent1.parent_path();

    const fs::path candidates[] = {
        exeDir / "data",
        parent1 / "data",
        parent2 / "data"
    };

    std::error_code ec;
    for (const auto& candidate : candidates) {
        if (candidate.empty()) continue;
        if (fs::exists(candidate, ec) && !ec && fs::is_directory(candidate, ec) && !ec) {
            const fs::path canonical = fs::weakly_canonical(candidate, ec);
            return ec ? candidate : canonical;
        }
    }

    // Not found in exeDir, parent, or grandparent -> create exeDir / "data"
    const fs::path fallback = exeDir / "data";
    fs::create_directories(fallback, ec);
    const fs::path canonical = fs::weakly_canonical(fallback, ec);
    return ec ? fallback : canonical;
}

} // namespace

namespace AppPaths {

const fs::path& getDataDir() {
    static const fs::path kDataDir = resolveAuthoritativeDataDir();
    return kDataDir;
}

fs::path getImageryDir() {
    return getDataDir() / "imagery";
}

fs::path getCacheDir() {
    return getDataDir() / "cache";
}

fs::path getExampleDir() {
    return getDataDir() / "example";
}

fs::path getSettingsPath() {
    return getDataDir() / "viewer_settings.json";
}

fs::path getIgcBrowseDir() {
    const fs::path exampleDir = getExampleDir();
    std::error_code ec;
    if (fs::exists(exampleDir, ec) && !ec && fs::is_directory(exampleDir, ec) && !ec) {
        return exampleDir;
    }
    return getDataDir();
}

fs::path findLocalKoreaLayerJson() {
    const fs::path& dataDir = getDataDir();
    const fs::path candidates[] = {
        dataDir / "korea-terrain-rtin" / "layer.json",
        dataDir / "korea-terrain" / "layer.json"
    };
    std::error_code ec;
    for (const auto& c : candidates) {
        if (fs::exists(c, ec) && !ec && fs::is_regular_file(c, ec) && !ec) {
            return c;
        }
    }
    return {};
}

} // namespace AppPaths
