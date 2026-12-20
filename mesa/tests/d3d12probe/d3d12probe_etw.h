/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_etw.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -etw 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在共用的小工具与 -present 组之后包含一次，不单独编译。用那里的
 * 判定（d12p_test、d12p_test_skip）、建设备与整组的运行器（d12p_create12、
 * d12p_gfx_run_group：设备建在 11_0 上，适配器最高只到核心级或给了 -core 时整组
 * SKIP 并写 reason=core_level）、计时（d12p_ticks、d12p_us_since）、缓冲与纹理的建法
 * （d12p_buffer_desc、d12p_buffer_create、d12p_tex_texture_desc、d12p_tex_committed、
 * d12p_tex_alloc_info、d12p_tex_desc_heap）、直接队列（d12p_queue_create）、执行与
 * 等待（D12P_CMD_RUN、d12p_cmd_execute_wait、d12p_cmd_run_why）。
 *
 * 本组为分配日志与 PIX 标记的采集准备对象：在每个目标适配器上建一组大小已知的对象并保持
 * 一段时间，让开发板上的 ETW 会话与 rundown 能采到每个分配；中途释放一个放置缓冲，
 * 采到一次解除；再在一个直接命令列表与队列上各调一遍 BeginEvent、SetMarker 与 EndEvent，
 * 两次标记之间录一次 CopyBufferRegion。本组不开窗口，不画任何东西。
 *
 * 三个子测试按次序运行，前一个留下的对象由后一个使用：
 *   etw_objects  建堆、两个放置缓冲、两个提交缓冲、一张提交纹理、一个描述符堆与一个
 *                查询堆，每建一个打印一行 obj 行；全部建成为通过。
 *   etw_hold     等 2000 ms，释放 placed_buf1 并打印 released=placed_buf1，再等 -hold
 *                毫秒（缺省 10000，-hold 0 不等），释放全部对象并打印 released=all；
 *                设备没有移除为通过。
 *   etw_markers  在直接命令列表与直接队列上各调一遍 PIX 标记，列表的两次标记之间录一次
 *                256 字节的 CopyBufferRegion；执行、等栅栏，设备没有移除且栅栏完成为通过。
 *
 * 给了 -Luid 时只在这个 LUID 的适配器上运行三个子测试；它不在目标适配器里时写一行原因、
 * 计一次失败，不建设备。图形组的运行器仍在其余目标适配器上建一台 11_0 设备并查等级，
 * 随即释放，不建采集对象，不等待。
 *
 * 看门狗套在整组外面，限时按要运行的适配器数 n 计：max(60000, n × (2000 + hold) + 30000)
 * 毫秒。每个适配器保持 2000 + hold 毫秒，另留 30000 毫秒给建设备、建对象与执行。超时
 * 打印 WATCHDOG 与 RESULT 后以退出码 4 终止进程。
 */
#ifndef D12PROBE_ETW_H
#define D12PROBE_ETW_H

#define D12P_ETW_TAG "D12P-ETW"

/* 采集对象的参数：堆的大小与对齐取开发板实测的分配（262144 字节、对齐 65536），其余
 * 对象取固定的大小（放置缓冲放在偏移 0 与 65536，纹理 256×256 的 RGBA8 是 262144 字节） */
#define D12P_ETW_HEAP_BYTES   262144ull
#define D12P_ETW_HEAP_ALIGN   65536ull
#define D12P_ETW_BUF_BYTES    65536ull
#define D12P_ETW_TEX_W        256u
#define D12P_ETW_TEX_H        256u
#define D12P_ETW_DESC_COUNT   1024u
#define D12P_ETW_QUERY_COUNT  16u

/* 标记子测试录进回读缓冲的字节数 */
#define D12P_ETW_MARK_BYTES 256u

/* -hold 的缺省值与上限（毫秒）。上限与其它组的看门狗范围相同，避免把采集窗口拉得
 * 比开发板的采集脚本更长 */
#define D12P_ETW_HOLD_DEFAULT 10000u
#define D12P_ETW_HOLD_MAX     600000u
/* 释放 placed_buf1 之前先保持的时间：让采集窗口先看到全部对象 */
#define D12P_ETW_RELEASE_WAIT 2000u

