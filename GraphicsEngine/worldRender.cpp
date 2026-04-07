#include "worldRender.hpp"
#include "world.hpp"
#include "chunk.hpp"
#include "world.hpp"
#include <SFML/OpenGL.hpp>
#include <SFML/Graphics/Color.hpp>
#include <cstddef>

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
    if (world == nullptr)
        return;

    // Przeszukujemy te same chunki, które wygenerował Twój TerrainGenerator
    for (int cx = playerCX - renderDistance; cx <= playerCX + renderDistance; ++cx) {
        for (int cz = playerCZ - renderDistance; cz <= playerCZ + renderDistance; ++cz) {
            for (int cy = -1; cy < 3; ++cy) {
                Chunk* chunk = world->getChunk(cx, cy, cz);
                if (chunk == nullptr || chunk->getIsAllAir())
                    continue;

                if (chunk->isDirty())
                    chunk->buildMesh();

                const auto& mesh = chunk->getMesh();
                if (mesh.empty())
                    continue;

                glPushMatrix();
                glTranslatef(cx * 16, cy * 16, cz * 16);

                glBegin(GL_QUADS);
                for (size_t i = 0; i < mesh.size(); ++i) {
                    const Vertex& vertex = mesh[i];
                    glColor3ub(vertex.r, vertex.g, vertex.b);
                    glVertex3f(vertex.x, vertex.y, vertex.z);
                }
                glEnd();

                glPopMatrix();
            }
        }
    }
}