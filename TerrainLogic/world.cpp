#include <algorithm>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

#include "chunk.hpp"
#include "generator.hpp"
#include "world.hpp"

namespace {
constexpr char SaveMagic[] = "BHWORLD1";
constexpr uint32_t SaveVersion = 1;
constexpr uint32_t MaximumSaveStringLength = 4096;

template<typename T>
void writeValue(std::ofstream& output, const T& value, const std::filesystem::path& path)
{
    output.write(reinterpret_cast<const char*>(&value), sizeof(value));
    if (!output) throw std::runtime_error("Unable to write world save: " + path.string());
}

template<typename T>
void readValue(std::ifstream& input, T& value, const std::filesystem::path& path)
{
    input.read(reinterpret_cast<char*>(&value), sizeof(value));
    if (!input) throw std::runtime_error("World save is truncated: " + path.string());
}

void writeString(std::ofstream& output, const std::string& value, const std::filesystem::path& path)
{
    if (value.size() > MaximumSaveStringLength) {
        throw std::runtime_error("World save string is too long: " + path.string());
    }
    const uint32_t length = static_cast<uint32_t>(value.size());
    writeValue(output, length, path);
    output.write(value.data(), static_cast<std::streamsize>(value.size()));
    if (!output) throw std::runtime_error("Unable to write world save: " + path.string());
}

std::string readString(std::ifstream& input, const std::filesystem::path& path)
{
    uint32_t length = 0;
    readValue(input, length, path);
    if (length > MaximumSaveStringLength) {
        throw std::runtime_error("World save contains an invalid string length: " + path.string());
    }
    std::string value(length, '\0');
    input.read(value.data(), static_cast<std::streamsize>(value.size()));
    if (!input) throw std::runtime_error("World save is truncated: " + path.string());
    return value;
}

bool validMetadata(const WorldSaveMetadata& metadata)
{
    return !metadata.name.empty() && !metadata.timestamp.empty() &&
        std::isfinite(metadata.playerX) && std::isfinite(metadata.playerY) &&
        std::isfinite(metadata.playerZ) && std::isfinite(metadata.cameraYaw) &&
        std::isfinite(metadata.cameraPitch);
}
}

size_t World::getLoadedColumnCount() const
{
    struct ColumnPos {
        int64_t x;
        int64_t z;
        bool operator==(const ColumnPos&) const = default;
    };
    struct ColumnPosHash {
        size_t operator()(const ColumnPos& position) const {
            return std::hash<int64_t>{}(position.x) ^
                (std::hash<int64_t>{}(position.z) << 1);
        }
    };
    std::shared_lock<std::shared_mutex> lock(chunkMutex);
    std::unordered_set<ColumnPos, ColumnPosHash> columns;
    columns.reserve(chunks.size());
    for (const auto& entry : chunks) columns.insert({ entry.first.x, entry.first.z });
    return columns.size();
}

size_t World::getReadyChunkCount() const
{
    struct ColumnPos {
        int64_t x;
        int64_t z;
        bool operator==(const ColumnPos&) const = default;
    };
    struct ColumnPosHash {
        size_t operator()(const ColumnPos& position) const {
            return std::hash<int64_t>{}(position.x) ^
                (std::hash<int64_t>{}(position.z) << 1);
        }
    };
    std::shared_lock<std::shared_mutex> lock(chunkMutex);
    std::unordered_set<ColumnPos, ColumnPosHash> readyColumns;
    for (const auto& entry : chunks) {
        if (entry.second->getPipelineState() == ChunkPipelineState::ReadyToRender) {
            readyColumns.insert({ entry.first.x, entry.first.z });
        }
    }
    return readyColumns.size();
}

uint64_t World::getVisibilityRevision() const
{
    return visibilityRevision.load(std::memory_order_relaxed);
}

