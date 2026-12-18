#include "ui/AltitudeProfilePanel.hpp"

#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/sizer.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

wxString formatDurationHms(double totalSeconds) {
    const int sec = std::max(0, static_cast<int>(std::round(totalSeconds)));
    const int h = sec / 3600;
    const int m = (sec % 3600) / 60;
    const int s = sec % 60;
    return wxString::Format("%02d:%02d:%02d", h, m, s);
}

wxString formatClockHms(double utcSeconds) {
    double wrapped = std::fmod(utcSeconds, 86400.0);
    if (wrapped < 0.0) wrapped += 86400.0;
    const int sec = static_cast<int>(std::round(wrapped)) % 86400;
    const int h = sec / 3600;
    const int m = (sec % 3600) / 60;
    const int s = sec % 60;
    return wxString::Format("%02d:%02d:%02d", h, m, s);
}

constexpr double kSpeedTable[] = {1.0, 5.0, 15.0, 30.0, 60.0, 120.0};

} // namespace

class AltitudeChartCanvas final : public wxPanel {
public:
    explicit AltitudeChartCanvas(wxWindow* parent)
        : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxSize(-1, 128)) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);

        Bind(wxEVT_PAINT, &AltitudeChartCanvas::onPaint, this);
        Bind(wxEVT_LEFT_DOWN, &AltitudeChartCanvas::onMouseDown, this);
        Bind(wxEVT_LEFT_UP, &AltitudeChartCanvas::onMouseUp, this);
        Bind(wxEVT_MOTION, &AltitudeChartCanvas::onMouseMove, this);
        Bind(wxEVT_MOUSE_CAPTURE_LOST, [this](wxMouseCaptureLostEvent&) { _scrubbing = false; });
    }

    void setData(const std::vector<IgcTrack>* tracks, size_t activeIndex) {
        _tracks = tracks;
        _activeIndex = activeIndex;
        recomputeBounds();
        Refresh(false);
    }

    void setPlaybackTime(double t, double maxDur) {
        _currentTime = t;
        _maxDuration = std::max(1.0, maxDur);
        Refresh(false);
    }

    void setSyncDisplay(bool showClockTime, double baseUtcSeconds) {
        _showClockTime = showClockTime;
        _baseUtcSeconds = baseUtcSeconds;
        recomputeBounds();
        Refresh(false);
    }

    std::function<void(double)> onScrubTime;

