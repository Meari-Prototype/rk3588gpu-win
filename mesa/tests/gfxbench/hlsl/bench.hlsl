/*
 * gpu-win/mesa/tests/gfxbench/hlsl/bench.hlsl：D3D11（DXBC）与 D3D12（DXIL）共用的
 * 一份 HLSL 源，按入口分八个阶段。算法与 glsl/ 下的同名着色器、glbench.c 内嵌的
 * #version 330 core 版本逐行对应：同一循环次数、同一纹理坐标算法、同一像素坐标。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PERF
 *
 * 八个入口：
 *   vs_full   盖满渲染目标的三角形，按顶点序号给出三个角，不用顶点缓冲。
 *   vs_geom   geom 场景的三角形：顶点序号 t*3+k 定格子与角，不用顶点缓冲。
 *   vs_quad   draws 场景的方块顶点，像素坐标由顶点输入给出。
 *   ps_const  fill 的常量颜色 (0.25, 0.5, 0.75, 0.5)。
 *   ps_tex    tex 的四次双线性采样取平均。
 *   ps_alu    alu 的 256 次 x = x*a + b，a、b 取自常量缓冲 b1。
 *   ps_green  geom 的绿色。
 *   ps_color  draws 的每次绘制颜色，取自常量缓冲 b0 的 float4。
 *
 * 像素坐标以渲染目标左上角为原点、y 向下；D3D 的裁剪空间 y 向上，所以下面把像素
 * y 写成 1 - 2*py/1080。Vulkan 的裁剪空间 y 向下，glsl/ 下的对应着色器不翻转。
 *
 * 编译（八个入口与生成的头文件见 gen-bench-shaders.ps1；这里每种各一行示例）：
 *   fxc -T vs_5_0 -E vs_full -Fo vs_full.dxo hlsl/bench.hlsl
 *   dxc -T vs_6_0 -E vs_full -Fo vs_full.dxo hlsl/bench.hlsl
 */

/* draws 的每次绘制颜色：四个 32 位常量（D3D12 用根常量，D3D11 用 Map 写的常量缓冲） */
cbuffer BenchDrawCB : register(b0)
{
    float4 draw_color;
};

/* alu 的 a、b：取值在运行时给出，编译器不能把循环折叠成常量 */
cbuffer BenchAluCB : register(b1)
{
    float alu_a;
    float alu_b;
    float2 alu_pad;
};

/* fill、tex、alu 三个场景的盖满三角形：顶点序号 0、1、2 给出 (-1,-1)、(3,-1)、(-1,3) */
void vs_full(uint vid : SV_VertexID, out float4 pos : SV_POSITION)
{
    float2 p = float2((vid << 1) & 2u, vid & 2u);
    pos = float4(p * 2.0 - 1.0, 0.0, 1.0);
}

/* geom：第 t 个三角形在格子 (t%1024, t/1024)，格子宽 1920/1024、高 1080/1024 像素，
   三个顶点为格子原点加 (0,0)、(1.5,0)、(0,1.0) 像素 */
void vs_geom(uint vid : SV_VertexID, out float4 pos : SV_POSITION)
{
    uint t = vid / 3u;
    uint k = vid % 3u;
    float2 cell = float2((float)(t % 1024u), (float)(t / 1024u));
    float2 origin = cell * float2(1920.0 / 1024.0, 1080.0 / 1024.0);
    float2 corner;
    if (k == 0u)
        corner = float2(0.0, 0.0);
    else if (k == 1u)
        corner = float2(1.5, 0.0);
    else
        corner = float2(0.0, 1.0);
    float2 px = origin + corner;
    pos = float4(px.x / 960.0 - 1.0, 1.0 - px.y / 540.0, 0.0, 1.0);
}

/* draws：顶点是像素坐标（左上角原点），换成裁剪空间 */
void vs_quad(float2 px : POSITION, out float4 pos : SV_POSITION)
{
    pos = float4(px.x / 960.0 - 1.0, 1.0 - px.y / 540.0, 0.0, 1.0);
}

/* fill 的常量颜色：源 alpha 0.5，混合按 SrcAlpha/InvSrcAlpha，叠层后收敛到
   (63,127,191,255) */
float4 ps_const() : SV_TARGET
{
    return float4(0.25, 0.5, 0.75, 0.5);
}

Texture2D bench_tex : register(t0);
SamplerState bench_sampler : register(s0);

/* tex：像素 (px,py) 取纹素 (px,py)、(px+1,py)、(px,py+1)、(px+1,py+1) 的中心各采一次，
   取四者平均。SV_Position 在像素中心是 (px+0.5, py+0.5)，除以纹理边长正好是纹素中心 */
float4 ps_tex(float4 pos : SV_POSITION) : SV_TARGET
{
    float2 st = float2(1.0 / 1024.0, 1.0 / 1024.0);
    float2 uv = pos.xy / 1024.0;
    float4 c = bench_tex.SampleLevel(bench_sampler, uv, 0)
             + bench_tex.SampleLevel(bench_sampler, uv + float2(st.x, 0.0), 0)
             + bench_tex.SampleLevel(bench_sampler, uv + float2(0.0, st.y), 0)
             + bench_tex.SampleLevel(bench_sampler, uv + st, 0);
    return c * 0.25;
}

/* alu：256 次 x = x*a + b。a、b 来自常量缓冲，[loop] 让编译器不展开也不折叠 */
float4 ps_alu() : SV_TARGET
{
    float4 x = float4(0.5, 0.25, 0.75, 1.0);
    [loop] for (uint i = 0u; i < 256u; i++)
        x = x * alu_a + alu_b;
    return x;
}

/* geom 的绿色 */
float4 ps_green() : SV_TARGET
{
    return float4(0.0, 1.0, 0.0, 1.0);
}

/* draws 的每次绘制颜色：颜色已在常量里按 0..1 归一，直接输出 */
float4 ps_color() : SV_TARGET
{
    return draw_color;
}
