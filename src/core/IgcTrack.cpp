#include "core/IgcTrack.hpp"

#include <CesiumGeospatial/Cartographic.h>
#include <CesiumGeospatial/Ellipsoid.h>
#include <CesiumUtility/Math.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string_view>

namespace {

std::string trimString(std::string_view sv) {
    while (!sv.empty() && (sv.front() == ' ' || sv.front() == '\t' || sv.front() == '\r' || sv.front() == '\n')) {
        sv.remove_prefix(1);
    }
    while (!sv.empty() && (sv.back() == ' ' || sv.back() == '\t' || sv.back() == '\r' || sv.back() == '\n')) {
        sv.remove_suffix(1);
    }
    return std::string(sv);
}

bool parseSignedInt(std::string_view sv, int& outVal) {
    if (sv.empty()) return false;
    bool neg = false;
    size_t idx = 0;
    if (sv[0] == '-') {
        neg = true;
        idx = 1;
    } else if (sv[0] == '+') {
        idx = 1;
    }
    if (idx >= sv.size()) return false;

    int val = 0;
    for (; idx < sv.size(); ++idx) {
        const char c = sv[idx];
        if (c < '0' || c > '9') return false;
        val = val * 10 + (c - '0');
    }
    outVal = neg ? -val : val;
    return true;
}

bool parseUnsignedInt(std::string_view sv, int& outVal) {
    if (sv.empty()) return false;
    int val = 0;
    for (char c : sv) {
        if (c < '0' || c > '9') return false;
        val = val * 10 + (c - '0');
    }
    outVal = val;
    return true;
}

bool parseBRecord(std::string_view line, IgcFix& outFix, double& outUtcSeconds) {
    if (line.size() < 35 || line[0] != 'B') {
        return false;
    }

    int hh = 0, mm = 0, ss = 0;
    if (!parseUnsignedInt(line.substr(1, 2), hh) ||
        !parseUnsignedInt(line.substr(3, 2), mm) ||
        !parseUnsignedInt(line.substr(5, 2), ss)) {
        return false;
    }

    int latDeg = 0, latMin = 0, latMinFrac = 0;
    if (!parseUnsignedInt(line.substr(7, 2), latDeg) ||
        !parseUnsignedInt(line.substr(9, 2), latMin) ||
        !parseUnsignedInt(line.substr(11, 3), latMinFrac)) {
        return false;
    }
    const char latHemi = line[14];
    if (latHemi != 'N' && latHemi != 'S') {
        return false;
    }

    int lonDeg = 0, lonMin = 0, lonMinFrac = 0;
    if (!parseUnsignedInt(line.substr(15, 3), lonDeg) ||
        !parseUnsignedInt(line.substr(18, 2), lonMin) ||
        !parseUnsignedInt(line.substr(20, 3), lonMinFrac)) {
        return false;
    }
    const char lonHemi = line[23];
    if (lonHemi != 'E' && lonHemi != 'W') {
        return false;
    }

    const char validity = line[24];
    if (validity != 'A' && validity != 'V') {
        return false;
    }

    int pressAlt = 0;
    int gnssAlt = 0;
    if (!parseSignedInt(line.substr(25, 5), pressAlt) ||
        !parseSignedInt(line.substr(30, 5), gnssAlt)) {
        return false;
    }

    double lat = static_cast<double>(latDeg) +
                 (static_cast<double>(latMin) + static_cast<double>(latMinFrac) / 1000.0) / 60.0;
    if (latHemi == 'S') lat = -lat;

    double lon = static_cast<double>(lonDeg) +
                 (static_cast<double>(lonMin) + static_cast<double>(lonMinFrac) / 1000.0) / 60.0;
    if (lonHemi == 'W') lon = -lon;

    double alt = (validity == 'A' && gnssAlt != 0)
        ? static_cast<double>(gnssAlt)
        : static_cast<double>(pressAlt);

    outUtcSeconds = static_cast<double>(hh * 3600 + mm * 60 + ss);
    outFix.latDeg = lat;
    outFix.lonDeg = lon;
    outFix.pressureAltMeters = static_cast<double>(pressAlt);
    outFix.gnssAltMeters = static_cast<double>(gnssAlt);
    outFix.altMeters = alt;
    outFix.utcSeconds = outUtcSeconds;
    return true;
}

void parseHeaderRecord(std::string_view line, IgcTrack& track) {
    if (line.size() < 5 || line[0] != 'H') {
        return;
    }

    const auto colonPos = line.find(':');
    const std::string value = (colonPos != std::string_view::npos)
        ? trimString(line.substr(colonPos + 1))
        : "";

    if (line.rfind("HFPLT", 0) == 0 || line.rfind("HOPLT", 0) == 0) {
        if (!value.empty()) track.pilot = value;
    } else if (line.rfind("HFGTY", 0) == 0 || line.rfind("HOGTY", 0) == 0) {
        if (!value.empty()) track.glider = value;
    } else if (line.rfind("HFSIT", 0) == 0 || line.rfind("HOSIT", 0) == 0) {
        if (!value.empty()) track.site = value;
    } else if (line.rfind("HFALG", 0) == 0 || line.rfind("HOALG", 0) == 0) {
        if (value == "ELL") {
            track.isGeoidAltitude = false;
        } else if (value == "GEO") {
            track.isGeoidAltitude = true;
        }
    } else if (line.rfind("HFDTE", 0) == 0) {
        if (!value.empty()) {
            const auto comma = value.find(',');
            const std::string raw = (comma != std::string::npos) ? value.substr(0, comma) : value;
            if (raw.size() >= 6) {
                track.date = "20" + raw.substr(4, 2) + "-" + raw.substr(2, 2) + "-" + raw.substr(0, 2);
            }
        } else if (line.size() >= 11) {
            const std::string raw(line.substr(5, 6));
            track.date = "20" + raw.substr(4, 2) + "-" + raw.substr(2, 2) + "-" + raw.substr(0, 2);
        }
    }
}

double lerpAngleDeg(double a, double b, double t) {
    double diff = std::fmod(b - a + 540.0, 360.0) - 180.0;
    double res = std::fmod(a + diff * t + 360.0, 360.0);
    return res;
}

} // namespace

