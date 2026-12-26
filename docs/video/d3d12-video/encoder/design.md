# 视频编码的设计

本文件写编码器与编码器堆的对象、编码器堆里的驱动自有内存、重建帧每片的布局、一帧从录制到取回结果的次序、输入直读与副本面、不透明元数据与解析、H.264 POC 类型 2 的改写路径、码率控制与设计选择。日志行与拒绝原因见 [reference.md](reference.md)，外部规则见 [platform.md](platform.md)。

## 概述

编码的一帧在应用看来是一次 `EncodeFrame` 的录制与一次命令队列的提交。驱动把它分成两半：

- 录制时核对 D3D12 的参数、换算成编码库的入参，写进命令分配器内存里的一条记录。指针型的 DDI 入参（参考列表、描述符数组、参考帧表）在此时拷值，执行时不再读应用的结构。
- 执行时由视频队列的工作线程在影子上下文上取地址、写表、提交、按用户序号取回结果，并把一帧的不透明元数据写进编码器堆内的暂存槽。

编码标准只收 H.264 与 HEVC，输入只收 NV12。两种标准的差别集中在编码库的入口（`venc_d3d12_h264_*` 与 `venc_d3d12_hevc_*`）与重建帧的三块地址（HEVC 多一块同位运动矢量）；对象、记录、次序与元数据共用一份。

能力查询（单项查询 31～40、42～44 与综合查询 41 `ENCODER_SUPPORT`、45 `ENCODER_SUPPORT1`）、建编码器、建编码器堆与 `EncodeFrame` 录制全部委派到 `d3d12_video_enc_rules.h` 的同一组静态内联纯函数：

- 单项判定直接调用编码库 `venc_d3d12_*_ps`、`venc_d3d12_*_level_idc`、`venc_d3d12_rc_mode`、`venc_rc_check_config` 与布局函数 `d3d12_video_enc_input_layout`，不另写第二套配置位表或码率参数规则。级别限制表是例外，理由见下文"建议级别"。
- 综合查询逐项调用同一组单项判定汇总成 `ValidationFlags`（含配置描述与 GOP 描述的非空与大小、码率标志与码率参数、清单各项的级别），任何单项判不支持时必置对应的 `VALIDATION_FLAG_*_NOT_SUPPORTED` 且 `SupportFlags = 0`（绝不置 `GENERAL_SUPPORT_OK`）。输入 `MaxReferenceFramesInDPB` 不判支持：规范不限制主机管理的 DPB 条目数，每帧的参考数在录制时核对（规则与依据见 [platform.md](platform.md) 的"综合查询的 `MaxReferenceFramesInDPB`"）；它只参与求建议级别。
- `SuggestedProfile` 按请求的配置标志返回相配的档次：H.264 请求自适应 8×8 变换时返回 `HIGH`，其余返回 `MAIN`（`_0080_2` 若调用方传入合法的 `TargetProfile` 则保留）。`SuggestedLevel` 的求法见下文"建议级别"。

### 建议级别

规范要求综合查询的建议级别对应请求的整组配置，并用 `MaxReferenceFramesInDPB` 求建议级别 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1827-1828、1841-1843]。分辨率相关的输出 `pResolutionDependentSupport` 是与分辨率清单等长的数组 [SDK: um/d3d12video.h:7618、7660]。

`d3d12_video_enc_rules.h` 提供两个级别函数，供综合查询调用，按级别核对尺寸的其他入口调用同一组函数：

- `d3d12_video_enc_rule_level_fits(codec, profile, level, need)`：给定级别能否容纳 `need`（宽、高、帧率、码率、除当前帧以外的参考帧数）。`need` 中取 0 的项不参与判定。
  - H.264 按 ITU-T H.264 附录 A 表 A-1 与 A.3.1：宏块数不超过 MaxFS；宽、高的宏块数各不超过 sqrt(8 × MaxFS)；宏块数乘帧率不超过 MaxMBPS；帧率不超过 1 ÷ fR；参考帧数乘宏块数不超过 MaxDpbMbs，参考帧数不超过 16；码率不超过 MaxBR 乘 cpbBrVclFactor（High 档次 1250，其余 1000）。
  - HEVC 按 ITU-T H.265 附录 A 表 A.8、A.9 与 A.4.1、A.4.2（Main tier）：宽高按最小编码块 8 取整后的样本数不超过 MaxLumaPs；宽、高各不超过 sqrt(8 × MaxLumaPs)；样本数乘帧率不超过 MaxLumaSr；帧率不超过 1 ÷ fR；参考帧数加当前帧不超过 maxDpbSize（maxDpbPicBuf = 6，帧越小上限越大，最多 16）；码率不超过 MaxBR 乘 1000。
  - 帧率上限 fR：规范要求两帧的间隔不小于 Max(帧大小 ÷ 速率上限, fR)，帧率因此除了受速率上限约束，本身也不得超过 1 ÷ fR。H.264 的 fR 在 6、6.1、6.2 为 1/300 秒，其余级别的帧为 1/172 秒（场为 1/344 秒，本驱动只编帧）[参考: ext-src/itu-h264/T-REC-H.264-202606-I!!PDF-E.pdf 附录 A.3 开头与 A.3.1 a)，第 296 页]；HEVC 的 Main tier 为 1/300 秒 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 附录 A.4.2 开头与 a)，第 263～264 页]。本驱动的 H.264 最高级别是 5.2，因此 H.264 帧率超过 172 帧/秒时求不出级别；HEVC 超过 300 帧/秒时求不出级别。只在有帧率时核这一项。
  - 码率按 VCL 口径的因子比较。NAL 口径的因子更大（H.264 的 cpbBrNalFactor 是 cpbBrVclFactor 的 1.2 倍，表 A-2；HEVC Main 的 CpbNalFactor 是 1100，表 A.10），上限更宽。码率控制给的是编码目标码率，不区分 VCL 与 NAL；取较严的 VCL 口径时，求出的级别不低于按 NAL 口径求出的级别，最多高一档，建议级别不会让码流不合规。
- `d3d12_video_enc_rule_min_level(codec, profile, need, &level)`：从最低级别向上，找到能容纳 `need` 的第一个级别；查到本驱动支持的最高级别（H.264 5.2、HEVC 6，与第 32 类回答的 `MaxSupportedLevel` 是同一常量）仍容纳不下时返回 0，不写出参。H.264 的 1b 不参与查找。

综合查询（第 41 类各版与第 45 类）的判定次序：

