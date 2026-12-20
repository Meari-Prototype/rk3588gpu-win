/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_hang.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -hang 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具、d3d12probe_pso.h、d3d12probe_cmd.h 与
 * d3d12probe_compute.h 之后包含一次，不单独编译：用那里的建设备与计时（d12p_create12、d12p_ticks、d12p_us_since）、
 * 缓冲与队列（d12p_buffer_create、d12p_queue_create）、资源状态转换与 UAV 视图
 * （d12p_compute_transition、d12p_compute_uav）、根签名与计算管线状态（d12p_pso_open_rs、
 * d12p_pso_open_cs、d12p_pso_bind_desc）、执行与等待（d12p_cmd_execute_wait）与判定计数
 * （g_pass、g_fail）。着色器取自同目录生成的 d3d12probe_hang_dxil.h（HLSL 在 hlsl\）。
 *
 * 用途：在开发板上让一个死循环的计算着色器把 GPU 卡住，照内核的作业超时走到设备移除，
 * 再从 API 一侧读出移除原因、栅栏值与 DRED 的面包屑，释放全部对象后重建设备跑一次小计算，
 * 证明整卡复位之后还能继续用。电脑上只跑 -dry：派发有界的循环（4096 次），核对回读值；
 * 加 -remove 时再由应用经 ID3D12Device5::RemoveDevice 移除设备，核对运行时交出的面包屑节点。
 *
 * 步骤与判据（每个目标适配器每步一行 D12P-HANG a<n> step=<名> PASS|FAIL|INFO <详情>）：
 *   dred_settings        建设备之前经 D3D12GetDebugInterface 取 DRED 设置接口，把自动面包屑
 *                        与页错误都设成 D3D12_DRED_ENABLEMENT_FORCED_ON；取到即 PASS，打印 hr。
 *   device               按 1_0_CORE 建设备（与 -queue 相同）；S_OK 即 PASS。
 *   existing_heaps       CheckFeatureSupport 查 D3D12_FEATURE_EXISTING_HEAPS，打印 hr 与
 *                        supported。运行时的自动面包屑要建在设备移除之后仍保留的堆上，
 *                        这一项即它能否走这条路径；INFO，不计入。
 *   wbi_support          CheckFeatureSupport 查 D3D12_FEATURE_D3D12_OPTIONS3，打印 hr 与
 *                        WriteBufferImmediateSupportFlags 的位（命令列表类型各一位）；INFO，不计入。
 *   open_existing_heap   QueryInterface 取 ID3D12Device3，VirtualAlloc 64 KiB 之后调
 *                        OpenExistingHeapFromAddress 建堆；成功时打印堆的大小、Type、
 *                        CPUPageProperty、MemoryPoolPreference 与 Flags，随后释放堆并
 *                        VirtualFree；INFO，不计入。
 *   hang_submit          建 4 字节的默认堆 UAV 缓冲，经上传缓冲把初值写成 0x12345678；在计算
 *                        队列上提交一张名叫 d12p_hang_list 的列表：拷进缓冲、缓冲从 COPY_DEST
 *                        转到 UNORDERED_ACCESS、派发 1 组；-dry 时再转 COPY_SOURCE 并拷进回读
 *                        缓冲。另录好、关好第二张列表（一次 CopyBufferRegion）留给
 *                        submit_after_removed。执行后 Signal 栅栏到 1；各调用不失败即 PASS。
 *   fence_wait           等栅栏的完成事件，上限是 -hang 的超时（1000～60000 ms，缺省 10000）；
 *                        限时内返回且 -dry 时完成值为 1、板上不小于 1 即 PASS。板上这时读到的
 *                        值只打印（saturated=1 表示已是 0xFFFFFFFFFFFFFFFF）：硬件调度下系统
 *                        可能先按完成处理排在挂死提交之后的 Signal、随后才置设备移除，完成事件
 *                        到达时栅栏是 1；判"移除之后栅栏饱和"在下一步。
 *   fence_after_removed  只板上：每 10 ms 取一次 GetDeviceRemovedReason，直到不是 S_OK 或等满
 *                        min(超时, 30000 ms)，再读一次栅栏。设备已移除且栅栏为
 *                        0xFFFFFFFFFFFFFFFF 即 PASS（D3D12 的约定：设备移除之后
 *                        GetCompletedValue 回 UINT64_MAX）；打印移除原因、等了多久、上一步
 *                        读到的值与这一步的值。-dry 时 INFO skipped=dry。
 *   dry_value            只 -dry：从回读缓冲读 u[0]，与探针按同一条线性同余式在 C 里算出的
 *                        值比较（bound 4096、mask 0、初值 0x12345678 → 0x6E7CA678）即 PASS。
 *   remove_device        只 -remove（与 -dry 同用）：读回 u[0] 之后 QueryInterface 取
 *                        ID3D12Device5 并调 RemoveDevice，使设备进入移除状态、运行时交出
 *                        DRED 输出；QueryInterface 成功即 PASS。
 *   removed_reason       GetDeviceRemovedReason：-dry 时要 S_OK；板上要 0x887A0005、
 *                        0x887A0006、0x887A0007 之一，打印名字。-remove 时 RemoveDevice 的
 *                        说明页没有写之后的移除原因，只写 INFO、不计入。
 *   breadcrumbs          从设备取 ID3D12DeviceRemovedExtendedData 并取自动面包屑的输出。
 *                        先把链表里的每个节点原样打印一行 D12P-HANG a<n> node=<序号> ...
 *                        （命令列表与队列的 A、W 两种名字，为空写 (null)；两个接口指针是否
 *                        为空；BreadcrumbCount；pLastBreadcrumbValue 是否为空与其值；历史的
 *                        前 8 项；last 处的操作码；是否是本组的列表），再按 A 或 W 名字
 *                        d12p_hang_list 找节点，打印节点数、BreadcrumbCount、
 *                        *pLastBreadcrumbValue 与该下标处的操作码。板上要求 S_OK、找到节点、
 *                        last >= 1、last < count 且 pCommandHistory[last] 是 DISPATCH（6），
 *                        即最后完成的一项落在死循环派发之前；-dry 时设备没有移除，要求回
 *                        DXGI_ERROR_NOT_CURRENTLY_AVAILABLE（0x887A0022）；-remove 时设备已由
 *                        应用移除，要求 S_OK；运行时只为检测到移除时仍未完成的 GPU 工作串
 *                        节点，此时列表已执行完，可能没有节点，节点数、found、count 与 last
 *                        只打印、不判定。
 *   page_fault           GetPageFaultAllocationOutput，打印 hr 与地址；INFO，不计入。
 *   submit_after_removed 只板上：对旧队列交第二张列表两次，再取一次移除原因，打印进程仍在与
 *                        原因；INFO，不计入。-dry 时 INFO skipped=dry。
 *   release              按相反次序释放全部对象，打印设备最后一次 Release 的返回值；返回 0
 *                        即 PASS。
 *   recover              在同一适配器上新建设备，计算着色器把 1024 个 uint 写成 i * 3 + 1，
 *                        读回逐个比对；全部相符即 PASS，不符时写第一个不符的下标、期望与实际。
 *
 * 保护（电脑上的硬件适配器是别家显卡，派发死循环会让本机显卡复位）：
 *   - -warp 而不带 -dry：整组一行 D12P-HANG a<n> SKIP reason=warp_needs_dry，不建设备。
 *   - 硬件适配器而不带 -dry：建设备之后查进程里有没有装载本项目的 D3D12 用户态驱动
 *     （rk3588gpu_umd12.dll，D3D12 运行时装 UserModeDriverName 的第 4 项）；没有时释放设备，
 *     一行 D12P-HANG a<n> SKIP reason=not_this_driver，不派发。
 *   因此不带 -dry 的 -hang 只能在开发板上跑，且要在软件调度下、单独的时段运行：设备移除
 *   按整卡复位处理，复位前打开的上下文全部失效，桌面会短暂黑屏并重画。
 *   上面三步诊断（existing_heaps、wbi_support、open_existing_heap）不改任何状态，失败只写进
 *   本行，-dry 与板上都运行。
 *
 * 看门狗：一个线程等“超时 + 60000 ms”，到时写 D12P-HANG WATCHDOG step=<当前步>
 * elapsed_ms=<n> 与 RESULT pass=? fail=? exit=4，再 TerminateProcess(GetCurrentProcess(), 4)，
 * 与 d3d11probe 的 -hang 相同，不跑 DLL 卸载。步骤卡在驱动里时这份输出是唯一的进展。
 *
 * 离屏，不建窗口、不绘制屏幕内容。组末的 RESULT 行由 main 打印；退出码 0 = 全部通过，
 * 1 = 有失败，4 = 看门狗（看门狗自己写出 RESULT 行后终止进程）。
 */
