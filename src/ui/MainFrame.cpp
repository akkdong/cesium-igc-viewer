#include "ui/MainFrame.hpp"
#include "core/TilePrefetcher.hpp"
#include "core/ViewerSettings.hpp"
#include "ui/FlightControlFrame.hpp"
#include "ui/GLViewport.hpp"

#include <CesiumUtility/Math.h>

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/datetime.h>
#include <wx/dialog.h>
#include <wx/display.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <wx/gauge.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/sizer.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/utils.h>

#include <algorithm>
#include <filesystem>
#include <string>

namespace {

enum {
    ID_CONNECT_ION = wxID_HIGHEST + 1,
    ID_OPEN_URL,
    ID_OPEN_LOCAL,
    ID_LOAD_LOCAL_KOREA,
    ID_OPEN_IGC,
    ID_ADD_IGC,
    ID_CLEAR_IGC,
    ID_FOCUS_IGC,
    ID_TOGGLE_RECORD,
    ID_PREFETCH_TILES,
    ID_CLEAR_ION_CACHE,
    ID_UNLOAD,

    ID_OVERLAY_OSM,
    ID_OVERLAY_ESRI,
    ID_OVERLAY_LOCAL_OSM,
    ID_OVERLAY_LOCAL_ESRI,
    ID_OVERLAY_ION_BING,
    ID_OVERLAY_NONE,
    ID_SEC_OVERLAY_NONE,
    ID_SEC_OVERLAY_LABELS,
    ID_SEC_OVERLAY_OSM_TRANSLUCENT,
    ID_TOOLBAR_TERRAIN_CHOICE,
    ID_TOOLBAR_OVERLAY_CHOICE,

    ID_PRESET_GLOBAL,
    ID_PRESET_SEOUL,
    ID_PRESET_HALLASAN,
    ID_PRESET_EVEREST,
    ID_PRESET_GRAND_CANYON,
    ID_GOTO_COORDS,

    ID_TOGGLE_WIREFRAME,
    ID_TOGGLE_LIGHTING,
    ID_TOGGLE_FOG,
    ID_TOGGLE_ELEVATION,
    ID_TOGGLE_GLOBE,
    ID_TOGGLE_IGC_TRACK,
    ID_TOGGLE_TRACK_CURTAIN,
    ID_TOGGLE_PROFILE_PANEL,
    ID_TRACK_COLOR_ALT,
    ID_TRACK_COLOR_VARIO,
    ID_TRACK_COLOR_BY_TRACK,

    ID_SSE_ULTRA,
    ID_SSE_HIGH,
    ID_SSE_NORMAL,
    ID_SSE_FAST,

    ID_EXAG_1X,
    ID_EXAG_15X,
    ID_EXAG_2X,
    ID_EXAG_3X,

    ID_HELP_CONTROLS,
    ID_STATUS_TIMER,
    ID_TOOLBAR_PRESET_CHOICE
};

class IonConnectDialog final : public wxDialog {
public:
    IonConnectDialog(wxWindow* parent, const wxString& initialToken)
        : wxDialog(parent, wxID_ANY, "Connect to Cesium Ion", wxDefaultPosition, wxSize(480, 260)) {
        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 8, 10);
        grid->AddGrowableCol(1, 1);

        grid->Add(new wxStaticText(this, wxID_ANY, "Ion Access Token:"), 0, wxALIGN_CENTER_VERTICAL);
        _tokenCtrl = new wxTextCtrl(this, wxID_ANY, initialToken);
        grid->Add(_tokenCtrl, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Terrain Asset ID:"), 0, wxALIGN_CENTER_VERTICAL);
        _assetIdCtrl = new wxTextCtrl(this, wxID_ANY, "1");
        grid->Add(_assetIdCtrl, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Imagery Overlay:"), 0, wxALIGN_CENTER_VERTICAL);
        wxArrayString imageryChoices;
        imageryChoices.Add("Cesium Ion Bing Maps Aerial (Asset #2)");
        imageryChoices.Add("OpenStreetMap (Cached to data/imagery/osm)");
        imageryChoices.Add("Esri World Imagery (Cached to data/imagery/esri)");
        imageryChoices.Add("Local OSM Cache (data/imagery/osm)");
        imageryChoices.Add("Local Esri Cache (data/imagery/esri)");
        imageryChoices.Add("None (Elevation Shading)");
        _imageryChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, imageryChoices);
        _imageryChoice->SetSelection(0);
        grid->Add(_imageryChoice, 1, wxEXPAND);

        root->Add(grid, 1, wxALL | wxEXPAND, 14);
        root->Add(
            new wxStaticText(
                this,
                wxID_ANY,
                "Tip: Asset ID 1 = Cesium World Terrain. You can also set CESIUM_ION_TOKEN env var."),
            0,
            wxLEFT | wxRIGHT | wxBOTTOM,
            14);
        root->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 10);

        SetSizerAndFit(root);
        CentreOnParent();
    }

    wxString getToken() const { return _tokenCtrl->GetValue().Trim(true).Trim(false); }

    int64_t getAssetId() const {
        long long id = 1;
        _assetIdCtrl->GetValue().ToLongLong(&id);
        return static_cast<int64_t>(id);
    }

    ImageryProviderType getImageryType() const {
        const int sel = _imageryChoice->GetSelection();
        if (sel == 0) return ImageryProviderType::IonBingAerial;
        if (sel == 1) return ImageryProviderType::OpenStreetMap;
        if (sel == 2) return ImageryProviderType::EsriWorldImagery;
        if (sel == 3) return ImageryProviderType::LocalImagery;
        if (sel == 4) return ImageryProviderType::LocalEsriImagery;
        return ImageryProviderType::None;
    }

private:
    wxTextCtrl* _tokenCtrl = nullptr;
    wxTextCtrl* _assetIdCtrl = nullptr;
    wxChoice* _imageryChoice = nullptr;
};

class UrlOpenDialog final : public wxDialog {
public:
    explicit UrlOpenDialog(wxWindow* parent)
        : wxDialog(parent, wxID_ANY, "Open 3D Tiles / Terrain URL", wxDefaultPosition, wxSize(520, 190)) {
        auto* root = new wxBoxSizer(wxVERTICAL);
        root->Add(
            new wxStaticText(this, wxID_ANY, "Enter tileset.json or layer.json URL (http://, https://, file:///):"),
            0,
            wxLEFT | wxRIGHT | wxTOP,
            14);
        _urlCtrl = new wxTextCtrl(this, wxID_ANY, "https://");
        root->Add(_urlCtrl, 0, wxALL | wxEXPAND, 14);

        _osmCheck = new wxCheckBox(this, wxID_ANY, "Drape OpenStreetMap imagery overlay");
        _osmCheck->SetValue(true);
        root->Add(_osmCheck, 0, wxLEFT | wxRIGHT | wxBOTTOM, 14);

        root->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 10);
        SetSizerAndFit(root);
        CentreOnParent();
    }

    wxString getUrl() const { return _urlCtrl->GetValue().Trim(true).Trim(false); }
    bool useOsm() const { return _osmCheck->GetValue(); }

private:
    wxTextCtrl* _urlCtrl = nullptr;
    wxCheckBox* _osmCheck = nullptr;
};

class GoToCoordsDialog final : public wxDialog {
public:
    GoToCoordsDialog(wxWindow* parent, double lonDeg, double latDeg, double rangeMeters)
        : wxDialog(parent, wxID_ANY, "Go to Coordinates", wxDefaultPosition, wxSize(360, 220)) {
        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 8, 10);
        grid->AddGrowableCol(1, 1);

