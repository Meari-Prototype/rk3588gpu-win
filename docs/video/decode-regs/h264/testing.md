# H.264 的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `rkvcodec_h264` | CABAC 表与私有表初始化（另按 H.264 的 m、n 核对 8x8 变换用到的上下文）、SPS/PPS 格、缩放表、初始参考表与 RPS、图像级寄存器与入口 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录>` |
| `rkvcodec_h264_vectors` | 解码探针 `-dump -c` 导出的真实输入逐帧重建，写表与 SPS/PPS 格逐字节核对；按参考实现手算的码流排法、帧间参考、High 档与缺省缩放表 | 同上（两组都在 `rkvcodec` 套件里，`-Suites rkvcodec` 只运行本目录的单测） |

`rkvcodec_h264` 的用例在 `src/rockchip/vcodec/vcodec_h264_test.c`，只包含本目录的头与静态库，不访问设备、不建窗口。运行结果应为 `vcodec_h264: all passed`；失败时逐条打印 `FAIL 文件:行: 说明`，末行为 `vcodec_h264: N failure(s)`。

### 图像级寄存器与入口

期望值按 [reference.md](reference.md) 第 8 节的表手算。主用例是 176×144 的 IDR 关键帧：行距 192、码流 16 字节、私有表 0x10500000、行缓冲 0x10600000、当前表面 0x10700000 与 colmv 0x10710000，预留区取开发板实测的 `[0x200000, 0x10200000)`。写表为 164 条、地址条目 51 条，逐条核对偏移、值与地址标志。

