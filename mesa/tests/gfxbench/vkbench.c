/*
 * gpu-win/mesa/tests/gfxbench/vkbench.c：Vulkan 的五个离屏图形性能场景
 * （fill、tex、alu、geom、draws）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 场景的工作量、校准、读回期望与输出行都在 bench_common.h，这里只写 Vulkan 的设备、
 * 管线与提交方式。渲染目标 1920×1080 R8G8B8A8_UNORM，离屏、只有颜色附件；着色器取自
 * gfxbench\ 下的 *_spv.h（glsl\ 下的 GLSL 经 glslc 生成）。程序不建窗口、不建交换链、
 * 不显示任何画面，屏幕上不绘制任何内容，因此也没有闪烁画面的问题。
 *
 * 各场景的提交方式：
 *   fill   盖满渲染目标的三角形（full.vert 按顶点序号给出三个角），片元着色器输出
 *          (0.25, 0.5, 0.75, 0.5)；颜色混合 SrcAlpha/OneMinusSrcAlpha，透明度混合
 *          One/OneMinusSrcAlpha；渲染通道 loadOp 清成 (0,0,0,0) 后叠 K 次绘制。
 *   tex    同一个三角形，tex.frag 采样四次；纹理按 bench_texel 填成 1024×1024，
 *          经暂存缓冲拷入，采样器双线性、REPEAT、只取第 0 级。
 *   alu    同一个三角形，alu.frag 的 a、b 经 16 字节推送常量传入（1、0），循环 256 次。
 *   geom   geom.vert 按顶点序号算格子位置，1,048,576 个三角形一次绘制，green.frag。
 *   draws  20,000 次绘制，quad.vert 把方块四角的像素坐标换算到裁剪空间，颜色用
 *          16 字节推送常量每次传入（bench_draw_color_f）。
 *
 * 视口按 Vulkan 的 y 轴向下（viewport 的 y 为 0、高为正），像素坐标与 Direct3D 相同，
 * 程序自己不翻转。
 *
 * 计时：队列族的 timestampValidBits 为 0 或 timestampPeriod 为 0 时整个程序用 CPU
 * 时间，每个场景打一行 NOTE timer=cpu 写明原因，BENCH 行照常输出。可用时每个命令
 * 缓冲首尾各写一个时间戳。读数取中位数，离散度 = (最大 - 最小) ÷ 中位数。CPU 时间
 * 一律从录制第一次绘制前算到栅栏等到；draws 的读数用它（每次绘制换常量的 CPU 开销），
 * 另记 GPU 毫秒。
 *
 * 参数：-s、-T、-r、-h 由 bench_common.h 解析；本程序另有 -d <设备序号>、
 * -t <栅栏超时 ms> 与 --validate。不给 -d 时按驱动名与设备类型选设备，不取第一个：
 * 排除驱动名为 Dozen 的兼容包映射层设备，优先驱动名含 panvk 的设备，其次独立显卡、
 * 集成显卡。选中的设备打一行 BENCH-DEVICE，每个候选设备各打印驱动名与 LUID。
 *
 * --validate：启用 VK_LAYER_KHRONOS_validation，逐条打印 VALIDATION 行，结束打印
 * VALIDATION errors=<n> warnings=<n> perf=<k>；有 error 时退出码 1。层或
 * VK_EXT_debug_utils 不在时退出码 2 并写出缺的是哪一项。
 *
 * 退出码见 bench_common.h：0 全部通过、1 有场景失败、2 建设备失败、6 没有合适的
 * 设备、64 用法错误。
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_NO_PROTOTYPES
#include <windows.h>

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "bench_common.h"
#include "full_vert_spv.h"
#include "geom_vert_spv.h"
#include "quad_vert_spv.h"
#include "const_frag_spv.h"
#include "tex_frag_spv.h"
#include "alu_frag_spv.h"
#include "green_frag_spv.h"
#include "color_frag_spv.h"

/* 本程序输出的 api 字段 */
#define BENCH_API "vk"
#define VALIDATION_LAYER "VK_LAYER_KHRONOS_validation"
/* 栅栏的缺省上限：与 vkgfx 相同。单次提交超过约 2 s 会触发驱动的超时恢复，
   到那时栅栏也等不到，所以这个值只用于把卡住的等待变成一行 FAILED */
#define DEFAULT_TIMEOUT_MS 10000u
/* 上链的实例版本上限：驱动属性（VkPhysicalDeviceDriverProperties）是 1.2 的，
   取设备序号时要用它区分 PanVK、Dozen 与本机显卡的 ICD */
#define INSTANCE_API_VERSION VK_API_VERSION_1_2

/* 一次测量的结果 */
struct sample {
   double gpu_ms;  /* 首尾时间戳之差；timer_gpu 为 0 时无意义 */
   double cpu_ms;  /* 从录制第一次绘制前到栅栏等到 */
};

/* 着色器模块的下标 */
enum {
   SH_FULL = 0, /* full.vert：fill、tex、alu 的盖满三角形 */
   SH_GEOM,     /* geom.vert：按顶点序号算格子 */
   SH_QUAD,     /* quad.vert：draws 的方块 */
   SH_CONST,    /* const.frag：fill */
   SH_TEX,      /* tex.frag */
   SH_ALU,      /* alu.frag */
   SH_GREEN,    /* green.frag：geom */
   SH_COLOR,    /* color.frag：draws */
   SH_COUNT
};

/* 全局对象：失败时 cleanup() 按相反顺序销毁非空句柄 */
static struct {
   HMODULE lib;
   VkInstance inst;
   VkDebugUtilsMessengerEXT messenger;
   VkPhysicalDevice pd;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   char driver_name[VK_MAX_DRIVER_NAME_SIZE];
   VkPhysicalDeviceType dev_type;
   unsigned vendor_id;
   unsigned device_id;
   unsigned luid_high;
   unsigned luid_low;
   int luid_valid;
   VkDevice dev;
   VkQueue queue;
   uint32_t qfam;

   int timer_gpu;              /* GPU 时间戳可用 */
   const char *timer_reason;   /* 不可用时的原因，写进每个场景的 NOTE */
   float ts_period_ns;
   uint64_t ts_mask;

   int have_tex;               /* R8G8B8A8_UNORM 有 SAMPLED_IMAGE|TRANSFER_DST */

   VkBuffer readback;          /* 读回缓冲 BENCH_W×BENCH_H×4 */
   VkDeviceMemory readback_mem;
   void *readback_map;
   int readback_coherent;
   VkBuffer stage;             /* 纹理暂存缓冲 TEX_SIZE×TEX_SIZE×4 */
   VkDeviceMemory stage_mem;
   void *stage_map;
   int stage_coherent;
   VkBuffer vb;                /* draws 的 20,000×4 个顶点 */
   VkDeviceMemory vb_mem;
   void *vb_map;
   int vb_coherent;

   VkImage rt;                 /* 渲染目标 */
   VkDeviceMemory rt_mem;
   VkImageView rt_view;
   VkImage tex;                /* tex 场景的纹理 */
   VkDeviceMemory tex_mem;
   VkImageView tex_view;

   VkShaderModule sh[SH_COUNT];
   VkDescriptorSetLayout dsl;
   VkSampler sampler;
   VkPipelineLayout layout_none; /* 无集合、无推送常量：fill、geom */
   VkPipelineLayout layout_push; /* 16 字节推送常量（片元）：alu、draws */
   VkPipelineLayout layout_tex;  /* set 0 的组合图像采样器：tex */
   VkRenderPass rp;
   VkFramebuffer fb;
   VkPipeline pipe[BENCH_SCENE_COUNT];
   VkDescriptorPool dpool;
   VkDescriptorSet dset;
   VkCommandPool cpool;
   VkCommandBuffer cmd;
   VkQueryPool qpool;
   VkFence fence;
   uint64_t timeout_ns;
   int pass;
   int fail;
} g;

/* ------------------------------------------------------------------------------------------------------------------
 * Vulkan 函数指针（经加载器取，不链 vulkan-1.lib）
 * ------------------------------------------------------------------------------------------------------------------ */
#define GLOBAL_FUNCS(X)                                                                                            \
   X(vkEnumerateInstanceVersion) X(vkEnumerateInstanceLayerProperties)                                             \
   X(vkEnumerateInstanceExtensionProperties) X(vkCreateInstance)

#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceQueueFamilyProperties)                                   \
   X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceFormatProperties) X(vkCreateDevice)                 \
   X(vkGetDeviceProcAddr)

#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle)                                                      \
   X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory)       \
   X(vkBindBufferMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkFlushMappedMemoryRanges)                              \
   X(vkInvalidateMappedMemoryRanges) X(vkCreateImage) X(vkDestroyImage) X(vkGetImageMemoryRequirements)            \
   X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateShaderModule) X(vkDestroyShaderModule)\
   X(vkCreateSampler) X(vkDestroySampler) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout)          \
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline)         \
   X(vkCreateRenderPass) X(vkDestroyRenderPass) X(vkCreateFramebuffer) X(vkDestroyFramebuffer)                     \
   X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
   X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer)              \
   X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                   \
   X(vkCmdBindVertexBuffers) X(vkCmdPushConstants) X(vkCmdSetViewport) X(vkCmdSetScissor) X(vkCmdDraw)             \
   X(vkCmdBeginRenderPass) X(vkCmdEndRenderPass) X(vkCmdPipelineBarrier) X(vkCmdCopyBufferToImage)                 \
   X(vkCmdCopyImageToBuffer) X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdResetQueryPool)                     \
   X(vkCmdWriteTimestamp) X(vkGetQueryPoolResults) X(vkCreateFence) X(vkDestroyFence) X(vkResetFences)             \
   X(vkWaitForFences) X(vkQueueSubmit)

