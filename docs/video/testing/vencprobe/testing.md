# 编码探针的测试

本文件写 vencprobe 的构建与单测、电脑上的运行、开发板运行步骤、每个 `TEST` 名的含义与期望的读数，以及判读表。判据的道理见 [design.md](design.md)，输出各行的格式见 [reference.md](reference.md)。

## 单元测试

`vencprobe_test` 是探针纯逻辑部分的主机单测：三种源图样、PSNR、MD5、语法核对、段表与各判据的换算（PSNR 下限、平均 QP、两遍比对的定位、帧间检查）、码率配置表、码率窗口与四个判据、`-fill` 的取值、两核组的计划与判定、序列状态的推进、两核故障组的四项判定与坏帧落核的判定、`-fault` 的 `fault_hwtimeout` 走哪条复位路的判定、JPEG 编码组的源图样写法、参照平面、下限表、标记与段尾核对、用例表、自测码流的数据头，以及单元 3 编码节点的按名查找与节点清单格式化，不调 `D3DKMT*`，电脑上不安装本驱动也能运行。它只编 x64，构建脚本编完立即运行一遍，失败即构建失败；输出存 `mesa\tests\out\x64\vencprobe_test.txt`。当前输出 `RESULT pass=257 fail=0 exit=0`。用例分以下各组：

| 用例 | 核什么 |
|---|---|
| `syntax-*`（24 项） | 用 `vdecprobe_gen.h` 生成的 I_PCM 码流与全跳过 P 帧（176×144 与 1920×1080）走语法核对：参数集字段与片头字段全部相符；故意改坏 SPS、PPS、片头各一字节时判出；空码流判"没有参数集" |
| `pattern-*`（7 项，图样 C 另见下文） | 图样 A 的取值按定义手算；图样 B 同一像素的确定性、逐帧水平平移 4 像素（亮度与色度各一项）、与图样 A 不同 |
| `psnr-*`（6 项） | 两个平面相同时记 99 dB；差值 16 与 255 的 PSNR；单像素差；混合差；两侧行距不同时按行距取 |
| `md5-*`（2 项） | RFC 1321 附录 A.5 的五段测试串；分块传入与一次传入的摘要相同 |
| `plan-*`（7 项）、`limits-*`（3 项） | 段表的七段次序、帧数、profile、图样、每帧的帧类型（`intra_352x288` 是 IDR、I、I、P）、`qp_176x144` 的三档 QP、`edge` 的两种尺寸与四帧都是 QP 30、1920×1080 的配置尺寸、容量不足时返回 0；图样 A 的 PSNR 下限三档，平均 QP 的换算（H.264 按宏块数，另两项按 32640 与 8160 两种块数，第 3 项多算一个块时平均 31.0、超出容差 0.5） |
| `piece-*`（3 项） | 按尺寸切拍：`edge` 切成帧 0～1 与帧 2～3 两拍，其余各段一拍，每帧恰好落在一拍里；起点越界时返回帧数 |
| `guard-*`（3 项） | 护栏页的核对：一页全为 `0xA5` 时判没有变；第一个、中间一个与最后一个字节变了时各报出该偏移；长度 0 时判没有变 |
| `expect-*`（10 项） | 语法期望的推导（含 `intra_352x288` 的 I 帧与其后的 P 帧：I 片、NAL 类型不是 5、没有 `idr_pic_id`、距 IDR 的帧数仍然逐帧加一）：Table A-1 的 level（含 A.3.1 f) 的宽高平方一条与超出最高档）手算十种尺寸；各段的 constraint 标志、熵编码、8×8 变换、片类型、距 IDR 的帧数、`idr_pic_id` 与 QP，`edge` 第二个 IDR 的 `idr_pic_id` 为 1 |
| `record-*`（8 项） | `.md5` 一行的写读往返（配置与读数相同）；文档里的行形可读；帧号不符、MD5 不足 32 个字符、帧类型不是 `IDR` 或 `P`、`md5` 字段名写错各判不成立；缓冲不够时写不出。开发板实测的 H.264 `main_352x288` 第 0 帧（板上没有解码器）按"没有板上解码结果"写出，整行与 HEVC 的记录同一格式，读回得到帧号 0、352×288、`IDR`、QP 30、76759 字节、没有板上解码结果；开发板实测的旧写法（`md5 ` 之后为空）读回为没有板上解码结果；带真实 MD5 的记录视为有解码结果 |
| `line-*`（1 项） | 从带 `[秒.微秒] 级别 ` 前缀的驱动日志行里按片段取行：多行里取第一条与最后一条本进程的拒绝行，中间夹着别的进程的拒绝行与完成行；别的 pid 与空串取不到 |
| `fail-rst-*`（8 项） | `fault_hwtimeout` 的复位路（`vencprobe_core.h` 的 `VpcFailRstScan`、`VpcFailRstSettled`、`VpcFailRstVerdict`）。开发板实测的同步软复位一路：这一帧 fence 2959、本进程 `pid 0000000000000E14`、`0x02C` = `0x00000100`，失败行之后没有复位行、复位计数 1 → 1，判同步软复位；失败行按驱动的格式串与这几个实测值拼成（开发板证据里没有留下这一行）。另核：编码核 1 的失败行与复位开始行同样认；栅栏号 2958、只是 2959 前缀的 295 与别的进程的失败行不算；复位开始行之后要等完成行，完成行（取开发板实测的页错误复位完成行原文）出现判复位工作项做完；复位失败行判失败；读不到计数、计数加一而没有复位行都判失败；空日志与 NULL 要再等 |
| `map-*`、`log-*`、`reject-format-want`（6 项） | 映射返回值的判定（`vencprobe_kmt.h` 的 `VpkMapState` 与 `VpkMapLine`）：开发板实测 `nt=0x00000103`、地址 `0x10200000`、`paging_fence` 7001 判为排队（成功、要等栅栏）；`nt` 为 0 且带地址判成功、不带地址判失败；`0xC000000D` 判失败，原因行写出返回码、页数与地址范围。本步的日志跨两块时（`VpkLogAppend`）只丢整行：第一块是 64 KiB 的开发板实测分页栅栏行、第二块是开发板实测的长度拒绝行，容量取"接第二块放不下、丢掉本步之前那一行之后放得下"，结果两块都留下且最后一行是期望行（`log-second-chunk`）；汇总里丢掉最早那一整行时原因写出丢掉的字节数（`log-minimal-drop`，38 字节）。`reject-format-want` 核内核现行的格式拒绝行（开发板实测 `format 0 != 0x100 / 0x101`）含期望片段与本进程号 |
| `real-*`（4 项） | 真实输入：编码库写出的 21 字节参数集（`vencprobe_dump_data.h` 的 `k_venc_dump_spspps`）单独解析成立；接上按解析出的字段写的 IDR 片头，与 `VpcSyntaxExpect` 推导的期望全部相符；数据头的配置与段表第一段相同，库选的 level 与按 Table A-1 推导的相同，P 帧提交时的序列状态与推导的相同 |
| `h265-plan-*`（3 项）、`h265-geometry`（1 项） | HEVC 段表的六段次序、尺寸、QP、图样、帧数与每帧的帧类型（第 0 帧 `IDR`、其余 `P`；`hevc_intra_352x288` 是 IDR、I、I、P）、容量不足返回 0；五个尺寸的编码宽高、两个裁剪窗偏移、CTU 数（与参考脚本 `vencprobe2_ref.py` 第 1 节逐值相同）与编码尺寸里的 8×8 块数（396、14400、32400、32400、147456），另核按一帧填期望时的几何六项 |
| `h265-params-*`（7 项） | 编码库对六个尺寸各写一次的 VPS、SPS 与 PPS（`venc_h265_write_headers`，level 下限给 0）走同一份核对：首个 NAL 是 VPS、SPS 与 PPS 在其次、三份参数集共 3 个 NAL 没有片；SPS 的 profile、色度格式、位深、编码宽高、裁剪窗、可见宽高、POC 位数 12 与三件约定（短期参考集 0、TMVP 0、去块覆盖 0）；4096×2304 的 `general_level_idc` 是 180 |
| `intra-*`（6 项） | 非 IDR 帧内帧的片头核对：编码库为 352×288 写出的参数集（H.264 Main、HEVC Main）接手写的片头。H.264：`nal_unit_type` 1、`slice_type` 7、`frame_num` 1、POC 低位 2、`adaptive_ref_pic_marking_mode_flag` 0 的片头全部相符，片头之后的 `cabac_alignment_one_bit` 成立；在 `frame_num` 之后多写 `ue(65535)` 的 `idr_pic_id`、或把参考标记按 IDR 写两位，核对都不通过。HEVC：IDR、CRA（POC 1、`no_output_of_prior_pics_flag` 0、空的短期参考集）、参考 CRA 的 P 三帧全部相符，片头末尾的 `byte_alignment()` 成立；CRA 的片头按 IDR 写（省去 POC 与参考集）、或省去 `no_output_of_prior_pics_flag`，核对都不通过。两种错误是硬件若按片类型而不按 NAL 类型写片头时会出现的写法 |
| `h265-vectors-*`（3 项） | `vdecprobe_hevc_vectors.h` 的两段 8 位向量（`Params` 加全部帧的 `Data`）走第一层核对：几何、位深、色度格式、POC 位数、逐帧片类型与 POC 低位全部相符，片数与帧数相等；三件约定与片 QP 在期望里写"不核" |
| `h265-rps-expected-zero`、`h265-no-vps`、`h265-slice-type`、`h265-truncated-sps`（4 项） | 四处故意不符：期望短期参考集个数 0 而 SPS 里是 1（判出字段名与两个取值，帧号不属于某一帧）；去掉参数集开头的 VPS（判出第一个 NAL 的类型是 33 而不是 32）；期望第 1 帧是 I 片而码流里是 P 片（判出帧号 1 与片类型）；SPS 截掉后一半（判出解析失败的位置 `sps` 与解析器的字段名与取值） |
| `h265-slice-qp`、`h265-slice-qp-mismatch`（2 项） | 真实输入：库对 176×144 写出的参数集接上按本库片头写法手写的 IDR 的 I 片与 P 片，片 QP 按 `SliceQpY = 26 + init_qp_minus26 + slice_qp_delta` 核（偏移 0 得 26、偏移 4 得 30）；把 P 片的期望改成 31 时判出该帧与两个取值 |
| `rc-*`（29 项） | 码率配置表（五个名字、模式、目标、峰值、缓冲与容量不足）；`-rc` 的取值解析（单项、`all`、两个名字的列表、空串与结尾的逗号、不认识的项写名字）；一段 270 帧的段表（每 60 帧一个 IDR、共 5 个，其余 P，1920×1080，窗口 90 帧）；序列 A（I 帧 200,000 位加 59 个 P 帧各 30,000 位共 1,970,000 位；`kbps` 985.0、`err` −1.5%、判据通过）；CBR 的四个边界（2,200,000 与 1,800,000 通过、2,200,001 与 1,799,999 失败，`err` 四个值）；峰值受限 VBR 的边界（6,000,000 通过、6,000,001 失败）；平均 QP 的两组八个边界（块数 32640 与 8160）；低延迟的单帧上限（200,000 与截后 187,500，一帧 200,001 失败并写帧号）；低延迟的加量（第 5 帧 210,000 位、第 6 帧 QP 30 失败、31 通过）；顶到上下限的计数（3 帧等于下限、1 帧等于上限）；累计行整行逐字比；`kbps` 的取整（1,999,999 位得 1000.0）。期望值取自参考脚本 `vencprobe2_ref.py` 第 2、3 节（脚本的序列是 60 帧，短于一个窗口，CBR 按整段判） |
| `h265-avg-qp-blocks`、`rc-qp-board`（2 项） | 真实输入：开发板 `hevc_176x144`（QP 26）与 `hevc_1280x720`（QP 30）的 QP 和按编码尺寸里的块数（396、14400）换算得设定值、判通过，按 CTU 数 × 64（576）换算判不通过；开发板实测 `rc_h265_cbr2` 第 50 帧的 QP 和 324000 按 32400 块在 10..51 的界内（取到等号），323999 越界 |
| `psnr-floor-*`（3 项） | 图样 B 的下限 QP 26 为 32.67、QP 30 为 28.65（相差不超过 0.005）；开发板实测的三个 IDR（HEVC `hevc_1280x720` 的 Y 30.88、U 31.30、V 31.31，H.264 `main_352x288` 的 Y 31.74、`high_1280x720` 的 Y 35.68）都不低于下限；图样 A 的 33、26、18 dB 不变，图样 C 与图样 A 同档 |
| `pattern-c-*`（3 项） | 图样 C：同一帧两次生成相同；第 0 帧与第 1 帧同一行的噪声项不同的像素占多数；隔行隔列取像素核亮度 = 图样 A + 噪声（限在 0～255）、噪声在 −4～+4，色度与图样 A 逐字节相同 |
| `rc-window-frames`、`rc-cbr-window-*`、`rc-peak-270`（4 项） | 窗口帧数：30/1、30000/1001、25/1 为 90、89、75；270 帧、`cbr1`，前 180 帧偏离目标两倍，最后 90 帧 2,700,000 位时误差 −10.0%、通过（取到等号），窗口一行整行逐字比；2,699,999 位时失败并指向第 180 帧；峰值受限 VBR 的 270 帧上限是峰值的 9 倍 |
| `pass-diff-*`（2 项） | 两遍比对：开发板 `hevc_176x144` 两遍的前两帧（221 与 221 字节、112 与 99 字节），第 1 帧第 0 字节相同、第 1 字节起不同，失败行写出帧 1、112 与 99、偏移 1 与两遍的总字节数；两遍相同时没有不同之处 |
| `inter-*`（3 项） | 帧间检查：开发板实测 H.264 `high_1280x720`（IDR 817531、P 7245）通过；HEVC `hevc_1280x720`（IDR 672251、P 294735）失败，失败行写出帧 1、两者字节数与 43.8%；IDR 1000、P 100 取到等号通过，P 101 失败 |
| `fill-parse`（1 项） | `-fill` 的取值：`00`、`ff` 解析为 0x00、0xFF；`1ff`、`zz` 与空串不成立（用法错的一行由 `vencprobe` 写，见"电脑上的运行"） |
| `mcore-*`、`mc-dispatch-*`（22 项） | 两核组的纯逻辑，期望值取自参考脚本 `mcore_probe_ref.py` 第 2、3、4b 节：两个编码上下文各连续提交时 `high_1280x720` 与 `high_1920x1080` 各 10 帧在两核上各启动 10 次，次序 AB 时 A 全在编码核 0、B 全在编码核 1，次序 BA 反过来，10 轮都是两个上下文；`VIDEO_STATE` 第 6 版的字段偏移（探针读的十六个字段）与 392 字节的长度；前置判定的四例（开发板实测的第 4 版读数 168 字节、版本 4、`EncNode` 0 判 `SKIP` 并写版本 4；版本 5 的 264 字节判 `SKIP`；`Ve1Node` 0 判 `SKIP` 并写 `VideoEnc1` 不是 1 或编码核 1 没有起来；`Ve1Node` 3 = `EncNode` 3 判可以运行）；按次运行的三项判定四例（正常、全在编码核 0、编码核 1 报错、编码核 0 复位）与原因原文，以及计数回绕（`EncStart` 从 0xFFFFFFFB 到 5 增量 10）；码流比对的三例（相同、第 37 字节不同报偏移 37 与两边的字节、一段多 1 字节报两段长度）；序列状态的推进五例（`seq_ref.py`：全 0 起一个 IDR 得 (1,2,1,1,1)；IDR 之后一帧 P 得 (2,4,1,0,1)；`frame_num` 15 与 POC 30 在两个上限 16、32 下的 P 帧回绕到 (0,0,1,1,1)；第二个 IDR 把 `idr_pic_id` 换回 0 得 (1,2,0,0,1)；一段 10 帧（第 0 帧 IDR、其余 P）从全 0 起逐帧推进，第 9 帧之前 (9,18,1,1,1)、之后 (10,20,1,0,1)）；`dispatch` 的三条判定五例（开发板实测的运行 1 `EncStart` +16、`Ve1Start` +4、提交 20、成对 +12 通过，运行 2 +13、+7 通过；合 19 而提交 20 时失败并写 `sum 19` 与 `20 job(s)`；编码核 1 一个都没启动时失败并写第二条；两个核各 +10、成对 +0 时失败并写第三条） |
| `mcf-*`（31 项） | 两核故障组的纯逻辑，分六组。驱动日志行首时刻的解析 3 项：开发板实测的两次复位两行各得 5119071232 与 5119194376、5121887085 与 5122001374（差 123144 与 114289 µs），秒里有字母、没有方括号、微秒不足六位三种行回 0。一次故障运行的四项判定 15 项：核 0 的基线四项都通过；开发板实测的整个故障一步（`fault` 0 → 1、`reset` 0 → 2、`fail` 0 → 3）下只有 `isolation` 失败、原因 `core 0 reset delta 2, want 1`；核 1 的四项都通过；故障落错核时第一处原因 `core 1 fault delta 0, want 1`；另一个核的复位行 1 条时 `isolation` 失败；`EncReset` 从 0xFFFFFFFF 到 0 的增量 1；坏帧判为完成时 `bad` 失败并写判定值；某一遍与参照不同时 `other` 失败并写偏移；另一个上下文被置为出错时 `other` 失败；另一路的第 0 帧提交就失败时 `other` 失败并写那一帧的原因、不写成"一帧都没编"；没有帧落在复位期间时 `overlap` 失败并写三个数；复位 3000 µs 短于最短一帧 9000 µs 时 `overlap` 跳过；复位完成行缺失时 `overlap` 失败并写缺哪一行；坏帧的栅栏未到时 `bad` 的原因写 `the completion fence did not arrive within 5000 ms`；取不到坏帧的结果时用那一处的原文、不写成栅栏超时。坏帧落核 3 项：核 0 的页错误 +1、预期核 1 时判落错并给出核 0，核 1 +1、预期核 1 时判落对，两个核都 +1 时判不出落核。恢复运行 3 项：某一帧失败时原因用那一帧的原文；前一次读数失败写 `Escape 0xE08 VIDEO_STATE could not be read before this run` 与返回码；后一次读数失败指出是运行后并写状态，两次都成功时通过。项名 1 项：故障组的十一项名字各不相同（`mcorefault-ref`、`mcorefault-venc0-*`…`mcorefault-venc1-recovery`），越界返回空串。故障运行的日志窗口 6 项：本步 3 KB 的日志找得到开发板实测的页错误行与复位开始行，同一行按 pid 只计一次；整次运行的汇总满 2 MiB 丢过行时同一份本步日志仍找得到；本步 2.5 MB 时只留末尾，留下与丢掉的和等于读到的总量、期望行在末尾 10 KB 内；日志环在本步之内覆盖读位置时 `bad` 与 `overlap` 改记 `SKIP`，原记 `SKIP` 的不被改写；本步只有别的 pid 的页错误行时找不到、`bad` 记 `FAIL`；复位完成行在等待期间才写出，读到之后 `bad` 改判通过 |
| `jpege-*`（32 项） | JPEG 编码组纯逻辑（`vencprobe_jpege.h`），期望值取自参考脚本 `jpege_task_ref.py` 第 7、9 节（末行 `SELFCHECK OK`）：图样 A 第 0 帧的 Y(0,0) 32、Y(639,479) 240、Y(40,100) 235（平坦区）与色度 96、160；图样 B 的 Y(0..3,0) 90、169、252、79、Y(7,5) 149 与色度 Cb 145、98、Cr 240、3；NV12 16×16（行距 256）第 0 行 32、42、53、64 与 `Plane1Offset` 起 96、160、96、160；I420 16×16 的 Cb 平面在 4096、Cr 平面在 5120、各 8 行、行距 128；YUY2 与 UYVY 16×16 第 0 行的字节次序（`32 96 42 160` 与 `96 32 160 42`）；BGRA 与 RGBA 16×16 像素 (0,0) 与 (15,15) 的写入字节，按 B、G、R、A 的次序 BGRA 为 0、20、77、255 与 183、228、255、255，RGBA 为 77、20、0、255 与 255、228、183、255；BGRA 的亮度参照 35、231 与交换 R、B 的 21、218；图样 B 像素 (0,0) 的 RGB 写入值 247、4、120 与亮度参照 90；NV12 1916×1076 的填充：每行第 1916～1919 列等于第 1915 列（第 0 行 192）、第 1076～1087 行等于第 1075 行（Y(1915,1075) 240、Y(0,1075) 80）；3×2 平面的顺时针（`4 1 / 5 2 / 6 3`）与逆时针（`3 6 / 2 5 / 1 4`）旋转；PSNR 下限（图样 A 任一组合任一平面 45.0、RGB 亮度 44.0，图样 B 1280×720 Q90 为 35.4、32.8、32.8、96×32 Q50 为 22.1，RGB 的图样 B 640×480 Q90 亮度 34.4，色度不判返回负数，800×600 Q90 与 Q 75 返回负数）；标记核对的八例（最小合法流合格且 16×16、Rst 0、Dri 0；加 DRI 4 与数据里的 RST0、RST1 记 Rst 2、Dri 4；数据里先出现 RST1 判出，原因写期望的 RST0、found RST1 与偏移 53；缺 EOI；EOI 后多 `00 00` 写"2 byte(s) after EOI"；数据里的 `FF C4` 写标记与偏移 53；EOI 前一个 `FF` 填充记 Fill 1；SOF0 采样 `11 11 11` 判出）；段尾核对的七例（非末段 k 0 以 `FF D0` 结尾通过、以 `FF D1` 结尾判出、`FF D0` 后多 2 字节写"2 byte(s) after RST0"；末段按"末段 EOI 由硬件写"期望 EOI 时以 `FF D9` 结尾通过、以 `AE CF` 结尾写"hardware did not write EOI"、`FF D9` 后多 3 字节写"3 byte(s) after EOI"；不期望 EOI 时以 `AE CF` 结尾通过）；用例表 98 个（第 0、5、95、96、97 个分别是 `jpege-A-640x480-nv12-q50`、`jpege-A-640x480-rgba-q50`、`jpege-B-96x32-rgba-q90`、`jpege-A-640x480-nv12-q90-rot90`、`jpege-A-640x480-nv12-q90-rot270`）与输入布局（BGRA 1916×1076 行距 7680、总 8355840 字节；I420 640×480 偏移 368640、460800、总 552960 字节；NV12 640×480 偏移 368640、总 552960 字节）；640×480 NV12 的顺时针与逆时针旋转（顺 90° 的 (479,0) 为 32、(0,639) 为 240，逆 90° 反过来，两向互转的 PSNR 低于 15 dB，`0x19C` 与 SOF0 的尺寸不变）；PSNR 判定在下限不过时仍填满三个下限（开发板实测的失败读数 Y 16.12、Cb 14.03、Cr 14.85 配图样 A 640×480 Q90，三档都是 45.0；RGB 亮度一支是 44.0、色度返回负数；图样 B 800×600 Q90 记无下限）；开发板实测的完成结果带 `status` 0x00001421（缓冲满）时 `venc_jpeg_result` 判 `result.status` 并写子码 0x20、字节数 0 |
| `jpege-selfdata`、`jpege-selfstream`（2 项） | `-selftest` 两项 JPEG 的自测码流（`vencprobe_jpege_data.h`，由 `vencprobe_jpege_gen.py` 生成，期望值取自参考脚本 `jpege_task_ref.py` 第 8 节）：六个数组的长度与 CRC32 等于常量（single 的头 624 字节与熵编码段 507 字节，parts3 的头 616 字节与三段熵编码段 4706、4863、1868 字节）；头接各段熵编码段、末尾补 EOI 之后经 `VpjMarkers` 合格（宽高 136×72；single 记 Rst 0、Dri 0、App0 1，parts3 记 Rst 2、Dri 18、App0 0）；parts3 第 0、1 段以 `FF D0`、`FF D1` 结尾（`VpjPartTail`，非末段） |
| `kmt-node-*`（5 项） | 单元 3 编码节点的按名查找与原因串格式化（`vencprobe_kmt.h` 的 `VpkUnit3NodePick`、`VpkNodeListFormat`）：开发板实测仅开启 JPEG 编码时的 6 个节点（节点 0 `3D` `"Mali-G610 CSF"`、节点 1 `VIDEO_DECODE` `"VDPU381"`、节点 2～5 `VIDEO_ENCODE` `"VEPU121-0"`～`"VEPU121-3"`）查找返回未找到，原因串含全部 6 个节点的序号、引擎类型与名字及 `no node is named VEPU580`（另核节点 2～5 皆为 `VIDEO_ENCODE` `"VDPU381"` 的开发板实测输入，同样返回未找到）；含 `"VEPU580"` 的两组节点序（节点 2 为 `"VEPU580"`、节点 3～6 为 `"VEPU121-0"`～`"VEPU121-3"`，以及 `"VEPU580"` 排在 `"VEPU121-0"`～`"VEPU121-3"` 之后的节点 6）均准确返回 `"VEPU580"` 所在的节点序号；0 个节点与空指针返回未找到并写明无节点回答 `KMTQAITYPE_NODEMETADATA`；名字为 `"VEPU580"` 但引擎类型为 `VIDEO_DECODE`、SDK 未定类别 `OTHER`（0）或枚举上界值 `10`（`?`）时返回未找到并写出节点序号、实报类型与期望的 `VIDEO_ENCODE`；小缓冲格式化截断在 `Cap - 1` 字节并以 NUL 结尾 |