1. 对分辨率清单逐项求最低级别，建议值取各项中最高的一个。帧率取 `RateControl.TargetFrameRate`，为 0 时按 30 帧/秒；码率 CBR 取 `TargetBitRate`，VBR 取 `TargetAvgBitRate` 与 `PeakBitRate` 中较大者，CQP 不限码率；参考帧数取 `MaxReferenceFramesInDPB`（`_0082_0` 名为 `MaxDPBCapacity`，`_0080_2` 没有这一项，取 0）。
2. 某一项只因参考帧数在最高级别也容纳不下时，这一项取最高级别，不判不支持：参考帧数不判支持。
3. 某一项不计参考帧数也在最高级别之内容纳不下时，不置 `GENERAL_SUPPORT_OK`，置 `RATE_CONTROL_CONFIGURATION_NOT_SUPPORTED`（0x40），写一行带尺寸、帧率、码率与参考帧数的原因。本驱动的分辨率范围（第 34 类，64×64～4096×2304）之内，帧大小在最高级别都容纳得下，容纳不下只会来自帧率或码率，两者都属码率控制的输入；`_0082_0` 起没有 `LEVEL_NOT_SUPPORTED` 位，`_0080_2` 的该位指 `TargetLevel` 本身不合法。
4. `pResolutionDependentSupport` 按清单项数逐项写。
5. 只对 `_0080_2`：`TargetLevel` 合法且容纳得下清单每一项（逐项调 `d3d12_video_enc_rule_level_fits`，参考帧数的处理同第 2 条）时，建议值就是 `TargetLevel`；容纳不下时建议求出的级别，并置 `SUGGESTED_TARGET_PROFILE_OR_LEVEL_MISMATCH`（0x400）、不置 `GENERAL_SUPPORT_OK`，这一配置在 `TargetLevel` 下不成立。不按枚举序号与最低级别比大小：最低级别的查找跳过 1b，例如 176×144、15 帧/秒、100 kbit/s 的最低级别是 1.1，而 1b 本身容纳得下，`TargetLevel` 1b 时建议 1b、不置 0x400。`TargetProfile` 合法却与建议档次不同时同样置 0x400（这时配置位 0x10 也已置上）。0x400 的取值见 [SDK: um/d3d12umddi.h:15723]。
6. 原因行的短词：`TargetLevel` 不合法写 `level`（描述读不出写 `level-desc`），清单求不出级别写 `level-for-rate`，清单为空写 `resolution-list`，清单某一项尺寸不合布局写 `resolution`。不同原因用不同短词，每种原因各写第一次，前一种原因不会吞掉后一种。

## 编码器

编码器对象不分配内存，只记建时核过的配置：编码标准、profile、输入格式、编解码配置（H.264 的配置标志、直接预测与去块；HEVC 的配置标志、CU 与 TU 的两个尺寸、两个变换深度）、码率控制的状态（`VENC_RC_STATE` 与当前的 `VENC_RC_CFG`），以及一把锁（工作线程读写码率状态，录制线程只读配置）。

`pfnCreateVideoEncoder` 的核对次序固定，第一处不过即回 `E_INVALIDARG` 并写一行对象、字段与取值：

1. 设备、私有内存与参数非空；`NodeMask` 只收 0 与 1，`Flags` 只收 `NONE`。
2. 编码标准只收 H.264 与 HEVC；profile 描述的结构大小与指针与标准相符。
3. 输入格式只收 NV12；运动估计精度只收 `MAXIMUM` 与 `QUARTER_PIXEL`（VEPU580 的运动矢量按四分之一像素）。
4. 编解码配置的结构大小与指针与标准相符，再按编码库的 `venc_d3d12_h264_ps` 或 `venc_d3d12_hevc_ps` 判 profile 与配置。GOP 与 level 不在建编码器的参数里：调用判定时填一组库收的取值（帧间一个 P、POC 类型 0、两个长度位 0），GOP 在每帧的序列控制里核，level 在堆上核。
5. 该编码标准有能力。能力门槛只有一处：`d3d12_video_rules.h` 的 `d3d12_video_classes_judge`。建编码器、建编码器堆与能力答复都按它判，不各写一份。

profile、level、tier 的三个换算各有编码库的入口：`venc_d3d12_h264_ps`、`venc_d3d12_hevc_ps` 判配置，`venc_d3d12_h264_level_idc`、`venc_d3d12_hevc_level_idc` 给出 IDC。驱动的枚举取值与编码库的常量在编译期断言相等，录制、建堆与能力答复因此用同一组判定。

### HEVC 的配置标志

HEVC 配置标志的掩码按 DDI 版本分（`d3d12_video_enc_rules.h`）：`_0082_0` 收跨片环路滤波关闭（0x1）、SAO（0x4）与 `USE_ASYMETRIC_MOTION_PARTITION`（0x10），合计 0x15；`_0080_2` 只收 0x1。掩码之外的位（受限帧内片、长期参考、变换跳过、受限帧内预测与未定义的位）按 `ConfigurationFlags` 拒绝，原因行写出取值。能力答复（40 号）的 HEVC 支持位相应报 0x98：SAO（0x8）、非对称运动分割的"支持"（0x10）与跨片关闭（0x80），不报"要求"（0x20）：这一位在规范里的定义是 "If bit set, asymetric motion partition must be always enabled"（`ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md` 的 998～1000 行），本驱动的 `USE_ASYMETRIC_MOTION_PARTITION` 按应用请求取 0 或 1、并不恒开，报它等于声明"恒开"（上游 mesa 见到这一位会强置 `amp_enabled_flag=1`）。调用方带入的支持位带 0x20 时回答不支持，原因行 `(am-required)`；带 0x98 之外的其它位（例如 0x100）时原因行 `(support-flags)`，两者都写出读到的取值。

非对称运动分割只报"支持"、不报"要求"，配置带不带都收，不改硬件参数。理由：

- VEPU580 的帧间 CU 只用 `PART_2Nx2N`，`PART_2Nx2N` 的 `part_mode` 码字在 `amp_enabled_flag` 为 0 与 1 时都是 "1"，帧内的 `part_mode` 与此标志无关；硬件写出的片数据与这一标志无关。
- `amp_enabled_flag` 只在 SPS 里，SPS 由调用方按 `USE_ASYMETRIC_MOTION_PARTITION` 写，驱动只写片 NAL。外部规则与上游 mesa 的用法见 [platform.md](platform.md) 的"HEVC 的非对称运动分割"。
- 报"要求"会迫使所有调用方都写 `amp_enabled_flag=1`，没有必要；本驱动也不恒开 AMP，所以连"入参要求照答支持"都不能做——那是向调用方声明恒开。

编码库的 `venc_d3d12_hevc_ps` 收跨片关闭（0x1）、SAO（0x4）与 `USE_ASYMETRIC_MOTION_PARTITION`（0x10）三个配置标志。驱动在本层按版本掩码判过之后，把调用方的配置标志原样交给库，建编码器、综合查询与每帧录制三处相同。库按 0x10 把外部参数集的 `AmpEnabled` 填 0 或 1；这一项不进码流（D3D12 一侧外部参数集不写参数集字节，头长度 0，SPS 由调用方写），也不进写表（硬件没有分割方式的开关），因此不影响片数据。编码器对象记下的配置标志仍是调用方给的原值，建成行写的也是原值。

## 编码器堆

编码器堆对象记编码标准、profile、level、tier、分辨率清单的副本（只有一项）与这一项的尺寸，另有四块驱动自有内存与一块重建帧的每片布局。

