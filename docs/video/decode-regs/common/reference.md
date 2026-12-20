# 公共层的接口

本文件写公共层的寄存器定义与写表构建：五段的偏移、字段的移位与宽度、三种 VDPU381 格式共用的写表段、写表构建器的函数、本地核对的原因码与错误出参。设计理由见 [design.md](design.md)。

## 1. 寄存器定义

五段的起始与段尾是单元内的字节偏移，写表的 `Reg` 直接用这个偏移，寄存器号 = 偏移 / 4。段与段不重叠、最末一段不越过内核允许写的上界 `0x458`。

| 段 | 寄存器 | 偏移 | 内容 |
|---|---|---|---|
| 公共 | 8～32 | `0x020`～`0x080` | 格式、次要使能、错误与中断模式、码流长度、片数、行距、块门控、超时阈值 |
| 参数 | 64～112 | `0x100`～`0x1C0` | 首片标志、当前顶底场 POC、三十二个场 POC、每参考的场信息 |
| 地址 | 128～197 | `0x200`～`0x314` | 码流、输出、colmv、行缓冲、CABAC 表、SPS/PPS 格、参考表、缩放表、参考帧与参考 colmv |
| POC 高位 | 200～204 | `0x320`～`0x330` | 三十二个参考与当前图的 POC 高位 |
| 统计 | 256～277 | `0x400`～`0x454` | 性能计数、QoS 与总线参数 |

- 五个起始常量是 `VDPU381_SEG_COMMON_BASE`、`VDPU381_SEG_PARAM_BASE`、`VDPU381_SEG_ADDR_BASE`、`VDPU381_SEG_POC_HIGH_BASE`、`VDPU381_SEG_STAT_BASE`，段尾常量名把 `BASE` 换成 `END` [参考: mesa 的 src/rockchip/vcodec/vdpu381_regs.h:24-34]。
- 每个字段一对 `*_SHIFT`、`*_WIDTH` 常量；整寄存器宽的字段只给寄存器常量，不拆分 [参考: mesa 的 src/rockchip/vcodec/vdpu381_regs.h:39-309]。
- `VDPU381_REG(n)` 把寄存器号换成字节偏移；`vdpu381_field_pack(value, shift, width)` 把取值取低 `width` 位后左移 `shift` 位 [参考: mesa 的 src/rockchip/vcodec/vdpu381_regs.h:37][参考: mesa 的 src/rockchip/vcodec/vcodec_regs.c:29-36]。
- 参考信息与 POC 高位的重复格子用 `VDPU381_REF_INFO_REG(slot)`、`VDPU381_REF_INFO_SLOT_SHIFT(slot)`、`VDPU381_POC_HIGH_REF_REG(ref)`、`VDPU381_POC_HIGH_REF_SHIFT(ref)` 换算 [参考: mesa 的 src/rockchip/vcodec/vdpu381_regs.h:217-273]。

### 1.1 三种格式共用的写表段

H.264、HEVC 与 VP9 都在 VDPU381 上解码，公共段的固定部分、十类行缓冲地址、统计段与超时分档相同。这几段只在 `vcodec_regs.c` 写一份，声明在 `vdpu381_regs.h`；三种格式的入口只给出各自不同的取值。函数都直接追加到已由 `vcodec_wtab_init` 初始化的写表，不排序、不核对，返回 `VCODEC_WTAB_OK` 或核对层的原因码。

| 函数 | 作用 |
|---|---|
| `vdpu381_add_value(Table, Reg, Value, W)` | 追加一条普通值；表满时返回 `COUNT`，`W.Reg` 是这一条的偏移 |
| `vdpu381_add_addr(Table, Reg, Iova, W)` | 追加一条地址值，表满时同上 |
| `vdpu381_write_common(Table, &C, W)` | 公共段 reg008～032（不含内核自管的 `0x028`、`0x02C`）：22 条，`C.WriteErrorCtrl` 为 1 时另写 reg021，共 23 条 |
| `vdpu381_write_rcb(Table, RcbGpu, Rcb, W)` | 十类行缓冲 reg133～142：第 i 类写 `RcbGpu + Rcb[i].Offset`，带地址标志 |
| `vdpu381_write_stat(Table, W)` | 统计段 17 条：reg256～262、264、269～277；内核自管的 `0x41C` 与 `0x424`～`0x430` 不写 |
| `vdpu381_timeout_threshold(Override, AlignedWidth, AlignedHeight)` | reg032 的取值，见下 |
| `vdpu381_stat_perf_ctrl0()`、`vdpu381_stat_perf_ctrl1()`、`vdpu381_stat_qos_ctrl()` | reg256、reg257、reg270 的取值 |

