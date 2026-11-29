#pragma once
#include <cstdint>
#include <atomic>
#include <filesystem>
#include <memory>
#include <utility>

class World;
class Chunk;

class TerrainGenerator {
    public:
        static std::pair<int64_t, int64_t> findSafeSpawnColumn(
            int64_t seed, int64_t originX, int64_t originZ);

        static bool generateChunkData(
            Chunk& chunk,
            int64_t chunkX,
            int64_t chunkY,
            int64_t chunkZ,
            int64_t seed,
            const std::shared_ptr<std::atomic_bool>& cancellation);

        static void generateFlatWorld(
            World* world,
            int64_t playerChunkX,
            int64_t playerChunkZ,
            int renderDistance,
            int64_t seed,
            const std::filesystem::path& chunkSaveDirectory);
        
        
};
