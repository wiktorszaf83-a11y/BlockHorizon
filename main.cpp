#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>

#include <SFML/Window.hpp>
#include <SFML/Window/Mouse.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "generator.hpp"
#include "player.hpp"
#include "render.hpp"
#include "terrainConstants.hpp"
#include "world.hpp"

namespace {
bool findSafeSurfaceSpawn(
    World& world, int64_t originX, int64_t originZ,
    int64_t& spawnX, int64_t& spawnY, int64_t& spawnZ)
{
    for (int radius = 0; radius <= 8; ++radius) {
        for (int dx = -radius; dx <= radius; ++dx) {
            for (int dz = -radius; dz <= radius; ++dz) {
                if (std::max(std::abs(dx), std::abs(dz)) != radius) continue;
                const int64_t x = originX + dx;
                const int64_t z = originZ + dz;
                const int64_t chunkX = x >> 4;
                const int64_t chunkZ = z >> 4;
                bool columnLoaded = true;
                for (int64_t chunkY = -1; chunkY <= 6; ++chunkY) {
                    if (!world.hasChunk(chunkX, chunkY, chunkZ)) {
                        columnLoaded = false;
                        break;
                    }
                }
                if (!columnLoaded) continue;

                for (int64_t y = 109; y > SEA_LEVEL; --y) {
                    const uint8_t block = world.getBlockWorldId(x, y, z);
                    if (block != 1 && block != 2 && block != 7 && block != 9) continue;
                    if (world.isBlockSolidAt(x, y + 1, z) || world.isBlockSolidAt(x, y + 2, z)) continue;
                    spawnX = x;
                    spawnY = y;
                    spawnZ = z;
                    return true;
                }
            }
        }
    }
    return false;
}

bool isSafeSavedSpawn(const World& world, float x, float feetY, float z)
{
    constexpr float epsilon = 0.0001f;
    const int64_t groundY = static_cast<int64_t>(std::floor(feetY)) - 1;
    if (groundY <= SEA_LEVEL) return false;

    const int64_t minX = static_cast<int64_t>(std::floor(x - Player::Width * 0.5f + epsilon));
    const int64_t maxX = static_cast<int64_t>(std::floor(x + Player::Width * 0.5f - epsilon));
    const int64_t minZ = static_cast<int64_t>(std::floor(z - Player::Width * 0.5f + epsilon));
    const int64_t maxZ = static_cast<int64_t>(std::floor(z + Player::Width * 0.5f - epsilon));
    const int64_t minY = static_cast<int64_t>(std::floor(feetY + epsilon));
    const int64_t maxY = static_cast<int64_t>(std::floor(feetY + Player::Height - epsilon));

    for (int64_t blockX = minX; blockX <= maxX; ++blockX) {
        for (int64_t blockZ = minZ; blockZ <= maxZ; ++blockZ) {
            const uint8_t ground = world.getBlockWorldId(blockX, groundY, blockZ);
            if (ground != 1 && ground != 2 && ground != 3 && ground != 4 &&
                ground != 7 && ground != 9 && ground != 24) return false;
            for (int64_t blockY = minY; blockY <= maxY; ++blockY) {
                if (world.isBlockSolidAt(blockX, blockY, blockZ)) return false;
            }
        }
    }
    return true;
}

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

enum class GameState { MainMenu, PlaySubMenu, Playing, PauseMenu, SettingsMenu };
enum class ButtonAction {
    Play, Exit, NewWorld, LoadWorld, Back, Resume, SaveAndExit, SavedWorld,
    Settings, DecreaseRenderDistance, IncreaseRenderDistance
};

struct Rect {
    float x;
    float y;
    float width;
    float height;

