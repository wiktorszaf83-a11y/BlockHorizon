#pragma once

#include <cstdint>
#include <memory>

class Camera;
class World;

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
        uint32_t height);
    void waitIdle();

private:
    struct Impl;
    std::unique_ptr<Impl> implementation;
};
