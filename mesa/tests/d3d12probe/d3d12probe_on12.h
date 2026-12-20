/*
 * gpu-win/mesa/tests/d3d12probe/d3d12probe_on12.h
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D12-TEST-PGFX
 *
 * d3d12probe 的 -on12 组（文档 docs\d3d12\testing\probe-graphics\）。
 *
 * 本文件由 d3d12probe.c 在 d3d12probe_sharefence.h 之后包含一次，不单独编译。用那里的
 * 判定（d12p_test、d12p_test_skip）、建队列（d12p_queue_create）、执行等待（D12P_CMD_RUN、
 * d12p_cmd_execute_wait、d12p_cmd_run_why）、图形组的 11_0 运行器（d12p_gfx_run_group：
 * 适配器最高只到核心级或给了 -core 时整组 SKIP reason=core_level，换设备的规则与 -present
 * 相同）与 -share 的 D3D11 等待（d12p_share11_flush_wait）。
 *
 * 本组测 D3D11On12：D3D11 的每次调用都由 D3D11On12CreateDevice 建出的设备翻译成 D3D12
 * 命令，落在本驱动的直接队列上。入口在运行时经 LoadLibraryA("d3d11.dll") 取，探针的链接
 * 行不因本组改变。整组不开窗口，不画到屏幕，只做清除、绘制到离屏纹理、计算、拷贝与读回。
 *
 * 子测试（每项一行 TEST <名> PASS|FAIL|SKIP）：
 *   on12_device   建直接队列，D3D11On12CreateDevice（D3D11_CREATE_DEVICE_BGRA_SUPPORT，
 *                 只要 11_0），打印 D3D11 设备实建的功能等级与
 *                 CheckFeatureSupport(D3D11_FEATURE_THREADING) 的两项回答。PASS 要求建
 *                 队列与建设备都成功、等级为 11_0、线程查询成功。
 *   on12_clear    D3D11 建 256×256 R8G8B8A8_UNORM 渲染目标，ClearRenderTargetView 为
 *                 (0.2,0.4,0.6,1.0)，拷进暂存纹理读回，每个像素 (51,102,153,255)。
 *   on12_wrapped  D3D12 建 64×64 B8G8R8A8_UNORM 提交纹理（ALLOW_RENDER_TARGET，初始
 *                 COMMON），ID3D11On12Device::CreateWrappedResource 包成 D3D11 渲染目标
 *                 （入 RENDER_TARGET、出 COPY_SOURCE）；D3D11 清成 (0.8,0.6,0.4,1.0)、
 *                 ReleaseWrappedResources 与 Flush 之后，D3D12 在同一队列上拷进回读堆、
 *                 等栅栏，每个像素 (102,153,204,255)（B8G8R8A8 的字节次序）。
 *   on12_draw     D3D11 用 fxc 编的 DXBC 顶点与像素段（没有顶点缓冲，按顶点号给出覆盖
 *                 中心的三角形）画进清成黑底的 64×64 渲染目标；读回中心像素与左上角像素，
 *                 分别为像素段的输出色 (51,102,153,255) 与清屏色 (0,0,0,255)。
 *   on12_compute  D3D11 用 DXBC 计算段把 256 个 uint 写成 out[i] = 3*i + 1，读回判每个
 *                 元素、总和 98176 与 out[255] = 766。
 *   on12_query    D3D11 的 D3D11_QUERY_EVENT 与 D3D11_QUERY_TIMESTAMP_DISJOINT 各一次，
 *                 GetData 在 5 秒内返回 S_OK，打印查询到的 Frequency。
 *
 * 带 -share 时在这六项之后另运行七项，测映射层建的共享纹理、共享缓冲与原生 D3D11 的互开（同一
 * 进程、同一适配器，不起子进程）。每项记建、取句柄、打开、比对四步（step=create|handle|
 * open|compare）；原生 D3D11 设备或 D3D11On12 的打开被运行时拒绝时记 SKIP 与
 * reason=runtime_open hr=<hr>，不计入失败：
 *   on12s_rt_nt    D3D11On12 建 256×256 B8G8R8A8_UNORM（RT | SRV，SHARED |
 *                  SHARED_NTHANDLE），清成 (0.2,0.4,0.6,1.0)、等完，NT 句柄经
 *                  IDXGIResource1::CreateSharedHandle 取；原生设备 OpenSharedResource1
 *                  打开读回，每像素 (153,102,51,255)。
 *   on12s_rt_kmt   同上，杂项位只有 SHARED，句柄经 IDXGIResource::GetSharedHandle 取，
 *                  原生设备 OpenSharedResource 打开。
 *   on12s_keyed    SHARED_KEYEDMUTEX | SHARED_NTHANDLE：D3D11On12 一侧 AcquireSync(0)、
 *                  清屏、ReleaseSync(1)；原生一侧 AcquireSync(1, 5000) 后读回、
 *                  ReleaseSync(0)。
 *   on12s_uav      256×256 R8G8B8A8_UNORM（UAV | SRV，NT 句柄），内容由 D3D11On12 的
 *                  ClearUnorderedAccessViewUint 写成 (51,102,153,255)。
 *   on12s_mips     64×64 R8G8B8A8_UNORM 7 级 mip，第 k 级清成 (32k,255-32k,64,255)，
 *                  原生一侧逐级读回。
 *   on12s_from11   反过来：原生 D3D11 建 256×256 B8G8R8A8_UNORM（SHARED | NTHANDLE），
 *                  清成 (0.8,0.6,0.4,1.0)；D3D11On12 设备 OpenSharedResource1 打开读回，
 *                  每像素 (102,153,204,255)。
 *
 * 每项记各步的 hr 与首个坏像素；失败的原因取四步之一。前一项失败时后面的项一律 SKIP 并
 * 写 reason=<前一项名>；运行器在两项之间换过 D3D12 设备时，D3D11 一侧仍是旧设备的，后面
 * 的项 SKIP 并写 reason=device_renewed；取不到原生 D3D11 设备时 SKIP 并写
 * reason=no_d3d11。明细行的前缀是 D12P-ON12；末行 RESULT 由 main 打印。
 *
 * 三份 DXBC 由 fxc 编出，HLSL 原文与生成命令写在各数组之前：它们只有本组使用，与 -gsh、
 * -input 共用的 hlsl\ 目录着色器（见 d3d12probe_dxbc.h）不同，因此直接嵌在本文件里。
 */
#ifndef D12PROBE_ON12_H
#define D12PROBE_ON12_H

/* D3D11On12CreateDevice、ID3D11On12Device 与 D3D11_RESOURCE_FLAGS。d3d11on12.h 自己包含
 * d3d11.h 与 d3d12.h；IID_ID3D11On12Device、IID_ID3D11Device1、IID_ID3D11Texture2D 的
 * 定义由 d3d12probe.c 文件首的 initguid.h 给出，不经 d3d11.lib 与 d3d12.lib 之外的库。 */
#include <d3d11on12.h>

/* 明细行的前缀 */
#define D12P_ON12_TAG "D12P-ON12"

/* -on12：D3D11On12 的六个子测试（11_0 设备；-warp 时测 WARP） */
static int g_on12;

/* -on12 -share：在六项之后追加七项共享资源的子测试（映射层的共享纹理与共享缓冲）。-share 与 -on12
 * 同时给出时由 d3d12probe.c 的参数解析置 1，此时它不是顶层的 -share 组 */
static int g_on12_share;

/* D3D11 一侧的等待上限（事件查询轮询到完成），与 -cmd、-share 的执行等待同值 */
#define D12P_ON12_WAIT_MS D12P_CMD_WAIT_MS

/* 各子测试的期望像素。清屏色与像素段输出色取 (0.2,0.4,0.6,1.0)，与 -share 的 clear_a
 * 相同；B8G8R8A8 的写入色取 (0.8,0.6,0.4,1.0)，内存里是 B、G、R、A 次序。 */
static const unsigned char d12p_on12_px_clear_a[4] = { 51, 102, 153, 255 };
static const unsigned char d12p_on12_px_clear_b[4] = { 102, 153, 204, 255 };
static const unsigned char d12p_on12_px_black[4] = { 0, 0, 0, 255 };

/* ---- DXBC --------------------------------------------------------------------- */

/* on12_draw 的顶点段（vs_5_0），没有顶点缓冲，按 SV_VertexID 给出覆盖渲染目标中心的
 * 三角形。HLSL 原文：
 *   float4 main(uint vid : SV_VertexID) : SV_Position
 *   {
 *      const float2 pos[3] = { float2(-0.5f, -0.5f), float2(0.5f, -0.5f), float2(0.0f, 0.5f) };
 *      return float4(pos[vid], 0.0f, 1.0f);
 *   }
 * 生成：fxc /nologo /T vs_5_0 /E main /Fo on12_vs_5_0.dxbc on12_vs_5_0.hlsl */
