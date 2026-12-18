#include "ui/GLViewport.hpp"
#include "core/AppPaths.hpp"

#include <CesiumUtility/Math.h>
#include <glad/glad.h>
#include <wx/dcclient.h>

#include <algorithm>
#include <filesystem>

namespace {
constexpr int kFrameTimerId = 1001;
} // namespace

wxGLAttributes GLViewport::makeDisplayAttributes() {
    wxGLAttributes msaaAttrs;
    msaaAttrs.PlatformDefaults().RGBA().DoubleBuffer().Depth(24).Stencil(8).SampleBuffers(1).Samplers(4).EndList();
    if (wxGLCanvas::IsDisplaySupported(msaaAttrs)) {
        return msaaAttrs;
    }
    wxGLAttributes attrs;
    attrs.PlatformDefaults().RGBA().DoubleBuffer().Depth(24).Stencil(8).EndList();
    return attrs;
}

GLViewport::GLViewport(wxWindow* parent)
    : wxGLCanvas(parent, makeDisplayAttributes(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE),
      _rendererResources(std::make_shared<GLRendererResources>()),
      _engine(std::make_unique<TerrainEngine>(_rendererResources, AppPaths::getDataDir())),
      _frameTimer(this, kFrameTimerId),
      _lastFrameTime(std::chrono::steady_clock::now()) {
    wxGLContextAttrs ctxAttrs;
    ctxAttrs.CoreProfile().OGLVersion(3, 3).EndList();
    _glContext = std::make_unique<wxGLContext>(this, nullptr, &ctxAttrs);
    if (!_glContext->IsOK()) {
        _glContext = std::make_unique<wxGLContext>(this);
    }

    Bind(wxEVT_PAINT, &GLViewport::onPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, &GLViewport::onEraseBackground, this);
    Bind(wxEVT_SIZE, &GLViewport::onSize, this);
    Bind(wxEVT_TIMER, &GLViewport::onTimer, this, kFrameTimerId);

    Bind(wxEVT_LEFT_DOWN, &GLViewport::onLeftDown, this);
    Bind(wxEVT_LEFT_UP, &GLViewport::onLeftUp, this);
    Bind(wxEVT_RIGHT_DOWN, &GLViewport::onRightDown, this);
    Bind(wxEVT_RIGHT_UP, &GLViewport::onRightUp, this);
    Bind(wxEVT_MIDDLE_DOWN, &GLViewport::onMiddleDown, this);
    Bind(wxEVT_MIDDLE_UP, &GLViewport::onMiddleUp, this);
    Bind(wxEVT_MOTION, &GLViewport::onMouseMove, this);
    Bind(wxEVT_MOUSEWHEEL, &GLViewport::onMouseWheel, this);
    Bind(wxEVT_MOUSE_CAPTURE_LOST, &GLViewport::onMouseCaptureLost, this);

    _frameTimer.Start(16);
}

GLViewport::~GLViewport() {
    _frameTimer.Stop();
    stopRecording();
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    if (_engine) {
        _engine->unloadTileset();
        _engine.reset();
    }
    if (_glReady) {
        _renderer.shutdown();
    }
}

bool GLViewport::ensureGlInitialized() {
    if (_glReady) {
        return true;
    }
    if (!_glContext || !_glContext->IsOK() || !IsShownOnScreen()) {
        return false;
    }

    SetCurrent(*_glContext);
    if (!gladLoadGL()) {
        return false;
    }

    const wxSize sz = GetClientSize() * GetContentScaleFactor();
    _camera.setViewportSize(sz.GetWidth(), sz.GetHeight());

    _glReady = _renderer.initialize();
    if (_glReady && _tracksDirty) {
        _renderer.setIgcTracks(_igcTracks);
        _tracksDirty = false;
    }
    return _glReady;
}

void GLViewport::loadIonTileset(
    int64_t terrainAssetId,
    const std::string& ionAccessToken,
    ImageryProviderType imageryType,
    int64_t ionImageryAssetId) {
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    _engine->loadIonTileset(terrainAssetId, ionAccessToken, imageryType, ionImageryAssetId);
    Refresh(false);
}

void GLViewport::loadUrlTileset(const std::string& url, ImageryProviderType imageryType) {
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    _engine->loadUrlTileset(url, imageryType);
    Refresh(false);
}

void GLViewport::unloadTileset() {
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    _engine->unloadTileset();
    Refresh(false);
}

void GLViewport::setImageryOverlay(ImageryProviderType imageryType) {
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    _engine->setImageryOverlay(imageryType);
    Refresh(false);
}

ImageryProviderType GLViewport::getImageryOverlay() const {
    return _engine->getImageryOverlay();
}

void GLViewport::setSecondaryOverlay(SecondaryOverlayType type) {
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
    }
    _renderSettings.secondaryOverlayAlpha =
        (type == SecondaryOverlayType::OpenStreetMapTranslucent) ? 0.45f : 0.92f;
    _engine->setSecondaryOverlay(type);
    Refresh(false);
}

