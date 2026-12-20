# 解码寄存器库公共层的设计

本文件写公共层为什么放在用户态、许可规则、接口总览与寄存器段的组织。

## 概述

视频单元的输入是一张寄存器写表，不是命令流。用户态把格式参数换成"寄存器号 + 值"的列表，内核按[作业校验](../../engine/validation/README.md)的白名单核对后逐条写进单元，最后写启动位 [参考: docs/video/engine/submit-format/README.md:7][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:541-549]。

公共层只含与格式无关的部分：寄存器定义、写表的条目构造与本地核对、输出表面与私有表等缓冲的大小与对齐。各格式模块（H.264、HEVC、VP9、AV1、旧格式、JPEG）只写本格式的字段与导入表。

## 为什么放在用户态

| 理由 | 说明 |
|---|---|
| 输入本来就在用户态 | DXVA 参数集、片头与表面表由 D3D 用户态驱动或探针填好；内核不解析码流，也不会为了寄存器去读用户态的 DXVA 结构 |
| 两份调用方共用一份源码 | D3D 用户态驱动与 `vdecprobe` 都调用同一个库；放在 mesa 的 `src/rockchip/vcodec/` 后，meson 与探针的构建脚本可以编同一份 `.c` |
| 纯逻辑可以在电脑上核对 | 换算不访问设备，单测在主机上逐字段、逐表项比对即可，不占用开发板 |
| 内核不承担格式知识 | 内核只知道"哪些偏移可写、地址范围是否合法"；格式的位域、参考表与缩放表放到用户态，内核改动面小 |

代价是库的输入必须是标准结构，不能依赖厂商的私有扩展字段。本库只认 SDK 的 `DXVA_PicParams_H264` 等结构，表面表里"按场编码、colmv 有效"两项由调用方按表面表给，替代 MPP 扩展结构里的同名字段。

## 许可规则

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- MPP 里只有 Apache-2.0 的文件（各格式的 HAL、寄存器头）与主线的 GPL-2.0 文件只读：位的位置、宽度与段的范围是硬件事实，可以据此自己写定义与换算，但不复制代码段、注释原文或连续的语句 [参考: docs/external/rk3588-video/README.md:64]。
- MPP 里标 `Apache-2.0 OR MIT` 的文件可以按 MIT 取用。CABAC 表只从 `hal_h264d_com.c` 导入，文件头保留原版权行并写明按 MIT 取用 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_com.c:1]。
- 主线的 CABAC 表是 GPL-2.0，不导入；它与 MPP 的表同为 3712 字节，内容相同只作为核对。

## 接口总览

库是不分配内存、不写日志、没有全局可写状态的可重入纯 C（C11）。接口分四组：

| 组 | 作用 |
|---|---|
| 寄存器定义 | 五段的偏移、寄存器常量、字段的移位与宽度、字段拼接 |
| VDPU381 共用段 | H.264、HEVC、VP9 共用的公共段、行缓冲地址、统计段与超时分档 |
| 写表构造 | 初始化头、追加普通值与地址值、按偏移升序输出、出表前按内核规则核对 |
| 缓冲布局 | 输出表面、运动矢量缓冲、行缓冲、私有表的大小、偏移与对齐 |

寄存器定义这一组由 `vdpu381_regs.h` 与 `vcodec_regs.c` 提供：

- `VDPU381_REG(n)` 给出寄存器号 `n` 在单元内的字节偏移。写表的 `Reg` 字段直接用字节偏移，内核写寄存器时用窗口基址加段基址加这个偏移。
- 五段的起始常量是 `VDPU381_SEG_COMMON_BASE` 等五个，段尾常量用于核对段不重叠、最末一段不越过内核允许写的上界 `0x458`。
- 每个字段一对 `*_SHIFT`、`*_WIDTH` 常量；整寄存器宽的字段（码流长度、POC、超时阈值）只给寄存器常量，不拆分。
- `vdpu381_field_pack(value, shift, width)` 把取值取低 `width` 位后左移 `shift` 位，供调用方拼一个寄存器字。`width` 为 32 时取整个 32 位。
- 参考信息与 POC 高位是重复的格子，用 `VDPU381_REF_INFO_REG(slot)`、`VDPU381_REF_INFO_SLOT_SHIFT(slot)`、`VDPU381_POC_HIGH_REF_REG(ref)`、`VDPU381_POC_HIGH_REF_SHIFT(ref)` 换算，避免调用方自己算除法与取余。