        grid->Add(new wxStaticText(this, wxID_ANY, "Longitude (deg):"), 0, wxALIGN_CENTER_VERTICAL);
        _lonCtrl = new wxTextCtrl(this, wxID_ANY, wxString::Format("%.6f", lonDeg));
        grid->Add(_lonCtrl, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Latitude (deg):"), 0, wxALIGN_CENTER_VERTICAL);
        _latCtrl = new wxTextCtrl(this, wxID_ANY, wxString::Format("%.6f", latDeg));
        grid->Add(_latCtrl, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Range (m):"), 0, wxALIGN_CENTER_VERTICAL);
        _rangeCtrl = new wxTextCtrl(this, wxID_ANY, wxString::Format("%.0f", rangeMeters));
        grid->Add(_rangeCtrl, 1, wxEXPAND);

        root->Add(grid, 1, wxALL | wxEXPAND, 14);
        root->Add(CreateSeparatedButtonSizer(wxOK | wxCANCEL), 0, wxALL | wxEXPAND, 10);
        SetSizerAndFit(root);
        CentreOnParent();
    }

    double getLon() const { double v = 127.0; _lonCtrl->GetValue().ToDouble(&v); return v; }
    double getLat() const { double v = 37.5; _latCtrl->GetValue().ToDouble(&v); return v; }
    double getRange() const { double v = 15000.0; _rangeCtrl->GetValue().ToDouble(&v); return v; }

private:
    wxTextCtrl* _lonCtrl = nullptr;
    wxTextCtrl* _latCtrl = nullptr;
    wxTextCtrl* _rangeCtrl = nullptr;
};

class PrefetchTilesDialog final : public wxDialog {
public:
    PrefetchTilesDialog(
        wxWindow* parent,
        const std::string& imageryRootDir,
        const std::vector<IgcTrack>& tracks,
        const GlobeCamera& camera)
        : wxDialog(parent, wxID_ANY, "Prefetch Offline Map Tiles", wxDefaultPosition, wxSize(470, 390)),
          _imageryRootDir(imageryRootDir),
          _tracks(tracks),
          _camera(camera),
          _pollTimer(this) {
        auto* root = new wxBoxSizer(wxVERTICAL);
        auto* grid = new wxFlexGridSizer(2, 8, 10);
        grid->AddGrowableCol(1, 1);

        grid->Add(new wxStaticText(this, wxID_ANY, "Region Preset:"), 0, wxALIGN_CENTER_VERTICAL);
        wxArrayString regions;
        if (!_tracks.empty()) {
            regions.Add("Loaded IGC Track(s) (+15km margin)");
        }
        regions.Add("Current Camera Area (+/- 0.3 deg)");
        regions.Add("Korea Overview (124~132E, 33~39N)");
        _regionChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, regions);
        _regionChoice->SetSelection(0);
        grid->Add(_regionChoice, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Provider:"), 0, wxALIGN_CENTER_VERTICAL);
        wxArrayString providers;
        providers.Add("OpenStreetMap -> data/imagery/osm/{z}/{x}/{y}.png");
        providers.Add("Esri Satellite -> data/imagery/esri/{z}/{x}/{y}.jpg");
        _providerChoice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, providers);
        _providerChoice->SetSelection(1); // Esri Satellite default
        grid->Add(_providerChoice, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Longitude (Min / Max):"), 0, wxALIGN_CENTER_VERTICAL);
        auto* lonRow = new wxBoxSizer(wxHORIZONTAL);
        _minLonCtrl = new wxTextCtrl(this, wxID_ANY, "127.0");
        _maxLonCtrl = new wxTextCtrl(this, wxID_ANY, "128.5");
        lonRow->Add(_minLonCtrl, 1, wxRIGHT, 6);
        lonRow->Add(_maxLonCtrl, 1);
        grid->Add(lonRow, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Latitude (Min / Max):"), 0, wxALIGN_CENTER_VERTICAL);
        auto* latRow = new wxBoxSizer(wxHORIZONTAL);
        _minLatCtrl = new wxTextCtrl(this, wxID_ANY, "36.5");
        _maxLatCtrl = new wxTextCtrl(this, wxID_ANY, "37.5");
        latRow->Add(_minLatCtrl, 1, wxRIGHT, 6);
        latRow->Add(_maxLatCtrl, 1);
        grid->Add(latRow, 1, wxEXPAND);

        grid->Add(new wxStaticText(this, wxID_ANY, "Zoom Range (Min / Max):"), 0, wxALIGN_CENTER_VERTICAL);
        auto* zoomRow = new wxBoxSizer(wxHORIZONTAL);
        _minZoomSpin = new wxSpinCtrl(this, wxID_ANY, "8", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 16, 8);
        _maxZoomSpin = new wxSpinCtrl(this, wxID_ANY, "13", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 0, 16, 13);
        zoomRow->Add(_minZoomSpin, 1, wxRIGHT, 6);
        zoomRow->Add(_maxZoomSpin, 1);
        grid->Add(zoomRow, 1, wxEXPAND);

        root->Add(grid, 0, wxALL | wxEXPAND, 12);

        _estimateText = new wxStaticText(this, wxID_ANY, "Estimated tiles: --");
        root->Add(_estimateText, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

        _gauge = new wxGauge(this, wxID_ANY, 100);
        root->Add(_gauge, 0, wxLEFT | wxRIGHT | wxBOTTOM | wxEXPAND, 12);

        _statusText = new wxStaticText(this, wxID_ANY, "Ready. Existing tiles on disk are skipped automatically.");
        root->Add(_statusText, 0, wxLEFT | wxRIGHT | wxBOTTOM, 12);

        auto* btnRow = new wxBoxSizer(wxHORIZONTAL);
        _startBtn = new wxButton(this, wxID_ANY, "Start Download");
        _cancelBtn = new wxButton(this, wxID_ANY, "Cancel");
        _closeBtn = new wxButton(this, wxID_CLOSE, "Close");
        _cancelBtn->Enable(false);
        btnRow->AddStretchSpacer();
        btnRow->Add(_startBtn, 0, wxRIGHT, 6);
        btnRow->Add(_cancelBtn, 0, wxRIGHT, 6);
        btnRow->Add(_closeBtn, 0);
        root->Add(btnRow, 0, wxALL | wxEXPAND, 12);

        SetSizerAndFit(root);
        CentreOnParent();

        applyRegionPreset();
        updateEstimate();

        _regionChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { applyRegionPreset(); updateEstimate(); });
        _providerChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { updateEstimate(); });
        _minLonCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateEstimate(); });
        _maxLonCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateEstimate(); });
        _minLatCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateEstimate(); });
        _maxLatCtrl->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { updateEstimate(); });
        _minZoomSpin->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
            if (_maxZoomSpin->GetValue() < _minZoomSpin->GetValue()) {
                _maxZoomSpin->SetValue(_minZoomSpin->GetValue());
            }
            updateEstimate();
        });
        _maxZoomSpin->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent&) {
            if (_minZoomSpin->GetValue() > _maxZoomSpin->GetValue()) {
                _minZoomSpin->SetValue(_maxZoomSpin->GetValue());
            }
            updateEstimate();
        });

        _startBtn->Bind(wxEVT_BUTTON, &PrefetchTilesDialog::onStart, this);
        _cancelBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
            _prefetcher.cancel();
            _statusText->SetLabel("Cancelling...");
        });
        _closeBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { Close(); });
        Bind(wxEVT_TIMER, &PrefetchTilesDialog::onPollTimer, this);
        Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& ev) {
            _pollTimer.Stop();
            _prefetcher.cancel();
            _prefetcher.wait();
            ev.Skip();
        });
    }

private:
    PrefetchRequest buildRequest() const {
        PrefetchRequest req;
        req.imageryRootDir = _imageryRootDir;
        req.provider = (_providerChoice->GetSelection() == 0)
            ? PrefetchProvider::OpenStreetMap
            : PrefetchProvider::EsriWorldImagery;
        _minLonCtrl->GetValue().ToDouble(&req.minLonDeg);
        _maxLonCtrl->GetValue().ToDouble(&req.maxLonDeg);
        _minLatCtrl->GetValue().ToDouble(&req.minLatDeg);
        _maxLatCtrl->GetValue().ToDouble(&req.maxLatDeg);
        req.minZoom = _minZoomSpin->GetValue();
        req.maxZoom = _maxZoomSpin->GetValue();
        return req;
    }

    void applyRegionPreset() {
        const int sel = _regionChoice->GetSelection();
        const bool hasIgc = !_tracks.empty();

        double minLon = 124.0, maxLon = 132.0, minLat = 33.0, maxLat = 39.0;
        if (hasIgc && sel == 0) {
            minLon = 180.0; maxLon = -180.0; minLat = 90.0; maxLat = -90.0;
            for (const auto& t : _tracks) {
                minLon = std::min(minLon, t.minLonDeg);
                maxLon = std::max(maxLon, t.maxLonDeg);
                minLat = std::min(minLat, t.minLatDeg);
                maxLat = std::max(maxLat, t.maxLatDeg);
            }
            // Add ~15 km (~0.15 deg) margin around flight tracks
            minLon -= 0.16; maxLon += 0.16;
            minLat -= 0.14; maxLat += 0.14;
            _minZoomSpin->SetValue(8);
            _maxZoomSpin->SetValue(13);
        } else if ((hasIgc && sel == 1) || (!hasIgc && sel == 0)) {
            const double cLon = _camera.getTargetLonDeg();
            const double cLat = _camera.getTargetLatDeg();
            minLon = cLon - 0.3; maxLon = cLon + 0.3;
            minLat = cLat - 0.3; maxLat = cLat + 0.3;
            _minZoomSpin->SetValue(8);
            _maxZoomSpin->SetValue(13);
        } else {
            minLon = 124.0; maxLon = 132.0;
            minLat = 33.0; maxLat = 39.0;
            _minZoomSpin->SetValue(5);
            _maxZoomSpin->SetValue(10);
        }

        _minLonCtrl->ChangeValue(wxString::Format("%.4f", minLon));
        _maxLonCtrl->ChangeValue(wxString::Format("%.4f", maxLon));
        _minLatCtrl->ChangeValue(wxString::Format("%.4f", minLat));
        _maxLatCtrl->ChangeValue(wxString::Format("%.4f", maxLat));
    }

    void updateEstimate() {
        const PrefetchRequest req = buildRequest();
        const size_t count = TilePrefetcher::estimateTileCount(req);
        const double estMb = static_cast<double>(count) * 0.025; // ~25 KB avg per tile
        _estimateText->SetLabel(wxString::Format(
            "Estimated tiles: %zu (~%.1f MB max)",
            count,
            estMb));
    }

    void onStart(wxCommandEvent& /*event*/) {
        const PrefetchRequest req = buildRequest();
        const size_t count = TilePrefetcher::estimateTileCount(req);
        if (count == 0) {
            return;
        }
        if (count > 20000) {
            const int ans = wxMessageBox(
                wxString::Format("This will request up to %zu tiles. Continue?", count),
                "Large Prefetch",
                wxYES_NO | wxICON_WARNING,
                this);
            if (ans != wxYES) return;
        }

        if (_prefetcher.start(req)) {
            _gauge->SetRange(static_cast<int>(std::max<size_t>(1, count)));
            _gauge->SetValue(0);
            _startBtn->Enable(false);
            _cancelBtn->Enable(true);
            _pollTimer.Start(150);
        }
    }

    void onPollTimer(wxTimerEvent& /*event*/) {
        const PrefetchProgress p = _prefetcher.getProgress();
        const size_t done = p.downloaded + p.skipped + p.failed;
        _gauge->SetValue(static_cast<int>(std::min(done, p.total)));
        _statusText->SetLabel(wxString::Format(
            "%zu / %zu  (Downloaded: %zu, Skipped: %zu, Failed: %zu)",
            done, p.total, p.downloaded, p.skipped, p.failed));

        if (!p.running) {
            _pollTimer.Stop();
            _prefetcher.wait();
            _startBtn->Enable(true);
            _cancelBtn->Enable(false);
            if (p.cancelled) {
                _statusText->SetLabel(wxString::Format(
                    "Cancelled at %zu / %zu (Downloaded: %zu, Skipped: %zu)",
                    done, p.total, p.downloaded, p.skipped));
            } else {
                _statusText->SetLabel(wxString::Format(
                    "Complete! Downloaded: %zu, Skipped: %zu, Failed: %zu",
                    p.downloaded, p.skipped, p.failed));
            }
        }
    }

    std::string _imageryRootDir;
    const std::vector<IgcTrack>& _tracks;
    const GlobeCamera& _camera;
    TilePrefetcher _prefetcher;
    wxTimer _pollTimer;

    wxChoice* _regionChoice = nullptr;
    wxChoice* _providerChoice = nullptr;
    wxTextCtrl* _minLonCtrl = nullptr;
    wxTextCtrl* _maxLonCtrl = nullptr;
    wxTextCtrl* _minLatCtrl = nullptr;
    wxTextCtrl* _maxLatCtrl = nullptr;
    wxSpinCtrl* _minZoomSpin = nullptr;
    wxSpinCtrl* _maxZoomSpin = nullptr;
    wxStaticText* _estimateText = nullptr;
    wxGauge* _gauge = nullptr;
    wxStaticText* _statusText = nullptr;
    wxButton* _startBtn = nullptr;
    wxButton* _cancelBtn = nullptr;
    wxButton* _closeBtn = nullptr;
};

