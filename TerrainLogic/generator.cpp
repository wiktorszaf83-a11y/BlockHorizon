#include "generator.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include <utility>

#include "chunk.hpp"
#include "terrainConstants.hpp"
#include "world.hpp"

namespace {
constexpr size_t kGenerationRequestsPerUpdate = 16;
constexpr int kVillageCellSize = 128;

uint64_t mix64(uint64_t value)
{
    value += 0x9e3779b97f4a7c15ULL;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9ULL;
    value = (value ^ (value >> 27)) * 0x94d049bb133111ebULL;
    return value ^ (value >> 31);
}

uint64_t coordinateHash(int64_t seed, int64_t x, int64_t y, int64_t z)
{
    uint64_t value = mix64(static_cast<uint64_t>(seed));
    value ^= mix64(static_cast<uint64_t>(x) + 0x632be59bd9b4e019ULL);
    value ^= mix64(static_cast<uint64_t>(y) + 0x8cb92baa3f3d8dd7ULL);
    value ^= mix64(static_cast<uint64_t>(z) + 0x9e3779b185ebca87ULL);
    return mix64(value);
}

double fade(double value)
{
    return value * value * value * (value * (value * 6.0 - 15.0) + 10.0);
}

double gradientDot(int64_t seed, int64_t x, int64_t y, int64_t z, double dx, double dy, double dz)
{
    switch (coordinateHash(seed, x, y, z) & 15) {
    case 0: return dx + dy;
    case 1: return -dx + dy;
    case 2: return dx - dy;
    case 3: return -dx - dy;
    case 4: return dx + dz;
    case 5: return -dx + dz;
    case 6: return dx - dz;
    case 7: return -dx - dz;
    case 8: return dy + dz;
    case 9: return -dy + dz;
    case 10: return dy - dz;
    case 11: return -dy - dz;
    case 12: return dx + dy;
    case 13: return -dx + dy;
    case 14: return -dy + dz;
    default: return -dy - dz;
    }
}

double perlin3(int64_t seed, double x, double y, double z)
{
    const int64_t x0 = static_cast<int64_t>(std::floor(x));
    const int64_t y0 = static_cast<int64_t>(std::floor(y));
    const int64_t z0 = static_cast<int64_t>(std::floor(z));
    const double tx = fade(x - std::floor(x));
    const double ty = fade(y - std::floor(y));
    const double tz = fade(z - std::floor(z));
    const auto lerp = [](double a, double b, double t) { return a + (b - a) * t; };

    double yz[2][2]{};
    for (int dy = 0; dy <= 1; ++dy) {
        for (int dz = 0; dz <= 1; ++dz) {
            yz[dy][dz] = lerp(
                gradientDot(seed, x0, y0 + dy, z0 + dz,
                    x - x0, y - (y0 + dy), z - (z0 + dz)),
                gradientDot(seed, x0 + 1, y0 + dy, z0 + dz,
                    x - (x0 + 1), y - (y0 + dy), z - (z0 + dz)),
                tx);
        }
    }
    return lerp(lerp(yz[0][0], yz[0][1], tz), lerp(yz[1][0], yz[1][1], tz), ty) * 1.4;
}

double fbm2(int64_t seed, double x, double z, int octaves)
{
    double total = 0.0;
    double amplitude = 0.5;
    double normalizer = 0.0;
    for (int octave = 0; octave < octaves; ++octave) {
        total += perlin3(seed + octave * 1013, x, 0.0, z) * amplitude;
        normalizer += amplitude;
        x *= 2.0;
        z *= 2.0;
        amplitude *= 0.5;
    }
    return total / normalizer;
}

double fbm3(int64_t seed, double x, double y, double z, int octaves)
{
    double total = 0.0;
    double amplitude = 0.5;
    double normalizer = 0.0;
    for (int octave = 0; octave < octaves; ++octave) {
        total += perlin3(seed + octave * 1013, x, y, z) * amplitude;
        normalizer += amplitude;
        x *= 2.0;
        y *= 2.0;
        z *= 2.0;
        amplitude *= 0.5;
    }
    return total / normalizer;
}

enum class Biome { Meadow, OakForest, BirchForest, SpruceForest };

Biome getBiome(int64_t seed, int64_t x, int64_t z)
{
    const double temperature = fbm2(seed + 4019, x * 0.0014, z * 0.0014, 3);
    const double humidity = fbm2(seed + 7919, x * 0.0017, z * 0.0017, 3);
    if (temperature < -0.32) return Biome::SpruceForest;
    if (temperature < 0.12 && humidity > -0.05) return Biome::BirchForest;
    if (humidity > 0.24 && temperature > 0.10) return Biome::OakForest;
    return Biome::Meadow;
}

struct TerrainColumn {
    int height;
    int surface;
    bool river;
    bool delta;
    Biome biome;
};

TerrainColumn getTerrainColumn(int64_t seed, int64_t x, int64_t z)
{
    const double warpX = fbm2(seed + 101, x * 0.0025, z * 0.0025, 3) * 44.0;
    const double warpZ = fbm2(seed + 211, (x + 1700.0) * 0.0025, (z - 3100.0) * 0.0025, 3) * 44.0;
    const double continental = fbm2(seed + 307, (x + warpX) * 0.0032, (z + warpZ) * 0.0032, 4);
    const double detail = fbm2(seed + 503, (x + warpX) * 0.011, (z + warpZ) * 0.011, 3);
    const int height = std::clamp(
        static_cast<int>(std::lround(58.0 + continental * 22.0 + detail * 9.0)), 24, 88);

    const double riverWarpX = fbm2(seed + 607, x * 0.0018, z * 0.0018, 3) * 65.0;
    const double riverWarpZ = fbm2(seed + 701, (x - 2500.0) * 0.0018, (z + 900.0) * 0.0018, 3) * 65.0;
    const double riverNoise = std::abs(fbm2(
        seed + 809, (x + riverWarpX) * 0.0024, (z + riverWarpZ) * 0.0024, 4));
    const bool delta = height <= SEA_LEVEL + 9;
    const bool river = riverNoise < (delta ? 0.075 : 0.034) && height > SEA_LEVEL - 5;
    const int surface = river ? std::min(height, SEA_LEVEL - 3) : height;
    return { height, surface, river, delta && river, getBiome(seed, x, z) };
}

int floorDiv(int value, int divisor)
{
    const int quotient = value / divisor;
    const int remainder = value % divisor;
    return remainder < 0 ? quotient - 1 : quotient;
}

uint8_t getSurfaceBlock(int64_t seed, int64_t x, int64_t z, const TerrainColumn& column)
{
    if (column.surface <= SEA_LEVEL + 1) {
        const uint64_t material = coordinateHash(seed + 1409, x, 0, z);
        return (column.river || column.delta) && (material & 3) == 0 ? 9 : 7;
    }
    return 2;
}

bool hasSteepNeighbor(int64_t seed, int64_t x, int64_t z, const TerrainColumn& column)
{
    return std::abs(getTerrainColumn(seed, x - 1, z).surface - column.surface) > 1 ||
        std::abs(getTerrainColumn(seed, x + 1, z).surface - column.surface) > 1 ||
        std::abs(getTerrainColumn(seed, x, z - 1).surface - column.surface) > 1 ||
        std::abs(getTerrainColumn(seed, x, z + 1).surface - column.surface) > 1;
}

void reserveTreeSite(
    std::array<std::array<bool, 24>, 24>& reservedTreeSites,
    int64_t minX, int64_t minZ, int64_t x, int64_t z)
{
    const int64_t localX = x - minX + 4;
    const int64_t localZ = z - minZ + 4;
    if (localX >= 0 && localX < 24 && localZ >= 0 && localZ < 24) {
        reservedTreeSites[static_cast<size_t>(localX)][static_cast<size_t>(localZ)] = true;
    }
}

void setChunkWorldBlock(
    Chunk& chunk, int64_t chunkX, int64_t chunkY, int64_t chunkZ,
    int64_t x, int y, int64_t z, uint8_t block)
{
    if ((x >> 4) != chunkX || (z >> 4) != chunkZ || (static_cast<int64_t>(y) >> 4) != chunkY) return;
    chunk.setBlock(
        static_cast<uint8_t>(x & 15),
        static_cast<uint8_t>(y & 15),
        static_cast<uint8_t>(z & 15),
        block);
}

void setLeavesWorldBlock(
    Chunk& chunk, int64_t chunkX, int64_t chunkY, int64_t chunkZ,
    int64_t x, int y, int64_t z, uint8_t leaves)
{
    if ((x >> 4) != chunkX || (z >> 4) != chunkZ || (static_cast<int64_t>(y) >> 4) != chunkY) return;
    const uint8_t current = chunk.getBlockId(
        static_cast<uint8_t>(x & 15),
        static_cast<uint8_t>(y & 15),
        static_cast<uint8_t>(z & 15));
    if (current == 0 || current == 13 || current == 19 || current == 21 || current == 23) {
        setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, x, y, z, leaves);
    }
}

