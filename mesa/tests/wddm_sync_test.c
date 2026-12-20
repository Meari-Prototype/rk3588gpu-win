// wddm_sync_test.c — vk_wddm_sync 的桌面自测（x64，PC 任意 WDDM 适配器；不碰开发板）。
// 文档：VK-DEV-SYNC
// 流程：枚举适配器 → OpenAdapter/CreateDevice → vk_wddm_sync_get_type → init(0) → signal(1) →
//   get_value==1 → wait_many(ALL, 值 1) 立即成功 → wait_many(值 2, 100 ms) 超时 →
//   signal(UINT64_MAX) 模拟 dxgkrnl 的 TDR 饱和 → get_value/wait_many（含
//   INFINITE 超时）都返回 VK_ERROR_DEVICE_LOST（饱和值是设备丢失，不是已满足）→ finish → 拆除。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 一组：GPU 信号小于同一栅栏上已排队的值时被系统拒绝。
//   test_replay_gpu_signal 在两个上下文上重放：A 排"等 228、发 274"，B 在 GPU 上发 228。
//   一版 D3DKMTSignalSynchronizationObjectFromGpu 没有 Flags，返回 0xC000000D；原语改用
//   带 D3DDDICB_SIGNALFLAGS 的 D3DKMTSignalSynchronizationObjectFromGpu2，当前值小于
//   要发的值且不大于已排队的最大值时带 AllowFenceRewind，放行。
//
// 另一组：时间线"设备到主机"。两项：
//   1) 一致性测试 timeline_semaphore.device_host 用的真实取值（12 轮）逐个走一遍；
//   2) "先排等待、再在 CPU 上发信号"（-Wbs 同款顺序）在 CPU 侧复现：等待先登记，
//      另一个线程再发信号，等待被满足。
//   开 PAN_WDDM_SYNC_TRACE=1 时打印诊断行，用来核对行格式与开关。
//
// 另一组（test_replay_rewind_race）：AllowFenceRewind 的系统规则与原语的补发。D3DKMT 直调
//   核对：不带标志发小于已执行值的点被拒，带标志时已执行的值也被倒回；GPU 信号带标志时
//   在执行时倒回，不带时保留较大的值。再经原语确定地造出"已排队的值在主机信号受理之前
//   执行"的窗口，核对原语补发已排队最大值。
//
// 重放开发板上"主机线程发 228"那一次 CPU 信号（test_replay_host_signal）：要一块能不带
// 私有数据建 D3DKMT 上下文的适配器（例如 Intel 核显或 Microsoft Basic Render Driver），
// 在它的上下文上按开发板顺序排 GPU 等与信号，另一个线程在 CPU 上发主机的点。没有这样
// 的适配器时这一组写 SKIP，不计失败。
//
// 编法（gpu-win 目录，vcvarsall x64 环境里，单条命令；源码路径按工作树换——
// mesa 槽位是 mesa\src\mesa-26.0.8、构建目录 mesa\build\x64；
// 编译器用 LLVM 的 clang-cl——mesa 的 drm 头里有 __volatile__ 等 clang 扩展，
// MSVC 的 cl 编不过；winshim 是 Linux 头的替身）：
//   call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64
//   set CC="C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Tools\Llvm\x64\bin\clang-cl.exe"
//   %CC% /nologo /W3 /O2 /MT /std:c11 /utf-8 /volatile:ms /DHAVE_STRUCT_TIMESPEC /DHAVE_TIMESPEC_GET ^
//     /I mesa\src\mesa-26.0.8\include ^
//     /I mesa\src\mesa-26.0.8\src ^
//     /I mesa\src\mesa-26.0.8\src\vulkan\runtime ^
//     /I mesa\src\mesa-26.0.8\src\vulkan\util ^
//     /I mesa\src\mesa-26.0.8\src\panfrost ^
//     /I mesa\src\mesa-26.0.8\src\panfrost\lib ^
//     /I mesa\src\mesa-26.0.8\src\panfrost\vulkan ^
//     /I mesa\build\x64\src\vulkan\util ^
//     /I mesa\winshim\include ^
//     /I driver ^
//     mesa\tests\wddm_sync_test.c ^
//     mesa\src\mesa-26.0.8\src\panfrost\vulkan\vk_wddm_sync.c ^
//     mesa\src\mesa-26.0.8\src\vulkan\runtime\vk_sync_binary.c ^
//     mesa\src\mesa-26.0.8\src\panfrost\lib\kmod\pan_wddm_fence.c ^
//     mesa\src\mesa-26.0.8\src\panfrost\lib\kmod\pan_wddm_xport_kmt.c ^
//     /Fe:mesa\tests\out\x64\wddm_sync_test.exe /link gdi32.lib
//   mesa\tests\out\x64\wddm_sync_test.exe
#include <stdio.h>
#include <stdarg.h>
#include <assert.h>
#include <windows.h>

#include "vk_wddm_sync.h"
#include "lib/kmod/pan_wddm_kmod_priv.h"   /* 设备结构（私有头）：自建 KMT 传输的设备 */
#include "lib/kmod/pan_wddm_xport.h"       /* KMT 传输表 */
#include "util/log.h"
#include "util/os_time.h"

/* 桌面自测的链接替身：mesa 的 util/log.c、util/os_time.c 不带进来。
 * 日志替身照原样打印（诊断日志要看得见）：开 PAN_WDDM_SYNC_TRACE=1 时能直接看到
 * wddm_sync 的那几行，缺省没有。 */
void mesa_log(enum mesa_log_level lvl, const char *tag, const char *fmt, ...) {
   va_list ap;
   (void)lvl; (void)tag;
   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
   printf("\n");
}
int64_t os_time_get_nano(void) {
   LARGE_INTEGER f, c;
   return QueryPerformanceFrequency(&f) && QueryPerformanceCounter(&c) ?
      c.QuadPart * 1000000000ll / f.QuadPart : 0;
}

/* 链接替身：本测试直呼类型 ops，不走 vk_sync.c 的分发封装（vk_sync_binary.c 需要这些符号才链得上） */
VkResult vk_sync_init(struct vk_device *d, struct vk_sync *s, const struct vk_sync_type *t,
                      enum vk_sync_flags f, uint64_t v) { (void)d; (void)s; (void)t; (void)f; (void)v; abort(); }
void vk_sync_finish(struct vk_device *d, struct vk_sync *s) { (void)d; (void)s; abort(); }
VkResult vk_sync_signal(struct vk_device *d, struct vk_sync *s, uint64_t v) { (void)d; (void)s; (void)v; abort(); }
VkResult vk_sync_wait_many(struct vk_device *d, uint32_t c, const struct vk_sync_wait *w,
                           enum vk_sync_wait_flags f, uint64_t t) { (void)d; (void)c; (void)w; (void)f; (void)t; abort(); }

/* 链接替身：pan_wddm_fence.c 引用的设备移除记账在 pan_wddm_kmod.c，本测试不带进来；
 * 回调传输表只被比较地址 */
NTSTATUS pan_wddm_kmod_note_nt(struct pan_wddm_kmod_dev *wdev, NTSTATUS nt, const char *what) {
   (void)wdev; (void)what; return nt;
}
bool pan_wddm_kmod_dev_is_removed(const struct pan_kmod_dev *dev) { (void)dev; return false; }
bool pan_wddm_kmod_dev_probe_removed(struct pan_kmod_dev *dev) { (void)dev; return false; }
const struct pan_wddm_xport pan_wddm_xport_d3dddi;

/* 链接替身：硬件队列记录表在 pan_wddm_kmod_submit.c，本测试
 * 不带进来。测试设备不打开硬件调度（自建设备的 hw_sch 状态为 0，fence_hwq_rec 在
 * 查表之前就返回），这两个替身不会被调到。 */
struct pan_wddm_hwq_rec *pan_wddm_kmod_hwq_lookup(struct pan_wddm_kmod_dev *wdev,
                                                  uint32_t hcontext) {
   (void)wdev; (void)hcontext; return NULL;
}
struct pan_wddm_hwq_rec *pan_wddm_kmod_hwq_find_locked(struct pan_wddm_kmod_dev *wdev,
                                                       uint32_t hcontext) {
   (void)wdev; (void)hcontext; return NULL;
}

