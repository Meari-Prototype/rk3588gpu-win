---
id: VID-TEST-VENC
title: 编码探针
paths:
  - mesa/tests/vencprobe/vencprobe.c
  - mesa/tests/vencprobe/vencprobe_roi.h
  - mesa/tests/vencprobe/vencprobe_h265.h
  - mesa/tests/vencprobe/vencprobe_mcore.h
  - mesa/tests/vencprobe/vencprobe_jpege_run.h
  - mesa/tests/vencprobe/vencprobe_rc.h
  - mesa/tests/vencprobe/vencprobe_core.h
  - test/hosttest_core.c
  - mesa/tests/vencprobe/vencprobe_dump_data.h
  - mesa/tests/vencprobe/vencprobe_mf.h
  - mesa/tests/vencprobe/vencprobe_kmt.h
  - mesa/tests/vencprobe/vencprobe_test.c
  - mesa/tests/build-tests.ps1
---
# 编码探针

vencprobe：把编码寄存器库给出的写表经 `D3DKMT*` 提交到本驱动的编码节点，用系统 Media Foundation 的 H.264 解码器解出的帧、码流的语法核对与两遍编码的逐字节比对判定输出；JPEG 编码各组的写表交到 VEPU121 的四个核（每个核一个编码上下文），输出由系统的 WIC JPEG 解码器解成三个平面比 PSNR。

