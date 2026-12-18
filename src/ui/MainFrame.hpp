#pragma once

#include "core/ViewerSettings.hpp"

#include <wx/choice.h>
#include <wx/frame.h>
#include <wx/timer.h>

class FlightControlFrame;
class GLViewport;

class MainFrame final : public wxFrame {
public:
    MainFrame();
    ~MainFrame() override = default;

    void openIgcFilePath(const wxString& path, bool append = false);

private:
    void buildMenuBar();
    void buildToolBar();

    void onConnectIon(wxCommandEvent& event);
    void onOpenUrl(wxCommandEvent& event);
    void onOpenLocalFile(wxCommandEvent& event);
    void onLoadLocalKoreaTerrain(wxCommandEvent& event);
    void onOpenIgcFile(wxCommandEvent& event);
    void onAddIgcFile(wxCommandEvent& event);
    void onClearIgcTrack(wxCommandEvent& event);
    void onFocusIgcTrack(wxCommandEvent& event);
    void onToggleProfilePanel(wxCommandEvent& event);
    void onToggleRecord(wxCommandEvent& event);
    void stopRecordingIfActive();
    void syncTrackUi();
    void onPrefetchTiles(wxCommandEvent& event);
    void onClearIonCache(wxCommandEvent& event);
    void onUnloadTileset(wxCommandEvent& event);
    void onClose(wxCloseEvent& event);
    void onExit(wxCommandEvent& event);

    void loadAndApplySettings();
    void saveCurrentSettings();

    void onPresetSelected(int presetIndex);
    void onTerrainSourceSelected(int sourceIndex);
    void onOverlaySelected(int overlayIndex);
    void activateBestAvailableTerrain();
    void syncTerrainUi();
    void syncOverlayUi();
    void onGoToCoordinates(wxCommandEvent& event);

    void onToggleWireframe(wxCommandEvent& event);
    void onToggleLighting(wxCommandEvent& event);
    void onToggleFog(wxCommandEvent& event);
    void onToggleElevationColor(wxCommandEvent& event);
    void onToggleReferenceGlobe(wxCommandEvent& event);
    void onToggleIgcTrack(wxCommandEvent& event);
    void onToggleTrackCurtain(wxCommandEvent& event);
    void onToggleGliderDropLine(wxCommandEvent& event);
    void onSetSse(double sse);

    void onShowControls(wxCommandEvent& event);
    void onStatusTimer(wxTimerEvent& event);

    GLViewport* _viewport = nullptr;
    FlightControlFrame* _flightFrame = nullptr;
    wxChoice* _presetChoice = nullptr;
    wxChoice* _terrainChoice = nullptr;
    wxChoice* _overlayChoice = nullptr;
    wxButton* _focusTrackBtn = nullptr;
    wxButton* _recordBtn = nullptr;
    wxTimer _statusTimer;
    wxString _lastIonToken;
    TerrainSourceType _terrainSource = TerrainSourceType::LocalKoreaSrtm;
    int64_t _ionTerrainAssetId = 1;
    wxString _customTerrainUrl;
};