/* 链接替身：KMT 传输表引用的枚举适配器与页表更新转换分别在 pan_wddm_xport_enum.c、
 * pan_wddm_kmod.c，本测试只用同步对象的几项，这两个替身不会被调到 */
int pan_wddm_xport_enum_adapters(const char *xport, pan_wddm_enum_adapters3_fn enum3,
                                 pan_wddm_enum_adapters2_fn enum2,
                                 D3DKMT_ADAPTERINFO **out_adapters, ULONG *out_count) {
   (void)xport; (void)enum3; (void)enum2; (void)out_adapters; (void)out_count; abort();
}
void pan_wddm_update_va_op_to_ddi(const struct pan_kmod_va_update_op *in,
                                  D3DDDI_UPDATEGPUVIRTUALADDRESS_OPERATION *out) {
   (void)in; (void)out; abort();
}

/* 链接替身：futex 的 Windows 实现在 util/futex.c（mesa 构建定义 WINDOWS_NO_FUTEX，
 * simple_mtx 走 c11 mtx 那条路），本测试不带它。simple_mtx 的争用慢路径在这两个
 * 替身下退化为自旋：simple_mtx_lock 每轮自旋先 cmpxchg 再调 futex_wait，锁释放靠
 * 原子量看见，不依赖 futex_wake。测试里各把锁的临界区只有查表与赋值（无系统调
 * 用），自旋几次即获锁。 */
int futex_wake(uint32_t *addr, int32_t count) {
   (void)addr; (void)count; return 0;
}
int futex_wait(uint32_t *addr, int32_t value, const struct timespec *timeout) {
   (void)addr; (void)value; (void)timeout; return -1;
}

/* 自建的 KMT 传输设备：pan_wddm_fence.c 经它取传输表与 hDevice */
static struct pan_wddm_kmod_dev g_wdev;
static struct pan_kmod_dev *get_kmod_dev(struct vk_device *d) { (void)d; return &g_wdev.base; }
static int g_fail;
/* cond 只求值一次：被测调用（信号、排 GPU 等待）有副作用，求值两次会多发一次 */
#define CHECK(cond, name) do { bool ok_ = (cond); printf("%-52s %s\n", name, ok_ ? "PASS" : "FAIL"); if (!ok_) g_fail++; } while (0)

/*
 * 一致性测试 timeline_semaphore.device_host 的真实取值。
 *
 * 来源：CTS 的 TimelineIteration 构造按 writeValue = lastValue + rng.getInt(1,100)、
 * readValue = writeValue + rng.getInt(1,100)、cpuValue = readValue + rng.getInt(1,100)
 * 逐轮递增（vktSynchronizationTimelineSemaphoreTests.cpp 的 TimelineIteration），随机数来自
 * de::Random(1234)（同文件）。下面 12 轮的取值是按 de::Random 的
 * xorshift128 实现逐个算出来的，并用 CTS 自带的自检向量（seed 4789）校准过。
 */
struct cts_iter { uint64_t write, read, cpu; };
static const struct cts_iter cts_iters[12] = {
   {  68,  141,  228}, { 274,  355,  392}, { 404,  500,  507}, { 513,  600,  633},
   { 658,  689,  773}, { 781,  830,  896}, { 966, 1020, 1045}, {1088, 1188, 1284},
   {1292, 1383, 1438}, {1446, 1474, 1546}, {1609, 1688, 1707}, {1773, 1790, 1890},
};

/*
 * CTS 那一组的真实取值逐个走一遍（CPU 侧可观察的部分）。
 *
 * 设备侧发 write[i] 与 read[i]，主机侧发 cpu[i]；主机等 read[i]。
 * 这里用同一根 monitored fence 当时间线：按顺序发点、读点、等点。
 */
static void
test_cts_values(struct vk_wddm_sync_type *wt, struct vk_wddm_sync *ws)
{
   struct vk_sync_wait w = { .sync = &ws->base };
   uint64_t v = 0;
   bool ok = true;
   char name[80];

   /* 初值 0（CTS 的信号量初值），上面已经建过一次，这里另建一根干净的 */
   wt->base.finish(NULL, &ws->base);
   CHECK(wt->base.init(NULL, &ws->base, 0) == VK_SUCCESS, "init timeline(0)");
   CHECK(wt->base.get_value(NULL, &ws->base, &v) == VK_SUCCESS && v == 0,
         "initial value == 0");

   for (uint32_t i = 0; i < 12; i++) {
      /* 设备侧发 write[i] */
      ok = ok && wt->base.signal(NULL, &ws->base, cts_iters[i].write) == VK_SUCCESS;
      ok = ok && wt->base.get_value(NULL, &ws->base, &v) == VK_SUCCESS &&
           v == cts_iters[i].write;
      snprintf(name, sizeof(name), "cts[%u] signal write=%llu", i,
               (unsigned long long)cts_iters[i].write);
      CHECK(ok, name);
      ok = true;

      /* 读操作等 write[i]：已到点，立即满足 */
      w.wait_value = cts_iters[i].write;
      ok = ok && wt->base.wait_many(NULL, 1, &w, 0, 0) == VK_SUCCESS;
      snprintf(name, sizeof(name), "cts[%u] wait write=%llu immediate", i,
               (unsigned long long)cts_iters[i].write);
      CHECK(ok, name);
      ok = true;

      /* 设备侧发 read[i]（主机等的就是它） */
      ok = ok && wt->base.signal(NULL, &ws->base, cts_iters[i].read) == VK_SUCCESS;
      ok = ok && wt->base.get_value(NULL, &ws->base, &v) == VK_SUCCESS &&
           v == cts_iters[i].read;
      snprintf(name, sizeof(name), "cts[%u] signal read=%llu", i,
               (unsigned long long)cts_iters[i].read);
      CHECK(ok, name);
      ok = true;

      /* 主机等 read[i]：立即满足 */
      w.wait_value = cts_iters[i].read;
      ok = ok && wt->base.wait_many(NULL, 1, &w, 0, 0) == VK_SUCCESS;
      snprintf(name, sizeof(name), "cts[%u] wait read=%llu immediate", i,
               (unsigned long long)cts_iters[i].read);
      CHECK(ok, name);
      ok = true;

      /* 下一轮写操作等主机发的 cpu[i]：此刻还没发 → 100 ms 超时 */
      if (i + 1 < 12) {
         w.wait_value = cts_iters[i].cpu;
         ok = ok && wt->base.wait_many(NULL, 1, &w, 0,
                                      os_time_get_nano() + 100000000ll) == VK_TIMEOUT;
         snprintf(name, sizeof(name), "cts[%u] wait cpu=%llu timeout", i,
                  (unsigned long long)cts_iters[i].cpu);
         CHECK(ok, name);
         ok = true;

         /* 主机发 cpu[i] */
         ok = ok && wt->base.signal(NULL, &ws->base, cts_iters[i].cpu) == VK_SUCCESS;
         w.wait_value = cts_iters[i].cpu;
         ok = ok && wt->base.wait_many(NULL, 1, &w, 0, 0) == VK_SUCCESS;
         snprintf(name, sizeof(name), "cts[%u] signal cpu=%llu then wait ok", i,
                  (unsigned long long)cts_iters[i].cpu);
         CHECK(ok, name);
         ok = true;
      }
   }
}

/*
 * "先排等待、再在 CPU 上发信号"（-Wbs 同款顺序）在 CPU 侧复现。
 *
 * 开发板上的 -Wbs 是 GPU 等先挂、信号后到；PC 上没有可用的 WDDM 上下文，
 * 只能复现同一顺序的 CPU 侧形态：一个线程先登记"等 141"，另一个线程再发 141，
 * 等待被满足。等待先登记这一步正是板上一致性测试卡住的那一步的形状。
 */
struct wait_thread_arg {
   struct vk_wddm_sync_type *wt;
   struct vk_wddm_sync *ws;
   uint64_t value;
   VkResult result;
};

static DWORD WINAPI
wait_thread(LPVOID p)
{
   struct wait_thread_arg *a = (struct wait_thread_arg *)p;
   struct vk_sync_wait w = { .sync = &a->ws->base, .wait_value = a->value };

   a->result = a->wt->base.wait_many(NULL, 1, &w, 0, OS_TIMEOUT_INFINITE);
   return 0;
}

