# JPEG 的测试

本文件写 JPEG 小模块两个主机单测的覆盖面、命令与输入期望。算式的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `rkvcodec_jpeg` | 霍夫曼派生表（表 K.3～K.6 的 BITS）、量化表转光栅（testorig.jpg 的两张 DQT）、原因码短名；码流解析（SOS 读取、SOF 逐段走读、码流尾）；表缓冲与 17 个寄存器；提交入口的端到端写表、出参与逐字段拒绝 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_jpeg_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_jpeg_test.exe` |
| `rkvcodec_vdpu121` | rkjpegd 的 118 个字段与 10 个整字寄存器逐个与期望相同，同一寄存器的字段不重叠、不越 32 位；两个整字 `0x00000141`（寄存器 14）与 `0x000000AB`（寄存器 30）用宏拼出，与推算值相同（用例 `case_jpgd_fields`、`case_jpgd_addr`、`case_jpgd_consts`）；同一程序另核 VDPU121，见[旧格式](../legacy/README.md) | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_vdpu121_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_vdpu121_test.exe` |

通过时末行分别为 `vcodec_jpeg: all passed`、`vcodec_vdpu121: all passed`，退出码 0；失败时逐条 `FAIL 文件:行: 说明`，末行 `vcodec_jpeg: N failure(s)` 或 `vcodec_vdpu121: N failure(s)`。单测只在 x64 构建目录里登记。

## 输入与期望

派生表一组的输入是 T.81 表 K.3～K.6 的 BITS，单测按 T.81 附录 K 另抄一份，不取库里的缺省表。期望值由参考脚本按派生算法独立计算，脚本另与 T.81 图 C.1、C.2、F.15 的 `MINCODE`、`VALPTR` 对四张表核过。

| 用例 | 输入 | 期望 |
|---|---|---|
| `case_huff_k3` | 表 K.3 的 BITS | `MinCode` = `0xFF80`、0、2、`0xE`、`0x1E`、`0x3E`、`0x7E`、`0xFE`、`0x1FE`、`0x3FE`、`0x7FC`、`0xFF8`、`0x1FF0`、`0x3FE0`、`0x7FC0`、`0xFF80`；`Acc` = 0、1、6、7、8、9、10、11、12、12、12、12、12、12、12、12 |
| `case_huff_k4` | 表 K.4 的 BITS | `MinCode[0]` `0xFFE0`、`[2]` 6、`[12]` `0x1FFC`、`[15]` `0xFFE0`；`Acc` = 0、3、4、5、6、7、8、9、10、11、12、12、12、12、12、12 |
| `case_huff_k5` | 表 K.5 的 BITS | `MinCode` = `0xFFFE`、0、4、`0xA`、`0x1A`、`0x3A`、`0x78`、`0xF8`、`0x1F6`、`0x3F6`、`0x7F6`、`0xFF4`、`0x1FF0`、`0x3FE0`、`0x7FC0`、`0xFF82`；`Acc` = 0、2、3、6、9、11、15、18、23、28、32、36、36、36、37、162 |
| `case_huff_k6` | 表 K.6 的 BITS | `MinCode[4]` `0x18`、`[14]` `0x7FC2`、`[15]` `0xFF88`；`Acc[13]` 41、`Acc[15]` 162 |
| `case_qtbl_raster` | libjpeg-turbo 测试图 testorig.jpg 的 DQT 表 0、表 1（Z 字形次序），由参考脚本从文件原样导出 | 表 0 的 Z 字形前 8 项 8、6、6、7、6、5、8、7，光栅前 8 项 8、6、5、8、12、20、26、31，光栅第 63 项等于 Z 字形第 63 项；表 1 的光栅前 8 项 9、9、12、24、50、50、50、50 |
| `case_reason_name` | 原因码 0～15、16、`0xFFFFFFFF` | 0～15 依次为 `OK`、`POINTER`、`COMPONENTS`、`BIT_DEPTH`、`SIZE`、`SAMPLING`、`OUTPUT`、`MULTI_SCAN`、`ALIGN`、`SCAN`、`SOS_PARAM`、`SOF`、`QTABLE`、`HUFFMAN`、`STREAM_TAIL`、`WTAB`；16 与 `0xFFFFFFFF` 为 `?` |

### 码流

码流一组的输入是 testorig.jpg（5770 字节）的前 623 字节，即 SOI 到 SOS 段末，由参考脚本从文件原样导出。单测拼出 5770 字节的缓冲：头部放在偏移 0，[623, 5768) 填 0 代替熵编码数据（全 0 里没有 `FF`，不影响往前找 EOI），[5768]、[5769] 为 `FF D9`；缓冲容量 5800 字节。期望值取自参考脚本对原文件的解析：SOS 在 609，SOF0 在 158。DXVA 一侧"未指定"的 `scanSize[0]` 为 0 时补 EOI 的位置取码流长度，即"去掉末尾两字节"一行。

