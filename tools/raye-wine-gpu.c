/*
 * Tells the Windows program launcher how to set up Direct3D on this
 * computer.
 *
 *   raye-wine-gpu                    each Vulkan device, then the choice
 *   raye-wine-gpu --env [--space D]  shell assignments for the launcher
 *   raye-wine-gpu --proton           PROTON_USE_WINED3D=1, or nothing
 *
 * DXVK 3.1 and VKD3D-Proton 3.1 need Vulkan 1.3 and a list of features
 * and extensions; a device that lacks one is skipped, and with no device
 * left every Direct3D game fails at start. The lists below are the ones
 * those versions refuse to start without (DXVK: dxvk_device_info.cpp,
 * checkDeviceCompatibility; VKD3D-Proton: device.c). An Intel HD Graphics
 * 5500 (Broadwell) has Vulkan 1.3 but no descriptor indexing.
 *
 * When DXVK cannot run, Direct3D 8 to 12 go back to the builtin DLLs,
 * which draw with OpenGL. When DXVK can run but VKD3D-Proton cannot,
 * Direct3D 12 has nowhere to go (DXVK's dxgi only works with DXVK and
 * VKD3D-Proton): Direct3D 8 to 11 stay on Vulkan and the log says so.
 * On NVIDIA's own driver, NVAPI is turned on so DLSS and Reflex work.
 *
 * The choice can be forced, first match wins: RAYE_WINDOWS_DIRECT3D, then
 * direct3d= in the space's .raye-windows.conf (--space), in
 * ~/.config/raye/windows.conf, in /etc/raye/windows.conf. Values: auto,
 * vulkan, opengl.
 *
 * The answer is kept in ~/.cache/raye/winlayer-gpu with a fingerprint of
 * the GPUs, their kernel drivers, the Vulkan drivers' files and the
 * kernel; it is asked again when one of them changes. Each new choice is
 * written once to the journal (journalctl -t raye-winlayer).
 *
 * Exit status: 0 when Direct3D uses Vulkan, 1 when it does not.
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <dirent.h>
#include <dlfcn.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <syslog.h>
#include <unistd.h>

#define CACHE_VERSION "raye-winlayer-gpu 3"
#define VENDOR_NVIDIA 0x10de
#define MAX_DEVICES 16
#define MAX_EXTENSIONS 1024
#define DXVK_PUSH_DATA 256      /* MaxTotalPushDataSize, dxvk_limits.h */
#define SAID_KEEP 32

static const char builtin_d3d[] = "d3d8,d3d9,d3d10core,d3d11,dxgi,d3d12,d3d12core=b";
static const char nvapi_on[] = "nvapi,nvapi64,nvofapi64=n";

enum choice { CHOICE_AUTO, CHOICE_VULKAN, CHOICE_OPENGL };

struct verdict
{
    int dxvk;            /* a device DXVK can use */
    int vkd3d;           /* a device VKD3D-Proton can use */
    int nvidia;          /* the device DXVK uses runs NVIDIA's own driver */
    char gpu[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];   /* the one used, or the best seen */
    char no_dxvk[64];    /* what it lacks for DXVK, "" when nothing */
    char no_vkd3d[64];
};

/* ---- system paths (a root prefix for the tests) ------------------- */

static void sys_path(char *buf, size_t size, const char *path)
{
    const char *root = getenv("RAYE_WINE_GPU_ROOT");
    snprintf(buf, size, "%s%s", root ? root : "", path);
}

static void copy(char *dst, size_t size, const char *src)
{
    snprintf(dst, size, "%s", src);
}

/* ---- what one device can do --------------------------------------- */

struct caps
{
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceFeatures2 f;
    VkPhysicalDeviceVulkan11Features f11;
    VkPhysicalDeviceVulkan12Features f12;
    VkPhysicalDeviceVulkan13Features f13;
    VkPhysicalDeviceDepthClipEnableFeaturesEXT clip;
    VkPhysicalDeviceRobustness2FeaturesEXT rob2;
    VkPhysicalDeviceMaintenance5FeaturesKHR m5;
    VkPhysicalDeviceMaintenance6FeaturesKHR m6;
    VkPhysicalDeviceVertexAttributeDivisorFeaturesEXT div;
    VkPhysicalDeviceProperties2 p;
    VkPhysicalDeviceVulkan13Properties p13;
    VkPhysicalDeviceTransformFeedbackPropertiesEXT xfb;
    int has_clip, has_rob2, has_m5, has_m6, has_div, has_xfb, has_lson, has_push;
    int graphics_queue;
};