static void
test_wait_before_signal(struct vk_wddm_sync_type *wt, struct vk_wddm_sync *ws)
{
   struct wait_thread_arg arg;
   HANDLE th;

   wt->base.finish(NULL, &ws->base);
   CHECK(wt->base.init(NULL, &ws->base, 0) == VK_SUCCESS, "init timeline(0)");

   arg.wt = wt;
   arg.ws = ws;
   arg.value = cts_iters[0].read;   /* 141：CTS 首轮主机等的点 */
   arg.result = VK_ERROR_UNKNOWN;

   /* 先登记等待（阻塞在 wait_many 里） */
   th = CreateThread(NULL, 0, wait_thread, &arg, 0, NULL);
   assert(th != NULL);
   Sleep(300);

   /* 再在 CPU 上发信号：等待应当被满足 */
   CHECK(wt->base.signal(NULL, &ws->base, arg.value) == VK_SUCCESS,
         "signal after the wait was registered");
   WaitForSingleObject(th, 5000);
   CloseHandle(th);
   CHECK(arg.result == VK_SUCCESS, "wait registered before signal is satisfied");
}

/*
 * 重放开发板上"主机线程发 228"那一次 CPU 信号。
 *
 * 开发板实测（PAN_WDDM_SYNC_TRACE=1）：同一上下文一次排好 24 个提交的 GPU 等与信号（发 68、
 * 等 68、发 141、等 228、发 274、……、发 1790），主机线程等到 141 后发 228，
 * D3DKMTSignalSynchronizationObjectFromCpu 回 0xC000000D，等 228 的上下文从此不再前进。
 * 原因是系统把已排队的 GPU 信号值算作栅栏的当前值：排着"等 228、发 274"时，发 228 比排队
 * 的 274 小，不带 AllowFenceRewind 就被拒。
 *
 *   1) 系统规则：排"等 228、发 274"，直接调 D3DKMT 发 228（Flags 为 0）回 0xC000000D、栅栏
 *      不动；经原语发 228 成功，上下文放行到 274。
 *   2) 一致性测试的 12 轮：主线程按开发板的顺序排 24 个提交的等与信号，再在第二根时间线上
 *      发 2；主机线程逐轮等 read、发 cpu。全部放行：第二根时间线到 2，栅栏到 1890。
 *   3) 结构断言：主机线程第一次 CPU 信号收到的结构。
 */
static struct pan_wddm_kmod_dev g_rdev;          /* 重放用的设备（建上下文的那块适配器） */
static struct pan_wddm_xport g_rec_xport;        /* KMT 传输的拷贝，CPU 信号换成记录版 */
static const struct pan_wddm_fence *g_rec_fence; /* 记录调用时读哪根栅栏的当前值 */
static struct pan_kmod_dev *get_replay_kmod_dev(struct vk_device *d) { (void)d; return &g_rdev.base; }

#define REC_MAX 16
static struct {
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU args;
   D3DKMT_HANDLE handle0;
   uint64_t value0;
   uint64_t current;   /* 调用前栅栏的当前值 */
   NTSTATUS nt;
} g_rec[REC_MAX];
static volatile LONG g_rec_n;

/* 照 KMT 传输进内核，并把收到的结构、数组首项、调用前的当前值与返回码抄下来 */
static NTSTATUS
rec_signal_cpu(void *ctx, D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU *args)
{
   uint64_t cur = pan_wddm_fence_read(g_rec_fence);
   NTSTATUS nt = pan_wddm_xport_kmt.signal_synchronization_object_from_cpu(ctx, args);
   LONG i = InterlockedIncrement(&g_rec_n) - 1;

   if (i < REC_MAX) {
      g_rec[i].args = *args;
      g_rec[i].handle0 = args->ObjectCount ? args->ObjectHandleArray[0] : 0;
      g_rec[i].value0 = args->ObjectCount ? args->FenceValueArray[0] : 0;
      g_rec[i].current = cur;
      g_rec[i].nt = nt;
   }
   return nt;
}

/*
 * GPU 信号的记录版（g_rec 的对应物）。抄二版结构的 Flags 与
 * 广播数组——KMT 传输在进内核前把 BroadcastContextArray[0] 填成上下文句柄，
 * 所以在它返回之后再抄，抄到的是填好的。
 */
static struct {
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 args;
   D3DKMT_HANDLE handle0;
   uint64_t value0;
   D3DKMT_HANDLE bctx0;   /* 广播数组第 0 项（传输填的上下文句柄） */
   uint64_t current;   /* 调用前栅栏的当前值 */
   NTSTATUS nt;
} g_grec[REC_MAX];
static volatile LONG g_grec_n;

static NTSTATUS
rec_signal_gpu(void *ctx, D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 *args,
               uint64_t hcontext)
{
   uint64_t cur = pan_wddm_fence_read(g_rec_fence);
   NTSTATUS nt = pan_wddm_xport_kmt.signal_synchronization_object_from_gpu(ctx, args,
                                                                          hcontext);
   LONG i = InterlockedIncrement(&g_grec_n) - 1;

   if (i < REC_MAX) {
      g_grec[i].args = *args;
      /* 数组首项与广播上下文另抄：结构里只有指针，指向调用方的栈数组，
       * 返回后就失效（同 CPU 记录版的 handle0/value0） */
      g_grec[i].handle0 = args->ObjectCount ? args->ObjectHandleArray[0] : 0;
      g_grec[i].value0 = args->ObjectCount ? args->MonitoredFenceValueArray[0] : 0;
      g_grec[i].bctx0 = args->BroadcastContextCount ?
         args->BroadcastContextArray[0] : 0;
      g_grec[i].current = cur;
      g_grec[i].nt = nt;
   }
   return nt;
}

/* 找一块能不带私有数据建上下文的适配器：回 0 成功，出参是设备与上下文 */
static int
open_context_adapter(const D3DKMT_ADAPTERINFO *info, ULONG n, D3DKMT_HANDLE *out_adapter,
                     D3DKMT_HANDLE *out_dev, D3DKMT_HANDLE *out_ctx)
{
   for (ULONG i = 0; i < n; i++) {
      D3DKMT_OPENADAPTERFROMLUID oa = { .AdapterLuid = info[i].AdapterLuid };
      D3DKMT_CREATEDEVICE cd = {0};
      D3DKMT_CREATECONTEXTVIRTUAL cc = {0};

      if (D3DKMTOpenAdapterFromLuid(&oa) != 0)
         continue;
      cd.hAdapter = oa.hAdapter;
      if (D3DKMTCreateDevice(&cd) == 0) {
         cc.hDevice = cd.hDevice;
         cc.ClientHint = D3DKMT_CLIENTHINT_VULKAN;
         if (D3DKMTCreateContextVirtual(&cc) == 0) {
            static D3DKMT_DRIVER_DESCRIPTION desc;
            D3DKMT_QUERYADAPTERINFO qa = {
               .hAdapter = oa.hAdapter, .Type = KMTQAITYPE_DRIVER_DESCRIPTION,
               .pPrivateDriverData = &desc, .PrivateDriverDataSize = sizeof(desc),
            };

            desc.DriverDescription[0] = 0;
            D3DKMTQueryAdapterInfo(&qa);   /* 只为打印适配器名，失败时名字为空 */
            *out_adapter = oa.hAdapter;
            *out_dev = cd.hDevice;
            *out_ctx = cc.hContext;
            printf("replay adapter luid=%08lX:%08lX name=\"%ls\" hdevice=0x%X hcontext=0x%X\n",
                   (unsigned long)info[i].AdapterLuid.HighPart,
                   (unsigned long)info[i].AdapterLuid.LowPart, desc.DriverDescription,
                   cd.hDevice, cc.hContext);
            return 0;
         }
         D3DKMT_DESTROYDEVICE dd = { .hDevice = cd.hDevice };
         D3DKMTDestroyDevice(&dd);
      }
      D3DKMT_CLOSEADAPTER ca = { .hAdapter = oa.hAdapter };
      D3DKMTCloseAdapter(&ca);
   }
   return -1;
}