private:
    static constexpr int kPadLeft = 52;
    static constexpr int kPadRight = 14;
    static constexpr int kPadTop = 10;
    static constexpr int kPadBottom = 22;

    void recomputeBounds() {
        _minAlt = 0.0;
        _maxAlt = 2000.0;
        _maxDuration = 1.0;

        if (!_tracks || _tracks->empty()) {
            return;
        }

        double lo = 1e9;
        double hi = -1e9;
        double maxDur = 1.0;
        for (const auto& t : *_tracks) {
            if (!t.isValid()) continue;
            lo = std::min(lo, t.minAltMeters + t.altitudeOffsetMeters);
            hi = std::max(hi, t.maxAltMeters + t.altitudeOffsetMeters);
            maxDur = std::max(maxDur, t.timelineOffsetSeconds + t.durationSeconds);
        }
        if (lo < hi) {
            const double pad = std::max(50.0, (hi - lo) * 0.08);
            _minAlt = std::floor((lo - pad) / 100.0) * 100.0;
            _maxAlt = std::ceil((hi + pad) / 100.0) * 100.0;
        }
        _maxDuration = maxDur;
    }

    void scrubFromX(int mouseX) {
        const wxSize sz = GetClientSize();
        const int plotW = std::max(1, sz.GetWidth() - kPadLeft - kPadRight);
        const double frac = std::clamp(
            static_cast<double>(mouseX - kPadLeft) / static_cast<double>(plotW),
            0.0,
            1.0);
        if (onScrubTime) {
            onScrubTime(frac * _maxDuration);
        }
    }

    void onMouseDown(wxMouseEvent& event) {
        if (!_tracks || _tracks->empty()) return;
        _scrubbing = true;
        if (!HasCapture()) CaptureMouse();
        scrubFromX(event.GetX());
    }

    void onMouseUp(wxMouseEvent& /*event*/) {
        _scrubbing = false;
        if (HasCapture()) ReleaseMouse();
    }

    void onMouseMove(wxMouseEvent& event) {
        if (_scrubbing) {
            scrubFromX(event.GetX());
        }
    }

    void onPaint(wxPaintEvent& /*event*/) {
        wxAutoBufferedPaintDC dc(this);
        const wxSize sz = GetClientSize();
        const int w = sz.GetWidth();
        const int h = sz.GetHeight();

        dc.SetBackground(wxBrush(wxColour(18, 24, 34)));
        dc.Clear();

        const int plotX = kPadLeft;
        const int plotY = kPadTop;
        const int plotW = std::max(1, w - kPadLeft - kPadRight);
        const int plotH = std::max(1, h - kPadTop - kPadBottom);

        dc.SetBrush(wxBrush(wxColour(13, 18, 27)));
        dc.SetPen(wxPen(wxColour(50, 62, 82), 1));
        dc.DrawRectangle(plotX, plotY, plotW, plotH);

        wxFont labelFont(8, wxFONTFAMILY_SWISS, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
        dc.SetFont(labelFont);
        dc.SetTextForeground(wxColour(160, 178, 204));

        constexpr int kGridRows = 4;
        for (int i = 0; i <= kGridRows; ++i) {
            const double frac = static_cast<double>(i) / kGridRows;
            const int y = plotY + plotH - static_cast<int>(std::round(frac * plotH));
            const double altVal = _minAlt + frac * (_maxAlt - _minAlt);

            dc.SetPen(wxPen(wxColour(34, 44, 60), 1, wxPENSTYLE_DOT));
            if (i > 0 && i < kGridRows) {
                dc.DrawLine(plotX + 1, y, plotX + plotW - 1, y);
            }

            const wxString txt = wxString::Format("%.0fm", altVal);
            const wxSize tsz = dc.GetTextExtent(txt);
            dc.DrawText(txt, plotX - tsz.GetWidth() - 5, y - tsz.GetHeight() / 2);
        }

        constexpr int kGridCols = 6;
        for (int i = 0; i <= kGridCols; ++i) {
            const double frac = static_cast<double>(i) / kGridCols;
            const int x = plotX + static_cast<int>(std::round(frac * plotW));
            if (i > 0 && i < kGridCols) {
                dc.SetPen(wxPen(wxColour(34, 44, 60), 1, wxPENSTYLE_DOT));
                dc.DrawLine(x, plotY + 1, x, plotY + plotH - 1);
            }
            const wxString tStr = _showClockTime
                ? formatClockHms(_baseUtcSeconds + frac * _maxDuration)
                : formatDurationHms(frac * _maxDuration);
            const wxSize tsz = dc.GetTextExtent(tStr);
            const int drawX = std::clamp(x - tsz.GetWidth() / 2, plotX, w - tsz.GetWidth() - 2);
            dc.DrawText(tStr, drawX, plotY + plotH + 3);
        }

        if (!_tracks || _tracks->empty()) {
            dc.DrawText("Load an IGC file to view 2D altitude profile & playback.", plotX + 12, plotY + plotH / 2 - 8);
            return;
        }

        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        const double altRange = std::max(1.0, _maxAlt - _minAlt);

        const auto mapPoint = [&](double tSec, double altM) -> wxPoint2DDouble {
            const double px = plotX + std::clamp(tSec / _maxDuration, 0.0, 1.0) * plotW;
            const double py = plotY + plotH - std::clamp((altM - _minAlt) / altRange, 0.0, 1.0) * plotH;
            return wxPoint2DDouble(px, py);
        };

        for (size_t ti = 0; ti < _tracks->size(); ++ti) {
            const IgcTrack& track = (*_tracks)[ti];
            if (!track.isValid()) continue;

            const bool isActive = (ti == _activeIndex);
            const wxColour col(
                static_cast<unsigned char>(std::clamp(track.trackColor.x * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp(track.trackColor.y * 255.0f, 0.0f, 255.0f)),
                static_cast<unsigned char>(std::clamp(track.trackColor.z * 255.0f, 0.0f, 255.0f)));

            const size_t step = std::max<size_t>(1, track.fixes.size() / static_cast<size_t>(std::max(64, plotW)));

            if (gc) {
                wxGraphicsPath linePath = gc->CreatePath();
                bool first = true;
                wxPoint2DDouble firstPt, lastPt;
                for (size_t i = 0; i < track.fixes.size(); i += step) {
                    const auto& f = track.fixes[i];
                    const wxPoint2DDouble pt = mapPoint(
                        f.timeSeconds + track.timelineOffsetSeconds,
                        f.altMeters + track.altitudeOffsetMeters);
                    if (first) {
                        linePath.MoveToPoint(pt);
                        firstPt = pt;
                        first = false;
                    } else {
                        linePath.AddLineToPoint(pt);
                    }
                    lastPt = pt;
                }
                const auto& lf = track.fixes.back();
                lastPt = mapPoint(
                    lf.timeSeconds + track.timelineOffsetSeconds,
                    lf.altMeters + track.altitudeOffsetMeters);
                linePath.AddLineToPoint(lastPt);

                if (isActive) {
                    wxGraphicsPath fillPath = gc->CreatePath();
                    fillPath.AddPath(linePath);
                    fillPath.AddLineToPoint(lastPt.m_x, plotY + plotH);
                    fillPath.AddLineToPoint(firstPt.m_x, plotY + plotH);
                    fillPath.CloseSubpath();
                    gc->SetBrush(wxBrush(wxColour(col.Red(), col.Green(), col.Blue(), 45)));
                    gc->FillPath(fillPath);
                }

                gc->SetPen(wxPen(col, isActive ? 2 : 1));
                gc->StrokePath(linePath);
            }
        }

        const int curX = plotX + static_cast<int>(std::round(std::clamp(_currentTime / _maxDuration, 0.0, 1.0) * plotW));
        dc.SetPen(wxPen(wxColour(255, 255, 255), 1));
        dc.DrawLine(curX, plotY + 1, curX, plotY + plotH - 1);

        if (_activeIndex < _tracks->size() && (*_tracks)[_activeIndex].isValid()) {
            const IgcTrack& activeTrack = (*_tracks)[_activeIndex];
            const IgcSample s = activeTrack.sampleAtTimeline(_currentTime);
            if (s.valid) {
                const wxPoint2DDouble pt = mapPoint(s.timeSeconds + activeTrack.timelineOffsetSeconds, s.altMeters);
                dc.SetBrush(wxBrush(wxColour(255, 235, 80)));
                dc.SetPen(wxPen(wxColour(20, 20, 20), 1));
                dc.DrawCircle(static_cast<int>(std::round(pt.m_x)), static_cast<int>(std::round(pt.m_y)), 4);
            }
        }
    }

    const std::vector<IgcTrack>* _tracks = nullptr;
    size_t _activeIndex = 0;
    double _minAlt = 0.0;
    double _maxAlt = 2000.0;
    double _maxDuration = 1.0;
    double _currentTime = 0.0;
    bool _showClockTime = false;
    double _baseUtcSeconds = 0.0;
    bool _scrubbing = false;
};

AltitudeProfilePanel::AltitudeProfilePanel(wxWindow* parent)
    : wxPanel(parent, wxID_ANY) {
    auto* root = new wxBoxSizer(wxVERTICAL);

    // Row 1: Playback transport, camera mode, heading lock, future track, collapse button
    auto* row1 = new wxBoxSizer(wxHORIZONTAL);

    _playBtn = new wxButton(this, wxID_ANY, "Play", wxDefaultPosition, wxSize(64, -1));

    wxArrayString speeds;
    speeds.Add("1x");
    speeds.Add("5x");
    speeds.Add("15x");
    speeds.Add("30x");
    speeds.Add("60x");
    speeds.Add("120x");
    _speedChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(62, -1), speeds);
    _speedChoice->SetSelection(2); // 15x default

    wxArrayString camModes;
    camModes.Add("Cam: Free");
    camModes.Add("Cam: Follow Orbit");
    camModes.Add("Cam: Chase 3rd");
    camModes.Add("Cam: Pilot 1st");
    _cameraModeChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(130, -1), camModes);
    _cameraModeChoice->SetSelection(0);

    _headingLockCheck = new wxCheckBox(this, wxID_ANY, "Lock Hdg");
    _headingLockCheck->SetToolTip("Freeze camera heading during fast thermalling in Chase/Pilot view");

    wxArrayString futureModes;
    futureModes.Add("Future: On");
    futureModes.Add("Future: Dimmed");
    futureModes.Add("Future: Off");
    _futureTrackChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(116, -1), futureModes);
    _futureTrackChoice->SetSelection(0);

    wxArrayString syncModes;
    syncModes.Add("Sync: Real Time");
    syncModes.Add("Sync: Takeoff");
    _syncModeChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(116, -1), syncModes);
    _syncModeChoice->SetSelection(0);
    _syncModeChoice->SetToolTip("Multi-IGC sync: Real Time (UTC clock, ignoring date) or Takeoff (align starts at 00:00)");

    _collapseBtn = new wxButton(this, wxID_ANY, "Collapse", wxDefaultPosition, wxSize(76, -1));

    row1->Add(_playBtn, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row1->Add(_speedChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row1->Add(_cameraModeChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row1->Add(_headingLockCheck, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    row1->Add(_futureTrackChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row1->Add(_syncModeChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row1->AddStretchSpacer();
    row1->Add(_collapseBtn, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);

    root->Add(row1, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 4);

    // Row 2: Pilot selector, Geoid offset, live telemetry + flight metadata
    auto* row2 = new wxBoxSizer(wxHORIZONTAL);

    _trackChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxSize(155, -1));
    _offsetSpin = new wxSpinCtrl(this, wxID_ANY, "0", wxDefaultPosition, wxSize(58, -1), wxSP_ARROW_KEYS, -200, 200, 0);
    _offsetSpin->SetToolTip("Geoid / Altitude offset in meters (0m = Local SRTM, +26m = Korea EGM96 -> Cesium Ion WGS84)");

    _terrainScaleSpin = new wxSpinCtrlDouble(this, wxID_ANY, "1.0", wxDefaultPosition, wxSize(58, -1), wxSP_ARROW_KEYS, 0.5, 4.0, 1.0, 0.25);
    _terrainScaleSpin->SetDigits(2);
    _terrainScaleSpin->SetToolTip("Terrain vertical exaggeration (scales both terrain & flight track together)");

    _flightRatioSpin = new wxSpinCtrlDouble(this, wxID_ANY, "1.0", wxDefaultPosition, wxSize(58, -1), wxSP_ARROW_KEYS, 0.5, 2.0, 1.0, 0.05);
    _flightRatioSpin->SetDigits(2);
    _flightRatioSpin->SetToolTip("Relative flight height ratio compared to terrain (1.0 = exact match)");

    _telemetryText = new wxStaticText(this, wxID_ANY, "00:00:00  |  Alt: -- m  |  Vario: -- m/s  |  Spd: -- km/h");

    row2->Add(new wxStaticText(this, wxID_ANY, "Pilot:"), 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
    row2->Add(_trackChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row2->Add(new wxStaticText(this, wxID_ANY, "Geoid:"), 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
    row2->Add(_offsetSpin, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row2->Add(new wxStaticText(this, wxID_ANY, "Terrain(x):"), 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
    row2->Add(_terrainScaleSpin, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row2->Add(new wxStaticText(this, wxID_ANY, "Flight(x):"), 0, wxLEFT | wxALIGN_CENTER_VERTICAL, 4);
    row2->Add(_flightRatioSpin, 0, wxALL | wxALIGN_CENTER_VERTICAL, 3);
    row2->AddSpacer(6);
    row2->Add(_telemetryText, 1, wxALL | wxALIGN_CENTER_VERTICAL, 4);

    root->Add(row2, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);

    // Row 3: Flight summary metadata bar
    _flightMetaText = new wxStaticText(this, wxID_ANY, "No IGC flight loaded");
    root->Add(_flightMetaText, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    // Row 4: Interactive 2D altitude chart
    _chart = new AltitudeChartCanvas(this);
    _chart->onScrubTime = [this](double t) {
        if (onScrubTime) onScrubTime(t);
    };
    root->Add(_chart, 1, wxEXPAND);

    SetSizer(root);

    _playBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (onPlayPauseToggled) onPlayPauseToggled(!_isPlaying);
    });
    _speedChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        const int idx = _speedChoice->GetSelection();
        if (idx >= 0 && idx < static_cast<int>(sizeof(kSpeedTable) / sizeof(kSpeedTable[0])) && onSpeedChanged) {
            onSpeedChanged(kSpeedTable[idx]);
        }
    });
    _cameraModeChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (_updatingUi) return;
        const int idx = _cameraModeChoice->GetSelection();
        if (idx >= 0 && idx <= 3 && onCameraModeChanged) {
            onCameraModeChanged(static_cast<CameraFollowMode>(idx));
        }
    });
    _headingLockCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        if (_updatingUi) return;
        if (onHeadingLockToggled) onHeadingLockToggled(_headingLockCheck->GetValue());
    });
    _futureTrackChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (_updatingUi) return;
        const int idx = _futureTrackChoice->GetSelection();
        if (idx >= 0 && idx <= 2 && onFutureTrackModeChanged) {
            onFutureTrackModeChanged(static_cast<FutureTrackMode>(idx));
        }
    });
    _syncModeChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (_updatingUi) return;
        const int idx = _syncModeChoice->GetSelection();
        if (idx >= 0 && idx <= 1 && onSyncModeChanged) {
            onSyncModeChanged(static_cast<TrackSyncMode>(idx));
        }
    });
    _collapseBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        setCollapsed(!_collapsed);
        if (onCollapseToggled) onCollapseToggled(_collapsed);
    });
    _trackChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) {
        if (_updatingUi) return;
        const int idx = _trackChoice->GetSelection();
        if (idx >= 0 && onActiveTrackChanged) {
            onActiveTrackChanged(static_cast<size_t>(idx));
        }
    });
    _offsetSpin->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
        if (_updatingUi) return;
        if (onAltitudeOffsetChanged) {
            onAltitudeOffsetChanged(static_cast<double>(_offsetSpin->GetValue()));
        }
    });
    _terrainScaleSpin->Bind(wxEVT_SPINCTRLDOUBLE, [this](wxSpinDoubleEvent&) {
        if (_updatingUi) return;
        if (onTerrainExaggerationChanged) {
            onTerrainExaggerationChanged(_terrainScaleSpin->GetValue());
        }
    });
    _flightRatioSpin->Bind(wxEVT_SPINCTRLDOUBLE, [this](wxSpinDoubleEvent&) {
        if (_updatingUi) return;
        if (onFlightHeightRatioChanged) {
            onFlightHeightRatioChanged(_flightRatioSpin->GetValue());
        }
    });
}