`VDPU381_COMMON` 的成员是公共段里各格式不同的部分：

| 成员 | 寄存器 | H.264 | HEVC | VP9 |
|---|---|---|---|---|
| `DecMode` | reg009 | 1 | 0 | 2 |
| `Reg012`、`Reg013` | reg012、reg013 | 各格式按自己的字段拼 | 同左 | 同左 |
| `StreamSize` | reg016 | 补齐后的码流长度 | 同左 | 同左 |
| `SliceNum` | reg017 | `0x3FFF` | 片数 | 0 |
| `StrideUnits`、`YSizeUnits` | reg018、reg019、reg020 | 输出表面布局的结果（第 3.1 节） | 同左 | 同左 |
| `WriteErrorCtrl`、`ErrorCtrl` | reg021 | 写 | 不写（参考层按错误参考写） | 写 0 |
| `Reg028` | reg028 | 0 | 0 | 概率读写下标 |
| `Timeout` | reg032 | `vdpu381_timeout_threshold` 的结果 | 同左 | 同左 |

其余公共段寄存器写 0，reg026 写 RK3588 的块门控：`block_gating` 字段 `0xFFFEF`，加 `reg_cfg_gating_en`，合成 `0x800FFFEF` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:471][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h265d/hal_h265d_vdpu34x.c:1035][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:801]。reg017～020 写入时经 `vdpu381_field_pack` 按字段宽度（25、16、16、28 位）截取；布局层已核对行距与平面大小不超出字段。

统计段的取值照 MPP 的 `vdpu34x_setup_statistic`，H.264、HEVC、VP9 三个 HAL 都调用这一个函数 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:177-196]；三个值都按 `vdpu381_regs.h` 的字段拼出，字段位置照 MPP 的寄存器结构 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/inc/vdpu34x_com.h:972-983]：

| 寄存器 | 字段与取值 | 合成值 |
|---|---|---|
| reg256 | `axi_perf_work_e` 1、`axi_perf_clr_e` 1、`axi_cnt_type` 1 | `0x0000000B` |
| reg257 | `addr_align_type` 1 | `0x00000001` |
| reg270 | `bus2mc_buffer_qos_level` 255、`axi_rd_hurry_level` 3、`axi_wr_qos` 1、`axi_wr_hurry_level` 1、`axi_rd_qos` 3 | `0x311300FF` |

硬件超时阈值 reg032 照主线 VDPU381 的 H.264 与 HEVC 分四档，比较用"小于"：

| 像素数 `AlignedWidth × AlignedHeight` | reg032 |
|---|---|
| 小于 1920 × 1088 | `0x00EFFFFF` |
| 小于 4096 × 2304 | `0x02CFFFFF` |
| 小于 7680 × 4320 | `0x04FFFFFF` |
| 其余 | `0xFFFFFFFF` |

- 主线的像素数取解码格式（`dst_fmt`）的宽高，解码格式按编码格式的步长向上取整，VDPU381 的 H.264 与 HEVC 宽度步长 64、高度步长 16，因此 1080p 的帧是 1920×1088，恰等于第一档的上界，落在第二档 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-hevc.c:448-457][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:281-290][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.h:28-30][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-546]。
- 本库的宽高由各格式对齐后给出。H.264 与 HEVC 与主线相同：编码宽按 64、编码高按 16 向上对齐，例如 H.264 的 1904×1088 按 1920×1088 判，落在第二档；HEVC 不按 CTB 对齐，1920×1040、CTB 64 的帧按 1920×1040 判，落在第一档。VP9 在主线的 VDPU381 上没有对应实现（主线 VDPU381 只注册了 HEVC 与 H.264 两种编码格式）[参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:513-543]，本库按超块把宽、高都按 64 对齐。VDPU981 上的 AV1 不调用这个函数，照主线与 MPP 写固定周期数 `0xfffffff`（见 [AV1 参考](../av1/reference.md)第 13.5 节）。
- `Override` 非 0 时原样返回，入口把输入的 `TimeoutThreshold` 传进来，故障用例写 1。
- MPP 三种格式都写固定的 `0x3ffff`、不分档 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:478]，本库不采用。

## 2. 写表的构建器

构建器直接工作在 `RKG_VID_SUB_PRIV` 上：初始化头、追加条目、排序、核对都在这个结构里完成，产出的就是提交时交给 `D3DKMTSubmitCommand` 的那份私有数据。结构、magic 与条目编码见[视频提交格式](../../engine/submit-format/reference.md)第 2 节。

