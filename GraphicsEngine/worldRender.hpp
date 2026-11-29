#pragma once
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "chunk.hpp"
#include "frustum.hpp"
#include "world.hpp"

struct ChunkDrawRange {
    uint32_t firstIndex;
    uint32_t indexCount;
    float offsetX;
    float offsetY;
    float offsetZ;
    int64_t chunkX;
    int64_t chunkY;
    int64_t chunkZ;
};

struct WorldRenderStats {
    size_t drawnSections = 0;
    size_t frustumSections = 0;
    size_t totalLoaded = 0;
    size_t drawCalls = 0;
    size_t renderedVertices = 0;
};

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
    const std::unordered_map<ChunkPos, bool, ChunkPosHash>& occlusionResults);

struct BlockColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

BlockColor getBlockColor(uint8_t blockId);