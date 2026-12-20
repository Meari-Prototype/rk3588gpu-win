// gpu-win/mesa/tests/d3d12probe/hlsl/rtp_lib.hlsl
// d3d12probe 的 -rtp 组使用的光线追踪库
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 一个库导出十一个着色器，由 dxc 按 lib_6_3 编成一个 DXIL 库（容器全文），探针把整段交给
// 状态对象的 DXIL_LIBRARY 子对象（NumExports 为 0，库里的函数全部成为导出）。同一份源码另按
// lib_6_5 编一份，编译时定义 RTP_TIER11（见文件末尾"层级 1.1 的变体"一段）：
//   rtp_raygen        光线生成
//   rtp_miss0         0 号未命中（主光线没有命中）
//   rtp_miss1         1 号未命中（命中组 HG0 里发出的第二条光线没有命中）
//   rtp_hg0_chit      命中组 HG0 的最近命中（三角形，不透明）
//   rtp_hg0_flat_chit 单体变体用的最近命中：不发第二条光线、不调可调用着色器
//   rtp_hg1_ahit      命中组 HG1 的任意命中（三角形，非不透明）
//   rtp_hg1_chit      命中组 HG1 的最近命中
//   rtp_hg2_isec      命中组 HG2 的相交（程序化 AABB）
//   rtp_hg2_chit      命中组 HG2 的最近命中
//   rtp_call          可调用
//   rtp_local_raygen  局部根参数变体的光线生成：四个局部根参数各读出一个值写进存储缓冲
//
// 场景与 -rq 组、Vulkan 探针 vkray 的 rtp 组同一份：16×16 的网格，第 j*16+i 条光线的起点是
// ((i+0.3)*0.25, (j+0.3)*0.25, 0)，方向 (0,0,1)，tmin 0.001；光线标志、实例掩码与 tmax 取全局
// 根常量，九遍各不相同。底层结构 0 的两个三角形在物体空间张成 z=0 平面上的单位正方形，几何 0
// 不透明、几何 1 非不透明；底层结构 1 是一个物体空间 (0.25,0.25,-0.25)～(0.75,0.75,0.25) 的 AABB。
//
// 记录是 8 个 uint：状态（0 未命中、1 三角形、2 程序化、0xffffffff 光线生成写的初值），实例
// 自定义号，实例号，图元号，几何号，asuint(命中 t)，命中种类与着色器记录里的标签（标签写在
// bit 8..15），第 7 个字（HG0 为可调用输出与第二条光线命中的实例自定义号）。光线生成先把记录
// 写成 (0xffffffff, 0, ...) 再发光线，命中或未命中按自己的规则覆盖，因此没有命中的光线留下的
// 是未命中着色器写的 0，最近命中被跳过时留下的是初值。
//
// 记录第 4 个字（几何号）：着色器模型 6.3 没有 GeometryIndex()（层级 1.1 才有），最近命中按
// 局部根常量里的标签换算：HG1 的标签是 0x22，写 1，其余标签写 0。本场景里这与按几何号取的
// 结果相同，两条路径的期望值因此一致。lib_6_5 的那份直接写 GeometryIndex()。
//
// 绑定点：全局根签名给三个参数，0 号是 32 位根常量 b0（tmax、实例掩码、光线标志；lib_6_5 的
// 那份多一个双字，见下），1 号是根 SRV t2（加速结构），2 号是描述符表的 u0 一项（记录缓冲）。
// 局部根签名只有一个参数：b1 空间 0 的一个根常量，命中组从着色器记录里读到各自的标签
// （HG0 0x11、HG1 0x22、HG2 0x33）。局部根签名与全局根签名的寄存器不重叠（规范要求两者
// 不能占用同一个寄存器）。
//
// rtp_local_raygen 用另一个局部根签名，参数次序与着色器记录里的布局由规范定：一个根常量 b2、
// 一个根 SRV t3、一个描述符表的 t4 一项、三个根常量 b3（顺序即记录里的顺序，根常量按 4 字节
// 紧排，根 SRV 与描述符表句柄各 8 字节并对齐到 8）。它与全局根签名的寄存器不重叠，状态对象给
// 它挂的就是这份局部根签名。两个 SRV 都按 ByteAddressBuffer 声明：根 SRV 与原始视图
// （R32_TYPELESS 加 RAW 标志）配对，不需要元素步长。
//
// 载荷是 8 个 uint 加一个递归深度，36 字节；命中属性 8 字节。处于程序化几何上的最近命中与相交
// 着色器共用同一个属性结构，处于三角形几何上的最近命中与任意命中用内置的三角形属性结构
// （规范要求同一命中组内的属性结构相同）。
//
// 层级 1.1 的变体：同一份源码再按 lib_6_5 编一份，编译时定义 RTP_TIER11。三处差别：0 号根常量
// b0 多一个双字 g_geom_mul（两个 TraceRay 的几何号乘数取它，探针因此在派发时给 0 号根常量
// 四个双字），四个最近命中的第 4 个字改写 GeometryIndex()（着色器模型 6.5 的操作码，PanVK
// 译成 BuiltInRayGeometryIndexKHR）。未定义 RTP_TIER11 时这份源码编出的字节与之前相同，探针
// 的 -rtp 组其余子测试用的就是那一份。
//
// 重新生成（在本目录运行，dxc 取 Windows SDK 自带的那份）：
//   pwsh -NoProfile -File ..\gen-pso-dxil.ps1 -Dxc <dxc.exe> -HlslDir hlsl -Set rtp
//   pwsh -NoProfile -File ..\gen-pso-dxil.ps1 -Dxc <dxc.exe> -HlslDir hlsl -Set rtp11
// 生成的两个头 d3d12probe_rtp_dxil.h（lib_6_3）与 d3d12probe_rtp11_dxil.h（lib_6_5）都由
// d3d12probe_rtp.h 包含。
//
// 本库不绘制：不开窗口，所有取值写进存储缓冲由探针读回比对。

