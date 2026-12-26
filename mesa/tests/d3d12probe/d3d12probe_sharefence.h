/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_sharefence.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -sharefence 组（模块文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_share.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test）、图形组的 11_0 运行器（d12p_gfx_run_group）、-share 组的图样
 * （d12p_share_pattern 与按它写的 d12p_share_fill_bytes / d12p_share_compare_bytes）、
 * 共享提交缓冲与可继承 NT 句柄的建法（d12p_share_buffer_create、d12p_share_handle）、
 * 目标适配器的 LUID（d12p_share_luid）、子进程的设备自建（d12p_share_child_device）、
 * 子进程的起法、读线程与收割（D12P_CHILD 与 d12p_child_start、d12p_child_reap、
 * d12p_child_reprint）、子进程结果的折法（d12p_share_child_ok）、-draw 的队列
 * 三件套（d12p_draw_pass_create、d12p_draw_pass_destroy）与 -cmd 的执行等待
 * （D12P_CMD_RUN、d12p_cmd_execute_wait）。
 *
 * 本组测共享栅栏：D3D12 的共享栅栏经 NT 句柄跨进程互发互等，D3D11 与 D3D12 互开栅栏
 * 互发互等，带跨适配器标志的栅栏建一次只记录。不开窗口，不画任何东西，只做拷贝、读回
 * 与等待。
 *
 * 子测试：
 *   fence_child           D3D12 共享栅栏跨进程。两阶段各一遍（item=cpu 与 item=queue）：
 *                         父进程建共享栅栏（初值 0）与共享提交缓冲（与 -share 的
 *                         share_buffer 同一建法），对两者取可继承的 NT 句柄，再建一个
 *                         可继承的自动复位事件（"栅栏已打开"），起一个子进程（内部
 *                         参数 -sharefencechild）；子进程打开栅栏之后、发信号之前置这个
 *                         事件。父进程先等事件或子进程退出（上限为看门狗剩余时间），
 *                         子进程先退出时判 FAIL step=ready；收到事件之后才发 1：cpu 阶段
 *                         经 CPU 侧的 ID3D12Fence::Signal，queue 阶段经队列的
 *                         ID3D12CommandQueue::Signal。子进程在自己的设备与队列上排
 *                         Wait(1)，之后录一条把图样写进共享缓冲的拷贝、排 Signal(2)；
 *                         父进程等栅栏到 2（SetEventOnCompletion，上限 5 秒，从收到事件
 *                         之后算），把共享缓冲拷进回读堆、按子进程的种子逐字节比对。两
 *                         阶段各起一个子进程，都过才 PASS。子进程的启动时间不进 5 秒的
 *                         栅栏等待，单独写在本行的 ready_ms 里。
 *   fence_11_to_12        D3D11 建共享栅栏（ID3D11Device5::CreateFence，
 *                         D3D11_FENCE_FLAG_SHARED），ID3D11Fence::CreateSharedHandle
 *                         取 NT 句柄，D3D12 的 OpenSharedHandle 打开；D3D12 队列先
 *                         Wait(1)、随后执行一条把图样写进回读堆的拷贝、再对一张本进程
 *                         的完成栅栏 Signal(1)。D3D11 发 1 之前等 300 毫秒：拷贝的完成
 *                         事件不得已置位、完成栅栏的值须仍为 0（判等待之后的作业，判法
 *                         照 clinterop 的 extsema 第四遍）；D3D11 的
 *                         ID3D11DeviceContext4::Signal(1) 加 Flush 之后，拷贝的完成
 *                         事件须在 5 秒内置位，回读与图样逐字节相等。
 *   fence_12_to_11        D3D12 建共享栅栏（D3D12_FENCE_FLAG_SHARED）并
 *                         CreateSharedHandle，D3D11 经 ID3D11Device5::OpenSharedFence
 *                         打开；D3D11 的立即上下文先 Wait(1)、随后把默认堆缓冲（内容
 *                         是图样）拷进暂存缓冲并对 D3D11_QUERY_EVENT 作 End、Flush。
 *                         D3D12 队列发 1 之前等 300 毫秒：查询不得已完成；队列
 *                         Signal(1) 之后，查询须在 5 秒内完成，暂存的映射与图样逐字节
 *                         相等。
 *   fence_cross_adapter   CreateFence(D3D12_FENCE_FLAG_SHARED |
 *                         D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER) 只记录 hr（INFO，
 *                         恒 PASS、计入 pass）。
 *
 * D3D11 一侧不链 d3d11.lib：运行时经 LoadLibraryA("d3d11.dll") 取 D3D11CreateDevice，
 * 接口经 QueryInterface 到 ID3D11Device5 与 ID3D11DeviceContext4（打开用
 * OpenSharedFence），链接行与起点相同。D3D11 设备建在与 D3D12 设备相同 LUID 的适配器
 * 上（先 11_1 再 11_0）。d3d11.dll 取不到、设备建不出或两代接口取不到时，两项互开各打
 * 一行明细与 TEST SKIP reason=no_d3d11_fence（环境限制，不计入 pass 与 fail）；其余各
 * 步的失败都判 FAIL。
 *
 * 子进程（fence_child）：内部参数 -sharefencechild <子测试名> <栅栏句柄> <缓冲句柄>
 * <已打开事件句柄> <LUID 高:低> <图样种子>（句柄、LUID 与种子按十六进制，父进程起子
 * 进程时带上，四个句柄随 CreateProcess 的继承表交给子进程，数值相同；继承表白名单只放
 * 管道写端、两个共享句柄与事件）。命令行的 -childdelay <毫秒> 放在这个内部参数之前，
 * 子进程在建好设备之后、打开栅栏之前先等这么久；-childnoise <字节数> 同样放在前面，子进程
 * 在同一时段往标准错误写这么多字节的填充行（两项都只用于验证父进程的等待，不给其它组
 * 用）。子进程按 LUID 找同一适配器、自建 11_0 设备与直接队列，打开栅栏（ID3D12Fence）
 * 之后置"已打开"事件，打开缓冲（ID3D12Resource），建上传堆缓冲写入图样、建队列三件套，
 * SetEventOnCompletion(2) 之后在队列上 Wait(1)、录拷贝、Signal(2)，等完成事件（上限
 * 5 秒）后按结果退出。正常只打一条关键行 D12P-SHAREFENCECHILD <名> PASS step=all hr=0x0
 * completed=<栅栏值>（或 FAIL step=<步> hr=… completed=<栅栏值>；步骤取 adapter、device、
 * queue、ready、open_fence、open_buffer、upload、run、queue_wait、queue_signal、wait），
 * 退出码 0 = PASS、1 = FAIL。子进程的标准输出与标准错误由父进程的读线程从起子进程起一直
 * 读走（等"已打开"、等栅栏与读回期间都读），子进程不会因管道写满而阻塞；收割之后父进程
 * 把输出逐行 "    child: " 前缀转印，再把关键行折进自己的 TEST 行。收割限时与 -share
 * 相同：d12p_share_ms（-t 改，缺省 60000 ms），
 * 从起子进程算起，超时 TerminateProcess（退出码 4），本项 FAIL 写 step=child_timeout。
 *
 * 图样与 -share 同一口径：第 i 个字节取 (i * 13 + 7 + 种子 * 29) & 0xff，按整段连续
 * 字节填与比（缓冲没有行距）。各例的种子：fence_child 两阶段 0x71 与 0x72，
 * fence_11_to_12 与 fence_12_to_11 各 0x73 与 0x74。
 *
 * 明细行的前缀是 D12P-SHAREFENCE；每个子测试一行 TEST（fence_cross_adapter 恒 PASS），
 * 末行 RESULT 由 main 打印。
 */