| 项 | 输入 | 期望 |
|---|---|---|
| 表头 | 上述关键帧 | magic `'WKGR'`、版本 1、单元 1、格式 1、标志 0、条目数 164 |
| 公共段 | 同上 | 23 条，`0x024` 为 1，`0x030` 为 `0x182`，`0x034` 为 `0x01048201`（IDR 位为 1），`0x068` 为 `0x800FFFEF`，`0x080` 为 `0xefffff` |
| 参数段 | 同上 | 49 条，当前 POC 与三十二个场 POC 全 0，参考信息 0 |
| 地址段 | 同上 | 70 条；码流 0x10400000、当前表面 0x10700000、colmv 0x10710000；行缓冲十类按 [common/reference.md](../common/reference.md) 第 3.3 节表次序（reg139、133、134、136、137、140、141、135、138、142）的块内偏移为 0、4224、5376、5568、6144、7296、8448、10560、10752、11328；SPS/PPS 0x10501000、RPS 0x10505000、缩放表 0x10506000、CABAC 0x10500000 |
| POC 高位 | 同上 | 四个参考寄存器都是 `0x33333333`（参考全空，都填当前帧），当前图为 0 |
| 统计段 | 同上 | 17 条，`0x400` 为 `0xB`，`0x404` 为 1，`0x438` 为 `0x311300FF` |
| 地址条目 | 同上 | 51 条 `Flags` 的 bit0 为 1；保留的 `0x23C`～`0x27C`、`0x280`、`0x288` 是普通值 0 |
| 内核自管 | 同上 | `0x028`、`0x02C`、`0x380`、`0x41C`、`0x424`～`0x430` 不出现 |
| 分段条数 | 同上 | 公共 23、参数 49、地址 70、POC 高位 5、统计 17 |
| 升序 | 同上 | 条目按偏移严格升序，不重复 |
| P 帧的参考 | 当前帧是表面 2，参考表的前两项是非空，其余为空；槽 0 顶场使用、colmv 有效，槽 1 按场编码、底场使用、colmv 有效 | 参考信息 reg099 为 `0x00000D0A`，reg100～102 为 0（空槽的 8 位全 0）；槽 0 用表面 0，槽 1 起用表面 1；colmv 同下标；POC 高位全 0；`0x034` 的 IDR 位为 0 |
| P 帧逐条 | 同上 | 164 条与 IDR 的期望表逐条相同，除 `0x034`、reg099～102、reg164～179、reg181～196 与 POC 高位 |
| 场图 POC 高位（底场） | 场图、底场，`CurrFieldOrderCnt` 为 10 与 11，一个按场编码、只标顶场使用、colmv 有效的参考 | 四个参考寄存器都是 `0x10101010`（顶场位 0、底场位 1），当前图 `0x330` 为 1，`0x104` 与 `0x108` 为 10 与 11；reg099 为 `0x0000000B`，reg164 与 reg181 用该参考的亮度与 colmv 地址 |
| 场图 POC 高位（顶场） | 同一组输入，`CurrPic.AssociatedFlag` 为 0 | 四个参考寄存器仍是 `0x10101010`，当前图 `0x330` 为 0 |
| MBAFF | 帧图，`frame_mbs_only_flag` 为 0、`MbaffFrameFlag` 为 1，参考表全空；176×160（帧的宏块行数须为偶数），对齐高度 160 | `0x030` 为 `0x180`（colmv 压缩位为 0）；四个参考寄存器都是 `0x33333333`，当前图 `0x330` 为 0；SPS 格的高度为 5（10 行折半） |
| 场编码的帧高为奇数 | 176×144（9 行），`frame_mbs_only_flag` 为 0 | 码 20（`FIELD_HEIGHT`），`Field` 为 `wFrameHeightInMbsMinus1`，值 8 |
| 错误参考 | P 帧，当前 `frame_num` 5、表面 3；参考槽 0～3 是表面 0、1、2、4，`FrameNumList` 为 2、3、7、4，槽 3 标为 non-existing | `0x210`（reg132）是表面 1 的亮度地址（小于 5 的最大者 4 是 non-existing 帧，跳过），`0x054`（reg021）为 `0x4` |
| 错误参考与加权预测 | 同上，`weighted_pred_flag` 为 1；再改回 0 并去掉 non-existing 标志 | 前者 reg132 不变、reg021 为 `0x6`；后者 reg132 是表面 4、reg021 回到 `0x4`（每帧重新判定） |
| IDR 之后的第一个 P | 当前 `frame_num` 1，唯一的参考 `frame_num` 0 | reg132 是当前帧，reg021 为 `0x6`（MPP 的已选值从 0 起，`frame_num` 0 不选） |
| 表面地址为 0 | 当前帧亮度为 0；当前帧 colmv 为 0；参考表面 5 亮度为 0；表面 5 colmv 为 0 且 `ColmvValid` 为 1 | 码 21（`ADDR`），`Field` 依次为 `surfaces[].luma`、`surfaces[].colmv`、`surfaces[].luma`、`surfaces[].colmv`，值为表面下标 0、0、5、5；`ColmvValid` 为 0 时 colmv 为 0 通过 |
| 码流填充段 | 码流 13 字节、`StreamCapacity` 16：填充段全 0；偏移 14 为 `0xAA`；偏移 13～15 为 `00 00 01`；容量 15；容量 0 而填充段非 0 | 依次为通过（`0x040` 为 16）；码 23（`STREAM_PAD`）、`Field` 为 `stream.pad`、值 14；码 23、值 15；码 22（`STREAM_CAP`）、`Field` 为 `stream.capacity`、值 15；通过（容量为 0 时不读填充段） |
| 超时阈值 | 1280×720、1920×1080（SPS 高 1088）、1920×1072、1904×1088、2560×1440、输入 `TimeoutThreshold` 为 1 | 依次为 `0xefffff`、`0x2cfffff`、`0xefffff`、`0x2cfffff`、`0x2cfffff`、1；1920×1088 恰等于第一档的上界，按"小于"落在 4K 档；1904×1088 的宽按 64 对齐为 1920，同落在 4K 档 |
| 私有表 | 关键帧，`Qmatrix` 为空 | SPS/PPS、RPS 与缩放表三段与直接调用各自写函数的字节相同；CABAC 段未被入口改写 |
| 输入结构为空 | `In` 为空 | 码 18，`Field` 为 `in` |
| 图像参数为空 | `Pic` 为空 | 码 3，`Field` 为 `pic` |
| 私有表指针为空 | `PrivCpu` 为空 | 码 2，`Field` 为 `priv.cpu` |
| 表面表为空 | `Surfaces` 为空 | 码 13，`Field` 为 `surfaces` |
| 片表为空 | `Slices` 为空或片数为 0 | 码 11，`Field` 为 `slices` |
| 码流指针为空 | `StreamCpu` 为空 | 码 9，`Field` 为 `stream.cpu` |
| 行距不对齐 | 行距 200 | 码 14，`Field` 为 `output.stride`，值 200 |
| 高度不对齐 | 对齐高度 100 | 码 15，`Field` 为 `output.height`，值 100 |
| 行距偏小 | 行距 176（16 的倍数，小于 `align(176, 64)` = 192） | 码 14，`Field` 为 `output.stride`，值 176 |
| 高度偏小 | 对齐高度 128（16 的倍数，小于编码高度 144） | 码 15，`Field` 为 `output.height`，值 128 |
| 行距超出 reg018 | 行距 16 × 0x10000 | 码 14，`Field` 为 `output.stride`，值 `0x100000` |
| 行距、对齐高度为 0 | 行距 0；对齐高度 0 | 码 14，`Field` 为 `output.stride`；码 15，`Field` 为 `output.height`；值都是 0 |
| 本地核对的出参 | 当前表面地址 `0x00800000`（开发板实测的预留区之内） | 码 17，`Field` 为 `entry.value`；`Reg` 为 `0x208`（reg130），`SubCode` 为 11（`IOVA_RESV`） |
| 成功时的出参 | 各通过的用例 | `Reg`、`SubCode` 为 0 |
| 片被切开 | `wBadSliceChopping` 为 1、2、3 | 码 12，`Field` 为 `wBadSliceChopping`，值为该取值 |
| 片的位置超出码流 | `BSNALunitDataLocation` 为 16 | 码 10，`Field` 为 `slice[0].BSNALunitDataLocation`，值 16 |
| NAL 头超出码流 | 位置 13，其后是 `00 00 01` | 码 10，值 13 |
| 布局拒绝 | 宽 16 | 码 16，`Field` 为 `width`，值 16 |
| 色度不支持 | `chroma_format_idc` 为 2 | 码 4，`Field` 为 `chroma_format_idc`，值 2 |
| 继续标志为 0 | `ContinuationFlag` 为 0 | 码 8，`Field` 为 `ContinuationFlag`，值 0 |
| 本地核对 | 当前表面为 0x00800000，落在预留区 `[0x200000, 0x10200000)` | 码 17，`Field` 为 `entry.value`，值为该地址 |
| 片表之外的片（之前） | 32 字节里两帧：IDR 片在 0、P 片在 16（都是四字节起始码），片表只给 P 片 | 码 19，`Field` 为 `stream.extra_slice`，值 1（IDR 片的 `00 00 01`） |
| 片表之外的片（之后） | 同一缓冲，片表只给 IDR 片（`SliceBytesInBuffer` 为 16，再测一次为 0） | 码 19，值 17（P 片的 `00 00 01`） |
| 两帧都在片表 | 同一缓冲，片表给两片 | 通过（入口只查覆盖范围之外） |
| 片前的参数集 | AUD、SPS、PPS 之后是唯一的 IDR 片（三字节起始码，偏移 22），末尾补零 | 通过；`0x034` 为 `0x01048201` |
| 两个片按 MPP 排法 | 两个 IDR 片各 8 字节、`00 00 01` 开头、首尾相接，码流 16 字节 | 通过；`0x040` 为 16 |
| 原因码短名 | 各原因码 | `STREAM_NULL`、`SLICE_CHOP`、`LAYOUT`、`WTAB`、`INPUT_NULL`、`STREAM_EXTRA`、`FIELD_HEIGHT`、`ADDR`、`STREAM_CAP`、`STREAM_PAD`；未知码为 `?` |

