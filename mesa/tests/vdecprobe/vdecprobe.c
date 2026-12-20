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
 * -pcm 与 -h264 的一帧由 vdecprobe_dec.h 接手：分配、映射、提交、等栅栏、读回与护栏页。它接在本文件
 * 的公用函数之后包含，自身不含参数解析与测试组的分派。码流的生成与解析在 vdecprobe_gen.h 与
 * vdecprobe_h264.h；MF 向量在 vdecprobe_vectors.h。-vp9 的提交路径在 vdecprobe_vp9dec.h（复用
 * vdecprobe_dec.h 的建块、栅栏、完成行与状态判定），纯逻辑在 vdecprobe_vp9.h；VP9 向量在
 * vdecprobe_vp9_vectors.h。-hevc 的提交路径与 -hevc 组在 vdecprobe_hevcdec.h，纯逻辑与向量在
 * vdecprobe_hevc.h 与 vdecprobe_hevc_vectors.h。-av1 的提交路径与两个组在 vdecprobe_av1dec.h（节点 2
 * 的视频上下文在这里另建一份），纯逻辑与向量在 vdecprobe_av1.h 与 vdecprobe_av1_vectors.h。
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

/* 累计计数恰好多 1 才能归属于本次提交：跳变可能包含其他进程，回绕之后的差值也不能证明这一次加一。 */
static int
VpRejectAdvanced (uint32_t Before, uint32_t After)
{
  return ((Before < After) && ((After - Before) == 1u)) ? 1 : 0;
}

/* 一次坏地址提交被安全拒掉的形态（VpBadAddrFrame 的判定，纯函数，单测在 vdecprobe_test.c）：
     VP_BAD_KIND_PAGE_FAULT   = 驱动写下了本步的页错误中断行，单元读到了没有映射的页；
     VP_BAD_KIND_LOG_REFUSED  = 本步日志有 refused: ... has no mapping ... 行（地址已由调用方核对）；
     VP_BAD_KIND_E08_REFUSED  = 日志检索不到 refused: 行（同进程同原因只写第一次，第 2 次被去重），但 0xE08 读成功、
                                Reject 恰好加 1、Fail 与 Timeout 都没动：这一笔同样在提交入口被拒收，单元没有执行；
     VP_BAD_KIND_MISSING      = 两样都没有：提交既没有页错误也没有入口拒收的证据。 */
enum {
  VP_BAD_KIND_PAGE_FAULT = 0,
  VP_BAD_KIND_LOG_REFUSED = 1,
  VP_BAD_KIND_E08_REFUSED = 2,
  VP_BAD_KIND_MISSING = 3
};

static int
VpBadAddrKind (int PageFault, int LogRefused, int E08Ok, uint32_t RejectBefore, uint32_t RejectAfter,
               uint32_t FailBefore, uint32_t FailAfter, uint32_t TimeoutBefore, uint32_t TimeoutAfter)
{
  if (PageFault != 0) {
    return VP_BAD_KIND_PAGE_FAULT;
  }
  if (LogRefused != 0) {
    return VP_BAD_KIND_LOG_REFUSED;
  }
  if ((E08Ok != 0) && (VpRejectAdvanced (RejectBefore, RejectAfter) != 0) &&
      (FailBefore == FailAfter) && (TimeoutBefore == TimeoutAfter)) {
    return VP_BAD_KIND_E08_REFUSED;
  }
  return VP_BAD_KIND_MISSING;
}

/* D3D11_FORMAT_SUPPORT_DECODER_OUTPUT [SDK: um/d3d11.h]。纯函数段不含 d3d11.h，按原值写出。 */
#define VP_FORMAT_SUPPORT_DECODER_OUTPUT 0x08000000u

/* -d3d11caps 的 caps_formats 对一种视频格式的 DECODER_OUTPUT 位的期望。Index：0 NV12、1 P010、2 YUY2、
   3 AYUV。回 1 = 应有，0 = 应无，-1 = 不判。
   视频打开时只 NV12 与 P010 有。-expect-video off 时 P010、YUY2、AYUV 都应无；NV12 不判：D3D11 运行时的格式
   要求表把 NV12 在功能等级 10_0～11_1 上的 DECODER_OUTPUT 定为必需位，硬件适配器上直接置位、不看驱动的回答，
   应用读到的恒为 1，这个读数反映不了驱动（驱动的回答写在用户态驱动日志的 CheckFormatSupport 行）。 */
static int
VpCapsFormatsWant (unsigned Index, int ExpectNoVideo)
{
  static const int On[4] = { 1, 1, 0, 0 };

  if (Index >= 4u) {
    return 0;
  }
  if (ExpectNoVideo != 0) {
    return (Index == 0u) ? -1 : 0;
  }
  return On[Index];
}

/* caps_formats 对一种格式的判定：CheckFormatSupport 回成功，且这一格不判或 DECODER_OUTPUT 位与期望相同。
   Hr 是返回值，Support 是输出的位。 */
static int
VpCapsFormatsOk (unsigned Index, long Hr, uint32_t Support, int ExpectNoVideo)
{
  const int Want = VpCapsFormatsWant (Index, ExpectNoVideo);
  const int Got = ((Support & VP_FORMAT_SUPPORT_DECODER_OUTPUT) != 0u) ? 1 : 0;

  if (Hr != 0) {
    return 0;
  }
  return ((Want < 0) || (Got == Want)) ? 1 : 0;
}

/* caps_format_vp9p2 对 NV12、P010、YUY2 三次 CheckVideoDecoderFormat 的判定。Hr 是三次的返回值，Got 是
   supported 的读数（1 真、0 假）。视频打开时三次都回成功，且只 P010 为真。-expect-video off 时一个解码
   profile 都不报，运行时对没报的 profile 不调驱动、直接回失败的 hr，三次都应失败（与 HEVC 关掉时同一判法）。 */
static int
VpCapsVp9p2Ok (const long Hr[3], const int Got[3], int ExpectNoVideo)
{
  static const int Want[3] = { 0, 1, 0 };
  int I;

  for (I = 0; I < 3; ++I) {
    if (ExpectNoVideo != 0) {
      if (Hr[I] == 0) {
        return 0;
      }
    } else if ((Hr[I] != 0) || (Got[I] != Want[I])) {
      return 0;
    }
  }
  return 1;
}

/* -expect-video 的取值：off（视频单元不上电，一个解码 profile 都不报）或 jpeg-only（vdec0 不上电而 rkjpegd 在：
   只报六个 MJPEG/JPEG profile，其余各组照 off 判）。回 1 = 认得，*Off、*JpegOnly 写结果；0 = 不认得。 */
static int
VpParseExpectVideo (const char *Text, int *Off, int *JpegOnly)
{
  *Off = 0;
  *JpegOnly = 0;
  if (Text == NULL) {
    return 0;
  }
  if (strcmp (Text, "off") == 0) {
    *Off = 1;
    return 1;
  }
  if (strcmp (Text, "jpeg-only") == 0) {
    *Off = 1;
    *JpegOnly = 1;
    return 1;
  }
  return 0;
}

/* -load 的秒数只接受十进制整数 1～600；空串、符号、空白与其他字符都不是有效输入。 */
static int
VpParseLoadSeconds (const char *Text, uint32_t *Seconds)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((Text == NULL) || (Seconds == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    if ((Text[I] < '0') || (Text[I] > '9')) {
      return 0;
    }
    Value = Value * 10u + (uint32_t)(Text[I] - '0');
    if (Value > 600u) {
      return 0;
    }
  }
  if (Value == 0u) {
    return 0;
  }
  *Seconds = Value;
  return 1;
}

/* -frame-gap：-pcm 与 -h264 在每两帧之间等待的毫秒数。不给时为 VP_FRAME_GAP_DEFAULT_MS（0，两帧之间不等，
   与不带这个参数时逐字节相同）。上界 VP_FRAME_GAP_MAX_MS：取上界时 -h264 的 13 帧约 2 分钟运行完。 */
#define VP_FRAME_GAP_DEFAULT_MS  0u
#define VP_FRAME_GAP_MAX_MS      10000u

/* -frame-gap 的毫秒数只接受十进制整数 0～VP_FRAME_GAP_MAX_MS；空串、符号、空白与其他字符都不是有效输入。
   回 1 = 有效，*Ms 写结果；0 = 无效，*Ms 不动。 */
static int
VpParseFrameGapMs (const char *Text, uint32_t *Ms)
{
  uint32_t Value = 0u;
  unsigned I;

  if ((Text == NULL) || (Ms == NULL) || (Text[0] == '\0')) {
    return 0;
  }
  for (I = 0u; Text[I] != '\0'; I++) {
    if ((Text[I] < '0') || (Text[I] > '9')) {
      return 0;
    }
    Value = Value * 10u + (uint32_t)(Text[I] - '0');
    if (Value > VP_FRAME_GAP_MAX_MS) {
      return 0;
    }
  }
  *Ms = Value;
  return 1;
}

/* ---- -enginetdr：系统复位视频节点之后的日志 ----------------------------------------------------------------------
   系统对节点的单引擎复位经 DxgkDdiResetEngine 进驱动，驱动在复位体之后写一行
   `W tdr: ResetEngine node <节点> (video <单元型号>, <单元名>): last aborted fence <栅栏号>, ...`；复位体自己的行带
   "(system request)"，两引擎节点另有一行 `vdec: ResetEngine node <节点>: engine <a> and engine <b> ...`。
   作业完成行是 `vdec: job <栅栏号> done (<判定名>): pid <进程>, ...`。系统要求回给它的中止栅栏号不小于该节点
   最后上报完成的栅栏号（[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/tdr-changes-in-windows-8.md] 的 "Calling sequence to reset an engine"：小于时系统判 0x119）。 */

typedef struct {
  const char *ResetLine;    /* 驱动的 ResetEngine 结论行（指向输入文本，不含换行）；没有时为 NULL */
  int         HaveAborted;  /* 结论行里读到了中止栅栏号 */
  uint32_t    Aborted;      /* 结论行的中止栅栏号 */
  uint32_t    DoneCount;    /* 复位的第一行之前、带本进程 pid 的作业完成行数 */
  uint32_t    LastDone;     /* 这些完成行里按回绕比较最大的栅栏号；DoneCount 为 0 时为 0 */
} VP_ETDR_SCAN;

/* 一行（Line 起、到 '\n' 或 '\0' 止）是否含 Part。 */
static int
VpLineHas (const char *Line, const char *Part)
{
  const char *Hit = strstr (Line, Part);
  const char *End = strchr (Line, '\n');

  return ((Hit != NULL) && ((End == NULL) || (Hit < End))) ? 1 : 0;
}

/* 从 P 起读一个十进制无符号数（至多 10 位）。回读掉的位数；没有数字或超出 32 位时回 0，*Out 不动。 */
static unsigned
VpReadU32 (const char *P, uint32_t *Out)
{
  uint64_t Value = 0u;
  unsigned N = 0u;

  while ((P[N] >= '0') && (P[N] <= '9') && (N < 10u)) {
    Value = Value * 10u + (uint64_t)(P[N] - '0');
    N++;
  }
  if ((N == 0u) || (Value > 0xFFFFFFFFull)) {
    return 0u;
  }
  *Out = (uint32_t)Value;
  return N;
}

/* 一行是否是节点 Node 的 ResetEngine 结论行：含 "tdr: ResetEngine node <Node> (video "。 */
static int
VpEtdrIsResetLine (const char *Line, uint32_t Node)
{
  static const char k_head[] = "tdr: ResetEngine node ";
  const char *Hit = strstr (Line, k_head);
  const char *End = strchr (Line, '\n');
  uint32_t    Got = 0u;
  unsigned    N;

  if ((Hit == NULL) || ((End != NULL) && (Hit > End))) {
    return 0;
  }
  Hit += sizeof (k_head) - 1u;
  N = VpReadU32 (Hit, &Got);
  if ((N == 0u) || (Got != Node)) {
    return 0;
  }
  return (strncmp (Hit + N, " (video ", 8) == 0) ? 1 : 0;
}

/* 中止栅栏号是否满足系统的要求：按 32 位回绕比较不小于最后上报完成值（与驱动取最大时的比较相同）。 */
static int
VpEtdrFenceOk (uint32_t Aborted, uint32_t LastDone)
{
  return ((int32_t)(Aborted - LastDone) >= 0) ? 1 : 0;
}

/* 在 Text（转义之前起读到的日志）里找节点 Node 的 ResetEngine 结论行，读出中止栅栏号；再取复位的第一行
   （含 "(system request)" 或 "ResetEngine node "）之前、带 PidTag 的作业完成行的最大栅栏号。 */
static void
VpEtdrScan (const char *Text, const char *PidTag, uint32_t Node, VP_ETDR_SCAN *Out)
{
  const char *P = Text;
  int         Before = 1;

  memset (Out, 0, sizeof (*Out));
  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr (P, '\n');

    if ((Out->ResetLine == NULL) && (VpEtdrIsResetLine (P, Node) != 0)) {
      const char *Num = strstr (P, "last aborted fence ");

      Out->ResetLine = P;
      if ((Num != NULL) && ((End == NULL) || (Num < End))) {
        Out->HaveAborted = (VpReadU32 (Num + 19, &Out->Aborted) != 0u) ? 1 : 0;
      }
    }
    if ((VpLineHas (P, "(system request)") != 0) || (VpLineHas (P, "ResetEngine node ") != 0)) {
      Before = 0;
    }
    if ((Before != 0) && (VpLineHas (P, "vdec: job ") != 0) && (VpLineHas (P, " done (") != 0) &&
        ((PidTag == NULL) || (VpLineHas (P, PidTag) != 0))) {
      uint32_t Fence;

      if (VpReadU32 (strstr (P, "vdec: job ") + 10, &Fence) != 0u) {
        if ((Out->DoneCount == 0u) || (VpEtdrFenceOk (Fence, Out->LastDone) != 0)) {
          Out->LastDone = Fence;
        }
        Out->DoneCount++;
      }
    }
    P = (End != NULL) ? (End + 1) : NULL;
  }
}

/* ---- "第一次"页错误中断行：往前查---------------------------------------------------------------
   驱动对"同一组、同一原因"的页错误中断只写一行 `E video: group <组号> page fault <读|写> at iova …`，
   去重记录（`IrqMmuShown`）在设备（适配器）级、设备重建不清它。因此同一次 GPU 设备启动之内，
   第二个进程或第二次运行读到的新增日志里没有这一行。这一行是否写过，要在本次运行开始之前的日志里查：
   从日志里最后一个 `I start device: rk3588gpu` 行之后找到本次运行开始。 */

#define VPG_FAULT_FOUND     1     /* 找到：最后一次设备启动之后有这一行 */
#define VPG_FAULT_NONE      0     /* 有设备启动行，其后的日志里没有这一行 */
#define VPG_FAULT_NO_START  (-1)  /* 日志里没有设备启动行：不够早，或读不到 */

typedef struct {
  int         Verdict;   /* VPG_FAULT_* 之一 */
  uint32_t    Line;      /* 找到那行的行号（0 起）；不是 VPG_FAULT_FOUND 时为 0 */
  const char *Hit;       /* 找到那行的原文（指向输入的文本，不含换行）；不是 FOUND 时为 NULL */
  const char *Start;     /* 最后一个设备启动行的原文；Verdict 为 NO_START 时为 NULL */
} VPG_FAULT_BEFORE;

/* 在 [P, End) 里找一段文本；找不到时回 NULL */
static const char *
VpMemFind (const char *P, const char *End, const char *Needle)
{
  size_t      Len = strlen (Needle);
  const char *Q;

  if ((P == NULL) || (End == NULL) || (Len == 0u) || ((size_t)(End - P) < Len)) {
    return NULL;
  }
  for (Q = P; (size_t)(End - Q) >= Len; Q++) {
    if (memcmp (Q, Needle, Len) == 0) {
      return Q;
    }
  }
  return NULL;
}

/* 一行里是不是"这一组的这一种页错误的第一次中断行"：行内含 `video: group <组号> page fault
   <读|写> at iova` 与 `first time`。匹配串只认 vdec0 的行——驱动给 vdec0 写 `E video: group …`、
   给 vdec1 写 `E video: vdec1 group …`（见 vdec.c 的两个 MMU 故障行），`video: vdec1 group` 的行
   里没有 `video: group ` 这一段，不会命中，因此 vdec1 的第一次行不会被当成 vdec0 的第一次行。
   Access 是 "read at iova" 或 "write at iova"。 */
static int
VpFaultFirstMatch (const char *P, const char *End, uint32_t Group, const char *Access)
{
  const char *Q = P;
  size_t      AccessLen = strlen (Access);
  uint32_t    G;

  if (VpMemFind (P, End, "first time") == NULL) {
    return 0;
  }
  for (;;) {
    Q = VpMemFind (Q, End, "video: group ");
    if (Q == NULL) {
      return 0;
    }
    Q += strlen ("video: group ");
    if (Q >= End) {
      return 0;
    }
    if ((*Q < '0') || (*Q > '9')) {
      continue;
    }
    G = 0u;
    while ((Q < End) && (*Q >= '0') && (*Q <= '9')) {
      if (G > 100000u) {
        return 0;
      }
      G = G * 10u + (uint32_t)(*Q - '0');
      Q++;
    }
    if ((G != Group) || ((size_t)(End - Q) < strlen (" page fault ")) ||
        (memcmp (Q, " page fault ", strlen (" page fault ")) != 0)) {
      continue;
    }
    Q += strlen (" page fault ");
    if (((size_t)(End - Q) >= AccessLen) && (memcmp (Q, Access, AccessLen) == 0)) {
      return 1;
    }
  }
}

/* 在本次运行开始之前的日志里往前查"第一次"行。Text 是按次序排好的日志行（以换行分隔，与读日志
   得到的文本相同）。组号与读写取自本次运行里驱动写的那一行故障行。 */
static void
VpFaultFirstBefore (const char *Text, uint32_t Group, int Write, VPG_FAULT_BEFORE *Out)
{
  const char *Access = (Write != 0) ? "write at iova" : "read at iova";
  const char *P;
  uint32_t    Line = 0u;
  uint32_t    HitLine = 0u;
  const char *Start = NULL;
  const char *Hit = NULL;

  Out->Verdict = VPG_FAULT_NO_START;
  Out->Line = 0u;
  Out->Hit = NULL;
  Out->Start = NULL;
  if (Text == NULL) {
    return;
  }
  for (P = Text; *P != '\0'; Line++) {
    const char *End = strchr (P, '\n');
    const char *Stop = ((End != NULL) ? End : (P + strlen (P)));

    if (VpMemFind (P, Stop, "I start device: rk3588gpu") != NULL) {
      /* 这一次设备启动之后的日志重新算：更早的那一行属于上一次启动 */
      Start = P;
      Hit = NULL;
    } else if ((Hit == NULL) && (VpFaultFirstMatch (P, Stop, Group, Access) != 0)) {
      Hit = P;
      HitLine = Line;
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  if (Start == NULL) {
    Out->Verdict = VPG_FAULT_NO_START;
    return;
  }
  Out->Start = Start;
  if (Hit == NULL) {
    Out->Verdict = VPG_FAULT_NONE;
    return;
  }
  Out->Verdict = VPG_FAULT_FOUND;
  Out->Line = HitLine;
  Out->Hit = Hit;
}

/* 从驱动写的每处页错误行里取组号与读写：`E vdec: page fault group <组号> addr 0x<地址> <read|write> …`。
   Write 回 1 = 写、0 = 读。回 1 = 取到。 */
static int
VpFaultLineAccess (const char *Line, uint32_t *Group, int *Write)
{
  const char *End;
  const char *P;
  uint32_t    G = 0u;

  if ((Line == NULL) || (Group == NULL) || (Write == NULL)) {
    return 0;
  }
  End = Line + strlen (Line);
  P = VpMemFind (Line, End, "page fault group ");
  if (P == NULL) {
    return 0;
  }
  P += strlen ("page fault group ");
  if ((P >= End) || (*P < '0') || (*P > '9')) {
    return 0;
  }
  while ((P < End) && (*P >= '0') && (*P <= '9')) {
    if (G > 100000u) {
      return 0;
    }
    G = G * 10u + (uint32_t)(*P - '0');
    P++;
  }
  P = VpMemFind (P, End, " addr ");
  if (P == NULL) {
    return 0;
  }
  P += strlen (" addr ");
  if (((size_t)(End - P) >= 2u) && (P[0] == '0') && ((P[1] == 'x') || (P[1] == 'X'))) {
    P += 2;
    while ((P < End) && (((*P >= '0') && (*P <= '9')) || ((*P >= 'a') && (*P <= 'f')) ||
                         ((*P >= 'A') && (*P <= 'F')))) {
      P++;
    }
  }
  while ((P < End) && (*P == ' ')) {
    P++;
  }
  if (((size_t)(End - P) >= 5u) && (memcmp (P, "write", 5u) == 0)) {
    *Write = 1;
  } else if (((size_t)(End - P) >= 4u) && (memcmp (P, "read", 4u) == 0)) {
    *Write = 0;
  } else {
    return 0;
  }
  *Group = G;
  return 1;
}

/* 一次读出之后要留下的字节数。读到的这一块是 [Next - Got, Next)；本次运行的第一条在 LogStart，
   这一块越过它时截掉超出的部分。日志环把本次运行之前的日志整段覆盖时（读的起点被夹到环里最老的
   偏移，它已在本运行的第一条之后），这一块整个落在 LogStart 之后，一个字节都不留。 */
static size_t
VpLogKeep (size_t Got, uint64_t Next, uint64_t LogStart)
{
  if (Next <= LogStart) {
    return Got;
  }
  if ((Next - LogStart) >= (uint64_t)Got) {
    return 0u;
  }
  return Got - (size_t)(Next - LogStart);
}

/* 逐帧读数行里“没有作业完成行”这一句的取舍。驱动只为设备启动之后的前 64 个作业写完成行，完成行也不参与判据，
   因此这一句只是判读用的说明；本帧没有读过内核日志时不能写它——那时不知道驱动有没有写完成行。单测直接调这一份。
   JobFound 非 0 时完成行在手上，按有完成行记；JobSearched 为 0 时本帧没有读日志，不写这一句。 */
static const char *
VpJobNote (int JobFound, int JobSearched)
{
  if (JobFound != 0) {
    return "";
  }
  return (JobSearched != 0) ? " (no job done line)" : "";
}

/* ---- 找一段没有映射的 GPU 虚拟地址（各故障组共用一份） ---------------------------------------------------- */

#include "../../../driver/rk3588gpu_wddm.h"   /* 0xE02 PT_WALK 的出参 rkgpu_pt_walk_out 与 RKGPU_PT_WALK_F_* */

/* 从上限下方第一个 2 MiB 起向下逐个试，最多试这么多个。 */
#define VP_UNMAPPED_STEP   0x200000ull
#define VP_UNMAPPED_TRIES  64u

/* 0xE02 一次出参的判读。 */
#define VP_PT_MAPPED    1
#define VP_PT_UNMAPPED  0
#define VP_PT_UNKNOWN   (-1)

/* LPAE 描述符的低 2 位：bit0 为 0 是无效项；1 是上级的块描述符（整段已映射）；3 是表或叶级页描述符。 */
#define VP_PT_DESC_VALID   0x1ull

/* 判读一次 0xE02 的出参：这一页是否有映射。
   - 不知道根表（flags 没有 F_ROOT 或 levels 为 0）：驱动没有走表，出参只说明"根未知"，不说明没有映射。进程
     第一次有映射执行之前就是这样，因此判"不能判定"。
   - 某一级表读失败（F_READ_FAIL）、地址在本进程预留区（F_IN_RESV，那段由内核自己映射）：不能判定。
   - 叶描述符有效（F_MAPPED）：有映射。
   - 走表停在上级（levels 1～3）而最后读到的描述符 bit0 为 1：那是块描述符，整段已映射。
   - 其余（最后读到的描述符无效，或叶级页描述符无效）：没有映射，作业访问它会出页错误。 */
static int
VpPtJudge (const rkgpu_pt_walk_out *Out)
{
  uint32_t Lv = Out->levels;

  if (((Out->flags & RKGPU_PT_WALK_F_ROOT) == 0u) || (Lv == 0u) || (Lv > RKGPU_PT_WALK_LEVELS)) {
    return VP_PT_UNKNOWN;
  }
  if ((Out->flags & (RKGPU_PT_WALK_F_READ_FAIL | RKGPU_PT_WALK_F_IN_RESV)) != 0u) {
    return VP_PT_UNKNOWN;
  }
  if ((Out->flags & RKGPU_PT_WALK_F_MAPPED) != 0u) {
    return VP_PT_MAPPED;
  }
  if ((Lv < RKGPU_PT_WALK_LEVELS) && ((Out->desc[Lv - 1u] & VP_PT_DESC_VALID) != 0u)) {
    return VP_PT_MAPPED;
  }
  return VP_PT_UNMAPPED;
}

/* 走一个地址：返回 1 = 读到（Out 已填）；0 = 0xE02 发不出去或出参太短。设备段传 Escape，单测传一张模拟表。 */
typedef int (*VP_PT_WALK_FN) (void *Ctx, uint64_t Va, rkgpu_pt_walk_out *Out);

/* VpUnmappedScan 的结论。 */
#define VP_UNMAPPED_FOUND      1   /* 找到，Bad 是这个地址 */
#define VP_UNMAPPED_NO_ROOM    2   /* MinAddress 不低于上限，映射范围是空的 */
#define VP_UNMAPPED_NO_WALK    3   /* 0xE02 发不出去（管理级码，没有提升权限时如此），停在 LastVa */
#define VP_UNMAPPED_EXHAUSTED  4   /* 试完了，没有一个能判"没有映射" */

typedef struct {
  int               Result;     /* VP_UNMAPPED_* */
  uint64_t          Bad;        /* 找到的地址；没找到为 0 */
  uint64_t          LastVa;     /* 最后一次试的地址 */
  rkgpu_pt_walk_out Last;       /* 最后一次读到的出参（找到时就是那个地址的出参） */
  uint32_t          Tried;      /* 读到出参的地址数 */
  uint32_t          Mapped;     /* 其中判"有映射"的个数 */
  uint32_t          Unknown;    /* 其中判"不能判定"的个数 */
} VP_UNMAPPED_SCAN;

/* 在 [MinAddress, Top) 里从 Top 下方第一个 2 MiB 起向下按 2 MiB 找一个 VpPtJudge 判"没有映射"的地址。
   "不能判定"的地址不选，接着试下一个；0xE02 发不出去时停（后面的地址同样发不出去）。各组要在本进程的
   全部块映射、驻留并核对过页表之后再调它：根表在本进程第一次有映射执行之后才知道，之前每个地址都是
   "不能判定"。返回 1 = 找到。 */
static int
VpUnmappedScan (VP_PT_WALK_FN Walk, void *Ctx, uint64_t MinAddress, uint64_t Top, VP_UNMAPPED_SCAN *S)
{
  uint64_t Cand;
  uint32_t Try;

  memset(S, 0, sizeof(*S));
  if ((Top < VP_UNMAPPED_STEP) || (MinAddress > Top - VP_UNMAPPED_STEP)) {
    S->Result = VP_UNMAPPED_NO_ROOM;
    return 0;
  }
  Cand = (Top - VP_UNMAPPED_STEP) & ~(VP_UNMAPPED_STEP - 1u);
  for (Try = 0u; (Try < VP_UNMAPPED_TRIES) && (Cand >= MinAddress); Try++) {
    int J;

    S->LastVa = Cand;
    if (Walk(Ctx, Cand, &S->Last) == 0) {
      S->Result = VP_UNMAPPED_NO_WALK;
      return 0;
    }
    S->Tried++;
    J = VpPtJudge(&S->Last);
    if (J == VP_PT_UNMAPPED) {
      S->Bad = Cand;
      S->Result = VP_UNMAPPED_FOUND;
      return 1;
    }
    if (J == VP_PT_MAPPED) {
      S->Mapped++;
    } else {
      S->Unknown++;
    }
    if (Cand < VP_UNMAPPED_STEP) {
      break;
    }
    Cand -= VP_UNMAPPED_STEP;
  }
  S->Result = VP_UNMAPPED_EXHAUSTED;
  return 0;
}

/* ---- -etwfault 的纯逻辑（参数裁决、越页短输出的地址规划、坏 slice_type 的单字节构造） ---------------------- */

/* 用例 A 的一页与地址上限：亮度首地址必须按 256 字节对齐（4 KiB 页对齐满足它）；紧邻的下一页没有映射。 */
#define VP_ETWF_PAGE   0x1000ull
#define VP_ETWF_TOP    0xFFE00000ull
#define VP_ETWF_ALIGN  256u

/* -etwfault 的开关裁决：与 -fault 互斥（两者验的受理方式相反：一个要靠提交入口拒收原因码 12 与 reg32 下限，
   一个要真实中断），也不与任何别的组或只对别的组有效的选项同给（两处真实故障各要一次单元复位与一次设备重建）。
   Fault、EtwFault 是 -fault、-etwfault 是否给出，Other 是别的组、开关或只对别的组有效的选项是否给出。
   返回 1 = 可以运行；0 = 拒绝，*Why 写原因（静态文本，调用方打印）。纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultGate (int Fault, int EtwFault, int Other, const char **Why)
{
  if (EtwFault == 0) {
    return 1;
  }
  if (Fault != 0) {
    *Why = "-etwfault and -fault are mutually exclusive: -fault verifies the submit check (reason 12) and the reg32 "
           "floor, -etwfault injects a real IOMMU write page fault and a hardware watchdog timeout; give one";
    return 0;
  }
  if (Other != 0) {
    *Why = "-etwfault runs alone: it produces one real IOMMU write page fault and one hardware watchdog timeout, "
           "each followed by the driver's own engine reset (node 1 only) and a device rebuild; give no other test "
           "group or switch";
    return 0;
  }
  return 1;
}

/* 越页短输出的地址规划（用例 A）：Short 是一页驻留块的 GPU 地址，First 是它的 0xE02 走表出参，Next 是
   Short + 4 KiB 的出参。要求三件：地址按 4 KiB 对齐（同时满足单元对亮度地址的 256 字节对齐）；首地址所在页
   判"有映射"（驱动的提交核对只看写表里地址的首地址那一页，因此这一笔能过全部入口检查）；紧邻的下一页判
   "没有映射"（单元写到这一页之外时才会出真实的 IOMMU 写页错）。两个判定都取 VpPtJudge 的结论，不按 flags
   的位自己猜。返回 1 = 可用；0 = 不可用，Why 写原因。纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultShortPlan (uint64_t Short, const rkgpu_pt_walk_out *First, const rkgpu_pt_walk_out *Next,
                     char *Why, size_t WhyCap)
{
  int F;
  int N;

  if ((Short % VP_ETWF_PAGE) != 0u) {
    snprintf(Why, WhyCap, "the short output page 0x%llX is not 4 KiB aligned (the unit wants 256 bytes, a page is "
             "stronger)", (unsigned long long)Short);
    return 0;
  }
  if ((Short + VP_ETWF_PAGE) >= VP_ETWF_TOP) {
    snprintf(Why, WhyCap, "the page above the short output 0x%llX does not fit below 0x%llX",
             (unsigned long long)Short, (unsigned long long)VP_ETWF_TOP);
    return 0;
  }
  F = VpPtJudge(First);
  if (F != VP_PT_MAPPED) {
    snprintf(Why, WhyCap, "the short output page 0x%llX is not judged mapped by the 0xE02 walk (judged %d: 1 = mapped, "
             "0 = unmapped, -1 = cannot be judged)", (unsigned long long)Short, F);
    return 0;
  }
  N = VpPtJudge(Next);
  if (N != VP_PT_UNMAPPED) {
    snprintf(Why, WhyCap, "the page after the short output, 0x%llX, is not judged unmapped by the 0xE02 walk "
             "(judged %d: 1 = mapped, 0 = unmapped, -1 = cannot be judged)", (unsigned long long)(Short + VP_ETWF_PAGE),
             N);
    return 0;
  }
  return 1;
}

/* 坏 slice_type 的单字节构造（用例 B）：码流按 Annex B 找 IDR 片的起始码与 NAL 头 00 00 01 65，把它后面
   那一个字节（slice header 的首字节）从 0x88（first_mb_in_slice 0 加 slice_type 7）改成 0x8B（slice_type 10，
   没有定义）。Dst 由调用方给、长度与 Src 相同：成功时先整份拷过去再改这一个字节，其余字节不变。
   返回 1 = 找到并改好（*Offset、*Old、*New 已填）；0 = 没有找到 IDR 片、或那个字节不是 0x88，Why 写原因。
   纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultBadSlice (const uint8_t *Src, uint32_t Bytes, uint8_t *Dst, uint32_t *Offset, uint8_t *Old, uint8_t *New,
                    char *Why, size_t WhyCap)
{
  uint32_t I;
  uint32_t At;

  *Offset = 0u;
  *Old = 0u;
  *New = 0u;
  if (Bytes < 5u) {
    snprintf(Why, WhyCap, "the frame has %u byte(s): too short for 00 00 01 65 followed by a slice header",
             (unsigned)Bytes);
    return 0;
  }
  for (I = 0u; (I + 5u) <= Bytes; I++) {
    if ((Src[I] == 0x00u) && (Src[I + 1u] == 0x00u) && (Src[I + 2u] == 0x01u) && (Src[I + 3u] == 0x65u)) {
      break;
    }
  }
  if ((I + 5u) > Bytes) {
    snprintf(Why, WhyCap, "no 00 00 01 65 (an IDR slice NAL) in the %u byte(s) of the frame", (unsigned)Bytes);
    return 0;
  }
  At = I + 4u;
  *Offset = At;
  *Old = Src[At];
  if (Src[At] != 0x88u) {
    snprintf(Why, WhyCap, "the slice header byte at offset %u is 0x%02X, want 0x88 (first_mb_in_slice 0 plus "
             "slice_type 7)", (unsigned)At, (unsigned)Src[At]);
    return 0;
  }
  memcpy(Dst, Src, Bytes);
  Dst[At] = 0x8Bu;
  *New = 0x8Bu;
  return 1;
}

/* 从 "0x" 之后读最多 8 位十六进制：日志行里的故障地址与 0x380 读数都是 8 位。返回 1 = 读到至少一位。 */
static int
VpEtwFaultHex8 (const char *P, uint32_t *Value)
{
  uint32_t V = 0u;
  uint32_t N = 0u;
  uint32_t D;

  while (N < 8u) {
    if ((*P >= '0') && (*P <= '9')) {
      D = (uint32_t)(*P - '0');
    } else if ((*P >= 'a') && (*P <= 'f')) {
      D = (uint32_t)(*P - 'a') + 10u;
    } else if ((*P >= 'A') && (*P <= 'F')) {
      D = (uint32_t)(*P - 'A') + 10u;
    } else {
      break;
    }
    V = (V << 4) | D;
    P++;
    N++;
  }
  if (N == 0u) {
    return 0;
  }
  *Value = V;
  return 1;
}

/* 页错误行里的故障地址与读写方向："vdec: page fault group N addr 0x%08x write|read (STATUS ...): pid ..."。
   返回 1 = 地址读到；*Write 为 1 表示写访问。纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultFaultLine (const char *Line, uint32_t *Iova, int *Write)
{
  const char *P = strstr(Line, " addr 0x");

  if (P == NULL) {
    return 0;
  }
  if (VpEtwFaultHex8(P + 8, Iova) == 0) {
    return 0;
  }
  *Write = (strstr(Line, " write (STATUS") != NULL) ? 1 : 0;
  return 1;
}

/* 作业失败行的判定名与 0x380 读数："vdec: job N failed (fail|timeout): pid ..., 0x380 = 0x%08x, ..."。
   返回 1 = 判定名与读数都读到；Verdict 是括号里的名字。纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultFailLine (const char *Line, char *Verdict, size_t VerdictCap, uint32_t *Status)
{
  const char *L = strstr(Line, " failed (");
  const char *R = (L != NULL) ? strchr(L + 9, ')') : NULL;
  const char *S = strstr(Line, "0x380 = 0x");
  size_t      Len;

  Verdict[0] = '\0';
  if ((L == NULL) || (R == NULL) || (S == NULL)) {
    return 0;
  }
  Len = (size_t)(R - (L + 9));
  if (Len >= VerdictCap) {
    Len = VerdictCap - 1u;
  }
  memcpy(Verdict, L + 9, Len);
  Verdict[Len] = '\0';
  return VpEtwFaultHex8(S + 11, Status);
}

/* 行里 "job N" 的作业号："vdec: job N failed (…)" 与 "… job N hardware timeout ownership: …" 同一写法。返回 1 =
   读到十进制作业号。纯函数，单测在 vdecprobe_test.c。 */
static int
VpEtwFaultJobNo (const char *Line, uint32_t *Fence)
{
  const char *J = strstr(Line, "job ");
  const char *P;
  uint64_t    V = 0u;
  uint32_t    N = 0u;

  if (J == NULL) {
    return 0;
  }
  for (P = J + 4; (*P >= '0') && (*P <= '9'); P++) {
    V = V * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if ((N == 0u) || (V > 0xFFFFFFFFu)) {
    return 0;
  }
  *Fence = (uint32_t)V;
  return 1;
}

/* 硬件超时归属行的读数："vdec: engine E (node N): job F hardware timeout ownership: X us since the start bit ..."。
   返回 1 = job 号是 Fence，X 已读进 *Us（微秒）。纯函数，单测在 vdecprobe_test.c。 */static int
VpEtwFaultTmoUs (const char *Line, uint32_t Fence, uint64_t *Us)
{
  const char *J = strstr(Line, "job ");
  const char *O = strstr(Line, "hardware timeout ownership: ");
  const char *P;
  uint64_t    Job = 0u;
  uint64_t    V = 0u;
  uint32_t    N = 0u;

  if ((J == NULL) || (O == NULL)) {
    return 0;
  }
  for (P = J + 4; (*P >= '0') && (*P <= '9'); P++) {
    Job = Job * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if ((N == 0u) || (Job != (uint64_t)Fence)) {
    return 0;
  }
  N = 0u;
  for (P = O + strlen("hardware timeout ownership: "); (*P >= '0') && (*P <= '9'); P++) {
    V = V * 10u + (uint32_t)(*P - '0');
    N++;
  }
  if (N == 0u) {
    return 0;
  }
  *Us = V;
  return 1;
}

#ifdef VDECPROBE_COUNT_TEST
/* 主机单测只编入上面的纯函数，避免把设备与 D3DKMT 代码带进测试程序。 */
#else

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

/* ---- 输出 -------------------------------------------------------------------------------------------------------- */

static void
Test (const char *Name, int Ok, const char *Why)
{
  /* 失败说明只写在 FAIL 行上。PASS 行带上这段话时，读结果的人会把通过读成失败。 */
  if (Ok != 0) {
    printf("TEST %s PASS\n", Name);
    g_pass++;
    return;
  }
  printf("TEST %s FAIL%s%s\n", Name, ((Why != NULL) && (Why[0] != '\0')) ? "  " : "",
         ((Why != NULL) && (Why[0] != '\0')) ? Why : "");
  g_fail++;
}

static void
Info (const char *Fmt, ...)
{
  va_list Ap;

  printf("INFO  ");
  va_start(Ap, Fmt);
  vprintf(Fmt, Ap);
  va_end(Ap);
  printf("\n");
}

/* 日志里的原文带换行，打出来之前把控制字符换成 '.'（一行一条，不影响比对用的子串） */
static const char *
OneLine (const char *S)
{
  static char Buf[4][512];
  static int  Slot;
  size_t      I;

  Slot = (Slot + 1) & 3;
  for (I = 0; (I + 1u < sizeof(Buf[0])) && (S[I] != '\0') && (S[I] != '\n'); I++) {
    Buf[Slot][I] = ((S[I] >= 0x20) && (S[I] < 0x7f)) ? S[I] : '.';
  }
  Buf[Slot][I] = '\0';
  return Buf[Slot];
}

static const char *
NtStr (NTSTATUS Nt)
{
  static char Buf[4][32];
  static int  Slot;

  Slot = (Slot + 1) & 3;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX", (unsigned long)(ULONG)Nt);
  return Buf[Slot];
}

static const char *
LuidStr (LUID L)
{
  static char Buf[2][32];
  static int  Slot;

  Slot = (Slot + 1) & 1;
  snprintf(Buf[Slot], sizeof(Buf[Slot]), "0x%08lX:0x%08lX", (unsigned long)(ULONG)L.HighPart, (unsigned long)L.LowPart);
  return Buf[Slot];
}

/* ---- Escape：共享头里的信封；本程序发 0x801 GET_LOG、0xE02 PT_WALK 与 0xE08 VIDEO_STATE
   （0x801 与 0xE02 是管理级码，0xE08 是公开只读码），以及要求视频上下文的 0xE0C VIDEO_IEP_RESULT
   （经 EscSendCtx） ------------------------------------------------------------ */

/* 一次 Escape 调用。Ctx 是 D3DKMT_ESCAPE 的 hContext：0x801、0xE02 与 0xE08 不带上下文（传 0），
   0xE0A～0xE0C 三个结果读回码的处理函数按它找上下文的单元号（传本程序的视频上下文）。 */
static NTSTATUS
EscSendCtx (APP *A, D3DKMT_HANDLE Ctx, uint32_t Code, const void *In, uint32_t InSize, void *Out, uint32_t OutCap,
            uint32_t *OutSize, int32_t *EscStatus)
{
  static uint8_t           Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK];
  rkgpu_esc_hdr           *H = (rkgpu_esc_hdr *)Buf;
  D3DKMT_ESCAPE            E;
  NTSTATUS                 Nt;
  uint32_t                 Total;

  Total = (uint32_t)RKGPU_ESC_ARGS_OFFSET + ((InSize > OutCap) ? InSize : OutCap);
  memset(Buf, 0, Total);
  if ((In != NULL) && (InSize != 0u)) {
    memcpy(Buf + RKGPU_ESC_ARGS_OFFSET, In, InSize);
  }
  H->magic = RKGPU_ESC_MAGIC;
  H->abi = RKGPU_WDDM_ABI_VERSION;
  H->total_size = Total;
  H->args_size = InSize;
  H->status = 0;
  H->code = Code;
  H->user_tag = 0x56444350ull ^ Code;             /* 'VDCP' ^ code，工具私用，内核原样回写 */
  memset(&E, 0, sizeof(E));
  E.hAdapter = A->hAdapter;
  E.hDevice = A->hDevice;
  E.hContext = Ctx;
  E.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
  E.Flags.HardwareAccess = 0;                     /* 0x801 的码表属性是 ADMIN，不带 LEVEL2 */
  /* 只读的三个码（0xE08 VIDEO_STATE、0x801 GET_LOG、0xE02 PT_WALK）不碰视频寄存器也不改设备状态，
     每次往返不必先等适配器上的作业排空：不置这一位时一次往返要几百毫秒（-file 路径每帧两次 0xE08
     因此是 1.2～1.5 s，而解码本身不到 1 ms）。写类码仍按缺省同步。 */
  if ((Code == RKGPU_ESC_VIDEO_STATE) || (Code == RKGPU_ESC_GET_LOG) || (Code == RKGPU_ESC_PT_WALK)) {
    E.Flags.NoAdapterSynchronization = 1;
  }
  E.pPrivateDriverData = Buf;
  E.PrivateDriverDataSize = Total;
  Nt = D3DKMTEscape(&E);
  *EscStatus = (Nt == 0) ? H->status : 0;
  *OutSize = (Nt == 0) ? H->args_size : 0u;
  if ((Nt == 0) && (H->status == 0) && (Out != NULL) && (*OutSize > InSize) && (*OutSize <= OutCap)) {
    memcpy(Out, Buf + RKGPU_ESC_ARGS_OFFSET, *OutSize);
  }
  return Nt;
}

/* 不带上下文的 Escape（0x801、0xE02、0xE08）。 */
static NTSTATUS
EscSend (APP *A, uint32_t Code, const void *In, uint32_t InSize, void *Out, uint32_t OutCap, uint32_t *OutSize,
         int32_t *EscStatus)
{
  return EscSendCtx(A, 0, Code, In, InSize, Out, OutCap, OutSize, EscStatus);
}

/* Escape 0xE08 VIDEO_STATE：公开级、只读，读节点数与作业计数（不碰视频寄存器）。返回 1 = 读到；
   NTSTATUS 与信封状态从 NtOut、StatusOut 带出，读不到时调用方据此写原因。 */
static int
VideoState (APP *A, rkgpu_video_state *St, NTSTATUS *NtOut, int32_t *StatusOut)
{
  uint32_t OutSize = 0;
  int32_t  St2 = 0;
  NTSTATUS Nt;

  if (NtOut != NULL) {
    *NtOut = 0;
  }
  if (StatusOut != NULL) {
    *StatusOut = 0;
  }
  memset(St, 0, sizeof(*St));
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, St, (uint32_t)sizeof(*St), &OutSize, &St2);
  if (NtOut != NULL) {
    *NtOut = Nt;
  }
  if (StatusOut != NULL) {
    *StatusOut = St2;
  }
  /* 只用到版本 3 的前缀（144 字节）：驱动按版本 3 回包时同样读得出来 */
  if (Nt != 0 || St2 != 0 || OutSize < RKGPU_VIDEO_STATE_SIZE_V3) {
    return 0;
  }
  return 1;
}

/* 版本 8 的 RGA3 段：0xE08 VIDEO_STATE 在版本 7 的前缀（运行时电源段，1048 字节）之后追加一段，
   它的第一项是这个节点的提交计数（每个受理的单元 7 作业加 1）。共享头还没有这一段时读到的版本是 7，
   探针不核路径、只比像素。 */
#define VP_VIDEO_STATE_RGA3_VERSION  8u

/*
 * 读一次 RGA3 提交计数。回 1 = 读到，*Count 是计数、*Version 是读到的版本；0 = 无从核对，*Why 写原因：
 * 版本不带 RGA3 段（照题面写成 `VIDEO_STATE version <v> has no RGA3 section`），或 Escape 读不到
 * （写 KMT 句柄、NT 码与信封状态）。Out 的缓冲比共享头多留 4 字节，版本 8 的驱动回得更长也能读到。
 */
static int
VideoStateRga3 (APP *A, uint32_t *Count, uint32_t *Version, char *Why, size_t Cap)
{
  static uint8_t Buf[RKGPU_VIDEO_STATE_SIZE_V7 + 4u];
  const rkgpu_video_state *St = (const rkgpu_video_state *)Buf;
  uint32_t OutSize = 0u;
  int32_t  Status = 0;
  NTSTATUS Nt;

  *Count = 0u;
  *Version = 0u;
  if (A->hAdapter == 0) {
    snprintf(Why, Cap, "no KMT adapter and device are open for Escape 0xE08");
    return 0;
  }
  memset(Buf, 0, sizeof(Buf));
  Nt = EscSend(A, RKGPU_ESC_VIDEO_STATE, NULL, 0, Buf, (uint32_t)sizeof(Buf), &OutSize, &Status);
  if ((Nt != 0) || (Status != 0) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V3)) {
    snprintf(Why, Cap, "Escape 0xE08 VIDEO_STATE is not readable: nt=%s envelope status=0x%08lX backfill=%u byte(s)",
             NtStr(Nt), (unsigned long)(ULONG)Status, (unsigned)OutSize);
    return 0;
  }
  *Version = St->Version;
  if ((St->Version < VP_VIDEO_STATE_RGA3_VERSION) || (OutSize < RKGPU_VIDEO_STATE_SIZE_V7 + 4u)) {
    snprintf(Why, Cap, "VIDEO_STATE version %u has no RGA3 section", (unsigned)St->Version);
    return 0;
  }
  memcpy(Count, Buf + RKGPU_VIDEO_STATE_SIZE_V7, sizeof(uint32_t));
  return 1;
}

/* 一次提交前后的两个计数：Submit 在驱动提交入口的第一行加一（下发了才动），Reject 在校验拒绝时加一 */
static int
VidCounters (APP *A, uint32_t *Submit, uint32_t *Reject)
{
  rkgpu_video_state St;

  *Submit = 0;
  *Reject = 0;
  if (VideoState(A, &St, NULL, NULL) == 0) {
    return 0;
  }
  *Submit = St.Submit;
  *Reject = St.Reject;
  return 1;
}

/* 从 From 读一段日志。*Next 是下一次的 From；*Len 是文本字节数（不含 16 字节的 rkgpu_esc_log_out）。 */
static int
LogReadAt (APP *A, UINT64 From, char *Text, size_t Cap, size_t *Len, UINT64 *Next, UINT64 *Dropped)
{
  static uint8_t Buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK];
  const rkgpu_esc_log_out *Lo;
  uint64_t                 F = From;
  uint32_t                 OutSize = 0;
  int32_t                  St = 0;
  NTSTATUS                 Nt;

  *Len = 0;
  *Next = From;
  *Dropped = 0;
  Nt = EscSend(A, RKGPU_ESC_GET_LOG, &F, (uint32_t)sizeof(F), Buf, (uint32_t)(sizeof(rkgpu_esc_log_out) + VP_LOG_CHUNK),
               &OutSize, &St);
  if (Nt != 0 || St != 0) {
    Info("log: GET_LOG (0x801) failed: nt=%s status=0x%08lX; the code is admin-level, run this probe elevated",
         NtStr(Nt), (unsigned long)(ULONG)St);
    return 0;
  }
  if (OutSize < (uint32_t)sizeof(rkgpu_esc_log_out)) {
    Info("log: GET_LOG returned %u bytes, less than rkgpu_esc_log_out (%u)", OutSize,
         (unsigned)sizeof(rkgpu_esc_log_out));
    return 0;
  }
  Lo = (const rkgpu_esc_log_out *)Buf;
  *Next = Lo->Next;
  *Dropped = Lo->Dropped;
  *Len = (size_t)(OutSize - (uint32_t)sizeof(rkgpu_esc_log_out));
  if (*Len > Cap) {
    *Len = Cap;
  }
  memcpy(Text, Buf + sizeof(rkgpu_esc_log_out), *Len);
  return 1;
}

