// tools/srtm_to_terrain.cpp
// Converts SRTM 1-arc-second (.hgt or .hgt.zip) files into Cesium Quantized-Mesh 1.0
// (.terrain tiles + layer.json) for offline 3D terrain rendering in cesium-native.

#include <CesiumGeospatial/Cartographic.h>
#include <CesiumGeospatial/Ellipsoid.h>
#include <CesiumUtility/Math.h>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <mutex>
#include <regex>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;

namespace {

constexpr int kSrtmDim = 3601;
constexpr size_t kSrtmByteSize = static_cast<size_t>(kSrtmDim) * kSrtmDim * 2;

struct SrtmTile {
    int latDeg = 0; // South edge integer latitude
    int lonDeg = 0; // West edge integer longitude
    std::vector<int16_t> heights; // Row-major North->South, West->East (3601 x 3601)
};

int64_t makeTileKey(int latDeg, int lonDeg) {
    return (static_cast<int64_t>(latDeg + 180) << 16) | static_cast<int64_t>(lonDeg + 360);
}

uint16_t readU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

// Extracts the first .hgt file from a standard ZIP archive using zlib raw inflate
bool extractHgtFromZip(const fs::path& zipPath, std::vector<uint8_t>& outRaw) {
    std::ifstream ifs(zipPath, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    const auto fileSize = static_cast<size_t>(ifs.tellg());
    if (fileSize < 30) return false;
    ifs.seekg(0);

    std::vector<uint8_t> buf(fileSize);
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(fileSize))) {
        return false;
    }

    // Locate End of Central Directory (EOCD) signature 0x06054b50
    size_t eocdPos = std::string::npos;
    const size_t minSearch = (fileSize > 65557) ? (fileSize - 65557) : 0;
    for (size_t i = fileSize - 22; ; --i) {
        if (readU32LE(buf.data() + i) == 0x06054b50u) {
            eocdPos = i;
            break;
        }
        if (i == minSearch) break;
    }
    if (eocdPos == std::string::npos) return false;

    const uint16_t numEntries = readU16LE(buf.data() + eocdPos + 10);
    const uint32_t cdOffset = readU32LE(buf.data() + eocdPos + 16);

    size_t pos = cdOffset;
    for (uint16_t e = 0; e < numEntries && pos + 46 <= fileSize; ++e) {
        if (readU32LE(buf.data() + pos) != 0x02014b50u) break;
        const uint16_t method = readU16LE(buf.data() + pos + 10);
        const uint32_t compSize = readU32LE(buf.data() + pos + 20);
        const uint32_t uncompSize = readU32LE(buf.data() + pos + 24);
        const uint16_t nameLen = readU16LE(buf.data() + pos + 28);
        const uint16_t extraLen = readU16LE(buf.data() + pos + 30);
        const uint16_t commentLen = readU16LE(buf.data() + pos + 32);
        const uint32_t localHeaderOffset = readU32LE(buf.data() + pos + 42);

        std::string name(reinterpret_cast<const char*>(buf.data() + pos + 46), nameLen);
        pos += 46 + nameLen + extraLen + commentLen;

        // Check if entry ends with .hgt (case-insensitive)
        std::string lowerName = name;
        std::transform(lowerName.begin(), lowerName.end(), lowerName.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lowerName.size() < 4 || lowerName.substr(lowerName.size() - 4) != ".hgt") {
            continue;
        }

        if (localHeaderOffset + 30 > fileSize) return false;
        if (readU32LE(buf.data() + localHeaderOffset) != 0x04034b50u) return false;
        const uint16_t lNameLen = readU16LE(buf.data() + localHeaderOffset + 26);
        const uint16_t lExtraLen = readU16LE(buf.data() + localHeaderOffset + 28);
        const size_t dataOffset = static_cast<size_t>(localHeaderOffset) + 30 + lNameLen + lExtraLen;
        if (dataOffset + compSize > fileSize) return false;

        outRaw.resize(uncompSize);
        if (method == 0) {
            std::memcpy(outRaw.data(), buf.data() + dataOffset, uncompSize);
            return true;
        }
        if (method == 8) {
            z_stream zs{};
            zs.next_in = const_cast<Bytef*>(buf.data() + dataOffset);
            zs.avail_in = compSize;
            zs.next_out = outRaw.data();
            zs.avail_out = uncompSize;
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
            const int ret = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            return (ret == Z_STREAM_END && zs.total_out == uncompSize);
        }
        return false;
    }
    return false;
}

