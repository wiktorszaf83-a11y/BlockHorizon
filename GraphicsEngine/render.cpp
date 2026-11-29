#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#include <Windows.h>
#include <vulkan/vulkan.h>

#include "render.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "camera.hpp"
#include "chunk.hpp"
#include "world.hpp"
#include "worldRender.hpp"

namespace {
constexpr uint32_t FramesInFlight = 2;
constexpr const char* SwapchainExtension = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
constexpr const char* ValidationLayer = "VK_LAYER_KHRONOS_validation";

void checkVk(VkResult result, const char* operation) {
    if (result != VK_SUCCESS) {
        throw std::runtime_error(std::string(operation) + " failed with VkResult " + std::to_string(result));
    }
}

VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity,
    VkDebugUtilsMessageTypeFlagsEXT,
    const VkDebugUtilsMessengerCallbackDataEXT* callbackData,
    void*) {
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT && callbackData->pMessage != nullptr) {
        OutputDebugStringA(callbackData->pMessage);
        OutputDebugStringA("\n");
        std::fprintf(stderr, "Vulkan validation: %s\n", callbackData->pMessage);
    }
    return VK_FALSE;
}

VkDebugUtilsMessengerCreateInfoEXT debugMessengerInfo() {
    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    createInfo.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = debugCallback;
    return createInfo;
}

struct QueueFamilies {
    std::optional<uint32_t> graphics;
    std::optional<uint32_t> present;

    bool complete() const {
        return graphics.has_value() && present.has_value();
    }
};

struct SwapchainSupport {
    VkSurfaceCapabilitiesKHR capabilities{};
    std::vector<VkSurfaceFormatKHR> formats;
    std::vector<VkPresentModeKHR> presentModes;
};

struct FrameData {
    VkSemaphore imageAvailable = VK_NULL_HANDLE;
    VkFence inFlight = VK_NULL_HANDLE;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkBuffer vertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory vertexMemory = VK_NULL_HANDLE;
    void* mappedVertices = nullptr;
    VkDeviceSize vertexCapacity = 0;
    VkBuffer indexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory indexMemory = VK_NULL_HANDLE;
    void* mappedIndices = nullptr;
    VkDeviceSize indexCapacity = 0;
    VkBuffer uiVertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory uiVertexMemory = VK_NULL_HANDLE;
    void* mappedUiVertices = nullptr;
    VkDeviceSize uiVertexCapacity = 0;
    VkQueryPool occlusionQueries = VK_NULL_HANDLE;
    uint32_t queryCapacity = 0;
    std::vector<std::array<uint64_t, 2>> queryResults;
    std::vector<ChunkPos> queriedChunks;
    uint64_t meshGeneration = 0;
};

struct UiPushConstants {
    float screenSize[2];
};
static_assert(sizeof(UiPushConstants) == 8);

struct PushConstants {
    float viewProjection[16];
    float chunkOffset[4];
    float cameraWater[4];
};
static_assert(sizeof(PushConstants) == 96);

std::array<uint8_t, 7> glyphPattern(unsigned char character) {
    switch (character) {
    case 'a': return { 0, 0, 14, 1, 15, 17, 15 };
    case 'b': return { 16, 16, 30, 17, 17, 17, 30 };
    case 'c': return { 0, 0, 14, 16, 16, 16, 14 };
    case 'd': return { 1, 1, 15, 17, 17, 17, 15 };
    case 'e': return { 0, 0, 14, 17, 31, 16, 14 };
    case 'f': return { 6, 9, 8, 28, 8, 8, 8 };
    case 'g': return { 0, 15, 17, 17, 15, 1, 14 };
    case 'h': return { 16, 16, 30, 17, 17, 17, 17 };
    case 'i': return { 4, 0, 12, 4, 4, 4, 14 };
    case 'j': return { 2, 0, 6, 2, 2, 18, 12 };
    case 'k': return { 16, 16, 18, 20, 24, 20, 18 };
    case 'l': return { 12, 4, 4, 4, 4, 4, 14 };
    case 'm': return { 0, 0, 26, 21, 21, 21, 21 };
    case 'n': return { 0, 0, 30, 17, 17, 17, 17 };
    case 'o': return { 0, 0, 14, 17, 17, 17, 14 };
    case 'p': return { 0, 0, 30, 17, 17, 30, 16 };
    case 'q': return { 0, 0, 15, 17, 17, 15, 1 };
    case 'r': return { 0, 0, 22, 25, 16, 16, 16 };
    case 's': return { 0, 0, 15, 16, 14, 1, 30 };
    case 't': return { 8, 8, 28, 8, 8, 9, 6 };
    case 'u': return { 0, 0, 17, 17, 17, 19, 13 };
    case 'v': return { 0, 0, 17, 17, 17, 10, 4 };
    case 'w': return { 0, 0, 17, 17, 21, 21, 10 };
    case 'x': return { 0, 0, 17, 10, 4, 10, 17 };
    case 'y': return { 0, 0, 17, 17, 17, 15, 1 };
    case 'z': return { 0, 0, 31, 2, 4, 8, 31 };
    case 'A': return { 14, 17, 17, 31, 17, 17, 17 };
    case 'B': return { 30, 17, 17, 30, 17, 17, 30 };
    case 'C': return { 14, 17, 16, 16, 16, 17, 14 };
    case 'D': return { 30, 17, 17, 17, 17, 17, 30 };
    case 'E': return { 31, 16, 16, 30, 16, 16, 31 };
    case 'F': return { 31, 16, 16, 30, 16, 16, 16 };
    case 'G': return { 14, 17, 16, 23, 17, 17, 15 };
    case 'H': return { 17, 17, 17, 31, 17, 17, 17 };
    case 'I': return { 14, 4, 4, 4, 4, 4, 14 };
    case 'J': return { 7, 2, 2, 2, 18, 18, 12 };
    case 'K': return { 17, 18, 20, 24, 20, 18, 17 };
    case 'L': return { 16, 16, 16, 16, 16, 16, 31 };
    case 'M': return { 17, 27, 21, 21, 17, 17, 17 };
    case 'N': return { 17, 25, 21, 19, 17, 17, 17 };
    case 'O': return { 14, 17, 17, 17, 17, 17, 14 };
    case 'P': return { 30, 17, 17, 30, 16, 16, 16 };
    case 'Q': return { 14, 17, 17, 17, 21, 18, 13 };
    case 'R': return { 30, 17, 17, 30, 20, 18, 17 };
    case 'S': return { 15, 16, 16, 14, 1, 1, 30 };
    case 'T': return { 31, 4, 4, 4, 4, 4, 4 };
    case 'U': return { 17, 17, 17, 17, 17, 17, 14 };
    case 'V': return { 17, 17, 17, 17, 17, 10, 4 };
    case 'W': return { 17, 17, 17, 21, 21, 21, 10 };
    case 'X': return { 17, 17, 10, 4, 10, 17, 17 };
    case 'Y': return { 17, 17, 10, 4, 4, 4, 4 };
    case 'Z': return { 31, 1, 2, 4, 8, 16, 31 };
    case '0': return { 14, 17, 19, 21, 25, 17, 14 };
    case '1': return { 4, 12, 4, 4, 4, 4, 14 };
    case '2': return { 14, 17, 1, 2, 4, 8, 31 };
    case '3': return { 30, 1, 1, 14, 1, 1, 30 };
    case '4': return { 2, 6, 10, 18, 31, 2, 2 };
    case '5': return { 31, 16, 16, 30, 1, 1, 30 };
    case '6': return { 14, 16, 16, 30, 17, 17, 14 };
    case '7': return { 31, 1, 2, 4, 8, 8, 8 };
    case '8': return { 14, 17, 17, 14, 17, 17, 14 };
    case '9': return { 14, 17, 17, 15, 1, 1, 14 };
    case '&': return { 12, 18, 20, 8, 21, 18, 13 };
    case '.': return { 0, 0, 0, 0, 0, 12, 12 };
    case ',': return { 0, 0, 0, 0, 12, 12, 8 };
    case ':': return { 0, 12, 12, 0, 12, 12, 0 };
    case '-': return { 0, 0, 0, 31, 0, 0, 0 };
    case '+': return { 0, 4, 4, 31, 4, 4, 0 };
    case '_': return { 0, 0, 0, 0, 0, 0, 31 };
    case '/': return { 1, 2, 2, 4, 8, 8, 16 };
    case '\'': return { 4, 4, 8, 0, 0, 0, 0 };
    case '!': return { 4, 4, 4, 4, 4, 0, 4 };
    default: return {};
    }
}

std::array<uint8_t, 128 * 64> createFontAtlas() {
    std::array<uint8_t, 128 * 64> pixels{};
    for (unsigned int character = 0; character < 128; ++character) {
        const auto pattern = glyphPattern(static_cast<unsigned char>(character));
        const size_t originX = (character % 16) * 8;
        const size_t originY = (character / 16) * 8;
        for (size_t y = 0; y < pattern.size(); ++y) {
            for (size_t x = 0; x < 5; ++x) {
                if ((pattern[y] & (1u << (4 - x))) != 0) {
                    pixels[(originY + y) * 128 + originX + x + 1] = 255;
                }
            }
        }
    }
    pixels[63 * 128 + 127] = 255;
    return pixels;
}

