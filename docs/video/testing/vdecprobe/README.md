---
id: VID-TEST-VDEC
title: 解码探针
paths:
  - mesa/tests/vdecprobe/vdecprobe.c
  - mesa/tests/vdecprobe/vdecprobe_judge.h
  - mesa/tests/vdecprobe/vdecprobe_kmt.h
  - mesa/tests/vdecprobe/vdecprobe_dump.h
  - mesa/tests/vdecprobe/vdecprobe_fault.h
  - mesa/tests/vdecprobe/vdecprobe_filedec.h
  - mesa/tests/vdecprobe/vdecprobe_gen.h
  - mesa/tests/vdecprobe/vdecprobe_h264.h
  - mesa/tests/vdecprobe/vdecprobe_dec.h
  - mesa/tests/vdecprobe/vdecprobe_vectors.h
  - mesa/tests/vdecprobe/vdecvecgen.c
  - mesa/tests/vdecprobe/vdecprobe_vp9.h
  - mesa/tests/vdecprobe/vdecprobe_vp9_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_vp9dec.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_vp9.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_hevc.h
  - mesa/tests/vdecprobe/vdecprobe_hevc_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_hevc.h
  - mesa/tests/vdecprobe/vdecprobe_hevcdpb.h
  - mesa/tests/vdecprobe/vdecprobe_hevcdec.h
  - mesa/tests/vdecprobe/vdecprobe_av1.h
  - mesa/tests/vdecprobe/vdecprobe_av1_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_av1dec.h
  - mesa/tests/vdecprobe/vdecprobe_vlunit.h
  - mesa/tests/vdecprobe/vdecprobe_vp8.h
  - mesa/tests/vdecprobe/vdecprobe_test.c
  - mesa/tests/vdecprobe/vdecprobe_test_priv.h
  - mesa/tests/vdecprobe/vdecprobe_test_conf_priv.h
  - mesa/tests/vdecprobe/vdecprobe_test_h264.c
  - mesa/tests/vdecprobe/vdecprobe_test_h264dpb.c
  - mesa/tests/vdecprobe/vdecprobe_test_hevc.c
  - mesa/tests/vdecprobe/vdecprobe_test_probe.c
  - mesa/tests/vdecprobe/vdecprobe_test_vpp.c
  - mesa/tests/vdecprobe/vdecprobe_test_vp9.c
  - mesa/tests/vdecprobe/vdecprobe_test_av1hdr.c
  - mesa/tests/vdecprobe/vdecprobe_test_av1.c
  - mesa/tests/vdecprobe/vdecprobe_test_conf.c
  - mesa/tests/vdecprobe/vdecprobe_test_confseq.c
  - mesa/tests/vdecprobe/vdecprobe_test_confbuild.c
  - mesa/tests/vdecprobe/vdecprobe_test_legacy.c
  - mesa/tests/vdecprobe/vdecprobe_vp8_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_jpeg.h
  - mesa/tests/vdecprobe/vdecprobe_jpeg_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_vp8.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg_d3d.h
  - mesa/tests/vdecprobe/vdecprobe_jpegd3d.h
  - mesa/tests/vdecprobe/vdecprobe_mfjpeg.h
  - mesa/tests/vdecprobe/vdecprobe_mf.h
  - mesa/tests/vdecprobe/vdecprobe_conffile.h
  - mesa/tests/vdecprobe/vdecprobe_confbuild.h
  - mesa/tests/vdecprobe/vdecprobe_confscan.h
  - mesa/tests/vdecprobe/vdecprobe_confrun.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_conf.h
  - mesa/tests/vdecprobe/vdecprobe_mcore.h
  - mesa/tests/common/adapterpick.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_av1.h
  - mesa/tests/vdecprobe/vdecprobe_vp.h
  - mesa/tests/vdecprobe/vdecprobe_d3d9.h
  - mesa/tests/vdecprobe/vdecprobe_d3d9vp.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg2.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg4.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg2_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg4_vectors.h
  - mesa/tests/vdecprobe/vdecprobe_mpeg2es.h
  - mesa/tests/vdecprobe/vdecprobe_mpegdec.h
  - mesa/tests/build-tests.ps1
---
# 解码探针

vdecprobe：按 LUID 找本驱动适配器，在节点 1、节点 2 或 VDPU121 的节点提交寄存器写表，用驱动日志、作业计数与读回的内容判定提交结果。

本目录写视频解码探针 vdecprobe。它有两套入口：视频单元用户态验证的主力，不经 D3D 运行时，直接经 `D3DKMT*` 找适配器、建设备、在节点 1（`DXGK_ENGINE_TYPE_VIDEO_DECODE`，VDPU381）或节点 2（VDPU981，AV1）建视频上下文，提交寄存器写表，再判定这一次提交发生了什么；另一套是 D3D11/MF 五组与 D3D9 五组，经 D3D11 运行时向设备查询视频能力（`-d3d11caps`）、经 D3D11 视频接口交 DXVA 解码（`-d3d11dec`）、经系统 MF 的 H.264 解码器用本设备解码（`-d3d11mf`）、经 D3D11 视频处理器做色彩转换、缩放、旋转、镜像与多格式输入输出（`-d3d11vp`）、经解码端到端与其余视频处理项（`-d3d11e2e`），以及经 D3D9 运行时查询 DXVA2 的解码能力（`-d3d9caps`）、交 DXVA2 解码（`-d3d9dec`）、经系统 MF 的 H.264 解码器用本 D3D9 设备解码（`-d3d9mf`）、经 D3D9 运行时的 DXVA2 视频处理（`-d3d9vp`）与 DXVA-HD（`-dxvahd`）做色彩转换与缩放，另有旧格式（MPEG-1/2、MPEG-4 Part 2）经 D3D11 解码的 `-d3d11legacy` 与经 DXVA2 解码的四组（`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4` 与 VP8 的 `-d3d9vp8`）。旧格式在 VDPU121 的节点上直接提交的三组是 `-mpeg2`、`-mpeg1`、`-mpeg4`。程序不开窗口，屏幕上不绘制任何内容。

## 职责

- 按 LUID 选本驱动的渲染适配器（缺省自动选回答 `QKGR` 标识块的那个）。
- 建设备，在节点 1 建视频上下文（`RKG_VID_CTX_PRIV`），每次提交带一张 `RKG_VID_SUB_PRIV` 写表。
- `-reject`：每条拒绝规则提交一张只违反该规则的写表，判据是提交返回成功、驱动日志写出该条原因。
- `-empty`：提交空写表与只写内核自管寄存器的写表，判据是提交返回成功、日志说走的是按序完成那一档、之后还能再提交一次、并且单元没有停在"等复位"。
- `-pcm`：解码内置的 I_PCM 关键帧与全跳过 P 帧，两种尺寸（176x144、1920x1080），期望输出逐字节已知。
- `-h264`：解码内置的 Media Foundation 向量（Baseline、Main、High 与带一个 B 帧的 Main），逐帧比 CRC32。
- `-h264conf <目录>`：一致性集里寄存器库接住的两类四段——单色 `HPCAMOLQ_BRCM_B`、`HPCVMOLQ_BRCM_B`
  （CIF 352×288、100 帧、`chroma_format_idc` 为 0）与 10 位 4:2:0 `FREH10-1`、`FREH10-2`（1920×1088，
  `bit_depth_minus8` 为 2）。码流不内置（单色两段各 1.8 MB 上下、10 位的一段近 100 MB），由参数给出磁盘上的
  目录：先按段名找四个子目录里的那一份，找不到再认 JVT 的 zip 解出来的平铺文件名。每段走 `-h264 -file` 的
  同一条解码路径，写一行 `TEST h264conf-<段名>`：解完是 PASS（帧数写在前一行 `INFO`），寄存器库按能力之外
  拒绝时是 SKIP 并照抄库里的原因（4:2:2、4:4:4、10 位的单色、FMO 四类），其余是 FAIL。单色的输出是 YUV400
  （单元只写亮度，摘要只算亮度），10 位按 RK 紧凑 10 位核行距与摘要。单独运行。