/* 测试收尾用：带 AllowFenceRewind 把栅栏推到 value，放开还卡着的上下文 */
static void
force_signal(D3DKMT_HANDLE hdev, D3DKMT_HANDLE h, uint64_t value)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU a = {
      .hDevice = hdev, .ObjectCount = 1, .ObjectHandleArray = &h, .FenceValueArray = &value,
   };
   a.Flags.AllowFenceRewind = 1;
   D3DKMTSignalSynchronizationObjectFromCpu(&a);
}

struct host_arg {
   struct vk_wddm_sync_type *wt;
   struct vk_wddm_sync *ws;
   VkResult wait_result[12];
   VkResult signal_result[12];
};

/* 主机线程：逐轮等读操作发的 read[i]，再发 cpu[i]（一致性测试 device_host 的主机侧） */
static DWORD WINAPI
host_thread(LPVOID p)
{
   struct host_arg *a = (struct host_arg *)p;

   for (uint32_t i = 0; i < 12; i++) {
      struct vk_sync_wait w = { .sync = &a->ws->base, .wait_value = cts_iters[i].read };

      a->wait_result[i] = a->wt->base.wait_many(NULL, 1, &w, 0,
                                                os_time_get_nano() + 10000000000ll);
      if (a->wait_result[i] != VK_SUCCESS)
         return 0;
      a->signal_result[i] = a->wt->base.signal(NULL, &a->ws->base, cts_iters[i].cpu);
      if (a->signal_result[i] != VK_SUCCESS)
         return 0;
   }
   return 0;
}

static void
test_replay_host_signal(const D3DKMT_ADAPTERINFO *info, ULONG n)
{
   D3DKMT_HANDLE hadapter = 0, hdev = 0, hctx = 0;
   struct vk_wddm_sync_type wt;
   struct vk_wddm_sync f, g;
   struct vk_sync *fs = &f.base, *gs = &g.base;
   struct vk_sync_wait w;
   uint64_t v = 0;
   NTSTATUS nt;
   char name[96];

   if (open_context_adapter(info, n, &hadapter, &hdev, &hctx) != 0) {
      printf("%-52s %s\n", "replay host signal 228", "SKIP (no adapter accepts a context)");
      return;
   }

   g_rec_xport = pan_wddm_xport_kmt;
   g_rec_xport.signal_synchronization_object_from_cpu = rec_signal_cpu;
   memset(&g_rdev, 0, sizeof(g_rdev));
   g_rdev.xport = &g_rec_xport;
   g_rdev.hAdapter = hadapter;
   g_rdev.hDevice = hdev;

   wt = vk_wddm_sync_get_type(get_replay_kmod_dev);
   f.base.type = &wt.base;
   f.base.flags = VK_SYNC_IS_TIMELINE;
   g.base.type = &wt.base;
   g.base.flags = VK_SYNC_IS_TIMELINE;

   /* 1) 系统规则 */
   CHECK(wt.base.init(NULL, fs, 141) == VK_SUCCESS, "replay: init timeline(141)");
   g_rec_fence = &f.fence;
   CHECK(vk_wddm_sync_gpu_wait(hctx, 1, &fs, &cts_iters[0].cpu) == VK_SUCCESS,
         "replay: queue gpu_wait 228");
   CHECK(vk_wddm_sync_gpu_signal(hctx, fs, cts_iters[1].write) == VK_SUCCESS,
         "replay: queue gpu_signal 274 after it");
   {
      D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU a = {
         .hDevice = hdev, .ObjectCount = 1, .ObjectHandleArray = &f.fence.handle,
         .FenceValueArray = &cts_iters[0].cpu,
      };
      nt = D3DKMTSignalSynchronizationObjectFromCpu(&a);
   }
   printf("raw cpu_signal 228 Flags=0 nt=0x%08lX current=%llu\n", (unsigned long)nt,
          (unsigned long long)pan_wddm_fence_read(&f.fence));
   CHECK(nt == (NTSTATUS)0xC000000D && pan_wddm_fence_read(&f.fence) == 141,
         "replay: raw signal below a queued signal -> 0xC000000D");
   CHECK(wt.base.signal(NULL, fs, cts_iters[0].cpu) == VK_SUCCESS,
         "replay: primitive signal 228 succeeds");
   w = (struct vk_sync_wait){ .sync = fs, .wait_value = cts_iters[1].write };
   VkResult released = wt.base.wait_many(NULL, 1, &w, 0, os_time_get_nano() + 5000000000ll);
   CHECK(released == VK_SUCCESS, "replay: context released to 274");
   if (released != VK_SUCCESS)
      force_signal(hdev, f.fence.handle, cts_iters[1].write);   /* 放开上下文，下一组还要用 */
   wt.base.finish(NULL, fs);

   /* 2) 一致性测试的 12 轮 */
   CHECK(wt.base.init(NULL, fs, 0) == VK_SUCCESS, "replay: init timeline(0)");
   CHECK(wt.base.init(NULL, gs, 0) == VK_SUCCESS, "replay: init second timeline(0)");
   g_rec_fence = &f.fence;
   g_rec_n = 0;

   struct host_arg ha = { .wt = &wt, .ws = &f };
   for (uint32_t i = 0; i < 12; i++) {
      ha.wait_result[i] = VK_ERROR_UNKNOWN;
      ha.signal_result[i] = VK_ERROR_UNKNOWN;
   }
   /* 主机线程先于提交启动（开发板上它先登记"等 141"） */
   HANDLE th = CreateThread(NULL, 0, host_thread, &ha, 0, NULL);
   assert(th != NULL);
   Sleep(200);

   bool queued = true;
   for (uint32_t i = 0; i < 12; i++) {
      /* 写操作：等前一轮主机发的点（首轮没有），发 write */
      if (i > 0)
         queued &= vk_wddm_sync_gpu_wait(hctx, 1, &fs, &cts_iters[i - 1].cpu) == VK_SUCCESS;
      queued &= vk_wddm_sync_gpu_signal(hctx, fs, cts_iters[i].write) == VK_SUCCESS;
      /* 读操作：等 write，发 read */
      queued &= vk_wddm_sync_gpu_wait(hctx, 1, &fs, &cts_iters[i].write) == VK_SUCCESS;
      queued &= vk_wddm_sync_gpu_signal(hctx, fs, cts_iters[i].read) == VK_SUCCESS;
   }
   queued &= vk_wddm_sync_gpu_signal(hctx, gs, 2) == VK_SUCCESS;
   CHECK(queued, "replay: 24 submits' gpu waits and signals queued");

   w = (struct vk_sync_wait){ .sync = gs, .wait_value = 2 };
   VkResult drained = wt.base.wait_many(NULL, 1, &w, 0, os_time_get_nano() + 10000000000ll);
   WaitForSingleObject(th, 15000);
   CloseHandle(th);
   for (uint32_t i = 0; i < 12; i++) {
      snprintf(name, sizeof(name), "replay: host wait read=%llu, signal cpu=%llu",
               (unsigned long long)cts_iters[i].read, (unsigned long long)cts_iters[i].cpu);
      CHECK(ha.wait_result[i] == VK_SUCCESS && ha.signal_result[i] == VK_SUCCESS, name);
   }
   CHECK(drained == VK_SUCCESS, "replay: queue drained (second timeline reached 2)");
   CHECK(wt.base.get_value(NULL, fs, &v) == VK_SUCCESS && v == 1890,
         "replay: timeline ends at 1890");

   /* 3) 主机线程第一次 CPU 信号（发 228）收到的结构 */
   printf("host cpu_signal #0: hDevice=0x%X ObjectCount=%u handle=0x%X value=%llu "
          "Flags=0x%X current=%llu nt=0x%08lX (calls %ld)\n",
          g_rec[0].args.hDevice, g_rec[0].args.ObjectCount, g_rec[0].handle0,
          (unsigned long long)g_rec[0].value0, g_rec[0].args.Flags.Value,
          (unsigned long long)g_rec[0].current, (unsigned long)g_rec[0].nt, (long)g_rec_n);
   CHECK(g_rec_n == 12, "replay: 12 host cpu signals");
   CHECK(g_rec[0].args.hDevice == hdev, "replay: hDevice is the device that created the fence");
   CHECK(g_rec[0].args.ObjectCount == 1, "replay: ObjectCount == 1");
   CHECK(g_rec[0].handle0 == f.fence.handle, "replay: ObjectHandleArray[0] is the timeline");
   CHECK(g_rec[0].value0 == 228, "replay: FenceValueArray[0] == 228");
   CHECK(g_rec[0].current == 141, "replay: current value 141 at the call");
   CHECK(g_rec[0].args.Flags.Value == 0x4 && g_rec[0].args.Flags.AllowFenceRewind == 1,
         "replay: Flags == AllowFenceRewind only");
   CHECK(g_rec[0].nt == 0, "replay: host signal 228 accepted");

   if (drained != VK_SUCCESS) {
      /* 卡住时放开上下文，免得拆上下文时还挂着等待 */
      force_signal(hdev, f.fence.handle, 1890);
   }
   wt.base.finish(NULL, fs);
   wt.base.finish(NULL, gs);

   { D3DKMT_DESTROYCONTEXT dc = { .hContext = hctx }; D3DKMTDestroyContext(&dc); }
   { D3DKMT_DESTROYDEVICE dd = { .hDevice = hdev }; D3DKMTDestroyDevice(&dd); }
   { D3DKMT_CLOSEADAPTER ca = { .hAdapter = hadapter }; D3DKMTCloseAdapter(&ca); }
}

