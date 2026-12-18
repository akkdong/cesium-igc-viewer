#include "render/TerrainRenderer.hpp"
#include "render/GLTileMesh.hpp"

#include <Cesium3DTilesSelection/Tile.h>
#include <CesiumGeospatial/Cartographic.h>
#include <CesiumGeospatial/Ellipsoid.h>
#include <CesiumGeospatial/GlobeTransforms.h>
#include <CesiumUtility/Math.h>

#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>
#include <glm/mat4x4.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

struct TrackVertex {
    float px, py, pz;
    float altR, altG, altB;
    float varR, varG, varB;
    float timeSec;
};

glm::vec3 altitudeColorRamp(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (t < 0.33f) {
        const float u = t / 0.33f;
        return glm::mix(glm::vec3(0.05f, 0.72f, 1.0f), glm::vec3(0.15f, 0.92f, 0.45f), u);
    }
    if (t < 0.66f) {
        const float u = (t - 0.33f) / 0.33f;
        return glm::mix(glm::vec3(0.15f, 0.92f, 0.45f), glm::vec3(1.0f, 0.88f, 0.12f), u);
    }
    const float u = (t - 0.66f) / 0.34f;
    return glm::mix(glm::vec3(1.0f, 0.88f, 0.12f), glm::vec3(1.0f, 0.18f, 0.42f), u);
}

glm::vec3 varioColorRamp(float climbMs) {
    if (climbMs < 0.0f) {
        const float u = std::clamp(-climbMs / 3.0f, 0.0f, 1.0f);
        return glm::mix(glm::vec3(0.92f, 0.94f, 0.72f), glm::vec3(0.12f, 0.42f, 1.0f), u);
    }
    const float u = std::clamp(climbMs / 4.0f, 0.0f, 1.0f);
    return glm::mix(glm::vec3(0.92f, 0.94f, 0.72f), glm::vec3(1.0f, 0.16f, 0.10f), u);
}

GLuint compileShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint status = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetShaderInfoLog(shader, logLen, nullptr, log.data());
        spdlog::error("Shader compile error: {}", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(const char* vsSrc, const char* fsSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vsSrc);
    if (vs == 0) return 0;
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fsSrc);
    if (fs == 0) {
        glDeleteShader(vs);
        return 0;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint status = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &status);
    if (status != GL_TRUE) {
        GLint logLen = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
        std::string log(static_cast<size_t>(std::max(1, logLen)), '\0');
        glGetProgramInfoLog(prog, logLen, nullptr, log.data());
        spdlog::error("Shader link error: {}", log);
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

const char* kTerrainVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv0;
layout(location = 3) in vec2 aOverlayUv;

uniform mat4 uMvp;
uniform mat4 uProjView;
uniform mat4 uModelRte;
uniform mat3 uNormalMat;
uniform vec3 uModelToEcefOffset;
uniform float uVerticalExaggeration;

out vec3 vWorldNormal;
out vec2 vUv0;
out vec2 vOverlayUv;
out float vApproxElevation;
out float vEyeDist;

void main() {
    vWorldNormal = normalize(uNormalMat * aNormal);
    vUv0 = aUv0;
    vOverlayUv = aOverlayUv;

    vec3 approxEcef = uModelToEcefOffset + (uNormalMat * aPos);
    vec3 invRadii = vec3(1.0 / 6378137.0, 1.0 / 6378137.0, 1.0 / 6356752.314245179);
    float rNorm = length(approxEcef * invRadii);
    float ecefLen = length(approxEcef);
    vApproxElevation = (rNorm - 1.0) * (ecefLen / max(rNorm, 1e-6));

    vec3 eyeSpacePos = (uModelRte * vec4(aPos, 1.0)).xyz;
    gl_Position = uMvp * vec4(aPos, 1.0);
    if (abs(uVerticalExaggeration - 1.0) > 0.001) {
        vec3 upDir = approxEcef / max(ecefLen, 1e-6);
        vec3 disp = upDir * (vApproxElevation * (uVerticalExaggeration - 1.0));
        gl_Position += uProjView * vec4(disp, 0.0);
        eyeSpacePos += disp;
    }
    vEyeDist = length(eyeSpacePos);
}
)GLSL";

const char* kTerrainFragmentShader = R"GLSL(
#version 330 core
in vec3 vWorldNormal;
in vec2 vUv0;
in vec2 vOverlayUv;
in float vApproxElevation;
in float vEyeDist;

uniform vec3 uLightDir;
uniform vec4 uBaseColor;
uniform int uHasBaseTex;
uniform sampler2D uBaseTex;
uniform int uHasOverlayTex;
uniform sampler2D uOverlayTex;
uniform vec2 uOverlayTranslation;
uniform vec2 uOverlayScale;
uniform int uHasOverlayTex1;
uniform sampler2D uOverlayTex1;
uniform vec2 uOverlayTranslation1;
uniform vec2 uOverlayScale1;
uniform float uOverlay1Alpha;
uniform int uEnableLighting;
uniform int uEnableFog;
uniform float uCameraAlt;
uniform int uElevationColor;

out vec4 FragColor;