static const unsigned char d12p_on12_dxbc_vs_5_0[] = {
   0x44, 0x58, 0x42, 0x43, 0x7d, 0x80, 0x16, 0x47, 0x70, 0x7a, 0xad, 0x0b, 0xb8, 0xa0, 0xad, 0x9e,
   0x06, 0xb2, 0x2c, 0x9c, 0x01, 0x00, 0x00, 0x00, 0x68, 0x02, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
   0x34, 0x00, 0x00, 0x00, 0xa0, 0x00, 0x00, 0x00, 0xd4, 0x00, 0x00, 0x00, 0x08, 0x01, 0x00, 0x00,
   0xcc, 0x01, 0x00, 0x00, 0x52, 0x44, 0x45, 0x46, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x00, 0x05, 0xfe, 0xff,
   0x00, 0x01, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x52, 0x44, 0x31, 0x31, 0x3c, 0x00, 0x00, 0x00,
   0x18, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
   0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4d, 0x69, 0x63, 0x72, 0x6f, 0x73, 0x6f, 0x66,
   0x74, 0x20, 0x28, 0x52, 0x29, 0x20, 0x48, 0x4c, 0x53, 0x4c, 0x20, 0x53, 0x68, 0x61, 0x64, 0x65,
   0x72, 0x20, 0x43, 0x6f, 0x6d, 0x70, 0x69, 0x6c, 0x65, 0x72, 0x20, 0x31, 0x30, 0x2e, 0x31, 0x00,
   0x49, 0x53, 0x47, 0x4e, 0x2c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
   0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x56, 0x65, 0x72, 0x74, 0x65,
   0x78, 0x49, 0x44, 0x00, 0x4f, 0x53, 0x47, 0x4e, 0x2c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x08, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x50,
   0x6f, 0x73, 0x69, 0x74, 0x69, 0x6f, 0x6e, 0x00, 0x53, 0x48, 0x45, 0x58, 0xbc, 0x00, 0x00, 0x00,
   0x50, 0x00, 0x01, 0x00, 0x2f, 0x00, 0x00, 0x00, 0x6a, 0x08, 0x00, 0x01, 0x35, 0x18, 0x00, 0x00,
   0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3f, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x04, 0x12, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x06, 0x00, 0x00, 0x00, 0x67, 0x00, 0x00, 0x04, 0xf2, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x01, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x05,
   0x12, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x36, 0x00, 0x00, 0x06, 0x32, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46, 0x90, 0x90, 0x00,
   0x0a, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x08, 0xc2, 0x20, 0x10, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x3e, 0x00, 0x00, 0x01, 0x53, 0x54, 0x41, 0x54,
   0x94, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
   0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

/* on12_draw 的像素段（ps_5_0），输出固定色。HLSL 原文：
 *   float4 main() : SV_Target
 *   {
 *      return float4(0.2f, 0.4f, 0.6f, 1.0f);
 *   }
 * 生成：fxc /nologo /T ps_5_0 /E main /Fo on12_ps_5_0.dxbc on12_ps_5_0.hlsl */
static const unsigned char d12p_on12_dxbc_ps_5_0[] = {
   0x44, 0x58, 0x42, 0x43, 0xcd, 0xbf, 0xa0, 0x92, 0x31, 0x54, 0x1b, 0xae, 0xf2, 0x99, 0xd9, 0x87,
   0xfe, 0x0b, 0x33, 0xd7, 0x01, 0x00, 0x00, 0x00, 0xc4, 0x01, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
   0x34, 0x00, 0x00, 0x00, 0xa0, 0x00, 0x00, 0x00, 0xb0, 0x00, 0x00, 0x00, 0xe4, 0x00, 0x00, 0x00,
   0x28, 0x01, 0x00, 0x00, 0x52, 0x44, 0x45, 0x46, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x00, 0x05, 0xff, 0xff,
   0x00, 0x01, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x52, 0x44, 0x31, 0x31, 0x3c, 0x00, 0x00, 0x00,
   0x18, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
   0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4d, 0x69, 0x63, 0x72, 0x6f, 0x73, 0x6f, 0x66,
   0x74, 0x20, 0x28, 0x52, 0x29, 0x20, 0x48, 0x4c, 0x53, 0x4c, 0x20, 0x53, 0x68, 0x61, 0x64, 0x65,
   0x72, 0x20, 0x43, 0x6f, 0x6d, 0x70, 0x69, 0x6c, 0x65, 0x72, 0x20, 0x31, 0x30, 0x2e, 0x31, 0x00,
   0x49, 0x53, 0x47, 0x4e, 0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
   0x4f, 0x53, 0x47, 0x4e, 0x2c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
   0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x54, 0x61, 0x72, 0x67, 0x65,
   0x74, 0x00, 0xab, 0xab, 0x53, 0x48, 0x45, 0x58, 0x3c, 0x00, 0x00, 0x00, 0x50, 0x00, 0x00, 0x00,
   0x0f, 0x00, 0x00, 0x00, 0x6a, 0x08, 0x00, 0x01, 0x65, 0x00, 0x00, 0x03, 0xf2, 0x20, 0x10, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x08, 0xf2, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x02, 0x40, 0x00, 0x00, 0xcd, 0xcc, 0x4c, 0x3e, 0xcd, 0xcc, 0xcc, 0x3e, 0x9a, 0x99, 0x19, 0x3f,
   0x00, 0x00, 0x80, 0x3f, 0x3e, 0x00, 0x00, 0x01, 0x53, 0x54, 0x41, 0x54, 0x94, 0x00, 0x00, 0x00,
   0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00,
};

/* on12_compute 的计算段（cs_5_0），out[i] = 3*i + 1，共 256 个 uint；工作组 64 线程，
 * 派发 4 组，资源在缺省资源空间（space0）的 u0。HLSL 原文：
 *   RWByteAddressBuffer outbuf : register(u0);
 *
 *   [numthreads(64, 1, 1)]
 *   void main(uint3 tid : SV_DispatchThreadID)
 *   {
 *      outbuf.Store(tid.x * 4u, 3u * tid.x + 1u);
 *   }
 * 生成：fxc /nologo /T cs_5_0 /E main /Fo on12_cs_5_0.dxbc on12_cs_5_0.hlsl */
static const unsigned char d12p_on12_dxbc_cs_5_0[] = {
   0x44, 0x58, 0x42, 0x43, 0xe5, 0xe8, 0xcd, 0x2f, 0x33, 0x6f, 0xc2, 0x11, 0x49, 0x53, 0x8e, 0xdc,
   0x6b, 0x30, 0xa2, 0xb7, 0x01, 0x00, 0x00, 0x00, 0x1c, 0x02, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
   0x34, 0x00, 0x00, 0x00, 0xc8, 0x00, 0x00, 0x00, 0xd8, 0x00, 0x00, 0x00, 0xe8, 0x00, 0x00, 0x00,
   0x80, 0x01, 0x00, 0x00, 0x52, 0x44, 0x45, 0x46, 0x8c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x00, 0x05, 0x53, 0x43,
   0x00, 0x01, 0x00, 0x00, 0x63, 0x00, 0x00, 0x00, 0x52, 0x44, 0x31, 0x31, 0x3c, 0x00, 0x00, 0x00,
   0x18, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
   0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5c, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
   0x06, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x6f, 0x75, 0x74, 0x62, 0x75, 0x66, 0x00, 0x4d,
   0x69, 0x63, 0x72, 0x6f, 0x73, 0x6f, 0x66, 0x74, 0x20, 0x28, 0x52, 0x29, 0x20, 0x48, 0x4c, 0x53,
   0x4c, 0x20, 0x53, 0x68, 0x61, 0x64, 0x65, 0x72, 0x20, 0x43, 0x6f, 0x6d, 0x70, 0x69, 0x6c, 0x65,
   0x72, 0x20, 0x31, 0x30, 0x2e, 0x31, 0x00, 0xab, 0x49, 0x53, 0x47, 0x4e, 0x08, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x4f, 0x53, 0x47, 0x4e, 0x08, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x53, 0x48, 0x45, 0x58, 0x90, 0x00, 0x00, 0x00,
   0x50, 0x00, 0x05, 0x00, 0x24, 0x00, 0x00, 0x00, 0x6a, 0x08, 0x00, 0x01, 0x9d, 0x00, 0x00, 0x03,
   0x00, 0xe0, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x5f, 0x00, 0x00, 0x02, 0x12, 0x00, 0x02, 0x00,
   0x68, 0x00, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00, 0x9b, 0x00, 0x00, 0x04, 0x40, 0x00, 0x00, 0x00,
   0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x29, 0x00, 0x00, 0x06, 0x12, 0x00, 0x10, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x02, 0x00, 0x01, 0x40, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
   0x23, 0x00, 0x00, 0x08, 0x22, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00,
   0x03, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x02, 0x00, 0x01, 0x40, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0xa6, 0x00, 0x00, 0x07, 0x12, 0xe0, 0x11, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x10, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x1a, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3e, 0x00, 0x00, 0x01,
   0x53, 0x54, 0x41, 0x54, 0x94, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
};

/* ---- D3D11 一侧的状态 ---------------------------------------------------------- */

/* 每个适配器建一次，后面的子测试共用。D3D11 设备由 D3D11On12CreateDevice 建在运行器
 * 给的 D3D12 设备与本组建的直接队列上；换适配器时释放上一份。 */
typedef struct D12P_ON12_STATE {
   int ok;                       /* 1 = D3D11 一侧可用 */
   ID3D12Device *dev12;          /* 建 D3D11 设备时的 D3D12 设备；运行器换过设备后与它不同 */
   ID3D12CommandQueue *queue;    /* 交给 D3D11On12 的直接队列 */
   ID3D11Device *dev;            /* D3D11 设备 */
   ID3D11Device1 *dev1;          /* 同一设备的 ID3D11Device1（建查询） */
   ID3D11DeviceContext *ctx;     /* 立即上下文 */
   ID3D11On12Device *on12;       /* 同一设备的 ID3D11On12Device（包装 D3D12 资源） */
   D3D_FEATURE_LEVEL fl;         /* 实建的功能等级 */
   char why[160];                /* 建不成时的原因 */
} D12P_ON12_STATE;

static D12P_ON12_STATE d12p_on12;

/* 本组第一个失败的子测试名；其后的项一律 SKIP reason=<它>。建 D3D11 设备时清空 */
static const char *d12p_on12_fail;

/* 释放 D3D11 一侧。释放次序：包装接口、设备接口、上下文、设备、队列；队列的引用由设备
 * 持有，放在设备之后释放 */
static void
d12p_on12_release(void)
{
   if (d12p_on12.on12 != NULL)
      d12p_on12.on12->lpVtbl->Release(d12p_on12.on12);
   if (d12p_on12.dev1 != NULL)
      d12p_on12.dev1->lpVtbl->Release(d12p_on12.dev1);
   if (d12p_on12.ctx != NULL)
      d12p_on12.ctx->lpVtbl->Release(d12p_on12.ctx);
   if (d12p_on12.dev != NULL)
      d12p_on12.dev->lpVtbl->Release(d12p_on12.dev);
   if (d12p_on12.queue != NULL)
      d12p_on12.queue->lpVtbl->Release(d12p_on12.queue);
   memset(&d12p_on12, 0, sizeof(d12p_on12));
}

typedef HRESULT(WINAPI *PfnOn12CreateDevice)(IUnknown *, UINT, const D3D_FEATURE_LEVEL *, UINT,
                                             IUnknown *const *, UINT, UINT, ID3D11Device **,
                                             ID3D11DeviceContext **, D3D_FEATURE_LEVEL *);
static HMODULE d12p_on12_mod;
static PfnOn12CreateDevice d12p_on12_create;

/* D3D11On12CreateDevice 运行时经 LoadLibraryA("d3d11.dll") 取，探针的链接行不因本组改变
 * （写法照 -share 的 D3D11 一侧）。回 1 = 取到 */
static int
d12p_on12_load(void)
{
   if (d12p_on12_mod == NULL) {
      d12p_on12_mod = LoadLibraryA("d3d11.dll");
      if (d12p_on12_mod != NULL)
         d12p_on12_create =
             (PfnOn12CreateDevice)(void *)(uintptr_t)GetProcAddress(d12p_on12_mod, "D3D11On12CreateDevice");
   }
   return d12p_on12_create != NULL;
}

/* ---- 判定与小工具 -------------------------------------------------------------- */

/* 本组第一个失败的子测试记下来，后面的项据此打 SKIP。原因写一步与 hr */
static void
d12p_on12_fail_hr(const char *name, const char *step, HRESULT hr)
{
   char why[128];

   snprintf(why, sizeof(why), "step=%s hr=0x%08lx", step, (unsigned long)hr);
   d12p_test(name, 0, why);
   if (d12p_on12_fail == NULL)
      d12p_on12_fail = name;
}

/* 读回比对失败：写首个坏像素的坐标、期望值与实际值 */
static void
d12p_on12_fail_pixel(const char *name, unsigned x, unsigned y, const unsigned char want[4],
                     const unsigned char got[4])
{
   char why[160];

   snprintf(why, sizeof(why), "step=readback first=%u,%u want=%u,%u,%u,%u got=%u,%u,%u,%u", x, y, want[0],
            want[1], want[2], want[3], got[0], got[1], got[2], got[3]);
   d12p_test(name, 0, why);
   if (d12p_on12_fail == NULL)
      d12p_on12_fail = name;
}

/* 一张宽×高、每像素 4 字节的图与一个颜色比对。回不符的像素数，首个坏像素的坐标写
 * *out_x 与 *out_y；全符时坐标不写 */
static unsigned
d12p_on12_diff_pixels(const unsigned char *pix, unsigned w, unsigned h, const unsigned char want[4],
                      unsigned *out_x, unsigned *out_y)
{
   unsigned bad = 0;

   for (unsigned y = 0; y < h; y++) {
      const unsigned char *line = pix + (SIZE_T)y * w * 4u;

      for (unsigned x = 0; x < w; x++) {
         if (memcmp(line + (SIZE_T)x * 4u, want, 4) != 0) {
            if (bad == 0) {
               *out_x = x;
               *out_y = y;
            }
            bad++;
         }
      }
   }
   return bad;
}

/* 子测试开始前的两项检查：上一项失败、或运行器换过 D3D12 设备时，本项打 SKIP 并回 0 */
static int
d12p_on12_ready(const char *name, unsigned idx, ID3D12Device *dev)
{
   const char *reason = d12p_on12_fail;

   if (reason == NULL && (!d12p_on12.ok || d12p_on12.dev12 != dev))
      reason = "device_renewed";
   if (reason != NULL) {
      d12p_test_skip(name, idx, reason);
      return 0;
   }
   return 1;
}

/* 把一张渲染目标纹理拷进暂存纹理、等完拷贝，再把每个像素的 4 个字节按行紧排进 out
 * （宽×高×4）。回拷贝或等待或映射的 hr；*out_wait 记等待的毫秒数 */
static HRESULT
d12p_on12_read_pixels(ID3D11Texture2D *tex, unsigned w, unsigned h, unsigned char *out, unsigned *out_wait)
{
   D3D11_TEXTURE2D_DESC td, stg;
   ID3D11Texture2D *stage = NULL;
   D3D11_MAPPED_SUBRESOURCE mp;
   HRESULT hr;

   *out_wait = 0;
   tex->lpVtbl->GetDesc(tex, &td);
   stg = td;
   stg.Usage = D3D11_USAGE_STAGING;
   stg.BindFlags = 0;
   stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   stg.MiscFlags = 0;
   hr = d12p_on12.dev->lpVtbl->CreateTexture2D(d12p_on12.dev, &stg, NULL, &stage);
   if (FAILED(hr) || stage == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   d12p_on12.ctx->lpVtbl->CopyResource(d12p_on12.ctx, (ID3D11Resource *)stage, (ID3D11Resource *)tex);
   hr = d12p_share11_flush_wait(d12p_on12.dev1, d12p_on12.ctx, out_wait);
   if (hr != S_OK) {
      stage->lpVtbl->Release(stage);
      return FAILED(hr) ? hr : E_FAIL;
   }
   memset(&mp, 0, sizeof(mp));
   hr = d12p_on12.ctx->lpVtbl->Map(d12p_on12.ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &mp);
   if (FAILED(hr) || mp.pData == NULL) {
      stage->lpVtbl->Release(stage);
      return FAILED(hr) ? hr : E_FAIL;
   }
   for (unsigned y = 0; y < h; y++)
      memcpy(out + (SIZE_T)y * w * 4u, (const unsigned char *)mp.pData + (SIZE_T)y * mp.RowPitch, (size_t)w * 4u);
   d12p_on12.ctx->lpVtbl->Unmap(d12p_on12.ctx, (ID3D11Resource *)stage, 0);
   stage->lpVtbl->Release(stage);
   return S_OK;
}

/* 等一个 D3D11 查询完成（上限 D12P_ON12_WAIT_MS）。data 不为空且查询完成时把结果读进它。
 * 回 GetData 的最后一次返回值；*out_wait 记等待的毫秒数 */
static HRESULT
d12p_on12_wait_query(ID3D11Asynchronous *query, void *data, UINT size, unsigned *out_wait)
{
   const unsigned long long t0 = d12p_ticks();
   HRESULT status;

   for (;;) {
      status = d12p_on12.ctx->lpVtbl->GetData(d12p_on12.ctx, query, NULL, 0, 0);
      if (status == S_OK || d12p_us_since(t0) > (unsigned long long)D12P_ON12_WAIT_MS * 1000u)
         break;
      Sleep(1);
   }
   *out_wait = (unsigned)(d12p_us_since(t0) / 1000u);
   if (status == S_OK && data != NULL)
      status = d12p_on12.ctx->lpVtbl->GetData(d12p_on12.ctx, query, data, size, 0);
   return status;
}

/* ---- 子测试 ------------------------------------------------------------------- */

/* on12_device：D3D11 设备已由 gate 建好；这里判建出的功能等级与线程查询 */
static void
d12p_on12_device(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   D3D11_FEATURE_DATA_THREADING th;
   HRESULT hr;

   (void)ctx;
   if (!d12p_on12_ready("on12_device", idx, dev))
      return;
   memset(&th, 0, sizeof(th));
   hr = d12p_on12.dev->lpVtbl->CheckFeatureSupport(d12p_on12.dev, D3D11_FEATURE_THREADING, &th, sizeof(th));
   printf(D12P_ON12_TAG " a%u test=on12_device fl=0x%x threading_hr=0x%08lx concurrent_creates=%d "
          "command_lists=%d\n",
          idx, (unsigned)d12p_on12.fl, (unsigned long)hr, (int)th.DriverConcurrentCreates,
          (int)th.DriverCommandLists);
   if (d12p_on12.fl != D3D_FEATURE_LEVEL_11_0) {
      char why[96];

      snprintf(why, sizeof(why), "step=create fl=0x%x want=0x%x", (unsigned)d12p_on12.fl,
               (unsigned)D3D_FEATURE_LEVEL_11_0);
      d12p_test("on12_device", 0, why);
      if (d12p_on12_fail == NULL)
         d12p_on12_fail = "on12_device";
   } else if (FAILED(hr)) {
      d12p_on12_fail_hr("on12_device", "create", hr);
   } else {
      d12p_test("on12_device", 1, "");
   }
}

/* on12_clear：D3D11 建 256×256 渲染目标，清成 (0.2,0.4,0.6,1.0) 后读回 */
static void
d12p_on12_clear(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const float color[4] = { 0.2f, 0.4f, 0.6f, 1.0f };
   const char *name = "on12_clear";
   D3D11_TEXTURE2D_DESC td;
   ID3D11Texture2D *tex = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   unsigned char pix[256u * 256u * 4u];
   unsigned wait_ms = 0, x = 0, y = 0, bad;
   HRESULT hr;

   (void)dev;
   (void)ctx;
   if (!d12p_on12_ready(name, idx, dev))
      return;
   memset(&td, 0, sizeof(td));
   td.Width = 256;
   td.Height = 256;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   hr = d12p_on12.dev->lpVtbl->CreateTexture2D(d12p_on12.dev, &td, NULL, &tex);
   if (SUCCEEDED(hr) && tex != NULL)
      hr = d12p_on12.dev->lpVtbl->CreateRenderTargetView(d12p_on12.dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(hr) || rtv == NULL) {
      printf(D12P_ON12_TAG " a%u test=%s size=256x256 step=create hr=0x%08lx\n", idx, name, (unsigned long)hr);
      d12p_on12_fail_hr(name, "create", FAILED(hr) ? hr : E_FAIL);
      if (tex != NULL)
         tex->lpVtbl->Release(tex);
      return;
   }
   d12p_on12.ctx->lpVtbl->ClearRenderTargetView(d12p_on12.ctx, rtv, color);
   hr = d12p_on12_read_pixels(tex, 256, 256, pix, &wait_ms);
   if (FAILED(hr)) {
      printf(D12P_ON12_TAG " a%u test=%s size=256x256 step=readback hr=0x%08lx wait_ms=%u\n", idx, name,
             (unsigned long)hr, wait_ms);
      d12p_on12_fail_hr(name, "readback", hr);
      rtv->lpVtbl->Release(rtv);
      tex->lpVtbl->Release(tex);
      return;
   }
   bad = d12p_on12_diff_pixels(pix, 256, 256, d12p_on12_px_clear_a, &x, &y);
   printf(D12P_ON12_TAG " a%u test=%s size=256x256 readback_hr=0x%08lx wait_ms=%u diff=%u first=%u,%u\n", idx,
          name, (unsigned long)hr, wait_ms, bad, x, y);
   if (bad != 0)
      d12p_on12_fail_pixel(name, x, y, d12p_on12_px_clear_a, pix + ((SIZE_T)y * 256u + x) * 4u);
   else
      d12p_test(name, 1, "");
   rtv->lpVtbl->Release(rtv);
   tex->lpVtbl->Release(tex);
}

/* on12_wrapped：D3D12 建纹理、D3D11On12 包装成渲染目标，D3D11 清除后由 D3D12 拷回读 */
static void
d12p_on12_wrapped(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const float color[4] = { 0.8f, 0.6f, 0.4f, 1.0f };
   const char *name = "on12_wrapped";
   D3D12_HEAP_PROPERTIES hp;
   D3D12_RESOURCE_DESC rd, bd;
   D3D11_RESOURCE_FLAGS f11;
   D3D12_TEXTURE_COPY_LOCATION dst, src;
   D3D12_RANGE read_range;
   ID3D12Resource *res12 = NULL, *rb = NULL;
   ID3D11Texture2D *tex11 = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D12CommandAllocator *alloc = NULL;
   ID3D12GraphicsCommandList *list = NULL;
   D12P_CMD_RUN run;
   unsigned char pix[64u * 64u * 4u];
   void *mapped = NULL;
   unsigned x = 0, y = 0, bad = 0;
   const char *step = NULL;
   char run_txt[160];
   int ran_cmd = 0;
   HRESULT res_hr = E_FAIL, wrap_hr = E_FAIL, close_hr = E_FAIL, map_hr = E_FAIL, hr = E_FAIL;

   memset(&run, 0, sizeof(run));

   (void)ctx;
   if (!d12p_on12_ready(name, idx, dev))
      return;
   memset(&hp, 0, sizeof(hp));
   hp.Type = D3D12_HEAP_TYPE_DEFAULT;
   hp.CreationNodeMask = 1;
   hp.VisibleNodeMask = 1;
   memset(&rd, 0, sizeof(rd));
   rd.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
   rd.Width = 64;
   rd.Height = 64;
   rd.DepthOrArraySize = 1;
   rd.MipLevels = 1;
   rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   rd.SampleDesc.Count = 1;
   rd.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
   rd.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
   res_hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &rd,
                                                D3D12_RESOURCE_STATE_COMMON, NULL, &IID_ID3D12Resource,
                                                (void **)&res12);
   memset(&f11, 0, sizeof(f11));
   f11.BindFlags = D3D11_BIND_RENDER_TARGET;
   if (res12 != NULL)
      wrap_hr = d12p_on12.on12->lpVtbl->CreateWrappedResource(
          d12p_on12.on12, (IUnknown *)res12, &f11, D3D12_RESOURCE_STATE_RENDER_TARGET,
          D3D12_RESOURCE_STATE_COPY_SOURCE, &IID_ID3D11Texture2D, (void **)&tex11);
   if (FAILED(res_hr))
      step = "create";
   else if (FAILED(wrap_hr) || tex11 == NULL)
      step = "create";
   if (step == NULL) {
      hr = d12p_on12.dev->lpVtbl->CreateRenderTargetView(d12p_on12.dev, (ID3D11Resource *)tex11, NULL, &rtv);
      if (FAILED(hr) || rtv == NULL)
         step = "create";
   }
   if (step != NULL)
      hr = FAILED(res_hr) ? res_hr : FAILED(wrap_hr) ? wrap_hr : hr;
   else {
      ID3D11Resource *wrapped[1];

      d12p_on12.ctx->lpVtbl->ClearRenderTargetView(d12p_on12.ctx, rtv, color);
      wrapped[0] = (ID3D11Resource *)tex11;
      d12p_on12.on12->lpVtbl->ReleaseWrappedResources(d12p_on12.on12, wrapped, 1);
      d12p_on12.ctx->lpVtbl->Flush(d12p_on12.ctx);

      memset(&hp, 0, sizeof(hp));
      hp.Type = D3D12_HEAP_TYPE_READBACK;
      hp.CreationNodeMask = 1;
      hp.VisibleNodeMask = 1;
      memset(&bd, 0, sizeof(bd));
      bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
      bd.Width = 64u * 64u * 4u;
      bd.Height = 1;
      bd.DepthOrArraySize = 1;
      bd.MipLevels = 1;
      bd.Format = DXGI_FORMAT_UNKNOWN;
      bd.SampleDesc.Count = 1;
      bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
      hr = dev->lpVtbl->CreateCommittedResource(dev, &hp, D3D12_HEAP_FLAG_NONE, &bd,
                                               D3D12_RESOURCE_STATE_COPY_DEST, NULL, &IID_ID3D12Resource,
                                               (void **)&rb);
      if (SUCCEEDED(hr) && rb != NULL)
         hr = dev->lpVtbl->CreateCommandAllocator(dev, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                 &IID_ID3D12CommandAllocator, (void **)&alloc);
      if (SUCCEEDED(hr) && alloc != NULL)
         hr = dev->lpVtbl->CreateCommandList(dev, 0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc, NULL,
                                            &IID_ID3D12GraphicsCommandList, (void **)&list);
      if (SUCCEEDED(hr) && list != NULL) {
         memset(&dst, 0, sizeof(dst));
         dst.pResource = rb;
         dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
         dst.PlacedFootprint.Offset = 0;
         dst.PlacedFootprint.Footprint.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         dst.PlacedFootprint.Footprint.Width = 64;
         dst.PlacedFootprint.Footprint.Height = 64;
         dst.PlacedFootprint.Footprint.Depth = 1;
         dst.PlacedFootprint.Footprint.RowPitch = 64u * 4u;
         memset(&src, 0, sizeof(src));
         src.pResource = res12;
         src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
         src.SubresourceIndex = 0;
         list->lpVtbl->CopyTextureRegion(list, &dst, 0, 0, 0, &src, NULL);
         close_hr = list->lpVtbl->Close(list);
         d12p_cmd_execute_wait(dev, d12p_on12.queue, list, &run);
         ran_cmd = 1;
         if (FAILED(close_hr)) {
            step = "run";
            hr = close_hr;
         } else if (run.wait != WAIT_OBJECT_0) {
            step = "run";
            hr = E_FAIL;
         }
      } else {
         step = "create";
      }
      if (step == NULL) {
         read_range.Begin = 0;
         read_range.End = 64u * 64u * 4u;
         map_hr = rb->lpVtbl->Map(rb, 0, &read_range, &mapped);
         if (FAILED(map_hr) || mapped == NULL) {
            step = "readback";
            hr = FAILED(map_hr) ? map_hr : E_FAIL;
         }
      }
      if (step == NULL) {
         memcpy(pix, mapped, sizeof(pix));
         bad = d12p_on12_diff_pixels(pix, 64, 64, d12p_on12_px_clear_b, &x, &y);
         if (bad != 0) {
            step = "readback";
            hr = E_FAIL;
         }
      }
   }
   run_txt[0] = '\0';
   if (ran_cmd)
      d12p_cmd_run_why(&run, run_txt, sizeof(run_txt));
   printf(D12P_ON12_TAG " a%u test=%s res_hr=0x%08lx wrap_hr=0x%08lx close_hr=0x%08lx run=%s map_hr=0x%08lx "
          "diff=%u first=%u,%u\n",
          idx, name, (unsigned long)res_hr, (unsigned long)wrap_hr, (unsigned long)close_hr,
          run_txt[0] == '\0' ? "-" : run_txt, (unsigned long)map_hr, bad, x, y);
   if (step == NULL)
      d12p_test(name, 1, "");
   else if (bad != 0)
      d12p_on12_fail_pixel(name, x, y, d12p_on12_px_clear_b, pix + ((SIZE_T)y * 64u + x) * 4u);
   else
      d12p_on12_fail_hr(name, step, hr);
   if (mapped != NULL)
      rb->lpVtbl->Unmap(rb, 0, NULL);
   if (list != NULL)
      list->lpVtbl->Release(list);
   if (alloc != NULL)
      alloc->lpVtbl->Release(alloc);
   if (rtv != NULL)
      rtv->lpVtbl->Release(rtv);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (rb != NULL)
      rb->lpVtbl->Release(rb);
   if (res12 != NULL)
      res12->lpVtbl->Release(res12);
}

/* on12_draw：D3D11 用 DXBC 顶点与像素段画一个覆盖中心的三角形，读回中心与角像素 */
static void
d12p_on12_draw(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const float black[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
   const char *name = "on12_draw";
   D3D11_TEXTURE2D_DESC td;
   D3D11_VIEWPORT vp;
   D3D11_RASTERIZER_DESC rzd;
   ID3D11Texture2D *tex = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11RasterizerState *rs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11PixelShader *ps = NULL;
   unsigned char pix[64u * 64u * 4u] = { 0 };
   unsigned wait_ms = 0, fx = 0, fy = 0;
   const unsigned char *got = NULL;
   const unsigned char *want = NULL;
   const char *step = NULL;
   HRESULT rs_hr = E_FAIL, vs_hr = E_FAIL, ps_hr = E_FAIL, create_hr = E_FAIL, hr;

   (void)ctx;
   if (!d12p_on12_ready(name, idx, dev))
      return;
   vs_hr = d12p_on12.dev->lpVtbl->CreateVertexShader(d12p_on12.dev, d12p_on12_dxbc_vs_5_0,
                                                    (SIZE_T)sizeof(d12p_on12_dxbc_vs_5_0), NULL, &vs);
   ps_hr = d12p_on12.dev->lpVtbl->CreatePixelShader(d12p_on12.dev, d12p_on12_dxbc_ps_5_0,
                                                   (SIZE_T)sizeof(d12p_on12_dxbc_ps_5_0), NULL, &ps);
   /* 三角形的绕向不固定（顶点号直接给出），因此关掉剔除 */
   memset(&rzd, 0, sizeof(rzd));
   rzd.FillMode = D3D11_FILL_SOLID;
   rzd.CullMode = D3D11_CULL_NONE;
   rzd.DepthClipEnable = TRUE;
   rs_hr = d12p_on12.dev->lpVtbl->CreateRasterizerState(d12p_on12.dev, &rzd, &rs);
   memset(&td, 0, sizeof(td));
   td.Width = 64;
   td.Height = 64;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   create_hr = d12p_on12.dev->lpVtbl->CreateTexture2D(d12p_on12.dev, &td, NULL, &tex);
   if (SUCCEEDED(create_hr) && tex != NULL)
      create_hr = d12p_on12.dev->lpVtbl->CreateRenderTargetView(d12p_on12.dev, (ID3D11Resource *)tex, NULL, &rtv);
   if (FAILED(vs_hr) || vs == NULL)
      step = "create";
   else if (FAILED(ps_hr) || ps == NULL)
      step = "create";
   else if (FAILED(rs_hr) || rs == NULL)
      step = "create";
   else if (FAILED(create_hr) || rtv == NULL)
      step = "create";
   if (step != NULL) {
      hr = FAILED(vs_hr) ? vs_hr : FAILED(ps_hr) ? ps_hr : FAILED(rs_hr) ? rs_hr : create_hr;
   } else {
      ID3D11RenderTargetView *targets[1];
      const unsigned char *center_px = pix + ((SIZE_T)32 * 64u + 32u) * 4u;

      targets[0] = rtv;
      d12p_on12.ctx->lpVtbl->ClearRenderTargetView(d12p_on12.ctx, rtv, black);
      d12p_on12.ctx->lpVtbl->OMSetRenderTargets(d12p_on12.ctx, 1, targets, NULL);
      memset(&vp, 0, sizeof(vp));
      vp.Width = 64.0f;
      vp.Height = 64.0f;
      vp.MinDepth = 0.0f;
      vp.MaxDepth = 1.0f;
      d12p_on12.ctx->lpVtbl->RSSetViewports(d12p_on12.ctx, 1, &vp);
      d12p_on12.ctx->lpVtbl->RSSetState(d12p_on12.ctx, rs);
      d12p_on12.ctx->lpVtbl->IASetPrimitiveTopology(d12p_on12.ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      d12p_on12.ctx->lpVtbl->VSSetShader(d12p_on12.ctx, vs, NULL, 0);
      d12p_on12.ctx->lpVtbl->PSSetShader(d12p_on12.ctx, ps, NULL, 0);
      d12p_on12.ctx->lpVtbl->Draw(d12p_on12.ctx, 3, 0);
      hr = d12p_on12_read_pixels(tex, 64, 64, pix, &wait_ms);
      if (FAILED(hr)) {
         step = "readback";
      } else if (memcmp(center_px, d12p_on12_px_clear_a, 4) != 0) {
         step = "readback";
         fx = 32;
         fy = 32;
         want = d12p_on12_px_clear_a;
         got = center_px;
      } else if (memcmp(pix, d12p_on12_px_black, 4) != 0) {
         step = "readback";
         want = d12p_on12_px_black;
         got = pix;
      }
   }
   printf(D12P_ON12_TAG " a%u test=%s vs_hr=0x%08lx ps_hr=0x%08lx rs_hr=0x%08lx create_hr=0x%08lx wait_ms=%u "
          "center=%u,%u,%u,%u corner=%u,%u,%u,%u\n",
          idx, name, (unsigned long)vs_hr, (unsigned long)ps_hr, (unsigned long)rs_hr,
          (unsigned long)create_hr, wait_ms,
          pix[((SIZE_T)32 * 64u + 32u) * 4u + 0], pix[((SIZE_T)32 * 64u + 32u) * 4u + 1],
          pix[((SIZE_T)32 * 64u + 32u) * 4u + 2], pix[((SIZE_T)32 * 64u + 32u) * 4u + 3], pix[0], pix[1],
          pix[2], pix[3]);
   if (step == NULL)
      d12p_test(name, 1, "");
   else if (got != NULL)
      d12p_on12_fail_pixel(name, fx, fy, want, got);
   else
      d12p_on12_fail_hr(name, step, hr);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (rtv != NULL)
      rtv->lpVtbl->Release(rtv);
   if (rs != NULL)
      rs->lpVtbl->Release(rs);
   if (vs != NULL)
      vs->lpVtbl->Release(vs);
   if (ps != NULL)
      ps->lpVtbl->Release(ps);
}

/* on12_compute：D3D11 用 DXBC 计算段把 256 个 uint 写成 3*i + 1，读回判每个元素与总和 */
static void
d12p_on12_compute(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const char *name = "on12_compute";
   D3D11_BUFFER_DESC bd;
   D3D11_UNORDERED_ACCESS_VIEW_DESC uavd;
   D3D11_MAPPED_SUBRESOURCE mp;
   ID3D11Buffer *buf = NULL, *stage = NULL;
   ID3D11UnorderedAccessView *uav = NULL, *none = NULL;
   ID3D11ComputeShader *cs = NULL;
   UINT vals[256];
   unsigned wait_ms = 0, bad = 0, first = 0, i;
   unsigned long long sum = 0;
   const char *step = NULL;
   HRESULT cs_hr = E_FAIL, create_hr = E_FAIL, uav_hr = E_FAIL, map_hr = E_FAIL, hr;

   (void)ctx;
   if (!d12p_on12_ready(name, idx, dev))
      return;
   memset(vals, 0, sizeof(vals));
   cs_hr = d12p_on12.dev->lpVtbl->CreateComputeShader(d12p_on12.dev, d12p_on12_dxbc_cs_5_0,
                                                     (SIZE_T)sizeof(d12p_on12_dxbc_cs_5_0), NULL, &cs);
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = (UINT)sizeof(vals);
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
   bd.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
   create_hr = d12p_on12.dev->lpVtbl->CreateBuffer(d12p_on12.dev, &bd, NULL, &buf);
   if (SUCCEEDED(create_hr) && buf != NULL) {
      memset(&uavd, 0, sizeof(uavd));
      uavd.Format = DXGI_FORMAT_R32_TYPELESS;
      uavd.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
      uavd.Buffer.NumElements = 256;
      uavd.Buffer.Flags = D3D11_BUFFER_UAV_FLAG_RAW;
      uav_hr = d12p_on12.dev->lpVtbl->CreateUnorderedAccessView(d12p_on12.dev, (ID3D11Resource *)buf, &uavd, &uav);
   }
   if (SUCCEEDED(create_hr) && buf != NULL) {
      bd.Usage = D3D11_USAGE_STAGING;
      bd.BindFlags = 0;
      bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      /* 暂存纹理只用来读回，不需要原始视图标志；带 ALLOW_RAW_VIEWS 又没有绑定位的缓冲
       * 由运行时拒绝（E_INVALIDARG） */
      bd.MiscFlags = 0;
      hr = d12p_on12.dev->lpVtbl->CreateBuffer(d12p_on12.dev, &bd, NULL, &stage);
      if (FAILED(hr))
         create_hr = hr;
   }
   if (FAILED(cs_hr) || cs == NULL)
      step = "create";
   else if (FAILED(create_hr) || stage == NULL)
      step = "create";
   else if (FAILED(uav_hr) || uav == NULL)
      step = "create";
   if (step != NULL) {
      hr = FAILED(cs_hr) ? cs_hr : FAILED(create_hr) ? create_hr : uav_hr;
   } else {
      ID3D11UnorderedAccessView *views[1];

      views[0] = uav;
      d12p_on12.ctx->lpVtbl->CSSetShader(d12p_on12.ctx, cs, NULL, 0);
      d12p_on12.ctx->lpVtbl->CSSetUnorderedAccessViews(d12p_on12.ctx, 0, 1, views, NULL);
      d12p_on12.ctx->lpVtbl->Dispatch(d12p_on12.ctx, 4, 1, 1);
      d12p_on12.ctx->lpVtbl->CSSetUnorderedAccessViews(d12p_on12.ctx, 0, 1, &none, NULL);
      d12p_on12.ctx->lpVtbl->CopyResource(d12p_on12.ctx, (ID3D11Resource *)stage, (ID3D11Resource *)buf);
      hr = d12p_share11_flush_wait(d12p_on12.dev1, d12p_on12.ctx, &wait_ms);
      if (hr != S_OK) {
         step = "run";
         hr = FAILED(hr) ? hr : E_FAIL;
      } else {
         memset(&mp, 0, sizeof(mp));
         map_hr = d12p_on12.ctx->lpVtbl->Map(d12p_on12.ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &mp);
         if (FAILED(map_hr) || mp.pData == NULL) {
            step = "readback";
            hr = FAILED(map_hr) ? map_hr : E_FAIL;
         } else {
            memcpy(vals, mp.pData, sizeof(vals));
            d12p_on12.ctx->lpVtbl->Unmap(d12p_on12.ctx, (ID3D11Resource *)stage, 0);
            for (i = 0; i < 256u; i++) {
               sum += vals[i];
               if (vals[i] != 3u * i + 1u) {
                  if (bad == 0)
                     first = i;
                  bad++;
               }
            }
            if (bad != 0) {
               step = "readback";
               hr = E_FAIL;
            }
         }
      }
   }
   printf(D12P_ON12_TAG " a%u test=%s cs_hr=0x%08lx create_hr=0x%08lx uav_hr=0x%08lx map_hr=0x%08lx "
          "wait_ms=%u sum=%llu out255=%u diff=%u first=%u\n",
          idx, name, (unsigned long)cs_hr, (unsigned long)create_hr, (unsigned long)uav_hr,
          (unsigned long)map_hr, wait_ms, sum, vals[255], bad, first);
   if (step == NULL)
      d12p_test(name, 1, "");
   else
      d12p_on12_fail_hr(name, step, hr);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (stage != NULL)
      stage->lpVtbl->Release(stage);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (cs != NULL)
      cs->lpVtbl->Release(cs);
}

/* on12_query：D3D11 的事件查询与时间戳不连续查询各一次，GetData 须在 5 秒内返回 S_OK */
static void
d12p_on12_query(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   const char *name = "on12_query";
   D3D11_QUERY_DESC qd;
   ID3D11Query *evq = NULL, *djq = NULL;
   D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
   unsigned ev_wait = 0, dj_wait = 0;
   const char *step = NULL;
   HRESULT ev_hr = E_FAIL, dj_hr = E_FAIL, create_hr = E_FAIL, hr;

   (void)ctx;
   if (!d12p_on12_ready(name, idx, dev))
      return;
   memset(&dj, 0, sizeof(dj));
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   create_hr = d12p_on12.dev->lpVtbl->CreateQuery(d12p_on12.dev, &qd, &evq);
   if (SUCCEEDED(create_hr) && evq != NULL) {
      qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
      create_hr = d12p_on12.dev->lpVtbl->CreateQuery(d12p_on12.dev, &qd, &djq);
   }
   if (FAILED(create_hr) || evq == NULL || djq == NULL) {
      step = "create";
      hr = FAILED(create_hr) ? create_hr : E_FAIL;
   } else {
      d12p_on12.ctx->lpVtbl->Begin(d12p_on12.ctx, (ID3D11Asynchronous *)djq);
      d12p_on12.ctx->lpVtbl->End(d12p_on12.ctx, (ID3D11Asynchronous *)djq);
      d12p_on12.ctx->lpVtbl->End(d12p_on12.ctx, (ID3D11Asynchronous *)evq);
      d12p_on12.ctx->lpVtbl->Flush(d12p_on12.ctx);
      ev_hr = d12p_on12_wait_query((ID3D11Asynchronous *)evq, NULL, 0, &ev_wait);
      dj_hr = d12p_on12_wait_query((ID3D11Asynchronous *)djq, &dj, (UINT)sizeof(dj), &dj_wait);
      if (ev_hr != S_OK || dj_hr != S_OK) {
         step = "run";
         hr = ev_hr != S_OK ? ev_hr : dj_hr;
      }
   }
   printf(D12P_ON12_TAG " a%u test=%s create_hr=0x%08lx event_hr=0x%08lx event_ms=%u disjoint_hr=0x%08lx "
          "disjoint_ms=%u frequency=%llu disjoint=%d\n",
          idx, name, (unsigned long)create_hr, (unsigned long)ev_hr, ev_wait, (unsigned long)dj_hr, dj_wait,
          (unsigned long long)dj.Frequency, (int)dj.Disjoint);
   if (step == NULL)
      d12p_test(name, 1, "");
   else
      d12p_on12_fail_hr(name, step, hr);
   if (evq != NULL)
      evq->lpVtbl->Release(evq);
   if (djq != NULL)
      djq->lpVtbl->Release(djq);
}

/* ---- -share：映射层的共享资源 ---------------------------------------------------- */

/* 前五项的建立参数。color 是清除用的浮点值，px 是读回时的期望字节：B8G8R8A8 与
 * R8G8B8A8 的字节次序不同。mips 为 1 时按整张一个颜色，levels 为 1 时逐级清成各自的
 * 颜色（见 d12p_on12s_level_color 与 d12p_on12s_want_level）。 */
typedef struct D12P_ON12S_CASE {
   const char *name;
   DXGI_FORMAT fmt;
   unsigned w, h, mips;
   UINT bind;
   UINT misc;
   float color[4];
   unsigned char px[4];
   int nt;           /* 1 = NT 句柄（CreateSharedHandle 与 OpenSharedResource1） */
   int keyed;        /* 1 = 带键控互斥 */
   int uav;          /* 1 = 用 ClearUnorderedAccessViewUint 写 */
   int levels;       /* 1 = 逐级清成 (32k,255-32k,64,255) */
} D12P_ON12S_CASE;

static const D12P_ON12S_CASE d12p_on12s_cases[5] = {
   /* on12s_rt_nt：clear_a 是 (0.2,0.4,0.6,1.0)，B8G8R8A8 的字节是 B、G、R、A */
   { "on12s_rt_nt", DXGI_FORMAT_B8G8R8A8_UNORM, 256, 256, 1,
     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
     D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE,
     { 0.2f, 0.4f, 0.6f, 1.0f }, { 153, 102, 51, 255 }, 1, 0, 0, 0 },
   /* on12s_rt_kmt：同上，杂项位只有 SHARED（旧式句柄） */
   { "on12s_rt_kmt", DXGI_FORMAT_B8G8R8A8_UNORM, 256, 256, 1,
     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, D3D11_RESOURCE_MISC_SHARED,
     { 0.2f, 0.4f, 0.6f, 1.0f }, { 153, 102, 51, 255 }, 0, 0, 0, 0 },
   /* on12s_keyed：同上，带键控互斥 */
   { "on12s_keyed", DXGI_FORMAT_B8G8R8A8_UNORM, 256, 256, 1,
     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
     D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX | D3D11_RESOURCE_MISC_SHARED_NTHANDLE,
     { 0.2f, 0.4f, 0.6f, 1.0f }, { 153, 102, 51, 255 }, 1, 1, 0, 0 },
   /* on12s_uav：uint 清除值按 R、G、B、A 给，R8G8B8A8 的字节就是这四个数 */
   { "on12s_uav", DXGI_FORMAT_R8G8B8A8_UNORM, 256, 256, 1,
     D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE,
     D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE,
     { 0.0f, 0.0f, 0.0f, 0.0f }, { 51, 102, 153, 255 }, 1, 0, 1, 0 },
   /* on12s_mips：7 级 mip，逐级清 */
   { "on12s_mips", DXGI_FORMAT_R8G8B8A8_UNORM, 64, 64, 7,
     D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
     D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE,
     { 0.0f, 0.0f, 0.0f, 0.0f }, { 0, 0, 0, 0 }, 1, 0, 0, 1 },
};

/* 第 k 级 mip 的清除色，与 d12p_on12s_want_level 是同一组值 */
static void
d12p_on12s_level_color(unsigned k, float out[4])
{
   out[0] = (float)(32u * k) / 255.0f;
   out[1] = (float)(255u - 32u * k) / 255.0f;
   out[2] = 64.0f / 255.0f;
   out[3] = 1.0f;
}

/* 第 k 级 mip 的期望像素 (32k, 255-32k, 64, 255)，R8G8B8A8 的字节次序 */
static void
d12p_on12s_want_level(unsigned k, unsigned char out[4])
{
   out[0] = (unsigned char)(32u * k);
   out[1] = (unsigned char)(255u - 32u * k);
   out[2] = 64;
   out[3] = 255;
}

/* 原生 D3D11 按句柄打开：NT 句柄走 ID3D11Device1::OpenSharedResource1，旧式句柄走
 * ID3D11Device::OpenSharedResource */
static HRESULT
d12p_on12s_open11(ID3D11Device1 *dev11, HANDLE h, int nt, ID3D11Texture2D **out)
{
   *out = NULL;
   if (nt)
      return dev11->lpVtbl->OpenSharedResource1(dev11, h, &IID_ID3D11Texture2D, (void **)out);
   return dev11->lpVtbl->OpenSharedResource(dev11, h, &IID_ID3D11Texture2D, (void **)out);
}

/* 旧式共享句柄：IDXGIResource::GetSharedHandle（不带 NTHANDLE 的纹理才有这个接口）。
 * 返回的句柄不归调用方关闭 */
static HRESULT
d12p_on12s_legacy_handle(ID3D11Texture2D *tex, HANDLE *out)
{
   IDXGIResource *res = NULL;
   HRESULT hr;

   *out = NULL;
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res);
   if (FAILED(hr) || res == NULL)
      return SUCCEEDED(hr) ? E_FAIL : hr;
   hr = res->lpVtbl->GetSharedHandle(res, out);
   res->lpVtbl->Release(res);
   return hr;
}

/* 原生设备把一张共享纹理整资源拷进暂存纹理并等完；*out_stage 归调用方释放。
 * 回 S_OK 之后调用方按子资源映射读回，*out_wait 记等待的毫秒数 */
static HRESULT
d12p_on12s_stage11(ID3D11Device1 *dev11, ID3D11DeviceContext *ctx11, ID3D11Texture2D *tex,
                   ID3D11Texture2D **out_stage, unsigned *out_wait)
{
   D3D11_TEXTURE2D_DESC td, stg;
   HRESULT hr;

   *out_stage = NULL;
   *out_wait = 0;
   tex->lpVtbl->GetDesc(tex, &td);
   stg = td;
   stg.Usage = D3D11_USAGE_STAGING;
   stg.BindFlags = 0;
   stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   stg.MiscFlags = 0;
   hr = dev11->lpVtbl->CreateTexture2D(dev11, &stg, NULL, out_stage);
   if (FAILED(hr) || *out_stage == NULL)
      return FAILED(hr) ? hr : E_FAIL;
   ctx11->lpVtbl->CopyResource(ctx11, (ID3D11Resource *)*out_stage, (ID3D11Resource *)tex);
   hr = d12p_share11_flush_wait(dev11, ctx11, out_wait);
   if (hr != S_OK) {
      (*out_stage)->lpVtbl->Release(*out_stage);
      *out_stage = NULL;
      return FAILED(hr) ? hr : E_FAIL;
   }
   return S_OK;
}

/* 映射暂存纹理的子资源 sub，与一种颜色比对宽 w×高 h（每像素 4 字节）。回不符的像素数，
 * 首个坏像素的坐标写 *out_x 与 *out_y，映射的 hr 写 *out_map_hr */
static unsigned
d12p_on12s_diff_sub(ID3D11DeviceContext *ctx11, ID3D11Texture2D *stage, unsigned sub, unsigned w,
                    unsigned h, const unsigned char want[4], unsigned *out_x, unsigned *out_y,
                    HRESULT *out_map_hr)
{
   D3D11_MAPPED_SUBRESOURCE mp;
   unsigned bad = 0;

   memset(&mp, 0, sizeof(mp));
   *out_x = 0;
   *out_y = 0;
   *out_map_hr = ctx11->lpVtbl->Map(ctx11, (ID3D11Resource *)stage, sub, D3D11_MAP_READ, 0, &mp);
   if (FAILED(*out_map_hr) || mp.pData == NULL) {
      *out_map_hr = FAILED(*out_map_hr) ? *out_map_hr : E_FAIL;
      return w * h; /* 一个像素也没有读到，按整张不符计 */
   }
   for (unsigned y = 0; y < h; y++) {
      const unsigned char *line = (const unsigned char *)mp.pData + (SIZE_T)y * mp.RowPitch;

      for (unsigned x = 0; x < w; x++)
         if (memcmp(line + (SIZE_T)x * 4u, want, 4u) != 0) {
            if (bad == 0) {
               *out_x = x;
               *out_y = y;
            }
            bad++;
         }
   }
   ctx11->lpVtbl->Unmap(ctx11, (ID3D11Resource *)stage, sub);
   return bad;
}

/* 前五项的公共流程：D3D11On12 设备按用例的描述建一张共享纹理，按用例写内容，Flush 并
 * 等完，取句柄，原生 D3D11 设备打开，拷进暂存纹理，逐级比对。写内容（清除、键控互斥的
 * 取与放、等完）算 create 一步。打开被运行时拒绝时 SKIP 与 reason=runtime_open，不计入
 * 失败；其余失败记 FAIL 并写是哪一步。 */
static void
d12p_on12s_case(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx, const D12P_ON12S_CASE *c)
{
   D3D11_TEXTURE2D_DESC td;
   D3D11_RENDER_TARGET_VIEW_DESC rtv_desc;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex = NULL, *opened = NULL, *stage = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11UnorderedAccessView *uav = NULL;
   IDXGIKeyedMutex *km12 = NULL, *km11 = NULL;
   HANDLE h = NULL;
   unsigned fl11 = 0, wait_ms = 0, wait11_ms = 0, first_x = 0, first_y = 0, diff = 0;
   char d11why[128] = "";
   char lock_txt[32], unlock_txt[32];
   const char *step = NULL;
   HRESULT create_hr = E_FAIL, view_hr = E_FAIL, km_hr = E_FAIL, lock_hr = E_FAIL,
           wait_hr = E_FAIL, unlock_hr = E_FAIL, handle_hr = E_FAIL, open_hr = E_FAIL,
           stage_hr = E_FAIL, lock11_hr = S_OK, unlock11_hr = S_OK, map_hr = S_OK, hr = E_FAIL;
   int skipped = 0;

   if (!d12p_on12_ready(c->name, idx, dev))
      return;
   if (!d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why))) {
      char reason[176];

      snprintf(reason, sizeof(reason), "no_d3d11 %s", d11why);
      printf(D12P_ON12_TAG " a%u test=%s native=%s\n", idx, c->name, d11why);
      d12p_test_skip(c->name, idx, reason);
      return;
   }
   memset(&td, 0, sizeof(td));
   td.Width = c->w;
   td.Height = c->h;
   td.MipLevels = c->mips;
   td.ArraySize = 1;
   td.Format = c->fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = c->bind;
   td.MiscFlags = c->misc;
   create_hr = d12p_on12.dev->lpVtbl->CreateTexture2D(d12p_on12.dev, &td, NULL, &tex);
   if (FAILED(create_hr) || tex == NULL) {
      step = "create";
      hr = FAILED(create_hr) ? create_hr : E_FAIL;
   }
   if (step == NULL && c->keyed) {
      km_hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIKeyedMutex, (void **)&km12);
      if (FAILED(km_hr) || km12 == NULL) {
         step = "create";
         hr = FAILED(km_hr) ? km_hr : E_FAIL;
      } else {
         /* 键控互斥的等待超时是 WAIT_TIMEOUT（0x102），按 S_OK 判不按 SUCCEEDED */
         lock_hr = km12->lpVtbl->AcquireSync(km12, 0, 5000);
         if (lock_hr != S_OK) {
            step = "create";
            hr = lock_hr;
         }
      }
   }
   if (step == NULL) {
      if (c->uav) {
         UINT clear_u[4] = { 51, 102, 153, 255 };

         view_hr = d12p_on12.dev->lpVtbl->CreateUnorderedAccessView(d12p_on12.dev, (ID3D11Resource *)tex,
                                                                   NULL, &uav);
         if (FAILED(view_hr) || uav == NULL) {
            step = "create";
            hr = FAILED(view_hr) ? view_hr : E_FAIL;
         } else {
            d12p_on12.ctx->lpVtbl->ClearUnorderedAccessViewUint(d12p_on12.ctx, uav, clear_u);
         }
      } else if (c->levels) {
         for (unsigned k = 0; k < c->mips && step == NULL; k++) {
            float color[4];

            d12p_on12s_level_color(k, color);
            memset(&rtv_desc, 0, sizeof(rtv_desc));
            rtv_desc.Format = c->fmt;
            rtv_desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
            rtv_desc.Texture2D.MipSlice = k;
            view_hr = d12p_on12.dev->lpVtbl->CreateRenderTargetView(d12p_on12.dev, (ID3D11Resource *)tex,
                                                                    &rtv_desc, &rtv);
            if (FAILED(view_hr) || rtv == NULL) {
               step = "create";
               hr = FAILED(view_hr) ? view_hr : E_FAIL;
               break;
            }
            d12p_on12.ctx->lpVtbl->ClearRenderTargetView(d12p_on12.ctx, rtv, color);
            rtv->lpVtbl->Release(rtv);
            rtv = NULL;
         }
      } else {
         view_hr = d12p_on12.dev->lpVtbl->CreateRenderTargetView(d12p_on12.dev, (ID3D11Resource *)tex, NULL,
                                                                &rtv);
         if (FAILED(view_hr) || rtv == NULL) {
            step = "create";
            hr = FAILED(view_hr) ? view_hr : E_FAIL;
         } else {
            d12p_on12.ctx->lpVtbl->ClearRenderTargetView(d12p_on12.ctx, rtv, c->color);
         }
      }
   }
   if (step == NULL) {
      wait_hr = d12p_share11_flush_wait(d12p_on12.dev1, d12p_on12.ctx, &wait_ms);
      if (wait_hr != S_OK) {
         step = "create";
         hr = wait_hr;
      }
   }
   if (step == NULL && km12 != NULL) {
      unlock_hr = km12->lpVtbl->ReleaseSync(km12, 1);
      if (FAILED(unlock_hr)) {
         step = "create";
         hr = unlock_hr;
      }
   }
   if (step == NULL) {
      handle_hr = c->nt ? d12p_share11_handle(tex, &h) : d12p_on12s_legacy_handle(tex, &h);
      if (FAILED(handle_hr) || h == NULL) {
         step = "handle";
         hr = FAILED(handle_hr) ? handle_hr : E_FAIL;
      }
   }
   if (step == NULL) {
      open_hr = d12p_on12s_open11(dev11, h, c->nt, &opened);
      if (FAILED(open_hr) || opened == NULL) {
         open_hr = FAILED(open_hr) ? open_hr : E_FAIL;
         skipped = 1;
      }
   }
   if (step == NULL && !skipped && c->keyed) {
      lock11_hr = opened->lpVtbl->QueryInterface(opened, &IID_IDXGIKeyedMutex, (void **)&km11);
      if (FAILED(lock11_hr) || km11 == NULL) {
         step = "compare";
         hr = FAILED(lock11_hr) ? lock11_hr : E_FAIL;
      } else {
         lock11_hr = km11->lpVtbl->AcquireSync(km11, 1, 5000);
         if (lock11_hr != S_OK) {
            step = "compare";
            hr = lock11_hr;
         }
      }
   }
   if (step == NULL && !skipped) {
      stage_hr = d12p_on12s_stage11(dev11, ctx11, opened, &stage, &wait11_ms);
      if (FAILED(stage_hr) || stage == NULL) {
         step = "compare";
         hr = FAILED(stage_hr) ? stage_hr : E_FAIL;
      } else {
         for (unsigned k = 0; k < c->mips; k++) {
            unsigned char want[4];
            const unsigned w = c->w >> k, h = c->h >> k;

            if (c->levels)
               d12p_on12s_want_level(k, want);
            else
               memcpy(want, c->px, 4);
            diff += d12p_on12s_diff_sub(ctx11, stage, k, w, h, want, &first_x, &first_y, &map_hr);
            if (FAILED(map_hr)) {
               step = "compare";
               hr = map_hr;
               break;
            }
         }
      }
   }
   if (km11 != NULL)
      unlock11_hr = km11->lpVtbl->ReleaseSync(km11, 0);
   /* 无键控互斥的项不取也不放，明细行的两格写 - */
   if (c->keyed) {
      snprintf(lock_txt, sizeof(lock_txt), "0x%08lx", (unsigned long)lock11_hr);
      snprintf(unlock_txt, sizeof(unlock_txt), "0x%08lx", (unsigned long)unlock11_hr);
   } else {
      snprintf(lock_txt, sizeof(lock_txt), "-");
      snprintf(unlock_txt, sizeof(unlock_txt), "-");
   }
   printf(D12P_ON12_TAG " a%u test=%s fmt=%s size=%ux%u mips=%u misc=0x%x nt=%d keyed=%d uav=%d "
          "d3d11_fl=0x%x create_hr=0x%08lx view_hr=0x%08lx wait_hr=0x%08lx wait_ms=%u "
          "handle_hr=0x%08lx open_hr=0x%08lx stage_hr=0x%08lx wait11_ms=%u lock11_hr=%s "
          "unlock11_hr=%s map_hr=0x%08lx diff=%u first=%u,%u\n",
          idx, c->name, d12p_tex_format_name(c->fmt), c->w, c->h, c->mips, c->misc, c->nt, c->keyed,
          c->uav, fl11, (unsigned long)create_hr, (unsigned long)view_hr, (unsigned long)wait_hr,
          wait_ms, (unsigned long)handle_hr, (unsigned long)open_hr, (unsigned long)stage_hr,
          wait11_ms, lock_txt, unlock_txt, (unsigned long)map_hr, diff, first_x, first_y);
   if (skipped) {
      char reason[96];

      snprintf(reason, sizeof(reason), "runtime_open hr=0x%08lx", (unsigned long)open_hr);
      d12p_test_skip(c->name, idx, reason);
   } else if (step != NULL) {
      d12p_on12_fail_hr(c->name, step, hr);
   } else if (diff != 0) {
      char why[160];

      snprintf(why, sizeof(why), "step=compare diff=%u first=%u,%u", diff, first_x, first_y);
      d12p_test(c->name, 0, why);
      if (d12p_on12_fail == NULL)
         d12p_on12_fail = c->name;
   } else {
      d12p_test(c->name, 1, "");
   }
   if (h != NULL && c->nt)
      CloseHandle(h);
   if (stage != NULL)
      stage->lpVtbl->Release(stage);
   if (opened != NULL)
      opened->lpVtbl->Release(opened);
   if (tex != NULL)
      tex->lpVtbl->Release(tex);
   if (rtv != NULL)
      rtv->lpVtbl->Release(rtv);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (km12 != NULL)
      km12->lpVtbl->Release(km12);
   if (km11 != NULL)
      km11->lpVtbl->Release(km11);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

