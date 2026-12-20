/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_rtas.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-P12X
 *
 * d3d12probe 的 -rtas 组：加速结构的预建大小、构建、构建后信息、拷贝与更新。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_tile.h 之后包含一次，不单独编译。用那里的判定
 * （d12p_test、d12p_test_skip、d12p_skip_line）、能力与换设备（d12p_devcaps、
 * d12p_caps_line、d12p_gfx_ensure_device）、最高着色器模型（d12p_highest_sm）、缓冲与
 * 队列的建法（d12p_buffer_desc、d12p_queue_create）、执行等待（d12p_cmd_execute_wait、
 * d12p_cmd_stage_why）、整资源转换（d12p_compute_transition）与看门狗限时（d12p_share_ms）。
 *
 * 场景（-rq 组共用本文件的建法与构建函数）：底层结构 0 两份几何，各一个
 * R32G32B32_FLOAT、无索引的三角形，几何 0 带 OPAQUE、几何 1 不带；底层结构 1 一个
 * D3D12_RAYTRACING_AABB，不带 OPAQUE；顶层结构 4 个实例，InstanceID、掩码、缩放与平移取自
 * 下面的实例表。光线查询的期望值由同一份实例表算出。
 *
 * 加速结构的缓冲按 DXR 的"Acceleration structure memory restrictions"建：默认堆、带
 * ALLOW_UNORDERED_ACCESS、初始状态就是 RAYTRACING_ACCELERATION_STRUCTURE，此后不再转换，
 * 读写之间只用 UAV 屏障同步。草稿缓冲同样建在默认堆，状态为 UNORDERED_ACCESS；构建后信息
 * 与序列化的目的缓冲也在 UNORDERED_ACCESS，拷进回读堆之前转到 COPY_SOURCE；反序列化的源
 * 缓冲在 NON_PIXEL_SHADER_RESOURCE。
 *
 * 子测试：
 *   rtas_caps     打印 D3D12_FEATURE_D3D12_OPTIONS5 的 RaytracingTier 与设备回答的最高着色器
 *                 模型。层级低于 1.1（值 11）时其余子测试整组 SKIP
 *                 reason=raytracing_tier_<值>；给了 -force 时照常运行，用于记录层级为 0 时
 *                 运行时把哪些调用交给驱动。
 *   rtas_prebuild 三份结构的 ResultDataMaxSizeInBytes、ScratchDataSizeInBytes 与
 *                 UpdateScratchDataSizeInBytes 各打印一行；判据为都非 0。结果大小是 256 的
 *                 倍数时同一行打印 aligned=1，只记录。
 *   rtas_build    构建三份结构，两份底层结构带 ALLOW_COMPACTION 与 ALLOW_UPDATE，并在同一次
 *                 调用里带 COMPACTED_SIZE 与 CURRENT_SIZE 两项内联构建后信息；判据为两项都
 *                 非 0，且压缩后大小不大于预建的结果最大大小。
 *   rtas_postbuild 对已建的三份结构各发一次四种构建后信息；判据为 SERIALIZATION 的指针个数
 *                 顶层为 4、底层为 0，序列化大小不小于压缩后大小加 56（顶层再加 4 个 8 字节
 *                 指针）；TOOLS_VISUALIZATION 只打印。
 *   rtas_copy     克隆、按压缩后大小压缩、序列化后读回、按读回的头反序列化；判据为序列化头的
 *                 SerializedSizeInBytesIncludingHeader 等于构建后信息的序列化大小、
 *                 NumBottomLevelAccelerationStructurePointersAfterHeader 顶层为 4、克隆与
 *                 压缩副本的 CURRENT_SIZE 分别与原件、压缩后大小相符，
 *                 CheckDriverMatchingIdentifier 对刚读回的头回 COMPATIBLE_WITH_DEVICE，把
 *                 GUID 第一个字节取反后回 UNRECOGNIZED 或 INCOMPATIBLE_VERSION（打印实际值）。
 *                 三份副本留给 -rq 组各跑一遍光线。
 *   rtas_vis      工具可视化：对三份结构与顶层结构的压缩副本各发一次 TOOLS_VISUALIZATION
 *                 构建后信息，按报告的解码大小建目的缓冲（默认堆、UNORDERED_ACCESS、起点
 *                 256 对齐、大小为对齐的解码大小加 256 字节保护区，整块先填 0xcd），用
 *                 VISUALIZATION_DECODE_FOR_TOOLS 解码后读回。判据分两层：规范层面的（头的
 *                 Type 与 NumDescs、各描述的 Type 与 Flags、描述里的地址落在目的缓冲之内、
 *                 三角形的顶点集合与输入逐位相同、AABB 包含输入的盒子、顶层结构的实例描述
 *                 与构建输入逐字节相同、压缩副本的解码结果与原件相同）对所有适配器都判；
 *                 逐字节的（解码大小 192、88、264，各字段、数据区偏移与位型）只在不给
 *                 -warp 时判，-warp 时逐份写出实测的解码大小与这三个期望值（WARP 有自己的
 *                 解码格式）。WARP 对构建后信息回 0 时记 SKIP reason=no_visualization。
 *   rtas_update   底层结构 0 的三角形整体沿 z 平移 +1 之后以 PERFORM_UPDATE 原地更新；判据为
 *                 调用不移除设备，CURRENT_SIZE 与更新前相同。
 *
 * 每个子测试自己建拆对象，前置的子测试没有运行也能单独运行。整组按 11_0 建设备；看门狗
 * 缺省 60000 ms（-t 改），超时打印 WATCHDOG 行并以退出码 4 结束。不开窗口，不画任何东西。
 */
#ifndef D12PROBE_RTAS_H
#define D12PROBE_RTAS_H

#include <string.h>

/* 明细行的前缀 */
#define D12P_RTAS_TAG "D12P-RTAS"

/* 场景里的三份结构 */
enum {
   D12P_RTAS_BLAS0 = 0, /* 两个三角形，几何 0 不透明 */
   D12P_RTAS_BLAS1,     /* 一个 AABB，不带不透明标志 */
   D12P_RTAS_TLAS,      /* 4 个实例 */
   D12P_RTAS_STRUCTS
};

/* 一份结构的构建后信息输出区：四个类型各占一项，按下面的字节偏移排，每份结构 48 字节 */
enum {
   D12P_RTAS_PB_COMPACTED = 0, /* COMPACTED_SIZE_DESC，8 字节 */
   D12P_RTAS_PB_CURRENT = 8,   /* CURRENT_SIZE_DESC，8 字节 */
   D12P_RTAS_PB_TOOLS = 16,    /* TOOLS_VISUALIZATION_DESC，8 字节 */
   D12P_RTAS_PB_SERIALIZATION = 24, /* SERIALIZATION_DESC，16 字节 */
   D12P_RTAS_PB_BYTES = 48
};

/* 构建后信息的输出缓冲：三份结构各一块，另留 256 字节给单独的一项 */
#define D12P_RTAS_PB_BUF_BYTES 512ull

/* 缓冲的种类：决定堆类型、资源标志与初始状态 */
enum {
   D12P_RTAS_BUF_AS = 0, /* 加速结构的缓冲 */
   D12P_RTAS_BUF_UAV,    /* 默认堆的 UAV 缓冲（构建后信息与序列化的目的） */
   D12P_RTAS_BUF_READBACK,
   D12P_RTAS_BUF_UPLOAD,
   D12P_RTAS_BUF_DEFAULT /* 默认堆的普通缓冲，初始状态 COMMON */
};

/* 三份结构，以及从顶层结构得到的拷贝。一个子测试建一份，子测试结束时释放。 */
typedef struct D12P_RTAS_SCENE {
   ID3D12Resource *vtx;  /* 6 个 R32G32B32_FLOAT：两个三角形 */
   ID3D12Resource *aabb; /* 1 个 D3D12_RAYTRACING_AABB */
   ID3D12Resource *inst; /* 4 个 D3D12_RAYTRACING_INSTANCE_DESC */
   D3D12_RAYTRACING_GEOMETRY_DESC geom_blas0[2];
   D3D12_RAYTRACING_GEOMETRY_DESC geom_blas1[1];
   D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in[D12P_RTAS_STRUCTS];
   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pb[D12P_RTAS_STRUCTS];
   ID3D12Resource *as[D12P_RTAS_STRUCTS];      /* 三份结构的结果缓冲 */
   ID3D12Resource *scratch[D12P_RTAS_STRUCTS]; /* 每份结构一份草稿缓冲，不共用 */
   /* 顶层结构的三份副本：0 = 克隆、1 = 压缩、2 = 反序列化。由 rtas_copy 填 */
   ID3D12Resource *copy[3];
   UINT64 copy_bytes[3];
} D12P_RTAS_SCENE;

/* 一次序列化往返的结果，交给 rtas_copy 的判据 */
typedef struct D12P_RTAS_COPY_INFO {
   D3D12_SERIALIZED_RAYTRACING_ACCELERATION_STRUCTURE_HEADER header;
   UINT64 serialized;      /* 构建后信息报告的序列化大小 */
   UINT64 compacted;       /* 顶层结构的压缩后大小 */
   UINT64 tlas_current;    /* 原件的 CURRENT_SIZE */
   UINT64 clone_current;   /* 克隆副本的 CURRENT_SIZE */
   UINT64 compact_current; /* 压缩副本的 CURRENT_SIZE */
} D12P_RTAS_COPY_INFO;

/* 场景的两个三角形：屏幕上 x 向右、y 向上，两个都在 z=0 平面，按规范都是背面 */
static const float d12p_rtas_tri_verts[6][3] = {
   { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
   { 1.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
};

/* 场景的一个 AABB（物体空间） */
static const float d12p_rtas_box_min[3] = { 0.25f, 0.25f, -0.25f };
static const float d12p_rtas_box_max[3] = { 0.75f, 0.75f, 0.25f };

/* 顶层结构的 4 个实例：InstanceID、实例掩码、底层结构号、缩放、平移。缩放为 s 的实例里，
 * 物体空间 = (世界 - 平移) / s。实例标志全为 0。 */
static const struct {
   unsigned id;
   unsigned mask;
   unsigned blas;
   float scale;
   float tx, ty, tz;
} d12p_rtas_inst_table[4] = {
   { 10u, 0x01u, D12P_RTAS_BLAS0, 1.0f, 0.0f, 0.0f, 5.0f },
   { 11u, 0x02u, D12P_RTAS_BLAS0, 2.0f, 2.0f, 0.0f, 6.0f },
   { 12u, 0x01u, D12P_RTAS_BLAS1, 1.0f, 0.0f, 2.0f, 4.0f },
   { 13u, 0x04u, D12P_RTAS_BLAS0, 0.5f, 0.0f, 0.0f, 3.0f },
};

/* ---- 看门狗 ----------------------------------------------------------------
 * 与 -tile 的同一做法：超时打印当前子测试与步骤后终止进程，退出码 4。主线程可能阻塞在驱动
 * 调用里，因此不走 DLL 卸载与 atexit。 */
typedef struct D12P_RTAS_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_RTAS_WD;

static unsigned long long g_rtas_wd_t0;
static volatile unsigned g_rtas_wd_idx;
static const char *volatile g_rtas_wd_test = "start";
static const char *volatile g_rtas_wd_step = "start";

static void
d12p_rtas_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_rtas_wd_idx = idx;
   g_rtas_wd_test = test;
   g_rtas_wd_step = step;
}

static DWORD WINAPI
d12p_rtas_watchdog(LPVOID arg)
{
   D12P_RTAS_WD *wd = (D12P_RTAS_WD *)arg;

   if (WaitForSingleObject(wd->stop, (DWORD)d12p_share_ms) == WAIT_TIMEOUT) {
      printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu\n", D12P_RTAS_TAG, g_rtas_wd_idx, g_rtas_wd_test,
             g_rtas_wd_step, d12p_us_since(g_rtas_wd_t0) / 1000ull);
      printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
      TerminateProcess(GetCurrentProcess(), 4);
   }
   return 0;
}

static int
d12p_rtas_wd_start(D12P_RTAS_WD *wd)
{
   memset(wd, 0, sizeof(*wd));
   g_rtas_wd_t0 = d12p_ticks();
   d12p_rtas_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_rtas_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_rtas_wd_stop(D12P_RTAS_WD *wd)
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

/* ---- 缓冲 ------------------------------------------------------------------ */

/* 加速结构的缓冲：默认堆、带 UAV 标志、初始状态就是加速结构状态 */
static HRESULT
d12p_rtas_asbuf_create(ID3D12Device *dev, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, NULL,
                                              &IID_ID3D12Resource, (void **)out);
}

/* 默认堆的 UAV 缓冲：初始状态 UNORDERED_ACCESS。构建后信息与序列化的目的要这个状态 */
static HRESULT
d12p_rtas_uabuf_create(ID3D12Device *dev, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
   *out = NULL;
   return dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                              D3D12_RESOURCE_STATE_UNORDERED_ACCESS, NULL, &IID_ID3D12Resource,
                                              (void **)out);
}

