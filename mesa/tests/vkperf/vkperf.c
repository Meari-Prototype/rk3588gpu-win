/*
 * gpu-win/mesa/tests/vkperf/vkperf.c：量 GPU 的原始能力——算力、带宽、派发与提交开销。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 四项测试，每个测量值打一行 "RESULT ..."（英文，经 ssh 传回不乱码）：
 *   compute  ：fma32 / fma16 / dot8 三个着色器，每线程一长串互不依赖的 FMA（或 8 位点积），工作组数取
 *              1、2、4、8、16、64、256。工作组数从 1 增加到 4 以上时算力不再增长，说明只有一个着色核在干活。
 *   bandwidth：设备报的每种内存类型各分两块缓冲（缺省 256 MiB），着色器读一块求和、写一块，
 *              再用 vkCmdCopyBuffer 拷一块到另一块。copy 的 GB/s 按拷贝的字节数算，DRAM 实际读写量是它的两倍。
 *   dispatch ：一个命令缓冲里 1000 次空派发（不带屏障、每两次之间带计算到计算的屏障），取平均。
 *   submit   ：空命令缓冲与不带命令缓冲各提交 100 次，每次 CPU 等到栅栏，取平均、最小、最大。
 * 另有一项 probe，把读带宽拆成"每线程每次读几字节（16、4、2）"与"工作组多大（16、64、256）"两个因素分别量，
 * 再量 8960 个 16 线程或 64 线程的空工作组要多久。llama.cpp 的矩阵向量乘每个工作组 16 线程、每次读 2～4 字节，
 * 这一项用来判断它慢在读的宽度、工作组大小还是工作组个数。
 * 还有一项 subgroup：先核对 subgroupAdd、shuffleXor 1/2/4/8、8 车道分簇加的结果，再核对三条下标逐车道不同的
 * 32 位 subgroupShuffle（反序、循环移位、重复下标），都与 CPU 算的逐个比；最后量一次 subgroupAdd 归约要多久。
 * llama.cpp 每个工作组的结尾都要做这种归约，ncnn 的 gemm_sg 用下标逐车道不同的 shuffle。
 *
 * 计时：设备支持时间戳（timestampValidBits > 0 且 timestampPeriod > 0）时，命令缓冲首尾各写一个时间戳，
 * 用 GPU 时间算结果，同时打 CPU 从提交到等到栅栏的时间核对；不支持时只用 CPU 时间。每项先试运行一次，
 * 再把循环次数或重复次数调到单次提交约 0.2 s（落在 0.1～1 s 之间，又远低于 GPU 超时检测的 2 s）。
 *
 * 用法：vkperf [-d <设备序号>] [-m <缓冲 MiB>] [-T <毫秒>] [-t compute,bandwidth,dispatch,submit,probe,subgroup]
 *   -m：带宽测试的缓冲大小，缺省 256；-T：单次提交的目标时间，缺省 200；-t：只运行列出的测试，缺省全运行。
 *   -t 的列表用逗号或加号分隔都行；经 cmd 批处理传参时用加号，cmd 会把逗号当成参数分隔符。
 * 退出码：0 = 全部测完；1 = 有测试失败（VkResult 不是 VK_SUCCESS 或超时）；
 *         2 = Vulkan 加载器（Windows 的 vulkan-1.dll、Linux 的 libvulkan.so.1）加载失败；
 *         3 = vkCreateInstance 失败；6 = 没有合适的设备；64 = 用法错误。
 * 最后一行：RESULT summary pass=<p> fail=<f> device="<名字>"。
 *
 * 编译：Windows 用 mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，混合 CRT，只依赖系统 DLL）；
 * Linux（开发板的 Armbian）用同目录 build-linux.sh（cc -O2 -Wall -Wextra -Werror，链接 -ldl）。
 * 两个平台只有计时与加载 Vulkan 加载器不同（下面"平台相关"一节），测试项与每一行输出相同，结果文件可以逐行对照。
 * 着色器：同目录 *.comp 用 Vulkan SDK 的 glslc 编成 SPIR-V，再由 ../tools/spv2h.py 生成 *_spv.h，命令写在各 .comp 文件头。
 */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
/* 严格的 -std=c99/c11 下要它才有 clock_gettime 与 CLOCK_MONOTONIC */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <time.h>
#endif
#define VK_NO_PROTOTYPES

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vulkan/vulkan.h>

#include "dot8_spv.h"
#include "empty_spv.h"
#include "fma16_spv.h"
#include "fma32_spv.h"
#include "read16_spv.h"
#include "subgroup_spv.h"
#include "read32_spv.h"
#include "read_spv.h"
#include "write_spv.h"

#define VKPERF_VERSION "1.2 (gpu-win S14-20, 2026-10-24)"
#define LOCAL_SIZE 256u       /* 与 fma*.comp、dot8.comp、write.comp 的 local_size_x、read*.comp 的特化常量缺省值一致 */
#define FENCE_TIMEOUT_NS 3000000000ull /* 单次提交最长等 3 s：超过 GPU 超时检测的 2 s 时设备已复位 */
#define MAX_ITERS (1u << 26)
#define DISPATCH_COUNT 1000u
#define SUBMIT_COUNT 100u

enum { EXIT_OK = 0, EXIT_FAIL = 1, EXIT_NO_LOADER = 2, EXIT_INSTANCE = 3, EXIT_NO_DEVICE = 6, EXIT_USAGE = 64 };

/* ---- Vulkan 函数指针 ---------------------------------------------------------------------------------------------- */
#define GLOBAL_FUNCS(X) X(vkEnumerateInstanceVersion) X(vkCreateInstance)
#define INSTANCE_FUNCS(X)                                                                                          \
   X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties)                             \
   X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceQueueFamilyProperties)   \
   X(vkGetPhysicalDeviceMemoryProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define DEVICE_FUNCS(X)                                                                                            \
   X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkCreateBuffer) X(vkDestroyBuffer)                 \
   X(vkGetBufferMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindBufferMemory)                      \
   X(vkCreateShaderModule) X(vkDestroyShaderModule) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
   X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateComputePipelines) X(vkDestroyPipeline)           \
   X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkAllocateDescriptorSets) X(vkUpdateDescriptorSets)      \
   X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkResetCommandBuffer)              \
   X(vkBeginCommandBuffer) X(vkEndCommandBuffer) X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets)                   \
   X(vkCmdPushConstants) X(vkCmdDispatch) X(vkCmdPipelineBarrier) X(vkCmdFillBuffer) X(vkCmdCopyBuffer)            \
   X(vkCreateFence) X(vkDestroyFence) X(vkResetFences) X(vkWaitForFences) X(vkQueueSubmit)                         \
   X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp)                        \
   X(vkGetQueryPoolResults) X(vkMapMemory) X(vkUnmapMemory)

#define DECLARE_PFN(name) static PFN_##name name;
static PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
GLOBAL_FUNCS(DECLARE_PFN)
INSTANCE_FUNCS(DECLARE_PFN)
DEVICE_FUNCS(DECLARE_PFN)
#undef DECLARE_PFN

/* ---- 平台相关：构建名、计时、加载 Vulkan 加载器 ------------------------------------------------------------------ */
#ifdef _WIN32
#if defined(_M_ARM64)
#define BUILD_NAME "ARM64"
#else
#define BUILD_NAME "x64"
#endif

static LARGE_INTEGER qpf;

static void
clock_init(void)
{
   QueryPerformanceFrequency(&qpf);
}

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)c.QuadPart * 1000.0 / (double)qpf.QuadPart;
}

/* 失败时打一行原因，返回 NULL */
static PFN_vkGetInstanceProcAddr
load_vulkan(void)
{
   HMODULE lib = LoadLibraryW(L"vulkan-1.dll");
   if (lib == NULL) {
      printf("ERROR: LoadLibraryW(vulkan-1.dll) failed, GetLastError %lu\n", GetLastError());
      return NULL;
   }
   PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(lib, "vkGetInstanceProcAddr");
   if (gipa == NULL)
      printf("ERROR: vulkan-1.dll has no vkGetInstanceProcAddr\n");
   return gipa;
}
#else
/* Linux 的构建名带 "Linux"：两边结果文件放在一起对照时，第一行就能分出平台 */
#if defined(__aarch64__)
#define BUILD_NAME "Linux ARM64"
#elif defined(__x86_64__)
#define BUILD_NAME "Linux x64"
#else
#define BUILD_NAME "Linux"
#endif