VDPU381 共用段这一组也在 `vdpu381_regs.h` 与 `vcodec_regs.c`：H.264、HEVC 与 VP9 在同一个单元上解码，公共段的固定部分、十类行缓冲地址、统计段与超时分档的取值相同，只写一份。各格式的入口只给出不同的部分（格式号、reg012、reg013、片数上限、reg021、reg028），见 [reference.md](reference.md) 第 1.1 节。写表追加与核对失败时，入口的出参除字段名与取值外还带寄存器偏移与核对层的原因码，见 reference.md 第 5 节。

写表构造这一组由 `vcodec_wtab.h` 的 `vcodec_wtab_init`、`vcodec_wtab_add`、`vcodec_wtab_add_addr`、`vcodec_wtab_finish`、`vcodec_wtab_check` 与 `vcodec_wtab_is_addr` 提供：

- 格式号决定单元号：0（HEVC）、1（H.264）、2（VP9）取 VDPU381，17（AV1）取 VDPU981，0x201（MPEG-4）、0x202（H.263）、0x205（MPEG-2）、0x206（MPEG-1）、0x20A（VP8）取 VDPU121，0x300（JPEG）取 rkjpegd；表外的格式号取 VDPU381。四个单元都是解码单元，单元号决定核对用哪一套规则。
- 核对按头里的单元号选规则：1、2、4、5 之一时用它，其它号取 1，共享头因单元号不等报 `UNIT`。规则、可写表、地址表与原因码只有共享头 `driver/video_wtab.h` 一份，库里不另存。
- `vcodec_wtab_is_addr(Format, Reg)` 按同一个映射取共享头的地址表，判断某个偏移是否属于本格式的地址寄存器（1 = 属于，0 = 不属于）。旧格式（VDPU121）的映像发成写表时用它决定哪一条标地址标志，库里不另存一份地址表，见 [legacy/reference.md](../legacy/reference.md) 第 4.1 节。

缓冲布局这一组由 `vcodec_layout.h` 的 `vcodec_layout`、`vcodec_layout_surface` 与 `vcodec_layout_stream_size` 提供：

- 输入是图像的像素宽高、调用方给的行距、`frame_mbs_only_flag` 与码流长度；输出表面、每帧 colmv、一块行缓冲的十类偏移与大小、私有表四段与码流长度的对齐值。
- `FrameMbsOnly` 为 1 是帧编码，为 0 是场或 MBAFF；这一位只影响 colmv 的大小：帧编码按压缩布局，场或 MBAFF 按场高（帧的宏块行数折半）的块布局计算后再乘 2，与 MPP 相同；行缓冲与私有表不变。MPP 的基础行缓冲系数已按两行的需要取大，其按格式细化的值在 MBAFF 时仍小于基础系数计算出的段大小，因此 MBAFF 沿用同一块行缓冲。
- 调用方按这些数分配缓冲，地址寄存器填块起点加段内偏移；尺寸的上下限与拒绝的原因码见 [reference.md](reference.md) 第 3 节。
- 输出表面的核对只有 `vcodec_layout_surface` 一份：行距与对齐高度不小于编码尺寸、不超出 reg018～020 的字段。H.264、HEVC、VP9 的入口都调用它，reg018～020 都取它的结果。

出错时库返回错误码，出参给字段名与取值（例如 `chroma_format_idc = 2`），调用方据此写拒绝原因。本层不写原因行，原因由调用方按自己的日志格式写出。

## 五段与字段

RK3588 的解码单元每帧写五段。前四段（公共、参数、地址、POC 高位）的偏移与寄存器号取自 MPP 与主线两份参照，二者一致；统计段只在 MPP 中定义，厂商内核也写这一段，取 MPP 的偏移。主线把地址段再分成公共地址与格式地址两部分，本库按偏移算，不按主线的结构名算（主线有字段名比实际寄存器号大 1 的情况）[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:24-29][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-regs.h:14-18][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:823-897][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:1019-1026][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:541-561]。

| 段 | 寄存器 | 偏移 | 内容 |
|---|---|---|---|
| 公共 | 8～32 | `0x020`～`0x080` | 格式、次要使能、错误与中断模式、码流长度、片数、行距、块门控、超时阈值 |
| 参数 | 64～112 | `0x100`～`0x1C0` | 首片标志、当前顶底场 POC、三十二个场 POC、每参考的场信息 |
| 地址 | 128～197 | `0x200`～`0x314` | 码流、输出、colmv、行缓冲、CABAC 表、SPS/PPS 格、参考表、缩放表、参考帧与参考 colmv |
| POC 高位 | 200～204 | `0x320`～`0x330` | 三十二个参考与当前图的 POC 高位，只在 RK3588 写 |
| 统计 | 256～277 | `0x400`～`0x454` | 性能计数、QoS 与总线参数；工作计数与性能选择由内核管，不写 |

