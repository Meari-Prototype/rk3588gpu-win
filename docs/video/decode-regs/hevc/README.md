---
id: VID-REG-HEVC
title: HEVC
paths:
  - mesa:src/rockchip/vcodec/vdpu381_hevc_regs.h
  - mesa:src/rockchip/vcodec/vcodec_hevc_layout.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_cabac.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_pps.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_scl.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_slice.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_rps.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_refs.c
  - mesa:src/rockchip/vcodec/vcodec_hevc.c
  - mesa:src/rockchip/vcodec/vcodec_wtab.h
  - mesa:src/rockchip/vcodec/vcodec_hevc_test.c
  - mesa:src/rockchip/vcodec/vcodec_hevc_rps_test.c
---
# HEVC

Main 与 Main10 的 DXVA 结构换成 VDPU381 寄存器：参数集、参考集表、POC 与参考、缩放表、tile 与 WPP。参考集走硬件参考集模式，库按片头补写 SPS 级参考集表。

- 文档状态：Main 与 Main10 的寄存器写表、私有表与入口已实现并有主机单测；格式号为 0，写表核对收 0、1、2。接口与算式的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)；开发板记录见 [testing.md](testing.md)。

## 职责

- 把 `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC` 与 `DXVA_Slice_HEVC_Short` 换成 VDPU381 的寄存器写表与每帧私有表。
- 按片头补写 SPS 级参考集表：还原本帧的短期集合，反推片头预测的集合，按 POC 低位配长期参考。
- 写 SPS/PPS 格与缩放表；CABAC 表按规范 9.3.2.2 由 initValue 生成。
- 覆盖 Main 与 Main10、IDR 与 CRA、P 与 B、多片与依赖片段、tile 与 WPP、缩放表与长期参考。
- 不支持的取值返回原因码、字段名与取值。

## 边界

- 输入只认 SDK 的 DXVA 结构；MPP 在 `DXVA_PicParams_HEVC` 末尾加的 VPS、SPS、PPS 号与参考集表不读。范围扩展的结构按大小拒绝。
- 只收 4:2:0；两个位深同为 8 位或同为 10 位。4:2:2、4:4:4、单色、12 位与范围扩展不支持，返回原因码。
- 每次提交只放这一帧的片段 NAL（类型 0～9、16～21），不带 VPS、SPS、PPS、SEI、AUD 与填充；库查 NAL 类型与片表的覆盖范围。
- 写表只写内核允许的偏移；内核自管的寄存器不出现在写表里。
- 输出只有 NV12 与紧凑 10 位（NV15）；不使用 FBC。
- 不分配内存、不写日志、没有全局可写状态，也没有跨帧状态：参考集表每帧按本帧的片头重建。

## 代码位置

| 项 | 位置 |
|---|---|
| 寄存器字段、POC 高位的格数与地址标志集合 | `src/rockchip/vcodec/vdpu381_hevc_regs.h` |
| 缓冲布局、私有表四段与码流长度 | `src/rockchip/vcodec/vcodec_hevc_layout.c` |
| CABAC 表、SPS/PPS 格、缩放表、片头解析、参考集表、参考与 POC、入口 | `src/rockchip/vcodec/vcodec_hevc_cabac.c`、`vcodec_hevc_pps.c`、`vcodec_hevc_scl.c`、`vcodec_hevc_slice.c`、`vcodec_hevc_rps.c`、`vcodec_hevc_refs.c`、`vcodec_hevc.c` |
| 格式号 | `vcodec_wtab.h` 的 `VCODEC_WTAB_FMT_HEVC`：写表核对收 0、1、2 |
| 主机单测 | `src/rockchip/vcodec/vcodec_hevc_test.c`、`vcodec_hevc_rps_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 为什么走硬件参考集、参考集表的做法、许可、接口总览 |
| [reference.md](reference.md) | 缓冲布局、私有表四段、CABAC 表、SPS/PPS 格、缩放表、片头解析、参考集表、参考与 POC、入口与写表 |
| [testing.md](testing.md) | 主机单测覆盖的项与开发板验证的状态 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
