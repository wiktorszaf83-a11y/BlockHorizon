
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

namespace {
bool isAirBlock(uint8_t id)
{
    return id == 0 || id == 5;
}

std::filesystem::path lodMapPath(
    const std::filesystem::path& saveFolder,
    int64_t chunkX,
    int64_t chunkY,
    int64_t chunkZ,
    int lod)
{
    return saveFolder / ("c_" + std::to_string(chunkX) + "_" +
        std::to_string(chunkY) + "_" + std::to_string(chunkZ) +
        "_lod" + std::to_string(lod) + ".bin");
}

std::vector<uint8_t> makeLodMap(const std::array<uint8_t, 4096>& blocks, int scale)
{
    const int side = 16 / scale;
    std::vector<uint8_t> result(static_cast<size_t>(side * side * side), 0);
    const auto index = [side](int x, int y, int z) {
        return static_cast<size_t>(x + z * side + y * side * side);
    };
    const auto isTransparent = [](uint8_t id) {
        return id == 0 || id == 5 || id == 6 || id == 10 || id == 11 ||
            id == 13 || id == 19 || id == 21 || id == 23 || id == 25 || id == 26;
    };

    for (int x = 0; x < side; ++x) {
        for (int y = 0; y < side; ++y) {
            for (int z = 0; z < side; ++z) {
                uint8_t transparentBlock = 0;
                for (int dx = 0; dx < scale; ++dx) {
                    for (int dy = 0; dy < scale; ++dy) {
                        for (int dz = 0; dz < scale; ++dz) {
                            const uint8_t id = blocks[
                                static_cast<size_t>((x * scale + dx) +
                                    (z * scale + dz) * 16 + (y * scale + dy) * 256)];
                            if (isAirBlock(id)) continue;
                            if (!isTransparent(id)) {
                                result[index(x, y, z)] = id;
                                dx = dy = dz = scale;
                            } else if (transparentBlock == 0) {
                                transparentBlock = id;
                            }
                        }
                    }
                }
                if (result[index(x, y, z)] == 0) {
                    result[index(x, y, z)] = transparentBlock;
                }
            }
        }
    }

    for (int x = 0; x < side; ++x) {
        for (int z = 0; z < side; ++z) {
            int surfaceY = -1;
            uint8_t surfaceBlock = 0;
            for (int y = side - 1; y >= 0; --y) {
                const uint8_t id = result[index(x, y, z)];
                if (isAirBlock(id) || id == 6 || id == 13 || id == 19 ||
                    id == 21 || id == 23 || id == 25 || id == 26) continue;
                surfaceY = y;
                surfaceBlock = id;
                break;
            }
            for (int y = 0; y < surfaceY; ++y) {
                uint8_t& block = result[index(x, y, z)];
                if (isAirBlock(block)) block = surfaceBlock;
            }
        }
    }
    return result;
}
}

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
    occupiedBounds.empty = noAirBlocksCount == 0;
    if (!occupiedBounds.empty) {
        occupiedBounds.minX = occupiedBounds.minY = occupiedBounds.minZ = 15;
        occupiedBounds.maxX = occupiedBounds.maxY = occupiedBounds.maxZ = 0;
        for (int y = 0; y < 16; ++y) {
            for (int z = 0; z < 16; ++z) {
                for (int x = 0; x < 16; ++x) {
                    if (blocksArray[x + z * 16 + y * 256] == 0) continue;
                    occupiedBounds.minX = static_cast<uint8_t>(std::min<int>(occupiedBounds.minX, x));
                    occupiedBounds.minY = static_cast<uint8_t>(std::min<int>(occupiedBounds.minY, y));
                    occupiedBounds.minZ = static_cast<uint8_t>(std::min<int>(occupiedBounds.minZ, z));
                    occupiedBounds.maxX = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxX, x));
                    occupiedBounds.maxY = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxY, y));
                    occupiedBounds.maxZ = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxZ, z));
                }
            }
        }
    }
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
        occupiedBounds = { localx, localy, localz, localx, localy, localz, false };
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
            occupiedBounds = {};
        } else if (newBlockId != 0) {
            if (occupiedBounds.empty) {
                occupiedBounds = { localx, localy, localz, localx, localy, localz, false };
            } else {
                occupiedBounds.minX = std::min(occupiedBounds.minX, localx);
                occupiedBounds.minY = std::min(occupiedBounds.minY, localy);
                occupiedBounds.minZ = std::min(occupiedBounds.minZ, localz);
                occupiedBounds.maxX = std::max(occupiedBounds.maxX, localx);
                occupiedBounds.maxY = std::max(occupiedBounds.maxY, localy);
                occupiedBounds.maxZ = std::max(occupiedBounds.maxZ, localz);
            }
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

ChunkBounds Chunk::getOccupiedBounds() const {
    std::shared_lock<std::shared_mutex> lock(blocksMutex);
    return occupiedBounds;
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
    pipelineState.store(ChunkPipelineState::OptimizingMesh, std::memory_order_release);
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
        if (pipelineState.load(std::memory_order_acquire) == ChunkPipelineState::OptimizingMesh) {
            pipelineState.store(ChunkPipelineState::VoxelDataReady, std::memory_order_release);
        }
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
    return meshRevisions[index] == revision ? meshes[index] : nullptr;
}

void Chunk::commitMeshBuild(int lod) {
    if (lod < 0 || lod >= 3) throw std::out_of_range("Chunk LOD must be between 0 and 2.");
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    if (pendingMeshes[index] == nullptr) return;
    if (pendingMeshRevisions[index] == revision) {
        meshes[index] = std::move(pendingMeshes[index]);
        meshRevisions[index] = pendingMeshRevisions[index];
        pipelineState.store(ChunkPipelineState::OptimizingMesh, std::memory_order_release);
    } else {
        pendingMeshes[index].reset();
    }
}

ChunkPipelineState Chunk::getPipelineState() const
{
    return pipelineState.load(std::memory_order_acquire);
}

void Chunk::setPipelineState(ChunkPipelineState state)
{
    pipelineState.store(state, std::memory_order_release);
}

void Chunk::markReadyToRender(
    int lod,
    const std::shared_ptr<const std::vector<Vertex>>& mesh)
{
    if (lod < 0 || lod >= 3 || mesh == nullptr) return;
    std::lock_guard<std::mutex> lock(meshMutex);
    const size_t index = static_cast<size_t>(lod);
    if (meshes[index] == mesh && meshRevisions[index] == revision &&
        pipelineState.load(std::memory_order_acquire) == ChunkPipelineState::OptimizingMesh) {
        pipelineState.store(ChunkPipelineState::ReadyToRender, std::memory_order_release);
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

            if (lod == 0) {
                for (int x = 0; x < side; ++x) {
                    if (cancellationToken->load()) {
                        cancelMeshBuild(lod, cancellationToken);
                        return false;
                    }
                    for (int y = 0; y < side; ++y) {
                        for (int z = 0; z < side; ++z) {
                            coarseBlocks[coarseIndex(x, y, z)] = localBlock(x, y, z);
                            if (coarseBlocks[coarseIndex(x, y, z)] == 10 &&
                                chunkY * 16 + y == SEA_LEVEL) {
                                coarseSeaWater[coarseIndex(x, y, z)] = true;
                            }
                        }
                    }
            }
            } else {
                buildLodMaps();
                {
                    std::lock_guard<std::mutex> lock(lodMapMutex);
                    coarseBlocks = lodMaps[static_cast<size_t>(lod - 1)];
                }
                for (int x = 0; x < side; ++x) {
                    for (int y = 0; y < side; ++y) {
                        for (int z = 0; z < side; ++z) {
                            for (int dx = 0; dx < scale; ++dx) {
                                for (int dy = 0; dy < scale; ++dy) {
                                    for (int dz = 0; dz < scale; ++dz) {
                                        if (localBlock(x * scale + dx, y * scale + dy, z * scale + dz) == 10 &&
                                            chunkY * 16 + y * scale + dy == SEA_LEVEL) {
                                            coarseSeaWater[coarseIndex(x, y, z)] = true;
                                        }
                                    }
                                }
                            }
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

            const auto faceVisible = [lod, &isTransparent](uint8_t block, uint8_t neighbor) {
                if (lod == 0) return isAirBlock(neighbor);
                return isTransparent(neighbor) &&
                    (neighbor == 0 || neighbor == 5 || block != neighbor);
            };
            const auto boundaryVisible = [&faceVisible, scale, lod](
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
                        visible = visible || (lod == 0
                            ? isAirBlock(neighborBlock)
                            : faceVisible(block, neighborBlock));
                    }
                }
                return lod == 0 ? visible : (block == 10 && adjacentWater ? false : visible);
            };
            const auto getNeighborBlock = [&](
                uint8_t block, int x, int y, int z, int axis, bool positive) -> uint8_t {
                int nx = x;
                int ny = y;
                int nz = z;
                if (axis == 0) nx += positive ? 1 : -1;
                else if (axis == 1) ny += positive ? 1 : -1;
                else nz += positive ? 1 : -1;
                if (nx >= 0 && nx < side && ny >= 0 && ny < side && nz >= 0 && nz < side) {
                    return coarseBlocks[coarseIndex(nx, ny, nz)];
                }
                if (axis == 0) {
                    if (boundaryVisible(block, positive ? neighborXP : neighborXM, 2, x, y, z, positive)) return 0;
                    return block == 5 ? 1 : block;
                }
                if (axis == 1) {
                    if (boundaryVisible(block, positive ? neighborYP : neighborYM, 0, x, y, z, positive)) return 0;
                    return block == 5 ? 1 : block;
                }
                if (boundaryVisible(block, positive ? neighborZP : neighborZM, 1, x, y, z, positive)) return 0;
                return block == 5 ? 1 : block;
            };

            std::vector<uint16_t> mask(static_cast<size_t>(side * side), 0);
            for (int axis = 0; axis < 3; ++axis) {
                for (int positiveIndex = 0; positiveIndex < 2; ++positiveIndex) {
                    const bool positive = positiveIndex != 0;
                    for (int plane = 0; plane <= side; ++plane) {
                        if (cancellationToken->load()) {
                            cancelMeshBuild(lod, cancellationToken);
                            return false;
                        }
                        const int cellAxis = positive ? plane - 1 : plane;
                        if (cellAxis < 0 || cellAxis >= side) continue;
                        std::fill(mask.begin(), mask.end(), 0);
                        for (int u = 0; u < side; ++u) {
                            for (int v = 0; v < side; ++v) {
                                const int x = axis == 0 ? cellAxis : u;
                                const int y = axis == 1 ? cellAxis : (axis == 2 ? v : u);
                                const int z = axis == 2 ? cellAxis : v;
                                const uint8_t blockId = coarseBlocks[coarseIndex(x, y, z)];
                                if (isAirBlock(blockId)) continue;
                                const uint8_t adjacent = getNeighborBlock(blockId, x, y, z, axis, positive);
                                if (!faceVisible(blockId, adjacent)) continue;
                                const bool seaSurfaceWater = blockId == 10 &&
                                    coarseSeaWater[coarseIndex(x, y, z)];
                                mask[static_cast<size_t>(u * side + v)] =
                                    static_cast<uint16_t>(blockId) | (seaSurfaceWater ? 0x100u : 0u);
                            }
                        }

                        for (int u = 0; u < side; ++u) {
                            for (int v = 0; v < side;) {
                                const uint16_t key = mask[static_cast<size_t>(u * side + v)];
                                if (key == 0) {
                                    ++v;
                                    continue;
                                }
                                int width = 1;
                                while (v + width < side &&
                                    mask[static_cast<size_t>(u * side + v + width)] == key) {
                                    ++width;
                                }
                                int height = 1;
                                bool canGrow = true;
                                while (u + height < side && canGrow) {
                                    for (int offset = 0; offset < width; ++offset) {
                                        if (mask[static_cast<size_t>((u + height) * side + v + offset)] != key) {
                                            canGrow = false;
                                            break;
                                        }
                                    }
                                    if (canGrow) ++height;
                                }
                                for (int row = 0; row < height; ++row) {
                                    for (int column = 0; column < width; ++column) {
                                        mask[static_cast<size_t>((u + row) * side + v + column)] = 0;
                                    }
                                }

                                const uint8_t blockId = static_cast<uint8_t>(key & 0xffu);
                                const bool seaSurfaceWater = (key & 0x100u) != 0;
                                const BlockColor baseColor = getBlockColor(blockId);
                                BlockColor color = baseColor;
                                if (axis == 1 && positive) {
                                    color = {
                                        static_cast<uint8_t>(std::min(255, baseColor.r + 20)),
                                        static_cast<uint8_t>(std::min(255, baseColor.g + 20)),
                                        static_cast<uint8_t>(std::min(255, baseColor.b + 20))
                                    };
                                } else {
                                    const float shade = axis == 1 ? 0.5f : (axis == 2 ? 0.8f : 0.7f);
                                    color = {
                                        static_cast<uint8_t>(baseColor.r * shade),
                                        static_cast<uint8_t>(baseColor.g * shade),
                                        static_cast<uint8_t>(baseColor.b * shade)
                                    };
                                }

                                const float planePosition = static_cast<float>(plane * scale);
                                const float u0 = static_cast<float>(u * scale);
                                const float v0 = static_cast<float>(v * scale);
                                const float u1 = static_cast<float>((u + height) * scale);
                                const float v1 = static_cast<float>((v + width) * scale);
                                const auto emitVertex = [&](float uPosition, float vPosition) {
                                    float px = axis == 0 ? planePosition : uPosition;
                                    float py = axis == 1 ? planePosition : (axis == 2 ? vPosition : uPosition);
                                    float pz = axis == 2 ? planePosition : vPosition;
                                    if (seaSurfaceWater) {
                                        py = std::min(py, static_cast<float>(SEA_LEVEL + 1 - chunkY * 16));
                                    }
                                    result->push_back({ px, py, pz, color.r, color.g, color.b });
                                };
                                emitVertex(u0, v0);
                                emitVertex(u1, v0);
                                emitVertex(u1, v1);
                                emitVertex(u0, v1);
                                v += width;
                            }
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

    {
        std::shared_lock<std::shared_mutex> lock(blocksMutex);
        std::array<uint8_t, 4096> airBlocks{};
        const uint8_t* data = !isAllAir && blocksArray != nullptr ? blocksArray : airBlocks.data();
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(airBlocks.size()));
        if (!out) throw std::runtime_error("Unable to write chunk save: " + filename.string());
    }
    out.close();
    if (!out) throw std::runtime_error("Unable to finish chunk save: " + filename.string());
    saveLodMaps(saveFolder.parent_path() / "lod");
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
        occupiedBounds = {};
    } else {
        if (blocksArray == nullptr) blocksArray = new uint8_t[loadedBlocks.size()];
        std::copy(loadedBlocks.begin(), loadedBlocks.end(), blocksArray);
        isAllAir = false;
        occupiedBounds.empty = false;
        occupiedBounds.minX = occupiedBounds.minY = occupiedBounds.minZ = 15;
        occupiedBounds.maxX = occupiedBounds.maxY = occupiedBounds.maxZ = 0;
        for (int y = 0; y < 16; ++y) {
            for (int z = 0; z < 16; ++z) {
                for (int x = 0; x < 16; ++x) {
                    if (blocksArray[x + z * 16 + y * 256] == 0) continue;
                    occupiedBounds.minX = static_cast<uint8_t>(std::min<int>(occupiedBounds.minX, x));
                    occupiedBounds.minY = static_cast<uint8_t>(std::min<int>(occupiedBounds.minY, y));
                    occupiedBounds.minZ = static_cast<uint8_t>(std::min<int>(occupiedBounds.minZ, z));
                    occupiedBounds.maxX = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxX, x));
                    occupiedBounds.maxY = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxY, y));
                    occupiedBounds.maxZ = static_cast<uint8_t>(std::max<int>(occupiedBounds.maxZ, z));
                }
            }
        }
    }
    {
        std::lock_guard<std::mutex> meshLock(meshMutex);
        ++revision;
        const ChunkPipelineState state = pipelineState.load(std::memory_order_acquire);
        if (state != ChunkPipelineState::Unloaded &&
            state != ChunkPipelineState::LoadingOrGenerating) {
            pipelineState.store(ChunkPipelineState::VoxelDataReady, std::memory_order_release);
        }
        std::lock_guard<std::mutex> lodLock(lodMapMutex);
        lodMaps[0].clear();
        lodMaps[1].clear();
    }
    return true;
}

void Chunk::buildLodMaps() const
{
    {
        std::lock_guard<std::mutex> lock(lodMapMutex);
        if (lodMaps[0].size() == 512 && lodMaps[1].size() == 64) return;
    }

    std::array<uint8_t, 4096> sourceBlocks{};
    {
        std::shared_lock<std::shared_mutex> lock(blocksMutex);
        if (!isAllAir && blocksArray != nullptr) {
            std::copy(blocksArray, blocksArray + sourceBlocks.size(), sourceBlocks.begin());
        }
    }
    std::array<std::vector<uint8_t>, 2> generated{
        makeLodMap(sourceBlocks, 2),
        makeLodMap(sourceBlocks, 4)
    };
    std::lock_guard<std::mutex> lock(lodMapMutex);
    if (lodMaps[0].size() != 512 || lodMaps[1].size() != 64) {
        lodMaps = std::move(generated);
    }
}

bool Chunk::loadLodMaps(const std::filesystem::path& saveFolder)
{
    const std::array<size_t, 2> sizes{ 512, 64 };
    std::array<std::vector<uint8_t>, 2> loaded;
    for (int lod = 1; lod <= 2; ++lod) {
        const std::filesystem::path filename = lodMapPath(
            saveFolder, chunkX, chunkY, chunkZ, lod);
        std::ifstream input(filename, std::ios::binary);
        if (!input) return false;
        std::vector<uint8_t>& map = loaded[static_cast<size_t>(lod - 1)];
        map.resize(sizes[static_cast<size_t>(lod - 1)]);
        input.read(reinterpret_cast<char*>(map.data()), static_cast<std::streamsize>(map.size()));
        if (!input || input.peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("LOD map save has an invalid size: " + filename.string());
        }
    }
    std::lock_guard<std::mutex> lock(lodMapMutex);
    lodMaps = std::move(loaded);
    return true;
}

void Chunk::saveLodMaps(const std::filesystem::path& saveFolder) const
{
    buildLodMaps();
    std::filesystem::create_directories(saveFolder);
    std::array<std::vector<uint8_t>, 2> maps;
    {
        std::lock_guard<std::mutex> lock(lodMapMutex);
        maps = lodMaps;
    }
    for (int lod = 1; lod <= 2; ++lod) {
        const std::filesystem::path filename = lodMapPath(
            saveFolder, chunkX, chunkY, chunkZ, lod);
        std::ofstream output(filename, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Unable to create LOD map save: " + filename.string());
        const std::vector<uint8_t>& map = maps[static_cast<size_t>(lod - 1)];
        output.write(reinterpret_cast<const char*>(map.data()), static_cast<std::streamsize>(map.size()));
        if (!output) throw std::runtime_error("Unable to write LOD map save: " + filename.string());
        output.close();
        if (!output) throw std::runtime_error("Unable to finish LOD map save: " + filename.string());
    }
}

bool Chunk::hasLodMaps() const
{
    std::lock_guard<std::mutex> lock(lodMapMutex);
    return lodMaps[0].size() == 512 && lodMaps[1].size() == 64;
}