- `-vp9`：解码内置的 libvpx 一致性码流三段（profile 0 两段、profile 2 一段），一帧一交；显示帧逐帧比 CRC32，隐藏帧不比输出，`show_existing_frame` 的帧不提交。
- `-hevc`：解码本机两家硬件 HEVC 编码器出的三段向量（Main 320×240、Main 1280×720、Main10 320×240），一帧一交；每帧比 CRC32（10 位先把紧凑 10 位拆成 P010 的排法再算）。
- `-av1`：解码 libaom 的八段 AV1 向量（8 位与 10 位、关键帧与帧间帧、CDF 更新、运动矢量投影、胶片颗粒、intra-only 与 intrabc），一帧一交；提交落在节点 2 的视频上下文上，显示帧逐帧比 MD5（10 位按 P010 读、右移 6 位再算），`show_existing_frame` 的帧不提交、按所指表面的输出 MD5 判，隐藏帧不比输出。`-file <ivf> -md5 <md5>` 改用磁盘上的一份 IVF 与逐显示帧的 MD5 文本。
- `-av1fault`：两项，`av1_fault_badaddr` 把后处理器输出的亮度地址换成一个没有映射的地址，期望该帧判页错误或总线错误（swreg1 bit13）、AV1 复位、进程正常；`av1_fault_hwtimeout` 把超时阈值写 1，期望该帧判失败或超时。每项之后重建设备与节点 2 的上下文，再解这一段的第一帧判通过。`-av1fault` 不在缺省组里。
- `-vp8`：内置的自制码流 `vp8-own-001`～`018`（`vdecprobe_vp8_gen.py` 把脚本算出的图样交本机 ffmpeg 的 libvpx 编出，每段 10 帧、008 两帧，共 172 帧），探针自带的 VP8 Host 解析（帧头与跨帧概率、分段、环路滤波与三个参考的维护）造 `DXVA_PicParams_VP8` 与片控制，经寄存器库出写表，提交到 VDPU121 节点（节点序取 `0xE08` 的 `LegNode`，在该节点上另建视频上下文）；显示帧把原生缓冲按 I420 三个平面算 MD5，与同一脚本按 libvpx 的口径算出的逐显示帧摘要比（018 第 5 帧的 `show_frame` 为 0，只交不比）。另核 Host 帧头走读与寄存器库的走读相同。需要 `Parameters\VideoLegacy=1`；不在缺省组里。
- `-jpeg`：十张自制的 JPEG（4:2:0、4:2:2、4:4:4、灰度、带重启间隔、码流不带霍夫曼表、Cr 与 Cb 表号不同）与运行时拼出的 4096×4096 一张，探针自带的标记走读造 `DXVA_PicParams_MJPEG`、`DXVA_QMatrix_MJPEG`、`DXVA_HuffmanTable_MJPEG`，经寄存器库出写表，提交到 RKJPEGD 节点（节点序取 `JpgNode`）；读回 NV12，与 WIC 在 CPU 上解出的平面 YCbCr 比 PSNR，亮度与色度都不低于 40 dB；灰度图另核色度全为 `0x80`。需要 `Parameters\VideoJpeg=1`；不在缺省组里。
- `-jpegreject`：四张硬件不支持的 JPEG（算术编码、12 位、渐进、截断）经同一份 Host 走读交寄存器库，库应拒绝且原因码与期望相同。不建设备，电脑上也能运行；不在缺省组里。
- `-fault`：制造一个没有映射的输出地址造成的页错误、同一原因再来一次，以及 reg32 写 1 的硬件超时；每一项之后重建设备与上下文（或等复位），再解一帧 176×144 I_PCM 判通过。`-fault` 不在缺省组里。它仍用于 `VID-TEST-APPS:regress`：当前驱动的提交核对按原因码 12 拒收那个地址（单元不读那一页），reg32 的下限让那一帧正常做完，两条路径都不发 `VideoJobFailed`。
- `-etwfault`：两条**过全部入口检查、直达 VDPU381** 的真实故障，用来让 `VideoMmuFault`、`VideoJobFailed(timeout)` 与 `VideoEngineReset` 由硬件自己产生。用例 A（`etwfault_pageshort`）：176×144 I_PCM 的亮度基底指到一段只有一页驻留的地址（紧邻的下一页没有映射，`ColmvGpu` 保持原有效地址），先以 `0xE02` 核过两页，单元写完第一页即写穿，IOMMU 报真实的写页错，驱动写 `page fault … write` 行并复位引擎（page fault）。用例 B（`etwfault_slicetype`）：从 `main` 段第 0 帧（320×240 单片 CABAC IDR，298 字节）的 `00 00 01 65` 后面把 `0x88` 改成 `0x8B`（`slice_type` 10，没有定义），片表与其余字节不动，reg32 传 1 由驱动抬到 1.0 s 下限；单元看门狗在 1.0 s 置 `0x380` 的 bit5，驱动写 `failed (timeout)` 并复位（decoder error）。两项之后各重建设备与上下文、再解一帧 176×144 I_PCM 逐字节比对。`-etwfault` 单独运行、与 `-fault` 互斥，不在缺省组里。
- `-mcore`：节点 1 的两个解码引擎（vdec0、vdec1）的分派与并发。先读一次 `VIDEO_STATE` 做前置判定：版本不到 6 或长度不到 392 字节、或 `Vd1Node` 为 0 时整组 `SKIP` 并写原因，`Vd1Node` 与 `VdecNode` 不同时整组 `FAIL`。之后按 A 的适配器 LUID 再打开一台设备（B），两台设备各建一个节点 1 的视频上下文、命令缓冲与本次运行那一份解码缓冲，只经 A 读日志与 `VIDEO_STATE`。依次做六次运行：H.264 的 `main`+`high` 两次（次序 `AB`、`BA`）、`baseline`+`main-b` 一次（`AB`）、HEVC 的 `hevc-main-320x240`+`hevc-main-1280x720` 两次（`AB`、`BA`）、`hevc-main10-320x240`+`hevc-main-320x240` 一次（`AB`）。每一轮按次序给两个上下文各提交下一帧，再按同一次序各等这一帧并比 CRC32；每次运行前后读 `VIDEO_STATE`，判错误计数的增量、`Start`/`Vd1Start` 的启动数（应与次序给出的分派相同）与 `DecMcPairStart`（两个引擎同时执行的启动次数）。需要 `Parameters\VideoDec1=1` 与管理员（`0x801`）；不在缺省组里。
- `-mcorefault`：节点 1 两个解码引擎的故障隔离与复位。前置判定同 `-mcore`。两次故障运行都用 A = `main`、B = `high`（各 3 帧），A 的第 2 帧（帧号 1）的输出地址（当前表面的亮度与 colmv 地址）换成一个没有映射的地址：次序 `AB` 时这一帧在 vdec0 上执行，次序 `BA` 时在 vdec1 上执行。坏帧按故障收尾（栅栏到点、驱动写出带本进程号的页错误行），之后 A 不再提交，B 的余下帧仍然提交并通过、B 的设备没有被置为出错（提交不回 `0xC01E0200`）；`Vd1Fault`、`Vd1Reset` 在坏帧于 vdec1 时各加一、在 vdec0 时不变，日志里的复位行只出现在执行坏帧的引擎上。每次故障运行之后等那个引擎的复位完成一行、重建 A 的设备（B 不重建），再按 `-mcore` 的运行 1（`main`+`high`、次序 `AB`）解一次并判 `errors`、`dispatch`、`pair` 三项。需要 `Parameters\VideoDec1=1`、`HwSch` = 0 与管理员（`0x801`）；不在缺省组里。
- `-mpeg2`、`-mpeg1`、`-mpeg4`：MPEG-1/2 与 MPEG-4 Part 2 在 VDPU121 节点上的直接提交。组开始时按节点元数据的名字 `VDPU121`（引擎类型 `VIDEO_DECODE`）找节点序，在那个节点上另建一个视频上下文（`RKG_VID_CTX_PRIV.Unit` = 4），组结束时换回节点 1 的上下文；没有这个节点时每次运行一行 `SKIP` 并写节点元数据列出的节点。探针自带 DXVA 的宿主一侧：逐幅解析内置基本流的序列、GOP、图像头与扩展（MPEG-4 是 VOS、VOL、GOV 与 VOP 头），填 `DXVA_PictureParameters`、`DXVA_QmatrixData`、`DXVA_SliceInfo`（MPEG-4 是 `DXVA_PicParams_MPEG4_PART2`），交寄存器库出写表、提交、等栅栏，读回原生缓冲（行距 = 宏块宽 × 16、色度紧接亮度）与 ffmpeg 的参照比。`-mpeg2` 四次运行（`mpeg2-matrixbench`、`mpeg2-sony-ct3`、`mpeg2-field` 与按 `MPEG2and1_VLD` 模式解的 `mpeg2-matrixbench-both`），`-mpeg1` 三次（`mpeg1-zelda`、`mpeg1-japad`、`mpeg1-zelda-both`），`-mpeg4` 两次（`mpeg4-demo` 带视频包、`mpeg4-packed` 带 B-VOP 与不编码的 VOP）。每幅图像（MPEG-4 每个编码的 VOP）一行 `TEST <运行>-<序号>`：提交成功、栅栏到点、`0xE08` 的 VDPU121 一段不报失败与超时且 `LegLast` 有完成位、没有错误位，护栏页不变；完成一帧的图像另判输出与参照的块样本和在逐样本容差 2 之内（CRC32 相同另记逐位相同）。需要 `Parameters\VideoEnable=1`、`Parameters\VideoLegacy=1` 与管理员；不在缺省组里。
- `-dump`：不访问 GPU，用固定的假地址把每帧的 DXVA 结构与写表打印出来；`-dump -c <文件>` 把同样的内容写成 C 数组（H.264 写进给的文件，VP9、HEVC 与 AV1 写进同目录的 `vcodec_vp9_vectors_data.h`、`vcodec_hevc_vectors_data.h` 与 `vcodec_av1_vectors_data.h`）。MPEG-1/2 与 MPEG-4 Part 2 的九次运行每幅图像打印宿主一侧的要点与写表，不写 C 数组。VP8 的 172 帧与 JPEG 的十一张除一行摘要（帧头读数或图像读数、写表条数与 CRC32；VP8 的摘要另有地址条数）之外，再逐帧逐张写一行 `entries=`/`addresses=` 与逐条 `entry`（`reg`、`flags`、`value`，行形同 MPEG 部分，JPEG 的帧号恒为 0），`-c` 不为它们写数据文件。
- `-mem`：只与 `-dump` 同给（可另加 `-c`）：同一次运行另写每段的块图（`DUMPMAP`）与每个提交帧的私有表（`DUMPMEM`）。
- `-file <码流>` 与 `-h264`、`-hevc`、`-vp9`、`-av1`、`-vp8`、`-jpeg` 之一：读磁盘上的码流代替内置向量。`-scan` 与两者一起用：建段后逐帧过寄存器库，每份码流写一行 `CONF-SCAN`，不建设备、不提交作业。各格式的 `-file` 都走解码：H.264、HEVC 解 Annex B，VP9 解 WebM 或 VP90 的 IVF，AV1 解 AV01 的 IVF，VP8 解 VP80 的 IVF，JPEG 读一份以 `FF D8` 起头的文件、一个文件一段一帧；`-md5`、`-md5all` 可缺，两者都缺时结论记 decoded。`-scan` 是可选的扫描方式：不建设备、逐帧过寄存器库，写一行 `CONF-SCAN`。用法、`CONF` 与 `CONF-SCAN` 两种行、结果分类见[一致性码流测试的接口](../conformance/reference.md)，本机的扫描读数（JVT 全组 205 段与另三种格式）见[一致性码流测试的测试](../conformance/testing.md)；`-h264 -file` 的输出次序、丢弃与不存在帧按 H.264 附录 C.4，与 `-scan` 共用 `VcfH264Prepare`、`VcfH264PickSurface` 与建段时的次序表，新写的原因行与 `INFO` 行见[接口](../conformance/reference.md)。
- `-via d3d11`：与 `-file` 和 `-h264`、`-hevc`、`-vp9`、`-av1` 之一同给，经 D3D11 视频解码接口（不走直通提交）解这一段码流，写一行与直通方式同形的 `CONF`；缺省用本驱动的适配器，`-anyadapter [-Luid <高>:<低>]` 用别的显卡核对探针本身。可另给 `-md5`、`-md5all`、`-obu`、`-save`，不与其他组、直通方式的开关、`-adapter` 与 `-expect-*` 同给。用法、互斥表、`INFO` 行与原因见[一致性码流测试的接口](../conformance/reference.md)的「`-via d3d11` 的用法」，帧循环与后端见[设计](../conformance/design.md)的「后端与共用的帧循环」。
- `-save <目录>`：输出比对失败的帧按裁剪后的尺寸写成文件（NV12；VP9 与 HEVC 的 10 位写成 P010 排法的字节，AV1 的 10 位输出本身就是 P010）。
- `-d3d11caps`：经 D3D11 运行时向设备查询视频能力的十七项（`caps_device`、`caps_profiles`、`caps_format`、`caps_format_hevc`、`caps_format_vp9p2`、`caps_config`、`caps_config_vp9`、`caps_config_hevc`、`caps_av1`、`caps_jpeg`、`caps_limits`、`caps_decoder_caps`、`caps_vp`、`caps_crypto`、`caps_protect`、`caps_formats`），只判读返回值、不建窗口、不绘制。只在显式给出时运行，不进缺省组。`caps_protect` 判内容保护的五个入口：密钥交换类型查询失败、驱动一侧的两种认证通道无法创建、带加密类型的 `ID3D11VideoDevice1::GetVideoDecoderCaps` 回答 `D3D11_VIDEO_DECODER_CAPS_UNSUPPORTED` 而不带时能回答出来、带 `D3D11_RESOURCE_MISC_HW_PROTECTED` 的纹理无法创建而不带时建得成；`D3D11_AUTHENTICATED_CHANNEL_D3D11` 型通道由运行时自己实现，只记录不判。`-anyadapter` 改用系统缺省的硬件适配器核对探针本身（另给 `-Luid <高>:<低>` 时用这个 LUID 的适配器），不带时只认本驱动的适配器（没有时 `adapter` 判 FAIL 并写原因）；`-expect-h264 on|off` 指明是否期望 profile 表里出现 H.264，取 `off` 时 `caps_config`、`caps_limits`、`caps_decoder_caps` 三项打 `SKIP`；`-expect-hevc on|off` 指明是否期望出现 HEVC Main 与 Main10（缺省 `on`），取 `off` 时 `caps_config_hevc` 打 `SKIP`、`caps_format_hevc` 期望六次查询都返回失败的 `hr`。不带 `-anyadapter` 时 `caps_profiles` 还要求报出 VP9 profile 0 与 profile 2（VP9 没有专利开关）、不报这几个以外的 profile；HEVC Main 只收 NV12、Main10 与 VP9 profile 2 只收 P010；HEVC 每项配置 `ConfigBitstreamRaw` = 1；P010 与 NV12 有 `DECODER_OUTPUT`。只对本驱动成立的取值在 `-anyadapter` 下不符时记 `SKIP` 并写原因。`caps_av1` 判 AV1 Main 的有无与 `-expect-av1 on|off` 相符，报出时核一项 `ConfigBitstreamRaw` = 1、NV12 与 P010 都收、64×64 与 4096×2304 能建而 4097×2304 不能建；不给 `-expect-av1` 时只在报出时核，没报时 `SKIP`。`-expect-video off`（内核没有为视频上电，`VideoEnable` = 0）时 `caps_profiles` 要求一个解码 profile 都不报、`caps_formats` 要求 P010、YUY2、AYUV 都没有 `DECODER_OUTPUT`（NV12 的这一位由 D3D11 运行时按必需位置上，只打印不判）、`caps_format_vp9p2` 要求三次查询都失败，并按 `-expect-h264 off`、`-expect-hevc off`、`-expect-av1 off` 判其余各项。
- `-d3d11dec`：经 D3D11 运行时向设备解 H.264 的七项（`dec_array`、`dec_array_last`、`dec_separate`、`dec_shared_open`、`dec_counters`、`dec_reject`、`dec_loop`）、VP9 profile 0 的三项（`dec_vp9_array`、`dec_vp9_separate`、`dec_vp9_counters`）、HEVC 的四项（`dec_hevc_array`、`dec_hevc_separate`、`dec_hevc_main10`、`dec_hevc_counters`）、`dec_vp9p2_build` 与 AV1 Main 的四项（`dec_av1_array`、`dec_av1_separate`、`dec_av1_10bit`、`dec_av1_counters`），共十九项，不开窗口、不绘制，只在显式给出时运行，不进缺省组。H.264 七项复用 `-pcm`/`-h264` 已解析好的 DXVA 结构（`DXVA_PicParams_H264`、`DXVA_Qmatrix_H264`、`DXVA_Slice_H264_Short[]` 与逐帧码流），每帧经 `DecoderBeginFrame`、四类 `GetDecoderBuffer`/`ReleaseDecoderBuffer`、`SubmitDecoderBuffers`、`DecoderEndFrame` 交解码器，解进纹理数组里与该帧表面号相同的一层，读回这一层算 CRC32 或逐字节比对；期望值与 `-pcm`/`-h264` 同一份。VP9 三项复用 `-vp9` 组的向量与判据口径（`vdecprobe_vp9.h` 解析非压缩头、`Vpp9FrameBuild` 填 `DXVA_PicParams_VP9` 与 `DXVA_Slice_VPx_Short`），一帧交图像参数、片控制与码流三类缓冲（没有量化矩阵），解 profile 0 的两段：`dec_vp9_array` 用一块 10 层数组（层数 = 表面池上限）、`dec_vp9_separate` 每帧一块单层纹理（号与层号不同）、`dec_vp9_counters` 判 `0xE08` 的 `Done` 增加提交的帧数；三段里的 profile 2 一段不在这里逐帧解，各写一行 `INFO` 说明。HEVC 四项复用 `-hevc` 组的向量与期望（向量头里每帧的 `DXVA_PicParams_HEVC`、`DXVA_Qmatrix_HEVC` 与 `DXVA_Slice_HEVC_Short` 由 `vdecprobe_hevc.h` 的主机侧填出），一帧交图像参数、量化矩阵（有缩放表时）、片控制与码流，码流只放这一帧的片段 NAL：`dec_hevc_array` 与 `dec_hevc_separate` 解两段 8 位（Main/NV12，17 层数组与每帧单层纹理），`dec_hevc_main10` 解 10 位一段（Main10/P010，按 P010 的 16 位小端字节算 CRC32），`dec_hevc_counters` 判 `0xE08` 的 `Done` 增加提交的帧数；`dec_vp9p2_build` 建 1280×720 的 VP9 profile 2/P010 解码器与 10 层 P010 输出视图后拆毁。不带 `-anyadapter` 时，解码器、纹理、视图、暂存无法创建或某一步调用被拒，该项判 `FAIL` 并写 `hr`；带 `-anyadapter` 时这些情况记 `SKIP` 写原因，显卡接受码流时照样解码并比对。没有 H.264 profile 时，H.264 七项按 `-expect-h264` 判 `FAIL` 或 `SKIP`，VP9 三项仍然运行；VP9 profile 0 没有报出时三项各记 `SKIP`；HEVC profile 没有报出时，HEVC 项在 `-expect-hevc on`（缺省）且不带 `-anyadapter` 时判 `FAIL`，否则记 `SKIP`。AV1 三项复用 `-av1` 组的八段 libaom 向量与判据口径（`vdecprobe_av1dec.h` 的 `Vpda1Walk` 解析 IVF、OBU、序列头与帧头并填 `DXVA_PicParams_AV1` 与 `DXVA_Tile_AV1` 表），一帧交图像参数、tile 控制与码流三类缓冲，显示帧按 Y、U、V 三个平面的可见区算 MD5 与向量头比；`dec_av1_array`、`dec_av1_separate` 与 `dec_av1_counters` 解 8 位的六段（NV12 输出），`dec_av1_10bit` 解 10 位的两段（P010 输出的 10 层数组，MD5 按 10 位样值算）。`dec_av1_array` 用一块 10 层数组，`dec_av1_separate` 每个纹理号一块单层纹理，`dec_av1_counters` 判 `0xE08` 的 `Av1Done` 增加提交的帧数、`Av1Fail` 与 `Av1Timeout` 不变；AV1 Main 没有报出时四项各记 `SKIP`（`-expect-av1 on` 时判 `FAIL`）。带 `-anyadapter` 时某一段在电脑显卡上无法创建解码器（如 66×66）只跳过那一段，其余段仍然比对。`-save` 的用法同 `-pcm`。
- `-d3d11mf`：用系统 Media Foundation 的 H.264 解码器（`CLSID_CMSH264DecoderMFT`）经 `IMFDXGIDeviceManager` 在同一个设备上解的组（`mf_build`、`mf_main`、`mf_high`、`mf_counters`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。它建设备并打开设备的多线程保护（`ID3D10Multithread::SetMultithreadProtected`）、`MFCreateDXGIDeviceManager` 后 `ResetDevice` 把设备交进管理器、对解码器发 `MFT_MESSAGE_SET_D3D_MANAGER`；设输入类型 H.264、输出类型 NV12，把 Main 与 High 两段按每个图像一个访问单元切成起始码格式的整帧样本传入，取输出判样本带 `IMFDXGIBuffer`、纹理的设备指针与交进管理器的本设备同、逐帧 CRC32 与向量相同；`mf_counters` 前后各读一次 `0xE08` 判 `Done` 增加。不带 `-anyadapter` 且 `-expect-h264 on`（缺省）时，设备管理器无法创建、解码器不接受它、类型无法设置、样本无法交入或输出帧数不足，判 `FAIL` 并写 `hr`；带 `-anyadapter` 或 `-expect-h264 off` 时这些情况记 `SKIP`。系统里没有这个解码器（`CoCreateInstance` 失败）时一律记 `SKIP`。MF 的启停与 COM 初始化照 `vdecvecgen.c`（`CoInitializeEx(COINIT_MULTITHREADED)` 与 `MFStartup(MF_VERSION, MFSTARTUP_FULL)`）。
- `-d3d11legacy`：经 D3D11 视频接口解旧格式，不开窗口、不绘制，只在显式给出时运行，不进缺省组。一个开关运行两半，先 MPEG 一半、再 VP8 一半；两半各自建设备，因此 `adapter`、`caps_device` 两行各出现两次。MPEG 一半：`legacy_profiles` 枚举解码 profile，按 `0xE08` 的 `LegNode` 判 `MPEG2_VLD`、`MPEG1_VLD`、`MPEG2and1_VLD`、`MPEG4PT2_VLD_SIMPLE`、`MPEG4PT2_VLD_ADVSIMPLE_NOGMC` 五个是否都报（`LegNode` 非 0 时都报，为 0 时都不报）；随后按 `-mpeg2`、`-mpeg1`、`-mpeg4` 的九次运行各一项 `d11_<运行>`，用同一份宿主造的 DXVA 结构按运行的 profile 建解码器，解进 4 层 NV12 纹理数组里与表面号相同的一层，完成一帧时读回那一层按直接提交组的同一判据比参照；MPEG-4 不编码的 VOP 也交（前端把前向参考拷过去），输出应等于前向参考那一帧。前后各读一次 `0xE08`：`LegDone` 增加不少于提交的作业数、`LegFail` 与 `LegTimeout` 不变。VP8 一半（`dec_vp8_profile`、每段一项 `dec_vp8_<段号>`、`dec_vp8_counters`）用 `-vp8` 的同一份向量与 Host 解析，每段建一个 VP8_VLD 解码器与 4 层 NV12 纹理数组（层号 = 表面号），一帧交图像参数、片控制与码流三类缓冲，显示帧读回那一层按 I420 算 MD5 与 libvpx 的 `.md5` 比；`dec_vp8_profile` 判"节点元数据里有 VDPU121 节点"与"报 VP8_VLD"相符，`dec_vp8_counters` 判 `0xE08` 的 `LegDone` 增加不少于提交的帧数。`-anyadapter` 的用法与 SKIP、FAIL 的界线同 `-d3d11dec`。
- `-d3d11jpeg`：经 D3D11 视频接口解 `-jpeg` 组的同一批图（按采样选 MJPEG_VLD_420、_422、_444，另有一张经 JPEG_VLD_420、一张 4:2:2 以 YUY2 输出），一帧交图像参数、量化表、霍夫曼表与整份文件作码流，读回与同一张图在 RKJPEGD 节点上直接提交的输出可见区逐字节相同；灰度图另核色度为 `0x80`；`d3d11jpeg_counters` 判 `JpgDone` 增加。没有 `RKJPEGD` 节点时各项 `SKIP`。`-d3d11caps` 另有 `caps_jpeg` 一项（六个 profile 的有无、表尾次序、配置、输出格式与尺寸上下限），`-d3d9caps` 的 `d9_caps_guids` 另判不报 JPEG GUID。`-expect-video jpeg-only`（`VideoEnable` = 0、`VideoJpeg` = 1）时只期望这六个 profile。
- `-d3d11mfjpeg`：观察系统的 MJPEG 解码器与 WIC 的 JPEG 解码器是否用本驱动的 rkjpegd，三项（`mf_mjpeg_enum`、`mf_mjpeg_d3d11`、`wic_jpeg`）。`mf_mjpeg_enum` 按输入 `MFVideoFormat_MJPG` 枚举解码 MFT，写友好名与是否硬件 MFT；`mf_mjpeg_d3d11` 取其中第一个同步 MFT，经本设备的 `IMFDXGIDeviceManager` 解一张内置图，写输出样本是否带 `IMFDXGIBuffer` 与 `JpgDone` 的增量，增量大于 0 时输出与 WIC 比 PSNR；`wic_jpeg` 用 `CLSID_WICJpegDecoder` 解 4096×4096 拼图并写 `JpgDone` 的增量。"不用"不判失败；rkjpegd 作业出错或用了而输出不对时判 `FAIL`。组末一行汇总友好名、是否硬件与两项的增量。只在显式给出时运行，不进缺省组。
- 多个 D3D11 组与 D3D9 组可以在一次运行里给出：给了几组就按 `-d3d11caps`、`-d3d11dec`、`-d3d11mf`、`-d3d11vp`、`-d3d11e2e`、`-d3d11legacy`、`-d3d11jpeg`、`-d3d11mfjpeg`、`-d3d9caps`、`-d3d9dec`、`-d3d9mf`、`-d3d9vp`、`-dxvahd`、`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8` 的固定次序都运行，每组之前写一行 `INFO  group <开关>`，最后只有一行 `RESULT`。每组各自选适配器、建设备，因此 `adapter`、`caps_device`、`d9_adapter`、`d9_device` 这些行在每组开头各出现一次（`-d3d11legacy` 的两半各一次）。这些组与 `D3DKMT` 各组（`-reject`、`-empty`、`-pcm`、`-h264`、`-vp9`、`-hevc`、`-av1`、`-av1fault`、`-fault`、`-mcore`、`-mcorefault`、`-mpeg2`、`-mpeg1`、`-mpeg4`、`-vp8`、`-jpeg`）同时给出时只运行这些组，并写一行 `INFO` 说明；`D3DKMT` 各组另行运行。
- `-d3d11dec` 与 `-d3d11mf` 读 `0xE08` 的来源：`0xE08` 经 `D3DKMTEscape` 发，要 `D3DKMT` 的适配器句柄，而 D3D11 运行时不把它的句柄交给应用。这两组因此按 D3D11 设备所在 DXGI 适配器的 LUID 另开一个 `D3DKMT` 适配器、建一个 `D3DKMT` 设备，只用来发 Escape，组结束时销毁并关闭。带 `-anyadapter` 时不开，`dec_counters`、`dec_vp9_counters`、`dec_hevc_counters`、`dec_av1_counters` 与 `mf_counters` 记 `SKIP`；不带时无法读取判 `FAIL` 并写 NT 码与信封状态。
- `-d3d11e2e`：经 D3D11 的解码端到端与其余视频处理项，七项（`e2e_h264_bgra`、`vp_nv12_out`、`vp_alpha`、`vp_multi_stream`、`vp_deint_bob`、`vp_procamp`、`vp_loop`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。`e2e_h264_bgra` 用 `-d3d11dec` 的解码对象把一段 MF 向量逐帧解进 NV12 纹理数组（每帧一层），再用视频处理器把这一层转 BGRA，与 CPU 按同一份读回的 NV12 换算的结果比；`vp_nv12_out` 是 RGB 转 NV12；`vp_alpha` 是平面 alpha 0.5 一次、四种 alpha 填充各一次与 B8G8R8A8 输入的像素 alpha 三次（像素 alpha 128 乘平面 alpha 1.0、乘平面 alpha 0.5，不启用流 alpha）；`vp_multi_stream` 两路叠层，左半幅比第一路、右半幅比第二路；`vp_deint_bob` 用两场颜色不同的隔行帧，两次 `OutputIndex` 各应输出一场；`vp_procamp` 亮度与对比度各一值，期望值按本驱动的滤镜定义与运行时报的范围、乘数算；`vp_loop` 建、画、释放 50 次，只打印引用数、进程的私有字节数与句柄数。判据与 SKIP、FAIL 的界线同 `-d3d11vp`；没有 H.264 profile 时 `e2e_h264_bgra` 在 `-expect-h264 on`（缺省）且不带 `-anyadapter` 时判 `FAIL`，否则记 `SKIP`。
- `-d3d11vp`：经 D3D11 视频处理器（`ID3D11VideoProcessor`、`VideoProcessorBlt`）做色彩转换、缩放、旋转、镜像与多格式输入输出的组，二十项（`vp_nv12_bgra_601`、`vp_nv12_bgra_709`、`vp_full_range`、`vp_scale_down`、`vp_scale_up`、`vp_rotate`、`vp_mirror`、`vp_src_dst_rect`、`vp_background`、`vp_p010_in`、`vp_yuy2_in`、`vp_ayuv_in`、`vp_rgb_in`、`vp_rgb10_out`、`vp_fp16_out`、`vp_fp16_out_g10`、`vp_nv12_h720`、`vp_nv12_map_dec_h720`、`vp_nv12_map_dec_h360`、`vp_nv12_map_copy_dec_h720`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。半浮点输出的两项两侧都设 2.0 版颜色空间，只差输出的传输特性：`vp_fp16_out` 输出 `G22`，参照不线性化；`vp_fp16_out_g10` 输出 `G10`，参照按 2.2 次幂线性化；取不到 `ID3D11VideoContext1` 时两项记 `SKIP  reason=no_video_context1`。输入由初始数据给：8×8 平坦块组成的图样，块色覆盖黑、白、灰与六种饱和色。判据是参照在 CPU 上按同一颜色矩阵（BT.601/BT.709、有限/全幅）算，逐通道误差不超过 2，只比每个块在输出里的中心像素，旋转与镜像对图样做坐标逆变换后核对块色。每次 `VideoProcessorBlt` 之前每一路都显式设目标矩形（没有启用目标矩形的一路按运行时的文档不写数据）。不带 `-anyadapter` 时，枚举器、处理器、纹理、视图无法创建，所需的能力位没有报，`VideoProcessorBlt` 失败或输出无法读回，该项判 `FAIL` 并写 `hr`；带 `-anyadapter` 时这些情况记 `SKIP`。画出来但超差，两种情况下都判 `FAIL` 并写前几处读数。选不到本驱动适配器时 `adapter` 判 FAIL、十六项逐条 `SKIP`。
- `-d3d9caps`：经 D3D9 运行时向 `IDirectXVideoDecoderService` 查询 DXVA2 解码能力的组，六项（`d9_adapter`、`d9_device`、`d9_caps_guids`、`d9_caps_formats`、`d9_caps_config`、`d9_caps_protect`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。`d9_caps_guids` 把枚举到的解码 GUID 与"按 `VIDEO_STATE` 的节点状态与 `-expect-h264`、`-expect-hevc`、`-expect-av1` 推出的期望表"比；`d9_caps_formats` 核每个 profile 的解码目标格式（8 位的只 NV12、10 位的只 P010、AV1 两种都收）；`d9_caps_config` 核每个 profile 有一项 `ConfigBitstreamRaw` 为 2（H.264）或 1（HEVC、VP9、AV1）且三个加密 GUID 为 `DXVA_NoEncrypt` 的配置；`d9_caps_protect` 经 `IDirect3DDevice9Video` 判内容保护的能力查询（`Caps`、`BufferAlignmentStart`、`BlockAlignmentSize`、`ProtectedMemorySize` 全 0 且 `KeyExchangeType` 为 `GUID_NULL`）、驱动一侧的两种认证通道与加密会话无法创建；`D3DAUTHENTICATEDCHANNEL_D3D9` 型通道由运行时自己实现，只记录不判。`VIDEO_STATE` 经 Escape `0xE08` 读，按所选适配器的 LUID 另开一个 `D3DKMT` 适配器与设备，组结束时销毁并关闭。
- `-d3d9dec`：经 D3D9 运行时交 DXVA2 解码的组，按向量段各一项（H.264 四段、HEVC 三段、VP9 profile 0 两段、AV1 八段，共十七项 `d9_dec_<编码>-<段名>`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。解码目标由 `IDirectXVideoDecoderService::CreateSurface` 建成表面数组，表面号就是数组下标；每帧 `BeginFrame`、逐类 `GetBuffer`/`ReleaseBuffer` 填 DXVA 结构与码流、`Execute`、`EndFrame`；读回是只读 Lock 解码目标，按裁剪后的尺寸算 CRC32（AV1 算 MD5），与向量头比。DXVA 结构与期望复用 `-h264`、`-hevc`、`-vp9`、`-av1` 各组的同一份（`VpVectorPrepare`、`VpVectorCrc`、`vdecprobe_hevc_vectors.h`、`Vpp9FrameBuild`、`Vpda1Walk`）。`-expect-h264 off`、`-expect-hevc off`、`-expect-av1 off` 时对应各段记 `SKIP` 并写原因；AV1 Main 没有报出时记 `SKIP`（`-expect-av1 on` 时判 `FAIL`）；VP9 没有开关：读到 `VIDEO_STATE` 且节点 1 可用而 profile 0 没有报出时判 `FAIL`，读不到状态或节点 1 不可用时记 `SKIP`；VP9 profile 2 的一段不在这里逐帧解，写一行 `INFO` 说明。
- `-d3d9mf`：用系统 Media Foundation 的 H.264 解码器（`CLSID_CMSH264DecoderMFT`）经 D3D9 的设备管理器在本设备上解的组，四项（`d9_mf_build`、`d9_mf_main`、`d9_mf_high`、`d9_mf_counters`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。它建一个不显示的窗口化 D3D9 设备（与 `-d3d9caps` 同一套），`DXVA2CreateDirect3DDeviceManager9` 建设备管理器、`ResetDevice` 把设备交进去、对解码器发 `MFT_MESSAGE_SET_D3D_MANAGER`；设输入类型 H.264、输出类型 NV12，把 Main 与 High 两段按每个图像一个访问单元切成起始码格式的整帧样本传入，取输出判样本的缓冲带 `IDirect3DSurface9`、表面的 `GetDevice` 就是交进管理器的本设备、只读 Lock 该表面后逐帧 CRC32 与向量相同；`d9_mf_counters` 前后各读一次 `0xE08` 判 `Done` 增加。`-expect-h264 off` 时四项各记 `SKIP` 并写原因（驱动不报 H.264，系统解码器不在本设备上解）；系统里没有这个解码器（`CoCreateInstance` 失败）时 `d9_mf_build` 记 `SKIP` 写 `hr`，其余三项随之 `SKIP`；设备管理器无法创建、解码器不接受它、类型无法设置、样本无法交入或输出帧数不足，本驱动的适配器上判 `FAIL` 并写 `hr`，别家显卡上记 `SKIP`；解出但与向量不符，本驱动的适配器上判 `FAIL`，别家显卡上记 `SKIP`。MF 的启停与 COM 初始化同 `-d3d11mf`（`CoInitializeEx(COINIT_MULTITHREADED)` 与 `MFStartup(MF_VERSION, MFSTARTUP_FULL)`）。
- `-d3d9vp`：经 D3D9 运行时的 DXVA2 视频处理（`IDirectXVideoProcessorService`、`IDirectXVideoProcessor` 与 `VideoProcessBlt`）的组，六项（`d9_vp_nv12_601`、`d9_vp_nv12_709`、`d9_vp_yuy2_601`、`d9_vp_yuy2_709`、`d9_vp_alpha`、`d9_vp_decoded`），不开窗口、不绘制，只在显式给出时运行，不进缺省组。输入是 CPU 填写的 320×240 NV12 或 YUY2 表面，内容取 `-d3d9dec` 解出的第一帧与一个慢变的渐变；输出是离屏的 X8R8G8B8，先 `StretchRect` 到普通渲染目标再 `GetRenderTargetData` 读回；参照在 CPU 上按同一颜色矩阵（BT.601/BT.709、限范围）算，逐通道误差不超过 3。前五项覆盖 BT.601 与 BT.709、原尺寸与放大 2 倍、一个表面 alpha 128、平面 alpha 1.0 的 A8R8G8B8 子流；另有两例 `d9_vp_alpha_planar`（表面 alpha 255、平面 alpha 0.5）与 `d9_vp_alpha_product`（表面 alpha 128、平面 alpha 0.5）只写 `INFO`、不判（DXVA2 没有写两个 alpha 的组合方式）；`d9_vp_decoded` 走 DXVA2 播放的主路径：输入不经 CPU 填写，而是同一设备上解出第一帧的那张解码目标，直接交给 `VideoProcessBlt`。不带 `-adapter` 选到本驱动时，处理器、表面无法创建、某一步被拒或输出读不回来判 `FAIL` 并写 `hr`；别家显卡上记 `SKIP`；画出来但超差，本驱动上判 `FAIL`、别家显卡上记 `SKIP`，说明写第一处不符的坐标与读数。解出的第一帧只有 `d9_vp_nv12_601` 与 `d9_vp_decoded` 两项用到：`-expect-h264 off` 时这两项记 `SKIP`，开关打开而第一帧取不到时按"无法创建"判；其余四项仍然运行。
- `-dxvahd`：经 DXVA-HD（`DXVAHD_CreateDevice` 与 `IDXVAHD_VideoProcessor`）的组，九项（`d9_hd_nv12_601`、`d9_hd_nv12_709`、`d9_hd_yuy2_601`、`d9_hd_yuy2_709`、`d9_hd_alpha`、`d9_hd_rt_output`、`d9_hd_alpha_planar`、`d9_hd_alpha_product`、`d9_hd_alpha_off`），输入、输出、比对与容差同 `-d3d9vp`，`d9_hd_rt_output` 的输出是 `CreateRenderTarget` 建的普通 X8R8G8B8 渲染目标（DDI 文档列的三种视频处理目标之一），另设 blt 状态（目标矩形、背景色、输出颜色空间）与每一路的流状态（格式、帧格式、输入颜色空间、两个矩形、alpha）。每一路先设 `DXVAHD_STREAM_STATE_D3DFORMAT`：电脑上的显卡不设时 `VideoProcessBltHD` 回 `E_INVALIDARG`，而 DDI 没有这个状态，本驱动收不到它。子流按原文的公式以表面 alpha 乘平面 alpha 混合：`d9_hd_alpha` 取表面 128、平面 1.0，`d9_hd_alpha_planar` 取表面 255、平面 0.5，两项都期望 50% 的混合；`d9_hd_alpha_product` 取表面 128、平面 0.5，期望 25%（取两者中较小的一个会得 50%，这一项分得出两种做法）；`d9_hd_alpha_off` 取表面 128、流 alpha 的 `Enable` 为假，原文写 `Enable` 为假即不做 alpha 混合，期望子流不透明。判据与 SKIP、FAIL 的界线同 `-d3d9vp`。
- `-d3d9mpeg2`：MPEG-2 经 D3D9 运行时交 DXVA2（`DXVA2_ModeMPEG2_VLD`）解码，三项（`d9_mpeg2-matrixbench`、`d9_mpeg2-sony-ct3`、`d9_mpeg2-field`），解码目标与提交、读回同 `-d3d9dec`，判据同 `-d3d11legacy` 的 MPEG 一半。不开窗口、不绘制，只在显式给出时运行，不进缺省组；`-adapter` 的用法同 D3D9 五组。
- `-d3d9mpeg1`：MPEG-1 经 DXVA2（`DXVA2_ModeMPEG1_VLD`）解 `-mpeg1` 的两段（`d9_mpeg1-zelda`、`d9_mpeg1-japad`），判据同 `-d3d9mpeg2`。
- `-d3d9mpeg4`：MPEG-4 Part 2 经 DXVA2 解 `-mpeg4` 的两段：`d9_mpeg4-demo` 用 `DXVA2_ModeMPEG4pt2_VLD_Simple`、`d9_mpeg4-packed` 用 `DXVA2_ModeMPEG4pt2_VLD_AdvSimple_NoGMC`，判据同 `-d3d9mpeg2`。
- `-d3d9vp8`：VP8 经 DXVA2 解 `-vp8` 的 18 段（`d9_vp8-<段名>`，每段一项），逐帧 MD5 判据同 `-vp8`，另加 0xE08 的 VDPU121 段。DXVA2 没有 VP8 的 Mode GUID，解码设备回的是 `D3D11_DECODER_PROFILE_VP8_VLD` 的同值 GUID。
- `-adapter <序号>`：D3D9 五组与 DXVA2 的四组（`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8`）选适配器。不给时按公共选法（`mesa/tests/common/adapterpick.h` 的 `adpick_select`，与 D3D11 各组相同）选本驱动的适配器：排除间接显示设备与不能渲染的适配器，说明含 `RK3588` 且厂商号为 `0x50434b52` 的是候选，取序号最小的；给出时用 D3D9 运行时枚举里的第 `<序号>` 个（电脑上有两块显卡时换另一块）。D3D9 运行时只枚举接了显示输出的适配器，只有渲染能力、没有接显示器的显卡不在枚举里。选到的不是本驱动的适配器时，无法创建的对象与不符的输出记 `SKIP` 并写原因：那是在别的显卡上核对探针本身，别家显卡的取值不是探针的结论。
- 输出 `TEST <名字> PASS|FAIL|SKIP` 与末行 `RESULT pass=<n> fail=<n> exit=<n>`。