    bool contains(float pointX, float pointY) const {
        return pointX >= x && pointX <= x + width && pointY >= y && pointY <= y + height;
    }
};

struct ButtonHit {
    Rect bounds;
    ButtonAction action;
    size_t index = 0;
};

struct SavedWorld {
    std::filesystem::path directory;
    WorldSaveMetadata metadata;
};

void appendQuad(
    std::vector<UiVertex>& vertices,
    const Rect& bounds,
    std::array<uint8_t, 4> color,
    float u0 = 127.5f / 128.0f,
    float v0 = 63.5f / 64.0f,
    float u1 = 127.5f / 128.0f,
    float v1 = 63.5f / 64.0f) {
    const UiVertex topLeft{ bounds.x, bounds.y, u0, v0, color[0], color[1], color[2], color[3] };
    const UiVertex topRight{ bounds.x + bounds.width, bounds.y, u1, v0, color[0], color[1], color[2], color[3] };
    const UiVertex bottomRight{
        bounds.x + bounds.width, bounds.y + bounds.height, u1, v1, color[0], color[1], color[2], color[3] };
    const UiVertex bottomLeft{ bounds.x, bounds.y + bounds.height, u0, v1, color[0], color[1], color[2], color[3] };
    vertices.insert(vertices.end(), { topLeft, topRight, bottomRight, bottomRight, bottomLeft, topLeft });
}

void appendText(
    std::vector<UiVertex>& vertices,
    const std::string& text,
    float x,
    float y,
    float scale,
    std::array<uint8_t, 4> color) {
    for (unsigned char character : text) {
        if (character >= 128) character = '?';
        const float u0 = (static_cast<float>(character % 16 * 8) + 0.5f) / 128.0f;
        const float v0 = (static_cast<float>(character / 16 * 8) + 0.5f) / 64.0f;
        const float u1 = (static_cast<float>(character % 16 * 8) + 7.5f) / 128.0f;
        const float v1 = (static_cast<float>(character / 16 * 8) + 7.5f) / 64.0f;
        appendQuad(vertices, { x, y, 8.0f * scale, 8.0f * scale }, color, u0, v0, u1, v1);
        x += 8.0f * scale;
    }
}

void centeredText(
    std::vector<UiVertex>& vertices,
    const std::string& text,
    float centerX,
    float y,
    float scale,
    std::array<uint8_t, 4> color) {
    appendText(vertices, text, centerX - static_cast<float>(text.size()) * 8.0f * scale * 0.5f, y, scale, color);
}

void addButton(
    std::vector<UiVertex>& vertices,
    std::vector<ButtonHit>& hitTargets,
    const Rect& bounds,
    const std::string& label,
    float scale,
    ButtonAction action,
    float mouseX,
    float mouseY,
    size_t index = 0) {
    const bool hovered = bounds.contains(mouseX, mouseY);
    appendQuad(vertices, bounds, hovered ?
        std::array<uint8_t, 4>{ 37, 91, 101, 245 } :
        std::array<uint8_t, 4>{ 28, 54, 68, 238 });
    const std::array<uint8_t, 4> accent = hovered ?
        std::array<uint8_t, 4>{ 94, 224, 190, 255 } :
        std::array<uint8_t, 4>{ 77, 156, 149, 255 };
    appendQuad(vertices, { bounds.x, bounds.y, 5.0f, bounds.height }, accent);
    centeredText(vertices, label, bounds.x + bounds.width * 0.5f,
        bounds.y + (bounds.height - 8.0f * scale) * 0.5f, scale, { 241, 245, 233, 255 });
    hitTargets.push_back({ bounds, action, index });
}

void buildMenu(
    GameState state,
    bool showingSavedWorlds,
    const std::vector<SavedWorld>& savedWorlds,
    size_t& listOffset,
    const std::string& status,
    int renderDistance,
    uint32_t width,
    uint32_t height,
    float mouseX,
    float mouseY,
    std::vector<UiVertex>& vertices,
    std::vector<ButtonHit>& hitTargets) {
    vertices.clear();
    hitTargets.clear();
    if (state == GameState::Playing) return;
    const float screenWidth = static_cast<float>(width);
    const float screenHeight = static_cast<float>(height);
    appendQuad(vertices, { 0.0f, 0.0f, screenWidth, screenHeight }, { 11, 23, 35, 245 });
    appendQuad(vertices, { 0.0f, screenHeight * 0.69f, screenWidth, screenHeight * 0.31f },
        { 14, 38, 43, 230 });
    const float centerX = screenWidth * 0.5f;
    const float panelWidth = std::max(0.0f, std::min(780.0f, screenWidth - 48.0f));
    appendQuad(vertices, { centerX - panelWidth * 0.5f, 70.0f, panelWidth, screenHeight - 140.0f },
        { 18, 35, 48, 225 });
    appendQuad(vertices, { centerX - panelWidth * 0.5f, 70.0f, panelWidth, 4.0f }, { 70, 177, 154, 255 });

    if (state == GameState::MainMenu) {
        centeredText(vertices, "BlockHorizon", centerX, 174.0f, 5.0f, { 236, 201, 111, 255 });
        centeredText(vertices, "Build your own horizon", centerX, 258.0f, 2.0f, { 173, 194, 193, 255 });
        addButton(vertices, hitTargets, { centerX - 190.0f, 410.0f, 380.0f, 68.0f },
            "Graj", 2.5f, ButtonAction::Play, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 190.0f, 500.0f, 380.0f, 68.0f },
            "Ustawienia", 2.2f, ButtonAction::Settings, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 190.0f, 590.0f, 380.0f, 68.0f },
            "Wyjdz", 2.5f, ButtonAction::Exit, mouseX, mouseY);
    } else if (state == GameState::PlaySubMenu && !showingSavedWorlds) {
        centeredText(vertices, "Wybierz swiat", centerX, 145.0f, 3.5f, { 236, 201, 111, 255 });
        addButton(vertices, hitTargets, { centerX - 250.0f, 320.0f, 500.0f, 68.0f },
            "Nowa gra", 2.5f, ButtonAction::NewWorld, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 250.0f, 410.0f, 500.0f, 68.0f },
            "Wczytaj swiat", 2.5f, ButtonAction::LoadWorld, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 250.0f, 500.0f, 500.0f, 68.0f },
            "Wstecz", 2.5f, ButtonAction::Back, mouseX, mouseY);
    } else if (state == GameState::PlaySubMenu) {
        centeredText(vertices, "Wczytaj swiat", centerX, 120.0f, 3.5f, { 236, 201, 111, 255 });
        const size_t maxVisible = std::max<size_t>(1, static_cast<size_t>(
            std::max(1.0f, (screenHeight - 360.0f) / 62.0f)));
        if (listOffset + maxVisible > savedWorlds.size()) {
            listOffset = savedWorlds.size() > maxVisible ? savedWorlds.size() - maxVisible : 0;
        }
        const size_t end = std::min(savedWorlds.size(), listOffset + maxVisible);
        float y = 205.0f;
        for (size_t index = listOffset; index < end; ++index, y += 62.0f) {
            const std::string& label = savedWorlds[index].metadata.name;
            addButton(vertices, hitTargets, { centerX - 300.0f, y, 600.0f, 50.0f },
                label, 1.8f, ButtonAction::SavedWorld, mouseX, mouseY, index);
        }
        if (savedWorlds.empty()) {
            centeredText(vertices, "No saved worlds", centerX, 270.0f, 2.0f, { 173, 194, 193, 255 });
        }
        addButton(vertices, hitTargets, { centerX - 150.0f, screenHeight - 115.0f, 300.0f, 58.0f },
            "Wstecz", 2.2f, ButtonAction::Back, mouseX, mouseY);
    } else if (state == GameState::PauseMenu) {
        centeredText(vertices, "Pauza", centerX, 180.0f, 4.0f, { 236, 201, 111, 255 });
        addButton(vertices, hitTargets, { centerX - 255.0f, 370.0f, 510.0f, 66.0f },
            "Resume", 2.2f, ButtonAction::Resume, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 255.0f, 460.0f, 510.0f, 66.0f },
            "Save & Exit to Menu", 2.0f, ButtonAction::SaveAndExit, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 255.0f, 550.0f, 510.0f, 66.0f },
            "Ustawienia", 2.2f, ButtonAction::Settings, mouseX, mouseY);
    } else if (state == GameState::SettingsMenu) {
        centeredText(vertices, "Ustawienia", centerX, 170.0f, 4.0f, { 236, 201, 111, 255 });
        centeredText(vertices, "Render Distance", centerX, 300.0f, 2.5f, { 173, 194, 193, 255 });
        centeredText(vertices, std::to_string(renderDistance) + " chunks", centerX, 355.0f,
            2.5f, { 241, 245, 233, 255 });
        addButton(vertices, hitTargets, { centerX - 190.0f, 425.0f, 120.0f, 64.0f },
            "-", 3.0f, ButtonAction::DecreaseRenderDistance, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX + 70.0f, 425.0f, 120.0f, 64.0f },
            "+", 3.0f, ButtonAction::IncreaseRenderDistance, mouseX, mouseY);
        addButton(vertices, hitTargets, { centerX - 150.0f, 570.0f, 300.0f, 60.0f },
            "Wstecz", 2.2f, ButtonAction::Back, mouseX, mouseY);
    }

    if (!status.empty()) {
        const float maximumWidth = std::max(0.0f, screenWidth - 40.0f);
        const size_t maxCharacters = static_cast<size_t>(maximumWidth / 12.0f);
        const std::string visibleStatus = status.substr(0, maxCharacters);
        centeredText(vertices, visibleStatus, centerX, screenHeight - 42.0f, 1.5f, { 255, 139, 120, 255 });
    }
}