static void
clock_init(void)
{
}

static double
now_ms(void)
{
   struct timespec ts;
   clock_gettime(CLOCK_MONOTONIC, &ts);
   return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static const char *
dl_reason(void)
{
   const char *e = dlerror();
   return e != NULL ? e : "no dlerror text";
}

/* 失败时打一行原因，返回 NULL */
static PFN_vkGetInstanceProcAddr
load_vulkan(void)
{
   void *lib = dlopen("libvulkan.so.1", RTLD_NOW);
   if (lib == NULL) {
      printf("ERROR: dlopen(libvulkan.so.1) failed: %s\n", dl_reason());
      return NULL;
   }
   PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
   if (gipa == NULL)
      printf("ERROR: libvulkan.so.1 has no vkGetInstanceProcAddr: %s\n", dl_reason());
   return gipa;
}
#endif

/* ---- 全局状态 ------------------------------------------------------------------------------------------------------ */
/* 推送常量，四个字。compute：循环次数、FMA 的 a 与 b（float 的位模式）、dot8 的常数操作数；
 * bandwidth：uvec4 个数、网格步长 */
struct push {
   uint32_t w[4];
};

static uint32_t
float_bits(float f)
{
   uint32_t u;
   memcpy(&u, &f, sizeof(u));
   return u;
}

enum { PIPE_FMA32, PIPE_FMA16, PIPE_DOT8, PIPE_READ, PIPE_WRITE, PIPE_EMPTY, PIPE_COUNT };

static struct {
   VkInstance inst;
   VkPhysicalDevice pd;
   VkDevice dev;
   VkQueue queue;
   uint32_t qfam;
   char dev_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
   VkPhysicalDeviceMemoryProperties mp;
   double ts_period_ns; /* 0 = 不用 GPU 时间戳 */
   uint64_t ts_mask;
   int has_fp16, has_dot8, has_16bit_storage;
   uint32_t sg_size;
   VkSubgroupFeatureFlags sg_ops; /* 计算阶段支持的子组运算；不支持时为 0 */
   VkDescriptorSetLayout dsl;
   VkPipelineLayout pl;
   VkPipeline pipe[PIPE_COUNT];
   VkDescriptorPool dpool;
   VkDescriptorSet dset;
   VkCommandPool cpool;
   VkCommandBuffer cmd;
   VkFence fence;
   VkQueryPool qpool;
   VkBuffer small_buf; /* compute 测试写结果用：256 个工作组 × 256 线程 × 4 字节 */
   VkDeviceMemory small_mem;
   double target_ms;
   uint32_t buf_mib;
   unsigned pass, fail;
} g;

static const char *
vk_result_str(VkResult r)
{
   switch (r) {
#define R(x) case x: return #x;
   R(VK_SUCCESS) R(VK_NOT_READY) R(VK_TIMEOUT) R(VK_INCOMPLETE) R(VK_ERROR_OUT_OF_HOST_MEMORY)
   R(VK_ERROR_OUT_OF_DEVICE_MEMORY) R(VK_ERROR_INITIALIZATION_FAILED) R(VK_ERROR_DEVICE_LOST)
   R(VK_ERROR_MEMORY_MAP_FAILED) R(VK_ERROR_EXTENSION_NOT_PRESENT) R(VK_ERROR_FEATURE_NOT_PRESENT)
   R(VK_ERROR_INCOMPATIBLE_DRIVER) R(VK_ERROR_TOO_MANY_OBJECTS) R(VK_ERROR_UNKNOWN)
#undef R
   default: return "VK_RESULT_?";
   }
}

/* 一步失败时打一行原因，测试计 fail，返回非 0；调用方放弃这一项，继续下一项 */
static int
check(VkResult r, const char *what)
{
   if (r == VK_SUCCESS)
      return 0;
   printf("ERROR: %s -> %s (%d)\n", what, vk_result_str(r), (int)r);
   fflush(stdout);
   g.fail++;
   return 1;
}

/* ---- 资源 ---------------------------------------------------------------------------------------------------------- */
static int
create_buffer(VkDeviceSize size, uint32_t type_index, VkBuffer *buf, VkDeviceMemory *mem)
{
   VkBufferCreateInfo bci;
   memset(&bci, 0, sizeof(bci));
   bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
   bci.size = size;
   bci.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
   bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
   if (check(vkCreateBuffer(g.dev, &bci, NULL, buf), "vkCreateBuffer"))
      return 1;
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g.dev, *buf, &req);
   if (!(req.memoryTypeBits & (1u << type_index))) {
      printf("INFO: memory type %u not allowed for storage buffers (memoryTypeBits 0x%x)\n", type_index,
             req.memoryTypeBits);
      vkDestroyBuffer(g.dev, *buf, NULL);
      *buf = VK_NULL_HANDLE;
      return 2;
   }
   VkMemoryAllocateInfo mai;
   memset(&mai, 0, sizeof(mai));
   mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = type_index;
   if (check(vkAllocateMemory(g.dev, &mai, NULL, mem), "vkAllocateMemory") ||
       check(vkBindBufferMemory(g.dev, *buf, *mem, 0), "vkBindBufferMemory")) {
      vkDestroyBuffer(g.dev, *buf, NULL);
      *buf = VK_NULL_HANDLE;
      return 1;
   }
   return 0;
}

static void
destroy_buffer(VkBuffer *buf, VkDeviceMemory *mem)
{
   if (*buf != VK_NULL_HANDLE)
      vkDestroyBuffer(g.dev, *buf, NULL);
   if (*mem != VK_NULL_HANDLE)
      vkFreeMemory(g.dev, *mem, NULL);
   *buf = VK_NULL_HANDLE;
   *mem = VK_NULL_HANDLE;
}

static void
bind_buffers(VkBuffer b0, VkBuffer b1)
{
   VkDescriptorBufferInfo bi[2];
   VkWriteDescriptorSet w[2];
   memset(bi, 0, sizeof(bi));
   memset(w, 0, sizeof(w));
   bi[0].buffer = b0;
   bi[0].range = VK_WHOLE_SIZE;
   bi[1].buffer = b1;
   bi[1].range = VK_WHOLE_SIZE;
   for (uint32_t i = 0; i < 2; i++) {
      w[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
      w[i].dstSet = g.dset;
      w[i].dstBinding = i;
      w[i].descriptorCount = 1;
      w[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      w[i].pBufferInfo = &bi[i];
   }
   vkUpdateDescriptorSets(g.dev, 2, w, 0, NULL);
}

/* local_size 非 0 时作为特化常量 0（工作组大小）传入；为 0 时用着色器里写的大小 */
static int
create_pipeline_ls(VkPipeline *out, const uint32_t *code, size_t words, const char *name, uint32_t local_size)
{
   VkShaderModuleCreateInfo smci;
   memset(&smci, 0, sizeof(smci));
   smci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
   smci.codeSize = words * sizeof(uint32_t);
   smci.pCode = code;
   VkShaderModule sm;
   if (check(vkCreateShaderModule(g.dev, &smci, NULL, &sm), name))
      return 1;
   VkComputePipelineCreateInfo cpci;
   memset(&cpci, 0, sizeof(cpci));
   cpci.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
   cpci.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
   cpci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
   cpci.stage.module = sm;
   cpci.stage.pName = "main";
   VkSpecializationMapEntry me = {0, 0, sizeof(uint32_t)};
   VkSpecializationInfo spec = {1, &me, sizeof(uint32_t), &local_size};
   if (local_size != 0)
      cpci.stage.pSpecializationInfo = &spec;
   cpci.layout = g.pl;
   const double t0 = now_ms();
   const VkResult r = vkCreateComputePipelines(g.dev, VK_NULL_HANDLE, 1, &cpci, NULL, out);
   vkDestroyShaderModule(g.dev, sm, NULL);
   if (check(r, name))
      return 1;
   printf("INFO: pipeline %s (local size %u) compiled in %.1f ms\n", name, local_size, now_ms() - t0);
   return 0;
}

static int
create_pipeline(int idx, const uint32_t *code, size_t words, const char *name)
{
   return create_pipeline_ls(&g.pipe[idx], code, words, name, 0);
}

/* ---- 命令缓冲与计时 ---------------------------------------------------------------------------------------------- */
static int
cmd_begin(void)
{
   if (check(vkResetCommandBuffer(g.cmd, 0), "vkResetCommandBuffer"))
      return 1;
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
   if (check(vkBeginCommandBuffer(g.cmd, &bi), "vkBeginCommandBuffer"))
      return 1;
   if (g.qpool != VK_NULL_HANDLE) {
      vkCmdResetQueryPool(g.cmd, g.qpool, 0, 2);
      vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g.qpool, 0);
   }
   return 0;
}

static void
barrier(VkPipelineStageFlags src, VkAccessFlags src_access, VkPipelineStageFlags dst, VkAccessFlags dst_access)
{
   VkMemoryBarrier mb;
   memset(&mb, 0, sizeof(mb));
   mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
   mb.srcAccessMask = src_access;
   mb.dstAccessMask = dst_access;
   vkCmdPipelineBarrier(g.cmd, src, dst, 0, 1, &mb, 0, NULL, 0, NULL);
}

/* 结束、提交、等栅栏。*gpu_ms 是首尾时间戳之差（不支持时为 -1），*cpu_ms 是提交到等到栅栏 */
static int
cmd_submit(double *gpu_ms, double *cpu_ms)
{
   if (g.qpool != VK_NULL_HANDLE)
      vkCmdWriteTimestamp(g.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g.qpool, 1);
   if (check(vkEndCommandBuffer(g.cmd), "vkEndCommandBuffer"))
      return 1;
   if (check(vkResetFences(g.dev, 1, &g.fence), "vkResetFences"))
      return 1;
   VkSubmitInfo si;
   memset(&si, 0, sizeof(si));
   si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
   si.commandBufferCount = 1;
   si.pCommandBuffers = &g.cmd;
   const double t0 = now_ms();
   if (check(vkQueueSubmit(g.queue, 1, &si, g.fence), "vkQueueSubmit"))
      return 1;
   if (check(vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, FENCE_TIMEOUT_NS), "vkWaitForFences"))
      return 1;
   *cpu_ms = now_ms() - t0;
   *gpu_ms = -1.0;
   if (g.qpool != VK_NULL_HANDLE) {
      uint64_t ts[2] = {0, 0};
      if (check(vkGetQueryPoolResults(g.dev, g.qpool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                                      VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT),
                "vkGetQueryPoolResults"))
         return 1;
      *gpu_ms = (double)((ts[1] - ts[0]) & g.ts_mask) * g.ts_period_ns / 1e6;
   }
   return 0;
}