vec3 hypsometricColor(float h) {
    if (h < 2.0)    return vec3(0.14, 0.34, 0.56);
    if (h < 250.0)  return mix(vec3(0.24, 0.50, 0.28), vec3(0.45, 0.62, 0.32), h / 250.0);
    if (h < 1200.0) return mix(vec3(0.45, 0.62, 0.32), vec3(0.68, 0.58, 0.36), (h - 250.0) / 950.0);
    if (h < 3000.0) return mix(vec3(0.68, 0.58, 0.36), vec3(0.56, 0.45, 0.38), (h - 1200.0) / 1800.0);
    if (h < 5000.0) return mix(vec3(0.56, 0.45, 0.38), vec3(0.88, 0.89, 0.92), (h - 3000.0) / 2000.0);
    return vec3(0.95, 0.96, 0.98);
}

void main() {
    vec4 color = uBaseColor;

    if (uHasOverlayTex != 0) {
        vec2 ovUv = vOverlayUv * uOverlayScale + uOverlayTranslation;
        ovUv.y = 1.0 - ovUv.y;
        color = texture(uOverlayTex, ovUv);
    } else if (uHasBaseTex != 0) {
        color = texture(uBaseTex, vUv0) * uBaseColor;
    } else if (uElevationColor != 0) {
        color = vec4(hypsometricColor(vApproxElevation), 1.0);
    }

    // Secondary raster overlay alpha blending (e.g. place labels or translucent OSM)
    if (uHasOverlayTex1 != 0) {
        vec2 ovUv1 = vOverlayUv * uOverlayScale1 + uOverlayTranslation1;
        ovUv1.y = 1.0 - ovUv1.y;
        vec4 ov1 = texture(uOverlayTex1, ovUv1);
        color.rgb = mix(color.rgb, ov1.rgb, clamp(ov1.a * uOverlay1Alpha, 0.0, 1.0));
    }

    if (uEnableLighting != 0) {
        vec3 n = normalize(vWorldNormal);
        float ndotl = max(dot(n, normalize(uLightDir)), 0.0);
        float shade = 0.32 + 0.68 * ndotl;
        color.rgb *= shade;
    }

    // Atmospheric aerial perspective haze (fades out cleanly at orbital altitude)
    if (uEnableFog != 0 && uCameraAlt < 200000.0) {
        float altFade = 1.0 - smoothstep(60000.0, 200000.0, uCameraAlt);
        float fogDist = max(18000.0, uCameraAlt * 7.5);
        float fogAmount = clamp(1.0 - exp(-pow(vEyeDist / fogDist, 1.45)), 0.0, 0.72) * altFade;
        vec3 horizonSky = vec3(0.58, 0.72, 0.88);
        color.rgb = mix(color.rgb, horizonSky, fogAmount);
    }

    FragColor = vec4(color.rgb, 1.0);
}
)GLSL";

const char* kGlobeVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;

uniform mat4 uMvp;

out vec3 vNormal;

void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
    vNormal = aNormal;
}
)GLSL";

const char* kGlobeFragmentShader = R"GLSL(
#version 330 core
in vec3 vNormal;

uniform vec4 uColor;
uniform vec3 uLightDir;
uniform int uUseLighting;

out vec4 FragColor;

void main() {
    vec3 rgb = uColor.rgb;
    if (uUseLighting != 0) {
        float ndotl = max(dot(normalize(vNormal), normalize(uLightDir)), 0.0);
        rgb *= (0.35 + 0.65 * ndotl);
    }
    FragColor = vec4(rgb, uColor.a);
}
)GLSL";

const char* kTrackVertexShader = R"GLSL(
#version 330 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aAltColor;
layout(location = 2) in vec3 aVarioColor;
layout(location = 3) in float aTime;

uniform mat4 uMvp;
uniform int uColorMode;
uniform vec3 uSolidColor;

out vec3 vColor;
out float vTime;

void main() {
    gl_Position = uMvp * vec4(aPos, 1.0);
    if (uColorMode == 0) {
        vColor = aAltColor;
    } else if (uColorMode == 1) {
        vColor = aVarioColor;
    } else {
        vColor = uSolidColor;
    }
    vTime = aTime;
}
)GLSL";

const char* kTrackFragmentShader = R"GLSL(
#version 330 core
in vec3 vColor;
in float vTime;

uniform float uAlpha;
uniform float uCurrentTime;
uniform int uFutureMode;

out vec4 FragColor;

void main() {
    vec3 col = vColor;
    float alpha = uAlpha;

    if (uFutureMode != 0 && vTime > uCurrentTime) {
        if (uFutureMode == 2) {
            discard;
        }
        // Dimmed future track: desaturated & translucent
        float gray = dot(col, vec3(0.299, 0.587, 0.114));
        col = mix(vec3(gray), col, 0.35);
        alpha *= 0.22;
    }

    FragColor = vec4(col, alpha);
}
)GLSL";

void setupTrackVertexAttribs() {
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TrackVertex), reinterpret_cast<void*>(offsetof(TrackVertex, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TrackVertex), reinterpret_cast<void*>(offsetof(TrackVertex, altR)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, sizeof(TrackVertex), reinterpret_cast<void*>(offsetof(TrackVertex, varR)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, sizeof(TrackVertex), reinterpret_cast<void*>(offsetof(TrackVertex, timeSec)));
}

} // namespace

TerrainRenderer::~TerrainRenderer() {
    shutdown();
}

bool TerrainRenderer::initialize() {
    if (_initialized) {
        return true;
    }

    if (!createTerrainShader() || !createGlobeShader() || !createTrackShader()) {
        shutdown();
        return false;
    }

    createReferenceEllipsoidGeometry();
    createGliderGeometry();
    _initialized = true;
    return true;
}

