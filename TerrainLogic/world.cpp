#include <cstdint>

#include "chunk.hpp"
#include "world.hpp"

World::~World()
{
    for (auto& pair : chunks)
    {
        delete pair.second;
    }
    chunks.clear();
}

Chunk* World::getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ)
{
    ChunkPos pos{chunkX, chunkY, chunkZ};
    auto it = chunks.find(pos);
    if (it != chunks.end())
    {
        return it->second;
    }

    Chunk* newChunk = new Chunk(chunkX, chunkY, chunkZ);
    chunks[pos] = newChunk;

    return newChunk;
}

void World::setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, Chunk* newchunk)
{
    {
        std::lock_guard<std::mutex> lock(chunkMutex);
        ChunkPos pos{ chunkX, chunkY, chunkZ };
        auto it = chunks.find(pos);

        if (it != chunks.end())
        {
            delete it->second;
            it->second = newchunk;
        }
        else
        {
            chunks[pos] = newchunk;
        }
    }
    Chunk* nx1 = getChunkSafe(chunkX + 1, chunkY, chunkZ); if (nx1) nx1->setDirty(true);
    Chunk* nx2 = getChunkSafe(chunkX - 1, chunkY, chunkZ); if (nx2) nx2->setDirty(true);
    Chunk* ny1 = getChunkSafe(chunkX, chunkY + 1, chunkZ); if (ny1) ny1->setDirty(true);
    Chunk* ny2 = getChunkSafe(chunkX, chunkY - 1, chunkZ); if (ny2) ny2->setDirty(true);
    Chunk* nz1 = getChunkSafe(chunkX, chunkY, chunkZ + 1); if (nz1) nz1->setDirty(true);
    Chunk* nz2 = getChunkSafe(chunkX, chunkY, chunkZ - 1); if (nz2) nz2->setDirty(true);
}

uint8_t World::getBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ)
{
    Chunk* chunk = getChunk(globalX >> 4, globalY >> 4, globalZ >> 4);
    if (chunk == nullptr)
    {
        return 0;
    }

    return chunk->getBlockId(static_cast<uint8_t>(globalX & 15), static_cast<uint8_t>(globalY & 15),
                             static_cast<uint8_t>(globalZ & 15));
}

void World::setBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ, uint8_t newBlockId)
{
    Chunk* chunk = getChunk(globalX >> 4, globalY >> 4, globalZ >> 4);
    if (chunk == nullptr)
{
        return;
    }

    chunk->setBlock(static_cast<uint8_t>(globalX & 15), static_cast<uint8_t>(globalY & 15),
                    static_cast<uint8_t>(globalZ & 15), newBlockId);
}

bool World::hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    ChunkPos pos{chunkX, chunkY, chunkZ};
    return chunks.find(pos) != chunks.end();
}

Chunk* World::getChunkSafe(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    ChunkPos pos{ chunkX, chunkY, chunkZ };
    auto it = chunks.find(pos);
    if (it != chunks.end()) {
        return it->second;
    }
    return nullptr;
}
