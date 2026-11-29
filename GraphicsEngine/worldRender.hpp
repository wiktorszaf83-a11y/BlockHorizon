#pragma once
#include <cstdint>
#include <vector>

#include "chunk.hpp"
#include "frustum.hpp"

class World;

struct ChunkDrawRange {
    uint32_t firstVertex;
    uint32_t vertexCount;
    float offsetX;
    float offsetY;
    float offsetZ;
    int64_t chunkX;
    int64_t chunkY;
    int64_t chunkZ;
};

struct WorldRenderStats {
    size_t visibleChunks = 0;
    size_t totalChunks = 0;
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
    std::vector<ChunkDrawRange>& ranges,
    WorldRenderStats& stats);

struct BlockColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

BlockColor getBlockColor(uint8_t blockId);