| 函数 | 作用 | 返回 |
|---|---|---|
| `vcodec_wtab_init(Priv, Format)` | 清 0 整份结构，写 magic `'WKGR'`、版本 1、单元号（按格式号取）、格式 `Format`、条目数 0、标志 0 | 无 |
| `vcodec_wtab_add(Priv, Reg, Value, Err)` | 追加一条普通寄存器值，`Flags` 的 bit0 为 0 | `VCODEC_WTAB_OK`；表满时为 `VCODEC_WTAB_REJ_COUNT` |
| `vcodec_wtab_add_addr(Priv, Reg, Iova, Err)` | 追加一条地址寄存器值，`Flags` 的 bit0 为 1 | 同上 |
| `vcodec_wtab_sort(Priv)` | 按 `Reg` 升序排列；`Reg` 相同的条目保持追加时的先后 | 无 |
| `vcodec_wtab_check(Priv, ResvStart, ResvSize, Err)` | 按内核的规则核对整份写表，出参可省 | `VCODEC_WTAB_OK` 或原因码 |
| `vcodec_wtab_finish(Priv, ResvStart, ResvSize, Err)` | 排序后再核对，是出表前的最后一步 | 同上 |
| `vcodec_wtab_reason_name(Code)` | 原因码的短名，如 `RANGE` | 静态字符串，未知码为 `?` |
| `vcodec_wtab_kind_name(Kind)` | 内核自管寄存器种类的短名，如 `soft-reset` | 静态字符串，未知种类为 `?` |
| `vcodec_wtab_vdpu981_writable(&Regs)` | 给出单元 2 的可写表（218 个偏移，按偏移升序），`Regs` 可省 | 条数；`*Regs` 指向静态只读的表 |
| `vcodec_wtab_is_addr(Format, Reg)` | 按 `Format` 的单元选共享头的地址表，判断 `Reg` 是否属于本格式的地址寄存器 | 1 = 属于；0 = 不属于 |

- `Format` 按下面的映射决定单元号：0（HEVC）、1（H.264）、2（VP9）取 1（VDPU381）；17（AV1）取 2（VDPU981）；0x201（MPEG-4）、0x202（H.263）、0x205（MPEG-2）、0x206（MPEG-1）、0x20A（VP8）取 4（VDPU121）；0x300（JPEG）取 5（rkjpegd）；其它号取 1。格式号与内核的 `RKG_VID_SUB_FMT_*` 逐项相同。
- 追加只写 `Count` 指定的条目；表满时返回 `COUNT`，`Err` 的 `Field` 为 `header.count`、`Value` 为条目数，不覆盖已有条目。所有接受 `Err` 的函数都允许传 `NULL`。

### 2.1 按单元核对

`vcodec_wtab_check` 不在库里另写一份规则：它调用内核共享头 `driver/video_wtab.h` 的 `RkgVidValidSubmit`，可写表、地址表与判定都取自那里。内核的提交入口用的是同一份，库的结论因此与内核相同。库只按头的 `Unit` 选期望单元（1、2、4、5；其它单元号取 1，共享头报 `UNIT`），再把共享头的结果换成本库的出参并补上字段名。

| 项 | 单元 1（VDPU381） | 单元 2（VDPU981） | 单元 4（VDPU121） | 单元 5（rkjpegd） |
|---|---|---|---|---|
| 格式号 | 0、1、2 | 17 | 0x201、0x202、0x205、0x206、0x20A | 0x300 |
| 范围 | 0x000～0x458（`RKG_VID_REG_LIMIT`） | 0x008～0x628 | 0x0C8～0x278 | 0x004～0x044 |
| 可写表 | 白名单：7 段、166 个偏移（`RkgVidValidVdpu381Writable`） | 218 个偏移（`RkgVidValidVdpu981Writable`） | 107 个偏移：范围内除 0x0DC、0x0E8 | 17 个偏移：范围内全部可写 |
| 地址表 | 按格式取：H.264 与 HEVC 53 个（`RkgVidValidVdpu381AddrH264`），VP9 46 个（`RkgVidValidVdpu381AddrVp9`） | 65 个（`RkgVidValidVdpu981Address`） | 按格式取：MPEG 系 8 个（`RkgVidValidVdpu121AddrMpeg`），VP8 15 个（`RkgVidValidVdpu121AddrVp8`） | 5 个（`RkgVidValidRkjpegdAddress`） |
| 整表核对 | — | — | 0x0D4 的低 4 位等于格式号的低 4 位 | — |