#ifndef RTP_LIB_HLSL
#define RTP_LIB_HLSL

/* 记录的 uint 个数，与探针的记录缓冲逐项对应 */
#define RTP_REC 8
/* 光线的网格宽度，与探针的 D12P_RTP_GRID 相同 */
#define RTP_GRID 16

/* 载荷：8 个 uint 的记录与递归深度，各着色器逐字段对应 */
struct RtpPayload {
   uint rec[RTP_REC];
   uint depth;
};

/* 可调用数据：输入实例自定义号，输出 2*输入+1 */
struct RtpCallData {
   uint value;
};

/* 程序化几何的命中属性：相交着色器写、最近命中收，两个分量 */
struct RtpAttrib {
   float2 bary;
};

/* 全局根签名：0 号根常量 b0（12 字节，三个双字） */
cbuffer RtpParams : register(b0, space0) {
   float g_tmax; /* 主光线的 tmax */
   uint g_mask;  /* 实例掩码 */
   uint g_flags; /* 动态光线标志 */
#ifdef RTP_TIER11
   /* 层级 1.1 的变体：两个 TraceRay 的几何号乘数改由根常量给（0 号根常量因此是 16 字节） */
   uint g_geom_mul;
#endif
};

/* 局部根签名：b1 空间 0 的一个根常量，命中组的着色器记录在标识之后存这个标签 */
cbuffer RtpLocal : register(b1, space0) {
   uint g_tag;
};

/* 全局根签名：1 号根 SRV t2（加速结构）与 2 号描述符表的 u0（记录缓冲） */
RaytracingAccelerationStructure g_tlas : register(t2, space0);
RWStructuredBuffer<uint> g_record : register(u0, space0);

/* 场景 AABB 的物体空间 z0，相交着色器按它算进入距离 */
static const float k_box_z0 = -0.25f;

[shader("raygeneration")]
void rtp_raygen()
{
   const uint2 launch = DispatchRaysIndex().xy;
   const float2 origin = float2((float(launch.x) + 0.3f) * 0.25f, (float(launch.y) + 0.3f) * 0.25f);

   RtpPayload payload;
   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = 0u;
   payload.rec[0] = 0xffffffffu;
   payload.depth = 0u;

   RayDesc ray;
   ray.Origin = float3(origin, 0.0f);
   ray.Direction = float3(0.0f, 0.0f, 1.0f);
   ray.TMin = 0.001f;
   ray.TMax = g_tmax;

   /* 命中组记录的贡献 0、几何号乘数 1、未命中下标 0 */
#ifdef RTP_TIER11
   TraceRay(g_tlas, g_flags, g_mask, 0u, g_geom_mul, 0u, ray, payload);
#else
   TraceRay(g_tlas, g_flags, g_mask, 0u, 1u, 0u, ray, payload);
#endif

   const uint base = (launch.y * RTP_GRID + launch.x) * RTP_REC;
   for (uint j = 0u; j < RTP_REC; j++)
      g_record[base + j] = payload.rec[j];
}

[shader("miss")]
void rtp_miss0(inout RtpPayload payload)
{
   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = 0u;
}

[shader("miss")]
void rtp_miss1(inout RtpPayload payload)
{
   for (uint k = 0u; k < RTP_REC; k++)
      payload.rec[k] = 0u;
   /* 没有命中的实例自定义号：最近命中据此把第 7 个字的低 16 位写成 0xff */
   payload.rec[1] = 0xffu;
}

