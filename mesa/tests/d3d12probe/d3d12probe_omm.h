/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_omm.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-ADV-RT
 *
 * d3d12probe 的 -omm 组：D3D12 的不透明度微贴图（opacity micromap）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_rtp.h 之后包含一次，不单独编译。用前面的判定
 * （d12p_test、d12p_test_skip）、能力与换设备（d12p_devcaps、d12p_caps_line、
 * d12p_caps_core_only、d12p_gfx_ensure_device）、最高着色器模型（d12p_highest_sm）、
 * 缓冲与命令列表（d12p_rtas_buf_new、d12p_rtas_upload_new、d12p_rtas_pass_create、
 * d12p_rtas_pass_exec、d12p_buffer_create、d12p_bind_create、d12p_compute_transition、
 * d12p_rtas_uav_barrier、d12p_rtas_align256）、根签名（d12p_pso_open_rs、
 * d12p_pso_container_ok）、-input 组的 ULP 距离（d12p_input_f32_ulp，命中距离按它比）与看门狗
 * 限时（d12p_share_ms）。看门狗与 -rq 组同一写法（按步
 * 限时），只是换成本组的明细行前缀，超时打印 WATCHDOG 行并以退出码 4 结束。
 *
 * 着色器库是 hlsl/omm_lib.hlsl（dxc 按 lib_6_3 编成一个 DXIL 库），gen-pso-dxil.ps1 -Set omm
 * 生成的 d3d12probe_omm_dxil.h 给出容器全文。库导出四个着色器：omm_raygen、omm_miss、
 * omm_ahit、omm_chit。状态对象把六个命中组（几何 0～5 各一个）都挂上同一个最近命中与同一个
 * 任意命中，几何号由局部根签名 b1 的一个根常量标签给出（着色器模型 6.3 没有 GeometryIndex()）。
 * 管线配置 1 的 Flags 设 D3D12_RAYTRACING_PIPELINE_FLAG_ALLOW_OPACITY_MICROMAPS（0x400）。
 *
 * OMM 数组（DXR 第 1326 行起的"Opacity micromaps"一节）：
 *   - 两项：0 号细分级 2、四态（OC1_4_STATE），十六个微三角形的状态按编号循环取透明、不透明、
 *     未知透明、未知不透明（i%4，四态值 0、1、2、3），数据按 LSB 在前打包成 0xE4 0xE4 0xE4
 *     0xE4；1 号细分级 0、两态（OC1_2_STATE），唯一一个微三角形不透明，数据字节 0x01。
 *   - 直方图两项（各 Count 1），预建大小由它算出；输入数据与逐项描述在建之前由上传堆拷进
 *     默认堆的缓冲，状态 NON_PIXEL_SHADER_RESOURCE。
 *   - OMM 数组本体按结构类型 OPACITY_MICROMAP_ARRAY 经 BuildRaytracingAccelerationStructure
 *     建，构建后信息取 CURRENT_SIZE；压缩拷贝用 CopyRaytracingAccelerationStructure 的
 *     COMPACT 模式，目的缓冲按当前大小建，拷贝之后对副本再取一次 CURRENT_SIZE，判与原件相同。
 *
 * 场景：一个底层结构六份几何，顶点缓冲是七个小三角形（物体空间 z=0 平面，x 从 0 起每份隔 2，
 * 前五份各一个三角形、几何 5 是两个盖住 x,y∈[-2,20] 的挡板三角形，在 z=1）：
 *   几何 0  单元三角形，链接 OMM 数组 0 号项（四态、细分级 2）；
 *   几何 1  单元三角形，链接 1 号项（两态、细分级 0）；
 *   几何 2  x 从 4 起的三角形，链接特殊下标 −1（整个透明）；
 *   几何 3  x 从 6 起的三角形，链接特殊下标 −2（整个不透明）；
 *   几何 4  x 从 8 起的三角形，链接特殊下标 −3（整个未知透明）；
 *   几何 5  两个大的不透明挡板三角形。
 * 索引缓冲是一个 R32_UINT 数组 {0, 1, 0xffffffff, 0xfffffffe, 0xfffffffd}，五份几何各取一个元素，
 * 特殊下标按 32 位补码写。底层结构的构建标志带 ALLOW_DISABLE_OMMS（关闭微贴图只对这样建出的
 * 结构有效）。顶层结构三个实例都指向这同一份底层结构，实例标志分别是 0、FORCE_OMM_2_STATE
 * （0x10）、DISABLE_OMMS（0x20），平移分别是 x=0、40、80。
 *
 * 光线（64 条，DispatchRays 64×1×1）：0～15 号穿过实例 0 的细分级 2 微三角形质心，16～31 号
 * 穿过实例 1 的同一批质心，32～47 号穿过实例 2 的同一批质心，48～50 号穿过实例 0 的三个特殊
 * 下标三角形的质心，51 号穿过实例 0 的 1 号几何质心，52～63 号从 (100,100,−1) 发出不命中。
 * 质心的重心坐标取自工作流期望值第 1 条（u 是顶点 1 的权重，v 是顶点 2 的权重），因此物体
 * 空间的 xy 就是 (u,v)。
 *
 * 记录是 8 个 uint（与 omm_lib.hlsl 的 OmmPayload 逐项对应）：状态（1 命中、0 未命中）、实例
 * 自定义号、实例号、图元号、几何号、asuint(命中 t)、命中种类、任意命中着色器的调用次数。
 *
 * 子测试（次序固定，每项一行 TEST 行）：
 *   omm_caps   打印 D3D12_OPTIONS5 的 RaytracingTier 与设备回答的最高着色器模型。层级低于
 *              1.2（值 12）时其余子测试整组 SKIP reason=raytracing_tier_<值> 并写出一行。
 *   omm_array  建 OMM 数组：判预建的结果与草稿大小都非 0、构建后的当前大小非 0 且不大于预建
 *              的结果最大大小；压缩拷贝之后判副本的当前大小与原件相同。
 *   omm_scene  建完整场景（OMM 数组、底层结构、顶层结构）、状态对象（管线标志 0x400）与着色器
 *              表，按四组光线标志各派发一遍：0、FORCE_OMM_2_STATE（0x400）、FORCE_OPAQUE（0x1）、
 *              FORCE_NON_OPAQUE（0x2）。每一遍按 CPU 参照（d12p_omm_expect）逐条核对 64 条记录
 *              的状态、实例、几何、t 与任意命中次数；t 是遍历算出的命中距离，按 D12P_OMM_T_ULP
 *              的 ULP 容差比、不比位型（理由与规范原文见该常量），其余各项逐位比。四遍都对才
 *              PASS。每一遍的明细行带各项读数（不符条数、第一条不符的光线号、命中距离的最大
 *              ULP 距离与记录校验和），第一遍另有预建大小、当前大小与状态对象建立的毫秒数。
 *
 * 装载：同一模式由 d3d12probe.exe（系统运行时）与 d3d12probe-agility.exe（Agility 1.620.2）各跑
 * 一遍。系统运行时是否把 OMM 交给驱动未核实：系统运行时一遍在 API 一层失败（建 OMM 数组、建
 * 状态对象或派发被拒）时，明细行写出失败的步骤与 HRESULT，这一项记
 * SKIP reason=system_runtime_<步骤>，不判失败；判据以 Agility 一遍为准（D12P_AGILITY 那一份构建）。
 *
 * 整组按 11_0 建设备；看门狗每一步缺省 60000 ms。不开窗口，不绘制。设备在某一项之后被移除时，
 * 该项判失败并写出原因，其后各项照常运行。
 *
 * -only 不接在本组上：本组只有三个子测试（omm_caps 加 omm_array、omm_scene），一起跑才有意义。
 */
#ifndef D12PROBE_OMM_H
#define D12PROBE_OMM_H

#include <string.h>

#include "d3d12probe_omm_dxil.h"

/* 明细行的前缀 */
#define D12P_OMM_TAG "D12P-OMM"

/* 光线数、记录的 uint 个数与记录缓冲的字节数，与 omm_lib.hlsl 的 OMM_REC 相同 */
#define D12P_OMM_RAYS 64u
#define D12P_OMM_REC 8u
#define D12P_OMM_REC_BYTES (D12P_OMM_RAYS * D12P_OMM_REC * 4u)

/* 场景的几何份数与实例个数 */
#define D12P_OMM_GEOM 6u
#define D12P_OMM_INST 3u

/* 命中组个数、标识大小与命中组记录的步长（标识之后一个双字的几何号标签） */
#define D12P_OMM_HG 6u
#define D12P_OMM_IDENT 32u
#define D12P_OMM_HG_STRIDE 64u
#define D12P_OMM_TABLE_ALIGN 64u

/* 着色器配置：载荷 8 个 uint（32 字节），命中属性 8 字节；递归深度 1 */
#define D12P_OMM_PAYLOAD_BYTES 32u
#define D12P_OMM_ATTRIB_BYTES 8u
#define D12P_OMM_DEPTH 1u

/* 管线标志与实例标志（与 d3d12.h 的同名常量同值，写在这里方便对照） */
#define D12P_OMM_PIPELINE_FLAG 0x400u
#define D12P_OMM_INST_FORCE_2STATE 0x10u
#define D12P_OMM_INST_DISABLE 0x20u

/* 光线标志 */
#define D12P_OMM_RAY_FORCE_OPAQUE 0x1u
#define D12P_OMM_RAY_FORCE_NON_OPAQUE 0x2u
#define D12P_OMM_RAY_FORCE_2STATE 0x400u

/* 几何号约定：5 = 挡板，0xffffffff = 不命中 */
#define D12P_OMM_GEOM_BLOCKER 5u
#define D12P_OMM_GEOM_MISS 0xffffffffu

/* 四组光线标志与它们的名字，四遍都要跑 */
#define D12P_OMM_PASSES 4u

