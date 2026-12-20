# 码率控制的参考

本文件写码率控制的对外接口、结构字段、原因码、码率模式的编号、码率段寄存器与 QP 和的来源。设计理由见 [design.md](design.md)。

## 1. 接口

本库的接口函数与两个编码格式一侧的接入。函数不分配内存、不写日志；传错指针或取值越界时返回原因码，`Err` 给出字段名与取值（`Err` 可以省）。原型的注释写在 `venc_rc.h`。

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `venc_rc_reason_name` | 写拒绝原因的调用方、单测 | 入参是原因码，返回短名 | 表外的码返回 `?` |
| `venc_rc_default_bps` | Media Foundation 前端（`mftransform.cpp` 的输出类型）、单测 | 入参是宽、高与帧率的分子分母，返回目标码率（bit/s） | 头里的 `static inline`，供不链接本库的调用方用；每像素每帧 1/8 位，截到 `VENC_RC_BPS_MIN`～`VENC_RC_BPS_MAX`，宽高或帧率为 0、宽高超过 8192、分母超过 65535 时返回 0；不核对、不写状态；推法与系数出处见 [design.md](design.md) 的"缺省码率" |
| `venc_rc_check_config` | 需要单独核对配置的调用方；`venc_rc_init` 内部先调一次 | 入参是配置与拒绝出参，返回 `VENC_RC_OK` 或原因码 | 只核对，不写状态；判定次序见第 3 节 |
| `venc_rc_init` | 调用方，序列开始时一次 | 入参是配置与状态存储，返回原因码 | 核对配置并写状态初值；被拒时状态不动 |
| `venc_rc_reinit` | 调用方，改码率时（状态已由 `venc_rc_init` 写过） | 同上一行 | 按新配置重写状态，只保留 `NextIRatio`（照 MPP 改码率时不清 I 帧附加修正）；被拒时状态不动 |
| `venc_rc_frame_start` | 调用方，每帧一次 | 入参是只读的状态与帧类型，写出本帧的决定 | 不改状态；被拒时决定全为 0 |
| `venc_rc_reencode` | 支持超标重编的调用方，首遍完成后可选一次 | 入参是只读的状态、本帧决定、首遍结果与重编标志出参 | 不改状态；超标且可升 QP 时就地更新决定的 `Qp`、`Ratio`、`CurScaleQp` 并置 `*OutReencode = 1`，否则置 0；被拒时决定不动 |
| `venc_rc_frame_end` | 调用方，作业完成之后一次 | 入参是状态、本帧的决定与结果 | 推进状态；被拒时状态不动 |
| `venc_rc_hw_params` | H.264 入口（`venc_h264_build`）与单测 | 入参是本帧的决定与一行、一列的块数，写出码率段的取值 | 被拒时取值全为 0 |
| `venc_rc_hw_params_h265` | HEVC 入口与单测 | 入参同上一行，块数是一行与一列的 CTU 数（`ceil(宽/64)`、`ceil(高/64)`） | 与 `venc_rc_hw_params` 并列，出参复用 `VENC_RC_HW`；六处取值不同见第 5 节，固定 QP 时两者逐位相同；被拒时取值全为 0 |
| `venc_rc_alloc_bits` | `venc_rc_frame_start` 内部、单测 | 入参是只读状态与帧类型，返回目标位数 | 状态须是 `venc_rc_init` 写过的非固定 QP 状态，函数不核对 |
| `venc_rc_next_i_ratio` | `venc_rc_frame_start` 内部、单测 | 入参是只读状态，返回 I 帧附加修正的新值（1/64 QP） | 同上 |
| `venc_rc_first_qp` | `venc_rc_frame_start` 内部、单测 | 入参是目标位数与 16×16 块数，返回起始 QP | 目标位数为 0 或负时返回 26 |
| `venc_rc_ratio_cbr` | `venc_rc_frame_start` 内部、单测 | 入参是只读状态，返回 QP 修正量（1/64 QP） | 同上 |
| `venc_rc_ratio_vbr` | `venc_rc_frame_start` 内部、单测 | 同上一行 | 同上 |
| `venc_rc_reenc_ratio_cbr` | `venc_rc_reencode` 内部、单测 | 入参是只读状态、目标位数、首遍实际位数与帧类型，返回重编修正量（1/64 QP） | 同上 |
| `venc_rc_reenc_ratio_vbr` | `venc_rc_reencode` 内部、单测 | 入参是只读状态、目标位数与首遍实际位数，返回重编修正量（1/64 QP） | 同上 |
| `venc_h264_rc_result` | 调用方，结果判定通过之后 | 入参是结果判定的出参、参数集与 QP 之和，写出 `VENC_RC_RESULT` | 位数是 `FrameBytes × 8`，块数是参数集的宏块数 |
| `VENC_H264_ENCODE.Rc` | 调用方填进每帧的入口入参 | 指向 `VENC_RC_FRAME`，或为 NULL | 不为 NULL 时帧 QP 取它，码率段按 `venc_rc_hw_params` 写；为 NULL 时按固定 QP 写，与不开码率控制逐字节相同 |