bool parseLatLonFromFilename(const std::string& filename, int& outLat, int& outLon) {
    static const std::regex re(R"(([NnSs])(\d{2})([EeWw])(\d{3}))");
    std::smatch m;
    if (!std::regex_search(filename, m, re)) {
        return false;
    }
    int lat = std::stoi(m[2].str());
    int lon = std::stoi(m[4].str());
    if (m[1].str()[0] == 'S' || m[1].str()[0] == 's') lat = -lat;
    if (m[3].str()[0] == 'W' || m[3].str()[0] == 'w') lon = -lon;
    outLat = lat;
    outLon = lon;
    return true;
}

class SrtmDataset {
public:
    bool loadDirectory(const fs::path& dirPath) {
        std::vector<fs::path> files;
        for (const auto& entry : fs::directory_iterator(dirPath)) {
            if (!entry.is_regular_file()) continue;
            std::string name = entry.path().filename().string();
            std::string lower = name;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (lower.ends_with(".hgt") || lower.ends_with(".hgt.zip")) {
                files.push_back(entry.path());
            }
        }
        std::sort(files.begin(), files.end());

        for (const auto& path : files) {
            int lat = 0, lon = 0;
            if (!parseLatLonFromFilename(path.filename().string(), lat, lon)) {
                continue;
            }

            std::vector<uint8_t> raw;
            std::string lower = path.filename().string();
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

            bool ok = false;
            if (lower.ends_with(".zip")) {
                ok = extractHgtFromZip(path, raw);
            } else {
                std::ifstream ifs(path, std::ios::binary | std::ios::ate);
                if (ifs.is_open()) {
                    const auto sz = static_cast<size_t>(ifs.tellg());
                    ifs.seekg(0);
                    raw.resize(sz);
                    ok = static_cast<bool>(ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(sz)));
                }
            }

            if (!ok || raw.size() != kSrtmByteSize) {
                std::cerr << "Warning: skipping invalid SRTM file " << path.filename().string() << "\n";
                continue;
            }

            SrtmTile tile;
            tile.latDeg = lat;
            tile.lonDeg = lon;
            tile.heights.resize(static_cast<size_t>(kSrtmDim) * kSrtmDim);
            for (size_t i = 0; i < tile.heights.size(); ++i) {
                const uint16_t be = (static_cast<uint16_t>(raw[i * 2]) << 8) |
                                    static_cast<uint16_t>(raw[i * 2 + 1]);
                int16_t h = static_cast<int16_t>(be);
                if (h == -32768 || h < -500) h = 0;
                tile.heights[i] = h;
            }

            _tiles[makeTileKey(lat, lon)] = std::move(tile);
            _minLat = std::min(_minLat, static_cast<double>(lat));
            _maxLat = std::max(_maxLat, static_cast<double>(lat + 1));
            _minLon = std::min(_minLon, static_cast<double>(lon));
            _maxLon = std::max(_maxLon, static_cast<double>(lon + 1));
        }

        std::cout << "Loaded " << _tiles.size() << " SRTMGL1 tiles covering Lon ["
                  << _minLon << ", " << _maxLon << "], Lat ["
                  << _minLat << ", " << _maxLat << "]\n";
        return !_tiles.empty();
    }

    double sampleElevation(double lonDeg, double latDeg) const {
        if (lonDeg < _minLon || lonDeg > _maxLon || latDeg < _minLat || latDeg > _maxLat) {
            return 0.0;
        }

        int latIdx = static_cast<int>(std::floor(latDeg));
        int lonIdx = static_cast<int>(std::floor(lonDeg));

        // Handle exact upper boundary
        if (latDeg == _maxLat && _tiles.find(makeTileKey(latIdx, lonIdx)) == _tiles.end()) {
            --latIdx;
        }
        if (lonDeg == _maxLon && _tiles.find(makeTileKey(latIdx, lonIdx)) == _tiles.end()) {
            --lonIdx;
        }

        const auto it = _tiles.find(makeTileKey(latIdx, lonIdx));
        if (it == _tiles.end()) {
            return 0.0;
        }

        const SrtmTile& tile = it->second;
        const double fx = std::clamp(lonDeg - static_cast<double>(lonIdx), 0.0, 1.0) * (kSrtmDim - 1);
        const double fy = std::clamp(1.0 - (latDeg - static_cast<double>(latIdx)), 0.0, 1.0) * (kSrtmDim - 1);

        const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, kSrtmDim - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, kSrtmDim - 1);
        const int x1 = std::min(x0 + 1, kSrtmDim - 1);
        const int y1 = std::min(y0 + 1, kSrtmDim - 1);

        const double tx = fx - x0;
        const double ty = fy - y0;

        const double h00 = static_cast<double>(tile.heights[static_cast<size_t>(y0) * kSrtmDim + x0]);
        const double h10 = static_cast<double>(tile.heights[static_cast<size_t>(y0) * kSrtmDim + x1]);
        const double h01 = static_cast<double>(tile.heights[static_cast<size_t>(y1) * kSrtmDim + x0]);
        const double h11 = static_cast<double>(tile.heights[static_cast<size_t>(y1) * kSrtmDim + x1]);

        const double h0 = h00 * (1.0 - tx) + h10 * tx;
        const double h1 = h01 * (1.0 - tx) + h11 * tx;
        return h0 * (1.0 - ty) + h1 * ty;
    }

    double minLon() const { return _minLon; }
    double maxLon() const { return _maxLon; }
    double minLat() const { return _minLat; }
    double maxLat() const { return _maxLat; }

