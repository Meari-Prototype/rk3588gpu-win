---
id: VID-REG-VP9
title: VP9
paths:
  - mesa:src/rockchip/vcodec/vdpu381_vp9_regs.h
  - mesa:src/rockchip/vcodec/vcodec_vp9.h
  - mesa:src/rockchip/vcodec/vcodec_vp9_layout.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_probs.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_ctx.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_hdr.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_delta.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_state.c
  - mesa:src/rockchip/vcodec/vcodec_vp9.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_test.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_state_test.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_build_test.c
  - mesa:src/rockchip/vcodec/vcodec_vp9_hdr_test.c
---
# VP9

profile 0 与 2 的 DXVA 结构换成 VDPU381 寄存器：概率表与段图，压缩头在 CPU 上解析，帧后概率自适应由硬件完成。

- 为什么走硬件概率自适应、许可、接口总览与写表流程见 [design.md](design.md)；布局、写表五段、概率表与差分表的逐项内容见 [reference.md](reference.md)。

## 职责

- 把 `DXVA_PicParams_VP9`、`DXVA_Slice_VPx_Short` 与一帧的码流换成 VDPU381 的寄存器写表与每帧的差分概率表。
- 从码流解压缩头，把各项的差分更新写进本帧的差分表；帧内帧另写缺省概率表与关键帧三张表。
- 按规范维护四个帧上下文的有效位与帧号、上一帧信息、段图轮换与上一帧 colmv；跨帧的状态由调用方保存。
- 不支持的取值返回原因码、字段名与取值。

## 边界

- 输入只认 SDK 的 DXVA 结构；`frame_refs` 是表面号，与 `CurrPic`、`ref_frame_map` 同一号空间，无效时取 127。
- 只收 profile 0（8 位）与 profile 2（10 位）的 4:2:0；profile 1、3、非 4:2:0 与 12 位拒绝。
- 每次提交只放一帧，硬件从帧的第 0 字节自己解析非压缩头；`show_existing_frame` 的帧拒绝。
- 帧后的概率自适应与计数由硬件完成，CPU 不读计数区。
- 不分配内存、不写日志、没有全局可写状态；只在成功时更新跨帧状态。

## 代码位置

| 项 | 位置 |
|---|---|
| VP9 的寄存器字段 | `src/rockchip/vcodec/vdpu381_vp9_regs.h` |
| 布局、概率表、缺省表、压缩头、差分表、跨帧状态与入口 | `src/rockchip/vcodec/vcodec_vp9.h` 与 `vcodec_vp9_layout.c`、`vcodec_vp9_probs.c`、`vcodec_vp9_ctx.c`、`vcodec_vp9_hdr.c`、`vcodec_vp9_delta.c`、`vcodec_vp9_state.c`、`vcodec_vp9.c` |
| 主机单测 | `src/rockchip/vcodec/vcodec_vp9_test.c`、`vcodec_vp9_state_test.c`、`vcodec_vp9_build_test.c`、`vcodec_vp9_hdr_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 为什么走硬件概率自适应、许可、接口总览、状态与写表流程 |
| [reference.md](reference.md) | 缓冲布局、写表五段的逐项内容、导入的概率表、缺省表与差分表的布局、入口的流程与原因码 |
| [testing.md](testing.md) | 主机单测的覆盖与运行；上板判据与验证记录 |
| [troubleshooting.md](troubleshooting.md) | 输出不对时按现象的判法：原因、依据与处理 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
