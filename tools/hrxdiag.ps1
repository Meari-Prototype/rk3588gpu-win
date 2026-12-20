# hrxdiag.ps1：rk3588hdmirx.sys（HDMI 输入采集驱动，ACPI\RKCP3008）的诊断工具——
# 经私有类别（HRX_CAP_CATEGORY_PRIVATE）的设备接口打开过滤器，以 IOCTL_KS_PROPERTY 发送
# 私有诊断属性集（hdmirx\hrx_diag.h）的请求，解码打印。输出为英文（经 ssh 传回的中文会乱码）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
<#
.SYNOPSIS
  rk3588hdmirx 诊断工具（PowerShell 7；state、log、5v、signal、ddc、audio、ready、events、dump 与不带参数的
  debug 是只读命令，不需要管理员；power、probe、edid、hpd 与 phy 改变设备状态或访问接收控制器，debug on|off
  改调试开关，需要管理员）。

.DESCRIPTION
  调用：pwsh -NoProfile -File tools\hrxdiag.ps1 <命令> [参数] [开关]
  命令（对应私有诊断属性集的属性，见 docs\hdmi-rx\capture\avstream\reference.md）：
    state                打印驱动版本、资源与映射、快照与两项判定（解码）、拒绝原因计数（属性 STATE）
    log [-Follow]        打印日志环的内容（属性 LOG，起始位置 0 = 环内最老的行）；
                         -Follow 每 500 ms 读一次新行，一直跟（Ctrl+C 退出）
    power on|off         上电 / 下电（属性 POWER，GET 带入参；打印结果与失败步）
    probe <0|1> [次数]   上电后立即下电（模式 0）或在上电与下电之间只读探测接收控制器的
                         11 个寄存器（模式 1）；次数缺省 1，逐次打印读数，最后汇总（属性 PROBE）
    edid write [档位]    按档位（0 或 1，缺省 0）生成并写入 EDID、回读逐字节比较（属性
                         EDID_WRITE，GET 带入参）；打印结果与第一个不符的偏移
    edid read            回读 256 字节并解码打印，末行是读出的不同取值个数（属性 EDID，GET；打印结果，
                         失败时不打印字节；与档位 EDID 的逐字节比较在驱动日志里）
    hpd on|off           置位 / 撤销 HPD（属性 HPD，GET 带入参；置位要求 EDID 已写入，距最近
                         一次撤销不足 143 ms 时补足等待）
    5v                   采样 10 次去抖读 5V，带 GPIO 中断计数与是否轮询（属性 FIVEV）
    signal               打印状态机状态、信号描述（时序与色彩格式）、三个锁定条件与原始读数
                         （属性 SIGNAL，只读；开关为 0 时由本请求读一次并解析）
    ready                打印驱动的就绪结论一行（ready: … 或 not ready: 卡在哪一步、原因与读数）、最近一秒的
                         交帧读数一行（交帧率、输入画面数、转换最长用时、丢帧、FIFO 上溢）与结论的数值一行
                         readycode code=<代码> video=<画面> audio=<音频> rate_age_ms=<毫秒或 ->（属性 READY，
                         只读，不访问硬件）；驱动给出版本 2 时另打印驱动计数一行 counters gen=<信号代号>
                         audio_gen=<音频代号> events=<状态转换总数> debug_ms=<调试剩余毫秒> fivev_rise= … lost_by=…；
                         state 与 signal 的末尾也打印这几行
    events               打印驱动计数一行与最近 32 次状态转换（属性 EVENTS，只读，不访问硬件）：每项一行 event seq=
                         time=<秒.微秒，与日志行首同一时基> age_ms= from= to= reason= code= lock=<三个锁定条件> fivev=
                         fail= gen= mode=<宽x高 p|i 帧率> tmds_khz= link=hdmi|dvi
    debug [on <秒>|off]  运行时调试开关（属性 DEBUG）：不带参数只查询；on 打开 1～600 秒（缺省 10），到期自动关；
                         off 立即关（开与关需要管理员）。不写注册表、不重启设备。打开期间驱动日志另有 D 行：
                         signal.dump raw/avi（原始读数变化时）、pin.dump stages（引脚每秒）、audio.dump level（每秒）
    dump                 一次取齐只读的诊断读数：state、signal、ready、5v、ddc、frame stats、audio、events 各一段与
                         日志环的末 200 行，每段 dump: <段> begin … dump: <段> end exit=<该段的退出码>；单段失败不中止
    audio                打印接收控制器音频的最近一次读数：有效、采样率、ACR 的 N 与 CTS、
                         TMDS 与 AUPLL 的频率、CLK_HDMIRX_AUD 四个寄存器的最近写值与读回、
                         FIFO 水位、上溢与下溢计数、重设次数、当前 ppm 与音频代号
                         （属性 AUDIO，只读；不访问硬件）
    ddc                  读 DDC 两脚的引脚配置（复用、上下拉、驱动强度、施密特输入，任何状态都读）
                         与 DDC 从机相关的 10 个接收控制器寄存器（要求已上电），逐项解码（属性 DDC，只读）
    ddc reset            只复位接收控制器并恢复 DDC，打印前后线电平、EDID 比较与恢复寄存器
                         （属性 DDC_RESET，需要管理员、已上电且已写入 EDID）
    phy                  5V 去抖为有时执行一次子模块与 PHY 配置，打印每个已执行步骤与最终
                         PHY_CONFIG、SYS_GRF 0x384（属性 PHY，需要管理员与已上电）
    frame [stats]        stats 打印缓冲环的计数、分段耗时直方图与缓冲池布局（属性 FRAME 模式 0，不需要管理员）；
                         不带参数导出一帧（模式 1，管理员）：驱动把整块缓冲写到
                         C:\rock5t\hdmirx\frames\frame-<序号>.bin，工具打印出参并把 .bin 转成
                         同名 .bmp（BGR24 写 24 位自下而上；NV12/NV16/NV24 只取 Y 平面写 8 位灰度）
  退出码：0 成功；1 用法错误或请求失败（power、edid write、edid read、hpd、5v、signal、frame 与
          ddc 的结果非成功，probe 有任一次失败也是 1；frame 的回包不足 616 字节或导出的 .bin
          转 .bmp 失败也是 1）；2 = signal 的结果成功但信号未锁定，
          audio 的结果成功但音频无效，或 ready 的结论不是就绪；3 找不到设备。dump 各段都跑完且日志环读出时为 0，
          日志环读不出时为 1（各段自己的退出码写在段尾）。

  属性请求：KSPROPERTY（属性集 GUID + 属性号 + KSPROPERTY_TYPE_GET）作为输入缓冲，
  LOG 在其后跟 8 字节起始位置，POWER、PROBE、EDID_WRITE、HPD、FRAME 与 DEBUG 跟 4 字节参数；输出缓冲
  收回参结构（与 hdmirx\hrx_diag.h 的布局一致，头两字段是结构版本与大小；STATE 按版本 6，
  SIGNAL 按版本 1，FIVEV、FRAME 与 DDC 按版本 2，READY 接受版本 1 与 2，其余（含 PHY、AUDIO、EVENTS、DEBUG）
  按版本 1 解码，不符时报错退出）。
  所有属性都是 GET：SET 请求的出参缓冲不交给驱动，操作结果（出参的 Result）读不到。
