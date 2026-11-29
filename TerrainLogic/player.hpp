#pragma once
#include "camera.hpp"
#include <cstdint>

class World;

class Player {
public:
    static constexpr float Width = 0.6f;
    static constexpr float Height = 1.8f;
    static constexpr float EyeHeight = 1.62f;

    Camera camera;
    bool isGrounded = false;
    bool freeFly = false;

    Player(float startX, float feetY, float startZ);

    void update(World& world, float deltaTime);
    void setPosition(float x, float feetY, float z);
    void setPose(float x, float feetY, float z, float yaw, float pitch);
    float getFeetY() const;
    void toggleFreeFly();

    int64_t getChunkX() const;
    int64_t getChunkY() const;
    int64_t getChunkZ() const;

private:
    float verticalVelocity = 0.0f;
    bool jumpKeyWasPressed = false;
};