[shader("closesthit")]
void rtp_hg0_chit(inout RtpPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   uint rec[RTP_REC];

   rec[0] = 1u;
   rec[1] = InstanceID();
   rec[2] = InstanceIndex();
   rec[3] = PrimitiveIndex();
#ifdef RTP_TIER11
   rec[4] = GeometryIndex();
#else
   rec[4] = (g_tag == 0x22u) ? 1u : 0u;
#endif
   rec[5] = asuint(RayTCurrent());
   rec[6] = HitKind() | (g_tag << 8);
   rec[7] = 0u;

   if (payload.depth == 0u) {
      /* 主光线的第一次命中：沿 +z 从命中点再发一条光线，再调 0 号可调用着色器 */
      RtpPayload second;
      for (uint k = 0u; k < RTP_REC; k++)
         second.rec[k] = 0u;
      second.rec[0] = 0xffffffffu;
      second.depth = 1u;

      RayDesc ray;
      ray.Origin = WorldRayOrigin() + WorldRayDirection() * RayTCurrent();
      ray.Direction = float3(0.0f, 0.0f, 1.0f);
      ray.TMin = 0.001f;
      ray.TMax = 100.0f;
#ifdef RTP_TIER11
      TraceRay(g_tlas, 0u, 0xffu, 0u, g_geom_mul, 1u, ray, second);
#else
      TraceRay(g_tlas, 0u, 0xffu, 0u, 1u, 1u, ray, second);
#endif

      RtpCallData call;
      call.value = InstanceID();
      CallShader(0u, call);

      rec[7] = (call.value << 16) | (second.rec[1] & 0xffffu);
   }

   for (uint j = 0u; j < RTP_REC; j++)
      payload.rec[j] = rec[j];
}

[shader("closesthit")]
void rtp_hg0_flat_chit(inout RtpPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   uint rec[RTP_REC];

   rec[0] = 1u;
   rec[1] = InstanceID();
   rec[2] = InstanceIndex();
   rec[3] = PrimitiveIndex();
#ifdef RTP_TIER11
   rec[4] = GeometryIndex();
#else
   rec[4] = (g_tag == 0x22u) ? 1u : 0u;
#endif
   rec[5] = asuint(RayTCurrent());
   rec[6] = HitKind() | (g_tag << 8);
   /* 单体变体不发第二条光线、不调可调用着色器 */
   rec[7] = 0u;

   for (uint j = 0u; j < RTP_REC; j++)
      payload.rec[j] = rec[j];
}

[shader("anyhit")]
void rtp_hg1_ahit(inout RtpPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   /* 实例自定义号为 11 的实例上这条三角形的候选命中被忽略，其余候选一律确认 */
   if (InstanceID() == 11u)
      IgnoreHit();
}

[shader("closesthit")]
void rtp_hg1_chit(inout RtpPayload payload, in BuiltInTriangleIntersectionAttributes attrib)
{
   uint rec[RTP_REC];

   rec[0] = 1u;
   rec[1] = InstanceID();
   rec[2] = InstanceIndex();
   rec[3] = PrimitiveIndex();
#ifdef RTP_TIER11
   rec[4] = GeometryIndex();
#else
   rec[4] = (g_tag == 0x22u) ? 1u : 0u;
#endif
   rec[5] = asuint(RayTCurrent());
   rec[6] = HitKind() | (g_tag << 8);
   /* HG1 不发第二条光线、不调可调用着色器 */
   rec[7] = 0u;

   for (uint j = 0u; j < RTP_REC; j++)
      payload.rec[j] = rec[j];
}

[shader("intersection")]
void rtp_hg2_isec()
{
   /* 光线沿 +z 进入 AABB：进入距离取 minZ 平面与光线的交点，命中种类 5 */
   const float t = (k_box_z0 - ObjectRayOrigin().z) / ObjectRayDirection().z;
   RtpAttrib attrib;
   attrib.bary = float2(0.0f, 0.0f);
   ReportHit(t, 5u, attrib);
}

[shader("closesthit")]
void rtp_hg2_chit(inout RtpPayload payload, in RtpAttrib attrib)
{
   uint rec[RTP_REC];

   rec[0] = 2u;
   rec[1] = InstanceID();
   rec[2] = InstanceIndex();
   rec[3] = PrimitiveIndex();
#ifdef RTP_TIER11
   rec[4] = GeometryIndex();
#else
   rec[4] = (g_tag == 0x22u) ? 1u : 0u;
#endif
   rec[5] = asuint(RayTCurrent());
   rec[6] = HitKind() | (g_tag << 8);
   rec[7] = 0u;

   for (uint j = 0u; j < RTP_REC; j++)
      payload.rec[j] = rec[j];
}

[shader("callable")]
void rtp_call(inout RtpCallData data)
{
   data.value = 2u * data.value + 1u;
}

/* 局部根参数变体用的绑定：另一个局部根签名给的四个参数，加上全局的 u0（记录缓冲） */
cbuffer RtpLocalHead : register(b2, space0) {
   uint g_l0;
};
cbuffer RtpLocalTail : register(b3, space0) {
   uint g_l3;
   uint g_l4;
   uint g_l5;
};
ByteAddressBuffer g_l1 : register(t3, space0);
ByteAddressBuffer g_l2 : register(t4, space0);

[shader("raygeneration")]
void rtp_local_raygen()
{
   g_record[0] = g_l0;
   g_record[1] = g_l1.Load(0);
   g_record[2] = g_l2.Load(0);
   g_record[3] = g_l3;
   g_record[4] = g_l4;
   g_record[5] = g_l5;
}

#endif /* RTP_LIB_HLSL */