- 预留区 `[0x200000, 0x10200000)`、行距与图像尺寸取开发板实测与探针的尺寸：176×144 的行距 192 是宽度按 64 对齐的结果。
- 地址都取预留区之外、`0xFFE00000` 之下；本地核对的正例说明整份写表能通过内核的规则，反例说明入口在出表前就拒绝。
- 场图的两条用例用同一个参考（表面 1 按场编码、colmv 有效），核对参考信息位、参考地址与 colmv 地址随场标志不变；MBAFF 的行缓冲与 colmv 的大小在 `vcodec_layout_test.c` 的 `test_mbaff`，见 [common/testing.md](../common/testing.md) 第 3 节的布局用例。
- 片被切开的三个取值 1～3 是 DXVA 的 `wBadSliceChopping` 在标准里仅有的非 0 取值 [SDK: um\dxva.h:807-812]。
- 首个片的 NAL 头用四字节起始码 `00 00 00 01`，类型 5（IDR）与类型 1（非 IDR）各测一次；另有一个有效 IDR 用三字节起始码 `00 00 01`，判定与四字节相同。

### 真实输入

`vcodec_h264_vectors_test.c` 按 `vcodec_h264_vectors_data.h` 的数组逐帧重建库的输入：两种尺寸的 I_PCM 码流与四段 Media Foundation 向量（Baseline、Main、High（CAVLC、8x8 变换、每帧四片）、带 B 帧的 Main），共 17 帧。数组由解码探针 `vdecprobe -dump -c` 生成，不要手改；探针改了码流的排法或写表之后重新生成（见[解码探针的测试](../../testing/vdecprobe/testing.md)的 `-dump` 一节）。每帧的写表与 SPS/PPS 格与数组逐字节相同，另核对下表各项。期望值按参考实现手算，出处写在用例的注释里（MPP 的 VDPU34x/381 H.264 与主线 `rkvdec-vdpu381-h264.c`）。运行结果应为 `vectors: 6 segments, 17 frames, 5 inter-frame cases, 1 high-profile case` 与 `vcodec_h264_vectors: all passed`。数组里每帧 DXVA 结构的 `UsedForReferenceFlags` 与有效参考一致、`NonExistingFrameFlags` 为 0，初始参考表的规则对它们的结果不变；reg132 与 reg021 随错误参考的判定变化，数组按库的现行输出生成。

