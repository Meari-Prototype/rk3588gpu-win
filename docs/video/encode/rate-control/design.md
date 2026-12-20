# 码率控制的设计

本文件写码率控制的帧级模型、一帧的两步流程、整数与定点的规则、码率段的取值，以及与厂商库 MPP 的差异。接口、结构字段与寄存器逐项见 [reference.md](reference.md)。

## 概述

一帧两步（可选一次单帧超标重编）。编码之前 `venc_rc_frame_start` 按状态与本帧类型给出帧 QP、宏块 QP 的上下限与本帧的目标位数，只读状态；支持超标重编的调用方在第一遍完成后可调 `venc_rc_reencode`（同样只读状态），当首遍实际位数严重超标时就地提升 `VENC_RC_FRAME` 的帧 QP 重编本帧；最终一遍完成之后 `venc_rc_frame_end` 用本帧的实际位数与硬件读回的 QP 之和推进状态。作业失败要重编同一帧时不调帧结束，再调一次帧开始即得到相同的决定，不需要撤销已做的改动。

状态由调用方保存（`VENC_RC_STATE`，约 8.3 KiB）。库不分配内存、不写日志、没有全局可写状态；入参超出范围时返回原因码，出参给出字段名与取值，由调用方写拒绝原因。

帧级模型照厂商库 MPP 的 `rc_model_v2.c` 自写，只取常量、公式与判定次序 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1463-1927]；宏块级码率段的取值照 MPP 的 H.264 寄存器设置 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1267-1374] 与 HEVC 寄存器设置 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1917-2005]。

帧级与宏块级的分工：

- 帧级定本帧的帧 QP、宏块 QP 的上下限与目标位数。
- 宏块级由硬件按 `0x0358` 的 `ctu_ebit`（每块的目标位数）与 `0x1008`～`0x1028` 的偏差阈值逐行调整 QP，范围由 `0x0354` 的上下限约束。
- 库不做逐块的 QP 分配，也不开 ROI：八个区的 QP 上下限与帧的上下限相同。

## 模式

五种模式可用，编号与 Windows 的 `eAVEncCommonRateControlMode` 逐个相同 [SDK: um/codecapi.h:462-471]。

| 编号 | 名称 | 本库的宏 | MPP 的对应 | 分配用的码率 | 平均码率 |
|---|---|---|---|---|---|
| 0 | CBR | `VENC_RC_MODE_CBR` | `RC_CBR` | `TargetBps` | `TargetBps` |
| 1 | 峰值受限 VBR | `VENC_RC_MODE_PEAK_VBR` | `RC_VBR` | `PeakBps` | `TargetBps` |
| 2 | 不受限 VBR | `VENC_RC_MODE_UNCONSTRAINED_VBR` | `RC_VBR` | `TargetBps × 17 / 16` | `TargetBps` |
| 3 | 固定 QP（Quality） | `VENC_RC_MODE_CQP` | `RC_FIXQP` | 无 | 无 |
| 4 | 低延迟 VBR | `VENC_RC_MODE_LOW_DELAY_VBR` | `RC_VBR` | `PeakBps` | `TargetBps` |
| 5 | GlobalVBR | `VENC_RC_MODE_GLOBAL_VBR` | 无 | 不支持 | 不支持 |
| 6 | GlobalLowDelayVBR | `VENC_RC_MODE_GLOBAL_LOW_DELAY_VBR` | 无 | 不支持 | 不支持 |

- 分配用的码率定目标位数与窗口的基准；平均码率用于修正量里与瞬时码率的比较。CBR 两者相同，此时水位也参与修正。
- 不受限 VBR 的峰值取平均码率的 17/16：MPP 的编码工具在 VBR 未指定峰值时同样取 17/16 [参考: ext-src/rockchip-mpp/utils/mpi_enc_utils.c:2310-2314]。
- 模式 5、6 要两遍编码，一次作业只编一遍，因此配置检查按 `MODE_UNSUPPORTED` 拒绝；MPP 也没有这两种模式 [SDK: um/codecapi.h:462-471]。

## 缺省码率

`venc_rc_default_bps` 按分辨率与帧率推一个缺省的目标码率，供调用方在拿不到码率时填：**每像素每帧 1/8 位**，即

