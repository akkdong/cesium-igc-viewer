#include "core/TilePrefetcher.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <mutex>

namespace fs = std::filesystem;

namespace {

constexpr double kPi = 3.14159265358979323846;

int lonToTileX(double lonDeg, int z) {
    const int n = 1 << z;
    const double x = (lonDeg + 180.0) / 360.0 * static_cast<double>(n);
    return std::clamp(static_cast<int>(std::floor(x)), 0, n - 1);
}

int latToTileY(double latDeg, int z) {
    const int n = 1 << z;
    const double latClamped = std::clamp(latDeg, -85.05112878, 85.05112878);
    const double latRad = latClamped * kPi / 180.0;
    const double y = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / kPi) * 0.5 * static_cast<double>(n);
    return std::clamp(static_cast<int>(std::floor(y)), 0, n - 1);
}

size_t curlWriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
    const size_t totalBytes = size * nmemb;
    auto* out = static_cast<std::vector<uint8_t>*>(userp);
    const auto* src = static_cast<const uint8_t*>(contents);
    out->insert(out->end(), src, src + totalBytes);
    return totalBytes;
}

std::mutex gPrefetchDirMutex;

bool saveFileAtomic(const fs::path& targetPath, const std::vector<uint8_t>& data) {
    if (data.empty()) return false;
    std::error_code ec;
    {
        std::lock_guard<std::mutex> lock(gPrefetchDirMutex);
        fs::create_directories(targetPath.parent_path(), ec);
    }
    if (ec) return false;

    const fs::path tmpPath = targetPath.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return false;
        ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!ofs.good()) {
            ofs.close();
            fs::remove(tmpPath, ec);
            return false;
        }
    }
    fs::rename(tmpPath, targetPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
        return false;
    }
    return true;
}

} // namespace

TilePrefetcher::~TilePrefetcher() {
    cancel();
    wait();
}

void TilePrefetcher::computeZoomBounds(
    double minLon,
    double maxLon,
    double minLat,
    double maxLat,
    int z,
    int& outMinX,
    int& outMaxX,
    int& outMinY,
    int& outMaxY) {
    const double loLon = std::min(minLon, maxLon);
    const double hiLon = std::max(minLon, maxLon);
    const double loLat = std::min(minLat, maxLat);
    const double hiLat = std::max(minLat, maxLat);

    outMinX = lonToTileX(loLon, z);
    outMaxX = lonToTileX(hiLon, z);
    // In Slippy Map XYZ, North (hiLat) has smaller Y than South (loLat)
    outMinY = latToTileY(hiLat, z);
    outMaxY = latToTileY(loLat, z);
}

size_t TilePrefetcher::estimateTileCount(const PrefetchRequest& req) {
    const int zMin = std::clamp(req.minZoom, 0, 18);
    const int zMax = std::clamp(req.maxZoom, zMin, 18);
    size_t total = 0;
    for (int z = zMin; z <= zMax; ++z) {
        int minX = 0, maxX = 0, minY = 0, maxY = 0;
        computeZoomBounds(req.minLonDeg, req.maxLonDeg, req.minLatDeg, req.maxLatDeg, z, minX, maxX, minY, maxY);
        total += static_cast<size_t>(maxX - minX + 1) * static_cast<size_t>(maxY - minY + 1);
    }
    return total;
}

bool TilePrefetcher::start(const PrefetchRequest& req) {
    if (_running.load()) {
        return false;
    }
    wait();

    const int zMin = std::clamp(req.minZoom, 0, 18);
    const int zMax = std::clamp(req.maxZoom, zMin, 18);

    _jobs.clear();
    for (int z = zMin; z <= zMax; ++z) {
        int minX = 0, maxX = 0, minY = 0, maxY = 0;
        computeZoomBounds(req.minLonDeg, req.maxLonDeg, req.minLatDeg, req.maxLatDeg, z, minX, maxX, minY, maxY);
        for (int x = minX; x <= maxX; ++x) {
            for (int y = minY; y <= maxY; ++y) {
                _jobs.push_back(TileJob{z, x, y});
            }
        }
    }

    if (_jobs.empty()) {
        return false;
    }

    _nextIndex.store(0);
    _total.store(_jobs.size());
    _downloaded.store(0);
    _skipped.store(0);
    _failed.store(0);
    _cancel.store(false);
    _running.store(true);

    // Polite concurrency: 2 threads for OSM, 4 for Esri
    const int numWorkers = (req.provider == PrefetchProvider::OpenStreetMap) ? 2 : 4;
    _activeWorkers.store(numWorkers);

    const PrefetchProvider provider = req.provider;
    const fs::path rootDir = req.imageryRootDir;

    for (int w = 0; w < numWorkers; ++w) {
        _workers.emplace_back([this, provider, rootDir]() {
            CURL* curl = curl_easy_init();
            std::vector<uint8_t> buffer;
            buffer.reserve(65536);

            while (!_cancel.load()) {
                const size_t idx = _nextIndex.fetch_add(1);
                if (idx >= _jobs.size()) break;

                const TileJob& job = _jobs[idx];
                fs::path dstPath;
                std::string url;
                if (provider == PrefetchProvider::OpenStreetMap) {
                    dstPath = rootDir / "osm" / std::to_string(job.z) / std::to_string(job.x) / (std::to_string(job.y) + ".png");
                    url = "https://tile.openstreetmap.org/" + std::to_string(job.z) + "/" +
                          std::to_string(job.x) + "/" + std::to_string(job.y) + ".png";
                } else {
                    dstPath = rootDir / "esri" / std::to_string(job.z) / std::to_string(job.x) / (std::to_string(job.y) + ".jpg");
                    url = "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/" +
                          std::to_string(job.z) + "/" + std::to_string(job.y) + "/" + std::to_string(job.x);
                }

                std::error_code ec;
                if (fs::exists(dstPath, ec) && !ec && fs::file_size(dstPath, ec) > 0 && !ec) {
                    ++_skipped;
                    continue;
                }

                if (!curl) {
                    ++_failed;
                    continue;
                }

                buffer.clear();
                curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
                curl_easy_setopt(curl, CURLOPT_USERAGENT, "CesiumWxViewer/1.0 (offline-prefetch)");
                curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curlWriteCallback);
                curl_easy_setopt(curl, CURLOPT_WRITEDATA, &buffer);

                const CURLcode res = curl_easy_perform(curl);
                long httpCode = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &httpCode);

                if (res == CURLE_OK && httpCode >= 200 && httpCode < 300 && !buffer.empty()) {
                    if (saveFileAtomic(dstPath, buffer)) {
                        ++_downloaded;
                    } else {
                        ++_failed;
                    }
                } else {
                    ++_failed;
                }
            }

            if (curl) {
                curl_easy_cleanup(curl);
            }
            if (_activeWorkers.fetch_sub(1) == 1) {
                _running.store(false);
            }
        });
    }

    return true;
}

void TilePrefetcher::cancel() {
    _cancel.store(true);
}

void TilePrefetcher::wait() {
    for (auto& t : _workers) {
        if (t.joinable()) {
            t.join();
        }
    }
    _workers.clear();
    _running.store(false);
}

PrefetchProgress TilePrefetcher::getProgress() const {
    PrefetchProgress p;
    p.total = _total.load();
    p.downloaded = _downloaded.load();
    p.skipped = _skipped.load();
    p.failed = _failed.load();
    p.running = _running.load();
    p.cancelled = _cancel.load();
    return p;
}