- `venc_h264_build` 只检查帧类型：决定的帧类型与入口的帧类型不同时按 `VENC_H264_BUILD_REJ_RC` 拒绝，字段 `rc.frame_type`，内层码是 `VENC_RC_REJ_TYPE`。帧 QP 直接取 `Rc->Qp`，不与入口的 `VENC_H264_FRAME.Qp` 比较；大于 51 时按 `VENC_H264_BUILD_REJ_QP` 拒绝，字段 `rc.qp`（不给码率出参时是 `qp`），不设内层码。
- `Rc->PicQp` 与本帧的帧 QP 相同这一条在写表的两层各查一次：`venc_h264_frame_wtab` 按 `VENC_H264_FRAME_REJ_QP` 拒绝，`venc_h264_tune_wtab` 按 `VENC_H264_TUNE_REJ_QP` 拒绝，字段都是 `rc.pic_qp`；`venc_h264_build` 把它们转成 `VENC_H264_BUILD_REJ_FRAME` 并带上内层码。
- `venc_h264_rc_result` 只接受结果判定通过之后的出参：`FrameBytes` 为 0 时按 `INPUT` 拒绝，字段 `out.frame_bytes`。
- 位数按整条码流计算（含 IDR 帧写在开头的参数集），码率约束的是整条码流。

## 2. 结构

### 2.1 配置 `VENC_RC_CFG`

| 字段 | 含义 | 取值范围 |
|---|---|---|
| `Mode` | 码率模式 | `VENC_RC_MODE_*`；0～4 可用，5、6 与大于 6 的值拒绝 |
| `TargetBps` | 平均码率（bit/s） | 1000～800,000,000；固定 QP 不看 |
| `PeakBps` | 峰值（bit/s） | 峰值受限与低延迟两种模式用；不小于 `TargetBps`，不超过 800,000,000 |
| `FpsNum`、`FpsDen` | 帧率的分子与分母 | 都非 0；`FpsNum` 不小于 `FpsDen`（帧率不小于 1 帧/秒）；`FpsDen` 不超过 65,535；`FpsNum × 3 / FpsDen` 不超过 1024 |
| `GopLen` | 两个 I 帧的间隔 | 0 表示只有首帧是 I，1 表示全是 I；分配用的长度：0 与超过 500 取 500，1 也取 500 且 I 帧与 P 帧的位数比取 16/16 |
| `QpInit` | 起始 QP | −1（自动）或 0～51；固定 QP 下是固定 QP，自动时取 26 |
| `QpMinI`、`QpMaxI` | I 帧宏块 QP 的下限与上限 | 各 0～51，下限不大于上限 |
| `QpMinP`、`QpMaxP` | P 帧宏块 QP 的下限与上限 | 各 0～51，下限不大于上限 |
| `QpDeltaIp` | I 帧比 P 帧低的 QP | 0～7 |
| `BufferMs` | 低延迟的缓冲时长（毫秒） | 1～60,000，且缓冲要装得下一帧的位数；其余模式不看 |
| `Width`、`Height` | 图像的宽与高（像素） | 各 1～8192；按 16×16 块数查首个 I 帧的 QP |

### 2.2 一帧的决定 `VENC_RC_FRAME`

| 字段 | 含义 |
|---|---|
| `TargetBits` | 本帧的目标位数；固定 QP 为 0 |
| `InsBps` | 把目标位数计入码率窗口之后的瞬时码率 |
| `FrameType` | `VENC_RC_FRAME_I` 或 `VENC_RC_FRAME_P`，与 IDR、P 帧同值 0、1 |
| `FrameIndex` | 本帧的序号：帧开始时的已结束帧数 |
| `Qp` | 帧 QP，0～51 |
| `QpMin`、`QpMax` | 宏块 QP 的下限与上限 |
| `RcEnable` | 1 表示开宏块级码率控制；0 表示固定 QP |
| `Ratio` | 本帧的 QP 修正量（1/64 QP） |
| `NextIRatio` | I 帧附加修正的新值（1/64 QP） |
| `CurScaleQp` | 本帧之后的定点 QP（1/64 QP） |
| `Penalty` | 本帧用掉的低延迟加量 |

