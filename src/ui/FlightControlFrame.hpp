#pragma once

#include "ui/AltitudeProfilePanel.hpp"

#include <wx/frame.h>

#include <functional>

class FlightControlFrame final : public wxFrame {
public:
    explicit FlightControlFrame(wxWindow* parent);
    ~FlightControlFrame() override = default;

    AltitudeProfilePanel* panel() { return _panel; }

    void applyCollapsedState(bool collapsed);
    bool isCollapsed() const { return _panel ? _panel->isCollapsed() : false; }
    int getExpandedHeight() const { return _expandedHeight; }
    void setExpandedHeight(int h) { if (h >= 180) _expandedHeight = h; }

    std::function<void()> onHiddenByUser;

private:
    void onClose(wxCloseEvent& event);

    AltitudeProfilePanel* _panel = nullptr;
    int _expandedHeight = 250;
};