#>
[CmdletBinding(PositionalBinding = $false)]
param(
  [Parameter(Position = 0)][string]$Command = '',
  [Parameter(Position = 1)][string]$Arg = '',
  [Parameter(Position = 2)][int]$Count = -1,   # probe 的次数（缺省 1）；edid write 的档位（缺省 0）；debug on 的秒数（缺省 10）
  [switch]$Follow,
  [switch]$Help
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 3.0

# ---- 常量（与 hdmirx\hrx_diag.h 一致：STATE 版本 6，FIVEV、FRAME 与 DDC 版本 2，其余版本 1；改布局时两边同步） ----
$categoryGuid = [Guid]'4c51c988-2997-4b8c-955d-8050fb10fef7'   # HRX_CAP_CATEGORY_PRIVATE
$propsetGuid  = [Guid]'f54bf4dc-115f-41e1-8aa6-f020187323f2'   # HRX_CAP_PROPSET_DIAG
$propState    = 0u                                              # HRX_DIAG_PROP_STATE
$propLog      = 1u                                              # HRX_DIAG_PROP_LOG
$propPower    = 2u                                              # HRX_DIAG_PROP_POWER
$propProbe    = 3u                                              # HRX_DIAG_PROP_PROBE
$propEdid     = 4u                                              # HRX_DIAG_PROP_EDID（读）
$propHpd      = 5u                                              # HRX_DIAG_PROP_HPD
$propFivev    = 6u                                              # HRX_DIAG_PROP_FIVEV
$propEdidWrite = 7u                                             # HRX_DIAG_PROP_EDID_WRITE（写）
$propSignal   = 8u                                              # HRX_DIAG_PROP_SIGNAL
$propFrame    = 9u                                              # HRX_DIAG_PROP_FRAME
$propDdc      = 10u                                             # HRX_DIAG_PROP_DDC
$propPhy      = 11u                                             # HRX_DIAG_PROP_PHY
$propDdcReset = 12u                                             # HRX_DIAG_PROP_DDC_RESET
$propAudio    = 13u                                             # HRX_DIAG_PROP_AUDIO
$propReady    = 14u                                             # HRX_DIAG_PROP_READY
$propEvents   = 15u                                             # HRX_DIAG_PROP_EVENTS
$propDebug    = 16u                                             # HRX_DIAG_PROP_DEBUG
$propReplug   = 17u                                             # HRX_DIAG_PROP_REPLUG（诊断 replug）
$ksPropGet    = 1u                                              # KSPROPERTY_TYPE_GET（所有属性都只支持 GET）
$ioctlKsProperty = 0x002F0003u                                   # IOCTL_KS_PROPERTY（FILE_DEVICE_KS, 0, METHOD_NEITHER）

# HRX_DIAG_STATE：原因槽数、版本与大小是一组，与 hdmirx\hrx_diag.h 的 HRX_DIAG_REJECT_SLOTS、
# HRX_DIAG_STATE_VERSION、HRX_DIAG_STATE_SIZE 一致。槽数改变时版本递增；大小与 Reject 之后的
# 偏移按槽数算出：Reject 之前固定 336 字节，每槽 68 字节，Reject 之后 160 字节。
$stateRejectSlots = 128                                         # HRX_DIAG_REJECT_SLOTS
$stateVersion = 6                                               # HRX_DIAG_STATE_VERSION
$rejectSize = 68;  $rejectReasonW = 64                          # HRX_DIAG_REJECT：Reason@0、Count@64
$stTail = 336 + $stateRejectSlots * $rejectSize                 # Reject 之后第一个字段 CtrlState 的偏移（9040）
$stateSize = $stTail + 160                                      # HRX_DIAG_STATE_SIZE（128 个槽时 9200 字节）
# 字段偏移（字节）
$stOff = @{ Version = 0; Size = 4; WindowBase = 8; VerA = 16; VerB = 20; VerC = 24; VerD = 28;
            ResourceStatus = 32; WindowLength = 36; DmaIndex = 40; FiveVIndex = 44; DeviceStarted = 48;
            BlockCount = 52; MappedCount = 56; SwitchesRead = 60; HdmiRxEnable = 64; EdidProfile = 68;
            RejectUsed = 72; RejectOverflow = 76; Blocks = 80; Reject = 336;
            CtrlState = $stTail; SnapshotValid = $stTail + 4; SnapshotReadMask = $stTail + 8;
            PowerCheckItem = $stTail + 12; PowerCheckReg = $stTail + 16; PowerCheckBit = $stTail + 20;
            PowerCheckValue = $stTail + 24; AccessCheckItem = $stTail + 28; AccessCheckReg = $stTail + 32;
            AccessCheckBit = $stTail + 36; AccessCheckValue = $stTail + 40; Snapshot = $stTail + 44 }
$blockSize = 32;   $blockNameW = 12                             # HRX_DIAG_BLOCK：Name@0、PhysicalBase@16、Length@24、Mapped@28
$logVersion = 1;   $logSize = 24                                # HRX_DIAG_LOG：Version@0、Size@4、NextPos@8、Lines@16、Dropped@20
$powerVersion = 1; $powerSize = 28                              # HRX_DIAG_POWER：Version@0、Size@4、Result@8、
                                                                #   FailedNum@12、FailedOffset@16、Expected@20、Read@24
$probeVersion = 1; $probeSize = 428                             # HRX_DIAG_PROBE：Version@0、Size@4、Result@8、
                                                                #   Snap[3]@12（每份 124：Valid@0、ReadMask@4、Value@8）、Probe[11]@384
$edidVersion = 2;  $edidSize = 280                              # HRX_DIAG_EDID v2：Version@0、Size@4、Result@8、
                                                                #   Profile@12、BadOffset@16、Data[256]@20、Variant@276
$edidVariantOff = 276                                           # 最近一次写入的变体（0 = EdidProfile，1～5 = 变体）
$edidBadNone = 0xFFFFFFFFu                                      # HRX_DIAG_EDID_BAD_NONE：回读一致
$edidVariants = @('default profile', '720p', 'no YCbCr', 'no CTA (DVI, no audio)', 'SAD 44.1 kHz only', 'QS 0')
$hpdVersion = 1;   $hpdSize = 16                                # HRX_DIAG_HPD：Version@0、Size@4、Result@8、Level@12
$fivevVersion = 2; $fivevSize = 68                              # HRX_DIAG_FIVEV：Version@0、Size@4、Present@8、Valid@12、
                                                                #   Sample[10]@16、IrqCount@56、Polling@60、Result@64
$signalVersion = 2; $signalSize = 536                           # HRX_DIAG_SIGNAL v2：Version@0、Size@4、Result@8、Managed@12、
                                                                #   Fresh@16、State@20、FailCount@24、LastReason@28、StateMs@32、
                                                                #   Signal@40（120）、Raw@160（120）、Lock@280（16）、Source@296（124）、
                                                                #   Xchk@420（104）、Unsupported@524、TmdsZeroMs@528
$signalV1Size = 224                                             # 版本 1（旧驱动）：Signal@40（112）、Raw@152（56）、Lock@208，没有尾部
$frameVersion = 3;  $frameSize = 616                            # HRX_DIAG_FRAME v3：Version@0、Size@4、Result@8、Mode@12、
                                                                #   布局@16..48（宽@16、高@20、存储格式@24、Y 行距@28、UV 偏移@32、
                                                                #   UV 行距@36、UV 行数@40、缓冲字节@44、块数@48）、
                                                                #   FrameSequence@56、FrameIsrTime@64、FilePath@72（128 个 16 位
                                                                #   单元）、行标志与 DMA 空闲计数@328/336、七个环计数@344..392、
                                                                #   转换耗时@400/404、六个寄存器读回@408..428、缓存/等待/调度耗时与
                                                                #   采样帧数@432..456、三组五档直方图@460/480/500、
                                                                #   画面判读@520..604（毒值六项@520..548、覆盖率@552、行差@556、
                                                                #   行偏移@560、越界@564、网格哈希@568、两块比较@572..580、
                                                                #   第二块序号与时刻@584/592、转换字节@600）
# FRAME 的字段偏移（与 hdmirx\hrx_diag.h 的 HRX_DIAG_FRAME、主机单测的 diag layout 节同一套）。
$frOff = @{ Version = 0; Size = 4; Result = 8; Mode = 12; Width = 16; Height = 20; StoreFormat = 24;
            YStride = 28; UvOffset = 32; UvStride = 36; UvRows = 40; BufferBytes = 44; Blocks = 48;
            FrameSequence = 56; FrameIsrTime = 64; FilePath = 72; LineFlagCount = 328; DmaIdleCount = 336;
            Dropped = 344; Overwrite = 352; FifoOverflow = 360; FifoUnderflow = 368; BusError = 376;
            LockLost = 384; CompletedFrames = 392; ConvAvgUs = 400; ConvMaxUs = 404;
            DmaConfig1 = 408; DmaConfig4 = 412; DmaConfig6 = 416; DmaConfig7 = 420;
            DmaStatus1 = 424; DmaStatus10 = 428; CacheAvgUs = 432; CacheMaxUs = 436;
            WaitAvgUs = 440; WaitMaxUs = 444; SchedAvgUs = 448; SchedMaxUs = 452;
            StageSamples = 456; ConvHist = 460; CacheHist = 480; WaitHist = 500;
            PoisonBytes = 520; PoisonRowsChecked = 524; PoisonY0 = 528; PoisonYMid = 532; PoisonYLast = 536;
            PoisonU0 = 540; PoisonUMid = 544; PoisonULast = 548; CoveragePermille = 552; RowDiffPermille = 556;
            RowOffset = 560; RangeOutPermille = 564; GridHash = 568; CompareMoving = 572;
            CompareDiffPermille = 576; CompareFiles = 580; NextSequence = 584; NextIsrTime = 592;
            CompareBytes = 600; ChromaStandard = 604; QuantRange = 608 }
$framePathUnits = 128                                           # FilePath 字段的 16 位单元数（hrx_diag.h 的 HRX_DIAG_FRAME_PATH_WCHARS，字段占 72..327）
# 存储格式码（DMA_CONFIG1 [15:12]）的名字。
$frameStores = @{ 0 = 'BGR24 (RGB)'; 2 = 'NV12 (4:2:0)'; 4 = 'NV16 (4:2:2)'; 6 = 'NV24 (4:4:4)' }
# SIGNAL 出参里的三个子结构与 hdmirx\hrx_calc.h 的 HRX_SIGNAL、HRX_SIGNAL_RAW、HRX_LOCK_CONDITION 同布局；
# $siOff 是 Signal 之前的头字段偏移。
$siOff = @{ Result = 8; Managed = 12; Fresh = 16; State = 20; FailCount = 24; LastReason = 28; StateMs = 32 }
$siSig = 40;   $siRaw = 160;   $siLock = 280;   $siSource = 296;   $siXchk = 420;   $siUnsupported = 524;   $siTmdsZeroMs = 528
$siRawV1 = 152; $siLockV1 = 208
# 不支持的原因码（hrx_calc.h 的 HRX_UNSUPPORTED_* 与 HrxUnsupportedName，下标就是取值）。
$sigUnsupported = @('none', 'width', 'height', 'pixel_clock', 'size_parity', 'bit_depth', 'color_format', 'eotf',
                    'colorimetry', 'locked')
# 信号源属性（HRX_SIGNAL_SOURCE，31 个 32 位字，字段次序同 hrx_calc.h）的字段名，Source 偏移加 4 × 下标即该字段。
$srcFields = @('AviState', 'AviVersion', 'AviLength', 'AviChecksum', 'AviY', 'AviC', 'AviEc', 'AviQ', 'AviVic',
               'AviYq', 'AviCn', 'AviPr', 'AudState', 'AudVersion', 'AudCodingType', 'AudChannels', 'AudSampleRate',
               'AudSampleSize', 'AudAllocation', 'DrmState', 'DrmVersion', 'DrmEotf', 'DrmMetadata', 'Hdcp14',
               'Hdcp2Selected', 'Hdcp2Decrypted', 'CedCh0', 'CedCh1', 'CedCh2', 'Scrambled', 'DescramblerSync')
$srcIfStates = @('absent', 'ok', 'not decoded (version or length not known)', 'BAD CHECKSUM')   # HRX_IF_*
$srcHdcp14 = @('off', 'authenticating', 'authenticated', 'authentication failed')               # HRX_HDCP14_*
# 交叉核对（HRX_SIG_XCHK：Mismatch@0、Mask@4、VicCheck@8、AudioNotPcm@12、Want[11]@16、Got[11]@60）的各项
# （hrx_calc.h 的 HRX_XCHK_*，下标即项号）与 VIC 核对的结论（HRX_VIC_CHECK_*）。
$xchkItems = @('avi.checksum', 'avi.y', 'vic.width', 'vic.height', 'vic.interlaced', 'vic.h_total', 'vic.v_total',
               'vic.pixel_clock_khz', 'audio_if.sample_rate', 'audio_if.channels', 'audio_if.coding_type')
$xchkVicChecks = @('done', 'not locked', 'no AVI (DVI or AVI not usable)', 'VIC 0', 'pixel repetition (not checked)',
                   'VIC not in the table')
$eotfNames = @('SDR', 'HDR gamma', 'PQ', 'HLG')                                                   # HRX_EOTF_*
# 状态机状态与未锁定原因（hrx_calc.h 的 HRX_SIG_STATE_* 与 HRX_SIG_REASON_*，下标就是取值）。
$sigStates  = @('IDLE', 'WAIT', 'LOCKED')
$sigReasons = @('none', 'lock conditions not all met', 'width out of range', 'height out of range',
                'h sync out of range', 'v sync out of range', 'h back porch out of range',
                'v back porch out of range', 'h front porch out of range', 'v front porch out of range',
                'lock timeout', 'no 5V', 'signal changed', 'timing check failed',
                'phy configuration failed')
# 原始读数的寄存器名与偏移（hrx_regs.h 的"接收控制器：锁定条件、时序与 AVI 信息帧"与"信号源属性的只读
# 寄存器"两节，顺序与 HRX_SIGNAL_RAW 的字段一致）。版本 1 的出参只有前 14 个。
$sigRawRegs = @(
  @{ o = 0x0150; n = 'MAINUNIT_STATUS' },
  @{ o = 0x4454; n = 'DMA_STATUS10' },
  @{ o = 0x007C; n = 'CMU_STATUS' },
  @{ o = 0x0084; n = 'CMU_TMDSQPCLK_FREQ' },
  @{ o = 0x4434; n = 'DMA_STATUS2' },
  @{ o = 0x4438; n = 'DMA_STATUS3' },
  @{ o = 0x443C; n = 'DMA_STATUS4' },
  @{ o = 0x4440; n = 'DMA_STATUS5' },
  @{ o = 0x4458; n = 'DMA_STATUS11' },
  @{ o = 0x027C; n = 'DEFRAMER_STATUS' },
  @{ o = 0x1200; n = 'PKTDEC_AVIIF_PH2_1' },
  @{ o = 0x1204; n = 'PKTDEC_AVIIF_PB3_0' },
  @{ o = 0x1208; n = 'PKTDEC_AVIIF_PB7_4' },
  @{ o = 0x058C; n = 'SCDC_REGBANK_STATUS1' },
  @{ o = 0x120C; n = 'PKTDEC_AVIIF_PB11_8' },
  @{ o = 0x1210; n = 'PKTDEC_AVIIF_PB15_12' },
  @{ o = 0x1214; n = 'PKTDEC_AVIIF_PB19_16' },
  @{ o = 0x1218; n = 'PKTDEC_AVIIF_PB23_20' },
  @{ o = 0x121C; n = 'PKTDEC_AVIIF_PB27_24' },
  @{ o = 0x1240; n = 'PKTDEC_AUDIF_PH2_1' },
  @{ o = 0x1244; n = 'PKTDEC_AUDIF_PB3_0' },
  @{ o = 0x1248; n = 'PKTDEC_AUDIF_PB7_4' },
  @{ o = 0x12A0; n = 'PKTDEC_DRMIF_PH2_1' },
  @{ o = 0x12A4; n = 'PKTDEC_DRMIF_PB3_0' },
  @{ o = 0x02B8; n = 'HDCP14_STATUS' },
  @{ o = 0x02F4; n = 'HDCP2_STATUS' },
  @{ o = 0x50D0; n = 'HDCP_INT_STATUS' },
  @{ o = 0x0770; n = 'CED_DYN_STATUS1' },
  @{ o = 0x0774; n = 'CED_DYN_STATUS2' },
  @{ o = 0x0218; n = 'DESCRAND_STATUS' }
)
$sigRawV1Count = 14
$edidWriteVersion = 2; $edidWriteSize = 280                     # EDID_WRITE 与 EDID 共用一个结构（v2 尾部是 Variant）
$ddcVersion = 2;   $ddcSize = 92                                # HRX_DIAG_DDC v2：Version@0、Size@4、Result@8、CtrlState@12、
                                                                #   HpdLevel@16、PinRead@20、CtrlRead@24、Pin[4]@28、Ctrl[10]@44、
                                                                #   SramStatusRead@84、SramStatus@88
$phyVersion = 1;   $phySize = 2608                              # HRX_DIAG_PHY：汇总 48 字节，Step[64]@48，每步 40 字节
$phyStepSize = 40
$phyBlocks = @('controller', 'pmu1', 'cru', 'pmu1cru', 'sys_grf', 'vo1_grf', 'bus_ioc', 'gpio2')
$phyKinds = @('UPDATE', 'WRITE', 'WRITE_NR', 'CLEAR', 'DELAY_US', 'POLL', 'PHY_WRITE', 'TMDS_RATIO')
$phyStepStates = @('ok', 'TIMEOUT', 'READBACK MISMATCH')
# DDC 读出的寄存器名，顺序与 hdmirx\hrx_diag.h 的 HrxDiagDdcPinOffsets、HrxDiagDdcCtrlOffsets 一致。
$ddcPinNames  = @('BUS_IOC 0x078', 'VCCIO3_5_IOC 0x13C', 'VCCIO3_5_IOC 0x078', 'VCCIO3_5_IOC 0x23C')
$ddcCtrlNames = @('GLOBAL_SWENABLE', 'PHY_CONFIG', 'I2C_SLAVE_CONFIG1', 'HDCP2_CONFIG', 'SCDC_CONFIG',
                  'SCDC_REGBANK_CONFIG0', 'DMA_CONFIG11', 'MAINUNIT_0_INT_STATUS', 'MAINUNIT_0_INT_MASK_N',
                  'SCDC_INT_STATUS')
$ddcCtrlOffsets = @(0x0024, 0x00C0, 0x0164, 0x02F0, 0x0580, 0x05C0, 0x4428, 0x5010, 0x5014, 0x50C0)
$ddcResetVersion = 1; $ddcResetSize = 104                    # HRX_DIAG_DDC_RESET：复位步骤与前后核对
$audioVersion = 1;   $audioSize = 96                         # HRX_DIAG_AUDIO：接收控制器音频的最近一次读数
# 字段偏移（字节）：头三字段之后逐字段，与 hdmirx\hrx_diag.h 的 HRX_DIAG_AUDIO 一致。
$auOff = @{ Version = 0; Size = 4; Result = 8; Valid = 12; SampleRate = 16; AcrN = 20; AcrCts = 24;
            TmdsHz = 28; AupllHz = 32; Clksel138Write = 36; Clksel138Read = 40;
            Clksel139Write = 44; Clksel139Read = 48; Clksel140Write = 52; Clksel140Read = 56;
            Clkgate61Write = 60; Clkgate61Read = 64; FifoLevel = 68; OvfCount = 72; UnfCount = 76;
            ResetCount = 80; Ppm = 84; TuneAgeMs = 88; AudioGeneration = 92 }
$readyVersion = 2;   $readySize = 808                        # HRX_DIAG_READY：就绪结论、最近一秒的交帧读数与驱动计数
$readyV1Size = 688                                           # 版本 1（旧驱动，没有尾部的代号与计数）：仍按前三行解码
# 字段偏移（字节），与 hdmirx\hrx_diag.h 的 HRX_DIAG_READY 一致；Text 是 640 字节、以 0 结尾的英文一行。
# Generation 起是版本 2 追加的尾部，Count 是驱动计数（HRX_SIG_COUNTERS，104 字节）。
$rdOff = @{ Version = 0; Size = 4; Result = 8; Code = 12; Video = 16; Audio = 20; RateCentiFps = 24;
            RateInput = 28; RateConvMaxUs = 32; RateDropped = 36; RateFifoOverflow = 40; RateAgeMs = 44;
            Text = 48; Generation = 688; AudioGeneration = 692; EventTotal = 696; DebugRemainingMs = 700; Count = 704 }
$readyTextBytes = 640
$readyRateNone = 0xFFFFFFFFu                                    # HRX_DIAG_READY_RATE_NONE
# 驱动计数 HRX_SIG_COUNTERS（hdmirx\hrx_calc.h）：前八个字段的 key（@0～@28，每个 4 字节），失锁按原因码分的 16 格
# 在 @40（下标是 HRX_SIG_REASON_*，最后一格收越界的原因码）。
$cntNames = @('fivev_rise', 'fivev_fall', 'hpd_assert', 'hpd_revoke', 'lock', 'lock_lost', 'lock_fail', 'phy_fail')
$cntLostBy = 40;  $cntReasonSlots = 16
# 原因码的 key（与上面 $sigReasons 同一组下标；第 15 格是越界的原因码）。
$sigReasonKeys = @('none', 'lock', 'width', 'height', 'hsync', 'vsync', 'hback', 'vback', 'hfront', 'vfront',
                   'timeout', 'no_5v', 'signal_changed', 'timing', 'phy', 'other')
$eventsVersion = 1;  $eventsSize = 2192                      # HRX_DIAG_EVENTS：驱动计数与最近 32 次状态转换
$evOff = @{ Result = 8; Count = 12; Total = 16; Generation = 20; Now = 24; AudioGeneration = 32; DebugRemainingMs = 36;
            Counters = 40; Item = 144 }
# 状态转换的一项 HRX_SIG_EVENT（64 字节）：字段偏移。Lock 的 bit0、bit1、bit2 依次是 TMDS 数据稳定、DMA 锁定、
# TMDS 时钟锁定；Flags 的 bit0 隔行、bit1 DVI。
$eventSize = 64;  $eventMax = 32
$eiOff = @{ Time = 0; Seq = 8; OldState = 12; NewState = 16; Reason = 20; Lock = 24; Width = 28; Height = 32; Flags = 36;
            CentiHz = 40; TmdsKhz = 44; Generation = 48; FiveV = 52; FailCount = 56 }
$debugVersion = 1;   $debugSize = 24                         # HRX_DIAG_DEBUG：调试开关的状态
$replugVersion = 1;  $replugSize = 64                        # HRX_DIAG_REPLUG：登记/执行 HPD 脉冲的读数
$dbOff = @{ Result = 8; Active = 12; RemainingMs = 16; Seconds = 20 }
$debugQuery = 0xFFFFFFFFu                                    # HRX_DEBUG_QUERY：只查询
$debugMaxSec = 600                                           # HRX_DEBUG_SECONDS_MAX
$logTailMax = 200                                            # dump 的日志环尾部行数

# POWER、PROBE 与其它改变状态的请求里常见的 NTSTATUS 名（驱动日志有每个失败的原因与读数）。
# 键是 0x+8 位十六进制的字符串（Get-StatusName 用同一格式查表；十六进制字面量在
# PowerShell 里会被当成 Int32，0x80000011 一类不能直接转 UInt32）。取值照 WDK shared\ntstatus.h：
# 旧版的 0xC00000A1 / 0xC0000045 / 0xC00002B1 是别的状态（WORKING_SET_QUOTA /
# INVALID_PAGE_PROTECTION / DIRECTORY_SERVICE_REQUIRED），驱动从不返回它们。
$ntNames = @{
  '0x00000000' = 'STATUS_SUCCESS'
  '0x80000011' = 'STATUS_DEVICE_BUSY'
  '0xC000000D' = 'STATUS_INVALID_PARAMETER'
  '0xC0000022' = 'STATUS_ACCESS_DENIED'
  '0xC0000023' = 'STATUS_BUFFER_TOO_SMALL'
  '0xC000009A' = 'STATUS_INSUFFICIENT_RESOURCES'
  '0xC000009C' = 'STATUS_DEVICE_DATA_ERROR'
  '0xC00000A3' = 'STATUS_DEVICE_NOT_READY'
  '0xC00000B5' = 'STATUS_IO_TIMEOUT'   # replug 等就绪超时（诊断 handler 等完成事件的上限）
  '0xC0000120' = 'STATUS_CANCELLED'    # replug 等就绪时设备停止/进入 D3（退出事件打断等待）
  '0xC0000182' = 'STATUS_DEVICE_CONFIGURATION_ERROR'
  '0xC0000184' = 'STATUS_INVALID_DEVICE_STATE'
  '0xC0000185' = 'STATUS_IO_DEVICE_ERROR'
}

# 只读探测的 11 个偏移与寄存器名（hdmirx\hrx_diag.h 的 HrxProbeOffsets 同一张表，顺序一致；
# 名称见 controller\platform.md 的"只读探测的 11 个偏移"表）。
$probeRegs = @(
  @{ o = 0x00C0; n = 'PHY_CONFIG' },
  @{ o = 0x5030; n = 'MAINUNIT_2_INT_STATUS' },
  @{ o = 0x5034; n = 'MAINUNIT_2_INT_MASK_N' },
  @{ o = 0x5010; n = 'MAINUNIT_0_INT_STATUS' },
  @{ o = 0x5020; n = 'MAINUNIT_1_INT_STATUS' },
  @{ o = 0x5040; n = 'AVPUNIT_0_INT_STATUS' },
  @{ o = 0x5050; n = 'AVPUNIT_1_INT_STATUS' },
  @{ o = 0x5080; n = 'PKT_0_INT_STATUS' },
  @{ o = 0x50A0; n = 'PKT_2_INT_STATUS' },
  @{ o = 0x50C0; n = 'SCDC_INT_STATUS' },
  @{ o = 0x0580; n = 'SCDC_CONFIG' }
)

# ---- 快照（hdmirx\hrx_regs.h；与 hdmirx\hrx_calc.h 的 HrxSnapRegs 同一张表，顺序一致） -------------------------------
# 29 项的寄存器名与偏移（驱动侧的块下标在此不需要，掩码 bit i 对应表顺序）。
$snapRegs = @(
  'PMU1 0x150', 'PMU1 0x290',
  'CLKSEL_CON(128)', 'CLKSEL_CON(129)', 'CLKSEL_CON(138)', 'CLKSEL_CON(139)', 'CLKSEL_CON(140)', 'CLKSEL_CON(157)',
  'CLKGATE_CON(17)', 'CLKGATE_CON(59)', 'CLKGATE_CON(60)', 'CLKGATE_CON(61)', 'CLKGATE_CON(65)',
  'SOFTRST_CON(59)', 'SOFTRST_CON(60)', 'SOFTRST_CON(61)', 'SOFTRST_CON(65)',
  'PMU_CLKSEL_CON(15)', 'PMU_CLKGATE_CON(4)',
  'SYS_GRF 0x304', 'SYS_GRF 0x384',
  'VO1_GRF 0x004', 'VO1_GRF 0x008',
  'BUS_IOC 0x04C', 'BUS_IOC 0x078', 'BUS_IOC 0x07C', 'VCCIO3_5_IOC 0x124', 'VCCIO3_5_IOC 0x13C',
  'GPIO2 0x070'
)
# 接收控制器的状态名与"无寄存器"标记（hdmirx\hrx_calc.h 的 HRX_CTRL_STATE_*、HRX_SNAP_REG_NONE）。
$ctrlStates = @{ 0 = 'OFF'; 1 = 'IDLE'; 2 = 'WAIT'; 3 = 'LOCKED'; 4 = 'FAILED' }
$noneReg = 0xFFFFFFFFu
# 快照比较排除的项（与 hdmirx\hrx_diag.h 的 HrxDiagSnapCompareSkip 同一组下标）：
# SYS_GRF 0x384 与 GPIO2 0x070 是实时输入状态，上电序列不写它们，上电前后可以不同。
$snapCompareSkip = @(20, 28)

# ---- 快照解码（hdmirx\hrx_calc.h 的 HrxDecodeSnapshot 同一套位定义；母钟按文档取值） ------------------------------
# GPLL 1188 MHz、CPLL 1500 MHz、AUPLL 786.432 MHz、晶振 24 MHz（controller/design.md "快照"）。
$gpllHz = 1188000000; $cpllHz = 1500000000; $aupllHz = 786432000; $xtalHz = 24000000
$idxClksel128 = 2;  $idxClksel138 = 4;  $idxClksel139 = 5;  $idxClksel140 = 6;  $idxClksel157 = 7
$idxClkgate17 = 8;  $idxClkgate59 = 9;  $idxClkgate60 = 10; $idxClkgate61 = 11; $idxClkgate65 = 12
$idxPmuClksel15 = 17; $idxPmuClkgate4 = 18
$idxBusIoc04c = 23; $idxBusIoc078 = 24; $idxBusIoc07c = 25; $idxVccio35_13c = 27; $idxGpio2_070 = 28

# 半分频的频率（除数 = 码×2+3，向上取整——与 HrxHalfDivHz 同式）。
function Get-HalfDivHz([long]$parentHz, [int]$code) {
  $d = [long]$code * 2 + 3
  return [long](($parentHz * 2 + $d - 1) / $d)
}

# 门控与复位的位表：寄存器下标、位号、名字（名字与 external 文档的时钟名/复位名一致）。
$snapGates = @(
  @{ r = $idxClkgate17; b = 0;  n = 'pclk_gpio2' },
  @{ r = $idxClkgate59; b = 0;  n = 'aclk_hdcp1_root' },
  @{ r = $idxClkgate59; b = 1;  n = 'aclk_hdmirx_root' },
  @{ r = $idxClkgate59; b = 2;  n = 'hclk_vo1_root' },
  @{ r = $idxClkgate59; b = 4;  n = 'pclk_vo1_root' },
  @{ r = $idxClkgate59; b = 5;  n = 'pclk_vo1_s_root' },
  @{ r = $idxClkgate59; b = 9;  n = 'hclk_vo1' },
  @{ r = $idxClkgate59; b = 12; n = 'pclk_vo1grf' },
  @{ r = $idxClkgate60; b = 0;  n = 'hclk_i2s7_8ch' },
  @{ r = $idxClkgate60; b = 3;  n = 'mclk_i2s7_8ch_rx' },
  @{ r = $idxClkgate61; b = 9;  n = 'aclk_hdmirx' },
  @{ r = $idxClkgate61; b = 10; n = 'pclk_hdmirx' },
  @{ r = $idxClkgate61; b = 11; n = 'clk_hdmirx_ref' },
  @{ r = $idxClkgate61; b = 12; n = 'clk_hdmirx_aud_src' },
  @{ r = $idxClkgate61; b = 13; n = 'clk_hdmirx_aud_frac' },
  @{ r = $idxClkgate61; b = 14; n = 'clk_hdmirx_aud' },
  @{ r = $idxClkgate65; b = 8;  n = 'pclk_s_hdmirx' },
  @{ r = $idxClkgate65; b = 9;  n = 'clk_hdmitrx_refsrc' },
  @{ r = $idxPmuClkgate4; b = 11; n = 'clk_cr_para' }
)
$snapResets = @(
  @{ r = 13; b = 7;  n = 'biu' },
  @{ r = 15; b = 9;  n = 'axi' },
  @{ r = 15; b = 10; n = 'apb' },
  @{ r = 15; b = 11; n = 'ref' },
  @{ r = 16; b = 8;  n = 'p_s_hdmirx' }
)

# 判定结果的一句说明：通过或第一个不满足的项（寄存器名、位与读数）。
function Show-GateCheck([string]$Name, [uint32]$Item, [uint32]$Reg, [uint32]$Bit, [uint32]$Value) {
  if ($Item -eq 0) {
    Write-Output ('  {0,-15} pass' -f $Name)
    return
  }
  $detail = ''
  if ($Reg -ne $noneReg) {
    $regName = $(if ($Reg -lt $snapRegs.Count) { $snapRegs[$Reg] } else { "snapshot[$Reg]" })
    $detail = " ({0} bit {1} = 0x{2:X8})" -f $regName, $Bit, $Value
  }
  Write-Output ('  {0,-15} NOT met: item {1}{2}' -f $Name, $Item, $detail)
}

# 资源解析状态（hrx_calc.h 的 HRX_RES_*）与一句说明，与驱动 HrxResourceStatusText 同文
$resText = @{
  0  = 'ok'
  1  = 'no second interrupt, 5V by polling'
  2  = 'second interrupt without CM_RESOURCE_INTERRUPT_SECONDARY_INTERRUPT, 5V by polling'
  16 = 'memory descriptor count is not 1'
  17 = 'memory start is not 0xFDEE0000'
  18 = 'memory length is below 0x6000'
  19 = 'no interrupt'
}

# ---- 本机 API：cfgmgr32 枚举设备接口，CreateFileW + DeviceIoControl 发属性请求 ------------------------------------------------
$NativeDllVer = '1.0.47248.56350'
if (-not ('HrxDiag.Natives' -as [type])) {
  $dllLoaded = $false
  $dllReason = 'absent'
  $dllName = 'hrxdiag.native.dll'
  $dllCandidates = @(if (-not [string]::IsNullOrEmpty($env:GPUWIN_BOARD_TOOLS_DIR)) {
    Join-Path $env:GPUWIN_BOARD_TOOLS_DIR $dllName
  } elseif ($PSScriptRoot) {
    Join-Path $PSScriptRoot $dllName
    Join-Path $PSScriptRoot "lib\$dllName"
  })
  foreach ($cand in $dllCandidates) {
    if (-not (Test-Path -LiteralPath $cand -PathType Leaf)) { continue }
    try {
      $gotVer = [System.Reflection.AssemblyName]::GetAssemblyName($cand).Version.ToString()
      if ($gotVer -eq $NativeDllVer) {
        $null = [System.Reflection.Assembly]::LoadFrom($cand)
        if (('HrxDiag.Natives' -as [type]) -and ('HrxConv' -as [type])) { $dllLoaded = $true; break }
        $dllReason = 'missing_type'
      } else {
        $dllReason = $gotVer
      }
    } catch {
      $dllReason = 'unreadable'
    }
  }
  if (-not $dllLoaded) {
    [Console]::Error.WriteLine(('ENV hrxdiag case=preload obj=assembly field=version want={0} got={1} ctx="dll={2},fallback=inline"' -f $NativeDllVer, $dllReason, $dllName))
    Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

namespace HrxDiag
{
    public static class Natives
    {
        // CM_GET_DEVICE_INTERFACE_LIST_PRESENT = 0：只列在场的接口；deviceId 为 NULL = 全部设备
        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        public static extern int CM_Get_Device_Interface_List_SizeW(out uint len, ref Guid interfaceClass, IntPtr deviceId, uint flags);
        [DllImport("cfgmgr32.dll", CharSet = CharSet.Unicode)]
        public static extern int CM_Get_Device_Interface_ListW(ref Guid interfaceClass, IntPtr deviceId, IntPtr buffer, uint len, uint flags);
        [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
        public static extern Microsoft.Win32.SafeHandles.SafeFileHandle CreateFileW(string name, uint access, uint share, IntPtr sa, uint disposition, uint flags, IntPtr template);
        [DllImport("kernel32.dll", SetLastError = true)]
        public static extern bool DeviceIoControl(Microsoft.Win32.SafeHandles.SafeFileHandle h, uint code, byte[] inBuf, int inLen, byte[] outBuf, int outLen, out int returned, IntPtr overlapped);
    }
}
'@
  }
}

# 找私有类别的第一个设备接口路径；没有回 $null
function Find-DevicePath {
  [uint32]$len = 0
  $cr = [HrxDiag.Natives]::CM_Get_Device_Interface_List_SizeW([ref]$len, [ref]$categoryGuid, [IntPtr]::Zero, 0)
  if ($cr -ne 0 -or $len -lt 2) { return $null }
  $buf = [Runtime.InteropServices.Marshal]::AllocHGlobal([int]$len * 2)
  try {
    $cr = [HrxDiag.Natives]::CM_Get_Device_Interface_ListW([ref]$categoryGuid, [IntPtr]::Zero, $buf, $len, 0)
    if ($cr -ne 0) { return $null }
    $list = [Runtime.InteropServices.Marshal]::PtrToStringUni($buf)
    $first = ($list -split "`0") | Where-Object { $_ -ne '' } | Select-Object -First 1
    return $first
  } finally {
    [Runtime.InteropServices.Marshal]::FreeHGlobal($buf)
  }
}

# 建属性请求的输入缓冲（所有属性都是 GET）。KSPROPERTY = GUID 16 + Id 4 + Flags 4 = 24 字节，
# 其后是属性专属输入：LOG 的是 8 字节起始位置，POWER、PROBE、EDID_WRITE 与 HPD 的是 4 字节参数。
# $Extra 为 $null 时没有专属输入。返回 byte[]（不是逐字节的对象数组）。
function New-KsPropertyRequest {
  param([uint32]$Id, [byte[]]$Extra, [uint32]$Flags = $ksPropGet)
  $extraLen = $(if ($null -ne $Extra) { $Extra.Length } else { 0 })
  if ($extraLen -gt 8) { throw "property-specific input longer than 8 bytes" }
  $in = New-Object byte[] (24 + $extraLen)
  $propsetGuid.ToByteArray().CopyTo($in, 0)
  [BitConverter]::GetBytes($Id).CopyTo($in, 16)
  [BitConverter]::GetBytes($Flags).CopyTo($in, 20)
  if ($extraLen -gt 0) { $Extra.CopyTo($in, 24) }
  return ,$in      # 逗号防止管道把 byte[] 拆成单个字节
}

# 打开设备接口。GENERIC_READ | GENERIC_WRITE 在 PowerShell 7 里要写 u 后缀：0xC0000000 会被解析成
# Int32 的 -1073741824，绑定到 uint 参数时转换失败。
function Open-HrxDevice([string]$Path) {
  $h = [HrxDiag.Natives]::CreateFileW($Path, 0xC0000000u, 3, [IntPtr]::Zero, 3, 0, [IntPtr]::Zero)
  if ($h.IsInvalid) {
    throw "cannot open $Path (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
  }
  return $h
}

# 发一次属性请求，回一个对象：Bytes = 出参缓冲，Returned = 驱动写的字节数。以对象返回而不是
# ,($out, $returned) —— 后者整体是一个 Object[]，调用方取 $out 时拿到的是数组本身，不是 byte[]。
function Send-KsProperty {
  param([uint32]$Id, [byte[]]$Extra, [int]$OutLen, [uint32]$Flags = $ksPropGet)
  $in = New-KsPropertyRequest $Id $Extra $Flags
  $out = New-Object byte[] $OutLen
  $h = Open-HrxDevice $script:devicePath
  try {
    $returned = 0
    $ok = [HrxDiag.Natives]::DeviceIoControl($h, $ioctlKsProperty, $in, $in.Length, $out, $out.Length, [ref]$returned, [IntPtr]::Zero)
    if (-not $ok) {
      throw "property request failed (Win32 error $([Runtime.InteropServices.Marshal]::GetLastWin32Error()))"
    }
    return [pscustomobject]@{ Bytes = $out; Returned = $returned }
  } finally {
    $h.Dispose()
  }
}

function Show-Help {
  Write-Output 'usage: pwsh -NoProfile -File hrxdiag.ps1 <command> [args] [switch]'
  Write-Output 'commands:'
  Write-Output '  state             driver version, resources, snapshot with decoded clocks/gates/pins, gate'
  Write-Output '                    checks (property STATE); also takes a live 5V sample (property FIVEV)'
  Write-Output '  log [-Follow]     print the log ring; -Follow keeps following new lines (property LOG)'
  Write-Output '  power on|off      power the receiver controller on / off (property POWER, administrator)'
  Write-Output '  probe <0|1> [n]   power on, then off immediately (mode 0) or read the 11 read-only'
  Write-Output '                    probe registers in between (mode 1); n runs, default 1 (property PROBE, administrator)'
  Write-Output '  edid write [p]    build and write the EDID of profile p (0 or 1, default 0) and verify the'
  Write-Output '                    256-byte readback (property EDID_WRITE, administrator; requires power on)'
  Write-Output '  edid read         read the 256 EDID bytes back and decode them (property EDID, administrator)'
  Write-Output '  hpd on|off        assert / revoke HPD (property HPD, administrator; asserting requires the'
  Write-Output '                    EDID written and waits out the 143 ms since the last revoke)'
  Write-Output '  replug <ms> [v]   run one HPD pulse on the signal thread: write EDID variant v (0 = EdidProfile,'
  Write-Output '                    1 = 720p, 2 = no YCbCr, 3 = no CTA, 4 = 44.1 kHz only, 5 = QS 0), keep the'
  Write-Output '                    line low at least 143 ms (default 200), assert and report the times (REPLUG)'
  Write-Output '  5v                sample GPIO2_B7 ten times and debounce (property FIVEV; reports the GPIO'
  Write-Output '                    interrupt count and whether 5V is polled)'
  Write-Output '  signal            state machine state, signal description (timing and color format), the three'
  Write-Output '                    lock conditions and the raw reads (property SIGNAL, read only; with the switch 0'
  Write-Output '                    this request reads the controller once; exit 0 when locked, 2 when not locked)'
  Write-Output '  ready             the driver verdict line, the last-second delivery line and the line'
  Write-Output '                    readycode code=<n> video=<n> audio=<n> rate_age_ms=<n|-> (property READY, read only,'
  Write-Output '                    no hardware access; exit 0 when ready, 2 when not ready); state and signal end'
  Write-Output '                    with the same three lines; a version 2 driver adds the line counters gen=<n>'
  Write-Output '                    audio_gen=<n> events=<n> debug_ms=<n> fivev_rise=<n> ... lost_by=<reason:n,...|->'
  Write-Output '  events            the counters line and the last 32 state transitions, one line each: event seq= time='
  Write-Output '                    age_ms= from= to= reason= code= lock= fivev= fail= gen= mode= tmds_khz= link='
  Write-Output '                    (property EVENTS, read only, no hardware access)'
  Write-Output '  debug [on <s>|off] the runtime debug switch (property DEBUG): no argument queries it; on opens it for'
  Write-Output '                    1..600 s (default 10) and it closes by itself; off closes it (on/off: administrator).'
  Write-Output '                    No registry write, no device restart. While on, the driver log gets D lines:'
  Write-Output '                    signal.dump raw/avi, pin.dump stages, audio.dump level'
  Write-Output '  dump              state, signal, ready, 5v, ddc, frame stats, audio, events and the last 200 lines of'
  Write-Output '                    the log ring, each as dump: <part> begin ... dump: <part> end exit=<n> (read only)'
  Write-Output '  audio             the latest audio readings of the receiver controller: valid, sample rate,'
  Write-Output '                    ACR N/CTS, TMDS and AUPLL frequencies, the last written/read values of the'
  Write-Output '                    four CLK_HDMIRX_AUD registers, FIFO level, overflow/underflow/reset counts,'
  Write-Output '                    the current ppm and the audio generation (property AUDIO, read only, no'
  Write-Output '                    hardware access; exit 0 when valid, 2 when invalid)'
  Write-Output '  ddc               DDC pin config (mux, pull, drive, Schmitt; any state) and the 10 receiver'
  Write-Output '                    registers of the DDC slave (requires power on), decoded (property DDC, read only)'
  Write-Output '  ddc reset         reset only the receiver controller, restore DDC and print before/after line'
  Write-Output '                    samples, EDID comparison and restored registers (DDC_RESET, administrator)'
  Write-Output '  phy               run submodule + PHY configuration once after a 5V debounce and print every step'
  Write-Output '                    (property PHY, administrator; requires power on)'
  Write-Output '  frame [stats]     stats prints the ring counters, stage timing histograms and the buffer pool'
  Write-Output '                    layout (FRAME mode 0, read only); without it one frame is exported (mode 1,'
  Write-Output '                    administrator): the driver writes the whole buffer to'
  Write-Output '                    C:\rock5t\hdmirx\frames\frame-<seq>.bin and this tool converts it to the'
  Write-Output '                    same-named .bmp (BGR24 as 24-bit bottom-up, NV12/NV16/NV24 as an 8-bit'
  Write-Output '                    grayscale of the Y plane)'
  Write-Output '  frame compare     export two consecutive raw frames and, for the first one, the NV12, YUY2 and'
  Write-Output '                    RGB32 conversions the driver makes with the same hrx_conv.c (mode 2,'
  Write-Output '                    administrator). Prints the picture readings (poison rows, coverage, row'
  Write-Output '                    difference and offset, out-of-range share, 16x9 grid hash, two-frame'
  Write-Output '                    freshness) and re-computes the conversions here, comparing every byte; a'
  Write-Output '                    moving picture is SKIP (exit 3), a mismatch is ERR (exit 1)'
  Write-Output 'exit codes: 0 ok, 1 usage error or request failed,'
  Write-Output '            2 signal not locked (property SIGNAL), audio invalid (property AUDIO) or not ready (property READY),'
  Write-Output '            3 device not found'
}

# 结果的一句说明：NTSTATUS 名，未知值留空（驱动日志有原因）。
function Get-StatusName([uint32]$Status) {
  $key = '0x{0:X8}' -f $Status
  if ($ntNames.ContainsKey($key)) { return $ntNames[$key] }
  return ''
}

# ---- 解码：每个属性一个函数，只打印不返回值（函数内的输出会进调用方的管道，不能与状态值混在一起） ----
# 结构版本与大小的核对在主流程做，不符时以 1 退出。

# 打印 state 的出参：资源与映射、快照与两项判定（含解码）、拒绝原因计数。
# 入参 $Out 是属性请求的原始出参（PowerShell 变量名不分大小写，函数体内沿用 $out）。
# $LiveFivev 是主流程另取的 FIVEV 出参（与 `hrxdiag 5v` 同一条读路径），为 $null 表示没取到。
function Show-State([byte[]]$Out, [byte[]]$LiveFivev) {
  $ver = [BitConverter]::ToUInt32($out, $stOff.Version)   # 仅打印用；版本与大小的核对在主流程
  $size = [BitConverter]::ToUInt32($out, $stOff.Size)
  $winBase = [BitConverter]::ToUInt64($out, $stOff.WindowBase)
  $winLen = [BitConverter]::ToUInt32($out, $stOff.WindowLength)
  $resStatus = [BitConverter]::ToUInt32($out, $stOff.ResourceStatus)
  $dma = [BitConverter]::ToInt32($out, $stOff.DmaIndex)
  $fivev = [BitConverter]::ToInt32($out, $stOff.FiveVIndex)
  $started = [BitConverter]::ToUInt32($out, $stOff.DeviceStarted)
  $blockCount = [BitConverter]::ToUInt32($out, $stOff.BlockCount)
  $mappedCount = [BitConverter]::ToUInt32($out, $stOff.MappedCount)
  $switchesRead = [BitConverter]::ToUInt32($out, $stOff.SwitchesRead)
  $rejectUsed = [BitConverter]::ToUInt32($out, $stOff.RejectUsed)
  $rejectOverflow = [BitConverter]::ToUInt32($out, $stOff.RejectOverflow)
  $resName = if ($resText.ContainsKey([int]$resStatus)) { $resText[[int]$resStatus] } else { 'unknown status' }
  Write-Output ('hrxdiag state')
  Write-Output ('  driver version  {0}.{1}.{2}.{3} (structure v{4}, {5} bytes)' -f `
    [BitConverter]::ToUInt32($out, $stOff.VerA), [BitConverter]::ToUInt32($out, $stOff.VerB), `
    [BitConverter]::ToUInt32($out, $stOff.VerC), [BitConverter]::ToUInt32($out, $stOff.VerD), $ver, $size)
  Write-Output ('  device started  {0}' -f $(if ($started -ne 0) { 'yes' } else { 'no' }))
  Write-Output ('  resource        status {0} ({1}): window 0x{2:X}+0x{3:X}, dma descriptor {4}, 5V descriptor {5}' -f `
    $resStatus, $resName, $winBase, $winLen, $dma, $fivev)
  Write-Output ('  blocks          {0} of {1} mapped' -f $mappedCount, $blockCount)
  for ($i = 0; $i -lt $blockCount; $i++) {
    $b = $stOff.Blocks + $i * $blockSize
    $name = [Text.Encoding]::ASCII.GetString($out, $b, $blockNameW).TrimEnd([char]0)
    $base = [BitConverter]::ToUInt64($out, $b + 16)
    $blen = [BitConverter]::ToUInt32($out, $b + 24)
    $mapped = [BitConverter]::ToUInt32($out, $b + 28)
    Write-Output ('    {0,-12}  0x{1:X}+0x{2:X}  {3}' -f $name, $base, $blen, $(if ($mapped -ne 0) { 'mapped' } else { 'NOT mapped' }))
  }
  if ($switchesRead -ne 0) {
    Write-Output ('  switches        HdmiRxEnable = {0}, EdidProfile = {1}' -f `
      [BitConverter]::ToUInt32($out, $stOff.HdmiRxEnable), [BitConverter]::ToUInt32($out, $stOff.EdidProfile))
  } else {
    Write-Output '  switches        not read (the registry key could not be opened)'
  }

  # ---- 快照与两项判定（hdmirx\hrx_calc.h 的 HrxCheckPowerReady / HrxCheckAccessReady / HrxDecodeSnapshot）----
  $ctrlState = [BitConverter]::ToUInt32($out, $stOff.CtrlState)
  $snapValid = [BitConverter]::ToUInt32($out, $stOff.SnapshotValid)
  $snapMask = [BitConverter]::ToUInt32($out, $stOff.SnapshotReadMask)
  $ctrlName = if ($ctrlStates.ContainsKey([int]$ctrlState)) { $ctrlStates[[int]$ctrlState] } else { "state $ctrlState" }
  Write-Output ('  control state   {0} ({1})' -f $ctrlName, $ctrlState)
  $readCount = 0; for ($m = $snapMask; $m -ne 0; $m = $m -band ($m - 1)) { $readCount++ }
  Write-Output ('  snapshot        {0}, {1} of {2} read (mask 0x{3:x8})' -f `
    $(if ($snapValid -ne 0) { 'valid' } else { 'INVALID' }), $readCount, $snapRegs.Count, $snapMask)
  Show-GateCheck 'power check' `
    ([BitConverter]::ToUInt32($out, $stOff.PowerCheckItem)) ([BitConverter]::ToUInt32($out, $stOff.PowerCheckReg)) `
    ([BitConverter]::ToUInt32($out, $stOff.PowerCheckBit)) ([BitConverter]::ToUInt32($out, $stOff.PowerCheckValue))
  Show-GateCheck 'access check' `
    ([BitConverter]::ToUInt32($out, $stOff.AccessCheckItem)) ([BitConverter]::ToUInt32($out, $stOff.AccessCheckReg)) `
    ([BitConverter]::ToUInt32($out, $stOff.AccessCheckBit)) ([BitConverter]::ToUInt32($out, $stOff.AccessCheckValue))

  # 29 个读数（未读的项写 unread；寄存器名与驱动 hrx_calc.h 的 HrxSnapRegs 同一张表）。
  $snap = New-Object uint32[] $snapRegs.Count
  for ($i = 0; $i -lt $snapRegs.Count; $i++) {
    $snap[$i] = [BitConverter]::ToUInt32($out, $stOff.Snapshot + 4 * $i)
  }
  Write-Output '  snapshot regs'
  for ($i = 0; $i -lt $snapRegs.Count; $i++) {
    if (($snapMask -shr $i) -band 1) {
      Write-Output ('    {0,-20} = 0x{1:X8}' -f $snapRegs[$i], $snap[$i])
    } else {
      Write-Output ('    {0,-20} = unread' -f $snapRegs[$i])
    }
  }
  Write-Output '  decode'
  $read = { param([int]$i) (($snapMask -shr $i) -band 1) -ne 0 }
  $bit = { param([uint32]$v, [int]$b) (($v -shr $b) -band 1) }
  # PD_VO1（PMU1 0x150 bit3、0x290 bit18）
  if ((& $read 0) -and (& $read 1)) {
    $req = & $bit $snap[0] 3; $on = & $bit $snap[1] 18
    Write-Output ('    {0,-20} request {1}, powered {2}' -f 'pd_vo1', `
      $(if ($req -eq 0) { 'on' } else { 'off' }), $(if ($on -ne 0) { 'yes' } else { 'no' }))
  }
  # aclk_hdmirx_root 与 aclk_hdcp1_root（CLKSEL_CON(128)）
  if (& $read $idxClksel128) {
    $v = $snap[$idxClksel128]
    $aSrc = & $bit $v 12; $aDiv = (($v -shr 7) -band 0x1F) + 1
    $aHz = $(if ($aSrc -ne 0) { $cpllHz } else { $gpllHz }) / $aDiv
    Write-Output ('    {0,-20} {1} / {2} = {3:N6} MHz' -f 'aclk_hdmirx_root', `
      $(if ($aSrc -ne 0) { 'CPLL' } else { 'GPLL' }), $aDiv, ($aHz / 1000000))
    $hSrc = ($v -shr 5) -band 3; $hDiv = ($v -band 0x1F) + 1
    $hSrcName = switch ($hSrc) { 0 { 'GPLL' } 1 { 'CPLL' } 2 { 'clk_hdmitrx_refsrc' } default { "src $hSrc" } }
    $hHz = if ($hSrc -eq 2 -and (& $read $idxClksel157)) {
      $rCode = ($snap[$idxClksel157] -shr 2) -band 0x1F
      (Get-HalfDivHz $(if (& $bit $snap[$idxClksel157] 7) { $cpllHz } else { $gpllHz }) $rCode) / $hDiv
    } elseif ($hSrc -eq 0) { $gpllHz / $hDiv } elseif ($hSrc -eq 1) { $cpllHz / $hDiv } else { 0 }
    Write-Output ('    {0,-20} {1} / {2} = {3:N6} MHz' -f 'aclk_hdcp1_root', $hSrcName, $hDiv, ($hHz / 1000000))
  }
  # clk_hdmitrx_refsrc（CLKSEL_CON(157)：bit7 选 GPLL/CPLL，[6:2] 半分频，除数 = 码×2+3）
  if (& $read $idxClksel157) {
    $v = $snap[$idxClksel157]
    $rCode = ($v -shr 2) -band 0x1F
    $rHz = Get-HalfDivHz $(if (& $bit $v 7) { $cpllHz } else { $gpllHz }) $rCode
    Write-Output ('    {0,-20} {1} half / (2*{2}+3) = {3:N6} MHz' -f 'clk_hdmitrx_refsrc', `
      $(if (& $bit $v 7) { 'CPLL' } else { 'GPLL' }), $rCode, ($rHz / 1000000))
  }
  # CLK_HDMIRX_AUD（0x528 源与分频、0x52C 小数分频、0x530 选择）
  if (& $read $idxClksel138) {
    $v = $snap[$idxClksel138]
    $audSrc = & $bit $v 8; $audDiv = ($v -band 0xFF) + 1
    $srcHz = $(if ($audSrc -ne 0) { $aupllHz } else { $gpllHz }) / $audDiv
    $fracTxt = ''
    $useHz = $srcHz
    if (& $read $idxClksel139) {
      $num = $snap[$idxClksel139] -shr 16; $den = $snap[$idxClksel139] -band 0xFFFF
      $fracTxt = ' (frac num 0x{0:x4} den 0x{1:x4}' -f $num, $den
      if ((& $read $idxClksel140) -and (& $bit $snap[$idxClksel140] 0)) {
        $fracTxt += ', selected'
        if ($den -ne 0) { $useHz = [long]($srcHz * $num / $den) }
      } else {
        $fracTxt += ', not selected'
      }
      $fracTxt += ')'
    }
    Write-Output ('    {0,-20} {1} / {2} = {3:N6} MHz{4}' -f 'clk_hdmirx_aud', `
      $(if ($audSrc -ne 0) { 'AUPLL' } else { 'GPLL' }), $audDiv, ($useHz / 1000000), $fracTxt)
  }
  # CLK_CR_PARA（PMU_CLKSEL_CON(15)：[6:5] 选源，0 = 24 MHz 晶振）
  if (& $read $idxPmuClksel15) {
    $v = $snap[$idxPmuClksel15]
    $cSrc = ($v -shr 5) -band 3; $cDiv = ($v -band 0x1F) + 1
    $cHz = if ($cSrc -eq 0) { $xtalHz / $cDiv } else { 0 }
    $cMhz = if ($cSrc -eq 0) { '{0:N6} MHz' -f ($cHz / 1000000) } else { 'source not resolved (PPLL/SPLL)' }
    Write-Output ('    {0,-20} {1} / {2} = {3}' -f 'clk_cr_para', `
      $(if ($cSrc -eq 0) { 'crystal' } else { "src $cSrc" }), $cDiv, $cMhz)
  }
  # 门控与复位（1 = 关 / 有效；列出未打开的，全开时写 all open / all released）
  $closed = @($snapGates | Where-Object { (& $read $_.r) -and ((& $bit $snap[$_.r] $_.b) -ne 0) } | ForEach-Object { $_.n })
  Write-Output ('    {0,-20} {1}' -f 'gates', $(if ($closed.Count -eq 0) { 'all open' } else { ($closed -join ', ') + ' CLOSED' }))
  $asserted = @($snapResets | Where-Object { (& $read $_.r) -and ((& $bit $snap[$_.r] $_.b) -ne 0) } | ForEach-Object { $_.n })
  Write-Output ('    {0,-20} {1}' -f 'resets', $(if ($asserted.Count -eq 0) { 'all released' } else { ($asserted -join ', ') + ' ASSERTED' }))
  # 四个脚（GPIO3_D1～D4 = CEC、SCL、SDA、HPD）的复用与上下拉，与 5V 检测脚
  if (& $read $idxBusIoc078) {
    $v78 = $snap[$idxBusIoc078]; $v7c = 0; $v13c = 0; $v4c = 0
    if (& $read $idxBusIoc07c) { $v7c = $snap[$idxBusIoc07c] }
    $pullTxt = 'pull n/a'
    if (& $read $idxVccio35_13c) {
      $v13c = $snap[$idxVccio35_13c]
      $pullTxt = 'pull {0}/{1}/{2}/{3}' -f (($v13c -shr 2) -band 3), (($v13c -shr 4) -band 3), (($v13c -shr 6) -band 3), (($v13c -shr 8) -band 3)
    }
    $muxB7 = ''
    if (& $read $idxBusIoc04c) {
      $v4c = $snap[$idxBusIoc04c]
      $muxB7 = '; gpio2_b7 mux {0}' -f (($v4c -shr 12) -band 0xF)
    }
    Write-Output ('    {0,-20} mux {1}/{2}/{3}/{4}, {5}{6}' -f 'pins', `
      (($v78 -shr 4) -band 0xF), (($v78 -shr 8) -band 0xF), (($v78 -shr 12) -band 0xF), ($v7c -band 0xF), $pullTxt, $muxB7)
  }
  # 5V 电平（GPIO2 0x070 bit15：0 = 有 5V）。快照里的这一项取自驱动最近一次快照（启动设备时
  # 或最近一次上电成功之后），下电与拔线都不更新它；这里同时打印另取的一次实时采样（属性
  # FIVEV，与 `hrxdiag 5v` 同一条读路径），不把旧快照当成当前电平。
  if (& $read $idxGpio2_070) {
    $fivev = & $bit $snap[$idxGpio2_070] 15
    $snapTxt = ('snapshot gpio2_b7 {0} ({1})' -f `
      $(if ($fivev -eq 0) { 'low' } else { 'high' }), $(if ($fivev -eq 0) { '5V present' } else { 'no 5V' }))
  } else {
    $snapTxt = 'snapshot unread (PCLK_GPIO2 gated off or CRU not read)'
  }
  if ($null -ne $LiveFivev -and $LiveFivev.Length -ge 68) {
    $liveValid = [BitConverter]::ToUInt32($LiveFivev, 12)
    $livePresent = [BitConverter]::ToUInt32($LiveFivev, 8)
    $liveResult = [BitConverter]::ToUInt32($LiveFivev, 64)
    $liveTxt = if ($liveValid -ne 0) {
      if ($livePresent -ne 0) { 'live 5V present' } else { 'live no 5V' }
    } else {
      ('live not read (result 0x{0:X8}; needs power on or PCLK_GPIO2 open)' -f $liveResult)
    }
  } elseif ($null -ne $LiveFivev) {
    $liveTxt = 'live not read (FIVEV response too short)'
  } else {
    $liveTxt = 'live not read (FIVEV request failed)'
  }
  Write-Output ('    {0,-20} {1}; {2}' -f '5v', $snapTxt, $liveTxt)

  # 原因槽数按驱动报的大小算出（版本与大小已在主流程核对，与 $stateRejectSlots 相同）
  $slots = [int](($size - 336 - 160) / $rejectSize)
  if ($rejectUsed -eq 0 -and $rejectOverflow -eq 0) {
    Write-Output ('  rejections      none ({0} slots)' -f $slots)
  } else {
    Write-Output ('  rejections      {0} of {1} slots used, {2} occurrence(s) not recorded (slot table full)' -f $rejectUsed, $slots, $rejectOverflow)
    for ($i = 0; $i -lt $rejectUsed; $i++) {
      $r = $stOff.Reject + $i * $rejectSize
      $reason = [Text.Encoding]::ASCII.GetString($out, $r, $rejectReasonW).TrimEnd([char]0)
      $count = [BitConverter]::ToUInt32($out, $r + $rejectReasonW)
      Write-Output ('    {0}  x{1}' -f $reason, $count)
    }
  }
}

