# H.264 编码寄存器库的设计

本文件写编码寄存器库为什么放在用户态、许可规则、分工、接口总览、可写区段的组织与每帧写表的构造。寄存器与接口的逐项定义见 [reference.md](reference.md)。

## 概述

VEPU580 没有命令处理器：一次作业就是一张寄存器写表。用户态把编码参数换成"寄存器偏移 + 值"的条目，内核按作业校验的白名单核对后逐条写进单元，最后写启动位。写表的容器是提交私有数据：16 字节头加条目数组，条目是偏移、标志与值 [参考: driver/rk3588gpu_wddm.h:1829-1856][参考: driver/rk3588gpu_wddm.h:1886-1894]。

一帧要写 1341 个可写偏移。厂商驱动每帧也把七段整段写一遍（约 1440 个字），本库按同样的做法写满，作业之间不会残留上一个作业的值。

本库负责两件事：与格式无关的骨架（可写区段、地址表、写表的构造、排序与本地核对），以及与 H.264 有关的三层（布局、参数集、每帧的写表）。每帧的写表分两段写：控制段与基础段 83 条、调优段 1258 条，合起来正好覆盖全部可写偏移；入口核对每个可写偏移都在表里，缺一个就拒绝。

## 为什么放在用户态

| 理由 | 说明 |
|---|---|
| 输入本来就在用户态 | 编码参数、表面地址与 QP 由用户态驱动填好；内核不解析参数集 |
| 两份调用方共用一份源码 | D3D 用户态驱动与编码探针调用同一个库；放在 mesa 的 `src/rockchip/venc/` 后，meson 与探针的构建脚本编同一份 `.c` |
| 纯逻辑可以在电脑上核对 | 写表构造与核对不访问设备，单测在主机上逐条比对即可，不占用开发板 |
| 内核只做校验与写寄存器 | 内核只知道"哪些偏移可写、地址范围是否合法"；参数到寄存器的换算放在用户态，内核的格式知识少 |

可写区段表、地址表与核对规则只有一份，在内核的共享头 `driver/video_wtab.h`：内核的提交入口与本库都包含它，本库的 `venc_wtab_check` 调用其中的 `RkgVidValidSubmit`（单元 3），本地核对的结论因此与内核相同。同一个文件也按单元 6（VEPU121，JPEG 编码）核对写表，见"单元 6"一节。

## 许可规则

