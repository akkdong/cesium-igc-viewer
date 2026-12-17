#include "ui/FlightControlFrame.hpp"

#include <wx/sizer.h>

namespace {
constexpr int kCompactHeight = 108;
}

FlightControlFrame::FlightControlFrame(wxWindow* parent)
    : wxFrame(
          parent,
          wxID_ANY,
          "Flight Playback & Telemetry",
          wxDefaultPosition,
          wxSize(860, 250),
          wxDEFAULT_FRAME_STYLE | wxFRAME_FLOAT_ON_PARENT) {
    SetMinSize(wxSize(560, kCompactHeight));

    auto* sizer = new wxBoxSizer(wxVERTICAL);
    _panel = new AltitudeProfilePanel(this);
    sizer->Add(_panel, 1, wxEXPAND);
    SetSizer(sizer);

    _panel->onCollapseToggled = [this](bool collapsed) {
        applyCollapsedState(collapsed);
    };

    Bind(wxEVT_CLOSE_WINDOW, &FlightControlFrame::onClose, this);
}

void FlightControlFrame::applyCollapsedState(bool collapsed) {
    const wxSize cur = GetSize();
    if (collapsed) {
        if (!_panel->isCollapsed() && cur.GetHeight() > kCompactHeight + 20) {
            _expandedHeight = cur.GetHeight();
        }
        _panel->setCollapsed(true);
        SetSize(cur.GetWidth(), kCompactHeight);
    } else {
        _panel->setCollapsed(false);
        SetSize(cur.GetWidth(), std::max(210, _expandedHeight));
    }
    Layout();
}

void FlightControlFrame::onClose(wxCloseEvent& event) {
    if (event.CanVeto()) {
        event.Veto();
        Hide();
        if (onHiddenByUser) {
            onHiddenByUser();
        }
        return;
    }
    event.Skip();
}