#define DECLARE_PFN(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN
/* 只在 --validate 时取：VK_EXT_debug_utils 是实例扩展 */
static PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;
static PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;

static void cleanup(void);

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
      R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_EVENT_SET) R(VK_EVENT_RESET) R(VK_INCOMPLETE)
      R(VK_ERROR_OUT_OF_HOST_MEMORY) R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED)
      R(VK_ERROR_DEVICE_LOST) R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_LAYER_NOT_PRESENT)
      R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT) R(VK_ERROR_INCOMPATIBLE_DRIVER)
      R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_FORMAT_NOT_SUPPORTED) R(VK_ERROR_FRAGMENTED_POOL) R(VK_ERROR_UNKNOWN)
      R(VK_ERROR_OUT_OF_POOL_MEMORY) R(VK_ERROR_INVALID_EXTERNAL_HANDLE) R(VK_ERROR_FRAGMENTATION)
      R(VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS) R(VK_PIPELINE_COMPILE_REQUIRED) R(VK_ERROR_INVALID_SHADER_NV)
#undef R
      default: return "VK_RESULT_?";
   }
}

/* 建设备阶段的失败：写出调用名与返回值，清理后按退出码 2 结束 */
static void
fail_vk(const char *call, VkResult r)
{
   printf("ERROR api=" BENCH_API " call=%s result=%s (%d)\n", call, vk_result_str(r), (int)r);
   fflush(stdout);
   cleanup();
   exit(BENCH_EXIT_SETUP);
}

static void
fail_other(const char *msg)
{
   printf("ERROR api=" BENCH_API " %s\n", msg);
   fflush(stdout);
   cleanup();
   exit(BENCH_EXIT_SETUP);
}

#define VK_TRY(call)                                                                                               \
   do {                                                                                                            \
      const VkResult r_ = (call);                                                                                  \
      if (r_ != VK_SUCCESS)                                                                                        \
         fail_vk(#call, r_);                                                                                       \
   } while (0)

/* ------------------------------------------------------------------------------------------------------------------
 * --validate：层与 messenger
 * ------------------------------------------------------------------------------------------------------------------ */
static int g_validate;
static unsigned g_val_errors;
static unsigned g_val_warnings;
static unsigned g_val_perf;

/* 逐条打印 VALIDATION 行并按 severity 计数。PERF 类型单独计：它不是规范违例 */
static VKAPI_ATTR VkBool32 VKAPI_CALL
debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT sev, VkDebugUtilsMessageTypeFlagsEXT types,
         const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
   const int perf = (types & VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT) != 0;
   const char *s = perf ? "PERF"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT   ? "ERROR"
                   : sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT ? "WARNING"
                                                                            : "INFO";

   (void)user;
   g_val_errors += sev >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
   g_val_warnings += sev == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
   g_val_perf += (unsigned)perf;
   printf("\nVALIDATION %s %s: %.200s\n", s, data != NULL && data->pMessageIdName != NULL ? data->pMessageIdName : "-",
          data != NULL && data->pMessage != NULL ? data->pMessage : "");
   fflush(stdout);
   return VK_FALSE;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 时间与资源辅助
 * ------------------------------------------------------------------------------------------------------------------ */
static double
now_ms(void)
{
   static LARGE_INTEGER freq;
   LARGE_INTEGER c;

   if (freq.QuadPart == 0)
      QueryPerformanceFrequency(&freq);
   QueryPerformanceCounter(&c);
   return (double)c.QuadPart * 1000.0 / (double)freq.QuadPart;
}

/* 子串匹配，不区分大小写：驱动名的写法随厂商而定（Mesa 写 "panvk"） */
static int
contains_ci(const char *hay, const char *needle)
{
   const size_t n = strlen(needle);
   size_t i;

   if (n == 0)
      return 1;
   for (; *hay != '\0'; hay++) {
      for (i = 0; i < n; i++) {
         if (hay[i] == '\0')
            return 0;
         if (tolower((unsigned char)hay[i]) != tolower((unsigned char)needle[i]))
            break;
      }
      if (i == n)
         return 1;
   }
   return 0;
}

/* 同时满足 must 的内存类型里，优先再满足 want；找不到退到只要 must；都没有返回 UINT32_MAX */
static uint32_t
find_memtype(const VkMemoryRequirements *req, VkMemoryPropertyFlags must, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   int pass;

   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   for (pass = 0; pass < 2; pass++) {
      const VkMemoryPropertyFlags need = pass == 0 ? (must | want) : must;
      uint32_t t;

      for (t = 0; t < mp.memoryTypeCount; t++)
         if ((req->memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & need) == need)
            return t;
   }
   return UINT32_MAX;
}

/* host-visible 缓冲：优先 HOST_COHERENT，非 coherent 由调用方 flush/invalidate */
static void
make_buffer(VkDeviceSize bytes, VkBufferUsageFlags usage, VkBuffer *buf, VkDeviceMemory *mem, void **map,
            int *coherent)
{
   VkBufferCreateInfo bci;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo mai;
   VkPhysicalDeviceMemoryProperties mp;
   uint32_t t;

   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = bytes;
   bci.usage = usage;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   VK_TRY(vkCreateBuffer(g.dev, &bci, NULL, buf));
   vkGetBufferMemoryRequirements(g.dev, *buf, &req);
   t = find_memtype(&req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (t == UINT32_MAX)
      fail_other("no HOST_VISIBLE memory type for the host buffers");
   vkGetPhysicalDeviceMemoryProperties(g.pd, &mp);
   *coherent = (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, mem));
   VK_TRY(vkBindBufferMemory(g.dev, *buf, *mem, 0));
   VK_TRY(vkMapMemory(g.dev, *mem, 0, VK_WHOLE_SIZE, 0, map));
}

/* device-local 优先的图像，附带头一个 view */
static void
make_image(VkFormat fmt, uint32_t w, uint32_t h, VkImageUsageFlags usage, VkImage *img, VkDeviceMemory *mem,
           VkImageView *view)
{
   VkImageCreateInfo ici;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo mai;
   VkImageViewCreateInfo vci;
   uint32_t t;

   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   ici.imageType = VK_IMAGE_TYPE_2D;
   ici.format = fmt;
   ici.extent.width = w;
   ici.extent.height = h;
   ici.extent.depth = 1;
   ici.mipLevels = 1;
   ici.arrayLayers = 1;
   ici.samples = VK_SAMPLE_COUNT_1_BIT;
   ici.tiling = VK_IMAGE_TILING_OPTIMAL;
   ici.usage = usage;
   ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   VK_TRY(vkCreateImage(g.dev, &ici, NULL, img));
   vkGetImageMemoryRequirements(g.dev, *img, &req);
   t = find_memtype(&req, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (t == UINT32_MAX)
      fail_other("no memory type for the images");
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = t;
   VK_TRY(vkAllocateMemory(g.dev, &mai, NULL, mem));
   VK_TRY(vkBindImageMemory(g.dev, *img, *mem, 0));
   memset(&vci, 0, sizeof(vci));
   vci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   vci.image = *img;
   vci.viewType = VK_IMAGE_VIEW_TYPE_2D;
   vci.format = fmt;
   vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   vci.subresourceRange.levelCount = 1;
   vci.subresourceRange.layerCount = 1;
   VK_TRY(vkCreateImageView(g.dev, &vci, NULL, view));
}

static void
flush_buffer(VkDeviceMemory mem, int coherent)
{
   VkMappedMemoryRange mr;

   if (coherent)
      return;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = mem;
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkFlushMappedMemoryRanges(g.dev, 1, &mr));
}

static void
invalidate_buffer(VkDeviceMemory mem, int coherent)
{
   VkMappedMemoryRange mr;

   if (coherent)
      return;
   memset(&mr, 0, sizeof(mr));
   mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
   mr.memory = mem;
   mr.offset = 0;
   mr.size = VK_WHOLE_SIZE;
   VK_TRY(vkInvalidateMappedMemoryRanges(g.dev, 1, &mr));
}

static void
memory_barrier(VkCommandBuffer cmd, VkPipelineStageFlags src_stage, VkAccessFlags src_access,
               VkPipelineStageFlags dst_stage, VkAccessFlags dst_access)
{
   VkMemoryBarrier mb;

   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = src_access;
   mb.dstAccessMask = dst_access;
   vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 1, &mb, 0, NULL, 0, NULL);
}

static void
image_barrier(VkCommandBuffer cmd, VkImage img, VkAccessFlags src_acc, VkAccessFlags dst_acc,
              VkImageLayout old_layout, VkImageLayout new_layout, VkPipelineStageFlags src_stage,
              VkPipelineStageFlags dst_stage)
{
   VkImageMemoryBarrier b;

   memset(&b, 0, sizeof(b));
   b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
   b.srcAccessMask = src_acc;
   b.dstAccessMask = dst_acc;
   b.oldLayout = old_layout;
   b.newLayout = new_layout;
   b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
   b.image = img;
   b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   b.subresourceRange.levelCount = 1;
   b.subresourceRange.layerCount = 1;
   vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, NULL, 0, NULL, 1, &b);
}