void TerrainRenderer::shutdown() {
    clearIgcTracks();
    if (_terrainProgram != 0) { glDeleteProgram(_terrainProgram); _terrainProgram = 0; }
    if (_globeProgram != 0) { glDeleteProgram(_globeProgram); _globeProgram = 0; }
    if (_trackProgram != 0) { glDeleteProgram(_trackProgram); _trackProgram = 0; }
    if (_sphereEbo != 0) { glDeleteBuffers(1, &_sphereEbo); _sphereEbo = 0; }
    if (_sphereVbo != 0) { glDeleteBuffers(1, &_sphereVbo); _sphereVbo = 0; }
    if (_sphereVao != 0) { glDeleteVertexArrays(1, &_sphereVao); _sphereVao = 0; }
    if (_gridVbo != 0) { glDeleteBuffers(1, &_gridVbo); _gridVbo = 0; }
    if (_gridVao != 0) { glDeleteVertexArrays(1, &_gridVao); _gridVao = 0; }
    if (_gliderVbo != 0) { glDeleteBuffers(1, &_gliderVbo); _gliderVbo = 0; }
    if (_gliderVao != 0) { glDeleteVertexArrays(1, &_gliderVao); _gliderVao = 0; }
    _initialized = false;
}

bool TerrainRenderer::createTerrainShader() {
    _terrainProgram = linkProgram(kTerrainVertexShader, kTerrainFragmentShader);
    if (_terrainProgram == 0) return false;

    _uMvp = glGetUniformLocation(_terrainProgram, "uMvp");
    _uProjView = glGetUniformLocation(_terrainProgram, "uProjView");
    _uModelRte = glGetUniformLocation(_terrainProgram, "uModelRte");
    _uNormalMat = glGetUniformLocation(_terrainProgram, "uNormalMat");
    _uModelToEcefOffset = glGetUniformLocation(_terrainProgram, "uModelToEcefOffset");
    _uVerticalExaggeration = glGetUniformLocation(_terrainProgram, "uVerticalExaggeration");
    _uLightDir = glGetUniformLocation(_terrainProgram, "uLightDir");
    _uBaseColor = glGetUniformLocation(_terrainProgram, "uBaseColor");
    _uHasBaseTex = glGetUniformLocation(_terrainProgram, "uHasBaseTex");
    _uBaseTex = glGetUniformLocation(_terrainProgram, "uBaseTex");
    _uHasOverlayTex = glGetUniformLocation(_terrainProgram, "uHasOverlayTex");
    _uOverlayTex = glGetUniformLocation(_terrainProgram, "uOverlayTex");
    _uOverlayTranslation = glGetUniformLocation(_terrainProgram, "uOverlayTranslation");
    _uOverlayScale = glGetUniformLocation(_terrainProgram, "uOverlayScale");
    _uHasOverlayTex1 = glGetUniformLocation(_terrainProgram, "uHasOverlayTex1");
    _uOverlayTex1 = glGetUniformLocation(_terrainProgram, "uOverlayTex1");
    _uOverlayTranslation1 = glGetUniformLocation(_terrainProgram, "uOverlayTranslation1");
    _uOverlayScale1 = glGetUniformLocation(_terrainProgram, "uOverlayScale1");
    _uOverlay1Alpha = glGetUniformLocation(_terrainProgram, "uOverlay1Alpha");
    _uEnableLighting = glGetUniformLocation(_terrainProgram, "uEnableLighting");
    _uEnableFog = glGetUniformLocation(_terrainProgram, "uEnableFog");
    _uCameraAlt = glGetUniformLocation(_terrainProgram, "uCameraAlt");
    _uElevationColor = glGetUniformLocation(_terrainProgram, "uElevationColor");
    return true;
}

bool TerrainRenderer::createGlobeShader() {
    _globeProgram = linkProgram(kGlobeVertexShader, kGlobeFragmentShader);
    if (_globeProgram == 0) return false;

    _uGlobeMvp = glGetUniformLocation(_globeProgram, "uMvp");
    _uGlobeColor = glGetUniformLocation(_globeProgram, "uColor");
    _uGlobeLightDir = glGetUniformLocation(_globeProgram, "uLightDir");
    _uGlobeUseLighting = glGetUniformLocation(_globeProgram, "uUseLighting");
    return true;
}

bool TerrainRenderer::createTrackShader() {
    _trackProgram = linkProgram(kTrackVertexShader, kTrackFragmentShader);
    if (_trackProgram == 0) return false;

    _uTrackMvp = glGetUniformLocation(_trackProgram, "uMvp");
    _uTrackColorMode = glGetUniformLocation(_trackProgram, "uColorMode");
    _uTrackSolidColor = glGetUniformLocation(_trackProgram, "uSolidColor");
    _uTrackAlpha = glGetUniformLocation(_trackProgram, "uAlpha");
    _uTrackCurrentTime = glGetUniformLocation(_trackProgram, "uCurrentTime");
    _uTrackFutureMode = glGetUniformLocation(_trackProgram, "uFutureMode");
    return true;
}

