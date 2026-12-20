/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_compute.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PCS
 *
 * d3d12probe 的 -compute 组（模块文档 docs\d3d12\testing\probe-compute\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_pso.h、d3d12probe_bind.h 与 d3d12probe_cmd.h 之后
 * 包含一次，不单独编译：用那里的着色器容器（d3d12probe_pso_dxil.h 与 d12p_pso_find）、
 * 根签名与计算管线状态的建立（d12p_pso_bind_desc、d12p_pso_fill_tables、d12p_pso_open_rs、
 * d12p_pso_open_cs，范围按 d12p_pso_span）、执行等待（d12p_cmd_*）、描述符堆（d12p_bind_*）、
 * 缓冲与队列的建法（d12p_buffer_create、d12p_queue_create）、判定与输出（d12p_test）与
 * 子测试的公共运行器（d12p_run_group：每个适配器建一次 1_0_CORE 设备、依次运行下面的
 * 子测试表、设备被移除后换新设备）。着色器取自 d3d12probe_pso_dxil.h，另有一份只给本组
 * 用的 cs_table_struct_id（d3d12probe_compute_dxil.h，HLSL 在 hlsl\ 目录）。
 *
 * 适配器最高只到核心级时，运行时拒绝类型化缓冲视图并移除设备（条件见模块文档"核心级
 * 设备上运行时多出的校验"）。"按元素下标写 id+1"的各处因此有两种写法，按每台设备查到
 * 的最高等级选（d12p_compute_idview）：
 *   - 类型化：R32_UINT 的 UAV 配 cs_table_typed（RWBuffer<uint>）；
 *   - 结构化：格式 UNKNOWN、步长 4 的 UAV 配 cs_table_struct_id（RWStructuredBuffer<uint>），
 *     只到核心级的适配器用这一种。两份着色器写出的内容相同，读回的判法不变。
 * 核心级上没有对应写法的只有类型化格式本身的两处：compute_table 的 cs_table_typed 那一次派发
 * 与 compute_clear 的三种类型化格式，明细行写 SKIP judged=0 reason=core_level。
 *
 * 资源状态一律显式转换：默认堆的缓冲建出时是 COMMON，用作 UAV 之前录一条
 * COMMON→UNORDERED_ACCESS，派发之后录一条 UNORDERED_ACCESS→COPY_SOURCE 再拷到回读堆。
 * 只有上传堆到默认堆的预填拷贝依赖 D3D12 的隐式提升（拷完之后录 COPY_DEST→目的状态），
 * 与 -cmd 的 cmd_barrier 同一做法。
 *
 * 子测试：
 *   compute_root    三份计算管线状态在根参数上取数，各派发 1 组（工作组 1×1×1），结果
 *                   拷到回读堆比对：
 *                   - cs_root_uav_raw：根 UAV u0（SetComputeRootUnorderedAccessView），
 *                     着色器在偏移 0 写 1；
 *                   - cs_root_cbv：根 CBV b0 一个双字（SetComputeRootConstantBufferView，
 *                     地址取自上传堆的常量缓冲，值为 0x11223344），着色器把该双字写到 u0；
 *                   - cs_root_constants：b0 上 4 个双字的根常量
 *                     （SetComputeRoot32BitConstants，取值 7、11、13、17），着色器把四者
 *                     之和写到 u0。
 *   compute_table   一块着色器可见的 CBV/SRV/UAV 堆 + SetDescriptorHeaps +
 *                   SetComputeRootDescriptorTable：
 *                   - cs_table_raw：u0 表里一个原始 UAV，先把偏移 0 预填 5，派发 1 组后
 *                     着色器读 5 写 6；
 *                   - cs_table_structured：t0 表里一个结构化 SRV（步长 4，第 i 项取
 *                     0x1000+i），u0 表里一个原始 UAV，派发 1 组把 SRV 第 0 项写到 u0；
 *                   - cs_table_typed：u0 表里一个 R32_UINT 的类型化 UAV，
 *                     Dispatch(64,1,1) 写 buf[id.x] = id.x + 1。只到核心级的适配器上
 *                     这一次派发不做（SKIP），改用步长 4 的结构化 UAV 配 cs_table_struct_id
 *                     做同样的派发与读回。
 *                   三个建视图的入口没有返回值，建完之后 GetDeviceRemovedReason 不是
 *                   S_OK 时本项失败，原因写移除原因。
 *   compute_counter cs_counter：u0 表里一个结构化 UAV（步长 4，64 项，计数器在第 4096
 *                   字节），派发前先把第 4096 字节清零，派发 32 组（工作组 1×1×1），
 *                   每次调用 IncrementCounter 一次，读回计数器应为 32。
 *   compute_queues  计算队列上用 cs_table_typed 派发 5 次（4 次 65535 组加 1 次 4 组，
 *                   共 262144 个元素，正好写满 1 MiB）后 Signal 栅栏到 1；复制队列先
 *                   Wait(fence,1) 再把 1 MiB 拷到回读堆并 Signal 到 2，读回逐双字比对。
 *                   每维线程组上限 65535（D3D12 的常量），写满 1 MiB 需要五次派发。
 *   compute_clear   四种缓冲 UAV 的清除，每种做整视图与元素 [8, 24) 的矩形两阶段：
 *                   原始视图用 ClearUnorderedAccessViewUint（第一个值按 4 字节重复）、
 *                   类型化 R32_UINT 用 Uint、类型化 R16G16B16A16_UINT 用 Uint（四个 16 位
 *                   值按 R、G、B、A 打包，走内部计算着色器）、类型化 R32_FLOAT 用 Float。
 *                   矩形那一阶段只清 16 个元素，其余保持整视图那一阶段的值。只到核心级的
 *                   适配器上只做原始视图一种，三种类型化格式不建视图，各写一行 SKIP。
 *   compute_indirect 一个只含派发参数的命令签名（步长 12 字节，四条命令，MaxCommandCount
 *                   为 4）：不给计数缓冲时四条都执行，cs_table_typed 写满 64 个元素；
 *                   计数缓冲给 2 时只执行前两条，后 32 个元素保持初值。
 *   compute_e2e    一张列表依次录：根签名与描述符表、两个时间戳夹住五次派发（写满
 *                   1 MiB）、1 MiB 那块 UAV 的资源屏障（UAV 类型）、清另一块 256 字节的
 *                   UAV、两块 UAV 转到 COPY_SOURCE 后各拷到回读堆、两个时间戳解析到回读
 *                   堆；执行后三块回读缓冲全部核对，时间戳折算的时长不超过 1 s。
 *   compute_loop    建拆计算管线状态、分配器与列表各 200 次，每次录一次 1 组的派发并
 *                   关闭；打印前后的句柄数与私有字节数，两个差值只打印，不判增长。
 *
 * compute_queues、compute_indirect 与 compute_e2e 写 id+1 的 UAV 按文件头的两种写法选，
 * 各自 stage=setup 一行的末尾写 uav=<typed|structured> shader=<着色器>；compute_e2e 清除
 * 的那块 UAV 在只到核心级的适配器上用原始视图（行末 clear_uav=<typed|raw>）。
 *
 * 建不成设备时八个子测试都打 SKIP 与建设备的 hr，不计入 RESULT 的 pass 与 fail。
 *
 * 队列、分配器、列表、缓冲、描述符堆、根签名与管线状态只在本程序自己的设备上建拆，
 * 建完即拆；不开窗口，不绘制，不改注册表。
 */
#ifndef D12PROBE_COMPUTE_H
#define D12PROBE_COMPUTE_H

#include "d3d12probe_pso_dxil.h"
#include "d3d12probe_compute_dxil.h"

/* 按名字取着色器容器：先查本组自带的一份，再查 -pso 的名单 */
static const struct d12p_pso_dxil *
d12p_compute_find(const char *name)
{
   for (unsigned i = 0; i < d12p_compute_dxil_count; i++)
      if (strcmp(d12p_compute_dxil_table[i].name, name) == 0)
         return &d12p_compute_dxil_table[i];
   return d12p_pso_find(name);
}

/* "按元素下标写 id+1"的 UAV 的一种写法：着色器、视图的格式与步长，name 写进明细行 */
typedef struct D12P_COMPUTE_IDVIEW {
   const char *name;
   const char *shader;
   DXGI_FORMAT format;
   unsigned stride;
} D12P_COMPUTE_IDVIEW;

static const D12P_COMPUTE_IDVIEW d12p_compute_idview_typed = {
   "typed", "cs_table_typed", DXGI_FORMAT_R32_UINT, 0u,
};
static const D12P_COMPUTE_IDVIEW d12p_compute_idview_structured = {
   "structured", "cs_table_struct_id", DXGI_FORMAT_UNKNOWN, 4u,
};

/* 只到核心级的适配器用结构化的写法：运行时在那里拒绝类型化缓冲视图并移除设备 */
static const D12P_COMPUTE_IDVIEW *
d12p_compute_idview(const D12P_CTX *ctx)
{
   return d12p_caps_core_only(&ctx->caps) ? &d12p_compute_idview_structured : &d12p_compute_idview_typed;
}

/* 只到核心级的适配器上不做的类型化一支：明细行写 SKIP 与原因，不判定。what 是这一支
 * 在本子测试明细行里的标识字段。 */
static void
d12p_compute_core_skip(unsigned idx, const char *test, const char *what)
{
   printf("D12P-CMP a%u test=%s %s SKIP judged=0 reason=core_level\n", idx, test, what);
}

/* 回读堆缓冲：类型化 UAV 那一次派发要读回 64 个双字（256 字节） */
#define D12P_COMPUTE_RB_BYTES 256u
/* 根 CBV 的常量缓冲：一个双字，大小取 256 字节（CBV 的放置对齐） */
#define D12P_COMPUTE_CBV_BYTES 256u
#define D12P_COMPUTE_CBV_VALUE 0x11223344u

/* 根常量：四个双字，着色器写它们的和 */
static const UINT32 d12p_compute_constants[4] = { 7u, 11u, 13u, 17u };
#define D12P_COMPUTE_CONST_SUM 48u

/* 原始 UAV 的缓冲：64 KiB；cs_table_raw 的第 0 个双字预填 5，派发之后应是 6 */
#define D12P_COMPUTE_RAW_BYTES (64u * 1024u)
#define D12P_COMPUTE_RAW_ELEMENTS (D12P_COMPUTE_RAW_BYTES / 4u)
#define D12P_COMPUTE_RAW_SEED 5u

/* 结构化 SRV：64 项、步长 4 字节，第 i 项取 0x1000 + i */
#define D12P_COMPUTE_STRUCT_STRIDE 4u
#define D12P_COMPUTE_STRUCT_ELEMENTS 64u
#define D12P_COMPUTE_STRUCT_BASE 0x1000u

/* 类型化 UAV：64 项，派发 64 组 */
#define D12P_COMPUTE_TYPED_ELEMENTS 64u

/* 计数器：64 项、步长 4 字节，计数器在第 4096 字节（计数器的放置对齐），派发 32 组 */
#define D12P_COMPUTE_COUNTER_ELEMENTS 64u
#define D12P_COMPUTE_COUNTER_STRIDE 4u
#define D12P_COMPUTE_COUNTER_OFF 4096u
#define D12P_COMPUTE_COUNTER_BYTES 8192u
#define D12P_COMPUTE_COUNTER_GROUPS 32u

/* compute_queues 的缓冲 1 MiB：每维线程组上限 65535，因此分成 4 段 65535 组加 1 段 4 组 */
#define D12P_COMPUTE_QUEUE_BYTES (1024u * 1024u)
#define D12P_COMPUTE_QUEUE_CHUNK 65535u
#define D12P_COMPUTE_QUEUE_TAIL 4u
#define D12P_COMPUTE_QUEUE_CHUNKS 5u

/* compute_clear：四个缓冲各 64 个元素，矩形取元素 [8, 24)，回读缓冲放得下最大的元素（8 字节） */
#define D12P_COMPUTE_CLEAR_ELEMENTS 64u
#define D12P_COMPUTE_CLEAR_RECT_FIRST 8u
#define D12P_COMPUTE_CLEAR_RECT_COUNT 16u
#define D12P_COMPUTE_CLEAR_RB_BYTES (D12P_COMPUTE_CLEAR_ELEMENTS * 8u)