struct vk
{
    PFN_vkGetPhysicalDeviceProperties props;
    PFN_vkGetPhysicalDeviceFeatures2 features2;
    PFN_vkGetPhysicalDeviceProperties2 props2;
    PFN_vkEnumerateDeviceExtensionProperties extensions;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties queues;
};

static void read_extensions(const struct vk *vk, VkPhysicalDevice dev, struct caps *c)
{
    static VkExtensionProperties ext[MAX_EXTENSIONS];
    uint32_t n = MAX_EXTENSIONS, i;

    if (!vk->extensions || vk->extensions(dev, NULL, &n, ext) < 0) n = 0;
    for (i = 0; i < n; i++)
    {
        const char *e = ext[i].extensionName;
        if (!strcmp(e, VK_EXT_DEPTH_CLIP_ENABLE_EXTENSION_NAME)) c->has_clip = 1;
        else if (!strcmp(e, VK_EXT_ROBUSTNESS_2_EXTENSION_NAME)) c->has_rob2 = 1;
        else if (!strcmp(e, VK_KHR_MAINTENANCE_5_EXTENSION_NAME)) c->has_m5 = 1;
        else if (!strcmp(e, VK_KHR_MAINTENANCE_6_EXTENSION_NAME)) c->has_m6 = 1;
        else if (!strcmp(e, VK_EXT_VERTEX_ATTRIBUTE_DIVISOR_EXTENSION_NAME)) c->has_div = 1;
        else if (!strcmp(e, VK_EXT_TRANSFORM_FEEDBACK_EXTENSION_NAME)) c->has_xfb = 1;
        else if (!strcmp(e, VK_KHR_LOAD_STORE_OP_NONE_EXTENSION_NAME)) c->has_lson = 1;
        else if (!strcmp(e, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) c->has_push = 1;
    }
}

/* a structure goes in the chain only when its extension is there */
static void chain(void *head, void *s, VkStructureType type, int present)
{
    VkBaseOutStructure *h = head, *n = s;
    if (!present) return;
    n->sType = type;
    n->pNext = h->pNext;
    h->pNext = n;
}

static void read_caps(const struct vk *vk, VkPhysicalDevice dev, struct caps *c)
{
    VkQueueFamilyProperties q[32];
    uint32_t nq = 32, i;
    const VkQueueFlags gc = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;

    memset(c, 0, sizeof(*c));
    vk->props(dev, &c->props);
    read_extensions(vk, dev, c);
    if (vk->queues)
    {
        vk->queues(dev, &nq, q);
        for (i = 0; i < nq && i < 32; i++)
            if ((q[i].queueFlags & gc) == gc && q[i].queueCount) c->graphics_queue = 1;
    }
    if (c->props.apiVersion < VK_API_VERSION_1_3 || !vk->features2 || !vk->props2) return;

    c->f.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    chain(&c->f, &c->f11, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, 1);
    chain(&c->f, &c->f12, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, 1);
    chain(&c->f, &c->f13, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, 1);
    chain(&c->f, &c->clip, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_ENABLE_FEATURES_EXT, c->has_clip);
    chain(&c->f, &c->rob2, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ROBUSTNESS_2_FEATURES_EXT, c->has_rob2);
    chain(&c->f, &c->m5, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_5_FEATURES_KHR, c->has_m5);
    chain(&c->f, &c->m6, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_6_FEATURES_KHR, c->has_m6);
    chain(&c->f, &c->div, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VERTEX_ATTRIBUTE_DIVISOR_FEATURES_EXT, c->has_div);
    vk->features2(dev, &c->f);

    c->p.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
    chain(&c->p, &c->p13, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES, 1);
    chain(&c->p, &c->xfb, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TRANSFORM_FEEDBACK_PROPERTIES_EXT, c->has_xfb);
    vk->props2(dev, &c->p);
}

#define NEED(cond, name) do { if (!(cond)) return name; } while (0)

static const char *base_missing(const struct caps *c)
{
    NEED(c->props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU, "a GPU (software renderer)");
    NEED(c->props.apiVersion >= VK_API_VERSION_1_3, "Vulkan 1.3");
    NEED(c->f.sType, "vkGetPhysicalDeviceFeatures2");
    NEED(c->graphics_queue, "a graphics queue");
    return "";
}

/* DXVK 3.1: the core features marked required in getFeatureList() */
static const char *dxvk_core_missing(const struct caps *c)
{
    const VkPhysicalDeviceFeatures *f = &c->f.features;

    NEED(f->depthBiasClamp, "depthBiasClamp");
    NEED(f->depthClamp, "depthClamp");
    NEED(f->dualSrcBlend, "dualSrcBlend");
    NEED(f->fillModeNonSolid, "fillModeNonSolid");
    NEED(f->fragmentStoresAndAtomics, "fragmentStoresAndAtomics");
    NEED(f->fullDrawIndexUint32, "fullDrawIndexUint32");
    NEED(f->geometryShader, "geometryShader");
    NEED(f->imageCubeArray, "imageCubeArray");
    NEED(f->independentBlend, "independentBlend");
    NEED(f->multiDrawIndirect, "multiDrawIndirect");
    NEED(f->multiViewport, "multiViewport");
    NEED(f->occlusionQueryPrecise, "occlusionQueryPrecise");
    NEED(f->robustBufferAccess, "robustBufferAccess");
    NEED(f->sampleRateShading, "sampleRateShading");
    NEED(f->samplerAnisotropy, "samplerAnisotropy");
    NEED(f->shaderClipDistance, "shaderClipDistance");
    NEED(f->shaderCullDistance, "shaderCullDistance");
    NEED(f->shaderImageGatherExtended, "shaderImageGatherExtended");
    NEED(f->shaderInt16, "shaderInt16");
    NEED(f->shaderInt64, "shaderInt64");
    NEED(f->shaderSampledImageArrayDynamicIndexing, "shaderSampledImageArrayDynamicIndexing");
    NEED(f->textureCompressionBC, "textureCompressionBC");
    return "";
}

/* DXVK 3.1: the Vulkan 1.1 to 1.3 features and the extensions it requires */
static const char *dxvk_new_missing(const struct caps *c)
{
    NEED(c->f11.shaderDrawParameters, "shaderDrawParameters");
    NEED(c->f11.storageBuffer16BitAccess, "storageBuffer16BitAccess");
    NEED(c->f12.bufferDeviceAddress, "bufferDeviceAddress");
    NEED(c->f12.descriptorIndexing, "descriptorIndexing");
    NEED(c->f12.storageBuffer8BitAccess, "storageBuffer8BitAccess");
    NEED(c->f12.descriptorBindingSampledImageUpdateAfterBind, "descriptorBindingSampledImageUpdateAfterBind");
    NEED(c->f12.descriptorBindingUpdateUnusedWhilePending, "descriptorBindingUpdateUnusedWhilePending");
    NEED(c->f12.descriptorBindingPartiallyBound, "descriptorBindingPartiallyBound");
    NEED(c->f12.hostQueryReset, "hostQueryReset");
    NEED(c->f12.runtimeDescriptorArray, "runtimeDescriptorArray");
    NEED(c->f12.samplerMirrorClampToEdge, "samplerMirrorClampToEdge");
    NEED(c->f12.scalarBlockLayout, "scalarBlockLayout");
    NEED(c->f12.shaderInt8, "shaderInt8");
    NEED(c->f12.timelineSemaphore, "timelineSemaphore");
    NEED(c->f12.uniformBufferStandardLayout, "uniformBufferStandardLayout");
    NEED(c->f12.vulkanMemoryModel, "vulkanMemoryModel");
    NEED(c->f13.inlineUniformBlock, "inlineUniformBlock");
    NEED(c->f13.computeFullSubgroups, "computeFullSubgroups");
    NEED(c->f13.dynamicRendering, "dynamicRendering");
    NEED(c->f13.maintenance4, "maintenance4");
    NEED(c->f13.shaderDemoteToHelperInvocation, "shaderDemoteToHelperInvocation");
    NEED(c->f13.shaderZeroInitializeWorkgroupMemory, "shaderZeroInitializeWorkgroupMemory");
    NEED(c->f13.subgroupSizeControl, "subgroupSizeControl");
    NEED(c->f13.synchronization2, "synchronization2");
    NEED(c->has_clip && c->clip.depthClipEnable, "depthClipEnable");
    NEED(c->has_rob2 && c->rob2.robustBufferAccess2, "robustBufferAccess2");
    NEED(c->has_rob2 && c->rob2.nullDescriptor, "nullDescriptor");
    NEED(c->has_lson, "VK_KHR_load_store_op_none");
    NEED(c->has_m5 && c->m5.maintenance5, "maintenance5");
    NEED(c->has_m6 && c->m6.maintenance6, "maintenance6");
    return "";
}

/* the first thing DXVK 3.1 requires that the device lacks, "" when none */
static const char *dxvk_missing(const struct caps *c)
{
    const char *m;

    if (*(m = base_missing(c)) || *(m = dxvk_core_missing(c)) || *(m = dxvk_new_missing(c)))
        return m;
    NEED(c->props.limits.maxPushConstantsSize >= DXVK_PUSH_DATA, "256 bytes of push constants");
    return "";
}

/* VKD3D-Proton 3.1: the checks in device.c that end in E_INVALIDARG */
static const char *vkd3d_missing(const struct caps *c)
{
    const char *m;
    int texel;

    if (*(m = base_missing(c))) return m;
    NEED(c->has_div && c->div.vertexAttributeInstanceRateDivisor &&
         c->div.vertexAttributeInstanceRateZeroDivisor, "vertexAttributeInstanceRateZeroDivisor");
    NEED(c->has_xfb && c->xfb.transformFeedbackQueries, "transformFeedbackQueries");
    texel = (c->p13.storageTexelBufferOffsetSingleTexelAlignment ||
             c->p13.storageTexelBufferOffsetAlignmentBytes == 1) &&
            (c->p13.uniformTexelBufferOffsetSingleTexelAlignment ||
             c->p13.uniformTexelBufferOffsetAlignmentBytes == 1);
    NEED(texel, "single texel buffer alignment");
    NEED(c->f12.samplerMirrorClampToEdge, "samplerMirrorClampToEdge");
    NEED(c->has_rob2 && c->rob2.robustBufferAccess2 && c->rob2.robustImageAccess2, "robustImageAccess2");
    NEED(c->has_rob2 && c->rob2.nullDescriptor, "nullDescriptor");
    NEED(c->f11.shaderDrawParameters, "shaderDrawParameters");
    NEED(c->has_push, "VK_KHR_push_descriptor");
    NEED(c->has_m5 && c->m5.maintenance5 && c->has_m6 && c->m6.maintenance6, "maintenance6");
    return "";
}

#undef NEED

/* ---- asking Vulkan ------------------------------------------------ */

static const char *type_name(VkPhysicalDeviceType type)
{
    switch (type)
    {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return "discrete";
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return "integrated";
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return "virtual";
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return "software";
    default: return "other";
    }
}

/* DXVK lists discrete GPUs first, then integrated, then virtual */
static int rank(VkPhysicalDeviceType type)
{
    switch (type)
    {
    case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU: return 0;
    case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: return 1;
    case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU: return 2;
    case VK_PHYSICAL_DEVICE_TYPE_CPU: return 4;
    default: return 3;
    }
}

static int name_filtered(const char *var, const char *name)
{
    const char *want = getenv(var);
    return want && *want && !strstr(name, want);
}

static int nvidia_driver(void)
{
    char path[4096];
    sys_path(path, sizeof(path), "/proc/driver/nvidia/version");
    return access(path, R_OK) == 0;
}

/* folds one device into the verdict: the device kept is the one DXVK
 * would use, or, when it can use none, the best GPU there is */
static void judge(const struct caps *c, struct verdict *v, int *best, FILE *report)
{
    const char *nd = dxvk_missing(c), *nv = vkd3d_missing(c);
    const char *name = c->props.deviceName;
    int ok, r;

    if (!*nd && name_filtered("DXVK_FILTER_DEVICE_NAME", name)) nd = "DXVK_FILTER_DEVICE_NAME";
    if (!*nv && name_filtered("VKD3D_FILTER_DEVICE_NAME", name)) nv = "VKD3D_FILTER_DEVICE_NAME";
    ok = !*nd;
    r = rank(c->props.deviceType) + (ok ? 0 : 10);
    if (report)
        fprintf(report, "%s: %s, Vulkan %u.%u; DXVK: %s%s; VKD3D-Proton: %s%s\n", name,
                type_name(c->props.deviceType), VK_API_VERSION_MAJOR(c->props.apiVersion),
                VK_API_VERSION_MINOR(c->props.apiVersion),
                ok ? "yes" : "no, needs ", nd, *nv ? "no, needs " : "yes", nv);
    if (r < *best)
    {
        *best = r;
        copy(v->gpu, sizeof(v->gpu), name);
        copy(v->no_dxvk, sizeof(v->no_dxvk), nd);
        copy(v->no_vkd3d, sizeof(v->no_vkd3d), nv);
        v->nvidia = ok && c->props.vendorID == VENDOR_NVIDIA && nvidia_driver();
    }
    if (ok) v->dxvk = 1;
    if (ok && !*nv) v->vkd3d = 1;
}

static struct verdict probe(FILE *report)
{
    struct verdict v;
    PFN_vkGetInstanceProcAddr get_proc;
    PFN_vkCreateInstance create_instance;
    PFN_vkEnumeratePhysicalDevices enum_devices;
    PFN_vkDestroyInstance destroy_instance;
    VkApplicationInfo app = {VK_STRUCTURE_TYPE_APPLICATION_INFO};
    VkInstanceCreateInfo info = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VkPhysicalDevice devices[MAX_DEVICES];
    uint32_t count = MAX_DEVICES, i;
    VkInstance instance;
    struct vk vk;
    struct caps c;
    int best = 99;
    void *lib;

    memset(&v, 0, sizeof(v));
    copy(v.no_dxvk, sizeof(v.no_dxvk), "Vulkan");
    copy(v.no_vkd3d, sizeof(v.no_vkd3d), "Vulkan");
    if (!(lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)))
    {
        if (report) fprintf(report, "no Vulkan loader\n");
        return v;
    }
    get_proc = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    create_instance = get_proc ? (PFN_vkCreateInstance)get_proc(NULL, "vkCreateInstance") : NULL;
    app.pApplicationName = "raye-wine-gpu";
    app.apiVersion = VK_API_VERSION_1_3;
    info.pApplicationInfo = &app;
    if (!create_instance || create_instance(&info, NULL, &instance) != VK_SUCCESS)
    {
        if (report) fprintf(report, "no Vulkan driver\n");
        dlclose(lib);
        return v;
    }
    enum_devices = (PFN_vkEnumeratePhysicalDevices)get_proc(instance, "vkEnumeratePhysicalDevices");
    destroy_instance = (PFN_vkDestroyInstance)get_proc(instance, "vkDestroyInstance");
    vk.props = (PFN_vkGetPhysicalDeviceProperties)get_proc(instance, "vkGetPhysicalDeviceProperties");
    vk.features2 = (PFN_vkGetPhysicalDeviceFeatures2)get_proc(instance, "vkGetPhysicalDeviceFeatures2");
    vk.props2 = (PFN_vkGetPhysicalDeviceProperties2)get_proc(instance, "vkGetPhysicalDeviceProperties2");
    vk.extensions = (PFN_vkEnumerateDeviceExtensionProperties)get_proc(instance, "vkEnumerateDeviceExtensionProperties");
    vk.queues = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)get_proc(instance, "vkGetPhysicalDeviceQueueFamilyProperties");

    if (!enum_devices || !vk.props || enum_devices(instance, &count, devices) < 0) count = 0;
    if (!count && report) fprintf(report, "no Vulkan device\n");
    for (i = 0; i < count; i++)
    {
        read_caps(&vk, devices[i], &c);
        judge(&c, &v, &best, report);
    }
    if (destroy_instance) destroy_instance(instance, NULL);
    dlclose(lib);
    return v;
}

