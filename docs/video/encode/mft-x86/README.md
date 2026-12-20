---
id: VID-ENC-MARCH
title: 硬件 MFT 的 x86 版
paths:
  - mesa/build.ps1
  - mesa/cross/i686-msvc.txt
  - mesa/cross/build-x64-msvc.txt
  - mesa/tests/build-tests.ps1
  - tools/build.ps1
---
# 硬件 MFT 的 x86 版

32 位进程使用的硬件编码 MFT：`mesa/build.ps1 -Hmft -Arch x86` 从同一份上游源码编出两份 x86 DLL，驱动包把它们的注册值写在设备软件键的 `WOW6432Node` 下。上游前端、三架构共用的 meson 参数与 ARM64、x64 两份实体见[硬件 MFT](../hmft/README.md)。

## 职责

- 负责：x86 构建档——交叉文件、`vcvarsall` 参数、产物与 `source.txt`；x86 实体在驱动包里的文件名；32 位注册的位置。
- 不负责：上游前端的源码、三架构共用的 meson 参数、ARM64 与 x64 两份实体、ARM64X 垫片，归[硬件 MFT](../hmft/README.md)。
- 不负责：注册片段与驱动包 INF 的生成，归[MFT 注册](../registration/README.md)。

## 三个架构的 MFT

32 位进程读的 COM 类注册值与 64 位进程不同：设备软件键的 32 位视图在 `WOW6432Node` 子键里，`InprocServer32` 指向纯 x86 实体。

| 进程 | 装载的文件 | 说明 |
|---|---|---|
| 原生 ARM64 与 x64 模拟 | `rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll`（ARM64X 垫片） | 两个视图各装载 `rk3588gpu_hmft_<编码>_arm64.dll`、`rk3588gpu_hmft_<编码>_x64.dll` |
| 32 位 x86 | `rk3588gpu_hmft_h264_x86.dll`、`rk3588gpu_hmft_hevc_x86.dll`（不经垫片） | 32 位进程无法装载 ARM64X 映像，`InprocServer32` 直接指向 x86 实体 |

- 三个架构的实体都由同一份上游源码编出，MFT 的 CLSID、友好名、输入输出类型与属性仓相同。
- 32 位进程里的 MFT 经 32 位 D3D12 用户态驱动（`rk3588gpu_umd12_x86.dll`）创建 D3D12 设备。驱动包把这份驱动注册为 `UserModeDriverNameWow` 的第 4 项。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/build.ps1` 的 `-Hmft` 档 | x86 一支：`vcvarsall x64_x86`、`cross/i686-msvc.txt` 与 `cross/build-x64-msvc.txt`、产物段 |
| `mesa/cross/i686-msvc.txt` | x86 交叉构建的 meson cross file（MSVC） |
| `mesa/cross/build-x64-msvc.txt` | x86 与 ARM64 两个交叉档公用的 build 机 native file |
| `mesa/tests/build-tests.ps1` | x86 程序表含 `hmftprobe`、`hmfttest`、`hmftenc` |
| `tools/build.ps1` 的 `-WithHmft` 段 | 两份 x86 实体进 `wddm/`、`Convert-HmftInf` 的 32 位注册节 |

## 本目录的文件

- [design.md](design.md)：x86 构建档与理由、产物的核对读数、32 位注册的位置与文件名。