/* 结果用哪个时间：有 GPU 时间戳就用它 */
static double
pick_ms(double gpu_ms, double cpu_ms)
{
   return gpu_ms > 0.0 ? gpu_ms : cpu_ms;
}

/* 按试运行的时间把次数调到目标时间附近；放大倍数限在 [1, 4096]，免得一次跳到超时 */
static uint32_t
scale_count(uint32_t count, double ms, uint32_t max_count)
{
   double f = ms > 0.001 ? g.target_ms / ms : 4096.0;
   if (f > 4096.0)
      f = 4096.0;
   if (f < 1.0)
      return count;
   double n = (double)count * f;
   if (n > (double)max_count)
      n = (double)max_count;
   return n < 1.0 ? 1u : (uint32_t)n;
}

/* ---- compute ------------------------------------------------------------------------------------------------------ */
static int
run_compute_once(int pipe, uint32_t wg, uint32_t iters, double *gpu_ms, double *cpu_ms)
{
   const struct push pc = {{iters, float_bits(0.9999f), float_bits(0.0001f), 0x01020304u}};
   if (cmd_begin())
      return 1;
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe[pipe]);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pl, 0, 1, &g.dset, 0, NULL);
   vkCmdPushConstants(g.cmd, g.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
   vkCmdDispatch(g.cmd, wg, 1, 1);
   return cmd_submit(gpu_ms, cpu_ms);
}

static void
test_compute(void)
{
   static const uint32_t wgs[] = {1, 2, 4, 8, 16, 64, 256};
   static const struct {
      int pipe;
      const char *name;
      double ops_per_iter; /* 每线程每次迭代的运算数 */
      const char *unit;
   } kinds[] = {
      {PIPE_FMA32, "fp32", 64.0, "gflops"},  /* 32 次 FMA × 2 */
      {PIPE_FMA16, "fp16", 128.0, "gflops"}, /* 32 次 v2f16 FMA × 2 分量 × 2 */
      {PIPE_DOT8, "int8dot", 256.0, "gops"}, /* 32 次点积 × 4 个乘加 × 2 */
   };
   bind_buffers(g.small_buf, g.small_buf);
   for (size_t k = 0; k < sizeof(kinds) / sizeof(kinds[0]); k++) {
      if (g.pipe[kinds[k].pipe] == VK_NULL_HANDLE) {
         printf("RESULT compute type=%s skipped (pipeline not available)\n", kinds[k].name);
         continue;
      }
      for (size_t w = 0; w < sizeof(wgs) / sizeof(wgs[0]); w++) {
         uint32_t iters = 256;
         double gpu_ms = 0, cpu_ms = 0;
         int bad = 0;
         /* 试运行两轮把时间调到目标附近，再用下一轮做正式测量 */
         for (int round = 0; round < 3 && !bad; round++) {
            bad = run_compute_once(kinds[k].pipe, wgs[w], iters, &gpu_ms, &cpu_ms);
            if (!bad && round < 2)
               iters = scale_count(iters, pick_ms(gpu_ms, cpu_ms), MAX_ITERS);
         }
         if (bad) {
            printf("RESULT compute type=%s wg=%u FAILED\n", kinds[k].name, wgs[w]);
            continue;
         }
         const double ms = pick_ms(gpu_ms, cpu_ms);
         const double ops = kinds[k].ops_per_iter * (double)iters * (double)LOCAL_SIZE * (double)wgs[w];
         printf("RESULT compute type=%s wg=%u threads=%u iters=%u %s=%.2f gpu_ms=%.3f cpu_ms=%.3f\n", kinds[k].name,
                wgs[w], wgs[w] * LOCAL_SIZE, iters, kinds[k].unit, ops / (ms * 1e6), gpu_ms, cpu_ms);
         fflush(stdout);
         g.pass++;
      }
   }
}

/* ---- bandwidth ---------------------------------------------------------------------------------------------------- */
#define BW_THREADS (1024u * LOCAL_SIZE) /* 读写着色器的线程数：1024 个工作组，网格步长 */

static int
run_bw_once(int test, VkBuffer a, VkBuffer b, VkDeviceSize size, uint32_t reps, double *gpu_ms, double *cpu_ms)
{
   if (cmd_begin())
      return 1;
   if (test == 2) {
      VkBufferCopy region = {0, 0, size};
      for (uint32_t r = 0; r < reps; r++)
         vkCmdCopyBuffer(g.cmd, a, b, 1, &region);
   } else {
      const struct push pc = {{(uint32_t)(size / 16), BW_THREADS, 0, 0}};
      vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe[test == 0 ? PIPE_READ : PIPE_WRITE]);
      vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pl, 0, 1, &g.dset, 0, NULL);
      vkCmdPushConstants(g.cmd, g.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
      for (uint32_t r = 0; r < reps; r++)
         vkCmdDispatch(g.cmd, BW_THREADS / LOCAL_SIZE, 1, 1);
   }
   return cmd_submit(gpu_ms, cpu_ms);
}

