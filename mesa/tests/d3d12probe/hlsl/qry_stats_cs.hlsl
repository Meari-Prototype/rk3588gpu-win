// 计算着色器：把线程下标写进 u0 的原始缓冲，第 i 个元素（4 字节）写 i + 1。
// 工作组 64×1×1；派发 2 组时执行 128 个线程，-qry 组的 qry_stats 用它产生
// CSInvocations（D3D11.3 功能规范 20.4.7：调用数为工作组线程数与派发组数之积）。
// 用原始视图：根描述符里没有格式，类型化的缓冲视图只能放在描述符表里（电脑上 WARP 实测，
// 同一份逻辑配根 UAV 时 CreateComputePipelineState 回 E_INVALIDARG）。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：D12-TEST-PGFX
//
RWByteAddressBuffer u : register(u0, space0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
   u.Store(id.x * 4u, id.x + 1u);
}
