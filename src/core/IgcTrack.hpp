#pragma once

#include <glm/vec3.hpp>

#include <string>
#include <vector>

enum class TrackSyncMode {
    RealTime = 0, // Synchronize by UTC time-of-day (ignoring date)
    Takeoff = 1   // Align all tracks at takeoff (00:00:00)
};

struct IgcFix {
    double lonDeg = 0.0;
    double latDeg = 0.0;
    double altMeters = 0.0;          // Raw parsed altitude (GNSS or pressure)
    double pressureAltMeters = 0.0;
    double gnssAltMeters = 0.0;
    double timeSeconds = 0.0;        // Seconds from start of this flight
    double utcSeconds = 0.0;         // UTC seconds of day (for multi-track sync)
    double climbRateMs = 0.0;        // Smoothed vertical speed (m/s)
    double groundSpeedMs = 0.0;      // Smoothed horizontal ground speed (m/s)
    double headingDeg = 0.0;         // Ground track heading (deg, 0=N, 90=E)
    glm::dvec3 ecef{0.0};            // ECEF position (with altitudeOffsetMeters applied)
};

struct IgcSample {
    bool valid = false;
    double lonDeg = 0.0;
    double latDeg = 0.0;
    double altMeters = 0.0;          // Effective altitude (alt + offset)
    double timeSeconds = 0.0;
    double climbRateMs = 0.0;
    double groundSpeedMs = 0.0;
    double headingDeg = 0.0;
    glm::dvec3 ecef{0.0};
};

struct IgcCameraView {
    double lonDeg = 0.0;
    double latDeg = 0.0;
    double targetHeightMeters = 0.0;
    double rangeMeters = 10000.0;
    double headingDeg = 0.0;
    double pitchDeg = 32.0;
};

struct IgcTrack {
    std::string filePath;
    std::string displayName;
    std::string pilot;
    std::string glider;
    std::string site;
    std::string date;
    bool isGeoidAltitude = true;     // True if HFALG:GEO (MSL)

    glm::vec3 trackColor{1.0f, 0.78f, 0.15f};
    double altitudeOffsetMeters = 0.0;
    double altitudeScale = 1.0;

    std::vector<IgcFix> fixes;

    double minLonDeg = 0.0;
    double maxLonDeg = 0.0;
    double minLatDeg = 0.0;
    double maxLatDeg = 0.0;
    double minAltMeters = 0.0;
    double maxAltMeters = 0.0;
    double totalDistanceMeters = 0.0;
    double durationSeconds = 0.0;
    double startUtcSeconds = 0.0;       // First fix UTC time of day (seconds)
    double endUtcSeconds = 0.0;         // Last fix UTC time of day (seconds, +86400 on midnight rollover)
    double timelineOffsetSeconds = 0.0; // Offset of takeoff on the global playback timeline

    glm::dvec3 originEcef{0.0};
    double boundingRadiusMeters = 1000.0;

    bool isValid() const { return fixes.size() >= 2; }
    void applyAltitudeTransform(double offsetMeters, double scale);
    void applyAltitudeOffset(double offsetMeters) { applyAltitudeTransform(offsetMeters, altitudeScale); }
    IgcSample sampleAtTime(double timeSeconds) const;
    IgcSample sampleAtTimeline(double timelineSeconds) const {
        return sampleAtTime(timelineSeconds - timelineOffsetSeconds);
    }
    double computeLookAheadHeadingDeg(double timeSeconds, double lookAheadSeconds) const;
    double computeLookAheadHeadingAtTimeline(double timelineSeconds, double lookAheadSeconds) const {
        return computeLookAheadHeadingDeg(timelineSeconds - timelineOffsetSeconds, lookAheadSeconds);
    }
    IgcCameraView computeRecommendedCamera() const;
};

bool loadIgcFile(const std::string& filePath, IgcTrack& outTrack, std::string& outError);
IgcCameraView computeCombinedIgcCamera(const std::vector<IgcTrack>& tracks);
glm::vec3 getTrackPaletteColor(size_t index);