/*
 * 重放"另一个上下文在 GPU 上发比已排队值小的点"。
 *
 * 系统按"已排队的信号值"核对 GPU 信号（电脑实测：上下文 A 排
 * "等 228、发 274"后，上下文 B 用 D3DKMTSignalSynchronizationObjectFromGpu 发
 * 228 回 0xC000000D——系统把已排队的 274 算作当前值，而一版结构没有 Flags）。
 * 原语用带 D3DDDICB_SIGNALFLAGS 的 D3DKMTSignalSynchronizationObjectFromGpu2，
 * 当前值小于要发的值且不大于已排队的最大值时带 AllowFenceRewind：
 *
 *   1) 系统规则：A 排"等 228、发 274"，B 直接调一版发 228 回 0xC000000D、栅栏不动；
 *   2) 经原语在 B 上发 228：二版结构 + AllowFenceRewind，放行，A 继续前进到 274；
 *   3) 排队里没有更大的值时（发 355）Flags 为 0，照常放行；
 *   4) 结构断言：三次经原语的 GPU 信号收到的二版结构（Flags、广播数组的上下文、
 *      调用前的当前值）。
 */
static void
test_replay_gpu_signal(const D3DKMT_ADAPTERINFO *info, ULONG n)
{
   D3DKMT_HANDLE hadapter = 0, hdev = 0, hctx_a = 0, hctx_b = 0;
   struct vk_wddm_sync_type wt;
   struct vk_wddm_sync f;
   struct vk_sync *fs = &f.base;
   struct vk_sync_wait w;
   uint64_t v = 0;
   NTSTATUS nt;

   if (open_context_adapter(info, n, &hadapter, &hdev, &hctx_a) != 0) {
      printf("%-52s %s\n", "replay gpu signal below queued", "SKIP (no adapter accepts a context)");
      return;
   }
   /* 第二个上下文：同一设备再建一个（PanVK 多个 GPU 队列共用时间线的形状） */
   {
      D3DKMT_CREATECONTEXTVIRTUAL cb = { .hDevice = hdev,
                                         .ClientHint = D3DKMT_CLIENTHINT_VULKAN };
      NTSTATUS nt2 = D3DKMTCreateContextVirtual(&cb);

      if (nt2 != 0) {
         printf("replay gpu signal: second context nt=0x%08lX\n", (unsigned long)nt2);
         printf("%-52s %s\n", "replay gpu signal below queued", "SKIP (no second context)");
         { D3DKMT_DESTROYCONTEXT dc = { .hContext = hctx_a }; D3DKMTDestroyContext(&dc); }
         { D3DKMT_DESTROYDEVICE dd = { .hDevice = hdev }; D3DKMTDestroyDevice(&dd); }
         { D3DKMT_CLOSEADAPTER ca = { .hAdapter = hadapter }; D3DKMTCloseAdapter(&ca); }
         return;
      }
      hctx_b = cb.hContext;
   }
   printf("replay gpu adapter hdevice=0x%X hcontext_a=0x%X hcontext_b=0x%X\n",
          hdev, hctx_a, hctx_b);

   g_rec_xport = pan_wddm_xport_kmt;
   g_rec_xport.signal_synchronization_object_from_cpu = rec_signal_cpu;
   g_rec_xport.signal_synchronization_object_from_gpu = rec_signal_gpu;
   memset(&g_rdev, 0, sizeof(g_rdev));
   g_rdev.xport = &g_rec_xport;
   g_rdev.hAdapter = hadapter;
   g_rdev.hDevice = hdev;
   g_grec_n = 0;

   wt = vk_wddm_sync_get_type(get_replay_kmod_dev);
   f.base.type = &wt.base;
   f.base.flags = VK_SYNC_IS_TIMELINE;

   /* 1) 系统规则 */
   CHECK(wt.base.init(NULL, fs, 141) == VK_SUCCESS, "replay gpu: init timeline(141)");
   g_rec_fence = &f.fence;
   CHECK(vk_wddm_sync_gpu_wait(hctx_a, 1, &fs, &cts_iters[0].cpu) == VK_SUCCESS,
         "replay gpu: ctx A queues gpu_wait 228");
   CHECK(vk_wddm_sync_gpu_signal(hctx_a, fs, cts_iters[1].write) == VK_SUCCESS,
         "replay gpu: ctx A queues gpu_signal 274");
   {
      D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU a = {0};
      D3DKMT_HANDLE obj = f.fence.handle;

      a.hContext = hctx_b;
      a.ObjectCount = 1;
      a.ObjectHandleArray = &obj;
      a.MonitoredFenceValueArray = &cts_iters[0].cpu;
      nt = D3DKMTSignalSynchronizationObjectFromGpu(&a);
   }
   printf("raw gpu_signal 228 (v1, no Flags) hContext=0x%X ObjectCount=1 "
          "ObjectHandleArray=[0x%X] MonitoredFenceValueArray=[228] nt=0x%08lX "
          "current=%llu\n", hctx_b, f.fence.handle, (unsigned long)nt,
          (unsigned long long)pan_wddm_fence_read(&f.fence));
   CHECK(nt == (NTSTATUS)0xC000000D && pan_wddm_fence_read(&f.fence) == 141,
         "replay gpu: raw v1 signal below a queued signal -> 0xC000000D");

   /* 2) 经原语在 B 上发 228：二版结构带 AllowFenceRewind，放行 */
   CHECK(vk_wddm_sync_gpu_signal(hctx_b, fs, cts_iters[0].cpu) == VK_SUCCESS,
         "replay gpu: primitive gpu_signal 228 on ctx B succeeds");
   w = (struct vk_sync_wait){ .sync = fs, .wait_value = cts_iters[1].write };
   {
      VkResult released = wt.base.wait_many(NULL, 1, &w, 0,
                                            os_time_get_nano() + 5000000000ll);

      CHECK(released == VK_SUCCESS, "replay gpu: ctx A released to 274");
      if (released != VK_SUCCESS)
         force_signal(hdev, f.fence.handle, cts_iters[1].write);
   }

   /* 3) 排队里没有更大的值：发 355，Flags 为 0，照常放行 */
   CHECK(vk_wddm_sync_gpu_signal(hctx_b, fs, cts_iters[1].read) == VK_SUCCESS,
         "replay gpu: gpu_signal 355 above queued (Flags=0) succeeds");
   w.wait_value = cts_iters[1].read;
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, os_time_get_nano() + 5000000000ll) == VK_SUCCESS &&
         wt.base.get_value(NULL, fs, &v) == VK_SUCCESS && v == cts_iters[1].read,
         "replay gpu: timeline reaches 355");

   /* 4) 结构断言：三次经原语的 GPU 信号（A 的 274、B 的 228、B 的 355） */
   printf("gpu_signal #1: D3DKMTSignalSynchronizationObjectFromGpu2 "
          "BroadcastContextCount=%u BroadcastContextArray=[0x%X] "
          "ObjectCount=%u ObjectHandleArray=[0x%X] MonitoredFenceValueArray=[%llu] "
          "Flags=0x%X current=%llu nt=0x%08lX (calls %ld)\n",
          (unsigned)g_grec[1].args.BroadcastContextCount,
          (unsigned)g_grec[1].bctx0,
          g_grec[1].args.ObjectCount, (unsigned)g_grec[1].handle0,
          (unsigned long long)g_grec[1].value0, g_grec[1].args.Flags.Value,
          (unsigned long long)g_grec[1].current, (unsigned long)g_grec[1].nt,
          (long)g_grec_n);
   CHECK(g_grec_n == 3, "replay gpu: 3 primitive gpu signals recorded");
   /* A 的 274 与 B 的 355 断言只看到"放行"：Flags 取决于记账表里这根栅栏的残留
    * （前面几组用例的同地址栅栏可能留下更大的记账值），不固定为 0 */
   CHECK(g_grec[0].value0 == 274 && g_grec[0].nt == 0,
         "replay gpu: ctx A signal 274 accepted");
   CHECK(g_grec[0].args.BroadcastContextCount == 1 && g_grec[0].bctx0 == hctx_a,
         "replay gpu: BroadcastContextArray[0] is the signaling context");
   CHECK(g_grec[1].value0 == 228 && g_grec[1].current == 141 && g_grec[1].nt == 0,
         "replay gpu: ctx B signal 228 accepted at current 141");
   CHECK(g_grec[1].args.ObjectCount == 1 && g_grec[1].handle0 == f.fence.handle,
         "replay gpu: ObjectCount == 1, handle is the timeline");
   /* B 的 228 必带 AllowFenceRewind：本测试刚排过 274（记账值 >= 274），当前值
    * 141 小于 228（A 的 274 排在"等 228"后面，栅栏动不了） */
   CHECK(g_grec[1].args.Flags.Value == 0x4 &&
         g_grec[1].args.Flags.AllowFenceRewind == 1,
         "replay gpu: Flags == AllowFenceRewind only");
   CHECK(g_grec[2].value0 == 355 && g_grec[2].nt == 0,
         "replay gpu: ctx B signal 355 accepted");

   wt.base.finish(NULL, fs);

   { D3DKMT_DESTROYCONTEXT dc = { .hContext = hctx_a }; D3DKMTDestroyContext(&dc); }
   { D3DKMT_DESTROYCONTEXT dc = { .hContext = hctx_b }; D3DKMTDestroyContext(&dc); }
   { D3DKMT_DESTROYDEVICE dd = { .hDevice = hdev }; D3DKMTDestroyDevice(&dd); }
   { D3DKMT_CLOSEADAPTER ca = { .hAdapter = hadapter }; D3DKMTCloseAdapter(&ca); }
}