/* compute_indirect：四条派发参数（x 维 16、32、48、64），步长 12 字节，MaxCommandCount 4。
 * 计数为 2 时只执行前两条，写前 32 个元素 */
#define D12P_COMPUTE_INDIRECT_ELEMENTS 64u
#define D12P_COMPUTE_INDIRECT_STRIDE 12u
#define D12P_COMPUTE_INDIRECT_COMMANDS 4u
#define D12P_COMPUTE_INDIRECT_WRITTEN 32u
#define D12P_COMPUTE_INDIRECT_SEED 0xa5a5a5a5u
#define D12P_COMPUTE_INDIRECT_BYTES (D12P_COMPUTE_INDIRECT_ELEMENTS * 4u)

/* compute_e2e：1 MiB 的派发（五次，每维上限 65535）、另一个 UAV 清 64 个元素、两个时间戳 */
#define D12P_COMPUTE_E2E_BYTES (1024u * 1024u)
#define D12P_COMPUTE_E2E_CHUNK 65535u
#define D12P_COMPUTE_E2E_TAIL 4u
#define D12P_COMPUTE_E2E_CHUNKS 5u
#define D12P_COMPUTE_E2E_CLEAR_ELEMENTS 64u
#define D12P_COMPUTE_E2E_CLEAR_BYTES (D12P_COMPUTE_E2E_CLEAR_ELEMENTS * 4u)
#define D12P_COMPUTE_E2E_CLEAR_VALUE 0x5a5a5a5au
#define D12P_COMPUTE_E2E_TS_BYTES 16u
#define D12P_COMPUTE_E2E_MAX_US 1000000ull

/* compute_loop：建拆管线状态、分配器与列表各 200 次 */
#define D12P_COMPUTE_LOOP_N 200u

/* 根参数子测试读回一个双字 */
static UINT32
d12p_compute_want_root_uav(UINT64 i)
{
   (void)i;
   return 1u;
}

static UINT32
d12p_compute_want_root_cbv(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_CBV_VALUE;
}

static UINT32
d12p_compute_want_root_constants(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_CONST_SUM;
}

/* cs_table_raw 把预填的 5 读出来、写 6 */
static UINT32
d12p_compute_want_table_raw(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_RAW_SEED + 1u;
}

/* cs_table_structured 把 SRV 第 0 项写到 UAV 偏移 0 */
static UINT32
d12p_compute_want_table_struct(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_STRUCT_BASE;
}

/* cs_table_typed 写 buf[id.x] = id.x + 1，第 i 个双字应是 i + 1 */
static UINT32
d12p_compute_want_table_typed(UINT64 i)
{
   return (UINT32)i + 1u;
}

/* 计数器自增 32 次 */
static UINT32
d12p_compute_want_counter(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_COUNTER_GROUPS;
}

/*
 * compute_queues 的每一段派发的 x 维从 0 起，五次派发各写一段 65535 个元素（最后一段
 * 4 个）。因此第 i 个双字应是它在所在段内的序号加 1，不是整个缓冲里的序号加 1。
 */
static UINT32
d12p_compute_want_queue(UINT64 i)
{
   const UINT64 chunk = D12P_COMPUTE_QUEUE_CHUNK;

   return (UINT32)(i % chunk) + 1u;
}

/* 间接派发给了计数缓冲 2：只执行 x 维 16 与 32 的两条，前 32 个元素是 id+1，其余保持初值 */
static UINT32
d12p_compute_want_indirect_counted(UINT64 i)
{
   return i < (UINT64)D12P_COMPUTE_INDIRECT_WRITTEN ? (UINT32)i + 1u : D12P_COMPUTE_INDIRECT_SEED;
}

/* compute_e2e 里清掉的 UAV：64 个元素都是同一个值 */
static UINT32
d12p_compute_want_e2e_clear(UINT64 i)
{
   (void)i;
   return D12P_COMPUTE_E2E_CLEAR_VALUE;
}

/* 映射回读堆，从字节偏移 off 起按每个双字的期望比对 bytes 字节（bytes 是 4 的倍数）。
 * got 写出第一个双字的实际值，diff 写出不一致的双字个数（映射失败时写全体）。
 * 返回映射调用的结果。 */
static HRESULT
d12p_compute_read(ID3D12Resource *rb, UINT64 off, UINT64 bytes, UINT32 (*want)(UINT64), UINT32 *got,
                  UINT64 *diff)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   const UINT64 base = off / 4u;
   const UINT64 n = bytes / 4u;
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)(off + bytes);
   *got = 0xffffffffu;
   *diff = n;
   const HRESULT hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *got = ((const UINT32 *)p)[base];
   *diff = 0;
   for (UINT64 i = 0; i < n; i++)
      if (((const UINT32 *)p)[base + i] != want(i))
         (*diff)++;
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 一条整资源的转换屏障 */
static void
d12p_compute_transition(ID3D12GraphicsCommandList *cl, ID3D12Resource *res, D3D12_RESOURCE_STATES before,
D3D12_RESOURCE_STATES after)
{
   D3D12_RESOURCE_BARRIER b;

   memset(&b, 0, sizeof(b));
   b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
   b.Transition.pResource = res;
   b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
   b.Transition.StateBefore = before;
   b.Transition.StateAfter = after;
   cl->lpVtbl->ResourceBarrier(cl, 1, &b);
}

/* 描述符堆的 GPU 起点加上 index 个增量 */
static D3D12_GPU_DESCRIPTOR_HANDLE
d12p_compute_gpu_slot(UINT64 start, unsigned index, UINT increment)
{
   D3D12_GPU_DESCRIPTOR_HANDLE h;

   h.ptr = start + (UINT64)index * (UINT64)increment;
   return h;
}

/*
 * 写一个缓冲 UAV 视图。原始视图要是 R32_TYPELESS 加 RAW 标志，类型化视图给出格式
 * （例如 R32_UINT），结构化视图给 UNKNOWN 与元素步长。计数器只有结构化视图用：
 * counter_res 非空时写在 counter_off 处。
 */
static void
d12p_compute_uav(ID3D12Device *dev, ID3D12Resource *res, ID3D12Resource *counter_res, DXGI_FORMAT format,
                 unsigned first, unsigned count, unsigned stride, UINT64 counter_off,
                 D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;

   memset(&uav, 0, sizeof(uav));
   uav.Format = format;
   uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
   uav.Buffer.FirstElement = first;
   uav.Buffer.NumElements = count;
   uav.Buffer.StructureByteStride = stride;
   uav.Buffer.CounterOffsetInBytes = counter_off;
   uav.Buffer.Flags = (format == DXGI_FORMAT_R32_TYPELESS) ? D3D12_BUFFER_UAV_FLAG_RAW : D3D12_BUFFER_UAV_FLAG_NONE;
   dev->lpVtbl->CreateUnorderedAccessView(dev, res, counter_res, &uav, slot);
}

/* 写一个缓冲 SRV 视图：结构化视图给 UNKNOWN 与元素步长 */
static void
d12p_compute_srv(ID3D12Device *dev, ID3D12Resource *res, DXGI_FORMAT format, unsigned first, unsigned count,
                 unsigned stride, D3D12_CPU_DESCRIPTOR_HANDLE slot)
{
   D3D12_SHADER_RESOURCE_VIEW_DESC srv;

   memset(&srv, 0, sizeof(srv));
   srv.Format = format;
   srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
   srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
   srv.Buffer.FirstElement = first;
   srv.Buffer.NumElements = count;
   srv.Buffer.StructureByteStride = stride;
   srv.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
   dev->lpVtbl->CreateShaderResourceView(dev, res, &srv, slot);
}

/*
 * 一份用根参数取数的计算管线状态：1.0 版根签名，第一个根参数是根 CBV 或根常量
 * （with_cbv 与 with_const 最多选一），第二个根参数是 u0 的根 UAV（与 -pso 的
 * pso_root 相同）。stage 写出失败发生的一步；失败时 rs 与 pso 都为空。
 */
