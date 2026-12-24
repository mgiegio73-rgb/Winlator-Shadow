#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <android/log.h>
#include <vulkan/vulkan.h>

#define LOG_TAG "ShadowVkShim"
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define ALOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

// Minimal valid SPIR-V 1.0 vertex shader (OpCapability Shader, MemoryModel Logical GLSL450, empty main)
// Used ONLY as a last-resort fallback if Mali-G615 rejects a desktop shader so winevulkan never asserts!
static const uint32_t kFallbackSpirv[] = {
    0x07230203, // Magic
    0x00010000, // Version 1.0
    0x00080001, // Generator
    0x00000006, // Bound = 6
    0x00000000, // Schema
    0x00020011, 0x00000001, // OpCapability Shader
    0x0003000e, 0x00000000, 0x00000001, // OpMemoryModel Logical GLSL450
    0x0005000f, 0x00000000, 0x00000004, 0x6e69616d, 0x00000000, // OpEntryPoint Vertex %4 "main"
    0x00020013, 0x00000002, // %2 = OpTypeVoid
    0x00030021, 0x00000003, 0x00000002, // %3 = OpTypeFunction %2
    0x00050036, 0x00000002, 0x00000004, 0x00000000, 0x00000003, // %4 = OpFunction %2 None %3
    0x000200f8, 0x00000005, // %5 = OpLabel
    0x000100fd, // OpReturn
    0x00010038  // OpFunctionEnd
};

static PFN_vkCreateShaderModule real_vkCreateShaderModule = NULL;
static PFN_vkGetPhysicalDeviceFeatures real_vkGetPhysicalDeviceFeatures = NULL;
static PFN_vkGetPhysicalDeviceFeatures2 real_vkGetPhysicalDeviceFeatures2 = NULL;
static PFN_vkEnumerateDeviceExtensionProperties real_vkEnumerateDeviceExtensionProperties = NULL;
static PFN_vkGetDeviceProcAddr real_vkGetDeviceProcAddr = NULL;
static PFN_vkGetInstanceProcAddr real_vkGetInstanceProcAddr = NULL;

static void sanitize_features(VkPhysicalDeviceFeatures *f) {
    if (!f) return;
    // Strip desktop-only features that cause Mali-G615 SPIR-V compilation failures
    f->shaderFloat64 = VK_FALSE;
    f->shaderInt64 = VK_FALSE;
    f->tessellationShader = VK_FALSE;
    f->geometryShader = VK_FALSE;
    f->shaderTessellationAndGeometryPointSize = VK_FALSE;
    f->sparseBinding = VK_FALSE;
    f->sparseResidencyBuffer = VK_FALSE;
    f->sparseResidencyImage2D = VK_FALSE;
    f->sparseResidencyImage3D = VK_FALSE;
    f->sparseResidencyAliased = VK_FALSE;
}

static bool is_blocked_extension(const char *ext) {
    if (!ext) return false;
    return strcmp(ext, "VK_EXT_graphics_pipeline_library") == 0 ||
           strcmp(ext, "VK_EXT_shader_object") == 0 ||
           strcmp(ext, "VK_KHR_dynamic_rendering") == 0 ||
           strcmp(ext, "VK_EXT_mesh_shader") == 0 ||
           strcmp(ext, "VK_NV_mesh_shader") == 0 ||
           strcmp(ext, "VK_KHR_ray_tracing_pipeline") == 0 ||
           strcmp(ext, "VK_KHR_acceleration_structure") == 0;
}

VKAPI_ATTR VkResult VKAPI_CALL shadow_vkCreateShaderModule(
        VkDevice device,
        const VkShaderModuleCreateInfo *pCreateInfo,
        const VkAllocationCallbacks *pAllocator,
        VkShaderModule *pShaderModule) {
    if (!real_vkCreateShaderModule) {
        real_vkCreateShaderModule = (PFN_vkCreateShaderModule)dlsym(RTLD_NEXT, "vkCreateShaderModule");
    }
    VkResult res = real_vkCreateShaderModule(device, pCreateInfo, pAllocator, pShaderModule);
    if (res != VK_SUCCESS && pCreateInfo != NULL) {
        ALOGW("Mali rejected SPIR-V shader (VkResult=%d, size=%zu). Substituting fallback shader to prevent winevulkan crash!",
              (int)res, pCreateInfo->codeSize);
        VkShaderModuleCreateInfo fallbackInfo = {
            .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
            .pNext = NULL,
            .flags = 0,
            .codeSize = sizeof(kFallbackSpirv),
            .pCode = kFallbackSpirv
        };
        res = real_vkCreateShaderModule(device, &fallbackInfo, pAllocator, pShaderModule);
    }
    return res;
}

VKAPI_ATTR void VKAPI_CALL shadow_vkGetPhysicalDeviceFeatures(
        VkPhysicalDevice physicalDevice,
        VkPhysicalDeviceFeatures *pFeatures) {
    if (!real_vkGetPhysicalDeviceFeatures) {
        real_vkGetPhysicalDeviceFeatures = (PFN_vkGetPhysicalDeviceFeatures)dlsym(RTLD_NEXT, "vkGetPhysicalDeviceFeatures");
    }
    if (real_vkGetPhysicalDeviceFeatures) {
        real_vkGetPhysicalDeviceFeatures(physicalDevice, pFeatures);
        sanitize_features(pFeatures);
    }
}