# 结构版本与大小的核对：不符时返回一句说明，相符时返回空串。调用者用 Assert-HrxStruct
# 打印并以 1 退出。返回值只放一句话：核对写在 if 的条件里时，函数输出的多行会被当成非空
# 数组，`-not` 恒为假，版本与大小不符的响应就会被当成成功解码（开发板实测：SET 请求的
# 全 0 出参被当成成功）。
function Get-HrxStructError([byte[]]$Data, [uint32]$Version, [uint32]$Size) {
  $ver = [BitConverter]::ToUInt32($Data, 0)
  $got = [BitConverter]::ToUInt32($Data, 4)
  if ($ver -ne $Version -or $got -ne $Size) {
    return ('hrxdiag: structure version/size mismatch (driver v{0} size {1}, tool v{2} size {3}) - update hrxdiag.ps1 with hdmirx\hrx_diag.h' -f $ver, $got, $Version, $Size)
  }
  return ''
}

# 核对出参结构的版本与大小，不符时打印说明并以 1 退出。每个子命令在解码之前调用。
function Assert-HrxStruct([byte[]]$Data, [uint32]$Version, [uint32]$Size) {
  $err = Get-HrxStructError $Data $Version $Size
  if ($err -ne '') {
    Write-Output $err
    exit 1
  }
}