堆描述的核对只有一处：`d3d12_video_enc_rules.h` 的 `d3d12_video_enc_rule_heap`。39 号能力查询 `ENCODER_HEAP_SIZE` 与 `pfnCreateVideoEncoderHeap` 都调用它，同一描述得同一结论：能力查询回 `S_OK` 且 `IsSupported = FALSE`，建堆回 `E_INVALIDARG`。核对次序：

1. 编码标准只收 H.264 与 HEVC；`Flags` 只收 `NONE`（WDK 头的 `D3D12DDI_VIDEO_ENCODER_HEAP_FLAGS_0080` 只有这一个取值）。
2. profile、level 与 tier 的描述与标准相符；level 经 `venc_d3d12_h264_level_idc` 或 `venc_d3d12_hevc_level_idc` 判；profile、level 与 tier 再经同一组 `ps` 入口判，堆没有编码配置，填一组库收的缺省值（HEVC 的 CU 8～64、TU 4～32、变换深度 0/0）调用它。
3. 分辨率清单恰好一项。本驱动不报 `RESOLUTION_RECONFIGURATION_AVAILABLE`；编码规范写明此时调用方只传一项目标分辨率。多项清单要按帧重算输入副本面、POC 类型 2 暂存与临时重建帧区的布局，本驱动不支持，两处一律拒绝。
4. 这一项经编码库的布局函数判：64×64～4096×2304、都是偶数、行距能按 256 对齐排下。
5. 请求的级别容纳得下这一项的帧大小与边长（`d3d12_video_enc_rule_level_fits`，与综合查询求建议级别的是同一组级别表）。堆描述里没有帧率、码率与参考帧数，这三项不参与。帧率与码率只由综合查询（第 41、45 类）求建议级别时核对，建堆与录制都不核：编码规范只要求综合查询给出建议级别，录制时按级别拒绝会拒掉级别填得偏低、但驱动照样能编的真实应用。级别低时拒绝，不把级别静默上调。例：H.264 的 4096×2304 有 36864 个宏块，5.1 的 MaxFS 已够，最低级别是 5.1；综合查询按 30 帧/秒另算宏块速率时建议 5.2。
6. 按这一项算四块内部块的 L0 容量（`d3d12_video_enc_heap_bytes`）。

建堆在核对通过之后，再核该编码标准有能力（门槛同建编码器），然后按这一项算块大小与重建帧布局，建四块内部块（HEVC 没有 POC 类型 2 的那一块）。NodeMask 与编码开关不在共用核对里：能力查询的 NodeMask 不符回 `E_INVALIDARG`，开关取自能力答复的三类判定；建堆的开关取自设备的视频事实。

能力查询的 `HeapDesc` 是入参，回答只写 `IsSupported`、`MemoryPoolL0Size` 与 `MemoryPoolL1Size`，不改 `HeapDesc`。

建堆不核输入格式与运动估计精度：这两项只在建编码器的参数里。

## 编码器堆的驱动自有内存

四块内部块每块各是一块嵌入式堆，各交出 CPU 映射（保持到拆堆）、32 位视频地址（写表里的输入与暂存地址用它，视频单元只认 4 GiB 以下）与整块 VkBuffer（伴随段的缓冲拷贝用它）三个视图。

| 块 | 大小 | 用途 |
|---|---|---|
| 输入副本面 | 编码库布局的 NV12 输入大小，按 4096 取整；行距取 `align(宽, 256)` | 输入不能直读时，伴随段把应用 NV12 的两个平面拷进来，编码核从这里读 |
| POC 类型 2 暂存（只在 H.264 的堆里建） | 两半，每半与输入副本面同大 | 前半放编码核写出的片，后半放工作线程改写后的片 |
| 元数据暂存 | 前 16 槽每槽 4096 字节，其后紧接一份临时重建帧区（容量等于 `recon.total_bytes`） | 前 16 槽由工作线程写入一帧的不透明元数据并经伴随段拷出；尾部供未置 `USED_AS_REFERENCE_PICTURE` 且 `pReconstructedPicture` 为空的帧写入 FBC 与缩略帧（及 HEVC 同位运动矢量），不单独建一块 |
| ROI 配置块 | 两槽，每槽 = 基础块向 4096 取整 + QP 块向 4096 取整（按清单唯一一项算） | 带 QP 图的一帧由工作线程写两块配置块，编码核按槽内的两个 32 位地址读；两槽由两条编码队列各占一槽 |

39 号能力查询 `ENCODER_HEAP_SIZE` 的 `MemoryPoolL0Size` 由 `d3d12_video_enc_heap_bytes` 按清单唯一一项汇总上述四块的 L0 容量：H.264 为 `3 * face_bytes + 16 * 4096 + recon.total_bytes + 2 * roi_slot_bytes`，HEVC 为 `face_bytes + 16 * 4096 + recon.total_bytes + 2 * roi_slot_bytes`；`roi_slot_bytes` 是 ROI 配置块一槽的字节数，1920×1080 上 H.264 的两槽为 163,840 字节、HEVC 为 327,680 字节；`MemoryPoolL1Size` 为 0。

输入副本面的行距取 256 的倍数，与 D3D12 NV12 的行距同一取法，通常可以把应用的一行整行拷进副本面；编码库另要求行距是 16 的倍数，256 满足。

元数据槽号在堆的锁里轮转，两条编码列表共用一个堆也不会取到同一个槽。槽在 16 帧之后复用，依据是主上下文对每一延后段等 X、对每一伴随段等 Q：回到同一槽时，那一槽上一次的伴随拷贝已经随主上下文推进完成。

## 重建帧的每片布局

只供参考资源（`D3D12_RESOURCE_FLAG_VIDEO_ENCODE_REFERENCE_ONLY`）每片里依次是四块：FBC 头、FBC 体、缩略帧、HEVC 的同位运动矢量。

- FBC 体紧跟 FBC 头：编码库按"头的地址加头大小"算体的地址，因此体的偏移就是头的大小，不另加对齐（头的大小本身按 8 KiB 对齐）。
- 缩略帧与同位运动矢量的起点按 4096 取整，末尾按 4096 补到合计。
- H.264 没有同位运动矢量块，它的大小为 0、偏移等于合计。

缩略帧与同位运动矢量每份重建帧各一份：P 帧读取参考帧的一份、写入本帧的一份，单份无法同时容纳，因此放在重建帧纹理的每一片里，不放在编码器堆里。驱动不报告可读重建帧，因此重建帧与参考帧必须置有 `VIDEO_ENCODE_REFERENCE_ONLY` 标志；录制时核对每片字节数不小于该合计，小于时置列表错误并写出两侧的字节数。未置 `USED_AS_REFERENCE_PICTURE` 的帧按规范允许 `pReconstructedPicture` 为空，此时执行阶段写入元数据暂存块尾部的临时重建帧区，不改动 DPB 中的参考纹理；P 帧参考表按规范允许 `ReferenceFrames.pSubresources` 为空，空指针表示各参考纹理取子资源 0。

## 一帧的录制与执行次序

录制一条 `EncodeFrame` 展开成三条记录：