| 项 | 输入 | 期望 |
|---|---|---|
| 码流排法 | 17 帧 | 片 0 在偏移 0，各片首尾相接，最后一片结束处是码流长度；`0x040` 是码流长度按 16 对齐，`0x200`、`0x204` 是码流起点（地址条目） |
| 每帧码流长度 | 四段向量 | Baseline 561、1032、1020；Main 298、261、247；High 1806、1016、1183；带 B 帧的 Main 346、398、27、263（按向量里各片 NAL 的边界手算：每片 3 字节起始码加 NAL 头到下一个起始码的字节数） |
| P 帧的参考 | Baseline 第 1、2 帧，High 第 1 帧 | `0x034` 为 `0x00048201`；`0x18C` 为 `0x0E`、`0x190`～`0x198` 为 0；十六个参考地址与 colmv 地址都是参考表面（第 1 帧表面 0，第 2 帧表面 1）；当前 POC 2 或 4，参考 POC 0 或 2，其余参考 POC 为 0；POC 高位 `0x320`～`0x32C` 为 0；RPS 的 P 表第 0 项 `0x10`、其余 0，第 2 帧的 frame_num 折算值第 0 项为 1；错误参考：第 1 帧（参考 `frame_num` 0）reg132 是当前帧表面 1、reg021 为 `0x6`，Baseline 第 2 帧（参考 `frame_num` 1）reg132 是表面 1、reg021 为 `0x4` |
| B 帧的参考 | 带 B 帧的 Main 解码顺序第 2 帧（POC 1，参考 POC 0 与 2） | `0x18C` 为 `0x0E0E`；第 0 槽用表面 0，其余各槽用表面 1；RPS 的 P 表 `0x11`、`0x10`，B0 表 `0x10`、`0x11`，B1 表 `0x11`、`0x10`；reg132 是表面 1（`frame_num` 1），reg021 为 `0x4` |
| B 帧之后的 P 帧 | 同一段第 3 帧（POC 3） | 参考信息与地址同 B 帧；RPS 的 P 表 `0x11`、`0x10`；reg132 是表面 1，reg021 为 `0x4` |
| 场编码与 MBAFF | `pcm-1920x1080` 第 0 帧（68 个宏块行）改 `frame_mbs_only_flag` 为 0，分别置 `field_pic_flag`（PAFF 顶场）与 `MbaffFrameFlag`（MBAFF 帧）；向量里没有隔行码流 | SPS 格的高度为 34（PicHeightInMapUnits），宽 120；`0x030` 为 `0x180`；colmv 为 2211840，与 MPP 的 `vdpu34x_h264d_setup_colmv_buf`（场高 544 按 64 对齐为 576、块布局乘 2）相同，不大于按帧高的旧算法 4177920；帧高改为 67 行时返回 `FIELD_HEIGHT` |
| High 档 | High 第 0 帧 | PPS 的 `entropy_coding_mode_flag` 为 0（这一段是 CAVLC），`transform_8x8_mode_flag` 为 1，`second_chroma_qp_index_offset` 为 0，缩放表使能位为 0，其后 32 位与 `0x2D0`（reg180）都是缩放表段的地址；缩放表段八张表全为 16；`0x030` 的 bit8（`scanlist_addr_valid_en`）为 1 |
| 缺省缩放表 | High 第 0 帧的输入改用 H.264 Table 7-3、7-4 的缺省表（之字形次序） | 缩放表段与 MPP 光栅次序的 `Default4x4Intra`、`Default4x4Inter`、`Default8x8Intra`、`Default8x8Inter` 逐字节相同；PPS 的缩放表使能位为 1 |
| 片头核对 | Main 第 0 帧（一片 298 字节）与 High 第 0 帧（四片 444、425、484、453 字节，`first_mb_in_slice` 0、75、150、225）的真实片头；各种改动：截到 149 字节、片表越过码流末尾、`first_mb_in_slice` 300、`slice_type` 10 与 3、IDR 里的 P 片、NAL 头错误、全 0 的片、四字节起始码、场图与 MBAFF、去掉第一片 | 好帧与截到 149 字节（已知查不出）为 0；其余逐项的错误位、片序号与缺失宏块数见 `test_slice_headers` |
| 长度与出错检测寄存器 | Main 第 0 帧交 298、149、160 字节，缓冲 1179 字节 | reg016 为 304、160、160；reg013 `0x01048201`、reg017 `0x3fff`、reg021 `0x6`、reg024 与 reg025 为 0、reg026 `0x800fffef` |

