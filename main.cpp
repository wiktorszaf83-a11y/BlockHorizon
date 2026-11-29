#include <SFML/Window.hpp>
#include <SFML/Window/Mouse.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <thread>

#include "generator.hpp"
#include "player.hpp"
#include "render.hpp"
#include "world.hpp"

int main() {
    try {
        sf::Window window(sf::VideoMode({ 1600, 900 }), "BlockHorizon - Vulkan");
        window.setMouseCursorVisible(false);

        Player player(0.0f, 68.0f, 0.0f);
        constexpr int renderDistance = 8;
        constexpr int worldSeed = 8236;
        World world;
        VulkanRenderer renderer;
        const sf::Vector2u initialSize = window.getSize();
        renderer.initialize(window.getNativeHandle(), initialSize.x, initialSize.y);
        const sf::Vector2i initialCenter(
            static_cast<int>(initialSize.x / 2),
            static_cast<int>(initialSize.y / 2));
        sf::Mouse::setPosition(initialCenter, window);

        std::atomic<int64_t> sharedPlayerChunkX{ 0 };
        std::atomic<int64_t> sharedPlayerChunkZ{ 0 };
        std::jthread terrainWorker([&](std::stop_token stopToken) {
            while (!stopToken.stop_requested()) {
                TerrainGenerator::generateFlatWorld(
                    &world,
                    sharedPlayerChunkX.load(),
                    sharedPlayerChunkZ.load(),
                    renderDistance,
                    worldSeed);
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
        });

        auto previousFrameTime = std::chrono::steady_clock::now();
        while (window.isOpen()) {
            while (const auto event = window.pollEvent()) {
                if (event->is<sf::Event::Closed>()) {
                    window.close();
                }
                if (const auto* keyPressed = event->getIf<sf::Event::KeyPressed>()) {
                    if (keyPressed->code == sf::Keyboard::Key::Escape) window.close();
                }
            }
            if (!window.isOpen()) break;

            const auto currentFrameTime = std::chrono::steady_clock::now();
            const float deltaTime = std::min(
                std::chrono::duration<float>(currentFrameTime - previousFrameTime).count(),
                0.1f);
            previousFrameTime = currentFrameTime;

            const sf::Vector2u size = window.getSize();
            const sf::Vector2i center(
                static_cast<int>(size.x / 2),
                static_cast<int>(size.y / 2));
            const sf::Vector2i mousePosition = sf::Mouse::getPosition(window);
            player.camera.updateMouseLook(mousePosition, center);
            sf::Mouse::setPosition(center, window);
            player.camera.updateMovement(deltaTime);

            const int64_t playerChunkX = player.getChunkX();
            const int64_t playerChunkZ = player.getChunkZ();
            sharedPlayerChunkX.store(playerChunkX);
            sharedPlayerChunkZ.store(playerChunkZ);

            if (size.x > 0 && size.y > 0) {
                renderer.drawFrame(
                    &world,
                    player.camera,
                    playerChunkX,
                    playerChunkZ,
                    renderDistance,
                    size.x,
                    size.y);
            } else {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            const auto frameDuration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<float>(1.0f / 120.0f));
            std::this_thread::sleep_until(currentFrameTime + frameDuration);
        }

        renderer.waitIdle();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "BlockHorizon failed: " << error.what() << '\n';
        return 1;
    }
}