private:
    std::unordered_map<int64_t, SrtmTile> _tiles;
    double _minLon = 180.0;
    double _maxLon = -180.0;
    double _minLat = 90.0;
    double _maxLat = -90.0;
};

template <typename T>
void appendPOD(std::vector<uint8_t>& buf, const T& value) {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
    buf.insert(buf.end(), bytes, bytes + sizeof(T));
}

uint16_t zigZagEncode(int32_t value) {
    return static_cast<uint16_t>((value >> 31) ^ (value << 1));
}

void octEncodeNormal(const glm::dvec3& nIn, uint8_t& outX, uint8_t& outY) {
    const double len = glm::length(nIn);
    const glm::dvec3 n = (len > 1e-12) ? (nIn / len) : glm::dvec3(0.0, 0.0, 1.0);
    const double invL1 = 1.0 / (std::abs(n.x) + std::abs(n.y) + std::abs(n.z));
    double ox = n.x * invL1;
    double oy = n.y * invL1;
    if (n.z < 0.0) {
        const double tx = (1.0 - std::abs(oy)) * (ox >= 0.0 ? 1.0 : -1.0);
        const double ty = (1.0 - std::abs(ox)) * (oy >= 0.0 ? 1.0 : -1.0);
        ox = tx;
        oy = ty;
    }
    outX = static_cast<uint8_t>(std::clamp(std::round((ox * 0.5 + 0.5) * 255.0), 0.0, 255.0));
    outY = static_cast<uint8_t>(std::clamp(std::round((oy * 0.5 + 0.5) * 255.0), 0.0, 255.0));
}

glm::dvec3 computeHorizonOcclusionPoint(
    const std::vector<glm::dvec3>& ecefPoints,
    const glm::dvec3& centerEcef) {
    const glm::dvec3 invRadii = glm::dvec3(1.0) / CesiumGeospatial::Ellipsoid::WGS84.getRadii();
    const glm::dvec3 scaledCenter = centerEcef * invRadii;
    const double centerMagSq = glm::dot(scaledCenter, scaledCenter);
    if (centerMagSq <= 1e-12) {
        return scaledCenter;
    }

    const glm::dvec3 dir = glm::normalize(scaledCenter);
    double maxMag = 1.0;

    for (const auto& p : ecefPoints) {
        const glm::dvec3 sp = p * invRadii;
        const double magSq = glm::dot(sp, sp);
        if (magSq <= 1.0) continue;
        const double vt = glm::dot(sp, dir);
        const double vtSq = vt * vt;
        const double rad = magSq - 1.0;
        const double denom = vt - std::sqrt(std::max(0.0, magSq - vtSq) * rad);
        if (denom > 1e-12) {
            const double mag = rad / denom;
            if (mag > maxMag && std::isfinite(mag)) {
                maxMag = mag;
            }
        }
    }

    return dir * std::max(maxMag, glm::length(scaledCenter));
}

struct MeshResult {
    std::vector<int> gridX;
    std::vector<int> gridY;
    std::vector<uint16_t> indices;
};