void AltitudeProfilePanel::setTracks(const std::vector<IgcTrack>* tracks, size_t activeIndex) {
    _updatingUi = true;
    _trackChoice->Clear();
    if (tracks && !tracks->empty()) {
        for (size_t i = 0; i < tracks->size(); ++i) {
            _trackChoice->Append(wxString::Format("[%zu] %s", i + 1, wxString::FromUTF8((*tracks)[i].displayName)));
        }
        if (activeIndex < tracks->size()) {
            _trackChoice->SetSelection(static_cast<int>(activeIndex));
            const IgcTrack& t = (*tracks)[activeIndex];
            wxString meta;
            if (!t.site.empty()) meta += "Site: " + wxString::FromUTF8(t.site) + "  |  ";
            if (!t.glider.empty()) meta += "Glider: " + wxString::FromUTF8(t.glider) + "  |  ";
            if (!t.date.empty()) meta += "Date: " + wxString::FromUTF8(t.date) + "  |  ";
            meta += wxString::Format(
                "Max: %.0fm  |  Dist: %.1fkm  |  Points: %zu",
                t.maxAltMeters + t.altitudeOffsetMeters,
                t.totalDistanceMeters / 1000.0,
                t.fixes.size());
            _flightMetaText->SetLabel(meta);
        }
    } else {
        _flightMetaText->SetLabel("No IGC flight loaded");
    }
    _updatingUi = false;
    _chart->setData(tracks, activeIndex);
}

