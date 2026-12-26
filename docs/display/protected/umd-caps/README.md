---
id: DSP-PROT-UCAPS
title: 用户态内容保护能力
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Crypto.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Crypto.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9State.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCrypto.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoCaps.cpp
  - mesa:src/rockchip/vcore/VideoCaps.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/Resource.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Crypto_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable_test.cpp
  - mesa:src/rockchip/vcore/VideoCaps_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/UavPolicy_test.cpp
---
# 用户态内容保护能力

三个 D3D 版本在用户态查询内容保护时怎样回答：如实报告没有保护能力，建认证通道与加密会话失败，带保护标志的建资源请求拒绝。本模块写这些回答、返回码、原因行与测试。

- 文档状态：现状。

## 职责

- 负责 D3D9 用户态驱动的 `GetCaps` 类型 42～44（内容保护能力、证书大小、证书）与设备函数表里认证通道、加解密十三个入口的回答。
- 负责 D3D11 视频接口的内容保护能力、密钥交换类型、加密会话与认证通道，以及作用在这两类对象上的其余入口。
- 负责 D3D11 带加密类型的解码能力查询，与建资源时带受保护内容杂项位的拒绝原因行。
- 不负责 D3D12：受保护资源会话与视频内容保护的回答在 [D3D12 的受保护内容](../../../d3d12/advanced/protected/README.md)（`D12-ADV-PROT`）与 [D3D12 视频接口](../../../video/d3d12-video/ddi/README.md)（`VID-D12V-DDI`）。
- 不负责内核一侧的 OPM、受保护会话与硬件保护分配，归 [受保护会话与硬件保护分配](../protected-session/README.md)（`DSP-PROT-PSESS`）。
- 不负责真正的硬件内容保护。安全内存、HDCP 与 PlayReady 三项不实施，理由见[受保护内容](../README.md)的“不做的几项”一节。

## 代码位置

| 内容 | 位置 |
|---|---|
| D3D9 的结构大小、GUID 文本、名字与原因串表 | mesa 的 `src/gallium/frontends/d3d10umd/d3d9/D3D9Crypto.h` |
| D3D9 类型 42～44 的日志与出参、十三个入口 | 同目录 `D3D9Crypto.cpp` |
| D3D9 的 `GetCaps` 分派与函数表处置 | 同目录 `D3D9Adapter.cpp`（`D3D9GetCaps`）、`D3D9FuncTable.h`、`D3D9State.cpp` |
| D3D11 的内容保护能力、密钥交换类型与加密入口 | `src/gallium/frontends/d3d10umd/video/VideoCrypto.cpp` |
| D3D11 带加密类型的解码能力 | 同目录 `VideoCaps.cpp`；纯判定在 `src/rockchip/vcore/VideoCaps.h` |
| D3D11 的受保护内容杂项位与建资源拒绝行 | `src/gallium/frontends/d3d10umd/d3d11/UavPolicy.h`；上游原有的 `src/gallium/frontends/d3d10umd/Resource.cpp`（`CreateResource11`） |
| D3D11 两个硬件保护开关的原因行 | `src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp`（`SetHardwareProtectionWddm2_0`、`SetHardwareProtectionStateWddm2_0`） |
| 单测 | `d3d9/D3D9Crypto_test.cpp`、`d3d9/D3D9FuncTable_test.cpp`、`d3d11/UavPolicy_test.cpp`（都在 `src/gallium/frontends/d3d10umd/` 下）；`src/rockchip/vcore/VideoCaps_test.cpp` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[显示器管理](../../monitors/README.md)（`DSP-MON`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 为什么这样回答、设计选择、与参考实现不同之处 |
| [reference.md](reference.md) | 三个版本的回答总表、类型 42 的两档结构大小、返回码与日志行原文 |
| [testing.md](testing.md) | 单测、探针两项、开发板判据与验证记录 |
