#include "core/GlobeCamera.hpp"

#include <CesiumGeospatial/Ellipsoid.h>
#include <CesiumGeospatial/GlobeTransforms.h>
#include <CesiumUtility/Math.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

namespace {
constexpr double kEarthMeanRadius = 6371000.0;
constexpr double kMinRangeMeters = 50.0;
constexpr double kMaxRangeMeters = 35000000.0;
constexpr double kMinPitchDeg = 5.0;
constexpr double kMaxPitchDeg = 89.5;
} // namespace

GlobeCamera::GlobeCamera() {
    lookAt(127.0, 36.5, 0.0, 14000000.0, 0.0, 88.0);
}

void GlobeCamera::setViewportSize(int width, int height) {
    _viewportSize.x = std::max(1, width);
    _viewportSize.y = std::max(1, height);
}

void GlobeCamera::setVerticalFovDegrees(double fovDeg) {
    const double clamped = std::clamp(fovDeg, 15.0, 120.0);
    _verticalFovRad = CesiumUtility::Math::degreesToRadians(clamped);
}

double GlobeCamera::getHorizontalFovRadians() const {
    const double aspect = static_cast<double>(_viewportSize.x) /
                          static_cast<double>(_viewportSize.y);
    return 2.0 * std::atan(std::tan(_verticalFovRad * 0.5) * aspect);
}

void GlobeCamera::lookAt(
    double lonDeg,
    double latDeg,
    double targetHeightMeters,
    double rangeMeters,
    double headingDeg,
    double pitchDeg) {
    _lonDeg = std::fmod(lonDeg + 540.0, 360.0) - 180.0;
    _latDeg = std::clamp(latDeg, -89.5, 89.5);
    _targetHeight = targetHeightMeters;
    _rangeMeters = std::clamp(rangeMeters, kMinRangeMeters, kMaxRangeMeters);
    _headingDeg = std::fmod(headingDeg, 360.0);
    if (_headingDeg < 0.0) {
        _headingDeg += 360.0;
    }
    _pitchDeg = std::clamp(pitchDeg, kMinPitchDeg, kMaxPitchDeg);
    recomputeVectors();
}

void GlobeCamera::setFirstPersonPose(
    double lonDeg,
    double latDeg,
    double eyeAltMeters,
    double headingDeg,
    double pitchDownDeg) {
    _lonDeg = std::fmod(lonDeg + 540.0, 360.0) - 180.0;
    _latDeg = std::clamp(latDeg, -89.5, 89.5);
    _targetHeight = eyeAltMeters;
    _headingDeg = std::fmod(headingDeg, 360.0);
    if (_headingDeg < 0.0) {
        _headingDeg += 360.0;
    }

    const CesiumGeospatial::Cartographic eyeCarto =
        CesiumGeospatial::Cartographic::fromDegrees(_lonDeg, _latDeg, eyeAltMeters);
    _positionEcef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(eyeCarto);
    _targetEcef = _positionEcef;

    const glm::dmat4 enuToFixed =
        CesiumGeospatial::GlobeTransforms::eastNorthUpToFixedFrame(
            _positionEcef,
            CesiumGeospatial::Ellipsoid::WGS84);

    const glm::dvec3 east = glm::normalize(glm::dvec3(enuToFixed[0]));
    const glm::dvec3 north = glm::normalize(glm::dvec3(enuToFixed[1]));
    const glm::dvec3 up = glm::normalize(glm::dvec3(enuToFixed[2]));

    const double hdgRad = CesiumUtility::Math::degreesToRadians(_headingDeg);
    const double pitchRad = CesiumUtility::Math::degreesToRadians(std::clamp(pitchDownDeg, -45.0, 75.0));

    const glm::dvec3 forwardHoriz = east * std::sin(hdgRad) + north * std::cos(hdgRad);
    _directionEcef = glm::normalize(forwardHoriz * std::cos(pitchRad) - up * std::sin(pitchRad));

    const glm::dvec3 right = glm::normalize(glm::cross(_directionEcef, up));
    _upEcef = glm::normalize(glm::cross(right, _directionEcef));
}

void GlobeCamera::panByPixels(double dx, double dy) {
    // Scale pan speed by distance to surface so panning feels consistent at all altitudes
    const double viewportMin = static_cast<double>(std::min(_viewportSize.x, _viewportSize.y));
    const double metersPerPixel =
        (2.0 * _rangeMeters * std::tan(_verticalFovRad * 0.5)) / std::max(1.0, viewportMin);

    const double headingRad = CesiumUtility::Math::degreesToRadians(_headingDeg);
    // Screen right -> +dx, screen down -> +dy
    // Dragging mouse right moves the globe right, so target moves left (-dx)
    const double moveRightMeters = -dx * metersPerPixel;
    const double moveForwardMeters = dy * metersPerPixel;

    const double eastMeters =
        moveRightMeters * std::cos(headingRad) + moveForwardMeters * std::sin(headingRad);
    const double northMeters =
        -moveRightMeters * std::sin(headingRad) + moveForwardMeters * std::cos(headingRad);

    const double dLatDeg =
        CesiumUtility::Math::radiansToDegrees(northMeters / kEarthMeanRadius);
    const double cosLat =
        std::max(0.15, std::cos(CesiumUtility::Math::degreesToRadians(_latDeg)));
    const double dLonDeg =
        CesiumUtility::Math::radiansToDegrees(eastMeters / (kEarthMeanRadius * cosLat));

    _latDeg = std::clamp(_latDeg + dLatDeg, -89.5, 89.5);
    _lonDeg = std::fmod(_lonDeg + dLonDeg + 540.0, 360.0) - 180.0;
    recomputeVectors();
}