后四项是帧结束要提交的中间量，调用方不改。

### 2.3 一帧的结果 `VENC_RC_RESULT`

- `FrameBits`：实际位数，含软件写在码流开头的参数集；不超过 2^36，超过时按 `BITS` 拒绝。
- `QpSum`：硬件读回的宏块 QP 之和（`0x400C`），原样传入。
- `QpBlocks`：求和的块数，H.264 是 16×16 宏块数，HEVC 是编码尺寸里的 8×8 块数 `(CodedW / 8) × (CodedH / 8)`（1920×1080 是 32400）；为 0 时平均 QP 记 0。

### 2.4 码率段的取值 `VENC_RC_HW`

| 字段 | 内容 |
|---|---|
| `PicQp` | `0x0300` 的 QP 字段 |
| `Rc` | `0x0350` |
| `RcQp` | `0x0354` |
| `RcTarget` | `0x0358` |
| `Adj[2]` | `0x1000`、`0x1004` |
| `Bias[9]` | `0x1008`～`0x1028` |
| `RoiQpMin`、`RoiQpMax` | `0x1030`～`0x103C` 八个区共用的 QP 下限与上限 |

### 2.5 状态 `VENC_RC_STATE`

由调用方保存、不改，约 8.3 KiB（码率窗口占 8 KiB）。分三组，各字段的含义写在 `venc_rc.h` 的注释里：

- 由配置换算、之后不变的常量：分配码率、平均码率、峰值、一个 GOP 的位数、每帧的位数、水位上限与基准、低延迟的单帧上限、模式、分配按的 GOP 长度、码率窗口的帧数、16×16 块数、I 帧与 P 帧位数比的初值、起始 QP 与四处的上下限。
- 逐帧推进的量：水位与判定用的水位、瞬时码率与上一帧的瞬时码率、上一帧的目标位数与实际位数、两个类型窗口之和、码率窗口之和、定点 QP、上一个 I 帧与上一个 P 帧的 QP、I 帧附加修正、低延迟的加量、首帧标记、上一帧的类型、已结束的帧数、上一帧的帧 QP 与平均 QP。
- 三个窗口：I 帧 2 格、P 帧 5 格、码率 1024 格，各带写位置。

## 3. 原因码

同一个原因码在多个函数里出现时，各函数的字段名不同，按函数区分。配置检查的次序是：先模式，再码率、峰值、帧率与统计窗口，然后起始 QP、四处上下限、QP 差、缓冲时长，最后尺寸。同一个配置有多处不合法时，只报先命中的那一条。

| 码 | 短名 | 出现的函数 | 字段名 |
|---|---|---|---|
| 0 | `OK` | 全部 | — |
| 1 | `INPUT` | `venc_rc_check_config` | `cfg` |
| 1 | `INPUT` | `venc_rc_init` | `state` |
| 1 | `INPUT` | `venc_rc_frame_start`、`venc_rc_reencode`、`venc_rc_frame_end` | `state`、`out`、`frame`、`result`、`reencode`、`state.mode`、`state.stat_len` |
| 1 | `INPUT` | `venc_rc_hw_params`、`venc_rc_hw_params_h265` | `frame`、`hw`、`frame.rc_enable` |
| 2 | `MODE` | `venc_rc_check_config` | `mode` |
| 3 | `MODE_UNSUPPORTED` | `venc_rc_check_config` | `mode` |
| 4 | `BITRATE` | `venc_rc_check_config` | `target_bps` |
| 5 | `PEAK` | `venc_rc_check_config` | `peak_bps` |
| 6 | `FPS` | `venc_rc_check_config` | `fps_num`、`fps_den` |
| 7 | `QP` | `venc_rc_check_config` | `qp_init`、`qp_max_i`、`qp_min_i`、`qp_max_p`、`qp_min_p` |
| 7 | `QP` | `venc_rc_hw_params`、`venc_rc_hw_params_h265` | `frame.qp_max`、`frame.qp_min`、`frame.qp` |
| 8 | `QP_DELTA` | `venc_rc_check_config` | `qp_delta_ip` |
| 9 | `BUFFER` | `venc_rc_check_config` | `buffer_ms` |
| 10 | `SIZE` | `venc_rc_check_config` | `width`、`height` |
| 11 | `TYPE` | `venc_rc_frame_start`、`venc_rc_reencode`、`venc_rc_frame_end` | `frame.type` |
| 12 | `ORDER` | `venc_rc_reencode`、`venc_rc_frame_end` | `frame.index` |
| 13 | `BITS` | `venc_rc_reencode`、`venc_rc_frame_end` | `result.frame_bits` |
| 13 | `BITS` | `venc_rc_hw_params`、`venc_rc_hw_params_h265` | `frame.target_bits` |
| 14 | `GEOMETRY` | `venc_rc_hw_params`、`venc_rc_hw_params_h265` | `blocks_w`、`blocks_h` |

