/*
 * gpu-win/mesa/tests/clinterop/clinterop_vk.c：与本项目 Vulkan 驱动互操作的测试项
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：CMP-FEAT-EXTM
 *
 * 用途：核对 OpenCL 收不收本项目的 Vulkan 驱动导出的分配，以及两侧报的驱动 UUID 是否同一串。
 * 这一组是"对端"：分配由 Vulkan 一侧建、由 OpenCL 一侧导入，方向与 extmem 的 D3D11 → OpenCL 相反，
 * 但落到 CL 设备上的路径相同（按 NT 句柄导出、clCreateBufferWithProperties /
 * clCreateImageWithProperties 导入）。两项：
 *
 *   vkexport  Vulkan 一侧导出四样东西，每样取一个 NT 句柄交给 OpenCL 导入：
 *             a. 16384 字节的缓冲：Vulkan 侧映射写 64x64 RGBA8 的图样，OpenCL 侧按缓冲导入，
 *                内核 addone 每个字节加 1，两侧各读一遍与"图样加 1"逐字节比。
 *             b. 线性二维图像 64x64 RGBA8：按 vkGetImageSubresourceLayout 的行距把图样写进映射内存，
 *                OpenCL 侧按 CL_RGBA/CL_UNORM_INT8 的 CL_MEM_OBJECT_IMAGE2D 导入（image_row_pitch 给 0），
 *                内核 writeimg 写回图样加 1，两侧各读一遍逐像素比（Vulkan 侧按 subresource layout 的
 *                offset 与 rowPitch）。
 *             c. 两级 mip 的二维图像、d. 两层的二维图像：同一套导出，期望 OpenCL 侧按形状拒绝。
 *                cl_image_desc 的 num_mip_levels 与 image_array_size 只对 GL 与 D3D11 的子资源导入
 *                有意义，rusticl 的图像对象按单级单层建（src/gallium/frontends/rusticl/core/memory.rs
 *                的导入判定），回 CL_INVALID_* 之一即算这一例过；驱动这一层已能按描述块还原这种分配
 *                （pan_resource_ext_mem_win32.h 的还原计划收多级 mip 与多层），等 OpenCL 侧放开子资源
 *                导入即通。
 *             c2（可选）. 最优布局（OPTIMAL）的二维图像：不做 Vulkan 侧的内容比对（不排版面拷贝），
 *                OpenCL 侧导入成功后写一遍再读回比对，比对通过即算这一例过；Vulkan 侧建不出
 *                （格式不支持导出、修饰符不在可共享布局表里）时这一例记 SKIP 并写原因。
 *
 *   vkuuid    OpenCL 设备报的 CL_DRIVER_UUID_KHR 与同一块适配器上 Vulkan 设备报的 driverUUID 逐字节
 *             相同。两侧同一串、同一取法，实现只有一份（src/panfrost/lib/pan_driver_uuid.h：
 *             PACKAGE_VERSION 与 MESA_GIT_SHA1 相接之后取摘要的前 16 字节）。
 *
 * 不链 vulkan-1.lib：入口全部经 LoadLibraryW("vulkan-1.dll") 与 vkGetInstanceProcAddr 动态取（与
 * mesa/tests/vkinterop 的做法相同），取不到时这一项记 SKIP 并写原因，不弹框、不断言。物理设备按 CL
 * 设备报的 CL_DEVICE_LUID_KHR 选（RunLuid 已填好 g_clLuid），选不到时同样记 SKIP 并写原因。
 *
 * 测试项的输出格式、失败行（FAIL step=… object=… param=… err=…）与 SKIP 行的写法见 clinterop.c 的
 * 文件头；判据见 docs/compute/opencl-features/external/testing.md 的 vkexport 与 vkuuid 两行。
 */

/* cl.h 不定义这个宏时会给一条 #pragma message（/WX 下算警告）。 */
#define CL_TARGET_OPENCL_VERSION 300

/* 入口全部运行时取：不给原型（VK_NO_PROTOTYPES），也不链导入库。VK_USE_PLATFORM_WIN32_KHR 带来
 * vkGetMemoryWin32HandleKHR、VkExportMemoryWin32HandleInfoKHR 与 opaque win32 句柄类型。 */
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR

#include <windows.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

/* 本程序的公共接口：入口表、报告函数与设备信息，定义都在 clinterop.c。 */
#include "clinterop.h"

#define VK_ADDONE_LOCAL 64u /* addone 的局部工作组，与 clinterop.c 的 ADDONE_LOCAL 同值 */
#define VK_SKIP_LEN 256     /* g_skipWhy 的缓冲长度 */

/* ---- Vulkan 侧：入口表 ------------------------------------------------------------------------- */
/* 名称即 vkGetInstanceProcAddr（全局与实例级）或 vkGetDeviceProcAddr（设备级）的参数。只列这套测试
 * 用到的入口：导出要比对的只有建对象、取内存要求、绑定、映射与取 NT 句柄。 */
#define VK_GLOBAL_FUNCS(X) X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)
#define VK_INSTANCE_FUNCS(X)                                                                                           \
    X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) X(vkGetPhysicalDeviceQueueFamilyProperties) \
    X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)                                   \
    X(vkGetPhysicalDeviceMemoryProperties)
#define VK_DEVICE_FUNCS(X)                                                                                             \
    X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) X(vkDestroyBuffer)                    \
    X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkCreateImage) X(vkDestroyImage)                          \
    X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkGetImageSubresourceLayout) X(vkAllocateMemory)            \
    X(vkFreeMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkFlushMappedMemoryRanges) X(vkGetMemoryWin32HandleKHR)

#define VK_DECLARE(f) static PFN_##f p_##f;
VK_GLOBAL_FUNCS(VK_DECLARE)
VK_INSTANCE_FUNCS(VK_DECLARE)
VK_DEVICE_FUNCS(VK_DECLARE)
#undef VK_DECLARE

/* 设备 LUID 与 driverUUID 都要 VkPhysicalDeviceIDProperties：Vulkan 1.1 的核心入口或
 * VK_KHR_get_physical_device_properties2 的两个名字，运行时看驱动给哪一个。 */
static PFN_vkGetPhysicalDeviceProperties2 p_vkGetPhysicalDeviceProperties2;
static PFN_vkGetPhysicalDeviceProperties2KHR p_vkGetPhysicalDeviceProperties2KHR;

static HMODULE g_vkLib;
static PFN_vkGetInstanceProcAddr g_vkGipa;
static VkInstance g_vkInst;
static VkPhysicalDevice g_vkPd;
static VkPhysicalDeviceProperties g_vkPdProps;
static VkDevice g_vkDev;
static VkQueue g_vkQueue;
/* 选中那块物理设备报的 driverUUID：它是 VkPhysicalDeviceIDProperties 的一项，不在
 * VkPhysicalDeviceProperties 里。全 0 表示对方没报。 */
static unsigned char g_vkDriverUuid[VK_UUID_SIZE];
static uint32_t g_vkQfi;
static char g_vkName[256];
static char g_skipBuf[VK_SKIP_LEN];

/* 导出给 OpenCL 的分配与内核：源码嵌在程序里，避免运行时找 .cl 文件。addone 按字节加 1（缓冲导入），
 * writeimg 按坐标写"图样加 1"（图像导入）；两个算式与主机侧的 AddOneFill 和 PatternFill 逐项相同，
 * 图样的四个通道取值都不超过 250，加 1 不回绕，比对可以逐字节严格相等。 */
