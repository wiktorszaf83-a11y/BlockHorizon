#pragma once

#include <array>

struct Matrix4 {
    std::array<float, 16> values{};

    float& at(int row, int column) {
        return values[column * 4 + row];
    }

    float at(int row, int column) const {
        return values[column * 4 + row];
    }
};

inline Matrix4 operator*(const Matrix4& left, const Matrix4& right) {
    Matrix4 result;
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            for (int index = 0; index < 4; ++index) {
                result.at(row, column) += left.at(row, index) * right.at(index, column);
            }
        }
    }
    return result;
}