- 单元 1 的可写表按 MPP 的寄存器结构 `Vdpu34xRegSet` 分组（reg8～9、reg12～32、reg64～112、reg128～204、reg256～262、reg264、reg269～277），去掉内核自管的寄存器。范围之内、白名单之外的偏移按原因码 7（`KERNEL`）拒绝：有名字的内核自管寄存器报它的种类（`0x000` 产品号、`0x028` 启动、`0x02C` 软复位、`0x380` 中断、`0x41C` 工作计数、`0x424`～`0x430` 性能选择），其余报 `VCODEC_WTAB_KIND_NOT_WRITABLE`。
- 单元 1 的地址表取厂商内核的 `trans_tbl_h264d`（HEVC 的 `trans_tbl_h265d` 与它逐项相同）与 `trans_tbl_vp9d` [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_rkvdec2.c:105-123]。例如 `0x280`（reg160）只在 VP9 的表里，`0x284`（reg161）只在 H.264 与 HEVC 的表里。
- 单元 2 的可写表照 MPP 的 `hal_av1d_vdpu_reg.h` 中具名、号不大于 394 的偏移，去掉 `swreg0`、`swreg1` 与 64 位地址的高半，共 218 条，从 0x008 到 0x628。AV1 的入口经 `vcodec_wtab_vdpu981_writable` 取共享头的这张表，按序遍历、每个偏移发一条条目，库里不另存一份。
- 单元 2 的地址表取厂商内核 `trans_tbl_av1_vcd` 里落在 0x628 以内的 65 条，每条是 64 位地址的低半 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_av1dec.c:201-209]。
- 单元 4 的可写集合与格式无关：范围内的 109 个偏移里除 0x0DC（中断与状态）、0x0E8（软复位）全部可写，两者由内核读与写。地址表按格式取：MPEG 系（0x201、0x202、0x205、0x206）8 个（量化表 61、直接模式运动矢量 62、输出 63、码流 64、参考 131、134、135、148），VP8 15 个（概率表 61、输出 63、DCT 分区 64、上一帧 131、黄金帧 136、替代帧 137、DCT 分区 1～5 与控制分区续读处 140～145、DCT 分区 6、7 146～147、分段图 149）。
- 单元 4 的整表核对要求写表里有 0x0D4，且它的低 4 位等于格式号的低 4 位。硬件只按 0x0D4 选解码格式，头里的格式号又决定地址表，两者不一致时按一种格式放行的地址会被硬件按另一种格式的寄存器含义使用。缺这一条时出参的 `Entry` 为 `VCODEC_WTAB_NO_ENTRY`、`Value` 为 `0xFFFFFFFF`；不一致时 `Entry` 是这一条的下标、`Value` 是它的值；两种情况 `Reg` 都是 0x0D4、`Field` 都是 `entry.dec_mode`。
- 单元 5 的 17 个偏移全部可写：寄存器 1 是启动寄存器，用户态写使能与图像位、启动位写 0，内核在最后一笔按掩码取用户位再置启动位。地址表 5 个：量化表 9、霍夫曼 min code 表 10、霍夫曼值表 11、码流 12、输出 13。
- 标了地址标志但不在本格式地址表里的条目按 7 拒绝，`Err.Kind` 为 `VCODEC_WTAB_KIND_NOT_ADDRESS`。
- 排序与核对分开，调用方可以只排序；出表前调 `vcodec_wtab_finish`，两条都做。
- 构建器不分配内存、不写日志、没有全局可写状态，可以在每次提交前重复使用。

## 3. 缓冲布局

`vcodec_layout(Width, Height, Stride, FrameMbsOnly, StreamLength, &Layout, &Err)` 算 H.264 的四类缓冲与码流的长度，调用方按这些数分配。`Width`、`Height` 是图像的像素尺寸，`Stride` 是调用方给的行距（字节），`FrameMbsOnly` 为 1 表示帧编码、为 0 表示场或 MBAFF，`StreamLength` 是码流字节数。出错时返回原因码，`Err` 给出字段名与取值。帧编码与场或 MBAFF 的区别只在 colmv：场与 MBAFF 都按场高的块布局计算后再乘 2；行缓冲与私有表用同一套算式。

尺寸的上下限取两份参照的交集：最小 64×64；最大是 SPS 格能装的 12 位宏块数，即宽、高各 4095 个宏块、65520 像素 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:155-156][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:530-539]。像素尺寸不是 16 的倍数时，按 16 向上取整后再数宏块。

拒绝的原因码与出参：