#ifndef D12PROBE_HANG_H
#define D12PROBE_HANG_H

#include "d3d12probe_hang_dxil.h"

/* -hang 超时的缺省值、允许范围与 g_hang_ms 一起定义在 d3d12probe.c（参数解析在那里），
 * 本文件只读 g_hang_ms。 */
/* 看门狗在超时之后再等的余量：够内核走完整的 TDR 与整卡复位 */
#define D12P_HANG_WATCHDOG_EXTRA_MS 60000u
/* fence_after_removed 等设备移除的上限与轮询间隔。上限取 min(超时, 30000)：
 * fence_wait 最多等一个超时，两步合计不超过看门狗的"超时 + 60000 ms"。 */
#define D12P_HANG_REMOVED_WAIT_MAX_MS 30000u
#define D12P_HANG_REMOVED_POLL_MS 10u
/* 死循环的循环次数：板上一直跑，-dry 时有界 */
#define D12P_HANG_BOARD_BOUND 0xffffffffu
#define D12P_HANG_DRY_BOUND 4096u
/* 下标掩码。0 表示每次都落在 u[0]，缓冲只需 4 字节 */
#define D12P_HANG_MASK 0u
/* 缓冲初值与线性同余式的两个常数（与 hang_cs.hlsl 相同） */
#define D12P_HANG_SEED 0x12345678u
/* 恢复一步的元素数、每组线程数与派发组数 */
#define D12P_HANG_FILL_COUNT 1024u
#define D12P_HANG_FILL_GROUP 64u
#define D12P_HANG_FILL_GROUPS (D12P_HANG_FILL_COUNT / D12P_HANG_FILL_GROUP)
/* 板上的 D3D12 用户态驱动：D3D12 运行时装 UserModeDriverName 的第 4 项 */
#define D12P_HANG_UMD_NAME L"rk3588gpu_umd12.dll"
/* open_existing_heap 一步交给 OpenExistingHeapFromAddress 的已有系统内存：64 KiB，一页的整数倍 */
#define D12P_HANG_EXISTING_BYTES 65536u

/* 按名字取本组的着色器容器 */
static const struct d12p_pso_dxil *
d12p_hang_find(const char *name)
{
   for (unsigned i = 0; i < d12p_hang_dxil_count; i++)
      if (strcmp(d12p_hang_dxil_table[i].name, name) == 0)
         return &d12p_hang_dxil_table[i];
   return NULL;
}

/* 恢复一步的期望值：u[i] = i * 3 + 1 */
static UINT32
d12p_hang_fill_want(UINT64 i)
{
   return (UINT32)i * 3u + 1u;
}

/* -dry 的 u[0]：初值经同一条线性同余式迭代 steps 次（32 位回绕） */
static UINT32
d12p_hang_lcg(UINT32 seed, unsigned steps)
{
   UINT32 x = seed;

   for (unsigned i = 0; i < steps; i++)
      x = x * 1664525u + 1013904223u;
   return x;
}

/* 移除原因的输出名：设备移除的三个码各一个名字，其余写 other（S_OK 写 ok） */
static const char *
d12p_hang_removed_name(HRESULT hr)
{
   switch ((unsigned long)hr) {
   case 0x00000000ul:
      return "ok";
   case 0x887a0005ul:
      return "device_removed";
   case 0x887a0006ul:
      return "device_hung";
   case 0x887a0007ul:
      return "device_reset";
   default:
      return "other";
   }
}

/* 一步的结果行。pass 为 1 写 PASS 并计数，0 写 FAIL 并计数，-1 写 INFO 不计数，
 * -2 写 INFO（跳过的步骤，详情里写 skipped=）。 */
static void
d12p_hang_result(unsigned idx, const char *step, int pass, const char *detail)
{
   const char *verdict = pass > 0 ? "PASS" : (pass == 0 ? "FAIL" : "INFO");

   printf("D12P-HANG a%u step=%s %s", idx, step, verdict);
   if (detail != NULL && detail[0] != '\0')
      printf(" %s", detail);
   printf("\n");
   if (pass > 0)
      g_pass++;
   else if (pass == 0)
      g_fail++;
}

/* ---- 面包屑节点 ------------------------------------------------------------ */

/* 探针给第一张列表起的名字。SetName 只收宽字符（um\d3d12.h 中
 * ID3D12Object::SetName 的参数是 LPCWSTR Name），节点里另有 A 名字一项，匹配时 A、W 两种名字都比较 */
#define D12P_HANG_LIST_NAME_A "d12p_hang_list"
#define D12P_HANG_LIST_NAME_W L"d12p_hang_list"
/* 每节点打印的历史项数与名字的字符数上限：探针的列表只有几项，名字只用于辨认 */
#define D12P_HANG_HISTORY_SHOWN 8u
#define D12P_HANG_NAME_SHOWN 64u

/* 把节点里的名字写成一个可打印的 ASCII 词：空指针写 (null)，非 ASCII 与空白、控制字符写 '?'，
 * 超过 D12P_HANG_NAME_SHOWN 个字符时截断并以 "..." 结尾。经 ssh 传回的输出只保证 ASCII 可读。 */
static void
d12p_hang_name_a(const char *s, char *buf, size_t bufsz)
{
   size_t n = 0;

   if (s == NULL) {
      snprintf(buf, bufsz, "(null)");
      return;
   }
   for (; s[n] != '\0' && n < D12P_HANG_NAME_SHOWN && n + 4 < bufsz; n++) {
      const unsigned char c = (unsigned char)s[n];
      buf[n] = (c > 0x20 && c < 0x7f) ? (char)c : '?';
   }
   buf[n] = '\0';
   if (s[n] != '\0')
      snprintf(buf + n, bufsz - n, "...");
}

static void
d12p_hang_name_w(const wchar_t *s, char *buf, size_t bufsz)
{
   size_t n = 0;

   if (s == NULL) {
      snprintf(buf, bufsz, "(null)");
      return;
   }
   for (; s[n] != L'\0' && n < D12P_HANG_NAME_SHOWN && n + 4 < bufsz; n++) {
      const unsigned c = (unsigned)s[n];
      buf[n] = (c > 0x20 && c < 0x7f) ? (char)c : '?';
   }
   buf[n] = '\0';
   if (s[n] != L'\0')
      snprintf(buf + n, bufsz - n, "...");
}