/* 建一份缓冲；失败时把步骤、字节数与 hr 写进 why。kind 取上面的 D12P_RTAS_BUF_* */
static int
d12p_rtas_buf_new(ID3D12Device *dev, unsigned kind, const char *step, UINT64 bytes, ID3D12Resource **out,
                  char *why, size_t whysz)
{
   HRESULT hr;

   *out = NULL;
   switch (kind) {
   case D12P_RTAS_BUF_AS:
      hr = d12p_rtas_asbuf_create(dev, bytes, out);
      break;
   case D12P_RTAS_BUF_UAV:
      hr = d12p_rtas_uabuf_create(dev, bytes, out);
      break;
   case D12P_RTAS_BUF_READBACK:
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, bytes, D3D12_RESOURCE_FLAG_NONE, out);
      break;
   case D12P_RTAS_BUF_DEFAULT:
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, bytes, D3D12_RESOURCE_FLAG_NONE, out);
      break;
   default:
      hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, bytes, D3D12_RESOURCE_FLAG_NONE, out);
      break;
   }
   if (FAILED(hr) || *out == NULL) {
      snprintf(why, whysz, "step=%s bytes=%llu hr=0x%08lx", step, (unsigned long long)bytes,
               (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   return 1;
}

/* 用映射把数据写进上传堆缓冲 */
static HRESULT
d12p_rtas_upload_fill(ID3D12Resource *up, const void *data, UINT64 bytes)
{
   D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
   void *p = NULL;
   const HRESULT hr = up->lpVtbl->Map(up, 0, &none, &p);

   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memcpy(p, data, (size_t)bytes);
   up->lpVtbl->Unmap(up, 0, NULL);
   return S_OK;
}

/* 建一份上传缓冲并写入 data */
static int
d12p_rtas_upload_new(ID3D12Device *dev, const char *step, const void *data, UINT64 bytes, ID3D12Resource **out,
                     char *why, size_t whysz)
{
   HRESULT hr;

   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UPLOAD, step, bytes, out, why, whysz))
      return 0;
   hr = d12p_rtas_upload_fill(*out, data, bytes);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=%s map_hr=0x%08lx", step, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 映射回读缓冲的整段；失败时返回 NULL 并把 hr 写进 out_hr */
static void *
d12p_rtas_map(ID3D12Resource *rb, UINT64 bytes, HRESULT *out_hr)
{
   D3D12_RANGE all;
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)bytes;
   *out_hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(*out_hr) || p == NULL) {
      *out_hr = FAILED(*out_hr) ? *out_hr : E_FAIL;
      return NULL;
   }
   return p;
}

static void
d12p_rtas_unmap(ID3D12Resource *rb)
{
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */

   rb->lpVtbl->Unmap(rb, 0, &none);
}

/* 一条 UAV 屏障；res 为空时覆盖全部 UAV 访问 */
static void
d12p_rtas_uav_barrier(ID3D12GraphicsCommandList *cl, ID3D12Resource *res)
{
   D3D12_RESOURCE_BARRIER b;

   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
   b.UAV.pResource = res;
   cl->lpVtbl->ResourceBarrier(cl, 1, &b);
}

/* 向上取整到 256 的倍数：加速结构的地址与大小都要求这个对齐 */
static UINT64
d12p_rtas_align256(UINT64 v)
{
   return (v + 255ull) & ~255ull;
}

/* ---- 队列、分配器与命令列表 ------------------------------------------------ */

/* 一个子测试用的一条直连队列、一个命令分配器、一张命令列表。加速结构的构建、拷贝与构建后
 * 信息可以在图形或计算命令列表上录（复制列表不行），这里用直连列表。 */
typedef struct D12P_RTAS_PASS {
   D12P_COMPUTE_PASS base;
   ID3D12GraphicsCommandList4 *list4;
} D12P_RTAS_PASS;

static int
d12p_rtas_pass_create(ID3D12Device *dev, D12P_RTAS_PASS *p, char *why, size_t whysz)
{
   HRESULT hr;

   memset(p, 0, sizeof(*p));
   hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &p->base);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=pass_create hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   hr = p->base.list->lpVtbl->QueryInterface(p->base.list, &IID_ID3D12GraphicsCommandList4, (void **)&p->list4);
   if (FAILED(hr) || p->list4 == NULL) {
      snprintf(why, whysz, "step=qi_command_list4 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      d12p_compute_pass_destroy(&p->base);
      return 0;
   }
   return 1;
}

static void
d12p_rtas_pass_destroy(D12P_RTAS_PASS *p)
{
   if (p->list4 != NULL)
      p->list4->lpVtbl->Release(p->list4);
   d12p_compute_pass_destroy(&p->base);
}

/* 关闭、执行并等待。返回 1 = 执行完成且设备未被移除 */
static int
d12p_rtas_pass_exec(ID3D12Device *dev, D12P_RTAS_PASS *p, char *why, size_t whysz)
{
   D12P_CMD_RUN run;
   const HRESULT close_hr = p->base.list->lpVtbl->Close(p->base.list);
   HRESULT removed;

   if (FAILED(close_hr)) {
      snprintf(why, whysz, "step=close hr=0x%08lx", (unsigned long)close_hr);
      return 0;
   }
   d12p_cmd_execute_wait(dev, p->base.queue, p->base.list, &run);
   if (run.wait != WAIT_OBJECT_0) {
      d12p_cmd_stage_why(why, whysz, "exec", &run);
      return 0;
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (removed != S_OK) {
      snprintf(why, whysz, "step=exec removed=0x%08lx", (unsigned long)removed);
      return 0;
   }
   return 1;
}

/* ---- 场景 ------------------------------------------------------------------ */

/* 把六个顶点按 dz 偏移写进顶点缓冲：三角形所在平面在 z=dz */
static HRESULT
d12p_rtas_write_vertices(ID3D12Resource *vtx, float dz)
{
   float verts[6][3];
   unsigned i;

   for (i = 0; i < 6u; i++) {
      verts[i][0] = d12p_rtas_tri_verts[i][0];
      verts[i][1] = d12p_rtas_tri_verts[i][1];
      verts[i][2] = d12p_rtas_tri_verts[i][2] + dz;
   }
   return d12p_rtas_upload_fill(vtx, verts, sizeof(verts));
}

/* 两份底层结构的输入与预建信息：建上传缓冲、填几何描述、向 ID3D12Device5 问大小。不建结果
 * 缓冲。 */
static int
d12p_rtas_scene_inputs(ID3D12Device *dev, D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   ID3D12Device5 *dev5 = NULL;
   D3D12_RAYTRACING_AABB box;
   D3D12_GPU_VIRTUAL_ADDRESS vtx_gpu;
   HRESULT hr;
   int ok = 0;
   const UINT64 vtx_bytes = (UINT64)sizeof(d12p_rtas_tri_verts);

   memset(s, 0, sizeof(*s));
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL) {
      snprintf(why, whysz, "step=qi_device5 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UPLOAD, "upload_vtx", vtx_bytes, &s->vtx, why, whysz))
      goto done;
   hr = d12p_rtas_write_vertices(s->vtx, 0.0f);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=fill_vtx hr=0x%08lx", (unsigned long)hr);
      goto done;
   }

   memset(&box, 0, sizeof(box));
   box.MinX = d12p_rtas_box_min[0];
   box.MinY = d12p_rtas_box_min[1];
   box.MinZ = d12p_rtas_box_min[2];
   box.MaxX = d12p_rtas_box_max[0];
   box.MaxY = d12p_rtas_box_max[1];
   box.MaxZ = d12p_rtas_box_max[2];
   if (!d12p_rtas_upload_new(dev, "upload_aabb", &box, sizeof(box), &s->aabb, why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UPLOAD, "upload_inst",
                          (UINT64)sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * 4ull, &s->inst, why, whysz))
      goto done;

   vtx_gpu = s->vtx->lpVtbl->GetGPUVirtualAddress(s->vtx);
   memset(s->geom_blas0, 0, sizeof(s->geom_blas0));
   s->geom_blas0[0].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
   s->geom_blas0[0].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
   s->geom_blas0[0].Triangles.VertexBuffer.StartAddress = vtx_gpu;
   s->geom_blas0[0].Triangles.VertexBuffer.StrideInBytes = 3ull * sizeof(float);
   s->geom_blas0[0].Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
   s->geom_blas0[0].Triangles.VertexCount = 3u;
   s->geom_blas0[1] = s->geom_blas0[0];
   s->geom_blas0[1].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
   s->geom_blas0[1].Triangles.VertexBuffer.StartAddress = vtx_gpu + 3ull * 3ull * sizeof(float);

   memset(s->geom_blas1, 0, sizeof(s->geom_blas1));
   s->geom_blas1[0].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_PROCEDURAL_PRIMITIVE_AABBS;
   s->geom_blas1[0].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
   s->geom_blas1[0].AABBs.AABBCount = 1u;
   s->geom_blas1[0].AABBs.AABBs.StartAddress = s->aabb->lpVtbl->GetGPUVirtualAddress(s->aabb);
   s->geom_blas1[0].AABBs.AABBs.StrideInBytes = (UINT64)sizeof(D3D12_RAYTRACING_AABB);

   memset(&s->in[D12P_RTAS_BLAS0], 0, sizeof(s->in[D12P_RTAS_BLAS0]));
   s->in[D12P_RTAS_BLAS0].Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
   s->in[D12P_RTAS_BLAS0].Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION |
                                 D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_UPDATE;
   s->in[D12P_RTAS_BLAS0].NumDescs = 2u;
   s->in[D12P_RTAS_BLAS0].DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
   s->in[D12P_RTAS_BLAS0].pGeometryDescs = s->geom_blas0;

   s->in[D12P_RTAS_BLAS1] = s->in[D12P_RTAS_BLAS0];
   s->in[D12P_RTAS_BLAS1].NumDescs = 1u;
   s->in[D12P_RTAS_BLAS1].pGeometryDescs = s->geom_blas1;

   memset(&s->pb[D12P_RTAS_BLAS0], 0, sizeof(s->pb[D12P_RTAS_BLAS0]));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &s->in[D12P_RTAS_BLAS0],
                                                               &s->pb[D12P_RTAS_BLAS0]);
   memset(&s->pb[D12P_RTAS_BLAS1], 0, sizeof(s->pb[D12P_RTAS_BLAS1]));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &s->in[D12P_RTAS_BLAS1],
                                                               &s->pb[D12P_RTAS_BLAS1]);
   ok = 1;
done:
   dev5->lpVtbl->Release(dev5);
   return ok;
}

/* 填 4 份实例描述：变换为缩放加平移的行主序 3×4 矩阵，加速结构指向已经建出的底层结构。
 * 构建与工具可视化的判据都用这一份，两边的实例描述才能逐字节比较。 */
static void
d12p_rtas_inst_table_fill(const D12P_RTAS_SCENE *s, D3D12_RAYTRACING_INSTANCE_DESC inst[4])
{
   unsigned i;

   memset(inst, 0, sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * 4u);
   for (i = 0; i < 4u; i++) {
      inst[i].Transform[0][0] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[1][1] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[2][2] = d12p_rtas_inst_table[i].scale;
      inst[i].Transform[0][3] = d12p_rtas_inst_table[i].tx;
      inst[i].Transform[1][3] = d12p_rtas_inst_table[i].ty;
      inst[i].Transform[2][3] = d12p_rtas_inst_table[i].tz;
      inst[i].InstanceID = d12p_rtas_inst_table[i].id & 0xffffffu;
      inst[i].InstanceMask = d12p_rtas_inst_table[i].mask & 0xffu;
      inst[i].InstanceContributionToHitGroupIndex = 0u;
      inst[i].Flags = 0u;
      inst[i].AccelerationStructure =
          s->as[d12p_rtas_inst_table[i].blas]->lpVtbl->GetGPUVirtualAddress(s->as[d12p_rtas_inst_table[i].blas]);
   }
}

/* 把 4 个实例写进实例缓冲 */
static int
d12p_rtas_scene_write_instances(D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   D3D12_RAYTRACING_INSTANCE_DESC inst[4];
   HRESULT hr;

   d12p_rtas_inst_table_fill(s, inst);
   hr = d12p_rtas_upload_fill(s->inst, inst, sizeof(inst));
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=fill_inst hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 三份结构的结果缓冲与草稿缓冲。草稿缓冲不共用：同一张列表上的构建也按各用一份处理，不依赖
 * 驱动的执行次序。 */
static int
d12p_rtas_scene_alloc(ID3D12Device *dev, D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   ID3D12Device5 *dev5 = NULL;
   static const char *const names[D12P_RTAS_STRUCTS] = { "blas0", "blas1", "tlas" };
   HRESULT hr;
   unsigned i;

   for (i = 0; i < D12P_RTAS_TLAS; i++) {
      char step[32];
      UINT64 bytes = d12p_rtas_align256(s->pb[i].ResultDataMaxSizeInBytes);

      if (bytes == 0ull)
         bytes = 256ull;
      snprintf(step, sizeof(step), "res_%s", names[i]);
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, step, bytes, &s->as[i], why, whysz))
         return 0;
   }
   if (!d12p_rtas_scene_write_instances(s, why, whysz))
      return 0;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL) {
      snprintf(why, whysz, "step=qi_device5_tlas hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   memset(&s->in[D12P_RTAS_TLAS], 0, sizeof(s->in[D12P_RTAS_TLAS]));
   s->in[D12P_RTAS_TLAS].Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
   s->in[D12P_RTAS_TLAS].Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_COMPACTION;
   s->in[D12P_RTAS_TLAS].NumDescs = 4u;
   s->in[D12P_RTAS_TLAS].DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
   s->in[D12P_RTAS_TLAS].InstanceDescs = s->inst->lpVtbl->GetGPUVirtualAddress(s->inst);
   memset(&s->pb[D12P_RTAS_TLAS], 0, sizeof(s->pb[D12P_RTAS_TLAS]));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &s->in[D12P_RTAS_TLAS],
                                                               &s->pb[D12P_RTAS_TLAS]);
   dev5->lpVtbl->Release(dev5);
   {
      UINT64 bytes = d12p_rtas_align256(s->pb[D12P_RTAS_TLAS].ResultDataMaxSizeInBytes);

      if (bytes == 0ull)
         bytes = 256ull;
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "res_tlas", bytes, &s->as[D12P_RTAS_TLAS], why, whysz))
         return 0;
   }

   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      char step[32];
      UINT64 bytes = d12p_rtas_align256(s->pb[i].ScratchDataSizeInBytes);

      if (bytes == 0ull)
         bytes = 256ull;
      snprintf(step, sizeof(step), "scratch_%s", names[i]);
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, step, bytes, &s->scratch[i], why, whysz))
         return 0;
   }
   return 1;
}