/* 看门狗的下限与余量（毫秒）：余量给建设备、建对象与一次执行 */
#define D12P_ETW_WD_DEFAULT 60000u
#define D12P_ETW_WD_MARGIN  30000u

/* 看门狗的限时（毫秒）：max(60000, n × (2000 + hold) + 30000)，n 是要运行的适配器数。
 * 写成常量表达式，下面的 _Static_assert 在编译时核对算式。 */
#define D12P_ETW_WD_CALC(n, hold)                                                                         \
   ((unsigned long long)(n) * ((unsigned long long)D12P_ETW_RELEASE_WAIT + (unsigned long long)(hold)) +    \
                  D12P_ETW_WD_MARGIN >                                                                      \
          (unsigned long long)D12P_ETW_WD_DEFAULT                                                           \
       ? (unsigned long long)(n) * ((unsigned long long)D12P_ETW_RELEASE_WAIT + (unsigned long long)(hold)) + \
            D12P_ETW_WD_MARGIN                                                                              \
       : (unsigned long long)D12P_ETW_WD_DEFAULT)

/* 离线用例：1 个适配器、hold 0；2 个适配器、hold 40000；1 个适配器、hold 40000 */
_Static_assert(D12P_ETW_WD_CALC(1u, 0u) == 60000ull, "etw watchdog: 1 adapter, hold 0");
_Static_assert(D12P_ETW_WD_CALC(2u, 40000u) == 114000ull, "etw watchdog: 2 adapters, hold 40000");
_Static_assert(D12P_ETW_WD_CALC(1u, 40000u) == 72000ull, "etw watchdog: 1 adapter, hold 40000");

/* -Luid 的取值。定义在 d3d12probe_video.h，该文件在本文件之后包含；这里是同一内部链接
 * 变量的暂定定义，与那里的定义指同一个对象 */
static int g_vluid_given;
static uint32_t g_vluid_hi;
static uint32_t g_vluid_lo;

static int g_etw;                                  /* -etw：分配日志的采集对象 */
static unsigned g_etw_hold = D12P_ETW_HOLD_DEFAULT; /* -hold <ms>，0～600000 */

/* 本组看门狗的限时。结果超过 WaitForSingleObject 的有限上限时取该上限（INFINITE 之前
 * 一个值）；n 与 hold 都有上限（D12P_MAX_AD、D12P_ETW_HOLD_MAX），实际不会到达。 */
static DWORD
d12p_etw_wd_ms(unsigned nad, unsigned hold)
{
   const unsigned long long ms = D12P_ETW_WD_CALC(nad, hold);

   return ms >= (unsigned long long)INFINITE ? INFINITE - 1u : (DWORD)ms;
}

/* ---- 看门狗 ---------------------------------------------------------------- */

typedef struct D12P_ETW_WD {
   HANDLE stop;
   HANDLE thread;
   DWORD ms; /* 限时，见 d12p_etw_wd_ms */
} D12P_ETW_WD;

static unsigned long long g_etw_wd_t0;
static volatile unsigned g_etw_wd_idx;
static const char *volatile g_etw_wd_test = "start";
static const char *volatile g_etw_wd_step = "start";

static void
d12p_etw_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_etw_wd_idx = idx;
   g_etw_wd_test = test;
   g_etw_wd_step = step;
}

static DWORD WINAPI
d12p_etw_watchdog(LPVOID arg)
{
   D12P_ETW_WD *wd = (D12P_ETW_WD *)arg;

   if (WaitForSingleObject(wd->stop, wd->ms) == WAIT_TIMEOUT) {
      printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu limit_ms=%lu\n", D12P_ETW_TAG, g_etw_wd_idx,
             g_etw_wd_test, g_etw_wd_step, d12p_us_since(g_etw_wd_t0) / 1000ull, (unsigned long)wd->ms);
      printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
      /* 主线程可能阻塞在驱动调用或 -hold 的等待里：不运行 DLL 卸载与 atexit */
      TerminateProcess(GetCurrentProcess(), 4);
   }
   return 0;
}