static void
cleanup(void)
{
   if (g.dev != VK_NULL_HANDLE) {
      if (vkDeviceWaitIdle != NULL)
         (void)vkDeviceWaitIdle(g.dev); /* DEVICE_LOST 时也要能往下销毁（规范允许） */
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.qpool != VK_NULL_HANDLE)
         vkDestroyQueryPool(g.dev, g.qpool, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL); /* 连带释放 command buffer */
      if (g.dpool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool, NULL); /* 连带释放 descriptor set */
      for (int i = (int)BENCH_SCENE_COUNT - 1; i >= 0; i--)
         if (g.pipe[i] != VK_NULL_HANDLE)
            vkDestroyPipeline(g.dev, g.pipe[i], NULL);
      if (g.layout_none != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.layout_none, NULL);
      if (g.layout_push != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.layout_push, NULL);
      if (g.layout_tex != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.layout_tex, NULL);
      if (g.dsl != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl, NULL);
      if (g.sampler != VK_NULL_HANDLE)
         vkDestroySampler(g.dev, g.sampler, NULL);
      if (g.fb != VK_NULL_HANDLE)
         vkDestroyFramebuffer(g.dev, g.fb, NULL);
      if (g.rp != VK_NULL_HANDLE)
         vkDestroyRenderPass(g.dev, g.rp, NULL);
      for (int i = (int)SH_COUNT - 1; i >= 0; i--)
         if (g.sh[i] != VK_NULL_HANDLE)
            vkDestroyShaderModule(g.dev, g.sh[i], NULL);
      if (g.tex_view != VK_NULL_HANDLE)
         vkDestroyImageView(g.dev, g.tex_view, NULL);
      if (g.tex != VK_NULL_HANDLE)
         vkDestroyImage(g.dev, g.tex, NULL);
      if (g.tex_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g.tex_mem, NULL);
      if (g.rt_view != VK_NULL_HANDLE)
         vkDestroyImageView(g.dev, g.rt_view, NULL);
      if (g.rt != VK_NULL_HANDLE)
         vkDestroyImage(g.dev, g.rt, NULL);
      if (g.rt_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g.rt_mem, NULL);
      if (g.readback_map != NULL)
         vkUnmapMemory(g.dev, g.readback_mem);
      if (g.stage_map != NULL)
         vkUnmapMemory(g.dev, g.stage_mem);
      if (g.vb_map != NULL)
         vkUnmapMemory(g.dev, g.vb_mem);
      if (g.readback != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, g.readback, NULL);
      if (g.readback_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g.readback_mem, NULL);
      if (g.stage != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, g.stage, NULL);
      if (g.stage_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g.stage_mem, NULL);
      if (g.vb != VK_NULL_HANDLE)
         vkDestroyBuffer(g.dev, g.vb, NULL);
      if (g.vb_mem != VK_NULL_HANDLE)
         vkFreeMemory(g.dev, g.vb_mem, NULL);
      vkDestroyDevice(g.dev, NULL);
   }
   g.fence = VK_NULL_HANDLE;
   g.qpool = VK_NULL_HANDLE;
   g.cpool = VK_NULL_HANDLE;
   g.dpool = VK_NULL_HANDLE;
   g.dset = VK_NULL_HANDLE;
   g.sampler = VK_NULL_HANDLE;
   g.dsl = VK_NULL_HANDLE;
   g.layout_none = VK_NULL_HANDLE;
   g.layout_push = VK_NULL_HANDLE;
   g.layout_tex = VK_NULL_HANDLE;
   g.rp = VK_NULL_HANDLE;
   g.fb = VK_NULL_HANDLE;
   g.rt = VK_NULL_HANDLE;
   g.rt_mem = VK_NULL_HANDLE;
   g.rt_view = VK_NULL_HANDLE;
   g.tex = VK_NULL_HANDLE;
   g.tex_mem = VK_NULL_HANDLE;
   g.tex_view = VK_NULL_HANDLE;
   g.readback = VK_NULL_HANDLE;
   g.readback_mem = VK_NULL_HANDLE;
   g.readback_map = NULL;
   g.stage = VK_NULL_HANDLE;
   g.stage_mem = VK_NULL_HANDLE;
   g.stage_map = NULL;
   g.vb = VK_NULL_HANDLE;
   g.vb_mem = VK_NULL_HANDLE;
   g.vb_map = NULL;
   memset(g.pipe, 0, sizeof(g.pipe));
   memset(g.sh, 0, sizeof(g.sh));
   g.queue = VK_NULL_HANDLE;
   g.dev = VK_NULL_HANDLE;
   if (g.messenger != VK_NULL_HANDLE && vkDestroyDebugUtilsMessengerEXT != NULL)
      vkDestroyDebugUtilsMessengerEXT(g.inst, g.messenger, NULL);
   g.messenger = VK_NULL_HANDLE;
   if (g.inst != VK_NULL_HANDLE && vkDestroyInstance != NULL)
      vkDestroyInstance(g.inst, NULL);
   g.inst = VK_NULL_HANDLE; /* 再调一次 cleanup 什么也不做 */
}

/* ------------------------------------------------------------------------------------------------------------------
 * 渲染通道、framebuffer、管线
 * ------------------------------------------------------------------------------------------------------------------ */
/* 只有一个颜色附件：loadOp CLEAR 到调用方给的清屏值，finalLayout 转到 TRANSFER_SRC，
   pass 结束就能 vkCmdCopyImageToBuffer。唯一的 external 依赖让 pass 的写对随后的拷贝可见 */
static void
make_render_pass(void)
{
   VkAttachmentDescription att;
   VkAttachmentReference cref;
   VkSubpassDescription sub;
   VkSubpassDependency dep;
   VkRenderPassCreateInfo ci;

   memset(&att, 0, sizeof(att));
   att.format = VK_FORMAT_R8G8B8A8_UNORM;
   att.samples = VK_SAMPLE_COUNT_1_BIT;
   att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
   att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
   att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
   att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
   att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;            /* 每次都清屏，不管上一次的结果 */
   att.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   memset(&cref, 0, sizeof(cref));
   cref.attachment = 0;
   cref.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   memset(&sub, 0, sizeof(sub));
   sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
   sub.colorAttachmentCount = 1;
   sub.pColorAttachments = &cref;
   memset(&dep, 0, sizeof(dep));
   dep.srcSubpass = 0;
   dep.dstSubpass = VK_SUBPASS_EXTERNAL;
   dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
   dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
   dep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
   dep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   memset(&ci, 0, sizeof(ci));
   ci.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
   ci.attachmentCount = 1;
   ci.pAttachments = &att;
   ci.subpassCount = 1;
   ci.pSubpasses = &sub;
   ci.dependencyCount = 1;
   ci.pDependencies = &dep;
   VK_TRY(vkCreateRenderPass(g.dev, &ci, NULL, &g.rp));
}

/* have_vbo=1：顶点输入 location 0 的 vec2（quad.vert，单位是渲染目标像素）。
   blend=1：fill 的两种混合；其余场景不混合。各管线共用 TRIANGLE_* 拓扑、两面都画、
   1 采样、无深度、dynamic viewport/scissor */
static void
make_pipeline(VkPipeline *pipe, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout, int have_vbo,
              VkPrimitiveTopology topo, int blend)
{
   static const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
   VkPipelineShaderStageCreateInfo st[2];
   VkPipelineVertexInputStateCreateInfo vi;
   VkVertexInputBindingDescription bind;
   VkVertexInputAttributeDescription attr;
   VkPipelineInputAssemblyStateCreateInfo ia;
   VkPipelineViewportStateCreateInfo vpst;
   VkPipelineRasterizationStateCreateInfo rs;
   VkPipelineMultisampleStateCreateInfo ms;
   VkPipelineDepthStencilStateCreateInfo ds;
   VkPipelineColorBlendAttachmentState cba;
   VkPipelineColorBlendStateCreateInfo cb;
   VkPipelineDynamicStateCreateInfo dyn;
   VkGraphicsPipelineCreateInfo pci;

   memset(st, 0, sizeof(st));
   st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
   st[0].module = vs;
   st[0].pName = "main";
   st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
   st[1].module = fs;
   st[1].pName = "main";

   memset(&vi, 0, sizeof(vi));
   vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
   if (have_vbo) {
      memset(&bind, 0, sizeof(bind));
      bind.binding = 0;
      bind.stride = 2u * (uint32_t)sizeof(float);
      bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
      memset(&attr, 0, sizeof(attr));
      attr.location = 0;
      attr.binding = 0;
      attr.format = VK_FORMAT_R32G32_SFLOAT;
      attr.offset = 0;
      vi.vertexBindingDescriptionCount = 1;
      vi.pVertexBindingDescriptions = &bind;
      vi.vertexAttributeDescriptionCount = 1;
      vi.pVertexAttributeDescriptions = &attr;
   }

   memset(&ia, 0, sizeof(ia));
   ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
   ia.topology = topo;

   memset(&vpst, 0, sizeof(vpst));
   vpst.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
   vpst.viewportCount = 1;
   vpst.scissorCount = 1;

   memset(&rs, 0, sizeof(rs));
   rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
   rs.polygonMode = VK_POLYGON_MODE_FILL;
   rs.cullMode = VK_CULL_MODE_NONE; /* 场景不判朝向 */
   rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
   rs.lineWidth = 1.0f;

   memset(&ms, 0, sizeof(ms));
   ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
   ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

   memset(&ds, 0, sizeof(ds));
   ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
   ds.depthTestEnable = VK_FALSE;
   ds.depthWriteEnable = VK_FALSE;
   ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;

   memset(&cba, 0, sizeof(cba));
   cba.blendEnable = blend ? VK_TRUE : VK_FALSE;
   cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
   cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   cba.colorBlendOp = VK_BLEND_OP_ADD;
   cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
   cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
   cba.alphaBlendOp = VK_BLEND_OP_ADD;
   cba.colorWriteMask =
      VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
   memset(&cb, 0, sizeof(cb));
   cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
   cb.attachmentCount = 1;
   cb.pAttachments = &cba;

   memset(&dyn, 0, sizeof(dyn));
   dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
   dyn.dynamicStateCount = 2;
   dyn.pDynamicStates = dyn_states;

   memset(&pci, 0, sizeof(pci));
   pci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
   pci.stageCount = 2;
   pci.pStages = st;
   pci.pVertexInputState = &vi;
   pci.pInputAssemblyState = &ia;
   pci.pViewportState = &vpst;
   pci.pRasterizationState = &rs;
   pci.pMultisampleState = &ms;
   pci.pDepthStencilState = &ds;
   pci.pColorBlendState = &cb;
   pci.pDynamicState = &dyn;
   pci.layout = layout;
   pci.renderPass = g.rp;
   pci.subpass = 0;
   pci.basePipelineIndex = -1;
   VK_TRY(vkCreateGraphicsPipelines(g.dev, VK_NULL_HANDLE, 1, &pci, NULL, pipe));
}

