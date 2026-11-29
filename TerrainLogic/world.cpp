#include <cstdint>
#include <utility>

#include "chunk.hpp"
#include "world.hpp"

World::World() : meshWorker(&World::runMeshWorker, this) {}

World::~World()
{
    std::deque<std::pair<Chunk*, int>> abandonedJobs;
    {
        std::lock_guard<std::mutex> lock(meshJobsMutex);
        stopMeshWorker = true;
        abandonedJobs.swap(meshJobs);
    }
    for (const auto& job : abandonedJobs) job.first->cancelMeshBuild(job.second);
    meshJobsReady.notify_all();
    if (meshWorker.joinable()) meshWorker.join();

    std::lock_guard<std::mutex> lock(chunkMutex);
    for (auto& pair : chunks)
    {
        delete pair.second;
    }
    chunks.clear();
}

Chunk* World::getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ)
{
    std::lock_guard<std::mutex> lock(chunkMutex);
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
    bool inserted = false;
    bool alreadyStored = false;
    {
        std::lock_guard<std::mutex> lock(chunkMutex);
        ChunkPos pos{ chunkX, chunkY, chunkZ };
        const auto result = chunks.emplace(pos, newchunk);
        inserted = result.second;
        alreadyStored = !inserted && result.first->second == newchunk;
    }
    if (!inserted) {
        if (!alreadyStored) delete newchunk;
        return;
    }
    Chunk* nx1 = getChunkSafe(chunkX + 1, chunkY, chunkZ); if (nx1) nx1->setDirty(true);
    Chunk* nx2 = getChunkSafe(chunkX - 1, chunkY, chunkZ); if (nx2) nx2->setDirty(true);
    Chunk* ny1 = getChunkSafe(chunkX, chunkY + 1, chunkZ); if (ny1) ny1->setDirty(true);
    Chunk* ny2 = getChunkSafe(chunkX, chunkY - 1, chunkZ); if (ny2) ny2->setDirty(true);
    Chunk* nz1 = getChunkSafe(chunkX, chunkY, chunkZ + 1); if (nz1) nz1->setDirty(true);
    Chunk* nz2 = getChunkSafe(chunkX, chunkY, chunkZ - 1); if (nz2) nz2->setDirty(true);
}

size_t World::getChunkCount() const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    return chunks.size();
}

void World::requestMeshBuild(Chunk* chunk, int lod)
{
    if (chunk == nullptr || !chunk->tryBeginMeshBuild(lod)) return;
    try {
        {
            std::lock_guard<std::mutex> lock(meshJobsMutex);
            if (stopMeshWorker) {
                chunk->cancelMeshBuild(lod);
                return;
            }
            meshJobs.emplace_back(chunk, lod);
        }
        meshJobsReady.notify_one();
    } catch (...) {
        chunk->cancelMeshBuild(lod);
        throw;
    }
}

void World::rethrowMeshWorkerError()
{
    std::exception_ptr error;
    {
        std::lock_guard<std::mutex> lock(meshJobsMutex);
        error = std::exchange(meshWorkerError, nullptr);
    }
    if (error != nullptr) std::rethrow_exception(error);
}

void World::runMeshWorker()
{
    for (;;) {
        std::pair<Chunk*, int> job;
        {
            std::unique_lock<std::mutex> lock(meshJobsMutex);
            meshJobsReady.wait(lock, [this] {
                return stopMeshWorker || !meshJobs.empty();
            });
            if (meshJobs.empty()) {
                if (stopMeshWorker) return;
                continue;
            }
            job = meshJobs.front();
            meshJobs.pop_front();
        }

        try {
            job.first->buildMesh(this, job.second);
        } catch (...) {
            std::lock_guard<std::mutex> lock(meshJobsMutex);
            if (meshWorkerError == nullptr) meshWorkerError = std::current_exception();
        }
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
    chunk->setDirty(true);
    if ((globalX & 15) == 0) {
        Chunk* neighbor = getChunkSafe((globalX >> 4) - 1, globalY >> 4, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalX & 15) == 15) {
        Chunk* neighbor = getChunkSafe((globalX >> 4) + 1, globalY >> 4, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
    if ((globalY & 15) == 0) {
        Chunk* neighbor = getChunkSafe(globalX >> 4, (globalY >> 4) - 1, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalY & 15) == 15) {
        Chunk* neighbor = getChunkSafe(globalX >> 4, (globalY >> 4) + 1, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
    if ((globalZ & 15) == 0) {
        Chunk* neighbor = getChunkSafe(globalX >> 4, globalY >> 4, (globalZ >> 4) - 1);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalZ & 15) == 15) {
        Chunk* neighbor = getChunkSafe(globalX >> 4, globalY >> 4, (globalZ >> 4) + 1);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
}

bool World::hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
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