1. 输入不能直读时，先一段伴随段：把应用 NV12 的两个平面拷进编码器堆的输入副本面。源行距与副本面相同则每片一段，不同则逐行拷可见的宽度、副本面里越出图像的行保持零。
2. 编码记录：一份 `d3d12_video_enc_cmd`（序列控制与图像控制的拷贝、资源的句柄与偏移、换算好的外部参数集与一帧字段、输入直读的结论、元数据槽）。
3. 元数据伴随段：从暂存槽把一帧的不透明元数据拷进应用的不透明元数据缓冲；H.264 POC 类型 2 时在同一段里先拷改写后的片。

执行时按记录次序，每一项用一条栅栏：

```
输入拷贝的伴随段   主上下文: signal P=k       伴随队列: wait P>=k → 拷贝 → signal Q=k
                   主上下文: wait Q>=k
编码记录（延后段） 主上下文: signal P=k → wait X>=k
                   工作线程: 影子上下文 wait P>=k → 写表 → 提交 → CPU 等 → 0xE0A
                             → 判定 → 改写(POC2) → 码率 → 写元数据槽 → signal X=k
元数据的伴随段     主上下文: signal P=k       伴随队列: wait P>=k → 拷贝 → signal Q=k
                   主上下文: wait Q>=k
```

主上下文的信号按次序执行，因此这个次序与"三条栅栏接力"等价：工作线程等到的 P 已含输入拷贝的 Q，元数据段等到的 P 已含工作线程的 X。运行时在应用一侧看到的信号（mesa 在编码队列上信号 `LastSlice`、解析在另一条编码队列上等它）都排在元数据拷贝之后。

工作线程一帧的步骤固定：

1. 取输入、重建、参考与码流的 32 位视频地址。输入直读时用资源的布局与子资源层偏移，不能直读时用副本面的起点与它的行距。
2. 码率帧开始（CBR、VBR）或取固定的 QP（CQP）。
3. `venc_h264_build_ext` 或 `venc_h265_build_ext` 出写表。
4. 填 `RKG_VID_SUB_ENC_PRIV`：16400 字节的写表之后是 8 字节用户序号，共 16408 字节；格式号 H.264 为 0x100、HEVC 为 0x101。
5. 提交到影子上下文并 CPU 等这一次提交（上限 2 秒；该值在旧预算时与内核软件超时同值，现行内核每作业软件预算 1.2 s，会先收尾）。
6. 调 0xE0A，按用户序号取回 64 字节的出参。
7. `venc_h264_finish_ext` 或 `venc_h265_finish_ext` 判完成位、错误位、长度与溢出位。
8. POC 类型 2 时改写片头（见下节）。
9. 由 `venc_h264_rc_result` 或 `venc_h265_rc_result` 取本帧的位数与 QP 和；CBR、VBR 下若第一遍结果触发 `venc_rc_reencode` 超标重编判定，则向队列申请新用户序号、按提升后的帧 QP 重新执行第 3～8 步（单帧最多两遍），最终一遍完成后调码率帧结束。
10. 在元数据槽里写一帧的元数据。

用户序号每个队列的工作线程一个，从 1 起，一帧一个，编码器堆重建不重置；0 表示"不取结果"。内核的结果环 16 项，工作线程每帧提交后立即取，不会被覆盖。

## 帧类型与 GOP

D3D12 的帧类型有 I、P、B、IDR 四种 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:2783-2810、3121-3148]。编码库收其中三种：IDR、P 与非 IDR 的帧内帧（I），B 帧拒绝（`FRAME_TYPE`）。帧类型的换算、"是否帧内帧"的判定与 L0 参考的规则都只在编码库里写一份：`venc_d3d12_h264_frame` 与 `venc_d3d12_hevc_frame` 换出库的帧类型，录制与执行都按换出的类型判断要不要参考，不另判 D3D12 的枚举。

- 帧内帧（IDR 与 I）不带 L0 参考，参考读、缩略帧读（HEVC 另有同位运动矢量读）指向本帧，CQP 取 `ConstantQP_FullIntracodedFrame`，CBR、VBR 按码率模型的 I 帧分配位数。描述符表可以留着上一帧（主机管理的 DPB），I 帧不读它。
- P 帧的 L0 恰好一项，下标落在描述符表内由编码库核；录制在库换算通过之后按库给出的下标取描述符所指的参考纹理（HEVC 另取参考帧的 POC），不再另判下标。
- 片头由硬件按寄存器写。H.264 的 I 帧写 `nal_unit_type` 1、`slice_type` I、`frame_num` 取 `FrameDecodingOrderNumber` 按 `MaxFrameNum` 的模、`idr_pic_id` 不写（片头只有 IDR 才有这一项）；HEVC 的 I 帧写 `CRA_NUT`（D3D12 规范给 HEVC 的 I 帧的取值 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3150-3155]），POC 取主机给的值，短期参考集写空集。寄存器的写法与依据见 [H.264 编码寄存器](../../encode/h264-regs/design.md)与 [HEVC 编码寄存器](../../encode/hevc-regs/design.md)。

GOP 的核对在编码库的 `venc_d3d12_h264_ps` 与 `venc_d3d12_hevc_ps` 里一处（两种标准共用一个周期判定），综合查询的 GOP 一项、建编码器的缺省判定与每帧录制都调它：

| `PPicturePeriod` | `GOPLength` | 结论 | 依据 |
|---|---|---|---|
| 1 | 任意 | 收：GOP 起点由主机提交 IDR 或 I，其余是 P | 规范的 "A=0; B=1 => IPPPPPPPP..." |
| 0 | 1 | 收：全帧内 | 规范的 "A=1; B=0 => IIIIIIIII..." [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1697-1726] |
| 0 | 0 | 拒，字段 `PPicturePeriod` | 规范要求无限 GOP 的 `PPicturePeriod` 大于 0（约束写在 `PPicturePeriod` 上，因此报这一项） |
| 0 | 大于 1 | 拒，字段 `GOPLength` | 规范没有定义这一组合 |
| 大于 1 | 任意 | 拒，字段 `PPicturePeriod` | 含 B 帧，本硬件不编 B 帧 |

主机一侧的取值：上游 mesa 的 d3d12 驱动每次建屏都用 GOP `{GOPLength 1, PPicturePeriod 0}`、CQP 25、60/1、`MaxReferenceFramesInDPB` 1 发综合查询，结论不支持时该编码标准的 profile 记为不支持，上游 Media Foundation 编码前端随之在设输出类型时失败 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:598-612、617-650、771-775、1560、1891]。前端的 GOP 跟踪在 GOP 起点提交 IDR（`m_force_idr_on_gop_start` 为真）、`PPicturePeriod` 为 0 时其余位置提交 I [参考: mesa/src/mesa-26.0.8/src/gallium/frontends/mediafoundation/reference_frames_tracker_hevc.cpp:68-69、352-361][参考: mesa/src/mesa-26.0.8/src/gallium/frontends/mediafoundation/reference_frames_tracker_h264.cpp:78-81、591-600]：`GOPLength` 1 时每一帧都是 IDR，I 帧来自主机自己的 GOP 或其他直接调用 D3D12 视频接口的应用。