| 码 | 名字 | 条件 | `Err.Field` |
|---|---|---|---|
| 0 | `OK` | 通过 | — |
| 1 | `SIZE_MIN` | 宽或高小于 64 | `width` 或 `height` |
| 2 | `SIZE_MAX` | 宽或高的宏块数超过 4095 | `width` 或 `height` |
| 3 | `STRIDE` | 行距不是 16 的倍数，或行距 / 16 超过 `0xFFFF` | `stride` |
| 4 | `STRIDE_SMALL` | 行距小于 `ALIGN(字节宽, 64)`（只由 `vcodec_layout_surface` 返回） | `stride` |
| 5 | `HEIGHT_ALIGN` | 对齐高度不是对齐步长的倍数，或 `行距 × 对齐高度 / 16` 不小于 `2^28` | `aligned_height` |
| 6 | `HEIGHT_SMALL` | 对齐高度小于 `ALIGN(高, 对齐步长)`（只由 `vcodec_layout_surface` 返回） | `aligned_height` |

`Err.Value` 是该字段的取值。先判宽、高，再判行距。输出表面、行缓冲、私有表的大小用 64 位字段，65520×65520 的亮度加色度超过 4 GiB。

`vcodec_layout` 的表面按编码高度（16 行对齐）算，供调用方分配。行距只核对 16 的倍数与寄存器上界，不核对"不小于"：建解码器时调用方只有暂定行距（D3D11 按 `ALIGN(宽, 16)` 传入）。实际输出表面由 `vcodec_h264_build` 用输入的 `OutputStride`、`OutputHeight` 调 `vcodec_layout_surface` 完整核对。

### 3.1 输出表面

`vcodec_layout_surface(ByteWidth, Height, Stride, HeightAligned, HeightAlign, &Surface, &Err)` 是 H.264、HEVC、VP9 共用的输出表面核对与换算。`ByteWidth` 是亮度一行的字节数（8 位为宽，紧凑 10 位为 `ceil(宽 × 10 / 8)`）；`Height` 是编码高度；`Stride`、`HeightAligned` 是调用方给的行距与对齐高度；`HeightAlign` 是该格式的高度对齐步长（H.264 为 16，HEVC 为 8，VP9 为 64）。依次核对：

1. 行距是 16 的倍数，且行距 / 16 不超过 `0xFFFF`（reg018、reg019 的字段宽 16 位），否则 `STRIDE`。
2. 行距不小于 `ALIGN(ByteWidth, 64)`，否则 `STRIDE_SMALL`。
3. 对齐高度是 `HeightAlign` 的倍数，否则 `HEIGHT_ALIGN`。
4. 对齐高度不小于 `ALIGN(Height, HeightAlign)`，否则 `HEIGHT_SMALL`。
5. `行距 × 对齐高度 / 16` 小于 `2^28`（reg020 的字段宽 28 位），否则 `HEIGHT_ALIGN`。

两条上界的原因：超出时硬件只取字段的低位，实际使用的行距与平面大小和调用方分配的表面不一致。两条"不小于"的原因：硬件按码流的尺寸写满整帧，表面偏小时写到表面之外。H.264（`vcodec_h264_build`）、VP9（`vcodec_vp9_layout`）与 HEVC（`vcodec_hevc_layout`）都调用它，并把原因码换成本格式的原因码；三种格式的 reg018～020 都取它的 `StrideUnits` 与 `YSizeUnits`。

| 字段 | 算法 | 用途 |
|---|---|---|
| `Stride` | 调用方给的 `Stride` | 行距（字节） |
| `StrideUnits` | `Stride / 16` | 写 reg018（亮度）与 reg019（色度） |
| `Height` | 对齐高度（`vcodec_layout` 为 `ALIGN(Height, 16)`） | 亮度行数 |
| `YSize` | `Stride × Height` | 亮度平面大小 |
| `YSizeUnits` | `YSize / 16` | 写 reg020 |
| `ChromaOffset` | `YSize` | 色度起点，紧接亮度 |
| `ChromaSize` | `Stride × Height / 2` | 色度为 4:2:0，高是亮度的一半 |
| `Size` | `YSize + ChromaSize` | 整个表面 |

行距与亮度平面大小的寄存器值以 16 字节为单位，色度紧接亮度 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:256-265]。行距由调用方给，探针取图像宽度按 64 对齐，满足 16 的倍数。

reg018～020 写的是调用方表面的布局，不是本库按码流计算的值。MPP 自己分配输出表面，缺省按系统配置的规则对齐：H.264 行距按 16 字节、对齐高度按 16 行，HEVC 行距按 64 字节、对齐高度按 8 行（VP9 见 [VP9 的接口](../vp9/reference.md)第 1.1 节）[参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:330-342][参考: ext-src/rockchip-mpp/mpp/base/mpp_sys_cfg.c:374-377]。调用方的表面与它不同时，两边的 reg018～020 随之不同，例如 176×144 的 H.264 帧，探针的行距是 192 字节（`0x0C`），MPP 是 176 字节（`0x0B`）。

