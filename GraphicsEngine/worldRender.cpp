#include "worldRender.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <unordered_set>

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
    WorldMeshCache& cache,
    World* world,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    int renderDistance,
    const Matrix4& viewProjection,
    WorldRenderStats& stats,
    const std::unordered_map<ChunkPos, bool, ChunkPosHash>& occlusionResults) {
    cache.visibleRanges.clear();
    cache.visibleSections.clear();
    stats = {};
    if (world == nullptr) {
        if (cache.world != nullptr) {
            cache.sections.clear();
            cache.scratchSections.clear();
            cache.vertices.clear();
            cache.indices.clear();
            cache.lodSelections.clear();
            cache.loadedChunks.clear();
            cache.world = nullptr;
            ++cache.geometryGeneration;
        }
        return;
    }
    world->rethrowWorkerError();
    if (cache.world != world) {
        cache.sections.clear();
        cache.scratchSections.clear();
        cache.vertices.clear();
        cache.indices.clear();
        cache.lodSelections.clear();
        cache.world = world;
        ++cache.geometryGeneration;
    }

    const int64_t retainedRadius = static_cast<int64_t>(std::max(0, renderDistance)) + 2;
    for (auto selection = cache.lodSelections.begin(); selection != cache.lodSelections.end();) {
        const int64_t dx = selection->first.x - playerChunkX;
        const int64_t dz = selection->first.z - playerChunkZ;
        if (std::llabs(dx) > retainedRadius || std::llabs(dz) > retainedRadius) {
            selection = cache.lodSelections.erase(selection);
        } else {
            ++selection;
        }
    }

    Frustum cameraFrustum;
    cameraFrustum.calculateFrustum(viewProjection);

    world->getLoadedChunks(playerChunkX, playerChunkZ, renderDistance, cache.loadedChunks);
    stats.readyChunks = world->getReadyChunkCount();
    stats.totalRamChunks = world->getLoadedColumnCount();
    cache.sections.reserve(cache.loadedChunks.size());
    cache.scratchSections.reserve(cache.loadedChunks.size());
    cache.visibleSections.reserve(cache.loadedChunks.size());
    cache.visibleRanges.reserve(cache.loadedChunks.size());
    cache.scratchSections.clear();

    constexpr size_t maxMeshRequestsPerFrame = 6;
    size_t meshRequestsThisFrame = 0;
    for (const auto& loaded : cache.loadedChunks) {
        const ChunkPos chunkPosition = loaded.first;
        const std::shared_ptr<Chunk>& chunk = loaded.second;
        if (chunk->getIsAllAir()) continue;
        const ChunkBounds bounds = chunk->getOccupiedBounds();
        if (bounds.empty) continue;
        const float offsetX = static_cast<float>(chunkPosition.x * 16);
        const float offsetY = static_cast<float>(chunkPosition.y * 16);
        const float offsetZ = static_cast<float>(chunkPosition.z * 16);
        const bool inFrustum = cameraFrustum.isAabbInFrustum(
            offsetX + bounds.minX, offsetY + bounds.minY, offsetZ + bounds.minZ,
            offsetX + bounds.maxX + 1.0f, offsetY + bounds.maxY + 1.0f,
            offsetZ + bounds.maxZ + 1.0f);
        const int64_t dx = chunkPosition.x - playerChunkX;
        const int64_t dz = chunkPosition.z - playerChunkZ;
        const int64_t distanceSquared = dx * dx + dz * dz;
        const int64_t ringDistance = std::max(std::llabs(dx), std::llabs(dz));
        const auto lodSelection = cache.lodSelections.find(chunkPosition);
        int targetLod = ringDistance <= 3 ? 0 : (ringDistance <= 7 ? 1 : 2);
        if (lodSelection != cache.lodSelections.end()) {
            targetLod = lodSelection->second;
            if (targetLod == 0 && ringDistance >= 5) targetLod = ringDistance >= 9 ? 2 : 1;
            else if (targetLod == 1 && ringDistance <= 2) targetLod = 0;
            else if (targetLod == 1 && ringDistance >= 9) targetLod = 2;
            else if (targetLod == 2 && ringDistance <= 6) targetLod = ringDistance <= 2 ? 0 : 1;
        }
        cache.lodSelections[chunkPosition] = targetLod;
        chunk->cancelOtherMeshBuilds(targetLod);
        if (inFrustum && meshRequestsThisFrame < maxMeshRequestsPerFrame &&
            world->requestMeshBuild(chunk, targetLod, distanceSquared)) {
            ++meshRequestsThisFrame;
        }

        std::shared_ptr<const std::vector<Vertex>> mesh = chunk->getMesh(targetLod);
        int meshLod = targetLod;
        if (mesh == nullptr) {
            constexpr int fallbackLods[3][2] = { { -1, -1 }, { 2, -1 }, { 1, -1 } };
            for (int fallback : fallbackLods[targetLod]) {
                if (fallback < 0) continue;
                mesh = chunk->getMesh(fallback);
                if (mesh != nullptr) {
                    meshLod = fallback;
                    break;
                }
            }
        }
        if (mesh == nullptr || mesh->empty()) continue;
        const auto occlusion = occlusionResults.find(chunkPosition);
        const bool isOccluded = occlusion != occlusionResults.end() && occlusion->second;
        const float centerX = offsetX + 8.0f;
        const float centerY = offsetY + 8.0f;
        const float centerZ = offsetZ + 8.0f;
        const float viewDepth =
            viewProjection.at(3, 0) * centerX +
            viewProjection.at(3, 1) * centerY +
            viewProjection.at(3, 2) * centerZ +
            viewProjection.at(3, 3);
        cache.scratchSections.push_back({
            chunkPosition,
            chunk,
            std::move(mesh),
            meshLod,
            {},
            viewDepth,
            inFrustum,
            isOccluded
        });
    }

    const auto sameGeometry = [](const CachedChunkMesh& left, const CachedChunkMesh& right) {
        return left.position == right.position && left.mesh == right.mesh && left.lod == right.lod;
    };
    const bool geometryChanged = cache.sections.size() != cache.scratchSections.size() ||
        !std::equal(
            cache.sections.begin(),
            cache.sections.end(),
            cache.scratchSections.begin(),
            cache.scratchSections.end(),
            sameGeometry);
    if (geometryChanged) {
        cache.sections.swap(cache.scratchSections);
        cache.vertices.clear();
        cache.indices.clear();
        size_t totalVertices = 0;
        size_t totalIndices = 0;
        for (const CachedChunkMesh& section : cache.sections) {
            const size_t vertexCount = section.mesh->size();
            if (vertexCount % 4 != 0) {
                throw std::logic_error("Chunk mesh contains a partial quad.");
            }
            const size_t indexCount = vertexCount / 4 * 6;
            const size_t maxVertexCount = std::numeric_limits<uint32_t>::max();
            if (vertexCount > maxVertexCount - totalVertices ||
                indexCount > maxVertexCount - totalIndices) {
                throw std::length_error("Visible world mesh exceeds Vulkan's vertex index range.");
            }
            totalVertices += vertexCount;
            totalIndices += indexCount;
        }
        cache.vertices.reserve(totalVertices);
        cache.indices.reserve(totalIndices);
        for (CachedChunkMesh& section : cache.sections) {
            const std::vector<Vertex>& mesh = *section.mesh;
            const size_t indexCount = mesh.size() / 4 * 6;
            section.drawRange = {
                static_cast<uint32_t>(cache.indices.size()),
                static_cast<uint32_t>(indexCount),
                static_cast<float>(section.position.x * 16),
                static_cast<float>(section.position.y * 16),
                static_cast<float>(section.position.z * 16),
                section.position.x,
                section.position.y,
                section.position.z,
                section.lod
            };
            const uint32_t firstVertex = static_cast<uint32_t>(cache.vertices.size());
            cache.vertices.insert(cache.vertices.end(), mesh.begin(), mesh.end());
            for (size_t face = 0; face < mesh.size(); face += 4) {
                const uint32_t baseVertex = firstVertex + static_cast<uint32_t>(face);
                cache.indices.insert(cache.indices.end(), {
                    baseVertex, baseVertex + 1, baseVertex + 2,
                    baseVertex + 2, baseVertex + 3, baseVertex
                });
            }
        }
        ++cache.geometryGeneration;
    } else {
        for (size_t index = 0; index < cache.sections.size(); ++index) {
            cache.sections[index].viewDepth = cache.scratchSections[index].viewDepth;
            cache.sections[index].inFrustum = cache.scratchSections[index].inFrustum;
            cache.sections[index].occluded = cache.scratchSections[index].occluded;
        }
        cache.scratchSections.clear();
    }

    struct ColumnPosition {
        int64_t x;
        int64_t z;
        bool operator==(const ColumnPosition&) const = default;
    };
    struct ColumnPositionHash {
        size_t operator()(const ColumnPosition& position) const {
            return std::hash<int64_t>{}(position.x) ^
                (std::hash<int64_t>{}(position.z) << 1);
        }
    };
    std::unordered_set<ColumnPosition, ColumnPositionHash> drawnColumns;
    for (const CachedChunkMesh& section : cache.sections) {
        if (section.chunk->getPipelineState() != ChunkPipelineState::ReadyToRender) continue;
        if (!section.inFrustum) continue;
        ++stats.frustumSections;
        if (section.occluded) continue;
        cache.visibleSections.emplace_back(section.drawRange, section.viewDepth);
        drawnColumns.insert({ section.position.x, section.position.z });
        stats.renderedVertices += section.mesh->size();
        if (section.lod == 0) ++stats.lod0Sections;
        else if (section.lod == 1) ++stats.lod1Sections;
        else ++stats.lod2Sections;
    }

    std::sort(cache.visibleSections.begin(), cache.visibleSections.end(), [](const auto& left, const auto& right) {
        return left.second < right.second;
    });
    for (const auto& visible : cache.visibleSections) cache.visibleRanges.push_back(visible.first);
    stats.drawnSections = drawnColumns.size();
    stats.drawCalls = cache.visibleRanges.size();
}