## 边界

- 写表的格式、magic 与条目编码归[视频提交格式](../../engine/submit-format/README.md)；哪些寄存器允许用户态写、拒绝原因码与日志原文归[作业校验](../../engine/validation/README.md)。
- 提交之后的入队、启动、中断与上报归[作业执行与完成](../../engine/jobs/README.md)；超时与单引擎复位归[超时与单引擎复位](../../engine/engine-reset/README.md)。
- 节点 1 是否存在、建上下文被拒的原因归[视频节点与上下文](../../engine/nodes/README.md)。
- DXVA 字段到寄存器与内存表的对应归[解码寄存器库](../../decode-regs/README.md)；探针只按标准 DXVA 结构填输入、读回输出。
- Escape 信封与 `0x801 GET_LOG` 的入出参归[内核日志](../../../kmd/diagnostics/kernel-log/README.md)与[诊断 Escape](../../../kmd/diagnostics/diag-escapes/README.md)（本程序按共享头 `driver/rk3588gpu_wddm.h` 的 §1 填写）。
- 编码一侧归[编码探针](../vencprobe/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 适配器枚举与选择、`QKGR` 识别、节点 1 元数据查询 | `mesa/tests/vdecprobe/vdecprobe_kmt.h`（由 `vdecprobe.c` 原位包含）的 `OpenAdapter`、`IsOurs`、`QueryNode` |
| Escape 信封与日志读取 | 同上，`EscSend`、`LogReadAt`、`StepRead` |
| 建视频上下文、提交写表 | 同上，`CreateVideoContext`、`VidSubmit` |
| 命令缓冲、`-reject` 与 `-empty` 两组 | 同上，`CmdSetup`；`mesa/tests/vdecprobe/vdecprobe.c` 的 `BuildReject`、`RunRejectGroup`、`RunEmptyGroup` |
| 码流生成（I_PCM 与全跳过 P 帧） | `mesa/tests/vdecprobe/vdecprobe_gen.h` |
| 解析、DPB 与 DXVA 填写 | `mesa/tests/vdecprobe/vdecprobe_h264.h` |
| 分配、映射、一帧的提交与读回 | `mesa/tests/vdecprobe/vdecprobe_dec.h` |
| MF 向量与逐帧 CRC32 | `mesa/tests/vdecprobe/vdecprobe_vectors.h`，由 `vdecvecgen.c` 生成 |
| VP9 的超帧拆分、非压缩头解析与 DXVA 填写 | `mesa/tests/vdecprobe/vdecprobe_vp9.h` |
| libvpx 一致性码流向量 | `mesa/tests/vdecprobe/vdecprobe_vp9_vectors.h`，由 `vdecvecgen -vp9` 生成 |
| `-vp9` 组与 `-dump` 的 VP9 部分 | `mesa/tests/vdecprobe/vdecprobe_vp9dec.h` |
| `-d3d11dec` 的 VP9 三项：profile 0 的解码器与输出视图、三类缓冲的一帧提交、数组与单层纹理两种层排法、`0xE08` 的 `Done` 增加 | `mesa/tests/vdecprobe/vdecprobe_d3d11_vp9.h`（在 `vdecprobe_d3d11.h` 之后包含）的 `Vpd11vp9GrabProfile`、`Vpd11vp9BuildDecoder`、`Vpd11vp9OutView`、`Vpd11vp9Submit`、`Vpd11vp9ReadLayer`、`Vpd11vp9RunSegment`、`Vpd11vp9ItemRun`、`VpDecVp9Array`、`VpDecVp9Separate`、`VpDecVp9Counters`；解码器与视图经 `vdecprobe_d3d11.h` 的 `VpD3d11BuildDecoderFor`、`VpD3d11OutViewFor` 建 |
| `-d3d11caps` 的 HEVC 与 VP9 profile 2 三项；`-d3d11dec` 的 HEVC 四项与 `dec_vp9p2_build`：一帧四类缓冲的提交、按编码尺寸建纹理与裁剪后的 NV12/P010 CRC32、数组与单层纹理两种层排法、`0xE08` 计数 | `mesa/tests/vdecprobe/vdecprobe_d3d11_hevc.h`（在 `vdecprobe_d3d11_vp9.h` 之后包含）的 `VpCapsFormatHevc`、`VpCapsFormatVp9p2`、`VpCapsConfigHevc`、`Vpd11hGrabProfiles`、`Vpd11hSubmit`、`Vpd11hCrc`、`Vpd11hSave`、`Vpd11hRunSegment`、`Vpd11hItem`、`VpDecHevcCounters`、`VpDecVp9p2Build`、`VpDecHevcItems`；DXVA 与期望取 `vdecprobe_hevc_vectors.h` 的 `k_vdvh_segments` |
| HEVC 的 NAL、SPS/PPS、片头、参考集、DPB 与 DXVA 填写 | `mesa/tests/vdecprobe/vdecprobe_hevc.h`；每帧解码前按参考集标长期参考、移出 DPB 与取本帧参考表（向量生成器与一致性码流路径共用）在 `mesa/tests/vdecprobe/vdecprobe_hevcdpb.h` 的 `VcfHevcDpbForFrame`，规则见 [design.md](design.md)"HEVC 的 DPB 与参考图像标记" |
| 硬件编码器出的 HEVC 向量与参照 | `mesa/tests/vdecprobe/vdecprobe_hevc_vectors.h`，由 `vdecvecgen -hevc` 生成 |
| `-hevc` 组与 `-dump` 的 HEVC 部分 | `mesa/tests/vdecprobe/vdecprobe_hevcdec.h` |
| AV1 的 IVF、OBU、序列头、帧头、参考状态、DXVA 填写与 MD5 | `mesa/tests/vdecprobe/vdecprobe_av1.h` |
| libaom 的 AV1 向量与逐显示帧 MD5 | `mesa/tests/vdecprobe/vdecprobe_av1_vectors.h`，由 `vdecvecgen -av1` 生成 |
| `-av1`、`-av1fault` 组与节点 2 的提交路径、`-dump` 的 AV1 部分 | `mesa/tests/vdecprobe/vdecprobe_av1dec.h` |
| VDPU121 与 rkjpegd 两个单元的直接提交公共段：按 `0xE08` 的 `LegNode`、`JpgNode` 找节点并核节点名、在该节点上建上下文与监视栅栏、一个作业的提交与计数判定、设备重建 | `mesa/tests/vdecprobe/vdecprobe_vlunit.h`（在 `vdecprobe_av1dec.h` 之后包含）的 `VpuBegin`、`VpuEnd`、`VpuRebuild`、`VpuRun`、`VpuStateOk`、`VpuCountOf` |
| VP8 的布尔解码器、帧头与跨帧状态、DXVA 填写、参考更新与 I420 口径的 MD5；`-vp8` 组与 `-dump` 的 VP8 部分 | `mesa/tests/vdecprobe/vdecprobe_vp8.h` 的 `Vp8hParse`、`Vp8hFinish`、`Vp8hI420Md5`、`RunVp8Group`、`Vp8DumpOpen`；`vdecprobe_test_legacy.c` 定义 `VDECPROBE_VP8_PURE` 后只包含纯逻辑段 |
| 内置的 VP8 码流（18 段各前 10 帧与逐显示帧 MD5，自制，MIT）与 RFC 6386 的四张概率表（BSD-3-Clause） | `mesa/tests/vdecprobe/vdecprobe_vp8_vectors.h`，由脚本生成（文件头写生成命令） |
| JPEG 的标记走读与三个 DXVA 结构、4096×4096 的拼图、PSNR 与色度换算、WIC 参照；`-jpeg`、`-jpegreject` 组与 `-dump` 的 JPEG 部分 | `mesa/tests/vdecprobe/vdecprobe_jpeg.h` 的 `VpjParse`、`VpjSpliceBig`、`VpjWicDecode`、`VpjDecodeDirect`、`RunJpegGroup`、`RunJpegRejectGroup`、`VpjDumpOpen`；`VDECPROBE_JPEG_PURE` 只含纯逻辑段 |
| 内置 JPEG 图像（解码十张、拒绝四张与 4096 拼图块） | `mesa/tests/vdecprobe/vdecprobe_jpeg_vectors.h`，由脚本生成（文件头写生成命令） |
| `-d3d11legacy` 的 VP8 一半 | `mesa/tests/vdecprobe/vdecprobe_d3d11_vp8.h`（在 `vdecprobe_d3d11_hevc.h` 之后包含）的 `VpRunD3d11LegacyVp8`、`Vpd11Vp8Segment`；组入口 `VpRunD3d11Legacy` 在 `vdecprobe_mpeg_d3d.h` |
| `-d3d11caps` 的 `caps_jpeg` 与 `-d3d11jpeg` 组：按节点元数据推 JPEG 期望、一张图经 D3D11 的解码与读回、与直接提交的逐字节比对 | `mesa/tests/vdecprobe/vdecprobe_jpegd3d.h`（在 `vdecprobe_d3d11_vp8.h` 之后包含）的 `VpJpegExpectInit`、`VpCapsJpeg`、`VpRunD3d11Jpeg`、`Vpj3Decode`、`Vpj3Item`；六个 JPEG profile 的表在 `vdecprobe_d3d11.h` 的 `k_vpJpegProfiles` |
| `-d3d11mfjpeg` 组：MJPEG 解码 MFT 的枚举、同步 MFT 经设备管理器解一帧与读回、WIC 解大图、rkjpegd 段的计数 | `mesa/tests/vdecprobe/vdecprobe_mfjpeg.h`（在 `vdecprobe_mf.h` 之后包含）的 `VpRunD3d11MfJpeg`、`MfjEnum`、`MfjDecodeItem`、`MfjWicItem`、`MfjSetOutput`、`MfjPull`、`MfjReadFrame`、`MfjJudge`、`MfjCount`、`MfjWait`；设备管理器与样本复用 `vdecprobe_mf.h` 的 `VpMfManager`、`MfMakeType`、`MfFeedOne`、`MfTextureFromSample`，内置图、拼图与 WIC 参照复用 `vdecprobe_jpeg.h` 的 `k_vdvj_decode`、`VpjBigImage`、`VpjWicDecode`、`VpjJudgeNv12` |
| 一致性码流的建段与扫描：容器到段的转换、四种格式的段与子段切分、结果分类、`CONF` 与 `CONF-SCAN` 两种行 | `mesa/tests/vdecprobe/vdecprobe_conffile.h`（在 `vdecprobe.c` 的各格式头之后包含）的 `VcfBuild`、`VcfH264Prepare`、`VcfClassify*`、`VcfWriteConf`、`VcfWriteScanLine`（伞头）；四种格式的建段 `VcfBuildH264`、`VcfBuildHevc`、`VcfBuildVp9`、`VcfBuildAv1`、`VcfH264OrderAndSplit`、`VcfH264PickSurface` 在 `mesa/tests/vdecprobe/vdecprobe_confbuild.h`，扫描 `VcfScanSeg`、`VcfScanOne` 在 `mesa/tests/vdecprobe/vdecprobe_confscan.h`（两个子头只经伞头包含） |
| `-file` 与 `-scan` 的解析与分派 | `vdecprobe.c` 的 `main` |
| `-via d3d11`：经后端解码的共用帧循环、D3D11 后端（按子段建解码器与纹理数组、提交一帧、读回一层）与入口 | `mesa/tests/vdecprobe/vdecprobe_confrun.h` 的 `VcrRunFile`；`mesa/tests/vdecprobe/vdecprobe_d3d11_conf.h`（在 `vdecprobe_d3d11_hevc.h` 之后包含；`vdecprobe_test_conf.c` 定义 `VDECPROBE_D3D11_CONF_PURE` 后只包含它的纯逻辑部分）的 `VcdOpen`、`VcdSubmit`、`VcdView`、`VcdClose`、`VcdPickConfig`、`VpRunViaD3d11`；`-via` 的解析、互斥（`VpViaClash`）与分派在 `vdecprobe.c` 的 `main` |
| `-pcm`、`-h264`、`-fault`、`-mcore`、`-mcorefault`、`-dump`、`-save` 与分派 | `vdecprobe.c` 的 `VpPcmPrepare`、`VpParseInto`、`RunPcmGroup`、`RunH264Group`、`VpDumpAll`，`mesa/tests/vdecprobe/vdecprobe_fault.h` 的 `RunFaultGroup`，`mesa/tests/vdecprobe/vdecprobe_dump.h` 的 `VpDumpPlan`（两个片段头由 `vdecprobe.c` 原位包含）；`-mcore` 与 `-mcorefault` 的设备一侧在 `mesa/tests/vdecprobe/vdecprobe_mcore.h` 的设备段（`VpmSecondOpen`、`VpmSecondClose`、`VpmRunOne`、`VpmCtxSubmit`、`VpmCtxJudge`、`VpmFenceWaitLong`、`VpmFaultRun`、`VpRunMcore`、`VpRunMcoreFault`），计划、前置判定与按次运行、故障运行的判定是同一头的纯逻辑段（`VpmSchedule`、`VpmPrecheck`、`VpmRunVerdict`、`VpmFaultVerdict`）；开关的解析与分派在 `vdecprobe.c` 的 `main` |
| D3D11 各组共用：选适配器、带视频标志建设备与取视频接口，"无法创建"的统一判定，读 `0xE08` 用的 `D3DKMT` 设备与计数的读取、等待，循环项的进程读数 | `mesa/tests/vdecprobe/vdecprobe_d3d11.h`（在 `vdecprobe.c` 的入口段之后包含）的 `VpD3d11Open`、`VpD3d11Close`、`VpPickOwnAdapter`、`VpCreateDevice`、`VpUnbuilt`、`VpOwnOnly`、`VpKmtOpen`、`VpKmtClose`、`VpCountersRead`、`VpCountersWait`、`VpProcReading`；按 LUID 开 KMT 设备与读作业计数（D3D9 各组也用）是同一头文件的 `VP_KMT`、`KmtOpenByLuid`、`KmtClose`、`KmtCountersRead`；选适配器复用 `mesa/tests/common/adapterpick.h`；五个开关、`-anyadapter`（与 `-Luid`）、`-expect-h264`、`-expect-hevc`、`-expect-av1`、`-expect-video` 的解析与多组的分派在 `vdecprobe.c` 的 `main` |
| `-d3d11caps` 的 H.264、VP9 profile 0 与公共各项 | 同一头文件的 `VpRunD3d11Caps`、`VpCaps*`；`caps_av1` 在 `mesa/tests/vdecprobe/vdecprobe_d3d11_av1.h` 的 `VpCapsAv1` |
| `-d3d11dec` 的 H.264 七项、一套解码对象（解码器、纹理数组、每层的输出视图、暂存）、一帧的 DXVA 提交、共享打开、`0xE08` 计数、比对失败按 `-save` 存帧 | 同一头文件的 `VpRunD3d11Dec`、`VP_DECSET`、`VpDecSetBuild`、`VpDecSetFree`、`VpD3d11FrameLayer`、`VpD3d11PlanLayers`、`VpD3d11BuildDecoderFor`、`VpD3d11BuildDecoder`、`VpD3d11DecTextureOf`、`VpD3d11StagingOf`、`VpD3d11OutViewFor`、`VpD3d11DecodeFrame`、`VpD3d11PutBuffer`、`VpD3d11CopyMapRead`、`VpD3d11Nv12Crc`、`VpD3d11SaveNv12`、`VpDecRunPlan`、`VpDec*`；CRC32 复用 `vdecprobe_dec.h` 的 `VpdCrcUpdate`，DXVA 与向量复用 `vdecprobe.c` 的 `VpPcmPrepare`/`VpPcmExpected`/`VpVectorCrc` |
| `-d3d11dec` 的 AV1 四项 | `mesa/tests/vdecprobe/vdecprobe_d3d11_av1.h`（在 `vdecprobe_d3d11_vp9.h` 之后包含）的 `VpDecAv1Array`、`VpDecAv1Separate`、`VpDecAv110bit`、`VpDecAv1Counters`、`Vpd11av1RunSegment`、`Vpd11av1Visit`、`Vpd11av1Submit`、`Vpd11av1Md5`；遍历与 MD5 复用 `vdecprobe_av1dec.h` 的 `Vpda1Walk`、`Vpda1MaxPass`、`Vpda1Md5Plane` |
| `-d3d11mf` 四项与 `-d3d9mf` 共用的 MF 解码流程（建设备管理器与解码器、起始码整帧传入、取帧、判定、`0xE08` 计数），以及 `-d3d11mf` 的设备一侧 | `mesa/tests/vdecprobe/vdecprobe_mf.h`。公共流程：`MF_API`（设备一侧的回调：设备管理器、从输出样本读出一帧、两种判定）、`MF_FRAME`、`MF_STATE`、`MF_RUN`、`MfBuild`、`MfFree`、`MfPullOne`、`MfPullRecord`、`MfRunSeg`、`MfJudgeSeg`、`MfBuildFailed`、`MfOneSeg`、`MfCounters`。`-d3d11mf` 一侧：`VpRunD3d11Mf`、`MfProtectDevice`、`VpMfManager`、`VpMfRead`、`MfTextureFromSample`、`MfTextureCrc`、`VpMfUnbuilt`、`VpMfMismatch`；前提、判定与计数复用 `vdecprobe_d3d11.h` 的 `VpD3d11Open`、`VpUnbuilt`、`VpKmtOpen`、`KmtCountersRead`，CRC32 复用 `vdecprobe_dec.h` 的 `VpdCrcUpdate`，向量复用 `vdecprobe_vectors.h` 的 `k_vdv_segments`；MF 启停与 COM 初始化、解码器 CLSID 与 NV12 输出类型回退照 `vdecvecgen.c` |
| `-d3d11vp` 二十项与 `-d3d11e2e` 七项：CPU 参照的纯函数，一套处理器对象，配置、期望值与比对，各项与两个入口 | `mesa/tests/vdecprobe/vdecprobe_vp.h`（在 `vdecprobe.c` 的入口段、`vdecprobe_d3d11.h` 与 `vdecprobe_mf.h` 之后包含；`vdecprobe_test_vpp.c` 定义 `VDECPROBE_VP_PURE` 后只包含它的纯函数部分做逐值单测）。纯函数：`VprRgbToYuv`、`VprYuvToRgb`、`VprRgbToYuv10`、`VprYuv10ToRgb`、`VprBlockRgb`、`VprIsBlockCenter`、`VprMapBack`、`VprF16To8`、`VprR10To8`、`VprGamma22ToLinear8`、`VprFilterRgb`。处理器对象：`VPP_RIG`、`VppRigProc`、`VppRigFormats`、`VppRigInput`、`VppRigView`、`VppRigOutput`、`VppDest`、`VppRigBlt`、`VppRigRead`、`VppRigFree`，失败原因 `VPP_WHY` 与 `VppStop`。配置与比对：`VPPCFG`、`VppFillBuffer`、`VppExpect`、`VppGot`、`VppPixRgb`、`VppRun`、`VppJudge`。各项与入口：`VppRunFp16`、`VpRunD3d11Vp`、`VpE2eH264Bgra`、`VpE2eDeint`、`VpE2eLoop`、`VpRunD3d11E2e`。`e2e_h264_bgra` 用 `vdecprobe_d3d11.h` 的 `VpDecSetBuild`/`VpD3d11FrameLayer`/`VpD3d11DecodeFrame`/`VpD3d11CopyMapRead`；前提、判定与循环项的读数用同一头文件的 `VpD3d11Open`、`VpUnbuilt`、`VpProcReading`；两个开关的 usage、解析与分派在 `vdecprobe.c` 的 `main` |
| `-d3d9caps`、`-d3d9dec` 与 `-d3d9mf` 三组：选 D3D9 适配器、建不显示的窗口化设备、取解码服务、建解码表面与解码器、一帧的提交、只读读回、按所选适配器的 LUID 读 `0xE08`、期望 GUID 表的推导、MF 解码器的设备管理器与输出表面的读回 | `mesa/tests/vdecprobe/vdecprobe_d3d9.h`（在 `vdecprobe.c` 的入口段、`vdecprobe_d3d11.h`、`vdecprobe_mf.h` 与各向量头之后包含；`vdecprobe_test_probe.c` 定义 `VDECPROBE_D3D9_PURE` 后只包含它的纯逻辑部分做逐项单测）。纯逻辑：`Vpd9StateAbiOk`、`Vpd9Node1`、`Vpd9Node2`、`Vpd9CapsWant`、`Vpd9ProfileNv12`、`Vpd9ProfileP010`、`Vpd9ProfileConfigRaw`、`Vpd9ProfileName`、`Vpd9MfReadGeom`。设备与各组：`VPD9`、`VPD9_DECSET`、`Vpd9PickAdapter`、`Vpd9Window`、`Vpd9CreateDevice`、`Vpd9Open`、`Vpd9Close`、`Vpd9KmtOpen`、`Vpd9KmtClose`、`Vpd9ReadState`、`Vpd9Unbuilt`、`Vpd9Mismatch`、`Vpd9ProfileOf`、`Vpd9VideoDesc`、`Vpd9CapsGuids`、`Vpd9CapsFormats`、`Vpd9CapsConfig`、`Vpd9CapsProtect`、`Vpd9OwnOnly`、`VpRunD3d9Caps`、`Vpd9SurfaceBuild`、`Vpd9DecoderBuild`、`Vpd9DecFree`、`Vpd9Submit`、`Vpd9ReadLock`、`Vpd9ReadUnlock`、`Vpd9CrcSurface`、`Vpd9ReadCrc`、`Vpd9DecH264`、`Vpd9DecHevc`、`Vpd9DecVp9`、`Vpd9Av1Md5`、`Vpd9Av1Visit`、`Vpd9DecAv1`、`VpRunD3d9Dec`；`-d3d9mf` 的设备一侧回调 `Vpd9MfManager`、`Vpd9MfSurfaceFromSample`、`Vpd9MfRead`、`Vpd9MfUnbuilt`、`Vpd9MfMismatch` 与入口 `VpRunD3d9Mf`。`-adapter` 与三个开关的解析、多组的分派在 `vdecprobe.c` 的 `main`。`-d3d9mf` 的解码与判定走 `vdecprobe_mf.h` 的公共流程（`MfOneSeg`、`MfCounters`），KMT 设备用 `vdecprobe_d3d11.h` 的 `KmtOpenByLuid` |
| `-d3d9vp` 与 `-dxvahd` 两组：CPU 参照的纯函数（渐变、取样、颜色矩阵、缩放取点、叠层、容差），输入内容的生成与解码第一帧的读回，表面填写（本驱动上只 Lock，别家显卡锁不上时 `UpdateSurface`；主流与子流共用一份）、ProcAmp 缺省值的读取，输出读回（`StretchRect` 后 `GetRenderTargetData`），DXVA2 与 DXVA-HD 各一项的建立、绘制与比对，两个入口 | `mesa/tests/vdecprobe/vdecprobe_d3d9vp.h`（在 `vdecprobe_d3d9.h` 之后包含；`vdecprobe_test_vpp.c` 定义 `VDECPROBE_D3D9VP_PURE` 后只包含它的纯函数部分做逐值单测）。纯函数：`Vpd9vpGradientY`、`Vpd9vpGradientCb`、`Vpd9vpGradientCr`、`Vpd9vpGradientFill`、`Vpd9vpSubRgb`、`Vpd9vpSampleYuv`、`Vpd9vpExpectRgb`、`Vpd9vpSrcIndex`、`Vpd9vpBlend`、`Vpd9vpWithin`。设备与各项：`VPD9VP_DEV`、`VPD9VP_CASE`、`Vpd9vpFixed`、`Vpd9vpFixedValue`、`Vpd9vpProcAmpDefaults`、`Vpd9vpFill`、`Vpd9vpFillSub`、`Vpd9vpReadBack`、`Vpd9vpReadNv12`、`Vpd9vpDecodeFirst`、`Vpd9vpContent`、`Vpd9vpCompare`、`Vpd9vpJudge`、`Vpd9vpInputs`、`Vpd9vpOne`、`VpRunD3d9Vp`、`Vpd9hdOne`、`VpRunDxvahd`；两个开关的 usage、解析与分派在 `vdecprobe.c` 的 `main` |
| MPEG-1/2 的宿主一侧（序列头、扩展、GOP、图像头、片的第一个宏块，表面号与参考关系，三个 DXVA 结构）；VDPU121 作业状态的判定；MPEG-1/2 与 MPEG-4 共用的输出比对（CRC32、块样本和与容差） | `mesa/tests/vdecprobe/vdecprobe_mpeg2.h`（纯逻辑）的 `Vlm2WalkInit`、`Vlm2Next`、`Vlm2SeqHeader`、`Vlm2Extension`、`Vlm2Finish`、`Vlm2FirstMbX`、`VlmPickSurface`、`VlmLegVerdict`、`VlmCheck`、`VlmCheckText`、`VlmBlockCount`、`VlmBlockSum`、`VlmViewCrc` |
| MPEG-4 Part 2 的宿主一侧（VOL、GOV、VOP 头，时间与 TRB/TRD，表面号与参考关系，图像参数、量化矩阵与一项片控制） | `mesa/tests/vdecprobe/vdecprobe_mpeg4.h`（纯逻辑）的 `Vlm4WalkInit`、`Vlm4Next`、`Vlm4Vol`、`Vlm4Vop`、`Vlm4TimeBits`、`Vlm4DxvaResolution` |
| MPEG-1/2 五段与 MPEG-4 两段内置码流、逐帧 CRC32 与块样本和、逐图像的遍历表 | `mesa/tests/vdecprobe/vdecprobe_mpeg2_vectors.h`、`vdecprobe_mpeg4_vectors.h`（生成文件；`mpeg2-matrixbench` 的码流取 `vdecprobe_mpeg2es.h` 的 `k_mpeg2Es`） |
| `-mpeg2`、`-mpeg1`、`-mpeg4` 三组与 `-dump` 的 MPEG 部分，`-mpeg2`、`-mpeg1`、`-mpeg4`、`-d3d9mpeg2`、`-d3d9mpeg1`、`-d3d9mpeg4`、`-d3d9vp8` 七个开关的解析、用法与分派入口 | `mesa/tests/vdecprobe/vdecprobe_mpegdec.h`（在 `vdecprobe_conffile.h` 之后包含）：运行表 `k_vlkRuns`，`VlkParseArg`、`VlkUsage`、`VlkAnyKmt`、`VlkAnyD3d`，VDPU121 节点与上下文 `VlkFindNode`、`VlkCtxCreate`、`VlkGroupBegin`、`VlkGroupEnd`、`VlkRebuild`，一段的缓冲 `VlkDecInit`、`VlkDecDestroy`，一个作业 `VlkBuild`、`VlkFrame`、`VlkAfterFailure`、`VlkReport`，一次运行与一组 `VlkRunOne`、`VlkRunGroup`、`VlkRunKmt`，`-dump` 的 `VlkDumpRun`、`VlkDumpOpen`；`vdecprobe.c` 只调这些入口 |
| `-d3d11legacy` 的 MPEG 一半与组入口（先 MPEG 一半、再 VP8 一半），DXVA2 的四组 | `mesa/tests/vdecprobe/vdecprobe_mpeg_d3d.h`（在 `vdecprobe_d3d9vp.h` 之后包含）的 `VlrCursorInit`、`VlrCursorNext`、`VlrCheckFrame`、`VlrLegState`、`VlrLegWait`、`VlrLegJudge`、`VlrD3d11Submit`、`VlrD3d11Profiles`、`VlrD3d11Run`、`VlrRunD3d11Legacy`、`VpRunD3d11Legacy`、`VlrD3d9Run`、`VlrRunD3d9Group`、`VlrD3d9Vp8Segment`、`VlrRunD3d9Vp8`、`VlrRunD3d`；解码对象与读回用 `vdecprobe_d3d11.h`、`vdecprobe_d3d9.h` 的同名函数 |
| 主机单测 | 骨架 `mesa/tests/vdecprobe/vdecprobe_test.c`（`main` 与公共检查辅助）、共用私有头 `vdecprobe_test_priv.h` 与 `vdecprobe_test_conf_priv.h`，以及 12 个分片：`vdecprobe_test_h264.c`、`vdecprobe_test_h264dpb.c`、`vdecprobe_test_hevc.c`、`vdecprobe_test_probe.c`、`vdecprobe_test_vpp.c`、`vdecprobe_test_vp9.c`、`vdecprobe_test_av1hdr.c`、`vdecprobe_test_av1.c`、`vdecprobe_test_conf.c`、`vdecprobe_test_confseq.c`、`vdecprobe_test_confbuild.c`、`vdecprobe_test_legacy.c` |
| 构建 | `mesa/tests/build-tests.ps1` 的程序表里 `vdecprobe`、`vdecprobe_test`、`vdecvecgen` 三项 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `vdecprobe_test` | 码流生成、参数集与片头解析、DXVA 填写、向量重解、各组的纯逻辑 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vdecprobe,vdecprobe_test,vdecvecgen -Src mesa\src\mesa-26.0.8`，构建脚本编完即运行 |
| L2 | `vdecprobe -dump`、`-jpegreject`、`-rga3` 等电脑上可运行的组 | 写表打印、拒绝与纯逻辑路径 | `mesa\tests\out\x64\vdecprobe.exe -dump` |
| L3 | `VID-TEST-VDEC:frame-gap` 与直通各组 | 开发板上的解码、故障与计数判据 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-VDEC:frame-gap`；各组步骤见 [testing.md](testing.md) |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 判据从哪里来、提交怎样走到节点 1 与节点 2、真实码流的五条判据、I_PCM 与 MF 向量的期望值、VP9、HEVC 与 AV1 向量的来源与参照、`-dump` 的固定假地址与 C 数组、以管理员运行的原因、两核组的两台设备与按轮提交、D3D9 三组的期望 GUID 表与读回、`-d3d9mf` 的设备管理器与输出表面、`-d3d9vp` 与 `-dxvahd` 的输入与判据、容差与电脑显卡上的两处实测、子流的 alpha、MPEG-1/2 与 MPEG-4 Part 2 的宿主一侧、参照与容差、VDPU121 的节点与经 D3D 的两组、设计选择 |
| [reference.md](reference.md) | 输出各行的行形：`TEST`/`INFO`/`DUMP`/`RESULT`，`-vp9`、`-hevc` 与 `-av1` 组每帧的输出、诊断行与 `-save` 文件，`-mcore` 与 `-mcorefault` 组的逐帧、按次运行与故障运行行，`-dump -c` 数据文件的数组，`-d3d9caps`、`-d3d9dec`、`-d3d9mf`、`-d3d9vp` 与 `-dxvahd` 的 `INFO` 行，`-mpeg2`、`-mpeg1`、`-mpeg4`、`-d3d11legacy`、`-d3d9mpeg2` 与 `-dump` 的 MPEG 部分的行形 |
| [testing.md](testing.md) | 构建自测、电脑上的运行、开发板运行步骤、每个 `TEST` 名的含义与期望、判读表、验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->
