/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe.c：视频解码探针。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：VID-TEST-VDEC
 *
 * 用途：按 LUID 找到本驱动的适配器，建设备，在节点 1（视频解码）建一个视频上下文，把寄存器写表交到
 * 视频单元，再按返回码、驱动日志、Escape 0xE08 的作业计数与读回的内容判定每一次提交。程序不开窗口，
 * 屏幕上不绘制任何内容。
 *
 * 四组测试（每项一行 TEST <名字> PASS|FAIL）：
 *   -reject  每条拒绝规则一张写表，期望提交被拒（见 docs/video/engine/validation/reference.md 的
 *            12 个原因码；原因码 9 有两个来源，各一张表）。每条写表只违反一条规则。
 *   -empty   0 字节命令缓冲的提交（核对它不下发）、一张只写内核自管寄存器的表（0x028 启动位，被拒）、
 *            再一张同样的表（核对提交入口仍然可用）；最后核对这一轮里没有出现"等待复位""队列不清"
 *            "复位失败""超时"四种迹象。
 *   -pcm     两种尺寸（176x144、1920x1080）的 I_PCM 关键帧与全跳过 P 帧，期望输出逐字节已知。
 *   -h264    内置的 Media Foundation 向量（Baseline、Main、High 与带一个 B 帧的 Main），逐帧比 CRC32。
 *   -h264conf 一致性集里寄存器库要接住的两类四段：单色（HPCAMOLQ_BRCM_B、HPCVMOLQ_BRCM_B，CIF 100 帧）与
 *            10 位 4:2:0（FREH10-1 只有 I 切片、FREH10-2 含 B，1920x1088）。单色的输出是 YUV400（单元只写
 *            亮度，色度平面不进摘要），10 位的输出是 RK 紧凑 10 位（4 个样本占 5 字节），行距按位深核。
 *            码流不内置，由 -h264conf <目录> 给出磁盘上的目录（段名是子目录名）；逐段写一行 TEST，解码走
 *            -h264 -file 的同一条路径。
 *            这两组里一帧在设备上失败时先等驱动的复位完成一行，再解下一帧；提交回 0xC01E0200（系统已把设备置为
 *            出错）时，下一段开始之前重建设备，一次失败不连带后面的段。
 *   -vp9     libvpx 一致性码流解出的三段向量（vp9-conf-lf-deltas 352x240、vp9-conf-size-66x66 66x66、
 *            vp9-conf-10bit-yuv420 160x90 profile 2），超帧拆开逐帧提交；显示帧逐帧比 CRC32，隐藏帧不比
 *            输出，其余四条照判；show_existing_frame 的帧不提交，按它所指表面的 CRC 判（本版向量没有这种
 *            帧）。段开始之前同样按 0xC01E0200 重建设备，重建之后重写缺省概率表、跨帧状态清成初值。
 *   -hevc    两家硬件编码器出的三段向量（hevc-main-320x240、hevc-main-1280x720、hevc-main10-320x240），
 *            一帧一交，显示帧逐帧比 CRC32（10 位先按紧凑 10 位拆成 P010 的排法）；段开始之前同样按
 *            0xC01E0200 重建设备，重建之后重写私有表的 CABAC 表。
 *   -av1     libaom 的八段 AV1 向量，一帧一交；显示帧逐帧比 MD5（10 位按 P010 读、右移 6 位再算），
 *            show_existing_frame 的帧不提交，按所指表面的输出 MD5 判；提交落在节点 2 的视频上下文上。
 *   -av1fault 一个没有映射的输出地址造成的页错误与一次硬件超时（超时阈值写 1），每项之后重建设备与
 *            节点 2 的上下文，再解这一段的第一帧判通过。
 *   -fault   页错误与硬件超时：一个没有映射的输出地址、同一原因再来一次、reg32 写 1；没有映射的地址要么由
 *            单元读出页错误，要么由驱动在提交入口拒收（原因码 12，RKG_VID_REJ_IOVA_MAP）；reg32 写 1 已被驱动
 *            抬到 1.0 s 下限（软件预算 1.2 s，严格早于 TDR 假设 2 s；Floor < 预算 < TDR），期望作业正常做完。
 *            每次之后重建设备与上下文（有复位时先等它的完成行），再解一帧 176x144 I_PCM 判通过。
 *   -etwfault 真实 IOMMU 写页错与硬件看门狗超时（单独运行，与 -fault 互斥）：用例 A 把 176x144 I_PCM 的亮度
 *            基底指到一段只有一页驻留、紧邻的下一页没有映射的地址（ColmvGpu 保持原有效地址），单元写完第一页
 *            即写穿，IOMMU 报写页错，驱动写 page fault 行并复位视频引擎（page fault）；用例 B 把 main 段第 0 帧
 *            （320x240 单片 CABAC IDR）的 slice header 首字节 0x88 改成 0x8B（slice_type 10，非法），reg32 传 1
 *            由驱动抬到 1.0 s 下限，单元看门狗到点置 0x380 的 bit5，驱动写 failed (timeout) 并复位
 *            （decoder error）。两项都过全部入口检查、直达 VDPU381；各自等复位完成、重建设备、再解一帧
 *            176x144 I_PCM 逐字节比对。
 *   -enginetdr 系统的引擎复位路径（单独运行，不进缺省组）：节点 1 上不等完成连续提交 32 帧 1920x1080 I_PCM，
 *            再以 D3DKMTEscape（D3DKMT_ESCAPE_TDRDBGCTRL、D3DKMT_TDRDBGCTRLTYPE_ENGINETDR）请系统模拟一次节点 1
 *            的引擎超时；等驱动的 ResetEngine 结论行，核对中止栅栏号不小于复位之前本进程最后完成的栅栏号，
 *            重建设备与上下文再解一帧判通过。系统拒绝这个转义时记 SKIP 并写出 NTSTATUS。
 *   -mcore   节点 1 的两个解码引擎：两台设备各一个上下文，每次运行先把两个上下文的全部帧准备好，
 *            再连续提交先手的整段（重复到不少于 -mcorelead 个作业）与后手的一遍，最后才等栅栏、逐帧
 *            比 CRC32；每次运行前后读 VIDEO_STATE 判错误计数的增量、两个引擎的启动数与"另一引擎正在
 *            执行时启动"三项。还需要 Parameters\VideoDec1=1 与 VIDEO_STATE 第 6 版；也只在显式给出时
 *            执行。
 *   -mcorelead <n> 仅与 -mcore 或 -mcorefault 一起用：先手的整段提交到不少于 n 个作业（1～512，缺省 64）。
 *   -mcorefault 两次故障运行（A = main、B = high，A 的第二帧用没有映射的输出地址）：次序 AB 时坏帧在
 *            vdec0、BA 时在 vdec1；坏帧按故障收尾，只有执行它的引擎复位，另一上下文的帧全部通过、它的设备
 *            没有被置为出错；每次之后重建设备 A、按 -mcore 的运行 1 再解一次。前置判定同 -mcore；也只在
 *            显式给出时执行。
 *   -rga3    RGA3 两核的最小作业组（vdecprobe_rga3.h；单独给出时运行，不进缺省组，不走节点 1 的前提）：
 *            按节点元数据的名字找 "RGA3" 节点，建单元 7 的视频上下文；copy 项一个上下文提交一张
 *            128x64 RGBA8888 的拷贝写表并逐字节比对（失败按 UNCHANGED、RB_SWAPPED、ALPHA_ZERO、OTHER
 *            分类）；dual 项两个上下文交替提交各 8 张 1280x720 的拷贝表，全部提交之后再等，16 个目的
 *            都逐字节比对，0xE08 第 9 版的 Rg1Start 与 RgMcPairStart 增量读得到时一并判。没有本驱动的
 *            适配器或没有 "RGA3" 节点时整组记跳过（SKIP 行），不是失败。
 *   -rga3reject  单元 7 校验的五张坏表（以 -rga3 的好表为底，每张只改一处；单独给出时运行，不进缺省
 *            组，也不与 -rga3、-rga3fault 同时给）：删去 0x1BC 一条（FORMAT、字段 entry.cmd_regs）、
 *            0x1BC 改 1（FORMAT、字段 entry.reserved_1bc）、头的格式改 0x501（FORMAT）、头的单元改 6
 *            （UNIT）、写出地址 0x1B0 取预留区里的地址（IOVA_RESV；本进程没有内核预留区时这一项记
 *            跳过）。每张坏表判提交被拒（返回码 SUCCESS、完成栅栏照常推进、目的块没有写出、0xE08
 *            两核 Reject 的合计增量加一），随后同一上下文提交一张好表仍逐字节相同。没有适配器或没有
 *            "RGA3" 节点时整组记跳过。
 *   -rga3fault  页错误与按核的复位隔离（单独给出时运行，不进缺省组，也不与 -rga3、-rga3reject 同时
 *            给）：一张肇事表把写出地址 0x1B0 指到 0xE02 核实没有映射的一段 GPU 虚拟地址（照 -fault
 *            组取未映射地址的办法），判作业以故障或失败结束（栅栏推进、不挂死）、0xE08 里执行它的
 *            那个核 Fault 与 Reset 各加 1、另一核 Fail/Fault/Reset 不变，随后重建设备再跑一张好表判
 *            PASS；两核都在节点的引擎集合里时再跑一轮（另一上下文先提交一个好作业占住先选中的核，
 *            肇事作业落在另一核），判两核各故障一次。没有适配器或没有 "RGA3" 节点时整组记跳过。
 *   -iep2    IEP2 去隔行的最小作业组（vdecprobe_iep2.h；单独给出时运行，不进缺省组，不走节点 1 的前提）：
 *            按节点元数据的名字找 "IEP2" 节点，建单元 8 的视频上下文；i1o1t 项提交一张 60 个配置寄存器的
 *            I1O1T 写表、判顶场与均匀灰的输入逐字节相同并经 Escape 0xE0C 取回结果项（判定完成、ReadOk 1、
 *            INT_STS 的 bit0 为 1）；bypass 项换模式 8 与按图样生成的输入，判顶场与输入逐字节相同；result 项
 *            连续提交 3 个作业不等完成，再按 3 个用户序号各取一项结果；edge 项是记录项（输入不留越界余量，
 *            记下作业的结果与 IepFault 的增量）。没有本驱动的适配器或没有 "IEP2" 节点时整组记跳过（SKIP
 *            行），不是失败。
 *   -iep2reject  单元 8 校验的四张坏表（以 -iep2 的好表为底，每张只改一处；单独给出时运行，不进缺省组，
 *            可与另外两个 -iep2* 组同时给出）：删去 0x17C 一条（FORMAT、字段 entry.cfg_regs）、0x004 置
 *            bit21（FORMAT、字段 entry.config0_reset）、头的格式改 0x601（FORMAT）、0x060 取预留区里的地址
 *            （IOVA_RESV；本进程没有内核预留区时这一项记跳过）。每张坏表判提交被拒（返回码 SUCCESS、完成
 *            栅栏照常推进、顶场没有写出、VIDEO_STATE 第 10 版的 IepReject 加一），随后同一上下文提交一张
 *            好表仍逐字节相同。没有适配器或没有 "IEP2" 节点时整组记跳过。
 *   -iep2fault  页错误与随后的复位（单独给出时运行，不进缺省组）：一张肇事表把顶场输出地址 0x0B0 指到
 *            0xE02 核实没有映射的一段 GPU 虚拟地址（照 -fault 组取未映射地址的办法），判作业由硬件超时
 *            收尾（栅栏推进、不挂死）、VIDEO_STATE 第 10 版的 IepFault 与 IepReset 各加 1，随后重建设备
 *            再跑一个 i1o1t 作业判 PASS。没有适配器或没有 "IEP2" 节点时整组记跳过。
 *   -mpeg2、-mpeg1、-mpeg4、-d3d9mpeg2  MPEG-1/2 与 MPEG-4 Part 2 各组：在 VDPU121 节点上的直接提交与经
 *            DXVA2 的解码，组的内容与判据见 vdecprobe_mpegdec.h 与 vdecprobe_mpeg_d3d.h 的文件头；这四个开关的
 *            登记、用法与分派也在 vdecprobe_mpegdec.h，本文件只调它的几个入口。
 *   -d3d11legacy 经 D3D11 解旧格式，一组两半：先 MPEG 一半（vdecprobe_mpeg_d3d.h），再 VP8 一半
 *            （vdecprobe_d3d11_vp8.h）。开关在本文件登记，是 D3D11 组表的一项。
 *   不带开关时执行 -reject、-empty、-pcm、-h264、-vp9、-hevc、-av1；-fault、-enginetdr、-av1fault、-mcore、
 *   -mcorefault、-rga3、-rga3reject、-rga3fault、-iep2、-iep2reject、-iep2fault、MPEG-1/2 与 MPEG-4
 *   Part 2 的四组与 -d3d11legacy 只在显式给出时执行。
 *
 * 参数：
 *   -dump    不碰 GPU：用从 0x20000000 起的固定假地址把 -pcm、-h264、-vp9、-hevc 与 -av1 各段的每帧与写表打印出来；
 *            MPEG-1/2 与 MPEG-4 Part 2 各次运行的每幅图像与写表也打印（只打印，-c 不写它们）。
 *   -c <文件> 与 -dump 一起用：把同样的内容写成 C 数组，供电脑上的库单测核对。H.264 的
 *   数组写进 -c 给的文件；VP9、HEVC 与 AV1 的数组写进同目录的 vcodec_vp9_vectors_data.h、
 *   vcodec_hevc_vectors_data.h 与 vcodec_av1_vectors_data.h。
 *   -file <码流> 与 -h264、-hevc、-vp9、-av1 之一一起用，读磁盘上的码流代替内置向量。
 *   -h264、-hevc -file 解 Annex B，-vp9 -file 解 WebM 或 VP90 的 IVF，-av1 -file 解 AV01 的 IVF；
 *   四组的 -md5（逐输出帧 MD5 文本）与 -md5all（整段摘要）都可缺，两者都缺时结论记 decoded，
 *   段末写一行 CONF。建段或库的布局拒绝落在能力之外时写一行 SKIP 与 result=unsupported；
 *   段内某一帧被解析器或库拒绝时按分类表记 unsupported 或 parser，并在这一帧停下。
 *   -md5 与 -md5all 在找适配器之前读入并核对（参照文件错是输入错误，与驱动无关）；读不进来、
 *   格式不对或分配不到表时写一行 result=error 的 CONF 并以 1 退出，不再报 "no adapter"。
 *   逐帧清单的表按文件的实际行数分配，WebM 拆包的块表与帧表按文件里的实际数目分配，都不设
 *   固定的项数上限。
 *   -scan 与 -file 及一个格式组一起用：不建设备、不要管理员，逐帧过探针的分帧与寄存器库，
 *   写一行 CONF-SCAN（见 docs/video/testing/conformance/reference.md）。电脑上用来扫本机
 *   的一致性码流。与 -dump、-md5、-md5all、-save 及其余测试组不能同时给。
 *   -scan -regs 另写每个被库接受的帧的写表（DUMP 行）与停写处的一行 DUMPSTOP；再加 -mem 时写
 *   块图（DUMPMAP）与私有表（DUMPMEM）。不带 -regs 时 -scan 的输出与不带它时逐字节相同。
 *   -load <秒> 仅与 -vp9 或 -rga3 一起用：-vp9 先校验最大内置段再在 1～600 秒内持续提交并核对末帧 CRC32；
 *   -rga3 持续提交 128x64 拷贝作业 1～600 秒（占住 RGA3 与 PD_VDPU），首尾各核对一次护栏与逐字节读回。
 *   -frame-gap <毫秒> 仅与 -pcm 或 -h264（不带 -file）一起用：每一帧完成之后等这么多毫秒再提交下一帧
 *   （0～10000，缺省 0 = 不等）。
 *   -mcorelead <作业数> 仅与 -mcore 或 -mcorefault 一起用：先手的整段提交到不少于这个作业数
 *   （1～512，缺省 64）。
 *   -save <目录>  比对失败的帧把表面按裁剪后的尺寸写成文件（NV12；VP9 与 HEVC 的 10 位写成
 *   P010 排法的字节，AV1 的 10 位输出本身就是 P010），供拉回电脑查看。
 *   -grid 与 -av1 -file 一起用：每个输出帧另写三行分块摘要（"diag: output frame <n> grid <y|u|v> block <边长>
 *   <列>x<行> <格子>"），算法见 vdecprobe_conf.h 的 VdcGridLine；不要清单，电脑上按同一算法算参照帧逐格比对。
 *   -rect <输出帧>:<y|u|v>:<x>,<y>,<宽>,<高> 与 -av1 -file 一起用，可给多次（至多 VDC_RECT_MAX 块）：该输出帧该平面
 *   的一块矩形逐行写出样值（"diag: output frame <n> rect <y|u|v> <x>,<y> <宽>x<高> row <行> <样值…>"，三位十六进制），
 *   电脑上与参照帧逐样值相减，看差异落在块边还是整块。坐标按该平面的样值计，超出平面的部分不写。帧号前写 "d"
 *   （如 "d3:y:…"）按解码序号取，不显示的参考帧也能取，行头写 "diag: decoded frame <n> rect …"。
 *   -decmd5 与 -av1 -file 一起用：每个交给硬件的帧（含不显示的参考帧）另写一行三个平面的 MD5（"diag: decoded frame
 *   <n> <宽>x<高> planes md5 y=… u=… v=…"），电脑上与参照解码器逐解码帧的摘要对照，找最早出错的一帧。
 *   -av1exp gm-mpp|qm-lossless|lf-plane0[,…] 与 -av1 -file 一起用，只作对照实验：提交前按 VpaAv1Experiment 改写
 *   DXVA 的副本（vdecprobe_av1.h），改了的帧写一行 "exp:"。缺省不改写；改写后的结论只作对照，不当判据。
 *   另一项 errres1 也可与内置的 -av1 一起用：帧间帧 primary_ref_frame 为 7、use_ref_frame_mvs 为 1 时把库写 0 的
 *   错误恢复位（寄存器 5 的 bit2）在提交前置 1（vdecprobe_av1dec.h 的 VPDA1_EXP_ERRRES1），同样写一行 "exp:"。
 *   -Luid、-Timeout 同前：-Luid 不给时枚举并选第一个回答 QKGR 的非软件适配器；-Timeout 是读日志、等提交监视栅栏、
 *            以及 0 字节提交负例等计数变化的上限（缺省 2000 ms）。
 *
 * 判据用到的接口事实（改判据前先读 docs/video/testing/vdecprobe/design.md）：
 *   1. 拒绝与空包都回 STATUS_SUCCESS，进程正常；可观察的结果在驱动日志里（`vdec: submit %u refused: ...`）
 *      与 Escape 0xE08 的作业计数里（`Submit` 是进入提交的次数、`Reject` 是校验拒绝的合计）。
 *   2. 命令缓冲非空时，写表 Count 为 0 的表不走空提交分支，会启动一个没有寄存器的作业；本程序不提交这种表。
 *   3. "之后还能再走一次"看日志：复位成功是 `engine reset (...) done: ... node 1 resumes`；出现
 *      `the queue is not clear`、`engine reset (...) failed` 或 `job %u ... not started: waiting for the engine reset`
 *      说明单元没恢复，判失败而不是重试。
 *   4. 写表校验之前另有三条分支：私有数据读不出来且命令缓冲为 0 字节时走空提交；私有数据读不出来而命令缓冲非 0 时
 *      按原因码 0 拒绝；私有数据可读、命令缓冲为 0 字节且 Count 为 0 时也走空提交。拒绝的写表每张 Count 不为 0
 *      （reject_kernel 用 0x028，其余按各自规则选寄存器），否则没有可拒绝的内容、原因行也不会出现。
 *
 * 日志经 Escape 0x801 GET_LOG 读（管理级码：本程序要以管理员运行，kmtsmoke 读 0xE01 同理）。拒绝原因每个进程每类
 * 只写第一次：判定只认带本进程 pid 的行，同一进程早先的提交写掉的行（两组一起跑时）在本轮新增文本里找；启动时
 * 不预读日志尾部，别的进程写下的行不会使本进程的用例通过。原因码 9 的两个来源共用一行，reject_flags_header 另用
 * 0xE08 的 Reject 计数在本步的增量证明提交到了驱动；提交回调可能晚于 D3DKMTSubmitCommand 返回，因此先在同一
 * 视频上下文排入监视栅栏并等它到点，再读计数（见 design.md 的"计数在提交返回之后才动"）。
 *
 * -pcm 与 -h264 的一帧由 vdecprobe_dec.h 接手：分配、映射、提交、等栅栏、读回与护栏页。它接在 vdecprobe_kmt.h
 * 的公用函数之后包含，自身不含参数解析与测试组的分派。码流的生成与解析在 vdecprobe_gen.h 与
 * vdecprobe_h264.h；MF 向量在 vdecprobe_vectors.h。-vp9 的提交路径在 vdecprobe_vp9dec.h（复用
 * vdecprobe_dec.h 的建块、栅栏、完成行与状态判定），纯逻辑在 vdecprobe_vp9.h；VP9 向量在
 * vdecprobe_vp9_vectors.h。-hevc 的提交路径与 -hevc 组在 vdecprobe_hevcdec.h，纯逻辑与向量在
 * vdecprobe_hevc.h 与 vdecprobe_hevc_vectors.h。-av1 的提交路径与两个组在 vdecprobe_av1dec.h（节点 2
 * 的视频上下文在这里另建一份），纯逻辑与向量在 vdecprobe_av1.h 与 vdecprobe_av1_vectors.h。
 *
 * 本文件仍是单个编译单元：下面五段原样搬进片段头，在原位置包含（只由本文件包含，单独包含会缺前置定义）：
 *   vdecprobe_judge.h    判定纯函数：计数归属、能力与参数裁决、日志行解析、找未映射地址的判定与 -etwfault 的
 *                        纯逻辑（VpRejectAdvanced … VpEtwFaultTmoUs，一律 static inline；vdecprobe_test_probe.c 直接包含它）；
 *   vdecprobe_kmt.h      输出、Escape、提交与读日志、适配器与设备上下文、命令缓冲（Test、Info、OneLine、NtStr …
 *                        CmdSetup、CmdTeardown）；
 *   vdecprobe_dump.h     -dump 的固定假地址写表（VP_DUMP_BLOCK、VpAlignUp … VpDumpPlan）；
 *   vdecprobe_fault.h    -fault、-etwfault、-enginetdr 三组（g_faultRefused、VpPtWalkEsc … RunEngineTdrGroup）；
 *   vdecprobe_filedec.h  一致性码流的 -file 解码与 -h264conf（VpConfExpect … RunH264File）。
 * 次序约束：vdecprobe_dump.h 在 vdecprobe_vp9dec.h 之前（它用 VpAlignUp）；vdecprobe_fault.h 在 vdecprobe_av1dec.h
 * 之前（它用 VpFindUnmapped、VpWaitStepLine；vdecprobe_rga3.h、vdecprobe_iep2.h 以原型先用 VpFindUnmapped）；
 * vdecprobe_filedec.h 在 vdecprobe_conffile.h、vdecprobe_confrun.h 与 vdecprobe_mpegdec.h 之后。
 *
 * 输出末行 RESULT pass=<n> fail=<n> exit=<n>；退出码 0 = 全部 PASS，1 = 有 FAIL，2 = -load、-mcorelead 或
 * -frame-gap 用法错，64 = 其他用法错。
 *
 * 用法：vdecprobe [-reject] [-empty] [-pcm] [-h264] [-h264conf <dir>] [-vp9] [-hevc] [-av1] [-fault] [-etwfault] [-av1fault] [-mcore]
 *                 [-mcorefault] [-enginetdr] [-frame-gap <毫秒>]
 *                 [-dump [-c <文件>]] [-file <码流>] [-md5 <文件>] [-md5all <32位十六进制>] [-save <目录>]
 *                 [-scan [-regs [-mem]]]
 *                 [-grid] [-rect [d]<n>:<y|u|v>:<x>,<y>,<w>,<h> ...] [-decmd5]
 *                 [-av1exp gm-mpp|qm-lossless|lf-plane0|errres1[,...]]
 *                 [-Luid <高32位>:<低32位>] [-Timeout <毫秒>]
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64（clang-cl /W4 /WX）。共享头由 ../../../driver 原样包含，
 *       本程序不定义私有数据的第二份布局。
 */

#include <stdint.h>
#include <stdio.h>                /* snprintf：-etwfault 的纯逻辑段在设备段之前就要用它 */
#include <string.h>               /* 纯函数段按片段找日志行；设备段的其余头在下面 */

#include "vdecprobe_judge.h"       /* 判定纯函数（static inline）；vdecprobe_test_probe.c 也直接包含它 */

#include <windows.h>              /* LUID、Sleep、WideCharToMultiByte */
#include <winternl.h>             /* NTSTATUS（d3dkmthk.h 用它但自己不定义） */
#include <d3dkmthk.h>             /* D3DKMT* 与 D3DKMT_ADAPTERTYPE（gdi32 导出） */
#include <d3dkmdt.h>              /* D3DKMT_NODEMETADATA / DXGK_NODEMETADATA（KMTQAITYPE_NODEMETADATA） */
/* d3d9.h 必须排在 dxva.h 之前：DIRECT3D_VERSION 未定义时 dxva.h 自己定义一套 D3DPOOL 枚举，
   d3d9types.h 再定义一次就是重定义（D3D9 五组用 D3D9 与 DXVA2 的接口）。 */
#include <d3d9.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../driver/rk3588gpu_wddm.h"    /* Escape 信封、QAI 标识块、视频上下文/提交私有数据 */

