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

    ChunkPos pos{chunkX, chunkY, chunkZ};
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