void TerrainRenderer::createGliderGeometry() {
    // Paraglider wing chevron (unit size, scaled dynamically by camera distance)
    // Local ENU: +Y = Nose (North), +X = Right wing (East), +Z = Up
    std::vector<TrackVertex> verts;
    const auto pushV = [&](float x, float y, float z) {
        verts.push_back(TrackVertex{x, y, z, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, -1.0f});
    };

    // Left arched wing
    pushV(0.0f, 0.85f, 0.18f);
    pushV(-1.35f, -0.35f, -0.10f);
    pushV(0.0f, -0.15f, 0.12f);

    // Right arched wing
    pushV(0.0f, 0.85f, 0.18f);
    pushV(0.0f, -0.15f, 0.12f);
    pushV(1.35f, -0.35f, -0.10f);

    // Center keel / harness indicator
    pushV(0.0f, 0.35f, 0.10f);
    pushV(0.0f, -0.25f, 0.10f);
    pushV(0.0f, -0.05f, -0.55f);

    _gliderTriCount = static_cast<GLsizei>(verts.size());

    // Vertical drop-line below glider (unit length -1 along local Up, scaled dynamically to reach ground)
    _gliderDropLineOffset = static_cast<GLsizei>(verts.size());
    pushV(0.0f, 0.0f, 0.0f);
    pushV(0.0f, 0.0f, -1.0f);

    glGenVertexArrays(1, &_gliderVao);
    glBindVertexArray(_gliderVao);
    glGenBuffers(1, &_gliderVbo);
    glBindBuffer(GL_ARRAY_BUFFER, _gliderVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(TrackVertex)), verts.data(), GL_STATIC_DRAW);
    setupTrackVertexAttribs();
    glBindVertexArray(0);
}

void TerrainRenderer::clearIgcTracks() {
    for (auto& t : _gpuTracks) {
        if (t.lineVbo != 0) glDeleteBuffers(1, &t.lineVbo);
        if (t.lineVao != 0) glDeleteVertexArrays(1, &t.lineVao);
        if (t.curtainVbo != 0) glDeleteBuffers(1, &t.curtainVbo);
        if (t.curtainVao != 0) glDeleteVertexArrays(1, &t.curtainVao);
        if (t.markerVbo != 0) glDeleteBuffers(1, &t.markerVbo);
        if (t.markerVao != 0) glDeleteVertexArrays(1, &t.markerVao);
    }
    _gpuTracks.clear();
}

void TerrainRenderer::setIgcTracks(const std::vector<IgcTrack>& tracks) {
    clearIgcTracks();
    if (!_initialized || tracks.empty()) {
        return;
    }

    _gpuTracks.reserve(tracks.size());
    for (const auto& track : tracks) {
        if (!track.isValid()) continue;

        GpuTrackData gpu;
        gpu.originEcef = track.originEcef;
        gpu.trackColor = track.trackColor;
        gpu.timelineOffsetSeconds = track.timelineOffsetSeconds;

        const double altSpan = std::max(1.0, track.maxAltMeters - track.minAltMeters);
        const double baseAlt = std::max(0.0, (track.minAltMeters + track.altitudeOffsetMeters - 100.0) * track.altitudeScale);

        std::vector<TrackVertex> lineVerts;
        std::vector<TrackVertex> curtainVerts;
        lineVerts.reserve(track.fixes.size());
        curtainVerts.reserve(track.fixes.size() * 2);

        for (const auto& fix : track.fixes) {
            const glm::vec3 rel = glm::vec3(fix.ecef - gpu.originEcef);
            const float altNorm = static_cast<float>((fix.altMeters - track.minAltMeters) / altSpan);
            const glm::vec3 altCol = altitudeColorRamp(altNorm);
            const glm::vec3 varCol = varioColorRamp(static_cast<float>(fix.climbRateMs));
            const float tSec = static_cast<float>(fix.timeSeconds);

            lineVerts.push_back(TrackVertex{
                rel.x, rel.y, rel.z,
                altCol.x, altCol.y, altCol.z,
                varCol.x, varCol.y, varCol.z,
                tSec
            });

            const glm::dvec3 groundEcef = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
                CesiumGeospatial::Cartographic::fromDegrees(fix.lonDeg, fix.latDeg, baseAlt));
            const glm::vec3 relGround = glm::vec3(groundEcef - gpu.originEcef);

            curtainVerts.push_back(TrackVertex{
                rel.x, rel.y, rel.z,
                altCol.x, altCol.y, altCol.z,
                varCol.x, varCol.y, varCol.z,
                tSec
            });
            curtainVerts.push_back(TrackVertex{
                relGround.x, relGround.y, relGround.z,
                altCol.x * 0.35f, altCol.y * 0.35f, altCol.z * 0.35f,
                varCol.x * 0.35f, varCol.y * 0.35f, varCol.z * 0.35f,
                tSec
            });
        }

        gpu.lineVertexCount = static_cast<GLsizei>(lineVerts.size());
        glGenVertexArrays(1, &gpu.lineVao);
        glBindVertexArray(gpu.lineVao);
        glGenBuffers(1, &gpu.lineVbo);
        glBindBuffer(GL_ARRAY_BUFFER, gpu.lineVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(lineVerts.size() * sizeof(TrackVertex)), lineVerts.data(), GL_STATIC_DRAW);
        setupTrackVertexAttribs();

        gpu.curtainVertexCount = static_cast<GLsizei>(curtainVerts.size());
        glGenVertexArrays(1, &gpu.curtainVao);
        glBindVertexArray(gpu.curtainVao);
        glGenBuffers(1, &gpu.curtainVbo);
        glBindBuffer(GL_ARRAY_BUFFER, gpu.curtainVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(curtainVerts.size() * sizeof(TrackVertex)), curtainVerts.data(), GL_STATIC_DRAW);
        setupTrackVertexAttribs();

        // Takeoff (green) & Landing (red) beacons
        std::vector<TrackVertex> markerVerts;
        const auto addBeacon = [&](const IgcFix& fix, const glm::vec3& color, float tSec) {
            const glm::dvec3 pBottom = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
                CesiumGeospatial::Cartographic::fromDegrees(fix.lonDeg, fix.latDeg, baseAlt));
            const glm::dvec3 pTop = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
                CesiumGeospatial::Cartographic::fromDegrees(
                    fix.lonDeg,
                    fix.latDeg,
                    (fix.altMeters + track.altitudeOffsetMeters) * track.altitudeScale + 250.0));
            const glm::vec3 rBot = glm::vec3(pBottom - gpu.originEcef);
            const glm::vec3 rTop = glm::vec3(pTop - gpu.originEcef);
            markerVerts.push_back(TrackVertex{rBot.x, rBot.y, rBot.z, color.x, color.y, color.z, color.x, color.y, color.z, tSec});
            markerVerts.push_back(TrackVertex{rTop.x, rTop.y, rTop.z, color.x, color.y, color.z, color.x, color.y, color.z, tSec});
        };

        const glm::vec3 takeoffColor(0.15f, 1.0f, 0.35f);
        const glm::vec3 landingColor(1.0f, 0.22f, 0.22f);
        addBeacon(track.fixes.front(), takeoffColor, -1.0f);
        addBeacon(track.fixes.back(), landingColor, static_cast<float>(track.durationSeconds));
        gpu.markerLineVertexCount = static_cast<GLsizei>(markerVerts.size());

        gpu.markerPointOffset = gpu.markerLineVertexCount;
        const glm::vec3 startRel = glm::vec3(track.fixes.front().ecef - gpu.originEcef);
        const glm::vec3 endRel = glm::vec3(track.fixes.back().ecef - gpu.originEcef);
        markerVerts.push_back(TrackVertex{startRel.x, startRel.y, startRel.z, takeoffColor.x, takeoffColor.y, takeoffColor.z, takeoffColor.x, takeoffColor.y, takeoffColor.z, -1.0f});
        markerVerts.push_back(TrackVertex{endRel.x, endRel.y, endRel.z, landingColor.x, landingColor.y, landingColor.z, landingColor.x, landingColor.y, landingColor.z, static_cast<float>(track.durationSeconds)});
        gpu.markerPointCount = 2;

        glGenVertexArrays(1, &gpu.markerVao);
        glBindVertexArray(gpu.markerVao);
        glGenBuffers(1, &gpu.markerVbo);
        glBindBuffer(GL_ARRAY_BUFFER, gpu.markerVbo);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(markerVerts.size() * sizeof(TrackVertex)), markerVerts.data(), GL_STATIC_DRAW);
        setupTrackVertexAttribs();

        _gpuTracks.push_back(gpu);
    }

    glBindVertexArray(0);
}

