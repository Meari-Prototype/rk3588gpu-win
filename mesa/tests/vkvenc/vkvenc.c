/*
 * gpu-win/mesa/tests/vkvenc/vkvenc.c：Vulkan 视频编码探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-VKV-ENC
 *
 * 用途：在离屏、无窗口的条件下核对本驱动的 Vulkan 视频编码接口。程序运行时
 * LoadLibraryW("vulkan-1.dll") 取入口，不链接加载器；缺省按适配器名（含 "Mali"
 * 或 "RK3588"）选本驱动，-any 选枚举到的第一台设备（电脑上用独立显卡核对程序
 * 自身的枚举与报告）。
 *
 * 本文件实现的组：
 *   -caps  编码扩展与带 VIDEO_ENCODE 的队列族，H.264 与 H.265 的能力、格式与质量
 *          级别，逐项与参考脚本（vkv_enc_ref.py 的输出）比较
 *          ；-any 选到本驱动以外的设备时只打印、不比较（记 SKIP）。
 *   -params  按 FFmpeg 的缺省填法建 H.264 参数对象（POC 类型 0 与 2 两组），
 *          vkGetEncodedVideoSessionParametersKHR 取回码流，用本程序的位读取器解析
 *          SPS、PPS，比较覆盖表的字段与 hasStd*Overrides。
 *   -h264  CQP 26，640×480 与 1920×1080 各 60 帧 IDR 加 P（IDR 周期 30），一组隔帧
 *          非参考，一组 maxDpbSlots 0 的全 IDR（会话内存），两种 DPB 组织（分层图像
 *          与每槽单层图像）。每帧用反馈查询取偏移、字节数与覆盖位（覆盖位的期待由
 *          这一帧的参数集"改过"与片头算出，不符只记一项失败），从码流缓冲读出片，与
 *          取回的参数集拼成 .h264；探针自己解析每帧的片头（按 SPS 的 POC 类型读到
 *          slice_qp_delta），NAL 类型、slice_type、frame_num 与 pic_order_cnt_lsb 同期望
 *          比较，SliceQPY 须在 0～51、cabac_init_idc 须在 0～2（片头错位时越界）。
 *   -hevc  与 -h264 同样的五组，另加 1366×768 的尺寸覆盖一组（共六组），再加
 *          hevc-ref-c/hevc-ref-f 两组固定计划（参考脚本的 C、F 两组），共八组；参数集是
 *          VPS、SPS、PPS，按序由应用取回拼在片之前；解析 VPS/SPS/PPS 与片头的
 *          pic_type、slice_type 与 POC 同期望比较；六组写 .hevc，固定计划两组不写文件。
 *   -rc    1920×1080、30/1、GOP 与 IDR 周期 30：CBR 4 Mbit/s（H.264 与 H.265）各 270
 *          帧，VBR 平均 4、峰值 6 Mbit/s 270 帧，四组的源画面都带逐帧噪声；按反馈字节数
 *          算实际码率并打印误差，CBR 整段判 ±10%，VBR 判整段累计码率 ≤ maxBitrate（门槛
 *          与 270 帧的统计窗口一起取自 docs/video/encode/rate-control/testing.md"开发板
 *          测试"第 1 条），VBR 的平均误差、最大 1 秒窗口与单帧最大字节数只打印；H.264
 *          一组在第 270 帧用 CONTROL 把
 *          码率从 4 改到 2 Mbit/s，前后两段各 270 帧、各自整段判 ±10%，另打印每段第一个
 *          GOP 的码率（只记录，不判）。
 *   -bad   dstBufferRange 4096 的 1080p IDR（期望 INSUFFICIENT_BITSTREAM_BUFFER_RANGE）、
 *          陈旧参考（参考脚本 C 组第 3 帧，期望 ERROR）、非 IDR 的 I（期望 ERROR）；
 *          每项之后再编一帧 IDR 判 COMPLETE。
 *   -sync  码流缓冲建在非主机可见内存，先由 3D 队列填 0xFF；3D 队列写输入 → 编码
 *          队列编码（二值信号量）→ 3D 队列把码流拷进主机可见缓冲（时间线信号量，
 *          先提交等待、后信号）；同一帧另编一份直接写进主机可见的码流缓冲，两份
 *          逐字节比较，100 帧。
 *   -selftest  只处理数据的解析器、换算表与覆盖位期待的自检，不打开 Vulkan；与其它组
 *          同给时只运行自检。
 *   -all   依次运行 -caps、-params、-h264、-hevc、-rc、-bad、-sync。
 *
 * 源画面在 CPU 上生成：横向慢速渐变底色加一个边长 32 像素、每帧右移 4 像素的灰色
 * 方块，NV12。经暂存缓冲与 3D 队列的 vkCmdCopyBufferToImage 写进编码输入图像；同一
 * 份数据写进 -out 目录的 <名>.nv12 供开发板上的峰值信噪比比较。
 *
 * 绘制：本程序不建窗口、不绘制任何内容，屏幕上没有可见画面。
 *
 * 输出：每项一行 "TEST <名> PASS|FAIL|SKIP <说明>"，末行 "RESULT pass=<n> fail=<n>
 * skip=<n>"；所有字符串为英文，便于经 ssh 传回。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#define VK_NO_PROTOTYPES 1

#include <windows.h>

#include <direct.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#define VKN_COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
#define VKN_NO_FAMILY 0xFFFFFFFFu

/* 一组的批次大小：暂存缓冲与码流缓冲各 VKN_BATCH 份，批次之间等编码队列的栅栏。
 *
 * 输入图像：不超过 VKN_MAX_INPUTS 帧的组每帧一份（图像只从 3D 队列交给编码队列一次，
 * 批次之间不轮转）；更长的组（-rc 的 CBR 组按码率判据的口径编 270 帧，改码率一组两段
 * 共 540 帧）只建 VKN_BATCH 份，每批从第 0 份起复用。复用合规：每批上传的屏障以
 * UNDEFINED 为旧布局、不做归属转交，等于丢弃旧内容后由 3D 队列重新取得（Vulkan 规范
 * resources.adoc 的 VK_SHARING_MODE_EXCLUSIVE 一段：不经转交取得归属时内容未定义；
 * synchronization.adoc 的归属转交一节：不需要保留内容时应跳过转交）；上一批的编码
 * 已由栅栏等完，再提交的上传排在它之后。每帧一份 1080p 的 NV12 图像约 3 MB，540 份
 * 要 1.6 GB，长的组因此不按帧建。 */
#define VKN_BATCH 8
#define VKN_MAX_FRAMES 540
#define VKN_MAX_INPUTS 60
#define VKN_MAX_SESSION_MEMORY 8

/* 一组建几份输入图像（见上）。 */
static uint32_t
vkn_input_count(uint32_t frame_count)
{
   return frame_count <= VKN_MAX_INPUTS ? frame_count : VKN_BATCH;
}

/* 从 frame 起的一批用第几份输入图像起：每帧一份时就是帧号；复用时批次从帧号为
 * VKN_BATCH 的倍数处开始，总是第 0 份。两种情形里一批的图像都是连续的一段。 */
static uint32_t
vkn_input_base(uint32_t frame, uint32_t input_count)
{
   return frame % input_count;
}

/* 本驱动报的编码 DPB 槽数（两种格式相同）。驱动按 FFmpeg 的取槽方式报 16：FFmpeg
 * 每帧占一个槽，缺省 async_depth 下同时占住 4 个。本探针自己的会话只用 2 个槽。 */
#define VKN_MAX_DPB_SLOTS 16u

/* --------------------------------------------------------------- */
/* 1. 测试结果的计数与打印                                          */
/* --------------------------------------------------------------- */

enum {
   VKN_FAIL = 0,
   VKN_PASS = 1,
   VKN_SKIP = 2
};

static unsigned g_pass;
static unsigned g_fail;
static unsigned g_skip;

static void
vkn_test(const char *name, int status, const char *fmt, ...)
{
   char detail[512];
   va_list ap;

   detail[0] = '\0';
   if (fmt != NULL) {
      va_start(ap, fmt);
      vsnprintf(detail, sizeof(detail), fmt, ap);
      va_end(ap);
   }

   printf("TEST %s %s%s%s\n", name,
          status == VKN_PASS ? "PASS" : (status == VKN_SKIP ? "SKIP" : "FAIL"),
          detail[0] != '\0' ? " " : "", detail);
   fflush(stdout);

   if (status == VKN_PASS)
      g_pass++;
   else if (status == VKN_SKIP)
      g_skip++;
   else
      g_fail++;
}

static void
vkn_info(const char *fmt, ...)
{
   va_list ap;

   printf("info: ");
   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
   printf("\n");
   fflush(stdout);
}

/* 一组检查里失败一项就写一行原因并计数。 */
typedef struct {
   unsigned fails;
} VknChecks;

static void
vkn_expect(VknChecks *c, bool cond, const char *fmt, ...)
{
   char detail[512];
   va_list ap;

   if (cond)
      return;
   detail[0] = '\0';
   if (fmt != NULL) {
      va_start(ap, fmt);
      vsnprintf(detail, sizeof(detail), fmt, ap);
      va_end(ap);
   }
   vkn_info("check failed: %s", detail);
   c->fails++;
}

/* 一组检查的收尾行：没有失败项时说"全过"，有失败项时报失败的项数。 */
static void
vkn_test_fails(const char *name, const VknChecks *c)
{
   if (c->fails == 0u)
      vkn_test(name, VKN_PASS, "all checks passed");
   else
      vkn_test(name, VKN_FAIL, "%u check(s) failed", c->fails);
}

/* --------------------------------------------------------------- */
/* 2. Vulkan 入口：运行时加载加载器，全部函数经 vkGetInstanceProcAddr / */
/*    vkGetDeviceProcAddr 取（VK_NO_PROTOTYPES）                     */
/* --------------------------------------------------------------- */

static PFN_vkGetInstanceProcAddr pfn_vkGetInstanceProcAddr;
static PFN_vkEnumerateInstanceVersion pfn_vkEnumerateInstanceVersion;
static PFN_vkEnumerateInstanceExtensionProperties pfn_vkEnumerateInstanceExtensionProperties;
static PFN_vkCreateInstance pfn_vkCreateInstance;
static PFN_vkDestroyInstance pfn_vkDestroyInstance;
static PFN_vkGetDeviceProcAddr pfn_vkGetDeviceProcAddr;
static PFN_vkEnumeratePhysicalDevices pfn_vkEnumeratePhysicalDevices;
static PFN_vkGetPhysicalDeviceProperties pfn_vkGetPhysicalDeviceProperties;
static PFN_vkGetPhysicalDeviceFeatures2 pfn_vkGetPhysicalDeviceFeatures2;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties pfn_vkGetPhysicalDeviceQueueFamilyProperties;
static PFN_vkGetPhysicalDeviceQueueFamilyProperties2 pfn_vkGetPhysicalDeviceQueueFamilyProperties2;
static PFN_vkGetPhysicalDeviceMemoryProperties pfn_vkGetPhysicalDeviceMemoryProperties;
static PFN_vkEnumerateDeviceExtensionProperties pfn_vkEnumerateDeviceExtensionProperties;
static PFN_vkGetPhysicalDeviceVideoCapabilitiesKHR pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR;
static PFN_vkGetPhysicalDeviceVideoFormatPropertiesKHR pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR;
static PFN_vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR
   pfn_vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR;

static PFN_vkCreateDevice pfn_vkCreateDevice;
static PFN_vkDestroyDevice pfn_vkDestroyDevice;
static PFN_vkGetDeviceQueue pfn_vkGetDeviceQueue;
static PFN_vkQueueSubmit pfn_vkQueueSubmit;
static PFN_vkQueueWaitIdle pfn_vkQueueWaitIdle;
static PFN_vkDeviceWaitIdle pfn_vkDeviceWaitIdle;

static PFN_vkCreateVideoSessionKHR pfn_vkCreateVideoSessionKHR;
static PFN_vkDestroyVideoSessionKHR pfn_vkDestroyVideoSessionKHR;
static PFN_vkGetVideoSessionMemoryRequirementsKHR pfn_vkGetVideoSessionMemoryRequirementsKHR;
static PFN_vkBindVideoSessionMemoryKHR pfn_vkBindVideoSessionMemoryKHR;
static PFN_vkCreateVideoSessionParametersKHR pfn_vkCreateVideoSessionParametersKHR;
static PFN_vkDestroyVideoSessionParametersKHR pfn_vkDestroyVideoSessionParametersKHR;
static PFN_vkGetEncodedVideoSessionParametersKHR pfn_vkGetEncodedVideoSessionParametersKHR;

static PFN_vkCreateBuffer pfn_vkCreateBuffer;
static PFN_vkDestroyBuffer pfn_vkDestroyBuffer;
static PFN_vkGetBufferMemoryRequirements pfn_vkGetBufferMemoryRequirements;
static PFN_vkBindBufferMemory pfn_vkBindBufferMemory;
static PFN_vkCreateImage pfn_vkCreateImage;
static PFN_vkDestroyImage pfn_vkDestroyImage;
static PFN_vkGetImageMemoryRequirements pfn_vkGetImageMemoryRequirements;
static PFN_vkBindImageMemory pfn_vkBindImageMemory;
static PFN_vkCreateImageView pfn_vkCreateImageView;
static PFN_vkDestroyImageView pfn_vkDestroyImageView;
static PFN_vkAllocateMemory pfn_vkAllocateMemory;
static PFN_vkFreeMemory pfn_vkFreeMemory;
static PFN_vkMapMemory pfn_vkMapMemory;
static PFN_vkUnmapMemory pfn_vkUnmapMemory;

static PFN_vkCreateCommandPool pfn_vkCreateCommandPool;
static PFN_vkDestroyCommandPool pfn_vkDestroyCommandPool;
static PFN_vkAllocateCommandBuffers pfn_vkAllocateCommandBuffers;
static PFN_vkFreeCommandBuffers pfn_vkFreeCommandBuffers;
static PFN_vkBeginCommandBuffer pfn_vkBeginCommandBuffer;
static PFN_vkEndCommandBuffer pfn_vkEndCommandBuffer;
static PFN_vkCmdBeginVideoCodingKHR pfn_vkCmdBeginVideoCodingKHR;
static PFN_vkCmdEndVideoCodingKHR pfn_vkCmdEndVideoCodingKHR;
static PFN_vkCmdControlVideoCodingKHR pfn_vkCmdControlVideoCodingKHR;
static PFN_vkCmdEncodeVideoKHR pfn_vkCmdEncodeVideoKHR;
static PFN_vkCmdPipelineBarrier2 pfn_vkCmdPipelineBarrier2;
static PFN_vkCmdCopyBufferToImage pfn_vkCmdCopyBufferToImage;
static PFN_vkCmdFillBuffer pfn_vkCmdFillBuffer;
static PFN_vkCmdCopyBuffer pfn_vkCmdCopyBuffer;
static PFN_vkCmdBeginQuery pfn_vkCmdBeginQuery;
static PFN_vkCmdEndQuery pfn_vkCmdEndQuery;
static PFN_vkCmdResetQueryPool pfn_vkCmdResetQueryPool;

static PFN_vkCreateFence pfn_vkCreateFence;
static PFN_vkDestroyFence pfn_vkDestroyFence;
static PFN_vkWaitForFences pfn_vkWaitForFences;
static PFN_vkCreateSemaphore pfn_vkCreateSemaphore;
static PFN_vkDestroySemaphore pfn_vkDestroySemaphore;
static PFN_vkGetSemaphoreCounterValue pfn_vkGetSemaphoreCounterValue;
static PFN_vkWaitSemaphores pfn_vkWaitSemaphores;
static PFN_vkCreateQueryPool pfn_vkCreateQueryPool;
static PFN_vkDestroyQueryPool pfn_vkDestroyQueryPool;
static PFN_vkGetQueryPoolResults pfn_vkGetQueryPoolResults;

#define VKN_LOAD_INST(name)                                                    \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetInstanceProcAddr(e->instance, #name)
#define VKN_LOAD_DEV(name)                                                     \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetDeviceProcAddr(e->device, #name)
#define VKN_GLOBAL(name)                                                       \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetInstanceProcAddr(NULL, #name)

/* --------------------------------------------------------------- */
/* 3. 环境：实例、选中的物理设备、扩展、队列族与设备                 */
/* --------------------------------------------------------------- */

typedef struct {
   VkInstance instance;
   VkPhysicalDevice phys;
   char device_name[256];
   uint32_t api_version;
   VkPhysicalDeviceMemoryProperties mem;

   uint32_t graphics_family;
   uint32_t encode_family;
   bool has_encode_family;
   bool has_enc_h264;
   bool has_enc_h265;
   bool encode_query_status;

   bool foreign; /* -any 选到了本驱动以外的设备：不判它的实现细节 */
   bool inst_video_queue;
   bool inst_props2;

   bool dev_video_queue;
   bool dev_encode_queue;
   bool dev_encode_h264;
   bool dev_encode_h265;
   bool dev_maint1;
   bool dev_maint2;
   bool dev_sync2;
   bool dev_timeline; /* VkPhysicalDeviceVulkan12Features::timelineSemaphore（-sync 用） */

   bool device_created;
   bool sync2_enabled;
   VkDevice device;
   VkQueue gfx_queue;
   VkQueue enc_queue;
} VknEnv;

/* 不区分大小写的子串判断（适配器名里挑 Mali 与 RK3588）。 */
static bool
vkn_contains_ci(const char *hay, const char *needle)
{
   size_t hl = strlen(hay);
   size_t nl = strlen(needle);
   size_t i;

   if (nl == 0u || hl < nl)
      return false;
   for (i = 0u; i + nl <= hl; i++) {
      size_t j;
      bool same = true;

      for (j = 0u; j < nl; j++) {
         char a = hay[i + j];
         char b = needle[j];

         if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
         if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
         if (a != b) {
            same = false;
            break;
         }
      }
      if (same)
         return true;
   }
   return false;
}

static bool
vkn_ext_list_has(const VkExtensionProperties *props, uint32_t count, const char *name)
{
   uint32_t i;

   for (i = 0u; i < count; i++) {
      if (strcmp(props[i].extensionName, name) == 0)
         return true;
   }
   return false;
}

/* 从加载器取入口。成功返回 0，失败写 why。 */
static int
vkn_loader_open(void)
{
   HMODULE lib;
   FARPROC proc;

   lib = LoadLibraryW(L"vulkan-1.dll");
   if (lib == NULL) {
      vkn_info("loader: LoadLibraryW(vulkan-1.dll) failed, GetLastError %lu",
               (unsigned long)GetLastError());
      return -1;
   }
   proc = GetProcAddress(lib, "vkGetInstanceProcAddr");
   if (proc == NULL) {
      vkn_info("loader: GetProcAddress(vkGetInstanceProcAddr) failed");
      return -1;
   }
   pfn_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)proc;
   VKN_GLOBAL(vkEnumerateInstanceVersion);
   VKN_GLOBAL(vkEnumerateInstanceExtensionProperties);
   VKN_GLOBAL(vkCreateInstance);
   if (pfn_vkCreateInstance == NULL || pfn_vkEnumerateInstanceExtensionProperties == NULL) {
      vkn_info("loader: global entry points missing");
      return -1;
   }
   return 0;
}

/* 建实例并取实例级入口。回 0 成功。 */
static int
vkn_instance_open(VknEnv *e, char *why, size_t cap)
{
   uint32_t loader_version = VK_API_VERSION_1_0;
   uint32_t app_version;
   uint32_t count = 0u;
   VkExtensionProperties *ext = NULL;
   const char *enabled[2];
   uint32_t enabled_count = 0u;
   VkApplicationInfo app;
   VkInstanceCreateInfo info;
   VkResult res;

   if (pfn_vkEnumerateInstanceVersion != NULL) {
      res = pfn_vkEnumerateInstanceVersion(&loader_version);
      if (res != VK_SUCCESS)
         loader_version = VK_API_VERSION_1_0;
   }
   app_version = loader_version >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : VK_API_VERSION_1_0;

   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.pApplicationName = "vkvenc";
   app.applicationVersion = 1u;
   app.pEngineName = "vkvenc";
   app.apiVersion = app_version;

   res = pfn_vkEnumerateInstanceExtensionProperties(NULL, &count, NULL);
   if (res == VK_SUCCESS && count != 0u) {
      ext = (VkExtensionProperties *)calloc(count, sizeof(ext[0]));
      if (ext == NULL) {
         snprintf(why, cap, "out of host memory for the instance extension list");
         return -1;
      }
      res = pfn_vkEnumerateInstanceExtensionProperties(NULL, &count, ext);
      if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
         free(ext);
         snprintf(why, cap, "vkEnumerateInstanceExtensionProperties returned %d", (int)res);
         return -1;
      }
   }

   e->inst_video_queue = vkn_ext_list_has(ext, count, VK_KHR_VIDEO_QUEUE_EXTENSION_NAME);
   e->inst_props2 = vkn_ext_list_has(ext, count, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
   if (e->inst_video_queue)
      enabled[enabled_count++] = VK_KHR_VIDEO_QUEUE_EXTENSION_NAME;
   if (e->inst_props2)
      enabled[enabled_count++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
   free(ext);

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   info.pApplicationInfo = &app;
   info.enabledExtensionCount = enabled_count;
   info.ppEnabledExtensionNames = enabled;
   res = pfn_vkCreateInstance(&info, NULL, &e->instance);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateInstance(apiVersion %u) returned %d",
               (unsigned)app_version, (int)res);
      return -1;
   }

   VKN_LOAD_INST(vkDestroyInstance);
   VKN_LOAD_INST(vkGetDeviceProcAddr);
   VKN_LOAD_INST(vkEnumeratePhysicalDevices);
   VKN_LOAD_INST(vkGetPhysicalDeviceProperties);
   VKN_LOAD_INST(vkGetPhysicalDeviceFeatures2);
   VKN_LOAD_INST(vkGetPhysicalDeviceQueueFamilyProperties);
   VKN_LOAD_INST(vkGetPhysicalDeviceQueueFamilyProperties2);
   VKN_LOAD_INST(vkGetPhysicalDeviceMemoryProperties);
   VKN_LOAD_INST(vkEnumerateDeviceExtensionProperties);
   VKN_LOAD_INST(vkGetPhysicalDeviceVideoCapabilitiesKHR);
   VKN_LOAD_INST(vkGetPhysicalDeviceVideoFormatPropertiesKHR);
   VKN_LOAD_INST(vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR);
   VKN_LOAD_INST(vkCreateDevice);

   if (pfn_vkDestroyInstance == NULL || pfn_vkGetDeviceProcAddr == NULL ||
       pfn_vkEnumeratePhysicalDevices == NULL || pfn_vkGetPhysicalDeviceProperties == NULL ||
       pfn_vkGetPhysicalDeviceMemoryProperties == NULL ||
       pfn_vkEnumerateDeviceExtensionProperties == NULL) {
      snprintf(why, cap, "instance entry points are missing");
      return -1;
   }
   return 0;
}

/* 按 -any 或适配器名选一台物理设备，并收集编码扩展与队列族。 */
static int
vkn_physical_open(VknEnv *e, bool any, char *why, size_t cap)
{
   uint32_t count = 0u;
   VkPhysicalDevice *devices = NULL;
   VkResult res;
   uint32_t i;
   uint32_t chosen = VKN_NO_FAMILY;
   VkPhysicalDeviceProperties props;
   uint32_t ext_count = 0u;
   VkExtensionProperties *ext = NULL;

   res = pfn_vkEnumeratePhysicalDevices(e->instance, &count, NULL);
   if (res != VK_SUCCESS || count == 0u) {
      snprintf(why, cap, "vkEnumeratePhysicalDevices returned %d with %u device(s)",
               (int)res, (unsigned)count);
      return -1;
   }
   devices = (VkPhysicalDevice *)calloc(count, sizeof(devices[0]));
   if (devices == NULL) {
      snprintf(why, cap, "out of host memory for the physical device list");
      return -1;
   }
   res = pfn_vkEnumeratePhysicalDevices(e->instance, &count, devices);
   if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
      free(devices);
      snprintf(why, cap, "vkEnumeratePhysicalDevices(2) returned %d", (int)res);
      return -1;
   }

   for (i = 0u; i < count; i++) {
      memset(&props, 0, sizeof(props));
      pfn_vkGetPhysicalDeviceProperties(devices[i], &props);
      vkn_info("device %u: \"%s\" api %u.%u vendor 0x%x", (unsigned)i, props.deviceName,
               (unsigned)VK_VERSION_MAJOR(props.apiVersion),
               (unsigned)VK_VERSION_MINOR(props.apiVersion), (unsigned)props.vendorID);
      if (chosen == VKN_NO_FAMILY) {
         if (any || vkn_contains_ci(props.deviceName, "Mali") ||
             vkn_contains_ci(props.deviceName, "RK3588"))
            chosen = i;
      }
   }

   if (chosen == VKN_NO_FAMILY) {
      free(devices);
      snprintf(why, cap,
               "no physical device name contains Mali or RK3588; pass -any to pick "
               "any device");
      return -1;
   }

   e->phys = devices[chosen];
   memset(&props, 0, sizeof(props));
   pfn_vkGetPhysicalDeviceProperties(e->phys, &props);
   snprintf(e->device_name, sizeof(e->device_name), "%s", props.deviceName);
   e->foreign = any && !vkn_contains_ci(e->device_name, "Mali") &&
                !vkn_contains_ci(e->device_name, "RK3588");
   e->api_version = props.apiVersion;
   free(devices);

   pfn_vkGetPhysicalDeviceMemoryProperties(e->phys, &e->mem);

   res = pfn_vkEnumerateDeviceExtensionProperties(e->phys, NULL, &ext_count, NULL);
   if (res == VK_SUCCESS && ext_count != 0u) {
      ext = (VkExtensionProperties *)calloc(ext_count, sizeof(ext[0]));
      if (ext != NULL) {
         res = pfn_vkEnumerateDeviceExtensionProperties(e->phys, NULL, &ext_count, ext);
         if (res != VK_SUCCESS && res != VK_INCOMPLETE)
            ext_count = 0u;
      } else {
         ext_count = 0u;
      }
   } else {
      ext_count = 0u;
   }
   e->dev_video_queue = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_QUEUE_EXTENSION_NAME);
   e->dev_encode_queue = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_ENCODE_QUEUE_EXTENSION_NAME);
   e->dev_encode_h264 = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_ENCODE_H264_EXTENSION_NAME);
   e->dev_encode_h265 = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_ENCODE_H265_EXTENSION_NAME);
   e->dev_maint1 = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME);
   e->dev_maint2 = vkn_ext_list_has(ext, ext_count, VK_KHR_VIDEO_MAINTENANCE_2_EXTENSION_NAME);
   e->dev_sync2 = vkn_ext_list_has(ext, ext_count, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
   free(ext);

   /* 队列族：图形族取第一条带 GRAPHICS 的（3D 队列写输入）；编码族取第一条带
    * VIDEO_ENCODE 的，操作位按那一条报出的编码格式。 */
   e->graphics_family = VKN_NO_FAMILY;
   e->encode_family = VKN_NO_FAMILY;
   if (pfn_vkGetPhysicalDeviceQueueFamilyProperties2 != NULL &&
       e->api_version >= VK_API_VERSION_1_1) {
      uint32_t fam_count = 0u;
      VkQueueFamilyProperties2 *fams = NULL;
      VkQueueFamilyVideoPropertiesKHR *vid = NULL;
      VkQueueFamilyQueryResultStatusPropertiesKHR *qs = NULL;

      pfn_vkGetPhysicalDeviceQueueFamilyProperties2(e->phys, &fam_count, NULL);
      if (fam_count != 0u) {
         fams = (VkQueueFamilyProperties2 *)calloc(fam_count, sizeof(fams[0]));
         vid = (VkQueueFamilyVideoPropertiesKHR *)calloc(fam_count, sizeof(vid[0]));
         qs = (VkQueueFamilyQueryResultStatusPropertiesKHR *)calloc(fam_count, sizeof(qs[0]));
         if (fams != NULL && vid != NULL && qs != NULL) {
            for (i = 0u; i < fam_count; i++) {
               fams[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_PROPERTIES_2;
               fams[i].pNext = &vid[i];
               vid[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_VIDEO_PROPERTIES_KHR;
               vid[i].pNext = &qs[i];
               qs[i].sType = VK_STRUCTURE_TYPE_QUEUE_FAMILY_QUERY_RESULT_STATUS_PROPERTIES_KHR;
            }
            pfn_vkGetPhysicalDeviceQueueFamilyProperties2(e->phys, &fam_count, fams);
            for (i = 0u; i < fam_count; i++) {
               VkQueueFamilyProperties *p = &fams[i].queueFamilyProperties;
               VkVideoCodecOperationFlagsKHR ops = vid[i].videoCodecOperations;

               vkn_info("queue family %u: flags 0x%x count %u videoOps 0x%x queryStatus %u",
                        (unsigned)i, (unsigned)p->queueFlags, (unsigned)p->queueCount,
                        (unsigned)ops, (unsigned)qs[i].queryResultStatusSupport);
               if (e->graphics_family == VKN_NO_FAMILY &&
                   (p->queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u)
                  e->graphics_family = i;
               if (e->encode_family == VKN_NO_FAMILY &&
                   (p->queueFlags & VK_QUEUE_VIDEO_ENCODE_BIT_KHR) != 0u) {
                  e->encode_family = i;
                  e->has_encode_family = true;
                  e->encode_query_status = qs[i].queryResultStatusSupport != 0u;
                  e->has_enc_h264 =
                     (ops & VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR) != 0u;
                  e->has_enc_h265 =
                     (ops & VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR) != 0u;
               }
            }
         }
         free(qs);
         free(vid);
         free(fams);
      }
   } else {
      uint32_t fam_count = 0u;
      VkQueueFamilyProperties *fams;

      pfn_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &fam_count, NULL);
      fams = (VkQueueFamilyProperties *)calloc(fam_count, sizeof(fams[0]));
      if (fams != NULL) {
         pfn_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &fam_count, fams);
         for (i = 0u; i < fam_count; i++) {
            if (e->graphics_family == VKN_NO_FAMILY &&
                (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u)
               e->graphics_family = i;
            if (e->encode_family == VKN_NO_FAMILY &&
                (fams[i].queueFlags & VK_QUEUE_VIDEO_ENCODE_BIT_KHR) != 0u) {
               e->encode_family = i;
               e->has_encode_family = true;
               e->has_enc_h264 = true;
               e->has_enc_h265 = true;
            }
         }
         free(fams);
      }
   }

   if (!e->has_encode_family) {
      e->has_enc_h264 = false;
      e->has_enc_h265 = false;
   }
   return 0;
}

/* 特性链的追加：pNext 都是 void*，这里按 VkBaseOutStructure 串起来。 */
static void
vkn_chain_append(VkBaseOutStructure **tail, VkBaseOutStructure *add)
{
   (*tail)->pNext = add;
   *tail = add;
}

/* 建设备并取设备级入口。编码扩展与同步 2 按设备报出的能力打开。 */
static int
vkn_device_open(VknEnv *e, char *why, size_t cap)
{
   VkPhysicalDeviceSynchronization2Features fs2;
   VkPhysicalDeviceVideoMaintenance1FeaturesKHR fm1;
   VkPhysicalDeviceVideoMaintenance2FeaturesKHR fm2;
   VkPhysicalDeviceVulkan12Features f12;
   VkPhysicalDeviceFeatures2 f2;
   VkBaseOutStructure *tail;
   VkQueueFamilyProperties fams[64];
   uint32_t fam_count = 64u;
   float priority = 1.0f;
   VkDeviceQueueCreateInfo queues[2];
   uint32_t queue_count = 0u;
   const char *exts[8];
   uint32_t ext_count = 0u;
   VkDeviceCreateInfo info;
   VkResult res;

   memset(&fs2, 0, sizeof(fs2));
   memset(&fm1, 0, sizeof(fm1));
   memset(&fm2, 0, sizeof(fm2));
   memset(&f12, 0, sizeof(f12));
   memset(&f2, 0, sizeof(f2));
   fs2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
   fm1.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_1_FEATURES_KHR;
   fm2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_2_FEATURES_KHR;
   f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

   if (pfn_vkGetPhysicalDeviceFeatures2 == NULL || e->api_version < VK_API_VERSION_1_1) {
      snprintf(why, cap, "vkGetPhysicalDeviceFeatures2 is not available on api %u.%u",
               (unsigned)VK_VERSION_MAJOR(e->api_version),
               (unsigned)VK_VERSION_MINOR(e->api_version));
      return -1;
   }

   tail = (VkBaseOutStructure *)&f2;
   if (e->dev_sync2 || e->api_version >= VK_API_VERSION_1_3)
      vkn_chain_append(&tail, (VkBaseOutStructure *)&fs2);
   if (e->dev_maint1)
      vkn_chain_append(&tail, (VkBaseOutStructure *)&fm1);
   if (e->dev_maint2)
      vkn_chain_append(&tail, (VkBaseOutStructure *)&fm2);
   /* 时间线信号量是 1.2 的核心特性（-sync 用）；实例的 api 低于 1.2 时不放进链里。 */
   if (e->api_version >= VK_API_VERSION_1_2)
      vkn_chain_append(&tail, (VkBaseOutStructure *)&f12);
   pfn_vkGetPhysicalDeviceFeatures2(e->phys, &f2);

   e->sync2_enabled = fs2.synchronization2 != 0u;
   e->dev_timeline = e->api_version >= VK_API_VERSION_1_2 && f12.timelineSemaphore != 0u;

   /* 有的驱动把 VK_KHR_video_queue 当设备扩展报出，实例扩展列表里没有它；设备扩展
    * 里有它时一并打开，否则会话等入口取不到。 */
   if (e->dev_video_queue)
      exts[ext_count++] = VK_KHR_VIDEO_QUEUE_EXTENSION_NAME;
   if (e->dev_encode_queue)
      exts[ext_count++] = VK_KHR_VIDEO_ENCODE_QUEUE_EXTENSION_NAME;
   if (e->dev_encode_h264)
      exts[ext_count++] = VK_KHR_VIDEO_ENCODE_H264_EXTENSION_NAME;
   if (e->dev_encode_h265)
      exts[ext_count++] = VK_KHR_VIDEO_ENCODE_H265_EXTENSION_NAME;
   if (e->dev_maint1)
      exts[ext_count++] = VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME;
   if (e->dev_maint2)
      exts[ext_count++] = VK_KHR_VIDEO_MAINTENANCE_2_EXTENSION_NAME;
   if (e->dev_sync2 && e->api_version < VK_API_VERSION_1_3)
      exts[ext_count++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;

   pfn_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &fam_count, fams);
   if (fam_count > VKN_COUNT_OF(fams))
      fam_count = (uint32_t)VKN_COUNT_OF(fams);

   if (e->graphics_family != VKN_NO_FAMILY && e->graphics_family < fam_count &&
       fams[e->graphics_family].queueCount != 0u) {
      memset(&queues[queue_count], 0, sizeof(queues[queue_count]));
      queues[queue_count].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queues[queue_count].queueFamilyIndex = e->graphics_family;
      queues[queue_count].queueCount = 1u;
      queues[queue_count].pQueuePriorities = &priority;
      queue_count++;
   }
   if (e->has_encode_family && e->encode_family < fam_count &&
       fams[e->encode_family].queueCount != 0u &&
       e->encode_family != e->graphics_family) {
      memset(&queues[queue_count], 0, sizeof(queues[queue_count]));
      queues[queue_count].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queues[queue_count].queueFamilyIndex = e->encode_family;
      queues[queue_count].queueCount = 1u;
      queues[queue_count].pQueuePriorities = &priority;
      queue_count++;
   }
   if (queue_count == 0u) {
      snprintf(why, cap, "no graphics or video encode queue family on this device");
      return -1;
   }

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   info.pNext = &f2;
   info.queueCreateInfoCount = queue_count;
   info.pQueueCreateInfos = queues;
   info.enabledExtensionCount = ext_count;
   info.ppEnabledExtensionNames = exts;
   res = pfn_vkCreateDevice(e->phys, &info, NULL, &e->device);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateDevice returned %d (extensions %u)", (int)res,
               (unsigned)ext_count);
      return -1;
   }
   e->device_created = true;

   VKN_LOAD_DEV(vkDestroyDevice);
   VKN_LOAD_DEV(vkGetDeviceQueue);
   VKN_LOAD_DEV(vkQueueSubmit);
   VKN_LOAD_DEV(vkQueueWaitIdle);
   VKN_LOAD_DEV(vkDeviceWaitIdle);
   VKN_LOAD_DEV(vkCreateVideoSessionKHR);
   VKN_LOAD_DEV(vkDestroyVideoSessionKHR);
   VKN_LOAD_DEV(vkGetVideoSessionMemoryRequirementsKHR);
   VKN_LOAD_DEV(vkBindVideoSessionMemoryKHR);
   VKN_LOAD_DEV(vkCreateVideoSessionParametersKHR);
   VKN_LOAD_DEV(vkDestroyVideoSessionParametersKHR);
   VKN_LOAD_DEV(vkGetEncodedVideoSessionParametersKHR);
   VKN_LOAD_DEV(vkCreateBuffer);
   VKN_LOAD_DEV(vkDestroyBuffer);
   VKN_LOAD_DEV(vkGetBufferMemoryRequirements);
   VKN_LOAD_DEV(vkBindBufferMemory);
   VKN_LOAD_DEV(vkCreateImage);
   VKN_LOAD_DEV(vkDestroyImage);
   VKN_LOAD_DEV(vkGetImageMemoryRequirements);
   VKN_LOAD_DEV(vkBindImageMemory);
   VKN_LOAD_DEV(vkCreateImageView);
   VKN_LOAD_DEV(vkDestroyImageView);
   VKN_LOAD_DEV(vkAllocateMemory);
   VKN_LOAD_DEV(vkFreeMemory);
   VKN_LOAD_DEV(vkMapMemory);
   VKN_LOAD_DEV(vkUnmapMemory);
   VKN_LOAD_DEV(vkCreateCommandPool);
   VKN_LOAD_DEV(vkDestroyCommandPool);
   VKN_LOAD_DEV(vkAllocateCommandBuffers);
   VKN_LOAD_DEV(vkFreeCommandBuffers);
   VKN_LOAD_DEV(vkBeginCommandBuffer);
   VKN_LOAD_DEV(vkEndCommandBuffer);
   VKN_LOAD_DEV(vkCmdBeginVideoCodingKHR);
   VKN_LOAD_DEV(vkCmdEndVideoCodingKHR);
   VKN_LOAD_DEV(vkCmdControlVideoCodingKHR);
   VKN_LOAD_DEV(vkCmdEncodeVideoKHR);
   VKN_LOAD_DEV(vkCmdPipelineBarrier2);
   VKN_LOAD_DEV(vkCmdCopyBufferToImage);
   VKN_LOAD_DEV(vkCmdFillBuffer);
   VKN_LOAD_DEV(vkCmdCopyBuffer);
   VKN_LOAD_DEV(vkCmdBeginQuery);
   VKN_LOAD_DEV(vkCmdEndQuery);
   VKN_LOAD_DEV(vkCmdResetQueryPool);
   VKN_LOAD_DEV(vkCreateFence);
   VKN_LOAD_DEV(vkDestroyFence);
   VKN_LOAD_DEV(vkWaitForFences);
   VKN_LOAD_DEV(vkCreateSemaphore);
   VKN_LOAD_DEV(vkDestroySemaphore);
   VKN_LOAD_DEV(vkGetSemaphoreCounterValue);
   VKN_LOAD_DEV(vkWaitSemaphores);
   VKN_LOAD_DEV(vkCreateQueryPool);
   VKN_LOAD_DEV(vkDestroyQueryPool);
   VKN_LOAD_DEV(vkGetQueryPoolResults);

   /* 时间线信号量的入口在 1.2 的核心是 vkWaitSemaphores；扩展档的 KHR 别名在两种
    * 下都可能存在，按次序取。 */
   if (pfn_vkGetSemaphoreCounterValue == NULL)
      pfn_vkGetSemaphoreCounterValue = (PFN_vkGetSemaphoreCounterValue)(void *)
         pfn_vkGetDeviceProcAddr(e->device, "vkGetSemaphoreCounterValueKHR");
   if (pfn_vkWaitSemaphores == NULL)
      pfn_vkWaitSemaphores = (PFN_vkWaitSemaphores)(void *)pfn_vkGetDeviceProcAddr(
         e->device, "vkWaitSemaphoresKHR");

   if (e->graphics_family != VKN_NO_FAMILY)
      pfn_vkGetDeviceQueue(e->device, e->graphics_family, 0u, &e->gfx_queue);
   if (e->has_encode_family)
      pfn_vkGetDeviceQueue(e->device, e->encode_family, 0u, &e->enc_queue);

   /* 编码的入口缺一个就不能用编码族：按没有编码处理，而不是调用空指针。 */
   if (pfn_vkCreateVideoSessionKHR == NULL || pfn_vkDestroyVideoSessionKHR == NULL ||
       pfn_vkGetVideoSessionMemoryRequirementsKHR == NULL ||
       pfn_vkBindVideoSessionMemoryKHR == NULL ||
       pfn_vkCreateVideoSessionParametersKHR == NULL ||
       pfn_vkDestroyVideoSessionParametersKHR == NULL ||
       pfn_vkGetEncodedVideoSessionParametersKHR == NULL ||
       pfn_vkCmdBeginVideoCodingKHR == NULL || pfn_vkCmdEndVideoCodingKHR == NULL ||
       pfn_vkCmdControlVideoCodingKHR == NULL || pfn_vkCmdEncodeVideoKHR == NULL ||
       pfn_vkCreateQueryPool == NULL || pfn_vkGetQueryPoolResults == NULL) {
      vkn_info("video encode entry points are missing: session=%d memory=%d bind=%d "
               "parameters=%d getEncoded=%d begin=%d end=%d control=%d encode=%d "
               "query=%d",
               (int)(pfn_vkCreateVideoSessionKHR != NULL),
               (int)(pfn_vkGetVideoSessionMemoryRequirementsKHR != NULL),
               (int)(pfn_vkBindVideoSessionMemoryKHR != NULL),
               (int)(pfn_vkCreateVideoSessionParametersKHR != NULL),
               (int)(pfn_vkGetEncodedVideoSessionParametersKHR != NULL),
               (int)(pfn_vkCmdBeginVideoCodingKHR != NULL),
               (int)(pfn_vkCmdEndVideoCodingKHR != NULL),
               (int)(pfn_vkCmdControlVideoCodingKHR != NULL),
               (int)(pfn_vkCmdEncodeVideoKHR != NULL),
               (int)(pfn_vkCreateQueryPool != NULL && pfn_vkGetQueryPoolResults != NULL));
      e->has_encode_family = false;
      e->has_enc_h264 = false;
      e->has_enc_h265 = false;
      e->enc_queue = VK_NULL_HANDLE;
   }

   if (pfn_vkDestroyDevice == NULL || pfn_vkGetDeviceQueue == NULL ||
       pfn_vkQueueSubmit == NULL || pfn_vkQueueWaitIdle == NULL ||
       pfn_vkDeviceWaitIdle == NULL || pfn_vkCreateCommandPool == NULL ||
       pfn_vkAllocateCommandBuffers == NULL || pfn_vkBeginCommandBuffer == NULL ||
       pfn_vkEndCommandBuffer == NULL || pfn_vkCreateFence == NULL ||
       pfn_vkWaitForFences == NULL || pfn_vkCreateBuffer == NULL ||
       pfn_vkAllocateMemory == NULL || pfn_vkCreateImage == NULL ||
       pfn_vkCmdPipelineBarrier2 == NULL) {
      snprintf(why, cap, "device entry points are missing");
      return -1;
   }
   return 0;
}

static void
vkn_env_close(VknEnv *e)
{
   if (e->device_created) {
      pfn_vkDestroyDevice(e->device, NULL);
      e->device_created = false;
   }
   if (e->instance != VK_NULL_HANDLE) {
      pfn_vkDestroyInstance(e->instance, NULL);
      e->instance = VK_NULL_HANDLE;
   }
}

/* --------------------------------------------------------------- */
/* 4. 能力、格式与质量级别                                          */
/* --------------------------------------------------------------- */

typedef struct {
   VkVideoProfileInfoKHR profile;
   VkVideoEncodeH264ProfileInfoKHR h264;
} VknH264Chain;

typedef struct {
   VkVideoProfileInfoKHR profile;
   VkVideoEncodeH265ProfileInfoKHR h265;
} VknH265Chain;

static void
vkn_h264_chain(VknH264Chain *c, StdVideoH264ProfileIdc profile)
{
   memset(c, 0, sizeof(c[0]));
   c->h264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PROFILE_INFO_KHR;
   c->h264.stdProfileIdc = profile;
   c->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   c->profile.pNext = &c->h264;
   c->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR;
   c->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   c->profile.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   c->profile.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
}

static void
vkn_h265_chain(VknH265Chain *c, StdVideoH265ProfileIdc profile)
{
   memset(c, 0, sizeof(c[0]));
   c->h265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_PROFILE_INFO_KHR;
   c->h265.stdProfileIdc = profile;
   c->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   c->profile.pNext = &c->h265;
   c->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_ENCODE_H265_BIT_KHR;
   c->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   c->profile.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   c->profile.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
}

typedef struct {
   bool ok;
   VkVideoCapabilitiesKHR caps;
   VkVideoEncodeCapabilitiesKHR enc;
   VkVideoEncodeH264CapabilitiesKHR h264;
} VknH264Caps;

typedef struct {
   bool ok;
   VkVideoCapabilitiesKHR caps;
   VkVideoEncodeCapabilitiesKHR enc;
   VkVideoEncodeH265CapabilitiesKHR h265;
} VknH265Caps;

/* H.264 的编码能力。成功回 VK_SUCCESS，其余错误码由调用方判 SKIP/FAIL。 */
static VkResult
vkn_h264_caps_query(VknEnv *e, StdVideoH264ProfileIdc profile, VknH264Caps *out,
                    char *why, size_t cap)
{
   VknH264Chain chain;
   VkResult res;

   memset(out, 0, sizeof(out[0]));
   if (pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR == NULL) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR is not available");
      return VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   vkn_h264_chain(&chain, profile);
   memset(&out->h264, 0, sizeof(out->h264));
   out->h264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_CAPABILITIES_KHR;
   memset(&out->enc, 0, sizeof(out->enc));
   out->enc.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR;
   out->enc.pNext = &out->h264;
   memset(&out->caps, 0, sizeof(out->caps));
   out->caps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
   out->caps.pNext = &out->enc;
   res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &chain.profile, &out->caps);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR returned %d", (int)res);
      return res;
   }
   out->ok = true;
   return VK_SUCCESS;
}

static VkResult
vkn_h265_caps_query(VknEnv *e, StdVideoH265ProfileIdc profile, VknH265Caps *out,
                    char *why, size_t cap)
{
   VknH265Chain chain;
   VkResult res;

   memset(out, 0, sizeof(out[0]));
   if (pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR == NULL) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR is not available");
      return VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   vkn_h265_chain(&chain, profile);
   memset(&out->h265, 0, sizeof(out->h265));
   out->h265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_CAPABILITIES_KHR;
   memset(&out->enc, 0, sizeof(out->enc));
   out->enc.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_CAPABILITIES_KHR;
   out->enc.pNext = &out->h265;
   memset(&out->caps, 0, sizeof(out->caps));
   out->caps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
   out->caps.pNext = &out->enc;
   res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &chain.profile, &out->caps);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR returned %d", (int)res);
      return res;
   }
   out->ok = true;
   return VK_SUCCESS;
}

/* 视频格式查询：profile_count 个 profile、给定的用途。成功回 0 并写第一项。 */
static int
vkn_format_query(VknEnv *e, const VkVideoProfileInfoKHR *profiles, uint32_t profile_count,
                 VkImageUsageFlags usage, VkVideoFormatPropertiesKHR *out, char *why,
                 size_t cap)
{
   VkVideoProfileListInfoKHR list;
   VkPhysicalDeviceVideoFormatInfoKHR finfo;
   VkVideoFormatPropertiesKHR props[4];
   uint32_t count = 0u;
   uint32_t i;
   VkResult res;

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = profile_count;
   list.pProfiles = profiles;
   memset(&finfo, 0, sizeof(finfo));
   finfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR;
   finfo.pNext = &list;
   finfo.imageUsage = usage;
   memset(props, 0, sizeof(props));
   for (i = 0u; i < VKN_COUNT_OF(props); i++)
      props[i].sType = VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR;
   count = (uint32_t)VKN_COUNT_OF(props);
   res = pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR(e->phys, &finfo, &count, props);
   if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoFormatPropertiesKHR returned %d", (int)res);
      return -1;
   }
   if (count == 0u) {
      snprintf(why, cap, "the driver reports no video format for usage 0x%x",
               (unsigned)usage);
      return -1;
   }
   out[0] = props[0];
   return 0;
}

/* --------------------------------------------------------------- */
/* 5. -caps                                                         */
/* --------------------------------------------------------------- */

/* 参考脚本与本包设计的期望值（编码库常量与 vk.xml 的位）。 */
#define EXP_H264_STD_SYNTAX_FLAGS 0x3fa38u
#define EXP_H265_STD_SYNTAX_FLAGS 0x1802u
#define EXP_H264_CAPS_FLAGS 0x40u
#define EXP_H265_CAPS_FLAGS 0x40u
#define EXP_ENCODE_FLAGS 0x3u
#define EXP_FEEDBACK_FLAGS 0x7u
#define EXP_RATE_CONTROL_MODES 0x7u
#define EXP_CTB_SIZES 0x4u
#define EXP_TRANSFORM_BLOCK_SIZES 0xfu
#define EXP_MAX_BITRATE 800000000ull

static void
vkn_caps_h264(VknEnv *e, VknChecks *c)
{
   VknH264Caps caps;
   char why[256];
   VkResult res;
   VkVideoFormatPropertiesKHR fmt;

   why[0] = '\0';
   res = vkn_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test("caps-h264", VKN_SKIP, "the H.264 encode profile is not reported (%s)", why);
      return;
   }
   if (!caps.ok) {
      vkn_test("caps-h264", VKN_FAIL, "the H.264 capabilities structure was not filled");
      return;
   }

   vkn_info("H.264 caps: dpb %u activeRefs %u extent %ux%u..%ux%u granularity %ux%u "
            "bitstreamAlign %llu/%llu level %d slices %u l0 %u/%u l1 %u temporal %u "
            "qp %d..%d stdFlags 0x%x stdSyntax 0x%x encFlags 0x%x rcModes 0x%x "
            "rcLayers %u maxBitrate %llu qualities %u feedback 0x%x header %s/%u",
            (unsigned)caps.caps.maxDpbSlots,
            (unsigned)caps.caps.maxActiveReferencePictures,
            (unsigned)caps.caps.minCodedExtent.width,
            (unsigned)caps.caps.minCodedExtent.height,
            (unsigned)caps.caps.maxCodedExtent.width,
            (unsigned)caps.caps.maxCodedExtent.height,
            (unsigned)caps.caps.pictureAccessGranularity.width,
            (unsigned)caps.caps.pictureAccessGranularity.height,
            (unsigned long long)caps.caps.minBitstreamBufferOffsetAlignment,
            (unsigned long long)caps.caps.minBitstreamBufferSizeAlignment,
            (int)caps.h264.maxLevelIdc, (unsigned)caps.h264.maxSliceCount,
            (unsigned)caps.h264.maxPPictureL0ReferenceCount,
            (unsigned)caps.h264.maxBPictureL0ReferenceCount,
            (unsigned)caps.h264.maxL1ReferenceCount,
            (unsigned)caps.h264.maxTemporalLayerCount, (int)caps.h264.minQp,
            (int)caps.h264.maxQp, (unsigned)caps.h264.flags,
            (unsigned)caps.h264.stdSyntaxFlags, (unsigned)caps.enc.flags,
            (unsigned)caps.enc.rateControlModes, (unsigned)caps.enc.maxRateControlLayers,
            (unsigned long long)caps.enc.maxBitrate,
            (unsigned)caps.enc.maxQualityLevels,
            (unsigned)caps.enc.supportedEncodeFeedbackFlags,
            caps.caps.stdHeaderVersion.extensionName,
            (unsigned)caps.caps.stdHeaderVersion.specVersion);

   if (e->foreign) {
      vkn_test("caps-h264", VKN_SKIP, "the device is not this driver; the values are "
               "printed and not compared");
      vkn_test("caps-h264-formats", VKN_SKIP, "the device is not this driver");
      vkn_test("caps-dpb-two-profiles", VKN_SKIP, "the device is not this driver");
      return;
   }

   vkn_expect(c, caps.caps.maxDpbSlots == VKN_MAX_DPB_SLOTS,
              "maxDpbSlots is %u, expected %u", (unsigned)caps.caps.maxDpbSlots,
              (unsigned)VKN_MAX_DPB_SLOTS);
   vkn_expect(c, caps.caps.maxActiveReferencePictures == 1u,
              "maxActiveReferencePictures is %u, expected 1",
              (unsigned)caps.caps.maxActiveReferencePictures);
   vkn_expect(c, caps.caps.minCodedExtent.width == 64u && caps.caps.minCodedExtent.height == 64u,
              "minCodedExtent is %ux%u, expected 64x64",
              (unsigned)caps.caps.minCodedExtent.width,
              (unsigned)caps.caps.minCodedExtent.height);
   vkn_expect(c, caps.caps.maxCodedExtent.width == 4096u &&
                 caps.caps.maxCodedExtent.height == 2304u,
              "maxCodedExtent is %ux%u, expected 4096x2304",
              (unsigned)caps.caps.maxCodedExtent.width,
              (unsigned)caps.caps.maxCodedExtent.height);
   vkn_expect(c, caps.caps.pictureAccessGranularity.width == 16u &&
                 caps.caps.pictureAccessGranularity.height == 16u,
              "pictureAccessGranularity is %ux%u, expected 16x16",
              (unsigned)caps.caps.pictureAccessGranularity.width,
              (unsigned)caps.caps.pictureAccessGranularity.height);
   vkn_expect(c, caps.caps.minBitstreamBufferOffsetAlignment == 8u &&
                 caps.caps.minBitstreamBufferSizeAlignment == 8u,
              "bitstream alignments are %llu/%llu, expected 8/8",
              (unsigned long long)caps.caps.minBitstreamBufferOffsetAlignment,
              (unsigned long long)caps.caps.minBitstreamBufferSizeAlignment);
   vkn_expect(c, (uint32_t)caps.h264.maxLevelIdc == (uint32_t)STD_VIDEO_H264_LEVEL_IDC_5_2,
              "maxLevelIdc is %d, expected 5.2 (15)", (int)caps.h264.maxLevelIdc);
   vkn_expect(c, caps.h264.maxSliceCount == 1u, "maxSliceCount is %u, expected 1",
              (unsigned)caps.h264.maxSliceCount);
   vkn_expect(c, caps.h264.maxPPictureL0ReferenceCount == 1u,
              "maxPPictureL0ReferenceCount is %u, expected 1",
              (unsigned)caps.h264.maxPPictureL0ReferenceCount);
   vkn_expect(c, caps.h264.maxBPictureL0ReferenceCount == 0u &&
                 caps.h264.maxL1ReferenceCount == 0u,
              "B/L1 reference counts are %u/%u, expected 0/0",
              (unsigned)caps.h264.maxBPictureL0ReferenceCount,
              (unsigned)caps.h264.maxL1ReferenceCount);
   vkn_expect(c, caps.h264.maxTemporalLayerCount == 1u,
              "maxTemporalLayerCount is %u, expected 1",
              (unsigned)caps.h264.maxTemporalLayerCount);
   vkn_expect(c, caps.h264.minQp == 0 && caps.h264.maxQp == 51,
              "QP range is %d..%d, expected 0..51", (int)caps.h264.minQp,
              (int)caps.h264.maxQp);
   vkn_expect(c, (uint32_t)caps.h264.flags == EXP_H264_CAPS_FLAGS,
              "H.264 capability flags are 0x%x, expected 0x%x",
              (unsigned)caps.h264.flags, (unsigned)EXP_H264_CAPS_FLAGS);
   vkn_expect(c, caps.h264.stdSyntaxFlags == EXP_H264_STD_SYNTAX_FLAGS,
              "H.264 stdSyntaxFlags is 0x%x, expected 0x%x",
              (unsigned)caps.h264.stdSyntaxFlags, (unsigned)EXP_H264_STD_SYNTAX_FLAGS);
   vkn_expect(c, caps.enc.flags == EXP_ENCODE_FLAGS,
              "encode flags are 0x%x, expected 0x%x", (unsigned)caps.enc.flags,
              (unsigned)EXP_ENCODE_FLAGS);
   vkn_expect(c, (uint32_t)caps.enc.rateControlModes == EXP_RATE_CONTROL_MODES,
              "rateControlModes are 0x%x, expected 0x%x",
              (unsigned)caps.enc.rateControlModes, (unsigned)EXP_RATE_CONTROL_MODES);
   vkn_expect(c, caps.enc.maxRateControlLayers == 1u,
              "maxRateControlLayers is %u, expected 1",
              (unsigned)caps.enc.maxRateControlLayers);
   vkn_expect(c, caps.enc.maxBitrate == EXP_MAX_BITRATE,
              "maxBitrate is %llu, expected %llu",
              (unsigned long long)caps.enc.maxBitrate,
              (unsigned long long)EXP_MAX_BITRATE);
   vkn_expect(c, caps.enc.maxQualityLevels == 1u, "maxQualityLevels is %u, expected 1",
              (unsigned)caps.enc.maxQualityLevels);
   vkn_expect(c, caps.enc.encodeInputPictureGranularity.width == 16u &&
                 caps.enc.encodeInputPictureGranularity.height == 16u,
              "encodeInputPictureGranularity is %ux%u, expected 16x16",
              (unsigned)caps.enc.encodeInputPictureGranularity.width,
              (unsigned)caps.enc.encodeInputPictureGranularity.height);
   vkn_expect(c, (uint32_t)caps.enc.supportedEncodeFeedbackFlags == EXP_FEEDBACK_FLAGS,
              "supportedEncodeFeedbackFlags is 0x%x, expected 0x%x",
              (unsigned)caps.enc.supportedEncodeFeedbackFlags,
              (unsigned)EXP_FEEDBACK_FLAGS);
   vkn_expect(c, strcmp(caps.caps.stdHeaderVersion.extensionName,
                        VK_STD_VULKAN_VIDEO_CODEC_H264_ENCODE_EXTENSION_NAME) == 0 &&
                 caps.caps.stdHeaderVersion.specVersion ==
                    VK_STD_VULKAN_VIDEO_CODEC_H264_ENCODE_SPEC_VERSION,
              "stdHeaderVersion is %s/%u", caps.caps.stdHeaderVersion.extensionName,
              (unsigned)caps.caps.stdHeaderVersion.specVersion);

   {
      VknH264Chain chain;
      char fwhy[256];

      vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);
      fwhy[0] = '\0';
      if (vkn_format_query(e, &chain.profile, 1u,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR, &fmt, fwhy,
                           sizeof(fwhy)) != 0) {
         vkn_expect(c, false, "encode source format: %s", fwhy);
      } else {
         vkn_info("H.264 encode source format: 0x%x flags 0x%x usage 0x%x tiling %d",
                  (unsigned)fmt.format, (unsigned)fmt.imageCreateFlags,
                  (unsigned)fmt.imageUsageFlags, (int)fmt.imageTiling);
         vkn_expect(c, fmt.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                    "the encode source format is 0x%x, expected NV12 (0x%x)",
                    (unsigned)fmt.format,
                    (unsigned)VK_FORMAT_G8_B8R8_2PLANE_420_UNORM);
         vkn_expect(c, fmt.imageTiling == VK_IMAGE_TILING_OPTIMAL,
                    "the encode source tiling is %d, expected OPTIMAL",
                    (int)fmt.imageTiling);
         vkn_expect(c, (fmt.imageCreateFlags &
                        VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR) != 0u,
                    "the encode source flags 0x%x lack VIDEO_PROFILE_INDEPENDENT",
                    (unsigned)fmt.imageCreateFlags);
         vkn_expect(c, (fmt.imageUsageFlags & VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR) != 0u,
                    "the encode source usage 0x%x lacks VIDEO_ENCODE_SRC",
                    (unsigned)fmt.imageUsageFlags);
      }
   }
   {
      VknH264Chain chain;
      char fwhy[256];

      vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);
      fwhy[0] = '\0';
      if (vkn_format_query(e, &chain.profile, 1u,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR, &fmt, fwhy,
                           sizeof(fwhy)) != 0) {
         vkn_test("caps-h264-formats", VKN_FAIL, "DPB: %s", fwhy);
      } else {
         vkn_info("H.264 DPB format: 0x%x flags 0x%x usage 0x%x", (unsigned)fmt.format,
                  (unsigned)fmt.imageCreateFlags, (unsigned)fmt.imageUsageFlags);
         vkn_expect(c, fmt.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                    "the DPB format is 0x%x, expected NV12", (unsigned)fmt.format);
         vkn_expect(c, fmt.imageUsageFlags == VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                    "the DPB usage is 0x%x, expected only VIDEO_ENCODE_DPB",
                    (unsigned)fmt.imageUsageFlags);
         vkn_expect(c, (fmt.imageCreateFlags &
                        VK_IMAGE_CREATE_VIDEO_PROFILE_INDEPENDENT_BIT_KHR) == 0u,
                    "the DPB flags 0x%x must not carry VIDEO_PROFILE_INDEPENDENT",
                    (unsigned)fmt.imageCreateFlags);
         vkn_expect(c, (fmt.imageCreateFlags & VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT) != 0u &&
                       (fmt.imageCreateFlags & VK_IMAGE_CREATE_EXTENDED_USAGE_BIT) != 0u,
                    "the DPB flags 0x%x lack MUTABLE_FORMAT|EXTENDED_USAGE",
                    (unsigned)fmt.imageCreateFlags);
         vkn_test("caps-h264-formats", c->fails == 0u ? VKN_PASS : VKN_FAIL,
                  "encodeSource=NV12 DPB=NV12 (0x%x usage 0x%x)",
                  (unsigned)fmt.imageCreateFlags, (unsigned)fmt.imageUsageFlags);
      }

      /* 两个编码 profile 同时请求 DPB：布局按单一编码格式算，回 0 个格式。 */
      {
         VkVideoProfileInfoKHR two[2];
         VknH264Chain h264c;
         VknH265Chain h265c;
         VkVideoFormatPropertiesKHR out2;
         char w2[256];

         vkn_h264_chain(&h264c, STD_VIDEO_H264_PROFILE_IDC_HIGH);
         vkn_h265_chain(&h265c, STD_VIDEO_H265_PROFILE_IDC_MAIN);
         two[0] = h264c.profile;
         two[1] = h265c.profile;
         w2[0] = '\0';
         if (vkn_format_query(e, two, 2u, VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR, &out2,
                              w2, sizeof(w2)) != 0)
            vkn_test("caps-dpb-two-profiles", VKN_PASS,
                     "two encode profiles report no DPB format (%s)", w2);
         else
            vkn_test("caps-dpb-two-profiles", VKN_FAIL,
                     "two encode profiles report a DPB format 0x%x",
                     (unsigned)out2.format);
      }
   }

   vkn_test_fails("caps-h264", c);
}

static void
vkn_caps_h265(VknEnv *e, VknChecks *c)
{
   VknH265Caps caps;
   char why[256];
   VkResult res;

   why[0] = '\0';
   res = vkn_h265_caps_query(e, STD_VIDEO_H265_PROFILE_IDC_MAIN, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test("caps-h265", VKN_SKIP, "the H.265 encode profile is not reported (%s)", why);
      return;
   }
   if (!caps.ok) {
      vkn_test("caps-h265", VKN_FAIL, "the H.265 capabilities structure was not filled");
      return;
   }

   vkn_info("H.265 caps: dpb %u activeRefs %u granularity %ux%u level %d segments %u "
            "tiles %ux%u ctb 0x%x tb 0x%x l0 %u/%u l1 %u sublayers %u qp %d..%d "
            "stdFlags 0x%x stdSyntax 0x%x",
            (unsigned)caps.caps.maxDpbSlots,
            (unsigned)caps.caps.maxActiveReferencePictures,
            (unsigned)caps.caps.pictureAccessGranularity.width,
            (unsigned)caps.caps.pictureAccessGranularity.height,
            (int)caps.h265.maxLevelIdc,
            (unsigned)caps.h265.maxSliceSegmentCount,
            (unsigned)caps.h265.maxTiles.width, (unsigned)caps.h265.maxTiles.height,
            (unsigned)caps.h265.ctbSizes, (unsigned)caps.h265.transformBlockSizes,
            (unsigned)caps.h265.maxPPictureL0ReferenceCount,
            (unsigned)caps.h265.maxBPictureL0ReferenceCount,
            (unsigned)caps.h265.maxL1ReferenceCount,
            (unsigned)caps.h265.maxSubLayerCount, (int)caps.h265.minQp,
            (int)caps.h265.maxQp, (unsigned)caps.h265.flags,
            (unsigned)caps.h265.stdSyntaxFlags);

   if (e->foreign) {
      vkn_test("caps-h265", VKN_SKIP, "the device is not this driver; the values are "
               "printed and not compared");
      vkn_test("caps-h265-formats", VKN_SKIP, "the device is not this driver");
      return;
   }

   vkn_expect(c, caps.caps.maxDpbSlots == VKN_MAX_DPB_SLOTS,
              "maxDpbSlots is %u, expected %u", (unsigned)caps.caps.maxDpbSlots,
              (unsigned)VKN_MAX_DPB_SLOTS);
   vkn_expect(c, caps.caps.maxActiveReferencePictures == 1u,
              "maxActiveReferencePictures is %u, expected 1",
              (unsigned)caps.caps.maxActiveReferencePictures);
   vkn_expect(c, caps.caps.pictureAccessGranularity.width == 64u &&
                 caps.caps.pictureAccessGranularity.height == 64u,
              "pictureAccessGranularity is %ux%u, expected 64x64",
              (unsigned)caps.caps.pictureAccessGranularity.width,
              (unsigned)caps.caps.pictureAccessGranularity.height);
   vkn_expect(c, caps.caps.minCodedExtent.width == 64u && caps.caps.minCodedExtent.height == 64u,
              "minCodedExtent is %ux%u, expected 64x64",
              (unsigned)caps.caps.minCodedExtent.width,
              (unsigned)caps.caps.minCodedExtent.height);
   vkn_expect(c, caps.caps.maxCodedExtent.width == 4096u &&
                 caps.caps.maxCodedExtent.height == 2304u,
              "maxCodedExtent is %ux%u, expected 4096x2304",
              (unsigned)caps.caps.maxCodedExtent.width,
              (unsigned)caps.caps.maxCodedExtent.height);
   vkn_expect(c, (uint32_t)caps.h265.maxLevelIdc == (uint32_t)STD_VIDEO_H265_LEVEL_IDC_6_0,
              "maxLevelIdc is %d, expected 6.0 (10)", (int)caps.h265.maxLevelIdc);
   vkn_expect(c, caps.h265.maxSliceSegmentCount == 1u,
              "maxSliceSegmentCount is %u, expected 1",
              (unsigned)caps.h265.maxSliceSegmentCount);
   vkn_expect(c, caps.h265.maxTiles.width == 1u && caps.h265.maxTiles.height == 1u,
              "maxTiles is %ux%u, expected 1x1", (unsigned)caps.h265.maxTiles.width,
              (unsigned)caps.h265.maxTiles.height);
   vkn_expect(c, (uint32_t)caps.h265.ctbSizes == EXP_CTB_SIZES,
              "ctbSizes is 0x%x, expected 0x%x", (unsigned)caps.h265.ctbSizes,
              (unsigned)EXP_CTB_SIZES);
   vkn_expect(c, (uint32_t)caps.h265.transformBlockSizes == EXP_TRANSFORM_BLOCK_SIZES,
              "transformBlockSizes is 0x%x, expected 0x%x",
              (unsigned)caps.h265.transformBlockSizes,
              (unsigned)EXP_TRANSFORM_BLOCK_SIZES);
   vkn_expect(c, caps.h265.maxPPictureL0ReferenceCount == 1u &&
                 caps.h265.maxBPictureL0ReferenceCount == 0u &&
                 caps.h265.maxL1ReferenceCount == 0u,
              "reference counts are %u/%u/%u, expected 1/0/0",
              (unsigned)caps.h265.maxPPictureL0ReferenceCount,
              (unsigned)caps.h265.maxBPictureL0ReferenceCount,
              (unsigned)caps.h265.maxL1ReferenceCount);
   vkn_expect(c, caps.h265.maxSubLayerCount == 1u, "maxSubLayerCount is %u, expected 1",
              (unsigned)caps.h265.maxSubLayerCount);
   vkn_expect(c, caps.h265.minQp == 0 && caps.h265.maxQp == 51,
              "QP range is %d..%d, expected 0..51", (int)caps.h265.minQp,
              (int)caps.h265.maxQp);
   vkn_expect(c, (uint32_t)caps.h265.flags == EXP_H265_CAPS_FLAGS,
              "H.265 capability flags are 0x%x, expected 0x%x",
              (unsigned)caps.h265.flags, (unsigned)EXP_H265_CAPS_FLAGS);
   vkn_expect(c, caps.h265.stdSyntaxFlags == EXP_H265_STD_SYNTAX_FLAGS,
              "H.265 stdSyntaxFlags is 0x%x, expected 0x%x",
              (unsigned)caps.h265.stdSyntaxFlags, (unsigned)EXP_H265_STD_SYNTAX_FLAGS);
   vkn_expect(c, strcmp(caps.caps.stdHeaderVersion.extensionName,
                        VK_STD_VULKAN_VIDEO_CODEC_H265_ENCODE_EXTENSION_NAME) == 0 &&
                 caps.caps.stdHeaderVersion.specVersion ==
                    VK_STD_VULKAN_VIDEO_CODEC_H265_ENCODE_SPEC_VERSION,
              "stdHeaderVersion is %s/%u", caps.caps.stdHeaderVersion.extensionName,
              (unsigned)caps.caps.stdHeaderVersion.specVersion);

   {
      VknH265Chain chain;
      VkVideoFormatPropertiesKHR fmt;
      char fwhy[256];

      vkn_h265_chain(&chain, STD_VIDEO_H265_PROFILE_IDC_MAIN);
      fwhy[0] = '\0';
      if (vkn_format_query(e, &chain.profile, 1u,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR, &fmt, fwhy,
                           sizeof(fwhy)) != 0) {
         vkn_test("caps-h265-formats", VKN_FAIL, "encode source: %s", fwhy);
      } else {
         vkn_expect(c, fmt.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                    "the H.265 encode source format is 0x%x, expected NV12",
                    (unsigned)fmt.format);
         vkn_test("caps-h265-formats", c->fails == 0u ? VKN_PASS : VKN_FAIL,
                  "format=0x%x flags=0x%x", (unsigned)fmt.format,
                  (unsigned)fmt.imageCreateFlags);
      }
   }

   vkn_test_fails("caps-h265", c);
}

/* 质量级别属性：首选 DEFAULT、层数 0、GOP 与 IDR 周期 60、B 0、QP 26、L0 1、L1 0。 */
static void
vkn_caps_quality(VknEnv *e, bool h264, VknChecks *c)
{
   const char *name = h264 ? "caps-quality-h264" : "caps-quality-h265";
   VkPhysicalDeviceVideoEncodeQualityLevelInfoKHR info;
   VkVideoEncodeQualityLevelPropertiesKHR props;
   VkVideoEncodeH264QualityLevelPropertiesKHR q264;
   VkVideoEncodeH265QualityLevelPropertiesKHR q265;
   VkVideoProfileInfoKHR profile;
   VknH264Chain c264;
   VknH265Chain c265;
   VkResult res;

   if (pfn_vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR == NULL) {
      vkn_test(name, VKN_SKIP, "vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR "
               "is not available");
      return;
   }
   memset(&props, 0, sizeof(props));
   memset(&q264, 0, sizeof(q264));
   memset(&q265, 0, sizeof(q265));
   if (h264) {
      vkn_h264_chain(&c264, STD_VIDEO_H264_PROFILE_IDC_HIGH);
      profile = c264.profile;
      props.pNext = &q264;
      q264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_QUALITY_LEVEL_PROPERTIES_KHR;
   } else {
      vkn_h265_chain(&c265, STD_VIDEO_H265_PROFILE_IDC_MAIN);
      profile = c265.profile;
      props.pNext = &q265;
      q265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_QUALITY_LEVEL_PROPERTIES_KHR;
   }
   props.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_QUALITY_LEVEL_PROPERTIES_KHR;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_ENCODE_QUALITY_LEVEL_INFO_KHR;
   info.pVideoProfile = &profile;
   info.qualityLevel = 0u;
   res = pfn_vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR(e->phys, &info, &props);
   /* 先判设备来源再判返回码：外卡查不到质量级别是它自己的事，按 README 记 SKIP，
    * 不能因此让 -caps 退出码变成 1。 */
   if (e->foreign) {
      if (res != VK_SUCCESS)
         vkn_test(name, VKN_SKIP, "the device is not this driver; "
                  "vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR returned %d",
                  (int)res);
      else
         vkn_test(name, VKN_SKIP, "the device is not this driver; mode 0x%x layers %u",
                  (unsigned)props.preferredRateControlMode,
                  (unsigned)props.preferredRateControlLayerCount);
      return;
   }
   if (res != VK_SUCCESS) {
      vkn_test(name, VKN_FAIL, "vkGetPhysicalDeviceVideoEncodeQualityLevelPropertiesKHR"
               " returned %d", (int)res);
      return;
   }

   vkn_expect(c, props.preferredRateControlMode ==
                    VK_VIDEO_ENCODE_RATE_CONTROL_MODE_DEFAULT_KHR,
              "preferredRateControlMode is 0x%x, expected DEFAULT",
              (unsigned)props.preferredRateControlMode);
   vkn_expect(c, props.preferredRateControlLayerCount == 0u,
              "preferredRateControlLayerCount is %u, expected 0",
              (unsigned)props.preferredRateControlLayerCount);
   if (h264) {
      vkn_expect(c, q264.preferredGopFrameCount == 60u && q264.preferredIdrPeriod == 60u,
                 "gop/idr are %u/%u, expected 60/60",
                 (unsigned)q264.preferredGopFrameCount,
                 (unsigned)q264.preferredIdrPeriod);
      vkn_expect(c, q264.preferredConsecutiveBFrameCount == 0u,
                 "consecutiveBFrameCount is %u, expected 0",
                 (unsigned)q264.preferredConsecutiveBFrameCount);
      vkn_expect(c, q264.preferredTemporalLayerCount == 1u,
                 "preferredTemporalLayerCount is %u, expected 1",
                 (unsigned)q264.preferredTemporalLayerCount);
      vkn_expect(c, q264.preferredConstantQp.qpI == 26 && q264.preferredConstantQp.qpP == 26 &&
                    q264.preferredConstantQp.qpB == 26,
                 "constant QP is %d/%d/%d, expected 26/26/26",
                 (int)q264.preferredConstantQp.qpI, (int)q264.preferredConstantQp.qpP,
                 (int)q264.preferredConstantQp.qpB);
      vkn_expect(c, q264.preferredMaxL0ReferenceCount == 1u &&
                    q264.preferredMaxL1ReferenceCount == 0u,
                 "L0/L1 are %u/%u, expected 1/0",
                 (unsigned)q264.preferredMaxL0ReferenceCount,
                 (unsigned)q264.preferredMaxL1ReferenceCount);
      vkn_expect(c, q264.preferredStdEntropyCodingModeFlag != 0u,
                 "preferredStdEntropyCodingModeFlag is %u, expected CABAC",
                 (unsigned)q264.preferredStdEntropyCodingModeFlag);
   } else {
      vkn_expect(c, q265.preferredGopFrameCount == 60u && q265.preferredIdrPeriod == 60u,
                 "gop/idr are %u/%u, expected 60/60",
                 (unsigned)q265.preferredGopFrameCount,
                 (unsigned)q265.preferredIdrPeriod);
      vkn_expect(c, q265.preferredConsecutiveBFrameCount == 0u,
                 "consecutiveBFrameCount is %u, expected 0",
                 (unsigned)q265.preferredConsecutiveBFrameCount);
      vkn_expect(c, q265.preferredSubLayerCount == 1u,
                 "preferredSubLayerCount is %u, expected 1",
                 (unsigned)q265.preferredSubLayerCount);
      vkn_expect(c, q265.preferredConstantQp.qpI == 26 && q265.preferredConstantQp.qpP == 26 &&
                    q265.preferredConstantQp.qpB == 26,
                 "constant QP is %d/%d/%d, expected 26/26/26",
                 (int)q265.preferredConstantQp.qpI, (int)q265.preferredConstantQp.qpP,
                 (int)q265.preferredConstantQp.qpB);
      vkn_expect(c, q265.preferredMaxL0ReferenceCount == 1u &&
                    q265.preferredMaxL1ReferenceCount == 0u,
                 "L0/L1 are %u/%u, expected 1/0",
                 (unsigned)q265.preferredMaxL0ReferenceCount,
                 (unsigned)q265.preferredMaxL1ReferenceCount);
   }

   vkn_test_fails(name, c);
}

static void
vkn_test_caps(VknEnv *e)
{
   VknChecks c;

   if (!e->dev_encode_queue) {
      vkn_test("caps-extensions", VKN_SKIP,
               "the device does not expose VK_KHR_video_encode_queue");
   } else {
      vkn_test("caps-extensions", VKN_PASS,
               "video_encode_queue=%d encode_h264=%d encode_h265=%d "
               "maintenance1=%d maintenance2=%d sync2=%d (instance video_queue=%d)",
               (int)e->dev_encode_queue, (int)e->dev_encode_h264,
               (int)e->dev_encode_h265, (int)e->dev_maint1, (int)e->dev_maint2,
               (int)e->dev_sync2, (int)e->inst_video_queue);
   }

   if (!e->has_encode_family) {
      vkn_test("caps-encode-queue", VKN_SKIP,
               "no queue family reports VK_QUEUE_VIDEO_ENCODE_BIT_KHR");
   } else {
      vkn_test("caps-encode-queue", VKN_PASS,
               "queue family %u reports VIDEO_ENCODE with H.264=%d H.265=%d "
               "queryStatus=%d", (unsigned)e->encode_family, (int)e->has_enc_h264,
               (int)e->has_enc_h265, (int)e->encode_query_status);
   }

   if (!e->has_encode_family || !e->has_enc_h264) {
      vkn_test("caps-h264", VKN_SKIP, "the H.264 encode operation is not reported");
      vkn_test("caps-h264-formats", VKN_SKIP, "the H.264 encode operation is not reported");
   } else {
      memset(&c, 0, sizeof(c));
      vkn_caps_h264(e, &c);
   }

   if (!e->has_encode_family || !e->has_enc_h265) {
      vkn_test("caps-h265", VKN_SKIP, "the H.265 encode operation is not reported");
      vkn_test("caps-h265-formats", VKN_SKIP, "the H.265 encode operation is not reported");
   } else {
      memset(&c, 0, sizeof(c));
      vkn_caps_h265(e, &c);
   }

   if (e->has_enc_h264) {
      memset(&c, 0, sizeof(c));
      vkn_caps_quality(e, true, &c);
   } else {
      vkn_test("caps-quality-h264", VKN_SKIP, "the H.264 encode operation is not reported");
   }
   if (e->has_enc_h265) {
      memset(&c, 0, sizeof(c));
      vkn_caps_quality(e, false, &c);
   } else {
      vkn_test("caps-quality-h265", VKN_SKIP, "the H.265 encode operation is not reported");
   }
}

/* --------------------------------------------------------------- */
/* 6. 位读取器与 NAL 解析                                            */
/* --------------------------------------------------------------- */

typedef struct {
   const uint8_t *data;
   uint32_t bytes;
   uint32_t pos;
} VknBits;

static void
vkn_bits_init(VknBits *b, const uint8_t *data, uint32_t bytes)
{
   b->data = data;
   b->bytes = bytes;
   b->pos = 0u;
}

static bool
vkn_bits_u(VknBits *b, uint32_t n, uint32_t *out)
{
   uint32_t value = 0u;
   uint32_t i;

   if (n > 32u || b->pos + n > b->bytes * 8u)
      return false;
   for (i = 0u; i < n; i++) {
      const uint32_t bit = b->pos & 7u;
      const uint8_t byte = b->data[b->pos >> 3];

      value = (value << 1) | (uint32_t)((byte >> (7u - bit)) & 1u);
      b->pos++;
   }
   *out = value;
   return true;
}

static bool
vkn_bits_ue(VknBits *b, uint32_t *out)
{
   uint32_t zeros = 0u;
   uint32_t bit = 0u;
   uint32_t value;

   while (true) {
      if (!vkn_bits_u(b, 1u, &bit))
         return false;
      if (bit != 0u)
         break;
      zeros++;
      if (zeros > 31u)
         return false;
   }
   if (zeros == 0u) {
      *out = 0u;
      return true;
   }
   value = 0u;
   if (!vkn_bits_u(b, zeros, &value))
      return false;
   *out = ((1u << zeros) - 1u) + value;
   return true;
}

static bool
vkn_bits_se(VknBits *b, int32_t *out)
{
   uint32_t ue;

   if (!vkn_bits_ue(b, &ue))
      return false;
   if ((ue & 1u) != 0u)
      *out = (int32_t)((ue + 1u) / 2u);
   else
      *out = -(int32_t)(ue / 2u);
   return true;
}

/* 自检用的小位写入器：按 H.264 的定长与 ue 语法造测试码流。 */
typedef struct {
   uint8_t *data;
   uint32_t cap;  /* 字节 */
   uint32_t bits; /* 已写位数 */
} VknBitWriter;

static void
vkn_bw_init(VknBitWriter *w, uint8_t *data, uint32_t cap)
{
   memset(data, 0, cap);
   w->data = data;
   w->cap = cap;
   w->bits = 0u;
}

static void
vkn_bw_bit(VknBitWriter *w, uint32_t bit)
{
   if ((size_t)w->bits >= (size_t)w->cap * 8u)
      return;
   if (bit != 0u)
      w->data[w->bits >> 3] |= (uint8_t)(0x80u >> (w->bits & 7u));
   w->bits++;
}

static void
vkn_bw_u(VknBitWriter *w, uint32_t n, uint32_t value)
{
   uint32_t i;

   for (i = n; i > 0u; i--)
      vkn_bw_bit(w, (value >> (i - 1u)) & 1u);
}

static void
vkn_bw_ue(VknBitWriter *w, uint32_t value)
{
   uint32_t v = value + 1u;
   uint32_t zeros = 0u;
   uint32_t i;

   while (v > 1u) {
      v >>= 1u;
      zeros++;
   }
   for (i = 0u; i < zeros; i++)
      vkn_bw_bit(w, 0u);
   vkn_bw_u(w, zeros + 1u, value + 1u);
}

/* 去掉 NAL 载荷里的防竞争字节（00 00 03 → 00 00）。nal 指向 NAL 头字节；header_bytes
 * 是 NAL 头的长度（H.264 一位、H.265 两位），头之后才是 RBSP。nal 长度给的是整个 NAL。
 * 触到 out 的容量时回已复制的字节数（不是 0）：片头与参数集头都在前几十位，调用方
 * 只解析头部时不需要整个载荷；真实片有几十到几百 KB，固定容量若回 0 就会把每一帧
 * 都判成"解析不了"。 */
static uint32_t
vkn_nal_unescape(const uint8_t *nal, uint32_t bytes, uint8_t *out, uint32_t cap,
                 uint32_t header_bytes)
{
   uint32_t i;
   uint32_t n = 0u;
   uint32_t zeros = 0u;

   if (bytes < header_bytes)
      return 0u;
   for (i = header_bytes; i < bytes; i++) {
      const uint8_t v = nal[i];

      if (v == 0x03u && zeros >= 2u) {
         zeros = 0u;
         continue;
      }
      if (n >= cap)
         break;
      out[n++] = v;
      if (v == 0u)
         zeros++;
      else
         zeros = 0u;
   }
   return n;
}

/* 7.2 的 more_rbsp_data()：RBSP 里最后一个为 1 的位是 rbsp_stop_one_bit，当前位位置
 * 在它之前时后面还有数据。不是"至少还剩 8 位"——正好剩 8 位时 High profile 的
 * transform_8x8_mode_flag 等三项仍在（3 字节的 PPS 就是这一种）。 */
static bool
vkn_more_rbsp_data(const VknBits *b)
{
   uint32_t total = b->bytes * 8u;
   uint32_t pos = total;

   while (pos > 0u) {
      pos--;
      if (((b->data[pos >> 3] >> (7u - (pos & 7u))) & 1u) != 0u)
         return b->pos < pos;
   }
   return false;
}

/* 从 from 起找下一个起始码（00 00 01 或 00 00 00 01），回索引，没有回 n。 */
static uint32_t
vkn_scan_start(const uint8_t *p, uint32_t n, uint32_t from)
{
   uint32_t i;

   for (i = from; i + 3u <= n; i++) {
      if (p[i] != 0u || p[i + 1u] != 0u)
         continue;
      if (p[i + 2u] == 1u)
         return i;
      if (i + 4u <= n && p[i + 2u] == 0u && p[i + 3u] == 1u)
         return i;
   }
   return n;
}

/* 下一个 NAL：输入输出光标的偏移量，回 NAL 头的位置、字节数与类型。成功回 true。 */
static bool
vkn_next_nal(const uint8_t *data, uint32_t size, uint32_t *cursor,
             const uint8_t **nal, uint32_t *nal_bytes, uint32_t *nal_type)
{
   uint32_t sc;
   uint32_t start;
   uint32_t next;
   uint32_t len;

   sc = vkn_scan_start(data, size, *cursor);
   if (sc >= size)
      return false;
   start = sc + ((data[sc + 2u] == 1u) ? 3u : 4u);
   next = vkn_scan_start(data, size, start);
   len = next - start;
   while (len > 0u && data[start + len - 1u] == 0u)
      len--;
   if (len == 0u) {
      *cursor = next;
      return false;
   }
   *nal = data + start;
   *nal_bytes = len;
   *nal_type = (uint32_t)(data[start] & 0x1Fu);
   *cursor = next;
   return true;
}

typedef struct {
   bool ok;
   uint32_t profile_idc;
   uint32_t level_idc;
   uint32_t chroma_format_idc;
   uint32_t seq_parameter_set_id;
   uint32_t log2_max_frame_num_minus4;
   uint32_t pic_order_cnt_type;
   uint32_t log2_max_pic_order_cnt_lsb_minus4;
   uint32_t max_num_ref_frames;
   uint32_t pic_width_in_mbs_minus1;
   uint32_t pic_height_in_map_units_minus1;
   uint32_t frame_crop_right_offset;
   uint32_t frame_crop_bottom_offset;
   bool separate_colour_plane_flag;
   bool delta_pic_order_always_zero_flag;
   bool qpprime_y_zero_transform_bypass_flag;
   bool seq_scaling_matrix_present_flag;
   bool frame_mbs_only_flag;
   bool mb_adaptive_frame_field_flag;
   bool frame_cropping_flag;
} VknSpsInfo;

typedef struct {
   bool ok;
   uint32_t pic_parameter_set_id;
   uint32_t seq_parameter_set_id;
   uint32_t num_ref_idx_l0_default_active_minus1;
   uint32_t num_ref_idx_l1_default_active_minus1;
   uint32_t weighted_bipred_idc;
   int32_t pic_init_qp_minus26;
   int32_t chroma_qp_index_offset;
   int32_t second_chroma_qp_index_offset;
   bool entropy_coding_mode_flag;
   bool bottom_field_pic_order_in_frame_present_flag;
   bool weighted_pred_flag;
   bool pic_scaling_matrix_present_flag;
   bool redundant_pic_cnt_present_flag;
   bool deblocking_filter_control_present_flag;
   bool constrained_intra_pred_flag;
   bool transform_8x8_mode_flag;
} VknPpsInfo;

typedef struct {
   bool ok;
   uint32_t first_mb_in_slice;
   uint32_t slice_type;
   uint32_t pic_parameter_set_id;
   uint32_t frame_num;
   uint32_t idr_pic_id;
   uint32_t pic_order_cnt_lsb;
   uint32_t num_ref_idx_l0_active_minus1;
   uint32_t num_ref_idx_l1_active_minus1;
   uint32_t cabac_init_idc;
   int32_t slice_qp_delta;
} VknSliceInfo;

static bool
vkn_skip_scaling_list(VknBits *b, uint32_t size)
{
   int32_t last = 8;
   int32_t next = 8;
   uint32_t j;

   for (j = 0u; j < size; j++) {
      if (next != 0) {
         int32_t delta;

         if (!vkn_bits_se(b, &delta))
            return false;
         next = (last + delta + 256) % 256;
      }
      if (next != 0)
         last = next;
   }
   return true;
}

static bool
vkn_parse_sps(const uint8_t *rbsp, uint32_t bytes, VknSpsInfo *out)
{
   VknBits b;
   uint32_t i;
   uint32_t bit = 0u;
   uint32_t value = 0u;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   if (!vkn_bits_u(&b, 8u, &out->profile_idc) || !vkn_bits_u(&b, 8u, &value) ||
       !vkn_bits_u(&b, 8u, &out->level_idc) ||
       !vkn_bits_ue(&b, &out->seq_parameter_set_id))
      return false;

   switch (out->profile_idc) {
   case 100u: case 110u: case 122u: case 244u: case 44u: case 83u:
   case 86u: case 118u: case 128u: case 138u: case 139u: case 134u: case 135u:
      if (!vkn_bits_ue(&b, &out->chroma_format_idc))
         return false;
      if (out->chroma_format_idc == 3u) {
         if (!vkn_bits_u(&b, 1u, &bit))
            return false;
         out->separate_colour_plane_flag = bit != 0u;
      }
      if (!vkn_bits_ue(&b, &value) || !vkn_bits_ue(&b, &value))
         return false;
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->qpprime_y_zero_transform_bypass_flag = bit != 0u;
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->seq_scaling_matrix_present_flag = bit != 0u;
      if (out->seq_scaling_matrix_present_flag) {
         const uint32_t lists = out->chroma_format_idc == 3u ? 12u : 8u;

         for (i = 0u; i < lists; i++) {
            uint32_t present = 0u;

            if (!vkn_bits_u(&b, 1u, &present))
               return false;
            if (present != 0u) {
               if (!vkn_skip_scaling_list(&b, i < 6u ? 16u : 64u))
                  return false;
            }
         }
      }
      break;
   default:
      out->chroma_format_idc = 1u;
      break;
   }

   if (!vkn_bits_ue(&b, &out->log2_max_frame_num_minus4) ||
       !vkn_bits_ue(&b, &out->pic_order_cnt_type))
      return false;
   if (out->pic_order_cnt_type == 0u) {
      if (!vkn_bits_ue(&b, &out->log2_max_pic_order_cnt_lsb_minus4))
         return false;
   } else if (out->pic_order_cnt_type == 1u) {
      uint32_t cycle;

      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->delta_pic_order_always_zero_flag = bit != 0u;
      {
         int32_t se;

         if (!vkn_bits_se(&b, &se) || !vkn_bits_se(&b, &se) ||
             !vkn_bits_ue(&b, &cycle))
            return false;
      }
      for (i = 0u; i < cycle; i++) {
         int32_t off;

         if (!vkn_bits_se(&b, &off))
            return false;
      }
   }
   if (!vkn_bits_ue(&b, &out->max_num_ref_frames) ||
       !vkn_bits_u(&b, 1u, &bit) ||
       !vkn_bits_ue(&b, &out->pic_width_in_mbs_minus1) ||
       !vkn_bits_ue(&b, &out->pic_height_in_map_units_minus1) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->frame_mbs_only_flag = bit != 0u;
   if (!out->frame_mbs_only_flag) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->mb_adaptive_frame_field_flag = bit != 0u;
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->frame_cropping_flag = bit != 0u;
   if (out->frame_cropping_flag) {
      if (!vkn_bits_ue(&b, &value))
         return false;
      if (!vkn_bits_ue(&b, &out->frame_crop_right_offset))
         return false;
      if (!vkn_bits_ue(&b, &value))
         return false;
      if (!vkn_bits_ue(&b, &out->frame_crop_bottom_offset))
         return false;
   }
   out->ok = true;
   return true;
}

static bool
vkn_parse_pps(const uint8_t *rbsp, uint32_t bytes, VknPpsInfo *out)
{
   VknBits b;
   uint32_t bit = 0u;
   uint32_t groups = 0u;
   int32_t se = 0;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   if (!vkn_bits_ue(&b, &out->pic_parameter_set_id) ||
       !vkn_bits_ue(&b, &out->seq_parameter_set_id) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->entropy_coding_mode_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->bottom_field_pic_order_in_frame_present_flag = bit != 0u;
   if (!vkn_bits_ue(&b, &groups))
      return false;
   if (groups != 0u)
      return false; /* 本驱动不收多片组；参数集里也不该有。 */
   if (!vkn_bits_ue(&b, &out->num_ref_idx_l0_default_active_minus1) ||
       !vkn_bits_ue(&b, &out->num_ref_idx_l1_default_active_minus1) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->weighted_pred_flag = bit != 0u;
   if (!vkn_bits_u(&b, 2u, &out->weighted_bipred_idc) ||
       !vkn_bits_se(&b, &se))
      return false;
   out->pic_init_qp_minus26 = se;
   if (!vkn_bits_se(&b, &se))
      return false;
   if (!vkn_bits_se(&b, &out->chroma_qp_index_offset) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->deblocking_filter_control_present_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->constrained_intra_pred_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->redundant_pic_cnt_present_flag = bit != 0u;

   /* more_rbsp_data：rbsp_stop_one_bit 之前还有未读的位时才解析 High profile 的三项。 */
   if (vkn_more_rbsp_data(&b)) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->transform_8x8_mode_flag = bit != 0u;
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->pic_scaling_matrix_present_flag = bit != 0u;
      if (out->pic_scaling_matrix_present_flag) {
         uint32_t i;
         const uint32_t lists = 6u + (out->transform_8x8_mode_flag ? 6u : 2u);

         for (i = 0u; i < lists; i++) {
            uint32_t present = 0u;

            if (!vkn_bits_u(&b, 1u, &present))
               return false;
            if (present != 0u && !vkn_skip_scaling_list(&b, i < 6u ? 16u : 64u))
               return false;
         }
      }
      if (!vkn_bits_se(&b, &out->second_chroma_qp_index_offset))
         return false;
   }
   out->ok = true;
   return true;
}

/* ref_pic_list_modification() 的一个列表（7.3.3.1）：标志为 1 时读到 idc 3 为止。 */
static bool
vkn_skip_ref_list_mod(VknBits *b)
{
   uint32_t flag = 0u;
   uint32_t idc = 0u;
   uint32_t value = 0u;
   uint32_t n;

   if (!vkn_bits_u(b, 1u, &flag))
      return false;
   if (flag == 0u)
      return true;
   for (n = 0u; n < 64u; n++) {
      if (!vkn_bits_ue(b, &idc))
         return false;
      if (idc == 3u)
         return true;
      if (idc > 5u || !vkn_bits_ue(b, &value))
         return false;
   }
   return false;
}

/* pred_weight_table() 的一个列表（7.3.3.2）：每个参考一个亮度标志与权重、偏移，
 * ChromaArrayType 不为 0 时另有色度标志与两组权重、偏移。 */
static bool
vkn_skip_weight_list(VknBits *b, uint32_t count, bool chroma)
{
   uint32_t i;
   uint32_t j;
   uint32_t flag = 0u;
   int32_t se = 0;

   for (i = 0u; i < count; i++) {
      if (!vkn_bits_u(b, 1u, &flag))
         return false;
      if (flag != 0u && (!vkn_bits_se(b, &se) || !vkn_bits_se(b, &se)))
         return false;
      if (!chroma)
         continue;
      if (!vkn_bits_u(b, 1u, &flag))
         return false;
      for (j = 0u; flag != 0u && j < 2u; j++) {
         if (!vkn_bits_se(b, &se) || !vkn_bits_se(b, &se))
            return false;
      }
   }
   return true;
}

/* dec_ref_pic_marking()（7.3.3.3）。memory_management_control_operation 各值之后的
 * ue 个数：1、2、4、6 各一个，3 两个，5 没有；读到 0 为止。 */
static bool
vkn_skip_ref_marking(VknBits *b, bool idr)
{
   static const uint8_t k_args[7] = {0u, 1u, 1u, 2u, 1u, 0u, 1u};
   uint32_t value = 0u;
   uint32_t op = 0u;
   uint32_t n;
   uint32_t k;

   if (idr)
      return vkn_bits_u(b, 2u, &value); /* no_output_of_prior_pics、long_term_reference */
   if (!vkn_bits_u(b, 1u, &value))
      return false;
   if (value == 0u)
      return true;
   for (n = 0u; n < 64u; n++) {
      if (!vkn_bits_ue(b, &op))
         return false;
      if (op == 0u)
         return true;
      if (op > 6u)
         return false;
      for (k = 0u; k < k_args[op]; k++) {
         if (!vkn_bits_ue(b, &value))
            return false;
      }
   }
   return false;
}

/* 片头（7.3.3）：nal_header 是片 NAL 的头字节（nal_ref_idc 与 nal_unit_type），读到
 * slice_qp_delta 为止。POC 一段按 SPS 的 pic_order_cnt_type 读：类型 0 读
 * pic_order_cnt_lsb 与 delta_pic_order_cnt_bottom（PPS 的 bottom_field 标志定），类型 1
 * 读 delta_pic_order_cnt，类型 2 没有这一段。片头与参数集不一致时（例如 SPS 写类型 2、
 * 片头按类型 0 写），后面的 cabac_init_idc 与 slice_qp_delta 会读成越界的值，由调用方
 * 判。只收单片组、非 SVC/MVC 的片（nal_unit_type 1 或 5）。 */
static bool
vkn_parse_slice(const uint8_t *rbsp, uint32_t bytes, uint8_t nal_header,
                const VknSpsInfo *sps, const VknPpsInfo *pps, VknSliceInfo *out)
{
   const bool idr = (nal_header & 0x1Fu) == 5u;
   const uint32_t nal_ref_idc = (uint32_t)(nal_header >> 5) & 3u;
   const bool chroma = !sps->separate_colour_plane_flag && sps->chroma_format_idc != 0u;
   VknBits b;
   uint32_t bit = 0u;
   uint32_t value = 0u;
   uint32_t type;
   bool field_pic = false;
   bool is_p;
   bool is_b;
   bool is_i;
   int32_t se = 0;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   if (!vkn_bits_ue(&b, &out->first_mb_in_slice) ||
       !vkn_bits_ue(&b, &out->slice_type) ||
       !vkn_bits_ue(&b, &out->pic_parameter_set_id))
      return false;
   if (out->slice_type > 9u)
      return false;
   type = out->slice_type % 5u;
   is_p = type == 0u || type == 3u; /* P、SP */
   is_b = type == 1u;
   is_i = type == 2u || type == 4u; /* I、SI */
   if (sps->separate_colour_plane_flag) {
      if (!vkn_bits_u(&b, 2u, &bit))
         return false;
   }
   if (!vkn_bits_u(&b, sps->log2_max_frame_num_minus4 + 4u, &out->frame_num))
      return false;
   if (!sps->frame_mbs_only_flag) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      field_pic = bit != 0u;
      if (field_pic) {
         if (!vkn_bits_u(&b, 1u, &bit))
            return false;
      }
   }
   if (idr) {
      if (!vkn_bits_ue(&b, &out->idr_pic_id))
         return false;
   }
   if (sps->pic_order_cnt_type == 0u) {
      if (!vkn_bits_u(&b, sps->log2_max_pic_order_cnt_lsb_minus4 + 4u,
                      &out->pic_order_cnt_lsb))
         return false;
      if (pps->bottom_field_pic_order_in_frame_present_flag && !field_pic) {
         if (!vkn_bits_se(&b, &se))
            return false;
      }
   } else if (sps->pic_order_cnt_type == 1u && !sps->delta_pic_order_always_zero_flag) {
      if (!vkn_bits_se(&b, &se))
         return false;
      if (pps->bottom_field_pic_order_in_frame_present_flag && !field_pic) {
         if (!vkn_bits_se(&b, &se))
            return false;
      }
   }
   if (pps->redundant_pic_cnt_present_flag) {
      if (!vkn_bits_ue(&b, &value))
         return false;
   }
   if (is_b) {
      if (!vkn_bits_u(&b, 1u, &bit)) /* direct_spatial_mv_pred_flag */
         return false;
   }
   out->num_ref_idx_l0_active_minus1 = pps->num_ref_idx_l0_default_active_minus1;
   out->num_ref_idx_l1_active_minus1 = pps->num_ref_idx_l1_default_active_minus1;
   if (is_p || is_b) {
      if (!vkn_bits_u(&b, 1u, &bit)) /* num_ref_idx_active_override_flag */
         return false;
      if (bit != 0u) {
         if (!vkn_bits_ue(&b, &out->num_ref_idx_l0_active_minus1))
            return false;
         if (is_b && !vkn_bits_ue(&b, &out->num_ref_idx_l1_active_minus1))
            return false;
      }
      if (out->num_ref_idx_l0_active_minus1 > 31u ||
          out->num_ref_idx_l1_active_minus1 > 31u)
         return false;
   }
   if (!is_i && !vkn_skip_ref_list_mod(&b))
      return false;
   if (is_b && !vkn_skip_ref_list_mod(&b))
      return false;
   if ((pps->weighted_pred_flag && is_p) || (pps->weighted_bipred_idc == 1u && is_b)) {
      if (!vkn_bits_ue(&b, &value)) /* luma_log2_weight_denom */
         return false;
      if (chroma && !vkn_bits_ue(&b, &value)) /* chroma_log2_weight_denom */
         return false;
      if (!vkn_skip_weight_list(&b, out->num_ref_idx_l0_active_minus1 + 1u, chroma))
         return false;
      if (is_b &&
          !vkn_skip_weight_list(&b, out->num_ref_idx_l1_active_minus1 + 1u, chroma))
         return false;
   }
   if (nal_ref_idc != 0u && !vkn_skip_ref_marking(&b, idr))
      return false;
   if (pps->entropy_coding_mode_flag && !is_i) {
      if (!vkn_bits_ue(&b, &out->cabac_init_idc))
         return false;
   }
   if (!vkn_bits_se(&b, &out->slice_qp_delta))
      return false;
   out->ok = true;
   return true;
}

/* 片的 SliceQPY（7.4.3）：26 + pic_init_qp_minus26 + slice_qp_delta。 */
static int32_t
vkn_slice_qp(const VknPpsInfo *pps, const VknSliceInfo *info)
{
   return 26 + pps->pic_init_qp_minus26 + info->slice_qp_delta;
}

/* 码流里找第一个指定类型的 NAL，去掉防竞争字节之后交给解析函数。 */
static bool
vkn_find_nal(const uint8_t *data, uint32_t size, uint32_t want_type,
             uint8_t *rbsp, uint32_t rbsp_cap, uint32_t *rbsp_size)
{
   uint32_t cursor = 0u;
   const uint8_t *nal = NULL;
   uint32_t nal_bytes = 0u;
   uint32_t type = 0u;

   while (vkn_next_nal(data, size, &cursor, &nal, &nal_bytes, &type)) {
      if (type == want_type) {
         *rbsp_size = vkn_nal_unescape(nal, nal_bytes, rbsp, rbsp_cap, 1u);
         return *rbsp_size != 0u;
      }
   }
   return false;
}

/* --------------------------------------------------------------- */
/* 7. H.264 的参数集（FFmpeg 的缺省填法）与覆盖期望                  */
/* --------------------------------------------------------------- */

typedef struct {
   StdVideoH264SequenceParameterSet sps;
   StdVideoH264SequenceParameterSetVui vui;
   StdVideoH264PictureParameterSet pps;
} VknH264Units;

/* 按 FFmpeg 的 hw_base_encode_h264.c 与 vulkan_encode_h264.c 填一份 SPS 与 PPS：
 * High、level 5.0、宏块按 16 向上对齐并写裁剪；POC 类型 0（有 B 帧）或 2（无 B 帧），
 * log2_max_frame_num_minus4 4，max_num_ref_frames 1 或 2；PPS 用 CABAC 与 8×8 变换，
 * 不写 deblocking_filter_control_present_flag（结构里留 0）。 */
static void
vkn_h264_units_ffmpeg(VknH264Units *u, uint32_t width, uint32_t height, bool poc0,
                      uint8_t pps_id)
{
   const uint32_t mb_w = (width + 15u) / 16u;
   const uint32_t mb_h = (height + 15u) / 16u;

   memset(u, 0, sizeof(u[0]));

   u->vui.flags.video_signal_type_present_flag = 1u;
   u->vui.video_format = 5u;
   u->vui.flags.timing_info_present_flag = 1u;
   u->vui.num_units_in_tick = 1u;
   u->vui.time_scale = 60u;
   u->vui.flags.fixed_frame_rate_flag = 1u;
   u->vui.flags.bitstream_restriction_flag = 1u;
   u->vui.max_num_reorder_frames = poc0 ? 1u : 0u;
   u->vui.max_dec_frame_buffering = poc0 ? 2u : 1u;

   u->sps.profile_idc = STD_VIDEO_H264_PROFILE_IDC_HIGH;
   u->sps.flags.constraint_set4_flag = 1u;
   u->sps.flags.constraint_set5_flag = 1u;
   u->sps.level_idc = STD_VIDEO_H264_LEVEL_IDC_5_0;
   u->sps.chroma_format_idc = STD_VIDEO_H264_CHROMA_FORMAT_IDC_420;
   u->sps.seq_parameter_set_id = 0u;
   u->sps.log2_max_frame_num_minus4 = 4u;
   u->sps.pic_order_cnt_type =
      poc0 ? STD_VIDEO_H264_POC_TYPE_0 : STD_VIDEO_H264_POC_TYPE_2;
   if (poc0)
      u->sps.log2_max_pic_order_cnt_lsb_minus4 = 4u;
   u->sps.max_num_ref_frames = poc0 ? 2u : 1u;
   u->sps.pic_width_in_mbs_minus1 = (uint16_t)(mb_w - 1u);
   u->sps.pic_height_in_map_units_minus1 = (uint16_t)(mb_h - 1u);
   u->sps.flags.frame_mbs_only_flag = 1u;
   u->sps.flags.direct_8x8_inference_flag = 1u;
   if (width != mb_w * 16u || height != mb_h * 16u) {
      u->sps.flags.frame_cropping_flag = 1u;
      u->sps.frame_crop_right_offset = (uint16_t)((mb_w * 16u - width) / 2u);
      u->sps.frame_crop_bottom_offset = (uint16_t)((mb_h * 16u - height) / 2u);
   }
   u->sps.flags.vui_parameters_present_flag = 1u;
   u->sps.pSequenceParameterSetVui = &u->vui;

   u->pps.seq_parameter_set_id = 0u;
   u->pps.pic_parameter_set_id = pps_id;
   u->pps.flags.entropy_coding_mode_flag = 1u;
   u->pps.num_ref_idx_l0_default_active_minus1 = 0u;
   u->pps.num_ref_idx_l1_default_active_minus1 = 0u;
   u->pps.pic_init_qp_minus26 = 0;
   u->pps.flags.deblocking_filter_control_present_flag = 0u;
   u->pps.flags.transform_8x8_mode_flag = 1u;
}

/* 驱动覆盖表（panvk_video_enc_params.c 的 H.264 两支）的一份拷贝：输入应用的结构，
 * 写覆盖之后的值与"改过"的两位。 */
typedef struct {
   VknSpsInfo sps;
   VknPpsInfo pps;
   bool sps_changed;
   bool pps_changed;
} VknH264Expect;

/* Vulkan 的 H.264 level 是枚举（STD_VIDEO_H264_LEVEL_IDC_5_0 = 13），码流里的
 * level_idc 是语法值（5.0 → 50）。运行时在 vk_video.c 用同一张 19 项的表换算
 * （vk_video_h264_levels[]），这里照抄；不换算的直比必然差 13 与 50。 */
static const uint32_t k_h264_levels[] = {
   10u, 11u, 12u, 13u, 20u, 21u, 22u, 30u, 31u, 32u, 40u, 41u, 42u,
   50u, 51u, 52u, 60u, 61u, 62u,
};

static uint32_t
vkn_h264_level_value(uint32_t level)
{
   return level < VKN_COUNT_OF(k_h264_levels) ? k_h264_levels[level] : 0xFFFFFFFFu;
}

/* H.265 的同一张表（运行时 vk_video.c 的 vk_video_h265_levels[]：枚举是 1.0、2.0…、
 * 6.2 共十三档，语法值是级数乘 30，2.1 起加 3）。 */
static const uint32_t k_h265_levels[] = {
   30u, 60u, 63u, 90u, 93u, 120u, 123u, 150u, 153u, 156u, 180u, 183u, 186u,
};

static uint32_t
vkn_h265_level_value(uint32_t level)
{
   return level < VKN_COUNT_OF(k_h265_levels) ? k_h265_levels[level] : 0xFFFFFFFFu;
}

static bool
vkn_app_sps_info(const StdVideoH264SequenceParameterSet *sps, VknSpsInfo *out)
{
   memset(out, 0, sizeof(out[0]));
   out->profile_idc = (uint32_t)sps->profile_idc;
   out->level_idc = (uint32_t)sps->level_idc;
   out->chroma_format_idc = (uint32_t)sps->chroma_format_idc;
   out->seq_parameter_set_id = (uint32_t)sps->seq_parameter_set_id;
   out->log2_max_frame_num_minus4 = (uint32_t)sps->log2_max_frame_num_minus4;
   out->pic_order_cnt_type = (uint32_t)sps->pic_order_cnt_type;
   out->log2_max_pic_order_cnt_lsb_minus4 = (uint32_t)sps->log2_max_pic_order_cnt_lsb_minus4;
   out->max_num_ref_frames = (uint32_t)sps->max_num_ref_frames;
   out->pic_width_in_mbs_minus1 = (uint32_t)sps->pic_width_in_mbs_minus1;
   out->pic_height_in_map_units_minus1 = (uint32_t)sps->pic_height_in_map_units_minus1;
   out->frame_crop_right_offset = (uint32_t)sps->frame_crop_right_offset;
   out->frame_crop_bottom_offset = (uint32_t)sps->frame_crop_bottom_offset;
   out->separate_colour_plane_flag = sps->flags.separate_colour_plane_flag != 0u;
   out->qpprime_y_zero_transform_bypass_flag =
      sps->flags.qpprime_y_zero_transform_bypass_flag != 0u;
   out->seq_scaling_matrix_present_flag =
      sps->flags.seq_scaling_matrix_present_flag != 0u;
   out->frame_mbs_only_flag = sps->flags.frame_mbs_only_flag != 0u;
   out->mb_adaptive_frame_field_flag = sps->flags.mb_adaptive_frame_field_flag != 0u;
   out->frame_cropping_flag = sps->flags.frame_cropping_flag != 0u;
   out->ok = true;
   return true;
}

static bool
vkn_app_pps_info(const StdVideoH264PictureParameterSet *pps, VknPpsInfo *out)
{
   memset(out, 0, sizeof(out[0]));
   out->pic_parameter_set_id = (uint32_t)pps->pic_parameter_set_id;
   out->seq_parameter_set_id = (uint32_t)pps->seq_parameter_set_id;
   out->entropy_coding_mode_flag = pps->flags.entropy_coding_mode_flag != 0u;
   out->bottom_field_pic_order_in_frame_present_flag =
      pps->flags.bottom_field_pic_order_in_frame_present_flag != 0u;
   out->num_ref_idx_l0_default_active_minus1 =
      (uint32_t)pps->num_ref_idx_l0_default_active_minus1;
   out->num_ref_idx_l1_default_active_minus1 =
      (uint32_t)pps->num_ref_idx_l1_default_active_minus1;
   out->weighted_pred_flag = pps->flags.weighted_pred_flag != 0u;
   out->weighted_bipred_idc = (uint32_t)pps->weighted_bipred_idc;
   out->pic_init_qp_minus26 = pps->pic_init_qp_minus26;
   out->chroma_qp_index_offset = pps->chroma_qp_index_offset;
   out->second_chroma_qp_index_offset = pps->second_chroma_qp_index_offset;
   out->pic_scaling_matrix_present_flag = pps->flags.pic_scaling_matrix_present_flag != 0u;
   out->redundant_pic_cnt_present_flag = pps->flags.redundant_pic_cnt_present_flag != 0u;
   out->deblocking_filter_control_present_flag =
      pps->flags.deblocking_filter_control_present_flag != 0u;
   out->constrained_intra_pred_flag = pps->flags.constrained_intra_pred_flag != 0u;
   out->transform_8x8_mode_flag = pps->flags.transform_8x8_mode_flag != 0u;
   out->ok = true;
   return true;
}

static void
vkn_h264_expected(const StdVideoH264SequenceParameterSet *sps,
                  const StdVideoH264PictureParameterSet *pps, VknH264Expect *out)
{
   VknSpsInfo as;
   VknPpsInfo ap;

   memset(out, 0, sizeof(out[0]));
   vkn_app_sps_info(sps, &as);
   vkn_app_pps_info(pps, &ap);

   /* SPS 的覆盖（panvk_video_enc_params.c 的 panvk_video_enc_override_h264_sps）：
    * 只有 POC 类型 1 覆盖为类型 0；类型 2 照应用的值，驱动在编码之后按类型 2 写片头。 */
   if (as.pic_order_cnt_type == 1u) {
      uint32_t lsb = as.log2_max_pic_order_cnt_lsb_minus4;
      const uint32_t floor = as.log2_max_frame_num_minus4 + 1u;

      if (lsb < floor)
         lsb = floor;
      if (lsb > 12u)
         lsb = 12u;
      if (as.pic_order_cnt_type != 0u) {
         as.pic_order_cnt_type = 0u;
         out->sps_changed = true;
      }
      if (as.log2_max_pic_order_cnt_lsb_minus4 != lsb) {
         as.log2_max_pic_order_cnt_lsb_minus4 = lsb;
         out->sps_changed = true;
      }
   }
   if (as.max_num_ref_frames != 1u) {
      as.max_num_ref_frames = 1u;
      out->sps_changed = true;
   }
   if (as.separate_colour_plane_flag) {
      as.separate_colour_plane_flag = false;
      out->sps_changed = true;
   }
   if (as.qpprime_y_zero_transform_bypass_flag) {
      as.qpprime_y_zero_transform_bypass_flag = false;
      out->sps_changed = true;
   }
   if (as.seq_scaling_matrix_present_flag) {
      as.seq_scaling_matrix_present_flag = false;
      out->sps_changed = true;
   }
   if (!as.frame_mbs_only_flag) {
      as.frame_mbs_only_flag = true;
      out->sps_changed = true;
   }
   if (as.mb_adaptive_frame_field_flag) {
      as.mb_adaptive_frame_field_flag = false;
      out->sps_changed = true;
   }

   /* PPS 的覆盖（panvk_video_enc_override_h264_pps）。 */
   if (ap.num_ref_idx_l0_default_active_minus1 != 0u ||
       ap.num_ref_idx_l1_default_active_minus1 != 0u) {
      ap.num_ref_idx_l0_default_active_minus1 = 0u;
      ap.num_ref_idx_l1_default_active_minus1 = 0u;
      out->pps_changed = true;
   }
   if (ap.weighted_pred_flag) {
      ap.weighted_pred_flag = false;
      out->pps_changed = true;
   }
   if (ap.weighted_bipred_idc != 0u) {
      ap.weighted_bipred_idc = 0u;
      out->pps_changed = true;
   }
   if (ap.pic_scaling_matrix_present_flag) {
      ap.pic_scaling_matrix_present_flag = false;
      out->pps_changed = true;
   }
   if (ap.redundant_pic_cnt_present_flag) {
      ap.redundant_pic_cnt_present_flag = false;
      out->pps_changed = true;
   }
   if (ap.bottom_field_pic_order_in_frame_present_flag) {
      ap.bottom_field_pic_order_in_frame_present_flag = false;
      out->pps_changed = true;
   }
   if (as.profile_idc != (uint32_t)STD_VIDEO_H264_PROFILE_IDC_HIGH &&
       ap.transform_8x8_mode_flag) {
      ap.transform_8x8_mode_flag = false;
      out->pps_changed = true;
   }
   if (as.profile_idc == (uint32_t)STD_VIDEO_H264_PROFILE_IDC_BASELINE &&
       ap.entropy_coding_mode_flag) {
      ap.entropy_coding_mode_flag = false;
      out->pps_changed = true;
   }

   out->sps = as;
   out->pps = ap;
}

/* 编码各组取回参数集之后的第一项核对：取回的 SPS 的 POC 类型等于期待
 * （vkn_h264_expected 算出：类型 0、2 照应用的值，只有类型 1 的期待为 0），
 * hasStdSPSOverrides 等于期待的"SPS 改过"。驱动不覆盖类型 2，编码之后把片头改写成
 * 类型 2 的写法，所以应用给类型 2 时取回的 SPS 也是类型 2、覆盖位为 0。不符时 why
 * 写出应用的值、期待与取回的两组取值。 */
static bool
vkn_h264_sps_override_ok(uint32_t app_poc_type, const VknH264Expect *expect,
                         uint32_t got_poc_type, bool has_sps, char *why, size_t cap)
{
   if (got_poc_type == expect->sps.pic_order_cnt_type && has_sps == expect->sps_changed)
      return true;
   snprintf(why, cap,
            "the returned SPS has POC type %u, expected %u (the application gave %u); "
            "hasStdSPSOverrides is %d, expected %d",
            (unsigned)got_poc_type, (unsigned)expect->sps.pic_order_cnt_type,
            (unsigned)app_poc_type, (int)has_sps, (int)expect->sps_changed);
   return false;
}

/* --------------------------------------------------------------- */
/* 7c. H.265 的参数集、覆盖期望与位语法解析                         */
/* --------------------------------------------------------------- */

/* 与 H.264 同形的三份结构：位语法解析得到的字段与期望（覆盖之后）。字段名取自规范
 * 的语法元素（7.3.2.1～7.3.2.3），只收本探针比较的那一些；H.265 的片头另有一份
 * （pic_type 由 NAL 类型来、slice_type 与 POC 在片头里）。 */
typedef struct {
   bool ok;
   uint32_t vps_video_parameter_set_id;
   uint32_t vps_max_sub_layers_minus1;
   uint32_t max_dec_pic_buffering_minus1;
   uint32_t max_num_reorder_pics;
   uint32_t max_latency_increase_plus1;
   uint32_t general_profile_idc;
   uint32_t general_level_idc;
} VknH265VpsInfo;

typedef struct {
   bool ok;
   uint32_t general_profile_space;
   uint32_t general_tier_flag;
   uint32_t general_profile_idc;
   uint32_t general_level_idc;
   uint32_t sps_video_parameter_set_id;
   uint32_t sps_max_sub_layers_minus1;
   uint32_t sps_seq_parameter_set_id;
   uint32_t chroma_format_idc;
   uint32_t pic_width_in_luma_samples;
   uint32_t pic_height_in_luma_samples;
   uint32_t conf_win_left_offset;
   uint32_t conf_win_right_offset;
   uint32_t conf_win_top_offset;
   uint32_t conf_win_bottom_offset;
   uint32_t bit_depth_luma_minus8;
   uint32_t bit_depth_chroma_minus8;
   uint32_t log2_max_pic_order_cnt_lsb_minus4;
   uint32_t max_dec_pic_buffering_minus1;
   uint32_t max_num_reorder_pics;
   uint32_t max_latency_increase_plus1;
   uint32_t log2_min_luma_coding_block_size_minus3;
   uint32_t log2_diff_max_min_luma_coding_block_size;
   uint32_t log2_min_luma_transform_block_size_minus2;
   uint32_t log2_diff_max_min_luma_transform_block_size;
   uint32_t max_transform_hierarchy_depth_inter;
   uint32_t max_transform_hierarchy_depth_intra;
   uint32_t num_short_term_ref_pic_sets;
   uint32_t num_long_term_ref_pics_sps;
   bool separate_colour_plane_flag;
   bool conformance_window_flag;
   bool sps_sub_layer_ordering_info_present_flag;
   bool scaling_list_enabled_flag;
   bool sps_scaling_list_data_present_flag;
   bool amp_enabled_flag;
   bool sample_adaptive_offset_enabled_flag;
   bool pcm_enabled_flag;
   bool long_term_ref_pics_present_flag;
   bool sps_temporal_mvp_enabled_flag;
   bool strong_intra_smoothing_enabled_flag;
   bool vui_parameters_present_flag;
   bool sps_extension_present_flag;
} VknH265SpsInfo;

typedef struct {
   bool ok;
   uint32_t pps_pic_parameter_set_id;
   uint32_t pps_seq_parameter_set_id;
   uint32_t sps_video_parameter_set_id;
   uint32_t num_extra_slice_header_bits;
   uint32_t num_ref_idx_l0_default_active_minus1;
   uint32_t num_ref_idx_l1_default_active_minus1;
   int32_t init_qp_minus26;
   uint32_t diff_cu_qp_delta_depth;
   int32_t pps_cb_qp_offset;
   int32_t pps_cr_qp_offset;
   int32_t pps_beta_offset_div2;
   int32_t pps_tc_offset_div2;
   uint32_t log2_parallel_merge_level_minus2;
   bool dependent_slice_segments_enabled_flag;
   bool output_flag_present_flag;
   bool sign_data_hiding_enabled_flag;
   bool cabac_init_present_flag;
   bool constrained_intra_pred_flag;
   bool transform_skip_enabled_flag;
   bool cu_qp_delta_enabled_flag;
   bool pps_slice_chroma_qp_offsets_present_flag;
   bool weighted_pred_flag;
   bool weighted_bipred_flag;
   bool transquant_bypass_enabled_flag;
   bool tiles_enabled_flag;
   bool entropy_coding_sync_enabled_flag;
   bool pps_loop_filter_across_slices_enabled_flag;
   bool deblocking_filter_control_present_flag;
   bool deblocking_filter_override_enabled_flag;
   bool pps_deblocking_filter_disabled_flag;
   bool pps_scaling_list_data_present_flag;
   bool lists_modification_present_flag;
   bool slice_segment_header_extension_present_flag;
   bool pps_extension_present_flag;
} VknH265PpsInfo;

typedef struct {
   bool ok;
   uint32_t nal_type;
   uint32_t first_slice_segment_in_pic_flag;
   uint32_t slice_type;
   uint32_t slice_pic_parameter_set_id;
   uint32_t slice_pic_order_cnt_lsb;
} VknH265SliceInfo;

/* 7.3.3 的 profile_tier_level(profilePresentFlag = 1, maxNumSubLayersMinus1)：只取
 * general_profile_idc 与 general_level_idc，其余按位长跳过（一个子层的 PTL 是 88 位
 * 加 8 位级别）。本探针的 VPS 与 SPS 都只有一个子层，通用写法仍按 max 的位数走。 */
static bool
vkn_h265_parse_ptl(VknBits *b, uint32_t max_sub_layers_minus1, uint32_t *profile_idc,
                   uint32_t *level_idc)
{
   uint32_t v = 0u;
   uint32_t profile_present[8] = {0};
   uint32_t level_present[8] = {0};
   uint32_t i;

   if (!vkn_bits_u(b, 2u, &v) || !vkn_bits_u(b, 1u, &v) || !vkn_bits_u(b, 5u, &v))
      return false;
   if (profile_idc != NULL)
      *profile_idc = v;
   /* general_profile_compatibility_flag[32]。 */
   if (!vkn_bits_u(b, 32u, &v))
      return false;
   /* 四个 source/constraint 标志（progressive/interlaced/non_packed/frame_only）。 */
   for (i = 0u; i < 4u; i++) {
      if (!vkn_bits_u(b, 1u, &v))
         return false;
   }
   /* general_reserved_zero_43bits（按 32 + 11 读）与 general_inbld_flag。 */
   if (!vkn_bits_u(b, 32u, &v) || !vkn_bits_u(b, 11u, &v) || !vkn_bits_u(b, 1u, &v))
      return false;
   if (!vkn_bits_u(b, 8u, &v))
      return false;
   if (level_idc != NULL)
      *level_idc = v;

   if (max_sub_layers_minus1 == 0u)
      return true;
   if (max_sub_layers_minus1 > 8u)
      return false;
   for (i = 0u; i < max_sub_layers_minus1; i++) {
      if (!vkn_bits_u(b, 1u, &profile_present[i]) ||
          !vkn_bits_u(b, 1u, &level_present[i]))
         return false;
   }
   for (i = max_sub_layers_minus1; i < 8u; i++) {
      if (!vkn_bits_u(b, 2u, &v))
         return false;
   }
   for (i = 0u; i < max_sub_layers_minus1; i++) {
      if (profile_present[i]) {
         /* 与主 PTL 同一形状的 88 位。 */
         uint32_t bit;

         if (!vkn_bits_u(b, 32u, &v) || !vkn_bits_u(b, 32u, &v) ||
             !vkn_bits_u(b, 16u, &v) || !vkn_bits_u(b, 7u, &v) ||
             !vkn_bits_u(b, 1u, &bit))
            return false;
      }
      if (level_present[i]) {
         if (!vkn_bits_u(b, 8u, &v))
            return false;
      }
   }
   return true;
}

/* 7.3.4 的 scaling_list_data()：按 pred_mode 与 pred_matrix_id_delta 或一串 se 跳过。 */
static bool
vkn_h265_skip_scaling_list_data(VknBits *b)
{
   uint32_t size_id;
   uint32_t matrix_id;

   for (size_id = 0u; size_id < 4u; size_id++) {
      const uint32_t step = size_id == 3u ? 3u : 1u;

      for (matrix_id = 0u; matrix_id < 6u; matrix_id += step) {
         uint32_t mode = 0u;

         if (!vkn_bits_u(b, 1u, &mode))
            return false;
         if (mode == 0u) {
            uint32_t delta = 0u;

            if (!vkn_bits_ue(b, &delta))
               return false;
         } else {
            uint32_t coef_num = 64u;
            uint32_t i;
            int32_t se = 0;

            if (size_id == 0u)
               coef_num = 16u;
            else if (size_id == 1u)
               coef_num = 64u;
            else if (size_id == 2u)
               coef_num = 64u;
            if (size_id > 1u) {
               if (!vkn_bits_se(b, &se))
                  return false;
            }
            for (i = 0u; i < coef_num; i++) {
               if (!vkn_bits_se(b, &se))
                  return false;
            }
         }
      }
   }
   return true;
}

/* 7.3.2.1 的 video_parameter_set_rbsp()：读到 vps_extension_flag；扩展出现时回 false
 * （本探针的 VPS 不带扩展，回 false 让比较报"解析不了"而不是拿错字段去比）。 */
static bool
vkn_parse_h265_vps(const uint8_t *rbsp, uint32_t bytes, VknH265VpsInfo *out)
{
   VknBits b;
   uint32_t v = 0u;
   uint32_t bit = 0u;
   uint32_t ordering = 0u;
   uint32_t i;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   /* vps_video_parameter_set_id(4)、base_layer_internal(1)、base_layer_available(1)、
    * max_layers_minus1(6)、max_sub_layers_minus1(3)、temporal_id_nesting(1)。 */
   if (!vkn_bits_u(&b, 4u, &out->vps_video_parameter_set_id) ||
       !vkn_bits_u(&b, 1u, &bit) || !vkn_bits_u(&b, 1u, &bit) ||
       !vkn_bits_u(&b, 6u, &v) || !vkn_bits_u(&b, 3u, &out->vps_max_sub_layers_minus1) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   /* vps_reserved_0xffff_16bits。 */
   if (!vkn_bits_u(&b, 16u, &v))
      return false;
   if (!vkn_h265_parse_ptl(&b, out->vps_max_sub_layers_minus1, &out->general_profile_idc,
                           &out->general_level_idc))
      return false;
   if (!vkn_bits_u(&b, 1u, &ordering))
      return false;
   i = ordering != 0u ? 0u : out->vps_max_sub_layers_minus1;
   for (; i <= out->vps_max_sub_layers_minus1 && i < 16u; i++) {
      if (!vkn_bits_ue(&b, &out->max_dec_pic_buffering_minus1) ||
          !vkn_bits_ue(&b, &out->max_num_reorder_pics) ||
          !vkn_bits_ue(&b, &out->max_latency_increase_plus1))
         return false;
   }
   if (!vkn_bits_u(&b, 6u, &v))
      return false;
   {
      uint32_t layer_sets = 0u;

      if (!vkn_bits_ue(&b, &layer_sets))
         return false;
      /* 每层集合的 layer_id_included_flag 位图：本探针只报 0 个附加集合。 */
      if (layer_sets != 0u)
         return false;
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   if (bit != 0u) {
      uint32_t timing = 0u;

      if (!vkn_bits_u(&b, 32u, &v) || !vkn_bits_u(&b, 32u, &v) ||
          !vkn_bits_u(&b, 1u, &timing))
         return false;
      if (timing != 0u) {
         uint32_t ticks = 0u;

         if (!vkn_bits_ue(&b, &ticks))
            return false;
      }
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   if (bit != 0u)
      return false;
   out->ok = true;
   return true;
}

/* 7.3.2.2 的 seq_parameter_set_rbsp()。本探针的 SPS：单子层、无缩放矩阵、无 PCM、无
 * 短期参考集（覆盖之后为 0）、无长期参考、无 VUI、无扩展。出现这些可选段时回 false，
 * 免得跳过写错把后面的字段读偏。 */
static bool
vkn_parse_h265_sps(const uint8_t *rbsp, uint32_t bytes, VknH265SpsInfo *out)
{
   VknBits b;
   uint32_t v = 0u;
   uint32_t bit = 0u;
   uint32_t ordering = 0u;
   uint32_t i;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   /* sps_video_parameter_set_id(4)、sps_max_sub_layers_minus1(3)、
    * sps_temporal_id_nesting_flag(1)。 */
   if (!vkn_bits_u(&b, 4u, &out->sps_video_parameter_set_id) ||
       !vkn_bits_u(&b, 3u, &out->sps_max_sub_layers_minus1) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   if (!vkn_h265_parse_ptl(&b, out->sps_max_sub_layers_minus1, &out->general_profile_idc,
                           &out->general_level_idc))
      return false;
   /* general_profile_space 与 general_tier_flag 是 PTL 的开头两位，本探针不比较，
    * ptl 里也不回填（要取时按那两位的位长另读，不能在已跳过的位置重读）。 */

   if (!vkn_bits_ue(&b, &out->sps_seq_parameter_set_id) ||
       !vkn_bits_ue(&b, &out->chroma_format_idc))
      return false;
   if (out->chroma_format_idc == 3u) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->separate_colour_plane_flag = bit != 0u;
   }
   if (!vkn_bits_ue(&b, &out->pic_width_in_luma_samples) ||
       !vkn_bits_ue(&b, &out->pic_height_in_luma_samples) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->conformance_window_flag = bit != 0u;
   if (out->conformance_window_flag) {
      if (!vkn_bits_ue(&b, &out->conf_win_left_offset) ||
          !vkn_bits_ue(&b, &out->conf_win_right_offset) ||
          !vkn_bits_ue(&b, &out->conf_win_top_offset) ||
          !vkn_bits_ue(&b, &out->conf_win_bottom_offset))
         return false;
   }
   if (!vkn_bits_ue(&b, &out->bit_depth_luma_minus8) ||
       !vkn_bits_ue(&b, &out->bit_depth_chroma_minus8) ||
       !vkn_bits_ue(&b, &out->log2_max_pic_order_cnt_lsb_minus4) ||
       !vkn_bits_u(&b, 1u, &ordering))
      return false;
   out->sps_sub_layer_ordering_info_present_flag = ordering != 0u;
   i = ordering != 0u ? 0u : out->sps_max_sub_layers_minus1;
   for (; i <= out->sps_max_sub_layers_minus1 && i < 16u; i++) {
      if (!vkn_bits_ue(&b, &out->max_dec_pic_buffering_minus1) ||
          !vkn_bits_ue(&b, &out->max_num_reorder_pics) ||
          !vkn_bits_ue(&b, &out->max_latency_increase_plus1))
         return false;
   }
   if (!vkn_bits_ue(&b, &out->log2_min_luma_coding_block_size_minus3) ||
       !vkn_bits_ue(&b, &out->log2_diff_max_min_luma_coding_block_size) ||
       !vkn_bits_ue(&b, &out->log2_min_luma_transform_block_size_minus2) ||
       !vkn_bits_ue(&b, &out->log2_diff_max_min_luma_transform_block_size) ||
       !vkn_bits_ue(&b, &out->max_transform_hierarchy_depth_inter) ||
       !vkn_bits_ue(&b, &out->max_transform_hierarchy_depth_intra) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->scaling_list_enabled_flag = bit != 0u;
   if (out->scaling_list_enabled_flag) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->sps_scaling_list_data_present_flag = bit != 0u;
      if (out->sps_scaling_list_data_present_flag &&
          !vkn_h265_skip_scaling_list_data(&b))
         return false;
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->amp_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->sample_adaptive_offset_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->pcm_enabled_flag = bit != 0u;
   if (out->pcm_enabled_flag) {
      /* pcm_sample_bit_depth_luma/chroma(4+4)、两个 ue、pcm_loop_filter_disabled(1)。 */
      uint32_t pcm_v = 0u;
      uint32_t loop = 0u;

      if (!vkn_bits_u(&b, 4u, &pcm_v) || !vkn_bits_u(&b, 4u, &pcm_v) ||
          !vkn_bits_ue(&b, &pcm_v) || !vkn_bits_ue(&b, &pcm_v) ||
          !vkn_bits_u(&b, 1u, &loop))
         return false;
   }
   if (!vkn_bits_ue(&b, &out->num_short_term_ref_pic_sets))
      return false;
   if (out->num_short_term_ref_pic_sets != 0u)
      return false;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->long_term_ref_pics_present_flag = bit != 0u;
   if (out->long_term_ref_pics_present_flag) {
      uint32_t count = 0u;
      uint32_t bits_per_poc;

      if (!vkn_bits_ue(&b, &count))
         return false;
      out->num_long_term_ref_pics_sps = count;
      bits_per_poc = out->log2_max_pic_order_cnt_lsb_minus4 + 4u;
      for (i = 0u; i < count && i < 64u; i++) {
         uint32_t used = 0u;

         if (!vkn_bits_u(&b, bits_per_poc, &v) || !vkn_bits_u(&b, 1u, &used))
            return false;
      }
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->sps_temporal_mvp_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->strong_intra_smoothing_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->vui_parameters_present_flag = bit != 0u;
   /* VUI 与 sps_extension_flag 之后的内容不在本探针的比较范围（应用与驱动都不改
    * VUI），到此为止：真实的 H.265 码流一般带 VUI，继续往下要解析 HRD，没必要。 */
   out->ok = true;
   return true;
}

/* 7.3.2.3 的 pic_parameter_set_rbsp()。 */
static bool
vkn_parse_h265_pps(const uint8_t *rbsp, uint32_t bytes, VknH265PpsInfo *out)
{
   VknBits b;
   uint32_t v = 0u;
   uint32_t bit = 0u;
   int32_t se = 0;

   memset(out, 0, sizeof(out[0]));
   vkn_bits_init(&b, rbsp, bytes);
   if (!vkn_bits_ue(&b, &out->pps_pic_parameter_set_id) ||
       !vkn_bits_ue(&b, &out->pps_seq_parameter_set_id) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->dependent_slice_segments_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->output_flag_present_flag = bit != 0u;
   if (!vkn_bits_u(&b, 3u, &out->num_extra_slice_header_bits) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->sign_data_hiding_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->cabac_init_present_flag = bit != 0u;
   if (!vkn_bits_ue(&b, &out->num_ref_idx_l0_default_active_minus1) ||
       !vkn_bits_ue(&b, &out->num_ref_idx_l1_default_active_minus1) ||
       !vkn_bits_se(&b, &se))
      return false;
   out->init_qp_minus26 = se;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->constrained_intra_pred_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->transform_skip_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->cu_qp_delta_enabled_flag = bit != 0u;
   if (out->cu_qp_delta_enabled_flag) {
      if (!vkn_bits_ue(&b, &out->diff_cu_qp_delta_depth))
         return false;
   }
   if (!vkn_bits_se(&b, &se))
      return false;
   out->pps_cb_qp_offset = se;
   if (!vkn_bits_se(&b, &se))
      return false;
   out->pps_cr_qp_offset = se;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->pps_slice_chroma_qp_offsets_present_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->weighted_pred_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->weighted_bipred_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->transquant_bypass_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->tiles_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->entropy_coding_sync_enabled_flag = bit != 0u;
   if (out->tiles_enabled_flag) {
      uint32_t cols = 0u;
      uint32_t rows = 0u;
      uint32_t uniform = 0u;

      if (!vkn_bits_ue(&b, &cols) || !vkn_bits_ue(&b, &rows) ||
          !vkn_bits_u(&b, 1u, &uniform))
         return false;
      if (uniform == 0u) {
         uint32_t i;

         for (i = 0u; i < cols; i++) {
            if (!vkn_bits_ue(&b, &v))
               return false;
         }
         for (i = 0u; i < rows; i++) {
            if (!vkn_bits_ue(&b, &v))
               return false;
         }
      }
      if (!vkn_bits_u(&b, 1u, &bit))
         return false; /* loop_filter_across_tiles_enabled_flag */
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->pps_loop_filter_across_slices_enabled_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->deblocking_filter_control_present_flag = bit != 0u;
   if (out->deblocking_filter_control_present_flag) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->deblocking_filter_override_enabled_flag = bit != 0u;
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
      out->pps_deblocking_filter_disabled_flag = bit != 0u;
      if (!out->pps_deblocking_filter_disabled_flag) {
         if (!vkn_bits_se(&b, &se))
            return false;
         out->pps_beta_offset_div2 = se;
         if (!vkn_bits_se(&b, &se))
            return false;
         out->pps_tc_offset_div2 = se;
      }
   }
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->pps_scaling_list_data_present_flag = bit != 0u;
   if (out->pps_scaling_list_data_present_flag &&
       !vkn_h265_skip_scaling_list_data(&b))
      return false;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->lists_modification_present_flag = bit != 0u;
   if (!vkn_bits_ue(&b, &out->log2_parallel_merge_level_minus2) ||
       !vkn_bits_u(&b, 1u, &bit))
      return false;
   out->slice_segment_header_extension_present_flag = bit != 0u;
   if (!vkn_bits_u(&b, 1u, &bit))
      return false;
   out->pps_extension_present_flag = bit != 0u;
   if (out->pps_extension_present_flag)
      return false;
   out->ok = true;
   return true;
}

/* 7.3.6.1 的 slice_segment_header()：只读到 slice_pic_order_cnt_lsb。段必须是这一帧
 * 的第一段（一帧一片），因此不跳 slice_segment_address；覆盖之后的 PPS 使
 * num_extra_slice_header_bits、output_flag_present_flag 与 dependent_slice 都为 0。 */
static bool
vkn_parse_h265_slice(const uint8_t *rbsp, uint32_t bytes, uint32_t nal_type,
                     const VknH265PpsInfo *pps, const VknH265SpsInfo *sps,
                     VknH265SliceInfo *out)
{
   VknBits b;
   uint32_t bit = 0u;

   memset(out, 0, sizeof(out[0]));
   out->nal_type = nal_type;
   vkn_bits_init(&b, rbsp, bytes);
   if (!vkn_bits_u(&b, 1u, &out->first_slice_segment_in_pic_flag))
      return false;
   /* IRAP（16～23）之后有 no_output_of_prior_pics_flag。 */
   if (nal_type >= 16u && nal_type <= 23u) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
   }
   if (!vkn_bits_ue(&b, &out->slice_pic_parameter_set_id))
      return false;
   if (out->first_slice_segment_in_pic_flag == 0u) {
      if (pps->dependent_slice_segments_enabled_flag) {
         if (!vkn_bits_u(&b, 1u, &bit))
            return false;
      }
      /* slice_segment_address 的位长按 PicSizeInCtbsY 算，本探针不解析非首段。 */
      return false;
   }
   if (!vkn_bits_ue(&b, &out->slice_type))
      return false;
   if (pps->output_flag_present_flag) {
      if (!vkn_bits_u(&b, 1u, &bit))
         return false;
   }
   if (sps->separate_colour_plane_flag) {
      if (!vkn_bits_u(&b, 2u, &bit))
         return false;
   }
   if (nal_type != 19u && nal_type != 20u) {
      if (!vkn_bits_u(&b, sps->log2_max_pic_order_cnt_lsb_minus4 + 4u,
                      &out->slice_pic_order_cnt_lsb))
         return false;
   }
   out->ok = true;
   return true;
}

/* H.265 的 NAL 头是两字节：forbidden_zero(1)、nal_unit_type(6)、nuh_layer_id(6)、
 * nuh_temporal_id_plus1(3)。vkn_next_nal 的类型按 H.264 的五位取，这里另取一份。 */
static bool
vkn_next_nal_h265(const uint8_t *data, uint32_t size, uint32_t *cursor,
                  const uint8_t **nal, uint32_t *nal_bytes, uint32_t *nal_type)
{
   uint32_t sc;
   uint32_t start;
   uint32_t next;
   uint32_t len;

   sc = vkn_scan_start(data, size, *cursor);
   if (sc >= size)
      return false;
   start = sc + ((data[sc + 2u] == 1u) ? 3u : 4u);
   next = vkn_scan_start(data, size, start);
   len = next - start;
   while (len > 0u && data[start + len - 1u] == 0u)
      len--;
   if (len < 2u) {
      *cursor = next;
      return false;
   }
   *nal = data + start;
   *nal_bytes = len;
   *nal_type = (uint32_t)((data[start] >> 1) & 0x3Fu);
   *cursor = next;
   return true;
}

/* 码流里找第一个指定类型的 H.265 NAL，去掉防竞争字节之后交给解析函数。 */
static bool
vkn_find_nal_h265(const uint8_t *data, uint32_t size, uint32_t want_type,
                  uint8_t *rbsp, uint32_t rbsp_cap, uint32_t *rbsp_size,
                  uint32_t *nal_bytes)
{
   uint32_t cursor = 0u;
   const uint8_t *nal = NULL;
   uint32_t len = 0u;
   uint32_t type = 0u;

   while (vkn_next_nal_h265(data, size, &cursor, &nal, &len, &type)) {
      if (type == want_type) {
         *rbsp_size = vkn_nal_unescape(nal, len, rbsp, rbsp_cap, 2u);
         if (nal_bytes != NULL)
            *nal_bytes = len;
         return *rbsp_size != 0u;
      }
   }
   return false;
}

/* 本探针按 FFmpeg 的缺省填法造的一份 H.265 参数集：Main、单子层、4:2:0、8 位；SPS 的
 * 最小 CU 取 16×16（log2_min_luma_coding_block_size_minus3 = 1、diff = 2，与 FFmpeg
 * 在 CTB 64 时首选的口径相同）、变换层次深度 4（库与硬件只收 0，覆盖表会改）；PPS
 * 的 deblocking_filter_control_present_flag 留 0（覆盖表钉成 1，H.265 的 PPS 因此
 * 必报 hasStdPPSOverrides，与 H.264 不同）。 */
typedef struct {
   StdVideoH265VideoParameterSet vps;
   StdVideoH265DecPicBufMgr vps_dpb;
   StdVideoH265ProfileTierLevel vps_ptl;
   StdVideoH265SequenceParameterSet sps;
   StdVideoH265DecPicBufMgr sps_dpb;
   StdVideoH265ProfileTierLevel sps_ptl;
   StdVideoH265PictureParameterSet pps;
} VknH265Units;

static void
vkn_h265_units_ffmpeg(VknH265Units *u, uint32_t width, uint32_t height, uint8_t pps_id)
{
   memset(u, 0, sizeof(u[0]));

   /* PTL：Main、level 5.0（general_level_idc 150）、Main tier。 */
   u->vps_ptl.general_profile_idc = STD_VIDEO_H265_PROFILE_IDC_MAIN;
   u->vps_ptl.general_level_idc = STD_VIDEO_H265_LEVEL_IDC_5_0;
   u->vps_ptl.flags.general_tier_flag = 0u;
   u->vps_ptl.flags.general_progressive_source_flag = 1u;
   u->vps_ptl.flags.general_frame_only_constraint_flag = 1u;
   u->sps_ptl = u->vps_ptl;

   /* 应用给的 DPB 三项（覆盖表取库的 2/0/0）。 */
   u->vps_dpb.max_dec_pic_buffering_minus1[0] = 4u;
   u->sps_dpb.max_dec_pic_buffering_minus1[0] = 4u;

   u->vps.flags.vps_temporal_id_nesting_flag = 1u;
   u->vps.flags.vps_sub_layer_ordering_info_present_flag = 1u;
   u->vps.vps_video_parameter_set_id = 0u;
   u->vps.vps_max_sub_layers_minus1 = 0u;
   u->vps.pDecPicBufMgr = &u->vps_dpb;
   u->vps.pProfileTierLevel = &u->vps_ptl;

   u->sps.flags.sps_temporal_id_nesting_flag = 1u;
   u->sps.chroma_format_idc = STD_VIDEO_H265_CHROMA_FORMAT_IDC_420;
   u->sps.pic_width_in_luma_samples = width;
   u->sps.pic_height_in_luma_samples = height;
   u->sps.sps_video_parameter_set_id = 0u;
   u->sps.sps_max_sub_layers_minus1 = 0u;
   u->sps.sps_seq_parameter_set_id = 0u;
   u->sps.log2_max_pic_order_cnt_lsb_minus4 = 2u;
   u->sps.flags.sps_sub_layer_ordering_info_present_flag = 1u;
   u->sps_dpb.max_dec_pic_buffering_minus1[0] = 4u;
   u->sps_dpb.max_num_reorder_pics[0] = 2u;
   u->sps_dpb.max_latency_increase_plus1[0] = 0u;
   u->sps.log2_min_luma_coding_block_size_minus3 = 1u;
   u->sps.log2_diff_max_min_luma_coding_block_size = 2u;
   u->sps.log2_min_luma_transform_block_size_minus2 = 0u;
   u->sps.log2_diff_max_min_luma_transform_block_size = 3u;
   /* 变换层次最大深度 = log2(32/4) = 3（app 给合法的最深 3，覆盖表取库的 0）。 */
   u->sps.max_transform_hierarchy_depth_inter = 3u;
   u->sps.max_transform_hierarchy_depth_intra = 3u;
   u->sps.flags.amp_enabled_flag = 0u;
   u->sps.flags.sample_adaptive_offset_enabled_flag = 1u;
   u->sps.flags.pcm_enabled_flag = 0u;
   u->sps.flags.scaling_list_enabled_flag = 0u;
   u->sps.flags.long_term_ref_pics_present_flag = 0u;
   u->sps.flags.sps_temporal_mvp_enabled_flag = 0u;
   u->sps.flags.strong_intra_smoothing_enabled_flag = 1u;
   u->sps.flags.vui_parameters_present_flag = 0u;
   u->sps.num_short_term_ref_pic_sets = 0u;
   u->sps.pProfileTierLevel = &u->sps_ptl;
   u->sps.pDecPicBufMgr = &u->sps_dpb;

   u->pps.pps_pic_parameter_set_id = pps_id;
   u->pps.pps_seq_parameter_set_id = 0u;
   u->pps.sps_video_parameter_set_id = 0u;
   u->pps.num_extra_slice_header_bits = 0u;
   u->pps.num_ref_idx_l0_default_active_minus1 = 1u;
   u->pps.num_ref_idx_l1_default_active_minus1 = 1u;
   u->pps.init_qp_minus26 = 0;
   u->pps.flags.cu_qp_delta_enabled_flag = 1u;
   u->pps.diff_cu_qp_delta_depth = 0u;
   u->pps.flags.sign_data_hiding_enabled_flag = 0u;
   u->pps.flags.cabac_init_present_flag = 1u;
   u->pps.flags.output_flag_present_flag = 0u;
   u->pps.flags.weighted_pred_flag = 0u;
   u->pps.flags.weighted_bipred_flag = 0u;
   u->pps.flags.transquant_bypass_enabled_flag = 0u;
   u->pps.flags.tiles_enabled_flag = 0u;
   u->pps.flags.entropy_coding_sync_enabled_flag = 0u;
   u->pps.flags.dependent_slice_segments_enabled_flag = 0u;
   /* 这一个就是 FFmpeg 缺省 H.265 PPS 与库的差：覆盖表钉成 1。 */
   u->pps.flags.deblocking_filter_control_present_flag = 0u;
   u->pps.flags.pps_deblocking_filter_disabled_flag = 0u;
   u->pps.pps_beta_offset_div2 = 0;
   u->pps.pps_tc_offset_div2 = 0;
   u->pps.flags.deblocking_filter_override_enabled_flag = 0u;
   u->pps.flags.pps_scaling_list_data_present_flag = 0u;
   u->pps.log2_parallel_merge_level_minus2 = 0u;
   u->pps.flags.slice_segment_header_extension_present_flag = 0u;
   u->pps.flags.transform_skip_enabled_flag = 0u;
   u->pps.flags.constrained_intra_pred_flag = 0u;
}

/* 从标准结构取一份"应用给的值"（与 vkn_app_sps_info、vkn_app_pps_info 同形）。 */
static void
vkn_h265_app_vps_info(const StdVideoH265VideoParameterSet *vps, VknH265VpsInfo *out)
{
   memset(out, 0, sizeof(out[0]));
   out->vps_video_parameter_set_id = vps->vps_video_parameter_set_id;
   out->vps_max_sub_layers_minus1 = vps->vps_max_sub_layers_minus1;
   out->max_dec_pic_buffering_minus1 =
      vps->pDecPicBufMgr != NULL ? vps->pDecPicBufMgr->max_dec_pic_buffering_minus1[0] : 0u;
   out->max_num_reorder_pics =
      vps->pDecPicBufMgr != NULL ? vps->pDecPicBufMgr->max_num_reorder_pics[0] : 0u;
   out->max_latency_increase_plus1 =
      vps->pDecPicBufMgr != NULL ? vps->pDecPicBufMgr->max_latency_increase_plus1[0] : 0u;
   out->general_profile_idc =
      vps->pProfileTierLevel != NULL ? (uint32_t)vps->pProfileTierLevel->general_profile_idc : 0u;
   out->general_level_idc =
      vps->pProfileTierLevel != NULL ? (uint32_t)vps->pProfileTierLevel->general_level_idc : 0u;
   out->ok = true;
}

static void
vkn_h265_app_sps_info(const StdVideoH265SequenceParameterSet *sps, VknH265SpsInfo *out)
{
   memset(out, 0, sizeof(out[0]));
   out->general_profile_idc =
      sps->pProfileTierLevel != NULL ? (uint32_t)sps->pProfileTierLevel->general_profile_idc : 0u;
   out->general_level_idc =
      sps->pProfileTierLevel != NULL ? (uint32_t)sps->pProfileTierLevel->general_level_idc : 0u;
   out->sps_video_parameter_set_id = sps->sps_video_parameter_set_id;
   out->sps_max_sub_layers_minus1 = sps->sps_max_sub_layers_minus1;
   out->sps_seq_parameter_set_id = sps->sps_seq_parameter_set_id;
   out->chroma_format_idc = (uint32_t)sps->chroma_format_idc;
   out->pic_width_in_luma_samples = sps->pic_width_in_luma_samples;
   out->pic_height_in_luma_samples = sps->pic_height_in_luma_samples;
   out->conf_win_left_offset = sps->conf_win_left_offset;
   out->conf_win_right_offset = sps->conf_win_right_offset;
   out->conf_win_top_offset = sps->conf_win_top_offset;
   out->conf_win_bottom_offset = sps->conf_win_bottom_offset;
   out->bit_depth_luma_minus8 = sps->bit_depth_luma_minus8;
   out->bit_depth_chroma_minus8 = sps->bit_depth_chroma_minus8;
   out->log2_max_pic_order_cnt_lsb_minus4 = sps->log2_max_pic_order_cnt_lsb_minus4;
   out->max_dec_pic_buffering_minus1 =
      sps->pDecPicBufMgr != NULL ? sps->pDecPicBufMgr->max_dec_pic_buffering_minus1[0] : 0u;
   out->max_num_reorder_pics =
      sps->pDecPicBufMgr != NULL ? sps->pDecPicBufMgr->max_num_reorder_pics[0] : 0u;
   out->max_latency_increase_plus1 =
      sps->pDecPicBufMgr != NULL ? sps->pDecPicBufMgr->max_latency_increase_plus1[0] : 0u;
   out->log2_min_luma_coding_block_size_minus3 = sps->log2_min_luma_coding_block_size_minus3;
   out->log2_diff_max_min_luma_coding_block_size = sps->log2_diff_max_min_luma_coding_block_size;
   out->log2_min_luma_transform_block_size_minus2 =
      sps->log2_min_luma_transform_block_size_minus2;
   out->log2_diff_max_min_luma_transform_block_size =
      sps->log2_diff_max_min_luma_transform_block_size;
   out->max_transform_hierarchy_depth_inter = sps->max_transform_hierarchy_depth_inter;
   out->max_transform_hierarchy_depth_intra = sps->max_transform_hierarchy_depth_intra;
   out->num_short_term_ref_pic_sets = sps->num_short_term_ref_pic_sets;
   out->num_long_term_ref_pics_sps = sps->num_long_term_ref_pics_sps;
   out->separate_colour_plane_flag = sps->flags.separate_colour_plane_flag != 0u;
   out->conformance_window_flag = sps->flags.conformance_window_flag != 0u;
   out->sps_sub_layer_ordering_info_present_flag =
      sps->flags.sps_sub_layer_ordering_info_present_flag != 0u;
   out->scaling_list_enabled_flag = sps->flags.scaling_list_enabled_flag != 0u;
   out->sps_scaling_list_data_present_flag =
      sps->flags.sps_scaling_list_data_present_flag != 0u;
   out->amp_enabled_flag = sps->flags.amp_enabled_flag != 0u;
   out->sample_adaptive_offset_enabled_flag =
      sps->flags.sample_adaptive_offset_enabled_flag != 0u;
   out->pcm_enabled_flag = sps->flags.pcm_enabled_flag != 0u;
   out->long_term_ref_pics_present_flag = sps->flags.long_term_ref_pics_present_flag != 0u;
   out->sps_temporal_mvp_enabled_flag = sps->flags.sps_temporal_mvp_enabled_flag != 0u;
   out->strong_intra_smoothing_enabled_flag =
      sps->flags.strong_intra_smoothing_enabled_flag != 0u;
   out->vui_parameters_present_flag = sps->flags.vui_parameters_present_flag != 0u;
   out->sps_extension_present_flag = sps->flags.sps_extension_present_flag != 0u;
   out->ok = true;
}

static void
vkn_h265_app_pps_info(const StdVideoH265PictureParameterSet *pps, VknH265PpsInfo *out)
{
   memset(out, 0, sizeof(out[0]));
   out->pps_pic_parameter_set_id = pps->pps_pic_parameter_set_id;
   out->pps_seq_parameter_set_id = pps->pps_seq_parameter_set_id;
   out->sps_video_parameter_set_id = pps->sps_video_parameter_set_id;
   out->num_extra_slice_header_bits = pps->num_extra_slice_header_bits;
   out->num_ref_idx_l0_default_active_minus1 = pps->num_ref_idx_l0_default_active_minus1;
   out->num_ref_idx_l1_default_active_minus1 = pps->num_ref_idx_l1_default_active_minus1;
   out->init_qp_minus26 = pps->init_qp_minus26;
   out->diff_cu_qp_delta_depth = pps->diff_cu_qp_delta_depth;
   out->pps_cb_qp_offset = pps->pps_cb_qp_offset;
   out->pps_cr_qp_offset = pps->pps_cr_qp_offset;
   out->pps_beta_offset_div2 = pps->pps_beta_offset_div2;
   out->pps_tc_offset_div2 = pps->pps_tc_offset_div2;
   out->log2_parallel_merge_level_minus2 = pps->log2_parallel_merge_level_minus2;
   out->dependent_slice_segments_enabled_flag =
      pps->flags.dependent_slice_segments_enabled_flag != 0u;
   out->output_flag_present_flag = pps->flags.output_flag_present_flag != 0u;
   out->sign_data_hiding_enabled_flag = pps->flags.sign_data_hiding_enabled_flag != 0u;
   out->cabac_init_present_flag = pps->flags.cabac_init_present_flag != 0u;
   out->constrained_intra_pred_flag = pps->flags.constrained_intra_pred_flag != 0u;
   out->transform_skip_enabled_flag = pps->flags.transform_skip_enabled_flag != 0u;
   out->cu_qp_delta_enabled_flag = pps->flags.cu_qp_delta_enabled_flag != 0u;
   out->pps_slice_chroma_qp_offsets_present_flag =
      pps->flags.pps_slice_chroma_qp_offsets_present_flag != 0u;
   out->weighted_pred_flag = pps->flags.weighted_pred_flag != 0u;
   out->weighted_bipred_flag = pps->flags.weighted_bipred_flag != 0u;
   out->transquant_bypass_enabled_flag = pps->flags.transquant_bypass_enabled_flag != 0u;
   out->tiles_enabled_flag = pps->flags.tiles_enabled_flag != 0u;
   out->entropy_coding_sync_enabled_flag = pps->flags.entropy_coding_sync_enabled_flag != 0u;
   out->pps_loop_filter_across_slices_enabled_flag =
      pps->flags.pps_loop_filter_across_slices_enabled_flag != 0u;
   out->deblocking_filter_control_present_flag =
      pps->flags.deblocking_filter_control_present_flag != 0u;
   out->deblocking_filter_override_enabled_flag =
      pps->flags.deblocking_filter_override_enabled_flag != 0u;
   out->pps_deblocking_filter_disabled_flag =
      pps->flags.pps_deblocking_filter_disabled_flag != 0u;
   out->pps_scaling_list_data_present_flag =
      pps->flags.pps_scaling_list_data_present_flag != 0u;
   out->lists_modification_present_flag = pps->flags.lists_modification_present_flag != 0u;
   out->slice_segment_header_extension_present_flag =
      pps->flags.slice_segment_header_extension_present_flag != 0u;
   out->pps_extension_present_flag = pps->flags.pps_extension_present_flag != 0u;
   out->ok = true;
}

/* 驱动覆盖表（panvk_video_enc_params.c 的 H.265 三支）的一份拷贝：输入应用的结构，
 * 写覆盖之后的值与"改过"的三位。库的常量在这里照抄，注释写依据。 */
typedef struct {
   VknH265VpsInfo vps;
   VknH265SpsInfo sps;
   VknH265PpsInfo pps;
   bool vps_changed;
   bool sps_changed;
   bool pps_changed;
} VknH265Expect;

static void
vkn_h265_expected(const VknH265Units *units, VknH265Expect *out)
{
   memset(out, 0, sizeof(out[0]));
   vkn_h265_app_vps_info(&units->vps, &out->vps);
   vkn_h265_app_sps_info(&units->sps, &out->sps);
   vkn_h265_app_pps_info(&units->pps, &out->pps);

   /* VPS：子层与 DPB 三项随 SPS（venc_h265_ps.c 的 ps_init 写同一组值；
    * VENC_H265_MAX_DEC_PIC_BUFFERING_MINUS1 = 2）。 */
   if (out->vps.vps_max_sub_layers_minus1 != 0u) {
      out->vps.vps_max_sub_layers_minus1 = 0u;
      out->vps_changed = true;
   }
   if (out->vps.max_dec_pic_buffering_minus1 != 2u) {
      out->vps.max_dec_pic_buffering_minus1 = 2u;
      out->vps_changed = true;
   }
   if (out->vps.max_num_reorder_pics != 0u) {
      out->vps.max_num_reorder_pics = 0u;
      out->vps_changed = true;
   }
   if (out->vps.max_latency_increase_plus1 != 0u) {
      out->vps.max_latency_increase_plus1 = 0u;
      out->vps_changed = true;
   }

   /* SPS：宽高按 8 对齐、补的像素进右下窗口（参考脚本）。 */
   {
      const uint32_t aw = (out->sps.pic_width_in_luma_samples + 7u) / 8u * 8u;
      const uint32_t ah = (out->sps.pic_height_in_luma_samples + 7u) / 8u * 8u;

      if (out->sps.pic_width_in_luma_samples != aw) {
         out->sps.pic_width_in_luma_samples = aw;
         out->sps_changed = true;
      }
      if (out->sps.pic_height_in_luma_samples != ah) {
         out->sps.pic_height_in_luma_samples = ah;
         out->sps_changed = true;
      }
      if (aw != units->sps.pic_width_in_luma_samples ||
          ah != units->sps.pic_height_in_luma_samples) {
         if (!out->sps.conformance_window_flag) {
            out->sps.conformance_window_flag = true;
            out->sps_changed = true;
         }
         if (aw != units->sps.pic_width_in_luma_samples &&
             out->sps.conf_win_right_offset == units->sps.conf_win_right_offset) {
            out->sps.conf_win_right_offset += (aw - units->sps.pic_width_in_luma_samples) / 2u;
            out->sps_changed = true;
         }
         if (ah != units->sps.pic_height_in_luma_samples &&
             out->sps.conf_win_bottom_offset == units->sps.conf_win_bottom_offset) {
            out->sps.conf_win_bottom_offset += (ah - units->sps.pic_height_in_luma_samples) / 2u;
            out->sps_changed = true;
         }
      }
   }
   /* CTU 64×64、最小 CU 8×8（0 与 3）；变换块 4×4～32×32（0 与 3）。 */
   if (out->sps.log2_min_luma_coding_block_size_minus3 != 0u) {
      out->sps.log2_min_luma_coding_block_size_minus3 = 0u;
      out->sps_changed = true;
   }
   if (out->sps.log2_diff_max_min_luma_coding_block_size != 3u) {
      out->sps.log2_diff_max_min_luma_coding_block_size = 3u;
      out->sps_changed = true;
   }
   if (out->sps.log2_min_luma_transform_block_size_minus2 != 0u) {
      out->sps.log2_min_luma_transform_block_size_minus2 = 0u;
      out->sps_changed = true;
   }
   if (out->sps.log2_diff_max_min_luma_transform_block_size != 3u) {
      out->sps.log2_diff_max_min_luma_transform_block_size = 3u;
      out->sps_changed = true;
   }
   if (out->sps.max_transform_hierarchy_depth_inter != 0u) {
      out->sps.max_transform_hierarchy_depth_inter = 0u;
      out->sps_changed = true;
   }
   if (out->sps.max_transform_hierarchy_depth_intra != 0u) {
      out->sps.max_transform_hierarchy_depth_intra = 0u;
      out->sps_changed = true;
   }
   if (out->sps.amp_enabled_flag) {
      out->sps.amp_enabled_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.long_term_ref_pics_present_flag) {
      out->sps.long_term_ref_pics_present_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.sps_temporal_mvp_enabled_flag) {
      out->sps.sps_temporal_mvp_enabled_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.pcm_enabled_flag) {
      out->sps.pcm_enabled_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.scaling_list_enabled_flag) {
      out->sps.scaling_list_enabled_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.separate_colour_plane_flag) {
      out->sps.separate_colour_plane_flag = false;
      out->sps_changed = true;
   }
   if (out->sps.sps_max_sub_layers_minus1 != 0u) {
      out->sps.sps_max_sub_layers_minus1 = 0u;
      out->sps_changed = true;
   }
   if (out->sps.max_dec_pic_buffering_minus1 != 2u) {
      out->sps.max_dec_pic_buffering_minus1 = 2u;
      out->sps_changed = true;
   }
   if (out->sps.max_num_reorder_pics != 0u) {
      out->sps.max_num_reorder_pics = 0u;
      out->sps_changed = true;
   }
   if (out->sps.max_latency_increase_plus1 != 0u) {
      out->sps.max_latency_increase_plus1 = 0u;
      out->sps_changed = true;
   }
   if (out->sps.num_short_term_ref_pic_sets != 0u) {
      out->sps.num_short_term_ref_pic_sets = 0u;
      out->sps_changed = true;
   }

   /* PPS：逐项取库的取值（表见 panvk_video_enc_override_h265_pps 的注释）。 */
#define VKN_H265_PPS_SET(field, value)                                         \
   do {                                                                       \
      if (out->pps.field != (value)) {                                       \
         out->pps.field = (value);                                           \
         out->pps_changed = true;                                            \
      }                                                                       \
   } while (false)

   VKN_H265_PPS_SET(num_ref_idx_l0_default_active_minus1, 0u);
   VKN_H265_PPS_SET(num_ref_idx_l1_default_active_minus1, 0u);
   VKN_H265_PPS_SET(init_qp_minus26, 0);
   VKN_H265_PPS_SET(cu_qp_delta_enabled_flag, true);
   VKN_H265_PPS_SET(diff_cu_qp_delta_depth, 0u);
   VKN_H265_PPS_SET(sign_data_hiding_enabled_flag, false);
   VKN_H265_PPS_SET(cabac_init_present_flag, true);
   VKN_H265_PPS_SET(output_flag_present_flag, false);
   VKN_H265_PPS_SET(num_extra_slice_header_bits, 0u);
   VKN_H265_PPS_SET(weighted_pred_flag, false);
   VKN_H265_PPS_SET(weighted_bipred_flag, false);
   VKN_H265_PPS_SET(transquant_bypass_enabled_flag, false);
   VKN_H265_PPS_SET(tiles_enabled_flag, false);
   VKN_H265_PPS_SET(entropy_coding_sync_enabled_flag, false);
   VKN_H265_PPS_SET(dependent_slice_segments_enabled_flag, false);
   VKN_H265_PPS_SET(deblocking_filter_control_present_flag, true);
   VKN_H265_PPS_SET(pps_deblocking_filter_disabled_flag, false);
   VKN_H265_PPS_SET(pps_beta_offset_div2, 0);
   VKN_H265_PPS_SET(pps_tc_offset_div2, 0);
   VKN_H265_PPS_SET(deblocking_filter_override_enabled_flag, false);
   VKN_H265_PPS_SET(pps_scaling_list_data_present_flag, false);
   VKN_H265_PPS_SET(log2_parallel_merge_level_minus2, 0u);
   VKN_H265_PPS_SET(slice_segment_header_extension_present_flag, false);
   VKN_H265_PPS_SET(transform_skip_enabled_flag, false);
   VKN_H265_PPS_SET(constrained_intra_pred_flag, false);
#undef VKN_H265_PPS_SET
}

/* 这一份参数集在取回之后是否"改过"：按覆盖表逐项比。retrieved 与 expect 的字段
 * 都齐全时直接整块比（changed 标记只增不减，没有别的写者）。 */
static bool
vkn_h265_pps_equal(const VknH265PpsInfo *a, const VknH265PpsInfo *b)
{
#define VKN_H265_PPS_EQ(field) (a->field == b->field)
   return VKN_H265_PPS_EQ(pps_pic_parameter_set_id) &&
          VKN_H265_PPS_EQ(pps_seq_parameter_set_id) &&
          VKN_H265_PPS_EQ(sps_video_parameter_set_id) &&
          VKN_H265_PPS_EQ(num_extra_slice_header_bits) &&
          VKN_H265_PPS_EQ(num_ref_idx_l0_default_active_minus1) &&
          VKN_H265_PPS_EQ(num_ref_idx_l1_default_active_minus1) &&
          VKN_H265_PPS_EQ(init_qp_minus26) &&
          VKN_H265_PPS_EQ(diff_cu_qp_delta_depth) &&
          VKN_H265_PPS_EQ(pps_cb_qp_offset) &&
          VKN_H265_PPS_EQ(pps_cr_qp_offset) &&
          VKN_H265_PPS_EQ(pps_beta_offset_div2) &&
          VKN_H265_PPS_EQ(pps_tc_offset_div2) &&
          VKN_H265_PPS_EQ(log2_parallel_merge_level_minus2) &&
          VKN_H265_PPS_EQ(dependent_slice_segments_enabled_flag) &&
          VKN_H265_PPS_EQ(output_flag_present_flag) &&
          VKN_H265_PPS_EQ(sign_data_hiding_enabled_flag) &&
          VKN_H265_PPS_EQ(cabac_init_present_flag) &&
          VKN_H265_PPS_EQ(constrained_intra_pred_flag) &&
          VKN_H265_PPS_EQ(transform_skip_enabled_flag) &&
          VKN_H265_PPS_EQ(cu_qp_delta_enabled_flag) &&
          VKN_H265_PPS_EQ(pps_slice_chroma_qp_offsets_present_flag) &&
          VKN_H265_PPS_EQ(weighted_pred_flag) &&
          VKN_H265_PPS_EQ(weighted_bipred_flag) &&
          VKN_H265_PPS_EQ(transquant_bypass_enabled_flag) &&
          VKN_H265_PPS_EQ(tiles_enabled_flag) &&
          VKN_H265_PPS_EQ(entropy_coding_sync_enabled_flag) &&
          VKN_H265_PPS_EQ(pps_loop_filter_across_slices_enabled_flag) &&
          VKN_H265_PPS_EQ(deblocking_filter_control_present_flag) &&
          VKN_H265_PPS_EQ(deblocking_filter_override_enabled_flag) &&
          VKN_H265_PPS_EQ(pps_deblocking_filter_disabled_flag) &&
          VKN_H265_PPS_EQ(pps_scaling_list_data_present_flag) &&
          VKN_H265_PPS_EQ(lists_modification_present_flag) &&
          VKN_H265_PPS_EQ(slice_segment_header_extension_present_flag) &&
          VKN_H265_PPS_EQ(pps_extension_present_flag);
#undef VKN_H265_PPS_EQ
}

/* --------------------------------------------------------------- */
/* 7b. 只吃数据的自检（-selftest）                                   */
/* --------------------------------------------------------------- */

/* 钉住解析器与换算表：片缓冲的起始码与"一帧一片"、NAL 载荷超过缓冲容量时的部分
 * 复制、3 字节 High PPS 的 more_rbsp_data、level 枚举到语法值的换算。这些是整链
 * （-params、-h264、-hevc）依赖的纯数据判断，板上由各编码组覆盖；本组不建任何
 * Vulkan 对象，可在电脑上直接运行。 */
static void
vkn_selfcheck(void)
{
   VknChecks c;

   /* 片：缓冲以四字节起始码开头，载荷远大于 RBSP 缓冲的 512 字节。 */
   {
      static uint8_t buf[600];
      static uint8_t two[16];
      static uint8_t rbsp[512];
      VknBitWriter w;
      VknSpsInfo sps;
      VknPpsInfo pps;
      VknSliceInfo info;
      uint32_t cursor = 0u;
      const uint8_t *nal = NULL;
      uint32_t nal_len = 0u;
      uint32_t nal_type = 0u;
      const uint8_t *extra = NULL;
      uint32_t extra_len = 0u;
      uint32_t extra_type = 0u;
      uint32_t rbsp_size;
      bool second;

      memset(buf, 0x11, sizeof(buf));
      buf[0] = 0u;
      buf[1] = 0u;
      buf[2] = 0u;
      buf[3] = 1u; /* 00 00 00 01 */
      buf[4] = 0x65u; /* nal_ref_idc 3、type 5 */
      vkn_bw_init(&w, buf + 5u, 5u);
      vkn_bw_ue(&w, 0u);     /* first_mb_in_slice */
      vkn_bw_ue(&w, 7u);     /* slice_type 7（全 I） */
      vkn_bw_ue(&w, 0u);     /* pic_parameter_set_id */
      vkn_bw_u(&w, 8u, 0u);  /* frame_num */
      vkn_bw_ue(&w, 2u);     /* idr_pic_id */
      vkn_bw_u(&w, 8u, 0u);  /* pic_order_cnt_lsb */
      vkn_bw_u(&w, 2u, 0u);  /* no_output_of_prior_pics、long_term_reference */
      vkn_bw_ue(&w, 16u);    /* slice_qp_delta -8（se 的码号 16） */
      /* buf[10] 之后是 0x11 的片数据，解析片头用不到。 */

      memset(&sps, 0, sizeof(sps));
      sps.log2_max_frame_num_minus4 = 4u;
      sps.pic_order_cnt_type = 0u;
      sps.log2_max_pic_order_cnt_lsb_minus4 = 4u;
      sps.frame_mbs_only_flag = true;
      memset(&pps, 0, sizeof(pps));

      memset(&c, 0, sizeof(c));
      /* 把 buf[0] 当 NAL 头（0x00 的 type 是 0），这里要先成立"首字节是起始码
       * 的首字节"这个前提：条件不成立时 buf[0] 的低 5 位不为 0，消息写的是这一事实
       * 。 */
      vkn_expect(&c, (buf[0] & 0x1Fu) == 0u, "the test buffer's first byte 0x%02x is "
                 "not a start code byte",
                 (unsigned)buf[0]);
      vkn_expect(&c, vkn_next_nal(buf, (uint32_t)VKN_COUNT_OF(buf), &cursor, &nal,
                                  &nal_len, &nal_type) &&
                    nal == buf + 4u && nal_type == 5u &&
                    nal_len == (uint32_t)VKN_COUNT_OF(buf) - 4u,
                 "vkn_next_nal did not find the slice NAL behind the start code");
      second = vkn_next_nal(buf, (uint32_t)VKN_COUNT_OF(buf), &cursor, &extra, &extra_len,
                            &extra_type);
      vkn_expect(&c, !second, "the one-slice check reports a second NAL in a one-NAL buffer");
      rbsp_size = (nal == NULL)
                     ? 0u
                     : vkn_nal_unescape(nal, nal_len, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 1u);
      vkn_expect(&c, rbsp_size == (uint32_t)VKN_COUNT_OF(rbsp),
                 "the RBSP cap was not reached (%u bytes)", (unsigned)rbsp_size);
      vkn_expect(&c, rbsp_size != 0u &&
                    vkn_parse_slice(rbsp, rbsp_size, 0x65u, &sps, &pps, &info) &&
                    info.first_mb_in_slice == 0u && info.slice_type == 7u &&
                    info.pic_parameter_set_id == 0u && info.frame_num == 0u &&
                    info.idr_pic_id == 2u && info.pic_order_cnt_lsb == 0u &&
                    info.slice_qp_delta == -8 && info.cabac_init_idc == 0u &&
                    vkn_slice_qp(&pps, &info) == 18,
                 "the slice header was not parsed as written");

      /* 两个 NAL 的缓冲要能被"一帧一片"的检查发现。 */
      memset(two, 0x11, sizeof(two));
      two[0] = 0u;
      two[1] = 0u;
      two[2] = 0u;
      two[3] = 1u;
      two[4] = 0x65u;
      two[6] = 0u;
      two[7] = 0u;
      two[8] = 0u;
      two[9] = 1u;
      two[10] = 0x41u;
      cursor = 0u;
      nal = NULL;
      vkn_expect(&c, vkn_next_nal(two, (uint32_t)VKN_COUNT_OF(two), &cursor, &nal,
                                  &nal_len, &nal_type) && nal_type == 5u,
                 "the first NAL of the two-NAL buffer is not type 5");
      vkn_expect(&c, vkn_next_nal(two, (uint32_t)VKN_COUNT_OF(two), &cursor, &extra,
                                  &extra_len, &extra_type) && extra_type == 1u,
                 "the second NAL of the two-NAL buffer was not found");
      vkn_test_fails("selfcheck-slice-nals", &c);
   }

   /* 片头与 SPS 的 POC 类型不一致：SPS 是类型 2，片头却按类型 0 写了 16 位的
    * pic_order_cnt_lsb（编码核的过渡片头，log2_max_pic_order_cnt_lsb_minus4 取 12）。
    * 解码端按类型 2 读，会把 POC 低位读进 dec_ref_pic_marking 与 slice_qp_delta；探针
    * 按类型 2 解析时 SliceQPY 必须落到 0～51 之外，-h264 的逐帧核对才能抓到这种错位。
    * 同一片头按 SPS 类型 0 读则正常（对照）。CABAC 的 P 片另核 cabac_init_idc。 */
   {
      static uint8_t rbsp[16];
      VknBitWriter w;
      VknSpsInfo sps;
      VknPpsInfo pps;
      VknSliceInfo info;
      bool parsed;

      memset(&sps, 0, sizeof(sps));
      sps.chroma_format_idc = 1u;
      sps.log2_max_frame_num_minus4 = 4u;
      sps.frame_mbs_only_flag = true;
      memset(&pps, 0, sizeof(pps));
      pps.entropy_coding_mode_flag = true;
      pps.pic_init_qp_minus26 = -8;

      vkn_bw_init(&w, rbsp, (uint32_t)VKN_COUNT_OF(rbsp));
      vkn_bw_ue(&w, 0u);     /* first_mb_in_slice */
      vkn_bw_ue(&w, 7u);     /* slice_type 7 */
      vkn_bw_ue(&w, 0u);     /* pic_parameter_set_id */
      vkn_bw_u(&w, 8u, 0u);  /* frame_num */
      vkn_bw_ue(&w, 0u);     /* idr_pic_id */
      vkn_bw_u(&w, 16u, 0u); /* pic_order_cnt_lsb（16 位） */
      vkn_bw_u(&w, 2u, 0u);  /* dec_ref_pic_marking */
      vkn_bw_ue(&w, 0u);     /* slice_qp_delta 0 */
      vkn_bw_u(&w, 24u, 0x5a5a5au); /* 片数据 */

      memset(&c, 0, sizeof(c));
      sps.pic_order_cnt_type = 0u;
      sps.log2_max_pic_order_cnt_lsb_minus4 = 12u;
      vkn_expect(&c, vkn_parse_slice(rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 0x65u, &sps,
                                     &pps, &info) &&
                    info.slice_qp_delta == 0 && vkn_slice_qp(&pps, &info) == 18,
                 "the POC type 0 slice header was not parsed as written (QP %d)",
                 (int)vkn_slice_qp(&pps, &info));
      sps.pic_order_cnt_type = 2u;
      parsed = vkn_parse_slice(rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 0x65u, &sps, &pps,
                               &info);
      vkn_expect(&c, !parsed || vkn_slice_qp(&pps, &info) < 0 ||
                    vkn_slice_qp(&pps, &info) > 51,
                 "a POC type 0 slice header read under a POC type 2 SPS gives SliceQPY "
                 "%d, inside 0..51, so the misalignment would go unnoticed",
                 (int)vkn_slice_qp(&pps, &info));

      /* CABAC 的 P 片：cabac_init_idc 2、slice_qp_delta +3。 */
      vkn_bw_init(&w, rbsp, (uint32_t)VKN_COUNT_OF(rbsp));
      vkn_bw_ue(&w, 0u);     /* first_mb_in_slice */
      vkn_bw_ue(&w, 5u);     /* slice_type 5（全 P） */
      vkn_bw_ue(&w, 0u);     /* pic_parameter_set_id */
      vkn_bw_u(&w, 8u, 1u);  /* frame_num */
      vkn_bw_u(&w, 1u, 0u);  /* num_ref_idx_active_override_flag */
      vkn_bw_u(&w, 1u, 0u);  /* ref_pic_list_modification_flag_l0 */
      vkn_bw_u(&w, 1u, 0u);  /* adaptive_ref_pic_marking_mode_flag */
      vkn_bw_ue(&w, 2u);     /* cabac_init_idc */
      vkn_bw_ue(&w, 5u);     /* slice_qp_delta +3（se 的码号 5） */
      vkn_bw_u(&w, 24u, 0x5a5a5au);
      vkn_expect(&c, vkn_parse_slice(rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 0x41u, &sps,
                                     &pps, &info) &&
                    info.slice_type == 5u && info.frame_num == 1u &&
                    info.cabac_init_idc == 2u && info.slice_qp_delta == 3 &&
                    vkn_slice_qp(&pps, &info) == 21,
                 "the CABAC P slice header was not parsed as written (cabac_init_idc %u, "
                 "slice_qp_delta %d)",
                 (unsigned)info.cabac_init_idc, (int)info.slice_qp_delta);
      vkn_test_fails("selfcheck-slice-header-poc", &c);
   }

   /* 编码各组的"不覆盖 POC 类型"核对。输入是各组实际用的 FFmpeg 写法的 SPS（POC
    * 类型 2）；开发板实测驱动取回 hasStdSPSOverrides 0、POC 类型 2，应判通过。取回
    * 类型 0（旧的覆盖做法）时应判失败，原因写出取回与期待的两种取值。另核期待的
    * 算法本身：类型 2 的期待为 2、覆盖位为 0；类型 1 的期待为 0、覆盖位为 1。 */
   {
      VknH264Units units;
      VknH264Expect expect;
      char why[256];

      memset(&c, 0, sizeof(c));
      vkn_h264_units_ffmpeg(&units, 640u, 480u, false, 0u);
      vkn_h264_expected(&units.sps, &units.pps, &expect);
      vkn_expect(&c, units.sps.pic_order_cnt_type == STD_VIDEO_H264_POC_TYPE_2 &&
                    expect.sps.pic_order_cnt_type == 2u && !expect.sps_changed,
                 "the FFmpeg SPS expects POC type %u -> %u, SPS changed %d; expected "
                 "2 -> 2, 0",
                 (unsigned)units.sps.pic_order_cnt_type,
                 (unsigned)expect.sps.pic_order_cnt_type, (int)expect.sps_changed);
      why[0] = '\0';
      vkn_expect(&c, vkn_h264_sps_override_ok(2u, &expect, 2u, false, why, sizeof(why)),
                 "POC type 2 kept with hasStdSPSOverrides 0 was judged a failure: %s", why);
      why[0] = '\0';
      vkn_expect(&c, !vkn_h264_sps_override_ok(2u, &expect, 0u, true, why, sizeof(why)) &&
                    strstr(why, "POC type 0, expected 2") != NULL &&
                    strstr(why, "hasStdSPSOverrides is 1, expected 0") != NULL,
                 "POC type 0 returned for an application POC type 2 was not reported with "
                 "both values (\"%s\")", why);
      why[0] = '\0';
      vkn_expect(&c, !vkn_h264_sps_override_ok(2u, &expect, 2u, true, why, sizeof(why)),
                 "hasStdSPSOverrides 1 with POC type 2 kept was judged a pass");

      units.sps.pic_order_cnt_type = STD_VIDEO_H264_POC_TYPE_1;
      vkn_h264_expected(&units.sps, &units.pps, &expect);
      vkn_expect(&c, expect.sps.pic_order_cnt_type == 0u && expect.sps_changed,
                 "an application POC type 1 expects type %u, SPS changed %d; expected 0, 1",
                 (unsigned)expect.sps.pic_order_cnt_type, (int)expect.sps_changed);
      vkn_test_fails("selfcheck-h264-sps-poc-kept", &c);
   }

   /* FFmpeg 缺省的高 profile PPS：3 字节（24 位）。解析到
    * redundant_pic_cnt_present_flag 时 b.pos=16，正好剩 8 位；旧判据 16+8 < 24 为假，
    * 于是跳过 High profile 的三项，transform_8x8_mode_flag 读成 0。 */
   {
      static const uint8_t pps_rbsp[3] = {0xEEu, 0x38u, 0xB0u};
      VknPpsInfo pps;

      memset(&c, 0, sizeof(c));
      vkn_expect(&c, vkn_parse_pps(pps_rbsp, (uint32_t)VKN_COUNT_OF(pps_rbsp), &pps),
                 "the 3-byte PPS was not parsed");
      vkn_expect(&c, pps.transform_8x8_mode_flag,
                 "transform_8x8_mode_flag is %d, expected 1 (the High profile items were "
                 "skipped)", (int)pps.transform_8x8_mode_flag);
      vkn_expect(&c, !pps.pic_scaling_matrix_present_flag &&
                    pps.second_chroma_qp_index_offset == 0,
                 "pic_scaling/second_chroma are %d/%d, expected 0/0",
                 (int)pps.pic_scaling_matrix_present_flag,
                 (int)pps.second_chroma_qp_index_offset);
      vkn_expect(&c, pps.entropy_coding_mode_flag &&
                    !pps.deblocking_filter_control_present_flag &&
                    !pps.redundant_pic_cnt_present_flag,
                 "entropy/deblocking/redundant are %d/%d/%d, expected 1/0/0",
                 (int)pps.entropy_coding_mode_flag,
                 (int)pps.deblocking_filter_control_present_flag,
                 (int)pps.redundant_pic_cnt_present_flag);
      vkn_test_fails("selfcheck-pps-more-rbsp-data", &c);
   }

   /* level 换算：应用给的是枚举（5.0 = 13），码流写的是语法值（50）。 */
   memset(&c, 0, sizeof(c));
   vkn_expect(&c, VKN_COUNT_OF(k_h264_levels) == 19u, "the level table has %u entries",
              (unsigned)VKN_COUNT_OF(k_h264_levels));
   vkn_expect(&c,
              vkn_h264_level_value((uint32_t)STD_VIDEO_H264_LEVEL_IDC_5_0) == 50u,
              "level 5.0 maps to %u, expected 50",
              (unsigned)vkn_h264_level_value((uint32_t)STD_VIDEO_H264_LEVEL_IDC_5_0));
   vkn_expect(&c, vkn_h264_level_value(0u) == 10u && vkn_h264_level_value(2u) == 12u &&
                 vkn_h264_level_value(18u) == 62u,
              "the level table endpoints are %u/%u/%u, expected 10/12/62",
              (unsigned)vkn_h264_level_value(0u),
              (unsigned)vkn_h264_level_value(2u),
              (unsigned)vkn_h264_level_value(18u));
   vkn_expect(&c, vkn_h264_level_value(19u) == 0xFFFFFFFFu,
              "a level outside the table maps to %u, expected 0xFFFFFFFF",
              (unsigned)vkn_h264_level_value(19u));
   vkn_test_fails("selfcheck-level-idc", &c);

   /* H.265 的 level 表：枚举 5.0 = 7 → 语法 150，6.0 = 10 → 180；共十三档。 */
   memset(&c, 0, sizeof(c));
   vkn_expect(&c, VKN_COUNT_OF(k_h265_levels) == 13u,
              "the H.265 level table has %u entries",
              (unsigned)VKN_COUNT_OF(k_h265_levels));
   vkn_expect(&c,
              vkn_h265_level_value((uint32_t)STD_VIDEO_H265_LEVEL_IDC_5_0) == 150u &&
                 vkn_h265_level_value((uint32_t)STD_VIDEO_H265_LEVEL_IDC_6_0) == 180u,
              "H.265 level 5.0/6.0 map to %u/%u, expected 150/180",
              (unsigned)vkn_h265_level_value((uint32_t)STD_VIDEO_H265_LEVEL_IDC_5_0),
              (unsigned)vkn_h265_level_value((uint32_t)STD_VIDEO_H265_LEVEL_IDC_6_0));
   vkn_expect(&c, vkn_h265_level_value(2u) == 63u && vkn_h265_level_value(12u) == 186u,
              "the H.265 table entries 2.1/6.2 are %u/%u, expected 63/186",
              (unsigned)vkn_h265_level_value(2u),
              (unsigned)vkn_h265_level_value(12u));
   vkn_expect(&c, vkn_h265_level_value(13u) == 0xFFFFFFFFu,
              "a level outside the H.265 table maps to %u, expected 0xFFFFFFFF",
              (unsigned)vkn_h265_level_value(13u));
   vkn_test_fails("selfcheck-h265-level-idc", &c);

   /* H.265 的解析器：拿一段真实码流的参数集（x265 编出的 640×480 Main、单子层、
    * 4:2:0、8 位，最后一帧是 IDR；本机用它校对位语法与 NAL 头的两位取法）。
    * 三个 NAL 都从 NAL 头开始，去防竞争字节时头长 2。 */
   {
      static const uint8_t vps_nal[] = {
         0x40, 0x01, 0x0c, 0x01, 0xff, 0xff, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00,
         0x90, 0x00, 0x00, 0x03, 0x00, 0x00, 0x03, 0x00, 0x5a, 0x92, 0x80, 0x90,
         0x00,
      };
      static const uint8_t sps_nal[] = {
         0x42, 0x01, 0x01, 0x01, 0x60, 0x00, 0x00, 0x03, 0x00, 0x90, 0x00, 0x00,
         0x03, 0x00, 0x00, 0x03, 0x00, 0x5a, 0xa0, 0x05, 0x02, 0x01, 0xe1, 0x65,
         0x92, 0xa4, 0x93, 0x2b, 0xc0, 0x5a, 0x02, 0x00, 0x00, 0x03, 0x00, 0x02,
         0x00, 0x00, 0x03, 0x00, 0x3c, 0x10, 0x00,
      };
      static const uint8_t pps_nal[] = {
         0x44, 0x01, 0xc1, 0x72, 0xb4, 0x62, 0x40,
      };
      static const uint8_t idr_nal[] = {
         0x28, 0x01, 0xaf, 0x08, 0x44, 0x0a, 0x9a, 0xda, 0x94, 0xf4, 0xb2, 0x42,
         0x62, 0x5b, 0x62, 0xf9,
      };
      static const uint8_t p_nal[] = {
         0x02, 0x01, 0xd0, 0x09, 0x7e, 0x10, 0xc6, 0x10, 0x88, 0x31, 0x03, 0x86,
         0x30, 0xaa, 0x79, 0xfb,
      };
      VknH265VpsInfo vps;
      VknH265SpsInfo sps;
      VknH265PpsInfo pps;
      VknH265SliceInfo slice;
      static uint8_t rbsp[512];
      uint32_t rs = 0u;

      memset(&c, 0, sizeof(c));
      rs = vkn_nal_unescape(vps_nal, (uint32_t)VKN_COUNT_OF(vps_nal), rbsp,
                            (uint32_t)VKN_COUNT_OF(rbsp), 2u);
      vkn_expect(&c, vkn_parse_h265_vps(rbsp, rs, &vps) &&
                    vps.vps_video_parameter_set_id == 0u &&
                    vps.vps_max_sub_layers_minus1 == 0u &&
                    vps.max_dec_pic_buffering_minus1 == 3u &&
                    vps.max_num_reorder_pics == 0u &&
                    vps.max_latency_increase_plus1 == 1u &&
                    vps.general_profile_idc == 1u && vps.general_level_idc == 90u,
                 "the real VPS was not parsed as x265 wrote it");
      rs = vkn_nal_unescape(sps_nal, (uint32_t)VKN_COUNT_OF(sps_nal), rbsp,
                            (uint32_t)VKN_COUNT_OF(rbsp), 2u);
      vkn_expect(&c, vkn_parse_h265_sps(rbsp, rs, &sps) &&
                    sps.pic_width_in_luma_samples == 640u &&
                    sps.pic_height_in_luma_samples == 480u &&
                    !sps.conformance_window_flag && sps.chroma_format_idc == 1u &&
                    sps.log2_max_pic_order_cnt_lsb_minus4 == 4u &&
                    sps.log2_min_luma_coding_block_size_minus3 == 0u &&
                    sps.log2_diff_max_min_luma_coding_block_size == 3u &&
                    sps.max_dec_pic_buffering_minus1 == 3u &&
                    sps.num_short_term_ref_pic_sets == 0u &&
                    sps.sample_adaptive_offset_enabled_flag &&
                    sps.sps_temporal_mvp_enabled_flag &&
                    sps.vui_parameters_present_flag,
                 "the real SPS was not parsed as x265 wrote it");
      rs = vkn_nal_unescape(pps_nal, (uint32_t)VKN_COUNT_OF(pps_nal), rbsp,
                            (uint32_t)VKN_COUNT_OF(rbsp), 2u);
      vkn_expect(&c, vkn_parse_h265_pps(rbsp, rs, &pps) &&
                    pps.pps_pic_parameter_set_id == 0u &&
                    !pps.deblocking_filter_control_present_flag &&
                    pps.cu_qp_delta_enabled_flag &&
                    pps.num_ref_idx_l0_default_active_minus1 == 0u &&
                    pps.log2_parallel_merge_level_minus2 == 0u,
                 "the real PPS was not parsed as x265 wrote it");
      rs = vkn_nal_unescape(idr_nal, (uint32_t)VKN_COUNT_OF(idr_nal), rbsp,
                            (uint32_t)VKN_COUNT_OF(rbsp), 2u);
      vkn_expect(&c, vkn_parse_h265_slice(rbsp, rs, 20u, &pps, &sps, &slice) &&
                    slice.first_slice_segment_in_pic_flag == 1u &&
                    slice.slice_type == 2u && slice.slice_pic_parameter_set_id == 0u,
                 "the real IDR slice header was not parsed");
      rs = vkn_nal_unescape(p_nal, (uint32_t)VKN_COUNT_OF(p_nal), rbsp,
                            (uint32_t)VKN_COUNT_OF(rbsp), 2u);
      vkn_expect(&c, vkn_parse_h265_slice(rbsp, rs, 1u, &pps, &sps, &slice) &&
                    slice.first_slice_segment_in_pic_flag == 1u &&
                    slice.slice_type == 1u &&
                    slice.slice_pic_order_cnt_lsb == 1u,
                 "the real P slice header was not parsed (POC %u)",
                 (unsigned)slice.slice_pic_order_cnt_lsb);
      vkn_test_fails("selfcheck-h265-parsers", &c);
   }
}

/* --------------------------------------------------------------- */
/* 8. 会话、参数对象与资源                                          */
/* --------------------------------------------------------------- */

typedef struct {
   VkVideoSessionKHR session;
   VkDeviceMemory memory[VKN_MAX_SESSION_MEMORY];
   uint32_t memory_count;
} VknSession;

/* 记住一个内存需求允许的类型。 */
static bool
vkn_memory_type_allowed(VknEnv *e, uint32_t type_bits, VkMemoryPropertyFlags want,
                        uint32_t *out)
{
   uint32_t i;

   for (i = 0u; i < e->mem.memoryTypeCount; i++) {
      if ((type_bits & (1u << i)) != 0u &&
          (e->mem.memoryTypes[i].propertyFlags & want) == want) {
         *out = i;
         return true;
      }
   }
   for (i = 0u; i < e->mem.memoryTypeCount; i++) {
      if ((type_bits & (1u << i)) != 0u) {
         *out = i;
         return true;
      }
   }
   return false;
}

/* 建编码会话并绑会话内存。max_dpb 为 0 时会话内存报一项，其余报 0 项。 */
static int
vkn_session_create(VknEnv *e, const VkVideoProfileInfoKHR *profile, VkExtent2D extent,
                   uint32_t max_dpb, uint32_t max_active, VkFormat format,
                   const VkExtensionProperties *std_header, VknSession *out, char *why,
                   size_t cap)
{
   VkVideoSessionCreateInfoKHR sinfo;
   VkVideoEncodeH264SessionCreateInfoKHR h264_create;
   VkVideoEncodeH265SessionCreateInfoKHR h265_create;
   VkVideoSessionMemoryRequirementsKHR *reqs = NULL;
   VkBindVideoSessionMemoryInfoKHR *binds = NULL;
   uint32_t req_count = 0u;
   uint32_t i;
   VkResult res;
   int rc = -1;

   memset(out, 0, sizeof(out[0]));
   memset(&h264_create, 0, sizeof(h264_create));
   h264_create.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_CREATE_INFO_KHR;
   h264_create.useMaxLevelIdc = VK_TRUE;
   h264_create.maxLevelIdc = STD_VIDEO_H264_LEVEL_IDC_5_2;
   memset(&h265_create, 0, sizeof(h265_create));
   h265_create.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_CREATE_INFO_KHR;
   h265_create.useMaxLevelIdc = VK_TRUE;
   h265_create.maxLevelIdc = STD_VIDEO_H265_LEVEL_IDC_6_0;

   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR;
   sinfo.pNext = (profile->videoCodecOperation ==
                  VK_VIDEO_CODEC_OPERATION_ENCODE_H264_BIT_KHR)
                    ? (void *)&h264_create
                    : (void *)&h265_create;
   sinfo.queueFamilyIndex = e->encode_family;
   sinfo.pVideoProfile = profile;
   sinfo.pictureFormat = format;
   sinfo.maxCodedExtent = extent;
   sinfo.referencePictureFormat = format;
   sinfo.maxDpbSlots = max_dpb;
   sinfo.maxActiveReferencePictures = max_active;
   sinfo.pStdHeaderVersion = std_header;
   res = pfn_vkCreateVideoSessionKHR(e->device, &sinfo, NULL, &out->session);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateVideoSessionKHR returned %d", (int)res);
      return -1;
   }

   pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, out->session, &req_count, NULL);
   if (req_count == 0u)
      return 0;
   if (req_count > VKN_MAX_SESSION_MEMORY) {
      snprintf(why, cap, "the session wants %u memory bindings, at most %u are handled",
               (unsigned)req_count, (unsigned)VKN_MAX_SESSION_MEMORY);
      return -1;
   }
   reqs = (VkVideoSessionMemoryRequirementsKHR *)calloc(req_count, sizeof(reqs[0]));
   binds = (VkBindVideoSessionMemoryInfoKHR *)calloc(req_count, sizeof(binds[0]));
   if (reqs == NULL || binds == NULL) {
      snprintf(why, cap, "out of host memory for the session memory bindings");
      goto done;
   }
   for (i = 0u; i < req_count; i++)
      reqs[i].sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR;
   pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, out->session, &req_count, reqs);
   for (i = 0u; i < req_count; i++) {
      VkMemoryAllocateInfo alloc;
      uint32_t mtype = 0u;

      if (!vkn_memory_type_allowed(e, reqs[i].memoryRequirements.memoryTypeBits,
                                   VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mtype)) {
         snprintf(why, cap, "no memory type allowed for session binding %u", (unsigned)i);
         goto done;
      }
      memset(&alloc, 0, sizeof(alloc));
      alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
      alloc.allocationSize = reqs[i].memoryRequirements.size;
      alloc.memoryTypeIndex = mtype;
      binds[i].sType = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR;
      binds[i].memoryBindIndex = reqs[i].memoryBindIndex;
      binds[i].memorySize = reqs[i].memoryRequirements.size;
      res = pfn_vkAllocateMemory(e->device, &alloc, NULL, &binds[i].memory);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "session binding %u: vkAllocateMemory returned %d",
                  (unsigned)i, (int)res);
         goto done;
      }
      out->memory[out->memory_count++] = binds[i].memory;
   }
   res = pfn_vkBindVideoSessionMemoryKHR(e->device, out->session, req_count, binds);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindVideoSessionMemoryKHR returned %d", (int)res);
      goto done;
   }
   rc = 0;

done:
   free(binds);
   free(reqs);
   return rc;
}

static void
vkn_session_destroy(VknEnv *e, VknSession *s)
{
   uint32_t i;

   if (s->session != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionKHR(e->device, s->session, NULL);
   for (i = 0u; i < s->memory_count; i++) {
      if (s->memory[i] != VK_NULL_HANDLE)
         pfn_vkFreeMemory(e->device, s->memory[i], NULL);
   }
   memset(s, 0, sizeof(s[0]));
}

/* 建 H.264 的会话参数对象（一份 SPS、一份 PPS）。 */
static int
vkn_params_create(VknEnv *e, VkVideoSessionKHR session,
                  const StdVideoH264SequenceParameterSet *sps,
                  const StdVideoH264PictureParameterSet *pps,
                  VkVideoSessionParametersKHR *out, char *why, size_t cap)
{
   VkVideoEncodeH264SessionParametersAddInfoKHR add;
   VkVideoEncodeH264SessionParametersCreateInfoKHR create;
   VkVideoSessionParametersCreateInfoKHR info;
   VkResult res;

   memset(&add, 0, sizeof(add));
   add.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR;
   add.stdSPSCount = 1u;
   add.pStdSPSs = sps;
   add.stdPPSCount = 1u;
   add.pStdPPSs = pps;
   memset(&create, 0, sizeof(create));
   create.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR;
   create.maxStdSPSCount = 1u;
   create.maxStdPPSCount = 1u;
   create.pParametersAddInfo = &add;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR;
   info.pNext = &create;
   info.videoSession = session;
   res = pfn_vkCreateVideoSessionParametersKHR(e->device, &info, NULL, out);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateVideoSessionParametersKHR returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 取回参数集码流（SPS 与 PPS 拼在一起），并读反馈。成功回 0。先查大小再按它分配
 * （不猜固定容量），*data 归调用方释放。 */
static int
vkn_params_get(VknEnv *e, VkVideoSessionParametersKHR params, uint32_t sps_id,
               uint32_t pps_id, uint8_t **data, uint32_t *data_size, bool *has_sps,
               bool *has_pps, bool *has_any, char *why, size_t cap)
{
   VkVideoEncodeH264SessionParametersGetInfoKHR get264;
   VkVideoEncodeSessionParametersGetInfoKHR get;
   VkVideoEncodeH264SessionParametersFeedbackInfoKHR fb264;
   VkVideoEncodeSessionParametersFeedbackInfoKHR fb;
   size_t size = 0u;
   VkResult res;

   memset(&get264, 0, sizeof(get264));
   get264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_GET_INFO_KHR;
   get264.writeStdSPS = VK_TRUE;
   get264.writeStdPPS = VK_TRUE;
   get264.stdSPSId = sps_id;
   get264.stdPPSId = pps_id;
   memset(&get, 0, sizeof(get));
   get.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_GET_INFO_KHR;
   get.pNext = &get264;
   get.videoSessionParameters = params;
   memset(&fb264, 0, sizeof(fb264));
   fb264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_SESSION_PARAMETERS_FEEDBACK_INFO_KHR;
   memset(&fb, 0, sizeof(fb));
   fb.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_FEEDBACK_INFO_KHR;
   fb.pNext = &fb264;

   res = pfn_vkGetEncodedVideoSessionParametersKHR(e->device, &get, &fb, &size, NULL);
   if (res != VK_SUCCESS || size == 0u) {
      snprintf(why, cap, "vkGetEncodedVideoSessionParametersKHR(size) returned %d, "
               "size %llu", (int)res, (unsigned long long)size);
      return -1;
   }
   *data = (uint8_t *)calloc((size_t)size, 1u);
   if (*data == NULL) {
      snprintf(why, cap, "out of host memory for %llu parameter set bytes",
               (unsigned long long)size);
      return -1;
   }
   res = pfn_vkGetEncodedVideoSessionParametersKHR(e->device, &get, &fb, &size, *data);
   if (res != VK_SUCCESS) {
      free(*data);
      *data = NULL;
      snprintf(why, cap, "vkGetEncodedVideoSessionParametersKHR(data) returned %d", (int)res);
      return -1;
   }
   *data_size = (uint32_t)size;
   *has_sps = fb264.hasStdSPSOverrides != 0u;
   *has_pps = fb264.hasStdPPSOverrides != 0u;
   *has_any = fb.hasOverrides != 0u;
   return 0;
}

/* 建 H.265 的会话参数对象（一份 VPS、SPS 与 PPS）。 */
static int
vkn_params_create_h265(VknEnv *e, VkVideoSessionKHR session, const VknH265Units *units,
                       VkVideoSessionParametersKHR *out, char *why, size_t cap)
{
   VkVideoEncodeH265SessionParametersAddInfoKHR add;
   VkVideoEncodeH265SessionParametersCreateInfoKHR create;
   VkVideoSessionParametersCreateInfoKHR info;
   VkResult res;

   memset(&add, 0, sizeof(add));
   add.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_PARAMETERS_ADD_INFO_KHR;
   add.stdVPSCount = 1u;
   add.pStdVPSs = &units->vps;
   add.stdSPSCount = 1u;
   add.pStdSPSs = &units->sps;
   add.stdPPSCount = 1u;
   add.pStdPPSs = &units->pps;
   memset(&create, 0, sizeof(create));
   create.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR;
   create.maxStdVPSCount = 1u;
   create.maxStdSPSCount = 1u;
   create.maxStdPPSCount = 1u;
   create.pParametersAddInfo = &add;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR;
   info.pNext = &create;
   info.videoSession = session;
   res = pfn_vkCreateVideoSessionParametersKHR(e->device, &info, NULL, out);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateVideoSessionParametersKHR returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 取回 H.265 的参数集码流（VPS、SPS、PPS 按运行时的次序拼在一起），并读三位覆盖反馈。 */
static int
vkn_params_get_h265(VknEnv *e, VkVideoSessionParametersKHR params, uint32_t vps_id,
                    uint32_t sps_id, uint32_t pps_id, uint8_t **data, uint32_t *data_size,
                    bool *has_vps, bool *has_sps, bool *has_pps, char *why, size_t cap)
{
   VkVideoEncodeH265SessionParametersGetInfoKHR get265;
   VkVideoEncodeSessionParametersGetInfoKHR get;
   VkVideoEncodeH265SessionParametersFeedbackInfoKHR fb265;
   VkVideoEncodeSessionParametersFeedbackInfoKHR fb;
   size_t size = 0u;
   VkResult res;

   memset(&get265, 0, sizeof(get265));
   get265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_PARAMETERS_GET_INFO_KHR;
   get265.writeStdVPS = VK_TRUE;
   get265.writeStdSPS = VK_TRUE;
   get265.writeStdPPS = VK_TRUE;
   get265.stdVPSId = vps_id;
   get265.stdSPSId = sps_id;
   get265.stdPPSId = pps_id;
   memset(&get, 0, sizeof(get));
   get.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_GET_INFO_KHR;
   get.pNext = &get265;
   get.videoSessionParameters = params;
   memset(&fb265, 0, sizeof(fb265));
   fb265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_SESSION_PARAMETERS_FEEDBACK_INFO_KHR;
   memset(&fb, 0, sizeof(fb));
   fb.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_SESSION_PARAMETERS_FEEDBACK_INFO_KHR;
   fb.pNext = &fb265;

   res = pfn_vkGetEncodedVideoSessionParametersKHR(e->device, &get, &fb, &size, NULL);
   if (res != VK_SUCCESS || size == 0u) {
      snprintf(why, cap, "vkGetEncodedVideoSessionParametersKHR(size) returned %d, "
               "size %llu", (int)res, (unsigned long long)size);
      return -1;
   }
   *data = (uint8_t *)calloc((size_t)size, 1u);
   if (*data == NULL) {
      snprintf(why, cap, "out of host memory for %llu parameter set bytes",
               (unsigned long long)size);
      return -1;
   }
   res = pfn_vkGetEncodedVideoSessionParametersKHR(e->device, &get, &fb, &size, *data);
   if (res != VK_SUCCESS) {
      free(*data);
      *data = NULL;
      snprintf(why, cap, "vkGetEncodedVideoSessionParametersKHR(data) returned %d", (int)res);
      return -1;
   }
   *data_size = (uint32_t)size;
   *has_vps = fb265.hasStdVPSOverrides != 0u;
   *has_sps = fb265.hasStdSPSOverrides != 0u;
   *has_pps = fb265.hasStdPPSOverrides != 0u;
   return 0;
}

/* 图像：格式、用途、层数与 profile 列表；图形与编码两条队列并发共享（3D 写、编码读）。 */
static int
vkn_image_create(VknEnv *e, const VkVideoProfileInfoKHR *profile, VkFormat format,
                 VkImageCreateFlags flags, VkImageUsageFlags usage, VkExtent2D extent,
                 uint32_t layers, VkImage *image, VkDeviceMemory *memory,
                 VkImageView *view, char *why, size_t cap)
{
   VkImageCreateInfo info;
   VkVideoProfileListInfoKHR list;
   VkImageViewCreateInfo view_info;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo alloc;
   uint32_t mtype = 0u;
   uint32_t families[2];
   uint32_t family_count = 0u;
   VkResult res;

   *image = VK_NULL_HANDLE;
   *memory = VK_NULL_HANDLE;
   *view = VK_NULL_HANDLE;

   if ((usage & VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR) != 0u) {
      families[0] = e->encode_family;
      family_count = 1u;
   } else {
      if (e->graphics_family != VKN_NO_FAMILY)
         families[family_count++] = e->graphics_family;
      if (e->has_encode_family && e->encode_family != e->graphics_family)
         families[family_count++] = e->encode_family;
   }

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   info.pNext = &list;
   info.flags = flags & ~VK_IMAGE_CREATE_DISJOINT_BIT;
   info.imageType = VK_IMAGE_TYPE_2D;
   info.format = format;
   info.extent.width = extent.width;
   info.extent.height = extent.height;
   info.extent.depth = 1u;
   info.mipLevels = 1u;
   info.arrayLayers = layers;
   info.samples = VK_SAMPLE_COUNT_1_BIT;
   info.tiling = VK_IMAGE_TILING_OPTIMAL;
   info.usage = usage;
   /* 独占共享：编码输入由 3D 队列写、编码队列读，每条队列各做一次归属转换
    * （release/acquire）；编码 DPB 只有编码队列用，只列编码族。 */
   info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   info.queueFamilyIndexCount = family_count;
   info.pQueueFamilyIndices = family_count != 0u ? families : NULL;
   info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
   res = pfn_vkCreateImage(e->device, &info, NULL, image);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateImage(%ux%u, %u layer(s), usage 0x%x) returned %d",
               (unsigned)extent.width, (unsigned)extent.height, (unsigned)layers,
               (unsigned)usage, (int)res);
      return -1;
   }
   pfn_vkGetImageMemoryRequirements(e->device, *image, &req);
   if (!vkn_memory_type_allowed(e, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                                &mtype)) {
      snprintf(why, cap, "no memory type allowed by the image requirements");
      return -1;
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   alloc.allocationSize = req.size;
   alloc.memoryTypeIndex = mtype;
   res = pfn_vkAllocateMemory(e->device, &alloc, NULL, memory);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateMemory(%llu) returned %d",
               (unsigned long long)req.size, (int)res);
      return -1;
   }
   res = pfn_vkBindImageMemory(e->device, *image, *memory, 0u);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindImageMemory returned %d", (int)res);
      return -1;
   }
   memset(&view_info, 0, sizeof(view_info));
   view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   view_info.image = *image;
   view_info.viewType = layers > 1u ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
   view_info.format = format;
   view_info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   view_info.subresourceRange.levelCount = 1u;
   view_info.subresourceRange.layerCount = layers;
   res = pfn_vkCreateImageView(e->device, &view_info, NULL, view);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateImageView returned %d", (int)res);
      return -1;
   }
   return 0;
}

static void
vkn_image_destroy(VknEnv *e, VkImage *image, VkDeviceMemory *memory, VkImageView *view)
{
   if (*view != VK_NULL_HANDLE)
      pfn_vkDestroyImageView(e->device, *view, NULL);
   if (*image != VK_NULL_HANDLE)
      pfn_vkDestroyImage(e->device, *image, NULL);
   if (*memory != VK_NULL_HANDLE)
      pfn_vkFreeMemory(e->device, *memory, NULL);
   *view = VK_NULL_HANDLE;
   *image = VK_NULL_HANDLE;
   *memory = VK_NULL_HANDLE;
}

/* 缓冲：用途、大小、是否映射。带 profile 的（码流缓冲）只属编码族。 */
static int
vkn_buffer_create(VknEnv *e, const VkVideoProfileInfoKHR *profile, VkBufferUsageFlags usage,
                  VkDeviceSize size, bool map, VkBuffer *buffer, VkDeviceMemory *memory,
                  void **map_ptr, char *why, size_t cap)
{
   VkBufferCreateInfo info;
   VkVideoProfileListInfoKHR list;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo alloc;
   uint32_t mtype = 0u;
   uint32_t families[1];
   VkResult res;

   *buffer = VK_NULL_HANDLE;
   *memory = VK_NULL_HANDLE;
   *map_ptr = NULL;

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   info.pNext = profile != NULL ? &list : NULL;
   info.size = size;
   info.usage = usage;
   if (profile != NULL) {
      families[0] = e->encode_family;
      info.sharingMode = VK_SHARING_MODE_CONCURRENT;
      info.queueFamilyIndexCount = 1u;
      info.pQueueFamilyIndices = families;
   } else {
      info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   }
   res = pfn_vkCreateBuffer(e->device, &info, NULL, buffer);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateBuffer(%llu, usage 0x%x) returned %d",
               (unsigned long long)size, (unsigned)usage, (int)res);
      return -1;
   }
   pfn_vkGetBufferMemoryRequirements(e->device, *buffer, &req);
   if (!vkn_memory_type_allowed(
          e, req.memoryTypeBits,
          map ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
              : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mtype)) {
      snprintf(why, cap, "no suitable memory type for a %llu-byte buffer",
               (unsigned long long)size);
      return -1;
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   alloc.allocationSize = req.size;
   alloc.memoryTypeIndex = mtype;
   res = pfn_vkAllocateMemory(e->device, &alloc, NULL, memory);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateMemory(%llu) returned %d",
               (unsigned long long)req.size, (int)res);
      return -1;
   }
   res = pfn_vkBindBufferMemory(e->device, *buffer, *memory, 0u);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindBufferMemory returned %d", (int)res);
      return -1;
   }
   if (map) {
      res = pfn_vkMapMemory(e->device, *memory, 0u, VK_WHOLE_SIZE, 0u, map_ptr);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkMapMemory returned %d", (int)res);
         *map_ptr = NULL;
         return -1;
      }
   }
   return 0;
}

static void
vkn_buffer_destroy(VknEnv *e, VkBuffer *buffer, VkDeviceMemory *memory, void **map_ptr)
{
   if (*map_ptr != NULL) {
      pfn_vkUnmapMemory(e->device, *memory);
      *map_ptr = NULL;
   }
   if (*buffer != VK_NULL_HANDLE)
      pfn_vkDestroyBuffer(e->device, *buffer, NULL);
   if (*memory != VK_NULL_HANDLE)
      pfn_vkFreeMemory(e->device, *memory, NULL);
   *buffer = VK_NULL_HANDLE;
   *memory = VK_NULL_HANDLE;
}

/* -sync 的缓冲：带编码 profile 的码流缓冲由 3D 与编码两条队列共用（并发共享、两个
 * 族都列），内存按 host_visible 选主机可见一致或设备本地；不带 profile 的（拷贝
 * 目的地）只属 3D 队列。 */
static int
vkn_buffer_create_shared(VknEnv *e, const VkVideoProfileInfoKHR *profile,
                         VkBufferUsageFlags usage, VkDeviceSize size, bool host_visible,
                         VkBuffer *buffer, VkDeviceMemory *memory, void **map_ptr,
                         char *why, size_t cap)
{
   VkBufferCreateInfo info;
   VkVideoProfileListInfoKHR list;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo alloc;
   uint32_t mtype = 0u;
   uint32_t families[2];
   VkResult res;

   *buffer = VK_NULL_HANDLE;
   *memory = VK_NULL_HANDLE;
   /* 设备本地的缓冲不映射，调用方此时传 NULL 的 map_ptr。 */
   if (map_ptr != NULL)
      *map_ptr = NULL;
   if (host_visible && map_ptr == NULL) {
      snprintf(why, cap, "host-visible buffer requested without a map pointer");
      return -1;
   }

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   info.pNext = profile != NULL ? &list : NULL;
   info.size = size;
   info.usage = usage;
   if (profile != NULL) {
      families[0] = e->graphics_family;
      families[1] = e->encode_family;
      info.sharingMode = VK_SHARING_MODE_CONCURRENT;
      info.queueFamilyIndexCount = e->encode_family != e->graphics_family ? 2u : 1u;
      info.pQueueFamilyIndices = families;
   } else {
      info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   }
   res = pfn_vkCreateBuffer(e->device, &info, NULL, buffer);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateBuffer(%llu, usage 0x%x) returned %d",
               (unsigned long long)size, (unsigned)usage, (int)res);
      return -1;
   }
   pfn_vkGetBufferMemoryRequirements(e->device, *buffer, &req);
   if (!vkn_memory_type_allowed(
          e, req.memoryTypeBits,
          host_visible
             ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
             : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mtype)) {
      snprintf(why, cap, "no suitable memory type for a %llu-byte buffer",
               (unsigned long long)size);
      return -1;
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   alloc.allocationSize = req.size;
   alloc.memoryTypeIndex = mtype;
   res = pfn_vkAllocateMemory(e->device, &alloc, NULL, memory);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateMemory(%llu) returned %d",
               (unsigned long long)req.size, (int)res);
      return -1;
   }
   res = pfn_vkBindBufferMemory(e->device, *buffer, *memory, 0u);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindBufferMemory returned %d", (int)res);
      return -1;
   }
   if (host_visible) {
      res = pfn_vkMapMemory(e->device, *memory, 0u, VK_WHOLE_SIZE, 0u, map_ptr);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkMapMemory returned %d", (int)res);
         *map_ptr = NULL;
         return -1;
      }
   }
   return 0;
}

/* --------------------------------------------------------------- */
/* 9. -params                                                       */
/* --------------------------------------------------------------- */

static void
vkn_params_group(VknEnv *e, bool poc0)
{
   const char *name = poc0 ? "params-poc0" : "params-poc2";
   const uint32_t width = 1920u;
   const uint32_t height = 1080u;
   VknH264Units units;
   VknH264Expect expect;
   VknSpsInfo got_sps;
   VknPpsInfo got_pps;
   VknH264Caps caps;
   VknH264Chain chain;
   VknSession session;
   VkVideoSessionParametersKHR params = VK_NULL_HANDLE;
   char why[256];
   uint8_t *data = NULL;
   uint32_t data_size = 0u;
   uint8_t rbsp[512];
   uint32_t rbsp_size = 0u;
   bool has_sps = false;
   bool has_pps = false;
   bool has_any = false;
   VknChecks c;
   VkResult res;

   why[0] = '\0';
   res = vkn_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test(name, VKN_SKIP, "the H.264 encode profile is not reported (%s)", why);
      return;
   }
   vkn_h264_units_ffmpeg(&units, width, height, poc0, 0u);
   vkn_h264_expected(&units.sps, &units.pps, &expect);

   memset(&session, 0, sizeof(session));
   vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);
   why[0] = '\0';
   if (vkn_session_create(e, &chain.profile, (VkExtent2D){width, height}, 2u, 1u,
                          VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                          &caps.caps.stdHeaderVersion, &session, why, sizeof(why)) != 0) {
      vkn_test(name, VKN_FAIL, "session: %s", why);
      vkn_session_destroy(e, &session);
      return;
   }
   why[0] = '\0';
   if (vkn_params_create(e, session.session, &units.sps, &units.pps, &params, why,
                         sizeof(why)) != 0) {
      vkn_test(name, VKN_FAIL, "parameters: %s", why);
      goto done;
   }

   why[0] = '\0';
   if (vkn_params_get(e, params, 0u, 0u, &data, &data_size, &has_sps, &has_pps, &has_any,
                      why, sizeof(why)) != 0) {
      vkn_test(name, VKN_FAIL, "get encoded: %s", why);
      goto done;
   }

   memset(&c, 0, sizeof(c));
   vkn_info("%s: the encoded parameter sets are %u bytes, hasOverrides %d "
            "(SPSS %d PPS %d)", name, (unsigned)data_size, (int)has_any, (int)has_sps,
            (int)has_pps);

   rbsp_size = 0u;
   if (!vkn_find_nal(data, data_size, 7u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), &rbsp_size) ||
       !vkn_parse_sps(rbsp, rbsp_size, &got_sps)) {
      vkn_test(name, VKN_FAIL, "the returned stream carries no parsable SPS");
      goto done;
   }
   rbsp_size = 0u;
   if (!vkn_find_nal(data, data_size, 8u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), &rbsp_size) ||
       !vkn_parse_pps(rbsp, rbsp_size, &got_pps)) {
      vkn_test(name, VKN_FAIL, "the returned stream carries no parsable PPS");
      goto done;
   }

   vkn_expect(&c, got_sps.pic_order_cnt_type == expect.sps.pic_order_cnt_type,
              "SPS pic_order_cnt_type is %u, expected %u",
              (unsigned)got_sps.pic_order_cnt_type,
              (unsigned)expect.sps.pic_order_cnt_type);
   vkn_expect(&c,
              got_sps.log2_max_pic_order_cnt_lsb_minus4 ==
                 expect.sps.log2_max_pic_order_cnt_lsb_minus4,
              "SPS log2_max_pic_order_cnt_lsb_minus4 is %u, expected %u",
              (unsigned)got_sps.log2_max_pic_order_cnt_lsb_minus4,
              (unsigned)expect.sps.log2_max_pic_order_cnt_lsb_minus4);
   vkn_expect(&c, got_sps.max_num_ref_frames == expect.sps.max_num_ref_frames,
              "SPS max_num_ref_frames is %u, expected %u",
              (unsigned)got_sps.max_num_ref_frames,
              (unsigned)expect.sps.max_num_ref_frames);
   vkn_expect(&c, got_sps.frame_mbs_only_flag == expect.sps.frame_mbs_only_flag &&
                 got_sps.mb_adaptive_frame_field_flag ==
                    expect.sps.mb_adaptive_frame_field_flag,
              "SPS frame_mbs_only/mb_adaptive are %d/%d, expected %d/%d",
              (int)got_sps.frame_mbs_only_flag,
              (int)got_sps.mb_adaptive_frame_field_flag,
              (int)expect.sps.frame_mbs_only_flag,
              (int)expect.sps.mb_adaptive_frame_field_flag);
   vkn_expect(&c, got_sps.separate_colour_plane_flag == false,
              "SPS separate_colour_plane_flag is %d, expected 0",
              (int)got_sps.separate_colour_plane_flag);
   vkn_expect(&c, got_sps.qpprime_y_zero_transform_bypass_flag == false &&
                 got_sps.seq_scaling_matrix_present_flag == false,
              "SPS qpprime/scaling flags are %d/%d, expected 0/0",
              (int)got_sps.qpprime_y_zero_transform_bypass_flag,
              (int)got_sps.seq_scaling_matrix_present_flag);

   /* 不覆盖的项与应用给的值相同（level 按运行时的表换成语法值再比）。 */
   vkn_expect(&c, got_sps.profile_idc == (uint32_t)units.sps.profile_idc &&
                 got_sps.level_idc == vkn_h264_level_value((uint32_t)units.sps.level_idc),
              "SPS profile/level are %u/%u, expected %u/%u",
              (unsigned)got_sps.profile_idc, (unsigned)got_sps.level_idc,
              (unsigned)units.sps.profile_idc,
              (unsigned)vkn_h264_level_value((uint32_t)units.sps.level_idc));
   vkn_expect(&c, got_sps.chroma_format_idc == (uint32_t)units.sps.chroma_format_idc,
              "SPS chroma_format_idc is %u, expected %u",
              (unsigned)got_sps.chroma_format_idc, (unsigned)units.sps.chroma_format_idc);
   vkn_expect(&c, got_sps.log2_max_frame_num_minus4 ==
                    (uint32_t)units.sps.log2_max_frame_num_minus4,
              "SPS log2_max_frame_num_minus4 is %u, expected %u",
              (unsigned)got_sps.log2_max_frame_num_minus4,
              (unsigned)units.sps.log2_max_frame_num_minus4);
   vkn_expect(&c, got_sps.pic_width_in_mbs_minus1 ==
                    (uint32_t)units.sps.pic_width_in_mbs_minus1 &&
                 got_sps.pic_height_in_map_units_minus1 ==
                    (uint32_t)units.sps.pic_height_in_map_units_minus1,
              "SPS macroblocks are %u/%u, expected %u/%u",
              (unsigned)got_sps.pic_width_in_mbs_minus1,
              (unsigned)got_sps.pic_height_in_map_units_minus1,
              (unsigned)units.sps.pic_width_in_mbs_minus1,
              (unsigned)units.sps.pic_height_in_map_units_minus1);
   vkn_expect(&c, got_sps.frame_crop_right_offset ==
                    (uint32_t)units.sps.frame_crop_right_offset &&
                 got_sps.frame_crop_bottom_offset ==
                    (uint32_t)units.sps.frame_crop_bottom_offset,
              "SPS cropping is %u/%u, expected %u/%u",
              (unsigned)got_sps.frame_crop_right_offset,
              (unsigned)got_sps.frame_crop_bottom_offset,
              (unsigned)units.sps.frame_crop_right_offset,
              (unsigned)units.sps.frame_crop_bottom_offset);

   vkn_expect(&c, got_pps.num_ref_idx_l0_default_active_minus1 ==
                    expect.pps.num_ref_idx_l0_default_active_minus1 &&
                 got_pps.num_ref_idx_l1_default_active_minus1 ==
                    expect.pps.num_ref_idx_l1_default_active_minus1,
              "PPS num_ref_idx are %u/%u, expected %u/%u",
              (unsigned)got_pps.num_ref_idx_l0_default_active_minus1,
              (unsigned)got_pps.num_ref_idx_l1_default_active_minus1,
              (unsigned)expect.pps.num_ref_idx_l0_default_active_minus1,
              (unsigned)expect.pps.num_ref_idx_l1_default_active_minus1);
   vkn_expect(&c, got_pps.weighted_pred_flag == expect.pps.weighted_pred_flag &&
                 got_pps.weighted_bipred_idc == expect.pps.weighted_bipred_idc,
              "PPS weighted pred/bipred are %d/%u, expected %d/%u",
              (int)got_pps.weighted_pred_flag,
              (unsigned)got_pps.weighted_bipred_idc,
              (int)expect.pps.weighted_pred_flag,
              (unsigned)expect.pps.weighted_bipred_idc);
   vkn_expect(&c, got_pps.entropy_coding_mode_flag == expect.pps.entropy_coding_mode_flag &&
                 got_pps.transform_8x8_mode_flag == expect.pps.transform_8x8_mode_flag,
              "PPS entropy/transform8x8 are %d/%d, expected %d/%d",
              (int)got_pps.entropy_coding_mode_flag,
              (int)got_pps.transform_8x8_mode_flag,
              (int)expect.pps.entropy_coding_mode_flag,
              (int)expect.pps.transform_8x8_mode_flag);
   vkn_expect(&c,
              got_pps.pic_scaling_matrix_present_flag == false &&
                 got_pps.redundant_pic_cnt_present_flag == false &&
                 got_pps.bottom_field_pic_order_in_frame_present_flag == false,
              "PPS scaling/redundant/bottom_field are %d/%d/%d, expected 0/0/0",
              (int)got_pps.pic_scaling_matrix_present_flag,
              (int)got_pps.redundant_pic_cnt_present_flag,
              (int)got_pps.bottom_field_pic_order_in_frame_present_flag);
   vkn_expect(&c, got_pps.pic_init_qp_minus26 == units.pps.pic_init_qp_minus26 &&
                 got_pps.chroma_qp_index_offset == units.pps.chroma_qp_index_offset &&
                 got_pps.second_chroma_qp_index_offset ==
                    units.pps.second_chroma_qp_index_offset &&
                 got_pps.constrained_intra_pred_flag ==
                    (units.pps.flags.constrained_intra_pred_flag != 0u) &&
                 got_pps.deblocking_filter_control_present_flag ==
                    (units.pps.flags.deblocking_filter_control_present_flag != 0u),
              "PPS QP offsets / constrained / deblocking changed");

   vkn_expect(&c, has_sps == expect.sps_changed,
              "hasStdSPSOverrides is %d, expected %d", (int)has_sps,
              (int)expect.sps_changed);
   vkn_expect(&c, has_pps == expect.pps_changed,
              "hasStdPPSOverrides is %d, expected %d", (int)has_pps,
              (int)expect.pps_changed);
   vkn_expect(&c, has_any == (expect.sps_changed || expect.pps_changed),
              "hasOverrides is %d, expected %d", (int)has_any,
              (int)(expect.sps_changed || expect.pps_changed));

   vkn_test(name, c.fails == 0u ? VKN_PASS : VKN_FAIL,
            "poc_type %u->%u lsb_minus4 %u->%u refs %u->%u spsOver %d ppsOver %d",
            (unsigned)units.sps.pic_order_cnt_type,
            (unsigned)got_sps.pic_order_cnt_type,
            (unsigned)units.sps.log2_max_pic_order_cnt_lsb_minus4,
            (unsigned)got_sps.log2_max_pic_order_cnt_lsb_minus4,
            (unsigned)units.sps.max_num_ref_frames, (unsigned)got_sps.max_num_ref_frames,
            (int)has_sps, (int)has_pps);

done:
   free(data);
   if (params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, params, NULL);
   vkn_session_destroy(e, &session);
}

/* --------------------------------------------------------------- */
/* 9b. 码率控制的录制（-rc 与 -hevc 共用）                           */
/* --------------------------------------------------------------- */

/* 一组码率的一段：模式与两个目标（VBR 的 peak 只在 VBR 用）。 */
typedef struct {
   VkVideoEncodeRateControlModeFlagBitsKHR mode;
   uint64_t average;
   uint64_t peak;
} VknRcSpec;

/* 一段码率在 CONTROL 与 BEGIN_CODING 的 pNext 上要用到的全部结构。指针都在本结构里，
 * 生存期到本次录制调用结束（vkCmdControlVideoCodingKHR 按值复制，不留指针）。 */
typedef struct {
   VkVideoEncodeRateControlInfoKHR info;
   VkVideoEncodeRateControlLayerInfoKHR layer;
   VkVideoEncodeH264RateControlInfoKHR h264;
   VkVideoEncodeH264RateControlLayerInfoKHR layer_h264;
   VkVideoEncodeH265RateControlInfoKHR h265;
   VkVideoEncodeH265RateControlLayerInfoKHR layer_h265;
} VknRcInfo;

/* -rc 各组的 GOP 长度与 IDR 周期（帧）：CONTROL 的 gopFrameCount、idrPeriod 与编码计划
 * 的 IDR 周期都取它，改码率一组另按它打印每段第一个 GOP 的码率。 */
#define VKN_RC_GOP 30u

/* 一段码率换成 Vulkan 的四个结构：帧率固定 30/1（码率判据的口径），GOP 与 IDR 周期
 * 都取 VKN_RC_GOP、无 B 帧、单时间层；两种格式的层信息只填平均与峰值码率，量化的
 * 上下限留给驱动取库的缺省（与参考脚本的换算表相同）。 */
static const VkVideoEncodeRateControlInfoKHR *
vkn_rc_info_fill(VknRcInfo *r, const VknRcSpec *spec, bool h265)
{
   memset(r, 0, sizeof(r[0]));
   r->info.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_INFO_KHR;
   r->info.rateControlMode = spec->mode;
   r->info.layerCount = 1u;
   r->info.pLayers = &r->layer;
   r->layer.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_RATE_CONTROL_LAYER_INFO_KHR;
   r->layer.averageBitrate = spec->average;
   r->layer.maxBitrate = spec->peak != 0u ? spec->peak : spec->average;
   r->layer.frameRateNumerator = 30u;
   r->layer.frameRateDenominator = 1u;

   if (h265) {
      r->info.pNext = &r->h265;
      r->layer.pNext = &r->layer_h265;
      r->h265.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_RATE_CONTROL_INFO_KHR;
      r->h265.flags = VK_VIDEO_ENCODE_H265_RATE_CONTROL_REGULAR_GOP_BIT_KHR |
                      VK_VIDEO_ENCODE_H265_RATE_CONTROL_REFERENCE_PATTERN_FLAT_BIT_KHR;
      r->h265.gopFrameCount = VKN_RC_GOP;
      r->h265.idrPeriod = VKN_RC_GOP;
      r->h265.consecutiveBFrameCount = 0u;
      r->h265.subLayerCount = 1u;
      r->layer_h265.sType =
         VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_RATE_CONTROL_LAYER_INFO_KHR;
   } else {
      r->info.pNext = &r->h264;
      r->layer.pNext = &r->layer_h264;
      r->h264.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_INFO_KHR;
      r->h264.flags = VK_VIDEO_ENCODE_H264_RATE_CONTROL_REGULAR_GOP_BIT_KHR |
                      VK_VIDEO_ENCODE_H264_RATE_CONTROL_REFERENCE_PATTERN_FLAT_BIT_KHR;
      r->h264.gopFrameCount = VKN_RC_GOP;
      r->h264.idrPeriod = VKN_RC_GOP;
      r->h264.consecutiveBFrameCount = 0u;
      r->h264.temporalLayerCount = 1u;
      r->layer_h264.sType =
         VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_RATE_CONTROL_LAYER_INFO_KHR;
   }
   return &r->info;
}

/* 一组码率的计划：enabled 时前段是第一段；change_frame 起换成 second（0xFFFFFFFF
 * 表示不改）。begin_before=true 时"这一段在此帧递归"由调用方按帧号取。frame_count 是
 * -rc 这一组编的帧数（改码率一组是两段之和）。 */
typedef struct {
   bool enabled;
   VknRcSpec first;
   uint32_t change_frame;
   VknRcSpec second;
   uint32_t frame_count;
} VknRcPlan;

#define VKN_RC_NO_CHANGE 0xFFFFFFFFu

/* 这一帧的 BEGIN_CODING 该报哪一段：改码率的那一帧在 BeginVideoCoding 之后才执行
 * CONTROL，所以这一帧的开头仍是旧的一段；下一帧起才是新的一段。 */
static const VknRcSpec *
vkn_rc_begin_spec(const VknRcPlan *plan, uint32_t frame)
{
   if (!plan->enabled)
      return NULL;
   if (plan->change_frame != VKN_RC_NO_CHANGE && frame > plan->change_frame)
      return &plan->second;
   return &plan->first;
}

/* 这一帧要不要录一段 CONTROL 改状态（第一帧与改码率的那一帧），以及取哪一段。 */
static bool
vkn_rc_control_spec(const VknRcPlan *plan, uint32_t frame, const VknRcSpec **spec)
{
   *spec = NULL;
   if (!plan->enabled)
      return false;
   if (frame == 0u) {
      *spec = &plan->first;
      return true;
   }
   if (plan->change_frame != VKN_RC_NO_CHANGE && frame == plan->change_frame) {
      *spec = &plan->second;
      return true;
   }
   return false;
}

/* 从反馈字节数算码率（bps）：frames 帧、帧率 30/1。 */
static double
vkn_bitrate(const uint64_t *bytes, uint32_t from, uint32_t count)
{
   uint64_t total = 0u;
   uint32_t i;

   for (i = 0u; i < count; i++)
      total += bytes[from + i];
   if (count == 0u)
      return 0.0;
   return (double)total * 8.0 * 30.0 / (double)count;
}

/* --------------------------------------------------------------- */
/* 10. -h264                                                        */
/* --------------------------------------------------------------- */

typedef struct {
   const char *name;
   uint32_t width;
   uint32_t height;
   uint32_t frame_count;
   uint32_t idr_period;
   bool layered;
   bool nonref;
   bool intra_only;
} VknH264Config;

static const VknH264Config k_h264_configs[] = {
   {"h264-640x480-layered", 640u, 480u, 60u, 30u, true, false, false},
   {"h264-1920x1080-layered", 1920u, 1080u, 60u, 30u, true, false, false},
   {"h264-640x480-nonref", 640u, 480u, 60u, 30u, true, true, false},
   {"h264-640x480-intra", 640u, 480u, 60u, 1u, false, false, true},
   {"h264-640x480-separate", 640u, 480u, 60u, 30u, false, false, false},
};

typedef struct {
   bool idr;
   bool is_ref;
   uint32_t frame_num;
   uint32_t poc;
   uint32_t idr_id;
   int32_t slot;
   int32_t ref_index;
} VknFramePlan;

typedef struct {
   const VknH264Config *cfg;
   VkVideoSessionKHR session;
   VkDeviceMemory session_memory[VKN_MAX_SESSION_MEMORY];
   uint32_t session_memory_count;
   VkVideoSessionParametersKHR params;
   VkQueryPool query;
   VkCommandPool gfx_pool;
   VkCommandPool enc_pool;
   VkBuffer staging;
   VkDeviceMemory staging_memory;
   void *staging_map;
   VkBuffer bitstream[VKN_BATCH];
   VkDeviceMemory bitstream_memory[VKN_BATCH];
   void *bitstream_map[VKN_BATCH];
   VkDeviceSize bitstream_range;
   VkImage input[VKN_MAX_INPUTS];
   VkDeviceMemory input_memory[VKN_MAX_INPUTS];
   VkImageView input_view[VKN_MAX_INPUTS];
   uint32_t input_count;
   VkImage dpb[2];
   VkDeviceMemory dpb_memory[2];
   VkImageView dpb_view[2];
   uint32_t dpb_count;
   uint32_t dpb_layers;
   VkVideoEncodeFeedbackFlagsKHR feedback_flags;
   uint32_t feedback_count;
   VkSemaphore semaphore;
} VknRun;

/* NV12 源画面：横向慢速渐变底色加一个边长 32、每帧右移 4 像素的灰色方块。 */
static void
vkn_nv12_frame(uint8_t *dst, uint32_t width, uint32_t height, uint32_t index)
{
   const uint32_t luma_bytes = width * height;
   const uint32_t square = 32u;
   uint32_t y;
   uint32_t x;
   uint32_t left = 0u;
   uint32_t top = 0u;

   if (width > square)
      left = (index * 4u) % (width - square + 1u);
   if (height > square)
      top = (height - square) / 2u;

   for (y = 0u; y < height; y++) {
      for (x = 0u; x < width; x++) {
         const uint32_t ramp = width > 1u ? 16u + (x * 219u) / (width - 1u) : 128u;
         const bool in_square = y >= top && y < top + square && x >= left &&
                                x < left + square;

         dst[(size_t)y * width + x] = (uint8_t)(in_square ? 128u : ramp);
      }
   }
   for (y = 0u; y < height / 2u; y++) {
      for (x = 0u; x < width / 2u; x++) {
         dst[luma_bytes + (size_t)y * width + 2u * x] = 128u;
         dst[luma_bytes + (size_t)y * width + 2u * x + 1u] = 128u;
      }
   }
}

/* CBR 码率判据用的源画面：上面的渐变与方块，每个像素再加一个逐帧不同的小幅噪声（亮度
 * ±12、两个色度 ±6，按帧号作种子的 xorshift32，结果夹在 16～235 与 16～240）。
 *
 * 用途：码率判据测的是码率控制能否把码率维持在目标附近，而不是编码器对静止画面的
 * 压缩率。只有渐变与方块的画面在 1920×1080 上 QP 降到下限 10 时每个 P 帧也只有约
 * 90 字节（开发板实测，4 Mbit/s 的目标约为每帧 16.7 KB），任何不写填充数据的码率控制
 * 都到不了目标；规范对 CBR 只要求"尝试"恒定码率（encode.adoc 的
 * VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR），编码库照 MPP 也不写填充数据。逐帧
 * 不同的噪声让每个 P 帧都有要编的残差，码率控制才有可调的余地。
 *
 * 画面只进编码输入，不显示；噪声幅度小（亮度最多变 12 级），没有大面积的亮暗变化。 */
static void
vkn_nv12_frame_rc(uint8_t *dst, uint32_t width, uint32_t height, uint32_t index)
{
   const size_t luma_bytes = (size_t)width * height;
   const size_t chroma_bytes = luma_bytes / 2u;
   uint32_t state = (index + 1u) * 2654435761u ^ 0x9e3779b9u;
   size_t i;

   vkn_nv12_frame(dst, width, height, index);
   if (state == 0u)
      state = 1u;
   for (i = 0u; i < luma_bytes + chroma_bytes; i++) {
      const bool luma = i < luma_bytes;
      const int32_t span = luma ? 25 : 13;
      const int32_t limit = luma ? 235 : 240;
      int32_t v;

      state ^= state << 13;
      state ^= state >> 17;
      state ^= state << 5;
      v = (int32_t)dst[i] + (int32_t)(state % (uint32_t)span) - span / 2;
      if (v < 16)
         v = 16;
      if (v > limit)
         v = limit;
      dst[i] = (uint8_t)v;
   }
}

/* 码率判据的一组是否用带噪声的源画面：-rc 的四组（CBR 与 VBR）都用。VBR 同样要有
 * 可编的残差：只有渐变与方块时，平均 4、峰值 6 Mbit/s 的 VBR 在 60 帧里把帧 QP 从
 * 15 降到下限 10，P 帧仍只有 79～97 字节，实际平均 81 kbit/s（开发板实测，驱动日志
 * 的 average QP 逐帧读数），测到的是静止画面的压缩率，不是码率控制。 */
static bool
vkn_rc_rich_source(const VknRcPlan *plan)
{
   return plan != NULL && plan->enabled;
}

/* 一帧源画面：码率判据的各组取带噪声的一份，其余取渐变与方块。 */
static void
vkn_source_frame(uint8_t *dst, uint32_t width, uint32_t height, uint32_t index,
                 const VknRcPlan *plan)
{
   if (vkn_rc_rich_source(plan))
      vkn_nv12_frame_rc(dst, width, height, index);
   else
      vkn_nv12_frame(dst, width, height, index);
}

/* 一帧的计划（与 FFmpeg 的填法相同）：IDR 的 frame_num 归零，非 IDR 的 frame_num =
 * 上一帧的 frame_num 加上"上一帧作不作参考"；POC 是相对上一个 IDR 的显示序号（H.264
 * 用 POC 类型 2 时乘 2，H.265 的 POC 直接是显示序号，poc_scale 区分两者）。非参考帧
 * 不改解码端的参考状态。 */
static void
vkn_build_plans(uint32_t frame_count, uint32_t idr_period, bool nonref, bool intra_only,
                uint32_t poc_scale, VknFramePlan *plans)
{
   uint32_t prev_fn = 0u;
   bool prev_ref = true;
   uint32_t last_idr = 0u;
   uint32_t idr_count = 0u;
   int32_t last_ref = -1;
   uint32_t i;

   for (i = 0u; i < frame_count; i++) {
      VknFramePlan *p = &plans[i];
      const bool idr = intra_only || (idr_period != 0u && (i % idr_period) == 0u);
      const bool is_ref = idr || !(nonref && (i & 1u) != 0u);

      memset(p, 0, sizeof(p[0]));
      p->idr = idr;
      p->is_ref = is_ref;
      p->idr_id = 0u;
      if (idr) {
         p->frame_num = 0u;
         p->poc = 0u;
         p->idr_id = idr_count++;
         last_idr = i;
      } else {
         p->frame_num = prev_fn + (prev_ref ? 1u : 0u);
         p->poc = (i - last_idr) * poc_scale;
      }
      p->ref_index = idr ? -1 : last_ref;
      /* setup 槽不能是这一帧的参考槽：读参考与写重建不能落在同一层。有两个槽时
       * 取另一个；IDR 没有参考，取 0。 */
      if (intra_only)
         p->slot = -1;
      else if (p->ref_index >= 0)
         p->slot = plans[p->ref_index].slot == 0 ? 1 : 0;
      else
         p->slot = 0;
      if (is_ref)
         last_ref = (int32_t)i;
      prev_fn = p->frame_num;
      prev_ref = is_ref;
   }
}

/* 把一批输入图像从 3D 队列写进暂存缓冲的同一帧数据（每帧两份复制：亮度与色度）。 */
static void
vkn_record_upload(VkCommandBuffer cmd, VkImage *images, uint32_t count, VkBuffer staging,
                  uint32_t width, uint32_t height, uint32_t gfx_family, uint32_t enc_family)
{
   VkImageMemoryBarrier2 bars[VKN_BATCH];
   VkImageMemoryBarrier2 rel[VKN_BATCH];
   VkDependencyInfo dep;
   VkBufferImageCopy copies[2];
   const VkDeviceSize frame_bytes = (VkDeviceSize)width * height * 3u / 2u;
   const VkDeviceSize chroma_off = (VkDeviceSize)width * height;
   uint32_t i;

   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;

   for (i = 0u; i < count; i++) {
      memset(&bars[i], 0, sizeof(bars[i]));
      bars[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bars[i].srcStageMask = 0u;
      bars[i].srcAccessMask = 0u;
      bars[i].dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
      bars[i].dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
      bars[i].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      bars[i].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      bars[i].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bars[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bars[i].image = images[i];
      bars[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bars[i].subresourceRange.levelCount = 1u;
      bars[i].subresourceRange.layerCount = 1u;
   }
   dep.imageMemoryBarrierCount = count;
   dep.pImageMemoryBarriers = bars;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);

   for (i = 0u; i < count; i++) {
      VkBufferImageCopy *luma = &copies[0];
      VkBufferImageCopy *chroma = &copies[1];

      memset(copies, 0, sizeof(copies));
      luma->bufferOffset = (VkDeviceSize)i * frame_bytes;
      luma->bufferRowLength = width;
      luma->bufferImageHeight = height;
      luma->imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_0_BIT;
      luma->imageSubresource.layerCount = 1u;
      luma->imageExtent.width = width;
      luma->imageExtent.height = height;
      luma->imageExtent.depth = 1u;

      chroma->bufferOffset = (VkDeviceSize)i * frame_bytes + chroma_off;
      chroma->bufferRowLength = width / 2u;
      chroma->bufferImageHeight = height / 2u;
      chroma->imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_1_BIT;
      chroma->imageSubresource.layerCount = 1u;
      chroma->imageExtent.width = width / 2u;
      chroma->imageExtent.height = height / 2u;
      chroma->imageExtent.depth = 1u;

      pfn_vkCmdCopyBufferToImage(cmd, staging, images[i],
                                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 2u, copies);
   }

   /* 归属转交：这批图像交给编码族（release）。目标族的 acquire 在编码命令缓冲的
    * 开头做。 */
   for (i = 0u; i < count; i++) {
      memset(&rel[i], 0, sizeof(rel[i]));
      rel[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      rel[i].srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
      rel[i].srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
      rel[i].dstStageMask = 0u;
      rel[i].dstAccessMask = 0u;
      rel[i].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      rel[i].newLayout = VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR;
      rel[i].srcQueueFamilyIndex = gfx_family;
      rel[i].dstQueueFamilyIndex = enc_family;
      rel[i].image = images[i];
      rel[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      rel[i].subresourceRange.levelCount = 1u;
      rel[i].subresourceRange.layerCount = 1u;
   }
   dep.imageMemoryBarrierCount = count;
   dep.pImageMemoryBarriers = rel;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);
}

/* 编码队列一侧的输入图像（acquire）与 DPB 的首次布局转换。 */
static void
vkn_record_prepare(VkCommandBuffer cmd, VkImage *inputs, uint32_t input_count,
                   VkImage *dpbs, uint32_t dpb_count, uint32_t dpb_layers,
                   bool first_batch, uint32_t gfx_family, uint32_t enc_family,
                   VkQueryPool query, uint32_t query_count)
{
   VkImageMemoryBarrier2 bars[VKN_BATCH + 2u];
   VkDependencyInfo dep;
   uint32_t n = 0u;
   uint32_t i;

   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;

   /* 查询池在编码队列上复位（编码反馈查询在这里用）。 */
   if (first_batch && query != VK_NULL_HANDLE)
      pfn_vkCmdResetQueryPool(cmd, query, 0u, query_count);


   for (i = 0u; i < input_count; i++) {
      VkImageMemoryBarrier2 *bar = &bars[n++];

      memset(bar, 0, sizeof(*bar));
      bar->sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bar->srcStageMask = 0u;
      bar->srcAccessMask = 0u;
      bar->dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
      bar->dstAccessMask = VK_ACCESS_2_VIDEO_ENCODE_READ_BIT_KHR;
      bar->oldLayout = VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR;
      bar->newLayout = VK_IMAGE_LAYOUT_VIDEO_ENCODE_SRC_KHR;
      bar->srcQueueFamilyIndex = gfx_family;
      bar->dstQueueFamilyIndex = enc_family;
      bar->image = inputs[i];
      bar->subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bar->subresourceRange.levelCount = 1u;
      bar->subresourceRange.layerCount = 1u;
   }

   if (first_batch) {
      for (i = 0u; i < dpb_count; i++) {
         VkImageMemoryBarrier2 *bar = &bars[n++];

         memset(bar, 0, sizeof(*bar));
         bar->sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
         bar->srcStageMask = 0u;
         bar->srcAccessMask = 0u;
         bar->dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_ENCODE_BIT_KHR;
         bar->dstAccessMask = VK_ACCESS_2_VIDEO_ENCODE_READ_BIT_KHR |
                              VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR;
         bar->oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
         bar->newLayout = VK_IMAGE_LAYOUT_VIDEO_ENCODE_DPB_KHR;
         bar->srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
         bar->dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
         bar->image = dpbs[i];
         bar->subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
         bar->subresourceRange.levelCount = 1u;
         bar->subresourceRange.layerCount = dpb_layers;
      }
   }

   dep.imageMemoryBarrierCount = n;
   dep.pImageMemoryBarriers = bars;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);
}

/* 覆盖位期待的来由：往 why 里追加一项，项与项之间用 "; " 隔开；装不下时截断。 */
static void
vkn_why_add(char *why, size_t why_cap, const char *fmt, ...)
{
   size_t used = strlen(why);
   va_list ap;

   if (used != 0u && used + 2u < why_cap) {
      memcpy(why + used, "; ", 3u);
      used += 2u;
   }
   if (used + 1u >= why_cap)
      return;
   va_start(ap, fmt);
   vsnprintf(why + used, why_cap - used, fmt, ap);
   va_end(ap);
}

/* 一帧 H.264 的片头：vkn_record_frame 交给 vkCmdEncodeVideoKHR 的就是这一份，覆盖位
 * 的期待（vkn_h264_override_expected）也从这一份算，两处不各写一遍。non_idr_i 只由
 * -bad 用（主类型 I、IdrPicFlag 0）。 */
static void
vkn_h264_slice_header(const VknFramePlan *plan, bool non_idr_i,
                      StdVideoEncodeH264SliceHeader *slice)
{
   memset(slice, 0, sizeof(slice[0]));
   slice->flags.direct_spatial_mv_pred_flag = 1u;
   slice->flags.num_ref_idx_active_override_flag = 0u;
   slice->first_mb_in_slice = 0u;
   slice->slice_type = (plan->idr || non_idr_i) ? (uint8_t)STD_VIDEO_H264_SLICE_TYPE_I
                                                : (uint8_t)STD_VIDEO_H264_SLICE_TYPE_P;
   slice->slice_alpha_c0_offset_div2 = 0;
   slice->slice_beta_offset_div2 = 0;
   slice->slice_qp_delta = 0;
   slice->cabac_init_idc = 0u;
   slice->disable_deblocking_filter_idc = 0u;
   slice->pWeightTable = NULL;
}

/* 一帧 H.264 的 BITSTREAM_HAS_OVERRIDES 期待：这一帧用到的 SPS 或 PPS 被驱动改过
 * （expect 由覆盖表的拷贝 vkn_h264_expected 算出），或片头有一项与硬件写的取值不同，
 * 就期待 1，否则期待 0。比较的片头项与硬件写的取值照驱动模块文档的"反馈"一节：
 * num_ref_idx_active_override_flag 写 0，cabac_init_idc 写 0；其余片头项硬件照应用
 * 的取值写或片头里没有，不计入。查询只回 0 或 1，所以期待也只有这两个值。why 写期待
 * 的来由（改过的参数集、不同的片头项），用于不符时的一行。 */
static uint32_t
vkn_h264_override_expected(const VknH264Expect *expect,
                           const StdVideoEncodeH264SliceHeader *slice, char *why,
                           size_t why_cap)
{
   why[0] = '\0';
   if (expect->sps_changed)
      vkn_why_add(why, why_cap, "the SPS is overridden");
   if (expect->pps_changed)
      vkn_why_add(why, why_cap, "the PPS is overridden");
   if (slice->flags.num_ref_idx_active_override_flag != 0u)
      vkn_why_add(why, why_cap, "num_ref_idx_active_override_flag is %u, the hardware "
                  "writes 0", (unsigned)slice->flags.num_ref_idx_active_override_flag);
   if (slice->cabac_init_idc != 0u)
      vkn_why_add(why, why_cap, "cabac_init_idc is %u, the hardware writes 0",
                  (unsigned)slice->cabac_init_idc);
   if (why[0] != '\0')
      return 1u;
   snprintf(why, why_cap, "no parameter set is overridden and the compared slice header "
            "fields equal the hardware values");
   return 0u;
}

/* 一帧的编码记录（BeginCoding、RESET、码率 CONTROL、反馈查询、Encode、EndCoding）。
 * rc_plan 为 NULL 时不录码率结构（-h264 的各组）；给了时 BEGIN_CODING 的 pNext 报
 * 当前一段，第一帧与改码率的那一帧另在其后录一段 ENCODE_RATE_CONTROL。
 * non_idr_i 只由 -bad 用：主类型 I、IdrPicFlag 0，驱动会在录制时拒绝并给查询写
 * ERROR（本探针要用它核对"非 IDR 的 I 帧"这条路径）。
 * dpb_views 只在这一帧要 setup 槽或参考槽时取用；两者都不要时可以传 NULL（-sync 只编
 * 帧内 IDR）。要用却是 NULL 时不录任何命令，回 false 并在 why 写原因；其余情况回 true。 */
static bool
vkn_record_frame(VkCommandBuffer cmd, const VknH264Config *cfg, uint32_t frame,
                 const VknFramePlan *plan, const VknFramePlan *plans,
                 VkVideoSessionKHR session, VkVideoSessionParametersKHR params,
                 VkImageView input_view, VkImageView *dpb_views,
                 VkBuffer dst_buffer, VkDeviceSize dst_range, VkQueryPool query,
                 const VknRcPlan *rc_plan, bool non_idr_i, char *why, size_t why_cap)
{
   VkVideoBeginCodingInfoKHR begin;
   VkVideoCodingControlInfoKHR control;
   VkVideoEndCodingInfoKHR end;
   VkVideoEncodeInfoKHR encode;
   VkVideoPictureResourceInfoKHR input_res;
   VkVideoPictureResourceInfoKHR setup_res;
   VkVideoPictureResourceInfoKHR ref_res;
   VkVideoReferenceSlotInfoKHR setup_slot;
   VkVideoReferenceSlotInfoKHR ref_slot;
   VkVideoReferenceSlotInfoKHR begin_slots[2];
   VkVideoReferenceSlotInfoKHR encode_ref[1];
   VkVideoEncodeH264PictureInfoKHR picture_info;
   VkVideoEncodeH264NaluSliceInfoKHR slice_entry;
   VkVideoEncodeH264DpbSlotInfoKHR dpb_info[2];
   StdVideoEncodeH264PictureInfo picture;
   StdVideoEncodeH264SliceHeader slice;
   StdVideoEncodeH264ReferenceListsInfo ref_lists;
   StdVideoEncodeH264ReferenceInfo setup_ref;
   StdVideoEncodeH264ReferenceInfo ref_ref;
   VknRcInfo rc_begin; /* 生存到 vkCmdBeginVideoCodingKHR 调用之后（pNext 指向它） */
   const bool has_setup = !cfg->intra_only && !non_idr_i;
   const bool has_ref = !plan->idr && plan->ref_index >= 0;
   uint32_t begin_count = 0u;

   if ((has_setup || has_ref) && dpb_views == NULL) {
      snprintf(why, why_cap, "frame %u needs DPB image views (setup slot %d, reference "
               "slot %d) but the caller passed dpb_views=NULL; nothing was recorded",
               (unsigned)frame, has_setup ? (int)plan->slot : -1,
               has_ref ? (int)plans[plan->ref_index].slot : -1);
      return false;
   }

   /* 图像信息。 */
   memset(&picture, 0, sizeof(picture));
   picture.flags.IdrPicFlag = plan->idr ? 1u : 0u;
   picture.flags.is_reference = plan->is_ref ? 1u : 0u;
   picture.seq_parameter_set_id = 0u;
   picture.pic_parameter_set_id = 0u;
   picture.idr_pic_id = (uint16_t)plan->idr_id;
   picture.primary_pic_type = non_idr_i ? STD_VIDEO_H264_PICTURE_TYPE_I
                                        : (plan->idr ? STD_VIDEO_H264_PICTURE_TYPE_IDR
                                                     : STD_VIDEO_H264_PICTURE_TYPE_P);
   picture.frame_num = (uint16_t)plan->frame_num;
   picture.PicOrderCnt = (int32_t)plan->poc;
   picture.pRefLists = NULL;

   vkn_h264_slice_header(plan, non_idr_i, &slice);

   memset(&slice_entry, 0, sizeof(slice_entry));
   slice_entry.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_NALU_SLICE_INFO_KHR;
   slice_entry.constantQp = 26;
   slice_entry.pStdSliceHeader = &slice;

   memset(&picture_info, 0, sizeof(picture_info));
   picture_info.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_PICTURE_INFO_KHR;
   picture_info.pStdPictureInfo = &picture;
   picture_info.naluSliceEntryCount = 1u;
   picture_info.pNaluSliceEntries = &slice_entry;

   /* 参考列表：P 帧的唯一活动 L0 项是会话状态里的那个参考槽。 */
   if (!plan->idr) {
      memset(&ref_lists, 0, sizeof(ref_lists));
      ref_lists.num_ref_idx_l0_active_minus1 = 0u;
      ref_lists.num_ref_idx_l1_active_minus1 = 0u;
      ref_lists.RefPicList0[0] = (int8_t)plans[plan->ref_index < 0 ? 0 : plan->ref_index].slot;
      picture.pRefLists = &ref_lists;
   }

   /* 输入图像。 */
   memset(&input_res, 0, sizeof(input_res));
   input_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   input_res.codedOffset = (VkOffset2D){0, 0};
   input_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
   input_res.imageViewBinding = input_view;

   /* setup 槽：本帧的重建帧写到这里。 */
   memset(&setup_res, 0, sizeof(setup_res));
   setup_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   setup_res.codedOffset = (VkOffset2D){0, 0};
   setup_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
   /* 只编帧内与 -bad 的非 IDR I 帧不给 setup 槽（has_setup 为假），这时不取 dpb_views。 */
   if (has_setup) {
      setup_res.imageViewBinding =
         cfg->layered ? dpb_views[0]
                      : (plan->slot >= 0 ? dpb_views[plan->slot] : dpb_views[0]);
      setup_res.baseArrayLayer = cfg->layered ? (uint32_t)plan->slot : 0u;
   }

   memset(&setup_ref, 0, sizeof(setup_ref));
   setup_ref.primary_pic_type = picture.primary_pic_type;
   setup_ref.FrameNum = picture.frame_num;
   setup_ref.PicOrderCnt = picture.PicOrderCnt;

   memset(&dpb_info[0], 0, sizeof(dpb_info[0]));
   dpb_info[0].sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_DPB_SLOT_INFO_KHR;
   dpb_info[0].pStdReferenceInfo = &setup_ref;

   memset(&setup_slot, 0, sizeof(setup_slot));
   setup_slot.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup_slot.pNext = &dpb_info[0];
   setup_slot.slotIndex = plan->slot;
   setup_slot.pPictureResource = &setup_res;

   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR;
   begin.videoSession = session;
   begin.videoSessionParameters = params;

   /* 参考槽。 */
   if (has_ref) {
      const VknFramePlan *ref = &plans[plan->ref_index];

      memset(&ref_res, 0, sizeof(ref_res));
      ref_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
      ref_res.codedOffset = (VkOffset2D){0, 0};
      ref_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
      ref_res.imageViewBinding =
         cfg->layered ? dpb_views[0] : (ref->slot >= 0 ? dpb_views[ref->slot] : dpb_views[0]);
      ref_res.baseArrayLayer = cfg->layered ? (uint32_t)ref->slot : 0u;

      memset(&ref_ref, 0, sizeof(ref_ref));
      ref_ref.primary_pic_type = ref->idr ? STD_VIDEO_H264_PICTURE_TYPE_IDR
                                          : STD_VIDEO_H264_PICTURE_TYPE_P;
      ref_ref.FrameNum = (uint16_t)ref->frame_num;
      ref_ref.PicOrderCnt = (int32_t)ref->poc;

      memset(&dpb_info[1], 0, sizeof(dpb_info[1]));
      dpb_info[1].sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H264_DPB_SLOT_INFO_KHR;
      dpb_info[1].pStdReferenceInfo = &ref_ref;

      memset(&ref_slot, 0, sizeof(ref_slot));
      ref_slot.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      ref_slot.pNext = &dpb_info[1];
      ref_slot.slotIndex = ref->slot;
      ref_slot.pPictureResource = &ref_res;

      begin_slots[begin_count++] = ref_slot;
   }
   if (has_setup) {
      VkVideoReferenceSlotInfoKHR setup_copy = setup_slot;

      setup_copy.slotIndex = -1;
      begin_slots[begin_count++] = setup_copy;
   }
   begin.referenceSlotCount = begin_count;
   begin.pReferenceSlots = begin_count != 0u ? begin_slots : NULL;

   memset(&control, 0, sizeof(control));
   control.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
   control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;

   memset(&encode, 0, sizeof(encode));
   encode.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_INFO_KHR;
   encode.pNext = &picture_info;
   encode.srcPictureResource = input_res;
   encode.pSetupReferenceSlot = has_setup ? &setup_slot : NULL;
   if (has_ref) {
      encode_ref[0] = ref_slot;
      encode.referenceSlotCount = 1u;
      encode.pReferenceSlots = encode_ref;
   }
   encode.dstBuffer = dst_buffer;
   encode.dstBufferOffset = 0u;
   encode.dstBufferRange = dst_range;
   encode.precedingExternallyEncodedBytes = 0u;

   memset(&end, 0, sizeof(end));
   end.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR;

   /* 码率：这一帧开头报的状态（改码率的那一帧报旧的一段）。 */
   if (rc_plan != NULL && rc_plan->enabled) {
      const VknRcSpec *spec = vkn_rc_begin_spec(rc_plan, frame);

      begin.pNext = spec != NULL ? vkn_rc_info_fill(&rc_begin, spec, false) : NULL;
   }

   pfn_vkCmdBeginVideoCodingKHR(cmd, &begin);
   if (frame == 0u)
      pfn_vkCmdControlVideoCodingKHR(cmd, &control);
   /* 第一帧与改码率的那一帧：一段 CONTROL 把会话的码率状态换成新的一段。 */
   if (rc_plan != NULL && rc_plan->enabled) {
      const VknRcSpec *spec = NULL;

      if (vkn_rc_control_spec(rc_plan, frame, &spec)) {
         VknRcInfo ri;
         VkVideoCodingControlInfoKHR ctl;

         memset(&ctl, 0, sizeof(ctl));
         ctl.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
         ctl.flags = VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR;
         ctl.pNext = vkn_rc_info_fill(&ri, spec, false);
         pfn_vkCmdControlVideoCodingKHR(cmd, &ctl);
      }
   }
   pfn_vkCmdBeginQuery(cmd, query, frame, 0u);
   pfn_vkCmdEncodeVideoKHR(cmd, &encode);
   pfn_vkCmdEndQuery(cmd, query, frame);
   pfn_vkCmdEndVideoCodingKHR(cmd, &end);
   return true;
}

/* 读回之前填满结果缓冲的值。驱动不会写出这个值：状态是 VkQueryResultStatusKHR 的
 * 小整数，偏移与字节数受码流缓冲大小限制。 */
#define VKN_QUERY_FILL 0xCDCDCDCDCDCDCDCDull

/* 读 count 条编码反馈查询的结果（64 位、带 WITH_STATUS、带 WAIT）。
 *
 * 规范（queries.adoc 的 "the layout in memory"）要求每条查询的结果相隔 stride 字节，
 * stride 小于一条查询的全部值（反馈值加状态）时写进内存的值未定义；因此 stride 取
 * per_query 个 64 位值。第 q 条查询的第 s 个值在 results[q * per_query + s]。
 *
 * 读回前用 VKN_QUERY_FILL 填满缓冲，读回后核对每条查询的状态槽：仍是填充值说明
 * 驱动没有写这一槽，与"写了 0"区分开。回 true 读到了全部状态；回 false 时 why 写
 * 原因（返回码，或哪一条查询的哪一槽仍是填充值）。 */
static bool
vkn_read_feedback(VknEnv *e, VkQueryPool pool, uint32_t first, uint32_t count,
                  uint32_t per_query, uint32_t status_slot, uint64_t *results,
                  size_t results_cap, char *why, size_t why_cap)
{
   const VkDeviceSize stride = (VkDeviceSize)per_query * sizeof(uint64_t);
   const size_t words = (size_t)count * per_query;
   VkResult res;
   size_t i;
   uint32_t q;

   if (words > results_cap) {
      snprintf(why, why_cap, "%u queries of %u values need %zu words, the buffer has "
               "%zu", (unsigned)count, (unsigned)per_query, words, results_cap);
      return false;
   }
   for (i = 0u; i < words; i++)
      results[i] = VKN_QUERY_FILL;
   res = pfn_vkGetQueryPoolResults(e->device, pool, first, count,
                                   words * sizeof(uint64_t), results, stride,
                                   VK_QUERY_RESULT_64_BIT |
                                      VK_QUERY_RESULT_WITH_STATUS_BIT_KHR |
                                      VK_QUERY_RESULT_WAIT_BIT);
   if (res != VK_SUCCESS) {
      snprintf(why, why_cap, "vkGetQueryPoolResults(first %u, count %u, stride %llu) "
               "returned %d", (unsigned)first, (unsigned)count,
               (unsigned long long)stride, (int)res);
      return false;
   }
   for (q = 0u; q < count; q++) {
      const uint64_t *r = &results[(size_t)q * per_query];
      const uint64_t st = r[status_slot];
      uint32_t s;

      if (st == VKN_QUERY_FILL) {
         snprintf(why, why_cap, "query %u (slot %u of %u, stride %llu): the status "
                  "still holds the fill value 0x%llx; the driver did not write it",
                  (unsigned)(first + q), (unsigned)status_slot, (unsigned)per_query,
                  (unsigned long long)stride, (unsigned long long)VKN_QUERY_FILL);
         return false;
      }
      /* 64 位结果里状态是有符号整数（queries.adoc 的 WITH_STATUS 一条），高 32 位必须是
       * 低 32 位的符号扩展；驱动只写低半字时高半字留着填充值的一半，这里能看出来。 */
      if ((uint64_t)(int64_t)(int32_t)(uint32_t)st != st) {
         snprintf(why, why_cap, "query %u (slot %u of %u): the status 0x%016llx is not "
                  "a sign-extended 32-bit value; the high half was not written as "
                  "64-bit", (unsigned)(first + q), (unsigned)status_slot,
                  (unsigned)per_query, (unsigned long long)st);
         return false;
      }
      /* 反馈值（码流偏移、字节数、覆盖位）都是无符号数，受码流缓冲范围限制，远小于
       * 4 GiB：高 32 位不为 0 说明同样只写了低半字（或写错了位置）。状态为负时规范
       * 规定反馈值未定义（queries.adoc 的 video encode feedback 一节），为 0 时结果
       * 不可用，只在状态为正时核。 */
      for (s = 0u; (int64_t)st > 0 && s < per_query; s++) {
         if (s != status_slot && (r[s] >> 32) != 0u) {
            snprintf(why, why_cap, "query %u (slot %u of %u): the feedback value "
                     "0x%016llx has a non-zero high half; the value was not written as "
                     "64-bit", (unsigned)(first + q), (unsigned)s, (unsigned)per_query,
                     (unsigned long long)r[s]);
            return false;
         }
      }
   }
   return true;
}

/* 一个配置的运行：建会话与资源，分批上传、编码、取反馈、拼码流并核对每一帧。
 * out_dir 为 NULL 时不写文件（-rc 的几组不留码流）；out_frame_bytes 非空时按帧号
 * 抄下反馈给的字节数（-rc 的码率判据用它）。 */
static int
vkn_h264_run(VknEnv *e, const char *out_dir, const VknH264Config *cfg,
             const VknRcPlan *rc_plan, uint64_t *out_frame_bytes)
{
   VknH264Caps caps;
   VknH264Units units;
   VknH264Chain chain;
   VknH264Expect expect;
   VknSpsInfo sps_info;
   VknPpsInfo pps_info;
   VknFramePlan plans[VKN_MAX_FRAMES];
   VknRun run;
   VkVideoFormatPropertiesKHR src_fmt;
   VkVideoFormatPropertiesKHR dpb_fmt;
   VkQueryPoolVideoEncodeFeedbackCreateInfoKHR feedback;
   VkVideoProfileListInfoKHR profile_list;
   VkQueryPoolCreateInfo qinfo;
   VkCommandPoolCreateInfo pinfo;
   VkSemaphoreCreateInfo sinfo;
   const bool write_files = out_dir != NULL;
   char why[256];
   char path[512];
   uint8_t *ps_data = NULL;
   uint32_t ps_size = 1024u;
   uint8_t rbsp[512];
   uint32_t rbsp_size = 0u;
   bool has_sps = false;
   bool has_pps = false;
   bool has_any = false;
   FILE *stream = NULL;
   FILE *source = NULL;
   const VkDeviceSize frame_bytes = (VkDeviceSize)cfg->width * cfg->height * 3u / 2u;
   const uint32_t max_dpb = cfg->intra_only ? 0u : 2u;
   const uint32_t max_active = cfg->intra_only ? 0u : 1u;
   uint32_t checked = 0u;
   uint64_t total_bytes = 0u;
   uint32_t slot_offset = 0u;
   uint32_t slot_bytes = 0u;
   uint32_t slot_over = 0u;
   uint32_t status_slot = 0u;
   uint32_t per_query = 1u;
   bool has_over = false;
   uint32_t batch_frames;
   uint32_t frame;
   uint32_t b;
   VkResult res;
   VknChecks c;

   memset(&run, 0, sizeof(run));
   run.cfg = cfg;
   memset(&c, 0, sizeof(c));

   why[0] = '\0';
   res = vkn_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_SKIP, "the H.264 encode profile is not reported (%s)", why);
      return -1;
   }
   vkn_h264_units_ffmpeg(&units, cfg->width, cfg->height, false, 0u);
   vkn_h264_expected(&units.sps, &units.pps, &expect);
   vkn_build_plans(cfg->frame_count, cfg->idr_period, cfg->nonref, cfg->intra_only, 2u,
                   plans);
   vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);

   /* 视频格式（编码输入与 DPB）。 */
   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
                        &src_fmt, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_SKIP, "the encode source format is not reported: %s", why);
      return -1;
   }
   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                        &dpb_fmt, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_SKIP, "the DPB format is not reported: %s", why);
      return -1;
   }
   if (src_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM ||
       dpb_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM) {
      vkn_test(cfg->name, VKN_SKIP, "the video formats are 0x%x/0x%x, expected NV12",
               (unsigned)src_fmt.format, (unsigned)dpb_fmt.format);
      return -1;
   }
   if (!pfn_vkCmdPipelineBarrier2 || !e->sync2_enabled) {
      vkn_test(cfg->name, VKN_SKIP, "synchronization2 is not enabled on this device");
      return -1;
   }

   /* 会话与参数对象。 */
   {
      VknSession sess;

      memset(&sess, 0, sizeof(sess));
      why[0] = '\0';
      if (vkn_session_create(e, &chain.profile, (VkExtent2D){cfg->width, cfg->height},
                             max_dpb, max_active, VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                             &caps.caps.stdHeaderVersion, &sess, why, sizeof(why)) != 0) {
         run.session = sess.session;
         run.session_memory_count = sess.memory_count;
         memcpy(run.session_memory, sess.memory, sizeof(run.session_memory));
         vkn_test(cfg->name, VKN_FAIL, "session: %s", why);
         goto fail;
      }
      run.session = sess.session;
      run.session_memory_count = sess.memory_count;
      memcpy(run.session_memory, sess.memory, sizeof(run.session_memory));
   }
   why[0] = '\0';
   if (vkn_params_create(e, run.session, &units.sps, &units.pps, &run.params, why,
                         sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "parameters: %s", why);
      goto fail;
   }

   /* 取回参数集码流（写进文件的头部，并解析期待里的片头字段）。缓冲由它按查询到的
    * 大小分配。 */
   why[0] = '\0';
   if (vkn_params_get(e, run.params, 0u, 0u, &ps_data, &ps_size, &has_sps, &has_pps,
                      &has_any, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "get encoded: %s", why);
      goto fail;
   }
   rbsp_size = 0u;
   if (!vkn_find_nal(ps_data, ps_size, 7u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), &rbsp_size) ||
       !vkn_parse_sps(rbsp, rbsp_size, &sps_info)) {
      vkn_test(cfg->name, VKN_FAIL, "the parameter sets carry no parsable SPS");
      goto fail;
   }
   rbsp_size = 0u;
   if (!vkn_find_nal(ps_data, ps_size, 8u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), &rbsp_size) ||
       !vkn_parse_pps(rbsp, rbsp_size, &pps_info)) {
      vkn_test(cfg->name, VKN_FAIL, "the parameter sets carry no parsable PPS");
      goto fail;
   }
   /* 外卡在组入口已整组 SKIP，走到这里的一定是本驱动。POC 类型决定后面逐帧怎样解析
    * 片头，取回的 SPS 与期待不符时后面的码流检查没有意义，直接记 FAIL。 */
   why[0] = '\0';
   if (!vkn_h264_sps_override_ok((uint32_t)units.sps.pic_order_cnt_type, &expect,
                                 sps_info.pic_order_cnt_type, has_sps, why, sizeof(why))) {
      vkn_test(cfg->name, VKN_FAIL, "%s", why);
      goto fail;
   }
   /* PPS 的覆盖反馈与按应用输入算出的改动一致（-params 组逐项核过，这里按每组的画面
    * 尺寸再核一次）。 */
   vkn_expect(&c, has_pps == expect.pps_changed, "hasStdPPSOverrides is %d, expected %d",
              (int)has_pps, (int)expect.pps_changed);

   /* 查询池：优先要三项反馈，设备少报的位不请求；OFFSET 与 BYTES 是规范要求的最低
    * 两项，缺任一项时这一组没法读片。 */
   run.feedback_flags =
      caps.enc.supportedEncodeFeedbackFlags &
      (VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR |
       VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR |
       VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_HAS_OVERRIDES_BIT_KHR);
   if ((run.feedback_flags &
        (VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR |
         VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR)) !=
       (VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR |
        VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR)) {
      vkn_test(cfg->name, VKN_SKIP, "the device does not support the offset and "
               "bytes-written feedback (0x%x)", (unsigned)run.feedback_flags);
      goto fail;
   }
   run.feedback_count = 0u;
   if ((run.feedback_flags & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR) != 0u)
      run.feedback_count++;
   if ((run.feedback_flags & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR) != 0u)
      run.feedback_count++;
   if ((run.feedback_flags & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_HAS_OVERRIDES_BIT_KHR) != 0u)
      run.feedback_count++;
   {
      uint32_t next = 0u;

      has_over =
         (run.feedback_flags & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_HAS_OVERRIDES_BIT_KHR) != 0u;
      slot_offset = next++;
      slot_bytes = next++;
      if (has_over)
         slot_over = next++;
      status_slot = next;
      per_query = next + 1u;
   }

   memset(&feedback, 0, sizeof(feedback));
   feedback.sType = VK_STRUCTURE_TYPE_QUERY_POOL_VIDEO_ENCODE_FEEDBACK_CREATE_INFO_KHR;
   feedback.encodeFeedbackFlags = run.feedback_flags;
   memset(&profile_list, 0, sizeof(profile_list));
   profile_list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   profile_list.profileCount = 1u;
   profile_list.pProfiles = &chain.profile;
   feedback.pNext = &profile_list;
   memset(&qinfo, 0, sizeof(qinfo));
   qinfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qinfo.pNext = &feedback;
   qinfo.queryType = VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR;
   qinfo.queryCount = cfg->frame_count;
   res = pfn_vkCreateQueryPool(e->device, &qinfo, NULL, &run.query);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateQueryPool returned %d", (int)res);
      goto fail;
   }

   /* 命令池。 */
   memset(&pinfo, 0, sizeof(pinfo));
   pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pinfo.queueFamilyIndex = e->graphics_family;
   res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &run.gfx_pool);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateCommandPool(graphics) returned %d", (int)res);
      goto fail;
   }
   memset(&pinfo, 0, sizeof(pinfo));
   pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pinfo.queueFamilyIndex = e->encode_family;
   res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &run.enc_pool);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateCommandPool(encode) returned %d", (int)res);
      goto fail;
   }

   /* 信号量（3D 上传 → 编码）。 */
   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &run.semaphore);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateSemaphore returned %d", (int)res);
      goto fail;
   }

   /* 暂存缓冲（一批帧）。 */
   why[0] = '\0';
   if (vkn_buffer_create(e, NULL, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         frame_bytes * VKN_BATCH, true, &run.staging, &run.staging_memory,
                         &run.staging_map, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "staging buffer: %s", why);
      goto fail;
   }

   /* 码流缓冲（每帧一份，主机可见）。 */
   run.bitstream_range =
      ((VkDeviceSize)3u * cfg->width * cfg->height + 65536u + 7u) & ~(VkDeviceSize)7u;
   for (b = 0u; b < VKN_BATCH; b++) {
      why[0] = '\0';
      if (vkn_buffer_create(e, &chain.profile, VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
                            run.bitstream_range, true, &run.bitstream[b],
                            &run.bitstream_memory[b], &run.bitstream_map[b], why,
                            sizeof(why)) != 0) {
         vkn_test(cfg->name, VKN_FAIL, "bitstream buffer %u: %s", (unsigned)b, why);
         goto fail;
      }
   }

   /* 输入图像（份数见 VKN_MAX_INPUTS 的说明）。 */
   run.input_count = vkn_input_count(cfg->frame_count);
   for (b = 0u; b < run.input_count; b++) {
      why[0] = '\0';
      if (vkn_image_create(e, &chain.profile, src_fmt.format,
                           src_fmt.imageCreateFlags,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           (VkExtent2D){cfg->width, cfg->height}, 1u, &run.input[b],
                           &run.input_memory[b], &run.input_view[b], why, sizeof(why)) != 0) {
         vkn_test(cfg->name, VKN_FAIL, "input image %u: %s", (unsigned)b, why);
         goto fail;
      }
   }

   /* DPB 图像：分层一份（maxDpbSlots 层）或每槽一份。 */
   if (!cfg->intra_only) {
      if (cfg->layered) {
         run.dpb_count = 1u;
         run.dpb_layers = 2u;
         why[0] = '\0';
         if (vkn_image_create(e, &chain.profile, dpb_fmt.format, dpb_fmt.imageCreateFlags,
                              VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                              (VkExtent2D){cfg->width, cfg->height}, 2u, &run.dpb[0],
                              &run.dpb_memory[0], &run.dpb_view[0], why, sizeof(why)) != 0) {
            vkn_test(cfg->name, VKN_FAIL, "layered DPB image: %s", why);
            goto fail;
         }
      } else {
         run.dpb_count = 2u;
         run.dpb_layers = 1u;
         for (b = 0u; b < 2u; b++) {
            why[0] = '\0';
            if (vkn_image_create(e, &chain.profile, dpb_fmt.format,
                                 dpb_fmt.imageCreateFlags,
                                 VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                                 (VkExtent2D){cfg->width, cfg->height}, 1u, &run.dpb[b],
                                 &run.dpb_memory[b], &run.dpb_view[b], why,
                                 sizeof(why)) != 0) {
               vkn_test(cfg->name, VKN_FAIL, "DPB image %u: %s", (unsigned)b, why);
               goto fail;
            }
         }
      }
   } else {
      run.dpb_count = 0u;
   }

   /* 输出文件：码流（参数集 + 每帧的片）与源画面。out_dir 为空时不写（-rc 不留
    * 码流文件）。 */
   if (write_files) {
      snprintf(path, sizeof(path), "%s\\%s.h264", out_dir, cfg->name);
      stream = fopen(path, "wb");
      if (stream == NULL) {
         vkn_test(cfg->name, VKN_FAIL, "cannot create %s", path);
         goto fail;
      }
      snprintf(path, sizeof(path), "%s\\%s.nv12", out_dir, cfg->name);
      source = fopen(path, "wb");
      if (source == NULL) {
         vkn_test(cfg->name, VKN_FAIL, "cannot create %s", path);
         goto fail;
      }
      if (fwrite(ps_data, 1u, ps_size, stream) != (size_t)ps_size) {
         vkn_test(cfg->name, VKN_FAIL, "could not write the parameter sets");
         goto fail;
      }
   }

   /* 分批：3D 上传 → 编码 → 等栅栏 → 取反馈、读片、拼码流、解析。 */
   for (frame = 0u; frame < cfg->frame_count; frame += VKN_BATCH) {
      VkCommandBuffer gfx_cmd;
      VkCommandBuffer enc_cmd;
      VkCommandBufferAllocateInfo cinfo;
      VkCommandBufferBeginInfo begin;
      VkSubmitInfo submit;
      VkFenceCreateInfo finfo;
      VkFence fence = VK_NULL_HANDLE;
      const bool first_batch = frame == 0u;
      const uint32_t input_base = vkn_input_base(frame, run.input_count);
      uint64_t results[VKN_BATCH * 4u];

      batch_frames = cfg->frame_count - frame;
      if (batch_frames > VKN_BATCH)
         batch_frames = VKN_BATCH;

      for (b = 0u; b < batch_frames; b++) {
         uint8_t *dst = (uint8_t *)run.staging_map + (size_t)b * frame_bytes;

         vkn_source_frame(dst, cfg->width, cfg->height, frame + b, rc_plan);
         if (write_files &&
             fwrite(dst, 1u, (size_t)frame_bytes, source) != (size_t)frame_bytes) {
            vkn_test(cfg->name, VKN_FAIL, "could not write the source frame %u",
                     (unsigned)(frame + b));
            goto fail;
         }
      }

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = run.gfx_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &gfx_cmd);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto fail;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(gfx_cmd, &begin);
      vkn_record_upload(gfx_cmd, &run.input[input_base], batch_frames, run.staging,
                        cfg->width, cfg->height, e->graphics_family, e->encode_family);
      pfn_vkEndCommandBuffer(gfx_cmd);

      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &gfx_cmd;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &run.semaphore;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &submit, VK_NULL_HANDLE);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkQueueSubmit(graphics) returned %d", (int)res);
         goto fail;
      }

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = run.enc_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &enc_cmd);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto fail;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(enc_cmd, &begin);
      vkn_record_prepare(enc_cmd, &run.input[input_base], batch_frames, run.dpb,
                         run.dpb_count, run.dpb_layers, first_batch, e->graphics_family,
                         e->encode_family, run.query, cfg->frame_count);
      for (b = 0u; b < batch_frames; b++) {
         if (!vkn_record_frame(enc_cmd, cfg, frame + b, &plans[frame + b], plans,
                               run.session, run.params, run.input_view[input_base + b],
                               run.dpb_view, run.bitstream[b], run.bitstream_range,
                               run.query, rc_plan, false, why, sizeof(why))) {
            pfn_vkEndCommandBuffer(enc_cmd);
            vkn_test(cfg->name, VKN_FAIL, "%s", why);
            goto fail;
         }
      }
      pfn_vkEndCommandBuffer(enc_cmd);

      memset(&finfo, 0, sizeof(finfo));
      finfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      res = pfn_vkCreateFence(e->device, &finfo, NULL, &fence);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkCreateFence returned %d", (int)res);
         goto fail;
      }
      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &enc_cmd;
      submit.waitSemaphoreCount = 1u;
      submit.pWaitSemaphores = &run.semaphore;
      {
         static const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

         submit.pWaitDstStageMask = &wait_stage;
      }
      res = pfn_vkQueueSubmit(e->enc_queue, 1u, &submit, fence);
      if (res == VK_SUCCESS)
         res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 2000000000ull);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "the encode batch %u did not complete (%d)",
                  (unsigned)(frame / VKN_BATCH), (int)res);
         pfn_vkDestroyFence(e->device, fence, NULL);
         goto fail;
      }
      pfn_vkDestroyFence(e->device, fence, NULL);

      if (!vkn_read_feedback(e, run.query, frame, batch_frames, per_query, status_slot,
                             results, VKN_COUNT_OF(results), why, sizeof(why))) {
         vkn_test(cfg->name, VKN_FAIL, "%s", why);
         goto fail;
      }

      for (b = 0u; b < batch_frames; b++) {
         const uint32_t index = frame + b;
         const uint32_t base = b * per_query;
         const uint64_t offset = results[base + slot_offset];
         const uint64_t bytes = results[base + slot_bytes];
         const uint64_t overrides = has_over ? results[base + slot_over] : 0u;
         const int32_t status = (int32_t)(uint32_t)results[base + status_slot];
         const bool ok = status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
                         offset == 0u && bytes != 0u && bytes <= run.bitstream_range;

         /* 覆盖位与状态、偏移、字节数分开判：期待由这一帧的参数集与录制时交出的片头
          * 算出（本驱动以外的设备到不了这里，组入口整组 SKIP）。不符只记一次检查失败，码流正常
          * 写文件、核片头——这一项不影响码流本身能否解码。 */
         if (ok && has_over) {
            StdVideoEncodeH264SliceHeader hdr;
            char over_why[256];
            uint32_t want;

            vkn_h264_slice_header(&plans[index], false, &hdr);
            want = vkn_h264_override_expected(&expect, &hdr, over_why, sizeof(over_why));
            if (overrides != (uint64_t)want) {
               vkn_info("frame %u: overrides %llu, expected %u (%s)", (unsigned)index,
                        (unsigned long long)overrides, (unsigned)want, over_why);
               vkn_expect(&c, false, "frame %u: BITSTREAM_HAS_OVERRIDES is %llu, expected "
                          "%u", (unsigned)index, (unsigned long long)overrides,
                          (unsigned)want);
            }
         }
         if (!ok) {
            vkn_info("frame %u: status %d offset %llu bytes %llu overrides %llu",
                     (unsigned)index, (int)status, (unsigned long long)offset,
                     (unsigned long long)bytes, (unsigned long long)overrides);
            vkn_expect(&c, false, "frame %u: feedback is not COMPLETE at offset 0 with "
                       "non-zero slice bytes", (unsigned)index);
            continue;
         }

         if (out_frame_bytes != NULL)
            out_frame_bytes[index] = bytes;
         if (write_files) {
            const uint8_t *slice = (const uint8_t *)run.bitstream_map[b] + offset;
            const size_t written = fwrite(slice, 1u, (size_t)bytes, stream);

            if (written != (size_t)bytes) {
               vkn_expect(&c, false, "could not write the slice of frame %u",
                          (unsigned)index);
               continue;
            }
         }
         total_bytes += bytes;
         {
            const uint8_t *slice = (const uint8_t *)run.bitstream_map[b] + offset;
            const uint32_t slice_bytes = (uint32_t)bytes;
            uint32_t cursor = 0u;
            const uint8_t *nal = NULL;
            uint32_t nal_len = 0u;
            uint32_t nal_type = 0u;
            const uint8_t *extra = NULL;
            uint32_t extra_len = 0u;
            uint32_t extra_type = 0u;
            VknSliceInfo info;

            /* 硬件把四字节起始码（00 00 00 01）写在片 NAL 之前（0x0300 的 bs_scp
             * 恒为 1），所以缓冲的第四字节之后才是 NAL 头；直接读 slice[0] 会把起始码
             * 的 0x00 当成 NAL 头（type 0），去掉防竞争字节也会从这里起步错位。 */
            if (!vkn_next_nal(slice, slice_bytes, &cursor, &nal, &nal_len, &nal_type)) {
               vkn_expect(&c, false, "frame %u: the slice buffer carries no start code",
                          (unsigned)index);
               continue;
            }
            /* 一帧一片：起始码之后不该再有第二个 NAL。 */
            if (vkn_next_nal(slice, slice_bytes, &cursor, &extra, &extra_len, &extra_type)) {
               vkn_expect(&c, false, "frame %u: the slice buffer carries a second NAL "
                          "(type %u, %u bytes)", (unsigned)index, (unsigned)extra_type,
                          (unsigned)extra_len);
               continue;
            }
            rbsp_size = vkn_nal_unescape(nal, nal_len, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 1u);
            if (rbsp_size == 0u ||
                !vkn_parse_slice(rbsp, rbsp_size, nal[0], &sps_info, &pps_info, &info)) {
               vkn_expect(&c, false, "frame %u: the slice NAL could not be parsed",
                          (unsigned)index);
               continue;
            }
            vkn_expect(&c, nal_type == (plans[index].idr ? 5u : 1u),
                       "frame %u: NAL type is %u, expected %u", (unsigned)index,
                       (unsigned)nal_type, plans[index].idr ? 5u : 1u);
            if (plans[index].idr) {
               vkn_expect(&c, info.slice_type == 2u || info.slice_type == 7u,
                          "frame %u: slice_type is %u, expected an I slice",
                          (unsigned)index, (unsigned)info.slice_type);
            } else {
               vkn_expect(&c, info.slice_type == 0u || info.slice_type == 5u,
                          "frame %u: slice_type is %u, expected a P slice",
                          (unsigned)index, (unsigned)info.slice_type);
            }
            vkn_expect(&c, info.frame_num == plans[index].frame_num,
                       "frame %u: frame_num is %u, expected %u", (unsigned)index,
                       (unsigned)info.frame_num, (unsigned)plans[index].frame_num);
            {
               const uint32_t mask =
                  (1u << (sps_info.log2_max_pic_order_cnt_lsb_minus4 + 4u)) - 1u;

               /* POC 类型 0 的片头才有 pic_order_cnt_lsb；类型 2 的片头（驱动照应用
                * 的 SPS 保留类型 2）没有这一项，不判。 */
               if (sps_info.pic_order_cnt_type == 0u) {
                  vkn_expect(&c, info.pic_order_cnt_lsb == (plans[index].poc & mask),
                             "frame %u: pic_order_cnt_lsb is %u, expected %u",
                             (unsigned)index, (unsigned)info.pic_order_cnt_lsb,
                             (unsigned)(plans[index].poc & mask));
               }
            }
            /* 片头读到 slice_qp_delta：片头与参数集的 POC 类型不一致等错位会让这两项
             * 读成越界值（SliceQPY 不在 0～51，cabac_init_idc 大于 2）。 */
            vkn_expect(&c, vkn_slice_qp(&pps_info, &info) >= 0 &&
                          vkn_slice_qp(&pps_info, &info) <= 51,
                       "frame %u: SliceQPY is %d (pic_init_qp_minus26 %d, slice_qp_delta "
                       "%d), expected 0..51", (unsigned)index,
                       (int)vkn_slice_qp(&pps_info, &info), (int)pps_info.pic_init_qp_minus26,
                       (int)info.slice_qp_delta);
            vkn_expect(&c, info.cabac_init_idc <= 2u,
                       "frame %u: cabac_init_idc is %u, expected 0..2", (unsigned)index,
                       (unsigned)info.cabac_init_idc);
            if (plans[index].idr) {
               vkn_expect(&c, info.idr_pic_id == plans[index].idr_id,
                          "frame %u: idr_pic_id is %u, expected %u", (unsigned)index,
                          (unsigned)info.idr_pic_id, (unsigned)plans[index].idr_id);
            }
         }
         checked++;
      }
   }

   vkn_info("%s: %u frame(s) checked, %llu source bytes per frame, parameter sets %u "
            "bytes, layered %d nonref %d intra-only %d", cfg->name, (unsigned)checked,
            (unsigned long long)frame_bytes, (unsigned)ps_size, (int)cfg->layered,
            (int)cfg->nonref, (int)cfg->intra_only);
   vkn_test(cfg->name, (c.fails == 0u && checked == cfg->frame_count) ? VKN_PASS : VKN_FAIL,
            "frames=%u checks failed=%u slice bytes=%llu", (unsigned)checked,
            c.fails, (unsigned long long)total_bytes);

fail:
   if (stream != NULL)
      fclose(stream);
   if (source != NULL)
      fclose(source);
   free(ps_data);
   for (b = 0u; b < run.input_count; b++) {
      vkn_image_destroy(e, &run.input[b], &run.input_memory[b], &run.input_view[b]);
   }
   for (b = 0u; b < VKN_BATCH; b++) {
      vkn_buffer_destroy(e, &run.bitstream[b], &run.bitstream_memory[b],
                         &run.bitstream_map[b]);
   }
   for (b = 0u; b < 2u; b++)
      vkn_image_destroy(e, &run.dpb[b], &run.dpb_memory[b], &run.dpb_view[b]);
   vkn_buffer_destroy(e, &run.staging, &run.staging_memory, &run.staging_map);
   if (run.semaphore != VK_NULL_HANDLE)
      pfn_vkDestroySemaphore(e->device, run.semaphore, NULL);
   /* 设备级清理在销毁会话与参数对象之前做，否则命令池先拆会让在途对象失效；
    * 本探针每批都等过栅栏，这里按次序拆即可。 */
   if (run.gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run.gfx_pool, NULL);
   if (run.enc_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run.enc_pool, NULL);
   if (run.query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, run.query, NULL);
   if (run.params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, run.params, NULL);
   if (run.session != VK_NULL_HANDLE) {
      VknSession s;

      memset(&s, 0, sizeof(s));
      s.session = run.session;
      s.memory_count = run.session_memory_count;
      memcpy(s.memory, run.session_memory, sizeof(s.memory));
      vkn_session_destroy(e, &s);
   }
   return 0;
}

/* 设备侧没法建会话时的组级原因。要分清"外卡"、"本驱动但设备没建起来"（这是驱动
 * 缺陷，主程序另写一行 TEST device FAIL）与"设备建起来了但没有 H.264 编码族"，
 * 不能让板上把缺陷读成"不适用"。可以运行时回 NULL。 */
static const char *
vkn_h264_group_skip(const VknEnv *e)
{
   if (!e->device_created) {
      return e->foreign
                ? "the device is not this driver and its Vulkan device could not be created"
                : "the Vulkan device could not be created (see the device line)";
   }
   if (!e->has_enc_h264) {
      return e->foreign
                ? "the device is not this driver and reports no Vulkan H.264 encode "
                  "queue family"
                : "this driver reports no Vulkan H.264 encode queue family";
   }
   return NULL;
}

static void
vkn_test_h264(VknEnv *e, const char *out_dir)
{
   uint32_t i;
   const char *skip = vkn_h264_group_skip(e);

   if (skip != NULL) {
      for (i = 0u; i < VKN_COUNT_OF(k_h264_configs); i++)
         vkn_test(k_h264_configs[i].name, VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      for (i = 0u; i < VKN_COUNT_OF(k_h264_configs); i++)
         vkn_test(k_h264_configs[i].name, VKN_SKIP,
                  "the device is not this driver; the H.264 encode checks compare "
                  "against this driver's expectations");
      return;
   }
   if (out_dir == NULL) {
      for (i = 0u; i < VKN_COUNT_OF(k_h264_configs); i++)
         vkn_test(k_h264_configs[i].name, VKN_SKIP, "no -out directory was given");
      return;
   }
   for (i = 0u; i < VKN_COUNT_OF(k_h264_configs); i++)
      vkn_h264_run(e, out_dir, &k_h264_configs[i], NULL, NULL);
}

/* --------------------------------------------------------------- */
/* 10b. 反馈查询的布局与三个新组共用的资源                          */
/* --------------------------------------------------------------- */

/* 查询池每一项的报告次序按 encodeFeedbackFlags 的位序：偏移、字节数、覆盖位，状态读
 * 时（WITH_STATUS）总在最后。OFFSET 与 BYTES 是规范要求的最低两项，设备缺任一项时
 * 这一组没法读片，交给调用方记 SKIP。 */
typedef struct {
   VkVideoEncodeFeedbackFlagsKHR flags;
   uint32_t per_query;
   uint32_t slot_offset;
   uint32_t slot_bytes;
   uint32_t slot_over;
   uint32_t slot_status;
   bool has_over;
} VknFeedbackLayout;

static bool
vkn_feedback_layout(const VkVideoEncodeCapabilitiesKHR *enc, VknFeedbackLayout *out,
                    char *why, size_t cap)
{
   const VkVideoEncodeFeedbackFlagsKHR need =
      VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BUFFER_OFFSET_BIT_KHR |
      VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_BYTES_WRITTEN_BIT_KHR;

   memset(out, 0, sizeof(out[0]));
   out->flags = enc->supportedEncodeFeedbackFlags &
                (need | VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_HAS_OVERRIDES_BIT_KHR);
   if ((out->flags & need) != need) {
      snprintf(why, cap, "the device does not support the offset and bytes-written "
               "feedback (0x%x)", (unsigned)out->flags);
      return false;
   }
   out->has_over =
      (out->flags & VK_VIDEO_ENCODE_FEEDBACK_BITSTREAM_HAS_OVERRIDES_BIT_KHR) != 0u;
   out->slot_offset = 0u;
   out->slot_bytes = 1u;
   out->slot_over = out->has_over ? 2u : 0u;
   out->per_query = out->has_over ? 4u : 3u;
   out->slot_status = out->per_query - 1u;
   return true;
}

/* 建一个带编码 profile 的查询池（反馈三项按 layout 的位）。 */
static int
vkn_feedback_pool_create(VknEnv *e, const VkVideoProfileInfoKHR *profile,
                         const VknFeedbackLayout *layout, uint32_t count,
                         VkQueryPool *pool, char *why, size_t cap)
{
   VkQueryPoolVideoEncodeFeedbackCreateInfoKHR feedback;
   VkVideoProfileListInfoKHR list;
   VkQueryPoolCreateInfo qinfo;
   VkResult res;

   memset(&feedback, 0, sizeof(feedback));
   feedback.sType = VK_STRUCTURE_TYPE_QUERY_POOL_VIDEO_ENCODE_FEEDBACK_CREATE_INFO_KHR;
   feedback.encodeFeedbackFlags = layout->flags;
   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   feedback.pNext = &list;
   memset(&qinfo, 0, sizeof(qinfo));
   qinfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qinfo.pNext = &feedback;
   qinfo.queryType = VK_QUERY_TYPE_VIDEO_ENCODE_FEEDBACK_KHR;
   qinfo.queryCount = count;
   res = pfn_vkCreateQueryPool(e->device, &qinfo, NULL, pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateQueryPool returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* --------------------------------------------------------------- */
/* 10c. -hevc                                                       */
/* --------------------------------------------------------------- */

typedef struct {
   const char *name;
   uint32_t width;
   uint32_t height;
   uint32_t frame_count;
   uint32_t idr_period;
   bool layered;
   bool nonref;
   bool intra_only;
   /* 非 NULL 时用这份固定计划（参考脚本的 C/F 组），不按 frame_count/idr_period 生成；
    * 这种运行只核参考结论，不写码流文件。 */
   const VknFramePlan *plans;
   /* 固定计划里有一帧预期被参考核对拒绝（查询回 ERROR）：expect_error 为 true 时
    * error_frame 那一帧要求 ERROR，其余帧仍要求 COMPLETE。 */
   bool expect_error;
   uint32_t error_frame;
} VknH265Config;

/* 参考脚本 H.265 一列的 C、F 两组：固定计划（setup 槽、POC 与参考帧逐帧给出），
 * 用来在板上触发"解码端 DPB 的两项"这条行为，而 -hevc 的六组只发逐帧
 * 全 COMPLETE 的线性参考序列，触发不到两项。（H.265 没有 frame_num 与 idr_pic_id，
 * 这两栏留 0。）C 组三帧：帧 1 之后 DPB 是 (0,0)/(1,2)，帧 2 的参考 (0,0) 仍在两项
 * 里，全过；F 组四帧：帧 2 之后 DPB 是 (0,0)/(1,2)，帧 3 引 (1,1)：槽 1 在 DPB 表里
 * （记的是 POC 2），槽号对、POC 不同，拒绝落在 referencePicOrderCnt 这一项（不是
 * referenceSlotIndex），第 4 帧被拒。
 *
 * 与脚本的一处偏离：脚本 C 组第 3 帧与 F 组第 3 帧的 setup 槽取 0，正好是它们参考的
 * 那一层。VUID-vkCmdEncodeVideoKHR-dpbFrameUseCount-08221 要求每个 DPB 槽的引用次数
 * 不超过 1，setup 槽与参考槽落在同一层会记成 2（读参考与写重建也不能落同一层，见
 * vkn_build_plans 的注释），所以这两帧的 setup 槽改取 1。参考槽与 POC 照脚本不变，
 * 帧 2 仍引用 (0,0)，F 组第 4 帧仍拒（拒绝字段是 referencePicOrderCnt），结论不变。 */
static const VknFramePlan k_h265_ref_c_plans[3] = {
   /*        idr   is_ref frame_num poc idr_id slot ref_index */
   { true,  true,  0u, 0u, 0u, 0,  -1 },
   { false, true,  0u, 2u, 0u, 1,  0 },
   { false, true,  0u, 4u, 0u, 1,  0 },
};

static const VknFramePlan k_h265_ref_f_plans[4] = {
   { true,  true,  0u, 0u, 0u, 0,  -1 },
   { false, true,  0u, 1u, 0u, 1,  0 },
   { false, true,  0u, 2u, 0u, 1,  0 },
   { false, true,  0u, 3u, 0u, 0,  1 },
};

/* 与 -h264 相同的五组，另加 1366×768 的尺寸覆盖一组（参考脚本：应用 1366×768
 * 的 SPS 覆盖为 pic 1368×768、conf_win_right_offset 1）；最后两组是上面固定计划的
 * 参考核对运行（C、F），只核查询状态、不写码流文件。 */
static const VknH265Config k_h265_configs[] = {
   {"hevc-640x480-layered", 640u, 480u, 60u, 30u, true, false, false, NULL, false, 0u},
   {"hevc-1920x1080-layered", 1920u, 1080u, 60u, 30u, true, false, false, NULL, false,
    0u},
   {"hevc-640x480-nonref", 640u, 480u, 60u, 30u, true, true, false, NULL, false, 0u},
   {"hevc-640x480-intra", 640u, 480u, 60u, 1u, false, false, true, NULL, false, 0u},
   {"hevc-640x480-separate", 640u, 480u, 60u, 30u, false, false, false, NULL, false, 0u},
   {"hevc-1366x768-size", 1366u, 768u, 60u, 30u, true, false, false, NULL, false, 0u},
   {"hevc-ref-c", 640u, 480u, 3u, 0u, true, false, false, k_h265_ref_c_plans, false, 0u},
   {"hevc-ref-f", 640u, 480u, 4u, 0u, true, false, false, k_h265_ref_f_plans, true, 3u},
};

/* 一帧 H.265 的图像信息与片段头：vkn_record_frame_h265 交给 vkCmdEncodeVideoKHR 的
 * 就是这两份，覆盖位的期待（vkn_h265_override_expected）也从这两份算。图像信息的
 * pRefLists 与 pShortTermRefPicSet 留 NULL，由录制函数按参考计划接上。 */
static void
vkn_h265_frame_headers(const VknFramePlan *plan, StdVideoEncodeH265PictureInfo *picture,
                       StdVideoEncodeH265SliceSegmentHeader *slice)
{
   memset(picture, 0, sizeof(picture[0]));
   picture->flags.is_reference = plan->is_ref ? 1u : 0u;
   picture->flags.IrapPicFlag = plan->idr ? 1u : 0u;
   picture->flags.short_term_ref_pic_set_sps_flag = 0u;
   picture->pic_type = plan->idr ? STD_VIDEO_H265_PICTURE_TYPE_IDR
                                 : STD_VIDEO_H265_PICTURE_TYPE_P;
   picture->sps_video_parameter_set_id = 0u;
   picture->pps_seq_parameter_set_id = 0u;
   picture->pps_pic_parameter_set_id = 0u;
   picture->PicOrderCntVal = (int32_t)plan->poc;
   picture->TemporalId = 0u;

   memset(slice, 0, sizeof(slice[0]));
   slice->flags.first_slice_segment_in_pic_flag = 1u;
   /* 应用的 SPS 开着 SAO（覆盖表透传），片头按 SPS 写两个 SAO 标志。 */
   slice->flags.slice_sao_luma_flag = 1u;
   slice->flags.slice_sao_chroma_flag = 1u;
   slice->flags.num_ref_idx_active_override_flag = 0u;
   slice->flags.slice_deblocking_filter_disabled_flag = 0u;
   slice->flags.slice_loop_filter_across_slices_enabled_flag = 0u;
   slice->slice_type = plan->idr ? STD_VIDEO_H265_SLICE_TYPE_I
                                 : STD_VIDEO_H265_SLICE_TYPE_P;
   slice->slice_segment_address = 0u;
   slice->MaxNumMergeCand = 5u;
   /* 覆盖之后的 init_qp_minus26 为 0：CQP 26 的片按 26 写。 */
   slice->slice_qp_delta = 0;
}

/* 一帧 H.265 的 BITSTREAM_HAS_OVERRIDES 期待：这一帧用到的 VPS、SPS 或 PPS 被驱动
 * 改过（expect 由覆盖表的拷贝 vkn_h265_expected 算出），或片头与图像信息里有一项与
 * 硬件写的取值不同，就期待 1，否则期待 0。比较的项与硬件写的取值照驱动模块文档的
 * "反馈"一节：片段头的 num_ref_idx_active_override_flag 写 0、collocated_from_l0_flag
 * 写 1、MaxNumMergeCand 写 2；图像信息的 slice_temporal_mvp_enabled_flag 写 0、
 * short_term_ref_pic_set_sps_flag 写 0。与驱动一样不按片类型区分：I 片的片头里没有
 * collocated_from_l0_flag 一类的帧间字段，应用结构里的取值与硬件不同时同样计入（驱动的
 * panvk_video_enc_cmd_override_bits_h265 也这样算）。why 写期待的来由。 */
static uint32_t
vkn_h265_override_expected(const VknH265Expect *expect,
                           const StdVideoEncodeH265PictureInfo *picture,
                           const StdVideoEncodeH265SliceSegmentHeader *slice, char *why,
                           size_t why_cap)
{
   why[0] = '\0';
   if (expect->vps_changed)
      vkn_why_add(why, why_cap, "the VPS is overridden");
   if (expect->sps_changed)
      vkn_why_add(why, why_cap, "the SPS is overridden");
   if (expect->pps_changed)
      vkn_why_add(why, why_cap, "the PPS is overridden");
   if (slice->flags.num_ref_idx_active_override_flag != 0u)
      vkn_why_add(why, why_cap, "num_ref_idx_active_override_flag is %u, the hardware "
                  "writes 0", (unsigned)slice->flags.num_ref_idx_active_override_flag);
   if (slice->flags.collocated_from_l0_flag != 1u)
      vkn_why_add(why, why_cap, "collocated_from_l0_flag is %u, the hardware writes 1",
                  (unsigned)slice->flags.collocated_from_l0_flag);
   if (slice->MaxNumMergeCand != 2u)
      vkn_why_add(why, why_cap, "MaxNumMergeCand is %u, the hardware writes 2",
                  (unsigned)slice->MaxNumMergeCand);
   if (picture->flags.slice_temporal_mvp_enabled_flag != 0u)
      vkn_why_add(why, why_cap, "slice_temporal_mvp_enabled_flag is %u, the hardware "
                  "writes 0", (unsigned)picture->flags.slice_temporal_mvp_enabled_flag);
   if (picture->flags.short_term_ref_pic_set_sps_flag != 0u)
      vkn_why_add(why, why_cap, "short_term_ref_pic_set_sps_flag is %u, the hardware "
                  "writes 0", (unsigned)picture->flags.short_term_ref_pic_set_sps_flag);
   if (why[0] != '\0')
      return 1u;
   snprintf(why, why_cap, "no parameter set is overridden and the compared slice header "
            "fields equal the hardware values");
   return 0u;
}

/* -selftest 的覆盖位期待一段：输入是 -h264、-hevc 各组实际用的参数集（FFmpeg 写法）
 * 与录制函数交出的片头，再逐项改一处看期待随之变化。H.264 一组的开发板实测：FFmpeg
 * 写法的参数集与探针的 IDR、P 片头，每帧取回 overrides 0；H.265 一组开发板实测每帧
 * 取回 1（SPS 有被改的项）。 */
static void
vkn_selfcheck_overrides(void)
{
   VknFramePlan plans[2];
   VknChecks c;
   char why[256];
   uint32_t i;

   vkn_build_plans(2u, 30u, false, false, 2u, plans);

   {
      VknH264Units units;
      VknH264Expect expect;
      StdVideoEncodeH264SliceHeader slice;

      memset(&c, 0, sizeof(c));
      vkn_h264_units_ffmpeg(&units, 640u, 480u, false, 0u);
      vkn_h264_expected(&units.sps, &units.pps, &expect);
      vkn_expect(&c, !expect.sps_changed && !expect.pps_changed,
                 "the FFmpeg H.264 parameter sets expect SPS/PPS changed %d/%d, expected "
                 "0/0", (int)expect.sps_changed, (int)expect.pps_changed);
      for (i = 0u; i < 2u; i++) {
         vkn_h264_slice_header(&plans[i], false, &slice);
         vkn_expect(&c, vkn_h264_override_expected(&expect, &slice, why, sizeof(why)) == 0u,
                    "the H.264 %s frame with the FFmpeg parameter sets expects overrides "
                    "1 (%s), expected 0", plans[i].idr ? "IDR" : "P", why);
      }

      vkn_h264_slice_header(&plans[1], false, &slice);
      slice.cabac_init_idc = 1u;
      vkn_expect(&c, vkn_h264_override_expected(&expect, &slice, why, sizeof(why)) == 1u &&
                    strstr(why, "cabac_init_idc is 1") != NULL,
                 "cabac_init_idc 1 does not expect overrides 1 with that reason (%s)", why);

      vkn_h264_slice_header(&plans[1], false, &slice);
      slice.flags.num_ref_idx_active_override_flag = 1u;
      vkn_expect(&c, vkn_h264_override_expected(&expect, &slice, why, sizeof(why)) == 1u &&
                    strstr(why, "num_ref_idx_active_override_flag is 1") != NULL,
                 "num_ref_idx_active_override_flag 1 does not expect overrides 1 with that "
                 "reason (%s)", why);

      /* 应用给 POC 类型 1：覆盖表把它覆盖为类型 0，SPS 的"改过"位为真。 */
      units.sps.pic_order_cnt_type = STD_VIDEO_H264_POC_TYPE_1;
      vkn_h264_expected(&units.sps, &units.pps, &expect);
      vkn_h264_slice_header(&plans[0], false, &slice);
      vkn_expect(&c, expect.sps_changed &&
                    vkn_h264_override_expected(&expect, &slice, why, sizeof(why)) == 1u &&
                    strstr(why, "the SPS is overridden") != NULL,
                 "an overridden SPS (POC type 1) does not expect overrides 1 with that "
                 "reason (SPS changed %d, %s)", (int)expect.sps_changed, why);
      vkn_test_fails("selfcheck-h264-overrides", &c);
   }

   {
      VknH265Units units;
      VknH265Expect expect;
      StdVideoEncodeH265PictureInfo picture;
      StdVideoEncodeH265SliceSegmentHeader slice;

      memset(&c, 0, sizeof(c));
      vkn_h265_units_ffmpeg(&units, 640u, 480u, 0u);
      vkn_h265_expected(&units, &expect);
      vkn_expect(&c, expect.sps_changed,
                 "the FFmpeg H.265 SPS is expected unchanged; the -hevc groups rely on an "
                 "overridden SPS");
      for (i = 0u; i < 2u; i++) {
         vkn_h265_frame_headers(&plans[i], &picture, &slice);
         vkn_expect(&c, vkn_h265_override_expected(&expect, &picture, &slice, why,
                                                   sizeof(why)) == 1u &&
                       strstr(why, "the SPS is overridden") != NULL,
                    "the H.265 %s frame with the FFmpeg parameter sets does not expect "
                    "overrides 1 from the SPS (%s)", plans[i].idr ? "IDR" : "P", why);
      }

      /* 参数集都未改，片头取硬件写的取值：期待 0。 */
      memset(&expect, 0, sizeof(expect));
      vkn_h265_frame_headers(&plans[1], &picture, &slice);
      slice.flags.collocated_from_l0_flag = 1u;
      slice.MaxNumMergeCand = 2u;
      vkn_expect(&c, vkn_h265_override_expected(&expect, &picture, &slice, why,
                                                sizeof(why)) == 0u,
                 "unchanged parameter sets with the hardware slice values expect overrides "
                 "1 (%s), expected 0", why);

      slice.MaxNumMergeCand = 5u;
      vkn_expect(&c, vkn_h265_override_expected(&expect, &picture, &slice, why,
                                                sizeof(why)) == 1u &&
                    strstr(why, "MaxNumMergeCand is 5") != NULL,
                 "MaxNumMergeCand 5 does not expect overrides 1 with that reason (%s)", why);
      vkn_test_fails("selfcheck-h265-overrides", &c);
   }
}

/* 一帧的 H.265 编码记录。与 H.264 的同一形状，另加三处：picture info 的
 * pic_type/IrapPicFlag/Poc、P 帧的短期参考集与参考列表（RefPoc 由参考槽的
 * StdVideoEncodeH265ReferenceInfo 给）、片段头。 */
static void
vkn_record_frame_h265(VkCommandBuffer cmd, const VknH265Config *cfg, uint32_t frame,
                      const VknFramePlan *plan, const VknFramePlan *plans,
                      VkVideoSessionKHR session, VkVideoSessionParametersKHR params,
                      VkImageView input_view, VkImageView *dpb_views,
                      VkBuffer dst_buffer, VkDeviceSize dst_range, VkQueryPool query,
                      const VknRcPlan *rc_plan)
{
   VkVideoBeginCodingInfoKHR begin;
   VkVideoCodingControlInfoKHR control;
   VkVideoEndCodingInfoKHR end;
   VkVideoEncodeInfoKHR encode;
   VkVideoPictureResourceInfoKHR input_res;
   VkVideoPictureResourceInfoKHR setup_res;
   VkVideoPictureResourceInfoKHR ref_res;
   VkVideoReferenceSlotInfoKHR setup_slot;
   VkVideoReferenceSlotInfoKHR ref_slot;
   VkVideoReferenceSlotInfoKHR begin_slots[2];
   VkVideoReferenceSlotInfoKHR encode_ref[1];
   VkVideoEncodeH265PictureInfoKHR picture_info;
   VkVideoEncodeH265NaluSliceSegmentInfoKHR slice_entry;
   VkVideoEncodeH265DpbSlotInfoKHR dpb_info[2];
   StdVideoEncodeH265PictureInfo picture;
   StdVideoEncodeH265SliceSegmentHeader slice;
   StdVideoEncodeH265ReferenceListsInfo ref_lists;
   StdVideoH265ShortTermRefPicSet rps;
   StdVideoEncodeH265ReferenceInfo setup_ref;
   StdVideoEncodeH265ReferenceInfo ref_ref;
   VknRcInfo rc_begin; /* 生存到 vkCmdBeginVideoCodingKHR 调用之后（pNext 指向它） */
   /* 有 DPB 槽的会话每帧都给 setup 槽，不作参考的帧也给（VUID-vkCmdEncodeVideoKHR-
    * pEncodeInfo-08377）：is_reference 为 0 时这个槽不被激活，槽里的内容在编码之后
    * 未定义（encode.adoc 的 encode-ref-pic-setup 一节）。与 H.264 一组的写法相同。 */
   const bool has_setup = !cfg->intra_only;
   uint32_t begin_count = 0u;

   vkn_h265_frame_headers(plan, &picture, &slice);

   memset(&slice_entry, 0, sizeof(slice_entry));
   slice_entry.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_NALU_SLICE_SEGMENT_INFO_KHR;
   slice_entry.constantQp = 26;
   slice_entry.pStdSliceSegmentHeader = &slice;

   memset(&picture_info, 0, sizeof(picture_info));
   picture_info.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_PICTURE_INFO_KHR;
   picture_info.pStdPictureInfo = &picture;
   picture_info.naluSliceSegmentEntryCount = 1u;
   picture_info.pNaluSliceSegmentEntries = &slice_entry;

   memset(&rps, 0, sizeof(rps));
   memset(&ref_lists, 0, sizeof(ref_lists));
   if (!plan->idr) {
      const VknFramePlan *ref = &plans[plan->ref_index < 0 ? 0 : plan->ref_index];
      uint32_t i;

      /* 一项短期参考：RefPoc 小于本帧的 POC，差减一写进 delta_poc_s0_minus1。 */
      rps.num_negative_pics = 1u;
      rps.delta_poc_s0_minus1[0] = (uint16_t)(plan->poc - ref->poc - 1u);
      rps.used_by_curr_pic_s0_flag = 1u;
      /* 唯一的 L0 项就是会话状态里的那个参考槽。 */
      ref_lists.num_ref_idx_l0_active_minus1 = 0u;
      ref_lists.num_ref_idx_l1_active_minus1 = 0u;
      for (i = 0u; i < STD_VIDEO_H265_MAX_NUM_LIST_REF; i++) {
         ref_lists.RefPicList0[i] = (uint8_t)-1;
         ref_lists.RefPicList1[i] = (uint8_t)-1;
      }
      ref_lists.RefPicList0[0] = (uint8_t)ref->slot;
      picture.pRefLists = &ref_lists;
   }
   /* 短期参考集对 IDR 也给一份（Android/FFmpeg 的填法：flag 为 0 时总有指针，IDR 的
    * num_negative/positive 为 0）；驱动只读 pRefLists，不读它。 */
   picture.pShortTermRefPicSet = &rps;

   memset(&input_res, 0, sizeof(input_res));
   input_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   input_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
   input_res.imageViewBinding = input_view;

   memset(&setup_res, 0, sizeof(setup_res));
   setup_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   setup_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
   if (!cfg->intra_only) {
      setup_res.imageViewBinding =
         cfg->layered ? dpb_views[0] : (plan->slot >= 0 ? dpb_views[plan->slot] : dpb_views[0]);
      setup_res.baseArrayLayer = cfg->layered ? (uint32_t)plan->slot : 0u;
   }

   memset(&setup_ref, 0, sizeof(setup_ref));
   setup_ref.pic_type = picture.pic_type;
   setup_ref.PicOrderCntVal = picture.PicOrderCntVal;

   memset(&dpb_info[0], 0, sizeof(dpb_info[0]));
   dpb_info[0].sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_DPB_SLOT_INFO_KHR;
   dpb_info[0].pStdReferenceInfo = &setup_ref;

   memset(&setup_slot, 0, sizeof(setup_slot));
   setup_slot.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup_slot.pNext = &dpb_info[0];
   setup_slot.slotIndex = plan->slot;
   setup_slot.pPictureResource = &setup_res;

   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR;
   begin.videoSession = session;
   begin.videoSessionParameters = params;

   if (!plan->idr && plan->ref_index >= 0) {
      const VknFramePlan *ref = &plans[plan->ref_index];

      memset(&ref_res, 0, sizeof(ref_res));
      ref_res.sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
      ref_res.codedExtent = (VkExtent2D){cfg->width, cfg->height};
      ref_res.imageViewBinding =
         cfg->layered ? dpb_views[0] : (ref->slot >= 0 ? dpb_views[ref->slot] : dpb_views[0]);
      ref_res.baseArrayLayer = cfg->layered ? (uint32_t)ref->slot : 0u;

      memset(&ref_ref, 0, sizeof(ref_ref));
      ref_ref.pic_type = ref->idr ? STD_VIDEO_H265_PICTURE_TYPE_IDR
                                 : STD_VIDEO_H265_PICTURE_TYPE_P;
      ref_ref.PicOrderCntVal = (int32_t)ref->poc;

      memset(&dpb_info[1], 0, sizeof(dpb_info[1]));
      dpb_info[1].sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_H265_DPB_SLOT_INFO_KHR;
      dpb_info[1].pStdReferenceInfo = &ref_ref;

      memset(&ref_slot, 0, sizeof(ref_slot));
      ref_slot.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      ref_slot.pNext = &dpb_info[1];
      ref_slot.slotIndex = ref->slot;
      ref_slot.pPictureResource = &ref_res;

      begin_slots[begin_count++] = ref_slot;
   }
   if (has_setup) {
      VkVideoReferenceSlotInfoKHR setup_copy = setup_slot;

      setup_copy.slotIndex = -1;
      begin_slots[begin_count++] = setup_copy;
   }
   begin.referenceSlotCount = begin_count;
   begin.pReferenceSlots = begin_count != 0u ? begin_slots : NULL;

   memset(&control, 0, sizeof(control));
   control.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
   control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;

   memset(&encode, 0, sizeof(encode));
   encode.sType = VK_STRUCTURE_TYPE_VIDEO_ENCODE_INFO_KHR;
   encode.pNext = &picture_info;
   encode.srcPictureResource = input_res;
   encode.pSetupReferenceSlot = has_setup ? &setup_slot : NULL;
   if (!plan->idr && plan->ref_index >= 0) {
      encode_ref[0] = ref_slot;
      encode.referenceSlotCount = 1u;
      encode.pReferenceSlots = encode_ref;
   }
   encode.dstBuffer = dst_buffer;
   encode.dstBufferOffset = 0u;
   encode.dstBufferRange = dst_range;
   encode.precedingExternallyEncodedBytes = 0u;

   memset(&end, 0, sizeof(end));
   end.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR;

   if (rc_plan != NULL && rc_plan->enabled) {
      const VknRcSpec *spec = vkn_rc_begin_spec(rc_plan, frame);

      begin.pNext = spec != NULL ? vkn_rc_info_fill(&rc_begin, spec, true) : NULL;
   }

   pfn_vkCmdBeginVideoCodingKHR(cmd, &begin);
   if (frame == 0u)
      pfn_vkCmdControlVideoCodingKHR(cmd, &control);
   if (rc_plan != NULL && rc_plan->enabled) {
      const VknRcSpec *spec = NULL;

      if (vkn_rc_control_spec(rc_plan, frame, &spec)) {
         VknRcInfo ri;
         VkVideoCodingControlInfoKHR ctl;

         memset(&ctl, 0, sizeof(ctl));
         ctl.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
         ctl.flags = VK_VIDEO_CODING_CONTROL_ENCODE_RATE_CONTROL_BIT_KHR;
         ctl.pNext = vkn_rc_info_fill(&ri, spec, true);
         pfn_vkCmdControlVideoCodingKHR(cmd, &ctl);
      }
   }
   pfn_vkCmdBeginQuery(cmd, query, frame, 0u);
   pfn_vkCmdEncodeVideoKHR(cmd, &encode);
   pfn_vkCmdEndQuery(cmd, query, frame);
   pfn_vkCmdEndVideoCodingKHR(cmd, &end);
}

/* 一个 H.265 配置的运行：与 vkn_h264_run 同一流程（会话、参数集、资源、分批、反馈、
 * 读片、写 .hevc），解析换成 VPS、SPS、PPS 与 H.265 的片段头。 */
static int
vkn_h265_run(VknEnv *e, const char *out_dir, const VknH265Config *cfg,
             const VknRcPlan *rc_plan, uint64_t *out_frame_bytes)
{
   VknH265Caps caps;
   VknH265Units units;
   VknH265Chain chain;
   VknH265Expect expect;
   VknH265VpsInfo vps_info;
   VknH265SpsInfo sps_info;
   VknH265PpsInfo pps_info;
   VknFramePlan plans[VKN_MAX_FRAMES];
   VknRun run;
   VkVideoFormatPropertiesKHR src_fmt;
   VkVideoFormatPropertiesKHR dpb_fmt;
   VknFeedbackLayout fb;
   VkCommandPoolCreateInfo pinfo;
   VkSemaphoreCreateInfo sinfo;
   const bool write_files = out_dir != NULL;
   char why[256];
   char path[512];
   uint8_t *ps_data = NULL;
   uint32_t ps_size = 0u;
   uint8_t rbsp[512];
   uint32_t rbsp_size = 0u;
   bool has_vps = false;
   bool has_sps = false;
   bool has_pps = false;
   FILE *stream = NULL;
   FILE *source = NULL;
   const VkDeviceSize frame_bytes = (VkDeviceSize)cfg->width * cfg->height * 3u / 2u;
   const uint32_t max_dpb = cfg->intra_only ? 0u : 2u;
   const uint32_t max_active = cfg->intra_only ? 0u : 1u;
   uint32_t checked = 0u;
   uint64_t total_bytes = 0u;
   uint32_t batch_frames;
   uint32_t frame;
   uint32_t b;
   VkResult res;
   VknChecks c;

   memset(&run, 0, sizeof(run));
   memset(&c, 0, sizeof(c));

   why[0] = '\0';
   res = vkn_h265_caps_query(e, STD_VIDEO_H265_PROFILE_IDC_MAIN, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_SKIP, "the H.265 encode profile is not reported (%s)", why);
      return -1;
   }
   vkn_h265_units_ffmpeg(&units, cfg->width, cfg->height, 0u);
   vkn_h265_expected(&units, &expect);
   if (cfg->plans != NULL) {
      memcpy(plans, cfg->plans, (size_t)cfg->frame_count * sizeof(plans[0]));
   } else {
      vkn_build_plans(cfg->frame_count, cfg->idr_period, cfg->nonref, cfg->intra_only, 1u,
                      plans);
   }
   vkn_h265_chain(&chain, STD_VIDEO_H265_PROFILE_IDC_MAIN);

   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
                        &src_fmt, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_SKIP, "the encode source format is not reported: %s", why);
      return -1;
   }
   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                        &dpb_fmt, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_SKIP, "the DPB format is not reported: %s", why);
      return -1;
   }
   if (src_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM ||
       dpb_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM) {
      vkn_test(cfg->name, VKN_SKIP, "the video formats are 0x%x/0x%x, expected NV12",
               (unsigned)src_fmt.format, (unsigned)dpb_fmt.format);
      return -1;
   }
   if (!pfn_vkCmdPipelineBarrier2 || !e->sync2_enabled) {
      vkn_test(cfg->name, VKN_SKIP, "synchronization2 is not enabled on this device");
      return -1;
   }
   why[0] = '\0';
   if (!vkn_feedback_layout(&caps.enc, &fb, why, sizeof(why))) {
      vkn_test(cfg->name, VKN_SKIP, "%s", why);
      return -1;
   }

   /* 会话与参数对象。 */
   {
      VknSession sess;

      memset(&sess, 0, sizeof(sess));
      why[0] = '\0';
      if (vkn_session_create(e, &chain.profile, (VkExtent2D){cfg->width, cfg->height},
                             max_dpb, max_active, VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                             &caps.caps.stdHeaderVersion, &sess, why, sizeof(why)) != 0) {
         run.session = sess.session;
         run.session_memory_count = sess.memory_count;
         memcpy(run.session_memory, sess.memory, sizeof(run.session_memory));
         vkn_test(cfg->name, VKN_FAIL, "session: %s", why);
         goto fail;
      }
      run.session = sess.session;
      run.session_memory_count = sess.memory_count;
      memcpy(run.session_memory, sess.memory, sizeof(run.session_memory));
   }
   why[0] = '\0';
   if (vkn_params_create_h265(e, run.session, &units, &run.params, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "parameters: %s", why);
      goto fail;
   }
   why[0] = '\0';
   if (vkn_params_get_h265(e, run.params, 0u, 0u, 0u, &ps_data, &ps_size, &has_vps,
                           &has_sps, &has_pps, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "get encoded: %s", why);
      goto fail;
   }

   rbsp_size = 0u;
   if (!vkn_find_nal_h265(ps_data, ps_size, 32u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp),
                          &rbsp_size, NULL) ||
       !vkn_parse_h265_vps(rbsp, rbsp_size, &vps_info)) {
      vkn_test(cfg->name, VKN_FAIL, "the parameter sets carry no parsable VPS");
      goto fail;
   }
   rbsp_size = 0u;
   if (!vkn_find_nal_h265(ps_data, ps_size, 33u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp),
                          &rbsp_size, NULL) ||
       !vkn_parse_h265_sps(rbsp, rbsp_size, &sps_info)) {
      vkn_test(cfg->name, VKN_FAIL, "the parameter sets carry no parsable SPS");
      goto fail;
   }
   rbsp_size = 0u;
   if (!vkn_find_nal_h265(ps_data, ps_size, 34u, rbsp, (uint32_t)VKN_COUNT_OF(rbsp),
                          &rbsp_size, NULL) ||
       !vkn_parse_h265_pps(rbsp, rbsp_size, &pps_info)) {
      vkn_test(cfg->name, VKN_FAIL, "the parameter sets carry no parsable PPS");
      goto fail;
   }

   /* 覆盖表：VPS、SPS、PPS 三段逐项与本探针按同一张表算出的期望相同；覆盖反馈与
    * "改过"的三位一致（H.265 的 PPS 因为去块一栏必被覆盖，所以另核三位）。 */
   vkn_expect(&c, has_vps == expect.vps_changed,
              "hasStdVPSOverrides is %d, expected %d", (int)has_vps,
              (int)expect.vps_changed);
   vkn_expect(&c, has_sps == expect.sps_changed,
              "hasStdSPSOverrides is %d, expected %d", (int)has_sps,
              (int)expect.sps_changed);
   vkn_expect(&c, has_pps == expect.pps_changed,
              "hasStdPPSOverrides is %d, expected %d", (int)has_pps,
              (int)expect.pps_changed);
   vkn_expect(&c, vps_info.vps_max_sub_layers_minus1 ==
                 expect.vps.vps_max_sub_layers_minus1,
              "VPS vps_max_sub_layers_minus1 is %u, expected %u",
              (unsigned)vps_info.vps_max_sub_layers_minus1,
              (unsigned)expect.vps.vps_max_sub_layers_minus1);
   vkn_expect(&c, vps_info.max_dec_pic_buffering_minus1 ==
                 expect.vps.max_dec_pic_buffering_minus1 &&
                 vps_info.max_num_reorder_pics == expect.vps.max_num_reorder_pics &&
                 vps_info.max_latency_increase_plus1 ==
                 expect.vps.max_latency_increase_plus1,
              "VPS DPB is %u/%u/%u, expected %u/%u/%u",
              (unsigned)vps_info.max_dec_pic_buffering_minus1,
              (unsigned)vps_info.max_num_reorder_pics,
              (unsigned)vps_info.max_latency_increase_plus1,
              (unsigned)expect.vps.max_dec_pic_buffering_minus1,
              (unsigned)expect.vps.max_num_reorder_pics,
              (unsigned)expect.vps.max_latency_increase_plus1);

   vkn_expect(&c, sps_info.pic_width_in_luma_samples ==
                 expect.sps.pic_width_in_luma_samples &&
                 sps_info.pic_height_in_luma_samples ==
                 expect.sps.pic_height_in_luma_samples,
              "SPS size is %ux%u, expected %ux%u",
              (unsigned)sps_info.pic_width_in_luma_samples,
              (unsigned)sps_info.pic_height_in_luma_samples,
              (unsigned)expect.sps.pic_width_in_luma_samples,
              (unsigned)expect.sps.pic_height_in_luma_samples);
   vkn_expect(&c, sps_info.conformance_window_flag == expect.sps.conformance_window_flag &&
                 sps_info.conf_win_right_offset == expect.sps.conf_win_right_offset &&
                 sps_info.conf_win_bottom_offset == expect.sps.conf_win_bottom_offset,
              "SPS conformance window is %d r=%u b=%u, expected %d r=%u b=%u",
              (int)sps_info.conformance_window_flag,
              (unsigned)sps_info.conf_win_right_offset,
              (unsigned)sps_info.conf_win_bottom_offset,
              (int)expect.sps.conformance_window_flag,
              (unsigned)expect.sps.conf_win_right_offset,
              (unsigned)expect.sps.conf_win_bottom_offset);
   vkn_expect(&c, sps_info.log2_min_luma_coding_block_size_minus3 ==
                 expect.sps.log2_min_luma_coding_block_size_minus3 &&
                 sps_info.log2_diff_max_min_luma_coding_block_size ==
                 expect.sps.log2_diff_max_min_luma_coding_block_size &&
                 sps_info.log2_min_luma_transform_block_size_minus2 ==
                 expect.sps.log2_min_luma_transform_block_size_minus2 &&
                 sps_info.log2_diff_max_min_luma_transform_block_size ==
                 expect.sps.log2_diff_max_min_luma_transform_block_size,
              "SPS CU/TU fields are %u/%u/%u/%u, expected %u/%u/%u/%u",
              (unsigned)sps_info.log2_min_luma_coding_block_size_minus3,
              (unsigned)sps_info.log2_diff_max_min_luma_coding_block_size,
              (unsigned)sps_info.log2_min_luma_transform_block_size_minus2,
              (unsigned)sps_info.log2_diff_max_min_luma_transform_block_size,
              (unsigned)expect.sps.log2_min_luma_coding_block_size_minus3,
              (unsigned)expect.sps.log2_diff_max_min_luma_coding_block_size,
              (unsigned)expect.sps.log2_min_luma_transform_block_size_minus2,
              (unsigned)expect.sps.log2_diff_max_min_luma_transform_block_size);
   vkn_expect(&c, sps_info.max_transform_hierarchy_depth_inter ==
                 expect.sps.max_transform_hierarchy_depth_inter &&
                 sps_info.max_transform_hierarchy_depth_intra ==
                 expect.sps.max_transform_hierarchy_depth_intra,
              "SPS transform depths are %u/%u, expected %u/%u",
              (unsigned)sps_info.max_transform_hierarchy_depth_inter,
              (unsigned)sps_info.max_transform_hierarchy_depth_intra,
              (unsigned)expect.sps.max_transform_hierarchy_depth_inter,
              (unsigned)expect.sps.max_transform_hierarchy_depth_intra);
   vkn_expect(&c, sps_info.max_dec_pic_buffering_minus1 ==
                 expect.sps.max_dec_pic_buffering_minus1 &&
                 sps_info.max_num_reorder_pics == expect.sps.max_num_reorder_pics &&
                 sps_info.max_latency_increase_plus1 ==
                 expect.sps.max_latency_increase_plus1 &&
                 sps_info.num_short_term_ref_pic_sets ==
                 expect.sps.num_short_term_ref_pic_sets,
              "SPS DPB/RPS are %u/%u/%u/%u, expected %u/%u/%u/%u",
              (unsigned)sps_info.max_dec_pic_buffering_minus1,
              (unsigned)sps_info.max_num_reorder_pics,
              (unsigned)sps_info.max_latency_increase_plus1,
              (unsigned)sps_info.num_short_term_ref_pic_sets,
              (unsigned)expect.sps.max_dec_pic_buffering_minus1,
              (unsigned)expect.sps.max_num_reorder_pics,
              (unsigned)expect.sps.max_latency_increase_plus1,
              (unsigned)expect.sps.num_short_term_ref_pic_sets);
   vkn_expect(&c, sps_info.sps_max_sub_layers_minus1 ==
                 expect.sps.sps_max_sub_layers_minus1 &&
                 sps_info.amp_enabled_flag == expect.sps.amp_enabled_flag &&
                 sps_info.long_term_ref_pics_present_flag ==
                 expect.sps.long_term_ref_pics_present_flag &&
                 sps_info.sps_temporal_mvp_enabled_flag ==
                 expect.sps.sps_temporal_mvp_enabled_flag &&
                 sps_info.pcm_enabled_flag == expect.sps.pcm_enabled_flag &&
                 sps_info.scaling_list_enabled_flag ==
                 expect.sps.scaling_list_enabled_flag &&
                 sps_info.separate_colour_plane_flag ==
                 expect.sps.separate_colour_plane_flag,
              "SPS sub-layer/tool flags are %u/%d/%d/%d/%d/%d/%d, expected "
              "%u/%d/%d/%d/%d/%d/%d",
              (unsigned)sps_info.sps_max_sub_layers_minus1,
              (int)sps_info.amp_enabled_flag,
              (int)sps_info.long_term_ref_pics_present_flag,
              (int)sps_info.sps_temporal_mvp_enabled_flag,
              (int)sps_info.pcm_enabled_flag, (int)sps_info.scaling_list_enabled_flag,
              (int)sps_info.separate_colour_plane_flag,
              (unsigned)expect.sps.sps_max_sub_layers_minus1,
              (int)expect.sps.amp_enabled_flag,
              (int)expect.sps.long_term_ref_pics_present_flag,
              (int)expect.sps.sps_temporal_mvp_enabled_flag,
              (int)expect.sps.pcm_enabled_flag, (int)expect.sps.scaling_list_enabled_flag,
              (int)expect.sps.separate_colour_plane_flag);
   /* 不覆盖的项与应用给的值相同（level 按运行时的表换成语法值再比）。 */
   vkn_expect(&c, sps_info.general_profile_idc == (uint32_t)units.sps_ptl.general_profile_idc &&
                 sps_info.general_level_idc ==
                    vkn_h265_level_value((uint32_t)units.sps_ptl.general_level_idc),
              "SPS PTL is %u/%u, expected %u/%u", (unsigned)sps_info.general_profile_idc,
              (unsigned)sps_info.general_level_idc,
              (unsigned)units.sps_ptl.general_profile_idc,
              (unsigned)vkn_h265_level_value((uint32_t)units.sps_ptl.general_level_idc));
   vkn_expect(&c, sps_info.chroma_format_idc == (uint32_t)units.sps.chroma_format_idc &&
                 sps_info.log2_max_pic_order_cnt_lsb_minus4 ==
                 (uint32_t)units.sps.log2_max_pic_order_cnt_lsb_minus4,
              "SPS chroma/POC width are %u/%u, expected %u/%u",
              (unsigned)sps_info.chroma_format_idc,
              (unsigned)sps_info.log2_max_pic_order_cnt_lsb_minus4,
              (unsigned)units.sps.chroma_format_idc,
              (unsigned)units.sps.log2_max_pic_order_cnt_lsb_minus4);

   /* PPS 的"五项"：覆盖表把去块开关钉成 1，其后四项固定为 0——这是 H.265 与 H.264
    * 不同、hasStdPPSOverrides 必为真的原因。 */
   vkn_expect(&c, pps_info.deblocking_filter_control_present_flag &&
                 !pps_info.pps_deblocking_filter_disabled_flag &&
                 pps_info.pps_beta_offset_div2 == 0 && pps_info.pps_tc_offset_div2 == 0 &&
                 !pps_info.deblocking_filter_override_enabled_flag &&
                 !pps_info.pps_scaling_list_data_present_flag,
              "PPS deblocking control/disabled/beta/tc/override/scaling are "
              "%d/%d/%d/%d/%d/%d, expected 1/0/0/0/0/0",
              (int)pps_info.deblocking_filter_control_present_flag,
              (int)pps_info.pps_deblocking_filter_disabled_flag,
              (int)pps_info.pps_beta_offset_div2, (int)pps_info.pps_tc_offset_div2,
              (int)pps_info.deblocking_filter_override_enabled_flag,
              (int)pps_info.pps_scaling_list_data_present_flag);
   vkn_expect(&c, vkn_h265_pps_equal(&pps_info, &expect.pps),
              "the PPS differs from the override table (ref idx %u/%u init_qp %d "
              "cabac %d cu_qp_delta %d)",
              (unsigned)pps_info.num_ref_idx_l0_default_active_minus1,
              (unsigned)pps_info.num_ref_idx_l1_default_active_minus1,
              (int)pps_info.init_qp_minus26, (int)pps_info.cabac_init_present_flag,
              (int)pps_info.cu_qp_delta_enabled_flag);

   why[0] = '\0';
   if (vkn_feedback_pool_create(e, &chain.profile, &fb, cfg->frame_count, &run.query,
                                why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "%s", why);
      goto fail;
   }

   memset(&pinfo, 0, sizeof(pinfo));
   pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pinfo.queueFamilyIndex = e->graphics_family;
   res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &run.gfx_pool);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateCommandPool(graphics) returned %d", (int)res);
      goto fail;
   }
   memset(&pinfo, 0, sizeof(pinfo));
   pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pinfo.queueFamilyIndex = e->encode_family;
   res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &run.enc_pool);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateCommandPool(encode) returned %d", (int)res);
      goto fail;
   }
   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &run.semaphore);
   if (res != VK_SUCCESS) {
      vkn_test(cfg->name, VKN_FAIL, "vkCreateSemaphore returned %d", (int)res);
      goto fail;
   }

   why[0] = '\0';
   if (vkn_buffer_create(e, NULL, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                         frame_bytes * VKN_BATCH, true, &run.staging, &run.staging_memory,
                         &run.staging_map, why, sizeof(why)) != 0) {
      vkn_test(cfg->name, VKN_FAIL, "staging buffer: %s", why);
      goto fail;
   }
   run.bitstream_range =
      ((VkDeviceSize)3u * cfg->width * cfg->height + 65536u + 7u) & ~(VkDeviceSize)7u;
   for (b = 0u; b < VKN_BATCH; b++) {
      why[0] = '\0';
      if (vkn_buffer_create(e, &chain.profile, VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
                            run.bitstream_range, true, &run.bitstream[b],
                            &run.bitstream_memory[b], &run.bitstream_map[b], why,
                            sizeof(why)) != 0) {
         vkn_test(cfg->name, VKN_FAIL, "bitstream buffer %u: %s", (unsigned)b, why);
         goto fail;
      }
   }
   /* 输入图像（份数见 VKN_MAX_INPUTS 的说明）。 */
   run.input_count = vkn_input_count(cfg->frame_count);
   for (b = 0u; b < run.input_count; b++) {
      why[0] = '\0';
      if (vkn_image_create(e, &chain.profile, src_fmt.format, src_fmt.imageCreateFlags,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           (VkExtent2D){cfg->width, cfg->height}, 1u, &run.input[b],
                           &run.input_memory[b], &run.input_view[b], why, sizeof(why)) != 0) {
         vkn_test(cfg->name, VKN_FAIL, "input image %u: %s", (unsigned)b, why);
         goto fail;
      }
   }
   if (!cfg->intra_only) {
      if (cfg->layered) {
         run.dpb_count = 1u;
         run.dpb_layers = 2u;
         why[0] = '\0';
         if (vkn_image_create(e, &chain.profile, dpb_fmt.format, dpb_fmt.imageCreateFlags,
                              VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                              (VkExtent2D){cfg->width, cfg->height}, 2u, &run.dpb[0],
                              &run.dpb_memory[0], &run.dpb_view[0], why, sizeof(why)) != 0) {
            vkn_test(cfg->name, VKN_FAIL, "layered DPB image: %s", why);
            goto fail;
         }
      } else {
         run.dpb_count = 2u;
         run.dpb_layers = 1u;
         for (b = 0u; b < 2u; b++) {
            why[0] = '\0';
            if (vkn_image_create(e, &chain.profile, dpb_fmt.format, dpb_fmt.imageCreateFlags,
                                 VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                                 (VkExtent2D){cfg->width, cfg->height}, 1u, &run.dpb[b],
                                 &run.dpb_memory[b], &run.dpb_view[b], why,
                                 sizeof(why)) != 0) {
               vkn_test(cfg->name, VKN_FAIL, "DPB image %u: %s", (unsigned)b, why);
               goto fail;
            }
         }
      }
   }

   if (write_files) {
      snprintf(path, sizeof(path), "%s\\%s.hevc", out_dir, cfg->name);
      stream = fopen(path, "wb");
      if (stream == NULL) {
         vkn_test(cfg->name, VKN_FAIL, "cannot create %s", path);
         goto fail;
      }
      snprintf(path, sizeof(path), "%s\\%s.nv12", out_dir, cfg->name);
      source = fopen(path, "wb");
      if (source == NULL) {
         vkn_test(cfg->name, VKN_FAIL, "cannot create %s", path);
         goto fail;
      }
      if (fwrite(ps_data, 1u, ps_size, stream) != (size_t)ps_size) {
         vkn_test(cfg->name, VKN_FAIL, "could not write the parameter sets");
         goto fail;
      }
   }

   /* 分批：3D 上传 → 编码 → 等栅栏 → 取反馈、读片、拼码流、解析。 */
   for (frame = 0u; frame < cfg->frame_count; frame += VKN_BATCH) {
      VkCommandBuffer gfx_cmd;
      VkCommandBuffer enc_cmd;
      VkCommandBufferAllocateInfo cinfo;
      VkCommandBufferBeginInfo begin;
      VkSubmitInfo submit;
      VkFenceCreateInfo finfo;
      VkFence fence = VK_NULL_HANDLE;
      const bool first_batch = frame == 0u;
      const uint32_t input_base = vkn_input_base(frame, run.input_count);
      uint64_t results[VKN_BATCH * 4u];

      batch_frames = cfg->frame_count - frame;
      if (batch_frames > VKN_BATCH)
         batch_frames = VKN_BATCH;

      for (b = 0u; b < batch_frames; b++) {
         uint8_t *dst = (uint8_t *)run.staging_map + (size_t)b * frame_bytes;

         vkn_source_frame(dst, cfg->width, cfg->height, frame + b, rc_plan);
         if (write_files &&
             fwrite(dst, 1u, (size_t)frame_bytes, source) != (size_t)frame_bytes) {
            vkn_test(cfg->name, VKN_FAIL, "could not write the source frame %u",
                     (unsigned)(frame + b));
            goto fail;
         }
      }

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = run.gfx_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &gfx_cmd);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto fail;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(gfx_cmd, &begin);
      vkn_record_upload(gfx_cmd, &run.input[input_base], batch_frames, run.staging,
                        cfg->width, cfg->height, e->graphics_family, e->encode_family);
      pfn_vkEndCommandBuffer(gfx_cmd);

      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &gfx_cmd;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &run.semaphore;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &submit, VK_NULL_HANDLE);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkQueueSubmit(graphics) returned %d", (int)res);
         goto fail;
      }

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = run.enc_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &enc_cmd);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto fail;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(enc_cmd, &begin);
      vkn_record_prepare(enc_cmd, &run.input[input_base], batch_frames, run.dpb,
                         run.dpb_count, run.dpb_layers, first_batch, e->graphics_family,
                         e->encode_family, run.query, cfg->frame_count);
      for (b = 0u; b < batch_frames; b++) {
         vkn_record_frame_h265(enc_cmd, cfg, frame + b, &plans[frame + b], plans,
                               run.session, run.params, run.input_view[input_base + b],
                               run.dpb_view, run.bitstream[b], run.bitstream_range,
                               run.query, rc_plan);
      }
      pfn_vkEndCommandBuffer(enc_cmd);

      memset(&finfo, 0, sizeof(finfo));
      finfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      res = pfn_vkCreateFence(e->device, &finfo, NULL, &fence);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "vkCreateFence returned %d", (int)res);
         goto fail;
      }
      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &enc_cmd;
      submit.waitSemaphoreCount = 1u;
      submit.pWaitSemaphores = &run.semaphore;
      {
         static const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

         submit.pWaitDstStageMask = &wait_stage;
      }
      res = pfn_vkQueueSubmit(e->enc_queue, 1u, &submit, fence);
      if (res == VK_SUCCESS)
         res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 2000000000ull);
      if (res != VK_SUCCESS) {
         vkn_test(cfg->name, VKN_FAIL, "the encode batch %u did not complete (%d)",
                  (unsigned)(frame / VKN_BATCH), (int)res);
         pfn_vkDestroyFence(e->device, fence, NULL);
         goto fail;
      }
      pfn_vkDestroyFence(e->device, fence, NULL);

      if (!vkn_read_feedback(e, run.query, frame, batch_frames, fb.per_query,
                             fb.slot_status, results, VKN_COUNT_OF(results), why,
                             sizeof(why))) {
         vkn_test(cfg->name, VKN_FAIL, "%s", why);
         goto fail;
      }

      for (b = 0u; b < batch_frames; b++) {
         const uint32_t index = frame + b;
         const uint32_t base = b * fb.per_query;
         const uint64_t offset = results[base + fb.slot_offset];
         const uint64_t bytes = results[base + fb.slot_bytes];
         const uint64_t overrides = fb.has_over ? results[base + fb.slot_over] : 0u;
         const int32_t status = (int32_t)(uint32_t)results[base + fb.slot_status];
         const bool expect_error = cfg->expect_error && index == cfg->error_frame;
         bool ok;

         /* 固定计划里预期被拒的一帧：参考核对不过，拒帧时状态停在默认的 ERROR
          * （ERROR 是 translate 块的默认值，执行第 4 步的拒绝判定不改写它），不产出
          * 片，偏移/字节数等其余项对它没有意义，只核状态。 */
         if (expect_error) {
            if (status == (int32_t)VK_QUERY_RESULT_STATUS_ERROR_KHR) {
               vkn_info("frame %u: status %d (rejected as expected), offset %llu bytes "
                        "%llu", (unsigned)index, (int)status,
                        (unsigned long long)offset, (unsigned long long)bytes);
               checked++;
            } else {
               vkn_info("frame %u: status %d offset %llu bytes %llu, expected ERROR (-1)",
                        (unsigned)index, (int)status, (unsigned long long)offset,
                        (unsigned long long)bytes);
               vkn_expect(&c, false, "frame %u: the reference check was expected to "
                          "reject it with ERROR", (unsigned)index);
            }
            continue;
         }

         ok = status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR && offset == 0u &&
              bytes != 0u && bytes <= run.bitstream_range;
         /* 覆盖位与状态、偏移、字节数分开判（同 H.264 一支）：期待由这一帧的参数集与
          * 录制时交出的图像信息、片段头算出；不符只记一次检查失败，码流正常核对。 */
         if (ok && fb.has_over) {
            StdVideoEncodeH265PictureInfo pic_hdr;
            StdVideoEncodeH265SliceSegmentHeader slice_hdr;
            char over_why[256];
            uint32_t want;

            vkn_h265_frame_headers(&plans[index], &pic_hdr, &slice_hdr);
            want = vkn_h265_override_expected(&expect, &pic_hdr, &slice_hdr, over_why,
                                              sizeof(over_why));
            if (overrides != (uint64_t)want) {
               vkn_info("frame %u: overrides %llu, expected %u (%s)", (unsigned)index,
                        (unsigned long long)overrides, (unsigned)want, over_why);
               vkn_expect(&c, false, "frame %u: BITSTREAM_HAS_OVERRIDES is %llu, expected "
                          "%u", (unsigned)index, (unsigned long long)overrides,
                          (unsigned)want);
            }
         }
         if (!ok) {
            vkn_info("frame %u: status %d offset %llu bytes %llu overrides %llu",
                     (unsigned)index, (int)status, (unsigned long long)offset,
                     (unsigned long long)bytes, (unsigned long long)overrides);
            vkn_expect(&c, false, "frame %u: feedback is not COMPLETE at offset 0 with "
                       "non-zero slice bytes", (unsigned)index);
            continue;
         }

         if (out_frame_bytes != NULL)
            out_frame_bytes[index] = bytes;
         if (write_files) {
            const uint8_t *slice = (const uint8_t *)run.bitstream_map[b] + offset;

            if (fwrite(slice, 1u, (size_t)bytes, stream) != (size_t)bytes) {
               vkn_expect(&c, false, "could not write the slice of frame %u",
                          (unsigned)index);
               continue;
            }
         }
         total_bytes += bytes;
         {
            const uint8_t *slice = (const uint8_t *)run.bitstream_map[b] + offset;
            const uint32_t slice_bytes = (uint32_t)bytes;
            uint32_t cursor = 0u;
            const uint8_t *nal = NULL;
            uint32_t nal_len = 0u;
            uint32_t nal_type = 0u;
            const uint8_t *extra = NULL;
            uint32_t extra_len = 0u;
            uint32_t extra_type = 0u;
            VknH265SliceInfo info;

            if (!vkn_next_nal_h265(slice, slice_bytes, &cursor, &nal, &nal_len, &nal_type)) {
               vkn_expect(&c, false, "frame %u: the slice buffer carries no start code",
                          (unsigned)index);
               continue;
            }
            if (vkn_next_nal_h265(slice, slice_bytes, &cursor, &extra, &extra_len,
                                  &extra_type)) {
               vkn_expect(&c, false, "frame %u: the slice buffer carries a second NAL "
                          "(type %u, %u bytes)", (unsigned)index, (unsigned)extra_type,
                          (unsigned)extra_len);
               continue;
            }
            rbsp_size = vkn_nal_unescape(nal, nal_len, rbsp, (uint32_t)VKN_COUNT_OF(rbsp), 2u);
            if (rbsp_size == 0u ||
                !vkn_parse_h265_slice(rbsp, rbsp_size, nal_type, &pps_info, &sps_info,
                                      &info)) {
               vkn_expect(&c, false, "frame %u: the slice NAL could not be parsed",
                          (unsigned)index);
               continue;
            }
            if (plans[index].idr) {
               vkn_expect(&c, nal_type == 19u || nal_type == 20u,
                          "frame %u: NAL type is %u, expected IDR_W_RADL or IDR_N_LP",
                          (unsigned)index, (unsigned)nal_type);
               vkn_expect(&c, info.slice_type == 2u,
                          "frame %u: slice_type is %u, expected an I slice",
                          (unsigned)index, (unsigned)info.slice_type);
            } else {
               vkn_expect(&c, nal_type == 1u, "frame %u: NAL type is %u, expected "
                          "TRAIL_R", (unsigned)index, (unsigned)nal_type);
               vkn_expect(&c, info.slice_type == 1u,
                          "frame %u: slice_type is %u, expected a P slice",
                          (unsigned)index, (unsigned)info.slice_type);
            }
            vkn_expect(&c, info.first_slice_segment_in_pic_flag == 1u,
                       "frame %u: first_slice_segment_in_pic_flag is 0", (unsigned)index);
            if (!plans[index].idr) {
               const uint32_t mask =
                  (1u << (sps_info.log2_max_pic_order_cnt_lsb_minus4 + 4u)) - 1u;

               vkn_expect(&c, info.slice_pic_order_cnt_lsb ==
                             ((uint32_t)plans[index].poc & mask),
                          "frame %u: slice_pic_order_cnt_lsb is %u, expected %u",
                          (unsigned)index, (unsigned)info.slice_pic_order_cnt_lsb,
                          (unsigned)((uint32_t)plans[index].poc & mask));
            }
         }
         checked++;
      }
   }

   vkn_info("%s: %u frame(s) checked, %llu source bytes per frame, parameter sets %u "
            "bytes, layered %d nonref %d intra-only %d", cfg->name, (unsigned)checked,
            (unsigned long long)frame_bytes, (unsigned)ps_size, (int)cfg->layered,
            (int)cfg->nonref, (int)cfg->intra_only);
   if (cfg->expect_error) {
      vkn_test(cfg->name, (c.fails == 0u && checked == cfg->frame_count) ? VKN_PASS : VKN_FAIL,
               "frames=%u checked (frame %u rejected with ERROR as expected), checks "
               "failed=%u", (unsigned)checked, (unsigned)cfg->error_frame, c.fails);
   } else {
      vkn_test(cfg->name, (c.fails == 0u && checked == cfg->frame_count) ? VKN_PASS : VKN_FAIL,
               "frames=%u checks failed=%u slice bytes=%llu", (unsigned)checked, c.fails,
               (unsigned long long)total_bytes);
   }

fail:
   if (stream != NULL)
      fclose(stream);
   if (source != NULL)
      fclose(source);
   free(ps_data);
   for (b = 0u; b < run.input_count; b++)
      vkn_image_destroy(e, &run.input[b], &run.input_memory[b], &run.input_view[b]);
   for (b = 0u; b < VKN_BATCH; b++)
      vkn_buffer_destroy(e, &run.bitstream[b], &run.bitstream_memory[b],
                         &run.bitstream_map[b]);
   for (b = 0u; b < 2u; b++)
      vkn_image_destroy(e, &run.dpb[b], &run.dpb_memory[b], &run.dpb_view[b]);
   vkn_buffer_destroy(e, &run.staging, &run.staging_memory, &run.staging_map);
   if (run.semaphore != VK_NULL_HANDLE)
      pfn_vkDestroySemaphore(e->device, run.semaphore, NULL);
   if (run.gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run.gfx_pool, NULL);
   if (run.enc_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run.enc_pool, NULL);
   if (run.query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, run.query, NULL);
   if (run.params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, run.params, NULL);
   if (run.session != VK_NULL_HANDLE) {
      VknSession s;

      memset(&s, 0, sizeof(s));
      s.session = run.session;
      s.memory_count = run.session_memory_count;
      memcpy(s.memory, run.session_memory, sizeof(s.memory));
      vkn_session_destroy(e, &s);
   }
   return 0;
}

static const char *
vkn_h265_group_skip(const VknEnv *e)
{
   if (!e->device_created) {
      return e->foreign
                ? "the device is not this driver and its Vulkan device could not be created"
                : "the Vulkan device could not be created (see the device line)";
   }
   if (!e->has_enc_h265) {
      return e->foreign
                ? "the device is not this driver and reports no Vulkan H.265 encode "
                  "queue family"
                : "this driver reports no Vulkan H.265 encode queue family";
   }
   return NULL;
}

static void
vkn_test_hevc(VknEnv *e, const char *out_dir)
{
   uint32_t i;
   const char *skip = vkn_h265_group_skip(e);

   if (skip != NULL) {
      for (i = 0u; i < VKN_COUNT_OF(k_h265_configs); i++)
         vkn_test(k_h265_configs[i].name, VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      for (i = 0u; i < VKN_COUNT_OF(k_h265_configs); i++)
         vkn_test(k_h265_configs[i].name, VKN_SKIP,
                  "the device is not this driver; the H.265 encode checks compare "
                  "against this driver's expectations");
      return;
   }
   if (out_dir == NULL) {
      /* 前六组写 .hevc/.nv12，没有 -out 就没法写；最后两组的固定计划只核查询状态，
       * 不写文件，正常运行。 */
      for (i = 0u; i < VKN_COUNT_OF(k_h265_configs); i++) {
         if (k_h265_configs[i].plans == NULL)
            vkn_test(k_h265_configs[i].name, VKN_SKIP, "no -out directory was given");
      }
   }
   for (i = 0u; i < VKN_COUNT_OF(k_h265_configs); i++) {
      const VknH265Config *cfg = &k_h265_configs[i];
      const bool needs_out = cfg->plans == NULL;

      if (needs_out && out_dir == NULL)
         continue;
      vkn_h265_run(e, needs_out ? out_dir : NULL, cfg, NULL, NULL);
   }
}

/* --------------------------------------------------------------- */
/* 10d. -rc                                                         */
/* --------------------------------------------------------------- */

static bool
vkn_within(double value, double target, double tol)
{
   double d = value - target;

   if (d < 0.0)
      d = -d;
   return d <= target * tol;
}

/* 按反馈字节数算实际码率并判：CBR 的整段（或改码率前后的两段，各自整段）在目标的
 * ±10% 以内。门槛与统计窗口一起取自码率库的开发板判据（docs/video/encode/
 * rate-control/testing.md"开发板测试"第 1 条：CBR 每份配置 270 帧，累计码率误差
 * ±10%），所以 CBR 的每段都编 270 帧；按 1 个 GOP（30 帧）统计时，帧级模型在建立或
 * 改码率重建之后的第一个 GOP 里仍在收敛，同一门槛没有出处。改码率一组另打印每段第一个
 * GOP 的码率与误差，只记录、不判，收敛过程照样看得到。
 *
 * VBR 整段 270 帧的累计码率不超过 maxBitrate：判据与统计窗口取自码率库的开发板判据
 * （同一节第 1 条："VBR 的累计码率不超过峰值"，每份配置 270 帧），与编码探针的
 * VpcRcPeakOk 同一口径。Vulkan 对 VBR 的要求是在虚拟缓冲（漏桶）的窗口内不超过
 * maxBitrate、同时尽量接近 averageBitrate（vulkan-docs 的 proposals/
 * VK_KHR_video_encode_queue.adoc 与 chapters/video/encode.adoc 的漏桶模型一节），
 * 没有给出单帧的上限，也没有给出平均值的容差。所以平均值与相对 averageBitrate 的误差、
 * 最大 1 秒窗口（30 帧）的码率与单帧最大字节数只打印、不判：IDR 一帧在带噪声的画面上
 * 有 100～260 KB（开发板实测 CBR 4 Mbit/s 一组），按单帧折算的瞬时码率本来就远高于
 * 峰值。 */
static void
vkn_rc_judge(const char *name, const VknRcPlan *plan, const uint64_t *bytes,
             uint32_t count)
{
   const double tol = 0.10;

   if (!plan->enabled)
      return;
   if (count == 0u || bytes[0] == 0u) {
      vkn_test(name, VKN_FAIL, "the run produced no feedback bytes");
      return;
   }

   if (plan->change_frame != VKN_RC_NO_CHANGE) {
      const uint32_t n0 = plan->change_frame;
      const uint32_t n1 = count - n0;
      const double r0 = vkn_bitrate(bytes, 0u, n0);
      const double r1 = vkn_bitrate(bytes, n0, n1);
      const double t0 = (double)plan->first.average;
      const double t1 = (double)plan->second.average;
      const double e0 = t0 != 0.0 ? (r0 - t0) / t0 * 100.0 : 0.0;
      const double e1 = t1 != 0.0 ? (r1 - t1) / t1 * 100.0 : 0.0;
      const bool ok = vkn_within(r0, t0, tol) && vkn_within(r1, t1, tol);
      /* 每段第一个 GOP：段短于一个 GOP 时取整段。 */
      const uint32_t g0 = n0 < VKN_RC_GOP ? n0 : VKN_RC_GOP;
      const uint32_t g1 = n1 < VKN_RC_GOP ? n1 : VKN_RC_GOP;
      const double f0 = vkn_bitrate(bytes, 0u, g0);
      const double f1 = vkn_bitrate(bytes, n0, g1);
      const double fe0 = t0 != 0.0 ? (f0 - t0) / t0 * 100.0 : 0.0;
      const double fe1 = t1 != 0.0 ? (f1 - t1) / t1 * 100.0 : 0.0;

      vkn_test(name, ok ? VKN_PASS : VKN_FAIL,
               "CBR %u frames %.0f kbit/s vs %.0f (%+.1f%%), then %u frames %.0f "
               "kbit/s vs %.0f (%+.1f%%); first GOP %u frames %.0f kbit/s vs %.0f "
               "(%+.1f%%), then first GOP %u frames %.0f kbit/s vs %.0f (%+.1f%%) "
               "(first GOP recorded, not judged)",
               (unsigned)n0, r0 / 1000.0, t0 / 1000.0, e0,
               (unsigned)n1, r1 / 1000.0, t1 / 1000.0, e1,
               (unsigned)g0, f0 / 1000.0, t0 / 1000.0, fe0,
               (unsigned)g1, f1 / 1000.0, t1 / 1000.0, fe1);
      return;
   }

   if (plan->first.mode == VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR) {
      const double r = vkn_bitrate(bytes, 0u, count);
      const double t = (double)plan->first.average;
      const double e = t != 0.0 ? (r - t) / t * 100.0 : 0.0;

      vkn_test(name, vkn_within(r, t, tol) ? VKN_PASS : VKN_FAIL,
               "CBR %u frames %.0f kbit/s vs %.0f (%+.1f%%)", (unsigned)count,
               r / 1000.0, t / 1000.0, e);
   } else {
      const double r = vkn_bitrate(bytes, 0u, count);
      const double t = (double)plan->first.average;
      const double peak = (double)plan->first.peak;
      const double e = t != 0.0 ? (r - t) / t * 100.0 : 0.0;
      /* 1 秒窗口：帧率 30/1 时 30 帧；整段不足 30 帧时取整段。 */
      const uint32_t win = count < 30u ? count : 30u;
      double win_max = 0.0;
      uint32_t win_at = 0u;
      uint64_t max_bytes = 0u;
      uint32_t i;

      for (i = 0u; i < count; i++) {
         if (bytes[i] > max_bytes)
            max_bytes = bytes[i];
      }
      for (i = 0u; i + win <= count; i++) {
         const double w = vkn_bitrate(bytes, i, win);

         if (w > win_max) {
            win_max = w;
            win_at = i;
         }
      }

      vkn_test(name, r <= peak ? VKN_PASS : VKN_FAIL,
               "VBR %u frames %.0f kbit/s, peak %.0f (judged: whole run <= peak); "
               "recorded: vs average %.0f (%+.1f%%), largest %u-frame window %.0f "
               "kbit/s from frame %u, max %llu bytes in a frame",
               (unsigned)count, r / 1000.0, peak / 1000.0, t / 1000.0, e,
               (unsigned)win, win_max / 1000.0, (unsigned)win_at,
               (unsigned long long)max_bytes);
   }
}

/* 一组 CBR/VBR 的 H.264 运行：不写文件，只取每帧的反馈字节数。 */
static void
vkn_rc_run_h264(VknEnv *e, const char *name, const VknRcPlan *plan)
{
   char rate_name[96];
   VknH264Config cfg;
   uint64_t bytes[VKN_MAX_FRAMES];
   const char *skip = vkn_h264_group_skip(e);
   int rc;

   snprintf(rate_name, sizeof(rate_name), "%s-rate", name);
   if (skip != NULL) {
      vkn_test(name, VKN_SKIP, "%s", skip);
      vkn_test(rate_name, VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      vkn_test(name, VKN_SKIP, "the device is not this driver");
      vkn_test(rate_name, VKN_SKIP, "the device is not this driver");
      return;
   }
   memset(&cfg, 0, sizeof(cfg));
   cfg.name = name;
   cfg.width = 1920u;
   cfg.height = 1080u;
   cfg.frame_count = plan->frame_count;
   cfg.idr_period = VKN_RC_GOP;
   cfg.layered = true;
   memset(bytes, 0, sizeof(bytes));
   rc = vkn_h264_run(e, NULL, &cfg, plan, bytes);
   if (rc < 0) {
      vkn_test(rate_name, VKN_SKIP, "the encode run was skipped");
      return;
   }
   vkn_rc_judge(rate_name, plan, bytes, cfg.frame_count);
}

/* 一组 CBR/VBR 的 H.265 运行。 */
static void
vkn_rc_run_h265(VknEnv *e, const char *name, const VknRcPlan *plan)
{
   char rate_name[96];
   VknH265Config cfg;
   uint64_t bytes[VKN_MAX_FRAMES];
   const char *skip = vkn_h265_group_skip(e);
   int rc;

   snprintf(rate_name, sizeof(rate_name), "%s-rate", name);
   if (skip != NULL) {
      vkn_test(name, VKN_SKIP, "%s", skip);
      vkn_test(rate_name, VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      vkn_test(name, VKN_SKIP, "the device is not this driver");
      vkn_test(rate_name, VKN_SKIP, "the device is not this driver");
      return;
   }
   memset(&cfg, 0, sizeof(cfg));
   cfg.name = name;
   cfg.width = 1920u;
   cfg.height = 1080u;
   cfg.frame_count = plan->frame_count;
   cfg.idr_period = VKN_RC_GOP;
   cfg.layered = true;
   memset(bytes, 0, sizeof(bytes));
   rc = vkn_h265_run(e, NULL, &cfg, plan, bytes);
   if (rc < 0) {
      vkn_test(rate_name, VKN_SKIP, "the encode run was skipped");
      return;
   }
   vkn_rc_judge(rate_name, plan, bytes, cfg.frame_count);
}

/* 码率判据一段的帧数：统计窗口，取自 docs/video/encode/rate-control/testing.md
 * "开发板测试"第 1 条（CBR 与峰值受限 VBR 每份配置 270 帧；CBR 累计码率误差 ±10%，
 * VBR 累计码率不超过峰值），见 vkn_rc_judge。 */
#define VKN_RC_FRAMES 270u

/* -rc：CBR 4 Mbit/s 两种格式各一（各 270 帧）、VBR 平均 4 峰值 6 一组（270 帧，判整段
 * 不超过峰值）、4→2 Mbit/s 一组（两段各 270 帧，第 270 帧改码率）。 */
static void
vkn_test_rc(VknEnv *e)
{
   static const VknRcPlan cbr4 = {
      true, {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR, 4000000ull, 4000000ull},
      VKN_RC_NO_CHANGE,
      {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR, 4000000ull, 4000000ull},
      VKN_RC_FRAMES,
   };
   static const VknRcPlan vbr4_6 = {
      true, {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR, 4000000ull, 6000000ull},
      VKN_RC_NO_CHANGE,
      {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_VBR_BIT_KHR, 4000000ull, 6000000ull},
      VKN_RC_FRAMES,
   };
   static const VknRcPlan change_4_2 = {
      true, {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR, 4000000ull, 4000000ull},
      VKN_RC_FRAMES,
      {VK_VIDEO_ENCODE_RATE_CONTROL_MODE_CBR_BIT_KHR, 2000000ull, 2000000ull},
      2u * VKN_RC_FRAMES,
   };

   vkn_rc_run_h264(e, "rc-cbr-h264", &cbr4);
   vkn_rc_run_h265(e, "rc-cbr-h265", &cbr4);
   vkn_rc_run_h264(e, "rc-vbr-h264", &vbr4_6);
   vkn_rc_run_h264(e, "rc-change-h264", &change_4_2);
}

/* --------------------------------------------------------------- */
/* 10e. -bad                                                        */
/* --------------------------------------------------------------- */

/* 一帧的查询读数。 */
typedef struct {
   int32_t status;
   uint64_t bytes;
} VknBadResult;

/* 从查询池的结果数组取一帧的（状态、字节数）。 */
static void
vkn_bad_result(const uint64_t *results, const VknFeedbackLayout *fb, uint32_t index,
               VknBadResult *out)
{
   const uint32_t base = index * fb->per_query;

   out->status = (int32_t)(uint32_t)results[base + fb->slot_status];
   out->bytes = results[base + fb->slot_bytes];
}

/* -bad 的三项：码流范围过小（INSUFFICIENT_BITSTREAM_BUFFER_RANGE）、陈旧参考（ERROR）、
 * 非 IDR 的 I（ERROR）；每项之后一帧 IDR 必须 COMPLETE（设备没有丢、状态也恢复了）。
 * 8 帧都用一个 1080p 的会话，帧 1 的 dstBufferRange 只有 4096 字节。 */
static void
vkn_test_bad(VknEnv *e)
{
   const char *skip = vkn_h264_group_skip(e);
   VknH264Caps caps;
   VknH264Units units;
   VknH264Chain chain;
   VknH264Config cfg;
   VknFramePlan plans[8];
   VknSession session;
   VkVideoSessionParametersKHR params = VK_NULL_HANDLE;
   VkVideoFormatPropertiesKHR src_fmt;
   VkVideoFormatPropertiesKHR dpb_fmt;
   VknFeedbackLayout fb;
   VkQueryPool query = VK_NULL_HANDLE;
   VkCommandPool gfx_pool = VK_NULL_HANDLE;
   VkCommandPool enc_pool = VK_NULL_HANDLE;
   VkSemaphore semaphore = VK_NULL_HANDLE;
   VkBuffer staging = VK_NULL_HANDLE;
   VkDeviceMemory staging_memory = VK_NULL_HANDLE;
   void *staging_map = NULL;
   VkBuffer bs[8];
   VkDeviceMemory bs_memory[8];
   void *bs_map[8];
   VkImage input = VK_NULL_HANDLE;
   VkDeviceMemory input_memory = VK_NULL_HANDLE;
   VkImageView input_view = VK_NULL_HANDLE;
   VkImage dpb[2];
   VkDeviceMemory dpb_memory[2];
   VkImageView dpb_view[2];
   VkDeviceSize bitstream_range;
   char why[256];
   uint32_t i;
   VkResult res;

   memset(&cfg, 0, sizeof(cfg));
   memset(&session, 0, sizeof(session));
   for (i = 0u; i < 8u; i++) {
      bs[i] = VK_NULL_HANDLE;
      bs_memory[i] = VK_NULL_HANDLE;
      bs_map[i] = NULL;
   }
   for (i = 0u; i < 2u; i++) {
      dpb[i] = VK_NULL_HANDLE;
      dpb_memory[i] = VK_NULL_HANDLE;
      dpb_view[i] = VK_NULL_HANDLE;
   }

   if (skip != NULL) {
      vkn_test("bad-range", VKN_SKIP, "%s", skip);
      vkn_test("bad-stale-reference", VKN_SKIP, "%s", skip);
      vkn_test("bad-non-idr-i", VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      vkn_test("bad-range", VKN_SKIP, "the device is not this driver");
      vkn_test("bad-stale-reference", VKN_SKIP, "the device is not this driver");
      vkn_test("bad-non-idr-i", VKN_SKIP, "the device is not this driver");
      return;
   }

   cfg.name = "bad-1080p";
   cfg.width = 1920u;
   cfg.height = 1080u;
   cfg.frame_count = 8u;
   /* 两张单层的 DPB 图像，每个槽一张（下面按 1 层建）：分层写法会把槽号当成视图内的
    * 层号，而单层视图只有第 0 层，槽 1 的 baseArrayLayer 1 越出视图（baseArrayLayer
    * 相对图像视图，videocoding.adoc 的 VkVideoPictureResourceInfoKHR）。 */
   cfg.layered = false;

   why[0] = '\0';
   res = vkn_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test("bad-range", VKN_SKIP, "the H.264 encode profile is not reported (%s)",
               why);
      vkn_test("bad-stale-reference", VKN_SKIP, "the H.264 encode profile is not "
               "reported");
      vkn_test("bad-non-idr-i", VKN_SKIP, "the H.264 encode profile is not reported");
      return;
   }
   vkn_h264_units_ffmpeg(&units, cfg.width, cfg.height, false, 0u);
   vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);

   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
                        &src_fmt, why, sizeof(why)) != 0 ||
       vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                        &dpb_fmt, why, sizeof(why)) != 0) {
      vkn_test("bad-range", VKN_SKIP, "the video formats are not reported: %s", why);
      vkn_test("bad-stale-reference", VKN_SKIP, "the video formats are not reported");
      vkn_test("bad-non-idr-i", VKN_SKIP, "the video formats are not reported");
      return;
   }
   if (src_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM ||
       dpb_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM ||
       !pfn_vkCmdPipelineBarrier2 || !e->sync2_enabled) {
      vkn_test("bad-range", VKN_SKIP, "the device lacks NV12 video formats or "
               "synchronization2");
      vkn_test("bad-stale-reference", VKN_SKIP, "the device lacks NV12 video formats "
               "or synchronization2");
      vkn_test("bad-non-idr-i", VKN_SKIP, "the device lacks NV12 video formats or "
               "synchronization2");
      return;
   }
   why[0] = '\0';
   if (!vkn_feedback_layout(&caps.enc, &fb, why, sizeof(why))) {
      vkn_test("bad-range", VKN_SKIP, "%s", why);
      vkn_test("bad-stale-reference", VKN_SKIP, "%s", why);
      vkn_test("bad-non-idr-i", VKN_SKIP, "%s", why);
      return;
   }

   /* 计划：帧 0 IDR、帧 1 同是 IDR（范围只有 4096）、帧 2 IDR、帧 3 P（参考帧 0）、
    * 帧 4 P（也参考帧 0，即陈旧参考）、帧 5 IDR、帧 6 非 IDR 的 I、帧 7 IDR。 */
   memset(plans, 0, sizeof(plans));
   for (i = 0u; i < 8u; i++) {
      plans[i].ref_index = -1;
      plans[i].slot = 0;
   }
   plans[0].idr = true;
   plans[0].is_ref = true;
   plans[0].poc = 0u;
   plans[0].frame_num = 0u;
   plans[1] = plans[0];
   plans[2] = plans[0];
   /* 帧 0、1、2 是解码次序里相邻的三个 IDR：H.264 7.4.3 要求相邻两个 IDR 的
    * idr_pic_id 不同，这里与 -h264/-hevc 的 vkn_build_plans 一致地递增。帧 5、7 前面
    * 隔着非 IDR 的帧，不作为相邻 IDR 处理，留 0。 */
   plans[0].idr_id = 0u;
   plans[1].idr_id = 1u;
   plans[2].idr_id = 2u;
   plans[3].is_ref = true;
   plans[3].poc = 2u;
   plans[3].frame_num = 1u;
   plans[3].slot = 1;
   plans[3].ref_index = 0;
   plans[4].is_ref = true;
   plans[4].poc = 4u;
   plans[4].frame_num = 2u;
   plans[4].slot = 1;
   plans[4].ref_index = 0; /* 帧 0 的 (槽 0, POC 0)：会话的最近参考已是帧 3 的 (1, 2)。
                            * 与参考脚本 C 组第 3 帧有一处偏离：这里 setup 槽取 1，
                            * 脚本取 0。参考核对不看 setup 槽，只比参考槽的槽号、POC
                            * 与 FrameNum；本帧先落在 h264_ref_check 的
                            * RefPicList0[0] 一项（应用的参考槽与列表第一项同为 0，
                            * 会话记的是 1），h264_ref_matches 的次序是
                            * referenceSlotCount → pStdReferenceInfo →
                            * referenceSlotIndex → referencePicOrderCnt →
                            * referenceFrameNum，到不了这些项。两种 setup 槽写法给出
                            * 相同的拒绝字段与结论，故计划不改。保留 1 不只是结论相同：
                            * 本帧参考也取 0，若 setup 槽照脚本取 0，setup 与参考落在同一
                            * 槽，dpbFrameUseCount 会记成 2，触发
                            * VUID-vkCmdEncodeVideoKHR-dpbFrameUseCount-08221（每个槽的
                            * 引用次数必须 ≤ 1）；取 1 让应用输入本身合规。 */
   plans[5].idr = true;
   plans[5].is_ref = true;
   plans[5].poc = 0u;
   plans[5].frame_num = 0u;
   plans[5].slot = 0;
   plans[6].is_ref = false;
   plans[6].poc = 6u;
   plans[6].frame_num = 3u;
   plans[6].slot = -1;
   plans[7].idr = true;
   plans[7].is_ref = true;
   plans[7].poc = 0u;
   plans[7].frame_num = 0u;
   plans[7].slot = 0;

   why[0] = '\0';
   if (vkn_session_create(e, &chain.profile, (VkExtent2D){cfg.width, cfg.height}, 2u, 1u,
                          VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                          &caps.caps.stdHeaderVersion, &session, why, sizeof(why)) != 0) {
      vkn_test("bad-range", VKN_FAIL, "session: %s", why);
      vkn_test("bad-stale-reference", VKN_FAIL, "session: %s", why);
      vkn_test("bad-non-idr-i", VKN_FAIL, "session: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_params_create(e, session.session, &units.sps, &units.pps, &params, why,
                         sizeof(why)) != 0) {
      vkn_test("bad-range", VKN_FAIL, "parameters: %s", why);
      vkn_test("bad-stale-reference", VKN_FAIL, "parameters: %s", why);
      vkn_test("bad-non-idr-i", VKN_FAIL, "parameters: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_feedback_pool_create(e, &chain.profile, &fb, 8u, &query, why,
                                sizeof(why)) != 0) {
      vkn_test("bad-range", VKN_FAIL, "%s", why);
      vkn_test("bad-stale-reference", VKN_FAIL, "%s", why);
      vkn_test("bad-non-idr-i", VKN_FAIL, "%s", why);
      goto done;
   }

   {
      VkCommandPoolCreateInfo pinfo;

      memset(&pinfo, 0, sizeof(pinfo));
      pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      pinfo.queueFamilyIndex = e->graphics_family;
      res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &gfx_pool);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkCreateCommandPool(graphics) returned %d",
                  (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkCreateCommandPool(graphics) "
                  "returned %d", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkCreateCommandPool(graphics) returned %d",
                  (int)res);
         goto done;
      }
      pinfo.queueFamilyIndex = e->encode_family;
      res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &enc_pool);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkCreateCommandPool(encode) returned %d",
                  (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkCreateCommandPool(encode) "
                  "returned %d", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkCreateCommandPool(encode) returned %d",
                  (int)res);
         goto done;
      }
   }

   bitstream_range =
      ((VkDeviceSize)3u * cfg.width * cfg.height + 65536u + 7u) & ~(VkDeviceSize)7u;
   for (i = 0u; i < 8u; i++) {
      why[0] = '\0';
      if (vkn_buffer_create(e, &chain.profile, VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
                            bitstream_range, true, &bs[i], &bs_memory[i], &bs_map[i], why,
                            sizeof(why)) != 0) {
         vkn_test("bad-range", VKN_FAIL, "bitstream buffer %u: %s", (unsigned)i, why);
         vkn_test("bad-stale-reference", VKN_FAIL, "bitstream buffer %u: %s", (unsigned)i,
                  why);
         vkn_test("bad-non-idr-i", VKN_FAIL, "bitstream buffer %u: %s", (unsigned)i, why);
         goto done;
      }
   }

   why[0] = '\0';
   if (vkn_image_create(e, &chain.profile, src_fmt.format, src_fmt.imageCreateFlags,
                        VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                        (VkExtent2D){cfg.width, cfg.height}, 1u, &input, &input_memory,
                        &input_view, why, sizeof(why)) != 0) {
      vkn_test("bad-range", VKN_FAIL, "input image: %s", why);
      vkn_test("bad-stale-reference", VKN_FAIL, "input image: %s", why);
      vkn_test("bad-non-idr-i", VKN_FAIL, "input image: %s", why);
      goto done;
   }
   for (i = 0u; i < 2u; i++) {
      why[0] = '\0';
      if (vkn_image_create(e, &chain.profile, dpb_fmt.format, dpb_fmt.imageCreateFlags,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_DPB_BIT_KHR,
                           (VkExtent2D){cfg.width, cfg.height}, 1u, &dpb[i],
                           &dpb_memory[i], &dpb_view[i], why, sizeof(why)) != 0) {
         vkn_test("bad-range", VKN_FAIL, "DPB image %u: %s", (unsigned)i, why);
         vkn_test("bad-stale-reference", VKN_FAIL, "DPB image %u: %s", (unsigned)i, why);
         vkn_test("bad-non-idr-i", VKN_FAIL, "DPB image %u: %s", (unsigned)i, why);
         goto done;
      }
   }

   {
      const VkDeviceSize frame_bytes = (VkDeviceSize)cfg.width * cfg.height * 3u / 2u;
      VkCommandBuffer gfx_cmd;
      VkCommandBuffer enc_cmd;
      VkCommandBufferAllocateInfo cinfo;
      VkCommandBufferBeginInfo begin;
      VkSubmitInfo submit;
      VkFenceCreateInfo finfo;
      VkFence fence = VK_NULL_HANDLE;
      uint64_t results[8u * 4u];
      VknBadResult got[8];

      why[0] = '\0';
      if (vkn_buffer_create(e, NULL, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, frame_bytes, true,
                            &staging, &staging_memory, &staging_map, why,
                            sizeof(why)) != 0) {
         vkn_test("bad-range", VKN_FAIL, "staging buffer: %s", why);
         vkn_test("bad-stale-reference", VKN_FAIL, "staging buffer: %s", why);
         vkn_test("bad-non-idr-i", VKN_FAIL, "staging buffer: %s", why);
         goto done;
      }
      /* 带噪声的源画面：1080p 的 IDR 远大于帧 1 的 4096 字节范围（只有渐变与方块时
       * 一帧 IDR 只有约 473 字节，开发板实测，4096 字节装得下，测不到范围不够）。 */
      vkn_nv12_frame_rc((uint8_t *)staging_map, cfg.width, cfg.height, 0u);

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = gfx_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &gfx_cmd);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkAllocateCommandBuffers(graphics) returned %d",
                  (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkAllocateCommandBuffers(graphics) "
                  "returned %d", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkAllocateCommandBuffers(graphics) "
                  "returned %d", (int)res);
         goto done;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(gfx_cmd, &begin);
      vkn_record_upload(gfx_cmd, &input, 1u, staging, cfg.width, cfg.height,
                        e->graphics_family, e->encode_family);
      pfn_vkEndCommandBuffer(gfx_cmd);

      memset(&finfo, 0, sizeof(finfo));
      finfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      res = pfn_vkCreateFence(e->device, &finfo, NULL, &fence);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkCreateFence returned %d", (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkCreateFence returned %d", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkCreateFence returned %d", (int)res);
         goto done;
      }
      {
         VkSemaphoreCreateInfo sinfo;

         memset(&sinfo, 0, sizeof(sinfo));
         sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
         res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &semaphore);
         if (res != VK_SUCCESS) {
            vkn_test("bad-range", VKN_FAIL, "vkCreateSemaphore returned %d", (int)res);
            vkn_test("bad-stale-reference", VKN_FAIL, "vkCreateSemaphore returned %d",
                     (int)res);
            vkn_test("bad-non-idr-i", VKN_FAIL, "vkCreateSemaphore returned %d",
                     (int)res);
            pfn_vkDestroyFence(e->device, fence, NULL);
            goto done;
         }
      }
      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &gfx_cmd;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &semaphore;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &submit, VK_NULL_HANDLE);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkQueueSubmit(graphics) returned %d", (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkQueueSubmit(graphics) returned %d",
                  (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkQueueSubmit(graphics) returned %d",
                  (int)res);
         pfn_vkDestroyFence(e->device, fence, NULL);
         goto done;
      }

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = enc_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &enc_cmd);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "vkAllocateCommandBuffers(encode) returned %d",
                  (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "vkAllocateCommandBuffers(encode) "
                  "returned %d", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "vkAllocateCommandBuffers(encode) returned "
                  "%d", (int)res);
         pfn_vkDestroyFence(e->device, fence, NULL);
         goto done;
      }
      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(enc_cmd, &begin);
      vkn_record_prepare(enc_cmd, &input, 1u, dpb, 2u, 1u, true, e->graphics_family,
                         e->encode_family, query, 8u);
      for (i = 0u; i < 8u; i++) {
         if (!vkn_record_frame(enc_cmd, &cfg, i, &plans[i], plans, session.session, params,
                               input_view, dpb_view, bs[i],
                               i == 1u ? (VkDeviceSize)4096u : bitstream_range, query,
                               NULL, i == 6u, why, sizeof(why))) {
            pfn_vkEndCommandBuffer(enc_cmd);
            vkn_test("bad-range", VKN_FAIL, "%s", why);
            vkn_test("bad-stale-reference", VKN_FAIL, "%s", why);
            vkn_test("bad-non-idr-i", VKN_FAIL, "%s", why);
            pfn_vkDestroyFence(e->device, fence, NULL);
            goto done;
         }
      }
      pfn_vkEndCommandBuffer(enc_cmd);

      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &enc_cmd;
      submit.waitSemaphoreCount = 1u;
      submit.pWaitSemaphores = &semaphore;
      {
         static const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;

         submit.pWaitDstStageMask = &wait_stage;
      }
      res = pfn_vkQueueSubmit(e->enc_queue, 1u, &submit, fence);
      if (res == VK_SUCCESS)
         res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 4000000000ull);
      if (res != VK_SUCCESS) {
         vkn_test("bad-range", VKN_FAIL, "the encode batch did not complete (%d)",
                  (int)res);
         vkn_test("bad-stale-reference", VKN_FAIL, "the encode batch did not complete "
                  "(%d)", (int)res);
         vkn_test("bad-non-idr-i", VKN_FAIL, "the encode batch did not complete (%d)",
                  (int)res);
         pfn_vkDestroyFence(e->device, fence, NULL);
         goto done;
      }
      pfn_vkDestroyFence(e->device, fence, NULL);

      if (!vkn_read_feedback(e, query, 0u, 8u, fb.per_query, fb.slot_status, results,
                             VKN_COUNT_OF(results), why, sizeof(why))) {
         vkn_test("bad-range", VKN_FAIL, "%s", why);
         vkn_test("bad-stale-reference", VKN_FAIL, "%s", why);
         vkn_test("bad-non-idr-i", VKN_FAIL, "%s", why);
         goto done;
      }
      for (i = 0u; i < 8u; i++)
         vkn_bad_result(results, &fb, i, &got[i]);

      vkn_info("bad: statuses %d/%d/%d/%d/%d/%d/%d/%d bytes %llu/%llu/%llu/%llu/%llu/"
               "%llu/%llu/%llu",
               (int)got[0].status, (int)got[1].status, (int)got[2].status,
               (int)got[3].status, (int)got[4].status, (int)got[5].status,
               (int)got[6].status, (int)got[7].status,
               (unsigned long long)got[0].bytes, (unsigned long long)got[1].bytes,
               (unsigned long long)got[2].bytes, (unsigned long long)got[3].bytes,
               (unsigned long long)got[4].bytes, (unsigned long long)got[5].bytes,
               (unsigned long long)got[6].bytes, (unsigned long long)got[7].bytes);

      /* 一项：码流范围 4096 的 1080p IDR 回 INSUFFICIENT，其后 IDR 回 COMPLETE。帧 0
       * 与帧 1 是同一画面的 IDR，帧 0 的字节数必须大于 4096，否则这一范围装得下帧 1，
       * 测法本身不成立（同样判 FAIL，说明行写帧 0 的字节数）。 */
      {
         const int32_t insuff =
            (int32_t)VK_QUERY_RESULT_STATUS_INSUFFICIENT_BITSTREAM_BUFFER_RANGE_KHR;
         const bool undercut =
            got[0].status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
            got[0].bytes > 4096u;
         const bool ok = undercut && got[1].status == insuff &&
                         got[2].status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
                         got[2].bytes != 0u;

         vkn_test("bad-range", ok ? VKN_PASS : VKN_FAIL,
                  "range 4096 gave status %d (expected %d), the same IDR with a full "
                  "range took %llu bytes (status %d, must exceed 4096), the next IDR "
                  "gave %d with %llu bytes", (int)got[1].status, (int)insuff,
                  (unsigned long long)got[0].bytes, (int)got[0].status,
                  (int)got[2].status, (unsigned long long)got[2].bytes);
      }
      /* 二项：陈旧参考回 ERROR，其后 IDR 回 COMPLETE。 */
      {
         const bool ok = got[3].status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
                         got[4].status == (int32_t)VK_QUERY_RESULT_STATUS_ERROR_KHR &&
                         got[5].status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
                         got[5].bytes != 0u;

         vkn_test("bad-stale-reference", ok ? VKN_PASS : VKN_FAIL,
                  "the P with the stale reference gave status %d (expected -1), the "
                  "next IDR gave %d with %llu bytes", (int)got[4].status,
                  (int)got[5].status, (unsigned long long)got[5].bytes);
      }
      /* 三项：非 IDR 的 I 回 ERROR，其后 IDR 回 COMPLETE。 */
      {
         const bool ok = got[6].status == (int32_t)VK_QUERY_RESULT_STATUS_ERROR_KHR &&
                         got[7].status == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
                         got[7].bytes != 0u;

         vkn_test("bad-non-idr-i", ok ? VKN_PASS : VKN_FAIL,
                  "the non-IDR I picture gave status %d (expected -1), the next IDR "
                  "gave %d with %llu bytes", (int)got[6].status, (int)got[7].status,
                  (unsigned long long)got[7].bytes);
      }
   }

done:
   for (i = 0u; i < 8u; i++)
      vkn_buffer_destroy(e, &bs[i], &bs_memory[i], &bs_map[i]);
   vkn_image_destroy(e, &input, &input_memory, &input_view);
   for (i = 0u; i < 2u; i++)
      vkn_image_destroy(e, &dpb[i], &dpb_memory[i], &dpb_view[i]);
   vkn_buffer_destroy(e, &staging, &staging_memory, &staging_map);
   if (semaphore != VK_NULL_HANDLE)
      pfn_vkDestroySemaphore(e->device, semaphore, NULL);
   if (gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, gfx_pool, NULL);
   if (enc_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, enc_pool, NULL);
   if (query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, query, NULL);
   if (params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, params, NULL);
   vkn_session_destroy(e, &session);
}

/* --------------------------------------------------------------- */
/* 10f. -sync                                                       */
/* --------------------------------------------------------------- */

#define VKN_SYNC_FRAMES 100u

/* 建一条时间线信号量（初值 0，-sync 的"先提交等待、后信号"用它）。 */
static int
vkn_timeline_create(VknEnv *e, VkSemaphore *out, char *why, size_t cap)
{
   VkSemaphoreTypeCreateInfo type;
   VkSemaphoreCreateInfo info;
   VkResult res;

   memset(&type, 0, sizeof(type));
   type.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
   type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
   type.initialValue = 0u;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   info.pNext = &type;
   res = pfn_vkCreateSemaphore(e->device, &info, NULL, out);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateSemaphore(timeline) returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 主机等时间线到 value。超时回非 0。 */
static int
vkn_timeline_wait(VknEnv *e, VkSemaphore timeline, uint64_t value, uint64_t timeout)
{
   VkSemaphoreWaitInfo info;
   VkResult res;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO;
   info.semaphoreCount = 1u;
   info.pSemaphores = &timeline;
   info.pValues = &value;
   res = pfn_vkWaitSemaphores(e->device, &info, timeout);
   return res == VK_SUCCESS ? 0 : -1;
}

/* 主机的比较：两段长度相同的前 prefix 字节逐字节比，回不同字节的个数。 */
static uint32_t
vkn_compare_bytes(const uint8_t *a, const uint8_t *b, uint32_t n)
{
   uint32_t i;
   uint32_t diff = 0u;

   for (i = 0u; i < n; i++) {
      if (a[i] != b[i])
         diff++;
   }
   return diff;
}

/* -sync：码流缓冲建在非主机可见内存，3D 队列先填 0xFF；3D 队列写输入 → 编码队列编码
 * （二值信号量接回）→ 3D 队列把码流拷进主机可见缓冲（时间线信号量：先提交等待、
 * 后提交编码信号）；同一帧另编一份直接写进主机可见的码流缓冲，两份逐字节比较。
 * 100 帧，每帧 3 次提交（上传、拷贝、编码），逐帧等到底再走下一帧。 */
static void
vkn_test_sync(VknEnv *e)
{
   const char *skip = vkn_h264_group_skip(e);
   VknH264Caps caps;
   VknH264Units units;
   VknH264Chain chain;
   VknH264Config cfg;
   VknFramePlan plan;
   VknSession session;
   VkVideoSessionParametersKHR params = VK_NULL_HANDLE;
   VkVideoFormatPropertiesKHR src_fmt;
   VknFeedbackLayout fb;
   VkQueryPool query = VK_NULL_HANDLE;
   VkCommandPool gfx_pool = VK_NULL_HANDLE;
   VkCommandPool enc_pool = VK_NULL_HANDLE;
   VkSemaphore binary = VK_NULL_HANDLE;
   VkSemaphore timeline = VK_NULL_HANDLE;
   VkBuffer staging = VK_NULL_HANDLE;
   VkDeviceMemory staging_memory = VK_NULL_HANDLE;
   void *staging_map = NULL;
   VkBuffer bs_dev = VK_NULL_HANDLE;
   VkDeviceMemory bs_dev_memory = VK_NULL_HANDLE;
   void *bs_dev_map = NULL; /* 非主机可见，始终为空：只借 vkn_buffer_destroy 的入参 */
   VkBuffer bs_host = VK_NULL_HANDLE;
   VkDeviceMemory bs_host_memory = VK_NULL_HANDLE;
   void *bs_host_map = NULL;
   VkBuffer bs_copy = VK_NULL_HANDLE;
   VkDeviceMemory bs_copy_memory = VK_NULL_HANDLE;
   void *bs_copy_map = NULL;
   VkImage *inputs = NULL;
   VkDeviceMemory *input_memory = NULL;
   VkImageView *input_view = NULL;
   VkDeviceSize bitstream_range;
   const uint32_t frames = VKN_SYNC_FRAMES;
   char why[256];
   uint32_t checked = 0u;
   uint32_t diff_bytes = 0u;
   uint32_t i;
   VkResult res;

   memset(&cfg, 0, sizeof(cfg));
   memset(&session, 0, sizeof(session));
   if (skip != NULL) {
      vkn_test("sync", VKN_SKIP, "%s", skip);
      return;
   }
   if (e->foreign) {
      vkn_test("sync", VKN_SKIP, "the device is not this driver; the byte-for-byte "
               "comparison uses this driver's own encodes");
      return;
   }
   /* 本组在图形族提交上传与拷贝、在编码族提交编码，拷贝等的时间线值由后提交的
    * 编码信号。两族相同时这两个提交落在同一个队列里：先提交的拷贝要等后提交的
    * 编码给出的 t_enc，队列按提交次序执行，会自等自锁到 2 秒超时。开发板上是两个族；
    * 同族只记 SKIP 并说明，不报 FAIL。 */
   if (e->graphics_family == e->encode_family) {
      vkn_test("sync", VKN_SKIP, "the graphics and encode queue families are the same "
               "(%u); the copy would wait on the timeline value the later encode "
               "submitted to the same queue signals", (unsigned)e->graphics_family);
      return;
   }

   cfg.name = "sync";
   cfg.width = 640u;
   cfg.height = 480u;
   /* 全 IDR、无 DPB（会话内存报 1 个绑定），两份编码都从同一个输入图像来。 */
   cfg.frame_count = frames;
   cfg.intra_only = true;

   why[0] = '\0';
   res = vkn_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkn_test("sync", VKN_SKIP, "the H.264 encode profile is not reported (%s)", why);
      return;
   }
   vkn_h264_units_ffmpeg(&units, cfg.width, cfg.height, false, 0u);
   vkn_h264_chain(&chain, STD_VIDEO_H264_PROFILE_IDC_HIGH);

   if (!e->dev_timeline || pfn_vkWaitSemaphores == NULL ||
       pfn_vkGetSemaphoreCounterValue == NULL || pfn_vkCmdFillBuffer == NULL ||
       pfn_vkCmdCopyBuffer == NULL) {
      vkn_test("sync", VKN_SKIP, "timeline semaphores or the fill/copy/wait entry "
               "points are not available (timeline=%d wait=%d fill=%d copy=%d)",
               (int)e->dev_timeline, (int)(pfn_vkWaitSemaphores != NULL),
               (int)(pfn_vkCmdFillBuffer != NULL), (int)(pfn_vkCmdCopyBuffer != NULL));
      return;
   }
   why[0] = '\0';
   if (vkn_format_query(e, &chain.profile, 1u, VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR,
                        &src_fmt, why, sizeof(why)) != 0 ||
       src_fmt.format != VK_FORMAT_G8_B8R8_2PLANE_420_UNORM) {
      vkn_test("sync", VKN_SKIP, "the encode source format is not NV12: %s", why);
      return;
   }
   why[0] = '\0';
   if (!vkn_feedback_layout(&caps.enc, &fb, why, sizeof(why))) {
      vkn_test("sync", VKN_SKIP, "%s", why);
      return;
   }

   memset(&plan, 0, sizeof(plan));
   plan.idr = true;
   plan.is_ref = true;
   plan.slot = -1;
   plan.ref_index = -1;

   why[0] = '\0';
   if (vkn_session_create(e, &chain.profile, (VkExtent2D){cfg.width, cfg.height}, 0u, 0u,
                          VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                          &caps.caps.stdHeaderVersion, &session, why, sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "session: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_params_create(e, session.session, &units.sps, &units.pps, &params, why,
                         sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "parameters: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_feedback_pool_create(e, &chain.profile, &fb, frames * 2u, &query, why,
                                sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "%s", why);
      goto done;
   }

   {
      VkCommandPoolCreateInfo pinfo;

      memset(&pinfo, 0, sizeof(pinfo));
      pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      pinfo.queueFamilyIndex = e->graphics_family;
      res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &gfx_pool);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkCreateCommandPool(graphics) returned %d", (int)res);
         goto done;
      }
      pinfo.queueFamilyIndex = e->encode_family;
      res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &enc_pool);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkCreateCommandPool(encode) returned %d", (int)res);
         goto done;
      }
   }
   {
      VkSemaphoreCreateInfo sinfo;

      memset(&sinfo, 0, sizeof(sinfo));
      sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
      res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &binary);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkCreateSemaphore returned %d", (int)res);
         goto done;
      }
      why[0] = '\0';
      if (vkn_timeline_create(e, &timeline, why, sizeof(why)) != 0) {
         vkn_test("sync", VKN_FAIL, "%s", why);
         goto done;
      }
   }

   bitstream_range =
      ((VkDeviceSize)3u * cfg.width * cfg.height + 65536u + 7u) & ~(VkDeviceSize)7u;
   why[0] = '\0';
   if (vkn_buffer_create_shared(e, &chain.profile,
                                VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR |
                                   VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                                   VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                bitstream_range, false, &bs_dev, &bs_dev_memory, NULL,
                                why, sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "device bitstream buffer: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_buffer_create_shared(e, &chain.profile, VK_BUFFER_USAGE_VIDEO_ENCODE_DST_BIT_KHR,
                                bitstream_range, true, &bs_host, &bs_host_memory,
                                &bs_host_map, why, sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "host bitstream buffer: %s", why);
      goto done;
   }
   why[0] = '\0';
   if (vkn_buffer_create_shared(e, NULL, VK_BUFFER_USAGE_TRANSFER_DST_BIT, bitstream_range,
                                true, &bs_copy, &bs_copy_memory, &bs_copy_map, why,
                                sizeof(why)) != 0) {
      vkn_test("sync", VKN_FAIL, "copy buffer: %s", why);
      goto done;
   }
   {
      const VkDeviceSize frame_bytes = (VkDeviceSize)cfg.width * cfg.height * 3u / 2u;

      why[0] = '\0';
      if (vkn_buffer_create_shared(e, NULL, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, frame_bytes,
                                   true, &staging, &staging_memory, &staging_map, why,
                                   sizeof(why)) != 0) {
         vkn_test("sync", VKN_FAIL, "staging buffer: %s", why);
         goto done;
      }
   }

   inputs = (VkImage *)calloc(frames, sizeof(inputs[0]));
   input_memory = (VkDeviceMemory *)calloc(frames, sizeof(input_memory[0]));
   input_view = (VkImageView *)calloc(frames, sizeof(input_view[0]));
   if (inputs == NULL || input_memory == NULL || input_view == NULL) {
      vkn_test("sync", VKN_FAIL, "out of host memory for the input image arrays");
      goto done;
   }
   for (i = 0u; i < frames; i++) {
      why[0] = '\0';
      if (vkn_image_create(e, &chain.profile, src_fmt.format, src_fmt.imageCreateFlags,
                           VK_IMAGE_USAGE_VIDEO_ENCODE_SRC_BIT_KHR |
                              VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           (VkExtent2D){cfg.width, cfg.height}, 1u, &inputs[i],
                           &input_memory[i], &input_view[i], why, sizeof(why)) != 0) {
         vkn_test("sync", VKN_FAIL, "input image %u: %s", (unsigned)i, why);
         goto done;
      }
   }

   /* 逐帧：上传（先填 0xFF）→ 提交拷贝等待（时间线）→ 提交编码（信号时间线）→
    * 等栅栏与时间线 → 读反馈、逐字节比较。 */
   for (i = 0u; i < frames; i++) {
      VkCommandBuffer upload_cmd;
      VkCommandBuffer copy_cmd;
      VkCommandBuffer enc_cmd;
      VkCommandBufferAllocateInfo cinfo;
      VkCommandBufferBeginInfo begin;
      VkSubmitInfo submit;
      VkTimelineSemaphoreSubmitInfo ts;
      VkPipelineStageFlags wait_stage;
      VkFenceCreateInfo finfo;
      VkFence enc_fence = VK_NULL_HANDLE;
      VkFence copy_fence = VK_NULL_HANDLE;
      const uint64_t t_enc = 2ull * (uint64_t)i + 1ull;
      const uint64_t t_copy = t_enc + 1ull;
      const uint64_t zero_value = 0u;
      uint64_t results[2u * 4u];
      bool ok = true;

      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = gfx_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &upload_cmd);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto done;
      }
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &copy_cmd);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto done;
      }
      cinfo.commandPool = enc_pool;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &enc_cmd);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkAllocateCommandBuffers returned %d", (int)res);
         goto done;
      }

      vkn_nv12_frame((uint8_t *)staging_map, cfg.width, cfg.height, i);

      memset(&begin, 0, sizeof(begin));
      begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
      begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      pfn_vkBeginCommandBuffer(upload_cmd, &begin);
      /* 3D 队列把非主机可见的码流缓冲先填 0xFF。 */
      pfn_vkCmdFillBuffer(upload_cmd, bs_dev, 0u, bitstream_range, 0xFFu);
      vkn_record_upload(upload_cmd, &inputs[i], 1u, staging, cfg.width, cfg.height,
                        e->graphics_family, e->encode_family);
      pfn_vkEndCommandBuffer(upload_cmd);

      pfn_vkBeginCommandBuffer(copy_cmd, &begin);
      {
         VkBufferMemoryBarrier2 bar;
         VkDependencyInfo dep;

         memset(&dep, 0, sizeof(dep));
         dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
         memset(&bar, 0, sizeof(bar));
         bar.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
         bar.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
         bar.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT |
                             VK_ACCESS_2_VIDEO_ENCODE_WRITE_BIT_KHR;
         bar.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
         bar.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
         bar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
         bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
         bar.buffer = bs_dev;
         bar.offset = 0u;
         bar.size = VK_WHOLE_SIZE;
         dep.bufferMemoryBarrierCount = 1u;
         dep.pBufferMemoryBarriers = &bar;
         pfn_vkCmdPipelineBarrier2(copy_cmd, &dep);
      }
      {
         VkBufferCopy region;

         memset(&region, 0, sizeof(region));
         region.srcOffset = 0u;
         region.dstOffset = 0u;
         region.size = bitstream_range;
         pfn_vkCmdCopyBuffer(copy_cmd, bs_dev, bs_copy, 1u, &region);
      }
      pfn_vkEndCommandBuffer(copy_cmd);

      pfn_vkBeginCommandBuffer(enc_cmd, &begin);
      vkn_record_prepare(enc_cmd, &inputs[i], 1u, NULL, 0u, 1u, i == 0u,
                         e->graphics_family, e->encode_family, query, frames * 2u);
      /* 同一帧编两次：两份码流各用一条独立缓冲、每帧都从偏移 0 重写，片头必须逐位
       * 相同，逐字节比较才成立。H.264 7.4.3 的"相邻 IDR 的 idr_pic_id 不同"只在同一
       * 份码流内成立；本组每帧都是新的独立缓冲，按帧号取值即可（-h264/-hevc 的
       * vkn_build_plans 对同一份码流内的 IDR 递增计数）。 */
      plan.idr_id = (uint32_t)i;
      if (!vkn_record_frame(enc_cmd, &cfg, 2u * i, &plan, &plan, session.session, params,
                            input_view[i], NULL, bs_dev, bitstream_range, query, NULL,
                            false, why, sizeof(why)) ||
          !vkn_record_frame(enc_cmd, &cfg, 2u * i + 1u, &plan, &plan, session.session,
                            params, input_view[i], NULL, bs_host, bitstream_range, query,
                            NULL, false, why, sizeof(why))) {
         pfn_vkEndCommandBuffer(enc_cmd);
         vkn_test("sync", VKN_FAIL, "%s", why);
         goto done;
      }
      pfn_vkEndCommandBuffer(enc_cmd);

      memset(&finfo, 0, sizeof(finfo));
      finfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
      res = pfn_vkCreateFence(e->device, &finfo, NULL, &enc_fence);
      if (res == VK_SUCCESS)
         res = pfn_vkCreateFence(e->device, &finfo, NULL, &copy_fence);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkCreateFence returned %d", (int)res);
         if (enc_fence != VK_NULL_HANDLE)
            pfn_vkDestroyFence(e->device, enc_fence, NULL);
         goto done;
      }

      /* 上传：二值信号量交给编码队列。提交入口照 vkvdec 的 -sync 用 VkSubmitInfo，
       * 时间线的两个值走 VkTimelineSemaphoreSubmitInfo（与 VkSubmitInfo2 等价，但走
       * vkvdec 的 -sync 同一条路径）。 */
      memset(&submit, 0, sizeof(submit));
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &upload_cmd;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &binary;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &submit, VK_NULL_HANDLE);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkQueueSubmit(upload) returned %d", (int)res);
         pfn_vkDestroyFence(e->device, enc_fence, NULL);
         pfn_vkDestroyFence(e->device, copy_fence, NULL);
         goto done;
      }

      /* 拷贝先提交、等时间线 t_enc（"先提交等待"），编码随后提交并信号 t_enc。 */
      memset(&submit, 0, sizeof(submit));
      memset(&ts, 0, sizeof(ts));
      ts.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
      ts.waitSemaphoreValueCount = 1u;
      ts.pWaitSemaphoreValues = &t_enc;
      ts.signalSemaphoreValueCount = 1u;
      ts.pSignalSemaphoreValues = &t_copy;
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.pNext = &ts;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &copy_cmd;
      submit.waitSemaphoreCount = 1u;
      submit.pWaitSemaphores = &timeline;
      wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      submit.pWaitDstStageMask = &wait_stage;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &timeline;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &submit, copy_fence);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "vkQueueSubmit(copy) returned %d", (int)res);
         pfn_vkDestroyFence(e->device, enc_fence, NULL);
         pfn_vkDestroyFence(e->device, copy_fence, NULL);
         goto done;
      }

      /* 编码：等上传的二值信号量（时间线值对二值信号量忽略，填 0），信号 t_enc。 */
      memset(&submit, 0, sizeof(submit));
      memset(&ts, 0, sizeof(ts));
      ts.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
      ts.waitSemaphoreValueCount = 1u;
      ts.pWaitSemaphoreValues = &zero_value;
      ts.signalSemaphoreValueCount = 1u;
      ts.pSignalSemaphoreValues = &t_enc;
      submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      submit.pNext = &ts;
      submit.commandBufferCount = 1u;
      submit.pCommandBuffers = &enc_cmd;
      submit.waitSemaphoreCount = 1u;
      submit.pWaitSemaphores = &binary;
      wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      submit.pWaitDstStageMask = &wait_stage;
      submit.signalSemaphoreCount = 1u;
      submit.pSignalSemaphores = &timeline;
      res = pfn_vkQueueSubmit(e->enc_queue, 1u, &submit, enc_fence);

      if (res == VK_SUCCESS)
         res = pfn_vkWaitForFences(e->device, 1u, &enc_fence, VK_TRUE, 2000000000ull);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "frame %u: the encode did not complete (%d)",
                  (unsigned)i, (int)res);
         pfn_vkDestroyFence(e->device, enc_fence, NULL);
         pfn_vkDestroyFence(e->device, copy_fence, NULL);
         goto done;
      }
      if (vkn_timeline_wait(e, timeline, t_copy, 2000000000ull) != 0) {
         vkn_test("sync", VKN_FAIL, "frame %u: the timeline copy did not complete",
                  (unsigned)i);
         pfn_vkDestroyFence(e->device, enc_fence, NULL);
         pfn_vkDestroyFence(e->device, copy_fence, NULL);
         goto done;
      }
      res = pfn_vkWaitForFences(e->device, 1u, &copy_fence, VK_TRUE, 2000000000ull);
      if (res != VK_SUCCESS) {
         vkn_test("sync", VKN_FAIL, "frame %u: the copy fence did not signal (%d)",
                  (unsigned)i, (int)res);
         pfn_vkDestroyFence(e->device, enc_fence, NULL);
         pfn_vkDestroyFence(e->device, copy_fence, NULL);
         goto done;
      }
      pfn_vkDestroyFence(e->device, enc_fence, NULL);
      pfn_vkDestroyFence(e->device, copy_fence, NULL);

      if (!vkn_read_feedback(e, query, 2u * i, 2u, fb.per_query, fb.slot_status,
                             results, VKN_COUNT_OF(results), why, sizeof(why))) {
         vkn_test("sync", VKN_FAIL, "frame %u: %s", (unsigned)i, why);
         goto done;
      }
      {
         uint32_t q;
         uint64_t bytes[2];
         uint64_t offset[2];
         int32_t status[2];

         for (q = 0u; q < 2u; q++) {
            const uint32_t base = q * fb.per_query;

            status[q] = (int32_t)(uint32_t)results[base + fb.slot_status];
            bytes[q] = results[base + fb.slot_bytes];
            offset[q] = results[base + fb.slot_offset];
         }
         /* 与 -h264/-hevc 同口径：两帧都从码流缓冲的 0 起写（应用的
          * precedingExternallyEncodedBytes 是 0）。 */
         ok = status[0] == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
              status[1] == (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR &&
              offset[0] == 0u && offset[1] == 0u &&
              bytes[0] == bytes[1] && bytes[0] != 0u && bytes[0] <= bitstream_range;
         if (!ok) {
            vkn_info("frame %u: statuses %d/%d offsets %llu/%llu bytes %llu/%llu",
                     (unsigned)i, (int)status[0], (int)status[1],
                     (unsigned long long)offset[0], (unsigned long long)offset[1],
                     (unsigned long long)bytes[0], (unsigned long long)bytes[1]);
         } else {
            /* 拷贝到的设备码流与直接写主机可见缓冲的那一份逐字节比。 */
            diff_bytes += vkn_compare_bytes((const uint8_t *)bs_copy_map,
                                            (const uint8_t *)bs_host_map,
                                            (uint32_t)bytes[0]);
            checked++;
         }
      }
      if (!ok)
         diff_bytes++;

      {
         VkCommandBuffer gfx_cmds[2];

         gfx_cmds[0] = upload_cmd;
         gfx_cmds[1] = copy_cmd;
         pfn_vkFreeCommandBuffers(e->device, gfx_pool, 2u, gfx_cmds);
      }
      pfn_vkFreeCommandBuffers(e->device, enc_pool, 1u, &enc_cmd);
   }

   vkn_info("sync: %u frame(s) checked, %u byte(s) differ, bitstream range %llu bytes",
            (unsigned)checked, (unsigned)diff_bytes,
            (unsigned long long)bitstream_range);
   vkn_test("sync", (checked == frames && diff_bytes == 0u) ? VKN_PASS : VKN_FAIL,
            "frames=%u compared byte-for-byte, differs=%u", (unsigned)checked,
            (unsigned)diff_bytes);

done:
   if (inputs != NULL && input_memory != NULL && input_view != NULL) {
      for (i = 0u; i < frames; i++)
         vkn_image_destroy(e, &inputs[i], &input_memory[i], &input_view[i]);
   }
   free(input_view);
   free(input_memory);
   free(inputs);
   vkn_buffer_destroy(e, &bs_dev, &bs_dev_memory, &bs_dev_map);
   vkn_buffer_destroy(e, &bs_host, &bs_host_memory, &bs_host_map);
   vkn_buffer_destroy(e, &bs_copy, &bs_copy_memory, &bs_copy_map);
   vkn_buffer_destroy(e, &staging, &staging_memory, &staging_map);
   if (binary != VK_NULL_HANDLE)
      pfn_vkDestroySemaphore(e->device, binary, NULL);
   if (timeline != VK_NULL_HANDLE)
      pfn_vkDestroySemaphore(e->device, timeline, NULL);
   if (gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, gfx_pool, NULL);
   if (enc_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, enc_pool, NULL);
   if (query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, query, NULL);
   if (params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, params, NULL);
   vkn_session_destroy(e, &session);
}

/* --------------------------------------------------------------- */
/* 11. 主程序                                                       */
/* --------------------------------------------------------------- */

static void
vkn_usage(void)
{
   printf("usage: vkvenc [-caps] [-params] [-h264] [-hevc] [-rc] [-bad] [-sync] "
          "[-all] [-selftest] [-any] [-out <dir>]\n");
   printf("  -caps    enumerate the encode extensions, the video encode queue family, "
          "the H.264\n");
   printf("           and H.265 capabilities, video formats and quality levels\n");
   printf("  -params  build H.264 session parameters the way FFmpeg does (POC type 0 "
          "and 2),\n");
   printf("           get the encoded parameter sets back and parse them\n");
   printf("  -h264    encode 60 frames as H.264 with CQP 26: 640x480 and 1920x1080 "
          "(IDR\n");
   printf("           period 30), a run with alternating non-reference frames, a run "
          "with\n");
   printf("           maxDpbSlots 0 (session memory, all IDR) and a run with one DPB image\n");
   printf("           per slot; writes <name>.h264 and <name>.nv12 into -out\n");
   printf("  -hevc    the same six runs as H.265 (plus a 1366x768 run that exercises the\n");
   printf("           8-aligned size override: app 1366x768 -> pic 1368x768, conformance\n");
   printf("           right offset 1); writes <name>.hevc (VPS, SPS, PPS, then slices).\n");
   printf("           Two fixed-plan runs (hevc-ref-c, 3 frames, all COMPLETE; hevc-ref-f,\n");
   printf("           4 frames, the fourth rejected with ERROR) check the two-entry decoder\n");
   printf("           DPB from section 6 of the reference script and write no files\n");
   printf("  -rc      encode 1920x1080 at 30/1 (GOP and IDR period 30): CBR 4 Mbit/s\n");
   printf("           (H.264 and H.265) for 270 frames and VBR 4 average / 6 peak for 270\n");
   printf("           frames, all on a source with per-frame noise; the H.264 change run\n");
   printf("           encodes 270 frames at CBR 4 Mbit/s,\n");
   printf("           changes to 2 Mbit/s at frame 270 and encodes 270 more; the real\n");
   printf("           bitrates come from the feedback bytes; each CBR segment is judged\n");
   printf("           as a whole within +-10%% (threshold and 270-frame window from the\n");
   printf("           board test of docs/video/encode/rate-control/testing.md), the first\n");
   printf("           GOP of each change segment is printed and not judged; VBR's whole\n");
   printf("           270-frame bitrate must not exceed maxBitrate (same board test), its\n");
   printf("           error against averageBitrate, largest 1-second window and largest\n");
   printf("           frame are printed and not judged\n");
   printf("  -bad     a 4096-byte range for a 1080p IDR (expect INSUFFICIENT_BITSTREAM_\n");
   printf("           BUFFER_RANGE), a stale reference (expect ERROR) and a non-IDR I\n");
   printf("           picture (expect ERROR); one good IDR follows each of them\n");
   printf("  -sync    encode 100 frames twice: once into a non-host-visible bitstream\n");
   printf("           buffer (pre-filled with 0xFF by the 3D queue, copied into a\n");
   printf("           host-visible buffer through a timeline semaphore) and once directly\n");
   printf("           into a host-visible buffer; the two are compared byte for byte\n");
   printf("  -all     run -caps, -params, -h264, -hevc, -rc, -bad and -sync and print one\n");
   printf("           RESULT line\n");
   printf("  -selftest  run the data-only parser, conversion-table and override\n");
   printf("           expectation checks without opening Vulkan; when it is given with\n");
   printf("           other groups only the self test runs\n");
   printf("  -any     pick the first physical device instead of the one named "
          "Mali/RK3588\n");
   printf("  -out     directory for the bitstreams and the source pictures\n");
   printf("The default without a group is -caps.\n");
}

int
main(int argc, char **argv)
{
   bool want_caps = false;
   bool want_params = false;
   bool want_h264 = false;
   bool want_hevc = false;
   bool want_rc = false;
   bool want_bad = false;
   bool want_sync = false;
   bool want_selftest = false;
   bool any = false;
   const char *out_dir = NULL;
   VknEnv env;
   char why[256];
   int i;
   int rc = 0;

   for (i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-caps") == 0) {
         want_caps = true;
      } else if (strcmp(argv[i], "-params") == 0) {
         want_params = true;
      } else if (strcmp(argv[i], "-h264") == 0) {
         want_h264 = true;
      } else if (strcmp(argv[i], "-hevc") == 0) {
         want_hevc = true;
      } else if (strcmp(argv[i], "-rc") == 0) {
         want_rc = true;
      } else if (strcmp(argv[i], "-bad") == 0) {
         want_bad = true;
      } else if (strcmp(argv[i], "-sync") == 0) {
         want_sync = true;
      } else if (strcmp(argv[i], "-all") == 0) {
         want_caps = true;
         want_params = true;
         want_h264 = true;
         want_hevc = true;
         want_rc = true;
         want_bad = true;
         want_sync = true;
      } else if (strcmp(argv[i], "-selftest") == 0) {
         want_selftest = true;
      } else if (strcmp(argv[i], "-any") == 0) {
         any = true;
      } else if (strcmp(argv[i], "-out") == 0) {
         if (i + 1 >= argc) {
            vkn_usage();
            return 2;
         }
         out_dir = argv[++i];
      } else {
         vkn_usage();
         return 2;
      }
   }
   /* -selftest 与其它组同给时只运行自检（README 与 usage 写明）。 */
   if (want_selftest) {
      vkn_selfcheck();
      vkn_selfcheck_overrides();
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return g_fail != 0u ? 1 : 0;
   }
   if (!want_caps && !want_params && !want_h264 && !want_hevc && !want_rc && !want_bad &&
       !want_sync)
      want_caps = true;

   memset(&env, 0, sizeof(env));
   env.graphics_family = VKN_NO_FAMILY;
   env.encode_family = VKN_NO_FAMILY;

   if (vkn_loader_open() != 0) {
      vkn_test("loader", VKN_FAIL, "vulkan-1.dll could not be loaded");
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 1;
   }
   why[0] = '\0';
   if (vkn_instance_open(&env, why, sizeof(why)) != 0) {
      vkn_test("instance", VKN_FAIL, "%s", why);
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 1;
   }
   why[0] = '\0';
   if (vkn_physical_open(&env, any, why, sizeof(why)) != 0) {
      vkn_test("physical-device", VKN_SKIP, "%s", why);
      vkn_env_close(&env);
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 0;
   }
   vkn_info("selected device: \"%s\" api %u.%u graphics family %u encode family %u",
            env.device_name, (unsigned)VK_VERSION_MAJOR(env.api_version),
            (unsigned)VK_VERSION_MINOR(env.api_version),
            env.graphics_family == VKN_NO_FAMILY ? 0xFFFFFFFFu : env.graphics_family,
            env.encode_family == VKN_NO_FAMILY ? 0xFFFFFFFFu : env.encode_family);

   if (want_caps)
      vkn_test_caps(&env);

   if (want_params || want_h264 || want_hevc || want_rc || want_bad || want_sync) {
      why[0] = '\0';
      if (vkn_device_open(&env, why, sizeof(why)) != 0) {
         /* 板上建不起设备是驱动缺陷，不能记 SKIP（那会把故障报成"不适用"）。
          * 外卡建不起来只说明它自己的情况，仍然记 SKIP。 */
         if (env.foreign)
            vkn_test("device", VKN_SKIP, "the device is not this driver; it could not "
                     "be created: %s", why);
         else
            vkn_test("device", VKN_FAIL, "%s", why);
         vkn_info("the device could not be created: %s", why);
      }
      if (out_dir != NULL)
         (void)_mkdir(out_dir);
      if (want_params) {
         const char *skip = vkn_h264_group_skip(&env);

         if (skip != NULL) {
            vkn_test("params-poc0", VKN_SKIP, "%s", skip);
            vkn_test("params-poc2", VKN_SKIP, "%s", skip);
         } else if (env.foreign) {
            vkn_test("params-poc0", VKN_SKIP, "the device is not this driver; the "
                     "parameter set overrides are compared only on this driver");
            vkn_test("params-poc2", VKN_SKIP, "the device is not this driver; the "
                     "parameter set overrides are compared only on this driver");
         } else {
            vkn_params_group(&env, true);
            vkn_params_group(&env, false);
         }
      }
      if (want_h264)
         vkn_test_h264(&env, out_dir);
      if (want_hevc)
         vkn_test_hevc(&env, out_dir);
      if (want_rc)
         vkn_test_rc(&env);
      if (want_bad)
         vkn_test_bad(&env);
      if (want_sync)
         vkn_test_sync(&env);
   }

   vkn_env_close(&env);
   printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
   if (g_fail != 0u)
      rc = 1;
   return rc;
}
