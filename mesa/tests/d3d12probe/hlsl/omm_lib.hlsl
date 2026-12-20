// gpu-win/mesa/tests/d3d12probe/hlsl/omm_lib.hlsl：d3d12probe 的 -omm 组使用的光线追踪库
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-ADV-RT
//
// 一个库导出四个着色器，由 dxc 按 lib_6_3 编成一个 DXIL 库（容器全文），探针把整段交给状态
// 对象的 DXIL_LIBRARY 子对象（NumExports 为 0，库里的函数全部成为导出）：
//   omm_raygen        光线生成：按 DispatchRaysIndex().x 选一条光线，把载荷的八个双字写进记录
//   omm_miss          未命中（记录的状态写 0）
//   omm_ahit          任意命中：把载荷第 8 个字的调用计数加一，随后确认命中
//   omm_chit          最近命中：把命中信息写进载荷，几何号取自局部根常量给出的标签
//
// 场景（与 vkray 的 -omm 组同一份，见 d3d12probe_omm.h 的文件头）：一个底层结构六份几何，
// 几何 0 与 1 各一个三角形并链接到 OMM 数组的两项（0 号是细分级 2 的四态微贴图、1 号是
// 细分级 0 的两态微贴图），几何 2～4 各一个三角形用特殊下标 −1、−2、−3，几何 5 是两个大的
// 不透明挡板三角形（在 z=1，微贴图三角形在 z=0）。三个实例指向同一个底层结构：实例 0 标志
// 全 0，实例 1 带 FORCE_OPACITY_MICROMAP_2_STATE，实例 2 带 DISABLE_OPACITY_MICROMAPS，
// 平移分别是 x=0、40、80。光线从 z=−1 沿 +z 发出。
//
// 光线（64 条，DispatchRays 64×1×1）：
//   0～15   实例 0 的微贴图三角形，第 i 条的光线穿过细分级 2 的第 i 个微三角形的质心；
//   16～31  实例 1 的同一批质心（实例标志强制两态）；
//   32～47  实例 2 的同一批质心（实例标志关闭微贴图，按几何的不透明位判）；
//   48～50  实例 0 的特殊下标三角形（−1、−2、−3），光线穿过三角形质心；
//   51      实例 0 的 1 号几何（细分级 0 的两态微贴图），光线穿过三角形质心；
//   52～63  起点在 (100,100,−1)，不命中任何东西（记录状态 0）。
//
// 十六个质心的重心坐标取自工作流的期望值第 1 条：u 是顶点 1 的权重、v 是顶点 2 的权重，
// 三角形的三个顶点是 (0,0,0)、(1,0,0)、(0,1,0)，因此物体空间的 xy 就是 (u,v)。微贴图的
// 状态按编号循环取透明、不透明、未知透明、未知不透明（i%4），数据按 LSB 在前打包。
//
// 绑定点：全局根签名三个参数，0 号是 32 位根常量 b0（tmax、实例掩码、光线标志），1 号是
// 根 SRV t2（加速结构），2 号是描述符表的 u0 一项（记录缓冲）。局部根签名只有一个参数：
// b1 空间 0 的一个根常量，六个命中组从各自的着色器记录里读到几何号标签（0～5）。
//
// 载荷是八个 uint（记录），命中属性 8 字节。记录的第 8 个字是任意命中着色器的调用计数，
// 由任意命中在载荷上累加；没有命中时留下光线生成写的 0。
//
// 重新生成（在本目录运行，dxc 取 Windows SDK 自带的那份）：
//   pwsh -NoProfile -File ..\gen-pso-dxil.ps1 -Dxc <dxc.exe> -HlslDir hlsl -Set omm
// 生成的头 d3d12probe_omm_dxil.h 由 d3d12probe_omm.h 包含。
//
// 本库不绘制：不开窗口，所有取值写进存储缓冲由探针读回比对。

#ifndef OMM_LIB_HLSL
#define OMM_LIB_HLSL

/* 记录的 uint 个数，与探针的 D12P_OMM_REC 相同 */
#define OMM_REC 8

/* 载荷：八个 uint 的记录，各着色器逐字段对应 */
struct OmmPayload {
   uint rec[OMM_REC];
};

/* 全局根签名：0 号根常量 b0（12 字节，三个双字） */
cbuffer OmmParams : register(b0, space0) {
   float g_tmax; /* 光线的 tmax */
   uint g_mask;  /* 实例掩码 */
   uint g_flags; /* 光线标志 */
};