/* ---- the fingerprint the kept answer belongs to ------------------- */

static uint64_t fnv(uint64_t h, const char *s)
{
    while (*s) h = (h ^ (unsigned char)*s++) * 0x100000001b3ULL;
    return (h ^ 0xff) * 0x100000001b3ULL;
}

static uint64_t fnv_file(uint64_t h, const char *path)
{
    char line[512] = "";
    FILE *f = fopen(path, "r");

    h = fnv(h, path);
    if (!f) return fnv(h, "-");
    if (!fgets(line, sizeof(line), f)) line[0] = 0;
    fclose(f);
    return fnv(h, line);
}

static uint64_t fnv_stat(uint64_t h, const char *path)
{
    struct stat st;
    char buf[64];

    h = fnv(h, path);
    if (stat(path, &st)) return fnv(h, "-");
    snprintf(buf, sizeof(buf), "%lld %lld", (long long)st.st_size, (long long)st.st_mtime);
    return fnv(h, buf);
}

/* the driver library a Vulkan ICD manifest names: a Mesa or NVIDIA
 * update replaces it */
static uint64_t fnv_icd_library(uint64_t h, const char *json)
{
    static const char *dirs[] = {"", "/usr/lib/x86_64-linux-gnu/", "/usr/lib64/", "/usr/lib/"};
    char text[4096], lib[512], rel[1024], path[4096];
    FILE *f = fopen(json, "r");
    const char *p, *q;
    size_t n, i;

    if (!f) return h;
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    if (!(p = strstr(text, "\"library_path\"")) || !(p = strchr(p + 14, '"')) || !(q = strchr(++p, '"')))
        return h;
    snprintf(lib, sizeof(lib), "%.*s", (int)(q - p), p);
    for (i = 0; i < sizeof(dirs) / sizeof(*dirs); i++)
    {
        if ((lib[0] == '/') != (i == 0)) continue;
        snprintf(rel, sizeof(rel), "%s%s", dirs[i], lib);
        sys_path(path, sizeof(path), rel);
        if (access(path, F_OK) == 0) return fnv_stat(h, path);
    }
    return fnv(h, lib);
}