wxPoint clampWindowPosToDisplays(int x, int y, int w, int h) {
    const int displayIdx = wxDisplay::GetFromPoint(wxPoint(x + w / 2, y + 20));
    const wxDisplay disp(displayIdx != wxNOT_FOUND ? displayIdx : 0);
    const wxRect area = disp.GetClientArea();
    const int cx = std::clamp(x, area.GetLeft(), std::max(area.GetLeft(), area.GetRight() - std::min(w, 120)));
    const int cy = std::clamp(y, area.GetTop(), std::max(area.GetTop(), area.GetBottom() - std::min(h, 80)));
    return wxPoint(cx, cy);
}

std::string pathToFileUrl(const std::string& nativePath) {
    std::string p = nativePath;
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.rfind("file://", 0) == 0) {
        return p;
    }
    if (!p.empty() && p[0] == '/') {
        return "file://" + p;
    }
    return "file:///" + p;
}

wxString findLocalKoreaLayerJson() {
    const wxFileName exeDir(wxStandardPaths::Get().GetExecutablePath());
    wxArrayString candidates;
    // Prefer higher-detail MARTINI RTIN terrain (zoom 0..12) if generated, fallback to regular grid terrain
    candidates.Add("data\\korea-terrain-rtin\\layer.json");
    candidates.Add(exeDir.GetPath() + "\\data\\korea-terrain-rtin\\layer.json");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data\\korea-terrain-rtin\\layer.json");
    candidates.Add("data\\korea-terrain\\layer.json");
    candidates.Add(exeDir.GetPath() + "\\data\\korea-terrain\\layer.json");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data\\korea-terrain\\layer.json");
    for (const auto& c : candidates) {
        wxFileName fn(c);
        fn.Normalize(wxPATH_NORM_ABSOLUTE | wxPATH_NORM_DOTS);
        if (fn.FileExists()) {
            return fn.GetFullPath();
        }
    }
    return wxEmptyString;
}

} // namespace