static void
d12p_rtas_scene_destroy(D12P_RTAS_SCENE *s)
{
   unsigned i;

   for (i = 0; i < 3u; i++)
      if (s->copy[i] != NULL)
         s->copy[i]->lpVtbl->Release(s->copy[i]);
   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      if (s->scratch[i] != NULL)
         s->scratch[i]->lpVtbl->Release(s->scratch[i]);
      if (s->as[i] != NULL)
         s->as[i]->lpVtbl->Release(s->as[i]);
   }
   if (s->inst != NULL)
      s->inst->lpVtbl->Release(s->inst);
   if (s->aabb != NULL)
      s->aabb->lpVtbl->Release(s->aabb);
   if (s->vtx != NULL)
      s->vtx->lpVtbl->Release(s->vtx);
   memset(s, 0, sizeof(*s));
}

/* 建出完整的场景：三份结构的结果与草稿缓冲都建好，还没有录构建 */
static int
d12p_rtas_scene_create(ID3D12Device *dev, D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   if (!d12p_rtas_scene_inputs(dev, s, why, whysz))
      return 0;
   return d12p_rtas_scene_alloc(dev, s, why, whysz);
}

/* 在一张列表上录三份结构的构建。pb 非空时两份底层结构的构建在同一次调用里带 COMPACTED_SIZE
 * 与 CURRENT_SIZE 两项内联构建后信息，结果按结构号写在 pb 里。顶层结构的构建要读底层结构的
 * 头部，因此它之前插一条 UAV 屏障。 */
static void
d12p_rtas_scene_record_build(ID3D12GraphicsCommandList4 *cl, D12P_RTAS_SCENE *s, ID3D12Resource *pb)
{
   D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc;
   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info[2];
   const D3D12_GPU_VIRTUAL_ADDRESS pb_gpu = (pb != NULL) ? pb->lpVtbl->GetGPUVirtualAddress(pb) : 0ull;
   unsigned i;

   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      memset(&desc, 0, sizeof(desc));
      desc.DestAccelerationStructureData = s->as[i]->lpVtbl->GetGPUVirtualAddress(s->as[i]);
      desc.Inputs = s->in[i];
      desc.SourceAccelerationStructureData = 0ull;
      desc.ScratchAccelerationStructureData = s->scratch[i]->lpVtbl->GetGPUVirtualAddress(s->scratch[i]);
      if (pb != NULL && i != D12P_RTAS_TLAS) {
         memset(info, 0, sizeof(info));
         info[0].DestBuffer = pb_gpu + (UINT64)i * D12P_RTAS_PB_BYTES + D12P_RTAS_PB_COMPACTED;
         info[0].InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
         info[1].DestBuffer = pb_gpu + (UINT64)i * D12P_RTAS_PB_BYTES + D12P_RTAS_PB_CURRENT;
         info[1].InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
         cl->lpVtbl->BuildRaytracingAccelerationStructure(cl, &desc, 2u, info);
      } else {
         cl->lpVtbl->BuildRaytracingAccelerationStructure(cl, &desc, 0u, NULL);
      }
      if (i + 1u == D12P_RTAS_TLAS) {
         /* 顶层结构的构建读上面两份底层结构的头部 */
         d12p_rtas_uav_barrier((ID3D12GraphicsCommandList *)cl, NULL);
      }
   }
}

/* 场景建好之后构建三份结构（一个子测试里的第一段）。返回 1 = 构建完成且设备未移除 */
static int
d12p_rtas_scene_build(ID3D12Device *dev, D12P_RTAS_SCENE *s, char *why, size_t whysz)
{
   D12P_RTAS_PASS pass;
   int ok;

   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      return 0;
   d12p_rtas_scene_record_build(pass.list4, s, NULL);
   ok = d12p_rtas_pass_exec(dev, &pass, why, whysz);
   d12p_rtas_pass_destroy(&pass);
   return ok;
}

/* 把一份缓冲的 [0, bytes) 拷进回读缓冲的 off 处，随后本次执行由调用方收尾 */
static void
d12p_rtas_copy_out(D12P_RTAS_PASS *p, ID3D12Resource *src, UINT64 bytes, ID3D12Resource *rb, UINT64 off,
                   D3D12_RESOURCE_STATES before)
{
   d12p_compute_transition(p->base.list, src, before, D3D12_RESOURCE_STATE_COPY_SOURCE);
   p->base.list->lpVtbl->CopyBufferRegion(p->base.list, rb, off, src, 0ull, bytes);
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 层级与最高着色器模型。返回层级（查询失败时为 0），*out_ok 表示两项查询都成功 */
static UINT
d12p_rtas_caps_probe(unsigned idx, ID3D12Device *dev, int *out_ok, char *why, size_t whysz)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5;
   unsigned max_sm = 0, requested_sm = 0;
   HRESULT opt5_hr, sm_hr;
   UINT tier = 0u;
   int ok = 1;

   d12p_rtas_wd_mark(idx, "rtas_caps", "check_feature_support");
   memset(&opt5, 0, sizeof(opt5));
   opt5_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D12_FEATURE_D3D12_OPTIONS5, &opt5, (UINT)sizeof(opt5));
   if (SUCCEEDED(opt5_hr))
      tier = (UINT)opt5.RaytracingTier;
   else {
      ok = 0;
      snprintf(why, whysz, "step=options5 hr=0x%08lx", (unsigned long)opt5_hr);
   }
   sm_hr = d12p_highest_sm(dev, &max_sm, &requested_sm);
   if (FAILED(sm_hr) && ok) {
      ok = 0;
      snprintf(why, whysz, "step=shader_model hr=0x%08lx", (unsigned long)sm_hr);
   }
   printf("%s a%u test=rtas_caps tier=%u max_sm=0x%x opt5_hr=0x%08lx removed=0x%08lx\n", D12P_RTAS_TAG, idx, tier,
          max_sm, (unsigned long)opt5_hr, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   *out_ok = ok;
   return tier;
}

/* 三份结构的预建大小。判据为三份结构的结果与草稿大小都非 0；结果大小是 256 的倍数时打印
 * aligned=1，只记录。更新草稿大小只打印：WARP 对带 ALLOW_UPDATE 的底层结构也报 0。 */
static void
d12p_rtas_prebuild(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   static const char *const names[D12P_RTAS_STRUCTS] = { "blas0", "blas1", "tlas" };
   char why[192] = "";
   int ok = 1;
   unsigned i;

   memset(&s, 0, sizeof(s));
   d12p_rtas_wd_mark(idx, "rtas_prebuild", "scene_inputs");
   if (!d12p_rtas_scene_inputs(dev, &s, why, sizeof(why)))
      ok = 0;
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_prebuild", "scene_alloc");
      if (!d12p_rtas_scene_alloc(dev, &s, why, sizeof(why)))
         ok = 0;
   }
   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      const UINT64 result = s.pb[i].ResultDataMaxSizeInBytes;
      const UINT64 scratch = s.pb[i].ScratchDataSizeInBytes;
      const UINT64 update = s.pb[i].UpdateScratchDataSizeInBytes;

      printf("%s a%u test=rtas_prebuild struct=%s result=%llu scratch=%llu update=%llu aligned=%u\n", D12P_RTAS_TAG,
             idx, names[i], (unsigned long long)result, (unsigned long long)scratch,
             (unsigned long long)update, (result != 0ull && (result % 256ull) == 0ull) ? 1u : 0u);
      if (result == 0ull || scratch == 0ull)
         ok = 0;
   }
   d12p_rtas_scene_destroy(&s);
   d12p_test("rtas_prebuild", ok, why);
}

/* 构建三份结构，两份底层结构带两项内联构建后信息。判据为两项都非 0，压缩后大小不大于预建的
 * 结果最大大小 */
static void
d12p_rtas_build(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   D12P_RTAS_PASS pass;
   ID3D12Resource *pb = NULL, *rb = NULL;
   void *p = NULL;
   HRESULT map_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;
   unsigned i;

   memset(&s, 0, sizeof(s));
   d12p_rtas_wd_mark(idx, "rtas_build", "scene_create");
   if (!d12p_rtas_scene_create(dev, &s, why, sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "pb_build", D12P_RTAS_PB_BUF_BYTES, &pb, why,
                                sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "rb_build", D12P_RTAS_PB_BUF_BYTES, &rb, why,
                                sizeof(why)))
      ok = 0;
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_build", "record");
      if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why)))
         ok = 0;
      else {
         d12p_rtas_scene_record_build(pass.list4, &s, pb);
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         d12p_rtas_copy_out(&pass, pb, D12P_RTAS_PB_BUF_BYTES, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         if (!d12p_rtas_pass_exec(dev, &pass, why, sizeof(why)))
            ok = 0;
         d12p_rtas_pass_destroy(&pass);
      }
   }
   if (ok) {
      p = d12p_rtas_map(rb, D12P_RTAS_PB_BUF_BYTES, &map_hr);
      if (p == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "step=map_rb hr=0x%08lx", (unsigned long)map_hr);
      }
   }
   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      static const char *const names[D12P_RTAS_STRUCTS] = { "blas0", "blas1", "tlas" };
      UINT64 compacted = 0ull, current = 0ull;

      if (i == D12P_RTAS_TLAS)
         continue;
      if (p != NULL) {
         const unsigned char *base = (const unsigned char *)p + (i * (size_t)D12P_RTAS_PB_BYTES);

         compacted = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_COMPACTED);
         current = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_CURRENT);
      }
      printf("%s a%u test=rtas_build struct=%s compacted=%llu current=%llu max=%llu removed=0x%08lx\n", D12P_RTAS_TAG,
             idx, names[i], (unsigned long long)compacted, (unsigned long long)current,
             (unsigned long long)s.pb[i].ResultDataMaxSizeInBytes,
             (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
      if (compacted == 0ull || current == 0ull || compacted > s.pb[i].ResultDataMaxSizeInBytes)
         ok = 0;
   }
   if (p != NULL)
      d12p_rtas_unmap(rb);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   d12p_rtas_scene_destroy(&s);
   d12p_test("rtas_build", ok, why);
}

