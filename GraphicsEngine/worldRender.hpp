#pragma once
#include <SFML/Graphics/Color.hpp>
#include <cstdint>

class World;

void drawWorld(World* world, int64_t playerCX, int64_t playerCZ, int renderDistance);
sf::Color getBlockColor(uint8_t blockId);