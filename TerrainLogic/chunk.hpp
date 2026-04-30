#pragma once

#include <cstdint>
#include <vector>
#include <string>

struct Vertex {
    float x, y, z;
    uint8_t r, g, b;
};

class World;

class Chunk {
    private:
        uint8_t* blocksArray = nullptr;
        uint8_t nonAirBlockCount;
        int64_t chunkX, chunkY, chunkZ;
        bool isAllAir;

        std::vector<Vertex> mesh;
        bool dirty = true;

    public:
        Chunk(int64_t x, int64_t y, int64_t z);
        Chunk(int64_t x, int64_t y, int64_t z, uint8_t noAirBlocksCount, uint8_t blocksIn[4096]);
            ~Chunk();
        void saveToFile(const std::string& saveFolder);
        bool loadFromFile(const std::string& saveFolder);
        
        bool getIsAllAir() const {
            return isAllAir;
        }

        uint8_t getBlock(uint16_t blockCoordinates);
        void setBlock(uint8_t localx, uint8_t localy, uint8_t localz, uint8_t newBlockId);

        uint8_t getBlockId(uint8_t localx, uint8_t localy, uint8_t localz);

        void buildMesh(World* world);

        const std::vector<Vertex>& getMesh() const {
            return mesh;
        }

        bool isDirty() const {
            return dirty;
        }

        void setDirty(bool value) {
            dirty = value;
        }
};

