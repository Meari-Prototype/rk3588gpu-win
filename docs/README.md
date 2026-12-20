# GPU 驱动文档

本目录说明 RK3588 GPU 驱动各模块的现状：做什么、怎么工作、怎么用、怎么测、出了问题怎么查。

- 读者：使用、构建、排障或参与开发 `rk3588gpu-win` 的开发者。
- 本目录只写现状，不写开发经过。

## 怎么找

- 文档按模块层级组织为 `docs/<大模块>/<中模块>/<小模块>/`。从下方“大模块”目录进入各模块的 `README.md`，再逐级进入中模块与小模块。
- 几个模块共用的外部事实（系统显示内核的规则、Mali-G610 与显示控制器的寄存器等）在 [external/](external/README.md)。

## 目录结构

- 目录名用英文小写加连字符，正文用中文。
- 大模块与中模块的 `README.md` 列出所属下级模块的入口；小模块目录按内容分文件说明。
- 各代码目录的 `README.md`（`driver/`、`idd/`、`mft/`、`mesa/`、`tools/`、`umdfwd/`）保留简介与跳转链接，详细文档统一放在 `docs/` 下维护。

## 各级 README 写什么

| 级别 | 写什么 | 不写什么 |
|---|---|---|
| 大模块 | 组件总览；跨中模块的流程，例如"一帧画面从 dwm 到屏幕"；与其他大模块的接口 | 下级模块各自已写的内容 |
| 中模块 | 下级小模块怎么配合；共用的数据结构和规则 | 同上 |
| 小模块 | 职责（含边界：不管什么，归谁管）、代码位置、设计、接口与开关、验证、排障 | 开发过程与临时进度 |
| 外部组件 | 本项目用到的外部事实，按主题分节，每条标依据 | 本项目的设计 |

## 小模块的文件

文件名固定，按需写。某类内容不到约 30 行时，写成 `README.md` 的一节，不单开文件。

| 文件 | 写什么 | 什么时候写 |
|---|---|---|
| `README.md` | 见上表"小模块"一行 | 必写 |
| `design.md` | 工作原理；数据结构与归属；主要流程；并发、IRQL 与加锁规则；设计选择 | 有设计内容时 |
| `reference.md` | 对外接口逐项说明（DDI、Escape、适配器查询等）；注册表开关；日志行的含义；计数器 | 有对外接口、开关或日志时 |
| `platform.md` | 硬件和系统的行为：寄存器、时序、开发板实测值、Windows 组件的规则（含反汇编查明的） | 只属于本模块的外部事实；几个模块共用的写进 `external/` |
| `testing.md` | 单元测试（组名、覆盖什么、命令）；开发板测试（工具、步骤、判据）；验证记录 | 有测试时 |
| `troubleshooting.md` | 现象 → 原因 → 怎么查 → 处理 | 出过问题时 |

各文件的写法：

- `design.md` 的"设计选择"用表格，列出选择、理由、被否决的做法与依据。
- `reference.md` 的开关写名称、取值、缺省值、生效时机（启动设备时读，还是驱动加载时读）。
- `testing.md` 的验证记录用表格：日期、驱动包、结论。只记结论，不写过程。
- `troubleshooting.md` 用表格。"现象"一列按原样写：蓝屏码与参数、日志行、错误码。

## 写作与更新约定

- 贡献流程、测试验证与文档约定见[贡献指南](../CONTRIBUTING.md)。
- 修改代码行为、对外接口或注册表开关时，同步更新对应模块的文档。
- 开发板上查明的新硬件或系统事实，写进对应模块或 `external/` 的文档。

## 大模块

<!-- docs-tree:begin -->
- [GPU 内核驱动](kmd/README.md)（`KMD`）
- [显示输出](display/README.md)（`DSP`）
- [虚拟化](virtualization/README.md)（`VRT`）
- [用户态公共层](umd-common/README.md)（`UMC`）
- [D3D 用户态驱动](d3d-umd/README.md)（`D3D`）
- [D3D11 功能等级 11_0 与 11_1](d3d11/README.md)（`D11`）
- [Vulkan 驱动](vulkan/README.md)（`VK`）
- [D3D12 驱动](d3d12/README.md)（`D12`）
- [OpenGL 库](opengl/README.md)（`GL`）
- [D3D9 用户态驱动](d3d9/README.md)（`D9`）
- [视频编解码](video/README.md)（`VID`）
- [计算接口](compute/README.md)（`CMP`）
- [USB-C DisplayPort 输出](usbc-dp/README.md)（`DPA`）
- [HDMI 输入采集](hdmi-rx/README.md)（`HRX`）
- [安装与发布](install/README.md)（`INS`）
- [测试与诊断工具](testing/README.md)（`TST`）
- [内置虚拟显示器](virtual-display/README.md)（`VDP`）
<!-- docs-tree:end -->

## 外部组件

见 [external/README.md](external/README.md)。