static int
d12p_etw_wd_start(D12P_ETW_WD *wd, DWORD ms)
{
   memset(wd, 0, sizeof(*wd));
   wd->ms = ms;
   g_etw_wd_t0 = d12p_ticks();
   d12p_etw_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_etw_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_etw_wd_stop(D12P_ETW_WD *wd)
{
   if (wd->stop != NULL)
      SetEvent(wd->stop);
   if (wd->thread != NULL) {
      WaitForSingleObject(wd->thread, 1000u);
      CloseHandle(wd->thread);
   }
   if (wd->stop != NULL)
      CloseHandle(wd->stop);
   memset(wd, 0, sizeof(*wd));
}

/* ---- 采集对象 -------------------------------------------------------------- */

/* 本组保持的对象。owner 是建出它们的设备；运行器在子测试之间换设备时，后一个子测试
 * 据它发现对象已不属于当前设备并释放，不让旧设备的对象留在进程里。 */
typedef struct D12P_ETW_OBJS {
   ID3D12Device *owner;
   ID3D12Heap *heap;
   ID3D12Resource *placed0;
   ID3D12Resource *placed1;
   ID3D12Resource *committed_buf;
   ID3D12Resource *upload_buf;
   ID3D12Resource *committed_tex;
   ID3D12DescriptorHeap *desc_heap;
   ID3D12QueryHeap *query_heap;
} D12P_ETW_OBJS;

static D12P_ETW_OBJS d12p_etw_objs;

/* 释放一个对象之前把指针清空，再按相反次序释放其余对象 */
static void
d12p_etw_release_all(void)
{
   D12P_ETW_OBJS *o = &d12p_etw_objs;

   if (o->query_heap != NULL)
      o->query_heap->lpVtbl->Release(o->query_heap);
   if (o->desc_heap != NULL)
      o->desc_heap->lpVtbl->Release(o->desc_heap);
   if (o->committed_tex != NULL)
      o->committed_tex->lpVtbl->Release(o->committed_tex);
   if (o->upload_buf != NULL)
      o->upload_buf->lpVtbl->Release(o->upload_buf);
   if (o->committed_buf != NULL)
      o->committed_buf->lpVtbl->Release(o->committed_buf);
   if (o->placed1 != NULL)
      o->placed1->lpVtbl->Release(o->placed1);
   if (o->placed0 != NULL)
      o->placed0->lpVtbl->Release(o->placed0);
   if (o->heap != NULL)
      o->heap->lpVtbl->Release(o->heap);
   memset(o, 0, sizeof(*o));
}

/* 一行对象读数。不是资源（描述符堆、查询堆）的对象没有分配大小与地址，size 与 va 写 0 */
static void
d12p_etw_obj_line(unsigned idx, const char *name, HRESULT hr, UINT64 size, UINT64 offset, UINT64 va)
{
   printf("%s a%u obj=%s hr=0x%08lx size=%llu offset=%llu va=0x%016llx\n", D12P_ETW_TAG, idx, name,
          (unsigned long)hr, (unsigned long long)size, (unsigned long long)offset, (unsigned long long)va);
}

/* 一个默认堆：大小 262144、对齐 65536、只放缓冲 */
static HRESULT
d12p_etw_heap(ID3D12Device *dev, ID3D12Heap **out)
{
   D3D12_HEAP_DESC desc;

   memset(&desc, 0, sizeof(desc));
   desc.SizeInBytes = D12P_ETW_HEAP_BYTES;
   desc.Properties.Type = D3D12_HEAP_TYPE_DEFAULT;
   desc.Properties.CreationNodeMask = 1;
   desc.Properties.VisibleNodeMask = 1;
   desc.Alignment = D12P_ETW_HEAP_ALIGN;
   desc.Flags = D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS;
   *out = NULL;
   return dev->lpVtbl->CreateHeap(dev, &desc, &IID_ID3D12Heap, (void **)out);
}

/* etw_objects：建一组大小已知的对象并留在本组，供开发板上的 ETW 会话与 rundown 采集 */
static void
d12p_etw_objects(unsigned idx, ID3D12Device *dev)
{
   D12P_ETW_OBJS *o = &d12p_etw_objs;
   D3D12_QUERY_HEAP_DESC qd;
   D3D12_RESOURCE_DESC bdesc, tdesc;
   UINT64 size = 0ull, align = 0ull, addr = 0ull;
   char why[192] = "";
   int ok = 1;
   HRESULT hr;

   /* 上一个子测试没有走完（设备被换掉）时先释放旧对象，免得留在旧设备上 */
   if (o->owner != NULL)
      d12p_etw_release_all();
   o->owner = dev;

   /* 堆：DEFAULT、只放缓冲、262144 字节、对齐 65536 */
   d12p_etw_wd_mark(idx, "etw_objects", "heap");
   hr = d12p_etw_heap(dev, &o->heap);
   d12p_etw_obj_line(idx, "heap", hr, D12P_ETW_HEAP_BYTES, 0ull, 0ull);
   if (FAILED(hr) || o->heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=heap size=%llu align=%llu hr=0x%08lx",
               (unsigned long long)D12P_ETW_HEAP_BYTES, (unsigned long long)D12P_ETW_HEAP_ALIGN,
               (unsigned long)hr);
   }

   /* 两个放置缓冲：65536 字节，偏移 0 与 65536。大小取同一描述的分配信息 */
   d12p_buffer_desc(&bdesc, D12P_ETW_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE);
   for (unsigned i = 0; ok && i < 2; i++) {
      const UINT64 offset = (UINT64)i * D12P_ETW_BUF_BYTES;
      ID3D12Resource **res = i == 0 ? &o->placed0 : &o->placed1;
      const char *name = i == 0 ? "placed_buf0" : "placed_buf1";

      d12p_etw_wd_mark(idx, "etw_objects", name);
      hr = dev->lpVtbl->CreatePlacedResource(dev, o->heap, offset, &bdesc, D3D12_RESOURCE_STATE_COMMON, NULL,
                                             &IID_ID3D12Resource, (void **)res);
      if (SUCCEEDED(hr) && *res != NULL) {
         addr = (*res)->lpVtbl->GetGPUVirtualAddress(*res);
         if (d12p_tex_alloc_info(dev, &bdesc, &size, &align) != S_OK)
            size = 0ull;
      } else {
         size = 0ull;
         addr = 0ull;
      }
      d12p_etw_obj_line(idx, name, hr, size, offset, addr);
      if (FAILED(hr) || *res == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "obj=%s offset=%llu hr=0x%08lx", name, (unsigned long long)offset,
                  (unsigned long)hr);
      }
   }

   /* 两个提交缓冲：默认堆 65536 字节与上传堆 65536 字节 */
   d12p_etw_wd_mark(idx, "etw_objects", "committed_buf");
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_ETW_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE,
                           &o->committed_buf);
   size = 0ull;
   addr = 0ull;
   if (SUCCEEDED(hr) && o->committed_buf != NULL) {
      addr = o->committed_buf->lpVtbl->GetGPUVirtualAddress(o->committed_buf);
      if (d12p_tex_alloc_info(dev, &bdesc, &size, &align) != S_OK)
         size = 0ull;
   }
   d12p_etw_obj_line(idx, "committed_buf", hr, size, 0ull, addr);
   if (FAILED(hr) || o->committed_buf == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=committed_buf hr=0x%08lx", (unsigned long)hr);
   }

   d12p_etw_wd_mark(idx, "etw_objects", "upload_buf");
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_ETW_BUF_BYTES, D3D12_RESOURCE_FLAG_NONE,
                           &o->upload_buf);
   size = 0ull;
   addr = 0ull;
   if (SUCCEEDED(hr) && o->upload_buf != NULL) {
      addr = o->upload_buf->lpVtbl->GetGPUVirtualAddress(o->upload_buf);
      if (d12p_tex_alloc_info(dev, &bdesc, &size, &align) != S_OK)
         size = 0ull;
   }
   d12p_etw_obj_line(idx, "upload_buf", hr, size, 0ull, addr);
   if (FAILED(hr) || o->upload_buf == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=upload_buf hr=0x%08lx", (unsigned long)hr);
   }

   /* 一张提交纹理：256×256 的 R8G8B8A8_UNORM，非缓冲对象的地址写 0 */
   d12p_etw_wd_mark(idx, "etw_objects", "committed_tex");
   d12p_tex_texture_desc(&tdesc, D3D12_RESOURCE_DIMENSION_TEXTURE2D, D12P_ETW_TEX_W, D12P_ETW_TEX_H, 1, 1,
                        DXGI_FORMAT_R8G8B8A8_UNORM, 1, D3D12_RESOURCE_FLAG_NONE);
   hr = d12p_tex_committed(dev, &tdesc, &o->committed_tex);
   size = 0ull;
   if (SUCCEEDED(hr) && o->committed_tex != NULL) {
      if (d12p_tex_alloc_info(dev, &tdesc, &size, &align) != S_OK)
         size = 0ull;
   }
   d12p_etw_obj_line(idx, "committed_tex", hr, size, 0ull, 0ull);
   if (FAILED(hr) || o->committed_tex == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=committed_tex %ux%u hr=0x%08lx", D12P_ETW_TEX_W, D12P_ETW_TEX_H,
               (unsigned long)hr);
   }

   /* 描述符堆与查询堆没有分配大小与地址，size 与 va 写 0 */
   d12p_etw_wd_mark(idx, "etw_objects", "desc_heap");
   hr = d12p_tex_desc_heap(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_ETW_DESC_COUNT,
                           D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &o->desc_heap);
   d12p_etw_obj_line(idx, "desc_heap", hr, 0ull, 0ull, 0ull);
   if (FAILED(hr) || o->desc_heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=desc_heap count=%u hr=0x%08lx", D12P_ETW_DESC_COUNT, (unsigned long)hr);
   }

   d12p_etw_wd_mark(idx, "etw_objects", "query_heap");
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
   qd.Count = D12P_ETW_QUERY_COUNT;
   qd.NodeMask = 0;
   hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&o->query_heap);
   d12p_etw_obj_line(idx, "query_heap", hr, 0ull, 0ull, 0ull);
   if (FAILED(hr) || o->query_heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "obj=query_heap count=%u hr=0x%08lx", D12P_ETW_QUERY_COUNT,
               (unsigned long)hr);
   }

   d12p_test("etw_objects", ok, why);
}