std::string timestampNow() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm localTime{};
    localtime_s(&localTime, &time);
    std::ostringstream result;
    result << std::put_time(&localTime, "%Y-%m-%d %H:%M:%S");
    return result.str();
}

std::string makeWorldFolderName() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t time = std::chrono::system_clock::to_time_t(now);
    std::tm localTime{};
    localtime_s(&localTime, &time);
    std::ostringstream result;
    result << "World_" << std::put_time(&localTime, "%Y%m%d_%H%M%S");
    return result.str();
}

int64_t randomWorldSeed() {
    std::random_device random;
    std::seed_seq seed{ random(), random(), random(), random(),
        static_cast<unsigned int>(std::chrono::steady_clock::now().time_since_epoch().count()) };
    std::mt19937_64 generator(seed);
    return static_cast<int64_t>(generator());
}

std::vector<SavedWorld> discoverWorlds(const std::filesystem::path& saveRoot) {
    std::filesystem::create_directories(saveRoot);
    std::vector<SavedWorld> worlds;
    for (const auto& entry : std::filesystem::directory_iterator(saveRoot)) {
        if (!entry.is_directory() || !std::filesystem::exists(entry.path() / "world.dat")) continue;
        try {
            worlds.push_back({ entry.path(), World::loadMetadata(entry.path()) });
        } catch (const std::exception& error) {
            std::cerr << "Skipping invalid world save " << entry.path().string() << ": " << error.what() << '\n';
        }
    }
    std::sort(worlds.begin(), worlds.end(), [](const SavedWorld& left, const SavedWorld& right) {
        return left.metadata.timestamp > right.metadata.timestamp;
    });
    return worlds;
}

