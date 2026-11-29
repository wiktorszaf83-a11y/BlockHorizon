#include "frustum.hpp"

void Frustum::calculateFrustum(const Matrix4& viewProjection) {
    const auto planeFromRows = [&viewProjection](int leftRow, float leftScale, int rightRow, float rightScale) {
        return Plane{
            leftScale * viewProjection.at(leftRow, 0) + rightScale * viewProjection.at(rightRow, 0),
            leftScale * viewProjection.at(leftRow, 1) + rightScale * viewProjection.at(rightRow, 1),
            leftScale * viewProjection.at(leftRow, 2) + rightScale * viewProjection.at(rightRow, 2),
            leftScale * viewProjection.at(leftRow, 3) + rightScale * viewProjection.at(rightRow, 3)
        };
    };

    planes[0] = planeFromRows(3, 1.0f, 0, -1.0f);
    planes[1] = planeFromRows(3, 1.0f, 0, 1.0f);
    planes[2] = planeFromRows(3, 1.0f, 1, 1.0f);
    planes[3] = planeFromRows(3, 1.0f, 1, -1.0f);
    planes[4] = planeFromRows(3, 1.0f, 2, -1.0f);
    planes[5] = {
        viewProjection.at(2, 0),
        viewProjection.at(2, 1),
        viewProjection.at(2, 2),
        viewProjection.at(2, 3)
    };

    for (Plane& plane : planes) {
        plane.normalize();
    }
}

bool Frustum::isSphereInFrustum(float x, float y, float z, float radius) const {
    for (int i = 0; i < 6; i++) {
        if (planes[i].distanceToPoint(x, y, z) < -radius) {
            return false;
        }
    }
    return true;
}

bool Frustum::isAabbInFrustum(
    float minX, float minY, float minZ,
    float maxX, float maxY, float maxZ) const {
    for (const Plane& plane : planes) {
        const float positiveX = plane.a >= 0.0f ? maxX : minX;
        const float positiveY = plane.b >= 0.0f ? maxY : minY;
        const float positiveZ = plane.c >= 0.0f ? maxZ : minZ;
        if (plane.distanceToPoint(positiveX, positiveY, positiveZ) < 0.0f) {
            return false;
        }
    }
    return true;
}