SecondaryOverlayType GLViewport::getSecondaryOverlay() const {
    return _engine->getSecondaryOverlay();
}

void GLViewport::setIonCredentials(const std::string& ionAccessToken, int64_t ionImageryAssetId) {
    _engine->setIonCredentials(ionAccessToken, ionImageryAssetId);
}

bool GLViewport::hasIonToken() const {
    return _engine->hasIonToken();
}

void GLViewport::clearIonCache() {
    _engine->clearIonCache();
}

std::string GLViewport::getIonCacheDbPath() const {
    return _engine->getIonCacheDbPath().string();
}

std::string GLViewport::getOsmImageryDir() const {
    return _engine->getOsmImageryDir().string();
}

bool GLViewport::loadIgcTrack(const std::string& filePath, bool append, std::string& outError) {
    IgcTrack track;
    if (!loadIgcFile(filePath, track, outError)) {
        return false;
    }

    if (!append) {
        _igcTracks.clear();
        _activeTrackIndex = 0;
        _playbackTime = 0.0;
        _isPlaying = false;
    }

    track.trackColor = getTrackPaletteColor(_igcTracks.size());
    const double combinedScale = static_cast<double>(_renderSettings.terrainExaggeration) * _flightHeightRatio;
    if (_altitudeOffsetMeters != 0.0 || std::abs(combinedScale - 1.0) > 1e-4) {
        track.applyAltitudeTransform(_altitudeOffsetMeters, combinedScale);
    }

    // Auto-select sync mode when combining multiple tracks:
    // if time-of-day windows overlap -> RealTime (UTC), otherwise -> Takeoff (00:00)
    if (_igcTracks.size() >= 1) {
        double existingMinStart = _igcTracks.front().startUtcSeconds;
        double existingMaxEnd = _igcTracks.front().endUtcSeconds;
        for (const auto& existing : _igcTracks) {
            existingMinStart = std::min(existingMinStart, existing.startUtcSeconds);
            existingMaxEnd = std::max(existingMaxEnd, existing.endUtcSeconds);
        }
        const bool overlaps =
            (track.startUtcSeconds <= existingMaxEnd) && (track.endUtcSeconds >= existingMinStart);
        _trackSyncMode = overlaps ? TrackSyncMode::RealTime : TrackSyncMode::Takeoff;
    }

    _igcTracks.push_back(std::move(track));
    recomputeTrackTimelineOffsets();

    if (_igcTracks.size() > 1) {
        _renderSettings.trackColorMode = TrackColorMode::ByTrack;
    }

    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
        _renderer.setIgcTracks(_igcTracks);
        _tracksDirty = false;
    } else {
        _tracksDirty = true;
    }

    focusOnIgcTracks();
    return true;
}

void GLViewport::clearIgcTracks() {
    _igcTracks.clear();
    _tracksDirty = false;
    _activeTrackIndex = 0;
    _isPlaying = false;
    _playbackTime = 0.0;
    _timelineBaseUtcSeconds = 0.0;
    _cameraFollowMode = CameraFollowMode::Free;
    _camera.setVerticalFovDegrees(60.0);
    _headingInitialized = false;
    _pilotYawOffsetDeg = 0.0;
    _pilotPitchOffsetDeg = 0.0;
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
        _renderer.clearIgcTracks();
    }
    Refresh(false);
}

void GLViewport::focusOnIgcTracks() {
    if (_igcTracks.empty()) {
        return;
    }
    const IgcCameraView cam = computeCombinedIgcCamera(_igcTracks);
    flyTo(
        cam.lonDeg,
        cam.latDeg,
        cam.targetHeightMeters,
        cam.rangeMeters,
        cam.headingDeg,
        cam.pitchDeg);
}