```
码率 = 宽 × 高 × 帧率分子 / (8 × 帧率分母)
```

- 系数照厂商库 MPP 的编码工具在未给码率时的取法（`bps_target = width * height / 8 * fps`）[参考: ext-src/rockchip-mpp/utils/mpi_enc_utils.c:2227-2228]。1080p 30 帧得 7,776,000 bit/s，1280×720 30 帧得 3,456,000 bit/s，与 MPP 同一个量级。
- 与 MPP 只差分数帧率的换算：MPP 先把帧率截成整数再乘（30000/1001 按 29 帧/秒算，1080p 得 7,214,400），本函数先乘后除、只截断一次，同一个输入得 7,768,231，与"整数与定点"一节的规则一致。
- 取值截到 `VENC_RC_BPS_MIN`～`VENC_RC_BPS_MAX`（1000～800 Mbit/s）：16×16、1 帧/秒只推出 32 bit/s，抬到下限 1000；8192×8192、120 帧/秒推出 1,006,632,960，压到上限 800 Mbit/s。所以极小、极大两种尺寸与帧率都不会推出一个被 `venc_rc_check_config` 按 `BITRATE` 拒收的配置。
- 宽、高、帧率有一项为 0，或宽高超过 `VENC_RC_DIM_MAX`（8192）、帧率分母超过 `VENC_RC_FPS_DEN_MAX`（65535）时推不出，返回 0：这些配置本来就过不了配置检查（`SIZE`、`FPS`），调用方据此按 0 处理。
- 函数写在 `venc_rc.h` 里作 `static inline`，不进 `venc_rc.c`：调用方是 Media Foundation 前端（`src/gallium/frontends/mediafoundation/mftransform.cpp`），而 HMFT 的动态库不链接编码库（`mesa/build/c-hmft-x64/build.ninja` 里 `msh264enchmft.dll` 的链接行没有 `librkvenc.a`），取外部符号会链接失败。公式只有这一份，单测是 `venc_rc_test.c` 的 `test_default_bps`，参考模型是 `venc_rc_ref.py` 的 `default_bps`。
- 唯一的调用方是 HMFT：输出类型没有 `MF_MT_AVG_BITRATE` 时用它填 CBR 的目标码率，不留 0（见 [HMFT 的设计](../hmft/design.md) 的"输出类型没有码率时按分辨率与帧率推缺省值"）。

## 状态与窗口

三个环形窗口，每格存放一帧的实际位数，`Pos` 是下一次要覆盖的（最旧的）一格，`Sum` 是各格之和。

| 窗口 | 格数 | 内容 |
|---|---|---|
| I 帧位数 | 2 | 最近两个 I 帧的实际位数 |
| P 帧位数 | 5 | 最近五个 P 帧的实际位数 |
| 码率 | `FpsNum × 3 / FpsDen`，不超过 1024 | 最近 3 秒的实际位数 |

- 水位上限是 3 秒的位数（`3 × AllocBps`），基准是它的 1/8；帧结束时把实际位数累加、再减去一帧的位数，超过上限时取上限减一帧的位数，最后截到不小于 0。
- 判定用的水位把累计水位截到 `[0, 水位上限 − 每帧位数]`，修正量的水位项用它。
- 定点 QP（`CurScaleQp`）以 1/64 QP 计：整数的帧 QP 乘以 64 参与加减，截断之后取整数部分。
- 窗口的初值按稳态预填：一个 GOP 的位数按 I 帧与 P 帧的位数比分掉，码率窗口再把每个 GOP 的首格换成 I 帧的位数。这样从第一帧起就按目标码率分配，不必等窗口填满 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:162-347]。
- 窗口在帧结束时一次换成实际位数，位置前移一格，和随之加减。MPP 在帧开始按目标位数预置一格、帧结束再按实际位数更新同一格，两次写入合起来等于一次替换，两种做法因此等价 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_base.c:69-128]。

## 一帧的流程

### 目标位数

`venc_rc_alloc_bits` 照 MPP 的 `bits_model_alloc` 写 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:531-638]。

