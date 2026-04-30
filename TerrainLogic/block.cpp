#include "block.hpp"

BlockType BlockRegistry::types[256];

void BlockRegistry::initialize() {
    types[0] = {"AirBlock", false, true, 0, 0};
    types[1] = {"DirtBlock", true, false, 1, 1};
    types[2] = {"GrassBlock", true, false, 2, 2};
    types[3] = {"StoneBlock", true, false, 3, 3};
    types[4] = {"CobblestoneBlock", true, false, 4, 4};
    types[5] = {"Air", false, true, 5, 5};
    types[6] = {"GrassPathBlock", false, true, 6, 6};
    types[7] = {"SandBlock", true, false, 7, 7};
    types[8] = {"ClayBlock", true, false, 8, 8};
    types[9] = {"GravelBlock", true, false, 9, 9};
    types[10] = {"WaterBlock", false, true, 10, 10};
    types[11] = {"LavaBlock", false, true, 11, 11};
    types[12] = {"WoodBlock", true, false, 12, 12};
    types[13] = {"LeavesBlock", false, true, 13, 13};
    types[14] = {"FenceBlock", true, false, 14, 14};
    types[15] = {"Door", true, false, 15, 15};


    // TODO: Add more block types
}