/* ------------------------------------------------------------------------------------------------------------------
 * 提交
 * ------------------------------------------------------------------------------------------------------------------ */
static void
set_dynamic_state(VkCommandBuffer cmd)
{
   VkViewport vp;
   VkRect2D sc;

   /* y 轴向下：viewport 的 y 为 0、高为正，像素行 0 是渲染目标的上边 */
   vp.x = 0.0f;
   vp.y = 0.0f;
   vp.width = (float)BENCH_W;
   vp.height = (float)BENCH_H;
   vp.minDepth = 0.0f;
   vp.maxDepth = 1.0f;
   vkCmdSetViewport(cmd, 0, 1, &vp);
   sc.offset.x = 0;
   sc.offset.y = 0;
   sc.extent.width = BENCH_W;
   sc.extent.height = BENCH_H;
   vkCmdSetScissor(cmd, 0, 1, &sc);
}

/* 记录并提交这个场景的一次测量：渲染通道清屏、K 遍绘制（draws 固定 20,000 次），
   首尾各一个时间戳，等到栅栏。*call 在失败时写失败的调用名 */
static VkResult
submit_scene(int scene, unsigned k, struct sample *s, const char **call)
{
   VkCommandBuffer cmd = g.cmd;
   VkCommandBufferBeginInfo bi;
   VkRenderPassBeginInfo rb;
   VkSubmitInfo si;
   VkClearValue clear;
   double c0;
   VkResult r;
   unsigned i;

   s->gpu_ms = 0.0;
   s->cpu_ms = 0.0;
   r = vkResetCommandBuffer(cmd, 0);
   if (r != VK_SUCCESS) {
      *call = "vkResetCommandBuffer";
      return r;
   }
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   r = vkBeginCommandBuffer(cmd, &bi);
   if (r != VK_SUCCESS) {
      *call = "vkBeginCommandBuffer";
      return r;
   }
   if (g.timer_gpu) {
      vkCmdResetQueryPool(cmd, g.qpool, 0, 2);
      vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g.qpool, 0);
   }

   memset(&clear, 0, sizeof(clear));
   memset(&rb, 0, sizeof(rb));
   rb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
   rb.renderPass = g.rp;
   rb.framebuffer = g.fb;
   rb.renderArea.extent.width = BENCH_W;
   rb.renderArea.extent.height = BENCH_H;
   rb.clearValueCount = 1;
   rb.pClearValues = &clear;
   vkCmdBeginRenderPass(cmd, &rb, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipe[scene]);
   set_dynamic_state(cmd);

   switch (scene) {
   case BENCH_SCENE_TEX:
      vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layout_tex, 0, 1, &g.dset, 0, NULL);
      break;
   case BENCH_SCENE_ALU: {
      const float ab[4] = {1.0f, 0.0f, 0.0f, 0.0f};
      vkCmdPushConstants(cmd, g.layout_push, VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)sizeof(ab), ab);
      break;
   }
   case BENCH_SCENE_DRAWS: {
      const VkDeviceSize off = 0;
      vkCmdBindVertexBuffers(cmd, 0, 1, &g.vb, &off);
      break;
   }
   default:
      break;
   }

   /* CPU 时间从第一次绘制之前起算：draws 量的是每次绘制换常量的 CPU 开销，
      录制这段时间的指令也是它的一部分 */
   c0 = now_ms();
   switch (scene) {
   case BENCH_SCENE_GEOM:
      for (i = 0; i < k; i++)
         vkCmdDraw(cmd, (uint32_t)GEOM_TRIS * 3u, 1, 0, 0);
      break;
   case BENCH_SCENE_DRAWS:
      for (i = 0; i < (unsigned)DRAWS_COUNT; i++) {
         float color[4];

         bench_draw_color_f(i, color);
         vkCmdPushConstants(cmd, g.layout_push, VK_SHADER_STAGE_FRAGMENT_BIT, 0, (uint32_t)sizeof(color), color);
         vkCmdDraw(cmd, 4, 1, 4u * i, 0);
      }
      break;
   default: /* fill、tex、alu：同一个盖满渲染目标的三角形 */
      for (i = 0; i < k; i++)
         vkCmdDraw(cmd, 3, 1, 0, 0);
      break;
   }
   vkCmdEndRenderPass(cmd);
   if (g.timer_gpu)
      vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.qpool, 1);

   r = vkEndCommandBuffer(cmd);
   if (r != VK_SUCCESS) {
      *call = "vkEndCommandBuffer";
      return r;
   }
   r = vkResetFences(g.dev, 1, &g.fence);
   if (r != VK_SUCCESS) {
      *call = "vkResetFences";
      return r;
   }
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cmd;
   r = vkQueueSubmit(g.queue, 1, &si, g.fence);
   if (r != VK_SUCCESS) {
      *call = "vkQueueSubmit";
      return r;
   }
   r = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   if (r != VK_SUCCESS) {
      *call = "vkWaitForFences";
      return r;
   }
   s->cpu_ms = now_ms() - c0;
   if (g.timer_gpu) {
      uint64_t ts[2] = {0, 0};

      r = vkGetQueryPoolResults(g.dev, g.qpool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
      if (r != VK_SUCCESS) {
         *call = "vkGetQueryPoolResults";
         return r;
      }
      s->gpu_ms = (double)((ts[1] - ts[0]) & g.ts_mask) * (double)g.ts_period_ns / 1e6;
   }
   return VK_SUCCESS;
}

/* 把渲染目标整图拷到读回缓冲并等到栅栏：渲染通道的 finalLayout 已是 TRANSFER_SRC，
   不需要再转一次布局 */
static VkResult
readback_copy(const char **call)
{
   VkCommandBuffer cmd = g.cmd;
   VkCommandBufferBeginInfo bi;
   VkSubmitInfo si;
   VkBufferImageCopy r;
   VkResult res;

   res = vkResetCommandBuffer(cmd, 0);
   if (res != VK_SUCCESS) {
      *call = "vkResetCommandBuffer";
      return res;
   }
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   res = vkBeginCommandBuffer(cmd, &bi);
   if (res != VK_SUCCESS) {
      *call = "vkBeginCommandBuffer";
      return res;
   }
   memset(&r, 0, sizeof(r));
   r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   r.imageSubresource.layerCount = 1;
   r.imageExtent.width = BENCH_W;
   r.imageExtent.height = BENCH_H;
   r.imageExtent.depth = 1;
   vkCmdCopyImageToBuffer(cmd, g.rt, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g.readback, 1, &r);
   memory_barrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                  VK_ACCESS_HOST_READ_BIT);
   res = vkEndCommandBuffer(cmd);
   if (res != VK_SUCCESS) {
      *call = "vkEndCommandBuffer";
      return res;
   }
   res = vkResetFences(g.dev, 1, &g.fence);
   if (res != VK_SUCCESS) {
      *call = "vkResetFences";
      return res;
   }
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &cmd;
   res = vkQueueSubmit(g.queue, 1, &si, g.fence);
   if (res != VK_SUCCESS) {
      *call = "vkQueueSubmit";
      return res;
   }
   res = vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns);
   if (res != VK_SUCCESS) {
      *call = "vkWaitForFences";
      return res;
   }
   invalidate_buffer(g.readback_mem, g.readback_coherent);
   return VK_SUCCESS;
}

/* 读回一个像素：按行距从映射好的缓冲里取 4 字节 */
struct readback {
   const unsigned char *base;
   uint32_t pitch;
};