1. 先由两个类型窗口之和求 I 帧与 P 帧的位数比 `IScale = 80 × ISum / (2 × PSum)`，单位是 1/16；P 帧窗口之和为 0 时分母按 1。
2. I 帧：`IScale` 截到 16～16000，`Total = GopBits × IScale`。
3. P 帧：`IScale` 截到 16～480（即 MPP 的 I 帧比例上限 30 × 16）[参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_api_v2.c:170-195]，`Total = GopBits × 16`。
4. 本帧的目标位数是 `Total / (IScale + 16 × (GopLen − 1))`：一个 I 帧占 `IScale` 份，其余每帧占 16 份。
5. 低延迟模式下超过单帧上限的目标位数取上限的 15/16。这是 MPP 按帧大小优先时对超大帧的处理 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:621-625]。

### I 帧的附加修正

`venc_rc_next_i_ratio` 照 MPP 的 `calc_next_i_ratio` 写 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:640-673]。

- 上一帧是 I 帧时重算，否则沿用状态里的值。
- 预算按 I 帧占 480/16 份计算：`GopBits × 480 / (480 + 16 × (GopLen − 1))`，小于 1 时取 1。
- 上一帧的实际位数超出预算，或原有的修正不为 0 时，差额乘 256 再除以预算，截到 ±256（即 ±4 QP），叠加到原有的修正上。
- 叠加的结果按上一个 I 帧的 QP 查上限表，下标截到 0～50；查到的上限是 0～640（0～10 QP）[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:35-40]。
- 叠加后为负时归 0：I 帧的 QP 只增不减。
- 改码率时修正保留。MPP 改码率时下一帧调模型的 `init`（`rc_model_v2_init` → `bits_model_init`），只重写窗口、水位与首帧标记，上下文不整块清零，`next_i_ratio` 带到重建之后 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1180-1283][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1436-1450]。本库的改码率入口 `venc_rc_reinit` 照此保留 `NextIRatio`，其余各项与 `venc_rc_init` 的结果相同；序列开始时调 `venc_rc_init`，修正从 0 起。

### QP 的修正量

修正量以 1/64 QP 计，正数使 QP 变大、码率变小。CBR 与其余码率模式各用一个函数。

CBR（`venc_rc_ratio_cbr`，照 MPP 的 `calc_cbr_ratio`）[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:706-775]，四项相加：

- 上一帧的位数偏差：差额乘 52（实际位数少于目标）或 64（多于目标）再除以上一帧的目标位数，截到 −128～256。
- 瞬时码率的变化：两个瞬时码率各按目标的 1/32 取下标查对数表，两项之差在码率上升、且上一次瞬时码率距目标不到目标的 1/16（上一次已高于目标时也满足）时放大 6 倍，在码率下降、且上一次高出目标不到目标的 1/16 时放大 4 倍，其余情形取 0；截到 −128～256 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:42-51]。
- 瞬时码率与目标的偏差：`(InsBps − 目标) × 3 / (目标 / 16)`，截到 −32～32。
- 水位与基准的偏差：`4 × (判定用的水位 − 基准) × 3 / 基准`，截到 −16～32。

其余码率模式（`venc_rc_ratio_vbr`，照 MPP 的 `calc_vbr_ratio`）[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:908-966]，三项相加：

- 上一帧的位数偏差：差额乘 32 或 64 再除以上一帧的目标位数，截到 −128～256。
- 瞬时码率的变化：下标按峰值的 1/32 取。码率高于平均且仍在上升时放大 6 倍，码率不升而平均高于上一次时放大 3 倍，其余情形取 0；截到 −128～256。
- 瞬时码率与平均码率的偏差：`3 × (InsBps − 平均) / (峰值 / 16)`，截到 −16～32。
- 两个类型窗口给出的位数比大于 640 时，前两项再各截到 −16～32，避免一次改动过大。

上一帧的目标位数为 0 时按 1 作除数：MPP 在这一处直接相除，会除 0。

### 帧 QP

三支，写法照 MPP 的 `rc_model_v2_start` 与 `rc_model_v2_hal_start` [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1463-1552][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1639-1790]。