void TerrainRenderer::createReferenceEllipsoidGeometry() {
    constexpr double kScale = 6378137.0;
    constexpr int kLonSegs = 72;
    constexpr int kLatSegs = 36;

    struct SimpleVertex {
        float px, py, pz;
        float nx, ny, nz;
    };

    std::vector<SimpleVertex> sphereVerts;
    std::vector<uint32_t> sphereIndices;
    sphereVerts.reserve((kLatSegs + 1) * (kLonSegs + 1));

    for (int y = 0; y <= kLatSegs; ++y) {
        const double latDeg = -90.0 + 180.0 * static_cast<double>(y) / kLatSegs;
        for (int x = 0; x <= kLonSegs; ++x) {
            const double lonDeg = -180.0 + 360.0 * static_cast<double>(x) / kLonSegs;
            const auto carto = CesiumGeospatial::Cartographic::fromDegrees(lonDeg, latDeg, -50.0);
            const glm::dvec3 p = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(carto) / kScale;
            const glm::dvec3 n = CesiumGeospatial::Ellipsoid::WGS84.geodeticSurfaceNormal(carto);
            sphereVerts.push_back(SimpleVertex{
                static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z),
                static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)
            });
        }
    }

    for (int y = 0; y < kLatSegs; ++y) {
        for (int x = 0; x < kLonSegs; ++x) {
            const uint32_t a = static_cast<uint32_t>(y * (kLonSegs + 1) + x);
            const uint32_t b = a + 1;
            const uint32_t c = a + static_cast<uint32_t>(kLonSegs + 1);
            const uint32_t d = c + 1;
            sphereIndices.push_back(a);
            sphereIndices.push_back(b);
            sphereIndices.push_back(c);
            sphereIndices.push_back(b);
            sphereIndices.push_back(d);
            sphereIndices.push_back(c);
        }
    }

    _sphereIndexCount = static_cast<GLsizei>(sphereIndices.size());
    glGenVertexArrays(1, &_sphereVao);
    glBindVertexArray(_sphereVao);
    glGenBuffers(1, &_sphereVbo);
    glBindBuffer(GL_ARRAY_BUFFER, _sphereVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(sphereVerts.size() * sizeof(SimpleVertex)), sphereVerts.data(), GL_STATIC_DRAW);
    glGenBuffers(1, &_sphereEbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, _sphereEbo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(sphereIndices.size() * sizeof(uint32_t)), sphereIndices.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SimpleVertex), reinterpret_cast<void*>(offsetof(SimpleVertex, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SimpleVertex), reinterpret_cast<void*>(offsetof(SimpleVertex, nx)));
    glBindVertexArray(0);

    std::vector<SimpleVertex> gridVerts;
    const auto pushPoint = [&](double lonDeg, double latDeg) {
        const auto carto = CesiumGeospatial::Cartographic::fromDegrees(lonDeg, latDeg, 1000.0);
        const glm::dvec3 p = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(carto) / kScale;
        const glm::dvec3 n = CesiumGeospatial::Ellipsoid::WGS84.geodeticSurfaceNormal(carto);
        gridVerts.push_back(SimpleVertex{
            static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z),
            static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)
        });
    };

    for (int lat = -75; lat <= 75; lat += 15) {
        for (int lon = -180; lon < 180; lon += 5) {
            pushPoint(lon, lat);
            pushPoint(lon + 5, lat);
        }
    }
    for (int lon = -180; lon < 180; lon += 15) {
        for (int lat = -85; lat < 85; lat += 5) {
            pushPoint(lon, lat);
            pushPoint(lon, lat + 5);
        }
    }

    _gridVertexCount = static_cast<GLsizei>(gridVerts.size());
    glGenVertexArrays(1, &_gridVao);
    glBindVertexArray(_gridVao);
    glGenBuffers(1, &_gridVbo);
    glBindBuffer(GL_ARRAY_BUFFER, _gridVbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(gridVerts.size() * sizeof(SimpleVertex)), gridVerts.data(), GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(SimpleVertex), reinterpret_cast<void*>(offsetof(SimpleVertex, px)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(SimpleVertex), reinterpret_cast<void*>(offsetof(SimpleVertex, nx)));
    glBindVertexArray(0);
}

