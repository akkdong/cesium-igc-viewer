#include "core/OsmDiskCacheAccessor.hpp"

#include <CesiumAsync/IAssetResponse.h>

#include <cctype>
#include <cstddef>
#include <ctime>
#include <fstream>
#include <mutex>
#include <string_view>

namespace fs = std::filesystem;

namespace {

class DiskAssetResponse final : public CesiumAsync::IAssetResponse {
public:
    DiskAssetResponse(uint16_t status, std::string contentType, std::vector<std::byte> data)
        : _status(status),
          _contentType(std::move(contentType)),
          _data(std::move(data)) {
        _headers.emplace("Content-Type", _contentType);
    }

    DiskAssetResponse(
        uint16_t status,
        CesiumAsync::HttpHeaders headers,
        std::vector<std::byte> data)
        : _status(status),
          _headers(std::move(headers)),
          _data(std::move(data)) {
        auto it = _headers.find("Content-Type");
        if (it == _headers.end()) {
            it = _headers.find("content-type");
        }
        if (it != _headers.end()) {
            _contentType = it->second;
        }
    }

    uint16_t statusCode() const override { return _status; }
    std::string contentType() const override { return _contentType; }
    const CesiumAsync::HttpHeaders& headers() const override { return _headers; }
    std::span<const std::byte> data() const override { return _data; }

private:
    uint16_t _status;
    std::string _contentType;
    CesiumAsync::HttpHeaders _headers;
    std::vector<std::byte> _data;
};

class DiskAssetRequest final : public CesiumAsync::IAssetRequest {
public:
    DiskAssetRequest(
        std::string method,
        std::string url,
        CesiumAsync::HttpHeaders headers,
        std::unique_ptr<DiskAssetResponse> response)
        : _method(std::move(method)),
          _url(std::move(url)),
          _headers(std::move(headers)),
          _response(std::move(response)) {}

    const std::string& method() const override { return _method; }
    const std::string& url() const override { return _url; }
    const CesiumAsync::HttpHeaders& headers() const override { return _headers; }
    const CesiumAsync::IAssetResponse* response() const override { return _response.get(); }

private:
    std::string _method;
    std::string _url;
    CesiumAsync::HttpHeaders _headers;
    std::unique_ptr<DiskAssetResponse> _response;
};

bool isAllDigits(std::string_view sv) {
    if (sv.empty()) return false;
    for (char c : sv) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

std::mutex gDirCreateMutex;

void saveBytesAtomically(const fs::path& targetPath, std::span<const std::byte> bytes) {
    if (bytes.empty()) return;

    std::error_code ec;
    {
        std::lock_guard<std::mutex> lock(gDirCreateMutex);
        fs::create_directories(targetPath.parent_path(), ec);
    }
    if (ec) return;

    const fs::path tmpPath = targetPath.string() + ".tmp";
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs.is_open()) return;
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!ofs.good()) {
            ofs.close();
            fs::remove(tmpPath, ec);
            return;
        }
    }

    fs::rename(tmpPath, targetPath, ec);
    if (ec) {
        fs::remove(tmpPath, ec);
    }
}

} // namespace

OsmDiskCacheAccessor::OsmDiskCacheAccessor(
    std::shared_ptr<CesiumAsync::IAssetAccessor> innerAccessor,
    fs::path imageryRootDir,
    std::shared_ptr<CesiumAsync::SqliteCache> sqliteCache)
    : _inner(std::move(innerAccessor)),
      _imageryRootDir(std::move(imageryRootDir)),
      _sqliteCache(std::move(sqliteCache)) {
    std::error_code ec;
    fs::create_directories(_imageryRootDir / "osm", ec);
    fs::create_directories(_imageryRootDir / "esri", ec);
    fs::create_directories(_imageryRootDir / "ion", ec);
}

bool OsmDiskCacheAccessor::isIonMetadataUrl(const std::string& url) {
    constexpr std::string_view kIonAssets = "https://api.cesium.com/v1/assets/";
    constexpr std::string_view kBingMetaHttps = "https://dev.virtualearth.net/REST/v1/Imagery/Metadata/";
    constexpr std::string_view kBingMetaHttp = "http://dev.virtualearth.net/REST/v1/Imagery/Metadata/";
    const std::string_view sv(url);
    return sv.rfind(kIonAssets, 0) == 0 ||
           sv.rfind(kBingMetaHttps, 0) == 0 ||
           sv.rfind(kBingMetaHttp, 0) == 0;
}

std::string OsmDiskCacheAccessor::makeMetadataCacheKey(const std::string& url) {
    std::string_view sv(url);
    if (const auto qPos = sv.find('?'); qPos != std::string_view::npos) {
        sv = sv.substr(0, qPos);
    }
    return "offline_meta:" + std::string(sv);
}

