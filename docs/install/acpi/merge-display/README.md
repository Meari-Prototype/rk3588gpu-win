---
id: INS-ACPI-MDISP
title: 显示资源并入 GPU 节点
paths:
  - acpi/gpu0-ssdt.asl
  - driver/device.c
  - driver/dispout_core.c
  - driver/dispout_regs.h
  - driver/rk_res_desc.h
  - driver/rk_hw_map.h
  - tools/build-ssdt.ps1
---
# 显示资源并入 GPU 节点

GPU 设备节点声明显示控制器的中断和显示寄存器窗口，独立的显示控制器节点删除。这次并入分两步完成，现在两步都已生效。

## 第一步：中断进 GPU 节点

- `GPU0` 的 `_CRS` 的第 4 个 `Interrupt` 是 GSIV 188（VOP2，SPI 156）。并入中断那一步的表共六路中断（124、125、126、188、127、128），后两路（127、128）属视频单元；现行表共三十一路，见 [GPU 设备节点的资源与判法](../gpu-node/reference.md#资源)。
- 驱动接受 3 路以上中断，最多六路。第 4 路交给显示侧，仅登记资源信息，不进 `Irq[]`；第 5、6 路交给视频侧，同样不进（`driver/device.c` 的 `GpuParseResources`，显示侧在 `driver/dispout_core.c`）。
- 编译脚本的中断断言是 6 个：124、125、126、188、127、128，顺序与 `_CRS` 相同（`tools/build-ssdt.ps1`）。
- 显示侧是否接收这路中断由开关 `Vop2Irq` 定（`driver/device.c` 的 `StartDevice`）。

## 第二步：窗口进 GPU 节点

- 显示控制器节点 `DSP0`（`RKCP3006`）删除，整表没有这个设备与硬件 ID（`tools/build-ssdt.ps1` 的断言）。
- `GPU0` 的 `_CRS` 依次给六块显示窗口：VOP2 `0xFDD90000`/`0x4200`、HDMI0 `0xFDE80000`/`0x20000`、HDMI1 `0xFDEA0000`/`0x20000`、PHY0 `0xFED60000`/`0x10000`、PHY1 `0xFED70000`/`0x10000`、VOP2 Gamma 查找表 `0xFDD95000`/`0x1000`。
- 驱动接受第 2～7 块内存资源，并用资源映射这六块窗口；GRF 与 CRU 仍自映射（`driver/device.c` 的 `GpuParseResources`、`driver/dispout_core.c`）。
- 六块内存的表没有 Gamma 块：五块显示窗口仍取自资源，Gamma 按固定地址自映射（开发板实测，日志 `gamma LUT window self-mapped at fixed address ... (6 memory resources: the table has no gamma window)`）。
- 旧表只有一块 GPU 寄存器窗口。驱动按固定地址自映射，开机日志写明用的是哪种表（`driver/device.c`）。
- 表里放 VOP2 Gamma 查找表后，驱动装 Gamma 表用它。旧显示节点里的那一块随节点删除，由这一块补上。

## 新旧两份表

下表写并入显示那一步的三种表；现行表二十三块内存，见 [GPU 设备节点的资源与判法](../gpu-node/reference.md#资源)。

| 表 | `_CRS` 内存窗口 | 驱动的显示窗口 | 用途 |
|---|---|---|---|
| 并入显示那一步的新表 | 8 块 | 五块显示窗口与 Gamma 都取自资源；第 8 块是 vdec0 窗口，归视频侧识别 | 长期 GPU 显示 |
| 六块内存的表 | 6 块 | 五块显示窗口取自资源，Gamma 用固定地址 | 较新的旧驱动包与表 |
| 旧表 | 1 块（GPU 寄存器） | 固定地址自映射 | 旧显示路径（已退役） |

- 换表顺序：装新包，再换表，最后重启一次。
- 装包时先装新 GPU 内核驱动，重启后新表才生效。因此新驱动必须在六块表与一块旧表上正常工作（`driver/device.c` 的 `GpuParseResources`）。

## 边界

| 不管什么 | 归谁 |
|---|---|
| GPU 节点的标识与电源方法 | [GPU 设备节点](../gpu-node/README.md) |
| 已删除的显示控制器节点 | [显示控制器节点](../display-node/README.md) |
| 显示输出的驱动行为 | [显示输出](../../../display/README.md) |
| Gamma 窗口的映射与装表 | [Gamma 查找表](../../../display/color/gamma-lut/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `acpi/gpu0-ssdt.asl` | `GPU0` 的 `_CRS` 与第 7 块 Gamma 窗口 |
| `driver/device.c` | `GpuParseResources` 的内存窗口与中断受理，Gamma 来源日志 |
| `driver/dispout_core.c` | 显示窗口来源、Gamma 映射与 VOP2 映射 |
| `driver/dispout_regs.h` | 资源窗口的纯判定与 Gamma 窗口的判定（`RkgDispCalcWinFromRes`） |
| `driver/rk_res_desc.h` | 资源描述符 `RKG_DISP_RES` 与显示窗口的块序号 `RKG_DISP_RES_WIN_*`（显示、视频与 `vop_mmu` 的识别共用） |
| `driver/rk_hw_map.h` | 按基址认的已知物理块：DP0 窗口 `RKG_DISP_DP_WIN_PHYS` / `_LEN` 与 `vop_mmu` 窗口 `RKG_VOPMMU_WIN_PHYS` / `_LEN` |
| `tools/build-ssdt.ps1` | 二十三块内存窗口与三十一路中断的资源断言 |

## 依赖

- 依赖 [GPU 设备节点](../gpu-node/README.md)（`INS-ACPI-GPU`）：并入后的窗口与中断都写在这个节点里。
- 依赖 [显示控制器节点](../display-node/README.md)（`INS-ACPI-DISP`）：第一步先往该节点的中断表加 VOP2，第二步再删节点。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [testing.md](testing.md) | 主机单元测试、编译脚本的断言与两步各自的开发板验证记录。 |