/* etw_hold：等 2000 ms，释放 placed_buf1，再等 -hold 毫秒，最后释放全部对象 */
static void
d12p_etw_hold(unsigned idx, ID3D12Device *dev)
{
   D12P_ETW_OBJS *o = &d12p_etw_objs;
   char why[192] = "";
   HRESULT removed = S_OK;

   if (o->owner != dev) {
      /* 运行器换过设备：上一次建的对象不在当前设备上，释放之后按未建成判定 */
      if (o->owner != NULL)
         d12p_etw_release_all();
      d12p_test("etw_hold", 0, "objects were created on a device that is no longer current");
      return;
   }

   d12p_etw_wd_mark(idx, "etw_hold", "wait_before_release");
   Sleep(D12P_ETW_RELEASE_WAIT);
   if (o->placed1 != NULL) {
      o->placed1->lpVtbl->Release(o->placed1);
      o->placed1 = NULL;
   }
   printf("%s a%u released=placed_buf1 t=%llu ms\n", D12P_ETW_TAG, idx, d12p_us_since(g_etw_wd_t0) / 1000ull);

   /* -hold 0 不等；其余取值按毫秒等待 */
   d12p_etw_wd_mark(idx, "etw_hold", "hold");
   if (g_etw_hold != 0u)
      Sleep((DWORD)g_etw_hold);

   d12p_etw_wd_mark(idx, "etw_hold", "release_all");
   d12p_etw_release_all();
   printf("%s a%u released=all t=%llu ms\n", D12P_ETW_TAG, idx, d12p_us_since(g_etw_wd_t0) / 1000ull);

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (removed != S_OK)
      snprintf(why, sizeof(why), "device removed during hold reason=0x%08lx", (unsigned long)removed);
   d12p_test("etw_hold", why[0] == '\0', why);
}