- 本库按 MIT 发布，文件头写 `SPDX-License-Identifier: MIT`。
- MPP 的寄存器结构只读：偏移与区段的范围是硬件事实，可以据此自己写区段表，但不复制代码段、注释原文或连续的语句 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:24-47][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:1-4]。
- 寄存器字段名、函数名与注释自写；写表里每个取值都写明它来自哪个厂商设置函数的哪一项语义，代码按本项目的写法另写。
- 数值表分两种来源。

  - 缩放与量化表不是规范的表，只取 MPP 的 `vepu580_540_h264_flat_scl_tab`（576 个 32 位字）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu5xx_common.c:83-157]。规范 8.5.12 的式 8-316 给出的是解码器的逆向表 `LevelScale8x8 = weightScale8x8 × normAdjust8x8`，位类是 20、18、32、19、25、24 这一组。MPP 的这张表是编码器侧的正向量化表。前六组每组 64 个 16 位项，按取值判断为 QP%6 = 0～5 的六档 [推断]。在 MPP 的寄存器结构里，这六组依次是 `intra8_y`、`intra8_u`、`intra8_v`、`inter8_y`、`inter8_u`、`inter8_v` 六个 64 项的数组 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:1412-1421]。六档的首项依次 13107、11916、10082、9362、8192、7282，与标准的 QP%6 序列一致。第一组的六个位类 13107、12222、16777、11428、15481、20972 是 8×8 变换的正向量化归一化，与逆向表的位类不是同一组数。规范不定义编码器的正向倍率，这张表无法推导，只能原样导入。规范只能核对 QP%6 的序列一致；六个位类作为硬件与变换的事实取用。
  - λ 表（58 项，第 QP + 6 项是 QP 的 λ，参数段取第 6～57 项）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu5xx_common.c:207-223]、AQ 的阈值与步长（`h264_aq_tthd_default`、`h264_P_aq_step_default`、`h264_I_aq_step_default`，各 16 项）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:147-175] 也是调优表，没有规范可推，同样导入。标量取值作为硬件配置事实取用。模式偏置表 `h264_mode_bias` 不导入：`setup_vepu580_rdo_bias_cfg` 按它写的十二个帧内权重随后被调优补丁整组覆盖 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1159-1174][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:167-178]。
  - 色度 KLUT 的权重表（`h264e_klut_weight`，30 个 32 位字）同样从 `hal_h264e_vepu580.c` 导入 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:134-145]。表已按硬件的 18 位字段打包，`setup_vepu580_rdo_pred` 从第 0 项（I 片）或第 4 项（P 片）起取 24 个字整段拷进寄存器 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1135-1138]。整表因此原样导入，两个起点与厂商相同（0 与 4，各取 24 个字，末字是第 23 项与第 27 项）。调优补丁在 P 片上按当前帧的运动标志再选一次起点；本库取的补丁条件（缺省场景、静止内容）下仍是第 4 项（见 [reference.md](reference.md) 第 6 节）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_tune.c:135-139]。导入脚本核对首字 `0x0A000010`、I 片一段的末字 `0x32CBC050`、P 片一段的首字 `0x28000040` 与末字 `0xCC000142`，以及两个起点 0 与 4；来源改变时脚本报错。
  - 导入的做法：`src/rockchip/venc/venc_tables_import.py` 从上面两个文件生成独立的数据文件 `venc_tables_data.c`，文件头保留 MPP 的版权行与 Apache-2.0 许可声明；`venc_tables.c` 只给只读的取值接口，代码、标识符与注释自写。这与 `docs/external/rk3588-video/README.md` 的规则一致：Apache-2.0 的文件随包分发要保留许可头。
  - 导入脚本对已知的落点做核对：缩放表的 QP%6 首项与第一组的六个位类，λ 表与四张 AQ 表的条数，KLUT 权重表的首末字与两段的起点。来源改变时，脚本报错，不会在无提示的情况下生成别的表。

## 分工

| 部分 | 负责的内容 |
|---|---|
| `venc_wtab.c` | 单元号 3、格式号 `0x100`、条目上限 2048、提交私有数据 16,400 字节、核心时钟 594,000 kHz；单元 6（VEPU121）的单元号、格式号与条目上限；可写区段与地址表；写表的初始化、追加、排序与本地核对 |
| `venc_layout.c`、`venc_h264.h` | NV12 输入、FBC 重建帧、缩略帧与码流缓冲的布局；尺寸与行距的检查 |
| `venc_h264_ps.c` | SPS 与 PPS 的字段与字节；`0x3B4`、`0x3B8` 的取值；level 选档；外部参数集的字段核对 |
| `venc_h264_frame.c` | 每帧的控制段与基础段 83 条（含 OSD 的八个地址按普通值 0 写） |
| `venc_h264_tune.c` | 每帧的调优段五段 1258 条，I 片与 P 片不同的项分开 |
| `venc_h264.c` | 每帧的入口（合成写表、核对、核对全覆盖、写参数集）与结果判定（读状态段、推进序列状态）；外部参数集入口（不写参数集、不推进序列状态） |
| `venc_h264_poc2.c` | 片头改写：把一个按 POC 类型 0 写出的片 NAL 改成 POC 类型 2 的片 NAL |
| 内核 | 头、条目数、对齐与范围、可写区段、重复、标志位与地址范围的最终核对；写寄存器并启动作业 |

## 接口总览

库是不分配内存、不写日志、没有全局可写状态的可重入纯 C。接口分六组：