void addTree(
    Chunk& chunk, int64_t chunkX, int64_t chunkY, int64_t chunkZ,
    int64_t seed, int64_t x, int64_t z, const TerrainColumn& column)
{
    if (column.surface < SEA_LEVEL + 2 || column.river) return;
    const uint8_t surfaceBlock = getSurfaceBlock(seed, x, z, column);
    if (surfaceBlock != 1 && surfaceBlock != 2) return;
    const uint64_t choice = coordinateHash(seed + 997, x, 0, z) % 1000;
    int probability = 0;
    uint8_t log = 18;
    uint8_t leaves = 19;
    int trunkHeight = 5;
    if (column.biome == Biome::Meadow) probability = 16;
    if (column.biome == Biome::OakForest) probability = 115;
    if (column.biome == Biome::BirchForest) {
        probability = 92;
        log = 20;
        leaves = 21;
        trunkHeight = 6;
    }
    if (column.biome == Biome::SpruceForest) {
        probability = 105;
        log = 22;
        leaves = 23;
        trunkHeight = 7;
    }
    if (choice >= static_cast<uint64_t>(probability)) return;
    if (hasSteepNeighbor(seed, x, z, column)) return;

    const int ground = column.surface;
    for (int dy = 1; dy <= trunkHeight; ++dy) {
        setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, x, ground + dy, z, log);
    }
    const int crownY = ground + trunkHeight;
    if (log == 22) {
        for (int layer = 0; layer < 7; ++layer) {
            const int radius = layer < 2 ? 1 : (layer < 5 ? 2 : 1);
            const int y = crownY - layer;
            for (int dx = -radius; dx <= radius; ++dx) {
                for (int dz = -radius; dz <= radius; ++dz) {
                    if (std::abs(dx) + std::abs(dz) > radius + 1) continue;
                    setLeavesWorldBlock(chunk, chunkX, chunkY, chunkZ, x + dx, y, z + dz, leaves);
                }
            }
        }
        return;
    }

    for (int dy = -2; dy <= 1; ++dy) {
        const int radius = dy == 1 ? 1 : 2;
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dz = -radius; dz <= radius; ++dz) {
                if (std::abs(dx) == radius && std::abs(dz) == radius && (dx + dz) % 2 == 0) continue;
                if (dx == 0 && dz == 0 && dy <= 0) continue;
                setLeavesWorldBlock(chunk, chunkX, chunkY, chunkZ, x + dx, crownY + dy, z + dz, leaves);
            }
        }
    }
}