void GLViewport::setActiveTrackIndex(size_t index) {
    if (index < _igcTracks.size()) {
        _activeTrackIndex = index;
        _headingInitialized = false;
        if (_cameraFollowMode != CameraFollowMode::Free) {
            updateCameraFollow(0.0f);
        }
        Refresh(false);
    }
}

void GLViewport::setPlaying(bool playing) {
    if (_igcTracks.empty()) {
        _isPlaying = false;
        return;
    }
    if (playing && _playbackTime >= getMaxTrackDuration() - 0.1) {
        _playbackTime = 0.0;
        _headingInitialized = false;
    }
    _isPlaying = playing;
}

void GLViewport::setPlaybackTime(double timeSeconds) {
    _playbackTime = std::clamp(timeSeconds, 0.0, getMaxTrackDuration());
    _headingInitialized = false;
    if (_cameraFollowMode != CameraFollowMode::Free) {
        updateCameraFollow(0.0f);
    }
    Refresh(false);
}

double GLViewport::getMaxTrackDuration() const {
    double maxDur = 0.0;
    for (const auto& t : _igcTracks) {
        maxDur = std::max(maxDur, t.timelineOffsetSeconds + t.durationSeconds);
    }
    return maxDur;
}

void GLViewport::setTrackSyncMode(TrackSyncMode mode) {
    if (_trackSyncMode == mode) {
        return;
    }
    _trackSyncMode = mode;
    recomputeTrackTimelineOffsets();
    _playbackTime = std::clamp(_playbackTime, 0.0, getMaxTrackDuration());
    _headingInitialized = false;
    if (_cameraFollowMode != CameraFollowMode::Free) {
        updateCameraFollow(0.0f);
    }
    Refresh(false);
}

void GLViewport::recomputeTrackTimelineOffsets() {
    if (_igcTracks.empty()) {
        _timelineBaseUtcSeconds = 0.0;
        return;
    }

    if (_trackSyncMode == TrackSyncMode::RealTime) {
        double minUtc = _igcTracks.front().startUtcSeconds;
        for (const auto& t : _igcTracks) {
            minUtc = std::min(minUtc, t.startUtcSeconds);
        }
        _timelineBaseUtcSeconds = minUtc;
        for (auto& t : _igcTracks) {
            t.timelineOffsetSeconds = t.startUtcSeconds - minUtc;
        }
    } else {
        _timelineBaseUtcSeconds = 0.0;
        for (auto& t : _igcTracks) {
            t.timelineOffsetSeconds = 0.0;
        }
    }
    _renderer.updateTrackTimelineOffsets(_igcTracks);
}

void GLViewport::setCameraFollowMode(CameraFollowMode mode) {
    _cameraFollowMode = mode;
    _headingInitialized = false;
    _pilotYawOffsetDeg = 0.0;
    _pilotPitchOffsetDeg = 0.0;

    if (mode == CameraFollowMode::Pilot) {
        _camera.setVerticalFovDegrees(_pilotFovDeg);
    } else {
        _camera.setVerticalFovDegrees(60.0);
    }

    if (mode == CameraFollowMode::FollowOrbit && _camera.getRangeMeters() > 25000.0) {
        const IgcSample s = getActiveSample();
        if (s.valid) {
            _camera.lookAt(s.lonDeg, s.latDeg, s.altMeters, 6000.0, _camera.getHeadingDeg(), 30.0);
        }
    } else if (mode == CameraFollowMode::Chase) {
        const IgcSample s = getActiveSample();
        if (s.valid) {
            _camera.lookAt(s.lonDeg, s.latDeg, s.altMeters, 280.0, s.headingDeg, 18.0);
        }
    }

    if (mode != CameraFollowMode::Free) {
        updateCameraFollow(0.0f);
    }
    Refresh(false);
}

void GLViewport::setAltitudeOffsetMeters(double offsetMeters) {
    _altitudeOffsetMeters = offsetMeters;
    const double combinedScale = static_cast<double>(_renderSettings.terrainExaggeration) * _flightHeightRatio;
    for (auto& t : _igcTracks) {
        t.applyAltitudeTransform(_altitudeOffsetMeters, combinedScale);
    }
    if (_glReady && _glContext && IsShownOnScreen()) {
        SetCurrent(*_glContext);
        _renderer.setIgcTracks(_igcTracks);
        _tracksDirty = false;
    } else {
        _tracksDirty = true;
    }
    if (_cameraFollowMode != CameraFollowMode::Free) {
        updateCameraFollow(0.0f);
    }
    Refresh(false);
}