/* 节点是不是探针的 d12p_hang_list：A 名字与 W 名字任一相等即是 */
static int
d12p_hang_node_is_list(const D3D12_AUTO_BREADCRUMB_NODE *node)
{
   if (node->pCommandListDebugNameA != NULL && strcmp(node->pCommandListDebugNameA, D12P_HANG_LIST_NAME_A) == 0)
      return 1;
   if (node->pCommandListDebugNameW != NULL && wcscmp(node->pCommandListDebugNameW, D12P_HANG_LIST_NAME_W) == 0)
      return 1;
   return 0;
}

/* 把运行时交出的一个节点原样打印成一行 D12P-HANG a<n> node=<序号> ...：
 * 四个名字、两个接口指针是否为空、BreadcrumbCount、pLastBreadcrumbValue 是否为空与其值、
 * 历史的前 D12P_HANG_HISTORY_SHOWN 项，以及 last 处的操作码（last 不小于 count 或没有历史时写 -1）。 */
static void
d12p_hang_print_node(unsigned idx, unsigned ni, const D3D12_AUTO_BREADCRUMB_NODE *node)
{
   char la[D12P_HANG_NAME_SHOWN + 8], lw[D12P_HANG_NAME_SHOWN + 8];
   char qa[D12P_HANG_NAME_SHOWN + 8], qw[D12P_HANG_NAME_SHOWN + 8];
   char hist[D12P_HANG_HISTORY_SHOWN * 12 + 8];
   const UINT32 count = node->BreadcrumbCount;
   const int has_last = node->pLastBreadcrumbValue != NULL;
   const UINT32 last = has_last ? node->pLastBreadcrumbValue[0] : 0u;
   int op_at_last = -1;
   size_t pos = 0;

   d12p_hang_name_a(node->pCommandListDebugNameA, la, sizeof(la));
   d12p_hang_name_w(node->pCommandListDebugNameW, lw, sizeof(lw));
   d12p_hang_name_a(node->pCommandQueueDebugNameA, qa, sizeof(qa));
   d12p_hang_name_w(node->pCommandQueueDebugNameW, qw, sizeof(qw));

   hist[0] = '\0';
   if (node->pCommandHistory == NULL) {
      snprintf(hist, sizeof(hist), "(null)");
   } else if (count == 0) {
      snprintf(hist, sizeof(hist), "(empty)");
   } else {
      for (UINT32 i = 0; i < count && i < D12P_HANG_HISTORY_SHOWN; i++) {
         const int w = snprintf(hist + pos, sizeof(hist) - pos, "%s%d", i == 0 ? "" : ",",
                                (int)node->pCommandHistory[i]);
         if (w < 0 || (size_t)w >= sizeof(hist) - pos)
            break;
         pos += (size_t)w;
      }
      if (count > D12P_HANG_HISTORY_SHOWN && pos + 4 < sizeof(hist))
         snprintf(hist + pos, sizeof(hist) - pos, ",...");
   }
   if (node->pCommandHistory != NULL && has_last && last < count)
      op_at_last = (int)node->pCommandHistory[last];

   printf("D12P-HANG a%u node=%u list_a=%s list_w=%s queue_a=%s queue_w=%s list_ptr=%d queue_ptr=%d count=%u "
          "last_ptr=%d last=%u history=%s op_at_last=%d match=%d\n",
          idx, ni, la, lw, qa, qw, node->pCommandList != NULL ? 1 : 0, node->pCommandQueue != NULL ? 1 : 0,
          (unsigned)count, has_last ? 1 : 0, (unsigned)last, hist, op_at_last, d12p_hang_node_is_list(node));
}

/* ---- 看门狗 ---------------------------------------------------------------- */

typedef struct D12P_HANG_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_HANG_WD;

/* 组开始的时刻与当前步：看门狗到时把这两项写进自己的行，卡住时据此定位 */
static unsigned long long g_hang_t0;
static const char *volatile g_hang_step = "start";

static DWORD WINAPI
d12p_hang_watchdog(LPVOID arg)
{
   D12P_HANG_WD *wd = (D12P_HANG_WD *)arg;

   if (WaitForSingleObject(wd->stop, (DWORD)(g_hang_ms + D12P_HANG_WATCHDOG_EXTRA_MS)) == WAIT_TIMEOUT) {
      printf("D12P-HANG WATCHDOG step=%s elapsed_ms=%llu\n", g_hang_step, d12p_us_since(g_hang_t0) / 1000ull);
      printf("RESULT pass=? fail=? exit=4\n");
      /* 主线程可能卡在用户态驱动里：不跑 DLL 卸载与 atexit，与 d3d11probe 的 -hang 相同 */
      TerminateProcess(GetCurrentProcess(), 4);
   }
   return 0;
}

/* 起看门狗。返回 1 = 已在跑；起不来时写一行 SKIP，本适配器不派发（没有看门狗时不冒险） */
static int
d12p_hang_watchdog_start(D12P_HANG_WD *wd, unsigned idx)
{
   memset(wd, 0, sizeof(*wd));
   g_hang_t0 = d12p_ticks();
   g_hang_step = "start";
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL) {
      printf("D12P-HANG a%u SKIP reason=no_watchdog\n", idx);
      return 0;
   }
   wd->thread = CreateThread(NULL, 0, d12p_hang_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      printf("D12P-HANG a%u SKIP reason=no_watchdog\n", idx);
      return 0;
   }
   return 1;
}

/* 停看门狗：置停止事件再等线程退出，之后关掉两个句柄 */
static void
d12p_hang_watchdog_stop(D12P_HANG_WD *wd)
{
   if (wd->stop != NULL)
      SetEvent(wd->stop);
   if (wd->thread != NULL) {
      WaitForSingleObject(wd->thread, 1000);
      CloseHandle(wd->thread);
   }
   if (wd->stop != NULL)
      CloseHandle(wd->stop);
   memset(wd, 0, sizeof(*wd));
}

/* ---- 对象与释放 ------------------------------------------------------------- */

/* 一组 -hang 用到、与第一台设备同寿命的对象。device 放在最后，release 时最后释放 */
typedef struct D12P_HANG_OBJ {
   ID3D12RootSignature *rs;
   ID3D12PipelineState *pso;
   ID3D12DescriptorHeap *heap;
   ID3D12Resource *uav;
   ID3D12Resource *up;
   ID3D12Resource *rb;
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
   ID3D12GraphicsCommandList *list2;
   ID3D12Fence *fence;
   HANDLE event;
   ID3D12Device *dev;
} D12P_HANG_OBJ;

/* 按相反次序释放全部对象，返回设备最后一次 Release 的返回值（没有设备时为 0） */
static unsigned long
d12p_hang_release(D12P_HANG_OBJ *o)
{
   unsigned long refs = 0;

   if (o->list2 != NULL)
      o->list2->lpVtbl->Release(o->list2);
   if (o->list != NULL)
      o->list->lpVtbl->Release(o->list);
   if (o->alloc != NULL)
      o->alloc->lpVtbl->Release(o->alloc);
   if (o->queue != NULL)
      o->queue->lpVtbl->Release(o->queue);
   if (o->rb != NULL)
      o->rb->lpVtbl->Release(o->rb);
   if (o->up != NULL)
      o->up->lpVtbl->Release(o->up);
   if (o->uav != NULL)
      o->uav->lpVtbl->Release(o->uav);
   if (o->pso != NULL)
      o->pso->lpVtbl->Release(o->pso);
   if (o->rs != NULL)
      o->rs->lpVtbl->Release(o->rs);
   if (o->heap != NULL)
      o->heap->lpVtbl->Release(o->heap);
   if (o->fence != NULL)
      o->fence->lpVtbl->Release(o->fence);
   if (o->event != NULL)
      CloseHandle(o->event);
   if (o->dev != NULL)
      refs = (unsigned long)o->dev->lpVtbl->Release(o->dev);
   memset(o, 0, sizeof(*o));
   return refs;
}