### 3.2 每帧 colmv

先把宽与高（帧编码取帧高，场或 MBAFF 取场高）各按 64 向上对齐，再按 MPP 的算法算，最后按 128 字节向上对齐 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:198-220][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:682-693][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:752-755]：

| 情形 | 算式 |
|---|---|
| 帧编码（`FrameMbsOnly` = 1） | 段宽 64、段高 16；`head = ALIGN(段数宽, 16) × 段数高`；`payload = 段数宽 × 段数高 × 64 × 16`；`ColmvSize = ALIGN(head + payload, 128)` |
| 场或 MBAFF（`FrameMbsOnly` = 0） | `ColmvSize = ALIGN((W64 / 4) × (F64 / 4) × 16, 128) × 2` |

`W64`、`H64` 是宽、帧高按 64 对齐后的像素数；段数宽 = `W64 / 64`，段数高 = `H64 / 16`。`F64` 是场高按 64 对齐后的像素数，场高是帧的宏块行数折半（奇数向上取整）再乘 16，即 PicHeightInMapUnits × 16：MPP 的高度取 `pic_height_in_map_units_minus1`，在场编码与 MBAFF 的码流里是场高，块布局算完再乘 2 装两个场。1080i 的场高 544 按 64 对齐为 576，`ColmvSize` 为 2211840。当前帧的地址写 reg131（`0x20C`）。

帧编码的压缩布局另有一个按段的公共函数 `vcodec_layout_colmv_compressed(Width, Height, SegWidth, SegHeight)`：段数宽 = `ceil(Width / SegWidth)`、段数高 = `ceil(Height / SegHeight)`，段头与载荷的算式同上表的帧编码一行，结果按 128 字节对齐。`vcodec_layout_colmv_size` 的帧编码一支先把宽、高各按 64 向上对齐，再用段宽 64、段高 16（H.264）或 64（VP9）调用它，H.264 与 VP9 的结果逐值不变。HEVC 用原始宽高、段宽 = `16384 / CTB`、段高 = CTB 调用它，与 MPP 的 `vdpu34x_get_colmv_size` 相同：CTB 64 的段宽是 256、32 是 512、16 是 1024 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:198-220]。

### 3.3 行缓冲

一块行缓冲装 reg133～142 的十类。宽、高先各按 64 向上对齐，每类的大小是 `ALIGN(系数 × 维度, 64)`，按表中次序依次排进一块 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-73]：

| 下标 | 类 | 寄存器 | 作用的维度 | 系数 |
|---|---|---|---|---|
| 0 | `DBLK_ROW` | 139 | 宽 | 22 |
| 1 | `INTRA_ROW` | 133 | 宽 | 6 |
| 2 | `TRANSD_ROW` | 134 | 宽 | 1 |
| 3 | `STRMD_ROW` | 136 | 宽 | 3 |
| 4 | `INTER_ROW` | 137 | 宽 | 6 |
| 5 | `SAO_ROW` | 140 | 宽 | 6 |
| 6 | `FBC_ROW` | 141 | 宽 | 11 |
| 7 | `TRANSD_COL` | 135 | 高 | 1 |
| 8 | `INTER_COL` | 138 | 高 | 3 |
| 9 | `FILT_COL` | 142 | 高 | 67 |

`Layout.Rcb[i]` 给出每类的寄存器号、块内偏移与大小，偏移按上表次序累加；`RcbSize` 是整块的大小。MBAFF（`FrameMbsOnly` 为 0、`MbaffFrameFlag` 为 1）与场编码（`FrameMbsOnly` 为 0、`MbaffFrameFlag` 为 0）都用这一块：上表的系数取自 MPP 的 `vdpu34x_get_rcb_buf_size`，是按两行的需要取的保守值。MPP 另按格式细化 `h264d_refine_rcb_size`，MBAFF 时 DBLK_ROW 取 `宽 × 98` 位、STRMD_ROW 取 `(宽+15)/16 × 154 × 2` 位，都小于上表系数计算出的段大小。细化值只改各段的大小，供内核按 SRAM 分配各段；寄存器偏移仍按基础系数计算的段大小累加。本库按基础系数计算出的更大段排偏移，硬件只用段内前部，因此两种算法都够用 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-73][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:588-638]。主线把每类各分配一块，不拼成一块；本库按 MPP 的拼法 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-rcb.c:111-171]。