本目录写视频编码探针 vencprobe。程序不经 D3D 运行时：按 LUID 选本驱动的适配器，单元 3 各组按节点元数据找友好名为 `VEPU580` 且引擎类型为 `DXGK_ENGINE_TYPE_VIDEO_ENCODE` 的节点，建设备与编码上下文（单元 3；`-jpege`、`-jpegemc` 以及 `-reject`、`-fault` 的单元 6 段另按 `VEPU121-0`～`VEPU121-3` 四个节点各建一个单元 6 的上下文，见下），把编码寄存器库（`src\rockchip\venc\`）给出的写表作为提交私有数据交给编码节点，再按驱动的结果环、驱动日志与独立的解码器判定这一次编码。程序另有三处不访问 GPU 的打印（`-dump` 的 H.264 与 HEVC 写表、`-rdump` 的 ROI 段与两块 ROI 配置块、`-jdump` 的 JPEG 写表）与一组只读磁盘文件、只用解码器的复核（`-verify`）。程序不开窗口，屏幕上不绘制任何内容，输出英文。

## 职责

- 按 LUID 选本驱动的适配器（缺省自动选回答 `QKGR` 标识块的那个），单元 3 各组按节点元数据找名为 `VEPU580` 且引擎类型为 `DXGK_ENGINE_TYPE_VIDEO_ENCODE` 的编码节点；没有该节点时单元 3 各组写 `SKIP` 并写出原因（节点总数以及各节点的序号、引擎类型与名字，形如 `no node is named VEPU580`），不创建单元 3 上下文（`-reject` 与 `-fault` 跳过单元 3 各项后继续执行单元 6 段）。
- 建编码上下文（`RKG_VID_CTX_PRIV`，`Unit` = 3），分配在建上下文之后映射到 4 GiB 以下、驻留，并用 `0xE02` 核实第一页与护栏页；提交的私有数据是 `RKG_VID_SUB_ENC_PRIV`（16,408 字节：库写出的写表加本程序给的用户序号，序号从 1 起逐次加 1）。
- `-selftest`：不访问 GPU，用 MF 的 H.264 解码器（软件模式）解 `vdecprobe_vectors.h` 的四段码流，逐帧比裁剪后的 NV12 与向量里的 CRC32，并打印每帧的 MD5。这一组证明解码路径本身没有错，电脑与开发板都能运行。
- `-reject`：单元 3 的每条拒绝规则一张只违反它的写表，判据是提交返回成功、驱动日志写出该条原因；末尾四项核对 Escape `0xE0A` `VIDEO_ENC_RESULT` 的四条路径（被拒那一笔的用户序号、环里没有的序号、序号为 0、没带 `hContext`），另有一项 `kmt_block` 证明分配、映射、驻留与 `0xE02` 这一段可用。
- `-h264e`：按段表编七段（最后一段 `intra_352x288` 是 IDR、I、I、P，核硬件为非 IDR 帧内帧写的片头）。每帧生成写表、提交、等监视栅栏、按这一帧的用户序号取结果环的一项、由库判定；每段结束做语法核对、用 MF 的软件解码器解整段比逐帧 PSNR 与 MD5、核 `0x400C` 换算的平均 QP；隔一段别的编码把整段再编一遍，两遍逐字节相同。没有编码节点时整组 `SKIP` 并写原因。
- `-h265e`：按 HEVC 的段表编六段（176×144、1280×720、1920×1080、1918×1078 各 10 帧，4096×2304 两帧，352×288 的 IDR、CRA、CRA、P 四帧）。每帧由 HEVC 编码库（`src/rockchip/venc/` 的 `venc_h265.h`）出写表、提交、取结果、由库判定；每段结束核整段码流的语法（VPS、SPS、PPS 与逐帧的片头）、核 `0x400C` 换算的平均 QP（除数按 8×8 块数）；隔一段别的编码把整段再编一遍，两遍逐字节相同；4096×2304 一段另判 SPS 的 level。这一组不解码（HEVC 码流的复核在电脑上用 `-verify` 做）。没有编码节点时整组 `SKIP` 并写原因。
- `-mcore`：一个进程两台设备（同一个适配器），各建一个编码上下文：A 编 `high_1280x720`、B 编 `high_1920x1080`。先在 A 上把两段各单独编一次作参照（单个上下文，全部在编码核 0 上），再建 B，两次运行（次序 `AB` 与 `BA`）：每次运行先准备两个上下文的全部帧，再连续提交先手的全部帧、连续提交后手的全部帧，最后才按提交次序逐帧等结果。先手的作业依次进编码核 0，后手的作业因为排在先手之后上报、一直在途，进编码核 1。每段码流与参照逐字节相同；每次运行前后各读一次 `VIDEO_STATE`，判错误计数、两个编码核的启动数与"另一引擎正在执行时启动"。一帧失败时这一路上下文余下的帧不再提交，另一路继续编完；下一次运行之前出错的设备重建设备与编码上下文。读 `VIDEO_STATE` 判编码核 1 没有起来时整组一行 `SKIP`。这一组不进缺省组。
- `-mcorefault`：两次故障运行。A 的坏帧（四个码流地址指到一段 `0xE02` 核实没有映射的地址）第一次落编码核 0、第二次落编码核 1；B 编 `high_1920x1080`，在坏帧的页错误、上报与复位期间一直逐帧提交与等待。判四项：坏帧按失败收尾并对上日志、B 每帧与每遍都通过且不被系统置为出错、页错误与复位只出现在出坏帧的那个核上、B 至少一帧整个落在那个核的复位期间（按日志行的先后判）。之后两个上下文各重建（只重建出故障那一路）并按 `-mcore` 的运行 1 再编一次，合成一项 `recovery`。读 `VIDEO_STATE` 判编码核 1 没有起来时整组一行 `SKIP`。这一组不进缺省组。
- `-save <目录>`：与 `-h264e` 或 `-h265e` 一起用，写每段的码流（`.264` 或 `.265`）、源图样的 `.yuv` 与逐帧读数的 `.md5` 文本；与 `-jpege`、`-jpegemc` 一起用时每个通过的项写 `<名字>.jpg`（拼好的码流）与 `<名字>.src`（交给硬件的输入缓冲原样）。
- `-jpege`：在 VEPU121 四个 JPEG 编码核的第一个（优先 `VEPU121-0`）上按 `vencprobe_jpege.h` 的用例表编 98 个用例（图样 A、B × 四种尺寸 × 两档 Q × 六种输入，另两个旋转用例；每个不分段），另加三项：`jpege-repeat`（同一用例连编两遍，两份码流逐字节相同）、`jpege-bufful`（输出容量给 64 KiB，作业必须失败、护栏页完好、本步没有页错误与超时行，随后按 PartCap 重编通过）、`jpege-log`（整组的日志段里没有本进程的超时、页错误与引擎复位行）。每个用例核结果、段尾、标记结构、WIC 解出的三个平面的 PSNR。没有 `VEPU121` 节点时整组 `SKIP` 并写原因（各节点的序号、引擎类型与名字）。这一组不进缺省组。
- `-jpegemc`：分段与四核同编。三张大图（图样 B 1920×1080、图样 B 3840×2160、图样 A 8176×8176，NV12、Q90）按找到的核数分段，段 k 交给第 k 个核（`VEPU121-<k>`），四段全部交出之后再依次等；每段判结果环一项与段尾（非末段以段末 RST 收尾），拼接（第 1..n-1 段移到第 0 段之后、调 `venc_jpeg_trailer`）后判标记（RST 数 = 段数 − 1、DRI 与宽高按计划）、WIC 解码与三个平面的 PSNR。另三项：`jpegemc-1080p-single`（同一张 1920×1080 在第一个核上不分段编一次，与四段的耗时对照）、每个找到的核各编一张 1280×720 同时在途（`jpegemc-quad-<k>`，判据同 `-jpege` 的用例；`jpegemc-quad-same` 判四份输出逐字节相同）、`jpegemc-state`（组前组后各读一次 `0xE08` `VIDEO_STATE`，判每核的 `Done` 增量等于本组交给它的作业数、`Fail`、`Timeout`、`Fault`、`Reset` 增量为 0）。找到的核少于 2 个时整组 `SKIP` 并写原因。这一组不进缺省组。
- `-jdump`：不访问 GPU。1920×1080 NV12 Q90 不分段与四段各一次、1280×720 不分段一次，用固定的假地址打印计划、头长与 CRC32、每段 `venc_jpeg_img` 的七个寄存器（`0x0C0`、`0x0C4`、`0x0F0`、`0x134`、`0x19C`、`0x1AC`、`0x1B4`）与 `venc_jpeg_emit` 的结果、条目数、地址条目数（`jdump-single`、`jdump-parts4`、`jdump-small`）；带 `-regs` 时每段在条数行之后逐条打印 `entry` 行；打印的值与寄存器库单测的写表期望逐项对照，判据是各步返回通过、每段 184 条。这一组不进缺省组。
- `-rc <配置>[,<配置>…]`（或 `-rc all`）：与 `-h264e` 或 `-h265e` 之一或两者同用，所选的编码不执行固定 QP 的段表，改为按码率配置各编一段 270 帧（1920×1080、30 帧/秒、GOP 60）。五种配置是 `cbr1`、`cbr2`、`cbr4`（1、2、4 Mbit/s 的 CBR）、`vbr2p3`（峰值受限 VBR，平均 2 Mbit/s、峰值 3 Mbit/s）与 `ldvbr2`（低延迟 VBR，峰值 2 Mbit/s、缓冲 100 ms）。每帧向码率控制要这一帧的帧 QP、宏块 QP 的上下限与目标位数，编码入参带这份决定，编完把读数交回码率控制；打印逐帧行与累计行，每种配置一项 `TEST rc_<h264|h265>_<配置>`。这一组只编、不存盘、不解码。没有编码节点时每份选中的配置一项 `SKIP` 并写原因。
- `-fault`：两项故意失败的作业。`fault_badaddr` 把四个码流地址指到一段 `0xE02` 核实没有映射的地址，两种受理方式都算通过——单元读到它出页错误、编码核复位，或者驱动在提交入口就拒收（原因码 12，`RKG_VID_REJ_IOVA_MAP`，没有页错误与复位；拒绝行被日志环冲掉时按 `VIDEO_STATE` 的 `EncReject` 加 1 且这一笔判失败来认）；`fault_hwtimeout` 把 `0x038` 写 1，期望看门狗到期、编码核复位（驱动在 DPC 里同步软复位或排复位工作项，两条路都认；这一格不受 reg032 下限影响）。每项之后重建设备与编码上下文，再编一帧 176×144 的 Baseline 帧并判通过。`-fault` 不在缺省组里。
- `-verify <目录>`：读 `-save` 写下的三份文件，用 MF 的软件模式与电脑上每一块硬件适配器各解一次，逐帧比 MD5 与三个 PSNR。开发板上只有软件模式；另加 `-hw` 时用本驱动的适配器（要先打开 H.264 开关）。
- `-dump`：不访问 GPU，用从 `0x20000000` 起的固定假地址打印每段每帧的配置、参数集与写表条数，H.264 的七段之后接着打 HEVC 的六段（另打印 `0x3B4` 与 `0x3B8` 两个语法寄存器）；`-dump -c <文件>` 把首段的 IDR 与第一个 P 帧的输入、写表与库的可写区段表写成 C 数组，供寄存器库的单测与内核单测逐字节核对（入库的两份数据头由构建脚本重新生成并比对）。
- `-rdump`：不访问 GPU，打印开 ROI 的四段（H.264 与 HEVC 的相对、绝对模式各一段，都是 1920×1080、IDR 与 P 两帧、帧 QP 30）：每段两块配置块的块图（`DUMPMAP`）、每帧的配置行（另带矩形与八个区的 QP 上下限）、写表（条数行与逐条 `entry` 行）与两块 ROI 配置块的字节（`DUMPMEM`，行形同解码探针）。ROI 的配置由编码寄存器库的 `venc_roi_build` 按 16×16 块图生成，图由每帧的矩形直接生成。这一组给对照台（[reg-oracle](../reg-oracle/README.md)）用：MPP 按同一组矩形生成的 VEPU580 配置与这里逐寄存器、逐字节比较。不进缺省组。
- 输出每项一行 `TEST <组>-<项> PASS|FAIL|SKIP`，末行 `RESULT pass=<n> fail=<n> exit=<n>`；每个 `FAIL` 行写哪一条不符与读数。

## 边界

- 写表的格式、magic 与条目编码归[视频提交格式](../../engine/submit-format/README.md)；哪些寄存器允许用户态写、拒绝原因码与日志原文归[作业校验](../../engine/validation/README.md)。
- 提交之后的入队、启动、中断与上报归[作业执行与完成](../../engine/jobs/README.md)；超时与单引擎复位归[超时与单引擎复位](../../engine/engine-reset/README.md)；页错误归[页错误](../../iommu/page-faults/README.md)。
- 编码节点的存在与建上下文被拒的原因归[视频节点与上下文](../../engine/nodes/README.md)。
- 寄存器偏移、字段与写表的取值归[编码寄存器库](../../encode/h264-regs/README.md)；探针只按库的接口填输入、核对出参。
- Escape 信封与 `0x801 GET_LOG` 的入出参归[内核日志](../../../kmd/diagnostics/kernel-log/README.md)与[诊断 Escape](../../../kmd/diagnostics/diag-escapes/README.md)；`0xE08`、`0xE0A` 的字段归[编码内核](../../encode/kernel/README.md)。
- 解码一侧归[解码探针](../vdecprobe/README.md)。

## 代码位置

| 内容 | 位置 |
|---|---|
| 参数解析、各组与分派 | `mesa/tests/vencprobe/vencprobe.c` 的 `main`、`VpRunSelfTest`、`VpRunReject`、`VpRunH264e`、`VpRunH265e`、`VpRunMcore`、`VpRunMcoreFault`、`VpRunRcH264`、`VpRunRcH265`、`VpRunFault`、`VpRunJpege`、`VpRunJpegemc`、`VpRunJdump`、`VpRunVerify`、`VpRunDump`、`VpRunRdump` |
| `-rdump` 一组（四段 ROI 的图、两块配置块、带 ROI 的写表、块图与配置块字节的打印） | `mesa/tests/vencprobe/vencprobe_roi.h`（由 `vencprobe.c` 在 `-dump` 一节之后包含，不单独编译） |
| HEVC 一组与 `-dump` 的 HEVC 段（每帧入口、判定、语法核对、两遍比对、`-save`） | `mesa/tests/vencprobe/vencprobe_h265.h`（由 `vencprobe.c` 包含，不单独编译） |
| 两核组（两台设备与连续提交、两段参照、两次交替运行、比对与按次运行的判定）与故障组（两次故障运行、另一个上下文的循环与判定、恢复运行） | `mesa/tests/vencprobe/vencprobe_mcore.h`（由 `vencprobe.c` 包含，不单独编译） |
| JPEG 各组的设备层（VEPU121 四个核的上下文与栅栏、提交与等待的两半）与 `-jpege`（用例的提交与判定）、`-jpegemc`（分段、拼接、四核同编与计数）、`-jdump`（写表的打印） | `mesa/tests/vencprobe/vencprobe_jpege_run.h`（由 `vencprobe.c` 包含，不单独编译） |
| 码率组（两种编码的 270 帧循环、每帧的码率决定与结果、累计行与判据行） | `mesa/tests/vencprobe/vencprobe_rc.h`（由 `vencprobe.c` 包含，不单独编译） |
| 三种源图样、PSNR、MD5、语法核对与期望值、段表与切拍、判据、码率配置表与四个判据、`.md5` 一行的写读、日志行的栅栏号、护栏页 | `mesa/tests/vencprobe/vencprobe_core.h` |
| `-dump -c` 生成的数据头（内核单测 `test/hosttest_core.c` 与本程序的单测包含） | `mesa/tests/vencprobe/vencprobe_dump_data.h` |
| MF 解码（软件模式与交入设备的硬件模式）、每帧裁剪与 MD5 | `mesa/tests/vencprobe/vencprobe_mf.h` |
| 适配器与节点（含单元 3 编码节点的按名查找与节点清单格式化）、设备与编码上下文、分配与驻留、提交与栅栏、三个 Escape | `mesa/tests/vencprobe/vencprobe_kmt.h` |
| 主机单测 | `mesa/tests/vencprobe/vencprobe_test.c` |
| 构建 | `mesa/tests/build-tests.ps1` 的程序表里 `vencprobe` 与 `vencprobe_test` 两项 |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 判据的来源、一帧的提交与结果读回、段表与三个判据、码率组的一帧与四个判据、MF 解码的三条做法、`-fault` 两项的机制、两核组的提交次序与判定、两核故障组的两次运行与复位期间的判定、`-verify` 的解码矩阵、`-save` 与 `-verify` 的对应、`-dump` 的固定假地址与 C 数组、`-rdump` 的 ROI 段（四段的配置、图与两层写表、两块配置块与两个假地址）、JPEG 各组的设备层与 `-jpege`、`-jpegemc` 的分段与拼接、四核同编与计数、`-jdump`、设计选择 |
| [reference.md](reference.md) | 输出各行的行形：`TEST`/`INFO`/`DUMP`/`RESULT`，各组的输出行，`-save` 的三份文件与 `.md5` 的行格式，`-dump -c` 的数组 |
| [testing.md](testing.md) | 构建与单测、电脑上的运行、开发板运行步骤、每个 `TEST` 名的含义与期望、判读表、验证记录 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->
