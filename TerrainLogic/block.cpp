#include "block.hpp"

BlockType BlockRegistry::types[256];

void BlockRegistry::initialize() {
    types[0] = {"AirBlock", false, true, 0, 0};
    types[1] = {"DirtBlock", true, false, 1, 1};
    types[2] = {"GrassBlock", true, false, 2, 2};
    types[3] = {"StoneBlock", true, false, 3, 3};
    types[4] = {"Cobblestone", true, false, 4, 4};
    types[5] = {"Air", false, true, 5, 5};
    types[6] = {"GrassPathBlock", false, true, 6, 6};
    types[7] = {"Sand", true, false, 7, 7};
    types[8] = {"ClayBlock", true, false, 8, 8};
    types[9] = {"Gravel", true, false, 9, 9};
    types[10] = {"WaterBlock", false, true, 10, 10};
    types[11] = {"LavaBlock", false, true, 11, 11};
    types[12] = {"WoodBlock", true, false, 12, 12};
    types[13] = {"LeavesBlock", false, true, 13, 13};
    types[14] = {"FenceBlock", true, false, 14, 14};
    types[15] = {"Door", true, false, 15, 15};
    types[16] = {"CoalOre", true, false, 16, 16};
    types[17] = {"IronOre", true, false, 17, 17};
    types[18] = {"OakLog", true, false, 18, 18};
    types[19] = {"OakLeaves", false, true, 19, 19};
    types[20] = {"BirchLog", true, false, 20, 20};
    types[21] = {"BirchLeaves", false, true, 21, 21};
    types[22] = {"SpruceLog", true, false, 22, 22};
    types[23] = {"SpruceLeaves", false, true, 23, 23};
    types[24] = {"Planks", true, false, 24, 24};
    types[25] = {"Flower", false, true, 25, 25};
    types[26] = {"TallGrass", false, true, 26, 26};
}