glm::vec3 getTrackPaletteColor(size_t index) {
    static const glm::vec3 kPalette[] = {
        glm::vec3(1.00f, 0.78f, 0.14f), // Vivid Gold
        glm::vec3(0.14f, 0.85f, 1.00f), // Electric Cyan
        glm::vec3(1.00f, 0.30f, 0.65f), // Hot Magenta
        glm::vec3(0.32f, 0.96f, 0.42f), // Neon Lime
        glm::vec3(1.00f, 0.48f, 0.18f), // Bright Coral
        glm::vec3(0.68f, 0.52f, 1.00f)  // Soft Violet
    };
    return kPalette[index % (sizeof(kPalette) / sizeof(kPalette[0]))];
}

void IgcTrack::applyAltitudeTransform(double offsetMeters, double scale) {
    altitudeOffsetMeters = offsetMeters;
    altitudeScale = std::clamp(scale, 0.1, 10.0);
    for (auto& fix : fixes) {
        const double visualAlt = (fix.altMeters + altitudeOffsetMeters) * altitudeScale;
        fix.ecef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
            CesiumGeospatial::Cartographic::fromDegrees(
                fix.lonDeg,
                fix.latDeg,
                visualAlt));
    }

    if (!isValid()) {
        return;
    }

    originEcef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
        CesiumGeospatial::Cartographic::fromDegrees(
            0.5 * (minLonDeg + maxLonDeg),
            0.5 * (minLatDeg + maxLatDeg),
            (0.5 * (minAltMeters + maxAltMeters) + altitudeOffsetMeters) * altitudeScale));

    double maxRadius = 0.0;
    for (const auto& fix : fixes) {
        maxRadius = std::max(maxRadius, glm::length(fix.ecef - originEcef));
    }
    boundingRadiusMeters = std::max(200.0, maxRadius);
}