/* 局部根签名：b1 空间 0 的一个根常量，命中组的着色器记录在标识之后存几何号 */
cbuffer OmmLocal : register(b1, space0) {
   uint g_geom; /* 命中组的几何号 */
};

/* 全局根签名：1 号根 SRV t2（加速结构）与 2 号描述符表的 u0（记录缓冲） */
RaytracingAccelerationStructure g_tlas : register(t2, space0);
RWStructuredBuffer<uint> g_record : register(u0, space0);

/* 细分级 2 的十六个微三角形质心，u 是顶点 1 的权重、v 是顶点 2 的权重（期望值第 1 条） */
static const float2 k_centroid[16] = {
   float2(1.0f / 12.0f, 1.0f / 12.0f), float2(1.0f / 6.0f, 1.0f / 6.0f),
   float2(1.0f / 3.0f, 1.0f / 12.0f),  float2(1.0f / 12.0f, 1.0f / 3.0f),
   float2(1.0f / 6.0f, 5.0f / 12.0f),  float2(1.0f / 3.0f, 1.0f / 3.0f),
   float2(5.0f / 12.0f, 5.0f / 12.0f), float2(5.0f / 12.0f, 1.0f / 6.0f),
   float2(7.0f / 12.0f, 1.0f / 12.0f), float2(2.0f / 3.0f, 1.0f / 6.0f),
   float2(5.0f / 6.0f, 1.0f / 12.0f),  float2(7.0f / 12.0f, 1.0f / 3.0f),
   float2(1.0f / 3.0f, 7.0f / 12.0f),  float2(1.0f / 6.0f, 2.0f / 3.0f),
   float2(1.0f / 12.0f, 7.0f / 12.0f), float2(1.0f / 12.0f, 5.0f / 6.0f),
};

[shader("raygeneration")]
void omm_raygen()
{
   const uint ray = DispatchRaysIndex().x;
   float2 origin = float2(100.0f, 100.0f); /* 52 号之后：什么都不命中 */

   if (ray < 48u) {
      /* 三个实例的微贴图三角形：0 号在原处，1、2 号依次平移 +40、+80 */
      const uint inst = ray / 16u;
      const float2 bary = k_centroid[ray % 16u];
      origin = bary + float2(40.0f * float(inst), 0.0f);
   } else if (ray < 51u) {
      /* 特殊下标的三个三角形：物体空间 x 从 4 起，每个隔 2 */
      origin = float2(4.0f + 2.0f * float(ray - 48u) + 1.0f / 3.0f, 1.0f / 3.0f);
   } else if (ray == 51u) {
      /* 1 号几何（细分级 0 的两态微贴图）的三角形质心 */
      origin = float2(2.0f + 1.0f / 3.0f, 1.0f / 3.0f);
   }

   OmmPayload payload;
   for (uint k = 0u; k < OMM_REC; k++)
      payload.rec[k] = 0u;
   payload.rec[0] = 0xffffffffu;

   RayDesc r;
   r.Origin = float3(origin, -1.0f);
   r.Direction = float3(0.0f, 0.0f, 1.0f);
   r.TMin = 0.001f;
   r.TMax = g_tmax;

   /* 命中组下标 = 实例贡献（0）+ 光线生成贡献（0）+ 几何号乘数（1）× 几何号 */
   TraceRay(g_tlas, g_flags, g_mask, 0u, 1u, 0u, r, payload);

   const uint base = ray * OMM_REC;
   for (uint j = 0u; j < OMM_REC; j++)
      g_record[base + j] = payload.rec[j];
}

[shader("miss")]
void omm_miss(inout OmmPayload payload)
{
   /* 未命中：状态写 0，其余字段保持光线生成写的 0 */
   payload.rec[0] = 0u;
}

[shader("anyhit")]
void omm_ahit(inout OmmPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   /* 计数一次调用，随后确认命中（探针只判调用次数与最终命中，不按编号接受或忽略） */
   payload.rec[7] = payload.rec[7] + 1u;
}

[shader("closesthit")]
void omm_chit(inout OmmPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   uint rec[OMM_REC];

   rec[0] = 1u;
   rec[1] = InstanceID();
   rec[2] = InstanceIndex();
   rec[3] = PrimitiveIndex();
   rec[4] = g_geom; /* 着色器模型 6.3 没有 GeometryIndex()，几何号由命中组的标签给出 */
   rec[5] = asuint(RayTCurrent());
   rec[6] = HitKind();
   rec[7] = payload.rec[7]; /* 任意命中的调用次数 */

   for (uint j = 0u; j < OMM_REC; j++)
      payload.rec[j] = rec[j];
}

#endif /* OMM_LIB_HLSL */