- High 段用 CAVLC 的原因：向量生成程序用的系统编码器（`mfh264enc.dll` 10.0.26100.9549）只在质量模式、质量与速度取 100 时打开 8x8 变换，这时出的 CABAC 码流连系统解码器也解不出来（关键帧整帧输出亮度 16、色度 128，CRC32 为 `0xD73B6B29`）。电脑上实测：同一设置改 CAVLC 时 8x8 变换照样打开，三帧都能解出源图样。CABAC 加 8x8 变换的组合因此没有板上向量；这一组合用到的 CABAC 上下文（ctxIdx 399～459）由 `rkvcodec_h264` 的 `test_table_8x8` 按 H.264 的取值核对。

### 其余组

CABAC 表、SPS/PPS 格、缩放表、初始参考表与 RPS 的用例与期望见 `vcodec_h264_test.c` 的 `test_table`、`test_table_8x8`、`test_spspps`、`test_scaling`、`test_rps_*`。`test_rps_gaps` 是 frame_num 跳号的六例（帧 P、帧 P 回绕、场 P、`pic_order_cnt_type` 为 0 与 1 的帧 B、type 0 的场 B），期望表在用例注释里按 H.264 8.2.4.2.1～8.2.4.2.5 手推：non-existing 帧进 P 表、按 FrameNumWrap 排序，RPS 的折算值写真实的 FrameNumWrap（回绕时 `0xFFFD`、`0xFFFE`、`0xFFFF`），只在 type 0 时不进 B 表。`test_rps_unused_entry` 核对 `UsedForReferenceFlags` 两位都为 0 的项不进任何一张表。`test_spspps` 另核对 SPS 的高度字段：帧编码 9 行写 9，176×160 的场编码与 MBAFF 写 5，1080i 写 34。位的布局见 [reference.md](reference.md) 第 2、3、5、7 节。`test_table_8x8` 的期望是 H.264 第 9.3.1.1 节上下文初始化各表的 m、n（transform_size_8x8_flag 的 399～401 与 8x8 块残差的 402～459 中取十个上下文，四张表各一遍），取自 [参考: ext-src/linux-mainline-video/drivers/media/platform/rockchip/rkvdec/rkvdec-cabac.c:449-509]；整张表与主线的 459 个上下文逐项相同，与 MPP 的 `rkv_cabac_table` 逐字相同 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/h264d/hal_h264d_com.c:16]。