void GLViewport::setTerrainExaggeration(double scale) {
    _renderSettings.terrainExaggeration = static_cast<float>(std::clamp(scale, 0.5, 4.0));
    setAltitudeOffsetMeters(_altitudeOffsetMeters);
}

void GLViewport::setFlightHeightRatio(double ratio) {
    _flightHeightRatio = std::clamp(ratio, 0.5, 2.0);
    setAltitudeOffsetMeters(_altitudeOffsetMeters);
}

IgcSample GLViewport::getActiveSample() const {
    if (_activeTrackIndex < _igcTracks.size()) {
        return _igcTracks[_activeTrackIndex].sampleAtTimeline(_playbackTime);
    }
    return IgcSample{};
}

void GLViewport::updateCameraFollow(float dtSeconds) {
    if (_cameraFollowMode == CameraFollowMode::Free || _activeTrackIndex >= _igcTracks.size()) {
        return;
    }
    const IgcTrack& track = _igcTracks[_activeTrackIndex];
    const IgcSample s = track.sampleAtTimeline(_playbackTime);
    if (!s.valid) {
        return;
    }

    // Look-Ahead heading + angular-velocity-limited EMA smoothing for Chase & Pilot views
    if (_cameraFollowMode == CameraFollowMode::Chase || _cameraFollowMode == CameraFollowMode::Pilot) {
        const double lookAheadSec = std::clamp(_playbackSpeed * 1.2, 4.0, 45.0);
        const double targetHdg = track.computeLookAheadHeadingAtTimeline(_playbackTime, lookAheadSec);

        if (!_headingInitialized) {
            _smoothedHeadingDeg = targetHdg;
            _headingInitialized = true;
        } else if (!_headingLocked && dtSeconds > 0.0f) {
            const double diff = std::fmod(targetHdg - _smoothedHeadingDeg + 540.0, 360.0) - 180.0;
            const double alpha = 1.0 - std::exp(-static_cast<double>(dtSeconds) / 1.2);
            const double maxStep = 45.0 * static_cast<double>(dtSeconds);
            const double step = std::clamp(diff * alpha, -maxStep, maxStep);
            _smoothedHeadingDeg = std::fmod(_smoothedHeadingDeg + step + 360.0, 360.0);
        }
    }

    const double visualAlt = s.altMeters * track.altitudeScale;
    if (_cameraFollowMode == CameraFollowMode::FollowOrbit) {
        _camera.lookAt(
            s.lonDeg,
            s.latDeg,
            visualAlt,
            _camera.getRangeMeters(),
            _camera.getHeadingDeg(),
            _camera.getPitchDeg());
    } else if (_cameraFollowMode == CameraFollowMode::Chase) {
        const double chaseRange = std::clamp(_camera.getRangeMeters(), 80.0, 4000.0);
        const double chasePitch = std::clamp(_camera.getPitchDeg(), 8.0, 55.0);
        _camera.lookAt(
            s.lonDeg,
            s.latDeg,
            visualAlt,
            chaseRange,
            _smoothedHeadingDeg + _pilotYawOffsetDeg,
            chasePitch);
    } else if (_cameraFollowMode == CameraFollowMode::Pilot) {
        _camera.setFirstPersonPose(
            s.lonDeg,
            s.latDeg,
            visualAlt + 2.0,
            _smoothedHeadingDeg + _pilotYawOffsetDeg,
            std::clamp(12.0 + _pilotPitchOffsetDeg, -35.0, 65.0));
    }
}

void GLViewport::flyTo(
    double lonDeg,
    double latDeg,
    double targetHeightMeters,
    double rangeMeters,
    double headingDeg,
    double pitchDeg,
    bool animate) {
    if (!animate || !_glReady) {
        _flyTo.active = false;
        _camera.lookAt(lonDeg, latDeg, targetHeightMeters, rangeMeters, headingDeg, pitchDeg);
        Refresh(false);
        return;
    }

    _flyTo.active = true;
    _flyTo.elapsed = 0.0;
    _flyTo.duration = 0.65;
    _flyTo.startLon = _camera.getTargetLonDeg();
    _flyTo.startLat = _camera.getTargetLatDeg();
    _flyTo.startHeight = 0.0;
    _flyTo.startLogRange = std::log(std::max(50.0, _camera.getRangeMeters()));
    _flyTo.startHdg = _camera.getHeadingDeg();
    _flyTo.startPitch = _camera.getPitchDeg();

    _flyTo.endLon = lonDeg;
    _flyTo.endLat = latDeg;
    _flyTo.endHeight = targetHeightMeters;
    _flyTo.endLogRange = std::log(std::max(50.0, rangeMeters));
    _flyTo.endHdg = headingDeg;
    _flyTo.endPitch = pitchDeg;
    Refresh(false);
}

