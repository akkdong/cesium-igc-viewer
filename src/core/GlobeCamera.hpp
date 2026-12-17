#pragma once

#include <Cesium3DTilesSelection/ViewState.h>
#include <CesiumGeospatial/Cartographic.h>

#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

class GlobeCamera {
public:
    GlobeCamera();

    void setViewportSize(int width, int height);
    glm::ivec2 getViewportSize() const { return _viewportSize; }

    void setVerticalFovDegrees(double fovDeg);
    double getVerticalFovDegrees() const { return _verticalFovRad * 57.29577951308232; }
    double getVerticalFovRadians() const { return _verticalFovRad; }
    double getHorizontalFovRadians() const;

    // Instant jump to geodetic target with orbit parameters
    void lookAt(
        double lonDeg,
        double latDeg,
        double targetHeightMeters,
        double rangeMeters,
        double headingDeg = 0.0,
        double pitchDeg = 45.0);

    // First-person cockpit pose: camera eye at (lon, lat, alt) looking along heading & pitchDownDeg
    void setFirstPersonPose(
        double lonDeg,
        double latDeg,
        double eyeAltMeters,
        double headingDeg,
        double pitchDownDeg = 12.0);

    // Interactive controls (screen-space deltas in pixels / wheel notches)
    void panByPixels(double dx, double dy);
    void orbitByPixels(double dx, double dy);
    void zoomByWheel(double wheelSteps);

    // Derived camera state in ECEF (WGS84)
    glm::dvec3 getPositionEcef() const { return _positionEcef; }
    glm::dvec3 getDirectionEcef() const { return _directionEcef; }
    glm::dvec3 getUpEcef() const { return _upEcef; }
    glm::dvec3 getTargetEcef() const { return _targetEcef; }

    CesiumGeospatial::Cartographic getCameraCartographic() const;

    double getTargetLonDeg() const { return _lonDeg; }
    double getTargetLatDeg() const { return _latDeg; }
    double getRangeMeters() const { return _rangeMeters; }
    double getHeadingDeg() const { return _headingDeg; }
    double getPitchDeg() const { return _pitchDeg; }

    double getNearPlane() const;
    double getFarPlane() const;

    // Rotation-only view matrix (camera at origin) for jitter-free RTE rendering
    glm::dmat4 getViewMatrixRte() const;
    glm::dmat4 getProjectionMatrix() const;

    Cesium3DTilesSelection::ViewState toCesiumViewState() const;

private:
    void recomputeVectors();

    double _lonDeg = 127.0;
    double _latDeg = 36.5;
    double _targetHeight = 0.0;
    double _rangeMeters = 12000000.0;
    double _headingDeg = 0.0;
    double _pitchDeg = 85.0;

    double _verticalFovRad = 1.0471975511965976; // 60 deg
    glm::ivec2 _viewportSize{1280, 720};

    glm::dvec3 _targetEcef{0.0};
    glm::dvec3 _positionEcef{0.0};
    glm::dvec3 _directionEcef{0.0, 0.0, -1.0};
    glm::dvec3 _upEcef{0.0, 1.0, 0.0};
};
