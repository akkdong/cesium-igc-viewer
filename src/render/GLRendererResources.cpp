#include "render/GLRendererResources.hpp"
#include "render/GLTileMesh.hpp"

#include <Cesium3DTilesSelection/Tile.h>
#include <CesiumAsync/AsyncSystem.h>
#include <CesiumGltf/AccessorView.h>
#include <CesiumGltf/Model.h>
#include <CesiumGltfContent/GltfUtilities.h>
#include <CesiumImage/ImageAsset.h>
#include <CesiumRasterOverlays/RasterOverlayTile.h>

#include <glm/geometric.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cstring>
#include <memory>

namespace {

CpuImageData copyImageAsset(const CesiumImage::ImageAsset& image) {
    CpuImageData out;
    if (image.width <= 0 || image.height <= 0 ||
        image.compressedPixelFormat != CesiumImage::GpuCompressedPixelFormat::NONE ||
        image.bytesPerChannel != 1 ||
        image.pixelData.empty()) {
        return out;
    }

    const int32_t channels = image.channels;
    if (channels < 1 || channels > 4) {
        return out;
    }

    const size_t expectedBytes =
        static_cast<size_t>(image.width) *
        static_cast<size_t>(image.height) *
        static_cast<size_t>(channels);
    if (image.pixelData.size() < expectedBytes) {
        return out;
    }

    out.width = image.width;
    out.height = image.height;
    out.channels = channels;
    out.pixels.resize(expectedBytes);
    std::memcpy(out.pixels.data(), image.pixelData.data(), expectedBytes);
    return out;
}

GLuint uploadTexture2D(const CpuImageData& img, bool clampToEdge) {
    if (img.width <= 0 || img.height <= 0 || img.pixels.empty()) {
        return 0;
    }

    GLenum format = GL_RGBA;
    GLenum internalFormat = GL_RGBA8;
    if (img.channels == 1) {
        format = GL_RED;
        internalFormat = GL_R8;
    } else if (img.channels == 2) {
        format = GL_RG;
        internalFormat = GL_RG8;
    } else if (img.channels == 3) {
        format = GL_RGB;
        internalFormat = GL_RGB8;
    }

    GLuint texId = 0;
    glGenTextures(1, &texId);
    glBindTexture(GL_TEXTURE_2D, texId);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glTexImage2D(
        GL_TEXTURE_2D,
        0,
        internalFormat,
        img.width,
        img.height,
        0,
        format,
        GL_UNSIGNED_BYTE,
        img.pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);

    const GLint wrap = clampToEdge ? GL_CLAMP_TO_EDGE : GL_REPEAT;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    glBindTexture(GL_TEXTURE_2D, 0);
    return texId;
}

template <typename TIndex>
void copyIndicesTyped(
    const CesiumGltf::Model& model,
    int32_t accessorIndex,
    std::vector<uint32_t>& outIndices) {
    CesiumGltf::AccessorView<TIndex> view(model, accessorIndex);
    if (view.status() != CesiumGltf::AccessorViewStatus::Valid) {
        return;
    }
    outIndices.resize(static_cast<size_t>(view.size()));
    for (int64_t i = 0; i < view.size(); ++i) {
        outIndices[static_cast<size_t>(i)] = static_cast<uint32_t>(view[i]);
    }
}

void computeSmoothNormals(CpuPrimitiveData& prim) {
    std::vector<glm::vec3> accum(prim.vertices.size(), glm::vec3(0.0f));
    const size_t triCount = prim.indices.empty()
        ? prim.vertices.size() / 3
        : prim.indices.size() / 3;

    for (size_t t = 0; t < triCount; ++t) {
        const uint32_t i0 = prim.indices.empty() ? static_cast<uint32_t>(t * 3 + 0) : prim.indices[t * 3 + 0];
        const uint32_t i1 = prim.indices.empty() ? static_cast<uint32_t>(t * 3 + 1) : prim.indices[t * 3 + 1];
        const uint32_t i2 = prim.indices.empty() ? static_cast<uint32_t>(t * 3 + 2) : prim.indices[t * 3 + 2];
        if (i0 >= prim.vertices.size() || i1 >= prim.vertices.size() || i2 >= prim.vertices.size()) {
            continue;
        }
        const glm::vec3 p0(prim.vertices[i0].px, prim.vertices[i0].py, prim.vertices[i0].pz);
        const glm::vec3 p1(prim.vertices[i1].px, prim.vertices[i1].py, prim.vertices[i1].pz);
        const glm::vec3 p2(prim.vertices[i2].px, prim.vertices[i2].py, prim.vertices[i2].pz);
        const glm::vec3 n = glm::cross(p1 - p0, p2 - p0);
        accum[i0] += n;
        accum[i1] += n;
        accum[i2] += n;
    }

    for (size_t i = 0; i < prim.vertices.size(); ++i) {
        const float len = glm::length(accum[i]);
        const glm::vec3 n = (len > 1e-8f) ? (accum[i] / len) : glm::vec3(0.0f, 0.0f, 1.0f);
        prim.vertices[i].nx = n.x;
        prim.vertices[i].ny = n.y;
        prim.vertices[i].nz = n.z;
    }
}

} // namespace