# 打印日志回包（HRX_DIAG_LOG + 之后的行文本）：丢行说明与文本原样输出。位置与行数由主流程读（-Follow 用）。
function Show-Log([byte[]]$Data, [int]$Returned) {
  $dropped = [BitConverter]::ToUInt32($Data, 20)
  if ($dropped -ne 0) {
    Write-Output ('hrxdiag: log: {0} byte(s) overwritten before they could be read' -f $dropped)
  }
  if ($Returned -gt $logSize) {
    [Console]::Out.Write([Text.Encoding]::ASCII.GetString($Data, $logSize, $Returned - $logSize))
  }
}

# 打印 POWER 的出参（HRX_DIAG_POWER，28 字节）：结果与失败步；结果非成功时以 1 退出。
function Show-Power([byte[]]$Data, [string]$Arg) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  Write-Output "hrxdiag power $Arg"
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  $failed = [BitConverter]::ToUInt32($Data, 12)
  if ($failed -ne 0) {
    # 失败步：块内偏移与期望值、读数（块名与原因在驱动日志，hdmirx: power 行）。
    $off = [BitConverter]::ToUInt32($Data, 16)
    $want = [BitConverter]::ToUInt32($Data, 20)
    $got = [BitConverter]::ToUInt32($Data, 24)
    Write-Output ('  failed step {0}: block offset 0x{1:X}, want 0x{2:X8}, read 0x{3:X8} (see the driver log)' -f $failed, $off, $want, $got)
  }
}

# 打印 PROBE 里的一份快照（有效位、掩码与读到的项数）。
function Show-ProbeSnap([byte[]]$Data, [int]$Base, [string]$Label) {
  $valid = [BitConverter]::ToUInt32($Data, $Base)
  $mask = [BitConverter]::ToUInt32($Data, $Base + 4)
  $readCount = 0
  for ($m = $mask; $m -ne 0; $m = $m -band ($m - 1)) { $readCount++ }
  Write-Output ('  {0,-22} {1}, {2} of {3} read (mask 0x{4:x8})' -f $Label, `
    $(if ($valid -ne 0) { 'valid' } else { 'INVALID' }), $readCount, $snapRegs.Count, $mask)
}

# 两份快照（HRX_DIAG_PROBE_SNAP：Valid@0、ReadMask@4、Value[29]@8，每份偏移 124）是否
# 相同：有效位、掩码与 29 个读数逐项比较，读数跳过 $snapCompareSkip 的项。快照里没有
# 逐项的"已读"区分，掩码相同即逐项可比。
function Test-SnapshotEqual([byte[]]$Data, [int]$BaseA, [int]$BaseB) {
  if ([BitConverter]::ToUInt32($Data, $BaseA) -ne [BitConverter]::ToUInt32($Data, $BaseB) -or
      [BitConverter]::ToUInt32($Data, $BaseA + 4) -ne [BitConverter]::ToUInt32($Data, $BaseB + 4)) { return $false }
  for ($i = 0; $i -lt $snapRegs.Count; $i++) {
    if ($snapCompareSkip -contains $i) { continue }
    if ([BitConverter]::ToUInt32($Data, $BaseA + 8 + 4 * $i) -ne [BitConverter]::ToUInt32($Data, $BaseB + 8 + 4 * $i)) { return $false }
  }
  return $true
}

# 快照比较排除的项名（只写名字，不写两次的取值：这两项是实时输入，比较不看它们的值）。
function Get-SnapshotSkipText {
  return (($snapCompareSkip | ForEach-Object { $snapRegs[$_] }) -join ' and ')
}

# 打印一次 PROBE 的出参（HRX_DIAG_PROBE，428 字节）并累计跨次的判据。$State 由主流程建：
# AnyFail = 有任一次失败；FirstReads = 第一次模式 1 的 11 个读数；SameReads = 各次读数是否相同。
function Show-ProbeRun([byte[]]$Data, [int]$Run, [int]$Total, [uint32]$Mode, [hashtable]$State) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output ('probe {0} of {1}, mode {2}: result 0x{3:X8}{4}' -f $Run, $Total, $Mode, $result, $suffix)
  if ($result -ne 0) { $State.AnyFail = $true }
  Show-ProbeSnap $Data 12 'before power on'
  Show-ProbeSnap $Data (12 + 124) 'after power on'
  Show-ProbeSnap $Data (12 + 2 * 124) 'at end'
  $reads = New-Object uint32[] $probeRegs.Count
  for ($i = 0; $i -lt $probeRegs.Count; $i++) {
    $reads[$i] = [BitConverter]::ToUInt32($Data, 384 + 4 * $i)
  }
  if ($Mode -eq 1) {
    Write-Output '  probe reads'
    for ($i = 0; $i -lt $probeRegs.Count; $i++) {
      Write-Output ('    {0,-24} 0x{1:X4} = 0x{2:X8}' -f $probeRegs[$i].n, $probeRegs[$i].o, $reads[$i])
    }
    if ($null -ne $State.FirstReads) {
      for ($i = 0; $i -lt $probeRegs.Count; $i++) {
        if ($reads[$i] -ne $State.FirstReads[$i]) { $State.SameReads = $false }
      }
    } else {
      $State.FirstReads = $reads
    }
  } elseif ($result -eq 0) {
    # 模式 0 的判据：下电后的快照与上电前相同（比较有效位、掩码与 29 个读数，读数跳过
    # SYS_GRF 0x384 与 GPIO2 0x070 这两项实时输入）。
    $eq = Test-SnapshotEqual $Data 12 (12 + 2 * 124)
    Write-Output ('  snapshot at end equals the one before power on ({0} excluded): {1}' -f `
      (Get-SnapshotSkipText), $(if ($eq) { 'yes' } else { 'NO' }))
  }
}

# 打印 EDID write 的结果（HRX_DIAG_EDID，280 字节，版本 2）：回读一致或第一个不符的偏移。
function Show-EdidWrite([byte[]]$Data, [int]$Profile) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $bad = [BitConverter]::ToUInt32($Data, 16)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output ('hrxdiag edid write {0}' -f $Profile)
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  if ($result -eq 0) {
    Write-Output '  readback: 256 bytes identical'
  } elseif ($bad -ne $edidBadNone) {
    Write-Output ('  first mismatch at byte {0} (HPD stays revoked; see the driver log)' -f $bad)
  } else {
    Write-Output '  the write did not run (HPD stays revoked; see the driver log)'
  }
}

# 打印 EDID read 的出参（HRX_DIAG_EDID，280 字节，版本 2）：结果、最近一次写入的档位与变体，以及回读的
# 256 字节与解码。驱动拒绝时（未上电、单飞闸被占、回读守卫不通过）Result 不是 0、Data 不填：
# 此时只打印结果，不打印字节（全 0 的字节会被当成数据）。
function Show-EdidRead([byte[]]$Data) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag edid read'
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  profile written before: {0}' -f [BitConverter]::ToUInt32($Data, 12))
  $variant = $(if ($Data.Length -gt ($edidVariantOff + 3)) { [BitConverter]::ToUInt32($Data, $edidVariantOff) } else { 0 })
  Write-Output ('  variant written before: {0} ({1})' -f $variant, $(if ($variant -lt $edidVariants.Count) { $edidVariants[$variant] } else { 'unknown' }))
  if ($result -ne 0) {
    Write-Output '  bytes not read (see the driver log)'
    return
  }
  Show-EdidRows $Data 20
  Show-EdidDecode $Data 20
  # 读出的 256 字节里不同取值的个数：1 表示每次读都拿到同一个字节（读位置没有前进或读数据没有
  # 更新），与读起点错开、个别字节不对区分开。与档位 EDID 的逐字节比较在驱动日志
  # 的 edid: check edid read 一行（hdmirx\hrx_hw.c 的 HrxHwEdidCheckLog）。
  $distinct = @($Data[20..275] | Sort-Object -Unique).Count
  if ($distinct -eq 1) {
    Write-Output ('  distinct values     : 1 (all 256 bytes read 0x{0:X2}; compare: driver log line "edid: check edid read")' -f $Data[20])
  } else {
    Write-Output ('  distinct values     : {0} (compare: driver log line "edid: check edid read")' -f $distinct)
  }
}

# 打印 HPD 的出参（HRX_DIAG_HPD，16 字节）：结果与操作后的电平。
function Show-Hpd([byte[]]$Data, [string]$Arg) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $level = [BitConverter]::ToUInt32($Data, 12)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output "hrxdiag hpd $Arg"
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  level {0}' -f $(if ($level -ne 0) { '1 (asserted)' } else { '0 (revoked)' }))
}

# 打印 replug 的出参（HRX_DIAG_REPLUG，64 字节）：一行 REPLUG 读数（机器判据用）与几行解释。
# 各时刻相对请求被接受的时刻（毫秒，0 = 未发生）：判"置位到就绪"直接用 ready_ms - assert_ms；
# 信号源没有反应时 lost_ms 为 0（切片判 SKIP 并写 source ignored），驱动没跟上时 ready_ms 为 0
# 或代号没有前进（切片判 FAIL）。
function Show-Replug([byte[]]$Data, [string]$Arg) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $variant = [BitConverter]::ToUInt32($Data, 12)
  $low = [BitConverter]::ToUInt32($Data, 16)
  $revoke = [BitConverter]::ToUInt32($Data, 20)
  $assert = [BitConverter]::ToUInt32($Data, 24)
  $lost = [BitConverter]::ToUInt32($Data, 28)
  $relock = [BitConverter]::ToUInt32($Data, 32)
  $ready = [BitConverter]::ToUInt32($Data, 36)
  $seq = [BitConverter]::ToUInt32($Data, 40)
  $gen = [BitConverter]::ToUInt32($Data, 44)
  $block0 = [BitConverter]::ToUInt32($Data, 48)
  $block1 = [BitConverter]::ToUInt32($Data, 52)
  $parse = [BitConverter]::ToUInt32($Data, 56)
  $profile = [BitConverter]::ToUInt32($Data, 60)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  $variantName = $(if ($variant -lt $edidVariants.Count) { $edidVariants[$variant] } else { 'unknown' })
  Write-Output ('hrxdiag replug {0}' -f $Arg)
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('REPLUG result=0x{0:X8} variant={1} low_ms={2} revoke_ms={3} assert_ms={4} lost_ms={5} relock_ms={6} ready_ms={7} sequence={8} generation={9} block0=0x{10:X2} block1=0x{11:X2} parse={12} profile={13} variant_name={14}' -f `
    $result, $variant, $low, $revoke, $assert, $lost, $relock, $ready, $seq, $gen, $block0, $block1,
    $(if ($parse -ne 0) { 'ok' } else { 'failed' }), $profile, $variantName)
  if ($result -eq 0 -and $assert -ne 0) {
    $readyText = $(if ($ready -ne 0 -and $ready -ge $assert) { "ready {0} ms after assert" -f ($ready - $assert) } else { 'not ready before the driver stopped waiting' })
    Write-Output ('  variant {0} ({1}), block sums 0x{2:X2}/0x{3:X2}, parse {4}, profile {5}' -f `
      $variant, $variantName, $block0, $block1, $(if ($parse -ne 0) { 'ok' } else { 'FAILED' }), $profile)
    Write-Output ('  revoke {0} ms, assert {1} ms, lost {2}, relock {3}, {4}' -f `
      $revoke, $assert, $(if ($lost -ne 0) { "$lost ms" } else { 'not seen (the source ignored HPD)' }),
      $(if ($relock -ne 0) { "$relock ms" } else { 'not seen' }), $readyText)
  }
}

# 打印 5V 采样的出参（HRX_DIAG_FIVEV，68 字节）：10 个采样、去抖结论、中断计数、是否轮询
# 与失败步骤的返回值（未上电、采样失败时不为 0）。
function Show-Fivev([byte[]]$Data) {
  $present = [BitConverter]::ToUInt32($Data, 8)
  $valid = [BitConverter]::ToUInt32($Data, 12)
  $samples = @()
  for ($i = 0; $i -lt 10; $i++) { $samples += [BitConverter]::ToUInt32($Data, 16 + 4 * $i) }
  $irq = [BitConverter]::ToUInt32($Data, 56)
  $polling = [BitConverter]::ToUInt32($Data, 60)
  $result = [BitConverter]::ToUInt32($Data, 64)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag 5v'
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  gpio2_b7 samples    : {0}' -f (($samples | ForEach-Object { $(if ($_ -eq 0) { 'L' } else { 'H' }) }) -join ' '))
  if ($valid -eq 0) {
    Write-Output '  debounce            : not read (not powered on, PCLK_GPIO2 gated off, or gpio2 not mapped)'
  } else {
    Write-Output ('  debounce            : {0}' -f $(if ($present -ne 0) { '5V present (7 or more samples low)' } else { 'no 5V (fewer than 7 samples low)' }))
  }
  Write-Output ('  gpio interrupt count: {0}' -f $irq)
  Write-Output ('  polling             : {0}' -f $(if ($polling -ne 0) { 'yes (no gpio interrupt)' } else { 'no (interrupt connected)' }))
}

# 打印 SIGNAL 的出参（HRX_DIAG_SIGNAL）：状态机状态、失败计数、一行摘要（是否锁定与时序、色彩格式）、
# 时序各字段、色彩格式各字段、三个锁定条件与原始读数。摘要的格式与驱动日志的 signal 行同一套字段。
# 版本 2（536 字节）另打印 EOTF 与 AVI 版本、信号源属性一行（格式同驱动日志的 "signal: source:" 一行）、
# 交叉核对（不一致的项各一行 {obj field want got}）与一行数值 signalcode（不支持的原因码、TMDS 时钟为 0 的
# 毫秒数、交叉核对的掩码与 VIC 核对的结论，tools\board\hrx-check.ps1 读它）；版本 1（224 字节，旧驱动）
# 只有前 14 个原始读数，没有这几行。结果非 0（未上电、闸被占、读数失败）时不解码读数。
function Show-Signal([byte[]]$Data) {
  $ver = [BitConverter]::ToUInt32($Data, 0)
  $rawOff = $(if ($ver -ge 2) { $siRaw } else { $siRawV1 })
  $lockOff = $(if ($ver -ge 2) { $siLock } else { $siLockV1 })
  $rawCount = $(if ($ver -ge 2) { $sigRawRegs.Count } else { $sigRawV1Count })
  $result = [BitConverter]::ToUInt32($Data, $siOff.Result)
  $managed = [BitConverter]::ToUInt32($Data, $siOff.Managed)
  $fresh = [BitConverter]::ToUInt32($Data, $siOff.Fresh)
  $state = [BitConverter]::ToUInt32($Data, $siOff.State)
  $fail = [BitConverter]::ToUInt32($Data, $siOff.FailCount)
  $reason = [BitConverter]::ToUInt32($Data, $siOff.LastReason)
  $stateMs = [BitConverter]::ToUInt32($Data, $siOff.StateMs)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag signal'
  Write-Output ('  result          : 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  managed         : {0}' -f $(if ($managed -ne 0) {
      'yes (HdmiRxEnable = 1, the signal thread keeps the state machine)' } else {
      'no (HdmiRxEnable = 0, there is no signal thread)' }))
  if ($managed -ne 0) {
    $stateName = if ($state -lt $sigStates.Count) { $sigStates[$state] } else { "state $state" }
    $reasonName = if ($reason -lt $sigReasons.Count) { $sigReasons[$reason] } else { "reason $reason" }
    Write-Output ('  state           : {0} ({1}), {2} ms in this state' -f $stateName, $state, $stateMs)
    Write-Output ('  failures        : {0} consecutive, last unlock reason: {1} ({2})' -f $fail, $reasonName, $reason)
    Write-Output '  source          : the last reading of the signal thread'
  } else {
    Write-Output '  state           : not tracked (the state machine does not run)'
    Write-Output '  failures        : not tracked (the state machine does not run)'
    Write-Output ('  source          : {0}' -f $(if ($fresh -ne 0) {
        'read and decoded by this request (the receiver controller is powered on)' } else {
        'no reading (see the result and the driver log)' }))
  }
  if ($result -ne 0) {
    Write-Output '  signal          : not read (see the result and the driver log)'
    return
  }

  # HRX_SIGNAL 的字段（偏移与 hdmirx\hrx_calc.h 的结构一致）。
  $sig = $siSig
  $locked = [BitConverter]::ToUInt32($Data, $sig + 0)
  $width = [BitConverter]::ToUInt32($Data, $sig + 4)
  $height = [BitConverter]::ToUInt32($Data, $sig + 8)
  $interlaced = [BitConverter]::ToUInt32($Data, $sig + 12)
  $htotal = [BitConverter]::ToUInt32($Data, $sig + 16)
  $vtotal = [BitConverter]::ToUInt32($Data, $sig + 20)
  $hsync = [BitConverter]::ToUInt32($Data, $sig + 24)
  $vsync = [BitConverter]::ToUInt32($Data, $sig + 28)
  $hfront = [BitConverter]::ToUInt32($Data, $sig + 32)
  $vfront = [BitConverter]::ToUInt32($Data, $sig + 36)
  $hback = [BitConverter]::ToUInt32($Data, $sig + 40)
  $vback = [BitConverter]::ToUInt32($Data, $sig + 44)
  $pixel = [BitConverter]::ToUInt64($Data, $sig + 48)
  $num = [BitConverter]::ToUInt64($Data, $sig + 56)
  $den = [BitConverter]::ToUInt64($Data, $sig + 64)
  $format = [BitConverter]::ToUInt32($Data, $sig + 72)
  $depth = [BitConverter]::ToUInt32($Data, $sig + 76)
  $range = [BitConverter]::ToUInt32($Data, $sig + 80)
  $chroma = [BitConverter]::ToUInt32($Data, $sig + 84)
  $vic = [BitConverter]::ToUInt32($Data, $sig + 88)
  $dvi = [BitConverter]::ToUInt32($Data, $sig + 92)
  $ratio = [BitConverter]::ToUInt32($Data, $sig + 96)
  $audioPresent = [BitConverter]::ToUInt32($Data, $sig + 100)
  $audioRate = [BitConverter]::ToUInt32($Data, $sig + 104)
  $generation = [BitConverter]::ToUInt32($Data, $sig + 108)
  $fmtName = switch ($format) { 1 { '4:2:2' } 2 { '4:4:4' } 3 { '4:2:0' } default { 'RGB' } }
  $rangeName = switch ($range) { 2 { 'full' } 1 { 'limited' } default { 'default' } }
  $chromaName = switch ($chroma) { 0 { 'BT.601' } 2 { 'BT.2020' } default { 'BT.709' } }
  $scan = $(if ($interlaced -ne 0) { 'i' } else { 'p' })
  $busName = $(if ($dvi -ne 0) { 'DVI' } else { 'HDMI' })
  # 帧率按百分之一赫兹取整，与驱动日志的 signal 行一致（PowerShell 的除法给浮点数，先取整再拆开）。
  $fps100 = 0
  if ($den -ne 0) { $fps100 = [int][math]::Floor(([double]$num * 100 + [double]$den / 2) / [double]$den) }
  $fpsWhole = [int][math]::Floor($fps100 / 100)
  $fpsFrac = $fps100 % 100
  if ($locked -ne 0) {
    Write-Output ('  signal: LOCKED {0}x{1}{2} {3}.{4:D2} Hz {5} {6}-bit {7} {8} {9}' -f `
      $width, $height, $scan, $fpsWhole, $fpsFrac, $fmtName, $depth, $rangeName, $chromaName, $busName)
  } elseif ($managed -ne 0) {
    $stateName = if ($state -lt $sigStates.Count) { $sigStates[$state] } else { "state $state" }
    $reasonName = if ($reason -lt $sigReasons.Count) { $sigReasons[$reason] } else { "reason $reason" }
    Write-Output ('  signal: {0} not locked (reason: {1})' -f $stateName, $reasonName)
  } else {
    Write-Output '  signal: IDLE not locked (the state machine does not run)'
  }
  Write-Output ('  frame rate      : {0}/{1} = {2}.{3:D2} Hz, pixel clock {4} Hz' -f `
    $num, $den, $fpsWhole, $fpsFrac, $pixel)
  Write-Output ('  timing          : {0}x{1}{2}, total {3}x{4}; sync h {5} v {6}, front h {7} v {8}, back h {9} v {10}' -f `
    $width, $height, $scan, $htotal, $vtotal, $hsync, $vsync, $hfront, $vfront, $hback, $vback)
  Write-Output ('  color           : {0} ({1}), {2}-bit, range {3}, {4}, VIC {5}, {6}, TMDS ratio {7}' -f `
    $fmtName, $format, $depth, $rangeName, $chromaName, $vic, $busName, $(if ($ratio -ne 0) { '1/40' } else { '1/1' }))
  Write-Output ('  audio           : present {0}, sample rate {1} Hz (the audio module fills these)' -f $audioPresent, $audioRate)
  Write-Output ('  generation      : {0}' -f $generation)
  if ($ver -ge 2) {
    $eotf = [BitConverter]::ToUInt32($Data, $sig + 112)
    $eotfName = $(if ($eotf -lt $eotfNames.Count) { $eotfNames[$eotf] } else { 'reserved' })
    Write-Output ('  hdr             : EOTF {0} ({1}), AVI version {2}' -f $eotfName, $eotf,
      [BitConverter]::ToUInt32($Data, $sig + 116))
  }

  # 三个锁定条件（HRX_LOCK_CONDITION 的四个字段）。
  $lk = $lockOff
  Write-Output ('  lock conditions : TMDS valid stable {0}, DMA lock {1}, TMDS clock locked {2}; all {3}' -f `
    [BitConverter]::ToUInt32($Data, $lk + 0), [BitConverter]::ToUInt32($Data, $lk + 4), `
    [BitConverter]::ToUInt32($Data, $lk + 8), [BitConverter]::ToUInt32($Data, $lk + 12))

  if ($ver -ge 2) { Show-SignalSource $Data }

  # 原始读数的寄存器（版本 2 为 30 个，版本 1 为 14 个）。
  Write-Output '  raw reads'
  for ($i = 0; $i -lt $rawCount; $i++) {
    Write-Output ('    {0,-22} 0x{1:X4} = 0x{2:X8}' -f $sigRawRegs[$i].n, $sigRawRegs[$i].o,
      [BitConverter]::ToUInt32($Data, $rawOff + 4 * $i))
  }
}

# SIGNAL 版本 2 的尾部：信号源属性一行、交叉核对（结论一行，不一致的项各一行）、不支持的原因与一行数值。
function Show-SignalSource([byte[]]$Data) {
  $s = @{}
  for ($i = 0; $i -lt $srcFields.Count; $i++) { $s[$srcFields[$i]] = [BitConverter]::ToUInt32($Data, $siSource + 4 * $i) }
  $ifName = { param($v) if ($v -lt $srcIfStates.Count) { $srcIfStates[$v] } else { 'unknown' } }
  $hdcp14 = $(if ($s.Hdcp14 -lt $srcHdcp14.Count) { $srcHdcp14[$s.Hdcp14] } else { 'unknown' })
  Write-Output ('  source info     : AVI {0} (version {1}, length {2}, checksum sum 0x{3:X2}; Y {4} C {5} EC {6} Q {7} VIC {8} YQ {9} CN {10} PR {11}), audio IF {12} (version {13}; coding {14}, {15} channel(s), {16} Hz, size {17}, allocation 0x{18:X2}), DRM IF {19} (version {20}; EOTF {21}, metadata {22}), HDCP 1.4 {23}, HDCP 2 {24}{25}, CED errors {26}/{27}/{28}, scrambling detected {29} synced {30}' -f `
    (& $ifName $s.AviState), $s.AviVersion, $s.AviLength, $s.AviChecksum, $s.AviY, $s.AviC, $s.AviEc, $s.AviQ,
    $s.AviVic, $s.AviYq, $s.AviCn, $s.AviPr, (& $ifName $s.AudState), $s.AudVersion, $s.AudCodingType,
    $s.AudChannels, $s.AudSampleRate, $s.AudSampleSize, $s.AudAllocation, (& $ifName $s.DrmState), $s.DrmVersion,
    $s.DrmEotf, $s.DrmMetadata, $hdcp14, $(if ($s.Hdcp2Selected -ne 0) { 'selected' } else { 'not selected' }),
    $(if ($s.Hdcp2Decrypted -ne 0) { ', decrypted' } else { '' }), $s.CedCh0, $s.CedCh1, $s.CedCh2, $s.Scrambled,
    $s.DescramblerSync)
  $mismatch = [BitConverter]::ToUInt32($Data, $siXchk + 0)
  $mask = [BitConverter]::ToUInt32($Data, $siXchk + 4)
  $vicCheck = [BitConverter]::ToUInt32($Data, $siXchk + 8)
  $notPcm = [BitConverter]::ToUInt32($Data, $siXchk + 12)
  $vicName = $(if ($vicCheck -lt $xchkVicChecks.Count) { $xchkVicChecks[$vicCheck] } else { "code $vicCheck" })
  Write-Output ('  cross-check     : {0} mismatch(es); VIC check: {1}; audio not PCM {2}' -f $mismatch, $vicName, $notPcm)
  for ($i = 0; $i -lt $xchkItems.Count; $i++) {
    if (($mask -band (1 -shl $i)) -eq 0) { continue }
    $obj, $field = $xchkItems[$i].Split('.')
    Write-Output ('    {0}: the source''s info frame disagrees with the measured signal {{obj={1} field={2} want={3} got={4}}}' -f `
      $xchkItems[$i], $obj, $field, [BitConverter]::ToUInt32($Data, $siXchk + 16 + 4 * $i),
      [BitConverter]::ToUInt32($Data, $siXchk + 60 + 4 * $i))
  }
  $unsup = [BitConverter]::ToUInt32($Data, $siUnsupported)
  $unsupName = $(if ($unsup -lt $sigUnsupported.Count) { $sigUnsupported[$unsup] } else { 'unknown' })
  $zeroMs = [BitConverter]::ToUInt32($Data, $siTmdsZeroMs)
  Write-Output ('  unsupported     : {0} ({1})' -f $unsupName, $unsup)
  Write-Output ('  signalcode unsupported={0} tmds_zero_ms={1} xchk_mask=0x{2:X} vic_check={3} hdcp14={4} hdcp2_decrypted={5}' -f `
    $unsup, $zeroMs, $mask, $vicCheck, $s.Hdcp14, $s.Hdcp2Decrypted)
}