World::World()
{
    const unsigned int hardwareThreads = std::thread::hardware_concurrency();
    const unsigned int workerCount = std::max(1u, hardwareThreads > 2 ? hardwareThreads - 2 : 1u);
    workers.reserve(workerCount);
    for (unsigned int index = 0; index < workerCount; ++index) {
        workers.emplace_back([this](std::stop_token stopToken) { runWorker(stopToken); });
    }
}

World::~World()
{
    std::vector<std::shared_ptr<Chunk>> activeChunks;
    {
        std::shared_lock<std::shared_mutex> lock(chunkMutex);
        activeChunks.reserve(chunks.size());
        for (const auto& entry : chunks) activeChunks.push_back(entry.second);
    }
    for (const std::shared_ptr<Chunk>& chunk : activeChunks) chunk->cancelAllMeshBuilds();

    {
        std::lock_guard<std::mutex> lock(workerJobsMutex);
        stopWorkers = true;
        while (!workerJobs.empty()) {
            if (workerJobs.top().cancellation != nullptr) workerJobs.top().cancellation->store(true);
            workerJobs.pop();
        }
    }
    {
        std::lock_guard<std::mutex> lock(generationMutex);
        for (auto& entry : generationTokens) entry.second->store(true);
        generationTokens.clear();
        completedChunks.clear();
    }
    workerJobsReady.notify_all();
    for (std::jthread& worker : workers) worker.request_stop();
    workers.clear();

    std::unique_lock<std::shared_mutex> lock(chunkMutex);
    for (auto& entry : chunks) entry.second->cancelAllMeshBuilds();
    chunks.clear();
}

std::shared_ptr<Chunk> World::getChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ)
{
    std::unique_lock<std::shared_mutex> lock(chunkMutex);
    ChunkPos pos{chunkX, chunkY, chunkZ};
    auto it = chunks.find(pos);
    if (it != chunks.end())
    {
        return it->second;
    }

    auto newChunk = std::make_shared<Chunk>(chunkX, chunkY, chunkZ);
    newChunk->setPipelineState(ChunkPipelineState::VoxelDataReady);
    chunks[pos] = newChunk;
    return newChunk;
}

std::shared_ptr<Chunk> World::getChunkShared(int64_t chunkX, int64_t chunkY, int64_t chunkZ) const
{
    std::shared_lock<std::shared_mutex> lock(chunkMutex);
    const auto it = chunks.find(ChunkPos{ chunkX, chunkY, chunkZ });
    return it == chunks.end() ? nullptr : it->second;
}

void World::getLoadedChunks(
   int64_t centerX,
   int64_t centerZ,
   int radius,
   std::vector<std::pair<ChunkPos, std::shared_ptr<Chunk>>>& result) const
{
   result.clear();
   const int64_t horizontalRadius = std::max(0, radius);
   {
       std::shared_lock<std::shared_mutex> lock(chunkMutex);
       result.reserve(chunks.size());
       for (const auto& entry : chunks) {
           const int64_t dx = entry.first.x - centerX;
           const int64_t dz = entry.first.z - centerZ;
           if (entry.first.y < -1 || entry.first.y > 6 ||
               std::llabs(dx) > horizontalRadius || std::llabs(dz) > horizontalRadius) {
               continue;
           }
           result.push_back(entry);
       }
   }
}

void World::setChunk(int64_t chunkX, int64_t chunkY, int64_t chunkZ, std::shared_ptr<Chunk> newChunk)
{
    bool changed = false;
    {
        std::unique_lock<std::shared_mutex> lock(chunkMutex);
        ChunkPos pos{ chunkX, chunkY, chunkZ };
        const auto existing = chunks.find(pos);
        if (existing == chunks.end()) {
            chunks.emplace(pos, std::move(newChunk));
            changed = true;
        } else if (existing->second == newChunk) {
            return;
        } else if (existing->second->getPipelineState() == ChunkPipelineState::LoadingOrGenerating) {
            existing->second = std::move(newChunk);
            changed = true;
        }
    }
    if (!changed) return;
    notifyChunkDataReady(chunkX, chunkY, chunkZ);
}