#ifndef D12PROBE_SHAREFENCE_H
#define D12PROBE_SHAREFENCE_H

#include <d3d11_4.h>
/* d3d11_4.h 给出 ID3D11Device5、ID3D11DeviceContext4 与 ID3D11Fence 的接口、虚表与
 * IID：本文件在 initguid.h（d3d12probe.c 文件首）之后包含它，文件末尾的 DEFINE_GUID
 * 块在本文件里给出 IID 的定义，不经 d3d11.lib。D3D11CreateDevice 是运行时取的。 */

/* 明细行前缀与子进程的关键行前缀 */
#define D12P_SF_TAG       "D12P-SHAREFENCE"
#define D12P_SF_CHILD_TAG "D12P-SHAREFENCECHILD"

/* -sharefencechild（内部参数）：父进程起子进程时带上；子进程在 main 的分派里只运行
 * d12p_sf_child_run 并按它的返回值退出，不跑枚举与其它组 */
static int g_sharefence;                        /* -sharefence：共享栅栏的四个子测试 */
static const char *d12p_sf_child_name;          /* 子测试名（只有 fence_child） */
static unsigned long long d12p_sf_child_fence;  /* 共享栅栏句柄值（继承来的 NT 句柄） */
static unsigned long long d12p_sf_child_buf;    /* 共享缓冲句柄值 */
static unsigned long long d12p_sf_child_ready;  /* "栅栏已打开"事件句柄值（继承来的） */
static unsigned d12p_sf_childdelay_ms;          /* -childdelay：子进程打开栅栏之前的等待 */
static unsigned d12p_sf_childnoise_bytes;       /* -childnoise：子进程打开栅栏之前写进标准错误的字节数 */
static unsigned d12p_sf_child_luid_hi;          /* 父进程适配器的 LUID（十六进制） */
static unsigned d12p_sf_child_luid_lo;
static unsigned d12p_sf_child_seed;             /* 图样种子 */

/* 共享缓冲的大小：与 -share 的 share_buffer 同一建法、同一大小 */
#define D12P_SF_BUF_BYTES D12P_SHARE_BUF_BYTES
/* 互开两项的提前观察窗（extsema 第四遍的 EXTSEMA_EARLY_MS 同值）：信号发出之前等这么
 * 久，等待之后的作业不得已完成 */
#define D12P_SF_EARLY_MS 300u
/* 本组自己的等待上限（栅栏到 2、互开两项的完成事件），与 -cmd 的执行等待同值 */
#define D12P_SF_WAIT_MS D12P_CMD_WAIT_MS
/* -childdelay 的上限：只供自测把子进程打开栅栏的时刻推后，不超过看门狗缺省值 */
#define D12P_SF_CHILDDELAY_MAX 60000u
/* -childnoise 的上限：只供自测让子进程的输出超过管道缓冲（缺省约 4 KiB），1 MiB 足够 */
#define D12P_SF_CHILDNOISE_MAX 1048576u

/* 各例的图样种子 */
#define D12P_SF_SEED_CPU    0x71u
#define D12P_SF_SEED_QUEUE  0x72u
#define D12P_SF_SEED_11TO12 0x73u
#define D12P_SF_SEED_12TO11 0x74u

/* ---- 子进程的起 -------------------------------------------------------------- */

/* 起子进程但不收割：起法与读线程是 -share 的 d12p_child_start（读线程在父进程等"已打开"、
 * 等栅栏与读回期间一直读走子进程的输出），继承表放管道写端、栅栏、缓冲与"已打开"事件；
 * -childdelay 与 -childnoise 在内部参数之前带上。回 0 = 起来了，之后由
 * d12p_sf_fence_child_round 等事件并 d12p_child_reap；回 -1 = 起不来，*gle 给原因。
 * fence_child 的父进程要在子进程活着的时候等"已打开"并发 1，所以起与收割分开。 */
static int
d12p_sf_spawn_start(const char *name, unsigned long long fence_h, unsigned long long buf_h,
                    unsigned long long ready_h, unsigned seed, const LUID *luid, D12P_CHILD *c, DWORD *gle)
{
   char args[320];
   HANDLE inh[3];

   inh[0] = (HANDLE)(uintptr_t)fence_h;
   inh[1] = (HANDLE)(uintptr_t)buf_h;
   inh[2] = (HANDLE)(uintptr_t)ready_h;
   snprintf(args, sizeof(args),
            "-childdelay %u -childnoise %u -sharefencechild %s 0x%llx 0x%llx 0x%llx 0x%x:0x%x 0x%x",
            d12p_sf_childdelay_ms, d12p_sf_childnoise_bytes, name, fence_h, buf_h, ready_h,
            (unsigned)luid->HighPart, (unsigned)luid->LowPart, seed);
   return d12p_child_start(c, args, inh, 3, gle);
}
/* ---- D3D11 一侧 -------------------------------------------------------------- */

/* D3D11CreateDevice 运行时经 LoadLibraryA("d3d11.dll") 取：探针的链接行不因 -sharefence
 * 改变（写法照 d3d9probe 的 -share） */
typedef HRESULT(WINAPI *PfnD3D11CreateDevice)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                              const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                              D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static HMODULE d12p_sf_d3d11_mod;
static PfnD3D11CreateDevice d12p_sf_d3d11_create;

static int
d12p_sf_load_d3d11(void)
{
   if (d12p_sf_d3d11_mod == NULL) {
      d12p_sf_d3d11_mod = LoadLibraryA("d3d11.dll");
      if (d12p_sf_d3d11_mod != NULL)
         d12p_sf_d3d11_create = (PfnD3D11CreateDevice)(void *)(uintptr_t)GetProcAddress(
             d12p_sf_d3d11_mod, "D3D11CreateDevice");
   }
   return d12p_sf_d3d11_create != NULL;
}

/* D3D11 设备与两代接口，建在与 D3D12 相同 LUID 的适配器上（先 11_1 再 11_0）。回 1 =
 * 可用（调用方用完释放 *out_dev5 与 *out_ctx4）；回 0 = 环境不可用（d3d11.dll 取不到、
 * 设备建不出或取不到 ID3D11Device5 / ID3D11DeviceContext4），原因写进 why，调用方打
 * SKIP reason=no_d3d11_fence。 */