void GLViewport::updateFlyTo(float dtSeconds) {
    if (!_flyTo.active) {
        return;
    }
    _flyTo.elapsed += static_cast<double>(dtSeconds);
    const double u = std::clamp(_flyTo.elapsed / _flyTo.duration, 0.0, 1.0);
    // Cubic ease-in-out
    const double t = (u < 0.5) ? (4.0 * u * u * u) : (1.0 - std::pow(-2.0 * u + 2.0, 3.0) * 0.5);

    const double dLon = std::fmod(_flyTo.endLon - _flyTo.startLon + 540.0, 360.0) - 180.0;
    const double dHdg = std::fmod(_flyTo.endHdg - _flyTo.startHdg + 540.0, 360.0) - 180.0;

    const double lon = _flyTo.startLon + dLon * t;
    const double lat = _flyTo.startLat + (_flyTo.endLat - _flyTo.startLat) * t;
    const double h = _flyTo.startHeight + (_flyTo.endHeight - _flyTo.startHeight) * t;
    const double range = std::exp(_flyTo.startLogRange + (_flyTo.endLogRange - _flyTo.startLogRange) * t);
    const double hdg = _flyTo.startHdg + dHdg * t;
    const double pitch = _flyTo.startPitch + (_flyTo.endPitch - _flyTo.startPitch) * t;

    _camera.lookAt(lon, lat, h, range, hdg, pitch);
    if (u >= 1.0) {
        _flyTo.active = false;
    }
}

void GLViewport::updateTerrainCollision(float dtSeconds) {
    if (!_engine || !_engine->hasTileset() || _cameraFollowMode == CameraFollowMode::Pilot) {
        return;
    }

    const auto camCarto = _camera.getCameraCartographic();
    const double camAlt = camCarto.height;

    // Only query terrain height when camera is reasonably close to the surface (< 15 km)
    if (camAlt < 15000.0) {
        _heightQueryCooldown -= static_cast<double>(dtSeconds);
        if (!_heightQueryInFlight && _heightQueryCooldown <= 0.0) {
            _heightQueryInFlight = true;
            _heightQueryCooldown = 0.18;
            const double lonDeg = CesiumUtility::Math::radiansToDegrees(camCarto.longitude);
            const double latDeg = CesiumUtility::Math::radiansToDegrees(camCarto.latitude);
            _engine->requestTerrainHeight(lonDeg, latDeg, [this](double h) {
                _groundHeightUnderCamera = h;
                _hasGroundHeight = true;
                _heightQueryInFlight = false;
            });
        }

        if (_hasGroundHeight) {
            const double minSafeAlt = _groundHeightUnderCamera * static_cast<double>(_renderSettings.terrainExaggeration) + 25.0;
            if (camAlt < minSafeAlt) {
                const double deficit = minSafeAlt - camAlt;
                // Lift camera cleanly above terrain by increasing pitch/range slightly
                const double newRange = std::max(_camera.getRangeMeters(), _camera.getRangeMeters() + deficit * 1.4);
                const double newPitch = std::min(88.0, _camera.getPitchDeg() + 1.5);
                _camera.lookAt(
                    _camera.getTargetLonDeg(),
                    _camera.getTargetLatDeg(),
                    0.0,
                    newRange,
                    _camera.getHeadingDeg(),
                    newPitch);
            }
        }
    } else {
        _hasGroundHeight = false;
    }
}

void GLViewport::setMaximumScreenSpaceError(double sse) {
    _engine->setMaximumScreenSpaceError(sse);
}

double GLViewport::getMaximumScreenSpaceError() const {
    return _engine->getMaximumScreenSpaceError();
}

TerrainStats GLViewport::getStats() const {
    return _engine->getStats();
}