bool OsmDiskCacheAccessor::tryResolveCachePath(
    const std::string& url,
    fs::path& outPath,
    std::string& outContentType) const {
    std::string_view sv(url);

    // Strip query string if any
    if (const auto qPos = sv.find('?'); qPos != std::string_view::npos) {
        sv = sv.substr(0, qPos);
    }

    // 1. OpenStreetMap: https://tile.openstreetmap.org/{z}/{x}/{y}.png -> data/imagery/osm/{z}/{x}/{y}.png
    constexpr std::string_view kOsmHttps = "https://tile.openstreetmap.org/";
    constexpr std::string_view kOsmHttp = "http://tile.openstreetmap.org/";
    if (sv.rfind(kOsmHttps, 0) == 0 || sv.rfind(kOsmHttp, 0) == 0) {
        sv.remove_prefix(sv.rfind(kOsmHttps, 0) == 0 ? kOsmHttps.size() : kOsmHttp.size());
        const auto slash1 = sv.find('/');
        if (slash1 == std::string_view::npos) return false;
        const auto slash2 = sv.find('/', slash1 + 1);
        if (slash2 == std::string_view::npos) return false;

        const std::string_view zStr = sv.substr(0, slash1);
        const std::string_view xStr = sv.substr(slash1 + 1, slash2 - slash1 - 1);
        const std::string_view yFile = sv.substr(slash2 + 1);
        if (yFile.size() < 5 || yFile.substr(yFile.size() - 4) != ".png") return false;
        const std::string_view yStr = yFile.substr(0, yFile.size() - 4);
        if (!isAllDigits(zStr) || !isAllDigits(xStr) || !isAllDigits(yStr)) return false;

        outPath = _imageryRootDir / "osm"  / std::string(zStr) / std::string(xStr) / (std::string(yStr) + ".png");
        outContentType = "image/png";
        return true;
    }

    // 2. Esri World Imagery: .../World_Imagery/MapServer/tile/{z}/{y}/{x} -> data/imagery/esri/{z}/{x}/{y}.jpg
    constexpr std::string_view kEsriHttps =
        "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/";
    if (sv.rfind(kEsriHttps, 0) == 0) {
        sv.remove_prefix(kEsriHttps.size());
        const auto slash1 = sv.find('/');
        if (slash1 == std::string_view::npos) return false;
        const auto slash2 = sv.find('/', slash1 + 1);
        if (slash2 == std::string_view::npos) return false;

        const std::string_view zStr = sv.substr(0, slash1);
        const std::string_view yStr = sv.substr(slash1 + 1, slash2 - slash1 - 1);
        const std::string_view xStr = sv.substr(slash2 + 1);
        if (!isAllDigits(zStr) || !isAllDigits(xStr) || !isAllDigits(yStr)) return false;

        outPath = _imageryRootDir / "esri" / std::string(zStr) / std::string(xStr) / (std::string(yStr) + ".jpg");
        outContentType = "image/jpeg";
        return true;
    }

    // 3. Cesium Ion Bing Maps Aerial: https://*.virtualearth.net/tiles/a{quadkey}.jpeg -> data/imagery/ion/{z}/a{quadkey}.jpg
    constexpr std::string_view kBingMarker = "virtualearth.net/tiles/";
    if (const auto markerPos = sv.find(kBingMarker); markerPos != std::string_view::npos) {
        const std::string_view filePart = sv.substr(markerPos + kBingMarker.size());
        if (filePart.empty() || filePart.find('/') != std::string_view::npos) {
            return false;
        }
        std::string_view stem;
        std::string ext;
        if (filePart.size() > 5 && filePart.substr(filePart.size() - 5) == ".jpeg") {
            stem = filePart.substr(0, filePart.size() - 5);
            ext = ".jpg";
            outContentType = "image/jpeg";
        } else if (filePart.size() > 4 && filePart.substr(filePart.size() - 4) == ".jpg") {
            stem = filePart.substr(0, filePart.size() - 4);
            ext = ".jpg";
            outContentType = "image/jpeg";
        } else if (filePart.size() > 4 && filePart.substr(filePart.size() - 4) == ".png") {
            stem = filePart.substr(0, filePart.size() - 4);
            ext = ".png";
            outContentType = "image/png";
        } else {
            return false;
        }

        // Expect style prefix letter (e.g. 'a', 'h', 'r') + quadkey digits
        if (stem.size() < 2 || !std::isalpha(static_cast<unsigned char>(stem[0]))) {
            return false;
        }
        const std::string_view quadkey = stem.substr(1);
        if (!isAllDigits(quadkey)) {
            return false;
        }

        const std::string zoomDir = std::to_string(quadkey.size());
        outPath = _imageryRootDir / "ion" / zoomDir / (std::string(stem) + ext);
        return true;
    }

    return false;
}

CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> OsmDiskCacheAccessor::get(
    const CesiumAsync::AsyncSystem& asyncSystem,
    const std::string& url,
    const std::vector<THeader>& headers) {
    fs::path cachePath;
    std::string contentType;
    if (!tryResolveCachePath(url, cachePath, contentType)) {
        if (_sqliteCache && isIonMetadataUrl(url)) {
            const std::string metaKey = makeMetadataCacheKey(url);
            return _inner->get(asyncSystem, url, headers)
                .thenInWorkerThread(
                    [this, url, headers, metaKey](std::shared_ptr<CesiumAsync::IAssetRequest>&& pRequest)
                        -> std::shared_ptr<CesiumAsync::IAssetRequest> {
                        const CesiumAsync::IAssetResponse* resp = pRequest ? pRequest->response() : nullptr;
                        if (resp && resp->statusCode() >= 200 && resp->statusCode() < 300 && !resp->data().empty()) {
                            // Persist a long-lived copy for offline fallback
                            CesiumAsync::HttpHeaders reqHdrs;
                            for (const auto& kv : headers) {
                                reqHdrs.emplace(kv.first, kv.second);
                            }
                            const std::time_t expiry = std::time(nullptr) + 365 * 24 * 3600;
                            _sqliteCache->storeEntry(
                                metaKey,
                                expiry,
                                url,
                                "GET",
                                reqHdrs,
                                resp->statusCode(),
                                resp->headers(),
                                resp->data());
                            return std::move(pRequest);
                        }

                        // Network failed or non-2xx -> fall back to cached metadata if available
                        if (auto cached = _sqliteCache->getEntry(metaKey);
                            cached && !cached->cacheResponse.data.empty()) {
                            CesiumAsync::HttpHeaders reqHdrs;
                            for (const auto& kv : headers) {
                                reqHdrs.emplace(kv.first, kv.second);
                            }
                            auto diskResp = std::make_unique<DiskAssetResponse>(
                                cached->cacheResponse.statusCode,
                                std::move(cached->cacheResponse.headers),
                                std::move(cached->cacheResponse.data));
                            return std::make_shared<DiskAssetRequest>(
                                "GET",
                                url,
                                std::move(reqHdrs),
                                std::move(diskResp));
                        }
                        return std::move(pRequest);
                    });
        }
        return _inner->get(asyncSystem, url, headers);
    }

    std::error_code ec;
    if (fs::exists(cachePath, ec) && !ec && fs::file_size(cachePath, ec) > 0 && !ec) {
        return asyncSystem.runInWorkerThread(
            [this, url, headers, cachePath, contentType]() -> std::shared_ptr<CesiumAsync::IAssetRequest> {
                std::ifstream ifs(cachePath, std::ios::binary | std::ios::ate);
                if (ifs.is_open()) {
                    const auto sz = static_cast<size_t>(ifs.tellg());
                    ifs.seekg(0);
                    std::vector<std::byte> data(sz);
                    if (sz > 0 && ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz))) {
                        ++_diskHits;
                        CesiumAsync::HttpHeaders hdrMap;
                        for (const auto& kv : headers) {
                            hdrMap.emplace(kv.first, kv.second);
                        }
                        auto resp = std::make_unique<DiskAssetResponse>(200, contentType, std::move(data));
                        return std::make_shared<DiskAssetRequest>("GET", url, std::move(hdrMap), std::move(resp));
                    }
                }
                return nullptr;
            })
            .thenImmediately([this, asyncSystem, url, headers](std::shared_ptr<CesiumAsync::IAssetRequest> cached) {
                if (cached) {
                    return asyncSystem.createResolvedFuture(std::move(cached));
                }
                return _inner->get(asyncSystem, url, headers);
            });
    }

    // Cache miss -> fetch via inner accessor and save image tile to disk
    return _inner->get(asyncSystem, url, headers)
        .thenInWorkerThread([this, cachePath](std::shared_ptr<CesiumAsync::IAssetRequest>&& pRequest) {
            if (pRequest && pRequest->response()) {
                const auto* resp = pRequest->response();
                if (resp->statusCode() >= 200 && resp->statusCode() < 300 && !resp->data().empty()) {
                    saveBytesAtomically(cachePath, resp->data());
                    ++_diskWrites;
                }
            }
            return std::move(pRequest);
        });
}

CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> OsmDiskCacheAccessor::request(
    const CesiumAsync::AsyncSystem& asyncSystem,
    const std::string& verb,
    const std::string& url,
    const std::vector<THeader>& headers,
    const std::span<const std::byte>& contentPayload) {
    return _inner->request(asyncSystem, verb, url, headers, contentPayload);
}

void OsmDiskCacheAccessor::tick() noexcept {
    if (_inner) {
        _inner->tick();
    }
}
