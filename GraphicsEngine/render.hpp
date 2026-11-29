#pragma once

#include <cstdint>
#include <memory>
#include <vector>

class Camera;
class World;

struct UiVertex {
    float x;
    float y;
    float u;
    float v;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
};

class VulkanRenderer {
public:
    VulkanRenderer();
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void initialize(void* nativeWindow, uint32_t width, uint32_t height);
    void drawFrame(
        World* world,
        const Camera& camera,
        int64_t playerChunkX,
        int64_t playerChunkZ,
        int renderDistance,
        uint32_t width,
        uint32_t height,
        const std::vector<UiVertex>& uiVertices = {});
    void waitIdle();

private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