/* 对已建的三份结构各发一次四种构建后信息 */
static void
d12p_rtas_postbuild(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   D12P_RTAS_PASS pass;
   ID3D12Resource *pb = NULL, *rb = NULL;
   void *p = NULL;
   HRESULT map_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;
   unsigned i, t;

   memset(&s, 0, sizeof(s));
   d12p_rtas_wd_mark(idx, "rtas_postbuild", "scene_create");
   if (!d12p_rtas_scene_create(dev, &s, why, sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "pb_postbuild", D12P_RTAS_PB_BUF_BYTES, &pb, why,
                                sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "rb_postbuild", D12P_RTAS_PB_BUF_BYTES, &rb, why,
                                sizeof(why)))
      ok = 0;
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_postbuild", "build");
      if (!d12p_rtas_scene_build(dev, &s, why, sizeof(why)))
         ok = 0;
   }
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_postbuild", "emit");
      if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why)))
         ok = 0;
      else {
         const D3D12_GPU_VIRTUAL_ADDRESS pb_gpu = pb->lpVtbl->GetGPUVirtualAddress(pb);

         d12p_rtas_uav_barrier(pass.base.list, NULL);
         for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
            const D3D12_GPU_VIRTUAL_ADDRESS src = s.as[i]->lpVtbl->GetGPUVirtualAddress(s.as[i]);

            for (t = 0; t < 4u; t++) {
               D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info;
               /* 按 InfoType 的数值取偏移：COMPACTED_SIZE 0、TOOLS_VISUALIZATION 1、
                * SERIALIZATION 2、CURRENT_SIZE 3 */
               const UINT64 offs[4] = { D12P_RTAS_PB_COMPACTED, D12P_RTAS_PB_TOOLS,
                                        D12P_RTAS_PB_SERIALIZATION, D12P_RTAS_PB_CURRENT };

               memset(&info, 0, sizeof(info));
               info.DestBuffer = pb_gpu + (UINT64)i * D12P_RTAS_PB_BYTES + offs[t];
               info.InfoType = (D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TYPE)t;
               pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info, 1u, &src);
            }
         }
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         d12p_rtas_copy_out(&pass, pb, D12P_RTAS_PB_BUF_BYTES, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         if (!d12p_rtas_pass_exec(dev, &pass, why, sizeof(why)))
            ok = 0;
         d12p_rtas_pass_destroy(&pass);
      }
   }
   if (ok) {
      p = d12p_rtas_map(rb, D12P_RTAS_PB_BUF_BYTES, &map_hr);
      if (p == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "step=map_rb hr=0x%08lx", (unsigned long)map_hr);
      }
   }
   for (i = 0; i < D12P_RTAS_STRUCTS; i++) {
      static const char *const names[D12P_RTAS_STRUCTS] = { "blas0", "blas1", "tlas" };
      UINT64 compacted = 0ull, current = 0ull, tools = 0ull, serial = 0ull, count = 0ull;

      if (p != NULL) {
         const unsigned char *base = (const unsigned char *)p + (i * (size_t)D12P_RTAS_PB_BYTES);

         compacted = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_COMPACTED);
         current = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_CURRENT);
         tools = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_TOOLS);
         serial = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_SERIALIZATION);
         count = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_SERIALIZATION + 8);
      }
      printf("%s a%u test=rtas_postbuild struct=%s compacted=%llu current=%llu tools=%llu serial=%llu "
             "serial_count=%llu\n",
             D12P_RTAS_TAG, idx, names[i], (unsigned long long)compacted, (unsigned long long)current,
             (unsigned long long)tools, (unsigned long long)serial, (unsigned long long)count);
      if (compacted == 0ull || current == 0ull)
         ok = 0;
      if (i == D12P_RTAS_TLAS) {
         if (count != 4ull)
            ok = 0;
         if (serial < compacted + 56ull + 4ull * 8ull)
            ok = 0;
      } else {
         if (count != 0ull)
            ok = 0;
         if (serial < compacted + 56ull)
            ok = 0;
      }
   }
   if (p != NULL)
      d12p_rtas_unmap(rb);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   d12p_rtas_scene_destroy(&s);
   d12p_test("rtas_postbuild", ok, why);
}

/* 顶层结构的往返：克隆、压缩、序列化后读回、反序列化。场景要先建好；本函数自己录构建。
 * 三份副本放在 s->copy[0..2]，读回的序列化头与各处大小放进 info。返回 1 = 全部完成。
 * -rq 组的三份副本各跑一遍光线也用这个函数建的副本。 */