#define VP_NODE_VIDEO     1u                  /* 节点 1 = 视频解码（docs/video/engine/nodes/reference.md） */
#define VP_LOG_CHUNK      0x10000u            /* 每次 GET_LOG 读出的文本上限（与 tools/gpudiag.ps1 同量级） */
#define VP_RUN_MAX        0x200000u           /* 本轮读到的全部新增日志：与日志环同样 2 MiB，覆盖一整轮 */
#define VP_TIMEOUT_MS     2000u               /* 读日志、提交监视栅栏与 0 字节负例等待的上限 */
#define VP_ADAPTER_ARG    128
#define VP_PATH_ARG       260                  /* -save 的目录与 -c 的文件名 */
#define VP_POLL_MS        10u                 /* 读日志之间歇多久 */
#define VP_CMD_BYTES      (64u * 1024u)       /* 命令缓冲的大小，与上下文的 DmaBufferSize 相同 */
#define VP_PAGE_BYTES     4096u               /* 映射按 4 KiB 页计 */
#define VP_PAGING_MS      5000u               /* 等映射与驻留的上限 */

typedef struct {
  LUID          Luid;
  D3DKMT_HANDLE hAdapter;
  D3DKMT_HANDLE hDevice;
  D3DKMT_HANDLE hContext;
  D3DKMT_HANDLE hPagingQueue;                 /* 只为映射命令缓冲而建 */
  D3DKMT_HANDLE hPagingSync;                  /* 该分页队列的 monitored fence，等映射完成 */
  D3DKMT_HANDLE hCmdAlloc;                    /* 命令缓冲：一块 64 KiB 的分配 */
  UINT64        CmdVa;                        /* 它的 GPU 虚拟地址，填进 D3DKMT_SUBMITCOMMAND.Commands */
  void         *CmdCpu;                       /* Lock2 的 CPU 映射；锁住期间分配不会被驱逐 */
  volatile UINT64 *FenceCpu;                  /* 分页队列的栅栏值（映射完成判定） */
  UINT64        LogPos;                       /* 下一次 GET_LOG 的 From */
  UINT64        LogStart;                     /* 本次运行的第一条：启动时 LogSeekEnd 对齐到的位置，往前查用它 */
  char          PidTag[32];                   /* 本进程在日志里的 pid 片段（"pid 0000000000001F48"）：判定只认带它的行 */
  char          Run[VP_RUN_MAX];              /* 本轮新增的全部日志（复位判定与"早先写过的原因行"都在这一段里找） */
  size_t        RunLen;
  char          Step[VP_LOG_CHUNK];           /* 上一步（一次提交）之内新增的日志 */
  size_t        StepLen;
  NTSTATUS      StepNt;                       /* 上一步提交的返回 */
  int           DeviceLost;                   /* 1 = 一次提交回了 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE：系统已把这个设备置为
                                                 出错，-pcm 与 -h264 在下一段开始之前重建设备（VpDeviceRebuild 清 0） */
  DWORD         TimeoutMs;
  uint32_t      FrameGapMs;                   /* -frame-gap：-pcm 与 -h264 每两帧之间等待的毫秒数；0 = 不等 */
  char          SaveDir[VP_PATH_ARG];         /* -save 的目录；为空时不写文件 */
  char          DumpFile[VP_PATH_ARG];        /* -dump -c 的输出文件；为空时只打印 */
  int           DumpMem;                      /* -mem：与 -dump 同给时另写块图（DUMPMAP）与私有表（DUMPMEM） */
  char          Vp9RegsFile[VP_PATH_ARG];     /* -vp9-regs 的外部关键帧写表；为空时不用 */
  char          Av1File[VP_PATH_ARG];         /* -file 的码流（四个格式组共用）；为空时用内置向量 */
  uint32_t      Av1Obu;                       /* -obu：AV1 的 .obu 封装，VPA_UNIT_ANNEXB 或 VPA_UNIT_SECTION5；
                                                 0（VPA_UNIT_IVF）表示未给出，按文件头认 IVF 与 Matroska */
  char          Av1Md5[VP_PATH_ARG];          /* -file 的逐显示帧 MD5 文本；为空时不比逐帧 */
  int           Av1Grid;                      /* -grid：-av1 -file 每个输出帧另写三个平面的分块网格（只作判读） */
  char          Av1RectArg[8][48];            /* -rect 的原文（参数段已按 VdcRectParse 核过，至多 VDC_RECT_MAX 个）；
                                                 VDC_SAMPLE_RECT 定义在后面包含的 vdecprobe_conf.h，这里只存原文 */
  uint32_t      Av1RectCount;
  int           Av1DecMd5;                    /* -decmd5：-av1 -file 每个交给硬件的帧另写三个平面的 MD5（只作判读） */
  uint32_t      Av1Exp;                      /* -av1exp：VPA_AV1EXP_* 的组合；0 = 不改写（只作对照实验） */
  char          Md5All[VP_PATH_ARG];          /* -file 的整段 MD5（32 位十六进制）；为空时不比整段 */
  char          YuvRef[VP_PATH_ARG];          /* -file 的整段 I420 YUV 参照（-mpeg1、-mpeg2）；为空时不比参照 */
  int           ExpectAv1;                    /* -expect-av1 on|off：1 / 0；-1 = 未给出且节点元数据查不到，不判 AV1 有无（D3D9 按 Nodes） */
  int           ExpectVideoOff;               /* -expect-video off：1 = 期望一个解码 profile 都不报（VideoEnable = 0） */
  int           ExpectVideoJpegOnly;          /* -expect-video jpeg-only：1 = 只报六个 MJPEG/JPEG profile（VideoEnable = 0、
                                                 VideoJpeg = 1）；同时置 ExpectVideoOff，其余各组照 off 判 */
  int           ExpectHevc;                   /* -expect-hevc on|off（D3D11 两组用；未给出时按 on） */
  int           ExpectVpHw;                   /* -expect-vphw on|off：新用例的期望路径（未给出时按 on） */
} APP;

/* 一次提交前后读到的作业计数（Escape 0xE08）。非空提交先等本上下文的监视栅栏到点，再读计数；
   0 字节提交没有可等的驱动作业，保留固定时长的负例等待。 */
typedef struct {
  int      Have0;                             /* 提交之前读到了 */
  int      Have1;                             /* 提交之后读到了 */
  uint32_t Submit0;
  uint32_t Submit1;
  uint32_t Reject0;
  uint32_t Reject1;
  int      FenceAttempted;                    /* 非空且提交成功：已经尝试用监视栅栏建立完成边界 */
  int      FenceOk;                           /* 值 1 已到点 */
  const char *FenceStage;                     /* 失败阶段：create、event、signal、wait、timeout */
  NTSTATUS FenceNt;                           /* 创建、信号或注册等待返回的 nt */
  DWORD    FenceWait;                         /* WaitForSingleObject 的返回值；建事件失败时是 GetLastError */
  DWORD    FenceMs;                           /* 注册等待与等到结果的耗时 */
} STEPCOUNT;

static int g_pass;
static int g_fail;

#include "vdecprobe_kmt.h"         /* 输出、Escape、提交与日志、适配器设备上下文、命令缓冲 */

/* ---- 真实码流的一帧（分配、映射、提交、等待与读回；参数解析与分派在测试组里） --------------------------------- */

#include "vdecprobe_dec.h"

#include "vdecprobe_gen.h"        /* 码流生成 */
#include "vdecprobe_h264.h"       /* 参数集、片头、DPB 与 DXVA 填写 */
#include "vdecprobe_vectors.h"    /* MF 生成的向量 */
#include "vdecprobe_vp9.h"         /* VP9 纯逻辑：超帧拆分、非压缩头解析与 DXVA 填写 */
#include "vdecprobe_vp9_vectors.h" /* libvpx 一致性码流解出的向量 */
#include "vdecprobe_hevc.h"        /* HEVC 纯逻辑：参数集、片头、参考集、DPB 与 DXVA 填写 */
#include "vdecprobe_hevc_vectors.h"/* 两家硬件编码器出的 HEVC 向量与两块显卡的参照 CRC */

#include "vcodec_wtab.h"          /* 库自带的格式号常量（两条分支并入之前库带一份） */

/* 内核头与库各有一份格式号常量（本文件头"共享头"一节的说明），逐项相等 */
_Static_assert(RKG_VID_SUB_FMT_HEVC == VCODEC_WTAB_FMT_HEVC,
               "RKG_VID_SUB_FMT_HEVC and VCODEC_WTAB_FMT_HEVC must be equal");
_Static_assert(RKG_VID_SUB_FMT_VP9 == VCODEC_WTAB_FMT_VP9,
               "RKG_VID_SUB_FMT_VP9 and VCODEC_WTAB_FMT_VP9 must be equal");

#include "vdecprobe_rga3.h"       /* -rga3 组：RGA3 节点上的最小拷贝与两核（纯逻辑 + 设备部分） */
#include "vdecprobe_iep2.h"       /* -iep2 组：IEP2 节点上的去隔行最小作业与检测结果读回（纯逻辑 + 设备部分） */

/* ---- 真实码流的计划：生成、解析、每帧的 DXVA 与写表 ---------------------------------------------------------- */

#define VP_MAX_FRAMES     16u                  /* 每段的帧数上限：MF 向量最多 4 帧，I_PCM 每段 2 帧 */
#define VP_MAX_PLANS      6u                   /* 两种 I_PCM 尺寸加四段 MF 向量 */
#define VP_DUMP_BASE      0x20000000ull        /* -dump 的假地址起点，在开发板预留区之外、0xFFE00000 之下 */
#define VP_DUMP_RESV_START 0x200000ull         /* 开发板实测的预留区，库按它核对地址 */
#define VP_DUMP_RESV_SIZE  0x10000000ull

static char g_why[640];

static void
VpWhy (const char *Fmt, ...)
{
  va_list Ap;

  va_start(Ap, Fmt);
  vsnprintf(g_why, sizeof(g_why), Fmt, Ap);
  va_end(Ap);
}

/* 一帧的 DXVA 输入与写入私有表的副本。Table 与 SpsPps 只在 -dump -c 时填，供电脑上的单测核对。 */
typedef struct {
  DXVA_PicParams_H264       Pic;
  DXVA_Qmatrix_H264         Qm;
  DXVA_Slice_H264_Short     Slices[VPH_MAX_SLICES];
  uint32_t                  SliceCount;
  int32_t                   Poc;
  uint32_t                  Kind;
  uint32_t                  Idr;
  const uint8_t            *Data;            /* 这一帧提交的码流：只有这一帧的片，每片以 00 00 01 开头（VphPackPicture） */
  uint32_t                  Bytes;           /* 这一帧提交时的码流长度 */
  uint8_t                  *Owned;           /* Data 指向的缓冲，由 VpPlanReset 释放 */
  uint8_t                   Table[RKG_VID_SUB_PRIV_SIZE];
  uint8_t                   SpsPps[VCODEC_H264_SPSPPS_CELL_SIZE];
} VP_PICTURE;

/* 一段码流按解码顺序的每帧。SurfaceFirst 是该段第一帧的表面下标，同一段内的帧依次加一。 */
typedef struct {
  char                      Name[48];        /* TEST 名用的段名，例如 "h264-baseline" */
  char                      CTag[48];        /* 生成 C 数组用的标识符片段 */
  uint32_t                  Width;
  uint32_t                  Height;
  uint32_t                  SurfaceFirst;
  uint32_t                  SurfaceCount;
  uint32_t                  MaxStreamBytes;  /* 码流块的大小：整段码流的长度，不小于任何一帧排好的码流 */
  uint32_t                  FrameCount;
  VP_PICTURE                Frame[VP_MAX_FRAMES];
  VPH_SPS                   Sps;
  VPH_PPS                   Pps;
} VP_PLAN;

static VP_PLAN g_plans[VP_MAX_PLANS];

/* 释放计划里各帧的码流缓冲并清零整份计划。每份计划在重新准备之前经过这里；各组执行完之后 main 调 VpPlansFree。 */
static void
VpPlanReset (VP_PLAN *Plan)
{
  uint32_t I;

  for (I = 0u; (I < Plan->FrameCount) && (I < VP_MAX_FRAMES); I++) {
    free(Plan->Frame[I].Owned);
  }
  memset(Plan, 0, sizeof(*Plan));
}

static void
VpPlansFree (void)
{
  uint32_t I;

  for (I = 0u; I < VP_MAX_PLANS; I++) {
    VpPlanReset(&g_plans[I]);
  }
}

/* 把已收集的片按 VphDecodePicture 解一帧，再按 VphPackPicture 把这一帧的片从 Data 里取出，排成这一帧自己的
   码流缓冲，存进计划。整段码流不能直接提交：解码单元从码流起点自己找片，会解出码流开头的那一帧。返回 1 = 成功 */
static int
VpStorePicture (VP_PLAN *Plan, VPH_DPB *Dpb, const VPH_SPS *Sps, const VPH_PPS *Pps,
                VPH_SLICE *Slices, uint32_t SliceCount, const uint8_t *Data, uint32_t Bytes,
                uint32_t Surface)
{
  VP_PICTURE *P;
  size_t      Need = 0u;
  int         Rc;

  if (Plan->FrameCount >= VP_MAX_FRAMES) {
    VpWhy("the stream has more than %u frames", VP_MAX_FRAMES);
    return 0;
  }
  P = &Plan->Frame[Plan->FrameCount];
  memset(P, 0, sizeof(*P));
  P->SliceCount = SliceCount;
  Rc = VphDecodePicture(Dpb, Sps, Pps, Slices, SliceCount, Surface, &P->Pic, &P->Qm, P->Slices, NULL);
  if (Rc != VPH_OK) {
    VpWhy("VphDecodePicture(frame %u) returned %d", Plan->FrameCount, Rc);
    return 0;
  }
  Rc = VphPackPicture(Data, (size_t)Bytes, P->Slices, SliceCount, NULL, 0u, &Need);
  if ((Rc != VPH_OK) || (Need == 0u)) {
    VpWhy("VphPackPicture(frame %u) returned %d for %u slice(s)", Plan->FrameCount, Rc, SliceCount);
    return 0;
  }
  /* 缓冲按 16 字节向上取整并清 0：硬件读到 align(长度, 16)，-dump 把这一容量交给库，
     库核对填充段全为 0（VCODEC_H264_BUILD_IN.StreamCapacity） */
  P->Owned = (uint8_t *)calloc(1u, (Need + 15u) & ~(size_t)15u);
  if (P->Owned == NULL) {
    VpWhy("calloc(%u) failed for the stream of frame %u", (unsigned)((Need + 15u) & ~(size_t)15u),
          Plan->FrameCount);
    return 0;
  }
  Rc = VphPackPicture(Data, (size_t)Bytes, P->Slices, SliceCount, P->Owned, Need, &Need);
  if (Rc != VPH_OK) {
    VpWhy("VphPackPicture(frame %u) returned %d while writing %u byte(s)", Plan->FrameCount, Rc, (unsigned)Need);
    free(P->Owned);
    P->Owned = NULL;
    return 0;
  }
  P->Data = P->Owned;
  P->Bytes = (uint32_t)Need;
  P->Poc = VphCurrPicPoc(&P->Pic);
  P->Kind = VphSliceTypeKind(Slices[0].SliceType);
  P->Idr = Slices[0].IdrPicFlag;
  Plan->FrameCount++;
  if ((Surface + 1u) > (Plan->SurfaceFirst + Plan->SurfaceCount)) {
    Plan->SurfaceCount = Surface + 1u - Plan->SurfaceFirst;
  }
  return 1;
}

/* 按 Annex B 切 NAL，解析参数集与片头，按帧界把每帧的 DXVA 存进计划。DPB 由调用方给：两种 I_PCM 的
   跳过 P 帧要用同一份 DPB，才能把关键帧当作它的参考。SurfaceFirst 是该段第一帧的表面下标。 */
static int
VpParseInto (VP_PLAN *Plan, const uint8_t *Data, uint32_t Bytes, VPH_DPB *Dpb, uint32_t SurfaceFirst)
{
  uint8_t     *Rbsp;
  size_t       Pos = 0u;
  VPH_NAL      Nal;
  VPH_SLICE    Slices[VPH_MAX_SLICES];
  uint32_t     SliceCount = 0u;
  uint32_t     LocalFrame = 0u;
  VPH_SPS      Sps;
  VPH_PPS      Pps;
  int          HaveSps = 0;
  int          HavePps = 0;

  memset(&Sps, 0, sizeof(Sps));
  memset(&Pps, 0, sizeof(Pps));
  Rbsp = (uint8_t *)malloc((size_t)Bytes + 1u);
  if (Rbsp == NULL) {
    VpWhy("malloc(%u) failed for the RBSP buffer", Bytes);
    return 0;
  }
  while (VphNextNal(Data, (size_t)Bytes, &Pos, &Nal) != 0) {
    uint8_t  Header = Data[Nal.Header];
    uint32_t Type = (uint32_t)(Header & 0x1Fu);
    size_t   RbspBytes = 0u;
    VPH_BITS Bits;

    if (VphUnescape(Data + Nal.Payload, Nal.End - Nal.Payload, Rbsp, (size_t)Bytes + 1u,
                    &RbspBytes) != VPH_OK) {
      VpWhy("NAL type %u: the anti-emulation bytes could not be removed", Type);
      free(Rbsp);
      return 0;
    }
    VphBitsInit(&Bits, Rbsp, RbspBytes);
    if (Type == 7u) {
      if (VphParseSps(&Bits, &Sps) != VPH_OK) {
        VpWhy("SPS parse returned %d", Bits.Err);
        free(Rbsp);
        return 0;
      }
      HaveSps = 1;
    } else if (Type == 8u) {
      if ((HaveSps == 0) || (VphParsePps(&Bits, &Sps, &Pps) != VPH_OK)) {
        VpWhy("PPS parse returned %d (SPS seen: %d)", Bits.Err, HaveSps);
        free(Rbsp);
        return 0;
      }
      HavePps = 1;
    } else if ((Type == 5u) || (Type == 1u)) {
      VPH_SLICE Slice;

      if ((HaveSps == 0) || (HavePps == 0)) {
        VpWhy("a slice appeared before SPS or PPS");
        free(Rbsp);
        return 0;
      }
      if (VphParseSliceHeader(&Bits, &Sps, &Pps, Header, (uint32_t)Nal.StartCode,
                              (uint32_t)(Nal.End - Nal.StartCode), &Slice) != VPH_OK) {
        VpWhy("slice header parse returned %d", Bits.Err);
        free(Rbsp);
        return 0;
      }
      if ((Slice.FirstMbInSlice == 0u) && (SliceCount != 0u)) {
        if (VpStorePicture(Plan, Dpb, &Sps, &Pps, Slices, SliceCount, Data, Bytes,
                           SurfaceFirst + LocalFrame) == 0) {
          free(Rbsp);
          return 0;
        }
        LocalFrame++;
        SliceCount = 0u;
      }
      if (SliceCount >= VPH_MAX_SLICES) {
        VpWhy("frame %u has more than %u slices", LocalFrame, VPH_MAX_SLICES);
        free(Rbsp);
        return 0;
      }
      Slices[SliceCount++] = Slice;
    }
  }
  free(Rbsp);
  if (SliceCount == 0u) {
    VpWhy("the stream ends without a slice");
    return 0;
  }
  if (VpStorePicture(Plan, Dpb, &Sps, &Pps, Slices, SliceCount, Data, Bytes,
                     SurfaceFirst + LocalFrame) == 0) {
    return 0;
  }
  Plan->Sps = Sps;
  Plan->Pps = Pps;
  if (Bytes > Plan->MaxStreamBytes) {
    Plan->MaxStreamBytes = Bytes;
  }
  return 1;
}

/* 生成两种 I_PCM 码流并解成计划：关键帧一帧，全跳过 P 帧一帧。跳过帧共用关键帧的 DPB，
   因此它的参考表指向关键帧的表面。返回 1 = 成功；码流缓冲由调用方释放。 */
static int
VpPcmPrepare (VP_PLAN *Plan, uint32_t Width, uint32_t Height, const char *Name, const char *CTag,
              uint8_t **KeyOut, uint32_t *KeyLenOut, uint8_t **SkipOut, uint32_t *SkipLenOut)
{
  VPG_SEQ  Seq;
  size_t   KeyLen = 0u;
  size_t   SkipLen = 0u;
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  VPH_DPB  Dpb;

  *KeyOut = NULL;
  *SkipOut = NULL;
  *KeyLenOut = 0u;
  *SkipLenOut = 0u;
  VpPlanReset(Plan);
  snprintf(Plan->Name, sizeof(Plan->Name), "%s", Name);
  snprintf(Plan->CTag, sizeof(Plan->CTag), "%s", CTag);
  Plan->Width = Width;
  Plan->Height = Height;
  Plan->SurfaceFirst = 0u;
  if (VpgSeqInit(&Seq, Width, Height) != VPG_OK) {
    VpWhy("the I_PCM size %ux%u is not supported (the width must be a multiple of 16)", Width, Height);
    return 0;
  }
  (void)VpgBuildKeyframe(&Seq, NULL, 0u, &KeyLen);
  (void)VpgBuildSkip(&Seq, NULL, 0u, &SkipLen);
  Key = (uint8_t *)malloc(KeyLen);
  Skip = (uint8_t *)malloc(SkipLen);
  if ((Key == NULL) || (Skip == NULL)) {
    VpWhy("malloc failed for the I_PCM streams (%u and %u bytes)", (unsigned)KeyLen, (unsigned)SkipLen);
    free(Key);
    free(Skip);
    return 0;
  }
  if (VpgBuildKeyframe(&Seq, Key, KeyLen, &KeyLen) != VPG_OK) {
    VpWhy("the keyframe writer reported a buffer error");
    goto Fail;
  }
  if (VpgBuildSkip(&Seq, Skip, SkipLen, &SkipLen) != VPG_OK) {
    VpWhy("the skip-frame writer reported a buffer error");
    goto Fail;
  }
  VphDpbInit(&Dpb);
  if (VpParseInto(Plan, Key, (uint32_t)KeyLen, &Dpb, 0u) == 0) {
    goto Fail;
  }
  /* 跳过帧的表面与关键帧不同：硬件读参考表面、写当前表面 */
  if (VpParseInto(Plan, Skip, (uint32_t)SkipLen, &Dpb, 1u) == 0) {
    goto Fail;
  }
  if (Plan->FrameCount != 2u) {
    VpWhy("the I_PCM streams produced %u frame(s), expected 2", Plan->FrameCount);
    goto Fail;
  }
  *KeyOut = Key;
  *SkipOut = Skip;
  *KeyLenOut = (uint32_t)KeyLen;
  *SkipLenOut = (uint32_t)SkipLen;
  Plan->SurfaceCount = 2u;
  return 1;

Fail:
  free(Key);
  free(Skip);
  return 0;
}

/* MF 向量的一段解成计划。 */
static int
VpVectorPrepare (VP_PLAN *Plan, const VDV_SEGMENT *Seg)
{
  VPH_DPB Dpb;
  size_t  I;

  VpPlanReset(Plan);
  snprintf(Plan->Name, sizeof(Plan->Name), "h264-%s", Seg->Name);
  snprintf(Plan->CTag, sizeof(Plan->CTag), "h264_%s", Seg->Name);
  for (I = 0u; I < strlen(Plan->CTag); I++) {
    if (Plan->CTag[I] == '-') {
      Plan->CTag[I] = '_';
    }
  }
  Plan->Width = Seg->Width;
  Plan->Height = Seg->Height;
  Plan->SurfaceFirst = 0u;
  Plan->MaxStreamBytes = (uint32_t)Seg->Bytes;
  VphDpbInit(&Dpb);
  return VpParseInto(Plan, Seg->Data, (uint32_t)Seg->Bytes, &Dpb, 0u);
}

/* 打包的 NV12 期望值：亮度是 VpgLumaSample(x,y,0)，色度每个 2x2 块一个 U、一个 V，
   按 NV12 的次序 U、V 交错。调用方释放。 */
static uint8_t *
VpPcmExpected (uint32_t Width, uint32_t Height)
{
  uint8_t *Buf = (uint8_t *)malloc((size_t)Width * Height + (size_t)Width * (Height / 2u));
  uint8_t *P;
  uint32_t X;
  uint32_t Y;

  if (Buf == NULL) {
    return NULL;
  }
  P = Buf;
  for (Y = 0u; Y < Height; Y++) {
    for (X = 0u; X < Width; X++) {
      *P++ = VpgLumaSample(X, Y, 0u);
    }
  }
  for (Y = 0u; Y < (Height / 2u); Y++) {
    for (X = 0u; X < (Width / 2u); X++) {
      *P++ = VpgChromaU(X, Y);
      *P++ = VpgChromaV(X, Y);
    }
  }
  return Buf;
}

/* 按显示顺序表找到解码顺序为 DecodeIndex 的那一帧的 CRC32 与显示序号（即源图样的帧号）。找到返回 1 */
static int
VpVectorCrc (const VDV_SEGMENT *Seg, uint32_t DecodeIndex, uint32_t *Crc, uint32_t *Display)
{
  uint32_t I;

  for (I = 0u; I < Seg->FrameCount; I++) {
    if (Seg->Frames[I].DecodeIndex == DecodeIndex) {
      *Crc = Seg->Frames[I].Crc32;
      *Display = I;
      return 1;
    }
  }
  return 0;
}

#include "vdecprobe_dump.h"        /* -dump 的写表；vdecprobe_vp9dec.h 用 VpAlignUp，须在它之前 */