CesiumAsync::Future<Cesium3DTilesSelection::TileLoadResultAndRenderResources>
GLRendererResources::prepareInLoadThread(
    const CesiumAsync::AsyncSystem& asyncSystem,
    Cesium3DTilesSelection::TileLoadResult&& tileLoadResult,
    const glm::dmat4& transform,
    const std::any& /*rendererOptions*/) {
    auto* pModel = std::get_if<CesiumGltf::Model>(&tileLoadResult.contentKind);
    if (!pModel) {
        return asyncSystem.createResolvedFuture(
            Cesium3DTilesSelection::TileLoadResultAndRenderResources{
                std::move(tileLoadResult),
                nullptr
            });
    }

    auto cpuTile = std::make_unique<CpuTileData>();

    glm::dmat4 rootTransform = CesiumGltfContent::GltfUtilities::applyRtcCenter(*pModel, transform);
    rootTransform = CesiumGltfContent::GltfUtilities::applyGltfUpAxisTransform(*pModel, rootTransform);

    // Extract embedded glTF textures
    cpuTile->textures.resize(pModel->textures.size());
    for (size_t i = 0; i < pModel->textures.size(); ++i) {
        const int32_t imgIdx = pModel->textures[i].source;
        if (imgIdx >= 0 && static_cast<size_t>(imgIdx) < pModel->images.size()) {
            const auto& img = pModel->images[static_cast<size_t>(imgIdx)];
            if (img.pAsset) {
                cpuTile->textures[i] = copyImageAsset(*img.pAsset);
            }
        }
    }

    pModel->forEachPrimitiveInScene(
        -1,
        [&](CesiumGltf::Model& gltf,
            CesiumGltf::Node& /*node*/,
            CesiumGltf::Mesh& /*mesh*/,
            CesiumGltf::MeshPrimitive& primitive,
            const glm::dmat4& nodeTransform) {
            if (primitive.mode != CesiumGltf::MeshPrimitive::Mode::TRIANGLES) {
                return;
            }

            const auto posIt = primitive.attributes.find("POSITION");
            if (posIt == primitive.attributes.end()) {
                return;
            }

            CesiumGltf::AccessorView<glm::vec3> posView(gltf, posIt->second);
            if (posView.status() != CesiumGltf::AccessorViewStatus::Valid || posView.size() <= 0) {
                return;
            }

            CpuPrimitiveData primData;
            primData.modelToEcef = rootTransform * nodeTransform;

            const size_t vertexCount = static_cast<size_t>(posView.size());
            primData.vertices.resize(vertexCount);

            // Optional NORMAL
            bool hasNormals = false;
            CesiumGltf::AccessorView<glm::vec3> normView;
            if (auto it = primitive.attributes.find("NORMAL"); it != primitive.attributes.end()) {
                normView = CesiumGltf::AccessorView<glm::vec3>(gltf, it->second);
                hasNormals = (normView.status() == CesiumGltf::AccessorViewStatus::Valid &&
                              normView.size() == posView.size());
            }

            // Optional TEXCOORD_0
            bool hasUv0 = false;
            CesiumGltf::AccessorView<glm::vec2> uv0View;
            if (auto it = primitive.attributes.find("TEXCOORD_0"); it != primitive.attributes.end()) {
                uv0View = CesiumGltf::AccessorView<glm::vec2>(gltf, it->second);
                hasUv0 = (uv0View.status() == CesiumGltf::AccessorViewStatus::Valid &&
                          uv0View.size() == posView.size());
            }

            // Optional _CESIUMOVERLAY_0 (raster overlay texture coordinates)
            bool hasOverlayUv = false;
            CesiumGltf::AccessorView<glm::vec2> overlayUvView;
            if (auto it = primitive.attributes.find("_CESIUMOVERLAY_0"); it != primitive.attributes.end()) {
                overlayUvView = CesiumGltf::AccessorView<glm::vec2>(gltf, it->second);
                hasOverlayUv = (overlayUvView.status() == CesiumGltf::AccessorViewStatus::Valid &&
                                overlayUvView.size() == posView.size());
            }

            for (size_t i = 0; i < vertexCount; ++i) {
                TileVertex& v = primData.vertices[i];
                const glm::vec3 p = posView[static_cast<int64_t>(i)];
                v.px = p.x;
                v.py = p.y;
                v.pz = p.z;

                if (hasNormals) {
                    const glm::vec3 n = normView[static_cast<int64_t>(i)];
                    v.nx = n.x;
                    v.ny = n.y;
                    v.nz = n.z;
                } else {
                    v.nx = 0.0f;
                    v.ny = 0.0f;
                    v.nz = 1.0f;
                }

                if (hasUv0) {
                    const glm::vec2 uv = uv0View[static_cast<int64_t>(i)];
                    v.u0 = uv.x;
                    v.v0 = uv.y;
                } else {
                    v.u0 = 0.0f;
                    v.v0 = 0.0f;
                }

                if (hasOverlayUv) {
                    const glm::vec2 ov = overlayUvView[static_cast<int64_t>(i)];
                    v.ovU = ov.x;
                    v.ovV = ov.y;
                } else {
                    v.ovU = v.u0;
                    v.ovV = v.v0;
                }
            }

            // Optional indices
            if (primitive.indices >= 0 &&
                static_cast<size_t>(primitive.indices) < gltf.accessors.size()) {
                const auto& acc = gltf.accessors[static_cast<size_t>(primitive.indices)];
                if (acc.componentType == CesiumGltf::Accessor::ComponentType::UNSIGNED_BYTE) {
                    copyIndicesTyped<uint8_t>(gltf, primitive.indices, primData.indices);
                } else if (acc.componentType == CesiumGltf::Accessor::ComponentType::UNSIGNED_SHORT) {
                    copyIndicesTyped<uint16_t>(gltf, primitive.indices, primData.indices);
                } else if (acc.componentType == CesiumGltf::Accessor::ComponentType::UNSIGNED_INT) {
                    copyIndicesTyped<uint32_t>(gltf, primitive.indices, primData.indices);
                }
            }

            if (!hasNormals) {
                computeSmoothNormals(primData);
            }

            // Material base color & texture
            if (primitive.material >= 0 &&
                static_cast<size_t>(primitive.material) < gltf.materials.size()) {
                const auto& mat = gltf.materials[static_cast<size_t>(primitive.material)];
                if (mat.pbrMetallicRoughness.has_value()) {
                    const auto& pbr = *mat.pbrMetallicRoughness;
                    if (pbr.baseColorFactor.size() >= 4) {
                        primData.baseColorFactor = glm::vec4(
                            static_cast<float>(pbr.baseColorFactor[0]),
                            static_cast<float>(pbr.baseColorFactor[1]),
                            static_cast<float>(pbr.baseColorFactor[2]),
                            static_cast<float>(pbr.baseColorFactor[3]));
                    }
                    if (pbr.baseColorTexture.has_value() &&
                        pbr.baseColorTexture->index >= 0 &&
                        static_cast<size_t>(pbr.baseColorTexture->index) < cpuTile->textures.size()) {
                        primData.textureIndex = pbr.baseColorTexture->index;
                    }
                }
            }

            cpuTile->primitives.push_back(std::move(primData));
        });

    return asyncSystem.createResolvedFuture(
        Cesium3DTilesSelection::TileLoadResultAndRenderResources{
            std::move(tileLoadResult),
            cpuTile.release()
        });
}