/* 把一段文本追加进本轮汇总。上限与日志环相同（2 MiB）：本轮新增文本一超过它，环里更早的部分已经被覆盖，
   StepRead 会先打一行 "log: N byte(s) of the log were overwritten"，才不会悄悄丢证据 */
static void
RunAppend (APP *A, const char *Text, size_t Len)
{
  size_t Room = sizeof(A->Run) - 1u - A->RunLen;

  if (Len > Room) {
    Len = Room;
  }
  memcpy(A->Run + A->RunLen, Text, Len);
  A->RunLen += Len;
  A->Run[A->RunLen] = '\0';
}

/* 读日志的新增部分，追加进 Step 与本轮汇总。返回读到的字节数 */
static size_t
StepRead (APP *A)
{
  char   Text[VP_LOG_CHUNK + 1];
  size_t Len = 0;
  size_t Total = 0;
  UINT64 Next = A->LogPos;
  UINT64 Dropped = 0;

  for (;;) {
    if (LogReadAt(A, Next, Text, sizeof(Text) - 1u, &Len, &Next, &Dropped) == 0) {
      break;
    }
    if (Dropped != 0u) {
      Info("log: %llu byte(s) of the log were overwritten before this probe read them", (unsigned long long)Dropped);
    }
    if (Len == 0u) {
      break;
    }
    Text[Len] = '\0';
    if (A->StepLen + Len < sizeof(A->Step) - 1u) {
      memcpy(A->Step + A->StepLen, Text, Len);
      A->StepLen += Len;
      A->Step[A->StepLen] = '\0';
    }
    RunAppend(A, Text, Len);
    Total += Len;
  }
  A->LogPos = Next;
  return Total;
}

/* 日志位置对齐到末尾（GET_LOG 的 From 传 UINT64_MAX 只回位置，不回文本）。对齐到的位置也是
   本次运行的第一条日志：往前查"第一次"行时读到它为止。 */
static int
LogSeekEnd (APP *A)
{
  char   Text[2];
  size_t Len = 0;
  UINT64 Next = 0;
  UINT64 Dropped = 0;

  if (LogReadAt(A, ~(UINT64)0, Text, 1u, &Len, &Next, &Dropped) == 0) {
    return 0;
  }
  A->LogPos = Next;
  A->LogStart = Next;
  return 1;
}

/* 读本次运行开始之前的日志：从环里最老的内容读到 A->LogStart。探针启动时由 LogSeekEnd 对齐到末尾，
   此前的日志仍留在环里；环是 2 MiB，落盘文件与它同样覆盖这一段。*Dropped 回被环覆盖掉的字节数：
   非 0 时更早的内容已经读不到，设备启动行可能就在那一段里。文本按读出的次序写进 Text（以 '\0' 结尾），
   长度写进 *Len。返回 1 = 读完（本次运行之前没有日志时 *Len 为 0），0 = GET_LOG 失败（LogReadAt
   已写出失败的一步与返回码）。 */
static int
LogReadBeforeRun (APP *A, char *Text, size_t Cap, size_t *Len, UINT64 *Dropped)
{
  char   Chunk[VP_LOG_CHUNK + 1];
  size_t Total = 0u;
  size_t Got = 0u;
  size_t Keep;
  UINT64 Next = 0u;
  UINT64 Lost = 0u;

  Text[0] = '\0';
  *Len = 0u;
  *Dropped = 0u;
  while (Next < A->LogStart) {
    if (LogReadAt(A, Next, Chunk, sizeof(Chunk) - 1u, &Got, &Next, &Lost) == 0) {
      return 0;
    }
    *Dropped += Lost;
    if (Got == 0u) {
      break;
    }
    Keep = VpLogKeep(Got, Next, A->LogStart);
    if (Keep == 0u) {
      /* 环已把本次运行之前的日志整段覆盖（读的起点被夹到 A->LogStart 之后）：没有可留的内容 */
      break;
    }
    if (Total + Keep > Cap) {
      Keep = Cap - Total;                        /* 放不下时只留靠前的部分：末尾的设备启动行读不到，按没有设备启动行记 SKIP */
    }
    memcpy(Text + Total, Chunk, Keep);
    Total += Keep;
    Text[Total] = '\0';
    if (Total >= Cap) {
      break;
    }
  }
  *Len = Total;
  return 1;
}

/* ---- 提交一张写表 ---------------------------------------------------------------------------------------------- */

/* 提交一次。CommandLength 就是 DXGKARG_SUBMITCOMMANDVIRTUAL 的 DmaBufferSize。视频单元不读 DMA 缓冲，
   但系统的提交入口要求一块命令缓冲：非 0 时 Commands 填命令缓冲的 GPU 虚拟地址（内容全 0，单元不读），
   0 只用于核对"0 字节的提交不下发"（docs/video/engine/jobs/reference.md）。
   SpSize 是提交私有数据的长度：各单元各报自己的一份（解码 3088、编码与 IEP2 16408），由调用方给。 */
static NTSTATUS
VidSubmitSized (APP *A, const void *Sp, UINT SpSize, UINT CommandLength, UINT *PrivateSize)
{
  D3DKMT_SUBMITCOMMAND Sc;

  memset(&Sc, 0, sizeof(Sc));
  Sc.Commands = (CommandLength != 0u) ? A->CmdVa : 0;
  Sc.CommandLength = CommandLength;
  Sc.BroadcastContextCount = 1;
  Sc.BroadcastContext[0] = A->hContext;
  Sc.pPrivateDriverData = (VOID *)Sp;
  Sc.PrivateDriverDataSize = SpSize;
  *PrivateSize = Sc.PrivateDriverDataSize;
  return D3DKMTSubmitCommand(&Sc);
}

/* 解码各单元（私有数据 RKG_VID_SUB_PRIV 的 3088 字节）的提交；其余调用方用 VidSubmitSized。 */
static NTSTATUS
VidSubmit (APP *A, const RKG_VID_SUB_PRIV *Sp, UINT CommandLength, UINT *PrivateSize)
{
  return VidSubmitSized(A, Sp, (UINT)sizeof(*Sp), CommandLength, PrivateSize);
}

/* 一行里同时含 Head 与 Tail 片段，并且（RequirePid 非 0 时）带本进程的 pid。定义在下面，RunStep 先用到 */
static const char *LineFind (APP *A, const char *Text, const char *Head, const char *Tail, int RequirePid);

/* 给这一次非空提交建立完成边界：在同一视频上下文排入监视栅栏值 1，等到它再读计数。
   每次新建对象，因此初值与信号值固定为 0 和 1。超时那次内核的异步等待还引用事件，不关闭事件；
   同步对象本身交给 D3DKMTDestroySynchronizationObject 收尾。 */