bool GLViewport::startRecording(
    const std::filesystem::path& outputPath,
    std::string& outError,
    int maxFps) {
    if (!_glReady) {
        outError = "OpenGL viewport is not initialized yet.";
        return false;
    }

    const wxSize sz = GetClientSize() * GetContentScaleFactor();
    const int w = sz.GetWidth();
    const int h = sz.GetHeight();
    if (!_recorder.start(outputPath, w, h, maxFps, &outError)) {
        return false;
    }

    _recordStartTime = std::chrono::steady_clock::now();
    _nextCaptureSec = 0.0;
    return true;
}

void GLViewport::stopRecording() {
    _recorder.stop();
}

double GLViewport::getRecordingElapsedSeconds() const {
    if (!_recorder.isRecording()) {
        return _recorder.getElapsedSeconds();
    }
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now() - _recordStartTime).count();
}

void GLViewport::onEraseBackground(wxEraseEvent& /*event*/) {
}

void GLViewport::onSize(wxSizeEvent& event) {
    const wxSize sz = GetClientSize() * GetContentScaleFactor();
    if (sz.GetWidth() > 0 && sz.GetHeight() > 0) {
        _camera.setViewportSize(sz.GetWidth(), sz.GetHeight());
    }
    event.Skip();
}

void GLViewport::onTimer(wxTimerEvent& /*event*/) {
    if (IsShownOnScreen()) {
        Refresh(false);
    }
}

void GLViewport::onPaint(wxPaintEvent& /*event*/) {
    wxPaintDC dc(this);
    if (!ensureGlInitialized()) {
        return;
    }

    SetCurrent(*_glContext);

    if (_tracksDirty) {
        _renderer.setIgcTracks(_igcTracks);
        _tracksDirty = false;
    }

    const auto now = std::chrono::steady_clock::now();
    const float dt = std::clamp(
        std::chrono::duration<float>(now - _lastFrameTime).count(),
        0.0f,
        0.25f);
    _lastFrameTime = now;

    ++_frameCounter;
    _fpsAccumSeconds += dt;
    if (_fpsAccumSeconds >= 0.5) {
        _fps = static_cast<double>(_frameCounter) / _fpsAccumSeconds;
        _frameCounter = 0;
        _fpsAccumSeconds = 0.0;
    }

    // Smooth Fly-To animation
    updateFlyTo(dt);

    // Advance IGC flight playback
    if (_isPlaying && !_igcTracks.empty()) {
        const double maxDur = getMaxTrackDuration();
        _playbackTime += static_cast<double>(dt) * _playbackSpeed;
        if (_playbackTime >= maxDur) {
            _playbackTime = maxDur;
            _isPlaying = false;
        }
    }
    if (_cameraFollowMode != CameraFollowMode::Free && !_igcTracks.empty()) {
        _flyTo.active = false;
        updateCameraFollow(dt);
    } else if (!_flyTo.active) {
        updateTerrainCollision(dt);
    }

    const wxSize sz = GetClientSize() * GetContentScaleFactor();
    if (sz.GetWidth() > 0 && sz.GetHeight() > 0) {
        _camera.setViewportSize(sz.GetWidth(), sz.GetHeight());
    }

    // Sample 3D glider marker poses for all loaded tracks
    std::vector<GliderMarkerPose> markers;
    markers.reserve(_igcTracks.size());
    for (size_t i = 0; i < _igcTracks.size(); ++i) {
        // Hide primary pilot's own glider chevron in 1st-person Pilot cockpit view
        if (_cameraFollowMode == CameraFollowMode::Pilot && i == _activeTrackIndex) {
            continue;
        }
        const IgcSample s = _igcTracks[i].sampleAtTimeline(_playbackTime);
        if (s.valid) {
            GliderMarkerPose pose;
            pose.ecef = s.ecef;
            pose.headingDeg = s.headingDeg;
            pose.color = _igcTracks[i].trackColor;
            pose.isPrimary = (i == _activeTrackIndex);
            markers.push_back(pose);
        }
    }

    const auto* viewResult = _engine->update(_camera, dt);
    _renderer.render(_camera, viewResult, _renderSettings, markers, _playbackTime);

    // Capture frame at up to 30 fps when recording is active
    if (_recorder.isRecording()) {
        const double elapsed = std::chrono::duration<double>(now - _recordStartTime).count();
        if (elapsed >= _nextCaptureSec) {
            const int capW = _recorder.getWidth();
            const int capH = _recorder.getHeight();
            if (sz.GetWidth() >= capW && sz.GetHeight() >= capH) {
                std::vector<uint8_t> pixels(static_cast<size_t>(capW) * static_cast<size_t>(capH) * 4);
                glPixelStorei(GL_PACK_ALIGNMENT, 4);
                glReadPixels(0, 0, capW, capH, GL_BGRA, GL_UNSIGNED_BYTE, pixels.data());
                _recorder.submitFrameBgra(std::move(pixels), elapsed);
            }
            const double interval = 1.0 / static_cast<double>(std::max(1, _recorder.getFps()));
            _nextCaptureSec = elapsed + interval;
        }
    }

    SwapBuffers();
}