static const char *g_vkSource =
    "__kernel void addone(__global uchar *buf)\n"
    "{\n"
    "    size_t i = get_global_id(0);\n"
    "    buf[i] = (uchar)(buf[i] + 1u);\n"
    "}\n"
    "\n"
    "__kernel void writeimg(__write_only image2d_t img)\n"
    "{\n"
    "    int x = (int)get_global_id(0);\n"
    "    int y = (int)get_global_id(1);\n"
    "    float4 c;\n"
    "    c.x = (float)(((uint)x * 3u) % 251u + 1u) / 255.0f;\n"
    "    c.y = (float)(((uint)y * 5u) % 249u + 1u) / 255.0f;\n"
    "    c.z = (float)(((uint)x * 7u + (uint)y * 3u) % 247u + 1u) / 255.0f;\n"
    "    c.w = 201.0f / 255.0f;\n"
    "    write_imagef(img, (int2)(x, y), c);\n"
    "}\n";

/* ---- 小工具 ------------------------------------------------------------------------------------ */
/* VkResult 的名字表：失败行与"这一例跳过"的说明行用，只列这套测试会遇到的几个。 */
static const char *
VkResultName(VkResult r)
{
    switch (r) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_INCOMPLETE: return "VK_INCOMPLETE";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
    case VK_ERROR_INVALID_EXTERNAL_HANDLE: return "VK_ERROR_INVALID_EXTERNAL_HANDLE";
    default: return "VK_ERROR_<other>";
    }
}

/* 一行失败的 Vulkan 调用：与 FailStep 同一个排法，错误码是 VkResult 的取值与名字。 */
static void
FailVk(const char *step, const char *object, const char *param, VkResult r)
{
    printf("   FAIL step=%s object=%s param=%s err=%d (%s)\n", step, object, param, (int)r, VkResultName(r));
}

/* 8 字节 LUID 的写法与 clinterop.c 的 LuidStr 相同：高位在前，两段 32 位。 */
static void
LuidStr(const unsigned char *luid, char *buf, size_t cap)
{
    unsigned long low = (unsigned long)luid[0] | ((unsigned long)luid[1] << 8) | ((unsigned long)luid[2] << 16) |
                        ((unsigned long)luid[3] << 24);
    unsigned long high = (unsigned long)luid[4] | ((unsigned long)luid[5] << 8) | ((unsigned long)luid[6] << 16) |
                         ((unsigned long)luid[7] << 24);

    snprintf(buf, cap, "0x%08lx:0x%08lx", high, low);
}

/* 16 字节的写法：32 位小写十六进制（判据按 ^[0-9a-f]{32}$ 取，见 board-checks.psd1 的 info 行）。 */
static void
UuidStr(const unsigned char *uuid, char *buf, size_t cap)
{
    size_t i;

    if (cap < 33) {
        if (cap > 0) {
            buf[0] = '\0';
        }
        return;
    }
    for (i = 0; i < 16u; i++) {
        snprintf(buf + i * 2u, cap - i * 2u, "%02x", (unsigned)uuid[i]);
    }
}

static int
VkHasExt(const VkExtensionProperties *list, uint32_t count, const char *name)
{
    uint32_t i;

    for (i = 0; i < count; i++) {
        if (strcmp(list[i].extensionName, name) == 0) {
            return 1;
        }
    }
    return 0;
}

/* 期望拒绝时认哪些码：形状相关的四句 CL_INVALID_*。 */
static int
IsShapeErr(cl_int err)
{
    return err == CL_INVALID_VALUE || err == CL_INVALID_IMAGE_DESCRIPTOR ||
           err == CL_INVALID_IMAGE_FORMAT_DESCRIPTOR || err == CL_INVALID_IMAGE_SIZE;
}

/* 选一个带 want 全部属性的内存类型。导出给 OpenCL 的分配要在主机上写图样与读回，所以各例都要
 * HOST_VISIBLE|HOST_COHERENT；找不到时返回 UINT32_MAX。 */
static uint32_t
PickMemoryType(uint32_t bits, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties mp;
    uint32_t i;

    memset(&mp, 0, sizeof mp);
    p_vkGetPhysicalDeviceMemoryProperties(g_vkPd, &mp);
    for (i = 0; i < mp.memoryTypeCount; i++) {
        if ((bits & (1u << i)) == 0) {
            continue;
        }
        if ((mp.memoryTypes[i].propertyFlags & want) == want) {
            return i;
        }
    }
    return UINT32_MAX;
}

/* 建一块可导出的内存并绑到 buffer 或 image 上（两者只给自己的那一个，另一个给 VK_NULL_HANDLE）。
 * 分配走专用分配（VkMemoryDedicatedAllocateInfo）：导出图像的分配要求 DEDICATED_ONLY 时也能建。
 * 失败时 stepOut 写卡住的那一步，调用方决定记 FAIL 还是 SKIP。 */
static VkResult
VkAllocExportMem(const VkMemoryRequirements *req, VkBuffer buf, VkImage img, VkDeviceMemory *out, const char **stepOut)
{
    const VkExportMemoryWin32HandleInfoKHR ew = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
        .pAttributes = NULL,
        .dwAccess = GENERIC_ALL,
        .name = NULL,
    };
    const VkExportMemoryAllocateInfo em = {
        .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
        .pNext = &ew,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
    };
    const VkMemoryDedicatedAllocateInfo ded = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
        .pNext = &em,
        .image = img,
        .buffer = buf,
    };
    VkMemoryAllocateInfo ai;
    uint32_t type;
    VkResult r;

    type = PickMemoryType(req->memoryTypeBits,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (type == UINT32_MAX) {
        *stepOut = "memory type (HOST_VISIBLE|HOST_COHERENT)";
        return VK_ERROR_FEATURE_NOT_PRESENT;
    }
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &ded;
    ai.allocationSize = req->size;
    ai.memoryTypeIndex = type;
    *out = VK_NULL_HANDLE;
    r = p_vkAllocateMemory(g_vkDev, &ai, NULL, out);
    if (r != VK_SUCCESS) {
        *out = VK_NULL_HANDLE;
        *stepOut = "vkAllocateMemory";
        return r;
    }
    if (buf != VK_NULL_HANDLE) {
        r = p_vkBindBufferMemory(g_vkDev, buf, *out, 0);
        *stepOut = "vkBindBufferMemory";
    } else {
        r = p_vkBindImageMemory(g_vkDev, img, *out, 0);
        *stepOut = "vkBindImageMemory";
    }
    if (r != VK_SUCCESS) {
        return r;
    }
    *stepOut = NULL;
    return VK_SUCCESS;
}

/* 取内存的 NT 句柄（VK_KHR_external_memory_win32 的设备级入口）。 */
static VkResult
VkExportHandle(VkDeviceMemory mem, HANDLE *out)
{
    const VkMemoryGetWin32HandleInfoKHR gi = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
        .pNext = NULL,
        .memory = mem,
        .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
    };

    *out = NULL;
    return p_vkGetMemoryWin32HandleKHR(g_vkDev, &gi, out);
}

/* 建一张 64x64 R8G8B8A8_UNORM 的二维图像、绑一块可导出的主机可见内存、取 NT 句柄。布局（线性或
 * 驱动自选）、级数与层数由调用方给。成功返回 VK_SUCCESS，失败时 stepOut 写卡住的那一步。 */