/* ---- 两组：I_PCM 与 MF 向量 ------------------------------------------------------------------------------------- */

/* 重建设备与视频上下文；定义在 vdecprobe_fault.h（-fault 一组），两组在一段开始之前也用它（A->DeviceLost） */
static int VpDeviceRebuild (APP *A, const char *Tag);

/* 一段开始之前：上一次提交回了 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE 时重建设备。系统把那个设备置为出错之后，
   它上面的每次提交都到不了驱动；不重建的话一次失败会让后面所有段都以同一个码失败，看不出它们本身能不能解。
   旧设备上的解码缓冲必须已经拆掉。返回 1 = 不需要重建或重建成功。 */
static int
VpSegmentDevice (APP *A, const char *Tag)
{
  if (A->DeviceLost == 0) {
    return 1;
  }
  Info("%s: an earlier submission returned 0x%08lX (the device is in error); the device is rebuilt before this segment",
       Tag, (unsigned long)(ULONG)VPD_NT_GPU_EXCEPTION);
  return VpDeviceRebuild(A, Tag);
}

/* -frame-gap：一组里每一帧提交之前调用。*Count 是本组已经提交的帧数：第一帧之前不等，其后每帧之前等
   A->FrameGapMs 毫秒（帧是逐帧等完成的，等待落在上一帧完成与下一帧提交之间）。 */
static void
VpFrameGap (APP *A, uint32_t *Count)
{
  if ((A->FrameGapMs != 0u) && (*Count != 0u)) {
    Sleep(A->FrameGapMs);
  }
  (*Count)++;
}

static void
RunPcmGroup (APP *A)
{
  static const struct {
    uint32_t Width;
    uint32_t Height;
    const char *Name;
    const char *CTag;
  } k_sizes[2] = {
    { 176u, 144u, "pcm-176x144", "pcm_176x144" },
    { 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080" },
  };
  uint32_t Size;
  uint32_t Sent = 0u;

  if (A->FrameGapMs != 0u) {
    Info("pcm: each frame after the first is submitted %u ms after the previous one completed (-frame-gap)",
         (unsigned)A->FrameGapMs);
  }
  for (Size = 0u; Size < 2u; Size++) {
    VP_PLAN  *Plan = &g_plans[Size];
    uint8_t  *Key = NULL;
    uint8_t  *Skip = NULL;
    uint32_t  KeyLen = 0u;
    uint32_t  SkipLen = 0u;
    uint8_t  *Expect;
    size_t    ExpectLen;
    char      KeyName[64];
    char      PName[64];
    VPD_DEC   D;
    int       InitOk = 0;
    uint32_t  Frame;

    snprintf(KeyName, sizeof(KeyName), "%s-key", k_sizes[Size].Name);
    snprintf(PName, sizeof(PName), "%s-p", k_sizes[Size].Name);
    if (VpPcmPrepare(Plan, k_sizes[Size].Width, k_sizes[Size].Height, k_sizes[Size].Name,
                     k_sizes[Size].CTag, &Key, &KeyLen, &Skip, &SkipLen) == 0) {
      Info("%s: %s", k_sizes[Size].Name, g_why);
      Test(KeyName, 0, g_why);
      Test(PName, 0, g_why);
      continue;
    }
    ExpectLen = (size_t)k_sizes[Size].Width * k_sizes[Size].Height +
                (size_t)k_sizes[Size].Width * (k_sizes[Size].Height / 2u);
    Expect = VpPcmExpected(k_sizes[Size].Width, k_sizes[Size].Height);
    if (Expect == NULL) {
      Info("%s: malloc(%u) failed for the expected NV12", k_sizes[Size].Name, (unsigned)ExpectLen);
      Test(KeyName, 0, "malloc failed for the expected NV12");
      Test(PName, 0, "malloc failed for the expected NV12");
      free(Key);
      free(Skip);
      continue;
    }
    D.Width = k_sizes[Size].Width;
    D.Height = k_sizes[Size].Height;
    if (VpSegmentDevice(A, k_sizes[Size].Name) == 0) {
      static const char k_lost[] =
        "the device was in error after an earlier frame and could not be rebuilt (see the INFO lines above)";

      Info("%s: the device could not be rebuilt", k_sizes[Size].Name);
      Test(KeyName, 0, k_lost);
      Test(PName, 0, k_lost);
    } else if (VpdDecInit(A, &D, k_sizes[Size].Width, k_sizes[Size].Height, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
      Info("%s: the decode buffers could not be created", k_sizes[Size].Name);
      Test(KeyName, 0, "the decode buffers could not be created (see the INFO lines above)");
      Test(PName, 0, "the decode buffers could not be created (see the INFO lines above)");
    } else {
      InitOk = 1;
    }
    for (Frame = 0u; (InitOk != 0) && (Frame < Plan->FrameCount); Frame++) {
      VPD_FRAME_IN In;

      memset(&In, 0, sizeof(In));
      In.Pic = &Plan->Frame[Frame].Pic;
      In.Qm = &Plan->Frame[Frame].Qm;
      In.Slices = Plan->Frame[Frame].Slices;
      In.SliceCount = Plan->Frame[Frame].SliceCount;
      In.StreamCpu = Plan->Frame[Frame].Data;
      In.StreamLength = Plan->Frame[Frame].Bytes;
      In.TimeoutThreshold = 0u;
      VpFrameGap(A, &Sent);
      VpdFrameTest(A, &D, &In, (Frame == 0u) ? KeyName : PName, Expect, ExpectLen, 0u, 0);
    }
    if (InitOk != 0) {
      VpdDecDestroy(A, &D);
    }
    free(Expect);
    free(Key);
    free(Skip);
  }
}

static void
RunH264Group (APP *A)
{
  VPD_DEC  D;
  uint32_t MaxFrames = 1u;
  uint32_t MaxBytes = 0u;
  uint32_t I;
  uint32_t Sent = 0u;
  int      InitOk;

  if (A->FrameGapMs != 0u) {
    Info("h264: each frame after the first is submitted %u ms after the previous one completed (-frame-gap)",
         (unsigned)A->FrameGapMs);
  }
  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    if (k_vdv_segments[I].FrameCount > MaxFrames) {
      MaxFrames = k_vdv_segments[I].FrameCount;
    }
    if (k_vdv_segments[I].Bytes > MaxBytes) {
      MaxBytes = (uint32_t)k_vdv_segments[I].Bytes;
    }
  }
  if (MaxFrames > VPD_MAX_SURFACES) {
    MaxFrames = VPD_MAX_SURFACES;
  }
  memset(&D, 0, sizeof(D));
  InitOk = VpdDecInit(A, &D, k_vdv_segments[0].Width, k_vdv_segments[0].Height, 1u, 8u, 1u, MaxBytes, MaxFrames);
  if (InitOk == 0) {
    Info("h264: the decode buffers could not be created");
  }
  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    const VDV_SEGMENT *Seg = &k_vdv_segments[I];
    VP_PLAN *Plan = &g_plans[0];
    uint32_t Frame;

    if (VpVectorPrepare(Plan, Seg) == 0) {
      for (Frame = 0u; Frame < Seg->FrameCount; Frame++) {
        char Name[96];
        snprintf(Name, sizeof(Name), "h264-%s-%u", Seg->Name, Frame);
        Test(Name, 0, g_why);
      }
      continue;
    }
    if ((InitOk != 0) && (A->DeviceLost != 0)) {
      /* 解码缓冲属于旧设备：先拆，再重建设备，再按同样的尺寸建一份 */
      char Tag[96];

      snprintf(Tag, sizeof(Tag), "h264-%s", Seg->Name);
      VpdDecDestroy(A, &D);
      InitOk = 0;
      if (VpSegmentDevice(A, Tag) != 0) {
        memset(&D, 0, sizeof(D));
        InitOk = VpdDecInit(A, &D, k_vdv_segments[0].Width, k_vdv_segments[0].Height, 1u, 8u, 1u, MaxBytes, MaxFrames);
      }
      if (InitOk == 0) {
        Info("%s: the device or the decode buffers could not be rebuilt", Tag);
      }
    }
    if (InitOk == 0) {
      for (Frame = 0u; Frame < Seg->FrameCount; Frame++) {
        char Name[96];
        snprintf(Name, sizeof(Name), "h264-%s-%u", Seg->Name, Frame);
        Test(Name, 0, "the decode buffers could not be created (see the INFO lines above)");
      }
      continue;
    }
    for (Frame = 0u; Frame < Plan->FrameCount; Frame++) {
      VPD_FRAME_IN In;
      uint32_t     Crc = 0u;
      uint32_t     Display = 0u;
      char         Name[96];

      snprintf(Name, sizeof(Name), "h264-%s-%u", Seg->Name, Frame);
      if (VpVectorCrc(Seg, Frame, &Crc, &Display) == 0) {
        Test(Name, 0, "the vector header has no frame with this decode index");
        continue;
      }
      memset(&In, 0, sizeof(In));
      In.Pic = &Plan->Frame[Frame].Pic;
      In.Qm = &Plan->Frame[Frame].Qm;
      In.Slices = Plan->Frame[Frame].Slices;
      In.SliceCount = Plan->Frame[Frame].SliceCount;
      In.StreamCpu = Plan->Frame[Frame].Data;
      In.StreamLength = Plan->Frame[Frame].Bytes;
      In.TimeoutThreshold = 0u;
      In.HavePattern = 1;          /* 各段都由 vdecvecgen 的源图样编出，显示序号即图样的帧号 */
      In.PatternFrame = Display;
      VpFrameGap(A, &Sent);
      VpdFrameTest(A, &D, &In, Name, NULL, 0u, Crc, 1);
    }
  }
  if (InitOk != 0) {
    VpdDecDestroy(A, &D);
  }
}

#include "vdecprobe_vp9dec.h"     /* VP9 的提交路径与 -vp9 组；用 VpSegmentDevice 与 VpAlignUp，放在它们之后 */
#include "vdecprobe_hevcdec.h"    /* HEVC 的提交路径与 -hevc 组；用 VpSegmentDevice，放在它之后 */

/* ---- -fault：页错误与硬件超时 ----------------------------------------------------------------------------------- */

/* vdecprobe_av1.h 的纯函数 VpaRefusedLine 在这里就要用（本段在 vdecprobe_av1dec.h 之前包含），单独包含一次；
   那个头有包含保护，后面经 av1dec.h 再包含一次不重复展开。 */
#include "vdecprobe_av1.h"

#include "vdecprobe_fault.h"       /* -fault、-etwfault、-enginetdr；vdecprobe_av1dec.h 用 VpFindUnmapped，须在它之前 */

#include "vdecprobe_av1dec.h"     /* AV1 的节点 2 提交路径与 -av1、-av1fault 组；用 VpFindUnmapped 与 VpWaitStepLine */

#include "vdecprobe_vlunit.h"     /* VDPU121 与 rkjpegd 两个单元的直接提交公共段；用 VpDeviceRebuild 与 dec.h 的块函数 */
#include "vdecprobe_vp8.h"        /* VP8 的 Host 解析、-vp8 组与 -dump 的 VP8 部分；MD5 取 av1.h */
#include "vdecprobe_jpeg.h"       /* JPEG 的 Host 解析、-jpeg 与 -jpegreject 组、-dump 的 JPEG 部分 */

#include "vdecprobe_mcore.h"      /* 两核组：设备段用 VpDeviceRebuild、VpVectorPrepare 与帧函数的两半；纯逻辑段由 vdecprobe_test_probe.c 单独包含 */

#include "vdecprobe_conffile.h"   /* 一致性码流的建段与 -scan；用上面各组的 -dump 取址函数与写表入口 */

#include "vdecprobe_confrun.h"    /* 一致性码流经系统视频接口解码时的共用帧循环（-via）；参照的读入 VcrExpectLoad 直通方式也用 */

#include "vdecprobe_mpegdec.h"    /* MPEG-1/2 与 MPEG-4 Part 2：-mpeg2、-mpeg1、-mpeg4 的 VDPU121 直接提交与 -dump 的 MPEG 部分、四个开关的登记 */

#include "vdecprobe_filedec.h"     /* -file 解码与 -h264conf；用 conffile.h、confrun.h、mpegdec.h，须在它们之后 */

/* ---- -dump 的入口 ----------------------------------------------------------------------------------------------- */

static int
VpDumpOpen (APP *A, VP_PLAN *Plans, uint32_t PlanCount)
{
  FILE    *C = NULL;
  uint32_t P;
  int      Ok = 1;

  if (A->DumpFile[0] != '\0') {
    C = fopen(A->DumpFile, "wb");
    if (C == NULL) {
      Info("dump: cannot open %s for writing", A->DumpFile);
      return 0;
    }
    fprintf(C, "/*\n"
               " * Copyright © 2026 Meari\n"
               " * SPDX-License-Identifier: MIT\n"
               " */\n\n"
               "/*\n"
               " * 由 vdecprobe -dump -c 生成，不要手改。\n"
               " * 每段的地址、每帧的 DXVA 输入、写表与 SPS/PPS 格；地址从 0x%llX 起，每块之间按 4 KiB 对齐。\n"
               " * 生成这个文件的探针用最终的解码寄存器库出表；vcodec_h264_vectors_test.c 按这些数组\n"
               " * 重建同一份输入，再逐帧与库的输出核对。\n"
               " */\n\n"
               "#ifndef VCODEC_H264_VECTORS_DATA_H\n"
               "#define VCODEC_H264_VECTORS_DATA_H\n\n"
               "#include <stdint.h>\n"
               "#include <windows.h>\n"
               "#include <dxva.h>\n"
               "#include <rk3588gpu_wddm.h>\n"
               "#include <vcodec_h264.h>\n\n", (unsigned long long)VP_DUMP_BASE);
    for (P = 0u; P < PlanCount; P++) {
      if (VpDumpPlan(&Plans[P], C, A->DumpMem) == 0) {
        Ok = 0;
      }
    }
    fprintf(C, "#endif /* VCODEC_H264_VECTORS_DATA_H */\n");
    fclose(C);
  } else {
    for (P = 0u; P < PlanCount; P++) {
      if (VpDumpPlan(&Plans[P], NULL, A->DumpMem) == 0) {
        Ok = 0;
      }
    }
  }
  return Ok;
}

static void
VpDumpAll (APP *A)
{
  VP_PLAN *Plans = g_plans;
  uint8_t *Key = NULL;
  uint8_t *Skip = NULL;
  uint8_t *Keep[4];
  uint32_t KeepCount = 0u;
  uint32_t KeyLen = 0u;
  uint32_t SkipLen = 0u;
  uint32_t Count = 0u;
  uint32_t I;
  int      Ok = 1;

  if (VpPcmPrepare(&Plans[Count], 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip,
                   &SkipLen) == 0) {
    Info("dump: pcm-176x144: %s", g_why);
    Ok = 0;
  } else {
    Keep[KeepCount++] = Key;
    Keep[KeepCount++] = Skip;
    Count++;
  }
  Key = NULL;
  Skip = NULL;
  if (VpPcmPrepare(&Plans[Count], 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080", &Key, &KeyLen, &Skip,
                   &SkipLen) == 0) {
    Info("dump: pcm-1920x1080: %s", g_why);
    Ok = 0;
  } else {
    Keep[KeepCount++] = Key;
    Keep[KeepCount++] = Skip;
    Count++;
  }
  for (I = 0u; I < VDV_SEGMENT_COUNT; I++) {
    if (Count >= VP_MAX_PLANS) {
      Info("dump: %u plans prepared, the probe holds at most %u", Count, VP_MAX_PLANS);
      Ok = 0;
      break;
    }
    if (VpVectorPrepare(&Plans[Count], &k_vdv_segments[I]) == 0) {
      Info("dump: h264-%s: %s", k_vdv_segments[I].Name, g_why);
      Ok = 0;
    } else {
      Count++;
    }
  }
  if (Ok != 0) {
    Ok = VpDumpOpen(A, Plans, Count);
  }
  /* VP9 各段照假地址出写表，-c 时另写数据文件（vdecprobe_vp9dec.h）；H.264 的部分在上面保持原样 */
  if (Vp9DumpOpen(A) == 0) {
    Ok = 0;
  }
  /* HEVC 各段照同一套假地址出写表，-c 时另写 vcodec_hevc_vectors_data.h（vdecprobe_hevcdec.h） */
  if (VpdhDumpOpen(A) == 0) {
    Ok = 0;
  }
  /* AV1 各段照同一套假地址出写表，-c 时另写 vcodec_av1_vectors_data.h（vdecprobe_av1dec.h） */
  if (Vpda1DumpOpen(A) == 0) {
    Ok = 0;
  }
  /* MPEG-1/2 与 MPEG-4 各次运行照假地址出写表（vdecprobe_mpegdec.h） */
  if (VlkDumpOpen(A) == 0) {
    Ok = 0;
  }
  /* VP8 与 JPEG 各帧照假地址过库，只写摘要行，-c 时不写数据文件（vdecprobe_vp8.h、vdecprobe_jpeg.h） */
  if (Vp8DumpOpen(A) == 0) {
    Ok = 0;
  }
  if (VpjDumpOpen(A) == 0) {
    Ok = 0;
  }
  /* 各帧的码流已排进各自的缓冲（VP_PICTURE.Owned，由 VpPlansFree 释放）；这里释放生成的 I_PCM 整段码流 */
  for (I = 0u; I < KeepCount; I++) {
    free(Keep[I]);
  }
  if (Ok == 0) {
    Test("dump", 0, "the dump could not produce every frame (see the INFO lines above)");
  }
}

/* ---- 写表 ------------------------------------------------------------------------------------------------------ */

static void
Ent (RKG_VID_SUB_PRIV *Sp, uint16_t Reg, uint16_t Flags, uint32_t Value)
{
  Sp->Entry[Sp->Count].Reg = Reg;
  Sp->Entry[Sp->Count].Flags = Flags;
  Sp->Entry[Sp->Count].Value = Value;
  Sp->Count++;
}

/* 合法的头 */
static void
BuildHeader (RKG_VID_SUB_PRIV *Sp)
{
  memset(Sp, 0, sizeof(*Sp));
  Sp->Magic = RKG_VID_SUB_PRIV_MAGIC;
  Sp->Version = RKG_VID_SUB_PRIV_VERSION;
  Sp->Unit = RKG_VID_SUB_UNIT_VDPU381;
  Sp->Format = RKG_VID_SUB_FMT_H264;
  Sp->Count = 0;
  Sp->Flags = 0;
}

/* 拒绝规则（docs/video/engine/validation/reference.md 的原因码） */
typedef enum {
  REJ_MAGIC = 0,
  REJ_VERSION,
  REJ_UNIT,
  REJ_FORMAT,
  REJ_COUNT,
  REJ_ALIGN,
  REJ_RANGE,
  REJ_KERNEL,
  REJ_DUP,
  REJ_FLAGS_ENTRY,
  REJ_FLAGS_HEADER,
  REJ_IOVA_HI,
  REJ_IOVA_RESV,
  REJ_TOTAL
} REJKIND;

typedef struct {
  const char *Name;      /* TEST 名 */
  const char *Want;      /* 日志里应出现的原文片段（本次之内） */
  const char *NoLine;    /* 非空时改判"本步没有出现这一片段"，此时 Want 应为 NULL */
  const char *Why;       /* 判据的说明，进 INFO 行 */
} REJCASE;

/* 每条只违反一条规则；条目都落在允许区间里，除了那一条。
   每张表 Count 不为 0（reject_kernel 用 0x028，其余按各自规则选寄存器）：DmaBufferSize 为 0 且 Count 为 0 时
   驱动先走空提交分支、不进校验，那样的表不会被拒，原因行也就不会出现（见 design.md 的"四条接口事实"第 4 条）。 */
static void
BuildReject (REJKIND Kind, RKG_VID_SUB_PRIV *Sp)
{
  BuildHeader(Sp);
  switch (Kind) {
  case REJ_MAGIC:                                 /* 原因码 0：别的本驱动魔数（'VKGR' 是上下文的） */
    Sp->Magic = RKG_VID_CTX_PRIV_MAGIC;
    Ent(Sp, 0x020, 0, 1);
    break;
  case REJ_VERSION:                               /* 原因码 1 */
    Sp->Version = 2;
    Ent(Sp, 0x020, 0, 1);
    break;
  case REJ_UNIT:                                  /* 原因码 2 */
    Sp->Unit = 0;
    Ent(Sp, 0x020, 0, 1);
    break;
  case REJ_FORMAT:                                /* 原因码 3：0（HEVC）、1（H.264）与 2（VP9）都合法，取 3 */
    Sp->Format = 3;
    Ent(Sp, 0x020, 0, 1);
    break;
  case REJ_COUNT:                                 /* 原因码 4：超上限不截断 */
    Sp->Count = (uint16_t)(RKG_VID_SUB_MAX_ENTRIES + 1u);
    break;
  case REJ_ALIGN:                                 /* 原因码 5：Reg 不是 4 的倍数 */
    Ent(Sp, 0x022, 0, 1);
    break;
  case REJ_RANGE:                                 /* 原因码 6：0x458 以上 */
    Ent(Sp, 0x45C, 0, 1);
    break;
  case REJ_KERNEL:                                /* 原因码 7：启动位 0x028（种类 start） */
    Ent(Sp, 0x028, 0, 1);
    break;
  case REJ_DUP:                                   /* 原因码 8：同一 Reg 两次（0x020 在允许区间） */
    Ent(Sp, 0x020, 0, 1);
    Ent(Sp, 0x020, 0, 2);
    break;
  case REJ_FLAGS_ENTRY:                           /* 原因码 9（条目来源）：保留位置了非 0 */
    Ent(Sp, 0x020, 0x0002, 1);
    break;
  case REJ_FLAGS_HEADER:                          /* 原因码 9（头来源）：条目全合法 */
    Sp->Flags = 1;
    Ent(Sp, 0x020, 0, 1);
    break;
  case REJ_IOVA_HI:                               /* 原因码 10：地址不小于 0xFFE00000 */
    Ent(Sp, 0x200, RKG_VID_REG_F_IOVA, 0xFFE00000u);
    break;
  case REJ_IOVA_RESV:                             /* 原因码 11：地址落在本进程的预留区（2 MiB 起 256 MiB 之内） */
    Ent(Sp, 0x200, RKG_VID_REG_F_IOVA, 0x00800000u);
    break;
  default:
    break;
  }
}

static REJCASE g_rej[REJ_TOTAL] = {
  { "reject_magic",        "!= 'WKGR'",                       NULL, "reason 0: header magic" },
  { "reject_version",      "version 2 != 1",                   NULL, "reason 1: header version" },
  { "reject_unit",         "!= 1 (VDPU381)",                   NULL, "reason 2: unit number" },
  { "reject_format",       "(HEVC = 0, H.264 = 1, VP9 = 2)",    NULL, "reason 3: format number" },
  { "reject_count",        "> 384",                            NULL, "reason 4: entry count over the cap" },
  { "reject_align",        "not 4-byte aligned",               NULL, "reason 5: register offset not 4-byte aligned" },
  { "reject_range",        "> 0x458",                          NULL, "reason 6: register offset out of range" },
  { "reject_kernel",       "is kernel-owned (start)",          NULL, "reason 7: kernel-owned register 0x028" },
  { "reject_dup",          "at entry ",                        NULL, "reason 8: the same register twice" },
  { "reject_flags_entry",  " flags 0x2",                       NULL, "reason 9 from an entry: reserved flag bits" },
  /* 头来源的码 9：码 9 每个进程只写一行，上一例已经写掉，本步不能靠那一行。判据是"本步没有作业开始行"
     （头的 Flags 被忽略时条目的 0x020 全部合法，作业会启动并写出一行 vdec: job %u start: pid ...），
     并且本步要有提交到了驱动的证据：本步写出的原因行，或 Escape 0xE08 的 Reject 计数加一 */
  { "reject_flags_header", NULL,                               " start: pid ",
    "reason 9 from the header: the submission must not reach the write table" },
  { "reject_iova_hi",      ">= 0xFFE00000",                    NULL, "reason 10: address at or above 0xFFE00000" },
  { "reject_iova_resv",    "in reservation [",                 NULL, "reason 11: address inside the process reservation" },
};

/* ---- 测试组 ---------------------------------------------------------------------------------------------------- */

/* 一张被拒的写表：提交回 SUCCESS + 日志里有这一条原因（进程正常，后面的提交还会执行）。
   C->NoLine 非空的那一例另判：本步没有作业开始行，且本步有提交到了驱动的证据（本步写出的原因行，或 Reject 计数加一） */