| 用例 | 输入 | 期望 |
|---|---|---|
| `case_sos_parse` | `sos_parse(buf, 5770, 609)` | `Ls` 12、`Ns` 3、`Cs` 1、2、3，`TdTa` `0x00`、`0x11`、`0x11`，`Ss` 0、`Se` 63、`AhAl` 0，`EntropyOffset` 623 |
| `case_sos_reject` | `sos_parse(buf, 5770, 608)`；`(buf, 620, 609)`；`(buf, 5770, 5768)` | `SCAN` `sos.marker`（`Value` 为偏移 608、609 两字节的大端值）；`SCAN` `sos.length` 12；`SCAN` `pp.scan_offset` 5768 |
| `case_sof_walk` | `sof_walk(buf, 609)` | 1；`Marker` `0xC0`、`Precision` 8、`Nf` 3，(C,H,V) = (1,2,2)、(2,1,1)、(3,1,1) |
| `case_sof_walk` | 在偏移 2 插入 10 字节 `ff e1 00 08 ff c0 00 11 08 00`（一段 APP1，段长 8，内容含 `FF C0`），`sof_walk(buf', 619)` | 1；分量仍是 (1,2,2)、(2,1,1)、(3,1,1) |
| `case_sof_walk` | 缓冲从 SOS 起（`sof_walk(buf + 609, 0)`）；`sof_walk(buf, 600)`（走读越过 600） | 0；0 |
| `case_tail` | `tail(buf, 5770, 5800, 623, 5770)` | `DataEnd` 5770、`Appended` 0，缓冲不变 |
| `case_tail` | 去掉末尾两字节（长度 5768），容量 5800，`AppendAt` 5768 | `DataEnd` 5770、`Appended` 1；[5768] `FF`、[5769] `D9`，[5770, 5776) 为 0，[5776] 不变 |
| `case_tail` | 同上，容量 5769 | `STREAM_TAIL` `stream.capacity` 5776，缓冲不变 |
| `case_tail` | 长度 5776（EOI 之后接 6 个 0） | `DataEnd` 5770、`Appended` 0 |
| `case_tail` | 缺 EOI，`AppendAt` 600（小于熵编码段起点 623） | `STREAM_TAIL` `stream.tail` 600 |

### 表缓冲

表缓冲一组的期望取自参考脚本第 3 节（它按同一布局独立写出 1,280 字节并算 CRC-32，多项式 `0xEDB88320`）。`Sos` 用 testorig.jpg 解出的那份，`Pp` 的分量数为 3、量化表选择子为 0、1、1。testorig.jpg 的四张 DHT 与表 K.3～K.6 逐项相同（脚本第 3 节核过），T1 因此以 `Huff` 为 NULL 代替文件的 DHT。`Qm`、`Huff` 为 NULL 是 DXVA 一侧"主机不给表"的取值。

| 用例 | 输入 | 期望 |
|---|---|---|
| `case_tbl_write` T1 | `Qm` 的表 0、1 为 testorig.jpg 的两张 DQT，`Huff` NULL | CRC-32 `0xDBE88BCC`；16 位字 [0] 8、[64] 9、[128] 9；字节 [384..389] 128、255、0、0、2、0；[704..707] 0、1、2、3；[720..723] 1、2、3、0 |
| `case_tbl_write` T2 | `Qm`、`Huff` 都为 NULL | CRC-32 `0xFED8FA07`；16 位字 [0] 16、[1] 11、[64] 17 |
| `case_tbl_write` T3 | 单分量（`numComponents` 1，`TdTa[0]` 0），缺省表 | CRC-32 `0xDAEDD5CD`；[128, 1280) 里只有 [384, 480) 与 [704, 896) 有非 0 字节 |
| `case_tbl_write` T4 | Cr 用表 0（`TdTa` 依次 `0x00`、`0x11`、`0x00`），缺省表 | CRC-32 `0x8DB78E25`；[576..581] 与 [384..389] 相同 |

### 寄存器

寄存器一组（`case_regs`）的期望取自参考脚本第 4 节。三个 GPU 地址取 `StreamGpu` `0x10000000`、`TableGpu` `0x30000000`、`OutputGpu` `0x40000000`。R2～R5 的尺寸、采样、重启间隔、熵编码段起点与数据末尾是本机测试图的事实，由脚本从文件读出：Chromium 测试图 ycbcr-444.jpg（4:4:4）、ffmpeg 测试图 `fate-jpg/ticket267.jpg`（4:2:2，重启间隔 10）、`fate-exif/image_small.jpg`（4:2:2，高 225）。R6 是自造的单分量图。`restartInterval` 0 是 DXVA 一侧“不用重启间隔”的取值。