`vencprobe` 把 `-Src` 树 `src\rockchip\venc\` 下除 `*_test.c` 之外的 `.c`（寄存器库）编进同一个程序，该目录与仓库里的 `driver\` 一起加入包含路径。`vencprobe_test` 也要库写出的参数集，因此同样编进这组源文件（只用到写参数集的入口）。构建命令：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vencprobe,vencprobe_test -Src <mesa 源码树>
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vencprobe -Src <mesa 源码树>
```

末行 `BUILD-TESTS PASS arch=<arch> programs=<n> warnings=0 machine=<ARCH>`；产物在 `mesa\tests\out\x64\vencprobe.exe`、`vencprobe_test.exe` 与 `mesa\tests\out\arm64\vencprobe.exe`。

## 电脑上的运行

- `mesa\tests\out\x64\vencprobe.exe -selftest`：不访问编码节点，末行 `RESULT pass=14 fail=0 exit=0`（四段 H.264 与两段 8 位 HEVC 向量乘本机的四块硬件适配器各一项，末尾两项 JPEG）。每段每帧一行 `INFO`，带解码器解出的 CRC32 与向量里的值。系统没有 H.264 解码器时四段各记 `SKIP`；一块支持 HEVC Main/NV12 的适配器都没有时 HEVC 部分一行 `TEST selftest_hevc SKIP`。两项 JPEG `jpege-self-single` 与 `jpege-self-parts3` 只用系统解码器，不依赖 MF，判据见"每一项的含义"。
- `mesa\tests\out\x64\vencprobe.exe -dump`：退出码 0，末行 `RESULT pass=121 fail=0 exit=0`（H.264 七段 74 帧与 HEVC 六段 46 帧各一项，加汇总一项），汇总行 `INFO  dump: 7 segment(s), 74 frame(s), 99234 write-table entries and 962 address entries in total; hevc 6 segment(s), 46 frame(s), 65274 write-table entries and 690 address entries`。H.264 每帧的写表条数是可写区段的 1341 条、地址条数每帧 13 条（IDR 与 P 相同）；HEVC 每帧 1419 条。这一组的输出与设备无关，可以逐字节比较。
- `mesa\tests\out\x64\vencprobe.exe -rdump`：不访问 GPU，退出码 0，末行 `RESULT pass=8 fail=0 exit=0`（四段各两帧，每帧一项），共 26,390 行。四段的块图各两行，两块的大小是 65,280 与 16,320（H.264）以及 32,640 与 130,560（HEVC）；每帧的写表条数 H.264 1,341、HEVC 1,419，地址条数 15 与 17；帧 0（相对段）的写表里 `0x2C8` `0x19000000`、`0x2CC` `0x19020000`（两条带地址标志）、`0x300` `0x00001E16`（bit1 置起、帧 QP 30）、`0x390` `0x00000001`、`0x1030` 与 `0x1038` `0x0ACCACCA`、`0x1034` `0x332B32B3`、`0x103C` `0x40000033`（八个区都是 10 与 51，`qpmap_mode` 1），两张表的 CRC32 是 `0xBAF6414B`（`roi_base`）与 `0x084C7FE5`（`roi_qp`）。这一组的输出与设备无关，可以逐字节比较；`-rdump -regs` 不带 `-dump` 或 `-jdump` 时按用法错退出（`vencprobe: -regs is only valid together with -dump or -jdump`，末行 `RESULT pass=0 fail=0 exit=64`）。
- `mesa\tests\out\x64\vencprobe.exe -h265e`：电脑上没有编码节点，整组 26 项各一行 `SKIP`，原因 `none of the 5 adapter(s) answers the QKGR identity block (the driver is not installed or not running)`，末行 `RESULT pass=0 fail=0 exit=0`（跳过不是失败）。`-h265e -save <目录>` 同样整组 `SKIP` 且不写文件。
- `mesa\tests\out\x64\vencprobe.exe -h264e -rc all` 与 `-h265e -rc cbr1`：电脑上没有编码节点，每份选中的配置一行 `SKIP`（前者五项、后者一项），原因同上一行，末行 `RESULT pass=0 fail=0 exit=0`。
- `mesa\tests\out\x64\vencprobe.exe -mcore`：电脑上没有编码节点，整组不可用，两段参照与两次运行的各项（每路上下文 10 帧、两段 `match`、三项）共 52 项各一行 `SKIP`，原因 `none of the 5 adapter(s) answers the QKGR identity block (the driver is not installed or not running)`，末行 `RESULT pass=0 fail=0 exit=0`（跳过不是失败）。
- `mesa\tests\out\x64\vencprobe.exe -mcorefault`：电脑上没有编码节点，整组不可用，参照与两次运行的五项共 11 项各一行 `SKIP` 带同一原因，末行 `RESULT pass=0 fail=0 exit=0`（跳过不是失败）。
- `mesa\tests\out\x64\vencprobe.exe -jpege`：电脑上没有本驱动适配器，整组 101 项各一行 `SKIP`（98 个用例加 `jpege-repeat`、`jpege-bufful`、`jpege-log`），原因同上一行，末行 `RESULT pass=0 fail=0 exit=0`。`-jpege -save <目录>` 同样整组 `SKIP` 且不写文件。
- `mesa\tests\out\x64\vencprobe.exe -jpegemc`：电脑上没有本驱动适配器，整组 6 项各一行 `SKIP`（三张大图加 `jpegemc-1080p-single`、`jpegemc-quad-same`、`jpegemc-state`；没有 quad-<k> 项，核数为 0），原因同上一行，末行 `RESULT pass=0 fail=0 exit=0`。`-jpegemc -save <目录>` 同样整组 `SKIP` 且不写文件。
- `mesa\tests\out\x64\vencprobe.exe -jdump`：不访问 GPU，电脑与开发板同输出。三项 `jdump-single`、`jdump-parts4`、`jdump-small` `PASS`，末行 `RESULT pass=3 fail=0 exit=0`；打印的值与寄存器库单测的写表期望逐项对照（见 [reference.md](reference.md) 第 16 节）：头长 624、632 与 624，CRC32 `0x449F6981`、`0x433A5F1A` 与 `0xB2945DB6`，不分段的 `0x19C` `0x04407860`、`0x0F0` `0x00000008`，四段每段 184 条、`0x0C0` 依次 `0x10000000`、`0x10088000`、`0x10110000`、`0x10198000`、`0x1AC` 依次 `0x0100FFD0`、`0x0100FFD1`、`0x0100FFD2`、`0x0000FFD3`、`0x1B4` 依次 `0x00011400`、`0x00011400`、`0x00011400`、`0x00001400`，1280×720 的 `0x19C` `0x02D05060`、`0x0F0` `0x00000000`、`0x1AC` `0x0000FFD0`、`0x1B4` `0x00001400`，每段的地址条目 3 条（亮度、色度与输出）。带 `-regs` 时每段另写一行条数行与 184 行 `entry`，六个作业合计 1,104 行，末行同为 `RESULT pass=3 fail=0 exit=0`。
- `mesa\tests\out\x64\vencprobe.exe -rc cbr3`：写一行 `vencprobe: -rc cbr3: unknown configuration "cbr3" (the names are cbr1, cbr2, cbr4, vbr2p3, ldvbr2, or all)`，打印用法，末行 `RESULT pass=0 fail=0 exit=64`。`-rc all -save <目录>` 写一行 `vencprobe: -rc and -save cannot be used together: the rate-control group encodes without saving`，同样按用法退出（这一条先于 `-save` 的检查组，因此不会先报 `-save needs -h264e or -h265e`）；`-rc` 不带 `-h264e` 或 `-h265e` 时写 `vencprobe: -rc needs -h264e or -h265e`。
- `mesa\tests\out\x64\vencprobe.exe -h265e -fill 1ff`（或 `zz`）：写一行 `vencprobe: -fill 1ff: not a byte in hexadecimal (00..ff, without 0x)`，打印用法，末行 `RESULT pass=0 fail=0 exit=64`。`-h264e -fill 00` 与 `-h265e -rc all -fill ff` 写 `vencprobe: -fill needs -h265e without -rc (it fills the buffers of the fixed-QP HEVC segments)`，同样按用法退出。
- `mesa\tests\out\x64\vencprobe.exe -dump -c <文件>`：同上，并写出 [reference.md](reference.md) 第 8 节所列的数组；连续两次运行的内容相同，改动前后也相同（删掉的两次清零只覆盖不被读的字段）。
- 不带开关时缺省组是 `-reject -h264e`：电脑上没有本驱动适配器时各组整组 `SKIP` 并写原因 `none of the <n> adapter(s) answers the QKGR identity block (the driver is not installed or not running)`，末行 `RESULT pass=0 fail=0 exit=0`（跳过不是失败）。
- `mesa\tests\out\x64\vencprobe.exe -save <目录>`：缺省组里有 `-h264e`，因此不按用法报错，按缺省组运行（电脑上整组 `SKIP`）。`-save` 与不给编码组的组合（例如 `-dump -save <目录>`）写一行 `vencprobe: -save needs -h264e, -h265e, -jpege or -jpegemc`，打印用法，末行 `RESULT pass=0 fail=0 exit=64`。
- `mesa\tests\out\x64\vencprobe.exe -fault`：同上，单元 3 的两项与单元 6 的 `fault-u6-badaddr`、`fault-u6-state` 各一行 `SKIP` 带同一原因（没有 VEPU121 节点，没有 after 项），退出码 0。
- `mesa\tests\out\x64\vencprobe.exe -verify <不存在的目录>`：写一行 `vencprobe: -verify <目录>: not an existing directory (run -h264e -save <dir> first)`，打印用法，末行 `RESULT pass=0 fail=0 exit=64`。目录参数按带值参数消费，不报成未知开关。
- `mesa\tests\out\x64\vencprobe.exe -verify <目录>`：目录由 `-h264e -save` 写下时，`verify-mf`、各段的 `-sw`、每块硬件适配器的 `-hw<n>` 与 `verify-hw-decoders` 都应当 `PASS`。电脑上的解码矩阵没有本驱动：本机枚举到四块硬件适配器（RTX 4070 SUPER 三实例与 UHD 770，各带不同的 LUID，逐块解码并逐块比对），本驱动的适配器只在 `-hw` 时用。目录缺段时缺的那一段记 `FAIL` 并写打不开的路径。目录里没有 `.265` 时 HEVC 部分写一行 `INFO` 不判；有 `.265` 的段按每块硬件适配器的 D3D11 HEVC 解码器判。H.264 记录里没有板上解码结果的帧（开发板没有 MF 的 H.264 解码器时）按 PSNR 下限判，软件与各硬件解码的 MD5 写对照行。