/*
 * 重放"带 AllowFenceRewind 的主机信号与已执行、未执行的排队值"（系统规则，只用 D3DKMT 直调）。
 *
 *   1) 上下文 A 排"发 274"（不等任何东西），等它执行完、CPU 映射读到 274；CPU 带
 *      AllowFenceRewind 发 228，读当前值。读到 228 说明系统会把已执行的值倒回；读到 274
 *      说明不会。同一状态再不带标志发 228 一次，记下返回码作对照。
 *   2) A 排"等另一根栅栏到 1、发 274"（274 未执行），CPU 带标志发 228，读当前值；再满足
 *      等待（另一根栅栏发 1），读最终值。
 *   3) A 排"等 228、发 274"（同一根栅栏，开发板一致性测试的形状），CPU 带标志发 228，
 *      读最终值。
 * 读数逐行打印（"rewind race:" 开头）；断言按电脑实测的系统规则写，规则变了即失败。
 */
static NTSTATUS
raw_cpu_signal(D3DKMT_HANDLE hdev, D3DKMT_HANDLE h, uint64_t value, bool rewind)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU a = {
      .hDevice = hdev, .ObjectCount = 1, .ObjectHandleArray = &h, .FenceValueArray = &value,
   };

   a.Flags.AllowFenceRewind = rewind ? 1 : 0;
   return D3DKMTSignalSynchronizationObjectFromCpu(&a);
}

static NTSTATUS
raw_gpu_signal(D3DKMT_HANDLE hctx, D3DKMT_HANDLE h, uint64_t value)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU a = {
      .hContext = hctx, .ObjectCount = 1, .ObjectHandleArray = &h,
      .MonitoredFenceValueArray = &value,
   };

   return D3DKMTSignalSynchronizationObjectFromGpu(&a);
}

static NTSTATUS
raw_gpu_wait(D3DKMT_HANDLE hctx, D3DKMT_HANDLE h, uint64_t value)
{
   D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMGPU a = {
      .hContext = hctx, .ObjectCount = 1, .ObjectHandleArray = &h,
      .MonitoredFenceValueArray = &value,
   };

   return D3DKMTWaitForSynchronizationObjectFromGpu(&a);
}

/* 轮询 CPU 映射直到读到 value，最多 timeout_ms；回最后读到的值 */
static uint64_t
poll_fence(const struct pan_wddm_fence *f, uint64_t value, DWORD timeout_ms)
{
   ULONGLONG t0 = GetTickCount64();
   uint64_t cur = pan_wddm_fence_read(f);

   while (cur != value && GetTickCount64() - t0 < timeout_ms) {
      Sleep(1);
      cur = pan_wddm_fence_read(f);
   }
   return cur;
}

/*
 * 经原语重放"已排队的值在主机信号受理之前执行"（真实内核，窗口用传输层的包装确定地
 * 造出来）：上下文排"等闸门、发 274"，主机经原语发 228。原语按记账带标志，并先登记
 * "栅栏到 274"的等待；包装在转交这次信号之前打开闸门、等 274 执行完，于是带标志的 228
 * 把已执行的 274 倒回。期望原语看到登记的事件已置位而当前值 228 小于 274，补发 274。
 * 对照：不打开闸门时只有一次信号，228 生效，闸门打开后 274 照常落下。
 */
static struct pan_wddm_xport g_race_xport;
static D3DKMT_HANDLE g_race_hdev, g_race_gate;
static const struct pan_wddm_fence *g_race_fence;
static bool g_race_armed;
static volatile LONG g_race_calls;
static uint64_t g_race_seen[4];
static uint32_t g_race_flags[4];

static NTSTATUS
race_signal_cpu(void *ctx, D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMCPU *args)
{
   LONG i = InterlockedIncrement(&g_race_calls) - 1;

   if (i < 4) {
      g_race_seen[i] = args->FenceValueArray[0];
      g_race_flags[i] = args->Flags.Value;
   }
   if (g_race_armed && args->Flags.AllowFenceRewind) {
      g_race_armed = false;
      raw_cpu_signal(g_race_hdev, g_race_gate, 1, false);
      poll_fence(g_race_fence, 274, 5000);
   }
   return pan_wddm_xport_kmt.signal_synchronization_object_from_cpu(ctx, args);
}

