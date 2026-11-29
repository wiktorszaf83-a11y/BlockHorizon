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
    std::vector<ChunkDrawRange>& ranges,
    WorldRenderStats& stats) {
    vertices.clear();
    ranges.clear();
    stats = {};
    if (world == nullptr) return;
    world->rethrowMeshWorkerError();
    stats.totalChunks = world->getChunkCount();

    Frustum cameraFrustum;
    cameraFrustum.calculateFrustum(viewProjection);

    std::vector<int64_t> chunkXs;
    std::vector<int64_t> chunkZs;
    for (int64_t offset = -renderDistance; offset <= renderDistance; ++offset) {
        chunkXs.push_back(playerChunkX + offset);
        chunkZs.push_back(playerChunkZ + offset);
    }
    const auto horizontalDistance = [playerChunkX, playerChunkZ](int64_t left, int64_t right) {
        return std::abs(left - playerChunkX) + std::abs(right - playerChunkZ);
    };
    std::sort(chunkXs.begin(), chunkXs.end(), [&horizontalDistance, playerChunkZ](int64_t left, int64_t right) {
        return horizontalDistance(left, playerChunkZ) < horizontalDistance(right, playerChunkZ);
    });
    std::sort(chunkZs.begin(), chunkZs.end(), [&horizontalDistance, playerChunkX](int64_t left, int64_t right) {
        return horizontalDistance(playerChunkX, left) < horizontalDistance(playerChunkX, right);
    });
    std::vector<int> chunkYs{ -1, 0, 1, 2, 3, 4, 5 };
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

    for (int64_t chunkX : chunkXs) {
        for (int64_t chunkZ : chunkZs) {
            for (int chunkY : chunkYs) {
                const float offsetX = static_cast<float>(chunkX * 16);
                const float offsetY = static_cast<float>(chunkY * 16);
                const float offsetZ = static_cast<float>(chunkZ * 16);
                if (!cameraFrustum.isAabbInFrustum(
                    offsetX, offsetY, offsetZ,
                    offsetX + 16.0f, offsetY + 16.0f, offsetZ + 16.0f)) {
                    continue;
                }

                Chunk* chunk = world->getChunkSafe(chunkX, chunkY, chunkZ);
                if (chunk == nullptr || chunk->getIsAllAir()) continue;

                const int64_t ringDistance = std::max(
                    std::llabs(chunkX - playerChunkX),
                    std::llabs(chunkZ - playerChunkZ));
                const int targetLod = ringDistance <= 2 ? 0 : (ringDistance <= 5 ? 1 : 2);
                world->requestMeshBuild(chunk, targetLod);

                std::shared_ptr<const std::vector<Vertex>> mesh = chunk->getMesh(targetLod);
                if (mesh == nullptr) {
                    constexpr int fallbackLods[3][2] = { { 1, 2 }, { 0, 2 }, { 1, 0 } };
                    for (int fallback : fallbackLods[targetLod]) {
                        mesh = chunk->getMesh(fallback);
                        if (mesh != nullptr) break;
                    }
                }
                if (mesh == nullptr || mesh->empty()) continue;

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
    }

    std::sort(visibleChunks.begin(), visibleChunks.end(), [](const VisibleChunk& left, const VisibleChunk& right) {
        return left.viewDepth < right.viewDepth;
    });

    for (const VisibleChunk& visible : visibleChunks) {
        const std::vector<Vertex>& mesh = *visible.mesh;
        if (mesh.size() % 4 != 0) {
            throw std::logic_error("Chunk mesh contains a partial quad.");
        }
        const size_t triangleVertexCount = mesh.size() / 4 * 6;
        const size_t maxVertexCount = std::numeric_limits<uint32_t>::max();
        if (triangleVertexCount > maxVertexCount ||
            vertices.size() > maxVertexCount - triangleVertexCount) {
            throw std::length_error("Visible world mesh exceeds Vulkan's vertex index range.");
        }

        ranges.push_back({
            static_cast<uint32_t>(vertices.size()),
            static_cast<uint32_t>(triangleVertexCount),
            static_cast<float>(visible.chunkX * 16),
            static_cast<float>(visible.chunkY * 16),
            static_cast<float>(visible.chunkZ * 16),
            visible.chunkX,
            visible.chunkY,
            visible.chunkZ
        });
        for (size_t face = 0; face < mesh.size(); face += 4) {
            vertices.push_back(mesh[face]);
            vertices.push_back(mesh[face + 1]);
            vertices.push_back(mesh[face + 2]);
            vertices.push_back(mesh[face + 2]);
            vertices.push_back(mesh[face + 3]);
            vertices.push_back(mesh[face]);
        }
    }

    stats.visibleChunks = ranges.size();
    stats.drawCalls = ranges.size();
    stats.renderedVertices = vertices.size();
}
