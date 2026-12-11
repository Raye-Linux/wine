/* A Vulkan loader with made-up GPUs, for test_gpu_probe.py.
 *
 * FAKE_VK_SPEC names a file with one GPU per line (tests/samples/gpus):
 *   name=Intel(R)_HD_Graphics_5500 type=integrated vendor=0x8086 api=1.3
 *   no=descriptorIndexing,...  noext=VK_EXT_robustness2,...  push=128
 *   graphics=0  texel=0
 * Every feature and extension the probe asks about is there unless named
 * in no= or noext=; a name this file does not know stops the test.
 * FAKE_VK_NOINSTANCE=1: no driver at all. No FAKE_VK_SPEC: no device.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_GPUS 8

struct gpu
{
    char name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    VkPhysicalDeviceType type;
    unsigned vendor, api, push;
    int graphics, texel;
    char no[1024], noext[1024];
};

static struct gpu gpus[MAX_GPUS];
static unsigned ngpus;

static const char *extensions[] = {
    VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME,
    VK_KHR_MAINTENANCE_5_EXTENSION_NAME, VK_KHR_MAINTENANCE_6_EXTENSION_NAME,
    VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME, VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME,
    VK_KHR_LOAD_STORE_OP_NONE_EXTENSION_NAME, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,
};

static int listed(const char *list, const char *name)
{
    size_t n = strlen(name);
    const char *p = list;

    while ((p = strstr(p, name)))
    {
        if ((p == list || p[-1] == ',') && (p[n] == ',' || p[n] == 0)) return 1;
        p += n;
    }
    return 0;
}

static void parse_line(char *line, struct gpu *g)
{
    char *tok, *save;

    memset(g, 0, sizeof(*g));
    g->type = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
    g->api = VK_API_VERSION_1_3;
    g->push = 256;
    g->graphics = g->texel = 1;
    for (tok = strtok_r(line, " \t\n", &save); tok; tok = strtok_r(NULL, " \t\n", &save))
    {
        char *v = strchr(tok, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(tok, "name"))
        {
            char *u;
            snprintf(g->name, sizeof(g->name), "%s", v);
            for (u = g->name; *u; u++) if (*u == '_') *u = ' ';
        }
        else if (!strcmp(tok, "type"))
            g->type = !strcmp(v, "discrete") ? VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU :
                      !strcmp(v, "cpu") ? VK_PHYSICAL_DEVICE_TYPE_CPU :
                      !strcmp(v, "virtual") ? VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU :
                      VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU;
        else if (!strcmp(tok, "vendor")) g->vendor = strtoul(v, NULL, 16);
        else if (!strcmp(tok, "api"))
            g->api = !strcmp(v, "1.2") ? VK_API_VERSION_1_2 : !strcmp(v, "1.4") ? VK_API_VERSION_1_4 : VK_API_VERSION_1_3;
        else if (!strcmp(tok, "push")) g->push = strtoul(v, NULL, 10);
        else if (!strcmp(tok, "graphics")) g->graphics = atoi(v);
        else if (!strcmp(tok, "texel")) g->texel = atoi(v);
        else if (!strcmp(tok, "no")) snprintf(g->no, sizeof(g->no), "%s", v);
        else if (!strcmp(tok, "noext")) snprintf(g->noext, sizeof(g->noext), "%s", v);
        else { fprintf(stderr, "fake_vulkan: unknown key %s\n", tok); exit(3); }
    }
}

static void load(void)
{
    const char *spec = getenv("FAKE_VK_SPEC");
    char line[4096];
    FILE *f;

    ngpus = 0;
    if (!spec || !(f = fopen(spec, "r"))) return;
    while (ngpus < MAX_GPUS && fgets(line, sizeof(line), f))
        if (line[0] != '#' && strchr(line, '=')) parse_line(line, &gpus[ngpus++]);
    fclose(f);
}

static struct gpu *gpu_of(VkPhysicalDevice d) { return &gpus[(size_t)(void *)d - 1]; }

static VkResult VKAPI_CALL create_instance(const VkInstanceCreateInfo *i, const VkAllocationCallbacks *a, VkInstance *out)
{
    (void)i; (void)a;
    if (getenv("FAKE_VK_NOINSTANCE")) return VK_ERROR_INCOMPATIBLE_DRIVER;
    load();
    *out = (VkInstance)(void *)0x1;
    return VK_SUCCESS;
}

static void VKAPI_CALL destroy_instance(VkInstance i, const VkAllocationCallbacks *a) { (void)i; (void)a; }

static VkResult VKAPI_CALL enum_devices(VkInstance i, uint32_t *count, VkPhysicalDevice *devices)
{
    unsigned k;
    (void)i;
    if (devices)
        for (k = 0; k < ngpus && k < *count; k++) devices[k] = (VkPhysicalDevice)(void *)(size_t)(k + 1);
    *count = ngpus;
    return VK_SUCCESS;
}

static void VKAPI_CALL get_props(VkPhysicalDevice d, VkPhysicalDeviceProperties *p)
{
    struct gpu *g = gpu_of(d);
    memset(p, 0, sizeof(*p));
    p->apiVersion = g->api;
    p->deviceType = g->type;
    p->vendorID = g->vendor;
    p->limits.maxPushConstantsSize = g->push;
    snprintf(p->deviceName, sizeof(p->deviceName), "%s", g->name);
}

static VkResult VKAPI_CALL enum_extensions(VkPhysicalDevice d, const char *layer, uint32_t *count, VkExtensionProperties *out)
{
    struct gpu *g = gpu_of(d);
    unsigned k, n = 0;
    (void)layer;
    for (k = 0; k < sizeof(extensions) / sizeof(*extensions); k++)
    {
        if (listed(g->noext, extensions[k])) continue;
        if (out && n < *count) snprintf(out[n].extensionName, sizeof(out[n].extensionName), "%s", extensions[k]);
        n++;
    }
    if (out && n > *count) return VK_INCOMPLETE;
    *count = n;
    return VK_SUCCESS;
}

static void VKAPI_CALL get_queues(VkPhysicalDevice d, uint32_t *count, VkQueueFamilyProperties *q)
{
    struct gpu *g = gpu_of(d);
    if (q && *count >= 1)
    {
        memset(q, 0, sizeof(*q));
        q->queueCount = 1;
        q->queueFlags = VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT | (g->graphics ? VK_QUEUE_GRAPHICS_BIT : 0);
    }
    *count = 1;
}

/* every VkBool32 after sType and pNext set to true */
static void all_true(void *s, size_t size)
{
    VkBool32 *b = (VkBool32 *)((char *)s + offsetof(VkBaseOutStructure, pNext) + sizeof(void *));
    VkBool32 *end = (VkBool32 *)((char *)s + size);
    while (b < end) *b++ = VK_TRUE;
}