`VENC_RC_REJ_TOTAL` 是原因码的个数（15），不是原因码。`Err.Value` 是该字段的取值；有符号数按补码转成 64 位无符号数给出，例如起始 QP 为 −2 时给出 4294967294。

## 4. 码率模式的编号

编号与 `eAVEncCommonRateControlMode` 相同 [SDK: um/codecapi.h:464-471]。

| 编号 | 本库的宏 | Windows 的枚举 | 本库 |
|---|---|---|---|
| 0 | `VENC_RC_MODE_CBR` | `eAVEncCommonRateControlMode_CBR` | 支持 |
| 1 | `VENC_RC_MODE_PEAK_VBR` | `eAVEncCommonRateControlMode_PeakConstrainedVBR` | 支持 |
| 2 | `VENC_RC_MODE_UNCONSTRAINED_VBR` | `eAVEncCommonRateControlMode_UnconstrainedVBR` | 支持 |
| 3 | `VENC_RC_MODE_CQP` | `eAVEncCommonRateControlMode_Quality` | 支持 |
| 4 | `VENC_RC_MODE_LOW_DELAY_VBR` | `eAVEncCommonRateControlMode_LowDelayVBR` | 支持 |
| 5 | `VENC_RC_MODE_GLOBAL_VBR` | `eAVEncCommonRateControlMode_GlobalVBR` | 拒绝，`MODE_UNSUPPORTED` |
| 6 | `VENC_RC_MODE_GLOBAL_LOW_DELAY_VBR` | `eAVEncCommonRateControlMode_GlobalLowDelayVBR` | 拒绝，`MODE_UNSUPPORTED` |

## 5. 码率段寄存器

一帧的决定换成下列取值。字段名取 `vepu580_regs.h` 的宏，位宽与字段位置取自 MPP 的寄存器结构 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:455-476][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/common/vepu580_common.h:517-540]。

| 偏移 | 字段 | 码率控制开时的取值 | 固定 QP 时的取值 | 依据 |
|---|---|---|---|---|
| `0x0300` | `VENC_580_SYN_QP`（13:8） | 本帧的帧 QP | 同左 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1327] |
| `0x0350` | `VENC_580_RATE_CTL_EN`（0）、`VENC_580_RC_AQ_EN`（1）、`VENC_580_RC_AQ_MODE`（2）、`VENC_580_RATE_BLOCK_NUM`（12 起 20 位） | 1、1、0、本帧每行的块数 | 整个寄存器 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1328-1331] |
| `0x0354` | `VENC_580_RATE_QP_SPAN`（16 起 4 位）、`VENC_580_RC_QP_MAX`（20 起 6 位）、`VENC_580_RC_QP_MIN`（26 起 6 位） | 2、本帧的宏块 QP 上限、下限 | 0、本帧的 QP、本帧的 QP | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1332-1335]、[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:401-402] |
| `0x0358` | `VENC_580_RC_TARGET_CTU_BITS`（0 起 20 位） | 每块的目标位数乘 16，达到 `0x100000` 时改写成 `0x50000` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1281]、[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1320-1321]、[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1336] |
| `0x1000` | `VENC_580_RC_ADJ_QP0`～`VENC_580_RC_ADJ_QP4`（各 5 位，按补码） | −2、−1、0、1、2 | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1338-1346] |
| `0x1004` | `VENC_580_RC_ADJ_QP5`～`VENC_580_RC_ADJ_QP8` | 0、0、0、1 | 0 | 同上 |
| `0x1008`～`0x1028` | 九个偏差阈值，整寄存器宽 | 前四个依次是负阈值的 4 倍、负阈值、正阈值、正阈值的 4 倍，后五个是 `0x7FFFFFFF` | 0 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1322-1325]、[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1348-1356] |
| `0x1030`～`0x103C` | `VENC_580_RC_ROI_MIN0`～`VENC_580_RC_ROI_MAX7`（各 6 位）、`VENC_580_RC_ROI_QPMAP_MODE`（30 起 2 位） | 八个区的下限与上限都是本帧的宏块 QP 下限与上限，模式 1 | 八个区的下限与上限都是本帧的 QP，模式 1 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1291-1310] |

