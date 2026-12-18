#include "core/ViewerSettings.hpp"

#include <rapidjson/document.h>
#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>

#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace {

bool readBool(const rapidjson::Document& d, const char* key, bool fallback) {
    if (d.HasMember(key) && d[key].IsBool()) return d[key].GetBool();
    return fallback;
}

int readInt(const rapidjson::Document& d, const char* key, int fallback) {
    if (d.HasMember(key) && d[key].IsInt()) return d[key].GetInt();
    return fallback;
}

double readDouble(const rapidjson::Document& d, const char* key, double fallback) {
    if (d.HasMember(key) && d[key].IsNumber()) return d[key].GetDouble();
    return fallback;
}

std::string readString(const rapidjson::Document& d, const char* key, const std::string& fallback) {
    if (d.HasMember(key) && d[key].IsString()) return d[key].GetString();
    return fallback;
}

} // namespace

bool loadViewerSettings(const fs::path& filePath, ViewerSettings& outSettings) {
    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
        return false;
    }

    std::stringstream ss;
    ss << ifs.rdbuf();
    const std::string content = ss.str();

    rapidjson::Document doc;
    if (doc.Parse(content.c_str()).HasParseError() || !doc.IsObject()) {
        return false;
    }

    ViewerSettings s;
    s.terrainSource = readInt(doc, "terrainSource", s.terrainSource);
    if (doc.HasMember("ionTerrainAssetId") && doc["ionTerrainAssetId"].IsInt64()) {
        s.ionTerrainAssetId = doc["ionTerrainAssetId"].GetInt64();
    }
    s.customTerrainUrl = readString(doc, "customTerrainUrl", "");
    s.overlayType = readInt(doc, "overlayType", s.overlayType);
    s.secondaryOverlayType = readInt(doc, "secondaryOverlayType", s.secondaryOverlayType);
    s.maxScreenSpaceError = readDouble(doc, "maxScreenSpaceError", s.maxScreenSpaceError);
    s.wireframe = readBool(doc, "wireframe", s.wireframe);
    s.enableLighting = readBool(doc, "enableLighting", s.enableLighting);
    s.enableFog = readBool(doc, "enableFog", s.enableFog);
    s.elevationColorFallback = readBool(doc, "elevationColorFallback", s.elevationColorFallback);
    s.showReferenceGlobe = readBool(doc, "showReferenceGlobe", s.showReferenceGlobe);
    s.showIgcTrack = readBool(doc, "showIgcTrack", s.showIgcTrack);
    s.showTrackCurtain = readBool(doc, "showTrackCurtain", s.showTrackCurtain);
    s.showGliderDropLine = readBool(doc, "showGliderDropLine", s.showGliderDropLine);
    s.trackColorMode = readInt(doc, "trackColorMode", s.trackColorMode);
    s.futureTrackMode = readInt(doc, "futureTrackMode", s.futureTrackMode);
    s.cameraFollowMode = readInt(doc, "cameraFollowMode", s.cameraFollowMode);
    s.altitudeOffsetMeters = readDouble(doc, "altitudeOffsetMeters", s.altitudeOffsetMeters);
    s.terrainExaggeration = readDouble(doc, "terrainExaggeration", s.terrainExaggeration);
    s.flightHeightRatio = readDouble(doc, "flightHeightRatio", s.flightHeightRatio);

    s.hasCamera = readBool(doc, "hasCamera", false);
    s.cameraLonDeg = readDouble(doc, "cameraLonDeg", s.cameraLonDeg);
    s.cameraLatDeg = readDouble(doc, "cameraLatDeg", s.cameraLatDeg);
    s.cameraRangeMeters = readDouble(doc, "cameraRangeMeters", s.cameraRangeMeters);
    s.cameraHeadingDeg = readDouble(doc, "cameraHeadingDeg", s.cameraHeadingDeg);
    s.cameraPitchDeg = readDouble(doc, "cameraPitchDeg", s.cameraPitchDeg);

    s.hasWindowPos = readBool(doc, "hasWindowPos", false);
    s.windowX = readInt(doc, "windowX", s.windowX);
    s.windowY = readInt(doc, "windowY", s.windowY);
    s.windowWidth = readInt(doc, "windowWidth", s.windowWidth);
    s.windowHeight = readInt(doc, "windowHeight", s.windowHeight);
    s.windowMaximized = readBool(doc, "windowMaximized", s.windowMaximized);

    s.hasFlightWinRect = readBool(doc, "hasFlightWinRect", false);
    s.flightWinX = readInt(doc, "flightWinX", s.flightWinX);
    s.flightWinY = readInt(doc, "flightWinY", s.flightWinY);
    s.flightWinWidth = readInt(doc, "flightWinWidth", s.flightWinWidth);
    s.flightWinHeight = readInt(doc, "flightWinHeight", s.flightWinHeight);
    s.flightWinCollapsed = readBool(doc, "flightWinCollapsed", s.flightWinCollapsed);

    s.ionAccessToken = readString(doc, "ionAccessToken", "");

    outSettings = std::move(s);
    return true;
}