static int
d12p_rtas_copy_roundtrip(unsigned idx, ID3D12Device *dev, D12P_RTAS_SCENE *s, D12P_RTAS_COPY_INFO *info,
                         char *why, size_t whysz)
{
   D12P_RTAS_PASS pass;
   ID3D12Resource *pb = NULL, *rb = NULL, *serbuf = NULL, *ser_rb = NULL, *up = NULL, *deser_src = NULL;
   void *p = NULL, *p_ser = NULL, *p_up = NULL;
   HRESULT map_hr = E_FAIL;
   UINT64 ser_bytes = 0ull;
   const D3D12_GPU_VIRTUAL_ADDRESS tlas = s->as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(s->as[D12P_RTAS_TLAS]);
   D3D12_GPU_VIRTUAL_ADDRESS src1 = 0ull;
   int ok = 0;

   memset(info, 0, sizeof(*info));
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "pb_copy", D12P_RTAS_PB_BUF_BYTES, &pb, why, whysz) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "rb_copy", D12P_RTAS_PB_BUF_BYTES, &rb, why, whysz))
      goto done;

   /* 第一遍：构建，问顶层结构的序列化大小与当前大小 */
   d12p_rtas_wd_mark(idx, "rtas_copy", "build");
   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      goto done;
   {
      const D3D12_GPU_VIRTUAL_ADDRESS pb_gpu = pb->lpVtbl->GetGPUVirtualAddress(pb);
      D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info_desc;
      const UINT64 off = (UINT64)D12P_RTAS_TLAS * D12P_RTAS_PB_BYTES;

      d12p_rtas_scene_record_build(pass.list4, s, NULL);
      d12p_rtas_uav_barrier(pass.base.list, NULL);
      memset(&info_desc, 0, sizeof(info_desc));
      info_desc.DestBuffer = pb_gpu + off + D12P_RTAS_PB_SERIALIZATION;
      info_desc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_SERIALIZATION;
      pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &tlas);
      info_desc.DestBuffer = pb_gpu + off + D12P_RTAS_PB_COMPACTED;
      info_desc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_COMPACTED_SIZE;
      pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &tlas);
      info_desc.DestBuffer = pb_gpu + off + D12P_RTAS_PB_CURRENT;
      info_desc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
      pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &tlas);
   }
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   d12p_rtas_copy_out(&pass, pb, D12P_RTAS_PB_BUF_BYTES, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   if (!d12p_rtas_pass_exec(dev, &pass, why, whysz)) {
      d12p_rtas_pass_destroy(&pass);
      goto done;
   }
   d12p_rtas_pass_destroy(&pass);
   p = d12p_rtas_map(rb, D12P_RTAS_PB_BUF_BYTES, &map_hr);
   if (p == NULL) {
      snprintf(why, whysz, "step=map_rb hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   {
      const unsigned char *base = (const unsigned char *)p + ((size_t)D12P_RTAS_TLAS * D12P_RTAS_PB_BYTES);

      info->serialized = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_SERIALIZATION);
      info->compacted = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_COMPACTED);
      info->tlas_current = *(const UINT64 *)(const void *)(base + D12P_RTAS_PB_CURRENT);
   }
   d12p_rtas_unmap(rb);
   p = NULL;
   printf("%s a%u test=rtas_copy step=info serialized=%llu compacted=%llu current=%llu\n", D12P_RTAS_TAG, idx,
          (unsigned long long)info->serialized, (unsigned long long)info->compacted,
          (unsigned long long)info->tlas_current);
   if (info->serialized == 0ull || info->compacted == 0ull || info->tlas_current == 0ull) {
      snprintf(why, whysz, "step=info serialized=%llu compacted=%llu current=%llu",
               (unsigned long long)info->serialized, (unsigned long long)info->compacted,
               (unsigned long long)info->tlas_current);
      goto done;
   }
   ser_bytes = d12p_rtas_align256(info->serialized);

   /* 第二遍：克隆、压缩、序列化，再问三份副本的当前大小 */
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "serbuf", ser_bytes, &serbuf, why, whysz) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "ser_rb", ser_bytes, &ser_rb, why, whysz) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UPLOAD, "ser_up", ser_bytes, &up, why, whysz))
      goto done;
   s->copy_bytes[0] = d12p_rtas_align256(info->tlas_current);
   s->copy_bytes[1] = d12p_rtas_align256(info->compacted);
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "copy_clone", s->copy_bytes[0], &s->copy[0], why, whysz) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "copy_compact", s->copy_bytes[1], &s->copy[1], why, whysz))
      goto done;

   d12p_rtas_wd_mark(idx, "rtas_copy", "copies");
   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      goto done;
   {
      const D3D12_GPU_VIRTUAL_ADDRESS pb_gpu = pb->lpVtbl->GetGPUVirtualAddress(pb);

      d12p_rtas_uav_barrier(pass.base.list, NULL);
      pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
          pass.list4, s->copy[0]->lpVtbl->GetGPUVirtualAddress(s->copy[0]), tlas,
          D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_CLONE);
      pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
          pass.list4, s->copy[1]->lpVtbl->GetGPUVirtualAddress(s->copy[1]), tlas,
          D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
      pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
          pass.list4, serbuf->lpVtbl->GetGPUVirtualAddress(serbuf), tlas,
          D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_SERIALIZE);
      d12p_rtas_uav_barrier(pass.base.list, NULL);
      {
         D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info_desc;

         memset(&info_desc, 0, sizeof(info_desc));
         info_desc.DestBuffer = pb_gpu + 0ull;
         info_desc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
         src1 = s->copy[0]->lpVtbl->GetGPUVirtualAddress(s->copy[0]);
         pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &src1);
         info_desc.DestBuffer = pb_gpu + 8ull;
         src1 = s->copy[1]->lpVtbl->GetGPUVirtualAddress(s->copy[1]);
         pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &src1);
      }
      d12p_rtas_uav_barrier(pass.base.list, NULL);
      d12p_rtas_copy_out(&pass, serbuf, ser_bytes, ser_rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_rtas_copy_out(&pass, pb, D12P_RTAS_PB_BUF_BYTES, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   }
   if (!d12p_rtas_pass_exec(dev, &pass, why, whysz)) {
      d12p_rtas_pass_destroy(&pass);
      goto done;
   }
   d12p_rtas_pass_destroy(&pass);

   p_ser = d12p_rtas_map(ser_rb, ser_bytes, &map_hr);
   if (p_ser == NULL) {
      snprintf(why, whysz, "step=map_ser hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   memcpy(&info->header, p_ser, sizeof(info->header));
   p_up = d12p_rtas_map(up, ser_bytes, &map_hr);
   if (p_up == NULL) {
      snprintf(why, whysz, "step=map_up hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   memcpy(p_up, p_ser, (size_t)ser_bytes);
   d12p_rtas_unmap(up);
   p_up = NULL;
   d12p_rtas_unmap(ser_rb);
   p_ser = NULL;
   p = d12p_rtas_map(rb, D12P_RTAS_PB_BUF_BYTES, &map_hr);
   if (p == NULL) {
      snprintf(why, whysz, "step=map_rb2 hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   info->clone_current = *(const UINT64 *)p;
   info->compact_current = *(const UINT64 *)(const void *)((const char *)p + 8);
   d12p_rtas_unmap(rb);
   p = NULL;
   printf("%s a%u test=rtas_copy step=copies clone=%llu compact=%llu serialized_header=%llu "
          "deserialized=%llu pointers=%llu\n",
          D12P_RTAS_TAG, idx, (unsigned long long)info->clone_current,
          (unsigned long long)info->compact_current, (unsigned long long)info->header.SerializedSizeInBytesIncludingHeader,
          (unsigned long long)info->header.DeserializedSizeInBytes,
          (unsigned long long)info->header.NumBottomLevelAccelerationStructurePointersAfterHeader);

   /* 第三遍：把读回的序列化数据上传，反序列化成第三份副本 */
   s->copy_bytes[2] = d12p_rtas_align256(info->header.DeserializedSizeInBytes);
   if (s->copy_bytes[2] == 0ull)
      s->copy_bytes[2] = 256ull;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "copy_deser", s->copy_bytes[2], &s->copy[2], why, whysz) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_DEFAULT, "deser_src", ser_bytes, &deser_src, why, whysz))
      goto done;
   d12p_rtas_wd_mark(idx, "rtas_copy", "deserialize");
   {
      D12P_RTAS_PASS pass2;

      if (!d12p_rtas_pass_create(dev, &pass2, why, whysz))
         goto done;
      pass2.base.list->lpVtbl->CopyBufferRegion(pass2.base.list, deser_src, 0ull, up, 0ull, ser_bytes);
      d12p_compute_transition(pass2.base.list, deser_src, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
      pass2.list4->lpVtbl->CopyRaytracingAccelerationStructure(
          pass2.list4, s->copy[2]->lpVtbl->GetGPUVirtualAddress(s->copy[2]),
          deser_src->lpVtbl->GetGPUVirtualAddress(deser_src),
          D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_DESERIALIZE);
      ok = d12p_rtas_pass_exec(dev, &pass2, why, whysz);
      d12p_rtas_pass_destroy(&pass2);
   }
done:
   if (p != NULL)
      d12p_rtas_unmap(rb);
   if (p_ser != NULL)
      d12p_rtas_unmap(ser_rb);
   if (p_up != NULL)
      d12p_rtas_unmap(up);
   if (deser_src != NULL)
      deser_src->lpVtbl->Release(deser_src);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (ser_rb != NULL)
      ser_rb->lpVtbl->Release(ser_rb);
   if (serbuf != NULL)
      serbuf->lpVtbl->Release(serbuf);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   return ok;
}

/* 拷贝与反序列化的判定，另打印两张驱动匹配标识查询的结果 */
static void
d12p_rtas_copy(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   D12P_RTAS_COPY_INFO info;
   ID3D12Device5 *dev5 = NULL;
   D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER ident;
   D3D12_SERIALIZED_DATA_DRIVER_MATCHING_IDENTIFIER bad;
   D3D12_DRIVER_MATCHING_IDENTIFIER_STATUS good_st = D3D12_DRIVER_MATCHING_IDENTIFIER_UNSUPPORTED_TYPE;
   D3D12_DRIVER_MATCHING_IDENTIFIER_STATUS bad_st = D3D12_DRIVER_MATCHING_IDENTIFIER_UNSUPPORTED_TYPE;
   HRESULT q_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;

   memset(&s, 0, sizeof(s));
   memset(&info, 0, sizeof(info));
   d12p_rtas_wd_mark(idx, "rtas_copy", "scene_create");
   if (!d12p_rtas_scene_create(dev, &s, why, sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_copy_roundtrip(idx, dev, &s, &info, why, sizeof(why)))
      ok = 0;

   /* 序列化头与驱动匹配标识：刚读回的头应当兼容，GUID 第一个字节取反后应当不认得 */
   q_hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (SUCCEEDED(q_hr) && dev5 != NULL) {
      ident = info.header.DriverMatchingIdentifier;
      good_st = dev5->lpVtbl->CheckDriverMatchingIdentifier(dev5, D3D12_SERIALIZED_DATA_RAYTRACING_ACCELERATION_STRUCTURE,
                                                            &ident);
      bad = ident;
      ((BYTE *)&bad.DriverOpaqueGUID)[0] ^= 0xffu;
      bad_st = dev5->lpVtbl->CheckDriverMatchingIdentifier(dev5, D3D12_SERIALIZED_DATA_RAYTRACING_ACCELERATION_STRUCTURE,
                                                           &bad);
      dev5->lpVtbl->Release(dev5);
   } else if (ok) {
      ok = 0;
      snprintf(why, sizeof(why), "step=qi_device5 hr=0x%08lx", (unsigned long)(FAILED(q_hr) ? q_hr : E_FAIL));
   }
   printf("%s a%u test=rtas_copy step=ident good=%d bad=%d guid=%08lx-%04x-%04x removed=0x%08lx\n", D12P_RTAS_TAG, idx,
          (int)good_st, (int)bad_st, (unsigned long)info.header.DriverMatchingIdentifier.DriverOpaqueGUID.Data1,
          (unsigned)info.header.DriverMatchingIdentifier.DriverOpaqueGUID.Data2,
          (unsigned)info.header.DriverMatchingIdentifier.DriverOpaqueGUID.Data3,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));

   if (ok) {
      if (info.header.SerializedSizeInBytesIncludingHeader != info.serialized) {
         ok = 0;
         snprintf(why, sizeof(why), "serialized_header=%llu info=%llu",
                  (unsigned long long)info.header.SerializedSizeInBytesIncludingHeader,
                  (unsigned long long)info.serialized);
      } else if (info.header.NumBottomLevelAccelerationStructurePointersAfterHeader != 4ull) {
         ok = 0;
         snprintf(why, sizeof(why), "pointers=%llu",
                  (unsigned long long)info.header.NumBottomLevelAccelerationStructurePointersAfterHeader);
      } else if (info.clone_current != info.tlas_current) {
         ok = 0;
         snprintf(why, sizeof(why), "clone_current=%llu current=%llu", (unsigned long long)info.clone_current,
                  (unsigned long long)info.tlas_current);
      } else if (info.compact_current != info.compacted) {
         ok = 0;
         snprintf(why, sizeof(why), "compact_current=%llu compacted=%llu",
                  (unsigned long long)info.compact_current, (unsigned long long)info.compacted);
      } else if (good_st != D3D12_DRIVER_MATCHING_IDENTIFIER_COMPATIBLE_WITH_DEVICE) {
         ok = 0;
         snprintf(why, sizeof(why), "matching_identifier=%d", (int)good_st);
      } else if (bad_st != D3D12_DRIVER_MATCHING_IDENTIFIER_UNRECOGNIZED &&
                 bad_st != D3D12_DRIVER_MATCHING_IDENTIFIER_INCOMPATIBLE_VERSION) {
         ok = 0;
         snprintf(why, sizeof(why), "matching_identifier_bad_guid=%d", (int)bad_st);
      }
   }
   d12p_rtas_scene_destroy(&s);
   d12p_test("rtas_copy", ok, why);
}

/* ---- 工具可视化解码 --------------------------------------------------------
 * 解码结果按 DXR 的可视化格式排（拷贝模式的 VISUALIZATION_DECODE_FOR_TOOLS 与可视化头两节）：
 * 头 8 字节（Type、NumDescs），随后是 NumDescs 份描述——顶层结构每份
 * D3D12_RAYTRACING_INSTANCE_DESC（64 字节），底层结构每份 D3D12_RAYTRACING_GEOMETRY_DESC
 * （56 字节）；描述里的顶点、索引与 AABB 地址都指向目的缓冲自己的数据区，因此解码结果自带
 * 全部输入数据，指向其它加速结构的地址保持外部引用。判定分两层：规范层面的所有适配器都判；
 * 逐字节的期望值（解码大小、各字段、数据区偏移与位型）只在本驱动上判，WARP 有自己的解码
 * 格式。
 */

/* 解码大小之后再留的保护区字节数：判驱动没有写到解码大小之外 */
#define D12P_RTAS_VIS_GUARD 256ull

/* 参与解码的四份结构：三份结构，加顶层结构的压缩副本（与 rtas_copy 的压缩副本同一写法） */
enum {
   D12P_RTAS_VIS_BLAS0 = 0,
   D12P_RTAS_VIS_BLAS1,
   D12P_RTAS_VIS_TLAS,
   D12P_RTAS_VIS_COMPACT,
   D12P_RTAS_VIS_STRUCTS
};

/* 前三档与场景里的结构号同序同值：判定里直接用结构号索引场景的输入与几何描述 */
typedef char d12p_rtas_vis_enum_check[(D12P_RTAS_VIS_BLAS0 == D12P_RTAS_BLAS0 &&
                                       D12P_RTAS_VIS_BLAS1 == D12P_RTAS_BLAS1 &&
                                       D12P_RTAS_VIS_TLAS == D12P_RTAS_TLAS) ? 1 : -1];

/* 一份解码结果。名字与来源由 d12p_rtas_vis 填好；各缓冲建好之后解码，p 指向回读缓冲的映射 */
typedef struct D12P_RTAS_VIS {
   const char *name;
   int bottom;             /* 1 = 底层结构（几何描述），0 = 顶层结构（实例描述） */
   ID3D12Resource *src;    /* 被解码的结构 */
   ID3D12Resource *dst;    /* 解码的目的缓冲：默认堆、UNORDERED_ACCESS */
   ID3D12Resource *up;     /* 预填 0xcd 的上传缓冲 */
   ID3D12Resource *rb;     /* 回读缓冲 */
   UINT64 bytes;           /* 目的缓冲与回读缓冲的字节数 = 对齐的解码大小 + 保护区 */
   UINT64 decoded;         /* 构建后信息报告的解码大小 */
   const unsigned char *p; /* 回读缓冲的映射起点 */
} D12P_RTAS_VIS;

/* 本驱动报的解码大小：blas0 192、blas1 88、顶层结构 264（压缩副本是顶层结构的副本，同值）。
 * 逐字节判定与 -warp 时的 skipped 原因行都用这一份 */
static const UINT64 d12p_rtas_vis_decoded_want[D12P_RTAS_VIS_STRUCTS] = { 192ull, 88ull, 264ull, 264ull };

/* 把上传堆缓冲的整段填成 0xcd：目的缓冲的保护区靠它判定 */
static HRESULT
d12p_rtas_fill_cd(ID3D12Resource *up, UINT64 bytes)
{
   D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
   void *p = NULL;
   const HRESULT hr = up->lpVtbl->Map(up, 0, &none, &p);

   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   memset(p, 0xcd, (size_t)bytes);
   up->lpVtbl->Unmap(up, 0, NULL);
   return S_OK;
}

/* 解码结果头部的两项。没读回数据或连头部都不够长时回 0 */
static void
d12p_rtas_vis_header(const D12P_RTAS_VIS *v, unsigned *out_type, unsigned *out_descs)
{
   UINT32 hdr[2] = { 0u, 0u };

   *out_type = 0u;
   *out_descs = 0u;
   if (v->p == NULL || v->decoded < (UINT64)sizeof(hdr))
      return;
   memcpy(hdr, v->p, sizeof(hdr));
   *out_type = hdr[0];
   *out_descs = hdr[1];
}

/* 把解码结果里的一个 GPU 地址换成回读缓冲里的偏移。落在 [目的地址, 目的地址 + 解码大小) 之外
 * 时返回 0：规范要求解码出的输入数据自带在目的缓冲里，给出的地址都应当落在其中 */
static int
d12p_rtas_vis_off(const D12P_RTAS_VIS *v, UINT64 addr, UINT64 *out_off)
{
   UINT64 gpu;

   if (v->p == NULL || v->dst == NULL)
      return 0;
   gpu = v->dst->lpVtbl->GetGPUVirtualAddress(v->dst);
   if (addr < gpu || addr - gpu >= v->decoded)
      return 0;
   *out_off = addr - gpu;
   return 1;
}

/* 第 i 份几何描述：排在头部之后的第 i 档。越界时回全 0，由判定行报出 */
static void
d12p_rtas_vis_geom(const D12P_RTAS_VIS *v, unsigned i, D3D12_RAYTRACING_GEOMETRY_DESC *out)
{
   UINT64 off;

   memset(out, 0, sizeof(*out));
   off = 8ull + (UINT64)i * (UINT64)sizeof(*out);
   if (v->p == NULL || off + (UINT64)sizeof(*out) > v->decoded)
      return;
   memcpy(out, v->p + off, sizeof(*out));
}

/* 按描述给出的格式、索引与步长取第 tri 个三角形的三个顶点，每个顶点取 12 字节的原始位型
 * （R32G32B32_FLOAT）。返回 0 = 格式、索引或地址不可用，where 写明是哪一项与取值 */
static int
d12p_rtas_vis_tri(const D12P_RTAS_VIS *v, const D3D12_RAYTRACING_GEOMETRY_DESC *g, unsigned tri,
                  unsigned char out[3][12], char *where, size_t wherez)
{
   const UINT64 stride = g->Triangles.VertexBuffer.StrideInBytes;
   unsigned k;

   if (g->Triangles.VertexFormat != DXGI_FORMAT_R32G32B32_FLOAT) {
      snprintf(where, wherez, "vertex_format=%u", (unsigned)g->Triangles.VertexFormat);
      return 0;
   }
   if (stride < 12ull) {
      snprintf(where, wherez, "stride=%llu", (unsigned long long)stride);
      return 0;
   }
   for (k = 0; k < 3u; k++) {
      UINT64 index = (UINT64)tri * 3ull + (UINT64)k;
      UINT64 off = 0ull;
      UINT64 addr;

      if (g->Triangles.IndexFormat != DXGI_FORMAT_UNKNOWN) {
         const unsigned isz = (g->Triangles.IndexFormat == DXGI_FORMAT_R32_UINT) ? 4u : 2u;
         UINT64 ioff = 0ull;

         if (isz == 2u && g->Triangles.IndexFormat != DXGI_FORMAT_R16_UINT) {
            snprintf(where, wherez, "index_format=%u", (unsigned)g->Triangles.IndexFormat);
            return 0;
         }
         if (!d12p_rtas_vis_off(v, g->Triangles.IndexBuffer + index * (UINT64)isz, &ioff) ||
             ioff + (UINT64)isz > v->decoded) {
            snprintf(where, wherez, "index_addr=0x%llx",
                     (unsigned long long)(g->Triangles.IndexBuffer + index * (UINT64)isz));
            return 0;
         }
         if (isz == 4u) {
            UINT32 idx32 = 0u;

            memcpy(&idx32, v->p + ioff, sizeof(idx32));
            index = (UINT64)idx32;
         } else {
            UINT16 idx16 = 0u;

            memcpy(&idx16, v->p + ioff, sizeof(idx16));
            index = (UINT64)idx16;
         }
      }
      addr = g->Triangles.VertexBuffer.StartAddress + index * stride;
      if (!d12p_rtas_vis_off(v, addr, &off) || off + 12ull > v->decoded) {
         snprintf(where, wherez, "vertex_addr=0x%llx", (unsigned long long)addr);
         return 0;
      }
      memcpy(out[k], v->p + off, 12u);
   }
   return 1;
}

/* 按描述给出的地址与步长取第 i 个 AABB。返回 0 = 地址或步长不可用。步长为 0 表示紧排 */
static int
d12p_rtas_vis_aabb(const D12P_RTAS_VIS *v, const D3D12_RAYTRACING_GEOMETRY_DESC *g, unsigned i,
                   D3D12_RAYTRACING_AABB *out)
{
   UINT64 stride = g->AABBs.AABBs.StrideInBytes;
   UINT64 off = 0ull;

   memset(out, 0, sizeof(*out));
   if (stride == 0ull)
      stride = (UINT64)sizeof(*out);
   if (stride < (UINT64)sizeof(*out))
      return 0;
   if (!d12p_rtas_vis_off(v, g->AABBs.AABBs.StartAddress + (UINT64)i * stride, &off))
      return 0;
   if (off + (UINT64)sizeof(*out) > v->decoded)
      return 0;
   memcpy(out, v->p + off, sizeof(*out));
   return 1;
}

/* 规范层面的判定：头的 Type 与 NumDescs、各描述的 Type 与 Flags、描述里的地址落在目的缓冲
 * 之内、三角形的顶点集合与输入逐位相同、AABB 包含输入的盒子、顶层结构的实例描述与构建输入
 * 逐字节相同。失败时 why 写出结构、几何或实例号与字段 */
static int
d12p_rtas_vis_spec(const D12P_RTAS_VIS *v, const D12P_RTAS_SCENE *s, unsigned si, char *why,
                   size_t whysz)
{
   const unsigned want_type = v->bottom ? (unsigned)D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL
                                        : (unsigned)D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
   unsigned type = 0u, nd = 0u, i;

   d12p_rtas_vis_header(v, &type, &nd);
   if (type != want_type) {
      snprintf(why, whysz, "struct=%s header_type=%u want=%u", v->name, type, want_type);
      return 0;
   }
   if (v->bottom) {
      const unsigned want_nd = s->in[si].NumDescs;

      if (nd != want_nd) {
         snprintf(why, whysz, "struct=%s header_descs=%u want=%u", v->name, nd, want_nd);
         return 0;
      }
      for (i = 0; i < nd; i++) {
         const D3D12_RAYTRACING_GEOMETRY_DESC *in =
             (si == D12P_RTAS_VIS_BLAS0) ? &s->geom_blas0[i] : &s->geom_blas1[i];
         D3D12_RAYTRACING_GEOMETRY_DESC g;
         UINT64 off = 0ull;
         char where[48];

         d12p_rtas_vis_geom(v, i, &g);
         if (g.Type != in->Type) {
            snprintf(why, whysz, "struct=%s geom=%u type=%u want=%u", v->name, i, (unsigned)g.Type,
                     (unsigned)in->Type);
            return 0;
         }
         if (g.Flags != in->Flags) {
            snprintf(why, whysz, "struct=%s geom=%u flags=0x%x want=0x%x", v->name, i, (unsigned)g.Flags,
                     (unsigned)in->Flags);
            return 0;
         }
         if (g.Type == D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES) {
            const unsigned ntri = (g.Triangles.IndexCount != 0u) ? (g.Triangles.IndexCount / 3u)
                                                                : (g.Triangles.VertexCount / 3u);
            const unsigned want_ntri = (in->Triangles.IndexCount != 0u) ? (in->Triangles.IndexCount / 3u)
                                                                       : (in->Triangles.VertexCount / 3u);
            unsigned t, k;

            /* 解码出的三角形份数要与输入的几何相同，下面的期望顶点才按同一份数取 */
            if (ntri != want_ntri) {
               snprintf(why, whysz, "struct=%s geom=%u triangles=%u want=%u", v->name, i, ntri, want_ntri);
               return 0;
            }

            if (!d12p_rtas_vis_off(v, g.Triangles.VertexBuffer.StartAddress, &off)) {
               snprintf(why, whysz, "struct=%s geom=%u vertex_base=0x%llx", v->name, i,
                        (unsigned long long)g.Triangles.VertexBuffer.StartAddress);
               return 0;
            }
            if (g.Triangles.Transform3x4 != 0ull && !d12p_rtas_vis_off(v, g.Triangles.Transform3x4, &off)) {
               snprintf(why, whysz, "struct=%s geom=%u transform=0x%llx", v->name, i,
                        (unsigned long long)g.Triangles.Transform3x4);
               return 0;
            }
            if (g.Triangles.IndexFormat != DXGI_FORMAT_UNKNOWN && g.Triangles.IndexCount != 0u &&
                !d12p_rtas_vis_off(v, g.Triangles.IndexBuffer, &off)) {
               snprintf(why, whysz, "struct=%s geom=%u index_buffer=0x%llx", v->name, i,
                        (unsigned long long)g.Triangles.IndexBuffer);
               return 0;
            }
            for (t = 0; t < ntri; t++) {
               unsigned char got[3][12];

               if (!d12p_rtas_vis_tri(v, &g, t, got, where, sizeof(where))) {
                  snprintf(why, whysz, "struct=%s geom=%u tri=%u %s", v->name, i, t, where);
                  return 0;
               }
               for (k = 0; k < 3u; k++) {
                  /* 场景里几何 i 的顶点缓冲从顶点表的第 3*i 个顶点起，第 t 个三角形依次取
                   * 3*i + 3*t + k。顶点表只有 d12p_rtas_tri_verts 那么多顶点 */
                  const unsigned want_idx = 3u * i + 3u * t + k;

                  if (want_idx >= (unsigned)(sizeof(d12p_rtas_tri_verts) / sizeof(d12p_rtas_tri_verts[0]))) {
                     snprintf(why, whysz, "struct=%s geom=%u tri=%u vertex=%u no_expectation", v->name, i, t, k);
                     return 0;
                  }
                  if (memcmp(got[k], d12p_rtas_tri_verts[want_idx], sizeof(got[k])) != 0) {
                     snprintf(why, whysz, "struct=%s geom=%u tri=%u vertex=%u", v->name, i, t, k);
                     return 0;
                  }
               }
            }
         } else if (g.Type == D3D12_RAYTRACING_GEOMETRY_TYPE_PROCEDURAL_PRIMITIVE_AABBS) {
            unsigned j;

            if (!d12p_rtas_vis_off(v, g.AABBs.AABBs.StartAddress, &off)) {
               snprintf(why, whysz, "struct=%s geom=%u aabb_base=0x%llx", v->name, i,
                        (unsigned long long)g.AABBs.AABBs.StartAddress);
               return 0;
            }
            for (j = 0; j < (unsigned)g.AABBs.AABBCount; j++) {
               D3D12_RAYTRACING_AABB box;

               if (!d12p_rtas_vis_aabb(v, &g, j, &box)) {
                  snprintf(why, whysz, "struct=%s geom=%u aabb=%u addr=0x%llx", v->name, i, j,
                           (unsigned long long)g.AABBs.AABBs.StartAddress);
                  return 0;
               }
               /* 解码出的盒子可以更保守（规范允许更大），但必须包含输入的那个盒子 */
               if (!(box.MinX <= d12p_rtas_box_min[0] && box.MinY <= d12p_rtas_box_min[1] &&
                     box.MinZ <= d12p_rtas_box_min[2] && box.MaxX >= d12p_rtas_box_max[0] &&
                     box.MaxY >= d12p_rtas_box_max[1] && box.MaxZ >= d12p_rtas_box_max[2])) {
                  snprintf(why, whysz, "struct=%s geom=%u aabb=%u box=(%g %g %g)-(%g %g %g)", v->name, i, j,
                           (double)box.MinX, (double)box.MinY, (double)box.MinZ, (double)box.MaxX,
                           (double)box.MaxY, (double)box.MaxZ);
                  return 0;
               }
            }
         } else {
            snprintf(why, whysz, "struct=%s geom=%u type=%u unsupported", v->name, i, (unsigned)g.Type);
            return 0;
         }
      }
   } else {
      /* 期望的实例描述按场景的实例表填，表的份数就是判据的上限 */
      D3D12_RAYTRACING_INSTANCE_DESC want[sizeof(d12p_rtas_inst_table) / sizeof(d12p_rtas_inst_table[0])];
      /* 份数取自场景的顶层结构输入，不写死；输入比实例表多时无从取期望值，写原因返回 */
      const unsigned want_nd = s->in[D12P_RTAS_TLAS].NumDescs;

      if (nd != want_nd) {
         snprintf(why, whysz, "struct=%s header_descs=%u want=%u", v->name, nd, want_nd);
         return 0;
      }
      if (want_nd > (unsigned)(sizeof(want) / sizeof(want[0]))) {
         snprintf(why, whysz, "struct=%s instances=%u table=%u", v->name, want_nd,
                  (unsigned)(sizeof(want) / sizeof(want[0])));
         return 0;
      }
      d12p_rtas_inst_table_fill(s, want);
      for (i = 0; i < nd; i++) {
         const UINT64 off = 8ull + (UINT64)i * (UINT64)sizeof(D3D12_RAYTRACING_INSTANCE_DESC);

         if (v->p == NULL || off + (UINT64)sizeof(want[i]) > v->decoded) {
            snprintf(why, whysz, "struct=%s instance=%u out_of_range", v->name, i);
            return 0;
         }
         if (memcmp(v->p + off, &want[i], sizeof(want[i])) != 0) {
            snprintf(why, whysz, "struct=%s instance=%u differs from_build_input", v->name, i);
            return 0;
         }
      }
   }
   return 1;
}

/* 两份解码结果逐字节比较：落在各自目的缓冲里的 8 字节对齐四字先按目的地址换算成偏移再比，
 * 其余逐字节比。顶层结构的实例描述里只有指向底层结构的加速结构地址（不在目的缓冲里），
 * 带本身数据的底层结构副本才用得上换算 */
static int
d12p_rtas_vis_same(const D12P_RTAS_VIS *a, const D12P_RTAS_VIS *b, char *why, size_t whysz)
{
   const UINT64 ga = a->dst->lpVtbl->GetGPUVirtualAddress(a->dst);
   const UINT64 gb = b->dst->lpVtbl->GetGPUVirtualAddress(b->dst);
   UINT64 off = 0ull;

   if (a->decoded != b->decoded) {
      snprintf(why, whysz, "struct=%s decoded=%llu struct=%s decoded=%llu", a->name,
               (unsigned long long)a->decoded, b->name, (unsigned long long)b->decoded);
      return 0;
   }
   while (off < a->decoded) {
      if ((off & 7ull) == 0ull && a->decoded - off >= 8ull) {
         UINT64 va = 0ull, vb = 0ull;

         memcpy(&va, a->p + off, sizeof(va));
         memcpy(&vb, b->p + off, sizeof(vb));
         if (va != vb) {
            const int in_a = (va >= ga && va - ga < a->decoded && ((va - ga) & 7ull) == 0ull);
            const int in_b = (vb >= gb && vb - gb < b->decoded && ((vb - gb) & 7ull) == 0ull);

            if (!in_a || !in_b || va - ga != vb - gb) {
               snprintf(why, whysz, "off=%llu a=0x%llx b=0x%llx", (unsigned long long)off,
                        (unsigned long long)va, (unsigned long long)vb);
               return 0;
            }
         }
         off += 8ull;
      } else {
         if (a->p[off] != b->p[off]) {
            snprintf(why, whysz, "off=%llu a=0x%02x b=0x%02x", (unsigned long long)off, (unsigned)a->p[off],
                     (unsigned)b->p[off]);
            return 0;
         }
         off += 1ull;
      }
   }
   return 1;
}

/* 逐字节判定：解码大小、各描述的各字段、数据区偏移与浮点位型，另核解码大小之后的保护区。
 * 期望值按本驱动的可视化布局：数据区从 8 + 56*G 起，三角形每个 36 字节、AABB 每个 24 字节，
 * 实例描述从头部之后按 64 字节一份紧排 */
static int
d12p_rtas_vis_driver(const D12P_RTAS_VIS *v, unsigned si, char *why, size_t whysz)
{
   const UINT64 gpu = v->dst->lpVtbl->GetGPUVirtualAddress(v->dst);
   UINT64 k;

   for (k = v->decoded; k < v->decoded + D12P_RTAS_VIS_GUARD; k++) {
      if (v->p[k] != 0xcd) {
         snprintf(why, whysz, "struct=%s guard=%llu byte=0x%02x", v->name, (unsigned long long)(k - v->decoded),
                  (unsigned)v->p[k]);
         return 0;
      }
   }
   if (si == D12P_RTAS_VIS_BLAS0) {
      /* 两份三角形几何，各一个顶点在目的缓冲里的三角形：解码 192 字节，数据区从 120 起 */
      unsigned g;

      if (v->decoded != d12p_rtas_vis_decoded_want[si]) {
         snprintf(why, whysz, "struct=%s DecodedSizeInBytes=%llu want=%llu", v->name,
                  (unsigned long long)v->decoded, (unsigned long long)d12p_rtas_vis_decoded_want[si]);
         return 0;
      }
      for (g = 0; g < 2u; g++) {
         const UINT64 base = 120ull + 36ull * (UINT64)g;
         D3D12_RAYTRACING_GEOMETRY_DESC d, want;
         unsigned t;

         d12p_rtas_vis_geom(v, g, &d);
         memset(&want, 0, sizeof(want));
         want.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
         want.Flags = (g == 0u) ? D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE : D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
         want.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
         want.Triangles.VertexCount = 3u;
         want.Triangles.VertexBuffer.StartAddress = gpu + base;
         want.Triangles.VertexBuffer.StrideInBytes = 12ull;
         /* 三角形描述的每个字节都有字段（无填充），整份逐字节比 */
         if (memcmp(&d, &want, sizeof(d)) != 0) {
            snprintf(why, whysz,
                     "struct=blas0 geom=%u desc flags=0x%x vfmt=%u ifmt=%u ic=%u vc=%u vb=0x%llx stride=%llu",
                     g, (unsigned)d.Flags, (unsigned)d.Triangles.VertexFormat, (unsigned)d.Triangles.IndexFormat,
                     d.Triangles.IndexCount, d.Triangles.VertexCount,
                     (unsigned long long)d.Triangles.VertexBuffer.StartAddress,
                     (unsigned long long)d.Triangles.VertexBuffer.StrideInBytes);
            return 0;
         }
         for (t = 0; t < 3u; t++) {
            if (memcmp(v->p + base + 12ull * (UINT64)t, d12p_rtas_tri_verts[3u * g + t], 12u) != 0) {
               snprintf(why, whysz, "struct=blas0 geom=%u vertex=%u bits", g, t);
               return 0;
            }
         }
      }
   } else if (si == D12P_RTAS_VIS_BLAS1) {
      /* 一个 AABB 几何：解码 88 字节，数据区从 64 起 */
      D3D12_RAYTRACING_GEOMETRY_DESC d;
      float box[6];
      unsigned j;

      if (v->decoded != d12p_rtas_vis_decoded_want[si]) {
         snprintf(why, whysz, "struct=%s DecodedSizeInBytes=%llu want=%llu", v->name,
                  (unsigned long long)v->decoded, (unsigned long long)d12p_rtas_vis_decoded_want[si]);
         return 0;
      }
      d12p_rtas_vis_geom(v, 0u, &d);
      /* AABB 描述的尾部没有字段，逐字段比，不比整份 */
      if (d.Type != D3D12_RAYTRACING_GEOMETRY_TYPE_PROCEDURAL_PRIMITIVE_AABBS ||
          d.Flags != D3D12_RAYTRACING_GEOMETRY_FLAG_NONE || d.AABBs.AABBCount != 1ull ||
          d.AABBs.AABBs.StartAddress != gpu + 64ull || d.AABBs.AABBs.StrideInBytes != 24ull) {
         snprintf(why, whysz, "struct=blas1 geom=0 desc type=%u flags=0x%x count=%llu addr=0x%llx stride=%llu",
                  (unsigned)d.Type, (unsigned)d.Flags, (unsigned long long)d.AABBs.AABBCount,
                  (unsigned long long)d.AABBs.AABBs.StartAddress,
                  (unsigned long long)d.AABBs.AABBs.StrideInBytes);
         return 0;
      }
      box[0] = d12p_rtas_box_min[0];
      box[1] = d12p_rtas_box_min[1];
      box[2] = d12p_rtas_box_min[2];
      box[3] = d12p_rtas_box_max[0];
      box[4] = d12p_rtas_box_max[1];
      box[5] = d12p_rtas_box_max[2];
      for (j = 0; j < 6u; j++) {
         UINT32 got = 0u, want = 0u;

         memcpy(&got, v->p + 64ull + 4ull * (UINT64)j, sizeof(got));
         memcpy(&want, &box[j], sizeof(want));
         if (got != want) {
            snprintf(why, whysz, "struct=blas1 aabb=0 field=%u bits=0x%08x want=0x%08x", j, (unsigned)got,
                     (unsigned)want);
            return 0;
         }
      }
   } else if (v->decoded != d12p_rtas_vis_decoded_want[si]) {
      snprintf(why, whysz, "struct=%s DecodedSizeInBytes=%llu want=%llu", v->name,
               (unsigned long long)v->decoded, (unsigned long long)d12p_rtas_vis_decoded_want[si]);
      return 0;
   }
   return 1;
}

/* 工具可视化：解码大小与解码拷贝。先对四份结构各发一次 TOOLS_VISUALIZATION 构建后信息读出
 * 解码大小，再按各自的大小建目的缓冲并解码，最后读回判定。WARP 对构建后信息回 0 时记
 * SKIP reason=no_visualization */
static void
d12p_rtas_vis(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   D12P_RTAS_PASS pass;
   D12P_RTAS_VIS v[D12P_RTAS_VIS_STRUCTS];
   ID3D12Resource *compact = NULL, *pb = NULL, *pb_rb = NULL;
   void *pp = NULL;
   HRESULT map_hr = E_FAIL;
   UINT64 compact_bytes = 0ull;
   char why[192] = "";
   int ok = 1, skip = 0;
   unsigned i;
   static const char *const names[D12P_RTAS_VIS_STRUCTS] = { "blas0", "blas1", "tlas", "compact" };

   memset(&s, 0, sizeof(s));
   memset(&pass, 0, sizeof(pass));
   memset(v, 0, sizeof(v));
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      v[i].name = names[i];
      v[i].bottom = (i == D12P_RTAS_VIS_BLAS0 || i == D12P_RTAS_VIS_BLAS1) ? 1 : 0;
   }

   d12p_rtas_wd_mark(idx, "rtas_vis", "scene_create");
   if (!d12p_rtas_scene_create(dev, &s, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   d12p_rtas_wd_mark(idx, "rtas_vis", "build");
   if (!d12p_rtas_scene_build(dev, &s, why, sizeof(why))) {
      ok = 0;
      goto done;
   }

   /* 顶层结构的压缩副本：与 rtas_copy 的压缩副本同一写法 */
   compact_bytes = d12p_rtas_align256(s.pb[D12P_RTAS_TLAS].ResultDataMaxSizeInBytes);
   if (compact_bytes == 0ull)
      compact_bytes = 256ull;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "vis_compact", compact_bytes, &compact, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   d12p_rtas_wd_mark(idx, "rtas_vis", "copy_compact");
   if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
       pass.list4, compact->lpVtbl->GetGPUVirtualAddress(compact),
       s.as[D12P_RTAS_TLAS]->lpVtbl->GetGPUVirtualAddress(s.as[D12P_RTAS_TLAS]),
       D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
   ok = d12p_rtas_pass_exec(dev, &pass, why, sizeof(why));
   d12p_rtas_pass_destroy(&pass);
   if (!ok)
      goto done;

   v[D12P_RTAS_VIS_BLAS0].src = s.as[D12P_RTAS_VIS_BLAS0];
   v[D12P_RTAS_VIS_BLAS1].src = s.as[D12P_RTAS_VIS_BLAS1];
   v[D12P_RTAS_VIS_TLAS].src = s.as[D12P_RTAS_VIS_TLAS];
   v[D12P_RTAS_VIS_COMPACT].src = compact;

   /* 四份结构的解码大小 */
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "vis_pb", 8ull * D12P_RTAS_VIS_STRUCTS, &pb, why,
                          sizeof(why)) ||
       !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "vis_pb_rb", 8ull * D12P_RTAS_VIS_STRUCTS, &pb_rb,
                          why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   d12p_rtas_wd_mark(idx, "rtas_vis", "postbuild");
   if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   {
      const D3D12_GPU_VIRTUAL_ADDRESS pb_gpu = pb->lpVtbl->GetGPUVirtualAddress(pb);

      for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
         const D3D12_GPU_VIRTUAL_ADDRESS src = v[i].src->lpVtbl->GetGPUVirtualAddress(v[i].src);
         D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info;

         memset(&info, 0, sizeof(info));
         info.DestBuffer = pb_gpu + 8ull * (UINT64)i;
         info.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_TOOLS_VISUALIZATION;
         pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info, 1u, &src);
      }
      d12p_rtas_uav_barrier(pass.base.list, NULL);
      d12p_rtas_copy_out(&pass, pb, 8ull * D12P_RTAS_VIS_STRUCTS, pb_rb, 0ull,
                         D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   }
   ok = d12p_rtas_pass_exec(dev, &pass, why, sizeof(why));
   d12p_rtas_pass_destroy(&pass);
   if (!ok)
      goto done;

   pp = d12p_rtas_map(pb_rb, 8ull * D12P_RTAS_VIS_STRUCTS, &map_hr);
   if (pp == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "step=map_pb hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      memcpy(&v[i].decoded, (const char *)pp + 8ull * (UINT64)i, sizeof(v[i].decoded));
      if (v[i].decoded == 0ull) {
         /* 回 0 只在不给 -warp 时算失败：WARP 可能不支持工具可视化 */
         if (g_warp) {
            skip = 1;
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "struct=%s decoded=0", v[i].name);
         }
      } else if (v[i].decoded > (64ull << 20)) {
         ok = 0;
         snprintf(why, sizeof(why), "struct=%s decoded=%llu too_large", v[i].name,
                  (unsigned long long)v[i].decoded);
      }
   }
   d12p_rtas_unmap(pb_rb);
   pp = NULL;
   if (!ok || skip)
      goto done;

   /* 目的缓冲：默认堆、UAV，大小为对齐的解码大小加保护区，整块先填 0xcd */
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      char step[32];

      v[i].bytes = d12p_rtas_align256(v[i].decoded) + D12P_RTAS_VIS_GUARD;
      snprintf(step, sizeof(step), "vis_dst_%s", v[i].name);
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, step, v[i].bytes, &v[i].dst, why, sizeof(why))) {
         ok = 0;
         goto done;
      }
      snprintf(step, sizeof(step), "vis_up_%s", v[i].name);
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UPLOAD, step, v[i].bytes, &v[i].up, why, sizeof(why))) {
         ok = 0;
         goto done;
      }
      snprintf(step, sizeof(step), "vis_rb_%s", v[i].name);
      if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, step, v[i].bytes, &v[i].rb, why, sizeof(why))) {
         ok = 0;
         goto done;
      }
      if (FAILED(d12p_rtas_fill_cd(v[i].up, v[i].bytes))) {
         ok = 0;
         snprintf(why, sizeof(why), "struct=%s step=fill_cd bytes=%llu", v[i].name,
                  (unsigned long long)v[i].bytes);
         goto done;
      }
      /* 目的缓冲的起点要 256 字节对齐，与加速结构的要求相同 */
      if ((v[i].dst->lpVtbl->GetGPUVirtualAddress(v[i].dst) & 255ull) != 0ull) {
         ok = 0;
         snprintf(why, sizeof(why), "struct=%s dst_addr=0x%llx not_256_aligned", v[i].name,
                  (unsigned long long)v[i].dst->lpVtbl->GetGPUVirtualAddress(v[i].dst));
         goto done;
      }
   }

   /* 第一遍：目的缓冲整块填成预填值。解码大小之外靠保护区判定驱动没有写出去 */
   d12p_rtas_wd_mark(idx, "rtas_vis", "prefill");
   if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      d12p_compute_transition(pass.base.list, v[i].dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_DEST);
      pass.base.list->lpVtbl->CopyBufferRegion(pass.base.list, v[i].dst, 0ull, v[i].up, 0ull, v[i].bytes);
      d12p_compute_transition(pass.base.list, v[i].dst, D3D12_RESOURCE_STATE_COPY_DEST,
                              D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   }
   ok = d12p_rtas_pass_exec(dev, &pass, why, sizeof(why));
   d12p_rtas_pass_destroy(&pass);
   if (!ok)
      goto done;

   /* 第二遍：解码（目的缓冲在 UAV 状态、源在加速结构状态），屏障之后整块拷进回读缓冲 */
   d12p_rtas_wd_mark(idx, "rtas_vis", "decode");
   if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why))) {
      ok = 0;
      goto done;
   }
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
          pass.list4, v[i].dst->lpVtbl->GetGPUVirtualAddress(v[i].dst),
          v[i].src->lpVtbl->GetGPUVirtualAddress(v[i].src),
          D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_VISUALIZATION_DECODE_FOR_TOOLS);
      d12p_rtas_uav_barrier(pass.base.list, NULL);
      d12p_compute_transition(pass.base.list, v[i].dst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                              D3D12_RESOURCE_STATE_COPY_SOURCE);
      pass.base.list->lpVtbl->CopyBufferRegion(pass.base.list, v[i].rb, 0ull, v[i].dst, 0ull, v[i].bytes);
   }
   ok = d12p_rtas_pass_exec(dev, &pass, why, sizeof(why));
   d12p_rtas_pass_destroy(&pass);
   if (!ok)
      goto done;

   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      void *p = d12p_rtas_map(v[i].rb, v[i].bytes, &map_hr);

      if (p == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "struct=%s step=map_rb hr=0x%08lx", v[i].name, (unsigned long)map_hr);
         goto done;
      }
      v[i].p = (const unsigned char *)p;
   }

   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      unsigned type = 0u, nd = 0u;

      d12p_rtas_vis_header(&v[i], &type, &nd);
      printf("%s a%u test=rtas_vis struct=%s type=%u descs=%u decoded=%llu bytes=%llu geom_desc=%llu "
             "inst_desc=%llu\n",
             D12P_RTAS_TAG, idx, v[i].name, type, nd, (unsigned long long)v[i].decoded,
             (unsigned long long)v[i].bytes, (unsigned long long)sizeof(D3D12_RAYTRACING_GEOMETRY_DESC),
             (unsigned long long)sizeof(D3D12_RAYTRACING_INSTANCE_DESC));
   }

   /* 规范层面的判定：每个适配器都判 */
   d12p_rtas_wd_mark(idx, "rtas_vis", "spec");
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      const int pass_spec = d12p_rtas_vis_spec(&v[i], &s, i, why, sizeof(why));

      printf("%s a%u test=rtas_vis struct=%s spec=%s\n", D12P_RTAS_TAG, idx, v[i].name,
             pass_spec ? "PASS" : "FAIL");
      if (!pass_spec) {
         ok = 0;
         goto done;
      }
   }
   {
      const int same = d12p_rtas_vis_same(&v[D12P_RTAS_VIS_TLAS], &v[D12P_RTAS_VIS_COMPACT], why,
                                         sizeof(why));

      printf("%s a%u test=rtas_vis struct=compact spec_same=%s\n", D12P_RTAS_TAG, idx,
             same ? "PASS" : "FAIL");
      if (!same) {
         ok = 0;
         goto done;
      }
   }

   /* 逐字节的判定：只在本驱动上判。WARP 的解码格式与本驱动不同，逐份写出它报的解码大小与
    * 本驱动的期望值，说明跳过的是哪一份、差多少 */
   if (g_warp) {
      for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
         printf("%s a%u test=rtas_vis struct=%s driver=skipped reason=warp_format DecodedSizeInBytes=%llu "
                "want=%llu\n",
                D12P_RTAS_TAG, idx, v[i].name, (unsigned long long)v[i].decoded,
                (unsigned long long)d12p_rtas_vis_decoded_want[i]);
      }
   } else {
      d12p_rtas_wd_mark(idx, "rtas_vis", "driver");
      for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
         const int pass_drv = d12p_rtas_vis_driver(&v[i], i, why, sizeof(why));

         printf("%s a%u test=rtas_vis struct=%s driver=%s\n", D12P_RTAS_TAG, idx, v[i].name,
                pass_drv ? "PASS" : "FAIL");
         if (!pass_drv) {
            ok = 0;
            goto done;
         }
      }
   }