bool validVillageSite(int64_t seed, int64_t centerX, int64_t centerZ)
{
    const Biome biome = getBiome(seed, centerX, centerZ);
    if (biome == Biome::SpruceForest) return false;
    const TerrainColumn center = getTerrainColumn(seed, centerX, centerZ);
    if (center.height < SEA_LEVEL + 2 || center.river) return false;
    const int centerHeight = center.height;
    constexpr std::array<std::pair<int, int>, 8> samples{{
        { -24, -16 }, { 0, -24 }, { 24, -16 }, { -24, 16 },
        { 24, 16 }, { -16, 24 }, { 16, 24 }, { 0, 0 }
    }};
    for (const auto& sample : samples) {
        if (std::abs(getTerrainColumn(seed, centerX + sample.first, centerZ + sample.second).height -
            centerHeight) > 4) return false;
    }
    return true;
}

int addHouse(
    Chunk& chunk, int64_t chunkX, int64_t chunkY, int64_t chunkZ,
    int64_t seed, int64_t centerX, int64_t centerZ,
    std::array<std::array<bool, 24>, 24>& reservedTreeSites,
    int64_t minX, int64_t minZ)
{
    constexpr int half = 4;
    for (int dx = -half - 1; dx <= half + 1; ++dx) {
        for (int dz = -half; dz <= half; ++dz) {
            reserveTreeSite(reservedTreeSites, minX, minZ, centerX + dx, centerZ + dz);
        }
    }
    std::array<std::array<int, half * 2 + 1>, half * 2 + 1> groundHeights{};
    int baseY = 0;
    for (int dx = -half; dx <= half; ++dx) {
        for (int dz = -half; dz <= half; ++dz) {
            const int height = getTerrainColumn(seed, centerX + dx, centerZ + dz).height;
            groundHeights[dx + half][dz + half] = height;
            baseY = std::max(baseY, height);
        }
    }
    for (int dx = -half; dx <= half; ++dx) {
        for (int dz = -half; dz <= half; ++dz) {
            const int ground = groundHeights[dx + half][dz + half];
            for (int y = ground + 1; y < baseY - 1; ++y) {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, y, centerZ + dz, 4);
            }
            setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, baseY - 1, centerZ + dz, 4);
            setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, baseY, centerZ + dz, 24);
            if (std::abs(dx) < half && std::abs(dz) < half) {
                for (int dy = 1; dy <= 4; ++dy) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, baseY + dy, centerZ + dz, 0);
                }
            }
            for (int dy = 1; dy <= 3; ++dy) {
                const bool edge = std::abs(dx) == half || std::abs(dz) == half;
                if (!edge) continue;
                const bool doorway = dx == 0 && dz == half && dy <= 2;
                const bool window = (std::abs(dx) == half && std::abs(dz) == 1 && dy == 2);
                if (doorway || window) continue;
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, baseY + dy, centerZ + dz, 24);
            }
        }
    }
    for (int dx : { -half, half }) {
        for (int dz : { -half, half }) {
            for (int dy = 1; dy <= 4; ++dy) {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, baseY + dy, centerZ + dz, 18);
            }
        }
    }
    for (int row = 0; row <= half; ++row) {
        const int roofY = baseY + 4 + row;
        const int zRadius = half - row;
        for (int dx = -half - 1; dx <= half + 1; ++dx) {
            for (int dz : { -zRadius, zRadius }) {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, roofY, centerZ + dz, 24);
            }
        }
        for (int dz = -zRadius; dz <= zRadius; ++dz) {
            for (int dx : { -half - 1, half + 1 }) {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, centerX + dx, roofY, centerZ + dz, 24);
            }
        }
    }
    return baseY;
}

