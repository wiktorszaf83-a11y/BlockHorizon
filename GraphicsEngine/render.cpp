#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#include <Windows.h>
#include <vulkan/vulkan.h>

#include "render.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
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
    VkQueryPool occlusionQueries = VK_NULL_HANDLE;
    uint32_t queryCapacity = 0;
    std::vector<ChunkPos> queriedChunks;
};

struct PushConstants {
    float viewProjection[16];
    float chunkOffset[4];
};
static_assert(sizeof(PushConstants) <= 128);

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
}

struct VulkanRenderer::Impl {
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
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
    VkPipeline occlusionPipeline = VK_NULL_HANDLE;
    std::vector<VkFramebuffer> framebuffers;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    std::array<FrameData, FramesInFlight> frames{};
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
        createSwapchainResources(width, height);
        createFrameResources();
    }

    void cleanup() {
        if (device != VK_NULL_HANDLE) vkDeviceWaitIdle(device);
        destroyFrameResources();
        destroySwapchainResources();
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
        for (VkPhysicalDevice candidate : devices) {
            if (!findQueueFamilies(candidate).complete() || !supportsSwapchainExtension(candidate)) continue;
            const SwapchainSupport support = querySwapchainSupport(candidate);
            if (support.formats.empty() || support.presentModes.empty()) continue;

            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(candidate, &properties);
            if (properties.apiVersion < VK_API_VERSION_1_0) continue;

            physicalDevice = candidate;
            break;
        }
        if (physicalDevice == VK_NULL_HANDLE) {
            throw std::runtime_error("No Vulkan device supports graphics, presentation, and swapchains.");
        }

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
        rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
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
        pushConstantRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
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
        depthStencil.depthWriteEnable = VK_FALSE;
        colorBlendAttachment.colorWriteMask = 0;
        const VkResult occlusionPipelineResult = pipelineResult == VK_SUCCESS ?
            vkCreateGraphicsPipelines(
                device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &occlusionPipeline) :
            pipelineResult;
        vkDestroyShaderModule(device, fragmentShader, nullptr);
        vkDestroyShaderModule(device, vertexShader, nullptr);
        checkVk(pipelineResult, "Creating Vulkan graphics pipeline");
        checkVk(occlusionPipelineResult, "Creating Vulkan occlusion-query pipeline");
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
        if (occlusionPipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(device, occlusionPipeline, nullptr);
            occlusionPipeline = VK_NULL_HANDLE;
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
    }

    void consumeOcclusionQueries(FrameData& frame) {
        if (frame.queriedChunks.empty()) return;
        std::vector<uint64_t> sampleCounts(frame.queriedChunks.size());
        checkVk(vkGetQueryPoolResults(
            device,
            frame.occlusionQueries,
            0,
            static_cast<uint32_t>(sampleCounts.size()),
            sampleCounts.size() * sizeof(uint64_t),
            sampleCounts.data(),
            sizeof(uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
            "Reading chunk occlusion-query results");
        for (size_t index = 0; index < sampleCounts.size(); ++index) {
            occlusionResults[frame.queriedChunks[index]] = sampleCounts[index] == 0;
        }
    }

    void updateCameraOcclusionState(const Camera& camera) {
        const bool moved = !hasLastCamera ||
            std::abs(camera.x - lastCameraX) > 0.25f ||
            std::abs(camera.y - lastCameraY) > 0.25f ||
            std::abs(camera.z - lastCameraZ) > 0.25f ||
            std::abs(camera.pitch - lastCameraPitch) > 0.5f ||
            std::abs(camera.yaw - lastCameraYaw) > 0.5f;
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

    void updateWindowTitle(const WorldRenderStats& stats) {
        ++fpsWindowFrames;
        const auto now = std::chrono::steady_clock::now();
        const std::chrono::duration<float> elapsed = now - fpsWindowStart;
        if (elapsed.count() < 1.0f) return;

        const uint32_t fps = static_cast<uint32_t>(std::lround(fpsWindowFrames / elapsed.count()));
        char title[256]{};
        std::snprintf(
            title,
            sizeof(title),
            "BlockHorizon | FPS %u | Visible Chunks %zu / %zu | Draw Calls %zu | Rendered Vertices %zu",
            fps,
            stats.visibleChunks,
            stats.totalChunks,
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

    void recordCommandBuffer(
        FrameData& frame,
        uint32_t imageIndex,
        const Matrix4& viewProjection,
        const std::vector<ChunkDrawRange>& ranges) {
        checkVk(vkResetCommandBuffer(frame.commandBuffer, 0), "Resetting Vulkan command buffer");
        VkCommandBufferBeginInfo beginInfo{};
        beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        checkVk(vkBeginCommandBuffer(frame.commandBuffer, &beginInfo), "Beginning Vulkan command buffer");
        frame.queriedChunks.clear();
        if (!ranges.empty()) {
            vkCmdResetQueryPool(frame.commandBuffer, frame.occlusionQueries, 0, static_cast<uint32_t>(ranges.size()));
        }

        std::array<VkClearValue, 2> clearValues{};
        clearValues[0].color = { { 0.53f, 0.81f, 0.92f, 1.0f } };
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
            VkPipeline boundPipeline = graphicsPipeline;
            uint32_t queryIndex = 0;
            for (const ChunkDrawRange& range : ranges) {
                const ChunkPos chunk{ range.chunkX, range.chunkY, range.chunkZ };
                const auto occlusion = occlusionResults.find(chunk);
                const bool occluded = occlusion != occlusionResults.end() && occlusion->second;
                const VkPipeline requiredPipeline = occluded ? occlusionPipeline : graphicsPipeline;
                if (requiredPipeline != boundPipeline) {
                    vkCmdBindPipeline(frame.commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, requiredPipeline);
                    boundPipeline = requiredPipeline;
                }

                PushConstants constants{};
                std::copy(viewProjection.values.begin(), viewProjection.values.end(), constants.viewProjection);
                constants.chunkOffset[0] = range.offsetX;
                constants.chunkOffset[1] = range.offsetY;
                constants.chunkOffset[2] = range.offsetZ;
                constants.chunkOffset[3] = 0.0f;
                vkCmdPushConstants(
                    frame.commandBuffer,
                    pipelineLayout,
                    VK_SHADER_STAGE_VERTEX_BIT,
                    0,
                    sizeof(constants),
                    &constants);
                vkCmdBeginQuery(frame.commandBuffer, frame.occlusionQueries, queryIndex, 0);
                vkCmdDraw(frame.commandBuffer, range.vertexCount, 1, range.firstVertex, 0);
                vkCmdEndQuery(frame.commandBuffer, frame.occlusionQueries, queryIndex);
                frame.queriedChunks.push_back(chunk);
                ++queryIndex;
            }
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
        uint32_t height) {
        if (width == 0 || height == 0) return;
        if (width != requestedWidth || height != requestedHeight) {
            recreateSwapchain(width, height);
        }

        FrameData& frame = frames[currentFrame];
        checkVk(vkWaitForFences(device, 1, &frame.inFlight, VK_TRUE, UINT64_MAX), "Waiting for frame fence");
        updateCameraOcclusionState(camera);
        consumeOcclusionQueries(frame);

        const float aspectRatio = static_cast<float>(swapchainExtent.width) /
            static_cast<float>(swapchainExtent.height);
        const Matrix4 viewProjection = camera.viewProjection(aspectRatio);
        std::vector<Vertex> vertices;
        std::vector<ChunkDrawRange> ranges;
        WorldRenderStats stats;
        collectWorldMeshes(
            world,
            playerChunkX,
            playerChunkZ,
            camera.y,
            renderDistance,
            viewProjection,
            vertices,
            ranges,
            stats);
        updateWindowTitle(stats);

        if (!vertices.empty()) {
            const VkDeviceSize vertexDataSize = static_cast<VkDeviceSize>(vertices.size() * sizeof(Vertex));
            ensureVertexBuffer(frame, vertexDataSize);
            std::memcpy(frame.mappedVertices, vertices.data(), static_cast<size_t>(vertexDataSize));
        }
        ensureOcclusionQueries(frame, static_cast<uint32_t>(ranges.size()));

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
        recordCommandBuffer(frame, imageIndex, viewProjection, ranges);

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
    uint32_t height) {
    implementation->drawFrame(world, camera, playerChunkX, playerChunkZ, renderDistance, width, height);
}

void VulkanRenderer::waitIdle() {
    if (implementation->device != VK_NULL_HANDLE) {
        checkVk(vkDeviceWaitIdle(implementation->device), "Waiting for Vulkan device");
    }
}
