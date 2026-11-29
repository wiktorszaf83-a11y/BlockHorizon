#include <algorithm>
#include <cstdint>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <utility>

#include "chunk.hpp"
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

void World::unloadChunksOutsideRadius(
    int64_t centerX,
    int64_t centerZ,
    int radius,
    const std::filesystem::path& chunkSaveDirectory)
{
    const int64_t radiusSquared = static_cast<int64_t>(radius) * radius;
    std::vector<std::shared_ptr<Chunk>> removedChunks;
    {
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
            removedChunks.push_back(it->second);
            it = chunks.erase(it);
        }
    }
    for (const std::shared_ptr<Chunk>& chunk : removedChunks) chunk->saveToFile(chunkSaveDirectory);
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

void World::save(const std::filesystem::path& directory, const WorldSaveMetadata& metadata) const
{
    if (!validMetadata(metadata)) throw std::invalid_argument("World save metadata is invalid.");
    std::filesystem::create_directories(directory / "chunks");

    std::vector<std::pair<ChunkPos, std::shared_ptr<Chunk>>> snapshot;
    {
        std::lock_guard<std::mutex> lock(chunkMutex);
        snapshot.reserve(chunks.size());
        for (const auto& entry : chunks) snapshot.push_back(entry);
    }
    for (const auto& entry : snapshot) entry.second->saveToFile(directory / "chunks");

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
