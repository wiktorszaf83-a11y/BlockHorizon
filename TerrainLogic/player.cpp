#include "player.hpp"
#include <cmath>
#include <cstdint>

Player::Player(float startX, float startY, float startZ) : camera(startX, startY, startZ) {}

int64_t Player::getChunkX() const {
    return static_cast<int64_t>(std::floor(camera.x)) >> 4;
}

int64_t Player::getChunkY() const {
    return static_cast<int64_t>(std::floor(camera.y)) >> 4;
}

int64_t Player::getChunkZ() const {
    return static_cast<int64_t>(std::floor(camera.z)) >> 4;
}