int loadRenderDistance(const std::filesystem::path& settingsPath) {
    constexpr int defaultRenderDistance = 10;
    std::ifstream settings(settingsPath);
    if (!settings) {
        if (std::filesystem::exists(settingsPath)) {
            throw std::runtime_error("Unable to read settings file: " + settingsPath.string());
        }
        return defaultRenderDistance;
    }

    std::string line;
    while (std::getline(settings, line)) {
        constexpr char key[] = "render_distance=";
        if (line.rfind(key, 0) != 0) continue;
        const std::string value = line.substr(sizeof(key) - 1);
        size_t parsedLength = 0;
        const int distance = std::stoi(value, &parsedLength);
        if (parsedLength != value.size() || distance < 4 || distance > 24) {
            throw std::runtime_error("Render distance in settings.cfg must be between 4 and 24.");
        }
        return distance;
    }
    return defaultRenderDistance;
}

void saveRenderDistance(const std::filesystem::path& settingsPath, int renderDistance) {
    std::filesystem::create_directories(settingsPath.parent_path());
    std::ofstream settings(settingsPath, std::ios::trunc);
    if (!settings) throw std::runtime_error("Unable to write settings file: " + settingsPath.string());
    settings << "render_distance=" << renderDistance << '\n';
    if (!settings) throw std::runtime_error("Unable to finish settings file: " + settingsPath.string());
}
}

