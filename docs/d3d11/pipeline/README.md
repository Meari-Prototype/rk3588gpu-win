---
id: D11-PIPE
title: 绘制与管线扩展
paths: []
---
# 绘制与管线扩展

本中模块收 D3D11 对绘制路径的三处扩展：间接绘制、几何着色器的实例化与多流、资源的最小细节级别。

## 总体介绍

三个小模块之间没有依赖，各改绘制路径上的一处：

1. [间接绘制](indirect-draw/README.md)（`D11-PIPE-INDIR`）：绘制参数放在缓冲里，原样交给驱动由 GPU 读出。
2. [几何着色器实例化与多流](gs-instancing-streams/README.md)（`D11-PIPE-GSIS`）：几何着色器的模拟支持实例与 4 个流，流输出按流号声明与统计。
3. [资源最小细节级别](min-lod/README.md)（`D11-PIPE-MLOD`）：`SetResourceMinLOD` 的值记在资源上，采样时与采样器的值取大。

三者共用的只有几何着色器的模拟（[几何着色器与流输出](../../d3d-umd/gs-so/gs-with-so/README.md)，`D3D-GSSO`）。第二个小模块改的是这套模拟的输入与输出；第一个小模块把参数缓冲原样交给驱动，有几何着色器或流输出时由驱动的几何链按 GPU 上的参数处理，前端不在 CPU 上读参数。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 几何着色器的模拟与流输出 | [几何着色器与流输出](../../d3d-umd/gs-so/gs-with-so/README.md)（`D3D-GSSO`） |
| 绘制状态、输入布局与查询 | [管线与绘制](../../d3d-umd/pipeline/README.md)（`D3D-PIPE`） |
| 资源的创建、映射与格式 | [资源与格式](../../d3d-umd/resources/README.md)（`D3D-RES`） |

## 下级模块

<!-- docs-tree:begin -->
- [间接绘制](indirect-draw/README.md)（`D11-PIPE-INDIR`）：两种间接绘制；参数缓冲原样交给驱动，由 GPU 读参数。
- [几何着色器实例化与多流](gs-instancing-streams/README.md)（`D11-PIPE-GSIS`）：几何着色器模拟支持实例与 4 个流；流输出按流号声明与统计。
- [资源最小细节级别](min-lod/README.md)（`D11-PIPE-MLOD`）：SetResourceMinLOD 记在资源上，采样时与采样器的值取大。
<!-- docs-tree:end -->
