---
id: VRT-GST-KMOD
title: kmod Windows 后端
paths:
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_priv.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_xport.h
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_adapter_test.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_kmod_submit.c
  - mesa:src/panfrost/lib/kmod/pan_wddm_priv_msg_test.c
---
# kmod Windows 后端

上级：[用户态的来宾适配](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本模块是 mesa `pan_kmod` 的 Windows 后端在来宾里的部分：Vulkan 驱动与 D3D 用户态驱动经它把建分配、建组、提交送到宿主驱动；Vulkan、OpenGL 与 OpenCL 也经它枚举适配器。来宾里这一层要满足两条微软对半虚拟化驱动的要求：私有数据不含进程相关的值；一条 VMBus 消息的私有数据不超过 128 KB。

核对结论：本后端送出的四条私有数据与五个 Escape 参数都没有 CPU 指针、句柄或进程号；建分配一次只建一个，最坏的一条消息是提交的 336 B，离上限很远。本后端不拆分。逐结构的核对表与换算见 [design.md](design.md)。

## 送到宿主的私有数据

| 内容 | 大小 | 什么时候送 | 进程相关的字段 | 本后端填什么 |
|---|---|---|---|---|
| `RKG_ALLOC_PRIV2` | 48 B | 建分配，每个分配一份 | `Label`、`ExclusiveVmSeq` | 两个都是 0 |
| `RKG_CTX_PRIV` | 104 B | 建组（`CreateContextVirtual`） | 无 | 组参数与三类核掩码 |
| `RKG_SUB_PRIV` | 336 B | 提交（`SubmitCommand`） | 无（`StreamAddr` 是 GPU 地址） | 一到八条命令流 |
| `RKG_QAI_PRIV_HDR` | 20 B | 认适配器（`KMTQAITYPE_UMDRIVERPRIVATE`） | 无 | 魔数、版本、类型 |
| Escape 参数（`0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C`） | 8～40 B | 查适配器与 VM、组的状态，建拆 tiler 堆 | 无（`0xC00` 的 `pointer` 是请求内偏移） | `0xC00` 填查询类型与请求内偏移，`0xC04`、`0xC0A` 入参全 0（`0xC0A` 的组走 `hContext`），`0xC0C` 填 KMD 发的堆句柄 |

## 适配器枚举与识别

Vulkan、OpenGL 与 OpenCL 的每个设备来自一个交给它们的适配器 LUID；OpenCL 经 pipe-loader 采用同一条枚举。来宾把同一块 GPU 报成两条本驱动适配器：一条 `display=1 render=0`（LUID `0x00000000:0x0001E677`），一条 `render=1 display=0`（LUID `0x00000000:0x0001E81E`），两条的私有查询都返回 `'QKGR'`（开发板实测）。

- 只把渲染侧交给 Vulkan、OpenGL 与 OpenCL。类型值非 0 且 `RenderSupported=0` 的本驱动适配器归显示适配器一侧，不交；类型值清零或类型查询失败时位域不可读，仍按 `'QKGR'` 认。间接显示设备先排除。
- 宿主上 Mali 是 `type=0x10B render=1 display=1`，Basic Render 是 `type=0x105 soft=1` 且不是本驱动；宿主仍只交一个设备（开发板实测）。
- 枚举个数按第二次调用填入的 `NumAdapters` 取。
- 第一次只查询个数。按第一次的个数循环时，开发板上出现一次 0 句柄查询，因此第一次的个数比第二次填入的多一个 [推断]。多出的一项是 `hAdapter=0`、LUID 为 0 的清零项。
- 每个适配器按 LUID 重新打开后查询，查完关闭；打不开时按不是本驱动跳过，不拿 0 句柄查询。

日志行与判定顺序见 [design.md](design.md) 的"适配器枚举与识别"。

## 一条消息能带多少

一条 VMBus 消息的私有数据最多 131072 B。按结构长度换算，一条消息最多装：

| 结构 | 大小 | 一条消息最多 |
|---|---|---|
| `RKG_ALLOC_PRIV2` | 48 B | 2730 |
| `RKG_ALLOC_PRIV` | 32 B | 4096 |
| `RKG_STD_ALLOC_PRIV` | 88 B | 1489 |
| `RKG_SURF_PRIV` | 56 B | 2340 |
| `RKG_CTX_PRIV` | 104 B | 1260 |
| `RKG_SUB_PRIV` | 336 B | 390 |

本后端的每次调用只带一份结构：建分配 48 B、建组 104 B、提交 336 B、认适配器 20 B。最坏 336 B 不到上限的百分之一，本后端不写拆分代码。

建分配之前算一次字节数。超过 128 KB 时写一行原因，然后照原样调用。日志原文与设计选择见 [design.md](design.md)。

## 来宾里不走的路径

没有。本后端发的六个 Escape（`0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C` 与读视频状态的 `0xE08`）在码表里都带来宾属性，虚拟机进程可发，见 [Escape 与诊断接口的限制](../../kmd-pv/escape-policy/README.md)的来宾属性一节，其余码本后端不发，来宾里没有要跳过的路径。

## 测试

主机上的单元测试有两个组：`pan_wddm_priv_msg` 核对私有数据长度与 128 KB 上限，`pan_wddm_kmod_adapter` 用开发板实测的原值核对适配器判定、枚举个数与整段扫描（59 条）。来宾里的判据是 kmod 的适配器日志：一块 GPU 只交一条渲染侧适配器，程序只报一个设备；日志里没有 `hAdapter=0x0`。步骤与验证记录见 [kmod 的测试](testing.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 虚拟机进程能发哪些 Escape、拒绝的日志 | [Escape 与诊断接口的限制](../../kmd-pv/escape-policy/README.md) |
| 内核侧对私有数据字段的核对与 128 KB 的换算 | [提交与私有数据](../../kmd-pv/submit-private/README.md) |
| 宿主上的同一后端、三个小模块的分工、开关与日志 | [kmod Windows 后端](../../../umd-common/kmod-win/README.md) |
| D3D 用户态驱动为什么要送 `RKG_SURF_PRIV`、交帧路径 | [D3D 用户态驱动](../d3d/README.md) |
| 来宾里 Vulkan、OpenGL、OpenCL 怎样找到本驱动 | [Vulkan 与 OpenGL 的注册](../icd/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_kmod_adapter_verdict`、`pan_wddm_kmod_enumerate_adapters` | 适配器判定与枚举；只把渲染侧交给 Vulkan、OpenGL 与 OpenCL |
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod_priv.h` 的 `pan_wddm_kmod_adapter_for_vulkan`、`pan_wddm_kmod_adapter_slot_usable` | 是否交给 Vulkan、OpenGL 与 OpenCL、清零项是否可用（纯函数） |
| `mesa/src/panfrost/lib/kmod/pan_wddm_xport.h` 的 `pan_wddm_kmod_enum_size` | 两次枚举调用的个数取较小值 |
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod_adapter_test.c` | 上面的判定与枚举个数的单测，输入取自板上原值 |
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `wddm_bo_alloc` | 建分配，私有数据 `RKG_ALLOC_PRIV2`，`NumAllocations` 恒 1 |
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod_submit.c` 的 `pan_wddm_kmod_group_create`、`pan_wddm_kmod_group_submit` | 建组与提交的私有数据 |
| `mesa/src/panfrost/lib/kmod/pan_wddm_kmod_priv.h` 的 `pan_wddm_priv_msg_bytes`、`pan_wddm_priv_msg_over`、`pan_wddm_priv_msg_max_allocs` | 一条消息私有数据字节数的换算与上限判定（纯函数） |
| `mesa/src/panfrost/lib/kmod/pan_wddm_priv_msg_test.c` | 上面三个纯函数的单测，另用假回调表核对建分配送出的私有数据 |

## 依赖

- 依赖：[kmod Windows 后端](../../../umd-common/kmod-win/README.md) 的传输层函数表与共享契约头 `driver/rk3588gpu_wddm.h`。
- 被依赖：Vulkan 驱动与 D3D 用户态驱动的建分配、建组、提交路径。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [README.md](README.md) | 来宾里这一层要满足的要求、核对结论、边界与代码位置 |
| [design.md](design.md) | 逐结构与逐参数的核对表、128 KB 的换算、超过上限时的处理与设计选择 |
| [testing.md](testing.md) | 主机单元测试、上板步骤、判据与验证记录 |