static HRESULT
d12p_compute_open_root(ID3D12Device *dev, const char *shader, int with_cbv, int with_const, unsigned dwords,
                       ID3D12RootSignature **rs, ID3D12PipelineState **pso, const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find(shader);
   D3D12_ROOT_PARAMETER params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (!d12p_pso_container_ok(sh))
      return E_FAIL;
   d12p_pso_bind_desc(params, (with_cbv || with_const) ? 2u : 1u, with_cbv, with_const, dwords, &ver);
   *stage = "serialize";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/*
 * 一份用描述符表取数的计算管线状态：1.1 版根签名，每张单范围表各占一个根参数。
 * 范围表由调用方给出（一或两个），表内的槽位在录制时绑定。
 */
static HRESULT
d12p_compute_open_table(ID3D12Device *dev, const char *shader, const struct d12p_pso_span *spans,
                        unsigned nspans, ID3D12RootSignature **rs, ID3D12PipelineState **pso,
                        const char **stage)
{
   const struct d12p_pso_dxil *sh = d12p_compute_find(shader);
   D3D12_DESCRIPTOR_RANGE1 ranges[2];
   D3D12_ROOT_PARAMETER1 params[2];
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   HRESULT hr;

   *rs = NULL;
   *pso = NULL;
   *stage = "container";
   if (nspans < 1u || nspans > 2u || !d12p_pso_container_ok(sh))
      return E_FAIL;
   d12p_pso_fill_tables(ranges, params, nspans, spans, &ver);
   *stage = "serialize";
   hr = d12p_pso_open_rs(dev, &ver, rs, stage);
   if (FAILED(hr) || *rs == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *stage = "pso";
   hr = d12p_pso_open_cs(dev, *rs, sh, pso);
   if (FAILED(hr) || *pso == NULL) {
      (*rs)->lpVtbl->Release(*rs);
      *rs = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return hr;
}

/* 一个子测试用的一条队列、一个命令分配器与一张命令列表 */
typedef struct D12P_COMPUTE_PASS {
   ID3D12CommandQueue *queue;
   ID3D12CommandAllocator *alloc;
   ID3D12GraphicsCommandList *list;
} D12P_COMPUTE_PASS;

/* 普通优先级的队列、同一类型的分配器与列表。失败时保留已建出的对象，
 * 由 d12p_compute_pass_destroy 一并释放。 */
static HRESULT
d12p_compute_pass_create(ID3D12Device *dev, D3D12_COMMAND_LIST_TYPE type, D12P_COMPUTE_PASS *pass)
{
   HRESULT hr;

   memset(pass, 0, sizeof(*pass));
   hr = d12p_queue_create(dev, type, &pass->queue);
   if (FAILED(hr) || pass->queue == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandAllocator(dev, type, &IID_ID3D12CommandAllocator, (void **)&pass->alloc);
   if (FAILED(hr) || pass->alloc == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   hr = dev->lpVtbl->CreateCommandList(dev, 0, type, pass->alloc, NULL, &IID_ID3D12GraphicsCommandList,
                                       (void **)&pass->list);
   return (FAILED(hr) || pass->list == NULL) ? (FAILED(hr) ? hr : E_FAIL) : S_OK;
}

static void
d12p_compute_pass_destroy(D12P_COMPUTE_PASS *pass)
{
   if (pass->list != NULL)
      pass->list->lpVtbl->Release(pass->list);
   if (pass->alloc != NULL)
      pass->alloc->lpVtbl->Release(pass->alloc);
   if (pass->queue != NULL)
      pass->queue->lpVtbl->Release(pass->queue);
   memset(pass, 0, sizeof(*pass));
}

/*
 * 一次派发要的东西。root 非 0 时用根参数（1.0 版根签名），否则用描述符表（1.1 版）。
 * 根参数的三组接法由 root_cbv 与 root_const 选择：根 CBV 或根常量占 0 号，根 UAV 总
 * 是最后一个参数。表那一组的绑定下标在 slots 里。
 *
 * prefill 非空时，派发之前先把 up 的 prefill_up_off 处的 prefill_bytes 字节拷进
 * prefill 的 prefill_dst_off 处，并从 COPY_DEST 转到 prefill_after；prefill_after
 * 不是 UNORDERED_ACCESS 时另把 out 从 COMMON 转到 UNORDERED_ACCESS。
 * 派发之后 out 从 UNORDERED_ACCESS 转到 COPY_SOURCE，再从 copy_src_off 拷
 * copy_bytes 字节到回读堆的 read_off 处。
 */
typedef struct D12P_COMPUTE_RUN {
   const char *test; /* 子测试名，写进明细行 */
   const char *shader;
   int root;
   int root_cbv;
   int root_const;
   unsigned root_dwords;
   UINT64 root_cbv_gpu; /* 根 CBV 的 GPU 地址 */
   UINT64 out_gpu;      /* 根 UAV 的 GPU 地址 */
   const struct d12p_pso_span *spans;
   unsigned nspans;
   unsigned slots[2];
   unsigned nslots;
   ID3D12Resource *out;
   ID3D12Resource *prefill;
   ID3D12Resource *up;
   UINT64 prefill_up_off;
   UINT64 prefill_bytes;
   UINT64 prefill_dst_off;
   D3D12_RESOURCE_STATES prefill_after;
   unsigned dispatch_x;
   unsigned dispatch_y;
   unsigned dispatch_z;
   UINT64 copy_src_off;
   UINT64 copy_bytes;
   UINT64 read_off;
   UINT64 read_bytes;
   UINT32 (*want)(UINT64);
} D12P_COMPUTE_RUN;

/*
 * 运行一次：建根签名与管线状态、按 *recorded 决定是否先复位列表、录派发、关闭、执行加
 * 等待、读回比对，最后判这一次。*recorded 为 0 时列表建出即已录制，不复位。
 * 返回这一次是否通过；why 为空时写第一条失败原因。
 */
static int
d12p_compute_round(unsigned idx, ID3D12Device *dev, D12P_COMPUTE_PASS *pass, int *recorded,
                   ID3D12DescriptorHeap *heap, UINT64 heap_gpu, UINT increment, ID3D12Resource *rb,
                   const struct D12P_COMPUTE_RUN *run, char *why, size_t whysz)
{
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   const char *stage = "";
   const HRESULT open_hr =
      run->root ? d12p_compute_open_root(dev, run->shader, run->root_cbv, run->root_const, run->root_dwords,
                                         &rs, &pso, &stage)
                : d12p_compute_open_table(dev, run->shader, run->spans, run->nspans, &rs, &pso, &stage);

   printf("D12P-CMP a%u test=%s shader=%s bind=%s stage=%s hr=0x%08lx\n", idx, run->test, run->shader,
          run->root ? "root" : "table", (open_hr == S_OK) ? "ok" : stage, (unsigned long)open_hr);
   if (FAILED(open_hr) || rs == NULL || pso == NULL) {
      if (why[0] == '\0')
         snprintf(why, whysz, "shader=%s stage=%s hr=0x%08lx", run->shader, stage, (unsigned long)open_hr);
      return 0;
   }

   ID3D12GraphicsCommandList *cl = pass->list;
   const HRESULT reset_hr = *recorded ? cl->lpVtbl->Reset(cl, pass->alloc, NULL) : S_OK;
   *recorded = 1;
   if (FAILED(reset_hr)) {
      if (why[0] == '\0')
         snprintf(why, whysz, "shader=%s reset_hr=0x%08lx", run->shader, (unsigned long)reset_hr);
      pso->lpVtbl->Release(pso);
      rs->lpVtbl->Release(rs);
      return 0;
   }

   if (run->prefill != NULL) {
      cl->lpVtbl->CopyBufferRegion(cl, run->prefill, run->prefill_dst_off, run->up, run->prefill_up_off,
                                   run->prefill_bytes);
      d12p_compute_transition(cl, run->prefill, D3D12_RESOURCE_STATE_COPY_DEST, run->prefill_after);
   }
   if (run->prefill == NULL || run->prefill_after != D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
      d12p_compute_transition(cl, run->out, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

   cl->lpVtbl->SetComputeRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   if (run->root) {
      if (run->root_cbv)
         cl->lpVtbl->SetComputeRootConstantBufferView(cl, 0, run->root_cbv_gpu);
      if (run->root_const)
         cl->lpVtbl->SetComputeRoot32BitConstants(cl, 0, run->root_dwords, d12p_compute_constants, 0);
      cl->lpVtbl->SetComputeRootUnorderedAccessView(cl, (run->root_cbv || run->root_const) ? 1u : 0u,
                                                    run->out_gpu);
   } else {
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      for (unsigned i = 0; i < run->nslots; i++)
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, i,
                                                   d12p_compute_gpu_slot(heap_gpu, run->slots[i], increment));
   }
   cl->lpVtbl->Dispatch(cl, run->dispatch_x, run->dispatch_y, run->dispatch_z);
   d12p_compute_transition(cl, run->out, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, run->read_off, run->out, run->copy_src_off, run->copy_bytes);

   const HRESULT close_hr = cl->lpVtbl->Close(cl);
   D12P_CMD_RUN exec;
   UINT32 got = 0xffffffffu;
   UINT64 diff = run->read_bytes / 4u;
   d12p_cmd_execute_wait(dev, pass->queue, cl, &exec);
   const HRESULT read_hr = SUCCEEDED(close_hr)
                              ? d12p_compute_read(rb, run->read_off, run->read_bytes, run->want, &got, &diff)
                              : E_FAIL;
   printf("D12P-CMP a%u test=%s shader=%s dispatch=%u,%u,%u close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_hr=0x%08lx got=0x%08lx want=0x%08lx diff=%llu\n",
          idx, run->test, run->shader, run->dispatch_x, run->dispatch_y, run->dispatch_z,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait, (unsigned long)read_hr,
          (unsigned long)got, (unsigned long)run->want(0), (unsigned long long)diff);

   pso->lpVtbl->Release(pso);
   rs->lpVtbl->Release(rs);
   return d12p_cmd_round_tail(why, whysz, run->shader, close_hr, &exec, read_hr, diff);
}

/* compute_root：三份用根参数取数的计算管线状态，各派发 1 组并读回。返回时判定一行。 */
static void
d12p_compute_root(unsigned idx, ID3D12Device *dev)
{
   D12P_COMPUTE_PASS pass;
   ID3D12Resource *up = NULL;                     /* 根 CBV 的常量缓冲 */
   ID3D12Resource *uav[3] = { NULL, NULL, NULL }; /* 三份的输出缓冲 */
   ID3D12Resource *rb = NULL;
   UINT64 gpu[3] = { 0, 0, 0 };
   UINT64 cbv_gpu = 0;
   char why[256] = "";
   int ok = 1;
   int recorded = 0;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT m_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_COMPUTE_CBV_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
      for (unsigned k = 0; k < 3 && SUCCEEDED(r_hr); k++)
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_RAW_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav[k]);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_RB_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;
      m_hr = up->lpVtbl->Map(up, 0, &none, &p);
      if (SUCCEEDED(m_hr) && p != NULL) {
         ((UINT32 *)p)[0] = D12P_COMPUTE_CBV_VALUE;
         up->lpVtbl->Unmap(up, 0, NULL);
      } else {
         m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(m_hr)) {
      cbv_gpu = up->lpVtbl->GetGPUVirtualAddress(up);
      for (unsigned k = 0; k < 3; k++)
         gpu[k] = uav[k]->lpVtbl->GetGPUVirtualAddress(uav[k]);
   }
   printf("D12P-CMP a%u test=compute_root stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "cbv_gpu=0x%llx\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)m_hr, (unsigned long long)cbv_gpu);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(m_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)m_hr);
   } else if (cbv_gpu == 0) {
      ok = 0;
      snprintf(why, sizeof(why), "resource=cbv gpu=0x%llx", (unsigned long long)cbv_gpu);
   } else {
      for (unsigned k = 0; k < 3 && ok; k++)
         if (gpu[k] == 0) {
            ok = 0;
            snprintf(why, sizeof(why), "resource=uav%u gpu=0x%llx", k, (unsigned long long)gpu[k]);
         }
   }

   /* 三份的状态一行一个。cs_root_cbv 与 cs_root_constants 的 u0 是 1 号根参数 */
   if (ok) {
      struct D12P_COMPUTE_RUN run;

      memset(&run, 0, sizeof(run));
      run.test = "compute_root";
      run.shader = "cs_root_uav_raw";
      run.root = 1;
      run.out = uav[0];
      run.out_gpu = gpu[0];
      run.dispatch_x = 1;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_root_uav;
      ok = d12p_compute_round(idx, dev, &pass, &recorded, NULL, 0, 0, rb, &run, why, sizeof(why));

      memset(&run, 0, sizeof(run));
      run.test = "compute_root";
      run.shader = "cs_root_cbv";
      run.root = 1;
      run.root_cbv = 1;
      run.root_cbv_gpu = cbv_gpu;
      run.out = uav[1];
      run.out_gpu = gpu[1];
      run.dispatch_x = 1;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_root_cbv;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, NULL, 0, 0, rb, &run, why, sizeof(why)))
         ok = 0;

      memset(&run, 0, sizeof(run));
      run.test = "compute_root";
      run.shader = "cs_root_constants";
      run.root = 1;
      run.root_const = 1;
      run.root_dwords = 4;
      run.out = uav[2];
      run.out_gpu = gpu[2];
      run.dispatch_x = 1;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_root_constants;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, NULL, 0, 0, rb, &run, why, sizeof(why)))
         ok = 0;
   }

   d12p_test("compute_root", ok, ok ? "" : why);
   d12p_compute_pass_destroy(&pass);
   for (unsigned k = 0; k < 3; k++)
      if (uav[k] != NULL)
         uav[k]->lpVtbl->Release(uav[k]);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
}

