#pragma once
#include <SFML/Window.hpp>

// Tworzymy KLASĘ - nasz własny typ obiektu "Kamera"
class Camera {
public:
    float x, y, z;
    float pitch, yaw;
    float speed;

    // Konstruktor (ustawia pozycję startową)
    Camera(float startX, float startY, float startZ);

    // Funkcje do sterowania
    void updateMouseLook(const sf::Vector2i& mousePos, const sf::Vector2i& center);
    void updateMovement();
    
    // Funkcja nakładająca kamerę na świat 3D
    void apply();
};