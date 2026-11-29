#include "player.hpp"

#include "world.hpp"

#include <SFML/Window/Keyboard.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {
constexpr float Pi = 3.14159265358979323846f;
constexpr float CollisionEpsilon = 0.0001f;
constexpr float Gravity = 24.0f;
constexpr float JumpVelocity = 8.5f;
constexpr float TerminalVelocity = 50.0f;

int64_t blockCoordinate(float value)
{
    return static_cast<int64_t>(std::floor(value));
}
}

Player::Player(float startX, float feetY, float startZ)
    : camera(startX, feetY + EyeHeight, startZ)
{
}

void Player::setPosition(float x, float feetY, float z)
{
    camera.x = x;
    camera.y = feetY + EyeHeight;
    camera.z = z;
    verticalVelocity = 0.0f;
    isGrounded = false;
}

void Player::setPose(float x, float feetY, float z, float yaw, float pitch)
{
    setPosition(x, feetY, z);
    camera.yaw = yaw;
    camera.pitch = std::clamp(pitch, -89.0f, 89.0f);
}

float Player::getFeetY() const
{
    return camera.y - EyeHeight;
}

void Player::toggleFreeFly()
{
    freeFly = !freeFly;
    verticalVelocity = 0.0f;
    isGrounded = false;
}

