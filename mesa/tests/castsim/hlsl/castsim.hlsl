// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DSP-MIRA-STACK
//
// gpu-win/mesa/tests/castsim/hlsl/castsim.hlsl：旁路探针 castsim 的 BGRA 到 NV12 转换着色器。
//
// 照投屏宿主录到的做法（开发板实测的 d3d10umd 日志：宿主不调 VideoProcessorBlt，自带一组顶点、几何与像素着色器，
// 每帧两遍画进 NV12 的亮度与色度平面）：
//   - vs_main：没有顶点输入，只把 SV_VertexID 传下去；
//   - gs_main：一个点扩成整幅的四边形（三角形带 4 个顶点）。内含一个按常量缓冲里的下标动态取值的局部数组，
//     运行时乘 0 不影响位置，用途是让每线程的栈与宿主录到的 1584～1600 字节同一档（1025～2048 字节的栈在
//     开发板上取整块 0x4c00000 的线程栈块），重放宿主的取块次数；
//   - ps_y：亮度平面（R8_UNORM 渲染目标），一像素取源的一个像素；
//   - ps_uv：色度平面（R8G8_UNORM 渲染目标，半宽半高），一像素取源 2 x 2 像素的均值。
// 色彩转换的系数照宿主的做法放在一张常量表里（kCsc），按常量缓冲给的色彩空间号取三行。宿主的两个转换像素着色器
// 把色彩矩阵放在 60 个 vec4 的立即数常量表里，按常量缓冲给的下标读（开发板转储的 ps_4_0 反汇编：
// dcl_immediateConstantBuffer 与 icb[r1.z + 12]）；这里的下标同样运行时才知道，fxc 写成同一种立即数常量表与
// 相对下标读。表 18 个 float4（288 字节），超过 panfrost 把常量表挪进着色器常量数据的门限（256 字节），
// 读这张表走的是驱动绑在常量数据 UBO 上的那条路，与宿主相同。
// 运行时取 BT.709 有限范围（色彩空间号 2）：Y = 16 + 219·Y'，Cb = 128 + 224·(B − Y')/1.8556，
// Cr = 128 + 224·(R − Y')/1.5748，Y' = 0.2126R + 0.7152G + 0.0722B（R、G、B 为 0～1 的全范围值）。与 castmark.h
// 的 cmk_bt709_limited 同一式。表读成 0 时亮度与色度都是 0，计数标记的灰阶核对判不过。
// 按 Shader Model 4.0 编译（功能级别 10_0 起可用）；不开窗口，渲染目标都是离屏表面。

cbuffer Params : register(b0)
{
  uint4 g_size;   // x = 源宽，y = 源高，z = 局部数组的取值下标（运行时给），w = 色彩空间号（kCsc 的组号，运行时给）
  float4 g_zero;  // x = 0（运行时给）：局部数组的取值乘它，不改变位置
};

