#pragma once
#include <cmath>
#include "math.hpp"

struct Plane {
    float a, b, c, d;
    void normalize() {
        float mag = std::sqrt(a * a + b * b + c * c);
        if (mag == 0.0f) return;
        a /= mag; b /= mag; c /= mag; d /= mag;
    }
    float distanceToPoint(float x, float y, float z) const {
        return a * x + b * y + c * z + d;
    }
};

class Frustum {
private:
    Plane planes[6];

public:
    void calculateFrustum(const Matrix4& viewProjection);

    bool isSphereInFrustum(float x, float y, float z, float radius) const;
    bool isAabbInFrustum(
        float minX, float minY, float minZ,
        float maxX, float maxY, float maxZ) const;
};