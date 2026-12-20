---
id: VID-D12V-ME
title: 运动估计
paths:
  - mesa:src/panfrost/d3d12/d3d12_video_caps.c
  - mesa:src/panfrost/d3d12/gen_ddi_members.py
state: 不实施
---
# 运动估计

D3D12 视频运动估计：没有查到 VEPU580 单独输出运动矢量的用法。

文档状态：占位。

## 职责

- 负责：登记 D3D12 视频运动估计在本驱动不实施：VEPU580 没有单独输出运动矢量的用法，运动估计两类的 `pfnGetCaps` 报不支持，设备视频表的运动估计成员是永久桩。
- 不负责：编码元数据里 `AverageMotionEstimationXDirection`、`AverageMotionEstimationYDirection` 两个统计量，归[编码扩展](../encode-ext/README.md)（`VID-D12V-ENCX`）；编码器的运动估计精度值归[视频编码](../encoder/README.md)（`VID-D12V-ENC`）。
- 不负责：RGA3 与 IEP2 去隔行里的运动估计寄存器，归 [RGA 与 IEP 视频处理](../../d3d11-video/rga-iep/README.md)（`VID-D11V-RGA`）。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/src/panfrost/d3d12/d3d12_video_caps.c` | 运动估计两类能力查询回答不支持 |
| `mesa/src/panfrost/d3d12/d3d12_video_ddi*` 的永久桩名单 | 设备视频表的运动估计成员是桩，名单由 `gen_ddi_members.py` 生成 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）、[加载与设备](../../../d3d12/loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
