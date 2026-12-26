# 解码探针的测试

本文件写 vdecprobe 的构建自测、电脑上的运行、开发板运行步骤、每个 `TEST` 名的含义与期望的读数，以及判读表。判据的道理见 [design.md](design.md)。

## 单元测试

`vdecprobe_test` 是探针纯逻辑部分的主机单测：码流生成、NAL 与参数集解析、DXVA 填写、MF 向量的重解与拒绝计数判定，不调 `D3DKMT*`，电脑上不安装本驱动也能运行。它只编 x64，构建脚本编完立即运行一遍，失败即构建失败；输出存 `mesa\tests\out\x64\vdecprobe_test.txt`。用例覆盖码流生成（`vdecprobe_gen.h`）、参数集解析、片头与 DPB、DXVA 填写（`vdecprobe_h264.h`）、四段 MF 向量（`vdecprobe_vectors.h`），以及按 DXVA 约定排每帧码流的 `VphPackPicture`（`h264-pack-<段>` 四项逐帧核对排好的长度、片的位置与 NAL 内容，`h264-pack-errors` 核对容量不够、位置不是起始码与片超出码流三种输入），MF 向量的源图样与按宏块比对（`vec-pattern`：图样取值按定义手算；移动 8 列的方块恰好让 4 个宏块超限；系统解码器解不出码流时的整帧输出 CRC32 为 `0xD73B6B29`、300 个宏块全部超限），VP9 的超帧拆分、非压缩头解析与 DXVA 填写（`vdecprobe_vp9.h`：关键帧、帧间帧、intra_only、tile 列数、帧标记与超帧索引的坏输入）与三段向量逐帧的重解（`vp9-vectors`），HEVC 的 NAL/SPS/PPS、片头、POC、参考集、表面与 DXVA 填写（`vdecprobe_hevc.h`）与三段向量逐帧的重解（`hevc-vectors-hevc-main-320x240`、`-1280x720`、`-main10-320x240`），以及外部 VP9 关键帧写表的 164 条往返与错误输入（`vp9-regs-text`），以及紧凑 10 位的拆包（`vp9-unpack10`：手排的 8 个样本，与开发板实测的 10 位关键帧亮度、色度第 0 行前 32 字节，期望值取参照解码器同一位置的样本），以及 `-d3d11vp` 的 CPU 参照与图样（`vdecprobe_vp.h` 纯函数：BT.601 与 BT.709 有限范围的黑、白、75% 色条各一值手算 `vp-matrix-601-limited`/`vp-matrix-709-limited`，全幅 `vp-matrix-full-range`/`vp-matrix-601-full`/`vp-matrix-709-full`，十种块色在四种矩阵/范围组合下往返逐通道差 ≤2 的 `vp-roundtrip`，P010 的 `vp-p010`，图样块色与旋转/镜像坐标逆变换的 `vp-pattern-mapback`，半浮点与 10 位换算的 `vp-f16-r10`，线性光输出的参照按纯 2.2 次幂换算的 `vp-gamma22-linear`（`VprGamma22ToLinear8`：开发板实测 128 读到 56、191 读到 135，另有 0、255、64），亮度与对比度滤镜在 RGB 上先缩放后相加、夹到 0..1 的 `vp-filter-rgb`（`VprFilterRgb`），以及输出里块中心的判定与图样色序错位的 `vp-block-center`（`VprIsBlockCenter`：一比一、放大 2 倍、缩小到 1/2 各取哪个像素）。拒绝计数判定直接包含 `vdecprobe.c` 的同一个纯函数，覆盖开发板实测 `15 -> 16`、不动、跳变、32 位回绕与回绕前的正常加一。`-d3d9caps` 的期望 GUID 表（`vdecprobe_d3d9.h` 的纯逻辑段）按开发板实测的 `VIDEO_STATE`（版本 2、104 字节、`nodes` 3、`VideoEnable` 1、`Running` 1）与三个开关逐项核对：六个 profile 全报；`-expect-av1` 未给时 AV1 只记"允许报出"；`-expect-av1 off`、`-expect-h264 off`、`-expect-hevc off` 各去掉对应的位；版本 1（64 字节、`nodes` 2）与 `nodes` 2 时没有 AV1；`VideoEnable` 0 与 `Running` 0 时一位都不报；版本 2 却只有 64 字节、以及版本 0 的读数不被认。另按六个 profile 逐项核对解码目标格式与 `ConfigBitstreamRaw`（`d3d9-caps-row-*`）。不给 `-expect-av1` 时按节点名推 AV1 期望（`av1-expect-*`，同一纯逻辑段的 `VpAv1ExpectFromNodes`）按开发板实测的四种节点表核对：`VDPU381`/2、`VDPU981`/2、`VEPU580`/3 与 `VDPU381`/2、`VDPU981`/2 期望报出，`VDPU381`/2、`VEPU580`/3（AV1 关、编码开，节点数同样是 3）与没有视频节点（`VideoEnable` 0）期望不报；名字对而引擎类型为 3 时也不报。`GetDecoderDeviceGuids` 结果的判定（`d3d9-guids-*`，`Vpd9GuidsJudge`）：预期全不报时开发板实测的 `0x80004005` 与"成功且 0 个"都判通过、依赖列表的项跳过，预期有报出时 `0x80004005` 判失败。`-load` 的秒数解析直接包含 `vdecprobe.c` 的同一个纯函数，覆盖 30、下界 1、上界 600、0、601、负数、非数字与缺值八项（`load-seconds-*`）。当前输出 `RESULT pass=315 fail=0 exit=0`。

VP8 与 JPEG 的 Host 解析另有十项用例（`vdecprobe_vp8.h`、`vdecprobe_jpeg.h` 的纯逻辑段，单测不链寄存器库）：`vp8-header-scan` 把 18 段各前两帧的帧头读数（帧标记、第一分区长度、帧头结束时已移出的位数与布尔解码器的窗口与区间、DCT 分区数、量化与滤波）与生成脚本 `vdecprobe_vp8_gen.py` 自带的布尔解码器的解析逐项比（两份实现：C 一遍、Python 一遍；例：001 第 0 帧 `fps 649`、`bits 1145`、`0x80`、`0xF6`，第 1 帧 `263`、`684`、`0x16`、`0x91`）；`vp8-all-frames` 走完内置的 172 帧，核帧标记与参考号自洽、`refresh_entropy_probs` 为 0 的帧解完概率换回原值、显示帧 171 与摘要行数相同（018 第 5 帧隐藏）；`vp8-ref-update-copy`、`vp8-ref-update-key` 手算参考更新的次序；`vp8-reject` 核版本 4、缺起始码、第一分区越界、关键帧之前的帧间帧四种拒绝；`vp8-i420-md5` 核原生布局按 I420 拆开的 MD5；`jpeg-parse-vectors` 把十四张内置图的尺寸、分量数、采样与第一个 SOS 偏移与生成脚本的独立走读比，另核第一张的 `scanOffset[0]` 与数据头里的相同、两张带 DRI 的图取到重启间隔、不带 DHT 的一张不交霍夫曼表、渐进图记下四个扫描；`jpeg-reject-parse` 核缺 SOI、DQT 表号 4、DHT 表号 4、SOF 分量数 0、没有 SOS 五种拒绝；`jpeg-splice-big` 核 4096×4096 拼图的长度与 CRC32 与生成脚本相同（1,191,525 字节、`0x88521B26`）；`jpeg-chroma-psnr` 手算色度降采样与 PSNR。

`vdecvecgen` 重新生成 `vdecprobe_vectors.h` 时把每一帧参照与源图样逐宏块比，任一宏块平均差超过 8 就不写头文件、退出码 1（[design.md](design.md) 的"I_PCM 与 MF 向量的期望值"）。电脑上实测：现行设置写出四段（High 段一行为 `high 3 frame(s) 4367 byte(s) profile 100 entropy 0 t8x8 1`，第 0 帧 CRC32 `0x9BF94C9F`），把 High 段改回 CABAC 时停在 `high: reference frame 0 (display order) does not match the source pattern: 300 of 300 macroblock(s) differ by more than 8 on average`。

两核组的纯逻辑（`vdecprobe_mcore.h`）另有十七项用例：`mcore-plan-lead-64` 与 `mcore-plan-lead-1` 核对六次运行的段长与次序在不同 `-mcorelead` 作业数下给出的遍数、两个引擎启动数与每个上下文每帧的引擎（`64` 时六次的引擎 0 启动数为 66、66、66、64、64、66，引擎 1 为 3、3、4、8、8、8；`1` 时每次一遍）；`mcore-plan-engines-ab` 与 `mcore-plan-engines-ba` 核对次序 `AB`、`BA` 下先手全进引擎 0、后手全进引擎 1，段末之后的帧为 `VPM_ENGINE_NONE`；`mcore-plan-refused` 核对 `AA`、缺次序、`ab` 三种输入被拒且计划清空；`mcore-lead-passes` 核对"作业数 ÷ 段长向上取整、至少一遍、段长为 0 时为 0"的九种取值；`mcore-surfaces-unique` 核对六次运行用到的四段 H.264（表面号按计划生成的规则，段内第 n 帧用第 n 号）与三段 HEVC 向量（表面号取自向量头的 `CurrPic.Index7Bits`）的每帧输出面号互不相同；`mcore-surfaces-dup` 用设想值 `{0,1,0}` 核对回 0 与第一个重复的帧号 2；`mcorelead-64`、`-1`、`-512`、`-zero`、`-513`、`-negative`、`-text`、`-empty`、`-missing` 九项核对 `-mcorelead` 的解析（只有十进制整数 1～512 收，拒绝时原因写出输入原文）；另有 `mcore-layout` 核对 `rkgpu_video_state` 的总长等于共享头当前版本的长度（第 7 版 1,048 字节），以及两核组读的字段偏移（都在第 6 版的 392 字节之内：`Start` 28、`Fail` 36、`Timeout` 40、`VdecNode` 144、`Vd1Start` 272、`Vd1Fail` 280、`Vd1Timeout` 284、`Vd1Reset` 288、`Vd1Fault` 296、`Vd1Node` 304、`DecMcNodeInflightMax` 360、`DecMcPairStart` 364、`DecMcOrderHeld` 368、`DecMcOrderHeldMax` 372）；`mcore-precheck-board-v4` 用开发板实测的第 4 版读数（`Size` 168、`Version` 4、`Nodes` 2、`VdecNode` 1）判整组 `SKIP` 并写出版本 4 与 168 字节；`mcore-precheck-script` 核对版本 5、版本 6 而长度 264、`Vd1Node` 0 与 `Vd1Node` 2 而 `VdecNode` 1 四种读数与正常的一份；`mcore-run-verdict` 与 `mcore-run-verdict-wrap` 核对按次运行的三项（好的一次、两段都进引擎 0、没有成对的启动、vdec1 的故障、vdec0 多一次失败，以及累计计数 32 位回绕的一次）；`mcore-fault-verdict` 核对故障运行四判的八种输入（两种隔离成立，另六种各是一种不成立）。`mc-dispatch-board-1` 与 `mc-dispatch-board-5` 用开发板实测的两次运行核对 `dispatch` 的新判法（`VpmDispatchVerdict`）：第 1 次运行 vdec0 +64、vdec1 +5、提交 69、成对 +5，第 5 次运行 vdec0 +18、vdec1 +54、提交 72、成对 +54（成对增量取同次运行 `INFO` 行 `dec_mc_pair_start` 的读数差），两次都通过；`mc-dispatch-sum` 核对第一条不成立（vdec0 +60、vdec1 +8、提交 69，原因含 68 与 69）；`mc-dispatch-one-engine` 核对第二条（vdec0 +69、vdec1 +0）；`mc-dispatch-no-pair` 核对第三条（vdec0 +66、vdec1 +3、成对 +0）。`fault-landing-wrong` 与 `fault-landing-right` 核对坏帧落核的判定（`VpmLandingVerdict`，`VIDEO_STATE` 里只有 vdec1 一侧有页错误计数）：vdec0 页错误 +1、vdec1 +0 而预期 vdec1 时判"落错"（实际 vdec0），vdec0 +0、vdec1 +1 时判"落对"。`fault-first-match-vdec1` 与 `fault-first-match-vdec0` 用开发板实测的两行核对 `VpFaultFirstMatch` 只认 vdec0 的行：`video: vdec1 group …` 不匹配，`video: group …` 匹配。`fault-before-run` 与 `fault-line-access` 两项核对往前查"第一次"页错误中断行：七个用例的设备启动行、"第一次"行与每处页错误的故障行都是开发板实测原文，分别覆盖最后一次设备启动之后找到（行号 1）、那一行属于上一次启动、两个设备启动行之间没有、没有设备启动行、组号不同、读而不是写、每处页错误的故障行不算"第一次"行七种输入；`fault-line-access` 从故障行取出组号 1 与写访问；`fault-log-keep` 核对一次读出之后留下多少字节（`VpLogKeep`）：块在本次运行的第一条之前或正好在它结束整块留、越过一部分截掉超出的、整个在它之后（日志环把本次运行之前的日志整段覆盖，读的起点被夹到第一条之后）一个字节都不留，五种取值。`fault-landing-no-before` 核对运行前的 `VIDEO_STATE` 读不到时落核判不了（`VpmLandingFromState`）：`HaveBefore` 为 0、坏帧在 vdec1 上、`Vd1Fault` 的绝对计数为 0 时判不出落核，不得判成 vdec0、也不得判"落错"。`mcore-lead-poll` 核对紧循环的时限判定（`VpmPollExpired`）：199999 µs 未到期，200000 µs 到期，微秒数恒为 0 而读次数到 200000 时到期。合计 `RESULT pass=409 fail=0 exit=0`。RGA3 探针的纯逻辑（`vdecprobe_rga3.h`）另有十八项用例：`rga3-table-copy-128` 核对 `VpRga3CopyTable(128, 64, 512, 0x10000000, 0x10400000)` 的 48 个写值与参考写值逐个相等（逐字段的来源见 [design.md](design.md) 的"`-rga3`"一节）；`rga3-table-dual-1280` 核对 1280×720、行距 5120、`0x20000000→0x21000000` 的 48 个写值与同一字段来源参数化后的期望逐个相等（尺寸字段 `(720 << 16) | 1280`、行距字段 `0x500`、三对像素地址字段为两个基址与派生偏移；期望值按同一字段来源计算）；`rga3-table-refused` 核对参数越界的六种输入（行距不是 4 的倍数、行距小于宽度的 4 倍、宽或高为 0、宽或高超过 8176）与出参为空时返回 0 且 48 个值清 0；`rga3-priv-flags` 核对提交私有数据的头（单元 7、格式 `0x500`、48 条按偏移升序）与地址条目的标志（标志只在地址表内且取值非 0 的六条上；win1 的 `0x150` 取值为 0 时不置位、非 0 时置位；表外的 `0x120` 与 `0x1BC` 不置位）；`rga3-pattern` 核对输入图样的样本取值（前四个像素与最后一个像素 `FE FC 40 FF`，逐值按定义手算）；`rga3-classify-identical`、`-unchanged`、`-rb-swapped`、`-alpha-zero`、`-other` 五项各按一类输入核对读回的分类（`OTHER` 另核首差偏移 100），`rga3-classify-names` 核对分类的英文名；`rga3-find-src-board-rga3`、`rga3-find-src-board-rga3fault` 与 `rga3-find-src-none` 三项核对读回像素在源图里的定位（`VpRga3FindSrcPixel`：开发板实测的两次读回（R、G、B、A 依次为 0x98、0xE0、0x74、0xFF 与 0x00、0x80、0x20、0xFF）在 128×64、行距 512 的图样里是 (76,56) 与 (0,32)，期望坐标按图样的定义用脚本反解；填充值、全 0 与空指针找不到）；`rga3-state-layout` 核对本组按偏移读 `VIDEO_STATE` 第 9 版三段的偏移表（`Rg0Submit` 1240、`Rg0Start` 1248、`Rg0Fail` 1256、`Rg0Reset` 1264、`Rg0Reject` 1268、`Rg0Fault` 1272、`Rg0Node` 1280、`Rg1Submit` 1288、`Rg1Start` 1296、`Rg1Fail` 1304、`Rg1Reset` 1312、`Rg1Reject` 1316、`Rg1Fault` 1320、`Rg1Node` 1328、`Rg1InflightMax` 1332、`RgMcNodeInflightMax` 1336、`RgMcPairStart` 1340，总长 1352；结构的总长断言跟随共享头的当前版本）；`rga3-state-cores` 核对两核段的取数（在 1352 字节的出参缓冲里按第 9 版的偏移放读数，读出的两核 `Start`、`Fail`、`Reset`、`Reject`、`Fault`、`Node` 逐项相同）；`rga3-bad-tables` 核对 `-rga3reject` 的五张坏表与 `-rga3fault` 的肇事表（以 128×64 的好表为底每张只改一处，其余条目与头的其它字段都和好表相同；`Kind` 越界、`IOVA_RESV` 没有预留区地址、肇事地址为 0 与出参为空时拒绝生成；预留区区间是开发板实测的进程预留区 `[0x200000, 0x10200000)`（见 `docs/video/engine/validation/reference.md`），输入取区间中段 `0x08200000`（与探针计算的 `ResvVa` 同值，不是板测值），肇事地址取开发板实测的页错误地址 `0xFFC00000`）；`rga3-fault-delta` 核对增量判定（两核 `Reject` 的合计增量等于被拒的条数；肇事核只有一核的 `Fault` 加 1，两核都加或都不加时分不出；一轮隔离判肇事核 `Fault` 与 `Reset` 各加 1 且另一核 `Fail`、`Fault`、`Reset` 不变；各含 32 位回绕的一次）。IEP2 探针的纯逻辑（`vdecprobe_iep2.h`）另有八项用例：`iep2-table-i1o1t` 核对 `VpIep2Table(I1O1T, 64, 64, 地址[18])` 的 60 个写值与参考写值逐个相等（三个地址条目给的是探针自己的 ROI 与底场缓冲，逐字段的来源见 [design.md](design.md) 的"`-iep2`"一节），并核 60 个偏移与单测自写的一份清单逐个相等、地址条目的下标（`0x060` 在 5、`0x0C4` 在 22）；`iep2-table-bypass` 核对 BYPASS 一张只有 `0x040` 不同、值 `0x0002FF08`；`iep2-table-refused` 核对参数越界的六种输入（宽或高为 0、宽不是 4 的倍数、宽或高超过上限、模式不是两个之一）与地址表、出参为空时返回 0 且 60 个值清 0；`iep2-priv-flags` 核对提交私有数据的头（单元 8、格式 `0x600`、60 条按偏移升序、`UserSeq` 在 16400）与 18 个地址条目的标志（都带 `RKG_VID_REG_F_IOVA`；表外的 `0x030`、`0x0E0`、`0x17C` 不置位，ROI 取 0 时不置位）；`iep2-pattern` 核对两种输入图样的样本（均匀灰的四个位置与余量；BYPASS 的四个 Y 与四个 UV 样本，逐值按定义手算）；`iep2-classify` 核对三类分类（全等、一处不同且两处不同时取首差偏移、整块 `0xCC` 时 `UNCHANGED` 优先）与分类的英文名；`iep2-bad` 核对 `-iep2reject` 的四张坏表与 `-iep2fault` 的肇事表（以好表为底每张只改一处，其余条目、头的其它字段与用户序号都和好表相同；`Kind` 越界、`IOVA_RESV` 没有预留区地址、肇事地址为 0 与出参为空时拒绝生成）；`iep2-state-layout` 核对 `VIDEO_STATE` 第 10 版 IEP2 段的偏移（`IepSubmit` 1352、`IepStart` 1360、`IepDone` 1364、`IepReset` 1376、`IepReject` 1380、`IepFault` 1384、`IepNode` 1392，总长 1400）与结构里的对应字段偏移。各故障组共用的找未映射地址（`vdecprobe.c` 的纯函数 `VpPtJudge` 与 `VpUnmappedScan`）另有十三项，`0xE02` 的出参由一张模拟表给出：`pt-judge` 核对一次出参的判读——开发板实测的 `root 0`、`levels 0`、`flags 0`（映射任何块之前）判"判不了"，开发板实测的 `levels 4`、`flags 0xc9`（块映射之后，四级描述符原值照录）判"有映射"，设想值 `levels 4`、`flags 0x81`、叶描述符 0 与 `levels 2`、第 2 级描述符 0 判"没有映射"，第 2 级是块描述符判"有映射"，读失败（`0xa1`）、在预留区（`0x83`）、有根而 `levels` 为 0 或为 5、只有 `MAPPED` 而没有根都判"判不了"；`unmapped-root-unknown` 每个地址都是开发板实测的根未知，试满 64 个返回"找不到"，第一个地址是 `0xFFC00000`、最后一个是 `0xF8200000`、留下的出参 `levels` 0；`unmapped-skip-unknown` 第一个根未知、第二个叶描述符无效，选中第二个 `0xFFA00000`；`unmapped-skip-mapped` 第一个是开发板实测的 `flags 0xc9`，跳过它选中 `0xFFA00000`；`unmapped-first` 第一个就没有映射，只走一次；`unmapped-all-mapped` 全部有映射，试满 64 个返回"找不到"；`unmapped-short-range` 下界 `0xFFA00000` 时只试两个；`unmapped-no-room` 下界 `0xFFD00000` 时不走表，结论"没有空间"；`unmapped-no-walk` `0xE02` 发不出去时停在第一个地址。`etwfault-gate-none`、`etwfault-gate-fault`、`etwfault-gate-alone`、`etwfault-gate-both` 与 `etwfault-gate-other` 五项核对 `-etwfault` 的开关裁决（与 `-fault` 互斥、单独运行，其余组合拒绝并写出原因）；`etwfault-plan-ok`、`etwfault-plan-unaligned`、`etwfault-plan-first-unmapped`、`etwfault-plan-first-unknown`、`etwfault-plan-next-mapped`、`etwfault-plan-next-unknown` 与 `etwfault-plan-top` 七项用开发板实测的两份 `0xE02` 出参核对越页短输出的地址规划（首地址 4 KiB 对齐并判有映射、紧邻的下一页判没有映射，其余六种输入各拒绝）；`etwfault-slice-298-idr`、`etwfault-slice-four-byte-start`、`etwfault-slice-no-idr`、`etwfault-slice-not-0x88`、`etwfault-slice-too-short` 与 `etwfault-slice-main-vector` 六项核对坏 slice_type 的单字节构造（只改 `00 00 01 65` 后面那个 `0x88`、其余字节不变；四字节起始码、非 IDR、非 `0x88` 与过短各一种，并核对 `main` 段第 0 帧的原始码流里那一字节确为 `0x88`）；`etwfault-line-pf-write`、`etwfault-line-pf-read`、`etwfault-line-job-failed` 、`etwfault-line-ownership` 与 `etwfault-line-job-no` 五项用驱动原行文核对页错误行、失败行、硬件超时归属行与作业号的读数。

旧格式（MPEG-1/2、MPEG-4 Part 2）的宿主一侧与判定另有十四项用例（`vdecprobe_mpeg2.h`、`vdecprobe_mpeg4.h`），输入是内置的自制码流（五段 MPEG-1/2 由 `vdecprobe_mpeg2_gen.py` 生成，两段 MPEG-4 由 `vdecprobe_mpeg4_gen.py` 生成）：

- `legacy-m2-walk-<段>`（五段）与 `legacy-m4-walk-<段>`（两段）：逐幅（逐个 VOP）遍历，类型、`picture_structure`、第二场、跳过、当前与两个参考的表面号、片数、第一片的偏移与字节数、TRB/TRD、宏块数据起点、不编码的 VOP 所等于的输出帧与完成的输出帧号，都与生成脚本独立计算的逐图像表相同；图像数与输出帧数也相同。
- `legacy-m2-fields`：十二幅图像（`mpeg2-sony-ct3` 的六幅：顶场先的 I、它那一对的第二场、一幅 P 帧图、底场先 B 的第一场、底场先的 I、一幅 B 帧图；`mpeg2-field` 的顶场 I；`mpeg1-zelda` 的 I、P、B；`mpeg2-matrixbench` 的 I、P）的 `wBitstreamFcodes`、`wBitstreamPCEelements`、宽高、结构、第二场、帧内、后向预测、第一片的垂直位置、量化码与 `wMBbitOffset`，期望值由脚本按语法从码流直接读出；四张量化矩阵按 Z 字形次序的前 8 项与末项（`k_vlm2QmAltIntra`/`k_vlm2QmAltInter` 同样是解析器从 `mpeg2-field` 第 0 幅载入的帧内、帧间两张与 `mpeg2-sony-ct3` 第 1 幅载入的帧间一张读出的，没载入的图像帧内取 ISO/IEC 13818-2 第 6.3.11 节的光栅表按第 7.3.1 节的扫描次序折成、帧间全 16）；片表的位置首尾相接、到码流末尾为止。MPEG-1 的 `wBitstreamPCEelements` 为 0。
- `legacy-m4-fields`：`mpeg4-demo` 段的 VOL 写分辨率 5（3 位）而 VOP 头实占 15 位：遍历按码流把位数推成 15 并沿用，交给加速器的 `vop_time_increment_resolution` 为 16385（15 位），TRB/TRD 仍按 VOL 的 5 算；`mpeg4-packed` 段的 B-VOP 的两个 f_code、量化、TRB 1001、TRD 3003，不编码的 VOP 的图像参数与片控制（56 位）。
- `legacy-m4-vol-quant-type`、`legacy-m4-vol-reject`：拼出的 VOL（本机没有这类码流，用设想值）：`quant_type` = 1 时载入的帧内矩阵遇 0 后余项取最后一个值、帧间取缺省矩阵；非矩形与 sprite 的 VOL 写原因拒绝。
- `legacy-m4-dxva-resolution`：交给加速器的分辨率（`Vlm4DxvaResolution`）九组输入：VOL 与 VOP 头位数相符时原样交（5/3、30000/15、1/1、25/5、16385/15、65535/16），不相符时交位数恰为推出位数的最小值（5/15 → 16385、5/1 → 2、30000/2 → 3），期望值由脚本按 ceil(log2) 计算。
- `legacy-leg-verdict`：VDPU121 作业状态的判定按状态字各位输入一遍（只有完成位、完成位加每个错误位、只有硬件超时位、全 0、全 1），以及失败、超时计数增加与回绕、读数没有 VDPU121 一段。
- `legacy-output-check`：输出比对的块数、CRC32 的取法（与生成脚本对同一帧计算的值相同）、块样本和与容差。

`-frame-gap` 的取值解析（`VpParseFrameGapMs`）有十四项用例：`frame-gap-default-0` 核对缺省为 0；`frame-gap-lower-0`、`frame-gap-120`、`frame-gap-upper-10000` 与 `frame-gap-leading-zero`（`010` 读作 10）收下；`frame-gap-above-10001`、`frame-gap-above-2pow32`（超界）与 `frame-gap-text`、`frame-gap-digits-text`、`frame-gap-negative`、`frame-gap-plus`、`frame-gap-space`、`frame-gap-empty`、`frame-gap-missing`（非数字、符号、空白、空串、缺值）拒绝，拒绝时出参保持调用前的值。`-enginetdr` 的日志判读（`VpEtdrScan`、`VpEtdrFenceOk`）有六项用例，输入照驱动的原文格式拼出：`etdr-scan-two-engine-node`（两引擎节点：只取复位第一行之前、本进程的完成行，最后完成 103、中止 132）、`etdr-scan-other-node`（按节点号取结论行）、`etdr-scan-aborted-below-done`（中止 4294967290 小于最后完成 4294967295，判不满足）、`etdr-scan-fence-wrap`（栅栏号回绕：完成 4294967294 与 1、中止 2，判满足）、`etdr-scan-no-reset-line`（节点 11 的行与 `STATUS_UNSUCCESSFUL` 一行都不算结论行）与 `etdr-scan-no-fence-number`（结论行读不出栅栏号）。

合计 `RESULT pass=553 fail=0 exit=0`：除上面各段之外，另含 `-d3d11vp` 等经 RGA3 的路径用例的二十一项（`vp-route-<项名>` 十七项、`vp-route-existing-not-listed`、`vp-route-verdict`、非方形逆变换的 `vp-mapback-rect` 与多路可见层块中心的 `vp-two-layer-center`）与 `-expect-video` 取值解析的 `expect-video-parse` 一项。

`vdecprobe` 把 `-Src` 树 `src\rockchip\vcodec\` 下除 `*_test.c` 之外的 `.c`（寄存器库）编进同一个程序，该目录与仓库里的 `driver\` 一起加入包含路径。`-Src` 必须指向含这个目录的 mesa 源码树；缺目录时构建脚本退出 1 并写出应有的路径。构建自测按公共自测第 4 条，两个架构都要 0 警告：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vdecprobe -Src mesa\src\mesa-26.0.8
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vdecprobe,vdecprobe_test,vdecvecgen -Src mesa\src\mesa-26.0.8
```

末行 `BUILD-TESTS PASS arch=<arch> programs=<n> warnings=0 machine=<ARCH>`；产物在 `mesa\tests\out\arm64\vdecprobe.exe`、`mesa\tests\out\x64\vdecprobe.exe`、`mesa\tests\out\x64\vdecprobe_test.exe` 与 `mesa\tests\out\x64\vdecvecgen.exe`。

程序表里另有 `vdecvecgen`（只 x64）：用系统 Media Foundation 的 H.264 编码器生成向量头，链 `mf`、`mfplat`、`mfuuid` 与 `ole32` 的导入库，依赖里的 `mf.dll` 与 `mfplat.dll` 随该程序放行。它不开窗口、不读写注册表。生成命令是 `mesa\tests\out\x64\vdecvecgen.exe mesa\tests\vdecprobe\vdecprobe_vectors.h`；生成的头文件随源码提交，连续运行两次的内容相同。向量的来源与参照算法见 [design.md](design.md) 的"I_PCM 与 MF 向量的期望值"。

## 电脑上的运行