| 组 | 作用 |
|---|---|
| 头与常量 | 单元号、格式号、条目上限、私有数据长度、核心时钟、原因码与种类码的取值 |
| 写表构造 | 初始化头、追加普通值与地址值、按偏移升序排序、出表前排好再核对、核对全部可写偏移都在表里；可写区段与地址表的只读查询 |
| 布局 | `venc_h264_layout` 给出 NV12 输入、重建帧、缩略帧与码流缓冲的大小 |
| 参数集 | `venc_h264_write_headers` 写 SPS 与 PPS；`venc_h264_level_for_mbs` 选 level；`venc_h264_ps_regs` 给 `0x3B4`、`0x3B8` |
| 每帧 | `venc_h264_build` 每帧一次，`venc_h264_finish` 在作业之后判定；中间两层 `venc_h264_frame_wtab` 与 `venc_h264_tune_wtab` 也可单独调用 |
| 外部参数集 | `venc_h264_ext_ps` 核对调用方给的字段并填出一份参数集；`venc_h264_build_ext` 每帧一次，`venc_h264_finish_ext` 在作业之后判定，两者都不写参数集字节、不推进序列状态 |
| 片头改写 | `venc_h264_slice_poc2` 在作业完成之后把片 NAL 的片头改成 POC 类型 2 的片头，处理的是码流字节，与写表无关 |

- `venc_wtab_init` 清 0 整份私有数据并写头：magic `'WKGR'`、版本 1、单元 3、格式 `0x100`、条目数 0、标志 0。
- `venc_wtab_add` 追加普通条目，`venc_wtab_add_addr` 追加地址条目（标志的 bit0 为 1）。表满（2048 条）时返回 `COUNT`，不覆盖已有条目。
- `venc_wtab_sort` 按偏移升序排序，偏移相同的条目保持追加时的先后；`venc_wtab_finish` 先排再核。
- `venc_wtab_check` 调用共享头 `driver/video_wtab.h` 的 `RkgVidValidSubmit` 核对整份写表，返回通过或原因码，出参给出出错条目、寄存器偏移、取值与字段名。原因码与共享头的 `RKG_VID_REJ_*` 同号，`venc_wtab.c` 的编译期断言锁住这一点。
- `venc_h264_build` 按配置算布局与参数集，把两段写表追加到同一份私有数据，排序并核对，再核对每个可写偏移都在表里；IDR 帧把 SPS 与 PPS 写在码流缓冲的开头。出参给出参数集长度、本帧的片头字段与条数。
- `venc_h264_finish` 按内核读回的 `0x02C`、`0x4000`、`0x402C` 判定成败。通过时给出本帧码流的总长度，推进调用方保存的序列状态；不通过时只写原因，序列状态不动。
- `venc_h264_ext_ps` 核对调用方给的参数集字段并填出一份 `VENC_H264_PS`（两个长度写 0）；`venc_h264_build_ext` 用同一个布局、同一份参数集字段与同一个写表构造出整张表，片的 NAL 从调用方给的起点写；`venc_h264_finish_ext` 按同一组判据判成败。
- `venc_h264_slice_poc2` 读回硬件写出的片头、写出不含 `pic_order_cnt_lsb` 的片头并把片数据移动到新的位置，改写后的 NAL 重新转义。

## 可写区段与地址表

可写区段取自 MPP 的七段寄存器结构：控制、基础、码率、参数、RDO、缩放与 OSD [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:24-47][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:87-984]。基础、参数、RDO 与缩放四段的成员在 `Vepu580BaseCfg`、`Vepu580Section3`、`Vepu580RdoCfg`、`Vepu580SclCfg` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:51-253][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:257-434][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:437-1432]。只取具名、非保留的成员，去掉内核自管的八个偏移：产品号 `0x000`、启动 `0x010`、安全清除 `0x014`、中断使能 `0x020`、中断屏蔽 `0x024`、中断清除 `0x028`、状态 `0x02C` 与双核握手 `0x304`。合并后是 29 段、1341 个 4 字节偏移，从 `0x030` 到 `0x347C`；看门狗在 `0x038`，由用户态写。

地址表是基础段的 24 个地址寄存器（`0x280`～`0x2DC`）与 OSD 的 8 个地址寄存器（`0x3050`～`0x306C`），共 32 条。标了地址标志的条目只能落在地址表里；OSD 地址不用时按普通值 0 写，不带标志。本库每帧带地址标志的条目恰是地址表里用到的 13 个：输入三笔、重建写的头与体、参考读的头与体、缩略帧的写与读、码流的四笔。

