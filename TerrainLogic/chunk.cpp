
#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <stdexcept>

#include "chunk.hpp"
#include "worldRender.hpp"
#include "world.hpp"
#include "terrainConstants.hpp"

Chunk::Chunk(int64_t x, int64_t y, int64_t z) : chunkX(x), chunkY(y), chunkZ(z) {
    isAllAir = true;
    nonAirBlockCount = 0;
    blocksArray = nullptr;
}

Chunk::Chunk(int64_t x, int64_t y, int64_t z, uint16_t noAirBlocksCount, uint8_t blocksIn[4096])
    : chunkX(x), chunkY(y), chunkZ(z), nonAirBlockCount(noAirBlocksCount) {
    isAllAir = false;
    blocksArray = new uint8_t[4096];
    std::copy(blocksIn, blocksIn + 4096, blocksArray);
}

Chunk::~Chunk() {
    if (blocksArray != nullptr) {
        delete[] blocksArray;
    }
}

uint8_t Chunk::getBlock(uint16_t blockCoordinates) const {
    if (blockCoordinates >= 4096)
        return 0;
    std::shared_lock<std::shared_mutex> lock(blocksMutex);
    if (isAllAir || blocksArray == nullptr) return 0;
    return blocksArray[blockCoordinates];
}

void Chunk::setBlock(uint8_t localx, uint8_t localy, uint8_t localz, uint8_t newBlockId) {
    uint16_t blockCordinates = localx + (localz * 16) + (localy * 256);
    if (blockCordinates >= 4096)
        return;

    std::unique_lock<std::shared_mutex> lock(blocksMutex);
    uint8_t oldBlockId = isAllAir || blocksArray == nullptr ? 0 : blocksArray[blockCordinates];
    if (oldBlockId == newBlockId)
        return;

    if (isAllAir && newBlockId != 0) {
        blocksArray = new uint8_t[4096];
        std::fill(blocksArray, blocksArray + 4096, 0);
        isAllAir = false;
        nonAirBlockCount = 0;
    }

    if (!isAllAir && blocksArray != nullptr) {
        blocksArray[blockCordinates] = newBlockId; 

        if (oldBlockId == 0 && newBlockId != 0)
            nonAirBlockCount++;
        else if (oldBlockId != 0 && newBlockId == 0)
            nonAirBlockCount--;

        if (nonAirBlockCount < 1 && newBlockId == 0) {
            delete[] blocksArray;
            blocksArray = nullptr;
            isAllAir = true;
            nonAirBlockCount = 0;
        }
    }
}

uint8_t Chunk::getBlockId(uint8_t localx, uint8_t localy, uint8_t localz) const {
    std::shared_lock<std::shared_mutex> lock(blocksMutex);
    if (blocksArray == nullptr) {
        return 0;
    }
    return blocksArray[localx + (localz * 16) + (localy * 256)];
}

bool Chunk::getIsAllAir() const {
    std::shared_lock<std::shared_mutex> lock(blocksMutex);
    return isAllAir;
}