/* 命中距离（记录第 5 个字，asuint(RayTCurrent())）与期望值的比对容差，单位 ULP。
 *
 * 遍历用的是按方向绝对值最大的分量投影的水密求交（PanVK 一侧照 RADV 的
 * intersect_ray_amd_software_tri），距离是同量比值：分量的分子折成
 * ((u*az + v*bz) + w*cz)、分母折成 (u + (v + w))，两次折加的括号次序不同，各舍入一次、
 * 再除一次；本场景（挡板在 z=1、微贴图三角形在 z=0、光线沿 +z）实测 1.0 与 2.0 两侧都出现
 * 过 0、±1 与 -2 个 ULP，另有实例平移（x=40、80）把光线换到物体空间时起点坐标再舍入一次。
 * 64 个 ULP 与 vkray 的 omm 组同一量级（那里的容差是 1e-5 相对值，2.0 上约 83 个 ULP），
 * 仍远小于任何真的几何错误：挡板差一格（z=0 而不是 z=1）就是 1.0 个距离单位（约 2^23 个
 * ULP），微贴图三角形与挡板之间也是 1.0。
 *
 * DXR 规范对这一位不要求逐位相同：三角形求交必须水密，但"水密"只要求同一实现内共享边的
 * 三角形不重不漏，规范明说这不等于跨实现结果逐位一致——"Regardless of where in the 32-bit
 * float precision range ray-triangle intersections occur, gaps between triangles sharing edges
 * must never appear"，"this only guarantees watertightness for that implementation and not
 * exactly the same results across implementations"
 * [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:2402-2445]。RayTCurrent 的定义只说它是
 * "Origin + (Direction * RayTCurrent)" 那一点，没有精度条款
 * [参考: ext-src/DirectX-Specs/d3d/Raytracing.md:6301-6316]。
 *
 * 这个值不在 D3D12 前端手里：翻译库把 RayTCurrent 换成 SPIR-V 的 RayTmaxKHR（dxil-spirv 的
 * emit_ray_t_current_instruction，subprojects/dxil-spirv/opcodes/dxil/dxil_ray_tracing.cpp），
 * 由 PanVK 的遍历在接受命中时写进状态变量、最近命中着色器读走；Vulkan 一侧（vkray）与
 * D3D12 一侧走同一份遍历代码，前端既不计算也取不到它，因此不能靠改前端让这一位相等。
 * vkray 的 omm 组比 t 也用容差（1e-5），不按位比 [参考: mesa/tests/vkray/vkray.c（omm_judge 的注释）]。 */
#define D12P_OMM_T_ULP 64u

/* 特殊下标（D3D12_RAYTRACING_OPACITY_MICROMAP_SPECIAL_INDEX 的 32 位补码写法） */
#define D12P_OMM_SPECIAL_TRANSPARENT 0xffffffffu
#define D12P_OMM_SPECIAL_OPAQUE 0xfffffffeu
#define D12P_OMM_SPECIAL_UNKNOWN_TRANSPARENT 0xfffffffdu

/* ---- 看门狗 ----------------------------------------------------------------
 * 与 -rtp 的同一做法：超时打印当前子测试与步骤后终止进程，退出码 4。主线程可能阻塞在驱动
 * 调用里，因此不走 DLL 卸载与 atexit。 */
typedef struct D12P_OMM_WD {
   HANDLE stop;
   HANDLE thread;
} D12P_OMM_WD;

static volatile LONG64 g_omm_wd_t0;
static volatile unsigned g_omm_wd_idx;
static const char *volatile g_omm_wd_test = "start";
static const char *volatile g_omm_wd_step = "start";

static void
d12p_omm_wd_mark(unsigned idx, const char *test, const char *step)
{
   g_omm_wd_idx = idx;
   g_omm_wd_test = test;
   g_omm_wd_step = step;
   InterlockedExchange64(&g_omm_wd_t0, (LONG64)d12p_ticks());
}

static DWORD WINAPI
d12p_omm_watchdog(LPVOID arg)
{
   D12P_OMM_WD *wd = (D12P_OMM_WD *)arg;

   for (;;) {
      const unsigned long long t0 = (unsigned long long)InterlockedCompareExchange64(&g_omm_wd_t0, 0, 0);
      const unsigned long long step_ms = d12p_us_since(t0) / 1000ull;

      if (step_ms >= (unsigned long long)d12p_share_ms) {
         printf("%s WATCHDOG a%u test=%s step=%s elapsed_ms=%llu\n", D12P_OMM_TAG, g_omm_wd_idx, g_omm_wd_test,
                g_omm_wd_step, step_ms);
         printf("RESULT pass=%d fail=%d exit=4 skip=%d\n", g_pass, g_fail, g_skip);
         TerminateProcess(GetCurrentProcess(), 4);
         return 0;
      }
      if (WaitForSingleObject(wd->stop, (DWORD)((unsigned long long)d12p_share_ms - step_ms)) != WAIT_TIMEOUT)
         return 0;
   }
}

static int
d12p_omm_wd_start(D12P_OMM_WD *wd)
{
   memset(wd, 0, sizeof(*wd));
   d12p_omm_wd_mark(0u, "start", "start");
   wd->stop = CreateEventW(NULL, TRUE, FALSE, NULL);
   if (wd->stop == NULL)
      return 0;
   wd->thread = CreateThread(NULL, 0, d12p_omm_watchdog, wd, 0, NULL);
   if (wd->thread == NULL) {
      CloseHandle(wd->stop);
      wd->stop = NULL;
      return 0;
   }
   return 1;
}

static void
d12p_omm_wd_stop(D12P_OMM_WD *wd)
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

/* ---- 容器与固定大小的缓冲 ---------------------------------------------------- */

static const struct d12p_pso_dxil *
d12p_omm_dxil_find(const char *name)
{
   unsigned i;

   for (i = 0; i < d12p_omm_dxil_count; i++) {
      if (strcmp(d12p_omm_dxil_table[i].name, name) == 0)
         return &d12p_omm_dxil_table[i];
   }
   return NULL;
}

/* 默认堆、初始状态 NON_PIXEL_SHADER_RESOURCE 的缓冲：OMM 的输入数据与逐项描述都要求这个
 * 状态（DXR 的 D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC 一节）。 */
static HRESULT
d12p_omm_srbuf_create(ID3D12Device *dev, UINT64 bytes, ID3D12Resource **out)
{
   D3D12_HEAP_PROPERTIES props;
   D3D12_RESOURCE_DESC desc;
   HRESULT hr;

   memset(&props, 0, sizeof(props));
   props.Type = D3D12_HEAP_TYPE_DEFAULT;
   props.CreationNodeMask = 1;
   props.VisibleNodeMask = 1;
   d12p_buffer_desc(&desc, bytes, D3D12_RESOURCE_FLAG_NONE);
   *out = NULL;
   hr = dev->lpVtbl->CreateCommittedResource(dev, &props, D3D12_HEAP_FLAG_NONE, &desc,
                                             D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, NULL,
                                             &IID_ID3D12Resource, (void **)out);
   if (FAILED(hr) || *out == NULL) {
      if (*out != NULL) {
         (*out)->lpVtbl->Release(*out);
         *out = NULL;
      }
      return FAILED(hr) ? hr : E_FAIL;
   }
   return S_OK;
}

/* ---- OMM 数组 --------------------------------------------------------------- */

typedef struct D12P_OMM_ARRAY {
   ID3D12Resource *data;  /* 输入数据，默认堆，NON_PIXEL_SHADER_RESOURCE */
   ID3D12Resource *descs; /* 逐项描述，默认堆，NON_PIXEL_SHADER_RESOURCE */
   ID3D12Resource *array; /* OMM 数组本体，加速结构状态 */
   ID3D12Resource *scratch;
   D3D12_RAYTRACING_OPACITY_MICROMAP_HISTOGRAM_ENTRY hist[2];
   D3D12_RAYTRACING_OPACITY_MICROMAP_DESC item[2];
   D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS inputs;
   D3D12_RAYTRACING_OPACITY_MICROMAP_ARRAY_DESC desc;
   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pb;
   UINT64 current;
} D12P_OMM_ARRAY;

/* 输入数据的字节数：四态细分级 2 要 4 字节、两态细分级 0 要 1 字节，放在同一个 128 字节
 * 对齐的缓冲里（偏移 0 与 4） */
#define D12P_OMM_DATA_BYTES 16ull