static void *find(VkBaseOutStructure *chain, VkStructureType type, void *spare)
{
    for (; chain; chain = chain->pNext)
        if (chain->sType == type) return chain;
    return spare;    /* a structure the probe did not chain still takes the name */
}

#define DROP(name, field) else if (!strcmp(n, name)) field = VK_FALSE

/* the features the fixtures may take away, by their Vulkan names */
static void drop(const char *n, VkPhysicalDeviceFeatures2 *f)
{
    static char spare[4][512];
    VkBaseOutStructure *c = (VkBaseOutStructure *)f->pNext;
    VkPhysicalDeviceVulkan11Features *f11 = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, spare[0]);
    VkPhysicalDeviceVulkan12Features *f12 = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, spare[1]);
    VkPhysicalDeviceVulkan13Features *f13 = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, spare[2]);
    VkPhysicalDeviceRobustness2FeaturesEXT *rob2 = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, spare[3]);
    VkPhysicalDeviceMaintenance6FeaturesKHR *m6 = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR, spare[3]);
    VkPhysicalDeviceDepthClipEnableFeaturesEXT *clip = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT, spare[3]);
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT *div = find(c, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, spare[3]);

    if (0) ;
    DROP("geometryShader", f->features.geometryShader);
    DROP("shaderInt64", f->features.shaderInt64);
    DROP("storageBuffer16BitAccess", f11->storageBuffer16BitAccess);
    DROP("descriptorIndexing", f12->descriptorIndexing);
    DROP("bufferDeviceAddress", f12->bufferDeviceAddress);
    DROP("descriptorBindingSampledImageUpdateAfterBind", f12->descriptorBindingSampledImageUpdateAfterBind);
    DROP("runtimeDescriptorArray", f12->runtimeDescriptorArray);
    DROP("dynamicRendering", f13->dynamicRendering);
    DROP("robustBufferAccess2", rob2->robustBufferAccess2);
    DROP("robustImageAccess2", rob2->robustImageAccess2);
    DROP("nullDescriptor", rob2->nullDescriptor);
    DROP("maintenance6", m6->maintenance6);
    DROP("depthClipEnable", clip->depthClipEnable);
    DROP("vertexAttributeInstanceRateZeroDivisor", div->vertexAttributeInstanceRateZeroDivisor);
    else if (strcmp(n, "transformFeedbackQueries")) { fprintf(stderr, "fake_vulkan: unknown feature %s\n", n); exit(3); }
}