- 首个 I 帧：起点 QP 取配置，自动时按目标位数与 16×16 块数查三张表（块数的分档、每档的每块位数系数、qscale 到 QP 的换算）[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1554-1593][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1685-1688]。本帧之后的定点 QP 是起点加 I 帧与 P 帧的 QP 差，截到 I 帧的上下限。首个 I 帧不加修正，也不减 QP 差。
- 其后 I 帧：定点 QP 加修正、截到 I 帧的上下限之后取整数部分，与上一个 I 帧的 QP 加权。本次不小于 35 而上一个 I 帧不大于 33 时偏重本次（`(上一个 × 307 + 本次 × 717) >> 10`，约 0.3 : 0.7），其余取两者的平均。加权的结果减 I 帧与 P 帧的 QP 差，再截到 I 帧的上下限。
- P 帧：定点 QP 加修正、截到 P 帧的上下限，帧 QP 取它的整数部分，再截到 P 帧的上下限。
- 第一支之外的帧 QP 先截到该类型帧的下限与 51 之间，加上低延迟的加量之后再截一次到上下限。

两处按 0 处理：MPP 求 P 帧与 I 帧的宏块 QP 下限要看硬件的运动与纹理统计，这两项不在内核交回的八个状态寄存器里。统计为 0 时宏块 QP 的下限就是该类型帧的配置下限。I 帧另减的 QP 差要看 madi 统计，按 0 查表得 7，与配置的上限 7 相同，因此直接减配置值 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:57-59]。

### 低延迟的单帧上限

单遍调用路径下低延迟模式不重编：帧结束按实际位数与单帧上限（峰值在缓冲时长里能发出的位数）记下一档加量——超过上限的两倍取 3、超过 1.5 倍取 2、超过上限取 1，其余取 0；下一帧的帧开始把这一档加量加到起点 QP 上，截到本类型帧的上下限。档位与 MPP 重编时相同 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1861-1866]。

### 单帧超标重编

首个 I 帧自动估算的起始 QP（`venc_rc_first_qp`）按自然场景经验表校准；同时 VEPU580 硬件行级码率控制寄存器 `0x0354` 的 `rc_qp_range`（缺省取值 2）将硬件单帧内的码率控制 QP 偏移约束在 `[-rc_qp_range, +rc_qp_range]` 范围内 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu541_reg.h:943-946]。当输入画面空间熵极高（如全幅随机纹理）时，第一遍按低起始帧 QP 编码，硬件行级码率控制与自适应量化最多只能将块 QP 抬升约 10～11 级，首帧输出可达目标位数的 8～10 倍并突破数秒的总码率预算，继而把后续 P 帧推向极端高 QP。

`venc_rc_reencode` 参照 MPP 的超标检查与重编修正逻辑提供纯整数判定与 QP 重算 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:777-849][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:968-1015][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1343-1433][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1694-1780]：

1. **触发条件。** 固定 QP 模式不触发。低延迟模式下实际位数达到或超过单帧上限 `FrameCap` 即触发；其余模式下，实际位数须超过本帧超标阈值（I 帧为目标位数的 3/2，P 帧为 3 倍），且将该帧计入码率窗口后的瞬时码率增量超过平均码率（VBR 取峰值）的 1/20，同时瞬时码率偏离目标超过 ±10%（CBR）或超过峰值的 7/8（VBR）。
2. **重编修正量。** CBR 调用 `venc_rc_reenc_ratio_cbr`：将第一遍实际位数代入预置水位与码率窗口，按单帧偏差（权重 32，截到 −128～256）、瞬时码率对数差（−192～256）、平均码率偏差（−32～32）与虚拟水位偏差（−32～32）四项求和，不依赖内核未交回的 `madi` 浮点分支。VBR 调用 `venc_rc_reenc_ratio_vbr`：达到 `FrameCap` 时按 `160 × (4 × (RealBits − FrameCap) / TargetBits)` 截到 128～640，其余按单帧偏差、相对峰值的对数差与平均码率偏差三项求和。
3. **重算帧 QP。** 首帧 I 帧在 `Frame->CurScaleQp` 上累加重编修正量后右移 6 位再减 `QpDeltaIp`；后续 I 帧保留原有的 `CurScaleQp`，按修正后的定点 QP 与 `PreIQp` 重新加权（不再重复减 `QpDeltaIp`）；P 帧在 `State->CurScaleQp` 上累加修正量后右移 6 位。若加权结果仍不高于第一遍 `Frame->Qp`，退回按超标倍数加 1～3 级；若本帧已在 `QpMax` 无法继续升高，则置 `*OutReencode = 0`，避免重复提交同 QP 作业。

