#pragma once

#include <CesiumAsync/AsyncSystem.h>
#include <CesiumAsync/IAssetAccessor.h>
#include <CesiumAsync/IAssetRequest.h>
#include <CesiumAsync/SqliteCache.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

class OsmDiskCacheAccessor final : public CesiumAsync::IAssetAccessor {
public:
    OsmDiskCacheAccessor(
        std::shared_ptr<CesiumAsync::IAssetAccessor> innerAccessor,
        std::filesystem::path imageryRootDir,
        std::shared_ptr<CesiumAsync::SqliteCache> sqliteCache = nullptr);
    ~OsmDiskCacheAccessor() override = default;

    CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> get(
        const CesiumAsync::AsyncSystem& asyncSystem,
        const std::string& url,
        const std::vector<THeader>& headers) override;

    CesiumAsync::Future<std::shared_ptr<CesiumAsync::IAssetRequest>> request(
        const CesiumAsync::AsyncSystem& asyncSystem,
        const std::string& verb,
        const std::string& url,
        const std::vector<THeader>& headers,
        const std::span<const std::byte>& contentPayload) override;

    void tick() noexcept override;

    uint64_t getDiskHitCount() const { return _diskHits.load(); }
    uint64_t getDiskWriteCount() const { return _diskWrites.load(); }
    const std::filesystem::path& getImageryRootDir() const { return _imageryRootDir; }

private:
    bool tryResolveCachePath(
        const std::string& url,
        std::filesystem::path& outPath,
        std::string& outContentType) const;
    static bool isIonMetadataUrl(const std::string& url);
    static std::string makeMetadataCacheKey(const std::string& url);

    std::shared_ptr<CesiumAsync::IAssetAccessor> _inner;
    std::filesystem::path _imageryRootDir;
    std::shared_ptr<CesiumAsync::SqliteCache> _sqliteCache;
    std::atomic<uint64_t> _diskHits{0};
    std::atomic<uint64_t> _diskWrites{0};
};