公共段里 `0x028`（启动位）与 `0x02C`（软复位与中断屏蔽）由内核写；`0x000`（产品号）、`0x380`（中断状态）、`0x41C`（工作计数）、`0x424`～`0x430`（性能选择）也由内核管。库不写这些偏移，写表里出现会被内核拒绝。

公共段的基准值照 MPP 的 `init_common_regs` 的 RK3588 分支与主线的同一段步骤：H.264 的格式号、块门控 `0xfffef`、CABAC 错误使能写 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:447-487][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:232-290]。两份参照对同一寄存器的个别位写法不同（例如块门控的保留位），RK3588 按 MPP 的取值。超时阈值按主线分四档（MPP 写固定值、不分档）；统计段按 MPP 的 `vdpu34x_setup_statistic`，主线不写这一段。两者的取值与依据见 reference.md 第 1.1 节。

参考信息的 16 个参考每格 8 位、每寄存器 4 格，四个标志在格内 0～3 位 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:440-628]；格子在 16 个参考上的分布见 `hal_h264d_vdpu34x.c` 的 `SET_REF_INFO` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:68-88]。POC 高位是 32 个参考每 4 位、每寄存器 8 个，当前图的 4 位在 `0x330` 的低 4 位 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:806-852]。

## 字段的拼法

一个寄存器字可能含多个字段。字段常量只写位置与宽度，不写掩码，拼接统一走 `vdpu381_field_pack`：

- 取值先取低 `width` 位，再左移 `shift` 位。取值超出宽度时截掉高位，避免把相邻字段写坏。
- 调用方拼好一个字后写一条普通条目；地址字段另外带"值是 GPU 地址"的标志。
- 单测对每个字段核对寄存器偏移 4 字节对齐、落在五段之内、`shift + width <= 32`；再用 MPP 的公共段取值拼字与手算对照。

## 构建与单测

- `src/meson.build` 只在 Windows 主机且 gallium panfrost 或 Vulkan panfrost 之一启用时进入本目录，Linux 档与不含 panfrost 的档不受影响。
- 静态库名 `rkvcodec`。共享契约头 `rk3588gpu_wddm.h` 的目录取 mesa 根 `meson.build` 的 `rk3588gpu_drv_dir`（选项 `rk3588gpu-driver-dir`，缺省为 mesa 源码树上三级的 `driver/`），与 kmod 后端、D3D 用户态驱动同一个值；找不到时配置阶段报错并写出路径。
- 主机单测只在 x64 注册（arm64 是交叉档，`meson test` 要 exe wrapper）。用例只包含本目录的头与库，不建屏、不访问设备。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 库放在 mesa 的 `src/rockchip/vcodec/` | 两份调用方共用，meson 与探针构建脚本编同一份源码 | 各调用方各写一份，或放进 gallium 的 panfrost 目录 | [推断] |
| 写表用字节偏移 | 厂商寄存器宏与文档都按字节偏移，调用方不必再乘 4 | 用寄存器号，内核乘 4 | [推断] |
| 字段常量只给移位与宽度 | 拼接只走一个函数，掩码不会在调用方各写一遍而写错 | 每个字段给"值 + 掩码"宏 | [推断] |
| 段常量同时给起始与段尾 | 单测能核对段不重叠、不越过 `0x458`，不靠人工记 | 只给起始 | [推断] |
| 重复格子的换算做成宏 | 参考信息与 POC 高位的除法、取余只写一处 | 调用方各自算下标 | [推断] |
| 错误由调用方写原因 | 库是纯逻辑，不知道内核与探针的日志格式 | 库里打印日志 | [推断] |
| 三种格式共用一份公共段、统计段与超时分档 | 同一单元、同一组取值；改 QoS、门控或超时只改一处，三种格式不会不一致 | 每种格式各写一份常量与函数 | [推断] |
| 统计段的取值按字段拼 | 头文件已有字段的移位与宽度，手写的十六进制常量容易写错一位 | 写合成好的常量 | [推断] |
| 地址判定取共享头的地址表 | 写表核对只留一份：内核与库用同一张表，改表只改一处；旧格式发出时也不必再存一张 | 库里另存 VDPU121 的 8 条与 15 条地址表 | [推断] |
| 映像发出按寄存器号 × 4 逐条追加 | 写表的 `Reg` 是字节偏移，映像按寄存器号索引，换算只写一处；未用到的寄存器写 0，每帧完整的一份 | 调用方自己乘 4，或跳过值为 0 的寄存器 | [推断] |