static void
test_replay_rewind_repair(D3DKMT_HANDLE hdev, D3DKMT_HANDLE hctx)
{
   struct pan_wddm_fence f = {0}, gate = {0};
   uint64_t cur;

   g_race_xport = pan_wddm_xport_kmt;
   g_race_xport.signal_synchronization_object_from_cpu = race_signal_cpu;
   g_rdev.xport = &g_race_xport;
   g_race_hdev = hdev;

   /* 4a) 窗口里执行：补发 */
   CHECK(pan_wddm_fence_create(&g_rdev.base, 141, &f) == 0 &&
         pan_wddm_fence_create(&g_rdev.base, 0, &gate) == 0,
         "rewind repair: create fence(141) and gate(0)");
   CHECK(raw_gpu_wait(hctx, gate.handle, 1) == 0 &&
         pan_wddm_fence_signal_from_gpu(&g_rdev.base, hctx, &f, 274) == 0,
         "rewind repair: queue wait gate>=1, primitive signal 274");
   g_race_gate = gate.handle;
   g_race_fence = &f;
   g_race_calls = 0;
   g_race_armed = true;
   CHECK(pan_wddm_fence_signal_from_cpu(&g_rdev.base, &f, 228) == 0,
         "rewind repair: primitive host signal 228 returns 0");
   cur = pan_wddm_fence_read(&f);
   printf("rewind repair: group 4a calls=%ld [0] value=%llu Flags=0x%X [1] value=%llu "
          "Flags=0x%X final=%llu\n", (long)g_race_calls,
          (unsigned long long)g_race_seen[0], g_race_flags[0],
          (unsigned long long)g_race_seen[1], g_race_flags[1], (unsigned long long)cur);
   CHECK(g_race_calls == 2 && g_race_seen[0] == 228 && g_race_flags[0] == 0x4 &&
         g_race_seen[1] == 274 && g_race_flags[1] == 0x0,
         "rewind repair: 228 with the flag, then 274 again without it");
   CHECK(cur == 274, "rewind repair: fence back at the executed 274");
   if (cur != 274)
      force_signal(hdev, f.handle, 274);
   pan_wddm_fence_destroy(&g_rdev.base, &f);
   pan_wddm_fence_destroy(&g_rdev.base, &gate);

   /* 4b) 窗口里没有执行：只发一次，274 在闸门打开后落下 */
   CHECK(pan_wddm_fence_create(&g_rdev.base, 141, &f) == 0 &&
         pan_wddm_fence_create(&g_rdev.base, 0, &gate) == 0,
         "rewind repair: create fence(141) and gate(0) again");
   CHECK(raw_gpu_wait(hctx, gate.handle, 1) == 0 &&
         pan_wddm_fence_signal_from_gpu(&g_rdev.base, hctx, &f, 274) == 0,
         "rewind repair: queue wait gate>=1, primitive signal 274 again");
   g_race_calls = 0;
   g_race_armed = false;
   CHECK(pan_wddm_fence_signal_from_cpu(&g_rdev.base, &f, 228) == 0 &&
         pan_wddm_fence_read(&f) == 228,
         "rewind repair: host signal 228 takes effect");
   raw_cpu_signal(hdev, gate.handle, 1, false);
   cur = poll_fence(&f, 274, 5000);
   printf("rewind repair: group 4b calls=%ld final=%llu\n", (long)g_race_calls,
          (unsigned long long)cur);
   CHECK(g_race_calls == 1 && cur == 274,
         "rewind repair: one signal, queued 274 lands after the gate");
   if (cur != 274)
      force_signal(hdev, f.handle, 274);
   pan_wddm_fence_destroy(&g_rdev.base, &f);
   pan_wddm_fence_destroy(&g_rdev.base, &gate);

   g_rdev.xport = &pan_wddm_xport_kmt;
}

/*
 * GPU 信号带不带 AllowFenceRewind 对"执行时栅栏已超过要发的值"的影响（系统规则）：
 * 上下文 A 先排"等闸门、发 10、发完成标志"，上下文 B 再排"发 11"并执行完；打开闸门，
 * 等 A 做完，读最终值。A 的 10 分别不带与带标志各做一次。
 */
static NTSTATUS
raw_gpu2_signal(D3DKMT_HANDLE hctx, D3DKMT_HANDLE h, uint64_t value, bool rewind)
{
   D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU2 a = {0};

   a.ObjectCount = 1;
   a.ObjectHandleArray = &h;
   a.Flags.AllowFenceRewind = rewind ? 1 : 0;
   a.BroadcastContextCount = 1;
   a.BroadcastContextArray = &hctx;
   a.MonitoredFenceValueArray = &value;
   return D3DKMTSignalSynchronizationObjectFromGpu2(&a);
}

static void
test_replay_gpu_rewind_order(D3DKMT_HANDLE hdev, D3DKMT_HANDLE hctx_a)
{
   D3DKMT_CREATECONTEXTVIRTUAL cb = { .hDevice = hdev, .ClientHint = D3DKMT_CLIENTHINT_VULKAN };
   struct pan_wddm_fence f = {0}, gate = {0}, done = {0};
   uint64_t final_value[2] = {0, 0};

   if (D3DKMTCreateContextVirtual(&cb) != 0) {
      printf("%-52s %s\n", "gpu rewind order", "SKIP (no second context)");
      return;
   }
   for (int rewind = 0; rewind < 2; rewind++) {
      NTSTATUS nt_a, nt_b;
      uint64_t mid;

      CHECK(pan_wddm_fence_create(&g_rdev.base, 0, &f) == 0 &&
            pan_wddm_fence_create(&g_rdev.base, 0, &gate) == 0 &&
            pan_wddm_fence_create(&g_rdev.base, 0, &done) == 0,
            "gpu rewind order: create fence, gate, done");
      nt_a = raw_gpu_wait(hctx_a, gate.handle, 1);
      nt_a |= raw_gpu2_signal(hctx_a, f.handle, 10, rewind != 0);
      nt_a |= raw_gpu_signal(hctx_a, done.handle, 1);
      nt_b = raw_gpu_signal(cb.hContext, f.handle, 11);
      mid = poll_fence(&f, 11, 5000);
      raw_cpu_signal(hdev, gate.handle, 1, false);
      poll_fence(&done, 1, 5000);
      final_value[rewind] = pan_wddm_fence_read(&f);
      printf("gpu rewind order: A signal 10 Flags=0x%X queued first, B signal 11 executed "
             "(current %llu), A released: final=%llu (nt_a=0x%08lX nt_b=0x%08lX)\n",
             rewind ? 0x4u : 0x0u, (unsigned long long)mid,
             (unsigned long long)final_value[rewind], (unsigned long)nt_a,
             (unsigned long)nt_b);
      CHECK(nt_a == 0 && nt_b == 0 && mid == 11 && pan_wddm_fence_read(&done) == 1,
            "gpu rewind order: both contexts ran");
      CHECK(final_value[rewind] == (rewind ? 10u : 11u),
            rewind ? "gpu rewind order: with the flag the late 10 rewinds 11"
                   : "gpu rewind order: without the flag the larger 11 stays");
      pan_wddm_fence_destroy(&g_rdev.base, &f);
      pan_wddm_fence_destroy(&g_rdev.base, &gate);
      pan_wddm_fence_destroy(&g_rdev.base, &done);
   }
   { D3DKMT_DESTROYCONTEXT dc = { .hContext = cb.hContext }; D3DKMTDestroyContext(&dc); }
}

