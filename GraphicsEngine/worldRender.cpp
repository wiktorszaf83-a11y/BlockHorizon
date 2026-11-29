#include "worldRender.hpp"

#include <algorithm>
#include <limits>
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
    int renderDistance,
    const Matrix4& viewProjection,
    std::vector<Vertex>& vertices,
    std::vector<ChunkDrawRange>& ranges) {
    vertices.clear();
    ranges.clear();
    if (world == nullptr) return;

    Frustum cameraFrustum;
    cameraFrustum.calculateFrustum(viewProjection);

    for (int64_t chunkX = playerChunkX - renderDistance; chunkX <= playerChunkX + renderDistance; ++chunkX) {
        for (int64_t chunkZ = playerChunkZ - renderDistance; chunkZ <= playerChunkZ + renderDistance; ++chunkZ) {
            for (int chunkY = -1; chunkY < 6; ++chunkY) {
                const float offsetX = static_cast<float>(chunkX * 16);
                const float offsetY = static_cast<float>(chunkY * 16);
                const float offsetZ = static_cast<float>(chunkZ * 16);
                if (!cameraFrustum.isSphereInFrustum(offsetX + 8.0f, offsetY + 8.0f, offsetZ + 8.0f, 13.85f)) {
                    continue;
                }

                Chunk* chunk = world->getChunkSafe(chunkX, chunkY, chunkZ);
                if (chunk == nullptr || chunk->getIsAllAir()) continue;
                if (chunk->isDirty()) chunk->buildMesh(world);

                const std::vector<Vertex>& mesh = chunk->getMesh();
                if (mesh.empty()) continue;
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
                    offsetX,
                    offsetY,
                    offsetZ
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
        }
    }
}