### 固定 QP

固定 QP 模式不开码率控制。帧 QP 取配置值（自动时 26），I 帧再减 I 帧与 P 帧的 QP 差；宏块 QP 的上下限与帧 QP 相同；目标位数为 0。状态里只保留模式、QP、块数、四处上下限与 I 帧与 P 帧的 QP 差，模型量全为 0。

### 帧结束

`venc_rc_frame_end` 照 MPP 的 `rc_model_v2_hal_end` 与 `rc_model_v2_end` 合成一步 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1792-1806][参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1880-1927]。

1. 平均 QP 取 QP 和除以块数（向下取整，没有块时为 0），上一次的帧 QP 取决定里的值。平均 QP 只供调用方诊断，不参与判定。
2. 提交帧开始给出的中间量：定点 QP（同时按帧类型记下它的整数部分）、I 帧附加修正、上一帧的类型与瞬时码率、首帧标记。
3. 把实际位数换进码率窗口，和随之更新，再除以 3 得瞬时码率。
4. 更新水位与判定用的水位 [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:387-396]。
5. 把实际位数换进 I 帧或 P 帧的窗口，按帧类型分别更新。
6. 记下本帧的目标位数与实际位数，按实际位数与单帧上限定下一帧的低延迟加量。
7. 帧数加一。固定 QP 只做第一步与这一步。

序号与本帧决定里的帧序号比较，不符时按 `ORDER` 拒绝。这样可以拦下交错调用两个状态与漏调帧开始两种情形。

## 整数与定点

- 位数与码率用 64 位有符号整数，帧级的 QP 与修正量用 32 位（定点 QP 最大 51 × 64），乘积与商一律先提升到 64 位。
- 三个上界保证乘除不溢出：
  - 一个 GOP 的位数不超过 `GopLen` 的上限 500 与分配码率的上限 850 Mbit/s 的乘积，即 4.25 × 10^11：帧率不小于 1 帧/秒时 `FpsDen / FpsNum` 不超过 1。
  - 一帧的实际位数不超过 2^36（8 GiB），超过时按 `BITS` 拒绝。
  - 三个窗口之和不超过 2^46：码率窗口最多 1024 格，每格不超过 2^36。
- 有符号除法向零截断，右移只作用在非负数上：定点 QP 已截到 0～51 的范围，位数与码率都非负。
- MPP 用 32 位整数的四处在这个范围内会溢出，本库都改用 64 位：`80 × i_sumbits`、`ins_bps << 5`、`bit_target << 4`、`p_bit`。
- 结果与处理器无关：x64 与 arm64 上逐位相同。代价：状态里的码率窗口每格占 8 字节，整份状态约 8.3 KiB。

## 码率段

一帧的决定换成 `0x0300` 的 QP、`0x0350`～`0x0358` 三个寄存器与调优段的 `0x1000`～`0x103C`。逐项取值与依据见 [reference.md](reference.md) 的码率段寄存器一节。

- 固定 QP 时与不开码率控制的写法逐位相同：`0x0350` 与 `0x0358` 写 0，`0x0354` 的上下限都是本帧的 QP，`0x1000`～`0x1028` 为 0，八个区的上下限都是本帧的 QP。换成本函数不改变输出。
- 码率控制开时，每块的目标位数乘 16 得 `(TargetBits × 16) / (BlocksW × BlocksH)`，达到 `0x100000` 时改写成 `0x50000`；一行的目标位数与偏差阈值由它计算 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1281][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1320-1325][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1336]。
- 九个 QP 调整量按五位补码写在两个寄存器里 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1338-1346]。
- 四个偏差阈值由一行的目标位数给出：一行的目标位数是 `(Mul16 × BlocksW) >> 4`（`Mul16` 是第 2 条里乘 16 的每块目标位数）；正阈值是它的 5/16、负阈值取反，第 0、3 项再各乘 4；后五个取满量程 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1348-1356]。
- 八个区的 QP 上下限取两个共用值：码率控制开时是帧的宏块 QP 上下限；固定 QP 时是本帧的 QP，开 ROI 时取调用方给的两个上下限（`VENC_ROI.AreaQpMin`、`AreaQpMax`，块的调整量才不会被夹回帧 QP）。ROI 的开关与各区的位置不归本库。