MainFrame::MainFrame()
    : wxFrame(nullptr, wxID_ANY, "Cesium Native 3D Terrain Viewer (wxWidgets)", wxDefaultPosition, wxSize(1280, 820)),
      _statusTimer(this, ID_STATUS_TIMER) {
    wxString envToken;
    if (wxGetEnv("CESIUM_ION_TOKEN", &envToken) && !envToken.IsEmpty()) {
        _lastIonToken = envToken;
    }

    buildMenuBar();

    auto* topSizer = new wxBoxSizer(wxVERTICAL);

    // Compact top control bar
    auto* controlPanel = new wxPanel(this);
    auto* barSizer = new wxBoxSizer(wxHORIZONTAL);

    auto* btnIon = new wxButton(controlPanel, ID_CONNECT_ION, "Connect Cesium Ion...");
    auto* btnUrl = new wxButton(controlPanel, ID_OPEN_URL, "Open URL...");
    auto* btnLocal = new wxButton(controlPanel, ID_OPEN_LOCAL, "Open tileset.json...");
    auto* btnIgc = new wxButton(controlPanel, ID_OPEN_IGC, "Open IGC...");
    _focusTrackBtn = new wxButton(controlPanel, ID_FOCUS_IGC, "Focus Track");
    _focusTrackBtn->Enable(false);
    _recordBtn = new wxButton(controlPanel, ID_TOGGLE_RECORD, "Record");
    _recordBtn->SetToolTip("Start/Stop MP4 video capture of the 3D map (saved to data/capture_YYYYMMDD_HHMMSS.mp4)");

    wxArrayString presets;
    presets.Add("Global View");
    presets.Add("Seoul / Namsan");
    presets.Add("Jeju / Hallasan");
    presets.Add("Mt. Everest");
    presets.Add("Grand Canyon");
    _presetChoice = new wxChoice(controlPanel, ID_TOOLBAR_PRESET_CHOICE, wxDefaultPosition, wxSize(140, -1), presets);
    _presetChoice->SetSelection(0);

    wxArrayString terrains;
    terrains.Add("Local Korea SRTM");
    terrains.Add("Cesium Ion Terrain");
    terrains.Add("Custom URL / File");
    _terrainChoice = new wxChoice(controlPanel, ID_TOOLBAR_TERRAIN_CHOICE, wxDefaultPosition, wxSize(145, -1), terrains);
    _terrainChoice->SetSelection(0);

    wxArrayString overlays;
    overlays.Add("OpenStreetMap (Cache)");
    overlays.Add("Esri Satellite (Cache)");
    overlays.Add("Local OSM (Offline)");
    overlays.Add("Local Esri (Offline)");
    overlays.Add("Cesium Ion Bing");
    overlays.Add("None (Elevation)");
    _overlayChoice = new wxChoice(controlPanel, ID_TOOLBAR_OVERLAY_CHOICE, wxDefaultPosition, wxSize(160, -1), overlays);
    _overlayChoice->SetSelection(0);

    barSizer->Add(btnIon, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->Add(btnUrl, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->Add(btnLocal, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->AddSpacer(6);
    barSizer->Add(btnIgc, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->Add(_focusTrackBtn, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->Add(_recordBtn, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->AddSpacer(6);
    barSizer->Add(new wxStaticText(controlPanel, wxID_ANY, "Terrain:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    barSizer->Add(_terrainChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->AddSpacer(6);
    barSizer->Add(new wxStaticText(controlPanel, wxID_ANY, "Overlay:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    barSizer->Add(_overlayChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);
    barSizer->AddSpacer(6);
    barSizer->Add(new wxStaticText(controlPanel, wxID_ANY, "Location:"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    barSizer->Add(_presetChoice, 0, wxALL | wxALIGN_CENTER_VERTICAL, 4);

    controlPanel->SetSizer(barSizer);
    topSizer->Add(controlPanel, 0, wxEXPAND);

    // OpenGL 3D Viewport
    _viewport = new GLViewport(this);
    topSizer->Add(_viewport, 1, wxEXPAND);

    SetSizer(topSizer);

    // Floating Flight Playback & Telemetry Window (wxFRAME_FLOAT_ON_PARENT)
    _flightFrame = new FlightControlFrame(this);
    _flightFrame->onHiddenByUser = [this]() {
        if (auto* mb = GetMenuBar()) {
            if (auto* item = mb->FindItem(ID_TOGGLE_PROFILE_PANEL)) {
                item->Check(false);
            }
        }
    };
    if (auto* panel = _flightFrame->panel()) {
        panel->onPlayPauseToggled = [this](bool play) {
            _viewport->setPlaying(play);
        };
        panel->onSpeedChanged = [this](double speed) {
            _viewport->setPlaybackSpeed(speed);
        };
        panel->onCameraModeChanged = [this](CameraFollowMode mode) {
            _viewport->setCameraFollowMode(mode);
        };
        panel->onHeadingLockToggled = [this](bool locked) {
            _viewport->setHeadingLocked(locked);
        };
        panel->onFutureTrackModeChanged = [this](FutureTrackMode mode) {
            _viewport->renderSettings().futureTrackMode = mode;
            _viewport->Refresh(false);
        };
        panel->onActiveTrackChanged = [this](size_t idx) {
            _viewport->setActiveTrackIndex(idx);
            _flightFrame->panel()->setTracks(&_viewport->getIgcTracks(), _viewport->getActiveTrackIndex());
        };
        panel->onAltitudeOffsetChanged = [this](double offsetM) {
            _viewport->setAltitudeOffsetMeters(offsetM);
            _flightFrame->panel()->setTracks(&_viewport->getIgcTracks(), _viewport->getActiveTrackIndex());
        };
        panel->onTerrainExaggerationChanged = [this](double scale) {
            _viewport->setTerrainExaggeration(scale);
        };
        panel->onFlightHeightRatioChanged = [this](double ratio) {
            _viewport->setFlightHeightRatio(ratio);
        };
        panel->onScrubTime = [this](double t) {
            _viewport->setPlaybackTime(t);
        };
    }

    CreateStatusBar(3);
    int widths[3] = {-2, -2, -1};
    SetStatusWidths(3, widths);
    SetStatusText("Ready - Connect to Cesium Ion or open a 3D Tileset", 0);

    // Event bindings
    Bind(wxEVT_MENU, &MainFrame::onConnectIon, this, ID_CONNECT_ION);
    Bind(wxEVT_BUTTON, &MainFrame::onConnectIon, this, ID_CONNECT_ION);
    Bind(wxEVT_MENU, &MainFrame::onOpenUrl, this, ID_OPEN_URL);
    Bind(wxEVT_BUTTON, &MainFrame::onOpenUrl, this, ID_OPEN_URL);
    Bind(wxEVT_MENU, &MainFrame::onOpenLocalFile, this, ID_OPEN_LOCAL);
    Bind(wxEVT_BUTTON, &MainFrame::onOpenLocalFile, this, ID_OPEN_LOCAL);
    Bind(wxEVT_MENU, &MainFrame::onLoadLocalKoreaTerrain, this, ID_LOAD_LOCAL_KOREA);
    Bind(wxEVT_MENU, &MainFrame::onOpenIgcFile, this, ID_OPEN_IGC);
    Bind(wxEVT_BUTTON, &MainFrame::onOpenIgcFile, this, ID_OPEN_IGC);
    Bind(wxEVT_MENU, &MainFrame::onAddIgcFile, this, ID_ADD_IGC);
    Bind(wxEVT_MENU, &MainFrame::onClearIgcTrack, this, ID_CLEAR_IGC);
    Bind(wxEVT_MENU, &MainFrame::onFocusIgcTrack, this, ID_FOCUS_IGC);
    Bind(wxEVT_BUTTON, &MainFrame::onFocusIgcTrack, this, ID_FOCUS_IGC);
    Bind(wxEVT_MENU, &MainFrame::onToggleRecord, this, ID_TOGGLE_RECORD);
    Bind(wxEVT_BUTTON, &MainFrame::onToggleRecord, this, ID_TOGGLE_RECORD);
    Bind(wxEVT_MENU, &MainFrame::onPrefetchTiles, this, ID_PREFETCH_TILES);
    Bind(wxEVT_MENU, &MainFrame::onClearIonCache, this, ID_CLEAR_ION_CACHE);
    Bind(wxEVT_MENU, &MainFrame::onUnloadTileset, this, ID_UNLOAD);
    Bind(wxEVT_CLOSE_WINDOW, &MainFrame::onClose, this);
    Bind(wxEVT_MENU, &MainFrame::onExit, this, wxID_EXIT);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(0); }, ID_OVERLAY_OSM);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(1); }, ID_OVERLAY_ESRI);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(2); }, ID_OVERLAY_LOCAL_OSM);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(3); }, ID_OVERLAY_LOCAL_ESRI);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(4); }, ID_OVERLAY_ION_BING);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOverlaySelected(5); }, ID_OVERLAY_NONE);
    Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { onTerrainSourceSelected(_terrainChoice->GetSelection()); }, ID_TOOLBAR_TERRAIN_CHOICE);
    Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { onOverlaySelected(_overlayChoice->GetSelection()); }, ID_TOOLBAR_OVERLAY_CHOICE);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onPresetSelected(0); }, ID_PRESET_GLOBAL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onPresetSelected(1); }, ID_PRESET_SEOUL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onPresetSelected(2); }, ID_PRESET_HALLASAN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onPresetSelected(3); }, ID_PRESET_EVEREST);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onPresetSelected(4); }, ID_PRESET_GRAND_CANYON);
    Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { onPresetSelected(_presetChoice->GetSelection()); }, ID_TOOLBAR_PRESET_CHOICE);
    Bind(wxEVT_MENU, &MainFrame::onGoToCoordinates, this, ID_GOTO_COORDS);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { _viewport->setSecondaryOverlay(SecondaryOverlayType::None); }, ID_SEC_OVERLAY_NONE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { _viewport->setSecondaryOverlay(SecondaryOverlayType::EsriPlaceLabels); }, ID_SEC_OVERLAY_LABELS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { _viewport->setSecondaryOverlay(SecondaryOverlayType::OpenStreetMapTranslucent); }, ID_SEC_OVERLAY_OSM_TRANSLUCENT);

    Bind(wxEVT_MENU, &MainFrame::onToggleWireframe, this, ID_TOGGLE_WIREFRAME);
    Bind(wxEVT_MENU, &MainFrame::onToggleLighting, this, ID_TOGGLE_LIGHTING);
    Bind(wxEVT_MENU, &MainFrame::onToggleFog, this, ID_TOGGLE_FOG);
    Bind(wxEVT_MENU, &MainFrame::onToggleElevationColor, this, ID_TOGGLE_ELEVATION);
    Bind(wxEVT_MENU, &MainFrame::onToggleReferenceGlobe, this, ID_TOGGLE_GLOBE);
    Bind(wxEVT_MENU, &MainFrame::onToggleIgcTrack, this, ID_TOGGLE_IGC_TRACK);
    Bind(wxEVT_MENU, &MainFrame::onToggleTrackCurtain, this, ID_TOGGLE_TRACK_CURTAIN);
    Bind(wxEVT_MENU, &MainFrame::onToggleProfilePanel, this, ID_TOGGLE_PROFILE_PANEL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        _viewport->renderSettings().trackColorMode = TrackColorMode::Altitude;
        _viewport->Refresh(false);
    }, ID_TRACK_COLOR_ALT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        _viewport->renderSettings().trackColorMode = TrackColorMode::ClimbRate;
        _viewport->Refresh(false);
    }, ID_TRACK_COLOR_VARIO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        _viewport->renderSettings().trackColorMode = TrackColorMode::ByTrack;
        _viewport->Refresh(false);
    }, ID_TRACK_COLOR_BY_TRACK);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onSetSse(4.0); }, ID_SSE_ULTRA);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onSetSse(8.0); }, ID_SSE_HIGH);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onSetSse(16.0); }, ID_SSE_NORMAL);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onSetSse(32.0); }, ID_SSE_FAST);

    const auto setExag = [this](double scale) {
        _viewport->setTerrainExaggeration(scale);
        if (_flightFrame && _flightFrame->panel()) {
            _flightFrame->panel()->setTerrainExaggeration(scale);
        }
    };
    Bind(wxEVT_MENU, [setExag](wxCommandEvent&) { setExag(1.0); }, ID_EXAG_1X);
    Bind(wxEVT_MENU, [setExag](wxCommandEvent&) { setExag(1.5); }, ID_EXAG_15X);
    Bind(wxEVT_MENU, [setExag](wxCommandEvent&) { setExag(2.0); }, ID_EXAG_2X);
    Bind(wxEVT_MENU, [setExag](wxCommandEvent&) { setExag(3.0); }, ID_EXAG_3X);

    Bind(wxEVT_MENU, &MainFrame::onShowControls, this, ID_HELP_CONTROLS);
    Bind(wxEVT_TIMER, &MainFrame::onStatusTimer, this, ID_STATUS_TIMER);

    _statusTimer.Start(100);
    Centre();

    loadAndApplySettings();
    activateBestAvailableTerrain();
    syncTerrainUi();
    syncOverlayUi();
}