int main() {
    try {
        const std::filesystem::path settingsPath =
            std::filesystem::current_path() / "BlockHorizon" / "settings.cfg";
        int renderDistance = loadRenderDistance(settingsPath);
        sf::Window window(
            sf::VideoMode({ 1600, 900 }),
            "BlockHorizon",
            sf::Style::Default);
        window.setMouseCursorVisible(true);
        enableMinimizeButton(window);

        Player player(0.0f, 100.0f, 0.0f);
        WorldSaveMetadata activeMetadata;
        std::filesystem::path activeWorldDirectory;
        const std::filesystem::path saveRoot = std::filesystem::current_path() / "BlockHorizon" / "saves";
        std::unique_ptr<World> world;
        bool spawnInitialized = false;
        bool needsSurfaceSpawn = false;
        bool rightMouseLook = false;
        bool showingSavedWorlds = false;
        size_t savedWorldOffset = 0;
        std::vector<SavedWorld> savedWorlds;
        std::string statusMessage;
        GameState state = GameState::MainMenu;
        GameState settingsReturnState = GameState::MainMenu;

        VulkanRenderer renderer;
        const sf::Vector2u initialSize = window.getSize();
        renderer.initialize(window.getNativeHandle(), initialSize.x, initialSize.y);

        auto updateMetadata = [&] {
            activeMetadata.playerX = player.camera.x;
            activeMetadata.playerY = player.getFeetY();
            activeMetadata.playerZ = player.camera.z;
            activeMetadata.cameraYaw = player.camera.yaw;
            activeMetadata.cameraPitch = player.camera.pitch;
            activeMetadata.timestamp = timestampNow();
        };
        auto saveActiveWorld = [&] {
            if (world == nullptr) return;
            world->rethrowWorkerError();
            updateMetadata();
            world->save(activeWorldDirectory, activeMetadata);
        };
        auto enterWorld = [&](const WorldSaveMetadata& metadata, const std::filesystem::path& directory, bool isNew) {
            if (!isNew && !std::filesystem::is_directory(directory / "chunks")) {
                throw std::runtime_error("World save is missing its chunks directory: " + directory.string());
            }
            activeMetadata = metadata;
            activeWorldDirectory = directory;
            world = std::make_unique<World>();
            player.setPose(
                metadata.playerX,
                static_cast<float>(SEA_LEVEL + 40),
                metadata.playerZ,
                metadata.cameraYaw,
                metadata.cameraPitch);
            spawnInitialized = false;
            needsSurfaceSpawn = isNew;
            if (isNew) world->save(directory, activeMetadata);
            state = GameState::Playing;
            showingSavedWorlds = false;
            statusMessage.clear();
            window.setTitle("BlockHorizon");
        };

        sf::Vector2u size = window.getSize();
        std::vector<UiVertex> uiVertices;
        std::vector<ButtonHit> hitTargets;
        auto mousePosition = sf::Mouse::getPosition(window);
        buildMenu(state, showingSavedWorlds, savedWorlds, savedWorldOffset, statusMessage, renderDistance,
            size.x, size.y, static_cast<float>(mousePosition.x), static_cast<float>(mousePosition.y),
            uiVertices, hitTargets);
        auto previousFrameTime = std::chrono::steady_clock::now();
        auto nextChunkStreamingUpdate = previousFrameTime;

        while (window.isOpen()) {
            bool stateChanged = false;
            while (const auto event = window.pollEvent()) {
                if (event->is<sf::Event::Closed>()) {
                    if (world != nullptr) {
                        try {
                            saveActiveWorld();
                        } catch (const std::exception& error) {
                            std::cerr << "Unable to save world while closing: " << error.what() << '\n';
                        }
                    }
                    window.close();
                }
                if (const auto* keyPressed = event->getIf<sf::Event::KeyPressed>()) {
                    if (keyPressed->code == sf::Keyboard::Key::Escape) {
                        if (state == GameState::Playing) {
                            state = GameState::PauseMenu;
                            rightMouseLook = false;
                            stateChanged = true;
                        } else if (state == GameState::PauseMenu) {
                            state = GameState::Playing;
                            stateChanged = true;
                        } else if (state == GameState::SettingsMenu) {
                            state = settingsReturnState;
                            stateChanged = true;
                        }
                    }
                    if (keyPressed->code == sf::Keyboard::Key::F && state == GameState::Playing) {
                        player.toggleFreeFly();
                    }
                }
                if (const auto* mousePressed = event->getIf<sf::Event::MouseButtonPressed>()) {
                    if (state == GameState::Playing && mousePressed->button == sf::Mouse::Button::Right) {
                        rightMouseLook = true;
                        mousePosition = mousePressed->position;
                    } else if ((state == GameState::MainMenu || state == GameState::PlaySubMenu ||
                        state == GameState::PauseMenu || state == GameState::SettingsMenu) &&
                        mousePressed->button == sf::Mouse::Button::Left) {
                        for (const ButtonHit& hit : hitTargets) {
                            if (!hit.bounds.contains(
                                static_cast<float>(mousePressed->position.x),
                                static_cast<float>(mousePressed->position.y))) continue;
                            try {
                                switch (hit.action) {
                                case ButtonAction::Play:
                                    state = GameState::PlaySubMenu;
                                    showingSavedWorlds = false;
                                    statusMessage.clear();
                                    stateChanged = true;
                                    break;
                                case ButtonAction::Exit:
                                    window.close();
                                    break;
                                case ButtonAction::NewWorld: {
                                    std::string folderName = makeWorldFolderName();
                                    std::filesystem::path directory = saveRoot / folderName;
                                    for (unsigned int suffix = 2; std::filesystem::exists(directory); ++suffix) {
                                        directory = saveRoot / (folderName + "_" + std::to_string(suffix));
                                    }
                                    WorldSaveMetadata metadata;
                                    metadata.name = directory.filename().string();
                                    metadata.seed = randomWorldSeed();
                                    metadata.timestamp = timestampNow();
                                    const auto spawnColumn = TerrainGenerator::findSafeSpawnColumn(
                                        metadata.seed, 0, 0);
                                    metadata.playerX = static_cast<float>(spawnColumn.first) + 0.5f;
                                    metadata.playerZ = static_cast<float>(spawnColumn.second) + 0.5f;
                                    enterWorld(metadata, directory, true);
                                    stateChanged = true;
                                    break;
                                }
                                case ButtonAction::LoadWorld:
                                    savedWorlds = discoverWorlds(saveRoot);
                                    savedWorldOffset = 0;
                                    showingSavedWorlds = true;
                                    statusMessage.clear();
                                    stateChanged = true;
                                    break;
                                case ButtonAction::Back:
                                    if (state == GameState::SettingsMenu) {
                                        state = settingsReturnState;
                                    } else if (showingSavedWorlds) {
                                        showingSavedWorlds = false;
                                    } else {
                                        state = GameState::MainMenu;
                                    }
                                    statusMessage.clear();
                                    stateChanged = true;
                                    break;
                                case ButtonAction::Settings:
                                    settingsReturnState = state;
                                    state = GameState::SettingsMenu;
                                    statusMessage.clear();
                                    stateChanged = true;
                                    break;
                                case ButtonAction::DecreaseRenderDistance:
                                case ButtonAction::IncreaseRenderDistance: {
                                    const int adjustment =
                                        hit.action == ButtonAction::DecreaseRenderDistance ? -1 : 1;
                                    const int updatedDistance = std::clamp(renderDistance + adjustment, 4, 24);
                                    if (updatedDistance != renderDistance) {
                                        saveRenderDistance(settingsPath, updatedDistance);
                                        renderDistance = updatedDistance;
                                        if (world != nullptr) {
                                            TerrainGenerator::generateFlatWorld(
                                                world.get(),
                                                player.getChunkX(),
                                                player.getChunkZ(),
                                                renderDistance,
                                                activeMetadata.seed,
                                                activeWorldDirectory / "chunks");
                                        }
                                        statusMessage.clear();
                                    }
                                    stateChanged = true;
                                    break;
                                }
                                case ButtonAction::Resume:
                                    state = GameState::Playing;
                                    statusMessage.clear();
                                    stateChanged = true;
                                    break;
                                case ButtonAction::SaveAndExit:
                                    saveActiveWorld();
                                    world.reset();
                                    state = GameState::MainMenu;
                                    statusMessage.clear();
                                    window.setTitle("BlockHorizon");
                                    stateChanged = true;
                                    break;
                                case ButtonAction::SavedWorld:
                                    if (hit.index >= savedWorlds.size()) break;
                                    enterWorld(
                                        World::loadMetadata(savedWorlds[hit.index].directory),
                                        savedWorlds[hit.index].directory,
                                        false);
                                    stateChanged = true;
                                    break;
                                }
                            } catch (const std::exception& error) {
                                statusMessage = error.what();
                                std::cerr << "Menu action failed: " << error.what() << '\n';
                            }
                            break;
                        }
                    }
                }
                if (const auto* mouseReleased = event->getIf<sf::Event::MouseButtonReleased>()) {
                    if (mouseReleased->button == sf::Mouse::Button::Right) rightMouseLook = false;
                }
                if (const auto* wheel = event->getIf<sf::Event::MouseWheelScrolled>()) {
                    if (state == GameState::PlaySubMenu && showingSavedWorlds && !savedWorlds.empty()) {
                        if (wheel->delta < 0.0f) {
                            ++savedWorldOffset;
                        } else if (savedWorldOffset > 0) {
                            --savedWorldOffset;
                        }
                    }
                }
                if (event->is<sf::Event::FocusLost>()) rightMouseLook = false;
            }
            if (!window.isOpen()) break;

            if (state == GameState::Playing && world != nullptr) {
                world->rethrowWorkerError();
            }

            const auto currentFrameTime = std::chrono::steady_clock::now();
            const float deltaTime = std::min(
                std::chrono::duration<float>(currentFrameTime - previousFrameTime).count(),
                0.05f);
            previousFrameTime = currentFrameTime;

            size = window.getSize();
            if (rightMouseLook && state == GameState::Playing) {
                const sf::Vector2i currentMousePosition = sf::Mouse::getPosition(window);
                player.camera.updateMouseLook(currentMousePosition, mousePosition);
                mousePosition = currentMousePosition;
            }
            if (state == GameState::Playing && world != nullptr) {
                if (!spawnInitialized) {
                    bool spawnColumnLoaded = true;
                    for (int64_t chunkY = -1; chunkY <= 6; ++chunkY) {
                        if (!world->hasChunk(player.getChunkX(), chunkY, player.getChunkZ())) {
                            spawnColumnLoaded = false;
                            break;
                        }
                    }
                    if (spawnColumnLoaded) {
                        if (needsSurfaceSpawn ||
                            !isSafeSavedSpawn(*world, activeMetadata.playerX,
                                activeMetadata.playerY, activeMetadata.playerZ)) {
                            int64_t spawnX = 0;
                            int64_t spawnY = 0;
                            int64_t spawnZ = 0;
                            if (findSafeSurfaceSpawn(
                                *world,
                                static_cast<int64_t>(std::floor(player.camera.x)),
                                static_cast<int64_t>(std::floor(player.camera.z)),
                                spawnX, spawnY, spawnZ)) {
                                player.setPosition(
                                    static_cast<float>(spawnX) + 0.5f,
                                    static_cast<float>(spawnY) + 1.001f,
                                    static_cast<float>(spawnZ) + 0.5f);
                                needsSurfaceSpawn = false;
                                spawnInitialized = true;
                            }
                        } else {
                            player.setPose(
                                activeMetadata.playerX,
                                activeMetadata.playerY,
                                activeMetadata.playerZ,
                                activeMetadata.cameraYaw,
                                activeMetadata.cameraPitch);
                            spawnInitialized = true;
                        }
                    }
                }
                if (spawnInitialized) player.update(*world, deltaTime);
            }

            if (state == GameState::Playing && world != nullptr) {
                if (currentFrameTime >= nextChunkStreamingUpdate) {
                    TerrainGenerator::generateFlatWorld(
                        world.get(),
                        player.getChunkX(),
                        player.getChunkZ(),
                        renderDistance,
                        activeMetadata.seed,
                        activeWorldDirectory / "chunks");
                    nextChunkStreamingUpdate = currentFrameTime + std::chrono::milliseconds(50);
                }
                world->commitCompletedChunks(8);
                world->drainCompletedMeshBuilds(6);
                world->rethrowWorkerError();
            }

            mousePosition = sf::Mouse::getPosition(window);
            buildMenu(state, showingSavedWorlds, savedWorlds, savedWorldOffset, statusMessage, renderDistance,
                size.x, size.y, static_cast<float>(mousePosition.x), static_cast<float>(mousePosition.y),
                uiVertices, hitTargets);
            renderer.drawFrame(
                state == GameState::Playing ? world.get() : nullptr,
                player.camera,
                player.getChunkX(),
                player.getChunkZ(),
                renderDistance,
                size.x,
                size.y,
                uiVertices);
            const auto frameDuration = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<float>(1.0f / 120.0f));
            std::this_thread::sleep_until(currentFrameTime + frameDuration);
            (void)stateChanged;
        }

        renderer.waitIdle();
        world.reset();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "BlockHorizon failed: " << error.what() << '\n';
        return 1;
    }
}
