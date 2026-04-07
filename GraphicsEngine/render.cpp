#include <SFML/OpenGL.hpp>
#include <SFML/Graphics.hpp>
#include <SFML/Window.hpp>
#include <cstdint>
#include <optional>


// Podłączamy nasze własne moduły!
#include "camera.hpp"
#include "generator.hpp"
#include "player.hpp"
#include "world.hpp"
#include "worldRender.hpp" // <-- Tu jest teraz deklaracja drawWorld(World*)

int main() {
    int64_t playerCX, playerCZ;
    // --- USTAWIENIA OKNA ---
    sf::ContextSettings settings;
    settings.depthBits = 24;
    sf::RenderWindow window(sf::VideoMode({1600, 900}), "Lepszy Minecraft - Bez Tekstur!");
    // window.setFramerateLimit(60);
    window.setMouseCursorVisible(false);
    
    // Konfiguracja kursora
    sf::Vector2i center(800, 450); 
    sf::Mouse::setPosition(center, window);

    // --- USTAWIENIA OPENGL ---
    glMatrixMode(GL_PROJECTION); 
    glLoadIdentity();
    glFrustum(-1.77f, 1.77f, -1.0f, 1.0f, 1.0f, 500.0f);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // --- LOGIKA ŚWIATA (Na pozycji X=0, Y=1, Z=5) ---
    World myWorld;
    // Generujemy płaski świat o promieniu 3 chunków (Siatka 7x7, czyli 112x112 bloków)

    Player player(0.0f, 68.0f, 0.0f);
    int renderDistance = 4;
    
    while (window.isOpen()) {
        // --- EVENT POLLING (Poprawiony pod SFML 3.0) ---
        while (const std::optional<sf::Event> event = window.pollEvent()) {
            if (event->is<sf::Event::Closed>()) {
                window.close();
            }
            if (const auto* keyPressed = event->getIf<sf::Event::KeyPressed>()) {
                if (keyPressed->code == sf::Keyboard::Key::Escape) {
                    window.close();
                }
            }
        }

        // --- 1. LOGIKA GRY ---
        sf::Vector2i mousePos = sf::Mouse::getPosition(window);
        player.camera.updateMouseLook(mousePos, center);
        sf::Mouse::setPosition(center, window);         
        player.camera.updateMovement();

        playerCX = player.getChunkX();
        playerCZ = player.getChunkZ();

        TerrainGenerator::generateFlatWorld(&myWorld, playerCX, playerCZ, renderDistance);

        // --- 2. RENDEROWANIE ---
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        player.camera.apply();
        // --- RYSUJEMY CAŁY ŚWIAT! ---
        // Zauważ, że przekazujemy wskaźnik do naszego świata!
        drawWorld(&myWorld, playerCX, playerCZ, renderDistance);

        window.display();
    }

    return 0;
}