static void
test_replay_rewind_race(const D3DKMT_ADAPTERINFO *info, ULONG n)
{
   D3DKMT_HANDLE hadapter = 0, hdev = 0, hctx = 0;
   struct pan_wddm_fence f = {0}, x = {0};
   uint64_t cur, cur_after;
   NTSTATUS nt, nt2;

   if (open_context_adapter(info, n, &hadapter, &hdev, &hctx) != 0) {
      printf("%-52s %s\n", "replay rewind race", "SKIP (no adapter accepts a context)");
      return;
   }
   memset(&g_rdev, 0, sizeof(g_rdev));
   g_rdev.xport = &pan_wddm_xport_kmt;
   g_rdev.hAdapter = hadapter;
   g_rdev.hDevice = hdev;

   /* 1) 已执行的 274 */
   CHECK(pan_wddm_fence_create(&g_rdev.base, 141, &f) == 0, "rewind race: create fence(141)");
   nt = raw_gpu_signal(hctx, f.handle, 274);
   cur = poll_fence(&f, 274, 5000);
   printf("rewind race: group 1 gpu_signal 274 nt=0x%08lX executed current=%llu\n",
          (unsigned long)nt, (unsigned long long)cur);
   CHECK(nt == 0 && cur == 274, "rewind race: group 1 signal 274 executed");
   nt2 = raw_cpu_signal(hdev, f.handle, 228, false);
   cur_after = pan_wddm_fence_read(&f);
   printf("rewind race: group 1 cpu_signal 228 Flags=0x0 nt=0x%08lX current=%llu\n",
          (unsigned long)nt2, (unsigned long long)cur_after);
   CHECK(nt2 == (NTSTATUS)0xC000000D && cur_after == 274,
         "rewind race: group 1 without the flag 228 is refused");
   nt = raw_cpu_signal(hdev, f.handle, 228, true);
   cur = pan_wddm_fence_read(&f);
   printf("rewind race: group 1 cpu_signal 228 Flags=0x4 nt=0x%08lX current=%llu\n",
          (unsigned long)nt, (unsigned long long)cur);
   CHECK(nt == 0 && cur == 228,
         "rewind race: group 1 executed 274 is rewound to 228");
   pan_wddm_fence_destroy(&g_rdev.base, &f);

   /* 2) 未执行的 274（等另一根栅栏） */
   CHECK(pan_wddm_fence_create(&g_rdev.base, 141, &f) == 0 &&
         pan_wddm_fence_create(&g_rdev.base, 0, &x) == 0,
         "rewind race: create fence(141) and gate(0)");
   nt = raw_gpu_wait(hctx, x.handle, 1);
   nt2 = raw_gpu_signal(hctx, f.handle, 274);
   CHECK(nt == 0 && nt2 == 0, "rewind race: group 2 queue wait gate>=1, signal 274");
   nt = raw_cpu_signal(hdev, f.handle, 228, true);
   cur = pan_wddm_fence_read(&f);
   nt2 = raw_cpu_signal(hdev, x.handle, 1, false);
   cur_after = poll_fence(&f, 274, 5000);
   printf("rewind race: group 2 cpu_signal 228 Flags=0x4 nt=0x%08lX current=%llu; "
          "gate released nt=0x%08lX final=%llu\n", (unsigned long)nt,
          (unsigned long long)cur, (unsigned long)nt2, (unsigned long long)cur_after);
   CHECK(nt == 0 && cur == 228 && cur_after == 274,
         "rewind race: group 2 228 accepted, queued 274 lands later");
   if (cur_after != 274)
      force_signal(hdev, f.handle, 274);
   pan_wddm_fence_destroy(&g_rdev.base, &f);
   pan_wddm_fence_destroy(&g_rdev.base, &x);

   /* 3) 等 228、发 274（同一根栅栏） */
   CHECK(pan_wddm_fence_create(&g_rdev.base, 141, &f) == 0, "rewind race: create fence(141)");
   nt = raw_gpu_wait(hctx, f.handle, 228);
   nt2 = raw_gpu_signal(hctx, f.handle, 274);
   CHECK(nt == 0 && nt2 == 0, "rewind race: group 3 queue wait 228, signal 274");
   nt = raw_cpu_signal(hdev, f.handle, 228, true);
   cur_after = poll_fence(&f, 274, 5000);
   printf("rewind race: group 3 cpu_signal 228 Flags=0x4 nt=0x%08lX final=%llu\n",
          (unsigned long)nt, (unsigned long long)cur_after);
   CHECK(nt == 0 && cur_after == 274, "rewind race: group 3 wait released, 274 lands");
   if (cur_after != 274)
      force_signal(hdev, f.handle, 274);
   pan_wddm_fence_destroy(&g_rdev.base, &f);

   test_replay_rewind_repair(hdev, hctx);
   test_replay_gpu_rewind_order(hdev, hctx);

   { D3DKMT_DESTROYCONTEXT dc = { .hContext = hctx }; D3DKMTDestroyContext(&dc); }
   { D3DKMT_DESTROYDEVICE dd = { .hDevice = hdev }; D3DKMTDestroyDevice(&dd); }
   { D3DKMT_CLOSEADAPTER ca = { .hAdapter = hadapter }; D3DKMTCloseAdapter(&ca); }
}

int main(void) {
   typedef NTSTATUS (APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);   /* gdi32.lib 没有它，运行时取址 */
   PFN_EnumAdapters3 pEnum = (PFN_EnumAdapters3)(void *)GetProcAddress(GetModuleHandleW(L"gdi32.dll"), "D3DKMTEnumAdapters3");
   D3DKMT_ADAPTERINFO Info[8];
   D3DKMT_ENUMADAPTERS3 Ea = { .NumAdapters = 8, .pAdapters = Info };
   D3DKMT_HANDLE hAdapter = 0;
   struct vk_wddm_sync_type wt;
   struct vk_wddm_sync ws;
   struct vk_sync_wait w;
   uint64_t v = 0;
   NTSTATUS nt;
   ULONG i;

   assert(pEnum != NULL && pEnum(&Ea) == 0);
   for (i = 0; i < Ea.NumAdapters && hAdapter == 0; i++) {
      D3DKMT_OPENADAPTERFROMLUID O = { .AdapterLuid = Info[i].AdapterLuid };
      if (D3DKMTOpenAdapterFromLuid(&O) == 0)
         hAdapter = O.hAdapter;
   }
   D3DKMT_CREATEDEVICE Cd = { .hAdapter = hAdapter };
   nt = D3DKMTCreateDevice(&Cd);
   printf("adapter=%u hdevice=0x%X nt=%08lX\n", hAdapter, Cd.hDevice, (unsigned long)nt);
   CHECK(nt == 0 && Cd.hDevice != 0, "create_device");

   /* 自建 KMT 传输的设备：fence 原语经它取传输表与 hDevice */
   memset(&g_wdev, 0, sizeof(g_wdev));
   g_wdev.xport = &pan_wddm_xport_kmt;
   g_wdev.xctx = NULL;
   g_wdev.hAdapter = hAdapter;
   g_wdev.hDevice = Cd.hDevice;

   wt = vk_wddm_sync_get_type(get_kmod_dev);                       /* 时间线类型工厂 */
   ws.base.type = &wt.base;
   ws.base.flags = VK_SYNC_IS_TIMELINE;
   CHECK(wt.base.init(NULL, &ws.base, 0) == VK_SUCCESS, "init(0)");   /* device=NULL：ops 不解引用它 */
   CHECK(wt.base.signal(NULL, &ws.base, 1) == VK_SUCCESS, "signal(1)");
   CHECK(wt.base.get_value(NULL, &ws.base, &v) == VK_SUCCESS && v == 1, "get_value == 1");
   w = (struct vk_sync_wait){ .sync = &ws.base, .wait_value = 1 };
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, 0) == VK_SUCCESS, "wait_many(ALL,1) immediate");
   w.wait_value = 2;
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, os_time_get_nano() + 100000000ll) == VK_TIMEOUT,
         "wait_many(ALL,2,100ms) == VK_TIMEOUT");

   /* 把 fence 信号到 UINT64_MAX = dxgkrnl TDR 饱和值（板上 TDR 时由内核置上，
    * 这里 CPU 侧复现同样的值）。此后 get_value / wait_many 一律 DEVICE_LOST——
    * 包括值 1 这种"快路径本该立即满足"的等待，和 OS_TIMEOUT_INFINITE（内部
    * 时间线在 gpu_queue.c 的用法）：饱和值是设备丢失而不是已满足，否则
    * INFINITE 等待会被立即"满足"或永久挂死 */
   CHECK(wt.base.signal(NULL, &ws.base, UINT64_MAX) == VK_SUCCESS, "signal(UINT64_MAX)");
   CHECK(wt.base.get_value(NULL, &ws.base, &v) == VK_ERROR_DEVICE_LOST && v == UINT64_MAX,
         "get_value == UINT64_MAX -> DEVICE_LOST");
   w.wait_value = 1;
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, 0) == VK_ERROR_DEVICE_LOST,
         "wait_many(ALL,1) saturated -> DEVICE_LOST");
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, OS_TIMEOUT_INFINITE) == VK_ERROR_DEVICE_LOST,
         "wait_many(ALL,1,INFINITE) saturated -> DEVICE_LOST");
   w.wait_value = UINT64_MAX;
   CHECK(wt.base.wait_many(NULL, 1, &w, 0, os_time_get_nano() + 100000000ll) == VK_ERROR_DEVICE_LOST,
         "wait_many(ALL,UINT64_MAX,100ms) -> DEVICE_LOST");
   wt.base.finish(NULL, &ws.base);

   /* 时间线取值与顺序的两组 */
   CHECK(wt.base.init(NULL, &ws.base, 0) == VK_SUCCESS, "init timeline for CTS values");
   test_cts_values(&wt, &ws);
   wt.base.finish(NULL, &ws.base);
   test_wait_before_signal(&wt, &ws);
   wt.base.finish(NULL, &ws.base);

   test_replay_host_signal(Info, Ea.NumAdapters);
   test_replay_gpu_signal(Info, Ea.NumAdapters);
   test_replay_rewind_race(Info, Ea.NumAdapters);

   CHECK(g_fail == 0, "RESULT");

   { D3DKMT_DESTROYDEVICE Dd = { .hDevice = Cd.hDevice }; D3DKMTDestroyDevice(&Dd); }
   { D3DKMT_CLOSEADAPTER Ca = { .hAdapter = hAdapter }; D3DKMTCloseAdapter(&Ca); }
   return g_fail == 0 ? 0 : 1;
}