IgcSample IgcTrack::sampleAtTime(double timeSeconds) const {
    IgcSample out;
    if (!isValid()) {
        return out;
    }

    const double clampedT = std::clamp(timeSeconds, 0.0, durationSeconds);
    auto it = std::lower_bound(
        fixes.begin(),
        fixes.end(),
        clampedT,
        [](const IgcFix& f, double t) { return f.timeSeconds < t; });

    size_t idx1 = static_cast<size_t>(std::distance(fixes.begin(), it));
    if (idx1 >= fixes.size()) {
        idx1 = fixes.size() - 1;
    }
    const size_t idx0 = (idx1 > 0) ? (idx1 - 1) : 0;

    const IgcFix& f0 = fixes[idx0];
    const IgcFix& f1 = fixes[idx1];
    const double dt = f1.timeSeconds - f0.timeSeconds;
    const double alpha = (dt > 1e-6) ? std::clamp((clampedT - f0.timeSeconds) / dt, 0.0, 1.0) : 0.0;

    out.valid = true;
    out.timeSeconds = clampedT;
    out.lonDeg = f0.lonDeg + (f1.lonDeg - f0.lonDeg) * alpha;
    out.latDeg = f0.latDeg + (f1.latDeg - f0.latDeg) * alpha;
    out.altMeters = (f0.altMeters + (f1.altMeters - f0.altMeters) * alpha) + altitudeOffsetMeters;
    out.climbRateMs = f0.climbRateMs + (f1.climbRateMs - f0.climbRateMs) * alpha;
    out.groundSpeedMs = f0.groundSpeedMs + (f1.groundSpeedMs - f0.groundSpeedMs) * alpha;
    out.headingDeg = lerpAngleDeg(f0.headingDeg, f1.headingDeg, alpha);
    out.ecef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
        CesiumGeospatial::Cartographic::fromDegrees(out.lonDeg, out.latDeg, out.altMeters * altitudeScale));
    return out;
}

double IgcTrack::computeLookAheadHeadingDeg(double timeSeconds, double lookAheadSeconds) const {
    if (!isValid()) {
        return 0.0;
    }
    const IgcSample cur = sampleAtTime(timeSeconds);
    if (!cur.valid) {
        return 0.0;
    }

    const double futureT = std::min(durationSeconds, timeSeconds + std::max(1.0, lookAheadSeconds));
    const IgcSample fut = sampleAtTime(futureT);
    if (!fut.valid) {
        return cur.headingDeg;
    }

    const double dLatRad = CesiumUtility::Math::degreesToRadians(fut.latDeg - cur.latDeg);
    const double dLonRad = CesiumUtility::Math::degreesToRadians(fut.lonDeg - cur.lonDeg);
    const double cosLat = std::cos(CesiumUtility::Math::degreesToRadians(cur.latDeg));
    const double northM = dLatRad * 6371000.0;
    const double eastM = dLonRad * cosLat * 6371000.0;

    // If net displacement over the look-ahead window is meaningful (> 25m), aim toward it;
    // otherwise (tight thermalling in place), keep instantaneous heading (which will be smoothed).
    if (std::hypot(eastM, northM) > 25.0) {
        return std::fmod(CesiumUtility::Math::radiansToDegrees(std::atan2(eastM, northM)) + 360.0, 360.0);
    }
    return cur.headingDeg;
}

