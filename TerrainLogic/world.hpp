#pragma once

#include <cstdint>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <queue>
#include <shared_mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <mutex>
#include <utility>
#include <vector>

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

struct WorldSaveMetadata {
    std::string name;
    int64_t seed = 0;
    float playerX = 0.0f;
    float playerY = 0.0f;
    float playerZ = 0.0f;
    float cameraYaw = 0.0f;
    float cameraPitch = 0.0f;
    std::string timestamp;
};

class World {
    public:
        enum class WorkerJobType { ChunkGeneration, ChunkLODMeshing, PhysicsStep, EntityUpdate };

    private:
        std::unordered_map<ChunkPos, std::shared_ptr<Chunk>, ChunkPosHash> chunks;
        mutable std::shared_mutex chunkMutex;
        std::atomic<uint64_t> visibilityRevision{ 1 };

        struct WorkerTask {
            WorkerJobType type;
            int64_t distanceSquared;
            uint64_t sequence;
            std::shared_ptr<std::atomic_bool> cancellation;
            std::function<void()> execute;
        };
        struct WorkerTaskPriority {
            bool operator()(const WorkerTask& left, const WorkerTask& right) const {
                if (left.distanceSquared != right.distanceSquared) {
                    return left.distanceSquared > right.distanceSquared;
                }
                return left.sequence > right.sequence;
            }
        };
        std::mutex workerJobsMutex;
        std::condition_variable_any workerJobsReady;
        std::priority_queue<WorkerTask, std::vector<WorkerTask>, WorkerTaskPriority> workerJobs;
        std::vector<std::jthread> workers;
        uint64_t nextWorkerSequence = 0;
        bool stopWorkers = false;
        std::exception_ptr workerError;

        struct GeneratedChunk {
            ChunkPos position;
            std::shared_ptr<Chunk> chunk;
            std::shared_ptr<std::atomic_bool> cancellation;
        };
        std::mutex generationMutex;
        std::unordered_map<ChunkPos, std::shared_ptr<std::atomic_bool>, ChunkPosHash> generationTokens;
        std::deque<GeneratedChunk> completedChunks;
        std::mutex completedMeshesMutex;
        std::deque<std::pair<std::weak_ptr<Chunk>, int>> completedMeshes;

        void enqueueWorkerTask(
            WorkerJobType type,
            int64_t distanceSquared,
            std::shared_ptr<std::atomic_bool> cancellation,
            std::function<void()> execute);
        void runWorker(std::stop_token stopToken);
        void notifyChunkDataReady(int64_t chunkX, int64_t chunkY, int64_t chunkZ);

    public:
        World();
        ~World();

        std::shared_ptr<Chunk> getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ);
        std::shared_ptr<Chunk> getChunkShared(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;
        void getLoadedChunks(
            int64_t centerX,
            int64_t centerZ,
            int radius,
            std::vector<std::pair<ChunkPos, std::shared_ptr<Chunk>>>& result) const;
        void setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, std::shared_ptr<Chunk> newChunk);
        void unloadChunksOutsideRadius(
            int64_t centerX,
            int64_t centerZ,
            int radius,
            const std::filesystem::path& chunkSaveDirectory);
        size_t getChunkCount() const;
        size_t getLoadedColumnCount() const;
        size_t getReadyChunkCount() const;
        uint64_t getVisibilityRevision() const;
        bool requestChunkGeneration(
            int64_t chunkX,
            int64_t chunkY,
            int64_t chunkZ,
            int64_t seed,
            const std::filesystem::path& chunkSaveDirectory,
            int64_t distanceSquared);
        size_t commitCompletedChunks(size_t maximumPerFrame);
        bool requestMeshBuild(const std::shared_ptr<Chunk>& chunk, int lod, int64_t distanceSquared);
        size_t drainCompletedMeshBuilds(size_t maximumPerFrame);
        void rethrowWorkerError();
        void save(const std::filesystem::path& directory, const WorldSaveMetadata& metadata) const;
        static WorldSaveMetadata loadMetadata(const std::filesystem::path& directory);

        uint8_t getBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ) const;
        bool isBlockSolidAt(int64_t globalX, int64_t globalY, int64_t globalZ) const;
        std::optional<int64_t> getHighestBlockY(
            int64_t globalX, int64_t globalZ, int64_t minimumY, int64_t maximumY) const;
        void setBlockWorldId(int64_t globalX, int64_t globalY, int64_t globalZ, uint8_t newBlockId);
        bool hasChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const;
};