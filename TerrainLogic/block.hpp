#pragma once
#include <cstdint>
#include <string>

struct BlockType{
    std::string name;
    bool isSolid;
    bool isTransparent;
    uint8_t textureTop;
    uint8_t textureSide;
};

class BlockRegistry{
    public:
        static BlockType types[256];

        static void initialize();

};