// 色彩转换表：每种色彩空间三行，依次是 Y、Cb、Cr；每行 xyz 是 R、G、B 的系数，w 是偏移（都按 0～1 的值计）。
// 组号 0～5：BT.601、BT.709、BT.2020 各一组有限范围、一组全范围。系数由
// Kr、Kb（BT.601 0.299、0.114；BT.709 0.2126、0.0722；BT.2020 0.2627、0.0593）按上面的式子算出，取 9 位小数。
#define CSC_ROWS 3
static const float4 kCsc[18] = {
  // 0：BT.601 有限范围
  float4(0.256788235, 0.504129412, 0.097905882, 0.062745098),
  float4(-0.148222901, -0.290992785, 0.439215686, 0.501960784),
  float4(0.439215686, -0.367788314, -0.071427373, 0.501960784),
  // 1：BT.601 全范围
  float4(0.299000000, 0.587000000, 0.114000000, 0.000000000),
  float4(-0.168735892, -0.331264108, 0.500000000, 0.501960784),
  float4(0.500000000, -0.418687589, -0.081312411, 0.501960784),
  // 2：BT.709 有限范围（运行时用这一组）
  float4(0.182585882, 0.614230588, 0.062007059, 0.062745098),
  float4(-0.100643732, -0.338571954, 0.439215686, 0.501960784),
  float4(0.439215686, -0.398942163, -0.040273524, 0.501960784),
  // 3：BT.709 全范围
  float4(0.212600000, 0.715200000, 0.072200000, 0.000000000),
  float4(-0.114572106, -0.385427894, 0.500000000, 0.501960784),
  float4(0.500000000, -0.454152908, -0.045847092, 0.501960784),
  // 4：BT.2020 有限范围
  float4(0.225612941, 0.582282353, 0.050928235, 0.062745098),
  float4(-0.122655428, -0.316560259, 0.439215686, 0.501960784),
  float4(0.439215686, -0.403890188, -0.035325499, 0.501960784),
  // 5：BT.2020 全范围
  float4(0.262700000, 0.678000000, 0.059300000, 0.000000000),
  float4(-0.139630063, -0.360369937, 0.500000000, 0.501960784),
  float4(0.500000000, -0.459785705, -0.040214295, 0.501960784),
};

// 按色彩空间号取一行（row：0 = Y，1 = Cb，2 = Cr）算出 0～1 的码值
float csc_row(float3 c, uint row)
{
  float4 k = kCsc[g_size.w * CSC_ROWS + row];
  return dot(c, k.xyz) + k.w;
}

Texture2D<float4> g_src : register(t0);

struct VsOut
{
  uint id : VID;
};

struct GsOut
{
  float4 pos : SV_Position;
};

VsOut vs_main(uint id : SV_VertexID)
{
  VsOut o;
  o.id = id;
  return o;
}

// 局部数组的元素数：96 个 float4 合 1536 字节
#define STACK_N 96

[maxvertexcount(4)]
void gs_main(point VsOut i[1], inout TriangleStream<GsOut> s)
{
  float4 pad[STACK_N];
  uint k;
  // 先整块清零（编译器要求读到的元素一定写过），再按运行时常量决定的次序写一遍：写与读的下标都取决于
  // 运行时的常量，编译器既不能把数组放进寄存器，也不能把取值折叠掉
  [unroll] for (k = 0; k < STACK_N; k++) {
    pad[k] = float4(0.0, 0.0, 0.0, 0.0);
  }
  [loop] for (k = 0; k < STACK_N; k++) {
    pad[(k * 37u + g_size.z) % STACK_N] = float4(k, i[0].id, k + g_size.x, k + g_size.y);
  }
  float bias = dot(pad[g_size.z % STACK_N], float4(1.0, 1.0, 1.0, 1.0)) * g_zero.x;
  GsOut o;
  o.pos = float4(-1.0 + bias, -1.0, 0.0, 1.0); s.Append(o);
  o.pos = float4(-1.0 + bias,  1.0, 0.0, 1.0); s.Append(o);
  o.pos = float4( 1.0 + bias, -1.0, 0.0, 1.0); s.Append(o);
  o.pos = float4( 1.0 + bias,  1.0, 0.0, 1.0); s.Append(o);
}

float ps_y(GsOut i) : SV_Target
{
  int2 p = int2(i.pos.xy);
  float3 c = g_src.Load(int3(p, 0)).rgb;
  return csc_row(c, 0);
}

float2 ps_uv(GsOut i) : SV_Target
{
  int2 p = int2(i.pos.xy) * 2;
  float3 c = (g_src.Load(int3(p, 0)).rgb + g_src.Load(int3(p + int2(1, 0), 0)).rgb +
              g_src.Load(int3(p + int2(0, 1), 0)).rgb + g_src.Load(int3(p + int2(1, 1), 0)).rgb) * 0.25;
  return float2(csc_row(c, 1), csc_row(c, 2));
}