// MARTINI (Right-Triangulated Irregular Network) adaptive mesh extraction on a (2^k + 1) x (2^k + 1) grid
MeshResult buildMartiniMesh(const std::vector<double>& heights, int gridDim, double maxErrorMeters) {
    const int size = gridDim;
    const int maxCoord = size - 1;
    const int numTriangles = maxCoord * maxCoord * 2 - 2;
    const int numParentTriangles = numTriangles - maxCoord * maxCoord;

    std::vector<float> errors(static_cast<size_t>(size) * size, 0.0f);

    // Bottom-up pass: compute maximum vertical error for every right-triangle midpoint
    for (int i = numTriangles - 1; i >= 0; --i) {
        const int k = i + 2;
        // Find index of highest set bit of k (k >= 2, so msb >= 1)
        int msb = 0;
        for (int tmp = k; tmp > 1; tmp >>= 1) ++msb;

        // Second-highest bit selects which of the 2 root right-triangles k belongs to
        const int rootBit = (k >> (msb - 1)) & 1;
        int ax = 0, ay = 0, bx = 0, by = 0, cx = 0, cy = 0;
        if (rootBit == 0) {
            ax = 0;        ay = 0;
            bx = maxCoord; by = maxCoord;
            cx = 0;        cy = maxCoord;
        } else {
            ax = maxCoord; ay = maxCoord;
            bx = 0;        by = 0;
            cx = maxCoord; cy = 0;
        }

        // Descend remaining bits from (msb - 2) down to 0
        for (int b = msb - 2; b >= 0; --b) {
            const int mx = (ax + bx) >> 1;
            const int my = (ay + by) >> 1;
            if (((k >> b) & 1) == 0) {
                // Left child: (c, a, m)
                bx = ax; by = ay;
                ax = cx; ay = cy;
                cx = mx; cy = my;
            } else {
                // Right child: (b, c, m)
                ax = bx; ay = by;
                bx = cx; by = cy;
                cx = mx; cy = my;
            }
        }

        const int mx = (ax + bx) >> 1;
        const int my = (ay + by) >> 1;
        const double interp = 0.5 * (heights[static_cast<size_t>(ay) * size + ax] +
                                     heights[static_cast<size_t>(by) * size + bx]);
        float err = static_cast<float>(std::abs(interp - heights[static_cast<size_t>(my) * size + mx]));

        if (i < numParentTriangles) {
            const int lcx = (ax + cx) >> 1;
            const int lcy = (ay + cy) >> 1;
            const int rcx = (bx + cx) >> 1;
            const int rcy = (by + cy) >> 1;
            err = std::max(err, errors[static_cast<size_t>(lcy) * size + lcx]);
            err = std::max(err, errors[static_cast<size_t>(rcy) * size + rcx]);
        }

        const size_t midIdx = static_cast<size_t>(my) * size + mx;
        errors[midIdx] = std::max(errors[midIdx], err);
    }

    MeshResult res;
    std::vector<int32_t> vertMap(static_cast<size_t>(size) * size, -1);

    const auto getVert = [&](int gx, int gy) -> uint16_t {
        const size_t key = static_cast<size_t>(gy) * size + gx;
        if (vertMap[key] < 0) {
            vertMap[key] = static_cast<int32_t>(res.gridX.size());
            res.gridX.push_back(gx);
            res.gridY.push_back(gy);
        }
        return static_cast<uint16_t>(vertMap[key]);
    };

    const auto subdivide = [&](auto&& self, int ax, int ay, int bx, int by, int cx, int cy) -> void {
        const int mx = (ax + bx) >> 1;
        const int my = (ay + by) >> 1;
        if ((std::abs(ax - cx) + std::abs(ay - cy) > 1) &&
            errors[static_cast<size_t>(my) * size + mx] > maxErrorMeters) {
            self(self, cx, cy, ax, ay, mx, my);
            self(self, bx, by, cx, cy, mx, my);
        } else {
            // Emit CCW triangle in (ix=East, iy=North) space
            const int cross = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            const uint16_t ia = getVert(ax, ay);
            const uint16_t ib = getVert(bx, by);
            const uint16_t ic = getVert(cx, cy);
            if (cross >= 0) {
                res.indices.push_back(ia);
                res.indices.push_back(ib);
                res.indices.push_back(ic);
            } else {
                res.indices.push_back(ia);
                res.indices.push_back(ic);
                res.indices.push_back(ib);
            }
        }
    };

    // Match rootBit == 0 and rootBit == 1 exactly
    subdivide(subdivide, 0, 0, maxCoord, maxCoord, 0, maxCoord);
    subdivide(subdivide, maxCoord, maxCoord, 0, 0, maxCoord, 0);
    return res;
}

