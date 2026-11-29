#pragma once
#include <cstdint>
#include <filesystem>
#include <utility>

class World;

class TerrainGenerator {
    public:
        static std::pair<int64_t, int64_t> findSafeSpawnColumn(
            int64_t seed, int64_t originX, int64_t originZ);

        static void generateFlatWorld(
            World* world,
            int64_t playerChunkX,
            int64_t playerChunkZ,
            int renderDistance,
            int64_t seed,
            const std::filesystem::path& chunkSaveDirectory);
        
        
};