static VkResult
VkMakeImage(uint32_t mipLevels, uint32_t arrayLayers, VkImageTiling tiling, VkImageUsageFlags usage, VkImage *outImg,
            VkDeviceMemory *outMem, HANDLE *outHandle, const char **stepOut)
{
    const VkExternalMemoryImageCreateInfo ei = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
        .pNext = NULL,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
    };
    const VkImageCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = &ei,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = VK_FORMAT_R8G8B8A8_UNORM,
        .extent = {IMG_W, IMG_H, 1},
        .mipLevels = mipLevels,
        .arrayLayers = arrayLayers,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = tiling,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = NULL,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkMemoryRequirements req;
    VkResult r;

    *outImg = VK_NULL_HANDLE;
    *outMem = VK_NULL_HANDLE;
    *outHandle = NULL;
    r = p_vkCreateImage(g_vkDev, &ci, NULL, outImg);
    if (r != VK_SUCCESS) {
        *stepOut = "vkCreateImage";
        return r;
    }
    memset(&req, 0, sizeof req);
    p_vkGetImageMemoryRequirements(g_vkDev, *outImg, &req);
    r = VkAllocExportMem(&req, VK_NULL_HANDLE, *outImg, outMem, stepOut);
    if (r != VK_SUCCESS) {
        return r;
    }
    r = VkExportHandle(*outMem, outHandle);
    if (r != VK_SUCCESS) {
        *stepOut = "vkGetMemoryWin32HandleKHR";
        return r;
    }
    *stepOut = NULL;
    return VK_SUCCESS;
}

/* 映射内存、写 range、取消映射。失败时写一行 FAIL 并返回 0。 */
static int
VkWriteRange(VkDeviceMemory mem, const void *src, size_t bytes, const char *object)
{
    VkMappedMemoryRange flush;
    VkResult r;
    void *map = NULL;

    r = p_vkMapMemory(g_vkDev, mem, 0, VK_WHOLE_SIZE, 0, &map);
    if (r != VK_SUCCESS) {
        FailVk("vkMapMemory", object, "offset=0 size=WHOLE", r);
        return 0;
    }
    memcpy(map, src, bytes);
    memset(&flush, 0, sizeof flush);
    flush.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    flush.pNext = NULL;
    flush.memory = mem;
    flush.offset = 0;
    flush.size = VK_WHOLE_SIZE;
    r = p_vkFlushMappedMemoryRanges(g_vkDev, 1, &flush);
    p_vkUnmapMemory(g_vkDev, mem);
    if (r != VK_SUCCESS) {
        FailVk("vkFlushMappedMemoryRanges", object, "offset=0 size=WHOLE", r);
        return 0;
    }
    return 1;
}

/* 属性的排法照规范与 CTS，与 clinterop.c 的 RunExtmem 相同：<句柄类型>=<句柄值>，再列设备，最后
 * 列表结束与 0。句柄不做成 host_ptr。 */
static void
HandleProps(cl_mem_properties *props, HANDLE h)
{
    props[0] = (cl_mem_properties)CL_EXTERNAL_MEMORY_HANDLE_OPAQUE_WIN32_KHR;
    props[1] = (cl_mem_properties)(uintptr_t)h;
    props[2] = (cl_mem_properties)CL_MEM_DEVICE_HANDLE_LIST_KHR;
    props[3] = (cl_mem_properties)(uintptr_t)g_device;
    props[4] = (cl_mem_properties)CL_MEM_DEVICE_HANDLE_LIST_END_KHR;
    props[5] = 0;
}

/* 期望值：图样每个字节加 1（addone 内核做的），与 clinterop.c 的 ExpectedFill 同值。 */
static void
AddOneFill(unsigned char *buf)
{
    size_t i;

    PatternFill(buf);
    for (i = 0; i < TOTAL_BYTES; i++) {
        buf[i] = (unsigned char)(buf[i] + 1u);
    }
}

/* ---- Vulkan 对端的装载与拆除 -------------------------------------------------------------------- */
/* 打开 Vulkan 对端：载入 vulkan-1.dll、建实例、按 g_clLuid 选出同一块适配器上的物理设备，needDevice
 * 为 1 时另建设备与队列（vkuuid 只要物理设备的 properties）。任何一步不成就把原因写进 g_skipWhy 并
 * 返回 0：这一项记 SKIP，不弹框、不断言。 */
static int
VkPeerOpen(int needDevice)
{
    static VkExtensionProperties ie[128];
    static VkExtensionProperties de[256];
    static VkPhysicalDevice pds[16];
    static VkQueueFamilyProperties qfp[16];
    VkPhysicalDeviceProperties p;
    VkPhysicalDeviceIDProperties idp;
    VkPhysicalDeviceProperties2KHR p2;
    const char *iexts[2];
    const char *dexts[2];
    const char *missing = NULL;
    uint32_t niexts = 0;
    uint32_t npd = 16;
    uint32_t n = 0;
    uint32_t ndext = 256;
    uint32_t nqf = 16;
    uint32_t pick = UINT32_MAX;
    uint32_t i;
    char luid[32];
    VkResult r;

    g_vkLib = LoadLibraryW(L"vulkan-1.dll");
    if (g_vkLib == NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vulkan-1.dll could not be loaded (GetLastError=%lu)",
                 (unsigned long)GetLastError());
        g_skipWhy = g_skipBuf;
        return 0;
    }
    g_vkGipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g_vkLib, "vkGetInstanceProcAddr");
    if (g_vkGipa == NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vulkan-1.dll has no vkGetInstanceProcAddr");
        g_skipWhy = g_skipBuf;
        return 0;
    }
    printf("   vulkan-1.dll loaded, vkGetInstanceProcAddr %p\n", (void *)g_vkGipa);