bool writeQuantizedMeshTile(
    const SrtmDataset& dataset,
    int z,
    int x,
    int y,
    int gridDim,
    bool useRtin,
    double rtinErrorMeters,
    const fs::path& outFile) {
    const int nY = 1 << z;
    const int nX = 2 << z;
    const double tileLonSpan = 360.0 / static_cast<double>(nX);
    const double tileLatSpan = 180.0 / static_cast<double>(nY);

    const double westDeg = -180.0 + static_cast<double>(x) * tileLonSpan;
    const double southDeg = -90.0 + static_cast<double>(y) * tileLatSpan;

    // Sample full regular height grid first
    const int gridVertCount = gridDim * gridDim;
    std::vector<double> gridH(gridVertCount);
    for (int iy = 0; iy < gridDim; ++iy) {
        const double vFrac = static_cast<double>(iy) / static_cast<double>(gridDim - 1);
        const double latDeg = southDeg + vFrac * tileLatSpan;
        for (int ix = 0; ix < gridDim; ++ix) {
            const double uFrac = static_cast<double>(ix) / static_cast<double>(gridDim - 1);
            const double lonDeg = westDeg + uFrac * tileLonSpan;
            gridH[static_cast<size_t>(iy) * gridDim + ix] = dataset.sampleElevation(lonDeg, latDeg);
        }
    }

    // Build either RTIN adaptive mesh or full regular grid mesh
    MeshResult mesh;
    if (useRtin) {
        mesh = buildMartiniMesh(gridH, gridDim, rtinErrorMeters);
    } else {
        mesh.gridX.reserve(gridVertCount);
        mesh.gridY.reserve(gridVertCount);
        for (int iy = 0; iy < gridDim; ++iy) {
            for (int ix = 0; ix < gridDim; ++ix) {
                mesh.gridX.push_back(ix);
                mesh.gridY.push_back(iy);
            }
        }
        mesh.indices.reserve(static_cast<size_t>((gridDim - 1) * (gridDim - 1) * 6));
        for (int iy = 0; iy < gridDim - 1; ++iy) {
            for (int ix = 0; ix < gridDim - 1; ++ix) {
                const uint16_t i00 = static_cast<uint16_t>(iy * gridDim + ix);
                const uint16_t i10 = static_cast<uint16_t>(iy * gridDim + (ix + 1));
                const uint16_t i01 = static_cast<uint16_t>((iy + 1) * gridDim + ix);
                const uint16_t i11 = static_cast<uint16_t>((iy + 1) * gridDim + (ix + 1));
                mesh.indices.push_back(i00); mesh.indices.push_back(i10); mesh.indices.push_back(i11);
                mesh.indices.push_back(i00); mesh.indices.push_back(i11); mesh.indices.push_back(i01);
            }
        }
    }

    const int vertCount = static_cast<int>(mesh.gridX.size());
    const int triCount = static_cast<int>(mesh.indices.size() / 3);

    std::vector<uint16_t> rawU(vertCount);
    std::vector<uint16_t> rawV(vertCount);
    std::vector<double> rawH(vertCount);
    std::vector<glm::dvec3> rawEcef(vertCount);

    double minH = std::numeric_limits<double>::max();
    double maxH = std::numeric_limits<double>::lowest();

    for (int i = 0; i < vertCount; ++i) {
        const int ix = mesh.gridX[i];
        const int iy = mesh.gridY[i];
        const double uFrac = static_cast<double>(ix) / static_cast<double>(gridDim - 1);
        const double vFrac = static_cast<double>(iy) / static_cast<double>(gridDim - 1);
        const double lonDeg = westDeg + uFrac * tileLonSpan;
        const double latDeg = southDeg + vFrac * tileLatSpan;
        const double h = gridH[static_cast<size_t>(iy) * gridDim + ix];

        minH = std::min(minH, h);
        maxH = std::max(maxH, h);

        rawU[i] = static_cast<uint16_t>(std::round(uFrac * 32767.0));
        rawV[i] = static_cast<uint16_t>(std::round(vFrac * 32767.0));
        rawH[i] = h;
        rawEcef[i] = CesiumGeospatial::Ellipsoid::WGS84.cartographicToCartesian(
            CesiumGeospatial::Cartographic::fromDegrees(lonDeg, latDeg, h));
    }

    const double hSpan = maxH - minH;
    std::vector<uint16_t> rawHQuant(vertCount);
    for (int i = 0; i < vertCount; ++i) {
        const double frac = (hSpan > 1e-6) ? ((rawH[i] - minH) / hSpan) : 0.0;
        rawHQuant[i] = static_cast<uint16_t>(std::clamp(std::round(frac * 32767.0), 0.0, 32767.0));
    }

    // Compute smooth ECEF normals from triangles
    std::vector<glm::dvec3> rawNormals(vertCount, glm::dvec3(0.0));
    for (int t = 0; t < triCount; ++t) {
        const uint16_t i0 = mesh.indices[static_cast<size_t>(t) * 3 + 0];
        const uint16_t i1 = mesh.indices[static_cast<size_t>(t) * 3 + 1];
        const uint16_t i2 = mesh.indices[static_cast<size_t>(t) * 3 + 2];
        const glm::dvec3 n = glm::cross(rawEcef[i1] - rawEcef[i0], rawEcef[i2] - rawEcef[i0]);
        rawNormals[i0] += n;
        rawNormals[i1] += n;
        rawNormals[i2] += n;
    }

    for (int i = 0; i < vertCount; ++i) {
        const double len = glm::length(rawNormals[i]);
        if (len > 1e-12) {
            rawNormals[i] /= len;
        } else {
            rawNormals[i] = glm::normalize(rawEcef[i]);
        }
    }

    // Remap vertices into first-appearance order for High-Water Mark index encoding
    std::vector<int32_t> remap(vertCount, -1);
    std::vector<uint16_t> orderedU;
    std::vector<uint16_t> orderedV;
    std::vector<uint16_t> orderedH;
    std::vector<glm::dvec3> orderedNormals;
    orderedU.reserve(vertCount);
    orderedV.reserve(vertCount);
    orderedH.reserve(vertCount);
    orderedNormals.reserve(vertCount);

    std::vector<uint16_t> remappedIndices(mesh.indices.size());
    uint16_t nextId = 0;
    for (size_t i = 0; i < mesh.indices.size(); ++i) {
        const uint16_t oldIdx = mesh.indices[i];
        if (remap[oldIdx] < 0) {
            remap[oldIdx] = nextId++;
            orderedU.push_back(rawU[oldIdx]);
            orderedV.push_back(rawV[oldIdx]);
            orderedH.push_back(rawHQuant[oldIdx]);
            orderedNormals.push_back(rawNormals[oldIdx]);
        }
        remappedIndices[i] = static_cast<uint16_t>(remap[oldIdx]);
    }

    // Bounding sphere and ECEF center
    glm::dvec3 centerEcef(0.0);
    for (const auto& p : rawEcef) {
        centerEcef += p;
    }
    centerEcef /= static_cast<double>(rawEcef.size());

    double maxDistSq = 0.0;
    for (const auto& p : rawEcef) {
        const glm::dvec3 d = p - centerEcef;
        maxDistSq = std::max(maxDistSq, glm::dot(d, d));
    }
    const double bsRadius = std::sqrt(maxDistSq);
    const glm::dvec3 horizonPt = computeHorizonOcclusionPoint(rawEcef, centerEcef);

    // Serialize Quantized-Mesh 1.0 binary buffer
    std::vector<uint8_t> out;
    out.reserve(88 + vertCount * 10 + triCount * 6 + gridDim * 8 + 64);

    // 1. Header (88 bytes)
    appendPOD<double>(out, centerEcef.x);
    appendPOD<double>(out, centerEcef.y);
    appendPOD<double>(out, centerEcef.z);
    appendPOD<float>(out, static_cast<float>(minH));
    appendPOD<float>(out, static_cast<float>(maxH));
    appendPOD<double>(out, centerEcef.x);
    appendPOD<double>(out, centerEcef.y);
    appendPOD<double>(out, centerEcef.z);
    appendPOD<double>(out, bsRadius);
    appendPOD<double>(out, horizonPt.x);
    appendPOD<double>(out, horizonPt.y);
    appendPOD<double>(out, horizonPt.z);

    // 2. Vertex Data (delta + Zig-Zag encoded u, v, height)
    const uint32_t outVertCount = static_cast<uint32_t>(orderedU.size());
    appendPOD<uint32_t>(out, outVertCount);

    int32_t prev = 0;
    for (uint32_t i = 0; i < outVertCount; ++i) {
        const int32_t cur = static_cast<int32_t>(orderedU[i]);
        appendPOD<uint16_t>(out, zigZagEncode(cur - prev));
        prev = cur;
    }
    prev = 0;
    for (uint32_t i = 0; i < outVertCount; ++i) {
        const int32_t cur = static_cast<int32_t>(orderedV[i]);
        appendPOD<uint16_t>(out, zigZagEncode(cur - prev));
        prev = cur;
    }
    prev = 0;
    for (uint32_t i = 0; i < outVertCount; ++i) {
        const int32_t cur = static_cast<int32_t>(orderedH[i]);
        appendPOD<uint16_t>(out, zigZagEncode(cur - prev));
        prev = cur;
    }

    // 3. Index Data (16-bit High-Water Mark encoded)
    appendPOD<uint32_t>(out, static_cast<uint32_t>(triCount));
    uint16_t highest = 0;
    for (const uint16_t idx : remappedIndices) {
        const uint16_t code = static_cast<uint16_t>(highest - idx);
        appendPOD<uint16_t>(out, code);
        if (code == 0) {
            ++highest;
        }
    }

    // 4. Edge Indices (West, South, East, North) collected from remapped vertices
    std::vector<uint16_t> westEdge, southEdge, eastEdge, northEdge;
    for (uint32_t i = 0; i < outVertCount; ++i) {
        if (orderedU[i] == 0) westEdge.push_back(static_cast<uint16_t>(i));
        if (orderedV[i] == 0) southEdge.push_back(static_cast<uint16_t>(i));
        if (orderedU[i] == 32767) eastEdge.push_back(static_cast<uint16_t>(i));
        if (orderedV[i] == 32767) northEdge.push_back(static_cast<uint16_t>(i));
    }

    const auto appendEdge = [&](const std::vector<uint16_t>& edge) {
        appendPOD<uint32_t>(out, static_cast<uint32_t>(edge.size()));
        for (uint16_t idx : edge) {
            appendPOD<uint16_t>(out, idx);
        }
    };
    appendEdge(westEdge);
    appendEdge(southEdge);
    appendEdge(eastEdge);
    appendEdge(northEdge);

    // 5. Extension ID 1: Oct-Encoded Vertex Normals
    appendPOD<uint8_t>(out, static_cast<uint8_t>(1));
    appendPOD<uint32_t>(out, outVertCount * 2);
    for (uint32_t i = 0; i < outVertCount; ++i) {
        uint8_t ox = 0, oy = 0;
        octEncodeNormal(orderedNormals[i], ox, oy);
        appendPOD<uint8_t>(out, ox);
        appendPOD<uint8_t>(out, oy);
    }

    fs::create_directories(outFile.parent_path());
    std::ofstream ofs(outFile, std::ios::binary);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return ofs.good();
}