void TerrainRenderer::renderReferenceGlobe(const GlobeCamera& camera, bool tilesPresent) {
    constexpr double kScale = 6378137.0;
    const glm::dvec3 camEcef = camera.getPositionEcef();
    const glm::dmat4 projView = camera.getProjectionMatrix() * camera.getViewMatrixRte();

    glm::dmat4 modelRte(1.0);
    modelRte[0][0] = kScale;
    modelRte[1][1] = kScale;
    modelRte[2][2] = kScale;
    modelRte[3] = glm::dvec4(-camEcef, 1.0);

    const glm::mat4 mvp = glm::mat4(projView * modelRte);
    const glm::vec3 lightDir = glm::normalize(glm::vec3(camEcef) + glm::vec3(0.4f, 0.3f, 0.5f));

    glUseProgram(_globeProgram);
    glUniformMatrix4fv(_uGlobeMvp, 1, GL_FALSE, glm::value_ptr(mvp));
    glUniform3fv(_uGlobeLightDir, 1, glm::value_ptr(lightDir));

    if (!tilesPresent) {
        glUniform4f(_uGlobeColor, 0.08f, 0.16f, 0.28f, 1.0f);
        glUniform1i(_uGlobeUseLighting, 1);
        glBindVertexArray(_sphereVao);
        glDrawElements(GL_TRIANGLES, _sphereIndexCount, GL_UNSIGNED_INT, nullptr);
    }

    glUniform4f(_uGlobeColor, 0.25f, 0.48f, 0.72f, 0.55f);
    glUniform1i(_uGlobeUseLighting, 0);
    glBindVertexArray(_gridVao);
    glDrawArrays(GL_LINES, 0, _gridVertexCount);

    glBindVertexArray(0);
}

void TerrainRenderer::renderIgcTracks(
    const GlobeCamera& camera,
    const RenderSettings& settings,
    double currentTimeSeconds) {
    if (_gpuTracks.empty() || !settings.showIgcTrack) {
        return;
    }

    const glm::dvec3 camEcef = camera.getPositionEcef();
    const glm::dmat4 projView = camera.getProjectionMatrix() * camera.getViewMatrixRte();

    int modeInt = 0;
    if (settings.trackColorMode == TrackColorMode::ClimbRate) modeInt = 1;
    else if (settings.trackColorMode == TrackColorMode::ByTrack) modeInt = 2;

    const int futureModeInt = static_cast<int>(settings.futureTrackMode);

    glUseProgram(_trackProgram);
    glUniform1i(_uTrackFutureMode, futureModeInt);

    for (const auto& gpu : _gpuTracks) {
        if (gpu.lineVertexCount < 2) continue;

        const float localTrackTime = static_cast<float>(currentTimeSeconds - gpu.timelineOffsetSeconds);
        glUniform1f(_uTrackCurrentTime, localTrackTime);

        glm::dmat4 modelRte(1.0);
        modelRte[3] = glm::dvec4(gpu.originEcef - camEcef, 1.0);
        const glm::mat4 mvp = glm::mat4(projView * modelRte);

        glUniformMatrix4fv(_uTrackMvp, 1, GL_FALSE, glm::value_ptr(mvp));
        glUniform1i(_uTrackColorMode, modeInt);
        glUniform3fv(_uTrackSolidColor, 1, glm::value_ptr(gpu.trackColor));

        if (settings.showTrackCurtain && gpu.curtainVao != 0 && gpu.curtainVertexCount > 0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glDepthMask(GL_FALSE);
            glDisable(GL_CULL_FACE);

            glUniform1f(_uTrackAlpha, 0.22f);
            glBindVertexArray(gpu.curtainVao);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, gpu.curtainVertexCount);

            glEnable(GL_CULL_FACE);
            glDepthMask(GL_TRUE);
            glDisable(GL_BLEND);
        }

        // Enable blending for dimmed future track translucency
        if (futureModeInt == 1) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        }

        glUniform1f(_uTrackAlpha, 1.0f);
        glLineWidth(2.5f);
        glBindVertexArray(gpu.lineVao);
        glDrawArrays(GL_LINE_STRIP, 0, gpu.lineVertexCount);

        if (gpu.markerVao != 0) {
            glUniform1i(_uTrackColorMode, 0);
            glBindVertexArray(gpu.markerVao);
            glLineWidth(3.0f);
            glDrawArrays(GL_LINES, 0, gpu.markerLineVertexCount);
            glPointSize(9.0f);
            glDrawArrays(GL_POINTS, gpu.markerPointOffset, gpu.markerPointCount);
            glPointSize(1.0f);
        }

        if (futureModeInt == 1) {
            glDisable(GL_BLEND);
        }
    }

    glLineWidth(1.0f);
    glBindVertexArray(0);
}

