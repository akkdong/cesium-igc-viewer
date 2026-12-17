#include "core/TerrainEngine.hpp"

#include <Cesium3DTilesSelection/TilesetLoadFailureDetails.h>
#include <CesiumRasterOverlays/IonRasterOverlay.h>
#include <CesiumRasterOverlays/UrlTemplateRasterOverlay.h>

#include <spdlog/spdlog.h>

#include <algorithm>

namespace fs = std::filesystem;

namespace {

std::string dirToFileUrlPrefix(const fs::path& dir) {
    std::error_code ec;
    fs::path absPath = fs::absolute(dir, ec);
    std::string p = (ec ? dir : absPath).generic_string();
    if (!p.empty() && p.back() == '/') {
        p.pop_back();
    }
    if (!p.empty() && p[0] == '/') {
        return "file://" + p;
    }
    return "file:///" + p;
}

} // namespace

TerrainEngine::TerrainEngine(
    std::shared_ptr<Cesium3DTilesSelection::IPrepareRendererResources> rendererResources,
    fs::path dataRootDir)
    : _dataRootDir(std::move(dataRootDir)),
      _ionCacheDbPath(_dataRootDir / "cache" / "cesium-ion-cache.sqlite"),
      _osmImageryDir(_dataRootDir / "imagery"),
      _taskProcessor(std::make_shared<ThreadPoolTaskProcessor>()),
      _asyncSystem(_taskProcessor),
      _creditSystem(std::make_shared<CesiumUtility::CreditSystem>()),
      _rendererResources(std::move(rendererResources)) {
    std::error_code ec;
    fs::create_directories(_ionCacheDbPath.parent_path(), ec);
    fs::create_directories(_osmImageryDir / "osm", ec);
    fs::create_directories(_osmImageryDir / "esri", ec);

    CesiumCurl::CurlAssetAccessorOptions curlOptions;
    curlOptions.userAgent = "CesiumWxViewer/1.0 (cesium-native)";
    auto curlAccessor = std::make_shared<CesiumCurl::CurlAssetAccessor>(curlOptions);

    // Layer 1: SQLite cache for Cesium Ion terrain / imagery / remote URLs
    _sqliteCache = std::make_shared<CesiumAsync::SqliteCache>(
        spdlog::default_logger(),
        _ionCacheDbPath.string(),
        32768);
    auto cachingAccessor = std::make_shared<CesiumAsync::CachingAssetAccessor>(
        spdlog::default_logger(),
        curlAccessor,
        _sqliteCache,
        10000);

    // Layer 2: Dedicated disk tile cache for OpenStreetMap -> data/imagery/osm/{z}/{x}/{y}.png
    _osmCacheAccessor = std::make_shared<OsmDiskCacheAccessor>(
        cachingAccessor,
        _osmImageryDir);
    _assetAccessor = _osmCacheAccessor;
}

TerrainEngine::~TerrainEngine() {
    unloadTileset();
}

Cesium3DTilesSelection::TilesetExternals TerrainEngine::makeExternals() {
    Cesium3DTilesSelection::TilesetExternals externals{
        _assetAccessor,
        _rendererResources,
        _asyncSystem,
        _creditSystem
    };
    return externals;
}

Cesium3DTilesSelection::TilesetOptions TerrainEngine::makeOptions() {
    Cesium3DTilesSelection::TilesetOptions options;
    options.maximumScreenSpaceError = _maxScreenSpaceError;
    options.maximumSimultaneousTileLoads = 20;
    options.preloadAncestors = true;
    options.preloadSiblings = true;
    options.forbidHoles = false;
    options.enableOcclusionCulling = false;
    options.contentOptions.generateMissingNormalsSmooth = true;
    options.loadErrorCallback = [this](const Cesium3DTilesSelection::TilesetLoadFailureDetails& details) {
        recordError(details.message);
        spdlog::error("Tileset load error: {}", details.message);
    };
    return options;
}