done:
   if (pp != NULL)
      d12p_rtas_unmap(pb_rb);
   for (i = 0; i < D12P_RTAS_VIS_STRUCTS; i++) {
      if (v[i].p != NULL)
         d12p_rtas_unmap(v[i].rb);
      if (v[i].rb != NULL)
         v[i].rb->lpVtbl->Release(v[i].rb);
      if (v[i].up != NULL)
         v[i].up->lpVtbl->Release(v[i].up);
      if (v[i].dst != NULL)
         v[i].dst->lpVtbl->Release(v[i].dst);
   }
   if (pb_rb != NULL)
      pb_rb->lpVtbl->Release(pb_rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   if (compact != NULL)
      compact->lpVtbl->Release(compact);
   d12p_rtas_scene_destroy(&s);
   if (skip)
      d12p_test_skip("rtas_vis", idx, "no_visualization");
   else
      d12p_test("rtas_vis", ok, why);
}

/* 底层结构 0 原地更新：三角形沿 z 平移 +1 */
static void
d12p_rtas_update(unsigned idx, ID3D12Device *dev)
{
   D12P_RTAS_SCENE s;
   D12P_RTAS_PASS pass;
   ID3D12Resource *pb = NULL, *pb2 = NULL, *rb = NULL, *rb2 = NULL, *scratch = NULL;
   void *p = NULL;
   HRESULT map_hr = E_FAIL;
   char why[192] = "";
   int ok = 1;
   UINT64 before = 0ull, after = 0ull;

   memset(&s, 0, sizeof(s));
   d12p_rtas_wd_mark(idx, "rtas_update", "scene_create");
   if (!d12p_rtas_scene_create(dev, &s, why, sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "pb_update", D12P_RTAS_PB_BUF_BYTES, &pb, why,
                                sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "rb_update", D12P_RTAS_PB_BUF_BYTES, &rb, why,
                                sizeof(why)))
      ok = 0;

   /* 第一次构建：带内联的 CURRENT_SIZE，记下更新前的当前大小 */
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_update", "build");
      if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why)))
         ok = 0;
      else {
         d12p_rtas_scene_record_build(pass.list4, &s, pb);
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         d12p_rtas_copy_out(&pass, pb, D12P_RTAS_PB_BUF_BYTES, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         if (!d12p_rtas_pass_exec(dev, &pass, why, sizeof(why)))
            ok = 0;
         d12p_rtas_pass_destroy(&pass);
      }
   }
   if (ok) {
      p = d12p_rtas_map(rb, D12P_RTAS_PB_BUF_BYTES, &map_hr);
      if (p == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "step=map_rb hr=0x%08lx", (unsigned long)map_hr);
      } else {
         before = *(const UINT64 *)(const void *)((const char *)p +
                                                 ((size_t)D12P_RTAS_BLAS0 * D12P_RTAS_PB_BYTES + D12P_RTAS_PB_CURRENT));
         d12p_rtas_unmap(rb);
         p = NULL;
      }
   }

   /* 三角形整体沿 z 平移 +1 之后原地更新：目标与源是同一个地址 */
   if (ok) {
      HRESULT hr = d12p_rtas_write_vertices(s.vtx, 1.0f);
      UINT64 bytes = d12p_rtas_align256(s.pb[D12P_RTAS_BLAS0].UpdateScratchDataSizeInBytes);

      if (FAILED(hr)) {
         ok = 0;
         snprintf(why, sizeof(why), "step=fill_vtx_update hr=0x%08lx", (unsigned long)hr);
      } else if (bytes == 0ull) {
         /* 驱动报的更新草稿为 0 时仍给一块 256 字节的草稿：WARP 报 0（实测），
          * 用最小的合法缓冲照常调用，判据只看设备是否被移除与本项自己的当前大小 */
         bytes = 256ull;
      }
      if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "update_scratch", bytes, &scratch, why, sizeof(why))) {
         ok = 0;
      } else if (ok && (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "pb_update2", D12P_RTAS_PB_BUF_BYTES, &pb2, why,
                                           sizeof(why)) ||
                        !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "rb_update2", D12P_RTAS_PB_BUF_BYTES, &rb2,
                                           why, sizeof(why)))) {
         ok = 0;
      }
   }
   if (ok) {
      d12p_rtas_wd_mark(idx, "rtas_update", "update");
      if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why)))
         ok = 0;
      else {
         D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC desc;
         D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info_desc;
         const D3D12_GPU_VIRTUAL_ADDRESS as_gpu = s.as[D12P_RTAS_BLAS0]->lpVtbl->GetGPUVirtualAddress(s.as[D12P_RTAS_BLAS0]);

         memset(&desc, 0, sizeof(desc));
         desc.DestAccelerationStructureData = as_gpu;
         desc.Inputs = s.in[D12P_RTAS_BLAS0];
         desc.Inputs.Flags |= D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PERFORM_UPDATE;
         desc.SourceAccelerationStructureData = as_gpu;
         desc.ScratchAccelerationStructureData = scratch->lpVtbl->GetGPUVirtualAddress(scratch);
         pass.list4->lpVtbl->BuildRaytracingAccelerationStructure(pass.list4, &desc, 0u, NULL);
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         memset(&info_desc, 0, sizeof(info_desc));
         info_desc.DestBuffer = pb2->lpVtbl->GetGPUVirtualAddress(pb2);
         info_desc.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
         pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info_desc, 1u, &as_gpu);
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         d12p_rtas_copy_out(&pass, pb2, D12P_RTAS_PB_BUF_BYTES, rb2, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         if (!d12p_rtas_pass_exec(dev, &pass, why, sizeof(why)))
            ok = 0;
         d12p_rtas_pass_destroy(&pass);
      }
   }
   if (ok) {
      p = d12p_rtas_map(rb2, D12P_RTAS_PB_BUF_BYTES, &map_hr);
      if (p == NULL) {
         ok = 0;
         snprintf(why, sizeof(why), "step=map_rb2 hr=0x%08lx", (unsigned long)map_hr);
      } else {
         after = *(const UINT64 *)p;
         d12p_rtas_unmap(rb2);
         p = NULL;
      }
   }
   printf("%s a%u test=rtas_update before=%llu after=%llu removed=0x%08lx\n", D12P_RTAS_TAG, idx,
          (unsigned long long)before, (unsigned long long)after,
          (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev));
   if (ok && (before == 0ull || after != before)) {
      ok = 0;
      snprintf(why, sizeof(why), "before=%llu after=%llu", (unsigned long long)before, (unsigned long long)after);
   }
   if (rb2 != NULL)
      rb2->lpVtbl->Release(rb2);
   if (pb2 != NULL)
      pb2->lpVtbl->Release(pb2);
   if (scratch != NULL)
      scratch->lpVtbl->Release(scratch);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   d12p_rtas_scene_destroy(&s);
   d12p_test("rtas_update", ok, why);
}