HEVC 的参考核对：本库每帧写出的短期参考集里，帧内帧（IDR 与 CRA）是空集，P 帧只有它参考的那一张；不在本帧参考集里的图在解码本帧时被标为不作参考，此后不能再被参考 [参考: ext-src/itu-h265/T-REC-H.265-202601-I!!PDF-E.pdf 8.3.2，第 120～123 页]。CRA 之后的 P 帧参考 CRA 之前的图（8.3.2：“When the current picture is a trailing picture, there shall be no picture in the RPS that precedes the associated IRAP picture in output order or decoding order.”），或参考一张不作参考的帧，码流都不成立。编码器对象因此按执行次序记下解完上一帧之后还能被参考的图（上一帧的参考与作参考的上一帧，`venc_d3d12.h` 的 `VENC_D3D12_HEVC_DPB`）；P 帧的参考不在其中时，工作线程不提交硬件，元数据带错误位，日志写一行 `the P frame (POC <n>) references RefPictureOrderCountNumber=<参考> (REF), which is no longer in the decoded picture buffer: the pictures that can be referenced are <个数> (POC <a>, <b>)`（同一原因只写第一次）。核对在执行时而不在录制时：多张命令列表可以先录后执行，只有执行次序是解码次序。H.264 一侧的 I 帧不限制之后的参考，不做这一核对。

参考帧与 DPB：本驱动一帧最多引用一张参考图。适配器类键开关 `VideoEncodeH264Ltr` 缺省开：H.264 在第 42 类报 `MaxLongTermReferences = 1`、`MaxDPBCapacity = 2`（HEVC 保持 0 与 1，不做 L1T3）；键里显式写非 1 的 `REG_DWORD` 时退回关闭，H.264 与 HEVC 均报 `MaxLongTermReferences = 0`、`MaxDPBCapacity = 1`，用于满足 Edge/Chromium 内置 D3D12 H.264 视频编码器（`D3D12VideoEncodeAccelerator`）的初始化门槛。综合查询摘要行里的 `dpb=` 是主机输入的 `MaxReferenceFramesInDPB`，不是回答，它不判支持（见上文"建议级别"）。

## H.264 长期参考与 MMCO（`VideoEncodeH264Ltr`）

适配器类键新增 `REG_DWORD` 开关 `VideoEncodeH264Ltr`，缺省开（值不存在、非 `REG_DWORD` 或读数通道缺失都按开；只有读到不等于 1 的 `REG_DWORD` 才关，关是调试用的退路），由 `d3d12_video_facts_read` 在 `OpenAdapter` 经 `KMTQAITYPE_QUERYREGISTRY` 读入一次：

- **开关显式关闭时**：能力回答第 42 类报 `MaxLongTermReferences = 0`、`MaxDPBCapacity = 1`；`venc_d3d12_h264_frame` 照旧一律拒收 `adaptive_ref_pic_marking_mode_flag != 0`、`RefPicMarkingOperationsCommandsCount != 0`、`List0RefPicModificationsCount != 0` 与 `IsLongTermReference != 0`；写表与 POC 2 改写输出与现状逐字节相同。
- **开关打开时（缺省，仅 H.264）**：
  1. **归一化与校验（`venc_d3d12_h264_frame`）**：支持参考列表 L0 修改至多 1 条有效命令（`idc = 0/1/2`，忽略尾 `idc = 3`）；支持 IDR 的长期标记（按 D3D12 规范将 `adaptive = 1` 且带 MMCO 6 归一化为片头 `long_term_reference_flag = 1`，见 [platform.md](platform.md)）与非 IDR 的自适应标记至多 3 条 MMCO（op 1～6，忽略尾 op 0），超过硬件上限或非法参数值即在录制阶段拒绝并返回字段与取值；P 帧带 L0 短期/长期参考描述符时按 ITU-T H.264 8.2.4.2.1 核对一致性（跳过 HMFT 在描述符表里附带的当前帧条目）。
  2. **硬件寄存器写出（`venc_h264_frame.c`）**：VEPU580 片头寄存器 `0x03C4`（`H264E_SLICE_REF`）写出单条 L0 参考列表修改（`list0_rodr`、`rodr_pic_idx`、`rodr_pic_num`），`0x03C8`～`0x03D0`（`H264E_MARK0`～`MARK2`）写出 IDR 标记或至多 3 条 MMCO 命令及操作数（`mmco4_pre = 0`），寄存器位域与 TRM 第 5 章及 MPP `hal_h264e_vepu580.c` 逐位核对。
  3. **会话里的长期参考状态（`venc_d3d12_h264_ltr_check` / `_next`，状态在 `d3d12_video_enc` 的 `h264_ltr`）**：长期帧索引只由片头的 MMCO 建立，解码端按收到的片头推进同一份状态，因此驱动也记一份：`MaxLongTermFrameIdx + 1` 与"哪些索引上有图"。**建编码器时清空**（应用换分辨率重建编码器即一次新会话，见 `pfnCreateVideoEncoder`），每帧录制时先核对再推进——IDR 按片头 `long_term_reference_flag` 重设（置 1 时为索引 0、`MaxLongTermFrameIdx = 0`；置 0 时为"没有长期帧索引"），非 IDR 的参考帧按 MMCO 2/3/4/5/6 改索引与上限。核不过就按 `SESSION` 拒绝并写出字段与取值：本会话还没有 IDR 的 P 帧（重建之后的头一帧若不是 IDR，解码端已经把旧 DPB 丢掉，这一帧起直到下一个 IDR 都解不出来）、L0 修改或 MMCO 2 指向本会话没建立的长期帧索引（重建前的索引）、MMCO 3/6 的索引超出 `MaxLongTermFrameIdx`。同一帧被重录（命令列表 Reset 之后重录）时核对与推进都回到重录之前的状态上算，状态不会推两格。开关关闭时这一层不参与，行为与改动前逐位相同。
  4. **POC 类型 2 片头改写与逐帧核对（`venc_h264_poc2.c`）**：`venc_h264_slice_poc2` 按 ITU-T H.264 7.3.3.1 / 7.3.3.3 通用语法解析并原样转写 `ref_pic_list_modification()` 与 `dec_ref_pic_marking()`，并与本帧归一化后的期望 `VENC_H264_REFMARK` 逐项比对（含 `L0Mod`、IDR 标志、`Adaptive`、`MmcoCount` 及每条 MMCO 的 `Op`/`Param`/`LtIdx`）；任一项不一致时以 `VENC_H264_POC2_REJ_REFMARK` 拒绝，日志写出 `{对象, 字段, 期望/实际}`，帧元数据置错，不把错片交给解码端。

## 输入直读与副本面