#define LOAD_G(f)                                                                                                      \
    if (missing == NULL && (p_##f = (PFN_##f)g_vkGipa(NULL, #f)) == NULL)                                              \
        missing = #f;
    VK_GLOBAL_FUNCS(LOAD_G)
#undef LOAD_G
    if (missing != NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vulkan-1.dll has no %s", missing);
        g_skipWhy = g_skipBuf;
        return 0;
    }

    r = p_vkEnumerateInstanceExtensionProperties(NULL, &n, NULL);
    if (r == VK_SUCCESS) {
        n = n < 128 ? n : 128;
        r = p_vkEnumerateInstanceExtensionProperties(NULL, &n, ie);
    }
    if (r != VK_SUCCESS) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkEnumerateInstanceExtensionProperties failed (result=%d, %s)", (int)r,
                 VkResultName(r));
        g_skipWhy = g_skipBuf;
        return 0;
    }
    if (VkHasExt(ie, n, VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME)) {
        iexts[niexts++] = VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME;
    }
    if (VkHasExt(ie, n, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
        iexts[niexts++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
    }
    printf("   %u instance extensions; %s=%s %s=%s\n", (unsigned)n,
           VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME, niexts >= 1 ? "yes" : "NO",
           VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, niexts >= 2 ? "yes" : "NO");

    {
        /* 1.0 起头：板上装的是本项目的驱动，实例只要建得出来 */
        const VkApplicationInfo app = {
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pNext = NULL,
            .pApplicationName = "clinterop",
            .applicationVersion = 1,
            .pEngineName = "clinterop-vk",
            .engineVersion = 1,
            .apiVersion = VK_API_VERSION_1_0,
        };
        const VkInstanceCreateInfo ici = {
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .pNext = NULL,
            .flags = 0,
            .pApplicationInfo = &app,
            .enabledLayerCount = 0,
            .ppEnabledLayerNames = NULL,
            .enabledExtensionCount = niexts,
            .ppEnabledExtensionNames = iexts,
        };

        r = p_vkCreateInstance(&ici, NULL, &g_vkInst);
    }
    if (r != VK_SUCCESS) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkCreateInstance failed (result=%d, %s)", (int)r, VkResultName(r));
        g_skipWhy = g_skipBuf;
        return 0;
    }
#define LOAD_I(f)                                                                                                      \
    if (missing == NULL && (p_##f = (PFN_##f)g_vkGipa(g_vkInst, #f)) == NULL)                                          \
        missing = #f;
    VK_INSTANCE_FUNCS(LOAD_I)
#undef LOAD_I
    if (missing != NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "the Vulkan instance has no %s", missing);
        g_skipWhy = g_skipBuf;
        return 0;
    }
    /* 两个入口名看驱动给哪一个：1.1 的核心名，或 KHR 扩展名。都没有时读不到 deviceLUID */
    p_vkGetPhysicalDeviceProperties2 = (PFN_vkGetPhysicalDeviceProperties2)(void *)g_vkGipa(
        g_vkInst, "vkGetPhysicalDeviceProperties2");
    p_vkGetPhysicalDeviceProperties2KHR = (PFN_vkGetPhysicalDeviceProperties2KHR)(void *)g_vkGipa(
        g_vkInst, "vkGetPhysicalDeviceProperties2KHR");
    if (p_vkGetPhysicalDeviceProperties2 == NULL && p_vkGetPhysicalDeviceProperties2KHR == NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf,
                 "the Vulkan instance has neither vkGetPhysicalDeviceProperties2 nor "
                 "vkGetPhysicalDeviceProperties2KHR, so deviceLUID cannot be read");
        g_skipWhy = g_skipBuf;
        return 0;
    }

    r = p_vkEnumeratePhysicalDevices(g_vkInst, &npd, pds);
    if (r == VK_ERROR_INITIALIZATION_FAILED) { /* loader 1.3+ 在 0 个设备时这样报 */
        npd = 0;
    } else if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkEnumeratePhysicalDevices failed (result=%d, %s)", (int)r,
                 VkResultName(r));
        g_skipWhy = g_skipBuf;
        return 0;
    }
    if (npd == 0) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkEnumeratePhysicalDevices returned no physical device");
        g_skipWhy = g_skipBuf;
        return 0;
    }
    LuidStr(g_clLuid, luid, sizeof luid);
    printf("   CL_DEVICE_LUID_KHR %s\n", luid);
    for (i = 0; i < npd; i++) {
        int luidOk = 0;

        memset(&p, 0, sizeof p);
        p_vkGetPhysicalDeviceProperties(pds[i], &p);
        memset(&idp, 0, sizeof idp);
        memset(&p2, 0, sizeof p2);
        idp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
        p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        p2.pNext = &idp;
        if (p_vkGetPhysicalDeviceProperties2 != NULL) {
            p_vkGetPhysicalDeviceProperties2(pds[i], (VkPhysicalDeviceProperties2 *)&p2);
        } else {
            p_vkGetPhysicalDeviceProperties2KHR(pds[i], &p2);
        }
        printf("   device[%u] \"%s\" (api %u.%u.%u, vendor 0x%04x device 0x%04x) luid ", (unsigned)i, p.deviceName,
               VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion),
               (unsigned)p.vendorID, (unsigned)p.deviceID);
        if (idp.deviceLUIDValid) {
            char devLuid[32];

            LuidStr(idp.deviceLUID, devLuid, sizeof devLuid);
            printf("%s\n", devLuid);
            luidOk = (memcmp(idp.deviceLUID, g_clLuid, CL_LUID_SIZE_KHR) == 0);
        } else {
            printf("(not valid)\n");
        }
        if (pick == UINT32_MAX && luidOk) {
            pick = i;
            g_vkPdProps = p;
            memcpy(g_vkDriverUuid, idp.driverUUID, sizeof g_vkDriverUuid);
        }
    }
    if (pick == UINT32_MAX) {
        snprintf(g_skipBuf, sizeof g_skipBuf,
                 "no Vulkan physical device matches CL_DEVICE_LUID_KHR %s (the board must have this project's "
                 "Vulkan driver installed)",
                 luid);
        g_skipWhy = g_skipBuf;
        return 0;
    }
    g_vkPd = pds[pick];
    snprintf(g_vkName, sizeof g_vkName, "%s", g_vkPdProps.deviceName);
    printf("   picked Vulkan device \"%s\" (same LUID as the CL device)\n", g_vkName);
    if (!needDevice) {
        return 1;
    }

    /* 设备侧两个扩展：导出 NT 句柄要 VK_KHR_external_memory_win32，它要求 VK_KHR_external_memory */
    r = p_vkEnumerateDeviceExtensionProperties(g_vkPd, NULL, &ndext, NULL);
    if (r == VK_SUCCESS) {
        ndext = ndext < 256 ? ndext : 256;
        r = p_vkEnumerateDeviceExtensionProperties(g_vkPd, NULL, &ndext, de);
        if (r == VK_INCOMPLETE) {
            r = VK_SUCCESS; /* 结果照样可用，只少几条 */
        }
    }
    if (r != VK_SUCCESS) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkEnumerateDeviceExtensionProperties failed (result=%d, %s)", (int)r,
                 VkResultName(r));
        g_skipWhy = g_skipBuf;
        return 0;
    }
    if (!VkHasExt(de, ndext, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME) ||
        !VkHasExt(de, ndext, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME)) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "the Vulkan device %s reports neither %s nor %s",
                 VkHasExt(de, ndext, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME) ? "reports" : "lacks",
                 VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
        g_skipWhy = g_skipBuf;
        return 0;
    }
    dexts[0] = VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME;
    dexts[1] = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
    p_vkGetPhysicalDeviceQueueFamilyProperties(g_vkPd, &nqf, qfp);
    g_vkQfi = UINT32_MAX;
    for (i = 0; i < nqf; i++) {
        printf("   family[%u] flags 0x%x count %u\n", (unsigned)i, (unsigned)qfp[i].queueFlags,
               (unsigned)qfp[i].queueCount);
        if (g_vkQfi == UINT32_MAX && qfp[i].queueCount > 0 && (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
            g_vkQfi = i;
        }
    }
    if (g_vkQfi == UINT32_MAX) {
        for (i = 0; i < nqf; i++) {
            if (qfp[i].queueCount > 0) {
                g_vkQfi = i;
            }
        }
    }
    if (g_vkQfi == UINT32_MAX) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "the Vulkan device has no queue family");
        g_skipWhy = g_skipBuf;
        return 0;
    }
    {
        const float prio = 1.0f;
        const VkDeviceQueueCreateInfo qci = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .pNext = NULL,
            .flags = 0,
            .queueFamilyIndex = g_vkQfi,
            .queueCount = 1,
            .pQueuePriorities = &prio,
        };
        const VkDeviceCreateInfo dci = {
            .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
            .pNext = NULL,
            .flags = 0,
            .queueCreateInfoCount = 1,
            .pQueueCreateInfos = &qci,
            .enabledLayerCount = 0,
            .ppEnabledLayerNames = NULL,
            .enabledExtensionCount = 2,
            .ppEnabledExtensionNames = dexts,
            .pEnabledFeatures = NULL,
        };

        r = p_vkCreateDevice(g_vkPd, &dci, NULL, &g_vkDev);
    }
    if (r != VK_SUCCESS) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "vkCreateDevice failed (result=%d, %s)", (int)r, VkResultName(r));
        g_skipWhy = g_skipBuf;
        return 0;
    }