/* -hang 的根签名：1.1 版，根常量 b0 两个双字，u0 一项 UAV 描述符表。
 * 死循环着色器按根常量取 bound 与 mask，按表里的结构化 UAV 做读改写。 */
static HRESULT
d12p_hang_open_rs(ID3D12Device *dev, ID3D12RootSignature **rs, const char **stage)
{
   D3D12_DESCRIPTOR_RANGE1 range;
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   range.RegisterSpace = 0;
   range.Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(params, 0, sizeof(params));
   params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   params[0].Constants.ShaderRegister = 0;
   params[0].Constants.RegisterSpace = 0;
   params[0].Constants.Num32BitValues = 2;
   params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   params[1].DescriptorTable.NumDescriptorRanges = 1;
   params[1].DescriptorTable.pDescriptorRanges = &range;
   params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
   ver.Desc_1_1.NumParameters = 2;
   ver.Desc_1_1.pParameters = params;
   ver.Desc_1_1.NumStaticSamplers = 0;
   ver.Desc_1_1.pStaticSamplers = NULL;
   ver.Desc_1_1.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, stage);
}

/* 一个着色器可见的 UAV 描述符堆，容量一项 */
static HRESULT
d12p_hang_heap(ID3D12Device *dev, ID3D12DescriptorHeap **heap)
{
   D3D12_DESCRIPTOR_HEAP_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
   desc.NumDescriptors = 1;
   desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
   desc.NodeMask = 0;
   *heap = NULL;
   return dev->lpVtbl->CreateDescriptorHeap(dev, &desc, &IID_ID3D12DescriptorHeap, (void **)heap);
}