static void
d12p_on12s_rt_nt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   d12p_on12s_case(idx, dev, ctx, &d12p_on12s_cases[0]);
}

static void
d12p_on12s_rt_kmt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   d12p_on12s_case(idx, dev, ctx, &d12p_on12s_cases[1]);
}

static void
d12p_on12s_keyed(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   d12p_on12s_case(idx, dev, ctx, &d12p_on12s_cases[2]);
}

static void
d12p_on12s_uav(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   d12p_on12s_case(idx, dev, ctx, &d12p_on12s_cases[3]);
}

static void
d12p_on12s_mips(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   d12p_on12s_case(idx, dev, ctx, &d12p_on12s_cases[4]);
}

/* on12s_from11：反过来。原生 D3D11 建 256×256 B8G8R8A8_UNORM（RT | SRV，SHARED |
 * NTHANDLE），清成 (0.8,0.6,0.4,1.0) 并等完，取 NT 句柄；D3D11On12 设备
 * OpenSharedResource1 打开，拷进暂存纹理读回 */
static void
d12p_on12s_from11(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const float color[4] = { 0.8f, 0.6f, 0.4f, 1.0f };
   const char *name = "on12s_from11";
   D3D11_TEXTURE2D_DESC td;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Texture2D *tex11 = NULL, *opened = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   HANDLE nt = NULL;
   unsigned char pix[256u * 256u * 4u];
   unsigned fl11 = 0, wait_ms = 0, wait11_ms = 0, x = 0, y = 0, bad = 0;
   char d11why[128] = "";
   const char *step = NULL;
   HRESULT create_hr = E_FAIL, view_hr = E_FAIL, wait_hr = E_FAIL, handle_hr = E_FAIL,
           open_hr = E_FAIL, read_hr = E_FAIL, hr = E_FAIL;
   int skipped = 0;

   if (!d12p_on12_ready(name, idx, dev))
      return;
   if (!d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why))) {
      char reason[176];

      snprintf(reason, sizeof(reason), "no_d3d11 %s", d11why);
      printf(D12P_ON12_TAG " a%u test=%s native=%s\n", idx, name, d11why);
      d12p_test_skip(name, idx, reason);
      return;
   }
   memset(pix, 0, sizeof(pix));
   memset(&td, 0, sizeof(td));
   td.Width = 256;
   td.Height = 256;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
   create_hr = dev11->lpVtbl->CreateTexture2D(dev11, &td, NULL, &tex11);
   if (SUCCEEDED(create_hr) && tex11 != NULL)
      view_hr = dev11->lpVtbl->CreateRenderTargetView(dev11, (ID3D11Resource *)tex11, NULL, &rtv);
   if (FAILED(create_hr) || tex11 == NULL) {
      step = "create";
      hr = FAILED(create_hr) ? create_hr : E_FAIL;
   } else if (FAILED(view_hr) || rtv == NULL) {
      step = "create";
      hr = FAILED(view_hr) ? view_hr : E_FAIL;
   } else {
      ctx11->lpVtbl->ClearRenderTargetView(ctx11, rtv, color);
      wait_hr = d12p_share11_flush_wait(dev11, ctx11, &wait_ms);
      if (wait_hr != S_OK) {
         step = "create";
         hr = wait_hr;
      }
   }
   if (step == NULL) {
      handle_hr = d12p_share11_handle(tex11, &nt);
      if (FAILED(handle_hr) || nt == NULL) {
         step = "handle";
         hr = FAILED(handle_hr) ? handle_hr : E_FAIL;
      }
   }
   if (step == NULL) {
      open_hr = d12p_on12.dev1->lpVtbl->OpenSharedResource1(d12p_on12.dev1, nt, &IID_ID3D11Texture2D,
                                                            (void **)&opened);
      if (FAILED(open_hr) || opened == NULL) {
         open_hr = FAILED(open_hr) ? open_hr : E_FAIL;
         skipped = 1;
      }
   }
   if (step == NULL && !skipped) {
      read_hr = d12p_on12_read_pixels(opened, 256, 256, pix, &wait11_ms);
      if (FAILED(read_hr)) {
         step = "compare";
         hr = read_hr;
      } else {
         bad = d12p_on12_diff_pixels(pix, 256, 256, d12p_on12_px_clear_b, &x, &y);
      }
   }
   printf(D12P_ON12_TAG " a%u test=%s fmt=%s size=256x256 misc=0x%x d3d11_fl=0x%x "
          "create_hr=0x%08lx view_hr=0x%08lx wait_hr=0x%08lx wait_ms=%u handle_hr=0x%08lx "
          "open_hr=0x%08lx read_hr=0x%08lx wait11_ms=%u diff=%u first=%u,%u\n",
          idx, name, d12p_tex_format_name(DXGI_FORMAT_B8G8R8A8_UNORM), td.MiscFlags, fl11,
          (unsigned long)create_hr, (unsigned long)view_hr, (unsigned long)wait_hr, wait_ms,
          (unsigned long)handle_hr, (unsigned long)open_hr, (unsigned long)read_hr, wait11_ms, bad,
          x, y);
   if (skipped) {
      char reason[96];

      snprintf(reason, sizeof(reason), "runtime_open hr=0x%08lx", (unsigned long)open_hr);
      d12p_test_skip(name, idx, reason);
   } else if (step != NULL) {
      d12p_on12_fail_hr(name, step, hr);
   } else if (bad != 0) {
      char why[160];

      snprintf(why, sizeof(why), "step=compare first=%u,%u want=%u,%u,%u,%u got=%u,%u,%u,%u", x, y,
               d12p_on12_px_clear_b[0], d12p_on12_px_clear_b[1], d12p_on12_px_clear_b[2],
               d12p_on12_px_clear_b[3], pix[((SIZE_T)y * 256u + x) * 4u + 0],
               pix[((SIZE_T)y * 256u + x) * 4u + 1], pix[((SIZE_T)y * 256u + x) * 4u + 2],
               pix[((SIZE_T)y * 256u + x) * 4u + 3]);
      d12p_test(name, 0, why);
      if (d12p_on12_fail == NULL)
         d12p_on12_fail = name;
   } else {
      d12p_test(name, 1, "");
   }
   if (nt != NULL)
      CloseHandle(nt);
   if (opened != NULL)
      opened->lpVtbl->Release(opened);
   if (rtv != NULL)
      rtv->lpVtbl->Release(rtv);
   if (tex11 != NULL)
      tex11->lpVtbl->Release(tex11);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