## 开发板测试

本模块是纯逻辑，不直接访问设备。写表在开发板上的提交、启动与完成由解码探针与[作业执行与完成](../../engine/jobs/testing.md)的测试覆盖；本模块只保证产出的写表能通过内核的作业校验。没有可见画面：本模块不绘制任何内容。

- 写表确实原样到达单元：作业失败时内核从写表补写一次，每行 8 笔，形如 `D vdec: job N steps i-j/n: [窗口偏移] <- 值, …`（窗口偏移 = 寄存器号 + `0x100`）；正常完成的作业不写逐笔行，要核对写表时用 `vdecprobe -dump`。以下实测取自作业开始还逐笔写日志时的驱动包。开发板实测：176×144 I_PCM 关键帧的 164 条里，113 条非地址条目的偏移与值与电脑上 `vdecprobe -dump` 的同一帧逐条相同，51 条地址条目只差各块的基址。
- 判据：`vdecprobe -pcm` 的四帧 PASS 是本模块的写表第一次在单元上解出正确的输出；某帧 `last` 有 bit4（错误）或输出不同时，先用上一条的逐笔写值核对写表是否原样到达，再按[解码探针的判读表](../../testing/vdecprobe/testing.md)查寄存器与内存表。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-H264[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/vcodec_h264*`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-H264:direct` | — |
| `d3d11dec` | 切片 | `VID-REG-H264:d3d11dec` | — |
| `conf` | 切片 | `VID-REG-H264:conf` | — |

- `VID-REG-H264:conf` 跑 `vdecprobe.exe -h264conf C:\rock5t\tmp\h264conf`：一致性集里寄存器库还得接住的两类四段（单色 `HPCAMOLQ_BRCM_B`、`HPCVMOLQ_BRCM_B` 各 100 帧；10 位 4:2:0 `FREH10-1` 只有 I 切片、`FREH10-2` 含 B，1920x1088）。码流不内置，前提是把 JVT 一致性包解到那个目录、四个子目录各就各位。判据是四行 `TEST h264conf-<段名> PASS`、末行 `RESULT pass=<n> fail=0 exit=0` 与内核日志干净。现在寄存器库按能力之外拒绝这两类（`chroma_format_idc` 不是 1、`bit_depth_luma_minus8` 不是 0），探针写的是 SKIP 并照抄库里那句原因，本片因此还是红的：它盯的就是这两类接住没有。
- `VID-REG-H264:d3d11dec` 与 AV1、HEVC、VP9 的同名切片共用 `Share = 'vdec-d3d11dec'`，同批只运行一次 `vdecprobe -d3d11dec`（开发板实测 16.4 s，预算 30 s），各片只判本格式的项。