static int by_name(const struct dirent **a, const struct dirent **b)
{
    return strcmp((*a)->d_name, (*b)->d_name);
}

static uint64_t fnv_dir(uint64_t h, const char *dir, int icd)
{
    struct dirent **list;
    char path[4200];
    int n, i;

    if ((n = scandir(dir, &list, NULL, by_name)) < 0) return fnv(h, dir);
    for (i = 0; i < n; i++)
    {
        if (list[i]->d_name[0] != '.' &&
            snprintf(path, sizeof(path), "%s/%s", dir, list[i]->d_name) < (int)sizeof(path))
        {
            h = fnv_stat(h, path);
            if (icd) h = fnv_icd_library(h, path);
        }
        free(list[i]);
    }
    free(list);
    return h;
}

static uint64_t fnv_card(uint64_t h, const char *dir, const char *card)
{
    char path[4200], link[512];
    const char *slash;
    ssize_t len;

    if (snprintf(path, sizeof(path), "%s/%s/device/vendor", dir, card) >= (int)sizeof(path)) return h;
    h = fnv_file(h, path);
    if (snprintf(path, sizeof(path), "%s/%s/device/device", dir, card) >= (int)sizeof(path)) return h;
    h = fnv_file(h, path);
    if (snprintf(path, sizeof(path), "%s/%s/device/driver", dir, card) >= (int)sizeof(path)) return h;
    len = readlink(path, link, sizeof(link) - 1);
    link[len > 0 ? len : 0] = 0;
    slash = strrchr(link, '/');
    return fnv(h, slash ? slash + 1 : link);
}

