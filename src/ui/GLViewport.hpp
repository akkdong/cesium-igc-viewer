#pragma once

#include "core/GlobeCamera.hpp"
#include "core/IgcTrack.hpp"
#include "core/TerrainEngine.hpp"
#include "core/ViewerSettings.hpp"
#include "render/GLRendererResources.hpp"
#include "render/TerrainRenderer.hpp"
#include "render/VideoRecorder.hpp"

#include <wx/glcanvas.h>
#include <wx/timer.h>

#include <chrono>
#include <memory>
#include <string>
#include <vector>

class GLViewport final : public wxGLCanvas {
public:
    explicit GLViewport(wxWindow* parent);
    ~GLViewport() override;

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
    ImageryProviderType getImageryOverlay() const;
    void setSecondaryOverlay(SecondaryOverlayType type);
    SecondaryOverlayType getSecondaryOverlay() const;
    void setIonCredentials(const std::string& ionAccessToken, int64_t ionImageryAssetId = 2);
    bool hasIonToken() const;
    void clearIonCache();
    std::string getIonCacheDbPath() const;
    std::string getOsmImageryDir() const;

    // Multi-IGC track management & playback
    bool loadIgcTrack(const std::string& filePath, bool append, std::string& outError);
    void clearIgcTracks();
    void focusOnIgcTracks();

    const std::vector<IgcTrack>& getIgcTracks() const { return _igcTracks; }
    size_t getActiveTrackIndex() const { return _activeTrackIndex; }
    void setActiveTrackIndex(size_t index);

    void setPlaying(bool playing);
    bool isPlaying() const { return _isPlaying; }
    void setPlaybackSpeed(double speedMultiplier) { _playbackSpeed = speedMultiplier; }
    void setPlaybackTime(double timeSeconds);
    double getPlaybackTime() const { return _playbackTime; }
    double getMaxTrackDuration() const;

    void setTrackSyncMode(TrackSyncMode mode);
    TrackSyncMode getTrackSyncMode() const { return _trackSyncMode; }
    double getTimelineBaseUtcSeconds() const { return _timelineBaseUtcSeconds; }

    void setCameraFollowMode(CameraFollowMode mode);
    CameraFollowMode getCameraFollowMode() const { return _cameraFollowMode; }

    void setHeadingLocked(bool locked) { _headingLocked = locked; }
    bool isHeadingLocked() const { return _headingLocked; }

    void setAltitudeOffsetMeters(double offsetMeters);
    double getAltitudeOffsetMeters() const { return _altitudeOffsetMeters; }

    void setTerrainExaggeration(double scale);
    double getTerrainExaggeration() const { return static_cast<double>(_renderSettings.terrainExaggeration); }

    void setFlightHeightRatio(double ratio);
    double getFlightHeightRatio() const { return _flightHeightRatio; }

    IgcSample getActiveSample() const;

    void flyTo(
        double lonDeg,
        double latDeg,
        double targetHeightMeters,
        double rangeMeters,
        double headingDeg = 0.0,
        double pitchDeg = 35.0,
        bool animate = true);

    RenderSettings& renderSettings() { return _renderSettings; }
    const RenderSettings& renderSettings() const { return _renderSettings; }

    void setMaximumScreenSpaceError(double sse);
    double getMaximumScreenSpaceError() const;

    const GlobeCamera& getCamera() const { return _camera; }
    TerrainStats getStats() const;
    double getFps() const { return _fps; }

    // Video capture (up to 30 fps H.264 MP4)
    bool startRecording(const std::filesystem::path& outputPath, std::string& outError, int maxFps = 30);
    void stopRecording();
    bool isRecording() const { return _recorder.isRecording(); }
    uint64_t getRecordedFrameCount() const { return _recorder.getEncodedFrameCount(); }
    double getRecordingElapsedSeconds() const;
    std::string getRecordingPath() const { return _recorder.getOutputPath().string(); }

private:
    struct FlyToState {
        bool active = false;
        double elapsed = 0.0;
        double duration = 0.65;
        double startLon = 0.0, startLat = 0.0, startHeight = 0.0, startLogRange = 0.0, startHdg = 0.0, startPitch = 0.0;
        double endLon = 0.0, endLat = 0.0, endHeight = 0.0, endLogRange = 0.0, endHdg = 0.0, endPitch = 0.0;
    };

    static wxGLAttributes makeDisplayAttributes();
    bool ensureGlInitialized();
    void updateCameraFollow(float dtSeconds);
    void updateFlyTo(float dtSeconds);
    void updateTerrainCollision(float dtSeconds);
    void recomputeTrackTimelineOffsets();

    void onPaint(wxPaintEvent& event);
    void onEraseBackground(wxEraseEvent& event);
    void onSize(wxSizeEvent& event);
    void onTimer(wxTimerEvent& event);

    void onLeftDown(wxMouseEvent& event);
    void onLeftUp(wxMouseEvent& event);
    void onRightDown(wxMouseEvent& event);
    void onRightUp(wxMouseEvent& event);
    void onMiddleDown(wxMouseEvent& event);
    void onMiddleUp(wxMouseEvent& event);
    void onMouseMove(wxMouseEvent& event);
    void onMouseWheel(wxMouseEvent& event);
    void onMouseCaptureLost(wxMouseCaptureLostEvent& event);

    std::unique_ptr<wxGLContext> _glContext;
    bool _glReady = false;

    std::shared_ptr<GLRendererResources> _rendererResources;
    std::unique_ptr<TerrainEngine> _engine;
    TerrainRenderer _renderer;
    GlobeCamera _camera;
    RenderSettings _renderSettings;

    std::vector<IgcTrack> _igcTracks;
    bool _tracksDirty = false;
    size_t _activeTrackIndex = 0;

    bool _isPlaying = false;
    double _playbackTime = 0.0;
    double _playbackSpeed = 15.0;
    TrackSyncMode _trackSyncMode = TrackSyncMode::RealTime;
    double _timelineBaseUtcSeconds = 0.0;
    CameraFollowMode _cameraFollowMode = CameraFollowMode::Free;
    bool _headingLocked = false;
    bool _headingInitialized = false;
    double _smoothedHeadingDeg = 0.0;
    double _pilotYawOffsetDeg = 0.0;
    double _pilotPitchOffsetDeg = 0.0;
    double _pilotFovDeg = 60.0;
    double _altitudeOffsetMeters = 0.0;
    double _flightHeightRatio = 1.0;

    wxTimer _frameTimer;
    std::chrono::steady_clock::time_point _lastFrameTime;
    double _fps = 0.0;
    int _frameCounter = 0;
    double _fpsAccumSeconds = 0.0;

    bool _draggingLeft = false;
    bool _draggingOrbit = false;
    wxPoint _lastMousePos;

    FlyToState _flyTo;
    double _groundHeightUnderCamera = 0.0;
    bool _hasGroundHeight = false;
    bool _heightQueryInFlight = false;
    double _heightQueryCooldown = 0.0;

    VideoRecorder _recorder;
    std::chrono::steady_clock::time_point _recordStartTime;
    double _nextCaptureSec = 0.0;
};