R1 的 17 个寄存器（偏移 `0x004`～`0x044`）依次为 `0x0000000C`、`0x01000000`、`0x009400E2`、`0x00002302`、`0x00100010`、`0x0000C000`、`0x00170B17`、`0x0000142F`、`0x30000000`、`0x30000180`、`0x300002C0`、`0x10000260`、`0x40000000`、`0x00000141`、0、`0x000000FF`、0。下表其余各行只列与 R1 不同的寄存器，17 个逐个比较。

| 用例 | 输入 | 期望 |
|---|---|---|
| R1 | testorig.jpg 4:2:0 → NV12：227×149、3 分量、重启间隔 0、行距 256、色度偏移 49152、`EntropyOffset` 623、`DataEnd` 5770 | 见上 |
| R1D | 同 R1，`restartInterval` 4 | 4 = `0x0003A302` |
| R2 | ycbcr-444.jpg 4:4:4 → NV12：99×99、行距 256、色度偏移 32768、`EntropyOffset` 333、`DataEnd` 1889 | 2 = `0x1B000000`、3 = `0x00620062`、4 = `0x00002305`、6 = `0x00008000`、8 = `0x0000062D`、12 = `0x10000140` |
| R3 | ticket267.jpg 4:2:2 → NV12：1280×720、重启间隔 10、行距 1280、色度偏移 983040、`EntropyOffset` 640、`DataEnd` 97462 | 2 = `0x19000000`、3 = `0x02CF04FF`、4 = `0x0009A303`、5 = `0x00500050`、6 = `0x000F0000`、8 = `0x00017A30`、12 = `0x10000280` |
| R4 | 同 R3 → YUY2：行距 2560、色度偏移 0 | 2 = `0x20000000`、5 = `0x000000A0`、6 = 0，其余同 R3 |
| R5 | image_small.jpg 4:2:2 → YUY2：400×225、行距 1024、`EntropyOffset` 10118、`DataEnd` 46095 | 2 = `0x21000000`、3 = `0x00E0018F`、4 = `0x00002303`、5 = `0x00000040`、6 = 0、8 = `0x00008C86`、12 = `0x10002780` |
| R6 | 单分量 64×48 → NV12：行距 256、色度偏移 16384、`EntropyOffset` 300、`DataEnd` 1000 | 2 = 0、3 = `0x002F003F`、4 = `0x00001100`、5 = `0x00000010`、6 = `0x00004000`、7 = `0x000B0507`、8 = `0x000002CC`、12 = `0x10000120` |
| R7 | 同 R1，`TdTa` 依次 `0x00`、`0x11`、`0x00` | 4 = `0x00003302`、7 = `0x00231117` |

4:2:0 带重启标记的测试图本机没有，R1D 用 testorig.jpg 加手填的重启间隔代替。

### 提交入口

入口一组由 `case_build_ok`、`case_build_reject` 与 `case_build_wtab_reject` 组成。公共 GPU 地址为 `StreamGpu` `0x10000000`、`TableGpu` `0x30000000`、`OutputGpu` `0x40000000`，输出格式除专门核对的用例外均为 NV12。成功用例逐个比较 17 条写表的偏移、值与标志，核地址标志正好在 `0x024`～`0x034` 五条，另核 1,280 字节表缓冲的 CRC-32 与三个出参。

| 用例 | 输入 | 期望 |
|---|---|---|
| testorig 端到端 | 前述 5,770 字节缓冲，容量 5,800；227×149、3 分量、8 位、选择子 0,1,1、`scanOffset[0]` 609、`scanSize[0]` 5161、分量号 1,2,3、重启间隔 0；文件的两张 DQT，`Huff` 为空；4:2:0、行距 256、色度偏移 49152 | `OK`；单元 5、格式 `0x300`、17 条，值等于 R1；表 CRC-32 `0xDBE88BCC`；`Gray` 0、`EntropyOffset` 623、`EoiAppended` 0 |
| 缺 EOI | 同上，但去掉末尾 `FF D9`，长度 5,768，`scanSize[0]` 为 0 | `OK`；`EoiAppended` 1；寄存器 8 仍为 `0x0000142F`；[5768..5775] 为 `FF D9` 加 6 个 0 |
| ycbcr-444 端到端 | Chromium 测试图全文件 1,889 字节，容量 1,920；99×99、选择子 0,1,1、`scanOffset[0]` 319、分量号 1,2,3；文件的 DQT、DHT；4:4:4、行距 256、色度偏移 32768 | `OK`；寄存器值等于 R2；表 CRC-32 `0x2B0B5D91`；`Gray` 0、`EntropyOffset` 333、`EoiAppended` 0 |