void Player::update(World& world, float deltaTime)
{
    const float dt = std::clamp(deltaTime, 0.0f, 0.05f);
    if (freeFly) {
        camera.updateMovement(dt);
        return;
    }

    const float yawRadians = camera.yaw * Pi / 180.0f;
    const float forwardX = std::sin(yawRadians);
    const float forwardZ = -std::cos(yawRadians);
    const float rightX = std::cos(yawRadians);
    const float rightZ = std::sin(yawRadians);
    float moveX = 0.0f;
    float moveZ = 0.0f;

    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::W)) {
        moveX += forwardX;
        moveZ += forwardZ;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::S)) {
        moveX -= forwardX;
        moveZ -= forwardZ;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::D)) {
        moveX += rightX;
        moveZ += rightZ;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::A)) {
        moveX -= rightX;
        moveZ -= rightZ;
    }

    const float moveLength = std::sqrt(moveX * moveX + moveZ * moveZ);
    if (moveLength > 0.0f) {
        const float speed = sf::Keyboard::isKeyPressed(sf::Keyboard::Key::LShift) ? 8.0f : 5.0f;
        moveX = moveX / moveLength * speed * dt;
        moveZ = moveZ / moveLength * speed * dt;
    }

    const float feetY = camera.y - EyeHeight;
    const float halfWidth = Width * 0.5f;
    const bool jumpPressed = sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Space);
    if (jumpPressed && !jumpKeyWasPressed && isGrounded) {
        verticalVelocity = JumpVelocity;
        isGrounded = false;
    }
    jumpKeyWasPressed = jumpPressed;

    verticalVelocity = std::max(-TerminalVelocity, verticalVelocity - Gravity * dt);
    float nextFeetY = feetY + verticalVelocity * dt;
    const int64_t minX = blockCoordinate(camera.x - halfWidth + CollisionEpsilon);
    const int64_t maxX = blockCoordinate(camera.x + halfWidth - CollisionEpsilon);
    const int64_t minZ = blockCoordinate(camera.z - halfWidth + CollisionEpsilon);
    const int64_t maxZ = blockCoordinate(camera.z + halfWidth - CollisionEpsilon);
    bool verticalCollision = false;

    for (int64_t x = minX; x <= maxX; ++x) {
        for (int64_t z = minZ; z <= maxZ; ++z) {
            const int64_t minY = blockCoordinate(nextFeetY + CollisionEpsilon);
            const int64_t maxY = blockCoordinate(nextFeetY + Height - CollisionEpsilon);
            for (int64_t y = minY; y <= maxY; ++y) {
                if (!world.isBlockSolidAt(x, y, z)) continue;
                verticalCollision = true;
                if (verticalVelocity < 0.0f) {
                    nextFeetY = std::max(nextFeetY, static_cast<float>(y + 1) + CollisionEpsilon);
                } else if (verticalVelocity > 0.0f) {
                    nextFeetY = std::min(nextFeetY, static_cast<float>(y) - Height - CollisionEpsilon);
                }
            }
        }
    }

    if (verticalCollision) {
        if (verticalVelocity < 0.0f) isGrounded = true;
        verticalVelocity = 0.0f;
    } else {
        isGrounded = false;
    }

    auto collidesAt = [&world, halfWidth, nextFeetY](float centerX, float centerZ) {
        const int64_t fromX = blockCoordinate(centerX - halfWidth + CollisionEpsilon);
        const int64_t toX = blockCoordinate(centerX + halfWidth - CollisionEpsilon);
        const int64_t fromY = blockCoordinate(nextFeetY + CollisionEpsilon);
        const int64_t toY = blockCoordinate(nextFeetY + Height - CollisionEpsilon);
        const int64_t fromZ = blockCoordinate(centerZ - halfWidth + CollisionEpsilon);
        const int64_t toZ = blockCoordinate(centerZ + halfWidth - CollisionEpsilon);
        for (int64_t x = fromX; x <= toX; ++x) {
            for (int64_t y = fromY; y <= toY; ++y) {
                for (int64_t z = fromZ; z <= toZ; ++z) {
                    if (world.isBlockSolidAt(x, y, z)) return true;
                }
            }
        }
        return false;
    };

    float nextX = camera.x + moveX;
    if (moveX != 0.0f && collidesAt(nextX, camera.z)) {
        const int64_t fromX = blockCoordinate(nextX - halfWidth + CollisionEpsilon);
        const int64_t toX = blockCoordinate(nextX + halfWidth - CollisionEpsilon);
        const int64_t fromY = blockCoordinate(nextFeetY + CollisionEpsilon);
        const int64_t toY = blockCoordinate(nextFeetY + Height - CollisionEpsilon);
        const int64_t fromZ = blockCoordinate(camera.z - halfWidth + CollisionEpsilon);
        const int64_t toZ = blockCoordinate(camera.z + halfWidth - CollisionEpsilon);
        for (int64_t x = fromX; x <= toX; ++x) {
            for (int64_t y = fromY; y <= toY; ++y) {
                for (int64_t z = fromZ; z <= toZ; ++z) {
                    if (!world.isBlockSolidAt(x, y, z)) continue;
                    nextX = moveX > 0.0f
                        ? std::min(nextX, static_cast<float>(x) - halfWidth - CollisionEpsilon)
                        : std::max(nextX, static_cast<float>(x + 1) + halfWidth + CollisionEpsilon);
                }
            }
        }
    }
    camera.x = nextX;

    float nextZ = camera.z + moveZ;
    if (moveZ != 0.0f && collidesAt(camera.x, nextZ)) {
        const int64_t fromX = blockCoordinate(camera.x - halfWidth + CollisionEpsilon);
        const int64_t toX = blockCoordinate(camera.x + halfWidth - CollisionEpsilon);
        const int64_t fromY = blockCoordinate(nextFeetY + CollisionEpsilon);
        const int64_t toY = blockCoordinate(nextFeetY + Height - CollisionEpsilon);
        const int64_t fromZ = blockCoordinate(nextZ - halfWidth + CollisionEpsilon);
        const int64_t toZ = blockCoordinate(nextZ + halfWidth - CollisionEpsilon);
        for (int64_t x = fromX; x <= toX; ++x) {
            for (int64_t y = fromY; y <= toY; ++y) {
                for (int64_t z = fromZ; z <= toZ; ++z) {
                    if (!world.isBlockSolidAt(x, y, z)) continue;
                    nextZ = moveZ > 0.0f
                        ? std::min(nextZ, static_cast<float>(z) - halfWidth - CollisionEpsilon)
                        : std::max(nextZ, static_cast<float>(z + 1) + halfWidth + CollisionEpsilon);
                }
            }
        }
    }
    camera.z = nextZ;
    camera.y = nextFeetY + EyeHeight;
}

int64_t Player::getChunkX() const {
    return static_cast<int64_t>(std::floor(camera.x)) >> 4;
}

int64_t Player::getChunkY() const {
    return static_cast<int64_t>(std::floor(camera.y)) >> 4;
}

int64_t Player::getChunkZ() const {
    return static_cast<int64_t>(std::floor(camera.z)) >> 4;
}