核对的规则、先后、原因码与种类码与内核单元 3 的作业校验相同。单元 3 没有单独的范围一步：对齐之后直接判可写区段，区段之外的偏移（内核自管的八个、区段之间的保留偏移、`0x347C` 之后的状态段与调试段）一律按 `KERNEL`（7）拒绝，种类是 `not-writable`（6）；标了地址却不在地址表里的条目也按 `KERNEL` 拒绝，种类是 `not-address`（7）。原因码 6（越过范围）在本库里只有单元 6 用（见下一节），本库的单元 3 不产生它。地址值另判两条：小于 `0xFFE00000`、不在本进程的预留区。

## 单元 6（JPEG 编码的写表）

同一个 `venc_wtab.c` 也构造 JPEG 编码（VEPU121，单元 6）的写表。单元号、格式号与条目上限各有一个常量（`VENC_WTAB_UNIT_VEPU121` 是 6、`VENC_WTAB_FMT_JPEGE` 是 `0x402`、`VENC_WTAB_MAX_ENTRIES_VEPU121` 是 384），编译期断言与共享头的 `RKG_VID_SUB_UNIT_VEPU121`、`RKG_VID_SUB_FMT_JPEGE`、`RKG_VID_SUB_MAX_ENTRIES_VEPU121` 相等。提交私有数据仍是同一份 `VENC_WTAB_PRIV`（16,400 字节，条目数组 2048 项），单元 6 的 384 条上限由共享头的单元描述收，调用者不必另开一份结构。

两组函数按单元选表：`venc_wtab_init_unit`、`venc_wtab_check_unit`、`venc_wtab_finish_unit` 各多一个单元号入参；`venc_wtab_init`、`venc_wtab_check`、`venc_wtab_finish` 是以单元 3 调它们的薄包装，签名与行为不变（编码探针直接调这三个）。`venc_wtab_complete`、可写区段与地址表的查询仍只指单元 3：JPEG 一次写全部 184 个寄存器，"每个偏移写一遍"由发出的条目数保证。

单元 6 与单元 3 的规则差别都在共享头的单元描述里：

| 步 | 单元 3 | 单元 6 |
|---|---|---|
| 范围 | 没有这一步，段外的偏移按可写表拒绝 | `0x000`～`0x2DC`，越界按 `RANGE`（6）拒绝 |
| 可写表 | 按格式号选 H.264 或 HEVC 一张 | 范围内 184 个偏移全部可写 |
| 条目上限 | 2048 | 384 |
| 格式号 | `0x100`、`0x101` | 只收 `0x402` |
| 地址表 | 32 个（基础段与 OSD） | 10 个（厂商 JPEG 模式的地址表） |
| 整表核对 | 没有 | `0x19C`、`0x1A4`、`0x1AC`、`0x1B4` 四个控制寄存器，不通过按 `FORMAT` 拒绝 |

原因码 6 是两个单元共用的一个编号：单元 3 不产生它（没有范围一步），单元 6 的范围一步用它，短名 `RANGE`，字段名 `entry.reg`。单元 6 的整表核对不通过时字段名取共享头给出的 `entry.enc_format`、`entry.mb_size`、`entry.data_endian.test`、`entry.int_ctrl`、`entry.rst_ctrl`；格式号本身不是 `0x402` 时仍是 `header.format`。四条规则与 JPEG 一侧的写法见 [JPEG 编码的设计](../jpeg/design.md) 的"写表"。

## 每帧的写表

一帧写一遍，分两段：

| 段 | 条数 | 偏移 | 来源 |
|---|---|---|---|
| 控制段与基础段 | 83 | `0x0030`～`0x005C`、`0x0280`～`0x03F4`、OSD 的八个地址 | MPP 的 `setup_vepu580_normal`、`setup_vepu580_prep`、`setup_vepu580_codec`、`setup_vepu580_io_buf`、`setup_vepu580_recn_refr`、`setup_vepu580_me` |
| 调优段 | 1258 | `0x1000`～`0x10E0`、`0x1700`～`0x19CC`、`0x2000`～`0x21E4`、`0x2200`～`0x2C98`、`0x3000`～`0x347C` | MPP 的 `setup_vepu580_rdo_pred`、`setup_vepu580_rdo_cfg`、`setup_vepu580_rdo_bias_cfg`、`setup_vepu580_rc_base`、`setup_vepu580_l2` 在固定 QP、不开 ROI 与 AQ、不开 OSD 时的取值，再经调优补丁在缺省场景、静止内容下覆盖（[reference.md](reference.md) 第 6 节） |