static int
CountFenceWait (APP *A, const char *Name, STEPCOUNT *Cnt)
{
  D3DKMT_CREATESYNCHRONIZATIONOBJECT2 Cf;
  D3DKMT_SIGNALSYNCHRONIZATIONOBJECTFROMGPU Sg;
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  D3DKMT_DESTROYSYNCHRONIZATIONOBJECT Ds;
  volatile UINT64 *FenceCpu = NULL;
  HANDLE   Ev = NULL;
  UINT64   Value = 1u;
  ULONGLONG T0;
  NTSTATUS Nt;
  DWORD    Wr;

  Cnt->FenceAttempted = 1;
  Cnt->FenceStage = "create";
  Cnt->FenceWait = WAIT_FAILED;
  memset(&Cf, 0, sizeof(Cf));
  Cf.hDevice = A->hDevice;
  Cf.Info.Type = D3DDDI_MONITORED_FENCE;
  Cf.Info.Flags.Value = 0u;
  Cf.Info.MonitoredFence.InitialFenceValue = 0u;
  Cf.Info.MonitoredFence.EngineAffinity = 0u;
  Nt = D3DKMTCreateSynchronizationObject2(&Cf);
  Cnt->FenceNt = Nt;
  FenceCpu = (volatile UINT64 *)Cf.Info.MonitoredFence.FenceValueCPUVirtualAddress;
  if ((Nt != 0) || (Cf.hSyncObject == 0) || (FenceCpu == NULL)) {
    Info("%s: D3DKMTCreateSynchronizationObject2(monitored fence) failed: nt=%s hSyncObject=0x%X cpu=%p", Name,
         NtStr(Nt), (unsigned)Cf.hSyncObject, (void *)FenceCpu);
    goto Done;
  }

  Cnt->FenceStage = "event";
  Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Cnt->FenceWait = GetLastError();
    Info("%s: CreateEvent for the completion fence failed: gle=%lu", Name, (unsigned long)Cnt->FenceWait);
    goto Done;
  }

  Cnt->FenceStage = "signal";
  memset(&Sg, 0, sizeof(Sg));
  Sg.hContext = A->hContext;
  Sg.ObjectCount = 1;
  Sg.ObjectHandleArray = &Cf.hSyncObject;
  Sg.MonitoredFenceValueArray = &Value;
  Nt = D3DKMTSignalSynchronizationObjectFromGpu(&Sg);
  Cnt->FenceNt = Nt;
  if (Nt != 0) {
    Info("%s: D3DKMTSignalSynchronizationObjectFromGpu(fence 1) failed: nt=%s", Name, NtStr(Nt));
    CloseHandle(Ev);
    Ev = NULL;
    goto Done;
  }

  Cnt->FenceStage = "wait";
  memset(&W, 0, sizeof(W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &Cf.hSyncObject;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  T0 = GetTickCount64();
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  Cnt->FenceNt = Nt;
  if (Nt != 0) {
    Cnt->FenceMs = (DWORD)(GetTickCount64() - T0);
    Info("%s: D3DKMTWaitForSynchronizationObjectFromCpu(fence 1) failed: nt=%s", Name, NtStr(Nt));
    CloseHandle(Ev);
    Ev = NULL;
    goto Done;
  }
  Wr = WaitForSingleObject(Ev, A->TimeoutMs);
  Cnt->FenceWait = Wr;
  Cnt->FenceMs = (DWORD)(GetTickCount64() - T0);
  if (Wr == WAIT_OBJECT_0) {
    Cnt->FenceOk = 1;
    Cnt->FenceStage = "done";
    CloseHandle(Ev);
    Ev = NULL;
  } else {
    Cnt->FenceStage = (Wr == WAIT_TIMEOUT) ? "timeout" : "wait";
    Info("%s: completion fence 1 did not arrive within %u ms: wait=0x%lX now=%llu gle=%lu; the event is left open "
         "for the pending kernel wait", Name, (unsigned)A->TimeoutMs, (unsigned long)Wr,
         (unsigned long long)*FenceCpu, (unsigned long)GetLastError());
  }

Done:
  if (Cf.hSyncObject != 0) {
    memset(&Ds, 0, sizeof(Ds));
    Ds.hSyncObject = Cf.hSyncObject;
    (void)D3DKMTDestroySynchronizationObject(&Ds);
  }
  return Cnt->FenceOk;
}

/* 提交一次并把这一步之内写出的日志读进 A->Step；Want 非空时读到它出现为止（上限 A->TimeoutMs，只认本进程 pid 的行）。
   每个非空提交都先等自己的监视栅栏，再读日志和计数：前一笔已经完成，后一笔的前后差值才不会混入前一笔。
   D3DKMTSubmitCommand 返回不表示系统已经调用驱动。0 字节提交是"不应下发"的负例，没有驱动作业可等，
   仍轮询 Submit 与 Reject 到 A->TimeoutMs。 */
static void
RunStep (APP *A, const char *Name, const RKG_VID_SUB_PRIV *Sp, UINT CommandLength, const char *Want, STEPCOUNT *Cnt)
{
  UINT       PrivSize = 0;
  DWORD      Deadline = GetTickCount() + A->TimeoutMs;
  DWORD      CntDeadline;
  STEPCOUNT Sync;
  int        Found = 0;

  memset(&Sync, 0, sizeof(Sync));
  if (Cnt != NULL) {
    memset(Cnt, 0, sizeof(*Cnt));
    Cnt->Have0 = VidCounters(A, &Cnt->Submit0, &Cnt->Reject0);
  }
  A->StepLen = 0;
  A->Step[0] = '\0';
  A->StepNt = VidSubmit(A, Sp, CommandLength, &PrivSize);
  if ((CommandLength != 0u) && (A->StepNt == 0)) {
    (void)CountFenceWait(A, Name, (Cnt != NULL) ? Cnt : &Sync);
  }
  for (;;) {
    (void)StepRead(A);
    Found = ((Want == NULL) || (LineFind(A, A->Step, Want, "", 1) != NULL)) ? 1 : 0;
    if (Found != 0) {
      break;
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  if (Cnt != NULL) {
    Cnt->Have1 = VidCounters(A, &Cnt->Submit1, &Cnt->Reject1);
    CntDeadline = GetTickCount() + A->TimeoutMs;
    while ((CommandLength == 0u) && (Cnt->Submit1 == Cnt->Submit0) && (Cnt->Reject1 == Cnt->Reject0) &&
           ((long)(CntDeadline - GetTickCount()) > 0)) {
      Sleep(VP_POLL_MS);
      Cnt->Have1 = VidCounters(A, &Cnt->Submit1, &Cnt->Reject1);
    }
  }
  Info("%s: submit nt=%s priv=%u cmd_len=%u; log: %u byte(s)%s", Name, NtStr(A->StepNt), PrivSize, CommandLength,
       (unsigned)A->StepLen, (Found == 0) ? " (the expected line did not appear)" : "");
  if ((Cnt != NULL) && (Cnt->FenceOk != 0)) {
    Info("%s: completion fence 1 reached in %lu ms", Name, (unsigned long)Cnt->FenceMs);
  }
}

/* 本次提交的日志里有这一句；没有时退到本轮汇总。两处都只认带本进程 pid 的行（同一原因每个进程只写第一次：
   同一进程早先的提交写掉的那一行在本轮汇总里找；别的进程写下的行不带本进程的 pid，不会命中） */
static int
SawSince (APP *A, const char *Pattern, int *FromEarlier)
{
  *FromEarlier = 0;
  if (LineFind(A, A->Step, Pattern, "", 1) != NULL) {
    return 1;
  }
  if (LineFind(A, A->Run, Pattern, "", 1) != NULL) {
    *FromEarlier = 1;
    return 1;
  }
  return 0;
}

/* 日志是同一个环，别的模块也写 ") failed:" 与 " timed out" 一类的片段（热调频、显示翻转、固件、组）。
   判定因此按行做，要求同一行里既有 Head 片段、又有 Tail 片段。RequirePid 非 0 时这一行还必须带本进程的
   PidTag：拒绝原因行与作业行都写 pid，按它过滤之后别的进程写下的行不会使本进程的用例通过。复位行不带 pid
   （设备级状态），健康判定按 RequirePid = 0 查。 */
static const char *
LineFind (APP *A, const char *Text, const char *Head, const char *Tail, int RequirePid)
{
  const char *P = Text;

  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr(P, '\n');
    size_t      Len = (End != NULL) ? (size_t)(End - P) : strlen(P);
    char        Buf[512];
    size_t      N = (Len < sizeof(Buf) - 1u) ? Len : sizeof(Buf) - 1u;

    memcpy(Buf, P, N);
    Buf[N] = '\0';
    if ((strstr(Buf, Head) != NULL) && (strstr(Buf, Tail) != NULL) &&
        ((RequirePid == 0) || (strstr(Buf, A->PidTag) != NULL))) {
      return P;
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return NULL;
}

/* ---- 适配器、设备、节点 1 的上下文 ---------------------------------------------------------------------------- */

static NTSTATUS
Qai (D3DKMT_HANDLE hAdapter, KMTQUERYADAPTERINFOTYPE Type, void *Buf, UINT Size)
{
  D3DKMT_QUERYADAPTERINFO Q;

  memset(&Q, 0, sizeof(Q));
  Q.hAdapter = hAdapter;
  Q.Type = Type;
  Q.pPrivateDriverData = Buf;
  Q.PrivateDriverDataSize = Size;
  return D3DKMTQueryAdapterInfo(&Q);
}

/* 是不是本驱动：UMDRIVERPRIVATE 的应答头返回 QKGR 标识块（共享头） */
static int
IsOurs (D3DKMT_HANDLE hAdapter)
{
  uint8_t         Priv[256];
  RKG_QAI_PRIV_HDR H;
  D3DKMT_ADAPTERTYPE Type;

  memset(Priv, 0, sizeof(Priv));
  memset(&H, 0, sizeof(H));
  H.Magic = RKG_QAI_PRIV_MAGIC;
  H.Version = (uint16_t)RKG_QAI_PRIV_VERSION;
  H.Type = (uint16_t)RKG_QAI_VERSION;
  memcpy(Priv, &H, sizeof(H));
  if (Qai(hAdapter, KMTQAITYPE_UMDRIVERPRIVATE, Priv, (UINT)sizeof(Priv)) != 0) {
    return 0;
  }
  memcpy(&H, Priv, sizeof(H));
  if (H.Magic != RKG_QAI_PRIV_MAGIC) {
    return 0;
  }
  /* 软件适配器（WARP 一类）也走不到这里，但仍按 ADAPTERTYPE 挡一次：选错适配器时后续每项都会失败 */
  memset(&Type, 0, sizeof(Type));
  if (Qai(hAdapter, KMTQAITYPE_ADAPTERTYPE, &Type, (UINT)sizeof(Type)) == 0 && Type.SoftwareDevice != 0) {
    return 0;
  }
  return 1;
}

/* EnumAdapters3（含只计算与只显示的适配器）→ 失败退回 EnumAdapters2；各 hAdapter 由调用方关 */
static NTSTATUS
EnumAdapters (D3DKMT_ADAPTERINFO **Arr, ULONG *Count, const char **Via)
{
  typedef NTSTATUS(APIENTRY *PFN_EnumAdapters3)(D3DKMT_ENUMADAPTERS3 *);
  PFN_EnumAdapters3   Enum3 = (PFN_EnumAdapters3)(void *)GetProcAddress(GetModuleHandleA("gdi32.dll"),
                                                                       "D3DKMTEnumAdapters3");
  D3DKMT_ADAPTERINFO *A;
  D3DKMT_ENUMADAPTERS3 E3;
  D3DKMT_ENUMADAPTERS2 E2;
  NTSTATUS             Nt;

  *Arr = NULL;
  *Count = 0;
  if (Enum3 != NULL) {
    memset(&E3, 0, sizeof(E3));
    E3.Filter.IncludeComputeOnly = 1;
    E3.Filter.IncludeDisplayOnly = 1;
    Nt = Enum3(&E3);
    if ((Nt == 0 || Nt == (NTSTATUS)0xC0000023L || Nt == (NTSTATUS)0x80000005L) && E3.NumAdapters != 0) {
      A = (D3DKMT_ADAPTERINFO *)calloc(E3.NumAdapters, sizeof(*A));
      if (A != NULL) {
        E3.pAdapters = A;
        if (Enum3(&E3) == 0) {
          *Arr = A;
          *Count = E3.NumAdapters;
          *Via = "EnumAdapters3(compute-only+display-only)";
          return 0;
        }
        free(A);
      }
    }
  }
  memset(&E2, 0, sizeof(E2));
  Nt = D3DKMTEnumAdapters2(&E2);
  if ((Nt != 0 && Nt != (NTSTATUS)0xC0000023L && Nt != (NTSTATUS)0x80000005L) || E2.NumAdapters == 0) {
    return (Nt != 0) ? Nt : (NTSTATUS)0xC0000001L;
  }
  A = (D3DKMT_ADAPTERINFO *)calloc(E2.NumAdapters, sizeof(*A));
  if (A == NULL) {
    return (NTSTATUS)0xC000009AL;
  }
  E2.pAdapters = A;
  if (D3DKMTEnumAdapters2(&E2) != 0) {
    free(A);
    return (NTSTATUS)0xC0000001L;
  }
  *Arr = A;
  *Count = E2.NumAdapters;
  *Via = "EnumAdapters2(default)";
  return 0;
}

/* "0x12345678:0x9ABCDEF0" 或 "0x123456789ABCDEF0"（照 tools/kmtsmoke.c 的 ParseLuid） */
static int
ParseLuid (const char *S, LUID *Out)
{
  unsigned long long Hi = 0;
  unsigned long long Lo = 0;
  const char        *Colon = strchr(S, ':');
  char              *End;

  if (Colon != NULL) {
    char Head[64];

    if ((size_t)(Colon - S) >= sizeof(Head) || Colon == S) {
      return 0;
    }
    memcpy(Head, S, (size_t)(Colon - S));
    Head[Colon - S] = '\0';
    Hi = strtoull(Head, &End, 16);
    if (*End != '\0') {
      return 0;
    }
    Lo = strtoull(Colon + 1, &End, 16);
    if (*End != '\0' || Colon[1] == '\0') {
      return 0;
    }
  } else {
    unsigned long long V = strtoull(S, &End, 16);

    if (*End != '\0' || End == S) {
      return 0;
    }
    Hi = V >> 32;
    Lo = V & 0xFFFFFFFFull;
  }
  Out->HighPart = (LONG)(ULONG)Hi;
  Out->LowPart = (ULONG)Lo;
  return 1;
}

/* 按 -Luid 打开；不给时枚举并选第一个本驱动的适配器。返回 1 = 成功 */
static int
OpenAdapter (APP *A, const char *LuidArg)
{
  D3DKMT_ADAPTERINFO *Arr = NULL;
  D3DKMT_OPENADAPTERFROMLUID O;
  D3DKMT_CLOSEADAPTER C;
  ULONG   N = 0;
  ULONG   I;
  const char *Via = "";
  NTSTATUS Nt = 0;
  int     Found = -1;

  memset(&O, 0, sizeof(O));
  if (LuidArg != NULL) {
    if (ParseLuid(LuidArg, &A->Luid) == 0) {
      Info("adapter: -Luid \"%s\" is not a LUID (write 0x<high>:0x<low> or one 64-bit value)", LuidArg);
      return 0;
    }
    O.AdapterLuid = A->Luid;
    Nt = D3DKMTOpenAdapterFromLuid(&O);
    if (Nt != 0) {
      Info("adapter: OpenAdapterFromLuid(%s) failed: nt=%s", LuidStr(A->Luid), NtStr(Nt));
      return 0;
    }
    A->hAdapter = O.hAdapter;
    if (IsOurs(A->hAdapter) == 0) {
      Info("adapter: luid=%s opened but it does not answer QKGR (another vendor's adapter)", LuidStr(A->Luid));
      return 0;
    }
    Info("adapter: luid=%s mode=manual", LuidStr(A->Luid));
    return 1;
  }
  Nt = EnumAdapters(&Arr, &N, &Via);
  if (Nt != 0) {
    Info("adapter: enum failed: nt=%s", NtStr(Nt));
    return 0;
  }
  for (I = 0; I < N; I++) {
    int Ours;

    memset(&O, 0, sizeof(O));
    O.AdapterLuid = Arr[I].AdapterLuid;
    if (D3DKMTOpenAdapterFromLuid(&O) != 0) {
      goto Next;
    }
    Ours = IsOurs(O.hAdapter);
    if (Ours != 0 && Found < 0) {
      Found = (int)I;
      A->Luid = Arr[I].AdapterLuid;
      A->hAdapter = O.hAdapter;                    /* 留着用，这一项不再关 */
      goto Next;
    }
    memset(&C, 0, sizeof(C));
    C.hAdapter = O.hAdapter;
    D3DKMTCloseAdapter(&C);
Next:
    memset(&C, 0, sizeof(C));
    C.hAdapter = Arr[I].hAdapter;                  /* 枚举给的句柄逐个关掉 */
    D3DKMTCloseAdapter(&C);
  }
  free(Arr);
  if (Found < 0) {
    Info("adapter: %u adapter(s) via %s, none answers QKGR (the driver is not installed or not running)", N, Via);
    return 0;
  }
  Info("adapter: luid=%s mode=auto index=%d of %u via %s", LuidStr(A->Luid), Found, N, Via);
  return 1;
}

/* 一个节点的元数据。D3DKMT_NODEMETADATA.NodeOrdinalAndAdapterIndex 的低 16 位是节点序、高 16 位是适配器序。
   查不到返回 0。Name 与 EngineType 只在查到时填写；Name 可以为 NULL（只问在不在）。 */
static int
QueryNode (APP *A, UINT Node, char *Name, size_t NameCap, UINT *EngineType)
{
  D3DKMT_NODEMETADATA Q;

  if (Name != NULL && NameCap != 0) {
    Name[0] = '\0';
  }
  if (EngineType != NULL) {
    *EngineType = 0xFFFFFFFFu;
  }
  memset(&Q, 0, sizeof(Q));
  Q.NodeOrdinalAndAdapterIndex = Node;            /* 适配器序 0 */
  if (Qai(A->hAdapter, KMTQAITYPE_NODEMETADATA, &Q, (UINT)sizeof(Q)) != 0) {
    return 0;
  }
  if (EngineType != NULL) {
    *EngineType = Q.NodeData.EngineType;
  }
  if (Name != NULL && NameCap > 1) {
    if (WideCharToMultiByte(CP_UTF8, 0, Q.NodeData.FriendlyName, -1, Name, (int)NameCap - 1, NULL, NULL) <= 0) {
      Name[0] = '\0';
    }
  }
  return 1;
}

/* 建视频上下文（节点 1）。EngineAffinity 先 1，回 INVALID_PARAMETER 且还是 1 时换 0 再试一次
   （照 tools/kmtsmoke.c 的 CreateCtx） */
static NTSTATUS
CreateVideoContext (APP *A)
{
  D3DKMT_CREATECONTEXTVIRTUAL Cc;
  RKG_VID_CTX_PRIV            Cp;
  NTSTATUS                    Nt;
  UINT                        Aff = 1;

  memset(&Cp, 0, sizeof(Cp));
  Cp.Magic = RKG_VID_CTX_PRIV_MAGIC;
  Cp.Version = RKG_VID_CTX_PRIV_VERSION;
  Cp.Unit = RKG_VID_SUB_UNIT_VDPU381;
  Cp.Flags = RKG_VID_CTX_FLAGS_NONE;
  for (;;) {
    memset(&Cc, 0, sizeof(Cc));
    Cc.hDevice = A->hDevice;
    Cc.NodeOrdinal = VP_NODE_VIDEO;
    Cc.EngineAffinity = Aff;
    Cc.Flags.Value = 0;
    Cc.pPrivateDriverData = &Cp;
    Cc.PrivateDriverDataSize = (UINT)sizeof(Cp);
    Cc.ClientHint = D3DKMT_CLIENTHINT_UNKNOWN;
    Nt = D3DKMTCreateContextVirtual(&Cc);
    if (Nt == (NTSTATUS)0xC000000DL && Aff == 1) {
      Aff = 0;
      continue;
    }
    break;
  }
  A->hContext = Cc.hContext;
  return Nt;
}

/* ---- 命令缓冲 -------------------------------------------------------------------------------------------------- */

/* 等分页栅栏到 Value。D3DKMTMapGpuVirtualAddress 回 STATUS_PENDING 时映射只排进了分页队列，要等
   PagingFenceValue 在设备的分页栅栏上到点，GPU 才能使用这段地址（见 design.md 的"映射返回 STATUS_PENDING 时"）。
   句柄 hPagingSync 是建分页队列时返回的 monitored fence，用带事件的异步等待，上限 VP_PAGING_MS。
   返回 1 = 到点；0 = 调用被拒或超时，两种情况都写出 nt 或当前栅栏值。 */
static int
PageFenceWait (APP *A, UINT64 Value)
{
  D3DKMT_WAITFORSYNCHRONIZATIONOBJECTFROMCPU W;
  HANDLE   Ev;
  NTSTATUS Nt;
  DWORD    Wr;

  Ev = CreateEventA(NULL, TRUE, FALSE, NULL);
  if (Ev == NULL) {
    Info("cmdbuf: CreateEvent failed: gle=%lu", GetLastError());
    return 0;
  }
  memset(&W, 0, sizeof(W));
  W.hDevice = A->hDevice;
  W.ObjectCount = 1;
  W.ObjectHandleArray = &A->hPagingSync;
  W.FenceValueArray = &Value;
  W.hAsyncEvent = Ev;
  W.Flags.Value = 0;
  Nt = D3DKMTWaitForSynchronizationObjectFromCpu(&W);
  if (Nt != 0) {
    Info("cmdbuf: D3DKMTWaitForSynchronizationObjectFromCpu(fence %llu) failed: nt=%s",
         (unsigned long long)Value, NtStr(Nt));
    CloseHandle(Ev);
    return 0;
  }
  Wr = WaitForSingleObject(Ev, VP_PAGING_MS);
  if (Wr != WAIT_OBJECT_0) {
    Info("cmdbuf: the mapping did not finish within %u ms (paging fence %llu, now %llu)", VP_PAGING_MS,
         (unsigned long long)Value, (unsigned long long)*A->FenceCpu);
    /* 超时那次内核的异步等待还挂着事件，不关（与 tools/kmtsmoke.c 的 WaitFence 同法） */
    return 0;
  }
  CloseHandle(Ev);
  return 1;
}

/* 建一块 64 KiB 的分配当命令缓冲：建分页队列 → 建分配 → 映射 GPU 虚拟地址 → 等映射完成 → Lock2 锁住并清零。
   这块不驻留：视频单元不读它，系统的提交入口只要一个 GPU 虚拟地址，内容全 0。只映射、锁住而不驻留时 VidMm 不写
   页表项，单元要读的分配必须另做 D3DKMTMakeResident（vdecprobe_dec.h 的 VpdBlockCreate）。
   任何一步失败返回 0，调用方把 cmdbuf 判 FAIL 并不执行测试组：没有命令缓冲时每次提交都带 0 字节，
   到不了驱动，测试组都没有可判的东西。 */
static int
CmdSetup (APP *A)
{
  D3DKMT_CREATEPAGINGQUEUE    Pq;
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  D3DKMT_LOCK2                L;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;

  memset(&Pq, 0, sizeof(Pq));
  Pq.hDevice = A->hDevice;
  Pq.Priority = D3DDDI_PAGINGQUEUE_PRIORITY_NORMAL;
  Pq.PhysicalAdapterIndex = 0;
  Nt = D3DKMTCreatePagingQueue(&Pq);
  if (Nt != 0 || Pq.hPagingQueue == 0 || Pq.FenceValueCPUVirtualAddress == NULL) {
    Info("cmdbuf: D3DKMTCreatePagingQueue failed: nt=%s hPagingQueue=0x%X fence=%p", NtStr(Nt),
         (unsigned)Pq.hPagingQueue, Pq.FenceValueCPUVirtualAddress);
    return 0;
  }
  A->hPagingQueue = Pq.hPagingQueue;
  A->hPagingSync = Pq.hSyncObject;
  A->FenceCpu = (volatile UINT64 *)Pq.FenceValueCPUVirtualAddress;

  memset(&P, 0, sizeof(P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | 0x56440000ull;   /* 'VD'，只作诊断 */
  P.Size = VP_CMD_BYTES;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof(P);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2(&Ca);
  if (Nt != 0 || Ai.hAllocation == 0) {
    Info("cmdbuf: D3DKMTCreateAllocation2(%u bytes) failed: nt=%s hAllocation=0x%X", VP_CMD_BYTES, NtStr(Nt),
         (unsigned)Ai.hAllocation);
    return 0;
  }
  A->hCmdAlloc = Ai.hAllocation;

  memset(&M, 0, sizeof(M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = A->hCmdAlloc;
  M.SizeInPages = VP_CMD_BYTES / VP_PAGE_BYTES;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if (Nt == STATUS_PENDING && M.VirtualAddress != 0) {
    /* 映射已排进分页队列，地址已给出，但要用之前必须等 PagingFenceValue 到点（见本函数末尾的等待） */
    Info("cmdbuf: D3DKMTMapGpuVirtualAddress(%u pages) is queued: nt=%s va=0x%llX paging_fence=%llu",
         (unsigned)M.SizeInPages, NtStr(Nt), (unsigned long long)M.VirtualAddress,
         (unsigned long long)M.PagingFenceValue);
  } else if (Nt != 0 || M.VirtualAddress == 0) {
    Info("cmdbuf: D3DKMTMapGpuVirtualAddress(%u pages) failed: nt=%s va=0x%llX", (unsigned)M.SizeInPages,
         NtStr(Nt), (unsigned long long)M.VirtualAddress);
    return 0;
  }
  if (M.PagingFenceValue != 0u) {
    if (PageFenceWait(A, M.PagingFenceValue) == 0) {
      return 0;
    }
  }
  A->CmdVa = M.VirtualAddress;

  memset(&L, 0, sizeof(L));
  L.hDevice = A->hDevice;
  L.hAllocation = A->hCmdAlloc;
  Nt = D3DKMTLock2(&L);
  if (Nt != 0 || L.pData == NULL) {
    Info("cmdbuf: D3DKMTLock2 failed: nt=%s pData=%p", NtStr(Nt), L.pData);
    return 0;
  }
  A->CmdCpu = L.pData;
  memset(A->CmdCpu, 0, VP_CMD_BYTES);              /* 视频单元不读它，清零只为让内容确定 */
  Info("cmdbuf: va=0x%llX size=%u, locked (the unit does not read it)", (unsigned long long)A->CmdVa, VP_CMD_BYTES);
  return 1;
}

/* 命令缓冲的收尾：解锁 → 销毁分配 → 销毁分页队列。销毁上下文与设备之前调用 */
static void
CmdTeardown (APP *A)
{
  D3DKMT_UNLOCK2           U;
  D3DKMT_DESTROYALLOCATION2 Da;
  D3DDDI_DESTROYPAGINGQUEUE Dq;
  D3DKMT_HANDLE             hAlloc;

  if (A->hCmdAlloc != 0) {
    if (A->CmdCpu != NULL) {
      memset(&U, 0, sizeof(U));
      U.hDevice = A->hDevice;
      U.hAllocation = A->hCmdAlloc;
      (void)D3DKMTUnlock2(&U);
      A->CmdCpu = NULL;
    }
    hAlloc = A->hCmdAlloc;
    memset(&Da, 0, sizeof(Da));
    Da.hDevice = A->hDevice;
    Da.phAllocationList = &hAlloc;
    Da.AllocationCount = 1;
    (void)D3DKMTDestroyAllocation2(&Da);
    A->hCmdAlloc = 0;
  }
  if (A->hPagingQueue != 0) {
    memset(&Dq, 0, sizeof(Dq));
    Dq.hPagingQueue = A->hPagingQueue;
    (void)D3DKMTDestroyPagingQueue(&Dq);
    A->hPagingQueue = 0;
    A->hPagingSync = 0;
  }
}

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

/* ---- -dump：固定假地址、不碰 GPU ------------------------------------------------------------------------------- */

typedef struct {
  uint64_t          StreamGpu;
  uint64_t          PrivGpu;
  uint64_t          RcbGpu;
  uint32_t          LumaGpu[VPD_MAX_SURFACES];
  uint32_t          ColmvGpu[VPD_MAX_SURFACES];
  uint32_t          Stride;
  uint32_t          SurfaceCount;
  VCODEC_LAYOUT     Layout;
} VP_DUMP_BLOCK;

static uint64_t
VpAlignUp (uint64_t Value, uint64_t Align)
{
  return (Value + Align - 1u) / Align * Align;
}

/* 按库的布局给这一段分配假地址。码流、私有表、行缓冲各一块，每个表面一块（亮度与 colmv 在同一块里，
   colmv 在亮度数据之后按 128 字节对齐）。地址从 0x20000000 起，每块之间按 4 KiB 对齐。 */
static int
VpDumpBlocks (VP_PLAN *Plan, VP_DUMP_BLOCK *B, const char **Why)
{
  VCODEC_LAYOUT_ERROR Le;
  uint64_t            Cursor = VP_DUMP_BASE;
  uint64_t            ColmvOff;
  uint64_t            ByteWidth;
  uint32_t            I;

  memset(B, 0, sizeof(*B));
  /* 表面的一行字节数按位深算：8 位是编码宽，10 位按 RK 紧凑 10 位（4 个样本占 5 字节），再按
     64 对齐。与 -h264 -file 建缓冲（VpdDecInit）同一算式；库按同一口径核 OutputStride。 */
  ByteWidth = (Plan->Sps.BitDepthLumaMinus8 == 2u) ? (((uint64_t)Plan->Width * 10u + 7u) / 8u)
                                                   : (uint64_t)Plan->Width;
  B->Stride = (uint32_t)(((ByteWidth + 63u) / 64u) * 64u);
  if (vcodec_layout(Plan->Width, Plan->Height, B->Stride,
                    (Plan->Sps.FrameMbsOnlyFlag != 0u) ? 1u : 0u,
                    Plan->MaxStreamBytes, &B->Layout, &Le) != VCODEC_LAYOUT_OK) {
    VpWhy("the library refused the buffer layout: %s = %u (%s)", (Le.Field != NULL) ? Le.Field : "?",
          Le.Value, vcodec_layout_reason_name(Le.Code));
    *Why = g_why;
    return 0;
  }
  B->SurfaceCount = Plan->SurfaceCount;
  if ((B->SurfaceCount == 0u) || (B->SurfaceCount > VPD_MAX_SURFACES)) {
    VpWhy("the stream needs %u surfaces, the probe holds at most %u", B->SurfaceCount, VPD_MAX_SURFACES);
    *Why = g_why;
    return 0;
  }
  B->StreamGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.StreamSize, VPD_PAGE_BYTES);
  B->PrivGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.Priv.Size, VPD_PAGE_BYTES);
  B->RcbGpu = Cursor;
  Cursor += VpAlignUp(B->Layout.RcbSize, VPD_PAGE_BYTES);
  ColmvOff = VpAlignUp(B->Layout.Surface.Size, VPD_SURFACE_ALIGN);
  for (I = 0u; I < B->SurfaceCount; I++) {
    B->LumaGpu[I] = (uint32_t)Cursor;
    B->ColmvGpu[I] = (uint32_t)(Cursor + ColmvOff);
    Cursor += VpAlignUp(ColmvOff + B->Layout.ColmvSize, VPD_PAGE_BYTES);
  }
  if (Cursor >= VPD_TOP_ADDRESS) {
    *Why = "the fake addresses run past 0xFFE00000";
    return 0;
  }
  return 1;
}

/* 三张私有表的地址寄存器（写表里的字节偏移）：H.264 与 HEVC 共用同一组。 */
#define VP_MEM_REG_SPSPPS  0x284u   /* reg161：SPS/PPS 格 */
#define VP_MEM_REG_RPS     0x28Cu   /* reg163：初始参考表 */
#define VP_MEM_REG_SCALING 0x2D0u   /* reg180：缩放表 */

/* -mem 的块图：一块一行，写在该段第一帧的 DUMP 行之前。Block 是块名，Gpu 是这块的假地址，
   Size 是交给库的字节数（不含按 4 KiB 取整的尾部）。各块按地址升序写，互不重叠。 */
static void
VpMemMap (const char *Seg, const char *Block, uint64_t Gpu, uint64_t Size)
{
  printf ("DUMPMAP %s: block %s gpu=0x%llX size=%llu\n", Seg, Block, (unsigned long long)Gpu,
          (unsigned long long)Size);
}

/* -mem 的一张私有表：先写表头一行，再按每行 64 字节写十六进制（最后一行可短，起点从 +0x0 起连续）。
   Reg 是指向这张表的地址寄存器的字节偏移，Off 是该寄存器的取值减去所在块的基址，Data 是表的
   内容，Bytes 是长度。CRC32 与摘要行同一算法（VpdCrcUpdate）。 */
static void
VpMemTable (const char *Seg, uint32_t Frame, const char *Table, uint32_t Reg,
            uint64_t Off, const uint8_t *Data, uint32_t Bytes)
{
  static const char k_hex[] = "0123456789ABCDEF";
  char                Hex[129];
  uint32_t            I;
  uint32_t            J;

  printf ("DUMPMEM %s frame %u: table %s reg=0x%03X off=0x%llX bytes=%u crc=0x%08X\n", Seg, Frame, Table, Reg,
          (unsigned long long)Off, Bytes, VpdCrcUpdate (0xFFFFFFFFu, Data, (size_t)Bytes) ^ 0xFFFFFFFFu);
  for (I = 0u; I < Bytes; I += 64u) {
    uint32_t N = ((Bytes - I) < 64u) ? (Bytes - I) : 64u;

    for (J = 0u; J < N; J++) {
      Hex[J * 2u] = k_hex[(Data[I + J] >> 4) & 0x0Fu];
      Hex[J * 2u + 1u] = k_hex[Data[I + J] & 0x0Fu];
    }
    Hex[N * 2u] = '\0';
    printf ("DUMPMEM %s frame %u: table %s +0x%X %s\n", Seg, Frame, Table, I, Hex);
  }
}

/* 写表里某个寄存器的取值；写表里没有这一条时给 0（这一帧不写这个寄存器，硬件不读它）。 */
static uint32_t
VpMemRegValue (const RKG_VID_SUB_PRIV *Sp, uint32_t Reg)
{
  uint32_t I;

  for (I = 0u; I < Sp->Count; I++) {
    if (Sp->Entry[I].Reg == Reg) {
      return Sp->Entry[I].Value;
    }
  }
  return 0u;
}

/* -mem：H.264 一帧的三张私有表。SpsPps、Rps 与 Scaling 各在自己的块内偏移处；地址寄存器取值
   非 0 的那张才写（地址为 0 时硬件不读这张表）。 */
static void
VpMemH264 (const char *Seg, uint32_t Frame, const RKG_VID_SUB_PRIV *Sp, const VP_DUMP_BLOCK *B,
            const uint8_t *PrivCpu)
{
  uint32_t Value;

  Value = VpMemRegValue (Sp, VP_MEM_REG_SPSPPS);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "spspps", VP_MEM_REG_SPSPPS, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.SpsPpsOffset, VCODEC_LAYOUT_SPSPPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_RPS);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "rps", VP_MEM_REG_RPS, Value - B->PrivGpu, PrivCpu + B->Layout.Priv.RpsOffset,
                VCODEC_LAYOUT_RPS_SIZE);
  }
  Value = VpMemRegValue (Sp, VP_MEM_REG_SCALING);
  if (Value != 0u) {
    VpMemTable (Seg, Frame, "scaling", VP_MEM_REG_SCALING, Value - B->PrivGpu,
                PrivCpu + B->Layout.Priv.ScalingOffset, VCODEC_LAYOUT_SCALING_SIZE);
  }
}

/* C 数组里的十六进制字节。每行 16 个。 */
static void
VpCBytes (FILE *F, const uint8_t *Data, size_t Bytes, const char *Indent)
{
  size_t I;

  for (I = 0u; I < Bytes; I++) {
    if ((I % 16u) == 0u) {
      fprintf(F, "%s", Indent);
    }
    fprintf(F, "0x%02X%s", (unsigned)Data[I], (I + 1u == Bytes) ? "" : ",");
    if (((I + 1u) % 16u) == 0u) {
      fprintf(F, "\n");
    }
  }
  if ((Bytes % 16u) != 0u) {
    fprintf(F, "\n");
  }
}

/* 把这一段的地址与每帧的 DXVA、写表写成 C 数组。主机单测按这些数组重建库的输入。 */
static void
VpDumpWriteC (FILE *F, VP_PLAN *Plan, const VP_DUMP_BLOCK *B)
{
  uint32_t I;
  uint32_t J;
  uint32_t MaxSlices = 1u;

  for (I = 0u; I < Plan->FrameCount; I++) {
    if (Plan->Frame[I].SliceCount > MaxSlices) {
      MaxSlices = Plan->Frame[I].SliceCount;
    }
  }
  fprintf(F, "/* %s：%ux%u，%u 帧，地址从 0x%llX 起；每帧的码流长度见 stream_bytes。 */\n",
          Plan->Name, Plan->Width, Plan->Height, Plan->FrameCount, (unsigned long long)VP_DUMP_BASE);
  fprintf(F, "static const uint32_t k_dump_%s_stream_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->StreamGpu);
  fprintf(F, "static const uint32_t k_dump_%s_priv_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->PrivGpu);
  fprintf(F, "static const uint32_t k_dump_%s_rcb_gpu = 0x%08Xu;\n", Plan->CTag, (unsigned)B->RcbGpu);
  fprintf(F, "static const uint32_t k_dump_%s_stride = %uu;\n", Plan->CTag, B->Stride);
  fprintf(F, "static const uint32_t k_dump_%s_output_height = %uu;\n", Plan->CTag, B->Layout.Surface.Height);
  fprintf(F, "static const uint32_t k_dump_%s_priv_size = %uu;\n", Plan->CTag, (unsigned)B->Layout.Priv.Size);
  fprintf(F, "static const uint32_t k_dump_%s_rcb_size = %uu;\n", Plan->CTag, (unsigned)B->Layout.RcbSize);
  fprintf(F, "static const uint32_t k_dump_%s_surface_count = %uu;\n", Plan->CTag, B->SurfaceCount);
  fprintf(F, "static const uint32_t k_dump_%s_luma_gpu[] = {", Plan->CTag);
  for (I = 0u; I < B->SurfaceCount; I++) {
    fprintf(F, " 0x%08Xu%s", (unsigned)B->LumaGpu[I], (I + 1u == B->SurfaceCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint32_t k_dump_%s_colmv_gpu[] = {", Plan->CTag);
  for (I = 0u; I < B->SurfaceCount; I++) {
    fprintf(F, " 0x%08Xu%s", (unsigned)B->ColmvGpu[I], (I + 1u == B->SurfaceCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint32_t k_dump_%s_stream_bytes[] = {", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, " %uu%s", Plan->Frame[I].Bytes, (I + 1u == Plan->FrameCount) ? "" : ",");
  }
  fprintf(F, " };\n");
  fprintf(F, "static const uint16_t k_dump_%s_slice_count[] = {", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, " %uu%s", Plan->Frame[I].SliceCount, (I + 1u == Plan->FrameCount) ? "" : ",");
  }
  fprintf(F, " };\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_pic[][sizeof (DXVA_PicParams_H264)] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Pic, sizeof(Plan->Frame[I].Pic), "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_qm[][sizeof (DXVA_Qmatrix_H264)] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Qm, sizeof(Plan->Frame[I].Qm), "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_slices[][%u][sizeof (DXVA_Slice_H264_Short)] = {\n", Plan->CTag,
          MaxSlices);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    for (J = 0u; J < Plan->Frame[I].SliceCount; J++) {
      fprintf(F, "    { /* slice %u */\n", J);
      VpCBytes(F, (const uint8_t *)&Plan->Frame[I].Slices[J], sizeof(Plan->Frame[I].Slices[J]), "      ");
      fprintf(F, "    },\n");
    }
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_table[][RKG_VID_SUB_PRIV_SIZE] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, Plan->Frame[I].Table, RKG_VID_SUB_PRIV_SIZE, "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n");

  fprintf(F, "\nstatic const uint8_t k_dump_%s_spspps[][VCODEC_H264_SPSPPS_CELL_SIZE] = {\n", Plan->CTag);
  for (I = 0u; I < Plan->FrameCount; I++) {
    fprintf(F, "  { /* frame %u */\n", I);
    VpCBytes(F, Plan->Frame[I].SpsPps, VCODEC_H264_SPSPPS_CELL_SIZE, "    ");
    fprintf(F, "  },\n");
  }
  fprintf(F, "};\n\n");
}

/* -dump 的一段：假地址上调用库出写表，打印每帧的 DXVA 与写表；C 非空时另写成数组；Mem 非 0 时
   另写块图与三张私有表。返回 1 = 全部成功 */
static int
VpDumpPlan (VP_PLAN *Plan, FILE *C, int Mem)
{
  VP_DUMP_BLOCK              B;
  VCODEC_H264_BUILD_IN       Bi;
  VCODEC_H264_ERROR          He;
  RKG_VID_SUB_PRIV           Sp;
  VCODEC_H264_SURFACE        Surfaces[VCODEC_H264_SURFACE_COUNT];
  uint8_t                   *PrivCpu;
  const char                *Why = "";
  char                       Name[96];
  uint32_t                   I;
  uint32_t                   J;
  uint32_t                   AddrCount;
  int                        Ok = 1;

  if (VpDumpBlocks(Plan, &B, &Why) == 0) {
    Info("dump: %s: %s", Plan->Name, Why);
    return 0;
  }
  if (Mem != 0) {
    /* 块图：码流、私有表、行缓冲各一块，每块表面一块（亮度与色度之后是它自己的 colmv）。 */
    char     BlockName[32];
    uint64_t ColmvOff = VpAlignUp(B.Layout.Surface.Size, VPD_SURFACE_ALIGN);

    VpMemMap(Plan->Name, "stream", B.StreamGpu, B.Layout.StreamSize);
    VpMemMap(Plan->Name, "priv", B.PrivGpu, B.Layout.Priv.Size);
    VpMemMap(Plan->Name, "rcb", B.RcbGpu, B.Layout.RcbSize);
    for (I = 0u; I < B.SurfaceCount; I++) {
      snprintf(BlockName, sizeof(BlockName), "surface[%u]", I);
      VpMemMap(Plan->Name, BlockName, B.LumaGpu[I], ColmvOff + B.Layout.ColmvSize);
    }
  }
  PrivCpu = (uint8_t *)calloc(1u, (size_t)B.Layout.Priv.Size);
  if (PrivCpu == NULL) {
    Info("dump: %s: calloc(%u) failed for the private table", Plan->Name, (unsigned)B.Layout.Priv.Size);
    return 0;
  }
  if (vcodec_h264_priv_init(PrivCpu, (uint32_t)B.Layout.Priv.Size, &He) != VCODEC_H264_OK) {
    Info("dump: %s: vcodec_h264_priv_init refused %s = %u (%s)", Plan->Name,
         (He.Field != NULL) ? He.Field : "?", He.Value, vcodec_h264_reason_name(He.Code));
    free(PrivCpu);
    return 0;
  }
  memset(Surfaces, 0, sizeof(Surfaces));
  for (I = 0u; I < B.SurfaceCount; I++) {
    Surfaces[I].LumaGpu = B.LumaGpu[I];
    Surfaces[I].ColmvGpu = B.ColmvGpu[I];
    Surfaces[I].FieldCoded = 0u;
    Surfaces[I].ColmvValid = 1u;
  }
  for (I = 0u; I < Plan->FrameCount; I++) {
    VP_PICTURE *P = &Plan->Frame[I];

    memset(&Bi, 0, sizeof(Bi));
    Bi.Pic = &P->Pic;
    Bi.Qm = &P->Qm;
    Bi.Slices = P->Slices;
    Bi.SliceCount = P->SliceCount;
    Bi.StreamGpu = (uint32_t)B.StreamGpu;
    Bi.StreamCpu = P->Data;
    Bi.StreamLength = P->Bytes;
    Bi.StreamCapacity = (P->Bytes + 15u) & ~15u;  /* VpStorePicture 按 16 字节取整分配 */
    Bi.Surfaces = Surfaces;
    Bi.OutputStride = B.Layout.Surface.Stride;
    Bi.OutputHeight = B.Layout.Surface.Height;
    Bi.PrivGpu = (uint32_t)B.PrivGpu;
    Bi.PrivCpu = PrivCpu;
    Bi.RcbGpu = (uint32_t)B.RcbGpu;
    Bi.ResvStart = VP_DUMP_RESV_START;
    Bi.ResvSize = VP_DUMP_RESV_SIZE;
    Bi.TimeoutThreshold = 0u;
    snprintf(Name, sizeof(Name), "dump-%s-%u", Plan->Name, I);
    /* 本探针不给灰色表面（上面把 Bi 整块清 0），没有可用参考时错误参考是当前帧，写表与三参数
       接口时相同；Out 报出的错误参考类别本探针不用，传 NULL */
    if (vcodec_h264_build(&Bi, &Sp, NULL, &He) != VCODEC_H264_OK) {
      char Why2[512];
      snprintf(Why2, sizeof(Why2), "library refused %s = %u (%s)", (He.Field != NULL) ? He.Field : "?", He.Value,
               vcodec_h264_reason_name(He.Code));
      Test(Name, 0, Why2);
      Ok = 0;
      continue;
    }
    memcpy(P->Table, &Sp, RKG_VID_SUB_PRIV_SIZE);
    memcpy(P->SpsPps, PrivCpu + B.Layout.Priv.SpsPpsOffset, VCODEC_H264_SPSPPS_CELL_SIZE);
    AddrCount = 0u;
    for (J = 0u; J < Sp.Count; J++) {
      if ((Sp.Entry[J].Flags & RKG_VID_REG_F_IOVA) != 0u) {
        AddrCount++;
      }
    }
    printf("DUMP %s frame %u: %ux%u frame_num=%u poc=%d idr=%u slice_type=%u slices=%u; "
           "frame_mbs_only=%u entropy=%u transform_8x8=%u chroma=%u bit_depth=%u/%u\n",
           Plan->Name, I, Plan->Width, Plan->Height, (unsigned)P->Pic.frame_num, P->Poc, P->Idr, P->Kind,
           P->SliceCount,
           (unsigned)P->Pic.frame_mbs_only_flag, (unsigned)P->Pic.entropy_coding_mode_flag,
           (unsigned)P->Pic.transform_8x8_mode_flag, (unsigned)P->Pic.chroma_format_idc,
           (unsigned)P->Pic.bit_depth_luma_minus8, (unsigned)P->Pic.bit_depth_chroma_minus8);
    printf("DUMP %s frame %u: curr index=%u associated=%u, field=%u mbaff=%u ref_pic=%u qp=%d; "
           "curr_field_order_cnt=%d/%d, num_ref_frames=%u\n",
           Plan->Name, I, (unsigned)P->Pic.CurrPic.Index7Bits, (unsigned)P->Pic.CurrPic.AssociatedFlag,
           (unsigned)P->Pic.field_pic_flag, (unsigned)P->Pic.MbaffFrameFlag, (unsigned)P->Pic.RefPicFlag,
           (int)P->Pic.pic_init_qp_minus26, P->Pic.CurrFieldOrderCnt[0], P->Pic.CurrFieldOrderCnt[1],
           (unsigned)P->Pic.num_ref_frames);
    for (J = 0u; J < 16u; J++) {
      if (P->Pic.RefFrameList[J].bPicEntry != 0xFFu) {
        printf("DUMP %s frame %u: ref[%u] index=%u long=%u frame_num=%u poc=%d/%d\n", Plan->Name, I, J,
               (unsigned)P->Pic.RefFrameList[J].Index7Bits, (unsigned)P->Pic.RefFrameList[J].AssociatedFlag,
               (unsigned)P->Pic.FrameNumList[J], P->Pic.FieldOrderCntList[J][0], P->Pic.FieldOrderCntList[J][1]);
      }
    }
    printf("DUMP %s frame %u: used_ref_flags=0x%08X\n", Plan->Name, I, (unsigned)P->Pic.UsedForReferenceFlags);
    for (J = 0u; J < 6u; J++) {
      uint32_t K;
      printf("DUMP %s frame %u: qmatrix 4x4[%u]=", Plan->Name, I, J);
      for (K = 0u; K < 16u; K++) {
        printf(" %u", (unsigned)P->Qm.bScalingLists4x4[J][K]);
      }
      printf("\n");
    }
    for (J = 0u; J < 2u; J++) {
      uint32_t K;
      printf("DUMP %s frame %u: qmatrix 8x8[%u]=", Plan->Name, I, J);
      for (K = 0u; K < 64u; K++) {
        printf(" %u", (unsigned)P->Qm.bScalingLists8x8[J][K]);
      }
      printf("\n");
    }
    for (J = 0u; J < P->SliceCount; J++) {
      printf("DUMP %s frame %u: slice[%u] offset=%u bytes=%u bad_chopping=%u\n", Plan->Name, I, J,
             (unsigned)P->Slices[J].BSNALunitDataLocation, (unsigned)P->Slices[J].SliceBytesInBuffer,
             (unsigned)P->Slices[J].wBadSliceChopping);
    }
    printf("DUMP %s frame %u: entries=%u addresses=%u\n", Plan->Name, I, (unsigned)Sp.Count, AddrCount);
    for (J = 0u; J < Sp.Count; J++) {
      printf("DUMP %s frame %u: entry %u reg=0x%03X flags=0x%04X value=0x%08X\n", Plan->Name, I, J,
             (unsigned)Sp.Entry[J].Reg, (unsigned)Sp.Entry[J].Flags, (unsigned)Sp.Entry[J].Value);
    }
    if (Mem != 0) {
      VpMemH264(Plan->Name, I, &Sp, &B, PrivCpu);
    }
    Test(Name, 1, "");
  }
  free(PrivCpu);
  if ((C != NULL) && (Ok != 0)) {
    VpDumpWriteC(C, Plan, &B);
  }
  return Ok;
}

/* ---- 两组：I_PCM 与 MF 向量 ------------------------------------------------------------------------------------- */

/* 重建设备与视频上下文；定义在 -fault 一组那里，两组在一段开始之前也用它（A->DeviceLost） */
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

/* 本组里提交侧检查拒绝的次数（原因码 12，RKG_VID_REJ_IOVA_MAP）：RunFaultGroup 开始清零，VpBadAddrFrame 命中时加一。
   两次坏帧都被拒绝时整轮日志里一行页错误中断行都不会有，"同一原因只写第一次"的去重判不了（不是缺陷）。 */
static uint32_t g_faultRefused = 0u;

/* VpUnmappedScan 的走表回调：经 Escape 0xE02 走 A 所属进程的页表（VpdPtWalk 在 vdecprobe_dec.h，发不出去时它写 INFO）。 */
static int
VpPtWalkEsc (void *Ctx, uint64_t Va, rkgpu_pt_walk_out *Out)
{
  return VpdPtWalk((APP *)Ctx, Va, Out);
}

/* 各故障组（-fault、-av1fault、-mcorefault、-rga3fault、-iep2fault）取肇事地址的唯一入口：在
   [MinAddress, 0xFFE00000) 里找一个 0xE02 核实没有映射的地址（判读规则见 VpUnmappedScan 与 VpPtJudge）。
   这一段在映射范围内（分配都映射在这个区间），页表里又没有项，作业访问它就会出页错误。调用前本进程的
   全部块要已映射、驻留并核对过页表。*Flags、*Levels（可为 NULL）回写最后一次读到的出参，供调用方的
   INFO 行。结论写一行 INFO；没找到时写出最后一次的出参与各类计数。返回 1 = 找到。 */
static int
VpFindUnmapped (APP *A, uint64_t MinAddress, uint64_t *Bad, uint32_t *Flags, uint32_t *Levels)
{
  VP_UNMAPPED_SCAN S;
  int              Found = VpUnmappedScan(VpPtWalkEsc, A, MinAddress, VPD_TOP_ADDRESS, &S);

  *Bad = S.Bad;
  if (Flags != NULL) {
    *Flags = S.Last.flags;
  }
  if (Levels != NULL) {
    *Levels = S.Last.levels;
  }
  switch (S.Result) {
  case VP_UNMAPPED_FOUND:
    Info("fault: bad address 0x%llX is in the mapping range [0x%llX, 0x%llX) and has no mapping "
         "(0xE02 PT_WALK root 0x%llX flags 0x%08X levels %u desc 0x%llX 0x%llX 0x%llX 0x%llX; %u slot(s) above it "
         "mapped, %u could not be judged)", (unsigned long long)S.Bad, (unsigned long long)MinAddress,
         (unsigned long long)VPD_TOP_ADDRESS, (unsigned long long)S.Last.root_pa, (unsigned)S.Last.flags,
         (unsigned)S.Last.levels, (unsigned long long)S.Last.desc[0], (unsigned long long)S.Last.desc[1],
         (unsigned long long)S.Last.desc[2], (unsigned long long)S.Last.desc[3], (unsigned)S.Mapped,
         (unsigned)S.Unknown);
    break;
  case VP_UNMAPPED_NO_ROOM:
    Info("fault: the mapping range starts at 0x%llX, too close to 0x%llX: there is no 2 MiB slot for an unmapped "
         "address", (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS);
    break;
  case VP_UNMAPPED_NO_WALK:
    Info("fault: Escape 0xE02 PT_WALK could not be sent for 0x%llX (see the INFO line above); no address can be "
         "verified as unmapped", (unsigned long long)S.LastVa);
    break;
  default:
    Info("fault: none of the %u 2 MiB slot(s) tried in [0x%llX, 0x%llX) can be used: %u mapped, %u could not be "
         "judged; the last one, 0x%llX, reads root 0x%llX flags 0x%08X levels %u%s", (unsigned)S.Tried,
         (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS, (unsigned)S.Mapped,
         (unsigned)S.Unknown, (unsigned long long)S.LastVa, (unsigned long long)S.Last.root_pa,
         (unsigned)S.Last.flags, (unsigned)S.Last.levels,
         (S.Last.levels == 0u) ? " (levels 0: the root page table of this process is not known yet, so the walk "
                                 "did not run; no mapping of this process had been executed before the walk)" : "");
    break;
  }
  return Found;
}

/* 统计文本里 "video: group <组号> <原因> at iova ..." 的行，按 (组号, 原因) 去重。
   IOMMU 有两组，同一原因在两组上各写一行是正常的；只有同一组对同一原因写了不止一行，才算违反
   "同一原因只写第一次"。返回匹配的行数；*Groups 回写不同组号的个数，*Dup 回写同一组号与同一原因
   重复出现的行数。行里没有进程号：这一行是设备级的读数。 */
static uint32_t
VpGroupReasonLines (const char *Text, const char *Reason, uint32_t *Groups, uint32_t *Dup)
{
  enum { MAX_GROUPS = 32 };
  unsigned long Seen[MAX_GROUPS];
  uint32_t      SeenCount = 0u;
  uint32_t      Lines = 0u;
  const char   *Head = "video: group ";
  const char   *P = Text;

  *Groups = 0u;
  *Dup = 0u;
  while ((P != NULL) && (*P != '\0')) {
    const char *End = strchr(P, '\n');
    size_t      Len = (End != NULL) ? (size_t)(End - P) : strlen(P);
    char        Buf[512];
    size_t      N = (Len < sizeof(Buf) - 1u) ? Len : sizeof(Buf) - 1u;

    memcpy(Buf, P, N);
    Buf[N] = '\0';
    if ((strstr(Buf, Head) != NULL) && (strstr(Buf, Reason) != NULL)) {
      const char   *Num = strstr(Buf, Head) + strlen(Head);
      unsigned long Gid = strtoul(Num, NULL, 10);
      uint32_t      I;
      int           SeenBefore = 0;

      Lines++;
      for (I = 0u; I < SeenCount; I++) {
        if (Seen[I] == Gid) {
          SeenBefore = 1;
          break;
        }
      }
      if (SeenBefore != 0) {
        (*Dup)++;
      } else {
        if (SeenCount < (uint32_t)MAX_GROUPS) {
          Seen[SeenCount++] = Gid;
        }
        (*Groups)++;
      }
    }
    if (End == NULL) {
      break;
    }
    P = End + 1;
  }
  return Lines;
}

/* 读日志直到本步里出现同一行同时含 Head 与 Tail 的文本（RequirePid 时还要带本进程 pid），上限 Ms 毫秒。
   返回 1 = 找到，*Hit 指向 A->Step 里的那一行；0 = 到上限还没有。 */
static int
VpWaitStepLine (APP *A, const char *Head, const char *Tail, int RequirePid, DWORD Ms, const char **Hit)
{
  DWORD Deadline = GetTickCount() + Ms;

  *Hit = NULL;
  for (;;) {
    (void)StepRead(A);
    *Hit = LineFind(A, A->Step, Head, Tail, RequirePid);
    if (*Hit != NULL) {
      return 1;
    }
    if ((long)(Deadline - GetTickCount()) <= 0) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  return 0;
}

/* 把一行日志的控制字符换成 '.' 后拷进调用方的缓冲（A->Step 之后还会增长，指针不能留着）。 */
static void
VpCopyLine (const char *Line, char *Dest, size_t Cap)
{
  const char *One = OneLine(Line);

  snprintf(Dest, Cap, "%s", One);
}

/* 一个没有映射的输出表面地址：改当前表面的两项地址，跑一帧，再从本步日志里取页错误行。
   R 里留下提交、栅栏与 0xE08 的读数；PfLine 是驱动写下的页错误行原文；失败时 Why 写出是哪一步、
   带该步的读数。返回 1 = 提交成功、栅栏到点，并且这一笔被安全地拒了：驱动写了页错误行（单元读到没有映射的
   页），或者在提交入口就拒收（原因码 12，RKG_VID_REJ_IOVA_MAP，单元根本没有读那一页）。两种受理方式都算
   “没有映射的地址不被受理”，判据相同。 */
static int
VpBadAddrFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, uint64_t Bad, const char *Tag, VPD_FRAME_RESULT *R,
                char *PfLine, size_t PfCap, char *Why, size_t WhyCap)
{
  VPD_FRAME_IN       In;
  VCODEC_H264_SURFACE Saved;
  uint32_t            Idx;
  const char         *Hit = NULL;
  int                 Refused;
  int                 Kind;

  memset(R, 0, sizeof(*R));
  PfLine[0] = '\0';
  Why[0] = '\0';
  Refused = 0;
  Kind = VP_BAD_KIND_MISSING;
  Idx = (uint32_t)P->Pic.CurrPic.Index7Bits;
  if (Idx >= D->SurfaceCount) {
    Info("%s: surface index %u is out of range (only %u surfaces are allocated)", Tag, Idx, D->SurfaceCount);
    snprintf(Why, WhyCap, "surface index %u is out of range (only %u surfaces are allocated)", Idx, D->SurfaceCount);
    return 0;
  }
  Saved = D->Surfaces[Idx];
  D->Surfaces[Idx].LumaGpu = (uint32_t)Bad;
  D->Surfaces[Idx].ColmvGpu = (uint32_t)Bad;
  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 0u;
  (void)VpdDecFrame(A, D, &In, R);
  D->Surfaces[Idx] = Saved;
  if (R->BuildCode != 0u) {
    Info("%s: the library refused the frame before the submission: %s = %u (%s)", Tag,
         (R->Field != NULL) ? R->Field : "?", R->FieldValue, vcodec_h264_reason_name(R->BuildCode));
    snprintf(Why, WhyCap, "the library refused the frame before the submission: %s = %u (%s)",
             (R->Field != NULL) ? R->Field : "?", R->FieldValue, vcodec_h264_reason_name(R->BuildCode));
    return 0;
  }
  (void)VpWaitStepLine(A, "vdec: page fault group ", "pid ", 1, 3000u, &Hit);
  if (Hit != NULL) {
    VpCopyLine(Hit, PfLine, PfCap);
  } else {
    /* 驱动在提交入口核对写表里的地址：影子里没有映射的那一笔不执行、按失败上报（原因码 12），并写一行
       "submit <n> refused: … iova 0x… has no mapping in the process's … page table"。单元没有读到那一页，页错误
       中断行与复位都不会出现，栅栏照样立刻到点——这与页错误是同一件事的两种受理方式，不算失败。 */
    const char *Ref = NULL;

    (void)VpWaitStepLine(A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
    if ((Ref != NULL) && (VpaRefusedLine(Ref, (uint32_t)Bad, NULL) != 0)) {
      g_faultRefused++;
      VpCopyLine(Ref, PfLine, PfCap);
      Refused = 1;
      Info("%s: the driver refused the submission at its submit check (reason 12, RKG_VID_REJ_IOVA_MAP): the address "
           "0x%llX has no mapping in this process's page table, so the unit never read it and no page fault follows",
           Tag, (unsigned long long)Bad);
    }
  }
  /* 日志里找不到 refused: 行时，0xE08 的 Reject 恰好加 1 且 Fail 与 Timeout 都没动，同样是提交入口拒收：驱动对同进程
     同单元同原因只在第一次写日志，第二次（fault_badaddr_again 重建设备之后）只计数不再写行。 */
  Kind = VpBadAddrKind((Hit != NULL) ? 1 : 0, Refused, R->E08Ok, R->Before.Reject, R->After.Reject, R->Before.Fail,
                       R->After.Fail, R->Before.Timeout, R->After.Timeout);
  if (Kind == VP_BAD_KIND_E08_REFUSED) {
    g_faultRefused++;
    Refused = 1;
    Info("%s: the submission was refused at the driver's submit check (reason 12, RKG_VID_REJ_IOVA_MAP) and the "
         "refusal line was not logged again (same process and reason are logged only once): 0xE08 VIDEO_STATE reject "
         "%u->%u, fail %u->%u, timeout %u->%u, so the unit never read the address and no page fault follows",
         Tag, (unsigned)R->Before.Reject, (unsigned)R->After.Reject, (unsigned)R->Before.Fail, (unsigned)R->After.Fail,
         (unsigned)R->Before.Timeout, (unsigned)R->After.Timeout);
  }
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s",
       Tag, NtStr(R->SubmitNt), (unsigned long long)R->FenceValue, (R->FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R->FenceMs, R->Before.Fail, R->After.Fail, R->Before.Timeout, R->After.Timeout, R->Last,
       (R->E08Ok != 0) ? "" : " (0xE08 not read)");
  if (R->JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R->JobVerdict, R->JobUs);
  }
  if (R->SubmitOk == 0) {
    snprintf(Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS); %s", NtStr(R->SubmitNt),
             (Hit != NULL) ? "a page fault line was nevertheless logged" : "no page fault line appeared");
    return 0;
  }
  if (R->FenceOk == 0) {
    snprintf(Why, WhyCap, "fence %llu was not reached within %u ms (submit nt=%s); %s",
             (unsigned long long)R->FenceValue, VPD_FRAME_MS, NtStr(R->SubmitNt),
             (Hit != NULL) ? "a page fault line was nevertheless logged" : "no page fault line appeared");
    return 0;
  }
  if ((Hit == NULL) && (Refused == 0)) {
    Info("%s: no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of the submission", Tag);
    snprintf(Why, WhyCap, "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of the submission "
             "(submit nt=%s, fence %llu reached after %lu ms)", NtStr(R->SubmitNt),
             (unsigned long long)R->FenceValue, (unsigned long)R->FenceMs);
    return 0;
  }
  if (Refused != 0) {
    Info("%s: the submission was refused at the driver's submit check, so the address was not read: the job "
         "failed exactly as it would after a page fault, only handled one step earlier", Tag);
  } else {
    Info("%s: the driver logged: %s", Tag, PfLine);
  }
  return 1;
}

/* 一帧正常解码并判五条，但不打印 TEST 行：故障用例的"之后解一帧通过"是同一个 TEST 的一部分。
   输出按打包的 NV12 逐字节比对。返回 1 = 五条都满足。 */
static int
VpQuietFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, const uint8_t *Expect, size_t ExpectLen, const char *Tag)
{
  VPD_FRAME_IN     In;
  VPD_FRAME_RESULT R;
  uint32_t         Idx;
  int              OutputOk = 0;
  int              Ok;

  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 0u;
  (void)VpdDecFrame(A, D, &In, &R);
  Idx = (uint32_t)P->Pic.CurrPic.Index7Bits;
  if ((R.BuildCode == 0u) && (R.SurfaceIndexOk != 0)) {
    OutputOk = VpdSurfaceBytesEqual(D, Idx, D->Width, D->Height, Expect, ExpectLen, &R.Mismatch);
  }
  R.OutputOk = OutputOk;
  Ok = ((R.BuildCode == 0u) && (R.SubmitOk != 0) && (R.FenceOk != 0) && (R.StateOk != 0) && (OutputOk != 0) &&
        (R.GuardOk != 0)) ? 1 : 0;
  Info("%s: the frame after the fault: %s; entries=%u addresses=%u; fence %llu in %lu ms; state fail %u->%u "
       "timeout %u->%u last=0x%08X; output %s at packed byte %u",
       Tag, (Ok != 0) ? "passed" : "failed", R.Entries, R.AddrEntries, (unsigned long long)R.FenceValue,
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (OutputOk != 0) ? "matches the expected NV12" : "differs from the expected NV12", (unsigned)R.Mismatch);
  if (R.JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R.JobVerdict, R.JobUs);
  }
  if (R.BuildCode != 0u) {
    Info("%s: the library refused the frame: %s = %u (%s)", Tag, (R.Field != NULL) ? R.Field : "?", R.FieldValue,
         vcodec_h264_reason_name(R.BuildCode));
  } else if (R.SubmitOk == 0) {
    Info("%s: the submission returned %s", Tag, NtStr(R.SubmitNt));
  } else if (R.FenceOk == 0) {
    Info("%s: fence %llu was not reached within %u ms", Tag, (unsigned long long)R.FenceValue, VPD_FRAME_MS);
  } else if (R.StateOk == 0) {
    Info("%s: state fail %u->%u, timeout %u->%u, last=0x%08X (want bit2 set and bits 3,4,5,7 clear)", Tag,
         R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last);
  } else if (OutputOk == 0) {
    Info("%s: output differs at packed byte %u (crc 0x%08X)", Tag, (unsigned)R.Mismatch, R.Crc32);
  } else if (R.GuardOk == 0) {
    Info("%s: a guard page changed: %s", Tag, (R.GuardBlock != NULL) ? R.GuardBlock : "not recorded");
  }
  return Ok;
}

/* 拆掉命令缓冲、视频上下文与设备，再按原适配器建一份新的。页错误上报或单引擎复位之后系统把肇事的设备置为出错
   （之后的提交回 STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE），重建换掉的就是这个设备；视频单元不随设备重建而复位或
   重新上电，单元的复位由驱动在故障之后自己做。旧的解码缓冲必须已经拆掉。返回 1 = 新设备、上下文与命令缓冲都建好。 */
static int
VpDeviceRebuild (APP *A, const char *Tag)
{
  D3DKMT_DESTROYCONTEXT Dc;
  D3DKMT_DESTROYDEVICE  Dd;
  D3DKMT_CREATEDEVICE   Cd;
  NTSTATUS              Nt;
  NTSTATUS              NtCtx;

  CmdTeardown(A);
  memset(&Dc, 0, sizeof(Dc));
  if (A->hContext != 0) {
    Dc.hContext = A->hContext;
    Nt = D3DKMTDestroyContext(&Dc);
    A->hContext = 0;
  } else {
    Nt = 0;
  }
  Info("%s: D3DKMTDestroyContext returned %s", Tag, NtStr(Nt));
  memset(&Dd, 0, sizeof(Dd));
  if (A->hDevice != 0) {
    Dd.hDevice = A->hDevice;
    Nt = D3DKMTDestroyDevice(&Dd);
    A->hDevice = 0;
  } else {
    Nt = 0;
  }
  Info("%s: D3DKMTDestroyDevice returned %s", Tag, NtStr(Nt));

  memset(&Cd, 0, sizeof(Cd));
  Cd.hAdapter = A->hAdapter;
  Nt = D3DKMTCreateDevice(&Cd);
  if (Nt == 0) {
    A->hDevice = Cd.hDevice;
  }
  Info("%s: D3DKMTCreateDevice returned %s, hDevice=0x%X", Tag, NtStr(Nt), (unsigned)Cd.hDevice);
  if ((Nt != 0) || (A->hDevice == 0)) {
    return 0;
  }
  NtCtx = CreateVideoContext(A);
  Info("%s: D3DKMTCreateContextVirtual on node 1 returned %s, hContext=0x%X", Tag, NtStr(NtCtx),
       (unsigned)A->hContext);
  if ((NtCtx != 0) || (A->hContext == 0)) {
    return 0;
  }
  if (CmdSetup(A) == 0) {
    Info("%s: the command buffer could not be created on the new device", Tag);
    return 0;
  }
  A->DeviceLost = 0;
  Info("%s: the device, the video context and the command buffer are new (the video unit itself is reset by the driver "
       "after a fault, not by the rebuild)", Tag);
  return 1;
}

/* reg32（0x080）写 1 跑一帧：调用方给的阈值是 1 个计数单位。驱动在提交入口把低于每作业软件预算（1.2 s，
   严格早于 TDR 假设 2 s）的 reg032 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，Floor < 预算 < TDR；
   driver/video_calc.h 的 RkgVidJobTmoClamp），因此这一格在用户态已经不能把作业掐断：
   期望作业判“done”、单元不复位（更早的驱动按 1 个计数到期，判失败或超时并复位）。Verdict 回写判定名（取自
   完成行或失败行；两者都没有时按 0xE08 的计数取名）。返回 1 = 提交成功、栅栏到点、判定名是 done。 */
static int
VpHwTimeoutFrame (APP *A, VPD_DEC *D, const VP_PICTURE *P, const char *Tag, VPD_FRAME_RESULT *R, char *Verdict,
                  size_t VerdictCap)
{
  VPD_FRAME_IN       In;
  const char        *Hit = NULL;

  memset(R, 0, sizeof(*R));
  memset(&In, 0, sizeof(In));
  In.Pic = &P->Pic;
  In.Qm = &P->Qm;
  In.Slices = P->Slices;
  In.SliceCount = P->SliceCount;
  In.StreamCpu = P->Data;
  In.StreamLength = P->Bytes;
  In.TimeoutThreshold = 1u;
  (void)VpdDecFrame(A, D, &In, R);
  Verdict[0] = '\0';
  if (R->JobFound != 0) {
    snprintf(Verdict, VerdictCap, "%s", R->JobVerdict);
  } else if (VpWaitStepLine(A, "vdec: job ", " failed (", 1, 0u, &Hit) != 0) {
    const char *Left = strstr(Hit, " failed (");
    const char *Right;

    if (Left != NULL) {
      Left += 9;
      Right = strchr(Left, ')');
      if (Right != NULL) {
        size_t Len = (size_t)(Right - Left);
        if (Len >= VerdictCap) {
          Len = VerdictCap - 1u;
        }
        memcpy(Verdict, Left, Len);
        Verdict[Len] = '\0';
      }
    }
  }
  if (Verdict[0] == '\0') {
    if (R->After.Timeout > R->Before.Timeout) {
      snprintf(Verdict, VerdictCap, "timeout");
    } else if (R->After.Fail > R->Before.Fail) {
      snprintf(Verdict, VerdictCap, "fail");
    } else {
      snprintf(Verdict, VerdictCap, "unknown");
    }
  }
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s",
       Tag, NtStr(R->SubmitNt), (unsigned long long)R->FenceValue, (R->FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R->FenceMs, R->Before.Fail, R->After.Fail, R->Before.Timeout, R->After.Timeout, R->Last,
       (R->E08Ok != 0) ? "" : " (0xE08 not read)");
  Info("%s: the job was judged \"%s\" (reg32 0x080 = 1; the driver raises a threshold below its per-job budget "
       "to that floor, so the unit must not end the job)", Tag, Verdict);
  if (R->JobFound != 0) {
    Info("%s: log: job done (%s) in %llu us", Tag, R->JobVerdict, R->JobUs);
  } else if (Hit != NULL) {
    Info("%s: log: %s", Tag, OneLine(Hit));
  }
  if ((R->SubmitOk == 0) || (R->FenceOk == 0)) {
    return 0;
  }
  return (strcmp(Verdict, "done") == 0) ? 1 : 0;
}

/* 一组故障用例：页错误（再来一次核对去重）与硬件超时。坏地址要么由单元读出页错误，要么由驱动在提交入口拒收
   （原因码 12，RKG_VID_REJ_IOVA_MAP），两种都算没有被受理；reg32 写 1 那一项由驱动抬到 1.0 s 下限（软件预算
   1.2 s、TDR 假设 2 s，Floor < 预算 < TDR），期望作业正常做完。每一个用例之后都重建设备与上下文（有复位时先
   等它的完成行），再解一帧 176x144 I_PCM 判通过；
   -fault 不在缺省组里。 */
static void
RunFaultGroup (APP *A)
{
  static const char *k_names[3] = { "fault_badaddr", "fault_badaddr_again", "fault_hwtimeout" };
  VP_PLAN    *Plan = &g_plans[0];
  uint8_t    *Key = NULL;
  uint8_t    *Skip = NULL;
  uint8_t    *Expect = NULL;
  uint32_t    KeyLen = 0u;
  uint32_t    SkipLen = 0u;
  size_t      ExpectLen;
  VPD_DEC     D;
  int         HaveD = 0;
  int         DeviceOk = 1;
  int         BadOk = 0;
  uint64_t    Bad = 0u;
  uint32_t    BadFlags = 0u;
  uint32_t    BadLevels = 0u;
  char        PfLine[512];
  char        Verdict[64];
  char        Why[768];
  char        Detail[512];
  int         Ok;
  uint32_t    ReadLines;
  uint32_t    WriteLines;
  uint32_t    ReadGroups;
  uint32_t    WriteGroups;
  uint32_t    ReadDup;
  uint32_t    WriteDup;
  char        SkipWhy[512];
  uint32_t    Case;

  memset(&D, 0, sizeof(D));
  SkipWhy[0] = '\0';
  if (VpPcmPrepare(Plan, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    Info("fault: %s", g_why);
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, g_why);
    }
    return;
  }
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    Info("fault: malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, "malloc failed for the expected NV12");
    }
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Info("fault: the decode buffers could not be created");
    for (Case = 0u; Case < 3u; Case++) {
      Test(k_names[Case], 0, "the decode buffers could not be created (see the INFO lines above)");
    }
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  g_faultRefused = 0u;
  BadOk = VpFindUnmapped(A, D.MinAddress, &Bad, &BadFlags, &BadLevels);

  /* 1. fault_badaddr：一个没有映射的输出地址，期望这一笔被安全地拒掉（单元读出页错误，或驱动在提交入口拒收）；进程正常，
     之后重建再解一帧。 */
  Why[0] = '\0';
  Ok = 1;
  if (BadOk == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK");
  } else {
    VPD_FRAME_RESULT R;

    if (VpBadAddrFrame(A, &D, &Plan->Frame[0], Bad, k_names[0], &R, PfLine, sizeof(PfLine), Detail,
                       sizeof(Detail)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the frame at bad address 0x%llX failed: %s", (unsigned long long)Bad, Detail);
    }
    /* 驱动在页错误之后自己复位视频引擎：等它完成再重建设备，之后那一帧不落在复位进行中的那一段里 */
    (void)VpdWaitResetDone(A, k_names[0]);
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[0]) == 0) {
    DeviceOk = 0;
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    DeviceOk = 0;
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_names[0]) == 0) {
      Ok = 0;
      strncat(Why, "; the I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_names[0], Ok, Why);
  if (Ok != 0) {
    Info("%s: the process is still running; a 176x144 I_PCM frame decoded after the rebuild", k_names[0]);
  }

  if (DeviceOk == 0 || HaveD == 0) {
    Test(k_names[1], 0, "the device, context or decode buffers are not available after the first fault");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the first fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 2. fault_badaddr_again：同一原因再来一次（0xE02 先核实地址仍没有映射）。去重标志 IrqMmuShown 在 GPU_VIDEO
     （嵌在 GPU_DEVICE）里、是设备（适配器）级的，设备重建不清它：一次 GPU 设备启动之内只有第一处页错误写
     "first time" 行，其后只加计数。因此对整轮日志按 (组号, 读或写) 统计，每个组合至多一行、Dup 为 0。
     整轮一行也没有时，这一行可能在本次运行之前、最后一次设备启动之后已经写过（同一设备启动之内先前运行或
     别的进程写下了它）：往前查本次运行开始之前的日志，组号与读写取自本次运行里驱动写的故障行。 */
  Why[0] = '\0';
  Ok = 1;
  BadOk = VpFindUnmapped(A, D.MinAddress, &Bad, &BadFlags, &BadLevels);
  if (BadOk == 0) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no unmapped address in the mapping range could be verified with 0xE02 PT_WALK");
  } else {
    VPD_FRAME_RESULT R;

    if (VpBadAddrFrame(A, &D, &Plan->Frame[0], Bad, k_names[1], &R, PfLine, sizeof(PfLine), Detail,
                       sizeof(Detail)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the second frame at bad address 0x%llX failed: %s", (unsigned long long)Bad, Detail);
    }
    (void)VpdWaitResetDone(A, k_names[1]);
    ReadLines = VpGroupReasonLines(A->Run, "page fault read at iova", &ReadGroups, &ReadDup);
    WriteLines = VpGroupReasonLines(A->Run, "page fault write at iova", &WriteGroups, &WriteDup);
    Info("%s: first-time interrupt lines in the whole run: page fault read %u line(s) in %u group(s), page fault "
         "write %u line(s) in %u group(s) (one line per group and reason; the dedup record is device-level and "
         "survives a device rebuild)", k_names[1], ReadLines, ReadGroups, WriteLines, WriteGroups);
    if ((ReadDup > 0u) || (WriteDup > 0u)) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the same page fault reason was logged repeatedly for one group in the whole run "
                "(read %u line(s) in %u group(s), %u duplicate(s); write %u line(s) in %u group(s), %u duplicate(s)): "
                "later occurrences must be only counted", ReadLines, ReadGroups, ReadDup, WriteLines, WriteGroups,
                WriteDup);
    } else if (((ReadLines + WriteLines) == 0u) && (g_faultRefused >= 2u)) {
      /* 两次坏帧都在提交入口被拒绝（原因码 12）：单元一次都没有执行，整轮日志里因此没有任何页错误中断行，
         "同一原因只写第一次"这一条在这一轮判不了——不是缺陷，也不是走了页错误路径。写读数，按通过交回。 */
      Info("%s: both frames were refused at the submit check (reason 12), so the unit never read the bad address and "
           "no first-time page fault interrupt line exists in this run: the dedup of that line (one line per group and "
           "reason) cannot be judged here", k_names[1]);
    } else if ((ReadLines + WriteLines) == 0u) {
      /* 往前查。文本放静态缓冲：2 MiB，与日志环同样大，RunFaultGroup 的栈上放不下。
         坏帧本身没有通过（提交、栅栏或页错误行缺失，Why 已写）时不往前查：这一项按那一处失败判。 */
      static char      BeforeLog[VP_RUN_MAX];
      VPG_FAULT_BEFORE Before;
      uint32_t         Group = 0u;
      int              Write = 0;
      size_t           BeforeLen = 0u;
      UINT64           BeforeDropped = 0u;

      if (Ok != 0) {
        if (VpFaultLineAccess(PfLine, &Group, &Write) == 0) {
          snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the group and "
                   "the access cannot be taken from the page fault line of this run (%s)",
                   (PfLine[0] != '\0') ? PfLine : "no page fault line was logged");
        } else if (LogReadBeforeRun(A, BeforeLog, sizeof(BeforeLog) - 1u, &BeforeLen, &BeforeDropped) == 0) {
          snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the log before "
                   "this run could not be read (see the INFO line above); run after a GPU device restart to check it");
        } else {
          if (BeforeDropped != 0u) {
            Info("%s: the log before this run: %llu byte(s) read, %llu byte(s) were overwritten before this probe "
                 "read them", k_names[1], (unsigned long long)BeforeLen, (unsigned long long)BeforeDropped);
          }
          VpFaultFirstBefore(BeforeLog, Group, Write, &Before);
          if (Before.Verdict == VPG_FAULT_FOUND) {
            char One[512];

            VpCopyLine(Before.Hit, One, sizeof(One));
            Info("%s: the first-time line was written before this run, after the last device start: %s", k_names[1],
                 One);
          } else if (Before.Verdict == VPG_FAULT_NONE) {
            char Start[512];

            VpCopyLine(Before.Start, Start, sizeof(Start));
            Ok = 0;
            snprintf(Why, sizeof(Why), "no first-time page fault interrupt line in this run or since the last device "
                     "start (%s)", Start);
          } else {
            snprintf(SkipWhy, sizeof(SkipWhy), "no first-time page fault interrupt line in this run, and the log before "
                     "this run does not reach back to the last device start; run after a GPU device restart to check it");
          }
        }
      }
    }
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[1]) == 0) {
    Test(k_names[1], 0, "the device and context could not be rebuilt after the second page fault");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the second page fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Test(k_names[1], 0, "the decode buffers could not be created on the new device");
    Test(k_names[2], 0, "the device, context or decode buffers are not available after the second page fault");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  if (SkipWhy[0] != '\0') {
    /* 查不到时不能断定驱动没有写这一行：记 SKIP，不记通过也不记失败 */
    printf("TEST %s SKIP  %s\n", k_names[1], SkipWhy);
  } else {
    Test(k_names[1], Ok, Why);
  }

  /* 3. fault_hwtimeout：reg32 写 1，期望作业判 done：驱动把低于每作业软件预算（1.2 s，严格早于 TDR 假设 2 s）
     的 reg032 抬到 1.0 s 下限（`RKG_VID_JOB_TMO_FLOOR_US`，Floor < 预算 < TDR；driver/video_calc.h 的 RkgVidJobTmoClamp），
     这一格因此已不能在用户态把作业掐断，单元不复位、也没有复位完成行可等。之后重建
     设备再解一帧判通过；作业反而判失败或超时说明下限没有生效（回归），这一项按失败交回。 */
  Why[0] = '\0';
  Ok = 1;
  {
    VPD_FRAME_RESULT R;
    const char      *ResetHit = NULL;
    const char      *ClampLine = NULL;

    if (VpHwTimeoutFrame(A, &D, &Plan->Frame[0], k_names[2], &R, Verdict, sizeof(Verdict)) == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the job was judged \"%s\", want done (a 1-count reg32 must be raised to the driver's "
               "per-job budget floor; submit nt=%s, fence %s)",
               Verdict, NtStr(R.SubmitNt), (R.FenceOk != 0) ? "reached" : "not reached");
    }
    if (strcmp(Verdict, "done") == 0) {
      /* 驱动启动作业时写过一行"调用方给的值 / 实际用的值"：有它就把下限生效读成事实，而不只是从 done 推断 */
      (void)StepRead(A);
      ClampLine = LineFind(A, A->Step, "reg032 (the core's own hardware timeout threshold)", "raised to the floor",
                           0);
      if (ClampLine != NULL) {
        Info("%s: log: %s", k_names[2], OneLine(ClampLine));
      } else {
        Info("%s: the driver's reg032 caller/used line is not in this step (it is written for the first few jobs "
             "on the engine only, and the log ring may have wrapped); \"done\" is taken as the clamp holding",
             k_names[2]);
      }
    } else if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 10000u, &ResetHit) == 0) {
      Info("%s: no \"vdec: engine reset (...) done\" line appeared within 10000 ms: the driver did not reset the video "
           "engine after the failed job (the device rebuild below does not reset the unit)", k_names[2]);
    } else {
      Info("%s: log: %s", k_names[2], OneLine(ResetHit));
    }
  }
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_names[2]) == 0) {
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt after the timeout", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_names[2]) == 0) {
      Ok = 0;
      strncat(Why, "; the I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_names[2], Ok, Why);
  if (Ok != 0) {
    Info("%s: the job was judged \"%s\" and a 176x144 I_PCM frame decoded after the rebuild", k_names[2],
         Verdict);
  }

  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  free(Expect);
  free(Key);
  free(Skip);
}

/* ---- -etwfault：真实 IOMMU 写页错与硬件看门狗超时（单独运行，与 -fault 互斥） ----------------------------- */

/* 记录第一处不符：Ok 已为 0 时不再覆盖原因；否则按 Fmt 写进 Why 并把 Ok 置 0。 */
static void
VpEtwFaultNote (int *Ok, char *Why, size_t WhyCap, const char *Fmt, ...)
{
  va_list Ap;

  if (*Ok == 0) {
    return;
  }
  va_start(Ap, Fmt);
  vsnprintf(Why, WhyCap, Fmt, Ap);
  va_end(Ap);
  *Ok = 0;
}

/* 一页、没有护栏页的驻留块：用例 A 要在一个"这一页有映射、紧邻的下一页没有映射"的地方写一帧的输出。
   VpdBlockCreate 总带一页护栏（数据页与护栏页都映射），一页数据因此必然有两页连续映射；这里用同一套
   D3DKMT 调用只建一页（RKG_ALLOC_PRIV2 的 Size = 4096、映射 1 页），下一页留给单元写穿。
   块的 GuardOffset 为 0、Cpu 保持 NULL（不解锁），VpdBlockDestroy 照样拆得掉。任何一步失败时写一行 INFO 并
   返回 0；0xE02 的两页核对由调用方做（VpEtwFaultShortPlan 判）。 */
static int
VpOnePageBlockCreate (APP *A, uint64_t MinAddress, uint64_t Label, VPD_BLOCK *B, const char *What)
{
  D3DKMT_CREATEALLOCATION     Ca;
  D3DDDI_ALLOCATIONINFO2      Ai;
  D3DDDI_MAPGPUVIRTUALADDRESS M;
  D3DDDI_MAKERESIDENT         Mr;
  RKG_ALLOC_PRIV2             P;
  NTSTATUS                    Nt;

  memset(B, 0, sizeof(*B));
  B->Bytes = VP_ETWF_PAGE;
  B->GuardOffset = 0u;
  memset(&P, 0, sizeof(P));
  P.Base.Magic = RKG_ALLOC_PRIV_MAGIC;
  P.Base.Version = (uint16_t)RKG_ALLOC_PRIV_VERSION_2;
  P.Base.Label = ((uint64_t)GetCurrentProcessId() << 32) | Label;
  P.Size = VP_ETWF_PAGE;
  memset(&Ai, 0, sizeof(Ai));
  Ai.pPrivateDriverData = &P;
  Ai.PrivateDriverDataSize = (UINT)sizeof(P);
  memset(&Ca, 0, sizeof(Ca));
  Ca.hDevice = A->hDevice;
  Ca.NumAllocations = 1;
  Ca.pAllocationInfo2 = &Ai;
  Nt = D3DKMTCreateAllocation2(&Ca);
  if ((Nt != 0) || (Ai.hAllocation == 0)) {
    Info("%s: D3DKMTCreateAllocation2(one page, no guard) failed: nt=%s hAllocation=0x%X", What, NtStr(Nt),
         (unsigned)Ai.hAllocation);
    return 0;
  }
  B->hAlloc = Ai.hAllocation;

  memset(&M, 0, sizeof(M));
  M.hPagingQueue = A->hPagingQueue;
  M.hAllocation = B->hAlloc;
  M.SizeInPages = 1u;
  M.Protection.Write = 1;
  M.DriverProtection = RKG_PROT_NOEXEC;
  M.MinimumAddress = MinAddress;
  M.MaximumAddress = VPD_TOP_ADDRESS;
  Nt = D3DKMTMapGpuVirtualAddress(&M);
  if ((Nt == STATUS_PENDING) && (M.VirtualAddress != 0u)) {
    Info("%s: the one-page mapping is queued: nt=%s va=0x%llX paging_fence=%llu", What, NtStr(Nt),
         (unsigned long long)M.VirtualAddress, (unsigned long long)M.PagingFenceValue);
  } else if ((Nt != 0) || (M.VirtualAddress == 0u)) {
    Info("%s: D3DKMTMapGpuVirtualAddress(1 page, min=0x%llX max=0x%llX) failed: nt=%s va=0x%llX", What,
         (unsigned long long)MinAddress, (unsigned long long)VPD_TOP_ADDRESS, NtStr(Nt),
         (unsigned long long)M.VirtualAddress);
    VpdBlockDestroy(A, B);
    return 0;
  }
  if (M.PagingFenceValue != 0u) {
    if (PageFenceWait(A, M.PagingFenceValue) == 0) {
      Info("%s: the one-page mapping did not finish (paging fence %llu)", What,
           (unsigned long long)M.PagingFenceValue);
      VpdBlockDestroy(A, B);
      return 0;
    }
  }
  B->Gpu = M.VirtualAddress;

  memset(&Mr, 0, sizeof(Mr));
  Mr.hPagingQueue = A->hPagingQueue;
  Mr.NumAllocations = 1;
  Mr.AllocationList = &B->hAlloc;
  Nt = D3DKMTMakeResident(&Mr);
  if ((Nt != 0) && (Nt != STATUS_PENDING)) {
    Info("%s: D3DKMTMakeResident(va 0x%llX, 1 page) failed: nt=%s resident=%u bytes_to_trim=%llu", What,
         (unsigned long long)B->Gpu, NtStr(Nt), (unsigned)Mr.NumAllocations,
         (unsigned long long)Mr.NumBytesToTrim);
    VpdBlockDestroy(A, B);
    return 0;
  }
  if (Mr.PagingFenceValue != 0u) {
    if (PageFenceWait(A, Mr.PagingFenceValue) == 0) {
      Info("%s: the one-page residency did not finish (paging fence %llu)", What,
           (unsigned long long)Mr.PagingFenceValue);
      VpdBlockDestroy(A, B);
      return 0;
    }
  }
  Info("%s: one resident page at 0x%llX, no guard page: the page above it, 0x%llX, stays free for the write fault",
       What, (unsigned long long)B->Gpu, (unsigned long long)(B->Gpu + VP_ETWF_PAGE));
  return 1;
}

/* 故障之后证明恢复：重建设备与上下文，按一份 176x144 I_PCM 计划建新解码缓冲，再解一帧关键帧并与
   VpPcmExpected 的打包 NV12 逐字节比对（VpQuietFrame 打一行 INFO、不单独写 TEST）。返回 1 = 恢复；
   0 = 失败，Why 写原因（调用方在 Ok 仍为 1 时才采用它）。 */
static int
VpEtwFaultRecoverPcm (APP *A, VP_PLAN *Plan, const uint8_t *Expect, size_t ExpectLen, const char *Tag,
                      char *Why, size_t WhyCap)
{
  VPD_DEC D;
  int     Ok = 1;

  memset(&D, 0, sizeof(D));
  if (VpDeviceRebuild(A, Tag) == 0) {
    snprintf(Why, WhyCap, "the device and context could not be rebuilt (see the INFO lines above)");
    return 0;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the decode buffers could not be created on the new device (see the INFO lines above)");
    return 0;
  }
  if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, Tag) == 0) {
    Ok = 0;
    snprintf(Why, WhyCap, "the 176x144 I_PCM frame after the rebuild did not pass (see the INFO line above)");
  }
  VpdDecDestroy(A, &D);
  return Ok;
}

/* 用例 A：合法首地址、越页短输出。176x144 I_PCM 关键帧的亮度与色度共需 41,472 字节（约 11 页）：在未映射
   区间建一块只有一页驻留、下一页没有映射的地址，把当前表面的 LumaGpu 指过去（ColmvGpu 保持原有效地址）。
   驱动的提交核对只看写表里地址的首地址那一页（RkgVidShadUnmapped → RkgVidShadMapped），这一笔因此过全部入口
   检查、直达 VDPU381；单元写到第一页之外时 IOMMU 报写页错，驱动写 page fault 行、复位视频引擎（page fault）
   并上报 VideoMmuFault / VideoEngineReset。等复位完成、重建设备、再解一帧同一关键帧逐字节比对，证明恢复。
   返回 1 = 页错误行、写方向、地址在预期区间、0xE08 fail 增量、复位原因与恢复帧全满足；0 = 第一处不符写进 Why。 */
static int
VpEtwFaultPageShortCase (APP *A, char *Why, size_t WhyCap)
{
  static const char  k_tag[] = "etwfault_pageshort";
  VP_PLAN           *Plan = &g_plans[0];
  uint8_t           *Key = NULL;
  uint8_t           *Skip = NULL;
  uint32_t           KeyLen = 0u;
  uint32_t           SkipLen = 0u;
  uint8_t           *Expect = NULL;
  size_t             ExpectLen = 0u;
  VPD_DEC            D;
  VPD_BLOCK          Short;
  VPD_FRAME_IN       In;
  VPD_FRAME_RESULT   R;
  VCODEC_H264_SURFACE Saved;
  rkgpu_pt_walk_out  First;
  rkgpu_pt_walk_out  Next;
  const char        *Hit = NULL;
  const char        *Rst = NULL;
  uint32_t           Idx = 0u;
  uint32_t           Iova = 0u;
  int                Write = 0;
  int                Ok = 1;
  int                HaveD = 0;
  int                HaveShort = 0;
  int                Submitted = 0;

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  memset(&Short, 0, sizeof(Short));
  memset(&First, 0, sizeof(First));
  memset(&Next, 0, sizeof(Next));
  memset(&In, 0, sizeof(In));
  memset(&R, 0, sizeof(R));
  if (VpPcmPrepare(Plan, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  free(Key);
  free(Skip);
  Key = NULL;
  Skip = NULL;
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    goto Done;
  }
  if (VpdDecInit(A, &D, 176u, 144u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the decode buffers could not be created (see the INFO lines above)");
    goto Done;
  }
  HaveD = 1;
  if (VpOnePageBlockCreate(A, D.MinAddress, VPD_LABEL_SURFACE, &Short, "short output") == 0) {
    snprintf(Why, WhyCap, "the one-page output block could not be created (see the INFO lines above)");
    goto Done;
  }
  HaveShort = 1;
  if ((VpdPtWalk(A, Short.Gpu, &First) == 0) || (VpdPtWalk(A, Short.Gpu + VP_ETWF_PAGE, &Next) == 0)) {
    snprintf(Why, WhyCap, "the two 0xE02 PT_WALK readings could not be taken (see the INFO lines above)");
    goto Done;
  }
  Info("%s: the one-page block 0x%llX: 0xE02 on it flags 0x%08X levels %u; on the page above, 0x%llX: flags 0x%08X "
       "levels %u", k_tag, (unsigned long long)Short.Gpu, (unsigned)First.flags, (unsigned)First.levels,
       (unsigned long long)(Short.Gpu + VP_ETWF_PAGE), (unsigned)Next.flags, (unsigned)Next.levels);
  if (VpEtwFaultShortPlan(Short.Gpu, &First, &Next, Why, WhyCap) == 0) {
    goto Done;
  }
  Idx = (uint32_t)Plan->Frame[0].Pic.CurrPic.Index7Bits;
  if (Idx >= D.SurfaceCount) {
    snprintf(Why, WhyCap, "surface index %u is out of range (only %u surfaces are allocated)", Idx, D.SurfaceCount);
    goto Done;
  }
  Saved = D.Surfaces[Idx];
  D.Surfaces[Idx].LumaGpu = (uint32_t)Short.Gpu;
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Plan->Frame[0].Data;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 0u;
  Info("%s: submitting one 176x144 I_PCM keyframe (surface[%u]) with luma 0x%llX and colmv 0x%X; the frame needs "
       "%llu byte(s), about %llu page(s), and only the first page is mapped", k_tag, Idx,
       (unsigned long long)Short.Gpu, (unsigned)D.Surfaces[Idx].ColmvGpu, (unsigned long long)ExpectLen,
       (unsigned long long)((ExpectLen + VP_ETWF_PAGE - 1u) / VP_ETWF_PAGE));
  (void)VpdDecFrame(A, &D, &In, &R);
  D.Surfaces[Idx] = Saved;
  Submitted = R.SubmitOk;
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s", k_tag,
       NtStr(R.SubmitNt), (unsigned long long)R.FenceValue, (R.FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (R.E08Ok != 0) ? "" : " (0xE08 not read)");
  if (Submitted == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS)", NtStr(R.SubmitNt));
  }
  if (R.E08Ok == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "Escape 0xE08 VIDEO_STATE could not be read before or after the submission");
  } else if (R.After.Fail <= R.Before.Fail) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 fail did not rise (before %u, after %u): the page fault did not reach the "
                   "job", R.Before.Fail, R.After.Fail);
  }
  if (Submitted != 0) {
    if (VpWaitStepLine(A, "vdec: page fault group ", "pid ", 1, 3000u, &Hit) == 0) {
      const char *Ref = NULL;

      /* 提交入口拒收时没有页错误中断行：取拒收行原文，说明这一笔在入口就被挡住（用例 A 的前提没成立） */
      (void)VpWaitStepLine(A, "refused: ", "has no mapping in the process's", 1, 1000u, &Ref);
      if (Ref != NULL) {
        char One[512];

        VpCopyLine(Ref, One, sizeof(One));
        Info("%s: the driver refused the submission at its submit check: %s", k_tag, One);
        VpEtwFaultNote(&Ok, Why, WhyCap, "the submission was refused at the driver's submit check (reason 12), so the "
                       "unit never wrote past the one mapped page: %s", One);
      } else {
        VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: page fault group ... pid ...\" line appeared within 3000 ms of "
                       "the submission");
      }
    } else {
      char One[512];

      VpCopyLine(Hit, One, sizeof(One));
      Info("%s: the driver logged: %s", k_tag, One);
      if (VpEtwFaultFaultLine(Hit, &Iova, &Write) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the page fault line has no 8-digit address: %s", One);
      } else if (Write == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the page fault at 0x%08X is a read, want the write past the one mapped page: %s",
                       Iova, One);
      } else if (((uint64_t)Iova < Short.Gpu + VP_ETWF_PAGE) ||
                 ((uint64_t)Iova >= Short.Gpu + (uint64_t)D.Layout.Surface.Size)) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the write fault 0x%08X is outside the pages above the one mapped page "
                       "[0x%llX, 0x%llX): %s", Iova, (unsigned long long)(Short.Gpu + VP_ETWF_PAGE),
                       (unsigned long long)(Short.Gpu + (uint64_t)D.Layout.Surface.Size), One);
      } else {
        Info("%s: the unit wrote past its one mapped page: the write fault 0x%08X is in [0x%llX, 0x%llX)", k_tag,
             Iova, (unsigned long long)(Short.Gpu + VP_ETWF_PAGE),
             (unsigned long long)(Short.Gpu + (uint64_t)D.Layout.Surface.Size));
      }
    }
    if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 15000u, &Rst) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: engine reset (...) done\" line appeared within 15000 ms of the "
                     "page fault");
    } else {
      char One[512];

      VpCopyLine(Rst, One, sizeof(One));
      Info("%s: log: %s", k_tag, One);
      if (strstr(Rst, "engine reset (page fault) done") == NULL) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the engine reset line is not the page-fault one: %s", One);
      }
    }
  }