static int
readback_pixel(void *ctx, int x, int y, unsigned char out[4])
{
   const struct readback *r = ctx;

   if (x < 0 || x >= BENCH_W || y < 0 || y >= BENCH_H)
      return 1;
   memcpy(out, r->base + (size_t)y * r->pitch + (size_t)x * 4u, 4);
   return 0;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 读数与核对
 * ------------------------------------------------------------------------------------------------------------------ */
/* 场景的读数：单位见 bench_common.h 的场景表。seconds 为一段提交的秒数 */
static double
scene_value(int scene, unsigned k, double seconds)
{
   if (!(seconds > 0.0))
      return 0.0;
   switch (scene) {
   case BENCH_SCENE_FILL:
      return (double)k * BENCH_W * BENCH_H / 1e9 / seconds;
   case BENCH_SCENE_TEX:
      return (double)k * BENCH_W * BENCH_H * 4.0 / 1e9 / seconds;
   case BENCH_SCENE_ALU:
      return (double)k * BENCH_W * BENCH_H * 2048.0 / 1e9 / seconds;
   case BENCH_SCENE_GEOM:
      return (double)k * (double)GEOM_TRIS / 1e6 / seconds;
   default: /* BENCH_SCENE_DRAWS */
      return (double)DRAWS_COUNT / 1e3 / seconds;
   }
}

static const char *
scene_unit(int scene)
{
   switch (scene) {
   case BENCH_SCENE_FILL:
      return "Gpix/s";
   case BENCH_SCENE_TEX:
      return "Gtexel/s";
   case BENCH_SCENE_ALU:
      return "GFLOPS";
   case BENCH_SCENE_GEOM:
      return "Mtri/s";
   default:
      return "kdraws/s";
   }
}

/* FAILED 行的状态串 */
static void
vk_status(char *buf, size_t size, VkResult r)
{
   snprintf(buf, size, "VkResult=%s", vk_result_str(r));
}

/* 跑一个场景：试跑定 K、正式测、读回核对、打结果行。返回 1 = 通过 */
static int
run_scene(int scene, const struct bench_args *a)
{
   const char *name = bench_scene_name(scene);
   struct bench_fail bad;
   struct readback rb;
   double values[BENCH_MAX_REPS];
   double gpu_ms[BENCH_MAX_REPS];
   double cpu_ms[BENCH_MAX_REPS];
   double value = 0.0;
   double spread = 0.0;
   double gpu_med = 0.0;
   double cpu_med = 0.0;
   double dummy = 0.0;
   char status[64];
   const char *call = NULL;
   unsigned k = 1;
   unsigned n;
   unsigned i;
   int rc;
   VkResult r;

   if (scene == BENCH_SCENE_TEX && !g.have_tex) {
      printf("ERROR api=" BENCH_API " scene=tex object=VkFormat value=VK_FORMAT_R8G8B8A8_UNORM"
             " missing=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT\n");
      return 0;
   }
   if (!g.timer_gpu)
      printf("NOTE api=" BENCH_API " scene=%s timer=cpu reason=%s\n", name, g.timer_reason);

   /* 试跑一次定 K：draws 固定 20,000 次绘制，不校准。试跑用的时间只影响 K 的大小 */
   if (scene != BENCH_SCENE_DRAWS) {
      struct sample s;
      double ms;

      r = submit_scene(scene, 1, &s, &call);
      if (r != VK_SUCCESS) {
         vk_status(status, sizeof(status), r);
         bench_print_error(BENCH_API, name, call, status);
         return 0;
      }
      ms = g.timer_gpu ? s.gpu_ms : s.cpu_ms;
      k = bench_calibrate_k(ms, (double)a->target_ms);
      if (k < bench_scene_min_k(scene))
         k = bench_scene_min_k(scene);
      if (k < 1)
         k = 1;
   }

   for (n = 0; n < a->reps; n++) {
      struct sample s;

      r = submit_scene(scene, k, &s, &call);
      if (r != VK_SUCCESS) {
         vk_status(status, sizeof(status), r);
         bench_print_error(BENCH_API, name, call, status);
         return 0;
      }
      gpu_ms[n] = g.timer_gpu ? s.gpu_ms : 0.0;
      cpu_ms[n] = s.cpu_ms;
   }

   /* draws 的读数是 CPU 秒；其余四个用 GPU 秒（没有时间戳时用 CPU 秒） */
   for (i = 0; i < n; i++) {
      const double ms = (scene == BENCH_SCENE_DRAWS || !g.timer_gpu) ? cpu_ms[i] : gpu_ms[i];

      values[i] = scene_value(scene, k, ms / 1000.0);
   }
   bench_median_spread(values, (int)n, &value, &spread);
   bench_median_spread(gpu_ms, (int)n, &gpu_med, &dummy);
   if (!g.timer_gpu)
      gpu_med = 0.0;
   bench_median_spread(cpu_ms, (int)n, &cpu_med, &dummy);

   r = readback_copy(&call);
   if (r != VK_SUCCESS) {
      vk_status(status, sizeof(status), r);
      bench_print_error(BENCH_API, name, call, status);
      return 0;
   }
   rb.base = g.readback_map;
   rb.pitch = (uint32_t)BENCH_W * 4u;
   rc = bench_check(scene, k, readback_pixel, &rb, &bad);
   if (rc == 2) {
      /* 核对表在这个 K 下不成立：按 bench_common.h 的约定按通过处理，写明原因 */
      printf("NOTE api=" BENCH_API " scene=%s check skipped k=%u below table minimum %u\n", name, k,
             bench_scene_min_k(scene));
   }
   if (rc == 1) {
      bench_print_fail(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread, bad.x, bad.y,
                       bad.got, bad.want);
      return 0;
   }
   bench_print_scene(BENCH_API, name, value, scene_unit(scene), gpu_med, cpu_med, k, n, spread);
   return 1;
}

/* ------------------------------------------------------------------------------------------------------------------
 * 选设备
 * ------------------------------------------------------------------------------------------------------------------ */
static const char *
device_type_str(VkPhysicalDeviceType t)
{
   switch (t) {
   case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU:
      return "integrated";
   case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:
      return "discrete";
   case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:
      return "virtual";
   case VK_PHYSICAL_DEVICE_TYPE_CPU:
      return "cpu";
   default:
      return "other";
   }
}

/* 一个候选设备的得分。excluded 置 1 表示这个设备不参选（写出理由后跳过）：
   1. 驱动名含 "Dozen"：微软兼容包的 D3D12 映射层，不是本 GPU 的原生 Vulkan 驱动；
   2. 驱动名含 "panvk" 或设备名含 "Mali"（驱动属性取不到时只靠后者）：板上本项目的驱动；
   3. 其余按设备类型：独立显卡优于集成显卡，集成优于其它 */
static int
device_score(const VkPhysicalDeviceProperties *p, const char *driver, int *excluded)
{
   int score = 0;

   *excluded = 0;
   if (contains_ci(driver, "Dozen")) {
      *excluded = 1;
      return 0;
   }
   if (contains_ci(driver, "panvk"))
      score += 100;
   if (strstr(p->deviceName, "Mali") != NULL)
      score += 50;
   if (p->deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
      score += 2;
   else if (p->deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU)
      score += 1;
   return score;
}

/* 驱动属性（1.2 起是核心）：设备低于 1.2 时 driver 写空串，选设备退回按设备名与类型 */
static void
query_device_info(VkPhysicalDevice pd, VkPhysicalDeviceProperties *p, char *driver, size_t driver_size,
                  VkPhysicalDeviceIDProperties *idp)
{
   VkPhysicalDeviceDriverProperties drv;
   VkPhysicalDeviceProperties2 p2;

   vkGetPhysicalDeviceProperties(pd, p);
   driver[0] = '\0';
   memset(idp, 0, sizeof(*idp));
   memset(&drv, 0, sizeof(drv));
   memset(&p2, 0, sizeof(p2));
   idp->sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
   p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
   p2.pNext = idp;
   if (p->apiVersion >= VK_API_VERSION_1_2) {
      drv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES;
      idp->pNext = &drv;
   }
   vkGetPhysicalDeviceProperties2(pd, &p2);
   if (p->apiVersion >= VK_API_VERSION_1_2)
      snprintf(driver, driver_size, "%.*s", (int)sizeof(drv.driverName), drv.driverName);
}

/* 设备 LUID 的 8 个字节是小端的低 4 字节与高 4 字节，与 DXGI 的 HighPart/LowPart 对应 */
static void
device_luid(const VkPhysicalDeviceIDProperties *idp, unsigned *high, unsigned *low)
{
   *low = (unsigned)idp->deviceLUID[0] | ((unsigned)idp->deviceLUID[1] << 8) |
          ((unsigned)idp->deviceLUID[2] << 16) | ((unsigned)idp->deviceLUID[3] << 24);
   *high = (unsigned)idp->deviceLUID[4] | ((unsigned)idp->deviceLUID[5] << 8) |
           ((unsigned)idp->deviceLUID[6] << 16) | ((unsigned)idp->deviceLUID[7] << 24);
}

/* ------------------------------------------------------------------------------------------------------------------
 * 主程序
 * ------------------------------------------------------------------------------------------------------------------ */
static void
usage(const char *prog)
{
   bench_usage(prog, " [-d <device index>] [-t <fence timeout ms>] [--validate]");
   printf("  -d <index>    pick the physical device by index; without it the device is picked by driver name\n");
   printf("                (panvk first, Dozen mapping-layer devices excluded) and then by device type\n");
   printf("  -t <ms>       fence wait limit for one submission, default %u\n", DEFAULT_TIMEOUT_MS);
   printf("  --validate    enable " VALIDATION_LAYER " and print a VALIDATION errors=... summary line\n");
}

/* bench_common.h 的解析器不认识 --validate 与 -t：先摘出来，剩下的交给它。
   build-tests.ps1 -Validate 给每个 Vulkan 程序加 -t <ms>，vkbench 必须收下 */
static int
split_args(int argc, char **argv, char **kept, int *kept_n, int *validate, unsigned *timeout_ms)
{
   int i;
   int n = 0;

   *validate = 0;
   *timeout_ms = DEFAULT_TIMEOUT_MS;
   kept[n++] = argv[0];
   for (i = 1; i < argc; i++) {
      if (strcmp(argv[i], "--validate") == 0) {
         *validate = 1;
      } else if (strcmp(argv[i], "-t") == 0) {
         const char *v = i + 1 < argc ? argv[i + 1] : NULL;
         unsigned ms;

         if (!bench_parse_uint(v, &ms) || ms < 1 || ms > 600000) {
            fprintf(stderr, "error: option -t has value \"%s\"; want 1..600000 ms\n", v != NULL ? v : "");
            return 1;
         }
         *timeout_ms = ms;
         i++;
      } else {
         kept[n++] = argv[i];
      }
   }
   *kept_n = n;
   return 0;
}

int
main(int argc, char **argv)
{
   struct bench_args a;
   char **kept;
   int kept_n = 0;
   unsigned timeout_ms = DEFAULT_TIMEOUT_MS;
   VkApplicationInfo app;
   VkInstanceCreateInfo ici;
   VkPhysicalDevice pds[16];
   VkPhysicalDeviceIDProperties idp;
   VkPhysicalDeviceProperties props;
   VkQueueFamilyProperties qf[16];
   uint32_t ndev = 0;
   uint32_t api_loader = VK_API_VERSION_1_0;
   uint32_t api_instance;
   uint32_t nq = 16;
   int pick = -1;
   int pick_score = -1;
   const char *pick_reason = "";
   unsigned scene;
   int i;

   if (argc < 1)
      return BENCH_EXIT_USAGE;
   kept = malloc(sizeof(*kept) * (size_t)argc);
   if (kept == NULL) {
      fprintf(stderr, "error: malloc %d pointer(s) failed\n", argc);
      return BENCH_EXIT_SETUP;
   }
   if (split_args(argc, argv, kept, &kept_n, &g_validate, &timeout_ms) != 0) {
      free(kept);
      return BENCH_EXIT_USAGE;
   }
   if (bench_parse_args(kept_n, kept, &a) != 0) {
      free(kept);
      return BENCH_EXIT_USAGE;
   }
   free(kept);
   if (a.help) {
      usage(argv[0]);
      return BENCH_EXIT_OK;
   }
   if (a.warp || a.have_luid || a.adapter != BENCH_UNSET) {
      fprintf(stderr, "error: -a, -luid and -warp belong to the D3D programs; vkbench selects with -d <device index>\n");
      return BENCH_EXIT_USAGE;
   }
   g.timeout_ns = (uint64_t)timeout_ms * 1000000ull;

   /* ---- 加载器 ---- */
   g.lib = LoadLibraryW(L"vulkan-1.dll");
   if (g.lib == NULL) {
      printf("ERROR api=" BENCH_API " call=LoadLibraryW vulkan-1.dll GetLastError=%lu\n", GetLastError());
      return BENCH_EXIT_SETUP;
   }
   vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g.lib, "vkGetInstanceProcAddr");
   if (vkGetInstanceProcAddr == NULL) {
      printf("ERROR api=" BENCH_API " call=GetProcAddress vkGetInstanceProcAddr GetLastError=%lu\n", GetLastError());
      return BENCH_EXIT_SETUP;
   }
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf("ERROR api=" BENCH_API " call=vkGetInstanceProcAddr vulkan-1.dll has no vkCreateInstance\n");
      return BENCH_EXIT_SETUP;
   }
   if (vkEnumerateInstanceVersion != NULL)
      (void)vkEnumerateInstanceVersion(&api_loader);
   if (api_loader < INSTANCE_API_VERSION) {
      printf("ERROR api=" BENCH_API " call=vkEnumerateInstanceVersion value=%u.%u the benchmark needs a %u.%u "
             "instance\n",
             VK_API_VERSION_MAJOR(api_loader), VK_API_VERSION_MINOR(api_loader), VK_API_VERSION_MAJOR(
                INSTANCE_API_VERSION),
             VK_API_VERSION_MINOR(INSTANCE_API_VERSION));
      return BENCH_EXIT_SETUP;
   }
   api_instance = INSTANCE_API_VERSION;

   /* ---- 实例 ---- */
   {
      int use_debug = 0;

      if (g_validate) {
         int layer_ok = 0;
         uint32_t nlay = 0;

         if (vkEnumerateInstanceLayerProperties != NULL &&
             vkEnumerateInstanceLayerProperties(&nlay, NULL) == VK_SUCCESS && nlay > 0) {
            VkLayerProperties *lp = (VkLayerProperties *)calloc(nlay, sizeof(*lp));

            if (lp != NULL && vkEnumerateInstanceLayerProperties(&nlay, lp) >= 0)
               for (uint32_t l = 0; l < nlay; l++)
                  layer_ok |= strcmp(lp[l].layerName, VALIDATION_LAYER) == 0;
            free(lp);
         }
         if (vkEnumerateInstanceExtensionProperties != NULL) {
            VkExtensionProperties ext[256];
            uint32_t next = 256;
            const VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &next, ext);

            for (uint32_t e = 0; (r == VK_SUCCESS || r == VK_INCOMPLETE) && e < next; e++)
               if (strcmp(ext[e].extensionName, VK_EXT_DEBUG_UTILS_EXTENSION_NAME) == 0)
                  use_debug = 1;
         }
         if (!layer_ok || !use_debug) {
            const char *miss = !layer_ok ? "layer " VALIDATION_LAYER " not present (install the Vulkan SDK)"
                                         : "VK_EXT_debug_utils not exposed by this loader";

            printf("VALIDATION: --validate but %s\n", miss);
            fflush(stdout);
            return BENCH_EXIT_SETUP;
         }
      }

      memset(&app, 0, sizeof(app));
      app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
      app.pApplicationName = "vkbench";
      app.applicationVersion = 1;
      app.pEngineName = "gpu-win";
      app.engineVersion = 1;
      app.apiVersion = api_instance;
      memset(&ici, 0, sizeof(ici));
      ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
      ici.pApplicationInfo = &app;
      if (use_debug) {
         static const char *const ext[] = {VK_EXT_DEBUG_UTILS_EXTENSION_NAME};

         ici.enabledExtensionCount = 1;
         ici.ppEnabledExtensionNames = ext;
      }
      if (g_validate) {
         static const char *const layers[] = {VALIDATION_LAYER};

         ici.enabledLayerCount = 1;
         ici.ppEnabledLayerNames = layers;
      }
      VK_TRY(vkCreateInstance(&ici, NULL, &g.inst));
      vkDestroyInstance = (PFN_vkDestroyInstance)vkGetInstanceProcAddr(g.inst, "vkDestroyInstance");
      if (use_debug) {
         VkDebugUtilsMessengerCreateInfoEXT mci;

         vkCreateDebugUtilsMessengerEXT =
            (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkCreateDebugUtilsMessengerEXT");
         vkDestroyDebugUtilsMessengerEXT =
            (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(g.inst, "vkDestroyDebugUtilsMessengerEXT");
         memset(&mci, 0, sizeof(mci));
         mci.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
         mci.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT;
         mci.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
         mci.pfnUserCallback = debug_cb;
         if (vkCreateDebugUtilsMessengerEXT != NULL && vkDestroyDebugUtilsMessengerEXT != NULL &&
             vkCreateDebugUtilsMessengerEXT(g.inst, &mci, NULL, &g.messenger) != VK_SUCCESS)
            g.messenger = VK_NULL_HANDLE;
         if (g.messenger == VK_NULL_HANDLE) {
            printf("VALIDATION: --validate but vkCreateDebugUtilsMessengerEXT failed\n");
            fflush(stdout);
            cleanup();
            return BENCH_EXIT_SETUP;
         }
      }
   }
#define LOAD_INSTANCE(name)                                                                                        \
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                        \
   if (name == NULL)                                                                                               \
      fail_other("missing instance entry point " #name);
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

   /* ---- 选物理设备 ---- */
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, NULL);

      if (r == VK_ERROR_INITIALIZATION_FAILED)
         ndev = 0;
      else if (r != VK_SUCCESS)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   if (ndev == 0) {
      printf("ERROR api=" BENCH_API " call=vkEnumeratePhysicalDevices devices=0 (PanVK not brought up?)\n");
      cleanup();
      return BENCH_EXIT_NO_ADAPTER;
   }
   if (ndev > 16)
      ndev = 16;
   {
      const VkResult r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);

      if (r != VK_SUCCESS && r != VK_INCOMPLETE)
         fail_vk("vkEnumeratePhysicalDevices", r);
   }
   for (uint32_t d = 0; d < ndev; d++) {
      VkPhysicalDeviceProperties p;
      char driver[VK_MAX_DRIVER_NAME_SIZE];
      char luid[32];
      int excluded;
      int score;

      query_device_info(pds[d], &p, driver, sizeof(driver), &idp);
      if (idp.deviceLUIDValid) {
         unsigned hi;
         unsigned lo;

         device_luid(&idp, &hi, &lo);
         snprintf(luid, sizeof(luid), "%08x:%08x", hi, lo);
      } else {
         snprintf(luid, sizeof(luid), "%s", "none");
      }
      score = device_score(&p, driver, &excluded);
      printf("  device[%u]: \"%s\" api=%u.%u.%u driver=\"%s\" type=%s vendor=0x%04x device_id=0x%04x luid=%s\n", d,
             p.deviceName, VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion),
             VK_API_VERSION_PATCH(p.apiVersion), driver, device_type_str(p.deviceType), p.vendorID & 0xffffu,
             p.deviceID & 0xffffu, luid);
      if (excluded) {
         printf("    NOTE api=" BENCH_API " device[%u]: \"%s\" driver=\"%s\" excluded: compatibility mapping layer,"
                " not the native Vulkan driver\n",
                d, p.deviceName, driver);
         continue;
      }
      if (a.device != BENCH_UNSET)
         continue; /* -d 给出时只按序号取，下面的比较不再需要 */
      if (score > pick_score) {
         pick_score = score;
         pick = (int)d;
         pick_reason = contains_ci(driver, "panvk") ? "driver=panvk"
                       : strstr(p.deviceName, "Mali") != NULL ? "device name has Mali"
                       : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? "device type=discrete"
                       : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? "device type=integrated"
                                                                                : "only remaining device";
      }
   }
   if (a.device != BENCH_UNSET) {
      if (a.device >= ndev) {
         printf("ERROR api=" BENCH_API " call=select device -d %u but only %u device(s)\n", a.device, ndev);
         cleanup();
         return BENCH_EXIT_USAGE;
      }
      pick = (int)a.device;
      pick_reason = "-d";
   }
   if (pick < 0) {
      printf("ERROR api=" BENCH_API " call=select device no usable device among %u: every one was excluded (see the "
             "NOTE lines)\n",
             ndev);
      cleanup();
      return BENCH_EXIT_NO_ADAPTER;
   }
   g.pd = pds[pick];
   query_device_info(g.pd, &props, g.driver_name, sizeof(g.driver_name), &idp);
   snprintf(g.dev_name, sizeof(g.dev_name), "%s", props.deviceName);
   g.dev_type = props.deviceType;
   g.vendor_id = props.vendorID;
   g.device_id = props.deviceID;
   g.luid_valid = idp.deviceLUIDValid;
   if (g.luid_valid)
      device_luid(&idp, &g.luid_high, &g.luid_low);
   printf("  selected device[%d] score=%d reason=%s\n", pick, pick_score < 0 ? 0 : pick_score, pick_reason);
   {
      char luid[32];

      if (g.luid_valid)
         snprintf(luid, sizeof(luid), "%08x:%08x", g.luid_high, g.luid_low);
      else
         snprintf(luid, sizeof(luid), "%s", "none");
      printf("BENCH-DEVICE index=%d name=\"%s\" driver=\"%s\" type=%s luid=%s via=%s\n", pick, g.dev_name,
             g.driver_name, device_type_str(g.dev_type), luid, a.device != BENCH_UNSET ? "index" : "pick");
   }
   if (props.apiVersion < VK_API_VERSION_1_1) {
      printf("ERROR api=" BENCH_API " device=\"%s\" apiVersion=%u.%u below 1.1 (the shaders are SPIR-V 1.3)\n",
             g.dev_name, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion));
      cleanup();
      return BENCH_EXIT_NO_ADAPTER;
   }

   /* ---- 队列族、格式与时间戳 ---- */
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, NULL);
   if (nq > 16)
      nq = 16;
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
   g.qfam = UINT32_MAX;
   for (i = 0; i < (int)nq && g.qfam == UINT32_MAX; i++)
      if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && qf[i].queueCount > 0)
         g.qfam = (uint32_t)i;
   if (g.qfam == UINT32_MAX) {
      printf("ERROR api=" BENCH_API " device=\"%s\" queue family: no family with GRAPHICS\n", g.dev_name);
      cleanup();
      return BENCH_EXIT_NO_ADAPTER;
   }
   {
      VkFormatProperties fp;
      const VkFormatFeatureFlags need_color =
         VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT;
      const VkFormatFeatureFlags need_tex =
         VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;

      vkGetPhysicalDeviceFormatProperties(g.pd, VK_FORMAT_R8G8B8A8_UNORM, &fp);
      if ((fp.optimalTilingFeatures & need_color) != need_color) {
         printf("ERROR api=" BENCH_API " device=\"%s\" format=VK_FORMAT_R8G8B8A8_UNORM optimalTilingFeatures=0x%08x"
                " missing=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_TRANSFER_SRC_BIT\n",
                g.dev_name, (unsigned)fp.optimalTilingFeatures);
         cleanup();
         return BENCH_EXIT_NO_ADAPTER;
      }
      g.have_tex = (fp.optimalTilingFeatures & need_tex) == need_tex;
      if (!g.have_tex)
         printf("NOTE api=" BENCH_API " device=\"%s\" format=VK_FORMAT_R8G8B8A8_UNORM optimalTilingFeatures=0x%08x"
                " lacks=VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_TRANSFER_DST_BIT: scene tex cannot run\n",
                g.dev_name, (unsigned)fp.optimalTilingFeatures);
   }
   {
      const uint32_t ts_bits = qf[g.qfam].timestampValidBits;

      if (ts_bits == 0) {
         g.timer_gpu = 0;
         g.timer_reason = "queue family timestampValidBits=0";
      } else if (!(props.limits.timestampPeriod > 0.0f)) {
         g.timer_gpu = 0;
         g.timer_reason = "timestampPeriod=0";
      } else {
         g.timer_gpu = 1;
         g.timer_reason = "";
         g.ts_period_ns = props.limits.timestampPeriod;
         g.ts_mask = ts_bits >= 64 ? ~0ull : ((1ull << ts_bits) - 1ull);
      }
      printf("  queue family %u, timestampValidBits %u, timestampPeriod %.4f ns -> timing with %s\n", g.qfam,
             ts_bits, props.limits.timestampPeriod, g.timer_gpu ? "GPU timestamps" : "CPU time");
   }

   /* ---- 设备 ---- */
   {
      const float prio = 1.0f;
      VkDeviceQueueCreateInfo qci;
      VkDeviceCreateInfo dci;

      memset(&qci, 0, sizeof(qci));
      qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      qci.queueFamilyIndex = g.qfam;
      qci.queueCount = 1;
      qci.pQueuePriorities = &prio;
      memset(&dci, 0, sizeof(dci));
      dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
      dci.queueCreateInfoCount = 1;
      dci.pQueueCreateInfos = &qci;
      VK_TRY(vkCreateDevice(g.pd, &dci, NULL, &g.dev));
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                           \
   if (name == NULL)                                                                                               \
      fail_other("missing device entry point " #name);
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   vkGetDeviceQueue(g.dev, g.qfam, 0, &g.queue);
   if (g.queue == VK_NULL_HANDLE)
      fail_other("vkGetDeviceQueue returned VK_NULL_HANDLE");

   /* ---- 缓冲与图像 ---- */
   make_buffer((VkDeviceSize)BENCH_W * BENCH_H * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT, &g.readback,
               &g.readback_mem, &g.readback_map, &g.readback_coherent);
   make_buffer((VkDeviceSize)TEX_SIZE * TEX_SIZE * 4u, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &g.stage, &g.stage_mem,
               &g.stage_map, &g.stage_coherent);
   make_buffer((VkDeviceSize)DRAWS_COUNT * 4u * 2u * (VkDeviceSize)sizeof(float), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
               &g.vb, &g.vb_mem, &g.vb_map, &g.vb_coherent);
   make_image(VK_FORMAT_R8G8B8A8_UNORM, BENCH_W, BENCH_H,
              VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &g.rt, &g.rt_mem, &g.rt_view);
   if (g.have_tex)
      make_image(VK_FORMAT_R8G8B8A8_UNORM, TEX_SIZE, TEX_SIZE, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                 &g.tex, &g.tex_mem, &g.tex_view);

   /* ---- 着色器 ---- */
   {
      VkShaderModuleCreateInfo smci;
      static const struct {
         const uint32_t *code;
         uint32_t words;
      } codes[SH_COUNT] = {
         {bench_full_vert_spv, BENCH_FULL_VERT_SPV_WORDS},
         {bench_geom_vert_spv, BENCH_GEOM_VERT_SPV_WORDS},
         {bench_quad_vert_spv, BENCH_QUAD_VERT_SPV_WORDS},
         {bench_const_frag_spv, BENCH_CONST_FRAG_SPV_WORDS},
         {bench_tex_frag_spv, BENCH_TEX_FRAG_SPV_WORDS},
         {bench_alu_frag_spv, BENCH_ALU_FRAG_SPV_WORDS},
         {bench_green_frag_spv, BENCH_GREEN_FRAG_SPV_WORDS},
         {bench_color_frag_spv, BENCH_COLOR_FRAG_SPV_WORDS},
      };

      memset(&smci, 0, sizeof(smci));
      smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
      for (i = 0; i < (int)SH_COUNT; i++) {
         smci.codeSize = (size_t)codes[i].words * 4u;
         smci.pCode = codes[i].code;
         VK_TRY(vkCreateShaderModule(g.dev, &smci, NULL, &g.sh[i]));
      }
   }

   /* ---- 布局与采样器 ---- */
   {
      VkDescriptorSetLayoutBinding b;
      VkDescriptorSetLayoutCreateInfo dlci;
      VkPipelineLayoutCreateInfo plci;
      VkPushConstantRange pr;
      VkSamplerCreateInfo sci;

      memset(&b, 0, sizeof(b));
      b.binding = 0;
      b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      b.descriptorCount = 1;
      b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      memset(&dlci, 0, sizeof(dlci));
      dlci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
      dlci.bindingCount = 1;
      dlci.pBindings = &b;
      VK_TRY(vkCreateDescriptorSetLayout(g.dev, &dlci, NULL, &g.dsl));

      memset(&pr, 0, sizeof(pr));
      pr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
      pr.offset = 0;
      pr.size = 16;
      memset(&plci, 0, sizeof(plci));
      plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout_none));
      plci.pushConstantRangeCount = 1;
      plci.pPushConstantRanges = &pr;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout_push));
      plci.pushConstantRangeCount = 0;
      plci.pPushConstantRanges = NULL;
      plci.setLayoutCount = 1;
      plci.pSetLayouts = &g.dsl;
      VK_TRY(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.layout_tex));

      /* 双线性、重复寻址、只取第 0 级：场景表按这个采样方式算出期望像素 */
      memset(&sci, 0, sizeof(sci));
      sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
      sci.magFilter = VK_FILTER_LINEAR;
      sci.minFilter = VK_FILTER_LINEAR;
      sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
      sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
      sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
      sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
      sci.minLod = 0.0f;
      sci.maxLod = 0.0f;
      VK_TRY(vkCreateSampler(g.dev, &sci, NULL, &g.sampler));
   }

   /* ---- 渲染通道、framebuffer、管线 ---- */
   make_render_pass();
   {
      VkFramebufferCreateInfo fci;

      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
      fci.renderPass = g.rp;
      fci.attachmentCount = 1;
      fci.pAttachments = &g.rt_view;
      fci.width = BENCH_W;
      fci.height = BENCH_H;
      fci.layers = 1;
      VK_TRY(vkCreateFramebuffer(g.dev, &fci, NULL, &g.fb));
   }
   make_pipeline(&g.pipe[BENCH_SCENE_FILL], g.sh[SH_FULL], g.sh[SH_CONST], g.layout_none, 0,
                 VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 1);
   if (g.have_tex)
      make_pipeline(&g.pipe[BENCH_SCENE_TEX], g.sh[SH_FULL], g.sh[SH_TEX], g.layout_tex, 0,
                    VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
   make_pipeline(&g.pipe[BENCH_SCENE_ALU], g.sh[SH_FULL], g.sh[SH_ALU], g.layout_push, 0,
                 VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
   make_pipeline(&g.pipe[BENCH_SCENE_GEOM], g.sh[SH_GEOM], g.sh[SH_GREEN], g.layout_none, 0,
                 VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 0);
   make_pipeline(&g.pipe[BENCH_SCENE_DRAWS], g.sh[SH_QUAD], g.sh[SH_COLOR], g.layout_push, 1,
                 VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP, 0);

   /* ---- 描述符、命令池、查询池、栅栏 ---- */
   {
      VkDescriptorPoolSize ps;
      VkDescriptorPoolCreateInfo dpci;
      VkDescriptorSetAllocateInfo dsai;
      VkCommandPoolCreateInfo cpci;
      VkCommandBufferAllocateInfo cbai;
      VkFenceCreateInfo fci;
      VkQueryPoolCreateInfo qpci;

      memset(&ps, 0, sizeof(ps));
      ps.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      ps.descriptorCount = 1;
      memset(&dpci, 0, sizeof(dpci));
      dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
      dpci.maxSets = 1;
      dpci.poolSizeCount = 1;
      dpci.pPoolSizes = &ps;
      VK_TRY(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool));
      memset(&dsai, 0, sizeof(dsai));
      dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
      dsai.descriptorPool = g.dpool;
      dsai.descriptorSetCount = 1;
      dsai.pSetLayouts = &g.dsl;
      VK_TRY(vkAllocateDescriptorSets(g.dev, &dsai, &g.dset));
      if (g.have_tex) {
         VkDescriptorImageInfo ii;
         VkWriteDescriptorSet wr;

         memset(&ii, 0, sizeof(ii));
         ii.sampler = g.sampler;
         ii.imageView = g.tex_view;
         ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
         memset(&wr, 0, sizeof(wr));
         wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
         wr.dstSet = g.dset;
         wr.dstBinding = 0;
         wr.descriptorCount = 1;
         wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
         wr.pImageInfo = &ii;
         vkUpdateDescriptorSets(g.dev, 1, &wr, 0, NULL);
      }

      memset(&cpci, 0, sizeof(cpci));
      cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      cpci.queueFamilyIndex = g.qfam;
      VK_TRY(vkCreateCommandPool(g.dev, &cpci, NULL, &g.cpool));
      memset(&cbai, 0, sizeof(cbai));
      cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cbai.commandPool = g.cpool;
      cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cbai.commandBufferCount = 1;
      VK_TRY(vkAllocateCommandBuffers(g.dev, &cbai, &g.cmd));
      memset(&fci, 0, sizeof(fci));
      fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      VK_TRY(vkCreateFence(g.dev, &fci, NULL, &g.fence));
      if (g.timer_gpu) {
         memset(&qpci, 0, sizeof(qpci));
         qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
         qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
         qpci.queryCount = 2;
         VK_TRY(vkCreateQueryPool(g.dev, &qpci, NULL, &g.qpool));
      }
   }

   /* ---- 填纹理、顶点缓冲，拷入纹理 ---- */
   for (i = 0; i < TEX_SIZE; i++) {
      int x;

      for (x = 0; x < TEX_SIZE; x++)
         bench_texel(x, i, (unsigned char *)g.stage_map + ((size_t)i * TEX_SIZE + (size_t)x) * 4u);
   }
   flush_buffer(g.stage_mem, g.stage_coherent);
   {
      float *v = g.vb_map;
      unsigned d;

      for (d = 0; d < (unsigned)DRAWS_COUNT; d++) {
         int ox;
         int oy;
         float *q = v + (size_t)d * 8u;

         /* 第 d 个方块按三角带画四个顶点：(x,y)、(x+8,y)、(x,y+8)、(x+8,y+8) 像素 */
         bench_draw_origin(d, &ox, &oy);
         q[0] = (float)ox;
         q[1] = (float)oy;
         q[2] = (float)(ox + DRAWS_CELL);
         q[3] = (float)oy;
         q[4] = (float)ox;
         q[5] = (float)(oy + DRAWS_CELL);
         q[6] = (float)(ox + DRAWS_CELL);
         q[7] = (float)(oy + DRAWS_CELL);
      }
      flush_buffer(g.vb_mem, g.vb_coherent);
   }
   if (g.have_tex) {
      VkCommandBufferBeginInfo bi;
      VkSubmitInfo si;

      VK_TRY(vkResetCommandBuffer(g.cmd, 0));
      memset(&bi, 0, sizeof(bi));
      bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      VK_TRY(vkBeginCommandBuffer(g.cmd, &bi));
      image_barrier(g.cmd, g.tex, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_TRANSFER_BIT);
      {
         VkBufferImageCopy r;

         memset(&r, 0, sizeof(r));
         r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
         r.imageSubresource.layerCount = 1;
         r.imageExtent.width = TEX_SIZE;
         r.imageExtent.height = TEX_SIZE;
         r.imageExtent.depth = 1;
         vkCmdCopyBufferToImage(g.cmd, g.stage, g.tex, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
      }
      image_barrier(g.cmd, g.tex, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
      VK_TRY(vkEndCommandBuffer(g.cmd));
      VK_TRY(vkResetFences(g.dev, 1, &g.fence));
      memset(&si, 0, sizeof(si));
      si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      si.commandBufferCount = 1;
      si.pCommandBuffers = &g.cmd;
      VK_TRY(vkQueueSubmit(g.queue, 1, &si, g.fence));
      VK_TRY(vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, g.timeout_ns));
   }

   bench_print_info(BENCH_API, g.dev_name, g.vendor_id, g.device_id, g.timer_gpu);
   if (!g.timer_gpu)
      printf("NOTE api=" BENCH_API " timer=cpu reason=%s\n", g.timer_reason);

   for (scene = 0; scene < BENCH_SCENE_COUNT; scene++) {
      if ((a.scenes & BENCH_SCENE_BIT(scene)) == 0)
         continue;
      if (run_scene((int)scene, &a))
         g.pass++;
      else
         g.fail++;
   }

   if (g_validate) {
      printf("VALIDATION errors=%u warnings=%u perf=%u\n", g_val_errors, g_val_warnings, g_val_perf);
      if (g_val_errors > 0)
         printf("ERROR api=" BENCH_API " call=" VALIDATION_LAYER " errors=%u: the layer reported errors above\n",
                g_val_errors);
   }
   bench_print_summary((unsigned)g.pass, (unsigned)g.fail, BENCH_API, g.dev_name);
   {
      const int code = g.fail != 0 || g_val_errors > 0 ? BENCH_EXIT_FAIL : BENCH_EXIT_OK;

      cleanup();
      return code;
   }
}
