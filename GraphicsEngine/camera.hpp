#pragma once
#include <SFML/Window.hpp>
#include "math.hpp"

class Camera {
public:
    float x, y, z;
    float pitch, yaw;
    float speed;

    Camera(float startX, float startY, float startZ);

    void updateMouseLook(const sf::Vector2i& mousePos, const sf::Vector2i& center);
    void updateMovement(float deltaTime);
    Matrix4 viewProjection(float aspectRatio) const;
};