作用维度为高的三类（`TRANSD_COL`、`INTER_COL`、`FILT_COL`）本库按帧高算，与主线相同 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:1688-1699]。MPP 的 H.264 HAL 取 `wFrameHeightInMbsMinus1` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:648]，而 MPP 的解析器在这一字段里放的是 `pic_height_in_map_units_minus1` [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_fill.c:135]，`frame_mbs_only_flag` 为 0（场或 MBAFF）时只有帧高的一半；这三类因此比本库小，`INTER_COL` 与 `FILT_COL` 的起点（reg138、reg142）比本库靠前。本库的段不小于 MPP，两种都够用；帧编码的码流两边的高相同，偏移相同。

### 3.4 私有表

| 段 | 大小（字节） | 对齐 | 偏移 | 地址寄存器 |
|---|---|---|---|---|
| CABAC 表 | 3840（928×4 + 128） | 4 KiB | 0 | reg197（`0x314`） |
| 错误信息 | 0 | 4 KiB | 4096 | — |
| SPS/PPS 格 | 12416（256×48 + 128） | 4 KiB | 4096 | reg161（`0x284`） |
| RPS | 384（128×3） | 4 KiB | 20480 | reg163（`0x28C`） |
| 缩放表 | 352（6×16 + 2×64 + 128） | 4 KiB | 24576 | reg180（`0x2D0`） |
| 合计 | 28672 | — | — | — |

- 各段大小取自 MPP 的 `VDPU34X_*` 常量，错误信息段为 0 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:42-64]。
- 主线的结构是 CABAC、缩放表、SPS/PPS、RPS 的次序，地址按结构偏移取；本库按 MPP 的次序与 4 KiB 对齐，寄存器按实际偏移 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:73-78][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-vdpu381-h264.c:351-364]。

### 3.5 码流长度

`vcodec_layout_stream_size(Length)` 把长度按 16 字节向上对齐，结果放在 `Layout.StreamSize`。reg016 写这个值，补的字节为 0；码流的起始地址写 reg128、reg129 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:321][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:437-438]。

## 4. 本地核对

核对调用内核共享头 `driver/video_wtab.h` 的 `RkgVidValidSubmit`，与内核的作业校验是同一份代码。遇到第一个不通过就返回，整份写表一条都不提交。原因码是 `GPU_VIDEO` 里 `VidReject[12]` 的下标，头部常量与共享头的 `RKG_VID_REJ_*` 同号，`vcodec_wtab.c` 的编译期断言锁住这一点。

| 码 | 名字 | 触发条件 | 出参 `Field` |
|---|---|---|---|
| 0 | `MAGIC` | 头的 magic 不是 `'WKGR'`；指针为空按此码 | `priv`（空指针）或 `header.magic` |
| 1 | `VERSION` | 头的版本不是 1 | `header.version` |
| 2 | `UNIT` | 单元号不是 1（VDPU381）、2（VDPU981）、4（VDPU121）或 5（rkjpegd） | `header.unit` |
| 3 | `FORMAT` | 格式号与单元不符：单元 1 收 0（HEVC）、1（H.264）、2（VP9），单元 2 收 17（AV1），单元 4 收 0x201、0x202、0x205、0x206、0x20A，单元 5 收 0x300；单元 4 另有整表核对（写表里 0x0D4 的低 4 位）；单元 1、2、4、5 的写表缺本单元必需的可写寄存器（整表齐备） | `header.format`；单元 4 整表核对不符时为 `entry.dec_mode`；整表齐备不过时为 `entry.full_table` |
| 4 | `COUNT` | 条目数大于 384 | `header.count` |
| 5 | `ALIGN` | `Reg` 不是 4 的倍数 | `entry.reg` |
| 6 | `RANGE` | `Reg` 越过本单元的范围：单元 1 大于 `0x458`，单元 2 小于 `0x008` 或大于 `0x628`，单元 4 在 `0x0C8～0x278` 之外，单元 5 在 `0x004～0x044` 之外 | `entry.reg` |
| 7 | `KERNEL` | `Reg` 不在本单元的可写表里，或标了地址却不在本格式的地址表里 | `entry.reg` |
| 8 | `DUP` | 同一 `Reg` 出现两次 | `entry.reg` |
| 9 | `FLAGS` | 条目的 bit1～bit15 非 0，或头的 `Flags` 非 0 | `entry.flags` 或 `header.flags` |
| 10 | `IOVA_HI` | 地址不小于 `0xFFE00000`（判哪些条目见下文第 7 步） | `entry.value` |
| 11 | `IOVA_RESV` | 地址落在本进程的预留区（同上） | `entry.value` |

判定的先后：

1. 头的 magic、版本、单元号、格式号、标志。
2. 条目数。
3. 每条的对齐与范围。全部条目先过这一步，`0x022`（不对齐）与 `0x028`（内核自管）同时出现时返回 `ALIGN`。
4. 可写表，不论写的是什么值。
5. 重复：报第一次重复，`Entry` 是首次的下标，`Entry2` 是重复的下标。
6. 条目的保留标志位。
7. 地址：标了地址的条目必须在本格式的地址表里；标了地址的值，与在地址表里、没标地址而值非 0 的值，都判地址范围。

