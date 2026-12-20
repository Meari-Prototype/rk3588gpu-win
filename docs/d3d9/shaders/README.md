---
id: D9-SHD
title: 着色器翻译
paths: []
---
# 着色器翻译

上级：[D3D9 用户态驱动](../README.md)。

本中模块把 D3D9 着色器字节码（SM1～SM3）翻成 gallium 可编译的程序，并管理随附的数据：字节码经移植来的翻译器输出 TGSI，panfrost 的 `tgsi_to_nir` 接进 NIR 后与 D3D10/11 前端共用同一条编译链；D3D9 专有语义在翻译时挂进程序；三类常量与顶点声明按翻译器的槽位布局进入常量缓冲与输入映射。

## 下级模块怎样配合

1. [翻译出口](translate/README.md)（`D9-SHD-XLAT`）：建着色器（`pfnCreateVertexShaderFunc`、`pfnCreatePixelShader`）与绘制前按状态键重翻（`D3D9UpdateTranslatedShaderState`）都进翻译入口 `nine_translate_shader`；翻译失败写版本与首个不支持的操作码。
2. [D3D9 专有语义](semantics/README.md)（`D9-SHD-SEM`）：雾、alpha 测试、用户裁剪面、点大小与 positionT 变换作为翻译尾段挂进程序；绘制侧从渲染状态收集参数、计算状态键，键变化时重翻。
3. [常量与声明](constants/README.md)（`D9-SHD-CONST`）：六个常量入口把三类常量存进设备数组；绘制时按翻译器的槽位布局（含雾、裁剪面等特殊槽）填常量缓冲；顶点声明与流频率驱动输入映射与实例步进。

共用的数据与规则：

- 着色器与声明对象 `D3D9Object`（`D3D9Private.h`）：字节码本体与翻译产物同对象存放——CSO、状态键、常量区间、局部常量、输入映射、采样器掩码。翻译出口写入，绘制路径读取。
- 翻译请求 `nine_shader_info`：入口填状态参数（雾、裁剪面掩码、采样器类型、fetch4 一族），产出 CSO 与常量布局（`const_used_size`、`const_ranges`）。
- 失败与限频：翻译失败写一行对象、阶段、版本、首个不支持的操作码与返回码，前 8 次都写、之后每 64 次一次；绘制时翻译好的顶点与像素着色器缺一即返回 `E_NOTIMPL`。
- 固定功能：运行时转换出的固定功能着色器与手工着色器共用同一条翻译路；识别判定归[固定功能](../device/fixed-function/README.md)（`D9-DEV-FF`）。

边界：

| 不管什么 | 归谁 |
|---|---|
| 固定功能着色器的识别与变换光照常量 | [固定功能](../device/fixed-function/README.md)（`D9-DEV-FF`） |
| 渲染状态、采样状态的取值存放 | [渲染与采样状态](../device/state/README.md)（`D9-DEV-STATE`） |
| `tgsi_to_nir` 与 Mali 编译 | [用户态公共层 › Mali 着色器编译](../../umd-common/)（`UMC-CC`） |
| 绘制命令与顶点装配 | [设备与状态](../device/README.md)（`D9-DEV`） |

## 依赖与被依赖

- 依赖：[设备创建与函数表](../device/create/README.md)（`D9-DEV-CREAT`）——翻译入口由着色器建删入口调用，gallium 上下文由建设备建出；panfrost 的 `tgsi_to_nir` 与编译器提供下半段。
- 被依赖：[固定功能](../device/fixed-function/README.md)（`D9-DEV-FF`）——识别出的运行时代转着色器要经本模块输出；[D3D9 测试与验证](../testing/README.md)（`D9-TEST`）的探针依赖翻译链出结果。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [翻译出口](translate/README.md)（`D9-SHD-XLAT`）：移植来的翻译代码输出 TGSI，接本项目的 TGSI 到 NIR；失败写版本与操作码。
- [D3D9 专有语义](semantics/README.md)（`D9-SHD-SEM`）：Alpha 测试、用户裁剪面、雾、点精灵、半像素偏移、sRGB 读写。
- [常量与声明](constants/README.md)（`D9-SHD-CONST`）：三类常量、顶点声明与 FVF、流频率（实例化）。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 翻译器 | `D3D9NineShader.c`，移植自 Gallium Nine 删除前的 `nine_shader.c`，输出 TGSI |
| 状态键 | 状态参数的压缩编码；绘制侧计算出的键与着色器对象上记的不同时触发[翻译出口](translate/README.md)的重翻（顶点着色器的键已在变体槽里时直接换回那一份） |
| CSO | 编译后的着色器状态对象（`pipe_context::create_*_state` 的产物） |
| 特殊槽 | 常量布局里为雾、裁剪面、视口换算等驱动参数预留的固定槽位 |

其余术语见[上级文档](../README.md#术语)。