/* the GPUs and the kernel driver each one runs on */
static uint64_t fnv_cards(uint64_t h)
{
    struct dirent **list;
    char dir[4096];
    int n, i;

    sys_path(dir, sizeof(dir), "/sys/class/drm");
    if ((n = scandir(dir, &list, NULL, by_name)) < 0) return fnv(h, "no drm");
    for (i = 0; i < n; i++)
    {
        const char *d = list[i]->d_name;
        if (!strncmp(d, "card", 4) && !strchr(d, '-')) h = fnv_card(h, dir, d);
        free(list[i]);
    }
    free(list);
    return h;
}

static uint64_t fingerprint(void)
{
    static const char *env[] = {"DXVK_FILTER_DEVICE_NAME", "VKD3D_FILTER_DEVICE_NAME", "DRI_PRIME",
        "MESA_VK_DEVICE_SELECT", "MESA_VK_DEVICE_SELECT_FORCE_DEFAULT_DEVICE", "VK_ICD_FILENAMES",
        "VK_DRIVER_FILES", "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE",
        "__NV_PRIME_RENDER_OFFLOAD", "__VK_LAYER_NV_optimus"};
    static const char *dirs[] = {"/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d",
        "/usr/local/share/vulkan/icd.d", "/usr/share/vulkan/implicit_layer.d", "/etc/vulkan/implicit_layer.d"};
    uint64_t h = 0xcbf29ce484222325ULL;
    struct utsname u;
    char path[4096];
    size_t i;

    h = fnv(h, CACHE_VERSION);
    for (i = 0; i < sizeof(env) / sizeof(*env); i++)
        h = fnv(fnv(h, env[i]), getenv(env[i]) ? getenv(env[i]) : "-");
    h = fnv(h, uname(&u) ? "-" : u.release);
    sys_path(path, sizeof(path), "/proc/driver/nvidia/version");
    h = fnv_file(h, path);
    h = fnv_cards(h);
    for (i = 0; i < sizeof(dirs) / sizeof(*dirs); i++)
    {
        sys_path(path, sizeof(path), dirs[i]);
        h = fnv_dir(h, path, i < 3);
    }
    return h;
}