void AltitudeProfilePanel::setAltitudeOffsetMeters(double offsetMeters) {
    _updatingUi = true;
    _offsetSpin->SetValue(static_cast<int>(std::round(offsetMeters)));
    _updatingUi = false;
}

void AltitudeProfilePanel::setTerrainExaggeration(double scale) {
    _updatingUi = true;
    _terrainScaleSpin->SetValue(scale);
    _updatingUi = false;
}

void AltitudeProfilePanel::setFlightHeightRatio(double ratio) {
    _updatingUi = true;
    _flightRatioSpin->SetValue(ratio);
    _updatingUi = false;
}

void AltitudeProfilePanel::setCameraMode(CameraFollowMode mode) {
    _updatingUi = true;
    _cameraModeChoice->SetSelection(static_cast<int>(mode));
    _updatingUi = false;
}

void AltitudeProfilePanel::setHeadingLocked(bool locked) {
    _updatingUi = true;
    _headingLockCheck->SetValue(locked);
    _updatingUi = false;
}

void AltitudeProfilePanel::setFutureTrackMode(FutureTrackMode mode) {
    _updatingUi = true;
    _futureTrackChoice->SetSelection(static_cast<int>(mode));
    _updatingUi = false;
}

void AltitudeProfilePanel::setSyncMode(TrackSyncMode mode, double baseUtcSeconds) {
    _syncMode = mode;
    _baseUtcSeconds = baseUtcSeconds;
    _updatingUi = true;
    if (_syncModeChoice) {
        _syncModeChoice->SetSelection(static_cast<int>(mode));
    }
    _updatingUi = false;
    if (_chart) {
        _chart->setSyncDisplay(mode == TrackSyncMode::RealTime, baseUtcSeconds);
    }
}