D3D12 的 NV12 按公共层 `VideoFormatLayout.h` 的非解码布局排（`vfmtComputeD3d12Layout`）：对齐高度是 `align(高, 64)`，色度紧接在"行距 × 对齐高度"处，每片按 4096 取整。编码核按编码库的对齐高度读亮度、读一半行数的色度，两个标准都是按 16 对齐。16 对齐的高度不大于 64 对齐的高度；正常资源上两个平面读到的末尾都在资源所在 32 位映射之内，直读恒为真，输入副本面在生产路径上不触发。

判定的依据是"读到的末尾是否越过该资源所在的 32 位映射的末尾"：放在一个大堆里的资源，越过资源本身但仍在堆分配之内时读到的是相邻资源的内容，只落在被 SPS 裁剪掉的行里，不出错。判定只在行距不是编码库对齐的倍数、或映射比编码核读到的末尾短时才为假。副本面作为最后的处理，只在硬件的对齐要求或镜像来源变化时使用。

开发板上"1080 行的项失败而 720 行的项通过"不能作为直读判定的证据：正常资源上两者都直读，两者的差别不在这条判定里。读回时按日志里的直读行判断是否走了副本面。

## 不透明元数据与解析

一帧的不透明元数据由驱动定布局，大小是能力答复的 `MaxEncoderOutputMetadataBufferSize`，共 152 字节：

- 前 96 字节与可读布局逐字节相同：72 字节的输出元数据之后紧跟一项 24 字节的子区域元数据（本驱动一帧一片）。各字段的偏移在包含 WDK 头的编译单元里用 `_Static_assert` 核对。
- 之后是诊断字段：`Verdict`（0xE0A 的判定：1 完成、2 失败、3 超时、4 页错误）、`Reason`（结果判定的原因码，完成时为 0）、九个寄存器原值与用户序号。

统计只有平均 QP 有值（QP 和 ÷ 块数，四舍五入），其余五项写 0；出错时错误位置 1、字节数与平均 QP 写 0。可读布局没有通用的"硬件失败"位，本模块取 `CODEC_PICTURE_CONTROL_NOT_SUPPORTED`（0x1），真实原因写进日志。

`ResolveEncoderOutputMetadata` 因此只是伴随段上一次 96 字节的缓冲拷贝，不写计算着色器、不读不透明布局再换算。解析只核两个缓冲是缓冲、两个偏移按 8 对齐、两个范围不越界，不核分辨率与 profile 是否与编码时相同（解析只搬字节）。当应用在同一张编码命令列表上先后录制 `EncodeFrame` 与 `ResolveEncoderOutputMetadata`（例如 Edge/Chromium `D3D12VideoEncodeAccelerator`）时，`d3d12_video_enc_record_resolve_metadata` 通过 `d3d12_video_list_companion_is_open` 识别复用的同一伴随命令缓冲，在 96 字节拷贝之前插入 `TRANSFER_WRITE -> TRANSFER_READ` 内存屏障（`cmd_barrier`），保证先前的元数据伴随拷贝对解析拷贝可见；跨两条列表的常规用法（队列 A 编码、队列 B 解析）不复用伴随命令缓冲，不额外插屏障。

元数据缓冲的访问对齐报 8：元数据由 CPU 写，没有硬件约束；结构里有 64 位字段，起点按 8 对齐时它们不跨 8 字节边界。码流缓冲的访问对齐报 8，来自码流写指针的地址在 bit 30:3。

## H.264 POC 类型 2

POC 类型 2 时编码库要求片头改写：编码核按 POC 类型 0 写片头，驱动去掉其中的 POC 字段并重写帧号。改写要求源与目的不重叠、改写后可能变长，应用的码流缓冲又可能在 DEFAULT 堆（驱动不在 CPU 上写应用的 DEFAULT 堆）。因此：

1. 写表里的码流地址是编码器堆内暂存的前半，容量取"暂存一半"与"应用码流余量"的较小者。
2. `finish_ext` 通过后，工作线程把片从暂存前半改写到后半，目的容量是同一个值。改写经 vcore 的 `vcore_enc_h264_poc2`（与 PanVK 共用，见[视频前端公共层的设计](../../d3d11-video/core/design.md)的"编码的码率状态与 POC 类型 2 改写"）：主机内存按 `vcore_enc_h264_poc2_host_bytes` 取（片长加改写结果的上界），片拷进主机内存改写后整段拷到后半；分配失败时在映射上直接改写（前后两半不重叠，结果相同，只是慢）。
3. 元数据的伴随段在拷元数据之前先把后半拷进应用码流缓冲的 `Offset` 处。伴随段的命令在录制时录进命令缓冲，改写后的长度要到执行完才知道，因此拷的是这一段允许的容量；有效前缀由元数据里的字节数给出，读码流的一侧按它截取。
4. 元数据与码率的实际位数取改写后的长度。

代价是每帧多一次容量大小的片拷贝（1080p 约 1 MB）。上游 MFT 的缺省 IPPP 正是 POC 类型 2，这条路径因此是 MFT 的常用路径。POC 类型 0 与 HEVC 直接写应用的码流缓冲，不经暂存。

## 码率控制

码率参数在录制时换算成编码库的 `VENC_RC_CFG`，执行时工作线程按记录推进帧开始、可选单帧超标重编与帧结束。状态在编码器对象的 `struct vcore_enc_rc` 里（vcore 的码率帧级状态机，与 PanVK 共用，见[视频前端公共层的设计](../../d3d11-video/core/design.md)的"编码的码率状态与 POC 类型 2 改写"），在编码器锁内推进；本帧决定（`struct vcore_enc_rc_frame`）在工作线程的栈上，一帧执行完即作废。

- CQP 不进编码库的码率模型：按序列控制的三个常数 QP 取帧内或前向预测的 QP，直接写进写表。
- CBR 与 VBR 进编码库：CBR 取 `VENC_RC_MODE_CBR`，VBR 取 `VENC_RC_MODE_PEAK_VBR`；目标码率、峰值码率、帧率、初始 QP 与 QP 范围按序列控制的字段换算。
- 单帧超标重编：参照 MPP 的 `max_reenc_times = 1` 缺省配置 [参考: ext-src/rockchip-mpp/mpp/codec/enc/h264/h264e_api_v2.c:181][参考: ext-src/rockchip-mpp/mpp/codec/enc/h265/h265e_api.c:167]，第一遍 `finish_ext` 通过后由 `d3d12_video_enc_rc_reencode`（经 vcore 的 `vcore_enc_rc_reencode` 调用 `venc_rc_reencode`）核对实际位数是否严重超出本帧目标位数并引发 3 秒窗口瞬时码率越界。高熵画面首帧在未指定 `InitialQP` 时查表所得起始帧 QP 偏低，而 VEPU580 硬件行级码率控制仅在帧 QP 上下 `rc_qp_range`（±2）内微调；触发重编时工作线程申请新的用户序号，以重算提升后的帧 QP 重新生成写表并二次提交，覆盖同一码流偏移与重建帧槽位，再将第二遍结果提交给 `venc_rc_frame_end`。未超标的常规帧仅执行一遍。
- 重配置：记录带 `RATE_CONTROL_CHANGE` 或本帧的码率配置与编码器上的不同时，工作线程在帧开始前重建模型。第一帧调 `venc_rc_init`；此后调 `venc_rc_reinit`，照 MPP 改码率时的做法只保留 I 帧附加修正，其余与新序列的初值相同（见[码率控制的设计](../../encode/rate-control/design.md)的"I 帧的附加修正"）。
- 换算出错（码率超过 32 位、编码库的 `venc_rc_check_config` 拒绝）在录制时置列表错误，不进执行；作业或 `finish_ext` 失败的帧跳过 `venc_rc_frame_end`，不污染码率状态。