/* on12s_buf_kmt：缓冲一路，其余各项都是纹理。D3D11On12 建一条 1024 字节（256 个 R32_UINT）
 * 的缓冲，绑 UAV 与 SRV、带 SHARED，建时交一份逐元素的初值（第 i 个元素是 7i+3），
 * Flush 并等完；取旧式共享句柄（IDXGIResource::GetSharedHandle），原生 D3D11 按
 * IID_ID3D11Buffer 打开，在打开到的缓冲上建 SRV 与 UAV（打开一路的绑定位除缓冲四位外还有
 * 这两位），再拷进暂存缓冲逐元素比对 256 个 uint。缓冲没有图像布局，打开一路按字节数展开，
 * 与纹理的布局换算无关。
 *
 * 这里用旧式句柄而不是 NT 句柄：D3D11 的 NT 句柄共享不支持缓冲，带
 * D3D11_RESOURCE_MISC_SHARED_NTHANDLE 的 CreateBuffer 回 E_INVALIDARG（实测
 * 0x80070057，WARP 与硬件驱动同一份 D3D11 校验），旧式 MISC_SHARED 才建得出来 */
static void
d12p_on12s_buf_kmt(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   UINT want[256];
   D3D11_SUBRESOURCE_DATA init;
   const char *name = "on12s_buf_kmt";
   D3D11_BUFFER_DESC bd, stg;
   D3D11_SHADER_RESOURCE_VIEW_DESC sd;
   D3D11_UNORDERED_ACCESS_VIEW_DESC ud;
   D3D11_MAPPED_SUBRESOURCE mp;
   ID3D11Device1 *dev11 = NULL;
   ID3D11DeviceContext *ctx11 = NULL;
   ID3D11Buffer *buf = NULL, *opened = NULL, *stage = NULL;
   ID3D11UnorderedAccessView *uav = NULL, *uav11 = NULL;
   ID3D11ShaderResourceView *srv11 = NULL;
   IDXGIResource *res1 = NULL;
   HANDLE h = NULL;
   UINT first_got = 0;
   unsigned fl11 = 0, wait_ms = 0, wait11_ms = 0, bad = 0, first = 0;
   char d11why[128] = "";
   const char *step = NULL;
   HRESULT create_hr = E_FAIL, view_hr = E_FAIL, wait_hr = E_FAIL, handle_hr = E_FAIL,
           open_hr = E_FAIL, srv_hr = E_FAIL, uav_hr = E_FAIL, stage_hr = E_FAIL,
           read_hr = E_FAIL, hr = E_FAIL;
   int skipped = 0;

   if (!d12p_on12_ready(name, idx, dev))
      return;
   if (!d12p_share11_device(ctx, &dev11, &ctx11, &fl11, d11why, sizeof(d11why))) {
      char reason[176];

      snprintf(reason, sizeof(reason), "no_d3d11 %s", d11why);
      printf(D12P_ON12_TAG " a%u test=%s native=%s\n", idx, name, d11why);
      d12p_test_skip(name, idx, reason);
      return;
   }
   for (unsigned i = 0; i < 256; i++)
      want[i] = 7u * i + 3u;
   memset(&init, 0, sizeof(init));
   init.pSysMem = want;
   init.SysMemPitch = 0;
   init.SysMemSlicePitch = 0;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 1024;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS;
   bd.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   memset(&sd, 0, sizeof(sd));
   sd.Format = DXGI_FORMAT_R32_UINT;
   sd.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
   sd.Buffer.FirstElement = 0;
   sd.Buffer.NumElements = 256;
   memset(&ud, 0, sizeof(ud));
   ud.Format = DXGI_FORMAT_R32_UINT;
   ud.ViewDimension = D3D11_UAV_DIMENSION_BUFFER;
   ud.Buffer.FirstElement = 0;
   ud.Buffer.NumElements = 256;
   create_hr = d12p_on12.dev->lpVtbl->CreateBuffer(d12p_on12.dev, &bd, &init, &buf);
   if (FAILED(create_hr) || buf == NULL) {
      step = "create";
      hr = FAILED(create_hr) ? create_hr : E_FAIL;
   }
   if (step == NULL) {
      view_hr = d12p_on12.dev->lpVtbl->CreateUnorderedAccessView(d12p_on12.dev, (ID3D11Resource *)buf,
                                                                &ud, &uav);
      if (FAILED(view_hr) || uav == NULL) {
         step = "create";
         hr = FAILED(view_hr) ? view_hr : E_FAIL;
      }
   }
   if (step == NULL) {
      wait_hr = d12p_share11_flush_wait(d12p_on12.dev1, d12p_on12.ctx, &wait_ms);
      if (wait_hr != S_OK) {
         step = "create";
         hr = wait_hr;
      }
   }
   if (step == NULL) {
      /* 旧式共享句柄：IDXGIResource::GetSharedHandle，返回的句柄不归调用方关闭 */
      handle_hr = buf->lpVtbl->QueryInterface(buf, &IID_IDXGIResource, (void **)&res1);
      if (SUCCEEDED(handle_hr) && res1 != NULL)
         handle_hr = res1->lpVtbl->GetSharedHandle(res1, &h);
      if (FAILED(handle_hr) || h == NULL) {
         step = "handle";
         hr = FAILED(handle_hr) ? handle_hr : E_FAIL;
      }
   }
   if (step == NULL) {
      open_hr = dev11->lpVtbl->OpenSharedResource(dev11, h, &IID_ID3D11Buffer, (void **)&opened);
      if (FAILED(open_hr) || opened == NULL) {
         open_hr = FAILED(open_hr) ? open_hr : E_FAIL;
         skipped = 1;
      }
   }
   if (step == NULL && !skipped) {
      srv_hr = dev11->lpVtbl->CreateShaderResourceView(dev11, (ID3D11Resource *)opened, &sd, &srv11);
      uav_hr = dev11->lpVtbl->CreateUnorderedAccessView(dev11, (ID3D11Resource *)opened, &ud, &uav11);
      if (FAILED(srv_hr) || srv11 == NULL || FAILED(uav_hr) || uav11 == NULL) {
         step = "view";
         hr = FAILED(srv_hr) || srv11 == NULL ? srv_hr : uav_hr;
         if (hr == S_OK)
            hr = E_FAIL;
      }
   }
   if (step == NULL && !skipped) {
      stg = bd;
      stg.Usage = D3D11_USAGE_STAGING;
      stg.BindFlags = 0;
      stg.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      stg.MiscFlags = 0;
      stage_hr = dev11->lpVtbl->CreateBuffer(dev11, &stg, NULL, &stage);
      if (FAILED(stage_hr) || stage == NULL) {
         step = "compare";
         hr = FAILED(stage_hr) ? stage_hr : E_FAIL;
      } else {
         ctx11->lpVtbl->CopyResource(ctx11, (ID3D11Resource *)stage, (ID3D11Resource *)opened);
         stage_hr = d12p_share11_flush_wait(dev11, ctx11, &wait11_ms);
         if (stage_hr != S_OK) {
            step = "compare";
            hr = stage_hr;
         }
      }
   }
   if (step == NULL && !skipped) {
      memset(&mp, 0, sizeof(mp));
      read_hr = ctx11->lpVtbl->Map(ctx11, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &mp);
      if (FAILED(read_hr) || mp.pData == NULL) {
         read_hr = FAILED(read_hr) ? read_hr : E_FAIL;
         step = "compare";
         hr = read_hr;
      } else {
         const UINT *got = (const UINT *)mp.pData;

         for (unsigned i = 0; i < 256; i++)
            if (got[i] != want[i]) {
               if (bad == 0) {
                  first = i;
                  first_got = got[i];
               }
               bad++;
            }
         ctx11->lpVtbl->Unmap(ctx11, (ID3D11Resource *)stage, 0);
      }
   }
   printf(D12P_ON12_TAG " a%u test=%s bytes=1024 elems=256 fmt=R32_UINT bind=0x%x misc=0x%x "
          "d3d11_fl=0x%x create_hr=0x%08lx view_hr=0x%08lx wait_hr=0x%08lx wait_ms=%u "
          "handle_hr=0x%08lx open_hr=0x%08lx srv_hr=0x%08lx uav_hr=0x%08lx stage_hr=0x%08lx "
          "wait11_ms=%u read_hr=0x%08lx diff=%u first=%u\n",
          idx, name, bd.BindFlags, bd.MiscFlags, fl11, (unsigned long)create_hr,
          (unsigned long)view_hr, (unsigned long)wait_hr, wait_ms, (unsigned long)handle_hr,
          (unsigned long)open_hr, (unsigned long)srv_hr, (unsigned long)uav_hr,
          (unsigned long)stage_hr, wait11_ms, (unsigned long)read_hr, bad, first);
   if (skipped) {
      char reason[96];

      snprintf(reason, sizeof(reason), "runtime_open hr=0x%08lx", (unsigned long)open_hr);
      d12p_test_skip(name, idx, reason);
   } else if (step != NULL) {
      d12p_on12_fail_hr(name, step, hr);
   } else if (bad != 0) {
      char why[160];

      snprintf(why, sizeof(why), "step=compare diff=%u first=%u want=%u got=%u", bad, first,
               want[first & 255u], first_got);
      d12p_test(name, 0, why);
      if (d12p_on12_fail == NULL)
         d12p_on12_fail = name;
   } else {
      d12p_test(name, 1, "");
   }
   if (res1 != NULL)
      res1->lpVtbl->Release(res1);
   if (srv11 != NULL)
      srv11->lpVtbl->Release(srv11);
   if (uav11 != NULL)
      uav11->lpVtbl->Release(uav11);
   if (uav != NULL)
      uav->lpVtbl->Release(uav);
   if (stage != NULL)
      stage->lpVtbl->Release(stage);
   if (opened != NULL)
      opened->lpVtbl->Release(opened);
   if (buf != NULL)
      buf->lpVtbl->Release(buf);
   if (ctx11 != NULL)
      ctx11->lpVtbl->Release(ctx11);
   if (dev11 != NULL)
      dev11->lpVtbl->Release(dev11);
}