static int
d12p_sf_d3d11_device(const LUID *luid, ID3D11Device5 **out_dev5, ID3D11DeviceContext4 **out_ctx4,
                     char *why, size_t whysz)
{
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   HRESULT hr = S_OK;

   *out_dev5 = NULL;
   *out_ctx4 = NULL;
   if (!d12p_sf_load_d3d11()) {
      snprintf(why, whysz, "step=d3d11_load");
      return 0;
   }
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (SUCCEEDED(hr) && factory != NULL) {
      for (unsigned i = 0;; i++) {
         IDXGIAdapter1 *a = NULL;
         DXGI_ADAPTER_DESC1 d;

         if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL)
            break;
         memset(&d, 0, sizeof(d));
         a->lpVtbl->GetDesc1(a, &d);
         if (d.AdapterLuid.HighPart == luid->HighPart && d.AdapterLuid.LowPart == luid->LowPart) {
            ad = a;
            break;
         }
         a->lpVtbl->Release(a);
      }
      factory->lpVtbl->Release(factory);
   }
   if (ad == NULL) {
      snprintf(why, whysz, "step=d3d11_adapter");
      return 0;
   }
   {
      static const D3D_FEATURE_LEVEL fls[2] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
      D3D_FEATURE_LEVEL got = 0;

      for (unsigned i = 0; i < 2 && dev == NULL; i++)
         hr = d12p_sf_d3d11_create((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1,
                                   D3D11_SDK_VERSION, &dev, &got, &ctx);
   }
   ad->lpVtbl->Release(ad);
   if (FAILED(hr) || dev == NULL || ctx == NULL) {
      snprintf(why, whysz, "step=d3d11_device hr=0x%08lx", (unsigned long)hr);
      if (dev != NULL)
         dev->lpVtbl->Release(dev);
      if (ctx != NULL)
         ctx->lpVtbl->Release(ctx);
      return 0;
   }
   if (FAILED(dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device5, (void **)out_dev5)) || *out_dev5 == NULL) {
      snprintf(why, whysz, "step=d3d11_dev5 hr=0x%08lx", (unsigned long)hr);
      dev->lpVtbl->Release(dev);
      ctx->lpVtbl->Release(ctx);
      return 0;
   }
   if (FAILED(ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11DeviceContext4, (void **)out_ctx4)) ||
       *out_ctx4 == NULL) {
      snprintf(why, whysz, "step=d3d11_ctx4 hr=0x%08lx", (unsigned long)hr);
      (*out_dev5)->lpVtbl->Release(*out_dev5);
      *out_dev5 = NULL;
      dev->lpVtbl->Release(dev);
      ctx->lpVtbl->Release(ctx);
      return 0;
   }
   /* 成功：两代接口各持有引用，原始接口的引用放掉；调用方释放 *out_dev5 与 *out_ctx4 */
   dev->lpVtbl->Release(dev);
   ctx->lpVtbl->Release(ctx);
   return 1;
}

/* 把缓冲映射里读回的整段与种子图样比对并解除映射：互开两项判读回的公共一步。回不符的
 * 字节数；映射失败时回整段长度 */
static UINT64
d12p_sf_map_compare(ID3D12Resource *rb, UINT64 bytes, unsigned seed)
{
   D3D12_RANGE all, none = { 0, 0 };
   void *m = NULL;
   UINT64 diff;

   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   if (SUCCEEDED(rb->lpVtbl->Map(rb, 0, &all, &m)) && m != NULL) {
      diff = d12p_share_compare_bytes((const unsigned char *)m, bytes, seed);
      rb->lpVtbl->Unmap(rb, 0, &none);
   } else {
      diff = bytes;
   }
   return diff;
}

/* ---- 子测试 ------------------------------------------------------------------ */

/* fence_child 的一个阶段：建共享栅栏与共享缓冲、取两个可继承句柄、建"栅栏已打开"事件、起子
 * 进程、等事件、发 1（via_queue 为 0 时 CPU 侧 Signal，为 1 时队列 Signal）、等栅栏到 2、
 * 读回比对、收割。明细行在本函数内打出；失败原因写进 why。返回 0 = 本阶段过。 */