# 从 FRAME 出参的 FilePath 字段解出路径（UTF-16LE，$framePathUnits 个 16 位单元）：按 16 位单元
# 找第一个 0x0000，只解码 NUL 之前的字节；整个字段没有 NUL 时解码字段的全部单元，不读字段之外。
# 原因：驱动把局部的 WinPath[128] 整块拷进出参（hdmirx\hrx_diag.c 的 HrxDiagFrameWriteFile），
# 字符串结尾之后的单元是栈上残留；先解码整块再去尾部的 0 会把残留带进路径（开发板实测：
# exported 行的路径后面跟着乱码，按这个路径转 .bmp 时找不到文件）。打印与转换两处共用本函数，
# 保证两处取到同一路径。
function Get-HrxFramePath([byte[]]$Data, [int]$Offset) {
  $avail = [Math]::Min($framePathUnits, ([Math]::Max($Data.Length - $Offset, 0)) -shr 1)
  for ($u = 0; $u -lt $avail; $u++) {
    if ([BitConverter]::ToUInt16($Data, $Offset + 2 * $u) -eq 0) {
      if ($u -eq 0) { return '' }
      return [Text.Encoding]::Unicode.GetString($Data, $Offset, 2 * $u)
    }
  }
  if ($avail -eq 0) { return '' }
  return [Text.Encoding]::Unicode.GetString($Data, $Offset, 2 * $avail)
}

# FRAME 回包字节数的核对：DeviceIoControl 报告驱动只写了部分出参（Returned 小于结构大小 616）
# 时，头字段之后的内容不完整，短回包不得解码，也不得进入 .bin 的转换。不符时返回一句说明，
# 相符时返回空串（与 Get-HrxStructError 同一约定：核对写在 if 的条件里时，多行输出会被当成
# 非空数组，-not 恒为假）。
function Get-HrxFrameShortError([int]$Returned, [uint32]$Size) {
  if ($Returned -lt $Size) {
    return ('hrxdiag frame: the reply holds {0} of {1} bytes, the frame fields are not decoded (see the driver log)' -f $Returned, $Size)
  }
  return ''
}

# 格式化五档直方图（[0,8)、[8,12)、[12,16)、[16,24)、>=24 ms）。
function Format-HrxStageHist([byte[]]$Data, [int]$Offset) {
  $vals = for ($i = 0; $i -lt 5; $i++) { [BitConverter]::ToUInt32($Data, $Offset + $i * 4) }
  return ($vals -join '/')
}