- 每块目标位数乘 16（`Mul16`）是 `(TargetBits × 16) / (BlocksW × BlocksH)`，两个操作数都非负，除法即向下取整；`BlocksW` 是一行的块数，上限 1024，`BlocksH` 是一列的块数，上限 1024。
- 一行的目标位数是 `(Mul16 × BlocksW) >> 4`；偏差阈值是它的 5/16，负数一侧取反。
- 负的偏差阈值按补码写：转成 32 位无符号数即对 2^32 取模。
- 固定 QP 的取值与不开码率控制的写法逐位相同，这一支的依据是 MPP 的固定 QP 分支 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1312-1318]。
- 九个 QP 调整量、QP 每行变化范围的缺省 2、乘 16 的截断上下限（`0x100000` 改写 `0x50000`）与偏差阈值的开路值 `0x7FFFFFFF` 是 `vepu580_regs.h` 末尾的取值宏（`VENC_580_RC_ADJ_QP0` 起），两个取值函数引用同一组宏；其中 `VENC_580_RC_ADJ_QP8_H264` 是 1、`VENC_580_RC_ADJ_QP8_H265` 是 0。

### HEVC

HEVC 的取值由 `venc_rc_hw_params_h265` 写出：块是 64×64 的 CTU，`BlocksW` 与 `BlocksH` 是一行与一列的 CTU 数；出参复用 `VENC_RC_HW`，逐字段的取值在上表的基础上改四处 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1917-2005]：

| 偏移 | 与上表的不同 | 依据 |
|---|---|---|
| `0x0350` | `VENC_580_RC_AQ_MODE` 写 1（H.264 写 0）；`VENC_580_RATE_BLOCK_NUM` 写一行的 CTU 数（`rc_ctu_num`） | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1951-1954] |
| `0x1004` | `VENC_580_RC_ADJ_QP8` 写 0，整个寄存器为 0（H.264 的最后一个字段写 1） | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1976-1979] |
| `0x1008`、`0x1014` | 负、正阈值的倍数是 2（H.264 是 4） | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1961-1964] |
| `0x1030`～`0x103C` | 八个区的下限与上限取帧的上下限；MPP 在配置的 QP 图上下限大于 0 时取它们，本库没有 ROI 配置。模式（`0x103C` 的 `QPMAP_MODE`）不在这份出参里，由写表层按配置写 | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1986-2002] |

其余与 H.264 相同：`0x0354` 的三个字段、`0x0358` 的每块目标位数与截断、`0x1000` 的前五个调整量、后五个偏差阈值；固定 QP 时两个函数的出参逐位相同。两处不在这份出参里、由调用方做的事：HEVC 的帧 QP 另写片头的 QP 寄存器（帧层用同一个帧 QP 写）；调 `venc_rc_frame_end` 时 `QpBlocks` 填编码尺寸里的 8×8 块数 `(CodedW / 8) × (CodedH / 8)`（1920×1080 是 32400）。

## 6. QP 和的来源

`0x400C` 是各块 QP 之和 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:2469]。内核把状态寄存器读回后放在结果出参 `rkgpu_video_enc_result.QpSum` 里，调用方原样传给 `venc_h264_rc_result` 的 `QpSum`。

H.264 的块数是 16×16 宏块数，由参数集的宽高给出。HEVC 的块数是编码尺寸（宽、高各按 8 对齐）里的 8×8 块数 `(CodedW / 8) × (CodedH / 8)`（1920×1080 是 32400），由调用方算好填进 `QpBlocks`；MPP 的 `mb8_num` 是 CTU 数的 64 倍（1920×1080 是 32640）[参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3051-3052][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3103]，宽或高不是 64 的倍数时偏多，本库不照它。帧结束以它为除数得平均 QP，平均 QP 只供调用方诊断，不参与 QP 的判定。

## 7. 注册表开关

无：本库不读开关、不写日志，拒绝原因由调用方按出参写。

## 8. 日志行

无：本库不读开关、不写日志，拒绝原因由调用方按出参写。
