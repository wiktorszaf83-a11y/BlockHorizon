#include <cstdint>
#include <utility>

#include "chunk.hpp"
#include "world.hpp"

World::World() : meshWorker(&World::runMeshWorker, this) {}

World::~World()
{
    std::deque<std::pair<std::shared_ptr<Chunk>, int>> abandonedJobs;
    {
        std::lock_guard<std::mutex> lock(meshJobsMutex);
        stopMeshWorker = true;
        abandonedJobs.swap(meshJobs);
    }
    for (const auto& job : abandonedJobs) job.first->cancelMeshBuild(job.second);
    meshJobsReady.notify_all();
    if (meshWorker.joinable()) meshWorker.join();

    std::lock_guard<std::mutex> lock(chunkMutex);
    chunks.clear();
}

std::shared_ptr<Chunk> World::getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ)
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    ChunkPos pos{chunkX, chunkY, chunkZ};
    auto it = chunks.find(pos);
    if (it != chunks.end())
    {
        return it->second;
    }

    auto newChunk = std::make_shared<Chunk>(chunkX, chunkY, chunkZ);
    chunks[pos] = newChunk;
    return newChunk;
}

std::shared_ptr<Chunk> World::getChunkShared(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    const auto it = chunks.find(ChunkPos{ chunkX, chunkY, chunkZ });
    return it == chunks.end() ? nullptr : it->second;
}

void World::setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, std::shared_ptr<Chunk> newChunk)
{
    bool inserted = false;
    {
        std::lock_guard<std::mutex> lock(chunkMutex);
        ChunkPos pos{ chunkX, chunkY, chunkZ };
        inserted = chunks.emplace(pos, std::move(newChunk)).second;
    }
    if (!inserted) return;
    auto nx1 = getChunkShared(chunkX + 1, chunkY, chunkZ); if (nx1) nx1->setDirty(true);
    auto nx2 = getChunkShared(chunkX - 1, chunkY, chunkZ); if (nx2) nx2->setDirty(true);
    auto ny1 = getChunkShared(chunkX, chunkY + 1, chunkZ); if (ny1) ny1->setDirty(true);
    auto ny2 = getChunkShared(chunkX, chunkY - 1, chunkZ); if (ny2) ny2->setDirty(true);
    auto nz1 = getChunkShared(chunkX, chunkY, chunkZ + 1); if (nz1) nz1->setDirty(true);
    auto nz2 = getChunkShared(chunkX, chunkY, chunkZ - 1); if (nz2) nz2->setDirty(true);
}

void World::unloadChunksOutsideRadius(int64_t centerX, int64_t centerZ, int radius)
{
    const int64_t radiusSquared = static_cast<int64_t>(radius) * radius;
    std::lock_guard<std::mutex> lock(chunkMutex);
    for (auto it = chunks.begin(); it != chunks.end();) {
        const int64_t dx = it->first.x - centerX;
        const int64_t dz = it->first.z - centerZ;
        if (dx * dx + dz * dz <= radiusSquared) {
            ++it;
            continue;
        }

        constexpr int64_t neighborOffsets[6][3]{
            { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 },
            { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }
        };
        for (const auto& offset : neighborOffsets) {
            const auto neighbor = chunks.find(ChunkPos{
                it->first.x + offset[0], it->first.y + offset[1], it->first.z + offset[2] });
            if (neighbor != chunks.end()) neighbor->second->setDirty(true);
        }
        it = chunks.erase(it);
    }
}

size_t World::getChunkCount() const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    return chunks.size();
}

bool World::requestMeshBuild(const std::shared_ptr<Chunk>& chunk, int lod)
{
    if (chunk == nullptr) return false;
    if (!chunk->tryBeginMeshBuild(lod)) return false;
    try {
        {
            std::lock_guard<std::mutex> lock(meshJobsMutex);
            if (stopMeshWorker) {
                chunk->cancelMeshBuild(lod);
                return false;
            }
            meshJobs.emplace_back(chunk, lod);
        }
        meshJobsReady.notify_one();
        return true;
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
        std::pair<std::shared_ptr<Chunk>, int> job;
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

uint8_t World::getBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ) const
{
    auto chunk = getChunkShared(globalX >> 4, globalY >> 4, globalZ >> 4);
    if (chunk == nullptr) return 0;

    return chunk->getBlockId(static_cast<uint8_t>(globalX & 15), static_cast<uint8_t>(globalY & 15),
                             static_cast<uint8_t>(globalZ & 15));
}

bool World::isBlockSolidAt(int64_t globalX, int64_t globalY, int64_t globalZ) const
{
    const uint8_t blockId = getBlockWorldId(globalX, globalY, globalZ);
    switch (blockId) {
    case 0:  // Air
    case 5:  // Air block
    case 10: // Water
    case 11: // Lava
    case 25: // Flower
    case 26: // Tall grass
        return false;
    default:
        return true;
    }
}

std::optional<int64_t> World::getHighestBlockY(
    int64_t globalX, int64_t globalZ, int64_t minimumY, int64_t maximumY) const
{
    for (int64_t y = maximumY; y >= minimumY; --y) {
        const uint8_t blockId = getBlockWorldId(globalX, y, globalZ);
        if (blockId != 0 && blockId != 5) return y;
    }
    return std::nullopt;
}

void World::setBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ, uint8_t newBlockId)
{
    auto chunk = getChunk(globalX >> 4, globalY >> 4, globalZ >> 4);

    chunk->setBlock(static_cast<uint8_t>(globalX & 15), static_cast<uint8_t>(globalY & 15),
                    static_cast<uint8_t>(globalZ & 15), newBlockId);
    chunk->setDirty(true);
    if ((globalX & 15) == 0) {
        auto neighbor = getChunkShared((globalX >> 4) - 1, globalY >> 4, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalX & 15) == 15) {
        auto neighbor = getChunkShared((globalX >> 4) + 1, globalY >> 4, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
    if ((globalY & 15) == 0) {
        auto neighbor = getChunkShared(globalX >> 4, (globalY >> 4) - 1, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalY & 15) == 15) {
        auto neighbor = getChunkShared(globalX >> 4, (globalY >> 4) + 1, globalZ >> 4);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
    if ((globalZ & 15) == 0) {
        auto neighbor = getChunkShared(globalX >> 4, globalY >> 4, (globalZ >> 4) - 1);
        if (neighbor != nullptr) neighbor->setDirty(true);
    } else if ((globalZ & 15) == 15) {
        auto neighbor = getChunkShared(globalX >> 4, globalY >> 4, (globalZ >> 4) + 1);
        if (neighbor != nullptr) neighbor->setDirty(true);
    }
}

bool World::hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    std::lock_guard<std::mutex> lock(chunkMutex);
    ChunkPos pos{chunkX, chunkY, chunkZ};
    return chunks.find(pos) != chunks.end();
}