static void
RunRejectCase (APP *A, int Kind)
{
  RKG_VID_SUB_PRIV Sp;
  REJCASE         *C = &g_rej[Kind];
  const char      *Hit;
  int              Seen;
  int              Earlier = 0;
  STEPCOUNT        Cnt;
  char             Why[512];

  BuildReject((REJKIND)Kind, &Sp);
  if (C->NoLine != NULL) {
    RunStep(A, C->Name, &Sp, VP_CMD_BYTES, NULL, &Cnt);
    Why[0] = '\0';
    Hit = LineFind(A, A->Step, "vdec: job ", C->NoLine, 1);
    if (A->StepNt != 0) {
      snprintf(Why, sizeof(Why), "submit returned %s; a refused submission must return STATUS_SUCCESS",
               NtStr(A->StepNt));
    } else if (Hit != NULL) {
      snprintf(Why, sizeof(Why), "the job started (\"%s\"): the header Flags was ignored and the write table "
               "ran", OneLine(Hit));
    } else if (Cnt.Have0 == 0 || Cnt.Have1 == 0) {
      snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE is not readable, so this step has no evidence that the "
               "submission reached the driver (no job start line and no reason line of its own)");
    } else if ((Cnt.FenceOk == 0) && (LineFind(A, A->Step, "vdec: submit ", " flags 0x", 1) == NULL)) {
      snprintf(Why, sizeof(Why), "the submission completion fence failed at the %s stage (nt=%s wait=0x%lX) and "
               "no reason line appeared; the reject counter cannot be attributed to this submission",
               (Cnt.FenceStage != NULL) ? Cnt.FenceStage : "not attempted", NtStr(Cnt.FenceNt),
               (unsigned long)Cnt.FenceWait);
    } else if ((VpRejectAdvanced(Cnt.Reject0, Cnt.Reject1) == 0) &&
               (LineFind(A, A->Step, "vdec: submit ", " flags 0x", 1) == NULL)) {
      snprintf(Why, sizeof(Why), "after completion fence 1, the reject counter went from %u to %u instead of exactly "
               "+1 and no reason line appeared; the change cannot be attributed to this submission", Cnt.Reject0,
               Cnt.Reject1);
    }
    Test(C->Name, (Why[0] == '\0') ? 1 : 0, Why);
    if (Why[0] == '\0') {
      Info("%s: no job start line in this step; the reject counter went from %u to %u; the reason-9 line is written "
           "once per process and is not used here", C->Name, Cnt.Reject0, Cnt.Reject1);
    }
    return;
  }
  RunStep(A, C->Name, &Sp, VP_CMD_BYTES, C->Want, NULL);
  Seen = SawSince(A, C->Want, &Earlier);
  Why[0] = '\0';             /* 找到了就带空说明判 PASS：这是栈变量，不写它会把栈上残渣当失败原因打出来 */
  if (A->StepNt != 0) {
    snprintf(Why, sizeof(Why), "submit returned %s; a refused submission must return STATUS_SUCCESS", NtStr(A->StepNt));
  } else if (Seen == 0) {
    snprintf(Why, sizeof(Why), "no log line with \"%s\" (see docs/video/engine/validation/reference.md section 2)%s",
             C->Want, (Kind == (int)REJ_IOVA_RESV) ?
             "; a process without a kernel reservation (ResvSize = 0) cannot be rejected by this rule" : "");
  }
  Test(C->Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Info("%s: %s; the log line was %s", C->Name, C->Why,
         (Earlier != 0) ? "written by an earlier submission of this process (one line per reason, per process)" :
         "written now");
  }
}

/* 0 字节命令缓冲的提交：开发板实测 dxgkrnl 受理（返回 0）但不下发，驱动里的空提交那一档从用户态测不到。
   本项核对这条结论：提交返回 0、Escape 0xE08 的 Submit 计数不动、本步日志没有 vdec: submit 行。
   计数动了说明 dxgkrnl 下发了 0 字节的提交，那时空提交分支才测得到，本项的判据要改回按 empty submission 判。 */
static void
RunEmptyNonexec (APP *A, const char *Name)
{
  RKG_VID_SUB_PRIV Sp;
  STEPCOUNT        Cnt;
  const char      *Hit;
  char             Why[512];

  BuildHeader(&Sp);
  RunStep(A, Name, &Sp, 0, NULL, &Cnt);
  Why[0] = '\0';
  Hit = LineFind(A, A->Step, "vdec: submit ", "", 1);
  if (A->StepNt != 0) {
    snprintf(Why, sizeof(Why), "submit returned %s; a 0-byte command buffer must be accepted by dxgkrnl "
             "(STATUS_SUCCESS) even though it is not dispatched", NtStr(A->StepNt));
  } else if (Cnt.Have0 == 0 || Cnt.Have1 == 0) {
    snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE is not readable, so this item cannot tell whether the "
             "submission was dispatched");
  } else if (Cnt.Submit1 != Cnt.Submit0) {
    snprintf(Why, sizeof(Why), "the submit counter went from %u to %u: dxgkrnl dispatched the 0-byte submission; "
             "the conclusion in design.md no longer holds and this item must judge the empty-submission line again",
             Cnt.Submit0, Cnt.Submit1);
  } else if (Hit != NULL) {
    snprintf(Why, sizeof(Why), "the log has \"%s\" although the submit counter did not move", OneLine(Hit));
  }
  Test(Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Info("%s: 0-byte command buffer accepted and not dispatched (submit counter stays %u); the driver's "
         "empty-submission branch cannot be reached from user mode through D3DKMTSubmitCommand", Name, Cnt.Submit0);
  }
}

/* 只写内核自管寄存器的写表（0x028 启动位）：校验拒绝，同样 NOEXEC —— 仍然回 SUCCESS、按序完成 */
static void
RunEmptyKernelOwned (APP *A, const char *Name)
{
  RKG_VID_SUB_PRIV Sp;
  int              Seen;
  int              Earlier = 0;
  char             Why[512];

  BuildHeader(&Sp);
  Ent(&Sp, 0x028, 0, 1);
  RunStep(A, Name, &Sp, VP_CMD_BYTES, "is kernel-owned (start)", NULL);
  Seen = SawSince(A, "is kernel-owned (start)", &Earlier);
  Why[0] = '\0';
  if (A->StepNt != 0) {
    snprintf(Why, sizeof(Why), "submit returned %s; a refused submission must return STATUS_SUCCESS", NtStr(A->StepNt));
  } else if (Seen == 0) {
    snprintf(Why, sizeof(Why), "no \"is kernel-owned (start)\" line: a table that only writes kernel-owned registers "
             "must be refused by the write-table validation");
  }
  Test(Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Info("%s: refused by the write-table validation; the log line was %s", Name,
         (Earlier != 0) ? "written by an earlier submission of this process (one line per reason, per process)" :
         "written now");
  }
}

/* 再交一张只写 0x028 的表：前两次提交之后提交入口仍然可用。原因行每个进程只写一次，本项先等本次提交的
   监视栅栏，再判 Escape 0xE08 的 Reject 计数恰好多 1，且本步没有作业开始行。 */
static void
RunEmptyAgain (APP *A, const char *Name)
{
  RKG_VID_SUB_PRIV Sp;
  STEPCOUNT        Cnt;
  const char      *Hit;
  char             Why[512];

  BuildHeader(&Sp);
  Ent(&Sp, 0x028, 0, 1);
  RunStep(A, Name, &Sp, VP_CMD_BYTES, NULL, &Cnt);
  Why[0] = '\0';
  Hit = LineFind(A, A->Step, "vdec: job ", " start: pid ", 1);
  if (A->StepNt != 0) {
    snprintf(Why, sizeof(Why), "submit returned %s; a refused submission must return STATUS_SUCCESS", NtStr(A->StepNt));
  } else if (Hit != NULL) {
    snprintf(Why, sizeof(Why), "the job started (\"%s\"): the kernel-owned register was accepted", OneLine(Hit));
  } else if ((Cnt.FenceAttempted == 0) || (Cnt.FenceOk == 0)) {
    snprintf(Why, sizeof(Why), "the submission completion fence failed at the %s stage (nt=%s wait=0x%lX); "
             "the reject counter cannot be attributed to this submission",
             (Cnt.FenceStage != NULL) ? Cnt.FenceStage : "not attempted", NtStr(Cnt.FenceNt),
             (unsigned long)Cnt.FenceWait);
  } else if (Cnt.Have0 == 0 || Cnt.Have1 == 0) {
    snprintf(Why, sizeof(Why), "Escape 0xE08 VIDEO_STATE is not readable, so this step has no evidence that the "
             "submission reached the driver");
  } else if (VpRejectAdvanced(Cnt.Reject0, Cnt.Reject1) == 0) {
    snprintf(Why, sizeof(Why), "after completion fence 1, the reject counter went from %u to %u instead of exactly "
             "+1; the change cannot be attributed to this submission", Cnt.Reject0, Cnt.Reject1);
  }
  Test(Name, (Why[0] == '\0') ? 1 : 0, Why);
  if (Why[0] == '\0') {
    Info("%s: refused again (reject counter %u -> %u); the submission entry still works after the earlier "
         "submissions", Name, Cnt.Reject0, Cnt.Reject1);
  }
}

/* 单元在不在的判定：只看本次运行新增的日志，四种迹象任一出现即失败 */
static void
RunEmptyHealth (APP *A, const char *Name)
{
  static const char *Pre[4] = {                 /* 模块前缀 */
    "vdec: job ",                                /* 作业没起、作业超时 */
    "vdec: engine reset (",                      /* 复位没清完、复位失败 */
    "vdec: engine reset (",
    "vdec: job ",
  };
  static const char *Bad[4] = {                 /* 现象 */
    " not started: waiting for the engine reset", /* 单元没恢复，后面的作业永远起不来 */
    " the queue is not clear",                   /* 复位之后队列没干净 */
    ") failed:",                                 /* engine reset (...) failed：单元标为失效 */
    " timed out",                                /* 作业超时（本组不该有任何作业正在执行） */
  };
  static const char *Why[4] = {
    "a job was not started because the engine still waits for a reset",
    "the reset reported that the queue is not clear, so the unit did not recover",
    "the engine reset failed and the unit is marked broken until the device restarts",
    "a job timed out: the empty group must not start any job",
  };
  char   Msg[640];
  size_t I;

  Msg[0] = '\0';
  for (I = 0; I < 4u; I++) {
    const char *Hit = LineFind(A, A->Run, Pre[I], Bad[I], 0);

    if (Hit != NULL) {
      if (Msg[0] != '\0') {
        strncat(Msg, "; ", sizeof(Msg) - strlen(Msg) - 1u);
      }
      strncat(Msg, Why[I], sizeof(Msg) - strlen(Msg) - 1u);
      Info("%s: log line \"%s\"", Name, OneLine(Hit));
    }
  }
  if (LineFind(A, A->Run, "vdec: engine reset (", " done: ", 0) != NULL) {
    Info("%s: a reset ran and finished during this run (accepted: the job ended or timed out and the unit was "
         "reset)", Name);
  }
  Test(Name, (Msg[0] == '\0') ? 1 : 0, Msg);
}

static void
RunRejectGroup (APP *A)
{
  int Kind;

  for (Kind = 0; Kind < (int)REJ_TOTAL; Kind++) {
    RunRejectCase(A, Kind);
  }
  /* 13 次被拒之后通道还在：再交一张被拒的表，按 Reject 计数判提交到了驱动 */
  RunEmptyAgain(A, "reject_then_again");
}

static void
RunEmptyGroup (APP *A)
{
  RunEmptyNonexec(A, "empty_nonexec");
  RunEmptyKernelOwned(A, "empty_kernel_owned");
  RunEmptyAgain(A, "empty_again");
  RunEmptyHealth(A, "empty_no_reset");
}

/* ---- 入口 ------------------------------------------------------------------------------------------------------ */

#include "vdecprobe_d3d11.h"
#include "vdecprobe_d3d11_vp9.h"   /* -d3d11dec 的 VP9 三项；用 d3d11.h 的辅助函数，放在它之后 */
#include "vdecprobe_d3d11_av1.h"   /* -d3d11caps 的 caps_av1 与 -d3d11dec 的 AV1 三项；另用 av1dec.h 的遍历 */
#include "vdecprobe_d3d11_hevc.h"  /* -d3d11caps 与 -d3d11dec 的 HEVC 与 VP9 profile 2 各项；放在上两个之后 */
#include "vdecprobe_d3d11_conf.h"  /* -via d3d11：一致性码流经 D3D11 视频解码的后端；用 d3d11.h 的辅助函数与 confrun.h 的帧循环 */
#include "vdecprobe_d3d11_vp8.h"   /* -d3d11legacy 的 VP8 一半；用 d3d11.h 的辅助函数与 vp8.h 的 Host 解析 */
#include "vdecprobe_jpegd3d.h"     /* -d3d11caps 的 caps_jpeg 与 -d3d11jpeg 组；用 jpeg.h 的走读与直接提交 */
#include "vdecprobe_mf.h"
#include "vdecprobe_mfjpeg.h"      /* -d3d11mfjpeg 组；用 mf.h 的设备管理器与 jpeg.h 的 WIC 参照 */
/* -d3d11vp 与 -d3d11e2e 组与纯函数见 vdecprobe_vp.h。 */
#include "vdecprobe_vp.h"
/* -d3d9caps、-d3d9dec 与 -d3d9mf 三组见 vdecprobe_d3d9.h（在向量头与 d3d11.h 之后包含：它用它们的表与辅助函数）。 */
#include "vdecprobe_d3d9.h"
/* -d3d9vp 与 -dxvahd 两组见 vdecprobe_d3d9vp.h（在 vdecprobe_d3d9.h 之后包含：它用 VPD9 与 VprYuvToRgb）。 */
#include "vdecprobe_d3d9vp.h"
/* -d3d11legacy 的 MPEG 一半与组入口、-d3d9mpeg2 组见 vdecprobe_mpeg_d3d.h（用 d3d11.h、d3d9.h、vdecprobe_mpegdec.h
   的函数与 vdecprobe_d3d11_vp8.h 的 VP8 一半，因此在它们之后包含）。 */
#include "vdecprobe_mpeg_d3d.h"

/* 节点元数据最多查到节点序 15：本驱动最多报 4 个节点，余量留给以后的单元。 */
#define VP_NODE_SCAN_MAX 16u

/* 不给 -expect-av1 时，D3D11 与 D3D9 各组运行前推一次 AV1 期望：打开本驱动的适配器（-Luid 或枚举里第一个），
   先查节点 0 确认 KMTQAITYPE_NODEMETADATA 可读，再按节点序 1、2、3…… 查到第一个查不到的为止，写一行 INFO
   列出各节点序的名字与引擎类型，交 VpAv1ExpectFromNodes 判。回 1 = 期望报出；0 = 期望不报；-1 = 打不开适配器
   或节点 0 查不到，写一行原因，调用方保留 -1（D3D9 按 VIDEO_STATE 的 Nodes 判，D3D11 不判有无）。
   适配器查完即关，A 的 hAdapter 清零：各组自己按所选适配器的 LUID 另开。 */
static int
VpAv1ExpectQuery (APP *A, const char *LuidArg)
{
  VPD_NODE            Nodes[VP_NODE_SCAN_MAX];
  char                Names[VP_NODE_SCAN_MAX][64];
  char                List[512];
  size_t              Len = 0;
  unsigned            Count = 0u;
  UINT                Ord;
  int                 Expect = -1;
  D3DKMT_CLOSEADAPTER C;

  A->hAdapter = 0;
  if (OpenAdapter(A, LuidArg) == 0) {
    Info("av1: -expect-av1 is not given and no adapter of this driver could be opened to read KMTQAITYPE_NODEMETADATA; "
         "AV1 is judged without the node names (D3D9: by the VIDEO_STATE node count, D3D11: not judged)");
    Expect = -1;
    goto Close;
  }
  if (QueryNode(A, 0, NULL, 0, NULL) == 0) {
    Info("av1: -expect-av1 is not given and KMTQAITYPE_NODEMETADATA is not readable for node 0; AV1 is judged without "
         "the node names (D3D9: by the VIDEO_STATE node count, D3D11: not judged)");
    goto Close;
  }
  List[0] = '\0';
  for (Ord = 1u; Ord < VP_NODE_SCAN_MAX; Ord++) {
    UINT Eng = 0u;

    if (QueryNode(A, Ord, Names[Count], sizeof(Names[Count]), &Eng) == 0) {
      break;
    }
    Nodes[Count].Name = Names[Count];
    Nodes[Count].EngineType = (uint32_t)Eng;
    if (Len < sizeof(List)) {
      int N = snprintf(List + Len, sizeof(List) - Len, "%snode %u \"%s\" engine type %u", (Count != 0u) ? ", " : "",
                       (unsigned)Ord, Names[Count], (unsigned)Eng);
      Len += (N > 0) ? (size_t)N : 0u;
    }
    Count++;
  }
  Expect = VpAv1ExpectFromNodes(Nodes, Count);
  Info("av1: -expect-av1 is not given; node metadata: %s; AV1 is expected %s (a node named VDPU981 with engine type %u "
       "(VIDEO_DECODE) is %s)", (Count != 0u) ? List : "no node after node 0", (Expect != 0) ? "on" : "off",
       (unsigned)VPD_ENGINE_VIDEO_DECODE, (Expect != 0) ? "present" : "absent");
Close:
  if (A->hAdapter != 0) {                         /* OpenAdapter 按 -Luid 打开而不是本驱动时也留着句柄 */
    memset(&C, 0, sizeof(C));
    C.hAdapter = A->hAdapter;
    (void)D3DKMTCloseAdapter(&C);
  }
  A->hAdapter = 0;
  return Expect;
}

/* -obu 与文件头是否相符：给了 -obu 而文件是 IVF（DKIF）或 Matroska（EBML 头）时打印用法行。
   两种 .obu 的封装扩展名相同、都没有文件头，读法只能由参数给出；反过来 IVF 与 Matroska 由
   文件头认，再给 -obu 就是参数错误。文件打不开时交给建段写原因。 */
static int
VpAv1ObuContainerOk (const char *Path, uint32_t Obu)
{
  FILE       *Fp;
  uint8_t     Head[4];

  if ((Obu == VPA_UNIT_IVF) || (Path[0] == 0)) {
    return 1;
  }
  Fp = fopen (Path, "rb");
  if (Fp == NULL) {
    return 1;
  }
  if (fread (Head, 1u, sizeof (Head), Fp) != sizeof (Head)) {
    fclose (Fp);
    return 1;
  }
  fclose (Fp);
  if (memcmp (Head, "DKIF", 4u) == 0) {
    printf ("vdecprobe: -obu reads an OBU stream, \"%s\" is an IVF file (an IVF stream needs no -obu)\n", Path);
    return 0;
  }
  if ((Head[0] == 0x1Au) && (Head[1] == 0x45u) && (Head[2] == 0xDFu) && (Head[3] == 0xA3u)) {
    printf ("vdecprobe: -obu reads an OBU stream, \"%s\" is a Matroska file (a Matroska stream needs "
            "no -obu)\n", Path);
    return 0;
  }
  return 1;
}