两段相加正好 1341 条，与可写偏移的总数相同。入口在排序与本地核对之后再核对每个可写偏移都在表里（`venc_wtab_complete`）：某一段漏写一个偏移时按 `TABLE` 拒绝，给出缺的第一个偏移，不补 0。"每个偏移写一遍"因此由两段写表本身给出，漏写在出表前就报出来。

- 入口把布局与参数集算好后，把同样的配置交给两层：控制段与基础段按 `0x300` 的语法、`0x310` 的尺寸、`0x318` 的输入格式写；调优段按片类型与 QP 写。
- 入口可选地接收码率控制计算得到的一帧决定（入参 `VENC_H264_ENCODE.Rc`）：给出时帧 QP 取决定里的帧 QP，`0x0350`～`0x0358` 与调优段的 `0x1000`～`0x103C` 按码率控制计算得到的码率段取值写；为 NULL 时按固定 QP 写，与不开码率控制时逐字节相同。码率模型与码率段的取值见[码率控制](../rate-control/README.md)的 [design.md](../rate-control/design.md) 与 [reference.md](../rate-control/reference.md)。
- 帧类型有三种：IDR、P 与非 IDR 的帧内帧（I），取值在 `venc_rc.h` 的 `VENC_FRAME_*`，H.264 与 HEVC 共用一套，"是否帧内帧"与"码率模型的帧类型"两个判定也只在那里写一份。三种帧的差别在片头与参考：
  - 帧内帧（IDR 与 I）的参考读与缩略帧读指向本帧的重建帧（不写 0 地址），预测运动矢量的范围写 0，调优段取 I 片的表，`slice_type` 写 2（I）。P 帧读另一份重建帧，`slice_type` 写 0。
  - `nal_unit_type` 只有 IDR 写 5，P 与 I 写 1（ITU-T H.264 的 NAL 单元类型表）；`idr_pic_id` 只有 IDR 写序列状态的值，P 与 I 写全 1（片头只在 `IdrPicFlag` 为 1 时有这个字段 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.3，第 53 页]；厂商驱动给 P 片也写全 1）。
  - I 帧的 `frame_num` 与 POC 照 P 帧推进，不复位；它之前必须有 IDR（编码视频序列从 IDR 开始 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.4.1.2.2，第 71 页]），自写参数集的入口按 `HaveIdr` 判。I 帧不写参数集，`HeaderLen` 为 0。
  - 参考标记：片头的 `dec_ref_pic_marking` 由硬件按 `0x3C8`～`0x3D0` 写，三个寄存器都写 0。规范在 `IdrPicFlag` 为 1 时写 `no_output_of_prior_pics_flag` 与 `long_term_reference_flag`，否则写 `adaptive_ref_pic_marking_mode_flag` [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.3.3，第 57 页]；三个标志取 0 时两种写法都是滑动窗口。
  - 厂商驱动的 H.264 编码只把 IDR 编成帧内帧：`mpp_enc_refs.c` 的 `is_intra` 取 `is_idr` [参考: ext-src/rockchip-mpp/mpp/base/mpp_enc_refs.c:296]，`h264e_slice_update` 按 `is_idr` 选片类型 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_slice.c:57-63]，`h264e_dpb.c` 的 "i" 只是调试打印 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_dpb.c:60]。非 IDR 的帧内帧因此没有厂商写法可照，`0x3B0`、`0x3BC`、`0x3C0` 三个寄存器按厂商 `setup_vepu580_codec` 的同名字段 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:921-950] 与上面的规范条款写。硬件按哪一个寄存器字段决定写不写 `idr_pic_id` 与哪一种 `dec_ref_pic_marking`，无参考：芯片手册的 `VEPU580_SYNT_NAL_H264`（`0x3B0`）、`VEPU580_SYNT_SLI0_H264`（`0x3BC`）、`VEPU580_SYNT_SLI1_H264`（`0x3C0`）只列出字段名与位置，没有说明片头的写法 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:19131-19148][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:19309-19333][参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:19399-19409]；MPP 各代编码核（VEPU540C、VEPU580、VEPU510、VEPU511、VEPU511A）都按片类型写 `idr_pid`、按 `is_idr` 写 `nal_unit_type` [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:925、949][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu540c.c:607][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu510.c:906][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu511.c:821]，而片类型 I 与 IDR 在 MPP 里总是一起出现，读不出硬件看的是哪一个。本库按规范的条件写（I 帧 `idr_pic_id` 写 0xFFFF，与 P 片相同；若硬件以 0xFFFF 表示不写，这一写法同样成立）[推断]。硬件若按片类型写片头，I 帧的片头会多出 `ue(v)` 的 `idr_pic_id` 并按 IDR 写参考标记，码流不成立；寄存器无法避开这种情况，因此由开发板判据裁定：编码探针 `-h264e` 的 `intra_352x288` 一段（IDR、I、I、P），判据见 [testing.md](testing.md) 的“非 IDR 帧内帧的片头”一节。