## 开发板测试

前提：`VideoEnable` = 1、`VideoEnc` = 1（编码核上电链完成、窗口已映射、节点表里有编码节点），`HwSch` 为 0，`gpudiag state` 有 `video_jobs_enc` 一行；以管理员运行（`0x801` 与 `0xE02` 是管理级码）。程序建一块 64 KiB 的分配当命令缓冲（映射并锁住），编码核不读它；每段的七块分配在建上下文之后映射到 4 GiB 以下、驻留，并用 `0xE02` 核实第一页与护栏页。

| 步骤 | 命令 | 判据 |
|---|---|---|
| 1 | `vencprobe-arm64.exe -reject -h264e -save <证据目录>` | 16 项 `reject_*`、4 项 `enc_result_*`、`kmt_block`（单元 3 共 21 项）、单元 6 的 21 项 `reject-u6-*`（第一个核的 20 条规则加 `reject-u6-valid`；组末 `INFO` 行的该核 `Reject` 增量 20、`Start` 增量 1）与七段的四项各 `PASS`（`reject_short_priv` 在系统按长度拒绝时记 `SKIP`，见下文；没有 VEPU121 节点时 `reject-u6-*` 各一行 `SKIP`）；每段每帧的语法核对、解码帧数与 PSNR、平均 QP、两遍逐字节相同都过；图样 B 两段的 `h264e-<段名>-inter` `PASS`；末行 `RESULT … fail=0 exit=0`。同时核实系统受理 16,408 字节的提交私有数据。开发板没有 MF 的 H.264 解码器时 `-decode` 与漂移一项记 `SKIP`，`.md5` 按"没有板上解码结果"写，第 4 步按 PSNR 下限复核 |
| 2 | `vencprobe-x64.exe -h264e -save <证据目录>` | 同第 1 步；码流与 arm64 的逐字节相同 |
| 3 | `vencprobe-arm64.exe -fault`（单元 6 的坏帧第一次让一个 JPEG 核页错误并复位，需要有人在场） | 单元 3 的两项`PASS`：`fault_badaddr` 的坏地址被安全拒掉，两种受理方式都算——单元页错误（带本进程号的 `video: venc page fault group … write …` 与 `video: venc engine reset (page fault) done: …`），或提交入口拒收（`W vdec: submit … refused: … iova … has no mapping …`，原因码 12，没有页错误与复位）；`fault_hwtimeout` 的判定是超时、`0x02C` 有 bit8，有 `video: venc engine reset (timeout) done: …`；两项之后都重建设备与上下文并编过一帧 176×144。单元 6 的各项 `PASS`：`fault-u6-badaddr` 的坏帧落在第二个核（一个核时用它），该核有页错误行（`video: jpe<段号> job … hit an IOMMU fault (` 或看门狗收尾行）与 `video: jpe<段号> engine reset (...) done: …`，或者由提交入口拒收（拒绝行或无页错误行时该核 `Reject` 加 1、这一笔判失败）；每个找到的核一项 `fault-u6-after-<k>` 全步通过；`fault-u6-state` 的肇事核按受理方式为 `Fault`/`Reset` 各 1，或 `Fault`/`Reset` 为 0、`Reject` 为 1；其它核的 `Fail`/`Fault`/`Reset`/`Reject` 为 0 |
| 4 | `mesa\tests\out\x64\vencprobe.exe -verify <复制回来的证据目录>` | 每段每帧电脑软件解码与四块硬件适配器解码的 MD5、PSNR 与板上记下的相同（记录里没有板上解码结果的帧：PSNR 不低于 `VpcPsnrFloor` 的下限）；硬件解码的输出纹理都带 `D3D11_BIND_DECODER`，`verify-hw-decoders` `PASS` |
| 5 | 可选：打开 H.264 开关后 `vencprobe-arm64.exe -verify <证据目录> -hw` | 本驱动的适配器解同一份码流，`verify-hw` 与各段的 `-hw<n>` `PASS` |
| 6 | `vencprobe-arm64.exe -h265e -save <证据目录>` | 六段每段的 `h265e_<段名>`、`-syntax`、`-qp`、`-determinism`（`hevc_4096x2304` 另 `h265e_level6`，`hevc_1280x720` 另 `-inter`）全为 `PASS`，末行 `RESULT … fail=0 exit=0`；两遍不同时失败行写出第一处不同的帧、两遍的字节数与帧内偏移；证据目录拷回电脑后的 `-verify` 见 `-verify` 一节 |
| 7 | `vencprobe-arm64.exe -h264e -rc all` 与 `vencprobe-arm64.exe -h265e -rc all` | 每一种配置一项 `rc_<h264\|h265>_<配置>`（两组合计十项）全为 `PASS`：CBR 三种最后一个码率窗口（第 180～269 帧）的误差在 ±10% 之内（`\|实际 − 目标\| × 10 ≤ 目标`），`vbr2p3` 整段的位数不超过 `峰值 × 帧数 / 帧率`（270 帧时 27,000,000 位），`ldvbr2` 的每帧目标位数不超过 200,000 且实际位数超过它的帧之后一帧的 QP 更高，五种配置每帧的 `QpSum` 都在 `[QpMin × 块数, QpMax × 块数]` 之内（H.264 8160 块、HEVC 编码尺寸里的 32400 个 8×8 块）；CBR 的帧 QP 不顶到下限；逐帧行、累计行与窗口行的读数写进报告，`at_qpmin` 与 `at_qpmax` 只记录；内核日志没有 `timed out` 与页错误；末行 `RESULT … fail=0 exit=0`。这两条命令不执行固定 QP 的段表，第 1、6 步另做 |
| 8 | 诊断，第 6 步两遍不同时做：`vencprobe-arm64.exe -h265e -fill 00` 与 `vencprobe-arm64.exe -h265e -fill ff` 各一次 | 启动行写 `group -h265e fill 0x00` 与 `fill 0xFF`；比较两次各段的逐帧字节数（`INFO  h265e <段名> frame <n>` 行）：两次相同说明硬件只读本序列写过的缓冲区域，不同说明它读到了没有写过的区域（重建帧、缩略帧或同位运动矢量缓冲） |
| 9 | `vencprobe-arm64.exe -mcore`（两个上下文各占一个编码核，第一次运行时需要有人在场） | 前提：适配器类键 `VideoEnable` = 1、`VideoEnc` = 1、`VideoEnc1` = 1、`HwSch` = 0，以管理员运行，运行期间不开别的编码程序。判据：两段参照 `mcore-ref-high_1280x720` 与 `mcore-ref-high_1920x1080` 各 `PASS`；两次运行每帧 `mcore-<运行号>-<A\|B><帧号>` `PASS`；两次运行的两段 `match` 各 `PASS`（运行 1 在编码核 1 上编的是 `high_1920x1080`，运行 2 是 `high_1280x720`，都与编码核 0 上的参照逐字节相同）；每次运行的 `mcore-<运行号>-errors`、`-dispatch`、`-pair` 都 `PASS`（`dispatch` 的期望是编码核 0 与编码核 1 各启动 10 次）；组末 `INFO  mcore: run 1 started +10 job(s) on encoder core 0 and +10 on core 1; run 2 +10 and +10; the two runs +20 and +20`。内核日志没有 `timed out`、`page fault`、`engine reset (`；停止设备时编码核 1 的下电行在编码核 0 之前，没有失败行；末行 `RESULT … fail=0 exit=0` |
| 10 | `VideoEnc1` = 0 时（单独再运行一次，重启 GPU 设备）：`vencprobe-arm64.exe -mcore` | 整组一行 `TEST mcore SKIP  Ve1Node is 0: the second encoder engine is not running (VideoEnc1 is not 1, or encoder core 1 did not come up)`，不编参照、不建第二台设备，末行 `RESULT pass=0 fail=0 exit=0` |
| 11 | `vencprobe-arm64.exe -mcorefault`（第一次在编码核 1 上做页错误与复位、同时编码核 0 在编码，需要有人在场） | 前提同第 9 步（`VideoEnable`、`VideoEnc`、`VideoEnc1` 为 1，`HwSch` 为 0，以管理员运行，运行期间不开别的编码程序）。判据：`mcorefault-ref` 与两次运行的 `bad`、`other`、`isolation`、`overlap`、`recovery` 共 11 项都 `PASS`；`overlap` 的 `INFO` 行写出的落在复位期间的帧数不小于 1、复位时长与开发板原文同一量级（约 0.1 s）。内核日志：`venc0` 那次只有 `video: venc page fault group`、`video: venc reset start`/`done` 与 `video: venc engine reset (` 行，`venc1` 那次只有对应的 `venc1` 行，另一个核在各自那次没有页错误与复位行，另有 `video: venc1 reset done` 一行说明编码核 1 的单元复位走通；没有蓝屏。之后 `gpudiag state` 的 `video_mcore enc node 3` 的 `order_held` 比运行前大，编码核 1 没有被标为失效。再运行一次 `-mcore` 全部通过；末行 `RESULT … fail=0 exit=0` |
| 12 | `vencprobe-arm64.exe -jpege -save <证据目录>\jpege`（第一次运行时需要有人在场：四个 JPEG 核上的第一个作业，第一次让这四个 IOMMU 翻译作业的地址，开发板没有看门狗，总线挂死要断电） | 前提：适配器类键 `VideoEnable` = 1、`VideoJpege` = 1、`VideoJpegeCores` = `0xF`、`HwSch` = 0（开关名以交回的文档为准），以管理员运行，运行期间不开别的编码程序。判据：98 个用例、`jpege-repeat`、`jpege-bufful`、`jpege-log` 全部 `PASS`，末行 `RESULT … fail=0 exit=0`；每个用例的 `INFO` 行记下字节数、耗时、`0x1B4` 原值、末 8 字节与三个 PSNR（`jpege-bufful` 另记它的 `0x1B4` 原值与写出的字节数）；内核日志没有 `timed out`、页错误与 `engine reset (`；`<证据目录>\jpege` 里每个用例的 `.jpg` 与 `.src`（与 `-jpege -save` 不带清缓存的另一次运行逐字节比较用）。没有 VEPU121 节点时整组一行 `SKIP`，判读按 `INFO` 行列出的各节点名字查上电与开关 |
| 13 | `vencprobe-arm64.exe -jpegemc -save <证据目录>\jpegemc`（四核第一次同时执行；`-jpege` 已让四个核各自执行过第一个作业） | 前提同第 12 步。判据：三张大图 `jpegemc-B-1920x1080`、`jpegemc-B-3840x2160`、`jpegemc-A-8176x8176`、`jpegemc-1080p-single`、四个 `jpegemc-quad-<k>`、`jpegemc-quad-same` 与 `jpegemc-state` 全部 `PASS`，末行 `RESULT … fail=0 exit=0`；8176×8176 的两块（输入约 100 MB、输出约 134 MB）没有超时位，分配失败时该图 `SKIP` 写字节数；每段的 `INFO` 行记下 `0x1B4` 原值与 `frame-done`/`slice-done` 两个布尔（末段应报帧完成位、非末段应报片完成位）、末 8 字节与每段耗时，每图一行总耗时（与 `jpegemc-1080p-single` 的耗时对照）；`jpegemc-state` 的每核行记 `Done` 增量（等于该核的作业数）与四项错误计数增量（全 0）。`<证据目录>\jpegemc` 里每个通过项的 `.jpg` 与 `.src`；内核日志没有 `timed out`、页错误与 `engine reset (`。判读：末段 `tail` 缺 EOI 或非末段多字节的失败行按开发板判读表第 8 步判两处推断（C1、C2） |

