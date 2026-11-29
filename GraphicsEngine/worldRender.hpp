#pragma once
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <utility>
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
    int lod;
};

struct WorldRenderStats {
    size_t drawnSections = 0;
    size_t frustumSections = 0;
    size_t drawCalls = 0;
    size_t renderedVertices = 0;
    size_t lod0Sections = 0;
    size_t lod1Sections = 0;
    size_t lod2Sections = 0;
    size_t readyChunks = 0;
    size_t totalRamChunks = 0;
};

struct CachedChunkMesh {
    ChunkPos position;
    std::shared_ptr<Chunk> chunk;
    std::shared_ptr<const std::vector<Vertex>> mesh;
    int lod = 0;
    ChunkDrawRange drawRange{};
    float viewDepth = 0.0f;
    bool inFrustum = false;
    bool occluded = false;
};

struct WorldMeshCache {
    World* world = nullptr;
    std::vector<CachedChunkMesh> sections;
    std::vector<CachedChunkMesh> scratchSections;
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<ChunkDrawRange> visibleRanges;
    std::vector<std::pair<ChunkDrawRange, float>> visibleSections;
    std::vector<std::pair<ChunkPos, std::shared_ptr<Chunk>>> loadedChunks;
    std::unordered_map<ChunkPos, int, ChunkPosHash> lodSelections;
    uint64_t geometryGeneration = 0;
};

void collectWorldMeshes(
    WorldMeshCache& cache,
    World* world,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    int renderDistance,
    const Matrix4& viewProjection,
    WorldRenderStats& stats,
    const std::unordered_map<ChunkPos, bool, ChunkPosHash>& occlusionResults);

struct BlockColor {
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

BlockColor getBlockColor(uint8_t blockId);