# 打印 FRAME 的出参（HRX_DIAG_FRAME，616 字节）：结果、模式、缓冲池布局、导出帧、计数、
# 分段耗时与五档直方图及寄存器读回。计数在两种模式与拒绝路径里都给出；布局与寄存器没有读到
# （全 0）时不打印，不把全 0 的行当成读数。
function Show-Frame([byte[]]$Data) {
  $o = $frOff
  $result = [BitConverter]::ToUInt32($Data, $o.Result)
  $mode = [BitConverter]::ToUInt32($Data, $o.Mode)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag frame'
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  mode {0} ({1})' -f $mode, $(if ($mode -eq 0) { 'counters' } elseif ($mode -eq 2) { 'export and compare' } else { 'export one frame' }))
  if ($result -ne 0) {
    Write-Output '  no frame exported (see the driver log)'
  }
  $width = [BitConverter]::ToUInt32($Data, $o.Width)
  if ([BitConverter]::ToUInt32($Data, $o.Blocks) -ne 0 -and $width -ne 0) {
    $store = [BitConverter]::ToUInt32($Data, $o.StoreFormat)
    $storeName = $(if ($frameStores.ContainsKey([int]$store)) { $frameStores[[int]$store] } else { "store $store" })
    Write-Output ('  pool    : {0} x {1}, {2} block(s) of {3} bytes' -f `
      $width, [BitConverter]::ToUInt32($Data, $o.Height),
      [BitConverter]::ToUInt32($Data, $o.Blocks), [BitConverter]::ToUInt32($Data, $o.BufferBytes))
    Write-Output ('  layout  : store {0} ({1}), Y stride {2}, UV offset {3} stride {4} rows {5}' -f `
      $store, $storeName, [BitConverter]::ToUInt32($Data, $o.YStride), [BitConverter]::ToUInt32($Data, $o.UvOffset),
      [BitConverter]::ToUInt32($Data, $o.UvStride), [BitConverter]::ToUInt32($Data, $o.UvRows))
  }
  if ($mode -ne 0 -and $result -eq 0) {
    $path = Get-HrxFramePath $Data $o.FilePath
    Write-Output ('  exported: sequence {0}, isr time {1}, {2}' -f `
      [BitConverter]::ToUInt64($Data, $o.FrameSequence), [BitConverter]::ToUInt64($Data, $o.FrameIsrTime), $path)
  }
  if ($mode -eq 2 -and $result -eq 0) {
    Write-Output ('FRAME picture: poison {0} bytes of {1} row(s), left Y {2}/{3}/{4} U {5}/{6}/{7}; coverage {8} permille, row diff {9} permille at offset {10}, range out {11} permille, grid=0x{12:X8}' -f `
      [BitConverter]::ToUInt32($Data, $o.PoisonBytes), [BitConverter]::ToUInt32($Data, $o.PoisonRowsChecked),
      [BitConverter]::ToUInt32($Data, $o.PoisonY0), [BitConverter]::ToUInt32($Data, $o.PoisonYMid),
      [BitConverter]::ToUInt32($Data, $o.PoisonYLast), [BitConverter]::ToUInt32($Data, $o.PoisonU0),
      [BitConverter]::ToUInt32($Data, $o.PoisonUMid), [BitConverter]::ToUInt32($Data, $o.PoisonULast),
      [BitConverter]::ToUInt32($Data, $o.CoveragePermille), [BitConverter]::ToUInt32($Data, $o.RowDiffPermille),
      [BitConverter]::ToUInt32($Data, $o.RowOffset), [BitConverter]::ToUInt32($Data, $o.RangeOutPermille),
      [BitConverter]::ToUInt32($Data, $o.GridHash))
    Write-Output ('FRAME compare: {0} file(s) of {1} bytes, moving {2}, pixel diff {3} permille; next sequence {4} at isr {5}' -f `
      [BitConverter]::ToUInt32($Data, $o.CompareFiles), [BitConverter]::ToUInt32($Data, $o.CompareBytes),
      [BitConverter]::ToUInt32($Data, $o.CompareMoving), [BitConverter]::ToUInt32($Data, $o.CompareDiffPermille),
      [BitConverter]::ToUInt64($Data, $o.NextSequence), [BitConverter]::ToUInt64($Data, $o.NextIsrTime))
  }
  Write-Output ('  counters: completed {0}, dropped {1}, overwrite {2}, fifo overflow {3}, underflow {4}, bus error {5}, lock lost {6}' -f `
    [BitConverter]::ToUInt64($Data, $o.CompletedFrames), [BitConverter]::ToUInt64($Data, $o.Dropped),
    [BitConverter]::ToUInt64($Data, $o.Overwrite), [BitConverter]::ToUInt64($Data, $o.FifoOverflow),
    [BitConverter]::ToUInt64($Data, $o.FifoUnderflow), [BitConverter]::ToUInt64($Data, $o.BusError),
    [BitConverter]::ToUInt64($Data, $o.LockLost))
  Write-Output ('  events  : line flag {0}, dma idle {1}' -f `
    [BitConverter]::ToUInt64($Data, $o.LineFlagCount), [BitConverter]::ToUInt64($Data, $o.DmaIdleCount))
  Write-Output ('  convert : avg {0} us, max {1} us, bins [0-8/8-12/12-16/16-24/24+ ms] {2} ({3} frame(s))' -f `
    [BitConverter]::ToUInt32($Data, $o.ConvAvgUs), [BitConverter]::ToUInt32($Data, $o.ConvMaxUs),
    (Format-HrxStageHist $Data $o.ConvHist), [BitConverter]::ToUInt32($Data, $o.StageSamples))
  Write-Output ('  cache   : avg {0} us, max {1} us, bins [0-8/8-12/12-16/16-24/24+ ms] {2}' -f `
    [BitConverter]::ToUInt32($Data, $o.CacheAvgUs), [BitConverter]::ToUInt32($Data, $o.CacheMaxUs),
    (Format-HrxStageHist $Data $o.CacheHist))
  Write-Output ('  wait    : avg {0} us, max {1} us, bins [0-8/8-12/12-16/16-24/24+ ms] {2}, sched avg {3} us max {4} us' -f `
    [BitConverter]::ToUInt32($Data, $o.WaitAvgUs), [BitConverter]::ToUInt32($Data, $o.WaitMaxUs),
    (Format-HrxStageHist $Data $o.WaitHist),
    [BitConverter]::ToUInt32($Data, $o.SchedAvgUs), [BitConverter]::ToUInt32($Data, $o.SchedMaxUs))
  $cfg1 = [BitConverter]::ToUInt32($Data, $o.DmaConfig1)
  $cfg4 = [BitConverter]::ToUInt32($Data, $o.DmaConfig4)
  if ($cfg1 -ne 0 -or $cfg4 -ne 0) {
    Write-Output ('  regs    : DMA_CONFIG1 0x{0:X8}, DMA_CONFIG4 0x{1:X8}, DMA_CONFIG6 0x{2:X8}, DMA_CONFIG7 0x{3:X8}, DMA_STATUS1 0x{4:X8}, DMA_STATUS10 0x{5:X8}' -f `
      $cfg1, $cfg4, [BitConverter]::ToUInt32($Data, $o.DmaConfig6), [BitConverter]::ToUInt32($Data, $o.DmaConfig7),
      [BitConverter]::ToUInt32($Data, $o.DmaStatus1), [BitConverter]::ToUInt32($Data, $o.DmaStatus10))
  }
}

# 把导出的 .bin 转成同名 .bmp：BGR24（存储格式 0）写 24 位自下而上的 BMP，行按 4 字节对齐；
# NV12、NV16、NV24（2/4/6）只取 Y 平面，写 8 位灰度 BMP（256 级灰度调色板）。缓冲里的行按
# Y 行距取（行有对齐的余量），BMP 里按 4 字节对齐紧凑存放。写成返回 $true，读不出或布局
# 不够返回 $false（打印原因；frame 命令在返回 $false 时以 1 退出，见 frame 命令的说明）。
function Convert-HrxFrameBmp([string]$BinPath, [uint32]$Width, [uint32]$Height, [uint32]$StoreFormat, [uint32]$YStride) {
  $gray = ($StoreFormat -ne 0)
  $bpp = $(if ($gray) { 8 } else { 24 })
  $pixelBytes = $(if ($gray) { 1 } else { 3 })
  if ($Width -eq 0 -or $Height -eq 0 -or $YStride -lt ($Width * $pixelBytes)) {
    Write-Output ('frame: cannot convert {0}: layout {1} x {2}, Y stride {3} does not fit' -f $BinPath, $Width, $Height, $YStride)
    return $false
  }
  try {
    $bin = [IO.File]::ReadAllBytes($BinPath)
  } catch {
    Write-Output ('frame: cannot read {0}: {1}' -f $BinPath, $_.Exception.Message)
    return $false
  }
  if ($bin.Length -lt [int]($YStride * $Height)) {
    Write-Output ('frame: {0} holds {1} bytes, less than {2} rows of {3}' -f $BinPath, $bin.Length, $Height, $YStride)
    return $false
  }
  $rowOut = ($Width * $pixelBytes + 3) -band (-bnot 3)
  $paletteBytes = $(if ($gray) { 1024 } else { 0 })
  $dataOffset = 14 + 40 + $paletteBytes
  $bmp = New-Object byte[] ($dataOffset + $rowOut * $Height)
  # BITMAPFILEHEADER：'BM'、文件大小、保留两字、像数据起点。
  $bmp[0] = 0x42; $bmp[1] = 0x4D
  [BitConverter]::GetBytes([uint32]$bmp.Length).CopyTo($bmp, 2)
  [BitConverter]::GetBytes([uint32]$dataOffset).CopyTo($bmp, 10)
  # BITMAPINFOHEADER：40 字节、宽、高（正值 = 自下而上）、面数、位深、不压缩、图像大小、
  # 每米 2835 像素（72 dpi）、用到的颜色数。
  [BitConverter]::GetBytes([uint32]40).CopyTo($bmp, 14)
  [BitConverter]::GetBytes([int32]$Width).CopyTo($bmp, 18)
  [BitConverter]::GetBytes([int32]$Height).CopyTo($bmp, 22)
  [BitConverter]::GetBytes([uint16]1).CopyTo($bmp, 26)
  [BitConverter]::GetBytes([uint16]$bpp).CopyTo($bmp, 28)
  [BitConverter]::GetBytes([uint32]0).CopyTo($bmp, 30)
  [BitConverter]::GetBytes([uint32]($rowOut * $Height)).CopyTo($bmp, 34)
  [BitConverter]::GetBytes([uint32]2835).CopyTo($bmp, 38)
  [BitConverter]::GetBytes([uint32]2835).CopyTo($bmp, 42)
  [BitConverter]::GetBytes([uint32]$(if ($gray) { 256 } else { 0 })).CopyTo($bmp, 46)
  [BitConverter]::GetBytes([uint32]0).CopyTo($bmp, 50)
  if ($gray) {
    for ($i = 0; $i -lt 256; $i++) {
      $p = 54 + 4 * $i
      $bmp[$p] = [byte]$i; $bmp[$p + 1] = [byte]$i; $bmp[$p + 2] = [byte]$i; $bmp[$p + 3] = 0
    }
  }
  # 像素自下而上：BMP 的第 0 行是图像的最后一行。
  for ($y = 0; $y -lt $Height; $y++) {
    $src = [int]$YStride * ($Height - 1 - $y)
    [Array]::Copy($bin, $src, $bmp, $dataOffset + $rowOut * $y, $Width * $pixelBytes)
  }
  $bmpPath = [IO.Path]::ChangeExtension($BinPath, '.bmp')
  try {
    [IO.File]::WriteAllBytes($bmpPath, $bmp)
  } catch {
    Write-Output ('frame: cannot write {0}: {1}' -f $bmpPath, $_.Exception.Message)
    return $false
  }
  Write-Output ('frame: wrote {0} ({1} x {2}, {3}-bit, bottom-up)' -f $bmpPath, $Width, $Height, $bpp)
  return $true
}

# BGR24 源到 NV12、YUY2、RGB32 的镜像转换（规则与 hdmirx\hrx_conv.c 的 HrxConvRgbPixel 与行规则相同：
# 同一组定点系数、同一组取整、RGB32 自下而上）。frame compare 在主机侧用它重算，再与驱动用同一份
# hrx_conv.c 写出的同名文件逐字节比较。加 -TypeDefinition 只做一次（同一进程里重复调用会报类已存在）。
$script:HrxConvSource = @'
using System;
public static class HrxConv {
    static readonly int[][] Yc = new int[][] { new int[] { 66, 129, 25 }, new int[] { 47, 157, 16 } };
    static readonly int[][] Cbc = new int[][] { new int[] { -38, -74, 112 }, new int[] { -26, -86, 112 } };
    static readonly int[][] Crc = new int[][] { new int[] { 112, -94, -18 }, new int[] { 112, -102, -10 } };
    static int Clamp255(int v) { if (v < 0) return 0; if (v > 255) return 255; return v; }
    static int Expand(int v, int range) {
        if (range == 2) return v;
        if (v < 16) return 0;
        int t = ((v - 16) * 298 + 128) >> 8;
        return (t > 255) ? 255 : t;
    }
    static void Pixel(int std, int range, byte b, byte g, byte r, out int y, out int cb, out int cr) {
        int rr = Expand(r, range), gg = Expand(g, range), bb = Expand(b, range);
        y = Clamp255((Yc[std][0] * rr + Yc[std][1] * gg + Yc[std][2] * bb + 4224) >> 8);
        cb = Clamp255((Cbc[std][0] * rr + Cbc[std][1] * gg + Cbc[std][2] * bb + 32896) >> 8);
        cr = Clamp255((Crc[std][0] * rr + Crc[std][1] * gg + Crc[std][2] * bb + 32896) >> 8);
    }
    public static byte[] Convert(byte[] src, int w, int h, int stride, int fmt, int chroma, int range) {
        int std = (chroma == 1) ? 1 : 0;
        if (fmt == 2) {
            byte[] dst = new byte[w * 4 * h];
            for (int y = 0; y < h; y++) {
                int s = y * stride, d = (h - 1 - y) * 4 * w;
                for (int x = 0; x < w; x++) {
                    int p = s + x * 3, q = d + x * 4;
                    dst[q] = (byte)Expand(src[p], range);
                    dst[q + 1] = (byte)Expand(src[p + 1], range);
                    dst[q + 2] = (byte)Expand(src[p + 2], range);
                    dst[q + 3] = 255;
                }
            }
            return dst;
        }
        if (fmt == 1) {
            byte[] dst = new byte[w * 2 * h];
            for (int y = 0; y < h; y++) {
                int s = y * stride, d = y * 2 * w;
                for (int x = 0; x < w; x += 2) {
                    int p0 = s + x * 3, p1 = p0 + 3, q = d + x * 2;
                    int y0, c0, r0, y1, c1, r1;
                    Pixel(std, range, src[p0], src[p0 + 1], src[p0 + 2], out y0, out c0, out r0);
                    Pixel(std, range, src[p1], src[p1 + 1], src[p1 + 2], out y1, out c1, out r1);
                    dst[q] = (byte)y0;
                    dst[q + 1] = (byte)((c0 + c1 + 1) >> 1);
                    dst[q + 2] = (byte)y1;
                    dst[q + 3] = (byte)((r0 + r1 + 1) >> 1);
                }
            }
            return dst;
        }
        int uvOff = w * h;
        byte[] nv = new byte[w * h + w * (h / 2)];
        for (int y = 0; y < h; y++) {
            int s = y * stride, d = y * w;
            for (int x = 0; x < w; x++) {
                int p = s + x * 3, yy, cb, cr;
                Pixel(std, range, src[p], src[p + 1], src[p + 2], out yy, out cb, out cr);
                nv[d + x] = (byte)yy;
            }
        }
        for (int y = 0; y < h; y += 2) {
            int u = uvOff + (y / 2) * w;
            int s0 = y * stride, s1 = ((y + 1 < h) ? (y + 1) : y) * stride;
            for (int x = 0; x < w; x += 2) {
                int p00 = s0 + x * 3, p01 = p00 + 3, p10 = s1 + x * 3, p11 = p10 + 3;
                int y0, c0, r0, y1, c1, r1, y2, c2, r2, y3, c3, r3;
                Pixel(std, range, src[p00], src[p00 + 1], src[p00 + 2], out y0, out c0, out r0);
                Pixel(std, range, src[p01], src[p01 + 1], src[p01 + 2], out y1, out c1, out r1);
                Pixel(std, range, src[p10], src[p10 + 1], src[p10 + 2], out y2, out c2, out r2);
                Pixel(std, range, src[p11], src[p11 + 1], src[p11 + 2], out y3, out c3, out r3);
                nv[u + x] = (byte)((c0 + c1 + c2 + c3 + 2) >> 2);
                nv[u + x + 1] = (byte)((r0 + r1 + r2 + r3 + 2) >> 2);
            }
        }
        return nv;
    }
    public static int ByteDiff(byte[] a, byte[] b) {
        int n = Math.Min(a.Length, b.Length);
        int d = Math.Abs(a.Length - b.Length);
        for (int i = 0; i < n; i++) { if (a[i] != b[i]) d++; }
        return d;
    }
}
'@

function Get-HrxConvTypeName {
  $t = [System.Management.Automation.PSTypeName]'HrxConv'
  if (-not $t.Type) { Add-Type -TypeDefinition $script:HrxConvSource -Language CSharp }
  'HrxConv'
}

function Convert-HrxFrameBytes([byte[]]$Src, [int]$Width, [int]$Height, [int]$Stride,
                               [int]$Format, [int]$Chroma, [int]$Range) {
  $null = Get-HrxConvTypeName
  [HrxConv]::Convert($Src, $Width, $Height, $Stride, $Format, $Chroma, $Range)
}

# frame compare 的读数判读（模式 2）：毒值残留、两帧新鲜、覆盖率、行相关、越界与网格哈希写 STAT；
# 画面在动、源不是 BGR24、驱动没导出三份转换时写 SKIP；重算一致时写 STAT，不一致写 ERR。
# 返回对象的 Lines（要打印的行）与 Exit（0 PASS、1 ERR、3 SKIP）。
function Test-HrxFrameCompare([byte[]]$Data) {
  $o = $frOff
  $lines = [Collections.Generic.List[string]]::new()
  $issues = 0
  $skips = 0
  $width = [int][BitConverter]::ToUInt32($Data, $o.Width)
  $height = [int][BitConverter]::ToUInt32($Data, $o.Height)
  $store = [int][BitConverter]::ToUInt32($Data, $o.StoreFormat)
  $stride = [int][BitConverter]::ToUInt32($Data, $o.YStride)
  $seq = [BitConverter]::ToUInt64($Data, $o.FrameSequence)
  $isr = [BitConverter]::ToUInt64($Data, $o.FrameIsrTime)
  $nseq = [BitConverter]::ToUInt64($Data, $o.NextSequence)
  $nisr = [BitConverter]::ToUInt64($Data, $o.NextIsrTime)
  $moving = [int][BitConverter]::ToUInt32($Data, $o.CompareMoving)
  $diffPermille = [int][BitConverter]::ToUInt32($Data, $o.CompareDiffPermille)
  $files = [int][BitConverter]::ToUInt32($Data, $o.CompareFiles)
  $chroma = [int][BitConverter]::ToUInt32($Data, $o.ChromaStandard)
  $range = [int][BitConverter]::ToUInt32($Data, $o.QuantRange)
  # 毒值：六项按 Y 与 UV 的首、中、末行，行号由宽高推出（RGB 没有 UV 平面）。
  $poison = @(
    @{ Plane = 'Y'; Row = 0; V = [int][BitConverter]::ToUInt32($Data, $o.PoisonY0) }
    @{ Plane = 'Y'; Row = $height / 2; V = [int][BitConverter]::ToUInt32($Data, $o.PoisonYMid) }
    @{ Plane = 'Y'; Row = $(if ($height -gt 0) { $height - 1 } else { 0 }); V = [int][BitConverter]::ToUInt32($Data, $o.PoisonYLast) }
    @{ Plane = 'U'; Row = 0; V = [int][BitConverter]::ToUInt32($Data, $o.PoisonU0) }
    @{ Plane = 'U'; Row = [int][BitConverter]::ToUInt32($Data, $o.UvRows) / 2; V = [int][BitConverter]::ToUInt32($Data, $o.PoisonUMid) }
    @{ Plane = 'U'; Row = [int][BitConverter]::ToUInt32($Data, $o.UvRows) - 1; V = [int][BitConverter]::ToUInt32($Data, $o.PoisonULast) }
  )
  foreach ($p in $poison) {
    if ($p.V -ne 0) {
      $lines.Add(('ERR hrxdiag case=frame obj=block0.plane{0}.row{1} field=poison_left want=0 got={2}' -f $p.Plane, $p.Row, $p.V))
      $issues++
    }
  }
  if ($nseq -gt $seq -and $nisr -gt $isr) {
    $lines.Add(('STAT hrxdiag case=frame fresh=yes sequence={0}->{1} isr={2}->{3}' -f $seq, $nseq, $isr, $nisr))
  } else {
    $lines.Add(('ERR hrxdiag case=frame obj=frame field=sequence want=strictly-increased got={0}->{1},{2}->{3}' -f $seq, $nseq, $isr, $nisr))
    $issues++
  }
  $lines.Add(('STAT hrxdiag case=frame coverage={0} row_diff={1} row_offset={2} range_out={3} grid=0x{4:X8} poison_bytes={5}' -f `
    [BitConverter]::ToUInt32($Data, $o.CoveragePermille), [BitConverter]::ToUInt32($Data, $o.RowDiffPermille),
    [BitConverter]::ToUInt32($Data, $o.RowOffset), [BitConverter]::ToUInt32($Data, $o.RangeOutPermille),
    [BitConverter]::ToUInt32($Data, $o.GridHash), [BitConverter]::ToUInt32($Data, $o.PoisonBytes)))
  if ($store -ne 0) {
    $lines.Add(('SKIP hrxdiag case=frame obj=convert field=store want=BGR24 got={0}' -f $store))
    $skips++
  } elseif ($files -ne 3) {
    $lines.Add(('SKIP hrxdiag case=frame obj=convert field=files want=3 got={0}' -f $files))
    $skips++
  } elseif ($moving -ne 0) {
    $lines.Add(('SKIP hrxdiag case=frame obj=convert field=static want=still got=moving diff_pixels={0}' -f $diffPermille))
    $skips++
  } else {
    $binPath = Get-HrxFramePath $Data $o.FilePath
    if ($binPath -eq '' -or -not (Test-Path -LiteralPath $binPath)) {
      $lines.Add(('SKIP hrxdiag case=frame obj=convert field=file want=present got=absent'))
      $skips++
    } else {
      try { $src = [IO.File]::ReadAllBytes($binPath) } catch { $src = $null }
      if ($null -eq $src -or $src.Length -lt ($height * $stride)) {
        $lines.Add(('SKIP hrxdiag case=frame obj=convert field=raw want={0}-bytes got={1}' -f ($height * $stride), $src.Length))
        $skips++
      } else {
        $dir = [IO.Path]::GetDirectoryName($binPath)
        foreach ($f in @(@{ Code = 0; Name = 'nv12' }, @{ Code = 1; Name = 'yuy2' }, @{ Code = 2; Name = 'rgb32' })) {
          $ref = Convert-HrxFrameBytes $src $width $height $stride $f.Code $chroma $range
          $outPath = Join-Path $dir ("frame-$seq-$($f.Name).bin")
          if (-not (Test-Path -LiteralPath $outPath)) {
            $lines.Add(('SKIP hrxdiag case=frame obj=convert field=file want={0} got=absent' -f "frame-$seq-$($f.Name).bin"))
            $skips++
            continue
          }
          $file = [IO.File]::ReadAllBytes($outPath)
          $diff = [HrxConv]::ByteDiff($ref, $file)
          $lines.Add(('STAT hrxdiag case=frame format={0} bytes={1} diff={2}' -f $f.Name, $file.Length, $diff))
          if ($diff -ne 0) {
            $lines.Add(('ERR hrxdiag case=frame obj=convert field={0} want=0 got={1}' -f $f.Name, $diff))
            $issues++
          }
        }
      }
    }
  }
  $exit = $(if ($issues -gt 0) { 1 } elseif ($skips -gt 0) { 3 } else { 0 })
  [pscustomobject]@{ Lines = $lines.ToArray(); Exit = $exit }
}

# 打印 DDC 的出参（HRX_DIAG_DDC，92 字节）：状态与 HPD 电平；DDC 两脚的引脚配置（复用、上下拉、
# 驱动强度、施密特输入，位置见 hdmirx\hrx_calc.h 的"DDC 两个脚的电气配置"）；DDC 从机相关的 10 个
# 接收控制器寄存器的读数与已知位的解码（位定义见 docs\external\rk3588-hdmirx\registers.md）。
# 接收控制器一侧没读（未上电、单飞闸被占、守卫不通过）时只打印结果，不打印全 0 的读数。
function Show-Ddc([byte[]]$Data) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $state = [BitConverter]::ToUInt32($Data, 12)
  $hpd = [BitConverter]::ToUInt32($Data, 16)
  $pinRead = [BitConverter]::ToUInt32($Data, 20)
  $ctrlRead = [BitConverter]::ToUInt32($Data, 24)
  $pin = @(); for ($i = 0; $i -lt 4; $i++) { $pin += [BitConverter]::ToUInt32($Data, 28 + 4 * $i) }
  $ctrl = @(); for ($i = 0; $i -lt 10; $i++) { $ctrl += [BitConverter]::ToUInt32($Data, 44 + 4 * $i) }
  $f = { param([uint32]$v, [int]$shift, [uint32]$mask) (($v -shr $shift) -band $mask) }
  $stName = $(if ($ctrlStates.ContainsKey([int]$state)) { $ctrlStates[[int]$state] } else { "state $state" })
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag ddc'
  Write-Output ('  control state {0} ({1}), hpd level {2}' -f $stName, $state, $(if ($hpd -ne 0) { '1 (asserted)' } else { '0 (revoked)' }))
  if ($pinRead -eq 0) {
    Write-Output '  pins          not read (bus_ioc not mapped, see the driver log)'
  } else {
    for ($i = 0; $i -lt 4; $i++) { Write-Output ('  {0,-20} = 0x{1:X8}' -f $ddcPinNames[$i], $pin[$i]) }
    Write-Output ('  scl (GPIO3_D2)  mux {0} pull {1} drive 0x{2:X} schmitt {3}' -f (& $f $pin[0] 8 0xF), (& $f $pin[1] 4 0x3),
      (& $f $pin[2] 8 0xF), (& $f $pin[3] 2 0x1))
    Write-Output ('  sda (GPIO3_D3)  mux {0} pull {1} drive 0x{2:X} schmitt {3}' -f (& $f $pin[0] 12 0xF), (& $f $pin[1] 6 0x3),
      (& $f $pin[2] 12 0xF), (& $f $pin[3] 3 0x1))
    Write-Output '                  (want mux 5 = receiver, pull 0 = none, schmitt 1 = on; drive is not written)'
  }
  if ([BitConverter]::ToUInt32($Data, 84) -ne 0) {
    $sram = [BitConverter]::ToUInt32($Data, 88)
    Write-Output ('  SYS_GRF 0x384        = 0x{0:X8}; HDMIRXPHY_SRAM_INIT_DONE {1} (bit10, want 1)' -f `
      $sram, (& $f $sram 10 1))
  } else {
    Write-Output '  SYS_GRF 0x384        not read (sys_grf not mapped, see the driver log)'
  }
  Write-Output ('  controller    result 0x{0:X8}{1}' -f $result, $suffix)
  if ($ctrlRead -eq 0) {
    Write-Output '  controller registers not read (requires power on; see the driver log)'
    return
  }
  for ($i = 0; $i -lt 10; $i++) { Write-Output ('  {0,-22} +0x{1:X4} = 0x{2:X8}' -f $ddcCtrlNames[$i], $ddcCtrlOffsets[$i], $ctrl[$i]) }
  $sw = $ctrl[0]
  Write-Output ('  GLOBAL_SWENABLE      main {0} avp {1} audio {2} hdcp {3} pktfifo {4} datapath {5} tmds {6} cec {7} phyctrl {8}' -f `
    (& $f $sw 0 1), (& $f $sw 8 1), (& $f $sw 9 1), (& $f $sw 10 1), (& $f $sw 11 1), (& $f $sw 12 1), (& $f $sw 13 1),
    (& $f $sw 16 1), (& $f $sw 21 1))
  Write-Output ('  PHY_CONFIG           PHY_RESET {0} PHY_PDDQ {1} HDMI_DISABLE {2} (want 0 0 0 after PHY configuration)' -f `
    (& $f $ctrl[1] 0 1), (& $f $ctrl[1] 1 1), (& $f $ctrl[1] 8 1))
  Write-Output ('  I2C_SLAVE_CONFIG1    sda out hold 0x{0:X2} in hold 0x{1:X2} (want 0x80 0x15)' -f (& $f $ctrl[2] 8 0xFF), (& $f $ctrl[2] 0 0xFF))
  Write-Output ('  HDCP2_CONFIG         switch lock {0} override enable {1} override value {2} connected {3} (want enable 1 value 0)' -f `
    (& $f $ctrl[3] 0 1), (& $f $ctrl[3] 1 1), (& $f $ctrl[3] 2 1), (& $f $ctrl[3] 12 1))
  Write-Output ('  SCDC_CONFIG          POWERPROVIDED {0} HPDLOW {1} (want 1 0 while HPD is asserted with 5V)' -f `
    (& $f $ctrl[4] 0 1), (& $f $ctrl[4] 1 1))
  Write-Output ('  SCDC_REGBANK_CONFIG0 sink version {0} (want 1)' -f (& $f $ctrl[5] 0 0xFF))
  Write-Output ('  DMA_CONFIG11         slave address 0x{0:X2} write enable {1} read enable {2} (want 0x50 0 0)' -f `
    (& $f $ctrl[6] 0 0x7F), (& $f $ctrl[6] 7 1), (& $f $ctrl[6] 8 1))
  Write-Output ('  MAINUNIT_0           TIMER_BASE_LOCKED {0} (status bit26; the mask is left closed, mask_n 0x{1:X8})' -f `
    (& $f $ctrl[7] 26 1), $ctrl[8])
}

# 打印 DDC_RESET 的出参：13 步复位计划、前后线电平与存储比较，以及恢复后的寄存器。
function Show-DdcReset([byte[]]$Data) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag ddc reset'
  Write-Output ('  result 0x{0:X8}{1}; profile {2}, hpd level {3}' -f $result, $suffix,
    [BitConverter]::ToUInt32($Data, 96), [BitConverter]::ToUInt32($Data, 100))
  Write-Output ('  reset steps       : {0} done of 13; first failed step {1}' -f `
    [BitConverter]::ToUInt32($Data, 12), [BitConverter]::ToUInt32($Data, 16))
  if ([BitConverter]::ToUInt32($Data, 16) -ne 0) {
    Write-Output ('  failed step detail: offset 0x{0:X}, want 0x{1:X8}, read 0x{2:X8}' -f `
      [BitConverter]::ToUInt32($Data, 20), [BitConverter]::ToUInt32($Data, 24), [BitConverter]::ToUInt32($Data, 28))
  }
  Write-Output ('  before bus        : status 0x{0:X8}, scl low {1}/64, sda low {2}/64' -f `
    [BitConverter]::ToUInt32($Data, 32), [BitConverter]::ToUInt32($Data, 48), [BitConverter]::ToUInt32($Data, 52))
  Write-Output ('  after bus         : status 0x{0:X8}, scl low {1}/64, sda low {2}/64' -f `
    [BitConverter]::ToUInt32($Data, 36), [BitConverter]::ToUInt32($Data, 56), [BitConverter]::ToUInt32($Data, 60))
  Write-Output ('  before EDID       : {0}/256 equal, {1} distinct values, read status 0x{2:X8}' -f `
    [BitConverter]::ToUInt32($Data, 64), [BitConverter]::ToUInt32($Data, 72), [BitConverter]::ToUInt32($Data, 40))
  Write-Output ('  after EDID        : {0}/256 equal, {1} distinct values, read status 0x{2:X8}' -f `
    [BitConverter]::ToUInt32($Data, 68), [BitConverter]::ToUInt32($Data, 76), [BitConverter]::ToUInt32($Data, 44))
  $phy = [BitConverter]::ToUInt32($Data, 80)
  $i2c = [BitConverter]::ToUInt32($Data, 84)
  $dma = [BitConverter]::ToUInt32($Data, 88)
  $smt = [BitConverter]::ToUInt32($Data, 92)
  Write-Output ('  PHY_CONFIG        : 0x{0:X8} (PHY_RESET {1}, PHY_PDDQ {2}, HDMI_DISABLE {3})' -f `
    $phy, ($phy -band 1), (($phy -shr 1) -band 1), (($phy -shr 8) -band 1))
  Write-Output ('  I2C_SLAVE_CONFIG1 : 0x{0:X8} (sda out hold 0x{1:X2}, in hold 0x{2:X2}; want 0x80/0x15)' -f `
    $i2c, (($i2c -shr 8) -band 0xFF), ($i2c -band 0xFF))
  Write-Output ('  DMA_CONFIG11      : 0x{0:X8} (slave 0x{1:X2}, write enable {2}, read enable {3}; want 0x50 0 0)' -f `
    $dma, ($dma -band 0x7F), (($dma -shr 7) -band 1), (($dma -shr 8) -band 1))
  Write-Output ('  Schmitt inputs    : VCCIO3_5_IOC 0x23C = 0x{0:X8} (scl {1}, sda {2}; want 1 1)' -f `
    $smt, (($smt -shr 2) -band 1), (($smt -shr 3) -band 1))
}

# 打印 AUDIO 的出参（HRX_DIAG_AUDIO，96 字节）：接收控制器音频的最近一次读数（信号线程在
# 开、微调、重设与关时更新）。本属性不访问硬件，Result 恒为 0。
function Show-Audio([byte[]]$Data) {
  $valid = [BitConverter]::ToUInt32($Data, $auOff.Valid)
  $rate = [BitConverter]::ToUInt32($Data, $auOff.SampleRate)
  $acrN = [BitConverter]::ToUInt32($Data, $auOff.AcrN)
  $acrCts = [BitConverter]::ToUInt32($Data, $auOff.AcrCts)
  $tmds = [BitConverter]::ToUInt32($Data, $auOff.TmdsHz)
  $aupll = [BitConverter]::ToUInt32($Data, $auOff.AupllHz)
  $w138 = [BitConverter]::ToUInt32($Data, $auOff.Clksel138Write)
  $r138 = [BitConverter]::ToUInt32($Data, $auOff.Clksel138Read)
  $w139 = [BitConverter]::ToUInt32($Data, $auOff.Clksel139Write)
  $r139 = [BitConverter]::ToUInt32($Data, $auOff.Clksel139Read)
  $w140 = [BitConverter]::ToUInt32($Data, $auOff.Clksel140Write)
  $r140 = [BitConverter]::ToUInt32($Data, $auOff.Clksel140Read)
  $w61 = [BitConverter]::ToUInt32($Data, $auOff.Clkgate61Write)
  $r61 = [BitConverter]::ToUInt32($Data, $auOff.Clkgate61Read)
  $level = [BitConverter]::ToUInt32($Data, $auOff.FifoLevel)
  $ovf = [BitConverter]::ToUInt32($Data, $auOff.OvfCount)
  $unf = [BitConverter]::ToUInt32($Data, $auOff.UnfCount)
  $resets = [BitConverter]::ToUInt32($Data, $auOff.ResetCount)
  $ppm = [BitConverter]::ToInt32($Data, $auOff.Ppm)
  $tuneAge = [BitConverter]::ToUInt32($Data, $auOff.TuneAgeMs)
  $gen = [BitConverter]::ToUInt32($Data, $auOff.AudioGeneration)
  Write-Output 'hrxdiag audio'
  Write-Output ('  result          : 0x{0:X8} (the property never touches hardware)' -f [BitConverter]::ToUInt32($Data, $auOff.Result))
  Write-Output ('  valid           : {0}' -f $(if ($valid -ne 0) {
      'yes (the receiver controller is outputting audio)' } else {
      'no (audio off, DVI mode, or no standard rate from the ACR packets)' }))
  Write-Output ('  sample rate     : {0} Hz (32000, 44100 or 48000; 0 when invalid)' -f $rate)
  Write-Output ('  ACR             : N {0}, CTS {1}, TMDS clock {2} Hz' -f $acrN, $acrCts, $tmds)
  Write-Output ('  AUPLL           : {0} Hz (computed from AUPLL_CON0..2)' -f $aupll)
  Write-Output ('  CLKSEL_CON(138) : wrote 0x{0:X8}, read 0x{1:X8} (want source AUPLL, divide by 1)' -f $w138, $r138)
  Write-Output ('  CLKSEL_CON(139) : wrote 0x{0:X8}, read 0x{1:X8} (fractional num 0x{2:X4}, den 0x{3:X4})' -f `
    $w139, $r139, ($w139 -shr 16), ($w139 -band 0xFFFF))
  Write-Output ('  CLKSEL_CON(140) : wrote 0x{0:X8}, read 0x{1:X8} (want the fractional divider selected)' -f $w140, $r140)
  Write-Output ('  CLKGATE_CON(61) : wrote 0x{0:X8}, read 0x{1:X8} (want the three audio gates open)' -f $w61, $r61)
  Write-Output ('  fifo level      : {0} (target 512)' -f $level)
  Write-Output ('  overflow / underflow / resets : {0} / {1} / {2}' -f $ovf, $unf, $resets)
  Write-Output ('  tuning          : {0} ppm, last tune {1} ms ago' -f $ppm, $tuneAge)
  Write-Output ('  audio generation: {0} (bumped on every validity or sample rate change)' -f $gen)
}

# READY 出参的三行：第一行是驱动写下的就绪结论（ready: … 或 not ready: …），第二行是最近一秒的交帧
# 读数（没有应用在采集时写 none），第三行是结论的数值 readycode：代码、画面一项、音频一项与交帧读数的年龄
# （取值见 hdmirx\hrx_calc.h 的 HRX_READY_*；年龄为 HRX_DIAG_READY_RATE_NONE 时写 -）。板上判据
# tools\board\hrx-check.ps1 按第三行的数值分类，不解析前两行的英文。只解码，不发请求。
function Get-ReadyLines([byte[]]$Data) {
  $ver = [BitConverter]::ToUInt32($Data, 0)
  $n = 0
  while ($n -lt $readyTextBytes -and $Data[$rdOff.Text + $n] -ne 0) { $n++ }
  $text = [Text.Encoding]::ASCII.GetString($Data, $rdOff.Text, $n)
  $age = [BitConverter]::ToUInt32($Data, $rdOff.RateAgeMs)
  if ($age -eq $readyRateNone) {
    $perf = 'perf: last second: none (no application is capturing)'
  } else {
    $fps = [BitConverter]::ToUInt32($Data, $rdOff.RateCentiFps)
    $perf = ('perf: last second ({0} ms ago): {1}.{2:D2} fps delivered, input {3}, conversion max {4} us, dropped {5}, fifo overflow {6}' -f `
      $age, [math]::Floor($fps / 100), ($fps % 100), [BitConverter]::ToUInt32($Data, $rdOff.RateInput),
      [BitConverter]::ToUInt32($Data, $rdOff.RateConvMaxUs), [BitConverter]::ToUInt32($Data, $rdOff.RateDropped),
      [BitConverter]::ToUInt32($Data, $rdOff.RateFifoOverflow))
  }
  $ageText = $(if ($age -eq $readyRateNone) { '-' } else { "$age" })
  $code = ('readycode code={0} video={1} audio={2} rate_age_ms={3}' -f [BitConverter]::ToUInt32($Data, $rdOff.Code),
    [BitConverter]::ToUInt32($Data, $rdOff.Video), [BitConverter]::ToUInt32($Data, $rdOff.Audio), $ageText)
  $lines = @(('verdict: ' + $text), $perf, $code)
  if ($ver -ge 2 -and $Data.Length -ge $readySize) {
    $lines += (Get-CounterLine $Data $rdOff.Generation $rdOff.AudioGeneration $rdOff.EventTotal $rdOff.DebugRemainingMs $rdOff.Count)
  }
  $lines
}

# READY 出参的版本与大小核对：接受版本 2（808 字节）与旧驱动的版本 1（688 字节，没有计数行）。不符时返回一句说明。
function Get-ReadyStructError([byte[]]$Data) {
  $ver = [BitConverter]::ToUInt32($Data, 0)
  $got = [BitConverter]::ToUInt32($Data, 4)
  if (($ver -eq 1 -and $got -eq $readyV1Size) -or ($ver -eq $readyVersion -and $got -eq $readySize)) { return '' }
  return ('hrxdiag: structure version/size mismatch (driver v{0} size {1}, tool v1 size {2} or v{3} size {4}) - update hrxdiag.ps1 with hdmirx\hrx_diag.h' -f $ver, $got, $readyV1Size, $readyVersion, $readySize)
}

# 驱动计数（HRX_SIG_COUNTERS）的 key=value：八个计数与按原因码分的失锁（只列不为 0 的格，形如 lost_by=no_5v:1,
# signal_changed:2；全为 0 时写 lost_by=-）。$Base 是计数在出参里的偏移。
function Get-CounterText([byte[]]$Data, [int]$Base) {
  $parts = [Collections.Generic.List[string]]::new()
  for ($i = 0; $i -lt $cntNames.Count; $i++) { $parts.Add(('{0}={1}' -f $cntNames[$i], [BitConverter]::ToUInt32($Data, $Base + 4 * $i))) }
  $lost = [Collections.Generic.List[string]]::new()
  for ($i = 0; $i -lt $cntReasonSlots; $i++) {
    $v = [BitConverter]::ToUInt32($Data, $Base + $cntLostBy + 4 * $i)
    if ($v -ne 0) { $lost.Add(('{0}:{1}' -f $sigReasonKeys[$i], $v)) }
  }
  $parts.Add('lost_by=' + $(if ($lost.Count) { $lost -join ',' } else { '-' }))
  $parts -join ' '
}

# 计数一行（READY 与 EVENTS 共用）：counters gen=<信号代号> audio_gen=<音频代号> events=<状态转换总数>
# debug_ms=<调试开关剩余毫秒> 与 Get-CounterText。各参数是字段在出参里的偏移。
function Get-CounterLine([byte[]]$Data, [int]$GenOff, [int]$AudioGenOff, [int]$TotalOff, [int]$DebugOff, [int]$CountOff) {
  'counters gen={0} audio_gen={1} events={2} debug_ms={3} {4}' -f [BitConverter]::ToUInt32($Data, $GenOff),
    [BitConverter]::ToUInt32($Data, $AudioGenOff), [BitConverter]::ToUInt32($Data, $TotalOff),
    [BitConverter]::ToUInt32($Data, $DebugOff), (Get-CounterText $Data $CountOff)
}

# 中断时刻（100 ns）写成日志行首的 秒.微秒。
function Format-HrxTime([UInt64]$T) {
  '{0}.{1:D6}' -f [UInt64][math]::Floor($T / 10000000), [UInt64][math]::Floor(($T % 10000000) / 10)
}

# EVENTS 出参的各行：计数一行、events count= total= now= 一行与每项一行（从旧到新）。只解码，不发请求。逐行输出（不包成
# 一个数组对象）：hrx-check 在本进程里经管道逐行收取，dump 也逐行写出。
function Get-EventLines([byte[]]$Data) {
  $count = [BitConverter]::ToUInt32($Data, $evOff.Count)
  $total = [BitConverter]::ToUInt32($Data, $evOff.Total)
  $now = [BitConverter]::ToUInt64($Data, $evOff.Now)
  $lines = [Collections.Generic.List[string]]::new()
  $lines.Add((Get-CounterLine $Data $evOff.Generation $evOff.AudioGeneration $evOff.Total $evOff.DebugRemainingMs $evOff.Counters))
  $lines.Add(('events count={0} total={1} now={2}' -f $count, $total, (Format-HrxTime $now)))
  $n = [math]::Min([int]$count, $eventMax)
  for ($i = 0; $i -lt $n; $i++) {
    $b = $evOff.Item + $i * $eventSize
    $t = [BitConverter]::ToUInt64($Data, $b + $eiOff.Time)
    $old = [BitConverter]::ToUInt32($Data, $b + $eiOff.OldState)
    $new = [BitConverter]::ToUInt32($Data, $b + $eiOff.NewState)
    $reason = [BitConverter]::ToUInt32($Data, $b + $eiOff.Reason)
    $lock = [BitConverter]::ToUInt32($Data, $b + $eiOff.Lock)
    $w = [BitConverter]::ToUInt32($Data, $b + $eiOff.Width)
    $h = [BitConverter]::ToUInt32($Data, $b + $eiOff.Height)
    $flags = [BitConverter]::ToUInt32($Data, $b + $eiOff.Flags)
    $hz = [BitConverter]::ToUInt32($Data, $b + $eiOff.CentiHz)
    $oldName = $(if ($old -lt $sigStates.Count) { $sigStates[$old] } else { "$old" })
    $newName = $(if ($new -lt $sigStates.Count) { $sigStates[$new] } else { "$new" })
    $reasonKey = $sigReasonKeys[$(if ($reason -lt $cntReasonSlots - 1) { [int]$reason } else { $cntReasonSlots - 1 })]
    $mode = $(if ($w -eq 0 -or $h -eq 0) { '-' } else {
        '{0}x{1}{2}{3}.{4:D2}' -f $w, $h, $(if ($flags -band 1) { 'i' } else { 'p' }), [math]::Floor($hz / 100), ($hz % 100) })
    $age = $(if ($now -ge $t) { [UInt64][math]::Floor(($now - $t) / 10000) } else { 0 })
    $lines.Add(('event seq={0} time={1} age_ms={2} from={3} to={4} reason={5} code={6} lock={7}{8}{9} fivev={10} fail={11} gen={12} mode={13} tmds_khz={14} link={15}' -f `
        [BitConverter]::ToUInt32($Data, $b + $eiOff.Seq), (Format-HrxTime $t), $age, $oldName, $newName, $reasonKey, $reason,
        ($lock -band 1), (($lock -shr 1) -band 1), (($lock -shr 2) -band 1), [BitConverter]::ToUInt32($Data, $b + $eiOff.FiveV),
        [BitConverter]::ToUInt32($Data, $b + $eiOff.FailCount), [BitConverter]::ToUInt32($Data, $b + $eiOff.Generation), $mode,
        [BitConverter]::ToUInt32($Data, $b + $eiOff.TmdsKhz), $(if ($flags -band 2) { 'dvi' } else { 'hdmi' })))
  }
  $lines.ToArray()
}

# DEBUG 出参的一行：debugstate active=<0|1> remaining_ms=<毫秒> seconds=<最近一次打开的秒数>。
function Get-DebugLine([byte[]]$Data) {
  'debugstate active={0} remaining_ms={1} seconds={2}' -f [BitConverter]::ToUInt32($Data, $dbOff.Active),
    [BitConverter]::ToUInt32($Data, $dbOff.RemainingMs), [BitConverter]::ToUInt32($Data, $dbOff.Seconds)
}

# 日志环正文的末 $Max 行（空行不算），逐行输出（理由同 Get-EventLines）。
function Get-LogTailLines([string]$Text, [int]$Max) {
  $all = @($Text -split "`r?`n" | Where-Object { $_ -ne '' })
  if ($all.Count -gt $Max) { $all = $all[($all.Count - $Max)..($all.Count - 1)] }
  $all
}

# 读整个日志环：从位置 0（环内最老的行）起每次至多 64 KiB，读到没有新行为止（环 256 KiB，最多 16 次）。返回正文。
function Read-HrxLogRing {
  $pos = [UInt64]0
  $sb = [Text.StringBuilder]::new()
  for ($i = 0; $i -lt 16; $i++) {
    $r = Send-KsProperty $propLog ([BitConverter]::GetBytes($pos)) (65536)
    $err = Get-HrxStructError $r.Bytes $logVersion $logSize
    if ($err -ne '') { throw $err }
    $next = [BitConverter]::ToUInt64($r.Bytes, 8)
    if ($r.Returned -gt $logSize) { [void]$sb.Append([Text.Encoding]::ASCII.GetString($r.Bytes, $logSize, $r.Returned - $logSize)) }
    if ([BitConverter]::ToUInt32($r.Bytes, 16) -eq 0 -or $next -eq $pos) { break }
    $pos = $next
  }
  $sb.ToString()
}

# 取 READY 并打印三行（Get-ReadyLines）；驱动没有这个属性（旧版）或回包不符时打印一行原因，不中止调用它的命令。
function Write-ReadyLines {
  try {
    $r = Send-KsProperty $propReady $null $readySize $ksPropGet
  } catch {
    Write-Output "verdict: not available ($($_.Exception.Message))"
    return
  }
  $err = Get-ReadyStructError $r.Bytes
  if ($err -ne '') {
    Write-Output "verdict: not available ($err)"
    return
  }
  Get-ReadyLines $r.Bytes
}

# 打印 PHY 的出参：汇总与已经执行的每一步。失败步之后尚未执行的表项不打印，避免把全 0
# 的占位结果当作成功。字段布局与 HRX_DIAG_PHY / HRX_DIAG_PHY_STEP 一致。
function Show-Phy([byte[]]$Data) {
  $result = [BitConverter]::ToUInt32($Data, 8)
  $done = [BitConverter]::ToUInt32($Data, 12)
  $failed = [BitConverter]::ToUInt32($Data, 16)
  $count = [BitConverter]::ToUInt32($Data, 32)
  $refHz = [BitConverter]::ToUInt32($Data, 36)
  $phy = [BitConverter]::ToUInt32($Data, 40)
  $sram = [BitConverter]::ToUInt32($Data, 44)
  $name = Get-StatusName $result
  $suffix = $(if ($name -ne '') { " ($name)" } else { '' })
  Write-Output 'hrxdiag phy'
  Write-Output ('  result 0x{0:X8}{1}' -f $result, $suffix)
  Write-Output ('  steps             : {0} done of {1} planned; reference {2} Hz' -f $done, $count, $refHz)
  Write-Output ('  PHY_CONFIG        : 0x{0:X8} (PHY_RESET {1}, PHY_PDDQ {2}, HDMI_DISABLE {3}; want 0 0 0)' -f `
    $phy, ($phy -band 1), (($phy -shr 1) -band 1), (($phy -shr 8) -band 1))
  Write-Output ('  SYS_GRF 0x384     : 0x{0:X8} (HDMIRXPHY_SRAM_INIT_DONE {1}, want 1)' -f $sram, (($sram -shr 10) -band 1))
  if ($failed -ne 0) {
    Write-Output ('  failed step {0}   : offset 0x{1:X}, want 0x{2:X8}, read 0x{3:X8}' -f `
      $failed, [BitConverter]::ToUInt32($Data, 20), [BitConverter]::ToUInt32($Data, 24), [BitConverter]::ToUInt32($Data, 28))
  }
  $executed = [int]$done + $(if ($failed -ne 0) { 1 } else { 0 })
  if ($executed -gt 64) { $executed = 64 }
  for ($i = 0; $i -lt $executed; $i++) {
    $b = 48 + $i * $phyStepSize
    $kind = [BitConverter]::ToUInt32($Data, $b)
    $block = [BitConverter]::ToUInt32($Data, $b + 4)
    $off = [BitConverter]::ToUInt32($Data, $b + 8)
    $mask = [BitConverter]::ToUInt32($Data, $b + 12)
    $value = [BitConverter]::ToUInt32($Data, $b + 16)
    $status = [BitConverter]::ToUInt32($Data, $b + 20)
    $written = [BitConverter]::ToUInt32($Data, $b + 24)
    $read = [BitConverter]::ToUInt32($Data, $b + 28)
    $extra = [BitConverter]::ToUInt32($Data, $b + 32)
    $wait = [BitConverter]::ToUInt32($Data, $b + 36)
    $kindName = $(if ($kind -lt $phyKinds.Count) { $phyKinds[$kind] } else { "kind $kind" })
    $blockName = $(if ($block -lt $phyBlocks.Count) { $phyBlocks[$block] } else { "block $block" })
    $stateName = $(if ($status -lt $phyStepStates.Count) { $phyStepStates[$status] } else { "status $status" })
    if ($kind -eq 6) {
      Write-Output ('  step {0,2} PHY_WRITE PHY[0x{1:X4}] value 0x{2:X4}, wrote 0x{3:X4}, read 0x{4:X8}, extra 0x{5:X8}, wait {6} ms: {7}' -f `
        ($i + 1), $off, $value, $written, $read, $extra, $wait, $stateName)
    } else {
      Write-Output ('  step {0,2} {1,-12} {2}+0x{3:X} mask 0x{4:X8} value 0x{5:X8}, wrote 0x{6:X8}, read 0x{7:X8}, extra 0x{8:X8}, wait {9} ms: {10}' -f `
        ($i + 1), $kindName, $blockName, $off, $mask, $value, $written, $read, $extra, $wait, $stateName)
    }
  }
}