#define LOAD_D(f)                                                                                                      \
    if (missing == NULL && (p_##f = (PFN_##f)p_vkGetDeviceProcAddr(g_vkDev, #f)) == NULL)                              \
        missing = #f;
    VK_DEVICE_FUNCS(LOAD_D)
#undef LOAD_D
    if (missing != NULL) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "the Vulkan device has no %s", missing);
        g_skipWhy = g_skipBuf;
        return 0;
    }
    p_vkGetDeviceQueue(g_vkDev, g_vkQfi, 0, &g_vkQueue);
    printf("   vkCreateDevice ok, queue family %u\n", (unsigned)g_vkQfi);
    return 1;
}

/* 收掉 VkPeerOpen 建的对象：设备先等空闲，再放设备、实例与模块。 */
static void
VkPeerClose(void)
{
    if (g_vkDev != VK_NULL_HANDLE) {
        p_vkDeviceWaitIdle(g_vkDev);
        p_vkDestroyDevice(g_vkDev, NULL);
        g_vkDev = VK_NULL_HANDLE;
    }
    if (g_vkInst != VK_NULL_HANDLE) {
        p_vkDestroyInstance(g_vkInst, NULL);
        g_vkInst = VK_NULL_HANDLE;
    }
    if (g_vkLib != NULL) {
        FreeLibrary(g_vkLib);
        g_vkLib = NULL;
        g_vkGipa = NULL;
    }
    g_vkPd = VK_NULL_HANDLE;
    g_vkQueue = VK_NULL_HANDLE;
    g_vkQfi = 0;
    memset(&g_vkPdProps, 0, sizeof g_vkPdProps);
    memset(g_vkDriverUuid, 0, sizeof g_vkDriverUuid);
    g_vkName[0] = '\0';
}

/* ---- 例 a：缓冲 --------------------------------------------------------------------------------- */
/* Vulkan 建 16384 字节的可导出缓冲（能主机映射），映射写 64x64 RGBA8 的图样，导出 NT 句柄；OpenCL
 * 按缓冲导入、内核 addone 每字节加 1；两侧各读一遍与"图样加 1"逐字节比。 */
