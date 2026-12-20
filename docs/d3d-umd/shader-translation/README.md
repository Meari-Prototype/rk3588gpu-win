---
id: D3D-SHD
title: 着色器翻译
paths: []
---
# 着色器翻译

本模块把 D3D 的着色器字节码经 TGSI 翻译成 NIR，再由 panfrost 编成 Mali 指令。

## 总体介绍

翻译分三段。前端（`src/gallium/frontends/d3d10umd` 的字节码翻译部分）把字节码拆成一条条指令，翻译成 TGSI。gallium 的 `tgsi_to_nir` 把 TGSI 落成 NIR。panfrost 把 NIR 编成 Mali 指令。前两段属于本模块，第三段属于[Mali 着色器编译](../../umd-common/shader-compiler/README.md)（`UMC-CC`）。

本目录只写着色器模型 4.0 与 4.1 的翻译。着色器模型 5.0 新增的指令、声明和对应的 NIR 补充归[着色器模型 5.0 翻译](../../d3d11/sm5/README.md)（`D11-SM5`）；5.0 的翻译结果不改变 4.x 已上板的翻译。

## 与其他模块怎样配合

- 运行时经 `CreateVertexShader`、`CreatePixelShader`、`CreateGeometryShader` 交来字节码。这三个入口和绑定、销毁入口在[着色器模型 4.0 与 4.1](sm4/README.md)（`D3D-SHD-SM4`）。
- 建好的着色器由管线与绘制（`D3D-PIPE`）在绘制前绑定。采样器与着色器资源视图的创建在管线状态（`D3D-PIPE-STATE`），资源的创建在资源与格式（`D3D-RES`）。
- 几何着色器的翻译在本模块；模拟执行与流输出的数据流在几何着色器与流输出（`D3D-GSSO`）。
- 翻译失败由本模块向运行时报告，对外只有一个结果：建着色器失败。原因写在日志里。

## 共用数据

| 数据 | 产生方 | 使用方 | 内容 |
|---|---|---|---|
| TGSI 令牌 | 前端的翻译 | `tgsi_to_nir`、panfrost 的 `create_*_state`、`tgsi_scan` | 一条 D3D 指令对应一条或几条 TGSI 指令 |
| 字节码 | 运行时 | 前端的解析与落盘 | DWORD 数组，第二个元素记总长 |
| 输出映射表 | 前端的翻译 | 几何着色器与流输出 | 非像素阶段记录第几个 TGSI 输出对应哪个 D3D 输出寄存器号 |
| 常量缓冲槽 15 | 前端在绑定渲染目标时填写 | 用 `rasterizer` 的着色器 | 当前渲染目标的采样数 |

## 从字节码到 Mali 二进制

1. 运行时交来字节码，长度在第二个 DWORD。
2. 前端拆 token 流，逐条翻译成 TGSI。遇到无法翻译的指令，记录第一条原因，把字节码落盘，整条着色器作废。
3. `ureg_get_tokens` 返回 TGSI，前端调用 `pipe->create_vs_state`、`create_fs_state` 或 `create_gs_state`。
4. panfrost 的这几个入口调用 `tgsi_to_nir` 得到 NIR。`tgsi_to_nir` 返回空时，pipe 着色器创建失败。
5. 前端把失败上报到运行时。
6. NIR 之后的 Mali 编译归用户态公共层 › Mali 着色器编译（`UMC-CC`），本模块不写。

## 下级模块

<!-- docs-tree:begin -->
- [着色器模型 4.0 与 4.1](sm4/README.md)（`D3D-SHD-SM4`）：把 D3D 着色器字节码经 TGSI 翻译为 NIR；无法翻译时返回错误。
<!-- docs-tree:end -->