能力答复在 `_0083_0`、`_0082_0` 与 `_0096`（`SUPPORT1`）的编码支持里，仅当全部单项核对通过（`ValidationFlags == 0`）时置五个位：`GENERAL_SUPPORT_OK`、`RATE_CONTROL_RECONFIGURATION_AVAILABLE`、`RATE_CONTROL_DELTA_QP_AVAILABLE`、`RATE_CONTROL_ADJUSTABLE_QP_RANGE_AVAILABLE`、`RATE_CONTROL_INITIAL_QP_AVAILABLE`，合计为 0x343；`_0080_2` 版没有后两项的枚举，置 `GENERAL_SUPPORT_OK`、重配置与逐块 QP 调整三位，即 0x43。VBV 容量、帧分析、单帧上限、`EXTENSION1_SUPPORT` 与 `QUALITY_VS_SPEED` 不报告，综合查询与录制阶段遇到上述标志时分别置 `RATE_CONTROL_CONFIGURATION_NOT_SUPPORTED`（0x40）与列表错误。QP 图（相对与绝对）报告支持，录制核对、ROI 配置块与块 QP 的换算见[编码扩展](../encode-ext/design.md)。

## 限制

- 一帧一片。多片、帧内刷新、B 帧、多参考、L1T3（需 `MaxDPBCapacity = 3`）、HEVC 长期参考与 AV1 编码不在本模块；H.264 单槽长期参考（`MaxLongTermReferences = 1`、`MaxDPBCapacity = 2`）由开关 `VideoEncodeH264Ltr` 门控（缺省开，显式写非 1 关）；QP 图（相对与绝对）见[编码扩展](../encode-ext/design.md)。参数集由调用方写，驱动只写片 NAL。
- 运动估计与视频扩展命令是永久桩：列表一级的拒绝归[视频队列与执行](../queue/README.md)。
- 编码的"已实现"常量 `D3D12_VIDEO_IMPLEMENTED_ENCODE` 为 1：不设实验开关时，编码有能力（`0xE08` 读数可用、视频开、正在运行、VEPU580 有节点、两个编码开关至少一个开）就报出，见 [D3D12 视频接口的设计](../ddi/design.md)的三类判定。
- 谓词位留在编码记录与解析记录上（恒 0、不跳过），谓词由辅助命令模块在执行时判定。

## 设计选择

### 对象与堆

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 编码器不分配内存，只记建时核过的配置 | 一帧的外部参数集按每帧的 GOP 与 PPS 编号重算，配置模板够用；对象小，建拆不访问显存 | 建时预生成参数集：GOP 在每帧的序列控制里，建时不完整 | `venc_d3d12.h` 的 `venc_d3d12_h264_ps` / `venc_d3d12_hevc_ps` |
| 编码器堆的驱动自有内存是四块嵌入式堆（输入副本面、POC 类型 2 暂存、元数据暂存、ROI 配置块），不是显存里的普通资源 | 四块都要 CPU 映射（改写、写元数据与写 QP 图）、32 位视频地址（写表）与整块 VkBuffer（伴随段拷贝）三个视图，嵌入式堆一次交出 | 为每一帧建资源或在应用堆里找工作区：地址随资源、32 位映射受限，且要另写缓存维护 | `d3d12_heap_create_embedded`、`d3d12_heap_video_va32`、`d3d12_heap_whole_buffer` |
| 缩略帧与同位运动矢量放在重建帧纹理的每片里 | 每份重建帧各一份：P 帧读参考的、写本帧的，一份放不下 | 放在编码器堆里：P 帧会覆盖参考的那一份 | `venc_h265.h` 的布局（`CmvSize` 的注释） |
| 能力门槛与编码核对仅经 `d3d12_video_rules.h` 与 `d3d12_video_enc_rules.h` 一处 | 单项查询、综合查询 `SUPPORT`/`SUPPORT1`、建编码器、建堆与录制对同一输入得出同一结论，不出现单项拒收而综合查询返回 `0 / 0x1` 或能力放行而录制拒收 | `d3d12_video_caps.c` 与 `d3d12_video_enc.c` 各写一套配置/GOP/码率检查：两处不一致即触发调试层与录制拒绝 | `d3d12_video_rules.h`、`d3d12_video_enc_rules.h` |
| 综合查询不以 `MaxReferenceFramesInDPB` 判支持 | 规范不限制主机管理的 DPB 条目数，硬件的限制是一帧引用的唯一参考图数。上游 mesa 的 d3d12 驱动每次综合查询都填编码标准的上限；按它判支持时，上游 Media Foundation 编码前端无法创建编码器 | 按 `MaxReferenceFramesInDPB` 不超过 `MaxDPBCapacity` 判支持，超出时置 `GOP_STRUCTURE_NOT_SUPPORTED` | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3446-3447]；`d3d12_video_enc_rules.h` 的 `D3D12_VIDEO_ENC_MAX_DPB_CAPACITY` |
| 级别限制表写在 `d3d12_video_enc_rules.h`，不调用编码库按尺寸选级别的入口 | 编码库的 `venc_d3d12_*_level_for_size` 固定按 30 帧/秒、只看帧大小，不收帧率、码率与参考帧数，也不区分 H.264 的 1b；综合查询与建堆要按这几项判。表按 D3D12 的级别枚举值下标排列，覆盖到 6.2 | 先调编码库按尺寸选级别、再在前端另列一张帧率与码率表向上升档：两张表分在两处，参考帧数无处可加；找不到时静默封顶于最高级别 | ITU-T H.264 表 A-1、ITU-T H.265 表 A.8 与 A.9；[SDK: um/d3d12video.h] 的 `D3D12_VIDEO_ENCODER_LEVELS_H264` 与 `_HEVC` |
| 求不出级别时不报支持，参考帧数例外 | 规范要求建议值对应请求的配置，没有匹配的级别就不能报支持；参考帧数按规范不判支持，只抬高建议级别 | 找不到时返回最高级别并仍然报支持 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:1841-1843、3446-3447] |
| 堆描述的核对只有 `d3d12_video_enc_rule_heap` 一处，能力查询与建堆都调用它 | 同一描述在两处得同一结论；应用按能力查询的回答建堆时不会被拒绝 | `d3d12_video_caps.c` 与 `d3d12_video_enc.c` 各算一套分辨率、容量与级别：两份实现容易不一致，例如只有一处核 `Flags` | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:4152-4155] |
| 分辨率清单只收一项 | 不报分辨率重配置时规范只给一项；多项要按帧重算布局，容量也不能按面积最大一项配（例：H.264 的 {4096×64, 64×2304} 按面积最大一项配 1769472 字节，64×2304 一项单独就要 2969600 字节） | 按面积最大一项配容量：少配；各块逐项取最大并按帧重算布局：没有使用方，等报出重配置能力时再做 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:821-839] |
| 堆的级别只按帧大小与边长核 | 堆描述没有帧率、码率与参考帧数；帧率与码率只由综合查询（第 41、45 类）核对，建堆与录制不核 | 按 30 帧/秒假定帧率核堆的级别：与应用的实际帧率无关，会拒绝合法的低帧率堆 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:809-811] |

