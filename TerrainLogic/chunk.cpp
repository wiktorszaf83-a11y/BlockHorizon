
#include <SFML/Graphics/Color.hpp>
#include <algorithm>
#include <cstdint>


#include "chunk.hpp"
#include "worldRender.hpp"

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

void Chunk::buildMesh() {
    mesh.clear();
    if (isAllAir || blocksArray == nullptr) {
        dirty = false;
        return;
    }

    for (int x = 0; x < 16; ++x) {
        for (int y = 0; y < 16; ++y) {
            for (int z = 0; z < 16; ++z) {
                
                uint8_t blockId = getBlockId(x, y, z);
                if (blockId == 0)
                    continue; // Ignorujemy powietrze

                // Pobieramy bazowy kolor bloku
                sf::Color baseColor = getBlockColor(blockId);
                float gx = x, gy = y, gz = z;

                // --- GÓRNA ŚCIANKA (+Y) ---
                if (y == 15 || getBlockId(x, y + 1, z) == 0) {
                    // Jasny kolor (światło pada z góry)
                    uint8_t r = std::min(255, baseColor.r + 20);
                    uint8_t g = std::min(255, baseColor.g + 20);
                    uint8_t b = std::min(255, baseColor.b + 20);

                    mesh.push_back({gx, gy + 1, gz + 1, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz + 1, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz, r, g, b});
                    mesh.push_back({gx, gy + 1, gz, r, g, b});
                }

                // --- DOLNA ŚCIANKA (-Y) ---
                if (y == 0 || getBlockId(x, y - 1, z) == 0) {
                    // Bardzo ciemny kolor (cień pod blokiem)
                    uint8_t r = baseColor.r * 0.5f;
                    uint8_t g = baseColor.g * 0.5f;
                    uint8_t b = baseColor.b * 0.5f;

                    mesh.push_back({gx, gy, gz, r, g, b});
                    mesh.push_back({gx + 1, gy, gz, r, g, b});
                    mesh.push_back({gx + 1, gy, gz + 1, r, g, b});
                    mesh.push_back({gx, gy, gz + 1, r, g, b});
                }

                // --- PRZEDNIA ŚCIANKA (+Z) ---
                if (z == 15 || getBlockId(x, y, z + 1) == 0) {
                    // Średni kolor boczny
                    uint8_t r = baseColor.r * 0.8f;
                    uint8_t g = baseColor.g * 0.8f;
                    uint8_t b = baseColor.b * 0.8f;

                    mesh.push_back({gx, gy, gz + 1, r, g, b});
                    mesh.push_back({gx + 1, gy, gz + 1, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz + 1, r, g, b});
                    mesh.push_back({gx, gy + 1, gz + 1, r, g, b});
                }

                // --- TYLNA ŚCIANKA (-Z) ---
                if (z == 0 || getBlockId(x, y, z - 1) == 0) {
                    uint8_t r = baseColor.r * 0.8f;
                    uint8_t g = baseColor.g * 0.8f;
                    uint8_t b = baseColor.b * 0.8f;

                    mesh.push_back({gx + 1, gy, gz, r, g, b});
                    mesh.push_back({gx, gy, gz, r, g, b});
                    mesh.push_back({gx, gy + 1, gz, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz, r, g, b});
                }

                // --- LEWA ŚCIANKA (-X) ---
                if (x == 0 || getBlockId(x - 1, y, z) == 0) {
                    // Lekko inny odcień dla boku, by uwydatnić krawędzie
                    uint8_t r = baseColor.r * 0.7f;
                    uint8_t g = baseColor.g * 0.7f;
                    uint8_t b = baseColor.b * 0.7f;

                    mesh.push_back({gx, gy, gz, r, g, b});
                    mesh.push_back({gx, gy, gz + 1, r, g, b});
                    mesh.push_back({gx, gy + 1, gz + 1, r, g, b});
                    mesh.push_back({gx, gy + 1, gz, r, g, b});
                }

                // --- PRAWA ŚCIANKA (+X) ---
                if (x == 15 || getBlockId(x + 1, y, z) == 0) {
                    uint8_t r = baseColor.r * 0.7f;
                    uint8_t g = baseColor.g * 0.7f;
                    uint8_t b = baseColor.b * 0.7f;

                    mesh.push_back({gx + 1, gy, gz + 1, r, g, b});
                    mesh.push_back({gx + 1, gy, gz, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz, r, g, b});
                    mesh.push_back({gx + 1, gy + 1, gz + 1, r, g, b});
                }
            }
        }
    }
    dirty = false;
}