static int
d12p_sf_fence_child_round(unsigned idx, ID3D12Device *dev, const LUID *luid, const char *item,
                          unsigned seed, int via_queue, char *why, size_t whysz)
{
   ID3D12Fence *fence = NULL;
   ID3D12Resource *sbuf = NULL, *rb = NULL;
   D12P_DRAW_PASS pass;
   D12P_CMD_RUN run;
   HANDLE fh = NULL, bh = NULL, ready = NULL, ev = NULL;
   SECURITY_ATTRIBUTES sa;
   DWORD code = (DWORD)-1, gle = 0, wait = WAIT_FAILED, run_wait = WAIT_FAILED, ready_wait = WAIT_FAILED,
         ready_gle = 0;
   HRESULT fence_hr = E_FAIL, buf_hr = E_FAIL, fhandle_hr = E_FAIL, bhandle_hr = E_FAIL,
           sig_hr = E_FAIL, set_hr = E_FAIL, rb_hr = E_FAIL, close_hr = E_FAIL;
   UINT64 completed = 0, diff = 0;
   unsigned long long t0 = 0, ms = 0, ready_ms = 0;
   D12P_CHILD child;
   char label[64];
   const char *key = NULL;
   int spawned = 0, timed_out = 0, ok = 0, parent_ok, ready_ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&run, 0, sizeof(run));
   memset(&child, 0, sizeof(child));
   why[0] = '\0';
   fence_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_SHARED, &IID_ID3D12Fence, (void **)&fence);
   if (SUCCEEDED(fence_hr) && fence != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      /* "栅栏已打开"事件：自动复位、可继承，与共享句柄同样经继承表交给子进程；
       * 子进程打开栅栏之后置它，父进程据此把 5 秒的栅栏等待与子进程的启动时间分开 */
      memset(&sa, 0, sizeof(sa));
      sa.nLength = (DWORD)sizeof(sa);
      sa.bInheritHandle = TRUE;
      ready = CreateEventW(&sa, FALSE, FALSE, NULL);
      if (ready != NULL)
         buf_hr = d12p_share_buffer_create(dev, D12P_SF_BUF_BYTES, &sbuf);
      else
         gle = GetLastError();
   }
   if (SUCCEEDED(buf_hr) && sbuf != NULL && ready != NULL) {
      fhandle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)fence, NULL, NULL, NULL, &fh);
      bhandle_hr = d12p_share_handle(dev, (ID3D12DeviceChild *)sbuf, NULL, NULL, NULL, &bh);
   }
   if (SUCCEEDED(fhandle_hr) && SUCCEEDED(bhandle_hr) && fh != NULL && bh != NULL && ready != NULL) {
      t0 = d12p_ticks(); /* ready_ms 的起点：起子进程的时刻 */
      spawned = d12p_sf_spawn_start("fence_child", (unsigned long long)(uintptr_t)fh,
                                    (unsigned long long)(uintptr_t)bh, (unsigned long long)(uintptr_t)ready,
                                    seed, luid, &child, &gle) == 0;
   }
   if (spawned)
      d12p_draw_pass_create(dev, &pass);
   /* 先等子进程报"栅栏已打开"或子进程退出，上限为看门狗的剩余时间：子进程的启动时间
    * 不进 5 秒的栅栏等待。子进程先退出时不发 1，判 step=ready */
   if (spawned) {
      HANDLE waits[2];
      const DWORD elapsed = (DWORD)(GetTickCount() - child.wd0);
      const DWORD budget = elapsed < d12p_share_ms ? d12p_share_ms - elapsed : 0;

      waits[0] = ready;
      waits[1] = child.proc;
      ready_wait = WaitForMultipleObjects(2, waits, FALSE, budget);
      ready_gle = ready_wait == WAIT_FAILED ? GetLastError() : 0; /* 等待失败的原因，后面的步骤会改写它 */
      ready_ms = d12p_us_since(t0) / 1000u;
      ready_ok = ready_wait == WAIT_OBJECT_0;
   }
   /* 收到"已打开"之后才发 1：置好完成事件再发，事件先于队列上的 Signal(2)，不漏过 */
   if (ready_ok && pass.queue != NULL) {
      sig_hr = via_queue ? pass.queue->lpVtbl->Signal(pass.queue, fence, 1)
                         : fence->lpVtbl->Signal(fence, 1);
      if (SUCCEEDED(sig_hr))
         set_hr = fence->lpVtbl->SetEventOnCompletion(fence, 2, ev);
   }
   if (SUCCEEDED(sig_hr) && SUCCEEDED(set_hr) && ev != NULL) {
      t0 = d12p_ticks();
      wait = WaitForSingleObject(ev, D12P_SF_WAIT_MS);
      ms = d12p_us_since(t0) / 1000u;
      completed = fence->lpVtbl->GetCompletedValue(fence);
   }
   /* 栅栏到 2：把子进程写的共享缓冲拷进回读堆、按种子逐字节比对 */
   if (completed >= 2 && sbuf != NULL)
      rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_SF_BUF_BYTES,
                                 D3D12_RESOURCE_FLAG_NONE, &rb);
   if (SUCCEEDED(rb_hr) && rb != NULL && pass.list != NULL) {
      pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0, sbuf, 0, D12P_SF_BUF_BYTES);
      close_hr = pass.list->lpVtbl->Close(pass.list);
      d12p_cmd_execute_wait(dev, pass.queue, pass.list, &run);
      run_wait = run.wait;
   }
   if (run_wait == WAIT_OBJECT_0 && rb != NULL)
      diff = d12p_sf_map_compare(rb, D12P_SF_BUF_BYTES, seed);
   printf(D12P_SF_TAG " a%u test=fence_child item=%s fence_hr=0x%08lx buf_hr=0x%08lx "
                      "handle_hr=0x%08lx,0x%08lx signal_hr=0x%08lx set_hr=0x%08lx ready_ms=%llu "
                      "wait=%lu wait_ms=%llu completed=%llu rb_hr=0x%08lx run_wait=%lu diff=%llu\n",
          idx, item, (unsigned long)fence_hr, (unsigned long)buf_hr, (unsigned long)fhandle_hr,
          (unsigned long)bhandle_hr, (unsigned long)sig_hr, (unsigned long)set_hr, ready_ms,
          (unsigned long)wait, ms, (unsigned long long)completed, (unsigned long)rb_hr,
          (unsigned long)run_wait, (unsigned long long)diff);
   parent_ok = SUCCEEDED(fence_hr) && fence != NULL && SUCCEEDED(buf_hr) && sbuf != NULL &&
               SUCCEEDED(fhandle_hr) && SUCCEEDED(bhandle_hr) && spawned && ready_ok && !timed_out &&
               SUCCEEDED(sig_hr) && SUCCEEDED(set_hr) && wait == WAIT_OBJECT_0 && completed == 2 &&
               SUCCEEDED(rb_hr) && close_hr == S_OK && run_wait == WAIT_OBJECT_0 && diff == 0;
   if (!parent_ok && why[0] == '\0') {
      if (!SUCCEEDED(fence_hr) || fence == NULL)
         snprintf(why, whysz, "step=fence hr=0x%08lx", (unsigned long)fence_hr);
      else if (ready == NULL)
         snprintf(why, whysz, "step=ready_event hr=0x%08lx", (unsigned long)HRESULT_FROM_WIN32(gle));
      else if (!SUCCEEDED(buf_hr) || sbuf == NULL)
         snprintf(why, whysz, "step=buffer hr=0x%08lx", (unsigned long)buf_hr);
      else if (!SUCCEEDED(fhandle_hr) || !SUCCEEDED(bhandle_hr))
         snprintf(why, whysz, "step=handle hr=0x%08lx,0x%08lx", (unsigned long)fhandle_hr,
                  (unsigned long)bhandle_hr);
      else if (!spawned)
         snprintf(why, whysz, "step=spawn hr=0x%08lx", (unsigned long)HRESULT_FROM_WIN32(gle));
      else if (!ready_ok) {
         /* 子进程先退出：退出码在这里取一次，收割时会再取同值；具体失败步骤在子进程的
          * 关键行里，由转印的一行写出。等待本身失败与看门狗用尽分开写 */
         if (ready_wait == WAIT_OBJECT_0 + 1) {
            GetExitCodeProcess(child.proc, &code);
            snprintf(why, whysz, "step=ready exit=0x%08lx", (unsigned long)code);
         } else if (ready_wait == WAIT_FAILED) {
            snprintf(why, whysz, "step=ready wait=%lu gle=0x%08lx", (unsigned long)ready_wait,
                     (unsigned long)ready_gle);
         } else {
            snprintf(why, whysz, "step=ready watchdog=%u ms", d12p_share_ms);
         }
      } else if (FAILED(sig_hr) || FAILED(set_hr))
         snprintf(why, whysz, "step=signal hr=0x%08lx,0x%08lx", (unsigned long)sig_hr,
                  (unsigned long)set_hr);
      else if (wait != WAIT_OBJECT_0)
         snprintf(why, whysz, "step=wait wait=%lu timeout=%u ms", (unsigned long)wait,
                  (unsigned)D12P_SF_WAIT_MS);
      else if (completed != 2)
         snprintf(why, whysz, "step=completed value=%llu", (unsigned long long)completed);
      else if (FAILED(rb_hr) || close_hr != S_OK || run_wait != WAIT_OBJECT_0)
         snprintf(why, whysz, "step=readback rb_hr=0x%08lx close_hr=0x%08lx run_wait=%lu",
                  (unsigned long)rb_hr, (unsigned long)close_hr, (unsigned long)run_wait);
      else
         snprintf(why, whysz, "step=compare diff=%llu", (unsigned long long)diff);
   }
   /* 先判父进程各步、再收割子进程：收割要在关句柄与放对象之前 */
   if (spawned) {
      snprintf(label, sizeof(label), "name=fence_child item=%s", item);
      d12p_child_reap(&child, D12P_SF_TAG, idx, label, &code, &timed_out);
      key = d12p_child_reprint(d12p_child_output(&child), D12P_SF_CHILD_TAG);
      if (parent_ok)
         parent_ok = d12p_share_child_ok(1, timed_out, code, gle, key, why, whysz);
      d12p_child_free(&child); /* key 指向 child 的输出，折完才释放 */
   }
   ok = parent_ok;
   if (ready != NULL)
      CloseHandle(ready);
   if (ev != NULL)
      CloseHandle(ev);
   if (fh != NULL)
      CloseHandle(fh); /* 等子进程退出之后才关 */
   if (bh != NULL)
      CloseHandle(bh);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (sbuf != NULL)
      sbuf->lpVtbl->Release(sbuf);
   if (fence != NULL)
      fence->lpVtbl->Release(fence);
   d12p_draw_pass_destroy(&pass);
   return ok;
}

/* fence_child：cpu 与 queue 两阶段，都过才 PASS；原因写阶段 1 的失败 */
static void
d12p_sf_fence_child(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   char why[192], one[192];
   int ok;

   ok = d12p_sf_fence_child_round(idx, dev, &luid, "cpu", D12P_SF_SEED_CPU, 0, one, sizeof(one));
   memcpy(why, one, sizeof(why));
   if (ok)
      ok = d12p_sf_fence_child_round(idx, dev, &luid, "queue", D12P_SF_SEED_QUEUE, 1, one, sizeof(one));
   d12p_test("fence_child", ok, ok ? "" : why);
}