/* ---- 组表与运行器 ---------------------------------------------------------- */

/* 第一个子测试由运行器自己运行并判定：它的结果决定其余子测试跑不跑 */
static const D12P_SUBTEST d12p_rtas_tests[] = {
   { "rtas_caps", NULL, NULL },
   { "rtas_prebuild", d12p_rtas_prebuild, NULL },
   { "rtas_build", d12p_rtas_build, NULL },
   { "rtas_postbuild", d12p_rtas_postbuild, NULL },
   { "rtas_copy", d12p_rtas_copy, NULL },
   { "rtas_vis", d12p_rtas_vis, NULL },
   { "rtas_update", d12p_rtas_update, NULL },
};

static const D12P_GROUP d12p_rtas_group = {
   d12p_rtas_tests, (unsigned)(sizeof(d12p_rtas_tests) / sizeof(d12p_rtas_tests[0])), NULL,
};
#define D12P_RTAS_SUBTESTS ((unsigned)(sizeof(d12p_rtas_tests) / sizeof(d12p_rtas_tests[0])))

/* -only 核对用：第 i 个子测试的名字 */
static const char *
d12p_rtas_name_at(unsigned i)
{
   return d12p_rtas_tests[i].name;
}

/* 运行 -rtas 组：每个目标适配器按 11_0 建设备并启动看门狗（缺省 60000 ms，-t 改）。
 * 设备建不成、适配器最高只到核心级或给了 -core 时全部子测试打 SKIP；先运行并判定
 * rtas_caps，层级低于 1.1 时其余子测试整组 SKIP reason=raytracing_tier_<值>，给了 -force
 * 时照常运行。设备在建下一个子测试之前被移除时换一台新设备（规则同 -tile）。
 * 给了 -only 时 rtas_caps 照常运行，其余六项只运行列出的，没列出的打 SKIP reason=not_selected：
 * 六项各自建场景，互不依赖。 */