参数名与位宽见 `vepu580_regs.h` 的宏；九个 QP 调整量、QP 每行变化范围的缺省 2、乘 16 的截断上下限与偏差阈值的开路值也取自该头的取值宏（`VENC_580_RC_ADJ_QP0` 起，其中 `qp_adj8` 两种格式各一个取值）。

### HEVC 与 H.264 的六处不同

HEVC 的块是 64×64 的编码树块（CTU），H.264 是 16×16 的宏块，码率段有六处取值不同 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1917-2005][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1267-1374]。

| 项 | H.264 | HEVC |
|---|---|---|
| 块的划分 | 16×16 宏块 | 64×64 CTU：每块目标位数按 `ceil(宽/64) × ceil(高/64)` 分，`rc_ctu_num` 写 `ceil(宽/64)` |
| `aq_mode` | 0 | 1 |
| 偏差阈值第 0、3 项 | 负阈值的 4 倍与正阈值的 4 倍 | 负阈值的 2 倍与正阈值的 2 倍 |
| `qp_adj8` | 1 | 0 |
| 八个 ROI 区的 QP 上下限 | 开 ROI 且固定 QP 时取调用方给的两个上下限，否则都是帧的上下限；`qpmap_mode` 固定 1 | 配置的 `qpmin_map`、`qpmax_map` 大于 0 时取它们，否则取帧的上下限（开 ROI 且固定 QP 时取调用方给的两个上下限）；`qpmap_mode` 取配置 |
| 帧 QP 与平均 QP | 只写 `0x0300`；平均 QP 的除数是 16×16 宏块数 | 另写片头 QP 的寄存器；平均 QP 的除数是编码尺寸（宽、高各按 8 对齐）里的 8×8 块数，硬件的 QP 和只累加这些块（开发板实测 1920×1080 固定 QP 10 时 QP 和 324000）；MPP 除以 CTU 数的 64 倍 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3052][参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:3103]，宽或高不是 64 的倍数时偏多，本库不照它。HEVC 调 `venc_rc_frame_end` 时 `QpBlocks` 填编码尺寸里的 8×8 块数 |

两种格式相同的有：`rc_qp_range` 的缺省两种片都是 2 [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h265e/hal_h265e_vepu580.c:1586-1587]，`rc_en` 与 `aq_en` 都写 1，`0x100000` 截成 `0x50000` 的规则相同，后五个偏差阈值都是 `0x7FFFFFFF`。`venc_rc_frame_start`、`venc_rc_frame_end` 与编码格式无关，HEVC 直接使用。

HEVC 的码率段由并列的 `venc_rc_hw_params_h265` 取值，出参复用 `VENC_RC_HW`，不在 `venc_rc_hw_params` 里按格式分支：六处不同按上表的 HEVC 一列取值，其余与 H.264 相同；固定 QP 时两个函数的出参逐位相同。入参的块数是一行与一列的 CTU 数（`ceil(宽/64)` 与 `ceil(高/64)`，1920×1080 是 30×17）；八个区的 QP 上下限两种格式都取本函数的出参（固定 QP 时是帧的上下限；开 ROI 时由每帧写表换成调用方给的两个上下限，本函数不看 ROI）。调用方调 `venc_rc_frame_end` 时 `QpBlocks` 填编码尺寸里的 8×8 块数（`(CodedW / 8) × (CodedH / 8)`，1920×1080 是 32400）。HEVC 的接入由 HEVC 编码寄存器模块的每帧写表与入口完成。

## 不支持的 MPP 行为

MPP 的模型比本库能做的多出下列行为。一次作业只编一帧、只有一个参考帧、内核只交回八个状态寄存器，是这些行为不能照做的原因。