static void VKAPI_CALL get_features2(VkPhysicalDevice d, VkPhysicalDeviceFeatures2 *f)
{
    struct gpu *g = gpu_of(d);
    VkBool32 *core = (VkBool32 *)&f->features;
    VkBaseOutStructure *s;
    char list[1024], *n, *save;
    size_t k;

    for (k = 0; k < sizeof(f->features) / sizeof(VkBool32); k++) core[k] = VK_TRUE;
    for (s = (VkBaseOutStructure *)f->pNext; s; s = s->pNext)
    {
        size_t size = 0;
        switch (s->sType)
        {
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES: size = sizeof(VkPhysicalDeviceVulkan11Features); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES: size = sizeof(VkPhysicalDeviceVulkan12Features); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES: size = sizeof(VkPhysicalDeviceVulkan13Features); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT: size = sizeof(VkPhysicalDeviceRobustness2FeaturesEXT); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR: size = sizeof(VkPhysicalDeviceMaintenance5FeaturesKHR); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR: size = sizeof(VkPhysicalDeviceMaintenance6FeaturesKHR); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT: size = sizeof(VkPhysicalDeviceDepthClipEnableFeaturesEXT); break;
        case VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT: size = sizeof(VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT); break;
        default: break;
        }
        if (size) all_true(s, size);
    }
    snprintf(list, sizeof(list), "%s", g->no);
    for (n = strtok_r(list, ",", &save); n; n = strtok_r(NULL, ",", &save)) drop(n, f);
}

static void VKAPI_CALL get_props2(VkPhysicalDevice d, VkPhysicalDeviceProperties2 *p)
{
    struct gpu *g = gpu_of(d);
    VkBaseOutStructure *s;

    get_props(d, &p->properties);
    for (s = (VkBaseOutStructure *)p->pNext; s; s = s->pNext)
    {
        if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES)
        {
            VkPhysicalDeviceVulkan13Properties *p13 = (void *)s;
            p13->storageTexelBufferOffsetSingleTexelAlignment = g->texel;
            p13->uniformTexelBufferOffsetSingleTexelAlignment = g->texel;
            p13->storageTexelBufferOffsetAlignmentBytes = g->texel ? 1 : 16;
            p13->uniformTexelBufferOffsetAlignmentBytes = g->texel ? 1 : 16;
        }
        else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT)
            ((VkPhysicalDeviceTransformFeedbackPropertiesEXT *)s)->transformFeedbackQueries =
                !listed(g->no, "transformFeedbackQueries");
    }
}

PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance i, const char *name)
{
    (void)i;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)create_instance;
    if (!strcmp(name, "vkDestroyInstance")) return (PFN_vkVoidFunction)destroy_instance;
    if (!strcmp(name, "vkEnumeratePhysicalDevices")) return (PFN_vkVoidFunction)enum_devices;
    if (!strcmp(name, "vkGetPhysicalDeviceProperties")) return (PFN_vkVoidFunction)get_props;
    if (!strcmp(name, "vkGetPhysicalDeviceProperties2")) return (PFN_vkVoidFunction)get_props2;
    if (!strcmp(name, "vkGetPhysicalDeviceFeatures2")) return (PFN_vkVoidFunction)get_features2;
    if (!strcmp(name, "vkEnumerateDeviceExtensionProperties")) return (PFN_vkVoidFunction)enum_extensions;
    if (!strcmp(name, "vkGetPhysicalDeviceQueueFamilyProperties")) return (PFN_vkVoidFunction)get_queues;
    return NULL;
}
