#pragma once

#include <cstdint>
#include <condition_variable>
#include <deque>
#include <exception>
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
        std::unordered_map<ChunkPos, Chunk*, ChunkPosHash> chunks;
        mutable std::mutex chunkMutex;
        std::mutex meshJobsMutex;
        std::condition_variable meshJobsReady;
        std::deque<std::pair<Chunk*, int>> meshJobs;
        std::exception_ptr meshWorkerError;
        bool stopMeshWorker = false;
        std::thread meshWorker;

        void runMeshWorker();

    public:
        World();
        ~World();

        Chunk* getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ);
        void setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, Chunk* newchunk);
        size_t getChunkCount() const;
        void requestMeshBuild(Chunk* chunk, int lod);
        void rethrowMeshWorkerError();

        uint8_t getBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ);
        void setBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ, uint8_t newBlockId);
        bool hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;
        Chunk* getChunkSafe(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;

        void buildMesh(World* world);
};