static int
d12p_rtas_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   D12P_RTAS_WD wd;
   const int wd_ok = d12p_rtas_wd_start(&wd);
   int ran = 0;

   if (!wd_ok) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_RTAS_TAG);
      for (unsigned i = 0; i < g_nad; i++) {
         if (!g_warp && g_ad[i].software)
            continue;
         for (unsigned t = 0; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, i + 1u, "no_watchdog");
      }
      return 0;
   }

   for (unsigned i = 0; i < g_nad; i++) {
      const unsigned idx = i + 1u;
      D12P_DLLNOTES notes;
      D12P_CTX ctx;
      ID3D12Device *dev = NULL;
      char lb[1024], ub[1024];
      unsigned long long us = 0ull;
      const char *prev = "create";
      char why[192] = "";
      char reason[40];
      HRESULT hr;
      unsigned tier = 0u;
      int caps_ok = 0;

      if (!g_warp && g_ad[i].software)
         continue;
      d12p_rtas_wd_mark(idx, "create", "device_11_0");
      hr = d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_11_0, &notes, &dev, &us);
      printf("D12P-CREATE a%u via=dxgi fl=11_0 hr=0x%08lx loaded=%s unloaded=%s us=%llu\n", idx, (unsigned long)hr,
             d12p_notes_list(&notes, D12P_LDR_LOADED, lb, sizeof(lb)),
             d12p_notes_list(&notes, D12P_LDR_UNLOADED, ub, sizeof(ub)), us);
      memset(&ctx, 0, sizeof(ctx));
      ctx.dxgi = g_ad[i].dxgi;

      if (dev == NULL) {
         D12P_DLLNOTES core_notes;
         D12P_DEVCAPS core_caps;
         ID3D12Device *core_dev = NULL;
         int core_level;

         memset(&core_caps, 0, sizeof(core_caps));
         (void)d12p_create12(create12, (IUnknown *)g_ad[i].dxgi, D3D_FEATURE_LEVEL_1_0_CORE, &core_notes,
                             &core_dev, NULL);
         if (core_dev != NULL) {
            d12p_devcaps(core_dev, &core_caps);
            core_dev->lpVtbl->Release(core_dev);
         }
         core_level = d12p_caps_core_only(&core_caps);
         for (unsigned t = 0; t < group->n; t++) {
            if (core_level)
               d12p_test_skip(group->tests[t].name, idx, "core_level");
            else
               d12p_skip_line(group->tests[t].name, idx, (unsigned long)hr);
         }
         continue;
      }

      d12p_devcaps(dev, &ctx.caps);
      d12p_caps_line(idx, &ctx.caps);
      if (d12p_caps_core_only(&ctx.caps)) {
         for (unsigned t = 0; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, "core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }

      tier = d12p_rtas_caps_probe(idx, dev, &caps_ok, why, sizeof(why));
      d12p_test(group->tests[0].name, caps_ok, caps_ok ? "" : why);
      prev = group->tests[0].name;
      if (!caps_ok && !g_rtas_force) {
         for (unsigned t = 1u; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, "options5");
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (tier < (unsigned)D3D12_RAYTRACING_TIER_1_1 && !g_rtas_force) {
         snprintf(reason, sizeof(reason), "raytracing_tier_%u", tier);
         for (unsigned t = 1u; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, reason);
         dev->lpVtbl->Release(dev);
         continue;
      }

      ran = 1;
      for (unsigned t = 1u; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         if (!d12p_only_want(st->name)) {
            d12p_test_skip(st->name, idx, "not_selected");
            continue;
         }
         d12p_rtas_wd_mark(idx, st->name, "ensure_device");
         if (!d12p_gfx_ensure_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }

   d12p_rtas_wd_stop(&wd);
   return ran;
}

#endif /* D12PROBE_RTAS_H */
