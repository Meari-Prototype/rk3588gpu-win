---
id: D9-TEST
title: D3D9 测试与验证
paths: []
---
# D3D9 测试与验证

上级：[D3D9 用户态驱动](../README.md)。

本中模块覆盖 D3D9 用户态驱动的开发板验证：功能探针按子命令建设备、渲染、读回与屏上取点；回归把清屏、状态与查询三步并进开发板回归脚本；实际程序的现象（WPF 渲染层级）由探针与回归记录。

## 下级模块怎样配合

1. [d3d9probe](d3d9probe/README.md)（`D9-TEST-PROBE`）：功能探针，三个架构各编一份。获得 D3D9 对象有四种方式（缺省、`-9on12`、`-warp`、`-wpftier`），测试子命令是 `-clear`、`-tri`、`-ff`、`-ff2`、`-states`、`-tex`、`-const`、`-query`、`-share`、`-fs`、`-removed`；每项 `TEST` 行加末行 `RESULT` 行是全部判定的输出约定。
2. [回归与实际程序](apps/README.md)（`D9-TEST-APPS`）：回归脚本加 `-Session1` 时在会话 1 依次运行 `d3d9probe -clear`、`-states`、`-query`，判退出码与 `RESULT` 行（V16 另判 `clear_red` 读回）；WPF 渲染层级的板上记录也归它。

共用的数据与规则：

- 输出约定：每项 `TEST <项> PASS|FAIL|SKIP`，末行 `RESULT pass=… fail=… exit=… mode=… adapters=…`。回归的判定函数与人工判读都基于这两行，探针新增子命令时沿用。
- 进程门：探针进程按缺省放行进入；拒绝名单的机制见[拒绝名单与退路](../loading/allowlist/README.md)（`D9-LOAD-ALLOW`）。
- 防闪烁：可见窗口 256×256，每相保持约 1.1 秒、每秒至多一次换幅；每个可见模式画什么登记在[图形测试程序](../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。
- 验证记录只写结论与取值，不写开发板证据目录。

边界：

| 不管什么 | 归谁 |
|---|---|
| 回归框架、会话机制与 D3D9 以外的步骤 | [回归测试脚本](../../testing/board/regression/README.md)（`TST-BRD-REG`） |
| D3D11、Vulkan、OpenGL 等其他探针与可见画面总登记 | [图形测试程序](../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`） |
| 驱动侧行为（分配、交帧、状态）的解释 | 对应驱动模块：[资源与传输](../resources/README.md)（`D9-RES`）、[呈现与全屏](../present/README.md)（`D9-PRES`）、[设备与状态](../device/README.md)（`D9-DEV`） |

## 依赖与被依赖

- 依赖：[加载与适配器](../loading/README.md)（`D9-LOAD`）——探针要 `OpenAdapter` 能被 D3D9 运行时装载、能力能应答，才有可验证的设备；探针进程的放行经 `D9-LOAD-ALLOW` 的进程门。
- 被依赖：[呈现与全屏](../present/README.md)（`D9-PRES`）与[资源与传输](../resources/README.md)（`D9-RES`）的排障与验证记录引用本模块的板上结论。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [d3d9probe](d3d9probe/README.md)（`D9-TEST-PROBE`）：D3D9 探针的各子命令，三个架构。
- [回归与实际程序](apps/README.md)（`D9-TEST-APPS`）：回归加一步；WPF 渲染层级；实际游戏。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| HAL 设备 | D3D9 用硬件驱动建的设备 |
| 读回 | `GetRenderTargetData` 把渲染目标拷到系统内存表面再逐像素比对 |
| 渲染层级 | WPF 的 `RenderCapability.Tier`，0 为软件渲染、2 为硬件渲染 |
| 屏上取点 | Present 之后经 `DwmFlush` 用整屏 DC 的 `GetPixel` 读屏上像素 |

其余术语见[上级文档](../README.md#术语)。
