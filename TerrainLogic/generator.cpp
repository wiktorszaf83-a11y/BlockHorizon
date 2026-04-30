#include "generator.hpp"
#include "world.hpp"
#include "chunk.hpp"
#include "FastNoiseLite.h"
#include <cmath>
#include <cstdlib> 

void TerrainGenerator::generateFlatWorld(World* world, int64_t playerCX, int64_t playerCZ, int renderDistance,int seed) {

    FastNoiseLite noise;
    noise.SetNoiseType(FastNoiseLite::NoiseType_Perlin);
	noise.SetSeed(seed);
    FastNoiseLite caveNoise;
    caveNoise.SetNoiseType(FastNoiseLite::NoiseType_OpenSimplex2);

    for (int64_t cx = playerCX - renderDistance; cx <= playerCX + renderDistance; ++cx) {
        for (int64_t cz = playerCZ - renderDistance; cz <= playerCZ + renderDistance; ++cz) {
            for (int cy = -1; cy < 6; ++cy) { // Generujemy od Y=-16 do Y=96

                if (world->hasChunk(cx, cy, cz)) continue;

                Chunk* newChunk = new Chunk(cx, cy, cz);

                // 1. PRÓBA WCZYTANIA Z DYSKU
                // Jeśli plik istnieje, loadFromFile ładuje bloki, a my robimy continue!
                if (newChunk->loadFromFile("saves/world1")) {
                    world->setChunk(cx, cy, cz, newChunk);
                    continue;
                }

                // 2. GENEROWANIE (Jeśli plik nie istniał)
                for (int x = 0; x < 16; ++x) {
                    for (int z = 0; z < 16; ++z) {

                        float globalX = (float)(cx * 16 + x);
                        float globalZ = (float)(cz * 16 + z);

                        // --- A. MAPA WYSOKOŚCI (Wzorowana na Twoim pomyśle) ---
                        float heightOffset = noise.GetNoise(globalX * 2.0f, globalZ * 2.0f) * 15.0f;
                        int32_t surfaceY = 64 + (int32_t)heightOffset; // Średnia wysokość to 64

                        for (int y = 0; y < 16; ++y) {
                            int32_t globalY = cy * 16 + y;
                            uint8_t block = 0; // Domyślnie powietrze

                            // --- B. WARSTWY TERENU ---
                            if (globalY == surfaceY) {
                                block = 2; // Trawa na samej górze
                            }
                            else if (globalY < surfaceY && globalY >= surfaceY - 4) {
                                block = 1; // 4 bloki Ziemi pod trawą
                            }
                            else if (globalY < surfaceY - 4) {
                                block = 3; // Kamień poniżej
                            }

                            // --- C. WODA (Jeśli jesteśmy poniżej 64 i nic tu nie wygenerowano) ---
                            if (block == 0 && globalY < 64) {
                                block = 10; // Woda! (Twoje ID 10)
                            }

                            // --- D. JASKINIE (Carvers) ---
                            // Wycinamy powietrze w kamieniu/ziemi na podstawie szumu 3D
                            if (block == 1 || block == 3) {
                                float caveVal = caveNoise.GetNoise(globalX*3.0f, globalY*3.0f, globalZ*3.0f);
                                if (caveVal > 0.4f) { // Im wyższa wartość, tym mniejsze jaskinie
                                    block = 0; // Wycinamy dziurę!
                                }
                            }

                            // --- E. RUDY (Tylko w pozostałym kamieniu) ---
                            if (block == 3) {
                                // Szansa 2% na węgiel, ale tylko głęboko (np. Y < 50)
                                if (globalY < 50 && (std::rand() % 100) < 2) {
                                    block = 4; // Zmień na rudę (użyłem Twojego ID Cobblestone jako testu rudy)
                                }
                            }

                            // Wstawiamy finalny blok do chunka
                            newChunk->setBlock(x, y, z, block);
                        }
                    }
                }

                // Zapisujemy wygenerowany chunk na dysk, żeby nie generować go drugi raz!
                newChunk->saveToFile("saves/world1");
                world->setChunk(cx, cy, cz, newChunk);
            }
        }
    }
}