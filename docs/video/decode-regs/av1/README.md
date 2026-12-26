---
id: VID-REG-AV1
title: AV1
paths:
  - mesa:src/rockchip/vcodec/vcodec_wtab.h
  - mesa:src/rockchip/vcodec/vcodec_wtab.c
  - mesa:src/rockchip/vcodec/vdpu981_regs.h
  - mesa:src/rockchip/vcodec/vcodec_av1.h
  - mesa:src/rockchip/vcodec/vcodec_av1_layout.c
  - mesa:src/rockchip/vcodec/vcodec_av1_cdf.c
  - mesa:src/rockchip/vcodec/vcodec_av1_state.c
  - mesa:src/rockchip/vcodec/vcodec_av1_frame.c
  - mesa:src/rockchip/vcodec/vcodec_av1_tile.c
  - mesa:src/rockchip/vcodec/vcodec_av1_filter.c
  - mesa:src/rockchip/vcodec/vcodec_av1_refs.c
  - mesa:src/rockchip/vcodec/vcodec_av1_mfmv.c
  - mesa:src/rockchip/vcodec/vcodec_av1_gm.c
  - mesa:src/rockchip/vcodec/vcodec_av1_fg.c
  - mesa:src/rockchip/vcodec/vcodec_av1_fg_data.c
  - mesa:src/rockchip/vcodec/vcodec_av1.c
  - mesa:src/rockchip/vcodec/vcodec_av1_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_test.h
  - mesa:src/rockchip/vcodec/vcodec_av1_state_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_frame_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_gm_test.c
  - mesa:src/rockchip/vcodec/vcodec_wtab_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_cdf_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_fg_test.c
  - mesa:src/rockchip/vcodec/vcodec_av1_vectors_test.c
---
# AV1

VDPU981 寄存器、每参考帧的 CDF、胶片颗粒、后处理器输出。另导入约 4,800 行默认 CDF 表。

- 单元号与格式号、单元 2 的写表核对、寄存器字段已实现并有主机单测：前半是公共与模式、序列与帧头标志、量化与量化矩阵、无损、分段、环路滤波，后半是 CDEF 与胶片颗粒、位深与超分辨率、参考的尺寸与缩放、参考的符号与复合预测、运动矢量投影与全局运动方式、tile、后处理器与自适应滤波、超时，以及全部 64 位地址寄存器的高半与低半。缓冲布局已实现并有主机单测：内部参考表面、后处理器输出、解码器级块、每作业块与码流长度，见 [reference.md](reference.md) 第 1 节。默认 CDF 的组装与每参考帧 CDF 的 `vcodec_av1_cdf_prepare`、`vcodec_av1_cdf_finish` 已实现并有主机单测，见 [design.md](design.md) 的“每参考帧的 CDF”一节。表面表与跨帧推导已实现并有主机单测：按纹理号保存参考帧元数据，推导 `ref_frame_sign_bias`、`skip_mode_frame[2]`、`coded_lossless`、`last_active_seg`、`preskip_segid`，见 [reference.md](reference.md) 第 4 节。序列与帧头参数段已实现并有主机单测：固定值、帧头开关、量化与量化矩阵、无损、以 8 像素为单位的宽高与补零、超分辨率的步长与初值、插值滤波、复合预测方式与变换方式，见 [reference.md](reference.md) 第 5 节。tile 段已实现并有主机单测：tile 信息块、tile 的寄存器字段、`context_update_tile_id` 转置、`tile_size_bytes` 推导、码流起点与 `start_bit`、覆盖范围核对，见 [reference.md](reference.md) 第 6 节。分段与环路滤波段已实现并有主机单测：八个段的量化与符号、四个平面的滤波级差值、参考帧、跳过与全局运动、`last_active_seg`、段图读地址、四个基准级与锐度、参考与模式的调整、delta lf，见 [reference.md](reference.md) 第 7 节。CDEF 与环路恢复段已实现并有主机单测：CDEF 的开关、阻尼、强度组数与四组强度，环路恢复的方式与单位，五类行缓冲的地址，见 [reference.md](reference.md) 第 8 节。参考帧段已实现并有主机单测：七个参考的地址、编码宽高与缩放、符号位、参考帧数与 skip 模式的两个参考，无效的参考填当前帧并记缺失位图，帧内块复制时七个参考都是当前帧，帧内帧的七个参考按无效处理，缩放值超过 16 位时按原因拒绝，见 [reference.md](reference.md) 第 9 节。运动矢量投影段已实现并有主机单测：三组投影的参考、开关与参考类型、三组各七个偏移、当前帧与七个参考的双向距离，见 [reference.md](reference.md) 第 10 节。全局运动段已实现并有主机单测：七个参考的 `wmmat` 按硬件次序写进 `GlobalModel` 段、shear 的四个参数与 `wmtype`，见 [reference.md](reference.md) 第 11 节。胶片颗粒段已实现并有主机单测：高斯序列、随机数、亮度与色度颗粒块、自回归滤波、三张 scaling LUT、颗粒缓冲的打包与寄存器 7、8、28、29 的颗粒字段与地址 95，见 [reference.md](reference.md) 第 12 节。入口已实现并有主机单测：每帧一次，核对本帧装得下调用方建解码器时的布局，写表覆盖单元 2 可写表的 218 个偏移，按本帧用到的地址寄存器标地址标志，超时写固定周期数，见 [reference.md](reference.md) 第 13 节。真实输入单测按 `vdecprobe -dump -c` 的八段码流（36 个提交帧）逐帧重建库的输入，CDF 输入表、写表与出参逐字节相同，见 [testing.md](testing.md)。设计理由见 [design.md](design.md)。