static int
VkCaseBuffer(const API *api, cl_context ctx, cl_command_queue queue, cl_program program)
{
    const VkExternalMemoryBufferCreateInfo eb = {
        .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
        .pNext = NULL,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
    };
    const VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .pNext = &eb,
        .flags = 0,
        .size = TOTAL_BYTES,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = NULL,
    };
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkMemoryRequirements req;
    cl_mem_properties props[6];
    HANDLE h = NULL;
    const char *step = NULL;
    void *map = NULL;
    unsigned char *host = NULL;
    unsigned char *want;
    unsigned char *expect;
    unsigned char *got;
    cl_mem clbuf = NULL;
    cl_kernel kernel = NULL;
    size_t global = TOTAL_BYTES;
    size_t local = VK_ADDONE_LOCAL;
    cl_int err = CL_SUCCESS;
    VkResult r;
    int ok = 0;

    host = (unsigned char *)malloc(TOTAL_BYTES * 3u);
    if (host == NULL) {
        printf("   FAIL step=malloc object=host buffers param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(TOTAL_BYTES * 3u));
        return 0;
    }
    want = host;
    expect = host + TOTAL_BYTES;
    got = host + TOTAL_BYTES * 2u;
    PatternFill(want);
    AddOneFill(expect);

    r = p_vkCreateBuffer(g_vkDev, &bci, NULL, &buf);
    if (r != VK_SUCCESS) {
        FailVk("vkCreateBuffer", "buffer (exported)", "size=16384 usage=transfer|storage", r);
        goto done;
    }
    memset(&req, 0, sizeof req);
    p_vkGetBufferMemoryRequirements(g_vkDev, buf, &req);
    r = VkAllocExportMem(&req, buf, VK_NULL_HANDLE, &mem, &step);
    if (r != VK_SUCCESS) {
        FailVk(step != NULL ? step : "vkAllocateMemory", "buffer (exported)",
               "size=16384 exportable HOST_VISIBLE|HOST_COHERENT", r);
        goto done;
    }
    if (!VkWriteRange(mem, want, TOTAL_BYTES, "buffer (exported)")) {
        goto done;
    }
    printf("   buffer 16384 bytes written on the Vulkan side\n");
    r = VkExportHandle(mem, &h);
    if (r != VK_SUCCESS || h == NULL) {
        FailVk("vkGetMemoryWin32HandleKHR", "buffer (exported)", "handleType=OPAQUE_WIN32",
               r != VK_SUCCESS ? r : VK_ERROR_INVALID_EXTERNAL_HANDLE);
        goto done;
    }
    printf("   NT handle 0x%llx for the buffer\n", (unsigned long long)(uintptr_t)h);

    HandleProps(props, h);
    clbuf = api->CreateBufferWithProperties(ctx, props, CL_MEM_READ_WRITE, TOTAL_BYTES, NULL, &err);
    if (clbuf == NULL || err != CL_SUCCESS) {
        FailStep("clCreateBufferWithProperties", "buffer (imported)", "size=16384 handle=NT", err);
        goto done;
    }
    printf("   buffer from the NT handle %p\n", (void *)clbuf);

    kernel = api->CreateKernel(program, "addone", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:addone", "name=addone", err);
        goto done;
    }
    err = api->SetKernelArg(kernel, 0, sizeof clbuf, &clbuf);
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, kernel, 1, NULL, &global, &local, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->EnqueueReadBuffer(queue, clbuf, CL_TRUE, 0, TOTAL_BYTES, got, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("kernel:addone", "buffer (imported)", "per-byte add 1 then clEnqueueReadBuffer", err);
        goto done;
    }
    printf("   addone: %llu bytes on the device\n", (unsigned long long)TOTAL_BYTES);
    if (!CompareBytes(got, expect, "OpenCL readback")) {
        printf("   FAIL step=compare object=OpenCL readback param=64x64 R8G8B8A8_UNORM err=0 (content mismatch)\n");
        goto done;
    }

    r = p_vkMapMemory(g_vkDev, mem, 0, VK_WHOLE_SIZE, 0, &map);
    if (r != VK_SUCCESS) {
        FailVk("vkMapMemory", "buffer (exported)", "readback after the CL kernel", r);
        goto done;
    }
    if (!CompareBytes((const unsigned char *)map, expect, "Vulkan readback")) {
        printf("   FAIL step=compare object=Vulkan readback param=64x64 R8G8B8A8_UNORM err=0 (content mismatch)\n");
        goto done;
    }
    printf("   case a: both sides read the same 16384 bytes (pattern + 1)\n");
    ok = 1;

done:
    if (map != NULL) {
        p_vkUnmapMemory(g_vkDev, mem);
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (clbuf != NULL) {
        api->ReleaseMemObject(clbuf);
    }
    if (h != NULL) {
        CloseHandle(h);
    }
    if (buf != VK_NULL_HANDLE) {
        p_vkDestroyBuffer(g_vkDev, buf, NULL);
    }
    if (mem != VK_NULL_HANDLE) {
        p_vkFreeMemory(g_vkDev, mem, NULL);
    }
    free(host);
    return ok;
}

/* ---- 例 b：线性二维图像 ------------------------------------------------------------------------- */
/* Vulkan 建 64x64 R8G8B8A8_UNORM、VK_IMAGE_TILING_LINEAR 的可导出图像，按 vkGetImageSubresourceLayout
 * 的行距把图样写进映射内存，导出 NT 句柄；OpenCL 按 CL_RGBA/CL_UNORM_INT8 的 CL_MEM_OBJECT_IMAGE2D
 * 导入（image_row_pitch 给 0：布局由建侧定），内核 writeimg 写回图样加 1；两侧各读一遍逐像素比，
 * Vulkan 侧按 subresource layout 的 offset 与 rowPitch 取行。 */
static int
VkCaseLinearImage(const API *api, cl_context ctx, cl_command_queue queue, cl_program program)
{
    const VkImageSubresource sub = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
    const char *step = NULL;
    VkSubresourceLayout layout;
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    VkMappedMemoryRange flush;
    cl_mem_properties props[6];
    cl_image_format fmt;
    cl_image_desc desc;
    HANDLE h = NULL;
    void *map = NULL;
    unsigned char *host = NULL;
    unsigned char *want;
    unsigned char *expect;
    unsigned char *got;
    cl_mem climg = NULL;
    cl_kernel kernel = NULL;
    size_t origin[3] = {0, 0, 0};
    size_t region[3] = {IMG_W, IMG_H, 1};
    size_t global[2];
    unsigned y;
    cl_int err = CL_SUCCESS;
    VkResult r;
    int ok = 0;

    host = (unsigned char *)malloc(TOTAL_BYTES * 3u);
    if (host == NULL) {
        printf("   FAIL step=malloc object=host buffers param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(TOTAL_BYTES * 3u));
        return 0;
    }
    want = host;
    expect = host + TOTAL_BYTES;
    got = host + TOTAL_BYTES * 2u;
    PatternFill(want);
    AddOneFill(expect);

    r = VkMakeImage(1, 1, VK_IMAGE_TILING_LINEAR,
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &img,
                    &mem, &h, &step);
    if (r != VK_SUCCESS) {
        FailVk(step != NULL ? step : "vkCreateImage", "image2d (exported)", "64x64 R8G8B8A8_UNORM linear", r);
        goto done;
    }
    memset(&layout, 0, sizeof layout);
    p_vkGetImageSubresourceLayout(g_vkDev, img, &sub, &layout);
    printf("   linear 64x64 R8G8B8A8_UNORM: offset %llu row pitch %llu size %llu\n",
           (unsigned long long)layout.offset, (unsigned long long)layout.rowPitch, (unsigned long long)layout.size);
    if (layout.rowPitch < ROW_PITCH) {
        printf("   FAIL step=vkGetImageSubresourceLayout object=image2d (exported) param=rowPitch >= %u err=0 "
               "(got %llu)\n",
               (unsigned)ROW_PITCH, (unsigned long long)layout.rowPitch);
        goto done;
    }

    r = p_vkMapMemory(g_vkDev, mem, 0, VK_WHOLE_SIZE, 0, &map);
    if (r != VK_SUCCESS) {
        FailVk("vkMapMemory", "image2d (exported)", "offset=0 size=WHOLE", r);
        goto done;
    }
    /* 按行拷：每行前 256 字节是像素，行尾是建侧的对齐填充，不进比对 */
    for (y = 0; y < IMG_H; y++) {
        memcpy((unsigned char *)map + layout.offset + (size_t)y * (size_t)layout.rowPitch, want + (size_t)y * ROW_PITCH,
               ROW_PITCH);
    }
    memset(&flush, 0, sizeof flush);
    flush.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
    flush.memory = mem;
    flush.offset = 0;
    flush.size = VK_WHOLE_SIZE;
    r = p_vkFlushMappedMemoryRanges(g_vkDev, 1, &flush);
    p_vkUnmapMemory(g_vkDev, mem);
    map = NULL;
    if (r != VK_SUCCESS) {
        FailVk("vkFlushMappedMemoryRanges", "image2d (exported)", "offset=0 size=WHOLE", r);
        goto done;
    }
    printf("   image2d 64x64 pattern written on the Vulkan side\n");
    printf("   NT handle 0x%llx for the image\n", (unsigned long long)(uintptr_t)h);

    HandleProps(props, h);
    memset(&fmt, 0, sizeof fmt);
    fmt.image_channel_order = CL_RGBA;
    fmt.image_channel_data_type = CL_UNORM_INT8;
    memset(&desc, 0, sizeof desc);
    desc.image_type = CL_MEM_OBJECT_IMAGE2D;
    desc.image_width = IMG_W;
    desc.image_height = IMG_H;
    desc.image_row_pitch = 0;
    desc.image_slice_pitch = 0;
    desc.num_mip_levels = 0;
    desc.num_samples = 0;
    climg = api->CreateImageWithProperties(ctx, props, CL_MEM_READ_WRITE, &fmt, &desc, NULL, &err);
    if (climg == NULL || err != CL_SUCCESS) {
        FailStep("clCreateImageWithProperties", "image2d (imported)",
                 "R8G8B8A8_UNORM 64x64 row pitch 0 given", err);
        goto done;
    }
    printf("   image2d from the NT handle %p\n", (void *)climg);

    kernel = api->CreateKernel(program, "writeimg", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:writeimg", "name=writeimg", err);
        goto done;
    }
    global[0] = IMG_W;
    global[1] = IMG_H;
    err = api->SetKernelArg(kernel, 0, sizeof climg, &climg);
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->EnqueueReadImage(queue, climg, CL_TRUE, origin, region, 0, 0, got, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("kernel:writeimg", "image2d (imported)", "write pattern + 1 then clEnqueueReadImage", err);
        goto done;
    }
    printf("   writeimg: %ux%u texels on the device\n", (unsigned)IMG_W, (unsigned)IMG_H);
    if (!CompareBytes(got, expect, "OpenCL readback")) {
        printf("   FAIL step=compare object=OpenCL readback param=64x64 R8G8B8A8_UNORM err=0 (content mismatch)\n");
        goto done;
    }

    r = p_vkMapMemory(g_vkDev, mem, 0, VK_WHOLE_SIZE, 0, &map);
    if (r != VK_SUCCESS) {
        FailVk("vkMapMemory", "image2d (exported)", "readback after the CL kernel", r);
        goto done;
    }
    if (!CompareRows((const unsigned char *)map + layout.offset, (size_t)layout.rowPitch, expect, IMG_W, IMG_H,
                     "Vulkan readback")) {
        printf("   FAIL step=compare object=Vulkan readback param=64x64 R8G8B8A8_UNORM linear err=0 (content "
               "mismatch)\n");
        goto done;
    }
    printf("   case b: both sides read the same 64x64 texels (pattern + 1)\n");
    ok = 1;

done:
    if (map != NULL) {
        p_vkUnmapMemory(g_vkDev, mem);
    }
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (climg != NULL) {
        api->ReleaseMemObject(climg);
    }
    if (h != NULL) {
        CloseHandle(h);
    }
    if (img != VK_NULL_HANDLE) {
        p_vkDestroyImage(g_vkDev, img, NULL);
    }
    if (mem != VK_NULL_HANDLE) {
        p_vkFreeMemory(g_vkDev, mem, NULL);
    }
    free(host);
    return ok;
}

/* ---- 例 c、d：多 mip 与多层的二维图像（期望导入被拒） ------------------------------------------- */
/* 同一套导出，但 OpenCL 一侧按形状拒：cl_image_desc 的 num_mip_levels 与 image_array_size 只对 GL 与
 * D3D11 的子资源导入有意义，rusticl 的图像对象按单级单层建（src/gallium/frontends/rusticl/core/memory.rs
 * 的导入判定：num_mip_levels > 1 与 image_array_size > 1 都拒）。回 CL_INVALID_* 之一即算这一例过：
 * 驱动这一层已能按描述块还原这种分配（pan_resource_ext_mem_win32.h 的还原计划收多级 mip 与多层），
 * 等 OpenCL 侧放开子资源导入即通。Vulkan 一侧建不出这种形状时这一例记 SKIP 并写原因，不影响整项。 */
static int
VkCaseShapeRejected(const API *api, cl_context ctx, uint32_t mipLevels, uint32_t arrayLayers, const char *what)
{
    cl_mem_properties props[6];
    cl_image_format fmt;
    cl_image_desc desc;
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    const char *step = NULL;
    HANDLE h = NULL;
    cl_mem climg;
    cl_int err = CL_SUCCESS;
    VkResult r;
    int ok = 0;

    r = VkMakeImage(mipLevels, arrayLayers, VK_IMAGE_TILING_LINEAR,
                    VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, &img,
                    &mem, &h, &step);
    if (r != VK_SUCCESS) {
        printf("   case %s: SKIP (the Vulkan side could not create it: step=%s result=%d (%s); this example does "
               "not count against the item)\n",
               what, step != NULL ? step : "vkCreateImage", (int)r, VkResultName(r));
        goto done;
    }
    printf("   case %s: exported 64x64 with mipLevels=%u arrayLayers=%u\n", what, (unsigned)mipLevels,
           (unsigned)arrayLayers);

    HandleProps(props, h);
    memset(&fmt, 0, sizeof fmt);
    fmt.image_channel_order = CL_RGBA;
    fmt.image_channel_data_type = CL_UNORM_INT8;
    memset(&desc, 0, sizeof desc);
    desc.image_type = CL_MEM_OBJECT_IMAGE2D;
    desc.image_width = IMG_W;
    desc.image_height = IMG_H;
    desc.image_array_size = arrayLayers;
    desc.image_row_pitch = 0;
    desc.image_slice_pitch = 0;
    desc.num_mip_levels = mipLevels;
    desc.num_samples = 0;
    climg = api->CreateImageWithProperties(ctx, props, CL_MEM_READ_WRITE, &fmt, &desc, NULL, &err);
    if (climg != NULL || err == CL_SUCCESS) {
        if (climg != NULL) {
            api->ReleaseMemObject(climg);
        }
        printf("   FAIL step=clCreateImageWithProperties object=image2d (imported) param=%s err=0 (the import was "
               "accepted; a subresource shape must be refused)\n",
               what);
        goto done;
    }
    if (!IsShapeErr(err)) {
        FailStep("clCreateImageWithProperties", "image2d (imported)", what, err);
        goto done;
    }
    printf("   case %s: OpenCL refused the import with %d (%s); the reason is the shape (mip levels and array "
           "layers), not the allocation\n",
           what, (int)err, ClErrorName(err));
    ok = 1;

done:
    if (h != NULL) {
        CloseHandle(h);
    }
    if (img != VK_NULL_HANDLE) {
        p_vkDestroyImage(g_vkDev, img, NULL);
    }
    if (mem != VK_NULL_HANDLE) {
        p_vkFreeMemory(g_vkDev, mem, NULL);
    }
    return ok;
}

/* ---- 例 c2（可选）：最优布局的二维图像 ----------------------------------------------------------- */
/* Vulkan 按驱动自选布局建一张着色器可读写的可导出图像；OpenCL 导入成功后写一遍再读回比对，比对通过
 * 即算这一例过。不做 Vulkan 侧的内容比对：最优布局要排版面拷贝才读得出来，不是这套测试的范围。
 * Vulkan 一侧建不出（格式不支持导出、修饰符不在可共享布局表里）时这一例记 SKIP 并写原因。 */
static int
VkCaseOptimalImage(const API *api, cl_context ctx, cl_command_queue queue, cl_program program)
{
    const char *step = NULL;
    VkImage img = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    cl_mem_properties props[6];
    cl_image_format fmt;
    cl_image_desc desc;
    HANDLE h = NULL;
    unsigned char *host = NULL;
    unsigned char *expect;
    unsigned char *got;
    cl_mem climg = NULL;
    cl_kernel kernel = NULL;
    size_t origin[3] = {0, 0, 0};
    size_t region[3] = {IMG_W, IMG_H, 1};
    size_t global[2];
    cl_int err = CL_SUCCESS;
    VkResult r;
    int ok = 0;

    r = VkMakeImage(1, 1, VK_IMAGE_TILING_OPTIMAL,
                    VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                        VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                    &img, &mem, &h, &step);
    if (r != VK_SUCCESS) {
        printf("   case c2: SKIP (the Vulkan side could not export an optimal-tiling image: step=%s result=%d (%s); "
               "this example does not count against the item)\n",
               step != NULL ? step : "vkCreateImage", (int)r, VkResultName(r));
        goto done;
    }
    printf("   case c2: exported 64x64 optimal tiling (storage and sampled usage)\n");

    host = (unsigned char *)malloc(TOTAL_BYTES * 2u);
    if (host == NULL) {
        printf("   FAIL step=malloc object=host buffers param=%llu bytes err=0 (out of host memory)\n",
               (unsigned long long)(TOTAL_BYTES * 2u));
        goto done;
    }
    expect = host;
    got = host + TOTAL_BYTES;
    AddOneFill(expect);

    HandleProps(props, h);
    memset(&fmt, 0, sizeof fmt);
    fmt.image_channel_order = CL_RGBA;
    fmt.image_channel_data_type = CL_UNORM_INT8;
    memset(&desc, 0, sizeof desc);
    desc.image_type = CL_MEM_OBJECT_IMAGE2D;
    desc.image_width = IMG_W;
    desc.image_height = IMG_H;
    desc.image_row_pitch = 0;
    desc.image_slice_pitch = 0;
    desc.num_mip_levels = 0;
    desc.num_samples = 0;
    climg = api->CreateImageWithProperties(ctx, props, CL_MEM_READ_WRITE, &fmt, &desc, NULL, &err);
    if (climg == NULL || err != CL_SUCCESS) {
        FailStep("clCreateImageWithProperties", "image2d (imported, optimal tiling)",
                 "R8G8B8A8_UNORM 64x64 row pitch 0 given", err);
        goto done;
    }
    printf("   image2d from the NT handle %p (optimal tiling)\n", (void *)climg);

    kernel = api->CreateKernel(program, "writeimg", &err);
    if (kernel == NULL || err != CL_SUCCESS) {
        FailStep("clCreateKernel", "kernel:writeimg", "name=writeimg", err);
        goto done;
    }
    global[0] = IMG_W;
    global[1] = IMG_H;
    err = api->SetKernelArg(kernel, 0, sizeof climg, &climg);
    if (err == CL_SUCCESS) {
        err = api->EnqueueNDRangeKernel(queue, kernel, 2, NULL, global, NULL, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->EnqueueReadImage(queue, climg, CL_TRUE, origin, region, 0, 0, got, 0, NULL, NULL);
    }
    if (err == CL_SUCCESS) {
        err = api->Finish(queue);
    }
    if (err != CL_SUCCESS) {
        FailStep("kernel:writeimg", "image2d (imported, optimal tiling)",
                 "write pattern + 1 then clEnqueueReadImage", err);
        goto done;
    }
    if (!CompareBytes(got, expect, "OpenCL readback")) {
        printf("   FAIL step=compare object=OpenCL readback param=64x64 R8G8B8A8_UNORM optimal err=0 (content "
               "mismatch)\n");
        goto done;
    }
    printf("   case c2: the CL write and readback match on the optimal-tiling image\n");
    ok = 1;

done:
    if (kernel != NULL) {
        api->ReleaseKernel(kernel);
    }
    if (climg != NULL) {
        api->ReleaseMemObject(climg);
    }
    if (h != NULL) {
        CloseHandle(h);
    }
    if (img != VK_NULL_HANDLE) {
        p_vkDestroyImage(g_vkDev, img, NULL);
    }
    if (mem != VK_NULL_HANDLE) {
        p_vkFreeMemory(g_vkDev, mem, NULL);
    }
    free(host);
    return ok;
}

/* ---- 两项测试 ---------------------------------------------------------------------------------- */
/* vkexport：Vulkan 一侧导出、OpenCL 一侧导入，五例（四例必备、一例可选）。任何一例失败返回
 * TEST_FAIL；整项跑不了时返回 TEST_SKIP 并把原因写进 g_skipWhy。 */
int
RunVkExport(const API *api, cl_context ctx, cl_command_queue queue)
{
    const char *src = g_vkSource;
    cl_program program = NULL;
    cl_int err = CL_SUCCESS;
    char log[2048];
    int ok = 1;

    if (!HasExtension(g_devExt, "cl_khr_external_memory") || !HasExtension(g_devExt, "cl_khr_external_memory_win32")) {
        g_skipWhy = "the device does not report cl_khr_external_memory and cl_khr_external_memory_win32";
        return TEST_SKIP;
    }
    if (api->CreateBufferWithProperties == NULL || api->CreateImageWithProperties == NULL) {
        g_skipWhy = "clCreateBufferWithProperties or clCreateImageWithProperties is not resolvable";
        return TEST_SKIP;
    }
    if (!g_clLuidOk) {
        g_skipWhy = "the device does not report a valid CL_DEVICE_LUID_KHR, so no Vulkan device can be paired with it";
        return TEST_SKIP;
    }
    if (!VkPeerOpen(1)) {
        return TEST_SKIP;
    }

    /* 内核只建一次，四例共用（addone 与 writeimg 同一个程序） */
    program = api->CreateProgramWithSource(ctx, 1, &src, NULL, &err);
    if (program == NULL || err != CL_SUCCESS) {
        FailStep("clCreateProgramWithSource", "program", "count=1 source=embedded", err);
        VkPeerClose();
        return TEST_FAIL;
    }
    err = api->BuildProgram(program, 1, &g_device, "", NULL, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clBuildProgram", "program:vkexport", "kernels=addone,writeimg", err);
        log[0] = '\0';
        if (api->GetProgramBuildInfo(program, g_device, CL_PROGRAM_BUILD_LOG, sizeof log, log, NULL) == CL_SUCCESS) {
            log[sizeof log - 1] = '\0';
            printf("   build log: %s\n", log);
        }
        api->ReleaseProgram(program);
        VkPeerClose();
        return TEST_FAIL;
    }

    printf("   case a: 16384-byte buffer imported as a CL buffer, addone on both sides read back\n");
    if (!VkCaseBuffer(api, ctx, queue, program)) {
        ok = 0;
    }
    printf("   case b: linear 2D image 64x64 R8G8B8A8_UNORM imported as a CL image2d, both sides read back\n");
    if (!VkCaseLinearImage(api, ctx, queue, program)) {
        ok = 0;
    }
    printf("   case c: 2D image with 2 mip levels, the import must be refused for the shape\n");
    if (!VkCaseShapeRejected(api, ctx, 2, 1, "c (mipLevels=2)")) {
        ok = 0;
    }
    printf("   case d: 2D image with 2 array layers, the import must be refused for the shape\n");
    if (!VkCaseShapeRejected(api, ctx, 1, 2, "d (arrayLayers=2)")) {
        ok = 0;
    }
    printf("   case c2: optimal-tiling 2D image, the CL write and readback must match\n");
    if (!VkCaseOptimalImage(api, ctx, queue, program)) {
        ok = 0;
    }

    api->ReleaseProgram(program);
    VkPeerClose();
    return ok ? TEST_PASS : TEST_FAIL;
}

/* vkuuid：CL_DRIVER_UUID_KHR 与同一块适配器上 Vulkan 设备的 driverUUID 逐字节相同。两侧的取值原样
 * 打印（32 位小写十六进制，判据按 ^\s+driver uuid: (opencl|vulkan) = [0-9a-f]{32}$ 取）。 */
int
RunVkUuid(const API *api)
{
    unsigned char clUuid[CL_UUID_SIZE_KHR];
    unsigned char zero[CL_UUID_SIZE_KHR];
    char clStr[33];
    char vkStr[33];
    cl_int err;
    int any = 0;
    size_t i;

    if (!HasExtension(g_devExt, "cl_khr_device_uuid")) {
        g_skipWhy = "the device does not report cl_khr_device_uuid";
        return TEST_SKIP;
    }
    memset(clUuid, 0, sizeof clUuid);
    err = api->GetDeviceInfo(g_device, CL_DRIVER_UUID_KHR, sizeof clUuid, clUuid, NULL);
    if (err != CL_SUCCESS) {
        FailStep("clGetDeviceInfo", "device", "CL_DRIVER_UUID_KHR", err);
        return TEST_FAIL;
    }
    for (i = 0; i < sizeof clUuid; i++) {
        any = any || (clUuid[i] != 0);
    }
    if (!any) {
        printf("   FAIL step=clGetDeviceInfo object=device param=CL_DRIVER_UUID_KHR err=0 (the device reports "
               "cl_khr_device_uuid but an all-zero driver UUID)\n");
        return TEST_FAIL;
    }
    if (!g_clLuidOk) {
        g_skipWhy = "the device does not report a valid CL_DEVICE_LUID_KHR, so no Vulkan device can be paired with it";
        return TEST_SKIP;
    }
    if (!VkPeerOpen(0)) {
        return TEST_SKIP;
    }
    memset(zero, 0, sizeof zero);
    if (memcmp(g_vkDriverUuid, zero, sizeof zero) == 0) {
        snprintf(g_skipBuf, sizeof g_skipBuf, "the Vulkan device \"%s\" does not report a driverUUID", g_vkName);
        g_skipWhy = g_skipBuf;
        VkPeerClose();
        return TEST_SKIP;
    }

    UuidStr(clUuid, clStr, sizeof clStr);
    UuidStr(g_vkDriverUuid, vkStr, sizeof vkStr);
    printf("   driver uuid: opencl = %s\n", clStr);
    printf("   driver uuid: vulkan = %s\n", vkStr);
    printf("   the string is PACKAGE_VERSION and MESA_GIT_SHA1 joined and hashed, first 16 bytes; both sides use "
           "one implementation (src/panfrost/lib/pan_driver_uuid.h)\n");

    if (memcmp(clUuid, g_vkDriverUuid, sizeof clUuid) != 0) {
        printf("   FAIL step=compare object=driver UUID param=opencl=%s vulkan=%s err=0 (the two sides differ)\n", clStr,
               vkStr);
        VkPeerClose();
        return TEST_FAIL;
    }
    VkPeerClose();
    return TEST_PASS;
}