void GlobeCamera::orbitByPixels(double dx, double dy) {
    _headingDeg = std::fmod(_headingDeg + dx * 0.25, 360.0);
    if (_headingDeg < 0.0) {
        _headingDeg += 360.0;
    }
    _pitchDeg = std::clamp(_pitchDeg + dy * 0.25, kMinPitchDeg, kMaxPitchDeg);
    recomputeVectors();
}

void GlobeCamera::zoomByWheel(double wheelSteps) {
    const double factor = std::pow(0.84, wheelSteps);
    _rangeMeters = std::clamp(_rangeMeters * factor, kMinRangeMeters, kMaxRangeMeters);
    recomputeVectors();
}

CesiumGeospatial::Cartographic GlobeCamera::getCameraCartographic() const {
    const auto carto =
        CesiumGeospatial::Ellipsoid::WGS84.cartesianToCartographic(_positionEcef);
    if (carto.has_value()) {
        return *carto;
    }
    return CesiumGeospatial::Cartographic::fromDegrees(_lonDeg, _latDeg, _rangeMeters);
}

double GlobeCamera::getNearPlane() const {
    const double alt = std::max(10.0, getCameraCartographic().height);
    return std::clamp(alt * 0.005, 1.0, 50000.0);
}

double GlobeCamera::getFarPlane() const {
    const double alt = std::max(10.0, getCameraCartographic().height);
    return std::max(alt * 20.0, 60000000.0);
}

glm::dmat4 GlobeCamera::getViewMatrixRte() const {
    return glm::lookAt(glm::dvec3(0.0), _directionEcef, _upEcef);
}

glm::dmat4 GlobeCamera::getProjectionMatrix() const {
    const double aspect = static_cast<double>(_viewportSize.x) /
                          static_cast<double>(_viewportSize.y);
    return glm::perspective(_verticalFovRad, aspect, getNearPlane(), getFarPlane());
}

Cesium3DTilesSelection::ViewState GlobeCamera::toCesiumViewState() const {
    return Cesium3DTilesSelection::ViewState(
        _positionEcef,
        _directionEcef,
        _upEcef,
        glm::dvec2(
            static_cast<double>(_viewportSize.x),
            static_cast<double>(_viewportSize.y)),
        getHorizontalFovRadians(),
        _verticalFovRad,
        CesiumGeospatial::Ellipsoid::WGS84);
}

void GlobeCamera::recomputeVectors() {
    const CesiumGeospatial::Cartographic targetCarto =
        CesiumGeospatial::Cartographic::fromDegrees(_lonDeg, _latDeg, _targetHeight);
    _targetEcef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(targetCarto);

    const glm::dmat4 enuToFixed =
        CesiumGeospatial::GlobeTransforms::eastNorthUpToFixedFrame(
            _targetEcef,
            CesiumGeospatial::Ellipsoid::WGS84);

    const glm::dvec3 east = glm::normalize(glm::dvec3(enuToFixed[0]));
    const glm::dvec3 north = glm::normalize(glm::dvec3(enuToFixed[1]));
    const glm::dvec3 up = glm::normalize(glm::dvec3(enuToFixed[2]));

    const double headingRad = CesiumUtility::Math::degreesToRadians(_headingDeg);
    const double pitchRad = CesiumUtility::Math::degreesToRadians(_pitchDeg);

    // Camera sits behind target along -heading, elevated by pitch
    const double horizDist = _rangeMeters * std::cos(pitchRad);
    const double vertDist = _rangeMeters * std::sin(pitchRad);

    const glm::dvec3 forwardHorizontal =
        east * std::sin(headingRad) + north * std::cos(headingRad);

    const glm::dvec3 offset =
        -forwardHorizontal * horizDist + up * vertDist;

    _positionEcef = _targetEcef + offset;
    _directionEcef = glm::normalize(_targetEcef - _positionEcef);

    // Compute camera right and up vectors smoothly even near top-down pitch
    glm::dvec3 right = glm::cross(_directionEcef, up);
    if (glm::length(right) < 1e-6) {
        right = glm::normalize(glm::cross(forwardHorizontal, up));
    } else {
        right = glm::normalize(right);
    }
    _upEcef = glm::normalize(glm::cross(right, _directionEcef));
}