/* -share 追加的七项，按运行次序（前六项由 D3D11On12 建、原生 D3D11 开，第七项反过来） */
static const D12P_SUBTEST d12p_on12s_tests[] = {
   { "on12s_rt_nt", NULL, d12p_on12s_rt_nt },
   { "on12s_rt_kmt", NULL, d12p_on12s_rt_kmt },
   { "on12s_keyed", NULL, d12p_on12s_keyed },
   { "on12s_uav", NULL, d12p_on12s_uav },
   { "on12s_mips", NULL, d12p_on12s_mips },
   { "on12s_from11", NULL, d12p_on12s_from11 },
   { "on12s_buf_kmt", NULL, d12p_on12s_buf_kmt },
};
#define D12P_ON12S_N (unsigned)(sizeof(d12p_on12s_tests) / sizeof(d12p_on12s_tests[0]))

/* 六个子测试，按运行次序 */
static const D12P_SUBTEST d12p_on12_tests[] = {
   { "on12_device", NULL, d12p_on12_device },
   { "on12_clear", NULL, d12p_on12_clear },
   { "on12_wrapped", NULL, d12p_on12_wrapped },
   { "on12_draw", NULL, d12p_on12_draw },
   { "on12_compute", NULL, d12p_on12_compute },
   { "on12_query", NULL, d12p_on12_query },
};
/* gate 的定义在分组之后：建不成 D3D11 一侧时，它按表里其余五项的名字各写一行 SKIP */
static int d12p_on12_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx);
static const D12P_GROUP d12p_on12_group = {
   d12p_on12_tests, (unsigned)(sizeof(d12p_on12_tests) / sizeof(d12p_on12_tests[0])), d12p_on12_gate,
};