std::vector<VkLayerProperties> availableLayers() {
    uint32_t count = 0;
    checkVk(vkEnumerateInstanceLayerProperties(&count, nullptr), "Enumerating instance layers");
    std::vector<VkLayerProperties> layers(count);
    checkVk(vkEnumerateInstanceLayerProperties(&count, layers.data()), "Reading instance layers");
    return layers;
}

std::vector<VkExtensionProperties> availableInstanceExtensions() {
    uint32_t count = 0;
    checkVk(vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr), "Enumerating instance extensions");
    std::vector<VkExtensionProperties> extensions(count);
    checkVk(vkEnumerateInstanceExtensionProperties(nullptr, &count, extensions.data()), "Reading instance extensions");
    return extensions;
}

bool hasLayer(const std::vector<VkLayerProperties>& layers, const char* requested) {
    return std::any_of(layers.begin(), layers.end(), [requested](const VkLayerProperties& layer) {
        return std::strcmp(layer.layerName, requested) == 0;
    });
}

bool hasInstanceExtension(const std::vector<VkExtensionProperties>& extensions, const char* requested) {
    return std::any_of(extensions.begin(), extensions.end(), [requested](const VkExtensionProperties& extension) {
        return std::strcmp(extension.extensionName, requested) == 0;
    });
}

const char* physicalDeviceTypeName(VkPhysicalDeviceType type) {
    switch (type) {
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "INTEGRATED_GPU";
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "DISCRETE_GPU";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "VIRTUAL_GPU";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "CPU";
    default: return "OTHER";
    }
}
}