static void
test_bandwidth(void)
{
   static const char *const names[] = {"read", "write", "copy"};
   const VkDeviceSize size = (VkDeviceSize)g.buf_mib << 20;
   for (uint32_t t = 0; t < g.mp.memoryTypeCount; t++) {
      const VkMemoryPropertyFlags fl = g.mp.memoryTypes[t].propertyFlags;
      VkBuffer a = VK_NULL_HANDLE, b = VK_NULL_HANDLE;
      VkDeviceMemory ma = VK_NULL_HANDLE, mb = VK_NULL_HANDLE;
      const int ra = create_buffer(size, t, &a, &ma);
      if (ra == 2) {
         printf("RESULT bandwidth mem_type=%u flags=0x%x skipped (not usable for storage buffers)\n", t, fl);
         continue;
      }
      if (ra != 0 || create_buffer(size, t, &b, &mb) != 0) {
         printf("RESULT bandwidth mem_type=%u flags=0x%x FAILED (allocation)\n", t, fl);
         destroy_buffer(&a, &ma);
         destroy_buffer(&b, &mb);
         continue;
      }
      /* 先填一遍两块缓冲：页面在这里第一次被 GPU 访问，不算进下面的测量 */
      double gpu_ms = 0, cpu_ms = 0;
      if (cmd_begin())
         goto next;
      vkCmdFillBuffer(g.cmd, a, 0, VK_WHOLE_SIZE, 0x01010101u);
      vkCmdFillBuffer(g.cmd, b, 0, VK_WHOLE_SIZE, 0u);
      if (cmd_submit(&gpu_ms, &cpu_ms))
         goto next;
      printf("INFO: mem_type %u: fill 2 x %u MiB took gpu_ms=%.3f cpu_ms=%.3f\n", t, g.buf_mib, gpu_ms, cpu_ms);
      bind_buffers(a, b);
      for (int test = 0; test < 3; test++) {
         uint32_t reps = 1;
         int bad = 0;
         for (int round = 0; round < 3 && !bad; round++) {
            bad = run_bw_once(test, a, b, size, reps, &gpu_ms, &cpu_ms);
            if (!bad && round < 2)
               reps = scale_count(reps, pick_ms(gpu_ms, cpu_ms), 64);
         }
         if (bad) {
            printf("RESULT bandwidth mem_type=%u flags=0x%x test=%s FAILED\n", t, fl, names[test]);
            continue;
         }
         const double ms = pick_ms(gpu_ms, cpu_ms);
         printf("RESULT bandwidth mem_type=%u flags=0x%x test=%s size_mib=%u reps=%u gbs=%.2f gpu_ms=%.3f cpu_ms=%.3f\n",
                t, fl, names[test], g.buf_mib, reps, (double)size * reps / (ms * 1e6), gpu_ms, cpu_ms);
         fflush(stdout);
         g.pass++;
      }
   next:
      destroy_buffer(&a, &ma);
      destroy_buffer(&b, &mb);
   }
}

/* ---- dispatch ----------------------------------------------------------------------------------------------------- */
static void
test_dispatch(void)
{
   for (int with_barrier = 0; with_barrier < 2; with_barrier++) {
      double gpu_ms = 0, cpu_ms = 0;
      int bad = cmd_begin();
      if (!bad) {
         vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pipe[PIPE_EMPTY]);
         for (uint32_t i = 0; i < DISPATCH_COUNT; i++) {
            vkCmdDispatch(g.cmd, 1, 1, 1);
            if (with_barrier)
               barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                       VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
         }
         bad = cmd_submit(&gpu_ms, &cpu_ms);
      }
      if (bad) {
         printf("RESULT dispatch empty barrier=%d FAILED\n", with_barrier);
         continue;
      }
      printf("RESULT dispatch empty barrier=%d count=%u avg_us=%.2f gpu_ms=%.3f cpu_ms=%.3f\n", with_barrier,
             DISPATCH_COUNT, pick_ms(gpu_ms, cpu_ms) * 1000.0 / DISPATCH_COUNT, gpu_ms, cpu_ms);
      fflush(stdout);
      g.pass++;
   }
}

