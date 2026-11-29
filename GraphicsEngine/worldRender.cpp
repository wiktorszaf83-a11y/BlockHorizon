#include "worldRender.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>

#include "chunk.hpp"
#include "world.hpp"

BlockColor getBlockColor(uint8_t blockId) {
    switch (blockId) {
    case 0: return { 0, 0, 0 };
    case 1: return { 101, 67, 33 };
    case 2: return { 86, 176, 0 };
    case 3: return { 128, 128, 128 };
    case 4: return { 100, 100, 100 };
    case 5: return { 0, 0, 0 };
    case 6: return { 170, 142, 85 };
    case 7: return { 219, 209, 159 };
    case 8: return { 164, 168, 184 };
    case 9: return { 136, 126, 126 };
    case 10: return { 35, 137, 218 };
    case 11: return { 207, 16, 32 };
    case 12: return { 63, 42, 20 };
    case 13: return { 34, 139, 34 };
    case 14: return { 101, 67, 33 };
    case 15: return { 133, 94, 66 };
    case 16: return { 48, 45, 40 };
    case 17: return { 194, 125, 68 };
    case 18: return { 93, 65, 38 };
    case 19: return { 38, 125, 48 };
    case 20: return { 222, 220, 202 };
    case 21: return { 76, 142, 65 };
    case 22: return { 77, 67, 53 };
    case 23: return { 37, 91, 62 };
    case 24: return { 174, 126, 76 };
    case 25: return { 220, 77, 105 };
    case 26: return { 91, 160, 57 };
    default: return { 255, 0, 255 };
    }
}