void MainFrame::buildMenuBar() {
    auto* menuBar = new wxMenuBar();

    auto* fileMenu = new wxMenu();
    fileMenu->Append(ID_CONNECT_ION, "Connect &Cesium Ion...\tCtrl+I");
    fileMenu->Append(ID_OPEN_URL, "Open 3D Tiles &URL...\tCtrl+U");
    fileMenu->Append(ID_OPEN_LOCAL, "Open &Local tileset.json / layer.json...\tCtrl+O");
    fileMenu->Append(ID_LOAD_LOCAL_KOREA, "Load Local &Korea SRTM Terrain");
    fileMenu->AppendSeparator();
    fileMenu->Append(ID_OPEN_IGC, "Open &IGC Flight Log...\tCtrl+L");
    fileMenu->Append(ID_ADD_IGC, "&Add IGC Flight Log (Compare)...\tCtrl+Shift+L");
    fileMenu->Append(ID_CLEAR_IGC, "Clear All IGC Tracks");
    fileMenu->AppendSeparator();
    fileMenu->Append(ID_TOGGLE_RECORD, "Start / Stop Video &Capture\tF9");
    fileMenu->Append(ID_PREFETCH_TILES, "&Prefetch Offline Map Tiles...");
    fileMenu->Append(ID_CLEAR_ION_CACHE, "Clear Cesium Ion SQLite Cache");
    fileMenu->Append(ID_UNLOAD, "Unload Tileset");
    fileMenu->AppendSeparator();
    fileMenu->Append(wxID_EXIT, "E&xit\tAlt+F4");
    menuBar->Append(fileMenu, "&File");

    auto* cameraMenu = new wxMenu();
    cameraMenu->Append(ID_PRESET_GLOBAL, "&Global View\t1");
    cameraMenu->Append(ID_PRESET_SEOUL, "&Seoul / Namsan\t2");
    cameraMenu->Append(ID_PRESET_HALLASAN, "&Jeju / Hallasan\t3");
    cameraMenu->Append(ID_PRESET_EVEREST, "Mt. &Everest\t4");
    cameraMenu->Append(ID_PRESET_GRAND_CANYON, "Grand &Canyon\t5");
    cameraMenu->AppendSeparator();
    cameraMenu->Append(ID_FOCUS_IGC, "&Focus on IGC Track\tF");
    cameraMenu->Append(ID_GOTO_COORDS, "Go to &Coordinates...\tCtrl+G");
    menuBar->Append(cameraMenu, "&Camera");

    auto* viewMenu = new wxMenu();
    viewMenu->AppendCheckItem(ID_TOGGLE_WIREFRAME, "&Wireframe Mode\tW")->Check(false);
    viewMenu->AppendCheckItem(ID_TOGGLE_LIGHTING, "Directional &Lighting\tL")->Check(true);
    viewMenu->AppendCheckItem(ID_TOGGLE_FOG, "Atmospheric &Fog / Haze")->Check(true);
    viewMenu->AppendCheckItem(ID_TOGGLE_ELEVATION, "&Elevation Color Fallback\tE")->Check(true);
    viewMenu->AppendCheckItem(ID_TOGGLE_GLOBE, "Reference WGS84 &Grid\tG")->Check(true);
    viewMenu->AppendSeparator();
    viewMenu->AppendCheckItem(ID_TOGGLE_IGC_TRACK, "Show &IGC Flight Track")->Check(true);
    viewMenu->AppendCheckItem(ID_TOGGLE_TRACK_CURTAIN, "Show Track &Curtain")->Check(true);
    viewMenu->AppendCheckItem(ID_TOGGLE_PROFILE_PANEL, "Show &Flight Control Window")->Check(false);

    auto* trackColorMenu = new wxMenu();
    trackColorMenu->AppendRadioItem(ID_TRACK_COLOR_ALT, "By Altitude")->Check(true);
    trackColorMenu->AppendRadioItem(ID_TRACK_COLOR_VARIO, "By Climb Rate (Vario)");
    trackColorMenu->AppendRadioItem(ID_TRACK_COLOR_BY_TRACK, "By Pilot / Track");
    viewMenu->AppendSubMenu(trackColorMenu, "IGC Track Color");
    viewMenu->AppendSeparator();

    auto* overlayMenu = new wxMenu();
    overlayMenu->AppendRadioItem(ID_OVERLAY_OSM, "&OpenStreetMap (Auto-Cache to data/imagery/osm)")->Check(true);
    overlayMenu->AppendRadioItem(ID_OVERLAY_ESRI, "&Esri Satellite (Auto-Cache to data/imagery/esri)");
    overlayMenu->AppendRadioItem(ID_OVERLAY_LOCAL_OSM, "&Local OSM Only (data/imagery/osm)");
    overlayMenu->AppendRadioItem(ID_OVERLAY_LOCAL_ESRI, "Local &Satellite Only (data/imagery/esri)");
    overlayMenu->AppendRadioItem(ID_OVERLAY_ION_BING, "Cesium Ion &Bing Aerial (Asset #2)");
    overlayMenu->AppendRadioItem(ID_OVERLAY_NONE, "&None (Elevation Shading)");
    viewMenu->AppendSubMenu(overlayMenu, "Imagery &Overlay");

    auto* secOverlayMenu = new wxMenu();
    secOverlayMenu->AppendRadioItem(ID_SEC_OVERLAY_NONE, "&None")->Check(true);
    secOverlayMenu->AppendRadioItem(ID_SEC_OVERLAY_LABELS, "Esri Place &Labels & Borders");
    secOverlayMenu->AppendRadioItem(ID_SEC_OVERLAY_OSM_TRANSLUCENT, "&OpenStreetMap Translucent (45%)");
    viewMenu->AppendSubMenu(secOverlayMenu, "&Secondary Overlay (Blend)");
    viewMenu->AppendSeparator();

    auto* sseMenu = new wxMenu();
    sseMenu->AppendRadioItem(ID_SSE_ULTRA, "Ultra (SSE 4)");
    sseMenu->AppendRadioItem(ID_SSE_HIGH, "High (SSE 8)");
    sseMenu->AppendRadioItem(ID_SSE_NORMAL, "Normal (SSE 16)")->Check(true);
    sseMenu->AppendRadioItem(ID_SSE_FAST, "Fast (SSE 32)");
    viewMenu->AppendSubMenu(sseMenu, "Detail Quality (SSE)");

    auto* exagMenu = new wxMenu();
    exagMenu->AppendRadioItem(ID_EXAG_1X, "1.0x (Real Scale)")->Check(true);
    exagMenu->AppendRadioItem(ID_EXAG_15X, "1.5x (Moderate Relief)");
    exagMenu->AppendRadioItem(ID_EXAG_2X, "2.0x (Enhanced Mountains)");
    exagMenu->AppendRadioItem(ID_EXAG_3X, "3.0x (Dramatic Relief)");
    viewMenu->AppendSubMenu(exagMenu, "Terrain Vertical &Exaggeration");
    menuBar->Append(viewMenu, "&View");

    auto* helpMenu = new wxMenu();
    helpMenu->Append(ID_HELP_CONTROLS, "&Controls && Info");
    menuBar->Append(helpMenu, "&Help");

    SetMenuBar(menuBar);
}

void MainFrame::onConnectIon(wxCommandEvent& /*event*/) {
    IonConnectDialog dlg(this, _lastIonToken);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    const wxString token = dlg.getToken();
    if (token.IsEmpty()) {
        wxMessageBox("Please enter a valid Cesium Ion Access Token.", "Cesium Ion", wxOK | wxICON_WARNING, this);
        return;
    }

    _lastIonToken = token;
    _ionTerrainAssetId = dlg.getAssetId();
    _terrainSource = TerrainSourceType::CesiumIon;
    _viewport->loadIonTileset(_ionTerrainAssetId, token.ToStdString(), dlg.getImageryType(), 2);
    syncTerrainUi();
    syncOverlayUi();
}

void MainFrame::onOpenUrl(wxCommandEvent& /*event*/) {
    UrlOpenDialog dlg(this);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    const wxString url = dlg.getUrl();
    if (url.IsEmpty()) {
        return;
    }
    _customTerrainUrl = url;
    _terrainSource = TerrainSourceType::CustomUrl;
    _viewport->loadUrlTileset(
        url.ToStdString(),
        dlg.useOsm() ? ImageryProviderType::OpenStreetMap : ImageryProviderType::None);
    syncTerrainUi();
    syncOverlayUi();
}