/* compute_table：一块着色器可见的堆上三张表取数，各派发一次并读回。返回时判定一行。 */
static void
d12p_compute_table(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_COMPUTE_IDVIEW *iv = d12p_compute_idview(ctx);
   static const struct d12p_pso_span spans_one[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   static const struct d12p_pso_span spans_srv_uav[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1u, 0u, 0u },
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL; /* 四个描述符：原始 UAV、结构化 SRV、原始 UAV、写 id+1 的 UAV */
   ID3D12Resource *up = NULL;         /* 预填图案：双字 0 取 5，第 16 字节起是结构化 SRV 的 64 项 */
   ID3D12Resource *rb = NULL;
   ID3D12Resource *uav_raw = NULL;
   ID3D12Resource *srv = NULL;
   ID3D12Resource *uav_struct = NULL;
   ID3D12Resource *uav_typed = NULL;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   char why[256] = "";
   int ok = 1;
   int recorded = 0;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT m_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_COMPUTE_RAW_BYTES, D3D12_RESOURCE_FLAG_NONE, &up);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_RAW_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_raw);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_RAW_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_struct);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_RAW_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav_typed);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_RB_BYTES,
                                 D3D12_RESOURCE_FLAG_NONE, &srv);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_RB_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;
      m_hr = up->lpVtbl->Map(up, 0, &none, &p);
      if (SUCCEEDED(m_hr) && p != NULL) {
         UINT32 *seed = (UINT32 *)p;
         UINT32 *struct_rows = (UINT32 *)((UINT8 *)p + 16);
         seed[0] = D12P_COMPUTE_RAW_SEED;
         for (unsigned i = 0; i < D12P_COMPUTE_STRUCT_ELEMENTS; i++)
            struct_rows[i] = D12P_COMPUTE_STRUCT_BASE + i;
         up->lpVtbl->Unmap(up, 0, NULL);
      } else {
         m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
      }
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-CMP a%u test=compute_table stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx increment=%u heap_gpu=0x%llx\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)m_hr, (unsigned long)heap_hr,
          (unsigned)increment, (unsigned long long)heap_gpu);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(m_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)m_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   }

   if (ok) {
      d12p_compute_uav(dev, uav_raw, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, D12P_COMPUTE_RAW_ELEMENTS, 0u, 0u,
                       d12p_bind_slot(cpu, 0u, increment));
      d12p_compute_srv(dev, srv, DXGI_FORMAT_UNKNOWN, 0u, D12P_COMPUTE_STRUCT_ELEMENTS, D12P_COMPUTE_STRUCT_STRIDE,
                       d12p_bind_slot(cpu, 1u, increment));
      d12p_compute_uav(dev, uav_struct, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, D12P_COMPUTE_RAW_ELEMENTS, 0u, 0u,
                       d12p_bind_slot(cpu, 2u, increment));
      d12p_compute_uav(dev, uav_typed, NULL, iv->format, 0u, D12P_COMPUTE_TYPED_ELEMENTS, iv->stride, 0u,
                       d12p_bind_slot(cpu, 3u, increment));
      const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-CMP a%u test=compute_table stage=views removed=0x%08lx uav=%s\n", idx, (unsigned long)removed,
             iv->name);
      if (removed != S_OK) {
         /* 三个建视图入口没有返回值；建完之后设备被移除就是有视图被拒 */
         ok = 0;
         snprintf(why, sizeof(why), "views removed=0x%08lx", (unsigned long)removed);
      }
   }

   /* 原始 UAV 的表：偏移 0 先预填 5，派发之后读回 6。输出缓冲就是预填缓冲 */
   if (ok == 1) {
      struct D12P_COMPUTE_RUN run;

      memset(&run, 0, sizeof(run));
      run.test = "compute_table";
      run.shader = "cs_table_raw";
      run.spans = spans_one;
      run.nspans = 1;
      run.slots[0] = 0u;
      run.nslots = 1;
      run.out = uav_raw;
      run.prefill = uav_raw;
      run.up = up;
      run.prefill_bytes = 4;
      run.prefill_after = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
      run.dispatch_x = 1;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_table_raw;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, heap, heap_gpu, increment, rb, &run, why, sizeof(why)))
         ok = 0;
   }

   /* 结构化 SRV 与原始 UAV 的表：SRV 从上传堆拷入，转到只读 */
   if (ok == 1) {
      struct D12P_COMPUTE_RUN run;

      memset(&run, 0, sizeof(run));
      run.test = "compute_table";
      run.shader = "cs_table_structured";
      run.spans = spans_srv_uav;
      run.nspans = 2;
      run.slots[0] = 1u;
      run.slots[1] = 2u;
      run.nslots = 2;
      run.out = uav_struct;
      run.prefill = srv;
      run.up = up;
      run.prefill_up_off = 16;
      run.prefill_bytes = D12P_COMPUTE_STRUCT_ELEMENTS * D12P_COMPUTE_STRUCT_STRIDE;
      run.prefill_after = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
      run.dispatch_x = 1;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_table_struct;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, heap, heap_gpu, increment, rb, &run, why, sizeof(why)))
         ok = 0;
   }

   /* 写 id+1 的 UAV 的表：派发 64 组。只到核心级的适配器上类型化那一次派发不做，做结构化的 */
   if (ok == 1) {
      struct D12P_COMPUTE_RUN run;

      if (iv != &d12p_compute_idview_typed)
         d12p_compute_core_skip(idx, "compute_table", "shader=cs_table_typed bind=table");
      memset(&run, 0, sizeof(run));
      run.test = "compute_table";
      run.shader = iv->shader;
      run.spans = spans_one;
      run.nspans = 1;
      run.slots[0] = 3u;
      run.nslots = 1;
      run.out = uav_typed;
      run.dispatch_x = D12P_COMPUTE_TYPED_ELEMENTS;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_bytes = D12P_COMPUTE_TYPED_ELEMENTS * 4u;
      run.read_bytes = D12P_COMPUTE_TYPED_ELEMENTS * 4u;
      run.want = d12p_compute_want_table_typed;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, heap, heap_gpu, increment, rb, &run, why, sizeof(why)))
         ok = 0;
   }

   d12p_test("compute_table", ok == 1, ok == 1 ? "" : why);
   d12p_compute_pass_destroy(&pass);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (uav_typed != NULL)
      uav_typed->lpVtbl->Release(uav_typed);
   if (uav_struct != NULL)
      uav_struct->lpVtbl->Release(uav_struct);
   if (srv != NULL)
      srv->lpVtbl->Release(srv);
   if (uav_raw != NULL)
      uav_raw->lpVtbl->Release(uav_raw);
   if (up != NULL)
      up->lpVtbl->Release(up);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
}

/* compute_counter：cs_counter 派发 32 组，读回结构化 UAV 的计数器。返回时判定一行。 */
static void
d12p_compute_counter(unsigned idx, ID3D12Device *dev)
{
   static const struct d12p_pso_span spans_one[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *buf = NULL; /* 数据 64 项（256 字节）+ 第 4096 字节处的计数器 */
   ID3D12Resource *zero = NULL; /* 4 字节的上传堆缓冲，派发前把计数器清零 */
   ID3D12Resource *rb = NULL;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   char why[256] = "";
   int ok = 1;
   int recorded = 0;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT m_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_COUNTER_BYTES,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &buf);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, 4u, D3D12_RESOURCE_FLAG_NONE, &zero);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, 16u, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;
      m_hr = zero->lpVtbl->Map(zero, 0, &none, &p);
      if (SUCCEEDED(m_hr) && p != NULL) {
         *(UINT32 *)p = 0; /* D3D12 不保证新资源的内容，计数器的初值由这一份零值给出 */
         zero->lpVtbl->Unmap(zero, 0, NULL);
      } else {
         m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
      }
   }
   if (SUCCEEDED(m_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   printf("D12P-CMP a%u test=compute_counter stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx increment=%u heap_gpu=0x%llx\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)m_hr, (unsigned long)heap_hr,
          (unsigned)increment, (unsigned long long)heap_gpu);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(m_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)m_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   }

   if (ok) {
      d12p_compute_uav(dev, buf, buf, DXGI_FORMAT_UNKNOWN, 0u, D12P_COMPUTE_COUNTER_ELEMENTS,
                       D12P_COMPUTE_COUNTER_STRIDE, D12P_COMPUTE_COUNTER_OFF, d12p_bind_slot(cpu, 0u, increment));
      const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
      printf("D12P-CMP a%u test=compute_counter stage=views removed=0x%08lx\n", idx, (unsigned long)removed);
      if (removed != S_OK) {
         ok = 0;
         snprintf(why, sizeof(why), "views removed=0x%08lx", (unsigned long)removed);
      }
   }

   if (ok) {
      struct D12P_COMPUTE_RUN run;

      memset(&run, 0, sizeof(run));
      run.test = "compute_counter";
      run.shader = "cs_counter";
      run.spans = spans_one;
      run.nspans = 1;
      run.slots[0] = 0u;
      run.nslots = 1;
      run.out = buf;
      run.prefill = buf;
      run.up = zero;
      run.prefill_dst_off = D12P_COMPUTE_COUNTER_OFF;
      run.prefill_bytes = 4;
      run.prefill_after = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
      run.dispatch_x = D12P_COMPUTE_COUNTER_GROUPS;
      run.dispatch_y = 1;
      run.dispatch_z = 1;
      run.copy_src_off = D12P_COMPUTE_COUNTER_OFF;
      run.copy_bytes = 4;
      run.read_bytes = 4;
      run.want = d12p_compute_want_counter;
      if (!d12p_compute_round(idx, dev, &pass, &recorded, heap, heap_gpu, increment, rb, &run, why, sizeof(why)))
         ok = 0;
   }

   d12p_test("compute_counter", ok, ok ? "" : why);
   d12p_compute_pass_destroy(&pass);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (zero != NULL)
      zero->lpVtbl->Release(zero);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
}

/*
 * compute_queues：计算队列上五次派发写满 1 MiB 后 Signal 栅栏到 1，复制队列先
 * Wait(fence,1) 再把 1 MiB 拷到回读堆并 Signal 到 2；等到 2 之后读回比对。
 * 返回时判定一行。
 */