void* GLRendererResources::prepareInMainThread(
    Cesium3DTilesSelection::Tile& /*tile*/,
    void* pLoadThreadResult) {
    if (!pLoadThreadResult) {
        return nullptr;
    }

    std::unique_ptr<CpuTileData> cpuTile(static_cast<CpuTileData*>(pLoadThreadResult));
    auto gpuTile = std::make_unique<GpuTileResources>();

    gpuTile->ownedTextures.resize(cpuTile->textures.size(), 0);
    for (size_t i = 0; i < cpuTile->textures.size(); ++i) {
        if (!cpuTile->textures[i].pixels.empty()) {
            gpuTile->ownedTextures[i] = uploadTexture2D(cpuTile->textures[i], false);
        }
    }

    gpuTile->primitives.reserve(cpuTile->primitives.size());
    for (const auto& cpuPrim : cpuTile->primitives) {
        if (cpuPrim.vertices.empty()) {
            continue;
        }

        GpuPrimitive gpuPrim;
        gpuPrim.modelToEcef = cpuPrim.modelToEcef;
        gpuPrim.baseColorFactor = cpuPrim.baseColorFactor;
        gpuPrim.vertexCount = static_cast<GLsizei>(cpuPrim.vertices.size());
        gpuPrim.indexCount = static_cast<GLsizei>(cpuPrim.indices.size());
        if (cpuPrim.textureIndex >= 0 &&
            static_cast<size_t>(cpuPrim.textureIndex) < gpuTile->ownedTextures.size()) {
            gpuPrim.baseTextureId = gpuTile->ownedTextures[static_cast<size_t>(cpuPrim.textureIndex)];
        }

        glGenVertexArrays(1, &gpuPrim.vao);
        glBindVertexArray(gpuPrim.vao);

        glGenBuffers(1, &gpuPrim.vbo);
        glBindBuffer(GL_ARRAY_BUFFER, gpuPrim.vbo);
        glBufferData(
            GL_ARRAY_BUFFER,
            static_cast<GLsizeiptr>(cpuPrim.vertices.size() * sizeof(TileVertex)),
            cpuPrim.vertices.data(),
            GL_STATIC_DRAW);

        if (!cpuPrim.indices.empty()) {
            glGenBuffers(1, &gpuPrim.ebo);
            glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, gpuPrim.ebo);
            glBufferData(
                GL_ELEMENT_ARRAY_BUFFER,
                static_cast<GLsizeiptr>(cpuPrim.indices.size() * sizeof(uint32_t)),
                cpuPrim.indices.data(),
                GL_STATIC_DRAW);
        }

        // Location 0: position (vec3)
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(TileVertex), reinterpret_cast<void*>(offsetof(TileVertex, px)));
        // Location 1: normal (vec3)
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(TileVertex), reinterpret_cast<void*>(offsetof(TileVertex, nx)));
        // Location 2: uv0 (vec2)
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(TileVertex), reinterpret_cast<void*>(offsetof(TileVertex, u0)));
        // Location 3: overlay uv (vec2)
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(TileVertex), reinterpret_cast<void*>(offsetof(TileVertex, ovU)));

        glBindVertexArray(0);
        gpuTile->primitives.push_back(gpuPrim);
    }

    return gpuTile.release();
}