- `mesa\tests\out\x64\vdecprobe.exe -dump`：退出码 0，打印两种 I_PCM 尺寸、四段 MF 向量、三段 VP9 与三段 HEVC 的每一帧：`DUMP` 行给出 DXVA 的尺寸、`frame_num`、POC、IDR、片类型、参考表、缩放表与每片的偏移（VP9 的行形见 [reference.md](reference.md) 第 3 节，HEVC 见第 7 节），随后是写表条数、地址条数与每一条；每帧一行 `TEST dump-<段>-<帧> PASS`，三段 VP9 各有每段一行 `INFO … diag: rows written below the 16-row aligned height: y 0/<b>, uv 0/<d>`（`-dump` 不解码，写数为 0；352x240 为 `y 0/16, uv 0/0`，66x66 为 `y 0/48, uv 0/16`，160x90 为 `y 0/32, uv 0/16`），三段 HEVC 各有每段一行同形读数（320x240 两段为 `y 0/16, uv 0/0`，1280x720 为 `y 0/48, uv 0/16`）。末行 `RESULT pass=93 fail=0 exit=0`（2 + 2 + 3 + 3 + 3 + 4 = 17 帧，加 VP9 的 32 + 11 + 11 = 54 帧，加 HEVC 的 8 + 8 + 6 = 22 帧）。它不建设备、不提交作业、不读日志，因此不需要管理员，也不需要安装本驱动。加上 AV1、MPEG-1/2 与 MPEG-4 Part 2（本节后面"`-dump` 的 MPEG 部分"一条）与 VP8、JPEG 之后，末行 `RESULT pass=396 fail=0 exit=0`：VP8 的 172 帧各一行 `DUMP` 与 `TEST dump-vp8-own-<段号>-<帧号> PASS`（Host 帧头走读与寄存器库相同、库没有报不符字段），JPEG 的十一张各一行 `DUMP` 与 `TEST dump-jpeg-<名> PASS`；同一份程序连续两次的输出逐字节相同。
- `mesa\tests\out\x64\vdecprobe.exe -jpegreject`：不建设备，四张各一行 `TEST jpegreject-<名> PASS`（算术编码回 `SOF`、12 位回 `BIT_DEPTH`、渐进回 `MULTI_SCAN`、截断回 `SCAN`），末行 `RESULT pass=4 fail=0 exit=0`。
- `mesa\tests\out\x64\vdecprobe.exe -vp8 -jpeg`：在电脑上判 `adapter` FAIL（没有适配器回答 `QKGR`），两组不执行，末行 `RESULT pass=0 fail=1 exit=1`。
- `mesa\tests\out\x64\vdecprobe.exe -rga3`：在电脑上没有本驱动的适配器，整组记一行 `SKIP rga3: no adapter of this driver was found (install the driver package)`（跳过不是失败），末行 `RESULT pass=0 fail=0 skip=1 exit=0`。它与其它组互斥（同时给出按用法错误处理，退出码 64）。
- `mesa\tests\out\x64\vdecprobe.exe -rga3reject`：在电脑上同样记一行 `SKIP rga3reject: no adapter of this driver was found (install the driver package)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`。它与其它组及 `-rga3`、`-rga3fault` 互斥（同时给出按用法错误处理，退出码 64）。
- `mesa\tests\out\x64\vdecprobe.exe -rga3fault`：在电脑上同样记一行 `SKIP rga3fault: no adapter of this driver was found (install the driver package)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`。互斥的口径与 `-rga3reject` 相同。
- `mesa\tests\out\x64\vdecprobe.exe -iep2 -iep2reject -iep2fault`：三个组可以同时给出；电脑上没有本驱动的适配器，每个组各记一行 `SKIP iep2: no adapter of this driver was found (install the driver package)`（组名依次是 `iep2`、`iep2reject`、`iep2fault`，每组之前一行 `INFO  group <开关>`），末行 `RESULT pass=0 fail=0 skip=3 exit=0`。单独给一个开关时 `skip=1`；与 `-rga3*` 或其它任何组同时给出按用法错误处理，退出码 64。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11legacy`：两半依次运行，在电脑上各判一次 `adapter` FAIL，其余各项逐条 `SKIP`，末行 `RESULT pass=0 fail=2 exit=1`。带 `-anyadapter` 时共 34 行 `TEST`，本机 NVIDIA GeForce RTX 4070 SUPER 末行 `RESULT pass=9 fail=0 exit=0`：MPEG 一半 6 项通过（读数见本节后面的 `-d3d11legacy -anyadapter` 一条）；VP8 一半的 `adapter`、`caps_device`、`dec_vp8_profile` PASS（读不到节点元数据，不推期望），该显卡与 Intel UHD Graphics 770（`-Luid` 指定）都不报 VP8_VLD，十八段与 `dec_vp8_counters` 记 `SKIP`。D3D11 一侧的 VP8 只能在开发板上核对。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11caps -d3d11jpeg -anyadapter`：本机 NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770（`-Luid` 指定）都不报 MJPEG/JPEG profile，`caps_jpeg` 与 `-d3d11jpeg` 十四项都记 `SKIP`；不带 `-anyadapter` 时判 `adapter` FAIL。`-expect-video jpeg-only` 被接受（`-expect-video` 的其他取值仍是用法错误，退出码 64）。D3D11 一侧的 JPEG 只能在开发板上核对。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11mfjpeg -anyadapter`：本机枚举到四个 MJPEG 解码 MFT（`Intel® Hardware M-JPEG Decoder MFT` 两个、`NVIDIA MJPEG Video Decoder MFT`，都是硬件 MFT；`MJPEG Decoder MFT`，同步、类号 `{CB17E772-E1CC-4633-8450-5617AF577905}`）。第二项选 `MJPEG Decoder MFT`：它拒收设备管理器（`0x80004001`），不带管理器解出 `Landscape_5.jpg`，系统内存的 NV12 与 WIC 比亮度 51.21 dB、色度 51.64 dB，PASS；`wic_jpeg` 解出 4096×4096（24bppBGR），PASS；两项不读计数。NVIDIA GeForce RTX 4070 SUPER 与 Intel UHD Graphics 770（`-Luid` 指定）结果相同，末行 `RESULT pass=5 fail=0 exit=0`。不带 `-anyadapter` 时判 `adapter` FAIL，三项 `SKIP`。电脑上两块显卡都不报 MJPEG profile，系统解码器经本驱动 rkjpegd 的一支只能在开发板上读出。
- WIC 参照一步（`VpjWicDecode`）在电脑上另用临时程序核过：十张内置图与 4096×4096 拼图都经平面 YCbCr（灰度图经 8bppGray）解出，尺寸与 SOF 相同；`ticket267.jpg` 解码时 WIC 报 `Corrupt JPEG data: 2 extraneous bytes before marker 0xd5`，这是样本本身在 RST5 之前多两个字节，解码继续。
- `mesa\tests\out\x64\vdecprobe.exe -dump -vp9-regs <文件>`：读入外部 VP9 关键帧写表并打印换算后的每帧写表，不建设备、不提交。文件按 `SECTION <段号>` 分三段，每段 164 行 `REG <寄存器号> <标志> <原始值> <地址标签> <标签偏移>`。`value` 保留普通值，`zero` 是带地址标志的 0；`stream`、`surface`、`colmv`、`ctx`、`perframe`、`rcb`、`seg0`、`seg1` 换成探针自己的分配。条数、顺序、地址标志、内核自管项与地址范围逐项核对；错误时写段号、条号、寄存器、标签和原因，不提交。不能与 `-dump -c` 同用，防止外部值覆盖回归数组。
- `mesa\tests\out\x64\vdecprobe.exe -dump -c <文件>`：同上，并把每段的假地址、每帧排好的码流长度、DXVA 输入、整张写表与 SPS/PPS 第一格写成 C 数组；文件就是寄存器库的 `src\rockchip\vcodec\vcodec_h264_vectors_data.h`，探针改了码流排法或寄存器库改了写表之后用它重新生成并覆盖，再运行 `rkvcodec_h264_vectors`。四段向量每帧的 `DUMP … slice[0] offset=0`，`reg=0x040` 依次为 `0x240`、`0x410`、`0x400`（Baseline），`0x130`、`0x110`、`0x100`（Main），`0x710`、`0x400`、`0x4A0`（High），`0x160`、`0x190`、`0x20`、`0x110`（带 B 帧的 Main）。同一命令把 VP9 三段写进同目录的 `vcodec_vp9_vectors_data.h`（数组逐项的意义见 [reference.md](reference.md) 第 4 节），把 HEVC 三段写进同目录的 `vcodec_hevc_vectors_data.h`（第 7 节）；它们就是寄存器库的 `src\rockchip\vcodec\vcodec_vp9_vectors_data.h` 与 `vcodec_hevc_vectors_data.h`，寄存器库改了写表或私有表之后重新生成并覆盖，再运行 `rkvcodec_vp9_vectors` 与 `rkvcodec_hevc_vectors`；生成不含时间，连续两次的内容相同。HEVC 的 22 帧每帧只出一张写表，`DUMP … entries` 行另带库的出参（`pps_id`、写了的集合、缺失参考位图），末行写私有表三段的 CRC32。
- `mesa\tests\out\x64\vdecprobe.exe -scan -<格式> -file <码流>`：建段后逐帧过寄存器库，每份码流写一行 `CONF-SCAN`，`ok`、`unsupported` 与 `parser` 记通过、`error` 记失败，末行 `RESULT pass=<n> fail=<n> exit=<n>`。它不访问 GPU，无需管理员；行形与结果分类见[一致性码流测试的接口](../conformance/reference.md)，本机 220 段的读数见[一致性码流测试的测试](../conformance/testing.md)。
- `mesa\tests\out\x64\vdecvecgen.exe -vp9 <头文件> -save-ref <目录>`：除正常生成向量头外，把三段全部参照显示帧按 `-save` 的排法写入目录；三段 MD5 锚仍须全部成立，向量头与不带 `-save-ref` 时逐字节相同。它只在电脑上运行，用于和板上取回的错误帧逐块比较。
- 不带 `-dump` 时 `mesa\tests\out\x64\vdecprobe.exe` 在电脑上判 `adapter` FAIL 并写明没有适配器回答 `QKGR`，退出码 1；`-pcm`、`-h264`、`-vp9`、`-hevc`、`-av1` 与 `-av1fault` 的各组不执行（`INFO` 行写明前提没有全过），因此这些组的逐帧输出与诊断行只在开发板上出现。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11caps`（不带 `-anyadapter`）在电脑上判 `adapter` FAIL 并写明枚举到的适配器里没有本驱动的（说明含 RK3588、厂商号 `0x50434b52`），末行 `RESULT pass=0 fail=1 exit=1`。带 `-anyadapter` 时在电脑缺省硬件适配器上核对探针本身：本机（NVIDIA GeForce RTX 4070 SUPER）`caps_profiles`、`caps_format`、`caps_format_hevc`、`caps_format_vp9p2`、`caps_config_vp9`、`caps_decoder_caps`、`caps_vp` PASS；只对本驱动成立的六项记 `SKIP` 并写原因：`caps_config`（H.264 有 `ConfigBitstreamRaw` = 1 的配置）、`caps_config_hevc`（HEVC 两个 profile 各另有一项加密配置）、`caps_limits`、`caps_crypto`（非零能力）、`caps_protect`（`DRIVER_HARDWARE` 型的认证通道与带 `HW_PROTECTED` 的纹理都建了出来）、`caps_formats`（`DECODER_OUTPUT` 不止 NV12 与 P010）。`-Luid 0x00000000:0x000146f4` 选 Intel UHD Graphics 770 时 `caps_format_hevc`（Main10 另收 NV12）与 `caps_format_vp9p2`（另收 NV12）也记 `SKIP`。接口读不通才判 `adapter`/`caps_device`。这一组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11dec`（不带 `-anyadapter`）在电脑上判 `adapter` FAIL（枚举里没有本驱动适配器），十项逐条 `SKIP`，末行 `RESULT pass=0 fail=1 exit=1`。带 `-anyadapter` 时在电脑缺省硬件适配器上实际解码并比对：本机（NVIDIA GeForce RTX 4070 SUPER）`dec_array-pcm-176x144`、四段 `dec_array-h264-*`、`dec_separate`、`dec_shared_open` PASS（逐帧 CRC32 与向量相同），`dec_hevc_array`、`dec_hevc_separate`（各 16 帧）与 `dec_hevc_main10`（6 帧，P010）PASS、22 帧的 CRC32 与 `-hevc` 的参照逐帧相同，`dec_vp9p2_build` PASS，`dec_array-pcm-1920x1080` 与 `dec_array_last` 因整帧 I_PCM 码流（3150276 字节）大于该显卡的码流缓冲（3133440 字节）记 `SKIP`，`dec_counters`、`dec_vp9_counters`、`dec_hevc_counters` 因不开 KMT 设备记 `SKIP`，`dec_reject` 因该显卡接受奇数高度记 `SKIP`，`dec_vp9_array` 与 `dec_vp9_separate` 先解完 `vp9-conf-lf-deltas` 的 30 个显示帧（CRC 全同），在 66×66 一段无法创建解码器（`GetVideoDecoderConfigCount = 0`）后记 `SKIP`，`dec_loop` 打印 50 轮读数。`-Luid 0x00000000:0x000146f4` 选 Intel UHD Graphics 770 时 HEVC 三项同样 PASS、22 帧 CRC32 相同，`dec_vp9p2_build` PASS；`dec_vp9_array`/`dec_vp9_separate` 的 `vp9-conf-lf-deltas` 30 帧相同、`vp9-conf-size-66x66` 10 帧与向量不同，记 `SKIP`。这一组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11mf`（不带 `-anyadapter`）在电脑上判 `adapter` FAIL（枚举里没有本驱动适配器），`mf_build`/`mf_main`/`mf_high`/`mf_counters`/`mf_mpeg2` 逐条 `SKIP`，末行 `RESULT pass=0 fail=1 exit=1`。带 `-anyadapter` 时在电脑缺省硬件适配器上用系统 MF 的 H.264 解码器解 Main 与 High：`mf_build` 判设备管理器与解码器建得成、`SET_D3D_MANAGER` 被接受，`mf_main`/`mf_high` 判输出带 `IMFDXGIBuffer`、纹理属本设备、逐帧 CRC32 与向量相同，`mf_counters` 因不开 KMT 设备记 `SKIP`，`mf_mpeg2` 在这台电脑上因激活 MPEG-2 解码器失败记 `SKIP`（这台 Windows 没有装 MPEG-2 解码许可，`ActivateObject` 报 `0xc004f011`，详见下"MPEG-2 项"）；本机 `RESULT pass=5 fail=0 exit=0`。这一组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d9caps -d3d9dec -adapter 0`：D3D9 两组在电脑的 NVIDIA GeForce RTX 4070 SUPER 上运行（`-adapter 0` 是枚举里的第一个）。本机 `RESULT pass=22 fail=0 exit=0`：`d9_adapter`、`d9_device` 过；`d9_caps_guids` 记 `SKIP` 写"没有为这块适配器开 KMT 设备"（别家显卡没有 `0xE08`）；`d9_caps_formats` 与 `d9_caps_config` 过（六个 profile 的解码目标格式与配置与期望一致，H.264 另有一项 `ConfigBitstreamRaw` = 2 的配置）；`d9_caps_protect` 过（该显卡的 `GetContentProtectionCaps` 回零能力与 `GUID_NULL`，驱动一侧的两种认证通道与加密会话都失败，`D3DAUTHENTICATEDCHANNEL_D3D9` 型通道建成）；十七项解码里 H.264 四段、HEVC 三段（含 Main10/P010）、VP9 profile 0 的 `lf-deltas` 段、AV1 七段全部逐帧相符；`d9_dec_vp9-vp9-conf-size-66x66` 与 `d9_dec_av1-av1-1-b8-01-size-66x66` 记 `SKIP` 写 `the … decoder could not be created (hr=0x80004005)`（该显卡不接受 66×66 的解码尺寸，与 D3D11 一侧同一读数）。x86 版 `mesa\tests\out\x86\vdecprobe.exe` 对同一块显卡运行一次，结果相同（`RESULT pass=22 fail=0 exit=0`）。
- 本机的 Intel UHD Graphics 770 不能用 D3D9 运行：D3D9 运行时只枚举接了显示输出的适配器，这块核显没有接显示器（`dxdiag` 的 `Current Mode: Unknown`），`GetAdapterCount` 为 1，`-adapter 1` 判 `d9_adapter FAIL` 并写 `-adapter 1 is outside the 1 adapter(s) enumerated`，其余各项逐条 `SKIP`。同一块显卡经 D3D11（`-anyadapter -Luid`）可以运行，D3D9 一侧的核对只能在接了显示输出的适配器上做。
- 不带 `-adapter` 时 `mesa\tests\out\x64\vdecprobe.exe -d3d9caps` 在电脑上判 `d9_adapter FAIL` 并写"枚举到的适配器里没有本驱动的"，末行 `RESULT pass=0 fail=1 exit=1`；`-d3d9dec` 同样判一次 `d9_adapter FAIL`、十七项逐条 `SKIP`。这两组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11caps -d3d11dec -d3d11mf -d3d11vp -d3d11e2e -anyadapter`：五组按这个次序都运行，每组之前一行 `INFO  group <开关>`，每组开头各有 `adapter` 与 `caps_device` 两行，全程只有一行 `RESULT`，计数是五组的合计（`-d3d11caps -d3d11dec -anyadapter` 两组本机 `RESULT pass=22 fail=0 exit=0`，选 Intel 时 `pass=20 fail=0`；`-d3d11vp` 的 `vp_fp16_out` 与 `-d3d11e2e` 的 `vp_procamp` 是显卡与本驱动定义不同的两项，见各组的说明）。不带 `-anyadapter` 时五组各判一次 `adapter` FAIL，其余各项 `SKIP`，末行 `RESULT pass=0 fail=5 exit=1`。D3D11 组与 `-pcm` 一类 `D3DKMT` 组同时给出时只运行 D3D11 组，输出第一行是 `INFO  the D3DKMT groups … are not run together with a -d3d11* or a -d3d9* group`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11vp`（不带 `-anyadapter`）在电脑上判 `adapter` FAIL（枚举里没有本驱动适配器），十六项逐条 `SKIP` 写"no adapter of this driver"，末行 `RESULT pass=0 fail=1 exit=1`。带 `-anyadapter` 时在电脑缺省硬件适配器上实际运行十六项：逐通道误差超过 2 判 FAIL 并写期望与读数，对象无法创建、没有报所需的格式位或 `VideoProcessorBlt` 失败时 `SKIP` 写原因与 `hr`；本机（NVIDIA GeForce RTX 4070 SUPER）`RESULT pass=17 fail=1 exit=1`，只有 `vp_fp16_out` FAIL（输出设为 2.0 版 `G22` 时该显卡仍把半浮点输出当作线性光，`vp_fp16_out_g10` PASS，读数见 [design.md](design.md) 的"电脑显卡上的判读"）。这一组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11e2e`（不带 `-anyadapter`）在电脑上判 `adapter` FAIL（枚举里没有本驱动适配器），七项逐条 `SKIP` 写"no adapter of this driver"，末行 `RESULT pass=0 fail=1 exit=1`。带 `-anyadapter` 时在电脑缺省硬件适配器上实际运行：本机 `RESULT pass=7 fail=1 exit=1`，`adapter`、`caps_device`、`e2e_h264_bgra`、`vp_nv12_out`、`vp_alpha`、`vp_multi_stream`、`vp_deint_bob` PASS，`vp_procamp` FAIL（该显卡的亮度以 8 位码值为单位、对比度的支点在黑，与本驱动的定义不同，读数见 [design.md](design.md) 的"滤镜的模型"），`vp_loop` 打印 50 轮读数。这一组不进缺省组，也不影响缺省组的 `RESULT`。
- `mesa\tests\out\x64\vdecprobe.exe -dump` 的 MPEG 部分：九次运行（`-mpeg2`、`-mpeg1`、`-mpeg4` 的运行表）每幅要解的图像一行 `DUMP <运行> frame <序号>: …`（宿主一侧的要点：MPEG-1/2 写类型、结构、第二场、跳过、三个表面号、宏块宽高、`wBitstreamFcodes`、`wBitstreamPCEelements`、`bMVprecisionAndChromaRelation`、片数与字节数；MPEG-4 写类型、`vop_coded`、跳过、三个表面号、量化、两个 f_code、舍入、TRB、TRD、宏块数据起点与字节数），随后是写表条数、地址条数与 107 条写表，一行 `TEST dump-<运行>-<序号> PASS`。跳过的 B 与不编码的 VOP 只有 `DUMP` 行。MPEG 部分 84 项（MPEG-2 四次 38 幅、MPEG-1 三次 30 幅、MPEG-4 两次 16 个 VOP），整个 `-dump` 的末行见本节第一条；MPEG 部分的各行连续排在 AV1 之后、VP8 之前，其余各部分的输出与没有 MPEG 部分时逐行相同。
- `mesa\tests\out\x64\vdecprobe.exe -mpeg2 -mpeg1 -mpeg4` 在电脑上判 `adapter` FAIL，三组不执行，末行 `RESULT pass=0 fail=1 exit=1`。
- `mesa\tests\out\x64\vdecprobe.exe -d3d11legacy -anyadapter` 的 MPEG 一半：在电脑缺省硬件适配器上使用同一份宿主核对 DXVA 结构。本机（NVIDIA GeForce RTX 4070 SUPER）这一半 8 项通过：`adapter`、`caps_device`、`d11_mpeg2-matrixbench`（10 帧）、`d11_mpeg2-sony-ct3`（7 帧）、`d11_mpeg2-field`（4 帧）、`d11_mpeg2-matrixbench-both`（10 帧）、`d11_mpeg4-demo`（4 帧，含视频包）、`d11_mpeg4-packed`（12 帧，含 B-VOP 与不编码的 VOP）均在容差之内；`legacy_profiles` 因无法读取 `0xE08` 记 `SKIP`；`d11_mpeg1-*` 三项超差记 `SKIP`：该显卡的 MPEG-1 配置按本探针的填法（`wBitstreamPCEelements` = 0）整帧解错，将其改为 MPEG-2 的取值时 `mpeg1-zelda` 的 I 帧前 5 行宏块在容差之内、其后错开（MPEG-1 与 MPEG-2 的系数转义码不同），ffmpeg 无 MPEG-1 的 DXVA 路径可对照。MPEG-1 的判据在装有本驱动的开发板上核对。
- `mesa\tests\out\x64\vdecprobe.exe -d3d9mpeg2 -adapter 0`：NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=5 fail=0 exit=0`：`d9_adapter`、`d9_device`、`d9_mpeg2-matrixbench`、`d9_mpeg2-sony-ct3`、`d9_mpeg2-field` 全部 PASS。未指定 `-adapter` 时判 `d9_adapter FAIL`。

## 开发板测试

前提：`VideoEnable` = 1（视频上电链完成、窗口已映射），`gpudiag` 的 `state` 显示节点数 2（`HwSch` 取缺省即可，硬件调度下视频节点照报、走驱动的软件调度）；以管理员运行（`0x801` 与 `0xE02` 是管理级码）。AV1 的两组另要求 `VideoAv1` = 1、节点数为 3。程序建一块 64 KiB 的分配当命令缓冲（映射并锁住），内容全 0，视频单元不读它。映射回 `STATUS_PENDING`（`0x103`）表示它已排进分页队列，不是失败：程序记一行 `INFO`，在提交之前用 `D3DKMTWaitForSynchronizationObjectFromCpu` 等分页栅栏到点；其他返回值的 nt 与等待的失败都判 `cmdbuf` FAIL 并写进 `INFO`。内置向量的条数以各自的 `RESULT` 原文为准（`fail=0`、`pass` 不为 0），换向量后随生成头重算并更新下表逐组的读数。

拒绝与空包两组的每个非空提交都在同一视频上下文排入监视栅栏值 1，等到后再读日志与 `0xE08`；靠计数判定的项要求 `Reject` 严格 `n -> n+1`。`INFO` 写 `completion fence 1 reached in <N> ms`。栅栏创建、信号或等待失败时写失败阶段与返回值。0 字节提交不建监视栅栏，仍轮询计数以核对系统没有下发。

真实码流两组另在建组时读预留区（`0xE02 PT_WALK`），之后建码流、私有表、行缓冲与每个表面，全部在建视频上下文之后映射并驻留（`D3DKMTMakeResident`），再用 `0xE02` 核实每块的第一页与护栏页在 GPU 页表里有映射；每块分配由数据区加一页 `0xA5` 护栏组成。建成之后 `INFO` 写 `every block is resident (D3DKMTMakeResident) and its first and guard page are mapped in the GPU page table (0xE02 PT_WALK)`。每帧提交之后在视频上下文上信号监视栅栏到下一个值，等 CPU 读到（5 秒），再读 `0xE08` 与读回。一帧在设备上失败时探针打出驱动的失败行并等复位完成一行，提交回 `0xC01E0200` 时下一段之前重建设备（[design.md](design.md) 的"一帧失败之后"）。

| 步骤 | 命令 | 判据 |
|---|---|---|
| 1 | `vdecprobe-arm64.exe -reject -empty` | 14 项 `reject_*` 与 4 项 `empty_*` 全 PASS；驱动日志里本进程除 `reject_flags_header` 外每条规则各一行（原因码 9 的两个来源共用一行）；0 字节的提交不下发；没有"等复位"一类迹象 |
| 2 | `vdecprobe-arm64.exe -pcm` | 4 项 `pcm-*` 全 PASS；`RESULT … fail=0`；两种尺寸各有一行 `every block is resident … (0xE02 PT_WALK)`；`gpudiag state` 的 `video_jobs` 写 `fail 0`、`timeout 0`，`last` 有 `bit2 ready`；内核日志有 `vdec: job … done (done)`（微秒数从启动位起算，176×144 在 1 ms 量级），有 `pg upd … lvl 0 … va 10200000` 一类写叶级页表项的行，没有 `timed out`、`page fault`、`engine reset (`；进程退出时 `vdec: shadow table for pid … released: …, synced N pages` 的 N 大于 0 |
| 3 | `vdecprobe-arm64.exe -h264` | 四段每帧 PASS：`h264-baseline-0..2`、`h264-main-0..2`、`h264-high-0..2`、`h264-main-b-0..3`；CRC32 与电脑上的参照相同；末行 `RESULT pass=19 fail=0`（前提 6 项加 13 帧）；没有 `0xC01E0200`。仍有帧失败时取该帧的 `diag:` 行判读 |
| 4 | `vdecprobe-x64.exe -pcm -h264` | 同第 2、3 条。x64 进程经过同一段内核代码，库的 x64 产物在这一步第一次在设备上运行 |
| 4a | `vdecprobe-arm64.exe -d3d9caps -d3d9dec`，另用 x64、x86 | 两项前提 `d9_adapter`、`d9_device` PASS（`d9_adapter` 的 `INFO` 行写选中的是本驱动适配器）；`d9_caps_guids` 的 `INFO` 行写 `VIDEO_STATE` 的读数与推出的期望表，六个 profile 按两个专利开关与 `VideoAv1` 报出；`d9_caps_formats`、`d9_caps_config` PASS；十七项解码每帧的 CRC32（AV1 是 MD5）与向量相同，`RESULT … fail=0`；用户态驱动日志里 `CreateDecodeDevice`、`SetDecodeRenderTarget`、`DecodeBeginFrame`、`DecodeExecute`、`DecodeEndFrame` 的调用次序与入参取回，写进 [DXVA2 解码的测试](../../dxva2/decode/testing.md) |
| 5 | `vdecprobe-arm64.exe` | 缺省组（`-reject`、`-empty`、`-pcm`、`-h264`）一起跑，全 PASS |
| 5a | `vdecprobe-arm64.exe -vp9 -load 20` | 初始逐帧校验与 `TEST load_vp9` 全 PASS；开始行写 `vp9-conf-lf-deltas 352x240`；结束行的帧率、`fence wait` 合计与最大值记入测量记录 |
| 6 | `vdecprobe-arm64.exe -fault` | 3 项 `fault_*` 全 PASS：`fault_badaddr` 里没有映射的输出地址被安全拒掉，两种受理方式都算——单元页错误（`vdec: page fault group … write … pid …` 一行，随后 `W vdec: engine reset (page fault): …` 与 `I vdec: engine reset (page fault) done: …`，同一原因只有一行），或者提交入口拒收（`W vdec: submit … refused: … iova … has no mapping in the process's … page table`，原因码 12，没有页错误行、没有复位）；`fault_hwtimeout` 的判定名为 `done`：reg32 写 1 被驱动抬到 1.0 s 下限（软件预算 1.2 s、TDR 假设 2 s，Floor < 预算 < TDR），作业正常做完、单元不复位，驱动日志里没有 `engine reset` 行；每次故障之后重建设备与上下文并解一帧 176×144 I_PCM 通过。`fault_hwtimeout` 期间没有 `ddi: CollectDbgInfo reason 0x141` 与 `W tdr: ResetEngine node 1`：驱动自己复位，系统的引擎超时检测不应触发（页错误上报之后系统可能另做一次单引擎复位，那一次的 `ResetEngine` 行允许出现）。判据的现场归 `docs/video/iommu/page-faults/testing.md` 第 4～8 条与 `docs/video/engine/engine-reset/testing.md` 第 2 条 |
| 6a | `vdecprobe-arm64.exe -enginetdr`（`VideoRtpm` 缺省；GPU 设备重启之后第一次运行，32 帧的完成行齐全） | `TEST enginetdr PASS`，末行 `RESULT pass=7 fail=0 exit=0`（前提 6 项加 1 项）；`INFO` 有转义返回 `0x00000000`、驱动的结论行 `W tdr: ResetEngine node 1 (video …): last aborted fence <n>, …` 与比较行（中止栅栏号不小于复位之前本进程最后完成的栅栏号）；内核日志有且只有一次节点 1 的系统复位，没有 0x119，`pnputil` 或设备管理器里 GPU 设备的问题代码仍为 0。转义被拒时这一项记 `SKIP` 并写出返回码，记入测量记录 |
| 6b | 设 `VideoRtpm` = 2 并重启 GPU 设备之后，`vdecprobe-arm64.exe -h264 -frame-gap 120` | 13 帧每帧 PASS，末行 `RESULT pass=19 fail=0 exit=0`；开头一行 `INFO  h264: each frame after the first is submitted 120 ms after the previous one completed (-frame-gap)`；内核日志没有 `vdec:` 超时与复位行；`video: rtpm: component 1 … F1 -> F0` 行与 `F0 -> F1` 行的数目相当（各约 12 行，帧间各一次下电与上电） |
| 6c | `vdecprobe-arm64.exe -etwfault` | 两项 `etwfault_*` 全 PASS（`RESULT pass=<前提数>+2 fail=0 exit=0`）。`etwfault_pageshort`：一条 `vdec: page fault group … addr <ShortLuma+0x1000 区间> write (STATUS …): pid …`（带本进程号、写方向、地址落在越页区间）与一条 `I vdec: engine reset (page fault) done: …`；`0xE08` 的 `video_jobs` `fail` 加一、`timeout` 不变；最后一行 `the 176x144 I_PCM frame after the rebuild: passed; … output matches the expected NV12`。`etwfault_slicetype`：一条 `vdec: job … failed (timeout): … 0x380 = 0x00000023`（bit5）与一条 `I vdec: engine reset (decoder error) done: …`，硬件超时归属行 `… hardware timeout ownership: <0.9～1.2 s> us since the start bit`；`0xE08` 的 `fail` 加一、`timeout` 不变；同样有一行重建之后那一帧 `passed`。两项之间各重建设备与上下文，`INFO` 写 `0xE02` 两页的 `flags`/`levels`、一页块的地址与 `colmv`、改动的字节偏移与两个值。与 `-fault` 同给时以用法错误退出（`exit=64`，原因点名互斥），与别的组同给时写明 `-etwfault runs alone`。事件一侧由 `VID-PLAT-DIAG:etw-events` 核对：一行页错误、一行超时失败与每条复位完成行各有一个同值事件 |
| 7 | `kmtsmoke-arm64.exe -LongMs 3000` 与 `d3d11probe` | 在第 1～6 步之后仍通过，3D 没有超时恢复。长包取 3000 ms：驱动终止在槽内累计超过 5 秒的作业，长包必须短于 5 秒 |
| 8 | `vdecprobe-arm64.exe -mcore` 与 `vdecprobe-x64.exe -mcore` | 六次运行每帧 `PASS`，每次运行的 `errors`、`dispatch`、`pair` 三项都 `PASS`；`RESULT … fail=0`；两个引擎各自的启动增量不固定，每次运行写一行 `dispatch split` 的 `INFO` 给出实际分派；内核日志没有 `timed out`、`page fault`、`engine reset (`；`VideoDec1` = 0 时（单独再运行一次）整组一行 `SKIP`、原因写 `Vd1Node` |
| 9 | `vdecprobe-arm64.exe -mcorefault`（只在 `HwSch` = 0 下运行） | `mcorefault-vdec0-*` 与 `mcorefault-vdec1-*` 各四项都 `PASS`、逐帧行全 `PASS`；坏帧落错时四项先各写一行 `SKIP`（原因写出实际的核）并重做，最多 3 次，重做次数与原因行记入测量记录；内核日志里页错误与复位各只出现在执行坏帧的那个引擎上（vdec1 的复位行行首是 `vdec: engine 3 (node 1): engine reset (`，另一个引擎没有 `engine reset (` 行）；没有蓝屏 `0x119`。之后再运行一次第 8 步的 `-mcore`，全部通过 |
| 10 | `vdecprobe-arm64.exe -mpeg2`（另要 `VideoLegacy` = 1，VDPU121 有节点） | 前提 6 项 PASS；`INFO  legacy: VDPU121 node <n> context 0x… created (unit 4)`；四次运行 38 幅图像每幅一行 `TEST mpeg2-<段>-<序号> PASS`，末行 `RESULT pass=44 fail=0 exit=0`（幅数按自制码流：10 + 10 + 10 + 8）；每幅的 `INFO` 写 `LegFail`、`LegTimeout` 不变、`LegDone` 加一、`LegLast` 有 bit4；完成一帧的图像写 `crc … (bit-exact\|differs); 0 of <n> block(s) beyond the tolerance`。`mpeg2-sony-ct3` 一段单列记录（`pic_interlace_e` 的取法与场图的参考选择第一次被硬件检验）；内核日志没有 `video: v121 job … failed (`、`timed out`、`page fault`、`engine reset (` |
| 11 | `vdecprobe-arm64.exe -mpeg1` | 三次运行 32 幅每幅 PASS（10 + 10 + 12，自制码流的 `mpeg1-japad` 是 12 幅），`mpeg1-japad-1`、`-2` 各一行 `INFO … B picture skipped`；末行 `RESULT pass=38 fail=0 exit=0`；其余同第 10 步 |
| 12 | `vdecprobe-arm64.exe -mpeg4` | 两次运行 16 个 VOP 每个 PASS，`mpeg4-packed-4`、`-8`、`-12` 各一行 `INFO … not-coded VOP`；末行 `RESULT pass=22 fail=0 exit=0`；`mpeg4-demo-*` 单列记录（视频包与宏块数据起点第一次被硬件检验）；其余同第 10 步 |
| 13 | `vdecprobe-arm64.exe -d3d11legacy`（`VideoLegacy` = 1，另装好旧格式的用户态接入） | 两半都通过，末行 `RESULT pass=34 fail=0 exit=0`（MPEG 一半 12 项、VP8 一半 22 项，两半各有一行 `adapter` 与 `caps_device`）。MPEG 一半：`adapter`、`caps_device`、`legacy_profiles` 与九项 `d11_<运行>` 全 PASS；`legacy_profiles` 的 `INFO` 写五个 MPEG profile 都是 1 与 `VIDEO_STATE names a VDPU121 node`；每次运行的 `INFO` 写 `LegDone` 的增量不少于作业数；每帧 `INFO` 的 CRC 与第 10～12 步同一帧的 CRC 对照记录（换自制码流之后这一步的读数要重测）。VP8 一半：`adapter`、`caps_device`、`dec_vp8_profile`、十八项 `dec_vp8_*` 与 `dec_vp8_counters` 全 PASS；`dec_vp8` 行写 `has a VDPU121 node: VP8 is expected` |
| 14 | `vdecprobe-arm64.exe -d3d9mpeg2`，另用 x64、x86 | `d9_adapter`、`d9_device` 与 `d9_mpeg2-matrixbench`、`d9_mpeg2-sony-ct3`、`d9_mpeg2-field` 全 PASS，末行 `RESULT pass=5 fail=0 exit=0` |
| 15 | `vdecprobe-arm64.exe -vp8`（`VideoLegacy` = 1） | 前提六项、`vp8-tables` 与 172 帧 `vp8-own-*` 全 PASS，末行 `RESULT pass=179 fail=0 exit=0`；开头的节点行写 `"VDPU121"`；`gpudiag state` 的 `LegDone` 增加 172、`LegFail`、`LegTimeout`、`LegFault` 不变 |
| 16 | `vdecprobe-arm64.exe -jpeg -jpegreject`（`VideoJpeg` = 1） | 四项 `jpegreject-*`、前提六项与十一项 `jpeg-*` 全 PASS，末行 `RESULT pass=21 fail=0 exit=0`；每张的 `psnr` 行亮度与色度都不低于 40 dB，4:2:2 与 4:4:4 的两个色度读数记入测量记录（哪种降采样）；`jpeg-big-4096` 的作业微秒数记入测量记录；`JpgDone` 增加 11、`JpgFail`、`JpgTimeout`、`JpgFault` 不变 |
| 16a | `vdecprobe-arm64.exe -d3d11caps -d3d9caps -d3d11jpeg`（`VideoJpeg` = 1） | `caps_jpeg` PASS（六个 profile 在表尾）、`caps_formats` 的 YUY2 有 `DECODER_OUTPUT`、`d9_caps_guids` 没有 MJPEG/JPEG 一行；`-d3d11jpeg` 十四项 PASS，`big-4096` 的毫秒数记入测量记录。另在 `VideoEnable` = 0、`VideoJpeg` = 1 下运行 `-d3d11jpeg -expect-video jpeg-only`，十四项 PASS |
| 16b | `vdecprobe-arm64.exe -d3d11mfjpeg`（`VideoJpeg` = 1） | 退出码 0（三项 PASS 或 `SKIP`，没有 FAIL）；组末一行 `d3d11mfjpeg: mft="…" hardware=… (…) mf JpgDone delta=<n>, wic JpgDone delta=<n>` 写出 MJPEG 解码 MFT 的友好名、是否硬件 MFT 与两项各自的 `JpgDone` 增量；`mf_mjpeg_d3d11` 一行的 `manager=`、`dxgi-buffer=` 与这一行的结论（用或不用 rkjpegd）写进 [JPEG 解码的平台事实](../../d3d11-video/jpeg/platform.md) |

AV1 的两组在节点 2 上运行，前提是 `VideoAv1` = 1（`gpudiag state` 的节点数为 3）：

- `vdecprobe-arm64.exe -av1`：八段每帧 PASS，`RESULT … fail=0`；`gpudiag state` 的 `video_jobs_av1` 写 `fail 0`、`timeout 0`；内核日志有 AV1 作业的 `done (done)` 行，没有 `timed out`、`page fault`、`engine reset (`。可选码流用 `-av1 -file <ivf> -md5 <md5>` 各运行一次。
- `vdecprobe-arm64.exe -av1fault`：两项都按预期失败、AV1 单元复位，每项之后的一帧 PASS；随后 `vdecprobe-arm64.exe -h264` 仍 `fail=0`（AV1 的复位不影响 vdec0）。

程序不开窗口，屏幕上不绘制任何内容，因此第 1～14 步与 AV1 的两组没有可见画面的判据。

- `-rga3` 单独运行：前提是 `VideoEnable` = 1（否则没有 `RGA3` 节点，整组记一行 `SKIP`），`VideoRga` = 1；dual 一项要求 `VideoRgaCores` = `0x3`（`Rg1Node` 读到 0 时这一项记 `SKIP rga3 dual: one engine`）。映射、驻留与 `0xE02` 的预留区读数是管理级接口，与其它组一样以管理员运行。`VIDEO_STATE` 是第 9 版时两项的判据都含两核计数；第 8 版及更早的驱动只判逐字节比对并写一行 `INFO`。
- `-rga3reject` 与 `-rga3fault` 各自单独运行，前提与 `-rga3` 相同，判据都要求 `VIDEO_STATE` 第 9 版的两核段读得到（读不到时不发坏表与肇事表、整组结束并写出原因）。`-rga3reject` 的 `IOVA_RESV` 一项要求本进程有内核预留区（`0xE02` 读到 `ResvSize` 为 0 时这一项记 `SKIP`）；`-rga3fault` 的两轮要求 `VideoRgaCores` = `0x3`（`Rg1Node` 读到 0 时第二轮记 `SKIP rga3 fault round2: one engine`），肇事表把写出地址指到 `0xE02` 核实没有映射的一段。

## 每一项的含义

前提的六项见 [design.md](design.md) 的"前提的六项"。测试组的每一项各占一行 `TEST <名字> PASS|FAIL <说明>`，`INFO` 行写这一次提交的返回码、私有数据长度、`CommandLength` 与读到的日志字节数；靠计数判定的非空提交另写监视栅栏值 1 与等待毫秒数。真实码流一组另写每块的地址与大小、写表条数与地址条数、栅栏、状态读数与 CRC32。

### `-reject`（14 项）

每张表只违反一条规则；除 `reject_flags_header` 外，判据是提交返回 `STATUS_SUCCESS` 且日志写出该条原因（原文见 `docs/video/engine/validation/reference.md` 第 2 节），`reject_flags_header` 的判据见下表与 [design.md](design.md) 的"拒绝原因行每个进程只写第一次"。规则与写表的选择按该文件第 4 节的单测输入。

| `TEST` 名 | 原因码 | 写表 | 期望的日志原文 |
|---|---|---|---|
| `reject_magic` | 0 | 头的 magic 用 `'VKGR'`（上下文的魔数） | `!= 'WKGR'` |
| `reject_version` | 1 | 版本 2 | `version 2 != 1` |
| `reject_unit` | 2 | 单元号 0 | `!= 1 (VDPU381)` |
| `reject_format` | 3 | 格式号 3 | `(HEVC = 0, H.264 = 1, VP9 = 2)` |
| `reject_count` | 4 | `Count` = 385 | `> 384` |
| `reject_align` | 5 | 一条 `0x022` | `not 4-byte aligned` |
| `reject_range` | 6 | 一条 `0x45C` | `> 0x458` |
| `reject_kernel` | 7 | 一条 `0x028`（启动位） | `is kernel-owned (start)` |
| `reject_dup` | 8 | 两条 `0x020` | `at entry ` |
| `reject_flags_entry` | 9 | 一条 `0x020`，条目标志 `0x0002` | ` flags 0x2` |
| `reject_flags_header` | 9 | 头的 `Flags` = 1，条目合法 | 本步没有 `vdec: job %u start: pid ` 一行，且本步写出了原因行，或本次监视栅栏到点后 `Reject` 严格 `n -> n+1` |
| `reject_iova_hi` | 10 | `0x200` 标地址，值 `0xFFE00000` | `>= 0xFFE00000` |
| `reject_iova_resv` | 11 | `0x200` 标地址，值 `0x00800000`（2 MiB 起 256 MiB 之内） | `in reservation [` |

- 每张表的 `Count` 不为 0（`reject_kernel` 用 `0x028`，其余按各自规则选寄存器）：空表没有可拒绝的内容，校验不产生原因行（[design.md](design.md) 的"四条接口事实"第 4 条）。
- 进程没有内核预留区（系统进程不预留，或预留失败时 `ResvStart`、`ResvSize` 为 0）时原因码 11 无法产生，`reject_iova_resv` 的说明行会写出这一条原因。
- 13 项之后另执行一项 `reject_then_again`（再交一张只写 `0x028` 的表）：13 次被拒之后提交入口仍然可用。判据是提交返回 `STATUS_SUCCESS`、本次监视栅栏到点、`Reject` 严格 `n -> n+1`、本步没有作业开始行。

### `-empty`（4 项）

| `TEST` 名 | 输入 | 期望 |
|---|---|---|
| `empty_nonexec` | `Count` = 0，命令缓冲 0 字节 | 返回 `STATUS_SUCCESS`；`Submit` 计数不动；本步日志没有 `vdec: submit` 行 |
| `empty_kernel_owned` | 一条 `0x028`，命令缓冲 64 KiB | 返回 `STATUS_SUCCESS`；日志 `... entry 1 reg 0x28 is kernel-owned (start), value 0x1` |
| `empty_again` | 一条 `0x028`，命令缓冲 64 KiB | 返回 `STATUS_SUCCESS`；本次监视栅栏到点；`Reject` 严格 `n -> n+1`；本步没有作业开始行 |
| `empty_no_reset` | — | 本次运行新增的日志里没有这四类行：`vdec: job ` + ` not started: waiting for the engine reset`、`vdec: engine reset (` + ` the queue is not clear`、`vdec: engine reset (` + `) failed:`、`vdec: job ` + ` timed out` |

- `empty_nonexec` 不再判驱动里的空提交那一档：那一档要 `DmaBufferSize` 为 0，而 0 字节的命令缓冲到不了驱动（开发板实测 `dxgkrnl` 受理但不下发 `[推断]`）。计数一动说明 `dxgkrnl` 下发了 0 字节的提交，那时这一档才测得到，本项的判据要改回按 `empty submission` 行判。
- 命令缓冲非空时，写表 `Count` 为 0 的表会启动一个没有寄存器的作业（单元不写寄存器，但会起 2 秒定时器），本组不提交这种表。
- 复位正常完成时日志有 `vdec: engine reset (...) done: ... node 1 resumes`，`empty_no_reset` 只写一行 `INFO`，不算失败。

### `-pcm`（4 项）

| `TEST` 名 | 输入 | 期望 |
|---|---|---|
| `pcm-176x144-key` | 176x144 的 I_PCM 关键帧 | 5 条判据；输出与图样逐字节相同 |
| `pcm-176x144-p` | 同尺寸的全跳过 P 帧 | 5 条判据；输出与关键帧逐字节相同 |
| `pcm-1920x1080-key` | 1920x1080 的 I_PCM 关键帧（编码高度 1088，SPS 裁掉底部 8 行） | 5 条判据；输出与图样逐字节相同 |
| `pcm-1920x1080-p` | 同尺寸的全跳过 P 帧 | 5 条判据；输出与关键帧逐字节相同 |

其余四条判据（提交、栅栏、状态、护栏）见 [design.md](design.md) 的"真实码流的五条判据"。`INFO` 行写每块的 GPU 地址与大小、写表条数与地址条数、`last` 的读数与 CRC32；日志里有完成行时另写判定名与微秒数。输出失败时用 `-save` 写出 NV12。

### `-h264`（13 项）

四段按解码顺序各帧一项：`h264-baseline-0..2`（3 帧，每帧 1 片）、`h264-main-0..2`（3 帧，每帧 1 片）、`h264-high-0..2`（3 帧，每帧 4 片，CAVLC、8x8 变换）、`h264-main-b-0..3`（4 帧，解码顺序 I、P、B、P）。每帧提交的码流只有这一帧的片（[design.md](design.md) 的"每帧的码流"）。每项判五条，输出比的是显示顺序到解码顺序映射后的 CRC32（`vdecprobe_vectors.h` 的 `DecodeIndex`）。`INFO` 写计算出的 CRC32 与期望值，完成行一条另带驱动读到的解码核出错状态字（`; decoder 0x384-0x39C = …`）；不同时 FAIL 行写两个值，随后是 `diag:` 诊断行（各平面的 CRC32、仍是填充值 `0xCD` 的行数、亮度与源图样逐宏块的差异、与参考面的差异、输出面与第一个参考面前 4 行的字节，见 [design.md](design.md) 的"比对失败时的诊断"）。

`-pcm` 与 `-h264` 加 `-frame-gap <毫秒>` 时，每一帧判完之后等这么多毫秒再提交下一帧，`TEST` 名、项数与判据都不变；用于运行时电源的判据，见 [design.md](design.md) 的"逐帧间隔"。

### `-h264conf`（4 项）

四段各一项：`h264conf-HPCAMOLQ_BRCM_B`、`h264conf-HPCVMOLQ_BRCM_B`（单色 4:0:0、CIF 352×288、100 帧）与
`h264conf-FREH10-1`、`h264conf-FREH10-2`（10 位 4:2:0、1920×1088；前者只有 I 切片，后者含 B 切片）。码流不内置，
`-h264conf <目录>` 给出磁盘上的目录（先按段名找子目录里的那一份，找不到再认 JVT 的 zip 解出来的平铺文件名；
码流文件名固定，见 `vdecprobe_filedec.h` 的 `k_h264Conf`）。每段前面一行 `INFO` 写这一段的官方参数，解码走 `-h264 -file`
的同一条路径（建段、附录 C.4 的输出次序、逐帧提交与判据），没有逐帧参照，因此解完记 PASS 并另写一行 `INFO` 写
帧数。单色与 10 位的子段另写一行 `INFO` 记行距与输出形状：单色的表面按 4:2:0 建、单元按 YUV400 只写亮度，摘要
只算亮度；10 位按 RK 紧凑 10 位核行距与摘要，裁剪起点不在整字节上时判 error（与 HEVC 的一致性窗口同一判据）。
寄存器库按能力之外拒绝时记 SKIP 并照抄库里那句原因（4:2:2、4:4:4、10 位的单色、FMO 四类；电脑上 `-h264 -scan
-file` 跑这四段今天是 `result=ok`，`decode=100`／`decode=358`／`decode=360`）。解析器拒绝、提交失败或设备出错记
FAIL。目录里没有这一段时记 SKIP 并给出找过的两条路径。`-h264conf` 单独运行：与别的组或 `-file` 同给时报错退出
（64）。前提（适配器、节点 1、上下文、日志、命令缓冲）不通时四段各写一行 SKIP。

### `-vp9`（54 项）

三段按解码顺序各帧一项：`vp9-conf-lf-deltas-0..31`（352x240，32 帧，其中 2 个隐藏帧）、`vp9-conf-size-66x66-0..10`（66x66，11 帧，1 个隐藏帧）、`vp9-conf-10bit-yuv420-0..10`（160x90，profile 2 的 10 位，11 帧，1 个隐藏帧）。每项判五条；显示帧比 CRC32（10 位先把紧凑 10 位拆成 P010 的排法再算），隐藏帧不比输出、其余四条照判；向量里没有 `show_existing_frame` 的帧，有的话不提交、按所指参考槽表面的 CRC 判（[design.md](design.md) 的"真实码流的五条判据"与"VP9 向量的来源、参照与核对"）。`INFO` 行写写表条数与地址条数、库选的帧上下文与缺失参考位图、每块的地址与大小、当前表面的行距与对齐高度、栅栏与状态读数、计算的 CRC32 与驱动完成行的判定名。每段第一帧不论成败另写一行 `diag: rows written below the 16-row aligned height`（读数与意义见 [reference.md](reference.md) 第 2 节，这是输出纹理对齐高度选择的读数依据）；显示帧比对失败时的 `diag:` 行见 [design.md](design.md) 的"比对失败时的诊断"，`-save` 给了目录时把该帧写成 `<段名>-<帧号>.nv12`（10 位 `.p010`）。

隐藏帧的 `slices` 读数不参与判据，也不能用来证明真正解码：VP9 没有经 MPP 验证的切片计数读回路径，板上输出错误的显示帧与按旧判据通过的隐藏帧都为 `slices 0`。`0x384`～`0x39C` 只继续作为错误诊断原值；没有可据以加强隐藏帧判据的新读数，详见 [design.md](design.md) 的"VP9 向量的来源、参照与核对"。

`-vp9-regs <文件>` 可与 `-vp9` 同用，只替换三个关键帧的写表；帧间帧仍由本库出表。文本格式与本地核对见"电脑上的运行"。板上对照命令：

```
vdecprobe-arm64.exe -vp9 -vp9-regs <文件> -save <目录>
vdecprobe-x64.exe -pcm -h264 -vp9 -vp9-regs <文件> -save <目录>
```

`INFO` 的 `vp9-regs: loaded section … entries=164` 证明该关键帧用了外部表。MPP 的写表由实际运行导出时，若三个关键帧因此变为 PASS，问题在本库的值；若仍 FAIL，保留保存帧、该行之后的内核写表回放与 `0x380` 读数，查内核自管步骤、时钟、缓存或 IOMMU，不能把失败归因到外部表的普通值。

### `-vp9 -load <秒>`（1 项）

持续负载在 `VideoEnable` = 1 时使用（硬件调度开或关都一样），节点 1 是 VDPU381；其余视频开关无需设置。单进程运行：

```
vdecprobe-arm64.exe -vp9 -load 20
```

程序先逐帧校验 `vp9-conf-lf-deltas`（352x240，32 帧），再按完整段持续提交至少 20 秒，最后核对最后一遍最后一帧的 CRC32。通过判据是初始校验各帧与 `TEST load_vp9` 全 PASS、`RESULT … fail=0`。开始行给出段名、尺寸、秒数与进程号；结束行给出负载帧数、耗时、帧率、栅栏等待合计与最大值、完整遍数，记录时保留这些读数。

两个或四个进程可同时运行同一命令，配合 dxgkrnl ETW 测量不同上下文在节点 1 上的硬件与软件排队。中间各遍没有输出表面回读、CRC32 或逐帧日志；初始校验的逐帧输出是预期行为。秒数只接受 1～600，且不能与其他测试组同用；用法错误的退出码为 2。

### `-hevc`（22 项）

三段按解码顺序各帧一项：`hevc-main-320x240-0..7`（8 帧，I 与 P，每帧 1 片，编码 320×256、可见 320×240）、`hevc-main-1280x720-0..7`（8 帧，I 与 B，每帧 2 片，高不是 64 的倍数）、`hevc-main10-320x240-0..5`（6 帧，Main10，10 位）。每帧提交的码流只有这一帧的片段：VPS、SPS、PPS、SEI 与 AUD 都不进码流，硬件从码流起点自己解析片头。每项判五条：提交返回成功、5 秒内等到监视栅栏、`0xE08` 的 `fail`/`timeout` 不增且 `Last` 符合完成、输出 CRC32 与向量头的参照相同、护栏页不变。10 位的输出先把 RK 紧凑 10 位按 P010 的排法拆开再算 CRC（字节排法见 [reference.md](reference.md) 第 5 节）。`INFO` 行写写表条数与地址条数、库的出参（`pps_id`、写了的短期集合、长期参考项数、缺失参考位图）、每块的地址与大小、当前表面的行距/对齐高度/位深、栅栏与状态读数、计算的 CRC32 与驱动完成行的判定名。每段第一帧不论成败另写一行 `diag: rows written below the 16-row aligned height`（行形与读数见 [reference.md](reference.md) 第 6 节）；显示帧比对失败时的 `diag:` 行见同一节，`-save` 给了目录时把该帧写成 `<段名>-<帧号>.nv12`（10 位 `.p010`）。三段没有隐藏帧，也没有 `show_existing_frame`。

### `-av1`（42 项）

八段按解码顺序各帧一项：`av1-1-b8-01-size-66x66-0..1`、`av1-1-b8-01-size-196x196-0..1`、`av1-1-b8-04-cdfupdate-0..1`、`av1-1-b8-06-mfmv-0..3`、`av1-1-b8-23-film_grain-50-0..13`、`av1-1-b10-00-quantizer-40-0..1`、`av1-1-b10-23-film_grain-50-0..13`、`av1-1-b8-16-intra_only-intrabc-extreme-dv-0..1`。每帧提交的码流只有这一帧的 tile 组载荷（整帧 OBU 的帧头之后、或独立 tile 组 OBU 的载荷），硬件从首 tile 偏移按 16 字节向下取整处开始读。每项判五条：提交返回成功、5 秒内等到监视栅栏、`0xE08` 的 `Av1Fail`/`Av1Timeout` 不增且 `Av1Last` 有 bit12、没有 bit13～18、输出 MD5 与向量头的参照相同、护栏页不变。8 位的输出是 NV12，按 Y、U、V 三个平面的可见区算 MD5；10 位的输出是 P010，每个样本右移 6 位取 10 位样值后按 16 位小端再算（[reference.md](reference.md) 第 8 节），口径与 libaom 的 `.md5` 相同 [参考: mesa/tests/vdecprobe/vdecprobe_av1_vectors.h:26-30]。`show_existing_frame` 的帧不提交，按所指表面的输出 MD5 判；隐藏帧提交但不比输出，其余四条照判。`INFO` 行写写表条数与地址条数、库的出参（primary ref、是否用默认 CDF、缺失参考位图、tile 数、tile 大小字段字节数、是否施加颗粒）、每块的地址与大小、当前表面的三个内部参考地址与后处理器输出地址、行距/对齐高度/位深、栅栏与 AV1 状态读数、计算的 MD5 与驱动完成行的判定名。每段第一帧不论成败另写一行 `diag: rows written below the visible height`（行形与读数见 [reference.md](reference.md) 第 8 节）；显示帧比对失败时的 `diag:` 行见同一节，`-save` 给了目录时把该帧写成 `<段名>-<帧号>.nv12`（10 位 `.p010`，输出本身就是 P010）。`-file <ivf> -md5 <md5>` 用磁盘上的一份 IVF 与 MD5 文本代替内置向量，段名取文件名去掉扩展名。

### `-av1fault`（2 项）

| `TEST` 名 | 输入 | 期望 |
|---|---|---|
| `av1_fault_badaddr` | 这一段第一帧（66×66 关键帧），后处理器输出的亮度地址换成映射范围内一段 `0xE02` 核实没有映射的地址 | 提交返回成功；日志有 `AV1 page fault` 行且带本进程 pid，或者这一帧判 `fail` 且 `Av1Last` 有 bit13（总线错误；开发板实测的形态是 `0x00002109`，VSI 不报故障）；栅栏在 5 秒内到点；进程正常；探针等到 `vdec: engine 1 (node 2): engine reset (...) done` 一行。之后重建设备与节点 2 的上下文，再解这一段的第一帧，输出 MD5 与参照相同 |
| `av1_fault_hwtimeout` | 同一帧，超时阈值写 1 | 作业判失败或超时（`INFO` 写出判定名或 `Av1Fail`/`Av1Timeout` 的增量；两个计数都没变时判名 `skipped`，不通过）；等到 AV1 的复位完成一行；重建设备与节点 2 的上下文，再解第一帧，输出 MD5 与参照相同 |

`-av1fault` 不在缺省组里。两项的 `INFO` 写提交返回码、栅栏值与毫秒数、`Av1Fail`/`Av1Timeout` 的前后读数与 `Av1Last`、页错误行原文或判定名；重建之后写节点 2 的新上下文与第一帧的五条判据、读数与 MD5，第一帧失败时写哪一条不符与读数。判据的现场归 [页错误](../../iommu/page-faults/testing.md) 与 [超时与单引擎复位](../../engine/engine-reset/testing.md)。

### `-av1fault`（2 项）

| `TEST` 名 | 输入 | 期望 |
|---|---|---|
| `fault_badaddr` | 176×144 I_PCM 关键帧，当前表面的亮度与 colmv 地址改为映射范围内一段 `0xE02` 核实没有映射的地址 | 这一笔被安全拒掉，两种受理方式都通过：单元页错误（页错误行带本进程 pid、栅栏在 5 秒内到点、随后有复位完成行），或提交入口拒收（`refused: … iova … has no mapping in the process's … page table`，原因码 12，没有页错误与复位）；进程正常；之后重建设备与上下文（页错误上报会把旧设备置为出错），再解一帧 176×144 I_PCM 通过 |
| `fault_badaddr_again` | 同上，第二次 | 同 `fault_badaddr`；去重标志 `IrqMmuShown` 是设备（适配器）级的，设备重建不清除，一次设备启动之内只有第一处页错误写 `first time` 行、其后只加计数；整轮日志里 `video: group … page fault … first time, later ones are only counted` 每个 (组号, 读或写) 组合只有一行。整轮日志指本进程这一次运行读到的新增日志：同一次设备启动之内先前运行或别的进程已经写过同一 (组号, 读或写) 的 `first time` 行时，往前查本次运行开始之前的日志（组号与读写取自本次运行里驱动写的那一行 `E vdec: page fault group …`，从最后一个 `I start device: rk3588gpu` 行之后找）：找到即通过并另写一行 `INFO` 引出那一行；有设备启动行而其后没有，判失败，原因里写那一行；日志里没有设备启动行时记 `SKIP`。两次都在提交入口被拒收时整轮没有页错误中断行：探针写一行 `INFO`（both frames were refused at the submit check）后判通过；拒绝行被日志环冲掉、地址也认不出来时记 `SKIP`，不判失败 |
| `fault_hwtimeout` | 176×144 I_PCM 关键帧，reg32（`0x080`）写 1 | 作业判 `done`（`INFO` 写出判定名）：驱动在提交入口把低于软件预算（1.2 s）的 reg032 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，编译期断言 Floor < 预算 < TDR 假设 2 s），1 个计数已不能把作业掐断；单元不复位，驱动日志里有一行 `reg032 … used 0x…, floor 0x…: raised to the floor`（只在引擎前几个作业写，读不到时以 `done` 为准）；重建设备与上下文，再解一帧 176×144 I_PCM 通过。作业反而判 `fail`/`timeout` 说明下限没有生效，这一项 FAIL |

`-fault` 不在缺省组里。每个用例的 `INFO` 写提交返回码、栅栏值与毫秒数、`0xE08` 的 `fail`/`timeout` 变化与 `last` 读数、页错误行原文、提交侧拒绝行原文或判定名；`fault_badaddr` 另写重建各步的 NT 码。判据的现场归 [页错误](../../iommu/page-faults/testing.md) 与 [超时与单引擎复位](../../engine/engine-reset/testing.md)。

### `-enginetdr`（1 项）

| `TEST` 名 | 输入 | 期望 |
|---|---|---|
| `enginetdr` | 1920×1080 I_PCM 关键帧，同一份写表不等完成连续提交 32 次，随后一次 `D3DKMTEscape`（`D3DKMT_ESCAPE_TDRDBGCTRL`、`D3DKMT_TDRDBGCTRLTYPE_ENGINETDR`、`NodeOrdinal` 1） | 转义返回 `STATUS_SUCCESS`；10 秒内出现驱动的结论行 `W tdr: ResetEngine node 1 (video …): last aborted fence <n>, …`；中止栅栏号不小于复位之前本进程最后一个完成行的栅栏号（有完成行时）；重建设备与上下文之后同一关键帧的五条判据与输出逐字节比对通过。转义被拒时记 `SKIP` 并写出返回码 |

`-enginetdr` 单独运行，不在缺省组里，每次运行只发一次转义。它走系统的 `DxgkDdiResetEngine`，与 `-fault` 的驱动自行复位是两条路；判据的现场归 [超时与单引擎复位](../../engine/engine-reset/testing.md)。各行的原文见 [reference.md](reference.md) 第 29 节。

### `-mcore`（83 项）

六次运行共 65 帧加 18 项按次运行。每帧名 `mcore-<运行号>-<A|B><帧号>`，判四条：提交返回成功、5 秒内等到监视栅栏、输出与向量头的 CRC32 相同、护栏页不变（不判按帧的作业计数，见 [design.md](design.md) 的按次运行判定；先手判最后一遍）。每次运行先准备两个上下文的全部帧，再连续提交先手的整段（重复到不少于 `-mcorelead` 个作业，缺省 64）与后手的一遍；两个上下文用哪个核在运行中会互换（分派规则见 [design.md](design.md) 的"计划与分派"）。每次运行另有 `mcore-<运行号>-errors`、`-dispatch`、`-pair` 三项：

| 运行 | A 的段（帧） | B 的段（帧） | 次序 | 先手遍数 | 期望 `Start` | 期望 `Vd1Start` |
|---|---|---|---|---|---|---|
| 1 | `main`（3） | `high`（3） | `AB` | 22 | +66 | +3 |
| 2 | `main`（3） | `high`（3） | `BA` | 22 | +66 | +3 |
| 3 | `baseline`（3） | `main-b`（4） | `AB` | 22 | +66 | +4 |
| 4 | `hevc-main-320x240`（8） | `hevc-main-1280x720`（8） | `AB` | 8 | +64 | +8 |
| 5 | `hevc-main-320x240`（8） | `hevc-main-1280x720`（8） | `BA` | 8 | +64 | +8 |
| 6 | `hevc-main10-320x240`（6） | `hevc-main-320x240`（8） | `AB` | 11 | +66 | +8 |

上表的两列期望启动数与提交的总数只写进 `INFO` 行，不参与判据。`-mcorelead 1` 时每次一遍，上表的先手遍数都是 1。

- `-errors`：`Fail`、`Timeout`、`Vd1Fail`、`Vd1Timeout`、`Vd1Fault`、`Vd1Reset` 的增量都为 0（按 32 位无符号相减，累计计数会回绕）；本次运行的日志段里没有本进程的 `timed out`、`page fault`、`engine reset (` 行。
- `-dispatch`：三条同时成立（次序固定，第一条不成立即停）：`Start`（vdec0 自己的启动数）与 `Vd1Start`（vdec1 的启动数）的增量之和等于本次运行提交的作业数；两个引擎的启动增量都不小于 1；`DecMcPairStart` 的增量不小于 1。`FAIL` 行写出不成立的那一条与两个引擎各自的增量。
- `-pair`：`DecMcPairStart`（一个引擎开始执行时另一个引擎正在执行）的增量不小于 1。

每一次运行的 `INFO` 写这次运行的次序、两段、期望与先手遍数，另一行写先手整段提交的总时长、后手第一次提交距先手最后一次提交的时长与 `DecMcNodeInflightMax`（`dispatch` 失败时按它决定 `-mcorelead`），再一行写前后两次 `VIDEO_STATE` 的三项计数与两核调度段的读数（只作判读，不判）。每帧另写一行 `INFO`，写提交码、栅栏值与耗时、读回的 CRC32 与期望；HEVC 的隐藏帧比输出一行写 `(hidden frame, the output is not compared)`。组末一行 `INFO` 汇总六次运行观察到的两个引擎启动数与 `DecMcPairStart` 的合计。行形见 [reference.md](reference.md) 第 13 节。

前置判定为 `SKIP` 时整组只有一行 `TEST mcore SKIP`：`VIDEO_STATE` 版本不到 6 或长度不到 392 字节，或 `Vd1Node` 为 0（`Parameters\VideoDec1` 不是 1，或 vdec1 没有起来）。`Vd1Node` 与 `VdecNode` 不同时整组一行 `TEST mcore FAIL`。这一组需要对两台设备各建一份解码缓冲，一块 64 KiB 的命令缓冲各一份；组末拆掉第二台设备。不在缺省组里。

### `-mcorefault`（28 项）

两次故障运行加两次恢复运行。两次故障运行都用 A = `main`、B = `high`（各 3 帧），A 的第 2 帧（帧号 1）的输出地址换成一个没有映射的地址，之后 A 不再提交；次序 `AB` 时这一帧要落在 vdec0 上，次序 `BA` 时要落在 vdec1 上。提交次序按坏帧落在哪一侧分：次序 `AB` 时 A 先提交第 0、1 帧（不重复），B 整段一遍——两个核都空闲时坏帧按分派规则取主引擎；次序 `BA` 时 B 先提交第 0 帧，等主引擎的启动计数出现增量（`VIDEO_STATE` 的主引擎启动计数比交帧前多 1；紧循环读，两次读之间只让出 `SwitchToThread`、不让出固定时长，上限按 `QueryPerformanceCounter` 计 200 毫秒；轮询读到增量时那一帧才开始启动），再把整段的其余各帧交完，之后 A 提交第 0、1 帧（在途数为 0）：坏帧分派时那一帧已完成并出队，主引擎的队列里仍排着 B 的作业（作业完成后才出队，正在执行的那一帧也算一个），A 的第 0 帧按规则进 vdec1，坏帧跟着留在 vdec1。判 `bad` 之前先按 `Vd1Fault` 的增量判坏帧实际落在哪个核（`VpmLandingFromState`，见 [design.md](design.md) 的"故障运行"）：落错时这一次运行作废，四项各写一行 `SKIP`，等落错的那个引擎复位完成之后重做，最多 3 次；3 次都落错时四项记 `FAIL`。运行前的 `VIDEO_STATE` 读不到时落核判不了，按四项各自的判据判（不 `SKIP`、不重试）。每次故障运行四项：

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `mcorefault-<vdec0\|vdec1>-bad` | 坏帧的栅栏在 5 秒内到点，且驱动写出带本进程号的 `vdec: page fault group … pid …` 行（3 秒内） | 坏帧不写逐帧行；这一项就是它的判定 |
| `mcorefault-<vdec0\|vdec1>-other` | B 的每帧通过（提交成功、栅栏到点、CRC32 与向量相同、护栏页不变），B 的提交一次也没有回 `0xC01E0200` | 另一台设备没有被置为出错 |
| `mcorefault-<vdec0\|vdec1>-isolation` | `Vd1Fault`、`Vd1Reset` 的增量在坏帧于 vdec1 时都是 1、在 vdec0 时都是 0；本次运行日志里的复位完成行只出现在执行坏帧的那个引擎上 | vdec1 的复位行行首是 `vdec: engine 3 (node 1): engine reset (`，vdec0 的是 `vdec: engine reset (` |
| `mcorefault-<vdec0\|vdec1>-recovery` | 复位之后按 `-mcore` 的运行 1 再解一次，`errors`、`dispatch`、`pair` 三项都通过 | 该次恢复运行的逐帧行名带 `-recovery-` |

两次恢复运行的逐帧判据同 `-mcore` 的逐帧（四条，不判按帧的作业计数）。故障运行的逐帧行只有 A 的第 1 帧与 B 的三帧（A 的余下帧不提交、不写行）；A 的那一帧与 `other` 的三帧都要求通过，`bad` 一项不为它们背判。各项的 `INFO` 行与 `FAIL` 说明见 [reference.md](reference.md) 第 14 节。

判读：

- `-bad` FAIL：先看页错误行与坏帧的 `INFO`。提交返回不是成功码时查写表（`entries`、地址条数）与那台设备是否已被前一组置为出错；栅栏不到点时看内核日志的 `vdec: job … not started`、`vdec: page fault group …` 与复位行。
- `-other` FAIL：另一台设备的提交回了 `0xC01E0200` 说明系统中把两台设备一起置为出错（隔离不成立，查页错误上报的 `FaultedDeviceId`）；帧本身不符时按与 `-mcore` 的逐帧相同的办法查。
- `-isolation` FAIL：`Vd1Fault`、`Vd1Reset` 与坏帧的引擎不符时，先确认运行期间没有别的解码进程、`VIDEO_STATE` 是第 6 版；两个引擎都有复位行时按 [两核调度](../../engine/multicore/testing.md) 的按引擎复位查。
- `-recovery` FAIL：先看恢复运行的 `-errors`、`-dispatch`、`-pair` 三项（它们不单独写行，`INFO` 行给读数）。`-dispatch` 不符时多半是 vdec1 在复位里被标为失效（内核日志 `engine reset (...) failed`），`-errors` 不符时查复位是否与恢复运行重叠。

前置判定、`SKIP` 与 `FAIL` 的行与 `-mcore` 相同（整组一行 `TEST mcorefault …`）。本组不打开第二台设备之外的资源；两次故障运行之后各重建 A 的设备，B 不重建。不在缺省组里。

### `-rga3`（2 项）

前提与判据见 [design.md](design.md) 的"`-rga3`"一节；行形见 [reference.md](reference.md) 第 26 节。组体在 `vdecprobe_rga3.h`，单独运行、不进缺省组；写表由纯函数 `VpRga3CopyTable` 生成，不在探针里写死 48 个常数。

| `ITEM` 名 | 判据 | 说明 |
|---|---|---|
| `rga3 copy 128x64` | 提交返回成功、5 秒内等到监视栅栏、两块分配的护栏页不变、读回目的块与源块逐字节相同 | 失败行写分类：`UNCHANGED`、`RB_SWAPPED`、`ALPHA_ZERO` 或 `OTHER`（第一个不同的偏移与期望、读到的各四个字节）；分类只按读回的数据判，不改写表重试 |
| `rga3 dual 1280x720` | 两个上下文各提交 8 张 1280×720 的拷贝表（交替提交、不等完成），两个栅栏到点、16 个目的块逐字节相同、护栏页不变；`VIDEO_STATE` 第 9 版读得到时 `Rg1Start` 的增量大于 0（原因按 `Rg1Submit` 分档），`RgMcPairStart` 只在 `RgMcNodeInflightMax` ≥ 2 时判 | `Rg1Node` 为 0 时写一行 `SKIP rga3 dual: one engine`；第 9 版读不到时只判比对并写一行 `INFO` |

跳过与组级判定：没有本驱动的适配器或名字表里没有 `RGA3` 时整组一行 `SKIP`（`RESULT` 的 `skip` 字段加一，退出码仍是 0）；名字对而引擎类型不是 4 时 `ITEM rga3 node` 记 `FAIL` 并写出读到的类型。本组与其它组互斥；开发板上先 `copy` 后 `dual`（内核日志的作业开始与完成行、`INT_RAW` 原值在板上另核，本组不读日志）。

### `-rga3reject`（5 项）

前提与判据见 [design.md](design.md) 的"`-rga3`"一节；行形见 [reference.md](reference.md) 第 26 节。组体在 `vdecprobe_rga3.h`，单独运行、不进缺省组，与 `-rga3`、`-rga3fault` 互斥；五张坏表由纯函数 `VpRga3BadBuild` 以一张好表为底生成（每张只改一处），随后的好表就是这份底表。

| `ITEM` 名 | 违反的规则（原因与字段） | 判据 |
|---|---|---|
| `rga3reject drop-1bc` | 删去 `0x1BC` 一条（47 条）：`FORMAT`，字段 `entry.cmd_regs` | 坏表的提交返回 `STATUS_SUCCESS`、监视栅栏仍然推进、目的块仍是 `0xCD`（没有写出）、`0xE08` 第 9 版两核 `Reject` 的合计增量加一；随后同一上下文提交好表，目的块逐字节相同、护栏页不变 |
| `rga3reject rsvd-1bc` | `0x1BC` 改 1：`FORMAT`，字段 `entry.reserved_1bc` | 同上 |
| `rga3reject fmt-0x501` | 头的格式改 `0x501`：`FORMAT`（头上的原因） | 同上 |
| `rga3reject unit-6` | 头的单元改 6（VEPU121）：`UNIT` | 同上 |
| `rga3reject iova-resv` | 写出地址 `0x1B0` 改成预留区里的地址：`IOVA_RESV` | 同上；本进程没有内核预留区（`ResvSize` 为 0）时写一行 `SKIP rga3reject iova-resv: …` 并跳过这一项 |

跳过与组级判定与 `-rga3` 相同（组名换成 `rga3reject`）；`0xE08` 的两核段读不到时不发坏表、整组结束并写出原因（返回码与栅栏对拒绝与接受不分）。开发板上 `Rg0Reject` 增量 5 与内核日志的条目级拒绝行（`entry.cmd_regs`、`entry.reserved_1bc` 两个字段名）在板上另核，本组不读日志。

### `-rga3fault`（2 或 4 项）

前提与判据见 [design.md](design.md) 的"`-rga3`"一节；行形见 [reference.md](reference.md) 第 26 节。组体在 `vdecprobe_rga3.h`，单独运行、不进缺省组，与 `-rga3`、`-rga3reject` 互斥；肇事表由纯函数 `VpRga3FaultBuild` 以好表为底生成（只改写出地址 `0x1B0`），地址用各故障组共用的 `VpFindUnmapped` 取（`0xE02` 核实没有映射）。每次提交肇事表之前都先建好所用上下文的全部块（每块映射、驻留、等分页栅栏、`0xE02` 核对第一页与护栏页已映射），再找地址，最后提交：本进程的页表根在第一次有映射执行之后才记下，之前 `0xE02` 回 `levels` 0，任何地址都判不了。第二轮的肇事设备是重建过的新设备，地址在第二轮的块建好之后重新找。找不到地址时对应的 `round` 项判 `FAIL`、不提交肇事表，`INFO` 行写出试了几个地址、有映射与判不了各几个，以及最后一次的 `root`、`flags` 与 `levels`。

| `ITEM` 名 | 判据 | 说明 |
|---|---|---|
| `rga3fault round1` | 肇事表的提交返回成功、监视栅栏推进（作业以故障或失败结束、不挂死）、`0xE08` 里肇事核的 `Fault` 与 `Reset` 各加 1、另一核的 `Fail`、`Fault`、`Reset` 不变 | 栅栏到点后复位计上 `Reset` 可能要等，两秒内轮询两核段；失败行写出两核的 fault、reset、fail 前后读数 |
| `rga3fault copy-after-1` | 肇事设备重建设备之后再执行一张 128×64 的拷贝表，逐字节相同、护栏页不变 | 页错误上报之后系统把这台设备置为出错（照 `-fault` 与 `-mcorefault` 的同一结论），重建换掉的就是它 |
| `rga3fault round2` | 另一上下文先提交一个 1280×720 的好作业占住先选中的核（不等完成），肇事作业随即提交、落在另一核；判按核隔离同第一轮，且肇事核与第一轮不同（两核各一次） | `Rg1Node` 读到 0 时写一行 `SKIP rga3 fault round2: one engine`；肇事作业又落在同一核时判 `FAIL` 并写核号 |
| `rga3fault copy-after-2` | 第二轮的肇事设备重建之后再执行一张拷贝表，逐字节相同 | 同 `copy-after-1` |

跳过与组级判定与 `-rga3` 相同（组名换成 `rga3fault`）。开发板上的内核日志行（`video: rga<n> engine reset (`，原因是页错误）在板上另核，本组不读日志。

### `-iep2`（3 项与 1 个记录项）

前提与判据见 [design.md](design.md) 的"`-iep2`"一节；行形见 [reference.md](reference.md) 第 27 节。组体在 `vdecprobe_iep2.h`，单独运行、不进缺省组；写表由纯函数 `VpIep2Table` 生成，不在探针里写死 60 个常数。画面是 64×64 的 NV12（行距 64 字节），I1O1T 与 BYPASS 两种模式。

| `ITEM` 名 | 判据 | 说明 |
|---|---|---|
| `iep2 i1o1t 64x64` | 提交返回成功、5 秒内等到监视栅栏、六块分配的护栏页不变、输出顶场（前 6144 字节）与均匀灰的输入逐字节相同（Y 全 `0x5A`、UV 全 `0x80`）；结果项判定为 1（完成）、`ReadOk` 1、`INT_STS` 的 bit0 为 1、用户序号对得上 | 失败行写提交返回码、栅栏、结果项的读数，或分类与首差偏移（`UNCHANGED` 写整块仍是 `0xCC`）；均匀输入是唯一能逐字节预期的输入 |
| `iep2 bypass 64x64` | 图样输入（Y 的 `(x, y)` 为 `(x*4+y)&0xFF`、UV 为 `(x*2)^y`）、`DIL_CONFIG0` 的模式 8，顶场与输入逐字节相同；结果项同 i1o1t | 失败行写分类（`UNCHANGED` 或 `OTHER` 加首差偏移与两个值）；这一项失败不影响 i1o1t |
| `iep2 result 3 jobs` | 连续提交 3 个 i1o1t 作业不等完成，等最后一个栅栏之后按 3 个用户序号各取一项结果，三项都判定完成、`ReadOk` 1、用户序号对得上 | 证明结果环按上下文与用户序号取项，而不只保留最近一项 |
| `iep2 edge`（记录项） | 不判通过与否：输入只请求帧长 6144 字节、不另留余量（数据区按页取整成 8192，6144～8191 也是已映射的 `0x80`），三行 `INFO` 写出帧长与数据区、栅栏是否到点、提交返回码、结果项的判定与 `ReadOk`、`INT_STS`，以及 `VIDEO_STATE` 第 10 版 `IepStart`、`IepDone`、`IepFault`、`IepReset` 的前后读数 | I1O1T 下硬件会读到源缓冲末尾之后；探针的每块分配在数据区之后都有一页已映射的护栏页，因此"源缓冲末尾紧贴未映射页"构造不出来，结论写进本节"验证记录" |

跳过与组级判定：没有本驱动的适配器或名字表里没有 `IEP2` 时整组一行 `SKIP`（`RESULT` 的 `skip` 字段加一，退出码仍是 0）；名字对而引擎类型不是 4 时 `ITEM iep2 node` 记 `FAIL` 并写出读到的类型。内核日志的每个作业 `INT_STS` 原值在板上另核，本组不读日志；`gpudiag state` 的 `IepStart`、`IepDone` 大于 0 也在板上核。

### `-iep2reject`（4 项）

前提与判据见 [design.md](design.md) 的"`-iep2`"一节；行形见 [reference.md](reference.md) 第 27 节。组体在 `vdecprobe_iep2.h`，不进缺省组；四张坏表由纯函数 `VpIep2BadBuild` 以一张好表为底生成（每张只改一处），随后的好表就是这份底表。

| `ITEM` 名 | 违反的规则（原因与字段） | 判据 |
|---|---|---|
| `iep2reject drop-17c` | 删去 `0x17C` 一条（59 条）：`FORMAT`，字段 `entry.cfg_regs` | 坏表的提交返回 `STATUS_SUCCESS`、监视栅栏仍然推进、顶场仍是 `0xCC`（没有写出）、`0xE08` 第 10 版 `IepReject` 的增量加一；随后同一上下文提交好表，顶场逐字节相同、护栏页不变 |
| `iep2reject reset-bit21` | `0x004` 置 bit21（软复位位）：`FORMAT`，字段 `entry.config0_reset` | 同上 |
| `iep2reject fmt-0x601` | 头的格式改 `0x601`：`FORMAT`（头上的原因） | 同上 |
| `iep2reject iova-resv` | `0x060` 改成预留区里的地址：`IOVA_RESV` | 同上；本进程没有内核预留区（`ResvSize` 为 0）时写一行 `SKIP iep2reject iova-resv: …` 并跳过这一项 |

`0xE08` 的 IEP2 段读不到（版本不到 10）时不发坏表、整组结束并写出原因（返回码与栅栏对拒绝与接受不分）。开发板上内核日志的条目级拒绝行（`entry.cfg_regs`、`entry.config0_reset` 两个字段名）在板上另核，本组不读日志。

### `-iep2fault`（2 项）

前提与判据见 [design.md](design.md) 的"`-iep2`"一节；行形见 [reference.md](reference.md) 第 27 节。组体在 `vdecprobe_iep2.h`，不进缺省组；肇事表由纯函数 `VpIep2FaultBuild` 以好表为底生成（只改顶场输出地址 `0x0B0`），地址用各故障组共用的 `VpFindUnmapped` 取（`0xE02` 核实没有映射）。次序是先按 `-iep2` 的做法建好六块（每块映射、驻留、等分页栅栏、`0xE02` 核对第一页与护栏页已映射），再找地址，最后提交：本进程的页表根在第一次有映射执行之后才记下，之前 `0xE02` 回 `levels` 0，任何地址都判不了。找不到地址时 `iep2fault round` 判 `FAIL`、不提交肇事表，`INFO` 行写出试了几个地址、有映射与判不了各几个，以及最后一次的 `root`、`flags` 与 `levels`。`0xE08` 的 IEP2 段读不到时同样不提交肇事表。

| `ITEM` 名 | 判据 | 说明 |
|---|---|---|
| `iep2fault round` | 六块建好之后找到一个 `0xE02` 核实没有映射的地址；肇事表的提交返回成功、监视栅栏推进（作业由硬件超时收尾、不挂死）、`0xE08` 第 10 版 `IepFault` 与 `IepReset` 各加 1 | 页错误之后不立即复位（照厂商：ISR 屏蔽 IOMMU 中断、作业等硬件超时结束之后复位），栅栏到点后两秒内轮询 IEP2 段等两个计数都到位；栅栏到点后 `INFO` 行写 `IepFault`、`IepReset`、`IepStart`、`IepDone` 的前后读数，失败行写出不符的那一个 |
| `iep2fault i1o1t-after` | 重建设备之后重读预留区，再执行一个 I1O1T 作业，顶场与输入逐字节相同、结果项同 `-iep2` | 页错误上报之后系统把这台设备置为出错，重建换掉的就是它；重建不等驱动的复位完成 |

开发板上 `IepFault`、`IepReset` 各加 1、内核日志的 `video: iep2 engine reset (` 一行与"之后 `i1o1t` 仍 PASS"在板上另核，本组不读日志。

### `-mpeg2`（38 项）、`-mpeg1`（32 项）、`-mpeg4`（16 项）

在 VDPU121 的节点上直接提交，前提的六项与 `-h264` 相同。每幅要解的图像（MPEG-4 每个编码的 VOP）一行 `TEST <运行>-<解码次序的序号>`，判据按次序取第一条不成立的写进说明：

1. 寄存器库出写表：库拒绝时说明写字段名、取值与原因码（`<字段> = <值> was refused before the submission (reason <n>)`）。
2. 提交返回 `STATUS_SUCCESS`。
3. 5 秒内等到栅栏。
4. `0xE08` 的 VDPU121 一段：`LegFail`、`LegTimeout` 不变，`LegDone` 增加，`LegLast`（中断里判过的状态字原值）有完成位 bit4、没有错误位（掩码 `0x3160`）。说明写判定名（`LegFail rose`、`LegDone did not rise`、`LegLast has an error bit` 等）与各读数；读不到时写 Escape 的 nt 与信封状态。`LegDone` 一项判的是作业确实在 VDPU121 上完成：提交在别的节点的上下文上时，驱动按单元号不符拒绝、在那个节点上按序完成，VDPU121 的三个计数都不动、`LegLast` 仍是上一个作业的状态字，只有完成数能看出来（开发板实测）。
5. 各块的护栏页不变。
6. 完成一帧的图像（帧图、场对的第二场、编码的 VOP）：原生缓冲的可见区与参照逐块比，16×16 亮度块与 8×8 色度块的样本和与参照之差不超过块内样本数的 2 倍。CRC32 与参照相同时 `INFO` 另写 `bit-exact`。

| 运行 | 码流 | 内容 |
|---|---|---|
| `mpeg2-matrixbench` | 自制基本流（`vdecprobe_mpeg2_gen.py` 编出），712×232 | 10 幅帧图，I、P、B，第一个 GOP 封闭，宽高不是宏块的整数倍，缺省量化矩阵，每幅 15 片 |
| `mpeg2-sony-ct3` | 自制基本流（同一脚本逐位写出），320×256 | 10 幅 7 帧：顶场先的 I/P 场对、底场先的 B 场对、底场先的 I/P 场对、两幅 P 帧图、两幅 B 帧图，第 1 幅的量化矩阵扩展只载帧间一张、其后各幅沿用，7 帧输出 |
| `mpeg2-field` | 自制基本流（同一脚本逐位写出），352×256 | 8 幅场图 4 帧，全是场对（顶场 I，其后都是 P 图），载入帧内与帧间两张量化矩阵，4 帧输出 |
| `mpeg2-matrixbench-both` | 同 `mpeg2-matrixbench` | 按 `MPEG2and1_VLD` 的模式交给寄存器库（按 `wBitstreamPCEelements` 认出 MPEG-2） |
| `mpeg1-zelda` | 自制基本流（同一脚本编出），192×128 | 10 幅，I、P、B，第一个 GOP 封闭，每幅 8 片 |
| `mpeg1-japad` | 自制基本流（同一脚本编出），320×192 | 12 幅，每幅 12 片；不封闭的第一个 GOP 里紧跟 I 的两幅 B 没有前向参考，照参照解码器不解，各写一行 `INFO` |
| `mpeg1-zelda-both` | 同 `mpeg1-zelda` | 按 `MPEG2and1_VLD` 的模式（`wBitstreamPCEelements` = 0 认出 MPEG-1） |
| `mpeg4-demo` | 自制基本流（`vdecprobe_mpeg4_gen.py` 编出），320×240 | Simple profile，4 个 VOP（I、P），带视频包，VOP 头的时间增量 15 位 |
| `mpeg4-packed` | 自制基本流（`vdecprobe_mpeg4_gen.py` 编出），544×352 | 15 个 VOP：I、P、B 与三个不编码的 VOP（不起作业，各写一行 `INFO`，内容等于前向参考那一帧） |

组开始时按节点元数据找 `VDPU121`：找不到时这一组的每次运行一行 `TEST <运行> SKIP  -mpeg<n>: no VDPU121 node: …`，说明列出节点 1～7 查到的节点名与引擎类型；找到而无法创建上下文时每次运行判 `FAIL`，说明写 `D3DKMTCreateContextVirtual` 的返回值。一幅图像在设备上失败时，`INFO` 打出驱动为本进程写的 `video: v121 job … failed (` 一行，再等 `video: v121 engine reset (…) done:` 一行（上限 10 秒）；提交回 `0xC01E0200` 时这一次运行停下，下一次运行之前重建设备与两个上下文。`-save <目录>` 时超差的帧按可见区写成 `<运行>-<序号>-f<输出帧号>.nv12`。

### `-d3d11legacy` 的 MPEG 一半（12 项）与 `-d3d9mpeg2`（5 项）

经系统的视频接口交本驱动的用户态驱动解码，只显式给出时运行，不进缺省组，不开窗口、不绘制。`-d3d11legacy` 一个开关运行两半：先本节的 MPEG 一半，再 VP8 一半（见"`-d3d11legacy` 的 VP8 一半"）；两半各自打开设备，`adapter`、`caps_device` 各出现两次，全部通过时共 34 行 `TEST`（MPEG 一半 12 行、VP8 一半 22 行）。

| `TEST` 名 | 判据 |
|---|---|
| `adapter`、`caps_device` | 同 `-d3d11dec` |
| `legacy_profiles` | `0xE08` 的 `LegNode` 非 0 时 `MPEG2_VLD`、`MPEG1_VLD`、`MPEG2and1_VLD`、`MPEG4PT2_VLD_SIMPLE`、`MPEG4PT2_VLD_ADVSIMPLE_NOGMC` 五个都报，为 0 时都不报；读不到 `0xE08` 时 `SKIP`，报出的仍解 |
| `d11_<运行>`（九项，运行同上表） | 按运行的 profile 建解码器（`ConfigBitstreamRaw` 必须为 1）与 4 层 NV12 纹理数组，每幅图像交图像参数、量化矩阵、片控制与码流（MPEG-4 的码流按 128 字节的整数倍交、尾部补 0），完成一帧时读回那一层与参照逐块比（判据同上节第 6 条）；`LegDone` 增加不少于作业数，`LegFail`、`LegTimeout` 不变。profile 没有报出时：`LegNode` 非 0 判 `FAIL`，否则 `SKIP` |
| `d9_adapter`、`d9_device` | 同 `-d3d9dec` |
| `d9_mpeg2-<段>`（三项：`matrixbench`、`sony-ct3`、`field`） | 经 DXVA2 的 `DXVA2_ModeMPEG2_VLD`，解码目标是 4 个 NV12 表面，读回是只读 Lock；判据同 `d11_<运行>` |

每帧一行 `INFO` 写图像序号、表面号、输出帧号与 CRC、超差块数和最差的一块；直接提交组同一帧的 CRC 写在第 10～12 步的 `INFO` 里，两者应当相同（前端只做拷贝）。无法创建与超差在本驱动上判 `FAIL`，带 `-anyadapter`（或 D3D9 选到别家显卡）时记 `SKIP`。

### `-vp8`（173 项）

`vp8-tables` 一项：探针的 RFC 6386 更新概率表与寄存器库的相同。`vp8-own-<段号>-<帧号>` 172 项：自制 18 段各前 10 帧（008 只有 2 帧，脚本 vdecprobe_vp8_gen.py 交本机 libvpx 编出），一帧一交到 VDPU121 节点，判据是提交成功、5 秒内等到栅栏、`LegDone` 加 1 且 `LegFail`、`LegTimeout` 不变、`LegLast` 有完成位（bit4）没有错误位（`0x3160`）、护栏页不变、Host 帧头走读与库相同，显示帧另比 MD5（018 的第 5 帧是隐藏帧，只交不比）。节点找不到时只有一项 `vp8-context` FAIL。

### `-jpeg`（11 项）与 `-jpegreject`（4 项）

`jpeg-<名>` 十一项：十张内置图与运行时拼出的 `big-4096`，一张一交到 RKJPEGD 节点；作业判据同 `-vp8`（计数取 `JpgDone` 等，`JpgLast` 要有完成位 bit9、没有错误位 `0x3C00`），输出与 WIC 平面 YCbCr 比 PSNR，亮度与色度都不低于 40 dB；`gray` 另要求色度全为 `0x80`。`crtab0` 的 SOS 里 Cr 与 Cb 用不同的霍夫曼表，验证寄存器库按分量写三组表；`ycbcr420-dri4` 与 `ticket267` 带重启间隔；`mjpeg-field` 不带霍夫曼表（按缺省表）；`big-4096` 带 4,096 个重启间隔。节点找不到时只有一项 `jpeg-context` FAIL。`jpegreject-<名>` 四项：`arith`（SOF9）期望 `SOF`，`12bit`（SOF1，12 位）期望 `BIT_DEPTH`，`progressive`（SOF2，四个扫描）期望 `MULTI_SCAN`，`truncated`（SOS 段被截掉一个字节）期望 `SCAN`。

### `-d3d11legacy` 的 VP8 一半（20 项）

在同一开关的 MPEG 一半之后运行，开头另有本半的 `adapter`、`caps_device` 两行（判据同 `-d3d11dec`）。`dec_vp8_profile`：节点元数据里有 VDPU121 节点时应报 VP8_VLD，没有时不报（读不到元数据时不推期望，记 PASS）。`dec_vp8_001`～`dec_vp8_018`：每段经 D3D11 解码，显示帧的 MD5 与 libvpx 的相同。`dec_vp8_counters`：`LegDone` 增加不少于提交的帧数，`LegFail`、`LegTimeout` 不变。

### `-d3d11jpeg`（14 项）

经 D3D11 视频接口解 `-jpeg` 组的同一批图，读回与直接提交（在 RKJPEGD 节点上另建上下文，`VpjDecodeDirect`）的输出可见区逐字节相同。`d3d11jpeg-<名>` 十一项按图的采样选 MJPEG_VLD_420、_422、_444（单分量取 _420），第一项（`testorig`）另核五类缓冲：图像参数、量化表、霍夫曼表、码流取得到且不小于 64、512、2,176 字节与码流长度，片控制取不到；`gray` 另要求读回的色度全为 `0x80`；`big-4096` 的 `INFO` 写解码加读回的毫秒数。`d3d11jpeg-testorig-jpeg420` 用 JPEG_VLD_420 解同一张，`d3d11jpeg-ticket267-yuy2` 用 MJPEG_VLD_422 以 YUY2 输出、直接提交也取 YUY2。`d3d11jpeg_counters`：`JpgDone` 增加不少于两条路径的作业数之和，`JpgFail`、`JpgTimeout` 不变。没有 `RKJPEGD` 节点时十四项记 `SKIP  no RKJPEGD node`；节点在而某个 profile 没报时十四项判 `FAIL`；`-expect-video jpeg-only` 时 JPEG 按应报判。带 `-anyadapter` 时没有直接提交一侧，NV12 改与 WIC 比 PSNR，不符与无法创建都记 `SKIP`。

### `-d3d11mfjpeg`（3 项）

观察组：系统组件用不用本驱动由系统决定，"不用"不判失败；只在系统组件经本驱动提交的 rkjpegd 作业出错、或用了 rkjpegd 而输出不对时判 `FAIL`。前提与 `-d3d11mf` 相同（`adapter`、`caps_device`，设备交进管理器之前打开多线程保护）。

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `mf_mjpeg_enum` | `MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL)` 按输入 `MFVideoFormat_MJPG` 枚举成功 | 每个 MFT 一行 `INFO`：友好名、是否硬件 MFT（带 `MFT_ENUM_HARDWARE_URL_Attribute`）、`MF_TRANSFORM_FLAGS_Attribute` 与类号；`MFTEnumEx` 失败记 `SKIP` |
| `mf_mjpeg_d3d11` | 枚举里第一个同步 MFT 经本设备的 `IMFDXGIDeviceManager` 解内置 `Landscape_5.jpg`（200×300，4:2:0）一帧；前后各读一次 `0xE08` 的 rkjpegd 段。`JpgFail`、`JpgTimeout`、`JpgFault` 不变；`JpgDone` 增量为 0 时 PASS 并写 `system MJPEG decoder did not use rkjpegd`；大于 0 时输出与 WIC 的亮度、色度 PSNR 都不低于 40 dB | 输出取 MFT 给的 NV12，没有时取 YUY2（YUY2 的色度取相邻两行平均后比）；MFT 拒收设备管理器时写出 `hr`，不带管理器照样解完这一帧再判。系统一侧的失败（没有同步 MFT、激活失败、类型被拒、没有输出而计数没动）记 `SKIP` |
| `wic_jpeg` | `CLSID_WICJpegDecoder` 解 4096×4096 拼图（按帧的原生像素格式取整帧），前后各读一次 `0xE08`；错误计数不变即 PASS | `INFO` 写像素格式、`CopyPixels` 的毫秒数与计数；WIC 某一步失败记 `SKIP` |

组末一行汇总写选用的 MFT 友好名、是否硬件 MFT 与两项的 `JpgDone` 增量（行形见 [reference.md](reference.md) 第 25 节）。带 `-anyadapter` 时不读计数，`mf_mjpeg_d3d11` 的输出读得回就与 WIC 比 PSNR、不符记 `SKIP`，用于在电脑上核对探针本身的读回与比较。

### `-dump`（396 项）

每帧一行 `TEST dump-<段>-<帧>`。段与帧的计数见"电脑上的运行"（H.264 与 I_PCM 17 帧，VP9 三段 54 帧，HEVC 三段 22 帧，AV1 八段 36 个提交帧，MPEG-1/2 与 MPEG-4 九次运行 84 幅，VP8 十八段 172 帧，JPEG 十一张）。`DUMP` 行供人工对照寄存器库参考文档的寄存器与内存表（HEVC 的行形见 [reference.md](reference.md) 第 7 节，AV1 的见第 9 节）；`-c` 的 C 数组供寄存器库单测逐帧比对（AV1 的写进 `vcodec_av1_vectors_data.h`）。`-dump` 的 FAIL 只在库拒绝或布局不成立时出现，说明行写字段名与取值；AV1 的 `show_existing_frame` 帧不出写表，只写一行 `DUMP`。

### `-d3d11caps`（17 项）

经 D3D11 运行时向设备查询能力，只显式给出 `-d3d11caps` 时运行，不进缺省组，不开窗口、不绘制。`adapter` 是这一组的前提：不带 `-anyadapter` 时只认本驱动的适配器，没有就 `adapter` 判 FAIL 并写枚举到的适配器数，随后的十六项都没有可判的东西、逐条打 `SKIP`；带 `-anyadapter` 时用系统缺省的硬件适配器（另给 `-Luid` 时用这个 LUID 的适配器）核对探针本身。建设备取到视频接口之后 `caps_device` 判，随后逐项如下（判据对齐 [解码能力参考](../../d3d11-video/caps/reference.md)）：

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `adapter` | 不带 `-anyadapter` 时按公共选法选出本驱动适配器；带时能用系统缺省硬件适配器，或 `-Luid` 给的适配器 | 选不到时 `INFO` 枚举出各适配器的说明、厂商号与 LUID |
| `caps_device` | 带 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 建设备，取到 `ID3D11VideoDevice` 与 `ID3D11VideoContext` | `INFO` 写取到的特征等级 |
| `caps_profiles` | `-expect-h264 on` 时表里有 H.264 profile，`off` 时没有；`-expect-hevc on`（缺省）时 HEVC Main 与 Main10 都在，`off` 时都不在；不带 `-anyadapter` 时还要求报出 VP9 profile 0 与 profile 2、除 AV1 Main 外没有其它 profile；`-expect-video off` 时只要求一个 profile 都不报 | 每个 profile 一行 `INFO` 写 GUID 与类别（H.264、VP9 profile 0、VP9 profile 2、HEVC Main、HEVC Main10、other）；HEVC 不符时另一行写两个 profile 各自报没报 |
| `caps_format` | 对 H.264 profile `CheckVideoDecoderFormat`。`-expect-h264 on`：三次都回 `S_OK`，NV12 真，P010、YUY2 假。`-expect-h264 off`：NV12、P010、YUY2 三次都返回失败的 `hr`（运行时对驱动没有报的 profile 直接回 `E_INVALIDARG`，开发板实测 `0x80070057`）；有一次回 `S_OK` 判 FAIL | `INFO` 写每项的 `hr` 与 `supported`；调用失败时 `supported` 记 `-1`，`off` 时行尾写 `want a failure hr` |
| `caps_format_hevc` | `-expect-hevc on`：HEVC Main 只对 NV12 为真，Main10 只对 P010 为真（NV12、P010、YUY2 各查一次，六次都回 `S_OK`）。`off`：六次都返回失败的 `hr`，有一次返回 `S_OK` 判 FAIL | `INFO` 写每次的 `hr` 与 `supported` |
| `caps_format_vp9p2` | VP9 profile 2 只对 P010 为真；`-expect-video off` 时三次查询都应返回失败的 `hr`（一个解码 profile 都不报，运行时对没报的 profile 不调驱动，开发板实测三次都是 `0x80070057`），有一次回 `S_OK` 判 FAIL；`-anyadapter` 下显卡没有报 profile 2 时 `SKIP` | 同上；`-expect-video off` 时行尾写 `want a failure hr: -expect-video off` |
| `caps_config` | H.264 的每个解码配置 `ConfigBitstreamRaw` = 2；无 profile 可用时（`-expect-h264 off`）`SKIP` | `INFO` 写每项的 `ConfigBitstreamRaw` |
| `caps_config_vp9` | VP9 profile 0 的配置里有一项 `ConfigBitstreamRaw` = 1；没有报 VP9 profile 0 时 `SKIP` | 不解码：`INFO` 写每项配置的 `ConfigBitstreamRaw`；取不到配置或没有值为 1 的配置时按 VpUnbuilt 的界线判（对本驱动 FAIL，`-anyadapter` 下 SKIP） |
| `caps_config_hevc` | 1920×1080 的 HEVC Main/NV12 与 Main10/P010 各至少一项配置，且每一项 `ConfigBitstreamRaw` = 1、三个加密 GUID 为 `DXVA_NoEncrypt`；`-expect-hevc off` 时 `SKIP` | `INFO` 写配置数与每项的 `ConfigBitstreamRaw`、三个加密 GUID 是否都为 `DXVA_NoEncrypt` |
| `caps_av1` | `-expect-av1 off`：AV1 Main 不报。`on` 或不给：报出时一项 `ConfigBitstreamRaw` = 1、`CheckVideoDecoderFormat` NV12 与 P010 都为真、64×64 与 4096×2304 能建解码器而 4097×2304 不能；没报时 `on` 判 `FAIL`、不给时 `SKIP`。不给 `-expect-av1` 且不带 `-anyadapter` 时，探针先按节点元数据推出 `on`（有名为 `VDPU981` 的视频解码节点）或 `off`，只有元数据查不到时才按"不给"判；AV1 关、编码开时不必再显式给 `-expect-av1 off` | `INFO` 写有无、每项配置的 `ConfigBitstreamRaw`、两种格式的答复与三个尺寸能否建；`-anyadapter` 下格式与尺寸只记 `INFO` |
| `caps_jpeg` | 节点元数据里有 `RKJPEGD` 节点（或 `-expect-video jpeg-only`）时 MJPEG_VLD_420、_422、_444、JPEG_VLD_420、_422、_444 六个都报、排在表尾、次序同此；每个有 `ConfigBitstreamRaw` = 1 的配置；`CheckVideoDecoderFormat` 收 NV12，YUY2 只有两个 4:2:2 收；16×16 与 4096×4096 能建解码器，14×16 与 4098×16 不能建。没有该节点时六个都不报 | 按设备的 LUID 开一次 KMT 设备读节点元数据（读完即关）；每个 profile 一行 `INFO` 写序号、配置、两种格式的回答与四个尺寸；`-anyadapter` 下读不到元数据，一个都没报出时记 `SKIP`，报出时照判、不符记 `SKIP` |
| `caps_limits` | 64×64 与 4096×2304 能建解码器，62×64 与 16386×64 不能；`off` 时 `SKIP` | `INFO` 写四个尺寸的能否建与 `hr` |
| `caps_decoder_caps` | 1080p30 回答 0：等价读数是 1920×1080 能建解码器；`off` 时 `SKIP` | 运行时没有公开的按帧率能力查询，取此等价（[design.md](design.md)） |
| `caps_vp` | 视频处理器枚举器建得成；逐格式 `CheckVideoProcessorFormat` 与 `GetVideoProcessorCaps` 逐项 `INFO` | `INFO` 写各格式的位与能力结构七个字段 |
| `caps_crypto` | `GetContentProtectionCaps` 报零能力（`Caps`、`KeyExchangeTypeCount`、`ProtectedMemorySize` 全 0），`CreateCryptoSession` 失败 | `INFO` 写三项读数与建会话的 `hr` |
| `caps_protect` | 内容保护的五个入口：`CheckCryptoKeyExchange` 对 `AES128_CTR`/H.264 的下标 0 失败；`CreateAuthenticatedChannel` 的 `DRIVER_SOFTWARE` 与 `DRIVER_HARDWARE` 失败且接口指针为空；`ID3D11VideoDevice1::GetVideoDecoderCaps` 对 H.264/1080p30 带 `AES128_CTR` 回答 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED`、`pCryptoType` 为空时不回答这一位；带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 的 64×64 BGRA 纹理无法创建、不带时建得成。五步全符合判 PASS | 每步一行 `INFO` 写 `hr` 与读数；`D3D11_AUTHENTICATED_CHANNEL_D3D11` 型通道由运行时自己实现，只记录不判；没有 H.264 profile 或取不到 `ID3D11VideoDevice1` 时解码能力这一步记一行 `INFO` 并跳过。不符时说明写第一个不符的步骤；`-anyadapter` 下记 `SKIP` 并写 `this expectation holds for this driver only` |
| `caps_formats` | NV12、P010、YUY2、AYUV 的 `CheckFormatSupport`（期望报 MJPEG/JPEG 时 YUY2 应有 `DECODER_OUTPUT`，其余照下）：`DECODER_OUTPUT` 只 NV12 与 P010 有（P010 是 HEVC Main10 与 VP9 profile 2 的解码输出）；`-expect-video off` 时 P010、YUY2、AYUV 都没有，NV12 不判：D3D11 运行时在功能等级 10_0 及以上把 NV12 的 `DECODER_OUTPUT` 当必需位直接置上、不看驱动的回答（开发板实测驱动返回 `0xC0`，应用读到 `0x3a82c320`），驱动的回答见用户态驱动日志的 `CheckFormatSupport: fmt=103 DECODER_OUTPUT not reported` 一行 | `INFO` 写四种格式的 `support` 位与 `DECODER_OUTPUT`；不判的一格行尾写 `not judged: …` |

`-expect-h264 off` 时 `caps_config`、`caps_limits`、`caps_decoder_caps` 三项 `SKIP`（没有 H.264 profile 可用），`caps_format` 改判三次查询都失败；`-expect-hevc off` 时 `caps_config_hevc` `SKIP`，`caps_format_hevc` 改判六次查询都失败；`caps_config_vp9`、`caps_format_vp9p2` 与 VP9 的 profile 期望不依赖这两个开关，只随 `-expect-video off` 改判。只对本驱动成立的取值（`caps_config`、`caps_limits`、`caps_crypto`、`caps_protect`、`caps_formats`，以及 `caps_format_hevc`、`caps_format_vp9p2`、`caps_config_hevc` 的"只收""每一项"）在 `-anyadapter` 下不符时记 `SKIP`，说明行尾写 `this expectation holds for this driver only`，读数仍写在 `INFO` 里；`caps_profiles` 与 `caps_format` 在 `-anyadapter` 下仍按两个 `-expect-*` 开关照判。真正的判据在装有本驱动的板上不带 `-anyadapter` 核对。

### `-d3d11dec`（19 项）

经 D3D11 运行时向设备解 H.264、VP9 profile 0、HEVC（Main、Main10）与 AV1 Main，建 VP9 profile 2 的解码器，只显式给出 `-d3d11dec` 时运行，不进缺省组，不开窗口、不绘制。`adapter` 与 `caps_device` 同样是这一组的前提（复用带视频标志的建设备），选不到本驱动适配器时 `adapter` 判 FAIL、十九项逐条 `SKIP`。取到 `ID3D11VideoDevice` 后枚举 H.264 profile 建解码器，前七项如下（判据的道理见 [design.md](design.md) 的"`-d3d11dec`：经运行时解 H.264"）；其后 VP9 三项各自枚举 VP9 profile 0，HEVC 四项与 `dec_vp9p2_build` 各自枚举 HEVC 与 VP9 profile 2，见本节末（判据的道理见"`-d3d11dec` 的 VP9 三项"与"`-d3d11dec` 的 HEVC 四项与 `dec_vp9p2_build`"）：

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `dec_array-<段/尺寸>` | 一个 NV12 纹理数组（`D3D11_BIND_DECODER`，层数装得下每帧的表面号，不少于 `MaxNumRefFrames` + 1），每层一个输出视图；每帧解进与它的表面号相同的一层并读回这一层。两种 I_PCM 的输出与图样逐字节相同、各段 MF 向量逐帧 CRC32 与向量相同 | 六行：`dec_array-pcm-176x144`、`dec_array-pcm-1920x1080`、`dec_array-h264-baseline`、`-main`、`-high`、`-main-b`。`pcm-*` 是逐字节（期望 `VpPcmExpected`），`h264-*` 是逐帧 CRC32（期望 `VpVectorCrc`，算法同 `-h264`）；每帧一行 `INFO` 写帧号、层号、`crc` 与 `expected`，或不同的字节偏移 |
| `dec_array_last` | 1920×1080 的 I_PCM 关键帧解进 17 层数组的最后一层（第 16 层），与该帧图样逐字节相同 | 这一帧的表面号是 0、层号是 16；读回第 16 子资源 |
| `dec_separate` | 每帧一个单层 NV12 纹理（`ArraySize` = 1）与它自己的输出视图，逐帧 CRC32 与向量相同 | 视图的层号恒为 0，表面号各不相同 |
| `dec_shared_open` | 第一帧解进一块单层的 `D3D11_RESOURCE_MISC_SHARED` NV12，同一适配器上的第二个设备 `OpenSharedResource` 后拷到它的暂存映射，CRC32 与向量相同 | 用 `IDXGIResource::GetSharedHandle` 取句柄；`INFO` 写解码的设备与第二个设备各自读到的 CRC32。纹理、视图、句柄、第二个设备、打开，哪一步不成写哪一步的原因 |
| `dec_counters` | 解一段的全部帧，前后各经 Escape `0xE08` 读一次作业计数：`Done` 增加量 = 提交的帧数，`Fail`、`Timeout` 不变 | 计数经按所选适配器 LUID 打开的 KMT 设备读，`INFO` 写 LUID 与 `Done`、`Fail`、`Timeout`、`Submit` 的前后值与 `last`。无法读取时不带 `-anyadapter` 判 `FAIL` 写 NT 码与信封状态，带时 `SKIP` |
| `dec_reject` | 先建一套合法的 1920×1080 对象，再试三种应被拒的配置：`DXGI_FORMAT_P010` 输出、奇数高度（1920×1081）判解码器无法创建，`pContentKey` 非空判 `DecoderBeginFrame` 失败 | 三者都被拒时判 PASS；`INFO` 写每条的 `rejected=0/1`、被拒在哪一步与 `hr`。用户态驱动日志里随之有一行 `CreateVideoDecoder REJECT … value=1920x1081`，属预期 |
| `dec_loop` | 建一套、解一帧、拆掉，50 次；每轮打印纹理与视图的引用数、本进程的私有字节数与句柄数，末行写首尾读数的差 | 每轮都能够创建时只打印，没有 `TEST` 行，不进 `RESULT` 的计数；无法创建或这一帧无法交入时，不带 `-anyadapter` 判 `FAIL` 写 `hr`，带时 `SKIP` |
| `dec_vp9_array` | VP9 profile 0 的两段（`vp9-conf-lf-deltas` 32 帧、`vp9-conf-size-66x66` 11 帧）：一块 10 层 NV12 数组（层数 = 表面池上限），每层一个输出视图；每帧解进它的表面号那一层并读回，显示帧的 CRC32 与 `-vp9` 组同一份期望（`k_vdv_vp9_segments` 的 `Crc32`），隐藏帧只提交不比输出 | 一段一行 `INFO` 写显示帧数与比对结论；每个显示帧一行 `INFO` 写表面号、层号、两个 CRC。第三段是 profile 2，不解，写一行 `INFO` 说明 |
| `dec_vp9_separate` | 同上两段，每帧一块单层 NV12 纹理与它自己的输出视图，层号恒为 0、与表面号不同；显示帧 CRC32 与向量相同 | `show_existing_frame` 按参考槽的表面号找回那块纹理；`INFO` 同 `dec_vp9_array` |
| `dec_vp9_counters` | 解 `vp9-conf-lf-deltas` 的全部提交帧，前后各经 Escape `0xE08` 读一次作业计数：`Done` 增加量 = 提交的帧数，`Fail`、`Timeout` 不变 | 计数经按所选适配器 LUID 打开的 KMT 设备读；`-anyadapter` 下不开 KMT 设备、记 `SKIP` 并写原因 |
| `dec_hevc_array` | HEVC Main 的两段（`hevc-main-320x240` 8 帧、`hevc-main-1280x720` 8 帧，每帧 2 片）：解码器与纹理按编码尺寸建（320×256、1280×720），一块 17 层 NV12 数组（层数 = 表面池上限），每帧解进它的表面号那一层并读回，裁剪后的 CRC32 与 `-hevc` 组同一份期望（`k_vdvh_segments` 的 `Crc32`） | 每帧一行 `INFO` 写表面号、层号、POC、两个 CRC 与所用配置的 `ConfigBitstreamRaw`；一段一行写比对结论 |
| `dec_hevc_separate` | 同上两段，每帧一块单层 NV12 纹理与它自己的输出视图，层号恒为 0、与表面号不同 | `INFO` 同 `dec_hevc_array` |
| `dec_hevc_main10` | HEVC Main10 一段（`hevc-main10-320x240` 6 帧）：17 层 P010 数组，CRC32 按 P010 的 16 位小端字节算，与 `-hevc` 组同一份期望 | 本驱动的 P010 由解码之后的 GPU 转换写出，这一项核解码与转换两步 |
| `dec_hevc_counters` | 解 `hevc-main-320x240` 的 8 帧，前后各经 Escape `0xE08` 读一次作业计数：`Done` 增加量 = 提交的帧数，`Fail`、`Timeout` 不变 | 输出照样比对，不符只写 `INFO`；`-anyadapter` 下不开 KMT 设备、记 `SKIP` |
| `dec_vp9p2_build` | 1280×720、P010 输出的 VP9 profile 2 解码器（`ConfigBitstreamRaw` = 1）、10 层 P010 解码纹理与每层一个输出视图都建得成，随即拆毁；不提交帧 | `INFO` 写尺寸与所用配置的 `ConfigBitstreamRaw`；本驱动没有报 profile 2 时判 `FAIL` |
| `dec_av1_array` | AV1 Main 的六段 8 位向量（`-av1` 组的同一份，`k_vdva1_segments`）：按每段所有帧的最大宽高建解码器与一块 10 层 NV12 数组，每帧解进它的纹理号（`CurrPicTextureIndex`）那一层；显示帧的 MD5 与向量头相同，隐藏帧只提交，`show_existing_frame` 不提交、读所指纹理号的输出 | 每个显示帧一行 `INFO` 写纹理号与两个 MD5；一段一行段汇总；10 位两段各一行 `is not decoded here` |
| `dec_av1_10bit` | AV1 Main 的两段 10 位向量（`av1-1-b10-00-quantizer-40` 2 帧、`av1-1-b10-23-film_grain-50` 10 帧）：按每段所有帧的最大宽高建 P010 输出的解码器与一块 10 层 P010 数组；显示帧的 MD5 按 10 位样值算，与向量头相同 | 本驱动由后处理器直接写 P010 的两个平面，这一项核的是 10 位解码与 P010 输出；8 位六段各一行 `is not decoded here` |
| `dec_av1_separate` | 同上六段，每个纹理号一块单层 NV12 纹理与它自己的输出视图（层号恒为 0，与纹理号不同） | `INFO` 同 `dec_av1_array` |
| `dec_av1_counters` | 解第一段 8 位向量（`av1-1-b8-01-size-66x66`），前后各读一次 `0xE08`：`Av1Done` 增加量 = 提交的帧数，`Av1Fail`、`Av1Timeout` 不变，显示帧的 MD5 相同 | 计数的来源同 `dec_counters`；`INFO` 写 `Av1Done`、`Av1Fail`、`Av1Timeout` 的前后值与 `Av1Last` |

不带 `-anyadapter` 时十九项对本驱动判：解码器、纹理、视图、暂存无法创建，或某一步调用被拒、无法读回，判 `FAIL` 并写 `hr`；解出但比对不符判 `FAIL`；全部项通过时 `RESULT` 才是 `fail=0`。带 `-anyadapter` 时在电脑显卡上核对探针本身：显卡接受码流时照样解码并比对，相符判 PASS；无法创建、码流缓冲容纳不了整帧、解出但与向量不符，都记 `SKIP` 写原因。没有 H.264 profile 时，H.264 七项按 `-expect-h264` 判 `FAIL` 或 `SKIP`，VP9 三项仍然运行；没有 VP9 profile 0 时三项各记 `SKIP`；没有 HEVC profile 时，HEVC 项在 `-expect-hevc on`（缺省）且不带 `-anyadapter` 时判 `FAIL`，否则记 `SKIP`。界线的完整表见 [design.md](design.md) 的"SKIP 与 FAIL 的界线"。`-save <目录>` 对解出但比对失败的帧写 NV12，H.264 七项的文件名是 `TEST` 名加帧号，VP9 三项与 HEVC 各项是段名加帧号（HEVC 10 位写 `.p010`），只在不带 `-anyadapter` 时写。

### `-d3d11mf`（5 项）

用系统 Media Foundation 的 H.264 解码器（`CLSID_CMSH264DecoderMFT`）经 `IMFDXGIDeviceManager` 在同一个设备上解，只显式给出 `-d3d11mf` 时运行，不进缺省组，不开窗口、不绘制。`adapter` 与 `caps_device` 同样是这一组的前提（复用带视频标志的建设备），选不到本驱动适配器时 `adapter` 判 FAIL、其余各项逐条 `SKIP`。建好设备后先打开它的多线程保护（`ID3D10Multithread::SetMultithreadProtected`），再经 `MFCreateDXGIDeviceManager` 与 `ResetDevice` 把设备交进管理器、对解码器发 `MFT_MESSAGE_SET_D3D_MANAGER`，逐项如下（判据的道理见 [design.md](design.md) 的"`-d3d11mf`：经系统 MF 解码器用本设备解 H.264"）：

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `mf_build` | `MFCreateDXGIDeviceManager` + `ResetDevice(本设备)` 成功、`CoCreateInstance(CLSID_CMSH264DecoderMFT)` 成功、`MFT_MESSAGE_SET_D3D_MANAGER` 被接受 | 系统里没有这个解码器（`CoCreateInstance` 失败）时 `SKIP` 写 `hr`；其余三步不成时，不带 `-anyadapter` 且 `-expect-h264 on` 判 `FAIL` 写 `hr`，否则 `SKIP`。这一项不成时其余 H.264 三项随之 `SKIP`（`mf_mpeg2` 仍正常运行） |
| `mf_main` | 输入类型 H.264、输出类型 NV12 设成后，Main 段按每个图像一个访问单元切成起始码整帧样本传入；输出样本带 `IMFDXGIBuffer`、纹理 `GetDevice` 回来的设备指针与本设备同、逐帧 CRC32 与 `k_vdv_segments[1]` 的向量相同 | 输出按显示顺序到达（Main 无 B 帧，显示顺序即解码顺序）；`mf_build` 未成时 `SKIP` |
| `mf_high` | 同上，High 段（`k_vdv_segments[2]`，每帧四片，`first_mb_in_slice` 定界把四片归到一个 AU）逐帧 CRC32 与向量相同 | 与 `mf_main` 各起一个解码器实例，避免类型与缓冲状态串台 |
| `mf_counters` | 另建一个解码器实例把 Main 解一遍（只取读数，不另打 `mf_main` 一行），前后各经 Escape `0xE08` 读一次作业计数：`Done` 增加、`Fail`、`Timeout` 不变 | 计数的来源与无法读取时的判定同 `dec_counters`；`-expect-h264 off` 时直接 `SKIP`（没有硬件解码可数） |
| `mf_mpeg2` | 系统的 MPEG-2 解码器（`MFTEnumEx` 取 MPEG2→NV12 的第一个）经同一设备管理器在本设备上解内置的 MPEG-2 基本流（`vdecprobe_mpeg2es.h`，712×232、10 幅帧图，见下"MPEG-2 项"）；同一解码器另起一份软件实例（`CODECAPI_AVDecVideoAcceleration_MPEG2` = 0）解同一段作参照；两路输出逐帧比 PSNR（亮度、色度分算，不低于 40 dB）；前后各读一次 `0xE08`：`LegDone` 增加不少于 10、`LegFail` 不变。判定行还写枚举出的 MFT 友好名、`MF_SA_D3D11_AWARE` 与硬件输出样本带的接口 | 与 `-expect-h264` 无关，开关关着时仍正常运行；系统一侧的失败（枚举不到、激活失败、解码器拒设备管理器、软件参照建不成）记 `SKIP`，之后的失败与本组 H.264 各项同口径判 `FAIL`。判据与输出行详见下"MPEG-2 项（`mf_mpeg2` 与 `d9_mf_mpeg2`）" |

不带 `-anyadapter` 且 `-expect-h264 on`（缺省）时 H.264 四项对本驱动判：类型无法设置、样本无法交入、输出样本不带 `IMFDXGIBuffer`、输出帧数少于向量的帧数，判 `FAIL` 并写 `hr` 或读数；纹理不属本设备、CRC32 不符判 `FAIL`。带 `-anyadapter` 时是把向量交给电脑显卡上的系统 MF 解码器：上述各种记 `SKIP`，`mf_counters` 因不开 KMT 设备记 `SKIP`。`-expect-h264 off` 时无法创建的各种同样记 `SKIP`，`mf_mpeg2` 仍正常运行。每帧一行 `INFO` 写计算值与期望的 CRC32、样本是否带 `IMFDXGIBuffer`、纹理是否属本设备。对本驱动的判据要在装有本驱动的板上不带 `-anyadapter` 核对。MF 的启停与 COM 初始化照 `vdecvecgen.c`，退出前按建立的次序 `MFShutdown`/`CoUninitialize`。

### `-d3d11vp`（20 项）

经 D3D11 视频处理器做色彩转换、缩放、旋转、镜像与多格式输入输出，只显式给出 `-d3d11vp` 时运行，不进缺省组，不开窗口、不绘制。`adapter` 与 `caps_device` 是这一组的前提，选不到本驱动适配器或无法创建设备时那一项判 FAIL、二十项逐条 `SKIP`。每项的输入是 8×8 平坦块图样（除下表注明 Map 写入的三项外，经初始数据给出）（块色覆盖黑、白、灰与六种饱和色），输出拷回内存后只比每个块在输出里的中心像素，与 CPU 按同一颜色矩阵计算的参照逐通道比，误差超过 2 判 FAIL。每次 `VideoProcessorBlt` 之前每一路都显式设目标矩形。判据的道理见 [design.md](design.md) 的"`-d3d11vp`：经运行时用视频处理器转换"。

| `TEST` 名 | 输入与输出 | 判据 |
|---|---|---|
| `vp_nv12_bgra_601` | NV12→BGRA，BT.601 有限范围 | 块中心逐通道误差 ≤2 |
| `vp_nv12_bgra_709` | NV12→BGRA，BT.709 有限范围 | 同上 |
| `vp_full_range` | NV12→BGRA，输入标称范围 0～255，矩阵 BT.709 | 同上 |
| `vp_scale_down` | NV12 64×64→BGRA 32×32 | 块在输出里长 4 像素，比每块的第 2 个像素 |
| `vp_scale_up` | NV12 64×64→BGRA 128×128 | 块在输出里长 16 像素，比每块的第 8 个像素 |
| `vp_rotate` | NV12→BGRA，旋转 90、180、270 度（三个配置合成一项） | 坐标逆变换后比块中心；有一个超差判 FAIL |
| `vp_mirror` | NV12→BGRA，水平与垂直镜像（`ID3D11VideoContext1::VideoProcessorSetStreamMirror`，两个配置合成一项） | 同上；取不到 `ID3D11VideoContext1` 按"无法创建"判 |
| `vp_src_dst_rect` | 源矩形 (0,0)-(32,32)→目标矩形 (16,16)-(48,48)，平移不缩放 | 目标矩形之内比块中心；之外没有设背景色，不判 |
| `vp_background` | 目标矩形 (16,16)-(48,48)（整帧缩到 1/2），背景色 (128,0,128) 按 RGBA 形式设 | 矩形之内比块中心，矩形之外每 8 像素取一点比背景色 |
| `vp_p010_in` | P010→BGRA | 10 位参照往返后比块中心 |
| `vp_yuy2_in` | YUY2→BGRA | 比块中心 |
| `vp_ayuv_in` | AYUV→BGRA（内存里的字节顺序是 V、U、Y、A） | 比块中心 |
| `vp_rgb_in` | BGRA→BGRA | 比块中心 |
| `vp_rgb10_out` | NV12→R10G10B10A2 | 10 位通道线性换回 8 位后比块中心 |
| `vp_fp16_out` | NV12→R16G16B16A16_FLOAT，2.0 版颜色空间：输入 `YCBCR_STUDIO_G22_LEFT_P601`，输出 `RGB_FULL_G22_NONE_P709` | 半浮点换回 8 位（0～1 对应 0～255）后比块中心，参照不线性化；本驱动的绘制行写 `shader=frame` |
| `vp_fp16_out_g10` | 同上，输出 `RGB_FULL_G10_NONE_P709` | 参照在颜色矩阵之后按 2.2 次幂线性化（`VprGamma22ToLinear8`）再比；本驱动的绘制行写 `shader=frame-tone` |
| `vp_nv12_h720` | NV12 1280×720→BGRA 1280×720，`DEFAULT` 用法，初始数据给图样 | 比块中心 |
| `vp_nv12_map_dec_h720` | NV12 1280×720→BGRA 1280×720；输入是 `DYNAMIC`、`CPU_ACCESS_WRITE`、`BIND_DECODER` 的纹理，`Map(WRITE_DISCARD)` 后亮度写在 `pData`、色度写在 `pData + RowPitch × 720`（浏览器把软件解码的帧交给视频处理器的做法） | 比块中心；驱动若把这种纹理的色度放在 `行距 × align(720, 64)`，底部 48 行的块中心读到色度 0，呈绿色 |
| `vp_nv12_map_dec_h360` | 同上，640×360 | 同上（底部 24 行） |
| `vp_nv12_map_copy_dec_h720` | 同 `vp_nv12_map_dec_h720` 写入后，`CopySubresourceRegion` 整幅复制进 `DEFAULT`、`BIND_DECODER` 的 NV12，用后者作输入 | 比块中心 |

后四项不缩放：缩放器的取样核会把 8 像素块的边缘混进块中心。宽 1280 与 640 时每行的块数是 10 的倍数，图样上下相邻的块同色，色度整体错开本身看不出，这几项查的是错开后底部色度读到 0 的那一段。电脑的 NVIDIA GeForce RTX 4070 SUPER 带 `-anyadapter` 时四项都判 `PASS`，Map 回 `RowPitch=1280 DepthPitch=1382400`（1280 × 720 × 1.5，即色度在 `RowPitch × Height`）。

`INFO` 行写每个配置的 `CheckVideoProcessorFormat` 输入位、输出位与 `hr`；三项 Map 写入的另写一行 `input <宽>x<高> NV12 dynamic BIND_DECODER: Map RowPitch=<n> DepthPitch=<n>`；超差时写前 5 处 `px x,y want R,G,B got R,G,B (diff …)` 与"超差的块中心数 / 比对的块中心数"；几个配置合成一项时每个配置另有一行 `<项>: <配置> -> matches|differs|not drawn`。

不带 `-anyadapter` 时二十项对本驱动判：枚举器、处理器、纹理、视图、暂存无法创建，所需的格式位没有报，`VideoProcessorBlt` 返回失败或输出无法读回，判 `FAIL`，说明写对象、尺寸、格式与 `hr`；画出来但块中心超差判 `FAIL`。带 `-anyadapter` 时前一类记 `SKIP` 写同样的说明，超差照实判 `FAIL`。取不到 `ID3D11VideoContext1` 时半浮点输出两项在两种情况下都记 `SKIP  reason=no_video_context1`。界线的完整表见 [design.md](design.md) 的同一节。

### `-d3d11e2e`（7 项）

解码端到端与其余视频处理项，只显式给出 `-d3d11e2e` 时运行，不进缺省组，不开窗口、不绘制。`adapter` 与 `caps_device` 是这一组的前提，同上一组。判据与 `-d3d11vp` 相同：参照在 CPU 上算、逐通道误差不超过 2、只比块中心；每次 `VideoProcessorBlt` 之前每一路都显式设目标矩形。判据的道理见 [design.md](design.md) 的"`-d3d11e2e`：解码端到端与其余视频处理项"。

| `TEST` 名 | 做法 | 判据 |
|---|---|---|
| `e2e_h264_bgra` | 一段 MF 向量的前几帧经 D3D11 解码器解进 NV12 纹理数组（每帧解进它的表面号那一层），逐帧用视频处理器把这一层转 BGRA | 每 8 像素取一点，与同一份读回的 NV12 按 BT.601 有限范围计算的 RGB 比 ≤2。`INFO` 写帧数与"超差点数 / 比对点数"，超差时写帧号、层号、坐标、NV12 的三个分量、期望与读数 |
| `vp_nv12_out` | BGRA→NV12 | 与按 BT.601 有限范围算的 Y、Cb、Cr 比块中心 ≤2（`INFO` 的读数行以 `yuv` 开头） |
| `vp_alpha` | 平面 alpha 0.5 一次，alpha 填充 `OPAQUE`、`BACKGROUND`、`DESTINATION`、`SOURCE_STREAM` 各一次，B8G8R8A8 输入、每个像素 alpha 128 的三次（平面 alpha 1.0、平面 alpha 0.5、不启用流 alpha）（八个配置合成一项） | 平面 alpha 那次 R、G、B 是源色的一半；四种填充 R、G、B 不变，`OPAQUE` 另判输出的 A 为 255；像素 alpha 的三次依次是源色的一半、四分之一、不变 |
| `vp_multi_stream` | 两路输入：第 0 路铺满整幅，第 1 路（块色错一位）只把右半幅画到输出的右半幅 | 左半幅比第 0 路的块色，右半幅比第 1 路的块色 |
| `vp_deint_bob` | 顶场优先的隔行帧，8 行一条带，带内顶场的行与底场的行各一种颜色；`OutputIndex` 0、1 各画一次 | `OutputIndex` 0 的 64 个带中心都是顶场的颜色，1 的都是底场的颜色。`INFO` 写速率转换能力的 `ProcessorCaps`，以及每次的相符点数与 (4,4) 的读数 |
| `vp_procamp` | 亮度 `Level` 32 一次，对比度 `Level` 160 一次（两个配置合成一项） | 期望值按本驱动的滤镜定义算：滤镜作用在 RGB 上，实际系数是 `Level × Multiplier`。`INFO` 写运行时报的范围、乘数与实际系数 |
| `vp_loop` | 建一套处理器对象、画一帧、释放，50 次 | 每轮都画得成时只打印，没有 `TEST` 行，不进 `RESULT` 的计数：每轮一行引用数、私有字节数与句柄数，末行写首尾读数的差。无法创建或画不成时，不带 `-anyadapter` 判 `FAIL` 写 `hr`，带时 `SKIP` |

不带 `-anyadapter` 时七项对本驱动判，界线同 `-d3d11vp`。`e2e_h264_bgra` 另有两条：没有 H.264 profile 时，`-expect-h264 on`（缺省）判 `FAIL`，`off` 记 `SKIP`；解码对象无法创建或某一帧没有交进去，判 `FAIL` 并写哪一步与 `hr`。带 `-anyadapter` 时这些情况记 `SKIP`。

### `-d3d9caps`（6 项）

经 D3D9 运行时向 `IDirectXVideoDecoderService` 查询 DXVA2 的解码能力，只显式给出 `-d3d9caps` 时运行，不进缺省组，不开窗口、不绘制。`d9_adapter` 与 `d9_device` 是这一组的前提：不给 `-adapter` 时只认公共选法（`adpick_select`，与 D3D11 各组相同）选出的本驱动适配器，没有就 `d9_adapter` 判 FAIL 并写枚举到的适配器；给出 `-adapter <序号>` 时用枚举里的第 `<序号>` 个，序号在枚举之外也判 FAIL。判据的道理见 [design.md](design.md) 的"`-d3d9caps` 与 `-d3d9dec`"。

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `d9_adapter` | 按 `-adapter` 或公共选法选出 D3D9 适配器 | `INFO` 枚举每个适配器的序号、说明、厂商号、设备号、LUID、类型位与选法的理由，再写用的那个；LUID 与选法选中的适配器不同时行尾写明不符与无法创建的对象记 `SKIP` |
| `d9_device` | `Direct3DCreate9Ex` 之后 `CreateDeviceEx`（HAL、窗口化、后备缓冲 1×1、窗口不显示）建成，`DXVA2CreateVideoService` 取到 `IDirectXVideoDecoderService` | 失败时 `INFO` 写 `hr` |
| `d9_caps_guids` | 枚举到的解码 GUID 与按 `VIDEO_STATE` 的节点状态与三个 `-expect-*` 开关推出的期望表相符：该报的都在、不该报的都不在（`-expect-av1` 未给时按节点名推出 AV1 期望，节点元数据查不到时 AV1 记"允许"）。预期一个 profile 都不报时，`GetDecoderDeviceGuids` 失败或回 0 个都判通过。MJPEG/JPEG 的六个 GUID 一个都不应出现（DXVA2 没有霍夫曼表缓冲类型，本驱动只经 D3D11 报） | `INFO` 写 `VIDEO_STATE` 的五个字段、推出的期望位图与每个 GUID 的类别；不符时逐条写哪个 profile 多报或少报；预期全不报时写 `GetDecoderDeviceGuids` 的 `hr` 与个数 |
| `d9_caps_formats` | 每个 profile 的解码目标格式：8 位的只 NV12、10 位的只 P010、AV1 两种都收 | `INFO` 写每个 GUID 的格式表；不符时写该 profile 的 NV12、P010 读数与期望 |
| `d9_caps_config` | 每个 profile 有一项 `ConfigBitstreamRaw` 为 2（H.264）或 1（HEVC、VP9、AV1）且三个加密 GUID 为 `DXVA_NoEncrypt` 的配置 | `INFO` 写每个 profile 的每项配置的 `ConfigBitstreamRaw`、三个加密 GUID 是否都是 `DXVA_NoEncrypt` 与 `MinRenderTargetBuffCount` |
| `d9_caps_protect` | 从设备取到 `IDirect3DDevice9Video` 后四步：`GetContentProtectionCaps` 对 `D3DCRYPTOTYPE_AES128_CTR`/`DXVA2_ModeH264_E` 回 `S_OK` 且 `Caps`、`BufferAlignmentStart`、`BlockAlignmentSize`、`ProtectedMemorySize` 全 0、`KeyExchangeType` 为 `GUID_NULL`；`CreateAuthenticatedChannel` 的 `DRIVER_SOFTWARE` 与 `DRIVER_HARDWARE` 失败且接口指针为空；`CreateCryptoSession` 失败且接口指针为空。四步全符合判 PASS | 每步一行 `INFO` 写 `hr` 与读数；`D3DAUTHENTICATEDCHANNEL_D3D9` 型通道由运行时自己实现，只记录不判；取不到 `IDirect3DDevice9Video` 时判 `FAIL` 并写 `hr`。不符时说明写第一个不符的步骤；`-adapter` 选到别家显卡时记 `SKIP` 并写 `this expectation holds for this driver only` |

`VIDEO_STATE` 读不到时，本驱动的适配器上 `d9_caps_guids` 判 `FAIL` 并写 NT 码与信封状态，别家显卡上记 `SKIP` 写"没有为这块适配器开 KMT 设备"。`d9_caps_formats` 与 `d9_caps_config` 不依赖 `VIDEO_STATE`，仍然运行；不符时本驱动判 `FAIL`、别家显卡记 `SKIP`。`d9_caps_protect` 也不依赖 `VIDEO_STATE`，不符时本驱动判 `FAIL`、`-adapter` 选到别家显卡记 `SKIP`。

视频关闭（`VideoEnable` = 0）时用 `-d3d9caps -expect-video off`：D3D9 运行时在驱动报 0 个解码 GUID 时自己返回 `E_FAIL`（开发板实测 `0x80004005`），`d9_caps_guids` 判通过，`d9_caps_formats` 与 `d9_caps_config` 记 `SKIP` 并写 `no decoder GUID is reported` 与 `hr`；`d9_caps_protect` 与视频状态无关，仍然运行照判。预期有 profile 报出时 `GetDecoderDeviceGuids` 失败仍判 `FAIL`。

### `-d3d9dec`（17 项）

经 D3D9 运行时交 DXVA2 解码，只显式给出 `-d3d9dec` 时运行，不进缺省组，不开窗口、不绘制。`d9_adapter` 与 `d9_device` 同样是前提，取不到时十七项逐条 `SKIP`。每项是一个向量段，解进与表面号相同的表面，只读 Lock 解码目标读回、逐帧比 CRC32（AV1 比 MD5）：

| `TEST` 名 | 向量 | 判据 |
|---|---|---|
| `d9_dec_h264-baseline`、`-main`、`-high`、`-main-b` | `-h264` 组的四段 MF 向量 | 每帧的 CRC32 与向量头相同；`-expect-h264 off` 时 `SKIP` |
| `d9_dec_hevc-hevc-main-320x240`、`-hevc-main-1280x720`、`-hevc-main10-320x240` | `-hevc` 组的三段（前两段 Main/NV12，第三段 Main10/P010） | 每帧的 CRC32 与向量头相同，10 位按 P010 的 16 位小端字节算；隐藏帧提交但不比输出；`-expect-hevc off` 时 `SKIP` |
| `d9_dec_vp9-vp9-conf-lf-deltas`、`-vp9-conf-size-66x66` | `-vp9` 组 profile 0 的两段 | 每个显示帧的 CRC32 与向量头相同；隐藏帧不比输出，`show_existing_frame` 的帧不提交、按所指表面判；profile 2 的一段不在这里解，写一行 `INFO`；profile 0 没有报出时，读到的 `VIDEO_STATE` 报节点 1 可用即判 `FAIL`，读不到状态时 `SKIP` |
| `d9_dec_av1-<段名>`（八段） | `-av1` 组的八段 libaom 向量 | 每个显示帧的 MD5（Y、U、V 三个平面的可见区）与向量头相同；隐藏帧提交但不比输出，`show_existing_frame` 的帧不提交、按所指表面判；`-expect-av1 off`（给出，或按节点名推出）时 `SKIP` |

对象无法创建或某一步被拒时，本驱动的适配器上判 `FAIL` 并写对象与 `hr`，别家显卡上记 `SKIP`；解出但与向量不符时本驱动判 `FAIL`、别家显卡记 `SKIP`。`decode: GetBuffer(<类型>) …` 一行写某一类缓冲取不到或装不下时的读数，读回在本驱动上只直接 Lock，Lock 失败即该项 `FAIL`（说明写 `LockRect(D3DLOCK_READONLY) on the decode target …` 与 `hr`）；别家显卡上 Lock 失败时写一行 `d9_readback: LockRect on the decode target hr=… on a foreign GPU; reading it through GetRenderTargetData`，改经 `GetRenderTargetData` 读回。

### `-d3d9mf`（5 项）

用系统 Media Foundation 的 H.264 解码器（`CLSID_CMSH264DecoderMFT`）经 D3D9 的设备管理器（`IDirect3DDeviceManager9`）在本设备上解，只显式给出 `-d3d9mf` 时运行，不进缺省组，不开窗口、不绘制。`d9_adapter` 与 `d9_device` 同样是这一组的前提（与 `-d3d9caps` 同一套），选不到本驱动适配器时 `d9_adapter` 判 FAIL、其余各项逐条 `SKIP`。建好设备后经 `DXVA2CreateDirect3DDeviceManager9` 与 `ResetDevice` 把设备交进管理器、对解码器发 `MFT_MESSAGE_SET_D3D_MANAGER`，逐项如下（判据的道理见 [design.md](design.md) 的"`-d3d9mf`：经系统 MF 解码器用 D3D9 设备解 H.264"）：

| `TEST` 名 | 判据 | 说明 |
|---|---|---|
| `d9_mf_build` | `DXVA2CreateDirect3DDeviceManager9` + `ResetDevice(本设备)` 成功、`CoCreateInstance(CLSID_CMSH264DecoderMFT)` 成功、`MFT_MESSAGE_SET_D3D_MANAGER` 被接受 | 系统里没有这个解码器（`CoCreateInstance` 失败）时 `SKIP` 写 `hr`；其余三步不成时，本驱动的适配器上判 `FAIL` 写 `hr`，别家显卡上记 `SKIP`。这一项不成时其余 H.264 三项随之 `SKIP`（`d9_mf_mpeg2` 仍正常运行） |
| `d9_mf_main` | 输入类型 H.264、输出类型 NV12 设成后，Main 段按每个图像一个访问单元切成起始码整帧样本传入；输出样本的缓冲带 `IDirect3DSurface9`、表面的 `GetDevice` 就是交进管理器的本设备、只读 Lock 后逐帧 CRC32 与 `k_vdv_segments[1]` 的向量相同 | 输出按显示顺序到达（Main 无 B 帧，显示顺序即解码顺序）；`d9_mf_build` 未成时 `SKIP` |
| `d9_mf_high` | 同上，High 段（`k_vdv_segments[2]`，每帧四片，`first_mb_in_slice` 定界把四片归到一个 AU）逐帧 CRC32 与向量相同 | 与 `d9_mf_main` 各起一个解码器实例（各带自己的设备管理器），避免类型与缓冲状态串台 |
| `d9_mf_counters` | 另建一个解码器实例把 Main 解一遍（只取读数，不另打 `d9_mf_main` 一行），前后各经 Escape `0xE08` 读一次作业计数：`Done` 增加、`Fail`、`Timeout` 不变 | 计数按所选适配器的 LUID 另开 KMT 适配器与设备读；`-expect-h264 off` 时直接 `SKIP`，别家显卡上因没有 KMT 设备记 `SKIP` |
| `d9_mf_mpeg2` | 系统的 MPEG-2 解码器经 `IDirect3DDeviceManager9` 在本设备上解内置的 MPEG-2 基本流，软件实例作参照，判据同 `mf_mpeg2`：逐帧 PSNR（亮度、色度分算）不低于 40 dB、输出样本带 `IDirect3DSurface9` 且属于本设备、`LegDone` 增加不少于 10、`LegFail` 不变 | 与 `-expect-h264` 无关：H.264 四项因开关关着记 `SKIP` 时这一项仍正常运行（设备与 KMT 设备照建） |

`-expect-h264 off` 时 H.264 四项各记 `SKIP` 并写原因（驱动不报 H.264，系统解码器不在本设备上解），`d9_mf_mpeg2` 仍正常运行。本驱动的适配器上，类型无法设置、样本无法交入、输出样本不带 `IDirect3DSurface9`、输出帧数少于向量的帧数、表面的设备不是本设备、CRC32 不符，都判 `FAIL` 并写 `hr` 或读数；别家显卡上这些情况记 `SKIP`。每帧一行 `INFO` 写计算值与期望的 CRC32、输出表面的描述宽高与色度起始行、样本是否带 `IDirect3DSurface9`、表面是否属本设备。对本驱动的判据要在装有本驱动的板上不带 `-adapter` 核对。MF 的启停与 COM 初始化同 `-d3d11mf`，退出前按建立的次序 `MFShutdown`/`CoUninitialize`。

#### MPEG-2 项（`mf_mpeg2` 与 `d9_mf_mpeg2`）

两组各加一项，做同一件事，只差设备一侧：D3D11 的 `mf_mpeg2` 经 `IMFDXGIDeviceManager`、输出样本带 `IMFDXGIBuffer`；D3D9 的 `d9_mf_mpeg2` 经 `IDirect3DDeviceManager9`、输出样本带 `IDirect3DSurface9`。流程：

1. `MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_SORTANDFILTER, MPEG2 → NV12)` 取第一个：SDK 没有 MF 的 MPEG-2 解码器类号（`wmcodecdsp.h` 只有 DirectShow 的 `CLSID_CMPEG2VidDecoderDS`），只能枚举。取不到写 `SKIP`，说明写 `no MPEG-2 decoder MFT: MFTEnumEx hr=… count=…`。
2. 枚举出的激活对象读两个属性写进判定行：`MFT_FRIENDLY_NAME_Attribute`（MFT 友好名）与 `MF_SA_D3D11_AWARE`（取不到写 `-1`）。UMD 日志里 `CreateVideoDecoder` 用的是哪个 GUID（`MPEG2_VLD` 还是 `MPEG2and1_VLD`）由开发板日志核对，探针不做日志解析。
3. 硬件实例：激活（`ActivateObject`）、建设备管理器、`MFT_MESSAGE_SET_D3D_MANAGER`。激活失败与被拒是系统或 MFT 一侧，记 `SKIP` 写 `hr`（一台没有装 MPEG-2 解码许可的 Windows 上，`ActivateObject` 实测报 `0xc004f011`）；设备管理器建不起来是本驱动一侧，按本组的"无法创建"判。
4. 解内置的 MPEG-2 基本流（`vdecprobe_mpeg2es.h`：自制基本流，自序列头起正好到第 10 幅图的最后一片末尾，712×232、10 幅全是帧图（I、P、B，第一个 GOP 封闭），每个样本一幅图，第 0 个样本带序列头），按解码器输出类型的当前宽高抽每帧的 NV12 两个平面（D3D11 经暂存纹理、色度从对齐高度行起；D3D9 只读 Lock、色度从表面描述高度行起）。
5. 同一激活对象另建一份软件实例：不交设备管理器，`ICodecAPI` 把 `CODECAPI_AVDecVideoAcceleration_MPEG2` 设为 0（关硬件加速），解同一段，输出经 `IMFMediaBuffer::Lock` 的压平视图读（行距按输出类型的 `MF_MT_DEFAULT_STRIDE`）。参照一侧建不成或解不出 10 帧，记 `SKIP`。
6. 判定：硬件输出样本每帧都带本设备一侧的对象且属于交进管理器的设备，10 帧都读得回来；两路逐帧比 PSNR（亮度、色度分算，`Mpeg2Psnr`，不低于 40 dB——MPEG-2 的反变换不是逐位规定的，硬件与软件只在个别像素的最低位差开）；前后各读一次 `0xE08`：`LegDone` 增加不少于 10（一帧一个作业，VDPU121 的计数，vdec0 的 `Done` 不动）、`LegFail` 不变。任何一项不满足判 `FAIL` 写第一个不符的帧、平面与读数；别家显卡上（`-anyadapter`）的失败与计数读不到都记 `SKIP`（写 `inconclusive on a foreign GPU`）。

每帧一行 `INFO`：`<项名>: <hw|sw> frame <n> (display) <接口>=<0|1> own-device=<0|1> <几何>`（几何：D3D11 写子资源号与纹理宽高，D3D9 写表面宽高与色度起始行，软件写压平行距）。判定行一行 `INFO` 汇总：`<项名>: mft="<友好名>" d3d11aware=<0|1|-1> hw-frames=<n> <接口> own-device=<0|1> sw-frames=<n> psnr-min=<f> dB, LegDone <n>-><n> (delta <n>), LegFail <n>-><n>`。这一项证明的是"系统的 MPEG-2 解码器经两个接口用上了本驱动的硬件"（`mf_counters` 证明 H.264 的同一件事）；开发板判据（`VideoLegacy` = 1 时 `fail=0`、UMD 日志里的 `CreateVideoDecoder` GUID 行）在开发板上另核，系统没有这个解码器或没有解码许可的机器上写 `SKIP` 属正确行为。

### `-d3d9vp`（6 项）

经 D3D9 运行时的 DXVA2 视频处理（`IDirectXVideoProcessorService`、`IDirectXVideoProcessor`），只显式给出 `-d3d9vp` 时运行，不进缺省组，不开窗口、不绘制。`d9_adapter` 与 `d9_device` 是这一组的前提（与 `-d3d9caps` 同一套），取不到时五项逐条 `SKIP`。输入是 CPU 填写的 320×240 NV12 或 YUY2 表面，输出是离屏的 X8R8G8B8；读回先 `StretchRect` 到普通渲染目标再 `GetRenderTargetData`；参照在 CPU 上按同一颜色矩阵算，逐通道误差不超过 3（`VPD9VP_TOL`）。判据的道理与容差的实测见 [design.md](design.md) 的"`-d3d9vp` 与 `-dxvahd`"。

| `TEST` 名 | 输入 | 判据 | 说明 |
|---|---|---|---|
| `d9_vp_nv12_601` | NV12，`-d3d9dec` 解出的第一帧 | BT.601、原尺寸；每个取样点与 CPU 参照的逐通道差不超过 3 | `-expect-h264 off` 时 `SKIP`；开关打开而第一帧取不到时本驱动上判 `FAIL` 写原因 |
| `d9_vp_nv12_709` | NV12，渐变 | BT.709、放大 2 倍；同上 | 取样点取输出的偶数像素 |
| `d9_vp_yuy2_601` | YUY2，渐变 | BT.601、放大 2 倍；同上 | — |
| `d9_vp_yuy2_709` | YUY2，渐变 | BT.709、原尺寸；同上 | — |
| `d9_vp_alpha` | NV12 渐变 + A8R8G8B8 子流 | 子流画在右半幅、表面 alpha 128、平面 alpha 1.0：右半幅按 0.5 与主流混合，左半幅是主流；同上 | 第一帧不参与这一项 |
| `d9_vp_decoded` | 解出第一帧的那张 NV12 解码目标本身（`DXVA2_VideoDecoderRenderTarget` 建的表面，解码器保持存在），不经 CPU | BT.601、原尺寸；参照用同一张表面读回的内容算；同上 | 播放的主路径；`-expect-h264 off` 与第一帧取不到时同 `d9_vp_nv12_601` |
| `d9_vp_alpha_planar`（只写 `INFO`） | 同 `d9_vp_alpha`，表面 alpha 255、平面 alpha 0.5 | 不判：一行 `INFO` 写读数是否等于两者之积（混合系数 128/255）与最大偏差。DXVA2 没有写像素 alpha 与 `PlanarAlpha` 的组合方式；本驱动按两者之积画，应得 50%，电脑上的 NVIDIA 显卡不透明 | 第一帧不参与 |
| `d9_vp_alpha_product`（只写 `INFO`） | 同 `d9_vp_alpha`，表面 alpha 128、平面 alpha 0.5 | 不判：同上一行，混合系数 64/255。本驱动应得 25%，电脑上的 NVIDIA 显卡得 50%（只用表面 alpha） | 第一帧不参与 |

本驱动的适配器上，视频处理服务、处理器、表面无法创建，某一步被拒，输出读不回来，都判 `FAIL` 并写对象与 `hr`；画出来但超差判 `FAIL` 并写第一处不符的坐标与读数。别家显卡上这些情况记 `SKIP`。`-expect-h264 off` 时 `d9_vp_nv12_601` 与 `d9_vp_decoded` 记 `SKIP`，其余四项仍然运行（`d9_vp_alpha` 的输入是渐变，不用第一帧）；开关打开而第一帧取不到（解码器无法创建、提交被拒、读不回来）时，这两项在本驱动上判 `FAIL` 并写原因，别家显卡上记 `SKIP`。六项对本驱动的判据要在装有本驱动的板上不带 `-adapter` 核对。

### `-dxvahd`（9 项）

经 DXVA-HD（`DXVAHD_CreateDevice` 与 `IDXVAHD_VideoProcessor`），只显式给出 `-dxvahd` 时运行，不进缺省组，不开窗口、不绘制。输入、输出、读回、参照与容差同 `-d3d9vp`，另设 blt 状态（目标矩形、背景色、输出颜色空间）与每一路的流状态（格式、帧格式、输入颜色空间、两个矩形、alpha）。每一路先设 `DXVAHD_STREAM_STATE_D3DFORMAT`（电脑上的显卡不设时 `VideoProcessBltHD` 回 `E_INVALIDARG`，DDI 没有这个状态，本驱动收不到它）。

| `TEST` 名 | 输入 | 判据 |
|---|---|---|
| `d9_hd_nv12_601` | NV12，`-d3d9dec` 解出的第一帧 | BT.601、原尺寸；每个取样点与 CPU 参照的逐通道差不超过 3 |
| `d9_hd_nv12_709` | NV12，渐变 | BT.709、放大 2 倍；同上 |
| `d9_hd_yuy2_601` | YUY2，渐变 | BT.601、放大 2 倍；同上 |
| `d9_hd_yuy2_709` | YUY2，渐变 | BT.709、原尺寸；同上 |
| `d9_hd_alpha` | NV12 渐变 + A8R8G8B8 子流 | 子流画在右半幅、表面 alpha 128、平面 alpha 1.0（流 alpha 启用）：右半幅按 0.5 与主流混合；同上 |
| `d9_hd_rt_output` | NV12，渐变 | BT.601、原尺寸，输出是 `CreateRenderTarget` 建的普通 X8R8G8B8 渲染目标；同上 |
| `d9_hd_alpha_planar` | NV12 渐变 + A8R8G8B8 子流 | 表面 alpha 255、平面 alpha 0.5：混合系数是两者之积，右半幅按 0.5 与主流混合；同上 |
| `d9_hd_alpha_product` | NV12 渐变 + A8R8G8B8 子流 | 表面 alpha 128、平面 alpha 0.5：右半幅按两者之积 0.25 与主流混合（取较小的一个会得 0.5）；同上 |
| `d9_hd_alpha_off` | NV12 渐变 + A8R8G8B8 子流 | 表面 alpha 128，子流的流 alpha `Enable` 为假：不做 alpha 混合，右半幅是子流本色；同上。电脑上的 NVIDIA 显卡仍按表面 alpha 混合，记 `SKIP` |

每项一行 `INFO` 写 DXVA-HD 的设备与第一个处理器的能力。SKIP 与 FAIL 的界线同 `-d3d9vp`。九项对本驱动的判据要在装有本驱动的板上不带 `-adapter` 核对。

## 判读表

| 现象 | 先查 |
|---|---|
| `adapter` FAIL | 本驱动没装、没在运行，或 `-Luid` 给的适配器不在（另有 `INFO` 行写枚举到的个数与 `QKGR` 的判定） |
| `node1` FAIL，说明 `the system reported only one node` | 节点 0 的元数据能读、节点 1 不能读：系统只报告了一个节点。设 `Parameters\VideoEnable=1` 并重启 GPU 设备（`HwSch` 不影响视频节点） |
| `node1` 没有 `TEST` 行，只有 `INFO`，随后 `context` FAIL | 节点 0 与节点 1 的元数据都读不到，节点 1 是否存在改由建上下文判定。驱动日志的 `ddi: create context` 一行写明原因 |
| `node1` FAIL，说明 `node 1 is not VIDEO_DECODE` | 读到了节点 1，引擎类型不是视频解码。同一条 `INFO` 写出类型与名字 |
| `log` FAIL | 不是管理员进程，或 `hDevice` 不是管理员进程建的；`INFO` 行写 `0x801` 的 nt 与信封 status |
| `cmdbuf` FAIL | 命令缓冲建不成：`INFO` 行写失败的那一步（分页队列、`CreateAllocation2`、映射、分页栅栏等待或 `Lock2`）与返回码 |
| `-pcm`/`-h264` 在建组时判 `the decode buffers could not be created` | 预留区读不到（`0xE02`，管理员）、布局被库拒绝（字段名与取值）、某块分配建不成、映射或驻留失败。`INFO` 行给出块名、请求的页数、地址上下界与 nt；先看 `reservation`、`private table`、`row buffer`、`surface` 哪一行失败 |
| `INFO` 写 `<块名>: not mapped in the GPU page table after MakeResident and the paging fence` | 驻留与分页栅栏都完成，VidMm 仍没有为这一块写页表项：行里有两页的 `flags` 与级数（bit0 有根表、bit6 叶描述符有效）；内核日志查这段地址的 `pg upd … lvl 0` 行 |
| `-pcm`/`-h264` 的第一帧就 `timed out`，`last` 没有 bit2 | 中断没有到或硬件没有动：`video_jobs` 的 `start` 增而 `done` 不增；内核日志 `vdec: job … start` 一行（带写 `DTE_ADDR` 之前两组 IOMMU 的 `STATUS`）、之后各步的写值（`D` 级）与 `timed out` 一行；`-dump` 的写表与寄存器库的参考文档对照 |
| 某帧 `last` 有 bit5（硬件超时，`0x23`），没有页错误行 | 看探针打出的 `vdec: job … failed (timeout): …; iommu status A/B raw C/D mask E/F fault addr G/H`：`STATUS` 的 bit1（页错误）或 bit2（停顿）置起说明 IOMMU 卡在故障里、单元等不到访存；`raw` 非 0 而 `mask` 为 0 说明故障被屏蔽、没有报上来；两组都是空闲读数（`0x00000019` 一类：分页打开、空闲、重放缓冲为空）说明问题在解码核，按写表与码流查。随后应有 `engine reset (decoder error) done`，下一帧仍然执行 |
| 某帧 `last` 有 bit4（错误） | 先看失败行的 `0x384/0x388/0x38C` 与 `error mb x … y …`、完成行的 `slices` 与 `error mbs`，再看 `diag:` 的 `against the source pattern` 一行：解码核报的出错宏块与第一个偏离源图样的宏块相同时，单元就是在那个宏块解错；第一个偏离的宏块在出错宏块之前时，单元更早就解错了、到出错宏块才发现。之后按寄存器或内存表查：`-dump` 的输出对照寄存器库参考文档的寄存器、SPS/PPS 格、参考帧集与缩放表。另确认向量本身能解：`vdecvecgen` 生成时已按源图样核对过系统解码器的参照（参照解不出时它不写头文件） |
| `-pcm` 出现页错误 | 先看该组的 `every block is resident …` 一行有没有：没有时是驻留或页表核对没过（上一行）。有时 GPU 页表已有这段地址，故障地址落在 `INFO` 里哪一块，就是那一块没进影子页表：查内核日志的 `pg upd … lvl 0 … va <块地址>` 行与 `vdec: shadow` 一类的行，进程退出时 `synced N pages` 的 N |
| 提交回 `0xC01E0200` | `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`：系统把这个设备置为出错（单引擎复位或页错误上报之后）。往前找第一处失败的帧，它的失败行才是原因；内核日志在它附近有 `ddi: CollectDbgInfo reason 0x141`（系统的引擎超时检测）时，说明驱动没有在失败之后自己复位，查有没有 `engine reset (decoder error)` 一行 |
| 完成行带 `, not executed`、状态读数是 0 | 这一帧在整卡复位进行中提交，驱动只登记了完成、没有执行；单引擎复位期间提交的帧留在队列里、复位之后执行，不会这样。往前找上一帧的失败行与整卡复位的行。探针在失败之后会等复位完成一行，等不到时写 `no "vdec: engine reset (...) done" line within 3000 ms` |
| 不重启 GPU 设备再运行 `-fault`：`fault_badaddr_again` 由往前查的 `INFO` 行通过 | 这一行在同一次设备启动之内已经写过：`INFO fault_badaddr_again: the first-time line was written before this run, after the last device start` 引出内核日志里的那一行。核对该行在今次运行之前、最后一个 `I start device: rk3588gpu` 行之后。这一项记 `SKIP`、说明写 `does not reach back to the last device start` 时，日志环已覆盖掉更早的内容（同一条 `INFO` 行写读到的字节数与被覆盖的字节数），重启 GPU 设备之后重新运行 |
| `-mcore` 整组 `SKIP`，说明 `Vd1Node is 0` | `Parameters\VideoDec1` 不是 1，或 vdec1 的上电失败：看开关与内核日志的 `video: vdec1 power-on chain done` 行。说明里写 `VIDEO_STATE version <版本> (<字节数> bytes); version 6 (392 bytes) is needed` 时是旧驱动，没有 vdec1 与两核调度的字段 |
| `-mcore` 的 `-dispatch` FAIL，说明写第二或第三条 | 运行期间有别的解码进程，或驱动的分派没有把第二个上下文的作业交给 vdec1：先确认只有本进程在解码，再按 [两核调度](../../engine/multicore/testing.md) 的分派规则查；`INFO` 行写前后两次的 `start`、`vd1_start` 与失败、超时计数 |
| `-mcore` 的 `-dispatch` FAIL，说明写第一条 | 有作业没有启动：`INFO` 行的 `dispatch split` 给出两个引擎实际分到的启动数，与提交数之差是没启动的作业数，按作业超时或提交失败查 |
| `-mcore` 的 `-dispatch` FAIL，而先手提交总时长的 `INFO` 行显示先手的队列到后手第一次提交时已经排空 | 先手的作业不够多：先手一帧约 0.1 ms（开发板实测），先手提交的总时长已接近 `-mcorelead` 个作业的执行时间时，加大 `-mcorelead`（例如 128 或 256）再运行一次；总时长远短于作业执行时间、vdec1 仍没有分到作业时按上面两行查驱动与别的解码进程 |
| `-mcore` 的 `-pair` FAIL 而 `-dispatch` PASS | 两个引擎没有同时执行过作业：帧太小、解完早于第二个提交，或驱动没有把后提交的作业交给另一个空闲引擎。看同一行 `INFO` 的 `dec_mc_node_inflight_max` 与 `dec_mc_order_held`（只作判读） |
| `-mcore` 的某帧 CRC32 与向量不同，同一段在另一个核上相同 | 该引擎的引擎描述与 IOMMU 组表：按 [两核调度](../../engine/multicore/testing.md) 与 [页错误](../../iommu/page-faults/testing.md) 的现场查；该帧的 `INFO` 行写提交码、栅栏与两个 CRC32 |
| `-mcore` 的某帧之后其余帧判"not submitted" | 前一帧在设备上失败（提交回 `0xC01E0200` 或栅栏没到点）：往前找那一帧的 `FAIL` 说明。探针在下一次运行之前重建设备，重建之后各步的 `INFO` 写 `D3DKMTDestroyContext`/`CreateDevice` 的 NT 码 |
| `-mcorefault` 整组 `SKIP` | 同 `-mcore`：看 `Parameters\VideoDec1` 与内核日志的 `video: vdec1 power-on chain done` 行；`VIDEO_STATE` 的版本与长度说明是旧驱动 |
| `-mcorefault-<引擎>-bad` FAIL，没有页错误行 | 坏帧没有出页错误：先看坏帧的 `INFO` 行（提交码、栅栏、表面号）。提交返回不是成功码时查写表条数与那台设备是否被前一组置为出错；栅栏不到点时看内核日志的 `vdec: job … not started: waiting for the engine reset` 与 `vdec: page fault group …` 行 |
| `-mcorefault-<引擎>-other` FAIL，说明写 `the device of the other context was put into the error state` | 两台设备属于同一进程，系统按页错误上报里的 `FaultedDeviceId` 只置出错肇事的那一台；两台一起出错时查页错误上报取的是哪个设备与[两核调度](../../engine/multicore/design.md)的故障与复位 |
| `-mcorefault-<引擎>-isolation` FAIL，两个引擎都有复位行 | 复位被扩到另一个引擎：查[两核调度](../../engine/multicore/design.md)的按引擎复位与系统是否另做了一次节点复位（`tdr: ResetEngine node 1` 行） |
| `-mcorefault` 的四项各写一行 `SKIP`，原因写 `the bad frame ran on vdec<0\|1>, wanted vdec<0\|1>` | 坏帧落错了核（探针已按分派规则安排提交次序，见 [design.md](design.md) 的"故障运行"）：一次落错是分派与提交次序交错了，作废重做即可；3 次都落错时按 [两核调度](../../engine/multicore/design.md) 的分派规则查另一个上下文的在途数与提交时机，`INFO` 行的 `the other context's first frame did not start within 200 ms` 说明先手的第一帧没有及时开始执行 |
| 判 `done` 但比对不同 | 先看该帧的 `diag:` 行：`rows still at the fill byte` 等于平面行数说明单元没有写这一平面；`the output equals this reference` 说明单元解的不是当前帧（码流里有别的帧的片，或参考地址指向了输出面）；只有一个平面与参考面不同、或差异集中在几行时，按平面或区域查。再用 `-save` 存下该帧拉回电脑查看：I_PCM 不同多为行距或色度起点；MF 向量只有个别块不同多为参考表或 POC |
| `-vp9` 只有 10 位段比对不同，作业都是 `done`、行都写满 | 先排除拆包：把 `-save` 的 `.p010` 与 `vdecvecgen -vp9 <头文件> -save-ref <目录>` 的同名参照逐样本比较。紧凑 10 位的样本按低位在前连续排（[reference.md](reference.md) 第 5 节）；逐样本相同而 CRC 不同时问题在探针的比较，样本不同时再查 10 位的写表与输出格式 |
| `-hevc` 的 IDR 帧就 `last` 有 bit4 | CABAC 表、SPS/PPS 格与公共段：`-dump` 的该帧写表与 [HEVC 寄存器库的参考](../../decode-regs/hevc/reference.md)对照；完成行的 `0x384`～`0x39C` 给出出错位置的线索 |
| `-hevc` 的 IDR 对、P 或 B 帧错 | 参考集表、POC、参考地址与 colmv：先看该段的 SPS 集合个数与片头写法（`-dump` 的 `rps_bits`、`st_ref_set`），再对照参考集的写表 |
| `-hevc` 只有 Main10 段不对 | 先比对 `-save` 的 `.p010` 与生成向量时的参照；再看 `-dump` 的位深、行距（10 位按 `ceil(宽 × 10 / 8)` 取整）与两个平面的 CRC |
| `-dump` 的 HEVC 帧判 `SLICE_BITS` 或条目少于预期 | 向量头的 `DXVA_PicParams_HEVC` 与库的片头解析对不上（SPS 下标时库对 `wNumBitsForShortTermRPSInSlice` 接受 0 与 `ceil(log2(集合数))` 两种填法，探针填后者；显式集合时须等于集合体的位数），或库拒绝了别的字段；`TEST` 行写字段名与取值，`-c` 的数据文件缺该帧 |
| `-av1` 某帧判 `done` 但 MD5 不同 | 先看该帧的 `diag:` 行：`rows still at the fill byte` 等于平面行数说明单元没有写这一平面；`the output equals this reference` 说明单元解的不是当前帧（参考地址指向了输出面）；三个分量的 MD5 只有一个不同、或差异集中在几行时，按分量或区域查。再用 `-save` 存下该帧拉回电脑查看：8 位是 NV12，10 位是 P010 |
| `-av1` 的 `show_existing_frame` 帧判 MD5 不同 | 这一帧不提交，判的是所指表面已经写出的输出。往前找输出这一表面的那一帧：它的 MD5 应与同一参照相同；它失败时先按上一行查。`INFO` 行写所指表面号与两个 MD5 |
| `-av1` 只有 10 位段比对不同，作业都是 `done`、行都写满 | 先排除读数口径：`-save` 的 `.p010` 是后处理器输出的原样字节（16 位样值、10 位在高端），与参照解码器的 P010 同口径；MD5 则按右移 6 位后的 10 位样值算。两者对不上时查 `-dump` 的位深与行距（10 位行距按宽 × 2 取整到 16）以及输出格式寄存器 |
| `-dump` 的 AV1 帧判 FAIL | 库的入口拒绝了这一帧：`TEST` 行写字段名、取值与原因码短名。常见的是 `tiles` 的个数与 `tiles.cols × tiles.rows` 不同、tile 越出码流或乱序、`anchor_frame` 不是 0 也不是 255、后处理器行距或对齐高度不足；`-c` 的数据文件缺该帧的数组 |
| `-dump` 的 AV1 帧 `entries` 不是 218 | 库的写表本地核对不通过（原因码 `WTAB`），或内核的可写表与库的表不一致；`TEST` 行写字段名与取值。条目数应恒为 218，地址条数按帧类型变化（帧内帧少七个参考的三组地址） |
| 同一段的 P、B 帧输出 CRC32 都与关键帧相同 | 码流缓冲里不只有这一帧的片：单元从码流起点找片，解出的是开头的关键帧。看 `diag:` 行的 `stream N byte(s) in K slice(s), slice[0] at P`：P 应为 0，N 应与 `-dump` 的该帧码流长度相同 |
| `-h264` 的 CRC32 与电脑上的参照不同，但 `-pcm` 全过 | 参考表、POC 或片数：先看该帧 `INFO` 的条数、地址条数与 `DUMP` 的参考表，再对照 `vdecprobe_vectors.h` 的 `DecodePoc` 与 `SlicesPerFrame` |
| `-dump` 的写表条目少于预期 | 库的 `vcodec_h264_build` 拒绝了某段：`TEST` 行写字段名与取值；`-c` 的文件里该段数组没有写出 |
| 库拒绝，原因 `STREAM_EXTRA`，字段 `stream.extra_slice` | 码流缓冲里片表覆盖范围之外还有片（取值是那个 `00 00 01` 的偏移）：调用方提交了整段码流，按[寄存器库的码流缓冲一节](../../decode-regs/h264/reference.md)只放这一帧的片 |
| `-d3d11caps` 组 `adapter` FAIL（不带 `-anyadapter`） | 本驱动没装、没在运行，或枚举到的适配器里没有说明含 RK3588 且厂商号 `0x50434b52` 的；`INFO` 行写枚举到的适配器与类型判定。核对探针本身时用 `-anyadapter` |
| `-d3d11caps` 组 `caps_device` FAIL | 带视频标志无法创建设备，或设备不暴露 `ID3D11VideoDevice`/`ID3D11VideoContext`；`INFO` 行写 `D3D11CreateDevice` 或 `QueryInterface` 的 `hr` |
| `-d3d11caps` 组其余十二项 `SKIP`（"no video device"） | `caps_device` 失败时没有可判的接口，逐条 `SKIP` 写同一原因 |
| `-d3d11caps` 组某项在 `-anyadapter` 下 `SKIP`，说明以 `this expectation holds for this driver only` 结尾 | 电脑显卡与本驱动能力不同（配置、尺寸界、内容保护、`DECODER_OUTPUT`、HEVC 与 VP9 profile 2 收的格式）：读数是显卡的真实回答，这一项判的是本驱动的取值。核对这些判据要在装有本驱动的板上不带 `-anyadapter` 运行 |
| `caps_profiles` FAIL，说明 `HEVC Main and Main10 expected (-expect-hevc on)` 或 `HEVC expected absent (-expect-hevc off)` | HEVC 两个 profile 随专利开关 `VideoDecodeHevc` 一起报或一起不报：查开关与 `-expect-hevc` 是否一致；前一行 `INFO` 写两个 profile 各自报没报。只报一个说明能力表的两行不一致 |
| `caps_profiles` FAIL，说明 `the VP9 profile 2 decoder is not reported` | 本驱动不设开关就报 VP9 profile 2（输出 P010）；用户态驱动日志的能力汇总行写这一行为什么没报 |
| `caps_format_hevc` 或 `caps_format_vp9p2` FAIL（不带 `-anyadapter`） | `INFO` 的六行或三行指明哪个格式与期望不同：Main10 或 VP9 profile 2 对 NV12 回真、或对 P010 回假，查能力表的格式列与 `VideoFormat.h` 对 P010 带 `BIND_DECODER` 的受理；`-expect-hevc off` 时回 `S_OK` 说明设备仍在报 HEVC |
| `caps_config_hevc` FAIL | 某项配置的 `ConfigBitstreamRaw` 不是 1 或加密 GUID 不是 `DXVA_NoEncrypt`，或某个 profile 没有配置；Chromium 选 HEVC 配置要 `ConfigBitstreamRaw` = 1 |
| `caps_profiles` FAIL，说明 `VP9 profile 0 decoder is not reported` | 设备没有报告 VP9 profile 0：驱动一侧的 VP9 能力行尚未就绪，或 `VideoEnable` 不是 1（视频节点不可用）。VP9 没有专利开关，不需要打开 |
| `caps_config_vp9` FAIL，说明 `no config` 或 `no VP9 profile 0 config reports ConfigBitstreamRaw == 1` | 驱动没有报告 VP9 的解码配置，或报告的配置不是整帧片控制这一种。看同一次运行的 `caps_profiles` 是否报告了 profile 0，以及用户态驱动日志的 `GetVideoDecoderConfig` 行 |
| `caps_format` FAIL，`-expect-h264 off`，说明 `answered S_OK for the H.264 profile` | 开关关着时三次 `CheckVideoDecoderFormat` 都应返回失败的 `hr`。有一次回 `S_OK` 说明运行时认得这个 profile：设备仍在报 H.264（同一次运行的 `caps_profiles` 也会 FAIL），查专利开关 `VideoDecodeH264` 是否还在、改动之后有没有重启 GPU 设备。带 `-anyadapter` 时电脑显卡报告了 H.264，这一项照实 FAIL |
| `caps_format` FAIL，`-expect-h264 on`，三行 `INFO` 都是 `hr=0x80070057 supported=-1` | 运行时不识别 H.264 profile：设备没有报它。开关有意关着时带 `-expect-h264 off` 运行 |
| `-d3d11dec` 组 `adapter` FAIL（不带 `-anyadapter`） | 同 `-d3d11caps`：枚举里没有本驱动适配器；随后十五项逐条 `SKIP` 写"no adapter of this driver"。核对探针时用 `-anyadapter` |
| 一次运行里 `adapter`、`caps_device` 出现多行 | 给了几个 D3D11 组，每组开头各判一次；按前面最近的 `INFO  group <开关>` 行归到所在的组 |
| `-d3d11dec` 组 H.264 七项都 `FAIL`，说明 `no H.264 decode profile is reported` | 设备没有报 H.264：专利开关 `VideoDecodeH264` 没有打开，或 `VideoEnable` 不是 1（节点数为 1）。先用 `-d3d11caps` 看 profile 表；开关有意关着时这一组带 `-expect-h264 off` 运行，七项记 `SKIP`，VP9 三项仍然运行 |
| `-d3d11dec` 组 `dec_vp9_*` 三项 `SKIP`，说明 `no VP9 profile 0 decoder is reported` | 设备没有报 VP9 profile 0：同 `caps_profiles` 的 VP9 一行。VP9 没有专利开关 |
| `-d3d11dec` 组 HEVC 各项 `FAIL`，说明 `no HEVC Main decode profile is reported`（或 `HEVC Main10`） | 设备没有报 HEVC：专利开关 `VideoDecodeHevc` 没有打开。开关有意关着时带 `-expect-hevc off` 运行，这几项记 `SKIP` |
| `-hevc` 全过，`dec_hevc_array`/`dec_hevc_separate` 不对 | 两侧交的是同一份 DXVA 与片段，且电脑上两块显卡按同一份 D3D11 提交解出与参照相同的帧：先查用户态驱动的接口层——缓冲集合、片段复制到作业槽码流块后的片表、码流起点、表面号到表面的对应、私有表按作业槽。只有 `dec_hevc_separate` 不对：驱动把表面号当成了层号 |
| `dec_hevc_array` 全过，只有 `dec_hevc_main10` 不对 | P010 转换或同步：用 `-save` 存下该帧（`.p010`，裁剪尺寸）拉回电脑，与紧凑 10 位的 CPU 拆包对比；第一帧就不对时先看位深与紧凑行距，参考帧之后才不对时看 3D 等视频的同步 |
| `dec_hevc_counters` FAIL，`Done` 增加量小于 8 | 有帧没有成为视频作业，或作业没有完成：对照用户态驱动日志里这几帧的 `EndFrame` 行与内核日志的 `vdec: job … done` |
| `dec_vp9p2_build` FAIL | VP9 profile 2 的 P010 解码器、10 层 P010 纹理或输出视图无法创建：说明写对象与 `hr`，用户态驱动日志的 `CreateVideoDecoder`、`CreateResource` 拒绝行写字段与取值 |
| `-d3d11dec` 组 `dec_vp9_array`/`dec_vp9_separate` FAIL，说明以 `could not be created (hr=…)` 结尾 | 解码器、10 层或单层 NV12 纹理、输出视图、暂存无法创建：说明写对象、尺寸、层数与 `hr`。到该进程的用户态驱动日志里找同一对象的 `REJECT` 或 `FAIL` 行 |
| `-d3d11dec` 组某项 `FAIL`，说明以 `could not be created (hr=…)` 结尾 | 解码器、解码纹理、输出视图或暂存无法创建：说明写对象、尺寸、层数与 `hr`。到该进程的用户态驱动日志里找同一对象的 `REJECT` 或 `FAIL` 行（`video: CreateVideoDecoder …`、`video: CreateResource …`），那一行写字段与取值 |
| `-d3d11dec` 组某项 `FAIL`，说明 `DecoderBeginFrame failed`、`SubmitDecoderBuffers failed`、`DecoderEndFrame failed` 或某类缓冲 `unavailable or too small` | 这一帧没有交进去：说明带 `hr`，缓冲一类另有一行 `INFO  decode: GetDecoderBuffer(<类型>) … buffer=<字节> …, <字节> byte(s) to store`。用户态驱动日志的 `video: BeginFrame`、`video: SubmitBuffers`、`video: EndFrame` 的 `REJECT`/`FAIL` 行写原因（例如 `field=hAllocation value=0x0`、`field=outputView.Map`） |
| `-d3d11dec` 组某项 `FAIL`，说明 `the decoded output differs from the expected frame` | 解出但内容不符：该项每帧的 `INFO` 行写帧号、层号、`crc` 与 `expected`。第一帧（关键帧）就不符时按 `-h264` 同一段的判读查；关键帧相符、其后的帧不符时查参考面：`INFO` 行的层号应逐帧不同（每帧解进它的表面号那一层），驱动要按表面号找到各参考帧所在的层。VP9 的 `frame_refs` 是表面号，不是参考槽下标，驱动不得假定号等于层号。用 `-save` 存下该帧 |
| `-d3d11dec` 组在 `-anyadapter` 下 `SKIP`（bitstream 缓冲容纳不了整帧 / 解出但与向量不符 / 66×66 一段无法创建解码器） | 整帧 I_PCM 码流大于该显卡的解码码流缓冲、电脑显卡解出的内容与向量不符，或该显卡不接受 66×66 的 VP9 解码尺寸（本机 `GetVideoDecoderConfigCount = 0`）：属电脑显卡的行为，逐项 `SKIP` 写明原因，不判 FAIL。十项对本驱动的判据在板上不带 `-anyadapter` 核对 |
| `dec_vp9_counters` `FAIL`，说明 `the 0xE08 counters do not match` | `Done` 没有增加提交的帧数，或 `Fail`、`Timeout` 变了：同上一条 `dec_counters` 的判读；`INFO` 行写 `Done`、`Fail`、`Timeout` 的前后值与 `last` |
| `dec_counters` 或 `mf_counters` `FAIL`，说明 `Escape 0xE08 VIDEO_STATE cannot be sent … failed, nt=…` | 按所选适配器的 LUID 开 KMT 适配器或建 KMT 设备失败：说明写失败的一步（`D3DKMTOpenAdapterFromLuid`、`D3DKMTCreateDevice`）与 NT 码，前面另有一行 `INFO  counters: …` 写 LUID |
| `dec_counters` 或 `mf_counters` `FAIL`，说明 `Escape 0xE08 VIDEO_STATE is not readable … nt=… envelope status=…` | KMT 设备开成了，Escape 没有读回计数：`nt` 非 0 是系统或驱动拒绝了这次 Escape，`nt` 为 0 而信封状态非 0 是驱动回的状态。看 `INFO  counters: … answers QKGR=` 一行：为 0 说明所选的适配器不是本驱动的 |
| `dec_counters` `FAIL`，说明 `the 0xE08 counters do not match` | `INFO` 行写 `Done`、`Fail`、`Timeout`、`Submit` 的前后值与 `last`。`Submit` 增加而 `Done` 不增：作业没有在 `-Timeout` 内完成，查内核日志的 `vdec: job` 行；`Fail` 或 `Timeout` 增加：按 `last` 的错误位与 `-h264` 的判读查；增加量大于帧数：同一时刻另有进程在提交视频作业（计数是整个适配器的合计） |
| `dec_counters`、`dec_vp9_counters`、`dec_hevc_counters` 或 `mf_counters` `SKIP`（带 `-anyadapter`） | 带 `-anyadapter` 时不开 KMT 设备，`0xE08` 无法读取，属预期 |
| 用户态驱动日志有 `video: CreateVideoDecoder REJECT … value=1920x1081` | 属预期：`dec_reject` 有意用奇数高度 1081 试建解码器，驱动应当拒绝它，探针据此判这一条 `rejected=1`。它不是运行时或播放器给出的尺寸 |
| `-d3d11mf` 组 `adapter` FAIL（不带 `-anyadapter`） | 同 `-d3d11caps`/`-d3d11dec`：枚举里没有本驱动适配器；随后四项逐条 `SKIP` 写"no adapter of this driver"。核对探针时用 `-anyadapter` |
| `-d3d11mf` 组 `mf_build` `SKIP`，说明 `the system has no Media Foundation H.264 decoder` | `CoCreateInstance(CLSID_CMSH264DecoderMFT)` 失败：系统里没有这个解码器，与本驱动无关；`mf_main`/`mf_high`/`mf_counters` 随之 `SKIP` |
| `-d3d11mf` 组 `mf_build` `FAIL` | 设备管理器无法创建、`ResetDevice` 失败或解码器不接受设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER was rejected`）：说明写哪一步与 `hr`。解码器拒绝设备管理器时，先用 `-d3d11caps` 看设备有没有报 H.264 |
| `-d3d11mf` 组 `mf_main`/`mf_high` `FAIL` | 类型无法设置或样本无法交入（说明写哪一步与 `hr`）、输出样本不带 `IMFDXGIBuffer`（解码器走了软件路径）、输出帧数少于向量的帧数、纹理 `GetDevice` 回来的设备指针不是交进管理器的本设备、或某帧 CRC32 与向量不符：每帧的 `INFO` 行写 `got`/`want`、`dxgi-buffer` 与 `own-device`。用户态驱动日志有 `BeginFrame FAIL … outputView.Map` 时解码表面没有映射成，按该行查 |
| `-d3d11mf` 组在 `-anyadapter` 下 `SKIP`（解出但与向量不符） | 电脑显卡上系统 MF 解码器解出的内容与向量不符，属电脑显卡的行为，`SKIP` 写明原因，不判 FAIL；`mf_counters` 因不开 KMT 设备同样 `SKIP`。四项对本驱动的判据在板上不带 `-anyadapter` 核对 |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `SKIP`，说明 `no MPEG-2 decoder MFT: MFTEnumEx hr=… count=…` | 系统里没有 MF 的 MPEG-2 解码器（`Msmpeg2vdec.dll`），与本驱动无关；系统里有没有它由本项探明，结论写在 [平台事实](../../d3d11-video/legacy/platform.md) |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `SKIP`，说明 `ActivateObject … failed … (hr=0xc004f011)` 一类 | 解码器激活失败：这台 Windows 没有装 MPEG-2 解码许可（`0xc004f011` 是软件授权的错误 `SL_E_LICENSE_FILE_NOT_INSTALLED`），或系统无法创建解码器，都与本驱动无关 |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `SKIP`，说明 `MFT_MESSAGE_SET_D3D_MANAGER was rejected …` | 解码器拒收设备管理器：它在这台机器上可能不支持 DXVA（`MF_SA_D3D11_AWARE` 的读数在判定行里，取不到时写 `-1`），与本驱动无关；同一台机器上 H.264 的 `mf_build` 通过说明本驱动的设备管理器本身是可用的 |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `SKIP`，说明 `the software reference …` | 软件参照一侧的失败：`ICodecAPI` 关不掉 `CODECAPI_AVDecVideoAcceleration_MPEG2`（加速关不掉时参照不是软件解，PSNR 比较无意义）或参照解不出 10 帧 |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `FAIL`，说明 `did not carry <IMFDXGIBuffer|IDirect3DSurface9> (the decoder did not decode on this device)` | 解码器接受了设备管理器但输出样本不带本设备一侧的对象：解码走了软件路径。`VideoLegacy` 没开（驱动不报 MPEG-2 的 profile）时这是预期结果；开着时查本驱动的 MPEG-2 接线与 `CreateVideoDecoder` 的拒绝行 |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `FAIL`，说明 `luma PSNR …`、`chroma PSNR …` 或帧尺寸不符 | 硬件解与软件参照的内容差得超出反变换舍入的范围（每帧一行 `INFO` 写两路的几何，判定行写最低的 PSNR）：按寄存器库该格式的参考文档查写表；尺寸不符先看解码器协商出的输出类型（每帧 `INFO` 行的宽高） |
| `mf_mpeg2` 或 `d9_mf_mpeg2` `FAIL`，说明 `the 0xE08 counters do not match after the MPEG-2 decoding` | `LegDone` 增加不足 10 或 `LegFail` 变了：作业没有都到 VDPU121 或有失败。对照判定行的 `LegDone` 前后值与用户态驱动日志里 MPEG-2 解码器的建立与结束帧行 |
| `dec_reject` FAIL，说明 `a configuration that must be rejected … was accepted` | 某条本应被拒的配置（P010 输出 / 奇数高度 / `pContentKey` 非空）被接受；`INFO` 的三条 `rejected=0/1` 指明是哪一条，并写被拒在哪一步与 `hr`。带 `-anyadapter` 时电脑显卡接受按 `SKIP` 处理 |
| `dec_reject` FAIL，说明以 `could not be created (hr=…)` 结尾 | 合法的 1920×1080 解码器、纹理或视图无法创建，三条拒绝没有试；按"无法创建"一行查 |
| `dec_loop` 末行的 `private bytes` 或 `handles` 差值为正 | 这一项只打印读数，不判定。看逐轮的读数：私有字节数或句柄数逐轮单调增加、增加量与轮数成正比时，每轮有对象没有释放；只在头几轮增加、之后持平时是缓存建立。读数写进解码器的测试文档。电脑上（NVIDIA GeForce RTX 4070 SUPER）50 轮的差值是 −1605632 字节、句柄数 389 → 388 |
| `-d3d11vp` 或 `-d3d11e2e` 组 `adapter` FAIL（不带 `-anyadapter`） | 同其余 D3D11 组：枚举里没有本驱动适配器；随后各项逐条 `SKIP` 写"no adapter of this driver"。核对探针本身时用 `-anyadapter` |
| `-d3d11vp` 或 `-d3d11e2e` 组某项 `FAIL`，说明以 `could not be created (hr=…)` 结尾 | 枚举器、处理器、输入或输出纹理、视图、暂存无法创建：说明写对象、尺寸、格式与 `hr`。到该进程的用户态驱动日志里找以 `video:` 开头、写同一对象的拒绝行，那一行写入口、字段与取值。带初始数据的 NV12、P010 输入纹理无法创建或进程异常退出时，按 [视频格式资源](../../d3d11-video/formats/README.md) 的排障一节查初始数据的排法 |
| 同上，说明 `VideoProcessorBlt with … stream(s), OutputIndex … failed (hr=…)` | 驱动拒绝了这次绘制：用户态驱动日志里以 `video:` 开头的拒绝行写对象、字段与取值，拆视频设备时的合计行（`VideoProcessorBlt totals`）写各原因的次数。按 [视频处理器](../../d3d11-video/video-processor/README.md) 的排障一节查 |
| 同上，说明 `CheckVideoProcessorFormat does not report …`、`GetVideoProcessorCaps does not report …` 或 `… does not report DEINTERLACE_BOB` | 能力没有报这一项所需的格式位、滤镜或 bob 去隔行：读数在说明里，对照 [视频处理器参考](../../d3d11-video/video-processor/reference.md) 的能力表与格式表 |
| 某项 `FAIL`，说明 `the output differs from the CPU reference …`，读数全是背景色（没有设背景色的项全是 0,0,0） | 这一路没有画出来。探针每一路都设了目标矩形，因此不是目标矩形没有启用；查用户态驱动日志里这次绘制有没有拒绝行或"没有画成"的行，合成器着色器是否建成 |
| 某项 `FAIL`（块中心超差），读数是别的颜色 | `INFO` 的 `px want got (diff)` 写明哪个块中心、哪一通道超过 2。整体偏色查颜色矩阵与范围的对照；`vp_*_out` 查输出格式的写法；`vp_scale_*` 查缩放取样；`vp_rotate`、`vp_mirror` 查坐标换算；`vp_background` 查背景色的形式与目标矩形；`vp_ayuv_in` 查 AYUV 的字节顺序；`vp_multi_stream` 只有一半对不上时，是其中一路没有画出来或源矩形没有生效 |
| `vp_fp16_out` 在 `-anyadapter` 下 FAIL，期望 128 得 56 | 电脑上的 NVIDIA 显卡在输出设为 2.0 版 `G22` 时仍把半浮点输出当作线性光，属显卡与本驱动的定义不同。对本驱动出现同样的读数时，是输出为 `G22` 时仍做了传输特性的换算：看驱动日志的绘制行是否写 `shader=frame-tone`（应为 `shader=frame`），再查驱动收到的两侧颜色空间 |
| `vp_fp16_out_g10` 对本驱动 FAIL，期望 56 得 128 | 驱动没有线性化：看绘制行是否写 `shader=frame-tone`；写 `shader=frame` 时驱动收到的某一侧不是 2.0 版颜色空间，或传输特性被当成相同 |
| `vp_deint_bob` FAIL，两次 `OutputIndex` 的 (4,4) 读数都在 (128,128,128) 附近，两次的相符点数都是 0 | 两场被混在一起：第 0 条带的顶场是黑、底场是白，读到的是两者的平均。处理器按"取样行偏半行"取场而采样器做线性插值时，每个输出行是上下两行（分属两场）各一半。要让这一项通过，取场时必须只取这一场的行 |
| `vp_deint_bob` FAIL，说明 `OutputIndex 1 gives the same field as OutputIndex 0` | 两次都是顶场的颜色：`OutputIndex` 1 没有选到底场 |
| `vp_procamp` FAIL | `INFO` 写运行时报的范围、乘数与换算出的实际系数，以及超差的读数。对本驱动：先核对范围与乘数是否与 [视频处理器参考](../../d3d11-video/video-processor/reference.md) 的"滤镜范围"相同（亮度乘数 0.01、对比度乘数 0.01），再按读数查滤镜并入颜色矩阵的次序。带 `-anyadapter` 在电脑显卡上 FAIL 属显卡的滤镜定义不同（[design.md](design.md) 的"滤镜的模型"） |
| `e2e_h264_bgra` `FAIL`，说明 `no H.264 decode profile is reported` | 设备没有报 H.264，同 `-d3d11dec` 的同名一行；开关有意关着时带 `-expect-h264 off`，这一项记 `SKIP` |
| `e2e_h264_bgra` `FAIL`，说明以 `frame <n>: …` 开头 | 解码一侧没有成：同一次运行里 `-d3d11dec` 的 `dec_array-h264-baseline` 解的是同一段，先看它的结论与原因 |
| `e2e_h264_bgra` `FAIL`，说明 `the video processor BGRA differs from the CPU conversion of the read-back NV12` | 解码与读回都成了，处理器对解码表面的换算不符。`INFO` 行写 NV12 的三个分量、期望与读数。`vp_nv12_bgra_601` 通过而这一项不过时，差别在输入：这里的输入视图建在带 `D3D11_BIND_DECODER` 的纹理数组的某一层上，查驱动是否取了视图指到的那一层、色度平面的起点是否按解码表面的排法 |
| `vp_loop` 末行的 `private bytes` 或 `handles` 差值为正 | 判读同 `dec_loop`：这一项只打印读数。逐轮单调增加、增加量与轮数成正比时每轮有对象没有释放。读数写进视频处理器的测试文档 |
| `-d3d9caps` 或 `-d3d9dec` 组 `d9_adapter` FAIL，说明 `no adapter with the index given with -adapter` | `-adapter` 的序号在 D3D9 运行时的枚举之外：D3D9 只枚举接了显示输出的适配器，只有渲染能力、没有接显示器的显卡不在枚举里（`INFO` 行写枚举到的个数与每个适配器的说明）。核对该显卡要用 D3D11 一侧的 `-anyadapter -Luid` |
| `-d3d9caps` 或 `-d3d9dec` 组 `d9_adapter` FAIL，说明 `no adapter of this driver was found` | 本驱动没装、没在运行，或它的适配器没有接显示输出（D3D9 不枚举）。`INFO` 行写枚举到的每个适配器与选法的理由；不带 `-adapter` 时只认公共选法选出的适配器（说明含 RK3588、厂商号 `0x50434b52`、能渲染、不是间接显示设备） |
| `-d3d9caps` 组 `d9_caps_guids` FAIL | 报出的 profile 与按 `VIDEO_STATE` 与开关推出的期望表不符：`INFO` 写 `VIDEO_STATE` 的五个字段、期望位图与每个 GUID 的类别，并逐条写哪个 profile 多报或少报。多报时查专利开关与 `-expect-*` 是否一致；少报时查节点状态（`VideoEnable`、`Running`、`Nodes`）与开关 |
| `-d3d9caps` 组 `d9_caps_guids` FAIL，说明 `Escape 0xE08 VIDEO_STATE is not readable` | 按所选适配器的 LUID 开 KMT 设备成功但 Escape 没有读回：`nt` 非 0 是系统或驱动拒绝，`nt` 为 0 而信封状态非 0 是驱动回的状态。`INFO  state: KMT adapter and device opened …` 一行写 LUID 与两个句柄 |
| `-d3d9caps` 组 `d9_caps_formats` 或 `d9_caps_config` FAIL | `INFO` 写每个 profile 的格式表与每项配置：格式不符时查能力表的解码目标列（8 位只 NV12、10 位只 P010、AV1 两种都收）；配置不符时查 `ConfigBitstreamRaw` 与三个加密 GUID |
| `-d3d9dec` 组某项 FAIL，说明以 `could not be created (hr=…)` 结尾 | 解码目标表面或解码器无法创建：说明写对象、尺寸、格式与 `hr`。表面无法创建时查 `CreateSurface` 对该格式与 `DXVA2_VideoDecoderRenderTarget` 的受理；解码器无法创建时看 `INFO` 的 `GetDecoderConfigurations` 行（`count=0` 说明该尺寸或格式不被接受） |
| `-d3d9dec` 组某项 FAIL，说明 `BeginFrame failed`、`Execute failed`、`EndFrame failed` 或某类缓冲 `unavailable or too small` | 这一帧没有交进去：说明带 `hr`，缓冲一类另有一行 `INFO  decode: GetBuffer(<类型>) … buffer=<字节> …, <字节> byte(s) to store`。用户态驱动日志的 `video: BeginFrame`、`video: Execute`、`video: EndFrame` 的拒绝行写原因 |
| `-d3d9dec` 组某项 FAIL，说明 `the decoded output differs from the expected frame` | 解出但内容不符：每帧的 `INFO` 行写表面号、`crc` 与 `expected`（AV1 是两个 MD5）。第一帧就不符时按 `-h264`/`-hevc`/`-vp9`/`-av1` 同一段的判读查；关键帧相符、其后不符时查参考面：表面号就是 `CreateSurface` 数组的下标，驱动要按表面号找到各参考帧所在的表面 |
| 别家显卡上出现 `d9_readback: LockRect on … on a foreign GPU; reading it through GetRenderTargetData` | 该驱动不让直接 Lock 解码目标，探针改经 `GetRenderTargetData` 拷到系统内存表面再读 |
| 本驱动上某项 FAIL，说明 `LockRect(D3DLOCK_READONLY) on the decode target …` 或 `LockRect on the input surface …` | 本驱动上只走直接 Lock：解码目标的暂存复制或视频格式表面的直接映射失败。查用户态驱动日志里该表面 Lock 的拒绝行 |
| `-d3d9mf` 组 `d9_adapter` FAIL | 同 `-d3d9caps`/`-d3d9dec`：不带 `-adapter` 时枚举里没有本驱动适配器（或它没有接显示输出，D3D9 不枚举）；随后四项逐条 `SKIP` 写同一原因 |
| `-d3d9mf` 组 `d9_mf_build` `SKIP`，说明 `the system has no Media Foundation H.264 decoder` | `CoCreateInstance(CLSID_CMSH264DecoderMFT)` 失败：系统里没有这个解码器，与本驱动无关；其余三项随之 `SKIP` |
| `-d3d9mf` 组 `d9_mf_build` `FAIL` | `DXVA2CreateDirect3DDeviceManager9` 失败、`ResetDevice` 失败或解码器不接受设备管理器（`MFT_MESSAGE_SET_D3D_MANAGER was rejected`）：说明写哪一步与 `hr`。解码器拒绝设备管理器时，先用 `-d3d9caps` 看设备有没有报 H.264 |
| `-d3d9mf` 组 `d9_mf_main`/`d9_mf_high` `FAIL` | 类型无法设置或样本无法交入（说明写哪一步与 `hr`）、输出样本不带 `IDirect3DSurface9`（解码器走了软件路径）、输出帧数少于向量的帧数、表面的 `GetDevice` 不是交进管理器的本设备、或某帧 CRC32 与向量不符：每帧的 `INFO` 行写 `got`/`want`、表面的描述宽高与 `chroma-row`、`d3d9-surface` 与 `own-device`。输出表面读不回来时（`GetDesc`、表面比逻辑尺寸小、Lock 与 `GetRenderTargetData` 的 `hr`）该段的说明写 `frame <n> (display): the output surface could not be read back: <原因>`，不判成内容不符 |
| `-d3d9mf` 组在别家显卡上 `SKIP`（解出但与向量不符、表面不属本设备） | 电脑显卡上系统 MF 解码器解出的内容与向量不符，或设备指针比对不上，属电脑显卡的行为，`SKIP` 写明原因，不判 FAIL；`d9_mf_counters` 因不开 KMT 设备同样 `SKIP`。四项对本驱动的判据在板上不带 `-adapter` 核对 |
| `-d3d9vp` 或 `-dxvahd` 组某项 FAIL，说明以 `could not be created` 或 `failed (hr=…)` 结尾 | 视频处理服务、处理器、表面无法创建或某一步被拒：说明写对象与 `hr`。表面无法创建时查该格式在能力表的输入/输出格式里；`CreateVideoProcessor` 失败时先用 `-d3d9caps` 看设备报的解码能力与开关 |
| `-d3d9vp` 或 `-dxvahd` 组某项 FAIL，说明 `StretchRect from the output surface to the read-back render target failed` 或 `GetRenderTargetData … failed` | 输出读不回来：`StretchRect` 失败时查输出表面与读回用的渲染目标是否同格式同尺寸；`GetRenderTargetData` 失败时查读回表面是否是 `D3DPOOL_SYSTEMMEM` 的离屏表面 |
| `-d3d9vp` 或 `-dxvahd` 组某项 FAIL，说明 `the pixel at (x,y) reads (…), the CPU reference gives (…), tolerance 3 per channel` | 画出来但颜色或位置不符：`INFO` 写前五处取样点的坐标、读数与期望。先看矩阵与范围（`INFO` 的 `BT.601`/`BT.709` 与扩展格式的换算），再看缩放（放大 2 倍的项取样点取输出的偶数像素）、子流的矩形与 alpha。与本驱动同一参数在 D3D11 视频处理器上的读数对照（[视频处理器的设计](../../d3d11-video/video-processor/design.md)） |
| `-d3d9vp` 或 `-dxvahd` 组 `*_nv12_601` FAIL（别家显卡上 `SKIP`），说明 `the first frame of the H.264 baseline segment is not available: …` | 解出的第一帧取不到：说明与 `d9_vp_frame`/`d9_hd_frame` 一行写同一个原因（向量解析、表面、解码器、提交、读回），与 `-d3d9dec` 的 H.264 段同一套判读 |
| `-dxvahd` 组某项 FAIL，说明 `VideoProcessBltHD failed (hr=0x80070057)` | 参数被拒：每一路要先设 `DXVAHD_STREAM_STATE_D3DFORMAT`（电脑上的显卡不设时回这个码）；再看 `INFO` 的 DXVA-HD 能力（输入流数、输出格式）与流状态的取值 |
| `-d3d9vp` 或 `-dxvahd` 组在别家显卡上 `SKIP`（超差） | 电脑显卡上画出的内容与参照不符，属电脑显卡的行为（例如子流 alpha 的用法不同），`SKIP` 写明第一处不符的坐标与读数，不判 FAIL。十项对本驱动的判据在板上不带 `-adapter` 核对 |
| `-mpeg2`/`-mpeg1`/`-mpeg4` 每次运行 `SKIP`，说明 `no VDPU121 node: the node metadata after node 0 lists …` | 节点表里没有 `VDPU121`：设 `Parameters\VideoLegacy=1` 并重启 GPU 设备，再看内核日志里 VDPU121 的上电与节点登记；说明列出的节点名可与 `gpudiag state` 对照 |
| `-mpeg*` 某幅 `FAIL`，说明 `<字段> = <值> was refused before the submission` | 寄存器库拒绝了宿主给的 DXVA 结构：`INFO` 行写 `vcodec_mpeg2_build refused …` 或 `vcodec_mpeg4_build refused …` 与原因名、寄存器。原因码与字段的含义见[旧格式寄存器库的参考](../../decode-regs/legacy/reference.md)；同一幅在 `-dump` 下同样拒绝，可在电脑上复现 |
| `-mpeg*` 某幅 `FAIL`，说明 `VDPU121 job state: LegLast has an error bit …` 或 `LegTimeout rose` | 硬件报错或超时：`INFO` 行有驱动的 `video: v121 job … failed (` 一行与随后的复位行。先用 `-dump` 取这幅的写表与[旧格式寄存器库](../../decode-regs/legacy/design.md)对照；码流起点（`0x0FC`、寄存器 122 的起始位）与参考地址（寄存器 131、148、134、135）最常见 |
| `-mpeg*` 某幅 `FAIL`，说明 `VDPU121 job state: LegDone did not rise …` | 作业没有到 VDPU121：提交用的上下文不在 VDPU121 节点上。看输出开头有没有 `legacy: VDPU121 node <n> context 0x… created (unit 4)` 一行；内核日志里同一时刻有 `vdec: submit <n> refused: pid … ctx … unit 4 != 1 (…)` 一行（单元号不符，原因码 2；同一进程同一单元只写第一次，其后只计数） |
| `-mpeg*` 某幅 `FAIL`，说明 `the output is outside the tolerance of the reference` | 解出但与参照差得多：`INFO` 写超差块数与最差的一块。第一帧就超差时查量化表与码流起点；I 帧通过、P/B 超差时查参考表面号与场选择（`INFO` 每幅写三个表面号）；只有场图超差时查 `pic_interlace_e` 与第二场的参考。给 `-save <目录>` 取回超差帧，与 ffmpeg 解出的同一帧逐样本比 |
| `d11_<运行>` 或 `d9_mpeg2-<段>` 超差而第 10～12 步同一段通过 | 硬件解对了，前端的拷贝或表面号映射不对：对照两边同一帧的 `INFO` 的 CRC；查[旧格式解码接入](../../d3d11-video/legacy/README.md)的原生缓冲与拷贝 |
| `legacy_profiles` FAIL | 报出的 MPEG profile 与 `LegNode` 不符：`INFO` 写五个 profile 各报没报与 `LegNode`；查[解码能力](../../d3d11-video/caps/README.md)的旧格式行与节点映射 |
| 蓝屏或整机停止响应 | 恢复照 [超时与单引擎复位](../../engine/engine-reset/testing.md) 的步骤；提交问题时附日志文件的最后一行 |
| `vp8-context` 或 `jpeg-context` FAIL | 说明写 `0xE08` 的读数：`LegNode` 或 `JpgNode` 为 0 时打开 `Parameters\VideoLegacy` 或 `Parameters\VideoJpeg` 并重启 GPU 设备；节点名不符时看驱动的节点表；建上下文失败时看驱动日志的 `ddi: create context` 一行 |
| `vp8-own-*` 的 FAIL 说明写 `host frame header walk … library's` 或 `the library reads … but the host DXVA has …` | 探针的 Host 解析与寄存器库的帧头走读不一致：先在电脑上运行 `-dump` 看是否同一帧失败（电脑上就能复现，与硬件无关） |
| VP8 关键帧通过、其后的帧间帧 MD5 不符 | 跨帧状态：先看该帧的 `refresh`/`copy` 读数与参考号，再看分段图（关键帧时由库清 0）与概率（`refresh_entropy_probs`） |
| `jpeg-*` 亮度 PSNR 达标、色度不达标且两个色度读数相差很大 | 只出现在 4:2:2 或 4:4:4 的图：硬件转 NV12 的降采样与两种取法都不同，把两个读数与图名记下，交寄存器库或判据核对；4:2:0 的图出现时看色度偏移与 `yuv_out_format` |
| `jpeg-gray` 色度不是 `0x80` | 探针在提交之前填色度；硬件写了色度区说明 4:0:0 的输出格式写错（寄存器库的 `yuv_out_format`） |
| `caps_jpeg` FAIL，说明写某个 profile 的序号不在表尾 | 能力表的行序（前 12 行在前、JPEG 六行在表尾）；先看驱动日志的 `video: caps summary` 一行 |
| `d3d11jpeg-*` FAIL，说明写 `differs from the direct submission at …` | 两条路径都到了硬件而输出不同：看前端结束帧一行的输出地址、行距与色度偏移（直接提交用行距 `align(宽, 16)`），再看前端给库的 `OutputPitch` |
| `d3d11jpeg-*` FAIL 在 `SubmitDecoderBuffers` 或霍夫曼表缓冲 | 运行时把 API 的类型 9 交到驱动的 DDI 类型 10；拒绝行里的 `BufferType` 取值说明驱动收到的类型 |
| `mf_mjpeg_d3d11` 或 `wic_jpeg` FAIL，说明写 `a rkjpegd job submitted … failed` | 系统组件经本驱动提交的作业出错：在用户态驱动日志里找这个进程的 `CreateVideoDecoder jpeg` 与结束帧行（所用 profile、尺寸、库原因），内核日志里找 rkjpegd 的失败行；再用 `-d3d11jpeg` 解同一尺寸的图对照 |
| `mf_mjpeg_d3d11` FAIL，说明写 PSNR 读数 | 系统 MJPEG 解码器用了 rkjpegd 而输出与 WIC 不符：先看汇总行的 `output=` 与几何（行距、纹理高），再用 `-d3d11jpeg` 解同一张图看本驱动一侧是否逐字节正确 |
| `mf_mjpeg_d3d11` 一行写 `manager=refused` | 系统 MJPEG 解码器不在本设备上解码，不会用 rkjpegd；`hr` 与本设备报出的 MJPEG profile 个数写进 [JPEG 解码的平台事实](../../d3d11-video/jpeg/platform.md) |
| `iep2 i1o1t 64x64` 或 `iep2 bypass 64x64` 的失败说明写 `the result item of seq <n> … ReadOk 0` | 驱动没有读回检测寄存器：确认 `VideoIep=1` 且内核日志有 `video: iep2 power-on chain done` 一行；再看作业完成行的 `INT_STS` 原值有没有 bit0 |
| `iep2 i1o1t 64x64` 的失败说明写 `INT_STS of the finished job reads 0x…; bit0 (frame done) must be 1` | ISR 认领的位不对：查内核日志的 `video: iep2` 中断行与 `0x020`/`0x024` 的读写次序（认领掩码 `0x33`） |
| `iep2 i1o1t 64x64` 的失败说明写 `UNCHANGED: the top field is still all 0xCC` | 单元没有写出：先看写表的 `0x0B0`、`0x0B8`（顶场的 Y 与 UV）与作业是否真的启动（`gpudiag state` 的 `IepStart` 是否增加）；再看 `DIL_CONFIG0` 的模式位 |
| `iep2 bypass 64x64` 的失败说明写 `OTHER` 加首差偏移 | BYPASS 下输出与输入应逐字节相同：按首差偏移计算平面与坐标（前 4096 字节是 Y、之后是 UV），核对这一块缓冲有没有被别的作业写过 |
| `iep2 result 3 jobs` 失败，说明写某一项结果项不符 | 结果环按用户序号取项：先看三个作业的完成行与 `UserSeq`（提交私有数据的偏移 16400），再看这一项的 `Verdict` 与 `ReadOk` |
| `iep2reject *` 的失败说明写 `IepReject went <a>-><b>` | 校验没有拒绝或拒绝了两次：看内核日志的条目级拒绝行（`entry.cfg_regs`、`entry.config0_reset`）与写表的偏移、`0x004` 的取值 |
| `iep2fault round` 的失败说明写 `IepFault/IepReset went …` | 页错误没有上报或复位没有计上：内核日志找这个进程的 `video: iep2` 页错误行与 `video: iep2 engine reset (`；`PfWaitEnd` 为真时作业要等硬件超时结束，若栅栏一直不到点，先看 `0x050` 的超时使能与计数 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1107.353 | 不通过：`adapter`、`device`、`node1`、`context`、`log` 通过；`-reject` `pass=6 fail=13`，`-empty` `pass=6 fail=3`。`CommandLength` 为 0 时 `D3DKMTSubmitCommand` 返回 0，驱动没有收到提交：日志没有 `vdec: submit`，`video_jobs` 的 `submit` 为 0 |
| 2026-11-07 | 30.0.1107.1147 | 不通过：前提 `cmdbuf` 失败，`D3DKMTMapGpuVirtualAddress(16 pages) failed: nt=0x00000103`。`0x103` 是 `STATUS_PENDING`（映射已排进分页队列），探针当成失败，两组用例都没有运行，`video_jobs` 的 `submit` 为 0。之后 `kmtsmoke`、`d3d11probe` 通过，3D 没有超时恢复 |
| 2026-11-07 | 30.0.1107.1908 | 不通过：三个进程先后运行 `-reject`、`-empty`、不带参数（`VideoEnable` = 1、`HwSch` = 0，每次重启 GPU 设备）。第一个进程驱动写出了全部拒绝原因、探针在本步日志里也找到了，仍判 FAIL 且失败原因是栈上残渣；第二个进程起驱动不再写原因行（去重范围是每设备），探针各步等 2 秒后判"没有这一行"；三项靠 `Reject` 计数判的用例读"计数没有移动"，而结束时 `video_jobs` 的 `submit 32, reject 32` 说明提交都到了校验——计数在提交返回之后才动，探针读得太早。三处的改法见 [design.md](design.md) |
| 2026-11-09 | 电脑 x64（探针构建） | `-d3d11caps` 组第一次在电脑上核对接口：不带 `-anyadapter` 判 `adapter` FAIL（`RESULT pass=0 fail=1`）；`-d3d11caps -expect-h264 off -anyadapter` 在电脑缺省硬件适配器（特征等级 11_0）上读通九项，`RESULT pass=4 fail=3`，三项 FAIL 是显卡报告了 H.264、上报非零受保护内存、给了多格式 `DECODER_OUTPUT`（显卡能力与本驱动不同，读数写进 `INFO`）。缺省组 `RESULT` 与基线相同（`pass=0 fail=1`）。九项判据要在装有本驱动的板上不带 `-anyadapter` 核对 |
| 2026-11-09 | 电脑 x64（探针构建） | `-d3d11dec` 组第一次在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（arm64/x86 只 `-Only vdecprobe`，x64 含 `vdecprobe_test`、`vdecvecgen`）。`-d3d11dec -anyadapter` 在电脑缺省硬件适配器（特征等级 11_0，上报 H.264）上 `RESULT pass=2 fail=0`：`adapter` 与 `caps_device` 通过，七项逐条 `SKIP`——把探针手工构造的 DXVA 交外来 GPU 解属不结论，逐项只验证解码器/纹理/视图建得成（`dec_counters` 因 `0xE08` 读不到、`dec_shared_open` 只到取共享句柄即 `SKIP`）。不带 `-anyadapter` 判 `adapter` FAIL（`RESULT pass=0 fail=1`），七项 `SKIP`；缺省组与 `-d3d11caps` 组 `RESULT` 均与基线相同。七项的真实解算、比对、计数与拒绝判据要在装有本驱动的板上不带 `-anyadapter` 核对 |
| 2026-11-10 | 电脑 x64（探针构建） | `-d3d11mf` 组第一次在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（arm64/x86 只 `-Only vdecprobe`，x64 含 `vdecprobe_test`、`vdecvecgen`；`vdecprobe.exe` 依赖加到 `MFPlat.DLL`、`ole32.dll`）。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER（特征等级 11_0），另有 Intel UHD 770 与 Microsoft Basic Render Driver，枚举五个适配器里没有本驱动。系统 MF 的 H.264 解码器（`CLSID_CMSH264DecoderMFT`）在电脑上建得起：`MFCreateDXGIDeviceManager`、`ResetDevice`、`CoCreateInstance`、`MFT_MESSAGE_SET_D3D_MANAGER` 四步 `hr` 均 `0x00000000`，即解码器接受设备管理器（不是"停下"的情形）。`-d3d11mf -anyadapter` `RESULT pass=5 fail=0 exit=0`：`adapter`、`caps_device`、`mf_build`、`mf_main`、`mf_high` 全 PASS（Main 与 High 各 3 帧的输出样本带 `IMFDXGIBuffer`、纹理 `GetDevice` 指针即本设备、逐帧 CRC32 与 `k_vdv_segments` 向量相同——系统软件 MFT 经 D3D 路径的 NV12 与生成向量的 CPU 路径逐字节一致），`mf_counters` 因 `0xE08` 读不到 `SKIP`。不带 `-anyadapter` 判 `adapter` FAIL（`RESULT pass=0 fail=1`），四项 `SKIP`。传入要点：整段一次传入只会让 MFT 因解码延迟停在 NEED_MORE_INPUT，须按每个图像一个访问单元切起始码整帧传入（`first_mb_in_slice==0` 定界，High 的四片归一个 AU），并在输出报 `MF_E_TRANSFORM_STREAM_CHANGE(0xC00D6D61)` 时用解码器自己给的 NV12 类型重设输出（对齐高度 320×256）。缺省组与 `-d3d11caps`/`-d3d11dec` 组 `RESULT` 均与基线相同。四项的真实计数与对本驱动的比对要在装有本驱动的板上不带 `-anyadapter` 核对 |
| 2026-11-10 | 30.0.1110.148 | 部分：`-reject -empty` `pass=24 fail=0`；连续 20 次 `-empty` 全 `fail=0`；不带参数的缺省组 `pass=40 fail=1`：`empty_again FAIL the reject counter did not move (15)`，同一位置在前一个进程里是 15 → 16，时有时无；`-pcm` 在整卡复位之后 `pass=10` |
| 2026-11-10 | 电脑 x64（探针构建） | `-d3d11vp` 组第一次在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（arm64/x86 只 `-Only vdecprobe`，x64 含 `vdecprobe_test`、`vdecvecgen`），`vdecprobe_test` `RESULT pass=45 fail=0`（基线 36 不回落，本组新加 9 个 CPU 参照/图样/换算/旋转坐标单测）。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER。`-d3d11vp -anyadapter` `RESULT pass=13 fail=4 exit=1`：`adapter`、`caps_device` 与 11 项色彩/几何 PASS（NV12 的 601/709/全幅、缩小、旋转、镜像、源目标矩形、P010、YUY2、RGB 输入、10 位输出），四项按显卡真实行为 FAIL 并写读数——`vp_scale_up`（放大后块中心带邻块混入，最大 −17）、`vp_background`（背景 (128,0,128) 被处理为 (128,152,0)）、`vp_ayuv_in`（AYUV 字节序/alpha 解读不同）、`vp_fp16_out`（FP16 输出落在视频范围 ×0.706+0.063），按判据不放宽容差。不带 `-anyadapter` 判 `adapter` FAIL（`RESULT pass=0 fail=1`），十五项 `SKIP`。CPU 参照的往返逐通道差最大 1、在容差内。缺省组与 `-d3d11caps`/`-d3d11dec`/`-d3d11mf`/`-dump` 组 `RESULT` 均与基线相同（caps 需同 `-expect-h264 off`）。十五项对本驱动的真实判据要在装有本驱动、视频处理器实现完成后上板不带 `-anyadapter` 核对 |
| 2026-11-10 | 电脑 x64（探针构建） | `-d3d11e2e` 组第一次在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（arm64/x86 只 `-Only vdecprobe`，x64 含 `vdecprobe_test`、`vdecvecgen`），`vdecprobe_test` `RESULT pass=46 fail=0`（基线 45 不回落，新增 `VprProcAmpY` 的 `vp-procamp` 单测）。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER。`-d3d11e2e -anyadapter` `RESULT pass=5 fail=2 exit=1`：`adapter`、`caps_device` 与 `vp_nv12_out`、`vp_alpha`、`vp_multi_stream` PASS，`e2e_h264_bgra` 因解码提交只对本驱动判定而 `SKIP`，`vp_deint_bob`（两次 `OutputIndex` 的块中心既不合源偶行色带也不合源奇行色带，两场读数不同）与 `vp_procamp`（亮度作用在 RGB 域、对比度倍率与运行时报告不同）按显卡真实行为 FAIL 并写读数。不带 `-anyadapter` 判 `adapter` FAIL（`RESULT pass=0 fail=1`），七项 `SKIP`。同时把 `-save` 接入 `-d3d11dec` 的比对失败路径（`dec_array`/`dec_array_last`/`dec_separate`/`dec_shared_open` 的逐帧 CRC 或逐字节比对不符且不带 `-anyadapter` 时把该帧 NV12 存到 `-save` 目录）。缺省组与 `-d3d11caps`/`-d3d11dec`/`-d3d11mf`/`-dump` 组 `RESULT` 均与基线相同（caps 需同 `-expect-h264 off`：`pass=4 fail=3`；`-d3d11dec -anyadapter` `pass=2 fail=0`；`-d3d11mf -anyadapter` `pass=5 fail=0`；`-dump` `pass=17 fail=0`）。七项对本驱动的真实判据（尤其 `e2e_h264_bgra` 的端到端、`vp_procamp` 的滤镜范围/倍率与 `vp_deint_bob` 的场取样）要在装有本驱动、视频处理器实现完成后不带 `-anyadapter` 上板核对 |
| 2026-11-11 | 电脑 x64、x86（探针构建） | 探针改动后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`，`vdecprobe_test` `RESULT pass=70 fail=0`，`-dump` 与改动前逐字节相同（12289 行，`RESULT pass=71 fail=0 exit=0`）。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER。`-d3d11caps -d3d11dec -d3d11mf -d3d11vp -d3d11e2e -anyadapter` 五组都运行、只有一行 `RESULT pass=40 fail=9 exit=1`（x64 与 x86 相同）。同一天用改动前的探针逐组运行的合计是 pass=32 fail=9，多出的 8 项通过是：`-d3d11dec` 由 `pass=2`（七项全 `SKIP`，不提交）变为 `pass=9`（`dec_array-pcm-176x144`、四段 `dec_array-h264-*`、`dec_separate`、`dec_shared_open` 在电脑显卡上实际解码，逐帧 CRC32 与向量相同），`-d3d11e2e` 的 `e2e_h264_bgra` 由 `SKIP` 变为 PASS。FAIL 的 9 项两边相同，都是显卡与本驱动能力不同：`-d3d11caps`（缺省 `-expect-h264 on`）4 项 `caps_config`、`caps_limits`、`caps_crypto`、`caps_formats`；`-d3d11vp` 3 项 `vp_scale_up`、`vp_background`、`vp_fp16_out`；`-d3d11e2e` 2 项 `vp_deint_bob`、`vp_procamp`。与 11-09、11-10 的电脑行相比另有两处不同，都与探针改动无关：`-d3d11caps` 那一行带 `-expect-h264 off`（今天同一命令仍是 `pass=4 fail=3`）；`vp_ayuv_in` 今天 PASS（改动前的探针今天同样 PASS，`-d3d11vp` 为 `pass=14 fail=3`），原因未查。`-d3d11mf -anyadapter` 仍是 `pass=5 fail=0`。不带 `-anyadapter` 时五组各判一次 `adapter` FAIL，`RESULT pass=0 fail=5 exit=1`。探针这次改的六处：一帧的提交补上 `SubmitDecoderBuffers`（原先没有这一步，缓冲到不了驱动）；每帧解进它的表面号那一层（原先全部解进第 0 层，参考面与输出面是同一块）；`dec_counters`、`mf_counters` 按所选适配器的 LUID 开 KMT 设备读 `0xE08`；不带 `-anyadapter` 时无法创建判 `FAIL` 并写 `hr`；多个 D3D11 组一次运行；`-d3d11mf` 把设备交给设备管理器之前打开多线程保护。最后一处的实测：`-d3d11dec -d3d11mf -anyadapter` 连续运行 30 次，没有打开保护的构建有 2 次停在 `mf_build PASS` 之后不再返回（主线程的调用栈停在读回输出的 `Flush` 里、显卡用户态驱动的等待中），打开保护的构建 30 次都是 `RESULT pass=14 fail=0 exit=0`；单独运行 `-d3d11mf -anyadapter` 时两种构建各 40 次都没有停住。另把电脑显卡临时当作"本驱动"运行一次（只用于核对判定路径，不留在程序里）：KMT 适配器与设备按 LUID 打开成功，`dec_counters` 判 `FAIL  Escape 0xE08 VIDEO_STATE is not readable … nt=0xC000000D envelope status=0x00000000`，码流缓冲容纳不了的两项判 `FAIL`。对本驱动的判据要在板上不带 `-anyadapter` 核对 |
| 2026-11-11 | 电脑 x64、x86（探针构建） | `-d3d11vp`、`-d3d11e2e` 两组改动后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`，`vdecprobe_test` `RESULT pass=71 fail=0`（多一项 `vp-block-center`，`vp-procamp` 换成 `vp-filter-rgb`），`-dump` 与改动前逐字节相同。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER。五组带 `-anyadapter` 同时运行 `RESULT pass=43 fail=6 exit=1`（x64 与 x86 相同，连续 6 次相同），上一行是 `pass=40 fail=9`。由 FAIL 变为 PASS 的三项都是探针自身的缺陷：`vp_scale_up` 原先按输入的块长在输出里取点，放大 2 倍后取到块的 3/4 处，改为取输出里的块中心；`vp_background` 原先把 RGBA 背景色按 YCbCr 形式传入（`VideoProcessorSetOutputBackgroundColor` 的 `YCbCr` 参数为 `TRUE`），改为 `FALSE`；`vp_deint_bob` 原先在 `GetVideoProcessorCaps` 的 `FeatureCaps` 里找 bob 的能力位（本驱动的 `FeatureCaps` 没有那一位，会被记成 `SKIP`）、图样相邻两行各一种颜色且色度按帧排，改为读速率转换能力的 `ProcessorCaps`、图样按 8 行一条带并按场排色度。仍 FAIL 的 6 项：`-d3d11caps` 4 项同上一行；`vp_fp16_out`（显卡把半浮点输出当作线性光）；`vp_procamp`（期望值改按本驱动的滤镜定义，显卡的亮度以 8 位码值为单位、对比度的支点在黑）。另改：每次 `VideoProcessorBlt` 之前每一路显式设目标矩形；`vp_multi_stream` 的第二路只盖右半幅；不带 `-anyadapter` 时无法创建或 `VideoProcessorBlt` 失败判 `FAIL` 并写 `hr`；`vp_loop` 的私有字节数由估算的常数改为进程的实际读数（50 轮差值 0，句柄数 388 → 388）；`caps_format` 在 `-expect-h264 off` 时期望三次查询都失败（`-d3d11caps -expect-h264 off -anyadapter` 因显卡报告了 H.264 由 `pass=4 fail=3` 变为 `pass=3 fail=4`；把查询的 GUID 临时换成一个没有报的值时三次都回 `0x80070057`、判 PASS）。把电脑显卡临时当作"本驱动"、并把一项的输出格式换成不支持的格式运行一次（只用于核对判定路径，不留在程序里）：该项判 `FAIL  CheckVideoProcessorFormat does not report … as a video processor output (flags=0x0)`，带 `-anyadapter` 时同一说明记 `SKIP`。对本驱动的判据要在板上不带 `-anyadapter` 核对 |
| 2026-11-10 | 30.0.1110.1336 | 通过（拒绝与空包两组等本次提交的栅栏后再读计数）：`VideoEnable` = 1、`HwSch` = 0、重启 GPU 设备后，缺省组 5 次都是 `pass=41 fail=0`，`-reject -empty` 5 次都是 `pass=24 fail=0`，每次都是新进程；`empty_again` 每次写 `refused again (reject counter n -> n+1)`，从 15 → 16 到 159 → 160；之后 `kmtsmoke -LongMs 3000` 通过，内核日志 E 0 |
| 2026-11-11 | 电脑 x64、x86、arm64（探针构建） | D3D11 的 VP9 三项接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（x64 含 `vdecprobe_test`、`vdecvecgen`），`vdecprobe_test` `RESULT pass=91 fail=0`；`-dump` `RESULT pass=93 fail=0 exit=0`，H.264 部分与基线逐字节相同（3048 行），VP9 三段 54 帧的每帧写表都在。电脑显卡为 NVIDIA GeForce RTX 4070 SUPER。`-d3d11caps -d3d11dec -anyadapter` `RESULT pass=16 fail=4 exit=1`：`caps_config_vp9` PASS（显卡报告了两项配置，其中一项 `ConfigBitstreamRaw=1`）；`dec_vp9_array` 与 `dec_vp9_separate` 把 `vp9-conf-lf-deltas` 的 30 个显示帧全部解对（CRC 与 `-vp9` 组的参照相同），随后在 `vp9-conf-size-66x66` 上该显卡 `GetVideoDecoderConfigCount = 0`，两项记 `SKIP` 写 `hr=0x80004005`；`dec_vp9_counters` 因不开 KMT 设备 `SKIP`。FAIL 的 4 项仍是 `caps_config`、`caps_limits`、`caps_crypto`、`caps_formats`（电脑显卡与本驱动能力不同，判据按本驱动）。五组同一次运行 `RESULT pass=44 fail=6 exit=1`（比 11-11 上一行多一个 `caps_config_vp9` PASS）。这三项的真实判据要在装有本驱动、VP9 接口合入之后上板核对 |
| 2026-11-14 | 电脑 x64、x86、arm64（探针构建） | D3D11 的 HEVC 四项、`dec_vp9p2_build` 与 `-d3d11caps` 的 HEVC、VP9 profile 2 三项接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`，`vdecprobe_test` `RESULT pass=239 fail=0`，`-dump` `pass=129 fail=0` 且输出与改动前逐字相同。`-d3d11caps -d3d11dec -anyadapter` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=22 fail=0 exit=0`（改动前 `pass=16 fail=4`：只对本驱动成立的 `caps_config`、`caps_limits`、`caps_crypto`、`caps_formats` 改记 `SKIP`），加 `-Luid 0x00000000:0x000146f4` 在 Intel UHD Graphics 770 上 `pass=20 fail=0`。两块显卡上 `dec_hevc_array`、`dec_hevc_separate`、`dec_hevc_main10` 都 PASS，22 帧（8 位 16 帧 NV12、10 位 6 帧 P010）的 CRC32 与 `-hevc` 的参照逐帧相同；`dec_vp9p2_build` 都 PASS（1280×720；160×90 在 NVIDIA 上无法创建解码器）。Intel 驱动在 `dec_reject` 收到带假密钥的 `DecoderBeginFrame` 时使探针访问违例退出，带 `-anyadapter` 时不再发这一次。对本驱动的判据要在装有本驱动的板上不带 `-anyadapter` 核对 |
| 2026-11-14 | 30.0.1114.1203 | 部分通过（`VideoEnable` = 1、`HwSch` 不设）：`-reject -empty` `pass=24 fail=0`（`reject_format` PASS）；`-pcm -h264 -vp9` `pass=77 fail=0`；`-hevc` ARM64 与 x64 各 `pass=28 fail=0`，22 帧全过。`-d3d11caps`（两个专利开关关与开）、三个架构的 `-d3d11dec` 与长作业并存一项（`kmtsmoke -LongMs 3000` 3 次 PASS、`device_lost=0`）里的 `-d3d11dec` 都没过：D3D11 视频接口一个解码 profile 都不报，`caps_profiles`、`caps_format*`、`caps_config*`、`dec_*` 各项 FAIL 或 SKIP，原因见 `docs/video/decode-regs/hevc/testing.md` 同日一行（能力判据只收 `0xE08` 第 1 版，内核回第 2 版）。内核日志 E 0、超时 0、页错误 0、引擎复位 0 |
| 2026-11-14 | 电脑 x64、arm64（探针构建） | AV1 的 `dec_av1_10bit` 接入、`caps_av1` 改为 NV12 与 P010 都收后在电脑上核对：`BUILD-TESTS PASS arch=x64 programs=3 warnings=0`、`arch=arm64 programs=1 warnings=0`，`vdecprobe_test` `RESULT pass=239 fail=0`，`-dump` `pass=129 fail=0` 且输出与改动前逐字节相同。`-d3d11caps -anyadapter` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=10 fail=0`（`caps_av1` PASS），`-d3d11dec -anyadapter` `RESULT pass=16 fail=0`：`dec_av1_array`、`dec_av1_separate` 各比 20 个 8 位显示帧，`dec_av1_10bit` 比两段 10 位的 12 个显示帧（含 10 位胶片颗粒），P010 读回按 10 位样值算的 MD5 与 libaom 参照逐帧相同；66×66 一段该显卡无法创建解码器、跳过。不带 `-anyadapter` 判 `adapter` FAIL（`pass=0 fail=1`）。对本驱动的判据要在板上不带 `-anyadapter` 核对 |
| 2026-11-14 | 30.0.1114.1357 | 部分：`-d3d11caps` 视频打开两档 `RESULT pass=11 fail=0`、`pass=15 fail=0`；`-d3d11dec` 三个架构都在 `dec_hevc_main10` 的第一次 P010 转换时断言退出（`first_ubo_is_default_ubo`，见 [10 位输出的测试](../../d3d11-video/ten-bit/testing.md)），AV1 各项没有运行到；`VideoEnable` = 0 时 `-d3d11caps -expect-video off` `RESULT pass=8 fail=2`：`caps_format_vp9p2` 三次都返回 `0x80070057` 而探针仍按"只收 P010"判，`caps_formats` 的 NV12 读到运行时置上的 `DECODER_OUTPUT`（驱动返回 `0xC0`），两处都是探针的期望错 |
| 2026-11-14 | 电脑 x64、arm64（探针构建） | `-expect-video off` 的两项改判后在电脑上核对：`BUILD-TESTS PASS arch=x64 programs=2 warnings=0`、`BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`，`vdecprobe_test` `RESULT pass=254 fail=0`（新增 15 条按开发板读数核 `caps_formats` 与 `caps_format_vp9p2` 的判定）；`-d3d11caps -anyadapter` `RESULT pass=10 fail=0`（与改动前相同） |
| 2026-11-15 | 电脑 x64、x86、arm64（探针构建） | `-d3d9caps` 与 `-d3d9dec` 两组接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（x64 含 `vdecprobe_test`），`vdecprobe_test` `RESULT pass=272 fail=0`（基线 254，新增 18 条期望 GUID 表与六个 profile 的格式、配置推导），`-dump` `pass=129 fail=0` 且输出与基线逐字节相同（24374 行，SHA256 相同）。`-d3d9caps -d3d9dec -adapter 0` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=21 fail=0 exit=0`，x86 版对同一块显卡运行结果相同：`d9_caps_formats` 与 `d9_caps_config` PASS（六个 profile 的 NV12/P010 与 `ConfigBitstreamRaw` 与期望一致），`d9_caps_guids` 因别家显卡没有 `0xE08` 记 `SKIP`；十七项解码里 15 项逐帧相符（H.264 四段 13 帧、HEVC 三段 22 帧含 Main10/P010、VP9 `lf-deltas` 30 个显示帧、AV1 七段 32 个显示帧的 MD5），`vp9-conf-size-66x66` 与 `av1-1-b8-01-size-66x66` 记 `SKIP`（该显卡不接受 66×66 的解码尺寸，`GetDecoderConfigurations` 回 `0x80004005`、`count=0`）。本机的 Intel UHD Graphics 770 不能用 D3D9 运行：D3D9 运行时只枚举接了显示输出的适配器，这块核显没有接显示器（`dxdiag` 的 `Current Mode: Unknown`），`GetAdapterCount` 为 1，`-adapter 1` 判 `d9_adapter FAIL`。不带 `-adapter` 时两组各判一次 `d9_adapter FAIL`（`RESULT pass=0 fail=1`）。对本驱动的判据（`d9_caps_guids` 的期望表与十七项解码）要在装有本驱动的板上不带 `-adapter` 核对 |
| 2026-11-15 | 电脑 x64、x86（探针构建） | `-d3d9mf` 组接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（x64 含 `vdecprobe_test`），`vdecprobe_test` `RESULT pass=283 fail=0`（基线 272，新增 11 条输出表面读回几何的单测），`-dump` `pass=129 fail=0` 且输出与基线逐字节相同（SHA256 相同）。`-d3d9caps -d3d9dec -d3d9mf -adapter 0` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=26 fail=0 exit=0`，x86 版对同一块显卡运行结果相同：`d9_mf_build` PASS（`DXVA2CreateDirect3DDeviceManager9`、`ResetDevice`、`CoCreateInstance`、`MFT_MESSAGE_SET_D3D_MANAGER` 四步都成），`d9_mf_main` 与 `d9_mf_high` 各 3 帧 PASS（输出样本的缓冲带 `IDirect3DSurface9`、表面的 `GetDevice` 即本设备、只读 Lock 后逐帧 CRC32 与 `k_vdv_segments` 向量相同），`d9_mf_counters` 因别家显卡没有 `0xE08` 记 `SKIP`。该显卡的系统解码器建 320×240 的表面（`INFO` 的 `surface=320x240 chroma-row=240`），与 `-d3d11mf` 的 320×256 纹理不同：色度起始行按 `GetDesc` 读，探针不假定对齐量。`-d3d9mf -expect-h264 off -adapter 0` 四项各 `SKIP` 写原因（`pass=0 fail=0`）；不带 `-adapter` 时 `d9_adapter` FAIL、四项 `SKIP`（`pass=0 fail=1`）；只给 `-adapter 0` 不给 D3D9 组时用法错（`exit=64`）。本机的另一块显卡 Intel UHD Graphics 770 在 D3D9 下不枚举（D3D9 运行时只枚举接了显示输出的适配器，这块核显没有接显示器，`GetAdapterCount` 为 1，`-adapter 1` 判 `d9_adapter FAIL`），本组因此只有 NVIDIA 一块显卡的核对输出。四项对本驱动的判据（`d9_mf_counters` 的 `Done` 增加与表面读回）要在装有本驱动的板上不带 `-adapter` 核对 |
| 2026-11-15 | 电脑 x64、x86（探针构建） | `-d3d9vp` 与 `-dxvahd` 两组接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（x64 含 `vdecprobe_test`），`vdecprobe_test` `RESULT pass=295 fail=0`（基线 283，新增 12 条 CPU 参照的取样、矩阵、缩放取点、叠层、容差与渐变的单测），`-dump` `pass=129 fail=0` 且输出与基线逐字节相同（SHA256 相同）。`-d3d9vp -dxvahd -adapter 0` 在 NVIDIA GeForce RTX 4070 SUPER 上 `RESULT pass=14 fail=0 exit=0`，x86 版对同一块显卡运行结果相同：两组各五项全部 PASS，十项的最大逐通道偏差都是 1（容差 3）。两处按该显卡的行为改过探针：视频处理的输出表面不能直接 `GetRenderTargetData`（回 `0x8876086c`），改为先 `StretchRect` 到普通渲染目标；DXVA-HD 的每一路要先设 `DXVAHD_STREAM_STATE_D3DFORMAT`，不设时 `VideoProcessBltHD` 回 `0x80070057`。子流的 alpha 三处实现不同（本驱动用平面 alpha、该显卡的 DXVA2 用表面 alpha、DXVA-HD 把两者相乘），两组的表面 alpha 因此取 128 与 255，期望值都是 50% 混合。`-expect-h264 off` 时两组各一项（`*_nv12_601`）`SKIP`、其余四项 PASS（`pass=12 fail=0`）；不带 `-adapter` 时两组各判一次 `d9_adapter FAIL`、十项 `SKIP`。本机的 Intel UHD Graphics 770 在 D3D9 下不枚举，两组因此只有 NVIDIA 一块显卡的核对输出。十项对本驱动的判据要在装有本驱动的板上不带 `-adapter` 核对 |
| 2026-11-15 | 电脑 x64、x86、arm64（探针构建） | D3D9 五组改动后在电脑上核对（选适配器改用公共选法，读回与填写在本驱动上只直接 Lock，`-d3d9vp` 的 ProcAmp 改取 `GetProcAmpRange` 的缺省值，渐变的 Cb、Cr 改为慢变，FAIL 行带第一处不符的读数）：三架构 `BUILD-TESTS PASS … warnings=0`，`vdecprobe_test` `RESULT pass=298 fail=0`（新增渐变色度、两种排法、两套矩阵三条），`-dump` `pass=129 fail=0`、24374 行，与基线逐字节相同。`-d3d9caps -d3d9dec -d3d9mf -d3d9vp -dxvahd -adapter 0` 在 NVIDIA GeForce RTX 4070 SUPER 上 x64 与 x86 都是 `RESULT pass=40 fail=0 exit=0`；该显卡报的 ProcAmp 缺省值是 0、1.0、0、1.0；`*_nv12_709` 两组的最大逐通道偏差是 2，其余八项 1（容差 3）。临时把 CPU 参照里 YUY2 的 Cb、Cr 位置对调，`*_yuy2_601` 与 `*_yuy2_709` 都超差（读到 (62,131,37)，参照给 (51,135,52)），渐变能核出色度排法。`-expect-h264 off` 时 `pass=12 fail=0`，两组各一项 `SKIP`；不带 `-adapter` 时 `d9_adapter` 判 FAIL，`INFO` 行写该显卡的类型位 `0x031b` 与理由 `not RK3588` |
| 2026-11-15 | 电脑 x64、x86、arm64（探针构建） | D3D9 各组按 LUID 判本驱动、渐变的 Cr 改为 88～107、`-dxvahd` 加 `d9_hd_rt_output` 之后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`，`vdecprobe_test` `RESULT pass=298 fail=0`（`d3d9-vp-gradient-matrix` 改为遍历 532 个取样点），`-dump` `pass=129 fail=0` 且输出与基线逐字节相同。`-d3d9caps -d3d9dec -d3d9mf -d3d9vp -dxvahd -adapter 0` 在 NVIDIA GeForce RTX 4070 SUPER 上 x64 与 x86 都是 `RESULT pass=41 fail=0 exit=0`：`*_nv12_709` 两项最大逐通道偏差 2，其余九项 1（含 `d9_hd_rt_output`），与改渐变之前相同 |
| 2026-11-15 | 电脑 x64（探针构建） | KMT 计数与 MF 解码流程收成公共函数、`-d3d9vp` 加 `d9_vp_decoded` 之后在电脑上核对：`BUILD-TESTS PASS arch=x64 programs=2 warnings=0`，`vdecprobe_test` `RESULT pass=298 fail=0`。在 NVIDIA GeForce RTX 4070 SUPER 上：`-d3d9vp -adapter 0` `RESULT pass=8 fail=0`，`d9_vp_decoded` 的输入是 H.264 解码器的 0 号解码目标（320×240 NV12），最大逐通道偏差 1（容差 3）；`-dxvahd -adapter 0` `pass=8 fail=0`；`-d3d9mf -adapter 0` 与 `-d3d11mf -anyadapter` 各 `pass=5 fail=0`，两组的 main 与 high 逐帧 CRC32 与向量相同，计数一项因不开 KMT 设备 `SKIP`；`-d3d11dec -anyadapter` `pass=16 fail=0`，四个计数项 `SKIP`。x86、arm64 未构建；`-dump` 未运行（本次改动不涉及 `D3DKMT` 各组）。对本驱动的判据要在装有本驱动的板上不带 `-adapter` 核对 |
| 2026-11-15 | 电脑 x64（探针构建） | 子流 alpha 加三例（`d9_vp_alpha_product`、`d9_hd_alpha_product`、`d9_hd_alpha_off`）、`vp_alpha` 加 B8G8R8A8 输入的像素 alpha 三个配置之后在电脑上核对：`vdecprobe_test` `RESULT pass=298 fail=0`。在 NVIDIA GeForce RTX 4070 SUPER 上：`-dxvahd -adapter 0` `RESULT pass=10 fail=0 exit=0`，`d9_hd_alpha_product` PASS（最大逐通道偏差 1，该显卡按两者之积混合），`d9_hd_alpha_off` 记 `SKIP`（读到 (65,192,90)，参照按不透明给 (32,200,96)：该显卡在 `Enable` 为假时仍按表面 alpha 混合）；`-d3d9vp -adapter 0` `RESULT pass=8 fail=0 exit=0`，`d9_vp_alpha_product` 的 `INFO` 读到 (65,192,90)、参照给 (82,187,87)（该显卡只用表面 alpha）；`-d3d11e2e -anyadapter` `RESULT pass=7 fail=1 exit=1`，`vp_alpha` 八个配置都相符（含 `pixel-0.5`、`pixel-plane`、`pixel-disabled`），`vp_procamp` FAIL 与此前相同 |
| 2026-11-17 | 电脑 x64、arm64（探针构建） | 半浮点输出两项改用 2.0 版颜色空间（`vp_fp16_out` 输出 `G22`，新加 `vp_fp16_out_g10` 输出 `G10`、参照线性化）之后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`，`vdecprobe_test` `RESULT pass=299 fail=0`（基线 298，新增 `vp-gamma22-linear`）。在 NVIDIA GeForce RTX 4070 SUPER 上 `-d3d11vp -anyadapter` `RESULT pass=17 fail=1 exit=1`：`vp_fp16_out_g10` PASS，`vp_fp16_out` 仍 FAIL（期望 128 得 56、期望 191 得 135，该显卡在 `G22` 输出时仍线性化）。不带 `-anyadapter` 时十六项 `SKIP`，`RESULT pass=0 fail=1 exit=1`。对本驱动的判据要在板上不带 `-anyadapter` 核对 |
| 2026-11-17 | 30.0.1117.2049 | 视频关（`VideoEnable` = 0，适配器键两个开关 1）：`-d3d9caps -expect-video off` 3 项通过，`d9_caps_guids` 写 `GetDecoderDeviceGuids hr=0x80004005 count=0; no decode profile is expected, so a failure and an empty list are both accepted`，`d9_caps_formats`、`d9_caps_config` 跳过并写原因。AV1 关、编码开时不给 `-expect-av1`：`-d3d11caps`、`-d3d11dec`、`-d3d9caps`、`-d3d9dec` 为 15、21、5、11 项通过，`av1:` 一行列出 `node 1 "VDPU381" engine type 2, node 2 "VEPU580" engine type 3` 并推 `off`；三个开关都是 1 时推 `on`，`-d3d11dec` 25 项通过（四项 AV1 在内）。 |
| 2026-11-17 | 30.0.1117.2049 | `-vp9 -load`（段 `vp9-conf-lf-deltas` 352×240，`VideoEnable` = 1）：单进程 20 秒 `TEST load_vp9 PASS`，46336 帧、2317 fps，`fence wait` 15892 ms；两个进程同时 30 秒，各约 1862 fps；四个进程同时 30 秒，各约 1060 fps；各进程都是 `pass=39 fail=0`。驱动的 `video_jobs_inflight vdec0 node 1 max` 单进程为 1，多进程为 2。 |
| 2026-11-18 | 30.0.1118.1755 | 改动前的对照（`-d3d11vp` 二十项的探针，开发板 ARM64，会话 0）：`RESULT pass=19 fail=3 exit=1`。`vp_nv12_h720` 判 `PASS`；`vp_nv12_map_dec_h720`、`vp_nv12_map_dec_h360`、`vp_nv12_map_copy_dec_h720` 判 `FAIL`，Map 回 `RowPitch=1280 DepthPitch=1474560`（1280 × 768 × 1.5）与 `RowPitch=768 DepthPitch=442368`，超差的块中心都在底部（1280×720 时第 628 行起 `want 0,0,0 got 0,154,0`，14400 处里 1920 处超差）。`-d3d11e2e` `pass=7 fail=0`，`-d3d11dec` `pass=6 fail=0`。 |
| 2026-11-18 | 30.0.1118.1901 | 可被 CPU 映射的解码绑定 NV12 改按逻辑高度排布之后：`-d3d11vp` `RESULT pass=22 fail=0 exit=0`，四项新子测试都 `PASS`，Map 回 `RowPitch=1280 DepthPitch=1384448` 与 `RowPitch=768 DepthPitch=417792`。`-d3d11e2e` 8 行、`-d3d11dec` 21 行 `TEST` 的结论与上一行相同。 |
| 2026-11-18 | 30.0.1118.2232 | 两核组不通过（`VideoDec1` = 1）。`-mcore` ARM64 与 x64 都 `RESULT pass=77 fail=12`：逐帧全部 `PASS`，六次运行的 `dispatch` 与 `pair` 都失败（`TEST mcore-1-dispatch FAIL Start +6 Vd1Start +0, expected +3 +3`；`video_mcore dec node 1: node_inflight_max 1, pair_start 0`）。`-mcorefault` `RESULT pass=31 fail=3`：vdec0 一侧 `bad`、`other`、`isolation` 通过；原本要落在 vdec1 的坏帧在 vdec0 上执行（`Vd1Fault +0 Vd1Reset +0`），vdec1 一侧的隔离没有测到；两次恢复运行的分派与成对两项失败。原因：每帧约 0.1 ms，下一次提交之前前一帧已完成，两个核都空闲时分派取 vdec0；探针要改为每次运行先连续提交一个上下文的全部帧。`VideoDec1` 不设时整组 `TEST mcore SKIP Vd1Node is 0`，满足。 |
| 2026-11-19 | 电脑 x64、arm64（探针构建） | `-d3d11mf` 与 `-d3d9mf` 各加 MPEG-2 一项（系统的 MPEG-2 解码器经设备管理器解内置码流，同一解码器的软件实例作参照，逐帧 PSNR 加 `LegDone`/`LegFail` 计数）之后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0`（`vdecprobe_test` `RESULT pass=330 fail=0`，基线 326，新增 PSNR 三条与内置码流完整性一条）、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`。电脑枚举到 `Microsoft MPEG Video Decoder MFT`，但激活失败：这台 Windows 没有装 MPEG-2 解码许可，`ActivateObject` 报 `0xc004f011`（软件授权的 `SL_E_LICENSE_FILE_NOT_INSTALLED`），`-d3d11mf -anyadapter` 因此 `mf_mpeg2` 记 `SKIP`、`RESULT pass=5 fail=0` 与基线相同；不带 `-anyadapter` 时各项逐条 `SKIP`（`pass=0 fail=1`）；`-expect-h264 off` 时 MPEG-2 项仍正常运行（H.264 各项不受影响）。`-d3d9mf` 各次运行的 `RESULT` 与基线相同（这台电脑的 D3D9 组到 `d9_adapter` 为止）。解码与 PSNR 的判据（10 帧输出、样本带设备一侧对象、PSNR ≥ 40 dB、`LegDone` 增加）要在装有本驱动、`VideoLegacy` = 1 的板上不带 `-anyadapter` 核对 |
| 2026-11-20 | 电脑 x64、arm64（探针构建） | `-d3d11vp` 加十三项、`-d3d9vp` 与 `-dxvahd` 各加两项（期望路径登记在 `k_vprRoute`，画前后各读一次 Escape 0xE08 的 RGA3 提交计数）之后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`，`vdecprobe_test` `RESULT pass=461 fail=0`。在 NVIDIA GeForce RTX 4070 SUPER 上：`-d3d9vp -adapter 0` `RESULT pass=10 fail=0 exit=0`，`-dxvahd -adapter 0` `pass=12 fail=0 exit=0`（四项新用例都 PASS，别家显卡上不核路径，写一行 `the adapter is not this driver's: the paths are not checked`）；`-d3d11vp -anyadapter` `RESULT pass=30 fail=5 exit=1`：原有的 `vp_fp16_out` 仍 FAIL，另四项新用例 FAIL——`vp_rga_nv12_bgra_709_down`（256×256 NV12 缩到 128×128）与 `vp_rga_two_layer` 在视频缩放与叠层路径上按亮度坐标取输入 NV12 的色度，`vp_rga_nv12_nv12_scale` 的色度 Cb、Cr 逐点相同而亮度越出有限范围 16～235（输出成了全幅范围的 2、246 等），`vp_rga_rot90_hflip` 的镜像做在旋转之前（原文的次序是旋转、镜像、源裁剪）；四项都是该显卡自身的偏差。这四项的判据要在板上不带 `-anyadapter` 核对 |
| 2026-11-20 | 电脑 x64、x86、arm64（探针构建） | 旧格式 MPEG 一包（`-mpeg2`、`-mpeg1`、`-mpeg4`、`-d3d11legacy`、`-d3d9mpeg2` 与 `-dump` 的 MPEG 部分）接入后在电脑上核对：三架构 `BUILD-TESTS PASS … warnings=0`（x64 含 `vdecprobe_test`），`vdecprobe_test` `RESULT pass=455 fail=0`（基线 441，新增十四项宿主一侧与判定的单测），`-dump` `RESULT pass=213 fail=0`，MPEG 以外的输出与基线逐行相同。NVIDIA GeForce RTX 4070 SUPER 上 `-d3d11legacy -anyadapter` `RESULT pass=6 fail=0`、`-d3d9mpeg2 -adapter 0` `RESULT pass=4 fail=0`（各项读数见"电脑上的运行"）：`matrixbench` 十帧与 ffmpeg 经 `-hwaccel d3d11va` 在同一块显卡上解出的逐字节相同；`demo.m4v` 按 VOL 原值交分辨率 5 时该显卡整帧不出图（输出全是 16），按 VOP 头的实际位数交 16385 后四帧都在容差之内。`-mpeg2 -mpeg1 -mpeg4` 在电脑上判 `adapter` FAIL（`pass=0 fail=1`）。五组对本驱动的判据要在装有本驱动、VDPU121 有节点的板上核对 |
| 2026-11-21 | 电脑 x64（探针构建） | RGA3 分流的探针改动、旧格式 MPEG 一包与 VP8、JPEG 一包合在一起之后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0`，`vdecprobe_test` `RESULT pass=486 fail=0`（基线 441，RGA3 分流加 20、MPEG 加 14、VP8 与 JPEG 加 11），`-dump` `RESULT pass=396 fail=0`（与只有 MPEG 一包时相比只多 VP8、JPEG 的各行，与只有 VP8、JPEG 一包时相比只多 MPEG 部分）。NVIDIA GeForce RTX 4070 SUPER 上：`-d3d11vp -anyadapter` `RESULT pass=30 fail=5`，与 RGA3 分流单独时相同；`-d3d11legacy -anyadapter` 两半共 34 行 `TEST`，`RESULT pass=9 fail=0`（MPEG 一半 6 项、VP8 一半 3 项）；`-d3d9mpeg2 -adapter 0` `RESULT pass=4 fail=0`；`-d3d11caps -d3d11legacy -d3d11jpeg -d3d11mfjpeg -anyadapter` `RESULT pass=26 fail=0`（比只有 VP8、JPEG 一包时多 MPEG 一半的 6 项） |
| 2026-11-24 | 电脑 x64、arm64、x86（探针构建） | IEP2 三组（`-iep2`、`-iep2reject`、`-iep2fault`）加进探针之后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`、x86 `BUILD-TESTS PASS arch=x86 programs=1 warnings=0`；`vdecprobe_test` `RESULT pass=510 fail=0`（RGA3 之后加 IEP2 的八项）。电脑上五个适配器都不回答 `QKGR`：`-iep2 -iep2reject -iep2fault` 三组各一行 `SKIP`、`RESULT pass=0 fail=0 skip=3 exit=0`，单独给一个开关时 `skip=1`，与 `-rga3` 或 `-reject` 同时给出按用法错误处理（退出码 64）。三组的作业、结果读回与页错误判据只能在装有本驱动、`IEP2` 有节点的板上核对；`-iep2` 的 edge 项与 `-iep2fault` 的页错误读数也在板上记 |
| 2026-11-21 | 电脑 x64、arm64（探针构建） | 多路半透明叠层改为对全部可见层核对块中心（`VprMultiLayerCenter`）、`vp_rga_two_layer` 第 1 路目标矩形对齐到 `(36,36)-(164,164)` 后在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0`，`vdecprobe_test` `RESULT pass=487 fail=0`（新增 `vp-two-layer-center`）。NVIDIA GeForce RTX 4070 SUPER 上 `-d3d11vp -anyadapter` `RESULT pass=31 fail=4 exit=1`，`vp_rga_two_layer` 为 `PASS`（832 处块中心全部在容差 2 以内）；`-d3d11e2e -anyadapter` `RESULT pass=7 fail=1 exit=1`，`vp_alpha` 与 `vp_multi_stream` 均为 `PASS` |
| 2026-11-22 | 30.0.1122.648 | `VideoLegacy` = 1，内置 `matrixbench` 码流去掉 MPEG-1 系统层的 71 个 `0x0F` 包头字节之后的 `-mpeg2`：满足。`RESULT pass=44 fail=0 exit=0` |
| 2026-11-22 | 30.0.1122.648 | 同一码流的 `-d3d11legacy`：满足。`RESULT pass=34 fail=0 exit=0`，`TEST d11_mpeg2-matrixbench PASS` |
| 2026-11-22 | 30.0.1122.648 | 同一码流的 `-d3d9mpeg2`：满足。arm64、x64、x86 都是 `RESULT pass=5 fail=0 exit=0` |
| 2026-11-24 | 30.0.1124.1226 | IEP2 三组（`VideoEnable` = 1、`VideoIep` = 1）：`-iep2` `RESULT pass=3 fail=0`，`i1o1t`、`bypass`、`edge` 都 `PASS`，每个作业 `INT_STS 0x00000001`，没有超时与页错误；`-iep2reject` `RESULT pass=4 fail=0`（`drop-17c`、`reset-bit21`、`fmt-0x601`、`iova-resv`），内核只写出 `entry.cfg_regs` 与预留区地址两行拒绝，`entry.config0_reset` 与格式号两种没有拒绝行，不满足；`-iep2fault` `RESULT pass=0 fail=1`：探针在映射任何块之前核实地址，`0xE02` 读到 `root 0 levels 0`，判"无法核实未映射"而没有提交作业，页错误路径没有测到；之后 `-iep2` 仍 `PASS`。 |
| 2026-11-24 | 电脑 x64、arm64（探针构建） | `-iep2fault` 改为先建好六块再找未映射地址，找地址合成一份公共函数（`VpUnmappedScan`，判不了的地址不选、接着试下一个）：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0 machine=X64`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64`；`vdecprobe_test` `RESULT pass=519 fail=0 exit=0`（加找地址的九项）。电脑上 `-iep2fault` 一行 `SKIP iep2fault: no adapter of this driver was found (install the driver package)`、`RESULT pass=0 fail=0 skip=1 exit=0`。页错误路径（`IepFault`、`IepReset` 各加 1、之后 `i1o1t` `PASS`）只能在板上核对 |
| 2026-11-25 | 30.0.1125.1200 | `-iep2reject` 四项 `PASS`。`-iep2fault`（IEP2 第一次页错误后的复位与恢复）未运行：需要有人在场 |
| 2026-11-29 | 电脑 x64、x86（探针构建） | `caps_protect` 与 `d9_caps_protect` 在电脑上核对：x64 `BUILD-TESTS PASS arch=x64 programs=2 warnings=0 machine=X64`、arm64 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64`、x86 `BUILD-TESTS PASS arch=x86 programs=1 warnings=0 machine=X86`，`vdecprobe_test` `RESULT pass=520 fail=0 exit=0`。NVIDIA GeForce RTX 4070 SUPER 上 `-d3d11caps -anyadapter` `RESULT pass=10 fail=0 exit=0`，`caps_protect` 记 `SKIP` 写 `step 2: CreateAuthenticatedChannel DRIVER_HARDWARE answered hr=0x00000000`（该显卡的硬件通道与 `HW_PROTECTED` 纹理都建得出来，读数在五行 `INFO` 里）；`-d3d9caps` 不带 `-adapter` 时 `RESULT pass=0 fail=1 exit=1`，`d9_caps_protect` 随 `d9_adapter` 记 `SKIP`；`-d3d9caps -adapter 0` 在这块显卡上 `RESULT pass=5 fail=0 exit=0`，`d9_caps_protect` `PASS`（能力查询回零能力与 `GUID_NULL`，驱动一侧的两种认证通道与加密会话都失败，`D3DAUTHENTICATEDCHANNEL_D3D9` 型通道建成）。两项对本驱动的判据要在装有本驱动的板上不带 `-anyadapter`、不带 `-adapter` 核对 |
| 2026-12-05 | 30.0.1205.146 | `-enginetdr`（切片 `VID-ENG-RST:enginetdr`）`RESULT pass=7 fail=0 exit=0`；`-pcm -h264 -frame-gap 150`（切片 `VID-TEST-VDEC:frame-gap`）`RESULT pass=23 fail=0 exit=0`，两组各有一行 `each frame after the first is submitted 150 ms after the previous one completed`，内核日志没有错误行 |

开发板上的记录（驱动包一栏写版本号的行）中，前四行是改动前的读数。改动后每次提交都带一块 64 KiB 的命令缓冲，0 字节的提交只用于核对"不下发"；映射的 `STATUS_PENDING` 按成功处理，提交之前等分页栅栏；非空提交等本次的监视栅栏到点后再读计数。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-VDEC:frame-gap`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/vdecprobe/`、`!gpu-win:mesa/tests/vdecprobe/vdecprobe_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vdecprobe,vdecprobe_test,vdecvecgen -Src {mesa-src}` | `^BUILD-TESTS PASS arch=x64 programs=3 warnings=0 ` |
| `build-arm64` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch arm64 -Only vdecprobe -Src {mesa-src}` | `^BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 ` |
| `dump` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vdecprobe -Src {mesa-src} && mesa\tests\out\x64\vdecprobe.exe -dump` | `^RESULT pass=[1-9][0-9]* fail=0 exit=0$` |
| `frame-gap` | 切片 | `VID-TEST-VDEC:frame-gap` | — |
| `rga3reject` | 切片 | `VID-TEST-VDEC:rga3reject` | — |

- `code` 写 [README.md](README.md)"代码位置"表里的整个探针目录：`vdecprobe.c` 与各格式、各组的头文件、生成的向量头和向量生成器 `vdecvecgen`，探针是一个编译单元，任何一个头改动都会改变上板的程序。主机单测 `vdecprobe_test.c` 不写进来：它只在本机的 `unit` 一项里运行。目录里的 `vdecprobe_conf.h`、`vdecprobe_webm.h`、`vdecprobe_av1.h`、`vdecvecgen_vp9.h` 同时写在[一致性码流测试](../conformance/testing.md)（`VID-TEST-CONF`）的表里，`vdecvecgen.c`、`vdecprobe_gen.h` 同时写在[应用验证](../apps/testing.md)（`VID-TEST-APPS`）的表里，改它们时几个模块的读数一并变旧。编进同一个程序的寄存器库（mesa 树的 `src/rockchip/vcodec/`）与构建脚本 `mesa/tests/build-tests.ps1` 归别的模块，不写进来。
- `unit` 编 x64 的 `vdecprobe`、`vdecprobe_test` 与 `vdecvecgen`，构建脚本编完立即运行 `vdecprobe_test`（"单元测试"一节），失败即构建失败；`build-arm64` 核对开发板用的 ARM64 产物 0 警告；`dump` 在本机运行 `vdecprobe -dump`（"电脑上的运行"一节的第一条），不建设备、不提交，逐帧经寄存器库出表。三项都要 `-Src` 的 mesa 树，未在本机实跑；末行取 `build-tests.ps1` 的 `BUILD-TESTS PASS arch=<arch> programs=<n> warnings=0 machine=<ARCH>` 与本文件记的 `RESULT pass=396 fail=0 exit=0`，`dump` 的通过一格不写死项数。
- `frame-gap` 判 `-pcm -h264 -frame-gap 150`：每两帧之间等 150 ms，核对探针按间隔提交、逐帧判定与不带间隔时相同；离屏、没有可见画面、不需要有人在场。"开发板测试"一节的其余各步在本目录的判据文件里没有切片；`-enginetdr` 一组由 `VID-ENG-RST:enginetdr` 运行，本表不重复。
- `rga3reject` 在缺省状态（`VideoRga` 不设或为 1，按需上电；`HwSch` 取缺省）下运行 `vdecprobe.exe -rga3reject`：末行 `fail=0`、`exit=0`；`drop-1bc`、`rsvd-1bc`、`fmt-0x501`、`unit-6` 四项 `PASS`，`iova-resv` 为 `PASS`，本进程没有内核预留区时按上文"`-rga3reject`"一节记 `SKIP`；探针按每张坏表核对 `Reject` 的合计增量为 1，五张合计即 `Rg0Reject` 与 `Rg1Reject` 的合计增量 5。同一步的内核日志里两个字段名各有一行条目级拒绝行（`… entry <i> reg 0x<r> entry.cmd_regs, value 0x<v>` 与 `… entry.reserved_1bc, value 0x<v>`，`W` 级），日志没有 `E` 级的行、页错误与超时恢复。离屏、没有可见画面、不需要有人在场。
