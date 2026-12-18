#pragma once

#include "core/GlobeCamera.hpp"
#include "core/IgcTrack.hpp"

#include <Cesium3DTilesSelection/ViewUpdateResult.h>
#include <glad/glad.h>
#include <glm/vec3.hpp>

#include <vector>

enum class TrackColorMode {
    Altitude = 0,
    ClimbRate = 1,
    ByTrack = 2
};

enum class FutureTrackMode {
    On = 0,
    Dimmed = 1,
    Off = 2
};

struct RenderSettings {
    bool wireframe = false;
    bool enableLighting = true;
    bool enableFog = true;
    bool elevationColorFallback = true;
    bool showReferenceGlobe = true;
    bool showIgcTrack = true;
    bool showTrackCurtain = true;
    bool showGliderDropLine = true;
    float secondaryOverlayAlpha = 0.85f;
    float terrainExaggeration = 1.0f;
    TrackColorMode trackColorMode = TrackColorMode::Altitude;
    FutureTrackMode futureTrackMode = FutureTrackMode::On;
};

struct GliderMarkerPose {
    glm::dvec3 ecef{0.0};
    double headingDeg = 0.0;
    glm::vec3 color{1.0f, 0.9f, 0.2f};
    bool isPrimary = false;
};

class TerrainRenderer {
public:
    TerrainRenderer() = default;
    ~TerrainRenderer();

    TerrainRenderer(const TerrainRenderer&) = delete;
    TerrainRenderer& operator=(const TerrainRenderer&) = delete;

    bool initialize();
    void shutdown();

    void setIgcTracks(const std::vector<IgcTrack>& tracks);
    void updateTrackTimelineOffsets(const std::vector<IgcTrack>& tracks);
    void clearIgcTracks();

    void render(
        const GlobeCamera& camera,
        const Cesium3DTilesSelection::ViewUpdateResult* viewResult,
        const RenderSettings& settings,
        const std::vector<GliderMarkerPose>& gliderMarkers = {},
        double currentTimeSeconds = 0.0);

private:
    struct GpuTrackData {
        glm::dvec3 originEcef{0.0};
        glm::vec3 trackColor{1.0f, 0.78f, 0.14f};
        double timelineOffsetSeconds = 0.0;

        GLuint lineVao = 0;
        GLuint lineVbo = 0;
        GLsizei lineVertexCount = 0;

        GLuint curtainVao = 0;
        GLuint curtainVbo = 0;
        GLsizei curtainVertexCount = 0;

        GLuint markerVao = 0;
        GLuint markerVbo = 0;
        GLsizei markerLineVertexCount = 0;
        GLsizei markerPointOffset = 0;
        GLsizei markerPointCount = 0;
    };

    bool createTerrainShader();
    bool createGlobeShader();
    bool createTrackShader();
    void createReferenceEllipsoidGeometry();
    void createGliderGeometry();
    void renderReferenceGlobe(const GlobeCamera& camera, bool tilesPresent);
    void renderIgcTracks(
        const GlobeCamera& camera,
        const RenderSettings& settings,
        double currentTimeSeconds);
    void renderGliderMarkers(
        const GlobeCamera& camera,
        const RenderSettings& settings,
        const std::vector<GliderMarkerPose>& markers);

    bool _initialized = false;

    // Terrain shader + uniform locations
    GLuint _terrainProgram = 0;
    GLint _uMvp = -1;
    GLint _uProjView = -1;
    GLint _uModelRte = -1;
    GLint _uNormalMat = -1;
    GLint _uModelToEcefOffset = -1;
    GLint _uVerticalExaggeration = -1;
    GLint _uLightDir = -1;
    GLint _uBaseColor = -1;
    GLint _uHasBaseTex = -1;
    GLint _uBaseTex = -1;
    GLint _uHasOverlayTex = -1;
    GLint _uOverlayTex = -1;
    GLint _uOverlayTranslation = -1;
    GLint _uOverlayScale = -1;
    GLint _uHasOverlayTex1 = -1;
    GLint _uOverlayTex1 = -1;
    GLint _uOverlayTranslation1 = -1;
    GLint _uOverlayScale1 = -1;
    GLint _uOverlay1Alpha = -1;
    GLint _uEnableLighting = -1;
    GLint _uEnableFog = -1;
    GLint _uCameraAlt = -1;
    GLint _uElevationColor = -1;

    // Reference WGS84 globe shader & buffers
    GLuint _globeProgram = 0;
    GLint _uGlobeMvp = -1;
    GLint _uGlobeColor = -1;
    GLint _uGlobeLightDir = -1;
    GLint _uGlobeUseLighting = -1;

    GLuint _sphereVao = 0;
    GLuint _sphereVbo = 0;
    GLuint _sphereEbo = 0;
    GLsizei _sphereIndexCount = 0;

    GLuint _gridVao = 0;
    GLuint _gridVbo = 0;
    GLsizei _gridVertexCount = 0;

    // IGC 3D flight track shader & multi-track GPU buffers
    GLuint _trackProgram = 0;
    GLint _uTrackMvp = -1;
    GLint _uTrackColorMode = -1;
    GLint _uTrackSolidColor = -1;
    GLint _uTrackAlpha = -1;
    GLint _uTrackCurrentTime = -1;
    GLint _uTrackFutureMode = -1;

    std::vector<GpuTrackData> _gpuTracks;

    // 3D Glider marker mesh (local ENU meters, nose along +Y North)
    GLuint _gliderVao = 0;
    GLuint _gliderVbo = 0;
    GLsizei _gliderTriCount = 0;
    GLsizei _gliderDropLineOffset = 0;
};