/* 一次标记子测试用的 256 字节对象：源是默认堆、目的是回读堆 */
static HRESULT
d12p_etw_marker_buffers(ID3D12Device *dev, ID3D12Resource **src, ID3D12Resource **dst)
{
   HRESULT hr;

   *src = NULL;
   *dst = NULL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_ETW_MARK_BYTES, D3D12_RESOURCE_FLAG_NONE, src);
   if (FAILED(hr) || *src == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_ETW_MARK_BYTES, D3D12_RESOURCE_FLAG_NONE, dst);
   return (SUCCEEDED(hr) && *dst != NULL) ? S_OK : (FAILED(hr) ? hr : E_FAIL);
}

/* etw_markers：列表与队列上各一遍 PIX 标记，列表的两次标记之间录一次拷贝 */
static void
d12p_etw_markers(unsigned idx, ID3D12Device *dev)
{
   /* 元数据 0 是 PIX 的事件类型，数据是宽字符串 [SDK: um/d3d12.h]；同一包
    * 宽字符串在列表与队列上各用一次 */
   static const WCHAR evt[] = L"rk-etw";
   static const WCHAR mark[] = L"rk-mark";
   ID3D12CommandQueue *q = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *cl = NULL;
   ID3D12Resource *src = NULL, *dst = NULL;
   D12P_CMD_RUN run;
   char why[192] = "";
   HRESULT hr, qhr, ahr, lhr, cbr_hr = E_FAIL;
   HRESULT removed;

   memset(&run, 0, sizeof(run));
   d12p_etw_wd_mark(idx, "etw_markers", "queue");
   qhr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &q);
   ahr = q == NULL ? E_FAIL : dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                                  &IID_ID3D12CommandAllocator, (void **)&alloc);
   lhr = E_FAIL;
   if (SUCCEEDED(ahr) && alloc != NULL)
      lhr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL,
                                           &IID_ID3D12GraphicsCommandList, (void **)&cl);
   if (SUCCEEDED(lhr) && cl != NULL)
      cbr_hr = d12p_etw_marker_buffers(dev, &src, &dst);

   if (SUCCEEDED(cbr_hr)) {
      d12p_etw_wd_mark(idx, "etw_markers", "record");
      cl->lpVtbl->BeginEvent(cl, 0, (const void *)evt, (UINT)sizeof(evt));
      cl->lpVtbl->SetMarker(cl, 0, (const void *)mark, (UINT)sizeof(mark));
      cl->lpVtbl->CopyBufferRegion(cl, dst, 0ull, src, 0ull, D12P_ETW_MARK_BYTES);
      cl->lpVtbl->EndEvent(cl);
      hr = cl->lpVtbl->Close(cl);
      if (FAILED(hr))
         cbr_hr = hr;
   }

   if (SUCCEEDED(cbr_hr)) {
      d12p_etw_wd_mark(idx, "etw_markers", "queue_markers");
      q->lpVtbl->BeginEvent(q, 0, (const void *)evt, (UINT)sizeof(evt));
      q->lpVtbl->SetMarker(q, 0, (const void *)mark, (UINT)sizeof(mark));
      q->lpVtbl->EndEvent(q);
      d12p_etw_wd_mark(idx, "etw_markers", "execute");
      d12p_cmd_execute_wait(dev, q, cl, &run);
   } else {
      run.wait = WAIT_FAILED;
   }

   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   printf("%s a%u test=etw_markers queue_hr=0x%08lx alloc_hr=0x%08lx list_hr=0x%08lx record_hr=0x%08lx "
          "bytes=%u fence_hr=0x%08lx signal_hr=0x%08lx set_event_hr=0x%08lx wait=%lu removed=0x%08lx\n",
          D12P_ETW_TAG, idx, (unsigned long)qhr, (unsigned long)ahr, (unsigned long)lhr,
          (unsigned long)cbr_hr, D12P_ETW_MARK_BYTES, (unsigned long)run.fence_hr,
          (unsigned long)run.signal_hr, (unsigned long)run.set_hr, (unsigned long)run.wait,
          (unsigned long)removed);

   if (FAILED(qhr) || q == NULL)
      snprintf(why, sizeof(why), "queue_hr=0x%08lx", (unsigned long)qhr);
   else if (FAILED(ahr) || alloc == NULL)
      snprintf(why, sizeof(why), "alloc_hr=0x%08lx", (unsigned long)ahr);
   else if (FAILED(lhr) || cl == NULL)
      snprintf(why, sizeof(why), "list_hr=0x%08lx", (unsigned long)lhr);
   else if (FAILED(cbr_hr))
      snprintf(why, sizeof(why), "record_hr=0x%08lx bytes=%u", (unsigned long)cbr_hr, D12P_ETW_MARK_BYTES);
   else
      d12p_cmd_run_why(&run, why, sizeof(why));
   if (why[0] == '\0' && removed != S_OK)
      snprintf(why, sizeof(why), "device removed reason=0x%08lx", (unsigned long)removed);

   if (cl != NULL)
      cl->lpVtbl->Release(cl);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (q != NULL)
      q->lpVtbl->Release(q);
   if (dst != NULL)
      dst->lpVtbl->Release(dst);
   if (src != NULL)
      src->lpVtbl->Release(src);
   d12p_test("etw_markers", why[0] == '\0', why);
}