void TerrainRenderer::updateTrackTimelineOffsets(const std::vector<IgcTrack>& tracks) {
    size_t gi = 0;
    for (const auto& track : tracks) {
        if (!track.isValid()) continue;
        if (gi < _gpuTracks.size()) {
            _gpuTracks[gi].timelineOffsetSeconds = track.timelineOffsetSeconds;
            ++gi;
        }
    }
}

void TerrainRenderer::renderGliderMarkers(
    const GlobeCamera& camera,
    const RenderSettings& settings,
    const std::vector<GliderMarkerPose>& markers) {
    if (markers.empty() || _gliderVao == 0) {
        return;
    }

    const glm::dvec3 camEcef = camera.getPositionEcef();
    const glm::dmat4 projView = camera.getProjectionMatrix() * camera.getViewMatrixRte();

    glUseProgram(_trackProgram);
    glUniform1i(_uTrackColorMode, 2); // Solid color mode
    glUniform1i(_uTrackFutureMode, 0); // Glider markers always visible
    glDisable(GL_CULL_FACE);
    glBindVertexArray(_gliderVao);

    for (const auto& m : markers) {
        const glm::dvec3 relPos = m.ecef - camEcef;
        const double dist = glm::length(relPos);
        // Scale glider smoothly with camera distance so it's always clearly visible
        const double scale = std::clamp(dist * 0.018, 12.0, 2500.0) * (m.isPrimary ? 1.25 : 0.95);

        glm::dmat4 enuToFixed = CesiumGeospatial::GlobeTransforms::eastNorthUpToFixedFrame(
            m.ecef,
            CesiumGeospatial::Ellipsoid::WGS84);

        const double hdgRad = CesiumUtility::Math::degreesToRadians(m.headingDeg);
        const double c = std::cos(hdgRad);
        const double s = std::sin(hdgRad);

        // Rotate local ENU around +Z (Up) clockwise by headingDeg
        glm::dmat4 rotZ(1.0);
        rotZ[0][0] = c;   rotZ[1][0] = s;
        rotZ[0][1] = -s;  rotZ[1][1] = c;

        glm::dmat4 scaleMat(1.0);
        scaleMat[0][0] = scale;
        scaleMat[1][1] = scale;
        scaleMat[2][2] = scale;

        glm::dmat4 modelRte = enuToFixed * rotZ * scaleMat;
        modelRte[3] = glm::dvec4(relPos, 1.0);

        const glm::mat4 mvp = glm::mat4(projView * modelRte);
        glUniformMatrix4fv(_uTrackMvp, 1, GL_FALSE, glm::value_ptr(mvp));

        // Wing chevron
        glUniform3fv(_uTrackSolidColor, 1, glm::value_ptr(m.color));
        glUniform1f(_uTrackAlpha, 1.0f);
        glDrawArrays(GL_TRIANGLES, 0, _gliderTriCount);

        // Vertical drop-line extending all the way down to the terrain surface (clipped by depth buffer)
        if (settings.showGliderDropLine) {
            const auto carto = CesiumGeospatial::Ellipsoid::WGS84.cartesianToCartographic(m.ecef);
            const double dropLen = carto ? std::max(500.0, carto->height + 500.0) : 10000.0;

            glm::dmat4 dropScaleMat(1.0);
            dropScaleMat[2][2] = dropLen;
            glm::dmat4 dropModelRte = enuToFixed * dropScaleMat;
            dropModelRte[3] = glm::dvec4(relPos, 1.0);
            const glm::mat4 dropMvp = glm::mat4(projView * dropModelRte);
            glUniformMatrix4fv(_uTrackMvp, 1, GL_FALSE, glm::value_ptr(dropMvp));

            const glm::vec3 white(1.0f, 1.0f, 1.0f);
            glUniform3fv(_uTrackSolidColor, 1, glm::value_ptr(white));
            glLineWidth(2.0f);
            glDrawArrays(GL_LINES, _gliderDropLineOffset, 2);
        }
    }

    glLineWidth(1.0f);
    glEnable(GL_CULL_FACE);
    glBindVertexArray(0);
}