ycbcr-444.jpg 的全文件、两张 DQT 与四张 DHT 都由参考脚本原样导出为 C 数组，不手改。testorig.jpg 的头部与两张 DQT 同样由脚本导出。`Huff` 为空、`scanSize[0]` 为 0 与重启间隔 0 分别覆盖 DXVA 的缺省霍夫曼表、未指定扫描大小与不用重启间隔。

拒绝用例逐个核 `Code`、`Field`、`Value`；写表拒绝另核 `SubCode` 与 `Reg`。主要输入与期望如下，未列 `Value` 的字段取该字段的实际输入值：

| 输入改动 | 期望 |
|---|---|
| `numComponents` 2 / 4 | `COMPONENTS`，`pp.num_components`，2 / 4 |
| `bitDepth` 12 | `BIT_DEPTH`，`pp.bit_depth`，12 |
| 宽 15；高 4097 | `SIZE`，`pp.width` 15；`SIZE`，`pp.height` 4097 |
| `Sampling` 3 | `SAMPLING`，`sampling`，3 |
| 4:2:0 输出 YUY2；行距 224；色度偏移 32768 | `OUTPUT`，依次为 `output_format`、`output_pitch` 224、`output_chroma_offset` 32768 |
| `scanSize[2]` 5 | `MULTI_SCAN`，`pp.scan_size`，2 |
| `StreamGpu` `0x10000008` | `ALIGN`，`stream_gpu`，`0x10000008` |
| `scanOffset[0]` 608 | `SCAN`，`sos.marker`，偏移 608、609 的 `FA FF` 拼成 `0xFAFF` |
| `componentIdentifier[1]` 5 | `SOS_PARAM`，`sos.component_id`，SOS 实际分量号 2 |
| SOF 标记字节 159 由 `C0` 改为 `C9` | `SOF`，`sof.marker`，`0xC9`；原数组另核偏移 158、159 为 `FF C0` |
| testorig 的 `Sampling` 改为 4:2:2 | `SOF`，`sof.sampling`，`0x2211` |
| `Qm` 非空但表 1 全 0 | `QTABLE`，`qmatrix.empty`，1 |
| 选择子 1 为 2 且 `Qm` 为空 | `QTABLE`，`pp.qtable_selector`，2 |
| `Huff` 非空，`bits_ac[1]` 全 0 | `HUFFMAN`，`huffman.empty`，`0x11` |
| 去掉 EOI、容量 5,769 | `STREAM_TAIL`，`stream.capacity`，5776；缓冲不变 |
| `ResvStart` `0x40000000`、`ResvSize` `0x1000` | `WTAB`，`entry.value` `0x40000000`，`SubCode` 为 `VCODEC_WTAB_REJ_IOVA_RESV`，`Reg` 为 `0x034` |

补充用例覆盖五种必需空指针、其它输出格式与对齐错误、第一个多扫描下标、SOS 的分量数与基线参数、Td/Ta、SOF 精度、量化表选择子大于 3、DC 空表、DC 码字总数 13、AC 码字总数 163，以及补 EOI 的位置早于熵编码段。缺 EOI 的量化表拒绝、码流尾位置拒绝与容量拒绝都比较完整码流缓冲，确认拒绝前没有补写或清 0。

## 开发板测试

本模块是纯逻辑，不访问设备，没有可见画面。表缓冲与写表在开发板上的效果由 D3D11 前端与解码探针覆盖：切片 `VID-REG-JPEG:direct` 按缺省状态运行 `vdecprobe.exe -jpeg -jpegreject`，不写开关、不重启 GPU 设备——rkjpegd 按驱动缺省按需上电（基础 INF 写 `Parameters\VideoJpeg` = 1，缺项时驱动同样按缺省开；写成 0 才关闭），切片的 `Preflight` 先核对 GPU 设备状态与 `Parameters\VideoJpeg` 为没写或 1（不是时判 `INVALID`）。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-JPEG:direct`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/rkjpegd_regs.h`、`mesa:src/rockchip/vcodec/vcodec_jpeg*`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-JPEG:direct` | — |

- `direct` 判 `vdecprobe -jpeg -jpegreject` 的 `RESULT` 行（`fail=0 exit=0`）与内核日志干净：不写开关、不重启，按缺省状态验证；前提由切片的 `Preflight` 读 `Parameters\VideoJpeg` 判；离屏、没有可见画面、不需要有人在场。