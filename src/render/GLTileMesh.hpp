#pragma once

#include <glad/glad.h>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstdint>
#include <vector>

namespace CesiumRasterOverlays {
class RasterOverlayTile;
}

struct TileVertex {
    float px, py, pz;
    float nx, ny, nz;
    float u0, v0;
    float ovU, ovV;
};

struct CpuImageData {
    int32_t width = 0;
    int32_t height = 0;
    int32_t channels = 4;
    std::vector<uint8_t> pixels;
};

struct CpuPrimitiveData {
    std::vector<TileVertex> vertices;
    std::vector<uint32_t> indices;
    glm::dmat4 modelToEcef{1.0};
    glm::vec4 baseColorFactor{1.0f};
    int32_t textureIndex = -1;
};

struct CpuTileData {
    std::vector<CpuPrimitiveData> primitives;
    std::vector<CpuImageData> textures;
};

struct AttachedRasterOverlay {
    const CesiumRasterOverlays::RasterOverlayTile* pRasterTile = nullptr;
    GLuint textureId = 0;
    int32_t overlayTexCoordId = 0;
    glm::vec2 translation{0.0f, 0.0f};
    glm::vec2 scale{1.0f, 1.0f};
};

struct GpuPrimitive {
    GLuint vao = 0;
    GLuint vbo = 0;
    GLuint ebo = 0;
    GLsizei indexCount = 0;
    GLsizei vertexCount = 0;
    glm::dmat4 modelToEcef{1.0};
    glm::vec4 baseColorFactor{1.0f};
    GLuint baseTextureId = 0;
};

struct GpuTileResources {
    std::vector<GpuPrimitive> primitives;
    std::vector<GLuint> ownedTextures;
    std::vector<AttachedRasterOverlay> overlays;
};

struct GpuRasterResources {
    GLuint textureId = 0;
};