void collectWorldMeshes(
    World* world,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    float cameraY,
    int renderDistance,
    const Matrix4& viewProjection,
    std::vector<Vertex>& vertices,
    std::vector<uint32_t>& indices,
    std::vector<ChunkDrawRange>& ranges,
    WorldRenderStats& stats,
    const std::unordered_map<ChunkPos, bool, ChunkPosHash>& occlusionResults) {
    vertices.clear();
    indices.clear();
    ranges.clear();
    stats = {};
    if (world == nullptr) return;
    world->rethrowWorkerError();
    stats.totalLoaded = world->getLoadedColumnCount();

    Frustum cameraFrustum;
    cameraFrustum.calculateFrustum(viewProjection);

    struct HorizontalChunk {
        int64_t x;
        int64_t z;
        int64_t distanceSquared;
    };
    std::vector<HorizontalChunk> horizontalChunks;
    for (int64_t x = playerChunkX - renderDistance; x <= playerChunkX + renderDistance; ++x) {
        for (int64_t z = playerChunkZ - renderDistance; z <= playerChunkZ + renderDistance; ++z) {
            const int64_t dx = x - playerChunkX;
            const int64_t dz = z - playerChunkZ;
            const int64_t distanceSquared = dx * dx + dz * dz;
            horizontalChunks.push_back({ x, z, distanceSquared });
        }
    }
    std::sort(horizontalChunks.begin(), horizontalChunks.end(), [](const HorizontalChunk& left, const HorizontalChunk& right) {
        if (left.distanceSquared != right.distanceSquared) return left.distanceSquared < right.distanceSquared;
        if (left.x != right.x) return left.x < right.x;
        return left.z < right.z;
    });
    std::vector<int> chunkYs{ -1, 0, 1, 2, 3, 4, 5, 6 };
    std::sort(chunkYs.begin(), chunkYs.end(), [cameraY](int left, int right) {
        return std::abs(static_cast<float>(left * 16 + 8) - cameraY) <
            std::abs(static_cast<float>(right * 16 + 8) - cameraY);
    });

    struct VisibleChunk {
        std::shared_ptr<const std::vector<Vertex>> mesh;
        int64_t chunkX;
        int64_t chunkY;
        int64_t chunkZ;
        float viewDepth;
    };
    std::vector<VisibleChunk> visibleChunks;
    constexpr size_t maxMeshRequestsPerFrame = 6;
    size_t meshRequestsThisFrame = 0;

    for (const HorizontalChunk& horizontal : horizontalChunks) {
        const int64_t chunkX = horizontal.x;
        const int64_t chunkZ = horizontal.z;
        for (int chunkY : chunkYs) {
                const float offsetX = static_cast<float>(chunkX * 16);
                const float offsetY = static_cast<float>(chunkY * 16);
                const float offsetZ = static_cast<float>(chunkZ * 16);
                std::shared_ptr<Chunk> chunk = world->getChunkShared(chunkX, chunkY, chunkZ);
                if (chunk == nullptr || chunk->getIsAllAir()) continue;
                const ChunkBounds bounds = chunk->getOccupiedBounds();
                if (bounds.empty || !cameraFrustum.isAabbInFrustum(
                    offsetX + bounds.minX, offsetY + bounds.minY, offsetZ + bounds.minZ,
                    offsetX + bounds.maxX + 1.0f, offsetY + bounds.maxY + 1.0f,
                    offsetZ + bounds.maxZ + 1.0f)) {
                    continue;
                }
                ++stats.frustumSections;

                const int64_t ringDistance = std::max(
                    std::llabs(chunkX - playerChunkX),
                    std::llabs(chunkZ - playerChunkZ));
                const int highDetailRadius = std::max(2, renderDistance / 5);
                const int mediumDetailRadius = std::max(
                    highDetailRadius + 1, (renderDistance * 2) / 3);
                const int targetLod = ringDistance <= highDetailRadius ? 0 :
                    (ringDistance <= mediumDetailRadius ? 1 : 2);
                chunk->cancelOtherMeshBuilds(targetLod);
                if (meshRequestsThisFrame < maxMeshRequestsPerFrame) {
                    if (world->requestMeshBuild(
                        chunk, targetLod, horizontal.distanceSquared)) ++meshRequestsThisFrame;
                }

                std::shared_ptr<const std::vector<Vertex>> mesh = chunk->getMesh(targetLod);
                if (mesh == nullptr) {
                    constexpr int fallbackLods[3][2] = { { 1, 2 }, { 0, 2 }, { 1, 0 } };
                    for (int fallback : fallbackLods[targetLod]) {
                        mesh = chunk->getMesh(fallback);
                        if (mesh != nullptr) break;
                    }
                }
                if (mesh == nullptr || mesh->empty()) continue;
                const ChunkPos chunkPosition{ chunkX, chunkY, chunkZ };
                const auto occlusion = occlusionResults.find(chunkPosition);
                if (occlusion != occlusionResults.end() && occlusion->second) continue;

                const float centerX = offsetX + 8.0f;
                const float centerY = offsetY + 8.0f;
                const float centerZ = offsetZ + 8.0f;
                const float viewDepth =
                    viewProjection.at(3, 0) * centerX +
                    viewProjection.at(3, 1) * centerY +
                    viewProjection.at(3, 2) * centerZ +
                    viewProjection.at(3, 3);
                visibleChunks.push_back({
                    std::move(mesh),
                    chunkX,
                    chunkY,
                    chunkZ,
                    viewDepth
                });
        }
    }

    std::sort(visibleChunks.begin(), visibleChunks.end(), [](const VisibleChunk& left, const VisibleChunk& right) {
        return left.viewDepth < right.viewDepth;
    });

    for (const VisibleChunk& visible : visibleChunks) {
        const std::vector<Vertex>& mesh = *visible.mesh;
        if (mesh.size() % 4 != 0) {
            throw std::logic_error("Chunk mesh contains a partial quad.");
        }
        const size_t maxVertexCount = std::numeric_limits<uint32_t>::max();
        const size_t indexCount = mesh.size() / 4 * 6;
        if (mesh.size() > maxVertexCount || indexCount > maxVertexCount ||
            vertices.size() > maxVertexCount - mesh.size() ||
            indices.size() > maxVertexCount - indexCount) {
            throw std::length_error("Visible world mesh exceeds Vulkan's vertex index range.");
        }

        ranges.push_back({
            static_cast<uint32_t>(indices.size()),
            static_cast<uint32_t>(indexCount),
            static_cast<float>(visible.chunkX * 16),
            static_cast<float>(visible.chunkY * 16),
            static_cast<float>(visible.chunkZ * 16),
            visible.chunkX,
            visible.chunkY,
            visible.chunkZ
        });
        for (size_t face = 0; face < mesh.size(); face += 4) {
            const uint32_t baseVertex = static_cast<uint32_t>(vertices.size());
            vertices.insert(vertices.end(), mesh.begin() + face, mesh.begin() + face + 4);
            indices.insert(indices.end(), {
                baseVertex, baseVertex + 1, baseVertex + 2,
                baseVertex + 2, baseVertex + 3, baseVertex
            });
        }
    }

    stats.drawnSections = ranges.size();
    stats.drawCalls = ranges.size();
    stats.renderedVertices = vertices.size();
}