/* fence_11_to_12：D3D11 建共享栅栏、D3D12 打开；D3D12 队列 Wait(1) 之后的拷贝在 D3D11
 * 发 1 之前不得完成、之后完成且读回正确。D3D11 一侧环境不可用时打 SKIP（不计入）。 */
static void
d12p_sf_11_to_12(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   ID3D11Device5 *dev5 = NULL;
   ID3D11DeviceContext4 *ctx4 = NULL;
   ID3D11Fence *f11 = NULL;
   ID3D12Fence *f12 = NULL, *done = NULL;
   ID3D12Resource *up = NULL, *rb = NULL;
   D12P_DRAW_PASS pass;
   ID3D12CommandList *lists[1];
   HANDLE nt = NULL, ev = NULL;
   HRESULT fence11_hr = E_FAIL, share_hr = E_FAIL, open_hr = E_FAIL, wait_hr = E_FAIL,
           set_hr = E_FAIL, done_sig_hr = E_FAIL, sig11_hr = E_FAIL, up_hr = E_FAIL, rb_hr = E_FAIL,
           pass_hr = E_FAIL, done_hr = E_FAIL, close_hr = E_FAIL;
   UINT64 early_value = 1, completed12 = 0, completed11 = 0, done_value = 0, diff = 0;
   DWORD early_wait = WAIT_FAILED, late_wait = WAIT_FAILED;
   unsigned long long t0 = 0, ms = 0;
   char why[192] = "", d11why[128] = "";
   int d11_ok, ok = 0;

   memset(&pass, 0, sizeof(pass));
   d11_ok = d12p_sf_d3d11_device(&luid, &dev5, &ctx4, d11why, sizeof(d11why));
   if (d11_ok) {
      fence11_hr = dev5->lpVtbl->CreateFence(dev5, 0, D3D11_FENCE_FLAG_SHARED, &IID_ID3D11Fence,
                                             (void **)&f11);
      if (SUCCEEDED(fence11_hr) && f11 != NULL)
         share_hr = f11->lpVtbl->CreateSharedHandle(f11, NULL, GENERIC_ALL, NULL, &nt);
      if (SUCCEEDED(share_hr) && nt != NULL)
         open_hr = dev->lpVtbl->OpenSharedHandle(dev, nt, &IID_ID3D12Fence, (void **)&f12);
   }
   if (SUCCEEDED(open_hr) && f12 != NULL) {
      up_hr = d12p_share_upload_bytes(dev, D12P_SF_BUF_BYTES, D12P_SF_SEED_11TO12, &up);
      if (SUCCEEDED(up_hr) && up != NULL)
         rb_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_SF_BUF_BYTES,
                                    D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(rb_hr) && rb != NULL)
      pass_hr = d12p_draw_pass_create(dev, &pass);
   if (SUCCEEDED(pass_hr) && pass.list != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (ev != NULL) {
         pass.list->lpVtbl->CopyBufferRegion(pass.list, rb, 0, up, 0, D12P_SF_BUF_BYTES);
         close_hr = pass.list->lpVtbl->Close(pass.list);
      }
   }
   if (SUCCEEDED(close_hr) && ev != NULL)
      done_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence, (void **)&done);
   /* 队列上的次序：Wait(1) → 拷贝 → 对完成栅栏 Signal(1)。等待放行之前，后面的拷贝与
    * 信号都不得执行（判等待之后的作业，判法照 extsema 第四遍） */
   if (SUCCEEDED(done_hr) && done != NULL) {
      set_hr = done->lpVtbl->SetEventOnCompletion(done, 1, ev);
      if (SUCCEEDED(set_hr))
         wait_hr = pass.queue->lpVtbl->Wait(pass.queue, f12, 1);
      if (SUCCEEDED(wait_hr)) {
         lists[0] = (ID3D12CommandList *)pass.list;
         pass.queue->lpVtbl->ExecuteCommandLists(pass.queue, 1, lists);
         done_sig_hr = pass.queue->lpVtbl->Signal(pass.queue, done, 1);
      }
   }
   if (SUCCEEDED(done_sig_hr)) {
      Sleep(D12P_SF_EARLY_MS);
      early_wait = WaitForSingleObject(ev, 0);
      if (done != NULL)
         early_value = done->lpVtbl->GetCompletedValue(done);
   }
   if (early_wait != WAIT_OBJECT_0) {
      t0 = d12p_ticks();
      sig11_hr = ctx4 != NULL ? ctx4->lpVtbl->Signal(ctx4, f11, 1) : E_FAIL;
      if (ctx4 != NULL)
         ctx4->lpVtbl->Flush(ctx4);
      late_wait = WaitForSingleObject(ev, D12P_SF_WAIT_MS);
      ms = d12p_us_since(t0) / 1000u;
      if (f12 != NULL)
         completed12 = f12->lpVtbl->GetCompletedValue(f12);
      if (f11 != NULL)
         completed11 = f11->lpVtbl->GetCompletedValue(f11);
      if (done != NULL)
         done_value = done->lpVtbl->GetCompletedValue(done);
   }
   if (late_wait == WAIT_OBJECT_0 && rb != NULL)
      diff = d12p_sf_map_compare(rb, D12P_SF_BUF_BYTES, D12P_SF_SEED_11TO12);
   printf(D12P_SF_TAG " a%u test=fence_11_to_12 d3d11_ok=%d fence11_hr=0x%08lx share_hr=0x%08lx "
                      "open_hr=0x%08lx up_hr=0x%08lx rb_hr=0x%08lx wait_hr=0x%08lx set_hr=0x%08lx "
                      "done_sig_hr=0x%08lx early_wait=%lu early_value=%llu sig11_hr=0x%08lx "
                      "late_wait=%lu late_ms=%llu completed12=%llu completed11=%llu done_value=%llu "
                      "diff=%llu\n",
          idx, d11_ok, (unsigned long)fence11_hr, (unsigned long)share_hr, (unsigned long)open_hr,
          (unsigned long)up_hr, (unsigned long)rb_hr, (unsigned long)wait_hr, (unsigned long)set_hr,
          (unsigned long)done_sig_hr, (unsigned long)early_wait, (unsigned long long)early_value,
          (unsigned long)sig11_hr, (unsigned long)late_wait, ms, (unsigned long long)completed12,
          (unsigned long long)completed11, (unsigned long long)done_value, (unsigned long long)diff);
   if (!d11_ok) {
      printf("TEST fence_11_to_12 SKIP a%u reason=no_d3d11_fence %s\n", idx, d11why);
   } else {
      if (FAILED(fence11_hr) || f11 == NULL)
         snprintf(why, sizeof(why), "step=fence11 hr=0x%08lx", (unsigned long)fence11_hr);
      else if (FAILED(share_hr) || nt == NULL)
         snprintf(why, sizeof(why), "step=share hr=0x%08lx", (unsigned long)share_hr);
      else if (FAILED(open_hr) || f12 == NULL)
         snprintf(why, sizeof(why), "step=open hr=0x%08lx", (unsigned long)open_hr);
      else if (FAILED(up_hr) || FAILED(rb_hr))
         snprintf(why, sizeof(why), "step=upload hr=0x%08lx,0x%08lx", (unsigned long)up_hr,
                  (unsigned long)rb_hr);
      else if (FAILED(pass_hr) || FAILED(close_hr))
         snprintf(why, sizeof(why), "step=close hr=0x%08lx,0x%08lx", (unsigned long)pass_hr,
                  (unsigned long)close_hr);
      else if (FAILED(done_hr) || done == NULL)
         snprintf(why, sizeof(why), "step=done_fence hr=0x%08lx", (unsigned long)done_hr);
      else if (FAILED(set_hr) || FAILED(wait_hr) || FAILED(done_sig_hr))
         snprintf(why, sizeof(why), "step=submit hr=0x%08lx,0x%08lx,0x%08lx", (unsigned long)set_hr,
                  (unsigned long)wait_hr, (unsigned long)done_sig_hr);
      else if (early_wait == WAIT_OBJECT_0 || early_value != 0)
         snprintf(why, sizeof(why), "step=early_wait wait=%lu value=%llu", (unsigned long)early_wait,
                  (unsigned long long)early_value);
      else if (FAILED(sig11_hr))
         snprintf(why, sizeof(why), "step=signal11 hr=0x%08lx", (unsigned long)sig11_hr);
      else if (late_wait != WAIT_OBJECT_0)
         snprintf(why, sizeof(why), "step=late_wait wait=%lu timeout=%u ms", (unsigned long)late_wait,
                  (unsigned)D12P_SF_WAIT_MS);
      else if (completed12 < 1 || done_value < 1)
         snprintf(why, sizeof(why), "step=completed completed12=%llu done_value=%llu",
                  (unsigned long long)completed12, (unsigned long long)done_value);
      else
         snprintf(why, sizeof(why), "step=compare diff=%llu", (unsigned long long)diff);
      ok = diff == 0 && completed12 >= 1 && done_value >= 1;
      d12p_test("fence_11_to_12", ok, ok ? "" : why);
   }
   if (ev != NULL)
      CloseHandle(ev);
   if (nt != NULL)
      CloseHandle(nt);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (done != NULL)
      done->lpVtbl->Release(done);
   if (f12 != NULL)
      f12->lpVtbl->Release(f12);
   if (f11 != NULL)
      f11->lpVtbl->Release(f11);
   if (ctx4 != NULL)
      ctx4->lpVtbl->Release(ctx4);
   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   d12p_draw_pass_destroy(&pass);
}