/* 建对象、录两张列表、执行第一张并 Signal 栅栏到 1。失败时 stage 写出失败发生的一步。 */
static HRESULT
d12p_hang_submit(D12P_HANG_OBJ *o, UINT32 bound, const char **stage)
{
   ID3D12CommandList *lists[1];
   D3D12_RANGE none = { 0, 0 };
   D3D12_RANGE written = { 0, sizeof(UINT32) };
   D3D12_CPU_DESCRIPTOR_HANDLE slot;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   const UINT32 root_vals[2] = { bound, D12P_HANG_MASK };
   void *p = NULL;
   UINT64 uav_gpu = 0;
   HRESULT hr;

   memset(&slot, 0, sizeof(slot));
   memset(&gpu, 0, sizeof(gpu));
   memset(lists, 0, sizeof(lists));

   *stage = "queue";
   hr = d12p_queue_create(o->dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &o->queue);
   if (FAILED(hr) || o->queue == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "allocator";
   hr = o->dev->lpVtbl->CreateCommandAllocator(o->dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                               &IID_ID3D12CommandAllocator, (void **)&o->alloc);
   if (FAILED(hr) || o->alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "root_signature";
   hr = d12p_hang_open_rs(o->dev, &o->rs, stage);
   if (FAILED(hr) || o->rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "pipeline_state";
   hr = d12p_pso_open_cs(o->dev, o->rs, d12p_hang_find("hang_cs"), &o->pso);
   if (FAILED(hr) || o->pso == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "heap";
   hr = d12p_hang_heap(o->dev, &o->heap);
   if (FAILED(hr) || o->heap == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "buffer_uav";
   hr = d12p_buffer_create(o->dev, D3D12_HEAP_TYPE_DEFAULT, sizeof(UINT32),
                           D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &o->uav);
   if (FAILED(hr) || o->uav == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "buffer_upload";
   hr = d12p_buffer_create(o->dev, D3D12_HEAP_TYPE_UPLOAD, sizeof(UINT32), D3D12_RESOURCE_FLAG_NONE, &o->up);
   if (FAILED(hr) || o->up == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   /* 回读缓冲只在 -dry 读回 u[0] 时用；板上由面包屑与移除原因判定，不需要读回 */
   if (g_hang_dry) {
      *stage = "buffer_readback";
      hr = d12p_buffer_create(o->dev, D3D12_HEAP_TYPE_READBACK, sizeof(UINT32), D3D12_RESOURCE_FLAG_NONE, &o->rb);
      if (FAILED(hr) || o->rb == NULL)
         return FAILED(hr) ? hr : E_FAIL;
   }

   *stage = "view";
   o->heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(o->heap, &slot);
   /* 结构化 UAV（格式 UNKNOWN、步长 4）：与 RWStructuredBuffer<uint> 对应，只 1 个元素 */
   d12p_compute_uav(o->dev, o->uav, NULL, DXGI_FORMAT_UNKNOWN, 0u, 1u, 4u, 0u, slot);
   o->heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(o->heap, &gpu);

   *stage = "map";
   hr = o->up->lpVtbl->Map(o->up, 0, &none, &p);
   if (SUCCEEDED(hr) && p != NULL) {
      ((UINT32 *)p)[0] = D12P_HANG_SEED;
      o->up->lpVtbl->Unmap(o->up, 0, &written);
   } else {
      hr = FAILED(hr) ? hr : E_FAIL;
   }
   if (FAILED(hr))
      return hr;

   *stage = "list";
   hr = o->dev->lpVtbl->CreateCommandList(o->dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, o->alloc, NULL,
                                           &IID_ID3D12GraphicsCommandList, (void **)&o->list);
   if (FAILED(hr) || o->list == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "list_name";
   hr = o->list->lpVtbl->SetName(o->list, L"d12p_hang_list");
   if (FAILED(hr))
      return hr;

   uav_gpu = 0;
   if (o->uav != NULL)
      uav_gpu = o->uav->lpVtbl->GetGPUVirtualAddress(o->uav);
   if (uav_gpu == 0)
      return E_FAIL;

   o->list->lpVtbl->CopyBufferRegion(o->list, o->uav, 0, o->up, 0, sizeof(UINT32));
   /* 上传堆的写入按隐式提升看待：拷完之后显式转到 UAV（与 -compute 的预填拷贝相同） */
   d12p_compute_transition(o->list, o->uav, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   o->list->lpVtbl->SetComputeRootSignature(o->list, o->rs);
   o->list->lpVtbl->SetPipelineState(o->list, o->pso);
   o->list->lpVtbl->SetDescriptorHeaps(o->list, 1, &o->heap);
   o->list->lpVtbl->SetComputeRoot32BitConstants(o->list, 0, 2, root_vals, 0);
   o->list->lpVtbl->SetComputeRootDescriptorTable(o->list, 1, gpu);
   o->list->lpVtbl->Dispatch(o->list, 1, 1, 1);
   if (g_hang_dry) {
      d12p_compute_transition(o->list, o->uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      o->list->lpVtbl->CopyBufferRegion(o->list, o->rb, 0, o->uav, 0, sizeof(UINT32));
   }

   *stage = "list_close";
   hr = o->list->lpVtbl->Close(o->list);
   if (FAILED(hr))
      return hr;

   /* 第二张列表留给 submit_after_removed：板上设备移除之后对旧队列再交两次 */
   *stage = "list2";
   hr = o->dev->lpVtbl->CreateCommandList(o->dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, o->alloc, NULL,
                                           &IID_ID3D12GraphicsCommandList, (void **)&o->list2);
   if (FAILED(hr) || o->list2 == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   o->list2->lpVtbl->CopyBufferRegion(o->list2, o->uav, 0, o->up, 0, sizeof(UINT32));
   *stage = "list2_close";
   hr = o->list2->lpVtbl->Close(o->list2);
   if (FAILED(hr))
      return hr;

   *stage = "fence";
   hr = o->dev->lpVtbl->CreateFence(o->dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&o->fence);
   if (FAILED(hr) || o->fence == NULL)
      return FAILED(hr) ? hr : E_FAIL;

   *stage = "event";
   o->event = CreateEventW(NULL, FALSE, FALSE, NULL);
   if (o->event == NULL)
      return E_FAIL;

   *stage = "execute";
   lists[0] = (ID3D12CommandList *)o->list;
   o->queue->lpVtbl->ExecuteCommandLists(o->queue, 1, lists);
   *stage = "signal";
   hr = o->queue->lpVtbl->Signal(o->queue, o->fence, 1);
   return hr;
}

/* 恢复一步：在同一适配器上新建设备，计算着色器写 1024 个 i * 3 + 1，读回逐项比对。
 * 全部相符返回 1；否则把第一个不符的下标、期望与实际写进 detail。 */
static int
d12p_hang_recover(unsigned ai, PfnD3D12CreateDevice create12, char *detail, size_t detailsz)
{
   const UINT64 bytes = (UINT64)D12P_HANG_FILL_COUNT * sizeof(UINT32);
   ID3D12Device *dev = NULL;
   ID3D12CommandQueue *queue = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Resource *uav = NULL, *rb = NULL;
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D12P_CMD_RUN run;
   D12P_DLLNOTES notes;
   const char *stage = "container";
   unsigned long long us = 0;
   HRESULT c_hr, q_hr = E_FAIL, a_hr = E_FAIL, r_hr = E_FAIL, p_hr = E_FAIL;
   HRESULT b_hr = E_FAIL, close_hr = E_FAIL, map_hr = E_FAIL;
   UINT32 *p = NULL;
   UINT64 first_bad = 0, diff = 0;
   UINT32 got = 0, want = 0, first_got = 0, first_want = 0;
   int ok = 0;

   memset(&run, 0, sizeof(run));
   memset(&params, 0, sizeof(params));
   memset(&ver, 0, sizeof(ver));

   c_hr = d12p_create12(create12, (IUnknown *)g_ad[ai].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &notes, &dev, &us);
   if (SUCCEEDED(c_hr) && dev != NULL)
      q_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &queue);
   if (SUCCEEDED(q_hr) && queue != NULL)
      a_hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &IID_ID3D12CommandAllocator,
                                                 (void **)&alloc);
   if (SUCCEEDED(a_hr) && alloc != NULL) {
      d12p_pso_bind_desc(params, 1, 0, 0, 0, &ver); /* 只有根 UAV u0 的 1.0 版根签名 */
      r_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
      if (SUCCEEDED(r_hr) && rs != NULL)
         p_hr = d12p_pso_open_cs(dev, rs, d12p_hang_find("hang_fill_cs"), &pso);
   }
   if (SUCCEEDED(p_hr) && pso != NULL) {
      b_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav);
      if (SUCCEEDED(b_hr) && uav != NULL)
         b_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, &rb);
      if (SUCCEEDED(b_hr) && rb != NULL)
         b_hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                               &IID_ID3D12GraphicsCommandList, (void **)&cl);
      if (SUCCEEDED(b_hr) && cl != NULL) {
         d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         cl->lpVtbl->SetComputeRootSignature(cl, rs);
         cl->lpVtbl->SetPipelineState(cl, pso);
         cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, 0, uav->lpVtbl->GetGPUVirtualAddress(uav));
         cl->lpVtbl->Dispatch(cl, D12P_HANG_FILL_GROUPS, 1, 1);
         d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
         cl->lpVtbl->CopyBufferRegion(cl, rb, 0, uav, 0, bytes);
      }
      close_hr = (cl != NULL) ? cl->lpVtbl->Close(cl) : E_FAIL;
   }

   const int setup_ok = SUCCEEDED(c_hr) && dev != NULL && SUCCEEDED(close_hr) && SUCCEEDED(b_hr);
   if (setup_ok) {
      d12p_cmd_execute_wait(dev, queue, cl, &run);
      const D3D12_RANGE read_range = { 0, bytes };
      map_hr = rb->lpVtbl->Map(rb, 0, &read_range, (void **)&p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         for (UINT64 i = 0; i < D12P_HANG_FILL_COUNT; i++) {
            want = d12p_hang_fill_want(i);
            got = p[i];
            if (got != want) {
               if (diff == 0) {
                  first_bad = i;
                  first_got = got;
                  first_want = want;
               }
               diff++;
            }
         }
         rb->lpVtbl->Unmap(rb, 0, NULL);
      }
   }
   ok = setup_ok && SUCCEEDED(map_hr) && p != NULL && diff == 0 && run.wait == WAIT_OBJECT_0 &&
        SUCCEEDED(run.fence_hr) && SUCCEEDED(run.signal_hr) && SUCCEEDED(run.set_hr);

   if (ok) {
      snprintf(detail, detailsz, "elements=%u create_hr=0x%08lx us=%llu", (unsigned)D12P_HANG_FILL_COUNT,
               (unsigned long)c_hr, us);
   } else if (FAILED(c_hr) || dev == NULL) {
      snprintf(detail, detailsz, "create_hr=0x%08lx", (unsigned long)c_hr);
   } else if (FAILED(q_hr)) {
      snprintf(detail, detailsz, "queue_hr=0x%08lx", (unsigned long)q_hr);
   } else if (FAILED(a_hr)) {
      snprintf(detail, detailsz, "allocator_hr=0x%08lx", (unsigned long)a_hr);
   } else if (FAILED(r_hr)) {
      snprintf(detail, detailsz, "root_signature stage=%s hr=0x%08lx", stage, (unsigned long)r_hr);
   } else if (FAILED(p_hr) || pso == NULL) {
      snprintf(detail, detailsz, "pipeline_state_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(b_hr) || FAILED(close_hr)) {
      snprintf(detail, detailsz, "buffer_or_list_hr=0x%08lx close_hr=0x%08lx", (unsigned long)b_hr,
               (unsigned long)close_hr);
   } else if (FAILED(map_hr) || p == NULL) {
      snprintf(detail, detailsz, "map_hr=0x%08lx", (unsigned long)map_hr);
   } else if (diff != 0) {
      snprintf(detail, detailsz, "elements=%u diff=%llu first_bad=%llu got=%lu want=%lu",
               (unsigned)D12P_HANG_FILL_COUNT, (unsigned long long)diff, (unsigned long long)first_bad,
               (unsigned long)first_got, (unsigned long)first_want);
   } else {
      snprintf(detail, detailsz, "fence_hr=0x%08lx signal_hr=0x%08lx set_event_hr=0x%08lx wait=%lu",
               (unsigned long)run.fence_hr, (unsigned long)run.signal_hr, (unsigned long)run.set_hr,
               (unsigned long)run.wait);
   }

   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (queue != NULL)
      queue->lpVtbl->Release(queue);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   return ok;
}

/* 一个目标适配器的整组步骤 */
static void
d12p_hang_one(unsigned idx, unsigned ai, PfnD3D12CreateDevice create12)
{
   D12P_HANG_OBJ o;
   D12P_HANG_WD wd;
   D12P_DLLNOTES notes;
   const UINT32 bound = g_hang_dry ? D12P_HANG_DRY_BOUND : D12P_HANG_BOARD_BOUND;
   char detail[512];
   char lb[1024], ub[1024];
   unsigned long long us = 0;
   HRESULT create_hr = E_FAIL, removed = S_OK;
   UINT64 first_completed = 0; /* fence_wait 读到的值，fence_after_removed 一并打印 */
   int watchdog = 0, submitted = 0, device_ok = 0;
   const char *stage = "queue";

   memset(&o, 0, sizeof(o));
   memset(&wd, 0, sizeof(wd));
   memset(&notes, 0, sizeof(notes));

   /* 保护：WARP 上派发死循环没有意义，只会让进程等满超时。不建设备 */
   if (g_warp && !g_hang_dry) {
      printf("D12P-HANG a%u SKIP reason=warp_needs_dry\n", idx);
      return;
   }

   watchdog = d12p_hang_watchdog_start(&wd, idx);
   if (!watchdog)
      return;

   /* 步骤 dred_settings：DRED 设置要在建设备之前设好 */
   g_hang_step = "dred_settings";
   {
      ID3D12DeviceRemovedExtendedDataSettings *set = NULL;
      const HRESULT hr = D3D12GetDebugInterface(&IID_ID3D12DeviceRemovedExtendedDataSettings, (void **)&set);
      const int set_ok = SUCCEEDED(hr) && set != NULL;

      if (set_ok) {
         set->lpVtbl->SetAutoBreadcrumbsEnablement(set, D3D12_DRED_ENABLEMENT_FORCED_ON);
         set->lpVtbl->SetPageFaultEnablement(set, D3D12_DRED_ENABLEMENT_FORCED_ON);
      }
      snprintf(detail, sizeof(detail), "hr=0x%08lx breadcrumbs=%s page_fault=%s", (unsigned long)hr,
               set_ok ? "forced_on" : "-", set_ok ? "forced_on" : "-");
      d12p_hang_result(idx, "dred_settings", set_ok ? 1 : 0, detail);
      if (set != NULL)
         set->lpVtbl->Release(set);
   }

   /* 步骤 device：功能等级照 -queue（1_0_CORE）。判定放在保护检查之后：
    * 不是本驱动的适配器整组跳过，那一步不写成 PASS。 */
   g_hang_step = "device";
   create_hr = d12p_create12(create12, (IUnknown *)g_ad[ai].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &notes, &o.dev, &us);
   printf("D12P-CREATE a%u via=dxgi fl=1_0_core hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx,
          (unsigned long)create_hr, d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
          d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
   device_ok = SUCCEEDED(create_hr) && o.dev != NULL;
   if (device_ok)
      removed = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);

   /* 保护：硬件适配器上必须已经装载本项目的 D3D12 用户态驱动，否则不派发死循环 */
   if (device_ok && !g_hang_dry && GetModuleHandleW(D12P_HANG_UMD_NAME) == NULL) {
      printf("D12P-HANG a%u SKIP reason=not_this_driver\n", idx);
      d12p_hang_release(&o);
      d12p_hang_watchdog_stop(&wd);
      return;
   }

   snprintf(detail, sizeof(detail), "hr=0x%08lx removed=0x%08lx us=%llu", (unsigned long)create_hr,
            (unsigned long)removed, us);
   d12p_hang_result(idx, "device", device_ok ? 1 : 0, detail);
   if (!device_ok) {
      d12p_hang_result(idx, "existing_heaps", -2, "skipped=no_device");
      d12p_hang_result(idx, "wbi_support", -2, "skipped=no_device");
      d12p_hang_result(idx, "open_existing_heap", -2, "skipped=no_device");
      d12p_hang_result(idx, "hang_submit", -2, "skipped=no_device");
      d12p_hang_result(idx, "fence_wait", -2, "skipped=no_device");
      if (g_hang_dry)
         d12p_hang_result(idx, "dry_value", -2, "skipped=no_device");
      if (g_hang_remove)
         d12p_hang_result(idx, "remove_device", -2, "skipped=no_device");
      d12p_hang_result(idx, "removed_reason", -2, "skipped=no_device");
      d12p_hang_result(idx, "breadcrumbs", -2, "skipped=no_device");
      d12p_hang_result(idx, "page_fault", -2, "skipped=no_device");
      if (!g_hang_dry)
         d12p_hang_result(idx, "submit_after_removed", -2, "skipped=no_device");
      d12p_hang_result(idx, "release", -2, "skipped=no_device");
      d12p_hang_result(idx, "recover", -2, "skipped=no_device");
      d12p_hang_release(&o);
      d12p_hang_watchdog_stop(&wd);
      return;
   }

   /* 步骤 existing_heaps：自动面包屑的缓冲要在设备移除之后仍保留，运行时靠这一项判断驱动
    * 能否从已有的系统内存建堆。只打印，不计入。 */
   g_hang_step = "existing_heaps";
   {
      D3D12_FEATURE_DATA_EXISTING_HEAPS f;
      HRESULT hr;

      memset(&f, 0, sizeof(f));
      hr = o.dev->lpVtbl->CheckFeatureSupport(o.dev, D3D12_FEATURE_EXISTING_HEAPS, &f, (UINT)sizeof(f));
      snprintf(detail, sizeof(detail), "hr=0x%08lx supported=%d", (unsigned long)hr,
               (SUCCEEDED(hr) && f.Supported != FALSE) ? 1 : 0);
      d12p_hang_result(idx, "existing_heaps", -1, detail);
   }

   /* 步骤 wbi_support：各命令列表类型的立即写入支持位，运行时插面包屑要用这一路。只打印，不计入。 */
   g_hang_step = "wbi_support";
   {
      D3D12_FEATURE_DATA_D3D12_OPTIONS3 f;
      HRESULT hr;

      memset(&f, 0, sizeof(f));
      hr = o.dev->lpVtbl->CheckFeatureSupport(o.dev, D3D12_FEATURE_D3D12_OPTIONS3, &f, (UINT)sizeof(f));
      snprintf(detail, sizeof(detail), "hr=0x%08lx flags=0x%08x", (unsigned long)hr,
               (unsigned)f.WriteBufferImmediateSupportFlags);
      d12p_hang_result(idx, "wbi_support", -1, detail);
   }

   /* 步骤 open_existing_heap：按 64 KiB 的系统内存建一个堆，核对运行时走这条路径时的返回值
    * 与堆的形态。成功时打印堆描述，随后释放堆并 VirtualFree。只打印，不计入。 */
   g_hang_step = "open_existing_heap";
   {
      ID3D12Device3 *dev3 = NULL;
      ID3D12Heap *heap = NULL;
      D3D12_HEAP_DESC heap_desc;
      void *mem = NULL;
      HRESULT qi_hr, hr = E_FAIL;

      memset(&heap_desc, 0, sizeof(heap_desc));
      qi_hr = o.dev->lpVtbl->QueryInterface(o.dev, &IID_ID3D12Device3, (void **)&dev3);
      mem = VirtualAlloc(NULL, D12P_HANG_EXISTING_BYTES, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
      if (SUCCEEDED(qi_hr) && dev3 != NULL && mem != NULL)
         hr = dev3->lpVtbl->OpenExistingHeapFromAddress(dev3, mem, &IID_ID3D12Heap, (void **)&heap);
      if (SUCCEEDED(hr) && heap != NULL) {
         heap->lpVtbl->GetDesc(heap, &heap_desc);
         snprintf(detail, sizeof(detail),
                  "qi_hr=0x%08lx hr=0x%08lx bytes=%u size=%llu type=%d cpu_page=%d pool=%d flags=0x%08x",
                  (unsigned long)qi_hr, (unsigned long)hr, (unsigned)D12P_HANG_EXISTING_BYTES,
                  (unsigned long long)heap_desc.SizeInBytes, (int)heap_desc.Properties.Type,
                  (int)heap_desc.Properties.CPUPageProperty, (int)heap_desc.Properties.MemoryPoolPreference,
                  (unsigned)heap_desc.Flags);
      } else {
         snprintf(detail, sizeof(detail), "qi_hr=0x%08lx hr=0x%08lx bytes=%u mem=%d", (unsigned long)qi_hr,
                  (unsigned long)hr, (unsigned)D12P_HANG_EXISTING_BYTES, mem != NULL ? 1 : 0);
      }
      if (heap != NULL)
         heap->lpVtbl->Release(heap);
      if (dev3 != NULL)
         dev3->lpVtbl->Release(dev3);
      if (mem != NULL)
         VirtualFree(mem, 0, MEM_RELEASE);
      d12p_hang_result(idx, "open_existing_heap", -1, detail);
   }

   /* 步骤 hang_submit：建对象、录两张列表、提交第一张并 Signal */
   g_hang_step = "hang_submit";
   {
      const HRESULT hr = d12p_hang_submit(&o, bound, &stage);
      submitted = SUCCEEDED(hr);
      snprintf(detail, sizeof(detail), "bound=0x%08x mask=0x%08x dry=%d stage=%s submit_hr=0x%08lx", bound,
               D12P_HANG_MASK, g_hang_dry, submitted ? "ok" : stage, (unsigned long)hr);
      d12p_hang_result(idx, "hang_submit", submitted ? 1 : 0, detail);
   }

   /* 步骤 fence_wait：等完成事件，核对栅栏值 */
   g_hang_step = "fence_wait";
   if (!submitted) {
      d12p_hang_result(idx, "fence_wait", -2, "skipped=hang_submit");
   } else {
      HRESULT set_hr = E_FAIL;
      DWORD wait = WAIT_FAILED;
      UINT64 completed = 0;
      const unsigned long long wait_t0 = d12p_ticks();
      int pass;

      set_hr = o.fence->lpVtbl->SetEventOnCompletion(o.fence, 1, o.event);
      if (SUCCEEDED(set_hr))
         wait = WaitForSingleObject(o.event, g_hang_ms);
      completed = o.fence->lpVtbl->GetCompletedValue(o.fence);
      first_completed = completed;
      /* -dry 时有界循环正常完成，值恰为 1；板上只判事件在限时内到达、值不小于 1，
       * 移除之后是否饱和由 fence_after_removed 判 */
      pass = SUCCEEDED(set_hr) && wait == WAIT_OBJECT_0 && (g_hang_dry ? completed == 1ull : completed >= 1ull);
      snprintf(detail, sizeof(detail), "wait_ms=%u wait=%lu completed=0x%llx want=%s saturated=%d elapsed_ms=%llu",
               g_hang_ms, (unsigned long)wait, (unsigned long long)completed, g_hang_dry ? "1" : ">=1",
               completed == 0xffffffffffffffffull ? 1 : 0, d12p_us_since(wait_t0) / 1000ull);
      d12p_hang_result(idx, "fence_wait", pass, detail);
   }

   /* 步骤 fence_after_removed：只板上。等到设备移除可读，再读一次栅栏 */
   g_hang_step = "fence_after_removed";
   if (g_hang_dry) {
      d12p_hang_result(idx, "fence_after_removed", -2, "skipped=dry");
   } else if (!submitted) {
      d12p_hang_result(idx, "fence_after_removed", -2, "skipped=hang_submit");
   } else {
      const unsigned limit_ms = g_hang_ms < D12P_HANG_REMOVED_WAIT_MAX_MS ? g_hang_ms : D12P_HANG_REMOVED_WAIT_MAX_MS;
      const unsigned long long t0 = d12p_ticks();
      HRESULT removed_hr = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);
      UINT64 after = 0;
      int pass;

      while (removed_hr == S_OK && d12p_us_since(t0) / 1000ull < (unsigned long long)limit_ms) {
         Sleep(D12P_HANG_REMOVED_POLL_MS);
         removed_hr = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);
      }
      after = o.fence->lpVtbl->GetCompletedValue(o.fence);
      pass = removed_hr != S_OK && after == 0xffffffffffffffffull;
      snprintf(detail, sizeof(detail),
               "removed_hr=0x%08lx name=%s waited_ms=%llu limit_ms=%u first=0x%llx after=0x%llx "
               "want=0xffffffffffffffff",
               (unsigned long)removed_hr, d12p_hang_removed_name(removed_hr), d12p_us_since(t0) / 1000ull, limit_ms,
               (unsigned long long)first_completed, (unsigned long long)after);
      d12p_hang_result(idx, "fence_after_removed", pass, detail);
   }

   /* 步骤 dry_value：只 -dry，读回 u[0] 与 C 里按同一算式算出的值比较 */
   g_hang_step = "dry_value";
   if (!g_hang_dry) {
      d12p_hang_result(idx, "dry_value", -2, "skipped=not_dry");
   } else if (!submitted) {
      d12p_hang_result(idx, "dry_value", -2, "skipped=hang_submit");
   } else {
      const UINT32 want = d12p_hang_lcg(D12P_HANG_SEED, (unsigned)bound);
      UINT32 got = 0;
      void *p = NULL;
      UINT32 *pu = NULL;
      const D3D12_RANGE read_range = { 0, sizeof(UINT32) };
      HRESULT map_hr;

      map_hr = o.rb->lpVtbl->Map(o.rb, 0, &read_range, &p);
      if (SUCCEEDED(map_hr) && p != NULL) {
         pu = (UINT32 *)p;
         got = pu[0];
         o.rb->lpVtbl->Unmap(o.rb, 0, NULL);
      } else {
         map_hr = FAILED(map_hr) ? map_hr : E_FAIL;
      }
      snprintf(detail, sizeof(detail), "got=0x%08x want=0x%08x map_hr=0x%08lx", got, want,
               (unsigned long)map_hr);
      d12p_hang_result(idx, "dry_value", (SUCCEEDED(map_hr) && p != NULL && got == want) ? 1 : 0, detail);
   }

   /* 步骤 remove_device：只 -remove。有界循环跑完、读回之后由应用移除设备，使运行时交出 DRED 输出。
    * 运行时只为检测到移除时仍未完成的 GPU 工作串节点（ns-d3d12-d3d12_auto_breadcrumb_node.md 的
    * 说明），此时列表已执行完，输出里可能没有节点。 */
   if (g_hang_remove) {
      g_hang_step = "remove_device";
      if (!submitted) {
         d12p_hang_result(idx, "remove_device", -2, "skipped=hang_submit");
      } else {
         ID3D12Device5 *dev5 = NULL;
         const HRESULT qi_hr = o.dev->lpVtbl->QueryInterface(o.dev, &IID_ID3D12Device5, (void **)&dev5);
         const int ok = SUCCEEDED(qi_hr) && dev5 != NULL;

         if (ok) {
            dev5->lpVtbl->RemoveDevice(dev5);
            dev5->lpVtbl->Release(dev5);
         }
         snprintf(detail, sizeof(detail), "qi_hr=0x%08lx called=%d", (unsigned long)qi_hr, ok);
         d12p_hang_result(idx, "remove_device", ok ? 1 : 0, detail);
      }
   }

   /* 步骤 removed_reason。-remove 时说明页没有写 RemoveDevice 之后的期望值，只打印、不判定 */
   g_hang_step = "removed_reason";
   if (!submitted) {
      d12p_hang_result(idx, "removed_reason", -2, "skipped=hang_submit");
   } else if (g_hang_remove) {
      removed = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);
      snprintf(detail, sizeof(detail), "hr=0x%08lx name=%s", (unsigned long)removed, d12p_hang_removed_name(removed));
      d12p_hang_result(idx, "removed_reason", -1, detail);
   } else {
      removed = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);
      const int pass = g_hang_dry
                           ? (removed == S_OK)
                           : ((unsigned long)removed == 0x887a0005ul || (unsigned long)removed == 0x887a0006ul ||
                              (unsigned long)removed == 0x887a0007ul);
      snprintf(detail, sizeof(detail), "hr=0x%08lx name=%s", (unsigned long)removed, d12p_hang_removed_name(removed));
      d12p_hang_result(idx, "removed_reason", pass, detail);
   }

   /* 步骤 breadcrumbs：逐个打印运行时交出的节点，按名字找到 d12p_hang_list 的节点，打印计数与停住时的操作码 */
   g_hang_step = "breadcrumbs";
   if (!submitted) {
      d12p_hang_result(idx, "breadcrumbs", -2, "skipped=hang_submit");
   } else {
      ID3D12DeviceRemovedExtendedData *dred = NULL;
      D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT out;
      const D3D12_AUTO_BREADCRUMB_NODE *found = NULL;
      const D3D12_AUTO_BREADCRUMB_NODE *node = NULL;
      unsigned nodes = 0;
      UINT32 count = 0, last = 0;
      int op = -1;
      HRESULT qi_hr = E_FAIL, out_hr = E_FAIL;

      memset(&out, 0, sizeof(out));
      qi_hr = o.dev->lpVtbl->QueryInterface(o.dev, &IID_ID3D12DeviceRemovedExtendedData, (void **)&dred);
      if (SUCCEEDED(qi_hr) && dred != NULL)
         out_hr = dred->lpVtbl->GetAutoBreadcrumbsOutput(dred, &out);
      /* 节点数以运行时交出的链表为准，逐个原样打印，再按 A 或 W 名字找探针的列表 */
      for (node = SUCCEEDED(out_hr) ? out.pHeadAutoBreadcrumbNode : NULL; node != NULL; node = node->pNext) {
         d12p_hang_print_node(idx, nodes, node);
         nodes++;
         if (found == NULL && d12p_hang_node_is_list(node))
            found = node;
      }
      if (found != NULL) {
         count = found->BreadcrumbCount;
         if (found->pLastBreadcrumbValue != NULL)
            last = found->pLastBreadcrumbValue[0];
         if (found->pCommandHistory != NULL && last < count)
            op = (int)found->pCommandHistory[last];
      }
      if (g_hang_remove) {
         /* 应用移除设备之后只要求取输出成功（S_OK）。链表只含检测到移除时仍未完成的 GPU 工作，
          * 此时列表已执行完，可能没有节点；节点数与计数只打印，不判定。 */
         const int pass = SUCCEEDED(qi_hr) && out_hr == S_OK;
         snprintf(detail, sizeof(detail),
                  "qi_hr=0x%08lx hr=0x%08lx nodes=%u found=%d count=%u last=%u op=%d removed_by_app=1",
                  (unsigned long)qi_hr, (unsigned long)out_hr, nodes, found != NULL ? 1 : 0, count, last, op);
         d12p_hang_result(idx, "breadcrumbs", pass, detail);
      } else if (g_hang_dry) {
         const int pass = (out_hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE);
         snprintf(detail, sizeof(detail), "qi_hr=0x%08lx hr=0x%08lx nodes=%u found=%d not_removed=%d",
                  (unsigned long)qi_hr, (unsigned long)out_hr, nodes, found != NULL ? 1 : 0,
                  out_hr == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE);
         d12p_hang_result(idx, "breadcrumbs", pass, detail);
      } else {
         const int pass = SUCCEEDED(qi_hr) && SUCCEEDED(out_hr) && found != NULL && count != 0 && last >= 1 &&
                          last < count && op == (int)D3D12_AUTO_BREADCRUMB_OP_DISPATCH;
         snprintf(detail, sizeof(detail),
                  "qi_hr=0x%08lx hr=0x%08lx nodes=%u found=%d count=%u last=%u op=%d", (unsigned long)qi_hr,
                  (unsigned long)out_hr, nodes, found != NULL ? 1 : 0, count, last, op);
         d12p_hang_result(idx, "breadcrumbs", pass, detail);
      }
      if (dred != NULL)
         dred->lpVtbl->Release(dred);
   }

   /* 步骤 page_fault：只打印，不计入 */
   g_hang_step = "page_fault";
   {
      ID3D12DeviceRemovedExtendedData *dred = NULL;
      D3D12_DRED_PAGE_FAULT_OUTPUT out;
      HRESULT qi_hr, out_hr = E_FAIL;

      memset(&out, 0, sizeof(out));
      qi_hr = o.dev->lpVtbl->QueryInterface(o.dev, &IID_ID3D12DeviceRemovedExtendedData, (void **)&dred);
      if (SUCCEEDED(qi_hr) && dred != NULL)
         out_hr = dred->lpVtbl->GetPageFaultAllocationOutput(dred, &out);
      snprintf(detail, sizeof(detail), "qi_hr=0x%08lx hr=0x%08lx page_fault_va=0x%llx", (unsigned long)qi_hr,
               (unsigned long)out_hr, (unsigned long long)out.PageFaultVA);
      d12p_hang_result(idx, "page_fault", -1, detail);
      if (dred != NULL)
         dred->lpVtbl->Release(dred);
   }

   /* 步骤 submit_after_removed：只板上，旧队列再交两次第二张列表 */
   g_hang_step = "submit_after_removed";
   if (g_hang_dry) {
      d12p_hang_result(idx, "submit_after_removed", -2, "skipped=dry");
   } else if (!submitted) {
      d12p_hang_result(idx, "submit_after_removed", -2, "skipped=hang_submit");
   } else {
      ID3D12CommandList *lists[1];

      lists[0] = (ID3D12CommandList *)o.list2;
      o.queue->lpVtbl->ExecuteCommandLists(o.queue, 1, lists);
      o.queue->lpVtbl->ExecuteCommandLists(o.queue, 1, lists);
      removed = o.dev->lpVtbl->GetDeviceRemovedReason(o.dev);
      snprintf(detail, sizeof(detail), "alive=1 submissions=2 reason=0x%08lx name=%s", (unsigned long)removed,
               d12p_hang_removed_name(removed));
      d12p_hang_result(idx, "submit_after_removed", -1, detail);
   }

   /* 步骤 release：按相反次序释放全部对象，设备最后释放 */
   g_hang_step = "release";
   {
      const unsigned long refs = d12p_hang_release(&o);
      snprintf(detail, sizeof(detail), "refs=%lu", refs);
      d12p_hang_result(idx, "release", refs == 0 ? 1 : 0, detail);
   }

   /* 步骤 recover：在新设备上跑一次小计算并读回比对 */
   g_hang_step = "recover";
   {
      char why[512] = "";

      const int ok = d12p_hang_recover(ai, create12, why, sizeof(why));
      d12p_hang_result(idx, "recover", ok, why);
   }

   d12p_hang_watchdog_stop(&wd);
}

/* -hang 组：每个目标适配器依次跑上面的一套步骤 */
static void
d12p_hang_run(PfnD3D12CreateDevice create12)
{
   for (unsigned i = 0; i < g_nad; i++)
      d12p_hang_one(i + 1u, i, create12);
}

#endif
