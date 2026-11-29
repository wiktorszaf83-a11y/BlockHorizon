#pragma once

#include <cstdint>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <vector>
#include <string>
#include <filesystem>

struct Vertex {
    float x, y, z;
    uint8_t r, g, b;
};

struct ChunkBounds {
    uint8_t minX = 0;
    uint8_t minY = 0;
    uint8_t minZ = 0;
    uint8_t maxX = 15;
    uint8_t maxY = 15;
    uint8_t maxZ = 15;
    bool empty = true;
};

enum class ChunkPipelineState : uint8_t {
    Unloaded,
    LoadingOrGenerating,
    VoxelDataReady,
    OptimizingMesh,
    ReadyToRender
};

class World;

class Chunk {
    private:
        uint8_t* blocksArray = nullptr;
        uint16_t nonAirBlockCount;
        int64_t chunkX, chunkY, chunkZ;
        bool isAllAir;
        ChunkBounds occupiedBounds;
        mutable std::shared_mutex blocksMutex;
        mutable std::array<std::vector<uint8_t>, 2> lodMaps;
        mutable std::mutex lodMapMutex;
        std::atomic<ChunkPipelineState> pipelineState{ ChunkPipelineState::Unloaded };

        std::array<std::shared_ptr<const std::vector<Vertex>>, 3> meshes{};
        std::array<std::shared_ptr<const std::vector<Vertex>>, 3> pendingMeshes{};
        std::array<uint64_t, 3> meshRevisions{};
        std::array<uint64_t, 3> pendingMeshRevisions{};
        std::array<bool, 3> meshBuildsInProgress{};
        std::array<std::shared_ptr<std::atomic_bool>, 3> meshBuildTokens{};
        uint64_t revision = 1;
        mutable std::mutex meshMutex;

    public:
        Chunk(int64_t x, int64_t y, int64_t z);
        Chunk(int64_t x, int64_t y, int64_t z, uint16_t noAirBlocksCount, uint8_t blocksIn[4096]);
            ~Chunk();
        void saveToFile(const std::filesystem::path& saveFolder) const;
        bool loadFromFile(const std::filesystem::path& saveFolder);
        void buildLodMaps() const;
        bool loadLodMaps(const std::filesystem::path& saveFolder);
        void saveLodMaps(const std::filesystem::path& saveFolder) const;
        bool hasLodMaps() const;
        ChunkPipelineState getPipelineState() const;
        void setPipelineState(ChunkPipelineState state);
        void markReadyToRender(int lod, const std::shared_ptr<const std::vector<Vertex>>& mesh);
        
        bool getIsAllAir() const;
        ChunkBounds getOccupiedBounds() const;
        int64_t getChunkX() const { return chunkX; }
        int64_t getChunkY() const { return chunkY; }
        int64_t getChunkZ() const { return chunkZ; }

        uint8_t getBlock(uint16_t blockCoordinates) const;
        void setBlock(uint8_t localx, uint8_t localy, uint8_t localz, uint8_t newBlockId);

        uint8_t getBlockId(uint8_t localx, uint8_t localy, uint8_t localz) const;

        std::shared_ptr<std::atomic_bool> tryBeginMeshBuild(int lod);
        void cancelMeshBuild(int lod, const std::shared_ptr<std::atomic_bool>& token = {});
        void cancelAllMeshBuilds();
        void cancelOtherMeshBuilds(int targetLod);
        bool buildMesh(
            World* world,
            int lod,
            const std::shared_ptr<std::atomic_bool>& cancellationToken);
        void commitMeshBuild(int lod);

        std::shared_ptr<const std::vector<Vertex>> getMesh(int lod) const;

        void setDirty(bool value) {
            if (value) {
                std::lock_guard<std::mutex> lock(meshMutex);
                ++revision;
                const ChunkPipelineState state = pipelineState.load(std::memory_order_acquire);
                if (state != ChunkPipelineState::Unloaded &&
                    state != ChunkPipelineState::LoadingOrGenerating) {
                    pipelineState.store(ChunkPipelineState::VoxelDataReady, std::memory_order_release);
                }
                {
                    std::lock_guard<std::mutex> lodLock(lodMapMutex);
                    lodMaps[0].clear();
                    lodMaps[1].clear();
                }
            }
        }
};