Done:
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  if (HaveShort != 0) {
    VpdBlockDestroy(A, &Short);
  }
  if (Submitted != 0) {
    char Rec[512];
    int  RecOk;

    Rec[0] = '\0';
    RecOk = VpEtwFaultRecoverPcm(A, Plan, Expect, ExpectLen, k_tag, Rec, sizeof(Rec));
    if ((RecOk == 0) && (Ok != 0)) {
      snprintf(Why, WhyCap, "%s", Rec);
      Ok = 0;
    }
  } else if (A->DeviceLost != 0) {
    (void)VpDeviceRebuild(A, k_tag);
  }
  free(Expect);
  return Ok;
}

/* 用例 B：单字节坏 slice_type。从内置 H.264 向量的 main 段取第 0 帧（320x240 单片 CABAC IDR，298 字节），
   把第 0 片 slice header 的首字节从 0x88 改成 0x8B（slice_type 10，没有定义），片表与其余字节都不动；
   reg32 传 1，驱动在启动作业时按 RkgVidJobTmoClamp 抬到 1.0 s 下限（RKG_VID_JOB_TMO_FLOOR_US，严格早于
   1.2 s 的软件预算与 2 s 的 TDR）。单元自己的看门狗在 1.0 s 置 0x380 的 bit5 结束作业，驱动写
   "vdec: job N failed (timeout)"、上报作业失败（Reason=3 timeout）并复位视频引擎（decoder error）。等复位完成、
   重建设备、再解一帧 176x144 I_PCM 逐字节比对，证明恢复。返回 1 = 失败行判定名 timeout、0x380 bit5、
   0xE08 fail 增量、软件超时计数不变、归属行约 1.0 s、复位原因与恢复帧全满足；0 = 第一处不符写进 Why。 */
