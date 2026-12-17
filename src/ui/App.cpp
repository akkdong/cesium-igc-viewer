#include "ui/MainFrame.hpp"

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/msgdlg.h>

#include <exception>

class CesiumViewerApp final : public wxApp {
public:
    void OnInitCmdLine(wxCmdLineParser& parser) override {
        wxApp::OnInitCmdLine(parser);
        parser.AddParam(
            "IGC flight log file(s)",
            wxCMD_LINE_VAL_STRING,
            wxCMD_LINE_PARAM_OPTIONAL | wxCMD_LINE_PARAM_MULTIPLE);
    }

    bool OnCmdLineParsed(wxCmdLineParser& parser) override {
        if (!wxApp::OnCmdLineParsed(parser)) {
            return false;
        }
        for (size_t i = 0; i < parser.GetParamCount(); ++i) {
            _initialIgcPaths.Add(parser.GetParam(i));
        }
        return true;
    }

    bool OnInit() override {
        try {
            if (!wxApp::OnInit()) {
                return false;
            }
            auto* frame = new MainFrame();
            frame->Show(true);
            SetTopWindow(frame);

            bool first = true;
            for (const auto& path : _initialIgcPaths) {
                if (path.Lower().EndsWith(".igc")) {
                    frame->openIgcFilePath(path, !first);
                    first = false;
                }
            }
            return true;
        } catch (const std::exception& ex) {
            wxMessageBox(ex.what(), "Startup Error", wxOK | wxICON_ERROR);
            return false;
        }
    }

private:
    wxArrayString _initialIgcPaths;
};

wxIMPLEMENT_APP(CesiumViewerApp);