void GLRendererResources::free(
    Cesium3DTilesSelection::Tile& /*tile*/,
    void* pLoadThreadResult,
    void* pMainThreadResult) noexcept {
    if (pLoadThreadResult) {
        delete static_cast<CpuTileData*>(pLoadThreadResult);
    }
    if (pMainThreadResult) {
        auto* gpuTile = static_cast<GpuTileResources*>(pMainThreadResult);
        for (const auto& prim : gpuTile->primitives) {
            if (prim.ebo != 0) glDeleteBuffers(1, &prim.ebo);
            if (prim.vbo != 0) glDeleteBuffers(1, &prim.vbo);
            if (prim.vao != 0) glDeleteVertexArrays(1, &prim.vao);
        }
        for (GLuint tex : gpuTile->ownedTextures) {
            if (tex != 0) glDeleteTextures(1, &tex);
        }
        delete gpuTile;
    }
}

void* GLRendererResources::prepareRasterInLoadThread(
    CesiumImage::ImageAsset& image,
    const std::any& /*rendererOptions*/) {
    auto cpuImg = std::make_unique<CpuImageData>(copyImageAsset(image));
    if (cpuImg->pixels.empty()) {
        return nullptr;
    }
    return cpuImg.release();
}

void* GLRendererResources::prepareRasterInMainThread(
    CesiumRasterOverlays::RasterOverlayTile& /*rasterTile*/,
    void* pLoadThreadResult) {
    if (!pLoadThreadResult) {
        return nullptr;
    }
    std::unique_ptr<CpuImageData> cpuImg(static_cast<CpuImageData*>(pLoadThreadResult));
    GLuint texId = uploadTexture2D(*cpuImg, true);
    if (texId == 0) {
        return nullptr;
    }
    auto gpuRaster = std::make_unique<GpuRasterResources>();
    gpuRaster->textureId = texId;
    return gpuRaster.release();
}