# ---- 主流程 ----------------------------------------------------------------------------------------------------------------
# 用法先于设备查找核对：-Help、没有命令与用法错误不以 3 退出，与设备是否在场无关。
# $Count 的缺省值是 -1（未给）：probe 的次数缺省 1、edid write 的档位缺省 0，各命令自己补。
$usageBad = $false
switch ($Command) {
  'state' { }
  'log'   { }
  'power' { if ($Arg -ne 'on' -and $Arg -ne 'off') { $usageBad = $true } }
  'probe' { if ($Arg -ne '0' -and $Arg -ne '1') { $usageBad = $true }
            if ($Count -lt 0) { $Count = 1 }
            if ($Count -lt 1) { $usageBad = $true } }
  'edid'  { if ($Arg -ne 'write' -and $Arg -ne 'read') { $usageBad = $true }
            if ($Arg -eq 'write') {
              if ($Count -lt 0) { $Count = 0 }
              if ($Count -gt 1) { $usageBad = $true }
            } }
  'hpd'   { if ($Arg -ne 'on' -and $Arg -ne 'off') { $usageBad = $true } }
  '5v'    { }
  'signal' { if ($Arg -ne '') { $usageBad = $true } }
  'frame'  { if ($Arg -ne '' -and $Arg -ne 'stats' -and $Arg -ne 'compare') { $usageBad = $true } }
  'audio' { if ($Arg -ne '') { $usageBad = $true } }
  'ready' { if ($Arg -ne '') { $usageBad = $true } }
  'events' { if ($Arg -ne '') { $usageBad = $true } }
  'dump'  { if ($Arg -ne '') { $usageBad = $true } }
  'debug' { if ($Arg -eq 'on') {
              if ($Count -lt 0) { $Count = 10 }
              if ($Count -lt 1 -or $Count -gt $debugMaxSec) { $usageBad = $true }
            } elseif ($Arg -ne '' -and $Arg -ne 'off') { $usageBad = $true } }
  'ddc'   { if ($Arg -ne '' -and $Arg -ne 'reset') { $usageBad = $true } }
  'phy'   { }
  'replug' { if ($Arg -notmatch '^[0-9]+$') { $usageBad = $true }
             if ($Count -lt 0) { $Count = 0 }
             if ($Count -gt 5) { $usageBad = $true } }
  default { $usageBad = $true }
}
if ($Help -or $Command -eq '' -or $usageBad) {
  Show-Help
  if ($Command -eq '' -or $Help) { exit 0 }
  exit 1
}

$script:devicePath = Find-DevicePath
if ($null -eq $script:devicePath) {
  Write-Output 'hrxdiag: device not found (ACPI\RKCP3008)'
  exit 3
}

if ($Command -eq 'state') {
  $r = Send-KsProperty $propState $null $stateSize
  Assert-HrxStruct $r.Bytes $stateVersion $stateSize
  # 另取一次 5V 的实时采样（只读，不需要管理员）；取不到时 Show-State 标明快照的来源。
  $liveFivev = $null
  try {
    $liveFivev = (Send-KsProperty $propFivev $null $fivevSize $ksPropGet).Bytes
  } catch {
    $liveFivev = $null
  }
  Show-State $r.Bytes $liveFivev
  Write-ReadyLines
  exit 0
}