/* 建 OMM 数组（含构建后的当前大小）。失败时 why 写出步骤。 */
static int
d12p_omm_array_create(ID3D12Device *dev, D12P_OMM_ARRAY *a, char *why, size_t whysz)
{
   ID3D12Device5 *dev5 = NULL;
   ID3D12Resource *up_data = NULL, *up_descs = NULL, *pb_buf = NULL, *rb = NULL;
   unsigned char data[D12P_OMM_DATA_BYTES];
   D12P_RTAS_PASS pass;
   void *p = NULL;
   HRESULT map_hr = E_FAIL;
   HRESULT hr;
   int ok = 0;

   memset(a, 0, sizeof(*a));
   memset(data, 0, sizeof(data));
   memset(&pass, 0, sizeof(pass));
   /* 四态细分级 2 的十六个微三角形：状态 i%4 放在第 i 个 2 位组（LSB 在前），
    * 0、1、2、3 循环四遍就是每个字节 0xE4 */
   data[0] = 0xe4u;
   data[1] = 0xe4u;
   data[2] = 0xe4u;
   data[3] = 0xe4u;
   data[4] = 0x01u; /* 两态细分级 0：唯一一个微三角形不透明，bit 0 = 1 */

   a->item[0].ByteOffset = 0u;
   a->item[0].SubdivisionLevel = 2u;
   a->item[0].Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;
   a->item[1].ByteOffset = 4u;
   a->item[1].SubdivisionLevel = 0u;
   a->item[1].Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_2_STATE;
   a->hist[0].Count = 1u;
   a->hist[0].SubdivisionLevel = 2u;
   a->hist[0].Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_4_STATE;
   a->hist[1].Count = 1u;
   a->hist[1].SubdivisionLevel = 0u;
   a->hist[1].Format = D3D12_RAYTRACING_OPACITY_MICROMAP_FORMAT_OC1_2_STATE;

   hr = d12p_omm_srbuf_create(dev, D12P_OMM_DATA_BYTES, &a->data);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=alloc_data hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   hr = d12p_omm_srbuf_create(dev, (UINT64)sizeof(a->item), &a->descs);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=alloc_descs hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   if (!d12p_rtas_upload_new(dev, "omm_up_data", data, (UINT64)sizeof(data), &up_data, why, whysz))
      goto done;
   if (!d12p_rtas_upload_new(dev, "omm_up_descs", a->item, (UINT64)sizeof(a->item), &up_descs, why, whysz))
      goto done;

   memset(&a->desc, 0, sizeof(a->desc));
   a->desc.NumOmmHistogramEntries = 2u;
   a->desc.pOmmHistogram = a->hist;
   a->desc.InputBuffer = a->data->lpVtbl->GetGPUVirtualAddress(a->data);
   a->desc.PerOmmDescs.StartAddress = a->descs->lpVtbl->GetGPUVirtualAddress(a->descs);
   a->desc.PerOmmDescs.StrideInBytes = (UINT64)sizeof(a->item[0]);

   memset(&a->inputs, 0, sizeof(a->inputs));
   a->inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_OPACITY_MICROMAP_ARRAY;
   a->inputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
   a->inputs.NumDescs = 1u;
   a->inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
   a->inputs.pOpacityMicromapArrayDesc = &a->desc;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL) {
      snprintf(why, whysz, "step=qi_device5 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   memset(&a->pb, 0, sizeof(a->pb));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &a->inputs, &a->pb);
   dev5->lpVtbl->Release(dev5);
   dev5 = NULL;
   if (a->pb.ResultDataMaxSizeInBytes == 0ull || a->pb.ScratchDataSizeInBytes == 0ull) {
      snprintf(why, whysz, "step=prebuild result=%llu scratch=%llu",
               (unsigned long long)a->pb.ResultDataMaxSizeInBytes,
               (unsigned long long)a->pb.ScratchDataSizeInBytes);
      goto done;
   }
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "omm_array",
                          d12p_rtas_align256(a->pb.ResultDataMaxSizeInBytes), &a->array, why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_scratch",
                          d12p_rtas_align256(a->pb.ScratchDataSizeInBytes), &a->scratch, why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_pb", 8ull, &pb_buf, why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "omm_pb_rb", 8ull, &rb, why, whysz))
      goto done;

   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      goto done;
   d12p_compute_transition(pass.base.list, a->data, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                           D3D12_RESOURCE_STATE_COPY_DEST);
   d12p_compute_transition(pass.base.list, a->descs, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                           D3D12_RESOURCE_STATE_COPY_DEST);
   pass.base.list->lpVtbl->CopyBufferRegion(pass.base.list, a->data, 0ull, up_data, 0ull, D12P_OMM_DATA_BYTES);
   pass.base.list->lpVtbl->CopyBufferRegion(pass.base.list, a->descs, 0ull, up_descs, 0ull,
                                            (UINT64)sizeof(a->item));
   d12p_compute_transition(pass.base.list, a->data, D3D12_RESOURCE_STATE_COPY_DEST,
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   d12p_compute_transition(pass.base.list, a->descs, D3D12_RESOURCE_STATE_COPY_DEST,
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   {
      D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bd;
      D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info;

      memset(&bd, 0, sizeof(bd));
      bd.DestAccelerationStructureData = a->array->lpVtbl->GetGPUVirtualAddress(a->array);
      bd.Inputs = a->inputs;
      bd.ScratchAccelerationStructureData = a->scratch->lpVtbl->GetGPUVirtualAddress(a->scratch);
      memset(&info, 0, sizeof(info));
      info.DestBuffer = pb_buf->lpVtbl->GetGPUVirtualAddress(pb_buf);
      info.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
      pass.list4->lpVtbl->BuildRaytracingAccelerationStructure(pass.list4, &bd, 1u, &info);
   }
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   d12p_rtas_copy_out(&pass, pb_buf, 8ull, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
   if (!d12p_rtas_pass_exec(dev, &pass, why, whysz))
      goto done;

   p = d12p_rtas_map(rb, 8ull, &map_hr);
   if (p == NULL) {
      snprintf(why, whysz, "step=map_current hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   a->current = *(const UINT64 *)p;
   d12p_rtas_unmap(rb);
   if (a->current == 0ull) {
      snprintf(why, whysz, "step=current_size value=0");
      goto done;
   }
   ok = 1;

done:
   if (pass.list4 != NULL)
      d12p_rtas_pass_destroy(&pass);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb_buf != NULL)
      pb_buf->lpVtbl->Release(pb_buf);
   if (up_descs != NULL)
      up_descs->lpVtbl->Release(up_descs);
   if (up_data != NULL)
      up_data->lpVtbl->Release(up_data);
   if (!ok) {
      if (a->scratch != NULL)
         a->scratch->lpVtbl->Release(a->scratch);
      if (a->array != NULL)
         a->array->lpVtbl->Release(a->array);
      a->scratch = NULL;
      a->array = NULL;
   }
   return ok;
}

static void
d12p_omm_array_destroy(D12P_OMM_ARRAY *a)
{
   if (a->scratch != NULL)
      a->scratch->lpVtbl->Release(a->scratch);
   if (a->array != NULL)
      a->array->lpVtbl->Release(a->array);
   if (a->descs != NULL)
      a->descs->lpVtbl->Release(a->descs);
   if (a->data != NULL)
      a->data->lpVtbl->Release(a->data);
   memset(a, 0, sizeof(*a));
}

/* ---- 场景 ------------------------------------------------------------------ */

/* 七个三角形的顶点（每个三角形三个 R32G32B32_FLOAT）：前五个是物体空间 z=0 平面上的单元
 * 三角形（x 依次从 0、2、4、6、8 起），后两个是 z=1 的大挡板 */
static const float d12p_omm_verts[21][3] = {
   { 0.0f, 0.0f, 0.0f },  { 1.0f, 0.0f, 0.0f },  { 0.0f, 1.0f, 0.0f },
   { 2.0f, 0.0f, 0.0f },  { 3.0f, 0.0f, 0.0f },  { 2.0f, 1.0f, 0.0f },
   { 4.0f, 0.0f, 0.0f },  { 5.0f, 0.0f, 0.0f },  { 4.0f, 1.0f, 0.0f },
   { 6.0f, 0.0f, 0.0f },  { 7.0f, 0.0f, 0.0f },  { 6.0f, 1.0f, 0.0f },
   { 8.0f, 0.0f, 0.0f },  { 9.0f, 0.0f, 0.0f },  { 8.0f, 1.0f, 0.0f },
   { -2.0f, -2.0f, 1.0f }, { 20.0f, -2.0f, 1.0f }, { -2.0f, 20.0f, 1.0f },
   { 20.0f, -2.0f, 1.0f }, { 20.0f, 20.0f, 1.0f }, { -2.0f, 20.0f, 1.0f },
};

/* 索引缓冲的五个元素：0、1 与三个特殊下标（32 位补码） */
static const unsigned d12p_omm_indices[5] = {
   0u, 1u, D12P_OMM_SPECIAL_TRANSPARENT, D12P_OMM_SPECIAL_OPAQUE, D12P_OMM_SPECIAL_UNKNOWN_TRANSPARENT,
};

typedef struct D12P_OMM_SCENE {
   D12P_OMM_ARRAY omm;
   ID3D12Resource *vtx;
   ID3D12Resource *idx;
   ID3D12Resource *inst;
   D3D12_RAYTRACING_GEOMETRY_TRIANGLES_DESC tri[D12P_OMM_GEOM];
   D3D12_RAYTRACING_GEOMETRY_OMM_LINKAGE_DESC link[D12P_OMM_GEOM - 1u];
   D3D12_RAYTRACING_GEOMETRY_DESC geom[D12P_OMM_GEOM];
   D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in[2]; /* 底层、顶层 */
   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pb[2];
   ID3D12Resource *as[2];
   ID3D12Resource *scratch[2];
} D12P_OMM_SCENE;

static void d12p_omm_scene_destroy(D12P_OMM_SCENE *s);

static UINT64
d12p_omm_vtx_off(unsigned tri_index)
{
   return (UINT64)tri_index * 3ull * 3ull * sizeof(float);
}

/* 填三份实例描述。变换是缩放 1 加平移，底层结构指向已经建出的那一份。 */
static void
d12p_omm_inst_fill(const D12P_OMM_SCENE *s, D3D12_RAYTRACING_INSTANCE_DESC inst[D12P_OMM_INST])
{
   unsigned i;

   memset(inst, 0, sizeof(D3D12_RAYTRACING_INSTANCE_DESC) * (size_t)D12P_OMM_INST);
   for (i = 0u; i < D12P_OMM_INST; i++) {
      inst[i].Transform[0][0] = 1.0f;
      inst[i].Transform[1][1] = 1.0f;
      inst[i].Transform[2][2] = 1.0f;
      inst[i].Transform[0][3] = 40.0f * (float)i;
      inst[i].InstanceID = 20u + i;
      inst[i].InstanceMask = 0xffu;
      inst[i].InstanceContributionToHitGroupIndex = 0u;
      inst[i].Flags = (i == 1u) ? D12P_OMM_INST_FORCE_2STATE
                                : (i == 2u) ? D12P_OMM_INST_DISABLE : 0u;
      inst[i].AccelerationStructure = s->as[0]->lpVtbl->GetGPUVirtualAddress(s->as[0]);
   }
}

/* 建场景（OMM 数组、底层结构、顶层结构都在这里建完）。why 写出失败的步骤。 */
static int
d12p_omm_scene_create(ID3D12Device *dev, D12P_OMM_SCENE *s, char *why, size_t whysz)
{
   ID3D12Device5 *dev5 = NULL;
   D3D12_RAYTRACING_INSTANCE_DESC inst[D12P_OMM_INST];
   D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bd;
   D3D12_GPU_VIRTUAL_ADDRESS vtx_va, idx_va, omm_va;
   D12P_RTAS_PASS pass;
   HRESULT hr;
   int ok = 0;
   unsigned i;

   memset(s, 0, sizeof(*s));
   memset(&pass, 0, sizeof(pass));
   d12p_omm_wd_mark(g_omm_wd_idx, g_omm_wd_test, "omm_array");
   if (!d12p_omm_array_create(dev, &s->omm, why, whysz))
      return 0;

   if (!d12p_rtas_upload_new(dev, "omm_vtx", d12p_omm_verts, (UINT64)sizeof(d12p_omm_verts), &s->vtx, why,
                             whysz))
      goto done;
   if (!d12p_rtas_upload_new(dev, "omm_idx", d12p_omm_indices, (UINT64)sizeof(d12p_omm_indices), &s->idx, why,
                             whysz))
      goto done;

   vtx_va = s->vtx->lpVtbl->GetGPUVirtualAddress(s->vtx);
   idx_va = s->idx->lpVtbl->GetGPUVirtualAddress(s->idx);
   omm_va = s->omm.array->lpVtbl->GetGPUVirtualAddress(s->omm.array);

   memset(s->tri, 0, sizeof(s->tri));
   for (i = 0u; i < 5u; i++) {
      s->tri[i].VertexBuffer.StartAddress = vtx_va + d12p_omm_vtx_off(i);
      s->tri[i].VertexBuffer.StrideInBytes = 3ull * sizeof(float);
      s->tri[i].VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
      s->tri[i].VertexCount = 3u;
   }
   s->tri[5].VertexBuffer.StartAddress = vtx_va + d12p_omm_vtx_off(5u);
   s->tri[5].VertexBuffer.StrideInBytes = 3ull * sizeof(float);
   s->tri[5].VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
   s->tri[5].VertexCount = 6u;

   memset(s->link, 0, sizeof(s->link));
   for (i = 0u; i < 5u; i++) {
      s->link[i].OpacityMicromapIndexBuffer.StartAddress = idx_va + (UINT64)i * 4ull;
      s->link[i].OpacityMicromapIndexBuffer.StrideInBytes = 4ull;
      s->link[i].OpacityMicromapIndexFormat = DXGI_FORMAT_R32_UINT;
      s->link[i].OpacityMicromapBaseLocation = 0u;
      s->link[i].OpacityMicromapArray = omm_va;
   }

   memset(s->geom, 0, sizeof(s->geom));
   for (i = 0u; i < 5u; i++) {
      s->geom[i].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_OMM_TRIANGLES;
      s->geom[i].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_NONE;
      s->geom[i].OmmTriangles.pTriangles = &s->tri[i];
      s->geom[i].OmmTriangles.pOmmLinkage = &s->link[i];
   }
   s->geom[5].Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
   s->geom[5].Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
   s->geom[5].Triangles = s->tri[5];

   memset(&s->in[0], 0, sizeof(s->in[0]));
   s->in[0].Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
   s->in[0].Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_ALLOW_DISABLE_OMMS;
   s->in[0].NumDescs = D12P_OMM_GEOM;
   s->in[0].DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
   s->in[0].pGeometryDescs = s->geom;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL) {
      snprintf(why, whysz, "step=qi_device5 hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   memset(&s->pb[0], 0, sizeof(s->pb[0]));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &s->in[0], &s->pb[0]);
   if (s->pb[0].ResultDataMaxSizeInBytes == 0ull || s->pb[0].ScratchDataSizeInBytes == 0ull) {
      snprintf(why, whysz, "step=blas_prebuild result=%llu scratch=%llu",
               (unsigned long long)s->pb[0].ResultDataMaxSizeInBytes,
               (unsigned long long)s->pb[0].ScratchDataSizeInBytes);
      goto done;
   }
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "omm_blas",
                          d12p_rtas_align256(s->pb[0].ResultDataMaxSizeInBytes), &s->as[0], why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_blas_scratch",
                          d12p_rtas_align256(s->pb[0].ScratchDataSizeInBytes), &s->scratch[0], why, whysz))
      goto done;
   /* 实例描述指向底层结构，底层结构的结果缓冲建好之后才填 */
   d12p_omm_inst_fill(s, inst);
   if (!d12p_rtas_upload_new(dev, "omm_inst", inst, (UINT64)sizeof(inst), &s->inst, why, whysz))
      goto done;

   memset(&s->in[1], 0, sizeof(s->in[1]));
   s->in[1].Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
   s->in[1].Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_NONE;
   s->in[1].NumDescs = D12P_OMM_INST;
   s->in[1].DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
   s->in[1].InstanceDescs = s->inst->lpVtbl->GetGPUVirtualAddress(s->inst);
   memset(&s->pb[1], 0, sizeof(s->pb[1]));
   dev5->lpVtbl->GetRaytracingAccelerationStructurePrebuildInfo(dev5, &s->in[1], &s->pb[1]);
   dev5->lpVtbl->Release(dev5);
   dev5 = NULL;
   if (s->pb[1].ResultDataMaxSizeInBytes == 0ull || s->pb[1].ScratchDataSizeInBytes == 0ull) {
      snprintf(why, whysz, "step=tlas_prebuild result=%llu scratch=%llu",
               (unsigned long long)s->pb[1].ResultDataMaxSizeInBytes,
               (unsigned long long)s->pb[1].ScratchDataSizeInBytes);
      goto done;
   }
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "omm_tlas",
                          d12p_rtas_align256(s->pb[1].ResultDataMaxSizeInBytes), &s->as[1], why, whysz))
      goto done;
   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_tlas_scratch",
                          d12p_rtas_align256(s->pb[1].ScratchDataSizeInBytes), &s->scratch[1], why, whysz))
      goto done;

   if (!d12p_rtas_pass_create(dev, &pass, why, whysz))
      goto done;
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   memset(&bd, 0, sizeof(bd));
   bd.DestAccelerationStructureData = s->as[0]->lpVtbl->GetGPUVirtualAddress(s->as[0]);
   bd.Inputs = s->in[0];
   bd.ScratchAccelerationStructureData = s->scratch[0]->lpVtbl->GetGPUVirtualAddress(s->scratch[0]);
   pass.list4->lpVtbl->BuildRaytracingAccelerationStructure(pass.list4, &bd, 0u, NULL);
   d12p_rtas_uav_barrier(pass.base.list, NULL);
   memset(&bd, 0, sizeof(bd));
   bd.DestAccelerationStructureData = s->as[1]->lpVtbl->GetGPUVirtualAddress(s->as[1]);
   bd.Inputs = s->in[1];
   bd.ScratchAccelerationStructureData = s->scratch[1]->lpVtbl->GetGPUVirtualAddress(s->scratch[1]);
   pass.list4->lpVtbl->BuildRaytracingAccelerationStructure(pass.list4, &bd, 0u, NULL);
   if (!d12p_rtas_pass_exec(dev, &pass, why, whysz))
      goto done;
   ok = 1;

done:
   if (pass.list4 != NULL)
      d12p_rtas_pass_destroy(&pass);
   if (dev5 != NULL)
      dev5->lpVtbl->Release(dev5);
   if (!ok)
      d12p_omm_scene_destroy(s);
   return ok;
}

