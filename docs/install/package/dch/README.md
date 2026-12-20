---
id: INS-PKG-DCH
title: 通用驱动合规
paths:
  - idd/rk3588idd.inf
  - idd/rk3588idd-ext.inf
  - tools/build.ps1
  - idd/build.ps1
  - tools/build-usbc.ps1
  - tools/build-regpeek.ps1
---
# 通用驱动合规

本模块负责本项目的驱动包满足 Windows 通用驱动（Windows Driver）的要求：INF 只写声明式指令，文件装进驱动库，注册表只写设备软件键；可选设备单独成扩展 INF 与组件包。INF 用 `infverif` 核对，用户态组件用 ApiValidator 核对，例外逐条写明理由。

## 职责

- 负责：各 INF 的核对模式与结论、驱动包隔离的写法、扩展 INF 与软件组件设备的写法、用户态组件的 API 核对与例外表。
- 不负责：内核驱动的代码与硬件行为，归 GPU、采集、输入音频与虚拟显示器各模块。
- 不负责：生成驱动包与打包的流程本身（构建顺序、盖章、签名、`build-info.txt` 的内容），归[构建与打包](../build/README.md)。
- 不负责：安装、升级与卸载的步骤，归[安装与升级](../../setup/README.md)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `idd/rk3588idd.inf` | 虚拟显示器组件驱动的 INF。文件装进驱动库（`UMDriverCopy = 13`，`ServiceBinary = %13%\rk3588idd.dll`），注册表只写设备软件键的 `HKR`，型号行匹配 `SWC\RKCP3005_RK3588IDD`。 |
| `idd/rk3588idd-ext.inf` | 虚拟显示器的扩展 INF：`Class = Extension`，在 GPU 设备（`ACPI\RKCP3005`）上 `AddComponent` 出组件设备，`ComponentIDs = RKCP3005_RK3588IDD`。 |
| `tools/build.ps1` | 组包脚本的 `Get-InfVerifMode`（各 INF 的核对模式）与 `Invoke-InfVerifCheck`（按模式核对、写日志、计告警）。 |
| `idd/build.ps1` | 虚拟显示器组包脚本里的 `Get-InfVerifMode`，与 `tools/build.ps1` 的那一份逐字相同；两份 INF 都盖章、各过一次 `infverif`，`inf2cat` 一次生成两份 `.cat`。 |
| `tools/build-usbc.ps1`、`tools/build-regpeek.ps1` | 连接器与寄存器诊断驱动的组包脚本：盖章之后各过一次 `infverif /w`。 |

## 各 INF 的核对模式

生成驱动包时每份盖了 `DriverVer` 的 INF 过一次 `infverif`。`/w` 是通用驱动的要求（声明式与驱动包隔离）；社区驱动的 INF 归上游，用缺省要求核对。

| INF | 驱动所在的包 | 模式 |
|---|---|---|
| `driver\rk3588gpu.inf` | GPU 基础包（`wddm\`） | `/w /v` |
| `driver\rk3588gpu-mcdm.inf` | GPU 基础包（`mcdm\`） | `/w /v` |
| `hdmirx\rk3588hdmirx.inf` | HDMI 输入采集 | `/w /v` |
| `hdmirxaud\rk3588hdmirxaud.inf` | 输入音频 | `/w /v` |
| `idd\rk3588idd.inf` | 虚拟显示器组件驱动 | `/w /v` |
| `idd\rk3588idd-ext.inf` | 虚拟显示器的扩展 INF（组件设备） | `/w /v` |
| `usbc\rk3588usbc.inf` | 连接器诊断 | `/w /v` |
| `regpeek\rk3588regpeek.inf` | 寄存器诊断 | `/w /v` |
| `pl330dma.inf`（社区） | 补丁版 DMA 控制器 | 缺省要求 |
| `rk3xi2c.inf`（社区） | 补丁版 I2C 控制器 | 缺省要求 |

- 两个社区驱动的 INF 把 `.sys` 装进 `DIRID 12`，`/w` 报 `ERROR(1322)`；它们的 INF 在社区源码树里，本项目不改。
- 模式表是 `Get-InfVerifMode`，表外的名字直接报错。虚拟显示器的两份 INF 都在表内，由同一张表按 `/w` 核对。
- `idd\build.ps1` 出了两份 INF 与两份签名的 `.cat`，日志为 `idd\out\logs\<时间>\infverif-rk3588idd.txt` 与 `infverif-rk3588idd-ext.txt`。
- 判据是退出码 0，本项目的 INF 另要求 0 条 `WARNING`，有警告即停：`infverif` 遇到警告仍以 0 退出、打印 `INF is VALID`。社区驱动的 INF 的警告只计数。
- 每份 INF 核完，屏幕与日志各一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))`；`build-info.txt` 的 `infverif` 一行逐份写 INF 名、模式与警告条数。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：无
被依赖：[OpenCL 注册与多架构](../../../compute/opencl-reg/README.md)（`CMP-REG`）、[加载与适配器](../../../d3d-umd/loading/README.md)（`D3D-LOAD`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）、[加载与适配器](../../../d3d9/loading/README.md)（`D9-LOAD`）、[安装与恢复](../../setup/README.md)（`INS-SET`）
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