- 看门狗 `0x038` 在控制段里，按一帧 16 对齐后的像素数分四档时限（50、100、200、400 毫秒），每毫秒的计数是核心时钟除以 256（594 MHz 时为 2320）。`-fault` 用例的用户态把 `0x038` 写 1，由它自己改，与本库无关。

## 外部参数集入口

编码组件的调用方不总是让库自己写参数集。D3D12 视频编码规定宿主按 API 的载荷写出整条码流，包括 SEI、VUI、VPS、SPS、PPS 等 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:50]；宿主把参数集写在码流缓冲的开头，把"缓冲地址 + 本帧的起始偏移"作为本帧的码流起点交给驱动。因此库另有一条入口：参数集的字段由调用方逐帧给，库只写片的 NAL。

- 参数集的字段（`VENC_H264_EXT_PS`）是 SPS 与 PPS 的语法元素，期望值由 D3D12 规范第 6.0.0 节给出，取值由调用方的换算给出；本层只核范围。填出的 `VENC_H264_PS` 里两个长度写 0：参数集字节不由本库写。
- 每帧的写表与自写参数集时是同一份：布局、两层写表、排序、本地核对与全覆盖判定都是同一组函数，两条路径只在参数集与序列状态两步的取值来源上不同。字段相同、地址相同时两张表逐条相同；码流缓冲的起点与上界两个地址条目按调用方给的 `Stream` 与 `StreamCap` 写，外部参数集入口的起点在参数集之后。
- 帧号、POC、`idr_pic_id` 与"本帧写哪块重建帧、参考读哪块"由调用方逐帧给：入口把它们装进现有的 `VENC_H264_FRAME`（`RecnIndex` 恒 0，本帧写的放 `Recn[0]`、参考读的放 `Recn[1]`），帧写表函数按 `RecnIndex` 选块的逻辑因此不用改。库不推进、不保存跨帧状态，同一组入参每次写出的表相同。
- 本帧不作参考时（D3D12 的 `USED_AS_REFERENCE_PICTURE` 为 0）`0x3B0` 的 `nal_ref_idc` 与 `0x300` 的当前帧作参考位都写 0，照厂商驱动按片头的 `nal_reference_idc` 取这一位的做法 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:921]。P 帧与 I 帧都可以不作参考。
- IDR 帧必然作参考：WebCodecs 的手动参考下关键帧可以不带 update（`UsedAsReference` 为 0），7.4.1 又要求 IDR 的 `nal_ref_idc` 不为 0 [参考: ITU-T H.264 7.4.1]，所以 `NonRef` 为 1 的 IDR 收下并按作参考写片头——`0x3B0` 的 `nal_ref_idc` 3、`0x300` 的当前帧作参考位 1，出参的 `Slice.NalRefIdc` 同值；IDR 的长期标记（`0x03C8` 的 `long_term_reference_flag`）也只在作参考时有意义，两者不再互相矛盾。
- 码流容量不按布局的 `StreamMin` 判：缓冲大小由宿主定，容量不够由硬件的溢出位报出，结果判定按 `OVERFLOW` 与 `LENGTH_MAX` 拒绝。
- POC 类型 2 时 `0x3B4` 的 POC 位宽取调用方给的 `log2_max_pic_order_cnt_lsb_minus4`，硬件写出的片头仍是 POC 类型 0 的片头：`0x3B4` 只有三个字段，没有 POC 类型 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:138-144]，厂商驱动在 VEPU580 上固定按 POC 类型 0 写 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_api_v2.c:122-131]。