void TerrainEngine::applyActiveOverlay() {
    if (!_tileset) {
        return;
    }

    if (_activeOverlay) {
        _tileset->getOverlays().remove(_activeOverlay);
        _activeOverlay = nullptr;
    }
    if (_secondaryOverlay) {
        _tileset->getOverlays().remove(_secondaryOverlay);
        _secondaryOverlay = nullptr;
    }

    CesiumRasterOverlays::RasterOverlayOptions overlayOptions;
    overlayOptions.loadErrorCallback = [](const CesiumRasterOverlays::RasterOverlayLoadFailureDetails& details) {
        spdlog::warn("Raster overlay error: {}", details.message);
    };

    if (_activeImageryType != ImageryProviderType::None) {
        switch (_activeImageryType) {
            case ImageryProviderType::IonBingAerial: {
                if (!_ionAccessToken.empty()) {
                    _activeOverlay = new CesiumRasterOverlays::IonRasterOverlay(
                        "Cesium Ion Imagery",
                        _ionImageryAssetId,
                        _ionAccessToken,
                        overlayOptions);
                    _tileset->getOverlays().add(_activeOverlay.get());
                }
                break;
            }
            case ImageryProviderType::OpenStreetMap: {
                CesiumRasterOverlays::UrlTemplateRasterOverlayOptions osmOptions;
                osmOptions.minimumLevel = 0;
                osmOptions.maximumLevel = 19;
                osmOptions.tileWidth = 256;
                osmOptions.tileHeight = 256;
                osmOptions.credit = "OpenStreetMap contributors";

                _activeOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
                    "OpenStreetMap",
                    "https://tile.openstreetmap.org/{z}/{x}/{reverseY}.png",
                    {},
                    osmOptions,
                    overlayOptions);
                _tileset->getOverlays().add(_activeOverlay.get());
                break;
            }
            case ImageryProviderType::EsriWorldImagery: {
                CesiumRasterOverlays::UrlTemplateRasterOverlayOptions esriOptions;
                esriOptions.minimumLevel = 0;
                esriOptions.maximumLevel = 18;
                esriOptions.tileWidth = 256;
                esriOptions.tileHeight = 256;
                esriOptions.credit = "Esri, Maxar, Earthstar Geographics";

                _activeOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
                    "Esri World Imagery",
                    "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{reverseY}/{x}",
                    {},
                    esriOptions,
                    overlayOptions);
                _tileset->getOverlays().add(_activeOverlay.get());
                break;
            }
            case ImageryProviderType::LocalImagery: {
                CesiumRasterOverlays::UrlTemplateRasterOverlayOptions localOptions;
                localOptions.minimumLevel = 0;
                localOptions.maximumLevel = 19;
                localOptions.tileWidth = 256;
                localOptions.tileHeight = 256;
                localOptions.credit = "Local Cached OSM Imagery";

                const std::string localUrl =
                    dirToFileUrlPrefix(_osmImageryDir / "osm") + "/{z}/{x}/{reverseY}.png";
                _activeOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
                    "Local OSM Imagery",
                    localUrl,
                    {},
                    localOptions,
                    overlayOptions);
                _tileset->getOverlays().add(_activeOverlay.get());
                break;
            }
            case ImageryProviderType::LocalEsriImagery: {
                CesiumRasterOverlays::UrlTemplateRasterOverlayOptions localOptions;
                localOptions.minimumLevel = 0;
                localOptions.maximumLevel = 18;
                localOptions.tileWidth = 256;
                localOptions.tileHeight = 256;
                localOptions.credit = "Local Cached Esri Satellite";

                const std::string localUrl =
                    dirToFileUrlPrefix(_osmImageryDir / "esri") + "/{z}/{x}/{reverseY}.jpg";
                _activeOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
                    "Local Esri Imagery",
                    localUrl,
                    {},
                    localOptions,
                    overlayOptions);
                _tileset->getOverlays().add(_activeOverlay.get());
                break;
            }
            case ImageryProviderType::None:
            default:
                break;
        }
    }

    // Secondary blended raster overlay (Layer 2)
    if (_secondaryOverlayType == SecondaryOverlayType::EsriPlaceLabels) {
        CesiumRasterOverlays::UrlTemplateRasterOverlayOptions labelOptions;
        labelOptions.minimumLevel = 0;
        labelOptions.maximumLevel = 18;
        labelOptions.tileWidth = 256;
        labelOptions.tileHeight = 256;
        labelOptions.credit = "Esri Reference Labels";

        _secondaryOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
            "Esri Place Labels",
            "https://server.arcgisonline.com/ArcGIS/rest/services/Reference/World_Boundaries_and_Places/MapServer/tile/{z}/{reverseY}/{x}",
            {},
            labelOptions,
            overlayOptions);
        _tileset->getOverlays().add(_secondaryOverlay.get());
    } else if (_secondaryOverlayType == SecondaryOverlayType::OpenStreetMapTranslucent) {
        CesiumRasterOverlays::UrlTemplateRasterOverlayOptions osmOptions;
        osmOptions.minimumLevel = 0;
        osmOptions.maximumLevel = 19;
        osmOptions.tileWidth = 256;
        osmOptions.tileHeight = 256;
        osmOptions.credit = "OpenStreetMap Overlay";

        _secondaryOverlay = new CesiumRasterOverlays::UrlTemplateRasterOverlay(
            "OSM Translucent Overlay",
            "https://tile.openstreetmap.org/{z}/{x}/{reverseY}.png",
            {},
            osmOptions,
            overlayOptions);
        _tileset->getOverlays().add(_secondaryOverlay.get());
    }
}

void TerrainEngine::setImageryOverlay(ImageryProviderType imageryType) {
    _activeImageryType = imageryType;
    applyActiveOverlay();
}