单元 1、4、5 的可写表、地址表与整表核对见第 2.1 节。清 cache 的六个寄存器与 `0x518` 在 `0x458` 以上，由范围规则返回 `RANGE`。

地址只判两条：小于 `0xFFE00000`，且不在 `[ResvStart, ResvStart + ResvSize)` 之内；`ResvSize` 为 0 表示没有预留区。值本身是 32 位，“4 GiB 以下”由字段宽度自动满足；地址没对齐、映射不存在都不在这里判。地址表里的寄存器写 0 表示这一路缓冲不用：值为 0 的条目两项都满足，标不标地址都能通过；地址表外、没标地址的条目，值不参与判定。

## 5. 错误出参

`VCODEC_WTAB_ERROR` 的字段 [参考: mesa 的 src/rockchip/vcodec/vcodec_wtab.h:63-71]：

| 字段 | 内容 |
|---|---|
| `Code` | 原因码，与返回值相同 |
| `Entry` | 出错条目的下标；原因在头上时为 `VCODEC_WTAB_NO_ENTRY`（`0xFFFFFFFF`） |
| `Entry2` | `DUP` 时第二次出现的下标；其它原因为 `VCODEC_WTAB_NO_ENTRY` |
| `Reg` | 出错的寄存器偏移；原因在头上时为 0 |
| `Value` | 头的原因填头的字段，`FLAGS` 填条目的 `Flags`，地址的两项填地址，其余条目原因填条目的 `Value` |
| `Kind` | `KERNEL` 的种类 `VCODEC_WTAB_KIND_*`；其它原因为 0 |
| `Field` | 字段名，静态字符串；调用方据此写自己的拒绝原因 |

`Field` 只给字段的基名，条目下标在 `Entry` 里。例如第 3 条条目的 `Value` 落在预留区时，`Field` 是 `entry.value`、`Entry` 是 3、`Value` 是该地址。共享头给出字段名时 `Field` 取它：单元 4 的整表核对为 `entry.dec_mode`，整表齐备为 `entry.full_table`（`Reg` 是按偏移升序第一个缺的偏移，`Entry` 为 `VCODEC_WTAB_NO_ENTRY`，`Value` 为 `0xFFFFFFFF`）；`FORMAT` 落在头上时 `Field` 为 `header.format`。

H.264、HEVC、VP9 的入口出参（`VCODEC_H264_ERROR`、`VCODEC_HEVC_ERROR`、`VCODEC_VP9_ERROR`）在 `Code`、`Field`、`Value` 之后有 `Reg` 与 `SubCode` 两项。写表追加或核对失败时，`Code` 为该格式的 `WTAB`，`Field`、`Value` 原样取核对层的，`Reg` 是出错条目的寄存器偏移，`SubCode` 是核对层的原因码（上表的 0～11）。例如重复写同一偏移时 `SubCode` 是 8（`DUP`），`Reg` 是该偏移，`Value` 是第二次写的值；表满时 `SubCode` 是 4（`COUNT`），`Reg` 是追加失败的那一条，`Value` 是条目数。各格式的入口在开始时把这两项清 0，其它原因码不写它们。转换由 `vcodec_h264_reject_wtab`、`vcodec_hevc_reject_wtab`、`vcodec_vp9_reject_wtab` 完成，供库内部与单测使用。

AV1 的入口 `vcodec_av1_build_ex` 的出参 `VCODEC_AV1_ERROR` 在同样的三项之后有同名、同约定的 `Reg` 与 `SubCode`（见 [AV1 的接口](../av1/reference.md)第 13.1 节）。

## 6. 依据

- 寄存器段、字段的移位与宽度：MPP 的 `vdpu34x_com.h`、主线 `rkvdec-vdpu381-regs.h`，位置见 [common/design.md](design.md) 的“五段与字段”一节。
- 输出表面、colmv、行缓冲与私有表：[参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:42-64][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_vdpu34x.c:588-693][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:31-73][参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec.c:530-539]。
- 可写表、地址表与地址范围：[作业校验的接口](../../engine/validation/reference.md)第 1、2 节；共享头 `driver/video_wtab.h` 的 `RkgVidValidSubmit` 与各单元的表。
- 写表的结构与条目编码：[视频提交格式的接口](../../engine/submit-format/reference.md)第 2 节；共享头 [参考: driver/rk3588gpu_wddm.h:1744-1805]。