bool saveViewerSettings(const fs::path& filePath, const ViewerSettings& s) {
    std::error_code ec;
    fs::create_directories(filePath.parent_path(), ec);

    rapidjson::StringBuffer sb;
    rapidjson::PrettyWriter<rapidjson::StringBuffer> w(sb);

    w.StartObject();
    w.Key("terrainSource"); w.Int(s.terrainSource);
    w.Key("ionTerrainAssetId"); w.Int64(s.ionTerrainAssetId);
    w.Key("customTerrainUrl"); w.String(s.customTerrainUrl.c_str());
    w.Key("overlayType"); w.Int(s.overlayType);
    w.Key("secondaryOverlayType"); w.Int(s.secondaryOverlayType);
    w.Key("maxScreenSpaceError"); w.Double(s.maxScreenSpaceError);
    w.Key("wireframe"); w.Bool(s.wireframe);
    w.Key("enableLighting"); w.Bool(s.enableLighting);
    w.Key("enableFog"); w.Bool(s.enableFog);
    w.Key("elevationColorFallback"); w.Bool(s.elevationColorFallback);
    w.Key("showReferenceGlobe"); w.Bool(s.showReferenceGlobe);
    w.Key("showIgcTrack"); w.Bool(s.showIgcTrack);
    w.Key("showTrackCurtain"); w.Bool(s.showTrackCurtain);
    w.Key("showGliderDropLine"); w.Bool(s.showGliderDropLine);
    w.Key("trackColorMode"); w.Int(s.trackColorMode);
    w.Key("futureTrackMode"); w.Int(s.futureTrackMode);
    w.Key("cameraFollowMode"); w.Int(s.cameraFollowMode);
    w.Key("altitudeOffsetMeters"); w.Double(s.altitudeOffsetMeters);
    w.Key("terrainExaggeration"); w.Double(s.terrainExaggeration);
    w.Key("flightHeightRatio"); w.Double(s.flightHeightRatio);

    w.Key("hasCamera"); w.Bool(s.hasCamera);
    w.Key("cameraLonDeg"); w.Double(s.cameraLonDeg);
    w.Key("cameraLatDeg"); w.Double(s.cameraLatDeg);
    w.Key("cameraRangeMeters"); w.Double(s.cameraRangeMeters);
    w.Key("cameraHeadingDeg"); w.Double(s.cameraHeadingDeg);
    w.Key("cameraPitchDeg"); w.Double(s.cameraPitchDeg);

    w.Key("hasWindowPos"); w.Bool(s.hasWindowPos);
    w.Key("windowX"); w.Int(s.windowX);
    w.Key("windowY"); w.Int(s.windowY);
    w.Key("windowWidth"); w.Int(s.windowWidth);
    w.Key("windowHeight"); w.Int(s.windowHeight);
    w.Key("windowMaximized"); w.Bool(s.windowMaximized);

    w.Key("hasFlightWinRect"); w.Bool(s.hasFlightWinRect);
    w.Key("flightWinX"); w.Int(s.flightWinX);
    w.Key("flightWinY"); w.Int(s.flightWinY);
    w.Key("flightWinWidth"); w.Int(s.flightWinWidth);
    w.Key("flightWinHeight"); w.Int(s.flightWinHeight);
    w.Key("flightWinCollapsed"); w.Bool(s.flightWinCollapsed);

    w.Key("ionAccessToken"); w.String(s.ionAccessToken.c_str());
    w.EndObject();

    std::ofstream ofs(filePath, std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs << sb.GetString() << "\n";
    return ofs.good();
}