static void
Usage (void)
{
  printf("usage: vdecprobe [-reject] [-empty] [-pcm] [-h264] [-h264conf <dir>] [-vp9] [-hevc] [-av1] [-fault] [-etwfault] [-av1fault] [-mcore] [-mcorelead <jobs>] [-mcorefault] [-rga3] [-rga3reject] [-rga3fault] [-iep2] [-iep2reject] [-iep2fault] [-d3d11caps] [-d3d11dec] [-d3d11mf] [-d3d11vp] [-d3d11e2e] [-d3d9caps] [-d3d9dec] [-d3d9mf] [-d3d9vp] [-dxvahd]\n"
         "                 [-dump [-c <file>] [-mem]] [-vp9-regs <file>] [-file <stream>] [-obu annexb|section5] [-md5 <file>] [-md5all <hex>] [-yuvref <yuv>] [-save <dir>] [-scan [-regs [-mem]]]\n"
         "                 [-via d3d11]\n"
         "                 [-Luid <high>:<low>] [-Timeout <ms>] [-load <seconds>] [-frame-gap <ms>] [-enginetdr]\n"
         "                 [-adapter <index>] [-anyadapter] [-expect-h264 on|off] [-expect-hevc on|off] [-expect-av1 on|off]\n"
         "                 [-expect-vphw on|off] [-expect-video off]\n"
         "                 [-vp8] [-jpeg] [-jpegreject] [-d3d11legacy] [-d3d11jpeg] [-d3d11mfjpeg] [-expect-video jpeg-only]\n"
         "  -vp8      the built-in vp8-own-001..018 streams, first 10 frames each, host-parsed and submitted to the\n"
         "            VDPU121 node; display frames are compared with the expected MD5 (I420 of the native buffer);\n"
         "            with -file a VP80 IVF from disk: every frame of every sub-segment is submitted, hidden frames\n"
         "            (show_frame 0) are not hashed and take no output index\n"
         "  -jpeg     the built-in JPEG images and a 4096x4096 image spliced at run time, host-parsed and submitted\n"
         "            to the RKJPEGD node; the NV12 output must reach 40 dB PSNR against WIC on the CPU; with -file one\n"
         "            JPEG file from disk: one segment of one frame, refused as unsupported when its frame header is\n"
         "            beyond the node (component count, bit depth, size, sampling, scan count, SOF marker), otherwise\n"
         "            decoded and compared with WIC by PSNR\n"
         "  -jpegreject  four images the hardware cannot decode; the register library must refuse each with the\n"
         "            expected reason (no device is opened)\n"
         "  -d3d11legacy  D3D11 video decode of the legacy formats, two halves in one group: the MPEG half (described\n"
         "            with -mpeg2, -mpeg1 and -mpeg4 at the end of this text), then the VP8 half: the -vp8 vectors through\n"
         "            the D3D11 VP8_VLD decoder, same MD5 judgement\n"
         "  -d3d11jpeg  the -jpeg images through the D3D11 MJPEG/JPEG decoders; the output must equal the direct\n"
         "            submission byte for byte (one 4:2:2 image also as YUY2); skipped without a RKJPEGD node\n"
         "  -d3d11mfjpeg  observation group: mf_mjpeg_enum lists the MJPEG decoder MFTs (friendly name, hardware),\n"
         "            mf_mjpeg_d3d11 decodes the built-in Landscape_5.jpg (200x300, 4:2:0) with the first synchronous\n"
         "            one over this device and reads\n"
         "            the JpgDone delta (0: pass with an info line; above 0: 40 dB PSNR against WIC), wic_jpeg decodes\n"
         "            the 4096x4096 image with CLSID_WICJpegDecoder and reads the JpgDone delta; a rkjpegd job\n"
         "            failure (JpgFail, JpgTimeout or JpgFault rising) is a FAIL\n"
         "  -expect-video jpeg-only  only the six MJPEG/JPEG profiles are expected (VideoEnable=0, VideoJpeg=1)\n"
         "  -reject   one write table per rejection rule; every submission must be refused (process stays up)\n"
         "  -empty    0-byte command buffers (accepted, not dispatched) and refused kernel-owned tables\n"
         "  -pcm      I_PCM keyframes and all-skip P frames at 176x144 and 1920x1080, byte-exact output\n"
         "  -h264     the Media Foundation vectors, per-frame CRC32\n"

         "  -h264conf <dir>  the H.264 conformance streams the library has to take: two monochrome\n"
         "            (HPCAMOLQ_BRCM_B, HPCVMOLQ_BRCM_B) and two 10-bit (FREH10-1, FREH10-2), read from\n"
         "            <dir>/<segment>/<stream>; one TEST h264conf-<segment> line per segment: PASS when it\n"
         "            decodes, SKIP with the library reason when the library refuses it (4:2:2, 4:4:4, mono\n"
         "            at 10 bits, FMO), FAIL otherwise; runs alone\n"
         "  -frame-gap <ms> with -pcm or -h264 (not with -file): wait this many milliseconds after each frame\n"
         "            completes before the next one is submitted, 0..10000, default 0 (no wait)\n"
         "  -enginetdr runs alone: queue 32 1920x1080 I_PCM frames on node 1 without waiting, ask the system once\n"
         "            to simulate an engine timeout on node 1 (D3DKMTEscape D3DKMT_ESCAPE_TDRDBGCTRL, ENGINETDR),\n"
         "            wait for the driver's ResetEngine line, rebuild the device and decode one frame; a refused\n"
         "            escape is a SKIP with its NTSTATUS. Never in the default set\n"
         "  -vp9      the built-in VP9 vectors (libvpx conformance streams), one frame per submission;\n"
         "            display frames are compared by CRC32, hidden frames skip the comparison,\n"
         "            show_existing_frame frames are not submitted\n"
         "  -load <seconds> with -vp9 or -rga3: sustain submissions for 1..600 seconds (-vp9 repeats the largest\n"
         "            built-in segment and checks the final frame's CRC; -rga3 loops 128x64 copies to keep RGA3\n"
         "            and PD_VDPU powered, checking readback and guards at start and end)\n"
         "  -hevc     the hardware-encoder HEVC vectors, one frame per submission; every frame is compared\n"
         "            by CRC32 (10-bit output is unpacked from the compact layout into the P010 layout)\n"
         "  -av1      the libaom AV1 vectors, one frame per submission; every display frame is compared by MD5\n"
         "            (10-bit output is read as P010 and shifted right by 6 before the MD5); show_existing_frame\n"
         "            frames are not submitted and are judged by the output of the surface they point at\n"
         "  -av1fault one frame with an unmapped output address (page fault) and one with the hardware timeout\n"
         "            threshold written as 1; each is followed by a rebuild and the first frame of the segment\n"
         "  -file <stream>  with -h264, -hevc, -vp9, -av1, -mpeg1, -mpeg2, -mpeg4 or -vp8: decode this Annex B, WebM/IVF or IVF\n"
         "            file instead of the built-in vectors, hash every output frame by MD5 and write one CONF line;\n"
         "            an MPEG-1/2 elementary stream is walked picture by picture on the host (no vector table),\n"
         "            output in the order of H.262 6.1.1.11 and compared with -yuvref when it is given\n"
         "  -yuvref <yuv>  with -mpeg1 or -mpeg2 and -file: the whole I420 reference of the output frames, one\n"
         "            display-sized frame after the other; every 16x16 luma and 8x8 chroma block sum must stay\n"
         "            within 2 per sample and the frame count must equal the reference's\n"
         "  -obu annexb|section5  with -av1 -file: how the OBUs of an .obu stream are packed: annexb is the\n"
         "            temporal_unit_size, frame_unit_size and obu_length of the appendix, section5 the low-overhead\n"
         "            format of section 5.2; IVF and Matroska streams are read by their file header and take no -obu\n"
         "  -grid     with -av1 -file: every output frame also gets three lines of block digests (\"grid y|u|v\"):\n"
         "            16-bit FNV-1a of each block of samples (I420 bytes), luma blocks of 4, 8, 16... samples so\n"
         "            that at most 2048 blocks are written, chroma blocks half as wide; for locating a mismatch\n"
         "  -rect [d]<n>:<y|u|v>:<x>,<y>,<w>,<h>  with -av1 -file, up to 8 times: write the samples of a rectangle of\n"
         "            output frame n row by row (\"rect\" lines, three hex digits per sample; w <= 128, h <= 256,\n"
         "            coordinates in samples of that plane), for subtracting the reference on the host; with a\n"
         "            leading d (d3:y:...) n is the decode index, so frames that are never shown can be read too\n"
         "  -decmd5   with -av1 -file: every frame given to the hardware, shown or not, also gets a line of three\n"
         "            plane MD5s (\"decoded frame <n> <w>x<h> planes md5\"), for finding the first decoded frame that\n"
         "            differs from a reference decoder; together with -grid that frame's block digests follow\n"
         "  -av1exp gm-mpp|qm-lossless|lf-plane0[,...]  with -av1 -file, for comparison runs only: rewrite each\n"
         "            submitted frame's DXVA before the library sees it. gm-mpp sets the global motion of a reference\n"
         "            to identity when its shear is invalid or the reference is scaled (as the MPP parser does);\n"
         "            qm-lossless writes the three QM levels as 255 when the frame is coded lossless; lf-plane0\n"
         "            zeroes the segment loop filter deltas of a chroma plane whose base level is 0; errres1 (also\n"
         "            with the built-in -av1) sets the error resilient bit of register 5 to 1 on inter frames with\n"
         "            primary_ref_frame 7 and use_ref_frame_mvs 1, where the library writes 0\n"
         "  -via d3d11  with -file and exactly one of -h264, -hevc, -vp9 or -av1: decode the stream through the\n"
         "            D3D11 video decoder of this driver's adapter (another GPU with -anyadapter [-Luid <high>:<low>])\n"
         "            instead of the direct submission and write the same CONF line; takes -md5, -md5all, -obu and\n"
         "            -save, no other test group and none of the direct-submission switches or -expect-*\n"
         "  -md5 <file>  with -file: the per-output-frame MD5 text (libvpx, libaom or one digest per line)\n"
         "  -fault    one page fault with an unmapped output address, the same reason again (one log line),\n"
         "            and reg32 = 1 for a hardware timeout; each is followed by a rebuild or reset and a frame\n"
         "  -etwfault runs alone and is mutually exclusive with -fault: two real faults that pass every KMD\n"
         "            submit check and reach VDPU381, so the hardware itself produces the ETW events. (A) a\n"
         "            176x144 I_PCM keyframe whose luma base is a one-page resident block with an unmapped page\n"
         "            right above it: the unit writes past the page, IOMMU reports a write page fault (the\n"
         "            driver logs the scene and resets the engine for a page fault). (B) the 320x240 single-\n"
         "            slice IDR of the main vector with slice_type changed from 7 to the illegal 10 in one byte:\n"
         "            the unit's own watchdog ends the job after the 1.0 s reg032 floor, the driver reports\n"
         "            (timeout) and resets the engine for a decoder error. Each is followed by the device\n"
         "            rebuild and one 176x144 I_PCM frame compared byte for byte\n"
         "  -mcore    the two decode engines of node 1: two devices with one video context each. Every run\n"
         "            prepares all frames of both contexts, submits the first context's whole segment repeatedly\n"
         "            (at least -mcorelead jobs) and then the second context's once, and only then waits and\n"
         "            compares by CRC32; the VIDEO_STATE counters read before and after every run judge the error\n"
         "            deltas, the starts of both engines and the concurrent starts. Needs Parameters\\VideoDec1=1 and\n"
         "            VIDEO_STATE version 6; runs only when given explicitly, never in the default set\n"
         "  -mcorelead <jobs> with -mcore or -mcorefault only: repeat the first context's segment until at least\n"
         "            this many jobs are submitted, 1..512, default 64\n"
         "  -mcorefault two fault runs with the same two devices (A = main, B = high, 3 frames each) where the\n"
         "            second frame of A writes to an unmapped output address: order AB puts it on vdec0, BA on\n"
         "            vdec1. The bad frame ends as a fault, only its engine is reset, every frame of B passes and\n"
         "            B's device is not put into the error state; A's device is rebuilt after the reset and the\n"
         "            first -mcore run is repeated, whose three items must pass. Same VIDEO_STATE requirement;\n"
         "            runs only when given explicitly, never in the default set\n"
         "  -rga3     the RGA3 video-processing node, two items, runs alone (its own adapter, device, unit-7\n"
         "            context and command buffer; no window, no draw): rga3 copy 128x64 submits one RGBA8888\n"
         "            copy write table from one context and compares the destination byte for byte (a mismatch\n"
         "            is classified UNCHANGED, RB_SWAPPED, ALPHA_ZERO or OTHER with the first differing offset\n"
         "            and bytes); rga3 dual 1280x720 submits 8 tables per context over two contexts alternately\n"
         "            and compares all 16 destinations, judging the Rg1Start and RgMcPairStart deltas of\n"
         "            VIDEO_STATE version 9 when they are readable; the group is a SKIP (not a FAIL) without an\n"
         "            adapter of this driver, without a node named RGA3, and the dual item is a SKIP when\n"
         "            Rg1Node reads 0 (only core 0 is in the node's engine set)\n"
         "  -rga3reject  five write tables the unit-7 validation must refuse (one rule each, built from the good\n"
         "            table by changing one thing): the 0x1BC entry dropped (FORMAT, field entry.cmd_regs),\n"
         "            0x1BC = 1 (FORMAT, field entry.reserved_1bc), header format 0x501 (FORMAT), header unit 6\n"
         "            (UNIT), and the write base 0x1B0 set to an address inside this process's kernel\n"
         "            reservation (IOVA_RESV; that item is a SKIP when the process has no reservation). Each\n"
         "            item submits the bad table - a refused submission returns STATUS_SUCCESS with the fence\n"
         "            advancing and the destination unwritten - and requires the Rg0Reject+Rg1Reject delta of\n"
         "            VIDEO_STATE version 9 to be exactly 1, then submits the good table on the same context\n"
         "            and requires the byte comparison to pass again; the per-reason kernel log lines are\n"
         "            checked on the board, not here; runs only when given explicitly, never in the default set\n"
         "  -rga3fault  page fault and per-core reset isolation, runs alone: one table points its write base\n"
         "            0x1B0 at an unmapped GPU address (picked the way -fault picks one, verified with 0xE02\n"
         "            PT_WALK); the job must end (fence advances, no hang), the core that executed it gets\n"
         "            Fault and Reset +1 in VIDEO_STATE version 9 while the other core's fail, fault and reset\n"
         "            stay, and a copy on a rebuilt device must pass; with both cores in the node's engine set\n"
         "            a second round puts the faulting job on the other core (the other context's good job\n"
         "            occupies the first-selected core first), so each core faults once; runs only when given\n"
         "            explicitly, never in the default set\n"
         "  -iep2     the IEP2 de-interlacing node, four items, runs alone (its own adapter, device, unit-8\n"
         "            context and command buffer; no window, no draw): iep2 i1o1t 64x64 submits one 60-register\n"
         "            I1O1T table on a uniform gray input and requires the top field to equal the input byte for\n"
         "            byte and the Escape 0xE0C result item to read Verdict 1 with ReadOk 1 and INT_STS bit0;\n"
         "            iep2 bypass 64x64 submits the same table with DIL_CONFIG0 mode 8 on a generated pattern and\n"
         "            requires the top field to equal the input (a mismatch writes the classification UNCHANGED\n"
         "            or OTHER with the first differing offset); iep2 result 3 jobs submits three I1O1T jobs\n"
         "            without waiting and then reads the three user sequences back (that is the per-context\n"
         "            16-item result ring); iep2 edge is a recorded item, not a pass/fail: the input is allocated\n"
         "            with no margin past the frame and the line writes what the job did and how IepFault moved;\n"
         "            the group is a SKIP (not a FAIL) without an adapter of this driver or without a node named\n"
         "            IEP2\n"
         "  -iep2reject  four write tables the unit-8 validation must refuse (one rule each, built from the good\n"
         "            table by changing one thing): the 0x17C entry dropped (FORMAT, field entry.cfg_regs), 0x004\n"
         "            with bit21 set (FORMAT, field entry.config0_reset), header format 0x601 (FORMAT), and\n"
         "            0x060 set to an address inside this process's kernel reservation (IOVA_RESV; that item is a\n"
         "            SKIP when the process has no reservation). Each item submits the bad table - a refused\n"
         "            submission returns STATUS_SUCCESS with the fence advancing and the top field unwritten -\n"
         "            requires the IepReject delta of VIDEO_STATE version 10 to be exactly 1, then submits the\n"
         "            good table on the same context and requires the byte comparison to pass again; the\n"
         "            per-reason kernel log lines are checked on the board, not here; runs only when given\n"
         "            explicitly, never in the default set\n"
         "  -iep2fault  page fault and the reset that follows it, runs alone: one table points the top-field\n"
         "            output address 0x0B0 at an unmapped GPU address (picked the way -fault picks one, verified\n"
         "            with 0xE02 PT_WALK); the job must end by the hardware timeout (fence advances, no hang),\n"
         "            IepFault and IepReset of VIDEO_STATE version 10 must each rise by 1, and an I1O1T job on a\n"
         "            rebuilt device must pass; runs only when given explicitly, never in the default set\n"
         "  -d3d11caps  D3D11 video capability group (no window, no draw), sixteen subtests: caps_device, caps_profiles,\n"
         "            caps_format, caps_format_hevc, caps_format_vp9p2, caps_config, caps_config_vp9,\n"
         "            caps_config_hevc, caps_av1, caps_jpeg, caps_limits, caps_decoder_caps, caps_vp, caps_crypto,\n"
         "            caps_protect, caps_formats; runs only when given explicitly, never in the default set\n"
          "  -d3d11dec   D3D11 video decode group (no window, no draw), nineteen subtests: seven over H.264/NV12\n"
          "            (dec_array, dec_array_last, dec_separate, dec_shared_open, dec_counters, dec_reject,\n"
          "            dec_loop), three over VP9 profile 0/NV12 (dec_vp9_array, dec_vp9_separate,\n"
          "            dec_vp9_counters), four over HEVC (dec_hevc_array, dec_hevc_separate on Main/NV12,\n"
          "            dec_hevc_main10 on Main10/P010, dec_hevc_counters), dec_vp9p2_build (VP9 profile 2\n"
          "            decoder and P010 output view, built and released) and four over AV1 Main\n"
          "            (dec_av1_array, dec_av1_separate, dec_av1_counters on the 8-bit libaom vectors/NV12,\n"
          "            dec_av1_10bit on the 10-bit ones/P010; MD5 per display frame); runs only when given\n"
          "            explicitly\n"
           "  -d3d11mf    Media Foundation decode group over this device (no window, no draw), subtests:\n"
           "            mf_build, mf_main, mf_high, mf_counters (H.264) and mf_mpeg2 (the system MPEG-2 decoder\n"
           "            decodes the built-in 716x236 elementary stream on this device via the device manager; the\n"
           "            same decoder runs again with CODECAPI_AVDecVideoAcceleration_MPEG2=0 and the two outputs\n"
           "            are compared per frame by luma and chroma PSNR, at least 40 dB; the 0xE08 LegDone/LegFail\n"
           "            counters are read around it; runs also with -expect-h264 off);\n"
           "            runs only when given explicitly, never in the default set\n"
            "  -d3d11vp    D3D11 video processor group over this device (no window, no draw), 35 subtests: vp_nv12_bgra_601,\n"
            "            vp_nv12_bgra_709, vp_full_range, vp_scale_down, vp_scale_up, vp_rotate, vp_mirror, vp_src_dst_rect,\n"
            "            vp_background, vp_p010_in, vp_yuy2_in, vp_ayuv_in, vp_rgb_in, vp_rgb10_out, vp_fp16_out,\n"
            "            vp_fp16_out_g10 (the two fp16 subtests set 2.0 color spaces: G22 output, G10 linear output),\n"
            "            and the four tall NV12 items; thirteen more items go over the RGA3 route: vp_rga_nv12_bgra_709_down,\n"
            "            vp_rga_nv12_bgra_601_up, vp_rga_nv12_bgra_601full, vp_rga_nv12_nv12_scale, vp_rga_bgra_nv12_709,\n"
            "            vp_rga_rgba_out, vp_rga_rot90_hflip, vp_rga_yuy2_rot180, vp_rga_yuy2_rot90_gpu,\n"
            "            vp_rga_target_offset, vp_rga_letterbox_gpu, vp_rga_two_layer, vp_rga_min_96. Those items read the\n"
            "            RGA3 submit count of Escape 0xE08 before and after the draw and check the expected path (RGA3 or\n"
            "            the GPU); with -expect-vphw off every item expects the GPU instead;\n"
            "            vp_deint_adaptive and vp_deint_adaptive_order drive adaptive deinterlacing (rate conversion item 0,\n"
            "            one past and one future frame, five frames each); they compare the created lines against bob (rate\n"
            "            conversion item 1) and check which field each output carries, and are SKIP when adaptive\n"
            "            deinterlacing is not reported;\n"
            "            runs only when given explicitly, never in the default set\n"
            "  -d3d11e2e   D3D11 end-to-end and remaining video-processor group (no window, no draw), 7 subtests:\n"
            "            e2e_h264_bgra, vp_nv12_out, vp_alpha, vp_multi_stream, vp_deint_bob, vp_procamp, vp_loop;\n"
            "            runs only when given explicitly, never in the default set\n"
         "  -d3d9caps   D3D9 video capability group (no window, no draw): d9_adapter, d9_device, d9_caps_guids,\n"
         "            d9_caps_formats, d9_caps_config, d9_caps_protect; the expected decode GUID table is derived\n"
         "            from the VIDEO_STATE reading (Escape 0xE08) and the -expect-* switches; runs only when given\n"
         "            explicitly\n"
         "  -d3d9dec    D3D9 decode group (no window, no draw): one subtest per vector segment of H.264, HEVC, VP9\n"
         "            profile 0 and AV1 (d9_dec_<codec>-<segment>); each frame is submitted through\n"
         "            IDirectXVideoDecoder and the decode target is locked read-only for a CRC32 (AV1: MD5) against\n"
         "            the vector; runs only when given explicitly\n"
         "  -d3d9mf     Media Foundation decode group over this D3D9 device (no window, no draw): d9_mf_build,\n"
         "            d9_mf_main, d9_mf_high, d9_mf_counters (H.264), d9_mf_mpeg2 (the system MPEG-2 decoder,\n"
         "            same criteria as mf_mpeg2, the PSNR comparison and the LegDone/LegFail counters); the system\n"
         "            decoder gets the device through DXVA2CreateDirect3DDeviceManager9 and\n"
         "            MFT_MESSAGE_SET_D3D_MANAGER, and each output sample's buffer carries an IDirect3DSurface9\n"
         "            that is locked read-only for a per-frame CRC32; the MPEG-2 item runs also with\n"
         "            -expect-h264 off; runs only when given explicitly, never in the default set\n"
         "  -d3d9vp     DXVA2 video processing group over this D3D9 device (no window, no draw), 9 subtests:\n"
         "            d9_vp_nv12_601, d9_vp_nv12_709, d9_vp_yuy2_601, d9_vp_yuy2_709, d9_vp_alpha, d9_vp_decoded,\n"
         "            d9_vp_rga_nv12_x8r8g8b8 (NV12 256x256 -> X8R8G8B8 128x128, expected on RGA3),\n"
         "            d9_vp_rga_letterbox_gpu (the target rect is smaller than the output, expected on the GPU) and\n"
         "            d9vp_deint_adaptive (three samples T-1, T, T+1 on the driver-specific adaptive device, judged\n"
         "            against the bob device; SKIP when the third device is not reported),\n"
         "            plus d9_vp_alpha_planar and d9_vp_alpha_product printed as INFO only (surface alpha 255,\n"
         "            and 128, with planar alpha 0.5);\n"
         "            the input is a CPU-filled NV12 or YUY2 surface (the first frame decoded by -d3d9dec, or a slow\n"
         "            gradient), and for d9_vp_decoded the decode target of that frame itself (playback path),\n"
         "            the output an offscreen X8R8G8B8 surface copied by StretchRect to a plain render target, read\n"
         "            back through GetRenderTargetData and\n"
         "            compared with a CPU reference per channel within a tolerance; runs only when given\n"
         "            explicitly, never in the default set\n"
         "  -dxvahd     DXVA-HD video processing group over this D3D9 device (no window, no draw), 12 subtests:\n"
         "            d9_hd_nv12_601, d9_hd_nv12_709, d9_hd_yuy2_601, d9_hd_yuy2_709, d9_hd_alpha, d9_hd_rt_output,\n"
         "            d9_hd_alpha_planar, d9_hd_alpha_product (surface alpha 128 times planar alpha 0.5),\n"
         "            d9_hd_rga_nv12_x8r8g8b8 and d9_hd_rga_letterbox_gpu (same inputs, output and route expectations\n"
         "            as the two RGA3 items of -d3d9vp),\n"
         "            d9_hd_alpha_off (stream alpha Enable FALSE: the substream is drawn opaque) and\n"
         "            hd_deint_adaptive (one previous and one future frame on the processor that reports adaptive\n"
         "            deinterlacing, judged against the bob processor; SKIP when it is not reported);\n"
         "            same inputs, output and comparison as -d3d9vp, drawn through DXVAHD_CreateDevice and\n"
         "            VideoProcessBltHD (d9_hd_rt_output draws into a plain render target);\n"
         "            runs only when given explicitly, never in the default set\n"
         "  -adapter <index>  with the -d3d9* groups: use the D3D9 adapter with this enumeration index (the other GPU of\n"
         "            a two-GPU machine); without it the adapter the common rule picks is used (RK3588 in the description,\n"
         "            vendor 0x50434b52, renders, not an indirect display). On an adapter the rule does not pick, an\n"
         "            object that cannot be created or an output that differs prints SKIP with the reason\n"
         "  several group switches in one run: every given group runs, always in the order -d3d11caps, -d3d11dec,\n"
         "            -d3d11mf, -d3d11vp, -d3d11e2e, -d3d11legacy, -d3d11jpeg, -d3d11mfjpeg, -d3d9caps, -d3d9dec,\n"
         "            -d3d9mf, -d3d9vp, -dxvahd, -d3d9mpeg2, each after an \"INFO  group <switch>\" line; one RESULT\n"
         "            line ends the run. The D3DKMT groups are not run together with a -d3d11* or a -d3d9* group\n"
         "  -d3d11dec and -d3d11mf read the job counters (Escape 0xE08) through a KMT adapter and device opened by\n"
         "            the LUID of the adapter the D3D11 device is on; they are closed when the group ends\n"
         "  -anyadapter    with the -d3d11* groups: use the system default hardware adapter to check the probe\n"
         "            itself (with -Luid <high>:<low>: that adapter instead of the default one); an object that\n"
         "            cannot be created, a call that is refused or a capability value that only this driver\n"
         "            reports prints SKIP with the reason. Without it only this driver's\n"
         "            adapter is used: a missing adapter makes the adapter\n"
         "            test FAIL, and in -d3d11dec and -d3d11mf an object that cannot be created or a refused\n"
         "            call is a FAIL that carries the HRESULT\n"
         "  -expect-h264 on|off  with -d3d11caps, -d3d11dec, -d3d11mf, -d3d9caps, -d3d9dec, -d3d9mf, -d3d9vp or\n"
         "            -dxvahd: whether H.264 is expected in the profile list (default on); with off, caps_config,\n"
         "            caps_limits and caps_decoder_caps print SKIP, -d3d11dec and -d3d9dec print SKIP when no H.264\n"
         "            profile is reported, -d3d11mf and -d3d9mf print SKIP for the H.264 items that cannot be built\n"
         "            (mf_mpeg2 and d9_mf_mpeg2 run regardless), and -d3d9vp and\n"
         "            -dxvahd print SKIP for the one item whose input is the first decoded frame\n"
         "  -expect-av1 on|off   with -d3d11caps or -d3d11dec: whether AV1 Main is expected in the profile list\n"
         "            (on: Parameters\\VideoAv1=1 and node 2 up; off: caps_av1 passes only when AV1 is absent);\n"
         "            not given: on when the node metadata names a VDPU981 VIDEO_DECODE node, off otherwise; when\n"
         "            the node metadata is not readable, AV1 is checked when reported and the AV1 items print SKIP\n"
         "            when it is not\n"
         "  -expect-video off    with -d3d11caps: no decode profile at all is expected (the kernel did not power\n"
         "            the video unit, VideoEnable=0); caps_profiles passes only on an empty list and implies\n"
         "            -expect-h264 off, -expect-hevc off and -expect-av1 off\n"
         "  -expect-hevc on|off  with -d3d11caps or -d3d11dec: whether HEVC Main and Main10 are expected in the\n"
         "            profile list (default on); with off, caps_config_hevc prints SKIP and the HEVC items of\n"
         "            -d3d11dec print SKIP when no HEVC profile is reported\n"
         "  -expect-vphw on|off  with -d3d11vp, -d3d9vp or -dxvahd: the expected path (default on: the path the\n"
         "            route table gives each item); with off every item is expected on the GPU (set Parameters\\VideoVpHw=0\n"
         "            as well, which makes the driver draw all video processing on the GPU)\n"
         "  -dump     no GPU: print each frame's DXVA structures and write table at fixed fake addresses\n"
         "  -mem      with -dump or -scan -regs: also print the block map and the private tables (DUMPMAP, DUMPMEM)\n"
         "  -c <file> with -dump: write the same content as C arrays for the host-side library tests;\n"
         "            the H.264 arrays go into <file>, the VP9, HEVC and AV1 arrays into\n"
         "            vcodec_vp9_vectors_data.h, vcodec_hevc_vectors_data.h and vcodec_av1_vectors_data.h\n"
         "            in the same directory\n"
         "  -file <stream> with -h264, -hevc, -vp9, -av1, -vp8 or -jpeg: read the stream from disk instead of the\n"
         "            built-in\n"
         "            vectors (Annex B for -h264 and -hevc, WebM or VP90 IVF for -vp9, AV01 IVF for -av1, VP80 IVF\n"
         "            for -vp8);\n"
         "            every output frame is hashed by MD5 and one CONF line is written at the end of the\n"
         "            segment (-h264 merges the two fields of a field pair into one output frame; without\n"
         "            -md5 and -md5all the result is decoded)\n"
         "  -scan -<codec> -file <stream>: no GPU, no admin: parse the stream and run every frame through the\n"
         "            register library at fixed fake addresses, then write one CONF-SCAN line\n"
         "  -regs     with -scan: also print every accepted frame's write table (DUMP lines) and one DUMPSTOP\n"
         "            line where writing stops; with -mem also the block map (DUMPMAP) and the private tables\n"
         "  -vp9-regs <file> with -vp9 or -dump: replace only VP9 key-frame write tables from the text;\n"
         "            addresses are relocated to this probe's buffers (not valid with -dump -c or -file)\n"
         "  -md5 <file>  with -file: the per-display-frame MD5 text (libvpx, libaom or one digest per line);\n"
         "            optional with -h264 -file, -hevc -file, -vp9 -file, -av1 -file and -vp8 -file (without it the segment\n"
         "            is judged only for the other four criteria)\n"
         "  -md5all <hex> with -h264 -file, -hevc -file, -vp9 -file, -av1 -file or -vp8 -file: the whole-stream\n"
         "            MD5 as 32 hexadecimal digits; optional\n"
         "  -save <dir>  write the output of a frame whose comparison failed (NV12; VP9 and HEVC\n"
         "            10-bit as P010 layout bytes, AV1 10-bit is P010 already), named after the segment\n"
         "            and the frame number (the D3DKMT groups and -d3d11dec)\n"
         "  no switch runs -reject, -empty, -pcm, -h264, -vp9, -hevc and -av1; -fault, -av1fault, -mcore, -mcorefault,\n"
         "            -rga3, -rga3reject, -rga3fault, -iep2, -iep2reject, -iep2fault, -d3d11caps, -d3d11dec,\n"
         "            -d3d11mf, -d3d11vp, -d3d11e2e, -d3d9caps, -d3d9dec, -d3d9mf, -d3d9vp and -dxvahd are never part of the default set\n"
         "  the D3DKMT groups need Parameters\\VideoEnable=1 and hardware scheduling off (HwSch=0), and an elevated process\n");
  VlkUsage();
}

/* -via 的互斥：记下第一个给出的冲突开关（*Name 还是 NULL 时才写）。 */
static void
VpViaClash (const char **Name, int Given, const char *Switch)
{
  if ((*Name == NULL) && (Given != 0)) {
    *Name = Switch;
  }
}

