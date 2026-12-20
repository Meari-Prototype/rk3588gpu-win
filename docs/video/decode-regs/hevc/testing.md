# HEVC 的测试

- 文档号：`VID-REG-HEVC`。

本文件写 HEVC 解码寄存器库的主机单测覆盖的项、当前结果与开发板验证的状态。算式的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)。

## 主机单测

三个可执行文件，只在 x64 注册，不需要设备：

| 程序 | 覆盖的项 |
|---|---|
| `vcodec_hevc_test` | 参数段寄存器的划分与字段位宽、参考 POC 与有效位、POC 高位、地址标志集合、格式号 0；缓冲布局的尺寸界、CTB、10 位字节宽、行距与对齐高度、私有表四段与码流长度；CABAC 表的生成与总长；SPS/PPS 格的字段、tile 的三种算法与边界；缩放表的布局、缺省表、DC 项与扫描往返；参考与 POC 的选取、错误参考、缺失参考与 POC 高位；入口的写表、码流补零、拒绝路径与超时分档 |
| `vcodec_hevc_rps_test` | 片头解析与参考集表：IDR、用 SPS 下标、显式、显式且预测、长期参考、防竞争字节、位数核对（SPS 下标时填 0 与下标位数都通过，填 3 拒绝；显式集合填 0 拒绝）；还原本帧集合、反推被预测的集合（比较用于本帧的子序列，含 DPB 缺 StFoll 的两例与不缺的对照）、长期参考配对（Foll 长期项缺失通过、带 MSB 的锚点按完整 POC 定位、`DeltaPocMsbCycleLt` 的累加、用于本帧的显式项找不到时拒绝）、IDR 帧留有 POC 等于当前帧的项时整张表为 0 |
| `vcodec_hevc_vectors_test` | 真实输入：`vdecprobe -dump -c` 的三段码流（hevc-main-320x240、hevc-main-1280x720、hevc-main10-320x240，共 22 帧）逐帧重建库的输入，写表、私有表三段与出参逐字节相同；第一段 IDR 与第一个 P 帧的参数段、地址段逐字段核对；同一批帧上的两组变体（SPS 下标时位数改填 0、参考与当前表面布局不同） |

### 入口的用例

- 320×240、CTB 64 的 IDR 与第一个 P 帧：写表逐条与手算值核对偏移、值与地址标志；两帧都不带缩放表，写表 163 条、地址条目 50 条。
- 同一 P 帧打开缩放表：写表 164 条、地址条目 51 条，reg180 写缩放表段地址，reg012 的 `scanlist_addr_valid_en` 为 1。
- 码流：IDR 与 P 帧各一个片段（三字节起始码），`reg016` 为 `align(长度, 16) + 64`；代码流长度到补齐长度的字节清 0，补齐之后不动。
- 拒绝：输入、图像参数、写表指针、表面表、片表、码流指针为空；容量不足；`chroma_format_idc` 0、2、3；`separate_colour_plane_flag` 为 1；两个位深不同、位深 9；`CurrPic` 的 `bPicEntry` 为 `0xFF` 与 `0x7F`；`wBadSliceChopping` 为 1；片越出码流；没有起始码；NAL 类型 32；第一个片段标志为 0；参考集位数不符；当前表面没有分配、行距 336、对齐高度 248、位深 10（输出为 320、240、8 位，以 `CUR_PIC` 拒绝，字段 `CurrPic.Index7Bits`、`CurrPic.Stride`、`CurrPic.HeightAligned`、`CurrPic.BitDepth`）；片段之外有字节、开头有字节、片段之间有间隙与重叠；缩放表打开而没有量化矩阵；tile 超过 20 列与 22 行；宽 56 与 8200、CTB 128、行距 310、对齐高度 230；地址落在预留区时本地核对拒绝。
- 超时：320×240、1920×1024 与 1920×1040（CTB 64，高按 16 对齐不变；按 CTB 对齐会是 1088）写 `0xefffff`，1920×1080（高按 16 对齐为 1088，恰等于第一档的上界）与 4096×2160 写 `0x2cfffff`，4096×2304 写 `0x4ffffff`，8192×4352 写 `0xffffffff`；输入给 1 时写 1。
- 统计段：reg270 为 `0x311300FF`。
- 参考表面的布局：P 帧的参考行距 336、当前 320 时出表，`MissingRefs` 为 1，reg132 为当前帧；参考层用真实向量段头的取值（当前 768、256、8 位，参考行距 1280、对齐高度 768、位深 10 各一个）核对 `MissingRefs`、有效位与错误参考。
- 寄存器字段的上界：布局层对行距 16 × 0x10000 返回 `STRIDE`，对行距 16 × 0xFFFF、对齐高度 4352 返回 `HEIGHT_ALIGN`；入口对行距 16 × 0x10000 返回 `LAYOUT`，字段 `stride`。
- 写表放不下：参考层在已有 383 条的表上追加，出参 `Field` 为 `header.count`、`Value` 为 384、`Reg` 为 `0x104`（reg065，第 385 条）、`SubCode` 为 4（`COUNT`），条目数回到 383。

### 真实输入的用例

