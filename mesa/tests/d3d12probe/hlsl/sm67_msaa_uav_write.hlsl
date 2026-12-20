// -sm6 的 sm67_msaa_uav_write：4 倍、8x8 的 R32_UINT 纹理上写全部采样。每个线程负责
// 自己像素的四个采样：(y * 8 + x) << 4 | s；0 号线程再对像素 (0, 0) 的采样 0 做一次
// 整数原子加 0x10000，核对多重采样纹理可写、并且能作整数原子操作的目标。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 文档：D12-TEST-P12X
//
// 原子操作取 Operator[] 的形式：规范规定它引用采样 0（Writable MSAA Textures 一节）。
// dxc 1.8 对 sample.Operator[][] 形式的原子操作报内部错误，本份因此不用 sample[][]。
RWTexture2DMS<uint, 4> ms : register(u1, space0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_GroupThreadID)
{
   const uint2 xy = id.xy;
   const uint value = (xy.y * 8u + xy.x) << 4u;

   ms.sample[0][xy] = value | 0u;
   ms.sample[1][xy] = value | 1u;
   ms.sample[2][xy] = value | 2u;
   ms.sample[3][xy] = value | 3u;
   if (xy.x == 0u && xy.y == 0u) {
      uint orig;
      InterlockedAdd(ms[xy], 0x10000u, orig);
   }
}