# ready：属性 READY（GET，无入参），出参 HRX_DIAG_READY（版本 2 为 808 字节，旧驱动的版本 1 为 688 字节）。打印驱动的
# 就绪结论一行、最近一秒的交帧读数一行与结论的数值一行（readycode），版本 2 另打印计数一行；只读，不需要管理员，
# 不访问硬件。结论为就绪（Code 0）时以 0 退出，否则以 2 退出。
if ($Command -eq 'ready') {
  try {
    $r = Send-KsProperty $propReady $null $readySize $ksPropGet
  } catch {
    Write-Output "hrxdiag ready: $($_.Exception.Message)"
    exit 1
  }
  $err = Get-ReadyStructError $r.Bytes
  if ($err -ne '') {
    Write-Output $err
    exit 1
  }
  Get-ReadyLines $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, $rdOff.Code) -eq 0) { exit 0 }
  exit 2
}

# events：属性 EVENTS（GET，无入参），出参 HRX_DIAG_EVENTS（2192 字节）。打印计数一行、events count= total= now=
# 一行与每项状态转换一行（Get-EventLines）；只读，不需要管理员，不访问硬件。请求失败时以 1 退出，否则 0。
if ($Command -eq 'events') {
  try {
    $r = Send-KsProperty $propEvents $null $eventsSize $ksPropGet
  } catch {
    Write-Output "hrxdiag events: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $eventsVersion $eventsSize
  Get-EventLines $r.Bytes
  exit 0
}

# debug [on <秒>|off]：属性 DEBUG（GET，入参 4 字节秒数：on 为秒数，off 为 0，不带参数为 0xFFFFFFFF 只查询），出参
# HRX_DIAG_DEBUG（24 字节）。打印一行说明与 debugstate 一行。开与关要管理员（被拒时请求失败，以 1 退出）。
if ($Command -eq 'debug') {
  $sec = $(if ($Arg -eq 'on') { [uint32]$Count } elseif ($Arg -eq 'off') { 0u } else { $debugQuery })
  try {
    $r = Send-KsProperty $propDebug ([BitConverter]::GetBytes([uint32]$sec)) $debugSize $ksPropGet
  } catch {
    Write-Output "hrxdiag debug $($Arg): $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $debugVersion $debugSize
  if ([BitConverter]::ToUInt32($r.Bytes, $dbOff.Active) -ne 0) {
    Write-Output ('debug: on, {0} ms left; the driver log gets D lines: signal.dump raw/avi when the raw reading changes, pin.dump stages and audio.dump level every second' -f `
      [BitConverter]::ToUInt32($r.Bytes, $dbOff.RemainingMs))
  } else {
    Write-Output 'debug: off'
  }
  Get-DebugLine $r.Bytes
  exit 0
}

# replug <低电平毫秒> [变体]：属性 REPLUG（GET，入参 8 字节：低电平毫秒 + 变体号），出参
# HRX_DIAG_REPLUG（64 字节）。由信号线程执行一次 HPD 脉冲（撤销不短于 143 ms、写变体 EDID 并
# 两遍回读、置 HPD），驱动等失锁/重锁/就绪后返回。开关 HdmiRxEnable 为 0（没有信号线程）时
# 驱动拒绝（STATUS_DEVICE_NOT_READY）；同时另一个 replug 在进行时返回 STATUS_DEVICE_BUSY。
if ($Command -eq 'replug') {
  $lowMs = [uint32]$Arg
  $variant = [uint32]$(if ($Count -lt 0) { 0 } else { $Count })
  $extra = New-Object byte[] 8
  [BitConverter]::GetBytes($lowMs).CopyTo($extra, 0)
  [BitConverter]::GetBytes($variant).CopyTo($extra, 4)
  try {
    $r = Send-KsProperty $propReplug $extra $replugSize $ksPropGet
  } catch {
    Write-Output "hrxdiag replug $Arg $variant`: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $replugVersion $replugSize
  Show-Replug $r.Bytes "$Arg $variant"
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# dump：一次取齐只读的诊断读数。各段的命令在本进程里以 & <本脚本> 运行（它的 exit 只结束它自己，退出码在
# $LASTEXITCODE；另起 pwsh 每次 0.4～4 秒），每段 "dump: <段> begin" … "dump: <段> end exit=<该段的退出码>"，
# 某段抛出终止错误时写一行原因、退出码记 1，不中止其余各段。最后一段是日志环的末 200 行。日志环读不出时以 1 退出，
# 否则 0。
if ($Command -eq 'dump') {
  foreach ($a in @(@('state'), @('signal'), @('ready'), @('5v'), @('ddc'), @('frame', 'stats'), @('audio'), @('events'))) {
    $name = $a -join '-'
    Write-Output "dump: $name begin"
    $global:LASTEXITCODE = 0
    try {
      & $PSCommandPath @a *>&1 | ForEach-Object { "$_" }
      $code = $LASTEXITCODE
    } catch {
      Write-Output "hrxdiag $($a -join ' '): $($_.Exception.Message)"
      $code = 1
    }
    Write-Output "dump: $name end exit=$code"
  }
  Write-Output 'dump: log-tail begin'
  $code = 0
  try {
    Get-LogTailLines (Read-HrxLogRing) $logTailMax
  } catch {
    Write-Output "hrxdiag log: $($_.Exception.Message)"
    $code = 1
  }
  Write-Output "dump: log-tail end exit=$code"
  exit $code
}

# power on|off：GET 属性 POWER（入参 1 上电、0 下电），出参 HRX_DIAG_POWER（结果与失败步）。
# 请求被系统拒绝（不是管理员、参数不符一类）时打 Win32 错误并以 1 退出；驱动已执行的
# 上电与下电把返回值放进 Result，属性请求本身成功，结果非成功时以 1 退出。
if ($Command -eq 'power') {
  $val = [uint32]($(if ($Arg -eq 'on') { 1 } else { 0 }))
  try {
    $r = Send-KsProperty $propPower ([BitConverter]::GetBytes($val)) $powerSize
  } catch {
    Write-Output "hrxdiag power $($Arg): $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $powerVersion $powerSize
  Show-Power $r.Bytes $Arg
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# probe <0|1> [次数]：属性 PROBE（GET 带入参模式），出参 HRX_DIAG_PROBE。循环逐次发送与
# 打印，最后汇总（全部成功与否、模式 1 的 11 个读数在各次之间是否相同）。
if ($Command -eq 'probe') {
  $mode = [uint32]$Arg
  $st = @{ AnyFail = $false; FirstReads = $null; SameReads = $true }
  for ($run = 1; $run -le $Count; $run++) {
    try {
      $r = Send-KsProperty $propProbe ([BitConverter]::GetBytes($mode)) $probeSize $ksPropGet
    } catch {
      Write-Output "probe $run of ${Count}: $($_.Exception.Message)"
      $st.AnyFail = $true
      break
    }
    Assert-HrxStruct $r.Bytes $probeVersion $probeSize
    Show-ProbeRun $r.Bytes $run $Count $mode $st
  }
  if ($st.AnyFail) {
    Write-Output "probe: $Count run(s) requested, FAILURE"
    exit 1
  }
  Write-Output "probe: $Count run(s), all ok"
  if ($mode -eq 1 -and $Count -ge 2) {
    Write-Output ('11 readings identical across {0} runs: {1}' -f $Count, $(if ($st.SameReads) { 'yes' } else { 'NO' }))
  }
  exit 0
}

# edid write [档位] / edid read：属性 EDID_WRITE（入参档位）与 EDID（无入参），两者都是 GET，
# 出参 HRX_DIAG_EDID（280 字节，版本 2）。write 打印结果与第一个不符的偏移，回读一致（Result 为 0）
# 时退出码 0；read 打印 256 字节（每行 16 字节）与解码，退出码 0。
# 打印 256 字节的行：每行 16 字节，行首是该行第一个字节的偏移（四位十六进制，与十六进制
# 正文同一进制；旧版写成 00、160、320……，是行号乘 16 之后又拼了一个 0）。
function Show-EdidRows([byte[]]$Buf, [int]$Base) {
  for ($row = 0; $row -lt 16; $row++) {
    $line = ('  {0:X4}:' -f ($row * 16))
    for ($k = 0; $k -lt 16; $k++) {
      $line += ' {0:X2}' -f $Buf[$Base + $row * 16 + $k]
    }
    Write-Output $line
  }
}

# EDID 的解码：头、两块校验和、制造商与产品码、版本、输入、显示器名称、范围限制、
# 首选时序与 CTA 扩展块的 VIC 表与 TMDS 上限（字段含义见 controller\design.md 的
# "HRX-CAP-CTRL-EDID"一节与 controller\platform.md 的"EDID 与 CTA-861"）。
# 取字节用内层函数（函数把单个返回值还原为字节本身；脚本块的 .Invoke 包成集合，
# 不能直接进算术运算）。
function Show-EdidDecode([byte[]]$Buf, [int]$Base) {
  # 取字节并转 int：byte 参与移位仍按 byte 运算，高位会丢失（如 0x71 左移 8 位得 0）。
  function Get-Ed([int]$i) { [int]$Buf[$Base + $i] }
  $headOk = ((Get-Ed 0) -eq 0x00) -and ((Get-Ed 7) -eq 0x00)
  foreach ($i in 1..6) { if ((Get-Ed $i) -ne 0xFF) { $headOk = $false } }
  Write-Output ('  header 00 FF x6 00 : {0}' -f $(if ($headOk) { 'ok' } else { 'BAD' }))
  foreach ($blk in 0, 1) {
    $sum = 0
    for ($i = 0; $i -lt 128; $i++) { $sum = ($sum + (Get-Ed ($blk * 128 + $i))) -band 0xFF }
    Write-Output ('  block {0} checksum   : {1}' -f $blk, $(if ($sum -eq 0) { 'ok (sum 0 mod 256)' } else { "BAD (sum $sum)" }))
  }
  $mfr = ([uint16](Get-Ed 8) -shl 8) -bor [uint16](Get-Ed 9)
  $name = ''
  foreach ($i in 10, 5, 0) { $name += [char]((($mfr -shr $i) -band 0x1F) + 64) }
  $prod = [BitConverter]::ToUInt16($Buf, $Base + 10)
  Write-Output ('  manufacturer / product: {0}, code {1} (0x{2:X4})' -f $name, $prod, $prod)
  Write-Output ('  version             : EDID {0}.{1}, input {2}' -f (Get-Ed 18), (Get-Ed 19),
    $(if (((Get-Ed 20) -band 0x80) -ne 0) { 'digital' } else { 'analog' }))
  $nameDesc = ''
  for ($i = 95; $i -le 107; $i++) {
    $c = Get-Ed $i
    if ($c -ge 0x20 -and $c -le 0x7E) { $nameDesc += [char]$c }
  }
  Write-Output ('  monitor name        : {0}' -f $nameDesc.Trim())
  Write-Output ('  range limits        : {0}-{1} Hz, {2}-{3} kHz, pixel clock cap {4} MHz' -f `
    (Get-Ed 113), (Get-Ed 114), (Get-Ed 115), (Get-Ed 116), ((Get-Ed 117) * 10))
  $clk10 = [BitConverter]::ToUInt16($Buf, $Base + 54)
  $hAct = (((Get-Ed 58) -shr 4) -shl 8) -bor (Get-Ed 56)
  $vAct = (((Get-Ed 61) -shr 4) -shl 8) -bor (Get-Ed 59)
  Write-Output ('  preferred timing    : {0} x {1}, {2} MHz (clock byte {3})' -f $hAct, $vAct, ($clk10 / 100), $clk10)
  Write-Output ('  extension blocks    : {0}' -f (Get-Ed 126))
  # CTA 扩展块：数据块集合里的 VIC 表（标签 2）与厂商数据块（标签 3，HDMI OUI 000C03 的
  # TMDS 上限，HDMI 论坛 OUI C45DD8 的字符率上限）。
  $cta = 128
  if ((Get-Ed $cta) -ne 0x02) { return }
  $dtdOff = Get-Ed ($cta + 2)
  $off = 4
  while ($off -lt $dtdOff) {
    $tagLen = Get-Ed ($cta + $off)
    $tag = ($tagLen -shr 5) -band 0x7
    $len = $tagLen -band 0x1F
    if ($tag -eq 2 -and $len -gt 0) {
      $vics = @()
      for ($i = 0; $i -lt $len; $i++) {
        $svd = Get-Ed ($cta + $off + 1 + $i)
        $vic = $svd -band 0x7F
        $native = if (($svd -band 0x80) -ne 0) { ' (native)' } else { '' }
        $vics += ('{0}{1}' -f $vic, $native)
      }
      Write-Output ('  CTA VIC list        : {0}' -f ($vics -join ', '))
    } elseif ($tag -eq 3 -and $len -ge 5) {
      # OUI 三个字节低字节在前（载荷的第 1..3 字节）：000C03 = HDMI、C45DD8 = HDMI 论坛。
      $oui = [uint32](Get-Ed ($cta + $off + 1)) -bor ([uint32](Get-Ed ($cta + $off + 2)) -shl 8) -bor ([uint32](Get-Ed ($cta + $off + 3)) -shl 16)
      if ($oui -eq 0x000C03 -and $len -ge 7) {
        Write-Output ('  HDMI VSDB           : OUI 000C03, TMDS cap {0} MHz' -f ((Get-Ed ($cta + $off + 7)) * 5))
      } elseif ($oui -eq 0xC45DD8 -and $len -ge 7) {
        Write-Output ('  HDMI forum block    : OUI C45DD8, version {0}, char rate cap {1} MHz, SCDC present {2}' -f `
          (Get-Ed ($cta + $off + 4)), ((Get-Ed ($cta + $off + 5)) * 5), $(if (((Get-Ed ($cta + $off + 6)) -band 0x80) -ne 0) { 'yes' } else { 'no' }))
      }
    }
    $off += 1 + $len
  }
}

if ($Command -eq 'edid') {
  if ($Arg -eq 'write') {
    try {
      $r = Send-KsProperty $propEdidWrite ([BitConverter]::GetBytes([uint32]$Count)) $edidWriteSize
    } catch {
      Write-Output "hrxdiag edid write $Count`: $($_.Exception.Message)"
      exit 1
    }
    Assert-HrxStruct $r.Bytes $edidWriteVersion $edidWriteSize
    Show-EdidWrite $r.Bytes $Count
    if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
    exit 1
  }
  # edid read
  try {
    $r = Send-KsProperty $propEdid $null $edidSize $ksPropGet
  } catch {
    Write-Output "hrxdiag edid read: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $edidVersion $edidSize
  Show-EdidRead $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# hpd on|off：属性 HPD（GET 带入参，1 置位、0 撤销），出参 HRX_DIAG_HPD（16 字节：结果与
# 操作后的电平）。置位要求 EDID 已写入，距最近一次撤销不足 143 ms 时驱动侧补足等待。
if ($Command -eq 'hpd') {
  $val = [uint32]($(if ($Arg -eq 'on') { 1 } else { 0 }))
  try {
    $r = Send-KsProperty $propHpd ([BitConverter]::GetBytes($val)) $hpdSize
  } catch {
    Write-Output "hrxdiag hpd $($Arg): $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $hpdVersion $hpdSize
  Show-Hpd $r.Bytes $Arg
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# 5v：属性 FIVEV（GET，无入参），出参 HRX_DIAG_FIVEV（68 字节：结果、去抖结论、采样、
# 中断计数与是否轮询）。未上电或采样失败（Result 非 0）时以 1 退出。
if ($Command -eq '5v') {
  try {
    $r = Send-KsProperty $propFivev $null $fivevSize $ksPropGet
  } catch {
    Write-Output "hrxdiag 5v: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $fivevVersion $fivevSize
  Show-Fivev $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, 64) -eq 0) { exit 0 }
  exit 1
}

# signal：属性 SIGNAL（GET，无入参），出参 HRX_DIAG_SIGNAL（版本 2 为 536 字节：状态机状态、失败计数、
# 信号描述、原始读数、三个锁定条件、信号源属性与交叉核对；旧驱动的版本 1 为 224 字节，同样解码）。
# 只读，不需要管理员。结果非 0（未上电、闸被占、读数失败）时以 1 退出；结果成功时按锁定与否以 0 或 2 退出
# （design.md 与 reference.md 的命令表），取的是摘要行用的 Signal.Locked，二者始终一致。
if ($Command -eq 'signal') {
  try {
    $r = Send-KsProperty $propSignal $null $signalSize $ksPropGet
  } catch {
    Write-Output "hrxdiag signal: $($_.Exception.Message)"
    exit 1
  }
  $sigVer = [BitConverter]::ToUInt32($r.Bytes, 0)
  if ($sigVer -eq 1) { Assert-HrxStruct $r.Bytes 1 $signalV1Size } else { Assert-HrxStruct $r.Bytes $signalVersion $signalSize }
  Show-Signal $r.Bytes
  Write-ReadyLines
  if ([BitConverter]::ToUInt32($r.Bytes, $siOff.Result) -ne 0) { exit 1 }
  if ([BitConverter]::ToUInt32($r.Bytes, $siSig + 0) -ne 0) { exit 0 }
  exit 2
}

# frame [stats|compare]：属性 FRAME（GET 带入参模式：stats 用 0，compare 用 2，缺省用 1），出参 HRX_DIAG_FRAME（616
# 字节）。模式 0 不需要管理员，只打印计数、分段耗时直方图与缓冲池现状；模式 1 需要管理员（请求被
# 系统拒绝时打 Win32 错误并以 1 退出），导出成功时把 .bin 转成同名 .bmp；模式 2 另导出第二块并逐字节比三份转换。退出码按驱动结果给：
# 结果为 0 时 0，否则 1；回包不足 616 字节（出参不完整，不解码）与 .bin 转 .bmp 失败（原因打印一行）也是 1。
if ($Command -eq 'frame') {
  $stats = ($Arg -eq 'stats')
  $compare = ($Arg -eq 'compare')
  $mode = [uint32]($(if ($stats) { 0 } elseif ($compare) { 2 } else { 1 }))
  try {
    $r = Send-KsProperty $propFrame ([BitConverter]::GetBytes($mode)) $frameSize
  } catch {
    Write-Output "hrxdiag frame: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $frameVersion $frameSize
  $short = Get-HrxFrameShortError $r.Returned $frameSize
  if ($short -ne '') {
    Write-Output $short
    exit 1
  }
  Show-Frame $r.Bytes
  $result = [BitConverter]::ToUInt32($r.Bytes, $frOff.Result)
  if ($result -ne 0) { exit 1 }
  if ($compare) {
    $verdict = Test-HrxFrameCompare $r.Bytes
    foreach ($l in $verdict.Lines) { Write-Output $l }
    exit $verdict.Exit
  }
  if (-not $stats) {
    $binPath = Get-HrxFramePath $r.Bytes $frOff.FilePath
    if ($binPath -ne '') {
      # Convert-HrxFrameBmp 先打印原因再返回布尔值：取输出末尾的布尔值判断成败；整段输出
      # 写在 if 的条件里会被当成非空数组，-not 恒为假（Get-HrxStructError 注释里的同一陷阱）。
      $conv = @(Convert-HrxFrameBmp $binPath `
        ([BitConverter]::ToUInt32($r.Bytes, $frOff.Width)) ([BitConverter]::ToUInt32($r.Bytes, $frOff.Height)) `
        ([BitConverter]::ToUInt32($r.Bytes, $frOff.StoreFormat)) ([BitConverter]::ToUInt32($r.Bytes, $frOff.YStride)))
      if (-not $conv[-1]) { exit 1 }
    }
  }
  exit 0
}

# audio：属性 AUDIO（GET，无入参），出参 HRX_DIAG_AUDIO（96 字节：接收控制器音频的最近一次
# 读数）。只读，不需要管理员，不访问硬件，Result 恒为 0；有效时以 0 退出，无效以 2 退出。
if ($Command -eq 'audio') {
  try {
    $r = Send-KsProperty $propAudio $null $audioSize $ksPropGet
  } catch {
    Write-Output "hrxdiag audio: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $audioVersion $audioSize
  Show-Audio $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, $auOff.Valid) -ne 0) { exit 0 }
  exit 2
}

# phy：属性 PHY（GET，无入参）。5V 去抖为有才执行，返回每一步与最终的 PHY/SRAM 状态。
if ($Command -eq 'phy') {
  try {
    $r = Send-KsProperty $propPhy $null $phySize $ksPropGet
  } catch {
    Write-Output "hrxdiag phy: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $phyVersion $phySize
  Show-Phy $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# ddc reset：属性 DDC_RESET（GET，无入参），出参 104 字节。复位与恢复核对都成功才以 0 退出。
if ($Command -eq 'ddc' -and $Arg -eq 'reset') {
  try {
    $r = Send-KsProperty $propDdcReset $null $ddcResetSize $ksPropGet
  } catch {
    Write-Output "hrxdiag ddc reset: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $ddcResetVersion $ddcResetSize
  Show-DdcReset $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# ddc：属性 DDC（GET，无入参），出参 HRX_DIAG_DDC（92 字节）。引脚读出且接收控制器一侧的结果
# 为成功时以 0 退出，否则 1（未上电时引脚照样打印）。
if ($Command -eq 'ddc') {
  try {
    $r = Send-KsProperty $propDdc $null $ddcSize $ksPropGet
  } catch {
    Write-Output "hrxdiag ddc: $($_.Exception.Message)"
    exit 1
  }
  Assert-HrxStruct $r.Bytes $ddcVersion $ddcSize
  Show-Ddc $r.Bytes
  if ([BitConverter]::ToUInt32($r.Bytes, 20) -ne 0 -and [BitConverter]::ToUInt32($r.Bytes, 8) -eq 0) { exit 0 }
  exit 1
}

# log [-Follow]
$pos = [UInt64]0
do {
  $r = Send-KsProperty $propLog ([BitConverter]::GetBytes($pos)) (65536)
  Assert-HrxStruct $r.Bytes $logVersion $logSize
  $next = [BitConverter]::ToUInt64($r.Bytes, 8)
  $lines = [BitConverter]::ToUInt32($r.Bytes, 16)
  Show-Log $r.Bytes $r.Returned
  $pos = $next
  if (-not $Follow) { break }
  if ($lines -eq 0) { Start-Sleep -Milliseconds 500 }
} while ($true)
exit 0
