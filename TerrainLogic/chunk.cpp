
#include <SFML/Graphics/Color.hpp>
#include <algorithm>
#include <cstdint>
#include <fstream>
#include <filesystem>

#include "chunk.hpp"
#include "worldRender.hpp"
#include "world.hpp"

Chunk::Chunk(int64_t x, int64_t y, int64_t z) : chunkX(x), chunkY(y), chunkZ(z) {
    isAllAir = true;
    nonAirBlockCount = 0;
    blocksArray = nullptr;
}

Chunk::Chunk(int64_t x, int64_t y, int64_t z, uint8_t noAirBlocksCount, uint8_t blocksIn[4096])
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

uint8_t Chunk::getBlock(uint16_t blockCoordinates) {
    if (blockCoordinates >= 4096 || isAllAir || blocksArray == nullptr)
        return 0;
    return blocksArray[blockCoordinates];
}

void Chunk::setBlock(uint8_t localx, uint8_t localy, uint8_t localz, uint8_t newBlockId) {
    uint16_t blockCordinates = localx + (localz * 16) + (localy * 256);
    if (blockCordinates >= 4096)
        return;

    uint8_t oldBlockId = getBlock(blockCordinates);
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

uint8_t Chunk::getBlockId(uint8_t localx, uint8_t localy, uint8_t localz) {
    if (blocksArray == nullptr) {
        return 0;
    }
    return blocksArray[localx + (localz * 16) + (localy * 256)];
}

void Chunk::buildMesh(World* world) {
    mesh.clear();
    if (isAllAir || blocksArray == nullptr) {
        dirty = false;
        return;
    }

    // POBIERAMY SĄSIADÓW RAZ (Ogromna oszczędność procesora)
    Chunk* neighborYP = world->getChunkSafe(chunkX, chunkY + 1, chunkZ);
    Chunk* neighborYM = world->getChunkSafe(chunkX, chunkY - 1, chunkZ);
    Chunk* neighborZP = world->getChunkSafe(chunkX, chunkY, chunkZ + 1);
    Chunk* neighborZM = world->getChunkSafe(chunkX, chunkY, chunkZ - 1);
    Chunk* neighborXP = world->getChunkSafe(chunkX + 1, chunkY, chunkZ);
    Chunk* neighborXM = world->getChunkSafe(chunkX - 1, chunkY, chunkZ);

    for (int x = 0; x < 16; ++x) {
        for (int y = 0; y < 16; ++y) {
            for (int z = 0; z < 16; ++z) {

                uint8_t blockId = getBlockId(x, y, z);
                if (blockId == 0) continue;

                sf::Color baseColor = getBlockColor(blockId);
                float gx = x, gy = y, gz = z;

                // --- GÓRNA ŚCIANKA (+Y) ---
                bool drawTop = false;
                if (y == 15) drawTop = (neighborYP == nullptr || neighborYP->getBlockId(x, 0, z) == 0);
                else         drawTop = (getBlockId(x, y + 1, z) == 0);

                if (drawTop) {
                    uint8_t r = std::min(255, baseColor.r + 20); uint8_t g = std::min(255, baseColor.g + 20); uint8_t b = std::min(255, baseColor.b + 20);
                    mesh.push_back({ gx, gy + 1, gz + 1, r, g, b }); mesh.push_back({ gx + 1, gy + 1, gz + 1, r, g, b });
                    mesh.push_back({ gx + 1, gy + 1, gz, r, g, b }); mesh.push_back({ gx, gy + 1, gz, r, g, b });
                }

                // --- DOLNA ŚCIANKA (-Y) ---
                bool drawBottom = false;
                if (y == 0) drawBottom = (neighborYM == nullptr || neighborYM->getBlockId(x, 15, z) == 0);
                else        drawBottom = (getBlockId(x, y - 1, z) == 0);

                if (drawBottom) {
                    uint8_t r = baseColor.r * 0.5f; uint8_t g = baseColor.g * 0.5f; uint8_t b = baseColor.b * 0.5f;
                    mesh.push_back({ gx, gy, gz, r, g, b }); mesh.push_back({ gx + 1, gy, gz, r, g, b });
                    mesh.push_back({ gx + 1, gy, gz + 1, r, g, b }); mesh.push_back({ gx, gy, gz + 1, r, g, b });
                }

                // --- PRZEDNIA ŚCIANKA (+Z) ---
                bool drawFront = false;
                if (z == 15) drawFront = (neighborZP == nullptr || neighborZP->getBlockId(x, y, 0) == 0);
                else         drawFront = (getBlockId(x, y, z + 1) == 0);

                if (drawFront) {
                    uint8_t r = baseColor.r * 0.8f; uint8_t g = baseColor.g * 0.8f; uint8_t b = baseColor.b * 0.8f;
                    mesh.push_back({ gx, gy, gz + 1, r, g, b }); mesh.push_back({ gx + 1, gy, gz + 1, r, g, b });
                    mesh.push_back({ gx + 1, gy + 1, gz + 1, r, g, b }); mesh.push_back({ gx, gy + 1, gz + 1, r, g, b });
                }

                // --- TYLNA ŚCIANKA (-Z) ---
                bool drawBack = false;
                if (z == 0) drawBack = (neighborZM == nullptr || neighborZM->getBlockId(x, y, 15) == 0);
                else        drawBack = (getBlockId(x, y, z - 1) == 0);

                if (drawBack) {
                    uint8_t r = baseColor.r * 0.8f; uint8_t g = baseColor.g * 0.8f; uint8_t b = baseColor.b * 0.8f;
                    mesh.push_back({ gx + 1, gy, gz, r, g, b }); mesh.push_back({ gx, gy, gz, r, g, b });
                    mesh.push_back({ gx, gy + 1, gz, r, g, b }); mesh.push_back({ gx + 1, gy + 1, gz, r, g, b });
                }

                // --- LEWA ŚCIANKA (-X) ---
                bool drawLeft = false;
                if (x == 0) drawLeft = (neighborXM == nullptr || neighborXM->getBlockId(15, y, z) == 0);
                else        drawLeft = (getBlockId(x - 1, y, z) == 0);

                if (drawLeft) {
                    uint8_t r = baseColor.r * 0.7f; uint8_t g = baseColor.g * 0.7f; uint8_t b = baseColor.b * 0.7f;
                    mesh.push_back({ gx, gy, gz, r, g, b }); mesh.push_back({ gx, gy, gz + 1, r, g, b });
                    mesh.push_back({ gx, gy + 1, gz + 1, r, g, b }); mesh.push_back({ gx, gy + 1, gz, r, g, b });
                }

                // --- PRAWA ŚCIANKA (+X) ---
                bool drawRight = false;
                if (x == 15) drawRight = (neighborXP == nullptr || neighborXP->getBlockId(0, y, z) == 0);
                else         drawRight = (getBlockId(x + 1, y, z) == 0);

                if (drawRight) {
                    uint8_t r = baseColor.r * 0.7f; uint8_t g = baseColor.g * 0.7f; uint8_t b = baseColor.b * 0.7f;
                    mesh.push_back({ gx + 1, gy, gz + 1, r, g, b }); mesh.push_back({ gx + 1, gy, gz, r, g, b });
                    mesh.push_back({ gx + 1, gy + 1, gz, r, g, b }); mesh.push_back({ gx + 1, gy + 1, gz + 1, r, g, b });
                }
            }
        }
    }
    dirty = false;
}

void Chunk::saveToFile(const std::string& saveFolder) {
    // Upewniamy się, że folder istnieje
    std::filesystem::create_directories(saveFolder);

    // Nazwa pliku np. "chunk_1_0_-2.bin"
    std::string filename = saveFolder + "/chunk_" + std::to_string(chunkX) + "_"
        + std::to_string(chunkY) + "_" + std::to_string(chunkZ) + ".bin";

    std::ofstream out(filename, std::ios::binary);
    if (!out) return;

    // Zapisujemy najpierw informację, czy chunk jest tylko powietrzem
    out.write(reinterpret_cast<const char*>(&isAllAir), sizeof(bool));

    // Jeśli nie jest powietrzem, zrzucamy całą tablicę bloków (4096 bajtów)
    if (!isAllAir && blocksArray != nullptr) {
        out.write(reinterpret_cast<const char*>(blocksArray), 4096);
    }
    out.close();
}

bool Chunk::loadFromFile(const std::string& saveFolder) {
    std::string filename = saveFolder + "/chunk_" + std::to_string(chunkX) + "_"
        + std::to_string(chunkY) + "_" + std::to_string(chunkZ) + ".bin";

    std::ifstream in(filename, std::ios::binary);
    if (!in) return false; // Plik nie istnieje - trzeba wygenerować teren!

    in.read(reinterpret_cast<char*>(&isAllAir), sizeof(bool));

    if (!isAllAir) {
        if (blocksArray == nullptr) blocksArray = new uint8_t[4096];
        in.read(reinterpret_cast<char*>(blocksArray), 4096);
        // Przeliczamy ile jest bloków (do zmiennej nonAirBlockCount)
        nonAirBlockCount = 0;
        for (int i = 0; i < 4096; i++) {
            if (blocksArray[i] != 0) nonAirBlockCount++;
        }
    }
    else {
        if (blocksArray != nullptr) {
            delete[] blocksArray;
            blocksArray = nullptr;
        }
        nonAirBlockCount = 0;
    }

    in.close();
    dirty = true; 
    return true;
}