/* ---- the kept answer ---------------------------------------------- */

static int cache_file(char *buf, size_t size, const char *name, int make)
{
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    int n;

    if (xdg && xdg[0] == '/') n = snprintf(buf, size, "%s/raye", xdg);
    else if (home && home[0] == '/') n = snprintf(buf, size, "%s/.cache/raye", home);
    else return 0;
    if (n < 0 || (size_t)n + strlen(name) + 2 > size) return 0;
    if (make)
    {
        char parent[4096];
        copy(parent, sizeof(parent), buf);
        *strrchr(parent, '/') = 0;
        mkdir(parent, 0700);
        mkdir(buf, 0700);
    }
    strcat(buf, "/");
    strcat(buf, name);
    return 1;
}

static void chomp(char *s) { s[strcspn(s, "\n")] = 0; }

static int cached(struct verdict *v, uint64_t fp)
{
    char path[4096], line[256], want[64];
    int ok = 0;
    FILE *f;

    if (!cache_file(path, sizeof(path), "winlayer-gpu", 0) || !(f = fopen(path, "r"))) return 0;
    snprintf(want, sizeof(want), "%s %016llx\n", CACHE_VERSION, (unsigned long long)fp);
    memset(v, 0, sizeof(*v));
    if (fgets(line, sizeof(line), f) && !strcmp(line, want) &&
        fgets(line, sizeof(line), f) && sscanf(line, "%d %d %d", &v->dxvk, &v->vkd3d, &v->nvidia) == 3 &&
        fgets(v->gpu, sizeof(v->gpu), f) && fgets(v->no_dxvk, sizeof(v->no_dxvk), f) &&
        fgets(v->no_vkd3d, sizeof(v->no_vkd3d), f))
    {
        chomp(v->gpu);
        chomp(v->no_dxvk);
        chomp(v->no_vkd3d);
        ok = 1;
    }
    fclose(f);
    return ok;
}