第 3 步之后另运行 `vdecprobe-arm64.exe -h264`，确认编码核的复位不影响 vdec0（`fail=0`）。程序不开窗口，屏幕上不绘制任何内容，因此没有可见画面的判据。

## 每一项的含义

### `-selftest`（4 项 + 每块硬件适配器每段 1 项 + JPEG 两项）

`selftest-baseline`、`selftest-main`、`selftest-high`、`selftest-main-b`：帧数与逐帧 CRC32 与 `vdecprobe_vectors.h` 相同。这几项只证明 MF 的 H.264 解码路径。

`selftest_hevc_<段名>_<适配器序号>`（`vdecprobe_hevc_vectors.h` 的两段 8 位向量各一块适配器一项，本机四块适配器共 8 项）：帧数与逐帧 CRC32 与向量相同，解出的是显卡 D3D11 解码器裁剪后的 NV12。这几项证明 HEVC 的解码路径本身没错——系统没有 HEVC 解码器的 MFT，`-verify` 的 HEVC 段采用同一条解码路径。10 位一段不做。一块支持 HEVC Main/NV12 的适配器都没有时写一行 `selftest_hevc` 的 `SKIP`。

`jpege-self-single`、`jpege-self-parts3`（两项 JPEG，不依赖 MF，电脑与开发板都能运行）：库写的 JFIF 头（`venc_jpeg_header`）与生成脚本写在 `vencprobe_jpege_data.h` 里的头逐字节相同（136×72，single 有 APP0 无 DRI 头 624 字节，parts3 无 APP0、DRI 18 头 616 字节）；生成脚本的熵编码段依次接上（single 一段；parts3 三段，宏块行 2、2、1，非末段以 RST 收尾），末段按"末段 EOI 由硬件写"的推断补 `FF D9`、再调 `venc_jpeg_trailer`（推断不成立、常量为 0 时由它补），结果恰好一个 EOI；`VpjMarkers` 合格且 single 记 Rst 0、Dri 0、App0 1，parts3 记 Rst 2、Dri 18、App0 0；WIC 的系统 JPEG 解码器解成 Y、Cb、Cr 三个平面（色度保持 4:2:0），三个平面的 PSNR 不低于下限（single 是图样 A，45.0；parts3 是图样 B 136×72 Q90，35.3、32.7、32.8）。失败行写出是哪一步（计划、头、标记、解码、PSNR）与期望值、实得值；解码一步的说明带步骤名与 `HRESULT`。开发板判读时先看失败行在哪一步：头不符查库与生成脚本的头模板，PSNR 不足查 WIC 解出的平面尺寸与源图样。

### `-reject`（单元 3 的 21 项 + 单元 6 的 21 项）

单元 3 的 21 项：16 项 `reject_*` 覆盖 11 个原因码（原因码 0、2、7、9 各有多个来源，见[作业校验](../../engine/validation/reference.md)；原因码 6 在单元 3 没有用例，`INFO` 行说明理由）。其中两项覆盖提交入口自己的判定：

- `reject_short_priv` 排在第一项：私有数据只交解码节点的 3088 字节，期望驱动写出 `... (umd 3088 bytes of 16408) is not a readable 16408-byte write table of unit 3 ...` 一行（原因码 0；前一个数是用户态那一段的长度 `DmaBufferUmdPrivateDataSize`，后一个是整块缓冲的长度）。这一行证明系统把短于上下文所报长度的私有数据原样交给了驱动；系统若在调用驱动之前就拒绝这个长度，提交返回失败，本项记 `SKIP` 并写返回码。表里的魔数同时写错，系统若把私有数据补足 16408 字节再交给驱动，驱动按魔数拒绝，编码核不会被启动，本项因没有长度那一句判 `FAIL`。
- `reject_unit_mismatch`：单元 1、格式号 1、0 条的写表交到编码上下文，校验本身通过，单元号与上下文的单元 3 不符（原因码 2 的上下文来源，跨节点的那一条判定），按"没有作业开始行、编码拒绝计数恰好加一"判。

`reject_magic` 因此按计数判（原因码 0 的那一行已由 `reject_short_priv` 写出）。`enc_result_refused`、`enc_result_not_found`、`enc_result_seq_zero`、`enc_result_no_context` 核 `0xE0A` 的四条路径；`kmt_block` 核分配、映射、驻留与 `0xE02` 这一段。

单元 6 的 21 项（没有 VEPU121 节点时各一行 `SKIP`）：`reject-u6-<规则>`（20 条）加 `reject-u6-valid`。每条规则一张只违反它的写表（改动与期望的原因见[作业校验](../../engine/validation/reference.md)第 1.6 节的整表核对表）交给第一个核：`reject-u6-format` 等 10 项按日志原文判（第一源：`format 1024 != 0x402 (JPEG encoder)`、`unit 3 != 6 (VEPU121)`、`count 385 > 384`、`> 0x2DC`、`not 4-byte aligned`、`at entry `、` flags 0x2`、`is kernel-owned (not-address)`、`in reservation [`、`>= 0xFFE00000`），`reject-u6-enc-format`、`-mb-size`、`-no-start`、`-endian-test`、`-int-timeout`、`-int-off`、`-int-clear`、`-rst-rows`、`-rst-noslice`、`-slice-norst` 十项按该核 `VIDEO_STATE` 段的 `Reject` 恰好加一判（原因码 3 的那一行已由 `reject-u6-format` 写掉）；两种支都要求本步没有作业开始行（行文带核号，一张过了校验的表会真的启动这一核）。`reject-u6-valid` 不改表：作业完成、`venc_jpeg_result` 通过（前面 20 笔被拒的提交一笔寄存器都不写，这一帧证明核仍可用）。`reject-u6-iova-resv` 在本进程没有可用的内核预留区时记 `SKIP`（地址不在预留区里时这一张表会通过校验、真的启动编码核）。组前组后各读一次 `VIDEO_STATE`，只写 `INFO` 不判一项：第一个核的 `Reject` 增量等于被拒的条数（20）、`Start` 增量 1。

### `-h264e`（每段 4 项，`main_352x288` 另 2 项，`high_1280x720` 另 1 项）

- `h264e-<段名>`：整段编一遍，每帧的提交、栅栏、结果环、五块要写的分配的护栏页、库的判定与语法核对都通过。
- `h264e-<段名>-decode`：整段解出的帧数相等、逐帧三个平面的 PSNR 不低于这一段图样与这一帧 QP 的下限（图样 A 三档，图样 B 按量化步长算：QP 30 为 28.65 dB、QP 26 为 32.67 dB）。
- `h264e-<段名>-qp`：逐帧的平均 QP 与设定值相差不超过 0.5。
- `h264e-<段名>-determinism`：隔一段别的编码再编一遍，整段码流逐字节相同；不同时失败行写出第一处不同的帧、两遍的字节数与帧内偏移。
- `h264e-main_352x288-drift`：第 30 帧与第 2 帧的 PSNR-Y 之差不超过 1.5 dB。
- `h264e-<段名>-inter`（图样 B 的 `main_352x288`、`high_1280x720`）：每个 P 帧的字节数 × 10 不超过 IDR 的字节数，帧间预测找到了逐帧 4 像素的平移。