static void
d12p_compute_queues(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_COMPUTE_IDVIEW *iv = d12p_compute_idview(ctx);
   static const struct d12p_pso_span spans_one[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   D12P_COMPUTE_PASS a, b; /* a：计算队列上的派发；b：复制队列上的拷贝 */
   ID3D12DescriptorHeap *heap = NULL; /* 五个写 id+1 的 UAV 视图，各一段 65535（最后一段 4）项 */
   ID3D12Resource *uav = NULL;
   ID3D12Resource *rb = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12Fence *fence = NULL;
   HANDLE ev = NULL;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   char why[256] = "";
   const char *stage = "";
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&b, 0, sizeof(b));
   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &a);
   const HRESULT pb_hr = SUCCEEDED(p_hr) ? d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COPY, &b) : E_FAIL;
   HRESULT r_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   if (SUCCEEDED(pb_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_QUEUE_BYTES,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &uav);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_QUEUE_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, D12P_COMPUTE_QUEUE_CHUNKS,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      for (unsigned k = 0; k < D12P_COMPUTE_QUEUE_CHUNKS; k++) {
         const unsigned first = k * (unsigned)D12P_COMPUTE_QUEUE_CHUNK;
         const unsigned count = (k + 1u < D12P_COMPUTE_QUEUE_CHUNKS) ? (unsigned)D12P_COMPUTE_QUEUE_CHUNK
                                                                     : (unsigned)D12P_COMPUTE_QUEUE_TAIL;
         d12p_compute_uav(dev, uav, NULL, iv->format, first, count, iv->stride, 0u,
                          d12p_bind_slot(cpu, k, increment));
      }
      open_hr = d12p_compute_open_table(dev, iv->shader, spans_one, 1u, &rs, &pso, &stage);
   }
   if (SUCCEEDED(open_hr)) {
      const HRESULT f_hr = dev->lpVtbl->CreateFence(dev, 0, D3D12_FENCE_FLAG_NONE, &IID_ID3D12Fence,
                                                     (void **)&fence);
      if (SUCCEEDED(f_hr) && fence != NULL)
         ev = CreateEventW(NULL, FALSE, FALSE, NULL);
      else
         open_hr = FAILED(f_hr) ? f_hr : E_FAIL;
      if (ev == NULL)
         open_hr = E_FAIL;
   }
   printf("D12P-CMP a%u test=compute_queues stage=setup pass_hr=0x%08lx pass_copy_hr=0x%08lx "
          "buf_hr=0x%08lx heap_hr=0x%08lx rs_hr=0x%08lx increment=%u heap_gpu=0x%llx uav=%s shader=%s\n",
          idx, (unsigned long)p_hr, (unsigned long)pb_hr, (unsigned long)r_hr, (unsigned long)heap_hr,
          (unsigned long)open_hr, (unsigned)increment, (unsigned long long)heap_gpu, iv->name, iv->shader);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(pb_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_copy_hr=0x%08lx", (unsigned long)pb_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   } else if (FAILED(open_hr) || rs == NULL || pso == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
   }

   HRESULT close_a = E_FAIL, close_b = E_FAIL;
   HRESULT sig_a = E_FAIL, sig_b = E_FAIL, wait_b = E_FAIL, set_hr = E_FAIL;
   DWORD wait = WAIT_FAILED;
   HRESULT read_hr = E_FAIL;
   UINT32 got = 0xffffffffu;
   UINT64 diff = D12P_COMPUTE_QUEUE_BYTES / 4u;

   if (ok) {
      ID3D12GraphicsCommandList *cl = a.list;

      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      for (unsigned k = 0; k < D12P_COMPUTE_QUEUE_CHUNKS; k++) {
         const unsigned x = (k + 1u < D12P_COMPUTE_QUEUE_CHUNKS) ? (unsigned)D12P_COMPUTE_QUEUE_CHUNK
                                                                 : (unsigned)D12P_COMPUTE_QUEUE_TAIL;
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(heap_gpu, k, increment));
         cl->lpVtbl->Dispatch(cl, x, 1, 1);
      }
      /* 复制队列访问的缓冲必须处于 COMMON 状态；UNORDERED_ACCESS→COPY_SOURCE 的转换
       * 只能录在计算队列的列表里，录在 COPY 类列表上会被运行时报参数无效 */
      d12p_compute_transition(cl, uav, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      close_a = cl->lpVtbl->Close(cl);

      /* 复制队列：先 Wait 栅栏到 1，再录整段拷贝 */
      ID3D12GraphicsCommandList *clb = b.list;
      clb->lpVtbl->CopyBufferRegion(clb, rb, 0, uav, 0, D12P_COMPUTE_QUEUE_BYTES);
      close_b = clb->lpVtbl->Close(clb);
   }
   if (ok && SUCCEEDED(close_a) && SUCCEEDED(close_b)) {
      ID3D12CommandList *lists[1];
      lists[0] = (ID3D12CommandList *)a.list;
      a.queue->lpVtbl->ExecuteCommandLists(a.queue, 1, lists);
      sig_a = a.queue->lpVtbl->Signal(a.queue, fence, 1);
      wait_b = b.queue->lpVtbl->Wait(b.queue, fence, 1);
      lists[0] = (ID3D12CommandList *)b.list;
      b.queue->lpVtbl->ExecuteCommandLists(b.queue, 1, lists);
      sig_b = b.queue->lpVtbl->Signal(b.queue, fence, 2);
      set_hr = fence->lpVtbl->SetEventOnCompletion(fence, 2, ev);
      if (SUCCEEDED(set_hr))
         wait = WaitForSingleObject(ev, D12P_CMD_WAIT_MS);
      read_hr = (wait == WAIT_OBJECT_0)
                   ? d12p_compute_read(rb, 0, D12P_COMPUTE_QUEUE_BYTES, d12p_compute_want_queue, &got, &diff)
                   : E_FAIL;
   }
   printf("D12P-CMP a%u test=compute_queues stage=run close_hr=0x%08lx,0x%08lx signal_hr=0x%08lx,0x%08lx "
          "wait_fence_hr=0x%08lx set_hr=0x%08lx wait=%lu read_hr=0x%08lx got=0x%08lx diff=%llu bytes=%u\n",
          idx, (unsigned long)close_a, (unsigned long)close_b, (unsigned long)sig_a, (unsigned long)sig_b,
          (unsigned long)wait_b, (unsigned long)set_hr, (unsigned long)wait, (unsigned long)read_hr,
          (unsigned long)got, (unsigned long long)diff, (unsigned)D12P_COMPUTE_QUEUE_BYTES);

   if (ok && FAILED(close_a)) {
      ok = 0;
      snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_a);
   } else if (ok && FAILED(close_b)) {
      ok = 0;
      snprintf(why, sizeof(why), "close_copy_hr=0x%08lx", (unsigned long)close_b);
   } else if (ok && FAILED(sig_a)) {
      ok = 0;
      snprintf(why, sizeof(why), "signal_hr=0x%08lx", (unsigned long)sig_a);
   } else if (ok && FAILED(wait_b)) {
      ok = 0;
      snprintf(why, sizeof(why), "wait_fence_hr=0x%08lx", (unsigned long)wait_b);
   } else if (ok && FAILED(sig_b)) {
      ok = 0;
      snprintf(why, sizeof(why), "signal_copy_hr=0x%08lx", (unsigned long)sig_b);
   } else if (ok && FAILED(set_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "set_event_hr=0x%08lx", (unsigned long)set_hr);
   } else if (ok && wait != WAIT_OBJECT_0) {
      ok = 0;
      snprintf(why, sizeof(why), "wait=%lu timeout=%u ms", (unsigned long)wait, (unsigned)D12P_CMD_WAIT_MS);
   } else if (ok && (FAILED(read_hr) || diff != 0)) {
      ok = 0;
      snprintf(why, sizeof(why), "read_hr=0x%08lx diff=%llu", (unsigned long)read_hr,
               (unsigned long long)diff);
   }

   d12p_test("compute_queues", ok, ok ? "" : why);
   if (ev != NULL)
      CloseHandle(ev);
   if (fence != NULL)
      fence->lpVtbl->Release(fence);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   d12p_compute_pass_destroy(&b);
   d12p_compute_pass_destroy(&a);
}

/*
 * compute_clear：四种缓冲 UAV 的清除，每种做两阶段（整视图一次、元素 [8, 24) 的矩形一次），
 * 每阶段执行后拷到回读堆逐双字核对。阶段 2 只清矩形内的 16 个元素，其余保持阶段 1 清进去的值。
 *   - raw：R32_TYPELESS 加 RAW 标志，ClearUnorderedAccessViewUint，四个字节都填第一个值；
 *   - r32_uint：类型化的 R32_UINT，ClearUnorderedAccessViewUint，一个元素一个值；
 *   - rgba16_uint：类型化的 R16G16B16A16_UINT，ClearUnorderedAccessViewUint，四个 16 位值
 *     按 R、G、B、A 打包进一个 8 字节元素（本驱动的内部计算着色器路径）；
 *   - r32_float：类型化的 R32_FLOAT，ClearUnorderedAccessViewFloat，取 1.5 与 -2.25
 *     （两个都精确可表示，读回按位比对）。
 * 返回时判定一行。
 */

/* 一个元素的字。整视图与矩形各一份，浮点的四个值单独放（四个值里只有第一个写进元素）。 */
typedef struct D12P_COMPUTE_CLEAR_CASE {
   const char *name;
   unsigned slot;          /* 描述符堆里的槽位 */
   unsigned elem_words;    /* 一个元素拆出的双字个数（4 字节格式 1 个，R16G16B16A16 2 个） */
   int fp;                 /* 1：ClearUnorderedAccessViewFloat */
   const UINT32 *values;   /* Uint 的四个值 */
   const FLOAT *fvalues;   /* Float 的四个值 */
   const UINT32 *elements; /* 整视图清除后一个元素的字 */
   const UINT32 *rect_values;
   const FLOAT *rect_fvalues;
   const UINT32 *rect_elements;
} D12P_COMPUTE_CLEAR_CASE;

static const UINT32 d12p_compute_clear_raw_values[4] = { 0xdeadbeefu, 0u, 0u, 0u };
static const UINT32 d12p_compute_clear_raw_words[1] = { 0xdeadbeefu };
static const UINT32 d12p_compute_clear_raw_rect_values[4] = { 0x0badf00du, 0u, 0u, 0u };
static const UINT32 d12p_compute_clear_raw_rect_words[1] = { 0x0badf00du };

static const UINT32 d12p_compute_clear_uint_values[4] = { 0xcafebabeu, 0u, 0u, 0u };
static const UINT32 d12p_compute_clear_uint_words[1] = { 0xcafebabeu };
static const UINT32 d12p_compute_clear_uint_rect_values[4] = { 0xfeedfaceu, 0u, 0u, 0u };
static const UINT32 d12p_compute_clear_uint_rect_words[1] = { 0xfeedfaceu };

static const UINT32 d12p_compute_clear_rgba16_values[4] = { 0x1111u, 0x2222u, 0x3333u, 0x4444u };
static const UINT32 d12p_compute_clear_rgba16_words[2] = { 0x22221111u, 0x44443333u };
static const UINT32 d12p_compute_clear_rgba16_rect_values[4] = { 0xaaa1u, 0xbbb2u, 0xccc3u, 0xddd4u };
static const UINT32 d12p_compute_clear_rgba16_rect_words[2] = { 0xbbb2aaa1u, 0xddd4ccc3u };

static const FLOAT d12p_compute_clear_float_values[4] = { 1.5f, 0.0f, 0.0f, 0.0f };
static const UINT32 d12p_compute_clear_float_words[1] = { 0x3fc00000u }; /* 1.5f */
static const FLOAT d12p_compute_clear_float_rect_values[4] = { -2.25f, 0.0f, 0.0f, 0.0f };
static const UINT32 d12p_compute_clear_float_rect_words[1] = { 0xc0100000u }; /* -2.25f */

static const D12P_COMPUTE_CLEAR_CASE d12p_compute_clear_cases[4] = {
   { "raw", 0u, 1u, 0, d12p_compute_clear_raw_values, NULL, d12p_compute_clear_raw_words,
     d12p_compute_clear_raw_rect_values, NULL, d12p_compute_clear_raw_rect_words },
   { "r32_uint", 1u, 1u, 0, d12p_compute_clear_uint_values, NULL, d12p_compute_clear_uint_words,
     d12p_compute_clear_uint_rect_values, NULL, d12p_compute_clear_uint_rect_words },
   { "rgba16_uint", 2u, 2u, 0, d12p_compute_clear_rgba16_values, NULL, d12p_compute_clear_rgba16_words,
     d12p_compute_clear_rgba16_rect_values, NULL, d12p_compute_clear_rgba16_rect_words },
   { "r32_float", 3u, 1u, 1, NULL, d12p_compute_clear_float_values, d12p_compute_clear_float_words, NULL,
     d12p_compute_clear_float_rect_values, d12p_compute_clear_float_rect_words },
};

/* 读回一整段并核对：rect_count 为 0 时每个元素都应等于 pattern；否则 [rect_first,
 * rect_first + rect_count) 内等于 pattern，其余等于 keep。got 写第一个双字，diff 写
 * 不一致的双字个数（整段按元素字数相乘）。返回映射调用的结果。 */
static HRESULT
d12p_compute_clear_read(ID3D12Resource *rb, unsigned elements, unsigned elem_words, const UINT32 *pattern,
                        const UINT32 *keep, unsigned rect_first, unsigned rect_count, UINT32 *got,
                        UINT64 *diff)
{
   D3D12_RANGE all;
   D3D12_RANGE none = { 0, 0 }; /* 只读：没有写回 */
   void *p = NULL;

   all.Begin = 0;
   all.End = (SIZE_T)elements * (SIZE_T)elem_words * sizeof(UINT32);
   *got = 0xffffffffu;
   *diff = (UINT64)elements * elem_words;
   const HRESULT hr = rb->lpVtbl->Map(rb, 0, &all, &p);
   if (FAILED(hr) || p == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   *got = ((const UINT32 *)p)[0];
   *diff = 0;
   for (unsigned e = 0; e < elements; e++) {
      const int in_rect = rect_count != 0 && e >= rect_first && e < rect_first + rect_count;
      const UINT32 *want = (rect_count == 0 || in_rect) ? pattern : keep;

      for (unsigned w = 0; w < elem_words; w++)
         if (((const UINT32 *)p)[(SIZE_T)e * elem_words + w] != want[w])
            (*diff)++;
   }
   rb->lpVtbl->Unmap(rb, 0, &none);
   return S_OK;
}

/* 一次清除：转换到 UNORDERED_ACCESS、清除（rect 为 0 时清整个视图）、转到 COPY_SOURCE、
 * 拷到回读堆、关闭执行等待、读回核对，读完把缓冲的状态记成 COPY_SOURCE（下一阶段从这里转）。
 * 失败原因写进 why。 */
static int
d12p_compute_clear_round(unsigned idx, ID3D12Device *dev, D12P_COMPUTE_PASS *pass, int *recorded,
                         SIZE_T cpu, UINT64 heap_gpu, UINT increment,
                         ID3D12Resource *rb, ID3D12Resource *res, const D12P_COMPUTE_CLEAR_CASE *c,
                         int rect, const UINT32 *keep, D3D12_RESOURCE_STATES *state, char *why,
                         size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   const HRESULT reset_hr = *recorded ? cl->lpVtbl->Reset(cl, pass->alloc, NULL) : S_OK;
   const UINT64 bytes = (UINT64)D12P_COMPUTE_CLEAR_ELEMENTS * c->elem_words * 4u;
   D3D12_RECT r;
   D12P_CMD_RUN exec;
   UINT32 got = 0xffffffffu;
   UINT64 diff = (UINT64)D12P_COMPUTE_CLEAR_ELEMENTS * c->elem_words;
   HRESULT close_hr, read_hr;

   *recorded = 1;
   if (FAILED(reset_hr)) {
      if (why[0] == '\0')
         snprintf(why, whysz, "%s reset_hr=0x%08lx", c->name, (unsigned long)reset_hr);
      return 0;
   }

   memset(&r, 0, sizeof(r));
   r.left = (LONG)D12P_COMPUTE_CLEAR_RECT_FIRST;
   r.top = 0;
   r.right = (LONG)(D12P_COMPUTE_CLEAR_RECT_FIRST + D12P_COMPUTE_CLEAR_RECT_COUNT);
   r.bottom = 1;

   d12p_compute_transition(cl, res, *state, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   if (c->fp)
      cl->lpVtbl->ClearUnorderedAccessViewFloat(cl, d12p_compute_gpu_slot(heap_gpu, c->slot, increment),
                                                d12p_bind_slot(cpu, c->slot, increment), res,
                                                rect ? c->rect_fvalues : c->fvalues, rect ? 1u : 0u,
                                                rect ? &r : NULL);
   else
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl, d12p_compute_gpu_slot(heap_gpu, c->slot, increment),
                                               d12p_bind_slot(cpu, c->slot, increment), res,
                                               rect ? c->rect_values : c->values, rect ? 1u : 0u,
                                               rect ? &r : NULL);
   d12p_compute_transition(cl, res, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0, res, 0, bytes);

   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, pass->queue, cl, &exec);
   read_hr = SUCCEEDED(close_hr)
                ? d12p_compute_clear_read(rb, D12P_COMPUTE_CLEAR_ELEMENTS, c->elem_words,
                                          rect ? c->rect_elements : c->elements, keep,
                                          rect ? D12P_COMPUTE_CLEAR_RECT_FIRST : 0u,
                                          rect ? D12P_COMPUTE_CLEAR_RECT_COUNT : 0u, &got, &diff)
                : E_FAIL;
   printf("D12P-CMP a%u test=compute_clear fmt=%s clear=%s rect=%u,%u close_hr=0x%08lx fence_hr=0x%08lx "
          "wait=%lu read_hr=0x%08lx got=0x%08lx diff=%llu\n",
          idx, c->name, c->fp ? "float" : "uint", rect ? D12P_COMPUTE_CLEAR_RECT_FIRST : 0u,
          rect ? (unsigned)(D12P_COMPUTE_CLEAR_RECT_FIRST + D12P_COMPUTE_CLEAR_RECT_COUNT) : 0u,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
          (unsigned long)read_hr, (unsigned long)got, (unsigned long long)diff);

   *state = D3D12_RESOURCE_STATE_COPY_SOURCE;
   return d12p_cmd_round_tail(why, whysz, c->name, close_hr, &exec, read_hr, diff);
}