void addVillages(
    Chunk& chunk, int64_t chunkX, int64_t chunkY, int64_t chunkZ, int64_t seed,
    std::array<std::array<bool, 24>, 24>& reservedTreeSites)
{
    const int64_t minX = chunkX * 16;
    const int64_t minZ = chunkZ * 16;
    const int firstCellX = floorDiv(minX - 48, kVillageCellSize);
    const int lastCellX = floorDiv(minX + 63, kVillageCellSize);
    const int firstCellZ = floorDiv(minZ - 48, kVillageCellSize);
    const int lastCellZ = floorDiv(minZ + 63, kVillageCellSize);
    for (int cellX = firstCellX; cellX <= lastCellX; ++cellX) {
        for (int cellZ = firstCellZ; cellZ <= lastCellZ; ++cellZ) {
            const uint64_t hash = coordinateHash(seed + 1301, cellX, 0, cellZ);
            if (hash % 5 != 0) continue;
            const int64_t centerX = static_cast<int64_t>(cellX) * kVillageCellSize + 24 + (hash >> 8) % 80;
            const int64_t centerZ = static_cast<int64_t>(cellZ) * kVillageCellSize + 24 + (hash >> 24) % 80;
            if (!validVillageSite(seed, centerX, centerZ)) continue;

            const std::array<std::pair<int, int>, 3> houses{{
                { -16, -12 }, { 16, -12 }, { 0, 20 }
            }};
            for (const auto& house : houses) {
                const int64_t houseX = centerX + house.first;
                const int64_t houseZ = centerZ + house.second;
                const int houseBaseY = addHouse(chunk, chunkX, chunkY, chunkZ, seed,
                    houseX, houseZ, reservedTreeSites, minX, minZ);
                const int64_t doorX = centerX + house.first;
                const int64_t doorZ = centerZ + house.second + 5;
                for (int yOffset = 1; yOffset <= 2; ++yOffset) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ,
                        doorX, houseBaseY + yOffset, doorZ, 0);
                }
                const int detourDirection = doorX < centerX ? -1 : 1;
                const int64_t detourX = doorX + detourDirection * 6;
                const std::array<std::pair<int64_t, int64_t>, 4> corners{{
                    { centerX, centerZ }, { detourX, centerZ },
                    { detourX, doorZ }, { doorX, doorZ }
                }};
                for (size_t corner = 1; corner < corners.size(); ++corner) {
                    int64_t pathX = corners[corner - 1].first;
                    int64_t pathZ = corners[corner - 1].second;
                    while (pathX != corners[corner].first || pathZ != corners[corner].second) {
                        if (pathX != corners[corner].first) {
                            pathX += corners[corner].first > pathX ? 1 : -1;
                        } else {
                            pathZ += corners[corner].second > pathZ ? 1 : -1;
                        }
                        const TerrainColumn pathColumn = getTerrainColumn(seed, pathX, pathZ);
                        const int y = pathColumn.surface < SEA_LEVEL ? SEA_LEVEL + 1 : pathColumn.surface;
                        reserveTreeSite(reservedTreeSites, minX, minZ, pathX, pathZ);
                        setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, pathX, y, pathZ, 9);
                        setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, pathX, y + 1, pathZ, 0);
                        setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, pathX, y + 2, pathZ, 0);
                    }
                }
            }
        }
    }
}