static void write_atomic(const char *path, const char *text)
{
    char tmp[4200];
    FILE *f;

    snprintf(tmp, sizeof(tmp), "%s.%d", path, (int)getpid());
    if (!(f = fopen(tmp, "w"))) return;
    fputs(text, f);
    if (fclose(f) == 0) rename(tmp, path);
    else unlink(tmp);
}

static void remember(const struct verdict *v, uint64_t fp)
{
    char path[4096], text[1024];

    if (!cache_file(path, sizeof(path), "winlayer-gpu", 1)) return;
    snprintf(text, sizeof(text), "%s %016llx\n%d %d %d\n%s\n%s\n%s\n", CACHE_VERSION,
             (unsigned long long)fp, v->dxvk, v->vkd3d, v->nvidia, v->gpu, v->no_dxvk, v->no_vkd3d);
    write_atomic(path, text);
}

/* ---- the choice the person made, if any --------------------------- */

static enum choice word_choice(const char *s)
{
    if (s && !strcmp(s, "vulkan")) return CHOICE_VULKAN;
    if (s && !strcmp(s, "opengl")) return CHOICE_OPENGL;
    return CHOICE_AUTO;
}

/* the last direct3d= line of a windows.conf; CHOICE_AUTO when none */
static enum choice conf_choice(const char *path)
{
    enum choice c = CHOICE_AUTO;
    char line[256];
    FILE *f = fopen(path, "r");

    if (!f) return c;
    while (fgets(line, sizeof(line), f))
    {
        char *p = line + strspn(line, " \t"), *end;
        if (strncmp(p, "direct3d", 8)) continue;
        p += 8;
        p += strspn(p, " \t");
        if (*p++ != '=') continue;
        p += strspn(p, " \t");
        end = p + strcspn(p, " \t\r\n");
        if (end[strspn(end, " \t\r\n")]) continue;
        *end = 0;
        if (!strcmp(p, "auto")) c = CHOICE_AUTO;
        else if (word_choice(p) != CHOICE_AUTO) c = word_choice(p);
    }
    fclose(f);
    return c;
}

static enum choice person_choice(const char *space, const char **where)
{
    const char *cfg = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    const char *sys = getenv("RAYE_WINDOWS_CONF");
    char path[4096];
    enum choice c;

    *where = "RAYE_WINDOWS_DIRECT3D";
    if ((c = word_choice(getenv("RAYE_WINDOWS_DIRECT3D"))) != CHOICE_AUTO) return c;
    *where = "the program's settings";
    snprintf(path, sizeof(path), "%s/.raye-windows.conf", space ? space : "");
    if (space && (c = conf_choice(path)) != CHOICE_AUTO) return c;
    *where = "~/.config/raye/windows.conf";
    if (cfg && cfg[0] == '/') snprintf(path, sizeof(path), "%s/raye/windows.conf", cfg);
    else snprintf(path, sizeof(path), "%s/.config/raye/windows.conf", home ? home : "");
    if ((c = conf_choice(path)) != CHOICE_AUTO) return c;
    *where = "/etc/raye/windows.conf";
    if (sys && *sys) copy(path, sizeof(path), sys);
    else sys_path(path, sizeof(path), "/etc/raye/windows.conf");
    return conf_choice(path);
}

/* ---- saying it once ----------------------------------------------- */

static int said_before(const char *msg)
{
    char path[4096], line[64], key[32], keep[SAID_KEEP][64], text[SAID_KEEP * 64 + 64] = "";
    int n = 0, i, found = 0;
    FILE *f;

    if (!cache_file(path, sizeof(path), "winlayer-said", 1)) return 0;
    snprintf(key, sizeof(key), "%016llx\n", (unsigned long long)fnv(0xcbf29ce484222325ULL, msg));
    if ((f = fopen(path, "r")))
    {
        while (fgets(line, sizeof(line), f))
        {
            if (!strcmp(line, key)) found = 1;
            copy(keep[n % SAID_KEEP], sizeof(keep[0]), line);
            n++;
        }
        fclose(f);
    }
    if (found) return 1;
    for (i = n > SAID_KEEP - 1 ? n - (SAID_KEEP - 1) : 0; i < n; i++) strcat(text, keep[i % SAID_KEEP]);
    strcat(text, key);
    write_atomic(path, text);
    return 0;
}