struct VulkanRenderer::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties selectedDeviceProperties{};
    uint64_t selectedDeviceLocalMemoryMb = 0;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapchainFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchainExtent{};
    std::vector<VkImage> swapchainImages;
    std::vector<VkSemaphore> renderFinishedSemaphores;
    std::vector<VkImageView> swapchainImageViews;
    std::vector<VkImage> depthImages;
    std::vector<VkDeviceMemory> depthImageMemories;
    std::vector<VkImageView> depthImageViews;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline graphicsPipeline = VK_NULL_HANDLE;
    VkDescriptorSetLayout uiDescriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool uiDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet uiDescriptorSet = VK_NULL_HANDLE;
    VkSampler uiSampler = VK_NULL_HANDLE;
    VkImage uiFontImage = VK_NULL_HANDLE;
    VkDeviceMemory uiFontMemory = VK_NULL_HANDLE;
    VkImageView uiFontImageView = VK_NULL_HANDLE;
    VkPipelineLayout uiPipelineLayout = VK_NULL_HANDLE;
    VkPipeline uiPipeline = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    std::array<FrameData, FramesInFlight> frames{};
    WorldMeshCache worldMeshCache;
    std::vector<VkFence> imagesInFlight;
    uint32_t currentFrame = 0;
    uint32_t requestedWidth = 0;
    uint32_t requestedHeight = 0;
    HWND window = nullptr;
    bool debugUtilsEnabled = false;
    std::unordered_map<ChunkPos, bool, ChunkPosHash> occlusionResults;
    std::chrono::steady_clock::time_point fpsWindowStart = std::chrono::steady_clock::now();
    uint32_t fpsWindowFrames = 0;
    float lastCameraX = 0.0f;
    float lastCameraY = 0.0f;
    float lastCameraZ = 0.0f;
    float lastCameraPitch = 0.0f;
    float lastCameraYaw = 0.0f;
    bool hasLastCamera = false;
    World* lastWorld = nullptr;
    uint64_t lastWorldVisibilityRevision = 0;
    std::chrono::steady_clock::time_point lastFrameStart = std::chrono::steady_clock::now();

    ~Impl() {
        cleanup();
    }

    void initialize(HWND nativeWindow, uint32_t width, uint32_t height) {
        window = nativeWindow;
        requestedWidth = width;
        requestedHeight = height;
        createInstance();
        createSurface();
        selectPhysicalDevice();
        createLogicalDevice();
        createCommandPool();
        createFontResources();
        createSwapchainResources(width, height);
        createFrameResources();
    }

    void cleanup() {
        if (device != VK_NULL_HANDLE) vkDeviceWaitIdle(device);
        destroyFrameResources();
        destroySwapchainResources();
        destroyFontResources();
        if (commandPool != VK_NULL_HANDLE && device != VK_NULL_HANDLE) {
            vkDestroyCommandPool(device, commandPool, nullptr);
            commandPool = VK_NULL_HANDLE;
        }
        if (device != VK_NULL_HANDLE) {
            vkDestroyDevice(device, nullptr);
            device = VK_NULL_HANDLE;
        }
        if (surface != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            vkDestroySurfaceKHR(instance, surface, nullptr);
            surface = VK_NULL_HANDLE;
        }
        if (debugMessenger != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
            const auto destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
            if (destroyMessenger != nullptr) destroyMessenger(instance, debugMessenger, nullptr);
            debugMessenger = VK_NULL_HANDLE;
        }
        if (instance != VK_NULL_HANDLE) {
            vkDestroyInstance(instance, nullptr);
            instance = VK_NULL_HANDLE;
        }
    }

    void createInstance() {
        const auto extensions = availableInstanceExtensions();
        if (!hasInstanceExtension(extensions, VK_KHR_SURFACE_EXTENSION_NAME) ||
            !hasInstanceExtension(extensions, VK_KHR_WIN32_SURFACE_EXTENSION_NAME)) {
            throw std::runtime_error("The Vulkan loader does not provide the required Win32 surface extensions.");
        }

        std::vector<const char*> enabledExtensions{
            VK_KHR_SURFACE_EXTENSION_NAME,
            VK_KHR_WIN32_SURFACE_EXTENSION_NAME
        };
        debugUtilsEnabled = hasInstanceExtension(extensions, VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        if (debugUtilsEnabled) enabledExtensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);

        const auto layers = availableLayers();
        const bool validationEnabled = hasLayer(layers, ValidationLayer);
        std::cout << "Vulkan validation layer: "
            << (validationEnabled ? "enabled" : "unavailable") << std::endl;
        const char* enabledLayer = ValidationLayer;

        VkApplicationInfo applicationInfo{};
        applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        applicationInfo.pApplicationName = "BlockHorizon";
        applicationInfo.applicationVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
        applicationInfo.pEngineName = "BlockHorizon";
        applicationInfo.engineVersion = VK_MAKE_API_VERSION(0, 1, 0, 0);
        applicationInfo.apiVersion = VK_API_VERSION_1_0;

        VkInstanceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        createInfo.pApplicationInfo = &applicationInfo;
        createInfo.enabledExtensionCount = static_cast<uint32_t>(enabledExtensions.size());
        createInfo.ppEnabledExtensionNames = enabledExtensions.data();
        createInfo.enabledLayerCount = validationEnabled ? 1u : 0u;
        createInfo.ppEnabledLayerNames = validationEnabled ? &enabledLayer : nullptr;

        VkDebugUtilsMessengerCreateInfoEXT debugInfo = debugMessengerInfo();
        createInfo.pNext = debugUtilsEnabled ? &debugInfo : nullptr;
        checkVk(vkCreateInstance(&createInfo, nullptr, &instance), "Creating Vulkan instance");

        if (debugUtilsEnabled) {
            const auto createMessenger = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
                vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
            if (createMessenger != nullptr) {
                checkVk(createMessenger(instance, &debugInfo, nullptr, &debugMessenger), "Creating Vulkan debug messenger");
            }
        }
    }

    void createSurface() {
        VkWin32SurfaceCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR;
        createInfo.hinstance = GetModuleHandleW(nullptr);
        createInfo.hwnd = window;
        checkVk(vkCreateWin32SurfaceKHR(instance, &createInfo, nullptr, &surface), "Creating Win32 Vulkan surface");
    }

    QueueFamilies findQueueFamilies(VkPhysicalDevice candidate) const {
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(candidate, &count, families.data());

        QueueFamilies result;
        for (uint32_t index = 0; index < count; ++index) {
            if ((families[index].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) result.graphics = index;
            VkBool32 supportsPresent = VK_FALSE;
            checkVk(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, index, surface, &supportsPresent),
                "Checking presentation queue support");
            if (supportsPresent == VK_TRUE) result.present = index;
            if (result.complete()) break;
        }
        return result;
    }

    bool supportsSwapchainExtension(VkPhysicalDevice candidate) const {
        uint32_t count = 0;
        checkVk(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, nullptr),
            "Enumerating device extensions");
        std::vector<VkExtensionProperties> extensions(count);
        checkVk(vkEnumerateDeviceExtensionProperties(candidate, nullptr, &count, extensions.data()),
            "Reading device extensions");
        return std::any_of(extensions.begin(), extensions.end(), [](const VkExtensionProperties& extension) {
            return std::strcmp(extension.extensionName, SwapchainExtension) == 0;
        });
    }

    SwapchainSupport querySwapchainSupport(VkPhysicalDevice candidate) const {
        SwapchainSupport support;
        checkVk(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(candidate, surface, &support.capabilities),
            "Querying surface capabilities");

        uint32_t count = 0;
        checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &count, nullptr),
            "Enumerating surface formats");
        support.formats.resize(count);
        if (count != 0) {
            checkVk(vkGetPhysicalDeviceSurfaceFormatsKHR(candidate, surface, &count, support.formats.data()),
                "Reading surface formats");
        }

        count = 0;
        checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &count, nullptr),
            "Enumerating presentation modes");
        support.presentModes.resize(count);
        if (count != 0) {
            checkVk(vkGetPhysicalDeviceSurfacePresentModesKHR(candidate, surface, &count, support.presentModes.data()),
                "Reading presentation modes");
        }
        return support;
    }

    void selectPhysicalDevice() {
        uint32_t count = 0;
        checkVk(vkEnumeratePhysicalDevices(instance, &count, nullptr), "Enumerating Vulkan devices");
        if (count == 0) throw std::runtime_error("No Vulkan-capable physical device was found.");

        std::vector<VkPhysicalDevice> devices(count);
        checkVk(vkEnumeratePhysicalDevices(instance, &count, devices.data()), "Reading Vulkan devices");
        bool hardwareGpuAvailable = false;
        for (VkPhysicalDevice candidate : devices) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            if (properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) hardwareGpuAvailable = true;
        }

        struct Candidate {
            VkPhysicalDevice device = VK_NULL_HANDLE;
            VkPhysicalDeviceProperties properties{};
            uint64_t localMemoryMb = 0;
            uint64_t score = 0;
        };
        std::optional<Candidate> bestCandidate;
        for (VkPhysicalDevice candidate : devices) {
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            VkPhysicalDeviceMemoryProperties memoryProperties{};
            vkGetPhysicalDeviceMemoryProperties(candidate, &memoryProperties);
            uint64_t localMemoryBytes = 0;
            for (uint32_t heap = 0; heap < memoryProperties.memoryHeapCount; ++heap) {
                if ((memoryProperties.memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
                    localMemoryBytes += memoryProperties.memoryHeaps[heap].size;
                }
            }
            const uint64_t localMemoryMb = localMemoryBytes / (1024u * 1024u);

            if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && hardwareGpuAvailable) continue;
            if (!findQueueFamilies(candidate).complete() || !supportsSwapchainExtension(candidate)) continue;
            const SwapchainSupport support = querySwapchainSupport(candidate);
            if (support.formats.empty() || support.presentModes.empty()) continue;
            if (properties.apiVersion < VK_API_VERSION_1_0) continue;

            uint64_t baseScore = 0;
            switch (properties.deviceType) {
            case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: baseScore = 100000; break;
            case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: baseScore = 10000; break;
            case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: baseScore = 1000; break;
            default: break;
            }
            const Candidate scored{
                candidate,
                properties,
                localMemoryMb,
                baseScore + localMemoryMb + properties.limits.maxImageDimension2D
            };
            if (!bestCandidate.has_value() || scored.score > bestCandidate->score) {
                bestCandidate = scored;
            }
        }
        if (!bestCandidate.has_value()) {
            throw std::runtime_error("No Vulkan device supports graphics, presentation, and swapchains.");
        }
        physicalDevice = bestCandidate->device;
        selectedDeviceProperties = bestCandidate->properties;
        selectedDeviceLocalMemoryMb = bestCandidate->localMemoryMb;
        std::cout << "Selected Vulkan GPU: " << selectedDeviceProperties.deviceName
            << " (" << physicalDeviceTypeName(selectedDeviceProperties.deviceType)
            << ", " << selectedDeviceLocalMemoryMb << " MB device-local memory)" << std::endl;

        depthFormat = chooseDepthFormat();
    }

    void createLogicalDevice() {
        const QueueFamilies families = findQueueFamilies(physicalDevice);
        const std::set<uint32_t> uniqueFamilies{ *families.graphics, *families.present };
        constexpr float queuePriority = 1.0f;
        std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
        for (uint32_t family : uniqueFamilies) {
            VkDeviceQueueCreateInfo queueInfo{};
            queueInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
            queueInfo.queueFamilyIndex = family;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &queuePriority;
            queueCreateInfos.push_back(queueInfo);
        }

        VkPhysicalDeviceFeatures features{};
        VkDeviceCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
        createInfo.pQueueCreateInfos = queueCreateInfos.data();
        createInfo.pEnabledFeatures = &features;
        createInfo.enabledExtensionCount = 1;
        createInfo.ppEnabledExtensionNames = &SwapchainExtension;
        checkVk(vkCreateDevice(physicalDevice, &createInfo, nullptr, &device), "Creating Vulkan device");

        vkGetDeviceQueue(device, *families.graphics, 0, &graphicsQueue);
        vkGetDeviceQueue(device, *families.present, 0, &presentQueue);
    }

    VkFormat chooseDepthFormat() const {
        constexpr std::array<VkFormat, 3> candidates{
            VK_FORMAT_D32_SFLOAT,
            VK_FORMAT_D32_SFLOAT_S8_UINT,
            VK_FORMAT_D24_UNORM_S8_UINT
        };
        for (VkFormat candidate : candidates) {
            VkFormatProperties properties{};
            vkGetPhysicalDeviceFormatProperties(physicalDevice, candidate, &properties);
            if ((properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0) {
                return candidate;
            }
        }
        throw std::runtime_error("No supported Vulkan depth-buffer format was found.");
    }

    VkSurfaceFormatKHR chooseSurfaceFormat(const std::vector<VkSurfaceFormatKHR>& formats) const {
        if (formats.empty()) throw std::runtime_error("The Vulkan surface does not expose any image formats.");
        if (formats.size() == 1 && formats.front().format == VK_FORMAT_UNDEFINED) {
            return { VK_FORMAT_B8G8R8A8_SRGB, formats.front().colorSpace };
        }
        for (const VkSurfaceFormatKHR& format : formats) {
            if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
                format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                return format;
            }
        }
        return formats.front();
    }

    VkExtent2D chooseExtent(const VkSurfaceCapabilitiesKHR& capabilities, uint32_t width, uint32_t height) const {
        if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
            return capabilities.currentExtent;
        }
        VkExtent2D extent{};
        extent.width = std::clamp(width, capabilities.minImageExtent.width, capabilities.maxImageExtent.width);
        extent.height = std::clamp(height, capabilities.minImageExtent.height, capabilities.maxImageExtent.height);
        return extent;
    }

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
        VkPhysicalDeviceMemoryProperties memoryProperties{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memoryProperties);
        for (uint32_t index = 0; index < memoryProperties.memoryTypeCount; ++index) {
            if ((typeFilter & (1u << index)) != 0 &&
                (memoryProperties.memoryTypes[index].propertyFlags & properties) == properties) {
                return index;
            }
        }
        throw std::runtime_error("No Vulkan memory type satisfies the requested properties.");
    }

    void createBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        VkMemoryPropertyFlags properties,
        VkBuffer& buffer,
        VkDeviceMemory& memory) {
        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = size;
        bufferInfo.usage = usage;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        checkVk(vkCreateBuffer(device, &bufferInfo, nullptr, &buffer), "Creating Vulkan buffer");

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device, buffer, &requirements);
        VkMemoryAllocateInfo allocationInfo{};
        allocationInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocationInfo.allocationSize = requirements.size;
        allocationInfo.memoryTypeIndex = findMemoryType(requirements.memoryTypeBits, properties);
        checkVk(vkAllocateMemory(device, &allocationInfo, nullptr, &memory), "Allocating Vulkan buffer memory");
        checkVk(vkBindBufferMemory(device, buffer, memory, 0), "Binding Vulkan buffer memory");
    }

    void createImage(
        uint32_t width,
        uint32_t height,
        VkFormat format,
        VkImageUsageFlags usage,
        VkImage& image,
        VkDeviceMemory& memory) {
        VkImageCreateInfo imageInfo{};
        imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.imageType = VK_IMAGE_TYPE_2D;
        imageInfo.extent = { width, height, 1 };
        imageInfo.mipLevels = 1;
        imageInfo.arrayLayers = 1;
        imageInfo.format = format;
        imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        imageInfo.usage = usage;
        imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        checkVk(vkCreateImage(device, &imageInfo, nullptr, &image), "Creating Vulkan image");

        VkMemoryRequirements requirements{};
        vkGetImageMemoryRequirements(device, image, &requirements);
        VkMemoryAllocateInfo allocationInfo{};
        allocationInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocationInfo.allocationSize = requirements.size;
        allocationInfo.memoryTypeIndex = findMemoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        checkVk(vkAllocateMemory(device, &allocationInfo, nullptr, &memory), "Allocating Vulkan image memory");
        checkVk(vkBindImageMemory(device, image, memory, 0), "Binding Vulkan image memory");
    }

    VkImageView createImageView(VkImage image, VkFormat format, VkImageAspectFlags aspect) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = image;
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = format;
        viewInfo.subresourceRange.aspectMask = aspect;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;
        VkImageView view = VK_NULL_HANDLE;
        checkVk(vkCreateImageView(device, &viewInfo, nullptr, &view), "Creating Vulkan image view");
        return view;
    }

    void createFontResources() {
        VkDescriptorSetLayoutBinding samplerBinding{};
        samplerBinding.binding = 0;
        samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        samplerBinding.descriptorCount = 1;
        samplerBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        layoutInfo.bindingCount = 1;
        layoutInfo.pBindings = &samplerBinding;
        checkVk(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &uiDescriptorSetLayout),
            "Creating UI descriptor-set layout");

        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerInfo.magFilter = VK_FILTER_NEAREST;
        samplerInfo.minFilter = VK_FILTER_NEAREST;
        samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.maxLod = 0.0f;
        checkVk(vkCreateSampler(device, &samplerInfo, nullptr, &uiSampler), "Creating UI font sampler");

        createImage(
            128,
            64,
            VK_FORMAT_R8_UNORM,
            VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
            uiFontImage,
            uiFontMemory);

        VkBuffer stagingBuffer = VK_NULL_HANDLE;
        VkDeviceMemory stagingMemory = VK_NULL_HANDLE;
        VkCommandBuffer uploadCommandBuffer = VK_NULL_HANDLE;
        try {
            const auto pixels = createFontAtlas();
            createBuffer(
                pixels.size(),
                VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                stagingBuffer,
                stagingMemory);
            void* mappedPixels = nullptr;
            checkVk(vkMapMemory(device, stagingMemory, 0, pixels.size(), 0, &mappedPixels),
                "Mapping UI font staging buffer");
            std::memcpy(mappedPixels, pixels.data(), pixels.size());
            vkUnmapMemory(device, stagingMemory);

            VkCommandBufferAllocateInfo allocationInfo{};
            allocationInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            allocationInfo.commandPool = commandPool;
            allocationInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocationInfo.commandBufferCount = 1;
            checkVk(vkAllocateCommandBuffers(device, &allocationInfo, &uploadCommandBuffer),
                "Allocating UI texture upload command buffer");
            VkCommandBufferBeginInfo beginInfo{};
            beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            checkVk(vkBeginCommandBuffer(uploadCommandBuffer, &beginInfo), "Beginning UI texture upload");

            VkImageMemoryBarrier toTransfer{};
            toTransfer.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toTransfer.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toTransfer.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toTransfer.image = uiFontImage;
            toTransfer.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(
                uploadCommandBuffer,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                0,
                0, nullptr,
                0, nullptr,
                1, &toTransfer);

            VkBufferImageCopy copy{};
            copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            copy.imageExtent = { 128, 64, 1 };
            vkCmdCopyBufferToImage(
                uploadCommandBuffer, stagingBuffer, uiFontImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);

            VkImageMemoryBarrier toShader{};
            toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            toShader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toShader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toShader.image = uiFontImage;
            toShader.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(
                uploadCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                0,
                0, nullptr,
                0, nullptr,
                1, &toShader);
            checkVk(vkEndCommandBuffer(uploadCommandBuffer), "Ending UI texture upload");
            VkSubmitInfo submitInfo{};
            submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
            submitInfo.commandBufferCount = 1;
            submitInfo.pCommandBuffers = &uploadCommandBuffer;
            checkVk(vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE), "Uploading UI font texture");
            checkVk(vkQueueWaitIdle(graphicsQueue), "Waiting for UI font upload");
        } catch (...) {
            if (uploadCommandBuffer != VK_NULL_HANDLE) {
                vkFreeCommandBuffers(device, commandPool, 1, &uploadCommandBuffer);
            }
            if (stagingBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, stagingBuffer, nullptr);
            if (stagingMemory != VK_NULL_HANDLE) vkFreeMemory(device, stagingMemory, nullptr);
            throw;
        }
        vkFreeCommandBuffers(device, commandPool, 1, &uploadCommandBuffer);
        vkDestroyBuffer(device, stagingBuffer, nullptr);
        vkFreeMemory(device, stagingMemory, nullptr);

        uiFontImageView = createImageView(uiFontImage, VK_FORMAT_R8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);
        VkDescriptorPoolSize poolSize{};
        poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        poolSize.descriptorCount = 1;
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = 1;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        checkVk(vkCreateDescriptorPool(device, &poolInfo, nullptr, &uiDescriptorPool),
            "Creating UI descriptor pool");
        VkDescriptorSetAllocateInfo setInfo{};
        setInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        setInfo.descriptorPool = uiDescriptorPool;
        setInfo.descriptorSetCount = 1;
        setInfo.pSetLayouts = &uiDescriptorSetLayout;
        checkVk(vkAllocateDescriptorSets(device, &setInfo, &uiDescriptorSet),
            "Allocating UI descriptor set");
        VkDescriptorImageInfo imageInfo{};
        imageInfo.sampler = uiSampler;
        imageInfo.imageView = uiFontImageView;
        imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = uiDescriptorSet;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        write.pImageInfo = &imageInfo;
        vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
    }

    void destroyFontResources() {
        if (device == VK_NULL_HANDLE) return;
        if (uiDescriptorPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(device, uiDescriptorPool, nullptr);
            uiDescriptorPool = VK_NULL_HANDLE;
            uiDescriptorSet = VK_NULL_HANDLE;
        }
        if (uiDescriptorSetLayout != VK_NULL_HANDLE) {
            vkDestroyDescriptorSetLayout(device, uiDescriptorSetLayout, nullptr);
            uiDescriptorSetLayout = VK_NULL_HANDLE;
        }
        if (uiSampler != VK_NULL_HANDLE) {
            vkDestroySampler(device, uiSampler, nullptr);
            uiSampler = VK_NULL_HANDLE;
        }
        if (uiFontImageView != VK_NULL_HANDLE) {
            vkDestroyImageView(device, uiFontImageView, nullptr);
            uiFontImageView = VK_NULL_HANDLE;
        }
        if (uiFontImage != VK_NULL_HANDLE) {
            vkDestroyImage(device, uiFontImage, nullptr);
            uiFontImage = VK_NULL_HANDLE;
        }
        if (uiFontMemory != VK_NULL_HANDLE) {
            vkFreeMemory(device, uiFontMemory, nullptr);
            uiFontMemory = VK_NULL_HANDLE;
        }
    }

    VkShaderModule createShaderModule(const char* filename) {
        const std::string path = std::string(BLOCKHORIZON_SHADER_DIR) + "\\" + filename;
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file) throw std::runtime_error("Unable to open compiled shader: " + path);
        const std::streamsize byteCount = file.tellg();
        if (byteCount <= 0 || byteCount % 4 != 0) {
            throw std::runtime_error("Compiled shader has an invalid SPIR-V size: " + path);
        }
        file.seekg(0);
        std::vector<uint32_t> code(static_cast<size_t>(byteCount) / sizeof(uint32_t));
        if (!file.read(reinterpret_cast<char*>(code.data()), byteCount)) {
            throw std::runtime_error("Unable to read compiled shader: " + path);
        }

        VkShaderModuleCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        createInfo.codeSize = static_cast<size_t>(byteCount);
        createInfo.pCode = code.data();
        VkShaderModule module = VK_NULL_HANDLE;
        checkVk(vkCreateShaderModule(device, &createInfo, nullptr, &module), "Creating Vulkan shader module");
        return module;
    }

    void createSwapchain(uint32_t width, uint32_t height) {
        const SwapchainSupport support = querySwapchainSupport(physicalDevice);
        if ((support.capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) == 0) {
            throw std::runtime_error("The Vulkan surface does not support color-attachment swapchain images.");
        }
        const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(support.formats);
        swapchainExtent = chooseExtent(support.capabilities, width, height);
        uint32_t imageCount = support.capabilities.minImageCount + 1;
        if (support.capabilities.maxImageCount > 0) {
            imageCount = std::min(imageCount, support.capabilities.maxImageCount);
        }

        const QueueFamilies families = findQueueFamilies(physicalDevice);
        const uint32_t queueIndices[] = { *families.graphics, *families.present };
        VkSwapchainCreateInfoKHR createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        createInfo.surface = surface;
        createInfo.minImageCount = imageCount;
        createInfo.imageFormat = surfaceFormat.format;
        createInfo.imageColorSpace = surfaceFormat.colorSpace;
        createInfo.imageExtent = swapchainExtent;
        createInfo.imageArrayLayers = 1;
        createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        if (families.graphics != families.present) {
            createInfo.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
            createInfo.queueFamilyIndexCount = 2;
            createInfo.pQueueFamilyIndices = queueIndices;
        } else {
            createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        }
        createInfo.preTransform = support.capabilities.currentTransform;
        constexpr std::array<VkCompositeAlphaFlagBitsKHR, 4> alphaModes{
            VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
            VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR
        };
        const auto alphaMode = std::find_if(alphaModes.begin(), alphaModes.end(), [&support](VkCompositeAlphaFlagBitsKHR mode) {
            return (support.capabilities.supportedCompositeAlpha & mode) != 0;
        });
        if (alphaMode == alphaModes.end()) {
            throw std::runtime_error("The Vulkan surface has no supported composite-alpha mode.");
        }
        createInfo.compositeAlpha = *alphaMode;
        createInfo.presentMode = VK_PRESENT_MODE_FIFO_KHR;
        createInfo.clipped = VK_TRUE;
        checkVk(vkCreateSwapchainKHR(device, &createInfo, nullptr, &swapchain), "Creating Vulkan swapchain");

        checkVk(vkGetSwapchainImagesKHR(device, swapchain, &imageCount, nullptr), "Enumerating swapchain images");
        swapchainImages.resize(imageCount);
        checkVk(vkGetSwapchainImagesKHR(device, swapchain, &imageCount, swapchainImages.data()),
            "Reading swapchain images");
        swapchainFormat = surfaceFormat.format;
    }

    void createRenderPass() {
        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = swapchainFormat;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

        VkAttachmentDescription depthAttachment{};
        depthAttachment.format = depthFormat;
        depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorReference{};
        colorReference.attachment = 0;
        colorReference.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        VkAttachmentReference depthReference{};
        depthReference.attachment = 1;
        depthReference.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorReference;
        subpass.pDepthStencilAttachment = &depthReference;

        VkSubpassDependency dependency{};
        dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
        dependency.dstSubpass = 0;
        dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
        dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

        const std::array<VkAttachmentDescription, 2> attachments{ colorAttachment, depthAttachment };
        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        renderPassInfo.pAttachments = attachments.data();
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        renderPassInfo.dependencyCount = 1;
        renderPassInfo.pDependencies = &dependency;
        checkVk(vkCreateRenderPass(device, &renderPassInfo, nullptr, &renderPass), "Creating Vulkan render pass");
    }

    void createGraphicsPipeline() {
        VkShaderModule vertexShader = createShaderModule("world.vert.spv");
        VkShaderModule fragmentShader = VK_NULL_HANDLE;
        try {
            fragmentShader = createShaderModule("world.frag.spv");
        } catch (...) {
            vkDestroyShaderModule(device, vertexShader, nullptr);
            throw;
        }

        VkPipelineShaderStageCreateInfo vertexStage{};
        vertexStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        vertexStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        vertexStage.module = vertexShader;
        vertexStage.pName = "main";

        VkPipelineShaderStageCreateInfo fragmentStage{};
        fragmentStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        fragmentStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        fragmentStage.module = fragmentShader;
        fragmentStage.pName = "main";
        const std::array<VkPipelineShaderStageCreateInfo, 2> stages{ vertexStage, fragmentStage };

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(Vertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        const std::array<VkVertexInputAttributeDescription, 2> attributes{{
            { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, static_cast<uint32_t>(offsetof(Vertex, x)) },
            { 1, 0, VK_FORMAT_R8G8B8_UNORM, static_cast<uint32_t>(offsetof(Vertex, r)) }
        }};

        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &binding;
        vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
        vertexInput.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        inputAssembly.primitiveRestartEnable = VK_FALSE;

        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.pViewports = nullptr;
        viewportState.scissorCount = 1;
        viewportState.pScissors = nullptr;
        const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamicState{};
        dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamicState.dynamicStateCount = 2;
        dynamicState.pDynamicStates = dynamicStates;

        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.depthClampEnable = VK_FALSE;
        rasterizer.rasterizerDiscardEnable = VK_FALSE;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
        rasterizer.cullMode = VK_CULL_MODE_NONE;
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterizer.depthBiasEnable = VK_FALSE;
        rasterizer.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depthStencil{};
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = VK_TRUE;
        depthStencil.depthWriteEnable = VK_TRUE;
        depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
        depthStencil.depthBoundsTestEnable = VK_FALSE;
        depthStencil.stencilTestEnable = VK_FALSE;

        VkPipelineColorBlendAttachmentState colorBlendAttachment{};
        colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo colorBlending{};
        colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        colorBlending.logicOpEnable = VK_FALSE;
        colorBlending.attachmentCount = 1;
        colorBlending.pAttachments = &colorBlendAttachment;

        VkPushConstantRange pushConstantRange{};
        pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pushConstantRange.offset = 0;
        pushConstantRange.size = sizeof(PushConstants);
        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &pushConstantRange;
        checkVk(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &pipelineLayout),
            "Creating Vulkan pipeline layout");

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = static_cast<uint32_t>(stages.size());
        pipelineInfo.pStages = stages.data();
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &colorBlending;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = pipelineLayout;
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0;

        const VkResult pipelineResult = vkCreateGraphicsPipelines(
            device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &graphicsPipeline);
        vkDestroyShaderModule(device, fragmentShader, nullptr);
        vkDestroyShaderModule(device, vertexShader, nullptr);
        checkVk(pipelineResult, "Creating Vulkan graphics pipeline");
    }

    void createUiPipeline() {
        VkShaderModule vertexShader = createShaderModule("ui.vert.spv");
        VkShaderModule fragmentShader = VK_NULL_HANDLE;
        try {
            fragmentShader = createShaderModule("ui.frag.spv");
        } catch (...) {
            vkDestroyShaderModule(device, vertexShader, nullptr);
            throw;
        }

        const std::array<VkPipelineShaderStageCreateInfo, 2> stages{{
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                VK_SHADER_STAGE_VERTEX_BIT, vertexShader, "main", nullptr },
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0,
                VK_SHADER_STAGE_FRAGMENT_BIT, fragmentShader, "main", nullptr }
        }};
        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = sizeof(UiVertex);
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        const std::array<VkVertexInputAttributeDescription, 3> attributes{{
            { 0, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(UiVertex, x)) },
            { 1, 0, VK_FORMAT_R32G32_SFLOAT, static_cast<uint32_t>(offsetof(UiVertex, u)) },
            { 2, 0, VK_FORMAT_R8G8B8A8_UNORM, static_cast<uint32_t>(offsetof(UiVertex, r)) }
        }};
        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &binding;
        vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
        vertexInput.pVertexAttributeDescriptions = attributes.data();
        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;
        const VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamicState{};
        dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamicState.dynamicStateCount = 2;
        dynamicState.pDynamicStates = dynamicStates;
        VkPipelineRasterizationStateCreateInfo rasterizer{};
        rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
        rasterizer.cullMode = VK_CULL_MODE_NONE;
        rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rasterizer.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo multisampling{};
        multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineDepthStencilStateCreateInfo depthStencil{};
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = VK_FALSE;
        depthStencil.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.blendEnable = VK_TRUE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo blending{};
        blending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blending.attachmentCount = 1;
        blending.pAttachments = &blendAttachment;

        VkPushConstantRange pushRange{};
        pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
        pushRange.size = sizeof(UiPushConstants);
        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &uiDescriptorSetLayout;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges = &pushRange;
        checkVk(vkCreatePipelineLayout(device, &layoutInfo, nullptr, &uiPipelineLayout),
            "Creating UI pipeline layout");

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = static_cast<uint32_t>(stages.size());
        pipelineInfo.pStages = stages.data();
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &rasterizer;
        pipelineInfo.pMultisampleState = &multisampling;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &blending;
        pipelineInfo.pDynamicState = &dynamicState;
        pipelineInfo.layout = uiPipelineLayout;
        pipelineInfo.renderPass = renderPass;
        pipelineInfo.subpass = 0;
        const VkResult result = vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &uiPipeline);
        vkDestroyShaderModule(device, fragmentShader, nullptr);
        vkDestroyShaderModule(device, vertexShader, nullptr);
        checkVk(result, "Creating Vulkan UI pipeline");
    }

    void createDepthResources() {
        depthImages.resize(swapchainImages.size(), VK_NULL_HANDLE);
        depthImageMemories.resize(swapchainImages.size(), VK_NULL_HANDLE);
        depthImageViews.resize(swapchainImages.size(), VK_NULL_HANDLE);
        for (size_t index = 0; index < swapchainImages.size(); ++index) {
            createImage(
                swapchainExtent.width,
                swapchainExtent.height,
                depthFormat,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                depthImages[index],
                depthImageMemories[index]);
            VkImageAspectFlags aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
            if (depthFormat == VK_FORMAT_D32_SFLOAT_S8_UINT || depthFormat == VK_FORMAT_D24_UNORM_S8_UINT) {
                aspect |= VK_IMAGE_ASPECT_STENCIL_BIT;
            }
            depthImageViews[index] = createImageView(depthImages[index], depthFormat, aspect);
        }
    }

    void createFramebuffers() {
        framebuffers.resize(swapchainImageViews.size(), VK_NULL_HANDLE);
        for (size_t index = 0; index < framebuffers.size(); ++index) {
            const std::array<VkImageView, 2> attachments{ swapchainImageViews[index], depthImageViews[index] };
            VkFramebufferCreateInfo framebufferInfo{};
            framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebufferInfo.renderPass = renderPass;
            framebufferInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
            framebufferInfo.pAttachments = attachments.data();
            framebufferInfo.width = swapchainExtent.width;
            framebufferInfo.height = swapchainExtent.height;
            framebufferInfo.layers = 1;
            checkVk(vkCreateFramebuffer(device, &framebufferInfo, nullptr, &framebuffers[index]),
                "Creating Vulkan framebuffer");
        }
    }

    void createSwapchainResources(uint32_t width, uint32_t height) {
        createSwapchain(width, height);
        renderFinishedSemaphores.resize(swapchainImages.size(), VK_NULL_HANDLE);
        VkSemaphoreCreateInfo semaphoreInfo{};
        semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        for (VkSemaphore& semaphore : renderFinishedSemaphores) {
            checkVk(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore),
                "Creating swapchain-image render-finished semaphore");
        }
        swapchainImageViews.resize(swapchainImages.size(), VK_NULL_HANDLE);
        for (size_t index = 0; index < swapchainImages.size(); ++index) {
            swapchainImageViews[index] = createImageView(
                swapchainImages[index], swapchainFormat, VK_IMAGE_ASPECT_COLOR_BIT);
        }
        createRenderPass();
        createGraphicsPipeline();
        createUiPipeline();
        createDepthResources();
        createFramebuffers();
        imagesInFlight.assign(swapchainImages.size(), VK_NULL_HANDLE);
    }

    void destroySwapchainResources() {
        if (device == VK_NULL_HANDLE) return;
        for (VkFramebuffer framebuffer : framebuffers) {
            if (framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(device, framebuffer, nullptr);
        }
        framebuffers.clear();
        if (graphicsPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, graphicsPipeline, nullptr);
            graphicsPipeline = VK_NULL_HANDLE;
        }
        if (uiPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, uiPipeline, nullptr);
            uiPipeline = VK_NULL_HANDLE;
        }
        if (uiPipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device, uiPipelineLayout, nullptr);
            uiPipelineLayout = VK_NULL_HANDLE;
        }
        if (pipelineLayout != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
            pipelineLayout = VK_NULL_HANDLE;
        }
        if (renderPass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(device, renderPass, nullptr);
            renderPass = VK_NULL_HANDLE;
        }
        for (VkImageView view : depthImageViews) {
            if (view != VK_NULL_HANDLE) vkDestroyImageView(device, view, nullptr);
        }
        for (VkImage image : depthImages) {
            if (image != VK_NULL_HANDLE) vkDestroyImage(device, image, nullptr);
        }
        for (VkDeviceMemory memory : depthImageMemories) {
            if (memory != VK_NULL_HANDLE) vkFreeMemory(device, memory, nullptr);
        }
        depthImageViews.clear();
        depthImages.clear();
        depthImageMemories.clear();
        for (VkSemaphore semaphore : renderFinishedSemaphores) {
            if (semaphore != VK_NULL_HANDLE) vkDestroySemaphore(device, semaphore, nullptr);
        }
        renderFinishedSemaphores.clear();
        for (VkImageView view : swapchainImageViews) {
            if (view != VK_NULL_HANDLE) vkDestroyImageView(device, view, nullptr);
        }
        swapchainImageViews.clear();
        swapchainImages.clear();
        if (swapchain != VK_NULL_HANDLE) {
            vkDestroySwapchainKHR(device, swapchain, nullptr);
            swapchain = VK_NULL_HANDLE;
        }
        imagesInFlight.clear();
    }

    void createCommandPool() {
        const QueueFamilies families = findQueueFamilies(physicalDevice);
        VkCommandPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        poolInfo.queueFamilyIndex = *families.graphics;
        checkVk(vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool), "Creating Vulkan command pool");
    }

    void createFrameResources() {
        std::array<VkCommandBuffer, FramesInFlight> commandBuffers{};
        VkCommandBufferAllocateInfo allocationInfo{};
        allocationInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocationInfo.commandPool = commandPool;
        allocationInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocationInfo.commandBufferCount = FramesInFlight;
        checkVk(vkAllocateCommandBuffers(device, &allocationInfo, commandBuffers.data()),
            "Allocating Vulkan command buffers");

        for (uint32_t index = 0; index < FramesInFlight; ++index) {
            frames[index].commandBuffer = commandBuffers[index];
            VkSemaphoreCreateInfo semaphoreInfo{};
            semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            checkVk(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &frames[index].imageAvailable),
                "Creating image-available semaphore");
            VkFenceCreateInfo fenceInfo{};
            fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
            fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            checkVk(vkCreateFence(device, &fenceInfo, nullptr, &frames[index].inFlight),
                "Creating frame fence");
        }
    }

    void destroyFrameResources() {
        if (device == VK_NULL_HANDLE) return;
        for (FrameData& frame : frames) {
            if (frame.mappedVertices != nullptr && frame.vertexMemory != VK_NULL_HANDLE) {
                vkUnmapMemory(device, frame.vertexMemory);
                frame.mappedVertices = nullptr;
            }
            if (frame.vertexBuffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device, frame.vertexBuffer, nullptr);
                frame.vertexBuffer = VK_NULL_HANDLE;
            }
            if (frame.vertexMemory != VK_NULL_HANDLE) {
                vkFreeMemory(device, frame.vertexMemory, nullptr);
                frame.vertexMemory = VK_NULL_HANDLE;
            }
            if (frame.mappedIndices != nullptr && frame.indexMemory != VK_NULL_HANDLE) {
                vkUnmapMemory(device, frame.indexMemory);
                frame.mappedIndices = nullptr;
            }
            if (frame.indexBuffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device, frame.indexBuffer, nullptr);
                frame.indexBuffer = VK_NULL_HANDLE;
            }
            if (frame.indexMemory != VK_NULL_HANDLE) {
                vkFreeMemory(device, frame.indexMemory, nullptr);
                frame.indexMemory = VK_NULL_HANDLE;
            }
            if (frame.mappedUiVertices != nullptr && frame.uiVertexMemory != VK_NULL_HANDLE) {
                vkUnmapMemory(device, frame.uiVertexMemory);
                frame.mappedUiVertices = nullptr;
            }
            if (frame.uiVertexBuffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device, frame.uiVertexBuffer, nullptr);
                frame.uiVertexBuffer = VK_NULL_HANDLE;
            }
            if (frame.uiVertexMemory != VK_NULL_HANDLE) {
                vkFreeMemory(device, frame.uiVertexMemory, nullptr);
                frame.uiVertexMemory = VK_NULL_HANDLE;
            }
            if (frame.occlusionQueries != VK_NULL_HANDLE) {
                vkDestroyQueryPool(device, frame.occlusionQueries, nullptr);
                frame.occlusionQueries = VK_NULL_HANDLE;
            }
            if (frame.imageAvailable != VK_NULL_HANDLE) {
                vkDestroySemaphore(device, frame.imageAvailable, nullptr);
                frame.imageAvailable = VK_NULL_HANDLE;
            }
            if (frame.inFlight != VK_NULL_HANDLE) {
                vkDestroyFence(device, frame.inFlight, nullptr);
                frame.inFlight = VK_NULL_HANDLE;
            }
            frame.commandBuffer = VK_NULL_HANDLE;
            frame.vertexCapacity = 0;
            frame.indexCapacity = 0;
            frame.uiVertexCapacity = 0;
            frame.queryCapacity = 0;
            frame.queriedChunks.clear();
        }
    }

    void ensureOcclusionQueries(FrameData& frame, uint32_t queryCount) {
        if (queryCount <= frame.queryCapacity) return;
        if (frame.occlusionQueries != VK_NULL_HANDLE) {
            vkDestroyQueryPool(device, frame.occlusionQueries, nullptr);
            frame.occlusionQueries = VK_NULL_HANDLE;
        }

        VkQueryPoolCreateInfo queryPoolInfo{};
        queryPoolInfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
        queryPoolInfo.queryType = VK_QUERY_TYPE_OCCLUSION;
        queryPoolInfo.queryCount = queryCount;
        checkVk(vkCreateQueryPool(device, &queryPoolInfo, nullptr, &frame.occlusionQueries),
            "Creating chunk occlusion-query pool");
        frame.queryCapacity = queryCount;
        frame.queryResults.resize(queryCount);
        frame.queriedChunks.reserve(queryCount);
    }

    void consumeOcclusionQueries(FrameData& frame) {
        if (frame.queriedChunks.empty()) return;
        frame.queryResults.resize(frame.queriedChunks.size());
        const VkResult result = vkGetQueryPoolResults(
            device,
            frame.occlusionQueries,
            0,
            static_cast<uint32_t>(frame.queryResults.size()),
            frame.queryResults.size() * sizeof(frame.queryResults.front()),
            frame.queryResults.data(),
            sizeof(frame.queryResults.front()),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
        if (result == VK_NOT_READY) return;
        checkVk(result, "Reading chunk occlusion-query results");
        for (size_t index = 0; index < frame.queryResults.size(); ++index) {
            if (frame.queryResults[index][1] == 0) continue;
            occlusionResults[frame.queriedChunks[index]] = frame.queryResults[index][0] == 0;
        }
    }

    void updateCameraOcclusionState(const Camera& camera) {
        constexpr float positionInvalidationThreshold = 16.0f;
        constexpr float angleInvalidationThreshold = 45.0f;
        const bool moved = !hasLastCamera ||
            std::abs(camera.x - lastCameraX) > positionInvalidationThreshold ||
            std::abs(camera.y - lastCameraY) > positionInvalidationThreshold ||
            std::abs(camera.z - lastCameraZ) > positionInvalidationThreshold ||
            std::abs(camera.pitch - lastCameraPitch) > angleInvalidationThreshold ||
            std::abs(camera.yaw - lastCameraYaw) > angleInvalidationThreshold;
        if (moved) {
            occlusionResults.clear();
            for (FrameData& frame : frames) frame.queriedChunks.clear();
            lastCameraX = camera.x;
            lastCameraY = camera.y;
            lastCameraZ = camera.z;
            lastCameraPitch = camera.pitch;
            lastCameraYaw = camera.yaw;
            hasLastCamera = true;
        }
    }

    void updateWindowTitle(
        const WorldRenderStats& stats,
        World* world,
        float frameTimeMs,
        float cpuDrawMs,
        float collectMs) {
        ++fpsWindowFrames;
        const auto now = std::chrono::steady_clock::now();
        const std::chrono::duration<float> elapsed = now - fpsWindowStart;
        if (elapsed.count() < 1.0f) return;

        const uint32_t fps = static_cast<uint32_t>(std::lround(fpsWindowFrames / elapsed.count()));
        const size_t loadedColumns = world == nullptr ? 0 : world->getLoadedColumnCount();
        char title[512]{};
        std::snprintf(
            title,
            sizeof(title),
            "BlockHorizon | GPU %s | FPS %u | Frame Time %.2f ms | CPU Draw %.2f ms (Collect %.2f ms) | Drawn/Frustum/Loaded %zu/%zu/%zu | LOD0/1/2 %zu/%zu/%zu | Draw Calls %zu | Verts %zu",
            selectedDeviceProperties.deviceName,
            fps,
            frameTimeMs,
            cpuDrawMs,
            collectMs,
            stats.drawnSections,
            stats.frustumSections,
            loadedColumns,
            stats.lod0Sections,
            stats.lod1Sections,
            stats.lod2Sections,
            stats.drawCalls,
            stats.renderedVertices);
        SetWindowTextA(window, title);
        fpsWindowFrames = 0;
        fpsWindowStart = now;
    }

    void ensureVertexBuffer(FrameData& frame, VkDeviceSize requiredSize) {
        if (requiredSize <= frame.vertexCapacity) return;
        if (frame.mappedVertices != nullptr) {
            vkUnmapMemory(device, frame.vertexMemory);
            frame.mappedVertices = nullptr;
        }
        if (frame.vertexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, frame.vertexBuffer, nullptr);
        if (frame.vertexMemory != VK_NULL_HANDLE) vkFreeMemory(device, frame.vertexMemory, nullptr);
        frame.vertexBuffer = VK_NULL_HANDLE;
        frame.vertexMemory = VK_NULL_HANDLE;
        frame.vertexCapacity = 0;

        VkDeviceSize capacity = std::max<VkDeviceSize>(4096, frame.vertexCapacity);
        while (capacity < requiredSize) {
            if (capacity > std::numeric_limits<VkDeviceSize>::max() / 2) {
                capacity = requiredSize;
                break;
            }
            capacity *= 2;
        }
        createBuffer(
            capacity,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            frame.vertexBuffer,
            frame.vertexMemory);
        checkVk(vkMapMemory(device, frame.vertexMemory, 0, capacity, 0, &frame.mappedVertices),
            "Mapping Vulkan vertex buffer");
        frame.vertexCapacity = capacity;
    }

    void ensureIndexBuffer(FrameData& frame, VkDeviceSize requiredSize) {
        if (requiredSize <= frame.indexCapacity) return;
        if (frame.mappedIndices != nullptr) {
            vkUnmapMemory(device, frame.indexMemory);
            frame.mappedIndices = nullptr;
        }
        if (frame.indexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, frame.indexBuffer, nullptr);
        if (frame.indexMemory != VK_NULL_HANDLE) vkFreeMemory(device, frame.indexMemory, nullptr);
        frame.indexBuffer = VK_NULL_HANDLE;
        frame.indexMemory = VK_NULL_HANDLE;
        frame.indexCapacity = 0;

        VkDeviceSize capacity = 4096;
        while (capacity < requiredSize) {
            if (capacity > std::numeric_limits<VkDeviceSize>::max() / 2) {
                capacity = requiredSize;
                break;
            }
            capacity *= 2;
        }
        createBuffer(
            capacity,
            VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            frame.indexBuffer,
            frame.indexMemory);
        checkVk(vkMapMemory(device, frame.indexMemory, 0, capacity, 0, &frame.mappedIndices),
            "Mapping Vulkan index buffer");
        frame.indexCapacity = capacity;
    }

    void ensureUiVertexBuffer(FrameData& frame, VkDeviceSize requiredSize) {
        if (requiredSize <= frame.uiVertexCapacity) return;
        if (frame.mappedUiVertices != nullptr) {
            vkUnmapMemory(device, frame.uiVertexMemory);
            frame.mappedUiVertices = nullptr;
        }
        if (frame.uiVertexBuffer != VK_NULL_HANDLE) vkDestroyBuffer(device, frame.uiVertexBuffer, nullptr);
        if (frame.uiVertexMemory != VK_NULL_HANDLE) vkFreeMemory(device, frame.uiVertexMemory, nullptr);
        frame.uiVertexBuffer = VK_NULL_HANDLE;
        frame.uiVertexMemory = VK_NULL_HANDLE;
        frame.uiVertexCapacity = 0;

        VkDeviceSize capacity = 4096;
        while (capacity < requiredSize) {
            if (capacity > std::numeric_limits<VkDeviceSize>::max() / 2) {
                capacity = requiredSize;
                break;
            }
            capacity *= 2;
        }
        createBuffer(
            capacity,
            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            frame.uiVertexBuffer,
            frame.uiVertexMemory);
        checkVk(vkMapMemory(device, frame.uiVertexMemory, 0, capacity, 0, &frame.mappedUiVertices),
            "Mapping Vulkan UI vertex buffer");
        frame.uiVertexCapacity = capacity;
    }

    void recordCommandBuffer(
        FrameData& frame,
        uint32_t imageIndex,
        const Matrix4& viewProjection,
        const Camera& camera,
        bool cameraUnderwater,
        const std::vector<ChunkDrawRange>& ranges,
        const std::vector<UiVertex>& uiVertices) {
        checkVk(vkResetCommandBuffer(frame.commandBuffer, 0), "Resetting Vulkan command buffer");
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        checkVk(vkBeginCommandBuffer(frame.commandBuffer, &beginInfo), "Beginning Vulkan command buffer");
        frame.queriedChunks.clear();
        if (!ranges.empty()) {
            vkCmdResetQueryPool(frame.commandBuffer, frame.occlusionQueries, 0, static_cast<uint32_t>(ranges.size()));
        }

        std::array<VkClearValue, 2> clearValues{};
        clearValues[0].color = cameraUnderwater
            ? VkClearColorValue{ { 0.025f, 0.14f, 0.26f, 1.0f } }
            : VkClearColorValue{ { 0.53f, 0.81f, 0.92f, 1.0f } };
        clearValues[1].depthStencil = { 1.0f, 0 };
        VkRenderPassBeginInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        renderPassInfo.renderPass = renderPass;
        renderPassInfo.framebuffer = framebuffers[imageIndex];
        renderPassInfo.renderArea = { { 0, 0 }, swapchainExtent };
        renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
        renderPassInfo.pClearValues = clearValues.data();
        vkCmdBeginRenderPass(frame.commandBuffer, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline);

        VkViewport viewport{};
        viewport.width = static_cast<float>(swapchainExtent.width);
        viewport.height = static_cast<float>(swapchainExtent.height);
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        VkRect2D scissor{ { 0, 0 }, swapchainExtent };
        vkCmdSetViewport(frame.commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(frame.commandBuffer, 0, 1, &scissor);

        if (!ranges.empty()) {
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(frame.commandBuffer, 0, 1, &frame.vertexBuffer, &offset);
            vkCmdBindIndexBuffer(frame.commandBuffer, frame.indexBuffer, 0, VK_INDEX_TYPE_UINT32);
            uint32_t queryIndex = 0;
            for (const ChunkDrawRange& range : ranges) {
                PushConstants constants{};
                std::copy(viewProjection.values.begin(), viewProjection.values.end(), constants.viewProjection);
                constants.chunkOffset[0] = range.offsetX;
                constants.chunkOffset[1] = range.offsetY;
                constants.chunkOffset[2] = range.offsetZ;
                constants.chunkOffset[3] = 0.0f;
                constants.cameraWater[0] = camera.x;
                constants.cameraWater[1] = camera.y;
                constants.cameraWater[2] = camera.z;
                constants.cameraWater[3] = cameraUnderwater ? 1.0f : 0.0f;
                vkCmdPushConstants(
                    frame.commandBuffer,
                    pipelineLayout,
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0,
                    sizeof(constants),
                    &constants);
                vkCmdBeginQuery(frame.commandBuffer, frame.occlusionQueries, queryIndex, 0);
                vkCmdDrawIndexed(frame.commandBuffer, range.indexCount, 1, range.firstIndex, 0, 0);
                vkCmdEndQuery(frame.commandBuffer, frame.occlusionQueries, queryIndex);
                frame.queriedChunks.push_back({ range.chunkX, range.chunkY, range.chunkZ });
                ++queryIndex;
            }
        }
        if (!uiVertices.empty()) {
            vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, uiPipeline);
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(frame.commandBuffer, 0, 1, &frame.uiVertexBuffer, &offset);
            vkCmdBindDescriptorSets(
                frame.commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                uiPipelineLayout,
                0,
                1,
                &uiDescriptorSet,
                0,
                nullptr);
            const UiPushConstants constants{ {
                static_cast<float>(swapchainExtent.width),
                static_cast<float>(swapchainExtent.height)
            } };
            vkCmdPushConstants(
                frame.commandBuffer,
                uiPipelineLayout,
                VK_SHADER_STAGE_VERTEX_BIT,
                0,
                sizeof(constants),
                &constants);
            vkCmdDraw(frame.commandBuffer, static_cast<uint32_t>(uiVertices.size()), 1, 0, 0);
        }
        vkCmdEndRenderPass(frame.commandBuffer);
        checkVk(vkEndCommandBuffer(frame.commandBuffer), "Ending Vulkan command buffer");
    }

    void recreateSwapchain(uint32_t width, uint32_t height) {
        if (width == 0 || height == 0) return;
        checkVk(vkDeviceWaitIdle(device), "Waiting for Vulkan device before swapchain recreation");
        destroySwapchainResources();
        createSwapchainResources(width, height);
        requestedWidth = width;
        requestedHeight = height;
    }

    void drawFrame(
        World* world,
        const Camera& camera,
        int64_t playerChunkX,
        int64_t playerChunkZ,
        int renderDistance,
        uint32_t width,
        uint32_t height,
        const std::vector<UiVertex>& uiVertices) {
        if (width == 0 || height == 0) return;
        if (width != requestedWidth || height != requestedHeight) {
            recreateSwapchain(width, height);
        }

        const auto frameStart = std::chrono::steady_clock::now();
        const float frameTimeMs = std::chrono::duration<float, std::milli>(
            frameStart - lastFrameStart).count();
        lastFrameStart = frameStart;
        FrameData& frame = frames[currentFrame];
        checkVk(vkWaitForFences(device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX), "Waiting for frame fence");
        if (world != lastWorld) {
            occlusionResults.clear();
            for (FrameData& pendingFrame : frames) pendingFrame.queriedChunks.clear();
            hasLastCamera = false;
            lastWorld = world;
            lastWorldVisibilityRevision = world == nullptr ? 0 : world->getVisibilityRevision();
        }
        if (world != nullptr && lastWorldVisibilityRevision != world->getVisibilityRevision()) {
            occlusionResults.clear();
            for (FrameData& pendingFrame : frames) pendingFrame.queriedChunks.clear();
            lastWorldVisibilityRevision = world->getVisibilityRevision();
        }
        if (world != nullptr) updateCameraOcclusionState(camera);
        consumeOcclusionQueries(frame);

        const float aspectRatio = static_cast<float>(swapchainExtent.width) /
            static_cast<float>(swapchainExtent.height);
        const Matrix4 viewProjection = camera.viewProjection(aspectRatio);
        const bool cameraUnderwater = world != nullptr &&
            world->getBlockWorldId(
                static_cast<int64_t>(std::floor(camera.x)),
                static_cast<int64_t>(std::floor(camera.y)),
                static_cast<int64_t>(std::floor(camera.z))) == 10;
        WorldRenderStats stats;
        const auto collectStart = std::chrono::steady_clock::now();
        collectWorldMeshes(
            worldMeshCache,
            world,
            playerChunkX,
            playerChunkZ,
            renderDistance,
            viewProjection,
            stats,
            occlusionResults);
        const float collectMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - collectStart).count();

        if (frame.meshGeneration != worldMeshCache.geometryGeneration) {
            if (!worldMeshCache.vertices.empty()) {
                const VkDeviceSize vertexDataSize = static_cast<VkDeviceSize>(
                    worldMeshCache.vertices.size() * sizeof(Vertex));
                ensureVertexBuffer(frame, vertexDataSize);
                std::memcpy(frame.mappedVertices, worldMeshCache.vertices.data(),
                    static_cast<size_t>(vertexDataSize));
            }
            if (!worldMeshCache.indices.empty()) {
                const VkDeviceSize indexDataSize = static_cast<VkDeviceSize>(
                    worldMeshCache.indices.size() * sizeof(uint32_t));
                ensureIndexBuffer(frame, indexDataSize);
                std::memcpy(frame.mappedIndices, worldMeshCache.indices.data(),
                    static_cast<size_t>(indexDataSize));
            }
            frame.meshGeneration = worldMeshCache.geometryGeneration;
        }
        if (!uiVertices.empty()) {
            if (uiVertices.size() > std::numeric_limits<uint32_t>::max()) {
                throw std::length_error("UI vertex count exceeds Vulkan's draw limit.");
            }
            const VkDeviceSize uiDataSize = static_cast<VkDeviceSize>(uiVertices.size() * sizeof(UiVertex));
            ensureUiVertexBuffer(frame, uiDataSize);
            std::memcpy(frame.mappedUiVertices, uiVertices.data(), static_cast<size_t>(uiDataSize));
        }
        ensureOcclusionQueries(frame, static_cast<uint32_t>(worldMeshCache.visibleRanges.size()));

        uint32_t imageIndex = 0;
        const VkResult acquireResult = vkAcquireNextImageKHR(
            device, swapchain, UINT64_MAX, frame.imageAvailable, VK_NULL_HANDLE, &imageIndex);
        if (acquireResult == VK_ERROR_OUT_OF_DATE_KHR) {
            recreateSwapchain(width, height);
            return;
        }
        if (acquireResult != VK_SUCCESS && acquireResult != VK_SUBOPTIMAL_KHR) {
            checkVk(acquireResult, "Acquiring swapchain image");
        }

        if (imagesInFlight[imageIndex] != VK_NULL_HANDLE) {
            checkVk(vkWaitForFences(device, 1, &imagesInFlight[imageIndex], VK_TRUE, UINT64_MAX),
                "Waiting for swapchain image fence");
        }
        imagesInFlight[imageIndex] = frame.inFlight;
        recordCommandBuffer(
            frame, imageIndex, viewProjection, camera, cameraUnderwater,
            worldMeshCache.visibleRanges, uiVertices);
        const float cpuDrawMs = std::chrono::duration<float, std::milli>(
            std::chrono::steady_clock::now() - frameStart).count();
        updateWindowTitle(stats, world, frameTimeMs, cpuDrawMs, collectMs);

        checkVk(vkResetFences(device, 1, &frame.inFlight), "Resetting frame fence");
        const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo submitInfo{};
        submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        submitInfo.waitSemaphoreCount = 1;
        submitInfo.pWaitSemaphores = &frame.imageAvailable;
        submitInfo.pWaitDstStageMask = &waitStage;
        submitInfo.commandBufferCount = 1;
        submitInfo.pCommandBuffers = &frame.commandBuffer;
        submitInfo.signalSemaphoreCount = 1;
        submitInfo.pSignalSemaphores = &renderFinishedSemaphores[imageIndex];
        checkVk(vkQueueSubmit(graphicsQueue, 1, &submitInfo, frame.inFlight), "Submitting Vulkan frame");

        VkPresentInfoKHR presentInfo{};
        presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &renderFinishedSemaphores[imageIndex];
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &swapchain;
        presentInfo.pImageIndices = &imageIndex;
        const VkResult presentResult = vkQueuePresentKHR(presentQueue, &presentInfo);
        if (presentResult == VK_ERROR_OUT_OF_DATE_KHR || presentResult == VK_SUBOPTIMAL_KHR ||
            acquireResult == VK_SUBOPTIMAL_KHR) {
            recreateSwapchain(width, height);
        } else {
            checkVk(presentResult, "Presenting Vulkan frame");
        }
        currentFrame = (currentFrame + 1) % FramesInFlight;
    }
};

VulkanRenderer::VulkanRenderer() : implementation(std::make_unique<Impl>()) {}

VulkanRenderer::~VulkanRenderer() = default;

void VulkanRenderer::initialize(void* nativeWindow, uint32_t width, uint32_t height) {
    implementation->initialize(static_cast<HWND>(nativeWindow), width, height);
}

void VulkanRenderer::drawFrame(
    World* world,
    const Camera& camera,
    int64_t playerChunkX,
    int64_t playerChunkZ,
    int renderDistance,
    uint32_t width,
    uint32_t height,
    const std::vector<UiVertex>& uiVertices) {
    implementation->drawFrame(world, camera, playerChunkX, playerChunkZ, renderDistance, width, height, uiVertices);
}

void VulkanRenderer::waitIdle() {
    if (implementation->device != VK_NULL_HANDLE) {
        checkVk(vkDeviceWaitIdle(implementation->device), "Waiting for Vulkan device");
    }
}
