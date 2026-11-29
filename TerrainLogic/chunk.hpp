#pragma once

#include <cstdint>
#include <array>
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

class World;

class Chunk {
    private:
        uint8_t* blocksArray = nullptr;
        uint16_t nonAirBlockCount;
        int64_t chunkX, chunkY, chunkZ;
        bool isAllAir;
        mutable std::shared_mutex blocksMutex;

        std::array<std::shared_ptr<const std::vector<Vertex>>, 3> meshes{};
        std::array<uint64_t, 3> meshRevisions{};
        std::array<bool, 3> meshBuildsInProgress{};
        uint64_t revision = 1;
        mutable std::mutex meshMutex;

    public:
        Chunk(int64_t x, int64_t y, int64_t z);
        Chunk(int64_t x, int64_t y, int64_t z, uint16_t noAirBlocksCount, uint8_t blocksIn[4096]);
            ~Chunk();
        void saveToFile(const std::filesystem::path& saveFolder) const;
        bool loadFromFile(const std::filesystem::path& saveFolder);
        
        bool getIsAllAir() const;

        uint8_t getBlock(uint16_t blockCoordinates) const;
        void setBlock(uint8_t localx, uint8_t localy, uint8_t localz, uint8_t newBlockId);

        uint8_t getBlockId(uint8_t localx, uint8_t localy, uint8_t localz) const;

        bool tryBeginMeshBuild(int lod);
        void cancelMeshBuild(int lod);
        void buildMesh(World* world, int lod);

        std::shared_ptr<const std::vector<Vertex>> getMesh(int lod) const;

        void setDirty(bool value) {
            if (value) {
                std::lock_guard<std::mutex> lock(meshMutex);
                ++revision;
            }
        }
};