/* compute_clear：一块四个描述符的着色器可见堆，四个缓冲各 64 个元素，各有整视图与矩形
 * 两阶段清除。只到核心级的适配器上三种类型化格式不建视图、不清除，各写一行 SKIP，判定
 * 只看原始视图的两阶段。返回时判定一行。 */
static void
d12p_compute_clear(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const unsigned ncases = d12p_caps_core_only(&ctx->caps) ? 1u : 4u; /* 原始视图排在第一个 */
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12Resource *raw = NULL;    /* 原始视图：256 字节 */
   ID3D12Resource *r32 = NULL;    /* R32_UINT：256 字节 */
   ID3D12Resource *rgba16 = NULL; /* R16G16B16A16_UINT：512 字节 */
   ID3D12Resource *fp = NULL;     /* R32_FLOAT：256 字节 */
   ID3D12Resource *rb = NULL;
   ID3D12Resource *res[4];
   D3D12_RESOURCE_STATES state[4];
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   HRESULT removed = S_OK;
   char why[256] = "";
   int ok = 1;
   int recorded = 0;

   for (unsigned i = 0; i < 4; i++)
      state[i] = D3D12_RESOURCE_STATE_COMMON;
   res[0] = NULL;
   res[1] = NULL;
   res[2] = NULL;
   res[3] = NULL;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_CLEAR_ELEMENTS * 4u,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &raw);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_CLEAR_ELEMENTS * 4u,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &r32);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_CLEAR_ELEMENTS * 8u,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &rgba16);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_CLEAR_ELEMENTS * 4u,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &fp);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_CLEAR_RB_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 4u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      res[0] = raw;
      res[1] = r32;
      res[2] = rgba16;
      res[3] = fp;
      d12p_compute_uav(dev, raw, NULL, DXGI_FORMAT_R32_TYPELESS, 0u, D12P_COMPUTE_CLEAR_ELEMENTS, 0u, 0u,
                       d12p_bind_slot(cpu, 0u, increment));
      if (ncases == 4u) {
         d12p_compute_uav(dev, r32, NULL, DXGI_FORMAT_R32_UINT, 0u, D12P_COMPUTE_CLEAR_ELEMENTS, 0u, 0u,
                          d12p_bind_slot(cpu, 1u, increment));
         d12p_compute_uav(dev, rgba16, NULL, DXGI_FORMAT_R16G16B16A16_UINT, 0u, D12P_COMPUTE_CLEAR_ELEMENTS, 0u,
                          0u, d12p_bind_slot(cpu, 2u, increment));
         d12p_compute_uav(dev, fp, NULL, DXGI_FORMAT_R32_FLOAT, 0u, D12P_COMPUTE_CLEAR_ELEMENTS, 0u, 0u,
                          d12p_bind_slot(cpu, 3u, increment));
      }
      removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   }
   printf("D12P-CMP a%u test=compute_clear stage=setup pass_hr=0x%08lx buf_hr=0x%08lx heap_hr=0x%08lx "
          "increment=%u heap_gpu=0x%llx removed=0x%08lx\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)heap_hr, (unsigned)increment,
          (unsigned long long)heap_gpu, (unsigned long)removed);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   } else if (removed != S_OK) {
      /* 建视图的入口没有返回值；建完之后设备被移除就是有视图被拒 */
      ok = 0;
      snprintf(why, sizeof(why), "views removed=0x%08lx", (unsigned long)removed);
   }

   for (unsigned f = ncases; f < 4; f++) {
      char what[64];

      snprintf(what, sizeof(what), "fmt=%s clear=%s", d12p_compute_clear_cases[f].name,
               d12p_compute_clear_cases[f].fp ? "float" : "uint");
      d12p_compute_core_skip(idx, "compute_clear", what);
   }
   if (ok) {
      for (unsigned f = 0; f < ncases && ok; f++) {
         for (unsigned rd = 0; rd < 2 && ok; rd++) {
            if (!d12p_compute_clear_round(idx, dev, &pass, &recorded, cpu, heap_gpu, increment, rb, res[f],
                                          &d12p_compute_clear_cases[f], (int)rd,
                                          rd ? d12p_compute_clear_cases[f].elements : NULL, &state[f], why,
                                          sizeof(why)))
               ok = 0;
         }
      }
   }

   d12p_test("compute_clear", ok, ok ? "" : why);
   d12p_compute_pass_destroy(&pass);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (raw != NULL)
      raw->lpVtbl->Release(raw);
   if (r32 != NULL)
      r32->lpVtbl->Release(r32);
   if (rgba16 != NULL)
      rgba16->lpVtbl->Release(rgba16);
   if (fp != NULL)
      fp->lpVtbl->Release(fp);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
}

/*
 * compute_indirect：只含派发参数的命令签名（一个 D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH，
 * 步长 12 字节），参数缓冲里四条命令的 x 维依次是 16、32、48、64，MaxCommandCount 为 4。
 * 阶段 1 不给计数缓冲，四条都执行，cs_table_typed 写满 64 个元素；阶段 2 计数缓冲给 2，
 * 只执行前两条，后 32 个元素保持初值。两阶段都先把 64 个元素从上传堆预填为 0xa5a5a5a5。
 * 返回时判定一行。
 */