struct TileCoord {
    int z;
    int x;
    int y;
};

struct ZoomRange {
    int startX;
    int startY;
    int endX;
    int endY;
};

} // namespace

int main(int argc, char** argv) {
    fs::path inputDir = "data/srtm";
    fs::path outputDir = "data/korea-terrain-rtin";
    int maxZoom = 12;
    int gridDim = 65;
    bool useRtin = true;
    double rtinErrorMeters = 6.0;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--input" && i + 1 < argc) {
            inputDir = argv[++i];
        } else if (arg == "--output" && i + 1 < argc) {
            outputDir = argv[++i];
        } else if (arg == "--max-zoom" && i + 1 < argc) {
            maxZoom = std::clamp(std::stoi(argv[++i]), 1, 14);
        } else if (arg == "--grid" && i + 1 < argc) {
            gridDim = std::clamp(std::stoi(argv[++i]), 17, 129);
        } else if (arg == "--mode" && i + 1 < argc) {
            const std::string m = argv[++i];
            useRtin = (m != "grid");
        } else if (arg == "--error" && i + 1 < argc) {
            rtinErrorMeters = std::max(0.5, std::stod(argv[++i]));
        }
    }

    if (useRtin) {
        // MARTINI requires gridDim = 2^k + 1 (e.g. 33, 65, 129)
        if (gridDim <= 33) gridDim = 33;
        else if (gridDim <= 65) gridDim = 65;
        else gridDim = 129;
    }

    const auto tStart = std::chrono::steady_clock::now();

    SrtmDataset dataset;
    if (!dataset.loadDirectory(inputDir)) {
        std::cerr << "Error: no valid SRTM .hgt / .hgt.zip files found in " << inputDir << "\n";
        return 1;
    }

    std::vector<TileCoord> jobs;
    std::vector<ZoomRange> ranges(static_cast<size_t>(maxZoom + 1));

    // Zoom 0: always emit both global root tiles (0/0/0 and 0/1/0)
    ranges[0] = ZoomRange{0, 0, 1, 0};
    jobs.push_back(TileCoord{0, 0, 0});
    jobs.push_back(TileCoord{0, 1, 0});

    for (int z = 1; z <= maxZoom; ++z) {
        const int nY = 1 << z;
        const int nX = 2 << z;
        const double tileLonSpan = 360.0 / static_cast<double>(nX);
        const double tileLatSpan = 180.0 / static_cast<double>(nY);

        const int startX = std::clamp(static_cast<int>(std::floor((dataset.minLon() + 180.0) / tileLonSpan)), 0, nX - 1);
        const int endX = std::clamp(static_cast<int>(std::floor((dataset.maxLon() + 180.0 - 1e-9) / tileLonSpan)), 0, nX - 1);
        const int startY = std::clamp(static_cast<int>(std::floor((dataset.minLat() + 90.0) / tileLatSpan)), 0, nY - 1);
        const int endY = std::clamp(static_cast<int>(std::floor((dataset.maxLat() + 90.0 - 1e-9) / tileLatSpan)), 0, nY - 1);

        ranges[static_cast<size_t>(z)] = ZoomRange{startX, startY, endX, endY};
        for (int x = startX; x <= endX; ++x) {
            for (int y = startY; y <= endY; ++y) {
                jobs.push_back(TileCoord{z, x, y});
            }
        }
    }

    std::cout << "Generating " << jobs.size() << " Quantized-Mesh 1.0 tiles ("
              << (useRtin ? "MARTINI RTIN, err=" + std::to_string(rtinErrorMeters) + "m" : "Regular Grid")
              << ", zoom 0.." << maxZoom << ", grid " << gridDim << "x" << gridDim
              << ") into " << outputDir << "...\n";

    // Pre-create z/x directories sequentially to avoid race conditions
    fs::create_directories(outputDir);
    for (int z = 0; z <= maxZoom; ++z) {
        const auto& r = ranges[static_cast<size_t>(z)];
        for (int x = r.startX; x <= r.endX; ++x) {
            fs::create_directories(outputDir / std::to_string(z) / std::to_string(x));
        }
    }

    std::atomic<size_t> nextJob{0};
    std::atomic<size_t> completed{0};
    std::atomic<size_t> failed{0};

    const unsigned int numThreads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> workers;
    workers.reserve(numThreads);

    for (unsigned int t = 0; t < numThreads; ++t) {
        workers.emplace_back([&]() {
            while (true) {
                const size_t idx = nextJob.fetch_add(1);
                if (idx >= jobs.size()) break;
                const TileCoord& tc = jobs[idx];
                const fs::path outPath = outputDir / std::to_string(tc.z) /
                                         std::to_string(tc.x) / (std::to_string(tc.y) + ".terrain");
                if (!writeQuantizedMeshTile(dataset, tc.z, tc.x, tc.y, gridDim, useRtin, rtinErrorMeters, outPath)) {
                    ++failed;
                }
                const size_t done = ++completed;
                if (done % 1000 == 0 || done == jobs.size()) {
                    std::cout << "  Progress: " << done << " / " << jobs.size() << " tiles\n";
                }
            }
        });
    }

    for (auto& w : workers) {
        w.join();
    }

    // Write layer.json
    const fs::path layerJsonPath = outputDir / "layer.json";
    std::ofstream lj(layerJsonPath);
    lj << std::fixed << std::setprecision(6);
    lj << "{\n";
    lj << "  \"tilejson\": \"2.1.0\",\n";
    lj << "  \"name\": \"Korea SRTM 30m Terrain\",\n";
    lj << "  \"description\": \"Offline Quantized-Mesh 1.0 terrain generated from SRTMGL1 30m HGT\",\n";
    lj << "  \"version\": \"1.0.0\",\n";
    lj << "  \"format\": \"quantized-mesh-1.0\",\n";
    lj << "  \"attribution\": \"NASA SRTMGL1 30m\",\n";
    lj << "  \"scheme\": \"tms\",\n";
    lj << "  \"projection\": \"EPSG:4326\",\n";
    lj << "  \"minzoom\": 0,\n";
    lj << "  \"maxzoom\": " << maxZoom << ",\n";
    lj << "  \"bounds\": [" << dataset.minLon() << ", " << dataset.minLat() << ", "
       << dataset.maxLon() << ", " << dataset.maxLat() << "],\n";
    lj << "  \"extensions\": [\"octvertexnormals\"],\n";
    lj << "  \"tiles\": [\"{z}/{x}/{y}.terrain\"],\n";
    lj << "  \"available\": [\n";
    for (int z = 0; z <= maxZoom; ++z) {
        const auto& r = ranges[static_cast<size_t>(z)];
        lj << "    [{\"startX\": " << r.startX
           << ", \"startY\": " << r.startY
           << ", \"endX\": " << r.endX
           << ", \"endY\": " << r.endY << "}]";
        if (z < maxZoom) lj << ",";
        lj << "\n";
    }
    lj << "  ]\n";
    lj << "}\n";
    lj.close();

    const auto tEnd = std::chrono::steady_clock::now();
    const double secs = std::chrono::duration<double>(tEnd - tStart).count();
    std::cout << "Done in " << std::fixed << std::setprecision(1) << secs
              << "s! Wrote " << layerJsonPath << " (failed: " << failed.load() << ")\n";
    return failed.load() == 0 ? 0 : 1;
}
