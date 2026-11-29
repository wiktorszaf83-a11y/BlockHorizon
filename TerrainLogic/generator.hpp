#pragma once
#include <cstdint>

class World;

class TerrainGenerator {
    public:
        static void generateFlatWorld(World* world, int64_t playerChunkX, int64_t playerChunkZ, int renderDistance, int64_t seed);
        
        
};
