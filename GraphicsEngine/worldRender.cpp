#include "worldRender.hpp"
#include "world.hpp"
#include "chunk.hpp"
#include "world.hpp"
#include <SFML/OpenGL.hpp>
#include <SFML/Graphics/Color.hpp>
#include <cstddef>
#include "frustum.hpp"

// Funkcja przypisująca kolory do Twoich ID bloków z BlockRegistry
sf::Color getBlockColor(uint8_t blockId) {
    switch (blockId) {
    case 0: return sf::Color::Transparent;        // AirBlock
    case 1: return sf::Color(101, 67, 33);        // DirtBlock (Ciemny brązowy)
    case 2: return sf::Color(86, 176, 0);         // GrassBlock (Żywy zielony)
    case 3: return sf::Color(128, 128, 128);      // StoneBlock (Szary)
    case 4: return sf::Color(100, 100, 100);      // CobblestoneBlock (Ciemniejszy szary)
    case 5: return sf::Color::Transparent;        // Air
    case 6: return sf::Color(170, 142, 85);       // GrassPathBlock (Wydeptana ścieżka)
    case 7: return sf::Color(219, 209, 159);      // SandBlock (Piaskowy żółty)
    case 8: return sf::Color(164, 168, 184);      // ClayBlock (Jasny szaro-niebieski)
    case 9: return sf::Color(136, 126, 126);      // GravelBlock (Żwirowy)
    case 10: return sf::Color(35, 137, 218, 200); // WaterBlock (Niebieski, lekko przezroczysty)
    case 11: return sf::Color(207, 16, 32);       // LavaBlock (Gorąca czerwień)
    case 12: return sf::Color(63, 42, 20);        // WoodBlock (Ciemne drewno - pień)
    case 13: return sf::Color(34, 139, 34);       // LeavesBlock (Ciemnozielone liście)
    case 14: return sf::Color(101, 67, 33);       // FenceBlock (Kolor drewna)
    case 15: return sf::Color(133, 94, 66);       // Door (Jasne drewno)
        
    default: return sf::Color::Magenta; // Błąd / Brak koloru (Różowy, żeby od razu rzucał się w oczy!)
    }
}


void drawWorld(World* world, int64_t playerCX, int64_t playerCZ, int renderDistance) {
    if (world == nullptr) return;

    // 1. OBLICZAMY CO WIDZI KAMERA W TEJ KLATCE
    Frustum cameraFrustum;
    cameraFrustum.calculateFrustum();

    // 2. TWORZYMY ZMIENNĄ DO STATYSTYK (Żebyś widział różnicę)
    int chunksDrawn = 0;

    for (int64_t cx = playerCX - renderDistance; cx <= playerCX + renderDistance; ++cx) {
        for (int64_t cz = playerCZ - renderDistance; cz <= playerCZ + renderDistance; ++cz) {
            for (int cy = -1; cy < 6; ++cy) {

                // --- FRUSTUM CULLING (Magia optymalizacji!) ---
                // Obliczamy środek aktualnego chunka
                float chunkCenterX = (cx * 16.0f) + 8.0f;
                float chunkCenterY = (cy * 16.0f) + 8.0f;
                float chunkCenterZ = (cz * 16.0f) + 8.0f;

                // Promień chunka to ~13.85f
                if (!cameraFrustum.isSphereInFrustum(chunkCenterX, chunkCenterY, chunkCenterZ, 13.85f)) {
                    continue; // Chunk jest za nami lub daleko z boku - pomijamy CAŁE rysowanie!
                }

                Chunk* currentChunk = world->getChunkSafe(cx, cy, cz);
                if (currentChunk == nullptr || currentChunk->getIsAllAir()) continue;

                if (currentChunk->isDirty()) {
                    currentChunk->buildMesh(world);
                }

                const std::vector<Vertex>& mesh = currentChunk->getMesh();
                if (mesh.empty()) continue;

                chunksDrawn++; // Liczymy, ile chunków faktycznie trafia na ekran

                glPushMatrix();
                glTranslatef(cx * 16.0f, cy * 16.0f, cz * 16.0f);

                glBegin(GL_QUADS);
                for (size_t i = 0; i < mesh.size(); ++i) {
                    const Vertex& v = mesh[i];
                    glColor3ub(v.r, v.g, v.b);
                    glVertex3f(v.x, v.y, v.z);
                }
                glEnd();

                glPopMatrix();
            }
        }
    }
    Opcjonalnie: printf("Narysowano %d chunkow\n", chunksDrawn);
}