/* fence_12_to_11：D3D12 建共享栅栏、D3D11 打开；D3D11 的 Wait(1) 之后的拷贝在 D3D12
 * 发 1 之前不得完成、之后完成且暂存读回正确。D3D11 一侧环境不可用时打 SKIP。 */
static void
d12p_sf_12_to_11(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   LUID luid = d12p_share_luid(ctx);
   ID3D11Device5 *dev5 = NULL;
   ID3D11DeviceContext4 *ctx4 = NULL;
   ID3D11Fence *f11 = NULL;
   ID3D12Fence *f12 = NULL;
   ID3D11Buffer *defbuf = NULL, *staging = NULL;
   ID3D11Query *query = NULL;
   D12P_DRAW_PASS pass;
   HANDLE nt = NULL;
   D3D11_BUFFER_DESC bd;
   D3D11_SUBRESOURCE_DATA init;
   D3D11_QUERY_DESC qd;
   D3D11_MAPPED_SUBRESOURCE mapped;
   HRESULT f12_hr = E_FAIL, share_hr = E_FAIL, open11_hr = E_FAIL, create_hr = E_FAIL,
           stage_hr = E_FAIL, query_hr = E_FAIL, wait11_hr = E_FAIL, sig12_hr = E_FAIL,
           pass_hr = E_FAIL, early_status = E_FAIL, late_status = E_FAIL;
   UINT64 completed12 = 0, completed11 = 0, diff = 0;
   unsigned long long t0 = 0, ms = 0;
   unsigned char *pat = NULL;
   char why[192] = "", d11why[128] = "";
   int d11_ok, ok = 0;

   memset(&pass, 0, sizeof(pass));
   memset(&mapped, 0, sizeof(mapped));
   d11_ok = d12p_sf_d3d11_device(&luid, &dev5, &ctx4, d11why, sizeof(d11why));
   if (d11_ok) {
      f12_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_SHARED, &IID_ID3D12Fence, (void **)&f12);
      if (SUCCEEDED(f12_hr) && f12 != NULL)
         share_hr = dev->lpVtbl->CreateSharedHandle(dev, (ID3D12DeviceChild *)f12, NULL, GENERIC_ALL,
                                                    NULL, &nt);
      if (SUCCEEDED(share_hr) && nt != NULL)
         open11_hr = dev5->lpVtbl->OpenSharedFence(dev5, nt, &IID_ID3D11Fence, (void **)&f11);
   }
   if (SUCCEEDED(open11_hr) && f11 != NULL) {
      pat = (unsigned char *)malloc(D12P_SF_BUF_BYTES);
      if (pat != NULL) {
         d12p_share_fill_bytes(pat, D12P_SF_BUF_BYTES, D12P_SF_SEED_12TO11);
         /* 默认堆缓冲（图样）与暂存缓冲（CPU 读）：CreateBuffer 是 ID3D11Device 的入口，
          * Device5 的 C 虚表含全部继承的入口 */
         memset(&bd, 0, sizeof(bd));
         bd.Usage = D3D11_USAGE_DEFAULT;
         bd.ByteWidth = (UINT)D12P_SF_BUF_BYTES;
         bd.BindFlags = 0;
         bd.CPUAccessFlags = 0;
         bd.MiscFlags = 0;
         memset(&init, 0, sizeof(init));
         init.pSysMem = pat;
         create_hr = dev5->lpVtbl->CreateBuffer(dev5, &bd, &init, &defbuf);
         bd.Usage = D3D11_USAGE_STAGING;
         bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         stage_hr = dev5->lpVtbl->CreateBuffer(dev5, &bd, NULL, &staging);
         memset(&qd, 0, sizeof(qd));
         qd.Query = D3D11_QUERY_EVENT;
         qd.MiscFlags = 0;
         query_hr = dev5->lpVtbl->CreateQuery(dev5, &qd, &query);
         if (SUCCEEDED(create_hr) && !SUCCEEDED(stage_hr))
            create_hr = stage_hr;
         if (SUCCEEDED(create_hr) && !SUCCEEDED(query_hr))
            create_hr = query_hr;
      } else {
         create_hr = E_OUTOFMEMORY;
      }
   }
   /* D3D11 流水线上的次序：Wait(1) → 拷贝（判的作业）→ 事件查询作 End → Flush */
   if (SUCCEEDED(create_hr) && ctx4 != NULL && defbuf != NULL && staging != NULL && query != NULL) {
      wait11_hr = ctx4->lpVtbl->Wait(ctx4, f11, 1);
      if (SUCCEEDED(wait11_hr)) {
         ctx4->lpVtbl->CopyResource(ctx4, (ID3D11Resource *)staging, (ID3D11Resource *)defbuf);
         ctx4->lpVtbl->End(ctx4, (ID3D11Asynchronous *)query);
         ctx4->lpVtbl->Flush(ctx4);
      }
   }
   if (SUCCEEDED(wait11_hr))
      pass_hr = d12p_draw_pass_create(dev, &pass);
   /* 提前观察窗：发 1 之前等 300 毫秒，查询不得已完成（判等待之后的作业）。
    * early_status 记观察窗里的查询状态，late_status 记发信号之后的最终状态 */
   if (pass.queue != NULL) {
      Sleep(D12P_SF_EARLY_MS);
      early_status = ctx4->lpVtbl->GetData(ctx4, (ID3D11Asynchronous *)query, NULL, 0, 0);
      if (early_status == S_OK) {
         /* 拷贝已在信号之前完成：不发 1，late_status 停在 S_FALSE，本项判失败 */
         late_status = S_FALSE;
      } else {
         late_status = early_status;
         t0 = d12p_ticks();
         sig12_hr = pass.queue->lpVtbl->Signal(pass.queue, f12, 1);
         /* 轮询查询直到完成（上限 5 秒）；GetData 回 S_OK 或超时即停 */
         for (;;) {
            late_status = ctx4->lpVtbl->GetData(ctx4, (ID3D11Asynchronous *)query, NULL, 0, 0);
            if (late_status == S_OK || d12p_us_since(t0) > (unsigned long long)D12P_SF_WAIT_MS * 1000u)
               break;
            Sleep(1);
         }
         ms = d12p_us_since(t0) / 1000u;
      }
      if (f12 != NULL)
         completed12 = f12->lpVtbl->GetCompletedValue(f12);
      if (f11 != NULL)
         completed11 = f11->lpVtbl->GetCompletedValue(f11);
   }
   if (late_status == S_OK && staging != NULL && ctx4 != NULL &&
       SUCCEEDED(ctx4->lpVtbl->Map(ctx4, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &mapped)) &&
       mapped.pData != NULL) {
      diff = d12p_share_compare_bytes((const unsigned char *)mapped.pData, D12P_SF_BUF_BYTES,
                                      D12P_SF_SEED_12TO11);
      ctx4->lpVtbl->Unmap(ctx4, (ID3D11Resource *)staging, 0);
   } else if (late_status == S_OK) {
      diff = D12P_SF_BUF_BYTES;
   }
   printf(D12P_SF_TAG " a%u test=fence_12_to_11 d3d11_ok=%d fence12_hr=0x%08lx share_hr=0x%08lx "
                      "open11_hr=0x%08lx create11_hr=0x%08lx wait11_hr=0x%08lx early_status=0x%08lx "
                      "sig12_hr=0x%08lx late_status=0x%08lx late_ms=%llu completed12=%llu "
                      "completed11=%llu diff=%llu\n",
          idx, d11_ok, (unsigned long)f12_hr, (unsigned long)share_hr, (unsigned long)open11_hr,
          (unsigned long)create_hr, (unsigned long)wait11_hr, (unsigned long)early_status,
          (unsigned long)sig12_hr, (unsigned long)late_status, ms, (unsigned long long)completed12,
          (unsigned long long)completed11, (unsigned long long)diff);
   if (!d11_ok) {
      printf("TEST fence_12_to_11 SKIP a%u reason=no_d3d11_fence %s\n", idx, d11why);
   } else {
      if (FAILED(f12_hr) || f12 == NULL)
         snprintf(why, sizeof(why), "step=fence12 hr=0x%08lx", (unsigned long)f12_hr);
      else if (FAILED(share_hr) || nt == NULL)
         snprintf(why, sizeof(why), "step=share hr=0x%08lx", (unsigned long)share_hr);
      else if (FAILED(open11_hr) || f11 == NULL)
         snprintf(why, sizeof(why), "step=open11 hr=0x%08lx", (unsigned long)open11_hr);
      else if (FAILED(create_hr))
         snprintf(why, sizeof(why), "step=buffer hr=0x%08lx", (unsigned long)create_hr);
      else if (FAILED(wait11_hr))
         snprintf(why, sizeof(why), "step=submit11 hr=0x%08lx", (unsigned long)wait11_hr);
      else if (FAILED(pass_hr) || pass.queue == NULL)
         snprintf(why, sizeof(why), "step=queue hr=0x%08lx", (unsigned long)pass_hr);
      else if (early_status == S_OK)
         snprintf(why, sizeof(why), "step=early_complete status=0x%08lx", (unsigned long)early_status);
      else if (late_status != S_OK)
         snprintf(why, sizeof(why), "step=query status=0x%08lx timeout=%u ms", (unsigned long)late_status,
                  (unsigned)D12P_SF_WAIT_MS);
      else if (FAILED(sig12_hr))
         snprintf(why, sizeof(why), "step=signal12 hr=0x%08lx", (unsigned long)sig12_hr);
      else if (completed12 < 1)
         snprintf(why, sizeof(why), "step=completed value=%llu", (unsigned long long)completed12);
      else
         snprintf(why, sizeof(why), "step=compare diff=%llu", (unsigned long long)diff);
      ok = early_status != S_OK && late_status == S_OK && SUCCEEDED(sig12_hr) && completed12 >= 1 &&
           diff == 0;
      d12p_test("fence_12_to_11", ok, ok ? "" : why);
   }
   free(pat);
   if (nt != NULL)
      CloseHandle(nt);
   if (query != NULL)
      query->lpVtbl->Release(query);
   if (staging != NULL)
      staging->lpVtbl->Release(staging);
   if (defbuf != NULL)
      defbuf->lpVtbl->Release(defbuf);
   if (f11 != NULL)
      f11->lpVtbl->Release(f11);
   if (f12 != NULL)
      f12->lpVtbl->Release(f12);
   if (ctx4 != NULL)
      ctx4->lpVtbl->Release(ctx4);
   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   d12p_draw_pass_destroy(&pass);
}