void GLViewport::onLeftDown(wxMouseEvent& event) {
    SetFocus();
    _flyTo.active = false;
    _draggingLeft = true;
    _lastMousePos = event.GetPosition();
    if (!HasCapture()) {
        CaptureMouse();
    }
}

void GLViewport::onLeftUp(wxMouseEvent& /*event*/) {
    _draggingLeft = false;
    if (!_draggingOrbit && HasCapture()) {
        ReleaseMouse();
    }
}

void GLViewport::onRightDown(wxMouseEvent& event) {
    SetFocus();
    _flyTo.active = false;
    _draggingOrbit = true;
    _lastMousePos = event.GetPosition();
    if (!HasCapture()) {
        CaptureMouse();
    }
}

void GLViewport::onRightUp(wxMouseEvent& /*event*/) {
    _draggingOrbit = false;
    if (!_draggingLeft && HasCapture()) {
        ReleaseMouse();
    }
}

void GLViewport::onMiddleDown(wxMouseEvent& event) {
    onRightDown(event);
}

void GLViewport::onMiddleUp(wxMouseEvent& event) {
    onRightUp(event);
}

void GLViewport::onMouseMove(wxMouseEvent& event) {
    if (!_draggingLeft && !_draggingOrbit) {
        return;
    }

    const wxPoint pos = event.GetPosition();
    const double dx = static_cast<double>(pos.x - _lastMousePos.x);
    const double dy = static_cast<double>(pos.y - _lastMousePos.y);
    _lastMousePos = pos;

    const bool hasActiveTrack = !_igcTracks.empty() && _activeTrackIndex < _igcTracks.size();

    if (hasActiveTrack && _cameraFollowMode == CameraFollowMode::Pilot) {
        // In 1st-person Pilot view, dragging looks around from the cockpit
        _pilotYawOffsetDeg = std::fmod(_pilotYawOffsetDeg + dx * 0.25 + 540.0, 360.0) - 180.0;
        _pilotPitchOffsetDeg = std::clamp(_pilotPitchOffsetDeg + dy * 0.2, -45.0, 50.0);
        updateCameraFollow(0.0f);
    } else if (hasActiveTrack && _cameraFollowMode == CameraFollowMode::Chase && _draggingOrbit) {
        _pilotYawOffsetDeg = std::fmod(_pilotYawOffsetDeg + dx * 0.25 + 540.0, 360.0) - 180.0;
        _camera.orbitByPixels(0.0, dy);
        updateCameraFollow(0.0f);
    } else {
        if (_draggingLeft) {
            _camera.panByPixels(dx, dy);
        }
        if (_draggingOrbit) {
            _camera.orbitByPixels(dx, dy);
        }
    }
    Refresh(false);
}

void GLViewport::onMouseWheel(wxMouseEvent& event) {
    _flyTo.active = false;
    const int delta = event.GetWheelDelta();
    if (delta == 0) {
        return;
    }
    const double steps = static_cast<double>(event.GetWheelRotation()) / static_cast<double>(delta);
    const bool hasActiveTrack = !_igcTracks.empty() && _activeTrackIndex < _igcTracks.size();
    if (hasActiveTrack && _cameraFollowMode == CameraFollowMode::Pilot) {
        // Optical FOV zoom in 1st-person Pilot view (15 deg telephoto .. 105 deg wide-angle)
        _pilotFovDeg = std::clamp(_pilotFovDeg * std::pow(0.90, steps), 15.0, 105.0);
        _camera.setVerticalFovDegrees(_pilotFovDeg);
    } else {
        _camera.zoomByWheel(steps);
    }
    Refresh(false);
}

void GLViewport::onMouseCaptureLost(wxMouseCaptureLostEvent& /*event*/) {
    _draggingLeft = false;
    _draggingOrbit = false;
}
