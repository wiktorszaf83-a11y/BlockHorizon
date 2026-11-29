#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <SFML/Window.hpp>
#include <SFML/Window/Mouse.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>

#include "generator.hpp"
#include "player.hpp"
#include "render.hpp"
#include "world.hpp"

namespace {
void enableMinimizeButton(sf::Window& window) {
    const HWND handle = reinterpret_cast<HWND>(window.getNativeHandle());
    SetLastError(ERROR_SUCCESS);
    const LONG_PTR style = GetWindowLongPtrW(handle, GWL_STYLE);
    if (style == 0 && GetLastError() != ERROR_SUCCESS) {
        throw std::runtime_error("Unable to read the window style.");
    }

    SetLastError(ERROR_SUCCESS);
    if (SetWindowLongPtrW(handle, GWL_STYLE, style | WS_MINIMIZEBOX | WS_SYSMENU) == 0 &&
        GetLastError() != ERROR_SUCCESS) {
        throw std::runtime_error("Unable to enable the window minimize button.");
    }
    if (!SetWindowPos(
        handle,
        nullptr,
        0,
        0,
        0,
        0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED)) {
        throw std::runtime_error("Unable to refresh the window frame.");
    }
}
}

int main() {
    try {
        sf::Window window(
            sf::VideoMode({ 1600, 900 }),
            "BlockHorizon - Vulkan",
            sf::Style::Default);
        window.setMouseCursorVisible(true);
        enableMinimizeButton(window);

        Player player(0.0f, 68.0f, 0.0f);
        constexpr int renderDistance = 8;
        constexpr int64_t worldSeed = 8236;
        World world;
        VulkanRenderer renderer;
        const sf::Vector2u initialSize = window.getSize();
        renderer.initialize(window.getNativeHandle(), initialSize.x, initialSize.y);
        sf::Vector2i lastMousePosition = sf::Mouse::getPosition(window);
        bool rightMouseLook = false;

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
                if (const auto* mousePressed = event->getIf<sf::Event::MouseButtonPressed>()) {
                    if (mousePressed->button == sf::Mouse::Button::Right) {
                        rightMouseLook = true;
                        lastMousePosition = mousePressed->position;
                    }
                }
                if (const auto* mouseReleased = event->getIf<sf::Event::MouseButtonReleased>()) {
                    if (mouseReleased->button == sf::Mouse::Button::Right) rightMouseLook = false;
                }
                if (event->is<sf::Event::FocusLost>()) rightMouseLook = false;
            }
            if (!window.isOpen()) break;

            const auto currentFrameTime = std::chrono::steady_clock::now();
            const float deltaTime = std::min(
                std::chrono::duration<float>(currentFrameTime - previousFrameTime).count(),
                0.1f);
            previousFrameTime = currentFrameTime;

            const sf::Vector2u size = window.getSize();
            if (rightMouseLook) {
                const sf::Vector2i mousePosition = sf::Mouse::getPosition(window);
                player.camera.updateMouseLook(mousePosition, lastMousePosition);
                lastMousePosition = mousePosition;
            }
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