/* ---- probe -------------------------------------------------------------------------------------------------------- */
/* 一个管线运行 reps 次，次与次之间不加屏障（只读、写同样的值），工作组数 wgs */
static int
run_probe_once(VkPipeline pipe, uint32_t wgs, const struct push *pc, uint32_t reps, int with_barrier,
               double *gpu_ms, double *cpu_ms)
{
   if (cmd_begin())
      return 1;
   vkCmdBindPipeline(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
   vkCmdBindDescriptorSets(g.cmd, VK_PIPELINE_BIND_POINT_COMPUTE, g.pl, 0, 1, &g.dset, 0, NULL);
   vkCmdPushConstants(g.cmd, g.pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(*pc), pc);
   for (uint32_t r = 0; r < reps; r++) {
      vkCmdDispatch(g.cmd, wgs, 1, 1);
      if (with_barrier)
         barrier(VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT,
                 VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT);
   }
   return cmd_submit(gpu_ms, cpu_ms);
}

/* 试运行两轮把重复次数调到目标时间附近，随后一轮正式测量；成功返回 0 并给出次数与时间 */
static int
calibrated_probe(VkPipeline pipe, uint32_t wgs, const struct push *pc, int with_barrier, uint32_t max_reps,
                 uint32_t *reps_out, double *gpu_ms, double *cpu_ms)
{
   uint32_t reps = 1;
   for (int round = 0; round < 3; round++) {
      if (run_probe_once(pipe, wgs, pc, reps, with_barrier, gpu_ms, cpu_ms))
         return 1;
      if (round < 2)
         reps = scale_count(reps, pick_ms(*gpu_ms, *cpu_ms), max_reps);
   }
   *reps_out = reps;
   return 0;
}

static void
test_probe(void)
{
   static const struct {
      const uint32_t *code;
      size_t words;
      uint32_t width; /* 每线程每次读的字节数 */
      const char *name;
   } shaders[] = {
      {vkperf_read_spv, VKPERF_READ_SPV_WORDS, 16, "read"},
      {vkperf_read32_spv, VKPERF_READ32_SPV_WORDS, 4, "read32"},
      {vkperf_read16_spv, VKPERF_READ16_SPV_WORDS, 2, "read16"},
   };
   static const uint32_t local_sizes[] = {16, 64, 256};
   /* 探测用较小的缓冲：与带宽测试同一种设备本地内存，大小取 -m 与 64 MiB 中较小者，读 2 字节时也能在一次提交内读完 */
   const uint32_t mib = g.buf_mib < 64 ? g.buf_mib : 64;
   const VkDeviceSize size = (VkDeviceSize)mib << 20;
   VkBuffer a = VK_NULL_HANDLE;
   VkDeviceMemory ma = VK_NULL_HANDLE;
   uint32_t type = 0;
   for (uint32_t i = 0; i < g.mp.memoryTypeCount; i++) {
      if (g.mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
         type = i;
         break;
      }
   }
   if (create_buffer(size, type, &a, &ma) != 0) {
      printf("RESULT probe FAILED (allocation)\n");
      return;
   }
   double gpu_ms = 0, cpu_ms = 0;
   if (cmd_begin() == 0) {
      vkCmdFillBuffer(g.cmd, a, 0, VK_WHOLE_SIZE, 0x01010101u);
      (void)cmd_submit(&gpu_ms, &cpu_ms);
   }
   bind_buffers(a, g.small_buf);
   for (size_t s = 0; s < sizeof(shaders) / sizeof(shaders[0]); s++) {
      if (shaders[s].width == 2 && !g.has_16bit_storage) {
         printf("RESULT probe read width=2 skipped (storageBuffer16BitAccess not available)\n");
         continue;
      }
      for (size_t l = 0; l < sizeof(local_sizes) / sizeof(local_sizes[0]); l++) {
         VkPipeline pipe = VK_NULL_HANDLE;
         uint32_t reps = 0;
         if (create_pipeline_ls(&pipe, shaders[s].code, shaders[s].words, shaders[s].name, local_sizes[l])) {
            printf("RESULT probe read width=%u wg_size=%u FAILED (pipeline)\n", shaders[s].width, local_sizes[l]);
            continue;
         }
         /* 线程总数与带宽测试相同（262144），只改工作组大小，工作组数随之变 */
         const struct push pc = {{(uint32_t)(size / shaders[s].width), BW_THREADS, 0, 0}};
         if (calibrated_probe(pipe, BW_THREADS / local_sizes[l], &pc, 0, 256, &reps, &gpu_ms, &cpu_ms)) {
            printf("RESULT probe read width=%u wg_size=%u FAILED\n", shaders[s].width, local_sizes[l]);
         } else {
            const double ms = pick_ms(gpu_ms, cpu_ms);
            printf("RESULT probe read width=%u wg_size=%u wgs=%u size_mib=%u reps=%u gbs=%.2f gpu_ms=%.3f cpu_ms=%.3f\n",
                   shaders[s].width, local_sizes[l], BW_THREADS / local_sizes[l], mib, reps,
                   (double)size * reps / (ms * 1e6), gpu_ms, cpu_ms);
            g.pass++;
         }
         fflush(stdout);
         vkDestroyPipeline(g.dev, pipe, NULL);
      }
   }
   /* 空工作组：llama.cpp 生成时一次矩阵向量乘派发 8960 个工作组（每行一个） */
   static const uint32_t empty_sizes[] = {16, 64};
   for (size_t l = 0; l < sizeof(empty_sizes) / sizeof(empty_sizes[0]); l++) {
      VkPipeline pipe = VK_NULL_HANDLE;
      uint32_t reps = 0;
      const uint32_t wgs = 8960;
      const struct push pc = {{0, 0, 0, 0}};
      if (create_pipeline_ls(&pipe, vkperf_empty_spv, VKPERF_EMPTY_SPV_WORDS, "empty", empty_sizes[l]) ||
          calibrated_probe(pipe, wgs, &pc, 1, 4096, &reps, &gpu_ms, &cpu_ms)) {
         printf("RESULT probe empty_wg wg_size=%u FAILED\n", empty_sizes[l]);
      } else {
         const double ms = pick_ms(gpu_ms, cpu_ms);
         printf("RESULT probe empty_wg wg_size=%u wgs=%u reps=%u us_per_dispatch=%.2f ns_per_wg=%.2f gpu_ms=%.3f "
                "cpu_ms=%.3f\n",
                empty_sizes[l], wgs, reps, ms * 1000.0 / reps, ms * 1e6 / reps / wgs, gpu_ms, cpu_ms);
         g.pass++;
      }
      fflush(stdout);
      if (pipe != VK_NULL_HANDLE)
         vkDestroyPipeline(g.dev, pipe, NULL);
   }
   destroy_buffer(&a, &ma);
}

/* ---- subgroup ----------------------------------------------------------------------------------------------------- */
#define SG_WGS 16u    /* 正确性：16 个工作组 × 64 线程 */
#define SG_LOCAL 64u  /* 与 subgroup.comp 的 local_size_x 一致 */
#define SG_OUT 11u    /* 每线程写 11 个 uint */
/* 下标逐车道不同的 subgroupShuffle 用例：反序、循环移位、重复下标 */
#define SG_SHUFFLE_CASES 3u

/* 三条通用 shuffle 用例在每线程输出里的字段下标与名字，顺序与 subgroup.comp 的写法一致 */
static const struct {
   uint32_t field;
   const char *name;
} sg_shuffle_cases[SG_SHUFFLE_CASES] = {
   {8u, "shuffleReverse"}, /* 下标 subgroup_size - 1 - lane */
   {9u, "shuffleRotate"},  /* 下标 (lane + 5) % subgroup_size */
   {10u, "shuffleRepeat"}, /* 下标 lane / 2，相邻两车道取同一车道 */
};

/* 一个子组用例的不符个数：ops 是 subgroupAdd、shuffleXor 1/2/4/8 与 8 车道分簇加，shuffle 是三条通用 shuffle */
struct sg_bad {
   uint32_t ops;
   uint32_t shuffle[SG_SHUFFLE_CASES];
};

/* 记一次不符：每个用例最多打 8 行，其余只计数 */
static void
sg_mismatch(uint32_t *count, uint32_t thread, uint32_t subgroup, uint32_t lane, const char *name, uint32_t got,
            uint32_t want)
{
   if (*count < 8)
      printf("INFO: subgroup mismatch thread %u (subgroup %u lane %u) %s got %u want %u\n", thread, subgroup, lane,
             name, got, want);
   (*count)++;
}

/* 按 subgroup.comp 的输出核对：同一子组号的线程按车道号算期望值 */
static struct sg_bad
verify_subgroup(const uint32_t *v, uint32_t threads)
{
   static const char *const names[6] = {"subgroupAdd", "shuffleXor1", "shuffleXor2", "shuffleXor4", "shuffleXor8",
                                        "clusteredAdd8"};
   struct sg_bad bad;
   int lane_reported = 0;
   memset(&bad, 0, sizeof(bad));
   for (uint32_t t = 0; t < threads; t++) {
      const uint32_t *me = v + t * SG_OUT;
      uint32_t lane_val[64];
      memset(lane_val, 0, sizeof(lane_val));
      for (uint32_t u = 0; u < threads; u++) {
         const uint32_t *o = v + u * SG_OUT;
         if (o[0] == me[0] && o[1] < 64)
            lane_val[o[1]] = u * 3u + 1u;
      }
      uint32_t sum = 0, csum = 0;
      for (uint32_t l = 0; l < g.sg_size && l < 64; l++) {
         sum += lane_val[l];
         if (l / 8 == me[1] / 8)
            csum += lane_val[l];
      }
      const uint32_t lane = me[1];
      const uint32_t want[6] = {sum, lane_val[(lane ^ 1u) & 63], lane_val[(lane ^ 2u) & 63], lane_val[(lane ^ 4u) & 63],
                                lane_val[(lane ^ 8u) & 63], csum};
      for (int k = 0; k < 6; k++) {
         if (me[2 + k] != want[k])
            sg_mismatch(&bad.ops, t, me[0], lane, names[k], me[2 + k], want[k]);
      }
      /* 期望值按着色器里同一个下标取。车道号不小于子组大小时下标无从算起，三条用例都按不符计 */
      if (lane < g.sg_size) {
         const uint32_t idx[SG_SHUFFLE_CASES] = {g.sg_size - 1u - lane, (lane + 5u) % g.sg_size, lane / 2u};
         for (int k = 0; k < (int)SG_SHUFFLE_CASES; k++) {
            const uint32_t got = me[sg_shuffle_cases[k].field];
            if (got != lane_val[idx[k]])
               sg_mismatch(&bad.shuffle[k], t, me[0], lane, sg_shuffle_cases[k].name, got, lane_val[idx[k]]);
         }
      } else {
         if (!lane_reported) {
            printf("INFO: subgroup lane %u is not below subgroup_size %u (thread %u)\n", lane, g.sg_size, t);
            lane_reported = 1;
         }
         for (int k = 0; k < (int)SG_SHUFFLE_CASES; k++)
            bad.shuffle[k]++;
      }
   }
   return bad;
}

static void
test_subgroup(void)
{
   const VkSubgroupFeatureFlags need = VK_SUBGROUP_FEATURE_ARITHMETIC_BIT | VK_SUBGROUP_FEATURE_SHUFFLE_BIT |
                                       VK_SUBGROUP_FEATURE_SHUFFLE_RELATIVE_BIT | VK_SUBGROUP_FEATURE_CLUSTERED_BIT;
   if ((g.sg_ops & need) != need || g.sg_size == 0 || g.sg_size > 64 || SG_LOCAL % g.sg_size != 0) {
      printf("RESULT subgroup skipped (operations 0x%x, size %u)\n", g.sg_ops, g.sg_size);
      return;
   }
   /* 结果要读回：找一种 HOST_VISIBLE|HOST_COHERENT 内存 */
   uint32_t type = UINT32_MAX;
   const VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   for (uint32_t i = 0; i < g.mp.memoryTypeCount && type == UINT32_MAX; i++)
      if ((g.mp.memoryTypes[i].propertyFlags & want) == want)
         type = i;
   const uint32_t threads = SG_WGS * SG_LOCAL;
   const VkDeviceSize size = (VkDeviceSize)threads * SG_OUT * 4 > BW_THREADS * 4 ? (VkDeviceSize)threads * SG_OUT * 4
                                                                                  : (VkDeviceSize)BW_THREADS * 4;
   VkBuffer buf = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   VkPipeline pipe = VK_NULL_HANDLE;
   void *map = NULL;
   if (type == UINT32_MAX || create_buffer(size, type, &buf, &mem) != 0 ||
       check(vkMapMemory(g.dev, mem, 0, VK_WHOLE_SIZE, 0, &map), "vkMapMemory") ||
       create_pipeline_ls(&pipe, vkperf_subgroup_spv, VKPERF_SUBGROUP_SPV_WORDS, "subgroup", 0)) {
      printf("RESULT subgroup FAILED (setup)\n");
      goto out;
   }
   memset(map, 0xEE, (size_t)size);
   bind_buffers(g.small_buf, buf);

   double gpu_ms = 0, cpu_ms = 0;
   const struct push pc0 = {{0, 0, 0, 0}};
   if (run_probe_once(pipe, SG_WGS, &pc0, 1, 0, &gpu_ms, &cpu_ms)) {
      printf("RESULT subgroup check FAILED (submit)\n");
   } else {
      const struct sg_bad bad = verify_subgroup((const uint32_t *)map, threads);
      printf("RESULT subgroup check threads=%u subgroup_size=%u mismatches=%u %s\n", threads, g.sg_size, bad.ops,
             bad.ops ? "FAIL" : "PASS");
      if (bad.ops)
         g.fail++;
      else
         g.pass++;
      for (int k = 0; k < (int)SG_SHUFFLE_CASES; k++) {
         printf("RESULT subgroup %s threads=%u subgroup_size=%u mismatches=%u %s\n", sg_shuffle_cases[k].name, threads,
                g.sg_size, bad.shuffle[k], bad.shuffle[k] ? "FAIL" : "PASS");
         if (bad.shuffle[k])
            g.fail++;
         else
            g.pass++;
      }
   }
   fflush(stdout);

   /* 开销：1024 个工作组 × 64 线程，每线程 iters 次相互依赖的 subgroupAdd */
   uint32_t iters = 16;
   int bad = 0;
   const uint32_t wgs = BW_THREADS / SG_LOCAL / 4;
   for (int round = 0; round < 3 && !bad; round++) {
      const struct push pc = {{iters, 0, 0, 0}};
      bad = run_probe_once(pipe, wgs, &pc, 1, 0, &gpu_ms, &cpu_ms);
      if (!bad && round < 2)
         iters = scale_count(iters, pick_ms(gpu_ms, cpu_ms), MAX_ITERS);
   }
   if (bad) {
      printf("RESULT subgroup reduce FAILED\n");
   } else {
      const double ms = pick_ms(gpu_ms, cpu_ms);
      const double warps = (double)wgs * SG_LOCAL / g.sg_size;
      printf("RESULT subgroup reduce wgs=%u iters=%u warp_reductions_per_us=%.1f ns_per_warp_reduction=%.3f "
             "gpu_ms=%.3f cpu_ms=%.3f\n",
             wgs, iters, warps * iters / (ms * 1000.0), ms * 1e6 / (warps * iters), gpu_ms, cpu_ms);
      g.pass++;
   }
   fflush(stdout);
out:
   if (pipe != VK_NULL_HANDLE)
      vkDestroyPipeline(g.dev, pipe, NULL);
   if (map != NULL)
      vkUnmapMemory(g.dev, mem);
   destroy_buffer(&buf, &mem);
}

/* ---- submit ------------------------------------------------------------------------------------------------------- */
static void
test_submit(void)
{
   /* 空命令缓冲只录一次，之后反复提交（不带 ONE_TIME_SUBMIT） */
   VkCommandBufferBeginInfo bi;
   memset(&bi, 0, sizeof(bi));
   bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
   if (check(vkResetCommandBuffer(g.cmd, 0), "vkResetCommandBuffer") ||
       check(vkBeginCommandBuffer(g.cmd, &bi), "vkBeginCommandBuffer") ||
       check(vkEndCommandBuffer(g.cmd), "vkEndCommandBuffer")) {
      printf("RESULT submit FAILED\n");
      return;
   }
   for (int with_cmd = 1; with_cmd >= 0; with_cmd--) {
      double sum = 0, mn = 1e30, mx = 0;
      int bad = 0;
      for (uint32_t i = 0; i < SUBMIT_COUNT && !bad; i++) {
         VkSubmitInfo si;
         memset(&si, 0, sizeof(si));
         si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
         si.commandBufferCount = with_cmd ? 1u : 0u;
         si.pCommandBuffers = with_cmd ? &g.cmd : NULL;
         bad = check(vkResetFences(g.dev, 1, &g.fence), "vkResetFences");
         const double t0 = now_ms();
         bad = bad || check(vkQueueSubmit(g.queue, 1, &si, g.fence), "vkQueueSubmit");
         bad = bad || check(vkWaitForFences(g.dev, 1, &g.fence, VK_TRUE, FENCE_TIMEOUT_NS), "vkWaitForFences");
         const double dt = (now_ms() - t0) * 1000.0;
         sum += dt;
         mn = dt < mn ? dt : mn;
         mx = dt > mx ? dt : mx;
      }
      if (bad) {
         printf("RESULT submit cmdbufs=%d FAILED\n", with_cmd);
         continue;
      }
      printf("RESULT submit cmdbufs=%d count=%u avg_us=%.1f min_us=%.1f max_us=%.1f (cpu, submit to fence signaled)\n",
             with_cmd, SUBMIT_COUNT, sum / SUBMIT_COUNT, mn, mx);
      fflush(stdout);
      g.pass++;
   }
}

/* ---- 初始化 ------------------------------------------------------------------------------------------------------- */
static void
print_memory_types(void)
{
   for (uint32_t i = 0; i < g.mp.memoryTypeCount; i++) {
      const VkMemoryPropertyFlags f = g.mp.memoryTypes[i].propertyFlags;
      printf("INFO: memory type %u heap %u flags 0x%x%s%s%s%s\n", i, g.mp.memoryTypes[i].heapIndex, f,
             (f & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? " DEVICE_LOCAL" : "",
             (f & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) ? " HOST_VISIBLE" : "",
             (f & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) ? " HOST_COHERENT" : "",
             (f & VK_MEMORY_PROPERTY_HOST_CACHED_BIT) ? " HOST_CACHED" : "");
   }
   for (uint32_t i = 0; i < g.mp.memoryHeapCount; i++)
      printf("INFO: memory heap %u size %llu MiB flags 0x%x\n", i,
             (unsigned long long)(g.mp.memoryHeaps[i].size >> 20), g.mp.memoryHeaps[i].flags);
}

static int
init_device(uint32_t want_dev)
{
   uint32_t api = VK_API_VERSION_1_0;
   if (vkEnumerateInstanceVersion != NULL)
      (void)vkEnumerateInstanceVersion(&api);
   if (api < VK_API_VERSION_1_1) {
      printf("ERROR: Vulkan loader %u.%u is older than 1.1\n", VK_API_VERSION_MAJOR(api), VK_API_VERSION_MINOR(api));
      return EXIT_INSTANCE;
   }
   VkApplicationInfo app;
   memset(&app, 0, sizeof(app));
   app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
   app.pApplicationName = "vkperf";
   app.pEngineName = "gpu-win";
   /* dot8.spv 是 SPIR-V 1.6，要 Vulkan 1.3；加载器不到 1.3 时 dot8 跳过 */
   app.apiVersion = api >= VK_API_VERSION_1_3 ? VK_API_VERSION_1_3 : VK_API_VERSION_1_1;
   VkInstanceCreateInfo ici;
   memset(&ici, 0, sizeof(ici));
   ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
   ici.pApplicationInfo = &app;
   VkResult r = vkCreateInstance(&ici, NULL, &g.inst);
   if (r != VK_SUCCESS) {
      printf("ERROR: vkCreateInstance -> %s\n", vk_result_str(r));
      return EXIT_INSTANCE;
   }
#define LOAD_INSTANCE(name)                                                                                        \
   name = (PFN_##name)vkGetInstanceProcAddr(g.inst, #name);                                                         \
   if (name == NULL) {                                                                                             \
      printf("ERROR: missing instance entry point " #name "\n");                                                   \
      return EXIT_INSTANCE;                                                                                        \
   }
   INSTANCE_FUNCS(LOAD_INSTANCE)
#undef LOAD_INSTANCE

   VkPhysicalDevice pds[16];
   uint32_t ndev = 16;
   r = vkEnumeratePhysicalDevices(g.inst, &ndev, pds);
   if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || ndev == 0) {
      printf("ERROR: no physical device (%s)\n", vk_result_str(r));
      return EXIT_NO_DEVICE;
   }
   uint32_t pick = want_dev;
   for (uint32_t i = 0; i < ndev && pick == UINT32_MAX; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      if (strstr(p.deviceName, "Mali") != NULL)
         pick = i;
   }
   if (pick == UINT32_MAX)
      pick = 0;
   if (pick >= ndev) {
      printf("ERROR: -d %u but only %u device(s)\n", pick, ndev);
      return EXIT_USAGE;
   }
   g.pd = pds[pick];

   VkPhysicalDeviceSubgroupProperties sgp;
   VkPhysicalDeviceProperties2 p2;
   memset(&sgp, 0, sizeof(sgp));
   memset(&p2, 0, sizeof(p2));
   sgp.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES;
   p2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
   p2.pNext = &sgp;
   vkGetPhysicalDeviceProperties2(g.pd, &p2);
   const VkPhysicalDeviceProperties *pp = &p2.properties;
   snprintf(g.dev_name, sizeof(g.dev_name), "%s", pp->deviceName);
   printf("INFO: device[%u] \"%s\" api %u.%u.%u driver 0x%x vendor 0x%04x device 0x%08x\n", pick, g.dev_name,
          VK_API_VERSION_MAJOR(pp->apiVersion), VK_API_VERSION_MINOR(pp->apiVersion),
          VK_API_VERSION_PATCH(pp->apiVersion), pp->driverVersion, pp->vendorID, pp->deviceID);
   printf("INFO: subgroupSize %u, maxComputeWorkGroupInvocations %u, maxComputeSharedMemorySize %u, "
          "timestampPeriod %.4f ns, timestampComputeAndGraphics %u\n",
          sgp.subgroupSize, pp->limits.maxComputeWorkGroupInvocations, pp->limits.maxComputeSharedMemorySize,
          pp->limits.timestampPeriod, pp->limits.timestampComputeAndGraphics);
   g.sg_size = sgp.subgroupSize;
   g.sg_ops = (sgp.supportedStages & VK_SHADER_STAGE_COMPUTE_BIT) ? sgp.supportedOperations : 0;
   printf("INFO: subgroup operations in compute 0x%x\n", g.sg_ops);

   VkPhysicalDevice16BitStorageFeatures s16f;
   VkPhysicalDeviceShaderIntegerDotProductFeatures dotf;
   VkPhysicalDeviceShaderFloat16Int8Features f16f;
   VkPhysicalDeviceFeatures2 f2;
   memset(&s16f, 0, sizeof(s16f));
   memset(&dotf, 0, sizeof(dotf));
   memset(&f16f, 0, sizeof(f16f));
   memset(&f2, 0, sizeof(f2));
   s16f.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
   dotf.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES;
   dotf.pNext = &s16f;
   f16f.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
   f16f.pNext = &dotf;
   f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
   f2.pNext = &f16f;
   vkGetPhysicalDeviceFeatures2(g.pd, &f2);
   const int api13 = app.apiVersion >= VK_API_VERSION_1_3 && pp->apiVersion >= VK_API_VERSION_1_3;
   g.has_fp16 = f16f.shaderFloat16 != VK_FALSE;
   g.has_dot8 = api13 && dotf.shaderIntegerDotProduct != VK_FALSE;
   g.has_16bit_storage = s16f.storageBuffer16BitAccess != VK_FALSE;
   printf("INFO: shaderFloat16 %u, shaderIntegerDotProduct %u, storageBuffer16BitAccess %u (used: fp16 %d, int8dot %d)\n",
          f16f.shaderFloat16, dotf.shaderIntegerDotProduct, s16f.storageBuffer16BitAccess, g.has_fp16, g.has_dot8);

   VkQueueFamilyProperties qf[16];
   uint32_t nq = 16;
   vkGetPhysicalDeviceQueueFamilyProperties(g.pd, &nq, qf);
   g.qfam = UINT32_MAX;
   for (uint32_t i = 0; i < nq && g.qfam == UINT32_MAX; i++)
      if (qf[i].queueFlags & VK_QUEUE_COMPUTE_BIT)
         g.qfam = i;
   if (g.qfam == UINT32_MAX) {
      printf("ERROR: no compute queue family\n");
      return EXIT_NO_DEVICE;
   }
   const uint32_t ts_bits = qf[g.qfam].timestampValidBits;
   if (ts_bits > 0 && pp->limits.timestampPeriod > 0.0f) {
      g.ts_period_ns = pp->limits.timestampPeriod;
      g.ts_mask = ts_bits >= 64 ? ~0ull : ((1ull << ts_bits) - 1);
   }
   printf("INFO: queue family %u, timestampValidBits %u -> timing with %s\n", g.qfam, ts_bits,
          g.ts_period_ns > 0 ? "GPU timestamps (CPU time printed as a cross-check)" : "CPU time only");
   vkGetPhysicalDeviceMemoryProperties(g.pd, &g.mp);
   print_memory_types();

   /* 设备：特性只开要用的；dot8 的特性结构只在 1.3 设备上链 */
   const float prio = 1.0f;
   VkDeviceQueueCreateInfo qci;
   memset(&qci, 0, sizeof(qci));
   qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
   qci.queueFamilyIndex = g.qfam;
   qci.queueCount = 1;
   qci.pQueuePriorities = &prio;
   VkPhysicalDevice16BitStorageFeatures en_s16;
   VkPhysicalDeviceShaderIntegerDotProductFeatures en_dot;
   VkPhysicalDeviceShaderFloat16Int8Features en_f16;
   memset(&en_s16, 0, sizeof(en_s16));
   memset(&en_dot, 0, sizeof(en_dot));
   memset(&en_f16, 0, sizeof(en_f16));
   en_dot.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES;
   en_dot.shaderIntegerDotProduct = VK_TRUE;
   en_f16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES;
   en_f16.shaderFloat16 = VK_TRUE;
   en_s16.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES;
   en_s16.storageBuffer16BitAccess = VK_TRUE;
   void *chain = NULL;
   if (g.has_16bit_storage)
      chain = &en_s16;
   if (g.has_dot8) {
      en_dot.pNext = chain;
      chain = &en_dot;
   }
   if (g.has_fp16) {
      en_f16.pNext = chain;
      chain = &en_f16;
   }
   VkDeviceCreateInfo dci;
   memset(&dci, 0, sizeof(dci));
   dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
   dci.pNext = chain;
   dci.queueCreateInfoCount = 1;
   dci.pQueueCreateInfos = &qci;
   r = vkCreateDevice(g.pd, &dci, NULL, &g.dev);
   if (r != VK_SUCCESS) {
      printf("ERROR: vkCreateDevice -> %s\n", vk_result_str(r));
      return EXIT_NO_DEVICE;
   }
#define LOAD_DEVICE(name)                                                                                          \
   name = (PFN_##name)vkGetDeviceProcAddr(g.dev, #name);                                                            \
   if (name == NULL) {                                                                                             \
      printf("ERROR: missing device entry point " #name "\n");                                                     \
      return EXIT_NO_DEVICE;                                                                                       \
   }
   DEVICE_FUNCS(LOAD_DEVICE)
#undef LOAD_DEVICE
   vkGetDeviceQueue(g.dev, g.qfam, 0, &g.queue);
   return EXIT_OK;
}

static int
init_objects(void)
{
   VkDescriptorSetLayoutBinding b[2];
   memset(b, 0, sizeof(b));
   for (uint32_t i = 0; i < 2; i++) {
      b[i].binding = i;
      b[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      b[i].descriptorCount = 1;
      b[i].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
   }
   VkDescriptorSetLayoutCreateInfo dslci;
   memset(&dslci, 0, sizeof(dslci));
   dslci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
   dslci.bindingCount = 2;
   dslci.pBindings = b;
   if (check(vkCreateDescriptorSetLayout(g.dev, &dslci, NULL, &g.dsl), "vkCreateDescriptorSetLayout"))
      return 1;
   VkPushConstantRange pcr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(struct push)};
   VkPipelineLayoutCreateInfo plci;
   memset(&plci, 0, sizeof(plci));
   plci.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
   plci.setLayoutCount = 1;
   plci.pSetLayouts = &g.dsl;
   plci.pushConstantRangeCount = 1;
   plci.pPushConstantRanges = &pcr;
   if (check(vkCreatePipelineLayout(g.dev, &plci, NULL, &g.pl), "vkCreatePipelineLayout"))
      return 1;

   /* read 与 empty 的工作组大小是特化常量 0，缺省分别 256 与 64（各自的 .comp 里
    * local_size_x 与 local_size_x_id 一并写）。这里仍显式给值：不给特化数据时驱动按
    * SPIR-V 里的缺省值派发，而 vkCmdDispatch 的组数按 LOCAL_SIZE 算，两者不一致就只派出
    * 应派线程数的 缺省/LOCAL_SIZE；旧 read.spv 只写了 local_size_x_id，glslang 编出的缺省
    * 是 1，1/256 的线程读完整块缓冲，读带宽因此被算成 3.5 TB/s。 */
   if (create_pipeline(PIPE_FMA32, vkperf_fma32_spv, VKPERF_FMA32_SPV_WORDS, "fma32") ||
       create_pipeline_ls(&g.pipe[PIPE_READ], vkperf_read_spv, VKPERF_READ_SPV_WORDS, "read", LOCAL_SIZE) ||
       create_pipeline(PIPE_WRITE, vkperf_write_spv, VKPERF_WRITE_SPV_WORDS, "write") ||
       create_pipeline_ls(&g.pipe[PIPE_EMPTY], vkperf_empty_spv, VKPERF_EMPTY_SPV_WORDS, "empty", 64))
      return 1;
   /* fp16 与 dot8 失败时只跳过这一种，其余照测 */
   if (g.has_fp16)
      (void)create_pipeline(PIPE_FMA16, vkperf_fma16_spv, VKPERF_FMA16_SPV_WORDS, "fma16");
   if (g.has_dot8)
      (void)create_pipeline(PIPE_DOT8, vkperf_dot8_spv, VKPERF_DOT8_SPV_WORDS, "dot8");

   VkDescriptorPoolSize ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
   VkDescriptorPoolCreateInfo dpci;
   memset(&dpci, 0, sizeof(dpci));
   dpci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
   dpci.maxSets = 1;
   dpci.poolSizeCount = 1;
   dpci.pPoolSizes = &ps;
   if (check(vkCreateDescriptorPool(g.dev, &dpci, NULL, &g.dpool), "vkCreateDescriptorPool"))
      return 1;
   VkDescriptorSetAllocateInfo dsai;
   memset(&dsai, 0, sizeof(dsai));
   dsai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
   dsai.descriptorPool = g.dpool;
   dsai.descriptorSetCount = 1;
   dsai.pSetLayouts = &g.dsl;
   if (check(vkAllocateDescriptorSets(g.dev, &dsai, &g.dset), "vkAllocateDescriptorSets"))
      return 1;

   VkCommandPoolCreateInfo cpci;
   memset(&cpci, 0, sizeof(cpci));
   cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
   cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
   cpci.queueFamilyIndex = g.qfam;
   if (check(vkCreateCommandPool(g.dev, &cpci, NULL, &g.cpool), "vkCreateCommandPool"))
      return 1;
   VkCommandBufferAllocateInfo cbai;
   memset(&cbai, 0, sizeof(cbai));
   cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
   cbai.commandPool = g.cpool;
   cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
   cbai.commandBufferCount = 1;
   if (check(vkAllocateCommandBuffers(g.dev, &cbai, &g.cmd), "vkAllocateCommandBuffers"))
      return 1;
   VkFenceCreateInfo fci;
   memset(&fci, 0, sizeof(fci));
   fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
   if (check(vkCreateFence(g.dev, &fci, NULL, &g.fence), "vkCreateFence"))
      return 1;
   if (g.ts_period_ns > 0) {
      VkQueryPoolCreateInfo qpci;
      memset(&qpci, 0, sizeof(qpci));
      qpci.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
      qpci.queryType = VK_QUERY_TYPE_TIMESTAMP;
      qpci.queryCount = 2;
      if (check(vkCreateQueryPool(g.dev, &qpci, NULL, &g.qpool), "vkCreateQueryPool")) {
         g.qpool = VK_NULL_HANDLE;
         g.ts_period_ns = 0;
      }
   }
   /* compute 测试的结果缓冲：第一种设备本地类型 */
   uint32_t type = 0;
   for (uint32_t i = 0; i < g.mp.memoryTypeCount; i++) {
      if (g.mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) {
         type = i;
         break;
      }
   }
   /* 大小取 compute 最多 256 个工作组 × 256 线程与 probe 的 BW_THREADS 线程中较大者，每线程一个 4 字节结果 */
   const VkDeviceSize small = (VkDeviceSize)(BW_THREADS > 256u * LOCAL_SIZE ? BW_THREADS : 256u * LOCAL_SIZE) * 4;
   return create_buffer(small, type, &g.small_buf, &g.small_mem) != 0;
}

static void
cleanup(void)
{
   if (g.dev != VK_NULL_HANDLE) {
      (void)vkDeviceWaitIdle(g.dev);
      destroy_buffer(&g.small_buf, &g.small_mem);
      if (g.qpool != VK_NULL_HANDLE)
         vkDestroyQueryPool(g.dev, g.qpool, NULL);
      if (g.fence != VK_NULL_HANDLE)
         vkDestroyFence(g.dev, g.fence, NULL);
      if (g.cpool != VK_NULL_HANDLE)
         vkDestroyCommandPool(g.dev, g.cpool, NULL);
      if (g.dpool != VK_NULL_HANDLE)
         vkDestroyDescriptorPool(g.dev, g.dpool, NULL);
      for (int i = 0; i < PIPE_COUNT; i++)
         if (g.pipe[i] != VK_NULL_HANDLE)
            vkDestroyPipeline(g.dev, g.pipe[i], NULL);
      if (g.pl != VK_NULL_HANDLE)
         vkDestroyPipelineLayout(g.dev, g.pl, NULL);
      if (g.dsl != VK_NULL_HANDLE)
         vkDestroyDescriptorSetLayout(g.dev, g.dsl, NULL);
      vkDestroyDevice(g.dev, NULL);
   }
   if (g.inst != VK_NULL_HANDLE)
      vkDestroyInstance(g.inst, NULL);
}

static void
usage(void)
{
   printf("usage: vkperf [-d <device>] [-m <buffer MiB>] [-T <target ms>] [-t compute,bandwidth,dispatch,submit,probe,subgroup]\n");
}

static int
parse_u32(const char *s, uint32_t *out)
{
   char *end = NULL;
   const unsigned long v = strtoul(s, &end, 0);
   if (end == s || *end != '\0' || v > 0xffffffffUL)
      return 0;
   *out = (uint32_t)v;
   return 1;
}

int
main(int argc, char **argv)
{
   clock_init();
   uint32_t want_dev = UINT32_MAX, target = 200;
   const char *tests = "compute,bandwidth,dispatch,submit,probe,subgroup";
   g.buf_mib = 256;
   for (int i = 1; i < argc; i++) {
      if (strcmp(argv[i], "-d") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &want_dev)) {
         i++;
      } else if (strcmp(argv[i], "-m") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &g.buf_mib)) {
         i++;
      } else if (strcmp(argv[i], "-T") == 0 && i + 1 < argc && parse_u32(argv[i + 1], &target)) {
         i++;
      } else if (strcmp(argv[i], "-t") == 0 && i + 1 < argc) {
         tests = argv[++i];
      } else if (strcmp(argv[i], "-h") == 0 || strcmp(argv[i], "--help") == 0) {
         usage();
         return EXIT_OK;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }
   if (g.buf_mib == 0 || g.buf_mib > 2048 || target == 0 || target > 1000) {
      usage();
      return EXIT_USAGE;
   }
   g.target_ms = target;
   printf("vkperf %s, %s build; buffer %u MiB, target %u ms per submit, tests %s\n", VKPERF_VERSION, BUILD_NAME,
          g.buf_mib, target, tests);
   fflush(stdout);

   vkGetInstanceProcAddr = load_vulkan();
   if (vkGetInstanceProcAddr == NULL)
      return EXIT_NO_LOADER;
#define LOAD_GLOBAL(name) name = (PFN_##name)vkGetInstanceProcAddr(NULL, #name);
   GLOBAL_FUNCS(LOAD_GLOBAL)
#undef LOAD_GLOBAL
   if (vkCreateInstance == NULL) {
      printf("ERROR: no vkCreateInstance\n");
      return EXIT_NO_LOADER;
   }

   int code = init_device(want_dev);
   if (code != EXIT_OK) {
      cleanup();
      return code;
   }
   if (init_objects()) {
      printf("RESULT summary pass=%u fail=%u device=\"%s\" (setup failed)\n", g.pass, g.fail, g.dev_name);
      cleanup();
      return EXIT_FAIL;
   }
   const double t0 = now_ms();
   if (strstr(tests, "compute") != NULL)
      test_compute();
   if (strstr(tests, "bandwidth") != NULL)
      test_bandwidth();
   if (strstr(tests, "dispatch") != NULL)
      test_dispatch();
   if (strstr(tests, "submit") != NULL)
      test_submit();
   if (strstr(tests, "probe") != NULL)
      test_probe();
   if (strstr(tests, "subgroup") != NULL)
      test_subgroup();
   printf("INFO: tests took %.1f s\n", (now_ms() - t0) / 1000.0);
   printf("RESULT summary pass=%u fail=%u device=\"%s\"\n", g.pass, g.fail, g.dev_name);
   fflush(stdout);
   cleanup();
   return g.fail ? EXIT_FAIL : EXIT_OK;
}
