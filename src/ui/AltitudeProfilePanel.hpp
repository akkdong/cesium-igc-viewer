#pragma once

#include "core/IgcTrack.hpp"
#include "core/ViewerSettings.hpp"
#include "render/TerrainRenderer.hpp"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/panel.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

#include <functional>
#include <vector>

class AltitudeChartCanvas;

class AltitudeProfilePanel final : public wxPanel {
public:
    explicit AltitudeProfilePanel(wxWindow* parent);
    ~AltitudeProfilePanel() override = default;

    void setTracks(const std::vector<IgcTrack>* tracks, size_t activeIndex);
    void updatePlaybackState(
        double timeSeconds,
        double maxDurationSeconds,
        bool isPlaying,
        const IgcSample& activeSample);

    void setAltitudeOffsetMeters(double offsetMeters);
    void setTerrainExaggeration(double scale);
    void setFlightHeightRatio(double ratio);
    void setCameraMode(CameraFollowMode mode);
    void setHeadingLocked(bool locked);
    void setFutureTrackMode(FutureTrackMode mode);
    void setSyncMode(TrackSyncMode mode, double baseUtcSeconds = 0.0);
    void setCollapsed(bool collapsed);
    bool isCollapsed() const { return _collapsed; }

    // Callbacks wired by MainFrame -> GLViewport
    std::function<void(bool)> onPlayPauseToggled;
    std::function<void(double)> onSpeedChanged;
    std::function<void(CameraFollowMode)> onCameraModeChanged;
    std::function<void(bool)> onHeadingLockToggled;
    std::function<void(FutureTrackMode)> onFutureTrackModeChanged;
    std::function<void(TrackSyncMode)> onSyncModeChanged;
    std::function<void(size_t)> onActiveTrackChanged;
    std::function<void(double)> onAltitudeOffsetChanged;
    std::function<void(double)> onTerrainExaggerationChanged;
    std::function<void(double)> onFlightHeightRatioChanged;
    std::function<void(double)> onScrubTime;
    std::function<void(bool)> onCollapseToggled;

private:
    wxButton* _playBtn = nullptr;
    wxChoice* _speedChoice = nullptr;
    wxChoice* _cameraModeChoice = nullptr;
    wxCheckBox* _headingLockCheck = nullptr;
    wxChoice* _futureTrackChoice = nullptr;
    wxChoice* _syncModeChoice = nullptr;
    wxButton* _collapseBtn = nullptr;

    wxChoice* _trackChoice = nullptr;
    wxSpinCtrl* _offsetSpin = nullptr;
    wxSpinCtrlDouble* _terrainScaleSpin = nullptr;
    wxSpinCtrlDouble* _flightRatioSpin = nullptr;
    wxStaticText* _flightMetaText = nullptr;
    wxStaticText* _telemetryText = nullptr;
    AltitudeChartCanvas* _chart = nullptr;

    bool _isPlaying = false;
    bool _collapsed = false;
    bool _updatingUi = false;
    TrackSyncMode _syncMode = TrackSyncMode::RealTime;
    double _baseUtcSeconds = 0.0;
};