bool generateChunk(
    Chunk& chunk,
    int64_t chunkX,
    int64_t chunkY,
    int64_t chunkZ,
    int64_t seed,
    const std::shared_ptr<std::atomic_bool>& cancellation)
{
    if (cancellation == nullptr || cancellation->load()) return false;
    const int64_t minX = chunkX * 16;
    const int64_t minZ = chunkZ * 16;

    // Stage 1: build the solid base terrain and place ores only in stone.
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const int64_t worldX = minX + x;
            const int64_t worldZ = minZ + z;
            const TerrainColumn column = getTerrainColumn(seed, worldX, worldZ);
            for (int localY = 0; localY < 16; ++localY) {
                const int worldY = static_cast<int>(chunkY * 16 + localY);
                uint8_t block = worldY <= column.height ? 3 : 0;
                if (block == 3 && worldY >= 8 && worldY <= 76 &&
                    fbm3(seed + 1901, worldX * 0.13, worldY * 0.13, worldZ * 0.13, 2) < -0.53) {
                    block = 16;
                } else if (block == 3 && worldY >= 8 && worldY <= 52 &&
                    fbm3(seed + 2003, worldX * 0.115, worldY * 0.115, worldZ * 0.115, 2) < -0.61) {
                    block = 17;
                }
                chunk.setBlock(static_cast<uint8_t>(x), static_cast<uint8_t>(localY), static_cast<uint8_t>(z), block);
            }
        }
    }

    // Stage 2: carve rivers and caves before any surface material is placed.
    if (cancellation->load()) return false;
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const int64_t worldX = minX + x;
            const int64_t worldZ = minZ + z;
            const TerrainColumn column = getTerrainColumn(seed, worldX, worldZ);
            for (int localY = 0; localY < 16; ++localY) {
                const int worldY = static_cast<int>(chunkY * 16 + localY);
                const uint8_t block = chunk.getBlockId(
                    static_cast<uint8_t>(x), static_cast<uint8_t>(localY), static_cast<uint8_t>(z));
                if (column.river && worldY > column.surface && worldY <= column.height) {
                    chunk.setBlock(static_cast<uint8_t>(x), static_cast<uint8_t>(localY),
                        static_cast<uint8_t>(z), 0);
                    continue;
                }
                if (block == 3 && worldY > 4 && worldY < column.surface - 4 &&
                    (column.surface >= SEA_LEVEL || worldY <= SEA_LEVEL - 4)) {
                    const double tunnel = std::abs(fbm3(
                        seed + 1601, worldX * 0.047, worldY * 0.061, worldZ * 0.047, 3));
                    const double cheese = fbm3(
                        seed + 1709, worldX * 0.021, worldY * 0.028, worldZ * 0.021, 3);
                    if ((tunnel < 0.105 && std::abs(fbm3(
                        seed + 1801, worldX * 0.052, worldY * 0.067, worldZ * 0.052, 2)) < 0.28) ||
                        cheese > 0.68) {
                        chunk.setBlock(static_cast<uint8_t>(x), static_cast<uint8_t>(localY),
                            static_cast<uint8_t>(z), 0);
                    }
                }
            }
            if (column.surface < SEA_LEVEL) {
                for (int worldY = column.surface + 1; worldY <= SEA_LEVEL; ++worldY) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, worldX, worldY, worldZ, 10);
                }
            }
        }
    }

    // Stage 3: finish the surface only after all carving is complete.
    if (cancellation->load()) return false;
    for (int x = 0; x < 16; ++x) {
        for (int z = 0; z < 16; ++z) {
            const int64_t worldX = minX + x;
            const int64_t worldZ = minZ + z;
            const TerrainColumn column = getTerrainColumn(seed, worldX, worldZ);
            const bool shoreline = column.surface <= SEA_LEVEL + 1;
            const uint8_t topBlock = getSurfaceBlock(seed, worldX, worldZ, column);
            for (int depth = 0; depth <= 4; ++depth) {
                const int worldY = column.surface - depth;
                if (depth == 0) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, worldX, worldY, worldZ, topBlock);
                } else if (shoreline && depth <= 2) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, worldX, worldY, worldZ, topBlock);
                } else if (!shoreline) {
                    setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, worldX, worldY, worldZ, 1);
                }
            }
        }
    }

    // Stage 4: place deterministic structures and reserve their footprints.
    if (cancellation->load()) return false;
    std::array<std::array<bool, 24>, 24> reservedTreeSites{};
    addVillages(chunk, chunkX, chunkY, chunkZ, seed, reservedTreeSites);

    // Stage 5: place dry-land foliage and trees after structures.
    if (cancellation->load()) return false;
    for (int64_t x = minX - 4; x < minX + 20; ++x) {
        for (int64_t z = minZ - 4; z < minZ + 20; ++z) {
            const size_t reservedX = static_cast<size_t>(x - minX + 4);
            const size_t reservedZ = static_cast<size_t>(z - minZ + 4);
            if (reservedTreeSites[reservedX][reservedZ]) continue;
            const TerrainColumn column = getTerrainColumn(seed, x, z);
            if (column.surface < SEA_LEVEL + 2 || column.river ||
                column.biome != Biome::Meadow) continue;
            const uint8_t surfaceBlock = getSurfaceBlock(seed, x, z, column);
            if (surfaceBlock != 1 && surfaceBlock != 2) continue;
            const uint64_t accent = coordinateHash(seed + 1103, x, 0, z) % 1000;
            if (accent >= 28 || hasSteepNeighbor(seed, x, z, column)) continue;
            if (accent < 7) {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, x, column.surface + 1, z, 25);
            } else {
                setChunkWorldBlock(chunk, chunkX, chunkY, chunkZ, x, column.surface + 1, z, 26);
            }
        }
    }
    for (int64_t x = minX - 4; x < minX + 20; ++x) {
        for (int64_t z = minZ - 4; z < minZ + 20; ++z) {
            const size_t reservedX = static_cast<size_t>(x - minX + 4);
            const size_t reservedZ = static_cast<size_t>(z - minZ + 4);
            if (reservedTreeSites[reservedX][reservedZ]) continue;
            const TerrainColumn column = getTerrainColumn(seed, x, z);
            addTree(chunk, chunkX, chunkY, chunkZ, seed, x, z, column);
        }
    }
    return !cancellation->load();
}
}

