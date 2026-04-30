#pragma once
#include "camera.hpp"
#include <cstdint>

class Player {
    public:
        Camera camera;
        
        Player(float startX, float startY, float startZ);

        int64_t getChunkX() const; 
        int64_t getChunkY() const; 
        int64_t getChunkZ() const;
};