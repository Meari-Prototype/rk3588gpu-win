---
id: D11
title: D3D11 功能等级 11_0 与 11_1
paths: []
---
# D3D11 功能等级 11_0 与 11_1

本大模块收 D3D11 相对 D3D10.1 新增的功能：着色器模型 5.0 的翻译、计算着色器、可读写资源、曲面细分、绘制与管线扩展、功能等级 11_0 与 11_1、可选能力，以及它们的测试工具。

驱动向应用开放 D3D11 接口与功能等级。D3D11.0、11.1 与 WDDM 1.3～2.6 的驱动接口，以及 DXGI 1.2～1.5 的函数表已经填报，见[D3D11.1 接口](../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`）与[WDDM 2.x 接口表](optional/ddi-2-x/README.md)（`D11-OPT-DDI2X`）。功能等级缺省报告 11_1，运行时据此传入 D3D11 的着色器字节码与 DDI 调用。必需能力自查的预核与两个关闭开关可把等级降到 11_0 或 10_1，条件见[功能等级上报](feature-level/reporting/README.md)（`D11-FL-REP`）。

## 九个中模块

| 中模块 | 管什么 |
|---|---|
| [着色器模型 5.0 翻译](sm5/README.md)（`D11-SM5`） | SM 5.0 字节码经 TGSI 翻译进 NIR，建在着色器模型 4.x 的翻译之上 |
| [计算着色器](compute/README.md)（`D11-CS`） | 计算着色器的建删、绑定、调度与线程组上限 |
| [可读写资源](uav/README.md)（`D11-UAV`） | 可读写资源的资源侧、视图、绑定、清除、计数器与格式能力位 |
| [曲面细分](tessellation/README.md)（`D11-TESS`） | 外壳与域两个阶段，用计算派发模拟 |
| [绘制与管线扩展](pipeline/README.md)（`D11-PIPE`） | 间接绘制、几何着色器的实例化与多流、资源最小细节级别 |
| [功能等级上报与格式](feature-level/README.md)（`D11-FL`） | 定报告哪几档、新格式与必需能力自查 |
| [功能等级 11_1](fl11-1/README.md)（`D11-F111`） | 11_1 的级别位与三个新增功能 |
| [可选能力](optional/README.md)（`D11-OPT`） | 11 项可选能力与对应入口 |
| [测试与验证](validation/README.md)（`D11-VAL`） | fl11probe 探针、回归脚本与实际程序 |

## 怎样配合

- 着色器模型 5.0 翻译是三个阶段的基础：计算、外壳与域的字节码都由它翻译。它建在 4.x 翻译之上，4.x 的部分见[着色器翻译](../d3d-umd/shader-translation/README.md)（`D3D-SHD`）。
- 可读写资源被三处共用：计算着色器在计算侧绑定它，图形管线在输出合并侧绑定它，功能等级 11_1 在它之上扩展槽位与可见范围。
- 曲面细分无硬件支撑，整条链建在计算派发上；几何着色器的模拟同样经计算派发执行。
- 功能等级上报决定其余模块何时被调到；必需能力自查核对不过的档不报告。
- 测试与验证对以上各块验收：同一测试在本项目适配器与 WARP 上各执行一遍比对。

## 边界

| 不管什么 | 归谁 |
|---|---|
| D3D10.x 的功能等级与接口报告 | [设备创建与功能等级](../d3d-umd/loading/device-creation/README.md)（`D3D-LOAD-DEV`） |
| D3D11.0、11.1 接口与 DXGI 1.2、1.3 函数表的填报 | [D3D11.1 接口](../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`） |
| 着色器模型 4.x 的翻译 | [着色器翻译](../d3d-umd/shader-translation/README.md)（`D3D-SHD`） |
| 提交、栅栏与呈现 | [Gallium 后端与同步](../d3d-umd/gallium/README.md)（`D3D-GAL`）、[呈现与 DXGI](../d3d-umd/present/README.md)（`D3D-PRES`） |

## 下级模块

<!-- docs-tree:begin -->
- [计算着色器](compute/README.md)（`D11-CS`）
- [功能等级上报与格式](feature-level/README.md)（`D11-FL`）
- [功能等级 11_1](fl11-1/README.md)（`D11-F111`）
- [可选能力](optional/README.md)（`D11-OPT`）
- [绘制与管线扩展](pipeline/README.md)（`D11-PIPE`）
- [着色器模型 5.0 翻译](sm5/README.md)（`D11-SM5`）
- [曲面细分](tessellation/README.md)（`D11-TESS`）
- [可读写资源](uav/README.md)（`D11-UAV`）
- [测试与验证](validation/README.md)（`D11-VAL`）
<!-- docs-tree:end -->