int
main (int argc, char **argv)
{
  static APP A;                                   /* 日志缓冲放静态区不放栈上（Run 2 MiB，与日志环同样大） */
  char     LuidArg[VP_ADAPTER_ARG];
  char     NodeName[64];
  char     H264ConfDir[VP_PATH_ARG] = { 0 };     /* -h264conf 给出的目录 */
  UINT     EngineType = 0;
  int      DoReject = 0;
  int      DoEmpty = 0;
  int      DoPcm = 0;
  int      DoH264 = 0;
  int      DoH264Conf = 0;                       /* -h264conf：H.264 一致性集的单色与 10 位四段（读磁盘） */
  int      DoVp9 = 0;
  int      DoHevc = 0;
  int      DoAv1 = 0;
  int      DoAv1Fault = 0;
  int      DoFault = 0;
  int      DoEtwFault = 0;                         /* -etwfault：真实 IOMMU 写页错与硬件看门狗超时（单独运行，与 -fault 互斥） */
  int      DoEngineTdr = 0;                        /* -enginetdr：系统模拟的引擎超时（单独运行，不进缺省组） */
  int      DoMcore = 0;
  int      DoMcoreFault = 0;
  int      DoRga3 = 0;                            /* -rga3：RGA3 两核的最小作业组（单独运行，vdecprobe_rga3.h） */
  int      DoRga3Reject = 0;                       /* -rga3reject：单元 7 校验的五张坏表（单独运行） */
  int      DoRga3Fault = 0;                        /* -rga3fault：页错误与按核的复位隔离（单独运行） */
  int      DoIep2 = 0;                             /* -iep2：IEP2 去隔行的最小作业组（单独运行，vdecprobe_iep2.h） */
  int      DoIep2Reject = 0;                       /* -iep2reject：单元 8 校验的四张坏表（单独运行） */
  int      DoIep2Fault = 0;                        /* -iep2fault：页错误与随后的复位（单独运行） */
  int      DoDump = 0;
  int      DoScan = 0;
  int      DoRegs = 0;                             /* -regs：-scan 的写表开关（与 -scan 同给） */
  int      DoD3d11Caps = 0;
  int      DoD3d11Dec = 0;
  int      DoD3d11Mf = 0;
  int      DoD3d11Vp = 0;
  int      DoD3d11E2e = 0;
  int      DoD3d9Caps = 0;
  int      DoD3d9Dec = 0;
  int      DoD3d9Mf = 0;
  int      DoD3d9Vp = 0;
  int      DoDxvahd = 0;
  int      DoVp8 = 0;                               /* -vp8、-jpeg：D3DKMT 前提之后运行（vdecprobe_vp8.h、_jpeg.h） */
  int      DoJpeg = 0;
  int      DoJpegReject = 0;                        /* -jpegreject：不建设备，在 D3DKMT 前提之前运行 */
  int      DoD3d11Legacy = 0;                       /* -d3d11legacy：D3D11 组之一，MPEG 与 VP8 两半（vdecprobe_mpeg_d3d.h） */
  int      DoD3d11Jpeg = 0;                         /* -d3d11jpeg：D3D11 组之一（vdecprobe_jpegd3d.h） */
  int      DoD3d11MfJpeg = 0;                       /* -d3d11mfjpeg：D3D11 组之一（vdecprobe_mfjpeg.h） */
  uint32_t LoadSeconds = 0;
  int      LoadGiven = 0;
  uint32_t McoreLead = 64;                         /* -mcorelead <作业数>：先手整段提交到的最少作业数 */
  int      McoreLeadGiven = 0;
  int      FrameGapGiven = 0;                      /* -frame-gap <毫秒> 给出过；值在 A.FrameGapMs */
  int      AdapterIndex = -1;                       /* -adapter <序号>：D3D9 各组的适配器序号；-1 = 未给出 */
  int      AnyAdapter = 0;
  const char *ViaArg = NULL;                       /* -via <后端>；NULL = 未给出（-file 走直通方式） */
  const char *ExpectGiven = NULL;                  /* 第一个给出的 -expect-* 开关（-via 的互斥用） */
  VDC_EXPECT FileExpect;                            /* -file 的 -md5 清单与 -md5all：在找适配器之前读好 */
  VCF_SEG  MpegSeg;                                 /* -mpeg1/-mpeg2 -file 建好的段：同样在找适配器之前建好 */
  VCL_REF  MpegRef;                                 /* -yuvref 的整段 I420 YUV 参照 */
  int      MpegSegOk = 0;                           /* 1 = MpegSeg 建好了，段与参照都要释放 */
  VCF_SEG  JpegSeg;                                 /* -jpeg -file 建好的段：一个文件一段一帧 */
  VPJ_PARSE JpegParse;                              /* 这一份文件的 Host 解析结果（-jpeg -file 的直接提交用） */
  VPJ_REF  JpegRef;                                 /* WIC 解同一份字节得到的参照（PSNR 判据） */
  int      JpegSegOk = 0;                           /* 1 = JpegSeg 与 JpegRef 取好了，两者都要释放 */
  int      ExpectH264 = -1;                         /* -expect-h264 on|off；-1 = 未给出，缺省按 on 判 */
  VLK_OPTS Mpeg;                                    /* MPEG-1/2 与 MPEG-4 Part 2 各组的四个开关（vdecprobe_mpegdec.h） */
  int      I;
  int      Open = 0;
  const char *PreWhy = NULL;                      /* 第一条失败的前提的说明；-file 的 CONF 行用它当原因 */
  int      Node0Ok = 0;
  int      NodeOk = 0;
  int      Node1Ok = 1;                           /* 节点 1 的元数据判定：两个都读不到时不判它，留给建上下文 */
  int      CtxOk = 0;
  int      LogOk = 0;
  int      CmdOk = 0;
  NTSTATUS Nt;
  D3DKMT_CREATEDEVICE Cd;
  D3DKMT_DESTROYDEVICE Dd;
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_CLOSEADAPTER Ca;

  /* 标准输出不缓冲：输出重定向到文件或经 ssh 传回时，进程在某一项里异常退出，已经判完的 TEST 行仍在输出里。
     缓冲着的时候它们随进程一起丢失，只剩一个退出码。 */
  (void)setvbuf(stdout, NULL, _IONBF, 0);
  memset(&A, 0, sizeof(A));
  memset(&Mpeg, 0, sizeof(Mpeg));
  A.TimeoutMs = VP_TIMEOUT_MS;
  A.ExpectAv1 = -1;
  A.ExpectHevc = 1;                               /* -expect-hevc 未给出时按 on 判 */
  A.ExpectVpHw = 1;                               /* -expect-vphw 未给出时按 on 判 */
  /* 驱动写 pid 时用 (PVOID)(ULONG_PTR)Pid 配 %p：64 位构建是 16 位大写十六进制。判定只认带这一片段的行 */
  snprintf(A.PidTag, sizeof(A.PidTag), "pid %016llX", (unsigned long long)(ULONG_PTR)GetCurrentProcessId());
  LuidArg[0] = '\0';
  for (I = 1; I < argc; I++) {
    const char *Arg = argv[I];

    if (strcmp(Arg, "-reject") == 0) {
      DoReject = 1;
    } else if (strcmp(Arg, "-empty") == 0) {
      DoEmpty = 1;
    } else if (strcmp(Arg, "-pcm") == 0) {
      DoPcm = 1;
    } else if (strcmp(Arg, "-h264") == 0) {
      DoH264 = 1;
    } else if (strcmp(Arg, "-h264conf") == 0 && (I + 1) < argc) {
      I++;
      DoH264Conf = 1;
      snprintf(H264ConfDir, sizeof(H264ConfDir), "%s", argv[I]);
    } else if (strcmp(Arg, "-vp9") == 0) {
      DoVp9 = 1;
    } else if (strcmp(Arg, "-vp8") == 0) {
      DoVp8 = 1;
    } else if (strcmp(Arg, "-jpeg") == 0) {
      DoJpeg = 1;
    } else if (strcmp(Arg, "-jpegreject") == 0) {
      DoJpegReject = 1;
    } else if (strcmp(Arg, "-d3d11legacy") == 0) {
      DoD3d11Legacy = 1;
    } else if (strcmp(Arg, "-d3d11jpeg") == 0) {
      DoD3d11Jpeg = 1;
    } else if (strcmp(Arg, "-d3d11mfjpeg") == 0) {
      DoD3d11MfJpeg = 1;
    } else if (strcmp(Arg, "-load") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;

      LoadGiven = 1;
      if (VpParseLoadSeconds(Value, &LoadSeconds) == 0) {
        if (Value == NULL) {
          printf("vdecprobe: -load has no seconds value; usage: -load <seconds>, 1..600 (with -vp9 or -rga3)\n");
        } else {
          printf("vdecprobe: -load seconds \"%s\" is not a decimal integer in 1..600; "
                 "usage: -load <seconds>, 1..600 (with -vp9 or -rga3)\n", Value);
        }
        Usage();
        printf("RESULT pass=0 fail=0 exit=2\n");
        return 2;
      }
      I++;
    } else if (strcmp(Arg, "-hevc") == 0) {
      DoHevc = 1;
    } else if (strcmp(Arg, "-av1") == 0) {
      DoAv1 = 1;
    } else if (strcmp(Arg, "-av1fault") == 0) {
      DoAv1Fault = 1;
    } else if (strcmp(Arg, "-fault") == 0) {
      DoFault = 1;
    } else if (strcmp(Arg, "-etwfault") == 0) {
      DoEtwFault = 1;
    } else if (strcmp(Arg, "-enginetdr") == 0) {
      DoEngineTdr = 1;
    } else if (strcmp(Arg, "-frame-gap") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;

      FrameGapGiven = 1;
      if (VpParseFrameGapMs(Value, &A.FrameGapMs) == 0) {
        if (Value == NULL) {
          printf("vdecprobe: -frame-gap has no milliseconds value; usage: -frame-gap <ms>, 0..%u (with -pcm or "
                 "-h264)\n", VP_FRAME_GAP_MAX_MS);
        } else {
          printf("vdecprobe: -frame-gap milliseconds \"%s\" is not a decimal integer in 0..%u; "
                 "usage: -frame-gap <ms>, 0..%u (with -pcm or -h264)\n", Value, VP_FRAME_GAP_MAX_MS,
                 VP_FRAME_GAP_MAX_MS);
        }
        Usage();
        printf("RESULT pass=0 fail=0 exit=2\n");
        return 2;
      }
      I++;
    } else if (strcmp(Arg, "-mcore") == 0) {
      DoMcore = 1;
    } else if (strcmp(Arg, "-mcorefault") == 0) {
      DoMcoreFault = 1;
    } else if (strcmp(Arg, "-rga3") == 0) {
      DoRga3 = 1;
    } else if (strcmp(Arg, "-rga3reject") == 0) {
      DoRga3Reject = 1;
    } else if (strcmp(Arg, "-rga3fault") == 0) {
      DoRga3Fault = 1;
    } else if (strcmp(Arg, "-iep2") == 0) {
      DoIep2 = 1;
    } else if (strcmp(Arg, "-iep2reject") == 0) {
      DoIep2Reject = 1;
    } else if (strcmp(Arg, "-iep2fault") == 0) {
      DoIep2Fault = 1;
    } else if (strcmp(Arg, "-mcorelead") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;

      McoreLeadGiven = 1;
      if (VpmParseLeadJobs(Value, &McoreLead) == 0) {
        if (Value == NULL) {
          printf("vdecprobe: -mcorelead has no job count; usage: -mcorelead <jobs>, 1..512 (with -mcore or "
                 "-mcorefault)\n");
        } else {
          printf("vdecprobe: -mcorelead \"%s\" is not a decimal integer in 1..512; "
                 "usage: -mcorelead <jobs>, 1..512 (with -mcore or -mcorefault)\n", Value);
        }
        Usage();
        printf("RESULT pass=0 fail=0 exit=2\n");
        return 2;
      }
      I++;
    } else if (strcmp(Arg, "-dump") == 0) {
      DoDump = 1;
    } else if (strcmp(Arg, "-mem") == 0) {
      A.DumpMem = 1;
    } else if (strcmp(Arg, "-scan") == 0) {
      DoScan = 1;
    } else if (strcmp(Arg, "-regs") == 0) {
      DoRegs = 1;
    } else if (strcmp(Arg, "-c") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.DumpFile, sizeof(A.DumpFile), "%s", argv[I]);
    } else if (strcmp(Arg, "-save") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.SaveDir, sizeof(A.SaveDir), "%s", argv[I]);
    } else if (strcmp(Arg, "-vp9-regs") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.Vp9RegsFile, sizeof(A.Vp9RegsFile), "%s", argv[I]);
    } else if (strcmp(Arg, "-file") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.Av1File, sizeof(A.Av1File), "%s", argv[I]);
    } else if (strcmp(Arg, "-grid") == 0) {
      A.Av1Grid = 1;
    } else if (strcmp(Arg, "-decmd5") == 0) {
      A.Av1DecMd5 = 1;
    } else if (strcmp(Arg, "-rect") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;
      VDC_SAMPLE_RECT Rect;

      if (Value == NULL || strlen(Value) >= sizeof(A.Av1RectArg[0]) || VdcRectParse(Value, &Rect) == 0) {
        printf("vdecprobe: -rect needs [d]<frame>:<y|u|v>:<x>,<y>,<w>,<h> with 1 <= w <= %u and 1 <= h <= %u (with -av1 -file)\n",
               (unsigned)VDC_RECT_MAX_W, (unsigned)VDC_RECT_MAX_H);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      if (A.Av1RectCount >= VDC_RECT_MAX || A.Av1RectCount >= (uint32_t)(sizeof(A.Av1RectArg) / sizeof(A.Av1RectArg[0]))) {
        printf("vdecprobe: -rect is given more than %u times\n", (unsigned)VDC_RECT_MAX);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      snprintf(A.Av1RectArg[A.Av1RectCount], sizeof(A.Av1RectArg[0]), "%s", Value);
      A.Av1RectCount++;
      I++;
    } else if (strcmp(Arg, "-av1exp") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;
      char        List[128];
      char       *Tok;
      char       *Next = NULL;

      if (Value == NULL || strlen(Value) >= sizeof(List)) {
        printf("vdecprobe: -av1exp needs a value; usage: -av1exp gm-mpp|qm-lossless|lf-plane0|errres1[,...] (with -av1)\n");
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      snprintf(List, sizeof(List), "%s", Value);
      for (Tok = strtok_s(List, ",", &Next); Tok != NULL; Tok = strtok_s(NULL, ",", &Next)) {
        if (strcmp(Tok, "gm-mpp") == 0) {
          A.Av1Exp |= VPA_AV1EXP_GM_MPP;
        } else if (strcmp(Tok, "qm-lossless") == 0) {
          A.Av1Exp |= VPA_AV1EXP_QM_LOSSLESS;
        } else if (strcmp(Tok, "lf-plane0") == 0) {
          A.Av1Exp |= VPA_AV1EXP_LF_PLANE0;
        } else if (strcmp(Tok, "errres1") == 0) {
          A.Av1Exp |= VPDA1_EXP_ERRRES1;
        } else {
          printf("vdecprobe: -av1exp \"%s\" is not gm-mpp, qm-lossless, lf-plane0 or errres1; usage: -av1exp "
                 "gm-mpp|qm-lossless|lf-plane0|errres1[,...]\n", Tok);
          Usage();
          printf("RESULT pass=0 fail=0 exit=64\n");
          return 64;
        }
      }
      I++;
    } else if (strcmp(Arg, "-obu") == 0) {
      const char *Value = ((I + 1) < argc) ? argv[I + 1] : NULL;

      if (Value == NULL) {
        printf("vdecprobe: -obu has no value; usage: -obu annexb|section5 (with -av1 -file)\n");
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      if (strcmp(Value, "annexb") == 0) {
        A.Av1Obu = VPA_UNIT_ANNEXB;
      } else if (strcmp(Value, "section5") == 0) {
        A.Av1Obu = VPA_UNIT_SECTION5;
      } else {
        printf("vdecprobe: -obu \"%s\" is not annexb or section5; usage: -obu annexb|section5 (with -av1 -file)\n",
               Value);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      I++;
    } else if (strcmp(Arg, "-md5") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.Av1Md5, sizeof(A.Av1Md5), "%s", argv[I]);
    } else if (strcmp(Arg, "-md5all") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.Md5All, sizeof(A.Md5All), "%s", argv[I]);
    } else if (strcmp(Arg, "-yuvref") == 0 && (I + 1) < argc) {
      I++;
      snprintf(A.YuvRef, sizeof(A.YuvRef), "%s", argv[I]);
    } else if (strcmp(Arg, "-Luid") == 0 && (I + 1) < argc) {
      I++;
      snprintf(LuidArg, sizeof(LuidArg), "%s", argv[I]);
    } else if (strcmp(Arg, "-Timeout") == 0 && (I + 1) < argc) {
      I++;
      A.TimeoutMs = (DWORD)strtoul(argv[I], NULL, 10);
    } else if (strcmp(Arg, "-d3d11caps") == 0) {
      DoD3d11Caps = 1;
    } else if (strcmp(Arg, "-d3d11dec") == 0) {
      DoD3d11Dec = 1;
    } else if (strcmp(Arg, "-d3d11mf") == 0) {
      DoD3d11Mf = 1;
    } else if (strcmp(Arg, "-d3d11vp") == 0) {
      DoD3d11Vp = 1;
    } else if (strcmp(Arg, "-d3d11e2e") == 0) {
      DoD3d11E2e = 1;
    } else if (strcmp(Arg, "-d3d9caps") == 0) {
      DoD3d9Caps = 1;
    } else if (strcmp(Arg, "-d3d9dec") == 0) {
      DoD3d9Dec = 1;
    } else if (strcmp(Arg, "-d3d9mf") == 0) {
      DoD3d9Mf = 1;
    } else if (strcmp(Arg, "-d3d9vp") == 0) {
      DoD3d9Vp = 1;
    } else if (strcmp(Arg, "-dxvahd") == 0) {
      DoDxvahd = 1;
    } else if (strcmp(Arg, "-adapter") == 0 && (I + 1) < argc) {
      char *End = NULL;

      I++;
      AdapterIndex = (int)strtol(argv[I], &End, 10);
      if ((End == argv[I]) || (*End != '\0') || (AdapterIndex < 0)) {
        printf("vdecprobe: -adapter takes a non-negative adapter index, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
    } else if (strcmp(Arg, "-anyadapter") == 0) {
      AnyAdapter = 1;
    } else if (strcmp(Arg, "-via") == 0) {
      if ((I + 1) >= argc) {
        printf("vdecprobe: -via has no value; usage: -via d3d11 (with -file and one of -h264, -hevc, -vp9 or -av1)\n");
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      I++;
      ViaArg = argv[I];
    } else if (strcmp(Arg, "-expect-h264") == 0 && (I + 1) < argc) {
      I++;
      ExpectGiven = (ExpectGiven != NULL) ? ExpectGiven : "-expect-h264";
      if (strcmp(argv[I], "on") == 0) {
        ExpectH264 = 1;
      } else if (strcmp(argv[I], "off") == 0) {
        ExpectH264 = 0;
      } else {
        printf("vdecprobe: -expect-h264 takes on or off, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
    } else if (strcmp(Arg, "-expect-av1") == 0 && (I + 1) < argc) {
      I++;
      ExpectGiven = (ExpectGiven != NULL) ? ExpectGiven : "-expect-av1";
      if (strcmp(argv[I], "on") == 0) {
        A.ExpectAv1 = 1;
      } else if (strcmp(argv[I], "off") == 0) {
        A.ExpectAv1 = 0;
      } else {
        printf("vdecprobe: -expect-av1 takes on or off, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
    } else if (strcmp(Arg, "-expect-hevc") == 0 && (I + 1) < argc) {
      I++;
      ExpectGiven = (ExpectGiven != NULL) ? ExpectGiven : "-expect-hevc";
      if (strcmp(argv[I], "on") == 0) {
        A.ExpectHevc = 1;
      } else if (strcmp(argv[I], "off") == 0) {
        A.ExpectHevc = 0;
      } else {
        printf("vdecprobe: -expect-hevc takes on or off, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
    } else if (strcmp(Arg, "-expect-vphw") == 0 && (I + 1) < argc) {
      I++;
      ExpectGiven = (ExpectGiven != NULL) ? ExpectGiven : "-expect-vphw";
      if (strcmp(argv[I], "on") == 0) {
        A.ExpectVpHw = 1;
      } else if (strcmp(argv[I], "off") == 0) {
        A.ExpectVpHw = 0;
      } else {
        printf("vdecprobe: -expect-vphw takes on or off, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
    } else if (strcmp(Arg, "-expect-video") == 0 && (I + 1) < argc) {
      I++;
      ExpectGiven = (ExpectGiven != NULL) ? ExpectGiven : "-expect-video";
      if (VpParseExpectVideo(argv[I], &A.ExpectVideoOff, &A.ExpectVideoJpegOnly) == 0) {
        printf("vdecprobe: -expect-video takes off or jpeg-only, got \"%s\"\n", argv[I]);
        Usage();
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      A.ExpectAv1 = 0;
      A.ExpectHevc = 0;
      ExpectH264 = 0;
    } else if (VlkParseArg(Arg, &Mpeg) != 0) {
      /* -mpeg2、-mpeg1、-mpeg4、-d3d9mpeg2 */
    } else if ((strcmp(Arg, "-h") == 0) || (strcmp(Arg, "--help") == 0) || (strcmp(Arg, "-?") == 0)) {
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    } else {
      printf("vdecprobe: unknown argument \"%s\"\n", Arg);
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  /* -etwfault 的开关裁决放在其余组合检查之前：与 -fault 互斥的报错要点名两者；单独运行的要求见 VpEtwFaultGate。
     这里把"别的组与只对别的组有效的选项"合成一个数：用例 A、B 各要一次单元复位与一次设备重建，同给时说不清
     以哪一项为准。 */
  {
    const char *GateWhy = NULL;
    int Other = ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoH264Conf != 0) ||
                 (DoVp9 != 0) || (DoVp8 != 0) || (DoJpeg != 0) || (DoJpegReject != 0) || (DoHevc != 0) ||
                 (DoAv1 != 0) || (DoAv1Fault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) ||
                 (DoRga3 != 0) || (DoRga3Reject != 0) || (DoRga3Fault != 0) ||
                 (DoIep2 != 0) || (DoIep2Reject != 0) || (DoIep2Fault != 0) || (DoEngineTdr != 0) ||
                 (DoDump != 0) || (DoScan != 0) || (DoRegs != 0) || (A.DumpMem != 0) ||
                 (DoD3d11Caps != 0) || (DoD3d11Dec != 0) || (DoD3d11Mf != 0) || (DoD3d11Vp != 0) ||
                 (DoD3d11E2e != 0) || (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) ||
                 (DoD3d9Caps != 0) || (DoD3d9Dec != 0) || (DoD3d9Mf != 0) || (DoD3d9Vp != 0) || (DoDxvahd != 0) ||
                 (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0) || (LoadGiven != 0) || (FrameGapGiven != 0) ||
                 (McoreLeadGiven != 0) || (A.Av1File[0] != '\0') || (A.Av1Md5[0] != '\0') || (A.Md5All[0] != '\0') ||
                 (A.YuvRef[0] != '\0') || (A.SaveDir[0] != '\0') || (A.DumpFile[0] != '\0') ||
                 (A.Vp9RegsFile[0] != '\0') || (A.Av1RectCount != 0u) || (A.Av1Exp != 0u) || (A.Av1Grid != 0) ||
                 (A.Av1DecMd5 != 0) || (A.Av1Obu != VPA_UNIT_IVF) || (AdapterIndex >= 0) || (ViaArg != NULL) ||
                 (ExpectGiven != NULL) || (DoFault != 0)) ? 1 : 0;

    if (VpEtwFaultGate(DoFault, DoEtwFault, Other, &GateWhy) == 0) {
      printf("vdecprobe: %s\n", GateWhy);
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  /* -via：一次运行经一种后端解一段码流、写一行 CONF（设计见 conformance/design.md 的"后端与共用的帧循环"）。
     放在其余检查之前，冲突时原因点名 -via 与那个开关。 */
  if (ViaArg != NULL) {
    const char *ClashName = NULL;

    if (strcmp(ViaArg, "d3d11") != 0) {
      printf("vdecprobe: -via has '%s', this program decodes through d3d11 only\n", ViaArg);
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if (A.Av1File[0] == '\0') {
      printf("vdecprobe: -via d3d11 needs -file <stream> and exactly one of -h264, -hevc, -vp9 or -av1\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((((DoH264 != 0) ? 1 : 0) + ((DoHevc != 0) ? 1 : 0) + ((DoVp9 != 0) ? 1 : 0) + ((DoAv1 != 0) ? 1 : 0) != 1) ||
        (Mpeg.Mpeg1 != 0) || (Mpeg.Mpeg2 != 0) || (Mpeg.Mpeg4 != 0) || (DoVp8 != 0) || (DoJpeg != 0)) {
      printf("vdecprobe: -via d3d11 needs exactly one of -h264, -hevc, -vp9 or -av1 (-mpeg1, -mpeg2, -mpeg4, -vp8 "
             "and -jpeg have no d3d11 backend)\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    /* 冲突开关：直通方式的开关、其他各组、选 D3D9 适配器的 -adapter 与能力组的 -expect-*，取第一个给出的 */
    VpViaClash(&ClashName, DoScan, "-scan");
    VpViaClash(&ClashName, DoRegs, "-regs");
    VpViaClash(&ClashName, A.DumpMem != 0, "-mem");
    VpViaClash(&ClashName, DoDump, "-dump");
    VpViaClash(&ClashName, A.DumpFile[0] != '\0', "-c");
    VpViaClash(&ClashName, LoadGiven, "-load");
    VpViaClash(&ClashName, FrameGapGiven, "-frame-gap");
    VpViaClash(&ClashName, A.Vp9RegsFile[0] != '\0', "-vp9-regs");
    VpViaClash(&ClashName, A.YuvRef[0] != '\0', "-yuvref");
    VpViaClash(&ClashName, A.Av1Grid != 0, "-grid");
    VpViaClash(&ClashName, A.Av1DecMd5 != 0, "-decmd5");
    VpViaClash(&ClashName, A.Av1RectCount != 0u, "-rect");
    VpViaClash(&ClashName, A.Av1Exp != 0u, "-av1exp");
    VpViaClash(&ClashName, DoReject, "-reject");
    VpViaClash(&ClashName, DoEmpty, "-empty");
    VpViaClash(&ClashName, DoPcm, "-pcm");
    VpViaClash(&ClashName, DoFault, "-fault");
    VpViaClash(&ClashName, DoAv1Fault, "-av1fault");
    VpViaClash(&ClashName, DoMcore, "-mcore");
    VpViaClash(&ClashName, McoreLeadGiven, "-mcorelead");
    VpViaClash(&ClashName, DoMcoreFault, "-mcorefault");
    VpViaClash(&ClashName, DoEngineTdr, "-enginetdr");
    VpViaClash(&ClashName, DoRga3, "-rga3");
    VpViaClash(&ClashName, DoRga3Reject, "-rga3reject");
    VpViaClash(&ClashName, DoRga3Fault, "-rga3fault");
    VpViaClash(&ClashName, DoIep2, "-iep2");
    VpViaClash(&ClashName, DoIep2Reject, "-iep2reject");
    VpViaClash(&ClashName, DoIep2Fault, "-iep2fault");
    VpViaClash(&ClashName, DoJpegReject, "-jpegreject");
    VpViaClash(&ClashName, DoD3d11Caps, "-d3d11caps");
    VpViaClash(&ClashName, DoD3d11Dec, "-d3d11dec");
    VpViaClash(&ClashName, DoD3d11Mf, "-d3d11mf");
    VpViaClash(&ClashName, DoD3d11Vp, "-d3d11vp");
    VpViaClash(&ClashName, DoD3d11E2e, "-d3d11e2e");
    VpViaClash(&ClashName, DoD3d11Legacy, "-d3d11legacy");
    VpViaClash(&ClashName, DoD3d11Jpeg, "-d3d11jpeg");
    VpViaClash(&ClashName, DoD3d11MfJpeg, "-d3d11mfjpeg");
    VpViaClash(&ClashName, DoD3d9Caps, "-d3d9caps");
    VpViaClash(&ClashName, DoD3d9Dec, "-d3d9dec");
    VpViaClash(&ClashName, DoD3d9Mf, "-d3d9mf");
    VpViaClash(&ClashName, DoD3d9Vp, "-d3d9vp");
    VpViaClash(&ClashName, DoDxvahd, "-dxvahd");
    VpViaClash(&ClashName, Mpeg.D3d9Mpeg2 != 0, "-d3d9mpeg2");
    VpViaClash(&ClashName, Mpeg.D3d9Mpeg1 != 0, "-d3d9mpeg1");
    VpViaClash(&ClashName, Mpeg.D3d9Mpeg4 != 0, "-d3d9mpeg4");
    VpViaClash(&ClashName, Mpeg.D3d9Vp8 != 0, "-d3d9vp8");
    VpViaClash(&ClashName, AdapterIndex >= 0, "-adapter");
    VpViaClash(&ClashName, ExpectGiven != NULL, ExpectGiven);
    if (ClashName != NULL) {
      printf("vdecprobe: -via d3d11 cannot be combined with %s (one run decodes one stream through d3d11 and "
             "writes one CONF line)\n", ClashName);
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((LuidArg[0] != '\0') && (AnyAdapter == 0)) {
      printf("vdecprobe: -Luid with -via d3d11 needs -anyadapter (without it the adapter of this driver is used)\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((AnyAdapter != 0) && (LuidArg[0] != '\0')) {
      if (ParseLuid(LuidArg, &g_vpAnyLuid) == 0) {
        printf("vdecprobe: -Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)\n", LuidArg);
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      g_vpAnyLuidSet = 1;
    }
  }
  /* -h264conf 自带四段的表、逐段读磁盘上的码流，不与别的组或 -file 共用一轮：与它们同给时报错退出。 */
  if ((DoH264Conf != 0) &&
      ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoVp9 != 0) ||
       (DoHevc != 0) || (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoEngineTdr != 0) ||
       (DoMcore != 0) || (DoMcoreFault != 0) || (DoRga3 != 0) || (DoRga3Reject != 0) ||
       (DoRga3Fault != 0) || (DoIep2 != 0) || (DoIep2Reject != 0) || (DoIep2Fault != 0) ||
       (DoDump != 0) || (DoScan != 0) || (DoD3d11Caps != 0) || (DoD3d11Dec != 0) || (DoD3d11Mf != 0) ||
       (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) || (DoD3d9Dec != 0) || (DoD3d9Mf != 0) ||
       (DoD3d9Vp != 0) || (DoDxvahd != 0) || (DoVp8 != 0) || (DoJpeg != 0) || (DoJpegReject != 0) ||
       (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) || (LoadGiven != 0) ||
       (A.Av1File[0] != '\0') || (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0))) {
    printf("vdecprobe: -h264conf runs alone (it decodes its own four streams from disk and shares the node 1 "
           "preconditions with the other groups); usage: -h264conf <dir>\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((LoadGiven != 0) &&
      ((((DoVp9 != 0) + (DoRga3 != 0)) != 1) || (A.Av1File[0] != '\0') || (DoReject != 0) || (DoEmpty != 0) ||
       (DoPcm != 0) || (DoH264 != 0) || (DoHevc != 0) || (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) ||
       (DoMcore != 0) || (DoMcoreFault != 0) || (DoRga3Reject != 0) || (DoRga3Fault != 0) || (DoIep2 != 0) ||
       (DoIep2Reject != 0) || (DoIep2Fault != 0) || (DoDump != 0) || (DoD3d11Caps != 0) ||
       (DoD3d11Dec != 0) || (DoD3d11Mf != 0) || (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) ||
       (DoD3d9Dec != 0) || (DoD3d9Mf != 0) || (DoD3d9Vp != 0) || (DoDxvahd != 0) ||
       (DoVp8 != 0) || (DoJpeg != 0) || (DoJpegReject != 0) || (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) ||
       (DoD3d11MfJpeg != 0) || (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0))) {
    printf("vdecprobe: -load requires -vp9 or -rga3 without -file or any other test group; "
           "usage: -load <seconds>, 1..600 (with -vp9 or -rga3)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=2\n");
    return 2;
  }
  if ((McoreLeadGiven != 0) && (DoMcore == 0) && (DoMcoreFault == 0)) {
    printf("vdecprobe: -mcorelead requires -mcore or -mcorefault; "
           "usage: -mcorelead <jobs>, 1..512\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=2\n");
    return 2;
  }
  /* -frame-gap 只作用于 -pcm 与 -h264 的内置向量（-h264 -file 的逐帧路径不读它） */
  if ((FrameGapGiven != 0) && (((DoPcm == 0) && (DoH264 == 0)) || (A.Av1File[0] != '\0'))) {
    printf("vdecprobe: -frame-gap requires -pcm or -h264 without -file; usage: -frame-gap <ms>, 0..%u\n",
           VP_FRAME_GAP_MAX_MS);
    Usage();
    printf("RESULT pass=0 fail=0 exit=2\n");
    return 2;
  }
  /* -enginetdr 单独运行：每次运行只让系统模拟一次引擎超时，其后设备要重建，不与别的组共用一轮 */
  if ((DoEngineTdr != 0) &&
      ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoVp9 != 0) || (DoHevc != 0) ||
       (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) ||
       (DoRga3 != 0) || (DoRga3Reject != 0) || (DoRga3Fault != 0) || (DoIep2 != 0) || (DoIep2Reject != 0) ||
       (DoIep2Fault != 0) || (DoDump != 0) || (DoScan != 0) || (DoD3d11Caps != 0) || (DoD3d11Dec != 0) ||
       (DoD3d11Mf != 0) || (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) || (DoD3d9Dec != 0) ||
       (DoD3d9Mf != 0) || (DoD3d9Vp != 0) || (DoDxvahd != 0) || (DoVp8 != 0) || (DoJpeg != 0) ||
       (DoJpegReject != 0) || (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) ||
       (LoadGiven != 0) || (A.Av1File[0] != '\0') || (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0))) {
    printf("vdecprobe: -enginetdr runs alone (one simulated engine timeout per run, followed by a device rebuild)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if (((DoRga3 != 0) || (DoRga3Reject != 0) || (DoRga3Fault != 0)) &&
      ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoVp9 != 0) || (DoHevc != 0) ||
       (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) ||
       (DoDump != 0) || (DoScan != 0) || (DoD3d11Caps != 0) || (DoD3d11Dec != 0) || (DoD3d11Mf != 0) ||
       (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) || (DoD3d9Dec != 0) || (DoD3d9Mf != 0) ||
       (DoD3d9Vp != 0) || (DoDxvahd != 0) || (DoVp8 != 0) || (DoJpeg != 0) || (DoJpegReject != 0) ||
       (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) || ((LoadGiven != 0) && (DoRga3 == 0)) ||
       (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0))) {
    printf("vdecprobe: -rga3, -rga3reject and -rga3fault run alone (each opens its own adapter, device and "
           "unit-7 context and does not use the node 1 preconditions the other groups share)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if (((DoRga3 != 0) + (DoRga3Reject != 0) + (DoRga3Fault != 0)) > 1) {
    printf("vdecprobe: -rga3, -rga3reject and -rga3fault are three separate groups; give one of them\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* -iep2 三组与 -rga3 三组一样自带适配器、设备与上下文，因此同样要求单独运行；与 -rga3 不同的是
     三个 IEP2 开关可以同时给出：每个组各开一份适配器，电脑上（没有本驱动的适配器）三组各记一行 SKIP。 */
  if (((DoIep2 != 0) || (DoIep2Reject != 0) || (DoIep2Fault != 0)) &&
      ((DoRga3 != 0) || (DoRga3Reject != 0) || (DoRga3Fault != 0) ||
       (DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoVp9 != 0) || (DoHevc != 0) ||
       (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) ||
       (DoDump != 0) || (DoScan != 0) || (DoD3d11Caps != 0) || (DoD3d11Dec != 0) || (DoD3d11Mf != 0) ||
       (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) || (DoD3d9Dec != 0) || (DoD3d9Mf != 0) ||
       (DoD3d9Vp != 0) || (DoDxvahd != 0) || (DoVp8 != 0) || (DoJpeg != 0) || (DoJpegReject != 0) ||
       (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) || (LoadGiven != 0) ||
       (VlkAnyKmt(&Mpeg) != 0) || (VlkAnyD3d(&Mpeg) != 0))) {
    printf("vdecprobe: -iep2, -iep2reject and -iep2fault run alone (each opens its own adapter, device and "
           "unit-8 context and does not use the node 1 preconditions the other groups share); the three of them "
           "may be given together\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.DumpFile[0] != '\0') && (DoDump == 0)) {
    printf("vdecprobe: -c is only valid together with -dump\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.Vp9RegsFile[0] != '\0') && (DoVp9 == 0) && (DoDump == 0)) {
    printf("vdecprobe: -vp9-regs is only valid together with -vp9 or -dump\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.Vp9RegsFile[0] != '\0') && (A.DumpFile[0] != '\0')) {
    printf("vdecprobe: -vp9-regs is not valid with -dump -c (the generated regression arrays would be replaced)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.Vp9RegsFile[0] != '\0') && (A.Av1File[0] != '\0')) {
    printf("vdecprobe: -vp9-regs is not valid with -file (the external table is indexed by the built-in segment)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((DoRegs != 0) && (DoScan == 0)) {
    printf("vdecprobe: -regs is only valid together with -scan\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.DumpMem != 0) && (DoDump == 0) && ((DoScan == 0) || (DoRegs == 0))) {
    printf("vdecprobe: -mem is only valid together with -dump or -scan -regs\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.DumpMem != 0) && (A.Vp9RegsFile[0] != '\0')) {
    printf("vdecprobe: -mem is not valid with -vp9-regs (the write tables are replaced from the text)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  {
    if ((A.Av1Obu != VPA_UNIT_IVF) && ((A.Av1File[0] == 0) || (DoAv1 == 0))) {
      printf("vdecprobe: -obu is only valid together with -av1 -file (or -scan -av1 -file)\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }

    const int Groups = ((DoH264 != 0) ? 1 : 0) + ((DoHevc != 0) ? 1 : 0) + ((DoVp9 != 0) ? 1 : 0) +
                       ((DoAv1 != 0) ? 1 : 0) + ((Mpeg.Mpeg1 != 0) ? 1 : 0) + ((Mpeg.Mpeg2 != 0) ? 1 : 0) +
                       ((Mpeg.Mpeg4 != 0) ? 1 : 0) + ((DoVp8 != 0) ? 1 : 0) + ((DoJpeg != 0) ? 1 : 0);
    /* -file 的格式组：-mpeg1 与 -mpeg2 等价（语法由码流定），-mpeg4 读 MPEG-4 Part 2 的基本流，-vp8 读
       以 DKIF 开头、fourcc 为 VP80 的 IVF，-jpeg 读一份以 FF D8 起头的文件。 */
    const int FileGroups = ((DoH264 != 0) ? 1 : 0) + ((DoHevc != 0) ? 1 : 0) + ((DoVp9 != 0) ? 1 : 0) +
                           ((DoAv1 != 0) ? 1 : 0) + ((Mpeg.Mpeg1 != 0) ? 1 : 0) + ((Mpeg.Mpeg2 != 0) ? 1 : 0) +
                           ((Mpeg.Mpeg4 != 0) ? 1 : 0) + ((DoVp8 != 0) ? 1 : 0) + ((DoJpeg != 0) ? 1 : 0);
    /* 其余各组都不读 -file（-jpegreject、-d3d11legacy、-d3d11jpeg、-d3d11mfjpeg 与 DXVA2 的四组）：
       与 -file 同给时没有一种明确的容器读法，一并拒绝。 */
    const int OtherGroups = ((DoJpegReject != 0) ? 1 : 0) +
                            ((DoD3d11Legacy != 0) ? 1 : 0) + ((DoD3d11Jpeg != 0) ? 1 : 0) +
                            ((DoD3d11MfJpeg != 0) ? 1 : 0) + ((VlkAnyD3d(&Mpeg) != 0) ? 1 : 0);

    if ((A.Av1File[0] != '\0') && ((FileGroups != 1) || (OtherGroups != 0))) {
      printf("vdecprobe: -file needs exactly one of -h264, -hevc, -vp9, -av1, -mpeg1, -mpeg2, -mpeg4, -vp8 "
             "or -jpeg and no other test group (the format decides how the container is read)\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((A.Av1File[0] != '\0') && ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoAv1Fault != 0) ||
                                   (DoFault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) || (DoDump != 0))) {
      printf("vdecprobe: -file cannot be combined with -reject, -empty, -pcm, -av1fault, -fault, -mcore, "
             "-mcorefault or -dump\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((DoScan != 0) && ((A.Av1File[0] == '\0') || (Groups == 0))) {
      printf("vdecprobe: -scan needs -file <stream> and one of -h264, -hevc, -vp9, -av1, -mpeg1, -mpeg2, "
             "-mpeg4, -vp8 or -jpeg\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if ((DoScan != 0) && ((A.Av1Md5[0] != '\0') || (A.Md5All[0] != '\0') || (A.YuvRef[0] != '\0') ||
                          (A.SaveDir[0] != '\0') || (A.DumpFile[0] != '\0') ||
                          (A.Vp9RegsFile[0] != '\0') || (LoadGiven != 0) || (DoReject != 0) || (DoEmpty != 0) ||
                          (DoPcm != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoMcore != 0) ||
                          (DoMcoreFault != 0) || (DoDump != 0) || (DoD3d11Caps != 0) || (DoD3d11Dec != 0) ||
                          (DoD3d11Mf != 0) || (DoD3d11Vp != 0) || (DoD3d11E2e != 0) || (DoD3d9Caps != 0) ||
                          (DoD3d9Dec != 0) || (DoD3d9Mf != 0) || (DoD3d9Vp != 0) || (DoDxvahd != 0))) {
      printf("vdecprobe: -scan runs alone with -file and one format group; it reads no reference, "
             "saves no frame and builds no device\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  if ((A.Av1Md5[0] != '\0') && (A.Av1File[0] == '\0')) {
    printf("vdecprobe: -md5 is only valid together with -file\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* 旧格式的文件码流按 -yuvref 的整段 YUV 比，不读逐帧清单与整段摘要：两种参照的形状不同，
     同给时说不清以哪一项判。 */
  if ((A.Av1Md5[0] != '\0') && (A.Av1File[0] != '\0') &&
      ((Mpeg.Mpeg1 != 0) || (Mpeg.Mpeg2 != 0) || (Mpeg.Mpeg4 != 0))) {
    printf("vdecprobe: -md5 is not read for the legacy formats; -mpeg1, -mpeg2 and -mpeg4 take -yuvref\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  /* -jpeg -file 的参照是 WIC 在电脑上解同一份字节得到的像素（PSNR），不读逐帧清单与整段摘要：三者的
     形状不同，同给时说不清以哪一项判。 */
  if ((A.Av1Md5[0] != '\0') && (A.Av1File[0] != '\0') && (DoJpeg != 0)) {
    printf("vdecprobe: -md5 is not read for -jpeg; its one frame is compared with WIC by psnr\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if (A.YuvRef[0] != '\0') {
    if ((A.Av1File[0] == '\0') || ((Mpeg.Mpeg1 == 0) && (Mpeg.Mpeg2 == 0) && (Mpeg.Mpeg4 == 0))) {
      printf("vdecprobe: -yuvref is only valid together with -file and one of -mpeg1, -mpeg2 or -mpeg4\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
    if (DoScan != 0) {
      printf("vdecprobe: -scan decodes nothing and reads no reference; give -yuvref only to a decode run\n");
      Usage();
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  /* 旧格式、VP8 与 JPEG 都不做 -scan -regs 的写表输出：本版只为文件码流建段与过库，写表的比对留给内置向量与对照台。 */
  if ((DoScan != 0) && (DoRegs != 0) &&
      ((Mpeg.Mpeg1 != 0) || (Mpeg.Mpeg2 != 0) || (Mpeg.Mpeg4 != 0) || (DoVp8 != 0) || (DoJpeg != 0))) {
    printf("vdecprobe: -scan -regs is not available for the legacy formats, -vp8 and -jpeg (their write tables "
           "are not dumped)\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((A.Md5All[0] != '\0') &&
      ((A.Av1File[0] == '\0') || ((DoH264 == 0) && (DoHevc == 0) && (DoVp9 == 0) && (DoAv1 == 0) && (DoVp8 == 0)))) {
    printf("vdecprobe: -md5all is only read by -h264 -file, -hevc -file, -vp9 -file, -av1 -file and -vp8 -file\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if ((AdapterIndex >= 0) && (DoD3d9Caps == 0) && (DoD3d9Dec == 0) && (DoD3d9Mf == 0) && (DoD3d9Vp == 0) &&
      (DoDxvahd == 0) && (VlkAnyD3d(&Mpeg) == 0)) {
    printf("vdecprobe: -adapter is only valid together with -d3d9caps, -d3d9dec, -d3d9mf, -d3d9vp, -dxvahd or one "
           "of -d3d9mpeg2, -d3d9mpeg1, -d3d9mpeg4, -d3d9vp8\n");
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }
  if (A.SaveDir[0] != '\0') {
    if (CreateDirectoryA(A.SaveDir, NULL) == 0 && GetLastError() != ERROR_ALREADY_EXISTS) {
      printf("vdecprobe: cannot create the -save directory \"%s\": gle=%lu\n", A.SaveDir, GetLastError());
      printf("RESULT pass=0 fail=0 exit=64\n");
      return 64;
    }
  }
  if ((DoReject == 0) && (DoEmpty == 0) && (DoPcm == 0) && (DoH264 == 0) && (DoVp9 == 0) && (DoHevc == 0) &&
      (DoAv1 == 0) && (DoAv1Fault == 0) && (DoFault == 0) && (DoEtwFault == 0) && (DoMcore == 0) && (DoMcoreFault == 0) && (DoDump == 0) && (DoD3d11Caps == 0) &&
      (DoD3d11Dec == 0) &&
      (DoD3d11Mf == 0) && (DoD3d11Vp == 0) && (DoD3d11E2e == 0) && (DoD3d9Caps == 0) && (DoD3d9Dec == 0) &&
      (DoD3d9Mf == 0) && (DoD3d9Vp == 0) && (DoDxvahd == 0) && (DoVp8 == 0) && (DoJpeg == 0) && (DoJpegReject == 0) &&
      (DoD3d11Legacy == 0) && (DoD3d11Jpeg == 0) && (DoD3d11MfJpeg == 0) && (VlkAnyKmt(&Mpeg) == 0) &&
      (VlkAnyD3d(&Mpeg) == 0) && (DoEngineTdr == 0)) {
    DoReject = 1;
    DoEmpty = 1;
    DoPcm = 1;
    DoH264 = 1;
    DoVp9 = 1;
    DoHevc = 1;
    DoAv1 = 1;
  }
  if (A.TimeoutMs == 0) {
    A.TimeoutMs = VP_TIMEOUT_MS;
  }

  if (VpAv1ObuContainerOk (A.Av1File, A.Av1Obu) == 0) {
    Usage();
    printf("RESULT pass=0 fail=0 exit=64\n");
    return 64;
  }

  /* -rga3、-rga3reject 与 -rga3fault：各自单独运行（上面的检查保证没有别的组一起给出，三个
     开关也只给一个）。每个组自带适配器、设备、单元 7 的上下文与命令缓冲，不经过下面的节点 1
     前提；RESULT 行多一个 skip 字段（组级与项级跳过的合计）。 */
  if (DoRga3 != 0) {
    int Skips;

    Info("group -rga3");
    if (LoadGiven != 0) {
      Skips = VpRunRga3Load((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs, LoadSeconds);
    } else {
      Skips = VpRunRga3((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    }
    VpPlansFree();
    printf("RESULT pass=%d fail=%d skip=%d exit=%d\n", g_pass, g_fail, Skips, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }
  if (DoRga3Reject != 0) {
    int Skips;

    Info("group -rga3reject");
    Skips = VpRunRga3Reject((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    VpPlansFree();
    printf("RESULT pass=%d fail=%d skip=%d exit=%d\n", g_pass, g_fail, Skips, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }
  if (DoRga3Fault != 0) {
    int Skips;

    Info("group -rga3fault");
    Skips = VpRunRga3Fault((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    VpPlansFree();
    printf("RESULT pass=%d fail=%d skip=%d exit=%d\n", g_pass, g_fail, Skips, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  /* -iep2、-iep2reject 与 -iep2fault：三个组各自单独运行（上面的检查保证没有别的组一起给出），可以同时
     给出——每个组各开一份适配器、设备、单元 8 的上下文与命令缓冲，不经过下面的节点 1 前提；RESULT 行
     多一个 skip 字段（组级与项级跳过的合计）。 */
  if ((DoIep2 != 0) || (DoIep2Reject != 0) || (DoIep2Fault != 0)) {
    int Skips;

    if (DoIep2 != 0) {
      Info("group -iep2");
      (void)VpRunIep2((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    }
    if (DoIep2Reject != 0) {
      Info("group -iep2reject");
      (void)VpRunIep2Reject((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    }
    if (DoIep2Fault != 0) {
      Info("group -iep2fault");
      (void)VpRunIep2Fault((LuidArg[0] != '\0') ? LuidArg : NULL, A.TimeoutMs);
    }
    Skips = g_iep2Skip;                            /* 三个组共用的累计值：同时给出时不重复计 */
    VpPlansFree();
    printf("RESULT pass=%d fail=%d skip=%d exit=%d\n", g_pass, g_fail, Skips, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  if (DoDump != 0) {
    VpDumpAll(&A);
    VpPlansFree();
    printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  /* -scan：不建设备、不要管理员。只建段与逐帧过库，每段写一行 CONF-SCAN；error 记一条失败，
     其余（ok、unsupported、parser）都算通过——后两者是码流或解析器的边界，不是本程序的问题。
     -regs 把写表开关交给扫描（-mem 另写块图与私有表），不带时输出与不带该开关时逐字节相同。 */
  if (DoScan != 0) {
    /* 旧格式的语法由码流定：这里按开关给出一个，外层再按建好的段取段自己的格式号（MPEG-4 的码流格式
       恒为 mpeg4）。 */
    uint32_t Codec = (DoH264 != 0) ? VCF_CODEC_H264
                   : ((DoHevc != 0) ? VCF_CODEC_HEVC
                   : ((DoVp9 != 0) ? VCF_CODEC_VP9
                   : ((DoAv1 != 0) ? VCF_CODEC_AV1
                   : ((DoVp8 != 0) ? VCF_CODEC_VP8
                   : ((Mpeg.Mpeg4 != 0) ? VCF_CODEC_MPEG4
                   : ((Mpeg.Mpeg1 != 0) ? VCF_CODEC_MPEG1
                   : ((DoJpeg != 0) ? VCF_CODEC_JPEG : VCF_CODEC_MPEG2)))))));
    uint32_t Flags = ((DoRegs != 0) ? VCF_SCAN_REGS : 0u) | ((A.DumpMem != 0) ? VCF_SCAN_MEM : 0u);
    uint32_t Rc = VcfScanOne(Codec, A.Av1File, A.Av1Obu, Flags);

    if (Rc == VCF_ERROR) {
      g_fail++;
    } else {
      g_pass++;
    }
    VpPlansFree();
    printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  /* -jpegreject：不建设备、只过库（vdecprobe_jpeg.h），先于其他组运行；单独给出时到此为止。 */
  if (DoJpegReject != 0) {
    Info("group -jpegreject");
    RunJpegRejectGroup(&A);
    if ((DoReject == 0) && (DoEmpty == 0) && (DoPcm == 0) && (DoH264 == 0) && (DoVp9 == 0) && (DoHevc == 0) &&
        (DoAv1 == 0) && (DoAv1Fault == 0) && (DoFault == 0) && (DoMcore == 0) && (DoMcoreFault == 0) && (DoVp8 == 0) &&
        (DoJpeg == 0) && (DoD3d11Caps == 0) && (DoD3d11Dec == 0) && (DoD3d11Mf == 0) && (DoD3d11Vp == 0) &&
        (DoD3d11E2e == 0) && (DoD3d11Legacy == 0) && (DoD3d11Jpeg == 0) && (DoD3d11MfJpeg == 0) && (DoD3d9Caps == 0) &&
        (DoD3d9Dec == 0) &&
        (DoD3d9Mf == 0) &&
        (DoD3d9Vp == 0) && (DoDxvahd == 0) && (VlkAnyKmt(&Mpeg) == 0) && (VlkAnyD3d(&Mpeg) == 0)) {
      VpPlansFree();
      printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
      return (g_fail == 0) ? 0 : 1;
    }
  }

  /* D3D11 五组与 D3D9 五组：只在显式给出时运行，不进缺省组。给了几组就按下表的固定次序都运行，最后打一行
     RESULT。每组各自选适配器、建设备，不用下面 D3DKMT 那一套前提（适配器、KMT 设备、节点 1 的上下文、日志、
     命令缓冲）；因此与 D3DKMT 各组同时给出时只运行这些组，并写一行 INFO 说明。 */
  if ((DoD3d11Caps != 0) || (DoD3d11Dec != 0) || (DoD3d11Mf != 0) || (DoD3d11Vp != 0) || (DoD3d11E2e != 0) ||
      (DoD3d11Legacy != 0) || (DoD3d11Jpeg != 0) || (DoD3d11MfJpeg != 0) ||
      (DoD3d9Caps != 0) || (DoD3d9Dec != 0) || (DoD3d9Mf != 0) || (DoD3d9Vp != 0) || (DoDxvahd != 0) ||
      (VlkAnyD3d(&Mpeg) != 0)) {
    static const struct {
      const char *Switch;
      void      (*Run) (APP *A, int AnyAdapter, int ExpectOn);
    } k_groups[8] = {
      { "-d3d11caps", VpRunD3d11Caps }, { "-d3d11dec", VpRunD3d11Dec }, { "-d3d11mf", VpRunD3d11Mf },
      { "-d3d11vp", VpRunD3d11Vp }, { "-d3d11e2e", VpRunD3d11E2e }, { "-d3d11legacy", VpRunD3d11Legacy },
      { "-d3d11jpeg", VpRunD3d11Jpeg }, { "-d3d11mfjpeg", VpRunD3d11MfJpeg }
    };
    const int Given[8] = { DoD3d11Caps, DoD3d11Dec, DoD3d11Mf, DoD3d11Vp, DoD3d11E2e, DoD3d11Legacy, DoD3d11Jpeg,
                           DoD3d11MfJpeg };
    const int ExpectOn = (ExpectH264 == -1) ? 1 : ExpectH264;

    /* -anyadapter 带 -Luid：D3D11 各组在这块显卡上核对探针，不用系统缺省硬件适配器 */
    if ((AnyAdapter != 0) && (LuidArg[0] != '\0')) {
      if (ParseLuid(LuidArg, &g_vpAnyLuid) == 0) {
        printf("vdecprobe: -Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)\n", LuidArg);
        printf("RESULT pass=0 fail=0 exit=64\n");
        return 64;
      }
      g_vpAnyLuidSet = 1;
    }
    /* 不给 -expect-av1 时按节点元数据的名字推 AV1 期望（两侧共用 VpAv1ExpectQuery）。-anyadapter 时各组不在本驱动
       的适配器上运行，不推。 */
    if ((A.ExpectAv1 < 0) && (AnyAdapter == 0)) {
      A.ExpectAv1 = VpAv1ExpectQuery(&A, (LuidArg[0] != '\0') ? LuidArg : NULL);
    }

    if ((DoReject != 0) || (DoEmpty != 0) || (DoPcm != 0) || (DoH264 != 0) || (DoVp9 != 0) || (DoHevc != 0) ||
        (DoAv1 != 0) || (DoAv1Fault != 0) || (DoFault != 0) || (DoMcore != 0) || (DoMcoreFault != 0) || (DoVp8 != 0) ||
        (DoJpeg != 0) || (VlkAnyKmt(&Mpeg) != 0)) {
      Info("the D3DKMT groups (-reject, -empty, -pcm, -h264, -vp9, -hevc, -av1, -av1fault, -fault, -mcore, "
           "-mcorefault, -mpeg2, -mpeg1, -mpeg4, -vp8, -jpeg) are not run together "
           "with a -d3d11* or a -d3d9* group; run them in a separate invocation");
    }
    for (I = 0; I < 8; I++) {
      if (Given[I] != 0) {
        Info("group %s", k_groups[I].Switch);
        k_groups[I].Run(&A, AnyAdapter, ExpectOn);
      }
    }
    /* D3D9 五组：按 -d3d9caps、-d3d9dec、-d3d9mf、-d3d9vp、-dxvahd 的固定次序运行；-adapter 选适配器（缺省按公共选法
       选本驱动的那个）。 */
    if (DoD3d9Caps != 0) {
      Info("group -d3d9caps");
      VpRunD3d9Caps(&A, AdapterIndex, ExpectOn, A.ExpectHevc, A.ExpectAv1);
    }
    if (DoD3d9Dec != 0) {
      Info("group -d3d9dec");
      VpRunD3d9Dec(&A, AdapterIndex, ExpectOn, A.ExpectHevc, A.ExpectAv1);
    }
    if (DoD3d9Mf != 0) {
      Info("group -d3d9mf");
      VpRunD3d9Mf(&A, AdapterIndex, ExpectOn);
    }
    if (DoD3d9Vp != 0) {
      Info("group -d3d9vp");
      VpRunD3d9Vp(&A, AdapterIndex, ExpectOn);
    }
    if (DoDxvahd != 0) {
      Info("group -dxvahd");
      VpRunDxvahd(&A, AdapterIndex, ExpectOn);
    }
    VlrRunD3d(&A, &Mpeg, AdapterIndex);               /* -d3d9mpeg2（vdecprobe_mpeg_d3d.h）；-d3d11legacy 在上面的组表里 */
    VpPlansFree();
    printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  /* -file 的参照（-md5 的逐帧清单与 -md5all 的整段摘要）在找适配器之前读入并核对：参照文件
     错是输入错误、与驱动无关，电脑上就应报出，不报 "no adapter"。逐帧清单的表按文件的实际
     行数分配；五组共用这一份，进程末释放。 */
  VdcExpectInit(&FileExpect);
  if ((A.Av1File[0] != '\0') && ((DoH264 != 0) || (DoVp9 != 0) || (DoHevc != 0) || (DoAv1 != 0) ||
                                 (DoVp8 != 0))) {
    char Why[640];

    Why[0] = '\0';
    if (VpConfExpect(&A, &FileExpect, Why, sizeof(Why)) == 0) {
      if (DoH264 != 0) {
        VpFileExpectFailed(&A, VCF_CODEC_H264, Why);
      }
      if (DoVp9 != 0) {
        VpFileExpectFailed(&A, VCF_CODEC_VP9, Why);
      }
      if (DoHevc != 0) {
        VpFileExpectFailed(&A, VCF_CODEC_HEVC, Why);
      }
      if (DoAv1 != 0) {
        VpFileExpectFailed(&A, VCF_CODEC_AV1, Why);
      }
      if (DoVp8 != 0) {
        VpFileExpectFailed(&A, VCF_CODEC_VP8, Why);
      }
      VpConfExpectFree(&FileExpect);
      printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
      return (g_fail == 0) ? 0 : 1;
    }
  }

  /* -via d3d11：参照已在上面读好（读不进来时已写 CONF 并退出）；不用下面 D3DKMT 的五项前提。 */
  if (ViaArg != NULL) {
    const uint32_t ViaCodec = (DoH264 != 0) ? VCF_CODEC_H264
                            : ((DoHevc != 0) ? VCF_CODEC_HEVC : ((DoVp9 != 0) ? VCF_CODEC_VP9 : VCF_CODEC_AV1));

    VpRunViaD3d11(&A, ViaCodec, &FileExpect, AnyAdapter);
    VpConfExpectFree(&FileExpect);
    VpPlansFree();
    printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
    return (g_fail == 0) ? 0 : 1;
  }

  /*
   * 旧格式的 -file：先建段（纯逻辑，不碰设备），再按段的显示尺寸读 -yuvref 的参照。两者都在找适配器、
   * 建设备之前：码流与参照读不进来是输入错误，电脑上就应报出，不报 "no adapter"。建好的段留在 MpegSeg，
   * 前提都过之后由 VlkRunLegacyFile（MPEG-1/2）或 VlkRunLegacyMpeg4File（MPEG-4 Part 2）解码。
   */
  memset (&MpegSeg, 0, sizeof (MpegSeg));
  memset (&MpegRef, 0, sizeof (MpegRef));
  if ((A.Av1File[0] != '\0') && ((Mpeg.Mpeg1 != 0) || (Mpeg.Mpeg2 != 0) || (Mpeg.Mpeg4 != 0))) {
    char     Why[640];
    char     InitName[192];
    uint32_t Codec = (Mpeg.Mpeg4 != 0) ? VCF_CODEC_MPEG4
                   : ((Mpeg.Mpeg1 != 0) ? VCF_CODEC_MPEG1 : VCF_CODEC_MPEG2);
    uint32_t Rc;

    Why[0] = '\0';
    VdcSegmentName (A.Av1File, InitName, sizeof (InitName));
    Rc = VcfBuild (Codec, A.Av1File, A.Av1Obu, &MpegSeg, Why, sizeof (Why));
    if (Rc != VCF_PASS) {
      char Name2[192];

      snprintf (Name2, sizeof (Name2), "%s-init", InitName);
      if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
        printf ("TEST %s SKIP  %s\n", Name2, Why);
      } else {
        Test (Name2, 0, Why);
      }
      VpFileConfLine (&A, Codec, Rc, Why);
      printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
      return (g_fail == 0) ? 0 : 1;
    }
    /* 子段的尺寸越出 VDPU121 的布局：记 SKIP 与 unsupported，同样在找适配器之前，不提交作业。 */
    if (VpMpegLayoutRefused (&MpegSeg.Mpeg, Why, sizeof (Why)) != 0) {
      char Name2[192];

      snprintf (Name2, sizeof (Name2), "%s-init", InitName);
      printf ("TEST %s SKIP  %s\n", Name2, Why);
      VpFileConfLine (&A, MpegSeg.Mpeg.C.Codec, VCF_UNSUPPORTED, Why);
      VcfSegFree (&MpegSeg);
      printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
      return (g_fail == 0) ? 0 : 1;
    }
    MpegSegOk = 1;
    if (A.YuvRef[0] != '\0') {
      /* 显示宽高取公共头：MPEG-1/2 与 MPEG-4 建段时都填它，参照按同一对取值算帧字节数。 */
      if (VclRefOpen (&MpegRef, A.YuvRef, MpegSeg.Mpeg.C.Width, MpegSeg.Mpeg.C.Height, Why, sizeof (Why)) == 0) {
        char Name2[192];

        snprintf (Name2, sizeof (Name2), "%s-init", InitName);
        Test (Name2, 0, Why);
        VpFileConfLine (&A, MpegSeg.Mpeg.C.Codec, VCF_ERROR, Why);
        VcfSegFree (&MpegSeg);
        printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
        return (g_fail == 0) ? 0 : 1;
      }
    }
  }

  /*
   * -jpeg -file：先建段（只走标记段与能力核对，不碰设备），再解出这一份文件的两份参照——VpjParse 的
   * 结果（直接提交的入参）与 WIC 的像素（PSNR 的参照）。三者都在找适配器、建设备之前取好：码流与它在
   * 电脑上的解码错是输入错误，与驱动无关。建好的段与参照留在 JpegSeg、JpegParse、JpegRef，前提都过
   * 之后由 RunJpegFile 提交这一帧。
   */
  memset (&JpegSeg, 0, sizeof (JpegSeg));
  memset (&JpegParse, 0, sizeof (JpegParse));
  memset (&JpegRef, 0, sizeof (JpegRef));
  if ((A.Av1File[0] != '\0') && (DoJpeg != 0)) {
    char     Why[640];
    char     InitName[192];
    uint32_t Rc;

    Why[0] = '\0';
    VdcSegmentName (A.Av1File, InitName, sizeof (InitName));
    Rc = VcfBuild (VCF_CODEC_JPEG, A.Av1File, A.Av1Obu, &JpegSeg, Why, sizeof (Why));
    if (Rc == VCF_PASS) {
      const VCF_COMMON *C = VcfSegCommon (&JpegSeg);

      if (VpjParse (C->Data, (uint32_t)C->Bytes, &JpegParse, Why, sizeof (Why)) == 0) {
        Rc = VCF_ERROR;
      } else if (VpjWicDecode (C->Data, (uint32_t)C->Bytes, &JpegRef, Why, sizeof (Why)) == 0) {
        Rc = VCF_ERROR;
      } else if ((JpegRef.W != JpegParse.Width) || (JpegRef.H != JpegParse.Height)) {
        snprintf (Why, sizeof (Why), "WIC reports %ux%u but SOF says %ux%u", (unsigned)JpegRef.W,
                  (unsigned)JpegRef.H, (unsigned)JpegParse.Width, (unsigned)JpegParse.Height);
        Rc = VCF_ERROR;
      }
    }
    if (Rc != VCF_PASS) {
      char Name2[192];

      snprintf (Name2, sizeof (Name2), "%s-init", InitName);
      if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
        printf ("TEST %s SKIP  %s\n", Name2, Why);
      } else {
        Test (Name2, 0, Why);
      }
      VpFileConfLine (&A, VCF_CODEC_JPEG, Rc, Why);
      VpjRefFree (&JpegRef);
      VcfSegFree (&JpegSeg);
      VpConfExpectFree (&FileExpect);
      printf ("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
      return (g_fail == 0) ? 0 : 1;
    }
    JpegSegOk = 1;
  }

  /* 前提本项：适配器、设备、节点 1、上下文、可读日志。任一不通就不执行测试组：没有可判的东西。
     PreWhy 记第一条失败的前提的说明，-file 的 CONF 行在没有任何解码可报时用它当原因。 */
  Open = OpenAdapter(&A, (LuidArg[0] != '\0') ? LuidArg : NULL);
  {
    static const char k_noAdapter[] = "no adapter of this driver was found (install the driver package)";

    Test("adapter", Open, k_noAdapter);
    if (Open == 0) {
      PreWhy = k_noAdapter;
    }
  }
  if (Open != 0) {
    static const char k_noDevice[] = "D3DKMTCreateDevice failed";
    static const char k_oneNode[] = "the system reported only one node";
    static const char k_notVideo[] = "node 1 is not VIDEO_DECODE";
    static const char k_ctx[] = "D3DKMTCreateContextVirtual on node 1 failed: the adapter may report one node "
                                "(set Parameters\\VideoEnable=1 and restart the GPU device, keep HwSch=0); the "
                                "ddi: create context line in the driver log names the reason";
    static const char k_noCtx[] = "D3DKMTCreateContextVirtual on node 1 returned no video context";
    static const char k_log[] = "Escape 0x801 GET_LOG is not readable; it is an admin-level code, run this elevated";
    static const char k_cmd[] = "the 64 KiB command buffer could not be created, mapped or locked; every submission "
                                "would carry CommandLength 0 and would not reach the driver";

    memset(&Cd, 0, sizeof(Cd));
    Cd.hAdapter = A.hAdapter;
    Nt = D3DKMTCreateDevice(&Cd);
    if (Nt == 0) {
      A.hDevice = Cd.hDevice;
    }
    Test("device", (Nt == 0) ? 1 : 0, (Nt == 0) ? "" : k_noDevice);
    if (Nt != 0) {
      PreWhy = k_noDevice;
    }
    if (Nt == 0) {
      /* 先读节点 0，再读节点 1。节点 0 能读而节点 1 读不到：系统只报告了一个节点，这一项失败。
         两个都读不到：元数据这条路本身不可用，节点 1 是否存在改由下面建上下文判定，这里不另判通过。
         读到节点 1：写出引擎类型与名字；类型不是视频解码则失败。 */
      Node0Ok = QueryNode(&A, 0, NULL, 0, NULL);
      NodeOk = QueryNode(&A, VP_NODE_VIDEO, NodeName, sizeof(NodeName), &EngineType);
      /* 节点 1 的元数据判定也算前提：四组都向节点 1 提交，这一项判失败时提交不落在视频单元上，
         TEST 行没有意义。两个都读不到时不判它，Node1Ok 保持 1，节点 1 是否存在由建上下文判定。 */
      if (Node0Ok != 0 && NodeOk == 0) {
        Test("node1", 0, k_oneNode);
        Node1Ok = 0;
        PreWhy = k_oneNode;
      } else if (NodeOk != 0) {
        Info("node1: engine type %u, name \"%s\"", EngineType, NodeName);
        Test("node1", (EngineType == (UINT)DXGK_ENGINE_TYPE_VIDEO_DECODE) ? 1 : 0, k_notVideo);
        if (EngineType != (UINT)DXGK_ENGINE_TYPE_VIDEO_DECODE) {
          Node1Ok = 0;
          PreWhy = k_notVideo;
        }
      } else {
        Info("node1: KMTQAITYPE_NODEMETADATA is not readable for node 0 or node 1; node 1 is judged by creating the context below");
      }
      Nt = CreateVideoContext(&A);
      CtxOk = (Nt == 0 && A.hContext != 0) ? 1 : 0;
      Test("context", CtxOk, (Nt != 0) ? k_ctx : "");
      if (CtxOk == 0) {
        PreWhy = (Nt != 0) ? k_ctx : k_noCtx;
      } else {
        LogOk = LogSeekEnd(&A);
        Test("log", LogOk, k_log);
        if (LogOk == 0) {
          PreWhy = k_log;
        } else {
          CmdOk = CmdSetup(&A);
          Test("cmdbuf", CmdOk, k_cmd);
          if (CmdOk == 0) {
            PreWhy = k_cmd;
          }
        }
      }
    }
  }

  if (Open != 0 && Node1Ok != 0 && CtxOk != 0 && LogOk != 0 && CmdOk != 0) {
    if (DoReject != 0) {
      RunRejectGroup(&A);
    }
    if (DoEmpty != 0) {
      RunEmptyGroup(&A);
    }
    if (DoPcm != 0) {
      RunPcmGroup(&A);
    }
    if (DoH264 != 0) {
      if (A.Av1File[0] != '\0') {
        RunH264File(&A, &FileExpect, NULL);
      } else {
        RunH264Group(&A);
      }
    }
    if (DoH264Conf != 0) {
      RunH264ConfGroup(&A, H264ConfDir);
    }
    if (DoVp9 != 0) {
      if (A.Av1File[0] != '\0') {
        RunVp9File(&A, &FileExpect);
      } else if (LoadGiven != 0) {
        RunVp9Load(&A, LoadSeconds);
      } else {
        RunVp9Group(&A);
      }
    }
    if (DoHevc != 0) {
      if (A.Av1File[0] != '\0') {
        RunHevcFile(&A, &FileExpect);
      } else {
        RunHevcGroup(&A);
      }
    }
    if (DoAv1 != 0) {
      if (A.Av1File[0] != '\0') {
        RunAv1File(&A, &FileExpect);
      } else {
        RunAv1Group(&A);
      }
    }
    if (DoAv1Fault != 0) {
      RunAv1FaultGroup(&A);
    }
    if (DoFault != 0) {
      RunFaultGroup(&A);
    }
    if (DoEtwFault != 0) {
      RunEtwFaultGroup(&A);
    }
    if (DoEngineTdr != 0) {
      RunEngineTdrGroup(&A);
    }
    if (DoMcore != 0) {
      VpRunMcore(&A, McoreLead);
    }
    if (DoMcoreFault != 0) {
      VpRunMcoreFault(&A, McoreLead);
    }
    /* 给了 -file 就只跑文件那一段：内置向量的 -mpeg1、-mpeg2 组不再跑，与 -h264 -file 同一个分派口径
       （-file 只许带一个格式组，因此这里没有别的组要跑）。 */
    if (A.Av1File[0] == '\0') {
      VlkRunKmt(&A, &Mpeg);                           /* -mpeg2、-mpeg1、-mpeg4（vdecprobe_mpegdec.h） */
    }
    if (MpegSegOk != 0) {
      /* 旧格式的 -file：段已经建好，参照给了就逐帧比，没给只判解出帧来。MPEG-4 Part 2 与 MPEG-1/2 是两套
         走读（VOP 与图像），按段自己的格式号分派。 */
      if (MpegSeg.Mpeg.C.Codec == VCF_CODEC_MPEG4) {
        VlkRunLegacyMpeg4File (&A, &MpegSeg, (A.YuvRef[0] != '\0') ? &MpegRef : NULL);
      } else {
        VlkRunLegacyFile (&A, &MpegSeg, (A.YuvRef[0] != '\0') ? &MpegRef : NULL);
      }
    }
    /* -vp8 的 -file：段按 IVF 的帧表逐帧解，参照是 -md5 的清单与 -md5all 的整段摘要；不给 -file 时是
       内置向量的 -vp8 组（-file 只许带一个格式组，因此两者不会同时要跑）。 */
    if (DoVp8 != 0) {
      if (A.Av1File[0] != '\0') {
        RunVp8File(&A, &FileExpect);
      } else {
        RunVp8Group(&A);
      }
    }
    /* -jpeg 的 -file：段与 WIC 参照在找适配器之前已取好，这里提交这一帧并按 PSNR 判。不给 -file 时是
       内置图的 -jpeg 组（-file 只许带一个格式组，因此两者不会同时要跑）。 */
    if (DoJpeg != 0) {
      if (JpegSegOk != 0) {
        RunJpegFile(&A, &JpegSeg, &JpegParse, &JpegRef);
      } else {
        RunJpegGroup(&A);
      }
    }
    VpPlansFree();
  } else {
    Info("the precondition tests above did not all pass: the requested groups were not run");
    if (DoH264Conf != 0) {
      VpH264ConfSkipLines();
    }
    /* -file 的一段在前提失败时没有解码可报，但结论仍要写一行 CONF：结果是 fail，原因是第一条
       失败的前提（电脑上没有本驱动的适配器时就是适配器那条）。 */
    if ((DoH264 != 0) && (A.Av1File[0] != '\0')) {
      VpFileConfLine(&A, VCF_CODEC_H264, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if ((DoVp9 != 0) && (A.Av1File[0] != '\0')) {
      VpFileConfLine(&A, VCF_CODEC_VP9, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if ((DoHevc != 0) && (A.Av1File[0] != '\0')) {
      VpFileConfLine(&A, VCF_CODEC_HEVC, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if ((DoAv1 != 0) && (A.Av1File[0] != '\0')) {
      VpFileConfLine(&A, VCF_CODEC_AV1, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if (MpegSegOk != 0) {
      VpFileConfLine(&A, MpegSeg.Mpeg.C.Codec, VCF_FAIL,
                     (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if ((DoVp8 != 0) && (A.Av1File[0] != '\0')) {
      VpFileConfLine(&A, VCF_CODEC_VP8, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
    if (JpegSegOk != 0) {
      VpFileConfLine(&A, VCF_CODEC_JPEG, VCF_FAIL, (PreWhy != NULL) ? PreWhy : "a precondition test did not pass");
    }
  }

  VpConfExpectFree(&FileExpect);
  if (MpegSegOk != 0) {
    VclRefClose (&MpegRef);
    VcfSegFree (&MpegSeg);
    MpegSegOk = 0;
  }
  if (JpegSegOk != 0) {
    VpjRefFree (&JpegRef);
    VcfSegFree (&JpegSeg);
    JpegSegOk = 0;
  }

  CmdTeardown(&A);
  memset(&Dc, 0, sizeof(Dc));
  if (A.hDevice != 0 && A.hContext != 0) {
    Dc.hContext = A.hContext;
    (void)D3DKMTDestroyContext(&Dc);
  }
  memset(&Dd, 0, sizeof(Dd));
  if (A.hDevice != 0) {
    Dd.hDevice = A.hDevice;
    (void)D3DKMTDestroyDevice(&Dd);
  }
  memset(&Ca, 0, sizeof(Ca));
  if (A.hAdapter != 0) {
    Ca.hAdapter = A.hAdapter;
    (void)D3DKMTCloseAdapter(&Ca);
  }

  printf("RESULT pass=%d fail=%d exit=%d\n", g_pass, g_fail, (g_fail == 0) ? 0 : 1);
  return (g_fail == 0) ? 0 : 1;
}
