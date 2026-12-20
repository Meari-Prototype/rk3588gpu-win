---
id: D3D-GSSO
title: 几何着色器与流输出
paths: []
---
# 几何着色器与流输出

Mali-G610 没有几何着色器阶段，也没有固定功能的流输出。本模块用计算派发补上这两块：几何着色器拆成几段程序，用计算加一次硬件绘制模拟执行（几何链）；流输出一律由几何链写，没有几何着色器时绑一份内部直通几何着色器。索引、图元重启、实例数与间接参数都在 GPU 上读，CPU 不读回。6 个小模块按"是否绑定几何着色器"和绘制形态分工。

## 一次绘制经过哪条路

`panfrost_draw_vbo`（`pan_cmdstream.c`）按固定次序分派：

| 条件 | 去处 |
|---|---|
| 补丁拓扑 | 细分链（D3D11 的曲面细分模块），后面接几何链 |
| 绑着几何着色器 | [几何着色器编译与直接绘制](gs-compile/README.md)（`D3D-GSSO-GS`）的派发链 |
| 没绑几何着色器，拓扑含邻接顶点、顶点着色器带流输出声明且绑着目标，或顶点着色器写外部内存 | 绑一份内部直通几何着色器，走同一条派发链（[邻接图元](adjacency/README.md)、[流输出](stream-output/README.md)） |
| 填充模式为线框、送光栅化的是三角形 | 由展开成边的几何着色器画线，见 `pan_sidefx.h` 的 `pan_wireframe_passes` |
| 其余形态 | 硬件 IDVS 绘制 |

- 当 `RK_GS` 为 `0` 时，几何着色器的创建、绑定、删除三个钩子不注册，没有几何链：顶点着色器的流输出由上游 panfrost 的硬件 XFB 程序写（偏移在 CPU 上），没有几何着色器的邻接拓扑不画并写原因，线框按实心画并写原因。开关的取值与作用见[几何着色器编译与直接绘制](gs-compile/README.md)的"开关"一节。
- 绑定几何着色器时，派发链按绘制形态增加级数或更换输入。各形态能否执行、哪些整次跳过，见[几何着色器编译与直接绘制](gs-compile/README.md)的"哪些绘制形态支持"一节。

## 一次既有几何着色器又有流输出的绘制

各步骤分属不同小模块，这里串成全程：

1. 创建着色器。流输出声明随 `CreateGeometryShaderWithStreamOutput` 收下；几何着色器拆成主 GS、count、pre-GS、rast 四段。声明的翻译见[流输出](stream-output/README.md)（`D3D-GSSO-SO-DECL`），四段的划分见[几何着色器编译与直接绘制](gs-compile/design.md)（`D3D-GSSO-GS-SPLIT`）。
2. 绑定流输出目标。`SoSetTargets` 把目标缓冲与偏移交给驱动，偏移按字节记。见[流输出](stream-output/README.md)（`D3D-GSSO-SO-TGT`）。
3. 判定能否绘制。绘制形态、绑定、声明与资源逐项检查；任一项不满足就整次跳过，并按原因输出一条限次日志。见[几何着色器编译与直接绘制](gs-compile/design.md)（`D3D-GSSO-GS-CHK`）。
4. 准备输入。几何链按索引缓冲的 GPU 地址取索引，带图元重启时先由 libpan 的展开内核在 GPU 上展开；间接绘制与 `DrawAuto` 的数量在 GPU 内存里（`DrawAuto` 的顶点数由命令流按目标的 GPU 偏移算），由 setup 内核在 GPU 上写各级的网格与缓冲。见[带索引、实例化与 DrawAuto](indexed-instanced/README.md)（`D3D-GSSO-INST`）。
5. 增加两级。输出数量可变时增加 count 着色器与前缀和。见[可变输出数量的流输出与邻接条带重启](variable-so-restart/README.md)（`D3D-GSSO-VSO`）。
6. 派发。次序是软件变体、count、前缀和、pre-GS、主 GS、rast；每一级派发前补上一级的等待与缓存失效。见[几何着色器编译与直接绘制](gs-compile/design.md)（`D3D-GSSO-GS-DISP`）。
7. 写出。rast 绘制图元，同时把几何着色器的输出写进流输出缓冲；偏移与统计各自推进。见[几何着色器加流输出](gs-with-so/README.md)（`D3D-GSSO-GSSO`）。

## 六个小模块共用什么

| 共用 | 说明 | 写在哪 |
|---|---|---|
| `RK_GS` 开关 | 只关闭几何着色器路径；没有几何着色器的流输出不受它管 | [几何着色器编译与直接绘制](gs-compile/README.md)的"开关"一节 |
| 四段程序与派发链 | 各形态在同一条链上增加级数或更换输入 | [几何着色器编译与直接绘制](gs-compile/README.md) |
| GPU 取索引 | 几何链与细分链都按索引缓冲的 GPU 地址取索引，越界的索引读 0 | [带索引、实例化与 DrawAuto](indexed-instanced/design.md)（`D3D-GSSO-INST-IXRD`） |
| 目标与偏移 | 流输出创建目标；偏移只有 GPU 上一份，由几何链的 pre-GS 推进 | [流输出](stream-output/design.md)（`D3D-GSSO-SO-TGT`） |
| 跳过与日志 | 无法绘制的形态整次跳过，按原因限次写明 | [几何着色器编译与直接绘制](gs-compile/design.md)（`D3D-GSSO-GS-CHK`） |
| 同批次写后读的屏障 | 计算作业写完到下一个作业读取之间补等待与缓存失效 | [流输出](stream-output/design.md)（`D3D-GSSO-SO-TGT`） |

任务提交与栅栏见 [panfrost Windows 后端](../gallium/panfrost-win/README.md)（`D3D-GAL-PANF`）；显存分配见 [kmod Windows 后端 › 设备与显存](../../umd-common/kmod-win/device-memory/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [流输出](stream-output/README.md)（`D3D-GSSO-SO`）：把顶点着色器的输出写入缓冲，含带索引、条带和 DrawAuto。
- [几何着色器编译与直接绘制](gs-compile/README.md)（`D3D-GSSO-GS`）：用计算着色器模拟几何着色器，支持非索引的直接绘制。
- [带索引、实例化与 DrawAuto](indexed-instanced/README.md)（`D3D-GSSO-INST`）：这三种绘制形态带上几何着色器。
- [邻接图元](adjacency/README.md)（`D3D-GSSO-ADJ`）：带邻接信息的图元：有几何着色器时交给它，没有时丢掉邻接顶点仍然画。
- [几何着色器加流输出](gs-with-so/README.md)（`D3D-GSSO-GSSO`）：输出数量固定的几何着色器把输出写入流输出缓冲，偏移与统计在 GPU 上更新；几何着色器缺省打开，RK_GS=0 关闭。
- [可变输出数量的流输出与邻接条带重启](variable-so-restart/README.md)（`D3D-GSSO-VSO`）：输出数量可变的几何着色器加流输出，用 count 着色器与前缀和定每个图元的位置；邻接条带遇到图元重启时在 CPU 上展开。
<!-- docs-tree:end -->