std::shared_ptr<std::atomic_bool> Chunk::tryBeginMeshBuild(int lod) {
    if (lod < 0 || lod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    if (meshBuildsInProgress[index] ||
        pendingMeshes[index] != nullptr ||
        (meshes[index] != nullptr && meshRevisions[index] == revision)) {
        return {};
    }
    auto token = std::make_shared<std::atomic_bool>(false);
    meshBuildsInProgress[index] = true;
    meshBuildTokens[index] = token;
    return token;
}

void Chunk::cancelMeshBuild(int lod, const std::shared_ptr<std::atomic_bool>& token) {
    if (lod < 0 || lod >= 3) return;
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    if (token != nullptr) token->store(true);
    if (token == nullptr || meshBuildTokens[index] == token) {
        meshBuildsInProgress[index] = false;
        meshBuildTokens[index].reset();
    }
}

void Chunk::cancelAllMeshBuilds() {
    std::lock_guard<std::mutex> lock(meshMutex);
    for (size_t index = 0; index < meshBuildTokens.size(); ++index) {
        if (meshBuildTokens[index] != nullptr) meshBuildTokens[index]->store(true);
        meshBuildTokens[index].reset();
        meshBuildsInProgress[index] = false;
        pendingMeshes[index].reset();
    }
}

void Chunk::cancelOtherMeshBuilds(int targetLod) {
    if (targetLod < 0 || targetLod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    std::lock_guard<std::mutex> lock(meshMutex);
    for (size_t index = 0; index < meshBuildTokens.size(); ++index) {
        if (index == static_cast<size_t>(targetLod)) continue;
        if (meshBuildTokens[index] != nullptr) {
            meshBuildTokens[index]->store(true);
            meshBuildTokens[index].reset();
        }
        meshBuildsInProgress[index] = false;
        pendingMeshes[index].reset();
    }
}

std::shared_ptr<const std::vector<Vertex>> Chunk::getMesh(int lod) const {
    if (lod < 0 || lod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    return meshes[index];
}

void Chunk::commitMeshBuild(int lod) {
    if (lod < 0 || lod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    if (pendingMeshes[index] == nullptr) return;
    if (pendingMeshRevisions[index] == revision) {
        meshes[index] = std::move(pendingMeshes[index]);
        meshRevisions[index] = pendingMeshRevisions[index];
    } else {
        pendingMeshes[index].reset();
    }
}

bool Chunk::buildMesh(
    World* world,
    int lod,
    const std::shared_ptr<std::atomic_bool>& cancellationToken) {
    if (lod < 0 || lod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    if (cancellationToken == nullptr || cancellationToken->load()) return false;
    uint64_t buildRevision = 0;
    {
        std::lock_guard<std::mutex> lock(meshMutex);
        buildRevision = revision;
    }

    try {
        auto result = std::make_shared<std::vector<Vertex>>();
        std::array<uint8_t, 4096> sourceBlocks{};
        bool hasBlocks = false;
        {
            std::shared_lock<std::shared_mutex> lock(blocksMutex);
            hasBlocks = !isAllAir && blocksArray != nullptr;
            if (hasBlocks) std::copy(blocksArray, blocksArray + sourceBlocks.size(), sourceBlocks.begin());
        }
        if (hasBlocks) {
            const int scale = 1 << lod;
            const int side = 16 / scale;
            const size_t cellCount = static_cast<size_t>(side * side * side);
            std::vector<uint8_t> coarseBlocks(cellCount, 0);
            std::vector<bool> coarseSeaWater(cellCount, false);
            const auto coarseIndex = [side](int x, int y, int z) {
                return static_cast<size_t>(x + z * side + y * side * side);
            };
            const auto localBlock = [&sourceBlocks](int x, int y, int z) {
                return sourceBlocks[static_cast<size_t>(x + z * 16 + y * 256)];
            };
            const auto isTransparent = [](uint8_t id) {
                return id == 0 || id == 5 || id == 6 || id == 10 || id == 11 ||
                    id == 13 || id == 19 || id == 21 || id == 23 || id == 25 || id == 26;
            };

            for (int x = 0; x < side; ++x) {
                if (cancellationToken->load()) {
                    cancelMeshBuild(lod, cancellationToken);
                    return false;
                }
                for (int y = 0; y < side; ++y) {
                    for (int z = 0; z < side; ++z) {
                        uint8_t transparentBlock = 0;
                        for (int dx = 0; dx < scale; ++dx) {
                            for (int dy = 0; dy < scale; ++dy) {
                                for (int dz = 0; dz < scale; ++dz) {
                                    const uint8_t id = localBlock(
                                        x * scale + dx,
                                        y * scale + dy,
                                        z * scale + dz);
                                    if (id == 10 && chunkY * 16 + y * scale + dy == SEA_LEVEL) {
                                        coarseSeaWater[coarseIndex(x, y, z)] = true;
                                    }
                                    if (id == 0) continue;
                                    if (!isTransparent(id)) {
                                        coarseBlocks[coarseIndex(x, y, z)] = id;
                                        dx = dy = dz = scale;
                                    } else if (transparentBlock == 0) {
                                        transparentBlock = id;
                                    }
                                }
                            }
                        }
                        if (coarseBlocks[coarseIndex(x, y, z)] == 0) {
                            coarseBlocks[coarseIndex(x, y, z)] = transparentBlock;
                        }
                    }
                }
            }

            auto neighborYP = world->getChunkShared(chunkX, chunkY + 1, chunkZ);
            auto neighborYM = world->getChunkShared(chunkX, chunkY - 1, chunkZ);
            auto neighborZP = world->getChunkShared(chunkX, chunkY, chunkZ + 1);
            auto neighborZM = world->getChunkShared(chunkX, chunkY, chunkZ - 1);
            auto neighborXP = world->getChunkShared(chunkX + 1, chunkY, chunkZ);
            auto neighborXM = world->getChunkShared(chunkX - 1, chunkY, chunkZ);

            const auto faceVisible = [&isTransparent](uint8_t block, uint8_t neighbor) {
                return isTransparent(neighbor) &&
                    (neighbor == 0 || neighbor == 5 || block != neighbor);
            };
            const auto boundaryVisible = [&faceVisible, scale](
                uint8_t block, const std::shared_ptr<Chunk>& neighbor, int axis, int x, int y, int z, bool positive) {
                if (neighbor == nullptr) return true;
                bool visible = false;
                bool adjacentWater = false;
                for (int first = 0; first < scale; ++first) {
                    for (int second = 0; second < scale; ++second) {
                        uint8_t neighborBlock = 0;
                        if (axis == 0) {
                            neighborBlock = neighbor->getBlockId(
                                static_cast<uint8_t>(x * scale + first),
                                static_cast<uint8_t>(positive ? 0 : 15),
                                static_cast<uint8_t>(z * scale + second));
                        } else if (axis == 1) {
                            neighborBlock = neighbor->getBlockId(
                                static_cast<uint8_t>(x * scale + first),
                                static_cast<uint8_t>(y * scale + second),
                                static_cast<uint8_t>(positive ? 0 : 15));
                        } else {
                            neighborBlock = neighbor->getBlockId(
                                static_cast<uint8_t>(positive ? 0 : 15),
                                static_cast<uint8_t>(y * scale + first),
                                static_cast<uint8_t>(z * scale + second));
                        }
                        adjacentWater = adjacentWater || neighborBlock == 10;
                        visible = visible || faceVisible(block, neighborBlock);
                    }
                }
                return block == 10 && adjacentWater ? false : visible;
            };
            const auto addFace = [&result](
                float x0, float y0, float z0,
                float x1, float y1, float z1,
                float x2, float y2, float z2,
                float x3, float y3, float z3,
                uint8_t r, uint8_t g, uint8_t b) {
                result->push_back({ x0, y0, z0, r, g, b });
                result->push_back({ x1, y1, z1, r, g, b });
                result->push_back({ x2, y2, z2, r, g, b });
                result->push_back({ x3, y3, z3, r, g, b });
            };

            for (int x = 0; x < side; ++x) {
                if (cancellationToken->load()) {
                    cancelMeshBuild(lod, cancellationToken);
                    return false;
                }
                for (int y = 0; y < side; ++y) {
                    for (int z = 0; z < side; ++z) {
                        const uint8_t blockId = coarseBlocks[coarseIndex(x, y, z)];
                        if (blockId == 0) continue;

                        const BlockColor color = getBlockColor(blockId);
                        const float gx = static_cast<float>(x * scale);
                        const float gy = static_cast<float>(y * scale);
                        const float gz = static_cast<float>(z * scale);
                        const float endX = gx + static_cast<float>(scale);
                        float endY = gy + static_cast<float>(scale);
                        const float endZ = gz + static_cast<float>(scale);
                        if (blockId == 10 && coarseSeaWater[coarseIndex(x, y, z)]) {
                            const float seaSurface = static_cast<float>(SEA_LEVEL + 1 - chunkY * 16);
                            endY = std::min(endY, seaSurface);
                        }

                        const bool drawTop = y + 1 < side ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x, y + 1, z)]) :
                            boundaryVisible(blockId, neighborYP, 0, x, y, z, true);
                        const bool drawBottom = y > 0 ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x, y - 1, z)]) :
                            boundaryVisible(blockId, neighborYM, 0, x, y, z, false);
                        const bool drawFront = z + 1 < side ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x, y, z + 1)]) :
                            boundaryVisible(blockId, neighborZP, 1, x, y, z, true);
                        const bool drawBack = z > 0 ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x, y, z - 1)]) :
                            boundaryVisible(blockId, neighborZM, 1, x, y, z, false);
                        const bool drawLeft = x > 0 ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x - 1, y, z)]) :
                            boundaryVisible(blockId, neighborXM, 2, x, y, z, false);
                        const bool drawRight = x + 1 < side ?
                            faceVisible(blockId, coarseBlocks[coarseIndex(x + 1, y, z)]) :
                            boundaryVisible(blockId, neighborXP, 2, x, y, z, true);

                        if (drawTop) {
                            addFace(gx, endY, endZ, endX, endY, endZ, endX, endY, gz, gx, endY, gz,
                                static_cast<uint8_t>(std::min(255, color.r + 20)),
                                static_cast<uint8_t>(std::min(255, color.g + 20)),
                                static_cast<uint8_t>(std::min(255, color.b + 20)));
                        }
                        if (drawBottom) {
                            addFace(gx, gy, gz, endX, gy, gz, endX, gy, endZ, gx, gy, endZ,
                                static_cast<uint8_t>(color.r * 0.5f),
                                static_cast<uint8_t>(color.g * 0.5f),
                                static_cast<uint8_t>(color.b * 0.5f));
                        }
                        if (drawFront) {
                            addFace(gx, gy, endZ, endX, gy, endZ, endX, endY, endZ, gx, endY, endZ,
                                static_cast<uint8_t>(color.r * 0.8f),
                                static_cast<uint8_t>(color.g * 0.8f),
                                static_cast<uint8_t>(color.b * 0.8f));
                        }
                        if (drawBack) {
                            addFace(endX, gy, gz, gx, gy, gz, gx, endY, gz, endX, endY, gz,
                                static_cast<uint8_t>(color.r * 0.8f),
                                static_cast<uint8_t>(color.g * 0.8f),
                                static_cast<uint8_t>(color.b * 0.8f));
                        }
                        if (drawLeft) {
                            addFace(gx, gy, gz, gx, gy, endZ, gx, endY, endZ, gx, endY, gz,
                                static_cast<uint8_t>(color.r * 0.7f),
                                static_cast<uint8_t>(color.g * 0.7f),
                                static_cast<uint8_t>(color.b * 0.7f));
                        }
                        if (drawRight) {
                            addFace(endX, gy, endZ, endX, gy, gz, endX, endY, gz, endX, endY, endZ,
                                static_cast<uint8_t>(color.r * 0.7f),
                                static_cast<uint8_t>(color.g * 0.7f),
                                static_cast<uint8_t>(color.b * 0.7f));
                        }
                    }
                }
            }
        }

        std::lock_guard<std::mutex> lock(meshMutex);
        const size_t index = static_cast<size_t>(lod);
        if (cancellationToken->load() || meshBuildTokens[index] != cancellationToken ||
            buildRevision != revision) {
            if (meshBuildTokens[index] == cancellationToken) {
                meshBuildTokens[index].reset();
                meshBuildsInProgress[index] = false;
            }
            return false;
        }
        pendingMeshes[index] = std::move(result);
        pendingMeshRevisions[index] = buildRevision;
        meshBuildTokens[index].reset();
        meshBuildsInProgress[index] = false;
        return true;
    } catch (...) {
        cancelMeshBuild(lod, cancellationToken);
        throw;
    }
}