### 录制与执行

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 录制时把指针型入参拷值，执行时只读记录 | 应用可以在执行之后、完成之前复位命令列表并释放描述符数组 | 执行时读应用的结构 | D3D12 命令列表的录制语义（[视频队列与执行](../queue/design.md)） |
| 一帧的输入拷贝、编码与元数据拷贝各占一段，用段号接力 | 主上下文对延后段等 X、对伴随段等 Q，次序与一条队列按序执行相同；输入拷贝与元数据拷贝都能排进主上下文的次序里 | 全在一段里做：工作线程写表要等输入拷贝，元数据又要等工作线程，单段的栅栏表达不了 | [视频队列与执行](../queue/design.md) 的"三条栅栏与段号" |
| 元数据暂存是 16 槽 4096 字节的环，槽号在堆的锁里取 | 两条编码列表可能共用一个堆；一帧的元数据只有 152 字节，槽按页取整便于按 VkBuffer 偏移拷贝；16 帧的环在主上下文等 Q 的推进下足够 | 每条记录一份独立缓冲：录制时分配、执行后回收，跨两条列表的生存期难管 | 伴随即时拷贝的容量与偏移（`enc_record_metadata_copy`） |
| POC 类型 2 走堆内暂存，POC 类型 0 与 HEVC 直接写应用缓冲 | 改写要求源与目的不重叠、可能变长，应用缓冲可能在 DEFAULT 堆 | 码流缓冲在 CPU 可映射的堆时就地改写、DEFAULT 堆才走暂存：省一次拷贝，多一个分支 | `venc_h264.h` 的"片头改写"一节；[内存的 CPU 访问](../../../d3d12/memory/cpu-access/design.md) |
| 输入不能直读时用伴随段拷进副本面，直读判定保留 | 编码核按 16 行对齐读，D3D12 的 NV12 按 64 行对齐排；正常资源上不触发，判定作为最后的处理 | 每帧都拷：720p 这类可以直读的尺寸多拷一次；给分配末尾多映射一页零页：映射起点由 VidMm 选，不能保证相邻 | [platform.md](platform.md) 的"输入布局" |

### 元数据与码率

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 不透明元数据的前 96 字节与可读布局逐字节相同，解析只拷 96 字节 | 工作线程取回结果时已在 CPU 上，可直接写出可读布局；少一份换算着色器、少一次派发与一套推常量 | 在伴随段上执行换算着色器（不透明布局另定） | WDK 的 `D3D12DDI_VIDEO_ENCODER_OUTPUT_METADATA_0083_0` 与子区域结构 [参考: if_re/packages/Microsoft.Windows.WDK.ARM64.10.0.26100.6584/c/Include/10.0.26100.0/um/d3d12umddi.h:17134-17157]；[DDI] 解析说明页的"连续写"要求 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/nc-d3d12umddi-pfnd3d12ddi_video_encode_resolve_output_metadata_0082_0.md] |
| 解析写 `_0083_0` 的布局（含统计） | 应用按 SDK 的 `D3D12_VIDEO_ENCODER_OUTPUT_METADATA` 读，SDK 26100 的该结构含 `EncodeStats` | 照 `_0082_0` 的 24 字节写 | [SDK: um/d3d12video.h:8571] |
| 元数据缓冲的访问对齐报 8 | 元数据由 CPU 写，无硬件约束；按 8 对齐使 64 位字段不跨 8 字节边界 | 照硬件约束报更大：无依据 | WDK 的 `EncoderMetadataBufferAccessAlignment` |
| 报四个码率支持位（重配置、逐块 QP 调整、可调 QP 范围与起始 QP），不报 VBV、帧分析与单帧上限 | 重配置、可调 QP 范围与起始 QP 编码库已有；QP 图由[编码扩展](../encode-ext/README.md)提供；VBV、帧分析与单帧上限在库里没有对应参数 | 只报 `GENERAL_SUPPORT_OK`：mesa 在没有重配置位时改码率会重建编码器，每次改码率多一个 IDR | `venc_rc.h` 的 `VENC_RC_CFG` |
| CQP 不进编码库的码率模型 | 编码库的模型按目标码率算 QP，CQP 是固定 QP；进模型会改动库的状态并与 VBR、CBR 混用 | 把 CQP 也交给 `venc_rc_init` | `venc_rc.h` 的三种模式 |
| 编码的验证只经探针与直接调用 D3D12 视频接口的应用，HEVC 不经上游 MFT | VEPU580 只编 CTU 64、变换深度 0/0，mesa 依次试的六组配置没有一组与之相合；驱动按实回答，不能改写成自己的组合 | 报"支持"深度 2/2：SPS 与码流不一致，码流不可解 | [platform.md](platform.md) 的"HEVC 的参数" |
| `D3D12_VIDEO_IMPLEMENTED_ENCODE` 在编码与辅助命令都实现之后才为 1 | 规范要求报出编码类时谓词与时间戳查询可用，辅助命令实现之前报出，应用的失败路径会与编码本身的问题混在一起 | 编码实现后就置 1 | `d3d12_video_rules.h` |

### 与参考实现不同之处

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 解析写 `_0083_0` 布局 | 应用按 SDK 读含统计的结构 | 照 DDI 的 `_0082_0` 写 24 字节 | WDK 的解析输出结构注释与 SDK 26100 的结构 |
| 元数据由 CPU 写、伴随段拷 | 视频单元没有命令处理器，GPU 一侧无法写结果；不改内核 | 由 GPU 写元数据（有命令处理器的厂商的做法） | 内核视频一层没有写结果的入口 |
| 编非 IDR 的帧内帧（H.264 `nal_unit_type` 1 的 I 片，HEVC `CRA_NUT`） | D3D12 的帧类型有 I；上游 d3d12 驱动用全帧内 GOP 判 profile 是否支持，不收就没有 HEVC 编码 MFT | 照厂商驱动只编 IDR 与 P（MPP 的帧内帧一律是 IDR）：全帧内 GOP 与 GOP 中间的 I 帧都得拒绝 | [参考: ext-src/rockchip-mpp/mpp/base/mpp_enc_refs.c:296]；[参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:3150-3155] |
| 输入副本面由伴随段拷贝 | 编码核按对齐行数读输入，D3D12 的 NV12 不按同一对齐排；规范与 mesa 都没有这一项处理 | 直接读应用的 NV12（1080 行时会读到分配末尾之外） | [platform.md](platform.md) 的"输入布局" |