std::pair<int64_t, int64_t> TerrainGenerator::findSafeSpawnColumn(
    int64_t seed, int64_t originX, int64_t originZ)
{
    for (int radius = 0; radius <= 2048; ++radius) {
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dz = -radius; dz <= radius; ++dz) {
                if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
                const int64_t x = originX + dx;
                const int64_t z = originZ + dz;
                const TerrainColumn column = getTerrainColumn(seed, x, z);
                if (column.surface < SEA_LEVEL + 2 || column.river ||
                    hasSteepNeighbor(seed, x, z, column)) continue;

                int treeProbability = 0;
                if (column.biome == Biome::OakForest) treeProbability = 115;
                if (column.biome == Biome::BirchForest) treeProbability = 92;
                if (column.biome == Biome::SpruceForest) treeProbability = 105;
                if (coordinateHash(seed + 997, x, 0, z) % 1000 <
                    static_cast<uint64_t>(treeProbability)) continue;
                return { x, z };
            }
        }
    }
    throw std::runtime_error("Unable to find a safe dry-land spawn column.");
}

void TerrainGenerator::generateFlatWorld(
    World* world,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    int renderDistance,
    int64_t seed,
    const std::filesystem::path& chunkSaveDirectory)
{
    if (world == nullptr || renderDistance < 0) return;
    std::filesystem::create_directories(chunkSaveDirectory);
    world->unloadChunksOutsideRadius(playerChunkX, playerChunkZ, renderDistance, chunkSaveDirectory);

    struct PendingColumn {
        int64_t x;
        int64_t z;
        int64_t distanceSquared;
    };
    std::vector<PendingColumn> columns;
    for (int64_t x = playerChunkX - renderDistance; x <= playerChunkX + renderDistance; ++x) {
        for (int64_t z = playerChunkZ - renderDistance; z <= playerChunkZ + renderDistance; ++z) {
            const int64_t dx = x - playerChunkX;
            const int64_t dz = z - playerChunkZ;
            const int64_t distanceSquared = dx * dx + dz * dz;
            if (distanceSquared <= static_cast<int64_t>(renderDistance) * renderDistance) {
                columns.push_back({ x, z, distanceSquared });
            }
        }
    }
    std::sort(columns.begin(), columns.end(), [](const PendingColumn& left, const PendingColumn& right) {
        if (left.distanceSquared != right.distanceSquared) return left.distanceSquared < right.distanceSquared;
        if (left.x != right.x) return left.x < right.x;
        return left.z < right.z;
    });

    constexpr std::array<int, 8> verticalPriority{ 3, 4, 2, 5, 1, 6, 0, -1 };
    size_t requests = 0;
    for (const PendingColumn& column : columns) {
        for (int chunkY : verticalPriority) {
            if (world->requestChunkGeneration(
                column.x,
                chunkY,
                column.z,
                seed,
                chunkSaveDirectory,
                column.distanceSquared)) {
                if (++requests >= kGenerationRequestsPerUpdate) return;
            }
        }
    }
}

bool TerrainGenerator::generateChunkData(
    Chunk& chunk,
    int64_t chunkX,
    int64_t chunkY,
    int64_t chunkZ,
    int64_t seed,
    const std::shared_ptr<std::atomic_bool>& cancellation)
{
    return generateChunk(chunk, chunkX, chunkY, chunkZ, seed, cancellation);
}