static void say_once(const char *fmt, ...)
{
    const char *sink = getenv("RAYE_WINE_GPU_LOG");
    char msg[512];
    va_list ap;
    FILE *f;

    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    if (said_before(msg)) return;
    if (sink && *sink)
    {
        if ((f = fopen(sink, "a")))
        {
            fprintf(f, "%s\n", msg);
            fclose(f);
        }
        return;
    }
    openlog("raye-winlayer", 0, LOG_USER);
    syslog(LOG_INFO, "%s", msg);
    closelog();
}

static void explain(const struct verdict *v, enum choice c, const char *where)
{
    const char *gpu = v->gpu[0] ? v->gpu : "this computer";

    if (c == CHOICE_OPENGL)
        say_once("Raye WinLayer: Direct3D draws with OpenGL, as set in %s.", where);
    else if (c == CHOICE_VULKAN)
        say_once("Raye WinLayer: Direct3D runs on Vulkan, as set in %s.%s", where,
                 v->dxvk ? "" : " This graphics card may not run it, so games may not start.");
    else if (!v->dxvk && (!strcmp(v->no_dxvk, "Vulkan") || !strncmp(v->no_dxvk, "a GPU", 5)))
        say_once("Raye WinLayer: no graphics card with Vulkan was found, so Windows games draw with OpenGL.");
    else if (!v->dxvk)
        say_once("Raye WinLayer: %s cannot run Direct3D on Vulkan (it lacks %s), so Windows games "
                 "draw with OpenGL instead. Nothing needs fixing.", gpu, v->no_dxvk);
    else if (!v->vkd3d)
        say_once("Raye WinLayer: %s runs Direct3D 8 to 11 on Vulkan. DirectX 12 games cannot run on it "
                 "(it lacks %s).", gpu, v->no_vkd3d);
    else
        say_once("Raye WinLayer: Direct3D runs on Vulkan on %s.", gpu);
}

/* ---- main --------------------------------------------------------- */

static struct verdict current(void)
{
    uint64_t fp = fingerprint();
    struct verdict v;

    if (!cached(&v, fp))
    {
        v = probe(NULL);
        remember(&v, fp);
    }
    return v;
}

static int use_vulkan(const struct verdict *v, enum choice c)
{
    return c == CHOICE_VULKAN || (c == CHOICE_AUTO && v->dxvk);
}

static int print_env(const char *space)
{
    struct verdict v = current();
    const char *where;
    enum choice c = person_choice(space, &where);

    explain(&v, c, where);
    if (!use_vulkan(&v, c))
        printf("RAYE_WINE_OVERRIDES='%s'\n", builtin_d3d);
    else if (v.nvidia)
        printf("RAYE_WINE_OVERRIDES='%s'\nDXVK_ENABLE_NVAPI=1\n", nvapi_on);
    else
        printf("RAYE_WINE_OVERRIDES=''\n");
    return use_vulkan(&v, c) ? 0 : 1;
}

static int print_proton(void)
{
    struct verdict v = current();
    const char *where;
    enum choice c = person_choice(NULL, &where);

    explain(&v, c, where);
    if (!use_vulkan(&v, c)) printf("PROTON_USE_WINED3D=1\n");
    return use_vulkan(&v, c) ? 0 : 1;
}

static int print_report(void)
{
    struct verdict v = probe(stdout);
    const char *where;
    enum choice c = person_choice(NULL, &where);

    remember(&v, fingerprint());
    if (c != CHOICE_AUTO) printf("Set in %s\n", where);
    if (!use_vulkan(&v, c))
        printf("Direct3D: builtin (OpenGL)\n");
    else
        printf("Direct3D: Vulkan on %s%s%s\n", v.gpu[0] ? v.gpu : "?", v.nvidia ? ", NVAPI on" : "",
               v.vkd3d ? "" : "; no Direct3D 12");
    return use_vulkan(&v, c) ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--env")) return print_env(NULL);
    if (argc == 4 && !strcmp(argv[1], "--env") && !strcmp(argv[2], "--space") && argv[3][0] == '/')
        return print_env(argv[3]);
    if (argc == 2 && !strcmp(argv[1], "--proton")) return print_proton();
    if (argc != 1)
    {
        fprintf(stderr, "usage: raye-wine-gpu [--env [--space DIR] | --proton]\n");
        return 2;
    }
    return print_report();
}