void TerrainEngine::setSecondaryOverlay(SecondaryOverlayType type) {
    _secondaryOverlayType = type;
    applyActiveOverlay();
}

void TerrainEngine::requestTerrainHeight(
    double lonDeg,
    double latDeg,
    std::function<void(double heightMeters)> callback) {
    if (!_tileset || !callback) {
        return;
    }
    const std::vector<CesiumGeospatial::Cartographic> pts{
        CesiumGeospatial::Cartographic::fromDegrees(lonDeg, latDeg, 0.0)
    };
    _tileset->sampleHeightMostDetailed(pts).thenInMainThread(
        [cb = std::move(callback)](Cesium3DTilesSelection::SampleHeightResult&& result) {
            if (!result.positions.empty() && result.sampleSuccess.size() == result.positions.size() &&
                result.sampleSuccess[0]) {
                cb(result.positions[0].height);
            }
        });
}

void TerrainEngine::setIonCredentials(const std::string& ionAccessToken, int64_t ionImageryAssetId) {
    _ionAccessToken = ionAccessToken;
    _ionImageryAssetId = ionImageryAssetId;
}

void TerrainEngine::clearIonCache() {
    if (_sqliteCache) {
        _sqliteCache->clearAll();
    }
}

void TerrainEngine::loadIonTileset(
    int64_t terrainAssetId,
    const std::string& ionAccessToken,
    ImageryProviderType imageryType,
    int64_t ionImageryAssetId) {
    unloadTileset();
    recordError("");

    _ionAccessToken = ionAccessToken;
    _ionImageryAssetId = ionImageryAssetId;
    _activeImageryType = imageryType;

    _sourceLabel = "Cesium Ion Asset #" + std::to_string(terrainAssetId);
    _tileset = std::make_unique<Cesium3DTilesSelection::Tileset>(
        makeExternals(),
        terrainAssetId,
        ionAccessToken,
        makeOptions());

    applyActiveOverlay();
}

void TerrainEngine::loadUrlTileset(const std::string& url, ImageryProviderType imageryType) {
    unloadTileset();
    recordError("");

    _activeImageryType = imageryType;
    _sourceLabel = url;
    _tileset = std::make_unique<Cesium3DTilesSelection::Tileset>(
        makeExternals(),
        url,
        makeOptions());

    applyActiveOverlay();
}

void TerrainEngine::unloadTileset() {
    _lastResult = nullptr;
    _activeOverlay = nullptr;
    _secondaryOverlay = nullptr;
    if (_tileset) {
        auto future = _tileset->getAsyncDestructionCompleteEvent();
        _tileset.reset();
        // Pump main-thread tasks briefly so queued frees can finish cleanly
        for (int i = 0; i < 64 && !future.isReady(); ++i) {
            _asyncSystem.dispatchMainThreadTasks();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    }
    _sourceLabel.clear();
}

void TerrainEngine::setMaximumScreenSpaceError(double sse) {
    _maxScreenSpaceError = sse;
    if (_tileset) {
        _tileset->getOptions().maximumScreenSpaceError = sse;
    }
}

const Cesium3DTilesSelection::ViewUpdateResult* TerrainEngine::update(
    const GlobeCamera& camera,
    float deltaTimeSeconds) {
    _asyncSystem.dispatchMainThreadTasks();

    if (!_tileset) {
        _lastResult = nullptr;
        return nullptr;
    }

    const std::vector<Cesium3DTilesSelection::ViewState> frustums{
        camera.toCesiumViewState()
    };

    _lastResult = &_tileset->updateViewGroup(
        _tileset->getDefaultViewGroup(),
        frustums,
        deltaTimeSeconds);
    _tileset->loadTiles();

    return _lastResult;
}

TerrainStats TerrainEngine::getStats() const {
    TerrainStats stats;
    stats.hasTileset = (_tileset != nullptr);
    stats.sourceLabel = _sourceLabel;
    if (_osmCacheAccessor) {
        stats.osmCacheHits = _osmCacheAccessor->getDiskHitCount();
        stats.osmCacheWrites = _osmCacheAccessor->getDiskWriteCount();
    }
    {
        std::lock_guard<std::mutex> lock(_errorMutex);
        stats.lastError = _lastError;
    }
    if (_tileset) {
        stats.tilesLoaded = _tileset->getNumberOfTilesLoaded();
        stats.loadProgress = _tileset->computeLoadProgress();
    }
    if (_lastResult) {
        stats.tilesRendered = static_cast<int32_t>(_lastResult->tilesToRenderThisFrame.size());
        stats.workerQueue = _lastResult->workerThreadTileLoadQueueLength;
        stats.mainQueue = _lastResult->mainThreadTileLoadQueueLength;
    }
    return stats;
}

void TerrainEngine::recordError(const std::string& message) {
    std::lock_guard<std::mutex> lock(_errorMutex);
    _lastError = message;
}
