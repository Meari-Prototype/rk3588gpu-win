---
id: VID-REG-COM
title: 公共层
paths:
  - mesa:src/rockchip/vcodec/vdpu381_regs.h
  - mesa:src/rockchip/vcodec/vcodec_regs.c
  - mesa:src/rockchip/vcodec/vcodec_wtab.c
  - mesa:src/rockchip/vcodec/vcodec_wtab.h
  - mesa:src/rockchip/vcodec/vcodec_layout.c
  - mesa:src/rockchip/vcodec/vcodec_layout.h
  - mesa:src/rockchip/vcodec/vcodec_rbsp.h
  - mesa:meson.build
  - mesa:src/meson.build
  - mesa:src/rockchip/vcodec/vcodec_regs_test.c
  - mesa:src/rockchip/vcodec/vcodec_wtab_test.c
  - mesa:src/rockchip/vcodec/vcodec_layout_test.c
---
# 公共层

写表构造、缓冲布局与对齐规则、VDPU381 寄存器定义。

解码寄存器库放在用户态，由 D3D 用户态驱动与解码探针共用。它把标准 DXVA 结构换成视频单元的寄存器写表，内核只核对并写寄存器，不参与格式解析。本模块是各格式共用的部分：寄存器定义、写表的条目构造、输出表面与私有表等缓冲的大小和对齐。

## 职责

- 定义 VDPU381 的寄存器偏移与本库用到的字段的移位、宽度。
- 按格式模块给出的寄存器号与值构造写表条目，并按内核的规则先核对一遍。
- 给出输出表面、每帧运动矢量缓冲、行缓冲与私有表的大小、偏移与对齐。
- 把码流长度按硬件要求的 16 字节对齐。

## 边界

- DXVA 结构到各格式寄存器的换算归[H.264](../h264/README.md)等格式模块。
- 写表的容器格式、magic 与条目数上限归[视频提交格式](../../engine/submit-format/README.md)。
- 哪些偏移允许用户态写、地址值怎么核对归[作业校验](../../engine/validation/README.md)。
- 写表何时被写进寄存器、作业何时启动归[作业执行与完成](../../engine/jobs/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 五段的偏移、字段的移位与宽度、字段拼接 | mesa 的 `src/rockchip/vcodec/vdpu381_regs.h`、`vcodec_regs.c` |
| 写表的初始化、追加、排序与本地核对 | 同目录的 `vcodec_wtab.c`、`vcodec_wtab.h` |
| 输出表面、colmv、行缓冲、私有表与码流长度的布局 | 同目录的 `vcodec_layout.c`、`vcodec_layout.h` |
| RBSP 的位读出器（H.264 与 HEVC 的片头解析共用） | 同目录的 `vcodec_rbsp.h` |
| 构建与主机单测的注册 | 同目录的 `meson.build`，由 `src/meson.build` 在 Windows 与 panfrost 档接入 |
| 寄存器定义与写表的核对用例 | `vcodec_regs_test.c`、`vcodec_wtab_test.c` |
| 布局算式与 MBAFF 的用例 | `vcodec_layout_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 为什么放在用户态、许可规则、接口总览、五段与字段的组织、设计选择 |
| [reference.md](reference.md) | 寄存器段与字段常量、写表构建器的函数、本地核对的原因码、错误的字段名与取值 |
| [testing.md](testing.md) | 主机单测的组名、命令、输入与期望、开发板上的覆盖范围 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