static int
d12p_compute_indirect_round(unsigned idx, ID3D12Device *dev, D12P_COMPUTE_PASS *pass, int *recorded,
                            ID3D12DescriptorHeap *heap, UINT64 heap_gpu, UINT increment,
                            ID3D12RootSignature *rs, ID3D12PipelineState *pso,
                            ID3D12CommandSignature *sig, ID3D12Resource *buf, ID3D12Resource *args,
                            ID3D12Resource *count, ID3D12Resource *seed, ID3D12Resource *rb,
                            int counted, D3D12_RESOURCE_STATES *state, char *why, size_t whysz)
{
   ID3D12GraphicsCommandList *cl = pass->list;
   const HRESULT reset_hr = *recorded ? cl->lpVtbl->Reset(cl, pass->alloc, NULL) : S_OK;
   D12P_CMD_RUN exec;
   UINT32 got = 0xffffffffu;
   UINT64 diff = D12P_COMPUTE_INDIRECT_ELEMENTS;
   HRESULT close_hr, read_hr;

   *recorded = 1;
   if (FAILED(reset_hr)) {
      if (why[0] == '\0')
         snprintf(why, whysz, "reset_hr=0x%08lx", (unsigned long)reset_hr);
      return 0;
   }

   /* 预填：缓冲在 COMMON 时拷贝由运行时的隐式提升给出 COPY_DEST；阶段 2 的起点是
    * 阶段 1 的 COPY_SOURCE，先显式转回 COPY_DEST */
   if (*state == D3D12_RESOURCE_STATE_COPY_SOURCE)
      d12p_compute_transition(cl, buf, *state, D3D12_RESOURCE_STATE_COPY_DEST);
   cl->lpVtbl->CopyBufferRegion(cl, buf, 0, seed, 0, D12P_COMPUTE_INDIRECT_BYTES);
   d12p_compute_transition(cl, buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

   cl->lpVtbl->SetComputeRootSignature(cl, rs);
   cl->lpVtbl->SetPipelineState(cl, pso);
   cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
   cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(heap_gpu, 0u, increment));
   cl->lpVtbl->ExecuteIndirect(cl, sig, D12P_COMPUTE_INDIRECT_COMMANDS, args, 0, counted ? count : NULL, 0);

   d12p_compute_transition(cl, buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
   cl->lpVtbl->CopyBufferRegion(cl, rb, 0, buf, 0, D12P_COMPUTE_INDIRECT_BYTES);
   close_hr = cl->lpVtbl->Close(cl);
   d12p_cmd_execute_wait(dev, pass->queue, cl, &exec);
   read_hr = SUCCEEDED(close_hr)
                ? d12p_compute_read(rb, 0, D12P_COMPUTE_INDIRECT_BYTES,
                                    counted ? d12p_compute_want_indirect_counted : d12p_compute_want_table_typed,
                                    &got, &diff)
                : E_FAIL;
   printf("D12P-CMP a%u test=compute_indirect stage=run count=%s commands=%u stride=%u close_hr=0x%08lx "
          "fence_hr=0x%08lx wait=%lu read_hr=0x%08lx got=0x%08lx diff=%llu\n",
          idx, counted ? "2" : "none", (unsigned)D12P_COMPUTE_INDIRECT_COMMANDS, (unsigned)D12P_COMPUTE_INDIRECT_STRIDE,
          (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait, (unsigned long)read_hr,
          (unsigned long)got, (unsigned long long)diff);

   *state = D3D12_RESOURCE_STATE_COPY_SOURCE;
   return d12p_cmd_round_tail(why, whysz, counted ? "counted" : "full", close_hr, &exec, read_hr, diff);
}

/* compute_indirect：一块描述符的着色器可见堆、命令签名、参数缓冲与计数缓冲，两阶段间接派发。
 * 返回时判定一行。 */
static void
d12p_compute_indirect(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_COMPUTE_IDVIEW *iv = d12p_compute_idview(ctx);
   static const struct d12p_pso_span spans_one[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   static const unsigned args_x[D12P_COMPUTE_INDIRECT_COMMANDS] = { 16u, 32u, 48u, 64u };
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL;
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12CommandSignature *sig = NULL;
   ID3D12Resource *buf = NULL;
   ID3D12Resource *args = NULL;  /* 4 × 12 字节的派发参数 */
   ID3D12Resource *count = NULL; /* 4 字节的计数 */
   ID3D12Resource *seed = NULL;  /* 256 字节的初值 */
   ID3D12Resource *rb = NULL;
   D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   const char *stage = "";
   char why[256] = "";
   int ok = 1;
   int recorded = 0;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT m_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   HRESULT sig_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_INDIRECT_BYTES,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &buf);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD,
                                       D12P_COMPUTE_INDIRECT_COMMANDS * D12P_COMPUTE_INDIRECT_STRIDE, D3D12_RESOURCE_FLAG_NONE, &args);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, 4u, D3D12_RESOURCE_FLAG_NONE, &count);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_UPLOAD, D12P_COMPUTE_INDIRECT_BYTES, D3D12_RESOURCE_FLAG_NONE, &seed);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_INDIRECT_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb);
   }
   if (SUCCEEDED(r_hr)) {
      D3D12_COMMAND_SIGNATURE_DESC sd;
      D3D12_INDIRECT_ARGUMENT_DESC ad;

      memset(&ad, 0, sizeof(ad));
      ad.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
      memset(&sd, 0, sizeof(sd));
      sd.ByteStride = D12P_COMPUTE_INDIRECT_STRIDE;
      sd.NumArgumentDescs = 1;
      sd.pArgumentDescs = &ad;
      sd.NodeMask = 0;
      sig_hr = dev->lpVtbl->CreateCommandSignature(dev, &sd, NULL, &IID_ID3D12CommandSignature, (void **)&sig);
      if (FAILED(sig_hr) || sig == NULL)
         sig_hr = FAILED(sig_hr) ? sig_hr : E_FAIL;
   }
   if (sig != NULL) {
      D3D12_RANGE none = { 0, 0 }; /* 只写：CPU 不会读回 */
      void *p = NULL;

      /* 参数：每条命令的 x、y、z 各一个双字；计数写 2；初值 64 个元素都写 0xa5a5a5a5 */
      m_hr = args->lpVtbl->Map(args, 0, &none, &p);
      if (SUCCEEDED(m_hr) && p != NULL) {
         UINT32 *a = (UINT32 *)p;
         for (unsigned k = 0; k < D12P_COMPUTE_INDIRECT_COMMANDS; k++) {
            a[k * 3u + 0u] = args_x[k];
            a[k * 3u + 1u] = 1u;
            a[k * 3u + 2u] = 1u;
         }
         args->lpVtbl->Unmap(args, 0, NULL);
      } else {
         m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
      }
      if (SUCCEEDED(m_hr)) {
         m_hr = count->lpVtbl->Map(count, 0, &none, &p);
         if (SUCCEEDED(m_hr) && p != NULL) {
            *(UINT32 *)p = 2u;
            count->lpVtbl->Unmap(count, 0, NULL);
         } else {
            m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
         }
      }
      if (SUCCEEDED(m_hr)) {
         m_hr = seed->lpVtbl->Map(seed, 0, &none, &p);
         if (SUCCEEDED(m_hr) && p != NULL) {
            for (unsigned j = 0; j < D12P_COMPUTE_INDIRECT_ELEMENTS; j++)
               ((UINT32 *)p)[j] = D12P_COMPUTE_INDIRECT_SEED;
            seed->lpVtbl->Unmap(seed, 0, NULL);
         } else {
            m_hr = FAILED(m_hr) ? m_hr : E_FAIL;
         }
      }
   }
   if (sig != NULL && SUCCEEDED(m_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1u,
                                 D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   if (heap != NULL && SUCCEEDED(heap_hr)) {
      d12p_compute_uav(dev, buf, NULL, iv->format, 0u, D12P_COMPUTE_INDIRECT_ELEMENTS, iv->stride, 0u,
                       d12p_bind_slot(cpu, 0u, increment));
      open_hr = d12p_compute_open_table(dev, iv->shader, spans_one, 1u, &rs, &pso, &stage);
   }
   printf("D12P-CMP a%u test=compute_indirect stage=setup pass_hr=0x%08lx buf_hr=0x%08lx map_hr=0x%08lx "
          "heap_hr=0x%08lx sig_hr=0x%08lx stride=%u rs_hr=0x%08lx stage=%s increment=%u heap_gpu=0x%llx "
          "uav=%s shader=%s\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)m_hr, (unsigned long)heap_hr,
          (unsigned long)sig_hr, (unsigned)D12P_COMPUTE_INDIRECT_STRIDE, (unsigned long)open_hr, stage,
          (unsigned)increment, (unsigned long long)heap_gpu, iv->name, iv->shader);

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(sig_hr) || sig == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "sig_hr=0x%08lx stride=%u", (unsigned long)sig_hr,
               (unsigned)D12P_COMPUTE_INDIRECT_STRIDE);
   } else if (FAILED(m_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "map_hr=0x%08lx", (unsigned long)m_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   } else if (FAILED(open_hr) || rs == NULL || pso == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
   }

   if (ok) {
      for (unsigned rd = 0; rd < 2 && ok; rd++) {
         if (!d12p_compute_indirect_round(idx, dev, &pass, &recorded, heap, heap_gpu, increment, rs, pso, sig, buf,
                                          args, count, seed, rb, (int)rd, &state, why, sizeof(why)))
            ok = 0;
      }
   }

   d12p_test("compute_indirect", ok, ok ? "" : why);
   d12p_compute_pass_destroy(&pass);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (sig != NULL)
      sig->lpVtbl->Release(sig);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (args != NULL)
      args->lpVtbl->Release(args);
   if (count != NULL)
      count->lpVtbl->Release(count);
   if (seed != NULL)
      seed->lpVtbl->Release(seed);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
}

/*
 * compute_e2e：一张列表上依次录：绑根签名与计算管线状态、把两个 UAV 转到 UNORDERED_ACCESS、
 * 时间戳 0、五次派发写满 1 MiB（cs_table_typed，每维上限 65535）、时间戳 1、1 MiB 那块
 * UAV 的资源屏障（UAV 类型）、清掉另一个 256 字节的 UAV（ClearUnorderedAccessViewUint）、
 * 两块 UAV 转到 COPY_SOURCE、各拷到回读堆、把两个时间戳解析到回读堆；执行后读回三块
 * 回读缓冲核对，时间戳按队列的频率折算时长（不超过 1 s）。返回时判定一行。
 */