## 片头改写（POC 类型 2）

硬件只按 POC 类型 0 写片头：基础段的 `0x3B4` 只有 `log2_max_frame_num_minus4`、`direct_8x8_inference_flag` 与 POC 低位位宽三个字段，没有 POC 类型 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580_reg.h:136-143]，厂商驱动在 VEPU580 上固定按 POC 类型 0 配置硬件 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_api_v2.c:122-131]。宿主按 POC 类型 2 写 SPS 时，`pic_order_cnt_lsb` 不该出现在片头里，硬件却写了：解码端按宿主的 SPS 解析片头会从一开始就错位。

`venc_h264_slice_poc2` 因此在作业完成之后处理码流字节：读回硬件写出的片头，原样写出一份不含 `pic_order_cnt_lsb` 的片头，再把片数据按去掉的位数移动到新的位置。

- 片头按 7.3.3 读，只含本库用到的字段；读出与写回的字段完全相同，只有 `pic_order_cnt_lsb` 丢掉。读片头的位宽来自调用方的参数集（两个长度位、熵编码、去块参数存在），与硬件写片头时取自 `0x3B4`、`0x3B8` 的字段是同一组。
- 读写都在去转义之后的 RBSP 上做：读的时候跳过 `00 00 03` 里插入的 `0x03`，写的时候整段重新转义 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.4.1]。厂商驱动的做法是把片数据按位移动到新的位置，移动的时候去转义、写的时候补转义 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_slice.c:975-1092]；本库的做法等价，但分两步：先在 RBSP 上逐位复制，再整段转义，片头与片数据的接缝处因此也正确。
- CABAC 的片数据本来就从字节边界起，改写后的片头补 `cabac_alignment_one_bit` 到字节边界，再接原来的片数据字节；CAVLC 的片数据紧接片头的末位，整体左移去掉的位数，`rbsp_stop_one_bit` 之后补零到字节边界 [参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 7.3.4、7.3.2.10]。
- 改写后的 NAL 可能比原来长：CAVLC 位移之后可能新出现 `00 00 0x`，要多插防竞争字节（本库的单测里有一例 19 字节变 20 字节）。`Dst` 与 `Src` 因此不能是同一块，容量不够时按原因码拒绝并给出所需的字节数。
- 一帧一片：`Src` 里在第一个起始码之后还有起始码时拒绝，不做多片的改写，也不做厂商驱动的长期参考与多参考的前缀 NAL。

库不决定何时调用：调用方在参数集的 POC 类型为 2 时，作业完成且结果判定通过之后调用，用改写后的长度替换本帧的字节数。调用约定见 [reference.md](reference.md) 第 8 节。

## 构建与单测