void MainFrame::onOpenLocalFile(wxCommandEvent& /*event*/) {
    wxString defaultDir;
    const wxString localLayer = findLocalKoreaLayerJson();
    if (!localLayer.IsEmpty()) {
        defaultDir = wxFileName(localLayer).GetPath();
    }

    wxFileDialog dlg(
        this,
        "Open Local 3D Tileset or Terrain Layer",
        defaultDir,
        "",
        "3D Tiles / Terrain (*.json)|*.json|All files (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    const wxString path = dlg.GetPath();
    const bool isTerrainLayer = wxFileName(path).GetFullName().Lower() == "layer.json";
    const std::string fileUrl = pathToFileUrl(path.ToStdString());
    _customTerrainUrl = wxString::FromUTF8(fileUrl);
    _terrainSource = TerrainSourceType::CustomUrl;
    _viewport->loadUrlTileset(
        fileUrl,
        isTerrainLayer ? _viewport->getImageryOverlay() : ImageryProviderType::None);
    syncTerrainUi();
    syncOverlayUi();
}

void MainFrame::onLoadLocalKoreaTerrain(wxCommandEvent& /*event*/) {
    const wxString localLayer = findLocalKoreaLayerJson();
    if (localLayer.IsEmpty()) {
        wxMessageBox(
            "Local Korea SRTM terrain (data/korea-terrain/layer.json) was not found.\n"
            "Run srtm_to_terrain.exe first to generate it.",
            "Local Terrain Not Found",
            wxOK | wxICON_INFORMATION,
            this);
        return;
    }
    _terrainSource = TerrainSourceType::LocalKoreaSrtm;
    _viewport->loadUrlTileset(
        pathToFileUrl(localLayer.ToStdString()),
        _viewport->getImageryOverlay());
    _viewport->flyTo(127.8, 36.4, 300.0, 520000.0, 0.0, 52.0);
    syncTerrainUi();
    syncOverlayUi();
}

void MainFrame::openIgcFilePath(const wxString& path, bool append) {
    std::string err;
    if (!_viewport->loadIgcTrack(path.ToStdString(), append, err)) {
        wxMessageBox(wxString::FromUTF8(err), "IGC Load Error", wxOK | wxICON_ERROR, this);
        return;
    }

    syncTrackUi();
}

void MainFrame::syncTrackUi() {
    const auto& tracks = _viewport->getIgcTracks();
    const bool hasTracks = !tracks.empty();

    if (_focusTrackBtn) {
        _focusTrackBtn->Enable(hasTracks);
    }
    if (_flightFrame && _flightFrame->panel()) {
        auto* panel = _flightFrame->panel();
        panel->setTracks(&tracks, _viewport->getActiveTrackIndex());
        panel->setAltitudeOffsetMeters(_viewport->getAltitudeOffsetMeters());
        panel->setTerrainExaggeration(_viewport->getTerrainExaggeration());
        panel->setFlightHeightRatio(_viewport->getFlightHeightRatio());
        panel->setCameraMode(_viewport->getCameraFollowMode());
        panel->setHeadingLocked(_viewport->isHeadingLocked());
        panel->setFutureTrackMode(_viewport->renderSettings().futureTrackMode);

        if (hasTracks && !_flightFrame->IsShown()) {
            _flightFrame->Show(true);
            if (auto* mb = GetMenuBar()) {
                if (auto* item = mb->FindItem(ID_TOGGLE_PROFILE_PANEL)) {
                    item->Check(true);
                }
            }
        }
    }
    if (auto* mb = GetMenuBar()) {
        int colorId = ID_TRACK_COLOR_ALT;
        if (_viewport->renderSettings().trackColorMode == TrackColorMode::ClimbRate) colorId = ID_TRACK_COLOR_VARIO;
        else if (_viewport->renderSettings().trackColorMode == TrackColorMode::ByTrack) colorId = ID_TRACK_COLOR_BY_TRACK;
        if (auto* item = mb->FindItem(colorId)) {
            item->Check(true);
        }
    }
}

void MainFrame::onOpenIgcFile(wxCommandEvent& /*event*/) {
    wxString defaultDir;
    const wxFileName exeDir(wxStandardPaths::Get().GetExecutablePath());
    wxArrayString candidates;
    candidates.Add("data\\example");
    candidates.Add(exeDir.GetPath() + "\\data\\example");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data\\example");
    candidates.Add("data");
    candidates.Add(exeDir.GetPath() + "\\data");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data");
    for (const auto& dir : candidates) {
        if (wxDirExists(dir)) {
            defaultDir = dir;
            break;
        }
    }

    wxFileDialog dlg(
        this,
        "Open Paragliding IGC Flight Log(s)",
        defaultDir,
        "",
        "IGC Flight Logs (*.igc)|*.igc|All files (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    wxArrayString paths;
    dlg.GetPaths(paths);
    for (size_t i = 0; i < paths.GetCount(); ++i) {
        openIgcFilePath(paths[i], i > 0);
    }
}

void MainFrame::onAddIgcFile(wxCommandEvent& /*event*/) {
    wxString defaultDir;
    const wxFileName exeDir(wxStandardPaths::Get().GetExecutablePath());
    wxArrayString candidates;
    candidates.Add("data\\example");
    candidates.Add(exeDir.GetPath() + "\\data\\example");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data\\example");
    candidates.Add("data");
    candidates.Add(exeDir.GetPath() + "\\data");
    candidates.Add(exeDir.GetPath() + "\\..\\..\\data");
    for (const auto& dir : candidates) {
        if (wxDirExists(dir)) {
            defaultDir = dir;
            break;
        }
    }

    wxFileDialog dlg(
        this,
        "Add IGC Flight Log(s) for Comparison",
        defaultDir,
        "",
        "IGC Flight Logs (*.igc)|*.igc|All files (*.*)|*.*",
        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (dlg.ShowModal() != wxID_OK) {
        return;
    }

    wxArrayString paths;
    dlg.GetPaths(paths);
    for (size_t i = 0; i < paths.GetCount(); ++i) {
        openIgcFilePath(paths[i], true);
    }
}

void MainFrame::onClearIgcTrack(wxCommandEvent& /*event*/) {
    _viewport->clearIgcTracks();
    if (_flightFrame && _flightFrame->IsShown()) {
        _flightFrame->Hide();
        if (auto* mb = GetMenuBar()) {
            if (auto* item = mb->FindItem(ID_TOGGLE_PROFILE_PANEL)) {
                item->Check(false);
            }
        }
    }
    syncTrackUi();
}

void MainFrame::onFocusIgcTrack(wxCommandEvent& /*event*/) {
    _viewport->focusOnIgcTracks();
}

void MainFrame::onToggleProfilePanel(wxCommandEvent& event) {
    if (_flightFrame) {
        _flightFrame->Show(event.IsChecked());
        if (event.IsChecked()) {
            _flightFrame->Raise();
        }
    }
}

void MainFrame::onPrefetchTiles(wxCommandEvent& /*event*/) {
    PrefetchTilesDialog dlg(
        this,
        _viewport->getOsmImageryDir(),
        _viewport->getIgcTracks(),
        _viewport->getCamera());
    dlg.ShowModal();
}

void MainFrame::onClearIonCache(wxCommandEvent& /*event*/) {
    _viewport->clearIonCache();
    wxMessageBox(
        wxString::Format(
            "Cesium Ion SQLite cache cleared.\nDB: %s",
            wxString::FromUTF8(_viewport->getIonCacheDbPath())),
        "Cache Cleared",
        wxOK | wxICON_INFORMATION,
        this);
}

void MainFrame::onToggleRecord(wxCommandEvent& /*event*/) {
    if (_viewport->isRecording()) {
        const std::string savedPath = _viewport->getRecordingPath();
        const uint64_t frames = _viewport->getRecordedFrameCount();
        stopRecordingIfActive();
        SetStatusText(
            wxString::Format("Saved video (%llu frames): %s",
                             static_cast<unsigned long long>(frames),
                             wxString::FromUTF8(savedPath)),
            0);
        return;
    }

    // Build timestamped filename in data/ folder: capture_YYYYMMDD_HHMMSS.mp4
    const wxDateTime now = wxDateTime::Now();
    const wxString fileName = now.Format("capture_%Y%m%d_%H%M%S.mp4");
    const std::filesystem::path dataDir =
        std::filesystem::path(_viewport->getOsmImageryDir()).parent_path();
    const std::filesystem::path outPath = dataDir / fileName.ToStdString();

    std::string err;
    if (!_viewport->startRecording(outPath, err, 30)) {
        wxMessageBox(wxString::FromUTF8(err), "Video Capture Error", wxOK | wxICON_ERROR, this);
        return;
    }

    // Lock window size while recording so encoder dimensions stay fixed
    const wxSize lockedSize = GetSize();
    SetMinSize(lockedSize);
    SetMaxSize(lockedSize);

    if (_recordBtn) {
        _recordBtn->SetLabel("Stop Rec");
        _recordBtn->SetForegroundColour(wxColour(200, 20, 20));
    }
}

void MainFrame::stopRecordingIfActive() {
    if (!_viewport || !_viewport->isRecording()) {
        return;
    }
    _viewport->stopRecording();

    // Unlock window resizing
    SetMinSize(wxSize(640, 480));
    SetMaxSize(wxDefaultSize);

    if (_recordBtn) {
        _recordBtn->SetLabel("Record");
        _recordBtn->SetForegroundColour(wxNullColour);
    }
}

void MainFrame::onClose(wxCloseEvent& event) {
    stopRecordingIfActive();
    saveCurrentSettings();
    event.Skip();
}

void MainFrame::loadAndApplySettings() {
    const std::filesystem::path settingsPath =
        std::filesystem::path(_viewport->getOsmImageryDir()).parent_path() / "viewer_settings.json";

    ViewerSettings s;
    const bool loaded = loadViewerSettings(settingsPath, s);
    if (!loaded) {
        _viewport->flyTo(127.8, 36.4, 300.0, 520000.0, 0.0, 52.0);
        return;
    }

    if (s.windowWidth >= 640 && s.windowHeight >= 480) {
        SetSize(s.windowWidth, s.windowHeight);
        if (s.hasWindowPos) {
            SetPosition(clampWindowPosToDisplays(s.windowX, s.windowY, s.windowWidth, s.windowHeight));
        } else {
            Centre();
        }
    }
    if (s.windowMaximized) {
        Maximize(true);
    }

    if (_flightFrame) {
        if (s.hasFlightWinRect && s.flightWinWidth >= 560 && s.flightWinHeight >= 100) {
            _flightFrame->setExpandedHeight(std::max(210, s.flightWinHeight));
            _flightFrame->SetSize(s.flightWinWidth, s.flightWinHeight);
            _flightFrame->SetPosition(clampWindowPosToDisplays(
                s.flightWinX, s.flightWinY, s.flightWinWidth, s.flightWinHeight));
        } else {
            const wxRect mr = GetRect();
            _flightFrame->SetPosition(clampWindowPosToDisplays(
                mr.GetLeft() + 40, mr.GetBottom() - 280, 860, 250));
        }
        if (s.flightWinCollapsed) {
            _flightFrame->applyCollapsedState(true);
        }
    }

    if (_lastIonToken.IsEmpty() && !s.ionAccessToken.empty()) {
        _lastIonToken = wxString::FromUTF8(s.ionAccessToken);
        _viewport->setIonCredentials(s.ionAccessToken, 2);
    }

    if (s.terrainSource >= 0 && s.terrainSource <= static_cast<int>(TerrainSourceType::CustomUrl)) {
        _terrainSource = static_cast<TerrainSourceType>(s.terrainSource);
    }
    _ionTerrainAssetId = (s.ionTerrainAssetId > 0) ? s.ionTerrainAssetId : 1;
    _customTerrainUrl = wxString::FromUTF8(s.customTerrainUrl);

    auto& rs = _viewport->renderSettings();
    rs.wireframe = s.wireframe;
    rs.enableLighting = s.enableLighting;
    rs.enableFog = s.enableFog;
    rs.elevationColorFallback = s.elevationColorFallback;
    rs.showReferenceGlobe = s.showReferenceGlobe;
    rs.showIgcTrack = s.showIgcTrack;
    rs.showTrackCurtain = s.showTrackCurtain;
    if (s.trackColorMode >= 0 && s.trackColorMode <= 2) {
        rs.trackColorMode = static_cast<TrackColorMode>(s.trackColorMode);
    }
    if (s.futureTrackMode >= 0 && s.futureTrackMode <= 2) {
        rs.futureTrackMode = static_cast<FutureTrackMode>(s.futureTrackMode);
    }
    if (s.cameraFollowMode >= 0 && s.cameraFollowMode <= 3) {
        _viewport->setCameraFollowMode(static_cast<CameraFollowMode>(s.cameraFollowMode));
    }

    _viewport->setMaximumScreenSpaceError(s.maxScreenSpaceError);
    _viewport->setTerrainExaggeration(s.terrainExaggeration);
    _viewport->setFlightHeightRatio(s.flightHeightRatio);
    _viewport->setAltitudeOffsetMeters(s.altitudeOffsetMeters);
    if (_flightFrame && _flightFrame->panel()) {
        _flightFrame->panel()->setTerrainExaggeration(s.terrainExaggeration);
        _flightFrame->panel()->setFlightHeightRatio(s.flightHeightRatio);
    }

    if (s.overlayType >= 0 && s.overlayType <= static_cast<int>(ImageryProviderType::IonBingAerial)) {
        auto type = static_cast<ImageryProviderType>(s.overlayType);
        if (type == ImageryProviderType::IonBingAerial && !_viewport->hasIonToken()) {
            type = ImageryProviderType::OpenStreetMap;
        }
        _viewport->setImageryOverlay(type);
    }

    if (s.secondaryOverlayType >= 0 && s.secondaryOverlayType <= 2) {
        _viewport->setSecondaryOverlay(static_cast<SecondaryOverlayType>(s.secondaryOverlayType));
    }

    if (s.hasCamera) {
        _viewport->flyTo(s.cameraLonDeg, s.cameraLatDeg, 0.0, s.cameraRangeMeters, s.cameraHeadingDeg, s.cameraPitchDeg, false);
    } else {
        _viewport->flyTo(127.8, 36.4, 300.0, 520000.0, 0.0, 52.0, false);
    }

    if (auto* mb = GetMenuBar()) {
        if (auto* it = mb->FindItem(ID_TOGGLE_WIREFRAME)) it->Check(rs.wireframe);
        if (auto* it = mb->FindItem(ID_TOGGLE_LIGHTING)) it->Check(rs.enableLighting);
        if (auto* it = mb->FindItem(ID_TOGGLE_FOG)) it->Check(rs.enableFog);
        if (auto* it = mb->FindItem(ID_TOGGLE_ELEVATION)) it->Check(rs.elevationColorFallback);
        if (auto* it = mb->FindItem(ID_TOGGLE_GLOBE)) it->Check(rs.showReferenceGlobe);
        if (auto* it = mb->FindItem(ID_TOGGLE_IGC_TRACK)) it->Check(rs.showIgcTrack);
        if (auto* it = mb->FindItem(ID_TOGGLE_TRACK_CURTAIN)) it->Check(rs.showTrackCurtain);
        int secId = ID_SEC_OVERLAY_NONE;
        if (s.secondaryOverlayType == 1) secId = ID_SEC_OVERLAY_LABELS;
        else if (s.secondaryOverlayType == 2) secId = ID_SEC_OVERLAY_OSM_TRANSLUCENT;
        if (auto* it = mb->FindItem(secId)) it->Check(true);
        int sseId = ID_SSE_NORMAL;
        if (s.maxScreenSpaceError <= 5.0) sseId = ID_SSE_ULTRA;
        else if (s.maxScreenSpaceError <= 10.0) sseId = ID_SSE_HIGH;
        else if (s.maxScreenSpaceError >= 24.0) sseId = ID_SSE_FAST;
        if (auto* it = mb->FindItem(sseId)) it->Check(true);
    }
}

void MainFrame::saveCurrentSettings() {
    if (!_viewport) return;

    ViewerSettings s;
    s.terrainSource = static_cast<int>(_terrainSource);
    s.ionTerrainAssetId = _ionTerrainAssetId;
    s.customTerrainUrl = _customTerrainUrl.ToStdString();
    s.overlayType = static_cast<int>(_viewport->getImageryOverlay());
    s.secondaryOverlayType = static_cast<int>(_viewport->getSecondaryOverlay());
    s.maxScreenSpaceError = _viewport->getMaximumScreenSpaceError();

    const auto& rs = _viewport->renderSettings();
    s.wireframe = rs.wireframe;
    s.enableLighting = rs.enableLighting;
    s.enableFog = rs.enableFog;
    s.elevationColorFallback = rs.elevationColorFallback;
    s.showReferenceGlobe = rs.showReferenceGlobe;
    s.showIgcTrack = rs.showIgcTrack;
    s.showTrackCurtain = rs.showTrackCurtain;
    s.trackColorMode = static_cast<int>(rs.trackColorMode);
    s.futureTrackMode = static_cast<int>(rs.futureTrackMode);
    s.cameraFollowMode = static_cast<int>(_viewport->getCameraFollowMode());
    s.altitudeOffsetMeters = _viewport->getAltitudeOffsetMeters();
    s.terrainExaggeration = _viewport->getTerrainExaggeration();
    s.flightHeightRatio = _viewport->getFlightHeightRatio();

    const auto& cam = _viewport->getCamera();
    s.hasCamera = true;
    s.cameraLonDeg = cam.getTargetLonDeg();
    s.cameraLatDeg = cam.getTargetLatDeg();
    s.cameraRangeMeters = cam.getRangeMeters();
    s.cameraHeadingDeg = cam.getHeadingDeg();
    s.cameraPitchDeg = cam.getPitchDeg();

    s.windowMaximized = IsMaximized();
    if (!s.windowMaximized) {
        const wxPoint pos = GetPosition();
        const wxSize sz = GetSize();
        s.hasWindowPos = true;
        s.windowX = pos.x;
        s.windowY = pos.y;
        s.windowWidth = sz.GetWidth();
        s.windowHeight = sz.GetHeight();
    }

    if (_flightFrame) {
        const wxPoint fp = _flightFrame->GetPosition();
        const wxSize fs = _flightFrame->GetSize();
        s.hasFlightWinRect = true;
        s.flightWinX = fp.x;
        s.flightWinY = fp.y;
        s.flightWinWidth = fs.GetWidth();
        s.flightWinHeight = _flightFrame->isCollapsed() ? _flightFrame->getExpandedHeight() : fs.GetHeight();
        s.flightWinCollapsed = _flightFrame->isCollapsed();
    }
    s.ionAccessToken = _lastIonToken.ToStdString();

    const std::filesystem::path settingsPath =
        std::filesystem::path(_viewport->getOsmImageryDir()).parent_path() / "viewer_settings.json";
    saveViewerSettings(settingsPath, s);
}

void MainFrame::activateBestAvailableTerrain() {
    const auto isCustomUrlUsable = [this]() -> bool {
        if (_customTerrainUrl.IsEmpty()) return false;
        const std::string u = _customTerrainUrl.ToStdString();
        if (u.rfind("file:///", 0) == 0) {
            std::error_code ec;
            return std::filesystem::exists(u.substr(8), ec);
        }
        return true;
    };

    const wxString localKorea = findLocalKoreaLayerJson();
    const bool hasLocalKorea = !localKorea.IsEmpty();
    const bool hasIon = !_lastIonToken.IsEmpty();
    const bool hasCustom = isCustomUrlUsable();

    // Ensure overlay is valid (fallback from Ion Bing if no token)
    ImageryProviderType overlay = _viewport->getImageryOverlay();
    if (overlay == ImageryProviderType::IonBingAerial && !hasIon) {
        overlay = ImageryProviderType::OpenStreetMap;
        _viewport->setImageryOverlay(overlay);
    }

    // 1. Try user's selected/saved terrain source first
    if (_terrainSource == TerrainSourceType::CesiumIon && hasIon) {
        _viewport->loadIonTileset(_ionTerrainAssetId, _lastIonToken.ToStdString(), overlay, 2);
        return;
    }
    if (_terrainSource == TerrainSourceType::CustomUrl && hasCustom) {
        _viewport->loadUrlTileset(_customTerrainUrl.ToStdString(), overlay);
        return;
    }
    if (_terrainSource == TerrainSourceType::LocalKoreaSrtm && hasLocalKorea) {
        _viewport->loadUrlTileset(pathToFileUrl(localKorea.ToStdString()), overlay);
        return;
    }

    // 2. Automatic fallback chain so a displayable terrain is guaranteed
    if (hasLocalKorea) {
        _terrainSource = TerrainSourceType::LocalKoreaSrtm;
        _viewport->loadUrlTileset(pathToFileUrl(localKorea.ToStdString()), overlay);
        return;
    }
    if (hasIon) {
        _terrainSource = TerrainSourceType::CesiumIon;
        _viewport->loadIonTileset(_ionTerrainAssetId, _lastIonToken.ToStdString(), overlay, 2);
        return;
    }
    if (hasCustom) {
        _terrainSource = TerrainSourceType::CustomUrl;
        _viewport->loadUrlTileset(_customTerrainUrl.ToStdString(), overlay);
        return;
    }
}

void MainFrame::onTerrainSourceSelected(int sourceIndex) {
    const ImageryProviderType overlay = _viewport->getImageryOverlay();

    if (sourceIndex == 0) {
        const wxString localLayer = findLocalKoreaLayerJson();
        if (localLayer.IsEmpty()) {
            wxMessageBox(
                "Local Korea SRTM terrain (data/korea-terrain/layer.json) was not found.",
                "Local Terrain Not Found",
                wxOK | wxICON_WARNING,
                this);
            syncTerrainUi();
            return;
        }
        _terrainSource = TerrainSourceType::LocalKoreaSrtm;
        _viewport->loadUrlTileset(pathToFileUrl(localLayer.ToStdString()), overlay);
    } else if (sourceIndex == 1) {
        if (_lastIonToken.IsEmpty()) {
            IonConnectDialog dlg(this, _lastIonToken);
            if (dlg.ShowModal() != wxID_OK || dlg.getToken().IsEmpty()) {
                syncTerrainUi();
                return;
            }
            _lastIonToken = dlg.getToken();
            _ionTerrainAssetId = dlg.getAssetId();
            _terrainSource = TerrainSourceType::CesiumIon;
            _viewport->loadIonTileset(_ionTerrainAssetId, _lastIonToken.ToStdString(), dlg.getImageryType(), 2);
            syncTerrainUi();
            syncOverlayUi();
            return;
        }
        _terrainSource = TerrainSourceType::CesiumIon;
        _viewport->loadIonTileset(_ionTerrainAssetId, _lastIonToken.ToStdString(), overlay, 2);
    } else if (sourceIndex == 2) {
        if (_customTerrainUrl.IsEmpty()) {
            wxCommandEvent dummy;
            onOpenLocalFile(dummy);
            return;
        }
        _terrainSource = TerrainSourceType::CustomUrl;
        _viewport->loadUrlTileset(_customTerrainUrl.ToStdString(), overlay);
    }
    syncTerrainUi();
}

void MainFrame::syncTerrainUi() {
    if (!_terrainChoice) return;
    int idx = 0;
    if (_terrainSource == TerrainSourceType::CesiumIon) idx = 1;
    else if (_terrainSource == TerrainSourceType::CustomUrl) idx = 2;
    _terrainChoice->SetSelection(idx);
}

void MainFrame::onOverlaySelected(int overlayIndex) {
    ImageryProviderType type = ImageryProviderType::OpenStreetMap;
    switch (overlayIndex) {
        case 0: type = ImageryProviderType::OpenStreetMap; break;
        case 1: type = ImageryProviderType::EsriWorldImagery; break;
        case 2: type = ImageryProviderType::LocalImagery; break;
        case 3: type = ImageryProviderType::LocalEsriImagery; break;
        case 4: {
            if (!_viewport->hasIonToken()) {
                if (!_lastIonToken.IsEmpty()) {
                    _viewport->setIonCredentials(_lastIonToken.ToStdString(), 2);
                } else {
                    wxTextEntryDialog dlg(
                        this,
                        "Enter Cesium Ion Access Token for Bing Maps Aerial (Asset #2):",
                        "Cesium Ion Token");
                    if (dlg.ShowModal() != wxID_OK || dlg.GetValue().Trim(true).Trim(false).IsEmpty()) {
                        syncOverlayUi();
                        return;
                    }
                    _lastIonToken = dlg.GetValue().Trim(true).Trim(false);
                    _viewport->setIonCredentials(_lastIonToken.ToStdString(), 2);
                }
            }
            type = ImageryProviderType::IonBingAerial;
            break;
        }
        case 5: type = ImageryProviderType::None; break;
        default: break;
    }

    _viewport->setImageryOverlay(type);
    syncOverlayUi();
}

void MainFrame::syncOverlayUi() {
    if (!_viewport) return;
    int choiceIdx = 0;
    int menuId = ID_OVERLAY_OSM;
    switch (_viewport->getImageryOverlay()) {
        case ImageryProviderType::OpenStreetMap:
            choiceIdx = 0; menuId = ID_OVERLAY_OSM; break;
        case ImageryProviderType::EsriWorldImagery:
            choiceIdx = 1; menuId = ID_OVERLAY_ESRI; break;
        case ImageryProviderType::LocalImagery:
            choiceIdx = 2; menuId = ID_OVERLAY_LOCAL_OSM; break;
        case ImageryProviderType::LocalEsriImagery:
            choiceIdx = 3; menuId = ID_OVERLAY_LOCAL_ESRI; break;
        case ImageryProviderType::IonBingAerial:
            choiceIdx = 4; menuId = ID_OVERLAY_ION_BING; break;
        case ImageryProviderType::None:
            choiceIdx = 5; menuId = ID_OVERLAY_NONE; break;
    }

    if (_overlayChoice) {
        _overlayChoice->SetSelection(choiceIdx);
    }
    if (auto* mb = GetMenuBar()) {
        if (auto* item = mb->FindItem(menuId)) {
            item->Check(true);
        }
    }
}

void MainFrame::onUnloadTileset(wxCommandEvent& /*event*/) {
    _viewport->unloadTileset();
}

void MainFrame::onExit(wxCommandEvent& /*event*/) {
    Close(true);
}

void MainFrame::onPresetSelected(int presetIndex) {
    if (_presetChoice && presetIndex >= 0 && presetIndex < static_cast<int>(_presetChoice->GetCount())) {
        _presetChoice->SetSelection(presetIndex);
    }

    switch (presetIndex) {
        case 0: // Global View (East Asia / Korea)
            _viewport->flyTo(127.0, 36.5, 0.0, 14000000.0, 0.0, 88.0);
            break;
        case 1: // Seoul / Namsan
            _viewport->flyTo(126.9882, 37.5512, 120.0, 12000.0, 20.0, 32.0);
            break;
        case 2: // Jeju / Hallasan
            _viewport->flyTo(126.5312, 33.3617, 1200.0, 18000.0, 35.0, 28.0);
            break;
        case 3: // Mt. Everest
            _viewport->flyTo(86.9250, 27.9881, 6500.0, 16000.0, 15.0, 24.0);
            break;
        case 4: // Grand Canyon
            _viewport->flyTo(-112.1129, 36.1069, 1500.0, 14000.0, 45.0, 28.0);
            break;
        default:
            break;
    }
}

void MainFrame::onGoToCoordinates(wxCommandEvent& /*event*/) {
    const auto& cam = _viewport->getCamera();
    GoToCoordsDialog dlg(this, cam.getTargetLonDeg(), cam.getTargetLatDeg(), cam.getRangeMeters());
    if (dlg.ShowModal() == wxID_OK) {
        _viewport->flyTo(dlg.getLon(), dlg.getLat(), 0.0, dlg.getRange(), cam.getHeadingDeg(), cam.getPitchDeg());
    }
}

void MainFrame::onToggleWireframe(wxCommandEvent& event) {
    _viewport->renderSettings().wireframe = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleLighting(wxCommandEvent& event) {
    _viewport->renderSettings().enableLighting = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleFog(wxCommandEvent& event) {
    _viewport->renderSettings().enableFog = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleElevationColor(wxCommandEvent& event) {
    _viewport->renderSettings().elevationColorFallback = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleReferenceGlobe(wxCommandEvent& event) {
    _viewport->renderSettings().showReferenceGlobe = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleIgcTrack(wxCommandEvent& event) {
    _viewport->renderSettings().showIgcTrack = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onToggleTrackCurtain(wxCommandEvent& event) {
    _viewport->renderSettings().showTrackCurtain = event.IsChecked();
    _viewport->Refresh(false);
}

void MainFrame::onSetSse(double sse) {
    _viewport->setMaximumScreenSpaceError(sse);
}

void MainFrame::onShowControls(wxCommandEvent& /*event*/) {
    wxMessageBox(
        "Cesium Native + wxWidgets 3D Terrain Viewer\n\n"
        "Mouse Controls:\n"
        "  - Left Drag: Pan across the globe\n"
        "  - Right / Middle Drag: Orbit (Heading & Pitch)\n"
        "  - Mouse Wheel: Zoom in / out\n\n"
        "Data Sources:\n"
        "  - File -> Connect Cesium Ion (Asset #1 = Cesium World Terrain)\n"
        "  - File -> Open 3D Tiles URL (tileset.json or layer.json)\n"
        "  - File -> Open Local tileset.json",
        "Controls & Info",
        wxOK | wxICON_INFORMATION,
        this);
}

void MainFrame::onStatusTimer(wxTimerEvent& /*event*/) {
    if (!_viewport) {
        return;
    }

    const TerrainStats stats = _viewport->getStats();
    const auto& tracks = _viewport->getIgcTracks();
    wxString statusLeft;
    if (!stats.lastError.empty()) {
        statusLeft = "Error: " + wxString::FromUTF8(stats.lastError);
    } else if (stats.hasTileset) {
        statusLeft = wxString::Format(
            "%s (%.0f%%)",
            wxString::FromUTF8(stats.sourceLabel),
            stats.loadProgress);
    } else {
        statusLeft = "Reference WGS84 Globe";
    }
    if (!tracks.empty()) {
        const size_t activeIdx = std::min(_viewport->getActiveTrackIndex(), tracks.size() - 1);
        const IgcTrack& track = tracks[activeIdx];
        if (tracks.size() == 1) {
            statusLeft += wxString::Format(
                "  |  IGC: %s (Max %.0fm, %.1fkm)",
                wxString::FromUTF8(track.displayName),
                track.maxAltMeters + track.altitudeOffsetMeters,
                track.totalDistanceMeters / 1000.0);
        } else {
            statusLeft += wxString::Format(
                "  |  IGC: %zu tracks (Active: %s)",
                tracks.size(),
                wxString::FromUTF8(track.displayName));
        }
    }
    SetStatusText(statusLeft, 0);

    if (_flightFrame && _flightFrame->IsShown() && _flightFrame->panel()) {
        _flightFrame->panel()->updatePlaybackState(
            _viewport->getPlaybackTime(),
            _viewport->getMaxTrackDuration(),
            _viewport->isPlaying(),
            _viewport->getActiveSample());
    }

    const auto& cam = _viewport->getCamera();
    const auto carto = cam.getCameraCartographic();
    const double latDeg = CesiumUtility::Math::radiansToDegrees(carto.latitude);
    const double lonDeg = CesiumUtility::Math::radiansToDegrees(carto.longitude);
    const double altM = carto.height;

    wxString altStr = (altM >= 10000.0)
        ? wxString::Format("%.1f km", altM / 1000.0)
        : wxString::Format("%.0f m", altM);

    wxString camStatus = wxString::Format(
        "Lat: %.4f  Lon: %.4f  Alt: %s  Hdg: %.0f  Pitch: %.0f",
        latDeg,
        lonDeg,
        altStr,
        cam.getHeadingDeg(),
        cam.getPitchDeg());
    if (_viewport->getCameraFollowMode() == CameraFollowMode::Pilot) {
        camStatus += wxString::Format("  FOV: %.0f", cam.getVerticalFovDegrees());
    }
    SetStatusText(camStatus, 1);

    wxString rightStatus = wxString::Format(
        "Tiles: %d/%d  Q:%d  FPS: %.1f",
        stats.tilesRendered,
        stats.tilesLoaded,
        stats.workerQueue + stats.mainQueue,
        _viewport->getFps());
    if (_viewport->isRecording()) {
        const int recSec = static_cast<int>(_viewport->getRecordingElapsedSeconds());
        rightStatus = wxString::Format(
            "REC %02d:%02d (%lluf)  |  %s",
            recSec / 60,
            recSec % 60,
            static_cast<unsigned long long>(_viewport->getRecordedFrameCount()),
            rightStatus);
    }
    SetStatusText(rightStatus, 2);
}