static void
d12p_compute_e2e(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const D12P_COMPUTE_IDVIEW *iv = d12p_compute_idview(ctx);
   /* 清除的那块 UAV：只到核心级的适配器上用原始视图（清除值按 4 字节重复，结果相同） */
   const int clear_raw = d12p_caps_core_only(&ctx->caps);
   static const struct d12p_pso_span spans_one[] = {
      { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1u, 0u, 0u },
   };
   static const UINT32 clear_values[4] = { D12P_COMPUTE_E2E_CLEAR_VALUE, 0u, 0u, 0u };
   D12P_COMPUTE_PASS pass;
   ID3D12DescriptorHeap *heap = NULL; /* 六个描述符：1 MiB 的五段，加另一块 UAV */
   ID3D12RootSignature *rs = NULL;
   ID3D12PipelineState *pso = NULL;
   ID3D12QueryHeap *qh = NULL;
   ID3D12Resource *a = NULL;   /* 1 MiB 的 UAV */
   ID3D12Resource *b = NULL;   /* 清掉的 256 字节 UAV */
   ID3D12Resource *rb_a = NULL; /* 1 MiB 的回读堆 */
   ID3D12Resource *rb_b = NULL;
   ID3D12Resource *rb_ts = NULL;
   SIZE_T cpu = 0;
   UINT64 heap_gpu = 0;
   UINT increment = 0;
   const char *stage = "";
   char why[256] = "";
   int ok = 1;
   UINT32 got_a = 0xffffffffu;
   UINT32 got_b = 0xffffffffu;
   UINT64 diff_a = D12P_COMPUTE_E2E_BYTES / 4u;
   UINT64 diff_b = D12P_COMPUTE_E2E_CLEAR_ELEMENTS;
   UINT64 t0 = 0, t1 = 0, freq = 0, delta_us = 0;

   const HRESULT p_hr = d12p_compute_pass_create(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE, &pass);
   HRESULT r_hr = E_FAIL;
   HRESULT heap_hr = E_FAIL;
   HRESULT qh_hr = E_FAIL;
   HRESULT open_hr = E_FAIL;
   if (SUCCEEDED(p_hr)) {
      r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_E2E_BYTES,
                              D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &a);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_DEFAULT, D12P_COMPUTE_E2E_CLEAR_BYTES,
                                 D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS, &b);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_E2E_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb_a);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_E2E_CLEAR_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb_b);
      if (SUCCEEDED(r_hr))
         r_hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_COMPUTE_E2E_TS_BYTES, D3D12_RESOURCE_FLAG_NONE, &rb_ts);
   }
   if (SUCCEEDED(r_hr)) {
      D3D12_QUERY_HEAP_DESC qd;

      memset(&qd, 0, sizeof(qd));
      qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
      qd.Count = 2;
      qd.NodeMask = 0;
      qh_hr = dev->lpVtbl->CreateQueryHeap(dev, &qd, &IID_ID3D12QueryHeap, (void **)&qh);
      if (FAILED(qh_hr) || qh == NULL)
         qh_hr = FAILED(qh_hr) ? qh_hr : E_FAIL;
   }
   if (SUCCEEDED(r_hr) && SUCCEEDED(qh_hr)) {
      heap_hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
                                 D12P_COMPUTE_E2E_CHUNKS + 1u, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, &heap);
      if (SUCCEEDED(heap_hr) && heap != NULL) {
         d12p_bind_starts(heap, &cpu, &heap_gpu);
         increment = dev->lpVtbl->GetDescriptorHandleIncrementSize(dev,
                                                                     D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
         if (increment == 0)
            heap_hr = E_FAIL;
      }
   }
   if (SUCCEEDED(heap_hr) && heap != NULL) {
      for (unsigned k = 0; k < D12P_COMPUTE_E2E_CHUNKS; k++) {
         const unsigned count = (k + 1u < D12P_COMPUTE_E2E_CHUNKS) ? (unsigned)D12P_COMPUTE_E2E_CHUNK
                                                                   : (unsigned)D12P_COMPUTE_E2E_TAIL;
         d12p_compute_uav(dev, a, NULL, iv->format, k * (unsigned)D12P_COMPUTE_E2E_CHUNK, count, iv->stride, 0u,
                          d12p_bind_slot(cpu, k, increment));
      }
      d12p_compute_uav(dev, b, NULL, clear_raw ? DXGI_FORMAT_R32_TYPELESS : DXGI_FORMAT_R32_UINT, 0u,
                       D12P_COMPUTE_E2E_CLEAR_ELEMENTS, 0u, 0u,
                       d12p_bind_slot(cpu, D12P_COMPUTE_E2E_CHUNKS, increment));
      open_hr = d12p_compute_open_table(dev, iv->shader, spans_one, 1u, &rs, &pso, &stage);
   }
   printf("D12P-CMP a%u test=compute_e2e stage=setup pass_hr=0x%08lx buf_hr=0x%08lx qheap_hr=0x%08lx "
          "heap_hr=0x%08lx rs_hr=0x%08lx stage=%s increment=%u heap_gpu=0x%llx uav=%s shader=%s clear_uav=%s\n",
          idx, (unsigned long)p_hr, (unsigned long)r_hr, (unsigned long)qh_hr, (unsigned long)heap_hr,
          (unsigned long)open_hr, stage, (unsigned)increment, (unsigned long long)heap_gpu, iv->name, iv->shader,
          clear_raw ? "raw" : "typed");

   if (FAILED(p_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "pass_hr=0x%08lx", (unsigned long)p_hr);
   } else if (FAILED(r_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "buf_hr=0x%08lx", (unsigned long)r_hr);
   } else if (FAILED(qh_hr) || qh == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "qheap_hr=0x%08lx", (unsigned long)qh_hr);
   } else if (FAILED(heap_hr) || heap == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "heap_hr=0x%08lx increment=%u", (unsigned long)heap_hr, (unsigned)increment);
   } else if (FAILED(open_hr) || rs == NULL || pso == NULL) {
      ok = 0;
      snprintf(why, sizeof(why), "rs stage=%s hr=0x%08lx", stage, (unsigned long)open_hr);
   }

   HRESULT close_hr = E_FAIL, read_a_hr = E_FAIL, read_b_hr = E_FAIL;
   HRESULT read_ts_hr = E_FAIL, freq_hr = E_FAIL;
   D12P_CMD_RUN exec;

   memset(&exec, 0, sizeof(exec));
   exec.wait = WAIT_FAILED;
   if (ok) {
      ID3D12GraphicsCommandList *cl = pass.list;

      cl->lpVtbl->SetComputeRootSignature(cl, rs);
      cl->lpVtbl->SetPipelineState(cl, pso);
      cl->lpVtbl->SetDescriptorHeaps(cl, 1, &heap);
      d12p_compute_transition(cl, a, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      d12p_compute_transition(cl, b, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
      cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0);
      for (unsigned k = 0; k < D12P_COMPUTE_E2E_CHUNKS; k++) {
         const unsigned x = (k + 1u < D12P_COMPUTE_E2E_CHUNKS) ? (unsigned)D12P_COMPUTE_E2E_CHUNK
                                                               : (unsigned)D12P_COMPUTE_E2E_TAIL;
         cl->lpVtbl->SetComputeRootDescriptorTable(cl, 0, d12p_compute_gpu_slot(heap_gpu, k, increment));
         cl->lpVtbl->Dispatch(cl, x, 1, 1);
      }
      cl->lpVtbl->EndQuery(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 1);

      D3D12_RESOURCE_BARRIER barrier;
      memset(&barrier, 0, sizeof(barrier));
      barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
      barrier.UAV.pResource = a;
      cl->lpVtbl->ResourceBarrier(cl, 1, &barrier);

      /* 清另一块 UAV：整视图，64 个元素都写成 0x5a5a5a5a */
      cl->lpVtbl->ClearUnorderedAccessViewUint(cl,
                                               d12p_compute_gpu_slot(heap_gpu, D12P_COMPUTE_E2E_CHUNKS, increment),
                                               d12p_bind_slot(cpu, D12P_COMPUTE_E2E_CHUNKS, increment), b,
                                               clear_values, 0, NULL);
      d12p_compute_transition(cl, a, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      d12p_compute_transition(cl, b, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
      cl->lpVtbl->CopyBufferRegion(cl, rb_a, 0, a, 0, D12P_COMPUTE_E2E_BYTES);
      cl->lpVtbl->CopyBufferRegion(cl, rb_b, 0, b, 0, D12P_COMPUTE_E2E_CLEAR_BYTES);
      cl->lpVtbl->ResolveQueryData(cl, qh, D3D12_QUERY_TYPE_TIMESTAMP, 0, 2, rb_ts, 0);

      close_hr = cl->lpVtbl->Close(cl);
      d12p_cmd_execute_wait(dev, pass.queue, cl, &exec);

      if (SUCCEEDED(close_hr) && exec.wait == WAIT_OBJECT_0) {
         read_a_hr = d12p_compute_read(rb_a, 0, D12P_COMPUTE_E2E_BYTES, d12p_compute_want_queue, &got_a, &diff_a);
         read_b_hr = d12p_compute_read(rb_b, 0, D12P_COMPUTE_E2E_CLEAR_BYTES, d12p_compute_want_e2e_clear, &got_b,
                                      &diff_b);
         D3D12_RANGE all = { 0, (SIZE_T)D12P_COMPUTE_E2E_TS_BYTES };
         void *p = NULL;

         read_ts_hr = rb_ts->lpVtbl->Map(rb_ts, 0, &all, &p);
         if (SUCCEEDED(read_ts_hr) && p != NULL) {
            t0 = ((const UINT64 *)p)[0];
            t1 = ((const UINT64 *)p)[1];
            rb_ts->lpVtbl->Unmap(rb_ts, 0, NULL);
            freq_hr = pass.queue->lpVtbl->GetTimestampFrequency(pass.queue, &freq);
            if (SUCCEEDED(freq_hr) && freq > 0 && t1 >= t0)
               delta_us = (t1 - t0) * 1000000ull / freq;
         }
      }
   }
   printf("D12P-CMP a%u test=compute_e2e stage=run close_hr=0x%08lx fence_hr=0x%08lx wait=%lu "
          "read_a_hr=0x%08lx got_a=0x%08lx diff_a=%llu read_b_hr=0x%08lx got_b=0x%08lx diff_b=%llu "
          "read_ts_hr=0x%08lx t0=%llu t1=%llu freq=%llu delta_us=%llu\n",
          idx, (unsigned long)close_hr, (unsigned long)exec.fence_hr, (unsigned long)exec.wait,
          (unsigned long)read_a_hr, (unsigned long)got_a, (unsigned long long)diff_a, (unsigned long)read_b_hr,
          (unsigned long)got_b, (unsigned long long)diff_b, (unsigned long)read_ts_hr, (unsigned long long)t0,
          (unsigned long long)t1, (unsigned long long)freq, (unsigned long long)delta_us);

   if (ok && FAILED(close_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "close_hr=0x%08lx", (unsigned long)close_hr);
   } else if (ok && exec.wait != WAIT_OBJECT_0) {
      ok = 0;
      d12p_cmd_stage_why(why, sizeof(why), "run", &exec);
   } else if (ok && (FAILED(read_a_hr) || diff_a != 0)) {
      ok = 0;
      snprintf(why, sizeof(why), "read_a_hr=0x%08lx diff_a=%llu", (unsigned long)read_a_hr,
               (unsigned long long)diff_a);
   } else if (ok && (FAILED(read_b_hr) || diff_b != 0)) {
      ok = 0;
      snprintf(why, sizeof(why), "read_b_hr=0x%08lx diff_b=%llu", (unsigned long)read_b_hr,
               (unsigned long long)diff_b);
   } else if (ok && FAILED(read_ts_hr)) {
      ok = 0;
      snprintf(why, sizeof(why), "read_ts_hr=0x%08lx", (unsigned long)read_ts_hr);
   } else if (ok && (FAILED(freq_hr) || freq == 0)) {
      ok = 0;
      snprintf(why, sizeof(why), "freq_hr=0x%08lx freq=%llu", (unsigned long)freq_hr, (unsigned long long)freq);
   } else if (ok && t1 < t0) {
      ok = 0;
      snprintf(why, sizeof(why), "t0=%llu t1=%llu", (unsigned long long)t0, (unsigned long long)t1);
   } else if (ok && delta_us > D12P_COMPUTE_E2E_MAX_US) {
      ok = 0;
      snprintf(why, sizeof(why), "delta_us=%llu max=%llu", (unsigned long long)delta_us,
               (unsigned long long)D12P_COMPUTE_E2E_MAX_US);
   }

   d12p_test("compute_e2e", ok, ok ? "" : why);
   d12p_compute_pass_destroy(&pass);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (pso != NULL)
      pso->lpVtbl->Release(pso);
   if (qh != NULL)
      qh->lpVtbl->Release(qh);
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (a != NULL)
      a->lpVtbl->Release(a);
   if (b != NULL)
      b->lpVtbl->Release(b);
   if (rb_a != NULL)
      rb_a->lpVtbl->Release(rb_a);
   if (rb_b != NULL)
      rb_b->lpVtbl->Release(rb_b);
   if (rb_ts != NULL)
      rb_ts->lpVtbl->Release(rb_ts);
}

/*
 * compute_loop：建拆计算管线状态与命令列表各 200 次，每次录一次 1 组的派发并关闭，
 * 打进程前后的句柄数与私有字节数。判定只看每次都建出并关闭；两个差值只打印，不判增长。
 * 返回时判定一行。
 */
static void
d12p_compute_loop(unsigned idx, ID3D12Device *dev)
{
   const struct d12p_pso_dxil *sh = d12p_pso_find("cs_empty");
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   ID3D12RootSignature *rs = NULL;
   const char *stage = "";
   unsigned handles0 = 0, handles1 = 0;
   unsigned long long priv0 = 0, priv1 = 0;
   unsigned made = 0, failed = 0;
   unsigned long first_fail_hr = 0;
   const char *first_fail_stage = "";
   HRESULT rs_hr = E_FAIL;
   int opened = 0;
   char why[256] = "";

   d12p_proc_usage(&handles0, &priv0);
   if (d12p_pso_container_ok(sh)) {
      d12p_pso_fill_empty(&ver);
      rs_hr = d12p_pso_open_rs(dev, &ver, &rs, &stage);
   }
   if (rs != NULL) {
      opened = 1;
      for (unsigned n = 1; n <= D12P_COMPUTE_LOOP_N; n++) {
         ID3D12PipelineState *pso = NULL;
         ID3D12CommandAllocator *alloc = NULL;
         ID3D12GraphicsCommandList *cl = NULL;
         HRESULT hr = d12p_pso_open_cs(dev, rs, sh, &pso);
         const char *step = "pso";

         if (SUCCEEDED(hr) && pso != NULL) {
            step = "alloc";
            hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_COMPUTE,
                                                     &IID_ID3D12CommandAllocator, (void **)&alloc);
         }
         if (SUCCEEDED(hr) && alloc != NULL) {
            step = "list";
            hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_COMPUTE, alloc, NULL,
                                                &IID_ID3D12GraphicsCommandList, (void **)&cl);
         }
         if (SUCCEEDED(hr) && cl != NULL) {
            cl->lpVtbl->SetComputeRootSignature(cl, rs);
            cl->lpVtbl->SetPipelineState(cl, pso);
            cl->lpVtbl->Dispatch(cl, 1, 1, 1);
            step = "close";
            hr = cl->lpVtbl->Close(cl);
         }
         if (SUCCEEDED(hr) && cl != NULL && pso != NULL && alloc != NULL) {
            made++;
         } else {
            if (failed == 0) {
               first_fail_hr = (unsigned long)hr;
               first_fail_stage = step;
            }
            failed++;
         }
         if (cl != NULL)
            cl->lpVtbl->Release(cl);
         if (alloc != NULL)
            alloc->lpVtbl->Release(alloc);
         if (pso != NULL)
            pso->lpVtbl->Release(pso);
      }
      rs->lpVtbl->Release(rs);
      rs = NULL;
   }
   d12p_proc_usage(&handles1, &priv1);
   printf("D12P-CMP a%u test=compute_loop n=%u ok=%u failed=%u first_fail=%s:0x%08lx rs_hr=0x%08lx stage=%s "
          "handles=%u->%u private_bytes=%llu->%llu\n",
          idx, (unsigned)D12P_COMPUTE_LOOP_N, made, failed, first_fail_stage, first_fail_hr, (unsigned long)rs_hr,
          stage, handles0, handles1, priv0, priv1);
   if (!opened)
      snprintf(why, sizeof(why), "shader=cs_empty stage=%s hr=0x%08lx", stage, (unsigned long)rs_hr);
   else if (failed != 0)
      snprintf(why, sizeof(why), "n=%u ok=%u failed=%u first_fail=%s:0x%08lx", (unsigned)D12P_COMPUTE_LOOP_N, made,
               failed, first_fail_stage, first_fail_hr);
   d12p_test("compute_loop", why[0] == '\0', why);
}

/* -compute 的八个子测试，按运行次序 */
static const D12P_SUBTEST d12p_compute_tests[] = {
   { "compute_root", d12p_compute_root, NULL },
   { "compute_table", NULL, d12p_compute_table },
   { "compute_counter", d12p_compute_counter, NULL },
   { "compute_queues", NULL, d12p_compute_queues },
   { "compute_clear", NULL, d12p_compute_clear },
   { "compute_indirect", NULL, d12p_compute_indirect },
   { "compute_e2e", NULL, d12p_compute_e2e },
   { "compute_loop", d12p_compute_loop, NULL },
};
static const D12P_GROUP d12p_compute_group = {
   d12p_compute_tests, (unsigned)(sizeof(d12p_compute_tests) / sizeof(d12p_compute_tests[0])), NULL,
};

#endif