static const D12P_SUBTEST d12p_etw_tests[] = {
   { "etw_objects", d12p_etw_objects, NULL },
   { "etw_hold", d12p_etw_hold, NULL },
   { "etw_markers", d12p_etw_markers, NULL },
};

/* 第 i 个适配器是不是本组的目标：与图形组的运行器相同，只取硬件适配器（给 -warp 时表里
 * 只有 WARP）；给了 -Luid 时另要 LUID 相同 */
static int
d12p_etw_target(unsigned i)
{
   if (!g_warp && g_ad[i].software)
      return 0;
   if (g_vluid_given &&
       ((uint32_t)g_ad[i].luid.HighPart != g_vluid_hi || (uint32_t)g_ad[i].luid.LowPart != g_vluid_lo))
      return 0;
   return 1;
}

/* 运行器建好设备之后的门槛：-Luid 以外的适配器不运行子测试 */
static int
d12p_etw_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   (void)dev;
   (void)ctx;
   return d12p_etw_target(idx - 1u);
}

static const D12P_GROUP d12p_etw_group = {
   d12p_etw_tests, (unsigned)(sizeof(d12p_etw_tests) / sizeof(d12p_etw_tests[0])), d12p_etw_gate,
};

/* 运行 -etw 组：经图形组的运行器建设备与运行三个子测试，外面套一层看门狗，限时按目标
 * 适配器数计。-Luid 不在目标适配器里时写原因并计一次失败。看门狗建不成时三个子测试在
 * 全部目标适配器上打 SKIP reason=no_watchdog。 */
