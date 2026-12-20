/*
 * gpu-win/mesa/tests/vkvdec/vkvdec.c：Vulkan 视频解码探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VKV
 *
 * 用途：在离屏、无窗口的条件下核对本驱动的 Vulkan 视频解码接口。程序运行时
 * LoadLibraryW("vulkan-1.dll") 取入口，不链接加载器；缺省按适配器名（含 "Mali"
 * 或 "RK3588"）选本驱动，-any 选枚举到的第一台设备（电脑上用独立显卡核对程序
 * 自身的枚举与报告）。
 *
 * 本文件实现九项：-caps（扩展、队列族、四种格式的能力与视频格式）、-sync（时间
 * 线先等后信、二值信号量、队列与设备等待、空提交、事件、查询状态的成功与片
 * 偏移越界）、-h264、-h265、-vp9、-av1（用 vdecprobe 内置向量解码并逐帧比对摘要）、
 * -p010（三种格式的 10 位段按 10 位平面格式解）、-bad（截断、片偏移越界与缺参考
 * 的查询状态）、-multi（两个会话交替提交），以及把以上各组串起来运行的 -all。
 *
 * 码流与参照来源：vdecprobe 的向量头（H.264 的 vdecprobe_vectors.h、HEVC 的
 * vdecprobe_hevc_vectors.h、VP9 的 vdecprobe_vp9_vectors.h、AV1 的
 * vdecprobe_av1_vectors.h）与解析头（vdecprobe_h264.h、vdecprobe_hevc.h、
 * vdecprobe_vp9.h、vdecprobe_av1.h）。本程序只包含这些头，不修改也不编译
 * vdecprobe 的源文件。StdVideo 结构由本程序按各规范的语法元素从解析结果填写，
 * 不经 DXVA 结构；逐帧摘要的口径与向量头注明的相同：H.264、H.265、VP9 对裁剪后
 * 的亮度行与色度行依次算 CRC32（多项式 0xEDB88320，初值与结尾取反；10 位按 P010
 * 的 16 位小端字节），AV1 按 Y、U、V 三个平面的可见区算 MD5（10 位每样本 2 字节
 * 小端）。10 位图像按本包的设计用 G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16，
 * 算摘要时把 10 位样值分别换成向量头要求的排法。
 *
 * 绘制：本程序不建窗口、不绘制任何内容，屏幕上没有可见画面。
 *
 * 输出：每项一行 "TEST <名> PASS|FAIL|SKIP <说明>"，末行 "RESULT pass=<n>
 * fail=<n> skip=<n>"；所有字符串为英文，便于经 ssh 传回。
 */

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN 1
#endif
#ifndef NOMINMAX
#define NOMINMAX 1
#endif
#define VK_NO_PROTOTYPES 1

#include <windows.h>

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

/* vdecprobe 的头：四份向量（码流与逐帧摘要）与四种格式的解析。 */
#include "vdecprobe_av1.h"
#include "vdecprobe_av1_vectors.h"
#include "vdecprobe_h264.h"
#include "vdecprobe_hevc.h"
#include "vdecprobe_hevc_vectors.h"
#include "vdecprobe_vectors.h"
#include "vdecprobe_vp9.h"
#include "vdecprobe_vp9_vectors.h"

#define VKV_COUNT_OF(a) (sizeof(a) / sizeof((a)[0]))
#define VKV_MAX_FRAMES 32
#define VKV_MAX_REFS 16
#define VKV_NO_FAMILY 0xFFFFFFFFu
#define VKV_SYNC_ROUNDS 100

/* ------------------------------------------------------------------ */
/* 1. 测试结果的计数与打印                                              */
/* ------------------------------------------------------------------ */

enum {
   VKV_FAIL = 0,
   VKV_PASS = 1,
   VKV_SKIP = 2
};

static unsigned g_pass;
static unsigned g_fail;
static unsigned g_skip;

/* 一行 TEST。说明串是英文；没有说明时不打印那一格。 */
static void
vkv_test(const char *name, int status, const char *fmt, ...)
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
          status == VKV_PASS ? "PASS" : (status == VKV_SKIP ? "SKIP" : "FAIL"),
          detail[0] != '\0' ? " " : "", detail);
   fflush(stdout);

   if (status == VKV_PASS)
      g_pass++;
   else if (status == VKV_SKIP)
      g_skip++;
   else
      g_fail++;
}

static void
vkv_info(const char *fmt, ...)
{
   va_list ap;

   printf("info: ");
   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
   printf("\n");
   fflush(stdout);
}

/* ------------------------------------------------------------------ */
/* 2. Vulkan 入口：运行时加载加载器，全部函数经 vkGetInstanceProcAddr / */
/*    vkGetDeviceProcAddr 取（VK_NO_PROTOTYPES）                       */
/* ------------------------------------------------------------------ */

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
static PFN_vkCmdDecodeVideoKHR pfn_vkCmdDecodeVideoKHR;
static PFN_vkCmdPipelineBarrier2 pfn_vkCmdPipelineBarrier2;
static PFN_vkCmdCopyImageToBuffer pfn_vkCmdCopyImageToBuffer;
static PFN_vkCmdBeginQuery pfn_vkCmdBeginQuery;
static PFN_vkCmdEndQuery pfn_vkCmdEndQuery;
static PFN_vkCmdResetQueryPool pfn_vkCmdResetQueryPool;
static PFN_vkCmdSetEvent pfn_vkCmdSetEvent;
static PFN_vkCmdResetEvent pfn_vkCmdResetEvent;

static PFN_vkCreateFence pfn_vkCreateFence;
static PFN_vkDestroyFence pfn_vkDestroyFence;
static PFN_vkWaitForFences pfn_vkWaitForFences;
static PFN_vkResetFences pfn_vkResetFences;
static PFN_vkCreateSemaphore pfn_vkCreateSemaphore;
static PFN_vkDestroySemaphore pfn_vkDestroySemaphore;
static PFN_vkGetSemaphoreCounterValue pfn_vkGetSemaphoreCounterValue;
static PFN_vkWaitSemaphores pfn_vkWaitSemaphores;
static PFN_vkCreateQueryPool pfn_vkCreateQueryPool;
static PFN_vkDestroyQueryPool pfn_vkDestroyQueryPool;
static PFN_vkGetQueryPoolResults pfn_vkGetQueryPoolResults;
static PFN_vkCreateEvent pfn_vkCreateEvent;
static PFN_vkDestroyEvent pfn_vkDestroyEvent;
static PFN_vkSetEvent pfn_vkSetEvent;
static PFN_vkResetEvent pfn_vkResetEvent;
static PFN_vkGetEventStatus pfn_vkGetEventStatus;

#define VKV_LOAD_INST(name)                                                    \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetInstanceProcAddr(e->instance, #name)
#define VKV_LOAD_DEV(name)                                                     \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetDeviceProcAddr(e->device, #name)
#define VKV_GLOBAL(name)                                                       \
   pfn_##name = (PFN_##name)(void *)pfn_vkGetInstanceProcAddr(NULL, #name)

/* ------------------------------------------------------------------ */
/* 3. 环境：实例、选中的物理设备、扩展、队列族与设备                    */
/* ------------------------------------------------------------------ */

typedef struct {
   VkInstance instance;
   VkPhysicalDevice phys;
   char device_name[256];
   uint32_t api_version;
   VkPhysicalDeviceMemoryProperties mem;

   uint32_t graphics_family;
   uint32_t video_family;
   bool has_video_family;
   bool has_video_h264;

   bool foreign; /* -any 选到了本驱动以外的设备：不判它的实现细节 */
   bool inst_video_queue;
   bool inst_props2;

   bool dev_video_queue;
   bool dev_video_decode_queue;
   bool dev_video_decode_h264;
   bool dev_maint1;
   bool dev_maint2;
   bool dev_sync2;
   bool dev_timeline;

   bool device_created;
   VkDevice device;
   VkQueue gfx_queue;
   VkQueue video_queue;
   bool sync2_enabled;
   bool timeline_enabled;
} VkvEnv;

/* 不区分大小写的子串判断（适配器名里挑 Mali 与 RK3588）。 */
static bool
vkv_contains_ci(const char *hay, const char *needle)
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
vkv_ext_list_has(const VkExtensionProperties *props, uint32_t count, const char *name)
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
vkv_loader_open(void)
{
   HMODULE lib;
   FARPROC proc;

   lib = LoadLibraryW(L"vulkan-1.dll");
   if (lib == NULL) {
      vkv_info("loader: LoadLibraryW(vulkan-1.dll) failed, GetLastError %lu",
               (unsigned long)GetLastError());
      return -1;
   }
   proc = GetProcAddress(lib, "vkGetInstanceProcAddr");
   if (proc == NULL) {
      vkv_info("loader: GetProcAddress(vkGetInstanceProcAddr) failed");
      return -1;
   }
   pfn_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)proc;
   VKV_GLOBAL(vkEnumerateInstanceVersion);
   VKV_GLOBAL(vkEnumerateInstanceExtensionProperties);
   VKV_GLOBAL(vkCreateInstance);
   if (pfn_vkCreateInstance == NULL || pfn_vkEnumerateInstanceExtensionProperties == NULL) {
      vkv_info("loader: global entry points missing");
      return -1;
   }
   return 0;
}

/* 建实例并取实例级入口。回 0 成功。 */
static int
vkv_instance_open(VkvEnv *e, char *why, size_t cap)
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
   app.pApplicationName = "vkvdec";
   app.applicationVersion = 1u;
   app.pEngineName = "vkvdec";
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

   e->inst_video_queue = vkv_ext_list_has(ext, count, VK_KHR_VIDEO_QUEUE_EXTENSION_NAME);
   e->inst_props2 = vkv_ext_list_has(ext, count, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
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

   VKV_LOAD_INST(vkDestroyInstance);
   VKV_LOAD_INST(vkGetDeviceProcAddr);
   VKV_LOAD_INST(vkEnumeratePhysicalDevices);
   VKV_LOAD_INST(vkGetPhysicalDeviceProperties);
   VKV_LOAD_INST(vkGetPhysicalDeviceFeatures2);
   VKV_LOAD_INST(vkGetPhysicalDeviceQueueFamilyProperties);
   VKV_LOAD_INST(vkGetPhysicalDeviceQueueFamilyProperties2);
   VKV_LOAD_INST(vkGetPhysicalDeviceMemoryProperties);
   VKV_LOAD_INST(vkEnumerateDeviceExtensionProperties);
   VKV_LOAD_INST(vkGetPhysicalDeviceVideoCapabilitiesKHR);
   VKV_LOAD_INST(vkGetPhysicalDeviceVideoFormatPropertiesKHR);
   VKV_LOAD_INST(vkCreateDevice);

   if (pfn_vkDestroyInstance == NULL || pfn_vkGetDeviceProcAddr == NULL ||
       pfn_vkEnumeratePhysicalDevices == NULL || pfn_vkGetPhysicalDeviceProperties == NULL ||
       pfn_vkGetPhysicalDeviceMemoryProperties == NULL ||
       pfn_vkEnumerateDeviceExtensionProperties == NULL) {
      snprintf(why, cap, "instance entry points are missing");
      return -1;
   }
   return 0;
}

/* 按 -any 或适配器名选一台物理设备，并收集扩展与队列族。 */
static int
vkv_physical_open(VkvEnv *e, bool any, char *why, size_t cap)
{
   uint32_t count = 0u;
   VkPhysicalDevice *devices = NULL;
   VkResult res;
   uint32_t i;
   uint32_t chosen = VKV_NO_FAMILY;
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
      vkv_info("device %u: \"%s\" api %u.%u vendor 0x%x", (unsigned)i, props.deviceName,
               (unsigned)VK_VERSION_MAJOR(props.apiVersion),
               (unsigned)VK_VERSION_MINOR(props.apiVersion), (unsigned)props.vendorID);
      if (chosen == VKV_NO_FAMILY) {
         if (any || vkv_contains_ci(props.deviceName, "Mali") ||
             vkv_contains_ci(props.deviceName, "RK3588"))
            chosen = i;
      }
   }

   if (chosen == VKV_NO_FAMILY) {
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
   e->foreign = any && !vkv_contains_ci(e->device_name, "Mali") &&
                !vkv_contains_ci(e->device_name, "RK3588");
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
   e->dev_video_queue = vkv_ext_list_has(ext, ext_count, VK_KHR_VIDEO_QUEUE_EXTENSION_NAME);
   e->dev_video_decode_queue = vkv_ext_list_has(ext, ext_count, VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME);
   e->dev_video_decode_h264 = vkv_ext_list_has(ext, ext_count, VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME);
   e->dev_maint1 = vkv_ext_list_has(ext, ext_count, VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME);
   e->dev_maint2 = vkv_ext_list_has(ext, ext_count, VK_KHR_VIDEO_MAINTENANCE_2_EXTENSION_NAME);
   e->dev_sync2 = vkv_ext_list_has(ext, ext_count, VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME);
   e->dev_timeline = vkv_ext_list_has(ext, ext_count, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
   free(ext);

   /* 队列族：图形族取第一条带 GRAPHICS 的；视频族取第一条带 VIDEO_DECODE 且报出
    * H.264 解码操作的。没有 properties2 时按队列标志判视频族，H.264 假定成立。 */
   e->graphics_family = VKV_NO_FAMILY;
   e->video_family = VKV_NO_FAMILY;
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

               vkv_info("queue family %u: flags 0x%x count %u videoOps 0x%x queryStatus %u",
                        (unsigned)i, (unsigned)p->queueFlags, (unsigned)p->queueCount,
                        (unsigned)ops, (unsigned)qs[i].queryResultStatusSupport);
               if (e->graphics_family == VKV_NO_FAMILY &&
                   (p->queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u)
                  e->graphics_family = i;
               if (e->video_family == VKV_NO_FAMILY &&
                   (p->queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) != 0u) {
                  e->video_family = i;
                  e->has_video_family = true;
                  e->has_video_h264 =
                     (ops & VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR) != 0u;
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
            if (e->graphics_family == VKV_NO_FAMILY &&
                (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0u)
               e->graphics_family = i;
            if (e->video_family == VKV_NO_FAMILY &&
                (fams[i].queueFlags & VK_QUEUE_VIDEO_DECODE_BIT_KHR) != 0u) {
               e->video_family = i;
               e->has_video_family = true;
               e->has_video_h264 = true;
            }
         }
         free(fams);
      }
   }

   if (!e->has_video_family)
      e->has_video_h264 = false;
   return 0;
}

/* 特性链的追加：pNext 都是 void*，这里按 VkBaseOutStructure 串起来。 */
static void
vkv_chain_append(VkBaseOutStructure **tail, VkBaseOutStructure *add)
{
   (*tail)->pNext = add;
   *tail = add;
}

/* 建设备并取设备级入口。视频扩展、同步 2 与时间线按设备报出的能力打开。 */
static int
vkv_device_open(VkvEnv *e, char *why, size_t cap)
{
   VkPhysicalDeviceVulkan12Features f12;
   VkPhysicalDeviceTimelineSemaphoreFeaturesKHR ts;
   VkPhysicalDeviceSynchronization2Features fs2;
   VkPhysicalDeviceVideoMaintenance1FeaturesKHR fm1;
   VkPhysicalDeviceVideoMaintenance2FeaturesKHR fm2;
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

   memset(&f12, 0, sizeof(f12));
   memset(&ts, 0, sizeof(ts));
   memset(&fs2, 0, sizeof(fs2));
   memset(&fm1, 0, sizeof(fm1));
   memset(&fm2, 0, sizeof(fm2));
   memset(&f2, 0, sizeof(f2));
   f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
   ts.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR;
   fs2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES;
   fm1.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_1_FEATURES_KHR;
   fm2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_MAINTENANCE_2_FEATURES_KHR;
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

   if (pfn_vkGetPhysicalDeviceFeatures2 == NULL || e->api_version < VK_API_VERSION_1_1) {
      snprintf(why, cap, "vkGetPhysicalDeviceFeatures2 is not available on api %u.%u",
               (unsigned)VK_VERSION_MAJOR(e->api_version),
               (unsigned)VK_VERSION_MINOR(e->api_version));
      return -1;
   }

   tail = (VkBaseOutStructure *)&f2;
   if (e->api_version >= VK_API_VERSION_1_2)
      vkv_chain_append(&tail, (VkBaseOutStructure *)&f12);
   else if (e->dev_timeline)
      vkv_chain_append(&tail, (VkBaseOutStructure *)&ts);
   if (e->dev_sync2 || e->api_version >= VK_API_VERSION_1_3)
      vkv_chain_append(&tail, (VkBaseOutStructure *)&fs2);
   if (e->dev_maint1)
      vkv_chain_append(&tail, (VkBaseOutStructure *)&fm1);
   if (e->dev_maint2)
      vkv_chain_append(&tail, (VkBaseOutStructure *)&fm2);
   pfn_vkGetPhysicalDeviceFeatures2(e->phys, &f2);

   if (e->api_version >= VK_API_VERSION_1_2)
      e->timeline_enabled = f12.timelineSemaphore != 0u;
   else
      e->timeline_enabled = ts.timelineSemaphore != 0u;
   e->sync2_enabled = fs2.synchronization2 != 0u;

   /* 有的驱动把 VK_KHR_video_queue 当设备扩展报出（PC 上的 NVIDIA 如此），实例扩展
    * 列表里没有它；设备扩展里有它时一并打开，否则会话等入口取不到。 */
   if (e->dev_video_queue)
      exts[ext_count++] = VK_KHR_VIDEO_QUEUE_EXTENSION_NAME;
   if (e->dev_video_decode_queue)
      exts[ext_count++] = VK_KHR_VIDEO_DECODE_QUEUE_EXTENSION_NAME;
   if (e->dev_video_decode_h264)
      exts[ext_count++] = VK_KHR_VIDEO_DECODE_H264_EXTENSION_NAME;
   if (e->dev_maint1)
      exts[ext_count++] = VK_KHR_VIDEO_MAINTENANCE_1_EXTENSION_NAME;
   if (e->dev_maint2)
      exts[ext_count++] = VK_KHR_VIDEO_MAINTENANCE_2_EXTENSION_NAME;
   if (e->dev_sync2 && e->api_version < VK_API_VERSION_1_3)
      exts[ext_count++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
   if (e->dev_timeline && e->api_version < VK_API_VERSION_1_2)
      exts[ext_count++] = VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;

   pfn_vkGetPhysicalDeviceQueueFamilyProperties(e->phys, &fam_count, fams);
   if (fam_count > VKV_COUNT_OF(fams))
      fam_count = (uint32_t)VKV_COUNT_OF(fams);

   if (e->graphics_family != VKV_NO_FAMILY && e->graphics_family < fam_count &&
       fams[e->graphics_family].queueCount != 0u) {
      memset(&queues[queue_count], 0, sizeof(queues[queue_count]));
      queues[queue_count].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queues[queue_count].queueFamilyIndex = e->graphics_family;
      queues[queue_count].queueCount = 1u;
      queues[queue_count].pQueuePriorities = &priority;
      queue_count++;
   }
   if (e->has_video_family && e->video_family < fam_count &&
       fams[e->video_family].queueCount != 0u && e->video_family != e->graphics_family) {
      memset(&queues[queue_count], 0, sizeof(queues[queue_count]));
      queues[queue_count].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
      queues[queue_count].queueFamilyIndex = e->video_family;
      queues[queue_count].queueCount = 1u;
      queues[queue_count].pQueuePriorities = &priority;
      queue_count++;
   }
   if (queue_count == 0u) {
      snprintf(why, cap, "no graphics or video decode queue family on this device");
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

   VKV_LOAD_DEV(vkDestroyDevice);
   VKV_LOAD_DEV(vkGetDeviceQueue);
   VKV_LOAD_DEV(vkQueueSubmit);
   VKV_LOAD_DEV(vkQueueWaitIdle);
   VKV_LOAD_DEV(vkDeviceWaitIdle);
   VKV_LOAD_DEV(vkCreateVideoSessionKHR);
   VKV_LOAD_DEV(vkDestroyVideoSessionKHR);
   VKV_LOAD_DEV(vkGetVideoSessionMemoryRequirementsKHR);
   VKV_LOAD_DEV(vkBindVideoSessionMemoryKHR);
   VKV_LOAD_DEV(vkCreateVideoSessionParametersKHR);
   VKV_LOAD_DEV(vkDestroyVideoSessionParametersKHR);
   VKV_LOAD_DEV(vkCreateBuffer);
   VKV_LOAD_DEV(vkDestroyBuffer);
   VKV_LOAD_DEV(vkGetBufferMemoryRequirements);
   VKV_LOAD_DEV(vkBindBufferMemory);
   VKV_LOAD_DEV(vkCreateImage);
   VKV_LOAD_DEV(vkDestroyImage);
   VKV_LOAD_DEV(vkGetImageMemoryRequirements);
   VKV_LOAD_DEV(vkBindImageMemory);
   VKV_LOAD_DEV(vkCreateImageView);
   VKV_LOAD_DEV(vkDestroyImageView);
   VKV_LOAD_DEV(vkAllocateMemory);
   VKV_LOAD_DEV(vkFreeMemory);
   VKV_LOAD_DEV(vkMapMemory);
   VKV_LOAD_DEV(vkUnmapMemory);
   VKV_LOAD_DEV(vkCreateCommandPool);
   VKV_LOAD_DEV(vkDestroyCommandPool);
   VKV_LOAD_DEV(vkAllocateCommandBuffers);
   VKV_LOAD_DEV(vkFreeCommandBuffers);
   VKV_LOAD_DEV(vkBeginCommandBuffer);
   VKV_LOAD_DEV(vkEndCommandBuffer);
   VKV_LOAD_DEV(vkCmdBeginVideoCodingKHR);
   VKV_LOAD_DEV(vkCmdEndVideoCodingKHR);
   VKV_LOAD_DEV(vkCmdControlVideoCodingKHR);
   VKV_LOAD_DEV(vkCmdDecodeVideoKHR);
   VKV_LOAD_DEV(vkCmdPipelineBarrier2);
   VKV_LOAD_DEV(vkCmdCopyImageToBuffer);
   VKV_LOAD_DEV(vkCmdBeginQuery);
   VKV_LOAD_DEV(vkCmdEndQuery);
   VKV_LOAD_DEV(vkCmdResetQueryPool);
   VKV_LOAD_DEV(vkCmdSetEvent);
   VKV_LOAD_DEV(vkCmdResetEvent);
   VKV_LOAD_DEV(vkCreateFence);
   VKV_LOAD_DEV(vkDestroyFence);
   VKV_LOAD_DEV(vkWaitForFences);
   VKV_LOAD_DEV(vkResetFences);
   VKV_LOAD_DEV(vkCreateSemaphore);
   VKV_LOAD_DEV(vkDestroySemaphore);
   VKV_LOAD_DEV(vkGetSemaphoreCounterValue);
   VKV_LOAD_DEV(vkWaitSemaphores);
   VKV_LOAD_DEV(vkCreateQueryPool);
   VKV_LOAD_DEV(vkDestroyQueryPool);
   VKV_LOAD_DEV(vkGetQueryPoolResults);
   VKV_LOAD_DEV(vkCreateEvent);
   VKV_LOAD_DEV(vkDestroyEvent);
   VKV_LOAD_DEV(vkSetEvent);
   VKV_LOAD_DEV(vkResetEvent);
   VKV_LOAD_DEV(vkGetEventStatus);

   if (e->graphics_family != VKV_NO_FAMILY)
      pfn_vkGetDeviceQueue(e->device, e->graphics_family, 0u, &e->gfx_queue);
   if (e->has_video_family)
      pfn_vkGetDeviceQueue(e->device, e->video_family, 0u, &e->video_queue);

   /* 视频解码的入口缺一个就不能用视频族：按没有视频处理，而不是调用空指针。 */
   if (pfn_vkCreateVideoSessionKHR == NULL || pfn_vkDestroyVideoSessionKHR == NULL ||
       pfn_vkGetVideoSessionMemoryRequirementsKHR == NULL ||
       pfn_vkBindVideoSessionMemoryKHR == NULL ||
       pfn_vkCreateVideoSessionParametersKHR == NULL ||
       pfn_vkCmdBeginVideoCodingKHR == NULL || pfn_vkCmdEndVideoCodingKHR == NULL ||
       pfn_vkCmdControlVideoCodingKHR == NULL || pfn_vkCmdDecodeVideoKHR == NULL ||
       pfn_vkCreateQueryPool == NULL || pfn_vkGetQueryPoolResults == NULL) {
      vkv_info("video decode entry points are missing: session=%d memory=%d bind=%d "
               "parameters=%d begin=%d end=%d control=%d decode=%d query=%d",
               (int)(pfn_vkCreateVideoSessionKHR != NULL),
               (int)(pfn_vkGetVideoSessionMemoryRequirementsKHR != NULL),
               (int)(pfn_vkBindVideoSessionMemoryKHR != NULL),
               (int)(pfn_vkCreateVideoSessionParametersKHR != NULL),
               (int)(pfn_vkCmdBeginVideoCodingKHR != NULL),
               (int)(pfn_vkCmdEndVideoCodingKHR != NULL),
               (int)(pfn_vkCmdControlVideoCodingKHR != NULL),
               (int)(pfn_vkCmdDecodeVideoKHR != NULL),
               (int)(pfn_vkCreateQueryPool != NULL && pfn_vkGetQueryPoolResults != NULL));
      e->has_video_h264 = false;
      e->has_video_family = false;
      e->video_queue = VK_NULL_HANDLE;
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
vkv_env_close(VkvEnv *e)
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

/* ------------------------------------------------------------------ */
/* 4. H.264 能力与视频格式                                             */
/* ------------------------------------------------------------------ */

typedef struct {
   VkVideoProfileInfoKHR profile;
   VkVideoDecodeH264ProfileInfoKHR h264;
} VkvH264Chain;

static void
vkv_h264_chain(VkvH264Chain *c, StdVideoH264ProfileIdc profile)
{
   memset(c, 0, sizeof(c[0]));
   c->h264.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PROFILE_INFO_KHR;
   c->h264.stdProfileIdc = profile;
   c->h264.pictureLayout = VK_VIDEO_DECODE_H264_PICTURE_LAYOUT_PROGRESSIVE_KHR;
   c->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   c->profile.pNext = &c->h264;
   c->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H264_BIT_KHR;
   c->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   c->profile.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   c->profile.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
}

typedef struct {
   bool ok;
   VkVideoCapabilitiesKHR caps;
   VkVideoDecodeCapabilitiesKHR dec;
   VkVideoDecodeH264CapabilitiesKHR h264;
   VkFormat format;
   VkImageCreateFlags image_flags;
} VkvH264Caps;

/* H.264 的能力与格式。成功回 VK_SUCCESS，其余错误码由调用方判 SKIP/FAIL。 */
static VkResult
vkv_h264_caps_query(VkvEnv *e, StdVideoH264ProfileIdc profile, VkvH264Caps *out,
                    char *why, size_t cap)
{
   VkvH264Chain chain;
   VkPhysicalDeviceVideoFormatInfoKHR finfo;
   VkVideoProfileListInfoKHR list;
   VkVideoFormatPropertiesKHR props[4];
   uint32_t count = 0u;
   uint32_t i;
   VkResult res;

   memset(out, 0, sizeof(out[0]));
   out->format = VK_FORMAT_UNDEFINED;
   if (pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR == NULL) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR is not available");
      return VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   vkv_h264_chain(&chain, profile);
   memset(&out->dec, 0, sizeof(out->dec));
   memset(&out->h264, 0, sizeof(out->h264));
   out->dec.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR;
   out->dec.pNext = &out->h264;
   out->h264.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_CAPABILITIES_KHR;
   memset(&out->caps, 0, sizeof(out->caps));
   out->caps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
   out->caps.pNext = &out->dec;
   res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &chain.profile, &out->caps);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR returned %d", (int)res);
      return res;
   }

   if (pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR == NULL) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoFormatPropertiesKHR is not available");
      return VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = &chain.profile;
   memset(&finfo, 0, sizeof(finfo));
   finfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR;
   finfo.pNext = &list;
   finfo.imageUsage = VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR |
                      VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR |
                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   memset(props, 0, sizeof(props));
   for (i = 0u; i < VKV_COUNT_OF(props); i++)
      props[i].sType = VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR;
   count = (uint32_t)VKV_COUNT_OF(props);
   res = pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR(e->phys, &finfo, &count, props);
   if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoFormatPropertiesKHR returned %d", (int)res);
      return res;
   }
   if (count == 0u) {
      snprintf(why, cap, "the driver reports no video format for decode DPB/DST");
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }
   out->format = props[0].format;
   out->image_flags = props[0].imageCreateFlags;
   out->ok = true;
   return VK_SUCCESS;
}

/* H.264 的 level_idc 数字换成 StdVideo 的枚举值（1.0 = 0 … 6.1 = 17）。 */
static StdVideoH264LevelIdc
vkv_h264_level(uint32_t level_idc)
{
   switch (level_idc) {
   case 10u: return STD_VIDEO_H264_LEVEL_IDC_1_0;
   case 11u: return STD_VIDEO_H264_LEVEL_IDC_1_1;
   case 12u: return STD_VIDEO_H264_LEVEL_IDC_1_2;
   case 13u: return STD_VIDEO_H264_LEVEL_IDC_1_3;
   case 20u: return STD_VIDEO_H264_LEVEL_IDC_2_0;
   case 21u: return STD_VIDEO_H264_LEVEL_IDC_2_1;
   case 22u: return STD_VIDEO_H264_LEVEL_IDC_2_2;
   case 30u: return STD_VIDEO_H264_LEVEL_IDC_3_0;
   case 31u: return STD_VIDEO_H264_LEVEL_IDC_3_1;
   case 32u: return STD_VIDEO_H264_LEVEL_IDC_3_2;
   case 40u: return STD_VIDEO_H264_LEVEL_IDC_4_0;
   case 41u: return STD_VIDEO_H264_LEVEL_IDC_4_1;
   case 42u: return STD_VIDEO_H264_LEVEL_IDC_4_2;
   case 50u: return STD_VIDEO_H264_LEVEL_IDC_5_0;
   case 51u: return STD_VIDEO_H264_LEVEL_IDC_5_1;
   case 52u: return STD_VIDEO_H264_LEVEL_IDC_5_2;
   case 60u: return STD_VIDEO_H264_LEVEL_IDC_6_0;
   case 61u: return STD_VIDEO_H264_LEVEL_IDC_6_1;
   default: return STD_VIDEO_H264_LEVEL_IDC_INVALID;
   }
}

static StdVideoH264ProfileIdc
vkv_h264_profile(uint32_t profile_idc)
{
   switch (profile_idc) {
   case 66u: return STD_VIDEO_H264_PROFILE_IDC_BASELINE;
   case 77u: return STD_VIDEO_H264_PROFILE_IDC_MAIN;
   case 100u: return STD_VIDEO_H264_PROFILE_IDC_HIGH;
   default: return STD_VIDEO_H264_PROFILE_IDC_INVALID;
   }
}

/* ------------------------------------------------------------------ */
/* 5. H.264 的一帧：解析结果按语法元素填进 StdVideo 与自身的记录        */
/* ------------------------------------------------------------------ */

typedef struct {
   uint32_t decode_index;
   uint32_t display_index;
   uint32_t expected_crc;

   int32_t slot;               /* 本帧的表面号 = 解码序号 */
   int32_t top;
   int32_t bottom;

   StdVideoDecodeH264PictureInfo pic;
   StdVideoDecodeH264ReferenceInfo cur;

   uint32_t ref_count;
   int32_t ref_slots[VKV_MAX_REFS];
   StdVideoDecodeH264ReferenceInfo refs[VKV_MAX_REFS];

   uint32_t slice_count;
   uint32_t slice_offsets[VPH_MAX_SLICES];

   uint8_t *packed;
   uint32_t packed_bytes;
} VkvFrame;

typedef struct {
   const VDV_SEGMENT *seg;
   StdVideoH264ProfileIdc profile;

   uint32_t coded_width;
   uint32_t coded_height;
   uint32_t visible_width;
   uint32_t visible_height;
   uint32_t crop_left;
   uint32_t crop_top;

   VPH_SPS sps;
   VPH_PPS pps;
   StdVideoH264ScalingLists sps_scaling;
   StdVideoH264ScalingLists pps_scaling;
   StdVideoH264SequenceParameterSetVui sps_vui;
   int32_t offset_for_ref_frame[VPH_MAX_POC_CYCLE];
   StdVideoH264SequenceParameterSet std_sps;
   StdVideoH264PictureParameterSet std_pps;

   VkvFrame frames[VKV_MAX_FRAMES];
   uint32_t frame_count;
} VkvPlan;

/* 缩放表：VPH 存的就是码流里语法元素的次序，与 StdVideo 的口径相同，直接照抄。
 * 掩码按"全部列表都已给出"置位（解析头已把缺省的列表按回退规则补齐），这样驱动
 * 推出来的缩放表与码流一致；seq_scaling_matrix_present_flag 为 0 时驱动不看这些值。 */
static void
vkv_fill_scaling(StdVideoH264ScalingLists *out,
                 const uint8_t list4x4[6][16], const uint8_t list8x8[6][64])
{
   memset(out, 0, sizeof(out[0]));
   out->scaling_list_present_mask = 0x0FFFu;
   out->use_default_scaling_matrix_mask = 0u;
   memcpy(out->ScalingList4x4, list4x4, sizeof(out->ScalingList4x4));
   memcpy(out->ScalingList8x8, list8x8, sizeof(out->ScalingList8x8));
}

/* 一帧的 H.264 计划。以下每个字段的来源都是 vdecprobe_h264.h 的解析结果：
 *   - VkvPlan.sps 是 VphParseSpsNal 填的 VPH_SPS（SPS 的语法元素，7.3.2.1）；
 *   - VkvPlan.pps 是 VphParsePpsNal 填的 VPH_PPS（PPS 的语法元素，7.3.2.2）；
 *   - 片的字段来自 VphParseSliceHeaderNal 填的 VPH_SLICE（7.3.3）；
 *   - 参考表来自 VphDpbAdd 维护的 VPH_DPB（8.2.4 与 8.2.5 的 DPB 操作）。
 * 本程序只把语法元素换个存放位置，不做 7.4.3、8.3 之外的推导。 */
static void
vkv_fill_sps(VkvPlan *plan)
{
   StdVideoH264SequenceParameterSet *s = &plan->std_sps;
   const VPH_SPS *v = &plan->sps;

   memset(s, 0, sizeof(s[0]));
   /* 来源：VPH_SPS.profile_idc 与 level_idc（E.1.1 的 profile_idc、level_idc；level 换成枚举）。 */
   s->profile_idc = (StdVideoH264ProfileIdc)v->ProfileIdc;
   s->level_idc = vkv_h264_level(v->LevelIdc);
   /* 来源：VPH_SPS 的 chroma_format_idc、seq_parameter_set_id、两个 bit_depth_*_minus8。 */
   s->chroma_format_idc = (StdVideoH264ChromaFormatIdc)v->ChromaFormatIdc;
   s->seq_parameter_set_id = (uint8_t)v->SpsId;
   s->bit_depth_luma_minus8 = (uint8_t)v->BitDepthLumaMinus8;
   s->bit_depth_chroma_minus8 = (uint8_t)v->BitDepthChromaMinus8;
   /* 来源：VPH_SPS 的 log2_max_frame_num_minus4 与 pic_order_cnt_type、offset_for_*、
    * log2_max_pic_order_cnt_lsb_minus4、num_ref_frames_in_pic_order_cnt_cycle。 */
   s->log2_max_frame_num_minus4 = (uint8_t)v->Log2MaxFrameNumMinus4;
   s->pic_order_cnt_type = (StdVideoH264PocType)v->PicOrderCntType;
   s->offset_for_non_ref_pic = v->OffsetForNonRefPic;
   s->offset_for_top_to_bottom_field = v->OffsetForTopToBottomField;
   s->log2_max_pic_order_cnt_lsb_minus4 = (uint8_t)v->Log2MaxPicOrderCntLsbMinus4;
   s->num_ref_frames_in_pic_order_cnt_cycle = (uint8_t)v->NumRefFramesInPicOrderCntCycle;
   /* 来源：VPH_SPS 的 max_num_ref_frames 与 pic_width_in_mbs_minus1 / pic_height_in_map_units_minus1
    * （VPH_SPS 存加一之后的值，这里减一）。 */
   s->max_num_ref_frames = (uint8_t)v->MaxNumRefFrames;
   s->pic_width_in_mbs_minus1 = v->PicWidthInMbs - 1u;
   s->pic_height_in_map_units_minus1 = v->PicHeightInMapUnits - 1u;
   /* 来源：VPH_SPS 的 frame_crop_*_offset（7.3.2.1 的四个偏移，单位由 CropUnitX/Y 给出）。 */
   s->frame_crop_left_offset = v->FrameCropLeftOffset;
   s->frame_crop_right_offset = v->FrameCropRightOffset;
   s->frame_crop_top_offset = v->FrameCropTopOffset;
   s->frame_crop_bottom_offset = v->FrameCropBottomOffset;
   /* 来源：VPH_SPS 的 OffsetForRefFrame[]（num_ref_frames_in_pic_order_cnt_cycle 项）；
    * 缩放表来自 VPH_SPS 的 ScalingList4x4/ScalingList8x8（vkv_fill_scaling 已按扫描次序抄好）。 */
   s->pOffsetForRefFrame = plan->offset_for_ref_frame;
   s->pScalingLists = &plan->sps_scaling;
   /* VUI：vdecprobe_h264.h 的 VphSkipVui 只按 Annex E.1.1 走完 VUI，不保存任何取值，因此
    * 本程序没有可填的字段。四段向量的 VUI 带 aspect_ratio 与 timing，若把一个全零结构按
    * present=1 传下去，标志与结构就不一致；这里让标志为 0、指针为 NULL，两者一致地表示
    * "本程序不提供 VUI"（解码不使用这些字段）。 */
   s->pSequenceParameterSetVui = NULL;
   s->flags.vui_parameters_present_flag = 0u;

   /* 来源：VPH_SPS 的 ConstraintFlags 低六位（constraint_set0～5_flag）。 */
   s->flags.constraint_set0_flag = (v->ConstraintFlags & 1u) != 0u;
   s->flags.constraint_set1_flag = (v->ConstraintFlags & 2u) != 0u;
   s->flags.constraint_set2_flag = (v->ConstraintFlags & 4u) != 0u;
   s->flags.constraint_set3_flag = (v->ConstraintFlags & 8u) != 0u;
   s->flags.constraint_set4_flag = (v->ConstraintFlags & 16u) != 0u;
   s->flags.constraint_set5_flag = (v->ConstraintFlags & 32u) != 0u;
   /* 来源：VPH_SPS 的 Direct8x8InferenceFlag、MbAdaptiveFrameFieldFlag、FrameMbsOnlyFlag、
    * DeltaPicOrderAlwaysZeroFlag、SeparateColourPlaneFlag、GapsInFrameNumValueAllowedFlag、
    * QpprimeYZeroTransformBypassFlag、FrameCroppingFlag、ScalingMatrixPresent（逐个对应）。 */
   s->flags.direct_8x8_inference_flag = v->Direct8x8InferenceFlag != 0u;
   s->flags.mb_adaptive_frame_field_flag = v->MbAdaptiveFrameFieldFlag != 0u;
   s->flags.frame_mbs_only_flag = v->FrameMbsOnlyFlag != 0u;
   s->flags.delta_pic_order_always_zero_flag = v->DeltaPicOrderAlwaysZeroFlag != 0u;
   s->flags.separate_colour_plane_flag = v->SeparateColourPlaneFlag != 0u;
   s->flags.gaps_in_frame_num_value_allowed_flag = v->GapsInFrameNumValueAllowedFlag != 0u;
   s->flags.qpprime_y_zero_transform_bypass_flag = v->QpprimeYZeroTransformBypassFlag != 0u;
   s->flags.frame_cropping_flag = v->FrameCroppingFlag != 0u;
   s->flags.seq_scaling_matrix_present_flag = v->ScalingMatrixPresent != 0u;
}

/* PPS 的每个字段取自 VPH_PPS 的同名语法元素（7.3.2.2）：seq/pic_parameter_set_id、
 * 两个 num_ref_idx_*_default_active_minus1、weighted_bipred_idc、三个 QP 偏移、
 * transform_8x8_mode_flag 与七个 PPS 标志。量化矩阵来自 VPH_PPS 的 ScalingList4x4/8x8。 */
static void
vkv_fill_pps(VkvPlan *plan)
{
   StdVideoH264PictureParameterSet *p = &plan->std_pps;
   const VPH_PPS *v = &plan->pps;

   memset(p, 0, sizeof(p[0]));
   /* 来源：VPH_PPS 的 SpsId、PpsId 与两个默认活动参考数。 */
   p->seq_parameter_set_id = (uint8_t)v->SpsId;
   p->pic_parameter_set_id = (uint8_t)v->PpsId;
   p->num_ref_idx_l0_default_active_minus1 = (uint8_t)v->NumRefIdxL0DefaultActiveMinus1;
   p->num_ref_idx_l1_default_active_minus1 = (uint8_t)v->NumRefIdxL1DefaultActiveMinus1;
   /* 来源：VPH_PPS 的 WeightedBipredIdc、PicInitQpMinus26、PicInitQsMinus26、
    * ChromaQpIndexOffset、SecondChromaQpIndexOffset。 */
   p->weighted_bipred_idc = (StdVideoH264WeightedBipredIdc)v->WeightedBipredIdc;
   p->pic_init_qp_minus26 = (int8_t)v->PicInitQpMinus26;
   p->pic_init_qs_minus26 = (int8_t)v->PicInitQsMinus26;
   p->chroma_qp_index_offset = (int8_t)v->ChromaQpIndexOffset;
   p->second_chroma_qp_index_offset = (int8_t)v->SecondChromaQpIndexOffset;
   p->pScalingLists = &plan->pps_scaling;
   /* 来源：VPH_PPS 的 Transform8x8ModeFlag、RedundantPicCntPresentFlag、ConstrainedIntraPredFlag、
    * DeblockingFilterControlPresentFlag、WeightedPredFlag、BottomFieldPicOrderInFramePresentFlag、
    * EntropyCodingModeFlag、PicScalingMatrixPresentFlag（逐个对应）。 */
   p->flags.transform_8x8_mode_flag = v->Transform8x8ModeFlag != 0u;
   p->flags.redundant_pic_cnt_present_flag = v->RedundantPicCntPresentFlag != 0u;
   p->flags.constrained_intra_pred_flag = v->ConstrainedIntraPredFlag != 0u;
   p->flags.deblocking_filter_control_present_flag = v->DeblockingFilterControlPresentFlag != 0u;
   p->flags.weighted_pred_flag = v->WeightedPredFlag != 0u;
   p->flags.bottom_field_pic_order_in_frame_present_flag = v->BottomFieldPicOrderInFramePresentFlag != 0u;
   p->flags.entropy_coding_mode_flag = v->EntropyCodingModeFlag != 0u;
   p->flags.pic_scaling_matrix_present_flag = v->PicScalingMatrixPresentFlag != 0u;
}

/* 把一帧的片从整段码流里取出，排成这一帧自己的缓冲：每片以三字节起始码开头，
 * 片首尾相接（与 vdecprobe 的 VphPackPicture 同一约定）。偏移相对缓冲起点。 */
static int
vkv_pack_frame(const uint8_t *data, uint32_t bytes, const uint32_t *slices_off,
               const uint32_t *slices_len, uint32_t slice_count, uint8_t **out,
               uint32_t *out_bytes, uint32_t *offsets, char *why, size_t cap)
{
   uint32_t i;
   uint32_t need = 0u;
   uint32_t pos = 0u;
   uint8_t *buf;

   for (i = 0u; i < slice_count; i++) {
      uint32_t loc = slices_off[i];
      uint32_t end = loc + slices_len[i];
      uint32_t sc = 0u;
      uint32_t start;

      if (end > bytes || slices_len[i] < 4u) {
         snprintf(why, cap, "slice %u lies outside the bitstream range", (unsigned)i);
         return -1;
      }
      if (data[loc] == 0u && data[loc + 1u] == 0u && data[loc + 2u] == 1u)
         sc = 3u;
      else if (loc + 3u < bytes && data[loc] == 0u && data[loc + 1u] == 0u &&
               data[loc + 2u] == 0u && data[loc + 3u] == 1u)
         sc = 4u;
      else {
         snprintf(why, cap, "slice %u does not start with a start code", (unsigned)i);
         return -1;
      }
      start = loc + sc;
      if (start >= end) {
         snprintf(why, cap, "slice %u has no NAL payload", (unsigned)i);
         return -1;
      }
      need += 3u + (end - start);
   }
   buf = (uint8_t *)calloc(1u, (size_t)need + 15u);
   if (buf == NULL) {
      snprintf(why, cap, "out of host memory for the frame bitstream");
      return -1;
   }
   for (i = 0u; i < slice_count; i++) {
      uint32_t loc = slices_off[i];
      uint32_t end = loc + slices_len[i];
      uint32_t sc = (data[loc + 2u] == 1u) ? 3u : 4u;
      uint32_t start = loc + sc;

      offsets[i] = pos;
      buf[pos] = 0u;
      buf[pos + 1u] = 0u;
      buf[pos + 2u] = 1u;
      memcpy(buf + pos + 3u, data + start, (size_t)(end - start));
      pos += 3u + (end - start);
   }
   *out = buf;
   *out_bytes = need;
   return 0;
}

/* 往 DPB 里加当前图像前的参考表。帧图像的参考信息两场标志都为 0（"整帧参与参考"）。
 * 每项的来源是 vdecprobe_h264.h 的 VPH_DPB_ENTRY（VphDpbAdd 维护的 DPB 表项）：
 *   - SurfaceIndex 是这一项的 SurfaceIndex（8.2.5.2 的 "picture assigned to a surface"）；
 *   - TopUsed/BottomUsed 是 8.2.4.2.5 的两个 used 标志，两者都为 0 的项不进参考表；
 *   - HasTop/HasBottom 决定这一项是否为一整帧（VPH_DPB_ENTRY 的两场标志）；
 *   - IsLongTerm 是 long-term reference 标志；FrameNum 是 frame_num（长期参考时存
 *     LongTermFrameIdx，与 StdVideo 的 FrameNum 字段口径相同）；
 *   - TopFieldOrderCnt/BottomFieldOrderCnt 是这一项的两个 POC（8.2.1 的推导结果）。 */
static void
vkv_snapshot_refs(VkvFrame *f, const VPH_DPB *dpb)
{
   uint32_t i;
   uint32_t out = 0u;

   f->ref_count = 0u;
   for (i = 0u; i < dpb->Count && out < VKV_MAX_REFS; i++) {
      const VPH_DPB_ENTRY *ent = &dpb->Entry[i];
      StdVideoDecodeH264ReferenceInfo *ri = &f->refs[out];
      uint32_t frame_pic;

      if (ent->TopUsed == 0u && ent->BottomUsed == 0u)
         continue;
      frame_pic = (ent->HasTop != 0u && ent->HasBottom != 0u) ? 1u : 0u;
      memset(ri, 0, sizeof(ri[0]));
      /* 来源：VPH_DPB_ENTRY.IsLongTerm、LongTermFrameIdx、FrameNum。 */
      ri->FrameNum = (uint16_t)(ent->IsLongTerm ? ent->LongTermFrameIdx : ent->FrameNum);
      /* 来源：VPH_DPB_ENTRY.TopFieldOrderCnt/BottomFieldOrderCnt 与 IsLongTerm。 */
      ri->PicOrderCnt[0] = ent->TopFieldOrderCnt;
      ri->PicOrderCnt[1] = ent->BottomFieldOrderCnt;
      ri->flags.used_for_long_term_reference = ent->IsLongTerm;
      /* 来源：VPH_DPB_ENTRY.HasTop/HasBottom（只有一场的项才带场标志）。 */
      if (frame_pic == 0u) {
         ri->flags.top_field_flag = ent->HasTop != 0u;
         ri->flags.bottom_field_flag = ent->HasBottom != 0u;
      }
      /* 来源：VPH_DPB_ENTRY.SurfaceIndex；Vulkan 的槽号就是这一号。 */
      f->ref_slots[out] = (int32_t)ent->SurfaceIndex;
      out++;
   }
   f->ref_count = out;
}

/* 解析后存一帧：推进 DPB、推 POC、填图像与参考信息，并把片打包成这一帧的码流。 */
static int
vkv_store_frame(VkvPlan *plan, VPH_DPB *dpb, VPH_SLICE *slices, uint32_t slice_count,
                const uint8_t *data, uint32_t bytes, char *why, size_t cap)
{
   VkvFrame *f;
   VPH_SLICE *s0;
   uint32_t idx;
   uint32_t i;
   int32_t top = 0;
   int32_t bottom = 0;
   int rc;
   int is_idr;
   int second;
   uint32_t offsets[VPH_MAX_SLICES];
   uint32_t lens[VPH_MAX_SLICES];

   if (plan->frame_count >= VKV_MAX_FRAMES) {
      snprintf(why, cap, "the segment has more than %u frames", (unsigned)VKV_MAX_FRAMES);
      return -1;
   }
   if (slice_count == 0u || slice_count > VPH_MAX_SLICES) {
      snprintf(why, cap, "frame %u has %u slices", (unsigned)plan->frame_count,
               (unsigned)slice_count);
      return -1;
   }
   s0 = &slices[0];
   idx = plan->frame_count;

   /* 全部片属于同一图像（与 vdecprobe 的 VphDecodePicture 同一组一致性核对）。 */
   for (i = 0u; i < slice_count; i++) {
      const VPH_SLICE *s = &slices[i];

      if (s->PpsId != s0->PpsId || s->FrameNum != s0->FrameNum ||
          s->FieldPicFlag != s0->FieldPicFlag ||
          s->BottomFieldFlag != s0->BottomFieldFlag ||
          s->IdrPicFlag != s0->IdrPicFlag || s->RefPicFlag != s0->RefPicFlag ||
          VphSliceTypeKind(s->SliceType) != VphSliceTypeKind(s0->SliceType)) {
         snprintf(why, cap, "frame %u: the slices do not belong to one picture",
                  (unsigned)idx);
         return -1;
      }
   }
   if (s0->FirstMbInSlice != 0u) {
      snprintf(why, cap, "frame %u: the first slice does not start at macroblock 0",
               (unsigned)idx);
      return -1;
   }
   if (s0->FieldPicFlag != 0u) {
      snprintf(why, cap, "frame %u: field pictures are not decoded by this probe",
               (unsigned)idx);
      return -1;
   }

   f = &plan->frames[idx];
   memset(f, 0, sizeof(f[0]));
   f->decode_index = idx;
   f->slot = (int32_t)idx;

   is_idr = s0->IdrPicFlag != 0u;
   second = VphIsSecondField(dpb, s0);
   if (is_idr && second == 0) {
      /* 与解析头 VphDecodePicture 的 IDR 处理相同：清 DPB 与上一条图像的状态。 */
      dpb->Count = 0u;
      dpb->PrevPicOrderCntMsb = 0;
      dpb->PrevPicOrderCntLsb = 0;
      dpb->PrevFrameNum = 0u;
      dpb->PrevFrameNumOffset = 0u;
      dpb->HasPrevPicture = 0u;
      dpb->HasPrevRef = 0u;
      dpb->LastWasRefField = 0u;
      dpb->LastWasIdr = 0u;
      dpb->LastIdrPicId = 0u;
   }
   vkv_snapshot_refs(f, dpb);

   rc = VphComputePoc(dpb, &plan->sps, s0, &top, &bottom);
   if (rc != VPH_OK) {
      snprintf(why, cap, "frame %u: POC derivation returned %d", (unsigned)idx, rc);
      return -1;
   }
   rc = VphDpbAdd(dpb, &plan->sps, s0, top, bottom, idx);
   if (rc != VPH_OK) {
      snprintf(why, cap, "frame %u: DPB update returned %d", (unsigned)idx, rc);
      return -1;
   }
   f->top = top;
   f->bottom = bottom;

   /* 图像信息：字段全部取自 7.4.3 的语法元素，不经过 DXVA 结构。 */
   f->pic.flags.field_pic_flag = 0u;
   f->pic.flags.is_intra = (VphSliceTypeKind(s0->SliceType) == 2u ||
                            VphSliceTypeKind(s0->SliceType) == 4u);
   f->pic.flags.IdrPicFlag = is_idr != 0;
   f->pic.flags.bottom_field_flag = 0u;
   f->pic.flags.is_reference = s0->RefPicFlag != 0u;
   f->pic.flags.complementary_field_pair = 0u;
   f->pic.seq_parameter_set_id = (uint8_t)plan->sps.SpsId;
   f->pic.pic_parameter_set_id = (uint8_t)s0->PpsId;
   f->pic.frame_num = (uint16_t)s0->FrameNum;
   f->pic.idr_pic_id = (uint16_t)s0->IdrPicId;
   f->pic.PicOrderCnt[0] = top;
   f->pic.PicOrderCnt[1] = bottom;

   /* 当前图像的重建信息（pSetupReferenceSlot 的 StdVideo 结构）。 */
   memset(&f->cur, 0, sizeof(f->cur));
   f->cur.FrameNum = (uint16_t)((is_idr && s0->LongTermReferenceFlag != 0u) ? 0u
                                                                         : s0->FrameNum);
   f->cur.PicOrderCnt[0] = top;
   f->cur.PicOrderCnt[1] = bottom;
   f->cur.flags.used_for_long_term_reference =
      (is_idr && s0->LongTermReferenceFlag != 0u);

   /* 这一帧的 Codec 片表：位置与长度按整段码流计（NalOffset/NalBytes）。 */
   f->slice_count = slice_count;
   for (i = 0u; i < slice_count; i++) {
      offsets[i] = slices[i].NalOffset;
      lens[i] = slices[i].NalBytes;
   }
   if (vkv_pack_frame(data, bytes, offsets, lens, slice_count, &f->packed,
                      &f->packed_bytes, f->slice_offsets, why, cap) != 0)
      return -1;

   /* 向量自带的逐帧摘要：显示顺序表里 DecodeIndex 等于本帧的那一项。 */
   f->display_index = VKV_NO_FAMILY;
   for (i = 0u; i < plan->seg->FrameCount; i++) {
      if (plan->seg->Frames[i].DecodeIndex == idx) {
         f->expected_crc = plan->seg->Frames[i].Crc32;
         f->display_index = i;
         break;
      }
   }
   if (f->display_index == VKV_NO_FAMILY) {
      snprintf(why, cap, "the vector has no digest for decode index %u", (unsigned)idx);
      return -1;
   }

   plan->frame_count++;
   return 0;
}

/* 把一段向量解析成计划。成功回 0。 */
static int
vkv_plan_build(VkvPlan *plan, const VDV_SEGMENT *seg, char *why, size_t cap)
{
   uint8_t *rbsp;
   size_t pos = 0u;
   VPH_NAL nal;
   VPH_SLICE slices[VPH_MAX_SLICES];
   uint32_t slice_count = 0u;
   VPH_DPB dpb;
   bool have_sps = false;
   bool have_pps = false;
   int rc;

   memset(plan, 0, sizeof(plan[0]));
   plan->seg = seg;
   plan->profile = vkv_h264_profile(seg->ProfileIdc);
   if (plan->profile == STD_VIDEO_H264_PROFILE_IDC_INVALID) {
      snprintf(why, cap, "profile_idc %u is not reported by this probe",
               (unsigned)seg->ProfileIdc);
      return -1;
   }

   rbsp = (uint8_t *)malloc((size_t)seg->Bytes + 1u);
   if (rbsp == NULL) {
      snprintf(why, cap, "out of host memory for the RBSP buffer");
      return -1;
   }
   VphDpbInit(&dpb);

   while (VphNextNal(seg->Data, (size_t)seg->Bytes, &pos, &nal) != 0) {
      uint8_t header = seg->Data[nal.Header];
      uint32_t type = (uint32_t)(header & 0x1Fu);

      if (type == 7u) {
         VPH_SPS tmp;

         memset(&tmp, 0, sizeof(tmp));
         rc = VphParseSpsNal(seg->Data + nal.Header, nal.End - nal.Header, rbsp,
                             (size_t)seg->Bytes + 1u, &tmp);
         if (rc != VPH_OK) {
            snprintf(why, cap, "SPS parse returned %d", rc);
            free(rbsp);
            return -1;
         }
         if (have_sps && memcmp(&tmp, &plan->sps, sizeof(tmp)) != 0) {
            snprintf(why, cap, "the segment changes its SPS; the probe keeps one SPS");
            free(rbsp);
            return -1;
         }
         if (!have_sps) {
            plan->sps = tmp;
            vkv_fill_scaling(&plan->sps_scaling, plan->sps.ScalingList4x4,
                             plan->sps.ScalingList8x8);
            vkv_fill_sps(plan);
            have_sps = true;
         }
      } else if (type == 8u) {
         VPH_PPS tmp;

         if (!have_sps) {
            snprintf(why, cap, "a PPS appeared before the SPS");
            free(rbsp);
            return -1;
         }
         memset(&tmp, 0, sizeof(tmp));
         rc = VphParsePpsNal(seg->Data + nal.Header, nal.End - nal.Header, rbsp,
                               (size_t)seg->Bytes + 1u, &plan->sps, &tmp);
         if (rc != VPH_OK) {
            snprintf(why, cap, "PPS parse returned %d", rc);
            free(rbsp);
            return -1;
         }
         if (have_pps && memcmp(&tmp, &plan->pps, sizeof(tmp)) != 0) {
            snprintf(why, cap, "the segment changes its PPS; the probe keeps one PPS");
            free(rbsp);
            return -1;
         }
         if (!have_pps) {
            plan->pps = tmp;
            vkv_fill_scaling(&plan->pps_scaling, plan->pps.ScalingList4x4,
                             plan->pps.ScalingList8x8);
            vkv_fill_pps(plan);
            have_pps = true;
         }
      } else if (type == 5u || type == 1u) {
         VPH_SLICE slice;

         if (!have_sps || !have_pps) {
            snprintf(why, cap, "a slice appeared before the SPS or PPS");
            free(rbsp);
            return -1;
         }
         memset(&slice, 0, sizeof(slice));
         rc = VphParseSliceHeaderNal(seg->Data + nal.Header, nal.End - nal.Header, rbsp,
                                     (size_t)seg->Bytes + 1u, &plan->sps, &plan->pps,
                                     (uint32_t)nal.StartCode,
                                     (uint32_t)(nal.End - nal.StartCode), &slice);
         if (rc != VPH_OK) {
            snprintf(why, cap, "slice header parse returned %d (SPS seen %d, PPS seen %d)",
                     rc, (int)have_sps, (int)have_pps);
            free(rbsp);
            return -1;
         }
         if (slice.FirstMbInSlice == 0u && slice_count != 0u) {
            if (vkv_store_frame(plan, &dpb, slices, slice_count, seg->Data,
                                (uint32_t)seg->Bytes, why, cap) != 0) {
               free(rbsp);
               return -1;
            }
            slice_count = 0u;
         }
         slices[slice_count++] = slice;
      }
   }
   free(rbsp);

   if (!have_sps || !have_pps) {
      snprintf(why, cap, "the segment has no SPS or no PPS");
      return -1;
   }
   if (slice_count != 0u) {
      if (vkv_store_frame(plan, &dpb, slices, slice_count, seg->Data,
                          (uint32_t)seg->Bytes, why, cap) != 0)
         return -1;
   }
   if (plan->frame_count == 0u) {
      snprintf(why, cap, "the segment has no slice data");
      return -1;
   }

   /* 本探针只收 8 位 4:2:0、逐行、无 FMO、参考帧数不超过 DPB 上限的参数集。 */
   if (plan->sps.ChromaFormatIdc != 1u || plan->sps.BitDepthLumaMinus8 != 0u ||
       plan->sps.BitDepthChromaMinus8 != 0u || plan->sps.FrameMbsOnlyFlag == 0u ||
       plan->pps.NumSliceGroupsMinus1 != 0u || plan->sps.MaxNumRefFrames > VPH_MAX_DPB) {
      snprintf(why, cap, "chroma %u, bit depths %u/%u, frame_mbs_only %u, slice groups %u, "
               "refs %u are outside the probe's 8-bit progressive path",
               (unsigned)plan->sps.ChromaFormatIdc, (unsigned)plan->sps.BitDepthLumaMinus8,
               (unsigned)plan->sps.BitDepthChromaMinus8,
               (unsigned)plan->sps.FrameMbsOnlyFlag,
               (unsigned)plan->pps.NumSliceGroupsMinus1,
               (unsigned)plan->sps.MaxNumRefFrames);
      return -1;
   }
   if (plan->std_sps.level_idc == STD_VIDEO_H264_LEVEL_IDC_INVALID) {
      snprintf(why, cap, "level_idc %u is not a defined level", (unsigned)plan->sps.LevelIdc);
      return -1;
   }

   plan->coded_width = plan->sps.PicWidthInMbs * 16u;
   plan->coded_height = plan->sps.FrameHeightInMbs * 16u;
   plan->visible_width = plan->sps.Width;
   plan->visible_height = plan->sps.Height;
   plan->crop_left = plan->sps.FrameCropLeftOffset * plan->sps.CropUnitX;
   plan->crop_top = plan->sps.FrameCropTopOffset * plan->sps.CropUnitY;
   if (plan->coded_width == 0u || plan->coded_height == 0u) {
      snprintf(why, cap, "the coded size is zero");
      return -1;
   }
   return 0;
}

static void
vkv_plan_free(VkvPlan *plan)
{
   uint32_t i;

   for (i = 0u; i < plan->frame_count; i++) {
      free(plan->frames[i].packed);
      plan->frames[i].packed = NULL;
   }
   plan->frame_count = 0u;
}

/* ------------------------------------------------------------------ */
/* 6. 图像、缓冲与内存                                                 */
/* ------------------------------------------------------------------ */

typedef struct {
   VkImage image;
   VkImageView view;
   VkDeviceMemory memory;
   uint32_t layers;
} VkvImage;

typedef struct {
   VkBuffer buffer;
   VkDeviceMemory memory;
   void *map;
   VkDeviceSize size;
} VkvBuffer;

static int
vkv_memory_type(const VkvEnv *e, uint32_t bits, uint32_t *out)
{
   uint32_t i;

   for (i = 0u; i < e->mem.memoryTypeCount; i++) {
      if ((e->mem.memoryTypes[i].propertyFlags & bits) == bits) {
         *out = i;
         return 0;
      }
   }
   return -1;
}

static int
vkv_image_create(VkvEnv *e, VkFormat format, VkImageCreateFlags image_flags,
                 const VkVideoProfileInfoKHR *profile, VkExtent2D extent, uint32_t layers,
                 VkImageLayout layout, VkvImage *img, char *why, size_t cap)
{
   VkImageCreateInfo info;
   VkVideoProfileListInfoKHR list;
   VkImageViewCreateInfo view;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo alloc;
   VkImageMemoryBarrier2 bar;
   VkDependencyInfo dep;
   VkCommandPool pool;
   VkCommandPoolCreateInfo pinfo;
   VkCommandBuffer cmd;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkFenceCreateInfo finfo;
   VkFence fence;
   VkSubmitInfo submit;
   uint32_t mtype = 0u;
   VkResult res;

   memset(img, 0, sizeof(img[0]));
   img->layers = layers;

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
   info.pNext = &list;
   info.flags = image_flags & ~VK_IMAGE_CREATE_DISJOINT_BIT;
   info.imageType = VK_IMAGE_TYPE_2D;
   info.format = format;
   info.extent.width = extent.width;
   info.extent.height = extent.height;
   info.extent.depth = 1u;
   info.mipLevels = 1u;
   info.arrayLayers = layers;
   info.samples = VK_SAMPLE_COUNT_1_BIT;
   info.tiling = VK_IMAGE_TILING_OPTIMAL;
   info.usage = VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR |
                VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   /* 独占共享：视频族先用，读回之前把它转交给图形族（release + acquire）。并发
    * 共享在两个族之间不做归属转换，有的实现因此读不到视频族写下的内容。 */
   info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

   res = pfn_vkCreateImage(e->device, &info, NULL, &img->image);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateImage(%ux%u, %u layer(s)) returned %d",
               (unsigned)extent.width, (unsigned)extent.height, (unsigned)layers, (int)res);
      return -1;
   }
   pfn_vkGetImageMemoryRequirements(e->device, img->image, &req);
   for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
      if ((req.memoryTypeBits & (1u << mtype)) != 0u &&
          (e->mem.memoryTypes[mtype].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0u)
         break;
   }
   if (mtype == e->mem.memoryTypeCount) {
      for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
         if ((req.memoryTypeBits & (1u << mtype)) != 0u)
            break;
      }
   }
   if (mtype == e->mem.memoryTypeCount) {
      snprintf(why, cap, "no memory type allowed by the image requirements");
      return -1;
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   alloc.allocationSize = req.size;
   alloc.memoryTypeIndex = mtype;
   res = pfn_vkAllocateMemory(e->device, &alloc, NULL, &img->memory);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateMemory(%llu) returned %d",
               (unsigned long long)req.size, (int)res);
      return -1;
   }
   res = pfn_vkBindImageMemory(e->device, img->image, img->memory, 0u);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindImageMemory returned %d", (int)res);
      return -1;
   }

   memset(&view, 0, sizeof(view));
   view.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
   view.image = img->image;
   view.viewType = layers > 1u ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
   view.format = format;
   view.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   view.subresourceRange.baseMipLevel = 0u;
   view.subresourceRange.levelCount = 1u;
   view.subresourceRange.baseArrayLayer = 0u;
   view.subresourceRange.layerCount = layers;
   res = pfn_vkCreateImageView(e->device, &view, NULL, &img->view);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateImageView returned %d", (int)res);
      return -1;
   }

   /* 视频族一侧把各层从 UNDEFINED 转到 VIDEO_DECODE_DPB。图像是独占共享的，下面读回
    * 之前由 vkv_release_to_graphics 把这批层交给图形族（release + acquire）；图形族的
    * 布局单独记，不假定两个族共用一份布局状态。 */
   memset(&pinfo, 0, sizeof(pinfo));
   pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   pinfo.queueFamilyIndex = e->video_family;
   res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateCommandPool(video) returned %d", (int)res);
      return -1;
   }
   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   for (uint32_t i = 0u; i < layers; i++) {
      memset(&bar, 0, sizeof(bar));
      bar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bar.srcStageMask = 0u;
      bar.srcAccessMask = 0u;
      bar.dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
      bar.dstAccessMask = VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR |
                          VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR;
      bar.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
      bar.newLayout = layout;
      bar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
      bar.image = img->image;
      bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bar.subresourceRange.baseMipLevel = 0u;
      bar.subresourceRange.levelCount = 1u;
      bar.subresourceRange.baseArrayLayer = i;
      bar.subresourceRange.layerCount = 1u;
      memset(&dep, 0, sizeof(dep));
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = 1u;
      dep.pImageMemoryBarriers = &bar;
      pfn_vkCmdPipelineBarrier2(cmd, &dep);
   }
   pfn_vkEndCommandBuffer(cmd);
   memset(&finfo, 0, sizeof(finfo));
   finfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   res = pfn_vkCreateFence(e->device, &finfo, NULL, &fence);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateFence returned %d", (int)res);
      return -1;
   }
   memset(&submit, 0, sizeof(submit));
   submit.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   submit.commandBufferCount = 1u;
   submit.pCommandBuffers = &cmd;
   res = pfn_vkQueueSubmit(e->video_queue, 1u, &submit, fence);
   if (res == VK_SUCCESS)
      res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 1000000000ull);
   pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkDestroyCommandPool(e->device, pool, NULL);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the initial video layout transition returned %d", (int)res);
      return -1;
   }
   return 0;
}

static void
vkv_image_destroy(VkvEnv *e, VkvImage *img)
{
   if (img->view != VK_NULL_HANDLE)
      pfn_vkDestroyImageView(e->device, img->view, NULL);
   if (img->image != VK_NULL_HANDLE)
      pfn_vkDestroyImage(e->device, img->image, NULL);
   if (img->memory != VK_NULL_HANDLE)
      pfn_vkFreeMemory(e->device, img->memory, NULL);
   memset(img, 0, sizeof(img[0]));
}

static int
vkv_buffer_create(VkvEnv *e, const VkVideoProfileInfoKHR *profile, VkBufferUsageFlags usage,
                  VkDeviceSize size, bool map, VkvBuffer *buf, char *why, size_t cap)
{
   VkBufferCreateInfo info;
   VkVideoProfileListInfoKHR list;
   VkMemoryRequirements req;
   VkMemoryAllocateInfo alloc;
   uint32_t mtype = 0u;
   VkResult res;

   memset(buf, 0, sizeof(buf[0]));
   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   info.pNext = profile != NULL ? &list : NULL;
   info.size = size;
   info.usage = usage;
   info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   res = pfn_vkCreateBuffer(e->device, &info, NULL, &buf->buffer);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateBuffer(%llu, usage 0x%x) returned %d",
               (unsigned long long)size, (unsigned)usage, (int)res);
      return -1;
   }
   pfn_vkGetBufferMemoryRequirements(e->device, buf->buffer, &req);
   if (vkv_memory_type(e, map ? (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT |
                                 VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)
                              : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, &mtype) != 0) {
      snprintf(why, cap, "no suitable memory type for a %llu-byte buffer",
               (unsigned long long)size);
      return -1;
   }
   memset(&alloc, 0, sizeof(alloc));
   alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   alloc.allocationSize = req.size;
   alloc.memoryTypeIndex = mtype;
   res = pfn_vkAllocateMemory(e->device, &alloc, NULL, &buf->memory);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateMemory(%llu) returned %d",
               (unsigned long long)req.size, (int)res);
      return -1;
   }
   res = pfn_vkBindBufferMemory(e->device, buf->buffer, buf->memory, 0u);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkBindBufferMemory returned %d", (int)res);
      return -1;
   }
   if (map) {
      res = pfn_vkMapMemory(e->device, buf->memory, 0u, VK_WHOLE_SIZE, 0u, &buf->map);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkMapMemory returned %d", (int)res);
         buf->map = NULL;
         return -1;
      }
   }
   buf->size = size;
   return 0;
}

static void
vkv_buffer_destroy(VkvEnv *e, VkvBuffer *buf)
{
   if (buf->map != NULL)
      pfn_vkUnmapMemory(e->device, buf->memory);
   if (buf->buffer != VK_NULL_HANDLE)
      pfn_vkDestroyBuffer(e->device, buf->buffer, NULL);
   if (buf->memory != VK_NULL_HANDLE)
      pfn_vkFreeMemory(e->device, buf->memory, NULL);
   memset(buf, 0, sizeof(buf[0]));
}

/* ------------------------------------------------------------------ */
/* 7. 一次解码的组织：会话、图像、码流、查询与读回                      */
/* ------------------------------------------------------------------ */

typedef struct {
   bool inline_params;
   bool layered;
   bool one_cb_per_frame;
   bool readback;
   uint32_t frame_limit;
   uint32_t stream_limit; /* 0 = 用整帧码流 */
} VkvRunOpts;

typedef struct {
   VkvEnv *env;
   VkvPlan *plan;
   VkvH264Caps caps;
   VkvRunOpts opts;
   VkVideoSessionKHR session;
   VkVideoSessionParametersKHR params;
   VkDeviceMemory session_memory[32];
   uint32_t session_memory_count;
   VkQueryPool query;
   VkCommandPool video_pool;
   VkCommandPool gfx_pool;
   VkvImage layered;
   VkvImage separate[VKV_MAX_FRAMES];
   VkvBuffer stream[VKV_MAX_FRAMES];
   VkDeviceSize stream_range[VKV_MAX_FRAMES];
   VkvBuffer readback[VKV_MAX_FRAMES];
   uint32_t frame_count;
} VkvRun;

static VkvImage *
vkv_slot_image(VkvRun *run, uint32_t slot)
{
   return run->opts.layered ? &run->layered : &run->separate[slot];
}

static uint32_t
vkv_slot_layer(VkvRun *run, uint32_t slot)
{
   return run->opts.layered ? slot : 0u;
}

/* 建会话、参数集对象、查询池与各类资源。成功回 0。 */
static int
vkv_run_create(VkvRun *run, VkvEnv *e, VkvH264Caps *caps, VkvPlan *plan,
               const VkvRunOpts *opts, char *why, size_t cap)
{
   VkvH264Chain chain;
   VkVideoSessionCreateInfoKHR sinfo;
   VkVideoSessionMemoryRequirementsKHR *reqs = NULL;
   VkBindVideoSessionMemoryInfoKHR *binds = NULL;
   uint32_t req_count = 0u;
   VkVideoDecodeH264SessionParametersAddInfoKHR add;
   VkVideoDecodeH264SessionParametersCreateInfoKHR pcreate;
   VkVideoSessionParametersCreateInfoKHR pinfo;
   VkQueryPoolCreateInfo qinfo;
   VkCommandPoolCreateInfo poolinfo;
   uint32_t i;
   VkResult res;
   int rc = -1;

   memset(run, 0, sizeof(run[0]));
   run->env = e;
   run->plan = plan;
   run->caps = caps[0];
   run->opts = opts[0];
   run->frame_count = opts->frame_limit != 0u ? opts->frame_limit : plan->frame_count;
   if (run->frame_count > plan->frame_count)
      run->frame_count = plan->frame_count;

   vkv_h264_chain(&chain, plan->profile);
   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR;
   sinfo.queueFamilyIndex = e->video_family;
   sinfo.flags = VK_VIDEO_SESSION_CREATE_INLINE_QUERIES_BIT_KHR |
                 (opts->inline_params
                     ? VK_VIDEO_SESSION_CREATE_INLINE_SESSION_PARAMETERS_BIT_KHR
                     : 0u);
   sinfo.pVideoProfile = &chain.profile;
   sinfo.pictureFormat = caps->format;
   sinfo.maxCodedExtent.width = plan->coded_width;
   sinfo.maxCodedExtent.height = plan->coded_height;
   sinfo.referencePictureFormat = caps->format;
   sinfo.maxDpbSlots = caps->caps.maxDpbSlots;
   sinfo.maxActiveReferencePictures = caps->caps.maxActiveReferencePictures;
   sinfo.pStdHeaderVersion = &caps->caps.stdHeaderVersion;
   res = pfn_vkCreateVideoSessionKHR(e->device, &sinfo, NULL, &run->session);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateVideoSessionKHR returned %d", (int)res);
      return -1;
   }

   pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, run->session, &req_count, NULL);
   if (req_count != 0u) {
      reqs = (VkVideoSessionMemoryRequirementsKHR *)calloc(req_count, sizeof(reqs[0]));
      binds = (VkBindVideoSessionMemoryInfoKHR *)calloc(req_count, sizeof(binds[0]));
      if (reqs == NULL || binds == NULL) {
         snprintf(why, cap, "out of host memory for the session memory bindings");
         goto fail;
      }
      for (i = 0u; i < req_count; i++) {
         reqs[i].sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR;
         reqs[i].pNext = NULL;
      }
      pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, run->session, &req_count, reqs);
      for (i = 0u; i < req_count; i++) {
         VkMemoryAllocateInfo alloc;
         uint32_t mtype = 0u;

         for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
            if ((reqs[i].memoryRequirements.memoryTypeBits & (1u << mtype)) != 0u &&
                (e->mem.memoryTypes[mtype].propertyFlags &
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0u)
               break;
         }
         if (mtype == e->mem.memoryTypeCount) {
            for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
               if ((reqs[i].memoryRequirements.memoryTypeBits & (1u << mtype)) != 0u)
                  break;
            }
         }
         if (mtype == e->mem.memoryTypeCount) {
            snprintf(why, cap, "no memory type allowed for session binding %u",
                     (unsigned)i);
            goto fail;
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
            goto fail;
         }
         if (run->session_memory_count < VKV_COUNT_OF(run->session_memory))
            run->session_memory[run->session_memory_count++] = binds[i].memory;
      }
      res = pfn_vkBindVideoSessionMemoryKHR(e->device, run->session, req_count, binds);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkBindVideoSessionMemoryKHR returned %d", (int)res);
         goto fail;
      }
   }

   if (!opts->inline_params) {
      memset(&add, 0, sizeof(add));
      add.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_ADD_INFO_KHR;
      add.stdSPSCount = 1u;
      add.pStdSPSs = &plan->std_sps;
      add.stdPPSCount = 1u;
      add.pStdPPSs = &plan->std_pps;
      memset(&pcreate, 0, sizeof(pcreate));
      pcreate.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_SESSION_PARAMETERS_CREATE_INFO_KHR;
      pcreate.maxStdSPSCount = 1u;
      pcreate.maxStdPPSCount = 1u;
      pcreate.pParametersAddInfo = &add;
      memset(&pinfo, 0, sizeof(pinfo));
      pinfo.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR;
      pinfo.pNext = &pcreate;
      pinfo.videoSession = run->session;
      res = pfn_vkCreateVideoSessionParametersKHR(e->device, &pinfo, NULL, &run->params);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkCreateVideoSessionParametersKHR returned %d", (int)res);
         goto fail;
      }
   }

   memset(&qinfo, 0, sizeof(qinfo));
   qinfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qinfo.pNext = &chain.profile;
   qinfo.queryType = VK_QUERY_TYPE_RESULT_STATUS_ONLY_KHR;
   qinfo.queryCount = run->frame_count;
   res = pfn_vkCreateQueryPool(e->device, &qinfo, NULL, &run->query);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateQueryPool returned %d", (int)res);
      goto fail;
   }

   if (opts->layered) {
      if (vkv_image_create(e, caps->format, caps->image_flags, &chain.profile,
                           (VkExtent2D){plan->coded_width, plan->coded_height},
                           caps->caps.maxDpbSlots, VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR,
                           &run->layered, why, cap) != 0)
         goto fail;
   } else {
      for (i = 0u; i < run->frame_count; i++) {
         if (vkv_image_create(e, caps->format, caps->image_flags, &chain.profile,
                               (VkExtent2D){plan->coded_width, plan->coded_height}, 1u,
                               VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR,
                               &run->separate[i], why, cap) != 0)
            goto fail;
      }
   }

   for (i = 0u; i < run->frame_count; i++) {
      VkvFrame *f = &plan->frames[i];
      uint32_t copy_bytes = f->packed_bytes;
      VkDeviceSize row_bytes = (VkDeviceSize)plan->coded_width * plan->coded_height;
      VkDeviceSize align = caps->caps.minBitstreamBufferSizeAlignment != 0u
                              ? caps->caps.minBitstreamBufferSizeAlignment
                              : 1u;
      VkDeviceSize range;

      if (opts->stream_limit != 0u && opts->stream_limit < copy_bytes)
         copy_bytes = opts->stream_limit;
      if (copy_bytes == 0u)
         copy_bytes = 1u;
      /* 码流范围与缓冲长度按驱动的 minBitstreamBufferSizeAlignment 取整（本驱动报 1；
       * 别家的驱动会报 256）。取整之后尾部补零，片的偏移不变。 */
      range = ((VkDeviceSize)copy_bytes + align - 1u) / align * align;
      if (vkv_buffer_create(e, &chain.profile, VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR,
                            range, true, &run->stream[i], why, cap) != 0)
         goto fail;
      if (run->stream[i].map == NULL) {
         snprintf(why, cap, "the bitstream buffer is not host visible");
         goto fail;
      }
      run->stream_range[i] = range;
      memset(run->stream[i].map, 0, (size_t)run->stream[i].size);
      memcpy(run->stream[i].map, f->packed, (size_t)copy_bytes);

      if (opts->readback) {
         VkDeviceSize uv_offset = (row_bytes + 3u) & ~(VkDeviceSize)3u;
         VkDeviceSize total = uv_offset + row_bytes / 2u;

         if (vkv_buffer_create(e, NULL, VK_BUFFER_USAGE_TRANSFER_DST_BIT, total, true,
                               &run->readback[i], why, cap) != 0)
            goto fail;
         if (run->readback[i].map == NULL) {
            snprintf(why, cap, "the readback buffer is not host visible");
            goto fail;
         }
      }
   }

   memset(&poolinfo, 0, sizeof(poolinfo));
   poolinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolinfo.queueFamilyIndex = e->video_family;
   poolinfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   res = pfn_vkCreateCommandPool(e->device, &poolinfo, NULL, &run->video_pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateCommandPool(video) returned %d", (int)res);
      goto fail;
   }
   memset(&poolinfo, 0, sizeof(poolinfo));
   poolinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolinfo.queueFamilyIndex = e->graphics_family;
   poolinfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   res = pfn_vkCreateCommandPool(e->device, &poolinfo, NULL, &run->gfx_pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateCommandPool(graphics) returned %d", (int)res);
      goto fail;
   }

   rc = 0;
fail:
   free(binds);
   free(reqs);
   if (rc != 0) {
      /* 让调用方的 destroy 接手已建的部分。 */
      return -1;
   }
   return 0;
}

static void
vkv_run_destroy(VkvRun *run)
{
   VkvEnv *e = run->env;
   uint32_t i;

   if (run->video_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run->video_pool, NULL);
   if (run->gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run->gfx_pool, NULL);
   for (i = 0u; i < run->frame_count; i++) {
      vkv_buffer_destroy(e, &run->readback[i]);
      vkv_buffer_destroy(e, &run->stream[i]);
   }
   if (run->opts.layered) {
      vkv_image_destroy(e, &run->layered);
   } else {
      for (i = 0u; i < run->frame_count; i++)
         vkv_image_destroy(e, &run->separate[i]);
   }
   if (run->query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, run->query, NULL);
   if (run->params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, run->params, NULL);
   if (run->session != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionKHR(e->device, run->session, NULL);
   for (i = 0u; i < run->session_memory_count; i++) {
      if (run->session_memory[i] != VK_NULL_HANDLE)
         pfn_vkFreeMemory(e->device, run->session_memory[i], NULL);
   }
   memset(run, 0, sizeof(run[0]));
}

/* 把若干命令缓冲交到一条队列上，等栅栏。 */
static VkResult
vkv_submit_wait(VkvEnv *e, VkQueue queue, VkCommandBuffer *cmds, uint32_t count,
                VkFence fence, uint64_t timeout)
{
   VkSubmitInfo info;
   VkResult res;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   info.commandBufferCount = count;
   info.pCommandBuffers = cmds;
   res = pfn_vkQueueSubmit(queue, 1u, &info, fence);
   if (res != VK_SUCCESS)
      return res;
   if (fence != VK_NULL_HANDLE)
      res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, timeout);
   return res;
}

static VkResult
vkv_new_fence(VkvEnv *e, VkFence *fence)
{
   VkFenceCreateInfo info;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   return pfn_vkCreateFence(e->device, &info, NULL, fence);
}

/* 一个槽的图像绑定。输出与重建是同一个资源（驱动只报 COINCIDE）。 */
static void
vkv_slot_resource(VkvRun *run, uint32_t slot, VkVideoPictureResourceInfoKHR *res)
{
   memset(res, 0, sizeof(res[0]));
   res->sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   res->codedOffset.x = 0;
   res->codedOffset.y = 0;
   res->codedExtent.width = run->plan->coded_width;
   res->codedExtent.height = run->plan->coded_height;
   res->baseArrayLayer = vkv_slot_layer(run, slot);
   res->imageViewBinding = vkv_slot_image(run, slot)->view;
}

/* 开一个视频编码范围。first 是要在本范围里解码的第一帧序号：一帧一个命令缓冲时
 * 范围每帧重新开始，前面已用过的参考槽要按槽号重新绑定，否则参考资源在本范围里
 * 没有关联的槽号。一个命令缓冲多帧时 first 为 0，关联在同一范围内建立并沿用。 */
static void
vkv_record_scope_begin(VkvRun *run, VkCommandBuffer cmd, uint32_t first)
{
   VkVideoReferenceSlotInfoKHR slots[VKV_MAX_FRAMES];
   VkVideoPictureResourceInfoKHR resources[VKV_MAX_FRAMES];
   VkVideoBeginCodingInfoKHR begin;
   uint32_t i;

   for (i = 0u; i < run->frame_count; i++) {
      vkv_slot_resource(run, i, &resources[i]);
      memset(&slots[i], 0, sizeof(slots[i]));
      slots[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      slots[i].slotIndex = -1;
      slots[i].pPictureResource = &resources[i];
   }
   if (run->opts.one_cb_per_frame) {
      for (i = 0u; i < first; i++) {
         if (run->plan->frames[i].pic.flags.is_reference)
            slots[i].slotIndex = (int32_t)i;
      }
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR;
   begin.videoSession = run->session;
   begin.videoSessionParameters = run->opts.inline_params ? VK_NULL_HANDLE : run->params;
   begin.referenceSlotCount = run->frame_count;
   begin.pReferenceSlots = slots;
   pfn_vkCmdBeginVideoCodingKHR(cmd, &begin);
}

/* 会话新建之后、第一次解码之前必须复位一次；放在第一个编码范围里。 */
static void
vkv_record_scope_reset(VkCommandBuffer cmd)
{
   VkVideoCodingControlInfoKHR control;

   memset(&control, 0, sizeof(control));
   control.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
   control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;
   pfn_vkCmdControlVideoCodingKHR(cmd, &control);
}

static void
vkv_record_scope_end(VkCommandBuffer cmd)
{
   VkVideoEndCodingInfoKHR end;

   memset(&end, 0, sizeof(end));
   end.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR;
   pfn_vkCmdEndVideoCodingKHR(cmd, &end);
}

/* 在已开的编码范围里记一帧的解码命令。所有指针在录制调用期间有效。 */
static void
vkv_record_decode_cmd(VkvRun *run, VkCommandBuffer cmd, uint32_t index)
{
   VkvPlan *plan = run->plan;
   VkvFrame *f = &plan->frames[index];
   VkVideoReferenceSlotInfoKHR refs[VKV_MAX_REFS];
   VkVideoPictureResourceInfoKHR ref_resources[VKV_MAX_REFS];
   VkVideoDecodeH264DpbSlotInfoKHR ref_dpb[VKV_MAX_REFS];
   VkVideoDecodeH264DpbSlotInfoKHR setup_dpb;
   VkVideoDecodeH264PictureInfoKHR pic;
   VkVideoDecodeH264InlineSessionParametersInfoKHR inline_info;
   VkVideoInlineQueryInfoKHR inline_query;
   VkVideoReferenceSlotInfoKHR setup;
   VkVideoPictureResourceInfoKHR dst;
   VkVideoDecodeInfoKHR info;
   uint32_t i;

   vkv_slot_resource(run, (uint32_t)f->slot, &dst);

   memset(&setup_dpb, 0, sizeof(setup_dpb));
   setup_dpb.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR;
   setup_dpb.pStdReferenceInfo = &f->cur;

   memset(&setup, 0, sizeof(setup));
   setup.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup.pNext = &setup_dpb;
   setup.slotIndex = f->slot;
   setup.pPictureResource = &dst;

   for (i = 0u; i < f->ref_count; i++) {
      vkv_slot_resource(run, (uint32_t)f->ref_slots[i], &ref_resources[i]);
      memset(&ref_dpb[i], 0, sizeof(ref_dpb[i]));
      ref_dpb[i].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_DPB_SLOT_INFO_KHR;
      ref_dpb[i].pStdReferenceInfo = &f->refs[i];
      memset(&refs[i], 0, sizeof(refs[i]));
      refs[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      refs[i].pNext = &ref_dpb[i];
      refs[i].slotIndex = f->ref_slots[i];
      refs[i].pPictureResource = &ref_resources[i];
   }

   memset(&inline_info, 0, sizeof(inline_info));
   inline_info.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_INLINE_SESSION_PARAMETERS_INFO_KHR;
   inline_info.pStdSPS = &plan->std_sps;
   inline_info.pStdPPS = &plan->std_pps;

   memset(&inline_query, 0, sizeof(inline_query));
   inline_query.sType = VK_STRUCTURE_TYPE_VIDEO_INLINE_QUERY_INFO_KHR;
   inline_query.queryPool = run->query;
   inline_query.firstQuery = index;
   inline_query.queryCount = 1u;

   memset(&pic, 0, sizeof(pic));
   pic.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H264_PICTURE_INFO_KHR;
   pic.pStdPictureInfo = &f->pic;
   pic.sliceCount = f->slice_count;
   pic.pSliceOffsets = f->slice_offsets;
   if (run->opts.inline_params) {
      pic.pNext = &inline_info;
      inline_info.pNext = &inline_query;
   } else {
      pic.pNext = &inline_query;
   }

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR;
   info.pNext = &pic;
   info.srcBuffer = run->stream[index].buffer;
   info.srcBufferOffset = 0u;
   info.srcBufferRange = run->stream_range[index];
   info.dstPictureResource = dst;
   info.pSetupReferenceSlot = &setup;
   info.referenceSlotCount = f->ref_count;
   info.pReferenceSlots = f->ref_count != 0u ? refs : NULL;
   pfn_vkCmdDecodeVideoKHR(cmd, &info);
}

/* 解码整段（前 frame_count 帧）。成功回 0。 */
static int
vkv_run_decode(VkvRun *run, char *why, size_t cap)
{
   VkvEnv *e = run->env;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkCommandBufferAllocateInfo cinfo;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;
   uint32_t i;

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

   res = vkv_new_fence(e, &fence);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateFence returned %d", (int)res);
      return -1;
   }

   /* 查询池建好之后、第一次使用之前必须复位（同一队列上先交一笔复位）。 */
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(reset) returned %d", (int)res);
      goto fail;
   }
   pfn_vkBeginCommandBuffer(cmd, &begin);
   pfn_vkCmdResetQueryPool(cmd, run->query, 0u, run->frame_count);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the query pool reset submission returned %d", (int)res);
      goto fail;
   }
   pfn_vkResetFences(e->device, 1u, &fence);

   if (run->opts.one_cb_per_frame) {
      for (i = 0u; i < run->frame_count; i++) {
         res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
         if (res != VK_SUCCESS) {
            snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
            goto fail;
         }
         pfn_vkBeginCommandBuffer(cmd, &begin);
         vkv_record_scope_begin(run, cmd, i);
         if (i == 0u)
            vkv_record_scope_reset(cmd);
         vkv_record_decode_cmd(run, cmd, i);
         vkv_record_scope_end(cmd);
         pfn_vkEndCommandBuffer(cmd);
         res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
         if (res != VK_SUCCESS) {
            snprintf(why, cap, "frame %u: the decode submission returned %d",
                     (unsigned)i, (int)res);
            goto fail;
         }
         pfn_vkResetFences(e->device, 1u, &fence);
         pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
      }
   } else {
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
         goto fail;
      }
      pfn_vkBeginCommandBuffer(cmd, &begin);
      /* 一个编码范围里连着解多帧：参考槽的关联在范围内建立并沿用。 */
      vkv_record_scope_begin(run, cmd, 0u);
      vkv_record_scope_reset(cmd);
      for (i = 0u; i < run->frame_count; i++)
         vkv_record_decode_cmd(run, cmd, i);
      vkv_record_scope_end(cmd);
      pfn_vkEndCommandBuffer(cmd);
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "the multi-frame decode submission returned %d", (int)res);
         goto fail;
      }
      pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   }

   pfn_vkDestroyFence(e->device, fence, NULL);
   return 0;

fail:
   pfn_vkDestroyFence(e->device, fence, NULL);
   return -1;
}

/* 读回指定槽的裁剪后 NV12，算 CRC32（口径同 vdecprobe 的 VpdSurfaceCrc）。 */
static uint32_t
vkv_crc32(uint32_t crc, const uint8_t *data, size_t bytes)
{
   size_t i;
   unsigned bit;

   for (i = 0u; i < bytes; i++) {
      crc ^= data[i];
      for (bit = 0u; bit < 8u; bit++)
         crc = ((crc & 1u) != 0u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
   }
   return crc;
}

/* 独占共享的图像在视频族写完之后、图形族读之前要转换归属：这笔在视频队列上发布，
 * 各层从 VIDEO_DECODE_DPB 交给图形族。 */
static int
vkv_release_to_graphics(VkvRun *run, char *why, size_t cap)
{
   VkvEnv *e = run->env;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkImageMemoryBarrier2 bars[VKV_MAX_FRAMES];
   VkDependencyInfo dep;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;
   uint32_t i;

   if (e->video_family == e->graphics_family)
      return 0;
   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(release) returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   memset(bars, 0, sizeof(bars));
   for (i = 0u; i < run->frame_count; i++) {
      bars[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bars[i].srcStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
      bars[i].srcAccessMask = VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR |
                              VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR;
      bars[i].dstStageMask = 0u;
      bars[i].dstAccessMask = 0u;
      bars[i].oldLayout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
      bars[i].newLayout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
      bars[i].srcQueueFamilyIndex = e->video_family;
      bars[i].dstQueueFamilyIndex = e->graphics_family;
      bars[i].image = vkv_slot_image(run, i)->image;
      bars[i].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bars[i].subresourceRange.baseMipLevel = 0u;
      bars[i].subresourceRange.levelCount = 1u;
      bars[i].subresourceRange.baseArrayLayer = vkv_slot_layer(run, i);
      bars[i].subresourceRange.layerCount = 1u;
   }
   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   dep.imageMemoryBarrierCount = run->frame_count;
   dep.pImageMemoryBarriers = bars;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the release-to-graphics submission returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 在图形队列上把各槽的层转到 TRANSFER_SRC 并拷贝两个平面，然后算逐帧 CRC。
 * 回 0 表示全部帧与向量的逐帧摘要一致。 */
static int
vkv_run_readback(VkvRun *run, char *why, size_t cap)
{
   VkvEnv *e = run->env;
   VkvPlan *plan = run->plan;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkFence fence = VK_NULL_HANDLE;
   VkImageMemoryBarrier2 *bars;
   VkDependencyInfo dep;
   VkBufferImageCopy regions[2];
   VkMemoryBarrier2 host_bar;
   VkDependencyInfo host_dep;
   VkResult res;
   uint32_t i;
   uint32_t used = 0u;
   int rc = -1;

   if (vkv_release_to_graphics(run, why, cap) != 0)
      return -1;
   bars = (VkImageMemoryBarrier2 *)calloc(run->frame_count, sizeof(bars[0]));
   if (bars == NULL) {
      snprintf(why, cap, "out of host memory for the copy barriers");
      return -1;
   }

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->gfx_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(graphics) returned %d", (int)res);
      free(bars);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   for (i = 0u; i < run->frame_count; i++) {
      memset(&bars[used], 0, sizeof(bars[used]));
      bars[used].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bars[used].srcStageMask = 0u;
      bars[used].srcAccessMask = 0u;
      bars[used].dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
      bars[used].dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
      bars[used].oldLayout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
      bars[used].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      bars[used].srcQueueFamilyIndex =
         e->video_family == e->graphics_family ? VK_QUEUE_FAMILY_IGNORED : e->video_family;
      bars[used].dstQueueFamilyIndex =
         e->video_family == e->graphics_family ? VK_QUEUE_FAMILY_IGNORED : e->graphics_family;
      bars[used].image = vkv_slot_image(run, i)->image;
      bars[used].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bars[used].subresourceRange.baseMipLevel = 0u;
      bars[used].subresourceRange.levelCount = 1u;
      bars[used].subresourceRange.baseArrayLayer = vkv_slot_layer(run, i);
      bars[used].subresourceRange.layerCount = 1u;
      used++;
   }
   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   dep.imageMemoryBarrierCount = used;
   dep.pImageMemoryBarriers = bars;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);

   for (i = 0u; i < run->frame_count; i++) {
      VkDeviceSize row_bytes = (VkDeviceSize)plan->coded_width * plan->coded_height;
      VkDeviceSize uv_offset = (row_bytes + 3u) & ~(VkDeviceSize)3u;

      memset(regions, 0, sizeof(regions));
      regions[0].bufferOffset = 0u;
      regions[0].bufferRowLength = 0u;
      regions[0].bufferImageHeight = 0u;
      regions[0].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_0_BIT;
      regions[0].imageSubresource.mipLevel = 0u;
      regions[0].imageSubresource.baseArrayLayer = vkv_slot_layer(run, i);
      regions[0].imageSubresource.layerCount = 1u;
      regions[0].imageExtent.width = plan->coded_width;
      regions[0].imageExtent.height = plan->coded_height;
      regions[0].imageExtent.depth = 1u;

      regions[1].bufferOffset = uv_offset;
      regions[1].bufferRowLength = 0u;
      regions[1].bufferImageHeight = 0u;
      regions[1].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_1_BIT;
      regions[1].imageSubresource.mipLevel = 0u;
      regions[1].imageSubresource.baseArrayLayer = vkv_slot_layer(run, i);
      regions[1].imageSubresource.layerCount = 1u;
      regions[1].imageExtent.width = plan->coded_width / 2u;
      regions[1].imageExtent.height = plan->coded_height / 2u;
      regions[1].imageExtent.depth = 1u;

      pfn_vkCmdCopyImageToBuffer(cmd, vkv_slot_image(run, i)->image,
                                 VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                 run->readback[i].buffer, 2u, regions);
   }

   memset(&host_bar, 0, sizeof(host_bar));
   host_bar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
   host_bar.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
   host_bar.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
   host_bar.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
   host_bar.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
   memset(&host_dep, 0, sizeof(host_dep));
   host_dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   host_dep.memoryBarrierCount = 1u;
   host_dep.pMemoryBarriers = &host_bar;
   pfn_vkCmdPipelineBarrier2(cmd, &host_dep);

   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateFence returned %d", (int)res);
      goto out;
   }
   res = vkv_submit_wait(e, e->gfx_queue, &cmd, 1u, fence, 10000000000ull);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the copy submission returned %d", (int)res);
      goto out;
   }

   for (i = 0u; i < run->frame_count; i++) {
      VkvFrame *f = &plan->frames[i];
      const uint8_t *map = (const uint8_t *)run->readback[i].map;
      VkDeviceSize row_bytes = (VkDeviceSize)plan->coded_width * plan->coded_height;
      VkDeviceSize uv_offset = (row_bytes + 3u) & ~(VkDeviceSize)3u;
      uint32_t crc = 0xFFFFFFFFu;
      uint32_t row;

      for (row = 0u; row < plan->visible_height; row++) {
         const uint8_t *p = map +
            (VkDeviceSize)(plan->crop_top + row) * plan->coded_width + plan->crop_left;

         crc = vkv_crc32(crc, p, plan->visible_width);
      }
      for (row = 0u; row < plan->visible_height / 2u; row++) {
         const uint8_t *p = map + uv_offset +
            (VkDeviceSize)(plan->crop_top / 2u + row) * plan->coded_width + plan->crop_left;

         crc = vkv_crc32(crc, p, plan->visible_width);
      }
      crc ^= 0xFFFFFFFFu;
      if (crc != f->expected_crc) {
         snprintf(why, cap, "frame %u (display %u): got crc 0x%08x, expected 0x%08x",
                  (unsigned)i, (unsigned)f->display_index, (unsigned)crc,
                  (unsigned)f->expected_crc);
         goto out;
      }
   }
   rc = 0;

out:
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->gfx_pool, 1u, &cmd);
   free(bars);
   return rc;
}

/* 读各帧的查询状态。回 VK_SUCCESS 时 statuses 已填好。 */
static VkResult
vkv_run_read_status(VkvRun *run, VkQueryResultStatusKHR *statuses)
{
   return pfn_vkGetQueryPoolResults(run->env->device, run->query, 0u,
                                    run->frame_count, (size_t)run->frame_count * 4u,
                                    statuses, 4u,
                                    VK_QUERY_RESULT_WITH_STATUS_BIT_KHR |
                                       VK_QUERY_RESULT_WAIT_BIT);
}

/* ------------------------------------------------------------------ */
/* 8. 通用：H.265、VP9、AV1 共用的一次解码                             */
/*    （会话、槽、码流缓冲、逐帧提交与读回；H.264 的路径在上面单独一份）  */
/* ------------------------------------------------------------------ */

#define VKV_MAX_SLOTS 32u

typedef struct {
   bool ok;
   VkVideoCapabilitiesKHR caps;
   VkVideoDecodeCapabilitiesKHR dec;
   VkFormat format;
   VkImageCreateFlags image_flags;
} VkvVideoCaps;

typedef struct VkvDecRun VkvDecRun;

/* 一次解码运行的面。槽图像按槽号各建一张（不用分层图像）：VP9 与 AV1 的表面池是 10，
 * 参考槽会轮换，逐帧读回之后才能复用；H.265 的槽号就是帧号。独立的输出图像只在 AV1
 * 打开胶片颗粒时使用（规则要求输出与重建不是同一张图像）。 */
struct VkvDecRun {
   VkvEnv *e;
   VkVideoProfileInfoKHR *profile;
   VkvVideoCaps caps;
   VkFormat format;
   uint32_t bit_depth;
   VkImageCreateFlags image_flags;
   uint32_t slot_count;
   uint32_t frame_count;
   uint32_t coded_width;
   uint32_t coded_height;
   bool separate_output;

   VkvImage slot[VKV_MAX_SLOTS];
   VkvImage out[VKV_MAX_SLOTS];
   bool slot_gfx[VKV_MAX_SLOTS]; /* 这一槽的归属在图形族（读回之后），下一次提交前要取回 */
   VkImageLayout slot_layout[VKV_MAX_SLOTS]; /* 这一槽当前的布局（读回之后是 TRANSFER_SRC） */
   bool out_gfx[VKV_MAX_SLOTS]; /* 这一槽的输出图像读回过：归属在图形族、布局是 TRANSFER_SRC */

   VkVideoSessionKHR session;
   VkVideoSessionParametersKHR params;
   VkDeviceMemory session_mem[32];
   uint32_t session_mem_count;
   VkQueryPool query;
   VkCommandPool video_pool;
   VkCommandPool gfx_pool;

   VkvBuffer stream[VKV_MAX_FRAMES];
   VkDeviceSize stream_range[VKV_MAX_FRAMES];
   VkvBuffer readback[VKV_MAX_FRAMES];

   bool reset_done;
   int (*record)(VkvDecRun *run, VkCommandBuffer cmd, uint32_t index);
   void *plan;
};

/* 查询一个 profile 的能力与 DPB/DST 用途的格式。成功回 VK_SUCCESS；其余错误码由调用方
 * 判 SKIP/FAIL。格式不是调用方要求的那个时按 VK_ERROR_FORMAT_NOT_SUPPORTED 返回。 */
static VkResult
vkv_video_caps_query(VkvEnv *e, const VkVideoProfileInfoKHR *profile, VkFormat expect_format,
                     void *codec_caps, VkvVideoCaps *out, char *why, size_t cap)
{
   VkVideoDecodeCapabilitiesKHR dec;
   VkVideoCapabilitiesKHR caps;
   VkPhysicalDeviceVideoFormatInfoKHR finfo;
   VkVideoProfileListInfoKHR list;
   VkVideoFormatPropertiesKHR props[8];
   uint32_t count;
   uint32_t i;
   VkResult res;

   memset(out, 0, sizeof(out[0]));
   out->format = VK_FORMAT_UNDEFINED;
   if (pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR == NULL ||
       pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR == NULL) {
      snprintf(why, cap, "the video capability entry points are not available");
      return VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   memset(&dec, 0, sizeof(dec));
   dec.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR;
   dec.pNext = codec_caps;
   memset(&caps, 0, sizeof(caps));
   caps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
   caps.pNext = &dec;
   res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, profile, &caps);
   if (res != VK_SUCCESS) {

      snprintf(why, cap, "vkGetPhysicalDeviceVideoCapabilitiesKHR returned %d", (int)res);
      return res;
   }
   out->caps = caps;
   out->dec = dec;

   memset(&list, 0, sizeof(list));
   list.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_LIST_INFO_KHR;
   list.profileCount = 1u;
   list.pProfiles = profile;
   memset(&finfo, 0, sizeof(finfo));
   finfo.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VIDEO_FORMAT_INFO_KHR;
   finfo.pNext = &list;
   finfo.imageUsage = VK_IMAGE_USAGE_VIDEO_DECODE_DST_BIT_KHR |
                      VK_IMAGE_USAGE_VIDEO_DECODE_DPB_BIT_KHR |
                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   memset(props, 0, sizeof(props));
   for (i = 0u; i < VKV_COUNT_OF(props); i++)
      props[i].sType = VK_STRUCTURE_TYPE_VIDEO_FORMAT_PROPERTIES_KHR;
   count = (uint32_t)VKV_COUNT_OF(props);
   res = pfn_vkGetPhysicalDeviceVideoFormatPropertiesKHR(e->phys, &finfo, &count, props);
   if (res != VK_SUCCESS && res != VK_INCOMPLETE) {
      snprintf(why, cap, "vkGetPhysicalDeviceVideoFormatPropertiesKHR returned %d", (int)res);
      return res;
   }
   for (i = 0u; i < count; i++) {
      if (props[i].format == expect_format) {
         out->format = props[i].format;
         out->image_flags = props[i].imageCreateFlags;
         out->ok = true;
         return VK_SUCCESS;
      }
   }
   if (count != 0u) {
      snprintf(why, cap,
               "the driver reports format 0x%x for decode DPB/DST, the probe needs 0x%x",
               (unsigned)props[0].format, (unsigned)expect_format);
      return VK_ERROR_FORMAT_NOT_SUPPORTED;
   }
   snprintf(why, cap, "the driver reports no video format for decode DPB/DST");
   return VK_ERROR_FORMAT_NOT_SUPPORTED;
}

/* 槽的图像绑定。输出与重建是同一个资源（驱动只报 COINCIDE）；AV1 打开颗粒时输出用
 * 单独的一张图像。 */
static void
vkv_dec_slot_resource(const VkvDecRun *run, uint32_t slot, VkVideoPictureResourceInfoKHR *res,
                      bool output)
{
   memset(res, 0, sizeof(res[0]));
   res->sType = VK_STRUCTURE_TYPE_VIDEO_PICTURE_RESOURCE_INFO_KHR;
   res->codedOffset.x = 0;
   res->codedOffset.y = 0;
   res->codedExtent.width = run->coded_width;
   res->codedExtent.height = run->coded_height;
   res->baseArrayLayer = 0u;
   res->imageViewBinding = (output && run->separate_output
                                ? run->out[slot].view : run->slot[slot].view);
}

/* 建会话、绑定内存、建参数集对象、查询池、槽图像、码流与读回缓冲、命令池。
 * frame_bytes 是每帧的码流字节数（用于码流缓冲的尺寸）；params_pnext 是参数集创建结构
 * 的编码专用部分，VP9 没有参数集对象时传 NULL。成功回 0。 */
static int
vkv_dec_create(VkvDecRun *run, VkvEnv *e, VkVideoProfileInfoKHR *profile,
               const VkvVideoCaps *caps, uint32_t bit_depth, uint32_t slot_count,
               uint32_t frame_count, uint32_t coded_width, uint32_t coded_height,
               const uint32_t *frame_bytes, bool separate_output, const void *params_pnext,
               int (*record)(VkvDecRun *, VkCommandBuffer, uint32_t), void *plan,
               char *why, size_t cap)
{
   VkVideoSessionCreateInfoKHR sinfo;
   VkVideoSessionMemoryRequirementsKHR *reqs = NULL;
   VkBindVideoSessionMemoryInfoKHR *binds = NULL;
   uint32_t req_count = 0u;
   VkVideoSessionParametersCreateInfoKHR pinfo;
   VkQueryPoolCreateInfo qinfo;
   VkCommandPoolCreateInfo poolinfo;
   uint32_t i;
   VkResult res;
   VkDeviceSize align;
   VkDeviceSize plane_bytes;
   VkDeviceSize uv_offset;
   VkDeviceSize readback_bytes;

   memset(run, 0, sizeof(run[0]));
   run->e = e;
   run->profile = profile;
   run->caps = caps[0];
   run->format = caps->format;
   run->bit_depth = bit_depth;
   run->image_flags = caps->image_flags;
   run->slot_count = slot_count;
   run->frame_count = frame_count;
   run->coded_width = coded_width;
   run->coded_height = coded_height;
   run->separate_output = separate_output;
   run->record = record;
   run->plan = plan;

   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_CREATE_INFO_KHR;
   sinfo.queueFamilyIndex = e->video_family;
   sinfo.flags = VK_VIDEO_SESSION_CREATE_INLINE_QUERIES_BIT_KHR;
   sinfo.pVideoProfile = profile;
   sinfo.pictureFormat = caps->format;
   sinfo.maxCodedExtent.width = coded_width;
   sinfo.maxCodedExtent.height = coded_height;
   sinfo.referencePictureFormat = caps->format;
   /* 会话的槽数与活动参考数按设备报出的能力取：绑定与引用的槽号都必须小于
    * maxDpbSlots，活动参考数不得超过 maxActiveReferencePictures。 */
   if (slot_count > run->caps.caps.maxDpbSlots) {
      snprintf(why, cap,
               "the probe needs %u DPB slot(s), the device reports %u",
               (unsigned)slot_count, (unsigned)run->caps.caps.maxDpbSlots);
      return -1;
   }
   sinfo.maxDpbSlots = slot_count;
   sinfo.maxActiveReferencePictures = run->caps.caps.maxActiveReferencePictures < slot_count
                          ? run->caps.caps.maxActiveReferencePictures : slot_count;
   if (sinfo.maxActiveReferencePictures == 0u) {
      snprintf(why, cap, "the device reports no active reference picture");
      return -1;
   }
   sinfo.pStdHeaderVersion = &run->caps.caps.stdHeaderVersion;
   res = pfn_vkCreateVideoSessionKHR(e->device, &sinfo, NULL, &run->session);
   if (res != VK_SUCCESS) {
      snprintf(why, cap,
               "vkCreateVideoSessionKHR returned %d (extent %ux%u, caps %ux%u..%ux%u, "
               "dpb %u, refs %u)", (int)res, (unsigned)coded_width, (unsigned)coded_height,
               (unsigned)run->caps.caps.minCodedExtent.width,
               (unsigned)run->caps.caps.minCodedExtent.height,
               (unsigned)run->caps.caps.maxCodedExtent.width,
               (unsigned)run->caps.caps.maxCodedExtent.height,
               (unsigned)sinfo.maxDpbSlots,
               (unsigned)sinfo.maxActiveReferencePictures);
      return -1;
   }

   pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, run->session, &req_count, NULL);
   if (req_count != 0u) {
      reqs = (VkVideoSessionMemoryRequirementsKHR *)calloc(req_count, sizeof(reqs[0]));
      binds = (VkBindVideoSessionMemoryInfoKHR *)calloc(req_count, sizeof(binds[0]));
      if (reqs == NULL || binds == NULL) {
         snprintf(why, cap, "out of host memory for the session memory bindings");
         goto fail;
      }
      for (i = 0u; i < req_count; i++)
         reqs[i].sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_MEMORY_REQUIREMENTS_KHR;
      pfn_vkGetVideoSessionMemoryRequirementsKHR(e->device, run->session, &req_count, reqs);
      for (i = 0u; i < req_count; i++) {
         VkMemoryAllocateInfo alloc;
         uint32_t mtype = 0u;
         VkDeviceMemory mem = VK_NULL_HANDLE;

         for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
            if ((reqs[i].memoryRequirements.memoryTypeBits & (1u << mtype)) != 0u &&
                (e->mem.memoryTypes[mtype].propertyFlags &
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) != 0u)
               break;
         }
         if (mtype == e->mem.memoryTypeCount) {
            for (mtype = 0u; mtype < e->mem.memoryTypeCount; mtype++) {
               if ((reqs[i].memoryRequirements.memoryTypeBits & (1u << mtype)) != 0u)
                  break;
            }
         }
         if (mtype == e->mem.memoryTypeCount) {
            snprintf(why, cap, "no memory type allowed for session binding %u", (unsigned)i);
            goto fail;
         }
         memset(&alloc, 0, sizeof(alloc));
         alloc.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
         alloc.allocationSize = reqs[i].memoryRequirements.size;
         alloc.memoryTypeIndex = mtype;
         binds[i].sType = VK_STRUCTURE_TYPE_BIND_VIDEO_SESSION_MEMORY_INFO_KHR;
         binds[i].memoryBindIndex = reqs[i].memoryBindIndex;
         binds[i].memorySize = reqs[i].memoryRequirements.size;
         res = pfn_vkAllocateMemory(e->device, &alloc, NULL, &mem);
         if (res != VK_SUCCESS) {
            snprintf(why, cap, "session binding %u: vkAllocateMemory returned %d",
                     (unsigned)i, (int)res);
            goto fail;
         }
         binds[i].memory = mem;
         if (run->session_mem_count < VKV_COUNT_OF(run->session_mem))
            run->session_mem[run->session_mem_count++] = mem;
      }
      res = pfn_vkBindVideoSessionMemoryKHR(e->device, run->session, req_count, binds);
      if (res != VK_SUCCESS) {
         for (i = 0u; i < req_count; i++) {
            if (binds[i].memory != VK_NULL_HANDLE)
               pfn_vkFreeMemory(e->device, binds[i].memory, NULL);
         }
         snprintf(why, cap, "vkBindVideoSessionMemoryKHR returned %d", (int)res);
         goto fail;
      }
   }
   free(binds);
   free(reqs);
   binds = NULL;
   reqs = NULL;

   if (params_pnext != NULL) {
      memset(&pinfo, 0, sizeof(pinfo));
      pinfo.sType = VK_STRUCTURE_TYPE_VIDEO_SESSION_PARAMETERS_CREATE_INFO_KHR;
      pinfo.pNext = params_pnext;
      pinfo.videoSession = run->session;
      res = pfn_vkCreateVideoSessionParametersKHR(e->device, &pinfo, NULL, &run->params);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkCreateVideoSessionParametersKHR returned %d", (int)res);
         goto fail;
      }
   }

   memset(&qinfo, 0, sizeof(qinfo));
   qinfo.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
   qinfo.pNext = profile;
   qinfo.queryType = VK_QUERY_TYPE_RESULT_STATUS_ONLY_KHR;
   qinfo.queryCount = frame_count;
   res = pfn_vkCreateQueryPool(e->device, &qinfo, NULL, &run->query);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateQueryPool returned %d", (int)res);
      goto fail;
   }

   for (i = 0u; i < slot_count; i++) {
      if (vkv_image_create(e, caps->format, caps->image_flags, profile,
                           (VkExtent2D){coded_width, coded_height}, 1u,
                           VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR,
                           &run->slot[i], why, cap) != 0)
         goto fail;
      run->slot_layout[i] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
      if (separate_output) {
         if (vkv_image_create(e, caps->format, caps->image_flags, profile,
                              (VkExtent2D){coded_width, coded_height}, 1u,
                              VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR,
                              &run->out[i], why, cap) != 0)
            goto fail;
      }
   }

   align = run->caps.caps.minBitstreamBufferSizeAlignment != 0u
              ? run->caps.caps.minBitstreamBufferSizeAlignment : 1u;
   for (i = 0u; i < frame_count; i++) {
      VkDeviceSize need = (VkDeviceSize)(frame_bytes[i] != 0u ? frame_bytes[i] : 1u);
      VkDeviceSize range = (need + align - 1u) / align * align;

      if (vkv_buffer_create(e, profile, VK_BUFFER_USAGE_VIDEO_DECODE_SRC_BIT_KHR,
                            range, true, &run->stream[i], why, cap) != 0)
         goto fail;
      run->stream_range[i] = range;
   }

   plane_bytes = (VkDeviceSize)coded_width * coded_height *
                 (bit_depth > 8u ? 2u : 1u);
   uv_offset = (plane_bytes + 3u) & ~(VkDeviceSize)3u;
   readback_bytes = uv_offset + plane_bytes / 2u;
   for (i = 0u; i < frame_count; i++) {
      if (vkv_buffer_create(e, NULL, VK_BUFFER_USAGE_TRANSFER_DST_BIT, readback_bytes, true,
                            &run->readback[i], why, cap) != 0)
         goto fail;
   }

   memset(&poolinfo, 0, sizeof(poolinfo));
   poolinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolinfo.queueFamilyIndex = e->video_family;
   poolinfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   res = pfn_vkCreateCommandPool(e->device, &poolinfo, NULL, &run->video_pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateCommandPool(video) returned %d", (int)res);
      goto fail;
   }
   memset(&poolinfo, 0, sizeof(poolinfo));
   poolinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   poolinfo.queueFamilyIndex = e->graphics_family;
   poolinfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   res = pfn_vkCreateCommandPool(e->device, &poolinfo, NULL, &run->gfx_pool);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkCreateCommandPool(graphics) returned %d", (int)res);
      goto fail;
   }
   return 0;

fail:
   free(binds);
   free(reqs);
   return -1;
}

static void
vkv_dec_destroy(VkvDecRun *run)
{
   VkvEnv *e = run->e;
   uint32_t i;

   if (run->video_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run->video_pool, NULL);
   if (run->gfx_pool != VK_NULL_HANDLE)
      pfn_vkDestroyCommandPool(e->device, run->gfx_pool, NULL);
   for (i = 0u; i < run->frame_count; i++) {
      vkv_buffer_destroy(e, &run->readback[i]);
      vkv_buffer_destroy(e, &run->stream[i]);
   }
   for (i = 0u; i < run->slot_count; i++) {
      if (run->separate_output)
         vkv_image_destroy(e, &run->out[i]);
      vkv_image_destroy(e, &run->slot[i]);
   }
   if (run->query != VK_NULL_HANDLE)
      pfn_vkDestroyQueryPool(e->device, run->query, NULL);
   if (run->params != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionParametersKHR(e->device, run->params, NULL);
   if (run->session != VK_NULL_HANDLE)
      pfn_vkDestroyVideoSessionKHR(e->device, run->session, NULL);
   for (i = 0u; i < run->session_mem_count; i++) {
      if (run->session_mem[i] != VK_NULL_HANDLE)
         pfn_vkFreeMemory(e->device, run->session_mem[i], NULL);
   }
   memset(run, 0, sizeof(run[0]));
}

/* 查询池复位：每个会话建好之后、第一次使用之前单独提交一次（与 H.264 的路径同一做法）。 */
static int
vkv_dec_reset_query(VkvDecRun *run, char *why, size_t cap)
{
   VkvEnv *e = run->e;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(reset) returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   pfn_vkCmdResetQueryPool(cmd, run->query, 0u, run->frame_count);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the query pool reset submission returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 在一次编码范围里连解多帧并一次提交（AV1 的帧数不超过表面池时用；这样参考槽在同
 * 一个范围里建立并沿用）。query_indices 是要解的计划项序号。 */
static int
vkv_dec_decode_batch(VkvDecRun *run, const uint32_t *indices, uint32_t count,
                     char *why, size_t cap)
{
   VkvEnv *e = run->e;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkVideoBeginCodingInfoKHR begin_info;
   VkVideoReferenceSlotInfoKHR slots[VKV_MAX_SLOTS];
   VkVideoPictureResourceInfoKHR resources[VKV_MAX_SLOTS];
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;
   uint32_t i;

   if (!run->reset_done && vkv_dec_reset_query(run, why, cap) != 0)
      return -1;
   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   for (i = 0u; i < run->slot_count; i++) {
      vkv_dec_slot_resource(run, i, &resources[i], false);
      memset(&slots[i], 0, sizeof(slots[i]));
      slots[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      slots[i].slotIndex = (int32_t)i;
      slots[i].pPictureResource = &resources[i];
   }
   memset(&begin_info, 0, sizeof(begin_info));
   begin_info.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR;
   begin_info.videoSession = run->session;
   begin_info.videoSessionParameters = run->params;
   begin_info.referenceSlotCount = run->slot_count;
   begin_info.pReferenceSlots = slots;
   pfn_vkCmdBeginVideoCodingKHR(cmd, &begin_info);
   if (!run->reset_done) {
      VkVideoCodingControlInfoKHR control;

      memset(&control, 0, sizeof(control));
      control.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
      control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;
      pfn_vkCmdControlVideoCodingKHR(cmd, &control);
      run->reset_done = true;
   }
   for (i = 0u; i < count; i++)
      run->record(run, cmd, indices[i]);
   {
      VkVideoEndCodingInfoKHR end;

      memset(&end, 0, sizeof(end));
      end.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR;
      pfn_vkCmdEndVideoCodingKHR(cmd, &end);
   }
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the batched decode submission returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 把一帧的码流拷进它的缓冲（缓冲已按驱动的对齐取整，尾部补零）。 */
static int
vkv_dec_bind_stream(VkvDecRun *run, uint32_t index, const uint8_t *data, uint32_t bytes,
                    char *why, size_t cap)
{
   if (run->stream[index].map == NULL) {
      snprintf(why, cap, "the bitstream buffer is not host visible");
      return -1;
   }
   memset(run->stream[index].map, 0, (size_t)run->stream[index].size);
   if (bytes > run->stream[index].size)
      bytes = (uint32_t)run->stream[index].size;
   if (bytes != 0u)
      memcpy(run->stream[index].map, data, (size_t)bytes);
   return 0;
}

/* 记一帧的解码并提交到视频队列，等栅栏。reset 为真时先记一次会话复位（会话新建之后、
 * 第一次解码之前必须复位）。复位只按会话做一次。 */
static int
vkv_dec_decode_frame(VkvDecRun *run, uint32_t index, bool reset, char *why, size_t cap)
{
   VkvEnv *e = run->e;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkVideoBeginCodingInfoKHR begin_info;
   VkVideoReferenceSlotInfoKHR slots[VKV_MAX_SLOTS];
   VkVideoPictureResourceInfoKHR resources[VKV_MAX_SLOTS];
   VkImageMemoryBarrier2 acq[2u * VKV_MAX_SLOTS];
   VkDependencyInfo dep;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;
   uint32_t i;
   uint32_t acq_count = 0u;

   if (!run->reset_done && vkv_dec_reset_query(run, why, cap) != 0)
      return -1;
   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);

   /* 读回之后槽的归属在图形族：下一次使用之前取回视频族。 */
   memset(acq, 0, sizeof(acq));
   for (i = 0u; i < run->slot_count; i++) {
      if (!run->slot_gfx[i])
         continue;
      acq[acq_count].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      acq[acq_count].srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
      acq[acq_count].srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
      acq[acq_count].dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
      acq[acq_count].dstAccessMask = VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR |
                                     VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR;
      acq[acq_count].oldLayout = run->slot_layout[i];
      acq[acq_count].newLayout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
      acq[acq_count].srcQueueFamilyIndex = e->graphics_family;
      acq[acq_count].dstQueueFamilyIndex = e->video_family;
      acq[acq_count].image = run->slot[i].image;
      acq[acq_count].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      acq[acq_count].subresourceRange.levelCount = 1u;
      acq[acq_count].subresourceRange.layerCount = 1u;
      acq_count++;
      run->slot_gfx[i] = false;
      run->slot_layout[i] = VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR;
   }
   /* 读回过的输出图像（带胶片颗粒的帧）同样取回视频族，布局回到解码输出。 */
   for (i = 0u; i < run->slot_count; i++) {
      if (!run->separate_output || !run->out_gfx[i])
         continue;
      acq[acq_count].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      acq[acq_count].srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
      acq[acq_count].srcAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
      acq[acq_count].dstStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
      acq[acq_count].dstAccessMask = VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR;
      acq[acq_count].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      acq[acq_count].newLayout = VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR;
      acq[acq_count].srcQueueFamilyIndex = e->graphics_family;
      acq[acq_count].dstQueueFamilyIndex = e->video_family;
      acq[acq_count].image = run->out[i].image;
      acq[acq_count].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      acq[acq_count].subresourceRange.levelCount = 1u;
      acq[acq_count].subresourceRange.layerCount = 1u;
      acq_count++;
      run->out_gfx[i] = false;
   }
   if (acq_count != 0u) {
      memset(&dep, 0, sizeof(dep));
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = acq_count;
      dep.pImageMemoryBarriers = acq;
      pfn_vkCmdPipelineBarrier2(cmd, &dep);
   }

   for (i = 0u; i < run->slot_count; i++) {
      vkv_dec_slot_resource(run, i, &resources[i], false);
      memset(&slots[i], 0, sizeof(slots[i]));
      slots[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      slots[i].slotIndex = (int32_t)i;
      slots[i].pPictureResource = &resources[i];
   }
   memset(&begin_info, 0, sizeof(begin_info));
   begin_info.sType = VK_STRUCTURE_TYPE_VIDEO_BEGIN_CODING_INFO_KHR;
   begin_info.videoSession = run->session;
   begin_info.videoSessionParameters = run->params;
   begin_info.referenceSlotCount = run->slot_count;
   begin_info.pReferenceSlots = slots;
   pfn_vkCmdBeginVideoCodingKHR(cmd, &begin_info);
   if (reset && !run->reset_done) {
      VkVideoCodingControlInfoKHR control;

      memset(&control, 0, sizeof(control));
      control.sType = VK_STRUCTURE_TYPE_VIDEO_CODING_CONTROL_INFO_KHR;
      control.flags = VK_VIDEO_CODING_CONTROL_RESET_BIT_KHR;
      pfn_vkCmdControlVideoCodingKHR(cmd, &control);
      run->reset_done = true;
   }
   run->record(run, cmd, index);
   {
      VkVideoEndCodingInfoKHR end;

      memset(&end, 0, sizeof(end));
      end.sType = VK_STRUCTURE_TYPE_VIDEO_END_CODING_INFO_KHR;
      pfn_vkCmdEndVideoCodingKHR(cmd, &end);
   }
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "frame %u: the decode submission returned %d", (unsigned)index,
               (int)res);
      return -1;
   }
   return 0;
}

static VkResult
vkv_dec_read_status(VkvDecRun *run, uint32_t index, VkQueryResultStatusKHR *status)
{
   return pfn_vkGetQueryPoolResults(run->e->device, run->query, index, 1u, 4u, status, 4u,
                                    VK_QUERY_RESULT_WITH_STATUS_BIT_KHR |
                                       VK_QUERY_RESULT_WAIT_BIT);
}

/* 把一帧（或它的一张输出图像）读回它的缓冲：视频队列上交出归属（只有图像还在视频族时
 * 才做这一步），图形队列上取回、转到 TRANSFER_SRC 并拷两个平面。layout 是图像当前的
 * 布局；already_gfx 表示这一张的归属已经在图形族（同一槽被 show_existing 或后面的帧
 * 再读一次时）。 */
static int
vkv_dec_copy_frame(VkvDecRun *run, uint32_t index, VkImage image, VkImageLayout layout,
                   bool already_gfx, char *why, size_t cap)
{
   VkvEnv *e = run->e;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkImageMemoryBarrier2 bar;
   VkDependencyInfo dep;
   VkBufferImageCopy regions[2];
   VkMemoryBarrier2 host_bar;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;
   VkDeviceSize plane_bytes = (VkDeviceSize)run->coded_width * run->coded_height *
                              (run->bit_depth > 8u ? 2u : 1u);
   VkDeviceSize uv_offset = (plane_bytes + 3u) & ~(VkDeviceSize)3u;

   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   if (!already_gfx) {
      memset(&cinfo, 0, sizeof(cinfo));
      cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
      cinfo.commandPool = run->video_pool;
      cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
      cinfo.commandBufferCount = 1u;
      res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "vkAllocateCommandBuffers(release) returned %d", (int)res);
         return -1;
      }
      pfn_vkBeginCommandBuffer(cmd, &begin);
      memset(&bar, 0, sizeof(bar));
      bar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
      bar.srcStageMask = VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR;
      bar.srcAccessMask = VK_ACCESS_2_VIDEO_DECODE_WRITE_BIT_KHR;
      bar.dstStageMask = 0u;
      bar.dstAccessMask = 0u;
      bar.oldLayout = layout;
      bar.newLayout = layout;
      bar.srcQueueFamilyIndex = e->video_family;
      bar.dstQueueFamilyIndex = e->graphics_family;
      bar.image = image;
      bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
      bar.subresourceRange.levelCount = 1u;
      bar.subresourceRange.layerCount = 1u;
      memset(&dep, 0, sizeof(dep));
      dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
      dep.imageMemoryBarrierCount = 1u;
      dep.pImageMemoryBarriers = &bar;
      pfn_vkCmdPipelineBarrier2(cmd, &dep);
      pfn_vkEndCommandBuffer(cmd);
      res = vkv_new_fence(e, &fence);
      if (res == VK_SUCCESS)
         res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
      if (fence != VK_NULL_HANDLE)
         pfn_vkDestroyFence(e->device, fence, NULL);
      pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
      if (res != VK_SUCCESS) {
         snprintf(why, cap, "frame %u: the release-to-graphics submission returned %d",
                  (unsigned)index, (int)res);
         return -1;
      }
   }

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->gfx_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(graphics) returned %d", (int)res);
      return -1;
   }
   pfn_vkBeginCommandBuffer(cmd, &begin);
   memset(&bar, 0, sizeof(bar));
   bar.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
   bar.srcStageMask = 0u;
   bar.srcAccessMask = 0u;
   bar.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
   bar.dstAccessMask = VK_ACCESS_2_TRANSFER_READ_BIT;
   bar.oldLayout = layout;
   bar.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
   bar.srcQueueFamilyIndex =
      already_gfx ? VK_QUEUE_FAMILY_IGNORED : e->video_family;
   bar.dstQueueFamilyIndex =
      already_gfx ? VK_QUEUE_FAMILY_IGNORED : e->graphics_family;
   bar.image = image;
   bar.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
   bar.subresourceRange.levelCount = 1u;
   bar.subresourceRange.layerCount = 1u;
   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   dep.imageMemoryBarrierCount = 1u;
   dep.pImageMemoryBarriers = &bar;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);

   memset(regions, 0, sizeof(regions));
   regions[0].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_0_BIT;
   regions[0].imageSubresource.layerCount = 1u;
   regions[0].imageExtent.width = run->coded_width;
   regions[0].imageExtent.height = run->coded_height;
   regions[0].imageExtent.depth = 1u;
   regions[1].bufferOffset = uv_offset;
   regions[1].imageSubresource.aspectMask = VK_IMAGE_ASPECT_PLANE_1_BIT;
   regions[1].imageSubresource.layerCount = 1u;
   regions[1].imageExtent.width = run->coded_width / 2u;
   regions[1].imageExtent.height = run->coded_height / 2u;
   regions[1].imageExtent.depth = 1u;
   pfn_vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                              run->readback[index].buffer, 2u, regions);

   memset(&host_bar, 0, sizeof(host_bar));
   host_bar.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
   host_bar.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
   host_bar.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
   host_bar.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
   host_bar.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
   memset(&dep, 0, sizeof(dep));
   dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
   dep.memoryBarrierCount = 1u;
   dep.pMemoryBarriers = &host_bar;
   pfn_vkCmdPipelineBarrier2(cmd, &dep);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->gfx_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->gfx_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "frame %u: the copy submission returned %d", (unsigned)index,
               (int)res);
      return -1;
   }
   {
      uint32_t i;

      for (i = 0u; i < run->slot_count; i++) {
         if (run->slot[i].image == image) {
            run->slot_gfx[i] = true;
            run->slot_layout[i] = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
         }
         if (run->separate_output && run->out[i].image == image)
            run->out_gfx[i] = true;
      }
   }
   return 0;
}

/* 裁剪后亮度行在前、色度行在后，按样本算 CRC32。10 位的样值按向量头的口径换成 P010
 * 的 16 位小端（v << 6）。 */
static uint32_t
vkv_image_crc(const VkvDecRun *run, const uint8_t *map, uint32_t visible_width,
              uint32_t visible_height, uint32_t crop_left, uint32_t crop_top)
{
   VkDeviceSize sample = run->bit_depth > 8u ? 2u : 1u;
   VkDeviceSize plane_bytes = (VkDeviceSize)run->coded_width * run->coded_height * sample;
   VkDeviceSize uv_offset = (plane_bytes + 3u) & ~(VkDeviceSize)3u;
   uint32_t crc = 0xFFFFFFFFu;
   uint32_t row;
   uint32_t x;

   for (row = 0u; row < visible_height; row++) {
      const uint8_t *p = map + ((VkDeviceSize)crop_top + row) * run->coded_width * sample +
                         (VkDeviceSize)crop_left * sample;

      if (run->bit_depth > 8u) {
         for (x = 0u; x < visible_width; x++) {
            uint16_t v = ((const uint16_t *)p)[x];

            crc = vkv_crc32(crc, (const uint8_t *)&v, 2u);
         }
      } else {
         crc = vkv_crc32(crc, p, visible_width);
      }
   }
   for (row = 0u; row < visible_height / 2u; row++) {
      const uint8_t *p = map + uv_offset +
                         ((VkDeviceSize)(crop_top / 2u) + row) * run->coded_width * sample +
                         (VkDeviceSize)crop_left * sample;

      if (run->bit_depth > 8u) {
         for (x = 0u; x < visible_width; x++) {
            uint16_t v = ((const uint16_t *)p)[x];

            crc = vkv_crc32(crc, (const uint8_t *)&v, 2u);
         }
      } else {
         crc = vkv_crc32(crc, p, visible_width);
      }
   }
   crc ^= 0xFFFFFFFFu;
   return crc;
}

/* AV1 的逐帧摘要：Y、U、V 三个平面的可见区，8 位每样本 1 字节、10 位每样本 2 字节
 * 小端（不带 P010 的左移）。色度在 NV12/P010 里交错存放，按 U、V 分别取。 */
static void
vkv_image_md5(const VkvDecRun *run, const uint8_t *map, uint32_t visible_width,
              uint32_t visible_height, char hex[33])
{
   VkDeviceSize sample = run->bit_depth > 8u ? 2u : 1u;
   VkDeviceSize plane_bytes = (VkDeviceSize)run->coded_width * run->coded_height * sample;
   VkDeviceSize uv_offset = (plane_bytes + 3u) & ~(VkDeviceSize)3u;
   VPA_MD5 ctx;
   uint8_t digest[VPA_MD5_DIGEST_BYTES];
   uint32_t plane;
   uint32_t row;
   uint32_t x;

   VpaMd5Init(&ctx);
   for (plane = 0u; plane < 3u; plane++) {
      uint32_t w = (plane == 0u) ? visible_width : visible_width / 2u;
      uint32_t h = (plane == 0u) ? visible_height : visible_height / 2u;

      for (row = 0u; row < h; row++) {
         const uint8_t *p;

         if (plane == 0u) {
            p = map + (VkDeviceSize)row * run->coded_width * sample;
         } else {
            p = map + uv_offset +
                (VkDeviceSize)row * run->coded_width * sample +
                (VkDeviceSize)(plane - 1u) * sample;
         }
         for (x = 0u; x < w; x++) {
            if (run->bit_depth > 8u) {
               /* G10X6 的 16 位字里 10 位样值在高 10 位；向量头的 MD5 用原始 10 位值。
                * 亮度每个样本一个字；色度两个分量交错，同一分量隔一个字取一个。 */
               uint32_t word = (plane == 0u) ? x : x * 2u;
               uint16_t v = (uint16_t)((((const uint16_t *)p)[word] >> 6) & 0x3FFu);

               VpaMd5Update(&ctx, (const uint8_t *)&v, 2u);
            } else if (plane == 0u) {
               VpaMd5Update(&ctx, p + x, 1u);
            } else {
               VpaMd5Update(&ctx, p + 2u * x, 1u);
            }
         }
      }
   }
   VpaMd5Final(&ctx, digest);
   VpaMd5Hex(digest, hex);
}

/* ------------------------------------------------------------------ */
/* 9. -caps                                                            */
/* ------------------------------------------------------------------ */

static void
vkv_test_caps(VkvEnv *e)
{
   VkvH264Caps caps;
   char why[256];
   VkResult res;
   uint32_t i;

   if (!e->dev_video_decode_queue || !e->dev_video_decode_h264) {
      vkv_test("caps-extensions", VKV_SKIP,
               "the device does not expose VK_KHR_video_decode_queue and "
               "VK_KHR_video_decode_h264");
   } else {
      vkv_test("caps-extensions", VKV_PASS,
               "video_decode_queue and video_decode_h264 are present "
               "(instance video_queue=%d), maintenance1=%d maintenance2=%d sync2=%d",
               (int)e->inst_video_queue, (int)e->dev_maint1, (int)e->dev_maint2,
               (int)e->dev_sync2);
   }

   if (!e->has_video_family) {
      vkv_test("caps-video-queue", VKV_SKIP,
               "no queue family reports VK_QUEUE_VIDEO_DECODE_BIT_KHR");
   } else if (!e->has_video_h264) {
      vkv_test("caps-video-queue", VKV_SKIP,
               "queue family %u has the video decode bit but reports no H.264 operation",
               (unsigned)e->video_family);
   } else {
      vkv_test("caps-video-queue", VKV_PASS,
               "queue family %u reports VIDEO_DECODE and the H.264 decode operation",
               (unsigned)e->video_family);
   }

   /* H.264 能力：三个 profile 各查一次，报出的数值取自驱动。 */
   {
      static const struct {
         StdVideoH264ProfileIdc profile;
         const char *name;
         uint32_t idc;
      } profiles[] = {
         {STD_VIDEO_H264_PROFILE_IDC_BASELINE, "baseline", 66u},
         {STD_VIDEO_H264_PROFILE_IDC_MAIN, "main", 77u},
         {STD_VIDEO_H264_PROFILE_IDC_HIGH, "high", 100u},
      };
      uint32_t found = 0u;
      uint32_t idcs = 0u;

      for (i = 0u; i < VKV_COUNT_OF(profiles); i++) {
         why[0] = '\0';
         res = vkv_h264_caps_query(e, profiles[i].profile, &caps, why, sizeof(why));
         if (res == VK_SUCCESS) {
            found++;
            idcs = idcs | (1u << i);
            vkv_info("H.264 %s: maxDpbSlots %u, maxActiveReferencePictures %u, "
                     "maxCodedExtent %ux%u, minCodedExtent %ux%u, "
                     "minBitstreamAlignment %llu/%llu, pictureAccessGranularity %ux%u",
                     profiles[i].name, (unsigned)caps.caps.maxDpbSlots,
                     (unsigned)caps.caps.maxActiveReferencePictures,
                     (unsigned)caps.caps.maxCodedExtent.width,
                     (unsigned)caps.caps.maxCodedExtent.height,
                     (unsigned)caps.caps.minCodedExtent.width,
                     (unsigned)caps.caps.minCodedExtent.height,
                     (unsigned long long)caps.caps.minBitstreamBufferOffsetAlignment,
                     (unsigned long long)caps.caps.minBitstreamBufferSizeAlignment,
                     (unsigned)caps.caps.pictureAccessGranularity.width,
                     (unsigned)caps.caps.pictureAccessGranularity.height);
         }
      }
      if (found == 0u) {
         vkv_test("caps-h264", VKV_SKIP,
                  "no H.264 decode profile is reported by this driver (%s)", why);
      } else {
         vkv_test("caps-h264", VKV_PASS,
                  "profiles=%s maxDpbSlots=%u maxActiveReferences=%u "
                  "decodeFlags=0x%x format=0x%x stdHeader=%s/%u",
                  idcs == 7u ? "baseline,main,high" : (idcs == 1u ? "baseline" : "partial"),
                  (unsigned)caps.caps.maxDpbSlots,
                  (unsigned)caps.caps.maxActiveReferencePictures,
                  (unsigned)caps.dec.flags, (unsigned)caps.format,
                  caps.caps.stdHeaderVersion.extensionName,
                  (unsigned)caps.caps.stdHeaderVersion.specVersion);
      }
   }

   /* 其余三种格式：本探针尚未实现它们的解码，能力查询本身是通用的。 */
   {
      StdVideoH265ProfileIdc h265_main = STD_VIDEO_H265_PROFILE_IDC_MAIN;
      StdVideoVP9Profile vp9_profile = STD_VIDEO_VP9_PROFILE_0;
      StdVideoAV1Profile av1_profile = STD_VIDEO_AV1_PROFILE_MAIN;
      VkVideoProfileInfoKHR p;
      VkVideoDecodeH265ProfileInfoKHR h265;
      VkVideoDecodeVP9ProfileInfoKHR vp9;
      VkVideoDecodeAV1ProfileInfoKHR av1;
      VkVideoCapabilitiesKHR vcaps;
      VkVideoDecodeCapabilitiesKHR dcap;
      VkVideoDecodeH265CapabilitiesKHR h265cap;
      VkVideoDecodeVP9CapabilitiesKHR vp9cap;
      VkVideoDecodeAV1CapabilitiesKHR av1cap;

      /* H.265 Main */
      memset(&h265, 0, sizeof(h265));
      h265.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PROFILE_INFO_KHR;
      h265.stdProfileIdc = h265_main;
      memset(&p, 0, sizeof(p));
      p.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
      p.pNext = &h265;
      p.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR;
      p.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
      p.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      p.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      memset(&h265cap, 0, sizeof(h265cap));
      h265cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_CAPABILITIES_KHR;
      memset(&dcap, 0, sizeof(dcap));
      dcap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR;
      dcap.pNext = &h265cap;
      memset(&vcaps, 0, sizeof(vcaps));
      vcaps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
      vcaps.pNext = &dcap;
      why[0] = '\0';
      res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &p, &vcaps);
      if (res == VK_SUCCESS)
         vkv_test("caps-h265", VKV_PASS,
                  "maxDpbSlots=%u maxActiveReferences=%u maxLevelIdc=%d",
                  (unsigned)vcaps.maxDpbSlots,
                  (unsigned)vcaps.maxActiveReferencePictures, (int)h265cap.maxLevelIdc);
      else if (res == VK_ERROR_VIDEO_PROFILE_CODEC_NOT_SUPPORTED_KHR)
         vkv_test("caps-h265", VKV_SKIP, "the H.265 decode profile is not reported");
      else
         vkv_test("caps-h265", VKV_FAIL, "vkGetPhysicalDeviceVideoCapabilitiesKHR=%d", (int)res);

      /* VP9 profile 0 */
      memset(&vp9, 0, sizeof(vp9));
      vp9.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_PROFILE_INFO_KHR;
      vp9.stdProfile = vp9_profile;
      memset(&p, 0, sizeof(p));
      p.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
      p.pNext = &vp9;
      p.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR;
      p.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
      p.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      p.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      memset(&vp9cap, 0, sizeof(vp9cap));
      vp9cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_CAPABILITIES_KHR;
      memset(&dcap, 0, sizeof(dcap));
      dcap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR;
      dcap.pNext = &vp9cap;
      memset(&vcaps, 0, sizeof(vcaps));
      vcaps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
      vcaps.pNext = &dcap;
      res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &p, &vcaps);
      if (res == VK_SUCCESS)
         vkv_test("caps-vp9", VKV_PASS,
                  "maxDpbSlots=%u maxActiveReferences=%u maxLevel=%d",
                  (unsigned)vcaps.maxDpbSlots,
                  (unsigned)vcaps.maxActiveReferencePictures, (int)vp9cap.maxLevel);
      else
         vkv_test("caps-vp9", VKV_SKIP, "the VP9 decode profile is not reported (%d)",
                  (int)res);

      /* AV1 Main */
      memset(&av1, 0, sizeof(av1));
      av1.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PROFILE_INFO_KHR;
      av1.stdProfile = av1_profile;
      av1.filmGrainSupport = VK_FALSE;
      memset(&p, 0, sizeof(p));
      p.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
      p.pNext = &av1;
      p.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR;
      p.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
      p.lumaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      p.chromaBitDepth = VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
      memset(&av1cap, 0, sizeof(av1cap));
      av1cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_CAPABILITIES_KHR;
      memset(&dcap, 0, sizeof(dcap));
      dcap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_CAPABILITIES_KHR;
      dcap.pNext = &av1cap;
      memset(&vcaps, 0, sizeof(vcaps));
      vcaps.sType = VK_STRUCTURE_TYPE_VIDEO_CAPABILITIES_KHR;
      vcaps.pNext = &dcap;
      res = pfn_vkGetPhysicalDeviceVideoCapabilitiesKHR(e->phys, &p, &vcaps);
      if (res == VK_SUCCESS)
         vkv_test("caps-av1", VKV_PASS,
                  "maxDpbSlots=%u maxActiveReferences=%u maxLevel=%d",
                  (unsigned)vcaps.maxDpbSlots,
                  (unsigned)vcaps.maxActiveReferencePictures, (int)av1cap.maxLevel);
      else
         vkv_test("caps-av1", VKV_SKIP, "the AV1 decode profile is not reported (%d)",
                  (int)res);
   }

   /* H.264 的视频格式：DPB 与 DST 用途下应是 NV12 的两平面格式。 */
   why[0] = '\0';
   res = vkv_h264_caps_query(e, STD_VIDEO_H264_PROFILE_IDC_HIGH, &caps, why, sizeof(why));
   if (res != VK_SUCCESS) {
      vkv_test("caps-h264-formats", VKV_SKIP, "%s", why);
   } else if (caps.format == VK_FORMAT_G8_B8R8_2PLANE_420_UNORM) {
      vkv_test("caps-h264-formats", VKV_PASS,
               "format=NV12 imageFlags=0x%x usage=DPB|DST|TRANSFER_SRC",
               (unsigned)caps.image_flags);
   } else {
      vkv_test("caps-h264-formats", VKV_FAIL,
               "the DPB/DST format is 0x%x, expected VK_FORMAT_G8_B8R8_2PLANE_420_UNORM",
               (unsigned)caps.format);
   }
}

/* ------------------------------------------------------------------ */
/* 10. -h264                                                           */
/* ------------------------------------------------------------------ */

static void
vkv_test_h264(VkvEnv *e)
{
   static const struct {
      const char *name;
      VkvRunOpts opts;
   } configs[] = {
      {"h264-params-layered-cb1", {false, true, true, true, 0u, 0u}},
      {"h264-inline-layered-cb1", {true, true, true, true, 0u, 0u}},
      {"h264-params-separate-cb1", {false, false, true, true, 0u, 0u}},
      {"h264-params-separate-cbmany", {false, false, false, true, 0u, 0u}},
      {"h264-inline-separate-cbmany", {true, false, false, true, 0u, 0u}},
      {"h264-inline-layered-cbmany", {true, true, false, true, 0u, 0u}},
   };
   VkvPlan plans[VDV_SEGMENT_COUNT];
   VkvH264Caps caps[VDV_SEGMENT_COUNT];
   char why[256];
   uint32_t built = 0u;
   uint32_t i;
   uint32_t c;

   if (!e->device_created || !e->has_video_h264) {
      vkv_test("h264", VKV_SKIP,
               "this device reports no Vulkan H.264 decode queue family");
      return;
   }
   if (!e->dev_maint1 || !e->dev_maint2) {
      vkv_test("h264", VKV_SKIP,
               "maintenance1=%d maintenance2=%d are required for inline queries and "
               "inline parameter sets", (int)e->dev_maint1, (int)e->dev_maint2);
      return;
   }
   if (!e->sync2_enabled || pfn_vkCmdPipelineBarrier2 == NULL) {
      vkv_test("h264", VKV_SKIP, "synchronization2 is not enabled on this device");
      return;
   }

   for (i = 0u; i < VDV_SEGMENT_COUNT; i++) {
      why[0] = '\0';
      if (vkv_plan_build(&plans[i], &k_vdv_segments[i], why, sizeof(why)) != 0) {
         vkv_info("segment %s: %s", k_vdv_segments[i].Name, why);
         plans[i].frame_count = 0u;
         continue;
      }
      why[0] = '\0';
      if (vkv_h264_caps_query(e, plans[i].profile, &caps[i], why, sizeof(why)) != VK_SUCCESS) {
         vkv_info("segment %s: %s", k_vdv_segments[i].Name, why);
         plans[i].frame_count = 0u;
         continue;
      }
      built++;
   }

   for (c = 0u; c < VKV_COUNT_OF(configs); c++) {
      for (i = 0u; i < VDV_SEGMENT_COUNT; i++) {
         VkvPlan *plan = &plans[i];
         VkvRun run;
         VkQueryResultStatusKHR statuses[VKV_MAX_FRAMES];
         char name[128];
         char reason[256];
         uint32_t f;

         snprintf(name, sizeof(name), "%s-%s", configs[c].name, plan->seg->Name);
         if (plan->frame_count == 0u) {
            vkv_test(name, VKV_SKIP, "the segment could not be parsed");
            continue;
         }
         reason[0] = '\0';
         if (vkv_run_create(&run, e, &caps[i], plan, &configs[c].opts,
                            reason, sizeof(reason)) != 0) {
            vkv_run_destroy(&run);
            vkv_test(name, VKV_FAIL, "create: %s", reason);
            continue;
         }
         if (vkv_run_decode(&run, reason, sizeof(reason)) != 0) {
            vkv_run_destroy(&run);
            vkv_test(name, VKV_FAIL, "decode: %s", reason);
            continue;
         }
         memset(statuses, 0, sizeof(statuses));
         if (vkv_run_read_status(&run, statuses) != VK_SUCCESS) {
            vkv_run_destroy(&run);
            vkv_test(name, VKV_FAIL, "query result status is not readable");
            continue;
         }
         for (f = 0u; f < run.frame_count; f++) {
            if (statuses[f] != VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
               snprintf(reason, sizeof(reason), "frame %u: query status 0x%x",
                        (unsigned)f, (unsigned)statuses[f]);
               break;
            }
         }
         if (f != run.frame_count) {
            vkv_run_destroy(&run);
            vkv_test(name, VKV_FAIL, "%s", reason);
            continue;
         }
         reason[0] = '\0';
         if (vkv_run_readback(&run, reason, sizeof(reason)) != 0) {
            vkv_run_destroy(&run);
            vkv_test(name, VKV_FAIL, "%s", reason);
            continue;
         }
         vkv_run_destroy(&run);
         vkv_test(name, VKV_PASS, "frames=%u digests match", (unsigned)plan->frame_count);
      }
   }

   if (built == 0u)
      vkv_test("h264", VKV_SKIP, "none of the built-in H.264 vectors could be prepared");

   for (i = 0u; i < VDV_SEGMENT_COUNT; i++)
      vkv_plan_free(&plans[i]);
}

/* ------------------------------------------------------------------ */
/* 11. -h265                                                           */
/* ------------------------------------------------------------------ */

/* HEVC 的 level_idc 数字换成 StdVideo 的枚举（30、60、63 … 186 依次是 1.0 到 6.2）。 */
static StdVideoH265LevelIdc
vkv_h265_level(uint32_t level_idc)
{
   switch (level_idc) {
   case 30u: return STD_VIDEO_H265_LEVEL_IDC_1_0;
   case 60u: return STD_VIDEO_H265_LEVEL_IDC_2_0;
   case 63u: return STD_VIDEO_H265_LEVEL_IDC_2_1;
   case 90u: return STD_VIDEO_H265_LEVEL_IDC_3_0;
   case 93u: return STD_VIDEO_H265_LEVEL_IDC_3_1;
   case 120u: return STD_VIDEO_H265_LEVEL_IDC_4_0;
   case 123u: return STD_VIDEO_H265_LEVEL_IDC_4_1;
   case 150u: return STD_VIDEO_H265_LEVEL_IDC_5_0;
   case 153u: return STD_VIDEO_H265_LEVEL_IDC_5_1;
   case 156u: return STD_VIDEO_H265_LEVEL_IDC_5_2;
   case 180u: return STD_VIDEO_H265_LEVEL_IDC_6_0;
   case 183u: return STD_VIDEO_H265_LEVEL_IDC_6_1;
   case 186u: return STD_VIDEO_H265_LEVEL_IDC_6_2;
   default: return STD_VIDEO_H265_LEVEL_IDC_INVALID;
   }
}

typedef struct {
   uint32_t slot;             /* 表面号 = 帧号（槽号在会话内唯一） */
   bool display;
   uint32_t expected_crc;
   uint8_t *packed;
   uint32_t packed_bytes;
   uint32_t slice_count;
   uint32_t slice_offsets[HPHE_MAX_SLICES];
   StdVideoDecodeH265PictureInfo pic;
   StdVideoDecodeH265ReferenceInfo cur;
   uint32_t ref_count;
   int32_t ref_slots[VKV_MAX_REFS];
   StdVideoDecodeH265ReferenceInfo refs[VKV_MAX_REFS];
} VkvH265Frame;

typedef struct {
   const VDVH_SEGMENT *seg;
   VkVideoDecodeH265ProfileInfoKHR h265_profile;
   VkVideoProfileInfoKHR profile;
   VkVideoDecodeH265SessionParametersAddInfoKHR add;
   VkVideoDecodeH265SessionParametersCreateInfoKHR pcreate;

   HPHE_SPS sps;
   HPHE_PPS pps;
   StdVideoH265ProfileTierLevel ptl;
   StdVideoH265DecPicBufMgr dpbm;
   StdVideoH265ScalingLists sps_scaling;
   StdVideoH265ScalingLists pps_scaling;
   StdVideoH265ShortTermRefPicSet st_rps[HPHE_MAX_RPS];
   StdVideoH265LongTermRefPicsSps ltr;
   StdVideoH265PredictorPaletteEntries pal;
   StdVideoH265SequenceParameterSet std_sps;
   StdVideoH265PictureParameterSet std_pps;
   StdVideoH265VideoParameterSet std_vps;

   VkvH265Frame frames[VKV_MAX_FRAMES];
   uint32_t frame_count;
   uint32_t bit_depth;
   uint32_t coded_width;
   uint32_t coded_height;
   uint32_t visible_width;
   uint32_t visible_height;
   uint32_t crop_left;
   uint32_t crop_top;
} VkvH265Plan;

/* 把 HPHE_SPS（vdecprobe_hevc.h 的 SPS 解析域，7.3.2.2.1）换成 StdVideoH265SPS 的各组字段：
 *   - 标志：TemporalIdNesting、SeparateColourPlaneFlag、ConformanceWindowFlag、
 *     SubLayerOrderingInfoPresent、ScalingListEnabled、SpsScalingListPresent、AmpEnabled、
 *     SaoEnabled、PcmEnabled、PcmLoopFilterDisabled、LongTermPicsPresent、TemporalMvpEnabled、
 *     StrongIntraSmoothing 逐个对应 Std 的标志；
 *   - 尺寸与编号：Width/Height、VpsId、MaxSubLayersMinus1、SpsId、两个位深减 8；
 *   - POC 与块尺寸：Log2MaxPocLsbMinus4、Log2MinLumaCbSizeMinus3、Log2DiffMaxMinLumaCbSize、
 *     Log2MinLumaTbSizeMinus2、Log2DiffMaxMinLumaTbSize、两个 MaxTransformHierarchyDepth；
 *   - 参考集个数：NumShortTermRps、NumLongTermSps；
 *   - PCM：PcmBitDepthLumaMinus1/ChromaMinus1、Log2MinPcmCbSizeMinus3、Log2DiffMaxMinPcmCbSize；
 *   - 接口与裁剪：ConfWinLeft/Right/Top/BottomOffset；
 *   - 指向的结构：ptl（ProfileIdc/TierFlag/LevelIdc）、DecPicBufMgr（MaxDecPicBufferingMinus1、
 *     MaxNumReorderPics、MaxLatencyIncreasePlus1）、缩放表（HpheScalingSelect 选出的
 *     HPHE_SCALING）、短期参考集（HPHE_SPS.Rps[].DeltaPocS0/S1 与 UsedS0/S1）、长期参考
 *     （LtPocLsbSps、LtUsedSps）。
 * VUI 只由 HpheSkipVui 走过、不保存取值，标志置 0、指针为 NULL。 */
static void
vkv_h265_fill_sps(VkvH265Plan *p)
{
   const HPHE_SPS *v = &p->sps;
   StdVideoH265SequenceParameterSet *s = &p->std_sps;
   uint32_t i;
   uint32_t sub_layers = v->MaxSubLayersMinus1 + 1u;
   HPHE_SCALING scratch;
   const HPHE_SCALING *sc;

   memset(&p->ptl, 0, sizeof(p->ptl));
   p->ptl.flags.general_tier_flag = v->TierFlag != 0u;
   p->ptl.general_profile_idc = (StdVideoH265ProfileIdc)v->ProfileIdc;
   p->ptl.general_level_idc = vkv_h265_level(v->LevelIdc);

   memset(&p->dpbm, 0, sizeof(p->dpbm));
   for (i = 0u; i < sub_layers && i < STD_VIDEO_H265_SUBLAYERS_LIST_SIZE; i++) {
      p->dpbm.max_latency_increase_plus1[i] = v->MaxLatencyIncreasePlus1;
      p->dpbm.max_dec_pic_buffering_minus1[i] = (uint8_t)v->MaxDecPicBufferingMinus1;
      p->dpbm.max_num_reorder_pics[i] = (uint8_t)v->MaxNumReorderPics;
   }

   /* SPS 的缩放表：PPS 带了数据时用 PPS 的整张表（HpheScalingSelect 的次序与 mesa 的
    * vk_video_derive_h265_scaling_list 相同），否则用 SPS 的数据或缺省表。PPS 自己的
    * pScalingLists 只放 PPS 的数据（没有时保持全 0）。 */
   memset(&p->sps_scaling, 0, sizeof(p->sps_scaling));
   sc = HpheScalingSelect(&p->sps, &p->pps, &scratch);
   if (sc != NULL) {
      memcpy(p->sps_scaling.ScalingList4x4, sc->List4x4, sizeof(p->sps_scaling.ScalingList4x4));
      memcpy(p->sps_scaling.ScalingList8x8, sc->List8x8, sizeof(p->sps_scaling.ScalingList8x8));
      memcpy(p->sps_scaling.ScalingList16x16, sc->List16x16,
             sizeof(p->sps_scaling.ScalingList16x16));
      memcpy(p->sps_scaling.ScalingList32x32, sc->List32x32,
             sizeof(p->sps_scaling.ScalingList32x32));
      memcpy(p->sps_scaling.ScalingListDCCoef16x16, sc->Dc16x16,
             sizeof(p->sps_scaling.ScalingListDCCoef16x16));
      memcpy(p->sps_scaling.ScalingListDCCoef32x32, sc->Dc32x32,
             sizeof(p->sps_scaling.ScalingListDCCoef32x32));
   }
   memset(p->st_rps, 0, sizeof(p->st_rps));
   for (i = 0u; i < v->NumShortTermRps && i < HPHE_MAX_RPS; i++) {
      const HPHE_RPS *r = &v->Rps[i];
      StdVideoH265ShortTermRefPicSet *s2 = &p->st_rps[i];
      uint32_t j;

      s2->num_negative_pics = (uint8_t)r->NumNegative;
      s2->num_positive_pics = (uint8_t)r->NumPositive;
      for (j = 0u; j < r->NumNegative && j < STD_VIDEO_H265_MAX_DPB_SIZE; j++) {
         uint32_t mag = (uint32_t)(-r->DeltaPocS0[j]);
         uint32_t prev = (j == 0u) ? 0u : (uint32_t)(-r->DeltaPocS0[j - 1u]);

         s2->delta_poc_s0_minus1[j] = (uint16_t)(mag - prev - 1u);
         if (r->UsedS0[j] != 0u)
            s2->used_by_curr_pic_s0_flag |= (uint16_t)(1u << j);
      }
      for (j = 0u; j < r->NumPositive && j < STD_VIDEO_H265_MAX_DPB_SIZE; j++) {
         uint32_t mag = (uint32_t)r->DeltaPocS1[j];
         uint32_t prev = (j == 0u) ? 0u : (uint32_t)r->DeltaPocS1[j - 1u];

         s2->delta_poc_s1_minus1[j] = (uint16_t)(mag - prev - 1u);
         if (r->UsedS1[j] != 0u)
            s2->used_by_curr_pic_s1_flag |= (uint16_t)(1u << j);
      }
   }

   memset(&p->ltr, 0, sizeof(p->ltr));
   for (i = 0u; i < v->NumLongTermSps && i < STD_VIDEO_H265_MAX_LONG_TERM_REF_PICS_SPS; i++) {
      p->ltr.lt_ref_pic_poc_lsb_sps[i] = (uint32_t)v->LtPocLsbSps[i];
      if (v->LtUsedSps[i] != 0u)
         p->ltr.used_by_curr_pic_lt_sps_flag |= 1u << i;
   }
   memset(&p->pal, 0, sizeof(p->pal));

   memset(s, 0, sizeof(s[0]));
   s->flags.sps_temporal_id_nesting_flag = v->TemporalIdNesting != 0u;
   s->flags.separate_colour_plane_flag = v->SeparateColourPlaneFlag != 0u;
   s->flags.conformance_window_flag = v->ConformanceWindowFlag != 0u;
   s->flags.sps_sub_layer_ordering_info_present_flag = v->SubLayerOrderingInfoPresent != 0u;
   s->flags.scaling_list_enabled_flag = v->ScalingListEnabled != 0u;
   s->flags.sps_scaling_list_data_present_flag = v->SpsScalingListPresent != 0u;
   s->flags.amp_enabled_flag = v->AmpEnabled != 0u;
   s->flags.sample_adaptive_offset_enabled_flag = v->SaoEnabled != 0u;
   s->flags.pcm_enabled_flag = v->PcmEnabled != 0u;
   s->flags.pcm_loop_filter_disabled_flag = v->PcmLoopFilterDisabled != 0u;
   s->flags.long_term_ref_pics_present_flag = v->LongTermPicsPresent != 0u;
   s->flags.sps_temporal_mvp_enabled_flag = v->TemporalMvpEnabled != 0u;
   s->flags.strong_intra_smoothing_enabled_flag = v->StrongIntraSmoothing != 0u;
   /* HpheSkipVui 只走完 VUI、不保存取值，因此标志为 0、结构为 NULL，两者一致。 */
   s->flags.vui_parameters_present_flag = 0u;
   s->flags.sps_extension_present_flag = 0u;
   s->chroma_format_idc = (StdVideoH265ChromaFormatIdc)v->ChromaFormatIdc;
   s->pic_width_in_luma_samples = v->Width;
   s->pic_height_in_luma_samples = v->Height;
   s->sps_video_parameter_set_id = (uint8_t)v->VpsId;
   s->sps_max_sub_layers_minus1 = (uint8_t)v->MaxSubLayersMinus1;
   s->sps_seq_parameter_set_id = (uint8_t)v->SpsId;
   s->bit_depth_luma_minus8 = (uint8_t)v->BitDepthLumaMinus8;
   s->bit_depth_chroma_minus8 = (uint8_t)v->BitDepthChromaMinus8;
   s->log2_max_pic_order_cnt_lsb_minus4 = (uint8_t)v->Log2MaxPocLsbMinus4;
   s->log2_min_luma_coding_block_size_minus3 = (uint8_t)v->Log2MinLumaCbSizeMinus3;
   s->log2_diff_max_min_luma_coding_block_size = (uint8_t)v->Log2DiffMaxMinLumaCbSize;
   s->log2_min_luma_transform_block_size_minus2 = (uint8_t)v->Log2MinLumaTbSizeMinus2;
   s->log2_diff_max_min_luma_transform_block_size = (uint8_t)v->Log2DiffMaxMinLumaTbSize;
   s->max_transform_hierarchy_depth_inter = (uint8_t)v->MaxTransformHierarchyDepthInter;
   s->max_transform_hierarchy_depth_intra = (uint8_t)v->MaxTransformHierarchyDepthIntra;
   s->num_short_term_ref_pic_sets = (uint8_t)v->NumShortTermRps;
   s->num_long_term_ref_pics_sps = (uint8_t)v->NumLongTermSps;
   s->pcm_sample_bit_depth_luma_minus1 = (uint8_t)v->PcmBitDepthLumaMinus1;
   s->pcm_sample_bit_depth_chroma_minus1 = (uint8_t)v->PcmBitDepthChromaMinus1;
   s->log2_min_pcm_luma_coding_block_size_minus3 = (uint8_t)v->Log2MinPcmCbSizeMinus3;
   s->log2_diff_max_min_pcm_luma_coding_block_size = (uint8_t)v->Log2DiffMaxMinPcmCbSize;
   s->conf_win_left_offset = v->ConfWinLeftOffset;
   s->conf_win_right_offset = v->ConfWinRightOffset;
   s->conf_win_top_offset = v->ConfWinTopOffset;
   s->conf_win_bottom_offset = v->ConfWinBottomOffset;
   s->pProfileTierLevel = &p->ptl;
   s->pDecPicBufMgr = &p->dpbm;
   s->pScalingLists = &p->sps_scaling;
   s->pShortTermRefPicSet = p->st_rps;
   s->pLongTermRefPicsSps = &p->ltr;
   s->pSequenceParameterSetVui = NULL;
   s->pPredictorPaletteEntries = &p->pal;
}

/* 把 HPHE_PPS（vdecprobe_hevc.h 的 PPS 解析域，7.3.2.3.1）换成 StdVideoH265PPS：
 *   - 标志：DependentSliceSegmentsEnabled、OutputFlagPresent、SignDataHidingEnabled、
 *     CabacInitPresent、ConstrainedIntraPred、TransformSkipEnabled、CuQpDeltaEnabled、
 *     SliceChromaQpOffsetsPresent、WeightedPred、WeightedBipred、TransquantBypassEnabled、
 *     TilesEnabled、EntropyCodingSyncEnabled、UniformSpacing、LoopFilterAcrossTilesEnabled、
 *     LoopFilterAcrossSlicesEnabled、DeblockingFilterControlPresent、DeblockingFilterOverrideEnabled、
 *     DeblockingFilterDisabled、PpsScalingListPresent、ListsModificationPresent、
 *     SliceSegmentHeaderExtensionPresent 逐个对应；
 *   - 编号与参考数：PpsId、SpsId、Sps.VpsId、NumExtraSliceHeaderBits、
 *     NumRefIdxL0/L1DefaultActiveMinus1；
 *   - QP 与去块：InitQpMinus26、DiffCuQpDeltaDepth、CbQpOffset/CrQpOffset、
 *     BetaOffsetDiv2/TcOffsetDiv2、Log2ParallelMergeLevelMinus2；
 *   - tile：NumTileColumnsMinus1/NumTileRowsMinus1 与 ColumnWidthMinus1/RowHeightMinus1；
 *   - 缩放表：PpsScaling（PPS 带数据时才有，否则全 0）。
 * PPS 的扩展标志在解析时已被拒绝（HPHE_ERR_UNSUPPORTED），Std 的扩展字段保持 0。 */
static void
vkv_h265_fill_pps(VkvH265Plan *p)
{
   const HPHE_PPS *v = &p->pps;
   StdVideoH265PictureParameterSet *s = &p->std_pps;
   uint32_t i;

   memset(&p->pps_scaling, 0, sizeof(p->pps_scaling));
   if (v->PpsScalingListPresent != 0u) {
      memcpy(p->pps_scaling.ScalingList4x4, v->PpsScaling.List4x4,
             sizeof(p->pps_scaling.ScalingList4x4));
      memcpy(p->pps_scaling.ScalingList8x8, v->PpsScaling.List8x8,
             sizeof(p->pps_scaling.ScalingList8x8));
      memcpy(p->pps_scaling.ScalingList16x16, v->PpsScaling.List16x16,
             sizeof(p->pps_scaling.ScalingList16x16));
      memcpy(p->pps_scaling.ScalingList32x32, v->PpsScaling.List32x32,
             sizeof(p->pps_scaling.ScalingList32x32));
      memcpy(p->pps_scaling.ScalingListDCCoef16x16, v->PpsScaling.Dc16x16,
             sizeof(p->pps_scaling.ScalingListDCCoef16x16));
      memcpy(p->pps_scaling.ScalingListDCCoef32x32, v->PpsScaling.Dc32x32,
             sizeof(p->pps_scaling.ScalingListDCCoef32x32));
   }

   memset(s, 0, sizeof(s[0]));
   s->flags.dependent_slice_segments_enabled_flag = v->DependentSliceSegmentsEnabled != 0u;
   s->flags.output_flag_present_flag = v->OutputFlagPresent != 0u;
   s->flags.sign_data_hiding_enabled_flag = v->SignDataHidingEnabled != 0u;
   s->flags.cabac_init_present_flag = v->CabacInitPresent != 0u;
   s->flags.constrained_intra_pred_flag = v->ConstrainedIntraPred != 0u;
   s->flags.transform_skip_enabled_flag = v->TransformSkipEnabled != 0u;
   s->flags.cu_qp_delta_enabled_flag = v->CuQpDeltaEnabled != 0u;
   s->flags.pps_slice_chroma_qp_offsets_present_flag = v->SliceChromaQpOffsetsPresent != 0u;
   s->flags.weighted_pred_flag = v->WeightedPred != 0u;
   s->flags.weighted_bipred_flag = v->WeightedBipred != 0u;
   s->flags.transquant_bypass_enabled_flag = v->TransquantBypassEnabled != 0u;
   s->flags.tiles_enabled_flag = v->TilesEnabled != 0u;
   s->flags.entropy_coding_sync_enabled_flag = v->EntropyCodingSyncEnabled != 0u;
   s->flags.uniform_spacing_flag = v->UniformSpacing != 0u;
   s->flags.loop_filter_across_tiles_enabled_flag = v->LoopFilterAcrossTilesEnabled != 0u;
   s->flags.pps_loop_filter_across_slices_enabled_flag = v->LoopFilterAcrossSlicesEnabled != 0u;
   s->flags.deblocking_filter_control_present_flag = v->DeblockingFilterControlPresent != 0u;
   s->flags.deblocking_filter_override_enabled_flag = v->DeblockingFilterOverrideEnabled != 0u;
   s->flags.pps_deblocking_filter_disabled_flag = v->DeblockingFilterDisabled != 0u;
   s->flags.pps_scaling_list_data_present_flag = v->PpsScalingListPresent != 0u;
   s->flags.lists_modification_present_flag = v->ListsModificationPresent != 0u;
   s->flags.slice_segment_header_extension_present_flag =
      v->SliceSegmentHeaderExtensionPresent != 0u;
   s->pps_pic_parameter_set_id = (uint8_t)v->PpsId;
   s->pps_seq_parameter_set_id = (uint8_t)v->SpsId;
   s->sps_video_parameter_set_id = (uint8_t)p->sps.VpsId;
   s->num_extra_slice_header_bits = (uint8_t)v->NumExtraSliceHeaderBits;
   s->num_ref_idx_l0_default_active_minus1 = (uint8_t)v->NumRefIdxL0DefaultActiveMinus1;
   s->num_ref_idx_l1_default_active_minus1 = (uint8_t)v->NumRefIdxL1DefaultActiveMinus1;
   s->init_qp_minus26 = (int8_t)v->InitQpMinus26;
   s->diff_cu_qp_delta_depth = (uint8_t)v->DiffCuQpDeltaDepth;
   s->pps_cb_qp_offset = (int8_t)v->CbQpOffset;
   s->pps_cr_qp_offset = (int8_t)v->CrQpOffset;
   s->pps_beta_offset_div2 = (int8_t)v->BetaOffsetDiv2;
   s->pps_tc_offset_div2 = (int8_t)v->TcOffsetDiv2;
   s->log2_parallel_merge_level_minus2 = (uint8_t)v->Log2ParallelMergeLevelMinus2;
   s->num_tile_columns_minus1 = (uint8_t)v->NumTileColumnsMinus1;
   s->num_tile_rows_minus1 = (uint8_t)v->NumTileRowsMinus1;
   for (i = 0u; i < v->NumTileColumnsMinus1 &&
                 i < STD_VIDEO_H265_CHROMA_QP_OFFSET_TILE_COLS_LIST_SIZE; i++)
      s->column_width_minus1[i] = (uint16_t)v->ColumnWidthMinus1[i];
   for (i = 0u; i < v->NumTileRowsMinus1 &&
                 i < STD_VIDEO_H265_CHROMA_QP_OFFSET_TILE_ROWS_LIST_SIZE; i++)
      s->row_height_minus1[i] = (uint16_t)v->RowHeightMinus1[i];
   s->pScalingLists = &p->pps_scaling;
   s->pPredictorPaletteEntries = &p->pal;
}

/* 一次片头解析：先用 0 试，wNumBitsForShortTermRPSInSlice 与 ucNumDeltaPocsOfRefRpsIdx
 * 两项核对需要事先知道的值，失败后按第一次解析出的位数与预测参考集合重来一次。 */
static int
vkv_h265_parse_slice(const uint8_t *data, size_t bytes, uint8_t *rbsp, size_t rbsp_cap,
                     const VkvH265Plan *p, HPHE_SLICE *slice, char *why, size_t cap)
{
   HPHE_ERR err;
   uint32_t num_delta = 0u;
   int rc;

   memset(slice, 0, sizeof(slice[0]));
   rc = HpheSliceParse(data, bytes, rbsp, rbsp_cap, &p->sps, &p->pps, 0u, 0u, slice, &err);
   if (rc == HPHE_OK)
      return 0;
   /* HpheSliceParse 用 ucNumDeltaPocsOfRefRpsIdx 与 wNumBitsForShortTermRPSInSlice 核对
    * DXVA 的两项，这两项要事先知道：预测参考集合时取被参考集合的项数，位数取第一次
    * 解析得到的 StRpsBits。第一次带着 0 失败之后按这两个值重来一次。 */
   if (slice->InterRefPicSetPredictionFlag != 0u && slice->ShortTermRefPicSetSpsFlag == 0u) {
      uint32_t ref_idx;

      if (slice->DeltaIdxMinus1 + 1u > p->sps.NumShortTermRps) {
         snprintf(why, cap, "delta_idx_minus1 %u exceeds the SPS set count %u",
                  (unsigned)slice->DeltaIdxMinus1, (unsigned)p->sps.NumShortTermRps);
         return -1;
      }
      ref_idx = p->sps.NumShortTermRps - (slice->DeltaIdxMinus1 + 1u);
      num_delta = p->sps.Rps[ref_idx].NumNegative + p->sps.Rps[ref_idx].NumPositive;
   }
   rc = HpheSliceParse(data, bytes, rbsp, rbsp_cap, &p->sps, &p->pps, num_delta,
                       slice->StRpsBits, slice, &err);
   if (rc == HPHE_OK)
      return 0;
   snprintf(why, cap, "slice header parse returned %d at %s=%u", rc,
            err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
   return -1;
}

static int
vkv_h265_plan_build(VkvH265Plan *p, const VDVH_SEGMENT *seg, char *why, size_t cap)
{
   HPHE_NAL *nals;
   uint32_t nal_count = 0u;
   uint32_t sps_index = 0u;
   uint32_t pps_index = 0u;
   uint8_t *rbsp;
   HPHE_ERR err;
   HPHE_POC_STATE poc_state;
   HPHE_DPB dpb;
   uint32_t i;
   int rc;

   memset(p, 0, sizeof(p[0]));
   p->seg = seg;
   nals = (HPHE_NAL *)calloc(HPHE_MAX_SLICES, sizeof(nals[0]));
   {
      size_t max_bytes = seg->ParamsBytes;
      uint32_t k;

      for (k = 0u; k < seg->FrameCount; k++) {
         if (seg->Frames[k].Bytes > max_bytes)
            max_bytes = seg->Frames[k].Bytes;
      }
      rbsp = (uint8_t *)malloc(max_bytes + 1u);
   }
   if (nals == NULL || rbsp == NULL) {
      snprintf(why, cap, "out of host memory for the HEVC parse buffers");
      free(nals);
      free(rbsp);
      return -1;
   }
   rc = HpheSplitAnnexB(seg->Params, seg->ParamsBytes, nals, HPHE_MAX_SLICES, &nal_count, &err);
   if (rc != HPHE_OK) {
      snprintf(why, cap, "parameter set split returned %d at %s=%u", rc,
               err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      goto failed;
   }
   rc = HpheFindParamSet(nals, nal_count, &sps_index, &pps_index);
   if (rc != 1) {
      snprintf(why, cap, "no SPS/PPS pair in the parameter sets");
      goto failed;
   }
   rc = HpheParseSpsNal(seg->Params + nals[sps_index].Header,
                        nals[sps_index].End - nals[sps_index].Header, rbsp,
                        (size_t)seg->ParamsBytes + 1u, &p->sps, &err);
   if (rc != HPHE_OK) {
      snprintf(why, cap, "SPS parse returned %d at %s=%u", rc,
               err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      goto failed;
   }
   rc = HpheParsePpsNal(seg->Params + nals[pps_index].Header,
                        nals[pps_index].End - nals[pps_index].Header, rbsp,
                        (size_t)seg->ParamsBytes + 1u, &p->pps, &err);
   if (rc != HPHE_OK) {
      snprintf(why, cap, "PPS parse returned %d at %s=%u", rc,
               err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
      goto failed;
   }
   if (p->sps.ChromaFormatIdc != 1u) {
      snprintf(why, cap, "chroma_format_idc %u is not 4:2:0", (unsigned)p->sps.ChromaFormatIdc);
      goto failed;
   }
   p->bit_depth = 8u + p->sps.BitDepthLumaMinus8;
   p->coded_width = p->sps.Width;
   p->coded_height = p->sps.Height;
   p->crop_left = p->sps.ConfWinLeftOffset * 2u;
   p->crop_top = p->sps.ConfWinTopOffset * 2u;
   p->visible_width = p->sps.Width - 2u * (p->sps.ConfWinLeftOffset +
                                           p->sps.ConfWinRightOffset);
   p->visible_height = p->sps.Height - 2u * (p->sps.ConfWinTopOffset +
                                             p->sps.ConfWinBottomOffset);
   vkv_h265_fill_sps(p);
   vkv_h265_fill_pps(p);

   memset(&p->std_vps, 0, sizeof(p->std_vps));
   p->std_vps.flags.vps_temporal_id_nesting_flag = p->sps.TemporalIdNesting != 0u;
   p->std_vps.vps_video_parameter_set_id = (uint8_t)p->sps.VpsId;
   p->std_vps.vps_max_sub_layers_minus1 = (uint8_t)p->sps.MaxSubLayersMinus1;
   p->std_vps.pDecPicBufMgr = &p->dpbm;
   p->std_vps.pProfileTierLevel = &p->ptl;

   memset(&p->h265_profile, 0, sizeof(p->h265_profile));
   p->h265_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PROFILE_INFO_KHR;
   p->h265_profile.stdProfileIdc = (StdVideoH265ProfileIdc)p->sps.ProfileIdc;
   memset(&p->profile, 0, sizeof(p->profile));
   p->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   p->profile.pNext = &p->h265_profile;
   p->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_H265_BIT_KHR;
   p->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   p->profile.lumaBitDepth = p->bit_depth > 8u ? VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR
                                               : VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   p->profile.chromaBitDepth = p->profile.lumaBitDepth;

   memset(&p->add, 0, sizeof(p->add));
   p->add.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_ADD_INFO_KHR;
   p->add.stdVPSCount = 1u;
   p->add.pStdVPSs = &p->std_vps;
   p->add.stdSPSCount = 1u;
   p->add.pStdSPSs = &p->std_sps;
   p->add.stdPPSCount = 1u;
   p->add.pStdPPSs = &p->std_pps;
   memset(&p->pcreate, 0, sizeof(p->pcreate));
   p->pcreate.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_SESSION_PARAMETERS_CREATE_INFO_KHR;
   p->pcreate.maxStdVPSCount = 1u;
   p->pcreate.maxStdSPSCount = 1u;
   p->pcreate.maxStdPPSCount = 1u;
   p->pcreate.pParametersAddInfo = &p->add;

   HpheDpbClear(&dpb);
   memset(&poc_state, 0, sizeof(poc_state));
   for (i = 0u; i < seg->FrameCount && i < VKV_MAX_FRAMES; i++) {
      const VDVH_FRAME *vf = &seg->Frames[i];
      VkvH265Frame *f = &p->frames[i];
      HPHE_SLICE slice;
      HPHE_REF_SET set;
      uint32_t nal_bytes_cap;
      uint32_t j;
      int32_t poc;

      nal_count = 0u;
      rc = HpheSplitAnnexB(vf->Data, vf->Bytes, nals, HPHE_MAX_SLICES, &nal_count, &err);
      if (rc != HPHE_OK || nal_count == 0u) {
         snprintf(why, cap, "frame %u: slice split returned %d at %s=%u", (unsigned)i, rc,
                  err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
         goto failed;
      }
      if (vkv_h265_parse_slice(vf->Data + nals[0].Header, nals[0].End - nals[0].Header,
                               rbsp, (size_t)vf->Bytes + 1u, p, &slice, why, cap) != 0) {
         snprintf(why, cap, "frame %u: %s", (unsigned)i, why);
         goto failed;
      }
      if (slice.FirstSliceSegmentInPicFlag == 0u) {
         snprintf(why, cap, "frame %u: the first NAL is not the first slice segment",
                  (unsigned)i);
         goto failed;
      }
      rc = HphePocDerive(&p->sps, &slice, &poc_state, &poc, &err);
      if (rc != HPHE_OK) {
         snprintf(why, cap, "frame %u: POC derivation returned %d at %s=%u", (unsigned)i, rc,
                  err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
         goto failed;
      }
      rc = HpheRpsDerive(&p->sps, &slice, poc, &dpb, &set, &err);
      if (rc != HPHE_OK) {
         snprintf(why, cap, "frame %u: reference set derivation returned %d at %s=%u",
                  (unsigned)i, rc, err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
         goto failed;
      }

      f->slot = i;
      memset(&f->pic, 0, sizeof(f->pic));
      memset(&f->cur, 0, sizeof(f->cur));
      f->pic.flags.IrapPicFlag = slice.IrapPicFlag != 0u;
      f->pic.flags.IdrPicFlag = slice.IdrPicFlag != 0u;
      f->pic.flags.IsReference = (slice.NalType < 16u)
                                    ? (slice.NalType & 1u) != 0u : true;
      f->pic.flags.short_term_ref_pic_set_sps_flag = slice.ShortTermRefPicSetSpsFlag != 0u;
      f->pic.sps_video_parameter_set_id = (uint8_t)p->sps.VpsId;
      f->pic.pps_seq_parameter_set_id = (uint8_t)p->pps.SpsId;
      f->pic.pps_pic_parameter_set_id = (uint8_t)slice.PpsId;
      f->pic.NumDeltaPocsOfRefRpsIdx =
         (slice.InterRefPicSetPredictionFlag != 0u && slice.ShortTermRefPicSetSpsFlag == 0u)
            ? (uint8_t)slice.NumDeltaRef : 0u;
      f->pic.PicOrderCntVal = poc;
      f->pic.NumBitsForSTRefPicSetInSlice =
         slice.ShortTermRefPicSetSpsFlag != 0u ? 0u : (uint16_t)slice.StRpsBits;
      memset(f->pic.RefPicSetStCurrBefore, 0xFF, sizeof(f->pic.RefPicSetStCurrBefore));
      memset(f->pic.RefPicSetStCurrAfter, 0xFF, sizeof(f->pic.RefPicSetStCurrAfter));
      memset(f->pic.RefPicSetLtCurr, 0xFF, sizeof(f->pic.RefPicSetLtCurr));
      f->ref_count = 0u;
      for (j = 0u; j < set.NumBefore; j++) {
         const HPHE_DPB_PIC *r = &set.RefList[set.StCurrBefore[j]];

         if (f->ref_count >= VKV_MAX_REFS)
            break;
         f->ref_slots[f->ref_count] = (int32_t)r->Surface;
         memset(&f->refs[f->ref_count], 0, sizeof(f->refs[0]));
         f->refs[f->ref_count].PicOrderCntVal = r->Poc;
         f->refs[f->ref_count].flags.used_for_long_term_reference = r->LongTerm != 0u;
         f->pic.RefPicSetStCurrBefore[j] = (uint8_t)r->Surface;
         f->ref_count++;
      }
      for (j = 0u; j < set.NumAfter; j++) {
         const HPHE_DPB_PIC *r = &set.RefList[set.StCurrAfter[j]];

         if (f->ref_count >= VKV_MAX_REFS)
            break;
         f->ref_slots[f->ref_count] = (int32_t)r->Surface;
         memset(&f->refs[f->ref_count], 0, sizeof(f->refs[0]));
         f->refs[f->ref_count].PicOrderCntVal = r->Poc;
         f->refs[f->ref_count].flags.used_for_long_term_reference = r->LongTerm != 0u;
         f->pic.RefPicSetStCurrAfter[j] = (uint8_t)r->Surface;
         f->ref_count++;
      }
      for (j = 0u; j < set.NumLt; j++) {
         const HPHE_DPB_PIC *r = &set.RefList[set.LtCurr[j]];

         if (f->ref_count >= VKV_MAX_REFS)
            break;
         f->ref_slots[f->ref_count] = (int32_t)r->Surface;
         memset(&f->refs[f->ref_count], 0, sizeof(f->refs[0]));
         f->refs[f->ref_count].PicOrderCntVal = r->Poc;
         f->refs[f->ref_count].flags.used_for_long_term_reference = true;
         f->pic.RefPicSetLtCurr[j] = (uint8_t)r->Surface;
         f->ref_count++;
      }
      f->cur.PicOrderCntVal = poc;
      /* 当前图像是否被标为长期参考由参考图像标记过程决定；这三段向量没有长期参考，
       * 按短参考处理。 */
      f->cur.flags.used_for_long_term_reference = false;

      nal_bytes_cap = (uint32_t)vf->Bytes + 3u * nal_count;
      f->packed = (uint8_t *)calloc(1u, (size_t)nal_bytes_cap + 16u);
      if (f->packed == NULL) {
         snprintf(why, cap, "frame %u: out of host memory for the bitstream", (unsigned)i);
         goto failed;
      }
      {
         DXVA_Slice_HEVC_Short slices[HPHE_MAX_SLICES];
         size_t out_bytes = 0u;

         rc = HphePackSlices(vf->Data, vf->Bytes, nals, nal_count, f->packed,
                             nal_bytes_cap, slices, HPHE_MAX_SLICES, &out_bytes, &err);
         if (rc != HPHE_OK) {
            snprintf(why, cap, "frame %u: slice packing returned %d at %s=%u", (unsigned)i,
                     rc, err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
            goto failed;
         }
         f->packed_bytes = (uint32_t)out_bytes;
         f->slice_count = nal_count;
         for (j = 0u; j < nal_count; j++)
            f->slice_offsets[j] = slices[j].BSNALunitDataLocation;
      }
      p->frame_count = i + 1u;

      f->display = vf->Display != 0u;
      f->expected_crc = vf->Crc32;
      HphePocUpdate(&poc_state, &slice, poc);
      if (f->pic.flags.IsReference) {
         rc = HpheDpbAdd(&dpb, f->slot, poc, 0u, &err);
         if (rc != HPHE_OK) {
            snprintf(why, cap, "frame %u: DPB add returned %d at %s=%u", (unsigned)i, rc,
                     err.Field != NULL ? err.Field : "?", (unsigned)err.Value);
            goto failed;
         }
      }
   }
   if (p->frame_count == 0u) {
      snprintf(why, cap, "the segment has no frame");
      goto failed;
   }
   free(nals);
   free(rbsp);
   return 0;

failed:
   free(nals);
   free(rbsp);
   return -1;
}

static void
vkv_h265_plan_free(VkvH265Plan *p)
{
   uint32_t i;

   for (i = 0u; i < p->frame_count; i++) {
      free(p->frames[i].packed);
      p->frames[i].packed = NULL;
   }
   p->frame_count = 0u;
}

/* 在已开的编码范围里记一帧 H.265 解码。 */
static int
vkv_h265_record(VkvDecRun *run, VkCommandBuffer cmd, uint32_t index)
{
   VkvH265Plan *p = (VkvH265Plan *)run->plan;
   VkvH265Frame *f = &p->frames[index];
   VkVideoReferenceSlotInfoKHR refs[VKV_MAX_REFS];
   VkVideoPictureResourceInfoKHR ref_resources[VKV_MAX_REFS];
   VkVideoDecodeH265DpbSlotInfoKHR ref_dpb[VKV_MAX_REFS];
   VkVideoDecodeH265DpbSlotInfoKHR setup_dpb;
   VkVideoDecodeH265PictureInfoKHR pic;
   VkVideoInlineQueryInfoKHR inline_query;
   VkVideoReferenceSlotInfoKHR setup;
   VkVideoPictureResourceInfoKHR dst;
   VkVideoDecodeInfoKHR info;
   uint32_t i;

   vkv_dec_slot_resource(run, (uint32_t)f->slot, &dst, false);

   memset(&setup_dpb, 0, sizeof(setup_dpb));
   setup_dpb.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR;
   setup_dpb.pStdReferenceInfo = &f->cur;
   memset(&setup, 0, sizeof(setup));
   setup.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup.pNext = &setup_dpb;
   setup.slotIndex = (int32_t)f->slot;
   setup.pPictureResource = &dst;

   for (i = 0u; i < f->ref_count; i++) {
      vkv_dec_slot_resource(run, (uint32_t)f->ref_slots[i], &ref_resources[i], false);
      memset(&ref_dpb[i], 0, sizeof(ref_dpb[i]));
      ref_dpb[i].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_DPB_SLOT_INFO_KHR;
      ref_dpb[i].pStdReferenceInfo = &f->refs[i];
      memset(&refs[i], 0, sizeof(refs[i]));
      refs[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      refs[i].pNext = &ref_dpb[i];
      refs[i].slotIndex = f->ref_slots[i];
      refs[i].pPictureResource = &ref_resources[i];
   }

   memset(&inline_query, 0, sizeof(inline_query));
   inline_query.sType = VK_STRUCTURE_TYPE_VIDEO_INLINE_QUERY_INFO_KHR;
   inline_query.queryPool = run->query;
   inline_query.firstQuery = index;
   inline_query.queryCount = 1u;

   memset(&pic, 0, sizeof(pic));
   pic.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_PICTURE_INFO_KHR;
   pic.pStdPictureInfo = &f->pic;
   pic.sliceSegmentCount = f->slice_count;
   pic.pSliceSegmentOffsets = f->slice_offsets;
   pic.pNext = &inline_query;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR;
   info.pNext = &pic;
   info.srcBuffer = run->stream[index].buffer;
   info.srcBufferOffset = 0u;
   info.srcBufferRange = run->stream_range[index];
   info.dstPictureResource = dst;
   info.pSetupReferenceSlot = &setup;
   info.referenceSlotCount = f->ref_count;
   info.pReferenceSlots = f->ref_count != 0u ? refs : NULL;
   pfn_vkCmdDecodeVideoKHR(cmd, &info);
   return 0;
}

/* 解一段 HEVC 向量并逐帧比对 CRC。ten_bit_only 为真时只运行 10 位的段（-p010）。 */
static void
vkv_h265_segment(VkvEnv *e, const VDVH_SEGMENT *seg, bool ten_bit_only, const char *group)
{
   VkvH265Plan plan;
   VkvDecRun run;
   VkvVideoCaps caps;
   char why[256];
   char name[128];
   uint32_t frame_bytes[VKV_MAX_FRAMES];
   uint32_t i;
   uint32_t max_refs;
   VkResult res;
   bool built = false;

   snprintf(name, sizeof(name), "%s-%s", group, seg->Name);
   if (vkv_h265_plan_build(&plan, seg, why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "parse: %s", why);
      return;
   }
   built = true;
   if (ten_bit_only && plan.bit_depth <= 8u) {
      vkv_test(name, VKV_SKIP, "the segment is 8-bit; -p010 runs the 10-bit segments");
      goto out;
   }

   memset(&caps, 0, sizeof(caps));
   {
      VkVideoDecodeH265CapabilitiesKHR h265cap;

      memset(&h265cap, 0, sizeof(h265cap));
      h265cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_H265_CAPABILITIES_KHR;
      res = vkv_video_caps_query(e, &plan.profile,
                                 plan.bit_depth > 8u
                                    ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16
                                    : VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                                 &h265cap, &caps, why, sizeof(why));
   }
   if (res != VK_SUCCESS) {
      vkv_test(name, VKV_SKIP, "caps: %s", why);
      goto out;
   }
   if (plan.coded_width < caps.caps.minCodedExtent.width ||
       plan.coded_height < caps.caps.minCodedExtent.height ||
       plan.coded_width > caps.caps.maxCodedExtent.width ||
       plan.coded_height > caps.caps.maxCodedExtent.height) {
      vkv_test(name, VKV_SKIP,
               "coded extent %ux%u is outside the device's %ux%u..%ux%u",
               (unsigned)plan.coded_width, (unsigned)plan.coded_height,
               (unsigned)caps.caps.minCodedExtent.width,
               (unsigned)caps.caps.minCodedExtent.height,
               (unsigned)caps.caps.maxCodedExtent.width,
               (unsigned)caps.caps.maxCodedExtent.height);
      goto out;
   }
   /* 每帧一个槽（表面号就是帧号）；槽数与活动参考数都不得超过设备报出的上限。 */
   max_refs = 0u;
   for (i = 0u; i < plan.frame_count; i++) {
      if (plan.frames[i].ref_count > max_refs)
         max_refs = plan.frames[i].ref_count;
   }
   if (plan.frame_count > caps.caps.maxDpbSlots || max_refs > caps.caps.maxActiveReferencePictures) {
      vkv_test(name, VKV_SKIP,
               "the device reports %u DPB slot(s) and %u active reference(s); the segment "
               "needs %u and %u", (unsigned)caps.caps.maxDpbSlots,
               (unsigned)caps.caps.maxActiveReferencePictures,
               (unsigned)plan.frame_count, (unsigned)max_refs);
      goto out;
   }
   for (i = 0u; i < plan.frame_count; i++)
      frame_bytes[i] = plan.frames[i].packed_bytes;

   if (vkv_dec_create(&run, e, &plan.profile, &caps, plan.bit_depth,
                      plan.frame_count, plan.frame_count,
                      plan.coded_width, plan.coded_height, frame_bytes, false,
                      &plan.pcreate, vkv_h265_record, &plan, why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "create: %s", why);
      goto out;
   }
   for (i = 0u; i < plan.frame_count; i++) {
      if (vkv_dec_bind_stream(&run, i, plan.frames[i].packed, plan.frames[i].packed_bytes,
                              why, sizeof(why)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", why);
         vkv_dec_destroy(&run);
         goto out;
      }
   }

   for (i = 0u; i < plan.frame_count; i++) {
      VkQueryResultStatusKHR status = 0;

      if (vkv_dec_decode_frame(&run, i, i == 0u, why, sizeof(why)) != 0 ||
          vkv_dec_read_status(&run, i, &status) != VK_SUCCESS) {
         vkv_test(name, VKV_FAIL, "frame %u: %s", (unsigned)i,
                  why[0] != '\0' ? why : "the query result status is not readable");
         vkv_dec_destroy(&run);
         goto out;
      }
      if (!plan.frames[i].display)
         continue;
      if (status != VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
         vkv_test(name, VKV_FAIL, "frame %u: query status 0x%x", (unsigned)i,
                  (unsigned)status);
         vkv_dec_destroy(&run);
         goto out;
      }
      if (vkv_dec_copy_frame(&run, i, run.slot[plan.frames[i].slot].image,
                             VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR,
                             run.slot_gfx[plan.frames[i].slot],
                             why, sizeof(why)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", why);
         vkv_dec_destroy(&run);
         goto out;
      }
      {
         uint32_t crc = vkv_image_crc(&run, (const uint8_t *)run.readback[i].map,
                                      plan.visible_width, plan.visible_height,
                                      plan.crop_left, plan.crop_top);
         if (crc != plan.frames[i].expected_crc) {
            vkv_test(name, VKV_FAIL,
                     "frame %u: crc 0x%08x, expected 0x%08x",
                     (unsigned)i, (unsigned)crc, (unsigned)plan.frames[i].expected_crc);
            vkv_dec_destroy(&run);
            goto out;
         }
      }
   }
   vkv_test(name, VKV_PASS, "frames=%u depth=%u digests match",
            (unsigned)plan.frame_count, (unsigned)plan.bit_depth);
   vkv_dec_destroy(&run);
out:
   if (built)
      vkv_h265_plan_free(&plan);
}

static void
vkv_test_h265(VkvEnv *e, bool ten_bit_only)
{
   uint32_t i;
   bool ran = false;

   if (!e->device_created || !e->has_video_family || e->video_family == VKV_NO_FAMILY ||
       pfn_vkCmdDecodeVideoKHR == NULL) {
      vkv_test(ten_bit_only ? "p010-hevc" : "h265", VKV_SKIP,
               "this device reports no Vulkan video decode queue family");
      return;
   }
   for (i = 0u; i < VDVH_SEGMENT_COUNT; i++) {
      if (ten_bit_only && k_vdvh_segments[i].BitDepth < 10u)
         continue;
      ran = true;
      vkv_h265_segment(e, &k_vdvh_segments[i], ten_bit_only,
                       ten_bit_only ? "p010" : "h265");
   }
   if (!ran)
      vkv_test(ten_bit_only ? "p010-hevc" : "h265", VKV_SKIP,
               "the HEVC vectors have no 10-bit segment");
}

/* ------------------------------------------------------------------ */
/* 11. -vp9                                                            */
/* ------------------------------------------------------------------ */

typedef struct {
   uint32_t slot;              /* 这一帧解进的表面号（Vpp9FrameBuild 分配） */
   bool display;
   uint32_t expected_crc;
   const uint8_t *data;
   uint32_t bytes;
   uint32_t header_bytes;       /* 非压缩头按字节对齐后的字节数 */
   uint32_t first_partition;    /* 压缩头的字节数 */
   StdVideoDecodeVP9PictureInfo pic;
   StdVideoVP9ColorConfig color;
   StdVideoVP9LoopFilter loop_filter;
   StdVideoVP9Segmentation segmentation;
   int32_t ref_slots[3];       /* LAST、GOLDEN、ALTREF；-1 表示这一路没有有效的参考 */
   uint32_t ref_count;
   int32_t ref_list[VKV_MAX_REFS];
} VkvVP9Frame;

typedef struct {
   const VDV_VP9_SEGMENT *seg;
   VkVideoDecodeVP9ProfileInfoKHR vp9_profile;
   VkVideoProfileInfoKHR profile;
   VkvVP9Frame frames[VKV_MAX_FRAMES];
   uint32_t frame_count;       /* 提交的帧数（不含 show_existing） */
   uint32_t bit_depth;
   uint32_t coded_width;
   uint32_t coded_height;
} VkvVP9Plan;
/* 一段 VP9 向量的计划。每帧的 StdVideo 字段来源：
 *   - 颜色与位深：VPP9_HEADER.ColorRange/SubsamplingX/Y/ColorSpace 与 VPP9_DXVA.Pic 的
 *     BitDepthMinus8Luma；
 *   - 环路滤波：VPP9_HEADER.LoopFilterLevel/Sharpness/LoopDeltaEnabled/LoopDeltaUpdate，
 *     有效 delta 与更新掩码取 VPP9_DXVA.Pic.ref_deltas/mode_deltas（Vpp9FrameBuild 按跨帧状态
 *     算出的值），RefDeltaPresent/ModeDeltaPresent 给出 update_ref_delta/update_mode_delta；
 *   - 段：VPP9_HEADER.Seg 的 UpdateMap/TemporalUpdate/UpdateData/TreeProbs/PredProbs，
 *     特性掩码与数据取 VPP9_DXVA.Pic.stVP9Segments（跨帧有效值）；
 *   - 图像：VPP9_HEADER 的 FrameType/ShowFrame/ErrorResilient/IntraOnly/AllowHighPrecisionMv/
 *     RefreshFrameContext/FrameParallelDecoding/FrameContextIdx/ResetFrameContext/
 *     RefreshFrameFlags/RefSignBias[3]/InterpFilter/BaseQIndex/YDcDeltaQ/UvDcDeltaQ/UvAcDeltaQ/
 *     Log2TileCols/Log2TileRows；UsePrevFrameMvs 取 VPP9_DXVA.Pic.wControlInfoFlags 的位 2；
 *   - 表面与参考：VPP9_DXVA.Pic.CurrPic.Index7Bits 是当前表面号，frame_refs[3] 是三个名字
 *     参考的表面号（127 表示空，换成 -1）；VPP9_STATE 只用于解析与分配，不直接进 StdVideo；
 *   - 码流的头边界：VPP9_HEADER.HeaderBytes 与 FirstPartitionSize 进
 *     VkVideoDecodeVP9PictureInfoKHR 的三项偏移。 */
static StdVideoVP9InterpolationFilter
vkv_vp9_interp(uint32_t filter)
{
   switch (filter) {
   case 0u: return STD_VIDEO_VP9_INTERPOLATION_FILTER_EIGHTTAP_SMOOTH;
   case 1u: return STD_VIDEO_VP9_INTERPOLATION_FILTER_EIGHTTAP;
   case 2u: return STD_VIDEO_VP9_INTERPOLATION_FILTER_EIGHTTAP_SHARP;
   case 3u: return STD_VIDEO_VP9_INTERPOLATION_FILTER_BILINEAR;
   default: return STD_VIDEO_VP9_INTERPOLATION_FILTER_SWITCHABLE;
   }
}

static int
vkv_vp9_plan_build(VkvVP9Plan *p, const VDV_VP9_SEGMENT *seg, char *why, size_t cap)
{
   VPP9_STATE state;
   uint32_t i;
   int rc;

   memset(p, 0, sizeof(p[0]));
   p->seg = seg;
   p->coded_width = seg->Width;
   p->coded_height = seg->Height;
   p->bit_depth = seg->Profile == 2u ? 10u : 8u;

   Vpp9StateInit(&state);
   for (i = 0u; i < seg->FrameCount && i < VKV_MAX_FRAMES; i++) {
      const VDV_VP9_FRAME *vf = &seg->Frames[i];
      VkvVP9Frame *f;
      VPP9_SLOTS slots;
      VPP9_HEADER h;
      VPP9_DXVA dx;
      uint32_t j;

      if (vf->Bytes == 0u)
         continue;
      memset(&slots, 0, sizeof(slots));
      for (j = 0u; j < 8u; j++) {
         slots.Width[j] = state.Slots.Width[j];
         slots.Height[j] = state.Slots.Height[j];
      }
      memset(&h, 0, sizeof(h));
      memset(&dx, 0, sizeof(dx));
      rc = Vpp9ParseHeader(vf->Data, vf->Bytes, &slots, &h);
      if (rc != VPP9_OK) {
         snprintf(why, cap, "frame %u: header parse returned %d at %s=%u", (unsigned)i, rc,
                  h.ErrField != NULL ? h.ErrField : "?", (unsigned)h.ErrValue);
         return -1;
      }
      if (h.ShowExisting != 0u)
         continue;
      rc = Vpp9FrameBuild(&h, vf->Bytes, &state, &dx);
      if (rc != VPP9_OK) {
         snprintf(why, cap, "frame %u: frame build returned %d", (unsigned)i, rc);
         return -1;
      }
      if (p->frame_count >= VKV_MAX_FRAMES) {
         snprintf(why, cap, "the segment has more than %u submitted frames",
                  (unsigned)VKV_MAX_FRAMES);
         return -1;
      }
      f = &p->frames[p->frame_count];
      memset(f, 0, sizeof(f[0]));
      f->slot = dx.Pic.CurrPic.Index7Bits;
      f->data = vf->Data;
      f->bytes = vf->Bytes;
      f->header_bytes = h.HeaderBytes;
      f->first_partition = h.FirstPartitionSize;
      f->display = vf->DisplayIndex != VDV_VP9_HIDDEN;
      f->expected_crc = vf->Crc32;
      f->ref_count = 0u;
      for (j = 0u; j < 3u; j++) {
         f->ref_slots[j] = (dx.Pic.frame_refs[j].Index7Bits == VPP9_INVALID_ENTRY)
                              ? -1 : (int32_t)dx.Pic.frame_refs[j].Index7Bits;
         if (f->ref_slots[j] >= 0) {
            uint32_t k;
            bool seen = false;

            for (k = 0u; k < f->ref_count; k++) {
               if (f->ref_list[k] == f->ref_slots[j])
                  seen = true;
            }
            if (!seen)
               f->ref_list[f->ref_count++] = f->ref_slots[j];
         }
      }

      memset(&f->color, 0, sizeof(f->color));
      f->color.flags.color_range = h.ColorRange != 0u;
      f->color.BitDepth = (uint8_t)(dx.Pic.BitDepthMinus8Luma + 8u);
      f->color.subsampling_x = (uint8_t)h.SubsamplingX;
      f->color.subsampling_y = (uint8_t)h.SubsamplingY;
      f->color.color_space = (StdVideoVP9ColorSpace)h.ColorSpace;

      memset(&f->loop_filter, 0, sizeof(f->loop_filter));
      f->loop_filter.flags.loop_filter_delta_enabled = h.LoopDeltaEnabled != 0u;
      f->loop_filter.flags.loop_filter_delta_update = h.LoopDeltaUpdate != 0u;
      f->loop_filter.loop_filter_level = (uint8_t)h.LoopFilterLevel;
      f->loop_filter.loop_filter_sharpness = (uint8_t)h.LoopFilterSharpness;
      f->loop_filter.update_ref_delta = (uint8_t)(h.RefDeltaPresent != 0u ? 1u : 0u);
      f->loop_filter.update_mode_delta = (uint8_t)(h.ModeDeltaPresent != 0u ? 1u : 0u);
      for (j = 0u; j < STD_VIDEO_VP9_MAX_REF_FRAMES; j++)
         f->loop_filter.loop_filter_ref_deltas[j] = (int8_t)dx.Pic.ref_deltas[j];
      for (j = 0u; j < STD_VIDEO_VP9_LOOP_FILTER_ADJUSTMENTS; j++)
         f->loop_filter.loop_filter_mode_deltas[j] = (int8_t)dx.Pic.mode_deltas[j];

      memset(&f->segmentation, 0, sizeof(f->segmentation));
      f->segmentation.flags.segmentation_update_map = h.Seg.UpdateMap != 0u;
      f->segmentation.flags.segmentation_temporal_update = h.Seg.TemporalUpdate != 0u;
      f->segmentation.flags.segmentation_update_data = h.Seg.UpdateData != 0u;
      f->segmentation.flags.segmentation_abs_or_delta_update =
         dx.Pic.stVP9Segments.wSegmentInfoFlags & 0x08u ? true : false;
      for (j = 0u; j < STD_VIDEO_VP9_MAX_SEGMENTATION_TREE_PROBS; j++)
         f->segmentation.segmentation_tree_probs[j] = (uint8_t)h.Seg.TreeProbs[j];
      for (j = 0u; j < STD_VIDEO_VP9_MAX_SEGMENTATION_PRED_PROB; j++)
         f->segmentation.segmentation_pred_prob[j] = (uint8_t)h.Seg.PredProbs[j];
      for (j = 0u; j < STD_VIDEO_VP9_MAX_SEGMENTS; j++) {
         uint32_t k;

         f->segmentation.FeatureEnabled[j] = (uint8_t)dx.Pic.stVP9Segments.feature_mask[j];
         for (k = 0u; k < STD_VIDEO_VP9_SEG_LVL_MAX; k++)
            f->segmentation.FeatureData[j][k] =
               (int16_t)dx.Pic.stVP9Segments.feature_data[j][k];
      }

      memset(&f->pic, 0, sizeof(f->pic));
      f->pic.flags.error_resilient_mode = h.ErrorResilient != 0u;
      f->pic.flags.intra_only = h.IntraOnly != 0u;
      f->pic.flags.allow_high_precision_mv = h.AllowHighPrecisionMv != 0u;
      f->pic.flags.refresh_frame_context = h.RefreshFrameContext != 0u;
      f->pic.flags.frame_parallel_decoding_mode = h.FrameParallelDecoding != 0u;
      f->pic.flags.segmentation_enabled = h.Seg.Enabled != 0u;
      f->pic.flags.show_frame = h.ShowFrame != 0u;
      f->pic.flags.UsePrevFrameMvs =
         (dx.Pic.wControlInfoFlags & 0x04u) != 0u;
      f->pic.profile = (StdVideoVP9Profile)h.Profile;
      f->pic.frame_type = (h.FrameType != 0u) ? STD_VIDEO_VP9_FRAME_TYPE_NON_KEY
                                              : STD_VIDEO_VP9_FRAME_TYPE_KEY;
      f->pic.frame_context_idx = (uint8_t)h.FrameContextIdx;
      f->pic.reset_frame_context = (uint8_t)h.ResetFrameContext;
      f->pic.refresh_frame_flags = (uint8_t)h.RefreshFrameFlags;
      f->pic.ref_frame_sign_bias_mask = (uint8_t)(((h.RefSignBias[0] != 0u) ? 1u : 0u) << 1 |
                                                   ((h.RefSignBias[1] != 0u) ? 1u : 0u) << 2 |
                                                   ((h.RefSignBias[2] != 0u) ? 1u : 0u) << 3);
      f->pic.interpolation_filter = vkv_vp9_interp(h.InterpFilter);
      f->pic.base_q_idx = (uint8_t)h.BaseQIndex;
      f->pic.delta_q_y_dc = (int8_t)h.YDcDeltaQ;
      f->pic.delta_q_uv_dc = (int8_t)h.UvDcDeltaQ;
      f->pic.delta_q_uv_ac = (int8_t)h.UvAcDeltaQ;
      f->pic.tile_cols_log2 = (uint8_t)h.Log2TileCols;
      f->pic.tile_rows_log2 = (uint8_t)h.Log2TileRows;
      f->pic.pColorConfig = &f->color;
      f->pic.pLoopFilter = &f->loop_filter;
      f->pic.pSegmentation = &f->segmentation;

      p->frame_count++;
   }
   if (p->frame_count == 0u) {
      snprintf(why, cap, "the segment has no submittable frame");
      return -1;
   }

   memset(&p->vp9_profile, 0, sizeof(p->vp9_profile));
   p->vp9_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_PROFILE_INFO_KHR;
   p->vp9_profile.stdProfile = (StdVideoVP9Profile)seg->Profile;
   memset(&p->profile, 0, sizeof(p->profile));
   p->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   p->profile.pNext = &p->vp9_profile;
   p->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_VP9_BIT_KHR;
   p->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   p->profile.lumaBitDepth = p->bit_depth > 8u ? VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR
                                               : VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   p->profile.chromaBitDepth = p->profile.lumaBitDepth;
   return 0;
}

static int
vkv_vp9_record(VkvDecRun *run, VkCommandBuffer cmd, uint32_t index)
{
   VkvVP9Plan *p = (VkvVP9Plan *)run->plan;
   VkvVP9Frame *f = &p->frames[index];
   VkVideoReferenceSlotInfoKHR refs[VKV_MAX_REFS];
   VkVideoPictureResourceInfoKHR ref_resources[VKV_MAX_REFS];
   VkVideoDecodeVP9PictureInfoKHR pic;
   VkVideoInlineQueryInfoKHR inline_query;
   VkVideoReferenceSlotInfoKHR setup;
   VkVideoPictureResourceInfoKHR dst;
   VkVideoDecodeInfoKHR info;
   uint32_t i;

   vkv_dec_slot_resource(run, f->slot, &dst, false);
   memset(&setup, 0, sizeof(setup));
   setup.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup.slotIndex = (int32_t)f->slot;
   setup.pPictureResource = &dst;

   for (i = 0u; i < f->ref_count; i++) {
      vkv_dec_slot_resource(run, (uint32_t)f->ref_list[i], &ref_resources[i], false);
      memset(&refs[i], 0, sizeof(refs[i]));
      refs[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      refs[i].slotIndex = f->ref_list[i];
      refs[i].pPictureResource = &ref_resources[i];
   }

   memset(&inline_query, 0, sizeof(inline_query));
   inline_query.sType = VK_STRUCTURE_TYPE_VIDEO_INLINE_QUERY_INFO_KHR;
   inline_query.queryPool = run->query;
   inline_query.firstQuery = index;
   inline_query.queryCount = 1u;

   memset(&pic, 0, sizeof(pic));
   pic.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_PICTURE_INFO_KHR;
   pic.pStdPictureInfo = &f->pic;
   for (i = 0u; i < 3u; i++)
      pic.referenceNameSlotIndices[i] = f->ref_slots[i];
   pic.uncompressedHeaderOffset = 0u;
   /* 非压缩头与压缩头的边界取自解析头：三项偏移都相对本帧的码流缓冲。 */
   pic.compressedHeaderOffset = f->header_bytes;
   pic.tilesOffset = f->header_bytes + f->first_partition;
   pic.pNext = &inline_query;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR;
   info.pNext = &pic;
   info.srcBuffer = run->stream[index].buffer;
   info.srcBufferOffset = 0u;
   info.srcBufferRange = run->stream_range[index];
   info.dstPictureResource = dst;
   info.pSetupReferenceSlot = &setup;
   info.referenceSlotCount = f->ref_count;
   info.pReferenceSlots = f->ref_count != 0u ? refs : NULL;
   pfn_vkCmdDecodeVideoKHR(cmd, &info);
   return 0;
}

static void
vkv_vp9_segment(VkvEnv *e, const VDV_VP9_SEGMENT *seg, bool ten_bit_only, const char *group)
{
   VkvVP9Plan plan;
   VkvDecRun run;
   VkvVideoCaps caps;
   char why[256];
   char name[128];
   uint32_t frame_bytes[VKV_MAX_FRAMES];
   uint32_t i;
   uint32_t slots;
   VkResult res;

   snprintf(name, sizeof(name), "%s-%s", group, seg->Name);
   if (ten_bit_only && seg->Profile != 2u) {
      vkv_test(name, VKV_SKIP, "the segment is 8-bit; -p010 runs the 10-bit segments");
      return;
   }
   if (vkv_vp9_plan_build(&plan, seg, why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "parse: %s", why);
      return;
   }
   memset(&caps, 0, sizeof(caps));
   {
      VkVideoDecodeVP9CapabilitiesKHR vp9cap;

      memset(&vp9cap, 0, sizeof(vp9cap));
      vp9cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_VP9_CAPABILITIES_KHR;
      res = vkv_video_caps_query(e, &plan.profile,
                                 plan.bit_depth > 8u
                                    ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16
                                    : VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                                 &vp9cap, &caps, why, sizeof(why));
   }
   if (res != VK_SUCCESS) {
      vkv_test(name, VKV_SKIP, "caps: %s", why);
      goto out;
   }
   if (plan.coded_width < caps.caps.minCodedExtent.width ||
       plan.coded_height < caps.caps.minCodedExtent.height ||
       plan.coded_width > caps.caps.maxCodedExtent.width ||
       plan.coded_height > caps.caps.maxCodedExtent.height) {
      vkv_test(name, VKV_SKIP,
               "coded extent %ux%u is outside the device's %ux%u..%ux%u",
               (unsigned)plan.coded_width, (unsigned)plan.coded_height,
               (unsigned)caps.caps.minCodedExtent.width,
               (unsigned)caps.caps.minCodedExtent.height,
               (unsigned)caps.caps.maxCodedExtent.width,
               (unsigned)caps.caps.maxCodedExtent.height);
      goto out;
   }
   /* VP9 最多同时用到 8 个参考槽加当前帧，共 9 个槽（Vpp9FrameBuild 的表面池是 10，
    * 但按最小号分配时最大号是 8）。槽数不超过设备报出的 maxDpbSlots。 */
   slots = caps.caps.maxDpbSlots < 10u ? caps.caps.maxDpbSlots : 10u;
   if (slots < 9u) {
      vkv_test(name, VKV_SKIP, "the device reports %u DPB slot(s), VP9 needs 9",
               (unsigned)slots);
      goto out;
   }
   for (i = 0u; i < plan.frame_count; i++)
      frame_bytes[i] = plan.frames[i].bytes;
   if (vkv_dec_create(&run, e, &plan.profile, &caps, plan.bit_depth,
                      slots, plan.frame_count, plan.coded_width, plan.coded_height,
                      frame_bytes, false, NULL, vkv_vp9_record, &plan, why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "create: %s", why);
      goto out;
   }
   for (i = 0u; i < plan.frame_count; i++) {
      if (vkv_dec_bind_stream(&run, i, plan.frames[i].data, plan.frames[i].bytes,
                              why, sizeof(why)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", why);
         vkv_dec_destroy(&run);
         goto out;
      }
   }

   for (i = 0u; i < plan.frame_count; i++) {
      VkQueryResultStatusKHR status = 0;
      char reason[256];

      reason[0] = '\0';
      if (vkv_dec_decode_frame(&run, i, i == 0u, reason, sizeof(reason)) != 0 ||
          vkv_dec_read_status(&run, i, &status) != VK_SUCCESS) {
         vkv_test(name, VKV_FAIL, "frame %u: %s", (unsigned)i,
                  reason[0] != '\0' ? reason : "the query result status is not readable");
         vkv_dec_destroy(&run);
         goto out;
      }
      if (!plan.frames[i].display)
         continue;
      if (status != VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
         vkv_test(name, VKV_FAIL, "frame %u: query status 0x%x", (unsigned)i,
                  (unsigned)status);
         vkv_dec_destroy(&run);
         goto out;
      }
      if (vkv_dec_copy_frame(&run, i, run.slot[plan.frames[i].slot].image,
                             VK_IMAGE_LAYOUT_VIDEO_DECODE_DPB_KHR,
                             run.slot_gfx[plan.frames[i].slot],
                             reason, sizeof(reason)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", reason);
         vkv_dec_destroy(&run);
         goto out;
      }
      {
         uint32_t crc = vkv_image_crc(&run, (const uint8_t *)run.readback[i].map,
                                      plan.coded_width, plan.coded_height, 0u, 0u);
         if (crc != plan.frames[i].expected_crc) {
            vkv_test(name, VKV_FAIL, "frame %u: crc 0x%08x, expected 0x%08x", (unsigned)i,
                     (unsigned)crc, (unsigned)plan.frames[i].expected_crc);
            vkv_dec_destroy(&run);
            goto out;
         }
      }
   }
   vkv_test(name, VKV_PASS, "frames=%u depth=%u digests match",
            (unsigned)plan.frame_count, (unsigned)plan.bit_depth);
   vkv_dec_destroy(&run);
out:
   ;
}

static void
vkv_test_vp9(VkvEnv *e, bool ten_bit_only)
{
   uint32_t i;
   bool ran = false;

   if (!e->device_created || !e->has_video_family || e->video_family == VKV_NO_FAMILY ||
       pfn_vkCmdDecodeVideoKHR == NULL) {
      vkv_test(ten_bit_only ? "p010-vp9" : "vp9", VKV_SKIP,
               "this device reports no Vulkan video decode queue family");
      return;
   }
   for (i = 0u; i < VDV_VP9_SEGMENT_COUNT; i++) {
      if (ten_bit_only && k_vdv_vp9_segments[i].Profile != 2u)
         continue;
      ran = true;
      vkv_vp9_segment(e, &k_vdv_vp9_segments[i], ten_bit_only,
                      ten_bit_only ? "p010" : "vp9");
   }
   if (!ran)
      vkv_test(ten_bit_only ? "p010-vp9" : "vp9", VKV_SKIP,
               "the VP9 vectors have no 10-bit segment");
}

/* ------------------------------------------------------------------ */
/* 12. -av1                                                            */
/* ------------------------------------------------------------------ */

#define VKV_AV1_TILE_ARRAYS 64u
#define VKV_AV1_MAX_REFS 8u

typedef struct {
   bool submit;                /* show_existing 的帧不提交 */
   bool display;
   bool apply_grain;
   uint32_t slot;              /* 这一帧的表面号（VpaFrameBuild 分配或所指的表面） */
   const uint8_t *stream;      /* 整个时间单元的载荷（码流缓冲的内容） */
   uint32_t stream_bytes;
   uint32_t frame_header_offset;
   uint32_t tile_count;
   uint32_t tile_offsets[VPA_MAX_TILES];
   uint32_t tile_sizes[VPA_MAX_TILES];
   const char *expected_md5;

   StdVideoDecodeAV1PictureInfo pic;
   StdVideoAV1TileInfo tile_info;
   StdVideoAV1Quantization quant;
   StdVideoAV1Segmentation segmentation;
   StdVideoAV1LoopFilter loop_filter;
   StdVideoAV1CDEF cdef;
   StdVideoAV1LoopRestoration lr;
   StdVideoAV1GlobalMotion gm;
   StdVideoAV1FilmGrain film_grain;
   uint16_t mi_col[VKV_AV1_TILE_ARRAYS];
   uint16_t mi_row[VKV_AV1_TILE_ARRAYS];
   uint16_t w_sbs[VKV_AV1_TILE_ARRAYS];
   uint16_t h_sbs[VKV_AV1_TILE_ARRAYS];

   int32_t ref_slots[STD_VIDEO_AV1_REFS_PER_FRAME];
   uint32_t ref_count;
   int32_t ref_list[VKV_AV1_MAX_REFS];
   StdVideoDecodeAV1ReferenceInfo ref_info[VKV_AV1_MAX_REFS];
   StdVideoDecodeAV1ReferenceInfo cur;
   uint8_t order_hints[STD_VIDEO_AV1_TOTAL_REFS_PER_FRAME];
   uint8_t sign_bias;
} VkvAV1Frame;

typedef struct {
   const VDVA1_SEGMENT *seg;
   VkVideoDecodeAV1ProfileInfoKHR av1_profile;
   VkVideoProfileInfoKHR profile;
   VkVideoDecodeAV1SessionParametersCreateInfoKHR pcreate;
   VPA_SEQ_HEADER seq_info;
   StdVideoAV1SequenceHeader seq;
   StdVideoAV1ColorConfig color;
   StdVideoAV1TimingInfo timing;

   VkvAV1Frame frames[VKV_MAX_FRAMES];
   uint32_t frame_count;
   uint32_t display_count;
   uint32_t bit_depth;
   uint32_t coded_width;
   uint32_t coded_height;
   bool grain;
   int32_t slot_entry[VPA_NUM_REF_FRAMES]; /* 最后刷新这一槽的计划项；-1 表示槽空 */
} VkvAV1Plan;

/* 把 VPA_SEQ_HEADER（vdecprobe_av1.h 的序列头解析域，5.5）换成 StdVideoAV1SequenceHeader：
 *   - 标志：StillPicture、ReducedStillPictureHeader、Use128x128Superblock、EnableFilterIntra、
 *     EnableIntraEdgeFilter、EnableInterintraCompound、EnableMaskedCompound、EnableWarpedMotion、
 *     EnableDualFilter、EnableOrderHint、EnableJntComp、EnableRefFrameMvs、FrameIdNumbersPresent、
 *     EnableSuperres、EnableCdef、EnableRestoration、FilmGrainParamsPresent、TimingInfoPresent、
 *     InitialDisplayDelayPresent 逐个对应；
 *   - 数值：SeqProfile、FrameWidthBits-1、FrameHeightBits-1、MaxFrameWidth-1、MaxFrameHeight-1、
 *     DeltaFrameIdLength-2、AdditionalFrameIdLength-1、OrderHintBits-1（0 时也记 0）、
 *     SeqForceIntegerMv、SeqForceScreenContentTools；
 *   - 颜色配置：BitDepth、SubsamplingX/Y、MonoChrome、ColorRange、SeparateUvDeltaQ、
 *     ColorDescriptionPresent、ColorPrimaries、TransferCharacteristics、MatrixCoefficients、
 *     ChromaSamplePosition；
 *   - 计时：NumUnitsInDisplayTick、TimeScale、NumTicksPerPicture-1、EqualPictureInterval。 */
static void
vkv_av1_fill_seq(VkvAV1Plan *p, const VPA_SEQ_HEADER *seq)
{
   StdVideoAV1SequenceHeader *s = &p->seq;

   p->seq_info = seq[0];
   p->bit_depth = seq->BitDepth;

   memset(&p->timing, 0, sizeof(p->timing));
   p->timing.flags.equal_picture_interval = seq->EqualPictureInterval != 0u;
   p->timing.num_units_in_display_tick = seq->NumUnitsInDisplayTick;
   p->timing.time_scale = seq->TimeScale;
   p->timing.num_ticks_per_picture_minus_1 =
      seq->NumTicksPerPicture != 0u ? seq->NumTicksPerPicture - 1u : 0u;

   memset(&p->color, 0, sizeof(p->color));
   p->color.flags.mono_chrome = seq->MonoChrome != 0u;
   p->color.flags.color_range = seq->ColorRange != 0u;
   p->color.flags.separate_uv_delta_q = seq->SeparateUvDeltaQ != 0u;
   p->color.flags.color_description_present_flag = seq->ColorDescriptionPresent != 0u;
   p->color.BitDepth = (uint8_t)seq->BitDepth;
   p->color.subsampling_x = (uint8_t)seq->SubsamplingX;
   p->color.subsampling_y = (uint8_t)seq->SubsamplingY;
   p->color.color_primaries = (StdVideoAV1ColorPrimaries)seq->ColorPrimaries;
   p->color.transfer_characteristics =
      (StdVideoAV1TransferCharacteristics)seq->TransferCharacteristics;
   p->color.matrix_coefficients = (StdVideoAV1MatrixCoefficients)seq->MatrixCoefficients;
   p->color.chroma_sample_position =
      (StdVideoAV1ChromaSamplePosition)seq->ChromaSamplePosition;

   memset(s, 0, sizeof(s[0]));
   s->flags.still_picture = seq->StillPicture != 0u;
   s->flags.reduced_still_picture_header = seq->ReducedStillPictureHeader != 0u;
   s->flags.use_128x128_superblock = seq->Use128x128Superblock != 0u;
   s->flags.enable_filter_intra = seq->EnableFilterIntra != 0u;
   s->flags.enable_intra_edge_filter = seq->EnableIntraEdgeFilter != 0u;
   s->flags.enable_interintra_compound = seq->EnableInterintraCompound != 0u;
   s->flags.enable_masked_compound = seq->EnableMaskedCompound != 0u;
   s->flags.enable_warped_motion = seq->EnableWarpedMotion != 0u;
   s->flags.enable_dual_filter = seq->EnableDualFilter != 0u;
   s->flags.enable_order_hint = seq->EnableOrderHint != 0u;
   s->flags.enable_jnt_comp = seq->EnableJntComp != 0u;
   s->flags.enable_ref_frame_mvs = seq->EnableRefFrameMvs != 0u;
   s->flags.frame_id_numbers_present_flag = seq->FrameIdNumbersPresent != 0u;
   s->flags.enable_superres = seq->EnableSuperres != 0u;
   s->flags.enable_cdef = seq->EnableCdef != 0u;
   s->flags.enable_restoration = seq->EnableRestoration != 0u;
   s->flags.film_grain_params_present = seq->FilmGrainParamsPresent != 0u;
   s->flags.timing_info_present_flag = seq->TimingInfoPresent != 0u;
   s->flags.initial_display_delay_present_flag = seq->InitialDisplayDelayPresent != 0u;
   s->seq_profile = (StdVideoAV1Profile)seq->SeqProfile;
   s->frame_width_bits_minus_1 = (uint8_t)(seq->FrameWidthBits - 1u);
   s->frame_height_bits_minus_1 = (uint8_t)(seq->FrameHeightBits - 1u);
   s->max_frame_width_minus_1 = (uint16_t)(seq->MaxFrameWidth - 1u);
   s->max_frame_height_minus_1 = (uint16_t)(seq->MaxFrameHeight - 1u);
   s->delta_frame_id_length_minus_2 = (uint8_t)(seq->DeltaFrameIdLength - 2u);
   s->additional_frame_id_length_minus_1 = (uint8_t)(seq->AdditionalFrameIdLength - 1u);
   s->frame_width_bits_minus_1 = (uint8_t)(seq->FrameWidthBits - 1u);
   s->order_hint_bits_minus_1 =
      (uint8_t)(seq->OrderHintBits != 0u ? seq->OrderHintBits - 1u : 0u);
   s->seq_force_integer_mv = (uint8_t)seq->SeqForceIntegerMv;
   s->seq_force_screen_content_tools = (uint8_t)seq->SeqForceScreenContentTools;
   s->pColorConfig = &p->color;
   s->pTimingInfo = seq->TimingInfoPresent != 0u ? &p->timing : NULL;
}

/* 用 VPA_FRAME_HEADER（vdecprobe_av1.h 的帧头解析域，5.9）填一帧的 StdVideo 结构；参考表
 * 由 vkv_av1_gather_refs 另填。各组的来源：
 *   - Quantization：Quant.BaseQIdx/DeltaQYDc/DeltaQUDc/DeltaQUAc/DeltaQVDc/DeltaQVAc/
 *     DiffUvDelta/UsingQmatrix/QmY/QmU/QmV；
 *   - Segmentation：Segmentation.FeatureEnabled[][] 与 FeatureData[][]（FeatureEnabled 按位
 *     压成 Std 的掩码）；
 *   - LoopFilter：LoopFilter.Level[4]/Sharpness/DeltaEnabled/DeltaUpdate/RefDeltas[8]/
 *     ModeDeltas[2]；
 *   - CDEF：Cdef.Damping-3、Bits 与四个强度数组；
 *   - LoopRestoration：Lr.FrameRestorationType[3]（解析时已按 6.10.15 重映射）、
 *     UnitShift/UvShift（Std 的 LoopRestorationSize 记 1+shift，与 RADV 的
 *     log2_restoration_size_minus5 同一口径）；
 *   - GlobalMotion：GlobalMotion.GmType[7] 与 Params[7][6]，参考名 i 写到 Std 的下标 i + 1；
 *   - FilmGrain：FilmGrain 的 ApplyGrain/UpdateGrain/各点与 AR 系数（AR 系数按 plus128 的
 *     字节值存放）；
 *   - TileInfo：Tile.TileCols/TileRows/ContextUpdateTileId/UniformTileSpacingFlag/
 *     TileSizeBytes-1，边界取 MiColStarts/MiRowStarts（4 像素单位），宽度按 SbShift 换算；
 *   - PictureInfo：FrameType、CurrentFrameId、OrderHint、PrimaryRefFrame、RefreshFrameFlags、
 *     InterpolationFilter、TxMode、DeltaQRes/DeltaLfRes、SkipModeFrame[2]、SuperresDenom、
 *     以及各 flags 字段（ErrorResilientMode、DisableCdfUpdate、UseSuperres、
 *     RenderAndFrameSizeDifferent、AllowScreenContentTools、IsFilterSwitchable、
 *     ForceIntegerMv、FrameSizeOverrideFlag、BufferRemovalTimePresent、AllowIntrabc、
 *     FrameRefsShortSignaling、AllowHighPrecisionMv、IsMotionModeSwitchable、UseRefFrameMvs、
 *     DisableFrameEndUpdateCdf、AllowWarpedMotion、ReducedTxSet、ReferenceSelect、
 *     SkipModePresent、DeltaQPresent/DeltaLfPresent/DeltaLfMulti、Segmentation 四个标志、
 *     Lr.UsesLr/UsesChromaLr、FilmGrain.ApplyGrain）。 */
static void
vkv_av1_fill_frame(VkvAV1Frame *f, const VPA_FRAME_HEADER *fh)
{
   uint32_t i;
   uint32_t j;
   uint32_t sb_shift = fh->Tile.SbShift;

   memset(&f->quant, 0, sizeof(f->quant));
   f->quant.flags.using_qmatrix = fh->Quant.UsingQmatrix != 0u;
   f->quant.flags.diff_uv_delta = fh->Quant.DiffUvDelta != 0u;
   f->quant.base_q_idx = (uint8_t)fh->Quant.BaseQIdx;
   f->quant.DeltaQYDc = (int8_t)fh->Quant.DeltaQYDc;
   f->quant.DeltaQUDc = (int8_t)fh->Quant.DeltaQUDc;
   f->quant.DeltaQUAc = (int8_t)fh->Quant.DeltaQUAc;
   f->quant.DeltaQVDc = (int8_t)fh->Quant.DeltaQVDc;
   f->quant.DeltaQVAc = (int8_t)fh->Quant.DeltaQVAc;
   f->quant.qm_y = (uint8_t)fh->Quant.QmY;
   f->quant.qm_u = (uint8_t)fh->Quant.QmU;
   f->quant.qm_v = (uint8_t)fh->Quant.QmV;

   memset(&f->segmentation, 0, sizeof(f->segmentation));
   for (i = 0u; i < STD_VIDEO_AV1_MAX_SEGMENTS; i++) {
      for (j = 0u; j < STD_VIDEO_AV1_SEG_LVL_MAX; j++) {
         if (fh->Segmentation.FeatureEnabled[i][j] != 0u)
            f->segmentation.FeatureEnabled[i] |= (uint8_t)(1u << j);
         f->segmentation.FeatureData[i][j] = (int16_t)fh->Segmentation.FeatureData[i][j];
      }
   }

   memset(&f->loop_filter, 0, sizeof(f->loop_filter));
   f->loop_filter.flags.loop_filter_delta_enabled = fh->LoopFilter.DeltaEnabled != 0u;
   f->loop_filter.flags.loop_filter_delta_update = fh->LoopFilter.DeltaUpdate != 0u;
   for (i = 0u; i < STD_VIDEO_AV1_MAX_LOOP_FILTER_STRENGTHS; i++)
      f->loop_filter.loop_filter_level[i] = (uint8_t)fh->LoopFilter.Level[i];
   f->loop_filter.loop_filter_sharpness = (uint8_t)fh->LoopFilter.Sharpness;
   for (i = 0u; i < STD_VIDEO_AV1_TOTAL_REFS_PER_FRAME; i++)
      f->loop_filter.loop_filter_ref_deltas[i] = (int8_t)fh->LoopFilter.RefDeltas[i];
   for (i = 0u; i < STD_VIDEO_AV1_LOOP_FILTER_ADJUSTMENTS; i++)
      f->loop_filter.loop_filter_mode_deltas[i] = (int8_t)fh->LoopFilter.ModeDeltas[i];

   memset(&f->cdef, 0, sizeof(f->cdef));
   f->cdef.cdef_damping_minus_3 =
      (uint8_t)(fh->Cdef.Damping >= 3u ? fh->Cdef.Damping - 3u : 0u);
   f->cdef.cdef_bits = (uint8_t)fh->Cdef.Bits;
   for (i = 0u; i < STD_VIDEO_AV1_MAX_CDEF_FILTER_STRENGTHS; i++) {
      f->cdef.cdef_y_pri_strength[i] = (uint8_t)fh->Cdef.YPriStrength[i];
      f->cdef.cdef_y_sec_strength[i] = (uint8_t)fh->Cdef.YSecStrength[i];
      f->cdef.cdef_uv_pri_strength[i] = (uint8_t)fh->Cdef.UvPriStrength[i];
      f->cdef.cdef_uv_sec_strength[i] = (uint8_t)fh->Cdef.UvSecStrength[i];
   }

   memset(&f->lr, 0, sizeof(f->lr));
   for (i = 0u; i < STD_VIDEO_AV1_MAX_NUM_PLANES; i++)
      f->lr.FrameRestorationType[i] =
         (StdVideoAV1FrameRestorationType)fh->Lr.FrameRestorationType[i];
   f->lr.LoopRestorationSize[0] = (uint16_t)(1u + fh->Lr.UnitShift);
   f->lr.LoopRestorationSize[1] = (uint16_t)(1u + fh->Lr.UnitShift - fh->Lr.UvShift);
   f->lr.LoopRestorationSize[2] = f->lr.LoopRestorationSize[1];

   /* StdVideoAV1GlobalMotion 的两个数组按参考帧号排（0 是 INTRA_FRAME，1～7 是 LAST_FRAME～
    * ALTREF_FRAME）；VPA_GLOBAL_MOTION 按参考名排（0～6 是 LAST～ALTREF）。参考名 i 写到
    * 下标 i + 1；下标 0 没有全局运动，留恒等模型的初值（第 2、5 个分量为 1 << 16）。 */
   memset(&f->gm, 0, sizeof(f->gm));
   f->gm.gm_params[0][2] = 1 << 16;
   f->gm.gm_params[0][5] = 1 << 16;
   for (i = 0u; i < VPA_REFS_PER_FRAME && i + 1u < STD_VIDEO_AV1_NUM_REF_FRAMES; i++) {
      f->gm.GmType[i + 1u] = (uint8_t)fh->GlobalMotion.GmType[i];
      for (j = 0u; j < STD_VIDEO_AV1_GLOBAL_MOTION_PARAMS; j++)
         f->gm.gm_params[i + 1u][j] = fh->GlobalMotion.Params[i][j];
   }

   memset(&f->film_grain, 0, sizeof(f->film_grain));
   if (fh->FilmGrain.ApplyGrain != 0u) {
      const VPA_FILM_GRAIN *g = &fh->FilmGrain;

      f->film_grain.flags.chroma_scaling_from_luma = g->ChromaScalingFromLuma != 0u;
      f->film_grain.flags.overlap_flag = g->OverlapFlag != 0u;
      f->film_grain.flags.clip_to_restricted_range = g->ClipToRestrictedRange != 0u;
      f->film_grain.flags.update_grain = g->UpdateGrain != 0u;
      f->film_grain.grain_scaling_minus_8 = (uint8_t)g->GrainScalingMinus8;
      f->film_grain.ar_coeff_lag = (uint8_t)g->ArCoeffLag;
      f->film_grain.ar_coeff_shift_minus_6 = (uint8_t)g->ArCoeffShiftMinus6;
      f->film_grain.grain_scale_shift = (uint8_t)g->GrainScaleShift;
      f->film_grain.grain_seed = (uint16_t)g->GrainSeed;
      f->film_grain.film_grain_params_ref_idx = (uint8_t)g->FilmGrainParamsRefIdx;
      f->film_grain.num_y_points = (uint8_t)g->NumYPoints;
      for (i = 0u; i < g->NumYPoints && i < STD_VIDEO_AV1_MAX_NUM_Y_POINTS; i++) {
         f->film_grain.point_y_value[i] = (uint8_t)g->PointYValue[i];
         f->film_grain.point_y_scaling[i] = (uint8_t)g->PointYScaling[i];
      }
      f->film_grain.num_cb_points = (uint8_t)g->NumCbPoints;
      for (i = 0u; i < g->NumCbPoints && i < STD_VIDEO_AV1_MAX_NUM_CB_POINTS; i++) {
         f->film_grain.point_cb_value[i] = (uint8_t)g->PointCbValue[i];
         f->film_grain.point_cb_scaling[i] = (uint8_t)g->PointCbScaling[i];
      }
      f->film_grain.num_cr_points = (uint8_t)g->NumCrPoints;
      for (i = 0u; i < g->NumCrPoints && i < STD_VIDEO_AV1_MAX_NUM_CR_POINTS; i++) {
         f->film_grain.point_cr_value[i] = (uint8_t)g->PointCrValue[i];
         f->film_grain.point_cr_scaling[i] = (uint8_t)g->PointCrScaling[i];
      }
      /* StdVideo 的字段是 plus_128 值的 8 位表示（与 RADV、ANV 的 uint8 读取同一字节）。 */
      for (i = 0u; i < STD_VIDEO_AV1_MAX_NUM_POS_LUMA; i++)
         f->film_grain.ar_coeffs_y_plus_128[i] = (int8_t)(uint8_t)g->ArCoeffsYPlus128[i];
      for (i = 0u; i < STD_VIDEO_AV1_MAX_NUM_POS_CHROMA; i++) {
         f->film_grain.ar_coeffs_cb_plus_128[i] = (int8_t)(uint8_t)g->ArCoeffsCbPlus128[i];
         f->film_grain.ar_coeffs_cr_plus_128[i] = (int8_t)(uint8_t)g->ArCoeffsCrPlus128[i];
      }
      f->film_grain.cb_mult = (uint8_t)g->CbMult;
      f->film_grain.cb_luma_mult = (uint8_t)g->CbLumaMult;
      f->film_grain.cb_offset = (uint16_t)g->CbOffset;
      f->film_grain.cr_mult = (uint8_t)g->CrMult;
      f->film_grain.cr_luma_mult = (uint8_t)g->CrLumaMult;
      f->film_grain.cr_offset = (uint16_t)g->CrOffset;
   }

   memset(&f->tile_info, 0, sizeof(f->tile_info));
   f->tile_info.flags.uniform_tile_spacing_flag = fh->Tile.UniformTileSpacingFlag != 0u;
   f->tile_info.TileCols = (uint8_t)fh->Tile.TileCols;
   f->tile_info.TileRows = (uint8_t)fh->Tile.TileRows;
   f->tile_info.context_update_tile_id = (uint16_t)fh->Tile.ContextUpdateTileId;
   f->tile_info.tile_size_bytes_minus_1 =
      (uint8_t)(fh->Tile.TileCols * fh->Tile.TileRows > 1u ? fh->Tile.TileSizeBytes - 1u : 0u);
   f->tile_info.pMiColStarts = f->mi_col;
   f->tile_info.pMiRowStarts = f->mi_row;
   f->tile_info.pWidthInSbsMinus1 = f->w_sbs;
   f->tile_info.pHeightInSbsMinus1 = f->h_sbs;
   {
      uint32_t sum = 0u;

      for (i = 0u; i < fh->Tile.TileCols && i < VKV_AV1_TILE_ARRAYS; i++) {
         f->mi_col[i] = (uint16_t)fh->Tile.MiColStarts[i];
         if (i + 1u < fh->Tile.TileCols && i + 1u < VKV_AV1_TILE_ARRAYS) {
            uint32_t w = (fh->Tile.MiColStarts[i + 1u] - fh->Tile.MiColStarts[i]) >> sb_shift;

            f->w_sbs[i] = (uint16_t)(w - 1u);
            sum += w;
         } else {
            f->w_sbs[i] = (uint16_t)(fh->Tile.SbCols - sum - 1u);
         }
      }
      sum = 0u;
      for (i = 0u; i < fh->Tile.TileRows && i < VKV_AV1_TILE_ARRAYS; i++) {
         f->mi_row[i] = (uint16_t)fh->Tile.MiRowStarts[i];
         if (i + 1u < fh->Tile.TileRows && i + 1u < VKV_AV1_TILE_ARRAYS) {
            uint32_t h = (fh->Tile.MiRowStarts[i + 1u] - fh->Tile.MiRowStarts[i]) >> sb_shift;

            f->h_sbs[i] = (uint16_t)(h - 1u);
            sum += h;
         } else {
            f->h_sbs[i] = (uint16_t)(fh->Tile.SbRows - sum - 1u);
         }
      }
      if (fh->Tile.TileCols < VKV_AV1_TILE_ARRAYS)
         f->mi_col[fh->Tile.TileCols] = (uint16_t)fh->Tile.MiColStarts[fh->Tile.TileCols];
      if (fh->Tile.TileRows < VKV_AV1_TILE_ARRAYS)
         f->mi_row[fh->Tile.TileRows] = (uint16_t)fh->Tile.MiRowStarts[fh->Tile.TileRows];
   }

   memset(&f->pic, 0, sizeof(f->pic));
   f->pic.flags.error_resilient_mode = fh->ErrorResilientMode != 0u;
   f->pic.flags.disable_cdf_update = fh->DisableCdfUpdate != 0u;
   f->pic.flags.use_superres = fh->UseSuperres != 0u;
   f->pic.flags.render_and_frame_size_different = fh->RenderAndFrameSizeDifferent != 0u;
   f->pic.flags.allow_screen_content_tools = fh->AllowScreenContentTools != 0u;
   f->pic.flags.is_filter_switchable = fh->IsFilterSwitchable != 0u;
   f->pic.flags.force_integer_mv = fh->ForceIntegerMv != 0u;
   f->pic.flags.frame_size_override_flag = fh->FrameSizeOverrideFlag != 0u;
   f->pic.flags.buffer_removal_time_present_flag = fh->BufferRemovalTimePresent != 0u;
   f->pic.flags.allow_intrabc = fh->AllowIntrabc != 0u;
   f->pic.flags.frame_refs_short_signaling = fh->FrameRefsShortSignaling != 0u;
   f->pic.flags.allow_high_precision_mv = fh->AllowHighPrecisionMv != 0u;
   f->pic.flags.is_motion_mode_switchable = fh->IsMotionModeSwitchable != 0u;
   f->pic.flags.use_ref_frame_mvs = fh->UseRefFrameMvs != 0u;
   f->pic.flags.disable_frame_end_update_cdf = fh->DisableFrameEndUpdateCdf != 0u;
   f->pic.flags.allow_warped_motion = fh->AllowWarpedMotion != 0u;
   f->pic.flags.reduced_tx_set = fh->ReducedTxSet != 0u;
   f->pic.flags.reference_select = fh->ReferenceSelect != 0u;
   f->pic.flags.skip_mode_present = fh->SkipModePresent != 0u;
   f->pic.flags.delta_q_present = fh->DeltaQPresent != 0u;
   f->pic.flags.delta_lf_present = fh->DeltaLfPresent != 0u;
   f->pic.flags.delta_lf_multi = fh->DeltaLfMulti != 0u;
   f->pic.flags.segmentation_enabled = fh->Segmentation.Enabled != 0u;
   f->pic.flags.segmentation_update_map = fh->Segmentation.UpdateMap != 0u;
   f->pic.flags.segmentation_temporal_update = fh->Segmentation.TemporalUpdate != 0u;
   f->pic.flags.segmentation_update_data = fh->Segmentation.UpdateData != 0u;
   f->pic.flags.UsesLr = fh->Lr.UsesLr != 0u;
   f->pic.flags.usesChromaLr = fh->Lr.UsesChromaLr != 0u;
   f->pic.flags.apply_grain = fh->FilmGrain.ApplyGrain != 0u;
   f->pic.frame_type = (StdVideoAV1FrameType)fh->FrameType;
   f->pic.current_frame_id = fh->CurrentFrameId;
   f->pic.OrderHint = (uint8_t)fh->OrderHint;
   f->pic.primary_ref_frame = (uint8_t)fh->PrimaryRefFrame;
   f->pic.refresh_frame_flags = (uint8_t)fh->RefreshFrameFlags;
   f->pic.interpolation_filter = (StdVideoAV1InterpolationFilter)fh->InterpolationFilter;
   f->pic.TxMode = (StdVideoAV1TxMode)fh->TxMode;
   f->pic.delta_q_res = (uint8_t)fh->DeltaQRes;
   f->pic.delta_lf_res = (uint8_t)fh->DeltaLfRes;
   f->pic.SkipModeFrame[0] = (uint8_t)fh->SkipModeFrame[0];
   f->pic.SkipModeFrame[1] = (uint8_t)fh->SkipModeFrame[1];
   f->pic.coded_denom = (uint8_t)fh->SuperresDenom;
   f->pic.pTileInfo = &f->tile_info;
   f->pic.pQuantization = &f->quant;
   f->pic.pSegmentation = &f->segmentation;
   f->pic.pLoopFilter = &f->loop_filter;
   f->pic.pCDEF = &f->cdef;
   f->pic.pLoopRestoration = &f->lr;
   f->pic.pGlobalMotion = &f->gm;
   f->pic.pFilmGrain = fh->FilmGrain.ApplyGrain != 0u ? &f->film_grain : NULL;
}

/* 取这一帧的参考：7 个名字到表面号、参考列表（去重）、每个参考的 StdVideo 参考信息，
 * 以及 StdVideo 的 OrderHints 与符号偏置掩码。必须在 VpaFrameBuild 之前调用（它按更新
 * 之前的参考状态取）。 */
static void
vkv_av1_gather_refs(VkvAV1Plan *p, VkvAV1Frame *f, const VPA_FRAME_HEADER *fh,
                    const VPA_REF_STATE *refs)
{
   uint32_t i;

   f->ref_count = 0u;
   memset(f->order_hints, 0, sizeof(f->order_hints));
   f->sign_bias = 0u;
   for (i = 0u; i < STD_VIDEO_AV1_REFS_PER_FRAME; i++) {
      uint32_t slot = fh->RefFrameIdx[i];

      f->ref_slots[i] = -1;
      if (slot >= VPA_NUM_REF_FRAMES || refs->RefValid[slot] == 0u)
         continue;
      f->ref_slots[i] = (int32_t)refs->SlotSurface[slot];
      f->order_hints[i + 1u] = (uint8_t)refs->RefOrderHint[slot];
      if (p->seq_info.EnableOrderHint != 0u &&
          VpaGetRelativeDist(&p->seq_info, refs->RefOrderHint[slot], fh->OrderHint) > 0)
         f->sign_bias |= (uint8_t)(1u << (i + 1u));
      {
         uint32_t k;
         bool seen = false;

         for (k = 0u; k < f->ref_count; k++) {
            if (f->ref_list[k] == f->ref_slots[i])
               seen = true;
         }
         if (!seen && f->ref_count < VKV_AV1_MAX_REFS) {
            const VkvAV1Frame *src =
               p->slot_entry[slot] >= 0 ? &p->frames[p->slot_entry[slot]] : NULL;
            uint32_t j;

            f->ref_list[f->ref_count] = f->ref_slots[i];
            memset(&f->ref_info[f->ref_count], 0, sizeof(f->ref_info[0]));
            if (src != NULL) {
               f->ref_info[f->ref_count].flags.disable_frame_end_update_cdf =
                  src->pic.flags.disable_frame_end_update_cdf;
               f->ref_info[f->ref_count].flags.segmentation_enabled =
                  src->pic.flags.segmentation_enabled;
               f->ref_info[f->ref_count].frame_type = (uint8_t)src->pic.frame_type;
               f->ref_info[f->ref_count].RefFrameSignBias = src->sign_bias;
               f->ref_info[f->ref_count].OrderHint = src->pic.OrderHint;
               for (j = 0u; j < STD_VIDEO_AV1_TOTAL_REFS_PER_FRAME; j++)
                  f->ref_info[f->ref_count].SavedOrderHints[j] = src->order_hints[j];
            }
            f->ref_count++;
         }
      }
   }
}

/* 本帧作为“当前重建图像”的参考信息（pSetupReferenceSlot 用）。 */
static void
vkv_av1_fill_cur(VkvAV1Frame *f, const VPA_FRAME_HEADER *fh)
{
   memset(&f->cur, 0, sizeof(f->cur));
   f->cur.flags.disable_frame_end_update_cdf = fh->DisableFrameEndUpdateCdf != 0u;
   f->cur.flags.segmentation_enabled = fh->Segmentation.Enabled != 0u;
   f->cur.frame_type = (uint8_t)fh->FrameType;
   f->cur.OrderHint = (uint8_t)fh->OrderHint;
   f->cur.RefFrameSignBias = f->sign_bias;
   f->pic.OrderHints[0] = 0u;
   {
      uint32_t i;

      for (i = 0u; i < STD_VIDEO_AV1_TOTAL_REFS_PER_FRAME; i++)
         f->pic.OrderHints[i] = f->order_hints[i];
   }
}

/* 解析一段 AV1 向量并逐帧填计划。 */
static int
vkv_av1_plan_build(VkvAV1Plan *p, const VDVA1_SEGMENT *seg, char *why, size_t cap)
{
   VPA_IVF head;
   VPA_IVF_FRAME units[VKV_MAX_FRAMES];
   VPA_SEQ_HEADER seq;
   VPA_REF_STATE refs;
   uint32_t unit_count = 0u;
   uint32_t unit;
   uint32_t i;
   int have_seq = 0;
   int rc;

   memset(p, 0, sizeof(p[0]));
   p->seg = seg;
   for (i = 0u; i < VPA_NUM_REF_FRAMES; i++)
      p->slot_entry[i] = -1;
   VpaRefStateInit(&refs);
   memset(&seq, 0, sizeof(seq));
   memset(&head, 0, sizeof(head));
   rc = VpaIvfParseFrames(seg->Ivf, seg->IvfBytes, &head, units, VKV_MAX_FRAMES,
                          &unit_count);
   if (rc != VPA_OK) {
      snprintf(why, cap, "IVF parse returned %d at %s=%u", rc,
               head.Err.Field != NULL ? head.Err.Field : "?", (unsigned)head.Err.Value);
      return -1;
   }
   if (unit_count != seg->FrameCount) {
      snprintf(why, cap, "the IVF file has %u unit(s), the vector header says %u",
               (unsigned)unit_count, (unsigned)seg->FrameCount);
      return -1;
   }

   for (unit = 0u; unit < unit_count; unit++) {
      size_t pos = 0u;
      size_t next = 0u;
      bool pending = false;
      VPA_FRAME_HEADER fh;
      size_t pending_offset = 0u;

      memset(&fh, 0, sizeof(fh));
      while (pos < units[unit].Bytes) {
         VPA_OBU obu;

         rc = VpaObuNext(units[unit].Data, units[unit].Bytes, pos, &obu, &next);
         if (rc != VPA_OK) {
            snprintf(why, cap, "unit %u: OBU parse returned %d at %s=%u", (unsigned)unit, rc,
                     obu.Err.Field != NULL ? obu.Err.Field : "?", (unsigned)obu.Err.Value);
            return -1;
         }
         if (obu.Skip != 0u) {
            pos = next;
            continue;
         }
         if (obu.Type == VPA_OBU_SEQUENCE_HEADER) {
            rc = VpaSeqHeaderFromObu(&obu, &seq);
            if (rc != VPA_OK) {
               snprintf(why, cap, "sequence header returned %d at %s=%u", rc,
                        seq.Err.Field != NULL ? seq.Err.Field : "?", (unsigned)seq.Err.Value);
               return -1;
            }
            vkv_av1_fill_seq(p, &seq);
            have_seq = 1;
         } else if (obu.Type == VPA_OBU_FRAME || obu.Type == VPA_OBU_FRAME_HEADER) {
            VPA_FRAME_HEADER parsed;

            if (have_seq == 0) {
               snprintf(why, cap, "unit %u has no sequence header before it", (unsigned)unit);
               return -1;
            }
            memset(&parsed, 0, sizeof(parsed));
            rc = VpaFrameHeaderParse(obu.Payload, (size_t)obu.Size, &seq, &refs, &parsed);
            if (rc != VPA_OK) {
               snprintf(why, cap, "unit %u: frame header returned %d at %s=%u", (unsigned)unit,
                        rc, parsed.Err.Field != NULL ? parsed.Err.Field : "?",
                        (unsigned)parsed.Err.Value);
               return -1;
            }
            fh = parsed;
            if (fh.ShowExistingFrame != 0u) {
               VkvAV1Frame *f;
               VkvAV1Frame *src = (p->slot_entry[fh.FrameToShowMapIdx] >= 0)
                                     ? &p->frames[p->slot_entry[fh.FrameToShowMapIdx]] : NULL;
               VPA_DXVA dx;

               rc = VpaShowExistingParse(obu.Payload, (size_t)obu.Size, &seq, &refs, &fh);
               if (rc != VPA_OK) {
                  snprintf(why, cap, "unit %u: show_existing returned %d at %s=%u",
                           (unsigned)unit, rc, fh.Err.Field != NULL ? fh.Err.Field : "?",
                           (unsigned)fh.Err.Value);
                  return -1;
               }
               rc = VpaFrameBuild(&seq, &fh, NULL, 0u, &refs, &dx);
               if (rc != VPA_OK) {
                  snprintf(why, cap, "unit %u: show_existing build returned %d at %s=%u",
                           (unsigned)unit, rc, dx.Err.Field != NULL ? dx.Err.Field : "?",
                           (unsigned)dx.Err.Value);
                  return -1;
               }
               if (p->frame_count >= VKV_MAX_FRAMES) {
                  snprintf(why, cap, "the segment has more than %u frames",
                           (unsigned)VKV_MAX_FRAMES);
                  return -1;
               }
               f = &p->frames[p->frame_count];
               memset(f, 0, sizeof(f[0]));
               f->submit = false;
               f->display = true;
               /* 所指帧带胶片颗粒时，显示的是它解码时写出的输出图像（含颗粒；向量头的
                * MD5 同一口径）。重建图像不含颗粒，内容由实现决定，不拿来比。 */
               f->apply_grain = src != NULL && src->apply_grain;
               f->slot = dx.Surface;
               f->pic.frame_type = src != NULL ? src->pic.frame_type
                                               : (StdVideoAV1FrameType)VPA_FRAME_TYPE_KEY;
               f->pic.OrderHint = (uint8_t)refs.RefOrderHint[fh.FrameToShowMapIdx];
               f->pic.flags.disable_frame_end_update_cdf =
                  src != NULL ? src->pic.flags.disable_frame_end_update_cdf : false;
               f->pic.flags.segmentation_enabled =
                  src != NULL ? src->pic.flags.segmentation_enabled : false;
               if (src != NULL) {
                  for (i = 0u; i < STD_VIDEO_AV1_TOTAL_REFS_PER_FRAME; i++)
                     f->order_hints[i] = src->order_hints[i];
                  f->sign_bias = src->sign_bias;
               }
               f->expected_md5 = (p->display_count < seg->DisplayCount)
                                    ? seg->Md5[p->display_count] : NULL;
               p->display_count++;
               if (src != NULL && refs.RefFrameType[fh.FrameToShowMapIdx] == VPA_FRAME_TYPE_KEY) {
                  /* 规范 7.20：所指帧是关键帧时刷新全部槽。 */
                  for (i = 0u; i < VPA_NUM_REF_FRAMES; i++)
                     p->slot_entry[i] = (int32_t)p->frame_count;
               }
               p->frame_count++;
            } else {
               rc = VpaFrameHeaderParseRest(obu.Payload, (size_t)obu.Size, &seq, &refs, &fh);
               if (rc != VPA_OK) {
                  snprintf(why, cap, "unit %u: frame header tail returned %d at %s=%u",
                           (unsigned)unit, rc, fh.Err.Field != NULL ? fh.Err.Field : "?",
                           (unsigned)fh.Err.Value);
                  return -1;
               }
               if (obu.Type == VPA_OBU_FRAME) {
                  VPA_TILE_GROUP tg;
                  size_t header_bytes = (fh.HeaderEndBits + 7u) / 8u;
                  VPA_DXVA dx;
                  VkvAV1Frame *f;
                  uint32_t j;

                  if (p->frame_count >= VKV_MAX_FRAMES) {
                     snprintf(why, cap, "the segment has more than %u frames",
                              (unsigned)VKV_MAX_FRAMES);
                     return -1;
                  }
                  rc = VpaTileGroupFromFrameObu(&obu, &fh, &tg);
                  if (rc != VPA_OK) {
                     snprintf(why, cap, "unit %u: tile group returned %d at %s=%u",
                              (unsigned)unit, rc, tg.Err.Field != NULL ? tg.Err.Field : "?",
                              (unsigned)tg.Err.Value);
                     return -1;
                  }
                  f = &p->frames[p->frame_count];
                  memset(f, 0, sizeof(f[0]));
                  f->submit = true;
                  f->display = fh.ShowFrame != 0u;
                  f->apply_grain = fh.FilmGrain.ApplyGrain != 0u;
                  f->slot = 0u; /* 在 VpaFrameBuild 之后改写 */
                  /* 码流缓冲从帧头 OBU 起（含 OBU 头）：frameHeaderOffset 相对缓冲起点为
                   * 0，tile 的偏移相对同一个起点。 */
                  {
                     size_t obu_start = (size_t)(obu.Payload - units[unit].Data) - obu.HeaderBytes;
                     size_t group_offset = obu.HeaderBytes + header_bytes;

                     f->stream = units[unit].Data;
                     f->stream_bytes = units[unit].Bytes;
                     f->frame_header_offset = (uint32_t)obu_start;
                     f->tile_count = tg.TileCount;
                     for (j = 0u; j < tg.TileCount && j < VPA_MAX_TILES; j++) {
                        f->tile_offsets[j] = (uint32_t)(obu_start + group_offset + tg.Tile[j].Offset);
                        f->tile_sizes[j] = (uint32_t)tg.Tile[j].Bytes;
                     }
                  }
                  vkv_av1_gather_refs(p, f, &fh, &refs);
                  rc = VpaFrameBuild(&seq, &fh, &tg,
                                     (size_t)((obu.Payload - units[unit].Data) + header_bytes),
                                     &refs, &dx);
                  if (rc != VPA_OK) {
                     snprintf(why, cap, "unit %u: frame build returned %d at %s=%u",
                              (unsigned)unit, rc, dx.Err.Field != NULL ? dx.Err.Field : "?",
                              (unsigned)dx.Err.Value);
                     return -1;
                  }
                  f->slot = dx.Surface;
                  f->expected_md5 = f->display
                     ? ((p->display_count < seg->DisplayCount) ? seg->Md5[p->display_count] : NULL)
                     : NULL;
                  vkv_av1_fill_frame(f, &fh);
                  vkv_av1_fill_cur(f, &fh);
                  for (j = 0u; j < VPA_NUM_REF_FRAMES; j++) {
                     if (fh.RefreshFrameFlags & (1u << j))
                        p->slot_entry[j] = (int32_t)p->frame_count;
                  }
                  if (f->display)
                     p->display_count++;
                  p->frame_count++;
               } else {
                  pending = true;
                  pending_offset =
                     (size_t)(obu.Payload - units[unit].Data) - obu.HeaderBytes;
                  pos = next;
                  continue;
               }
            }
         } else if (obu.Type == VPA_OBU_TILE_GROUP) {
            VPA_TILE_GROUP tg;
            VPA_DXVA dx;
            VkvAV1Frame *f;
            uint32_t j;

            if (!pending) {
               snprintf(why, cap, "unit %u: tile group without a frame header", (unsigned)unit);
               return -1;
            }
            if (p->frame_count >= VKV_MAX_FRAMES) {
               snprintf(why, cap, "the segment has more than %u frames",
                        (unsigned)VKV_MAX_FRAMES);
               return -1;
            }
            rc = VpaTileGroupFromObu(&obu, &fh, &tg);
            if (rc != VPA_OK) {
               snprintf(why, cap, "unit %u: tile group returned %d at %s=%u", (unsigned)unit,
                        rc, tg.Err.Field != NULL ? tg.Err.Field : "?", (unsigned)tg.Err.Value);
               return -1;
            }
            f = &p->frames[p->frame_count];
            memset(f, 0, sizeof(f[0]));
            f->submit = true;
            f->display = fh.ShowFrame != 0u;
            f->apply_grain = fh.FilmGrain.ApplyGrain != 0u;
            f->slot = 0u; /* 在 VpaFrameBuild 之后改写 */
            {
               size_t group_offset = (size_t)(obu.Payload - units[unit].Data) - pending_offset;

               f->stream = units[unit].Data;
               f->stream_bytes = units[unit].Bytes;
               f->frame_header_offset = (uint32_t)pending_offset;
               f->tile_count = tg.TileCount;
               for (j = 0u; j < tg.TileCount && j < VPA_MAX_TILES; j++) {
                  f->tile_offsets[j] = (uint32_t)(pending_offset + group_offset + tg.Tile[j].Offset);
                  f->tile_sizes[j] = (uint32_t)tg.Tile[j].Bytes;
               }
            }
            vkv_av1_gather_refs(p, f, &fh, &refs);
            rc = VpaFrameBuild(&seq, &fh, &tg, (size_t)(obu.Payload - units[unit].Data),
                               &refs, &dx);
            if (rc != VPA_OK) {
               snprintf(why, cap, "unit %u: frame build returned %d at %s=%u", (unsigned)unit,
                        rc, dx.Err.Field != NULL ? dx.Err.Field : "?", (unsigned)dx.Err.Value);
               return -1;
            }
            f->slot = dx.Surface;
            f->expected_md5 = f->display
               ? ((p->display_count < seg->DisplayCount) ? seg->Md5[p->display_count] : NULL)
               : NULL;
            vkv_av1_fill_frame(f, &fh);
            vkv_av1_fill_cur(f, &fh);
            for (j = 0u; j < VPA_NUM_REF_FRAMES; j++) {
               if (fh.RefreshFrameFlags & (1u << j))
                  p->slot_entry[j] = (int32_t)p->frame_count;
            }
            if (f->display)
               p->display_count++;
            p->frame_count++;
            pending = false;
         }
         pos = next;
      }
      if (pending) {
         snprintf(why, cap, "unit %u has a frame header without a tile group", (unsigned)unit);
         return -1;
      }
   }
   if (p->frame_count == 0u) {
      snprintf(why, cap, "the segment has no frame");
      return -1;
   }

   memset(&p->pcreate, 0, sizeof(p->pcreate));
   p->pcreate.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_SESSION_PARAMETERS_CREATE_INFO_KHR;
   p->pcreate.pStdSequenceHeader = &p->seq;
   memset(&p->av1_profile, 0, sizeof(p->av1_profile));
   p->av1_profile.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PROFILE_INFO_KHR;
   p->av1_profile.stdProfile = (StdVideoAV1Profile)seq.SeqProfile;
   p->av1_profile.filmGrainSupport = seg->FilmGrain != 0u ? VK_TRUE : VK_FALSE;
   memset(&p->profile, 0, sizeof(p->profile));
   p->profile.sType = VK_STRUCTURE_TYPE_VIDEO_PROFILE_INFO_KHR;
   p->profile.pNext = &p->av1_profile;
   p->profile.videoCodecOperation = VK_VIDEO_CODEC_OPERATION_DECODE_AV1_BIT_KHR;
   p->profile.chromaSubsampling = VK_VIDEO_CHROMA_SUBSAMPLING_420_BIT_KHR;
   p->profile.lumaBitDepth = p->bit_depth > 8u ? VK_VIDEO_COMPONENT_BIT_DEPTH_10_BIT_KHR
                                               : VK_VIDEO_COMPONENT_BIT_DEPTH_8_BIT_KHR;
   p->profile.chromaBitDepth = p->profile.lumaBitDepth;
   p->coded_width = seg->Width;
   p->coded_height = seg->Height;
   p->grain = seg->FilmGrain != 0u;
   return 0;
}

static int
vkv_av1_record(VkvDecRun *run, VkCommandBuffer cmd, uint32_t index)
{
   VkvAV1Plan *p = (VkvAV1Plan *)run->plan;
   VkvAV1Frame *f = &p->frames[index];
   VkVideoReferenceSlotInfoKHR refs[VKV_MAX_REFS];
   VkVideoPictureResourceInfoKHR ref_resources[VKV_MAX_REFS];
   VkVideoDecodeAV1DpbSlotInfoKHR ref_dpb[VKV_MAX_REFS];
   VkVideoDecodeAV1DpbSlotInfoKHR setup_dpb;
   VkVideoDecodeAV1PictureInfoKHR pic;
   VkVideoInlineQueryInfoKHR inline_query;
   VkVideoReferenceSlotInfoKHR setup;
   VkVideoPictureResourceInfoKHR dst;
   VkVideoPictureResourceInfoKHR setup_res;
   VkVideoDecodeInfoKHR info;
   uint32_t i;

   vkv_dec_slot_resource(run, f->slot, &dst, f->apply_grain);
   vkv_dec_slot_resource(run, f->slot, &setup_res, false);

   memset(&setup_dpb, 0, sizeof(setup_dpb));
   setup_dpb.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_DPB_SLOT_INFO_KHR;
   setup_dpb.pStdReferenceInfo = &f->cur;
   memset(&setup, 0, sizeof(setup));
   setup.sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
   setup.pNext = &setup_dpb;
   setup.slotIndex = (int32_t)f->slot;
   setup.pPictureResource = &setup_res;

   for (i = 0u; i < f->ref_count; i++) {
      vkv_dec_slot_resource(run, (uint32_t)f->ref_list[i], &ref_resources[i], false);
      memset(&ref_dpb[i], 0, sizeof(ref_dpb[i]));
      ref_dpb[i].sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_DPB_SLOT_INFO_KHR;
      ref_dpb[i].pStdReferenceInfo = &f->ref_info[i];
      memset(&refs[i], 0, sizeof(refs[i]));
      refs[i].sType = VK_STRUCTURE_TYPE_VIDEO_REFERENCE_SLOT_INFO_KHR;
      refs[i].pNext = &ref_dpb[i];
      refs[i].slotIndex = f->ref_list[i];
      refs[i].pPictureResource = &ref_resources[i];
   }

   memset(&inline_query, 0, sizeof(inline_query));
   inline_query.sType = VK_STRUCTURE_TYPE_VIDEO_INLINE_QUERY_INFO_KHR;
   inline_query.queryPool = run->query;
   inline_query.firstQuery = index;
   inline_query.queryCount = 1u;

   memset(&pic, 0, sizeof(pic));
   pic.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_PICTURE_INFO_KHR;
   pic.pStdPictureInfo = &f->pic;
   for (i = 0u; i < STD_VIDEO_AV1_REFS_PER_FRAME; i++)
      pic.referenceNameSlotIndices[i] = f->ref_slots[i];
   pic.frameHeaderOffset = f->frame_header_offset;
   pic.tileCount = f->tile_count;
   pic.pTileOffsets = f->tile_offsets;
   pic.pTileSizes = f->tile_sizes;
   pic.pNext = &inline_query;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_INFO_KHR;
   info.pNext = &pic;
   info.srcBuffer = run->stream[index].buffer;
   info.srcBufferOffset = 0u;
   info.srcBufferRange = run->stream_range[index];
   info.dstPictureResource = dst;
   info.pSetupReferenceSlot = &setup;
   info.referenceSlotCount = f->ref_count;
   info.pReferenceSlots = f->ref_count != 0u ? refs : NULL;
   pfn_vkCmdDecodeVideoKHR(cmd, &info);
   return 0;
}

static void
vkv_av1_segment(VkvEnv *e, const VDVA1_SEGMENT *seg, bool ten_bit_only, const char *group)
{
   VkvAV1Plan plan;
   VkvDecRun run;
   VkvVideoCaps caps;
   char why[256];
   char name[128];
   uint32_t frame_bytes[VKV_MAX_FRAMES];
   uint32_t i;
   uint32_t slots;
   VkResult res;

   snprintf(name, sizeof(name), "%s-%s", group, seg->Name);
   if (ten_bit_only && seg->BitDepth <= 8u) {
      vkv_test(name, VKV_SKIP, "the segment is 8-bit; -p010 runs the 10-bit segments");
      return;
   }
   if (vkv_av1_plan_build(&plan, seg, why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "parse: %s", why);
      return;
   }

   memset(&caps, 0, sizeof(caps));
   {
      VkVideoDecodeAV1CapabilitiesKHR av1cap;

      memset(&av1cap, 0, sizeof(av1cap));
      av1cap.sType = VK_STRUCTURE_TYPE_VIDEO_DECODE_AV1_CAPABILITIES_KHR;
      res = vkv_video_caps_query(e, &plan.profile,
                                 plan.bit_depth > 8u
                                    ? VK_FORMAT_G10X6_B10X6R10X6_2PLANE_420_UNORM_3PACK16
                                    : VK_FORMAT_G8_B8R8_2PLANE_420_UNORM,
                                 &av1cap, &caps, why, sizeof(why));
   }
   if (res != VK_SUCCESS) {
      vkv_test(name, VKV_SKIP, "caps: %s", why);
      return;
   }
   if (plan.coded_width < caps.caps.minCodedExtent.width ||
       plan.coded_height < caps.caps.minCodedExtent.height ||
       plan.coded_width > caps.caps.maxCodedExtent.width ||
       plan.coded_height > caps.caps.maxCodedExtent.height) {
      vkv_test(name, VKV_SKIP,
               "coded extent %ux%u is outside the device's %ux%u..%ux%u",
               (unsigned)plan.coded_width, (unsigned)plan.coded_height,
               (unsigned)caps.caps.minCodedExtent.width,
               (unsigned)caps.caps.minCodedExtent.height,
               (unsigned)caps.caps.maxCodedExtent.width,
               (unsigned)caps.caps.maxCodedExtent.height);
      return;
   }
   /* AV1 最多同时用到 8 个参考槽加当前帧，共 9 个槽（VpaAllocSurface 的表面池是 10，
    * 但按最小号分配时最大号是 8）。槽数不超过设备报出的 maxDpbSlots。 */
   slots = caps.caps.maxDpbSlots < 10u ? caps.caps.maxDpbSlots : 10u;
   if (slots < 9u) {
      vkv_test(name, VKV_SKIP, "the device reports %u DPB slot(s), AV1 needs 9",
               (unsigned)slots);
      return;
   }
   for (i = 0u; i < plan.frame_count; i++)
      frame_bytes[i] = plan.frames[i].stream_bytes;
   if (vkv_dec_create(&run, e, &plan.profile, &caps, plan.bit_depth,
                      slots, plan.frame_count, plan.coded_width, plan.coded_height,
                      frame_bytes, plan.grain, &plan.pcreate, vkv_av1_record, &plan,
                      why, sizeof(why)) != 0) {
      vkv_test(name, VKV_FAIL, "create: %s", why);
      return;
   }
   for (i = 0u; i < plan.frame_count; i++) {
      if (vkv_dec_bind_stream(&run, i, plan.frames[i].stream, plan.frames[i].stream_bytes,
                              why, sizeof(why)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", why);
         vkv_dec_destroy(&run);
         return;
      }
   }

   /* 帧数不超过表面池时在一个编码范围里连解（参考槽在同一范围里建立并沿用）；超过时
    * 一帧一次提交，读回放在下一帧覆盖表面之前。 */
   if (plan.frame_count <= run.slot_count) {
      uint32_t submits[VKV_MAX_FRAMES];
      uint32_t count = 0u;

      for (i = 0u; i < plan.frame_count; i++) {
         if (plan.frames[i].submit)
            submits[count++] = i;
      }
      if (vkv_dec_decode_batch(&run, submits, count, why, sizeof(why)) != 0) {
         vkv_test(name, VKV_FAIL, "%s", why);
         vkv_dec_destroy(&run);
         return;
      }
   }

   for (i = 0u; i < plan.frame_count; i++) {
      VkvAV1Frame *f = &plan.frames[i];
      VkQueryResultStatusKHR status = 0;
      char reason[256];

      reason[0] = '\0';
      if (f->submit) {
         if (plan.frame_count > run.slot_count) {
            if (vkv_dec_decode_frame(&run, i, true, reason, sizeof(reason)) != 0) {
               vkv_test(name, VKV_FAIL, "frame %u: %s", (unsigned)i, reason);
               vkv_dec_destroy(&run);
               return;
            }
         }
         if (vkv_dec_read_status(&run, i, &status) != VK_SUCCESS) {
            vkv_test(name, VKV_FAIL, "frame %u: the query result status is not readable",
                     (unsigned)i);
            vkv_dec_destroy(&run);
            return;
         }
         if (status != VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
            if (e->foreign) {
               vkv_test(name, VKV_SKIP,
                        "frame %u: the external driver reported status 0x%x",
                        (unsigned)i, (unsigned)status);
               vkv_dec_destroy(&run);
               return;
            }
            vkv_test(name, VKV_FAIL, "frame %u: query status 0x%x", (unsigned)i,
                     (unsigned)status);
            vkv_dec_destroy(&run);
            return;
         }
      }
      if (!f->display)
         continue;
      {
         /* 带胶片颗粒的帧读输出图像；它读回过一次之后归属已在图形族（show_existing
          * 再显示同一帧时）。 */
         bool already = f->apply_grain ? run.out_gfx[f->slot] : run.slot_gfx[f->slot];
         VkImage image = f->apply_grain ? run.out[f->slot].image : run.slot[f->slot].image;
         VkImageLayout layout = !f->apply_grain ? run.slot_layout[f->slot]
                                : already ? VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL
                                          : VK_IMAGE_LAYOUT_VIDEO_DECODE_DST_KHR;

         if (vkv_dec_copy_frame(&run, i, image, layout, already, reason, sizeof(reason)) != 0) {
            vkv_test(name, VKV_FAIL, "%s", reason);
            vkv_dec_destroy(&run);
            return;
         }
      }
      {
         char hex[33];

         vkv_image_md5(&run, (const uint8_t *)run.readback[i].map,
                       plan.coded_width, plan.coded_height, hex);
         if (f->expected_md5 == NULL) {
            vkv_test(name, VKV_FAIL, "frame %u: the vector has no digest", (unsigned)i);
            vkv_dec_destroy(&run);
            return;
         }
         if (strcmp(hex, f->expected_md5) != 0) {
            if (e->foreign) {
               vkv_test(name, VKV_SKIP,
                        "frame %u: the external driver's 10-bit output does not match "
                        "the vector (md5 %s, expected %s)", (unsigned)i, hex,
                        f->expected_md5);
               vkv_dec_destroy(&run);
               return;
            }
            vkv_test(name, VKV_FAIL, "frame %u: md5 %s, expected %s", (unsigned)i, hex,
                     f->expected_md5);
            vkv_dec_destroy(&run);
            return;
         }
      }
   }
   vkv_test(name, VKV_PASS, "frames=%u display=%u depth=%u digests match",
            (unsigned)plan.frame_count, (unsigned)plan.display_count,
            (unsigned)plan.bit_depth);
   vkv_dec_destroy(&run);
}

static void
vkv_test_av1(VkvEnv *e, bool ten_bit_only)
{
   uint32_t i;
   bool ran = false;

   if (!e->device_created || !e->has_video_family || e->video_family == VKV_NO_FAMILY ||
       pfn_vkCmdDecodeVideoKHR == NULL) {
      vkv_test(ten_bit_only ? "p010-av1" : "av1", VKV_SKIP,
               "this device reports no Vulkan video decode queue family");
      return;
   }
   for (i = 0u; i < VDVA1_SEGMENT_COUNT; i++) {
      if (ten_bit_only && k_vdva1_segments[i].BitDepth <= 8u)
         continue;
      ran = true;
      vkv_av1_segment(e, &k_vdva1_segments[i], ten_bit_only,
                      ten_bit_only ? "p010" : "av1");
   }
   if (!ran)
      vkv_test(ten_bit_only ? "p010-av1" : "av1", VKV_SKIP,
               "the AV1 vectors have no 10-bit segment");
}

/* ------------------------------------------------------------------ */
/* 13. -bad 与 -multi                                                  */
/* ------------------------------------------------------------------ */

static int vkv_h264_submit_frame(VkvRun *run, uint32_t index, bool first, char *why,
                                 size_t cap);
static int vkv_h264_reset_query(VkvRun *run, char *why, size_t cap);

/* 一次坏的 H.264 提交：用给定的计划与选项解第一帧，回查询状态。stream_limit 与
 * slice_oob 二者最多取一个；两者都不给时是正常码流的对照。slot_oob 把第一个片的偏移
 * 改到码流范围之外（pSliceOffsets 越界）。 */
static int
vkv_bad_h264_status(VkvEnv *e, VkvPlan *plan, VkvH264Caps *caps, uint32_t stream_limit,
                    bool slice_oob, VkQueryResultStatusKHR *status, char *why, size_t cap)
{
   VkvRunOpts opts;
   VkvRun run;
   char reason[256];

   memset(&opts, 0, sizeof(opts));
   opts.inline_params = false;
   opts.layered = true;
   opts.one_cb_per_frame = true;
   opts.readback = false;
   opts.frame_limit = 1u;
   opts.stream_limit = stream_limit;
   reason[0] = '\0';
   if (vkv_run_create(&run, e, caps, plan, &opts, reason, sizeof(reason)) != 0) {
      snprintf(why, cap, "create: %s", reason);
      return -1;
   }
   if (slice_oob)
      plan->frames[0].slice_offsets[0] = (uint32_t)run.stream_range[0] + 64u;
   if (vkv_run_decode(&run, reason, sizeof(reason)) != 0) {
      snprintf(why, cap, "decode: %s", reason);
      vkv_run_destroy(&run);
      return -1;
   }
   if (vkv_run_read_status(&run, status) != VK_SUCCESS) {
      snprintf(why, cap, "the query result status is not readable");
      vkv_run_destroy(&run);
      return -1;
   }
   vkv_run_destroy(&run);
   return 0;
}

/* 读一帧的查询状态但不带 WAIT：外部设备可能不执行它拒绝的帧，WAIT 会一直等下去。
 * 只读这一帧自己的查询：没有 PARTIAL 时，范围里有一个没用过的查询整次调用就回
 * VK_NOT_READY（Vulkan 规范 vkGetQueryPoolResults），与这一帧是否完成无关。 */
static VkResult
vkv_h264_read_status_nowait(VkvRun *run, uint32_t index, VkQueryResultStatusKHR *status)
{
   return pfn_vkGetQueryPoolResults(run->env->device, run->query, index, 1u, 4u, status, 4u,
                                    VK_QUERY_RESULT_WITH_STATUS_BIT_KHR);
}

/* 设备仍在：一条空提交与栅栏。 */
static int
vkv_bad_device_alive(VkvEnv *e)
{
   VkSubmitInfo info;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &info, fence);
   if (res == VK_SUCCESS)
      res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   return res == VK_SUCCESS ? 0 : -1;
}

static void
vkv_test_bad(VkvEnv *e)
{
   VkvPlan plans[2];
   VkvH264Caps caps[2];
   char why[256];
   uint32_t built = 0u;
   uint32_t i;
   int alive;

   if (!e->device_created || !e->has_video_h264 || !e->dev_maint1) {
      vkv_test("bad", VKV_SKIP,
               "no H.264 video decode queue or maintenance1 on this device");
      return;
   }
   for (i = 0u; i < 2u; i++) {
      memset(&plans[i], 0, sizeof(plans[i]));
      why[0] = '\0';
      if (vkv_plan_build(&plans[i], &k_vdv_segments[i], why, sizeof(why)) != 0) {
         vkv_info("bad: segment %s: %s", k_vdv_segments[i].Name, why);
         continue;
      }
      if (vkv_h264_caps_query(e, plans[i].profile, &caps[i], why, sizeof(why)) != VK_SUCCESS) {
         vkv_info("bad: segment %s: %s", k_vdv_segments[i].Name, why);
         continue;
      }
      built++;
   }
   if (built == 0u) {
      vkv_test("bad", VKV_SKIP, "none of the H.264 vectors could be prepared");
      return;
   }

   /* 对照：完整的第一帧应回 COMPLETE（与向量所列相符）。 */
   {
      VkQueryResultStatusKHR status = 0;

      why[0] = '\0';
      if (vkv_bad_h264_status(e, &plans[0], &caps[0], 0u, false, &status, why,
                              sizeof(why)) != 0)
         vkv_test("bad-control", VKV_FAIL, "%s", why);
      else if (status != VK_QUERY_RESULT_STATUS_COMPLETE_KHR)
         vkv_test("bad-control", VKV_FAIL, "a valid frame reports status 0x%x",
                  (unsigned)status);
      else
         vkv_test("bad-control", VKV_PASS, "a valid frame reports COMPLETE");
   }

   /* 截断的码流：码流范围只给一半。只用单片的帧，保证这条只测截断、不混入片偏移
    * 越界（多片帧的后续片偏移会落在截短的范围之外）。码流不合规时规范只说解码
    * "可以"不成功完成（Vulkan 规范 decode-unsuccessful 一节的 may），因此 ERROR 与
    * COMPLETE 都算通过，读到的状态写在说明里；这一项核对的是提交不崩、查询读得
    * 出状态。VDPU381 把截去后一半的单片帧解完而不报错（开发板实测，D3D12 的同类
    * 坏帧读数 Status=0），本驱动如实报 COMPLETE。 */
   {
      VkQueryResultStatusKHR status = 0;
      uint32_t half = plans[0].frames[0].packed_bytes > 64u
                         ? plans[0].frames[0].packed_bytes / 2u : 1u;

      if (plans[0].frames[0].slice_count != 1u) {
         vkv_test("bad-truncated", VKV_SKIP,
                  "the first vector frame has %u slices; this case needs a single-slice "
                  "frame so that only truncation is tested",
                  (unsigned)plans[0].frames[0].slice_count);
      } else {
         why[0] = '\0';
         if (vkv_bad_h264_status(e, &plans[0], &caps[0], half, false, &status, why,
                                 sizeof(why)) != 0)
            vkv_test("bad-truncated", VKV_FAIL, "%s", why);
         else if (status == VK_QUERY_RESULT_STATUS_ERROR_KHR)
            vkv_test("bad-truncated", VKV_PASS,
                     "a truncated single-slice frame reports ERROR");
         else if (e->foreign && status != VK_QUERY_RESULT_STATUS_COMPLETE_KHR)
            vkv_test("bad-truncated", VKV_PASS,
                     "a truncated single-slice frame reports the foreign status 0x%x",
                     (unsigned)status);
         else if (status == VK_QUERY_RESULT_STATUS_COMPLETE_KHR)
            vkv_test("bad-truncated", VKV_PASS,
                     "a truncated single-slice frame reports COMPLETE (the decoder "
                     "finished it without an error; either status is allowed)");
         else
            vkv_test("bad-truncated", VKV_FAIL,
                     "a truncated single-slice frame reports status 0x%x",
                     (unsigned)status);
      }
   }

   /* 片偏移越界：第一片的偏移写在码流范围之外。 */
   {
      VkQueryResultStatusKHR status = 0;

      why[0] = '\0';
      if (vkv_bad_h264_status(e, &plans[0], &caps[0], 0u, true, &status, why,
                              sizeof(why)) != 0)
         vkv_test("bad-slice-offset", VKV_FAIL, "%s", why);
      else if (status == VK_QUERY_RESULT_STATUS_ERROR_KHR)
         vkv_test("bad-slice-offset", VKV_PASS,
                  "a slice offset beyond the buffer range reports ERROR");
      else if (status == VK_QUERY_RESULT_STATUS_COMPLETE_KHR)
         vkv_test("bad-slice-offset", VKV_FAIL,
                  "a slice offset beyond the buffer range still reports COMPLETE");
      else
         vkv_test("bad-slice-offset", VKV_FAIL,
                  "a slice offset beyond the buffer range reports status 0x%x",
                  (unsigned)status);
   }

   /* 缺参考：给参考槽绑定一张全新、从未解码过的图像，帧正常引用这个槽。本驱动把
    * 表里没有的参考换成错误/灰色参考后继续解码，查询应回 COMPLETE；其它实现按它自己
    * 的规范行为，非 COMPLETE 时按外部设备记 SKIP 并写原因。 */
   if (built >= 2u && plans[1].frame_count >= 2u &&
       plans[1].frames[0].pic.flags.is_reference) {
      VkvRunOpts opts;
      VkvRun run;
      VkQueryResultStatusKHR statuses[VKV_MAX_FRAMES];
      VkQueryResultStatusKHR status;

      memset(&opts, 0, sizeof(opts));
      opts.inline_params = false;
      opts.layered = true;
      opts.one_cb_per_frame = true;
      opts.readback = false;
      opts.frame_limit = 2u;
      memset(&run, 0, sizeof(run));
      why[0] = '\0';
      if (vkv_run_create(&run, e, &caps[1], &plans[1], &opts, why, sizeof(why)) != 0) {
         vkv_test("bad-missing-ref", VKV_FAIL, "create: %s", why);
      } else if (vkv_h264_reset_query(&run, why, sizeof(why)) != 0) {
         vkv_test("bad-missing-ref", VKV_FAIL, "%s", why);
         vkv_run_destroy(&run);
      } else if (vkv_h264_submit_frame(&run, 1u, true, why, sizeof(why)) != 0) {
         vkv_test("bad-missing-ref", VKV_FAIL, "%s", why);
         vkv_run_destroy(&run);
      } else {
         memset(statuses, 0, sizeof(statuses));
         {
            /* 本次只提交了第 1 帧，第 0 帧的查询没有用过。 */
            VkResult sres = vkv_h264_read_status_nowait(&run, 1u, &statuses[1]);

            if (sres == VK_NOT_READY) {
               if (e->foreign)
                  vkv_test("bad-missing-ref", VKV_SKIP,
                           "the external driver did not run the frame that references "
                           "the never-decoded image (query not ready)");
               else
                  vkv_test("bad-missing-ref", VKV_FAIL,
                           "the frame that references the never-decoded image did not "
                           "complete (query not ready)");
               sres = VK_ERROR_UNKNOWN;
            } else if (sres != VK_SUCCESS) {
               vkv_test("bad-missing-ref", VKV_FAIL,
                        "vkGetQueryPoolResults returned %d", (int)sres);
               sres = VK_ERROR_UNKNOWN;
            }
            if (sres == VK_SUCCESS)
            {
               status = statuses[1];
               if (status == VK_QUERY_RESULT_STATUS_COMPLETE_KHR)
                  vkv_test("bad-missing-ref", VKV_PASS,
                           "a frame referencing a never-decoded image completes with "
                           "the grey reference (COMPLETE)");
               else if (e->foreign)
                  vkv_test("bad-missing-ref", VKV_SKIP,
                           "the external driver reported status 0x%x for a frame "
                           "referencing a never-decoded image (expected COMPLETE)",
                           (unsigned)status);
               else
                  vkv_test("bad-missing-ref", VKV_FAIL,
                           "a frame referencing a never-decoded image reports status "
                           "0x%x, expected COMPLETE", (unsigned)status);
            }
         }
      }
      vkv_run_destroy(&run);
   } else {
      vkv_test("bad-missing-ref", VKV_SKIP,
               "the second H.264 segment could not be prepared or its first frame is "
               "not a reference");
   }

   alive = vkv_bad_device_alive(e);
   vkv_test("bad-device-alive", alive == 0 ? VKV_PASS : VKV_FAIL,
            alive == 0 ? "the device still accepts a submission" : "a submission failed");

   for (i = 0u; i < 2u; i++)
      vkv_plan_free(&plans[i]);
}

/* 录一帧 H.264 并提交（-multi 用；与 vkv_run_decode 的一帧一个命令缓冲同一写法）。 */
static int
vkv_h264_submit_frame(VkvRun *run, uint32_t index, bool first, char *why, size_t cap)
{
   VkvEnv *e = run->env;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   vkv_record_scope_begin(run, cmd, index);
   if (first)
      vkv_record_scope_reset(cmd);
   vkv_record_decode_cmd(run, cmd, index);
   vkv_record_scope_end(cmd);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "frame %u: the submission returned %d", (unsigned)index, (int)res);
      return -1;
   }
   return 0;
}

/* 查询池复位（每个会话建好之后、第一次使用之前一次）。 */
static int
vkv_h264_reset_query(VkvRun *run, char *why, size_t cap)
{
   VkvEnv *e = run->env;
   VkCommandBufferAllocateInfo cinfo;
   VkCommandBufferBeginInfo begin;
   VkCommandBuffer cmd;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;

   memset(&cinfo, 0, sizeof(cinfo));
   cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cinfo.commandPool = run->video_pool;
   cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cinfo.commandBufferCount = 1u;
   res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "vkAllocateCommandBuffers(reset) returned %d", (int)res);
      return -1;
   }
   memset(&begin, 0, sizeof(begin));
   begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   pfn_vkBeginCommandBuffer(cmd, &begin);
   pfn_vkCmdResetQueryPool(cmd, run->query, 0u, run->frame_count);
   pfn_vkEndCommandBuffer(cmd);
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   pfn_vkFreeCommandBuffers(e->device, run->video_pool, 1u, &cmd);
   if (res != VK_SUCCESS) {
      snprintf(why, cap, "the query pool reset submission returned %d", (int)res);
      return -1;
   }
   return 0;
}

/* 两个会话交替提交：A 的第 i 帧、B 的第 i 帧依次交到同一条视频队列。 */
static void
vkv_test_multi(VkvEnv *e)
{
   VkvPlan plans[2];
   VkvH264Caps caps[2];
   VkvRun runs[2];
   VkvRunOpts opts;
   char why[256];
   uint32_t built = 0u;
   uint32_t i;
   uint32_t rounds;
   VkQueryResultStatusKHR statuses[VKV_MAX_FRAMES];
   int rc = 0;

   if (!e->device_created || !e->has_video_h264 || !e->dev_maint1 || !e->dev_maint2) {
      vkv_test("multi", VKV_SKIP,
               "no H.264 video decode queue or maintenance1/2 on this device");
      return;
   }
   memset(&opts, 0, sizeof(opts));
   opts.inline_params = false;
   opts.layered = true;
   opts.one_cb_per_frame = true;
   opts.readback = true;
   opts.frame_limit = 0u;
   opts.stream_limit = 0u;

   for (i = 0u; i < 2u; i++) {
      memset(&plans[i], 0, sizeof(plans[i]));
      memset(&runs[i], 0, sizeof(runs[i]));
      why[0] = '\0';
      if (vkv_plan_build(&plans[i], &k_vdv_segments[i], why, sizeof(why)) != 0 ||
          vkv_h264_caps_query(e, plans[i].profile, &caps[i], why, sizeof(why)) != VK_SUCCESS) {
         vkv_info("multi: segment %s: %s", k_vdv_segments[i].Name, why);
         continue;
      }
      built++;
   }
   if (built != 2u) {
      vkv_test("multi", VKV_SKIP, "the two H.264 segments could not be prepared");
      goto done;
   }
   for (i = 0u; i < 2u; i++) {
      why[0] = '\0';
      if (vkv_run_create(&runs[i], e, &caps[i], &plans[i], &opts, why, sizeof(why)) != 0) {
         vkv_test("multi", VKV_FAIL, "session %u create: %s", (unsigned)i, why);
         goto done;
      }
      if (vkv_h264_reset_query(&runs[i], why, sizeof(why)) != 0) {
         vkv_test("multi", VKV_FAIL, "session %u: %s", (unsigned)i, why);
         goto done;
      }
   }
   rounds = plans[0].frame_count > plans[1].frame_count
               ? plans[0].frame_count : plans[1].frame_count;
   for (i = 0u; i < rounds; i++) {
      uint32_t s;

      for (s = 0u; s < 2u; s++) {
         if (i >= runs[s].frame_count)
            continue;
         why[0] = '\0';
         if (vkv_h264_submit_frame(&runs[s], i, i == 0u, why, sizeof(why)) != 0) {
            vkv_test("multi", VKV_FAIL, "session %u frame %u: %s", (unsigned)s,
                     (unsigned)i, why);
            rc = 1;
         }
         if (rc != 0)
            goto done;
      }
   }
   for (i = 0u; i < 2u; i++) {
      uint32_t f;

      memset(statuses, 0, sizeof(statuses));
      if (vkv_run_read_status(&runs[i], statuses) != VK_SUCCESS) {
         vkv_test("multi", VKV_FAIL, "session %u: the query result status is not readable",
                  (unsigned)i);
         goto done;
      }
      for (f = 0u; f < runs[i].frame_count; f++) {
         if (statuses[f] != VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
            vkv_test("multi", VKV_FAIL, "session %u frame %u: query status 0x%x",
                     (unsigned)i, (unsigned)f, (unsigned)statuses[f]);
            goto done;
         }
      }
      why[0] = '\0';
      if (vkv_run_readback(&runs[i], why, sizeof(why)) != 0) {
         vkv_test("multi", VKV_FAIL, "session %u: %s", (unsigned)i, why);
         goto done;
      }
   }
   vkv_test("multi", VKV_PASS, "two sessions interleaved, %u+%u frames digests match",
            (unsigned)runs[0].frame_count, (unsigned)runs[1].frame_count);
done:
   for (i = 0u; i < 2u; i++) {
      if (runs[i].env != NULL)
         vkv_run_destroy(&runs[i]);
      if (plans[i].frame_count != 0u)
         vkv_plan_free(&plans[i]);
   }
}

/* ------------------------------------------------------------------ */
/* 14. -sync                                                           */
/* ------------------------------------------------------------------ */

/* 时间线先等后信：等的一笔先提交到图形队列，信的一笔随后交到视频队列。 */
static void
vkv_sync_timeline(VkvEnv *e)
{
   VkSemaphoreTypeCreateInfo tinfo;
   VkSemaphoreCreateInfo sinfo;
   VkSemaphore sem = VK_NULL_HANDLE;
   VkFence fences[2];
   VkSubmitInfo waits;
   VkSubmitInfo signals;
   VkTimelineSemaphoreSubmitInfo wt;
   VkTimelineSemaphoreSubmitInfo st;
   VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkResult res;
   uint32_t round;
   int rc = 0;
   char why[256];

   why[0] = '\0';

   if (!e->timeline_enabled || !e->has_video_family) {
      vkv_test("sync-timeline", VKV_SKIP,
               "timeline=%d videoQueue=%d: a wait-before-signal pair needs two queues",
               (int)e->timeline_enabled, (int)e->has_video_family);
      return;
   }
   memset(&tinfo, 0, sizeof(tinfo));
   tinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO;
   tinfo.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
   tinfo.initialValue = 0u;
   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   sinfo.pNext = &tinfo;
   res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &sem);
   if (res != VK_SUCCESS) {
      vkv_test("sync-timeline", VKV_FAIL, "vkCreateSemaphore returned %d", (int)res);
      return;
   }
   for (round = 0u; round < 2u; round++) {
      res = vkv_new_fence(e, &fences[round]);
      if (res != VK_SUCCESS) {
         vkv_test("sync-timeline", VKV_FAIL, "vkCreateFence returned %d", (int)res);
         pfn_vkDestroySemaphore(e->device, sem, NULL);
         return;
      }
   }

   for (round = 0u; round < VKV_SYNC_ROUNDS; round++) {
      uint64_t value = (uint64_t)round + 1u;

      /* 先提交等：图形队列上一条只等不等值的空提交。 */
      memset(&wt, 0, sizeof(wt));
      wt.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
      wt.waitSemaphoreValueCount = 1u;
      wt.pWaitSemaphoreValues = &value;
      memset(&waits, 0, sizeof(waits));
      waits.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      waits.pNext = &wt;
      waits.waitSemaphoreCount = 1u;
      waits.pWaitSemaphores = &sem;
      /* pWaitDstStageMask 是 VkPipelineStageFlags 数组，值取 ALL_COMMANDS。 */
      waits.pWaitDstStageMask = &wait_stage;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &waits, fences[0]);
      if (res != VK_SUCCESS) {
         rc = 1;
         break;
      }

      /* 后提交信：视频队列上一条只信号的空提交。 */
      memset(&st, 0, sizeof(st));
      st.sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO;
      st.signalSemaphoreValueCount = 1u;
      st.pSignalSemaphoreValues = &value;
      memset(&signals, 0, sizeof(signals));
      signals.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      signals.pNext = &st;
      signals.signalSemaphoreCount = 1u;
      signals.pSignalSemaphores = &sem;
      res = pfn_vkQueueSubmit(e->video_queue, 1u, &signals, fences[1]);
      if (res != VK_SUCCESS) {
         rc = 1;
         break;
      }

      res = pfn_vkWaitForFences(e->device, 2u, fences, VK_TRUE, 10000000000ull);
      pfn_vkResetFences(e->device, 2u, fences);
      if (res != VK_SUCCESS) {
         snprintf(why, sizeof(why), "round %u: wait returned %d (wait-before-signal did "
                  "not complete)", (unsigned)round, (int)res);
         rc = 1;
         break;
      }
   }
   if (rc == 0)
      vkv_test("sync-timeline", VKV_PASS, "wait-before-signal over %u rounds",
               (unsigned)VKV_SYNC_ROUNDS);
   else
      vkv_test("sync-timeline", VKV_FAIL, "%s", why);

   for (round = 0u; round < 2u; round++)
      pfn_vkDestroyFence(e->device, fences[round], NULL);
   pfn_vkDestroySemaphore(e->device, sem, NULL);
}

/* 二值信号量在两条队列之间各转 100 轮：图形信 → 视频等，视频信 → 图形等。 */
static void
vkv_sync_binary(VkvEnv *e)
{
   VkSemaphoreCreateInfo sinfo;
   VkSemaphore sem_a = VK_NULL_HANDLE;
   VkSemaphore sem_b = VK_NULL_HANDLE;
   VkFence fences[2];
   VkSubmitInfo wait_info;
   VkSubmitInfo signal_info;
   VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkResult res;
   uint32_t round;
   int rc = 0;
   char why[256];

   if (!e->has_video_family) {
      vkv_test("sync-binary", VKV_SKIP, "this device has no video decode queue");
      return;
   }
   memset(&sinfo, 0, sizeof(sinfo));
   sinfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
   res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &sem_a);
   if (res == VK_SUCCESS)
      res = pfn_vkCreateSemaphore(e->device, &sinfo, NULL, &sem_b);
   if (res != VK_SUCCESS) {
      vkv_test("sync-binary", VKV_FAIL, "vkCreateSemaphore returned %d", (int)res);
      return;
   }
   for (round = 0u; round < 2u; round++) {
      res = vkv_new_fence(e, &fences[round]);
      if (res != VK_SUCCESS) {
         vkv_test("sync-binary", VKV_FAIL, "vkCreateFence returned %d", (int)res);
         return;
      }
   }

   for (round = 0u; round < VKV_SYNC_ROUNDS; round++) {
      /* 图形信号 sem_a，视频等 sem_a。 */
      memset(&signal_info, 0, sizeof(signal_info));
      signal_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      signal_info.signalSemaphoreCount = 1u;
      signal_info.pSignalSemaphores = &sem_a;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &signal_info, fences[0]);
      if (res != VK_SUCCESS) { rc = 1; break; }

      memset(&wait_info, 0, sizeof(wait_info));
      wait_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      wait_info.waitSemaphoreCount = 1u;
      wait_info.pWaitSemaphores = &sem_a;
      wait_info.pWaitDstStageMask = &stage;
      res = pfn_vkQueueSubmit(e->video_queue, 1u, &wait_info, fences[1]);
      if (res != VK_SUCCESS) { rc = 1; break; }

      res = pfn_vkWaitForFences(e->device, 2u, fences, VK_TRUE, 10000000000ull);
      pfn_vkResetFences(e->device, 2u, fences);
      if (res != VK_SUCCESS) {
         snprintf(why, sizeof(why), "round %u (3D to video): wait returned %d",
                  (unsigned)round, (int)res);
         rc = 1;
         break;
      }

      /* 视频信号 sem_b，图形等 sem_b。 */
      memset(&signal_info, 0, sizeof(signal_info));
      signal_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      signal_info.signalSemaphoreCount = 1u;
      signal_info.pSignalSemaphores = &sem_b;
      res = pfn_vkQueueSubmit(e->video_queue, 1u, &signal_info, fences[0]);
      if (res != VK_SUCCESS) { rc = 1; break; }

      memset(&wait_info, 0, sizeof(wait_info));
      wait_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      wait_info.waitSemaphoreCount = 1u;
      wait_info.pWaitSemaphores = &sem_b;
      wait_info.pWaitDstStageMask = &stage;
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &wait_info, fences[1]);
      if (res != VK_SUCCESS) { rc = 1; break; }

      res = pfn_vkWaitForFences(e->device, 2u, fences, VK_TRUE, 10000000000ull);
      pfn_vkResetFences(e->device, 2u, fences);
      if (res != VK_SUCCESS) {
         snprintf(why, sizeof(why), "round %u (video to 3D): wait returned %d",
                  (unsigned)round, (int)res);
         rc = 1;
         break;
      }
   }
   if (rc == 0)
      vkv_test("sync-binary", VKV_PASS, "binary semaphores over %u rounds",
               (unsigned)VKV_SYNC_ROUNDS);
   else
      vkv_test("sync-binary", VKV_FAIL, "%s", why);

   for (round = 0u; round < 2u; round++)
      pfn_vkDestroyFence(e->device, fences[round], NULL);
   pfn_vkDestroySemaphore(e->device, sem_a, NULL);
   pfn_vkDestroySemaphore(e->device, sem_b, NULL);
}

/* 空提交、vkQueueWaitIdle、vkDeviceWaitIdle。 */
static void
vkv_sync_idle(VkvEnv *e)
{
   VkSubmitInfo info;
   VkFence fence = VK_NULL_HANDLE;
   VkResult res;

   memset(&info, 0, sizeof(info));
   info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   res = vkv_new_fence(e, &fence);
   if (res == VK_SUCCESS)
      res = pfn_vkQueueSubmit(e->gfx_queue, 1u, &info, fence);
   if (res == VK_SUCCESS)
      res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 10000000000ull);
   if (fence != VK_NULL_HANDLE)
      pfn_vkDestroyFence(e->device, fence, NULL);
   if (res == VK_SUCCESS && e->has_video_family) {
      memset(&info, 0, sizeof(info));
      info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
      fence = VK_NULL_HANDLE;
      res = vkv_new_fence(e, &fence);
      if (res == VK_SUCCESS)
         res = pfn_vkQueueSubmit(e->video_queue, 1u, &info, fence);
      if (res == VK_SUCCESS)
         res = pfn_vkWaitForFences(e->device, 1u, &fence, VK_TRUE, 10000000000ull);
      if (fence != VK_NULL_HANDLE)
         pfn_vkDestroyFence(e->device, fence, NULL);
   }
   if (res != VK_SUCCESS) {
      vkv_test("sync-empty", VKV_FAIL, "an empty submission returned %d", (int)res);
      return;
   }
   res = pfn_vkQueueWaitIdle(e->gfx_queue);
   if (res == VK_SUCCESS && e->has_video_family)
      res = pfn_vkQueueWaitIdle(e->video_queue);
   if (res != VK_SUCCESS) {
      vkv_test("sync-waitidle", VKV_FAIL, "vkQueueWaitIdle returned %d", (int)res);
      return;
   }
   res = pfn_vkDeviceWaitIdle(e->device);
   if (res != VK_SUCCESS) {
      vkv_test("sync-waitidle", VKV_FAIL, "vkDeviceWaitIdle returned %d", (int)res);
      return;
   }
   vkv_test("sync-empty", VKV_PASS, "empty submissions on the graphics%s queue",
            e->has_video_family ? " and video" : "");
   vkv_test("sync-waitidle", VKV_PASS, "vkQueueWaitIdle and vkDeviceWaitIdle");
}

/* 主机事件与视频队列上的 SetEvent/ResetEvent。 */
static void
vkv_sync_event(VkvEnv *e)
{
   VkEventCreateInfo einfo;
   VkEvent event = VK_NULL_HANDLE;
   VkResult res;

   memset(&einfo, 0, sizeof(einfo));
   einfo.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO;
   res = pfn_vkCreateEvent(e->device, &einfo, NULL, &event);
   if (res != VK_SUCCESS) {
      vkv_test("sync-events", VKV_FAIL, "vkCreateEvent returned %d", (int)res);
      return;
   }
   res = pfn_vkSetEvent(e->device, event);
   if (res == VK_SUCCESS && pfn_vkGetEventStatus(e->device, event) != VK_EVENT_SET)
      res = VK_ERROR_UNKNOWN;
   if (res == VK_SUCCESS)
      res = pfn_vkResetEvent(e->device, event);
   if (res == VK_SUCCESS && pfn_vkGetEventStatus(e->device, event) != VK_EVENT_RESET)
      res = VK_ERROR_UNKNOWN;

   if (res == VK_SUCCESS && e->has_video_family) {
      VkCommandPoolCreateInfo pinfo;
      VkCommandBufferAllocateInfo cinfo;
      VkCommandBufferBeginInfo begin;
      VkCommandBuffer cmd;
      VkCommandPool pool = VK_NULL_HANDLE;
      VkFence fence = VK_NULL_HANDLE;

      memset(&pinfo, 0, sizeof(pinfo));
      pinfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
      pinfo.queueFamilyIndex = e->video_family;
      pinfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
      res = pfn_vkCreateCommandPool(e->device, &pinfo, NULL, &pool);
      if (res == VK_SUCCESS) {
         memset(&cinfo, 0, sizeof(cinfo));
         cinfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
         cinfo.commandPool = pool;
         cinfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
         cinfo.commandBufferCount = 1u;
         res = pfn_vkAllocateCommandBuffers(e->device, &cinfo, &cmd);
      }
      if (res == VK_SUCCESS) {
         memset(&begin, 0, sizeof(begin));
         begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
         begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
         pfn_vkBeginCommandBuffer(cmd, &begin);
         pfn_vkCmdSetEvent(cmd, event, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
         pfn_vkEndCommandBuffer(cmd);
         res = vkv_new_fence(e, &fence);
         if (res == VK_SUCCESS)
            res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
         if (res == VK_SUCCESS && pfn_vkGetEventStatus(e->device, event) != VK_EVENT_SET)
            res = VK_ERROR_UNKNOWN;
         if (res == VK_SUCCESS) {
            /* 视频排队列上的 ResetEvent 再走一遍。 */
            pfn_vkBeginCommandBuffer(cmd, &begin);
            pfn_vkCmdResetEvent(cmd, event, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
            pfn_vkEndCommandBuffer(cmd);
            pfn_vkResetFences(e->device, 1u, &fence);
            res = vkv_submit_wait(e, e->video_queue, &cmd, 1u, fence, 10000000000ull);
         }
         if (res == VK_SUCCESS && pfn_vkGetEventStatus(e->device, event) != VK_EVENT_RESET)
            res = VK_ERROR_UNKNOWN;
      }
      if (fence != VK_NULL_HANDLE)
         pfn_vkDestroyFence(e->device, fence, NULL);
      if (pool != VK_NULL_HANDLE)
         pfn_vkDestroyCommandPool(e->device, pool, NULL);
   } else if (res == VK_SUCCESS) {
      vkv_test("sync-events", VKV_PASS, "host set, get status and reset");
      pfn_vkDestroyEvent(e->device, event, NULL);
      return;
   }
   if (res == VK_SUCCESS)
      vkv_test("sync-events", VKV_PASS,
               "host and video queue set/reset, status checked");
   else
      vkv_test("sync-events", VKV_FAIL, "event operation returned %d", (int)res);
   pfn_vkDestroyEvent(e->device, event, NULL);
}

/* 一次单帧解码的查询状态：bad 为真时把第一个片的偏移改到码流范围之外。驱动在
 * 录制时核对片偏移，越界的帧不提交、查询必为 ERROR，结果不取决于硬件。截断的
 * 码流不用在这里：码流不合规时规范只说解码"可以"不成功完成（Vulkan 规范
 * decode-unsuccessful 一节与 H.264 解码一节的 may），硬件把截断的帧解完而不报错
 * 时查询是 COMPLETE，不能用来核对 ERROR 这条通路。 */
static int
vkv_sync_decode_status(VkvEnv *e, bool bad, uint32_t *status, char *why, size_t cap)
{
   VkvPlan plan;
   VkvH264Caps caps;
   VkvRunOpts opts;
   VkvRun run;
   VkQueryResultStatusKHR result = 0u;
   char reason[256];

   *status = 0u;
   reason[0] = '\0';
   if (vkv_plan_build(&plan, &k_vdv_segments[0], reason, sizeof(reason)) != 0) {
      snprintf(why, cap, "%s", reason);
      return -1;
   }
   if (vkv_h264_caps_query(e, plan.profile, &caps, reason, sizeof(reason)) != VK_SUCCESS) {
      snprintf(why, cap, "%s", reason);
      vkv_plan_free(&plan);
      return -1;
   }
   memset(&opts, 0, sizeof(opts));
   opts.inline_params = false;
   opts.layered = true;
   opts.one_cb_per_frame = true;
   opts.readback = false;
   opts.frame_limit = 1u;
   opts.stream_limit = 0u;
   reason[0] = '\0';
   if (vkv_run_create(&run, e, &caps, &plan, &opts, reason, sizeof(reason)) != 0) {
      snprintf(why, cap, "create: %s", reason);
      vkv_plan_free(&plan);
      return -1;
   }
   if (bad)
      plan.frames[0].slice_offsets[0] = (uint32_t)run.stream_range[0] + 64u;
   if (vkv_run_decode(&run, reason, sizeof(reason)) != 0) {
      snprintf(why, cap, "decode: %s", reason);
      vkv_run_destroy(&run);
      vkv_plan_free(&plan);
      return -1;
   }
   if (vkv_run_read_status(&run, &result) != VK_SUCCESS) {
      snprintf(why, cap, "the query result is not readable");
      vkv_run_destroy(&run);
      vkv_plan_free(&plan);
      return -1;
   }
   *status = (uint32_t)result;
   vkv_run_destroy(&run);
   vkv_plan_free(&plan);
   return 0;
}

/* 查询状态：正常码流回 COMPLETE，片偏移越界的帧回 ERROR。 */
static void
vkv_sync_query(VkvEnv *e)
{
   uint32_t status = 0u;
   char why[256];

   if (!e->device_created || !e->has_video_h264 || !e->dev_maint1) {
      vkv_test("sync-query", VKV_SKIP,
               "no H.264 video decode queue or maintenance1 on this device");
      return;
   }
   why[0] = '\0';
   if (vkv_sync_decode_status(e, false, &status, why, sizeof(why)) != 0) {
      vkv_test("sync-query-good", VKV_FAIL, "%s", why);
   } else if ((int32_t)status != (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
      vkv_test("sync-query-good", VKV_FAIL,
               "a valid frame reports query status 0x%x, expected COMPLETE",
               (unsigned)status);
   } else {
      vkv_test("sync-query-good", VKV_PASS, "a valid frame reports COMPLETE");
   }

   why[0] = '\0';
   if (vkv_sync_decode_status(e, true, &status, why, sizeof(why)) != 0) {
      vkv_test("sync-query-bad", VKV_FAIL, "%s", why);
   } else if ((int32_t)status == (int32_t)VK_QUERY_RESULT_STATUS_ERROR_KHR) {
      vkv_test("sync-query-bad", VKV_PASS,
               "a slice offset beyond the buffer range reports ERROR");
   } else if ((int32_t)status != (int32_t)VK_QUERY_RESULT_STATUS_COMPLETE_KHR) {
      /* 本驱动必须回 ERROR（上面一支）。别的实现（-any 选到本驱动以外的设备）
       * 可能用私有的失败码；对这类设备只要求"越界的片偏移不报 COMPLETE"。 */
      if (e->foreign) {
         vkv_test("sync-query-bad", VKV_PASS,
                  "a slice offset beyond the buffer range reports the foreign status "
                  "0x%x (not COMPLETE)", (unsigned)status);
      } else {
         vkv_test("sync-query-bad", VKV_FAIL,
                  "a slice offset beyond the buffer range reports query status 0x%x, "
                  "expected ERROR", (unsigned)status);
      }
   } else {
      vkv_test("sync-query-bad", VKV_FAIL,
               "a slice offset beyond the buffer range still reports COMPLETE");
   }
}

static void
vkv_test_sync(VkvEnv *e)
{
   if (!e->device_created) {
      vkv_test("sync", VKV_SKIP, "the device could not be created");
      return;
   }
   vkv_sync_timeline(e);
   vkv_sync_binary(e);
   vkv_sync_idle(e);
   vkv_sync_event(e);
   vkv_sync_query(e);
}

/* ------------------------------------------------------------------ */
/* 12. 主程序                                                          */
/* ------------------------------------------------------------------ */

static void
vkv_usage(void)
{
   printf("usage: vkvdec [-caps] [-sync] [-h264] [-h265] [-vp9] [-av1] [-p010] [-bad]\n");
   printf("                [-multi] [-all] [-any] [-v]\n");
   printf("  -caps   enumerate extensions, the video decode queue family, the four codecs'\n");
   printf("          capacities and the video formats\n");
   printf("  -sync   timeline wait-before-signal, binary semaphores, queue and device idles,\n");
   printf("          empty submissions, events and query result status\n");
   printf("  -h264   decode the built-in H.264 vectors and compare the per-frame digests\n");
   printf("  -h265   decode the built-in H.265 vectors (Main and Main 10)\n");
   printf("  -vp9    decode the built-in VP9 vectors (profile 0 and profile 2)\n");
   printf("  -av1    decode the built-in AV1 vectors (8-bit and 10-bit, film grain)\n");
   printf("  -p010   decode the 10-bit vectors of the three codecs with a 10-bit two-plane\n");
   printf("          image format\n");
   printf("  -bad    truncated bitstream, a slice offset beyond the buffer range and a\n");
   printf("          missing reference; check the query status and that the device lives\n");
   printf("  -multi  two H.264 sessions submitted alternately on one video queue\n");
   printf("  -all    run every group above and print one RESULT line\n");
   printf("  -any    pick the first physical device instead of the one named Mali/RK3588\n");
   printf("  -v      print extra information lines\n");
   printf("The default without a group is -caps.\n");
}

/* 三种格式的 10 位段用同一个 10 位平面格式解。 */
static void
vkv_test_p010(VkvEnv *e)
{
   vkv_test_h265(e, true);
   vkv_test_vp9(e, true);
   vkv_test_av1(e, true);
}

int
main(int argc, char **argv)
{
   bool want_caps = false;
   bool want_sync = false;
   bool want_h264 = false;
   bool want_h265 = false;
   bool want_vp9 = false;
   bool want_av1 = false;
   bool want_p010 = false;
   bool want_bad = false;
   bool want_multi = false;
   bool any = false;
   bool verbose = false;
   VkvEnv env;
   char why[256];
   int i;
   int rc = 0;

   for (i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-caps") == 0) {
         want_caps = true;
      } else if (strcmp(argv[i], "-sync") == 0) {
         want_sync = true;
      } else if (strcmp(argv[i], "-h264") == 0) {
         want_h264 = true;
      } else if (strcmp(argv[i], "-h265") == 0) {
         want_h265 = true;
      } else if (strcmp(argv[i], "-vp9") == 0) {
         want_vp9 = true;
      } else if (strcmp(argv[i], "-av1") == 0) {
         want_av1 = true;
      } else if (strcmp(argv[i], "-p010") == 0) {
         want_p010 = true;
      } else if (strcmp(argv[i], "-bad") == 0) {
         want_bad = true;
      } else if (strcmp(argv[i], "-multi") == 0) {
         want_multi = true;
      } else if (strcmp(argv[i], "-all") == 0) {
         want_caps = true;
         want_sync = true;
         want_h264 = true;
         want_h265 = true;
         want_vp9 = true;
         want_av1 = true;
         want_p010 = true;
         want_bad = true;
         want_multi = true;
      } else if (strcmp(argv[i], "-any") == 0) {
         any = true;
      } else if (strcmp(argv[i], "-v") == 0) {
         verbose = true;
      } else {
         vkv_usage();
         return 2;
      }
   }
   (void)verbose;
   if (!want_caps && !want_sync && !want_h264 && !want_h265 && !want_vp9 && !want_av1 &&
       !want_p010 && !want_bad && !want_multi)
      want_caps = true;

   memset(&env, 0, sizeof(env));
   env.graphics_family = VKV_NO_FAMILY;
   env.video_family = VKV_NO_FAMILY;

   if (vkv_loader_open() != 0) {
      vkv_test("loader", VKV_FAIL, "vulkan-1.dll could not be loaded");
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 1;
   }
   why[0] = '\0';
   if (vkv_instance_open(&env, why, sizeof(why)) != 0) {
      vkv_test("instance", VKV_FAIL, "%s", why);
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 1;
   }
   why[0] = '\0';
   if (vkv_physical_open(&env, any, why, sizeof(why)) != 0) {
      vkv_test("physical-device", VKV_SKIP, "%s", why);
      vkv_env_close(&env);
      printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
      return 0;
   }
   vkv_info("selected device: \"%s\" api %u.%u graphics family %u video family %u",
            env.device_name, (unsigned)VK_VERSION_MAJOR(env.api_version),
            (unsigned)VK_VERSION_MINOR(env.api_version),
            env.graphics_family == VKV_NO_FAMILY ? 0xFFFFFFFFu : env.graphics_family,
            env.video_family == VKV_NO_FAMILY ? 0xFFFFFFFFu : env.video_family);

   if (want_caps)
      vkv_test_caps(&env);

   if (want_sync || want_h264 || want_h265 || want_vp9 || want_av1 || want_p010 ||
       want_bad || want_multi) {
      why[0] = '\0';
      if (vkv_device_open(&env, why, sizeof(why)) != 0)
         vkv_info("the device could not be created: %s", why);
      /* 建不起设备时各组自己写 SKIP（它们检查 e->device_created）。 */
      if (want_sync)
         vkv_test_sync(&env);
      if (want_h264)
         vkv_test_h264(&env);
      if (want_h265)
         vkv_test_h265(&env, false);
      if (want_vp9)
         vkv_test_vp9(&env, false);
      if (want_av1)
         vkv_test_av1(&env, false);
      if (want_p010)
         vkv_test_p010(&env);
      if (want_bad)
         vkv_test_bad(&env);
      if (want_multi)
         vkv_test_multi(&env);
   }

   vkv_env_close(&env);
   printf("RESULT pass=%u fail=%u skip=%u\n", g_pass, g_fail, g_skip);
   if (g_fail != 0u)
      rc = 1;
   return rc;
}
