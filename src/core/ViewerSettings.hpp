#pragma once

#include "core/TerrainEngine.hpp"

#include <cstdint>
#include <filesystem>
#include <string>

enum class TerrainSourceType {
    LocalKoreaSrtm = 0,
    CesiumIon = 1,
    CustomUrl = 2
};

enum class CameraFollowMode {
    Free = 0,
    FollowOrbit = 1,
    Chase = 2,
    Pilot = 3
};

struct ViewerSettings {
    int terrainSource = static_cast<int>(TerrainSourceType::LocalKoreaSrtm);
    int64_t ionTerrainAssetId = 1;
    std::string customTerrainUrl;

    int overlayType = static_cast<int>(ImageryProviderType::OpenStreetMap);
    int secondaryOverlayType = static_cast<int>(SecondaryOverlayType::None);
    double maxScreenSpaceError = 16.0;

    bool wireframe = false;
    bool enableLighting = true;
    bool enableFog = true;
    bool elevationColorFallback = true;
    bool showReferenceGlobe = true;
    bool showIgcTrack = true;
    bool showTrackCurtain = true;
    bool showGliderDropLine = true;
    int trackColorMode = 0;
    int futureTrackMode = 0;
    int cameraFollowMode = static_cast<int>(CameraFollowMode::Free);
    double altitudeOffsetMeters = 0.0;
    double terrainExaggeration = 1.0;
    double flightHeightRatio = 1.0;

    bool hasCamera = false;
    double cameraLonDeg = 127.8;
    double cameraLatDeg = 36.4;
    double cameraRangeMeters = 520000.0;
    double cameraHeadingDeg = 0.0;
    double cameraPitchDeg = 52.0;

    bool hasWindowPos = false;
    int windowX = 100;
    int windowY = 80;
    int windowWidth = 1280;
    int windowHeight = 820;
    bool windowMaximized = false;

    bool hasFlightWinRect = false;
    int flightWinX = 140;
    int flightWinY = 620;
    int flightWinWidth = 860;
    int flightWinHeight = 250;
    bool flightWinCollapsed = false;

    std::string ionAccessToken;
};

bool loadViewerSettings(const std::filesystem::path& filePath, ViewerSettings& outSettings);
bool saveViewerSettings(const std::filesystem::path& filePath, const ViewerSettings& settings);