static int
d12p_etw_run(PfnD3D12CreateDevice create12)
{
   D12P_ETW_WD wd;
   unsigned targets = 0;
   DWORD ms;
   int ran;

   for (unsigned i = 0; i < g_nad; i++)
      targets += (unsigned)d12p_etw_target(i);
   if (targets == 0) {
      if (g_vluid_given)
         fprintf(stderr, "d3d12probe: -etw found no target adapter with luid=%x:%x (warp=%d)\n",
                 (unsigned)g_vluid_hi, (unsigned)g_vluid_lo, g_warp);
      else
         fprintf(stderr, "d3d12probe: -etw found no target adapter (warp=%d)\n", g_warp);
      g_fail++;
      return 0;
   }
   ms = d12p_etw_wd_ms(targets, g_etw_hold);
   printf("%s plan adapters=%u hold_ms=%u limit_ms=%lu\n", D12P_ETW_TAG, targets, g_etw_hold,
          (unsigned long)ms);

   if (!d12p_etw_wd_start(&wd, ms)) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_ETW_TAG);
      for (unsigned i = 0; i < g_nad; i++) {
         if (!d12p_etw_target(i))
            continue;
         for (unsigned t = 0; t < d12p_etw_group.n; t++)
            d12p_test_skip(d12p_etw_group.tests[t].name, i + 1u, "no_watchdog");
      }
      return 0;
   }
   ran = d12p_gfx_run_group(create12, &d12p_etw_group);
   d12p_etw_wd_stop(&wd);
   return ran;
}

#endif