static int
VpEtwFaultSliceTypeCase (APP *A, char *Why, size_t WhyCap)
{
  static const char k_tag[] = "etwfault_slicetype";
  VP_PLAN          *Plan = &g_plans[1];
  VP_PLAN          *Pcm = &g_plans[0];
  const VDV_SEGMENT *Seg = NULL;
  uint8_t          *Bad = NULL;
  uint8_t          *Key = NULL;
  uint8_t          *Skip = NULL;
  uint8_t          *Expect = NULL;
  uint32_t          KeyLen = 0u;
  uint32_t          SkipLen = 0u;
  uint32_t          Offset = 0u;
  uint8_t           Old = 0u;
  uint8_t           New = 0u;
  size_t            ExpectLen = 0u;
  VPD_DEC           D;
  VPD_FRAME_IN      In;
  VPD_FRAME_RESULT  R;
  const char       *Hit = NULL;
  const char       *Tmo = NULL;
  const char       *Rst = NULL;
  char              Verdict[32];
  uint32_t          Status = 0u;
  uint32_t          FailFence = 0u;
  uint64_t          TmoUs = 0u;
  uint32_t          SegI = 0u;
  int               Ok = 1;
  int               HaveD = 0;
  int               Submitted = 0;

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  memset(&In, 0, sizeof(In));
  memset(&R, 0, sizeof(R));
  memset(Verdict, 0, sizeof(Verdict));
  for (SegI = 0u; SegI < VDV_SEGMENT_COUNT; SegI++) {
    if ((k_vdv_segments[SegI].Name != NULL) && (strcmp(k_vdv_segments[SegI].Name, "main") == 0)) {
      Seg = &k_vdv_segments[SegI];
      break;
    }
  }
  if (Seg == NULL) {
    snprintf(Why, WhyCap, "the built-in H.264 vectors have no \"main\" segment");
    goto Done;
  }
  if (VpVectorPrepare(Plan, Seg) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  if ((Plan->FrameCount < 1u) || (Plan->Frame[0].SliceCount < 1u)) {
    snprintf(Why, WhyCap, "the main segment prepared %u frame(s) with %u slice(s) in frame 0",
             Plan->FrameCount, (Plan->FrameCount >= 1u) ? Plan->Frame[0].SliceCount : 0u);
    goto Done;
  }
  Bad = (uint8_t *)malloc(Plan->Frame[0].Bytes);
  if (Bad == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the patched stream", (unsigned)Plan->Frame[0].Bytes);
    goto Done;
  }
  if (VpEtwFaultBadSlice(Plan->Frame[0].Data, Plan->Frame[0].Bytes, Bad, &Offset, &Old, &New, Why, WhyCap) == 0) {
    goto Done;
  }
  Info("%s: main frame 0: %u byte(s), %u slice(s); the slice header byte at offset %u 0x%02X -> 0x%02X "
       "(slice_type 10, illegal); the slice table and every other byte stay as they are", k_tag,
       (unsigned)Plan->Frame[0].Bytes, (unsigned)Plan->Frame[0].SliceCount, (unsigned)Offset, (unsigned)Old,
       (unsigned)New);
  if (VpPcmPrepare(Pcm, 176u, 144u, "pcm-176x144", "pcm_176x144", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    snprintf(Why, WhyCap, "%s", g_why);
    goto Done;
  }
  free(Key);
  free(Skip);
  Key = NULL;
  Skip = NULL;
  ExpectLen = (size_t)176u * 144u + (size_t)176u * (144u / 2u);
  Expect = VpPcmExpected(176u, 144u);
  if (Expect == NULL) {
    snprintf(Why, WhyCap, "malloc(%u) failed for the expected NV12", (unsigned)ExpectLen);
    goto Done;
  }
  if (VpdDecInit(A, &D, Plan->Width, Plan->Height, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    snprintf(Why, WhyCap, "the %ux%u decode buffers could not be created (see the INFO lines above)",
             Plan->Width, Plan->Height);
    goto Done;
  }
  HaveD = 1;
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Bad;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 1u;
  Info("%s: submitting the %ux%u IDR with slice_type 10 and reg32 = 1: the driver raises 1 to its 1.0 s floor "
       "(the per-job software budget is 1.2 s and the TDR assumption 2 s, Floor < budget < TDR)", k_tag, Plan->Width,
       Plan->Height);
  (void)VpdDecFrame(A, &D, &In, &R);
  Submitted = R.SubmitOk;
  Info("%s: submit nt=%s; fence %llu %s after %lu ms; 0xE08 fail %u->%u, timeout %u->%u, last=0x%08X%s", k_tag,
       NtStr(R.SubmitNt), (unsigned long long)R.FenceValue, (R.FenceOk != 0) ? "reached" : "not reached",
       (unsigned long)R.FenceMs, R.Before.Fail, R.After.Fail, R.Before.Timeout, R.After.Timeout, R.Last,
       (R.E08Ok != 0) ? "" : " (0xE08 not read)");
  if (Submitted == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "the submission returned %s (not STATUS_SUCCESS)", NtStr(R.SubmitNt));
  }
  if (R.E08Ok == 0) {
    VpEtwFaultNote(&Ok, Why, WhyCap, "Escape 0xE08 VIDEO_STATE could not be read before or after the submission");
  } else {
    if (R.After.Fail <= R.Before.Fail) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 fail did not rise (before %u, after %u): the hardware timeout did not "
                     "reach the job", R.Before.Fail, R.After.Fail);
    }
    if (R.After.Timeout != R.Before.Timeout) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "0xE08 timeout rose (before %u, after %u): the 1.2 s software budget ended the "
                     "job, not the unit's own 1.0 s watchdog", R.Before.Timeout, R.After.Timeout);
    }
  }
  if (Submitted != 0) {
    if (VpWaitStepLine(A, "vdec: job ", " failed (", 1, 3000u, &Hit) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: job ... failed (...)\" line appeared within 3000 ms of the "
                     "submission");
    } else {
      char One[512];

      VpCopyLine(Hit, One, sizeof(One));
      Info("%s: the driver logged: %s", k_tag, One);
      if (VpEtwFaultFailLine(Hit, Verdict, sizeof(Verdict), &Status) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the job failed line has no verdict or 0x380 reading: %s", One);
      } else {
        if (strcmp(Verdict, "timeout") != 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the job was judged \"%s\", want timeout: %s", Verdict, One);
        } else if ((Status & 0x20u) == 0u) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "0x380 = 0x%08X has no timeout bit (0x20): %s", Status, One);
        }
        if (VpEtwFaultJobNo(Hit, &FailFence) == 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the job failed line has no job number: %s", One);
        }
      }
      if (VpWaitStepLine(A, "hardware timeout ownership: ", " us since the start bit", 0, 2000u, &Tmo) == 0) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "no hardware timeout ownership line appeared within 2000 ms: the job failure "
                       "was not read as the unit's own watchdog");
      } else {
        char Two[512];

        VpCopyLine(Tmo, Two, sizeof(Two));
        Info("%s: log: %s", k_tag, Two);
        if (VpEtwFaultTmoUs(Tmo, FailFence, &TmoUs) == 0) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the hardware timeout ownership line is not for job %u: %s",
                         (unsigned)FailFence, Two);
        } else if ((TmoUs < 900000ull) || (TmoUs >= 1200000ull)) {
          VpEtwFaultNote(&Ok, Why, WhyCap, "the unit's watchdog ended the job after %llu us, want 0.9 to 1.2 s "
                         "(the 1.0 s reg032 floor, still before the 1.2 s software budget): %s",
                         (unsigned long long)TmoUs, Two);
        }
      }
    }
    if (VpWaitStepLine(A, "vdec: engine reset (", " done: ", 0, 15000u, &Rst) == 0) {
      VpEtwFaultNote(&Ok, Why, WhyCap, "no \"vdec: engine reset (...) done\" line appeared within 15000 ms of the "
                     "timeout");
    } else {
      char One[512];

      VpCopyLine(Rst, One, sizeof(One));
      Info("%s: log: %s", k_tag, One);
      if (strstr(Rst, "engine reset (decoder error) done") == NULL) {
        VpEtwFaultNote(&Ok, Why, WhyCap, "the engine reset line is not the decoder-error one: %s", One);
      }
    }
  }

Done:
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  if (Submitted != 0) {
    char Rec[512];
    int  RecOk;

    Rec[0] = '\0';
    RecOk = VpEtwFaultRecoverPcm(A, Pcm, Expect, ExpectLen, k_tag, Rec, sizeof(Rec));
    if ((RecOk == 0) && (Ok != 0)) {
      snprintf(Why, WhyCap, "%s", Rec);
      Ok = 0;
    }
  } else if (A->DeviceLost != 0) {
    (void)VpDeviceRebuild(A, k_tag);
  }
  free(Bad);
  free(Expect);
  return Ok;
}

/* -etwfault 一项：两条真实故障（用例 A 越页短输出、用例 B 坏 slice_type），各写一行 TEST，之后各自重建
   设备并解一帧 176x144 I_PCM。开关单独运行、与 -fault 互斥（裁决在 VpEtwFaultGate）。 */
static void
RunEtwFaultGroup (APP *A)
{
  static const char k_page[] = "etwfault_pageshort";
  static const char k_slice[] = "etwfault_slicetype";
  char Why[768];
  int  Ok;

  Why[0] = '\0';
  Ok = VpEtwFaultPageShortCase(A, Why, sizeof(Why));
  Test(k_page, Ok, Why);
  Why[0] = '\0';
  Ok = VpEtwFaultSliceTypeCase(A, Why, sizeof(Why));
  Test(k_slice, Ok, Why);
}

/* ---- -enginetdr：系统模拟的引擎超时 ------------------------------------------------------------------------------ */

#define VP_ETDR_FRAMES   32u      /* 转义之前不等完成、连续提交的帧数 */
#define VP_ETDR_WAIT_MS  10000u   /* 转义之后等驱动 ResetEngine 结论行的上限：大于系统的超时判定 TdrDelay（缺省 2 秒）
                                     与 DDI 返回时限 TdrDdiDelay（缺省 5 秒）之和（windows-driver-docs-pr/display/
                                     tdr-registry-keys.md） */

/* 系统的"模拟一个引擎超时"：D3DKMTEscape，Type = D3DKMT_ESCAPE_TDRDBGCTRL，数据是 D3DKMT_TDRDBGCTRL_ESCAPE，
   TdrControl = D3DKMT_TDRDBGCTRLTYPE_ENGINETDR，NodeOrdinal 是要超时的节点 [SDK: shared/d3dkmthk.h]。
   D3DKMT_ESCAPE 的 hDevice 与 hContext 在头文件里标为可选；这个转义按适配器与节点序作用，两者都传 0，Flags 全 0。 */
static NTSTATUS
VpEngineTdrEscape (APP *A, uint32_t Node)
{
  D3DKMT_TDRDBGCTRL_ESCAPE T;
  D3DKMT_ESCAPE            E;

  memset(&T, 0, sizeof(T));
  T.TdrControl = D3DKMT_TDRDBGCTRLTYPE_ENGINETDR;
  T.NodeOrdinal = Node;
  memset(&E, 0, sizeof(E));
  E.hAdapter = A->hAdapter;
  E.Type = D3DKMT_ESCAPE_TDRDBGCTRL;
  E.pPrivateDriverData = &T;
  E.PrivateDriverDataSize = (UINT)sizeof(T);
  return D3DKMTEscape(&E);
}

/* -enginetdr 一项 enginetdr（单独运行，不进缺省组）：经系统的复位路径（DxgkDdiResetEngine）复位视频节点。
   1. 1920x1080 I_PCM 关键帧准备一次，同一份写表不等完成、连续提交 VP_ETDR_FRAMES 次。系统只在节点的硬件队列里
      有包时才调 DxgkDdiResetEngine（tdr-changes-in-windows-8.md 的复位次序第 4 步：没有包时直接退出）；一帧读约
      3 MiB 码流，整段提交让转义到达时节点上仍有正在执行与排队的作业。
   2. 发一次转义。每次运行只发一次：系统在 TdrLimitTime 之内的多次超时恢复会升级为整卡失败。转义被拒时等最后一帧
      的栅栏，记 SKIP 并写出返回的 NTSTATUS。
   3. 等驱动的 ResetEngine 结论行（上限 VP_ETDR_WAIT_MS），读出中止栅栏号，与复位之前本进程最后一个完成行的
      栅栏号比较：不小于才满足系统的要求。
   4. 系统把被中止作业所属的设备置为出错：拆解码缓冲、重建设备与上下文，再解一帧同一关键帧，输出逐字节比对。
   PASS = 转义被受理、结论行出现并读得出中止栅栏号、它不小于复位之前的最后完成值（有完成行时）、重建之后那一帧通过。 */