/* -on12 -share 的十三项：前六项与 d12p_on12_tests 相同，后七项是 -share 追加的 */
static const D12P_SUBTEST d12p_on12_all_tests[13] = {
   { "on12_device", NULL, d12p_on12_device },
   { "on12_clear", NULL, d12p_on12_clear },
   { "on12_wrapped", NULL, d12p_on12_wrapped },
   { "on12_draw", NULL, d12p_on12_draw },
   { "on12_compute", NULL, d12p_on12_compute },
   { "on12_query", NULL, d12p_on12_query },
   { "on12s_rt_nt", NULL, d12p_on12s_rt_nt },
   { "on12s_rt_kmt", NULL, d12p_on12s_rt_kmt },
   { "on12s_keyed", NULL, d12p_on12s_keyed },
   { "on12s_uav", NULL, d12p_on12s_uav },
   { "on12s_mips", NULL, d12p_on12s_mips },
   { "on12s_from11", NULL, d12p_on12s_from11 },
   { "on12s_buf_kmt", NULL, d12p_on12s_buf_kmt },
};
static const D12P_GROUP d12p_on12_all_group = {
   d12p_on12_all_tests, (unsigned)(sizeof(d12p_on12_all_tests) / sizeof(d12p_on12_all_tests[0])),
   d12p_on12_gate,
};

