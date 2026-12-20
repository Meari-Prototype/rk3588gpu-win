---
id: UMC
title: 用户态公共层
paths: []
---
# 用户态公共层

上级：[文档总入口](../README.md)。

本大模块是两个用户态驱动共用的底座：[kmod Windows 后端](kmod-win/README.md)（`UMC-KMOD`）把上游 mesa 的 `pan_kmod` 接口接到 WDDM 上，Vulkan 驱动与 D3D 用户态驱动的打开适配器、建分配、提交命令流与等待都经它调内核驱动；[Mali 着色器编译](shader-compiler/README.md)（`UMC-CC`）是两条来路共用的编译设施——应用着色器在驱动进程里现场编译，libpan 与 libpoly 的内部着色器在构建前预编译。

## 组件总览

| 中模块 | 管什么 | 下级小模块 | 文档 |
|---|---|---|---|
| kmod Windows 后端 | 打开适配器，创建分配，管理 GPU 地址；提交命令流；用监视栅栏实现栅栏与等待 | 设备与显存、任务提交、同步 | [README](kmod-win/README.md) |
| Mali 着色器编译 | 把 NIR 编译为 Mali 指令；预生成 libpan 和 libpoly 的内部着色器 | Mali 编译器、预编译着色器 | [README](shader-compiler/README.md) |

## 跨中模块的流程：一次绘制从着色器到内核

1. 着色器先编：应用着色器以 NIR 进入编译器编成 Mali 指令；D3D 的 TGSI 着色器先由 tgsi_to_nir 翻成 NIR，翻译那一步归 D3D 用户态驱动。见 [Mali 着色器编译 › 从 NIR 到 Mali 指令](shader-compiler/README.md#从%20NIR%20到%20Mali%20指令)。
2. 命令后交：编好的命令流经 kmod Windows 后端提交，一次提交按"GPU 等待 → 提交 → GPU 信号"进 D3DKMT。见 [kmod Windows 后端 › 一次 Vulkan 提交从 PanVK 到内核驱动的全过程](kmod-win/README.md#一次%20Vulkan%20提交从%20PanVK%20到内核驱动的全过程)。

两个中模块没有直接的调用关系：kmod Windows 后端不涉及着色器，编译器不发内核调用 `[推断]`。

## 与其他大模块的接口

### GPU 内核驱动

- 私有接口共四条路：类型 0 的适配器私有信息、上下文与提交私有数据、渲染类 Escape、诊断类 Escape，定义见 [GPU 内核驱动 › 用户态接口](../kmd/uapi/README.md)。内核驱动只守共享头的布局，用户态一侧的实现在本大模块；共享契约头是 `driver/rk3588gpu_wddm.h` 与 `driver/rk3588gpu_uapi.h`。
- 设备丢失经组状态 Escape 与监视栅栏报到本大模块，提交失败折成 `-ENODEV` 上报，见 [kmod Windows 后端 › 三个小模块共用的数据结构与规则](kmod-win/README.md#三个小模块共用的数据结构与规则)。

### D3D 用户态驱动

- 内核调用走回调传输层：适配器与设备由 D3D 运行时代办，其余内核调用经运行时回调表；与 KMT 直调通道的逐项差别见 [设备与显存 › 两种调用方式](kmod-win/device-memory/README.md#两种调用方式)与[任务提交 › 三种传输层](kmod-win/submission/README.md#三种传输层)。
- D3D 的 TGSI→NIR 着色器翻译归 D3D 用户态驱动，NIR 之后的编译归本大模块，见 [Mali 着色器编译](shader-compiler/README.md)。

### Vulkan 驱动

- 内核调用走 KMT 传输直调 `D3DKMT*`，不经 D3D 运行时，见 [任务提交 › 三种传输层](kmod-win/submission/README.md#三种传输层)。
- PanVK 编出的 SPIR-V 由 [Mali 编译器](shader-compiler/compiler/README.md)编成 Mali 指令。

### 安装与发布

- 本大模块没有单独的安装产物：代码编进消费它的用户态驱动 DLL，随驱动包发布 `[推断]`。
- libpan 与 libpoly 的内部着色器要在 Windows 构建前预生成（Windows 构建关 LLVM，编不出 `mesa_clc`），产物怎么进构建见 [预编译着色器 › 构建时怎样被用上](shader-compiler/precompiled/README.md#构建时怎样被用上)。

## 下级模块

<!-- docs-tree:begin -->
- [kmod Windows 后端](kmod-win/README.md)（`UMC-KMOD`）
- [Mali 着色器编译](shader-compiler/README.md)（`UMC-CC`）
<!-- docs-tree:end -->