### `-h265e`（每段 4 项，`hevc_1280x720` 与 `hevc_4096x2304` 各另 1 项）

- `h265e_<段名>`：整段编一遍，每帧的提交、栅栏、结果环、七块要写的分配的护栏页（五块经 `VphGuardsCheck`、两份同位运动矢量缓冲另核；源输入块只读）与库的判定都通过。
- `h265e_<段名>-syntax`：整段码流的语法与配置相符——VPS、SPS、PPS 在 IDR 访问单元开头，SPS 与 PPS 的字段、逐帧的片类型、POC 低位与片 QP 与段表推导的相同，帧数相等。
- `h265e_<段名>-qp`：逐帧 `0x400C` 换算的平均 QP（除以编码尺寸里的 8×8 块数）与设定值相差不超过 0.5。
- `h265e_<段名>-determinism`：隔一段别的编码再编一遍，整段码流逐字节相同；不同时失败行写出第一处不同。
- `h265e_hevc_1280x720-inter`：同 `-h264e` 的 `-inter`。
- `h265e_level6`：`hevc_4096x2304` 的 SPS 报 `general_level_idc` 180（level 6.0）。

这一组不解码，因此没有 `-decode` 一项；HEVC 码流的解码与 PSNR 在电脑上的 `-verify` 里核。

### `-mcore`（每段参照 1 项 + 每次运行每帧 1 项 + 每段 `match` 1 项 + 每次运行 3 项）

一个进程两台设备（A、B，同一个适配器），各一个编码上下文：A 编 `high_1280x720`、B 编 `high_1920x1080`。两次运行次序 `AB` 与 `BA`：每次运行先准备两个上下文的全部帧，再连续提交先手的全部帧、连续提交后手的全部帧，最后才逐帧等结果。先手的作业依次进编码核 0，后手的作业因为排在先手之后上报、一直在途，进编码核 1。

- `mcore-ref-<段名>`：这一段在 A 上单独编一遍（单个上下文，全部在编码核 0 上），每帧的提交、栅栏、结果环、护栏页、库的判定与逐帧语法核对都通过。参照的码流留到组末供后面的 `match` 比。
- `mcore-<运行号>-<A|B><帧号>`：这一次运行里这一路上下文的这一帧：提交被受理、栅栏到点、按这一帧的用户序号取到结果环的一项、这一帧自己的码流块与共用的两块重建帧、两块缩略帧的护栏页未变、库按状态段的读数判定通过、库推进出来的序列状态与准备时求出的相同。这一项不核语法，也不读提交前后的计数与日志行（两个上下文写下的计数与日志行不能归到某一帧）。
- `mcore-<运行号>-<A|B>-match`：这一段整段码流与 `mcore-ref-<段名>` 逐字节相同，长度也相同。运行 1 与运行 2 各编一次：在编码核 1 上编出的那一段（运行 1 的 `high_1920x1080`、运行 2 的 `high_1280x720`）与编码核 0 上的参照相同，即两个编码核给出同一份码流。
- `mcore-<运行号>-errors`：八项错误计数的增量（`EncFail`、`EncTimeout`、`EncFault`、`EncReset`、`Ve1Fail`、`Ve1Timeout`、`Ve1Fault`、`Ve1Reset`）都为 0，且本次运行的日志段里没有本进程的超时、页错误与编码核复位行。
- `mcore-<运行号>-dispatch`：三条同时成立——`EncStart` 与 `Ve1Start` 的增量之和等于本次运行提交的作业数（两个上下文提交成功的帧数之和，20）、两个增量都不小于 1、`EncMcPairStart` 的增量不小于 1。两个核各分到多少由驱动的分派规则在运行时决定（系统交给一个视频节点的在途作业最多 2 个，两个上下文用哪个核会互换），因此不与计划给出的期望值比；两个增量与期望值写在同一行的 `INFO` 上（只记录）。
- `mcore-<运行号>-pair`：`EncMcPairStart` 的增量不小于 1，即至少有一个时刻两个上下文同时有作业在两个编码核上（先手的作业在编码核 0 执行时后手开始提交，通常一次提交之后就有）。
- 每次运行一行 `INFO` 写 `EncMcNodeInflightMax` 与 `EncMcOrderHeld` 的增量与 `EncMcOrderHeldMax` 的取值（只记录）；提交结束时另一行 `INFO` 写准备与两段提交各用的帧数与时长（见 [reference.md](reference.md) 第 12 节）。

一帧失败时这一路上下文余下的帧不再提交：提交阶段失败时，已经提交的帧仍逐帧等完；完成阶段失败时，其后已经提交的帧不再等。帧项记 `SKIP` 并写停在哪一帧与第一处不符，这一段的 `match` 记 `FAIL` 写同一原因，三项判定仍然进行；下一次运行之前出错的设备重建设备与编码上下文。整组在 `Ve1Node` 为 0 时写一行 `SKIP` 并写原因，版本不到 6 或长度不到 392 字节时同样一行 `SKIP`。

### `-mcorefault`（参照 1 项 + 每次运行 5 项）

两次故障运行（`venc0`、`venc1`）：A 的坏帧（四个码流地址指到一段没有映射的地址）第一次落编码核 0、第二次落编码核 1；B 编 `high_1920x1080`，在坏帧的页错误、上报与复位期间一直逐帧提交与等待。落编码核 1 的一次先只交 B 的第 0 帧，等编码核 0 的启动计数加 1 再交坏帧，之后交其余各帧；每一次运行在判四项之前按两个编码核的页错误计数判坏帧实际落在哪个核，落错时这一次运行的五项记 `SKIP` 并重做，最多 3 次，3 次都落错时记 `FAIL`。