void AltitudeProfilePanel::setCollapsed(bool collapsed) {
    _collapsed = collapsed;
    _chart->Show(!collapsed);
    _flightMetaText->Show(!collapsed);
    _collapseBtn->SetLabel(collapsed ? "Expand" : "Collapse");
    Layout();
}

void AltitudeProfilePanel::updatePlaybackState(
    double timeSeconds,
    double maxDurationSeconds,
    bool isPlaying,
    const IgcSample& activeSample) {
    _isPlaying = isPlaying;
    _playBtn->SetLabel(isPlaying ? "Pause" : "Play");
    _chart->setPlaybackTime(timeSeconds, maxDurationSeconds);

    if (activeSample.valid) {
        const wxString timeStr = (_syncMode == TrackSyncMode::RealTime)
            ? wxString::Format(
                  "%s / %s UTC",
                  formatClockHms(_baseUtcSeconds + timeSeconds),
                  formatClockHms(_baseUtcSeconds + maxDurationSeconds))
            : wxString::Format(
                  "%s / %s",
                  formatDurationHms(timeSeconds),
                  formatDurationHms(maxDurationSeconds));
        _telemetryText->SetLabel(wxString::Format(
            "%s  |  Alt: %.0f m  |  Vario: %+.1f m/s  |  Spd: %.1f km/h  |  Hdg: %.0f",
            timeStr,
            activeSample.altMeters,
            activeSample.climbRateMs,
            activeSample.groundSpeedMs * 3.6,
            activeSample.headingDeg));
    } else {
        _telemetryText->SetLabel("00:00:00  |  Alt: -- m  |  Vario: -- m/s  |  Spd: -- km/h");
    }
}