void World::notifyChunkDataReady(int64_t chunkX, int64_t chunkY, int64_t chunkZ)
{
    auto nx1 = getChunkShared(chunkX + 1, chunkY, chunkZ); if (nx1) nx1->setDirty(true);
    auto nx2 = getChunkShared(chunkX - 1, chunkY, chunkZ); if (nx2) nx2->setDirty(true);
    auto ny1 = getChunkShared(chunkX, chunkY + 1, chunkZ); if (ny1) ny1->setDirty(true);
    auto ny2 = getChunkShared(chunkX, chunkY - 1, chunkZ); if (ny2) ny2->setDirty(true);
    auto nz1 = getChunkShared(chunkX, chunkY, chunkZ + 1); if (nz1) nz1->setDirty(true);
    auto nz2 = getChunkShared(chunkX, chunkY, chunkZ - 1); if (nz2) nz2->setDirty(true);
    visibilityRevision.fetch_add(1, std::memory_order_relaxed);
}

void World::unloadChunksOutsideRadius(
    int64_t centerX,
    int64_t centerZ,
    int radius,
    const std::filesystem::path& chunkSaveDirectory)
{
    const int64_t effectiveRadius = std::max<int64_t>(0, radius);
    std::vector<std::shared_ptr<Chunk>> removedChunks;
    {
        std::lock_guard<std::mutex> lock(generationMutex);
        for (auto it = generationTokens.begin(); it != generationTokens.end();) {
            const int64_t dx = it->first.x - centerX;
            const int64_t dz = it->first.z - centerZ;
            if (std::llabs(dx) > effectiveRadius || std::llabs(dz) > effectiveRadius) {
                it->second->store(true);
                it = generationTokens.erase(it);
            } else {
                ++it;
            }
        }
        completedChunks.erase(
            std::remove_if(completedChunks.begin(), completedChunks.end(), [centerX, centerZ, effectiveRadius](
                const GeneratedChunk& generated) {
                const int64_t dx = generated.position.x - centerX;
                const int64_t dz = generated.position.z - centerZ;
                return generated.cancellation->load() ||
                    std::llabs(dx) > effectiveRadius || std::llabs(dz) > effectiveRadius;
            }),
            completedChunks.end());
    }
    {
        std::unique_lock<std::shared_mutex> lock(chunkMutex);
        for (auto it = chunks.begin(); it != chunks.end();) {
            const int64_t dx = it->first.x - centerX;
            const int64_t dz = it->first.z - centerZ;
            if (std::llabs(dx) <= effectiveRadius && std::llabs(dz) <= effectiveRadius) {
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
            it->second->cancelAllMeshBuilds();
            removedChunks.push_back(it->second);
            it = chunks.erase(it);
        }
    }
    {
        std::lock_guard<std::mutex> lock(completedMeshesMutex);
        completedMeshes.erase(
            std::remove_if(completedMeshes.begin(), completedMeshes.end(), [](const auto& completed) {
                return completed.first.expired();
            }),
            completedMeshes.end());
    }
    if (!removedChunks.empty()) visibilityRevision.fetch_add(1, std::memory_order_relaxed);
    for (const std::shared_ptr<Chunk>& chunk : removedChunks) {
        const ChunkPipelineState state = chunk->getPipelineState();
        if (state != ChunkPipelineState::Unloaded &&
            state != ChunkPipelineState::LoadingOrGenerating) {
            chunk->saveToFile(chunkSaveDirectory);
        }
    }
}

size_t World::getChunkCount() const
{
    std::shared_lock<std::shared_mutex> lock(chunkMutex);
    return chunks.size();
}

void World::enqueueWorkerTask(
    WorkerJobType type,
    int64_t distanceSquared,
    std::shared_ptr<std::atomic_bool> cancellation,
    std::function<void()> execute)
{
    {
        std::lock_guard<std::mutex> lock(workerJobsMutex);
        if (stopWorkers) {
            if (cancellation != nullptr) cancellation->store(true);
            return;
        }
        workerJobs.push({ type, distanceSquared, nextWorkerSequence++, std::move(cancellation), std::move(execute) });
    }
    workerJobsReady.notify_one();
}

bool World::requestChunkGeneration(
    int64_t chunkX,
    int64_t chunkY,
    int64_t chunkZ,
    int64_t seed,
    const std::filesystem::path& chunkSaveDirectory,
    int64_t distanceSquared)
{
    const ChunkPos position{ chunkX, chunkY, chunkZ };
    if (hasChunk(chunkX, chunkY, chunkZ)) return false;
    auto cancellation = std::make_shared<std::atomic_bool>(false);
    {
        std::lock_guard<std::mutex> lock(generationMutex);
        if (generationTokens.find(position) != generationTokens.end()) return false;
        generationTokens.emplace(position, cancellation);
    }
    auto chunk = std::make_shared<Chunk>(position.x, position.y, position.z);
    chunk->setPipelineState(ChunkPipelineState::LoadingOrGenerating);
    {
        std::unique_lock<std::shared_mutex> lock(chunkMutex);
        if (!chunks.emplace(position, chunk).second) {
            std::lock_guard<std::mutex> generationLock(generationMutex);
            generationTokens.erase(position);
            return false;
        }
    }
    try {
        const std::weak_ptr<Chunk> chunkReference = chunk;
        enqueueWorkerTask(WorkerJobType::ChunkGeneration, distanceSquared, cancellation,
            [this, position, seed, chunkSaveDirectory, cancellation, chunkReference] {
                if (cancellation->load()) return;
                const std::shared_ptr<Chunk> chunk = chunkReference.lock();
                if (chunk == nullptr) return;
                const bool loadedChunk = chunk->loadFromFile(chunkSaveDirectory);
                bool needsSave = !loadedChunk;
                if (needsSave) {
                    if (!TerrainGenerator::generateChunkData(
                        *chunk, position.x, position.y, position.z, seed, cancellation)) return;
                }
                const bool loadedLodMaps = loadedChunk &&
                    chunk->loadLodMaps(chunkSaveDirectory.parent_path() / "lod");
                if (!loadedLodMaps) {
                    chunk->buildLodMaps();
                    needsSave = true;
                }
                if (needsSave) {
                    chunk->saveToFile(chunkSaveDirectory);
                    needsSave = false;
                }
                if (cancellation->load()) return;
                chunk->setPipelineState(ChunkPipelineState::VoxelDataReady);
                notifyChunkDataReady(position.x, position.y, position.z);
                std::lock_guard<std::mutex> lock(generationMutex);
                const auto token = generationTokens.find(position);
                if (token != generationTokens.end() && token->second == cancellation) {
                    completedChunks.push_back({
                        position, std::move(chunk), cancellation
                    });
                }
            });
    } catch (...) {
        {
            std::lock_guard<std::mutex> lock(generationMutex);
            generationTokens.erase(position);
        }
        {
            std::unique_lock<std::shared_mutex> chunkLock(chunkMutex);
            const auto existing = chunks.find(position);
            if (existing != chunks.end() && existing->second == chunk) chunks.erase(existing);
        }
        throw;
    }
    if (cancellation->load()) {
        {
            std::lock_guard<std::mutex> lock(generationMutex);
            generationTokens.erase(position);
        }
        {
            std::unique_lock<std::shared_mutex> chunkLock(chunkMutex);
            const auto existing = chunks.find(position);
            if (existing != chunks.end() && existing->second == chunk) chunks.erase(existing);
        }
        return false;
    }
    return !cancellation->load();
}

size_t World::commitCompletedChunks(size_t maximumPerFrame)
{
    std::vector<GeneratedChunk> readyChunks;
    {
        std::lock_guard<std::mutex> lock(generationMutex);
        while (!completedChunks.empty() && readyChunks.size() < maximumPerFrame) {
            GeneratedChunk generated = std::move(completedChunks.front());
            completedChunks.pop_front();
            const auto token = generationTokens.find(generated.position);
            if (generated.cancellation->load() || token == generationTokens.end() ||
                token->second != generated.cancellation) {
                continue;
            }
            generationTokens.erase(token);
            readyChunks.push_back(std::move(generated));
        }
    }
    for (GeneratedChunk& generated : readyChunks) {
        if (!generated.cancellation->load()) {
            setChunk(generated.position.x, generated.position.y, generated.position.z, std::move(generated.chunk));
        }
    }
    return readyChunks.size();
}

bool World::requestMeshBuild(const std::shared_ptr<Chunk>& chunk, int lod, int64_t distanceSquared)
{
    if (chunk == nullptr) return false;
    if (lod == 0) {
        constexpr int64_t cardinalOffsets[4][2]{
            { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }
        };
        for (const auto& offset : cardinalOffsets) {
            const auto neighbor = getChunkShared(
                chunk->getChunkX() + offset[0], chunk->getChunkY(), chunk->getChunkZ() + offset[1]);
            if (neighbor == nullptr) return false;
            const ChunkPipelineState state = neighbor->getPipelineState();
            if (state == ChunkPipelineState::Unloaded ||
                state == ChunkPipelineState::LoadingOrGenerating) return false;
        }
    }
    std::shared_ptr<std::atomic_bool> cancellation = chunk->tryBeginMeshBuild(lod);
    if (cancellation == nullptr) return false;
    try {
        const std::weak_ptr<Chunk> chunkReference = chunk;
        enqueueWorkerTask(WorkerJobType::ChunkLODMeshing, distanceSquared, cancellation,
            [this, chunkReference, lod, cancellation] {
                const std::shared_ptr<Chunk> chunk = chunkReference.lock();
                if (chunk == nullptr) return;
                if (chunk->buildMesh(this, lod, cancellation)) {
                    std::lock_guard<std::mutex> lock(completedMeshesMutex);
                    completedMeshes.emplace_back(chunkReference, lod);
                }
            });
    } catch (...) {
        chunk->cancelMeshBuild(lod, cancellation);
        throw;
    }
    return !cancellation->load();
}

size_t World::drainCompletedMeshBuilds(size_t maximumPerFrame)
{
    std::vector<std::pair<std::weak_ptr<Chunk>, int>> readyMeshes;
    {
        std::lock_guard<std::mutex> lock(completedMeshesMutex);
        while (!completedMeshes.empty() && readyMeshes.size() < maximumPerFrame) {
            readyMeshes.push_back(std::move(completedMeshes.front()));
            completedMeshes.pop_front();
        }
    }
    size_t committed = 0;
    for (const auto& mesh : readyMeshes) {
        if (const std::shared_ptr<Chunk> chunk = mesh.first.lock()) {
            chunk->commitMeshBuild(mesh.second);
            ++committed;
        }
    }
    return committed;
}

void World::rethrowWorkerError()
{
    std::exception_ptr error;
    {
        std::lock_guard<std::mutex> lock(workerJobsMutex);
        error = std::exchange(workerError, nullptr);
    }
    if (error != nullptr) std::rethrow_exception(error);
}

void World::save(const std::filesystem::path& directory, const WorldSaveMetadata& metadata) const
{
    if (!validMetadata(metadata)) throw std::invalid_argument("World save metadata is invalid.");
    std::filesystem::create_directories(directory / "chunks");

    std::vector<std::pair<ChunkPos, std::shared_ptr<Chunk>>> snapshot;
    {
        std::shared_lock<std::shared_mutex> lock(chunkMutex);
        snapshot.reserve(chunks.size());
        for (const auto& entry : chunks) snapshot.push_back(entry);
    }
    for (const auto& entry : snapshot) {
        const ChunkPipelineState state = entry.second->getPipelineState();
        if (state != ChunkPipelineState::Unloaded &&
            state != ChunkPipelineState::LoadingOrGenerating) {
            entry.second->saveToFile(directory / "chunks");
        }
    }

    const std::filesystem::path dataPath = directory / "world.dat";
    std::ofstream data(dataPath, std::ios::binary | std::ios::trunc);
    if (!data) throw std::runtime_error("Unable to create world save: " + dataPath.string());
    data.write(SaveMagic, sizeof(SaveMagic) - 1);
    writeValue(data, SaveVersion, dataPath);
    writeString(data, metadata.name, dataPath);
    writeValue(data, metadata.seed, dataPath);
    writeValue(data, metadata.playerX, dataPath);
    writeValue(data, metadata.playerY, dataPath);
    writeValue(data, metadata.playerZ, dataPath);
    writeValue(data, metadata.cameraYaw, dataPath);
    writeValue(data, metadata.cameraPitch, dataPath);
    writeString(data, metadata.timestamp, dataPath);
    data.close();
    if (!data) throw std::runtime_error("Unable to finish world save: " + dataPath.string());

    const std::filesystem::path metaPath = directory / "world.meta";
    std::ofstream text(metaPath, std::ios::trunc);
    if (!text) throw std::runtime_error("Unable to create world metadata: " + metaPath.string());
    text << "name=" << std::quoted(metadata.name) << '\n'
        << "seed=" << metadata.seed << '\n'
        << std::setprecision(std::numeric_limits<float>::max_digits10)
        << "player=" << metadata.playerX << ' ' << metadata.playerY << ' ' << metadata.playerZ << '\n'
        << "camera=" << metadata.cameraYaw << ' ' << metadata.cameraPitch << '\n'
        << "timestamp=" << std::quoted(metadata.timestamp) << '\n';
    if (!text) throw std::runtime_error("Unable to write world metadata: " + metaPath.string());
}

WorldSaveMetadata World::loadMetadata(const std::filesystem::path& directory)
{
    const std::filesystem::path dataPath = directory / "world.dat";
    std::ifstream data(dataPath, std::ios::binary);
    if (!data) throw std::runtime_error("Unable to open world save: " + dataPath.string());

    char magic[sizeof(SaveMagic) - 1]{};
    data.read(magic, sizeof(magic));
    if (!data || !std::equal(std::begin(magic), std::end(magic), std::begin(SaveMagic))) {
        throw std::runtime_error("World save has an invalid signature: " + dataPath.string());
    }
    uint32_t version = 0;
    readValue(data, version, dataPath);
    if (version != SaveVersion) throw std::runtime_error("World save version is unsupported.");

    WorldSaveMetadata metadata;
    metadata.name = readString(data, dataPath);
    readValue(data, metadata.seed, dataPath);
    readValue(data, metadata.playerX, dataPath);
    readValue(data, metadata.playerY, dataPath);
    readValue(data, metadata.playerZ, dataPath);
    readValue(data, metadata.cameraYaw, dataPath);
    readValue(data, metadata.cameraPitch, dataPath);
    metadata.timestamp = readString(data, dataPath);
    if (data.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("World save contains unexpected trailing data: " + dataPath.string());
    }
    if (!validMetadata(metadata)) throw std::runtime_error("World save metadata is invalid.");
    return metadata;
}

void World::runWorker(std::stop_token stopToken)
{
    for (;;) {
        WorkerTask task;
        {
            std::unique_lock<std::mutex> lock(workerJobsMutex);
            workerJobsReady.wait(lock, stopToken, [this] {
                return stopWorkers || !workerJobs.empty();
            });
            if (stopWorkers || stopToken.stop_requested()) return;
            task = workerJobs.top();
            workerJobs.pop();
        }

        if (task.cancellation != nullptr && task.cancellation->load()) continue;
        try {
            task.execute();
        } catch (...) {
            std::lock_guard<std::mutex> lock(workerJobsMutex);
            if (workerError == nullptr) workerError = std::current_exception();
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
    visibilityRevision.fetch_add(1, std::memory_order_relaxed);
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
    std::shared_lock<std::shared_mutex> lock(chunkMutex);
    ChunkPos pos{chunkX, chunkY, chunkZ};
    return chunks.find(pos) != chunks.end();
}
