#pragma once

#include <cstdint>
#include <condition_variable>
#include <deque>
#include <exception>
#include <memory>
#include <optional>
#include <thread>
#include <unordered_map>
#include <mutex>

#include "chunk.hpp"

class Chunk;

struct ChunkPos {
    int64_t x, y, z;

    bool operator==(const ChunkPos&) const = default;
};

struct ChunkPosHash {
    std::size_t operator()(const ChunkPos& pos) const {
        return std::hash<int64_t>{}(pos.x) ^ (std::hash<int64_t>{}(pos.y) << 1) ^ (std::hash<int64_t>{}(pos.z) << 2);
    }
};

class World {
    private:
        std::unordered_map<ChunkPos, std::shared_ptr<Chunk>, ChunkPosHash> chunks;
        mutable std::mutex chunkMutex;
        std::mutex meshJobsMutex;
        std::condition_variable meshJobsReady;
        std::deque<std::pair<std::shared_ptr<Chunk>, int>> meshJobs;
        std::exception_ptr meshWorkerError;
        bool stopMeshWorker = false;
        std::thread meshWorker;

        void runMeshWorker();

    public:
        World();
        ~World();

        std::shared_ptr<Chunk> getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ);
        std::shared_ptr<Chunk> getChunkShared(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;
        void setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, std::shared_ptr<Chunk> newChunk);
        void unloadChunksOutsideRadius(int64_t centerX, int64_t centerZ, int radius);
        size_t getChunkCount() const;
        bool requestMeshBuild(const std::shared_ptr<Chunk>& chunk, int lod);
        void rethrowMeshWorkerError();

        uint8_t getBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ) const;
        bool isBlockSolidAt(int64_t globalX, int64_t globalY, int64_t globalZ) const;
        std::optional<int64_t> getHighestBlockY(
            int64_t globalX, int64_t globalZ, int64_t minimumY, int64_t maximumY) const;
        void setBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ, uint8_t newBlockId);
        bool hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;
        void buildMesh(World* world);
};