static void
d12p_omm_scene_destroy(D12P_OMM_SCENE *s)
{
   unsigned i;

   for (i = 0u; i < 2u; i++) {
      if (s->scratch[i] != NULL)
         s->scratch[i]->lpVtbl->Release(s->scratch[i]);
      if (s->as[i] != NULL)
         s->as[i]->lpVtbl->Release(s->as[i]);
   }
   if (s->inst != NULL)
      s->inst->lpVtbl->Release(s->inst);
   if (s->idx != NULL)
      s->idx->lpVtbl->Release(s->idx);
   if (s->vtx != NULL)
      s->vtx->lpVtbl->Release(s->vtx);
   d12p_omm_array_destroy(&s->omm);
   memset(s, 0, sizeof(*s));
}

/* ---- 状态对象、根签名与着色器表 ---------------------------------------------- */

static const WCHAR *d12p_omm_hg_names[D12P_OMM_HG] = {
   L"OMM_HG0", L"OMM_HG1", L"OMM_HG2", L"OMM_HG3", L"OMM_HG4", L"OMM_HG5",
};

/* 全局根签名三个参数：0 号三个双字的根常量 b0、1 号根 SRV t2（加速结构）、2 号描述符表的
 * u0 一项（记录缓冲）。与 omm_lib.hlsl 的绑定点逐项对应。 */