| MPP 的行为 | 本库 | 理由 | 依据 |
|---|---|---|---|
| 重编码（`check_re_enc`、`rc_model_v2_check_reenc`、`reenc_calc_*`） | 提供纯函数 `venc_rc_reencode`（可选调用） | 只读状态并就地重算 `VENC_RC_FRAME` 的帧 QP 与定点 QP，省去依赖 `madi` 的浮点 `log` 分支；是否重提硬件作业由调用方决定（D3D12 执行层按 MPP 缺省最多重编一次，编码探针单遍执行） | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:777-862]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:968-1015]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1370-1433]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1808-1878] |
| 超大帧的丢帧与重编（`super_cfg`、`check_super_frame`） | 只取"目标位数不超过阈值"给低延迟 VBR | 丢帧要输出空帧；D3D 与 Media Foundation 的编码每个输入帧都要有输出 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1343-1368] |
| 丢帧与强制跳过（`drop_mode`） | 不支持 | 同上；强制跳过要硬件的另一组设置 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1395-1401]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1844-1858] |
| AVBR（`calc_avbr_ratio`、`moving_ratio_calc` 等，含它们用的 `gop_bits` 窗口） | 不支持 | 没有对应的 `eAVEncCommonRateControlMode`；要的运动统计不在内核交回的八个状态寄存器里 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1017-1178]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:349-379] |
| 运动与复杂度的 QP 下限、按 madi 截 I 帧 QP 差 | 统计按 0 处理 | 同上；按 0 时 QP 下限即配置的下限 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1595-1637]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1722-1735] |
| 虚拟 I 帧（`vgop`、`INTER_VI_FRAME`） | 不支持 | 只有一个参考帧 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:322-341]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:551-586] |
| 帧内刷新（`refresh_len`） | 不支持 | H.264 写表没有帧内刷新 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:314-320]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:601-606]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:613-615] |
| 分层 QP（`hier_qp_cfg`） | 不支持 | 没有时间分层 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:864-906]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1765-1773] |
| 去呼吸（`debreath_cfg`） | 不支持 | MPP 缺省关闭；要 I 帧 4×4 块比例的统计 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:675-704]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1743-1745] |
| 帧率自适应（`fps_out_flex`） | 不支持 | 按墙上时钟重算帧率，结果不确定；帧率由调用方给出 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1286-1333]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1505-1507] |
| SMT、SE 两种模式 | 不支持 | 没有对应的码率模式 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1246-1251] |
| 只用于统计的量（`stat_rate`、`bit_target_fix`、`pre_target_bits_fix_count`、`gop_qp_sum`） | 不做 | 不参与 QP 与目标位数的判定 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:403]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:463]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:629-632]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:727-732]、[参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1909-1910] |
| 两遍编码（`GlobalVBR`、`GlobalLowDelayVBR`） | 拒绝 | MPP 也没有；一次作业只编一遍 | 见"模式"一节 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 照 MPP 的模型自写代码，只取常量与次序 | 与编码第一段对调优表的口径一致；MIT 发布，不带 Apache-2.0 的代码 | 整份移植 `rc_model_v2.c` 成单独的 Apache-2.0 文件 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1-15]（许可头） |
| 帧开始只读状态，中间量经出参交给帧结束 | 作业失败重编时再调一次帧开始得到同样的决定；不用"撤销" | 像 MPP 那样在帧开始预置窗口 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:398-452] |
| 帧率按分数精确换算 | 29.97 帧/秒时每帧位数与 MPP 的整数帧率差约 3% | MPP 的 `fps_out_num / fps_out_denom` 整数帧率 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1258-1265] |
| 低延迟不重编，超过单帧上限时下一帧加 QP | 一次作业一帧，重编使延迟加倍；加量照 MPP 的三档 | 照 MPP 重编本帧 | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1861-1866] |
| 没有运动、复杂度与 madi 统计时按 0 处理 | 这些统计在内核交回的八个状态寄存器之外；按 0 时 QP 下限就是配置的下限、I 帧 QP 差不截 | 读更多的状态寄存器（要改内核的结果读回） | [参考: ext-src/rockchip-mpp/mpp/codec/rc/rc_model_v2.c:1595-1637] |
| ROI 八个区的 QP 上下限也按码率出参写 | MPP 码率控制开时把它们写成帧的上下限；只写 `0x1000`～`0x1028` 会把宏块 QP 夹在帧 QP 上。ROI 不开时这组上下限是否仍生效，本机没有资料 [推断] | 只写 `0x1000`～`0x1028` | [参考: ext-src/rockchip-mpp/mpp/hal/rkenc/h264e/hal_h264e_vepu580.c:1291-1310] |