/* fence_cross_adapter：带跨适配器标志的共享栅栏建一次，只记录 hr（恒 PASS、计入 pass） */
static void
d12p_sf_cross_adapter(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   ID3D12Fence *fence = NULL;
   HRESULT hr;

   (void)ctx;
   hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_SHARED | D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER,
                                 &IID_ID3D12Fence, (void **)&fence);
   printf(D12P_SF_TAG " a%u test=fence_cross_adapter flags=0x%x hr=0x%08lx completed=%llu\n", idx,
          (unsigned)(D3D12_FENCE_FLAG_SHARED | D3D12_FENCE_FLAG_SHARED_CROSS_ADAPTER), (unsigned long)hr,
          SUCCEEDED(hr) && fence != NULL ? (unsigned long long)fence->lpVtbl->GetCompletedValue(fence)
                                         : 0ull);
   if (fence != NULL)
      fence->lpVtbl->Release(fence);
   d12p_test("fence_cross_adapter", 1, ""); /* 只记录：hr 在上面的行里 */
}

/* ---- 子进程 ------------------------------------------------------------------ */

/* -childnoise 只供自测：往标准错误写不少于 bytes 字节的整行填充，位置与开发板上驱动经
 * 标准错误写出详细日志的时段相同（建好设备之后、打开栅栏之前）。用来检验父进程在等
 * "已打开"期间照样读走子进程的输出：不读时子进程写满管道缓冲后在这里阻塞。 */