void Chunk::saveToFile(const std::filesystem::path& saveFolder) const {
    std::filesystem::create_directories(saveFolder);
    const std::filesystem::path filename = saveFolder /
        ("c_" + std::to_string(chunkX) + "_" + std::to_string(chunkY) + "_" +
            std::to_string(chunkZ) + ".bin");

    std::ofstream out(filename, std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("Unable to create chunk save: " + filename.string());

    std::shared_lock<std::shared_mutex> lock(blocksMutex);
    std::array<uint8_t, 4096> airBlocks{};
    const uint8_t* data = !isAllAir && blocksArray != nullptr ? blocksArray : airBlocks.data();
    out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(airBlocks.size()));
    if (!out) throw std::runtime_error("Unable to write chunk save: " + filename.string());
}

bool Chunk::loadFromFile(const std::filesystem::path& saveFolder) {
    const std::filesystem::path filename = saveFolder /
        ("c_" + std::to_string(chunkX) + "_" + std::to_string(chunkY) + "_" +
            std::to_string(chunkZ) + ".bin");

    std::ifstream in(filename, std::ios::binary);
    if (!in) return false;

    std::array<uint8_t, 4096> loadedBlocks{};
    in.read(reinterpret_cast<char*>(loadedBlocks.data()), static_cast<std::streamsize>(loadedBlocks.size()));
    if (!in || in.peek() != std::char_traits<char>::eof()) {
        throw std::runtime_error("Chunk save has an invalid size: " + filename.string());
    }

    std::unique_lock<std::shared_mutex> lock(blocksMutex);
    nonAirBlockCount = 0;
    for (uint8_t block : loadedBlocks) {
        if (block != 0) ++nonAirBlockCount;
    }
    if (nonAirBlockCount == 0) {
        delete[] blocksArray;
        blocksArray = nullptr;
        isAllAir = true;
    } else {
        if (blocksArray == nullptr) blocksArray = new uint8_t[loadedBlocks.size()];
        std::copy(loadedBlocks.begin(), loadedBlocks.end(), blocksArray);
        isAllAir = false;
    }
    setDirty(true);
    return true;
}