/* 每个目标适配器建一次 D3D11 一侧：直接队列、D3D11On12CreateDevice、ID3D11Device1 与
 * ID3D11On12Device。回 1 = 可用；建不成时 on12_device 记失败，其余各项 SKIP 并回 0
 * （后面的项都依赖这台设备；带 -share 时连追加的七项一起 SKIP） */
static int
d12p_on12_gate(unsigned idx, ID3D12Device *dev, const D12P_CTX *ctx)
{
   static const D3D_FEATURE_LEVEL fls[1] = { D3D_FEATURE_LEVEL_11_0 };
   IUnknown *queues[1];
   HRESULT queue_hr = E_FAIL, create_hr = E_FAIL, qi_hr = E_FAIL;

   (void)ctx;
   d12p_on12_release();
   d12p_on12_fail = NULL;
   d12p_on12.dev12 = dev;
   queue_hr = d12p_queue_create(dev, D3D12_COMMAND_LIST_TYPE_DIRECT, &d12p_on12.queue);
   if (FAILED(queue_hr) || d12p_on12.queue == NULL) {
      snprintf(d12p_on12.why, sizeof(d12p_on12.why), "step=queue hr=0x%08lx", (unsigned long)queue_hr);
   } else if (!d12p_on12_load()) {
      snprintf(d12p_on12.why, sizeof(d12p_on12.why), "step=load d3d11.dll has no D3D11On12CreateDevice");
   } else {
      queues[0] = (IUnknown *)d12p_on12.queue;
      d12p_on12.fl = 0;
      create_hr = d12p_on12_create((IUnknown *)dev, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fls, 1, queues, 1, 0,
                                   &d12p_on12.dev, &d12p_on12.ctx, &d12p_on12.fl);
      if (FAILED(create_hr) || d12p_on12.dev == NULL || d12p_on12.ctx == NULL) {
         snprintf(d12p_on12.why, sizeof(d12p_on12.why), "step=create hr=0x%08lx", (unsigned long)create_hr);
      } else {
         qi_hr = d12p_on12.dev->lpVtbl->QueryInterface(d12p_on12.dev, &IID_ID3D11Device1,
                                                       (void **)&d12p_on12.dev1);
         if (FAILED(qi_hr) || d12p_on12.dev1 == NULL) {
            snprintf(d12p_on12.why, sizeof(d12p_on12.why), "step=device1 hr=0x%08lx", (unsigned long)qi_hr);
         } else {
            qi_hr = d12p_on12.dev->lpVtbl->QueryInterface(d12p_on12.dev, &IID_ID3D11On12Device,
                                                          (void **)&d12p_on12.on12);
            if (FAILED(qi_hr) || d12p_on12.on12 == NULL) {
               snprintf(d12p_on12.why, sizeof(d12p_on12.why), "step=on12 hr=0x%08lx", (unsigned long)qi_hr);
            } else {
               d12p_on12.ok = 1;
               printf(D12P_ON12_TAG " a%u test=on12_device step=create queue_hr=0x%08lx create_hr=0x%08lx "
                      "fl=0x%x\n",
                      idx, (unsigned long)queue_hr, (unsigned long)create_hr, (unsigned)d12p_on12.fl);
               return 1;
            }
         }
      }
   }
   printf(D12P_ON12_TAG " a%u test=on12_device %s\n", idx, d12p_on12.why);
   d12p_test("on12_device", 0, d12p_on12.why);
   d12p_on12_fail = "on12_device";
   for (unsigned t = 1; t < d12p_on12_group.n; t++)
      d12p_test_skip(d12p_on12_group.tests[t].name, idx, "on12_device");
   if (g_on12_share)
      for (unsigned t = 0; t < D12P_ON12S_N; t++)
         d12p_test_skip(d12p_on12s_tests[t].name, idx, "on12_device");
   return 0;
}

/* 运行 -on12：经图形组的运行器跑六项，带 -share 时跑十三项（设备建在 11_0 上，核心级与
 * 换设备的规则与 -present 相同），最后一个适配器跑完之后释放 D3D11 一侧 */
static void
d12p_on12_run(PfnD3D12CreateDevice create12)
{
   d12p_gfx_run_group(create12, g_on12_share ? &d12p_on12_all_group : &d12p_on12_group);
   d12p_on12_release();
}

#endif /* D12PROBE_ON12_H */