- `mcorefault-ref`：B 的段在 A 上单独编一遍（单个上下文，全部在编码核 0 上），每帧的提交、栅栏、结果环、护栏页、库的判定与逐帧语法核对都通过。
- `mcorefault-<venc0|venc1>-bad`：坏帧提交被受理、栅栏在上限内到点、结果不是完成、这一步的日志里有核 X 的带本进程号的页错误行与核 X 的复位完成行。
- `mcorefault-<venc0|venc1>-other`：B 至少编了一帧、每帧都通过、每一遍与参照逐字节相同、提交没有回 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE`。
- `mcorefault-<venc0|venc1>-isolation`：核 X 的 `Fault` 与 `Reset` 增量各为 1，另一个核的 `Fault`、`Reset`、`Fail`、`Timeout` 增量都为 0，整次运行的日志里另一个核没有页错误行与复位行。
- `mcorefault-<venc0|venc1>-overlap`：B 至少一帧在提交之前已见到核 X 的复位开始行、栅栏到点之后仍没有完成行，即整个落在复位期间；复位比 B 最短的一帧还短时记 `SKIP`；两行没凑齐时记 `FAIL`。这一步读到的日志超过 2 MiB 时只留末尾，日志环在这一步之内被覆盖时记 `SKIP` 并写 `the driver log wrapped during this step`（见下一段与 [reference.md](reference.md) 第 13 节）。
- `mcorefault-<venc0|venc1>-recovery`：A 的设备重建之后两个上下文按 `-mcore` 的运行 1 再编一次，三项与每帧都通过。

落在复位期间的帧数、B 的遍数与最短一帧的时长、复位开始与完成两行之间的时长都写在该次运行的 `INFO` 行里（见 [reference.md](reference.md) 第 13 节）。整组在 `Ve1Node` 为 0 时写一行 `SKIP` 并写原因，与 `-mcore` 相同。

两项日志判据（`bad`、`overlap`）只看这一步读到的日志：提交坏帧之前读到日志环的末尾并清空这一步的窗口，之后读到判定时的末尾。窗口与日志环同为 2 MiB，超过时只留末尾（页错误行与复位行在提交之后写出，位于这一步的末尾），另写一行 `INFO` 记丢掉的本步开头字节数；日志环在这一步之内把读位置覆盖掉时这两项记 `SKIP`、原因写 `the driver log wrapped during this step`，不记 `FAIL`。整次运行的日志总量因此不影响这两项。

### `-fault`（单元 3 的 2 项 + 单元 6 的 2 项 + 每核 1 项）

`fault_badaddr`：码流地址没有映射，两种受理方式都算通过——单元读到它出页错误、复位工作项复位编码核（`done` 一行），或者驱动在提交入口就拒收（原因码 12，`RKG_VID_REJ_IOVA_MAP`：没有页错误行、没有复位，结果环里这一笔判失败；拒绝行被日志环冲掉时按 `VIDEO_STATE` 的 `EncReject` 加 1 且这一笔判失败两样认）；`fault_hwtimeout`：看门狗立即到期，期望作业判超时、`0x02C` 有 bit8、驱动写这一帧的失败行、编码核复位（`0x038` 不受 reg032 下限影响）。`fault_hwtimeout` 的复位有两条路，都算通过：DPC 里的同步软复位（之后那一帧编完时日志里没有复位开始行、两个编码核的复位计数不变），或复位工作项（有 `done` 一行）；判法见 [design.md](design.md)"`-fault`"。两项之后都重建设备与上下文，再编一帧判通过。

单元 6 的段（没有 VEPU121 节点时 `fault-u6-badaddr` 与 `fault-u6-state` 各一行 `SKIP`，没有 after 项）：坏帧是图样 A 640×480 NV12 Q90 的一帧，交到第二个核（只找到一个核时用它——故障落在不是第一个的核上，证明"只有肇事核复位"，也证明核号到窗口与 IOMMU 的对应不是写死在核 0），`0x134`（输出码流）指到 `0xE02` 核实没有映射的地址、`0x0D4` 保持 `PartCap`。

- `fault-u6-badaddr`：提交被受理、栅栏在上限内到点、结果不是完成，且下列两种之一成立：单元页错误——日志有该核的页错误行（`video: jpe<段号> job ... hit an IOMMU fault (` 或 `... ended by the hardware watchdog after a page fault`）与 10000 ms 之内的 `video: jpe<段号> engine reset (...) done: ...`；或者提交侧拒收（原因码 12）——日志有拒绝行、没有页错误与复位，拒绝行被日志环冲掉时用该核的 `Reject` 计数加了 1 且这一笔判失败两样认。
- `fault-u6-after-<k>`（每个找到的核一项）：重建设备（页错误上报把出事的设备置为出错）之后，核 k 编一帧图样 A 640×480 NV12 Q90，判据同 `-jpege` 的用例（每一步：布局与源图样、计划、头、写表、提交、栅栏、结果环、护栏页、段尾、标记、WIC 解码、PSNR）。重建设备失败时各项一行 `SKIP` 并写原因。
- `fault-u6-state`：组前组后各读一次 `VIDEO_STATE`（新版），按受理方式判肇事核：单元页错误时 `Fault` 与 `Reset` 增量各为 1；提交侧拒收时 `Fault`、`Reset` 增量为 0、`Reject` 增量为 1（`VIDEO_STATE` 四段按核号各有 `Jpe<n>Reject`）。两种情形下其它核的 `Fail`、`Fault`、`Reset`、`Reject` 增量都为 0（按 32 位无符号相减）。每核一行的读数在 `INFO` 行里；读不到时记 `FAIL`，版本或长度不够四段时记 `SKIP` 并写版本与长度。

### `-jpege`（98 项 + 3 项）

VEPU121 四个核的第一个（优先 `VEPU121-0`）编 98 个用例，每个不分段。设备层是一台设备、每核一个编码上下文（单元 6）与一个监视栅栏。

- `jpege-<A|B>-<宽>x<高>-<输入>-q<Q>`（96 项）与 `jpege-…-rot90`、`jpege-…-rot270`（2 项）：一个用例的每一步都通过——布局与源图样、计划、头、写表、提交、栅栏、结果环、护栏页、段尾、标记、WIC 解码、PSNR。判定的平面：四种 YUV 输入三个平面（图样 A 全部 45.0，图样 B 按下限表）；两种 RGB 输入只判亮度（下限再减 1.0，色度只写 `INFO`）；旋转用例判按期望方向转过的参照三个平面（图样 A，45.0），反方向的 PSNR 只写 `INFO`。失败行写出是哪一步、期望与实际；末段尾、旋转方向与 RGB 掩码的失败行带"改库哪个常量"的提示（见 [reference.md](reference.md) 第 13 节）。
- `jpege-repeat`：图样 B、640×480、NV12、Q90 连编两遍，两份码流逐字节相同（写表每段写全 184 个寄存器，连编之间没有要清理的状态）。
- `jpege-bufful`：图样 B、1280×720、NV12、Q90，输出容量给 64 KiB：作业因缓冲满结束（结果不是完成）、护栏页完好、本步的日志里没有本进程的页错误与超时行，随后同一用例按 `PartCap` 重编并全部通过。
- `jpege-log`：整组的日志段里没有本进程的 `timed out`、页错误与 `engine reset (` 行；日志汇总丢过行时归属不成立，记 `SKIP`。

没有 VEPU121 节点时整组一行 `SKIP` 原因相同（各节点的序号、引擎类型与名字在 `INFO` 行里）；两块分配建不起来时 101 项各一行 `FAIL`。

### `-jpegemc`（3 项 + 1 项 + 每核 1 项 + 2 项，核数为 2～4 时 8～12 项）

VEPU121 的分段与四核同编（找到的核少于 2 个时整组一行 `SKIP`）。设备层与 `-jpege` 相同：一台设备、每核一个编码上下文（单元 6）与一个监视栅栏。

- `jpegemc-<A|B>-<宽>x<高>`（3 项）：三张大图（B 1920×1080、B 3840×2160、A 8176×8176，NV12、Q90）按核数分段，段 k 交给第 k 个核，全部交出之后再依次等。每段的提交、栅栏、结果环一项（`Last` = 末段）与段尾（非末段 `FF D0+k`、末段按"硬件写 EOI"的当前值）都通过，拼接后的标记（RST 数 = 段数 − 1、DRI 与宽高按计划）、WIC 解码与三个平面的 PSNR（图样 A 45.0；图样 B 按下限表）都过；输出块的护栏页完好。8176×8176 的块分配失败记 `SKIP`（写字节数），另两张记 `FAIL`。
- `jpegemc-1080p-single`：同一张 1920×1080 在第一个核上不分段编一次，判据同 `-jpege` 的用例；它的耗时与三张大图每图一行的总耗时对照（四段并行应明显快于单核一遍）。
- `jpegemc-quad-<k>`（每个找到的核一项）：图样 B 1280×720 NV12 Q90 在核 k 上编一帧，判据同 `-jpege` 的用例。全部核的作业先交出再依次等，四个核同时各有一个作业在途。
- `jpegemc-quad-same`：四份输出逐字节相同（四个核是同一 IP；不同时失败行写第一处差异并指向该核的地址翻译或清缓存开关）。某核的项失败时本项写缺哪一份。
- `jpegemc-state`：组前组后各读一次 `VIDEO_STATE`（新版）。每核的 `Done` 增量等于本组交给该核并被受理的作业数，`Fail`、`Timeout`、`Fault`、`Reset` 增量都为 0（按 32 位无符号相减）。版本小于共享头这一版或长度不够时记 `SKIP` 并写版本与长度。每核一行的读数（提交数与五个增量）在 `INFO` 行里。

### `-jdump`（3 项）

不访问 GPU，电脑与开发板同输出，判据也与设备无关。

- `jdump-single`：1920×1080 NV12 Q90 不分段，计划、头（624 字节、CRC32 `0x449F6981`）与第 0 段的写表在固定的假地址上生成，`venc_jpeg_img` 与 `venc_jpeg_emit` 都通过，写表 184 条；打印的七个寄存器与库单测的表逐项对照（[reference.md](reference.md) 第 16 节）。
- `jdump-parts4`：同一张图 `MaxParts` 4，四段各一行读数；头 632 字节、CRC32 `0x433A5F1A`（四段有 DRI 段），每段 184 条，`0x0C0` 与 `0x1AC` 的四段读数是分段偏移与段末标记（`FF D0+k`，末段不带 bit24）的直接读数。
- `jdump-small`：1280×720 NV12 Q90 不分段（`MaxParts` 1，行距 1280，色度平面偏移 1280 × 720），计划 `mbw 80 mbh 45`、`rows 45`、`dri 0`，头 624 字节、CRC32 `0xB2945DB6`，第 0 段 184 条、地址条目 3 条；`0x19C` `0x02D05060`、`0x0F0` `0x00000000`、`0x1AC` `0x0000FFD0`、`0x1B4` `0x00001400`。这一档是 MPP 在 RK3588 上仍不分段的最大尺寸，用来比不分段的写法（[编码寄存器库的测试](../../encode/jpeg/testing.md)）。

### `-verify`（首项 1 + 每段 1 项 + 每块硬件适配器每段 1 项 + `-hw` 时的 `verify-hw` 1 项 + 电脑上的 `verify-hw-decoders` 1 项）

`verify-mf`：Media Foundation 起得来。`verify-<段名>-sw`：软件模式解出的每帧 MD5 与 PSNR 与 `.md5` 记下的相同；记录里没有板上解码结果的帧改为 PSNR 不低于下限，硬件解码的 MD5 与软件解码写对照行（只记录）。`verify-<段名>-hw<n>`：第 n 块硬件适配器同样相同，且每帧的输出纹理带 `D3D11_BIND_DECODER`（帧确实由这块适配器解出）。`verify-hw-decoders`（没有本驱动适配器的机器）：至少一块硬件适配器解过全部段且都相同。`verify-hw`（`-hw`）：本驱动的适配器找得到即算过；逐段的 `-hw<n>` 才解。

### `-verify` 的 HEVC 段（每块硬件适配器每段 1 项）

HEVC 的六段在 H.264 七段的各项之后判，解码不经 Media Foundation，用每块硬件适配器的 D3D11 HEVC 解码器（`D3D11_DECODER_PROFILE_HEVC_VLD_MAIN`，NV12 输出）。

- `verify-<段名>-hw<n>`：帧数相等，且逐帧的 PSNR 不低于该帧 QP 的 `VpcPsnrFloor` 下限（记录里没有解码结果时）、或逐帧 MD5 与 PSNR 与 `.md5` 记下的相同（记录里有 MD5 时）。
- 目录里一个 `.265` 都没有时 HEVC 部分不判，只写一行 `INFO` 说明；有 `.265` 而缺 `.yuv` 或 `.md5` 的段记 `FAIL` 并写出缺的文件名。
- 适配器无法创建这一段的解码器（不支持 HEVC Main/NV12、无法创建这个尺寸的解码器）时该段该适配器记 `SKIP` 并写适配器名、阶段与返回值；解码中途失败记 `FAIL`，写帧号、阶段与 `HRESULT` 或 `HPHE_ERR` 的字段与取值。
- 逐帧 MD5 另与第一块解出来的适配器对照，写成 `INFO` 行，不作判据。

### `-rc`（每份配置 1 项）

`rc_<h264|h265>_<配置>`：这一段 270 帧（图样 C）的每帧作业与库的判定都通过，且下列四条按次序都不成立——码率配置被库拒绝、某帧的作业或库判定失败、某帧的平均 QP 越界（`QpMin × 块数 ≤ QpSum ≤ QpMax × 块数`，HEVC 的块数按编码尺寸里的 8×8 块自算）、按模式的码率判据不符。码率判据：CBR 三种是最后一个码率窗口（90 帧）的位数在窗口目标的 ±10% 之内（`|实际 − 目标| × 10 ≤ 目标`，取到等号）；`vbr2p3` 是整段的位数不超过峰值 × 帧数 / 帧率（270 帧 30 帧/秒时 27,000,000 位）；`ldvbr2` 是每帧的目标位数不超过 200,000（累计行与逐帧行都写出），且实际位数超过 200,000 的帧之后一帧的帧 QP 更高（之后一帧是 IDR 时不核：IDR 的 QP 按 I 帧给，与上一 P 帧不可比）。每帧的 `avgqp` 与三个判据的读数都在 `INFO` 行里。`at_qpmin` 与 `at_qpmax` 只记录：帧 QP 顶到上下限说明内容太简单或码率控制把 QP 推到端头，判据不放宽。

### `-dump`（每帧 1 项，加汇总 1 项）

`dump-<段名>-<帧号>`（H.264 七段 74 帧）：库接受了这一帧的输入，参数集与写表都生成了。`dump-hevc_<尺寸>-<帧号>`（HEVC 六段 46 帧）：同样，另核写表 1419 条、地址条目数在 1～1419 之内、`0x3B4` 与 `0x3B8` 等于 `0x001C0001` 与 `0x00222D40`。`dump`：H.264 与 HEVC 的段全部打印完。

### `-rdump`（8 项）

`rdump-<段名>-<帧号>`（四段各两帧）：这一帧的 `venc_roi_size`、`venc_roi_build` 与写表都通过，写表里 `0x2C8` 与 `0x2CC` 带地址标志且取值是 `0x19000000` 与 `0x19020000`，`0x300` 的 bit1（`roi_en`）与 `0x390` 的 bit0（`roi_qp_en`）置起，两块配置块的大小等于 `venc_roi_size` 给出的大小。不符时 `FAIL` 行写是哪一步（`venc_roi_size`、`venc_roi_build`、`venc_h264_build`、`venc_h264_frame_wtab`、`venc_h264_tune_wtab`、`venc_wtab_finish`、`venc_wtab_complete`、`table` 之一）、原因码名与字段取值，越界的图块另写下标。段与帧的搭配见 [reference.md](reference.md) 第 17 节：帧 0 是矩形 P、帧 1 是矩形 Q；相对段矩形外不调整，绝对段矩形外是帧 QP 30。

## 判读表

| 现象 | 先查 |
|---|---|
| 整组 `SKIP`，原因写 `none of the <n> adapter(s) answers the QKGR` | 驱动是否安装并运行、是否以管理员运行；`gpudiag state` 的 `nodes` |
| 单元 3 各组整组 `SKIP`，原因写 `no node is named VEPU580` | `VideoEnc` 的取值、编码核 0 上电链的原因行，以及原因串与 `kmt: node …` 各行列出的节点序号、引擎类型和名字 |
| `kmt_block` `FAIL` | 预留区（`0xE02` 的 `resv_start`、`resv_size`）、映射的地址区间、`0xE02` 是否可读；`kmt:` 行的映射返回码：`0x00000103` 是排队（成功，等分页栅栏），只有其它返回码或 `the mapping did not finish` 才是映射失败 |
| `reject_*` 报 `no log line with "<片段>"` | 内核日志里本进程的那一行与期望片段是否逐字相同（[作业校验](../../engine/validation/reference.md)第 2 节；单元 3 的格式号行是 `format 0 != 0x100 / 0x101 (H.264/HEVC encoder)`）；提交那一行的 `log: … byte(s) in … read(s)` 与 `last line read:` 一行说明读到了哪里 |
| 每帧 `submit … refused` | 单元号、格式号、可写区段表：拒绝行的偏移与原因码 |
| 第一帧 `0x02C` 有 bit5～7 | 输入与缓冲的地址（`-dump`）、重建帧与缩略帧的大小、码流的 `bsbt` |
| 第一帧页错误 | 两组切换页目录、影子表的读回诊断、码流与重建帧的地址是否越出分配 |
| `rdump-<段名>-<帧号>` `FAIL`，原因写 `step venc_roi_build` | 矩形是否越出图像、取值是否在范围内（相对 −51～51、绝对 0～51）、图的项数是否等于 `MapW × MapH`；`FAIL` 行写的字段名与图块下标 |
| `rdump-<段名>-<帧号>` `FAIL`，原因写 `step table` | 写表里 `0x2C8`、`0x2CC` 的标志与取值、`0x300` 的 bit1、`0x390` 的 bit0：先看 `<MS>` 的 `venc_h264_frame.c`／`venc_h265_frame.c` 是否按 `In->Roi` 写这几项，再看 `VENC_ROI` 的两个地址是否非 0、按 8 字节对齐、上下限是否 10～51 |
| `h264e-<段名>` 报某块的 `guard page ... changed` | 该块的大小（`-dump` 的 `recn`、`thumb`、`stream` 字节数）与库的布局算式、对应的地址寄存器；变了的偏移说明越界了多远 |
| `h265e_<段名>` 报 `cmv 0` 或 `cmv 1` 块的 `guard page ... changed` | 同位运动矢量缓冲的大小（`-dump` 的 `cmv` 字节数）与 `0x29C`、`0x2A0` 两个地址；TMVP 关时硬件仍按这两个地址写 |
| `h265e_<段名>-syntax` 报 `sps.*` 或 `pps.*` 字段不符 | 库的参数集（`venc_h265_write_headers` 的字段）与段表的尺寸、profile；裁剪窗按 7.4.3.2.1 以 2×2 色度样点为单位 |
| `h265e_<段名>-syntax` 报 `slice.slice_qp` 或 POC 不符 | 片头的 `slice_qp_delta` 与 `slice_pic_order_cnt_lsb`：库的序列状态有没有推进、`0x3C4` 的 POC 与 PPS 的 `init_qp_minus26` |
| `h265e_level6` `FAIL` | SPS 的 `general_level_idc` 与库的 `venc_h265_level_for_size`：4096×2304、30 帧/秒要 level 6.0 |
| 整组 `mcore` 记 `SKIP`，原因写 `Ve1Node` 或版本 | `VideoEnc1` 与编码核 1 的上电行（`video: venc1 power-on chain done`）；`gpudiag state` 的 `VIDEO_STATE` 版本与长度；`VideoEnc1` = 1 而编码核 1 没有起来时查它的上电链 |
| `mcore-<运行号>-dispatch` 的 `Ve1Start` 增量为 0 | 运行期间有没有别的编码进程（两个核的启动增量之和要等于提交的作业数）；编码核 1 的引擎在节点表里是否登记 |
| `mcore-<运行号>-dispatch` 失败，原因写 `sum <n>` 与提交的作业数 | 有提交没有被任何编码核启动：运行期间有没有别的编码程序、系统是否在提交路径上阻塞（`INFO` 行里两段提交的帧数与时长，`dispatch split` 行里两个核的增量与期望值） |
| `mcore-<运行号>-dispatch` 失败，原因写 `one engine started no job` | 两个上下文是否都在运行：`Ve1Node` 与 `VideoEnc1`、另一个上下文有没有在提交之前就失败（`mcore-<运行号>-<A\|B>-match` 的行） |
| `mcore-<运行号>-dispatch` 失败，原因写 `no job started while the other engine was busy` | 两个上下文有没有同时有作业在途：`INFO` 行里两段提交之间先手是否已经做完（运行期间有没有别的编码程序、提交耗时） |
| `mcore-<运行号>-<A\|B>-match` 在编码核 1 上的那一段失败、编码核 0 上的对 | 编码核 1 的窗口与两组 IOMMU、结果读回按执行引擎、`0x304` 的处理 |
| 两次运行的四段 `match` 都失败 | 参照本身：`mcore-ref-<段名>` 与 `-h264e` 的两遍比对是否通过 |
| 整组 `mcorefault` 记 `SKIP`，原因写 `Ve1Node` 或版本 | 与 `mcore` 那一行相同：`VideoEnc1` 与编码核 1 的上电行（`video: venc1 power-on chain done`）、`gpudiag state` 的 `VIDEO_STATE` 版本与长度、`HwSch` |
| `mcorefault-<venc0\|venc1>-isolation` 失败、故障计在另一个核上 | 坏帧没有落在预期的核：`venc0` 是否在提交另一个上下文的任何一帧之前提交了坏帧、`venc1` 是否在另一个上下文的第 0 帧开始执行之后才提交坏帧；两次提交之间的耗时（运行期间有没有别的诊断在读日志）；分派规则 |
| `mcorefault-<venc0\|venc1>-*` 五项记 `SKIP`，原因写 `the bad frame ran on core <实际>, wanted core <预期>` | 落核次序：`venc1` 的引导帧是否还在编码核 0 上执行（`INFO` 行里的启动用时）、有没有别的编码进程让编码核 0 的队列不是深 1；重试最多 3 次，3 次都落错时改记 `FAIL` |
| `mcorefault-<venc0\|venc1>-*` 五项记 `SKIP`，原因写 `the other context's first frame did not start within 200 ms` | 系统没有按序受理提交：`INFO` 行 `EncStart` 的读数、提交是否被别的进程挡住、编码核 0 是否在复位 |
| `mcorefault-<venc0\|venc1>-other` 失败、某一遍与参照不同 | 另一个核的复位是否波及正在执行的核：两核共用的时钟与链接门控（[电源与时钟](../../platform/power-clock/design.md)的编码核一节）、复位入口写的 CRU 与 PMU 位 |
| `mcorefault-<venc0\|venc1>-other` 失败、B 的栅栏超时 | 暂存在坏帧之后的完成没有补报：按序上报与故障作业的上报（[两核调度](../../engine/multicore/design.md)） |
| `mcorefault-<venc0\|venc1>-overlap` 记 `SKIP` | 复位比 B 的一帧还短：`INFO` 行里的两个时长，据此决定是否改用更大的帧 |
| `mcorefault-<venc0\|venc1>-bad` 或 `-overlap` 记 `SKIP`，原因写 `the driver log wrapped during this step` | 这一步写出的日志超过日志环的 2 MiB（D 级的 `paging fence`、页表项与 `pt_walk` 行占大半），环把探针未读的位置覆盖掉了：先看同时段的内核日志里有没有核 X 的页错误行与复位开始行；有则说明驱动写了这一行，`SKIP` 只表示探针读不到它，下一包减少这一步的日志量或加大日志环 |
| `mcorefault-<venc0\|venc1>-overlap` 失败而复位时长远大于 B 的一帧 | B 在复位期间被挡住：复位期间那个核不可用时新提交是否进了另一个核；B 的提交是否在等别的东西 |
| `mcorefault-<venc0\|venc1>-recovery` 失败 | 复位之后的分派与编码核的复位入口（[单引擎复位](../../engine/engine-reset/design.md)） |
| 编码核 1 停止响应 | 编码核 1 的链接门控挂在编码核 0 的时钟下；停止设备时编码核 1 的下电行是否在编码核 0 之前 |
| `dump-hevc_<尺寸>-<帧号>` 报 `entries` 不是 1419 | 库的写表覆盖：可写区段表里少写的偏移由库按 `table.missing` 拒绝，改这个错之前先看 `-dump` 的三行读数（`0x3B4`、`0x3B8`） |
| `rc_<h264|h265>_<配置>` 的 CBR 三种报最后一个窗口偏出 ±10% | 窗口行与最后 90 帧逐帧行的 `target` 与 `actual`、累计行的 `at_qpmin` 与 `at_qpmax`：帧 QP 顶到下限说明内容对这个码率太简单；再看 `qpsum` 与 `mbqp` 的上下限，帧 QP 是否被截住；前两个窗口的偏差是冷启动的收敛过程，不判 |
| `rc_<h264|h265>_ldvbr2` 报某帧的目标位数超过 200,000 | `venc_rc.h` 的单帧上限（峰值 × 缓冲毫秒 / 1000）与配置的 `buffer_ms`：截后的目标位数应当是 187,500 |
| `rc_<h264|h265>_ldvbr2` 报超限帧之后一帧的 QP 没有升高 | 逐帧行里那一帧的 `actual` 与下一帧的 `qp`：帧级模型的加量（`QpPenalty`）有没有在 `venc_rc_frame_end` 之后带进下一帧；那一帧的 QP 是否已被上下限截住 |
| `rc_<h264|h265>_<配置>` 报某帧的 QP 和不在上下限之内 | 逐帧行的 `qpsum`、`avgqp`、`mbqp`、`blocks` 与 `lib_blocks`：判定的块数（H.264 8160、HEVC 32400）与 `0x400C` 的读数；HEVC 的 `lib_blocks` 与 `blocks` 不同时，库交给码率控制的块数口径与硬件的 QP 和不一致 |
| `rc_<h264|h265>_<配置>` 报某帧的作业或库判定失败 | 与固定 QP 各组的同一类失败相同：提交、栅栏、结果环、护栏页与 `0x02C`、`0x4000`；帧号说明第几帧开始偏 |
| `dump-hevc_<尺寸>-<帧号>` 报 `0x3B4` 或 `0x3B8` 不符 | 库的参数集字段与 `venc_h265_ps_regs`：SAO、短期参考集、TMVP、POC 位宽与 PPS 的起始 QP、去块覆盖 |
| 第一帧看门狗 | `0x038` 的取值与核心时钟、`0x020` 的取值、输入格式与行距 |
| 完成但码流长度为 0 或语法核对失败 | `bs_scp`、`bsbs` 的起点与参数集长度、片头的语法字段 |
| IDR 正确而 P 帧的 PSNR 逐帧下降 | 缩放段的反量化部分；参考读与重建写两份是否交换 |
| 两遍码流不同 | 失败行写的第一处不同：从 IDR 起就不同时查写表没有覆盖到的可写寄存器、启动步骤的强制清除与 `0x5300`；IDR 相同、从第一个 P 帧起不同时查 P 帧读的缓冲（参考帧、缩略帧、同位运动矢量），用 `-fill 00` 与 `-fill ff` 两次运行（开发板测试第 8 步）区分硬件是否读到了本序列没有写过的区域 |
| `<段名>-inter` `FAIL`（P 帧超过 IDR 的 1/10） | 失败行的帧号与比例：P 帧接近帧内编码的大小说明运动搜索没有找到平移；查运动搜索的范围、参考帧与缩略帧的地址是否指向上一帧写成的那一份 |
| `-fault` 之后编码不再完成 | 软复位与 CRU 复位、复位后重开分页、编码节点的 `ResetEngine`；`video: venc engine reset … failed` 一行说明编码是否被标为失效 |
| `-fault` 没有页错误行 | 四个码流地址是否都改了、`0xE02` 核实的地址是否真的没有映射、页错误的去重标志是否已在别处写过 |
| `-verify` 的 `-sw` 与板上记录不同 | 码流是否在原样传输中损坏（`.264` 的长度与原目录相同吗）；板上那一次是否用软件模式解码 |
| `-verify` 的某块 `-hw<n>` 与另一些不同 | 该适配器的 D3D11 视频解码能力、纹理的对齐高度；`INFO` 行里该帧的 PSNR 与 `.md5` 的差距 |
| HEVC 的 `verify-<段名>-hw<n>` 记 `SKIP` | 该适配器是否报 HEVC Main/NV12（`CheckVideoDecoderFormat`）、能不能按这个编码尺寸建解码器；原因行里带适配器名、阶段与返回值 |
| HEVC 的 `verify-<段名>-hw<n>` 报 PSNR 低于下限 | 码流与 `.yuv` 源图样是否同一段（目录是否混了别的构建）、该帧的 QP 与 `VpcPsnrFloor` 的取值；`INFO` 行里三个平面的读数 |
| HEVC 的 `verify-<段名>-hw<n>` 报帧号与 `HPHE_ERR` 字段 | 该帧的片头解析、POC、参考集与 DPB（`surface pool`、`DPB.Count` 一类说明一段超过 16 帧或参考没有推进）；`HRESULT` 说明解码器在 `DecoderBeginFrame`、`SubmitDecoderBuffers` 或 `DecoderEndFrame` 上被拒 |
| `-verify` 的 `-hw<n>` 报 `no D3D11_BIND_DECODER` | 该适配器的 DXVA 解码能力（`D3D11_DECODER_PROFILE_H264_VLD_NOFGT`）；MF 解码器在这块设备上没有用硬件解 |
| `verify-hw-decoders` `FAIL` | 各适配器的 `INFO` 行：建不起带视频标志的设备、解码失败还是缺段 |
| `-verify` 报告三份文件的字节数对不上 | `-save` 目录是否完整；`.264` 是否被别的工具重写过 |
| `selftest_hevc_<段名>_<n>` 报逐帧 CRC32 不同 | 该适配器的 HEVC 解码输出：裁剪尺寸、色度平面是否从编码高度那一行起；同一向量在别的适配器上的读数用来分辨是驱动还是码流 |
| `jpege-self-*` 报头不符 | 库的头模板（`venc_jpeg_hdr.c`）与生成脚本（`vencprobe_jpege_gen.py`）对同一组参数写的字节：失败行给出第一处不同的偏移与两边的字节，按它定位到 DQT、SOF0、DHT 或 COM 段 |
| `jpege-self-*` 报 `VpjMarkers` 不合格 | 拼接次序与末段补 EOI 的位置：熵编码段的段数、非末段的 RST 标记、EOI 是补了一次还是两次 |
| `jpege-self-*` 报 `VpjWicDecode` 失败 | 说明里的步骤名与 `HRESULT`：`DoesSupportTransform` 返回不支持时本机 WIC 的 JPEG 解码器不做三平面输出（判据不许改用 BGR 输出），`CopyPixels` 失败时看平面尺寸与缓冲长度 |
| `jpege-self-*` 报 PSNR 低于下限 | `INFO` 行三个平面的读数与下限：single 50.77、48.13、相同，parts3 36.38、33.75、33.89；明显低于这些读数说明码流内容错，接近下限说明解码器舍入（下限已留 1 dB 余量） |
| `-jpege` 整组 `SKIP`，原因写没有 `VEPU121-0..VEPU121-3` 节点 | `VideoJpege`、`VideoJpegeCores` 与四个核的上电行；`kmt: node …` 各行列出的名字与引擎类型 |
| `-jpege` 报 `tail (part 0): hardware did not write EOI …` | "末段 EOI 由硬件写"的推断不成立：失败行写补上 `FF D9` 后能解出且过下限（此时把库的 `VENC_JPEG_HW_WRITES_EOI` 改 0）或补了仍不过（另有原因，先看后面的失败行） |
| `-jpege` 报 `<n> byte(s) after EOI inside BsBytes` | `0x0D4 / 8` 不精确到字节：库的结果换算与拼接要去掉标记之后的字节 |
| `-jpege` 报 `rotation direction reversed` | 库的 `VENC_JPEG_ROT_FIELD_90` 与 `_270` 互换（失败行已写提示）；`INFO` 行里两种方向的 PSNR 用来确认 |
| `-jpege` 报 `R and B swapped` | 库的输入格式表里 BGRA/RGBA 两行的 `0x188` 掩码互换 R、B（失败行已写提示） |
| `-jpege` 只有 RGB 用例的亮度略低于下限、YUV 全过 | 硬件 RGB 转 YCbCr 的舍入：把 `INFO` 行的实际读数记下，调整 RGB 的余量 |
| `-jpege` 图样 A 的平面普遍在 40～45 dB | 硬件整数变换的精度：把实际读数记下，按实测调整上限（`VpjFloor` 的 45 dB） |
| `-jpege` 报某用例 `guard page of the output block … changed` | 该用例的字节数与输出容量：作业写出分配之外，先看同一用例的 `bytes` 与库的 `PartCap` |
| `jpege-bufful` 页错误、超时或护栏页变了 | 硬件没有守 `0x0D4` 的余量：停止大图用例，提交问题（附 `INFO` 行的 verdict、status 与 bs_bytes） |
| `jpege-log` 报 `the group's log holds "…"` | 那一行说明超时、页错误或复位发生过：先看同一组里哪一用例的读数异常 |
| `-jpegemc` 整组 `SKIP`，原因写 `only <n> JPEG core(s) found` | `VideoJpegeCores` 的取值与四个核的上电行：分段与四核同编至少要两个核；`kmt: node …` 各行列出实际找到的名字 |
| `-jpegemc` 报某图 `guard page of the output block … changed` | 该段 `INFO` 行的字节数与段容量 `cap`：作业写出了自己的段（起点 `start` + 字节数越过了下一段的起点或输出块末尾），先看这一段的 `0x0D4` 换算与拼接的段起点对不上没有 |
| `-jpegemc` 报 `tail (part <k>): <n> byte(s) after RST<k>` | `0x0D4 / 8` 不精确到字节：库的结果换算与拼接要去掉标记之后的字节（提交问题，附该段的字节读数与末 8 字节） |
| `-jpegemc` 报 `jpegemc-quad-same` 失败、写第一处差异 | 失败行里的核号：该核的 IOMMU 与清缓存开关（四个核同一 IP，码流应逐字节相同）；与该核 `jpegemc-quad-<k>` 自己的读数行对照 |
| `jpegemc-state` 报 `Done +<n>, want <m>` | 本组实际交给该核的作业数（各段 `INFO` 行的核下标）与该核 `Done` 的增量对不上：有提交没有被这个核启动（`segment <核号>` 一行核号取自节点名的序号，节点名对不上时另有 `INFO` 行） |
| `jpegemc-state` 记 `SKIP`，写版本与长度 | 驱动回的 `VIDEO_STATE` 比共享头这一版旧（四段不在出参里）：`gpudiag state` 的 `VIDEO_STATE` 版本与长度 |
| `-jdump` 报条目数不是 184 或某寄存器与库单测的表不符 | 打印值与库单测的写表期望逐项对照：先分是探针的输入（尺寸、行距、假地址）还是库的写表变了；对照 [编码寄存器库的测试](../../encode/jpeg/testing.md) 的表 |
| `reject-u6-*` 报 `no log line with "<片段>"` | 内核日志里本进程在单元 6 上的那一行与期望片段是否逐字相同（[作业校验](../../engine/validation/reference.md)第 2 节的原文；单元 6 的格式号行是 `format 1024 != 0x402 (JPEG encoder)`）；那一原因码是否已被本进程更早的一笔写掉（这一源按计数判的项报这一句说明计数证据也没有） |
| `reject-u6-*` 报该核的 `Reject` 没有加一或加了不止一 | 该核 `VIDEO_STATE` 段的 `Jpe<n>Reject`（`segment <段号>` 按节点名的序号取）：运行期间有没有别的进程在单元 6 上提交（加一以上）、提交是否到了校验（没到时查上下文的单元号与格式号） |
| `reject-u6-valid` `FAIL` | 前 20 笔拒绝之后该核的状态：同一核的复位行、`venc_jpeg_result` 失败行的判定与状态读数、输出块的护栏页 |
| `fault-u6-badaddr` 报没有页错误行 | `0xE02` 核实的地址是否真的没有映射；坏帧实际落的核与 `INFO` 行的核下标是否一致（行首 `video: jpe<n>` 的 n 是段号）；提交入口拒收时没有页错误行，改看拒绝行与该核的 `Reject` 计数（`INFO` 行的 verdict 与 bs_bytes） |
| `fault-u6-state` 报肇事核的计数不符（页错误那一路 `Fault`、`Reset` 各 1；拒收那一路 `Fault`、`Reset` 为 0、`Reject` 为 1） | 坏帧实际落的核与提交的核下标是否一致；其它核在同一时刻有没有别的提交或故障（每核一行的增量读数） |
| `fault-u6-state` 报肇事核的 `Fault`、`Reset` 增量不是各 1，或其它核的计数动了 | 坏帧实际落的核与提交的核下标是否一致；其它核在同一时刻有没有别的提交或故障（每核一行的增量读数） |

## 验证记录

电脑上（无本驱动）：

- `vencprobe_test`：`RESULT pass=257 fail=0 exit=0`。
- `-verify` 读开发板实测的 H.264 存盘目录（板上没有 MF 的 H.264 解码器、`.md5` 是 `md5 ` 之后为空的旧写法）：六段的 `-sw` 与四块硬件适配器的 `-hw0`～`-hw3` 全部 `PASS`、`verify-hw-decoders` `PASS`（`RESULT pass=32 fail=0`），`main_352x288` 第 0 帧 Y 31.74 dB、下限 28.65 dB，各硬件解码的 MD5 与软件解码相同。读开发板实测的 HEVC 存盘目录：五段在四块硬件适配器上全部 `PASS`（`hevc_1280x720` 第 0 帧 Y 30.88 dB，按图样 B 的下限 28.65 dB 判）。
- `-selftest`：`RESULT pass=14 fail=0 exit=0`，四段 H.264 每帧的 CRC32 与 `vdecprobe_vectors.h` 相同，两段 8 位 HEVC 向量在四块硬件适配器上每帧的 CRC32 与 `vdecprobe_hevc_vectors.h` 相同（段名 `hevc-main-320x240` 与 `hevc-main-1280x720`，每段每块适配器一项）；两项 JPEG 通过，库写的头与数据头逐字节相同，`jpege-self-single` 码流 1133 字节、PSNR Y 50.77、Cb 48.13、Cr 相同，`jpege-self-parts3` 码流 12055 字节、PSNR 36.38、33.75、33.89。
- `-dump`：`RESULT pass=121 fail=0 exit=0`，`7 segment(s), 74 frame(s), 99234 write-table entries and 962 address entries in total; hevc 6 segment(s), 46 frame(s), 65274 write-table entries and 690 address entries`；HEVC 每帧写表 1419 条、`0x3B4` 为 `0x001C0001`、`0x3B8` 为 `0x00222D40`，`hevc_4096x2304` 的 SPS level 180。
- `-dump -c`：与上一次生成的数组逐字节相同。
- 缺省组、`-fault` 与 `-h265e`：整组 `SKIP`，退出码 0；`-h265e -save` 不写文件。
- `-fill` 的用法错：`-h265e -fill 1ff`、`-h265e -fill zz`、`-h264e -fill 00`、`-h265e -rc all -fill ff` 各写一行原因并按用法退出（退出码 64）。
- `-h264e -rc all` 与 `-h265e -rc cbr1`：整组 `SKIP`（五项与一项），原因同上一行，退出码 0。`-rc cbr3` 写未知配置行、`-rc all -save <目录>` 写 `-rc` 与 `-save` 不能同给的一行，两者都按用法退出（退出码 64），后者的首行就是冲突那一行，不报 `-save needs -h264e or -h265e`。
- `-mcore`：整组 52 项 `SKIP`（两段参照与两次运行的各项），原因同缺省组那一行，退出码 0。`vencprobe.exe -h` 写 `vencprobe: unknown switch "-h"` 与用法，末行 `RESULT pass=0 fail=0 exit=64`，用法第一行有 `[-mcore]`。
- `-jpege`：整组 101 项 `SKIP`（98 个用例加 `jpege-repeat`、`jpege-bufful`、`jpege-log`），原因同缺省组那一行，退出码 0；`-jpege -save <目录>` 同样整组 `SKIP` 且不写文件。`vencprobe.exe -h` 的用法第一行有 `[-jpege]`；`-dump -save <目录>` 写 `vencprobe: -save needs -h264e, -h265e, -jpege or -jpegemc` 并按用法退出（退出码 64）。
- `-jpegemc`：整组 6 项 `SKIP`（三张大图加 `jpegemc-1080p-single`、`jpegemc-quad-same`、`jpegemc-state`；没有 quad-<k> 项），原因同缺省组那一行，退出码 0。`vencprobe.exe -h` 的用法第一行有 `[-jpegemc] [-jdump]`。
- `-jdump`：三项 `jdump-single`、`jdump-parts4` 与 `jdump-small` `PASS`，末行 `RESULT pass=3 fail=0 exit=0`；打印的值与寄存器库单测的写表期望逐项相同——头长 624、632 与 624，CRC32 `0x449F6981`、`0x433A5F1A` 与 `0xB2945DB6`，不分段的 `0x19C` `0x04407860`、`0x0F0` `0x00000008`，四段的 `0x0C0` 依次 `0x10000000`、`0x10088000`、`0x10110000`、`0x10198000`、`0x1AC` 依次 `0x0100FFD0`、`0x0100FFD1`、`0x0100FFD2`、`0x0000FFD3`，1280×720 一项的 `0x19C` `0x02D05060`、`0x0F0` `0x00000000`，每段 184 条、地址条目 3 条。这一组不访问 GPU，电脑与开发板同输出。
- `-verify`：用一段真实的 H.264 编码码流（320×240、三帧，由系统 MF 编码器生成，向量单测与解码探针的硬件解码组都用它）造一份 `-save` 格式的目录，`verify-mf`、`verify-…-sw` 与四块硬件适配器（三块 RTX 4070 SUPER 实例与一块 UHD 770）的 `-hw0`～`-hw3` 全部 `PASS`，每帧 MD5 与 PSNR 与软件模式相同，四块的输出纹理都是 `BindFlags 0x200`（`D3D11_BIND_DECODER`），`verify-hw-decoders` `PASS`；这一份目录只用于核对 `-verify` 自己的读取、切分与比对路径，不是编码器的输出。软件模式另用 176×144 的 I_PCM 码流核过：解出的帧与源码流里的样本逐字节相同（三个平面都是 99 dB），该码流在硬件解码器上解出的帧与它不同——I_PCM 与重复 `frame_num` 的码流不是硬件解码器的典型输入，`-verify` 的判据对象是编码器输出的码流。
- `-verify` 的 HEVC 段：目录里只有一份按 `-save` 格式写的 `.265`（`vdecprobe_hevc_vectors.h` 的 320×240 向量拼成整段，没有 `.yuv` 与 `.md5`）时，该段记 `FAIL` 并写出缺的文件名，其余四段记 `FAIL` 并写出缺的 `.265`；目录里一个 `.265` 都没有时只写一行 `INFO`、HEVC 部分不判。电脑上没有编码器输出的 HEVC 码流，解码路径由 `-selftest` 的两段证明。
- 没有本驱动时 `-verify` 的目录参数、`-hw` 与 `-save`/`-c` 的组合错误各按用法退出（退出码 64），原因行写英文。

开发板上：见"开发板测试"的各步；读数按第 1 步至第 5 步的顺序写入本节的下一段。编码核的 `0x000`、`0x02C` 与两组 IOMMU 的读数同时记入[编码内核](../../encode/kernel/README.md)与[电源与时钟](../../platform/power-clock/testing.md)。

开发板上的记录（`VideoEnable`、`VideoAv1`、`VideoEnc` 都是 1，探针在会话 0 运行）：

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 30.0.1117.2049 | `-reject -h264e`：`RESULT pass=39 fail=0`。命令缓冲的映射写 `INFO kmt: command buffer: the mapping is queued: nt=0x00000103 va=0x10000 paging_fence=7001 (later queued mappings are not written)`，探测块与数据缓冲同样按排队处理；`reject_short_priv` 一步读到 559 字节日志（1 次）；`reject_format` 命中内核原文；H.264 六段各项通过。 |
| 2026-11-17 | 30.0.1117.2049 | `-fault`：2 项通过，内核日志有注入的页错误与引擎复位。`-h264e` 运行 1.5 秒后结束进程：内核没有超时与复位。 |
| 2026-11-17 | 30.0.1117.2049 | `-h265e -save`：`RESULT pass=17 fail=4`。`h265e_hevc_176x144-qp` 读到平均 QP 17.88（设定 26）、`h265e_hevc_1280x720-qp` 读到 28.12（设定 30），读数正好等于设定 QP × 画面内实际 8×8 块数 ÷ 按编码块对齐后的块数（[推断] 硬件只累加画面内的块，探针的除数按对齐尺寸算）；`h265e_hevc_176x144-determinism`、`h265e_hevc_1280x720-determinism` 两遍码流的字节数不同（1220 对 1111、3629055 对 3632915）。 |
| 2026-11-17 | 30.0.1117.2049 | 电脑上 `-verify`（只存了 HEVC 五段）：176×144、1920×1080、1918×1078、4096×2304 四段通过；1280×720 一段 `frame 0 gives psnr y 30.88 u 31.30 v 31.31 at qp 30, the floor is 33.00 on every plane`。 |
| 2026-11-17 | 30.0.1117.2049 | `-h264e -rc all`：3 项通过，`rc_h264_cbr1`、`rc_h264_cbr4` 的码流比目标少 10.9%、26.1%。`-h265e -rc all`：2 项通过，`rc_h265_cbr1` 少 10.4%；`rc_h265_cbr2`、`rc_h265_cbr4` 的 QP 和低于按 32640 块算的下限（读到 324000 = 10 × 32400，与上面 QP 的读数同一种情况）。 |
| 2026-11-18 | 30.0.1118.6 | `-reject -h264e -save`：`RESULT pass=41 fail=0`，比上一包多出的 `h264e-main_352x288-inter`、`h264e-high_1280x720-inter` 两项都通过。 |
| 2026-11-18 | 30.0.1118.6 | `-h265e -save`：`RESULT pass=22 fail=0`；五段的 `-qp`、五段的 `-determinism` 与 `h265e_hevc_1280x720-inter` 都通过。`hevc_1280x720` 的 IDR 672251 字节，九个 P 帧 4128～8648 字节。 |
| 2026-11-18 | 30.0.1118.6 | H.264 与 HEVC 存进同一个目录，电脑上 `-verify`：`RESULT pass=52 fail=0`。 |
| 2026-11-18 | 30.0.1118.6 | `-h265e -fill 00` 与 `-h265e -fill ff`：两次各 `RESULT pass=22 fail=0`，五段码流逐字节相同。 |
| 2026-11-18 | 30.0.1118.6 | `-h264e -rc all`、`-h265e -rc all`：各 5 项通过。CBR 三档（1、2、4 Mbit/s）最后一个码率窗口（第 180～269 帧）的误差：H.264 −0.9%、+1.9%、+4.5%，HEVC +4.0%、+3.5%、+3.1%；整段误差都在 ±1.3% 之内；帧 QP 都没有顶到上下限。HEVC 每帧的 `INFO` 行是 `blocks 32400 lib_blocks 32400`。 |
| 2026-11-18 | 30.0.1118.2232 | `-mcore`（`VideoEnc1` = 1）：`RESULT pass=51 fail=1`。两段参照、四段 `match`（两个编码核编出的码流与参照逐字节相同）、两次运行的 `errors` 与 `pair` 都通过；第 1 次运行 `TEST mcore-1-dispatch FAIL EncStart +19 Ve1Start +1, expected +10 +10`，第 2 次运行 +10、+10 通过。原因：先提交的小画面一路在另一路的写表准备好之前已编完，两个核都空闲时分派取编码核 0；探针要改为每次运行先连续提交一个上下文的全部帧。`VideoEnc1` 不设时整组 `TEST mcore SKIP Ve1Node is 0`，`RESULT pass=0 fail=0 exit=0`，满足。 |
