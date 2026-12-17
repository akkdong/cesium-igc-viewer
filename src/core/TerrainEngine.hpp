#pragma once

#ifdef OPAQUE
#undef OPAQUE
#endif

#include "core/GlobeCamera.hpp"
#include "core/OsmDiskCacheAccessor.hpp"
#include "core/TaskProcessor.hpp"

#include <Cesium3DTilesSelection/IPrepareRendererResources.h>
#include <Cesium3DTilesSelection/Tileset.h>
#include <Cesium3DTilesSelection/ViewUpdateResult.h>
#include <CesiumAsync/AsyncSystem.h>
#include <CesiumAsync/CachingAssetAccessor.h>
#include <CesiumAsync/SqliteCache.h>
#include <CesiumCurl/CurlAssetAccessor.h>
#include <CesiumRasterOverlays/RasterOverlay.h>
#include <CesiumUtility/CreditSystem.h>
#include <CesiumUtility/IntrusivePointer.h>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>

enum class ImageryProviderType {
    None = 0,
    OpenStreetMap = 1,
    EsriWorldImagery = 2,
    LocalImagery = 3,
    LocalEsriImagery = 4,
    IonBingAerial = 5
};

enum class SecondaryOverlayType {
    None = 0,
    EsriPlaceLabels = 1,
    OpenStreetMapTranslucent = 2
};

struct TerrainStats {
    int32_t tilesRendered = 0;
    int32_t tilesLoaded = 0;
    int32_t workerQueue = 0;
    int32_t mainQueue = 0;
    float loadProgress = 0.0f;
    bool hasTileset = false;
    uint64_t osmCacheHits = 0;
    uint64_t osmCacheWrites = 0;
    std::string sourceLabel;
    std::string lastError;
};

class TerrainEngine {
public:
    TerrainEngine(
        std::shared_ptr<Cesium3DTilesSelection::IPrepareRendererResources> rendererResources,
        std::filesystem::path dataRootDir = "data");
    ~TerrainEngine();

    TerrainEngine(const TerrainEngine&) = delete;
    TerrainEngine& operator=(const TerrainEngine&) = delete;

    void loadIonTileset(
        int64_t terrainAssetId,
        const std::string& ionAccessToken,
        ImageryProviderType imageryType,
        int64_t ionImageryAssetId = 2);

    void loadUrlTileset(
        const std::string& url,
        ImageryProviderType imageryType = ImageryProviderType::OpenStreetMap);

    void unloadTileset();

    void setImageryOverlay(ImageryProviderType imageryType);
    ImageryProviderType getImageryOverlay() const { return _activeImageryType; }

    void setSecondaryOverlay(SecondaryOverlayType type);
    SecondaryOverlayType getSecondaryOverlay() const { return _secondaryOverlayType; }

    // Async terrain height query under (lonDeg, latDeg) for camera collision avoidance
    void requestTerrainHeight(
        double lonDeg,
        double latDeg,
        std::function<void(double heightMeters)> callback);

    void setIonCredentials(const std::string& ionAccessToken, int64_t ionImageryAssetId = 2);
    bool hasIonToken() const { return !_ionAccessToken.empty(); }

    void clearIonCache();
    std::filesystem::path getIonCacheDbPath() const { return _ionCacheDbPath; }
    std::filesystem::path getOsmImageryDir() const { return _osmImageryDir; }

    bool hasTileset() const { return _tileset != nullptr; }

    void setMaximumScreenSpaceError(double sse);
    double getMaximumScreenSpaceError() const { return _maxScreenSpaceError; }

    const Cesium3DTilesSelection::ViewUpdateResult* update(
        const GlobeCamera& camera,
        float deltaTimeSeconds);

    TerrainStats getStats() const;

private:
    Cesium3DTilesSelection::TilesetExternals makeExternals();
    Cesium3DTilesSelection::TilesetOptions makeOptions();
    void applyActiveOverlay();
    void recordError(const std::string& message);

    std::filesystem::path _dataRootDir;
    std::filesystem::path _ionCacheDbPath;
    std::filesystem::path _osmImageryDir;

    std::shared_ptr<ThreadPoolTaskProcessor> _taskProcessor;
    CesiumAsync::AsyncSystem _asyncSystem;
    std::shared_ptr<CesiumAsync::SqliteCache> _sqliteCache;
    std::shared_ptr<OsmDiskCacheAccessor> _osmCacheAccessor;
    std::shared_ptr<CesiumAsync::IAssetAccessor> _assetAccessor;
    std::shared_ptr<CesiumUtility::CreditSystem> _creditSystem;
    std::shared_ptr<Cesium3DTilesSelection::IPrepareRendererResources> _rendererResources;

    std::unique_ptr<Cesium3DTilesSelection::Tileset> _tileset;
    CesiumUtility::IntrusivePointer<CesiumRasterOverlays::RasterOverlay> _activeOverlay;
    CesiumUtility::IntrusivePointer<CesiumRasterOverlays::RasterOverlay> _secondaryOverlay;
    const Cesium3DTilesSelection::ViewUpdateResult* _lastResult = nullptr;

    ImageryProviderType _activeImageryType = ImageryProviderType::OpenStreetMap;
    SecondaryOverlayType _secondaryOverlayType = SecondaryOverlayType::None;
    std::string _ionAccessToken;
    int64_t _ionImageryAssetId = 2;

    double _maxScreenSpaceError = 16.0;
    std::string _sourceLabel;
    mutable std::mutex _errorMutex;
    std::string _lastError;
};
