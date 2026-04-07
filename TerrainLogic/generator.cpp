#include "generator.hpp"
#include "chunk.hpp"
#include "world.hpp"
#include <cstdint>

void TerrainGenerator::generateFlatWorld(World* world, int64_t playerChunkX, int64_t playerChunkZ, int renderDistance) {
    for (int64_t cx = playerChunkX - renderDistance; cx <= playerChunkX + renderDistance; ++cx) {
        for (int64_t cz = playerChunkZ - renderDistance; cz <= playerChunkZ + renderDistance; ++cz) {
            for (int cy = -1; cy < 3; ++cy) {
                if (world->hasChunk(cx, cy, cz))
                    continue;
                Chunk* newChunk = new Chunk(cx, cy, cz);
                for (int x = 0; x < 16; ++x) {
                    for (int z = 0; z < 16; ++z) {
                        newChunk->setBlock(x, 3, z, 2);
                        newChunk->setBlock(x, 2, z, 1);
                        newChunk->setBlock(x, 1, z, 3);
                        newChunk->setBlock(x, 0, z, 3);
                    }
                }
                world->setChunk(cx, cy, cz, newChunk);
            }
        }
    }
}