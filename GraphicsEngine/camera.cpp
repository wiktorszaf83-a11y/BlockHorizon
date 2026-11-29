#include "camera.hpp"
#include <SFML/Window/Keyboard.hpp>
#include <cmath>

namespace {
constexpr float Pi = 3.14159265358979323846f;

struct Vector3 {
    float x;
    float y;
    float z;
};

Vector3 cross(const Vector3& left, const Vector3& right) {
    return {
        left.y * right.z - left.z * right.y,
        left.z * right.x - left.x * right.z,
        left.x * right.y - left.y * right.x
    };
}

Vector3 normalize(const Vector3& value) {
    const float length = std::sqrt(value.x * value.x + value.y * value.y + value.z * value.z);
    return { value.x / length, value.y / length, value.z / length };
}

float dot(const Vector3& left, const Vector3& right) {
    return left.x * right.x + left.y * right.y + left.z * right.z;
}
}

Camera::Camera(float startX, float startY, float startZ) {
    x = startX; y = startY; z = startZ;
    pitch = 0.0f; yaw = 0.0f;
    speed = 120.0f;
}

void Camera::updateMouseLook(const sf::Vector2i& mousePos, const sf::Vector2i& center) {
    float deltaX = mousePos.x - center.x;
    float deltaY = mousePos.y - center.y;
    
    yaw += deltaX * 0.2f;
    pitch -= deltaY * 0.2f;
    
    if (pitch > 89.0f) pitch = 89.0f;
    if (pitch < -89.0f) pitch = -89.0f;
}

void Camera::updateMovement(float deltaTime) {
    const float radYaw = yaw * Pi / 180.0f;
    const float distance = speed * deltaTime;

    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::W)) {
        x += std::sin(radYaw) * distance;
        z -= std::cos(radYaw) * distance;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::S)) {
        x -= std::sin(radYaw) * distance;
        z += std::cos(radYaw) * distance;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::A)) {
        x -= std::cos(radYaw) * distance;
        z -= std::sin(radYaw) * distance;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::D)) {
        x += std::cos(radYaw) * distance;
        z += std::sin(radYaw) * distance;
    }
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::Space)) y += distance;
    if (sf::Keyboard::isKeyPressed(sf::Keyboard::Key::LShift)) y -= distance;
}

Matrix4 Camera::viewProjection(float aspectRatio) const {
    const float pitchRadians = pitch * Pi / 180.0f;
    const float yawRadians = yaw * Pi / 180.0f;
    const Vector3 forward = normalize({
        std::sin(yawRadians) * std::cos(pitchRadians),
        std::sin(pitchRadians),
        -std::cos(yawRadians) * std::cos(pitchRadians)
    });
    const Vector3 right = normalize(cross(forward, { 0.0f, 1.0f, 0.0f }));
    const Vector3 up = cross(right, forward);
    const Vector3 position{ x, y, z };

    Matrix4 view;
    view.at(0, 0) = right.x;
    view.at(0, 1) = right.y;
    view.at(0, 2) = right.z;
    view.at(0, 3) = -dot(right, position);
    view.at(1, 0) = up.x;
    view.at(1, 1) = up.y;
    view.at(1, 2) = up.z;
    view.at(1, 3) = -dot(up, position);
    view.at(2, 0) = -forward.x;
    view.at(2, 1) = -forward.y;
    view.at(2, 2) = -forward.z;
    view.at(2, 3) = dot(forward, position);
    view.at(3, 3) = 1.0f;

    constexpr float fieldOfView = 70.0f * Pi / 180.0f;
    constexpr float nearPlane = 0.1f;
    constexpr float farPlane = 1000.0f;
    const float focalLength = 1.0f / std::tan(fieldOfView * 0.5f);

    Matrix4 projection;
    projection.at(0, 0) = focalLength / aspectRatio;
    projection.at(1, 1) = -focalLength;
    projection.at(2, 2) = farPlane / (nearPlane - farPlane);
    projection.at(2, 3) = (farPlane * nearPlane) / (nearPlane - farPlane);
    projection.at(3, 2) = -1.0f;

    return projection * view;
}