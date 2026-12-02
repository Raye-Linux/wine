/* A Vulkan loader with one made-up GPU, for test_gpu_probe.py.
 * FAKE_VK_API: "1.3" (default) or "1.2"; FAKE_VK_CPU=1: a CPU device;
 * FAKE_VK_DROP: a feature the GPU lacks (descriptorIndexing,
 * dynamicRendering, geometryShader). SPDX-License-Identifier: LGPL-2.1-or-later */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <stdlib.h>
#include <string.h>

static VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *i, const VkAllocationCallbacks *a, VkInstance *out)
{
    (void)i; (void)a;
    *out = (VkInstance)(void *)0x1;
    return VK_SUCCESS;
}

static void VKAPI_CALL destroy_instance(VkInstance i, const VkAllocationCallbacks *a) { (void)i; (void)a; }

static VkResult VKAPI_CALL enum_devices(VkInstance i, uint32_t *count, VkPhysicalDevice *devices)
{
    (void)i;
    if (devices && *count >= 1) devices[0] = (VkPhysicalDevice)(void *)0x2;
    *count = 1;
    return VK_SUCCESS;
}

static void VKAPI_CALL get_props(VkPhysicalDevice d, VkPhysicalDeviceProperties *p)
{
    const char *api = getenv("FAKE_VK_API");
    (void)d;
    memset(p, 0, sizeof(*p));
    p->apiVersion = api && !strcmp(api, "1.2") ? VK_API_VERSION_1_2 : VK_API_VERSION_1_3;
    p->deviceType = getenv("FAKE_VK_CPU") ? VK_PHYSICAL_DEVICE_TYPE_CPU : VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    p->vendorID = 0x8086;
    strcpy(p->deviceName, "Fake Intel HD Graphics 5500");
}

/* every VkBool32 after sType and pNext set to true */
static void all_true(void *s, size_t size)
{
    VkBool32 *b = (VkBool32 *)((char *)s + sizeof(VkStructureType) + sizeof(void *) + 4);
    VkBool32 *end = (VkBool32 *)((char *)s + size);
    while (b < end) *b++ = VK_TRUE;
}

static void VKAPI_CALL get_features2(VkPhysicalDevice d, VkPhysicalDeviceFeatures2 *f)
{
    const char *drop = getenv("FAKE_VK_DROP");
    VkBaseOutStructure *s;
    (void)d;
    VkBool32 *c = (VkBool32 *)&f->features;
    for (size_t k = 0; k < sizeof(f->features) / sizeof(VkBool32); k++) c[k] = VK_TRUE;
    for (s = (VkBaseOutStructure *)f->pNext; s; s = s->pNext)
    {
        VkBaseOutStructure *next = s->pNext;
        switch (s->sType)
        {
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES:
            all_true(s, sizeof(VkPhysicalDeviceVulkan11Features)); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES:
            all_true(s, sizeof(VkPhysicalDeviceVulkan12Features));
            if (drop && !strcmp(drop, "descriptorIndexing")) ((VkPhysicalDeviceVulkan12Features *)s)->descriptorIndexing = VK_FALSE;
            break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES:
            all_true(s, sizeof(VkPhysicalDeviceVulkan13Features));
            if (drop && !strcmp(drop, "dynamicRendering")) ((VkPhysicalDeviceVulkan13Features *)s)->dynamicRendering = VK_FALSE;
            break;
        default: break;
        }
        s->pNext = next;
    }
    if (drop && !strcmp(drop, "geometryShader")) f->features.geometryShader = VK_FALSE;
}

PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char *name)
{
    (void)i;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if (!strcmp(name, "vkDestroyInstance")) return (PFN_vkVoidFunction)destroy_instance;
    if (!strcmp(name, "vkEnumeratePhysicalDevices")) return (PFN_vkVoidFunction)enum_devices;
    if (!strcmp(name, "vkGetPhysicalDeviceProperties")) return (PFN_vkVoidFunction)get_props;
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures2") && !getenv("FAKE_VK_NO_FEATURES2")) return (PFN_vkVoidFunction)get_features2;
    return NULL;
}
