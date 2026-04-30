#include <SFML/OpenGL.hpp>
#include <SFML/Graphics.hpp>
#include <SFML/Window.hpp>
#include <cstdint>
#include <optional>

#include <thread> 
#include <atomic>  
#include <chrono>

#include "camera.hpp"
#include "generator.hpp"
#include "player.hpp"
#include "world.hpp"
#include "worldRender.hpp"

std::atomic<int64_t> sharedPlayerCX(0);
std::atomic<int64_t> sharedPlayerCZ(0);
std::atomic<bool> isGameRunning(true);

void terrainWorker(World* world, int renderDistance, int seed) {
    while (isGameRunning) {
        // Pobierz aktualną pozycję od głównego wątku
        int64_t pCX = sharedPlayerCX.load();
        int64_t pCZ = sharedPlayerCZ.load();

        // Generuj teren (zapisuj/odczytuj z dysku w tle!)
        TerrainGenerator::generateFlatWorld(world, pCX, pCZ, renderDistance, seed);

        // Odpocznij przez 50 milisekund, żeby nie spalić procesora (20 "tyknięć" na sekundę)
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

int main() {
    int64_t playerCX, playerCZ;
    // --- USTAWIENIA OKNA ---
    sf::ContextSettings settings;
    settings.depthBits = 24;
    sf::RenderWindow window(sf::VideoMode({1600, 900}), "Lepszy Minecraft - Bez Tekstur!");
    window.setFramerateLimit(120);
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

    Player player(0.0f, 68.0f, 0.0f);
    int renderDistance = 8;

    World myWorld;
    int seed = 8236;

    std::thread workerThread(terrainWorker, &myWorld, renderDistance, seed);

    while (window.isOpen()) {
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

        // --- 1. KAMERA ---
        sf::Vector2i mousePos = sf::Mouse::getPosition(window);
        player.camera.updateMouseLook(mousePos, center);
        sf::Mouse::setPosition(center, window);         
        player.camera.updateMovement();

        sharedPlayerCX.store(player.getChunkX());
        sharedPlayerCZ.store(player.getChunkZ());

 

        // --- 2. RENDEROWANIE ---
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        player.camera.apply();
        // --- RYSUJEMY CAŁY ŚWIAT! ---
        // Zauważ, że przekazujemy wskaźnik do naszego świata!
        drawWorld(&myWorld, player.getChunkX(), player.getChunkZ(), renderDistance);

        window.display();
    }

    // --- ZAMYKANIE GRY ---
    isGameRunning.store(false);
    if (workerThread.joinable()) {
        workerThread.join(); 
    }

    return 0;
}