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
};

void collectWorldMeshes(
    World* world,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    int renderDistance,
    const Matrix4& viewProjection,
    std::vector<Vertex>& vertices,
    std::vector<ChunkDrawRange>& ranges);

struct BlockColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

BlockColor getBlockColor(uint8_t blockId);