IgcCameraView IgcTrack::computeRecommendedCamera() const {
    IgcCameraView view;
    if (!isValid()) {
        return view;
    }

    view.lonDeg = 0.5 * (minLonDeg + maxLonDeg);
    view.latDeg = 0.5 * (minLatDeg + maxLatDeg);
    view.targetHeightMeters = (0.5 * (minAltMeters + maxAltMeters) + altitudeOffsetMeters) * altitudeScale;
    view.rangeMeters = std::clamp(boundingRadiusMeters * 2.5, 1500.0, 5000000.0);
    view.pitchDeg = 32.0;

    const auto& first = fixes.front();
    const auto& last = fixes.back();
    const double dLon = (last.lonDeg - first.lonDeg) *
                        std::cos(CesiumUtility::Math::degreesToRadians(view.latDeg));
    const double dLat = last.latDeg - first.latDeg;
    if (std::hypot(dLon, dLat) > 1e-4) {
        const double flightAzimuthDeg = CesiumUtility::Math::radiansToDegrees(std::atan2(dLon, dLat));
        view.headingDeg = std::fmod(flightAzimuthDeg - 45.0 + 360.0, 360.0);
    } else {
        view.headingDeg = 20.0;
    }
    return view;
}

IgcCameraView computeCombinedIgcCamera(const std::vector<IgcTrack>& tracks) {
    if (tracks.empty()) {
        return IgcCameraView{};
    }
    if (tracks.size() == 1) {
        return tracks.front().computeRecommendedCamera();
    }

    double minLon = std::numeric_limits<double>::max();
    double maxLon = std::numeric_limits<double>::lowest();
    double minLat = std::numeric_limits<double>::max();
    double maxLat = std::numeric_limits<double>::lowest();
    double minAlt = std::numeric_limits<double>::max();
    double maxAlt = std::numeric_limits<double>::lowest();

    for (const auto& t : tracks) {
        if (!t.isValid()) continue;
        minLon = std::min(minLon, t.minLonDeg);
        maxLon = std::max(maxLon, t.maxLonDeg);
        minLat = std::min(minLat, t.minLatDeg);
        maxLat = std::max(maxLat, t.maxLatDeg);
        minAlt = std::min(minAlt, t.minAltMeters + t.altitudeOffsetMeters);
        maxAlt = std::max(maxAlt, t.maxAltMeters + t.altitudeOffsetMeters);
    }

    IgcCameraView view;
    view.lonDeg = 0.5 * (minLon + maxLon);
    view.latDeg = 0.5 * (minLat + maxLat);
    view.targetHeightMeters = 0.5 * (minAlt + maxAlt);
    view.pitchDeg = 32.0;
    view.headingDeg = 20.0;

    const glm::dvec3 centerEcef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
        CesiumGeospatial::Cartographic::fromDegrees(view.lonDeg, view.latDeg, view.targetHeightMeters));

    double maxRadius = 500.0;
    for (const auto& t : tracks) {
        for (const auto& fix : t.fixes) {
            maxRadius = std::max(maxRadius, glm::length(fix.ecef - centerEcef));
        }
    }
    view.rangeMeters = std::clamp(maxRadius * 2.5, 1500.0, 5000000.0);
    return view;
}