## 职责

- 把 `DXVA_PicParams_AV1`、`DXVA_Tile_AV1` 与一帧的 tile 数据换成 VDPU981 的寄存器写表与辅助缓冲。
- 按表面保存每参考帧的 CDF 副本，提交前组装本作业的 CDF 输入表，完成后取回输出表。
- 生成胶片颗粒的高斯序列与颗粒缓冲，由后处理器施加颗粒。
- 经后处理器输出线性的 NV12 与 P010；解码器的参考表面是 4×4 分块格式。
- 不支持的取值返回原因码、字段名与取值。

## 边界

- 输入只认 SDK 的 DXVA 结构；MPP 在 `DXVA_PicParams_AV1` 之外的扩展字段不读。
- 只收 profile 0（4:2:0）与 8 位、10 位；profile 1、2（4:4:4、4:2:2）、12 位与单色不支持，返回原因码。
- 每次提交只放这一帧的全部 tile，按 `DXVA_Tile_AV1` 的次序首尾相接；库查 tile 的覆盖范围，越界、重叠与乱序拒绝。
- 写表只用单元 2 的可写表：218 条具名寄存器，去掉 `swreg0`、`swreg1` 与 64 位地址的高半；高半由内核在启动序列写 0。
- 原生输出只有 4×4 分块的 `NV12_4L4` 与 `NV15_4L4`；线性 NV12、P010 与胶片颗粒经后处理器输出。
- 不含大尺度 tile（`anchor_frame` 既不是 0 也不是 255）、FBC 与 AFBC 输出、双核调度、运行时电源与 SRAM 行缓冲。
- 不分配内存、不写日志、没有全局可写状态；跨帧状态只在调用方给的表面表与 CDF 副本里。

## 代码位置

| 项 | 位置 |
|---|---|
| 单元号 1、2 与格式号 17 的常量 | `src/rockchip/vcodec/vcodec_wtab.h` |
| 按单元核对、单元 2 的可写表与地址表 | `src/rockchip/vcodec/vcodec_wtab.c` |
| 寄存器字段（前半与后半） | `src/rockchip/vcodec/vdpu981_regs.h` |
| 缓冲布局 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_layout.c` |
| 默认 CDF 的组装、每参考帧 CDF 的 prepare 与 finish | `src/rockchip/vcodec/vcodec_av1_cdf.c` |
| 表面表、表面提交与跨帧推导 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_state.c` |
| 序列与帧头参数段、写表值的累积 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_frame.c` |
| tile 信息块、tile 的寄存器字段与码流起点 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_tile.c` |
| 分段与环路滤波段、段图读地址 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_filter.c` |
| 参考帧段：七个参考的地址、宽高与缩放、符号位、参考帧数与 skip 参考 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_refs.c` |
| 运动矢量投影段：三组投影的参考、开关、偏移与双向距离 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_mfmv.c` |
| 全局运动段：`GlobalModel` 的缓冲布局、shear 与运动方式 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_gm.c` |
| 胶片颗粒段：高斯序列、随机数、颗粒块、自回归滤波、scaling LUT、缓冲打包与颗粒寄存器 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1_fg.c`、`vcodec_av1_fg_data.c`（导入） |
| 入口：写表、地址标志、超时与本地核对 | `src/rockchip/vcodec/vcodec_av1.h`、`vcodec_av1.c` |
| 主机单测 | `src/rockchip/vcodec/vcodec_av1_test.c`、`vcodec_av1_state_test.c`、`vcodec_av1_frame_test.c`、`vcodec_av1_gm_test.c`（四个程序共用 `vcodec_av1_test.h`）、`vcodec_wtab_test.c`、`vcodec_av1_cdf_test.c`、`vcodec_av1_fg_test.c`、`vcodec_av1_vectors_test.c` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 为什么经后处理器输出、每参考帧 CDF 的做法、许可、接口总览 |
| [reference.md](reference.md) | 缓冲布局：内部参考表面、后处理器输出、解码器级块、每作业块、码流长度与原因码；表面表与跨帧推导；序列与帧头参数段的寄存器与算式；tile 信息块与 tile 段；分段与环路滤波段；CDEF、环路恢复与行缓冲地址；参考帧段；运动矢量投影段；全局运动段；胶片颗粒段（颗粒块、scaling LUT、缓冲打包与寄存器）；入口的输入、出参、写表、地址标志、超时与原因码 |
| [testing.md](testing.md) | 主机单测的四个程序与覆盖的项；入口的用例；真实输入的八段码流逐帧逐字节核对与第一段两帧的逐字段核对；当前结果与开发板状态；Edge 播放四段合成片源的开发板判据（片源、画面、步骤与判定、运行） |
| `board-checks.psd1` | 开发板判据：切片 `edge-av1web`（Edge 在盖板下放四段合成 AV1 片源，作业数与片源相等）、`direct`（探针的直接提交路径）与 D3D11 视频接口一片、`argon-regs`（色度恢复单位 32 与全 0 段图的两段 Argon）、`errres`（错误恢复位写 1 的对照） |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：[D3D11 视频接口](../../d3d11-video/README.md)（`VID-D11V`）
<!-- docs-tree:deps:end -->