- `vcodec_hevc_vectors_test` 按 `vcodec_hevc_vectors_data.h` 重建表面表、码流、DXVA 两结构、片表、私有表四段、行缓冲与预留区，逐帧调 `vcodec_hevc_build`；写表、SPS/PPS、参考集与缩放表三段、出参（pps_id、写了哪些参考集项、缺失参考、片数）与数据文件逐字节相同。
- 三段向量共 22 帧：hevc-main-320x240（8 帧，IDR 与 P，CTB 32，8 位）、hevc-main-1280x720（8 帧，每帧 2 片，CTB 64，8 位）、hevc-main10-320x240（6 帧，CTB 32，10 位）。
- 每段逐帧核对之后再运行两组变体：hevc-main-1280x720 有 7 个短期集合，探针在它的 P 帧上把 `wNumBitsForShortTermRPSInSlice` 填为下标位数 3，改填 0 后写表与参考集表段仍与数据文件相同；第 1 帧把各参考表面的行距加 64，这些参考记进 `MissingRefs`、错误参考退到当前帧，当前表面的行距、对齐高度、位深各改一次时以 `CUR_PIC` 拒绝。
- 第一段 IDR 与第一个 P 帧另逐字段核对参数段与地址段（偏移、值、地址标记）：手算依据写在用例注释里，行的地址取 0x2000C000 加十类行缓冲偏移，私有表三段的地址取 0x20001000 加各段偏移。

### 当前结果

- 上面列出的参考集反推比较用于本帧的子序列、Foll 缺失、MSB 锚点、位数填 0 与表面布局的用例还没有运行，下面是加入它们之前的结果。
- `meson test`（x64）：`Ok: 140 Fail: 0 Skipped: 1`，其中 `rkvcodec_hevc`、`rkvcodec_hevc_rps` 与 `rkvcodec_hevc_vectors` 都通过。
- `vcodec_hevc_test` 的单测程序输出 `vcodec_hevc: all passed`；`vcodec_hevc_vectors_test` 输出 `vectors: 3 segments, 22 frames` 与 `vcodec_hevc_vectors: all passed`。
- H.264 与 VP9 的单测条数与结果与加入 HEVC 之前相同。

## 探针的 D3D11 一侧在电脑上的核对

解码探针 `vdecprobe -d3d11dec` 的 HEVC 三项经 D3D11 视频接口交这一库同样的输入：每帧的 `DXVA_PicParams_HEVC`、`DXVA_Slice_HEVC_Short` 片表与只含这一帧片段 NAL 的码流，取自 `-hevc` 组用的同一份向量头，期望也是同一份逐帧 CRC32（10 位按 P010 的 16 位小端字节）。这一侧先在电脑上两块显卡核对过，开发板上 D3D11 一侧与直接提交一侧结果不同时，问题在 D3D 用户态驱动的接口层（缓冲集合、片的重排与码流起点、表面号表、P010 转换），不在探针的 DXVA 填法与码流排法。

| 日期 | 显卡 | 结果 |
|---|---|---|
| 2026-11-14 | NVIDIA GeForce RTX 4070 SUPER（`-anyadapter`） | `dec_hevc_array`、`dec_hevc_separate`（两段 8 位各 8 帧，Main/NV12，17 层数组与每帧单层纹理两种排法）、`dec_hevc_main10`（6 帧，Main10/P010）PASS，22 帧的 CRC32 与 `-hevc` 的参照逐帧相同 |
| 2026-11-14 | Intel UHD Graphics 770（`-anyadapter -Luid`） | 同上，22 帧相同 |

探针各项的判据与判读见 [解码探针的测试](../../testing/vdecprobe/testing.md) 的 `-d3d11dec` 一节。

## 开发板

探针直接提交（`vdecprobe -hevc`）解三段 22 帧（Main 320×240 与 1280×720 各 8 帧、Main10 320×240 6 帧），每帧显示帧的 CRC32 与电脑上的参照相同，10 位按 P010 的排法比。D3D11 视频接口一侧的 HEVC 项（`-d3d11dec` 的 `dec_hevc_*`）还没有在开发板上通过：见下表 `vdecprobe -d3d11caps`、`-d3d11dec` 一行。

| 日期 | 驱动包与程序 | 结果 |
|---|---|---|
| 2026-11-11 | 30.0.1111.1352；`vdecprobe -hevc`（ARM64 与 x64） | 两个架构三段 22 帧都 PASS，`video_jobs` 的 `done` 各加 22，`fail` 与 `timeout` 不变；内核日志没有超时、页错误与引擎复位 |
| 2026-11-14 | 30.0.1114.1203；`vdecprobe -hevc`（ARM64 与 x64） | 同上：两个架构 22 帧都 PASS（`RESULT pass=28 fail=0`），`video_jobs` 的 `done` 各加 22；内核日志 E 0、超时 0、页错误 0、引擎复位 0 |
| 2026-11-14 | 30.0.1114.1203；`vdecprobe -d3d11caps`、`-d3d11dec`（三个架构） | 未验证：D3D11 视频接口一个解码 profile 都不报（`GetVideoDecoderProfileCount = 0`），各项 FAIL 或 SKIP，`video_jobs` 不增加。原因在能力一侧：内核 `0xE08 VIDEO_STATE` 回第 2 版（`size=104 ver=2`），能力判据只收第 1 版，汇总行为 `reported=[] not-reported=[H.264:node-unavailable;HEVC Main:node-unavailable;…]` |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-HEVC[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/vcodec_hevc*`、`mesa:src/rockchip/vcodec/vdpu381_hevc_regs.h`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-HEVC:direct` | — |
| `d3d11dec` | 切片 | `VID-REG-HEVC:d3d11dec` | — |

- `VID-REG-HEVC:d3d11dec` 与 AV1、H.264、VP9 的同名切片共用 `Share = 'vdec-d3d11dec'`，同批只运行一次 `vdecprobe -d3d11dec`（开发板实测 16.3 s，预算 30 s），各片只判本格式的项。