bool loadIgcFile(const std::string& filePath, IgcTrack& outTrack, std::string& outError) {
    std::ifstream ifs(filePath);
    if (!ifs.is_open()) {
        outError = "Failed to open IGC file: " + filePath;
        return false;
    }

    IgcTrack track;
    track.filePath = filePath;

    double minLon = std::numeric_limits<double>::max();
    double maxLon = std::numeric_limits<double>::lowest();
    double minLat = std::numeric_limits<double>::max();
    double maxLat = std::numeric_limits<double>::lowest();
    double minAlt = std::numeric_limits<double>::max();
    double maxAlt = std::numeric_limits<double>::lowest();

    bool hasFirstTime = false;
    double firstUtc = 0.0;
    double lastUtc = 0.0;
    double dayOffset = 0.0;

    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty()) continue;

        if (line[0] == 'H') {
            parseHeaderRecord(line, track);
        } else if (line[0] == 'B') {
            IgcFix fix;
            double utcSec = 0.0;
            if (!parseBRecord(line, fix, utcSec)) {
                continue;
            }

            if (!hasFirstTime) {
                hasFirstTime = true;
                firstUtc = utcSec;
                lastUtc = utcSec;
            } else {
                if (utcSec + dayOffset < lastUtc - 43200.0) {
                    dayOffset += 86400.0;
                }
                lastUtc = utcSec + dayOffset;
            }
            fix.timeSeconds = (utcSec + dayOffset) - firstUtc;

            minLon = std::min(minLon, fix.lonDeg);
            maxLon = std::max(maxLon, fix.lonDeg);
            minLat = std::min(minLat, fix.latDeg);
            maxLat = std::max(maxLat, fix.latDeg);
            minAlt = std::min(minAlt, fix.altMeters);
            maxAlt = std::max(maxAlt, fix.altMeters);

            track.fixes.push_back(fix);
        }
    }

    if (track.fixes.size() < 2) {
        outError = "No valid GPS B-records found in IGC file.";
        return false;
    }

    track.minLonDeg = minLon;
    track.maxLonDeg = maxLon;
    track.minLatDeg = minLat;
    track.maxLatDeg = maxLat;
    track.minAltMeters = minAlt;
    track.maxAltMeters = maxAlt;
    track.durationSeconds = track.fixes.back().timeSeconds;
    track.startUtcSeconds = firstUtc;
    track.endUtcSeconds = lastUtc;
    track.timelineOffsetSeconds = 0.0;

    // Build friendly display name
    const std::string stem = std::filesystem::path(filePath).stem().string();
    if (!track.pilot.empty() && !track.site.empty()) {
        track.displayName = track.pilot + " (" + track.site + ")";
    } else if (!track.pilot.empty()) {
        track.displayName = track.pilot + " - " + stem;
    } else if (!track.site.empty()) {
        track.displayName = track.site + " - " + stem;
    } else {
        track.displayName = stem;
    }

    // Compute ECEF with default 0 offset first
    track.applyAltitudeOffset(0.0);

    // Compute total distance, smoothed climb rate, ground speed, and heading
    double totalDist = 0.0;
    const size_t n = track.fixes.size();
    double lastValidHeading = 0.0;

    for (size_t i = 0; i < n; ++i) {
        if (i > 0) {
            totalDist += glm::length(track.fixes[i].ecef - track.fixes[i - 1].ecef);
        }
        const size_t iPrev = (i >= 3) ? (i - 3) : 0;
        const size_t iNext = std::min(n - 1, i + 3);
        const double dt = track.fixes[iNext].timeSeconds - track.fixes[iPrev].timeSeconds;
        if (dt > 0.1) {
            track.fixes[i].climbRateMs =
                (track.fixes[iNext].altMeters - track.fixes[iPrev].altMeters) / dt;

            const double dLatRad = CesiumUtility::Math::degreesToRadians(
                track.fixes[iNext].latDeg - track.fixes[iPrev].latDeg);
            const double dLonRad = CesiumUtility::Math::degreesToRadians(
                track.fixes[iNext].lonDeg - track.fixes[iPrev].lonDeg);
            const double cosLat = std::cos(CesiumUtility::Math::degreesToRadians(track.fixes[i].latDeg));
            const double northM = dLatRad * 6371000.0;
            const double eastM = dLonRad * cosLat * 6371000.0;
            const double horizDist = std::hypot(eastM, northM);
            track.fixes[i].groundSpeedMs = horizDist / dt;
            if (horizDist > 1.0) {
                lastValidHeading = std::fmod(
                    CesiumUtility::Math::radiansToDegrees(std::atan2(eastM, northM)) + 360.0,
                    360.0);
            }
        }
        track.fixes[i].headingDeg = lastValidHeading;
    }
    track.totalDistanceMeters = totalDist;

    outTrack = std::move(track);
    return true;
}
