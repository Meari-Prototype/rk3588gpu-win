---
id: VID-REG-H264
title: H.264
paths:
  - mesa:src/rockchip/vcodec/vcodec_h264.h
  - mesa:src/rockchip/vcodec/vcodec_h264.c
  - mesa:src/rockchip/vcodec/vcodec_h264_cabac.c
  - mesa:src/rockchip/vcodec/vcodec_h264_pps.c
  - mesa:src/rockchip/vcodec/vcodec_h264_scl.c
  - mesa:src/rockchip/vcodec/vcodec_h264_rps.c
  - mesa:src/rockchip/vcodec/vcodec_bits.h
  - mesa:src/rockchip/vcodec/vcodec_h264_slice.c
  - mesa:src/rockchip/vcodec/vcodec_rbsp.h
  - mesa:src/rockchip/vcodec/vcodec_layout.c
  - mesa:src/rockchip/vcodec/vcodec_layout.h
  - mesa:src/rockchip/vcodec/vcodec_h264_test.c
  - mesa:src/rockchip/vcodec/vcodec_h264_vectors_test.c
  - mesa:src/rockchip/vcodec/vcodec_layout_test.c
---
# H.264

DXVA 结构换成 VDPU381 寄存器：参数集、POC 与参考表、缩放表，场与 MBAFF。CABAC 表按 MIT 从 MPP 导入。

- 文档状态：现状。SPS/PPS 格、缩放表、初始参考表与 RPS、图像级五段写表都按 DXVA 结构实现，主机单测覆盖帧、顶场、底场与 MBAFF 的 POC 高位、参考信息位与 colmv 压缩位；开发板上的解码判据由探针覆盖。

## 职责

- 把 `DXVA_PicParams_H264`、`DXVA_Qmatrix_H264` 与 `DXVA_Slice_H264_Short` 换成 VDPU381 的寄存器写表与每帧私有表。
- 按 H.264 的初始参考表规则生成 P、B0、B1 三张表，并打包成 RPS。
- 把 SPS/PPS 格、参考表与缩放表写进私有表。
- 写一次 CABAC 表，其余私有表段清 0。
- 覆盖帧、场、MBAFF、I/P/B 与长期参考。
- 不支持的取值返回原因码、字段名与取值。
- 按片表核对每一片的片头，报告片头越界、片头不合规范、第一片缺失与次序错误。

## 边界

- 输入只认 SDK 的 DXVA 结构，不认 MPP 的扩展字段；表面表里"按场编码、colmv 有效"两项由调用方给出。
- 写表只写内核允许的偏移；内核自管的寄存器不出现在写表里。
- 码流缓冲按 DXVA 的约定只放当前图像的片，每片以起始码开头：解码单元从码流起点按起始码自己逐片解析，不读片表的位置，缓冲里别的图像的片也会被解析。库查片表覆盖范围之前与之后有没有片的起始码，有则返回原因码 `STREAM_EXTRA`。
- 写表不解析片语法，只从第一个片的 NAL 头取 IDR 标志。片头核对另读每片的前三个 ue(v)，只报告、不影响写表。
- 不分配内存、不写日志、没有全局可写状态。
- 色度收 4:2:0 与单色 4:0:0 两种、位深收 8 位与 10 位两种（单色只在 8 位），色度与两个位深照 MPP 的写法原样写进 SPS 格；4:2:2、4:4:4 与 FMO 不支持，返回原因码。
- 10 位码流的输出表面按紧凑 10 位核行距（4 个样本占 5 字节），10 位码流配 8 位表面按 `STRIDE` 拒绝。
- 三个消费者报出的组合：Vulkan 报 `STD_VIDEO_H264_PROFILE_IDC_HIGH`（8 位，另含单色 4:0:0）与 `STD_VIDEO_H264_PROFILE_IDC_HIGH_10`（4:2:0、两个 10 位）；D3D11、D3D12 与 MFT 的 H.264 解码 profile 表里没有 High10 的 GUID（`[SDK: um/d3d11.h:10035-10044]`），10 位与单色走同一个 `DXVA_ModeH264_E`，输出另收 P010（10 位）或 NV12（单色填 0x80），见 [D3D11 能力表](../../d3d11-video/caps/reference.md)与 [Vulkan 解码的参考](../../vulkan-video/decode/reference.md)。4:2:2 在哪一层都没有：解码库不收（本文件的拒绝表），剖面的 4:2:2 组合也一并拒。

## 代码位置

| 项 | 位置 |
|---|---|
| 接口、原因码与私有表大小 | `src/rockchip/vcodec/vcodec_h264.h` |
| 图像级寄存器与入口 `vcodec_h264_build`（含场与 MBAFF 的 POC 高位、参考信息位、colmv 压缩位） | `src/rockchip/vcodec/vcodec_h264.c` |
| CABAC 表与 `vcodec_h264_priv_init` | `src/rockchip/vcodec/vcodec_h264_cabac.c` |
| SPS/PPS 格与长期参考位图 | `src/rockchip/vcodec/vcodec_h264_pps.c` |
| 缩放表与使能位 | `src/rockchip/vcodec/vcodec_h264_scl.c` |
| 初始参考表、场图交替与 RPS 打包 | `src/rockchip/vcodec/vcodec_h264_rps.c` |
| 位写入器 | `src/rockchip/vcodec/vcodec_bits.h` |
| 片头核对 `vcodec_h264_check_slices` | `src/rockchip/vcodec/vcodec_h264_slice.c` |
| RBSP 的位读出器（与 HEVC 的片头解析共用） | `src/rockchip/vcodec/vcodec_rbsp.h` |
| 缓冲布局与 MBAFF 的行缓冲 | 同目录的 `vcodec_layout.c`、`vcodec_layout.h` |
| 主机单测 | `vcodec_h264_test.c`、`vcodec_h264_vectors_test.c`（真实输入）、`vcodec_layout_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 输入结构、私有表的分段、CABAC 表的许可与实现边界，场与 MBAFF 的覆盖 |
| [reference.md](reference.md) | SPS/PPS 格的位表与固定值、缩放表的次序、初始参考表与 RPS 的位表、图像级寄存器与写表、场与 MBAFF 的 POC 高位与参考信息位、不支持的取值 |
| [testing.md](testing.md) | 单元测试的分组、图像级寄存器与入口的用例与期望，帧、场与 MBAFF 的用例 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
