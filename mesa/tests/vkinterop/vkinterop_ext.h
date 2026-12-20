/*
 * gpu-win/mesa/tests/vkinterop/vkinterop_ext.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 用途：实现 vkinterop 的 -ext 扩展互操作组。全程离屏执行，不创建窗口，不在屏幕上绘制任何内容。
 *   -ext d3d11  测试 D3D11 共享纹理经全局 KMT 句柄与 NT 句柄导入 Vulkan、12 项格式与多级 mip 核对、
 *               VK_IMAGE_TILING_OPTIMAL 专用分配导入、BC1 与 BC7 共享纹理按 OPTIMAL 导入、
 *               基于 VK_KHR_win32_keyed_mutex 的双端键控互斥交接与
 *               取得超时的收尾，以及经 D3DKMT 读取两级私有数据、键控互斥同步对象类别、释放时私有数据与
 *               KMT 全局句柄偏移的事实记录项 km_fact、km_fact2、km_kmt_fact，以及持有方遗弃之后取得交回的
 *               FenceValue 的事实记录项 km_abandon_fact。
 *   -ext d3d12  D3D12 共享堆、纹理与栅栏导入 Vulkan，Vulkan 导出缓冲内存与 BC1、sRGB 图像给 D3D12 打开，
 *               并记录 D3D12 栅栏按两种 NoGPUAccess 标志打开的事实。
 *   -ext vk     两个 Vulkan 进程共享 NT/KMT/命名内存、时间线信号量与栅栏。
 *   三组另有外部内存矩阵的格子（x_ 开头）：Vulkan 导出的各类图像（小格式、交错、多级多层、带渲染目标、
 *               CPU 可见、KMT、按名字）交 D3D12、D3D11 或另一个 Vulkan 进程读回，D3D12 堆、提交缓冲与
 *               D3D11On12 纹理导入 Vulkan，导入内存的类型位，4 GiB 以上的导出，反向导入与多采样渲染到单采样的查询。
 *   三组另有同步矩阵的格子（s_ 开头）：40 个时间线与主机信号小于已排队值、D3D12 与 D3D11 栅栏、栅栏的 KMT 与
 *               按名字、信号量按名字、句柄继承、带名字撞名、键控互斥的跨进程、两条队列、全成或全不成与持有方
 *               退出，以及二值信号量 Win32 句柄的查询。由 D3D 一侧建对象的子进程经一块继承的共享内存交出句柄。
 *   -ext all    依次执行 d3d11、d3d12、vk 三组并汇总输出一条 RESULT 末行。
 *
 * 结果行：每个判定项一行 TEST <名字> PASS|FAIL|SKIP|PARTIAL；属于"方向 × 对象或格式 × 句柄 × 同步"矩阵的
 * 判定项另写一行 CELL <方向> <对象> <句柄> <同步> <结果> reason=<原因>。SKIP 只用于按规范不报告、且已核过
 * 查询确实不报的格子（行内写 query=）；其余子项跳过整项记 PARTIAL，单独计数，不计入 pass。末行
 *   RESULT pass=<p> fail=<f> partial=<n> exit=<码> ...，fail 与 partial 都为 0 时退出码为 0。
 * 每个导出用例写入后先在 Vulkan 一侧读回（vk_self=），一致才交对方读回（d3d_readback=，Vulkan 之间是
 * peer_readback=）。探针不替驱动补位：不改句柄的继承标志，期望值按规范与驱动的设计写。
 *
 * D3DKMT 调用方式：vkinterop.exe 不链接 gdi32.lib，导入表固定为 10 个系统与运行库 DLL。
 * 因此本文件仅包含 SDK 的 <d3dkmthk.h> 获取结构体与函数指针类型，所有 D3DKMT 入口均在运行时经
 * GetModuleHandleA("gdi32.dll")（未加载时调用 LoadLibraryA("gdi32.dll")）与 GetProcAddress 解析。
 *
 * 私有数据结构来源：只读包含 ../../../driver/rk3588gpu_wddm.h，直接使用 RKG_SURF_PRIV 与
 * RKG_ALLOC_PRIV2 的唯一定义，不重复定义第二份结构布局。
 */
#ifndef VKINTEROP_EXT_H
#define VKINTEROP_EXT_H

#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 依赖 NTSTATUS，windows.h 默认不提供该类型定义 */
#endif
#include <d3dkmthk.h>
#include <d3d12.h>
#include <d3d11on12.h>
#include <d3d11_4.h> /* ID3D11Device5::CreateFence 与 ID3D11Fence：D3D11 共享栅栏一格 */
#include <stdarg.h>
#include "../../../driver/rk3588gpu_wddm.h"

enum {
   VKI_EXT_NONE = 0,
   VKI_EXT_D3D11 = 1,
   VKI_EXT_D3D12 = 2,
   VKI_EXT_VK = 3,
   VKI_EXT_ALL = 4,
};

static int g_ext_mode = VKI_EXT_NONE;
static const char *g_vki_active_group = "d3d11";

/* 各组复用同一套辅助函数；日志仍保持 VKI-EXT <组> 前缀，避免 D3D12 的错误误记到 d3d11 组。
 * 探针自己的行全部写标准输出、每次写完即 fflush；驱动的 MESA: 行写标准错误，开发板上两路分开存，
 * 探针行不会被驱动行插断。 */
static int
vki_ext_group_printf(const char *fmt, ...)
{
   int n = printf("VKI-EXT %s ", g_vki_active_group);
   va_list ap;
   va_start(ap, fmt);
   n += vprintf(fmt, ap);
   va_end(ap);
   fflush(stdout);
   return n;
}

static int
vki_ext_parse_arg(const char *arg)
{
   if (strcmp(arg, "d3d11") == 0) {
      g_ext_mode = VKI_EXT_D3D11;
      return 1;
   }
   if (strcmp(arg, "d3d12") == 0) {
      g_ext_mode = VKI_EXT_D3D12;
      return 1;
   }
   if (strcmp(arg, "vk") == 0) {
      g_ext_mode = VKI_EXT_VK;
      return 1;
   }
   if (strcmp(arg, "all") == 0) {
      g_ext_mode = VKI_EXT_ALL;
      return 1;
   }
   return 0;
}

/* ---- 结果行：TEST 行与按格子的 CELL 行 ------------------------------------------------------------------------- */
/* 一个格子是"方向 × 对象或格式 × 句柄 × 同步"。判定项按名字查这张表，查到时在 TEST 行之后另写一行
 *   CELL <方向> <对象> <句柄> <同步> PASS|FAIL|SKIP|PARTIAL reason=<原因>
 * 名字以 prefix 结尾的星号匹配前缀，对象取名字去掉前缀之后的部分（格式扫描的 fmt_<格式>）。事实记录项
 * （km_fact 一类）不是格子，不写 CELL 行。 */
struct vki_ext_cell {
   const char *name;
   const char *dir;
   const char *obj;
   const char *handle;
   const char *sync;
};

static const struct vki_ext_cell g_vki_cells[] = {
   {"kmt_import", "d3d11_to_vk", "b8g8r8a8_256", "d3d11_texture_kmt", "none"},
   {"optimal_import", "d3d11_to_vk", "b8g8r8a8_256_optimal", "d3d11_texture_kmt", "none"},
   {"fmt_*", "d3d11_to_vk", NULL, "d3d11_texture", "none"},
   {"bc_optimal_import", "d3d11_to_vk", "bc1_bc7", "d3d11_texture", "none"},
   {"vk_export_image_to_d3d11", "vk_to_d3d11", "r8g8b8a8", "opaque_win32", "none"},
   {"keyed_mutex_nt", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture", "keyed_mutex"},
   {"keyed_mutex_kmt", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture_kmt", "keyed_mutex"},
   {"keyed_mutex_timeout", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture", "keyed_mutex_timeout"},
   {"d3d12_heap", "d3d12_to_vk", "buffer", "d3d12_heap", "none"},
   {"d3d12_tex", "d3d12_to_vk", "texture", "d3d12_resource", "none"},
   {"d3d12_fence", "d3d12_vk", "fence", "d3d12_fence", "timeline"},
   {"vk_export_to_d3d12", "vk_to_d3d12", "buffer", "opaque_win32", "none"},
   {"vk_export_image_to_d3d12", "vk_to_d3d12", "bc1_srgb", "opaque_win32", "none"},
   {"vk_mem_nt", "vk_to_vk", "buffer", "opaque_win32", "none"},
   {"vk_mem_kmt", "vk_to_vk", "buffer", "opaque_win32_kmt", "none"},
   {"vk_mem_name", "vk_to_vk", "buffer", "opaque_win32_name", "none"},
   {"vk_timeline", "vk_to_vk", "semaphore", "opaque_win32", "timeline"},
   {"vk_fence", "vk_to_vk", "fence", "opaque_win32", "fence"},
   {"x_d3d12_rgba8", "vk_to_d3d12", "r8g8b8a8_unorm", "opaque_win32", "none"},
   {"x_d3d12_small_formats", "vk_to_d3d12", "r8_r8g8_r16g16f", "opaque_win32", "none"},
   {"x_d3d12_interleaved", "vk_to_d3d12", "r8g8b8a8_storage", "opaque_win32", "none"},
   {"x_d3d12_mips_layers", "vk_to_d3d12", "mips7_layers4", "opaque_win32", "none"},
   {"x_d3d12_color_attachment", "vk_to_d3d12", "r8g8b8a8_color_attachment", "opaque_win32", "none"},
   {"x_d3d12_host_visible", "vk_to_d3d12", "r8g8b8a8_host_visible", "opaque_win32", "none"},
   {"x_d3d12_kmt", "vk_to_d3d12", "r8g8b8a8_unorm", "opaque_win32_kmt", "none"},
   {"x_d3d12_heap_image", "d3d12_to_vk", "placed_linear_image", "d3d12_heap", "none"},
   {"x_d3d12_committed_buffer", "d3d12_to_vk", "buffer", "d3d12_resource", "none"},
   {"x_d3d12_memory_type_bits", "d3d12_to_vk", "heap", "d3d12_heap", "none"},
   {"x_d3d11on12_texture", "d3d11_to_vk", "r8g8b8a8_d3d11on12", "d3d11_texture", "none"},
   {"x_d3d12_by_name", "vk_to_d3d12", "buffer", "opaque_win32_name", "none"},
   {"x_d3d12_over_4gib", "vk_to_d3d12", "heap_4gib_plus_64kib", "opaque_win32", "none"},
   {"x_import_reverse", "to_vk", "invalid_mismatched_closed", "mixed", "none"},
   {"x_d3d11_mips_layers", "vk_to_d3d11", "mips7_layers4", "opaque_win32", "none"},
   {"x_d3d11_host_visible", "vk_to_d3d11", "r8g8b8a8_host_visible", "opaque_win32", "none"},
   {"x_d3d11_kmt", "vk_to_d3d11", "r8g8b8a8_unorm", "opaque_win32_kmt", "none"},
   {"x_d3d11_by_name", "vk_to_d3d11", "r8g8b8a8_unorm", "opaque_win32_name", "none"},
   {"x_d3d11_msrtss", "query", "r8g8b8a8_msrtss", "d3d11_texture", "none"},
   {"x_vk_depth_planar", "vk_to_vk", "d32_d24s8_nv12", "opaque_win32", "none"},
   {"x_vk_images", "vk_to_vk", "optimal_interleaved_linear", "opaque_win32", "none"},
   {"s_timeline_40", "vk_local", "timeline_x40", "opaque_win32", "timeline"},
   {"s_host_vs_queue", "vk_local", "timeline", "opaque_win32", "timeline"},
   {"s_d3d12_fence_xproc", "d3d12_vk", "fence_cross_process", "d3d12_fence", "timeline"},
   {"s_d3d11_fence", "d3d11_vk", "fence", "d3d11_fence", "timeline"},
   {"s_fence_kmt_name", "vk_to_vk", "fence", "opaque_win32_kmt_name", "fence"},
   {"s_sem_name", "vk_to_vk", "semaphore", "opaque_win32_name", "timeline"},
   {"s_inherit", "vk_to_vk", "semaphore_fence_memory", "opaque_win32_inherit", "mixed"},
   {"s_name_collision", "vk_local", "semaphore", "opaque_win32_name", "timeline"},
   {"s_km_xproc", "d3d11_vk", "b8g8r8a8_256_cross_process", "d3d11_texture", "keyed_mutex"},
   {"s_km_two_queues", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture", "keyed_mutex_two_queues"},
   {"s_km_all_or_none", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture", "keyed_mutex_all_or_none"},
   {"s_km_holder_exit", "d3d11_vk", "b8g8r8a8_256", "d3d11_texture", "keyed_mutex_holder_exit"},
   {"s_binary_query", "query", "binary_semaphore", "opaque_win32", "binary"},
};

static void
vki_ext_cell_line(const char *name, const char *result, const char *reason)
{
   for (size_t i = 0; i < sizeof(g_vki_cells) / sizeof(g_vki_cells[0]); i++) {
      const struct vki_ext_cell *c = &g_vki_cells[i];
      const size_t n = strlen(c->name);
      const char *obj = c->obj;
      if (n > 0 && c->name[n - 1] == '*') {
         if (strncmp(name, c->name, n - 1) != 0) continue;
         obj = name + n - 1;
      } else if (strcmp(name, c->name) != 0) {
         continue;
      }
      printf("CELL %s %s %s %s %s reason=%s\n", c->dir, obj, c->handle, c->sync, result,
             reason != NULL && reason[0] != '\0' ? reason : "-");
      return;
   }
}

static void
vki_ext_pass(const char *name)
{
   ++g_pass;
   printf("TEST %-22s PASS\n", name);
   vki_ext_cell_line(name, "PASS", NULL);
   fflush(stdout);
}

static void
vki_ext_fail(const char *name, const char *detail)
{
   ++g_fail;
   if (detail != NULL && detail[0] != '\0') {
      printf("TEST %-22s FAIL %s\n", name, detail);
   } else {
      printf("TEST %-22s FAIL\n", name);
   }
   vki_ext_cell_line(name, "FAIL", detail);
   fflush(stdout);
}

/* SKIP 只用于"按规范条款不报告、且已核过查询确实不报"的格子：query 写出核过的查询结果（例如
 * externalMemoryFeatures=0x0，或设备扩展表里没有该扩展），不能为空。其余跳过记 PARTIAL。 */
static void
vki_ext_skip(const char *name, const char *reason, const char *query)
{
   printf("TEST %-22s SKIP reason=%s query=%s\n", name, reason, query);
   vki_ext_cell_line(name, "SKIP", reason);
   fflush(stdout);
}

/* 整项没有失败，但有子项（或整项）跳过而没有规范依据：不计入 pass，单独计数，RESULT 行写 partial=。 */
static void
vki_ext_partial(const char *name, const char *reason)
{
   ++g_partial;
   printf("TEST %-22s PARTIAL reason=%s\n", name, reason);
   vki_ext_cell_line(name, "PARTIAL", reason);
   fflush(stdout);
}

/* ---- D3DKMT 动态入口与辅助层 -------------------------------------------------------------------------------- */
struct vki_kmt {
   PFND3DKMT_OPENADAPTERFROMLUID OpenAdapterFromLuid;
   PFND3DKMT_CLOSEADAPTER CloseAdapter;
   PFND3DKMT_CREATEDEVICE CreateDevice;
   PFND3DKMT_DESTROYDEVICE DestroyDevice;
   PFND3DKMT_QUERYRESOURCEINFOFROMNTHANDLE QueryResourceInfoFromNtHandle;
   PFND3DKMT_OPENRESOURCEFROMNTHANDLE OpenResourceFromNtHandle;
   PFND3DKMT_QUERYRESOURCEINFO QueryResourceInfo;
   PFND3DKMT_OPENRESOURCE2 OpenResource2;
   PFND3DKMT_ACQUIREKEYEDMUTEX2 AcquireKeyedMutex2;
   PFND3DKMT_RELEASEKEYEDMUTEX2 ReleaseKeyedMutex2;
   PFND3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU SignalSynchronizationObjectFromCpu;
   PFND3DKMT_DESTROYALLOCATION2 DestroyAllocation2;
   PFND3DKMT_DESTROYKEYEDMUTEX DestroyKeyedMutex;
   PFND3DKMT_DESTROYSYNCHRONIZATIONOBJECT DestroySynchronizationObject;
   PFND3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 OpenSyncObjectFromNtHandle2;
   PFND3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU WaitForSynchronizationObjectFromCpu;
   PFND3DKMT_OPENKEYEDMUTEX2 OpenKeyedMutex2;
   PFND3DKMT_OPENSYNCHRONIZATIONOBJECT OpenSynchronizationObject;
   D3DKMT_HANDLE hadapter;
   D3DKMT_HANDLE hdevice;
   int ready;
};

static struct vki_kmt g_vki_kmt;

static int
vki_kmt_init(LUID luid)
{
   memset(&g_vki_kmt, 0, sizeof(g_vki_kmt));
   HMODULE gdi = GetModuleHandleA("gdi32.dll");
   if (gdi == NULL) {
      gdi = LoadLibraryA("gdi32.dll");
   }
   if (gdi == NULL) {
      vki_ext_group_printf("kmt_init gdi32=null gle=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   const char *missing = NULL;
#define VKI_LOAD_KMT(field, sym)                                                                                       \
   do {                                                                                                                \
      g_vki_kmt.field = (PFND3DKMT_##sym)(void *)GetProcAddress(gdi, "D3DKMT" #field);                                 \
      if (g_vki_kmt.field == NULL && missing == NULL)                                                                  \
         missing = "D3DKMT" #field;                                                                                    \
   } while (0)
   VKI_LOAD_KMT(OpenAdapterFromLuid, OPENADAPTERFROMLUID);
   VKI_LOAD_KMT(CloseAdapter, CLOSEADAPTER);
   VKI_LOAD_KMT(CreateDevice, CREATEDEVICE);
   VKI_LOAD_KMT(DestroyDevice, DESTROYDEVICE);
   VKI_LOAD_KMT(QueryResourceInfoFromNtHandle, QUERYRESOURCEINFOFROMNTHANDLE);
   VKI_LOAD_KMT(OpenResourceFromNtHandle, OPENRESOURCEFROMNTHANDLE);
   VKI_LOAD_KMT(QueryResourceInfo, QUERYRESOURCEINFO);
   VKI_LOAD_KMT(OpenResource2, OPENRESOURCE2);
   VKI_LOAD_KMT(AcquireKeyedMutex2, ACQUIREKEYEDMUTEX2);
   VKI_LOAD_KMT(ReleaseKeyedMutex2, RELEASEKEYEDMUTEX2);
   VKI_LOAD_KMT(SignalSynchronizationObjectFromCpu, SIGNALSYNCHRONIZATIONOBJECTFROMCPU);
   VKI_LOAD_KMT(DestroyAllocation2, DESTROYALLOCATION2);
   VKI_LOAD_KMT(DestroyKeyedMutex, DESTROYKEYEDMUTEX);
   VKI_LOAD_KMT(DestroySynchronizationObject, DESTROYSYNCHRONIZATIONOBJECT);
#undef VKI_LOAD_KMT
   g_vki_kmt.OpenSyncObjectFromNtHandle2 = (PFND3DKMT_OPENSYNCOBJECTFROMNTHANDLE2)(void *)GetProcAddress(
      gdi, "D3DKMTOpenSyncObjectFromNtHandle2");
   /* 下面三个入口只服务取事实的子项：缺少时对应读数记 n/a，其余子项正常执行，不使整个 KMT 层失效。 */
   g_vki_kmt.WaitForSynchronizationObjectFromCpu = (PFND3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU)(void *)
      GetProcAddress(gdi, "D3DKMTWaitForSynchronizationObjectFromCpu");
   g_vki_kmt.OpenKeyedMutex2 = (PFND3DKMT_OPENKEYEDMUTEX2)(void *)GetProcAddress(gdi, "D3DKMTOpenKeyedMutex2");
   g_vki_kmt.OpenSynchronizationObject =
      (PFND3DKMT_OPENSYNCHRONIZATIONOBJECT)(void *)GetProcAddress(gdi, "D3DKMTOpenSynchronizationObject");

   if (missing != NULL) {
      vki_ext_group_printf("kmt_init missing=%s\n", missing);
      return 0;
   }

   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   NTSTATUS nt = g_vki_kmt.OpenAdapterFromLuid(&oa);
   if (nt != 0 || oa.hAdapter == 0) {
      vki_ext_group_printf("kmt_init OpenAdapterFromLuid=0x%08lx\n", (unsigned long)nt);
      return 0;
   }
   g_vki_kmt.hadapter = oa.hAdapter;

   D3DKMT_CREATEDEVICE cd;
   memset(&cd, 0, sizeof(cd));
   cd.hAdapter = g_vki_kmt.hadapter;
   nt = g_vki_kmt.CreateDevice(&cd);
   if (nt != 0 || cd.hDevice == 0) {
      vki_ext_group_printf("kmt_init CreateDevice=0x%08lx\n", (unsigned long)nt);
      D3DKMT_CLOSEADAPTER ca = {.hAdapter = g_vki_kmt.hadapter};
      g_vki_kmt.CloseAdapter(&ca);
      g_vki_kmt.hadapter = 0;
      return 0;
   }
   g_vki_kmt.hdevice = cd.hDevice;
   g_vki_kmt.ready = 1;
   vki_ext_group_printf("kmt_init ok hAdapter=0x%x hDevice=0x%x\n", (unsigned)g_vki_kmt.hadapter,
          (unsigned)g_vki_kmt.hdevice);
   return 1;
}

static void
vki_kmt_close_opened(D3DKMT_HANDLE hres, D3DKMT_HANDLE hkm, D3DKMT_HANDLE hsync)
{
   if (!g_vki_kmt.ready) {
      return;
   }
   if (hkm != 0 && g_vki_kmt.DestroyKeyedMutex != NULL) {
      D3DKMT_DESTROYKEYEDMUTEX dkm = {.hKeyedMutex = hkm};
      (void)g_vki_kmt.DestroyKeyedMutex(&dkm);
   }
   if (hsync != 0 && g_vki_kmt.DestroySynchronizationObject != NULL) {
      D3DKMT_DESTROYSYNCHRONIZATIONOBJECT dso = {.hSyncObject = hsync};
      (void)g_vki_kmt.DestroySynchronizationObject(&dso);
   }
   if (hres != 0 && g_vki_kmt.DestroyAllocation2 != NULL) {
      D3DKMT_DESTROYALLOCATION2 da;
      memset(&da, 0, sizeof(da));
      da.hDevice = g_vki_kmt.hdevice;
      da.hResource = hres;
      (void)g_vki_kmt.DestroyAllocation2(&da);
   }
}

static void
vki_kmt_finish(void)
{
   if (g_vki_kmt.hdevice != 0 && g_vki_kmt.DestroyDevice != NULL) {
      D3DKMT_DESTROYDEVICE dd = {.hDevice = g_vki_kmt.hdevice};
      (void)g_vki_kmt.DestroyDevice(&dd);
      g_vki_kmt.hdevice = 0;
   }
   if (g_vki_kmt.hadapter != 0 && g_vki_kmt.CloseAdapter != NULL) {
      D3DKMT_CLOSEADAPTER ca = {.hAdapter = g_vki_kmt.hadapter};
      (void)g_vki_kmt.CloseAdapter(&ca);
      g_vki_kmt.hadapter = 0;
   }
   g_vki_kmt.ready = 0;
}

/* 输出打开资源后读到的两级私有数据摘要：资源级 RKG_SURF_PRIV 头部与分配级 RKG_ALLOC_PRIV2 */
static void
vki_kmt_print_priv(const char *test_name, const void *res_buf, UINT res_len, const D3DDDI_OPENALLOCATIONINFO2 *oi,
                   const void *tot_buf, UINT tot_buf_len, UINT tot_written)
{
   vki_ext_group_printf("test=%s priv res_bytes=%u tot_written=%u", test_name, (unsigned)res_len,
          (unsigned)tot_written);
   if (res_buf != NULL && res_len >= sizeof(RKG_SURF_PRIV)) {
      RKG_SURF_PRIV sp;
      memcpy(&sp, res_buf, sizeof(sp));
      printf(" surf_magic=0x%08x surf_ver=%u surf_flags=0x%x width=%u height=%u pitch=%u format=%u"
             " bind=0x%x misc=0x%x mips=%u array=%u samples=%u modifier=0x%llx",
             (unsigned)sp.Magic, (unsigned)sp.Version, (unsigned)sp.Flags, (unsigned)sp.Width, (unsigned)sp.Height,
             (unsigned)sp.Pitch, (unsigned)sp.Format, (unsigned)sp.BindFlags, (unsigned)sp.MiscFlags,
             (unsigned)sp.MipLevels, (unsigned)sp.ArraySize, (unsigned)sp.SampleCount,
             (unsigned long long)sp.Modifier);
   } else {
      printf(" surf_head=short");
   }

   const uint8_t *ap_ptr = NULL;
   UINT ap_len = 0;
   if (oi != NULL && tot_buf != NULL) {
      const uintptr_t p = (uintptr_t)oi->pPrivateDriverData;
      const uintptr_t lo = (uintptr_t)tot_buf;
      const uintptr_t hi = lo + tot_buf_len;
      if (p != 0 && oi->PrivateDriverDataSize >= sizeof(RKG_ALLOC_PRIV2) && p >= lo && p <= hi &&
          oi->PrivateDriverDataSize <= hi - p) {
         ap_ptr = (const uint8_t *)p;
         ap_len = oi->PrivateDriverDataSize;
      } else if (tot_written >= sizeof(RKG_ALLOC_PRIV2) && tot_buf_len >= sizeof(RKG_ALLOC_PRIV2)) {
         ap_ptr = (const uint8_t *)tot_buf;
         ap_len = tot_written < tot_buf_len ? tot_written : tot_buf_len;
      }
   }
   if (ap_ptr != NULL && ap_len >= sizeof(RKG_ALLOC_PRIV2)) {
      RKG_ALLOC_PRIV2 ap;
      memcpy(&ap, ap_ptr, sizeof(ap));
      printf(" alloc_magic=0x%08x alloc_ver=%u alloc_flags=0x%x alloc_size=%llu alloc_align=%u",
             (unsigned)ap.Base.Magic, (unsigned)ap.Base.Version, (unsigned)ap.Base.Flags, (unsigned long long)ap.Size,
             (unsigned)ap.Alignment);
   } else {
      printf(" alloc_priv=short(%u)", oi != NULL ? (unsigned)oi->PrivateDriverDataSize : 0u);
   }
   if (strcmp(g_vki_active_group, "d3d12") == 0) {
      if (res_buf != NULL && res_len >= 200) {
         /* 56 字节共享头之后是 144 字节描述块；按只读契约的偏移取 version、flags 与 modifier。 */
         const uint8_t *desc = (const uint8_t *)res_buf + 56;
         uint16_t version;
         uint32_t flags;
         uint64_t modifier;
         memcpy(&version, desc + 4, sizeof(version));
         memcpy(&flags, desc + 8, sizeof(flags));
         memcpy(&modifier, desc + 96, sizeof(modifier));
         printf(" desc_version=%u desc_flags=0x%x desc_modifier=0x%llx", (unsigned)version, (unsigned)flags,
                (unsigned long long)modifier);
      } else {
         printf(" desc=unavailable");
      }
   }
   printf("\n");
}

/* 运行时私有数据按双字原样打出（与 km_kmt_fact 同一写法）：D3D12 自建的共享堆与提交纹理、本驱动导出的分配
 * 各打一行，供与驱动按反汇编写的 280 字节逐双字比对。D3D12 运行时的格式没有文档，这一行是比对的依据 */
static void
vki_kmt_print_rt_dwords(const char *test_name, const void *rt, UINT size)
{
   char line[4096];
   size_t n = 0;
   const UINT words = size / 4u;
   line[0] = '\0';
   for (UINT i = 0; i < words && n + 10 < sizeof(line); i++) {
      uint32_t v;
      memcpy(&v, (const uint8_t *)rt + 4u * i, sizeof(v));
      n += (size_t)snprintf(line + n, sizeof(line) - n, " %08x", (unsigned)v);
   }
   vki_ext_group_printf("test=%s rt_bytes=%u dwords=%s\n", test_name, (unsigned)size, rt != NULL ? line : " none");
}

/* 经全局句柄查询并打开一次共享资源，记录 NumAllocations、两级私有数据长度与头部内容，随后关闭本设备打开的句柄 */
static void
vki_kmt_inspect_global(const char *test_name, D3DKMT_HANDLE hglobal)
{
   if (!g_vki_kmt.ready) {
      vki_ext_group_printf("test=%s kmt_query=skipped_no_kmt_dev\n", test_name);
      return;
   }
   D3DKMT_QUERYRESOURCEINFO qr;
   memset(&qr, 0, sizeof(qr));
   qr.hDevice = g_vki_kmt.hdevice;
   qr.hGlobalShare = hglobal;
   NTSTATUS qnt = g_vki_kmt.QueryResourceInfo(&qr);
   vki_ext_group_printf("test=%s kmt_global=0x%x query_nt=0x%08lx NumAllocations=%u res_priv_bytes=%u"
          " tot_priv_bytes=%u rt_priv_bytes=%u\n",
          test_name, (unsigned)hglobal, (unsigned long)qnt, (unsigned)qr.NumAllocations,
          (unsigned)qr.ResourcePrivateDriverDataSize, (unsigned)qr.TotalPrivateDriverDataSize,
          (unsigned)qr.PrivateRuntimeDataSize);
   if (qnt != 0 || qr.NumAllocations == 0 || qr.NumAllocations > 16) {
      return;
   }

   D3DDDI_OPENALLOCATIONINFO2 *oi = calloc(qr.NumAllocations, sizeof(*oi));
   void *rt_buf = qr.PrivateRuntimeDataSize ? calloc(1, qr.PrivateRuntimeDataSize) : NULL;
   void *res_buf = qr.ResourcePrivateDriverDataSize ? calloc(1, qr.ResourcePrivateDriverDataSize) : NULL;
   void *tot_buf = qr.TotalPrivateDriverDataSize ? calloc(1, qr.TotalPrivateDriverDataSize) : NULL;
   if (oi != NULL && (!qr.PrivateRuntimeDataSize || rt_buf != NULL) &&
       (!qr.ResourcePrivateDriverDataSize || res_buf != NULL) &&
       (!qr.TotalPrivateDriverDataSize || tot_buf != NULL)) {
      D3DKMT_OPENRESOURCE orr;
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_vki_kmt.hdevice;
      orr.hGlobalShare = hglobal;
      orr.NumAllocations = qr.NumAllocations;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = qr.PrivateRuntimeDataSize;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = qr.ResourcePrivateDriverDataSize;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = qr.TotalPrivateDriverDataSize;
      const UINT tot_in = orr.TotalPrivateDriverDataBufferSize;
      const NTSTATUS ont = g_vki_kmt.OpenResource2(&orr);
      vki_ext_group_printf("test=%s open2_nt=0x%08lx hResource=0x%x hAllocation=0x%x\n", test_name, (unsigned long)ont,
             (unsigned)orr.hResource, (unsigned)oi[0].hAllocation);
      if (ont == 0) {
         vki_kmt_print_priv(test_name, res_buf, qr.ResourcePrivateDriverDataSize, &oi[0], tot_buf, tot_in,
                            orr.TotalPrivateDriverDataBufferSize);
         vki_kmt_close_opened(orr.hResource, 0, 0);
      }
   } else {
      vki_ext_group_printf("test=%s open2_nt=n/a reason=out_of_memory\n", test_name);
   }
   free(tot_buf);
   free(res_buf);
   free(rt_buf);
   free(oi);
}

/* 资源级私有数据的总长：56 字节共享头加 144 字节描述块 */
#define VKI_SHARED_PRIV_BYTES 200u

/* 经 NT 句柄查询并打开一次共享资源，记录 NumAllocations、两级私有数据长度与头部各字段，随后关闭本设备打开的句柄。
 * priv_out 不为空时（VKI_SHARED_PRIV_BYTES 字节），带描述块的资源级私有数据原样拷出，供调用方核对描述块的字段 */
static int
vki_kmt_inspect_nt_priv(const char *test_name, HANDLE hnt, unsigned char *priv_out)
{
   int desc_ok = 0;
   if (!g_vki_kmt.ready) {
      vki_ext_group_printf("test=%s kmt_nt_query=skipped_no_kmt_dev\n", test_name);
      return 0;
   }
   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE qr;
   memset(&qr, 0, sizeof(qr));
   qr.hDevice = g_vki_kmt.hdevice;
   qr.hNtHandle = hnt;
   NTSTATUS qnt = g_vki_kmt.QueryResourceInfoFromNtHandle(&qr);
   vki_ext_group_printf("test=%s query_nt=0x%08lx NumAllocations=%u res_priv_bytes=%u tot_priv_bytes=%u"
          " rt_priv_bytes=%u\n",
          test_name, (unsigned long)qnt, (unsigned)qr.NumAllocations, (unsigned)qr.ResourcePrivateDriverDataSize,
          (unsigned)qr.TotalPrivateDriverDataSize, (unsigned)qr.PrivateRuntimeDataSize);
   if (qnt != 0 || qr.NumAllocations == 0 || qr.NumAllocations > 16) {
      return 0;
   }

   D3DDDI_OPENALLOCATIONINFO2 *oi = calloc(qr.NumAllocations, sizeof(*oi));
   void *rt_buf = qr.PrivateRuntimeDataSize ? calloc(1, qr.PrivateRuntimeDataSize) : NULL;
   void *res_buf = qr.ResourcePrivateDriverDataSize ? calloc(1, qr.ResourcePrivateDriverDataSize) : NULL;
   void *tot_buf = qr.TotalPrivateDriverDataSize ? calloc(1, qr.TotalPrivateDriverDataSize) : NULL;
   if (oi != NULL && (!qr.PrivateRuntimeDataSize || rt_buf != NULL) &&
       (!qr.ResourcePrivateDriverDataSize || res_buf != NULL) &&
       (!qr.TotalPrivateDriverDataSize || tot_buf != NULL)) {
      D3DKMT_OPENRESOURCEFROMNTHANDLE orr;
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_vki_kmt.hdevice;
      orr.hNtHandle = hnt;
      orr.NumAllocations = qr.NumAllocations;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = qr.PrivateRuntimeDataSize;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = qr.ResourcePrivateDriverDataSize;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = qr.TotalPrivateDriverDataSize;
      const UINT tot_in = orr.TotalPrivateDriverDataBufferSize;
      const NTSTATUS ont = g_vki_kmt.OpenResourceFromNtHandle(&orr);
      vki_ext_group_printf("test=%s open_nt=0x%08lx hResource=0x%x hAllocation=0x%x hKeyedMutex=0x%x"
             " hSyncObject=0x%x\n",
             test_name, (unsigned long)ont, (unsigned)orr.hResource, (unsigned)oi[0].hAllocation,
             (unsigned)orr.hKeyedMutex, (unsigned)orr.hSyncObject);
      if (ont == 0) {
         vki_kmt_print_priv(test_name, res_buf, qr.ResourcePrivateDriverDataSize, &oi[0], tot_buf, tot_in,
                            orr.TotalPrivateDriverDataBufferSize);
         vki_kmt_print_rt_dwords(test_name, rt_buf, qr.PrivateRuntimeDataSize);
         if (res_buf != NULL && qr.ResourcePrivateDriverDataSize >= 200) {
            uint32_t magic = 0;
            memcpy(&magic, (const uint8_t *)res_buf + 56, sizeof(magic));
            desc_ok = magic == 0x44313253u;
            if (desc_ok && priv_out != NULL) memcpy(priv_out, res_buf, VKI_SHARED_PRIV_BYTES);
         }
         vki_kmt_close_opened(orr.hResource, orr.hKeyedMutex, orr.hSyncObject);
      }
   } else {
      vki_ext_group_printf("test=%s open_nt=n/a reason=out_of_memory\n", test_name);
   }
   free(tot_buf);
   free(res_buf);
   free(rt_buf);
   free(oi);
   return desc_ok;
}

static int
vki_kmt_inspect_nt(const char *test_name, HANDLE hnt)
{
   return vki_kmt_inspect_nt_priv(test_name, hnt, NULL);
}

/* ---- D3D11 与 Vulkan 公共设备准备 -------------------------------------------------------------------------- */
static int g_ext_has_keyed_mutex;
/* 键控互斥取得超时的那次提交之后不拆除 D3D11 与 Vulkan 设备：独立显卡的驱动在这之后销毁设备会一直阻塞。 */
static int g_ext_skip_teardown;
static int g_ext_has_semaphore_win32;
static int g_ext_has_fence_win32;
static int g_ext_has_timeline;
/* 设备报告 VK_EXT_multisampled_render_to_single_sampled 时为 1：查询带 MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED 建图标志的
 * 组合以它为前提 */
static int g_ext_has_msrtss;
/* 键控互斥"取得与释放不在同一条队列"的格子要第二条队列。只在 d3d11 组置 1，其余组照旧只建一条队列。
 * 第二条队列取同一族的第 1 条（族报 queueCount >= 2 时），否则取另一个带图形、计算或传输能力的族的第 0 条
 * （视频队列族要另开视频扩展，不用）；都没有时 g_vki_queue2 为 VK_NULL_HANDLE，g_vki_queue2_why 写查询结果。 */
static int g_vki_want_queue2;
static VkQueue g_vki_queue2;
static uint32_t g_vki_queue2_family;
static char g_vki_queue2_why[96];
/* Vulkan 1.1 核心入口，按设备取；查缓冲的专用分配要求用 */
static PFN_vkGetBufferMemoryRequirements2 p_vkGetBufferMemoryRequirements2;
static PFN_vkGetPhysicalDeviceFeatures2 p_vkGetPhysicalDeviceFeatures2;

/* 新组用到的入口按能力可选加载；缺少外部同步扩展不能影响既有 D3D11 外部内存组。 */
#define VKI_EXT_VK_FUNCS(X)                                                                                            \
   X(vkGetMemoryWin32HandleKHR) X(vkCmdCopyBuffer) X(vkCreateSemaphore) X(vkDestroySemaphore)                         \
   X(vkImportSemaphoreWin32HandleKHR) X(vkGetSemaphoreWin32HandleKHR) X(vkWaitSemaphores) X(vkSignalSemaphore)       \
   X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences) X(vkGetFenceStatus)                       \
   X(vkImportFenceWin32HandleKHR) X(vkGetFenceWin32HandleKHR) X(vkGetSemaphoreCounterValue) X(vkCmdFillBuffer)
#define VKI_EXT_DECLARE(f) static PFN_##f f;
VKI_EXT_VK_FUNCS(VKI_EXT_DECLARE)
#undef VKI_EXT_DECLARE

static int
vki_ext_select_adapter(LUID *luid_out)
{
   memset(luid_out, 0, sizeof(*luid_out));
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&g_factory);
   if (FAILED(hr) || g_factory == NULL) {
      vki_ext_group_printf("init CreateDXGIFactory1=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   /* 与基本两向核对同一选法（vkinterop_adapter.h）：D3D11、D3D12 与 D3DKMT 设备都建在这个 LUID 上，
    * Vulkan 侧再按同一 LUID 选物理设备。 */
   char prefix[64];
   snprintf(prefix, sizeof(prefix), "VKI-EXT %s init ", g_vki_active_group);
   (void)vki_pick_adapter(g_factory, g_warp, prefix, &g_adapt, luid_out, g_adapter, sizeof(g_adapter));
   if (g_adapt == NULL) {
      vki_ext_group_printf("init adapter=none warp=%d\n", g_warp);
      return 0;
   }
   return 1;
}

static int
vki_ext_d3d11_create_device(ID3D11Device **dev_out, ID3D11DeviceContext **ctx_out, D3D_FEATURE_LEVEL *got_out)
{
   const D3D_FEATURE_LEVEL fls[] = {
      D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0};
   HRESULT hr = E_FAIL;
   *dev_out = NULL;
   *ctx_out = NULL;
   *got_out = 0;
   for (int i = 0; i < 4 && *dev_out == NULL; i++) {
      hr = D3D11CreateDevice((IDXGIAdapter *)g_adapt, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1, D3D11_SDK_VERSION,
                             dev_out, got_out, ctx_out);
      if (FAILED(hr)) {
         *dev_out = NULL;
         *ctx_out = NULL;
      }
   }
   return *dev_out != NULL && *ctx_out != NULL;
}

/* 共用 D3D11 设备被运行时移除后只重建设备与立即上下文，适配器、Vulkan 与 D3DKMT 设备保持不动。 */
static void
vki_ext_d3d11_check_removed(const char *test_name)
{
   HRESULT reason = g_d3d != NULL ? g_d3d->lpVtbl->GetDeviceRemovedReason(g_d3d) : DXGI_ERROR_DEVICE_REMOVED;
   if (reason == S_OK) {
      return;
   }
   vki_ext_group_printf("device_removed after=%s reason=0x%08lx\n", test_name, (unsigned long)reason);
   if (g_ctx != NULL) {
      g_ctx->lpVtbl->Release(g_ctx);
      g_ctx = NULL;
   }
   if (g_d3d != NULL) {
      g_d3d->lpVtbl->Release(g_d3d);
      g_d3d = NULL;
   }
   D3D_FEATURE_LEVEL got = 0;
   if (!vki_ext_d3d11_create_device(&g_d3d, &g_ctx, &got)) {
      vki_ext_group_printf("device_recreate after=%s result=failed\n", test_name);
   } else {
      vki_ext_group_printf("device_recreate after=%s result=ok fl=0x%x\n", test_name, (unsigned)got);
   }
}

static int
vki_ext_d3d11_init(LUID *luid_out)
{
   g_step = "ext_d3d11_init";
   if (!vki_ext_select_adapter(luid_out)) {
      return 0;
   }

   D3D_FEATURE_LEVEL got = 0;
   if (!vki_ext_d3d11_create_device(&g_d3d, &g_ctx, &got)) {
      vki_ext_group_printf("init D3D11CreateDevice=failed\n");
      return 0;
   }
   vki_ext_group_printf("init adapter=\"%s\" luid=0x%08lx:%08lx fl=0x%x\n", g_adapter,
          (unsigned long)luid_out->HighPart, (unsigned long)luid_out->LowPart, (unsigned)got);
   return 1;
}

static int
vki_ext_vk_init(LUID aluid)
{
   g_step = "ext_vk_init";
   g_ext_has_keyed_mutex = 0;
   g_ext_has_semaphore_win32 = 0;
   g_ext_has_fence_win32 = 0;
   g_ext_has_timeline = 0;
   g_ext_has_msrtss = 0;
   p_vkGetBufferMemoryRequirements2 = NULL;
   p_vkGetPhysicalDeviceFeatures2 = NULL;
   g_lib = LoadLibraryW(L"vulkan-1.dll");
   if (g_lib == NULL) {
      vki_ext_group_printf("init vulkan_dll=missing gle=%lu\n", (unsigned long)GetLastError());
      return 0;
   }
   p_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)(void *)GetProcAddress(g_lib, "vkGetInstanceProcAddr");
   const char *missing = p_vkGetInstanceProcAddr == NULL ? "vkGetInstanceProcAddr" : NULL;
#define VKI_LOAD_G(f)                                                                                                  \
   if (missing == NULL && (f = (PFN_##f)p_vkGetInstanceProcAddr(NULL, #f)) == NULL)                                    \
      missing = #f;
   GLOBAL_FUNCS(VKI_LOAD_G)
#undef VKI_LOAD_G
   if (missing != NULL) {
      vki_ext_group_printf("init vk_global_missing=%s\n", missing);
      return 0;
   }

   uint32_t nie = 0;
   VkExtensionProperties ie[256];
   VkResult r = vkEnumerateInstanceExtensionProperties(NULL, &nie, NULL);
   if (r == VK_SUCCESS) {
      nie = nie < 256 ? nie : 256;
      r = vkEnumerateInstanceExtensionProperties(NULL, &nie, ie);
   }
   if (r != VK_SUCCESS && r != VK_INCOMPLETE) {
      vki_ext_group_printf("init vkEnumerateInstanceExtensionProperties=%s\n", vk_result_str(r));
      return 0;
   }
   const char *iexts[2];
   uint32_t niexts = 0;
   if (has_ext(ie, nie, VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME)) {
      iexts[niexts++] = VK_KHR_EXTERNAL_MEMORY_CAPABILITIES_EXTENSION_NAME;
   }
   if (has_ext(ie, nie, VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
      iexts[niexts++] = VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME;
   }

   const VkApplicationInfo app = {
      .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
      .pApplicationName = "vkinterop",
      .apiVersion = VK_API_VERSION_1_1,
   };
   const VkInstanceCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
      .pApplicationInfo = &app,
      .enabledExtensionCount = niexts,
      .ppEnabledExtensionNames = iexts,
   };
   r = vkCreateInstance(&ici, NULL, &g_inst);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("init vkCreateInstance=%s\n", vk_result_str(r));
      return 0;
   }
#define VKI_LOAD_I(f)                                                                                                  \
   if (missing == NULL && (f = (PFN_##f)p_vkGetInstanceProcAddr(g_inst, #f)) == NULL)                                  \
      missing = #f;
   INSTANCE_FUNCS(VKI_LOAD_I)
#undef VKI_LOAD_I
   if (missing != NULL) {
      vki_ext_group_printf("init vk_instance_missing=%s\n", missing);
      return 0;
   }
   p_vkGetPhysicalDeviceProperties2KHR =
      (PFN_vkGetPhysicalDeviceProperties2KHR)p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceProperties2KHR");
   p_vkGetPhysicalDeviceFeatures2 =
      (PFN_vkGetPhysicalDeviceFeatures2)p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceFeatures2");
   if (p_vkGetPhysicalDeviceFeatures2 == NULL) {
      p_vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2)p_vkGetInstanceProcAddr(
         g_inst, "vkGetPhysicalDeviceFeatures2KHR");
   }
   p_vkGetPhysicalDeviceImageFormatProperties2KHR = (PFN_vkGetPhysicalDeviceImageFormatProperties2KHR)
      p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceImageFormatProperties2KHR");

   VkPhysicalDevice pds[IOP_MAX_LIST];
   uint32_t npd = IOP_MAX_LIST;
   r = vkEnumeratePhysicalDevices(g_inst, &npd, pds);
   if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || npd == 0) {
      vki_ext_group_printf("init vkEnumeratePhysicalDevices=%s count=%u\n", vk_result_str(r), (unsigned)npd);
      return 0;
   }

   uint32_t pick = UINT32_MAX;
   for (uint32_t i = 0; i < npd; i++) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[i], &p);
      int luid_ok = 0;
      if (p_vkGetPhysicalDeviceProperties2KHR != NULL) {
         VkPhysicalDeviceIDProperties idp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
         VkPhysicalDeviceProperties2KHR p2 = {
            .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2_KHR, .pNext = &idp};
         p_vkGetPhysicalDeviceProperties2KHR(pds[i], &p2);
         if (idp.deviceLUIDValid) {
            luid_ok = memcmp(idp.deviceLUID, &aluid, sizeof(LUID)) == 0;
         }
      }
      if (pick == UINT32_MAX && luid_ok) {
         pick = i;
         snprintf(g_vkname, sizeof(g_vkname), "%s", p.deviceName);
         g_vkapi = p.apiVersion;
      }
   }
   if (pick == UINT32_MAX) {
      VkPhysicalDeviceProperties p;
      vkGetPhysicalDeviceProperties(pds[0], &p);
      pick = 0;
      snprintf(g_vkname, sizeof(g_vkname), "%s", p.deviceName);
      g_vkapi = p.apiVersion;
      vki_ext_group_printf("init note=luid_mismatch_fallback_pd0\n");
   }
   g_pd = pds[pick];

   uint32_t ndext = 0;
   vkEnumerateDeviceExtensionProperties(g_pd, NULL, &ndext, NULL);
   VkExtensionProperties dext[512];
   ndext = ndext < 512 ? ndext : 512;
   const VkResult de = vkEnumerateDeviceExtensionProperties(g_pd, NULL, &ndext, dext);
   if (de != VK_SUCCESS && de != VK_INCOMPLETE) {
      ndext = 0;
   }
   const int has_extmem = has_ext(dext, ndext, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME);
   const int has_win32 = has_ext(dext, ndext, VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME);
   const int has_sem = has_ext(dext, ndext, VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME);
   const int has_sem_win32 = has_ext(dext, ndext, VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME);
   const int has_fence = has_ext(dext, ndext, VK_KHR_EXTERNAL_FENCE_EXTENSION_NAME);
   const int has_fence_win32 = has_ext(dext, ndext, VK_KHR_EXTERNAL_FENCE_WIN32_EXTENSION_NAME);
   const int has_timeline_ext = has_ext(dext, ndext, VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME);
   g_ext_has_keyed_mutex = has_ext(dext, ndext, VK_KHR_WIN32_KEYED_MUTEX_EXTENSION_NAME);
   g_ext_has_semaphore_win32 = has_sem && has_sem_win32;
   g_ext_has_fence_win32 = has_fence && has_fence_win32;
   g_ext_has_msrtss = has_ext(dext, ndext, VK_EXT_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_EXTENSION_NAME);
   VkPhysicalDeviceTimelineSemaphoreFeatures timeline = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,
   };
   if ((has_timeline_ext || g_vkapi >= VK_API_VERSION_1_2) && p_vkGetPhysicalDeviceFeatures2 != NULL) {
      VkPhysicalDeviceFeatures2 f2 = {
         .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
         .pNext = &timeline,
      };
      p_vkGetPhysicalDeviceFeatures2(g_pd, &f2);
      g_ext_has_timeline = timeline.timelineSemaphore == VK_TRUE;
   }
   vki_ext_group_printf("init vk=\"%s\" vkapi=%u.%u.%u ext_mem=%d ext_mem_win32=%d keyed_mutex=%d"
                        " ext_sem_win32=%d ext_fence_win32=%d timeline=%d\n",
                        g_vkname, VK_API_VERSION_MAJOR(g_vkapi), VK_API_VERSION_MINOR(g_vkapi),
                        VK_API_VERSION_PATCH(g_vkapi), has_extmem, has_win32, g_ext_has_keyed_mutex,
                        g_ext_has_semaphore_win32, g_ext_has_fence_win32, g_ext_has_timeline);
   if (!has_extmem || !has_win32) {
      vki_ext_group_printf("init vk_ext_missing ext_mem=%d ext_mem_win32=%d\n", has_extmem, has_win32);
      return 0;
   }

   uint32_t total_nqf = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &total_nqf, NULL);
   VkQueueFamilyProperties qfp[IOP_MAX_LIST];
   uint32_t nqf = total_nqf < IOP_MAX_LIST ? total_nqf : IOP_MAX_LIST;
   if (nqf > 0) {
      vkGetPhysicalDeviceQueueFamilyProperties(g_pd, &nqf, qfp);
   }
   g_qfi = UINT32_MAX;
   for (uint32_t i = 0; i < nqf; i++) {
      if (g_qfi == UINT32_MAX && qfp[i].queueCount > 0 && (qfp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT)) {
         g_qfi = i;
      }
   }
   if (g_qfi == UINT32_MAX) {
      for (uint32_t i = 0; i < nqf; i++) {
         if (qfp[i].queueCount > 0) {
            g_qfi = i;
            break;
         }
      }
   }
   if (g_qfi == UINT32_MAX) {
      vki_ext_group_printf("init queue_family=none nqf=%u reason=%s\n", (unsigned)total_nqf,
             total_nqf == 0 ? "no_queue_families" : "all_queue_counts_zero");
      return 0;
   }

   const char *dexts[9];
   uint32_t ndexts = 0;
   dexts[ndexts++] = VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME;
   dexts[ndexts++] = VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME;
   if (g_ext_has_keyed_mutex) {
      dexts[ndexts++] = VK_KHR_WIN32_KEYED_MUTEX_EXTENSION_NAME;
   }
   if (g_ext_has_semaphore_win32) {
      dexts[ndexts++] = VK_KHR_EXTERNAL_SEMAPHORE_EXTENSION_NAME;
      dexts[ndexts++] = VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME;
   }
   if (g_ext_has_fence_win32) {
      dexts[ndexts++] = VK_KHR_EXTERNAL_FENCE_EXTENSION_NAME;
      dexts[ndexts++] = VK_KHR_EXTERNAL_FENCE_WIN32_EXTENSION_NAME;
   }
   if (g_ext_has_timeline && has_timeline_ext) {
      dexts[ndexts++] = VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;
   }
   timeline.timelineSemaphore = g_ext_has_timeline ? VK_TRUE : VK_FALSE;
   const float prio[2] = {1.0f, 1.0f};
   VkDeviceQueueCreateInfo qci[2] = {
      {
         .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
         .queueFamilyIndex = g_qfi,
         .queueCount = 1,
         .pQueuePriorities = prio,
      },
   };
   uint32_t nqci = 1;
   g_vki_queue2 = VK_NULL_HANDLE;
   g_vki_queue2_family = UINT32_MAX;
   snprintf(g_vki_queue2_why, sizeof(g_vki_queue2_why), "not_requested");
   if (g_vki_want_queue2) {
      if (qfp[g_qfi].queueCount >= 2) {
         qci[0].queueCount = 2;
         g_vki_queue2_family = g_qfi;
      } else {
         const VkQueueFlags usable = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT;
         for (uint32_t i = 0; i < nqf && g_vki_queue2_family == UINT32_MAX; i++) {
            if (i != g_qfi && qfp[i].queueCount > 0 && (qfp[i].queueFlags & usable) != 0) g_vki_queue2_family = i;
         }
         if (g_vki_queue2_family != UINT32_MAX) {
            qci[1] = qci[0];
            qci[1].queueFamilyIndex = g_vki_queue2_family;
            nqci = 2;
         }
      }
      snprintf(g_vki_queue2_why, sizeof(g_vki_queue2_why), "queue_families=%u family%u_queue_count=%u",
               (unsigned)nqf, (unsigned)g_qfi, (unsigned)qfp[g_qfi].queueCount);
   }
   const VkDeviceCreateInfo dci = {
      .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .pNext = g_ext_has_timeline ? &timeline : NULL,
      .queueCreateInfoCount = nqci,
      .pQueueCreateInfos = qci,
      .enabledExtensionCount = ndexts,
      .ppEnabledExtensionNames = dexts,
   };
   r = vkCreateDevice(g_pd, &dci, NULL, &g_vk);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("init vkCreateDevice=%s\n", vk_result_str(r));
      return 0;
   }
#define VKI_LOAD_D(f)                                                                                                  \
   if (missing == NULL && (f = (PFN_##f)vkGetDeviceProcAddr(g_vk, #f)) == NULL)                                        \
      missing = #f;
   DEVICE_FUNCS(VKI_LOAD_D)
#undef VKI_LOAD_D
#define VKI_LOAD_OPTIONAL(f) f = (PFN_##f)vkGetDeviceProcAddr(g_vk, #f);
   VKI_EXT_VK_FUNCS(VKI_LOAD_OPTIONAL)
#undef VKI_LOAD_OPTIONAL
   /* 实例按 Vulkan 1.1 建，设备的有效版本是实例版本与设备版本中较小的 1.1：
    * vkGetDeviceProcAddr 对 1.2 核心入口（vkWaitSemaphores、vkSignalSemaphore）
    * 回 NULL，只有启用了 VK_KHR_timeline_semaphore 时的 KHR 别名可取
    * （Vulkan 规范 vkGetDeviceProcAddr 一节）。两者签名相同 */
   if (vkWaitSemaphores == NULL) {
      vkWaitSemaphores = (PFN_vkWaitSemaphores)vkGetDeviceProcAddr(g_vk, "vkWaitSemaphoresKHR");
   }
   if (vkSignalSemaphore == NULL) {
      vkSignalSemaphore = (PFN_vkSignalSemaphore)vkGetDeviceProcAddr(g_vk, "vkSignalSemaphoreKHR");
   }
   if (vkGetSemaphoreCounterValue == NULL) {
      vkGetSemaphoreCounterValue =
         (PFN_vkGetSemaphoreCounterValue)vkGetDeviceProcAddr(g_vk, "vkGetSemaphoreCounterValueKHR");
   }
   if (missing != NULL) {
      vki_ext_group_printf("init vk_device_missing=%s\n", missing);
      return 0;
   }
   p_vkGetBufferMemoryRequirements2 =
      (PFN_vkGetBufferMemoryRequirements2)vkGetDeviceProcAddr(g_vk, "vkGetBufferMemoryRequirements2");
   vkGetDeviceQueue(g_vk, g_qfi, 0, &g_queue);
   if (g_vki_queue2_family != UINT32_MAX) {
      vkGetDeviceQueue(g_vk, g_vki_queue2_family, g_vki_queue2_family == g_qfi ? 1u : 0u, &g_vki_queue2);
   }

   const VkCommandPoolCreateInfo pci = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
      .queueFamilyIndex = g_qfi,
   };
   const char *cmd_step = "vkCreateCommandPool";
   r = vkCreateCommandPool(g_vk, &pci, NULL, &g_pool);
   if (r == VK_SUCCESS) {
      cmd_step = "vkAllocateCommandBuffers";
      const VkCommandBufferAllocateInfo cbi = {
         .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
         .commandPool = g_pool,
         .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
         .commandBufferCount = 1,
      };
      r = vkAllocateCommandBuffers(g_vk, &cbi, &g_cmd);
   }
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("init step=%s result=%s\n", cmd_step, vk_result_str(r));
      return 0;
   }
   return 1;
}

/* 将未执行的步骤格式化为 n/a，已执行的步骤输出真实返回码，避免前序步骤失败时输出伪造结果 */
static const char *
vki_ext_vk_str(VkResult r)
{
   return r == VK_RESULT_MAX_ENUM ? "n/a" : vk_result_str(r);
}

static const char *
vki_ext_hr_str(int ran, LONG code, char buf[16])
{
   if (!ran) {
      return "n/a";
   }
   snprintf(buf, 16, "0x%08lx", (unsigned long)code);
   return buf;
}

/* 等待 D3D11 立即上下文此前提交的 GPU 命令执行完毕；事件查询失败或超时时输出原因并改经 STAGING 纹理映射同步 */
static int
vki_ext_d3d11_wait_gpu(ID3D11Texture2D *tex)
{
   D3D11_QUERY_DESC qd;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   ID3D11Query *q = NULL;
   const HRESULT qhr = g_d3d->lpVtbl->CreateQuery(g_d3d, &qd, &q);
   if (SUCCEEDED(qhr) && q != NULL) {
      g_ctx->lpVtbl->End(g_ctx, (ID3D11Asynchronous *)q);
      g_ctx->lpVtbl->Flush(g_ctx);
      const double t0 = now_ms();
      for (;;) {
         BOOL done = FALSE;
         const HRESULT d = g_ctx->lpVtbl->GetData(g_ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
         if (d == S_OK) {
            q->lpVtbl->Release(q);
            return 1;
         }
         const double elapsed = now_ms() - t0;
         if (d != S_FALSE || elapsed > (double)GPU_WAIT_MS) {
            vki_ext_group_printf("test=%s wait_gpu step=%s hr=0x%08lx after %.0f ms;"
                   " falling back to staging readback\n",
                   g_step, d != S_FALSE ? "GetData(EVENT)" : "GetData(EVENT)_timeout", (unsigned long)d, elapsed);
            break;
         }
         Sleep(1);
      }
      q->lpVtbl->Release(q);
   } else {
      vki_ext_group_printf("test=%s wait_gpu step=CreateQuery(EVENT) hr=0x%08lx after 0 ms;"
             " falling back to staging readback\n",
             g_step, (unsigned long)qhr);
   }

   if (tex == NULL) {
      g_ctx->lpVtbl->Flush(g_ctx);
      return 0;
   }
   D3D11_TEXTURE2D_DESC sd;
   tex->lpVtbl->GetDesc(tex, &sd);
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      vki_ext_group_printf("test=%s wait_gpu step=CreateTexture2D(staging) hr=0x%08lx\n", g_step, (unsigned long)hr);
      g_ctx->lpVtbl->Flush(g_ctx);
      return 0;
   }
   g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   g_ctx->lpVtbl->Flush(g_ctx);
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr)) {
      vki_ext_group_printf("test=%s wait_gpu step=Map(staging,READ) hr=0x%08lx\n", g_step, (unsigned long)hr);
      stg->lpVtbl->Release(stg);
      return 0;
   }
   g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return 1;
}

/* 将 D3D11 2D 纹理（单级 mip、4 字节像素）经 STAGING 纹理完整读回主机内存；任一步失败时输出步骤与 HRESULT */
static unsigned char *
vki_ext_d3d11_readback_rgba(ID3D11Texture2D *tex, uint32_t w, uint32_t h, const char *test_name)
{
   D3D11_TEXTURE2D_DESC sd;
   tex->lpVtbl->GetDesc(tex, &sd);
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &sd, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      vki_ext_group_printf("test=%s d3d11_readback step=CreateTexture2D(staging) hr=0x%08lx\n", test_name,
             (unsigned long)hr);
      return NULL;
   }
   g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   g_ctx->lpVtbl->Flush(g_ctx);
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      vki_ext_group_printf("test=%s d3d11_readback step=Map(staging,READ) hr=0x%08lx pData=%p\n", test_name,
             (unsigned long)hr, m.pData);
      stg->lpVtbl->Release(stg);
      return NULL;
   }
   const size_t bytes = (size_t)w * h * 4u;
   unsigned char *out = malloc(bytes);
   if (out == NULL) {
      vki_ext_group_printf("test=%s d3d11_readback step=malloc bytes=%zu\n", test_name, bytes);
   } else {
      for (uint32_t y = 0; y < h; y++) {
         memcpy(out + (size_t)y * w * 4u, (const unsigned char *)m.pData + (size_t)y * m.RowPitch, (size_t)w * 4u);
      }
   }
   g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return out;
}

/* 建立主机可见中转缓冲并映射；失败时输出具体步骤与返回码或内存类型位 */
static int
vki_ext_create_staging_buf(const char *test_name, const char *tname, VkDeviceSize bytes, VkBuffer *buf_out,
                           VkDeviceMemory *mem_out, void **map_out, int *coherent_out)
{
   *buf_out = VK_NULL_HANDLE;
   *mem_out = VK_NULL_HANDLE;
   *map_out = NULL;
   *coherent_out = 1;
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = bytes,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, buf_out);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s staging_buf_failed step=vkCreateBuffer result=%s bytes=%llu\n", test_name,
             tname, vk_result_str(r), (unsigned long long)bytes);
      return 0;
   }
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   vkGetBufferMemoryRequirements(g_vk, *buf_out, &req);
   const uint32_t idx =
      pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   if (idx == UINT32_MAX) {
      vki_ext_group_printf("test=%s tiling=%s staging_buf_failed step=pick_memory_type memoryTypeBits=0x%x"
             " reason=no_memory_type\n",
             test_name, tname, req.memoryTypeBits);
      vkDestroyBuffer(g_vk, *buf_out, NULL);
      *buf_out = VK_NULL_HANDLE;
      return 0;
   }
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size,
      .memoryTypeIndex = idx,
   };
   const char *fail_step = "vkAllocateMemory";
   r = vkAllocateMemory(g_vk, &ai, NULL, mem_out);
   if (r == VK_SUCCESS) {
      fail_step = "vkBindBufferMemory";
      r = vkBindBufferMemory(g_vk, *buf_out, *mem_out, 0);
   }
   if (r == VK_SUCCESS) {
      fail_step = "vkMapMemory";
      r = vkMapMemory(g_vk, *mem_out, 0, VK_WHOLE_SIZE, 0, map_out);
   }
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s staging_buf_failed step=%s result=%s size=%llu memoryTypeIndex=%u\n",
             test_name, tname, fail_step, vk_result_str(r), (unsigned long long)req.size, idx);
      if (*buf_out != VK_NULL_HANDLE) {
         vkDestroyBuffer(g_vk, *buf_out, NULL);
         *buf_out = VK_NULL_HANDLE;
      }
      if (*mem_out != VK_NULL_HANDLE) {
         vkFreeMemory(g_vk, *mem_out, NULL);
         *mem_out = VK_NULL_HANDLE;
      }
      return 0;
   }
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
   *coherent_out = (mp.memoryTypes[idx].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
   return 1;
}

static void
vki_ext_destroy_staging_buf(VkBuffer buf, VkDeviceMemory mem, void *map)
{
   if (map != NULL) {
      vkUnmapMemory(g_vk, mem);
   }
   if (buf != VK_NULL_HANDLE) {
      vkDestroyBuffer(g_vk, buf, NULL);
   }
   if (mem != VK_NULL_HANDLE) {
      vkFreeMemory(g_vk, mem, NULL);
   }
}

/* 重置并开始录制单次提交的命令缓冲；失败时输出具体步骤与返回码 */
static int
vki_ext_cmd_begin(const char *test_name, const char *tname, const char *phase, const char **step_out, VkResult *res_out)
{
   VkResult r = vkResetCommandBuffer(g_cmd, 0);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkResetCommandBuffer result=%s\n", test_name, tname, phase,
             vk_result_str(r));
      if (step_out != NULL) {
         *step_out = "vkResetCommandBuffer";
      }
      if (res_out != NULL) {
         *res_out = r;
      }
      return 0;
   }
   const VkCommandBufferBeginInfo bi = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };
   r = vkBeginCommandBuffer(g_cmd, &bi);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkBeginCommandBuffer result=%s\n", test_name, tname, phase,
             vk_result_str(r));
      if (step_out != NULL) {
         *step_out = "vkBeginCommandBuffer";
      }
      if (res_out != NULL) {
         *res_out = r;
      }
      return 0;
   }
   return 1;
}

/* 结束命令缓冲录制、提交至队列并等待空闲；任一步失败时输出具体步骤与返回码 */
static int
vki_ext_cmd_end_submit_wait(const char *test_name, const char *tname, const char *phase, const char **step_out,
                            VkResult *res_out)
{
   VkResult r = vkEndCommandBuffer(g_cmd);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkEndCommandBuffer result=%s\n", test_name, tname, phase,
             vk_result_str(r));
      if (step_out != NULL) {
         *step_out = "vkEndCommandBuffer";
      }
      if (res_out != NULL) {
         *res_out = r;
      }
      return 0;
   }
   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1,
      .pCommandBuffers = &g_cmd,
   };
   r = vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkQueueSubmit result=%s\n", test_name, tname, phase,
             vk_result_str(r));
      if (step_out != NULL) {
         *step_out = "vkQueueSubmit";
      }
      if (res_out != NULL) {
         *res_out = r;
      }
      return 0;
   }
   r = vkQueueWaitIdle(g_queue);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkQueueWaitIdle result=%s\n", test_name, tname, phase,
             vk_result_str(r));
      if (step_out != NULL) {
         *step_out = "vkQueueWaitIdle";
      }
      if (res_out != NULL) {
         *res_out = r;
      }
      return 0;
   }
   return 1;
}

/* 导入单个 Win32 句柄为专用分配的 Vulkan 2D 图像；未执行的步骤保持 VK_RESULT_MAX_ENUM，日志输出为 n/a */
struct vki_ext_vk_img {
   VkImage img;
   VkDeviceMemory mem;
   VkResult create_r;
   VkResult props_r;
   VkResult alloc_r;
   VkResult bind_r;
   uint32_t img_mem_bits;
   uint32_t handle_mem_bits;
   int no_mem_type;
};

static void
vki_ext_log_import_steps(const char *test_name, const char *tname, int with_tag, const struct vki_ext_vk_img *im)
{
   vki_ext_group_printf("test=%s tiling=%s%s vkCreateImage=%s vkGetMemoryWin32HandleProperties=%s"
          " vkAllocateMemory=%s vkBindImageMemory=%s",
          test_name, tname, with_tag ? " import_failed" : "", vki_ext_vk_str(im->create_r), vki_ext_vk_str(im->props_r),
          vki_ext_vk_str(im->alloc_r), vki_ext_vk_str(im->bind_r));
   if (im->no_mem_type) {
      printf(" img_mem_bits=0x%x handle_mem_bits=0x%x reason=no_common_memory_type", im->img_mem_bits,
             im->handle_mem_bits);
   }
   printf("\n");
}

static int
vki_ext_import_vk_image(HANDLE handle, VkExternalMemoryHandleTypeFlagBits htype, VkFormat fmt, uint32_t w, uint32_t h,
                        uint32_t mips, VkImageTiling tiling, VkImageUsageFlags usage, struct vki_ext_vk_img *out)
{
   memset(out, 0, sizeof(*out));
   out->create_r = VK_RESULT_MAX_ENUM;
   out->props_r = VK_RESULT_MAX_ENUM;
   out->alloc_r = VK_RESULT_MAX_ENUM;
   out->bind_r = VK_RESULT_MAX_ENUM;

   const VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = (VkExternalMemoryHandleTypeFlags)htype,
   };
   const VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = fmt,
      .extent = {w, h, 1},
      .mipLevels = mips,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = tiling,
      .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = (tiling == VK_IMAGE_TILING_LINEAR && mips == 1) ? VK_IMAGE_LAYOUT_PREINITIALIZED
                                                                       : VK_IMAGE_LAYOUT_UNDEFINED,
   };
   out->create_r = vkCreateImage(g_vk, &ici, NULL, &out->img);
   if (out->create_r != VK_SUCCESS) {
      return 0;
   }

   /* 两种不透明句柄不能查句柄属性（VUID-vkGetMemoryWin32HandlePropertiesKHR-handleType-00666），内存类型
    * 只按图像自身的要求选 */
   VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   if (htype == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT ||
       htype == VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT) {
      hp.memoryTypeBits = UINT32_MAX;
      out->props_r = VK_SUCCESS;
   } else {
      out->props_r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, htype, handle, &hp);
   }
   if (out->props_r != VK_SUCCESS) {
      vkDestroyImage(g_vk, out->img, NULL);
      out->img = VK_NULL_HANDLE;
      return 0;
   }

   VkMemoryRequirements mreq;
   memset(&mreq, 0, sizeof(mreq));
   vkGetImageMemoryRequirements(g_vk, out->img, &mreq);
   out->img_mem_bits = mreq.memoryTypeBits;
   out->handle_mem_bits = hp.memoryTypeBits;
   const uint32_t idx = pick_memory_type(mreq.memoryTypeBits & hp.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (idx == UINT32_MAX) {
      out->no_mem_type = 1;
      vkDestroyImage(g_vk, out->img, NULL);
      out->img = VK_NULL_HANDLE;
      return 0;
   }

   const VkMemoryDedicatedAllocateInfo ded = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
      .image = out->img,
   };
   const VkImportMemoryWin32HandleInfoKHR imp = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
      .pNext = &ded,
      .handleType = htype,
      .handle = handle,
   };
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &imp,
      .allocationSize = mreq.size,
      .memoryTypeIndex = idx,
   };
   out->alloc_r = vkAllocateMemory(g_vk, &ai, NULL, &out->mem);
   if (out->alloc_r != VK_SUCCESS) {
      vkDestroyImage(g_vk, out->img, NULL);
      out->img = VK_NULL_HANDLE;
      return 0;
   }

   out->bind_r = vkBindImageMemory(g_vk, out->img, out->mem, 0);
   if (out->bind_r != VK_SUCCESS) {
      vkDestroyImage(g_vk, out->img, NULL);
      vkFreeMemory(g_vk, out->mem, NULL);
      out->img = VK_NULL_HANDLE;
      out->mem = VK_NULL_HANDLE;
      return 0;
   }
   return 1;
}

static void
vki_ext_destroy_vk_image(struct vki_ext_vk_img *im)
{
   vkDeviceWaitIdle(g_vk);
   if (im->img != VK_NULL_HANDLE) {
      vkDestroyImage(g_vk, im->img, NULL);
      im->img = VK_NULL_HANDLE;
   }
   if (im->mem != VK_NULL_HANDLE) {
      vkFreeMemory(g_vk, im->mem, NULL);
      im->mem = VK_NULL_HANDLE;
   }
}

/* 对已写好图样 A 的 256x256 B8G8R8A8 共享纹理按给定布局做双向读写核对 */
static int
vki_ext_bidir_rgba(ID3D11Texture2D *tex, HANDLE handle, VkExternalMemoryHandleTypeFlagBits htype, VkImageTiling tiling,
                   uint32_t seed_a, uint32_t seed_b, const char *test_name)
{
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   struct vki_ext_vk_img im;
   if (!vki_ext_import_vk_image(handle, htype, VK_FORMAT_B8G8R8A8_UNORM, IOP_W, IOP_H, 1, tiling,
                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im)) {
      vki_ext_log_import_steps(test_name, tname, 1, &im);
      return 0;
   }

   VkBuffer sbuf = VK_NULL_HANDLE;
   VkDeviceMemory smem = VK_NULL_HANDLE;
   void *smap = NULL;
   int coherent = 1;
   const size_t bytes = (size_t)IOP_W * IOP_H * 4u;
   unsigned char *want_a = malloc(bytes);
   unsigned char *want_b = malloc(bytes);
   int ok = 0;

   if (want_a == NULL || want_b == NULL) {
      vki_ext_group_printf("test=%s tiling=%s d3d11_to_vk=0 vk_to_d3d11=0 reason=out_of_memory\n", test_name, tname);
   } else if (!vki_ext_create_staging_buf(test_name, tname, bytes, &sbuf, &smem, &smap, &coherent)) {
      vki_ext_group_printf("test=%s tiling=%s d3d11_to_vk=0 vk_to_d3d11=0 reason=staging_buf_failed\n", test_name,
             tname);
   } else {
      pattern_fill(want_a, IOP_W, IOP_H, seed_a);
      pattern_fill(want_b, IOP_W, IOP_H, seed_b);

      /* 方向一：Vulkan 读取 D3D11 写入的图样 A。图像内容由 D3D11 写入，先以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL
       * 获取所有权：oldLayout 为 UNDEFINED 的转换允许驱动丢弃内容，D3D11 纹理句柄导入的图像与外部队列族之间
       * 转移时布局只能是 GENERAL（获取另允许 UNDEFINED）[参考: ext-src/vulkan-docs/chapters/synchronization.adoc:7764-7778] */
      const VkImageMemoryBarrier b_to_read = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .srcAccessMask = 0,
         .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
         .dstQueueFamilyIndex = g_qfi,
         .image = im.img,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
      };
      const VkBufferImageCopy copy_reg = {
         .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
         .imageExtent = {IOP_W, IOP_H, 1},
      };
      const VkImageMemoryBarrier b_to_host = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .image = im.img,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
      };
      int dir1_ok = 0;
      int img_general = 0;
      if (vki_ext_cmd_begin(test_name, tname, "d3d11_to_vk", NULL, NULL)) {
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b_to_read);
         vkCmdCopyImageToBuffer(g_cmd, im.img, VK_IMAGE_LAYOUT_GENERAL, sbuf, 1, &copy_reg);
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 0, NULL, 1,
                              &b_to_host);
         if (vki_ext_cmd_end_submit_wait(test_name, tname, "d3d11_to_vk", NULL, NULL)) {
            img_general = 1;
            if (!coherent) {
               const VkMappedMemoryRange mr = {
                  .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
               vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
            }
            dir1_ok = pattern_match((const unsigned char *)smap, want_a, IOP_W, IOP_H, test_name);
         }
      }

      /* 方向二：Vulkan 写入图样 B，D3D11 经 STAGING 读回比对 */
      int dir2_ok = 0;
      memcpy(smap, want_b, bytes);
      if (!coherent) {
         const VkMappedMemoryRange mr = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
         vkFlushMappedMemoryRanges(g_vk, 1, &mr);
      }
      /* 方向一的提交成功时本队列族已持有图像；没有成功时图像仍归外部，照方向一再获取一次 */
      const VkImageMemoryBarrier b_to_write = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .srcAccessMask = img_general ? VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_WRITE_BIT : 0,
         .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = img_general ? VK_QUEUE_FAMILY_IGNORED : VK_QUEUE_FAMILY_EXTERNAL,
         .dstQueueFamilyIndex = img_general ? VK_QUEUE_FAMILY_IGNORED : g_qfi,
         .image = im.img,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
      };
      /* 写完以 GENERAL 释放给 VK_QUEUE_FAMILY_EXTERNAL，D3D11 再读；dstAccessMask 在释放一侧不起作用，写 0 */
      const VkImageMemoryBarrier b_to_ext = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
         .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .dstAccessMask = 0,
         .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
         .newLayout = VK_IMAGE_LAYOUT_GENERAL,
         .srcQueueFamilyIndex = g_qfi,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
         .image = im.img,
         .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
      };
      if (vki_ext_cmd_begin(test_name, tname, "vk_to_d3d11", NULL, NULL)) {
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                              VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b_to_write);
         vkCmdCopyBufferToImage(g_cmd, sbuf, im.img, VK_IMAGE_LAYOUT_GENERAL, 1, &copy_reg);
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                              NULL, 1, &b_to_ext);
         if (vki_ext_cmd_end_submit_wait(test_name, tname, "vk_to_d3d11", NULL, NULL)) {
            unsigned char *got_b = vki_ext_d3d11_readback_rgba(tex, IOP_W, IOP_H, test_name);
            if (got_b != NULL) {
               dir2_ok = pattern_match(got_b, want_b, IOP_W, IOP_H, test_name);
               free(got_b);
            }
         }
      }

      ok = dir1_ok && dir2_ok;
      vki_ext_group_printf("test=%s tiling=%s d3d11_to_vk=%d vk_to_d3d11=%d\n", test_name, tname, dir1_ok, dir2_ok);
   }

   free(want_b);
   free(want_a);
   vki_ext_destroy_staging_buf(sbuf, smem, smap);
   vki_ext_destroy_vk_image(&im);
   return ok;
}

/* ---- 2. kmt_import 与 4. optimal_import -------------------------------------------------------------------- */
static void
vki_ext_test_kmt_and_optimal(int force_optimal_only, const char *test_name, uint32_t seed_base)
{
   g_step = test_name;
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_fail(test_name, "D3D11 shared device unavailable");
      return;
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = IOP_W;
   td.Height = IOP_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

   ID3D11Texture2D *tex = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s create_hr=0x%08lx\n", test_name, (unsigned long)hr);
      vki_ext_fail(test_name, "CreateTexture2D(MISC_SHARED) failed");
      return;
   }

   HANDLE h_kmt = NULL;
   IDXGIResource *dxgi_res = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&dxgi_res);
   if (SUCCEEDED(hr) && dxgi_res != NULL) {
      hr = dxgi_res->lpVtbl->GetSharedHandle(dxgi_res, &h_kmt);
      dxgi_res->lpVtbl->Release(dxgi_res);
   }
   if (FAILED(hr) || h_kmt == NULL) {
      vki_ext_group_printf("test=%s get_shared_handle_hr=0x%08lx\n", test_name, (unsigned long)hr);
      tex->lpVtbl->Release(tex);
      vki_ext_fail(test_name, "GetSharedHandle failed");
      return;
   }

   if (!force_optimal_only) {
      vki_kmt_inspect_global(test_name, (D3DKMT_HANDLE)(uintptr_t)h_kmt);
   }

   VkImageTiling tilings[2];
   int ntry = 0;
   if (force_optimal_only || g_force_tiling == TIL_OPTIMAL) {
      tilings[ntry++] = VK_IMAGE_TILING_OPTIMAL;
   } else if (g_force_tiling == TIL_LINEAR) {
      tilings[ntry++] = VK_IMAGE_TILING_LINEAR;
   } else {
      tilings[ntry++] = VK_IMAGE_TILING_LINEAR;
      tilings[ntry++] = VK_IMAGE_TILING_OPTIMAL;
   }

   unsigned char *pat_a = malloc((size_t)IOP_W * IOP_H * 4u);
   int ok = 0;
   if (pat_a == NULL) {
      vki_ext_group_printf("test=%s reason=out_of_memory\n", test_name);
   } else {
      pattern_fill(pat_a, IOP_W, IOP_H, seed_base);
      for (int t = 0; t < ntry; t++) {
         g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, pat_a, IOP_W * 4u, 0);
         if (!vki_ext_d3d11_wait_gpu(tex)) {
            break;
         }
         if (vki_ext_bidir_rgba(tex, h_kmt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT, tilings[t],
                                seed_base, seed_base + 1u, test_name)) {
            ok = 1;
            break;
         }
      }
      free(pat_a);
   }

   tex->lpVtbl->Release(tex);
   if (ok) {
      vki_ext_pass(test_name);
   } else {
      vki_ext_fail(test_name, "KMT shared texture import or readback mismatch");
   }
}

/* ---- 3. fmt_sweep：11 种 64x64 单级格式 + 1 张 256x256 7 级 mip -------------------------------------------- */
enum {
   VKI_PAT_BYTES = 0,
   VKI_PAT_FP16 = 1,
   VKI_PAT_FP32 = 2,
   VKI_PAT_DEPTH32 = 3,
};

struct vki_fmt_case {
   const char *test_name;
   const char *dxgi_name;
   DXGI_FORMAT dxgi_fmt;
   DXGI_FORMAT upload_fmt;
   VkFormat vk_fmt;
   uint32_t w;
   uint32_t h;
   uint32_t mips;
   uint32_t bpp;
   int is_depth;
   int pat_kind;
};

/* 为各格式生成确定性且合法的比特图样：浮点与深度格式避开非规格化数、NaN 与越界深度值，保证逐字节恒等传输 */
static void
vki_fmt_fill_subresource(unsigned char *dst, uint32_t w, uint32_t h, uint32_t bpp, int pat_kind, uint32_t seed)
{
   const size_t total_px = (size_t)w * h;
   if (pat_kind == VKI_PAT_FP16) {
      uint16_t *u16 = (uint16_t *)dst;
      const size_t count = total_px * (bpp / 2u);
      for (size_t i = 0; i < count; i++) {
         const uint16_t exp_bits = (uint16_t)((12u + ((i + seed) % 6u)) << 10);
         const uint16_t mant = (uint16_t)(((i * 37u + seed * 19u) & 0x3ffu));
         u16[i] = (uint16_t)(exp_bits | mant);
      }
   } else if (pat_kind == VKI_PAT_FP32) {
      float *f32 = (float *)dst;
      const size_t count = total_px * (bpp / 4u);
      for (size_t i = 0; i < count; i++) {
         const uint32_t v = (uint32_t)((i * 53u + seed * 29u) & 0x7ffu);
         f32[i] = (float)v / 512.0f - 1.0f;
      }
   } else if (pat_kind == VKI_PAT_DEPTH32) {
      float *f32 = (float *)dst;
      for (size_t i = 0; i < total_px; i++) {
         const uint32_t v = (uint32_t)((i * 197u + seed * 31u) & 0x3ffu);
         f32[i] = (float)v / 1024.0f; /* 2 的幂分母，[0, 1) 内精确浮点值 */
      }
   } else {
      const size_t bytes = total_px * bpp;
      for (size_t i = 0; i < bytes; i++) {
         dst[i] = (unsigned char)((i * 17u + 11u + seed * 37u) & 0xffu);
      }
   }
}

static void
vki_ext_run_one_fmt_on_device(const struct vki_fmt_case *fc, uint32_t case_idx)
{
   g_step = fc->test_name;
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_group_printf("test=%s dxgi=%s(%u) create_hr=0x887a0005 reason=no_shared_device\n", fc->test_name,
                           fc->dxgi_name, (unsigned)fc->dxgi_fmt);
      vki_ext_partial(fc->test_name, "no_shared_device");
      return;
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = fc->w;
   td.Height = fc->h;
   td.MipLevels = fc->mips;
   td.ArraySize = 1;
   td.Format = fc->dxgi_fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = fc->is_depth ? D3D11_BIND_DEPTH_STENCIL : (D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET);
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;

   ID3D11Texture2D *tex = NULL;
   HRESULT create_hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(create_hr) || tex == NULL) {
      vki_ext_group_printf("test=%s dxgi=%s(%u) size=%ux%u mips=%u create_hr=0x%08lx\n", fc->test_name, fc->dxgi_name,
             (unsigned)fc->dxgi_fmt, fc->w, fc->h, fc->mips, (unsigned long)create_hr);
      vki_ext_partial(fc->test_name, "d3d11_create_rejected");
      return;
   }

   HANDLE h_nt = NULL;
   IDXGIResource1 *res1 = NULL;
   HRESULT handle_hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
   if (SUCCEEDED(handle_hr) && res1 != NULL) {
      handle_hr =
         res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &h_nt);
      res1->lpVtbl->Release(res1);
   }
   vki_ext_group_printf("test=%s dxgi=%s(%u) size=%ux%u mips=%u create_hr=0x%08lx handle_hr=0x%08lx\n", fc->test_name,
          fc->dxgi_name, (unsigned)fc->dxgi_fmt, fc->w, fc->h, fc->mips, (unsigned long)create_hr,
          (unsigned long)handle_hr);
   if (FAILED(handle_hr) || h_nt == NULL) {
      tex->lpVtbl->Release(tex);
      vki_ext_partial(fc->test_name, "d3d11_handle_rejected");
      return;
   }

   vki_kmt_inspect_nt(fc->test_name, h_nt);

   /* 计算各级 mip 的偏移与字节数（每级起点按 16 字节对齐以满足 VkBufferImageCopy 对所有元素宽度的对齐要求） */
   size_t mip_off[8];
   size_t mip_bytes[8];
   uint32_t mip_w[8];
   uint32_t mip_h[8];
   size_t total_buf = 0;
   for (uint32_t m = 0; m < fc->mips; m++) {
      mip_w[m] = (fc->w >> m) > 0 ? (fc->w >> m) : 1u;
      mip_h[m] = (fc->h >> m) > 0 ? (fc->h >> m) : 1u;
      total_buf = (total_buf + 15u) & ~(size_t)15u;
      mip_off[m] = total_buf;
      mip_bytes[m] = (size_t)mip_w[m] * mip_h[m] * fc->bpp;
      total_buf += mip_bytes[m];
   }

   unsigned char *want = calloc(1, total_buf);
   if (want == NULL) {
      CloseHandle(h_nt);
      tex->lpVtbl->Release(tex);
      vki_ext_fail(fc->test_name, "out_of_memory");
      return;
   }

   D3D11_SUBRESOURCE_DATA init_sub[8];
   memset(init_sub, 0, sizeof(init_sub));
   for (uint32_t m = 0; m < fc->mips; m++) {
      vki_fmt_fill_subresource(want + mip_off[m], mip_w[m], mip_h[m], fc->bpp, fc->pat_kind, case_idx * 17u + m + 1u);
      init_sub[m].pSysMem = want + mip_off[m];
      init_sub[m].SysMemPitch = mip_w[m] * fc->bpp;
      init_sub[m].SysMemSlicePitch = (UINT)mip_bytes[m];
   }

   /* 经带初始数据的非共享同尺寸纹理 CopyResource 写入共享纹理，覆盖无类型格式、深度格式与多级 mip */
   D3D11_TEXTURE2D_DESC src_td = td;
   src_td.Format = fc->upload_fmt;
   src_td.BindFlags = fc->is_depth ? D3D11_BIND_DEPTH_STENCIL : D3D11_BIND_SHADER_RESOURCE;
   src_td.MiscFlags = 0;
   ID3D11Texture2D *src_tex = NULL;
   HRESULT up_hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &src_td, init_sub, &src_tex);
   if (SUCCEEDED(up_hr) && src_tex != NULL) {
      g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)tex, (ID3D11Resource *)src_tex);
      src_tex->lpVtbl->Release(src_tex);
   } else {
      for (uint32_t m = 0; m < fc->mips; m++) {
         g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, m, NULL, want + mip_off[m],
                                          mip_w[m] * fc->bpp, 0);
      }
   }
   if (!vki_ext_d3d11_wait_gpu(tex)) {
      free(want);
      CloseHandle(h_nt);
      tex->lpVtbl->Release(tex);
      vki_ext_fail(fc->test_name, "d3d11_wait_gpu failed");
      return;
   }

   /* 选择尝试的 Vulkan 布局顺序：单级颜色先试 LINEAR 再试 OPTIMAL，多级 mip 与深度先试 OPTIMAL 再试 LINEAR */
   VkImageTiling tilings[2];
   int ntry = 0;
   if (g_force_tiling == TIL_LINEAR) {
      tilings[ntry++] = VK_IMAGE_TILING_LINEAR;
   } else if (g_force_tiling == TIL_OPTIMAL) {
      tilings[ntry++] = VK_IMAGE_TILING_OPTIMAL;
   } else if (fc->mips > 1 || fc->is_depth) {
      tilings[ntry++] = VK_IMAGE_TILING_OPTIMAL;
      tilings[ntry++] = VK_IMAGE_TILING_LINEAR;
   } else {
      tilings[ntry++] = VK_IMAGE_TILING_LINEAR;
      tilings[ntry++] = VK_IMAGE_TILING_OPTIMAL;
   }

   int matched = 0;
   char fail_detail[192] = "no_tiling_attempted";
   for (int t = 0; t < ntry; t++) {
      const char *tname = tilings[t] == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
      struct vki_ext_vk_img im;
      if (!vki_ext_import_vk_image(h_nt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, fc->vk_fmt, fc->w, fc->h,
                                   fc->mips, tilings[t], VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &im)) {
         vki_ext_log_import_steps(fc->test_name, tname, 0, &im);
         if (im.no_mem_type) {
            snprintf(fail_detail, sizeof(fail_detail),
                     "create=%s props=%s alloc=%s bind=%s no_common_memory_type(img=0x%x,handle=0x%x)",
                     vki_ext_vk_str(im.create_r), vki_ext_vk_str(im.props_r), vki_ext_vk_str(im.alloc_r),
                     vki_ext_vk_str(im.bind_r), im.img_mem_bits, im.handle_mem_bits);
         } else {
            snprintf(fail_detail, sizeof(fail_detail), "create=%s props=%s alloc=%s bind=%s",
                     vki_ext_vk_str(im.create_r), vki_ext_vk_str(im.props_r), vki_ext_vk_str(im.alloc_r),
                     vki_ext_vk_str(im.bind_r));
         }
         continue;
      }

      VkBuffer sbuf = VK_NULL_HANDLE;
      VkDeviceMemory smem = VK_NULL_HANDLE;
      void *smap = NULL;
      int coherent = 1;
      int copy_ok = 0;
      if (!vki_ext_create_staging_buf(fc->test_name, tname, total_buf, &sbuf, &smem, &smap, &coherent)) {
         snprintf(fail_detail, sizeof(fail_detail), "tiling=%s staging_buf_failed", tname);
      } else {
         memset(smap, 0, total_buf);
         const VkImageAspectFlags aspect = fc->is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
         /* 内容由 D3D11 写入：以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL 获取所有权，不从初始布局转换（规范依据见
          * vki_ext_bidir_rgba 的方向一） */
         const VkImageMemoryBarrier b_to_src = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .dstQueueFamilyIndex = g_qfi,
            .image = im.img,
            .subresourceRange = {aspect, 0, fc->mips, 0, 1},
         };
         VkBufferImageCopy regions[8];
         memset(regions, 0, sizeof(regions));
         for (uint32_t m = 0; m < fc->mips; m++) {
            regions[m].bufferOffset = mip_off[m];
            regions[m].imageSubresource.aspectMask = aspect;
            regions[m].imageSubresource.mipLevel = m;
            regions[m].imageSubresource.baseArrayLayer = 0;
            regions[m].imageSubresource.layerCount = 1;
            regions[m].imageExtent.width = mip_w[m];
            regions[m].imageExtent.height = mip_h[m];
            regions[m].imageExtent.depth = 1;
         }
         const VkBufferMemoryBarrier b_buf_host = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = sbuf,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
         };
         const char *cmd_step = NULL;
         VkResult cmd_r = VK_SUCCESS;
         if (vki_ext_cmd_begin(fc->test_name, tname, "readback", &cmd_step, &cmd_r)) {
            vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b_to_src);
            vkCmdCopyImageToBuffer(g_cmd, im.img, VK_IMAGE_LAYOUT_GENERAL, sbuf, fc->mips, regions);
            vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1,
                                 &b_buf_host, 0, NULL);
            if (vki_ext_cmd_end_submit_wait(fc->test_name, tname, "readback", &cmd_step, &cmd_r)) {
               if (!coherent) {
                  const VkMappedMemoryRange mr = {
                     .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
                  vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
               }
               copy_ok = 1;
            }
         }
         if (!copy_ok && cmd_step != NULL) {
            snprintf(fail_detail, sizeof(fail_detail), "tiling=%s %s=%s", tname, cmd_step, vk_result_str(cmd_r));
         }
         if (copy_ok) {
            int all_mips_ok = 1;
            for (uint32_t m = 0; m < fc->mips; m++) {
               const unsigned char *got_m = (const unsigned char *)smap + mip_off[m];
               const unsigned char *want_m = want + mip_off[m];
               if (memcmp(got_m, want_m, mip_bytes[m]) != 0) {
                  size_t diff_off = 0;
                  while (diff_off < mip_bytes[m] && got_m[diff_off] == want_m[diff_off]) {
                     diff_off++;
                  }
                  vki_ext_group_printf("test=%s tiling=%s mip=%u mismatch byte=%zu got=0x%02x want=0x%02x\n",
                         fc->test_name, tname, m, diff_off, got_m[diff_off], want_m[diff_off]);
                  snprintf(fail_detail, sizeof(fail_detail), "tiling=%s mip=%u byte=%zu mismatch", tname, m, diff_off);
                  all_mips_ok = 0;
                  break;
               }
            }
            if (all_mips_ok) {
               vki_ext_group_printf("test=%s tiling=%s vkCreateImage=VK_SUCCESS vkAllocateMemory=VK_SUCCESS match=1\n",
                      fc->test_name, tname);
               matched = 1;
            }
         }
         vki_ext_destroy_staging_buf(sbuf, smem, smap);
      }
      vki_ext_destroy_vk_image(&im);
      if (matched) {
         break;
      }
   }

   free(want);
   CloseHandle(h_nt);
   tex->lpVtbl->Release(tex);

   if (matched) {
      vki_ext_pass(fc->test_name);
   } else {
      vki_ext_fail(fc->test_name, fail_detail);
   }
}

static int vki_vk_format_supported(const char *test_name, const char *item, VkFormat fmt,
                                   VkExternalMemoryHandleTypeFlagBits htype, VkImageUsageFlags usage,
                                   VkFormatFeatureFlags need_features, VkExternalMemoryFeatureFlags need_ext);

/* -depth-share：深度格式也在 D3D11 一侧建共享纹理（复现用，缺省不建） */
static int g_vki_depth_share;

/* 深度格式：D3D11.1 规定带 D3D11_BIND_DEPTH_STENCIL 的纹理即使 ExtendedResourceSharing 为 TRUE 也不能共享，
 * 可共享的格式表里也没有 D16、D32 一类的深度格式 [参考: ext-src/ms-win32-dxgi-formats-fl111/
 * direct3d-11-1-features.md:150-247]。按这种建法建共享纹理不合 D3D11 规则：开发板上 D3D 用户态驱动拒绝后，
 * 运行时回 0x887a0005（DXGI_ERROR_DEVICE_REMOVED）并移除设备。因此不在 D3D11 一侧建，只核 Vulkan 一侧对这种
 * 格式不报 D3D11_TEXTURE 的导入能力（报了就是能力与实现不一致），然后判 SKIP。
 * 带 -depth-share 时照旧在 D3D11 一侧建（各用独立的 D3D11 设备，设备被移除不影响后续子测试），用来复现
 * 开发板上 D3D 用户态驱动拒绝之后的行为：D3D 用户态驱动按 CreateResource 允许的 E_OUTOFMEMORY 拒绝时，
 * 期望 create_hr 是 0x8007000e 而不是 0x887a0005（设备移除） */
static void
vki_ext_run_one_fmt(const struct vki_fmt_case *fc, uint32_t case_idx)
{
   if (!fc->is_depth) {
      vki_ext_run_one_fmt_on_device(fc, case_idx);
      return;
   }
   if (g_vki_depth_share) {
      ID3D11Device *isolated = NULL;
      ID3D11DeviceContext *isolated_ctx = NULL;
      D3D_FEATURE_LEVEL got = 0;
      if (!vki_ext_d3d11_create_device(&isolated, &isolated_ctx, &got)) {
         vki_ext_group_printf("test=%s dxgi=%s(%u) reason=isolated_device_create_failed\n", fc->test_name,
                              fc->dxgi_name, (unsigned)fc->dxgi_fmt);
         vki_ext_partial(fc->test_name, "isolated_device_create_failed");
         return;
      }
      ID3D11Device *shared = g_d3d;
      ID3D11DeviceContext *shared_ctx = g_ctx;
      g_d3d = isolated;
      g_ctx = isolated_ctx;
      vki_ext_run_one_fmt_on_device(fc, case_idx);
      const HRESULT rr = isolated->lpVtbl->GetDeviceRemovedReason(isolated);
      vki_ext_group_printf("test=%s depth_share=1 isolated_device_removed_reason=0x%08lx\n", fc->test_name,
                           (unsigned long)rr);
      g_d3d = shared;
      g_ctx = shared_ctx;
      isolated_ctx->lpVtbl->Release(isolated_ctx);
      isolated->lpVtbl->Release(isolated);
      return;
   }
   const int reported = vki_vk_format_supported(fc->test_name, fc->dxgi_name, fc->vk_fmt,
                                                VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT,
                                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0,
                                                VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT);
   vki_ext_group_printf("test=%s dxgi=%s(%u) d3d11_create=not_attempted vk_d3d11_texture_importable=%d\n",
                        fc->test_name, fc->dxgi_name, (unsigned)fc->dxgi_fmt, reported);
   if (reported) {
      vki_ext_fail(fc->test_name, "Vulkan reports D3D11_TEXTURE import for a depth format D3D11 cannot share");
      return;
   }
   vki_ext_skip(fc->test_name, "d3d11_depth_stencil_not_shareable", "vk_d3d11_texture_importable=0");
}

static void
vki_ext_test_fmt_sweep(void)
{
   static const struct vki_fmt_case cases[] = {
      {"fmt_r8g8b8a8_unorm", "R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
       VK_FORMAT_R8G8B8A8_UNORM, 64, 64, 1, 4, 0, VKI_PAT_BYTES},
      {"fmt_r8g8b8a8_srgb", "R8G8B8A8_UNORM_SRGB", DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
       VK_FORMAT_R8G8B8A8_SRGB, 64, 64, 1, 4, 0, VKI_PAT_BYTES},
      {"fmt_r8g8b8a8_typeless", "R8G8B8A8_TYPELESS", DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UINT,
       VK_FORMAT_R8G8B8A8_UINT, 64, 64, 1, 4, 0, VKI_PAT_BYTES},
      {"fmt_b8g8r8a8_srgb", "B8G8R8A8_UNORM_SRGB", DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,
       VK_FORMAT_B8G8R8A8_SRGB, 64, 64, 1, 4, 0, VKI_PAT_BYTES},
      {"fmt_r10g10b10a2_unorm", "R10G10B10A2_UNORM", DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
       VK_FORMAT_A2B10G10R10_UNORM_PACK32, 64, 64, 1, 4, 0, VKI_PAT_BYTES},
      {"fmt_r16g16b16a16_float", "R16G16B16A16_FLOAT", DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT,
       VK_FORMAT_R16G16B16A16_SFLOAT, 64, 64, 1, 8, 0, VKI_PAT_FP16},
      {"fmt_r32g32b32a32_float", "R32G32B32A32_FLOAT", DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT,
       VK_FORMAT_R32G32B32A32_SFLOAT, 64, 64, 1, 16, 0, VKI_PAT_FP32},
      {"fmt_r16_uint", "R16_UINT", DXGI_FORMAT_R16_UINT, DXGI_FORMAT_R16_UINT, VK_FORMAT_R16_UINT, 64, 64, 1, 2, 0,
       VKI_PAT_BYTES},
      {"fmt_r8_unorm", "R8_UNORM", DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, VK_FORMAT_R8_UNORM, 64, 64, 1, 1, 0,
       VKI_PAT_BYTES},
      {"fmt_d16_unorm", "D16_UNORM", DXGI_FORMAT_D16_UNORM, DXGI_FORMAT_D16_UNORM, VK_FORMAT_D16_UNORM, 64, 64, 1, 2,
       1, VKI_PAT_BYTES},
      {"fmt_d32_float", "D32_FLOAT", DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_D32_FLOAT, VK_FORMAT_D32_SFLOAT, 64, 64, 1, 4,
       1, VKI_PAT_DEPTH32},
      {"fmt_r8g8b8a8_mips7", "R8G8B8A8_UNORM", DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
       VK_FORMAT_R8G8B8A8_UNORM, 256, 256, 7, 4, 0, VKI_PAT_BYTES},
   };
   const uint32_t n = (uint32_t)(sizeof(cases) / sizeof(cases[0]));
   for (uint32_t i = 0; i < n; i++) {
      vki_ext_run_one_fmt(&cases[i], i);
      vki_ext_d3d11_check_removed(cases[i].test_name);
   }
}

/* ---- bc_optimal_import 与 vk_export_image_to_d3d12 共用的格式、查询与图像拷贝 ----------------------------- */
/* 两项都用 64x64、单级、单层的二维图像。块压缩格式按块存放，block_px 是块的边长（非压缩格式为 1），
 * block_bytes 是每块字节数（非压缩格式为每像素字节数） */
#define VKI_BLK_W 64u
#define VKI_BLK_H 64u

struct vki_blk_fmt {
   const char *item;
   DXGI_FORMAT dxgi;
   VkFormat vk;
   uint32_t block_px;
   uint32_t block_bytes;
};

static size_t
vki_blk_row_bytes(const struct vki_blk_fmt *f)
{
   return (size_t)(VKI_BLK_W / f->block_px) * f->block_bytes;
}

static uint32_t
vki_blk_rows(const struct vki_blk_fmt *f)
{
   return VKI_BLK_H / f->block_px;
}

static size_t
vki_blk_bytes(const struct vki_blk_fmt *f)
{
   return vki_blk_row_bytes(f) * vki_blk_rows(f);
}

/* 每块（非压缩格式为每像素）的字节由块序号与块内字节序号算出。拷贝只搬字节、不解码，任意位样都能逐字节比对 */
static void
vki_blk_fill(unsigned char *p, const struct vki_blk_fmt *f, uint32_t seed)
{
   const size_t blocks = vki_blk_bytes(f) / f->block_bytes;
   for (size_t b = 0; b < blocks; b++) {
      for (uint32_t j = 0; j < f->block_bytes; j++) {
         p[b * f->block_bytes + j] = (unsigned char)((b * 29u + j * 7u + seed * 53u + 1u) & 0xffu);
      }
   }
}

/* 查 Vulkan 对一种格式按 OPTIMAL 平铺、给定外部句柄类型与用途的支持：OPTIMAL 的格式特性须含 need_features，
 * 外部内存特性须含 need_ext。写一行格式与两次查询的结果，支持回 1 */
static int
vki_vk_format_supported(const char *test_name, const char *item, VkFormat fmt, VkExternalMemoryHandleTypeFlagBits htype,
                        VkImageUsageFlags usage, VkFormatFeatureFlags need_features,
                        VkExternalMemoryFeatureFlags need_ext)
{
   const PFN_vkGetPhysicalDeviceFormatProperties get_fmt =
      (PFN_vkGetPhysicalDeviceFormatProperties)p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceFormatProperties");
   PFN_vkGetPhysicalDeviceImageFormatProperties2KHR get_ifp = p_vkGetPhysicalDeviceImageFormatProperties2KHR;
   if (get_ifp == NULL) {
      get_ifp = (PFN_vkGetPhysicalDeviceImageFormatProperties2KHR)p_vkGetInstanceProcAddr(
         g_inst, "vkGetPhysicalDeviceImageFormatProperties2");
   }
   VkFormatProperties fp;
   memset(&fp, 0, sizeof(fp));
   if (get_fmt != NULL) get_fmt(g_pd, fmt, &fp);

   VkExternalImageFormatProperties eifp = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
   VkImageFormatProperties2 ifp = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &eifp};
   const VkPhysicalDeviceExternalImageFormatInfo eif = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
      .handleType = htype,
   };
   const VkPhysicalDeviceImageFormatInfo2 info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &eif,
      .format = fmt,
      .type = VK_IMAGE_TYPE_2D,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage,
   };
   VkResult ifp_r = VK_RESULT_MAX_ENUM;
   if (get_ifp != NULL) ifp_r = get_ifp(g_pd, &info, &ifp);
   const VkExternalMemoryFeatureFlags ext =
      ifp_r == VK_SUCCESS ? eifp.externalMemoryProperties.externalMemoryFeatures : 0;
   const int ok = get_fmt != NULL && (fp.optimalTilingFeatures & need_features) == need_features &&
                  ifp_r == VK_SUCCESS && (ext & need_ext) == need_ext;
   vki_ext_group_printf("test=%s item=%s vk_format=%d htype=0x%x usage=0x%x optimalTilingFeatures=0x%x"
                        " need_features=0x%x vkGetPhysicalDeviceImageFormatProperties2=%s"
                        " externalMemoryFeatures=0x%x need_ext=0x%x supported=%d\n",
                        test_name, item, (int)fmt, (unsigned)htype, (unsigned)usage,
                        (unsigned)fp.optimalTilingFeatures, (unsigned)need_features, vki_ext_vk_str(ifp_r),
                        (unsigned)ext, (unsigned)need_ext, ok);
   return ok;
}

/* ---- 图像与中转缓冲之间的拷贝（全部用例共用） ---------------------------------------------------------------- */
/* 一张图像的形状：宽高、级数、层数、块边长（非压缩格式为 1）与平面。每个平面一项：拷贝区域的 aspect、宽高的
 * 除数（两平面 4:2:0 的色度平面为 2）、每块（非压缩为每纹素）字节数，mask24 为 1 时按 4 字节小端元素只比
 * 低 24 位（D24 深度的高 8 位在缓冲里没有定义）。barrier_aspect 是屏障覆盖的 aspect（多平面且不是 disjoint 的
 * 图像写 COLOR）。depth_float 为 1 时写入 [0,1] 的 32 位浮点（D32_SFLOAT 的缓冲数据须在这个范围内）。
 * 缓冲按"层、级、平面"的次序紧密排列，块压缩格式按块行。 */
enum { VKI_COPY_READ = 0, VKI_COPY_WRITE = 1, VKI_COPY_SELF = 2 };

struct vki_img_plane {
   VkImageAspectFlags aspect;
   uint32_t div;
   uint32_t bytes;
   int mask24;
};

struct vki_img_case {
   const char *item;
   VkFormat vk;
   DXGI_FORMAT dxgi;
   uint32_t w, h, mips, layers, block_px;
   VkImageUsageFlags usage;
   VkImageTiling tiling;
   VkImageAspectFlags barrier_aspect;
   uint32_t nplanes;
   struct vki_img_plane plane[2];
   int depth_float;
};

/* 第 m 级、第 p 平面一行的块数与块行数 */
static void
vki_img_sub_blocks(const struct vki_img_case *c, uint32_t p, uint32_t m, uint32_t *bw, uint32_t *bh)
{
   uint32_t tw = c->w >> m, th = c->h >> m;
   tw = tw != 0 ? tw : 1u;
   th = th != 0 ? th : 1u;
   tw = (tw + c->plane[p].div - 1u) / c->plane[p].div;
   th = (th + c->plane[p].div - 1u) / c->plane[p].div;
   *bw = (tw + c->block_px - 1u) / c->block_px;
   *bh = (th + c->block_px - 1u) / c->block_px;
}

static size_t
vki_img_sub_bytes(const struct vki_img_case *c, uint32_t p, uint32_t m)
{
   uint32_t bw, bh;
   vki_img_sub_blocks(c, p, m, &bw, &bh);
   return (size_t)bw * bh * c->plane[p].bytes;
}

static size_t
vki_img_total_bytes(const struct vki_img_case *c)
{
   size_t total = 0;
   for (uint32_t l = 0; l < c->layers; l++)
      for (uint32_t m = 0; m < c->mips; m++)
         for (uint32_t p = 0; p < c->nplanes; p++) total += vki_img_sub_bytes(c, p, m);
   return total;
}

/* 按形状写入图样：D32 写 [0,1] 的浮点，D24 深度元素的高 8 位写 0，其余按偏移与种子算字节 */
static void
vki_img_fill(const struct vki_img_case *c, unsigned char *data, uint32_t seed)
{
   size_t off = 0;
   for (uint32_t l = 0; l < c->layers; l++) {
      for (uint32_t m = 0; m < c->mips; m++) {
         for (uint32_t p = 0; p < c->nplanes; p++) {
            const size_t n = vki_img_sub_bytes(c, p, m);
            for (size_t i = 0; i < n; i++) data[off + i] = (unsigned char)((i * 29u + off * 7u + seed * 53u + 1u) & 0xffu);
            if (c->depth_float) {
               for (size_t i = 0; i + 4 <= n; i += 4) {
                  const float v = (float)((i / 4u * 7919u + seed) % 65536u) / 65535.0f;
                  memcpy(data + off + i, &v, sizeof(v));
               }
            } else if (c->plane[p].mask24) {
               for (size_t i = 3; i < n; i += 4) data[off + i] = 0;
            }
            off += n;
         }
      }
   }
}

/* 比对一个平面的一段：mask24 时按 4 字节元素只比低 24 位。回第一处不同的字节偏移，一致时回 n */
static size_t
vki_img_cmp(const unsigned char *got, const unsigned char *want, size_t n, int mask24)
{
   for (size_t i = 0; i < n; i++) {
      if (mask24 && (i & 3u) == 3u) continue;
      if (got[i] != want[i]) return i;
   }
   return n;
}

/* 与其它 API 共用的资源要显式做队列族所有权转移，与 VkSharingMode 无关；VK_QUEUE_FAMILY_EXTERNAL 代表
 * 同一物理设备、同一驱动版本上本实例以外的队列 [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:8051-8065]。
 * mode 为 VKI_COPY_WRITE：image 是本实例新建、尚未交给其它 API 的图像，从 UNDEFINED 转到 GENERAL 后全部子资源
 * 写入 data（原内容不需保留），再以 GENERAL 释放给 VK_QUEUE_FAMILY_EXTERNAL，之后由对方读取。
 * mode 为 VKI_COPY_READ：image 是从对方导入的图像，内容由对方写入；先以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL 获取
 * 所有权，再读出与 data 逐字节比，首个不同的字节写出子资源、平面、行、行内字节与两边的取值。获取时 oldLayout
 * 不能用 UNDEFINED：oldLayout 为 UNDEFINED 的转换允许驱动丢弃内容
 * [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:216-221]，合规的驱动这样做时探针会把正确的导入判成
 * 不一致。D3D11 纹理句柄导入的图像，与外部队列族之间转移时布局只能是 GENERAL（获取另允许 UNDEFINED）
 * [参考: ext-src/vulkan-docs/chapters/synchronization.adoc:7764-7778]；D3D12 资源句柄与本驱动导出的
 * OPAQUE_WIN32 图像规范没有专门的规定，按同一布局 GENERAL 处理 [推断]。
 * mode 为 VKI_COPY_SELF：导出一侧在交给对方之前自读。图像刚以 VKI_COPY_WRITE 写入并释放给外部队列族，这里按
 * VKI_COPY_READ 获取、读出比对，再以 GENERAL 释放回外部队列族，写一行 vk_self=match 或
 * vk_self=mismatch sub=<子资源> plane=<平面> row=<块行> byte=<行内字节> got=<读到> want=<写入>。自读不一致说明
 * Vulkan 一侧本身就错了，调用方判 FAIL 并不再交给对方。子资源号 = 级 + 层 × 级数，与 D3D 的子资源号相同。
 * 两个方向的另一半由 CPU 等待完成来排序：读之前对方已等 GPU 完成，写之后本函数等队列空闲。
 * 返回 1 成功（读与自读为内容一致）；0 失败，失败的步骤已由辅助函数写出，本函数另写一行带格式名的明细 */
#define VKI_IMG_MAX_REGIONS 64u

static int
vki_img_xfer(const char *test_name, const struct vki_img_case *c, VkImage image, const unsigned char *data,
             int mode)
{
   VkBuffer staging = VK_NULL_HANDLE;
   VkDeviceMemory smem = VK_NULL_HANDLE;
   void *map = NULL;
   int coherent = 1;
   int ok = 0;
   const int write = mode == VKI_COPY_WRITE;
   const char *phase = write ? "write" : (mode == VKI_COPY_SELF ? "self_readback" : "readback");
   const VkImageSubresourceRange range = {c->barrier_aspect, 0, c->mips, 0, c->layers};
   const size_t bytes = vki_img_total_bytes(c);
   VkBufferImageCopy regions[VKI_IMG_MAX_REGIONS];
   uint32_t nregions = 0;
   size_t off = 0;
   for (uint32_t l = 0; l < c->layers; l++) {
      for (uint32_t m = 0; m < c->mips; m++) {
         for (uint32_t p = 0; p < c->nplanes; p++) {
            if (nregions == VKI_IMG_MAX_REGIONS) {
               vki_ext_group_printf("test=%s item=%s phase=%s step=too_many_regions\n", test_name, c->item, phase);
               return 0;
            }
            uint32_t tw = c->w >> m, th = c->h >> m;
            tw = tw != 0 ? tw : 1u;
            th = th != 0 ? th : 1u;
            const VkBufferImageCopy r = {
               .bufferOffset = off,
               .imageSubresource = {c->plane[p].aspect, m, l, 1},
               .imageExtent = {(tw + c->plane[p].div - 1u) / c->plane[p].div,
                               (th + c->plane[p].div - 1u) / c->plane[p].div, 1},
            };
            regions[nregions++] = r;
            off += vki_img_sub_bytes(c, p, m);
         }
      }
   }
   /* 辅助函数的第二个参数打印为 tiling=…，格式名另打在明细行 */
   if (!vki_ext_create_staging_buf(test_name, "image", bytes, &staging, &smem, &map, &coherent)) {
      vki_ext_group_printf("test=%s item=%s phase=%s step=staging_buf failed\n", test_name, c->item, phase);
      return 0;
   }
   if (write) {
      memcpy(map, data, bytes);
      if (!coherent) {
         const VkMappedMemoryRange mr = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
         vkFlushMappedMemoryRanges(g_vk, 1, &mr);
      }
   } else {
      memset(map, 0, bytes);
   }
   if (vki_ext_cmd_begin(test_name, "image", phase, NULL, NULL)) {
      if (write) {
         const VkImageMemoryBarrier to_general = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = image,
            .subresourceRange = range,
         };
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                              NULL, 1, &to_general);
         vkCmdCopyBufferToImage(g_cmd, staging, image, VK_IMAGE_LAYOUT_GENERAL, nregions, regions);
         /* 释放：dstAccessMask 在释放一侧不起作用，写 0 */
         const VkImageMemoryBarrier release = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = 0,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = g_qfi,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .image = image,
            .subresourceRange = range,
         };
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL,
                              0, NULL, 1, &release);
      } else {
         /* 获取：srcAccessMask 在获取一侧不起作用，写 0 */
         const VkImageMemoryBarrier acquire = {
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .srcAccessMask = 0,
            .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
            .newLayout = VK_IMAGE_LAYOUT_GENERAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
            .dstQueueFamilyIndex = g_qfi,
            .image = image,
            .subresourceRange = range,
         };
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                              NULL, 1, &acquire);
         vkCmdCopyImageToBuffer(g_cmd, image, VK_IMAGE_LAYOUT_GENERAL, staging, nregions, regions);
         const VkBufferMemoryBarrier to_host = {
            .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
            .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .buffer = staging,
            .size = VK_WHOLE_SIZE,
         };
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, NULL, 1,
                              &to_host, 0, NULL);
         if (mode == VKI_COPY_SELF) {
            /* 自读之后把所有权交回外部队列族，对方正常从外部队列族一侧读取 */
            const VkImageMemoryBarrier release = {
               .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
               .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
               .dstAccessMask = 0,
               .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
               .newLayout = VK_IMAGE_LAYOUT_GENERAL,
               .srcQueueFamilyIndex = g_qfi,
               .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
               .image = image,
               .subresourceRange = range,
            };
            vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                                 NULL, 0, NULL, 1, &release);
         }
      }
      if (vki_ext_cmd_end_submit_wait(test_name, "image", phase, NULL, NULL)) {
         if (write) {
            ok = 1;
         } else {
            if (!coherent) {
               const VkMappedMemoryRange mr = {
                  .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
               vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
            }
            const unsigned char *got = (const unsigned char *)map;
            ok = 1;
            off = 0;
            for (uint32_t l = 0; l < c->layers && ok; l++) {
               for (uint32_t m = 0; m < c->mips && ok; m++) {
                  for (uint32_t p = 0; p < c->nplanes && ok; p++) {
                     const size_t n = vki_img_sub_bytes(c, p, m);
                     const size_t i = vki_img_cmp(got + off, data + off, n, c->plane[p].mask24);
                     if (i != n) {
                        uint32_t bw, bh;
                        vki_img_sub_blocks(c, p, m, &bw, &bh);
                        const size_t row = (size_t)bw * c->plane[p].bytes;
                        vki_ext_group_printf("test=%s item=%s %s=mismatch sub=%u plane=%u row=%zu byte=%zu"
                                             " got=0x%02x want=0x%02x\n",
                                             test_name, c->item, mode == VKI_COPY_SELF ? "vk_self" : "vk_readback",
                                             m + l * c->mips, p, i / row, i % row, got[off + i], data[off + i]);
                        ok = 0;
                     }
                     off += n;
                  }
               }
            }
            if (ok) {
               vki_ext_group_printf("test=%s item=%s %s=match\n", test_name, c->item,
                                    mode == VKI_COPY_SELF ? "vk_self" : "vk_readback");
            }
         }
      } else {
         vki_ext_group_printf("test=%s item=%s phase=%s step=submit failed\n", test_name, c->item, phase);
         if (mode == VKI_COPY_SELF) vki_ext_group_printf("test=%s item=%s vk_self=copy_failed\n", test_name, c->item);
      }
   } else {
      vki_ext_group_printf("test=%s item=%s phase=%s step=begin failed\n", test_name, c->item, phase);
      if (mode == VKI_COPY_SELF) vki_ext_group_printf("test=%s item=%s vk_self=copy_failed\n", test_name, c->item);
   }
   vki_ext_destroy_staging_buf(staging, smem, map);
   return ok;
}

/* vki_blk_fmt 一种格式的 64x64、单级、单层、单平面颜色图像形状 */
static struct vki_img_case
vki_blk_case(const struct vki_blk_fmt *f, VkImageUsageFlags usage)
{
   struct vki_img_case c;
   memset(&c, 0, sizeof(c));
   c.item = f->item;
   c.vk = f->vk;
   c.dxgi = f->dxgi;
   c.w = VKI_BLK_W;
   c.h = VKI_BLK_H;
   c.mips = 1;
   c.layers = 1;
   c.block_px = f->block_px;
   c.usage = usage;
   c.tiling = VK_IMAGE_TILING_OPTIMAL;
   c.barrier_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
   c.nplanes = 1;
   c.plane[0].aspect = VK_IMAGE_ASPECT_COLOR_BIT;
   c.plane[0].div = 1;
   c.plane[0].bytes = f->block_bytes;
   return c;
}

/* ---- bc_optimal_import ------------------------------------------------------------------------------------------ */
/* 一种块压缩格式：D3D11 建带共享标志的纹理并写入块数据，导出 NT 句柄，Vulkan 按 OPTIMAL 导入后拷进缓冲逐字节比。
 * 回 1 通过、0 失败、-1 Vulkan 的查询不报这种格式的采样、拷贝或导入（写出查询结果，按规范可跳过）、
 * -2 D3D11 不报这种格式可共享（没有判出结果，整项记 PARTIAL） */
static int
vki_bc_import_case(const struct vki_blk_fmt *f, uint32_t seed, char *why, size_t why_len)
{
   const char *name = "bc_optimal_import";
   const VkImageUsageFlags usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
   const size_t bytes = vki_blk_bytes(f);
   const struct vki_img_case shape = vki_blk_case(f, usage);
   ID3D11Texture2D *tex = NULL;
   HANDLE h_nt = NULL;
   unsigned char *want = NULL;
   struct vki_ext_vk_img im;
   memset(&im, 0, sizeof(im));
   int ok = 0;

   if (!vki_vk_format_supported(name, f->item, f->vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, usage,
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_SRC_BIT,
                                VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT)) {
      snprintf(why, why_len, "%s vulkan_format_unsupported", f->item);
      return -1;
   }

   g_step = "bc_optimal_import.create";
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = VKI_BLK_W;
   td.Height = VKI_BLK_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = f->dxgi;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE; /* 块压缩格式不能作渲染目标 */
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      /* 运行时拒绝共享时，格式的 SHAREABLE 位是第一条线索 */
      D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs2 = {.InFormat = f->dxgi};
      const HRESULT fs_hr = g_d3d->lpVtbl->CheckFeatureSupport(g_d3d, D3D11_FEATURE_FORMAT_SUPPORT2, &fs2,
                                                               sizeof(fs2));
      vki_ext_group_printf("test=%s item=%s dxgi=%u create_hr=0x%08lx format_support2_hr=0x%08lx"
                           " format_support2=0x%x\n",
                           name, f->item, (unsigned)f->dxgi, (unsigned long)hr, (unsigned long)fs_hr,
                           (unsigned)fs2.OutFormatSupport2);
      /* 驱动对这种格式不报 D3D11_FORMAT_SUPPORT2_SHAREABLE 时，运行时在调 D3D 用户态驱动之前就拒绝共享
       * （开发板实测 BC7_UNORM：format_support2=0x200，只有 TILED，create_hr=0x80070057）。块压缩格式不在
       * D3D11.1 保证可共享与扩展共享的格式表里 [参考: ext-src/ms-win32-dxgi-formats-fl111/
       * direct3d-11-1-features.md:150-226]，能力与行为一致，判 SKIP；报了 SHAREABLE 却建不起才是 FAIL */
      if (SUCCEEDED(fs_hr) && (fs2.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_SHAREABLE) == 0) {
         snprintf(why, why_len, "%s d3d11_format_not_shareable", f->item);
         ok = -2;
         goto done;
      }
      snprintf(why, why_len, "%s CreateTexture2D(SHARED_NTHANDLE) hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }
   IDXGIResource1 *res1 = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
   if (SUCCEEDED(hr) && res1 != NULL) {
      hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                            &h_nt);
      res1->lpVtbl->Release(res1);
   }
   vki_ext_group_printf("test=%s item=%s dxgi=%u size=%ux%u row_bytes=%zu handle_hr=0x%08lx\n", name, f->item,
                        (unsigned)f->dxgi, VKI_BLK_W, VKI_BLK_H, vki_blk_row_bytes(f), (unsigned long)hr);
   if (FAILED(hr) || h_nt == NULL) {
      snprintf(why, why_len, "%s CreateSharedHandle hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }

   g_step = "bc_optimal_import.write";
   want = malloc(bytes);
   if (want == NULL) {
      snprintf(why, why_len, "%s out_of_memory", f->item);
      goto done;
   }
   vki_blk_fill(want, f, seed);
   /* 块压缩格式的 SrcRowPitch 是一行块的字节数 */
   g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, want, (UINT)vki_blk_row_bytes(f), 0);
   if (!vki_ext_d3d11_wait_gpu(tex)) {
      snprintf(why, why_len, "%s d3d11_wait_gpu failed", f->item);
      goto done;
   }
   vki_kmt_inspect_nt(name, h_nt);

   g_step = "bc_optimal_import.import";
   if (!vki_ext_import_vk_image(h_nt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, f->vk, VKI_BLK_W, VKI_BLK_H, 1,
                                VK_IMAGE_TILING_OPTIMAL, usage, &im)) {
      vki_ext_log_import_steps(name, "optimal", 1, &im);
      snprintf(why, why_len, "%s import create=%s props=%s alloc=%s bind=%s", f->item, vki_ext_vk_str(im.create_r),
               vki_ext_vk_str(im.props_r), vki_ext_vk_str(im.alloc_r), vki_ext_vk_str(im.bind_r));
      goto done;
   }
   g_step = "bc_optimal_import.readback";
   ok = vki_img_xfer(name, &shape, im.img, want, VKI_COPY_READ);
   if (!ok) snprintf(why, why_len, "%s Vulkan readback mismatch or copy failed", f->item);

done:
   vki_ext_destroy_vk_image(&im);
   free(want);
   if (h_nt != NULL) CloseHandle(h_nt);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   return ok;
}

static void
vki_ext_test_bc_optimal_import(void)
{
   static const struct vki_blk_fmt fmts[] = {
      {"bc1_unorm", DXGI_FORMAT_BC1_UNORM, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 4, 8},
      {"bc7_unorm", DXGI_FORMAT_BC7_UNORM, VK_FORMAT_BC7_UNORM_BLOCK, 4, 16},
   };
   const char *name = "bc_optimal_import";
   g_step = name;
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_fail(name, "D3D11 shared device unavailable");
      return;
   }
   int failed = 0;
   int skipped = 0;
   int unproven = 0;
   char first_fail[192] = "";
   char first_unproven[192] = "";
   for (uint32_t i = 0; i < (uint32_t)(sizeof(fmts) / sizeof(fmts[0])); i++) {
      char why[192] = "";
      const int r = vki_bc_import_case(&fmts[i], 50u + i, why, sizeof(why));
      vki_ext_group_printf("test=%s item=%s result=%d%s%s\n", name, fmts[i].item, r, why[0] ? " detail=" : "", why);
      if (r == 0 && !failed) {
         failed = 1;
         snprintf(first_fail, sizeof(first_fail), "%s", why);
      } else if (r == -1) {
         skipped++;
      } else if (r == -2 && !unproven++) {
         snprintf(first_unproven, sizeof(first_unproven), "%s", why);
      }
   }
   /* 子项只有在 Vulkan 的查询不报时才算按规范跳过；D3D11 不报 SHAREABLE 的一项没有判出结果，整项记 PARTIAL */
   if (failed) vki_ext_fail(name, first_fail);
   else if (unproven) vki_ext_partial(name, first_unproven);
   else if (skipped == (int)(sizeof(fmts) / sizeof(fmts[0])))
      vki_ext_skip(name, "vulkan_format_unsupported", "format_query_supported=0");
   else vki_ext_pass(name);
}

/* ---- vk_export_image_to_d3d11 ----------------------------------------------------------------------------------- */
/* PanVK 建可导出的 OPTIMAL 图像（专用分配、OPAQUE_WIN32），写入已知数据后导出 NT 句柄；D3D11 按
 * ID3D11Device1::OpenSharedResource1 打开成 ID3D11Texture2D，核对 GetDesc（宽高、级数、层数、格式、单采样），再
 * 拷进 staging 逐行比对。打开路径上两处会读分配带的数据：D3D11 运行时读运行时私有数据（本驱动导出时写的 280
 * 字节，二维纹理的旧式描述块按 D3D11 描述写），D3D 用户态驱动的 OpenResource 读资源级私有数据的描述块（按
 * CROSS_API 位）。GetDesc 与内容都对上，说明两处读到的是同一张纹理。明细行写 rt_bytes 的双字原文。
 * 回 1 通过、0 失败、-1 设备不支持这种格式的导出 */
static int
vki_vk_export_image_d3d11_case(const struct vki_blk_fmt *f, uint32_t seed, char *why, size_t why_len)
{
   const char *name = "vk_export_image_to_d3d11";
   /* TRANSFER_SRC 供交出之前的自读；传输用途不换算成 D3D 的资源标志 */
   const VkImageUsageFlags usage =
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   const size_t bytes = vki_blk_bytes(f);
   const struct vki_img_case shape = vki_blk_case(f, usage);
   unsigned char *want = NULL;
   VkImage img = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   HANDLE hnt = NULL;
   ID3D11Device1 *dev1 = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11Texture2D *stg = NULL;
   int ok = 0;

   if (!vki_vk_format_supported(name, f->item, f->vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, usage,
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT,
                                VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) {
      snprintf(why, why_len, "%s vulkan_format_unsupported", f->item);
      return -1;
   }
   if (vkGetMemoryWin32HandleKHR == NULL) {
      snprintf(why, why_len, "%s vkGetMemoryWin32HandleKHR missing", f->item);
      return 0;
   }
   want = malloc(bytes);
   if (want == NULL) {
      snprintf(why, why_len, "%s out_of_memory", f->item);
      return 0;
   }
   vki_blk_fill(want, f, seed);

   g_step = "vk_export_image_to_d3d11.create";
   const VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   const VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = f->vk,
      .extent = {VKI_BLK_W, VKI_BLK_H, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   const char *step = "vkCreateImage";
   VkResult r = vkCreateImage(g_vk, &ici, NULL, &img);
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   if (r == VK_SUCCESS) {
      vkGetImageMemoryRequirements(g_vk, img, &req);
      const uint32_t idx = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      if (idx == UINT32_MAX) {
         snprintf(why, why_len, "%s no device-local memory type in 0x%x", f->item, req.memoryTypeBits);
         goto done;
      }
      const VkMemoryDedicatedAllocateInfo ded = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
         .image = img,
      };
      const VkExportMemoryWin32HandleInfoKHR ew = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
         .pNext = &ded,
         .dwAccess = GENERIC_ALL,
      };
      const VkExportMemoryAllocateInfo em = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
         .pNext = &ew,
         .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      const VkMemoryAllocateInfo ai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .pNext = &em,
         .allocationSize = req.size,
         .memoryTypeIndex = idx,
      };
      step = "vkAllocateMemory";
      r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
   }
   if (r == VK_SUCCESS) {
      step = "vkBindImageMemory";
      r = vkBindImageMemory(g_vk, img, mem, 0);
   }
   if (r == VK_SUCCESS) {
      const VkMemoryGetWin32HandleInfoKHR gi = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
         .memory = mem,
         .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      step = "vkGetMemoryWin32HandleKHR";
      r = vkGetMemoryWin32HandleKHR(g_vk, &gi, &hnt);
   }
   vki_ext_group_printf("test=%s item=%s vk_format=%d req_size=%llu step=%s result=%s nt=%p\n", name, f->item,
                        (int)f->vk, (unsigned long long)req.size, step, vk_result_str(r), hnt);
   if (r != VK_SUCCESS || hnt == NULL) {
      snprintf(why, why_len, "%s %s=%s", f->item, step, vk_result_str(r));
      goto done;
   }

   g_step = "vk_export_image_to_d3d11.write";
   if (!vki_img_xfer(name, &shape, img, want, VKI_COPY_WRITE)) {
      snprintf(why, why_len, "%s Vulkan image write failed", f->item);
      goto done;
   }
   /* 交给 D3D11 之前先在 Vulkan 一侧读回：自读不一致是 Vulkan 一侧的错，不再交对方 */
   g_step = "vk_export_image_to_d3d11.vk_self";
   if (!vki_img_xfer(name, &shape, img, want, VKI_COPY_SELF)) {
      snprintf(why, why_len, "%s Vulkan side vk_self mismatch", f->item);
      goto done;
   }
   /* 两级私有数据与运行时私有数据的原文（rt_bytes 一行） */
   vki_kmt_inspect_nt_priv(name, hnt, NULL);

   g_step = "vk_export_image_to_d3d11.open";
   HRESULT hr = g_d3d->lpVtbl->QueryInterface(g_d3d, &IID_ID3D11Device1, (void **)&dev1);
   if (SUCCEEDED(hr) && dev1 != NULL) {
      hr = dev1->lpVtbl->OpenSharedResource1(dev1, hnt, &IID_ID3D11Texture2D, (void **)&tex);
   }
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s item=%s OpenSharedResource1 hr=0x%08lx\n", name, f->item, (unsigned long)hr);
      snprintf(why, why_len, "%s OpenSharedResource1 hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   tex->lpVtbl->GetDesc(tex, &td);
   const int desc_ok = td.Width == VKI_BLK_W && td.Height == VKI_BLK_H && td.MipLevels == 1 && td.ArraySize == 1 &&
                       td.Format == f->dxgi && td.SampleDesc.Count == 1;
   vki_ext_group_printf("test=%s item=%s GetDesc width=%u height=%u mips=%u array=%u format=%u samples=%u usage=%u"
                        " bind=0x%x cpu=0x%x misc=0x%x match=%d\n",
                        name, f->item, td.Width, td.Height, td.MipLevels, td.ArraySize, (unsigned)td.Format,
                        td.SampleDesc.Count, (unsigned)td.Usage, td.BindFlags, td.CPUAccessFlags, td.MiscFlags,
                        desc_ok);
   if (!desc_ok) {
      snprintf(why, why_len, "%s GetDesc differs (%ux%u format=%u want %ux%u %u)", f->item, td.Width, td.Height,
               (unsigned)td.Format, VKI_BLK_W, VKI_BLK_H, (unsigned)f->dxgi);
      goto done;
   }

   g_step = "vk_export_image_to_d3d11.readback";
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   td.MiscFlags = 0;
   hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      snprintf(why, why_len, "%s staging CreateTexture2D hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }
   g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      snprintf(why, why_len, "%s staging Map hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }
   const size_t rlen = vki_blk_row_bytes(f);
   ok = 1;
   for (size_t y = 0; y < vki_blk_rows(f) && ok; y++) {
      const unsigned char *got = (const unsigned char *)m.pData + y * m.RowPitch;
      for (size_t x = 0; x < rlen; x++) {
         if (got[x] != want[y * rlen + x]) {
            vki_ext_group_printf("test=%s item=%s d3d_readback=mismatch row=%zu byte=%zu got=0x%02x want=0x%02x\n",
                                 name, f->item, y, x, got[x], want[y * rlen + x]);
            ok = 0;
            break;
         }
      }
   }
   g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, 0);
   if (ok) vki_ext_group_printf("test=%s item=%s d3d_readback=match\n", name, f->item);
   else snprintf(why, why_len, "%s D3D11 readback mismatch", f->item);

done:
   if (stg != NULL) stg->lpVtbl->Release(stg);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   if (dev1 != NULL) dev1->lpVtbl->Release(dev1);
   if (hnt != NULL) CloseHandle(hnt);
   if (img != VK_NULL_HANDLE || mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (img != VK_NULL_HANDLE) vkDestroyImage(g_vk, img, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   free(want);
   return ok;
}

static void
vki_ext_test_vk_export_image_to_d3d11(void)
{
   static const struct vki_blk_fmt fmt = {"r8g8b8a8_unorm", DXGI_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, 1,
                                          4};
   const char *name = "vk_export_image_to_d3d11";
   char why[192] = "";
   g_step = name;
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_fail(name, "D3D11 shared device unavailable");
      return;
   }
   const int r = vki_vk_export_image_d3d11_case(&fmt, 70u, why, sizeof(why));
   vki_ext_group_printf("test=%s item=%s result=%d%s%s\n", name, fmt.item, r, why[0] ? " detail=" : "", why);
   if (r > 0) vki_ext_pass(name);
   else if (r < 0) vki_ext_skip(name, "vulkan_format_unsupported", "format_query_supported=0");
   else vki_ext_fail(name, why);
}

/* ---- 5. keyed_mutex_nt / keyed_mutex_kmt 与 6. km_fact ---------------------------------------------------- */
/* 键控互斥交接里 Vulkan 一侧的一步，作用在已导入的 IOP_W x IOP_H B8G8R8A8 图像上：读出 D3D 写入的图样与 want_a 比对，
 * 写入 want_b，再以 GENERAL 释放回外部队列族。取得 acq_key 带在含命令的那次提交上；rel_queue 为 VK_NULL_HANDLE
 * 时释放 rel_key 带在同一次提交上，否则放在 rel_queue 上另一次不带命令的提交上。跨队列释放时探针不另加信号量：
 * 释放必须排在取得那次提交的命令之后，由驱动保证。sub_r、rel_r、wait_r 记各步返回码，未执行为 VK_RESULT_MAX_ENUM。 */
struct vki_km_handoff {
   uint64_t acq_key;
   uint32_t acq_ms;
   uint64_t rel_key;
   VkQueue rel_queue;
   VkResult sub_r;
   VkResult rel_r;
   VkResult wait_r;
};

/* 返回 1：提交与等待都成功，且读出的内容与 want_a 一致 */
static int
vki_km_vk_handoff(const char *test_name, const char *tname, const struct vki_ext_vk_img *im,
                  const unsigned char *want_a, const unsigned char *want_b, struct vki_km_handoff *h)
{
   const size_t img_bytes = (size_t)IOP_W * IOP_H * 4u;
   h->sub_r = VK_RESULT_MAX_ENUM;
   h->rel_r = VK_RESULT_MAX_ENUM;
   h->wait_r = VK_RESULT_MAX_ENUM;
   VkBuffer sbuf = VK_NULL_HANDLE;
   VkDeviceMemory smem = VK_NULL_HANDLE;
   void *smap = NULL;
   int coherent = 1;
   int read_ok = 0;
   if (!vki_ext_create_staging_buf(test_name, tname, img_bytes * 2u, &sbuf, &smem, &smap, &coherent)) return 0;
   memset(smap, 0, img_bytes);
   memcpy((unsigned char *)smap + img_bytes, want_b, img_bytes);
   if (!coherent) {
      const VkMappedMemoryRange mr = {
         .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
      vkFlushMappedMemoryRanges(g_vk, 1, &mr);
   }

   /* 读 D3D 写入的图样之前以 GENERAL 从 VK_QUEUE_FAMILY_EXTERNAL 获取所有权，写完以 GENERAL 释放回去
    * （规范依据见 vki_ext_bidir_rgba 的方向一） */
   const VkImageMemoryBarrier b_in = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = 0,
      .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .dstQueueFamilyIndex = g_qfi,
      .image = im->img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferImageCopy reg_read = {
      .bufferOffset = 0,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {IOP_W, IOP_H, 1},
   };
   const VkImageMemoryBarrier b_mid = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .image = im->img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferImageCopy reg_write = {
      .bufferOffset = img_bytes,
      .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
      .imageExtent = {IOP_W, IOP_H, 1},
   };
   const VkImageMemoryBarrier b_out = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = 0,
      .oldLayout = VK_IMAGE_LAYOUT_GENERAL,
      .newLayout = VK_IMAGE_LAYOUT_GENERAL,
      .srcQueueFamilyIndex = g_qfi,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL,
      .image = im->img,
      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1},
   };
   const VkBufferMemoryBarrier b_host = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
      .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
      .buffer = sbuf,
      .offset = 0,
      .size = img_bytes,
   };

   if (vki_ext_cmd_begin(test_name, tname, "keyed_mutex", NULL, NULL)) {
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0,
                           NULL, 1, &b_in);
      vkCmdCopyImageToBuffer(g_cmd, im->img, VK_IMAGE_LAYOUT_GENERAL, sbuf, 1, &reg_read);
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                           1, &b_mid);
      vkCmdCopyBufferToImage(g_cmd, sbuf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &reg_write);
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           VK_PIPELINE_STAGE_HOST_BIT | VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 1, &b_host,
                           1, &b_out);
      const VkResult end_r = vkEndCommandBuffer(g_cmd);
      if (end_r != VK_SUCCESS) {
         vki_ext_group_printf("test=%s tiling=%s phase=keyed_mutex step=vkEndCommandBuffer result=%s\n", test_name,
                              tname, vk_result_str(end_r));
      } else {
         const int split = h->rel_queue != VK_NULL_HANDLE;
         const VkWin32KeyedMutexAcquireReleaseInfoKHR km_info = {
            .sType = VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,
            .acquireCount = 1,
            .pAcquireSyncs = &im->mem,
            .pAcquireKeys = &h->acq_key,
            .pAcquireTimeouts = &h->acq_ms,
            .releaseCount = split ? 0u : 1u,
            .pReleaseSyncs = split ? NULL : &im->mem,
            .pReleaseKeys = split ? NULL : &h->rel_key,
         };
         const VkSubmitInfo si = {
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .pNext = &km_info,
            .commandBufferCount = 1,
            .pCommandBuffers = &g_cmd,
         };
         h->sub_r = vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
         if (h->sub_r == VK_SUCCESS && split) {
            const VkWin32KeyedMutexAcquireReleaseInfoKHR rel_info = {
               .sType = VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,
               .releaseCount = 1,
               .pReleaseSyncs = &im->mem,
               .pReleaseKeys = &h->rel_key,
            };
            const VkSubmitInfo rsi = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &rel_info};
            h->rel_r = vkQueueSubmit(h->rel_queue, 1, &rsi, VK_NULL_HANDLE);
         }
         if (h->sub_r == VK_SUCCESS && (!split || h->rel_r == VK_SUCCESS)) {
            h->wait_r = vkQueueWaitIdle(g_queue);
            if (h->wait_r == VK_SUCCESS && split) h->wait_r = vkQueueWaitIdle(h->rel_queue);
            if (h->wait_r == VK_SUCCESS) {
               if (!coherent) {
                  const VkMappedMemoryRange mr = {
                     .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
                  vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
               }
               read_ok = pattern_match((const unsigned char *)smap, want_a, IOP_W, IOP_H, test_name);
            }
         }
      }
   }
   vki_ext_destroy_staging_buf(sbuf, smem, smap);
   return read_ok;
}

/* 一次不带命令的提交，带键控互斥的取得（acquire 非 0 时）与释放（release 非 0 时）；提交成功后等队列空闲。
 * 返回提交的结果，命令缓冲录不出时为 VK_RESULT_MAX_ENUM。 */
static VkResult
vki_km_submit_empty(const char *test_name, const char *tname, const char *phase, VkDeviceMemory mem, int acquire,
                    uint64_t acq_key, uint32_t acq_ms, int release, uint64_t rel_key, VkResult *wait_r)
{
   *wait_r = VK_RESULT_MAX_ENUM;
   if (!vki_ext_cmd_begin(test_name, tname, phase, NULL, NULL)) return VK_RESULT_MAX_ENUM;
   const VkResult end_r = vkEndCommandBuffer(g_cmd);
   if (end_r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s tiling=%s phase=%s step=vkEndCommandBuffer result=%s\n", test_name, tname, phase,
                           vk_result_str(end_r));
      return VK_RESULT_MAX_ENUM;
   }
   const VkWin32KeyedMutexAcquireReleaseInfoKHR km_info = {
      .sType = VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,
      .acquireCount = acquire ? 1u : 0u,
      .pAcquireSyncs = acquire ? &mem : NULL,
      .pAcquireKeys = acquire ? &acq_key : NULL,
      .pAcquireTimeouts = acquire ? &acq_ms : NULL,
      .releaseCount = release ? 1u : 0u,
      .pReleaseSyncs = release ? &mem : NULL,
      .pReleaseKeys = release ? &rel_key : NULL,
   };
   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .pNext = &km_info,
      .commandBufferCount = 1,
      .pCommandBuffers = &g_cmd,
   };
   const VkResult r = vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
   if (r == VK_SUCCESS) *wait_r = vkQueueWaitIdle(g_queue);
   return r;
}

/* 执行一次带键控互斥交接的双向拷贝：D3D11 AcquireSync(0) 写 A ReleaseSync(1) -> Vulkan 取 1 写 B 放 2 -> D3D11 取 2 读回 */
static void
vki_ext_run_keyed_mutex_case(const char *test_name, int is_nt, uint32_t seed_a, uint32_t seed_b,
                             ID3D11Texture2D **keep_tex, IDXGIKeyedMutex **keep_km, HANDLE *keep_nt)
{
   g_step = test_name;
   if (keep_tex != NULL) {
      *keep_tex = NULL;
      *keep_km = NULL;
      *keep_nt = NULL;
   }
   if (g_d3d == NULL || g_ctx == NULL) {
      if (!g_ext_has_keyed_mutex) {
         vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      } else {
         vki_ext_fail(test_name, "D3D11 shared device unavailable");
      }
      return;
   }

   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = IOP_W;
   td.Height = IOP_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = is_nt ? (D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE)
                        : D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

   ID3D11Texture2D *tex = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s create_hr=0x%08lx\n", test_name, (unsigned long)hr);
      if (!g_ext_has_keyed_mutex) {
         vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      } else {
         vki_ext_fail(test_name, "CreateTexture2D(KEYEDMUTEX) failed");
      }
      return;
   }

   IDXGIKeyedMutex *km = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIKeyedMutex, (void **)&km);
   if (FAILED(hr) || km == NULL) {
      vki_ext_group_printf("test=%s qi_keyed_mutex_hr=0x%08lx\n", test_name, (unsigned long)hr);
      tex->lpVtbl->Release(tex);
      if (!g_ext_has_keyed_mutex) {
         vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      } else {
         vki_ext_fail(test_name, "QueryInterface(IDXGIKeyedMutex) failed");
      }
      return;
   }

   HANDLE share_h = NULL;
   if (is_nt) {
      IDXGIResource1 *res1 = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
      if (SUCCEEDED(hr) && res1 != NULL) {
         hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                               &share_h);
         res1->lpVtbl->Release(res1);
      }
   } else {
      IDXGIResource *res0 = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res0);
      if (SUCCEEDED(hr) && res0 != NULL) {
         hr = res0->lpVtbl->GetSharedHandle(res0, &share_h);
         res0->lpVtbl->Release(res0);
      }
   }
   if (FAILED(hr) || share_h == NULL) {
      vki_ext_group_printf("test=%s handle_hr=0x%08lx\n", test_name, (unsigned long)hr);
      km->lpVtbl->Release(km);
      tex->lpVtbl->Release(tex);
      if (!g_ext_has_keyed_mutex) {
         vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      } else {
         vki_ext_fail(test_name, "shared handle failed");
      }
      return;
   }

   /* 设备未提供 VK_KHR_win32_keyed_mutex 时本子测试记 SKIP；NT 纹理仍先 ReleaseSync(0) 留给 km_fact */
   if (!g_ext_has_keyed_mutex) {
      if (keep_tex != NULL) {
         if (km->lpVtbl->AcquireSync(km, 0, 1000) == S_OK) {
            g_ctx->lpVtbl->Flush(g_ctx);
            (void)km->lpVtbl->ReleaseSync(km, 0);
         }
         *keep_tex = tex;
         *keep_km = km;
         *keep_nt = share_h;
      } else {
         if (is_nt) {
            CloseHandle(share_h);
         }
         km->lpVtbl->Release(km);
         tex->lpVtbl->Release(tex);
      }
      vki_ext_group_printf("test=%s skip=no_extension\n", test_name);
      vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      return;
   }

   const size_t img_bytes = (size_t)IOP_W * IOP_H * 4u;
   unsigned char *want_a = malloc(img_bytes);
   unsigned char *want_b = malloc(img_bytes);
   if (want_a == NULL || want_b == NULL) {
      free(want_b);
      free(want_a);
      if (is_nt) {
         CloseHandle(share_h);
      }
      km->lpVtbl->Release(km);
      tex->lpVtbl->Release(tex);
      vki_ext_fail(test_name, "out_of_memory");
      return;
   }
   pattern_fill(want_a, IOP_W, IOP_H, seed_a);
   pattern_fill(want_b, IOP_W, IOP_H, seed_b);

   /* 1. D3D11 AcquireSync(0) -> 写入图样 A -> ReleaseSync(1) */
   HRESULT acq0_hr = km->lpVtbl->AcquireSync(km, 0, 5000);
   int rel1_ran = 0;
   HRESULT rel1_hr = S_OK;
   if (acq0_hr == S_OK) {
      g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, want_a, IOP_W * 4u, 0);
      g_ctx->lpVtbl->Flush(g_ctx);
      rel1_hr = km->lpVtbl->ReleaseSync(km, 1);
      rel1_ran = 1;
   }
   if (acq0_hr != S_OK || !rel1_ran || rel1_hr != S_OK) {
      char rel1_s[16];
      vki_ext_group_printf("test=%s d3d_acq0=0x%08lx d3d_rel1=%s\n", test_name, (unsigned long)acq0_hr,
             vki_ext_hr_str(rel1_ran, rel1_hr, rel1_s));
      free(want_b);
      free(want_a);
      if (is_nt) {
         CloseHandle(share_h);
      }
      km->lpVtbl->Release(km);
      tex->lpVtbl->Release(tex);
      vki_ext_fail(test_name, "D3D11 AcquireSync(0)/ReleaseSync(1) failed");
      return;
   }

   /* 2. Vulkan 导入图像，单次提交包含 VkWin32KeyedMutexAcquireReleaseInfoKHR（取 1 超时 5000 ms，放 2） */
   const VkExternalMemoryHandleTypeFlagBits htype = is_nt ? VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT
                                                          : VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT;
   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   struct vki_ext_vk_img im;
   int vk_submitted = 0;
   int dir1_ok = 0;
   int dir2_ok = 0;
   VkResult sub_r = VK_RESULT_MAX_ENUM;
   VkResult wait_r = VK_RESULT_MAX_ENUM;

   if (!vki_ext_import_vk_image(share_h, htype, VK_FORMAT_B8G8R8A8_UNORM, IOP_W, IOP_H, 1, tiling,
                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im)) {
      vki_ext_log_import_steps(test_name, tname, 1, &im);
   } else {
      struct vki_km_handoff ho = {.acq_key = 1, .acq_ms = 5000, .rel_key = 2};
      dir1_ok = vki_km_vk_handoff(test_name, tname, &im, want_a, want_b, &ho);
      sub_r = ho.sub_r;
      wait_r = ho.wait_r;
      vk_submitted = sub_r == VK_SUCCESS && wait_r == VK_SUCCESS;
      vki_ext_destroy_vk_image(&im);
   }

   /* 3. D3D11 AcquireSync(2, 5000) 读回 Vulkan 写入的图样 B，并最终 ReleaseSync(0) 让出键 0 */
   int acq2_ran = 0;
   HRESULT acq2_hr = S_OK;
   if (vk_submitted) {
      acq2_hr = km->lpVtbl->AcquireSync(km, 2, 5000);
      acq2_ran = 1;
      if (acq2_hr == S_OK) {
         unsigned char *got_b = vki_ext_d3d11_readback_rgba(tex, IOP_W, IOP_H, test_name);
         const HRESULT rel0_hr = km->lpVtbl->ReleaseSync(km, 0);
         if (rel0_hr != S_OK) {
            vki_ext_group_printf("test=%s d3d_rel0=0x%08lx\n", test_name, (unsigned long)rel0_hr);
         }
         if (got_b != NULL) {
            dir2_ok = pattern_match(got_b, want_b, IOP_W, IOP_H, test_name);
            free(got_b);
         }
      }
   } else {
      /* Vulkan 未完成键 1->2 交接时，由 D3D11 收回键 1（若已提交但等待失败则同时尝试键 2）并复位到键 0 */
      if (km->lpVtbl->AcquireSync(km, 1, 500) == S_OK ||
          (sub_r == VK_SUCCESS && km->lpVtbl->AcquireSync(km, 2, 500) == S_OK)) {
         (void)km->lpVtbl->ReleaseSync(km, 0);
      }
   }

   char acq2_s[16];
   vki_ext_group_printf("test=%s vk_submit=%s vk_wait=%s d3d_acq2=%s d3d11_to_vk=%d vk_to_d3d11=%d\n", test_name,
          vki_ext_vk_str(sub_r), vki_ext_vk_str(wait_r), vki_ext_hr_str(acq2_ran, acq2_hr, acq2_s), dir1_ok, dir2_ok);

   free(want_b);
   free(want_a);

   if (keep_tex != NULL) {
      *keep_tex = tex;
      *keep_km = km;
      *keep_nt = share_h;
   } else {
      if (is_nt) {
         CloseHandle(share_h);
      }
      km->lpVtbl->Release(km);
      tex->lpVtbl->Release(tex);
   }

   if (dir1_ok && dir2_ok) {
      vki_ext_pass(test_name);
   } else {
      vki_ext_fail(test_name, "keyed mutex acquire/release or readback failed");
   }
}

/* 6. km_fact：经自建 D3DKMT 设备打开 NT 键控互斥纹理，记录句柄、CPU 信号同步对象与 D3D11 AcquireSync(1) 结果 */
static void
vki_ext_test_km_fact(ID3D11Texture2D *tex, IDXGIKeyedMutex *km, HANDLE h_nt)
{
   g_step = "km_fact";
   if (tex == NULL || km == NULL || h_nt == NULL || !g_vki_kmt.ready) {
      vki_ext_group_printf("test=km_fact setup_missing tex=%p km=%p nt=%p kmt_ready=%d\n", (void *)tex, (void *)km,
             h_nt, g_vki_kmt.ready);
      vki_ext_pass("km_fact");
      return;
   }

   D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE qr;
   memset(&qr, 0, sizeof(qr));
   qr.hDevice = g_vki_kmt.hdevice;
   qr.hNtHandle = h_nt;
   const NTSTATUS qnt = g_vki_kmt.QueryResourceInfoFromNtHandle(&qr);
   if (qnt != 0 || qr.NumAllocations == 0 || qr.NumAllocations > 16) {
      vki_ext_group_printf("test=km_fact query_nt=0x%08lx NumAllocations=%u\n", (unsigned long)qnt,
             (unsigned)qr.NumAllocations);
      vki_ext_pass("km_fact");
      return;
   }

   D3DDDI_OPENALLOCATIONINFO2 *oi = calloc(qr.NumAllocations, sizeof(*oi));
   void *rt_buf = qr.PrivateRuntimeDataSize ? calloc(1, qr.PrivateRuntimeDataSize) : NULL;
   void *res_buf = qr.ResourcePrivateDriverDataSize ? calloc(1, qr.ResourcePrivateDriverDataSize) : NULL;
   void *tot_buf = qr.TotalPrivateDriverDataSize ? calloc(1, qr.TotalPrivateDriverDataSize) : NULL;

   if (oi != NULL && (!qr.PrivateRuntimeDataSize || rt_buf != NULL) &&
       (!qr.ResourcePrivateDriverDataSize || res_buf != NULL) &&
       (!qr.TotalPrivateDriverDataSize || tot_buf != NULL)) {
      D3DKMT_OPENRESOURCEFROMNTHANDLE orr;
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_vki_kmt.hdevice;
      orr.hNtHandle = h_nt;
      orr.NumAllocations = qr.NumAllocations;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = qr.PrivateRuntimeDataSize;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = qr.ResourcePrivateDriverDataSize;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = qr.TotalPrivateDriverDataSize;

      const NTSTATUS open_nt = g_vki_kmt.OpenResourceFromNtHandle(&orr);
      int acq_ran = 0, sig_ran = 0, rel_ran = 0, d3d_acq1_ran = 0;
      NTSTATUS acq_nt = 0, sig_nt = 0, rel_nt = 0;
      UINT64 fence_val = 0;
      HRESULT d3d_acq1_hr = S_OK;

      if (open_nt == 0 && orr.hKeyedMutex != 0) {
         LARGE_INTEGER to;
         to.QuadPart = -10000000LL; /* 1000 ms 相对超时（100 ns 单位） */
         D3DKMT_ACQUIREKEYEDMUTEX2 acq;
         memset(&acq, 0, sizeof(acq));
         acq.hKeyedMutex = orr.hKeyedMutex;
         acq.Key = 0;
         acq.pTimeout = &to;
         acq_nt = g_vki_kmt.AcquireKeyedMutex2(&acq);
         acq_ran = 1;
         fence_val = acq.FenceValue;

         if (acq_nt == 0) {
            const UINT64 next_val = fence_val + 1ull;
            if (orr.hSyncObject != 0) {
               D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU sig;
               memset(&sig, 0, sizeof(sig));
               sig.hDevice = g_vki_kmt.hdevice;
               sig.ObjectCount = 1;
               sig.ObjectHandleArray = &orr.hSyncObject;
               sig.FenceValueArray = &next_val;
               sig_nt = g_vki_kmt.SignalSynchronizationObjectFromCpu(&sig);
               sig_ran = 1;
            }

            D3DKMT_RELEASEKEYEDMUTEX2 rel;
            memset(&rel, 0, sizeof(rel));
            rel.hKeyedMutex = orr.hKeyedMutex;
            rel.Key = 1;
            rel.FenceValue = next_val;
            rel_nt = g_vki_kmt.ReleaseKeyedMutex2(&rel);
            rel_ran = 1;
            if (rel_nt != 0) {
               /* 若使用 FenceValue + 1 释放失败，按原 FenceValue 释放键 1 以防互斥保持锁定 */
               rel.FenceValue = fence_val;
               (void)g_vki_kmt.ReleaseKeyedMutex2(&rel);
            }
         }

         d3d_acq1_hr = km->lpVtbl->AcquireSync(km, 1, 1000);
         d3d_acq1_ran = 1;
         if (d3d_acq1_hr == S_OK) {
            (void)km->lpVtbl->ReleaseSync(km, 0);
         }
      }

      char acq_s[16], sig_s[16], rel_s[16], d3d_s[16], fv_s[32];
      if (acq_ran && acq_nt == 0) {
         snprintf(fv_s, sizeof(fv_s), "%llu", (unsigned long long)fence_val);
      } else {
         snprintf(fv_s, sizeof(fv_s), "n/a");
      }
      vki_ext_group_printf("test=km_fact open_nt=0x%08lx hResource=0x%x hKeyedMutex=0x%x hSyncObject=0x%x"
             " acq0_nt=%s FenceValue=%s sig_cpu_nt=%s rel1_nt=%s d3d11_acq1_hr=%s\n",
             (unsigned long)open_nt, (unsigned)orr.hResource, (unsigned)orr.hKeyedMutex, (unsigned)orr.hSyncObject,
             vki_ext_hr_str(acq_ran, acq_nt, acq_s), fv_s, vki_ext_hr_str(sig_ran, sig_nt, sig_s),
             vki_ext_hr_str(rel_ran, rel_nt, rel_s), vki_ext_hr_str(d3d_acq1_ran, d3d_acq1_hr, d3d_s));

      if (open_nt == 0) {
         vki_kmt_close_opened(orr.hResource, orr.hKeyedMutex, orr.hSyncObject);
      }
   } else {
      vki_ext_group_printf("test=km_fact open_nt=n/a reason=out_of_memory\n");
   }

   free(tot_buf);
   free(res_buf);
   free(rt_buf);
   free(oi);
   vki_ext_pass("km_fact");
}

/* ---- 7. km_fact2 / km_kmt_fact / keyed_mutex_timeout ------------------------------------------------------- */
/* 以下三个子项各自新建 256x256 B8G8R8A8_UNORM 键控互斥纹理，避免与前序子测试的键状态互相影响。 */
static int
vki_ext_create_keyed_tex(const char *test_name, int is_nt, ID3D11Texture2D **tex_out, IDXGIKeyedMutex **km_out,
                         HANDLE *handle_out)
{
   *tex_out = NULL;
   *km_out = NULL;
   *handle_out = NULL;

   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = IOP_W;
   td.Height = IOP_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = is_nt ? (D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE)
                        : D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;

   ID3D11Texture2D *tex = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s create_hr=0x%08lx\n", test_name, (unsigned long)hr);
      return 0;
   }

   IDXGIKeyedMutex *km = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIKeyedMutex, (void **)&km);
   if (FAILED(hr) || km == NULL) {
      vki_ext_group_printf("test=%s qi_keyed_mutex_hr=0x%08lx\n", test_name, (unsigned long)hr);
      tex->lpVtbl->Release(tex);
      return 0;
   }

   HANDLE shared = NULL;
   if (is_nt) {
      IDXGIResource1 *res1 = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
      if (SUCCEEDED(hr) && res1 != NULL) {
         hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                               &shared);
         res1->lpVtbl->Release(res1);
      }
   } else {
      IDXGIResource *res0 = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res0);
      if (SUCCEEDED(hr) && res0 != NULL) {
         hr = res0->lpVtbl->GetSharedHandle(res0, &shared);
         res0->lpVtbl->Release(res0);
      }
   }
   if (FAILED(hr) || shared == NULL) {
      vki_ext_group_printf("test=%s handle_hr=0x%08lx is_nt=%d\n", test_name, (unsigned long)hr, is_nt);
      km->lpVtbl->Release(km);
      tex->lpVtbl->Release(tex);
      return 0;
   }

   *tex_out = tex;
   *km_out = km;
   *handle_out = shared;
   return 1;
}

/* 新建一张不带键控互斥的 KMT 共享纹理，作为 KMT 键控互斥纹理运行时私有数据的对照。全局句柄不关闭。 */
static int
vki_ext_create_plain_kmt_tex(const char *test_name, ID3D11Texture2D **tex_out, HANDLE *handle_out)
{
   *tex_out = NULL;
   *handle_out = NULL;

   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = IOP_W;
   td.Height = IOP_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

   ID3D11Texture2D *tex = NULL;
   HRESULT hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s create_plain_hr=0x%08lx\n", test_name, (unsigned long)hr);
      return 0;
   }

   IDXGIResource *res0 = NULL;
   HANDLE shared = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res0);
   if (SUCCEEDED(hr) && res0 != NULL) {
      hr = res0->lpVtbl->GetSharedHandle(res0, &shared);
      res0->lpVtbl->Release(res0);
   }
   if (FAILED(hr) || shared == NULL) {
      vki_ext_group_printf("test=%s plain_handle_hr=0x%08lx\n", test_name, (unsigned long)hr);
      tex->lpVtbl->Release(tex);
      return 0;
   }

   *tex_out = tex;
   *handle_out = shared;
   return 1;
}

/* 打开一次共享资源：is_nt 为 1 时按 NT 句柄打开，否则按全局句柄。按查询到的长度分配运行时私有数据、
 * 资源级与分配级私有数据的缓冲；私有数据缓冲必须有对应大小，长度非 0 而指针为空时运行时回 STATUS_INVALID_PARAMETER。
 * 打开得到的句柄由调用方经 vki_kmt_close_opened 关闭，运行时私有数据由调用方 free。 */
struct vki_kmt_opened {
   NTSTATUS status;
   D3DKMT_HANDLE hres;
   D3DKMT_HANDLE hkm;
   D3DKMT_HANDLE hsync;
   void *rt;
   UINT rt_len;
};

static void
vki_kmt_open_shared(const char *test_name, int is_nt, HANDLE hnt, D3DKMT_HANDLE hglobal, struct vki_kmt_opened *o)
{
   memset(o, 0, sizeof(*o));
   o->status = -1;

   UINT num = 0, rt_size = 0, res_size = 0, tot_size = 0;
   if (is_nt) {
      D3DKMT_QUERYRESOURCEINFOFROMNTHANDLE qr;
      memset(&qr, 0, sizeof(qr));
      qr.hDevice = g_vki_kmt.hdevice;
      qr.hNtHandle = hnt;
      o->status = g_vki_kmt.QueryResourceInfoFromNtHandle(&qr);
      num = qr.NumAllocations;
      rt_size = qr.PrivateRuntimeDataSize;
      res_size = qr.ResourcePrivateDriverDataSize;
      tot_size = qr.TotalPrivateDriverDataSize;
   } else {
      D3DKMT_QUERYRESOURCEINFO qr;
      memset(&qr, 0, sizeof(qr));
      qr.hDevice = g_vki_kmt.hdevice;
      qr.hGlobalShare = hglobal;
      o->status = g_vki_kmt.QueryResourceInfo(&qr);
      num = qr.NumAllocations;
      rt_size = qr.PrivateRuntimeDataSize;
      res_size = qr.ResourcePrivateDriverDataSize;
      tot_size = qr.TotalPrivateDriverDataSize;
   }
   vki_ext_group_printf("test=%s source=%s query_nt=0x%08lx NumAllocations=%u rt_priv_bytes=%u"
          " res_priv_bytes=%u tot_priv_bytes=%u\n",
          test_name, is_nt ? "nt" : "global", (unsigned long)o->status, (unsigned)num, (unsigned)rt_size,
          (unsigned)res_size, (unsigned)tot_size);
   if (o->status != 0 || num == 0 || num > 16) {
      return;
   }

   D3DDDI_OPENALLOCATIONINFO2 *oi = calloc(num, sizeof(*oi));
   void *rt_buf = rt_size != 0 ? calloc(1, rt_size) : NULL;
   void *res_buf = res_size != 0 ? calloc(1, res_size) : NULL;
   void *tot_buf = tot_size != 0 ? calloc(1, tot_size) : NULL;
   if (oi == NULL || (rt_size != 0 && rt_buf == NULL) || (res_size != 0 && res_buf == NULL) ||
       (tot_size != 0 && tot_buf == NULL)) {
      vki_ext_group_printf("test=%s source=%s open=n/a reason=out_of_memory\n", test_name, is_nt ? "nt" : "global");
      free(tot_buf);
      free(res_buf);
      free(rt_buf);
      free(oi);
      o->status = -1;
      return;
   }

   if (is_nt) {
      D3DKMT_OPENRESOURCEFROMNTHANDLE orr;
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_vki_kmt.hdevice;
      orr.hNtHandle = hnt;
      orr.NumAllocations = num;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = rt_buf != NULL ? rt_size : 0;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = res_buf != NULL ? res_size : 0;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = tot_buf != NULL ? tot_size : 0;
      o->status = g_vki_kmt.OpenResourceFromNtHandle(&orr);
      o->hres = orr.hResource;
      o->hkm = orr.hKeyedMutex;
      o->hsync = orr.hSyncObject;
      if (o->status != 0) {
         /* 打开失败时出参不成立，按 0 记录，避免下游把残留值当作可用句柄 */
         o->hres = 0;
         o->hkm = 0;
         o->hsync = 0;
      }
      vki_ext_group_printf("test=%s source=nt open_nt=0x%08lx hResource=0x%x hKeyedMutex=0x%x hSyncObject=0x%x\n",
             test_name, (unsigned long)o->status, (unsigned)o->hres, (unsigned)o->hkm, (unsigned)o->hsync);
   } else {
      D3DKMT_OPENRESOURCE orr;
      memset(&orr, 0, sizeof(orr));
      orr.hDevice = g_vki_kmt.hdevice;
      orr.hGlobalShare = hglobal;
      orr.NumAllocations = num;
      orr.pOpenAllocationInfo2 = oi;
      orr.pPrivateRuntimeData = rt_buf;
      orr.PrivateRuntimeDataSize = rt_buf != NULL ? rt_size : 0;
      orr.pResourcePrivateDriverData = res_buf;
      orr.ResourcePrivateDriverDataSize = res_buf != NULL ? res_size : 0;
      orr.pTotalPrivateDriverDataBuffer = tot_buf;
      orr.TotalPrivateDriverDataBufferSize = tot_buf != NULL ? tot_size : 0;
      o->status = g_vki_kmt.OpenResource2(&orr);
      o->hres = orr.hResource;
      if (o->status != 0) {
         o->hres = 0;
      }
      vki_ext_group_printf("test=%s source=global open2_nt=0x%08lx hResource=0x%x\n", test_name,
             (unsigned long)o->status, (unsigned)o->hres);
   }

   if (o->status == 0 && rt_buf != NULL) {
      o->rt = rt_buf;
      o->rt_len = rt_size;
      rt_buf = NULL;
   }

   free(tot_buf);
   free(res_buf);
   free(rt_buf);
   free(oi);
}

/* 读出一次共享资源的运行时私有数据副本；打开得到的句柄读完即关闭，缓冲由调用方 free。 */
static void *
vki_kmt_read_runtime_data(const char *test_name, int is_nt, HANDLE hnt, D3DKMT_HANDLE hglobal, UINT *len_out)
{
   *len_out = 0;
   struct vki_kmt_opened op;
   vki_kmt_open_shared(test_name, is_nt, hnt, hglobal, &op);
   if (op.status == 0) {
      vki_kmt_close_opened(op.hres, op.hkm, op.hsync);
   }
   void *rt = op.rt;
   *len_out = rt != NULL ? op.rt_len : 0;
   return rt;
}

/* 把运行时私有数据按 4 字节一组输出，供按偏移比对两张纹理的差异。 */
static void
vki_kmt_print_runtime_data(const char *test_name, const char *source, const void *buf, UINT len)
{
   vki_ext_group_printf("test=%s source=%s rt_bytes=%u dwords=", test_name, source, (unsigned)len);
   if (buf == NULL || len < 4) {
      printf("n/a");
   } else {
      for (UINT i = 0; i + 4 <= len; i += 4) {
         uint32_t v;
         memcpy(&v, (const uint8_t *)buf + i, sizeof(v));
         printf(" %08x", (unsigned)v);
      }
   }
   printf("\n");
}

/* km_fact2：记录键控互斥同步对象的类别（CPU 等待、CPU 信号、D3D11 一侧能否取得释放的键）与释放时是否要交回私有数据。 */
static void
vki_ext_test_km_fact2(void)
{
   g_step = "km_fact2";
   if (g_d3d == NULL || g_ctx == NULL || !g_vki_kmt.ready) {
      vki_ext_group_printf("test=km_fact2 setup_missing d3d=%p ctx=%p kmt_ready=%d\n", (void *)g_d3d, (void *)g_ctx,
             g_vki_kmt.ready);
      vki_ext_pass("km_fact2");
      return;
   }

   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h_nt = NULL;
   if (!vki_ext_create_keyed_tex("km_fact2", 1, &tex, &km, &h_nt)) {
      vki_ext_group_printf("test=km_fact2 setup_missing reason=create_keyed_texture_failed\n");
      vki_ext_pass("km_fact2");
      return;
   }

   /* D3D11 先取键 0、提交、放回键 0，使同步对象停在可等待的值上 */
   HRESULT d3d_acq0 = km->lpVtbl->AcquireSync(km, 0, 1000);
   HRESULT d3d_rel0 = S_OK;
   if (d3d_acq0 == S_OK) {
      g_ctx->lpVtbl->Flush(g_ctx);
      d3d_rel0 = km->lpVtbl->ReleaseSync(km, 0);
   }
   char d3d_acq0_s[16], d3d_rel0_s[16];
   vki_ext_group_printf("test=km_fact2 d3d_acq0=%s d3d_rel0=%s\n", vki_ext_hr_str(1, d3d_acq0, d3d_acq0_s),
          vki_ext_hr_str(d3d_acq0 == S_OK, d3d_rel0, d3d_rel0_s));

   struct vki_kmt_opened op;
   vki_kmt_open_shared("km_fact2", 1, h_nt, 0, &op);

   NTSTATUS acq0_nt = -1, wait_nt = -1, v1_acq_nt = -1, v1_rel_nt = -1, v2_rel_nt = -1;
   UINT64 fence = 0, v1_fence = 0, v2_fence = 0;
   int acq0_ran = 0, wait_ran = 0, v1_acq_ran = 0, v1_rel_ran = 0, v2_rel_ran = 0;
   HRESULT v1_d3d_hr = S_OK, v2_d3d_hr = S_OK;
   int v1_d3d_ran = 0, v2_d3d_ran = 0;
   UINT v2_priv_size = 0;
   char v2_tries[96], v2_hex[16 * 9 + 1];
   v2_tries[0] = '\0';
   v2_hex[0] = '\0';
   void *priv = malloc(256);
   const int have_km = op.status == 0 && op.hkm != 0;

   if (have_km) {
      LARGE_INTEGER to;
      to.QuadPart = -10000000LL; /* 1000 ms 相对超时（100 ns 单位） */
      D3DKMT_ACQUIREKEYEDMUTEX2 acq;
      memset(&acq, 0, sizeof(acq));
      acq.hKeyedMutex = op.hkm;
      acq.Key = 0;
      acq.pTimeout = &to;
      acq0_nt = g_vki_kmt.AcquireKeyedMutex2(&acq);
      acq0_ran = 1;
      fence = acq.FenceValue;

      if (acq0_nt == 0) {
         if (op.hsync != 0 && g_vki_kmt.WaitForSynchronizationObjectFromCpu != NULL) {
            D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU w;
            memset(&w, 0, sizeof(w));
            w.hDevice = g_vki_kmt.hdevice;
            w.ObjectCount = 1;
            w.ObjectHandleArray = &op.hsync;
            w.FenceValueArray = &fence;
            w.hAsyncEvent = NULL;
            /* 取回的值由 D3D11 一侧的释放推到，等待应立刻满足；不设事件，卡住时由探针看门狗结束进程 */
            wait_nt = g_vki_kmt.WaitForSynchronizationObjectFromCpu(&w);
            wait_ran = 1;
         }

         D3DKMT_RELEASEKEYEDMUTEX2 rel;
         memset(&rel, 0, sizeof(rel));
         rel.hKeyedMutex = op.hkm;
         rel.Key = 0;
         rel.FenceValue = fence;
         (void)g_vki_kmt.ReleaseKeyedMutex2(&rel);
      }

      LARGE_INTEGER to1;
      to1.QuadPart = -10000000LL;
      D3DKMT_ACQUIREKEYEDMUTEX2 acq1;
      memset(&acq1, 0, sizeof(acq1));
      acq1.hKeyedMutex = op.hkm;
      acq1.Key = 0;
      acq1.pTimeout = &to1;
      v1_acq_nt = g_vki_kmt.AcquireKeyedMutex2(&acq1);
      v1_acq_ran = 1;
      v1_fence = acq1.FenceValue;
      if (v1_acq_nt == 0) {
         /* 不带私有数据释放到键 1；释放值用取得时的 FenceValue，不加 1 */
         D3DKMT_RELEASEKEYEDMUTEX2 rel;
         memset(&rel, 0, sizeof(rel));
         rel.hKeyedMutex = op.hkm;
         rel.Key = 1;
         rel.FenceValue = v1_fence;
         v1_rel_nt = g_vki_kmt.ReleaseKeyedMutex2(&rel);
         v1_rel_ran = 1;
      }
      v1_d3d_hr = km->lpVtbl->AcquireSync(km, 1, 1000);
      v1_d3d_ran = 1;
      if (v1_d3d_hr == S_OK) {
         (void)km->lpVtbl->ReleaseSync(km, 0);
      }

      if (priv == NULL) {
         vki_ext_group_printf("test=km_fact2 v2=n/a reason=out_of_memory\n");
      } else {
         const uint32_t sizes[4] = {256u, 64u, 16u, 4u};
         size_t tp = 0;
         for (uint32_t i = 0; i < 4; i++) {
            memset(priv, 0, sizes[i]);
            LARGE_INTEGER to2;
            to2.QuadPart = -10000000LL;
            D3DKMT_ACQUIREKEYEDMUTEX2 acq2;
            memset(&acq2, 0, sizeof(acq2));
            acq2.hKeyedMutex = op.hkm;
            acq2.Key = 0;
            acq2.pTimeout = &to2;
            acq2.pPrivateRuntimeData = priv;
            acq2.PrivateRuntimeDataSize = sizes[i];
            const NTSTATUS nt = g_vki_kmt.AcquireKeyedMutex2(&acq2);
            v2_fence = acq2.FenceValue;
            tp += (size_t)snprintf(v2_tries + tp, sizeof(v2_tries) - tp, "%s%u:0x%08lx", i == 0 ? "" : ",",
                                   (unsigned)sizes[i], (unsigned long)nt);
            if (nt == 0) {
               v2_priv_size = sizes[i];
               break;
            }
         }
         if (v2_priv_size != 0) {
            const uint32_t nwords = v2_priv_size / 4u < 16u ? v2_priv_size / 4u : 16u;
            size_t hp = 0;
            for (uint32_t i = 0; i < nwords; i++) {
               uint32_t v;
               memcpy(&v, (const uint8_t *)priv + i * 4u, sizeof(v));
               hp += (size_t)snprintf(v2_hex + hp, sizeof(v2_hex) - hp, "%s%08x", i == 0 ? "" : "-", (unsigned)v);
            }
            D3DKMT_RELEASEKEYEDMUTEX2 rel;
            memset(&rel, 0, sizeof(rel));
            rel.hKeyedMutex = op.hkm;
            rel.Key = 1;
            rel.FenceValue = v2_fence;
            rel.pPrivateRuntimeData = priv; /* 原样交回同一缓冲与长度 */
            rel.PrivateRuntimeDataSize = v2_priv_size;
            v2_rel_nt = g_vki_kmt.ReleaseKeyedMutex2(&rel);
            v2_rel_ran = 1;
         }
         v2_d3d_hr = km->lpVtbl->AcquireSync(km, 1, 1000);
         v2_d3d_ran = 1;
         if (v2_d3d_hr == S_OK) {
            (void)km->lpVtbl->ReleaseSync(km, 0);
         }
      }
   }

   char f_s[32], wait_s[16], v1a_s[16], v1r_s[16], v1d_s[16], v2r_s[16], v2d_s[16];
   if (acq0_ran && acq0_nt == 0) {
      snprintf(f_s, sizeof(f_s), "%llu", (unsigned long long)fence);
   } else {
      snprintf(f_s, sizeof(f_s), "n/a");
   }
   vki_ext_group_printf("test=km_fact2 hKeyedMutex=0x%x hSyncObject=0x%x F=%s wait_cpu_nt=%s"
          " v1_acq_nt=%s v1_rel_nt=%s v1_d3d11_acq1_hr=%s v2_try=%s v2_priv_size=%u v2_priv_hex=%s"
          " v2_rel_nt=%s v2_d3d11_acq1_hr=%s\n",
          (unsigned)op.hkm, (unsigned)op.hsync, f_s, vki_ext_hr_str(wait_ran, wait_nt, wait_s),
          vki_ext_hr_str(v1_acq_ran, v1_acq_nt, v1a_s), vki_ext_hr_str(v1_rel_ran, v1_rel_nt, v1r_s),
          vki_ext_hr_str(v1_d3d_ran, v1_d3d_hr, v1d_s), v2_tries[0] != '\0' ? v2_tries : "n/a",
          (unsigned)v2_priv_size, v2_hex[0] != '\0' ? v2_hex : "n/a", vki_ext_hr_str(v2_rel_ran, v2_rel_nt, v2r_s),
          vki_ext_hr_str(v2_d3d_ran, v2_d3d_hr, v2d_s));

   free(priv);
   free(op.rt);
   if (op.status == 0) {
      vki_kmt_close_opened(op.hres, op.hkm, op.hsync);
   }
   CloseHandle(h_nt);
   km->lpVtbl->Release(km);
   tex->lpVtbl->Release(tex);
   vki_ext_pass("km_fact2");
}

/* km_kmt_fact：输出 KMT 键控互斥纹理、无键控互斥的 KMT 纹理与 NT 键控互斥纹理的运行时私有数据，
 * 对两张 KMT 纹理的差异双字各试一次 D3DKMTOpenKeyedMutex2 与 D3DKMTOpenSynchronizationObject，只记录返回码。 */
static void
vki_ext_test_km_kmt_fact(void)
{
   g_step = "km_kmt_fact";
   if (g_d3d == NULL || g_ctx == NULL || !g_vki_kmt.ready) {
      vki_ext_group_printf("test=km_kmt_fact setup_missing d3d=%p ctx=%p kmt_ready=%d\n", (void *)g_d3d, (void *)g_ctx,
             g_vki_kmt.ready);
      vki_ext_pass("km_kmt_fact");
      return;
   }

   ID3D11Texture2D *tex_keyed = NULL, *tex_plain = NULL, *tex_nt = NULL;
   IDXGIKeyedMutex *km_keyed = NULL, *km_nt = NULL;
   HANDLE h_keyed = NULL, h_plain = NULL, h_nt = NULL;
   const int made = vki_ext_create_keyed_tex("km_kmt_fact", 0, &tex_keyed, &km_keyed, &h_keyed) &&
                    vki_ext_create_plain_kmt_tex("km_kmt_fact", &tex_plain, &h_plain) &&
                    vki_ext_create_keyed_tex("km_kmt_fact", 1, &tex_nt, &km_nt, &h_nt);
   if (!made) {
      vki_ext_group_printf("test=km_kmt_fact setup_missing reason=create_shared_texture_failed\n");
   }

   UINT len_keyed = 0, len_plain = 0, len_nt = 0;
   void *rt_keyed =
      made && h_keyed != NULL ? vki_kmt_read_runtime_data("km_kmt_fact", 0, NULL, (D3DKMT_HANDLE)(uintptr_t)h_keyed,
                                                         &len_keyed)
                              : NULL;
   void *rt_plain =
      made && h_plain != NULL ? vki_kmt_read_runtime_data("km_kmt_fact", 0, NULL, (D3DKMT_HANDLE)(uintptr_t)h_plain,
                                                         &len_plain)
                              : NULL;
   void *rt_nt = made && h_nt != NULL ? vki_kmt_read_runtime_data("km_kmt_fact", 1, h_nt, 0, &len_nt) : NULL;

   vki_kmt_print_runtime_data("km_kmt_fact", "kmt_keyed", rt_keyed, len_keyed);
   vki_kmt_print_runtime_data("km_kmt_fact", "kmt_plain", rt_plain, len_plain);
   vki_kmt_print_runtime_data("km_kmt_fact", "nt_keyed", rt_nt, len_nt);

   UINT diffs = 0;
   if (rt_keyed != NULL && rt_plain != NULL) {
      if (g_vki_kmt.OpenKeyedMutex2 == NULL || g_vki_kmt.OpenSynchronizationObject == NULL) {
         vki_ext_group_printf("test=km_kmt_fact open_entry_missing km2=%d sync=%d\n",
                g_vki_kmt.OpenKeyedMutex2 != NULL, g_vki_kmt.OpenSynchronizationObject != NULL);
      }
      const UINT n = len_keyed < len_plain ? len_keyed : len_plain;
      for (UINT i = 0; i + 4 <= n; i += 4) {
         uint32_t a = 0, b = 0;
         memcpy(&a, (const uint8_t *)rt_keyed + i, sizeof(a));
         memcpy(&b, (const uint8_t *)rt_plain + i, sizeof(b));
         if (a == b || a == 0) {
            continue;
         }
         D3DKMT_OPENKEYEDMUTEX2 okm;
         memset(&okm, 0, sizeof(okm));
         okm.hSharedHandle = a;
         const int km_ran = g_vki_kmt.OpenKeyedMutex2 != NULL;
         const NTSTATUS nt_km = km_ran ? g_vki_kmt.OpenKeyedMutex2(&okm) : -1;
         D3DKMT_OPENSYNCHRONIZATIONOBJECT oso;
         memset(&oso, 0, sizeof(oso));
         oso.hSharedHandle = a;
         const int so_ran = g_vki_kmt.OpenSynchronizationObject != NULL;
         const NTSTATUS nt_so = so_ran ? g_vki_kmt.OpenSynchronizationObject(&oso) : -1;
         char km_s[16], so_s[16];
         vki_ext_group_printf("test=km_kmt_fact diff offset=%u value=0x%08x open_km2_nt=%s hKeyedMutex=0x%x"
                " open_sync_nt=%s hSyncObject=0x%x\n",
                (unsigned)i, (unsigned)a, vki_ext_hr_str(km_ran, nt_km, km_s), (unsigned)okm.hKeyedMutex,
                vki_ext_hr_str(so_ran, nt_so, so_s), (unsigned)oso.hSyncObject);
         if (nt_km == 0 && okm.hKeyedMutex != 0) {
            D3DKMT_DESTROYKEYEDMUTEX dkm = {.hKeyedMutex = okm.hKeyedMutex};
            (void)g_vki_kmt.DestroyKeyedMutex(&dkm);
         }
         if (nt_so == 0 && oso.hSyncObject != 0) {
            D3DKMT_DESTROYSYNCHRONIZATIONOBJECT dso = {.hSyncObject = oso.hSyncObject};
            (void)g_vki_kmt.DestroySynchronizationObject(&dso);
         }
         ++diffs;
      }
   }
   vki_ext_group_printf("test=km_kmt_fact candidate_diffs=%u\n", (unsigned)diffs);

   free(rt_nt);
   free(rt_plain);
   free(rt_keyed);
   if (h_nt != NULL) {
      CloseHandle(h_nt);
   }
   if (km_nt != NULL) {
      km_nt->lpVtbl->Release(km_nt);
   }
   if (km_keyed != NULL) {
      km_keyed->lpVtbl->Release(km_keyed);
   }
   if (tex_nt != NULL) {
      tex_nt->lpVtbl->Release(tex_nt);
   }
   if (tex_plain != NULL) {
      tex_plain->lpVtbl->Release(tex_plain);
   }
   if (tex_keyed != NULL) {
      tex_keyed->lpVtbl->Release(tex_keyed);
   }
   vki_ext_pass("km_kmt_fact");
}

/* 键控互斥的 s_km_holder_exit、s_km_all_or_none、keyed_mutex_timeout 三项在同一个 VkDevice 上依次运行，
 * 前一项若使设备丢失，后一项的每次提交与等待都只会回 VK_ERROR_DEVICE_LOST，失败不说明本项要验的逻辑。
 * 每项开始前以 vkQueueWaitIdle 核一次：规范规定它在设备丢失时也在有限时间内返回，且只回 VK_SUCCESS 或
 * VK_ERROR_DEVICE_LOST [参考: ext-src/vulkan-docs/chapters/devsandqueues.adoc:3496-3504]。返回 1 表示开始前
 * 设备已丢失。 */
static int
vki_ext_device_lost_before(void)
{
   if (g_vk == VK_NULL_HANDLE || g_queue == VK_NULL_HANDLE) return 0;
   return vkQueueWaitIdle(g_queue) == VK_ERROR_DEVICE_LOST;
}

/* 开始前设备已丢失：明细行写 device_lost_before=1，本项记 FAIL 并写原因，不运行本项的步骤（期望值不变，
 * 失败归前一项） */
static void
vki_ext_fail_device_lost_before(const char *name)
{
   vki_ext_group_printf("test=%s device_lost_before=1\n", name);
   ++g_fail;
   printf("TEST %-22s FAIL reason=device_lost_by_earlier_item\n", name);
   vki_ext_cell_line(name, "FAIL", "device_lost_by_earlier_item");
   fflush(stdout);
}

/* keyed_mutex_timeout：D3D11 持住键 0 不放，Vulkan 以 100 ms 超时取得同一键，之后 D3D11 仍须能取得原键。 */
static void
vki_ext_test_keyed_mutex_timeout(void)
{
   g_step = "keyed_mutex_timeout";
   if (!g_ext_has_keyed_mutex) {
      vki_ext_skip("keyed_mutex_timeout", "no_extension", "device_extension_not_reported");
      return;
   }
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_fail("keyed_mutex_timeout", "D3D11 shared device unavailable");
      return;
   }
   if (vki_ext_device_lost_before()) {
      vki_ext_fail_device_lost_before("keyed_mutex_timeout");
      return;
   }

   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h_nt = NULL;
   if (!vki_ext_create_keyed_tex("keyed_mutex_timeout", 1, &tex, &km, &h_nt)) {
      vki_ext_fail("keyed_mutex_timeout", "CreateTexture2D or shared handle failed");
      return;
   }

   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   struct vki_ext_vk_img im;
   const int imported = vki_ext_import_vk_image(h_nt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT,
                                                VK_FORMAT_B8G8R8A8_UNORM, IOP_W, IOP_H, 1, tiling,
                                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
   if (!imported) {
      vki_ext_log_import_steps("keyed_mutex_timeout", tname, 1, &im);
   }

   VkResult sub_r = VK_RESULT_MAX_ENUM, wait_r = VK_RESULT_MAX_ENUM;
   HRESULT acq0 = E_FAIL, rel0 = S_OK, reacq = E_FAIL;
   double elapsed = 0;
   if (imported) {
      acq0 = km->lpVtbl->AcquireSync(km, 0, 5000);
      if (acq0 == S_OK) {
         /* 不释放键 0：Vulkan 一侧的取得必然等到 100 ms 超时；空命令缓冲，本项只看取得超时 */
         const double t0 = now_ms();
         sub_r = vki_km_submit_empty("keyed_mutex_timeout", tname, "keyed_mutex_timeout", im.mem, 1, 0, 100, 0, 0,
                                     &wait_r);
         elapsed = now_ms() - t0;
         /* 这次提交之后不拆除设备：电脑上的 Vulkan 与 D3D11 驱动在取得超时的键控互斥提交之后，
          * 销毁设备与上下文都会一直阻塞（实测两种拆除都跳过时进程正常退出）；对象改由进程结束回收。 */
         if (sub_r != VK_RESULT_MAX_ENUM) g_ext_skip_teardown = 1;
         rel0 = km->lpVtbl->ReleaseSync(km, 0);
         reacq = km->lpVtbl->AcquireSync(km, 0, 1000);
         if (reacq == S_OK) {
            (void)km->lpVtbl->ReleaseSync(km, 0);
         }
      }
   }

   /* 取得超时的提交整笔不生效：之后 Vulkan 一次正常的取得键 0、释放键 0 的提交必须成功，D3D11 随后还能取得
    * 键 0。两者都成立才说明超时的那次没有留下持有。 */
   VkResult sub2_r = VK_RESULT_MAX_ENUM, wait2_r = VK_RESULT_MAX_ENUM;
   HRESULT final_acq = E_FAIL;
   if (imported && reacq == S_OK && sub_r != VK_SUCCESS) {
      sub2_r = vki_km_submit_empty("keyed_mutex_timeout", tname, "after_timeout", im.mem, 1, 0, 1000, 1, 0, &wait2_r);
      final_acq = km->lpVtbl->AcquireSync(km, 0, 1000);
      if (final_acq == S_OK) (void)km->lpVtbl->ReleaseSync(km, 0);
   }

   char acq0_s[16], rel0_s[16], reacq_s[16], final_s[16];
   const int d3d_ran = imported && acq0 == S_OK;
   vki_ext_group_printf("test=keyed_mutex_timeout device_lost_before=0 tiling=%s vk_submit=%s"
                        " expected=VK_ERROR_UNKNOWN vk_wait=%s"
          " elapsed_ms=%.0f d3d_acq0=%s d3d_rel0=%s d3d_reacq=%s vk_submit_after=%s vk_wait_after=%s"
          " d3d_acq_after=%s\n",
          tname, vki_ext_vk_str(sub_r), vki_ext_vk_str(wait_r), elapsed, vki_ext_hr_str(imported, acq0, acq0_s),
          vki_ext_hr_str(d3d_ran, rel0, rel0_s), vki_ext_hr_str(d3d_ran, reacq, reacq_s), vki_ext_vk_str(sub2_r),
          vki_ext_vk_str(wait2_r), vki_ext_hr_str(d3d_ran && reacq == S_OK, final_acq, final_s));

   vki_ext_destroy_vk_image(&im);
   CloseHandle(h_nt);
   km->lpVtbl->Release(km);
   tex->lpVtbl->Release(tex);

   if (!imported) {
      vki_ext_fail("keyed_mutex_timeout", "Vulkan import failed");
   } else if (sub_r != VK_ERROR_UNKNOWN) {
      /* vkQueueSubmit 的成功码只有 VK_SUCCESS，取得超时没有专门的返回码；本驱动取 VK_ERROR_UNKNOWN 并写原因行
       * [参考: ext-src/vulkan-docs/xml/vk.xml 的 vkQueueSubmit successcodes 与 errorcodes] */
      char d[96];
      snprintf(d, sizeof(d), "vkQueueSubmit returned %s, expected VK_ERROR_UNKNOWN", vki_ext_vk_str(sub_r));
      vki_ext_fail("keyed_mutex_timeout", d);
   } else if (reacq != S_OK) {
      vki_ext_fail("keyed_mutex_timeout", "D3D11 could not reacquire key 0 after the timeout");
   } else if (sub2_r != VK_SUCCESS || wait2_r != VK_SUCCESS) {
      vki_ext_fail("keyed_mutex_timeout", "a normal Vulkan acquire/release submit after the timeout failed");
   } else if (final_acq != S_OK) {
      vki_ext_fail("keyed_mutex_timeout", "D3D11 could not acquire key 0 after the Vulkan release");
   } else {
      vki_ext_pass("keyed_mutex_timeout");
   }
}

/* cleanup() 服务原有默认组，不清空全局指针；扩展串联组在调用后显式置空，避免下一组重复释放。
 * 键控互斥取得超时的那次提交之后不拆除任何设备（原因见 keyed_mutex_timeout 内的注释）：
 * 这一支只清空指针，D3D11 与 Vulkan 的对象由进程结束回收。 */
static void
vki_ext_cleanup(void)
{
   if (g_ext_skip_teardown) {
      g_ext_skip_teardown = 0;
   } else {
      cleanup();
   }
   g_tex = NULL;
   g_km = NULL;
   g_nt = NULL;
   g_ctx = NULL;
   g_d3d = NULL;
   g_adapt = NULL;
   g_factory = NULL;
   g_inst = VK_NULL_HANDLE;
   g_pd = VK_NULL_HANDLE;
   g_vk = VK_NULL_HANDLE;
   g_queue = VK_NULL_HANDLE;
   g_vki_queue2 = VK_NULL_HANDLE;
   g_img = VK_NULL_HANDLE;
   g_imgmem = VK_NULL_HANDLE;
   g_buf = VK_NULL_HANDLE;
   g_bufmem = VK_NULL_HANDLE;
   g_bufmap = NULL;
   g_pool = VK_NULL_HANDLE;
   g_cmd = VK_NULL_HANDLE;
   g_lib = NULL;
}

/* 矩阵格子定义在 D3D12 一节之后（要用两组共用的导出与读回辅助） */
static void vki_ext_test_x_d3d11_exports(void);
static void vki_ext_test_x_d3d11_msrtss(void);
/* 同步矩阵的格子定义在 Vulkan 跨进程组之后（要用父子进程的通信与时间线辅助） */
static void vki_ext_test_s_d3d11_fence(void);
static void vki_ext_test_s_km_xproc(void);
static void vki_ext_test_s_km_two_queues(void);
static void vki_ext_test_s_km_holder_exit(void);
static void vki_ext_test_km_abandon_fact(void);
static void vki_ext_test_s_km_all_or_none(void);
static void vki_ext_test_s_d3d12_fence_xproc(void);

static void
vki_ext_run_d3d11(void)
{
   g_vki_active_group = "d3d11";
   LUID luid;
   if (!vki_ext_d3d11_init(&luid)) {
      vki_ext_fail("d3d11_init", "D3D11 adapter or device creation failed");
      vki_ext_cleanup();
      return;
   }
   (void)vki_kmt_init(luid);

   g_vki_want_queue2 = 1;
   const int vk_ok = vki_ext_vk_init(luid);
   g_vki_want_queue2 = 0;
   if (!vk_ok) {
      vki_ext_fail("vk_init", "Vulkan device or external_memory_win32 unavailable");
      vki_kmt_finish();
      vki_ext_cleanup();
      return;
   }

   vki_ext_test_kmt_and_optimal(0, "kmt_import", 10u);
   vki_ext_d3d11_check_removed("kmt_import");
   vki_ext_test_fmt_sweep();
   vki_ext_test_kmt_and_optimal(1, "optimal_import", 20u);
   vki_ext_d3d11_check_removed("optimal_import");
   vki_ext_test_bc_optimal_import();
   vki_ext_d3d11_check_removed("bc_optimal_import");
   vki_ext_test_vk_export_image_to_d3d11();
   vki_ext_d3d11_check_removed("vk_export_image_to_d3d11");
   vki_ext_test_x_d3d11_exports();
   vki_ext_d3d11_check_removed("x_d3d11_exports");
   vki_ext_test_x_d3d11_msrtss();

   ID3D11Texture2D *km_tex = NULL;
   IDXGIKeyedMutex *km_obj = NULL;
   HANDLE km_nt = NULL;
   vki_ext_run_keyed_mutex_case("keyed_mutex_nt", 1, 30u, 31u, &km_tex, &km_obj, &km_nt);
   vki_ext_d3d11_check_removed("keyed_mutex_nt");
   vki_ext_run_keyed_mutex_case("keyed_mutex_kmt", 0, 40u, 41u, NULL, NULL, NULL);
   vki_ext_d3d11_check_removed("keyed_mutex_kmt");
   vki_ext_test_km_fact(km_tex, km_obj, km_nt);
   vki_ext_d3d11_check_removed("km_fact");
   vki_ext_test_km_fact2();
   vki_ext_d3d11_check_removed("km_fact2");
   vki_ext_test_km_kmt_fact();
   vki_ext_d3d11_check_removed("km_kmt_fact");
   vki_ext_test_s_d3d11_fence();
   vki_ext_d3d11_check_removed("s_d3d11_fence");
   vki_ext_test_s_km_xproc();
   vki_ext_d3d11_check_removed("s_km_xproc");
   vki_ext_test_s_km_two_queues();
   vki_ext_d3d11_check_removed("s_km_two_queues");
   vki_ext_test_s_km_holder_exit();
   vki_ext_d3d11_check_removed("s_km_holder_exit");
   vki_ext_test_km_abandon_fact();
   vki_ext_d3d11_check_removed("km_abandon_fact");
   /* 以下两项都让一次取得超时（之后不拆除设备），放在本组最后 */
   vki_ext_test_s_km_all_or_none();
   vki_ext_d3d11_check_removed("s_km_all_or_none");
   vki_ext_test_keyed_mutex_timeout();
   vki_ext_d3d11_check_removed("keyed_mutex_timeout");

   if (km_nt != NULL) {
      CloseHandle(km_nt);
   }
   if (km_obj != NULL) {
      km_obj->lpVtbl->Release(km_obj);
   }
   if (km_tex != NULL) {
      km_tex->lpVtbl->Release(km_tex);
   }

   vki_kmt_finish();
   vki_ext_cleanup();
}

/* ---- D3D12 与 Vulkan 新组公共辅助 -------------------------------------------------------------------------- */
#define VKI_T2_BYTES (256u * 1024u)

struct vki_d12_state {
   HMODULE dll;
   PFN_D3D12_CREATE_DEVICE create_device;
   ID3D12Device *dev;
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
   ID3D12Fence *completion;
   HANDLE event;
   UINT64 completion_value;
};

static struct vki_d12_state g_vki_d12;

static void
vki_d12_finish(void)
{
   if (g_vki_d12.list != NULL) g_vki_d12.list->lpVtbl->Release(g_vki_d12.list);
   if (g_vki_d12.alloc != NULL) g_vki_d12.alloc->lpVtbl->Release(g_vki_d12.alloc);
   if (g_vki_d12.queue != NULL) g_vki_d12.queue->lpVtbl->Release(g_vki_d12.queue);
   if (g_vki_d12.completion != NULL) g_vki_d12.completion->lpVtbl->Release(g_vki_d12.completion);
   if (g_vki_d12.dev != NULL) g_vki_d12.dev->lpVtbl->Release(g_vki_d12.dev);
   if (g_vki_d12.event != NULL) CloseHandle(g_vki_d12.event);
   if (g_vki_d12.dll != NULL) FreeLibrary(g_vki_d12.dll);
   memset(&g_vki_d12, 0, sizeof(g_vki_d12));
}

static int
vki_d12_init(void)
{
   memset(&g_vki_d12, 0, sizeof(g_vki_d12));
   g_vki_d12.dll = LoadLibraryA("d3d12.dll");
   if (g_vki_d12.dll == NULL) {
      vki_ext_group_printf("d3d12_init LoadLibrary=0x%08lx\n", (unsigned long)GetLastError());
      return 0;
   }
   g_vki_d12.create_device =
      (PFN_D3D12_CREATE_DEVICE)(void *)GetProcAddress(g_vki_d12.dll, "D3D12CreateDevice");
   if (g_vki_d12.create_device == NULL) {
      vki_ext_group_printf("d3d12_init D3D12CreateDevice=missing\n");
      vki_d12_finish();
      return 0;
   }
   HRESULT hr = g_vki_d12.create_device((IUnknown *)g_adapt, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device,
                                        (void **)&g_vki_d12.dev);
   if (FAILED(hr) || g_vki_d12.dev == NULL) {
      vki_ext_group_printf("d3d12_init CreateDevice=0x%08lx\n", (unsigned long)hr);
      vki_d12_finish();
      return 0;
   }
   const D3D12_COMMAND_QUEUE_DESC qd = {
      .Type = D3D12_COMMAND_LIST_TYPE_DIRECT,
      .Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL,
      .Flags = D3D12_COMMAND_QUEUE_FLAG_NONE,
   };
   hr = g_vki_d12.dev->lpVtbl->CreateCommandQueue(g_vki_d12.dev, &qd, &IID_ID3D12CommandQueue,
                                                  (void **)&g_vki_d12.queue);
   if (SUCCEEDED(hr)) {
      hr = g_vki_d12.dev->lpVtbl->CreateCommandAllocator(g_vki_d12.dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                         &IID_ID3D12CommandAllocator, (void **)&g_vki_d12.alloc);
   }
   if (SUCCEEDED(hr)) {
      hr = g_vki_d12.dev->lpVtbl->CreateCommandList(g_vki_d12.dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                    g_vki_d12.alloc, NULL, &IID_ID3D12GraphicsCommandList,
                                                    (void **)&g_vki_d12.list);
   }
   if (SUCCEEDED(hr) && g_vki_d12.list != NULL) {
      hr = g_vki_d12.list->lpVtbl->Close(g_vki_d12.list);
   }
   if (SUCCEEDED(hr)) {
      hr = g_vki_d12.dev->lpVtbl->CreateFence(g_vki_d12.dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
                                              (void **)&g_vki_d12.completion);
   }
   if (SUCCEEDED(hr)) {
      g_vki_d12.event = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (g_vki_d12.event == NULL) hr = E_FAIL;
   }
   if (FAILED(hr) || g_vki_d12.queue == NULL || g_vki_d12.list == NULL || g_vki_d12.completion == NULL ||
       g_vki_d12.event == NULL) {
      vki_ext_group_printf("d3d12_init command_setup=0x%08lx gle=%lu\n", (unsigned long)hr,
                           (unsigned long)GetLastError());
      vki_d12_finish();
      return 0;
   }
   vki_ext_group_printf("d3d12_init adapter=\"%s\" device=ok\n", g_adapter);
   return 1;
}

static void
vki_d12_buffer_desc(D3D12_RESOURCE_DESC *d, UINT64 bytes)
{
   memset(d, 0, sizeof(*d));
   d->Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
   d->Width = bytes;
   d->Height = 1;
   d->DepthOrArraySize = 1;
   d->MipLevels = 1;
   d->Format = DXGI_FORMAT_UNKNOWN;
   d->SampleDesc.Count = 1;
   d->Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
}

static HRESULT
vki_d12_create_buffer(D3D12_HEAP_TYPE type, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC rd;
   memset(&hp, 0, sizeof(hp));
   hp.Type = type;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   vki_d12_buffer_desc(&rd, bytes);
   const D3D12_RESOURCE_STATES state = type == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ
                                      : type == D3D12_HEAP_TYPE_READBACK ? D3D12_RESOURCE_STATE_COPY_DEST
                                                                        : D3D12_RESOURCE_STATE_COMMON;
   *out = NULL;
   return g_vki_d12.dev->lpVtbl->CreateCommittedResource(g_vki_d12.dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, state,
                                                         NULL, &IID_ID3D12Resource, (void **)out);
}

static HRESULT
vki_d12_upload_bytes(const void *data, UINT64 bytes, ID3D12Resource **out)
{
   HRESULT hr = vki_d12_create_buffer(D3D12_HEAP_TYPE_UPLOAD, bytes, out);
   if (FAILED(hr) || *out == NULL) return hr;
   const D3D12_RANGE none = {0, 0};
   void *map = NULL;
   hr = (*out)->lpVtbl->Map(*out, 0, &none, &map);
   if (SUCCEEDED(hr) && map != NULL) {
      memcpy(map, data, (SIZE_T)bytes);
      (*out)->lpVtbl->Unmap(*out, 0, NULL);
   } else if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   return hr;
}

static int
vki_d12_begin(const char *test_name)
{
   HRESULT hr = g_vki_d12.alloc->lpVtbl->Reset(g_vki_d12.alloc);
   if (SUCCEEDED(hr)) {
      hr = g_vki_d12.list->lpVtbl->Reset(g_vki_d12.list, g_vki_d12.alloc, NULL);
   }
   if (FAILED(hr)) {
      vki_ext_group_printf("test=%s d3d12_reset=0x%08lx\n", test_name, (unsigned long)hr);
      return 0;
   }
   return 1;
}

static int
vki_d12_end_wait(const char *test_name)
{
   HRESULT hr = g_vki_d12.list->lpVtbl->Close(g_vki_d12.list);
   if (FAILED(hr)) {
      vki_ext_group_printf("test=%s d3d12_close=0x%08lx\n", test_name, (unsigned long)hr);
      return 0;
   }
   ID3D12CommandList *lists[] = {(ID3D12CommandList *)g_vki_d12.list};
   g_vki_d12.queue->lpVtbl->ExecuteCommandLists(g_vki_d12.queue, 1, lists);
   const UINT64 value = ++g_vki_d12.completion_value;
   hr = g_vki_d12.queue->lpVtbl->Signal(g_vki_d12.queue, g_vki_d12.completion, value);
   if (FAILED(hr)) {
      vki_ext_group_printf("test=%s d3d12_signal=0x%08lx\n", test_name, (unsigned long)hr);
      return 0;
   }
   if (g_vki_d12.completion->lpVtbl->GetCompletedValue(g_vki_d12.completion) >= value) return 1;
   hr = g_vki_d12.completion->lpVtbl->SetEventOnCompletion(g_vki_d12.completion, value, g_vki_d12.event);
   const DWORD wr = SUCCEEDED(hr) ? WaitForSingleObject(g_vki_d12.event, GPU_WAIT_MS) : WAIT_FAILED;
   if (FAILED(hr) || wr != WAIT_OBJECT_0) {
      vki_ext_group_printf("test=%s d3d12_wait hr=0x%08lx wait=%lu gle=%lu\n", test_name,
                           (unsigned long)hr, (unsigned long)wr, (unsigned long)GetLastError());
      return 0;
   }
   return 1;
}

static void
vki_t2_fill(unsigned char *p, size_t bytes, uint32_t seed)
{
   for (size_t i = 0; i < bytes; i++) p[i] = (unsigned char)((i * 17u + seed * 37u + 11u) & 0xffu);
}

static int
vki_t2_match(const unsigned char *got, const unsigned char *want, size_t bytes, const char *test_name)
{
   for (size_t i = 0; i < bytes; i++) {
      if (got[i] != want[i]) {
         vki_ext_group_printf("test=%s mismatch byte=%zu got=0x%02x want=0x%02x\n", test_name, i, got[i], want[i]);
         return 0;
      }
   }
   return 1;
}

static int
vki_d12_read_and_match(ID3D12Resource *src, const unsigned char *want, size_t bytes, const char *test_name)
{
   ID3D12Resource *rb = NULL;
   HRESULT hr = vki_d12_create_buffer(D3D12_HEAP_TYPE_READBACK, bytes, &rb);
   int ok = 0;
   if (SUCCEEDED(hr) && rb != NULL && vki_d12_begin(test_name)) {
      g_vki_d12.list->lpVtbl->CopyBufferRegion(g_vki_d12.list, rb, 0, src, 0, bytes);
      if (vki_d12_end_wait(test_name)) {
         const D3D12_RANGE all = {0, bytes};
         void *map = NULL;
         hr = rb->lpVtbl->Map(rb, 0, &all, &map);
         if (SUCCEEDED(hr) && map != NULL) {
            ok = vki_t2_match((const unsigned char *)map, want, bytes, test_name);
            vki_ext_group_printf("test=%s d3d_readback=%s\n", test_name, ok ? "match" : "mismatch");
            rb->lpVtbl->Unmap(rb, 0, NULL);
         } else {
            vki_ext_group_printf("test=%s d3d12_readback_map=0x%08lx\n", test_name, (unsigned long)hr);
         }
      }
   } else {
      vki_ext_group_printf("test=%s d3d12_readback_create=0x%08lx\n", test_name, (unsigned long)hr);
   }
   if (rb != NULL) rb->lpVtbl->Release(rb);
   return ok;
}

struct vki_vk_ext_buffer {
   VkBuffer buf;
   VkDeviceMemory mem;
   HANDLE handle;
   int handle_is_nt;
   VkDeviceSize bytes;
};

/* 建立导入或导出的设备本地缓冲；名字导入时没有 NT 句柄可查属性，仅使用图像自身的内存类型位。 */
static int
vki_vk_ext_buffer_create(const char *test_name, VkDeviceSize bytes, VkExternalMemoryHandleTypeFlagBits htype,
                         int exportable, HANDLE handle, LPCWSTR name, int inheritable,
                         struct vki_vk_ext_buffer *out)
{
   memset(out, 0, sizeof(*out));
   out->bytes = bytes;
   out->handle_is_nt = htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
   const VkExternalMemoryBufferCreateInfo eb = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .handleTypes = (VkExternalMemoryHandleTypeFlags)htype,
   };
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext = &eb,
      .size = bytes,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, &out->buf);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkCreateBuffer=%s htype=0x%x\n", test_name, vk_result_str(r), (unsigned)htype);
      return 0;
   }
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   vkGetBufferMemoryRequirements(g_vk, out->buf, &req);
   uint32_t bits = req.memoryTypeBits;
   /* 规范不许对两种不透明句柄调 vkGetMemoryWin32HandlePropertiesKHR
    * （VUID-vkGetMemoryWin32HandlePropertiesKHR-handleType-00666）；这两种只用缓冲自身的内存类型位 */
   if (!exportable && name == NULL && htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT &&
       htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT) {
      VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
      r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, htype, handle, &hp);
      if (r != VK_SUCCESS) {
         vki_ext_group_printf("test=%s vkGetMemoryWin32HandleProperties=%s htype=0x%x"
                              " note=continue_with_buffer_memory_types\n",
                              test_name, vk_result_str(r), (unsigned)htype);
      } else {
         bits &= hp.memoryTypeBits;
      }
   }
   const uint32_t idx = pick_memory_type(bits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   if (idx == UINT32_MAX) {
      vki_ext_group_printf("test=%s reason=no_device_local_memory_type bits=0x%x\n", test_name, bits);
      vkDestroyBuffer(g_vk, out->buf, NULL);
      out->buf = VK_NULL_HANDLE;
      return 0;
   }

   SECURITY_ATTRIBUTES sa;
   memset(&sa, 0, sizeof(sa));
   sa.nLength = sizeof(sa);
   sa.bInheritHandle = inheritable ? TRUE : FALSE;
   VkExportMemoryWin32HandleInfoKHR ew;
   memset(&ew, 0, sizeof(ew));
   ew.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
   ew.pAttributes = &sa;
   ew.dwAccess = GENERIC_ALL;
   ew.name = name;
   VkExportMemoryAllocateInfo em;
   memset(&em, 0, sizeof(em));
   em.sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO;
   em.pNext = out->handle_is_nt ? &ew : NULL;
   em.handleTypes = (VkExternalMemoryHandleTypeFlags)htype;
   VkImportMemoryWin32HandleInfoKHR im;
   memset(&im, 0, sizeof(im));
   im.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
   im.handleType = htype;
   im.handle = handle;
   im.name = name;
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = exportable ? (const void *)&em : (const void *)&im,
      .allocationSize = req.size,
      .memoryTypeIndex = idx,
   };
   r = vkAllocateMemory(g_vk, &ai, NULL, &out->mem);
   if (r == VK_SUCCESS) r = vkBindBufferMemory(g_vk, out->buf, out->mem, 0);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s export=%d vkAllocateOrBind=%s req_size=%llu type=%u\n", test_name,
                           exportable, vk_result_str(r), (unsigned long long)req.size, idx);
      if (out->mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, out->mem, NULL);
      vkDestroyBuffer(g_vk, out->buf, NULL);
      memset(out, 0, sizeof(*out));
      return 0;
   }
   if (exportable) {
      if (vkGetMemoryWin32HandleKHR == NULL) {
         vki_ext_group_printf("test=%s vkGetMemoryWin32HandleKHR=missing\n", test_name);
         vkDestroyBuffer(g_vk, out->buf, NULL);
         vkFreeMemory(g_vk, out->mem, NULL);
         memset(out, 0, sizeof(*out));
         return 0;
      }
      const VkMemoryGetWin32HandleInfoKHR gi = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
         .memory = out->mem,
         .handleType = htype,
      };
      r = vkGetMemoryWin32HandleKHR(g_vk, &gi, &out->handle);
      if (r != VK_SUCCESS || out->handle == NULL) {
         vki_ext_group_printf("test=%s vkGetMemoryWin32HandleKHR=%s handle=%p\n", test_name, vk_result_str(r),
                              out->handle);
         vkDestroyBuffer(g_vk, out->buf, NULL);
         vkFreeMemory(g_vk, out->mem, NULL);
         memset(out, 0, sizeof(*out));
         return 0;
      }
      /* 可继承与否完全由驱动按 VkExportMemoryWin32HandleInfoKHR::pAttributes->bInheritHandle 交出的句柄决定，
       * 探针不改句柄标志；这里只记下驱动交出的句柄是否带继承位 */
      if (out->handle_is_nt) {
         DWORD hflags = 0;
         const BOOL got = GetHandleInformation(out->handle, &hflags);
         vki_ext_group_printf("test=%s handle_inherit=%d want_inherit=%d\n", test_name,
                              got ? (int)((hflags & HANDLE_FLAG_INHERIT) != 0) : -1, inheritable ? 1 : 0);
      }
   }
   vki_ext_group_printf("test=%s buffer bytes=%llu req_size=%llu htype=0x%x export=%d handle=%p\n", test_name,
                        (unsigned long long)bytes, (unsigned long long)req.size, (unsigned)htype, exportable,
                        out->handle);
   return 1;
}

static void
vki_vk_ext_buffer_destroy(struct vki_vk_ext_buffer *b)
{
   if (b->buf != VK_NULL_HANDLE) vkDestroyBuffer(g_vk, b->buf, NULL);
   if (b->mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, b->mem, NULL);
   b->buf = VK_NULL_HANDLE;
   b->mem = VK_NULL_HANDLE;
}

static void
vki_vk_ext_buffer_close_handle(struct vki_vk_ext_buffer *b)
{
   if (b->handle != NULL && b->handle_is_nt) CloseHandle(b->handle);
   b->handle = NULL;
}

/* 外部内存缓冲与中转缓冲之间的一次拷贝。mode 取 VKI_COPY_WRITE（写 want）、VKI_COPY_READ（读出与 want 比）或
 * VKI_COPY_SELF（导出一侧交给对方之前自读，写一行 vk_self=match 或 vk_self=mismatch row=0 byte=<偏移> ...；
 * 缓冲按一行计）。返回 1 成功（读与自读为内容一致）。 */
static int
vki_vk_buffer_transfer(const char *test_name, VkBuffer external, const unsigned char *want, size_t bytes, int mode)
{
   const int write = mode == VKI_COPY_WRITE;
   VkBuffer staging = VK_NULL_HANDLE;
   VkDeviceMemory smem = VK_NULL_HANDLE;
   void *map = NULL;
   int coherent = 1;
   int ok = 0;
   if (vkCmdCopyBuffer == NULL) {
      vki_ext_group_printf("test=%s vkCmdCopyBuffer=missing\n", test_name);
      return 0;
   }
   if (!vki_ext_create_staging_buf(test_name, "buffer", bytes, &staging, &smem, &map, &coherent)) return 0;
   if (write) {
      memcpy(map, want, bytes);
      if (!coherent) {
         const VkMappedMemoryRange mr = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = smem, .offset = 0, .size = VK_WHOLE_SIZE};
         vkFlushMappedMemoryRanges(g_vk, 1, &mr);
      }
   } else {
      memset(map, 0, bytes);
   }
   if (vki_ext_cmd_begin(test_name, "buffer", write ? "write" : "read", NULL, NULL)) {
      const VkBufferCopy region = {.size = bytes};
      if (write) vkCmdCopyBuffer(g_cmd, staging, external, 1, &region);
      else vkCmdCopyBuffer(g_cmd, external, staging, 1, &region);
      const VkBufferMemoryBarrier barrier = {
         .sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
         .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
         .dstAccessMask = write ? VK_ACCESS_MEMORY_READ_BIT : VK_ACCESS_HOST_READ_BIT,
         .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
         .buffer = write ? external : staging,
         .size = VK_WHOLE_SIZE,
      };
      vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                           write ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_HOST_BIT,
                           0, 0, NULL, 1, &barrier, 0, NULL);
      if (vki_ext_cmd_end_submit_wait(test_name, "buffer", write ? "write" : "read", NULL, NULL)) {
         if (!write) {
            if (!coherent) {
               const VkMappedMemoryRange mr = {
                  .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                  .memory = smem,
                  .offset = 0,
                  .size = VK_WHOLE_SIZE,
               };
               vkInvalidateMappedMemoryRanges(g_vk, 1, &mr);
            }
            if (mode == VKI_COPY_SELF) {
               const unsigned char *got = (const unsigned char *)map;
               size_t i = 0;
               while (i < bytes && got[i] == want[i]) i++;
               ok = i == bytes;
               if (ok) vki_ext_group_printf("test=%s vk_self=match\n", test_name);
               else
                  vki_ext_group_printf("test=%s vk_self=mismatch row=0 byte=%zu got=0x%02x want=0x%02x\n", test_name,
                                       i, got[i], want[i]);
            } else {
               ok = vki_t2_match((const unsigned char *)map, want, bytes, test_name);
            }
         } else {
            ok = 1;
         }
      }
   }
   vki_ext_destroy_staging_buf(staging, smem, map);
   return ok;
}

static int
vki_vk_image_read_rgba(const char *test_name, VkImage image, const unsigned char *want)
{
   static const struct vki_blk_fmt rgba8 = {"r8g8b8a8_unorm", DXGI_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM, 1,
                                            4};
   struct vki_img_case shape = vki_blk_case(&rgba8, VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
   shape.w = IOP_W;
   shape.h = IOP_H;
   return vki_img_xfer(test_name, &shape, image, want, VKI_COPY_READ);
}

static void
vki_ext_test_d3d12_heap(void)
{
   const char *name = "d3d12_heap";
   g_step = name;
   unsigned char *want = malloc(VKI_T2_BYTES);
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed = NULL, *upload = NULL;
   HANDLE hnt = NULL;
   struct vki_vk_ext_buffer imported;
   memset(&imported, 0, sizeof(imported));
   int ok = 0;
   char why[160] = "out_of_memory";
   if (want == NULL) goto done;
   vki_t2_fill(want, VKI_T2_BYTES, 3);
   const D3D12_HEAP_DESC hd = {
      .SizeInBytes = VKI_T2_BYTES,
      .Properties = {.Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1},
      .Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
   };
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateHeap(g_vki_d12.dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   if (FAILED(hr) || heap == NULL) {
      snprintf(why, sizeof(why), "CreateHeap hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, VKI_T2_BYTES);
   hr = g_vki_d12.dev->lpVtbl->CreatePlacedResource(g_vki_d12.dev, heap, 0, &rd, D3D12_RESOURCE_STATE_COMMON,
                                                    NULL, &IID_ID3D12Resource, (void **)&placed);
   if (FAILED(hr) || placed == NULL) {
      snprintf(why, sizeof(why), "CreatePlacedResource hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   hr = vki_d12_upload_bytes(want, VKI_T2_BYTES, &upload);
   if (FAILED(hr) || upload == NULL || !vki_d12_begin(name)) {
      snprintf(why, sizeof(why), "upload hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   g_vki_d12.list->lpVtbl->CopyBufferRegion(g_vki_d12.list, placed, 0, upload, 0, VKI_T2_BYTES);
   if (!vki_d12_end_wait(name)) {
      snprintf(why, sizeof(why), "D3D12 copy/wait failed");
      goto done;
   }
   hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)heap, NULL, GENERIC_ALL,
                                                  NULL, &hnt);
   if (FAILED(hr) || hnt == NULL) {
      snprintf(why, sizeof(why), "CreateSharedHandle hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   vki_kmt_inspect_nt(name, hnt);
   if (!vki_vk_ext_buffer_create(name, VKI_T2_BYTES, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT, 0,
                                 hnt, NULL, 0, &imported)) {
      snprintf(why, sizeof(why), "Vulkan D3D12_HEAP import failed");
      goto done;
   }
   ok = vki_vk_buffer_transfer(name, imported.buf, want, VKI_T2_BYTES, VKI_COPY_READ);
   if (!ok) snprintf(why, sizeof(why), "Vulkan readback mismatch");

done:
   vki_ext_group_printf("test=%s heap=%p placed=%p nt=%p result=%d\n", name, (void *)heap, (void *)placed,
                        hnt, ok);
   vki_vk_ext_buffer_destroy(&imported);
   if (hnt != NULL) CloseHandle(hnt);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (placed != NULL) placed->lpVtbl->Release(placed);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* GetCopyableFootprints 的总数为 UINT64_MAX 表示资源描述无效："If pResourceDesc is
 * invalid, then the value of pTotalBytes is set to UINT64_MAX."
 * [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/nf-d3d12-id3d12device-getcopyablefootprints.md:115]。
 * 电脑上 WARP 实测：此时运行时把足迹、行数与行字节数组同样整个填成 0xFF，不保留
 * 调用前的值。描述无效时写一行原因与逐子资源的读数，why 不为空时写失败原因
 * （项名与总数），回 1；不用这个总数建缓冲。有效时回 0 */
static int
vki_d12_footprints_invalid(const char *test_name, const char *item, UINT64 total, UINT nsub,
                           const D3D12_PLACED_SUBRESOURCE_FOOTPRINT *fp, const UINT *rows,
                           const UINT64 *row_bytes, char *why, size_t why_len)
{
   if (total != UINT64_MAX) return 0;
   vki_ext_group_printf("test=%s item=%s footprints invalid total=0x%016llx subresources=%u\n", test_name, item,
                        (unsigned long long)total, (unsigned)nsub);
   for (UINT s = 0; s < nsub; s++)
      vki_ext_group_printf("test=%s item=%s footprint sub=%u offset=0x%016llx width=%u height=%u row_pitch=%u"
                           " rows=%u row_bytes=0x%016llx\n",
                           test_name, item, (unsigned)s, (unsigned long long)fp[s].Offset,
                           (unsigned)fp[s].Footprint.Width, (unsigned)fp[s].Footprint.Height,
                           (unsigned)fp[s].Footprint.RowPitch, (unsigned)rows[s], (unsigned long long)row_bytes[s]);
   if (why != NULL)
      snprintf(why, why_len, "%s footprints invalid total=0x%016llx", item, (unsigned long long)total);
   return 1;
}

static int
vki_d12_tex_case(D3D12_RESOURCE_FLAGS flags, uint32_t seed, const char *item)
{
   const char *name = "d3d12_tex";
   const size_t bytes = (size_t)IOP_W * IOP_H * 4u;
   unsigned char *want = malloc(bytes);
   ID3D12Resource *tex = NULL, *upload = NULL;
   HANDLE hnt = NULL;
   struct vki_ext_vk_img image;
   memset(&image, 0, sizeof(image));
   int ok = 0;
   if (want == NULL) return 0;
   vki_t2_fill(want, bytes, seed);
   const D3D12_HEAP_PROPERTIES hp = {
      .Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1};
   const D3D12_RESOURCE_DESC rd = {
      .Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D,
      .Width = IOP_W,
      .Height = IOP_H,
      .DepthOrArraySize = 1,
      .MipLevels = 1,
      .Format = DXGI_FORMAT_R8G8B8A8_UNORM,
      .SampleDesc = {.Count = 1},
      .Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN,
      .Flags = flags,
   };
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateCommittedResource(g_vki_d12.dev, &hp, D3D12_HEAP_FLAG_SHARED, &rd,
                                                               D3D12_RESOURCE_STATE_COMMON, NULL,
                                                               &IID_ID3D12Resource, (void **)&tex);
   if (FAILED(hr) || tex == NULL) {
      vki_ext_group_printf("test=%s item=%s CreateCommittedResource=0x%08lx\n", name, item, (unsigned long)hr);
      goto done;
   }
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   memset(&fp, 0, sizeof(fp));
   UINT rows = 0;
   UINT64 row_bytes = 0, total = 0;
   g_vki_d12.dev->lpVtbl->GetCopyableFootprints(g_vki_d12.dev, &rd, 0, 1, 0, &fp, &rows, &row_bytes, &total);
   if (vki_d12_footprints_invalid(name, item, total, 1, &fp, &rows, &row_bytes, NULL, 0)) goto done;
   if (total == 0 || rows != IOP_H || row_bytes < IOP_W * 4u) {
      vki_ext_group_printf("test=%s item=%s footprint rows=%u row_bytes=%llu total=%llu\n", name, item,
                           rows, (unsigned long long)row_bytes, (unsigned long long)total);
      goto done;
   }
   hr = vki_d12_create_buffer(D3D12_HEAP_TYPE_UPLOAD, total, &upload);
   if (FAILED(hr) || upload == NULL) {
      vki_ext_group_printf("test=%s item=%s upload_create=0x%08lx\n", name, item, (unsigned long)hr);
      goto done;
   }
   const D3D12_RANGE none = {0, 0};
   void *map = NULL;
   hr = upload->lpVtbl->Map(upload, 0, &none, &map);
   if (FAILED(hr) || map == NULL) {
      vki_ext_group_printf("test=%s item=%s upload_map=0x%08lx\n", name, item, (unsigned long)hr);
      goto done;
   }
   for (UINT y = 0; y < rows; y++) {
      memcpy((unsigned char *)map + fp.Offset + (size_t)y * fp.Footprint.RowPitch,
             want + (size_t)y * IOP_W * 4u, IOP_W * 4u);
   }
   upload->lpVtbl->Unmap(upload, 0, NULL);
   if (!vki_d12_begin(name)) goto done;
   D3D12_RESOURCE_BARRIER barrier;
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   barrier.Transition.pResource = tex;
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
   barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
   const D3D12_TEXTURE_COPY_LOCATION dst = {
      .pResource = tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = 0};
   const D3D12_TEXTURE_COPY_LOCATION src = {
      .pResource = upload, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = fp};
   g_vki_d12.list->lpVtbl->CopyTextureRegion(g_vki_d12.list, &dst, 0, 0, 0, &src, NULL);
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_DEST;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
   g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
   if (!vki_d12_end_wait(name)) goto done;
   hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)tex, NULL, GENERIC_ALL,
                                                  NULL, &hnt);
   if (FAILED(hr) || hnt == NULL) {
      vki_ext_group_printf("test=%s item=%s CreateSharedHandle=0x%08lx\n", name, item, (unsigned long)hr);
      goto done;
   }
   vki_kmt_inspect_nt(name, hnt);
   if (!vki_ext_import_vk_image(hnt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT,
                                VK_FORMAT_R8G8B8A8_UNORM, IOP_W, IOP_H, 1, VK_IMAGE_TILING_OPTIMAL,
                                VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &image)) {
      vki_ext_log_import_steps(name, "optimal", 1, &image);
      goto done;
   }
   ok = vki_vk_image_read_rgba(name, image.img, want);

done:
   vki_ext_group_printf("test=%s item=%s flags=0x%x nt=%p result=%d\n", name, item, (unsigned)flags, hnt, ok);
   vki_ext_destroy_vk_image(&image);
   if (hnt != NULL) CloseHandle(hnt);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   free(want);
   return ok;
}

static void
vki_ext_test_d3d12_tex(void)
{
   g_step = "d3d12_tex";
   const int rt = vki_d12_tex_case(D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET, 5, "rt");
   const int uav = vki_d12_tex_case(D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, 7, "uav");
   if (rt && uav) vki_ext_pass("d3d12_tex");
   else vki_ext_fail("d3d12_tex", rt ? "UAV texture import/readback failed" : "RT texture import/readback failed");
}

static int
vki_vk_timeline_create(const char *test_name, VkExternalSemaphoreHandleTypeFlagBits export_type, int inheritable,
                       LPCWSTR obj_name, VkSemaphore *sem_out)
{
   *sem_out = VK_NULL_HANDLE;
   SECURITY_ATTRIBUTES sa;
   memset(&sa, 0, sizeof(sa));
   sa.nLength = sizeof(sa);
   sa.bInheritHandle = inheritable ? TRUE : FALSE;
   VkExportSemaphoreWin32HandleInfoKHR ew;
   memset(&ew, 0, sizeof(ew));
   ew.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR;
   ew.pAttributes = &sa;
   ew.dwAccess = GENERIC_ALL;
   ew.name = obj_name;
   VkExportSemaphoreCreateInfo esci;
   memset(&esci, 0, sizeof(esci));
   esci.sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO;
   esci.pNext = export_type != 0 ? &ew : NULL;
   esci.handleTypes = (VkExternalSemaphoreHandleTypeFlags)export_type;
   const VkSemaphoreTypeCreateInfo type = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
      .pNext = export_type != 0 ? &esci : NULL,
      .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
      .initialValue = 0,
   };
   const VkSemaphoreCreateInfo sci = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
      .pNext = &type,
   };
   const VkResult r = vkCreateSemaphore(g_vk, &sci, NULL, sem_out);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkCreateSemaphore(timeline)=%s export_type=0x%x\n", test_name,
                           vk_result_str(r), (unsigned)export_type);
      return 0;
   }
   return 1;
}

static int
vki_vk_timeline_import(const char *test_name, VkSemaphore sem, VkExternalSemaphoreHandleTypeFlagBits htype,
                       HANDLE handle, LPCWSTR obj_name)
{
   const VkImportSemaphoreWin32HandleInfoKHR imp = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR,
      .semaphore = sem,
      .handleType = htype,
      .handle = handle,
      .name = obj_name,
   };
   const VkResult r = vkImportSemaphoreWin32HandleKHR(g_vk, &imp);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkImportSemaphoreWin32HandleKHR=%s htype=0x%x handle=%p\n", test_name,
                           vk_result_str(r), (unsigned)htype, handle);
      return 0;
   }
   return 1;
}

static int
vki_vk_timeline_export(const char *test_name, VkSemaphore sem, VkExternalSemaphoreHandleTypeFlagBits htype,
                       HANDLE *handle)
{
   *handle = NULL;
   const VkSemaphoreGetWin32HandleInfoKHR gi = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR,
      .semaphore = sem,
      .handleType = htype,
   };
   const VkResult r = vkGetSemaphoreWin32HandleKHR(g_vk, &gi, handle);
   if (r != VK_SUCCESS || *handle == NULL) {
      vki_ext_group_printf("test=%s vkGetSemaphoreWin32HandleKHR=%s htype=0x%x handle=%p\n", test_name,
                           vk_result_str(r), (unsigned)htype, *handle);
      return 0;
   }
   return 1;
}

static int
vki_vk_timeline_wait(const char *test_name, VkSemaphore sem, uint64_t value)
{
   const VkSemaphoreWaitInfo wi = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
      .semaphoreCount = 1,
      .pSemaphores = &sem,
      .pValues = &value,
   };
   const VkResult r = vkWaitSemaphores(g_vk, &wi, 5000000000ull);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkWaitSemaphores value=%llu result=%s\n", test_name,
                           (unsigned long long)value, vk_result_str(r));
      return 0;
   }
   return 1;
}

static int
vki_vk_timeline_signal(const char *test_name, VkSemaphore sem, uint64_t value, int gpu)
{
   VkResult r;
   if (gpu) {
      const VkTimelineSemaphoreSubmitInfo ti = {
         .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
         .signalSemaphoreValueCount = 1,
         .pSignalSemaphoreValues = &value,
      };
      const VkSubmitInfo si = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
         .pNext = &ti,
         .signalSemaphoreCount = 1,
         .pSignalSemaphores = &sem,
      };
      r = vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
   } else {
      const VkSemaphoreSignalInfo si = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO,
         .semaphore = sem,
         .value = value,
      };
      r = vkSignalSemaphore(g_vk, &si);
   }
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s timeline_signal gpu=%d value=%llu result=%s\n", test_name, gpu,
                           (unsigned long long)value, vk_result_str(r));
      return 0;
   }
   return 1;
}

static int
vki_d12_fence_round(const char *name, ID3D12Fence *fence, VkSemaphore sem)
{
   const HRESULT sig3 = fence->lpVtbl->Signal(fence, 3);
   const int wait3 = SUCCEEDED(sig3) && vki_vk_timeline_wait(name, sem, 3);
   const int sig5 = vki_vk_timeline_signal(name, sem, 5, 0);
   int completed5 = 0;
   const double t0 = now_ms();
   while (sig5 && now_ms() - t0 <= GPU_WAIT_MS) {
      if (fence->lpVtbl->GetCompletedValue(fence) >= 5) {
         completed5 = 1;
         break;
      }
      Sleep(1);
   }
   const int sig7 = vki_vk_timeline_signal(name, sem, 7, 1);
   HRESULT set7 = E_FAIL;
   DWORD wait7 = WAIT_FAILED;
   if (sig7) {
      set7 = fence->lpVtbl->SetEventOnCompletion(fence, 7, g_vki_d12.event);
      if (SUCCEEDED(set7)) wait7 = WaitForSingleObject(g_vki_d12.event, GPU_WAIT_MS);
   }
   const int gpu7 = SUCCEEDED(set7) && wait7 == WAIT_OBJECT_0;
   vki_ext_group_printf("test=%s d3d_signal3=0x%08lx vk_wait3=%d vk_signal5=%d d3d_completed5=%d"
                        " vk_gpu_signal7=%d d3d_wait7=%d wait=%lu\n",
                        name, (unsigned long)sig3, wait3, sig5, completed5, sig7, gpu7, (unsigned long)wait7);
   return wait3 && completed5 && gpu7;
}

static int
vki_d12_fence_forward(HANDLE *keep_nt)
{
   const char *name = "d3d12_fence";
   ID3D12Fence *fence = NULL;
   VkSemaphore sem = VK_NULL_HANDLE;
   HANDLE hnt = NULL;
   int ok = 0;
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateFence(g_vki_d12.dev, 0, D3D12_FENCE_FLAG_SHARED,
                                                   &IID_ID3D12Fence, (void **)&fence);
   if (SUCCEEDED(hr) && fence != NULL) {
      hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)fence, NULL,
                                                     GENERIC_ALL, NULL, &hnt);
   }
   if (FAILED(hr) || hnt == NULL) {
      vki_ext_group_printf("test=%s direction=d3d12_to_vk create_or_share=0x%08lx\n", name, (unsigned long)hr);
      goto done;
   }
   *keep_nt = hnt;
   if (!vki_vk_timeline_create(name, 0, 0, NULL, &sem)) goto done;
   if (!vki_vk_timeline_import(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, hnt, NULL)) goto done;
   ok = vki_d12_fence_round(name, fence, sem);

done:
   vki_ext_group_printf("test=%s direction=d3d12_to_vk result=%d nt=%p\n", name, ok, hnt);
   if (sem != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, sem, NULL);
   if (fence != NULL) fence->lpVtbl->Release(fence);
   if (hnt != NULL && *keep_nt != hnt) CloseHandle(hnt);
   return ok;
}

static int
vki_d12_fence_reverse(void)
{
   const char *name = "d3d12_fence";
   ID3D12Fence *fence = NULL;
   VkSemaphore sem = VK_NULL_HANDLE;
   HANDLE hnt = NULL;
   int ok = 0;
   if (!vki_vk_timeline_create(name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, 0, NULL, &sem)) goto done;
   if (!vki_vk_timeline_export(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, &hnt)) goto done;
   const HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, hnt, &IID_ID3D12Fence,
                                                              (void **)&fence);
   if (FAILED(hr) || fence == NULL) {
      vki_ext_group_printf("test=%s direction=vk_to_d3d12 OpenSharedHandle=0x%08lx\n", name, (unsigned long)hr);
      goto done;
   }
   ok = vki_d12_fence_round(name, fence, sem);

done:
   vki_ext_group_printf("test=%s direction=vk_to_d3d12 result=%d nt=%p\n", name, ok, hnt);
   if (hnt != NULL) CloseHandle(hnt);
   if (fence != NULL) fence->lpVtbl->Release(fence);
   if (sem != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, sem, NULL);
   return ok;
}

static HANDLE g_vki_d12_fence_nt;

static void
vki_ext_test_d3d12_fence(void)
{
   g_step = "d3d12_fence";
   g_vki_d12_fence_nt = NULL;
   if (!g_ext_has_semaphore_win32 || !g_ext_has_timeline || vkCreateSemaphore == NULL ||
       vkImportSemaphoreWin32HandleKHR == NULL || vkGetSemaphoreWin32HandleKHR == NULL ||
       vkWaitSemaphores == NULL || vkSignalSemaphore == NULL) {
      ID3D12Fence *fence = NULL;
      HRESULT hr = g_vki_d12.dev->lpVtbl->CreateFence(g_vki_d12.dev, 0, D3D12_FENCE_FLAG_SHARED,
                                                      &IID_ID3D12Fence, (void **)&fence);
      if (SUCCEEDED(hr) && fence != NULL) {
         (void)g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)fence, NULL,
                                                        GENERIC_ALL, NULL, &g_vki_d12_fence_nt);
         fence->lpVtbl->Release(fence);
      }
      vki_ext_skip("d3d12_fence", "no_extension", "device_extension_not_reported");
      return;
   }
   const int fwd = vki_d12_fence_forward(&g_vki_d12_fence_nt);
   const int rev = vki_d12_fence_reverse();
   if (fwd && rev) vki_ext_pass("d3d12_fence");
   else vki_ext_fail("d3d12_fence", fwd ? "Vulkan-exported timeline/D3D12 fence failed"
                                         : "D3D12-exported fence/Vulkan timeline failed");
}

static void
vki_ext_test_vk_export_to_d3d12(void)
{
   const char *name = "vk_export_to_d3d12";
   g_step = name;
   unsigned char *want = malloc(VKI_T2_BYTES);
   struct vki_vk_ext_buffer exported;
   memset(&exported, 0, sizeof(exported));
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed = NULL;
   int ok = 0;
   char why[160] = "out_of_memory";
   if (want == NULL) goto done;
   vki_t2_fill(want, VKI_T2_BYTES, 9);
   if (!vki_vk_ext_buffer_create(name, VKI_T2_BYTES, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 1,
                                 NULL, NULL, 0, &exported)) {
      snprintf(why, sizeof(why), "Vulkan OPAQUE_WIN32 export failed");
      goto done;
   }
   g_step = "vk_export_to_d3d12.write";
   if (!vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_WRITE)) {
      snprintf(why, sizeof(why), "Vulkan pattern write failed");
      goto done;
   }
   /* 交给 D3D12 之前先在 Vulkan 一侧读回 */
   if (!vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_SELF)) {
      snprintf(why, sizeof(why), "Vulkan side vk_self mismatch");
      goto done;
   }
   vki_ext_group_printf("test=%s vk_write=ok nt=%p\n", name, exported.handle);
   if (!vki_kmt_inspect_nt(name, exported.handle)) {
      snprintf(why, sizeof(why), "D12S shared description unavailable; D3D12 heap open not attempted");
      goto done;
   }
   g_step = "vk_export_to_d3d12.open_heap";
   IUnknown *opened = NULL;
   HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, exported.handle, &IID_IUnknown,
                                                        (void **)&opened);
   if (SUCCEEDED(hr) && opened != NULL) {
      hr = opened->lpVtbl->QueryInterface(opened, &IID_ID3D12Heap, (void **)&heap);
   }
   vki_ext_group_printf("test=%s open_heap_hr=0x%08lx heap=%p\n", name, (unsigned long)hr, (void *)heap);
   if (opened != NULL) opened->lpVtbl->Release(opened);
   if (FAILED(hr) || heap == NULL) {
      snprintf(why, sizeof(why), "OpenSharedHandle(ID3D12Heap) hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   g_step = "vk_export_to_d3d12.place";
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, VKI_T2_BYTES);
   const HRESULT place_hr = g_vki_d12.dev->lpVtbl->CreatePlacedResource(
      g_vki_d12.dev, heap, 0, &rd, D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource, (void **)&placed);
   if (FAILED(place_hr) || placed == NULL) {
      snprintf(why, sizeof(why), "CreatePlacedResource hr=0x%08lx", (unsigned long)place_hr);
      goto done;
   }
   g_step = "vk_export_to_d3d12.readback";
   ok = vki_d12_read_and_match(placed, want, VKI_T2_BYTES, name);
   if (!ok) snprintf(why, sizeof(why), "D3D12 readback mismatch");

done:
   vki_ext_group_printf("test=%s heap=%p placed=%p result=%d\n", name, (void *)heap, (void *)placed, ok);
   if (placed != NULL) placed->lpVtbl->Release(placed);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   vki_vk_ext_buffer_close_handle(&exported);
   vki_vk_ext_buffer_destroy(&exported);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* ---- vk_export_image_to_d3d12 ----------------------------------------------------------------------------------- */
/* 驱动导出专用于图像的分配时，把应用在 VkImageCreateInfo 里给的用途换算成描述块的资源标志。取值是 D3D12 DDI 的
 * 资源标志（WDK d3d12umddi.h 的 D3D12DDI_RESOURCE_FLAGS_0003）：SAMPLED 或 INPUT_ATTACHMENT → SHADER_RESOURCE
 * （0x10），COLOR_ATTACHMENT → RENDER_TARGET（0x1），STORAGE → UNORDERED_ACCESS（0x80）；传输用途不换算。
 * 探针按同一张表独立算出期望值，驱动若按自己为内部拷贝补过位的用途换算，这里会对不上 */
static uint32_t
vki_export_ddi_flags(VkImageUsageFlags usage)
{
   uint32_t flags = 0;
   if (usage & (VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT)) flags |= 0x10u;
   if (usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) flags |= 0x1u;
   if (usage & VK_IMAGE_USAGE_STORAGE_BIT) flags |= 0x80u;
   return flags;
}

/* 同一组 DDI 标志在 D3D12 API（GetDesc 返回的 D3D12_RESOURCE_FLAGS，SDK d3d12.h）里的写法：API 以
 * DENY_SHADER_RESOURCE（0x8）表示不可采样、可采样时不置位；RENDER_TARGET 对 ALLOW_RENDER_TARGET（0x1），
 * UNORDERED_ACCESS 对 ALLOW_UNORDERED_ACCESS（0x4）。两种写法位值不同：DDI 的 0x10 在 API 里是
 * ALLOW_CROSS_ADAPTER */
static uint32_t
vki_export_api_flags(uint32_t ddi)
{
   uint32_t flags = 0;
   if ((ddi & 0x10u) == 0) flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
   if (ddi & 0x1u) flags |= D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
   if (ddi & 0x80u) flags |= D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
   return flags;
}

static uint32_t
vki_rd_u32(const unsigned char *p, size_t off)
{
   uint32_t v;
   memcpy(&v, p + off, sizeof(v));
   return v;
}

static uint64_t
vki_rd_u64(const unsigned char *p, size_t off)
{
   uint64_t v;
   memcpy(&v, p + off, sizeof(v));
   return v;
}

/* D3D12 把打开的纹理拷进回读缓冲，按行与期望的块数据逐字节比 */
static int
vki_d12_tex_read_and_match(const char *test_name, const struct vki_blk_fmt *f, ID3D12Resource *tex,
                           const D3D12_RESOURCE_DESC *rd, const unsigned char *want, char *why, size_t why_len)
{
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp;
   memset(&fp, 0, sizeof(fp));
   UINT rows = 0;
   UINT64 row_bytes = 0, total = 0;
   ID3D12Resource *rb = NULL;
   int ok = 0;
   g_vki_d12.dev->lpVtbl->GetCopyableFootprints(g_vki_d12.dev, rd, 0, 1, 0, &fp, &rows, &row_bytes, &total);
   vki_ext_group_printf("test=%s item=%s footprint rows=%u row_bytes=%llu row_pitch=%u total=%llu\n", test_name,
                        f->item, rows, (unsigned long long)row_bytes, (unsigned)fp.Footprint.RowPitch,
                        (unsigned long long)total);
   if (vki_d12_footprints_invalid(test_name, f->item, total, 1, &fp, &rows, &row_bytes, why, why_len)) return 0;
   if (total == 0 || rows != vki_blk_rows(f) || row_bytes != vki_blk_row_bytes(f)) {
      snprintf(why, why_len, "%s GetCopyableFootprints rows=%u row_bytes=%llu", f->item, rows,
               (unsigned long long)row_bytes);
      return 0;
   }
   HRESULT hr = vki_d12_create_buffer(D3D12_HEAP_TYPE_READBACK, total, &rb);
   if (FAILED(hr) || rb == NULL) {
      snprintf(why, why_len, "%s readback buffer hr=0x%08lx", f->item, (unsigned long)hr);
      return 0;
   }
   if (vki_d12_begin(test_name)) {
      D3D12_RESOURCE_BARRIER barrier;
      memset(&barrier, 0, sizeof(barrier));
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
      barrier.Transition.pResource = tex;
      barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
      barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
      barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
      g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
      const D3D12_TEXTURE_COPY_LOCATION dst = {
         .pResource = rb, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = fp};
      const D3D12_TEXTURE_COPY_LOCATION src = {
         .pResource = tex, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = 0};
      g_vki_d12.list->lpVtbl->CopyTextureRegion(g_vki_d12.list, &dst, 0, 0, 0, &src, NULL);
      barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
      barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
      g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
      if (vki_d12_end_wait(test_name)) {
         const D3D12_RANGE all = {0, (SIZE_T)total};
         void *map = NULL;
         hr = rb->lpVtbl->Map(rb, 0, &all, &map);
         if (SUCCEEDED(hr) && map != NULL) {
            const size_t rlen = vki_blk_row_bytes(f);
            ok = 1;
            for (UINT y = 0; y < rows && ok; y++) {
               const unsigned char *got = (const unsigned char *)map + fp.Offset + (size_t)y * fp.Footprint.RowPitch;
               const unsigned char *exp = want + (size_t)y * rlen;
               for (size_t x = 0; x < rlen; x++) {
                  if (got[x] != exp[x]) {
                     vki_ext_group_printf("test=%s item=%s d3d_readback=mismatch row=%u byte=%zu got=0x%02x"
                                          " want=0x%02x\n",
                                          test_name, f->item, y, x, got[x], exp[x]);
                     ok = 0;
                     break;
                  }
               }
            }
            rb->lpVtbl->Unmap(rb, 0, NULL);
            if (ok) vki_ext_group_printf("test=%s item=%s d3d_readback=match\n", test_name, f->item);
            else snprintf(why, why_len, "%s D3D12 readback mismatch", f->item);
         } else {
            snprintf(why, why_len, "%s readback Map hr=0x%08lx", f->item, (unsigned long)hr);
         }
      } else {
         snprintf(why, why_len, "%s D3D12 copy/wait failed", f->item);
      }
   } else {
      snprintf(why, why_len, "%s D3D12 command list reset failed", f->item);
   }
   rb->lpVtbl->Release(rb);
   return ok;
}

/* 一种格式：PanVK 建可导出的 OPTIMAL 图像（专用分配、OPAQUE_WIN32）并写入已知数据，导出 NT 句柄；核对描述块的
 * 资源字段，D3D12 按 ID3D12Resource 打开，核对 GetDesc，再由 D3D12 拷进回读缓冲逐字节比。
 * 回 1 通过、0 失败、-1 设备不支持这种格式的采样、写入或导出（写出查询结果） */
static int
vki_vk_export_image_case(const struct vki_blk_fmt *f, uint32_t seed, char *why, size_t why_len)
{
   const char *name = "vk_export_image_to_d3d12";
   /* 只带传输与采样（传输源供交出之前的自读）：驱动为内部拷贝会给这种图像补上颜色附件与存储用途，期望值仍只有
    * SHADER_RESOURCE */
   const VkImageUsageFlags usage =
      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
   const uint32_t want_ddi = vki_export_ddi_flags(usage);
   const uint32_t want_api = vki_export_api_flags(want_ddi);
   const size_t bytes = vki_blk_bytes(f);
   const struct vki_img_case shape = vki_blk_case(f, usage);
   unsigned char priv[VKI_SHARED_PRIV_BYTES];
   unsigned char *want = NULL;
   VkImage img = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   HANDLE hnt = NULL;
   ID3D12Resource *res = NULL;
   int ok = 0;

   if (!vki_vk_format_supported(name, f->item, f->vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, usage,
                                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT,
                                VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT)) {
      snprintf(why, why_len, "%s vulkan_format_unsupported", f->item);
      return -1;
   }
   if (vkGetMemoryWin32HandleKHR == NULL) {
      snprintf(why, why_len, "%s vkGetMemoryWin32HandleKHR missing", f->item);
      return 0;
   }
   want = malloc(bytes);
   if (want == NULL) {
      snprintf(why, why_len, "%s out_of_memory", f->item);
      return 0;
   }
   vki_blk_fill(want, f, seed);

   g_step = "vk_export_image_to_d3d12.create";
   const VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   const VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = f->vk,
      .extent = {VKI_BLK_W, VKI_BLK_H, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   const char *step = "vkCreateImage";
   VkResult r = vkCreateImage(g_vk, &ici, NULL, &img);
   uint32_t idx = UINT32_MAX;
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   if (r == VK_SUCCESS) {
      vkGetImageMemoryRequirements(g_vk, img, &req);
      idx = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      if (idx == UINT32_MAX) {
         snprintf(why, why_len, "%s no device-local memory type in 0x%x", f->item, req.memoryTypeBits);
         goto done;
      }
      const VkMemoryDedicatedAllocateInfo ded = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
         .image = img,
      };
      const VkExportMemoryWin32HandleInfoKHR ew = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
         .pNext = &ded,
         .dwAccess = GENERIC_ALL,
      };
      const VkExportMemoryAllocateInfo em = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
         .pNext = &ew,
         .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      const VkMemoryAllocateInfo ai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .pNext = &em,
         .allocationSize = req.size,
         .memoryTypeIndex = idx,
      };
      step = "vkAllocateMemory";
      r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
   }
   if (r == VK_SUCCESS) {
      step = "vkBindImageMemory";
      r = vkBindImageMemory(g_vk, img, mem, 0);
   }
   if (r == VK_SUCCESS) {
      const VkMemoryGetWin32HandleInfoKHR gi = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
         .memory = mem,
         .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      step = "vkGetMemoryWin32HandleKHR";
      r = vkGetMemoryWin32HandleKHR(g_vk, &gi, &hnt);
   }
   vki_ext_group_printf("test=%s item=%s vk_format=%d usage=0x%x req_size=%llu type=%u step=%s result=%s nt=%p\n",
                        name, f->item, (int)f->vk, (unsigned)usage, (unsigned long long)req.size, idx, step,
                        vk_result_str(r), hnt);
   if (r != VK_SUCCESS || hnt == NULL) {
      snprintf(why, why_len, "%s %s=%s", f->item, step, vk_result_str(r));
      goto done;
   }

   g_step = "vk_export_image_to_d3d12.write";
   if (!vki_img_xfer(name, &shape, img, want, VKI_COPY_WRITE)) {
      snprintf(why, why_len, "%s Vulkan image write failed", f->item);
      goto done;
   }
   /* 交给 D3D12 之前先在 Vulkan 一侧读回：自读不一致是 Vulkan 一侧的错，不再交对方 */
   g_step = "vk_export_image_to_d3d12.vk_self";
   if (!vki_img_xfer(name, &shape, img, want, VKI_COPY_SELF)) {
      snprintf(why, why_len, "%s Vulkan side vk_self mismatch", f->item);
      goto done;
   }

   /* 描述块的偏移按 D3D 两侧共用的只读契约：flags 8、resource_type 44、format 48、width 52、height 56、
    * mip_levels 64、resource_flags 80、modifier 96、image_size 104、row_pitch 112 */
   g_step = "vk_export_image_to_d3d12.desc";
   memset(priv, 0, sizeof(priv));
   if (!vki_kmt_inspect_nt_priv(name, hnt, priv)) {
      snprintf(why, why_len, "%s D12S shared description unavailable", f->item);
      goto done;
   }
   const unsigned char *desc = priv + 56;
   const uint32_t d_flags = vki_rd_u32(desc, 8);
   const uint32_t d_type = vki_rd_u32(desc, 44);
   const uint32_t d_format = vki_rd_u32(desc, 48);
   const uint32_t d_width = vki_rd_u32(desc, 52);
   const uint32_t d_height = vki_rd_u32(desc, 56);
   const uint32_t d_mips = vki_rd_u32(desc, 64);
   const uint32_t d_rflags = vki_rd_u32(desc, 80);
   /* HAS_RESOURCE（0x1）置位、资源类型为二维纹理（3） */
   const int desc_ok = (d_flags & 0x1u) != 0 && d_type == 3u && d_format == (uint32_t)f->dxgi &&
                       d_width == VKI_BLK_W && d_height == VKI_BLK_H && d_mips == 1u && d_rflags == want_ddi;
   vki_ext_group_printf("test=%s item=%s desc desc_flags=0x%x resource_type=%u format=%u want_format=%u width=%u"
                        " height=%u mips=%u resource_flags=0x%x want_resource_flags=0x%x modifier=0x%llx"
                        " image_size=%llu row_pitch=%llu match=%d\n",
                        name, f->item, d_flags, d_type, d_format, (unsigned)f->dxgi, d_width, d_height, d_mips,
                        d_rflags, want_ddi, (unsigned long long)vki_rd_u64(desc, 96),
                        (unsigned long long)vki_rd_u64(desc, 104), (unsigned long long)vki_rd_u64(desc, 112),
                        desc_ok);
   if (!desc_ok) {
      snprintf(why, why_len, "%s description block resource fields differ (resource_flags=0x%x want 0x%x)", f->item,
               d_rflags, want_ddi);
      goto done;
   }

   g_step = "vk_export_image_to_d3d12.open";
   HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, hnt, &IID_ID3D12Resource, (void **)&res);
   if (FAILED(hr) || res == NULL) {
      /* 再按 IUnknown 打开一次，记下运行时把这块分配当成了什么对象 */
      IUnknown *any = NULL;
      ID3D12Heap *heap = NULL;
      const HRESULT any_hr =
         g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, hnt, &IID_IUnknown, (void **)&any);
      if (SUCCEEDED(any_hr) && any != NULL) {
         (void)any->lpVtbl->QueryInterface(any, &IID_ID3D12Heap, (void **)&heap);
      }
      vki_ext_group_printf("test=%s item=%s open_resource_hr=0x%08lx open_unknown_hr=0x%08lx opened_as=%s\n", name,
                           f->item, (unsigned long)hr, (unsigned long)any_hr,
                           heap != NULL ? "heap" : (any != NULL ? "other" : "none"));
      if (heap != NULL) heap->lpVtbl->Release(heap);
      if (any != NULL) any->lpVtbl->Release(any);
      snprintf(why, why_len, "%s OpenSharedHandle(ID3D12Resource) hr=0x%08lx", f->item, (unsigned long)hr);
      goto done;
   }
   D3D12_RESOURCE_DESC rd;
   memset(&rd, 0, sizeof(rd));
   res->lpVtbl->GetDesc(res, &rd);
   /* Flags 只核与用途有关的四位：运行时可能另加与用途无关的位（例如 ALLOW_SIMULTANEOUS_ACCESS 0x20），这些位
    * 不由用途换算而来，全字比较会把它们误判成不一致。明细行照打全字 */
   const uint32_t usage_mask = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL |
                               D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS | D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
   const uint32_t got_usage = (uint32_t)rd.Flags & usage_mask;
   const int getdesc_ok = rd.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && rd.Width == VKI_BLK_W &&
                          rd.Height == VKI_BLK_H && rd.DepthOrArraySize == 1 && rd.MipLevels == 1 &&
                          rd.Format == f->dxgi && rd.SampleDesc.Count == 1 && got_usage == want_api;
   vki_ext_group_printf("test=%s item=%s GetDesc dimension=%u width=%llu height=%u depth=%u mips=%u format=%u"
                        " samples=%u layout=%u flags=0x%x usage_mask=0x%x usage_flags=0x%x want_usage_flags=0x%x"
                        " match=%d\n",
                        name, f->item, (unsigned)rd.Dimension, (unsigned long long)rd.Width, (unsigned)rd.Height,
                        (unsigned)rd.DepthOrArraySize, (unsigned)rd.MipLevels, (unsigned)rd.Format,
                        (unsigned)rd.SampleDesc.Count, (unsigned)rd.Layout, (unsigned)rd.Flags, usage_mask, got_usage,
                        want_api, getdesc_ok);
   if (!getdesc_ok) {
      snprintf(why, why_len, "%s GetDesc differs (format=%u flags=0x%x usage_flags=0x%x want %u 0x%x)", f->item,
               (unsigned)rd.Format, (unsigned)rd.Flags, got_usage, (unsigned)f->dxgi, want_api);
      goto done;
   }

   g_step = "vk_export_image_to_d3d12.readback";
   ok = vki_d12_tex_read_and_match(name, f, res, &rd, want, why, why_len);

done:
   if (res != NULL) res->lpVtbl->Release(res);
   if (hnt != NULL) CloseHandle(hnt);
   if (img != VK_NULL_HANDLE || mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (img != VK_NULL_HANDLE) vkDestroyImage(g_vk, img, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   free(want);
   return ok;
}

static void
vki_ext_test_vk_export_image_to_d3d12(void)
{
   static const struct vki_blk_fmt fmts[] = {
      {"bc1_unorm", DXGI_FORMAT_BC1_UNORM, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, 4, 8},
      {"r8g8b8a8_srgb", DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, VK_FORMAT_R8G8B8A8_SRGB, 1, 4},
   };
   const char *name = "vk_export_image_to_d3d12";
   g_step = name;
   int failed = 0;
   int skipped = 0;
   char first_fail[192] = "";
   for (uint32_t i = 0; i < (uint32_t)(sizeof(fmts) / sizeof(fmts[0])); i++) {
      char why[192] = "";
      const int r = vki_vk_export_image_case(&fmts[i], 60u + i, why, sizeof(why));
      vki_ext_group_printf("test=%s item=%s result=%d%s%s\n", name, fmts[i].item, r, why[0] ? " detail=" : "", why);
      if (r == 0 && !failed) {
         failed = 1;
         snprintf(first_fail, sizeof(first_fail), "%s", why);
      } else if (r < 0) {
         skipped++;
      }
   }
   /* 子项跳过只来自 Vulkan 的查询不报导出（按规范可跳过），其余子项通过时整项通过；全部跳过时整项 SKIP */
   if (failed) vki_ext_fail(name, first_fail);
   else if (skipped == (int)(sizeof(fmts) / sizeof(fmts[0])))
      vki_ext_skip(name, "vulkan_format_unsupported", "format_query_supported=0");
   else vki_ext_pass(name);
}

/* ---- 外部内存矩阵：方向 × 对象或格式 × 句柄 -------------------------------------------------------------------- */
/* 期望值按 Vulkan 规范与驱动的设计写：不透明句柄的导出永不因 D3D 表达不了而失败，能描述成二维单平面纹理的
 * 写资源字段（D3D 打开成纹理），表达不了的（深度、多平面）退回只有堆的描述块，Vulkan 之间照样能导入。
 * 每格先在 Vulkan 一侧自读再交对方。下表是全部用例的图像形状，子进程按下标取同一形状建图导入。 */
#define VKI_X_RGBA8_CASE(item_, w_, h_, mips_, layers_, usage_, tiling_)                                                    \
   {item_, VK_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, w_, h_, mips_, layers_, 1, usage_, tiling_,             \
    VK_IMAGE_ASPECT_COLOR_BIT, 1, {{VK_IMAGE_ASPECT_COLOR_BIT, 1, 4, 0}, {0, 0, 0, 0}}, 0}
#define VKI_X_XFER (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)

enum {
   VKI_X_RGBA8 = 0,
   VKI_X_R8,
   VKI_X_RG8,
   VKI_X_RG16F,
   VKI_X_STORAGE,
   VKI_X_MIPS7,
   VKI_X_LAYERS4,
   VKI_X_RT,
   VKI_X_D32,
   VKI_X_D24S8,
   VKI_X_NV12,
   VKI_X_VK_OPTIMAL,
   VKI_X_VK_INTERLEAVED,
   VKI_X_VK_LINEAR,
   VKI_X_COUNT,
};

static const struct vki_img_case g_vki_x_cases[VKI_X_COUNT] = {
   [VKI_X_RGBA8] = VKI_X_RGBA8_CASE("r8g8b8a8_unorm", 64, 64, 1, 1, VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_R8] = {"r8_unorm", VK_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, 64, 64, 1, 1, 1,
                 VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                 {{VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 0}, {0, 0, 0, 0}}, 0},
   [VKI_X_RG8] = {"r8g8_unorm", VK_FORMAT_R8G8_UNORM, DXGI_FORMAT_R8G8_UNORM, 64, 64, 1, 1, 1,
                  VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                  {{VK_IMAGE_ASPECT_COLOR_BIT, 1, 2, 0}, {0, 0, 0, 0}}, 0},
   [VKI_X_RG16F] = {"r16g16_sfloat", VK_FORMAT_R16G16_SFLOAT, DXGI_FORMAT_R16G16_FLOAT, 64, 64, 1, 1, 1,
                    VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                    {{VK_IMAGE_ASPECT_COLOR_BIT, 1, 4, 0}, {0, 0, 0, 0}}, 0},
   /* 存储用途挡掉 AFBC，修饰符落到 16×16 交错 */
   [VKI_X_STORAGE] = VKI_X_RGBA8_CASE("r8g8b8a8_storage", 64, 64, 1, 1,
                                 VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
                                 VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_MIPS7] = VKI_X_RGBA8_CASE("r8g8b8a8_256_mips7", 256, 256, 7, 1, VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT,
                               VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_LAYERS4] = VKI_X_RGBA8_CASE("r8g8b8a8_64_layers4", 64, 64, 1, 4, VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT,
                                 VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_RT] = VKI_X_RGBA8_CASE("r8g8b8a8_color_attachment", 64, 64, 1, 1,
                            VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                            VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_D32] = {"d32_sfloat", VK_FORMAT_D32_SFLOAT, DXGI_FORMAT_UNKNOWN, 64, 64, 1, 1, 1, VKI_X_XFER,
                  VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                  {{VK_IMAGE_ASPECT_DEPTH_BIT, 1, 4, 0}, {0, 0, 0, 0}}, 1},
   [VKI_X_D24S8] = {"d24_unorm_s8_uint", VK_FORMAT_D24_UNORM_S8_UINT, DXGI_FORMAT_UNKNOWN, 64, 64, 1, 1, 1,
                    VKI_X_XFER, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, 2,
                    {{VK_IMAGE_ASPECT_DEPTH_BIT, 1, 4, 1}, {VK_IMAGE_ASPECT_STENCIL_BIT, 1, 1, 0}}, 0},
   [VKI_X_NV12] = {"g8_b8r8_2plane_420_unorm", VK_FORMAT_G8_B8R8_2PLANE_420_UNORM, DXGI_FORMAT_UNKNOWN, 64, 64, 1, 1,
                   1, VKI_X_XFER, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_ASPECT_COLOR_BIT, 2,
                   {{VK_IMAGE_ASPECT_PLANE_0_BIT, 1, 1, 0}, {VK_IMAGE_ASPECT_PLANE_1_BIT, 2, 2, 0}}, 0},
   [VKI_X_VK_OPTIMAL] = VKI_X_RGBA8_CASE("r8g8b8a8_optimal", 64, 64, 1, 1,
                                    VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                    VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_VK_INTERLEAVED] = VKI_X_RGBA8_CASE("r8g8b8a8_interleaved", 64, 64, 1, 1,
                                        VKI_X_XFER | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT,
                                        VK_IMAGE_TILING_OPTIMAL),
   [VKI_X_VK_LINEAR] = VKI_X_RGBA8_CASE("r8g8b8a8_linear", 64, 64, 1, 1, VKI_X_XFER, VK_IMAGE_TILING_LINEAR),
};

/* 描述块里可共享布局的三种修饰符：线性、16×16 交错、AFBC 16×16 */
static const uint64_t g_vki_shareable_modifiers[3] = {0x0ull, 0x0810000000000001ull, 0x0800000000000051ull};

static int vki_vk_spawn_start(const char *test_name, unsigned long long value, HANDLE inherit, HANDLE *process,
                              DWORD *pid);
static int vki_vk_spawn_reap(const char *test_name, HANDLE process, DWORD pid);

struct vki_img_export {
   VkImage img;
   VkDeviceMemory mem;
   HANDLE h;
   int h_is_nt;
   VkDeviceSize size;
   uint32_t type;
};

static void
vki_img_export_destroy(struct vki_img_export *e)
{
   if (e->img != VK_NULL_HANDLE || e->mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (e->img != VK_NULL_HANDLE) vkDestroyImage(g_vk, e->img, NULL);
   if (e->mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, e->mem, NULL);
   if (e->h != NULL && e->h_is_nt) CloseHandle(e->h);
   memset(e, 0, sizeof(*e));
}

/* 查一种形状、句柄类型与建图标志的外部内存特性，写一行查询结果；res 收 vkGetPhysicalDeviceImageFormatProperties2
 * 的返回值 */
static VkExternalMemoryFeatureFlags
vki_img_query(const char *test_name, const struct vki_img_case *c, VkExternalMemoryHandleTypeFlagBits htype,
              VkImageCreateFlags flags, VkResult *res)
{
   PFN_vkGetPhysicalDeviceImageFormatProperties2KHR get_ifp = p_vkGetPhysicalDeviceImageFormatProperties2KHR;
   if (get_ifp == NULL) {
      get_ifp = (PFN_vkGetPhysicalDeviceImageFormatProperties2KHR)p_vkGetInstanceProcAddr(
         g_inst, "vkGetPhysicalDeviceImageFormatProperties2");
   }
   VkExternalImageFormatProperties eifp = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES};
   VkImageFormatProperties2 ifp = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2, .pNext = &eifp};
   const VkPhysicalDeviceExternalImageFormatInfo eif = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO,
      .handleType = htype,
   };
   const VkPhysicalDeviceImageFormatInfo2 info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
      .pNext = &eif,
      .format = c->vk,
      .type = VK_IMAGE_TYPE_2D,
      .tiling = c->tiling,
      .usage = c->usage,
      .flags = flags,
   };
   *res = get_ifp != NULL ? get_ifp(g_pd, &info, &ifp) : VK_RESULT_MAX_ENUM;
   const VkExternalMemoryFeatureFlags ext =
      *res == VK_SUCCESS ? eifp.externalMemoryProperties.externalMemoryFeatures : 0;
   vki_ext_group_printf("test=%s item=%s query htype=0x%x tiling=%d usage=0x%x flags=0x%x"
                        " vkGetPhysicalDeviceImageFormatProperties2=%s externalMemoryFeatures=0x%x\n",
                        test_name, c->item, (unsigned)htype, (int)c->tiling, (unsigned)c->usage, (unsigned)flags,
                        vki_ext_vk_str(*res), (unsigned)ext);
   return ext;
}

/* 按形状建可导出的图像并专用分配导出。want_props 为 0 时选设备本地的内存类型，否则须含 want_props；name 只对
 * NT 句柄有效；inherit 写进 SECURITY_ATTRIBUTES::bInheritHandle。回 1 成功、0 失败、-1 查询报"格式不支持"
 * （VK_ERROR_FORMAT_NOT_SUPPORTED，按规范不报告）；查询成功却不报 EXPORTABLE 判失败：设计上不透明句柄按
 * 整块内存报可导出，与格式无关 */
static int
vki_img_export_create(const char *test_name, const struct vki_img_case *c, VkExternalMemoryHandleTypeFlagBits htype,
                      VkMemoryPropertyFlags want_props, LPCWSTR name, int inherit, struct vki_img_export *e,
                      char *why, size_t why_len)
{
   memset(e, 0, sizeof(*e));
   e->h_is_nt = htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
   VkResult qr;
   const VkExternalMemoryFeatureFlags ext = vki_img_query(test_name, c, htype, 0, &qr);
   if (qr == VK_ERROR_FORMAT_NOT_SUPPORTED) {
      snprintf(why, why_len, "%s format_not_supported", c->item);
      return -1;
   }
   if (qr != VK_SUCCESS || (ext & VK_EXTERNAL_MEMORY_FEATURE_EXPORTABLE_BIT) == 0) {
      snprintf(why, why_len, "%s query result=%s externalMemoryFeatures=0x%x without EXPORTABLE", c->item,
               vki_ext_vk_str(qr), (unsigned)ext);
      return 0;
   }
   const VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = (VkExternalMemoryHandleTypeFlags)htype,
   };
   const VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = c->vk,
      .extent = {c->w, c->h, 1},
      .mipLevels = c->mips,
      .arrayLayers = c->layers,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = c->tiling,
      .usage = c->usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   const char *step = "vkCreateImage";
   VkResult r = vkCreateImage(g_vk, &ici, NULL, &e->img);
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   e->type = UINT32_MAX;
   if (r == VK_SUCCESS) {
      vkGetImageMemoryRequirements(g_vk, e->img, &req);
      e->size = req.size;
      if (want_props != 0) {
         VkPhysicalDeviceMemoryProperties mp;
         vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
         for (uint32_t i = 0; i < mp.memoryTypeCount && e->type == UINT32_MAX; i++) {
            if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want_props) == want_props)
               e->type = i;
         }
      } else {
         e->type = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      }
      if (e->type == UINT32_MAX) {
         step = "memory_type";
         r = VK_ERROR_FEATURE_NOT_PRESENT;
      }
   }
   if (r == VK_SUCCESS) {
      SECURITY_ATTRIBUTES sa;
      memset(&sa, 0, sizeof(sa));
      sa.nLength = sizeof(sa);
      sa.bInheritHandle = inherit ? TRUE : FALSE;
      const VkMemoryDedicatedAllocateInfo ded = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
         .image = e->img,
      };
      const VkExportMemoryWin32HandleInfoKHR ew = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
         .pNext = &ded,
         .pAttributes = &sa,
         .dwAccess = GENERIC_ALL,
         .name = name,
      };
      const VkExportMemoryAllocateInfo em = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
         .pNext = e->h_is_nt ? (const void *)&ew : (const void *)&ded,
         .handleTypes = (VkExternalMemoryHandleTypeFlags)htype,
      };
      const VkMemoryAllocateInfo ai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .pNext = &em,
         .allocationSize = req.size,
         .memoryTypeIndex = e->type,
      };
      step = "vkAllocateMemory";
      r = vkAllocateMemory(g_vk, &ai, NULL, &e->mem);
   }
   if (r == VK_SUCCESS) {
      step = "vkBindImageMemory";
      r = vkBindImageMemory(g_vk, e->img, e->mem, 0);
   }
   if (r == VK_SUCCESS) {
      const VkMemoryGetWin32HandleInfoKHR gi = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
         .memory = e->mem,
         .handleType = htype,
      };
      step = "vkGetMemoryWin32HandleKHR";
      r = vkGetMemoryWin32HandleKHR != NULL ? vkGetMemoryWin32HandleKHR(g_vk, &gi, &e->h) : VK_ERROR_EXTENSION_NOT_PRESENT;
   }
   vki_ext_group_printf("test=%s item=%s export htype=0x%x %ux%u mips=%u layers=%u req_size=%llu type=%u step=%s"
                        " result=%s handle=%p\n",
                        test_name, c->item, (unsigned)htype, c->w, c->h, c->mips, c->layers,
                        (unsigned long long)req.size, e->type, step, vk_result_str(r), e->h);
   if (r != VK_SUCCESS || e->h == NULL) {
      snprintf(why, why_len, "%s %s=%s", c->item, step, vk_result_str(r));
      return 0;
   }
   return 1;
}

/* 写入图样并在 Vulkan 一侧自读；失败时 why 写 "Vulkan side" */
static int
vki_img_write_self(const char *test_name, const struct vki_img_case *c, VkImage img, const unsigned char *want,
                   char *why, size_t why_len)
{
   if (!vki_img_xfer(test_name, c, img, want, VKI_COPY_WRITE)) {
      snprintf(why, why_len, "%s Vulkan image write failed", c->item);
      return 0;
   }
   if (!vki_img_xfer(test_name, c, img, want, VKI_COPY_SELF)) {
      snprintf(why, why_len, "%s Vulkan side vk_self mismatch", c->item);
      return 0;
   }
   return 1;
}

/* 读导出分配的描述块，写出布局类别与修饰符；check_modifier 为 1 时带资源的描述块修饰符须在三种可共享布局之内 */
static int
vki_img_desc_modifier(const char *test_name, const struct vki_img_case *c, HANDLE h, int check_modifier, char *why,
                      size_t why_len)
{
   unsigned char priv[VKI_SHARED_PRIV_BYTES];
   memset(priv, 0, sizeof(priv));
   if (!vki_kmt_inspect_nt_priv(test_name, h, priv)) {
      snprintf(why, why_len, "%s D12S shared description unavailable", c->item);
      return 0;
   }
   const unsigned char *desc = priv + 56;
   const uint32_t d_flags = vki_rd_u32(desc, 8);
   const uint64_t modifier = vki_rd_u64(desc, 96);
   int in_table = 0;
   for (uint32_t i = 0; i < 3; i++) in_table |= modifier == g_vki_shareable_modifiers[i];
   vki_ext_group_printf("test=%s item=%s desc_flags=0x%x has_resource=%d modifier=0x%016llx shareable=%d\n",
                        test_name, c->item, d_flags, (d_flags & 0x1u) != 0, (unsigned long long)modifier, in_table);
   if (check_modifier && ((d_flags & 0x1u) == 0 || !in_table)) {
      snprintf(why, why_len, "%s desc_flags=0x%x modifier=0x%016llx is not a shareable resource layout", c->item,
               d_flags, (unsigned long long)modifier);
      return 0;
   }
   return 1;
}

/* D3D12 按 ID3D12Resource 打开导出的图像，核 GetDesc，逐子资源拷进回读缓冲与图样比 */
static int
vki_img_d3d12_read(const char *test_name, const struct vki_img_case *c, HANDLE h, const unsigned char *want,
                   char *why, size_t why_len)
{
   ID3D12Resource *res = NULL, *rb = NULL;
   int ok = 0;
   const UINT nsub = c->mips * c->layers;
   HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, h, &IID_ID3D12Resource, (void **)&res);
   vki_ext_group_printf("test=%s item=%s d3d12_open_resource_hr=0x%08lx\n", test_name, c->item, (unsigned long)hr);
   if (FAILED(hr) || res == NULL) {
      snprintf(why, why_len, "%s OpenSharedHandle(ID3D12Resource) hr=0x%08lx", c->item, (unsigned long)hr);
      return 0;
   }
   D3D12_RESOURCE_DESC rd;
   memset(&rd, 0, sizeof(rd));
   res->lpVtbl->GetDesc(res, &rd);
   /* 全描述：运行时私有数据里的资源描述就是这里读到的，描述无效时
    * GetCopyableFootprints 回 UINT64_MAX，原因要从这一行判出（例如 Alignment） */
   vki_ext_group_printf("test=%s item=%s desc dim=%u align=%llu w=%llu h=%u array=%u mips=%u format=%u samples=%u"
                        " quality=%u layout=%u flags=0x%x\n",
                        test_name, c->item, (unsigned)rd.Dimension, (unsigned long long)rd.Alignment,
                        (unsigned long long)rd.Width, (unsigned)rd.Height, (unsigned)rd.DepthOrArraySize,
                        (unsigned)rd.MipLevels, (unsigned)rd.Format, (unsigned)rd.SampleDesc.Count,
                        (unsigned)rd.SampleDesc.Quality, (unsigned)rd.Layout, (unsigned)rd.Flags);
   const int desc_ok = rd.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && rd.Width == c->w &&
                       rd.Height == c->h && rd.DepthOrArraySize == c->layers && rd.MipLevels == c->mips &&
                       rd.Format == c->dxgi;
   vki_ext_group_printf("test=%s item=%s GetDesc %llux%u array=%u mips=%u format=%u flags=0x%x match=%d\n", test_name,
                        c->item, (unsigned long long)rd.Width, (unsigned)rd.Height, (unsigned)rd.DepthOrArraySize,
                        (unsigned)rd.MipLevels, (unsigned)rd.Format, (unsigned)rd.Flags, desc_ok);
   if (!desc_ok || nsub > 32u) {
      snprintf(why, why_len, "%s D3D12 GetDesc differs", c->item);
      goto done;
   }
   D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp[32];
   UINT rows[32];
   UINT64 row_bytes[32], total = 0;
   memset(fp, 0, sizeof(fp));
   memset(rows, 0, sizeof(rows));
   memset(row_bytes, 0, sizeof(row_bytes));
   g_vki_d12.dev->lpVtbl->GetCopyableFootprints(g_vki_d12.dev, &rd, 0, nsub, 0, fp, rows, row_bytes, &total);
   if (vki_d12_footprints_invalid(test_name, c->item, total, nsub, fp, rows, row_bytes, why, why_len)) goto done;
   hr = total != 0 ? vki_d12_create_buffer(D3D12_HEAP_TYPE_READBACK, total, &rb) : E_FAIL;
   if (FAILED(hr) || rb == NULL || !vki_d12_begin(test_name)) {
      snprintf(why, why_len, "%s readback buffer hr=0x%08lx", c->item, (unsigned long)hr);
      goto done;
   }
   D3D12_RESOURCE_BARRIER barrier;
   memset(&barrier, 0, sizeof(barrier));
   barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   barrier.Transition.pResource = res;
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
   barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
   for (UINT s = 0; s < nsub; s++) {
      const D3D12_TEXTURE_COPY_LOCATION dst = {
         .pResource = rb, .Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT, .PlacedFootprint = fp[s]};
      const D3D12_TEXTURE_COPY_LOCATION src = {
         .pResource = res, .Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX, .SubresourceIndex = s};
      g_vki_d12.list->lpVtbl->CopyTextureRegion(g_vki_d12.list, &dst, 0, 0, 0, &src, NULL);
   }
   barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
   barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COMMON;
   g_vki_d12.list->lpVtbl->ResourceBarrier(g_vki_d12.list, 1, &barrier);
   if (!vki_d12_end_wait(test_name)) {
      snprintf(why, why_len, "%s D3D12 copy/wait failed", c->item);
      goto done;
   }
   const D3D12_RANGE all = {0, (SIZE_T)total};
   void *map = NULL;
   hr = rb->lpVtbl->Map(rb, 0, &all, &map);
   if (FAILED(hr) || map == NULL) {
      snprintf(why, why_len, "%s readback Map hr=0x%08lx", c->item, (unsigned long)hr);
      goto done;
   }
   ok = 1;
   size_t off = 0;
   for (uint32_t l = 0; l < c->layers && ok; l++) {
      for (uint32_t m = 0; m < c->mips && ok; m++) {
         const UINT s = m + l * c->mips;
         uint32_t bw, bh;
         vki_img_sub_blocks(c, 0, m, &bw, &bh);
         const size_t rlen = (size_t)bw * c->plane[0].bytes;
         for (uint32_t y = 0; y < bh && ok; y++) {
            const unsigned char *got = (const unsigned char *)map + fp[s].Offset + (size_t)y * fp[s].Footprint.RowPitch;
            const size_t i = vki_img_cmp(got, want + off + (size_t)y * rlen, rlen, 0);
            if (i != rlen) {
               vki_ext_group_printf("test=%s item=%s d3d_readback=mismatch sub=%u row=%u byte=%zu got=0x%02x"
                                    " want=0x%02x\n",
                                    test_name, c->item, s, y, i, got[i], want[off + (size_t)y * rlen + i]);
               ok = 0;
            }
         }
         off += vki_img_sub_bytes(c, 0, m);
      }
   }
   rb->lpVtbl->Unmap(rb, 0, NULL);
   if (ok) vki_ext_group_printf("test=%s item=%s d3d_readback=match\n", test_name, c->item);
   else snprintf(why, why_len, "%s D3D12 readback mismatch", c->item);
done:
   if (rb != NULL) rb->lpVtbl->Release(rb);
   res->lpVtbl->Release(res);
   return ok;
}

enum { VKI_D3D11_OPEN_NT = 0, VKI_D3D11_OPEN_KMT = 1, VKI_D3D11_OPEN_NAME = 2 };

/* D3D11 打开导出的图像（NT 句柄、KMT 句柄或名字），核 GetDesc，经 staging 逐子资源与图样比 */
static int
vki_img_d3d11_read(const char *test_name, const struct vki_img_case *c, HANDLE h, int how, LPCWSTR name,
                   const unsigned char *want, char *why, size_t why_len)
{
   ID3D11Device1 *dev1 = NULL;
   ID3D11Texture2D *tex = NULL, *stg = NULL;
   int ok = 0;
   HRESULT hr;
   if (how == VKI_D3D11_OPEN_KMT) {
      hr = g_d3d->lpVtbl->OpenSharedResource(g_d3d, h, &IID_ID3D11Texture2D, (void **)&tex);
   } else {
      hr = g_d3d->lpVtbl->QueryInterface(g_d3d, &IID_ID3D11Device1, (void **)&dev1);
      if (SUCCEEDED(hr) && dev1 != NULL) {
         hr = how == VKI_D3D11_OPEN_NAME
                 ? dev1->lpVtbl->OpenSharedResourceByName(dev1, name,
                                                          DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                          &IID_ID3D11Texture2D, (void **)&tex)
                 : dev1->lpVtbl->OpenSharedResource1(dev1, h, &IID_ID3D11Texture2D, (void **)&tex);
      }
   }
   vki_ext_group_printf("test=%s item=%s d3d11_open=%s hr=0x%08lx\n", test_name, c->item,
                        how == VKI_D3D11_OPEN_KMT ? "OpenSharedResource"
                                                  : (how == VKI_D3D11_OPEN_NAME ? "OpenSharedResourceByName"
                                                                                : "OpenSharedResource1"),
                        (unsigned long)hr);
   if (FAILED(hr) || tex == NULL) {
      snprintf(why, why_len, "%s D3D11 open hr=0x%08lx", c->item, (unsigned long)hr);
      goto done;
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   tex->lpVtbl->GetDesc(tex, &td);
   const int desc_ok = td.Width == c->w && td.Height == c->h && td.MipLevels == c->mips && td.ArraySize == c->layers &&
                       td.Format == c->dxgi && td.SampleDesc.Count == 1;
   vki_ext_group_printf("test=%s item=%s GetDesc %ux%u mips=%u array=%u format=%u usage=%u misc=0x%x match=%d\n",
                        test_name, c->item, td.Width, td.Height, td.MipLevels, td.ArraySize, (unsigned)td.Format,
                        (unsigned)td.Usage, td.MiscFlags, desc_ok);
   if (!desc_ok) {
      snprintf(why, why_len, "%s D3D11 GetDesc differs", c->item);
      goto done;
   }
   td.Usage = D3D11_USAGE_STAGING;
   td.BindFlags = 0;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   td.MiscFlags = 0;
   hr = g_d3d->lpVtbl->CreateTexture2D(g_d3d, &td, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      snprintf(why, why_len, "%s staging CreateTexture2D hr=0x%08lx", c->item, (unsigned long)hr);
      goto done;
   }
   g_ctx->lpVtbl->CopyResource(g_ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   ok = 1;
   size_t off = 0;
   for (uint32_t l = 0; l < c->layers && ok; l++) {
      for (uint32_t m = 0; m < c->mips && ok; m++) {
         const UINT s = m + l * c->mips;
         uint32_t bw, bh;
         vki_img_sub_blocks(c, 0, m, &bw, &bh);
         const size_t rlen = (size_t)bw * c->plane[0].bytes;
         D3D11_MAPPED_SUBRESOURCE ms;
         memset(&ms, 0, sizeof(ms));
         hr = g_ctx->lpVtbl->Map(g_ctx, (ID3D11Resource *)stg, s, D3D11_MAP_READ, 0, &ms);
         if (FAILED(hr) || ms.pData == NULL) {
            snprintf(why, why_len, "%s staging Map sub=%u hr=0x%08lx", c->item, s, (unsigned long)hr);
            ok = 0;
            break;
         }
         for (uint32_t y = 0; y < bh && ok; y++) {
            const unsigned char *got = (const unsigned char *)ms.pData + (size_t)y * ms.RowPitch;
            const size_t i = vki_img_cmp(got, want + off + (size_t)y * rlen, rlen, 0);
            if (i != rlen) {
               vki_ext_group_printf("test=%s item=%s d3d_readback=mismatch sub=%u row=%u byte=%zu got=0x%02x"
                                    " want=0x%02x\n",
                                    test_name, c->item, s, y, i, got[i], want[off + (size_t)y * rlen + i]);
               ok = 0;
               snprintf(why, why_len, "%s D3D11 readback mismatch", c->item);
            }
         }
         g_ctx->lpVtbl->Unmap(g_ctx, (ID3D11Resource *)stg, s);
         off += vki_img_sub_bytes(c, 0, m);
      }
   }
   if (ok) vki_ext_group_printf("test=%s item=%s d3d_readback=match\n", test_name, c->item);
done:
   if (stg != NULL) stg->lpVtbl->Release(stg);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   if (dev1 != NULL) dev1->lpVtbl->Release(dev1);
   return ok;
}

/* 一格内各用例的汇总：任一失败记 FAIL（取第一条原因）；全部按规范不报告时记 SKIP；其余 PASS */
struct vki_x_tally {
   int failed;
   int skipped;
   int ran;
   char why[192];
};

static void
vki_x_tally_add(struct vki_x_tally *t, const char *test_name, const char *item, int r, const char *why)
{
   vki_ext_group_printf("test=%s item=%s result=%d%s%s\n", test_name, item, r, why[0] ? " detail=" : "", why);
   t->ran++;
   if (r == 0 && !t->failed) {
      t->failed = 1;
      snprintf(t->why, sizeof(t->why), "%s", why);
   } else if (r < 0) {
      t->skipped++;
   }
}

static void
vki_x_tally_end(const struct vki_x_tally *t, const char *test_name)
{
   if (t->failed) vki_ext_fail(test_name, t->why);
   else if (t->ran > 0 && t->skipped == t->ran) vki_ext_skip(test_name, "format_not_supported", "format_query_supported=0");
   else vki_ext_pass(test_name);
}

/* Vulkan 导出给 D3D12 的一格：每种形状导出、写入、自读，读描述块，D3D12 打开读回 */
static void
vki_x_export_to_d3d12(const char *test_name, const uint32_t *idx, uint32_t n, VkMemoryPropertyFlags want_props,
                      int check_modifier)
{
   struct vki_x_tally t;
   memset(&t, 0, sizeof(t));
   g_step = test_name;
   for (uint32_t k = 0; k < n; k++) {
      const struct vki_img_case *c = &g_vki_x_cases[idx[k]];
      struct vki_img_export e;
      char why[192] = "";
      unsigned char *want = malloc(vki_img_total_bytes(c));
      int r = 0;
      if (want == NULL) {
         snprintf(why, sizeof(why), "%s out_of_memory", c->item);
      } else {
         vki_img_fill(c, want, 200u + idx[k]);
         r = vki_img_export_create(test_name, c, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, want_props, NULL, 0,
                                   &e, why, sizeof(why));
         if (r > 0) {
            r = vki_img_write_self(test_name, c, e.img, want, why, sizeof(why)) &&
                vki_img_desc_modifier(test_name, c, e.h, check_modifier, why, sizeof(why)) &&
                vki_img_d3d12_read(test_name, c, e.h, want, why, sizeof(why));
         }
         vki_img_export_destroy(&e);
      }
      free(want);
      vki_x_tally_add(&t, test_name, c->item, r, why);
   }
   vki_x_tally_end(&t, test_name);
}

/* Vulkan 导出给 D3D11 的一格：htype 与 how 决定 NT、KMT 或按名字打开 */
static void
vki_x_export_to_d3d11(const char *test_name, const uint32_t *idx, uint32_t n, VkExternalMemoryHandleTypeFlagBits htype,
                      int how, VkMemoryPropertyFlags want_props)
{
   struct vki_x_tally t;
   memset(&t, 0, sizeof(t));
   g_step = test_name;
   if (g_d3d == NULL || g_ctx == NULL) {
      vki_ext_fail(test_name, "D3D11 shared device unavailable");
      return;
   }
   for (uint32_t k = 0; k < n; k++) {
      const struct vki_img_case *c = &g_vki_x_cases[idx[k]];
      struct vki_img_export e;
      char why[192] = "";
      wchar_t object_name[64];
      _snwprintf(object_name, sizeof(object_name) / sizeof(object_name[0]), L"Local\\vkinterop-x11-%lu-%u",
                 (unsigned long)GetCurrentProcessId(), idx[k]);
      unsigned char *want = malloc(vki_img_total_bytes(c));
      int r = 0;
      if (want == NULL) {
         snprintf(why, sizeof(why), "%s out_of_memory", c->item);
      } else {
         vki_img_fill(c, want, 300u + idx[k]);
         r = vki_img_export_create(test_name, c, htype, want_props, how == VKI_D3D11_OPEN_NAME ? object_name : NULL, 0,
                                   &e, why, sizeof(why));
         if (r > 0) {
            r = vki_img_write_self(test_name, c, e.img, want, why, sizeof(why)) &&
                vki_img_d3d11_read(test_name, c, e.h, how, object_name, want, why, sizeof(why));
         }
         vki_img_export_destroy(&e);
      }
      free(want);
      vki_x_tally_add(&t, test_name, c->item, r, why);
   }
   vki_x_tally_end(&t, test_name);
}

/* Vulkan 之间跨进程的一格：父进程导出（bInheritHandle=TRUE）、写入、自读，子进程按同一下标建图导入读回 */
static void
vki_x_vk_images(const char *test_name, const uint32_t *idx, uint32_t n)
{
   struct vki_x_tally t;
   memset(&t, 0, sizeof(t));
   g_step = test_name;
   for (uint32_t k = 0; k < n; k++) {
      const struct vki_img_case *c = &g_vki_x_cases[idx[k]];
      struct vki_img_export e;
      char why[192] = "";
      unsigned char *want = malloc(vki_img_total_bytes(c));
      int r = 0;
      if (want == NULL) {
         snprintf(why, sizeof(why), "%s out_of_memory", c->item);
      } else {
         vki_img_fill(c, want, 100u + idx[k]);
         r = vki_img_export_create(test_name, c, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, NULL, 1, &e, why,
                                   sizeof(why));
         if (r > 0) r = vki_img_write_self(test_name, c, e.img, want, why, sizeof(why));
         if (r > 0) {
            char child[32];
            HANDLE process = NULL;
            DWORD pid = 0;
            snprintf(child, sizeof(child), "vk_img_%u", idx[k]);
            /* 描述块只记录：深度与多平面按设计退回只有堆的描述块 */
            char dwhy[192] = "";
            (void)vki_img_desc_modifier(test_name, c, e.h, 0, dwhy, sizeof(dwhy));
            r = vki_vk_spawn_start(child, (unsigned long long)(uintptr_t)e.h, e.h, &process, &pid) &&
                vki_vk_spawn_reap(child, process, pid);
            vki_ext_group_printf("test=%s item=%s peer_readback=%s\n", test_name, c->item,
                                 r ? "match" : "mismatch_or_import_failed");
            if (!r) snprintf(why, sizeof(why), "%s child import/readback failed", c->item);
         }
         vki_img_export_destroy(&e);
      }
      free(want);
      vki_x_tally_add(&t, test_name, c->item, r, why);
   }
   vki_x_tally_end(&t, test_name);
}

/* 子进程：按下标建同一形状的图像，以 OPAQUE_WIN32 专用导入、读回与图样比。退出码 0 表示一致 */
static int
vki_vkchild_image(uint32_t index, unsigned long long value)
{
   const char *name = "vk_img";
   HANDLE handle = (HANDLE)(uintptr_t)value;
   int ok = 0;
   if (index >= VKI_X_COUNT) return 1;
   const struct vki_img_case *c = &g_vki_x_cases[index];
   struct vki_ext_vk_img im;
   unsigned char *want = malloc(vki_img_total_bytes(c));
   memset(&im, 0, sizeof(im));
   if (want != NULL) {
      vki_img_fill(c, want, 100u + index);
      const VkExternalMemoryImageCreateInfo emi = {
         .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
         .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      const VkImageCreateInfo ici = {
         .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
         .pNext = &emi,
         .imageType = VK_IMAGE_TYPE_2D,
         .format = c->vk,
         .extent = {c->w, c->h, 1},
         .mipLevels = c->mips,
         .arrayLayers = c->layers,
         .samples = VK_SAMPLE_COUNT_1_BIT,
         .tiling = c->tiling,
         .usage = c->usage,
         .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
         .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
      };
      im.create_r = vkCreateImage(g_vk, &ici, NULL, &im.img);
      if (im.create_r == VK_SUCCESS) {
         VkMemoryRequirements req;
         vkGetImageMemoryRequirements(g_vk, im.img, &req);
         const VkMemoryDedicatedAllocateInfo ded = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO,
            .image = im.img,
         };
         const VkImportMemoryWin32HandleInfoKHR imp = {
            .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
            .pNext = &ded,
            .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
            .handle = handle,
         };
         const VkMemoryAllocateInfo ai = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .pNext = &imp,
            .allocationSize = req.size,
            .memoryTypeIndex = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
         };
         im.alloc_r = vkAllocateMemory(g_vk, &ai, NULL, &im.mem);
         if (im.alloc_r == VK_SUCCESS) im.bind_r = vkBindImageMemory(g_vk, im.img, im.mem, 0);
         if (im.alloc_r == VK_SUCCESS && im.bind_r == VK_SUCCESS) ok = vki_img_xfer(name, c, im.img, want, VKI_COPY_READ);
      }
      vki_ext_group_printf("test=%s item=%s child_create=%s child_import=%s child_bind=%s child_result=%d\n", name,
                           c->item, vki_ext_vk_str(im.create_r), vki_ext_vk_str(im.alloc_r), vki_ext_vk_str(im.bind_r),
                           ok);
   }
   vki_ext_destroy_vk_image(&im);
   free(want);
   if (handle != NULL) CloseHandle(handle);
   return ok ? 0 : 1;
}

/* ---- D3D12 组的矩阵格子 --------------------------------------------------------------------------------------- */
static void
vki_ext_test_x_d3d12_exports(void)
{
   static const uint32_t rgba8[] = {VKI_X_RGBA8};
   static const uint32_t small_fmts[] = {VKI_X_R8, VKI_X_RG8, VKI_X_RG16F};
   static const uint32_t storage[] = {VKI_X_STORAGE};
   static const uint32_t ml[] = {VKI_X_MIPS7, VKI_X_LAYERS4};
   static const uint32_t rt[] = {VKI_X_RT};
   vki_x_export_to_d3d12("x_d3d12_rgba8", rgba8, 1, 0, 1);
   vki_x_export_to_d3d12("x_d3d12_small_formats", small_fmts, 3, 0, 1);
   vki_x_export_to_d3d12("x_d3d12_interleaved", storage, 1, 0, 1);
   vki_x_export_to_d3d12("x_d3d12_mips_layers", ml, 2, 0, 1);
   vki_x_export_to_d3d12("x_d3d12_color_attachment", rt, 1, 0, 1);
   vki_x_export_to_d3d12("x_d3d12_host_visible", rgba8, 1, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, 1);
   /* D3D12 的 OpenSharedHandle 只收 NT 句柄："NTHandle … The handle that was output by the call to
    * ID3D12Device::CreateSharedHandle" [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/
    * nf-d3d12-id3d12device-opensharedhandle.md:57-62]；KMT 句柄没有交给 D3D12 的入口 */
   vki_ext_group_printf("test=x_d3d12_kmt note=ID3D12Device::OpenSharedHandle takes an NT handle output by"
                        " CreateSharedHandle; a KMT handle has no D3D12 open entry\n");
   vki_ext_skip("x_d3d12_kmt", "d3d12_open_shared_handle_takes_nt_handles_only",
                "OpenSharedHandle_param_NTHandle");
}

/* D3D12 共享堆导入后在偏移 0 放置线性图像：Vulkan 先建图像取行距，D3D12 按这个行距把图样写进堆，Vulkan 导入
 * 堆的内存、绑定图像并读回 */
static void
vki_ext_test_x_d3d12_heap_image(void)
{
   const char *name = "x_d3d12_heap_image";
   const struct vki_img_case c =
      VKI_X_RGBA8_CASE("r8g8b8a8_linear_on_heap", 64, 64, 1, 1, VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_TILING_LINEAR);
   const size_t packed = vki_img_total_bytes(&c);
   unsigned char *want = malloc(packed);
   unsigned char *padded = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed = NULL, *upload = NULL;
   HANDLE hnt = NULL;
   VkImage img = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   int ok = 0;
   char why[192] = "out_of_memory";
   g_step = name;
   if (want == NULL) goto done;
   vki_img_fill(&c, want, 401u);
   const VkExternalMemoryImageCreateInfo emi = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT,
   };
   const VkImageCreateInfo ici = {
      .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
      .pNext = &emi,
      .imageType = VK_IMAGE_TYPE_2D,
      .format = c.vk,
      .extent = {c.w, c.h, 1},
      .mipLevels = 1,
      .arrayLayers = 1,
      .samples = VK_SAMPLE_COUNT_1_BIT,
      .tiling = VK_IMAGE_TILING_LINEAR,
      .usage = c.usage,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
      .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
   };
   VkResult r = vkCreateImage(g_vk, &ici, NULL, &img);
   if (r != VK_SUCCESS) {
      snprintf(why, sizeof(why), "vkCreateImage(D3D12_HEAP, LINEAR)=%s", vk_result_str(r));
      goto done;
   }
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(g_vk, img, &req);
   const VkImageSubresource sub = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0};
   VkSubresourceLayout lay;
   memset(&lay, 0, sizeof(lay));
   vkGetImageSubresourceLayout(g_vk, img, &sub, &lay);
   const UINT64 heap_bytes = (req.size + 65535u) / 65536u * 65536u;
   vki_ext_group_printf("test=%s image req_size=%llu offset=%llu row_pitch=%llu heap_bytes=%llu\n", name,
                        (unsigned long long)req.size, (unsigned long long)lay.offset,
                        (unsigned long long)lay.rowPitch, (unsigned long long)heap_bytes);
   padded = calloc(1, (size_t)heap_bytes);
   if (padded == NULL || lay.rowPitch < (VkDeviceSize)c.w * 4u || lay.offset + lay.rowPitch * c.h > heap_bytes) {
      snprintf(why, sizeof(why), "linear layout does not fit (row_pitch=%llu)", (unsigned long long)lay.rowPitch);
      goto done;
   }
   for (uint32_t y = 0; y < c.h; y++)
      memcpy(padded + lay.offset + y * lay.rowPitch, want + (size_t)y * c.w * 4u, (size_t)c.w * 4u);
   const D3D12_HEAP_DESC hd = {
      .SizeInBytes = heap_bytes,
      .Properties = {.Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1},
      .Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
   };
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateHeap(g_vki_d12.dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, heap_bytes);
   if (SUCCEEDED(hr))
      hr = g_vki_d12.dev->lpVtbl->CreatePlacedResource(g_vki_d12.dev, heap, 0, &rd, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                       &IID_ID3D12Resource, (void **)&placed);
   if (SUCCEEDED(hr)) hr = vki_d12_upload_bytes(padded, heap_bytes, &upload);
   if (FAILED(hr) || placed == NULL || upload == NULL || !vki_d12_begin(name)) {
      snprintf(why, sizeof(why), "D3D12 heap/placed/upload hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   g_vki_d12.list->lpVtbl->CopyBufferRegion(g_vki_d12.list, placed, 0, upload, 0, heap_bytes);
   if (!vki_d12_end_wait(name)) {
      snprintf(why, sizeof(why), "D3D12 copy/wait failed");
      goto done;
   }
   hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)heap, NULL, GENERIC_ALL, NULL,
                                                  &hnt);
   if (FAILED(hr) || hnt == NULL) {
      snprintf(why, sizeof(why), "CreateSharedHandle hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT, hnt, &hp);
   const uint32_t type = pick_memory_type(req.memoryTypeBits & hp.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   VkResult alloc_r = VK_RESULT_MAX_ENUM, bind_r = VK_RESULT_MAX_ENUM;
   if (r == VK_SUCCESS && type != UINT32_MAX) {
      const VkImportMemoryWin32HandleInfoKHR imp = {
         .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
         .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT,
         .handle = hnt,
      };
      const VkMemoryAllocateInfo ai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
         .pNext = &imp,
         .allocationSize = heap_bytes,
         .memoryTypeIndex = type,
      };
      alloc_r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
      if (alloc_r == VK_SUCCESS) bind_r = vkBindImageMemory(g_vk, img, mem, 0);
   }
   vki_ext_group_printf("test=%s props=%s handle_bits=0x%x image_bits=0x%x type=%u import=%s bind=%s\n", name,
                        vk_result_str(r), hp.memoryTypeBits, req.memoryTypeBits, type, vki_ext_vk_str(alloc_r),
                        vki_ext_vk_str(bind_r));
   if (bind_r != VK_SUCCESS) {
      snprintf(why, sizeof(why), "Vulkan D3D12_HEAP import/bind props=%s import=%s bind=%s", vk_result_str(r),
               vki_ext_vk_str(alloc_r), vki_ext_vk_str(bind_r));
      goto done;
   }
   ok = vki_img_xfer(name, &c, img, want, VKI_COPY_READ);
   if (!ok) snprintf(why, sizeof(why), "Vulkan readback of the placed image mismatch");
done:
   if (img != VK_NULL_HANDLE || mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (img != VK_NULL_HANDLE) vkDestroyImage(g_vk, img, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   if (hnt != NULL) CloseHandle(hnt);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (placed != NULL) placed->lpVtbl->Release(placed);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   free(padded);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* D3D12 提交缓冲按 D3D12_RESOURCE 导入：专用分配要求须为真（D3D12 资源句柄只能专用导入），导入后读回 */
static void
vki_ext_test_x_d3d12_committed_buffer(void)
{
   const char *name = "x_d3d12_committed_buffer";
   unsigned char *want = malloc(VKI_T2_BYTES);
   ID3D12Resource *res = NULL, *upload = NULL;
   HANDLE hnt = NULL;
   VkBuffer buf = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   int ok = 0;
   char why[192] = "out_of_memory";
   g_step = name;
   if (want == NULL) goto done;
   vki_t2_fill(want, VKI_T2_BYTES, 21);
   const D3D12_HEAP_PROPERTIES hprop = {.Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1};
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, VKI_T2_BYTES);
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateCommittedResource(g_vki_d12.dev, &hprop, D3D12_HEAP_FLAG_SHARED, &rd,
                                                               D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                                               (void **)&res);
   if (SUCCEEDED(hr)) hr = vki_d12_upload_bytes(want, VKI_T2_BYTES, &upload);
   if (FAILED(hr) || res == NULL || upload == NULL || !vki_d12_begin(name)) {
      snprintf(why, sizeof(why), "D3D12 committed buffer/upload hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   g_vki_d12.list->lpVtbl->CopyBufferRegion(g_vki_d12.list, res, 0, upload, 0, VKI_T2_BYTES);
   if (!vki_d12_end_wait(name)) {
      snprintf(why, sizeof(why), "D3D12 copy/wait failed");
      goto done;
   }
   hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)res, NULL, GENERIC_ALL, NULL,
                                                  &hnt);
   if (FAILED(hr) || hnt == NULL) {
      snprintf(why, sizeof(why), "CreateSharedHandle hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   const VkExternalMemoryBufferCreateInfo eb = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT,
   };
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext = &eb,
      .size = VKI_T2_BYTES,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, &buf);
   if (r != VK_SUCCESS || p_vkGetBufferMemoryRequirements2 == NULL) {
      snprintf(why, sizeof(why), "vkCreateBuffer(D3D12_RESOURCE)=%s get_requirements2=%p", vk_result_str(r),
               (void *)p_vkGetBufferMemoryRequirements2);
      goto done;
   }
   VkMemoryDedicatedRequirements dr = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_REQUIREMENTS};
   VkMemoryRequirements2 req2 = {.sType = VK_STRUCTURE_TYPE_MEMORY_REQUIREMENTS_2, .pNext = &dr};
   const VkBufferMemoryRequirementsInfo2 ri = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_REQUIREMENTS_INFO_2,
                                               .buffer = buf};
   p_vkGetBufferMemoryRequirements2(g_vk, &ri, &req2);
   VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT, hnt, &hp);
   const uint32_t type = pick_memory_type(req2.memoryRequirements.memoryTypeBits & hp.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   vki_ext_group_printf("test=%s requiresDedicatedAllocation=%u prefersDedicatedAllocation=%u req_size=%llu props=%s"
                        " type=%u\n",
                        name, (unsigned)dr.requiresDedicatedAllocation, (unsigned)dr.prefersDedicatedAllocation,
                        (unsigned long long)req2.memoryRequirements.size, vk_result_str(r), type);
   if (!dr.requiresDedicatedAllocation) {
      snprintf(why, sizeof(why), "requiresDedicatedAllocation=0 for a D3D12_RESOURCE buffer");
      goto done;
   }
   if (r != VK_SUCCESS || type == UINT32_MAX) {
      snprintf(why, sizeof(why), "vkGetMemoryWin32HandleProperties=%s type=%u", vk_result_str(r), type);
      goto done;
   }
   const VkMemoryDedicatedAllocateInfo ded = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .buffer = buf};
   const VkImportMemoryWin32HandleInfoKHR imp = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
      .pNext = &ded,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT,
      .handle = hnt,
   };
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &imp,
      .allocationSize = req2.memoryRequirements.size,
      .memoryTypeIndex = type,
   };
   r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
   if (r == VK_SUCCESS) r = vkBindBufferMemory(g_vk, buf, mem, 0);
   if (r != VK_SUCCESS) {
      snprintf(why, sizeof(why), "Vulkan D3D12_RESOURCE import/bind=%s", vk_result_str(r));
      goto done;
   }
   ok = vki_vk_buffer_transfer(name, buf, want, VKI_T2_BYTES, VKI_COPY_READ);
   if (!ok) snprintf(why, sizeof(why), "Vulkan readback mismatch");
done:
   if (buf != VK_NULL_HANDLE || mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (buf != VK_NULL_HANDLE) vkDestroyBuffer(g_vk, buf, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   if (hnt != NULL) CloseHandle(hnt);
   if (upload != NULL) upload->lpVtbl->Release(upload);
   if (res != NULL) res->lpVtbl->Release(res);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* 导入内存的类型位：D3D12 默认堆导入后 memoryTypeBits 不含 HOST_VISIBLE 的类型。上传堆这一半按 D3D12 的规则
 * 建不出共享堆："Shared heaps are not supported on CPU-accessible heaps: D3D12_HEAP_TYPE_UPLOAD, …"
 * [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/shared-heaps.md:29]，CreateHeap 的返回码写进明细行；
 * 运行时若建出了，则核类型位含 HOST_VISIBLE 并映射读回已知值 */
static void
vki_ext_test_x_d3d12_memory_type_bits(void)
{
   const char *name = "x_d3d12_memory_type_bits";
   ID3D12Heap *heap = NULL, *up = NULL;
   HANDLE hnt = NULL, hup = NULL;
   int ok = 0;
   char why[192] = "";
   g_step = name;
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
   uint32_t host_visible = 0;
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
      if (mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) host_visible |= 1u << i;
   const D3D12_HEAP_DESC hd = {
      .SizeInBytes = VKI_T2_BYTES,
      .Properties = {.Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1},
      .Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
   };
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateHeap(g_vki_d12.dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   if (SUCCEEDED(hr))
      hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)heap, NULL, GENERIC_ALL, NULL,
                                                     &hnt);
   if (FAILED(hr) || hnt == NULL) {
      snprintf(why, sizeof(why), "default heap CreateHeap/CreateSharedHandle hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   VkResult r = vkGetMemoryWin32HandlePropertiesKHR(g_vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT, hnt, &hp);
   vki_ext_group_printf("test=%s heap=default props=%s memoryTypeBits=0x%x host_visible_types=0x%x\n", name,
                        vk_result_str(r), hp.memoryTypeBits, host_visible);
   if (r != VK_SUCCESS || hp.memoryTypeBits == 0 || (hp.memoryTypeBits & host_visible) != 0) {
      snprintf(why, sizeof(why), "default heap memoryTypeBits=0x%x includes host-visible types 0x%x or query=%s",
               hp.memoryTypeBits, host_visible, vk_result_str(r));
      goto done;
   }
   D3D12_HEAP_DESC ud = hd;
   ud.Properties.Type = D3D12_HEAP_TYPE_UPLOAD;
   hr = g_vki_d12.dev->lpVtbl->CreateHeap(g_vki_d12.dev, &ud, &IID_ID3D12Heap, (void **)&up);
   vki_ext_group_printf("test=%s heap=upload shared_create_hr=0x%08lx note=d3d12_shared_heaps_exclude_cpu_accessible\n",
                        name, (unsigned long)hr);
   if (FAILED(hr) || up == NULL) {
      ok = 1; /* D3D12 规则不允许共享上传堆，这一半没有可导入的句柄 */
      goto done;
   }
   hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)up, NULL, GENERIC_ALL, NULL,
                                                  &hup);
   VkMemoryWin32HandlePropertiesKHR uhp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
   r = SUCCEEDED(hr) && hup != NULL
          ? vkGetMemoryWin32HandlePropertiesKHR(g_vk, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_HEAP_BIT, hup, &uhp)
          : VK_ERROR_INVALID_EXTERNAL_HANDLE;
   vki_ext_group_printf("test=%s heap=upload props=%s memoryTypeBits=0x%x\n", name, vk_result_str(r),
                        uhp.memoryTypeBits);
   ok = r == VK_SUCCESS && (uhp.memoryTypeBits & host_visible) != 0;
   if (!ok) snprintf(why, sizeof(why), "upload heap memoryTypeBits=0x%x without host-visible types", uhp.memoryTypeBits);
done:
   if (hup != NULL) CloseHandle(hup);
   if (hnt != NULL) CloseHandle(hnt);
   if (up != NULL) up->lpVtbl->Release(up);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* D3D11On12 建的共享纹理（资源级私有数据带 D3D12 用户态驱动写的描述块）以 D3D11_TEXTURE_BIT 导入读回 */
static void
vki_ext_test_x_d3d11on12(void)
{
   const char *name = "x_d3d11on12_texture";
   const struct vki_img_case c = VKI_X_RGBA8_CASE("r8g8b8a8_d3d11on12", 64, 64, 1, 1, VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                             VK_IMAGE_TILING_OPTIMAL);
   const size_t bytes = vki_img_total_bytes(&c);
   unsigned char *want = malloc(bytes);
   ID3D11Device *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11Query *q = NULL;
   HANDLE hnt = NULL;
   struct vki_ext_vk_img im;
   memset(&im, 0, sizeof(im));
   int ok = 0;
   char why[192] = "out_of_memory";
   g_step = name;
   if (want == NULL) goto done;
   vki_img_fill(&c, want, 501u);
   IUnknown *queues[1] = {(IUnknown *)g_vki_d12.queue};
   HRESULT hr = D3D11On12CreateDevice((IUnknown *)g_vki_d12.dev, 0, NULL, 0, queues, 1, 0, &dev11, &ctx11, NULL);
   if (FAILED(hr) || dev11 == NULL || ctx11 == NULL) {
      snprintf(why, sizeof(why), "D3D11On12CreateDevice hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = c.w;
   td.Height = c.h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = c.dxgi;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
   hr = dev11->lpVtbl->CreateTexture2D(dev11, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      snprintf(why, sizeof(why), "D3D11On12 CreateTexture2D(SHARED_NTHANDLE) hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   ctx11->lpVtbl->UpdateSubresource(ctx11, (ID3D11Resource *)tex, 0, NULL, want, c.w * 4u, 0);
   const D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
   hr = dev11->lpVtbl->CreateQuery(dev11, &qd, &q);
   if (SUCCEEDED(hr) && q != NULL) {
      ctx11->lpVtbl->End(ctx11, (ID3D11Asynchronous *)q);
      ctx11->lpVtbl->Flush(ctx11);
      BOOL done_q = FALSE;
      const double t0 = now_ms();
      while (now_ms() - t0 < GPU_WAIT_MS) {
         if (ctx11->lpVtbl->GetData(ctx11, (ID3D11Asynchronous *)q, &done_q, sizeof(done_q), 0) == S_OK && done_q) break;
         Sleep(1);
      }
      if (!done_q) hr = E_FAIL;
   }
   IDXGIResource1 *res1 = NULL;
   if (SUCCEEDED(hr)) hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
   if (SUCCEEDED(hr) && res1 != NULL) {
      hr = res1->lpVtbl->CreateSharedHandle(res1, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                            &hnt);
      res1->lpVtbl->Release(res1);
   }
   vki_ext_group_printf("test=%s create_hr=0x00000000 handle_hr=0x%08lx nt=%p\n", name, (unsigned long)hr, hnt);
   if (FAILED(hr) || hnt == NULL) {
      snprintf(why, sizeof(why), "wait/CreateSharedHandle hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   vki_kmt_inspect_nt(name, hnt);
   if (!vki_ext_import_vk_image(hnt, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, c.vk, c.w, c.h, 1,
                                VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &im)) {
      vki_ext_log_import_steps(name, "optimal", 1, &im);
      snprintf(why, sizeof(why), "D3D11_TEXTURE import create=%s alloc=%s bind=%s", vki_ext_vk_str(im.create_r),
               vki_ext_vk_str(im.alloc_r), vki_ext_vk_str(im.bind_r));
      goto done;
   }
   ok = vki_img_xfer(name, &c, im.img, want, VKI_COPY_READ);
   if (!ok) snprintf(why, sizeof(why), "Vulkan readback mismatch");
done:
   vki_ext_destroy_vk_image(&im);
   if (hnt != NULL) CloseHandle(hnt);
   if (q != NULL) q->lpVtbl->Release(q);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   if (ctx11 != NULL) ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL) dev11->lpVtbl->Release(dev11);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* 按名字：Vulkan 带名字导出缓冲内存，D3D12 经 OpenSharedHandleByName 取 NT 句柄再按 ID3D12Heap 打开、放置缓冲读回 */
static void
vki_ext_test_x_d3d12_by_name(void)
{
   const char *name = "x_d3d12_by_name";
   unsigned char *want = malloc(VKI_T2_BYTES);
   struct vki_vk_ext_buffer exported;
   memset(&exported, 0, sizeof(exported));
   wchar_t object_name[64];
   _snwprintf(object_name, sizeof(object_name) / sizeof(object_name[0]), L"Local\\vkinterop-x12-%lu",
              (unsigned long)GetCurrentProcessId());
   HANDLE opened_nt = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed = NULL;
   int ok = 0;
   char why[192] = "out_of_memory";
   g_step = name;
   if (want == NULL) goto done;
   vki_t2_fill(want, VKI_T2_BYTES, 23);
   if (!vki_vk_ext_buffer_create(name, VKI_T2_BYTES, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 1, NULL,
                                 object_name, 0, &exported)) {
      snprintf(why, sizeof(why), "Vulkan named export failed");
      goto done;
   }
   if (!vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_WRITE) ||
       !vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_SELF)) {
      snprintf(why, sizeof(why), "Vulkan side write or vk_self mismatch");
      goto done;
   }
   HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandleByName(g_vki_d12.dev, object_name, GENERIC_ALL, &opened_nt);
   IUnknown *any = NULL;
   if (SUCCEEDED(hr) && opened_nt != NULL)
      hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, opened_nt, &IID_IUnknown, (void **)&any);
   if (SUCCEEDED(hr) && any != NULL) hr = any->lpVtbl->QueryInterface(any, &IID_ID3D12Heap, (void **)&heap);
   if (any != NULL) any->lpVtbl->Release(any);
   vki_ext_group_printf("test=%s OpenSharedHandleByName+OpenSharedHandle(ID3D12Heap) hr=0x%08lx heap=%p\n", name,
                        (unsigned long)hr, (void *)heap);
   if (FAILED(hr) || heap == NULL) {
      snprintf(why, sizeof(why), "D3D12 open by name hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, VKI_T2_BYTES);
   hr = g_vki_d12.dev->lpVtbl->CreatePlacedResource(g_vki_d12.dev, heap, 0, &rd, D3D12_RESOURCE_STATE_COMMON, NULL,
                                                    &IID_ID3D12Resource, (void **)&placed);
   if (FAILED(hr) || placed == NULL) {
      snprintf(why, sizeof(why), "CreatePlacedResource hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   ok = vki_d12_read_and_match(placed, want, VKI_T2_BYTES, name);
   if (!ok) snprintf(why, sizeof(why), "D3D12 readback mismatch");
done:
   if (placed != NULL) placed->lpVtbl->Release(placed);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   if (opened_nt != NULL) CloseHandle(opened_nt);
   vki_vk_ext_buffer_close_handle(&exported);
   vki_vk_ext_buffer_destroy(&exported);
   free(want);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* 4 GiB 以上的非专用导出：分配 4 GiB + 64 KiB，在偏移 4 GiB 绑一个 64 KiB 缓冲写入并自读，D3D12 按 ID3D12Heap
 * 打开，核堆大小，在同一偏移放置缓冲读回。设备本地堆不够或分配报内存不足时 SKIP，写出堆大小 */
#define VKI_X_4G (4ull * 1024ull * 1024ull * 1024ull)
#define VKI_X_TAIL (64u * 1024u)

static void
vki_ext_test_x_d3d12_over_4g(void)
{
   const char *name = "x_d3d12_over_4gib";
   const VkDeviceSize total = VKI_X_4G + VKI_X_TAIL;
   unsigned char *want = malloc(VKI_X_TAIL);
   VkBuffer buf = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   HANDLE hnt = NULL;
   ID3D12Heap *heap = NULL;
   ID3D12Resource *placed = NULL;
   int ok = 0, skip = 0;
   char why[192] = "out_of_memory";
   g_step = name;
   if (want == NULL) goto done;
   vki_t2_fill(want, VKI_X_TAIL, 29);
   const VkExternalMemoryBufferCreateInfo eb = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext = &eb,
      .size = VKI_X_TAIL,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, &buf);
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   if (r == VK_SUCCESS) vkGetBufferMemoryRequirements(g_vk, buf, &req);
   const uint32_t type = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(g_pd, &mp);
   const VkDeviceSize heap_size = type != UINT32_MAX ? mp.memoryHeaps[mp.memoryTypes[type].heapIndex].size : 0;
   vki_ext_group_printf("test=%s alloc_size=%llu type=%u heap_size=%llu\n", name, (unsigned long long)total, type,
                        (unsigned long long)heap_size);
   if (r != VK_SUCCESS || type == UINT32_MAX) {
      snprintf(why, sizeof(why), "vkCreateBuffer=%s type=%u", vk_result_str(r), type);
      goto done;
   }
   if (heap_size < total) {
      skip = 1;
      snprintf(why, sizeof(why), "heap_size=%llu", (unsigned long long)heap_size);
      goto done;
   }
   const VkExportMemoryWin32HandleInfoKHR ew = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
      .dwAccess = GENERIC_ALL,
   };
   const VkExportMemoryAllocateInfo em = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,
      .pNext = &ew,
      .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &em,
      .allocationSize = total,
      .memoryTypeIndex = type,
   };
   r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
   vki_ext_group_printf("test=%s vkAllocateMemory=%s\n", name, vk_result_str(r));
   if (r == VK_ERROR_OUT_OF_DEVICE_MEMORY || r == VK_ERROR_OUT_OF_HOST_MEMORY) {
      skip = 1;
      snprintf(why, sizeof(why), "vkAllocateMemory=%s heap_size=%llu", vk_result_str(r), (unsigned long long)heap_size);
      goto done;
   }
   if (r == VK_SUCCESS) r = vkBindBufferMemory(g_vk, buf, mem, VKI_X_4G);
   if (r != VK_SUCCESS) {
      snprintf(why, sizeof(why), "vkAllocateMemory/vkBindBufferMemory(offset 4 GiB)=%s", vk_result_str(r));
      goto done;
   }
   if (!vki_vk_buffer_transfer(name, buf, want, VKI_X_TAIL, VKI_COPY_WRITE) ||
       !vki_vk_buffer_transfer(name, buf, want, VKI_X_TAIL, VKI_COPY_SELF)) {
      snprintf(why, sizeof(why), "Vulkan side write or vk_self mismatch");
      goto done;
   }
   const VkMemoryGetWin32HandleInfoKHR gi = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR,
      .memory = mem,
      .handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   r = vkGetMemoryWin32HandleKHR(g_vk, &gi, &hnt);
   if (r != VK_SUCCESS || hnt == NULL) {
      snprintf(why, sizeof(why), "vkGetMemoryWin32HandleKHR=%s", vk_result_str(r));
      goto done;
   }
   vki_kmt_inspect_nt(name, hnt);
   IUnknown *any = NULL;
   HRESULT hr = g_vki_d12.dev->lpVtbl->OpenSharedHandle(g_vki_d12.dev, hnt, &IID_IUnknown, (void **)&any);
   if (SUCCEEDED(hr) && any != NULL) hr = any->lpVtbl->QueryInterface(any, &IID_ID3D12Heap, (void **)&heap);
   if (any != NULL) any->lpVtbl->Release(any);
   D3D12_HEAP_DESC hdesc;
   memset(&hdesc, 0, sizeof(hdesc));
   if (heap != NULL) heap->lpVtbl->GetDesc(heap, &hdesc);
   vki_ext_group_printf("test=%s open_heap_hr=0x%08lx heap_size=%llu\n", name, (unsigned long)hr,
                        (unsigned long long)hdesc.SizeInBytes);
   if (FAILED(hr) || heap == NULL || hdesc.SizeInBytes < total) {
      snprintf(why, sizeof(why), "OpenSharedHandle(ID3D12Heap) hr=0x%08lx size=%llu", (unsigned long)hr,
               (unsigned long long)hdesc.SizeInBytes);
      goto done;
   }
   D3D12_RESOURCE_DESC rd;
   vki_d12_buffer_desc(&rd, VKI_X_TAIL);
   hr = g_vki_d12.dev->lpVtbl->CreatePlacedResource(g_vki_d12.dev, heap, VKI_X_4G, &rd, D3D12_RESOURCE_STATE_COMMON,
                                                    NULL, &IID_ID3D12Resource, (void **)&placed);
   if (FAILED(hr) || placed == NULL) {
      snprintf(why, sizeof(why), "CreatePlacedResource(offset 4 GiB) hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   ok = vki_d12_read_and_match(placed, want, VKI_X_TAIL, name);
   if (!ok) snprintf(why, sizeof(why), "D3D12 readback mismatch");
done:
   if (placed != NULL) placed->lpVtbl->Release(placed);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   if (hnt != NULL) CloseHandle(hnt);
   if (buf != VK_NULL_HANDLE || mem != VK_NULL_HANDLE) vkDeviceWaitIdle(g_vk);
   if (buf != VK_NULL_HANDLE) vkDestroyBuffer(g_vk, buf, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   free(want);
   if (skip) vki_ext_skip(name, "insufficient_memory", why);
   else if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* 反向用例的一次导入：建一个 VKI_X_TAIL 字节的缓冲，按 htype 导入 h（dedicated_buffer 为真时专用于该缓冲），
 * 返回 vkAllocateMemory 的结果后即释放。out_alloc_size 与 out_type_bits 非空时交回这次导入时应用填的
 * allocationSize（缓冲的 req.size；按 D3D11 纹理与 D3D12_RESOURCE 导入时实现不使用该值，改向系统查大小）
 * 与可选的内存类型位（缓冲的 memoryTypeBits；非不透明句柄另与 vkGetMemoryWin32HandlePropertiesKHR 报的位相与，
 * 规范要求 memoryTypeIndex 在其中，VUID-VkMemoryAllocateInfo-memoryTypeIndex-00645）。out_props_r 与
 * out_props_bits 非空时交回句柄属性查询的结果与查询报的原始位：没有查询时结果为 VK_RESULT_MAX_ENUM，查询失败时
 * 原始位为 0。查询失败时可选位就是缓冲的位；相与为 0 时仍按缓冲的位选内存类型，交回的可选位照实为 0。两种不透明
 * 句柄不查句柄属性（VUID-vkGetMemoryWin32HandlePropertiesKHR-handleType-00666）。 */
static VkResult
vki_x_import_try(VkExternalMemoryHandleTypeFlagBits htype, HANDLE h, int dedicated_buffer,
                 VkDeviceSize *out_alloc_size, uint32_t *out_type_bits, VkResult *out_props_r,
                 uint32_t *out_props_bits)
{
   if (out_props_r != NULL) *out_props_r = VK_RESULT_MAX_ENUM;
   if (out_props_bits != NULL) *out_props_bits = 0;
   VkBuffer buf = VK_NULL_HANDLE;
   VkDeviceMemory mem = VK_NULL_HANDLE;
   const VkExternalMemoryBufferCreateInfo eb = {
      .sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
      .handleTypes = (VkExternalMemoryHandleTypeFlags)htype,
   };
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .pNext = &eb,
      .size = VKI_X_TAIL,
      .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, &buf);
   if (r != VK_SUCCESS) return r;
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(g_vk, buf, &req);
   uint32_t type_bits = req.memoryTypeBits;
   if (htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT &&
       htype != VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT) {
      VkMemoryWin32HandlePropertiesKHR hp = {.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR};
      const VkResult pr = vkGetMemoryWin32HandlePropertiesKHR(g_vk, htype, h, &hp);
      if (pr == VK_SUCCESS) type_bits &= hp.memoryTypeBits;
      if (out_props_r != NULL) *out_props_r = pr;
      if (out_props_bits != NULL) *out_props_bits = pr == VK_SUCCESS ? hp.memoryTypeBits : 0;
   }
   if (out_alloc_size != NULL) *out_alloc_size = req.size;
   if (out_type_bits != NULL) *out_type_bits = type_bits;
   const VkMemoryDedicatedAllocateInfo ded = {.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .buffer = buf};
   const VkImportMemoryWin32HandleInfoKHR imp = {
      .sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR,
      .pNext = dedicated_buffer ? &ded : NULL,
      .handleType = htype,
      .handle = h,
   };
   const VkMemoryAllocateInfo ai = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .pNext = &imp,
      .allocationSize = req.size,
      /* 相与为 0 时仍按缓冲的位选，导入的结果照实记录（交回的位为 0 可见） */
      .memoryTypeIndex = pick_memory_type(type_bits != 0 ? type_bits : req.memoryTypeBits,
                                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT),
   };
   r = vkAllocateMemory(g_vk, &ai, NULL, &mem);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
   vkDestroyBuffer(g_vk, buf, NULL);
   return r;
}

/* 反向用例三次导入：
 *   1. 非法句柄（不是任何内核对象的值）与 3. 关闭后的句柄：都应回 VK_ERROR_INVALID_EXTERNAL_HANDLE。规范要求实现
 *      校验到导入的内存"will not cause program termination, device loss, queue stalls, or corruption of other
 *      resources"，做不到时以该码让导入失败 [参考: ext-src/vulkan-docs/chapters/memory.adoc:1470-1481]。
 *   2. 类型不符（D3D12 只许放缓冲的共享堆的 NT 句柄按 D3D12_RESOURCE 导入）：只记录读数。句柄与 handleType
 *      相符是应用的有效用法（VUID-VkImportMemoryWin32HandleInfoKHR-handleType-00661 [参考: ext-src/vulkan-docs/
 *      chapters/memory.adoc:2544-2546]），实现只须保证上面那条安全要求，无须认出类型不符。D3D12 运行时建这种
 *      堆时交给用户态驱动的是堆加一个覆盖整个堆的缓冲资源，描述块带资源描述，按资源导入得到的就是覆盖整个堆
 *      的缓冲内存，大小与来源同样要过核对，导入成功同样合规；明细行写出结果、句柄属性查询的结果与原始位、应用填的
 *      allocationSize 与内存类型位。
 * 判定：1、3 两次回 VK_ERROR_INVALID_EXTERNAL_HANDLE，三次之后 Vulkan 设备没有丢失、D3D12 设备没有被移除。 */
static void
vki_ext_test_x_d3d12_reverse(void)
{
   const char *name = "x_import_reverse";
   ID3D12Heap *heap = NULL;
   HANDLE hheap = NULL;
   struct vki_vk_ext_buffer exported;
   memset(&exported, 0, sizeof(exported));
   char why[192] = "";
   g_step = name;
   /* 1. 非法句柄：不是任何内核对象的值 */
   const VkResult r_bad =
      vki_x_import_try(VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, (HANDLE)(uintptr_t)0x7ff4, 0, NULL, NULL,
                       NULL, NULL);
   /* 2. 类型不符：D3D12 堆的 NT 句柄按 D3D12_RESOURCE 导入（只记录） */
   const D3D12_HEAP_DESC hd = {
      .SizeInBytes = VKI_X_TAIL,
      .Properties = {.Type = D3D12_HEAP_TYPE_DEFAULT, .CreationNodeMask = 1, .VisibleNodeMask = 1},
      .Flags = D3D12_HEAP_FLAG_SHARED | D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS,
   };
   VkResult r_type = VK_RESULT_MAX_ENUM;
   VkDeviceSize type_alloc_size = 0;
   uint32_t type_bits = 0;
   VkResult r_props = VK_RESULT_MAX_ENUM;
   uint32_t props_bits = 0;
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateHeap(g_vki_d12.dev, &hd, &IID_ID3D12Heap, (void **)&heap);
   if (SUCCEEDED(hr))
      hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)heap, NULL, GENERIC_ALL, NULL,
                                                     &hheap);
   if (SUCCEEDED(hr) && hheap != NULL)
      r_type = vki_x_import_try(VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D12_RESOURCE_BIT, hheap, 1, &type_alloc_size,
                                &type_bits, &r_props, &props_bits);
   /* 3. 关闭后的句柄：Vulkan 导出的 NT 句柄关闭之后再导入 */
   VkResult r_closed = VK_RESULT_MAX_ENUM;
   if (vki_vk_ext_buffer_create(name, VKI_X_TAIL, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 1, NULL, NULL, 0,
                                &exported)) {
      HANDLE closed = exported.handle;
      vki_vk_ext_buffer_close_handle(&exported);
      r_closed = vki_x_import_try(VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, closed, 0, NULL, NULL, NULL, NULL);
   }
   const int vk_lost = vkQueueWaitIdle(g_queue) == VK_ERROR_DEVICE_LOST;
   const HRESULT removed = g_vki_d12.dev->lpVtbl->GetDeviceRemovedReason(g_vki_d12.dev);
   /* type_mismatch_app_allocationSize 是应用填的 allocationSize（缓冲的 req.size），不是导入得到的大小：按
    * D3D12_RESOURCE 导入时实现忽略该值，改向系统查大小 [参考: ext-src/vulkan-docs/chapters/memory.adoc:1417-1422]。
    * type_mismatch_props 与 type_mismatch_props_bits 是句柄属性查询的结果与查询报的原始位（查询失败时原始位写
    * n/a），据此分辨 type_mismatch_memoryTypeBits 是与原始位相与后的位，还是查询失败时缓冲自身的位。 */
   char mismatch_size[24] = "n/a", mismatch_bits[16] = "n/a", mismatch_props_bits[16] = "n/a";
   if (r_type == VK_SUCCESS) {
      snprintf(mismatch_size, sizeof(mismatch_size), "%llu", (unsigned long long)type_alloc_size);
      snprintf(mismatch_bits, sizeof(mismatch_bits), "0x%x", (unsigned)type_bits);
   }
   if (r_props == VK_SUCCESS)
      snprintf(mismatch_props_bits, sizeof(mismatch_props_bits), "0x%x", (unsigned)props_bits);
   vki_ext_group_printf("test=%s invalid_handle=%s type_mismatch=%s type_mismatch_props=%s"
                        " type_mismatch_props_bits=%s type_mismatch_app_allocationSize=%s"
                        " type_mismatch_memoryTypeBits=%s closed_handle=%s expected=%s heap_hr=0x%08lx"
                        " device_lost_after=%d d3d12_removed=0x%08lx\n",
                        name, vki_ext_vk_str(r_bad), vki_ext_vk_str(r_type), vki_ext_vk_str(r_props),
                        mismatch_props_bits, mismatch_size, mismatch_bits, vki_ext_vk_str(r_closed),
                        vk_result_str(VK_ERROR_INVALID_EXTERNAL_HANDLE), (unsigned long)hr,
                        vk_lost, (unsigned long)removed);
   const int ok = r_bad == VK_ERROR_INVALID_EXTERNAL_HANDLE && r_closed == VK_ERROR_INVALID_EXTERNAL_HANDLE &&
                  !vk_lost && removed == S_OK;
   if (!ok)
      snprintf(why, sizeof(why), "invalid=%s closed=%s device_lost_after=%d removed=0x%08lx", vki_ext_vk_str(r_bad),
               vki_ext_vk_str(r_closed), vk_lost, (unsigned long)removed);
   vki_vk_ext_buffer_destroy(&exported);
   if (hheap != NULL) CloseHandle(hheap);
   if (heap != NULL) heap->lpVtbl->Release(heap);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, why);
}

/* ---- D3D11 组的矩阵格子 --------------------------------------------------------------------------------------- */
static void
vki_ext_test_x_d3d11_exports(void)
{
   static const uint32_t rgba8[] = {VKI_X_RGBA8};
   static const uint32_t ml[] = {VKI_X_MIPS7, VKI_X_LAYERS4};
   vki_x_export_to_d3d11("x_d3d11_mips_layers", ml, 2, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
                         VKI_D3D11_OPEN_NT, 0);
   vki_x_export_to_d3d11("x_d3d11_host_visible", rgba8, 1, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
                         VKI_D3D11_OPEN_NT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
   vki_x_export_to_d3d11("x_d3d11_kmt", rgba8, 1, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT,
                         VKI_D3D11_OPEN_KMT, 0);
   vki_x_export_to_d3d11("x_d3d11_by_name", rgba8, 1, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT,
                         VKI_D3D11_OPEN_NAME, 0);
}

/* 多采样渲染到单采样：带 MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED 建图标志查 D3D11 纹理句柄，查询不应报可导入
 * （D3D11 的共享纹理不带这种建法，判定入口按"不支持"回答）。设备不报该扩展时这种查询不成立，按扩展不报告跳过 */
static void
vki_ext_test_x_d3d11_msrtss(void)
{
   const char *name = "x_d3d11_msrtss";
   g_step = name;
   if (!g_ext_has_msrtss) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   const struct vki_img_case c = VKI_X_RGBA8_CASE("r8g8b8a8_msrtss", 64, 64, 1, 1,
                                             VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                             VK_IMAGE_TILING_OPTIMAL);
   VkResult qr;
   const VkExternalMemoryFeatureFlags ext =
      vki_img_query(name, &c, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT,
                    VK_IMAGE_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT, &qr);
   char query[96];
   snprintf(query, sizeof(query), "result=%s,externalMemoryFeatures=0x%x", vki_ext_vk_str(qr), (unsigned)ext);
   if ((ext & VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT) == 0) {
      vki_ext_skip(name, "msrtss_d3d11_texture_not_importable", query);
   } else {
      vki_ext_fail(name, "query reports D3D11_TEXTURE import with MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED");
   }
}

/* ---- Vulkan 组的矩阵格子 -------------------------------------------------------------------------------------- */
static void
vki_ext_test_x_vk_images(void)
{
   static const uint32_t dp[] = {VKI_X_D32, VKI_X_D24S8, VKI_X_NV12};
   static const uint32_t tiling[] = {VKI_X_VK_OPTIMAL, VKI_X_VK_INTERLEAVED, VKI_X_VK_LINEAR};
   vki_x_vk_images("x_vk_depth_planar", dp, 3);
   vki_x_vk_images("x_vk_images", tiling, 3);
}

static void
vki_ext_test_fence_kmt_fact(void)
{
   const char *name = "fence_kmt_fact";
   g_step = name;
   ID3D12Fence *temporary_fence = NULL;
   HANDLE temporary_nt = NULL;
   HANDLE hnt = g_vki_d12_fence_nt;
   if (hnt == NULL && g_vki_d12.dev != NULL) {
      HRESULT hr = g_vki_d12.dev->lpVtbl->CreateFence(g_vki_d12.dev, 0, D3D12_FENCE_FLAG_SHARED,
                                                      &IID_ID3D12Fence, (void **)&temporary_fence);
      if (SUCCEEDED(hr) && temporary_fence != NULL) {
         hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)temporary_fence,
                                                        NULL, GENERIC_ALL, NULL, &temporary_nt);
      }
      hnt = temporary_nt;
      if (FAILED(hr)) {
         vki_ext_group_printf("test=%s temporary_fence_hr=0x%08lx\n", name, (unsigned long)hr);
      }
   }
   if (hnt == NULL || !g_vki_kmt.ready || g_vki_kmt.OpenSyncObjectFromNtHandle2 == NULL) {
      vki_ext_group_printf("test=%s setup_missing nt=%p kmt_ready=%d entry=%p\n", name, hnt, g_vki_kmt.ready,
                           (void *)g_vki_kmt.OpenSyncObjectFromNtHandle2);
      vki_ext_pass(name);
      goto done;
   }
   for (int no_gpu = 1; no_gpu >= 0; no_gpu--) {
      D3DKMT_OPENSYNCOBJECTFROMNTHANDLE2 os;
      memset(&os, 0, sizeof(os));
      os.hNtHandle = hnt;
      os.hDevice = g_vki_kmt.hdevice;
      os.Flags.NoGPUAccess = (UINT)no_gpu;
      const NTSTATUS nt = g_vki_kmt.OpenSyncObjectFromNtHandle2(&os);
      vki_ext_group_printf("test=%s NoGPUAccess=%d open_nt=0x%08lx hSyncObject=0x%x\n", name, no_gpu,
                           (unsigned long)nt, (unsigned)os.hSyncObject);
      if (nt == 0 && os.hSyncObject != 0) vki_kmt_close_opened(0, 0, os.hSyncObject);
   }
   vki_ext_pass(name);

done:
   if (temporary_nt != NULL) CloseHandle(temporary_nt);
   if (temporary_fence != NULL) temporary_fence->lpVtbl->Release(temporary_fence);
}

static void
vki_ext_run_d3d12(void)
{
   g_vki_active_group = "d3d12";
   g_step = "ext_d3d12";
   LUID luid;
   if (!vki_ext_select_adapter(&luid) || !vki_d12_init()) {
      vki_ext_fail("d3d12_init", "D3D12 adapter or device creation failed");
      vki_d12_finish();
      vki_ext_cleanup();
      return;
   }
   (void)vki_kmt_init(luid);
   if (!vki_ext_vk_init(luid)) {
      vki_ext_fail("vk_init", "Vulkan device or external_memory_win32 unavailable");
      vki_kmt_finish();
      vki_d12_finish();
      vki_ext_cleanup();
      return;
   }
   vki_ext_test_d3d12_heap();
   vki_ext_test_d3d12_tex();
   vki_ext_test_d3d12_fence();
   vki_ext_test_vk_export_to_d3d12();
   vki_ext_test_vk_export_image_to_d3d12();
   vki_ext_test_x_d3d12_exports();
   vki_ext_test_x_d3d12_heap_image();
   vki_ext_test_x_d3d12_committed_buffer();
   vki_ext_test_x_d3d12_memory_type_bits();
   vki_ext_test_x_d3d11on12();
   vki_ext_test_x_d3d12_by_name();
   vki_ext_test_x_d3d12_over_4g();
   vki_ext_test_x_d3d12_reverse();
   vki_ext_test_s_d3d12_fence_xproc();
   vki_ext_test_fence_kmt_fact();
   if (g_vki_d12_fence_nt != NULL) {
      CloseHandle(g_vki_d12_fence_nt);
      g_vki_d12_fence_nt = NULL;
   }
   vki_kmt_finish();
   vki_d12_finish();
   vki_ext_cleanup();
}


/* ---- Vulkan 跨进程组 --------------------------------------------------------------------------------------- */
/* 驱动交出的 NT 句柄是否带继承位：1 带、0 不带、-1 查不到。探针只读，不改句柄标志。 */
static int
vki_handle_inherit(HANDLE h)
{
   DWORD flags = 0;
   if (h == NULL || !GetHandleInformation(h, &flags)) return -1;
   return (flags & HANDLE_FLAG_INHERIT) != 0;
}

/* 按名字交接的同步对象名：Local\vkinterop-<种类>-<父进程号>，父子两侧按同一规则拼出 */
static void
vki_sync_obj_name(wchar_t out[64], const char *kind, unsigned long long pid)
{
   _snwprintf(out, 64, L"Local\\vkinterop-%hs-%llu", kind, pid);
   out[63] = L'\0';
}

static int
vki_vk_spawn_start(const char *test_name, unsigned long long value, HANDLE inherit, HANDLE *process, DWORD *pid)
{
   *process = NULL;
   *pid = 0;
   char exe[MAX_PATH];
   char cmd[MAX_PATH + 256];
   if (GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe)) == 0) {
      vki_ext_group_printf("test=%s GetModuleFileName=0x%08lx\n", test_name, (unsigned long)GetLastError());
      return 0;
   }
   snprintf(cmd, sizeof(cmd), "\"%s\" -vkchild %s 0x%llx", exe, test_name, value);
   STARTUPINFOEXA si;
   PROCESS_INFORMATION pi;
   memset(&si, 0, sizeof(si));
   memset(&pi, 0, sizeof(pi));
   si.StartupInfo.cb = sizeof(STARTUPINFOA);
   LPPROC_THREAD_ATTRIBUTE_LIST attrs = NULL;
   DWORD flags = 0;
   if (inherit != NULL) {
      SIZE_T bytes = 0;
      InitializeProcThreadAttributeList(NULL, 1, 0, &bytes);
      attrs = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(bytes);
      if (attrs == NULL || !InitializeProcThreadAttributeList(attrs, 1, 0, &bytes) ||
          !UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &inherit, sizeof(inherit),
                                     NULL, NULL)) {
         vki_ext_group_printf("test=%s child_attribute=0x%08lx\n", test_name, (unsigned long)GetLastError());
         if (attrs != NULL) {
            DeleteProcThreadAttributeList(attrs);
            free(attrs);
         }
         return 0;
      }
      si.StartupInfo.cb = sizeof(si);
      si.lpAttributeList = attrs;
      flags = EXTENDED_STARTUPINFO_PRESENT;
   }
   const BOOL made = CreateProcessA(NULL, cmd, NULL, NULL, inherit != NULL ? TRUE : FALSE, flags, NULL, NULL,
                                    &si.StartupInfo, &pi);
   const DWORD gle = made ? ERROR_SUCCESS : GetLastError();
   if (attrs != NULL) {
      DeleteProcThreadAttributeList(attrs);
      free(attrs);
   }
   if (!made) {
      vki_ext_group_printf("test=%s CreateProcess=0x%08lx\n", test_name, (unsigned long)gle);
      return 0;
   }
   CloseHandle(pi.hThread);
   *process = pi.hProcess;
   *pid = pi.dwProcessId;
   return 1;
}

static int
vki_vk_spawn_reap(const char *test_name, HANDLE process, DWORD pid)
{
   DWORD wr = WaitForSingleObject(process, 15000);
   int timed_out = 0;
   if (wr == WAIT_TIMEOUT) {
      timed_out = 1;
      TerminateProcess(process, 4);
      WaitForSingleObject(process, 5000);
   }
   DWORD code = (DWORD)-1;
   (void)GetExitCodeProcess(process, &code);
   CloseHandle(process);
   vki_ext_group_printf("test=%s child_pid=%lu exit=0x%08lx timeout=%d\n", test_name, (unsigned long)pid,
                        (unsigned long)code, timed_out);
   return !timed_out && code == 0;
}

static int
vki_ext_test_vk_mem(const char *name, VkExternalMemoryHandleTypeFlagBits htype, uint32_t seed)
{
   g_step = name;
   if (vkGetMemoryWin32HandleKHR == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return -1;
   }
   struct vki_vk_ext_buffer exported;
   memset(&exported, 0, sizeof(exported));
   unsigned char *want = malloc(VKI_T2_BYTES);
   wchar_t object_name[64];
   memset(object_name, 0, sizeof(object_name));
   const int by_name = strcmp(name, "vk_mem_name") == 0;
   const int inheritable = strcmp(name, "vk_mem_nt") == 0;
   HANDLE process = NULL;
   DWORD pid = 0;
   int ok = 0;
   if (want == NULL) {
      vki_ext_fail(name, "out_of_memory");
      return 0;
   }
   vki_t2_fill(want, VKI_T2_BYTES, seed);
   if (by_name) {
      _snwprintf(object_name, sizeof(object_name) / sizeof(object_name[0]), L"Local\\vkinterop-%lu",
                 (unsigned long)GetCurrentProcessId());
   }
   if (!vki_vk_ext_buffer_create(name, VKI_T2_BYTES, htype, 1, NULL, by_name ? object_name : NULL,
                                 inheritable, &exported)) {
      vki_ext_fail(name, "Vulkan memory export failed");
      goto done;
   }
   if (!vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_WRITE)) {
      vki_ext_fail(name, "Vulkan pattern write failed");
      goto done;
   }
   /* 交给子进程之前先在 Vulkan 一侧读回 */
   if (!vki_vk_buffer_transfer(name, exported.buf, want, VKI_T2_BYTES, VKI_COPY_SELF)) {
      vki_ext_fail(name, "Vulkan side vk_self mismatch");
      goto done;
   }
   const unsigned long long value = by_name ? (unsigned long long)GetCurrentProcessId()
                                            : (unsigned long long)(uintptr_t)exported.handle;
   if (!vki_vk_spawn_start(name, value, inheritable ? exported.handle : NULL, &process, &pid)) {
      vki_ext_fail(name, "child process creation failed");
      goto done;
   }
   ok = vki_vk_spawn_reap(name, process, pid);
   process = NULL;
   /* 对方是子进程：它的读回结果由退出码带回 */
   vki_ext_group_printf("test=%s peer_readback=%s\n", name, ok ? "match" : "mismatch_or_import_failed");
   if (!ok) vki_ext_fail(name, "child import/readback failed");

done:
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   vki_vk_ext_buffer_close_handle(&exported);
   vki_vk_ext_buffer_destroy(&exported);
   free(want);
   if (ok) vki_ext_pass(name);
   return ok;
}

/* 时间线信号量跨进程的一次往返：父进程导出并 GPU 信号 4，子进程导入、等 4、CPU 信号 6，父进程等 6。
 * obj_name 为 NULL 时按句柄交接（inheritable 决定导出时的 bInheritHandle，子进程只靠驱动交出的可继承句柄），
 * 否则按名字导出、子进程按同一名字导入，命令行带父进程号。返回 1 成功。 */
static int
vki_vk_timeline_xproc(const char *child_name, int inheritable, LPCWSTR obj_name)
{
   VkSemaphore sem = VK_NULL_HANDLE;
   HANDLE hnt = NULL, process = NULL;
   DWORD pid = 0;
   int child_ok = 0, wait6 = 0;
   if (!vki_vk_timeline_create(child_name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, inheritable, obj_name,
                               &sem))
      goto done;
   /* 按名字交接时同样导出一次：规范把名字关联到"从该对象导出的 NT 句柄"所指的同步原语 */
   if (!vki_vk_timeline_export(child_name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, &hnt)) goto done;
   vki_ext_group_printf("test=%s handle_inherit=%d want_inherit=%d\n", child_name, vki_handle_inherit(hnt),
                        inheritable ? 1 : 0);
   /* 子进程继承只靠驱动按 bInheritHandle 交出的句柄，探针不改句柄标志 */
   if (!vki_vk_timeline_signal(child_name, sem, 4, 1)) goto done;
   const unsigned long long value =
      obj_name != NULL ? (unsigned long long)GetCurrentProcessId() : (unsigned long long)(uintptr_t)hnt;
   if (!vki_vk_spawn_start(child_name, value, inheritable ? hnt : NULL, &process, &pid)) goto done;
   child_ok = vki_vk_spawn_reap(child_name, process, pid);
   process = NULL;
   if (child_ok) wait6 = vki_vk_timeline_wait(child_name, sem, 6);

done:
   vki_ext_group_printf("test=%s child=%d parent_wait6=%d\n", child_name, child_ok, wait6);
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   if (hnt != NULL) CloseHandle(hnt);
   if (sem != VK_NULL_HANDLE) {
      vkQueueWaitIdle(g_queue);
      vkDestroySemaphore(g_vk, sem, NULL);
   }
   return child_ok && wait6;
}

static int
vki_ext_test_vk_timeline(void)
{
   const char *name = "vk_timeline";
   g_step = name;
   if (!g_ext_has_semaphore_win32 || !g_ext_has_timeline || vkCreateSemaphore == NULL ||
       vkGetSemaphoreWin32HandleKHR == NULL || vkWaitSemaphores == NULL || vkSignalSemaphore == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return -1;
   }
   const int ok = vki_vk_timeline_xproc(name, 1, NULL);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, "cross-process timeline signal/wait failed");
   return ok;
}

/* 栅栏跨进程的一次往返：父进程建可导出栅栏并提交一次带它的空提交，子进程用不带导出信息建的栅栏永久导入、
 * 等待、复位后退出，父进程读到 VK_NOT_READY（复位作用在共享的载荷上）。三种交接：
 *   NT 句柄（htype 为 OPAQUE_WIN32、obj_name 为 NULL）：inheritable 决定 bInheritHandle，子进程靠继承的句柄；
 *   按名字（OPAQUE_WIN32、obj_name 非 NULL）：子进程按同一名字导入，命令行带父进程号；
 *   KMT（OPAQUE_WIN32_KMT）：全局句柄不经继承，命令行带句柄值；KMT 不带 VkExportFenceWin32HandleInfoKHR
 *   （VUID-VkExportFenceWin32HandleInfoKHR-handleTypes-01447 只许 OPAQUE_WIN32 带它）。
 * 返回 1 成功。 */
static int
vki_vk_fence_xproc(const char *child_name, VkExternalFenceHandleTypeFlagBits htype, int inheritable,
                   LPCWSTR obj_name)
{
   const int is_kmt = htype == VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
   VkFence fence = VK_NULL_HANDLE;
   HANDLE hnt = NULL, process = NULL;
   DWORD pid = 0;
   int child_ok = 0;
   VkResult status = VK_RESULT_MAX_ENUM;
   SECURITY_ATTRIBUTES sa;
   memset(&sa, 0, sizeof(sa));
   sa.nLength = sizeof(sa);
   sa.bInheritHandle = inheritable ? TRUE : FALSE;
   VkExportFenceWin32HandleInfoKHR ew;
   memset(&ew, 0, sizeof(ew));
   ew.sType = VK_STRUCTURE_TYPE_EXPORT_FENCE_WIN32_HANDLE_INFO_KHR;
   ew.pAttributes = &sa;
   ew.dwAccess = GENERIC_ALL;
   ew.name = obj_name;
   const VkExportFenceCreateInfo ef = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO,
      .pNext = is_kmt ? NULL : &ew,
      .handleTypes = (VkExternalFenceHandleTypeFlags)htype,
   };
   const VkFenceCreateInfo fci = {
      .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
      .pNext = &ef,
   };
   VkResult r = vkCreateFence(g_vk, &fci, NULL, &fence);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkCreateFence(export htype=0x%x)=%s\n", child_name, (unsigned)htype,
                           vk_result_str(r));
      goto done;
   }
   /* 按名字交接时同样导出一次：规范把名字关联到"从该对象导出的 NT 句柄"所指的同步原语 */
   const VkFenceGetWin32HandleInfoKHR gi = {
      .sType = VK_STRUCTURE_TYPE_FENCE_GET_WIN32_HANDLE_INFO_KHR,
      .fence = fence,
      .handleType = htype,
   };
   r = vkGetFenceWin32HandleKHR(g_vk, &gi, &hnt);
   if (r != VK_SUCCESS || hnt == NULL) {
      vki_ext_group_printf("test=%s vkGetFenceWin32HandleKHR=%s htype=0x%x handle=%p\n", child_name, vk_result_str(r),
                           (unsigned)htype, hnt);
      goto done;
   }
   if (!is_kmt) {
      vki_ext_group_printf("test=%s handle_inherit=%d want_inherit=%d\n", child_name, vki_handle_inherit(hnt),
                           inheritable ? 1 : 0);
   }
   /* 子进程继承只靠驱动按 bInheritHandle 交出的句柄，探针不改句柄标志 */
   const VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO};
   r = vkQueueSubmit(g_queue, 1, &si, fence);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s vkQueueSubmit(fence)=%s\n", child_name, vk_result_str(r));
      goto done;
   }
   const unsigned long long value =
      obj_name != NULL ? (unsigned long long)GetCurrentProcessId() : (unsigned long long)(uintptr_t)hnt;
   if (!vki_vk_spawn_start(child_name, value, inheritable && !is_kmt ? hnt : NULL, &process, &pid)) goto done;
   child_ok = vki_vk_spawn_reap(child_name, process, pid);
   process = NULL;
   status = vkGetFenceStatus(g_vk, fence);

done:
   vki_ext_group_printf("test=%s child=%d parent_status=%s expected=VK_NOT_READY\n", child_name, child_ok,
                        vki_ext_vk_str(status));
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   /* KMT 句柄是全局句柄，不关 */
   if (hnt != NULL && !is_kmt) CloseHandle(hnt);
   if (fence != VK_NULL_HANDLE) {
      vkQueueWaitIdle(g_queue);
      vkDestroyFence(g_vk, fence, NULL);
   }
   return child_ok && status == VK_NOT_READY;
}

static int
vki_ext_test_vk_fence(void)
{
   const char *name = "vk_fence";
   g_step = name;
   if (!g_ext_has_fence_win32 || vkCreateFence == NULL || vkGetFenceWin32HandleKHR == NULL ||
       vkGetFenceStatus == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return -1;
   }
   const int ok = vki_vk_fence_xproc(name, VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 1, NULL);
   if (ok) vki_ext_pass(name);
   else vki_ext_fail(name, "cross-process fence wait/reset/status failed");
   return ok;
}

/* ---- 同步矩阵的格子（s_ 开头） ------------------------------------------------------------------------------ */
/* 期望值按规范与驱动的设计写：已排队的信号值记在每个同步对象上（同一对象排着更大的 GPU 信号时，主机发更小的值
 * 照样成功）；导出时 bInheritHandle 生效；带名字导出失败即建对象失败；键控互斥一次提交全成或全不成，取得超时
 * 回 VK_ERROR_UNKNOWN；释放与取得不在同一条队列时释放排在取得那次提交的命令之后；持有方退出后按"已取得"处理；
 * 二值信号量现在不报 Win32 句柄。 */

/* 父子进程之间的一小块共享内存：子进程写它那边被测对象的 NT 句柄值与进度，父进程写自己的进度。
 * 这块共享内存是探针自己的通信对象，按可继承建、经 PROC_THREAD_ATTRIBUTE_HANDLE_LIST 交给子进程；被测对象的
 * 句柄不经继承，父进程按子进程写下的值用 DuplicateHandle 从子进程取过来（CreateProcess 交回的进程句柄带
 * PROCESS_DUP_HANDLE）。 */
struct vki_ipc_blk {
   volatile LONG64 handle;
   volatile LONG child_stage;
   volatile LONG parent_stage;
};

static int
vki_ipc_create(const char *test_name, HANDLE *map_out, struct vki_ipc_blk **blk_out)
{
   SECURITY_ATTRIBUTES sa = {.nLength = sizeof(sa), .bInheritHandle = TRUE};
   *blk_out = NULL;
   *map_out = CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, sizeof(struct vki_ipc_blk), NULL);
   if (*map_out != NULL) *blk_out = (struct vki_ipc_blk *)MapViewOfFile(*map_out, FILE_MAP_ALL_ACCESS, 0, 0, 0);
   if (*blk_out == NULL) {
      vki_ext_group_printf("test=%s ipc_mapping=failed gle=%lu\n", test_name, (unsigned long)GetLastError());
      if (*map_out != NULL) CloseHandle(*map_out);
      *map_out = NULL;
      return 0;
   }
   memset((void *)*blk_out, 0, sizeof(**blk_out));
   return 1;
}

static void
vki_ipc_destroy(HANDLE map, struct vki_ipc_blk *blk)
{
   if (blk != NULL) UnmapViewOfFile((const void *)blk);
   if (map != NULL) CloseHandle(map);
}

/* 等 *field 不小于 want；peer 不为 NULL 时对方进程先退出即放弃。返回 1 等到。 */
static int
vki_ipc_wait(volatile LONG *field, LONG want, DWORD ms, HANDLE peer)
{
   const double t0 = now_ms();
   while (InterlockedCompareExchange(field, 0, 0) < want) {
      if (peer != NULL && WaitForSingleObject(peer, 0) == WAIT_OBJECT_0) return 0;
      if (now_ms() - t0 > (double)ms) return 0;
      Sleep(1);
   }
   return 1;
}

static void
vki_ipc_set(volatile LONG *field, LONG value)
{
   InterlockedExchange(field, value);
}

/* 子进程交出的句柄复制到本进程；失败返回 NULL 并写原因 */
static HANDLE
vki_ipc_take_handle(const char *test_name, HANDLE process, const struct vki_ipc_blk *blk)
{
   HANDLE h = NULL;
   const HANDLE src = (HANDLE)(uintptr_t)blk->handle;
   if (!DuplicateHandle(process, src, GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
      vki_ext_group_printf("test=%s DuplicateHandle(child=%p)=failed gle=%lu\n", test_name, src,
                           (unsigned long)GetLastError());
      return NULL;
   }
   return h;
}

/* 启动带通信块的子进程，等子进程报第 1 阶段（被测对象已建好、句柄已写下）后复制句柄。成功返回 1，
 * *process 与 *h 交给调用方。 */
static int
vki_ipc_spawn_take(const char *test_name, HANDLE map, struct vki_ipc_blk *blk, HANDLE *process, DWORD *pid,
                   HANDLE *h)
{
   *h = NULL;
   if (!vki_vk_spawn_start(test_name, (unsigned long long)(uintptr_t)map, map, process, pid)) return 0;
   if (!vki_ipc_wait(&blk->child_stage, 1, 15000, *process)) {
      vki_ext_group_printf("test=%s child_stage=%ld note=child_did_not_publish_handle\n", test_name,
                           (long)blk->child_stage);
      return 0;
   }
   *h = vki_ipc_take_handle(test_name, *process, blk);
   return *h != NULL;
}

/* 子进程结束（或超时被结束）并取退出码；process 为 NULL 时返回 0 */
static int
vki_ipc_reap(const char *test_name, HANDLE *process, DWORD pid)
{
   if (*process == NULL) return 0;
   const int ok = vki_vk_spawn_reap(test_name, *process, pid);
   *process = NULL;
   return ok;
}

/* ---- 同步矩阵：D3D 一侧持有对象的子进程 ---- */
#define VKI_S_KM_SEED_A 50u
#define VKI_S_KM_SEED_B 51u

/* D3D11 一侧写图样：AcquireSync(acq) -> 写入 -> ReleaseSync(rel)。返回 1 成功 */
static int
vki_km_d3d11_put(const char *test_name, IDXGIKeyedMutex *km, ID3D11Texture2D *tex, const unsigned char *want,
                 UINT64 acq, UINT64 rel)
{
   const HRESULT a = km->lpVtbl->AcquireSync(km, acq, 5000);
   HRESULT r = E_FAIL;
   if (a == S_OK) {
      g_ctx->lpVtbl->UpdateSubresource(g_ctx, (ID3D11Resource *)tex, 0, NULL, want, IOP_W * 4u, 0);
      g_ctx->lpVtbl->Flush(g_ctx);
      r = km->lpVtbl->ReleaseSync(km, rel);
   }
   if (a != S_OK || r != S_OK) {
      vki_ext_group_printf("test=%s d3d_acq%llu=0x%08lx d3d_rel%llu=0x%08lx\n", test_name, (unsigned long long)acq,
                           (unsigned long)a, (unsigned long long)rel, (unsigned long)r);
      return 0;
   }
   return 1;
}

/* D3D11 一侧读回：AcquireSync(acq, ms) -> 读出比对 -> ReleaseSync(rel)。*acq_hr 记取得结果。返回 1 一致 */
static int
vki_km_d3d11_get(const char *test_name, IDXGIKeyedMutex *km, ID3D11Texture2D *tex, const unsigned char *want,
                 UINT64 acq, DWORD ms, UINT64 rel, HRESULT *acq_hr)
{
   int ok = 0;
   *acq_hr = km->lpVtbl->AcquireSync(km, acq, ms);
   if (*acq_hr == S_OK) {
      unsigned char *got = vki_ext_d3d11_readback_rgba(tex, IOP_W, IOP_H, test_name);
      (void)km->lpVtbl->ReleaseSync(km, rel);
      if (got != NULL) {
         ok = pattern_match(got, want, IOP_W, IOP_H, test_name);
         free(got);
      }
   }
   return ok;
}

/* s_km_xproc 的子进程：建带键控互斥的 NT 纹理，取 0 写图样 A 放 1，交出句柄，再等键 2 读回父进程写的图样 B。 */
static int
vki_child_km_xproc(struct vki_ipc_blk *blk)
{
   const char *name = "s_km_xproc";
   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h = NULL;
   unsigned char *a = malloc((size_t)IOP_W * IOP_H * 4u);
   unsigned char *b = malloc((size_t)IOP_W * IOP_H * 4u);
   int put = 0, got = 0;
   HRESULT acq2 = E_FAIL;
   if (a != NULL && b != NULL && vki_ext_create_keyed_tex(name, 1, &tex, &km, &h)) {
      pattern_fill(a, IOP_W, IOP_H, VKI_S_KM_SEED_A);
      pattern_fill(b, IOP_W, IOP_H, VKI_S_KM_SEED_B);
      put = vki_km_d3d11_put(name, km, tex, a, 0, 1);
      if (put) {
         InterlockedExchange64(&blk->handle, (LONG64)(uintptr_t)h);
         vki_ipc_set(&blk->child_stage, 1);
         got = vki_km_d3d11_get(name, km, tex, b, 2, 15000, 0, &acq2);
      }
   }
   vki_ext_group_printf("test=%s child_put=%d child_acq2=0x%08lx child_readback=%s\n", name, put,
                        (unsigned long)acq2, got ? "match" : "mismatch_or_not_run");
   if (h != NULL) CloseHandle(h);
   if (km != NULL) km->lpVtbl->Release(km);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   free(b);
   free(a);
   return got ? EXIT_PASS : EXIT_FAIL;
}

/* s_km_holder_exit 的子进程：建带键控互斥的 NT 纹理并取得键 0，交出句柄，等父进程导入完毕后不释放、
 * 直接结束进程（不经 DLL 卸载与对象释放，模拟持有方异常退出）。退出码 0 表示走到了结束那一步。 */
static int
vki_child_km_holder_exit(struct vki_ipc_blk *blk)
{
   const char *name = "s_km_holder_exit";
   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h = NULL;
   HRESULT acq0 = E_FAIL;
   if (vki_ext_create_keyed_tex(name, 1, &tex, &km, &h)) {
      acq0 = km->lpVtbl->AcquireSync(km, 0, 5000);
      if (acq0 == S_OK) {
         InterlockedExchange64(&blk->handle, (LONG64)(uintptr_t)h);
         vki_ipc_set(&blk->child_stage, 1);
         const int imported = vki_ipc_wait(&blk->parent_stage, 1, 15000, NULL);
         vki_ext_group_printf("test=%s child_acq0=0x00000000 parent_imported=%d exit=terminate_while_holding\n",
                              name, imported);
         TerminateProcess(GetCurrentProcess(), imported ? EXIT_PASS : EXIT_FAIL);
      }
   }
   vki_ext_group_printf("test=%s child_acq0=0x%08lx\n", name, (unsigned long)acq0);
   if (h != NULL) CloseHandle(h);
   if (km != NULL) km->lpVtbl->Release(km);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   return EXIT_FAIL;
}

/* km_abandon_fact 的子进程。先按键 0 取放 VKI_KM_ABANDON_ROUNDS 轮，D3D11 运行时每轮释放时把同步对象推高一格；
 * 交出句柄后等父进程读一次当前值（第 1 阶段），再取得键 0、报第 2 阶段，等父进程确认后不释放、直接结束进程
 * （模拟持有方异常退出）。退出码 0 表示走到了结束那一步。 */
#define VKI_KM_ABANDON_ROUNDS 3

static int
vki_child_km_abandon_fact(struct vki_ipc_blk *blk)
{
   const char *name = "km_abandon_fact";
   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h = NULL;
   HRESULT acq = E_FAIL, rel = S_OK;
   int rounds = 0;
   if (vki_ext_create_keyed_tex(name, 1, &tex, &km, &h)) {
      for (; rounds < VKI_KM_ABANDON_ROUNDS; rounds++) {
         acq = km->lpVtbl->AcquireSync(km, 0, 5000);
         if (acq != S_OK) break;
         g_ctx->lpVtbl->Flush(g_ctx);
         rel = km->lpVtbl->ReleaseSync(km, 0);
         if (rel != S_OK) break;
      }
      if (rounds == VKI_KM_ABANDON_ROUNDS) {
         InterlockedExchange64(&blk->handle, (LONG64)(uintptr_t)h);
         vki_ipc_set(&blk->child_stage, 1);
         const int read = vki_ipc_wait(&blk->parent_stage, 1, 15000, NULL);
         acq = km->lpVtbl->AcquireSync(km, 0, 5000);
         if (acq == S_OK) {
            vki_ipc_set(&blk->child_stage, 2);
            const int seen = vki_ipc_wait(&blk->parent_stage, 2, 15000, NULL);
            vki_ext_group_printf("test=%s child_rounds=%d parent_read=%d child_acq0=0x00000000 parent_seen=%d"
                                 " exit=terminate_while_holding\n", name, rounds, read, seen);
            TerminateProcess(GetCurrentProcess(), seen ? EXIT_PASS : EXIT_FAIL);
         }
      }
   }
   vki_ext_group_printf("test=%s child_rounds=%d child_acq=0x%08lx child_rel=0x%08lx\n", name, rounds,
                        (unsigned long)acq, (unsigned long)rel);
   if (h != NULL) CloseHandle(h);
   if (km != NULL) km->lpVtbl->Release(km);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   return EXIT_FAIL;
}

/* s_d3d12_fence_xproc 的子进程：建共享栅栏交出句柄；CPU 信号 3，等父进程的 GPU 信号 5，再由队列信号 7 并等它完成。 */
static int
vki_child_d3d12_fence(struct vki_ipc_blk *blk)
{
   const char *name = "s_d3d12_fence_xproc";
   if (!vki_d12_init()) return EXIT_FAIL;
   ID3D12Fence *fence = NULL;
   HANDLE h = NULL;
   HRESULT hr = g_vki_d12.dev->lpVtbl->CreateFence(g_vki_d12.dev, 0, D3D12_FENCE_FLAG_SHARED, &IID_ID3D12Fence,
                                                   (void **)&fence);
   if (SUCCEEDED(hr) && fence != NULL) {
      hr = g_vki_d12.dev->lpVtbl->CreateSharedHandle(g_vki_d12.dev, (ID3D12DeviceChild *)fence, NULL, GENERIC_ALL,
                                                     NULL, &h);
   }
   HRESULT sig3 = E_FAIL, sig7 = E_FAIL;
   DWORD wait5 = WAIT_FAILED, wait7 = WAIT_FAILED;
   if (SUCCEEDED(hr) && h != NULL) {
      InterlockedExchange64(&blk->handle, (LONG64)(uintptr_t)h);
      vki_ipc_set(&blk->child_stage, 1);
      sig3 = fence->lpVtbl->Signal(fence, 3);
      if (SUCCEEDED(fence->lpVtbl->SetEventOnCompletion(fence, 5, g_vki_d12.event))) {
         wait5 = WaitForSingleObject(g_vki_d12.event, 15000);
      }
      if (wait5 == WAIT_OBJECT_0) {
         sig7 = g_vki_d12.queue->lpVtbl->Signal(g_vki_d12.queue, fence, 7);
         if (SUCCEEDED(sig7) && SUCCEEDED(fence->lpVtbl->SetEventOnCompletion(fence, 7, g_vki_d12.event))) {
            wait7 = WaitForSingleObject(g_vki_d12.event, GPU_WAIT_MS);
         }
      }
   } else {
      vki_ext_group_printf("test=%s child_create_or_share=0x%08lx\n", name, (unsigned long)hr);
   }
   vki_ext_group_printf("test=%s child_signal3=0x%08lx child_wait5=%lu child_queue_signal7=0x%08lx child_wait7=%lu\n",
                        name, (unsigned long)sig3, (unsigned long)wait5, (unsigned long)sig7, (unsigned long)wait7);
   if (h != NULL) CloseHandle(h);
   if (fence != NULL) fence->lpVtbl->Release(fence);
   vki_d12_finish();
   return SUCCEEDED(sig3) && wait5 == WAIT_OBJECT_0 && wait7 == WAIT_OBJECT_0 ? EXIT_PASS : EXIT_FAIL;
}

/* D3D 子进程的入口：value 是父进程交来的通信块映射句柄（继承得到） */
static int
vki_child_d3d(const char *name, unsigned long long value)
{
   const HANDLE map = (HANDLE)(uintptr_t)value;
   struct vki_ipc_blk *blk = (struct vki_ipc_blk *)MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 0);
   if (blk == NULL) {
      vki_ext_group_printf("test=%s child_ipc_map=failed gle=%lu\n", name, (unsigned long)GetLastError());
      return EXIT_FAIL;
   }
   int code = EXIT_FAIL;
   if (strcmp(name, "s_d3d12_fence_xproc") == 0) {
      code = vki_child_d3d12_fence(blk);
   } else {
      D3D_FEATURE_LEVEL got = 0;
      if (!vki_ext_d3d11_create_device(&g_d3d, &g_ctx, &got)) {
         vki_ext_group_printf("test=%s child_d3d11_device=failed\n", name);
      } else if (strcmp(name, "s_km_xproc") == 0) {
         code = vki_child_km_xproc(blk);
      } else if (strcmp(name, "km_abandon_fact") == 0) {
         code = vki_child_km_abandon_fact(blk);
      } else {
         code = vki_child_km_holder_exit(blk);
      }
   }
   UnmapViewOfFile((const void *)blk);
   CloseHandle(map);
   return code;
}

/* ---- 同步矩阵：键控互斥（d3d11 组） ---- */
/* 键控互斥跨进程：D3D11 子进程建纹理、取 0 写 A 放 1；父进程以子进程交出的 NT 句柄按 D3D11_TEXTURE 导入，
 * 取 1 读 A、写 B、放 2；子进程取 2 读回 B（结果由退出码带回）。 */
static void
vki_ext_test_s_km_xproc(void)
{
   const char *name = "s_km_xproc";
   g_step = name;
   if (!g_ext_has_keyed_mutex) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   unsigned char *a = malloc((size_t)IOP_W * IOP_H * 4u);
   unsigned char *b = malloc((size_t)IOP_W * IOP_H * 4u);
   HANDLE map = NULL, process = NULL, h = NULL;
   struct vki_ipc_blk *blk = NULL;
   DWORD pid = 0;
   int imported = 0, read_ok = 0, child_ok = 0;
   struct vki_km_handoff ho = {.acq_key = 1, .acq_ms = 5000, .rel_key = 2};
   ho.sub_r = ho.wait_r = VK_RESULT_MAX_ENUM;
   if (a == NULL || b == NULL || !vki_ipc_create(name, &map, &blk)) goto done;
   pattern_fill(a, IOP_W, IOP_H, VKI_S_KM_SEED_A);
   pattern_fill(b, IOP_W, IOP_H, VKI_S_KM_SEED_B);
   if (vki_ipc_spawn_take(name, map, blk, &process, &pid, &h)) {
      struct vki_ext_vk_img im;
      imported = vki_ext_import_vk_image(h, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, VK_FORMAT_B8G8R8A8_UNORM,
                                         IOP_W, IOP_H, 1, tiling,
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
      if (!imported) {
         vki_ext_log_import_steps(name, tname, 1, &im);
      } else {
         read_ok = vki_km_vk_handoff(name, tname, &im, a, b, &ho);
         vki_ext_destroy_vk_image(&im);
      }
   }
   child_ok = vki_ipc_reap(name, &process, pid);

done:
   vki_ext_group_printf("test=%s imported=%d vk_submit=%s vk_wait=%s vk_read=%d peer_readback=%s\n", name, imported,
                        vki_ext_vk_str(ho.sub_r), vki_ext_vk_str(ho.wait_r), read_ok,
                        child_ok ? "match" : "mismatch_or_failed");
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   if (h != NULL) CloseHandle(h);
   vki_ipc_destroy(map, blk);
   free(b);
   free(a);
   if (read_ok && child_ok) vki_ext_pass(name);
   else vki_ext_fail(name, !imported ? "Vulkan import of the child's texture failed"
                           : !read_ok ? "Vulkan acquire/readback of the child's data failed"
                                      : "child D3D11 readback after the Vulkan release failed");
}

/* 键控互斥两条队列：取得与命令在队列 0，释放在第二条队列上另一次不带命令的提交；D3D11 随后取得释放键读回。 */
static void
vki_ext_test_s_km_two_queues(void)
{
   const char *name = "s_km_two_queues";
   g_step = name;
   if (!g_ext_has_keyed_mutex) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   if (g_vki_queue2 == VK_NULL_HANDLE) {
      /* 设备只报一条可用队列：本格的前提由队列族查询给出，按查询不报跳过 */
      char q[128];
      snprintf(q, sizeof(q), "second_queue=none,%s", g_vki_queue2_why);
      vki_ext_skip(name, "single_queue", q);
      return;
   }
   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h = NULL;
   unsigned char *a = malloc((size_t)IOP_W * IOP_H * 4u);
   unsigned char *b = malloc((size_t)IOP_W * IOP_H * 4u);
   int put = 0, imported = 0, read_ok = 0, back_ok = 0;
   HRESULT acq2 = E_FAIL;
   struct vki_km_handoff ho = {.acq_key = 1, .acq_ms = 5000, .rel_key = 2, .rel_queue = g_vki_queue2};
   ho.sub_r = ho.rel_r = ho.wait_r = VK_RESULT_MAX_ENUM;
   if (a == NULL || b == NULL || !vki_ext_create_keyed_tex(name, 1, &tex, &km, &h)) goto done;
   pattern_fill(a, IOP_W, IOP_H, 60u);
   pattern_fill(b, IOP_W, IOP_H, 61u);
   put = vki_km_d3d11_put(name, km, tex, a, 0, 1);
   if (put) {
      struct vki_ext_vk_img im;
      imported = vki_ext_import_vk_image(h, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, VK_FORMAT_B8G8R8A8_UNORM,
                                         IOP_W, IOP_H, 1, tiling,
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
      if (!imported) {
         vki_ext_log_import_steps(name, tname, 1, &im);
      } else {
         read_ok = vki_km_vk_handoff(name, tname, &im, a, b, &ho);
         vki_ext_destroy_vk_image(&im);
      }
      if (ho.wait_r == VK_SUCCESS) {
         back_ok = vki_km_d3d11_get(name, km, tex, b, 2, 5000, 0, &acq2);
      } else if (km->lpVtbl->AcquireSync(km, 1, 500) == S_OK) {
         (void)km->lpVtbl->ReleaseSync(km, 0);
      }
   }

done:
   vki_ext_group_printf("test=%s queue2_family=%u vk_submit=%s vk_release_submit=%s vk_wait=%s vk_read=%d"
                        " d3d_acq2=0x%08lx d3d_readback=%s\n",
                        name, (unsigned)g_vki_queue2_family, vki_ext_vk_str(ho.sub_r), vki_ext_vk_str(ho.rel_r),
                        vki_ext_vk_str(ho.wait_r), read_ok, (unsigned long)acq2, back_ok ? "match" : "mismatch");
   if (h != NULL) CloseHandle(h);
   if (km != NULL) km->lpVtbl->Release(km);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   free(b);
   free(a);
   if (read_ok && back_ok) vki_ext_pass(name);
   else vki_ext_fail(name, !put ? "D3D11 AcquireSync(0)/ReleaseSync(1) failed"
                           : !read_ok ? "Vulkan acquire on queue 0 or release on the second queue failed"
                                      : "D3D11 readback after the release on the second queue failed");
}

/* 键控互斥全成或全不成：一次 vkQueueSubmit 交三项，第 1 项给时间线发 1，第 2 项在 D3D11 持有键 0 时以 100 ms
 * 取得键 0，第 3 项为空。期望提交回 VK_ERROR_UNKNOWN（取得超时没有专门的返回码）且第 1 项的信号没有发出：
 * 规范对 vkQueueSubmit 失败的要求是"state and contents of ... any semaphores referenced by pSubmits is unaffected
 * by the call or its failure" [参考: ext-src/vulkan-docs/chapters/cmdbuffers.adoc:2405-2410]，原句针对两种内存
 * 不足，本驱动对取得失败按同一要求做（先取得全部键，再提交）。之后 D3D11 能取回键 0，Vulkan 一次正常的取放成功。 */
static void
vki_ext_test_s_km_all_or_none(void)
{
   const char *name = "s_km_all_or_none";
   g_step = name;
   if (!g_ext_has_keyed_mutex) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   if (!g_ext_has_timeline || vkCreateSemaphore == NULL || vkWaitSemaphores == NULL) {
      vki_ext_skip(name, "no_timeline_semaphore", "timeline_semaphore_feature_not_reported");
      return;
   }
   if (vki_ext_device_lost_before()) {
      vki_ext_fail_device_lost_before(name);
      return;
   }
   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   ID3D11Texture2D *tex = NULL;
   IDXGIKeyedMutex *km = NULL;
   HANDLE h = NULL;
   VkSemaphore sem = VK_NULL_HANDLE;
   struct vki_ext_vk_img im;
   memset(&im, 0, sizeof(im));
   int imported = 0;
   HRESULT acq0 = E_FAIL, reacq = E_FAIL, final_acq = E_FAIL;
   VkResult sub_r = VK_RESULT_MAX_ENUM, peek_r = VK_RESULT_MAX_ENUM, sub2_r = VK_RESULT_MAX_ENUM;
   VkResult wait2_r = VK_RESULT_MAX_ENUM;
   uint64_t counter = UINT64_MAX;
   if (!vki_ext_create_keyed_tex(name, 1, &tex, &km, &h)) goto done;
   imported = vki_ext_import_vk_image(h, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, VK_FORMAT_B8G8R8A8_UNORM,
                                      IOP_W, IOP_H, 1, tiling,
                                      VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
   if (!imported) {
      vki_ext_log_import_steps(name, tname, 1, &im);
      goto done;
   }
   if (!vki_vk_timeline_create(name, 0, 0, NULL, &sem)) goto done;
   acq0 = km->lpVtbl->AcquireSync(km, 0, 5000);
   if (acq0 != S_OK) goto done;
   {
      const uint64_t one = 1;
      const VkTimelineSemaphoreSubmitInfo ti = {
         .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
         .signalSemaphoreValueCount = 1,
         .pSignalSemaphoreValues = &one,
      };
      const uint64_t key0 = 0;
      const uint32_t ms100 = 100;
      const VkWin32KeyedMutexAcquireReleaseInfoKHR km_info = {
         .sType = VK_STRUCTURE_TYPE_WIN32_KEYED_MUTEX_ACQUIRE_RELEASE_INFO_KHR,
         .acquireCount = 1,
         .pAcquireSyncs = &im.mem,
         .pAcquireKeys = &key0,
         .pAcquireTimeouts = &ms100,
      };
      const VkSubmitInfo si[3] = {
         {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &ti, .signalSemaphoreCount = 1, .pSignalSemaphores = &sem},
         {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .pNext = &km_info},
         {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO},
      };
      sub_r = vkQueueSubmit(g_queue, 3, si, VK_NULL_HANDLE);
      /* 取得超时的提交之后不拆除设备（原因见 keyed_mutex_timeout 内的注释） */
      g_ext_skip_teardown = 1;
      if (sub_r == VK_SUCCESS) (void)vkQueueWaitIdle(g_queue);
      /* 第 1 项的信号没有发出：等 1 应当超时，计数值仍为 0 */
      const VkSemaphoreWaitInfo wi = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO, .semaphoreCount = 1, .pSemaphores = &sem, .pValues = &one};
      peek_r = vkWaitSemaphores(g_vk, &wi, 200000000ull);
      if (vkGetSemaphoreCounterValue != NULL) (void)vkGetSemaphoreCounterValue(g_vk, sem, &counter);
   }
   (void)km->lpVtbl->ReleaseSync(km, 0);
   reacq = km->lpVtbl->AcquireSync(km, 0, 1000);
   if (reacq == S_OK) {
      (void)km->lpVtbl->ReleaseSync(km, 0);
      sub2_r = vki_km_submit_empty(name, tname, "after_all_or_none", im.mem, 1, 0, 1000, 1, 0, &wait2_r);
      final_acq = km->lpVtbl->AcquireSync(km, 0, 1000);
      if (final_acq == S_OK) (void)km->lpVtbl->ReleaseSync(km, 0);
   }

done:
   vki_ext_group_printf("test=%s device_lost_before=0 imported=%d d3d_acq0=0x%08lx vk_submit3=%s"
                        " expected=VK_ERROR_UNKNOWN"
                        " item1_wait=%s expected_wait=VK_TIMEOUT item1_counter=%lld d3d_reacq=0x%08lx"
                        " vk_submit_after=%s vk_wait_after=%s d3d_acq_after=0x%08lx\n",
                        name, imported, (unsigned long)acq0, vki_ext_vk_str(sub_r), vki_ext_vk_str(peek_r),
                        counter == UINT64_MAX ? -1ll : (long long)counter, (unsigned long)reacq,
                        vki_ext_vk_str(sub2_r), vki_ext_vk_str(wait2_r), (unsigned long)final_acq);
   if (sem != VK_NULL_HANDLE) {
      vkQueueWaitIdle(g_queue);
      vkDestroySemaphore(g_vk, sem, NULL);
   }
   if (imported) vki_ext_destroy_vk_image(&im);
   if (h != NULL) CloseHandle(h);
   if (km != NULL) km->lpVtbl->Release(km);
   if (tex != NULL) tex->lpVtbl->Release(tex);
   if (!imported || acq0 != S_OK) {
      vki_ext_fail(name, !imported ? "Vulkan import failed" : "D3D11 AcquireSync(0) failed");
   } else if (sub_r != VK_ERROR_UNKNOWN) {
      char d[96];
      snprintf(d, sizeof(d), "vkQueueSubmit returned %s, expected VK_ERROR_UNKNOWN", vki_ext_vk_str(sub_r));
      vki_ext_fail(name, d);
   } else if (peek_r != VK_TIMEOUT || (counter != UINT64_MAX && counter != 0)) {
      vki_ext_fail(name, "item 1 signalled its semaphore although item 2 failed to acquire");
   } else if (reacq != S_OK || sub2_r != VK_SUCCESS || wait2_r != VK_SUCCESS || final_acq != S_OK) {
      vki_ext_fail(name, "keyed mutex not usable after the failed submit (acquire left held)");
   } else {
      vki_ext_pass(name);
   }
}

/* 持有方退出：D3D11 子进程取得键 0 后不释放即结束进程；父进程此前已导入纹理，之后以取 0 放 0 提交两次
 * （after_holder_exit、second_acquire）。期望与 D3D11 运行时在同一情形下一致：两次提交都回 VK_ERROR_UNKNOWN，
 * 设备不丢失。依据：遗弃之后内核每一次取得都回 STATUS_ABANDONED、交回的 FenceValue 恒为 0，另一个句柄也能同时
 * 取得；D3D11 运行时此时 AcquireSync 回 WAIT_ABANDONED，不等待、不发信号、不释放（ReleaseSync 回
 * DXGI_ERROR_INVALID_CALL），DXGI 文档要求应用重建共享资源与键控互斥
 * [参考: ext-src/ms-keyed-mutex-docs/nf-dxgi-idxgikeyedmutex-acquiresync.md:84-85]。两次提交之后用本进程的
 * D3D11 设备按同一 NT 句柄打开纹理，对键 0 AcquireSync 与 ReleaseSync 各一次，只记录 hr（d3d11_acq_hr、
 * d3d11_rel_hr），作对照。 */
static void
vki_ext_test_s_km_holder_exit(void)
{
   const char *name = "s_km_holder_exit";
   g_step = name;
   if (!g_ext_has_keyed_mutex) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   if (vki_ext_device_lost_before()) {
      vki_ext_fail_device_lost_before(name);
      return;
   }
   const VkImageTiling tiling = g_force_tiling == TIL_LINEAR ? VK_IMAGE_TILING_LINEAR : VK_IMAGE_TILING_OPTIMAL;
   const char *tname = tiling == VK_IMAGE_TILING_LINEAR ? "linear" : "optimal";
   HANDLE map = NULL, process = NULL, h = NULL;
   struct vki_ipc_blk *blk = NULL;
   DWORD pid = 0;
   struct vki_ext_vk_img im;
   memset(&im, 0, sizeof(im));
   int imported = 0, child_ok = 0;
   VkResult sub_r = VK_RESULT_MAX_ENUM, wait_r = VK_RESULT_MAX_ENUM;
   VkResult sub2_r = VK_RESULT_MAX_ENUM, wait2_r = VK_RESULT_MAX_ENUM;
   double elapsed = 0;
   int lost_after = -1, d3d_acq_ran = 0, d3d_rel_ran = 0;
   HRESULT d3d_acq_hr = E_FAIL, d3d_rel_hr = E_FAIL;
   if (!vki_ipc_create(name, &map, &blk)) goto done;
   if (vki_ipc_spawn_take(name, map, blk, &process, &pid, &h)) {
      imported = vki_ext_import_vk_image(h, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, VK_FORMAT_B8G8R8A8_UNORM,
                                         IOP_W, IOP_H, 1, tiling,
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, &im);
      if (!imported) vki_ext_log_import_steps(name, tname, 1, &im);
   }
   /* 导入与否都让子进程结束，避免它一直持有 */
   if (blk != NULL) vki_ipc_set(&blk->parent_stage, 1);
   child_ok = vki_ipc_reap(name, &process, pid);
   if (imported && child_ok) {
      const double t0 = now_ms();
      sub_r = vki_km_submit_empty(name, tname, "after_holder_exit", im.mem, 1, 0, 2000, 1, 0, &wait_r);
      elapsed = now_ms() - t0;
      /* 遗弃之后每一次取得都回遗弃状态，第二次照样提交，核对每一次都拒绝 */
      sub2_r = vki_km_submit_empty(name, tname, "second_acquire", im.mem, 1, 0, 2000, 1, 0, &wait2_r);
      if (sub_r != VK_SUCCESS || sub2_r != VK_SUCCESS)
         g_ext_skip_teardown = 1; /* 取得失败的提交之后不拆除设备，原因同 keyed_mutex_timeout */
      lost_after = vki_ext_device_lost_before();

      /* D3D11 运行时在同一情形下的返回值（对照）：本进程的设备按同一 NT 句柄打开纹理 */
      ID3D11Device1 *dev1 = NULL;
      ID3D11Texture2D *dtex = NULL;
      IDXGIKeyedMutex *dkm = NULL;
      if (g_d3d != NULL &&
          SUCCEEDED(g_d3d->lpVtbl->QueryInterface(g_d3d, &IID_ID3D11Device1, (void **)&dev1)) && dev1 != NULL &&
          SUCCEEDED(dev1->lpVtbl->OpenSharedResource1(dev1, h, &IID_ID3D11Texture2D, (void **)&dtex)) &&
          dtex != NULL &&
          SUCCEEDED(dtex->lpVtbl->QueryInterface(dtex, &IID_IDXGIKeyedMutex, (void **)&dkm)) && dkm != NULL) {
         d3d_acq_hr = dkm->lpVtbl->AcquireSync(dkm, 0, 2000);
         d3d_acq_ran = 1;
         d3d_rel_hr = dkm->lpVtbl->ReleaseSync(dkm, 0);
         d3d_rel_ran = 1;
      }
      if (dkm != NULL) dkm->lpVtbl->Release(dkm);
      if (dtex != NULL) dtex->lpVtbl->Release(dtex);
      if (dev1 != NULL) dev1->lpVtbl->Release(dev1);
   }

done:;
   char s1[16], s2[16];
   vki_ext_group_printf("test=%s device_lost_before=0 imported=%d child_exited_holding=%d vk_submit=%s"
                        " expected=VK_ERROR_UNKNOWN vk_wait=%s"
                        " elapsed_ms=%.0f vk_submit_again=%s vk_wait_again=%s device_lost_after=%d"
                        " d3d11_acq_hr=%s d3d11_rel_hr=%s\n",
                        name, imported, child_ok, vki_ext_vk_str(sub_r), vki_ext_vk_str(wait_r), elapsed,
                        vki_ext_vk_str(sub2_r), vki_ext_vk_str(wait2_r), lost_after,
                        vki_ext_hr_str(d3d_acq_ran, d3d_acq_hr, s1), vki_ext_hr_str(d3d_rel_ran, d3d_rel_hr, s2));
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   if (imported) vki_ext_destroy_vk_image(&im);
   if (h != NULL) CloseHandle(h);
   vki_ipc_destroy(map, blk);
   if (!imported || !child_ok) {
      vki_ext_fail(name, !imported ? "Vulkan import of the child's texture failed"
                                   : "child did not exit while holding key 0");
   } else if (sub_r != VK_ERROR_UNKNOWN) {
      char d[112];
      snprintf(d, sizeof(d), "acquire after the holder exited returned %s, expected VK_ERROR_UNKNOWN",
               vki_ext_vk_str(sub_r));
      vki_ext_fail(name, d);
   } else if (sub2_r != VK_ERROR_UNKNOWN) {
      char d[112];
      snprintf(d, sizeof(d), "second acquire after the abandoned key returned %s, expected VK_ERROR_UNKNOWN",
               vki_ext_vk_str(sub2_r));
      vki_ext_fail(name, d);
   } else if (lost_after != 0) {
      vki_ext_fail(name, "device lost after the rejected submits");
   } else {
      vki_ext_pass(name);
   }
}

/* 内核取得调用是否已让本句柄持有：0，或遗弃一段 0x80～0xBF（等待已完成、互斥曾被遗弃的成功状态）
 * [SDK: shared/ntstatus.h]。探针据此决定之后要不要释放，避免一直持有、挡住后面的读数。
 * Vulkan 驱动对遗弃一段按没有取得处理、不释放；探针直接调内核，记录的是系统自身的行为，不照驱动的规则。 */
static int
vki_kmt_acquired(NTSTATUS nt)
{
   return nt == 0 || (nt >= 0x80 && nt <= 0xBF);
}

/* 按键 0 取得一次（2000 ms），记下返回状态与交回的 FenceValue */
static void
vki_kmt_acquire0(D3DKMT_HANDLE hkm, NTSTATUS *nt, UINT64 *fence, int *ran)
{
   LARGE_INTEGER to;
   to.QuadPart = -20000000LL; /* 2000 ms 相对超时（100 ns 单位） */
   D3DKMT_ACQUIREKEYEDMUTEX2 acq;
   memset(&acq, 0, sizeof(acq));
   acq.hKeyedMutex = hkm;
   acq.Key = 0;
   acq.pTimeout = &to;
   *nt = g_vki_kmt.AcquireKeyedMutex2(&acq);
   *fence = acq.FenceValue;
   *ran = 1;
}

/* 按键 0 与 value 释放一次 */
static NTSTATUS
vki_kmt_release0(D3DKMT_HANDLE hkm, UINT64 value)
{
   D3DKMT_RELEASEKEYEDMUTEX2 rel;
   memset(&rel, 0, sizeof(rel));
   rel.hKeyedMutex = hkm;
   rel.Key = 0;
   rel.FenceValue = value;
   return g_vki_kmt.ReleaseKeyedMutex2(&rel);
}

/* km_abandon_fact：持有方遗弃之前同步对象已被推到 2 以上时，遗弃之后的取得交回的 FenceValue 是多少，以及
 * 按"交回值加一"信号与释放（与驱动的做法相同）时系统回什么。只记录读数，不判定。
 * 次序：D3D11 子进程按键 0 取放 VKI_KM_ABANDON_ROUNDS 轮；父进程以 D3DKMT 按 NT 句柄打开资源，按键 0 取得一次，
 * 读出遗弃之前的值 fence_before，按原值释放（不推高，避免子进程的取得等一个没有人信号的值）；子进程取得键 0 后
 * 结束进程；父进程再按键 0 取得（abandon_acq_nt、abandon_fence），CPU 信号同步对象到交回值加一（sig_cpu_nt），
 * 按这个值释放（abandon_rel_nt）；然后再按键 0 取放一次（again_acq_nt、again_fence、again_rel_nt），看这一次
 * 是否仍回遗弃状态，这一次按原值释放。驱动的信号排在 GPU 上，这里用 CPU 信号代替，两者推的是同一个同步对象。
 * 另在遗弃之后第一个句柄取得、尚未释放时，按同一 NT 句柄再打开一次资源，用第二个句柄按键 0 取得一次
 * （abandon_second_acq_nt），取得时按交回值释放（abandon_second_rel_nt）：遗弃之后键控互斥是否仍然互斥。 */
static void
vki_ext_test_km_abandon_fact(void)
{
   const char *name = "km_abandon_fact";
   g_step = name;
   if (!g_vki_kmt.ready) {
      vki_ext_group_printf("INFO test=%s setup_missing kmt_ready=0\n", name);
      vki_ext_pass(name);
      return;
   }
   HANDLE map = NULL, process = NULL, h = NULL;
   struct vki_ipc_blk *blk = NULL;
   DWORD pid = 0;
   struct vki_kmt_opened op;
   memset(&op, 0, sizeof(op));
   op.status = -1;
   int opened = 0, child_holding = 0, child_ok = 0;
   NTSTATUS before_nt = -1, before_rel_nt = -1, ab_nt = -1, sig_nt = -1, ab_rel_nt = -1;
   NTSTATUS again_nt = -1, again_rel_nt = -1;
   UINT64 fence_before = 0, ab_fence = 0, ab_next = 0, again_fence = 0;
   int before_ran = 0, before_rel_ran = 0, ab_ran = 0, sig_ran = 0, ab_rel_ran = 0;
   int again_ran = 0, again_rel_ran = 0;
   struct vki_kmt_opened op2;
   memset(&op2, 0, sizeof(op2));
   op2.status = -1;
   NTSTATUS second_nt = -1, second_rel_nt = -1;
   UINT64 second_fence = 0;
   int second_ran = 0, second_rel_ran = 0;

   if (vki_ipc_create(name, &map, &blk) && vki_ipc_spawn_take(name, map, blk, &process, &pid, &h)) {
      vki_kmt_open_shared(name, 1, h, 0, &op);
      opened = op.status == 0 && op.hkm != 0;
      if (opened) {
         vki_kmt_acquire0(op.hkm, &before_nt, &fence_before, &before_ran);
         if (vki_kmt_acquired(before_nt)) {
            before_rel_nt = vki_kmt_release0(op.hkm, fence_before);
            before_rel_ran = 1;
         }
      }
   }
   /* 读到与否都让子进程往下走并结束，避免它一直持有 */
   if (blk != NULL) {
      vki_ipc_set(&blk->parent_stage, 1);
      if (process != NULL) child_holding = vki_ipc_wait(&blk->child_stage, 2, 15000, process);
      vki_ipc_set(&blk->parent_stage, 2);
   }
   child_ok = vki_ipc_reap(name, &process, pid);
   if (opened && child_holding && child_ok) {
      vki_kmt_acquire0(op.hkm, &ab_nt, &ab_fence, &ab_ran);
      if (vki_kmt_acquired(ab_nt)) {
         /* 第一个句柄尚未释放：第二个句柄能否同时取得 */
         vki_kmt_open_shared(name, 1, h, 0, &op2);
         if (op2.status == 0 && op2.hkm != 0) {
            vki_kmt_acquire0(op2.hkm, &second_nt, &second_fence, &second_ran);
            if (vki_kmt_acquired(second_nt)) {
               second_rel_nt = vki_kmt_release0(op2.hkm, second_fence);
               second_rel_ran = 1;
            }
         }
         ab_next = ab_fence + 1ull;
         if (op.hsync != 0) {
            D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU sig;
            memset(&sig, 0, sizeof(sig));
            sig.hDevice = g_vki_kmt.hdevice;
            sig.ObjectCount = 1;
            sig.ObjectHandleArray = &op.hsync;
            sig.FenceValueArray = &ab_next;
            sig_nt = g_vki_kmt.SignalSynchronizationObjectFromCpu(&sig);
            sig_ran = 1;
         }
         ab_rel_nt = vki_kmt_release0(op.hkm, ab_next);
         ab_rel_ran = 1;
         vki_kmt_acquire0(op.hkm, &again_nt, &again_fence, &again_ran);
         if (vki_kmt_acquired(again_nt)) {
            again_rel_nt = vki_kmt_release0(op.hkm, again_fence);
            again_rel_ran = 1;
         }
      }
   }

   char s1[16], s2[16], s3[16], s4[16], s5[16], s6[16], s7[16], s8[16], s9[16];
   vki_ext_group_printf("INFO test=%s child_rounds=%d opened=%d child_exited_holding=%d"
                        " before_acq_nt=%s fence_before=%llu before_rel_nt=%s"
                        " abandon_acq_nt=%s abandon_fence=%llu sig_cpu_nt=%s abandon_rel_fence=%llu"
                        " abandon_rel_nt=%s again_acq_nt=%s again_fence=%llu again_rel_nt=%s"
                        " abandon_second_acq_nt=%s abandon_second_rel_nt=%s\n",
                        name, VKI_KM_ABANDON_ROUNDS, opened, child_holding && child_ok,
                        vki_ext_hr_str(before_ran, before_nt, s1), (unsigned long long)fence_before,
                        vki_ext_hr_str(before_rel_ran, before_rel_nt, s2), vki_ext_hr_str(ab_ran, ab_nt, s3),
                        (unsigned long long)ab_fence, vki_ext_hr_str(sig_ran, sig_nt, s4),
                        (unsigned long long)ab_next, vki_ext_hr_str(ab_rel_ran, ab_rel_nt, s5),
                        vki_ext_hr_str(again_ran, again_nt, s6), (unsigned long long)again_fence,
                        vki_ext_hr_str(again_rel_ran, again_rel_nt, s7),
                        vki_ext_hr_str(second_ran, second_nt, s8),
                        vki_ext_hr_str(second_rel_ran, second_rel_nt, s9));
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   if (op2.status == 0) vki_kmt_close_opened(op2.hres, op2.hkm, op2.hsync);
   free(op2.rt);
   if (op.status == 0) vki_kmt_close_opened(op.hres, op.hkm, op.hsync);
   free(op.rt);
   if (h != NULL) CloseHandle(h);
   vki_ipc_destroy(map, blk);
   /* 只记录读数：本项不判定，恒记 PASS（与 km_fact 一类相同） */
   vki_ext_pass(name);
}

/* D3D11 栅栏：ID3D11Device5::CreateFence(SHARED) 导出 NT 句柄，Vulkan 以 D3D12_FENCE 导入时间线。规范写明该句柄类型
 * 也指 "ID3D11Device5::CreateFence referring to a Direct3D 11 fence"
 * [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:1626-1629]。三步：D3D11 上下文信号 3、Vulkan 等 3；
 * Vulkan CPU 信号 5、D3D11 读完成值；Vulkan 队列信号 7、D3D11 等 7。D3D11 一侧无法创建共享栅栏时按运行时的结果
 * 跳过并打印 hr。 */
static void
vki_ext_test_s_d3d11_fence(void)
{
   const char *name = "s_d3d11_fence";
   g_step = name;
   if (!g_ext_has_semaphore_win32 || !g_ext_has_timeline || vkCreateSemaphore == NULL ||
       vkImportSemaphoreWin32HandleKHR == NULL || vkWaitSemaphores == NULL || vkSignalSemaphore == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   ID3D11Device5 *dev5 = NULL;
   ID3D11DeviceContext4 *ctx4 = NULL;
   ID3D11Fence *fence = NULL;
   HANDLE h = NULL, ev = NULL;
   VkSemaphore sem = VK_NULL_HANDLE;
   HRESULT hr = g_d3d != NULL ? g_d3d->lpVtbl->QueryInterface(g_d3d, &IID_ID3D11Device5, (void **)&dev5) : E_FAIL;
   const HRESULT qi_dev5 = hr;
   HRESULT qi_ctx4 = E_FAIL, create_hr = E_FAIL, share_hr = E_FAIL;
   if (SUCCEEDED(hr)) {
      qi_ctx4 = g_ctx->lpVtbl->QueryInterface(g_ctx, &IID_ID3D11DeviceContext4, (void **)&ctx4);
      create_hr = dev5->lpVtbl->CreateFence(dev5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence, (void **)&fence);
   }
   if (SUCCEEDED(create_hr) && fence != NULL) {
      share_hr = fence->lpVtbl->CreateSharedHandle(fence, NULL, GENERIC_ALL, NULL, &h);
   }
   if (FAILED(qi_dev5) || FAILED(qi_ctx4) || FAILED(create_hr) || FAILED(share_hr) || h == NULL) {
      char q[160];
      snprintf(q, sizeof(q), "qi_device5=0x%08lx,qi_context4=0x%08lx,create_fence_hr=0x%08lx,share_hr=0x%08lx",
               (unsigned long)qi_dev5, (unsigned long)qi_ctx4, (unsigned long)create_hr, (unsigned long)share_hr);
      vki_ext_group_printf("test=%s %s\n", name, q);
      if (fence != NULL) fence->lpVtbl->Release(fence);
      if (ctx4 != NULL) ctx4->lpVtbl->Release(ctx4);
      if (dev5 != NULL) dev5->lpVtbl->Release(dev5);
      vki_ext_skip(name, "d3d11_shared_fence_unavailable", q);
      return;
   }
   int wait3 = 0, sig5 = 0, completed5 = 0, sig7 = 0, wait7 = 0;
   HRESULT d3d_sig3 = E_FAIL;
   ev = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (ev != NULL && vki_vk_timeline_create(name, 0, 0, NULL, &sem) &&
       vki_vk_timeline_import(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, h, NULL)) {
      d3d_sig3 = ctx4->lpVtbl->Signal(ctx4, fence, 3);
      g_ctx->lpVtbl->Flush(g_ctx);
      wait3 = SUCCEEDED(d3d_sig3) && vki_vk_timeline_wait(name, sem, 3);
      sig5 = wait3 && vki_vk_timeline_signal(name, sem, 5, 0);
      const double t0 = now_ms();
      while (sig5 && now_ms() - t0 <= GPU_WAIT_MS) {
         if (fence->lpVtbl->GetCompletedValue(fence) >= 5) {
            completed5 = 1;
            break;
         }
         Sleep(1);
      }
      sig7 = completed5 && vki_vk_timeline_signal(name, sem, 7, 1);
      if (sig7 && SUCCEEDED(fence->lpVtbl->SetEventOnCompletion(fence, 7, ev))) {
         wait7 = WaitForSingleObject(ev, GPU_WAIT_MS) == WAIT_OBJECT_0;
      }
   }
   vki_ext_group_printf("test=%s d3d11_signal3=0x%08lx vk_wait3=%d vk_signal5=%d d3d11_completed5=%d"
                        " vk_gpu_signal7=%d d3d11_wait7=%d\n",
                        name, (unsigned long)d3d_sig3, wait3, sig5, completed5, sig7, wait7);
   if (sem != VK_NULL_HANDLE) {
      vkQueueWaitIdle(g_queue);
      vkDestroySemaphore(g_vk, sem, NULL);
   }
   if (ev != NULL) CloseHandle(ev);
   CloseHandle(h);
   fence->lpVtbl->Release(fence);
   ctx4->lpVtbl->Release(ctx4);
   dev5->lpVtbl->Release(dev5);
   if (wait3 && completed5 && wait7) vki_ext_pass(name);
   else vki_ext_fail(name, !wait3 ? "Vulkan wait on the D3D11 fence signal failed"
                           : !completed5 ? "D3D11 did not see the Vulkan CPU signal"
                                         : "D3D11 did not see the Vulkan queue signal");
}

/* ---- 同步矩阵：D3D12 栅栏跨进程（d3d12 组） ---- */
/* D3D12 子进程建共享栅栏、交出 NT 句柄；父进程以 D3D12_FENCE 导入时间线：子进程 CPU 信号 3、父进程等 3；
 * 父进程 GPU 信号 5、子进程等 5；子进程队列信号 7、父进程等 7。 */
static void
vki_ext_test_s_d3d12_fence_xproc(void)
{
   const char *name = "s_d3d12_fence_xproc";
   g_step = name;
   if (!g_ext_has_semaphore_win32 || !g_ext_has_timeline || vkCreateSemaphore == NULL ||
       vkImportSemaphoreWin32HandleKHR == NULL || vkWaitSemaphores == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   HANDLE map = NULL, process = NULL, h = NULL;
   struct vki_ipc_blk *blk = NULL;
   DWORD pid = 0;
   VkSemaphore sem = VK_NULL_HANDLE;
   int imported = 0, wait3 = 0, sig5 = 0, wait7 = 0, child_ok = 0;
   if (!vki_ipc_create(name, &map, &blk)) goto done;
   if (vki_ipc_spawn_take(name, map, blk, &process, &pid, &h) && vki_vk_timeline_create(name, 0, 0, NULL, &sem)) {
      imported = vki_vk_timeline_import(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT, h, NULL);
      wait3 = imported && vki_vk_timeline_wait(name, sem, 3);
      sig5 = wait3 && vki_vk_timeline_signal(name, sem, 5, 1);
      wait7 = sig5 && vki_vk_timeline_wait(name, sem, 7);
   }
   child_ok = vki_ipc_reap(name, &process, pid);

done:
   vki_ext_group_printf("test=%s imported=%d vk_wait3=%d vk_gpu_signal5=%d vk_wait7=%d child=%d\n", name, imported,
                        wait3, sig5, wait7, child_ok);
   if (process != NULL) {
      TerminateProcess(process, 4);
      CloseHandle(process);
   }
   if (sem != VK_NULL_HANDLE) {
      vkQueueWaitIdle(g_queue);
      vkDestroySemaphore(g_vk, sem, NULL);
   }
   if (h != NULL) CloseHandle(h);
   vki_ipc_destroy(map, blk);
   if (wait3 && wait7 && child_ok) vki_ext_pass(name);
   else vki_ext_fail(name, !imported ? "D3D12_FENCE import of the child's fence failed"
                           : !wait3 ? "Vulkan wait on the child's CPU signal failed"
                                    : "cross-process GPU signal/wait with the D3D12 child failed");
}

/* ---- 同步矩阵：时间线与 Win32 句柄（vk 组） ---- */
#define VKI_S_BUSY_BYTES (64u * 1024u * 1024u)
#define VKI_S_BUSY_ROUNDS 16u

/* 一段只为占住 GPU 的命令：对 64 MiB 设备本地缓冲连续填写 16 遍（约 1 GiB 写入），排在信号之前，使信号在
 * 内核里排着而尚未执行的窗口足够主机读值并发信号。录进 g_cmd，返回 1 成功；缓冲交调用方在队列空闲后销毁。 */
static int
vki_s_busy_record(const char *test_name, VkBuffer *buf, VkDeviceMemory *mem)
{
   *buf = VK_NULL_HANDLE;
   *mem = VK_NULL_HANDLE;
   if (vkCmdFillBuffer == NULL) {
      vki_ext_group_printf("test=%s vkCmdFillBuffer=missing\n", test_name);
      return 0;
   }
   const VkBufferCreateInfo bci = {
      .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = VKI_S_BUSY_BYTES,
      .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT,
      .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
   };
   VkResult r = vkCreateBuffer(g_vk, &bci, NULL, buf);
   VkMemoryRequirements req;
   memset(&req, 0, sizeof(req));
   uint32_t idx = UINT32_MAX;
   if (r == VK_SUCCESS) {
      vkGetBufferMemoryRequirements(g_vk, *buf, &req);
      idx = pick_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      if (idx == UINT32_MAX) r = VK_ERROR_FEATURE_NOT_PRESENT;
   }
   if (r == VK_SUCCESS) {
      const VkMemoryAllocateInfo ai = {
         .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = idx};
      r = vkAllocateMemory(g_vk, &ai, NULL, mem);
   }
   if (r == VK_SUCCESS) r = vkBindBufferMemory(g_vk, *buf, *mem, 0);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s busy_buffer=%s bytes=%u type=%u\n", test_name, vk_result_str(r),
                           VKI_S_BUSY_BYTES, idx);
      if (*mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, *mem, NULL);
      if (*buf != VK_NULL_HANDLE) vkDestroyBuffer(g_vk, *buf, NULL);
      *buf = VK_NULL_HANDLE;
      *mem = VK_NULL_HANDLE;
      return 0;
   }
   if (!vki_ext_cmd_begin(test_name, "buffer", "busy", NULL, NULL)) return 0;
   const VkMemoryBarrier ww = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
      .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
   };
   for (uint32_t i = 0; i < VKI_S_BUSY_ROUNDS; i++) {
      if (i > 0) {
         vkCmdPipelineBarrier(g_cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &ww, 0,
                              NULL, 0, NULL);
      }
      vkCmdFillBuffer(g_cmd, *buf, 0, VK_WHOLE_SIZE, 0x5a5a0000u + i);
   }
   r = vkEndCommandBuffer(g_cmd);
   if (r != VK_SUCCESS) {
      vki_ext_group_printf("test=%s busy step=vkEndCommandBuffer result=%s\n", test_name, vk_result_str(r));
      return 0;
   }
   return 1;
}

static void
vki_s_busy_destroy(VkBuffer buf, VkDeviceMemory mem)
{
   vkQueueWaitIdle(g_queue);
   if (buf != VK_NULL_HANDLE) vkDestroyBuffer(g_vk, buf, NULL);
   if (mem != VK_NULL_HANDLE) vkFreeMemory(g_vk, mem, NULL);
}

/* 提交 g_cmd（busy 段），可带一个时间线信号 */
static VkResult
vki_s_busy_submit(VkSemaphore sem, uint64_t value)
{
   const VkTimelineSemaphoreSubmitInfo ti = {
      .sType = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
      .signalSemaphoreValueCount = sem != VK_NULL_HANDLE ? 1u : 0u,
      .pSignalSemaphoreValues = &value,
   };
   const VkSubmitInfo si = {
      .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .pNext = &ti,
      .commandBufferCount = 1,
      .pCommandBuffers = &g_cmd,
      .signalSemaphoreCount = sem != VK_NULL_HANDLE ? 1u : 0u,
      .pSignalSemaphores = &sem,
   };
   return vkQueueSubmit(g_queue, 1, &si, VK_NULL_HANDLE);
}

static uint64_t
vki_s_counter(VkSemaphore sem)
{
   uint64_t v = UINT64_MAX;
   if (vkGetSemaphoreCounterValue == NULL || vkGetSemaphoreCounterValue(g_vk, sem, &v) != VK_SUCCESS) return UINT64_MAX;
   return v;
}

static int
vki_s_timeline_ready(const char *test_name)
{
   if (!g_ext_has_semaphore_win32 || !g_ext_has_timeline || vkCreateSemaphore == NULL ||
       vkGetSemaphoreWin32HandleKHR == NULL || vkWaitSemaphores == NULL || vkSignalSemaphore == NULL ||
       vkGetSemaphoreCounterValue == NULL) {
      vki_ext_skip(test_name, "no_extension", "device_extension_not_reported");
      return 0;
   }
   return 1;
}

#define VKI_S_TIMELINES 40u

/* 本进程 40 个可导出的时间线，同时各自排着更大的 GPU 信号时由主机发更小的值。驱动把已排队的信号值记在每个
 * 对象上，不受对象个数限制；系统按已排队值核对信号，主机发的值小于排队值时要带 AllowFenceRewind，否则回
 * 0xC000000D（见模块文档 platform.md）。第一段：busy 段之后逐个排"GPU 信号 4"，每排一个即主机发 2（规范要求
 * 主机值大于当前值、小于任何待执行的信号值，VUID-VkSemaphoreSignalInfo-value-03258、-03259）；等全部到 4。
 * 第二段：逐个主机发 5 再 GPU 信号 6；等全部到 6，计数值为 6。 */
static void
vki_ext_test_s_timeline_40(void)
{
   const char *name = "s_timeline_40";
   g_step = name;
   if (!vki_s_timeline_ready(name)) return;
   VkSemaphore sem[VKI_S_TIMELINES];
   memset(sem, 0, sizeof(sem));
   VkBuffer busy = VK_NULL_HANDLE;
   VkDeviceMemory busy_mem = VK_NULL_HANDLE;
   uint32_t created = 0, host_pending = 0, late = 0, bad = UINT32_MAX;
   const char *bad_step = "";
   for (; created < VKI_S_TIMELINES; created++) {
      if (!vki_vk_timeline_create(name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, NULL, &sem[created])) {
         bad = created;
         bad_step = "create";
         goto done;
      }
   }
   if (!vki_s_busy_record(name, &busy, &busy_mem) || vki_s_busy_submit(VK_NULL_HANDLE, 0) != VK_SUCCESS) {
      bad_step = "busy_submit";
      goto done;
   }
   for (uint32_t i = 0; i < VKI_S_TIMELINES; i++) {
      if (!vki_vk_timeline_signal(name, sem[i], 4, 1)) {
         bad = i;
         bad_step = "gpu_signal4";
         goto done;
      }
      if (vki_s_counter(sem[i]) != 0) {
         late++; /* busy 段已执行完，GPU 信号 4 已到，主机不能再发 2 */
         continue;
      }
      if (!vki_vk_timeline_signal(name, sem[i], 2, 0)) {
         bad = i;
         bad_step = "host_signal2_below_queued4";
         goto done;
      }
      host_pending++;
   }
   for (uint32_t i = 0; i < VKI_S_TIMELINES; i++) {
      if (!vki_vk_timeline_wait(name, sem[i], 4)) {
         bad = i;
         bad_step = "wait4";
         goto done;
      }
   }
   for (uint32_t i = 0; i < VKI_S_TIMELINES; i++) {
      if (!vki_vk_timeline_signal(name, sem[i], 5, 0) || !vki_vk_timeline_signal(name, sem[i], 6, 1)) {
         bad = i;
         bad_step = "host5_gpu6";
         goto done;
      }
   }
   for (uint32_t i = 0; i < VKI_S_TIMELINES; i++) {
      if (!vki_vk_timeline_wait(name, sem[i], 6) || vki_s_counter(sem[i]) != 6) {
         bad = i;
         bad_step = "final_value6";
         goto done;
      }
   }

done:
   vki_ext_group_printf("test=%s timelines=%u host_signal_below_queued=%u gpu_done_before_host=%u failed_index=%d"
                        " failed_step=%s\n",
                        name, created, host_pending, late, bad == UINT32_MAX ? -1 : (int)bad,
                        bad_step[0] ? bad_step : "-");
   vki_s_busy_destroy(busy, busy_mem);
   for (uint32_t i = 0; i < created; i++) vkDestroySemaphore(g_vk, sem[i], NULL);
   if (bad_step[0] != '\0') {
      char d[96];
      snprintf(d, sizeof(d), "timeline %d failed at %s", bad == UINT32_MAX ? -1 : (int)bad, bad_step);
      vki_ext_fail(name, d);
   } else if (late > 0) {
      /* 有对象没走到"主机值小于排队值"的情形：没有判出结果 */
      vki_ext_partial(name, "gpu_finished_before_host_signal");
   } else {
      vki_ext_pass(name);
   }
}

/* 主机信号与队列的独立信号：时间线先由主机置 141；队列在 busy 段之后排"发 274"；主机读到 141 后发 228。
 * 期望主机的 228 成功，栅栏最终不小于 274，等 274 的等待被满足（驱动按对象上记的排队值 274 带
 * AllowFenceRewind 发 228，系统不再拒绝，也不倒回已排队的 274）。 */
static void
vki_ext_test_s_host_vs_queue(void)
{
   const char *name = "s_host_vs_queue";
   g_step = name;
   if (!vki_s_timeline_ready(name)) return;
   VkSemaphore sem = VK_NULL_HANDLE;
   VkBuffer busy = VK_NULL_HANDLE;
   VkDeviceMemory busy_mem = VK_NULL_HANDLE;
   uint64_t seen = UINT64_MAX, final_v = UINT64_MAX;
   int set141 = 0, queued = 0, host228 = 0, wait274 = 0;
   if (!vki_vk_timeline_create(name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, NULL, &sem)) goto done;
   set141 = vki_vk_timeline_signal(name, sem, 141, 0);
   if (!set141 || !vki_s_busy_record(name, &busy, &busy_mem)) goto done;
   queued = vki_s_busy_submit(sem, 274) == VK_SUCCESS;
   if (!queued) goto done;
   seen = vki_s_counter(sem);
   if (seen == 141) host228 = vki_vk_timeline_signal(name, sem, 228, 0);
   wait274 = vki_vk_timeline_wait(name, sem, 274);
   final_v = vki_s_counter(sem);

done:
   vki_ext_group_printf("test=%s host_set141=%d queue_signal274=%d host_read=%lld host_signal228=%d wait274=%d"
                        " final=%lld expected_final_ge=274\n",
                        name, set141, queued, seen == UINT64_MAX ? -1ll : (long long)seen, host228, wait274,
                        final_v == UINT64_MAX ? -1ll : (long long)final_v);
   vki_s_busy_destroy(busy, busy_mem);
   if (sem != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, sem, NULL);
   if (!set141 || !queued) {
      vki_ext_fail(name, !set141 ? "host signal 141 failed" : "queue submit signalling 274 failed");
   } else if (seen != 141) {
      vki_ext_partial(name, "gpu_finished_before_host_signal");
   } else if (!host228) {
      vki_ext_fail(name, "host signal 228 below the queued 274 was rejected");
   } else if (!wait274 || final_v == UINT64_MAX || final_v < 274) {
      vki_ext_fail(name, "the queued signal 274 was lost after the host signal 228");
   } else {
      vki_ext_pass(name);
   }
}

/* 信号量按名字跨进程：时间线按名字导出（不交句柄），子进程按同一名字导入、等 4、发 6 */
static void
vki_ext_test_s_sem_name(void)
{
   const char *name = "s_sem_name";
   g_step = name;
   if (!vki_s_timeline_ready(name)) return;
   wchar_t object_name[64];
   vki_sync_obj_name(object_name, "sem", GetCurrentProcessId());
   if (vki_vk_timeline_xproc(name, 0, object_name)) vki_ext_pass(name);
   else vki_ext_fail(name, "named timeline export/child import failed");
}

/* 查外部栅栏句柄的能力；查询入口缺失时回 0 */
static VkExternalFenceFeatureFlags
vki_s_fence_features(VkExternalFenceHandleTypeFlagBits htype)
{
   PFN_vkGetPhysicalDeviceExternalFenceProperties fn = (PFN_vkGetPhysicalDeviceExternalFenceProperties)
      p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceExternalFenceProperties");
   if (fn == NULL) {
      fn = (PFN_vkGetPhysicalDeviceExternalFenceProperties)p_vkGetInstanceProcAddr(
         g_inst, "vkGetPhysicalDeviceExternalFencePropertiesKHR");
   }
   if (fn == NULL) return 0;
   const VkPhysicalDeviceExternalFenceInfo info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_FENCE_INFO, .handleType = htype};
   VkExternalFenceProperties props = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_FENCE_PROPERTIES};
   fn(g_pd, &info, &props);
   return props.externalFenceFeatures;
}

/* 栅栏 KMT 与按名字：两种交接各一项。KMT 按查询走：报可导出时导出、子进程按全局句柄导入；查询为 0 时这一项
 * 按规范不报告跳过（"If handleType is not supported by the implementation, then
 * VkExternalFenceProperties::externalFenceFeatures will be zero"，
 * [参考: ext-src/vulkan-docs/chapters/capabilities.adoc:1946-1947]）。按名字一项总是运行。 */
static void
vki_ext_test_s_fence_kmt_name(void)
{
   const char *name = "s_fence_kmt_name";
   g_step = name;
   if (!g_ext_has_fence_win32 || vkCreateFence == NULL || vkGetFenceWin32HandleKHR == NULL ||
       vkGetFenceStatus == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   struct vki_x_tally t;
   memset(&t, 0, sizeof(t));
   const VkExternalFenceFeatureFlags kmt = vki_s_fence_features(VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT);
   vki_ext_group_printf("test=%s item=kmt query externalFenceFeatures=0x%x\n", name, (unsigned)kmt);
   if ((kmt & VK_EXTERNAL_FENCE_FEATURE_EXPORTABLE_BIT) != 0) {
      const int r = vki_vk_fence_xproc("s_fence_kmt", VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT, 0, NULL);
      vki_x_tally_add(&t, name, "kmt", r, r ? "" : "KMT fence export/child import failed");
   } else {
      vki_x_tally_add(&t, name, "kmt", -1, "query_externalFenceFeatures=0");
   }
   wchar_t object_name[64];
   vki_sync_obj_name(object_name, "fence", GetCurrentProcessId());
   const int r = vki_vk_fence_xproc("s_fence_name", VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, object_name);
   vki_x_tally_add(&t, name, "name", r, r ? "" : "named fence export/child import failed");
   vki_x_tally_end(&t, name);
}

/* 句柄继承：信号量、栅栏、内存各一。正向由 vk_timeline、vk_fence、vk_mem_nt 三项给出（bInheritHandle = TRUE
 * 导出，子进程只靠继承的句柄值导入，探针不调 SetHandleInformation），这里取它们的结果；反向在本进程各导出一次
 * bInheritHandle = FALSE 的句柄，核继承位为 0。规范：pAttributes 指向的 SECURITY_ATTRIBUTES 决定句柄的属性
 * （VkExportSemaphoreWin32HandleInfoKHR、VkExportFenceWin32HandleInfoKHR、VkExportMemoryWin32HandleInfoKHR）。 */
static void
vki_ext_test_s_inherit(int mem_ok, int sem_ok, int fence_ok)
{
   const char *name = "s_inherit";
   g_step = name;
   if (mem_ok < 0 || sem_ok < 0 || fence_ok < 0) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   int sem_flag = -1, fence_flag = -1, mem_flag = -1;
   VkSemaphore sem = VK_NULL_HANDLE;
   HANDLE hs = NULL, hf = NULL;
   if (g_ext_has_timeline && vki_vk_timeline_create(name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, NULL,
                                                    &sem) &&
       vki_vk_timeline_export(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, &hs)) {
      sem_flag = vki_handle_inherit(hs);
   }
   if (hs != NULL) CloseHandle(hs);
   if (sem != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, sem, NULL);

   SECURITY_ATTRIBUTES sa = {.nLength = sizeof(sa), .bInheritHandle = FALSE};
   VkExportFenceWin32HandleInfoKHR ew = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_FENCE_WIN32_HANDLE_INFO_KHR, .pAttributes = &sa, .dwAccess = GENERIC_ALL};
   const VkExportFenceCreateInfo ef = {
      .sType = VK_STRUCTURE_TYPE_EXPORT_FENCE_CREATE_INFO,
      .pNext = &ew,
      .handleTypes = VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .pNext = &ef};
   VkFence fence = VK_NULL_HANDLE;
   if (vkCreateFence(g_vk, &fci, NULL, &fence) == VK_SUCCESS) {
      const VkFenceGetWin32HandleInfoKHR gi = {
         .sType = VK_STRUCTURE_TYPE_FENCE_GET_WIN32_HANDLE_INFO_KHR,
         .fence = fence,
         .handleType = VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      if (vkGetFenceWin32HandleKHR(g_vk, &gi, &hf) == VK_SUCCESS) fence_flag = vki_handle_inherit(hf);
      if (hf != NULL) CloseHandle(hf);
      vkDestroyFence(g_vk, fence, NULL);
   }

   struct vki_vk_ext_buffer b;
   if (vki_vk_ext_buffer_create(name, 64u * 1024u, VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 1, NULL, NULL, 0,
                                &b)) {
      mem_flag = vki_handle_inherit(b.handle);
      vki_vk_ext_buffer_close_handle(&b);
      vki_vk_ext_buffer_destroy(&b);
   }

   vki_ext_group_printf("test=%s positive mem=%d semaphore=%d fence=%d negative_inherit_flag mem=%d semaphore=%d"
                        " fence=%d expected_negative=0\n",
                        name, mem_ok, sem_ok, fence_ok, mem_flag, sem_flag, fence_flag);
   if (!mem_ok || !sem_ok || !fence_ok) {
      vki_ext_fail(name, "a child could not import through the inherited handle (see vk_mem_nt/vk_timeline/vk_fence)");
   } else if (mem_flag != 0 || sem_flag != 0 || fence_flag != 0) {
      vki_ext_fail(name, "a handle exported with bInheritHandle=FALSE is inheritable or could not be exported");
   } else {
      vki_ext_pass(name);
   }
}

/* 带名字撞名：同一名字导出两个时间线。第一次成功；第二次 D3DKMTShareObjects 回名字冲突，驱动让 vkCreateSemaphore
 * 失败，返回码取 VK_ERROR_OUT_OF_DEVICE_MEMORY（vkCreateSemaphore 的 errorcodes 只有两种内存不足，与 dozen 相同）。 */
static void
vki_ext_test_s_name_collision(void)
{
   const char *name = "s_name_collision";
   g_step = name;
   if (!vki_s_timeline_ready(name)) return;
   wchar_t object_name[64];
   vki_sync_obj_name(object_name, "dup", GetCurrentProcessId());
   VkSemaphore first = VK_NULL_HANDLE, second = VK_NULL_HANDLE;
   const int first_ok =
      vki_vk_timeline_create(name, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, 0, object_name, &first);
   VkResult r2 = VK_RESULT_MAX_ENUM;
   if (first_ok) {
      SECURITY_ATTRIBUTES sa = {.nLength = sizeof(sa)};
      const VkExportSemaphoreWin32HandleInfoKHR ew = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_WIN32_HANDLE_INFO_KHR,
         .pAttributes = &sa,
         .dwAccess = GENERIC_ALL,
         .name = object_name,
      };
      const VkExportSemaphoreCreateInfo esci = {
         .sType = VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO,
         .pNext = &ew,
         .handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT,
      };
      const VkSemaphoreTypeCreateInfo type = {
         .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
         .pNext = &esci,
         .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
      };
      const VkSemaphoreCreateInfo sci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, .pNext = &type};
      r2 = vkCreateSemaphore(g_vk, &sci, NULL, &second);
   }
   vki_ext_group_printf("test=%s first=%d second=%s expected=VK_ERROR_OUT_OF_DEVICE_MEMORY\n", name, first_ok,
                        vki_ext_vk_str(r2));
   if (second != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, second, NULL);
   if (first != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, first, NULL);
   if (!first_ok) {
      vki_ext_fail(name, "first named export failed");
   } else if (r2 != VK_ERROR_OUT_OF_DEVICE_MEMORY) {
      char d[96];
      snprintf(d, sizeof(d), "second vkCreateSemaphore returned %s", vki_ext_vk_str(r2));
      vki_ext_fail(name, d);
   } else {
      vki_ext_pass(name);
   }
}

/* 二值信号量的 Win32 句柄：驱动现在只给时间线挂 Win32 句柄，查询二值信号量的 OPAQUE_WIN32 应为 0，按规范不报告
 * 跳过（查询为 0 的含义见 capabilities.adoc:1733-1735）。查询报告了能力即记 FAIL（报告与实现不一致）。 */
static void
vki_ext_test_s_binary_query(void)
{
   const char *name = "s_binary_query";
   g_step = name;
   PFN_vkGetPhysicalDeviceExternalSemaphoreProperties fn = (PFN_vkGetPhysicalDeviceExternalSemaphoreProperties)
      p_vkGetInstanceProcAddr(g_inst, "vkGetPhysicalDeviceExternalSemaphoreProperties");
   if (fn == NULL) {
      fn = (PFN_vkGetPhysicalDeviceExternalSemaphoreProperties)p_vkGetInstanceProcAddr(
         g_inst, "vkGetPhysicalDeviceExternalSemaphorePropertiesKHR");
   }
   if (!g_ext_has_semaphore_win32 || fn == NULL) {
      vki_ext_skip(name, "no_extension", "device_extension_not_reported");
      return;
   }
   const VkSemaphoreTypeCreateInfo binary = {
      .sType = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO, .semaphoreType = VK_SEMAPHORE_TYPE_BINARY};
   const VkPhysicalDeviceExternalSemaphoreInfo info = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_SEMAPHORE_INFO,
      .pNext = g_ext_has_timeline ? &binary : NULL,
      .handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT,
   };
   VkExternalSemaphoreProperties props = {.sType = VK_STRUCTURE_TYPE_EXTERNAL_SEMAPHORE_PROPERTIES};
   fn(g_pd, &info, &props);
   char q[96];
   snprintf(q, sizeof(q), "externalSemaphoreFeatures=0x%x", (unsigned)props.externalSemaphoreFeatures);
   vki_ext_group_printf("test=%s binary_opaque_win32 %s compatible=0x%x\n", name, q,
                        (unsigned)props.compatibleHandleTypes);
   if (props.externalSemaphoreFeatures == 0) {
      vki_ext_skip(name, "binary_semaphore_win32_not_reported", q);
   } else {
      vki_ext_fail(name, "binary semaphore reports OPAQUE_WIN32 features but only timelines carry Win32 handles");
   }
}

static void
vki_ext_run_vk(void)
{
   g_vki_active_group = "vk";
   g_step = "ext_vk";
   LUID luid;
   if (!vki_ext_select_adapter(&luid) || !vki_ext_vk_init(luid)) {
      vki_ext_fail("vk_init", "Vulkan device or external_memory_win32 unavailable");
      vki_ext_cleanup();
      return;
   }
   const int mem_inherit = vki_ext_test_vk_mem("vk_mem_nt", VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 11);
   vki_ext_test_vk_mem("vk_mem_kmt", VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT, 13);
   vki_ext_test_vk_mem("vk_mem_name", VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT, 17);
   const int sem_inherit = vki_ext_test_vk_timeline();
   const int fence_inherit = vki_ext_test_vk_fence();
   vki_ext_test_x_vk_images();
   vki_ext_test_s_timeline_40();
   vki_ext_test_s_host_vs_queue();
   vki_ext_test_s_sem_name();
   vki_ext_test_s_fence_kmt_name();
   vki_ext_test_s_inherit(mem_inherit, sem_inherit, fence_inherit);
   vki_ext_test_s_name_collision();
   vki_ext_test_s_binary_query();
   vki_ext_cleanup();
}

static int
vki_vkchild_memory(const char *name, unsigned long long value)
{
   const int by_name = strcmp(name, "vk_mem_name") == 0;
   const VkExternalMemoryHandleTypeFlagBits htype = strcmp(name, "vk_mem_kmt") == 0
                                                     ? VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT
                                                     : VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
   const uint32_t seed = strcmp(name, "vk_mem_nt") == 0 ? 11u : strcmp(name, "vk_mem_kmt") == 0 ? 13u : 17u;
   wchar_t object_name[64];
   memset(object_name, 0, sizeof(object_name));
   if (by_name) {
      _snwprintf(object_name, sizeof(object_name) / sizeof(object_name[0]), L"Local\\vkinterop-%llu", value);
   }
   HANDLE handle = by_name ? NULL : (HANDLE)(uintptr_t)value;
   struct vki_vk_ext_buffer imported;
   memset(&imported, 0, sizeof(imported));
   unsigned char *want = malloc(VKI_T2_BYTES);
   int ok = 0;
   if (want != NULL) {
      vki_t2_fill(want, VKI_T2_BYTES, seed);
      if (vki_vk_ext_buffer_create(name, VKI_T2_BYTES, htype, 0, handle, by_name ? object_name : NULL, 0,
                                   &imported)) {
         ok = vki_vk_buffer_transfer(name, imported.buf, want, VKI_T2_BYTES, VKI_COPY_READ);
      }
   }
   free(want);
   vki_vk_ext_buffer_destroy(&imported);
   if (strcmp(name, "vk_mem_nt") == 0 && handle != NULL) CloseHandle(handle);
   vki_ext_group_printf("test=%s child_result=%d\n", name, ok);
   return ok ? 0 : 1;
}

/* vk_timeline 收继承的句柄值；s_sem_name 收父进程号，按同一名字导入 */
static int
vki_vkchild_timeline(const char *name, unsigned long long value)
{
   const int by_name = strcmp(name, "s_sem_name") == 0;
   wchar_t object_name[64];
   if (by_name) vki_sync_obj_name(object_name, "sem", value);
   HANDLE handle = by_name ? NULL : (HANDLE)(uintptr_t)value;
   VkSemaphore sem = VK_NULL_HANDLE;
   int wait4 = 0, signal6 = 0;
   if (vki_vk_timeline_create(name, 0, 0, NULL, &sem) &&
       vki_vk_timeline_import(name, sem, VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT, handle,
                              by_name ? object_name : NULL)) {
      wait4 = vki_vk_timeline_wait(name, sem, 4);
      if (wait4) signal6 = vki_vk_timeline_signal(name, sem, 6, 0);
   }
   if (sem != VK_NULL_HANDLE) vkDestroySemaphore(g_vk, sem, NULL);
   if (handle != NULL) CloseHandle(handle);
   vki_ext_group_printf("test=%s child_wait4=%d child_signal6=%d\n", name, wait4, signal6);
   return wait4 && signal6 ? 0 : 1;
}

/* vk_fence 收继承的 NT 句柄值；s_fence_kmt 收 KMT 全局句柄值（不关）；s_fence_name 收父进程号，按名字导入 */
static int
vki_vkchild_fence(const char *name, unsigned long long value)
{
   const int by_name = strcmp(name, "s_fence_name") == 0;
   const int is_kmt = strcmp(name, "s_fence_kmt") == 0;
   wchar_t object_name[64];
   if (by_name) vki_sync_obj_name(object_name, "fence", value);
   HANDLE handle = by_name ? NULL : (HANDLE)(uintptr_t)value;
   VkFence fence = VK_NULL_HANDLE;
   VkResult wait_r = VK_RESULT_MAX_ENUM, reset_r = VK_RESULT_MAX_ENUM;
   const VkFenceCreateInfo fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkResult r = vkCreateFence(g_vk, &fci, NULL, &fence);
   if (r == VK_SUCCESS) {
      const VkImportFenceWin32HandleInfoKHR imp = {
         .sType = VK_STRUCTURE_TYPE_IMPORT_FENCE_WIN32_HANDLE_INFO_KHR,
         .fence = fence,
         .handleType = is_kmt ? VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT
                              : VK_EXTERNAL_FENCE_HANDLE_TYPE_OPAQUE_WIN32_BIT,
         .handle = handle,
         .name = by_name ? object_name : NULL,
      };
      r = vkImportFenceWin32HandleKHR(g_vk, &imp);
   }
   if (r == VK_SUCCESS) {
      wait_r = vkWaitForFences(g_vk, 1, &fence, VK_TRUE, 5000000000ull);
      if (wait_r == VK_SUCCESS) reset_r = vkResetFences(g_vk, 1, &fence);
   }
   vki_ext_group_printf("test=%s child_import=%s wait=%s reset=%s\n", name, vk_result_str(r),
                        vki_ext_vk_str(wait_r), vki_ext_vk_str(reset_r));
   if (fence != VK_NULL_HANDLE) vkDestroyFence(g_vk, fence, NULL);
   if (handle != NULL && !is_kmt) CloseHandle(handle);
   return r == VK_SUCCESS && wait_r == VK_SUCCESS && reset_r == VK_SUCCESS ? 0 : 1;
}

static int
vki_ext_run_vkchild(const char *name, unsigned long long value)
{
   g_vki_active_group = "vk";
   g_step = name;
   const int is_timeline = strcmp(name, "vk_timeline") == 0 || strcmp(name, "s_sem_name") == 0;
   const int is_fence =
      strcmp(name, "vk_fence") == 0 || strcmp(name, "s_fence_kmt") == 0 || strcmp(name, "s_fence_name") == 0;
   /* 同步矩阵里由 D3D 一侧建对象的子进程：不建 Vulkan 设备 */
   const int is_d3d11 = strcmp(name, "s_km_xproc") == 0 || strcmp(name, "s_km_holder_exit") == 0 ||
                        strcmp(name, "km_abandon_fact") == 0;
   const int is_d3d12 = strcmp(name, "s_d3d12_fence_xproc") == 0;
   const int known = strcmp(name, "vk_mem_nt") == 0 || strcmp(name, "vk_mem_kmt") == 0 ||
                     strcmp(name, "vk_mem_name") == 0 || is_timeline || is_fence || is_d3d11 || is_d3d12 ||
                     strncmp(name, "vk_img_", 7) == 0;
   if (!known) {
      fprintf(stderr, "vkinterop: unknown -vkchild test '%s'\n", name);
      return EXIT_USAGE;
   }
   LUID luid;
   int code;
   if (is_d3d11 || is_d3d12) {
      g_vki_active_group = is_d3d11 ? "d3d11" : "d3d12";
      code = vki_ext_select_adapter(&luid) ? vki_child_d3d(name, value) : EXIT_FAIL;
      vki_ext_cleanup();
      return code;
   }
   if (!vki_ext_select_adapter(&luid) || !vki_ext_vk_init(luid)) {
      vki_ext_cleanup();
      return EXIT_FAIL;
   }
   if (strncmp(name, "vk_mem_", 7) == 0) code = vki_vkchild_memory(name, value);
   else if (strncmp(name, "vk_img_", 7) == 0) code = vki_vkchild_image((uint32_t)strtoul(name + 7, NULL, 10), value);
   else if (is_timeline) code = vki_vkchild_timeline(name, value);
   else code = vki_vkchild_fence(name, value);
   vki_ext_cleanup();
   return code;
}


static int
vki_ext_run(void)
{
   if (g_ext_mode == VKI_EXT_D3D11 || g_ext_mode == VKI_EXT_ALL) {
      vki_ext_run_d3d11();
   }
   if (g_ext_mode == VKI_EXT_D3D12 || g_ext_mode == VKI_EXT_ALL) {
      vki_ext_run_d3d12();
   }
   if (g_ext_mode == VKI_EXT_VK || g_ext_mode == VKI_EXT_ALL) {
      vki_ext_run_vk();
   }
   /* PARTIAL 说明有子项没有判出结果，与 FAIL 一样不算全部通过 */
   const int code = g_fail == 0 && g_partial == 0 ? EXIT_PASS : EXIT_FAIL;
   printf("RESULT pass=%d fail=%d partial=%d exit=%d adapter=\"%s\" vk=\"%s\" vkapi=%u.%u.%u\n", g_pass, g_fail,
          g_partial, code, g_adapter, g_vkname, VK_API_VERSION_MAJOR(g_vkapi), VK_API_VERSION_MINOR(g_vkapi),
          VK_API_VERSION_PATCH(g_vkapi));
   fflush(stdout);
   return code;
}

#endif /* VKINTEROP_EXT_H */