static void
RunEngineTdrGroup (APP *A)
{
  static const char k_name[] = "enginetdr";
  VP_PLAN          *Plan = &g_plans[1];
  uint8_t          *Key = NULL;
  uint8_t          *Skip = NULL;
  uint8_t          *Expect = NULL;
  uint32_t          KeyLen = 0u;
  uint32_t          SkipLen = 0u;
  size_t            ExpectLen;
  VPD_DEC           D;
  VPD_FRAME_IN      In;
  VPD_FRAME_RESULT  R;
  RKG_VID_SUB_PRIV  Sp;
  VP_ETDR_SCAN      Scan;
  const char       *Hit;
  size_t            Mark;
  uint32_t          Sent;
  UINT64            LastFence = 0u;
  NTSTATUS          SubmitNt = 0;
  NTSTATUS          Nt;
  DWORD             FenceMs = 0u;
  DWORD             T0;
  int               FenceOk;
  int               HaveD = 0;
  int               Ok = 1;
  char              Why[768];

  Why[0] = '\0';
  memset(&D, 0, sizeof(D));
  if (VpPcmPrepare(Plan, 1920u, 1080u, "pcm-1920x1080", "pcm_1920x1080", &Key, &KeyLen, &Skip, &SkipLen) == 0) {
    Info("%s: %s", k_name, g_why);
    Test(k_name, 0, g_why);
    return;
  }
  ExpectLen = (size_t)1920u * 1080u + (size_t)1920u * (1080u / 2u);
  Expect = VpPcmExpected(1920u, 1080u);
  if (Expect == NULL) {
    Test(k_name, 0, "malloc failed for the expected NV12");
    free(Key);
    free(Skip);
    return;
  }
  if (VpdDecInit(A, &D, 1920u, 1080u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Test(k_name, 0, "the decode buffers could not be created (see the INFO lines above)");
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }
  HaveD = 1;
  memset(&In, 0, sizeof(In));
  In.Pic = &Plan->Frame[0].Pic;
  In.Qm = &Plan->Frame[0].Qm;
  In.Slices = Plan->Frame[0].Slices;
  In.SliceCount = Plan->Frame[0].SliceCount;
  In.StreamCpu = Plan->Frame[0].Data;
  In.StreamLength = Plan->Frame[0].Bytes;
  In.TimeoutThreshold = 0u;
  if (VpdDecFramePrep(A, &D, &In, &R, &Sp) == 0) {
    snprintf(Why, sizeof(Why), "the library refused the 1920x1080 I_PCM key frame: %s = %u (%s)",
             (R.Field != NULL) ? R.Field : "?", R.FieldValue, vcodec_h264_reason_name(R.BuildCode));
    Test(k_name, 0, Why);
    VpdDecDestroy(A, &D);
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 1. 连续提交，不等完成。之前先把日志读到当前，Mark 之后的就是这一项的日志 */
  (void)StepRead(A);
  Mark = A->RunLen;
  for (Sent = 0u; Sent < VP_ETDR_FRAMES; Sent++) {
    if (VpdDecFrameSend(A, &D, &Sp, &R) == 0) {
      SubmitNt = R.SubmitNt;
      break;
    }
    LastFence = R.FenceValue;
  }
  Info("%s: %u of %u 1920x1080 I_PCM frame(s) submitted without waiting, last monitored fence value %llu%s%s", k_name,
       (unsigned)Sent, VP_ETDR_FRAMES, (unsigned long long)LastFence, (Sent < VP_ETDR_FRAMES) ? "; the next returned " : "",
       (Sent < VP_ETDR_FRAMES) ? NtStr(SubmitNt) : "");
  if (Sent == 0u) {
    snprintf(Why, sizeof(Why), "the first submission returned %s; the escape was not sent", NtStr(SubmitNt));
    Test(k_name, 0, Why);
    VpdDecDestroy(A, &D);
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 2. 一次转义 */
  Nt = VpEngineTdrEscape(A, VP_NODE_VIDEO);
  Info("%s: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal %u) returned %s", k_name,
       VP_NODE_VIDEO, NtStr(Nt));
  if (Nt != 0) {
    FenceOk = VpdFenceWait(A, D.hFence, LastFence, &FenceMs);
    Info("%s: monitored fence %llu %s after %lu ms (no reset: the queued frames finish normally)", k_name,
         (unsigned long long)LastFence, (FenceOk != 0) ? "reached" : "not reached", (unsigned long)FenceMs);
    VpdDecDestroy(A, &D);
    printf("TEST %s SKIP  the system refused the simulated engine timeout: D3DKMTEscape(D3DKMT_ESCAPE_TDRDBGCTRL, "
           "D3DKMT_TDRDBGCTRLTYPE_ENGINETDR, NodeOrdinal %u) returned %s\n", k_name, VP_NODE_VIDEO, NtStr(Nt));
    free(Expect);
    free(Key);
    free(Skip);
    return;
  }

  /* 3. 等驱动的 ResetEngine 结论行 */
  memset(&Scan, 0, sizeof(Scan));
  T0 = GetTickCount();
  for (;;) {
    (void)StepRead(A);
    VpEtdrScan(A->Run + Mark, A->PidTag, VP_NODE_VIDEO, &Scan);
    if ((Scan.ResetLine != NULL) || ((GetTickCount() - T0) >= VP_ETDR_WAIT_MS)) {
      break;
    }
    Sleep(VP_POLL_MS);
  }
  if (Scan.ResetLine == NULL) {
    Ok = 0;
    snprintf(Why, sizeof(Why), "no \"tdr: ResetEngine node %u (video ...)\" line appeared within %u ms of the accepted "
             "escape; the system calls DxgkDdiResetEngine only while the node has packets in its hardware queue "
             "(%u frame(s) were queued, %u job done line(s) of this process followed)", VP_NODE_VIDEO, VP_ETDR_WAIT_MS,
             (unsigned)Sent, (unsigned)Scan.DoneCount);
  } else {
    Info("%s: log (after %lu ms): %s", k_name, (unsigned long)(GetTickCount() - T0), OneLine(Scan.ResetLine));
    Hit = LineFind(A, A->Run + Mark, "vdec: ResetEngine node ", " reset in turn", 0);
    if (Hit != NULL) {
      Info("%s: log: %s", k_name, OneLine(Hit));
    }
    Hit = LineFind(A, A->Run + Mark, "engine reset (system request) done: ", " aborted", 0);
    if (Hit != NULL) {
      Info("%s: log: %s", k_name, OneLine(Hit));
    }
    if (Scan.HaveAborted == 0) {
      Ok = 0;
      snprintf(Why, sizeof(Why), "the ResetEngine line has no readable \"last aborted fence <n>\": %s",
               OneLine(Scan.ResetLine));
    } else if (Scan.DoneCount == 0u) {
      Info("%s: no job done line of this process before the reset: last aborted fence %u is not compared", k_name,
           (unsigned)Scan.Aborted);
    } else {
      Info("%s: last aborted fence %u, the last of %u job done line(s) of this process before the reset is fence %u "
           "(the system requires the aborted fence not to be below the last completed one)", k_name,
           (unsigned)Scan.Aborted, (unsigned)Scan.DoneCount, (unsigned)Scan.LastDone);
      if (VpEtdrFenceOk(Scan.Aborted, Scan.LastDone) == 0) {
        Ok = 0;
        snprintf(Why, sizeof(Why), "the driver returned last aborted fence %u, below fence %u that the node completed "
                 "before the reset (the system bug-checks 0x119 for this)", (unsigned)Scan.Aborted,
                 (unsigned)Scan.LastDone);
      }
    }
  }
  FenceOk = VpdFenceWait(A, D.hFence, LastFence, &FenceMs);
  Info("%s: monitored fence %llu %s after %lu ms (recorded only: frames aborted by the reset do not complete)", k_name,
       (unsigned long long)LastFence, (FenceOk != 0) ? "reached" : "not reached", (unsigned long)FenceMs);

  /* 4. 重建设备与上下文，再解一帧 */
  VpdDecDestroy(A, &D);
  HaveD = 0;
  if (VpDeviceRebuild(A, k_name) == 0) {
    Ok = 0;
    strncat(Why, "; the device and context could not be rebuilt after the engine reset", sizeof(Why) - strlen(Why) - 1u);
  } else if (VpdDecInit(A, &D, 1920u, 1080u, 1u, 8u, 1u, Plan->MaxStreamBytes, 2u) == 0) {
    Ok = 0;
    strncat(Why, "; the decode buffers could not be created on the new device", sizeof(Why) - strlen(Why) - 1u);
  } else {
    HaveD = 1;
    if (VpQuietFrame(A, &D, &Plan->Frame[0], Expect, ExpectLen, k_name) == 0) {
      Ok = 0;
      strncat(Why, "; the 1920x1080 I_PCM frame after the rebuild did not pass", sizeof(Why) - strlen(Why) - 1u);
    }
  }
  Test(k_name, Ok, Why);
  if (Ok != 0) {
    Info("%s: the system reset node %u once and a 1920x1080 I_PCM frame decoded after the rebuild", k_name, VP_NODE_VIDEO);
  }
  if (HaveD != 0) {
    VpdDecDestroy(A, &D);
  }
  free(Expect);
  free(Key);
  free(Skip);
}

#include "vdecprobe_av1dec.h"     /* AV1 的节点 2 提交路径与 -av1、-av1fault 组；用 VpFindUnmapped 与 VpWaitStepLine */

#include "vdecprobe_vlunit.h"     /* VDPU121 与 rkjpegd 两个单元的直接提交公共段；用 VpDeviceRebuild 与 dec.h 的块函数 */
#include "vdecprobe_vp8.h"        /* VP8 的 Host 解析、-vp8 组与 -dump 的 VP8 部分；MD5 取 av1.h */
#include "vdecprobe_jpeg.h"       /* JPEG 的 Host 解析、-jpeg 与 -jpegreject 组、-dump 的 JPEG 部分 */

#include "vdecprobe_mcore.h"      /* 两核组：设备段用 VpDeviceRebuild、VpVectorPrepare 与帧函数的两半；纯逻辑段由 vdecprobe_test.c 单独包含 */

#include "vdecprobe_conffile.h"   /* 一致性码流的建段与 -scan；用上面各组的 -dump 取址函数与写表入口 */

#include "vdecprobe_confrun.h"    /* 一致性码流经系统视频接口解码时的共用帧循环（-via）；参照的读入 VcrExpectLoad 直通方式也用 */

#include "vdecprobe_mpegdec.h"    /* MPEG-1/2 与 MPEG-4 Part 2：-mpeg2、-mpeg1、-mpeg4 的 VDPU121 直接提交与 -dump 的 MPEG 部分、四个开关的登记 */

/* ---- 一致性码流的 -file 解码 ------------------------------------------------------------------------------------ */

/* -md5 的逐帧清单与 -md5all 的整段摘要：两项都可缺，都缺时这一段只判五条判据的其余四条、
   结论记 decoded。读入与核对是 vdecprobe_confrun.h 的 VcrExpectLoad（-via 的帧循环用同一个函数，
   原因串两种方式逐字相同）；调用方用完以 VpConfExpectFree 释放。返回 0 时 Why 是读不进来、格式
   不对或分配不到的原因。 */
static int
VpConfExpect (APP *A, VDC_EXPECT *Expect, char *Why, size_t Cap)
{
  return VcrExpectLoad (A->Av1Md5, A->Md5All, Expect, Why, Cap);
}

/* 释放 VpConfExpect 分配的逐帧清单表。 */
static void
VpConfExpectFree (VDC_EXPECT *Expect)
{
  VcrExpectFree (Expect);
}

/* -file 的 CONF 行（不进入解码就结束的段）：原因就是这条失败的前提。Result 是 VCF_FAIL（设备的
   某个前提不通）、VCF_ERROR（参照文件读不进来或格式不对），或旧格式建段与布局核对报出的结论
   （VCF_UNSUPPORTED、VCF_PARSER 等）。TEST 行由调用前提各项与 VpFileExpectFailed 自己写。 */
static void
VpFileConfLine (APP *A, uint32_t Codec, uint32_t Result, const char *Why)
{
  VCF_CONF C;
  char     Name[128];

  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  memset (&C, 0, sizeof (C));
  C.Name = Name;
  C.Codec = Codec;
  C.Result = Result;
  C.FirstBad = VCF_NO_INDEX;
  C.Reason = Why;
  VcfWriteConf (&C);
}

/* -file 的参照（-md5 的逐帧清单、-md5all 的整段摘要）读不进来或格式不对：写 <段名>-init 的
   TEST 行与 result=error 的 CONF 行，不找适配器。 */
static void
VpFileExpectFailed (APP *A, uint32_t Codec, const char *Why)
{
  char Name[128];
  char InitName[160];

  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  Test (InitName, 0, Why);
  VpFileConfLine (A, Codec, VCF_ERROR, Why);
}

/*
 * -vp9 -file：一段磁盘上的 WebM 或 VP9 的 IVF。建段由 VcfBuildVp9 做（拆超帧、解各帧的
 * 非压缩头），解码初始化与逐帧提交沿用 -vp9 组；显示帧按 I420 口径算 MD5 并送进 -md5 的
 * 清单与 -md5all 的整段摘要，末尾写一行 CONF。建段失败时能力之外与解析器限制记 SKIP，
 * 其余记 FAIL；两种都写 CONF。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记
 * 一条失败，保证退出码为 1。
 */
static void
RunVp9File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  VDV_VP9_SEGMENT View;
  VPD9_DEC        D;
  VPD9_FILE_RUN   Run;
  VCF_CONF        Conf;
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_VP9;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_VP9, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (VpSegmentDevice (A, Seg.Vp9.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  memset (&View, 0, sizeof (View));
  View.Name = Seg.Vp9.C.Name;
  View.Width = Seg.Vp9.C.Width;
  View.Height = Seg.Vp9.C.Height;
  View.Profile = Seg.Vp9.Profile;
  View.FrameCount = Seg.Vp9.C.FrameCount;
  View.DisplayCount = Seg.Vp9.C.OutputCount;
  View.Frames = Seg.Vp9.Frames;
  if (Vpd9DecInit (A, &D, &View) == 0) {
    /* 库在布局一层拒绝宽、高或位深是能力之外（与 -scan 的分类表同一套码），记 SKIP 与
       unsupported；其余建不起来的记 FAIL。 */
    if ((D.LayoutCode != VCODEC_VP9_LAYOUT_OK) &&
        (VcfClassifyVp9Lib (VCF_VP9_LIB_LAYOUT, D.LayoutCode) == VCF_UNSUPPORTED)) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                (D.LayoutField != NULL) ? D.LayoutField : "?", (unsigned)D.LayoutValue,
                vcodec_vp9_layout_reason_name (D.LayoutCode));
      printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
      Conf.Result = VCF_UNSUPPORTED;
      Conf.Reason = ConfWhy;
    } else {
      Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
      Conf.Result = VCF_FAIL;
      Conf.Reason = "the decode buffers could not be created";
    }
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Vpd9FileBegin (&Run, Expect, View.Name);
  Vpd9FileRunSeg (A, &D, &View, &Run);
  Vpd9DecDestroy (A, &D);
  Vpd9FileRunEnd (&Run, Digest);

  /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if ((Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/*
 * 旧格式（MPEG-1/2、MPEG-4 Part 2、VP8）文件段的布局核对。解码方式在提交作业之前，按 VDPU121 的布局一层
 * （vcodec_vdpu121_layout，L 为 NULL 时只核尺寸，上下限 48..1920 x 48..1088）逐个子段核宽高：越界的段记
 * unsupported、不提交作业，与 -scan 逐幅过库得出的结论相同（conformance/design.md 的"结果分类"）。不先核时
 * 建解码缓冲在同一处被拒，段会被记成 fail。越界时 Why 写子段号、宽高与库的原因码并回 1。
 */
static int
VpLegacyLayoutRefused (uint32_t Sub, uint32_t Width, uint32_t Height, char *Why, size_t Cap)
{
  uint32_t Code = vcodec_vdpu121_layout (Width, Height, NULL);

  if (Code == VCODEC_VDPU121_OK) {
    return 0;
  }
  snprintf (Why, Cap, "sub-segment %u: vcodec_vdpu121_layout refused %ux%u (%s)", (unsigned)Sub, (unsigned)Width,
            (unsigned)Height, vcodec_vdpu121_reason_name (Code));
  return 1;
}

/* MPEG 段的布局核对：按 C.Codec 取 M2 或 M4 的子段表，宽高与 VlkDecInit 建缓冲时的一对相同（宏块数乘 16）。 */
static int
VpMpegLayoutRefused (const VCF_MPEG_SEG *Seg, char *Why, size_t Cap)
{
  uint32_t Sub;

  if (Seg->C.Codec == VCF_CODEC_MPEG4) {
    for (Sub = 0u; Sub < Seg->M4.SubSegments; Sub++) {
      if (VpLegacyLayoutRefused (Sub, Seg->M4.Sub[Sub].MbWidth * 16u, Seg->M4.Sub[Sub].MbHeight * 16u, Why, Cap) != 0) {
        return 1;
      }
    }
    return 0;
  }
  for (Sub = 0u; Sub < Seg->M2.SubSegments; Sub++) {
    if (VpLegacyLayoutRefused (Sub, Seg->M2.Sub[Sub].MbWidth * 16u, Seg->M2.Sub[Sub].MbHeight * 16u, Why, Cap) != 0) {
      return 1;
    }
  }
  return 0;
}

/*
 * -vp8 -file：一段磁盘上的 VP80 IVF。建段由 VcfBuildVp8 做（IVF 拆帧、关键帧换显示尺寸处切子段），解码
 * 初始化与逐帧提交沿用 -vp8 组（vdecprobe_vp8.h 的 Vp8dFileRunSeg），显示帧按 I420 口径算 MD5 并送进
 * -md5 的清单与 -md5all 的整段摘要，末尾写一行 CONF。建段失败时能力之外与解析器限制记 SKIP，其余记 FAIL；
 * 两种都写 CONF。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记一条失败，保证退出码为 1。
 */
static void
RunVp8File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  VCF_CONF        Conf;
  VP8D_FILE_RUN   Run;
  VP8H_STATE      State;
  VPU_UNIT        U;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  uint32_t        Sub;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  ConfWhy[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_VP8;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_VP8, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  /* 子段的尺寸越出 VDPU121 的布局（Vp8dBufInit 用同一对宽高）：记 SKIP 与 unsupported，不建上下文、不提交作业。 */
  for (Sub = 0u; Sub < Seg.Vp8.V8.SubSegments; Sub++) {
    if (VpLegacyLayoutRefused (Sub, Seg.Vp8.V8.Sub[Sub].Width, Seg.Vp8.V8.Sub[Sub].Height, Why, sizeof (Why)) != 0) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
      Conf.Result = VCF_UNSUPPORTED;
      Conf.Reason = Why;
      VcfWriteConf (&Conf);
      VcfSegFree (&Seg);
      return;
    }
  }

  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_VDPU121, RKG_VID_NODE_NAME_STR_VDPU121, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_FAIL;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Vp8hStateInit (&State);
  Vp8dFileBegin (&Run, Expect, Seg.Vp8.C.Name);
  for (Sub = 0u; Sub < Seg.Vp8.C.SubSegments; Sub++) {
    Vp8dFileRunSeg (A, &U, &State, &Seg.Vp8.V8, Sub, &Run);
  }
  Vp8dFileRunEnd (&Run, Digest);
  VpuEnd (A, &U);

  /* 段的读数行：帧数、子段数与显示帧数只记录，判据是逐帧清单与整段摘要两项。 */
  Info ("%s: vp8: %u frame(s) in %u sub-segment(s); %u display frame(s) hashed; %u hidden frame(s)",
        Seg.Vp8.C.Name, (unsigned)Seg.Vp8.C.FrameCount, (unsigned)Seg.Vp8.C.SubSegments,
        (unsigned)Run.Verdict.OutputFrames, (unsigned)Run.Hidden);

  /* "对照规则"：两项参照都相符记 pass，任一项不符记 fail，两项都没有记 decoded。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u display frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;
  VcfWriteConf (&Conf);
  if ((Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/*
 * -jpeg -file：一份磁盘上的 JPEG。一个文件一段一帧：段由 VcfBuildJpeg 建（VpjFrameInfo 走标记段、
 * VpjFileReject 核能力），VpjParse 的结果与 WIC 的参照由 main 在找适配器之前取好（JpegSegOk）。这里
 * 在 RKJPEGD 的上下文上直接提交这一帧，判据沿用 -jpeg 组（VpjJudgeNv12：亮度与色度 PSNR 都不低于
 * 40 dB，读数写进 INFO 行），输出按 I420 口径算一帧的 MD5，末尾写一行 CONF。
 *
 * 段末的 frames=1/1 表示这一个文件只有一帧；md5 是硬件输出的摘要，右边恒为 -（参照是 WIC 解出的
 * 像素，不是摘要）。PSNR 不到 40 dB 时记 fail、first_bad=0，与其余 -file 组的定位口径相同。
 */
static void
RunJpegFile (APP *A, const VCF_SEG *Seg, const VPJ_PARSE *P, const VPJ_REF *Ref)
{
  const VCF_COMMON *C = VcfSegCommon (Seg);
  VPU_UNIT          U;
  VPJ_DIRECT        Dr;
  VDC_HASH          Hash;
  VDC_FRAME         Frame;
  VCF_CONF          Conf;
  uint8_t           Digest[VPA_MD5_DIGEST_BYTES];
  char              Hex[VPA_MD5_HEX_BYTES];
  char              Name[128];
  char              InitName[192];
  char              Why[640];
  int               Decoded = 0;
  int               Ok;

  Why[0] = '\0';
  Hex[0] = '\0';
  memset (&Dr, 0, sizeof (Dr));
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_JPEG;
  Conf.FirstBad = VCF_NO_INDEX;

  if (VpuBegin (A, &U, RKG_VID_SUB_UNIT_RKJPEGD, RKG_VID_NODE_NAME_STR_RKJPEGD, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_FAIL;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    return;
  }
  Ok = VpjFileImage (A, &U, Name, P, C->Data, (uint32_t)C->Bytes, Ref, &Dr, &Decoded, Why, sizeof (Why));
  if (Ok != 0) {
    /* 输出的 MD5：按 I420 口径取一帧（NV12 布局，宽高取 SOF 的显示尺寸），与其余 -file 组同一口径。 */
    memset (&Frame, 0, sizeof (Frame));
    Frame.Luma    = Dr.Out;
    Frame.Chroma  = Dr.Out + Dr.ChromaOffset;
    Frame.Stride  = Dr.Pitch;
    Frame.Width   = P->Width;
    Frame.Height  = P->Height;
    Frame.Layout  = VDC_LAYOUT_NV12;
    VdcHashInit (&Hash);
    VdcHashFrame (&Hash, &Frame, Digest);
    VpaMd5Hex (Digest, Hex);
  }
  Info ("%s: jpeg: %ux%u %s, %u component(s), %u scan(s), restart %u; one frame of the file, %s",
        Name, (unsigned)P->Width, (unsigned)P->Height, VpjSamplingName (P->Sampling), (unsigned)P->Components,
        (unsigned)P->ScanCount, (unsigned)P->Pp.restartInterval, (Ok != 0) ? "compared with WIC" : "failed");
  Test (Name, Ok, Why);
  VpuEnd (A, &U);
  Conf.Result = (Ok != 0) ? VCF_PASS : VCF_FAIL;
  Conf.Frames = (Decoded != 0) ? 1u : 0u;
  Conf.HasExpected = 1;
  Conf.Expected = 1u;
  Conf.FirstBad = (Ok != 0) ? VCF_NO_INDEX : 0u;
  Conf.Md5 = (Ok != 0) ? Hex : NULL;
  Conf.ExpectedMd5 = NULL;
  Conf.Reason = (Ok != 0) ? NULL : Why;
  VcfWriteConf (&Conf);
  VpjDirectFree (&Dr);
}

/* ---- -av1 -file：逐帧的摘要与对照 ------------------------------------------------------------------------------- */

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有
   清单时只数输出帧）；FirstBad 是第一张不符的输出帧（从 0 计）；Skip 为 1 表示第一帧被库
   按能力拒绝、这一段不再提交余下的帧，SkipWhy 是那行 SKIP 的原因。 */
typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;   /* -md5 与 -md5all 两项参照；两项都没有时 Verdict 记 decoded */
  const char       *Name;     /* 段名，次序线索行与 SKIP 行用 */
  uint32_t          Submitted;/* 已经交给库的帧数，用来认第一帧 */
  uint32_t          FirstBad;
  int               Skip;
  int               Grid;     /* -grid：每个输出帧另写三个平面的分块网格（只作判读） */
  VDC_SAMPLE_RECT   Rect[VDC_RECT_MAX]; /* -rect：指定输出帧或解码帧的矩形样值（只作判读）；RectCount 为 0 时不写 */
  uint32_t          RectCount;
  int               DecMd5;   /* -decmd5：每个交给硬件的帧另写三个平面的 MD5（只作判读） */
  uint32_t          Exp;     /* -av1exp：VPA_AV1EXP_* 的组合，交给库之前改写 DXVA（只作对照实验） */
  char              SkipWhy[512];
  char              Why[512];
} VP_AV1_FILE_RUN;

/* 一段的开始：整段 MD5 上下文清成初值，对照按参照的有无起步。 */
static void
VpAv1FileBegin (VP_AV1_FILE_RUN *Run, const VDC_EXPECT *Expect, const char *Name)
{
  memset (Run, 0, sizeof (*Run));
  Run->Expect = Expect;
  Run->Name = Name;
  Run->FirstBad = VDC_NO_INDEX;
  VdcHashInit (&Run->Hash);
  VdcVerdictBegin (&Run->Verdict, Expect);
}

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static void
VpAv1FileFail (VP_AV1_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/* 一个表面的 I420 视图：亮度在后处理器输出块的起点，色度在它的色度偏移；8 位是 NV12
   （U、V 交错），10 位是 P010（16 位样本的高端是 10 位值，口径里右移 6 位）。宽高取这一
   帧的可见尺寸：帧间变分辨率时表面按段的最大尺寸分配，每帧只哈希自己的可见区。 */
static void
VpAv1FileView (const VPDA1_DEC *D, uint32_t Surface, uint32_t Width, uint32_t Height, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Pp[Surface].Cpu;

  F->Luma = Base;
  F->Chroma = Base + (size_t)D->Layout.Pp.ChromaOffset;
  F->Stride = D->Stride;
  F->Width = Width;
  F->Height = Height;
  F->Layout = (D->BitDepth == VCODEC_AV1_BIT_DEPTH_10) ? VDC_LAYOUT_P010 : VDC_LAYOUT_NV12;
}

/* 一帧的摘要与清单同序号的一项对照。返回 1 = 相符或没有清单；不符时把说明写进 Why。
   ShowExisting 为 1 时这帧是 show_existing_frame（Surface 是它所指的参考槽）。FAIL 行文
   与内置段（Vpda1FrameTest，aaafb8d61）的原句逐字一致：摘要不符带 stride、对齐高度与位深，
   清单不够长时分显示帧与 show_existing_frame 两种原句。 */
static int
VpAv1FileCompare (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, uint32_t Index, uint32_t Surface,
                  int ShowExisting, const char *Hex, char *Why, size_t Cap)
{
  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    return 1;
  }
  if (Index >= Run->Expect->Count) {
    if (ShowExisting != 0) {
      snprintf (Why, Cap, "show_existing_frame has display index %u, the vector header has %u MD5 line(s)",
                (unsigned)Index, (unsigned)Run->Expect->Count);
    } else {
      snprintf (Why, Cap, "display index %u is outside the %u MD5 line(s)", (unsigned)Index,
                (unsigned)Run->Expect->Count);
    }
    return 0;
  }
  if (strcmp (Hex, Run->Expect->Entries[Index].Hex) != 0) {
    if (ShowExisting != 0) {
      snprintf (Why, Cap, "show_existing_frame: surface %u output md5 %s differs from the expected %s", Surface,
                Hex, Run->Expect->Entries[Index].Hex);
    } else {
      snprintf (Why, Cap, "output md5 %s differs from the expected %s (stride %u, aligned height %u, bit depth "
                "%u)", Hex, Run->Expect->Entries[Index].Hex, D->Stride, D->HeightAligned, D->BitDepth);
    }
    return 0;
  }
  return 1;
}

/* 一帧没有算出摘要（表面号越界、参考槽空）时仍按输出次序占一个序号：有清单时按不符记，
   没有清单时只数输出帧。 */
static void
VpAv1FileNoDigest (VP_AV1_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 给了 -rect 时，序号对上的帧把每块矩形逐行写出（VdcRectLine）：
     "<帧名>: diag: <output|decoded> frame <n> rect <y|u|v> <x>,<y> <宽>x<高> row <行> <样值…>"
   Dec 为 0 时 Index 是输出序号、只取不带 d 的矩形；为 1 时是解码序号、只取带 d 的矩形。宽高是裁到平面之内的
   实际值；矩形的左上角在平面外时写一行说明。只作判读。 */
static void
VpAv1FileRectLines (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t Index,
                    uint32_t Dec, uint32_t Surface, uint32_t Width, uint32_t Height)
{
  static const char *const PlaneName[3] = { "y", "u", "v" };
  const char *Kind = (Dec != 0u) ? "decoded" : "output";
  VDC_FRAME View;
  char      Line[VDC_RECT_MAX_W * 4u + 1u];
  uint32_t  I;
  int       HaveView = 0;

  for (I = 0u; I < Run->RectCount; I++) {
    const VDC_SAMPLE_RECT *R = &Run->Rect[I];
    uint32_t        PW = (R->Plane == 0u) ? Width : (Width + 1u) / 2u;
    uint32_t        PH = (R->Plane == 0u) ? Height : (Height + 1u) / 2u;
    uint32_t        W;
    uint32_t        H;
    uint32_t        Row;

    if (R->Out != Index || R->Dec != Dec) {
      continue;
    }
    if (R->X >= PW || R->Y >= PH) {
      Info ("%s: diag: %s frame %u rect %s %u,%u outside the %ux%u plane", Name, Kind, (unsigned)Index,
            PlaneName[R->Plane], (unsigned)R->X, (unsigned)R->Y, (unsigned)PW, (unsigned)PH);
      continue;
    }
    if (HaveView == 0) {
      VpAv1FileView (D, Surface, Width, Height, &View);
      HaveView = 1;
    }
    W = (R->W < PW - R->X) ? R->W : PW - R->X;
    H = (R->H < PH - R->Y) ? R->H : PH - R->Y;
    for (Row = 0u; Row < H; Row++) {
      if (VdcRectLine (&View, R->Plane, R->X, R->Y + Row, W, Line, sizeof (Line)) == 0u) {
        continue;
      }
      Info ("%s: diag: %s frame %u rect %s %u,%u %ux%u row %u %s", Name, Kind, (unsigned)Index, PlaneName[R->Plane],
            (unsigned)R->X, (unsigned)R->Y, (unsigned)W, (unsigned)H, (unsigned)(R->Y + Row), Line);
    }
  }
}

/* 三行分块网格（VdcGridLine）："<帧名>: diag: <output|decoded> frame <n> grid <y|u|v> block <边长> <列>x<行>
   <格子>"。电脑上按同一算法算参照帧的网格，逐格比对就能看出不符的块在哪里。只作判读。 */
static void
VpAv1FileGridLines (const VPDA1_DEC *D, const char *Name, const char *Kind, uint32_t Index, uint32_t Surface,
                    uint32_t Width, uint32_t Height)
{
  static const char *const PlaneName[3] = { "y", "u", "v" };
  VDC_FRAME View;
  size_t    Cap = (size_t)VDC_GRID_MAX_CELLS * 4u + (size_t)VDC_GRID_MAX_CELLS + 1u;
  char     *Line = (char *)malloc (Cap);
  uint32_t  Blk = VdcGridBlock (Width, Height);
  uint32_t  Plane;

  if (Line == NULL) {
    Info ("%s: diag: %s frame %u grid skipped: out of memory for %u bytes", Name, Kind, (unsigned)Index,
          (unsigned)Cap);
    return;
  }
  VpAv1FileView (D, Surface, Width, Height, &View);
  for (Plane = 0u; Plane < 3u; Plane++) {
    uint32_t B = (Plane == 0u) ? Blk : Blk / 2u;
    uint32_t W = (Plane == 0u) ? Width : (Width + 1u) / 2u;
    uint32_t H = (Plane == 0u) ? Height : (Height + 1u) / 2u;

    if (VdcGridLine (&View, Plane, B, Line, Cap) == 0u) {
      Info ("%s: diag: %s frame %u grid %s skipped: %ux%u in blocks of %u needs more than %u bytes", Name, Kind,
            (unsigned)Index, PlaneName[Plane], (unsigned)W, (unsigned)H, (unsigned)B, (unsigned)Cap);
      continue;
    }
    Info ("%s: diag: %s frame %u grid %s block %u %ux%u %s", Name, Kind, (unsigned)Index, PlaneName[Plane],
          (unsigned)B, (unsigned)((W + B - 1u) / B), (unsigned)((H + B - 1u) / B), Line);
  }
  free (Line);
}

/* 一帧交给硬件之后（显示与否都算）：给了 -decmd5 时写一行三个平面的 MD5，
     "<帧名>: diag: decoded frame <n> <宽>x<高> planes md5 y=<…> u=<…> v=<…>"
   同时给了 -grid 时再写这一帧的三行网格（"decoded frame <n> grid …"），最后写序号对上的带 d 的 -rect 矩形。
   n 是解码序号（从 0 起，show_existing_frame 不占号），口径与输出帧的 planes 行相同；不显示的参考帧不加胶片
   颗粒，对照的是参照解码器滤波之后、加颗粒之前的帧。只作判读。 */
static void
VpAv1FileDecodedLines (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t DecIndex,
                       uint32_t Surface, uint32_t Width, uint32_t Height)
{
  if (Run->DecMd5 != 0) {
    char Dy[VPA_MD5_HEX_BYTES];
    char Du[VPA_MD5_HEX_BYTES];
    char Dv[VPA_MD5_HEX_BYTES];

    Vpda1PlaneMd5 (D, Surface, 0u, Width, Height, Dy);
    Vpda1PlaneMd5 (D, Surface, 1u, Width, Height, Du);
    Vpda1PlaneMd5 (D, Surface, 2u, Width, Height, Dv);
    Info ("%s: diag: decoded frame %u %ux%u planes md5 y=%s u=%s v=%s", Name, (unsigned)DecIndex, (unsigned)Width,
          (unsigned)Height, Dy, Du, Dv);
    if (Run->Grid != 0) {
      VpAv1FileGridLines (D, Name, "decoded", DecIndex, Surface, Width, Height);
    }
  }
  VpAv1FileRectLines (D, Run, Name, DecIndex, 1u, Surface, Width, Height);
}

/* 没有逐帧清单（只给了 -md5all 或什么都没给）时，每个输出帧另写一行三个平面各自的 MD5：整段
   摘要不符时，拿参照解码器按同一口径（I420、10 位为 16 位小端）逐帧逐平面的摘要对照，就能看出
   哪一帧、哪个平面先错。有清单时不符的帧已由 Vpda1OutputDiag 或
   show_existing 的 diag 行写出，这里不重复。只作判读，不参与判据。
   给了 -grid 时（有没有清单都写）另写三行分块网格（VpAv1FileGridLines）。 */
static void
VpAv1FilePlaneLine (const VPDA1_DEC *D, const VP_AV1_FILE_RUN *Run, const char *Name, uint32_t OutIndex,
                    uint32_t Surface, uint32_t Width, uint32_t Height)
{
  char Dy[VPA_MD5_HEX_BYTES];
  char Du[VPA_MD5_HEX_BYTES];
  char Dv[VPA_MD5_HEX_BYTES];

  if ((Run->Expect == NULL) || (Run->Expect->HasList == 0)) {
    Vpda1PlaneMd5 (D, Surface, 0u, Width, Height, Dy);
    Vpda1PlaneMd5 (D, Surface, 1u, Width, Height, Du);
    Vpda1PlaneMd5 (D, Surface, 2u, Width, Height, Dv);
    Info ("%s: diag: output frame %u %ux%u planes md5 y=%s u=%s v=%s", Name, (unsigned)OutIndex, (unsigned)Width,
          (unsigned)Height, Dy, Du, Dv);
  }
  if (Run->Grid != 0) {
    VpAv1FileGridLines (D, Name, "output", OutIndex, Surface, Width, Height);
  }
  VpAv1FileRectLines (D, Run, Name, OutIndex, 0u, Surface, Width, Height);
}

/*
 * 一帧并判（-file）：显示帧按 I420 口径算 MD5，送进逐帧与整段两个上下文并与 -md5 的清单
 * 对照；隐藏帧不比输出；show_existing_frame 不提交，哈希它所指参考槽的后处理器输出。其余
 * 四条判据与输出行由 Vpda1FrameReport 写。第一帧被库按能力拒绝时只写一行
 * "TEST <段名>-init SKIP <字段与取值>"，记 Skip 并返回 0 让这一段停下：余下的帧不提交、
 * 不逐帧报。返回 1 = 继续下一帧。
 */
static int
VpAv1FileFrameTest (APP *A, VPDA1_DEC *D, const VPDA1_ITEM *Item, VP_AV1_FILE_RUN *Run)
{
  uint32_t         OutIndex = Run->Verdict.OutputFrames;
  VPDA1_RESULT     Res;
  VPD_FRAME_RESULT R;
  VDC_FRAME        View;
  uint8_t          Digest[VPA_MD5_DIGEST_BYTES];
  char             Name[160];
  char             Hex[VPA_MD5_HEX_BYTES];
  char             Why[640];
  char             OutputWhy[640];
  int              OutputOk = 1;
  int              HaveMd5 = 0;
  int              Ok;

  Hex[0] = '\0';
  OutputWhy[0] = '\0';
  Why[0] = '\0';
  snprintf (Name, sizeof (Name), "%s-%u", Run->Name, (unsigned)Item->Index);

  if (Item->Dx.Submit == 0u) {
    uint32_t Surface = Item->Dx.Surface;

    if (Surface >= VPDA1_SURFACE_POOL) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, outside 0..%u", Surface,
                (unsigned)(VPDA1_SURFACE_POOL - 1u));
      Test (Name, 0, Why);
      VpAv1FileNoDigest (Run);
      VpAv1FileFail (Run, OutIndex, Why);
      return 1;
    }
    if ((D->PpWidth[Surface] == 0u) || (D->PpHeight[Surface] == 0u)) {
      snprintf (Why, sizeof (Why), "show_existing_frame points at surface %u, which has no successful output yet",
                Surface);
      Test (Name, 0, Why);
      VpAv1FileNoDigest (Run);
      VpAv1FileFail (Run, OutIndex, Why);
      return 1;
    }
    VpAv1FileView (D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    OutputOk = VpAv1FileCompare (D, Run, OutIndex, Surface, 1, Hex, OutputWhy, sizeof (OutputWhy));
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Test (Name, OutputOk, (OutputOk != 0) ? "" : OutputWhy);
    Info ("%s: show_existing_frame surface[%u]; output md5 %s", Name, Surface, Hex);
    VpAv1FilePlaneLine (D, Run, Name, OutIndex, Surface, D->PpWidth[Surface], D->PpHeight[Surface]);
    if (OutputOk == 0) {
      char Dy[VPA_MD5_HEX_BYTES];
      char Du[VPA_MD5_HEX_BYTES];
      char Dv[VPA_MD5_HEX_BYTES];

      Vpda1PlaneMd5 (D, Surface, 0u, D->PpWidth[Surface], D->PpHeight[Surface], Dy);
      Vpda1PlaneMd5 (D, Surface, 1u, D->PpWidth[Surface], D->PpHeight[Surface], Du);
      Vpda1PlaneMd5 (D, Surface, 2u, D->PpWidth[Surface], D->PpHeight[Surface], Dv);
      Info ("%s: diag: show_existing surface[%u] md5 y=%s u=%s v=%s; rows still at the fill byte 0x%02X: y %u/%u, "
            "uv %u/%u", Name, Surface, Dy, Du, Dv, VPD_FILL_BYTE, Vpda1FillRows (D, Surface, 0u), D->HeightAligned,
            Vpda1FillRows (D, Surface, 1u), D->HeightAligned / 2u);
      if (A->SaveDir[0] != '\0') {
        (void)Vpda1SaveSurface (A, D, Surface, D->PpWidth[Surface], D->PpHeight[Surface], Name);
      }
      VpAv1FileFail (Run, OutIndex, OutputWhy);
    }
    return 1;
  }

  memset (&Res, 0, sizeof (Res));
  (void)Vpda1Frame (A, D, Item, &Res);
  R = Res.R;
  /* 第一帧就被库按能力拒绝：整段都是同一个原因，只写一行 SKIP 并停下。 */
  if ((Run->Submitted == 0u) && (Res.EarlyWhy == NULL) && (R.BuildCode != 0u) &&
      (VcfClassifyAv1Lib (R.BuildCode, 0u) == VCF_UNSUPPORTED)) {
    snprintf (Run->SkipWhy, sizeof (Run->SkipWhy), "the library refused %s = %u (%s)",
              (R.Field != NULL) ? R.Field : "?", (unsigned)R.FieldValue, vcodec_av1_build_reason_name (R.BuildCode));
    printf ("TEST %s-init SKIP  %s\n", Run->Name, Run->SkipWhy);
    Run->Skip = 1;
    VpAv1FileFail (Run, OutIndex, Run->SkipWhy);
    return 0;
  }
  Run->Submitted++;
  if ((R.SurfaceIndexOk != 0) && (Res.EarlyWhy == NULL)) {
    VpAv1FileDecodedLines (D, Run, Name, Run->Submitted - 1u, R.SurfaceIndex, Item->Dx.Pic.width,
                           Item->Dx.Pic.height);
  }

  if (Item->Display != 0u) {
    HaveMd5 = 1;
    if (R.SurfaceIndexOk != 0) {
      VpAv1FileView (D, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height, &View);
      VdcHashFrame (&Run->Hash, &View, Digest);
      VpaMd5Hex (Digest, Hex);
      OutputOk = VpAv1FileCompare (D, Run, OutIndex, 0u, 0, Hex, OutputWhy, sizeof (OutputWhy));
      VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
      if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
        Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
              (unsigned)Run->Verdict.FirstBadInWhole);
      }
    } else {
      OutputOk = 0;
      VpAv1FileNoDigest (Run);
      snprintf (OutputWhy, sizeof (OutputWhy), "surface index %u out of range (the pool holds %u)", R.SurfaceIndex,
                (unsigned)VPDA1_SURFACE_POOL);
    }
  }

  Ok = Vpda1FrameReport (A, D, Item, &Res, HaveMd5, Hex, OutputOk, OutputWhy, Why, sizeof (Why));
  if ((HaveMd5 != 0) && (R.SurfaceIndexOk != 0)) {
    VpAv1FilePlaneLine (D, Run, Name, OutIndex, R.SurfaceIndex, Item->Dx.Pic.width, Item->Dx.Pic.height);
  }
  if (Ok == 0) {
    VpAv1FileFail (Run, OutIndex, Why);
  }
  return 1;
}

/* -file 一段的遍历上下文。Copy 只在 -av1exp 时用：改写的是这一帧 DXVA 的副本。 */
typedef struct {
  APP             *A;
  VPDA1_DEC       *D;
  VP_AV1_FILE_RUN  *Run;
  VPDA1_ITEM      *Copy;
} VP_AV1_FILE_CTX;

/* 给了 -av1exp 时，提交的帧先按 VpaAv1Experiment 改写 DXVA 的副本再交给库，改了的帧写一行
   "<帧名>: exp: <改了什么>"；解析器的状态（下一帧的全局运动参照等）不受影响。 */
static int
VpAv1FileVisit (void *Ctx, const VPDA1_ITEM *Item, char *Why, size_t Cap)
{
  VP_AV1_FILE_CTX *C = (VP_AV1_FILE_CTX *)Ctx;

  (void)Why;
  (void)Cap;
  if ((C->Run->Exp != 0u) && (C->Copy != NULL) && (Item->Dx.Submit != 0u)) {
    char Note[512];

    *C->Copy = *Item;
    if (VpaAv1Experiment (&C->Copy->Dx.Pic, C->Run->Exp, Note, sizeof (Note)) != 0u) {
      Info ("%s-%u: exp: %s", C->Run->Name, (unsigned)Item->Index, Note);
    }
    return VpAv1FileFrameTest (C->A, C->D, C->Copy, C->Run);
  }
  return VpAv1FileFrameTest (C->A, C->D, Item, C->Run);
}

/* 一段逐帧解完：TEST 名与内置段相同（"<段名>-<帧号>"，帧号是解码序）。 */
static void
VpAv1FileRunSeg (APP *A, VPDA1_DEC *D, const VPDA1_SEG *S, VP_AV1_FILE_RUN *Run)
{
  VP_AV1_FILE_CTX Ctx;
  char           Why[640];
  char           Name[160];

  Ctx.A = A;
  Ctx.D = D;
  Ctx.Run = Run;
  Ctx.Copy = (Run->Exp != 0u) ? (VPDA1_ITEM *)malloc (sizeof (VPDA1_ITEM)) : NULL;
  if ((Run->Exp != 0u) && (Ctx.Copy == NULL)) {
    Info ("av1: %s: -av1exp skipped: out of memory for %u bytes", S->Name, (unsigned)sizeof (VPDA1_ITEM));
  }
  if (Vpda1Walk (S, VpAv1FileVisit, &Ctx, Why, sizeof (Why)) == 0) {
    /* -file 建段时已经走过一遍，这一支不该出现；真出现时按一段的失败记。 */
    snprintf (Name, sizeof (Name), "%s-init", S->Name);
    Info ("av1: %s: %s", S->Name, Why);
    Test (Name, 0, Why);
    VpAv1FileFail (Run, Run->Verdict.OutputFrames, Why);
  }
  free (Ctx.Copy);
}

/* 一段收尾：整段上下文收尾，并按整段 MD5 判整段摘要一项。 */
static void
VpAv1FileRunEnd (VP_AV1_FILE_RUN *Run, uint8_t Digest[VPA_MD5_DIGEST_BYTES])
{
  VdcHashStreamFinal (&Run->Hash, Digest);
  VdcVerdictEnd (&Run->Verdict, Run->Expect, Digest);
}

/*
 * -av1 -file：一段磁盘上的 AV01 IVF。建段由 VcfBuildAv1 做（IVF 帧表、序列头、显示帧数），
 * 解码初始化与逐帧提交沿用 -av1 组；每个显示帧按 I420 口径算 MD5 并送进 -md5 的清单与
 * -md5all 的整段摘要，末尾写一行 CONF。建段或库的布局拒绝落在能力之外时记 SKIP，第一帧
 * 被库按能力拒绝时也只写一行 SKIP 并停下（段内的帧由 VpAv1FileRunSeg 判），两种都写
 * result=unsupported。整段 fail 但逐帧 TEST 都通过（帧数或整段摘要不符）时补记一条失败，
 * 保证退出码为 1。
 */
static void
RunAv1File (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG         Seg;
  uint8_t         Digest[VPA_MD5_DIGEST_BYTES];
  VPDA1_SEG       View;
  VPDA1_MAX       M;
  VPDA1_DEC       D;
  VP_AV1_FILE_RUN Run;
  VPDA1_CTX       Ctx;
  VCF_CONF        Conf;
  char            Name[128];
  char            InitName[160];
  char            Why[640];
  char            ConfWhy[640];
  const char     *Reason;
  uint32_t        Rc;
  uint32_t        Result;
  uint32_t        Sub;
  uint32_t        Base = 0u;
  uint32_t        Shown = 0u;
  int             FailBefore = g_fail;
  int             Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_AV1;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_AV1, A->Av1File, A->Av1Obu, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (A->DeviceLost != 0) {
    if (VpDeviceRebuild (A, "av1") == 0) {
      Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
      Conf.Result = VCF_FAIL;
      Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
      VcfWriteConf (&Conf);
      VcfSegFree (&Seg);
      return;
    }
  }
  if (Vpda1GroupBegin (A, &Ctx) == 0) {
    Test (InitName, 0, "the node 2 video context could not be created (set Parameters\\VideoAv1=1 and restart the GPU "
                       "device, keep HwSch=0; the ddi: create context line in the driver log names the reason)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the node 2 video context could not be created (set Parameters\\VideoAv1=1)";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  VpAv1FileBegin (&Run, Expect, Seg.Av1.C.Name);
  Run.Grid = A->Av1Grid;
  Run.DecMd5 = A->Av1DecMd5;
  for (Sub = 0u; Sub < A->Av1RectCount && Run.RectCount < VDC_RECT_MAX; Sub++) {
    if (VdcRectParse (A->Av1RectArg[Sub], &Run.Rect[Run.RectCount]) != 0) {
      Run.RectCount++;
    }
  }
  Run.Exp = A->Av1Exp;
  /* 子段各建一次解码缓冲：位深在序列之间变化时布局跟着变，输出序号与整段摘要跨子段连续。
     每个子段只走它自己的时间单元。 */
  for (Sub = 0u; Sub < Seg.Av1.SubCount; Sub++) {
    memset (&View, 0, sizeof (View));
    View.Name = Seg.Av1.C.Name;
    View.Width = Seg.Av1.C.Width;
    View.Height = Seg.Av1.C.Height;
    View.BitDepth = Seg.Av1.SubBitDepth[Sub];
    View.FrameCount = Seg.Av1.SubStart[Sub + 1u] - Seg.Av1.SubStart[Sub];
    View.DisplayCount = Seg.Av1.SubDisplay[Sub];
    View.Ivf = Seg.Av1.C.Data;
    View.IvfBytes = Seg.Av1.C.Bytes;
    View.Units = Seg.Av1.Units;
    View.UnitFirst = Seg.Av1.SubStart[Sub];
    View.UnitCount = View.FrameCount;
    View.UnitKind = Seg.Av1.UnitKind;
    View.IndexBase = Base;
    View.DisplayBase = Shown;
    if (Vpda1MaxPass (&View, &M, Why, sizeof (Why)) == 0) {
      Info ("av1: %s: %s", View.Name, Why);
      Test (InitName, 0, Why);
      Conf.Result = VCF_FAIL;
      Conf.Reason = Why;
      goto Done;
    }
    if (Vpda1DecInit (A, &D, &View, &M, Why, sizeof (Why)) == 0) {
      /* 库在布局一层拒绝宽、高、位深或 tile 列数是能力之外（与 -scan 的分类表同一套码），
         记 SKIP 与 unsupported；其余建不起来的记 FAIL。 */
      if ((D.LayoutCode != VCODEC_AV1_LAYOUT_OK) &&
          (VcfClassifyAv1Lib (VCF_AV1_LIB_LAYOUT, D.LayoutCode) == VCF_UNSUPPORTED)) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (D.LayoutField != NULL) ? D.LayoutField : "?", (unsigned)D.LayoutValue,
                  vcodec_av1_layout_reason_name (D.LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Conf.Result = VCF_UNSUPPORTED;
        Conf.Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Conf.Result = VCF_FAIL;
        Conf.Reason = "the decode buffers could not be created";
      }
      goto Done;
    }

    VpAv1FileRunSeg (A, &D, &View, &Run);
    Vpda1DecDestroy (A, &D);
    if (Run.Skip != 0) {
      break;   /* 第一帧被库按能力拒绝：余下的子段也不再提交 */
    }
    Base  += Seg.Av1.SubFrames[Sub];
    Shown += Seg.Av1.SubDisplay[Sub];
  }
  VpAv1FileRunEnd (&Run, Digest);

  if (Run.Skip != 0) {
    /* 第一帧被库按能力拒绝：余下的帧没有提交，整段的结论是 unsupported。 */
    Conf.Result = VCF_UNSUPPORTED;
    Conf.Frames = Run.Verdict.OutputFrames;
    Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
    Conf.Expected = Expect->Count;
    Conf.Reason = Run.SkipWhy;
    goto Done;
  }

  /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
  Verdict = VdcVerdictResult (&Run.Verdict);
  if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
    Result = VCF_FAIL;
  } else if (Verdict > 0) {
    Result = VCF_PASS;
  } else {
    Result = VCF_DECODED;
  }
  Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
  if ((Result == VCF_FAIL) && (Reason == NULL)) {
    if (Run.Verdict.FramesMatch == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
    } else {
      snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                Run.Verdict.WholeHex, Expect->Whole.Hex);
    }
    Reason = ConfWhy;
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  Vpda1GroupEnd (A, &Ctx);
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfSegFree (&Seg);
}

/* ---- -hevc -file：逐显示帧的摘要与对照 -------------------------------------------------------------------------- */

/* 一段的解码缓冲与逐帧的中间缓冲。子段各建一次解码缓冲，都留到整段结束：撞出可以跨子段
   （中途的 CRA 不清空待输出表时），旧子段的表面还要读。 */
typedef struct {
  VPDH_DEC       *Dec;        /* 每个子段一份 */
  HPHE_DPB       *Dpb;        /* 每个子段的参考图像表 */
  HPHE_SURFACES  *Pool;       /* 每个子段的表面池：参考图像与待输出的图像都占着表面 */
  uint8_t        *Held;       /* 每个解码序号：表面还占着（既不在 DPB 也不在待输出表时释放） */
  uint32_t        DecCount;   /* 已经建好解码缓冲的子段数 */
  HPHE_SLICE     *Slices;
  HPHE_NAL       *Nals;
  DXVA_Slice_HEVC_Short *Short;
  uint8_t        *Rbsp;
  uint8_t        *StreamCpu;  /* 这一帧的片段排在这里，提交时由 VpdhFrameBegin 拷进码流块 */
  size_t          StreamCap;
} VP_HEVC_FILE_BUF;

/* 一套中间缓冲的分配与释放：项数取自建好的段。返回 1 = 全部拿到。 */
static int
VpHevcFileBufGet (VP_HEVC_FILE_BUF *B, const VCF_HEVC_SEG *Seg, char *Why, size_t Cap)
{
  uint32_t Count = Seg->C.FrameCount;
  size_t   MaxStream = 0u;
  uint32_t I;
  uint32_t J;

  memset (B, 0, sizeof (*B));
  for (I = 0u; I < Count; I++) {
    size_t Total = 0u;

    for (J = 0u; J < Seg->Pic[I].Pic.SliceCount; J++) {
      Total += Seg->Pic[I].Pic.Slices[J].Bytes;
    }
    if (Total > MaxStream) {
      MaxStream = Total;
    }
  }
  /* 码流块按"一张图像的全部片段首尾相接、每片前面换成三字节起始码"取，另留 64 字节补零。 */
  B->StreamCap = MaxStream + 64u;
  B->Dec   = (VPDH_DEC *)calloc (Seg->C.SubSegments, sizeof (B->Dec[0]));
  B->Dpb   = (HPHE_DPB *)calloc (Seg->C.SubSegments, sizeof (B->Dpb[0]));
  B->Pool  = (HPHE_SURFACES *)calloc (Seg->C.SubSegments, sizeof (B->Pool[0]));
  B->Held  = (uint8_t *)calloc (Count, sizeof (B->Held[0]));
  B->Slices = (HPHE_SLICE *)calloc (HPHE_MAX_SLICES, sizeof (B->Slices[0]));
  B->Nals   = (HPHE_NAL *)calloc (HPHE_MAX_SLICES, sizeof (B->Nals[0]));
  B->Short  = (DXVA_Slice_HEVC_Short *)calloc (HPHE_MAX_SLICES, sizeof (B->Short[0]));
  B->Rbsp   = (uint8_t *)malloc (Seg->C.Bytes + 1u);
  B->StreamCpu = (uint8_t *)calloc (1u, B->StreamCap);
  if ((B->Dec == NULL) || (B->Dpb == NULL) || (B->Pool == NULL) || (B->Held == NULL) ||
      (B->Slices == NULL) || (B->Nals == NULL) || (B->Short == NULL) || (B->Rbsp == NULL) ||
      (B->StreamCpu == NULL)) {
    snprintf (Why, Cap, "malloc failed for the slice, NAL, surface or stream tables of %s", Seg->C.Name);
    return 0;
  }
  return 1;
}

static void
VpHevcFileBufFree (VP_HEVC_FILE_BUF *B)
{
  free (B->Dec);
  free (B->Dpb);
  free (B->Pool);
  free (B->Held);
  free (B->Slices);
  free (B->Nals);
  free (B->Short);
  free (B->Rbsp);
  free (B->StreamCpu);
  memset (B, 0, sizeof (*B));
}

/*
 * 一个解码序图像的表面在两种情况下才释放：它不在本子段的参考 DPB 里，也不在输出过程的待输出
 * 表里。撞出之前表面不能被复用（撞出时读的是它当时的内容）。返回 1 = 释放了。
 */
static int
VpHevcFileRelease (VP_HEVC_FILE_BUF *B, const VCF_HEVC_SEG *Seg, const VPDH_FILE_PIC *Pics,
                   const VCS_HEVC_OUTPUT *State, uint32_t Decode)
{
  uint32_t Sub;
  uint32_t I;

  if (B->Held[Decode] == 0u) {
    return 0;
  }
  Sub = Pics[Decode].Sub;
  for (I = 0u; I < B->Dpb[Sub].Count; I++) {
    if ((B->Dpb[Sub].Pic[I].Valid != 0u) && (B->Dpb[Sub].Pic[I].Poc == Seg->Pic[Decode].Pic.Poc)) {
      return 0;
    }
  }
  for (I = 0u; I < State->PendingCount; I++) {
    if (State->Pending[I].Index == Decode) {
      return 0;
    }
  }
  HpheSurfaceRelease (&B->Pool[Sub], Pics[Decode].Surface);
  B->Held[Decode] = 0u;
  return 1;
}

/*
 * -hevc -file：一段磁盘上的 Annex B 码流。建段由 VcfBuild 做（H.265 的分帧与参数集表、
 * C.5.2 的输出过程、IRAP 处尺寸变化时的子段）；解码初始化与逐帧提交沿用 -hevc 组的
 * VpdhDecInit、VpdhFrameBegin 与 VpdhFrameComplete。每张图像撞出时按它所在表面的当前内容算
 * MD5（8 位 NV12、10 位 RK 紧凑 10 位，按一致性窗口裁剪），与 -md5 的清单和 -md5all 的整段
 * 摘要对照，末尾写一行 CONF。跳过的 RASL 不提交、不占表面。
 *
 * 表面从分配起留到它既不在参考 DPB、也不在待输出表里：撞出时读的是它当时的内容，而撞出
 * 之前它不会被分给别的图像。子段的解码缓冲也留到整段结束，撞出跨子段时从旧子段的缓冲读。
 *
 * 某一张被解析器或库拒绝时按分类表记 unsupported 或 parser，并在这一帧停下：余下的帧不提交
 * （它们多半引用被拒的帧），CONF 写出帧序号与原因。
 */
static void
RunHevcFile (APP *A, const VDC_EXPECT *Expect)
{
  VCF_SEG          Seg;
  uint8_t          Digest[VPA_MD5_DIGEST_BYTES];
  VDVH_SEGMENT     View;
  VDVH_FRAME      *Frames = NULL;
  DXVA_PicParams_HEVC *Geom = NULL;
  VPDH_FILE_PIC   *Pics = NULL;
  VPDH_FILE_RUN    Run;
  VCS_HEVC_OUTPUT *State = NULL;
  VCS_HEVC_STEP   *Step = NULL;
  VCS_OUT_PIC     *Out = NULL;
  VCS_HEVC_DPB_CFG Cfg;
  VCF_HEVC_PREP    Prep;
  VP_HEVC_FILE_BUF B;
  VCF_CONF         Conf;
  char             Name[128];
  char             InitName[160];
  char             Why[640];
  char             ConfWhy[640];
  const char      *Reason = NULL;
  uint32_t         Rc;
  uint32_t         Result;
  uint32_t         Count;
  uint32_t         Sub;
  uint32_t         Frame;
  int              FailBefore = g_fail;
  int              Stop = 0;
  int              Verdict;

  Why[0] = '\0';
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_HEVC;
  Conf.FirstBad = VCF_NO_INDEX;
  memset (&B, 0, sizeof (B));

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_HEVC, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }
  Count = Seg.Hevc.C.FrameCount;

  if (VpSegmentDevice (A, Seg.Hevc.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  if (VpHevcFileBufGet (&B, &Seg.Hevc, Why, sizeof (Why)) == 0) {
    Test (InitName, 0, Why);
    Conf.Result = VCF_ERROR;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VpHevcFileBufFree (&B);
    VcfSegFree (&Seg);
    return;
  }
  Frames = (VDVH_FRAME *)calloc (Count, sizeof (Frames[0]));
  Geom   = (DXVA_PicParams_HEVC *)calloc (Seg.Hevc.C.SubSegments, sizeof (Geom[0]));
  Pics   = (VPDH_FILE_PIC *)calloc (Count, sizeof (Pics[0]));
  State  = (VCS_HEVC_OUTPUT *)malloc (sizeof (State[0]));
  Step   = (VCS_HEVC_STEP *)malloc (sizeof (Step[0]));
  Out    = (VCS_OUT_PIC *)calloc (Count, sizeof (Out[0]));
  if ((Frames == NULL) || (Geom == NULL) || (Pics == NULL) || (State == NULL) || (Step == NULL) ||
      (Out == NULL)) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc failed for the %u frame, surface and output tables", (unsigned)Count);
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    VcfWriteConf (&Conf);
    goto Done;
  }

  /* 每帧的码流长度给解码缓冲定码流块的大小，几何给 VpdhDecInit 用。 */
  for (Frame = 0u; Frame < Count; Frame++) {
    size_t Total = 0u;
    uint32_t J;

    for (J = 0u; J < Seg.Hevc.Pic[Frame].Pic.SliceCount; J++) {
      Total += Seg.Hevc.Pic[Frame].Pic.Slices[J].Bytes;
    }
    Frames[Frame].Bytes = Total;
    Frames[Frame].Poc   = Seg.Hevc.Pic[Frame].Pic.Poc;
    Frames[Frame].Display = Seg.Hevc.Pic[Frame].Pic.PicOutputFlag;
  }
  VcfHevcOutputCfg ((const HPHE_SPS *)Seg.Hevc.Pic[0].Pic.Sps, &Cfg);
  VcsHevcOutputInit (State, &Cfg);
  for (Frame = 0u; Frame < Count; Frame++) {
    VcsHevcOutFromPicture (&Seg.Hevc.Pic[Frame].Pic, &Out[Frame]);
  }
  VpdhFileBegin (&Run, Expect, Seg.Hevc.C.Name, Pics, Count);

  Result = VCF_PASS;
  for (Sub = 0u; (Sub < Seg.Hevc.C.SubSegments) && (Stop == 0); Sub++) {
    const HPHE_SPS *Sps = (const HPHE_SPS *)Seg.Hevc.Pic[Seg.Hevc.SubStart[Sub]].Pic.Sps;
    uint32_t        First = Seg.Hevc.SubStart[Sub];
    uint32_t        Last = (Sub + 1u < Seg.Hevc.C.SubSegments) ? Seg.Hevc.SubStart[Sub + 1u] : Count;
    uint32_t        BitDepth = 8u + Sps->BitDepthLumaMinus8;
    uint32_t        LumaBit;
    uint32_t        ChromaBit;
    VDC_RECT        Rect;

    VdcCropRectHevc (Sps->Width, Sps->Height, Sps->ChromaFormatIdc, Sps->SeparateColourPlaneFlag,
                     Sps->ConfWinLeftOffset, Sps->ConfWinRightOffset, Sps->ConfWinTopOffset,
                     Sps->ConfWinBottomOffset, &Rect);
    /* 10 位的 RK 紧凑 10 位一行按 10 位样本连续排，裁剪起点不一定落在整字节上（例如
       SubWidthC 为 2 时左偏移 1 个偏移单位 = 2 个亮度样本、1 个色度样本 = 10 位）。不能
       静默取错样本：写出对象、偏移与位深，判 error。 */
    if (VdcCropByteAligned ((BitDepth == 10u) ? VDC_LAYOUT_RK10 : VDC_LAYOUT_NV12, Rect.Left,
                            &LumaBit, &ChromaBit) == 0) {
      snprintf (ConfWhy, sizeof (ConfWhy),
                "sub-segment %u: the conformance window crop starts at luma x %u (conf_win_left_offset %u) "
                "which is not on a byte boundary in the compact 10-bit layout (bit depth %u, luma bit offset "
                "%u, chroma bit offset %u); the frame is not hashed or saved",
                (unsigned)Sub, (unsigned)Rect.Left, (unsigned)Sps->ConfWinLeftOffset, (unsigned)BitDepth,
                (unsigned)LumaBit, (unsigned)ChromaBit);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    VcfHevcGeometry (Sps, &Geom[Sub]);
    Frames[First].PicParams = (const uint8_t *)&Geom[Sub];
    memset (&View, 0, sizeof (View));
    View.Name        = Seg.Hevc.C.Name;
    View.ProfileIdc  = Seg.Hevc.ProfileIdc;
    View.BitDepth    = BitDepth;
    View.Width       = Rect.Width;
    View.Height      = Rect.Height;
    View.CodedWidth  = Sps->Width;
    View.CodedHeight = Sps->Height;
    View.CtbLog2     = Seg.Hevc.CtbLog2;
    View.Frames      = &Frames[First];
    View.FrameCount  = Count - First;
    Frame            = First;   /* 建不起缓冲时停下，收尾的 INFO 报这一子段的第一帧 */
    if (VpdhDecInit (A, &B.Dec[Sub], &View) == 0) {
      /* 库在布局一层拒绝尺寸、位深或 CTB 是能力之外（与 -scan 的分类表同一套码），记 SKIP
         与 unsupported；其余建不起来的记 FAIL。 */
      if ((B.Dec[Sub].LayoutCode != VCODEC_HEVC_LAYOUT_OK) &&
          (VcfClassifyHevcLib (VCF_HEVC_LIB_LAYOUT, B.Dec[Sub].LayoutCode) == VCF_UNSUPPORTED)) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (B.Dec[Sub].LayoutField != NULL) ? B.Dec[Sub].LayoutField : "?", (unsigned)B.Dec[Sub].LayoutValue,
                  vcodec_hevc_layout_reason_name (B.Dec[Sub].LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Result = VCF_UNSUPPORTED;
        Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Result = VCF_FAIL;
        Reason = "the decode buffers could not be created";
      }
      Stop = 1;
      break;
    }
    B.DecCount = Sub + 1u;
    memset (&B.Dpb[Sub], 0, sizeof (B.Dpb[Sub]));
    HpheSurfacesClear (&B.Pool[Sub]);

    for (Frame = First; (Frame < Last) && (Stop == 0); Frame++) {
      const VCF_HEVC_PIC *P = &Seg.Hevc.Pic[Frame];
      const VCS_PICTURE  *Pic = &P->Pic;
      char                FrameName[160];
      uint32_t            J;

      snprintf (FrameName, sizeof (FrameName), "%s-%u", Seg.Hevc.C.Name, (unsigned)Frame);
      if (P->Skip != 0u) {
        Info ("hevc: %s: decode index %u is a RASL picture associated with an IRAP picture that has NoRaslOutputFlag "
              "equal to 1; it is not decoded, not output and takes no surface", FrameName, (unsigned)Frame);
      } else {
        Rc = VcfHevcPrepare (&Seg.Hevc, Frame, 0u, B.Nals, B.Slices, B.Rbsp, Seg.Hevc.C.Bytes + 1u,
                             &B.Dpb[Sub], &B.Pool[Sub], B.Short, B.StreamCpu, B.StreamCap, &Prep,
                             Why, sizeof (Why));
        if (Rc != VCF_PASS) {
          /* Why 由 VcfHevcPrepare 写好，以 "frame <解码序号>:" 开头；-scan 用同一个 Why 写
             CONF-SCAN，因此这里原样写，两种行的原因逐字相同。 */
          Test (FrameName, 0, Why);
          Result = Rc;
          Reason = Why;
          Stop = 1;
          break;
        }
        {
          VDVH_FRAME F;
          uint32_t   LibCode = 0u;

          memset (&F, 0, sizeof (F));
          F.Data       = B.StreamCpu;
          F.Bytes      = Prep.PackedBytes;
          F.PicParams  = (const uint8_t *)&Prep.Params;
          F.Qmatrix    = (Prep.HaveQmatrix != 0u) ? (const uint8_t *)&Prep.Qm : NULL;
          F.Slices     = B.Short;
          F.SliceCount = Prep.SliceCount;
          F.Poc        = Pic->Poc;
          F.Display    = Pic->PicOutputFlag;
          Rc = VpdhFileFrameTest (A, &B.Dec[Sub], &F, FrameName, &Run, Frame, Sub, &Rect,
                                  View.BitDepth, ((Sub == 0u) && (Frame == 0u)) ? 1 : 0, &LibCode,
                                  Why, sizeof (Why));
          if (Run.Pic[Frame].Have != 0) {
            B.Held[Frame] = 1u;
          }
          /* 这一张没进库或被库拒绝（写表核对、参考集、码流容量等）：按分类表定性并停下，
             后面多半引用它，继续只会产生连锁失败。四条判据的不符（栅栏、作业计数、护栏页）
             照内置组继续提交。 */
          if (Run.Stop != 0) {
            if (Rc == VPDH_FILE_LIB) {
              Result = VcfClassifyHevcLib (LibCode, 0u);
            } else {
              Result = VCF_ERROR;   /* 进库之前就放弃：码流装不下、表面号越界 */
            }
            /* 库拒绝与进库之前的放弃：Why 本身不带帧序号，CONF 的 reason= 补上这一帧的解码
               序号（-scan 的 CONF-SCAN 写库拒绝的原句，两者措辞不同但都指这一帧）。 */
            snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: %s", (unsigned)Frame, Why);
            Reason = ConfWhy;
            Stop = 1;
            break;
          }
        }
        /* 当前图解完一律以短期参考进 DPB（8.1.3 第 4 步），子层非参考图（TRAIL_N 等）也一样：
           SLNR 只是不被同一子层的后续图引用，更高子层的图可以引用它（第 3 节的 NOTE）。表面
           的释放等两件事都成立：已离开 DPB（下一帧的 VcfHevcDpbForFrame 按本帧的参考集移出）
           与已输出（不在 C.5.2 的待输出表里），见 VpHevcFileRelease。 */
        {
          HPHE_ERR HErr;

          if (HpheDpbAdd (&B.Dpb[Sub], Prep.Surface, Pic->Poc, 0u, &HErr) != HPHE_OK) {
            snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: the reference list already holds %u picture(s) (%s=%u)",
                      (unsigned)Frame, (unsigned)B.Dpb[Sub].Count, (HErr.Field != NULL) ? HErr.Field : "?",
                      (unsigned)HErr.Value);
            Test (FrameName, 0, ConfWhy);
            Result = VCF_FAIL;
            Reason = ConfWhy;
            Stop = 1;
            break;
          }
        }
      }

      /* C.5.2 的输出过程一步：这一张解码之前与之后撞出的图像按次序哈希。跳过的 RASL 只是
         走一步状态机（不解码、不输出）。 */
      {
        VCS_ERR OErr;

        Rc = (uint32_t)VcsHevcOutputStep (State, &Out[Frame], Frame, Step, &OErr);
        if (Rc != VCS_OK) {
          snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: the output process failed at %s=%u",
                    (unsigned)Frame, (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
          Test (FrameName, 0, ConfWhy);
          Result = VCF_ERROR;
          Reason = ConfWhy;
          Stop = 1;
          break;
        }
      }
      VpdhFileEmit (A, &Run, B.Dec, B.DecCount, Step->Emit, Step->EmitCount);
      for (J = 0u; J < Count; J++) {
        (void)VpHevcFileRelease (&B, &Seg.Hevc, Pics, State, J);
      }
    }
  }

  if (Stop == 0) {
    VCS_ERR OErr;

    Rc = (uint32_t)VcsHevcOutputFlush (State, Step, &OErr);
    if (Rc != VCS_OK) {
      snprintf (ConfWhy, sizeof (ConfWhy), "the output process failed at the end of the stream: %s=%u",
                (OErr.Field != NULL) ? OErr.Field : "?", (unsigned)OErr.Value);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
    } else {
      VpdhFileEmit (A, &Run, B.Dec, B.DecCount, Step->Emit, Step->EmitCount);
    }
  } else if (Count > 0u) {
    Info ("hevc: %s: the segment was stopped at decode index %u; the remaining frame(s) were not submitted",
          Seg.Hevc.C.Name, (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }

  VpdhFileEnd (&Run, Digest);
  if (Result == VCF_PASS) {
    /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
    Verdict = VdcVerdictResult (&Run.Verdict);
    if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
      Result = VCF_FAIL;
    } else if (Verdict > 0) {
      Result = VCF_PASS;
    } else {
      Result = VCF_DECODED;
    }
    Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
    if ((Result == VCF_FAIL) && (Reason == NULL)) {
      if (Run.Verdict.FramesMatch == 0) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                  (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
      } else {
        snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                  Run.Verdict.WholeHex, Expect->Whole.Hex);
      }
      Reason = ConfWhy;
    }
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  for (Sub = 0u; Sub < B.DecCount; Sub++) {
    VpdhDecDestroy (A, &B.Dec[Sub]);
  }
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  free (Frames);
  free (Geom);
  free (Pics);
  free (State);
  free (Step);
  free (Out);
  VpHevcFileBufFree (&B);
  VcfSegFree (&Seg);
}

/* ---- -h264 -file：按输出次序输出的帧摘要与对照 ------------------------------------------------------------------ */

/* 一张解码序图像落在哪块表面上、哪个子段，输出次序轮到时按它读回。 */
typedef struct {
  uint32_t Surface;
  uint32_t Sub;
  int      Have;
} VP_H264_SLOT;

/* 一段的结论。Hash 同时算逐帧与整段的 MD5；Verdict 按输出次序与 -md5 的清单对照（没有清单时
   只数输出帧）；FirstBad 是第一张不符的输出帧（从 0 计）；Stop 为 1 表示这一帧被拒、这一段余下
   的帧不提交；Note 是不成对的场的说明（没有时为空）。输出帧的并法见 VcfH264Units。 */
/* 一段里"两场长期位不同"最多写多少行 INFO（DXVA 每帧只有一个长期位，同一个 frame_num 只写一行）；
   其后只计数，段末写合计。去重表另按段内的图像数分配，不受这个上限约束。 */
#define VDC_MIXED_MAX 32u

/* 一段里不存在帧最多写多少行逐张 INFO；其后只计数，段末写合计。 */
#define VDC_NONEXIST_MAX 8u

typedef struct {
  VDC_HASH          Hash;
  VDC_VERDICT       Verdict;
  const VDC_EXPECT *Expect;
  const char       *Name;
  VCF_H264_UNIT    *Units;
  const uint32_t   *Order;
  const uint8_t    *Dropped;     /* 每个输出单元是否被 C.4.4 丢弃，UnitCount 项 */
  uint32_t          UnitCount;
  uint32_t          NextOut;
  uint32_t          FirstBad;
  uint32_t          NonExistTotal;   /* 本段跳号新加的不存在帧合计 */
  uint32_t          NonExistLines;   /* 已写出的逐张 INFO 行数，上限 VDC_NONEXIST_MAX */
  uint32_t         *MixedSeen;       /* 本段出现过"一场长期一场短期"的 frame_num（去重表） */
  uint32_t          MixedCount;      /* 去重表里不同的 frame_num 个数，也就是本段的合计 */
  uint32_t          MixedLines;      /* 已写出的行数，上限 VDC_MIXED_MAX */
  int               Stop;
  char              Why[512];
  char              Note[256];
} VP_H264_FILE_RUN;

/* 一项的失败记进这一段的结论：只在第一处写原因。 */
static void
VpH264FileFail (VP_H264_FILE_RUN *Run, uint32_t OutIndex, const char *Why)
{
  if (Run->FirstBad == VDC_NO_INDEX) {
    Run->FirstBad = OutIndex;
    snprintf (Run->Why, sizeof (Run->Why), "%s", (Why != NULL) ? Why : "the frame failed");
  }
}

/*
 * 被 C.4.4 丢弃的输出单元（IDR 的 no_output_of_prior_pics_flag 为 1 时清空全部帧缓冲）解完即释放
 * 表面：它不再哈希、不占输出序号，表面留给后面的图像。Released 记已释放的单元，同一单元只写一行。
 */
static void
VpH264DropReady (VP_H264_FILE_RUN *Run, uint8_t *Held, uint32_t HeldFirst, uint32_t UnitCount,
                 uint8_t *Released)
{
  uint32_t U;

  for (U = 0u; (Run->Dropped != NULL) && (U < UnitCount); U++) {
    VCF_H264_UNIT *Unit = &Run->Units[U];

    if ((Run->Dropped[U] == 0u) || (Released[U] != 0u) || (Unit->Have == 0)) {
      continue;
    }
    Released[U] = 1u;
    if (Unit->First >= HeldFirst) {
      Held[Unit->First - HeldFirst] = 0u;
    }
    if ((Unit->Second != VCF_NO_INDEX) && (Unit->Second >= HeldFirst)) {
      Held[Unit->Second - HeldFirst] = 0u;
    }
    Info ("h264: %s: output unit of decode index %u dropped (no_output_of_prior_pics_flag=1)", Run->Name,
          (unsigned)Unit->First);
  }
}

/* 一项没有算出摘要（没有提交成功）时仍按输出次序占一个序号。 */
static void
VpH264FileNoDigest (VP_H264_FILE_RUN *Run)
{
  Run->Verdict.OutputFrames++;
  if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
    Run->Verdict.FramesMatch = 0;
    if (Run->Verdict.FirstBad == VDC_NO_INDEX) {
      Run->Verdict.FirstBad = Run->Verdict.OutputFrames - 1u;
    }
  }
}

/* 一个输出帧在表面上的视图：亮度在表面起点，色度在 ChromaOffset，行距取布局；起点与宽高取
   SPS 帧裁剪之后的矩形。场对的两个场写在同一块表面上（上、下场按行交错成一帧），因此第二场
   解完之后整块按这一段的布局读就是参考 YUV 里的一帧。
   布局按这一段 SPS 的位深与色度定：8 位 4:2:0 是 NV12；10 位是 RK 紧凑 10 位（4 个样本占 5
   字节，与 MPP 的 MPP_FMT_YUV420SP_10BIT 同一口径）；单色是 YUV400，只有亮度进摘要（单元不
   写色度平面，那块字节还是提交前的填充值）。 */
static void
VpH264FileView (const VPD_DEC *D, uint32_t Surface, const VDC_RECT *Rect, VDC_FRAME *F)
{
  const uint8_t *Base = (const uint8_t *)D->Surf[Surface].Cpu;
  VDC_FRAME      Whole;

  Whole.Luma   = Base;
  Whole.Chroma = Base + (size_t)D->Layout.Surface.ChromaOffset;
  Whole.Stride = D->Layout.Surface.Stride;
  Whole.Width  = D->Width;
  Whole.Height = D->Height;
  if (D->BitDepth == 10u) {
    Whole.Layout = VDC_LAYOUT_RK10;
  } else {
    Whole.Layout = (D->ChromaFormatIdc == 0u) ? VDC_LAYOUT_MONO : VDC_LAYOUT_NV12;
  }
  VdcFrameCrop (&Whole, Rect, F);
}

/* 一个输出帧的两张图都提交成功才算可以输出（场对的第二场还没解出来时等它）。 */
static void
VpH264UpdateHave (VCF_H264_UNIT *Unit, const VP_H264_SLOT *Slots)
{
  Unit->Have = ((Slots[Unit->First].Have != 0) &&
                ((Unit->Second == VCF_NO_INDEX) || (Slots[Unit->Second].Have != 0))) ? 1 : 0;
}

/*
 * 撞出（输出次序轮到）的输出帧逐个哈希：按输出次序送进逐帧与整段两个上下文、与 -md5 的清单
 * 对照，写一行 INFO；不符时写一行 TEST 与诊断，给了 -save 的目录时把那块表面写成文件。Order 是
 * 建段时 VcfH264OrderAndSplit 按 H.264 附录 C.4 走出来的输出帧次序（输出单元号），Dropped 是同一
 * 遍定下的丢弃表；NextOut 是本段下一个要输出的位置，前面的输出帧还没解出来时就此停下，等它。
 * 这一帧没有表面时仍占一个输出序号。
 */
static void
VpH264EmitReady (APP *A, VP_H264_FILE_RUN *Run, VPD_DEC *Decs, uint32_t DecCount, VP_H264_SLOT *Slots,
                 uint8_t *Held, uint32_t HeldFirst, const VDC_RECT *SubRects)
{
  while (Run->NextOut < Run->UnitCount) {
    uint32_t    UnitIndex = Run->Order[Run->NextOut];
    VCF_H264_UNIT *U = &Run->Units[UnitIndex];
    VP_H264_SLOT *S1 = &Slots[U->First];
    uint32_t    OutIndex = Run->Verdict.OutputFrames;
    char        Name[160];
    char        Hex[VPA_MD5_HEX_BYTES];
    char        Why[640];
    uint8_t     Digest[VPA_MD5_DIGEST_BYTES];
    VDC_FRAME   View;
    VPD_DEC    *D;
    const VDC_RECT *Rect;
    int         Ok = 1;

    if (U->Have == 0) {
      break;
    }
    snprintf (Name, sizeof (Name), "%s-out%u", Run->Name, (unsigned)OutIndex);
    if ((S1->Have == 0) || (S1->Sub >= DecCount)) {
      snprintf (Why, sizeof (Why), "output frame %u is decode index %u, which has no surface: the frame was not "
                "submitted", (unsigned)OutIndex, (unsigned)U->First);
      Test (Name, 0, Why);
      VpH264FileNoDigest (Run);
      VpH264FileFail (Run, OutIndex, Why);
      if (U->First >= HeldFirst) {
        Held[U->First - HeldFirst] = 0u;
      }
      Run->NextOut++;
      continue;
    }
    if ((U->Second != VCF_NO_INDEX) && ((Slots[U->Second].Have == 0) ||
                                        (Slots[U->Second].Surface != S1->Surface))) {
      snprintf (Why, sizeof (Why), "output frame %u: the two fields of the pair (decode indices %u and %u) did not "
                "reach the same surface", (unsigned)OutIndex, (unsigned)U->First, (unsigned)U->Second);
      Test (Name, 0, Why);
      VpH264FileNoDigest (Run);
      VpH264FileFail (Run, OutIndex, Why);
      if (U->First >= HeldFirst) {
        Held[U->First - HeldFirst] = 0u;
        if (U->Second != VCF_NO_INDEX) {
          Held[U->Second - HeldFirst] = 0u;
        }
      }
      Run->NextOut++;
      continue;
    }
    D = &Decs[S1->Sub];
    Rect = &SubRects[S1->Sub];
    VpH264FileView (D, S1->Surface, Rect, &View);
    VdcHashFrame (&Run->Hash, &View, Digest);
    VpaMd5Hex (Digest, Hex);
    Ok = 1;
    if ((Run->Expect != NULL) && (Run->Expect->HasList != 0)) {
      if (OutIndex >= Run->Expect->Count) {
        snprintf (Why, sizeof (Why), "output frame %u has md5 %s, the -md5 list holds %u line(s)",
                  (unsigned)OutIndex, Hex, (unsigned)Run->Expect->Count);
        Ok = 0;
      } else if (strcmp (Hex, Run->Expect->Entries[OutIndex].Hex) != 0) {
        snprintf (Why, sizeof (Why), "output md5 %s differs from the expected %s", Hex,
                  Run->Expect->Entries[OutIndex].Hex);
        Ok = 0;
      }
    }
    VdcVerdictFrame (&Run->Verdict, Run->Expect, Digest);
    if ((Run->Verdict.FirstBad == OutIndex) && (Run->Verdict.FirstBadInWhole != VDC_NO_INDEX)) {
      Info ("%s: conf: output frame %u equals expected frame %u", Run->Name, (unsigned)OutIndex,
            (unsigned)Run->Verdict.FirstBadInWhole);
    }
    Info ("%s: output frame %u: decode index %u%s surface[%u], output md5 %s%s%s", Name, (unsigned)OutIndex,
          (unsigned)U->First, (U->Second != VCF_NO_INDEX) ? " and" : "", S1->Surface, Hex, (Ok != 0) ? "" : ": ",
          (Ok != 0) ? "" : Why);
    if (U->Second != VCF_NO_INDEX) {
      Info ("%s: output frame %u: decode index %u (second field of the pair on surface[%u])", Name,
            (unsigned)OutIndex, (unsigned)U->Second, S1->Surface);
    }
    if (Ok == 0) {
      Test (Name, 0, Why);
      Info ("%s: diag: surface[%u] crc 0x%08X (stride %u, coded %ux%u); rows still at the fill byte 0x%02X: "
            "y %u/%u, uv %u/%u", Name, S1->Surface, VpdSurfaceCrc (D, S1->Surface, D->Width, D->Height),
            D->Layout.Surface.Stride, (unsigned)D->Width, (unsigned)D->Height, VPD_FILL_BYTE,
            VpdFillRows (D, S1->Surface, 0u), VpdPlaneRows (D, 0u),
            VpdFillRows (D, S1->Surface, 1u), VpdPlaneRows (D, 1u));
      if (A->SaveDir[0] != '\0') {
        (void)VpdSaveSurfaceRect (D, S1->Surface, Rect->Left, Rect->Top, Rect->Width, Rect->Height,
                                  A->SaveDir, Name);
      }
      VpH264FileFail (Run, OutIndex, Why);
    }
    if (U->First >= HeldFirst) {
      Held[U->First - HeldFirst] = 0u;
      if (U->Second != VCF_NO_INDEX) {
        Held[U->Second - HeldFirst] = 0u;
      }
    }
    Run->NextOut++;
  }
}

/*
 * -h264 -file：一段磁盘上的 Annex B 码流。建段由 VcfBuild 做（7.4.1.2.4 的分帧、按 id 的参数集表、
 * 附录 C.4 的输出次序与丢弃、IRAP 处尺寸变化时的子段）；解码初始化与逐帧提交沿用 -h264 组的两半帧
 * 函数 VpdDecFrameBegin、VpdDecFrameComplete，每一帧的 DXVA 输入由 VcfH264Prepare 准备（参考标记、
 * 跳号的不存在帧与 MMCO5 的 POC 都在那里做）。输出按建段定下的次序：场对并成一个输出单元（第二场
 * 解完才哈希整帧），不成对的场单独一帧；被 C.4.4 丢弃的单元照常解码、不哈希、解完即释放表面。每帧
 * 按 SPS 的帧裁剪算 NV12 的 MD5，与 -md5 的清单和 -md5all 的整段摘要对照，末尾写一行 CONF。
 *
 * 表面在子段内按"不在参考 DPB 里、也不被还没输出的帧占着"分配：撞出时读的是它当时的内容，而两个场
 * 共写第一场那块表面（提交第二场时不清它）。跳号新加的不存在帧也经同一个函数取号，占到它离开参考
 * DPB 为止（不解码、不提交）。某个子段的解码缓冲都留到整段结束：跨子段的输出次序还在旧子段的表面里。
 *
 * 某一张被解析器或库拒绝时按分类表记 unsupported、parser 或 error，并在这一帧停下：余下的帧不提交
 * （它们多半引用被拒的帧），CONF 写出帧序号与原因。
 */
/*
 * -h264conf：一段的结论。VCF_* 的取值与原因，供分组自己写 TEST 行（-file 方式不看这个）。
 * Frames 是解出的输出帧数。
 */
typedef struct {
  uint32_t Result;
  uint32_t Frames;
  char     Why[640];
} VP_H264_FILE_OUT;

static void
RunH264File (APP *A, const VDC_EXPECT *Expect, VP_H264_FILE_OUT *Out)
{
  VCF_SEG               Seg;
  uint8_t               Digest[VPA_MD5_DIGEST_BYTES];
  VPD_DEC              *Decs = NULL;
  VPH_DPB              *Dpbs = NULL;
  VP_H264_SLOT         *Slots = NULL;
  VDC_RECT             *SubRects = NULL;
  uint8_t              *Held = NULL;
  uint8_t              *Released = NULL;
  uint32_t             *MixedSeen = NULL;
  VPH_SLICE            *Slices = NULL;
  DXVA_Slice_H264_Short *Short = NULL;
  uint8_t              *Rbsp = NULL;
  uint8_t              *StreamCpu = NULL;
  size_t                StreamCap = 0u;
  VP_H264_FILE_RUN      Run;
  VCF_H264_SURFACES     Surf;
  VCF_H264_CHECK        Chk;
  VCF_CONF              Conf;
  char                  Name[128];
  char                  InitName[160];
  char                  Why[640];
  char                  ConfWhy[640];
  const char           *Reason = NULL;
  uint32_t              Rc;
  uint32_t              Result;
  uint32_t              Count;
  uint32_t              DecCount = 0u;
  uint32_t              Sub;
  uint32_t              Frame = 0u;
  uint32_t              HeldFirst = 0u;
  uint32_t              J;
  int                   FailBefore = g_fail;
  int                   Stop = 0;
  int                   Verdict;

  Why[0] = '\0';
  /* 建表失败的分支在 VcfH264CheckStart 之前就 goto Done，Done 无条件 VcfH264CheckFree */
  memset (&Chk, 0, sizeof (Chk));
  VdcSegmentName (A->Av1File, Name, sizeof (Name));
  snprintf (InitName, sizeof (InitName), "%s-init", Name);
  memset (&Conf, 0, sizeof (Conf));
  Conf.Name = Name;
  Conf.Codec = VCF_CODEC_H264;
  Conf.FirstBad = VCF_NO_INDEX;

  memset (&Seg, 0, sizeof (Seg));
  Rc = VcfBuild (VCF_CODEC_H264, A->Av1File, VPA_UNIT_IVF, &Seg, Why, sizeof (Why));
  if (Rc != VCF_PASS) {
    if ((Rc == VCF_UNSUPPORTED) || (Rc == VCF_PARSER)) {
      printf ("TEST %s SKIP  %s\n", InitName, Why);
    } else {
      Test (InitName, 0, Why);
    }
    Conf.Result = Rc;
    Conf.Reason = Why;
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }
  Count = Seg.H264.C.FrameCount;

  if (VpSegmentDevice (A, Seg.H264.C.Name) == 0) {
    Test (InitName, 0, "the device was in error after an earlier group and could not be rebuilt (see the INFO lines above)");
    Conf.Result = VCF_FAIL;
    Conf.Reason = "the device was in error after an earlier group and could not be rebuilt";
    VcfWriteConf (&Conf);
    VcfSegFree (&Seg);
    return;
  }

  Rbsp     = (uint8_t *)malloc (Seg.H264.C.Bytes + 1u);
  Slots    = (VP_H264_SLOT *)calloc (Count, sizeof (Slots[0]));
  Held     = (uint8_t *)calloc (Count, sizeof (Held[0]));
  Released = (uint8_t *)calloc (Seg.H264.UnitCount, sizeof (Released[0]));
  Decs     = (VPD_DEC *)calloc (Seg.H264.C.SubSegments, sizeof (Decs[0]));
  Dpbs     = (VPH_DPB *)calloc (Seg.H264.C.SubSegments, sizeof (Dpbs[0]));
  SubRects = (VDC_RECT *)calloc (Seg.H264.C.SubSegments, sizeof (SubRects[0]));
  Slices   = (VPH_SLICE *)calloc (VPH_MAX_SLICES, sizeof (Slices[0]));
  Short    = (DXVA_Slice_H264_Short *)calloc (VPH_MAX_SLICES, sizeof (Short[0]));
  MixedSeen = (uint32_t *)calloc (Count + 1u, sizeof (MixedSeen[0]));
  if ((Rbsp == NULL) || (Slots == NULL) || (Held == NULL) || (Released == NULL) || (Decs == NULL) ||
      (Dpbs == NULL) || (SubRects == NULL) || (Slices == NULL) || (Short == NULL) ||
      (MixedSeen == NULL)) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc failed for the frame, surface and output tables of %u picture(s)",
              (unsigned)Count);
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    goto Done;
  }

  if (VcfH264CheckStart (&Chk, &Seg.H264) != VCF_PASS) {
    snprintf (ConfWhy, sizeof (ConfWhy), "malloc(%u) failed for the surface numbers of the second output pass",
              (unsigned)(Seg.H264.UnitCount * sizeof (uint32_t)));
    Test (InitName, 0, ConfWhy);
    Conf.Result = VCF_ERROR;
    Conf.Reason = ConfWhy;
    goto Done;
  }
  Surf.Check = (Chk.Active != 0) ? &Chk : NULL;
  memset (&Run, 0, sizeof (Run));
  Run.Expect    = Expect;
  Run.Name      = Seg.H264.C.Name;
  Run.Units     = Seg.H264.Units;
  Run.Dropped   = Seg.H264.Dropped;
  Run.Order     = Seg.H264.Output;
  Run.UnitCount = Seg.H264.OutputUnits;
  Run.MixedSeen = MixedSeen;
  Run.FirstBad  = VDC_NO_INDEX;
  snprintf (Run.Note, sizeof (Run.Note), "%s", Seg.H264.UnitsNote);
  VdcHashInit (&Run.Hash);
  VdcVerdictBegin (&Run.Verdict, Expect);

  /* 不成对的场：按一帧输出，并写一行说明（CONF 的原因里也写一句）。 */
  for (Frame = 0u; Frame < Seg.H264.UnitCount; Frame++) {
    if (Seg.H264.Units[Frame].LoneField != 0) {
      Info ("h264: %s: decode index %u is a field picture (field_pic_flag=1) with no complementary field of "
            "the same frame_num and PPS next in decoding order; it is output as one frame",
            Seg.H264.C.Name, (unsigned)Seg.H264.Units[Frame].First);
    }
  }

  Result = VCF_PASS;
  for (Sub = 0u; (Sub < Seg.H264.C.SubSegments) && (Stop == 0); Sub++) {
    const VPH_SPS *Sps = (const VPH_SPS *)Seg.H264.Pic[Seg.H264.SubStart[Sub]].Pic.Sps;
    uint32_t       First = Seg.H264.SubStart[Sub];
    uint32_t       Last = (Sub + 1u < Seg.H264.C.SubSegments) ? Seg.H264.SubStart[Sub + 1u] : Count;
    uint32_t       CodedWidth = Sps->PicWidthInMbs * 16u;
    uint32_t       CodedHeight = Sps->FrameHeightInMbs * 16u;
    uint32_t       SurfaceCount = Last - First;
    uint32_t       MaxStream = 0u;
    uint32_t       LumaBit = 0u;
    uint32_t       ChromaBit = 0u;

    VdcCropRectH264 (Sps->Width, Sps->Height, Sps->CropUnitX, Sps->CropUnitY,
                     Sps->FrameCropLeftOffset, Sps->FrameCropTopOffset, &SubRects[Sub]);
    for (Frame = First; Frame < Last; Frame++) {
      uint32_t Total = 0u;

      for (J = 0u; J < Seg.H264.Pic[Frame].Pic.SliceCount; J++) {
        Total += (uint32_t)Seg.H264.Pic[Frame].Pic.Slices[J].Bytes;
      }
      if (Total > MaxStream) {
        MaxStream = Total;
      }
    }
    StreamCap = ((size_t)MaxStream + 64u + 15u) & ~(size_t)15u;
    free (StreamCpu);
    StreamCpu = (uint8_t *)calloc (1u, StreamCap);
    if (StreamCpu == NULL) {
      snprintf (ConfWhy, sizeof (ConfWhy), "calloc(%u) failed for the stream block of sub-segment %u",
                (unsigned)StreamCap, (unsigned)Sub);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    if (SurfaceCount > VPD_MAX_SURFACES) {
      SurfaceCount = VPD_MAX_SURFACES;
    }
    Frame = First;   /* 建不起缓冲时停下，收尾的 INFO 报这一子段的第一帧 */
    if (VpdDecInit (A, &Decs[Sub], CodedWidth, CodedHeight, Sps->FrameMbsOnlyFlag,
                    8u + Sps->BitDepthLumaMinus8, Sps->ChromaFormatIdc, (uint32_t)StreamCap,
                    SurfaceCount) == 0) {
      /* 库在布局一层拒绝尺寸或位深是能力之外（与 -scan 的分类表同一套码），记 SKIP 与
         unsupported；其余建不起来的记 FAIL。 */
      if (Decs[Sub].LayoutCode != 0u) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the library refused the buffer layout: %s = %u (%s)",
                  (Decs[Sub].LayoutField != NULL) ? Decs[Sub].LayoutField : "?", (unsigned)Decs[Sub].LayoutValue,
                  vcodec_layout_reason_name (Decs[Sub].LayoutCode));
        printf ("TEST %s SKIP  %s\n", InitName, ConfWhy);
        Result = VCF_UNSUPPORTED;
        Reason = ConfWhy;
      } else {
        Test (InitName, 0, "the decode buffers could not be created (see the INFO lines above)");
        Result = VCF_FAIL;
        Reason = "the decode buffers could not be created";
      }
      Stop = 1;
      break;
    }
    /* 10 位按 RK 紧凑 10 位读：裁剪起点落在整字节上才取得到对的样本（与 HEVC 的一致性窗口同一
       判据）。起点不在整字节上时写出偏移与位深，判 error，这一段不再往下。 */
    if ((8u + Sps->BitDepthLumaMinus8 == 10u) &&
        (VdcCropByteAligned (VDC_LAYOUT_RK10, SubRects[Sub].Left, &LumaBit, &ChromaBit) == 0)) {
      snprintf (ConfWhy, sizeof (ConfWhy),
                "sub-segment %u: the frame crop starts at luma x %u (frame_crop_left_offset %u) which is not "
                "on a byte boundary in the compact 10-bit layout (luma bit offset %u, chroma bit offset %u); "
                "the frame is not hashed or saved", (unsigned)Sub, (unsigned)SubRects[Sub].Left,
                (unsigned)Sps->FrameCropLeftOffset, (unsigned)LumaBit, (unsigned)ChromaBit);
      Test (InitName, 0, ConfWhy);
      Result = VCF_ERROR;
      Reason = ConfWhy;
      Stop = 1;
      break;
    }
    /* 单色与 10 位的输出形状：单元按 YUV400 只写亮度 / 按紧凑 10 位写两个平面，摘要与保存都按它读 */
    if ((Sps->ChromaFormatIdc == 0u) || (Sps->BitDepthLumaMinus8 != 0u)) {
      Info ("h264: %s: sub-segment %u: %u-bit %s, stride %u aligned height %u; %s", Seg.H264.C.Name,
            (unsigned)Sub, (unsigned)(8u + Sps->BitDepthLumaMinus8),
            (Sps->ChromaFormatIdc == 0u) ? "monochrome 4:0:0" : "4:2:0",
            (unsigned)Decs[Sub].Layout.Surface.Stride, (unsigned)Decs[Sub].Layout.Surface.Height,
            (Sps->ChromaFormatIdc == 0u)
              ? "the unit writes luma only (MPP_FMT_YUV400): the chroma plane keeps the fill byte and is not "
                "part of the output md5"
              : "the output is compact 10-bit (4 samples in 5 bytes, MPP_FMT_YUV420SP_10BIT)");
    }
    DecCount = Sub + 1u;
    HeldFirst = First;
    VphDpbInit (&Dpbs[Sub]);
    VcfH264CheckDpb (&Chk, Sps);
    memset (Held, 0, Count);
    memset (&Surf, 0, sizeof (Surf));
    Surf.SurfaceCount = SurfaceCount;
    Surf.Check        = (Chk.Active != 0) ? &Chk : NULL;

    for (Frame = First; (Frame < Last) && (Stop == 0); Frame++) {
      const VCS_PICTURE *Pic = &Seg.H264.Pic[Frame].Pic;
      VCF_H264_UNIT     *U = &Seg.H264.Units[Seg.H264.UnitOf[Frame]];
      VPD_FRAME_IN       In;
      VCF_H264_PREP      Prep;
      char               FrameName[160];
      uint32_t           Surface = 0u;
      uint32_t           LibCode = 0u;
      uint32_t           GotSurface = 0u;
      int                SurfaceOk = 0;
      int                Second = (U->Second == Frame) ? 1 : 0;
      uint32_t           K;

      snprintf (FrameName, sizeof (FrameName), "%s-%u", Seg.H264.C.Name, (unsigned)Frame);
      if (Second != 0) {
        Surface = U->Surface;   /* 场对的第二场写进第一场那块表面 */
      } else if (VcfH264PickSurface (&Dpbs[Sub], Held, First, Last, Frame, SurfaceCount, &Surface, Why,
                                     sizeof (Why)) == 0) {
        Test (FrameName, 0, Why);
        Result = VCF_FAIL;
        Reason = Why;
        Stop = 1;
        break;
      }
      Surf.SurfaceCount = SurfaceCount;
      Rc = VcfH264CheckBegin (&Chk, &Seg.H264, Frame, &Dpbs[Sub], ConfWhy, sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (FrameName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      Rc = VcfH264Prepare (&Seg.H264, Frame, &Dpbs[Sub], Surface, Slices, Short, Rbsp, Seg.H264.C.Bytes + 1u,
                           StreamCpu, StreamCap, &Prep, &Surf, Why, sizeof (Why));
      if (Rc != VCF_PASS) {
        /* Why 由 VcfH264Prepare 写好，以 "frame <解码序号>:" 开头；-scan 用同一个 Why 写
           CONF-SCAN，因此这里原样写，两种行的原因逐字相同。 */
        Test (FrameName, 0, Why);
        Result = Rc;
        Reason = Why;
        Stop = 1;
        break;
      }
      if (Second == 0) {
        U->Surface = Surface;
      }
      /* 走读两遍一致：这一张的撞出、丢弃与不存在帧数都要与建段表相同，否则输出次序与序号会错位 */
      Rc = VcfH264CheckPicture (&Chk, &Seg.H264, Frame, Surface, Surf.NewCount, &Prep.Info, &Dpbs[Sub], ConfWhy,
                                sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (FrameName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      /* 跳号新加的不存在帧：同一段只写前 8 行逐张（解码序号、frame_num、表面号），其后只计数，
         段末写一行合计（8.2.5.2 的每一帧都占一块表面） */
      for (K = 0u; (K < Surf.NewCount) && (K < VCF_H264_INFO_PAIRS) &&
                  (Run.NonExistLines < VDC_NONEXIST_MAX); K++) {
        Info ("h264: %s: decode index %u: non-existing frame_num %u takes surface %u", Seg.H264.C.Name,
              (unsigned)Frame, (unsigned)Surf.NewFrameNum[K], (unsigned)Surf.NewSurface[K]);
        Run.NonExistLines++;
      }
      Run.NonExistTotal += Surf.NewCount;
      /* 两场长期位不同（DXVA 每帧只有一个长期位）：同一段里同一个 frame_num 只写一次 */
      for (J = 0u; J < Prep.Info.MixedCount; J++) {
        uint32_t Num = Prep.Info.MixedFrameNum[J];
        int      Seen = 0;

        for (K = 0u; K < Run.MixedCount; K++) {
          if (Run.MixedSeen[K] == Num) {
            Seen = 1;
            break;
          }
        }
        if (Seen != 0) {
          continue;
        }
        /* 同一原因只在第一次出现时写行：前 VDC_MIXED_MAX 个写行，其后只计数；去重表按段内
           图像数给足，合计因此是真正不同的 frame_num 个数 */
        Run.MixedSeen[Run.MixedCount] = Num;
        Run.MixedCount++;
        if (Run.MixedLines < VDC_MIXED_MAX) {
          Run.MixedLines++;
          Info ("h264: %s: decode index %u: frame_num %u has one long-term and one short-term field",
                Seg.H264.C.Name, (unsigned)Frame, (unsigned)Num);
        }
      }
      memset (&In, 0, sizeof (In));
      In.Pic            = &Prep.Params;
      In.Qm             = &Prep.Qm;
      In.Slices         = Short;
      In.SliceCount     = Prep.SliceCount;
      In.StreamCpu      = StreamCpu;
      In.StreamLength   = Prep.PackedBytes;
      In.TimeoutThreshold = 0u;
      In.FieldCoded     = Pic->FieldPicFlag;
      In.KeepSurface    = Second;
      Rc = VpdFileFrameTest (A, &Decs[Sub], &In, FrameName, &LibCode, Why, sizeof (Why), &GotSurface,
                             &SurfaceOk);
      if (SurfaceOk != 0) {
        Slots[Frame].Surface = GotSurface;
        Slots[Frame].Sub     = Sub;
        Slots[Frame].Have    = 1;
        Held[Frame - First]  = (uint8_t)(GotSurface + 1u);
      }
      VpH264UpdateHave (U, Slots);
      if ((Rc == VPD_FILE_LIB) || (Rc == VPD_FILE_EARLY)) {
        Result = (Rc == VPD_FILE_LIB) ? VcfClassifyH264Lib (LibCode) : VCF_ERROR;
        /* Why 本身不带帧序号：CONF 的 reason= 补上这一帧的解码序号。H.264 的输出次序在这一帧
           之后才定（还有已解未输出的帧排在它前面），定位不到输出帧，first_bad 因此写 -。 */
        snprintf (ConfWhy, sizeof (ConfWhy), "frame %u: %s", (unsigned)Frame, Why);
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
      if (Rc == VPD_FILE_CRITERIA) {
        VpH264FileFail (&Run, Run.Verdict.OutputFrames, Why);
      }
      /* 被 C.4.4 丢弃的输出单元解完即释放表面：不哈希、不占输出序号 */
      VpH264DropReady (&Run, Held, First, Seg.H264.UnitCount, Released);
      VpH264EmitReady (A, &Run, Decs, DecCount, Slots, Held, First, SubRects);
    }
    /* 子段结束：第二遍把输出 DPB 撞完，最后一段另核次序表与丢弃表是否都核过 */
    if (Stop == 0) {
      Rc = VcfH264CheckFlush (&Chk, &Seg.H264, (Last > 0u) ? (Last - 1u) : 0u,
                              (Sub + 1u == Seg.H264.C.SubSegments) ? 1u : 0u, ConfWhy,
                              sizeof (ConfWhy));
      if (Rc != VCF_PASS) {
        Test (InitName, 0, ConfWhy);
        Result = VCF_ERROR;
        Reason = ConfWhy;
        Stop = 1;
        break;
      }
    }
  }

  /* 全部解完之后把还没走的输出帧走完（每个子段的最后一帧之后已经走过一遍，这里是兜底）。
     被拒停下时不再往前：后面的帧没解，按次序挡在前面的输出帧也无法输出。 */
  if (Stop == 0) {
    VpH264EmitReady (A, &Run, Decs, DecCount, Slots, Held, HeldFirst, SubRects);
  } else if (Count > 0u) {
    Info ("h264: %s: the segment was stopped at decode index %u; the remaining frame(s) were not submitted",
          Seg.H264.C.Name, (unsigned)((Frame < Count) ? Frame : Count - 1u));
  }
  if (Run.NonExistTotal != 0u) {
    Info ("h264: %s: %u non-existing frame(s) took a surface (at most %u line(s) were written per "
          "segment; after that only counted)", Seg.H264.C.Name, (unsigned)Run.NonExistTotal,
          (unsigned)VDC_NONEXIST_MAX);
  }
  if (Run.MixedCount != 0u) {
    Info ("h264: %s: %u frame_num(s) had one long-term and one short-term field (at most %u line(s) were "
          "written; after that only counted)", Seg.H264.C.Name, (unsigned)Run.MixedCount,
          (unsigned)VDC_MIXED_MAX);
  }

  VdcHashStreamFinal (&Run.Hash, Digest);
  VdcVerdictEnd (&Run.Verdict, Expect, Digest);
  if (Result == VCF_PASS) {
    /* 判据：逐帧清单与整段摘要都与参照相符才是 pass；两项参照都没有是 decoded；其余 fail。 */
    Verdict = VdcVerdictResult (&Run.Verdict);
    if ((Run.FirstBad != VDC_NO_INDEX) || (Verdict == 0)) {
      Result = VCF_FAIL;
    } else if (Verdict > 0) {
      Result = VCF_PASS;
    } else {
      Result = VCF_DECODED;
    }
    Reason = (Run.Why[0] != '\0') ? Run.Why : NULL;
    if ((Result == VCF_FAIL) && (Reason == NULL)) {
      if (Run.Verdict.FramesMatch == 0) {
        snprintf (ConfWhy, sizeof (ConfWhy), "the output has %u frame(s), the -md5 list holds %u line(s)",
                  (unsigned)Run.Verdict.OutputFrames, (unsigned)Expect->Count);
      } else {
        snprintf (ConfWhy, sizeof (ConfWhy), "the whole-stream md5 %s differs from the expected %s",
                  Run.Verdict.WholeHex, Expect->Whole.Hex);
      }
      Reason = ConfWhy;
    }
    if (Run.Note[0] != '\0') {
      Reason = Run.Note;   /* 不成对的场：结论不改，原因里注明 */
    }
  }
  Conf.Result = Result;
  Conf.Frames = Run.Verdict.OutputFrames;
  Conf.HasExpected = (Expect->HasList != 0) ? 1 : 0;
  Conf.Expected = Expect->Count;
  Conf.FirstBad = Run.FirstBad;
  Conf.Md5 = Run.Verdict.WholeHex;
  Conf.ExpectedMd5 = (Expect->HasWhole != 0) ? Expect->Whole.Hex : NULL;
  Conf.Reason = Reason;

Done:
  if (Out != NULL) {
    Out->Result = Conf.Result;
    Out->Frames = Conf.Frames;
    snprintf (Out->Why, sizeof (Out->Why), "%s", (Conf.Reason != NULL) ? Conf.Reason : "");
  }
  for (Sub = 0u; Sub < DecCount; Sub++) {
    VpdDecDestroy (A, &Decs[Sub]);
  }
  VcfWriteConf (&Conf);
  if ((Conf.Result == VCF_FAIL) && (g_fail == FailBefore)) {
    g_fail++;   /* 帧数或整段摘要不符：逐帧 TEST 都通过了，这里补一条 */
  }
  VcfH264CheckFree (&Chk);
  free (Rbsp);
  free (Slots);
  free (Held);
  free (Released);
  free (MixedSeen);
  free (Decs);
  free (Dpbs);
  free (SubRects);
  free (StreamCpu);
  free (Slices);
  free (Short);
  VcfSegFree (&Seg);
}

/* ---- -h264conf：H.264 一致性集里的单色两段与 10 位两段 --------------------------------------------------------- */

/* 四段的段名、目录内的相对路径与官方给出的参数（JVT 一致性包的 readme 与 .txt）：单色两段是 CIF 352x288、
   100 帧、High profile、chroma_format_idc 为 0；10 位两段是 1920x1088、4:2:0，bit_depth_luma_minus8 与
   bit_depth_chroma_minus8 都是 2，第一段只有 I 切片。码流不内置（单色两段各 1.8 MB 上下，10 位的一段近
   100 MB），由 -h264conf <目录> 给出磁盘上的目录：先按段名找子目录里的那一份，找不到再按下面 Rel 的
   文件名的在目录里平铺的那一份（JVT 的 zip 解出来就是平铺的）。 */
typedef struct {
  const char *Name;
  const char *Rel;
  const char *Note;
} VP_H264_CONF_SEG;

static const VP_H264_CONF_SEG k_h264Conf[] = {
  { "HPCAMOLQ_BRCM_B", "HPCAMOLQ_BRCM_B/HPCAMOLQ_BRCM_B.264",
    "JVT-L047d11 Foreman CIF 352x288, 100 frames, High profile, chroma_format_idc 0 (monochrome)" },
  { "HPCVMOLQ_BRCM_B", "HPCVMOLQ_BRCM_B/HPCVMOLQ_BRCM_B.264",
    "JVT-L047d11 CIF 352x288, 100 frames, High profile, chroma_format_idc 0 (monochrome)" },
  { "FREH10-1", "FREH10-1/WB_10bit_QP21_I-Only_1920x1088.264",
    "FRExt 10-bit 4:2:0 1920x1088, I slices only, bit_depth_luma_minus8 2" },
  { "FREH10-2", "FREH10-2/WB_10bit_QP21_1920x1088.264",
    "FRExt 10-bit 4:2:0 1920x1088, I, P and B slices, bit_depth_luma_minus8 2" },
};

#define VP_H264_CONF_COUNT ((uint32_t)(sizeof (k_h264Conf) / sizeof (k_h264Conf[0])))

/* JVT 一致性包解出来的码流是平铺的（一个 zip 里就是 <段名>.264 与 10 位那两段的
   WB_10bit_*.264），不按段名分子目录。k_h264Conf 的 Rel 先按子目录找（与 board-checks.psd1 里
   写的前提一致），找不到再按文件名的最后一段在同一个目录里找一层。返回找到的路径写进 Path，
   没找到时 Path 里留的是子目录那条（要写进 SKIP 行）。 */
static int
VpH264ConfFind (const char *Dir, const char *Rel, char *Path, size_t Cap)
{
  const char *Base = strrchr (Rel, '/');
  FILE       *Fp;

  Base = (Base != NULL) ? (Base + 1) : Rel;
  snprintf (Path, Cap, "%s/%s", Dir, Rel);
  Fp = fopen (Path, "rb");
  if (Fp != NULL) {
    fclose (Fp);
    return 1;
  }
  snprintf (Path, Cap, "%s/%s", Dir, Base);
  Fp = fopen (Path, "rb");
  if (Fp != NULL) {
    fclose (Fp);
    return 1;
  }
  snprintf (Path, Cap, "%s/%s", Dir, Rel);
  return 0;
}

/*
 * -h264conf：按 k_h264Conf 逐段解码，每段一行 TEST。解码走 -h264 -file 的同一条路径（建段、附录 C.4 的
 * 输出次序、逐帧提交与判据）；没有逐帧参照，结论记 decoded 时同样算通过。
 *   TEST h264conf-<段名> PASS   解完 Frames 帧（帧数写在前一行 INFO）
 *   TEST h264conf-<段名> SKIP   寄存器库按能力之外拒绝（色度不是 4:2:0 与 4:0:0、位深不是 8 与 10、
 *                               单色而位深不是 8、FMO）：原因照抄库里那句，本表四段不落在这里
 *   TEST h264conf-<段名> FAIL   其它（解析器拒绝、提交失败、设备出错）
 * 目录里没有这一段时写 SKIP 并给出找过的两条路径（子目录那条与平铺的文件名），不影响其它段。
 */
static void
RunH264ConfGroup (APP *A, const char *Dir)
{
  VDC_EXPECT       Empty;
  VP_H264_FILE_OUT Out;
  char             Path[VP_PATH_ARG];
  char             Name[96];
  uint32_t         I;

  memset (&Empty, 0, sizeof (Empty));
  for (I = 0u; I < VP_H264_CONF_COUNT; I++) {
    snprintf (Name, sizeof (Name), "h264conf-%s", k_h264Conf[I].Name);
    Info ("h264conf: %s: %s", k_h264Conf[I].Name, k_h264Conf[I].Note);
    if (VpH264ConfFind (Dir, k_h264Conf[I].Rel, Path, sizeof (Path)) == 0) {
      const char *Base = strrchr (k_h264Conf[I].Rel, '/');

      Base = (Base != NULL) ? (Base + 1) : k_h264Conf[I].Rel;
      printf ("TEST %s SKIP  the stream is not in the directory given by -h264conf: %s (nor as %s/%s)\n",
              Name, Path, Dir, Base);
      continue;
    }
    snprintf (A->Av1File, sizeof (A->Av1File), "%s", Path);
    memset (&Out, 0, sizeof (Out));
    RunH264File (A, &Empty, &Out);
    if ((Out.Result == VCF_PASS) || (Out.Result == VCF_DECODED)) {
      Info ("h264conf: %s: %u frame(s) decoded", k_h264Conf[I].Name, (unsigned)Out.Frames);
      Test (Name, 1, NULL);
    } else if (Out.Result == VCF_UNSUPPORTED) {
      printf ("TEST %s SKIP  %s\n", Name, (Out.Why[0] != '\0') ? Out.Why : "the library refused the stream");
    } else {
      Test (Name, 0, (Out.Why[0] != '\0') ? Out.Why : "the segment did not decode");
    }
  }
  A->Av1File[0] = '\0';
}

/* 前提（适配器、节点 1、上下文、日志、命令缓冲）不通时四段各写一行 SKIP，段表与 RunH264ConfGroup 同一份。 */
static void
VpH264ConfSkipLines (void)
{
  uint32_t I;

  for (I = 0u; I < VP_H264_CONF_COUNT; I++) {
    printf ("TEST h264conf-%s SKIP  a precondition test did not pass\n", k_h264Conf[I].Name);
  }
}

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

#endif /* VDECPROBE_COUNT_TEST */