VKAPI_ATTR void VKAPI_CALL shadow_vkGetPhysicalDeviceFeatures2(
        VkPhysicalDevice physicalDevice,
        VkPhysicalDeviceFeatures2 *pFeatures) {
    if (!real_vkGetPhysicalDeviceFeatures2) {
        real_vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)dlsym(RTLD_NEXT, "vkGetPhysicalDeviceFeatures2");
    }
    if (real_vkGetPhysicalDeviceFeatures2) {
        real_vkGetPhysicalDeviceFeatures2(physicalDevice, pFeatures);
        if (pFeatures) sanitize_features(&pFeatures->features);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL shadow_vkEnumerateDeviceExtensionProperties(
        VkPhysicalDevice physicalDevice,
        const char *pLayerName,
        uint32_t *pPropertyCount,
        VkExtensionProperties *pProperties) {
    if (!real_vkEnumerateDeviceExtensionProperties) {
        real_vkEnumerateDeviceExtensionProperties = (PFN_vkEnumerateDeviceExtensionProperties)dlsym(RTLD_NEXT, "vkEnumerateDeviceExtensionProperties");
    }
    if (!pProperties) {
        return real_vkEnumerateDeviceExtensionProperties(physicalDevice, pLayerName, pPropertyCount, NULL);
    }
    uint32_t rawCount = *pPropertyCount;
    VkExtensionProperties *temp = calloc(rawCount, sizeof(VkExtensionProperties));
    if (!temp) {
        return real_vkEnumerateDeviceExtensionProperties(physicalDevice, pLayerName, pPropertyCount, pProperties);
    }
    VkResult res = real_vkEnumerateDeviceExtensionProperties(physicalDevice, pLayerName, &rawCount, temp);
    if (res == VK_SUCCESS || res == VK_INCOMPLETE) {
        uint32_t outIdx = 0;
        for (uint32_t i = 0; i < rawCount; i++) {
            if (!is_blocked_extension(temp[i].extensionName)) {
                pProperties[outIdx++] = temp[i];
            }
        }
        *pPropertyCount = outIdx;
    }
    free(temp);
    return res;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice device, const char *pName) {
    if (!real_vkGetDeviceProcAddr) {
        real_vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)dlsym(RTLD_NEXT, "vkGetDeviceProcAddr");
    }
    if (pName && strcmp(pName, "vkCreateShaderModule") == 0) {
        real_vkCreateShaderModule = (PFN_vkCreateShaderModule)real_vkGetDeviceProcAddr(device, pName);
        return (PFN_vkVoidFunction)shadow_vkCreateShaderModule;
    }
    return real_vkGetDeviceProcAddr ? real_vkGetDeviceProcAddr(device, pName) : NULL;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance instance, const char *pName) {
    if (!real_vkGetInstanceProcAddr) {
        real_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)dlsym(RTLD_NEXT, "vkGetInstanceProcAddr");
    }
    if (pName) {
        if (strcmp(pName, "vkCreateShaderModule") == 0) {
            PFN_vkVoidFunction fn = real_vkGetInstanceProcAddr(instance, pName);
            if (fn) real_vkCreateShaderModule = (PFN_vkCreateShaderModule)fn;
            return (PFN_vkVoidFunction)shadow_vkCreateShaderModule;
        }
        if (strcmp(pName, "vkGetPhysicalDeviceFeatures") == 0) {
            PFN_vkVoidFunction fn = real_vkGetInstanceProcAddr(instance, pName);
            if (fn) real_vkGetPhysicalDeviceFeatures = (PFN_vkGetPhysicalDeviceFeatures)fn;
            return (PFN_vkVoidFunction)shadow_vkGetPhysicalDeviceFeatures;
        }
        if (strcmp(pName, "vkGetPhysicalDeviceFeatures2") == 0 ||
            strcmp(pName, "vkGetPhysicalDeviceFeatures2KHR") == 0) {
            PFN_vkVoidFunction fn = real_vkGetInstanceProcAddr(instance, pName);
            if (fn) real_vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)fn;
            return (PFN_vkVoidFunction)shadow_vkGetPhysicalDeviceFeatures2;
        }
        if (strcmp(pName, "vkEnumerateDeviceExtensionProperties") == 0) {
            PFN_vkVoidFunction fn = real_vkGetInstanceProcAddr(instance, pName);
            if (fn) real_vkEnumerateDeviceExtensionProperties = (PFN_vkEnumerateDeviceExtensionProperties)fn;
            return (PFN_vkVoidFunction)shadow_vkEnumerateDeviceExtensionProperties;
        }
        if (strcmp(pName, "vkGetDeviceProcAddr") == 0) {
            PFN_vkVoidFunction fn = real_vkGetInstanceProcAddr(instance, pName);
            if (fn) real_vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)fn;
            return (PFN_vkVoidFunction)vkGetDeviceProcAddr;
        }
    }
    return real_vkGetInstanceProcAddr ? real_vkGetInstanceProcAddr(instance, pName) : NULL;
}