- `src/meson.build` 只在 Windows 主机且 gallium panfrost 或 Vulkan panfrost 之一启用时进入本目录，与 `rockchip/vcodec` 同一条件；Linux 档与不含 panfrost 的档不受影响。
- 静态库名 `rkvenc`。共享契约头 `rk3588gpu_wddm.h` 的目录取 mesa 根 `meson.build` 的 `rk3588gpu_drv_dir`（选项 `rk3588gpu-driver-dir`，缺省为 mesa 源码树上三级的 `driver/`），与解码寄存器库同一个值；找不到时配置阶段报错并写出路径。
- 主机单测只在 x64 注册（arm64 是交叉档，`meson test` 要 exe wrapper），两组：`rkvenc_wtab` 与 `rkvenc_h264_ps`。用例只包含本目录的头与库，不建屏、不访问设备；覆盖范围见 [testing.md](testing.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 |
|---|---|---|
| 库放在 mesa 的 `src/rockchip/venc/` | 两份调用方共用，meson 与探针构建脚本编同一份源码 | 各调用方各写一份，或放进 gallium 的 panfrost 目录 |
| 本地核对直接调用内核的共享头 | 用户态在提交前就能核对，规则与表只有一份，内核改了库随之一起改 | 库自带一份表，两边靠注释维持一致；或只靠内核拒绝，出问题再从日志里找 |
| 可写区段按连续的偏移区间表示 | 1341 个偏移只存 29 对端点，查询与核对都简单 | 逐个偏移列一张大表 |
| 地址条目另带标志 | 内核按标志判地址范围；普通值与地址值不会混淆 | 按寄存器号推断是否为地址 |
| 排序与核对分开 | 调用方可以只排序或只核对；出表前用 `finish` 一次做完 | 构造器里隐式排序 |
| 每帧整段写满 | 作业之间不残留上一个作业的寄存器值；确定性用例才能逐字节相同 | 只写与本帧有关的偏移，其余靠内核保存 |
| 入口合成两段并核对全覆盖 | 调用方只给配置与地址；"每个可写偏移写一遍"由库核对，漏写时报出缺的偏移 | 调用方自己拼表，漏写的偏移难以发现；入口补 0，漏写被静默掩盖 |
| 参数集先写进本地缓冲 | 写表没有通过核对时不写码流缓冲，重试同一帧不会留下半份参数集 | 直接写进码流缓冲，失败后需要调用方清理 |
| 序列状态放在调用方 | 库没有全局可写状态；两帧之间要保存的只有四项 | 库里存静态变量 |
| 结果判定在库里 | 判据（完成位、错误位、长度、溢出位）与库的接口有关，探针与用户态驱动共用一份 | 每份调用方各判一遍，判据容易写岔 |
| 错误由调用方写原因 | 库是纯逻辑，不知道内核与探针的日志格式；库只给字段名与取值 | 库里打印日志 |
| 另有外部参数集入口，不写参数集、字节数只是片 NAL | D3D12 规定宿主写参数集与整条码流；库只管寄存器写表 | 让宿主也调自写参数集的入口，参数集被写两遍 |
| 外部参数集入口与自写入口共用写表构造 | 同一帧同一组字段时两条路径的写表逐条相同，只有一处算法要改 | 另写一份写表构造，两边容易写岔 |
| 写哪块重建帧、读哪块参考由调用方逐帧给 | D3D12 的重建帧与参考由应用指定，驱动不能自选 | 库在两块之间交替，按 DPB 自选 |
| 外部参数集入口不按 `StreamMin` 拒绝容量 | 码流缓冲的大小由宿主定；容量不够由硬件的溢出位报出 | 按布局的最小值拒绝，宿主无法用更紧的缓冲 |
| 外部参数集的帧号、POC 与 `idr_pic_id` 由调用方给，结果判定不推进 | 与宿主写的 SPS 的两个长度位相合；库没有跨帧状态 | 库自己推进，与调用方的计数打架 |
| POC 类型 2 的片头在作业完成之后改写，不要求硬件直接写 | 硬件只按 POC 类型 0 写片头，`0x3B4` 没有 POC 类型字段；厂商驱动同样在作业之后改 | 能力一侧对 POC 类型 2 报告不支持，宿主写不了这种参数集 |
| 改写后在 RBSP 上重新写、整段重新转义 | 片头与片数据的接缝处新出现或消失 `00 00 0x` 时也正确；一个写入器处理全部字节 | 在转义后的字节上按位复制，接缝处要单独处理防竞争字节 |
| 改写后另给一块缓冲，允许变长 | 位移之后可能多出防竞争字节，原地改写装不下 | 原地改写，容量不够时截断 |
| 片头的取值超出本库支持时按原因拒绝 | 本库只编 I 片与 P 片、一个参考、不做自适应参考标记；猜语义会让改写后的片头与片数据不配套 | 按读到的值原样写，把不支持的配置带进码流 |
