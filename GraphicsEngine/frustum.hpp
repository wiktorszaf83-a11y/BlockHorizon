#pragma once
#include <cmath>

struct Plane {
    float a, b, c, d;
    void normalize() {
        float mag = std::sqrt(a * a + b * b + c * c);
        a /= mag; b /= mag; c /= mag; d /= mag;
    }
    // Zwraca odległość punktu od płaszczyzny
    float distanceToPoint(float x, float y, float z) const {
        return a * x + b * y + c * z + d;
    }
};

class Frustum {
private:
    Plane planes[6];

public:
    // Pobiera aktualne dane z OpenGL i oblicza kąt widzenia
    void calculateFrustum();

    // Sprawdza, czy kula (środek chunka + jego promień) mieści się w kamerze
    bool isSphereInFrustum(float x, float y, float z, float radius) const;
};