static void
d12p_sf_child_noise(unsigned bytes)
{
   unsigned done = 0, n = 0;

   while (done < bytes) {
      const int len = fprintf(stderr, "childnoise %06u ................................................"
                                      "................................\n", n++);

      if (len <= 0)
         break;
      done += (unsigned)len;
   }
   fflush(stderr);
}

/* -sharefencechild（内部参数，由 -sharefence 父进程起）：同一 LUID 适配器自建 11_0 设备
 * 与直接队列，打开共享栅栏与共享缓冲，SetEventOnCompletion(2) 之后在队列上 Wait(1)、录
 * 一条把图样写进共享缓冲的拷贝、Signal(2)，等完成事件后按结果退出。单行纪律：正常只打
 * 一条关键行 D12P-SHAREFENCECHILD <名> PASS|FAIL step=<步> hr=… completed=<栅栏值>
 * （stdout 不缓冲，被终止时已写的行还在）。退出码 0 = PASS、1 = FAIL。 */
static int
d12p_sf_child_run(void)
{
   const char *step = "adapter";
   LUID luid;
   ID3D12Device *dev = NULL;
   ID3D12CommandQueue *q = NULL;
   ID3D12Fence *fence = NULL;
   ID3D12Resource *sbuf = NULL, *up = NULL;
   D12P_DRAW_PASS pass;
   ID3D12CommandList *lists[1];
   HANDLE ev = NULL;
   HRESULT hr = S_OK;
   UINT64 completed = 0;
   int ok = 0;

   setvbuf(stdout, NULL, _IONBF, 0);
   memset(&pass, 0, sizeof(pass));
   luid.HighPart = (LONG)d12p_sf_child_luid_hi;
   luid.LowPart = (DWORD)d12p_sf_child_luid_lo;
   hr = d12p_share_child_device(&luid, &dev, &q, &step);
   if (SUCCEEDED(hr) && d12p_sf_childnoise_bytes > 0)
      d12p_sf_child_noise(d12p_sf_childnoise_bytes);
   /* -childdelay 只供自测：把打开栅栏的时刻推后，检验父进程的 5 秒栅栏等待从收到
    * "已打开"事件之后算，而不是把子进程的启动时间算进去 */
   if (SUCCEEDED(hr) && d12p_sf_childdelay_ms > 0)
      Sleep(d12p_sf_childdelay_ms);
   if (SUCCEEDED(hr)) {
      step = "open_fence";
      hr = dev->lpVtbl->OpenSharedHandle(dev, (HANDLE)(uintptr_t)d12p_sf_child_fence, &IID_ID3D12Fence,
                                         (void **)&fence);
   }
   /* 打开栅栏之后立即报"栅栏已打开"：父进程收到它才发 1、才开始 5 秒的栅栏等待 */
   if (SUCCEEDED(hr) && fence != NULL) {
      step = "ready";
      if (!SetEvent((HANDLE)(uintptr_t)d12p_sf_child_ready))
         hr = HRESULT_FROM_WIN32(GetLastError());
   }
   if (SUCCEEDED(hr) && fence != NULL) {
      step = "open_buffer";
      hr = dev->lpVtbl->OpenSharedHandle(dev, (HANDLE)(uintptr_t)d12p_sf_child_buf, &IID_ID3D12Resource,
                                         (void **)&sbuf);
   }
   if (SUCCEEDED(hr) && sbuf != NULL) {
      step = "upload";
      hr = d12p_share_upload_bytes(dev, D12P_SF_BUF_BYTES, d12p_sf_child_seed, &up);
   }
   if (SUCCEEDED(hr) && up != NULL) {
      step = "run";
      hr = d12p_draw_pass_create(dev, &pass);
   }
   if (SUCCEEDED(hr) && pass.list != NULL) {
      ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      if (ev == NULL)
         hr = E_FAIL;
   }
   /* 置好完成事件再排 Wait：事件先于队列上的 Signal(2)，不漏过 */
   if (SUCCEEDED(hr) && ev != NULL)
      hr = fence->lpVtbl->SetEventOnCompletion(fence, 2, ev);
   if (SUCCEEDED(hr) && ev != NULL) {
      step = "queue_wait";
      hr = q->lpVtbl->Wait(q, fence, 1);
   }
   if (SUCCEEDED(hr) && pass.list != NULL) {
      pass.list->lpVtbl->CopyBufferRegion(pass.list, sbuf, 0, up, 0, D12P_SF_BUF_BYTES);
      hr = pass.list->lpVtbl->Close(pass.list);
      if (FAILED(hr))
         step = "run";
   }
   if (SUCCEEDED(hr) && pass.list != NULL) {
      lists[0] = (ID3D12CommandList *)pass.list;
      q->lpVtbl->ExecuteCommandLists(q, 1, lists);
      step = "queue_signal";
      hr = q->lpVtbl->Signal(q, fence, 2);
   }
   if (SUCCEEDED(hr) && ev != NULL) {
      step = "wait";
      /* 上限 5 秒：父进程死了或栅栏没有到 2 时不挂住 */
      if (WaitForSingleObject(ev, D12P_SF_WAIT_MS) != WAIT_OBJECT_0)
         hr = E_FAIL;
      completed = fence->lpVtbl->GetCompletedValue(fence);
   }
   ok = SUCCEEDED(hr) && completed >= 2;
   if (ok)
      printf(D12P_SF_CHILD_TAG " %s PASS step=all hr=0x0 completed=%llu\n", d12p_sf_child_name,
             (unsigned long long)completed);
   else
      printf(D12P_SF_CHILD_TAG " %s FAIL step=%s hr=0x%08lx completed=%llu\n", d12p_sf_child_name, step,
             (unsigned long)hr, (unsigned long long)completed);
   if (ev != NULL)
      CloseHandle(ev);
   if (pass.list != NULL)
      pass.list->lpVtbl->Release(pass.list);
   if (pass.alloc != NULL)
      pass.alloc->lpVtbl->Release(pass.alloc);
   if (pass.queue != NULL)
      pass.queue->lpVtbl->Release(pass.queue);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (sbuf != NULL)
      sbuf->lpVtbl->Release(sbuf);
   if (fence != NULL)
      fence->lpVtbl->Release(fence);
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (dev != NULL)
      dev->lpVtbl->Release(dev);
   return ok ? 0 : 1;
}

/* ---- 组 ---------------------------------------------------------------------- */

/* -sharefence 的四个子测试，按运行次序 */
static const D12P_SUBTEST d12p_sf_tests[] = {
   { "fence_child", NULL, d12p_sf_fence_child },
   { "fence_11_to_12", NULL, d12p_sf_11_to_12 },
   { "fence_12_to_11", NULL, d12p_sf_12_to_11 },
   { "fence_cross_adapter", NULL, d12p_sf_cross_adapter },
};
static const D12P_GROUP d12p_sf_group = {
   d12p_sf_tests, (unsigned)(sizeof(d12p_sf_tests) / sizeof(d12p_sf_tests[0])), NULL,
};

/* 运行 -sharefence：经图形组的运行器跑四个子测试。设备建在 11_0 上，换设备与整组 SKIP
 * 的规则与 -present 相同（适配器最高只到核心级或给了 -core 时整组 SKIP reason=core_level） */
static void
d12p_sharefence_run(PfnD3D12CreateDevice create12)
{
   d12p_gfx_run_group(create12, &d12p_sf_group);
}

#endif /* D12PROBE_SHAREFENCE_H */
