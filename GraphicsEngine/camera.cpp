#include "camera.hpp"
#include <SFML/Window/Keyboard.hpp>
#include <SFML/OpenGL.hpp>
#include <cmath>

const float PI = 3.14159265f;

// Ustawiamy wartości początkowe
Camera::Camera(float startX, float startY, float startZ) {
    x = startX; y = startY; z = startZ;
    pitch = 0.0f; yaw = 0.0f;
    speed = 1.0f;
}

void Camera::updateMouseLook(const sf::Vector2i& mousePos, const sf::Vector2i& center) {
    float deltaX = mousePos.x - center.x;
    float deltaY = mousePos.y - center.y;
    
    yaw += deltaX * 0.2f;
    pitch += deltaY * 0.2f;
    
    if (pitch > 89.0f) pitch = 89.0f;
    if (pitch < -89.0f) pitch = -89.0f;
}

void Camera::updateMovement() {
    float radYaw = yaw * PI / 180.0f; 

    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::W)) {
        x += std::sin(radYaw) * speed;
        z -= std::cos(radYaw) * speed;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::S)) {
        x -= std::sin(radYaw) * speed;
        z += std::cos(radYaw) * speed;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::A)) {
        x -= std::cos(radYaw) * speed;
        z -= std::sin(radYaw) * speed;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::D)) {
        x += std::cos(radYaw) * speed;
        z += std::sin(radYaw) * speed;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Space)) y += speed;
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::LShift)) y -= speed;
}

void Camera::apply() {
    // OpenGL wykonuje transformacje od tyłu, więc najpierw obracamy, potem przesuwamy
    glRotatef(pitch, 1.0f, 0.0f, 0.0f);
    glRotatef(yaw, 0.0f, 1.0f, 0.0f);
    glTranslatef(-x, -y, -z);
}