void GLRendererResources::freeRaster(
    const CesiumRasterOverlays::RasterOverlayTile& /*rasterTile*/,
    void* pLoadThreadResult,
    void* pMainThreadResult) noexcept {
    if (pLoadThreadResult) {
        delete static_cast<CpuImageData*>(pLoadThreadResult);
    }
    if (pMainThreadResult) {
        auto* gpuRaster = static_cast<GpuRasterResources*>(pMainThreadResult);
        if (gpuRaster->textureId != 0) {
            glDeleteTextures(1, &gpuRaster->textureId);
        }
        delete gpuRaster;
    }
}

void GLRendererResources::attachRasterInMainThread(
    const Cesium3DTilesSelection::Tile& tile,
    int32_t overlayTextureCoordinateID,
    const CesiumRasterOverlays::RasterOverlayTile& rasterTile,
    void* pMainThreadRendererResources,
    const glm::dvec2& translation,
    const glm::dvec2& scale) {
    const auto* pRenderContent = tile.getContent().getRenderContent();
    if (!pRenderContent || !pMainThreadRendererResources) {
        return;
    }
    auto* gpuTile = static_cast<GpuTileResources*>(pRenderContent->getRenderResources());
    auto* gpuRaster = static_cast<GpuRasterResources*>(pMainThreadRendererResources);
    if (!gpuTile || !gpuRaster || gpuRaster->textureId == 0) {
        return;
    }

    AttachedRasterOverlay entry;
    entry.pRasterTile = &rasterTile;
    entry.textureId = gpuRaster->textureId;
    entry.overlayTexCoordId = overlayTextureCoordinateID;
    entry.translation = glm::vec2(static_cast<float>(translation.x), static_cast<float>(translation.y));
    entry.scale = glm::vec2(static_cast<float>(scale.x), static_cast<float>(scale.y));

    // Replace if already attached, otherwise append
    for (auto& existing : gpuTile->overlays) {
        if (existing.pRasterTile == &rasterTile) {
            existing = entry;
            return;
        }
    }
    gpuTile->overlays.push_back(entry);
}

void GLRendererResources::detachRasterInMainThread(
    const Cesium3DTilesSelection::Tile& tile,
    int32_t /*overlayTextureCoordinateID*/,
    const CesiumRasterOverlays::RasterOverlayTile& rasterTile,
    void* /*pMainThreadRendererResources*/) noexcept {
    const auto* pRenderContent = tile.getContent().getRenderContent();
    if (!pRenderContent) {
        return;
    }
    auto* gpuTile = static_cast<GpuTileResources*>(pRenderContent->getRenderResources());
    if (!gpuTile) {
        return;
    }

    auto& overlays = gpuTile->overlays;
    overlays.erase(
        std::remove_if(
            overlays.begin(),
            overlays.end(),
            [&](const AttachedRasterOverlay& o) { return o.pRasterTile == &rasterTile; }),
        overlays.end());
}