static HRESULT
d12p_omm_rs_create(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param[3];
   D3D12_DESCRIPTOR_RANGE range;
   const char *stage = "global_rs";

   memset(&range, 0, sizeof(range));
   range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
   range.NumDescriptors = 1;
   range.BaseShaderRegister = 0;
   range.RegisterSpace = 0;
   range.OffsetInDescriptorsFromTableStart = 0;

   memset(param, 0, sizeof(param));
   param[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param[0].Constants.ShaderRegister = 0;
   param[0].Constants.RegisterSpace = 0;
   param[0].Constants.Num32BitValues = 3;
   param[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV;
   param[1].Descriptor.ShaderRegister = 2;
   param[1].Descriptor.RegisterSpace = 0;
   param[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
   param[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
   param[2].DescriptorTable.NumDescriptorRanges = 1;
   param[2].DescriptorTable.pDescriptorRanges = &range;
   param[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 3;
   ver.Desc_1_0.pParameters = param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 局部根签名：一个参数，b1 空间 0 的一个双字根常量（几何号标签）。 */
static HRESULT
d12p_omm_local_rs_create(ID3D12Device *dev, ID3D12RootSignature **rs)
{
   D3D12_VERSIONED_ROOT_SIGNATURE_DESC ver;
   D3D12_ROOT_PARAMETER param;
   const char *stage = "local_rs";

   memset(&param, 0, sizeof(param));
   param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
   param.Constants.ShaderRegister = 1;
   param.Constants.RegisterSpace = 0;
   param.Constants.Num32BitValues = 1;
   param.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

   memset(&ver, 0, sizeof(ver));
   ver.Version = D3D_ROOT_SIGNATURE_VERSION_1_0;
   ver.Desc_1_0.NumParameters = 1;
   ver.Desc_1_0.pParameters = &param;
   ver.Desc_1_0.NumStaticSamplers = 0;
   ver.Desc_1_0.pStaticSamplers = NULL;
   ver.Desc_1_0.Flags = D3D12_ROOT_SIGNATURE_FLAG_LOCAL_ROOT_SIGNATURE;
   return d12p_pso_open_rs(dev, &ver, rs, &stage);
}

/* 一个关联子对象：把局部根签名关联到六个命中组 */
static void
d12p_omm_sub_assoc(D3D12_STATE_SUBOBJECT *sub, D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION *assoc,
                   const D3D12_STATE_SUBOBJECT *target, const WCHAR **exports, unsigned n)
{
   memset(assoc, 0, sizeof(*assoc));
   assoc->pSubobjectToAssociate = target;
   assoc->NumExports = n;
   assoc->pExports = exports;
   memset(sub, 0, sizeof(*sub));
   sub->Type = D3D12_STATE_SUBOBJECT_TYPE_SUBOBJECT_TO_EXPORTS_ASSOCIATION;
   sub->pDesc = assoc;
}

/* 建状态对象：库整库导出、六个命中组、着色器配置、管线配置 1（Flags 0x400）、全局与局部
 * 根签名以及局部根签名到六个命中组的关联。stage 写出失败发生的一步。 */
static HRESULT
d12p_omm_so_create(ID3D12Device *dev, ID3D12RootSignature *grs, ID3D12RootSignature *lrs,
                   ID3D12StateObject **so, const char **stage)
{
   D3D12_STATE_SUBOBJECT sub[16];
   D3D12_DXIL_LIBRARY_DESC dxil;
   D3D12_RAYTRACING_SHADER_CONFIG shader_cfg;
   D3D12_RAYTRACING_PIPELINE_CONFIG1 cfg1;
   D3D12_GLOBAL_ROOT_SIGNATURE grs_desc;
   D3D12_LOCAL_ROOT_SIGNATURE lrs_desc;
   D3D12_HIT_GROUP_DESC hg[D12P_OMM_HG];
   D3D12_SUBOBJECT_TO_EXPORTS_ASSOCIATION assoc;
   const struct d12p_pso_dxil *lib;
   ID3D12Device5 *dev5 = NULL;
   D3D12_STATE_OBJECT_DESC sod;
   HRESULT hr;
   unsigned n = 0u, i;

   *so = NULL;
   *stage = "container";
   lib = d12p_omm_dxil_find("omm_lib");
   if (!d12p_pso_container_ok(lib))
      return E_FAIL;

   memset(sub, 0, sizeof(sub));
   memset(&dxil, 0, sizeof(dxil));
   dxil.DXILLibrary.pShaderBytecode = lib->bytes;
   dxil.DXILLibrary.BytecodeLength = lib->size;
   dxil.NumExports = 0u;
   dxil.pExports = NULL;
   sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY;
   sub[n++].pDesc = &dxil;

   memset(hg, 0, sizeof(hg));
   for (i = 0u; i < D12P_OMM_HG; i++) {
      hg[i].HitGroupExport = d12p_omm_hg_names[i];
      hg[i].Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
      hg[i].AnyHitShaderImport = L"omm_ahit";
      hg[i].ClosestHitShaderImport = L"omm_chit";
      sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP;
      sub[n++].pDesc = &hg[i];
   }

   memset(&shader_cfg, 0, sizeof(shader_cfg));
   shader_cfg.MaxPayloadSizeInBytes = D12P_OMM_PAYLOAD_BYTES;
   shader_cfg.MaxAttributeSizeInBytes = D12P_OMM_ATTRIB_BYTES;
   sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
   sub[n++].pDesc = &shader_cfg;

   memset(&cfg1, 0, sizeof(cfg1));
   cfg1.MaxTraceRecursionDepth = D12P_OMM_DEPTH;
   cfg1.Flags = (D3D12_RAYTRACING_PIPELINE_FLAGS)D12P_OMM_PIPELINE_FLAG;
   sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG1;
   sub[n++].pDesc = &cfg1;

   memset(&grs_desc, 0, sizeof(grs_desc));
   grs_desc.pGlobalRootSignature = grs;
   sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
   sub[n++].pDesc = &grs_desc;

   memset(&lrs_desc, 0, sizeof(lrs_desc));
   lrs_desc.pLocalRootSignature = lrs;
   sub[n].Type = D3D12_STATE_SUBOBJECT_TYPE_LOCAL_ROOT_SIGNATURE;
   sub[n++].pDesc = &lrs_desc;
   d12p_omm_sub_assoc(&sub[n], &assoc, &sub[n - 1u], d12p_omm_hg_names, D12P_OMM_HG);
   n++;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D12Device5, (void **)&dev5);
   if (FAILED(hr) || dev5 == NULL)
      return SUCCEEDED(hr) ? E_NOINTERFACE : hr;
   memset(&sod, 0, sizeof(sod));
   sod.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
   sod.NumSubobjects = n;
   sod.pSubobjects = sub;
   *stage = "create";
   hr = dev5->lpVtbl->CreateStateObject(dev5, &sod, &IID_ID3D12StateObject, (void **)so);
   dev5->lpVtbl->Release(dev5);
   if (FAILED(hr) && *so != NULL) {
      (*so)->lpVtbl->Release(*so);
      *so = NULL;
   }
   return FAILED(hr) ? hr : S_OK;
}

/* 一套着色器表：光线生成 32 字节、未命中 32 字节、命中组 6×64 字节，各表起点 64 字节对齐 */
typedef struct D12P_OMM_TABLES {
   ID3D12Resource *res;
   UINT64 va;
   UINT64 off[3]; /* 光线生成、未命中、命中组 */
   UINT64 size[3];
   UINT64 bytes;
} D12P_OMM_TABLES;

static int
d12p_omm_tables_create(ID3D12Device *dev, D12P_RTAS_PASS *pass, ID3D12StateObjectProperties *props,
                       D12P_OMM_TABLES *t, char *why, size_t whysz)
{
   static const WCHAR *const rgen_name = L"omm_raygen";
   static const WCHAR *const miss_name = L"omm_miss";
   ID3D12Resource *stage = NULL;
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC rd;
   D3D12_RANGE rng = { 0, 0 }; /* 只写：CPU 不会读回 */
   unsigned char *p = NULL;
   UINT64 shift;
   HRESULT hr;
   unsigned i;

   memset(t, 0, sizeof(*t));
   t->size[0] = D12P_OMM_IDENT;
   t->size[1] = D12P_OMM_IDENT;
   t->size[2] = (UINT64)D12P_OMM_HG * D12P_OMM_HG_STRIDE;
   t->bytes = 3ull * D12P_OMM_TABLE_ALIGN + t->size[0] + t->size[1] + t->size[2];

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_DEFAULT;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   d12p_buffer_desc(&rd, t->bytes, D3D12_RESOURCE_FLAG_NONE);
   hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_COPY_DEST,
                                             NULL, &IID_ID3D12Resource, (void **)&t->res);
   if (FAILED(hr) || t->res == NULL) {
      snprintf(why, whysz, "step=table_buffer bytes=%llu hr=0x%08lx", (unsigned long long)t->bytes,
               (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   t->va = t->res->lpVtbl->GetGPUVirtualAddress(t->res);
   shift = ((UINT64)D12P_OMM_TABLE_ALIGN - (t->va & ((UINT64)D12P_OMM_TABLE_ALIGN - 1ull))) &
           ((UINT64)D12P_OMM_TABLE_ALIGN - 1ull);
   t->off[0] = shift;
   t->off[1] = d12p_rtp_align64(t->off[0] + t->size[0]);
   t->off[2] = d12p_rtp_align64(t->off[1] + t->size[1]);

   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_UPLOAD;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   d12p_buffer_desc(&rd, t->bytes, D3D12_RESOURCE_FLAG_NONE);
   hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd, D3D12_RESOURCE_STATE_GENERIC_READ,
                                             NULL, &IID_ID3D12Resource, (void **)&stage);
   if (FAILED(hr) || stage == NULL) {
      snprintf(why, whysz, "step=table_stage hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   hr = stage->lpVtbl->Map(stage, 0, &rng, (void **)&p);
   if (FAILED(hr) || p == NULL) {
      snprintf(why, whysz, "step=table_map hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      stage->lpVtbl->Release(stage);
      return 0;
   }
   memset(p, 0, (size_t)t->bytes);
   {
      const void *id = props->lpVtbl->GetShaderIdentifier(props, rgen_name);

      if (id == NULL) {
         snprintf(why, whysz, "step=identifier table=rgen");
         goto done;
      }
      memcpy(p + t->off[0], id, D12P_OMM_IDENT);
   }
   {
      const void *id = props->lpVtbl->GetShaderIdentifier(props, miss_name);

      if (id == NULL) {
         snprintf(why, whysz, "step=identifier table=miss");
         goto done;
      }
      memcpy(p + t->off[1], id, D12P_OMM_IDENT);
   }
   for (i = 0u; i < D12P_OMM_HG; i++) {
      const void *id = props->lpVtbl->GetShaderIdentifier(props, d12p_omm_hg_names[i]);

      if (id == NULL) {
         snprintf(why, whysz, "step=identifier table=hit%u", i);
         goto done;
      }
      memcpy(p + t->off[2] + (UINT64)i * D12P_OMM_HG_STRIDE, id, D12P_OMM_IDENT);
      memcpy(p + t->off[2] + (UINT64)i * D12P_OMM_HG_STRIDE + D12P_OMM_IDENT, &i, sizeof(unsigned));
   }
   stage->lpVtbl->Unmap(stage, 0, NULL);

   pass->base.list->lpVtbl->CopyBufferRegion(pass->base.list, t->res, 0ull, stage, 0ull, t->bytes);
   d12p_compute_transition(pass->base.list, t->res, D3D12_RESOURCE_STATE_COPY_DEST,
                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
   if (!d12p_rtas_pass_exec(dev, pass, why, whysz))
      goto done;
   stage->lpVtbl->Release(stage);
   return 1;

done:
   stage->lpVtbl->Unmap(stage, 0, NULL);
   stage->lpVtbl->Release(stage);
   return 0;
}

/* ---- 一次派发 --------------------------------------------------------------- */

typedef struct D12P_OMM_PIPE {
   ID3D12StateObject *so;
   ID3D12StateObjectProperties *props;
   D12P_RTAS_PASS pass;
   D12P_OMM_TABLES tbl;
} D12P_OMM_PIPE;

static int
d12p_omm_pipe_open(ID3D12Device *dev, ID3D12StateObject *so, D12P_OMM_PIPE *pipe, char *why, size_t whysz)
{
   HRESULT hr;

   memset(pipe, 0, sizeof(*pipe));
   pipe->so = so;
   hr = so->lpVtbl->QueryInterface(so, &IID_ID3D12StateObjectProperties, (void **)&pipe->props);
   if (FAILED(hr) || pipe->props == NULL) {
      snprintf(why, whysz, "step=properties hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      return 0;
   }
   if (!d12p_rtas_pass_create(dev, &pipe->pass, why, whysz))
      return 0;
   return d12p_omm_tables_create(dev, &pipe->pass, pipe->props, &pipe->tbl, why, whysz);
}

static void
d12p_omm_pipe_close(D12P_OMM_PIPE *pipe)
{
   if (pipe->tbl.res != NULL)
      pipe->tbl.res->lpVtbl->Release(pipe->tbl.res);
   d12p_rtas_pass_destroy(&pipe->pass);
   if (pipe->props != NULL)
      pipe->props->lpVtbl->Release(pipe->props);
   memset(pipe, 0, sizeof(*pipe));
}

/* 一次派发：建记录缓冲、回读缓冲与一张一槽的描述符堆，设全局根参数、绑光追管线、
 * DispatchRays 64×1×1，随后读回全部记录。 */
static int
d12p_omm_launch(ID3D12Device *dev, ID3D12RootSignature *grs, D12P_OMM_PIPE *pipe, UINT64 tlas, unsigned flags,
                unsigned *rec, char *why, size_t whysz)
{
   ID3D12Resource *rbuf = NULL, *rback = NULL;
   ID3D12DescriptorHeap *heap = NULL;
   D3D12_DISPATCH_RAYS_DESC desc;
   D3D12_UNORDERED_ACCESS_VIEW_DESC uav;
   D3D12_CPU_DESCRIPTOR_HANDLE cpu;
   D3D12_GPU_DESCRIPTOR_HANDLE gpu;
   void *mapped = NULL;
   HRESULT map_hr = E_FAIL;
   HRESULT hr;
   int ok = 0;

   if (!d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_rec", D12P_OMM_REC_BYTES, &rbuf, why, whysz))
      return 0;
   hr = d12p_buffer_create(dev, D3D12_HEAP_TYPE_READBACK, D12P_OMM_REC_BYTES, D3D12_RESOURCE_FLAG_NONE, &rback);
   if (FAILED(hr) || rback == NULL) {
      snprintf(why, whysz, "step=readback hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      goto done;
   }
   hr = d12p_bind_create(dev, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE,
                         &heap);
   if (FAILED(hr) || heap == NULL) {
      snprintf(why, whysz, "step=heap hr=0x%08lx", (unsigned long)(FAILED(hr) ? hr : E_FAIL));
      heap = NULL;
      goto done;
   }
   heap->lpVtbl->GetCPUDescriptorHandleForHeapStart(heap, &cpu);
   heap->lpVtbl->GetGPUDescriptorHandleForHeapStart(heap, &gpu);
   memset(&uav, 0, sizeof(uav));
   uav.Format = DXGI_FORMAT_UNKNOWN;
   uav.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
   uav.Buffer.FirstElement = 0;
   uav.Buffer.NumElements = D12P_OMM_REC_BYTES / 4u;
   uav.Buffer.StructureByteStride = 4u; /* RWStructuredBuffer<uint> */
   dev->lpVtbl->CreateUnorderedAccessView(dev, rbuf, NULL, &uav, cpu);

   memset(&desc, 0, sizeof(desc));
   desc.RayGenerationShaderRecord.StartAddress = pipe->tbl.va + pipe->tbl.off[0];
   desc.RayGenerationShaderRecord.SizeInBytes = pipe->tbl.size[0];
   desc.MissShaderTable.StartAddress = pipe->tbl.va + pipe->tbl.off[1];
   desc.MissShaderTable.SizeInBytes = pipe->tbl.size[1];
   desc.MissShaderTable.StrideInBytes = D12P_OMM_IDENT;
   desc.HitGroupTable.StartAddress = pipe->tbl.va + pipe->tbl.off[2];
   desc.HitGroupTable.SizeInBytes = pipe->tbl.size[2];
   desc.HitGroupTable.StrideInBytes = D12P_OMM_HG_STRIDE;
   desc.Width = D12P_OMM_RAYS;
   desc.Height = 1u;
   desc.Depth = 1u;

   hr = pipe->pass.base.alloc->lpVtbl->Reset(pipe->pass.base.alloc);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=allocator_reset hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   hr = pipe->pass.list4->lpVtbl->Reset(pipe->pass.list4, pipe->pass.base.alloc, NULL);
   if (FAILED(hr)) {
      snprintf(why, whysz, "step=list_reset hr=0x%08lx", (unsigned long)hr);
      goto done;
   }
   pipe->pass.base.list->lpVtbl->SetComputeRootSignature(pipe->pass.base.list, grs);
   pipe->pass.base.list->lpVtbl->SetDescriptorHeaps(pipe->pass.base.list, 1, &heap);
   {
      float tmax = 100.0f;
      UINT tmax_bits;
      unsigned mask = 0xffu;

      memcpy(&tmax_bits, &tmax, sizeof(tmax_bits));
      pipe->pass.base.list->lpVtbl->SetComputeRoot32BitConstant(pipe->pass.base.list, 0u, tmax_bits, 0u);
      pipe->pass.base.list->lpVtbl->SetComputeRoot32BitConstant(pipe->pass.base.list, 0u, mask, 1u);
      pipe->pass.base.list->lpVtbl->SetComputeRoot32BitConstant(pipe->pass.base.list, 0u, flags, 2u);
   }
   pipe->pass.base.list->lpVtbl->SetComputeRootShaderResourceView(pipe->pass.base.list, 1u, tlas);
   pipe->pass.base.list->lpVtbl->SetComputeRootDescriptorTable(pipe->pass.base.list, 2u, gpu);
   pipe->pass.list4->lpVtbl->SetPipelineState1(pipe->pass.list4, pipe->so);
   pipe->pass.list4->lpVtbl->DispatchRays(pipe->pass.list4, &desc);
   d12p_compute_transition(pipe->pass.base.list, rbuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                           D3D12_RESOURCE_STATE_COPY_SOURCE);
   pipe->pass.base.list->lpVtbl->CopyBufferRegion(pipe->pass.base.list, rback, 0ull, rbuf, 0ull, D12P_OMM_REC_BYTES);
   if (!d12p_rtas_pass_exec(dev, &pipe->pass, why, whysz))
      goto done;

   mapped = d12p_rtas_map(rback, D12P_OMM_REC_BYTES, &map_hr);
   if (mapped == NULL) {
      snprintf(why, whysz, "step=map_rec hr=0x%08lx", (unsigned long)map_hr);
      goto done;
   }
   memcpy(rec, mapped, (size_t)D12P_OMM_REC_BYTES);
   d12p_rtas_unmap(rback);
   ok = 1;

done:
   if (heap != NULL)
      heap->lpVtbl->Release(heap);
   if (rback != NULL)
      rback->lpVtbl->Release(rback);
   if (rbuf != NULL)
      rbuf->lpVtbl->Release(rbuf);
   return ok;
}

/* ---- 期望值 ---------------------------------------------------------------- */

/* 一条光线的期望：几何号（D12P_OMM_GEOM_MISS 表示不命中）、任意命中次数、记录的 t 位型、
 * 实例自定义号与实例号。t 是精确算术下的命中距离（挡板 2.0、其余三角形 1.0），读取时按
 * D12P_OMM_T_ULP 的容差比，不要求位型相同。按期望值第 3 条的分类表逐格算：
 *   OMM 状态 → 两态折算（光线 0x400 或实例 0x10）→ FORCE_OPAQUE / FORCE_NON_OPAQUE。 */
static void
d12p_omm_expect(unsigned ray, unsigned flags, unsigned *geom, unsigned *any, unsigned *t_bits, unsigned *inst_id,
                unsigned *inst_index)
{
   unsigned inst = 0u, state, hit_geom;

   *geom = D12P_OMM_GEOM_MISS;
   *any = 0u;
   *t_bits = 0u;
   *inst_id = 0u;
   *inst_index = 0u;
   if (ray >= 52u)
      return;

   if (ray < 48u) {
      inst = ray / 16u;
      *inst_id = 20u + inst;
      *inst_index = inst;
      if (inst == 2u) {
         /* 关闭 OMM 的实例：几何 0 不带 OPAQUE，回落到几何的不透明位 */
         *geom = 0u;
         *t_bits = 0x3f800000u;
         *any = ((flags & D12P_OMM_RAY_FORCE_OPAQUE) != 0u) ? 0u : 1u;
         return;
      }
      state = (ray % 16u) % 4u; /* 十六个微三角形按编号循环取四种状态 */
      if (inst == 1u || (flags & D12P_OMM_RAY_FORCE_2STATE) != 0u) {
         if (state == 2u)
            state = 0u;
         else if (state == 3u)
            state = 1u;
      }
      hit_geom = 0u;
   } else if (ray < 51u) {
      const unsigned k = ray - 48u;

      /* 特殊下标 −1 透明、−2 不透明、−3 未知透明，三角形都在实例 0 的底层结构里 */
      *inst_id = 20u;
      *inst_index = 0u;
      state = (k == 0u) ? 0u : (k == 1u) ? 1u : 2u;
      if ((flags & D12P_OMM_RAY_FORCE_2STATE) != 0u && state == 2u)
         state = 0u;
      hit_geom = 2u + k;
   } else {
      *inst_id = 20u;
      *inst_index = 0u;
      state = 1u; /* 1 号几何：细分级 0 的两态微贴图，不透明 */
      hit_geom = 1u;
   }

   if (state == 0u) {
      /* 透明：忽略这次命中，继续遍历，最终命中挡板（z=1，t=2）。挡板几何是不透明的，
       * 但 FORCE_NON_OPAQUE 光线标志对它同样生效，会调一次任意命中 */
      *geom = D12P_OMM_GEOM_BLOCKER;
      *t_bits = 0x40000000u;
      *any = ((flags & D12P_OMM_RAY_FORCE_NON_OPAQUE) != 0u) ? 1u : 0u;
      return;
   }
   *geom = hit_geom;
   *t_bits = 0x3f800000u;
   if (state >= 2u) {
      /* 未知：没有 FORCE_OPAQUE 时调任意命中（本测试的任意命中一律确认） */
      *any = ((flags & D12P_OMM_RAY_FORCE_OPAQUE) != 0u) ? 0u : 1u;
      return;
   }
   /* 不透明：FORCE_NON_OPAQUE 让它调一次任意命中 */
   *any = ((flags & D12P_OMM_RAY_FORCE_NON_OPAQUE) != 0u) ? 1u : 0u;
}

/* 核对一遍记录；mismatches 写不符的条数，first 写第一条不符的光线号，max_ulp 写命中距离与
 * 期望的最大 ULP 距离（读数，超容差的光线才算不符），checksum 写全部记录逐字相加的结果
 * （只作读数）。命中距离按 D12P_OMM_T_ULP 的容差比，不比位型。 */
static unsigned
d12p_omm_judge(const unsigned *rec, unsigned flags, unsigned *checksum, unsigned *first, unsigned long long *max_ulp,
               char *why, size_t whysz)
{
   unsigned mismatches = 0u, ray, sum = 0u;

   *first = D12P_OMM_RAYS;
   *max_ulp = 0ull;
   if (why != NULL && whysz != 0u)
      why[0] = '\0';
   for (ray = 0u; ray < D12P_OMM_RAYS; ray++) {
      const unsigned *r = rec + ray * D12P_OMM_REC;
      unsigned geom, any, t_bits, id, idx, k;
      unsigned long long t_ulp = 0ull;
      int bad = 0;

      for (k = 0u; k < D12P_OMM_REC; k++)
         sum += r[k];
      d12p_omm_expect(ray, flags, &geom, &any, &t_bits, &id, &idx);
      if (geom == D12P_OMM_GEOM_MISS) {
         for (k = 0u; k < D12P_OMM_REC; k++) {
            if (r[k] != 0u) {
               bad = 1;
               break;
            }
         }
      } else {
         /* 命中距离按 ULP 比（见 D12P_OMM_T_ULP 的说明）：位型换成离开 +0.0 的阶数后取差，
          * -input 组的 d12p_input_f32_ulp 就是这一算法，沿用同一份。 */
         t_ulp = d12p_input_f32_ulp(r[5], t_bits);
         if (t_ulp > *max_ulp)
            *max_ulp = t_ulp;
         if (r[0] != 1u || r[1] != id || r[2] != idx || r[3] != 0u || r[4] != geom || t_ulp > D12P_OMM_T_ULP ||
             r[7] != any)
            bad = 1;
         /* 命中种类：三角形只有正面与背面两种取值，两种都收 */
         if (r[6] != 254u && r[6] != 255u)
            bad = 1;
      }
      if (bad) {
         if (mismatches == 0u && why != NULL && whysz != 0u) {
            (void)snprintf(why, whysz,
                           "ray=%u flags=0x%03x got=st%u id%u i%u p%u g%u t0x%08x k%u a%u want=st%u id%u i%u g%u "
                           "t0x%08x a%u t_ulp=%llu",
                           ray, flags, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                           (geom == D12P_OMM_GEOM_MISS) ? 0u : 1u, id, idx, geom, t_bits, any, t_ulp);
         }
         if (mismatches == 0u)
            *first = ray;
         mismatches++;
      }
   }
   *checksum = sum;
   return mismatches;
}

/* ---- 子测试 ---------------------------------------------------------------- */

/* 层级与最高着色器模型。返回层级（查询失败时为 0），*out_ok 表示两项查询都成功 */
static UINT
d12p_omm_caps_probe(unsigned idx, ID3D12Device *dev, int *out_ok, char *why, size_t whysz)
{
   D3D12_FEATURE_DATA_D3D12_OPTIONS5 opt5;
   unsigned max_sm = 0u, requested_sm = 0u;
   HRESULT opt5_hr, sm_hr;
   UINT tier = 0u;
   int ok = 1;

   d12p_omm_wd_mark(idx, "omm_caps", "check_feature_support");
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
   printf("%s a%u test=omm_caps tier=%u max_sm=0x%x opt5_hr=0x%08lx removed=0x%08lx sdk=%s\n", D12P_OMM_TAG, idx,
          tier, max_sm, (unsigned long)opt5_hr, (unsigned long)dev->lpVtbl->GetDeviceRemovedReason(dev),
          D12P_SDK_EXPORT_TEXT);
   *out_ok = ok;
   return tier;
}

/* 判定一项：层级 1.2 的设备上两种运行时都判；系统运行时一遍在 API 一层失败时只记读数并
 * SKIP（判据以 Agility 一遍为准），Agility 一遍照常判失败。 */
static void
d12p_omm_finish(const char *name, unsigned idx, int ok, const char *step, const char *why)
{
#ifdef D12P_AGILITY
   (void)idx;
   (void)step;
   d12p_test(name, ok, why);
#else
   if (ok) {
      d12p_test(name, 1, "");
   } else {
      char reason[64];

      printf("%s a%u test=%s detail=%s\n", D12P_OMM_TAG, idx, name, why);
      snprintf(reason, sizeof(reason), "system_runtime_%s", step);
      d12p_test_skip(name, idx, reason);
   }
#endif
}

/* OMM 数组的预建、构建、当前大小与压缩拷贝 */
static void
d12p_omm_array_test(unsigned idx, ID3D12Device *dev)
{
   D12P_OMM_ARRAY a;
   D12P_RTAS_PASS pass;
   ID3D12Resource *copy = NULL, *pb = NULL, *rb = NULL;
   D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_DESC info;
   void *p = NULL;
   HRESULT map_hr = E_FAIL;
   char why[192] = "";
   UINT64 copy_current = 0ull;
   int ok = 1;

   memset(&a, 0, sizeof(a));
   memset(&pass, 0, sizeof(pass));
   d12p_omm_wd_mark(idx, "omm_array", "build");
   if (!d12p_omm_array_create(dev, &a, why, sizeof(why))) {
      if (why[0] == 0)
         (void)snprintf(why, sizeof(why), "step=build");
      d12p_omm_finish("omm_array", idx, 0, "array", why);
      d12p_omm_array_destroy(&a);
      return;
   }
   printf("%s a%u test=omm_array result=%llu scratch=%llu current=%llu\n", D12P_OMM_TAG, idx,
          (unsigned long long)a.pb.ResultDataMaxSizeInBytes, (unsigned long long)a.pb.ScratchDataSizeInBytes,
          (unsigned long long)a.current);
   if (a.current > a.pb.ResultDataMaxSizeInBytes) {
      (void)snprintf(why, sizeof(why), "current=%llu max=%llu", (unsigned long long)a.current,
                     (unsigned long long)a.pb.ResultDataMaxSizeInBytes);
      ok = 0;
   }

   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_AS, "omm_copy", d12p_rtas_align256(a.current), &copy, why,
                                sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_UAV, "omm_copy_pb", 8ull, &pb, why, sizeof(why)))
      ok = 0;
   if (ok && !d12p_rtas_buf_new(dev, D12P_RTAS_BUF_READBACK, "omm_copy_rb", 8ull, &rb, why, sizeof(why)))
      ok = 0;
   if (ok) {
      d12p_omm_wd_mark(idx, "omm_array", "compact_copy");
      if (!d12p_rtas_pass_create(dev, &pass, why, sizeof(why)))
         ok = 0;
      else {
         pass.list4->lpVtbl->CopyRaytracingAccelerationStructure(
             pass.list4, copy->lpVtbl->GetGPUVirtualAddress(copy),
             a.array->lpVtbl->GetGPUVirtualAddress(a.array),
             D3D12_RAYTRACING_ACCELERATION_STRUCTURE_COPY_MODE_COMPACT);
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         memset(&info, 0, sizeof(info));
         info.DestBuffer = pb->lpVtbl->GetGPUVirtualAddress(pb);
         info.InfoType = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_POSTBUILD_INFO_CURRENT_SIZE;
         {
            UINT64 src = copy->lpVtbl->GetGPUVirtualAddress(copy);

            pass.list4->lpVtbl->EmitRaytracingAccelerationStructurePostbuildInfo(pass.list4, &info, 1u, &src);
         }
         d12p_rtas_uav_barrier(pass.base.list, NULL);
         d12p_rtas_copy_out(&pass, pb, 8ull, rb, 0ull, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
         if (!d12p_rtas_pass_exec(dev, &pass, why, sizeof(why)))
            ok = 0;
         d12p_rtas_pass_destroy(&pass);
      }
   }
   if (ok) {
      p = d12p_rtas_map(rb, 8ull, &map_hr);
      if (p == NULL) {
         (void)snprintf(why, sizeof(why), "step=map_copy_current hr=0x%08lx", (unsigned long)map_hr);
         ok = 0;
      } else {
         copy_current = *(const UINT64 *)p;
         d12p_rtas_unmap(rb);
      }
   }
   if (ok && copy_current != a.current) {
      (void)snprintf(why, sizeof(why), "copy_current=%llu current=%llu", (unsigned long long)copy_current,
                     (unsigned long long)a.current);
      ok = 0;
   }
   if (ok)
      printf("%s a%u test=omm_array copy_current=%llu copy=buffers\n", D12P_OMM_TAG, idx,
             (unsigned long long)copy_current);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (pb != NULL)
      pb->lpVtbl->Release(pb);
   if (copy != NULL)
      copy->lpVtbl->Release(copy);
   d12p_omm_array_destroy(&a);
   d12p_omm_finish("omm_array", idx, ok, "array", why);
}

/* 完整场景、状态对象（管线标志 0x400）与四遍派发 */
static void
d12p_omm_scene_test(unsigned idx, ID3D12Device *dev)
{
   static unsigned rec[D12P_OMM_RAYS * D12P_OMM_REC];
   static const unsigned pass_flags[D12P_OMM_PASSES] = {
      0u, D12P_OMM_RAY_FORCE_2STATE, D12P_OMM_RAY_FORCE_OPAQUE, D12P_OMM_RAY_FORCE_NON_OPAQUE,
   };
   static const char *const pass_names[D12P_OMM_PASSES] = { "none", "2state", "force_opaque", "force_non_opaque" };
   D12P_OMM_SCENE scene;
   D12P_OMM_PIPE pipe;
   ID3D12RootSignature *grs = NULL, *lrs = NULL;
   ID3D12StateObject *so = NULL;
   const char *stage = "container";
   const char *fail_step = "scene";
   char why[192] = "";
   unsigned checksum = 0u, first = 0u, total = 0u;
   unsigned long long max_ulp = 0ull;
   unsigned i;
   unsigned long long t0, t_build;
   int ok = 1;

   memset(&scene, 0, sizeof(scene));
   memset(&pipe, 0, sizeof(pipe));
   d12p_omm_wd_mark(idx, "omm_scene", "scene_create");
   if (!d12p_omm_scene_create(dev, &scene, why, sizeof(why))) {
      if (why[0] == 0)
         (void)snprintf(why, sizeof(why), "step=scene_create");
      d12p_omm_finish("omm_scene", idx, 0, "scene", why);
      d12p_omm_scene_destroy(&scene);
      return;
   }
   printf("%s a%u test=omm_scene blas=%llu blas_scratch=%llu tlas=%llu omm_current=%llu\n", D12P_OMM_TAG, idx,
          (unsigned long long)scene.pb[0].ResultDataMaxSizeInBytes,
          (unsigned long long)scene.pb[0].ScratchDataSizeInBytes,
          (unsigned long long)scene.pb[1].ResultDataMaxSizeInBytes, (unsigned long long)scene.omm.current);

   d12p_omm_wd_mark(idx, "omm_scene", "root_signatures");
   if (FAILED(d12p_omm_rs_create(dev, &grs)) || grs == NULL) {
      (void)snprintf(why, sizeof(why), "step=global_rs");
      fail_step = "global_rs";
      ok = 0;
   }
   if (ok && (FAILED(d12p_omm_local_rs_create(dev, &lrs)) || lrs == NULL)) {
      (void)snprintf(why, sizeof(why), "step=local_rs");
      fail_step = "local_rs";
      ok = 0;
   }
   if (ok) {
      d12p_omm_wd_mark(idx, "omm_scene", "state_object");
      t0 = d12p_ticks();
      if (FAILED(d12p_omm_so_create(dev, grs, lrs, &so, &stage)) || so == NULL) {
         (void)snprintf(why, sizeof(why), "stage=%s", stage);
         fail_step = "state_object";
         ok = 0;
      } else {
         t_build = d12p_us_since(t0) / 1000ull;
         printf("%s a%u test=omm_scene so=built ms=%llu pipeline_flags=0x%03x\n", D12P_OMM_TAG, idx, t_build,
                D12P_OMM_PIPELINE_FLAG);
      }
   }
   if (ok && !d12p_omm_pipe_open(dev, so, &pipe, why, sizeof(why))) {
      fail_step = "pipe";
      ok = 0;
   }

   for (i = 0u; ok && i < D12P_OMM_PASSES; i++) {
      d12p_omm_wd_mark(idx, "omm_scene", pass_names[i]);
      if (!d12p_omm_launch(dev, grs, &pipe, scene.as[1]->lpVtbl->GetGPUVirtualAddress(scene.as[1]),
                           pass_flags[i], rec, why, sizeof(why))) {
         fail_step = "dispatch";
         ok = 0;
         break;
      }
      checksum = 0u;
      first = D12P_OMM_RAYS;
      max_ulp = 0ull;
      total = d12p_omm_judge(rec, pass_flags[i], &checksum, &first, &max_ulp, why, sizeof(why));
      printf("%s a%u test=omm_scene pass=%s flags=0x%03x mismatches=%u first=%u max_ulp=%llu checksum=%u\n",
             D12P_OMM_TAG, idx, pass_names[i], pass_flags[i], total, first, max_ulp, checksum);
      if (total != 0u) {
         fail_step = pass_names[i];
         ok = 0;
      }
   }

   d12p_omm_pipe_close(&pipe);
   if (so != NULL)
      so->lpVtbl->Release(so);
   if (lrs != NULL)
      lrs->lpVtbl->Release(lrs);
   if (grs != NULL)
      grs->lpVtbl->Release(grs);
   d12p_omm_scene_destroy(&scene);
   d12p_omm_finish("omm_scene", idx, ok, fail_step, why);
}

/* ---- 组表与运行器 ---------------------------------------------------------- */

static const D12P_SUBTEST d12p_omm_tests[] = {
   { "omm_caps", NULL, NULL },
   { "omm_array", d12p_omm_array_test, NULL },
   { "omm_scene", d12p_omm_scene_test, NULL },
};

static const D12P_GROUP d12p_omm_group = {
   d12p_omm_tests, (unsigned)(sizeof(d12p_omm_tests) / sizeof(d12p_omm_tests[0])), NULL,
};

/* 运行 -omm 组：每个目标适配器按 11_0 建设备并启动看门狗，先判 omm_caps，层级低于 1.2
 * （值 12）时其余两项 SKIP reason=raytracing_tier_<值>。 */
static int
d12p_omm_run_group(PfnD3D12CreateDevice create12, const D12P_GROUP *group)
{
   D12P_OMM_WD wd;
   const int wd_ok = d12p_omm_wd_start(&wd);
   int ran = 0;

   if (!wd_ok) {
      printf("%s WATCHDOG_INIT_FAILED\n", D12P_OMM_TAG);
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
      d12p_omm_wd_mark(idx, "create", "device_11_0");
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
      d12p_debug_drain(dev);
      if (d12p_caps_core_only(&ctx.caps)) {
         for (unsigned t = 0; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, "core_level");
         dev->lpVtbl->Release(dev);
         continue;
      }

      tier = d12p_omm_caps_probe(idx, dev, &caps_ok, why, sizeof(why));
      d12p_test(group->tests[0].name, caps_ok, caps_ok ? "" : why);
      d12p_debug_drain(dev);
      prev = group->tests[0].name;
      if (!caps_ok) {
         for (unsigned t = 1u; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, "options5");
         dev->lpVtbl->Release(dev);
         continue;
      }
      if (tier < (unsigned)D3D12_RAYTRACING_TIER_1_2) {
         snprintf(reason, sizeof(reason), "raytracing_tier_%u", tier);
         for (unsigned t = 1u; t < group->n; t++)
            d12p_test_skip(group->tests[t].name, idx, reason);
         dev->lpVtbl->Release(dev);
         continue;
      }

      ran = 1;
      for (unsigned t = 1u; t < group->n; t++) {
         const D12P_SUBTEST *st = &group->tests[t];

         d12p_omm_wd_mark(idx, st->name, "ensure_device");
         if (!d12p_gfx_ensure_device(create12, idx, &ctx, &dev, prev, st->name))
            continue;
         if (st->run_ctx != NULL)
            st->run_ctx(idx, dev, &ctx);
         else
            st->run(idx, dev);
         d12p_debug_drain(dev);
         prev = st->name;
      }
      if (dev != NULL) {
         const HRESULT removed = dev->lpVtbl->GetDeviceRemovedReason(dev);

         if (removed != S_OK)
            printf("D12P-DEV a%u device removed by %s reason=0x%08lx\n", idx, prev, (unsigned long)removed);
         dev->lpVtbl->Release(dev);
      }
   }

   d12p_omm_wd_stop(&wd);
   return ran;
}

#endif /* D12PROBE_OMM_H */