void TerrainRenderer::render(
    const GlobeCamera& camera,
    const Cesium3DTilesSelection::ViewUpdateResult* viewResult,
    const RenderSettings& settings,
    const std::vector<GliderMarkerPose>& gliderMarkers,
    double currentTimeSeconds) {
    if (!_initialized) {
        return;
    }

    const glm::ivec2 vp = camera.getViewportSize();
    glViewport(0, 0, vp.x, vp.y);

    glClearColor(0.04f, 0.07f, 0.13f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glEnable(GL_MULTISAMPLE);

    const bool hasRenderableTiles =
        (viewResult != nullptr && !viewResult->tilesToRenderThisFrame.empty());

    if (settings.showReferenceGlobe || !hasRenderableTiles) {
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
        renderReferenceGlobe(camera, hasRenderableTiles);
    }

    if (hasRenderableTiles) {
        glPolygonMode(GL_FRONT_AND_BACK, settings.wireframe ? GL_LINE : GL_FILL);

        const glm::dvec3 camEcef = camera.getPositionEcef();
        const double camAlt = std::max(0.0, camera.getCameraCartographic().height);
        const glm::dmat4 projView = camera.getProjectionMatrix() * camera.getViewMatrixRte();
        const glm::vec3 lightDir = glm::normalize(glm::vec3(glm::normalize(camEcef)) + glm::vec3(0.35f, 0.25f, 0.45f));

        glUseProgram(_terrainProgram);
        const glm::mat4 projViewF = glm::mat4(projView);
        glUniformMatrix4fv(_uProjView, 1, GL_FALSE, glm::value_ptr(projViewF));
        glUniform1f(_uVerticalExaggeration, settings.terrainExaggeration);
        glUniform3fv(_uLightDir, 1, glm::value_ptr(lightDir));
        glUniform1i(_uEnableLighting, settings.enableLighting ? 1 : 0);
        glUniform1i(_uEnableFog, settings.enableFog ? 1 : 0);
        glUniform1f(_uCameraAlt, static_cast<float>(camAlt));
        glUniform1i(_uElevationColor, settings.elevationColorFallback ? 1 : 0);
        glUniform1f(_uOverlay1Alpha, settings.secondaryOverlayAlpha);
        glUniform1i(_uBaseTex, 0);
        glUniform1i(_uOverlayTex, 1);
        glUniform1i(_uOverlayTex1, 2);

        for (const auto& pTile : viewResult->tilesToRenderThisFrame) {
            if (!pTile) continue;
            const auto* pRenderContent = pTile->getContent().getRenderContent();
            if (!pRenderContent) continue;

            const auto* gpuTile = static_cast<const GpuTileResources*>(pRenderContent->getRenderResources());
            if (!gpuTile) continue;

            // Primary raster overlay (Layer 1)
            const AttachedRasterOverlay* pOverlay0 =
                gpuTile->overlays.size() >= 1 ? &gpuTile->overlays[0] : nullptr;
            if (pOverlay0 && pOverlay0->textureId != 0) {
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, pOverlay0->textureId);
                glUniform1i(_uHasOverlayTex, 1);
                glUniform2fv(_uOverlayTranslation, 1, glm::value_ptr(pOverlay0->translation));
                glUniform2fv(_uOverlayScale, 1, glm::value_ptr(pOverlay0->scale));
            } else {
                glUniform1i(_uHasOverlayTex, 0);
                glUniform2f(_uOverlayTranslation, 0.0f, 0.0f);
                glUniform2f(_uOverlayScale, 1.0f, 1.0f);
            }

            // Secondary raster overlay (Layer 2, alpha blended)
            const AttachedRasterOverlay* pOverlay1 =
                gpuTile->overlays.size() >= 2 ? &gpuTile->overlays[1] : nullptr;
            if (pOverlay1 && pOverlay1->textureId != 0) {
                glActiveTexture(GL_TEXTURE2);
                glBindTexture(GL_TEXTURE_2D, pOverlay1->textureId);
                glUniform1i(_uHasOverlayTex1, 1);
                glUniform2fv(_uOverlayTranslation1, 1, glm::value_ptr(pOverlay1->translation));
                glUniform2fv(_uOverlayScale1, 1, glm::value_ptr(pOverlay1->scale));
            } else {
                glUniform1i(_uHasOverlayTex1, 0);
                glUniform2f(_uOverlayTranslation1, 0.0f, 0.0f);
                glUniform2f(_uOverlayScale1, 1.0f, 1.0f);
            }

            for (const auto& prim : gpuTile->primitives) {
                if (prim.vao == 0) continue;

                glm::dmat4 modelRte = prim.modelToEcef;
                modelRte[3] -= glm::dvec4(camEcef, 0.0);

                const glm::mat4 mvp = glm::mat4(projView * modelRte);
                const glm::mat4 modelRteF = glm::mat4(modelRte);
                const glm::mat3 normalMat = glm::mat3(glm::dmat3(prim.modelToEcef));
                const glm::vec3 modelOriginEcef = glm::vec3(prim.modelToEcef[3]);

                glUniformMatrix4fv(_uMvp, 1, GL_FALSE, glm::value_ptr(mvp));
                glUniformMatrix4fv(_uModelRte, 1, GL_FALSE, glm::value_ptr(modelRteF));
                glUniformMatrix3fv(_uNormalMat, 1, GL_FALSE, glm::value_ptr(normalMat));
                glUniform3fv(_uModelToEcefOffset, 1, glm::value_ptr(modelOriginEcef));
                glUniform4fv(_uBaseColor, 1, glm::value_ptr(prim.baseColorFactor));

                if (prim.baseTextureId != 0) {
                    glActiveTexture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, prim.baseTextureId);
                    glUniform1i(_uHasBaseTex, 1);
                } else {
                    glUniform1i(_uHasBaseTex, 0);
                }

                glBindVertexArray(prim.vao);
                if (prim.ebo != 0 && prim.indexCount > 0) {
                    glDrawElements(GL_TRIANGLES, prim.indexCount, GL_UNSIGNED_INT, nullptr);
                } else if (prim.vertexCount > 0) {
                    glDrawArrays(GL_TRIANGLES, 0, prim.vertexCount);
                }
            }
        }

        glBindVertexArray(0);
        glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    }

    renderIgcTracks(camera, settings, currentTimeSeconds);
    if (settings.showIgcTrack) {
        renderGliderMarkers(camera, settings, gliderMarkers);
    }
}
