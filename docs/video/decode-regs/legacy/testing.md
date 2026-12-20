# 旧格式的测试

本文件写 VDPU121 公共段主机单测的覆盖面、命令与输入期望。算式的依据见 [reference.md](reference.md)，设计理由见 [design.md](design.md)。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `rkvcodec_vdpu121` | VDPU121 的 172 个字段与 19 个地址寄存器逐个与期望相同、同格式同寄存器不重叠、不越 32 位；拼字宏；布局 20 种尺寸；原因码短名；映像 14 组与空指针；映像发出五例（107 条、地址标志、0x0D4 与预留区的拒绝）与空指针；同一程序另核 rkjpegd 的寄存器定义，见 [JPEG](../jpeg/README.md) | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_vdpu121_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_vdpu121_test.exe` |
| `rkvcodec_mpeg2` | MPEG-1/2 量化表：缺省初值与 256 字节写出、DXVA `bNewQmatrix` 规则的四步链、低 8 位截断、原因码短名；公共 Z 字形表；映像十一组输入（A～E 六例、场图 top_field_first 的四组场图与两组帧图（`case_img_field_order`，场图的寄存器 120 bit5 按场对次序、帧图取码流原值）、顶场先的第二场 P 图参考同帧第一场（`case_img_second_field_ref`，含前向换到另一块表面时 131／148 的分工与第一场的 57／63／120）与 `matrixbench` 716×236 第 0、1 幅的四组输入）各 109 项或逐组核 R120 与 `dec_mode` 五组；入口的三条端到端用例（写表逐条对映像、量化表 CRC32、状态仅在成功时写回）与十二类拒绝（指针、模式、色度、图像结构、尺寸、片表、对齐、表面、写表核对）；DXVA 结构的打包大小 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_mpeg2_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_mpeg2_test.exe` |
| `rkvcodec_mpeg4` | MPEG-4 Part 2：DXVA 结构的打包大小；量化表 128 字节的缺省表写出与 Z 字形重排（整表 CRC32 与重排方向抽样）；B-VOP 三个时间比值的八组取值与 27 位边界、前提之外的取值写 0；原因码短名；映像六个用例（MPEG-4 的 I、P、B、隔行 P 与 H.263 短头的 P、I）各核全部 109 项（先填噪声验证整块清 0）；入口的三组端到端用例（写表逐条对 M3、H1、M1 的映像、地址条数、量化表 CRC32、出参）与十二类拒绝（指针、N-VOP、VOP 类型、工具位、量化、尺寸、量化矩阵、片表、B-VOP 比值、对齐、表面、写表核对） | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_mpeg4_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_mpeg4_test.exe` |
| `rkvcodec_vp8` | VP8 帧头两层：布尔解码器在真实帧第一分区上的三步状态链、两张常量更新概率表的项数与抽样项、`frame_tag` 对关键帧与帧间帧的解出值、五种拒绝各核原因码、字段名与取值、`hdr_parse` 对五帧真实码流的走读结果（布尔状态、控制分区位、DCT 分区表与比对字段）与帧头越界、分区越界、尾分区长 0 的判定、原因码短名；概率表整表 CRC32 与分段抽查（规律输入与 RFC 6386 缺省概率、NULL 入参不动输出）、`img_lfq` 四种输入的滤波、量化、分段、差值与六抽头各位；`img` 四个真实帧用例各核全部 109 项（先填噪声验证整块清 0）；入口的两个端到端用例（写表逐条对 V0、V1 的映像、8 条地址标志、分段图清 0 与跨帧不变、概率表、出参帧头）与十一类拒绝（片、尺寸、对齐、帧头解析、帧标记、尺寸不符、当前与参考表面、写表核对）及尺寸不符只报告的一例 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "vcodec_vp8_test"` 后运行 `<x64 构建目录>\src\rockchip\vcodec\vcodec_vp8_test.exe` |

通过时末行 `vcodec_vdpu121: all passed`、`vcodec_mpeg2: all passed`、`vcodec_mpeg4: all passed`、`vcodec_vp8: all passed`；失败时逐条 `FAIL 文件:行: 说明`，末行 `<程序名>: N failure(s)`。

## 输入与期望

字段表的期望值从 MPP 的寄存器结构按字序与位序计算，再与主线逐个核对：结构里第几个 32 位字就是寄存器号，字内按声明次序自低位起累加，得到每个字段的起始位与位宽。布局表与映像表见下面两张表。尺寸的来源：176×144 是 VP8 测试向量 vp80-00-comprehensive 的尺寸，320×240、544×352 是本机 MPEG-4 样本 demo.m4v、packed_bframes.avi 的尺寸。

| # | 宽 × 高 | 说明 | 返回 | MbWidth | MbHeight | Pitch | ChromaOffset | FrameSize | SegmapSize | DirectMvSize |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 48 × 48 | 最小尺寸 | `VCODEC_VDPU121_OK` | 3 | 3 | 48 | 2304 | 4096 | 64 | 192 |
| 2 | 176 × 144 | QCIF；VP8 测试向量 vp80-00-comprehensive 的尺寸 | `VCODEC_VDPU121_OK` | 11 | 9 | 176 | 25344 | 40960 | 64 | 1600 |
| 3 | 320 × 240 | MPEG-4 样本 demo.m4v | `VCODEC_VDPU121_OK` | 20 | 15 | 320 | 76800 | 118784 | 128 | 4800 |
| 4 | 544 × 352 | MPEG-4 样本 packed_bframes.avi | `VCODEC_VDPU121_OK` | 34 | 22 | 544 | 191488 | 290816 | 192 | 11968 |
| 5 | 720 × 480 | NTSC；与手算值相同（720 × 30 × 16 = 345600，× 1.5 = 518400，按 4096 取整为 520192） | `VCODEC_VDPU121_OK` | 45 | 30 | 720 | 345600 | 520192 | 384 | 21632 |
| 6 | 720 × 576 | PAL | `VCODEC_VDPU121_OK` | 45 | 36 | 720 | 414720 | 622592 | 448 | 25920 |
| 7 | 1280 × 720 | 720p | `VCODEC_VDPU121_OK` | 80 | 45 | 1280 | 921600 | 1384448 | 960 | 57600 |
| 8 | 1920 × 1080 | 1080p：帧高 1080 取 68 个宏块 | `VCODEC_VDPU121_OK` | 120 | 68 | 1920 | 2088960 | 3133440 | 2048 | 130560 |
| 9 | 1920 × 1088 | 最大尺寸 | `VCODEC_VDPU121_OK` | 120 | 68 | 1920 | 2088960 | 3133440 | 2048 | 130560 |
| 10 | 49 × 49 | 不是 16 的倍数：向上取整 | `VCODEC_VDPU121_OK` | 4 | 4 | 64 | 4096 | 8192 | 64 | 256 |
| 11 | 1919 × 1087 | 上限减 1 | `VCODEC_VDPU121_OK` | 120 | 68 | 1920 | 2088960 | 3133440 | 2048 | 130560 |
| 12 | 47 × 48 | 宽小于 48 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 13 | 48 × 47 | 高小于 48 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 14 | 1921 × 1088 | 宽大于 1920 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 15 | 1920 × 1089 | 高大于 1088 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 16 | 0 × 0 | 全 0 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 17 | 0xFFFFFFFF × 0xFFFFFFFF | 全 1：不得回绕 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 18 | 48 × 0xFFFFFFFF | 高全 1 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 19 | 0xFFFFFFF0 × 48 | 宽接近 2^32：加 15 会回绕 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| 20 | 2000 × 10 | 宽高都越界 | `VCODEC_VDPU121_REJ_SIZE` | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

| # | DecMode | 布局 | 非 0 项（寄存器号 = 值），其余 104 项为 0 |
|---|---|---|---|
| 1 | 1（MPEG-4） | 720 × 480（MbWidth 45、MbHeight 30） | R53 = `0x00000001`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |
| 2 | 2（H.263） | 720 × 480（MbWidth 45、MbHeight 30） | R53 = `0x00000002`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |
| 3 | 5（MPEG-2） | 720 × 480（MbWidth 45、MbHeight 30） | R53 = `0x00000005`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |
| 4 | 6（MPEG-1） | 720 × 480（MbWidth 45、MbHeight 30） | R53 = `0x00000006`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |
| 5 | 10（VP8） | 720 × 480（MbWidth 45、MbHeight 30） | R53 = `0x0000000A`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |
| 6 | 1（MPEG-4） | 1920 × 1088（MbWidth 120、MbHeight 68） | R53 = `0x00000001`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x3C022000` |
| 7 | 2（H.263） | 1920 × 1088（MbWidth 120、MbHeight 68） | R53 = `0x00000002`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x3C022000` |
| 8 | 5（MPEG-2） | 1920 × 1088（MbWidth 120、MbHeight 68） | R53 = `0x00000005`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x3C022000` |
| 9 | 6（MPEG-1） | 1920 × 1088（MbWidth 120、MbHeight 68） | R53 = `0x00000006`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x3C022000` |
| 10 | 10（VP8） | 1920 × 1088（MbWidth 120、MbHeight 68） | R53 = `0x0000000A`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x3C022000` |
| 11 | 10 | 手填 MbWidth 600、MbHeight 300（不经 layout） | R53 = `0x0000000A`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x2C016009` |
| 12 | 5 | 手填 MbWidth 600、MbHeight 300（不经 layout） | R53 = `0x00000005`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x2C016000` |
| 13 | 10 | 手填 MbWidth 4095、MbHeight 2047（不经 layout） | R53 = `0x0000000A`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0xFF87F83F` |
| 14 | 0x15（表外，取低 4 位） | 720 × 480 | R53 = `0x00000005`、R54 = `0x0000003F`、R56 = `0x00100000`、R57 = `0x00000030`、R120 = `0x1680F000` |

量化表的期望 CRC32 与逐字节取值取自参考脚本 `vlleg_ref.py` 的输出全文 `vlleg_ref.out.txt` 第 2 节；CRC 是 zlib 的 crc32。真实输入：Q1 的两张矩阵取本机 MPEG-2 码流 `ext-src/mpeg2-fate-samples/tcela-6.bits` 第一个序列头载入的两张表（码流次序就是 Z 字形次序，帧内那张恰好等于缺省帧内矩阵，帧间是自定义的）。DXVA 结构的大小按 SDK 头文件的 `#pragma pack(1)` 打包核（516、44、22 字节）。

| # | 用例 | 期望 |
|---|---|---|
| 1 | Q0：`state_init` 后 `qm_write` | 256 字节 CRC32 `0xE58BD766`；[0] = 8、[63] = 83、[64] = 16、[128] = 8、[192] = 16；`HaveQm` = 0 |
| 2 | Q1：初值收 `bNewQmatrix` = {1,1,0,0}，亮度两张交 tcela-6 矩阵 | CRC32 `0x52E5916C`；[128..255] 与 [0..127] 逐字节相同（色度随亮度）；帧间光栅前 8 = 16,17,19,20,22,23,25,26；`HaveQm` = 1 |
| 3 | Q2：接 Q1 收 {0,1,0,0}，帧间亮度全 20 | CRC32 `0x8F71766D`；帧内亮度、帧内色度保持，两张帧间全 20（帧间色度随亮度） |
| 4 | Q3：接 Q2 交 `Qm` = NULL | 与 Q2 相同（状态不变） |
| 5 | Q4：接 Q3 收 {1,1,1,1}，第 k 张第 i 项 = k×10 + i%5 + 1 | CRC32 `0x1ECA6051`；[0..3] = 1,2,1,2（光栅 2 来自 Z 字形第 5 项）；[64] = 11、[128] = 21、[192] = 31 |
| 6 | Q5：初值收 {1,1,0,0}，[0] 全 `0x1FF`、[1] 全 `0x110` | [0] = `0xFF`、[64] = `0x10`（矩阵的字只低 8 位有效） |
| 7 | `vcodec_mpeg2_reason_name` 0～12 与 13 | 短名依次 `OK`～`WTAB`；13 与更大的码回 `?` |
| 8 | `vcodec_vdpu121_zigzag` | 前 8 项 0,1,8,16,9,2,3,10，末项 63；64 项是 0～63 的一个排列 |

映像的期望取自参考脚本 `vlleg_ref.out.txt` 第 3 节：`StreamGpu` 0x10000000、`QtableGpu` 0x30000040、表面号 0、1、2、5、6、7 的 `Luma` 依次 0x25000000、0x21000000、0x20000000、0x22000000、0x23000000、0x24000000，其余表面为 0。每个用例先 `vcodec_vdpu121_layout`（宽 = (wPicWidthInMBminus1 + 1) × 16，帧高场图按 2 × (wPicHeightInMBminus1 + 1) × 16）再 `vcodec_mpeg2_img`，核全部 109 项：表中给出的非 0 项逐项相同（A、D 是全部 17 项，B、B2、C、E 列的是与 A 或 D 不同或格式特有的项），其余项为 0；映像先填噪声再算，公共段的清 0 遗漏一处就会报错。`pic_interlace_e` 的取法与 MPEG-1 全像素的推断见 [design.md](design.md)，上板由探针单列 `sony-ct3.bs` 与全像素样本验证。DXVA 表面号 0xFFFF（"没有这个参考"）按缺失的参考处理：I 图不取表，直接写当前表面。

| 用例 | 输入 | 期望的非 0 项（寄存器 = 值） |
|---|---|---|
| A MPEG-2 P 帧图 720×480 | `wPicWidthInMBminus1` 44、Height 29、bPicStructure 3、bPicIntra 0、PCE 0x7D90、Fcodes 0x22FF、当前 2、前向 1、后向 0xFFFF；三片 (13, 8000 位)、(1013, 7200)、(1913, 9600) | R50 `0x00000100`、R51 `0x02000C21`、R52 `0x00100000`、R53 5、R54 `0x3F`、R56 `0x00100000`、R57 `0x00024030`、R61 `0x30000040`、R63 `0x20000000`、R64 `0x10000008`、R120 `0x1680F020`、R122 `0xA1000007`、R131 `0x21000000`、R134 `0x20000000`、R135 `0x20000000`、R136 `0x000117FE`、R148 `0x21000000` |
| B MPEG-2 P 底场、第二场 | 同 A 但 Height 14、bPicStructure 2、bSecondField 1、PCE 0xA840、Fcodes 0x33FF；一片 (0, 4000) | R51 `0x020001F4`、R57 `0x00034030`、R63 `0x200002D0`、R64 `0x10000000`、R120 `0x1680F060`、R122 `0x00000008`、R131 `0x20000000`、R148 `0x21000000`、R136 `0x00099FFE`，其余同 A 的公共项 |
| B2 MPEG-2 P 顶场、第二场 | 同 B 但 bPicStructure 1、PCE 0x5000 | R57 `0x00036030`、R63 `0x20000000`、R120 `0x1680F000`、R122 `0x00000004`、R131 `0x21000000`、R148 `0x20000000`、R136 `0x00019FFE`，其余同 B |
| C MPEG-2 B 帧图 1920×1088 | 119、67、bPicStructure 3、bPicBackwardPrediction 1、PCE 0x3508、Fcodes 0x1111、当前 7、前向 5、后向 6；一片 (21, 80000) | R51 `0x02002715`、R57 `0x0000C030`、R63 `0x24000000`、R64 `0x10000010`、R120 `0x3C022000`、R122 `0xA1000001`、R131 `0x22000000`、R134 `0x23000000`、R135 `0x23000000`、R136 `0x0000888E`、R148 `0x22000000`，其余同 A 的公共项 |
| D MPEG-1 I 352×240 | Mode MPEG1、21、14、bPicStructure 3、bPicIntra 1、PCE 0、Fcodes 0xFFFF、当前 0、前后向 0xFFFF；一片 (4, 16000) | R51 `0x020007D4`、R53 6、R57 `0x00000030`、R63、R131、R134、R135、R148 都为 `0x25000000`、R64 `0x10000000`、R120 `0x0B007800`、R122 `0x80000001`、R136 `0x0007FFFE`，其余同 A 的公共项 |
| E MPEG-1 P 全像素 | 同 D 但 bPicIntra 0、bMVprecisionAndChromaRelation 2、Fcodes 0x33FF、前向 1；两片 (0, 12000)、(1500, 800) | R51 `0x02000640`、R57 `0x00004030`、R122 `0x00000001`、R131 `0x21000000`、R148 `0x21000000`、R134 `0x25000000`、R135 `0x25000000`、R136 `0x00019FF8`，其余同 D |
| F0 MPEG-2 I 帧图 716×236（`matrixbench` 第 0 幅） | 44、14、bPicStructure 3、bPicIntra 1、PCE 0x3418、Fcodes 0xFFFF、当前 0、前后向 0xFFFF；片长 17038 字节，片起点取 0（DXVA）与 17（MPP 包内偏移，开发板实测） | 片起点 0：R51 `0x0200428E`、R57 `0x00000030`、R63/131/134/135/148 都为 `0x25000000`、R64 `0x10000000`、R120 `0x16807800`、R122 `0x00000001`、R136 `0x0007FFFE`；片起点 17：R51 `0x0200428F`、R64 `0x10000010`、R122 `0x20000001`，其余同 A 的公共项 |
| F1 MPEG-2 P 帧图 716×236（`matrixbench` 第 1 幅） | 44、14、bPicStructure 3、bPicIntra 0、PCE 0x3418、Fcodes 0x33FF、当前 1、前向 0、后向 0xFFFF；片长 28088 字节，片起点取 0（DXVA）与 18（MPP 包内偏移，开发板实测） | 片起点 0：R51 `0x02006DB8`、R57 `0x00004030`、R63/134/135 都为 `0x21000000`、R131/148 都为 `0x25000000`、R64 `0x10000000`、R120 `0x16807800`、R122 `0x00000001`、R136 `0x00019FFE`；片起点 18：R51 `0x02006DBA`、R64 `0x10000010`、R122 `0x40000001`，其余同 F0 |

`vcodec_mpeg2_dec_mode` 五组：(MPEG2, 任意) → 5；(MPEG1, 任意) → 6；(BOTH, PCE 0) → 6；(BOTH, PCE 0x3000) → 5；(BOTH, PCE 0x1000) → 5；前两组 `Pp` 传 NULL。

### MPEG-1/2 入口用例

入口的端到端与拒绝用例在 `src/rockchip/vcodec/vcodec_mpeg2_test.c` 的 `case_build_a`～`case_reject_wtab`。端到端的期望取自参考脚本 `vlleg_ref.out.txt` 第 2、3 节：A 与 D 的写表逐条与第 3 节的映像相同（107 条、寄存器 50～158 除 55、58、偏移升序，地址标志只加在值非 0 且在本格式地址表里的 7 条上），量化表核第 2 节的 CRC32。拒绝用例各核原因码、字段名与取值，并核 `State` 与调用前逐字节相同。

| # | 用例 | 期望 |
|---|---|---|
| 1 | 端到端 A：参考脚本用例 A 的输入、`Qm` 为 Q1 的输入、初始状态、码流 4096 字节 | `OK`；格式 `0x205`；写表 107 条、标地址 7 条（62 为 0）、每条的值等于 A 的映像；`QtableCpu` CRC32 `0x52E5916C`；`HaveQm` 1；状态与写出的量化表逐字节相同 |
| 2 | 端到端 D：MPEG-1 I、`Qm` NULL、前后向表面号 `0xFFFF` | `OK`；格式 `0x206`；写表逐条等于 D 的映像；`QtableCpu` CRC32 `0xE58BD766`；`HaveQm` 0 |
| 3 | 同 1，`Mode` 为 `BOTH`、PCE 不变（`0x7D90`） | `OK`；格式 `0x205`；`QtableCpu` CRC32 `0x52E5916C` |
| 4 | `In`、`Pp`、`Slices`、`Surfaces`、`QtableCpu`、`State`、`Priv` 各空一次 | `POINTER`，字段名依次 `in`、`pp`、`slices`、`surfaces`、`qtable_cpu`、`state`、`priv`，取值 0；传空 `State`、空 `Priv` 两次之后 `HaveQm` 仍为 0 |
| 5 | `bChromaFormat` 2 / 0 | `CHROMA`，`pp.chroma_format`，值 2 / 0 |
| 6 | `bPicStructure` 0 / 4；MPEG-1 且 `bPicStructure` 1 | `STRUCTURE`，`pp.pic_structure`，值 0 / 4 / 1 |
| 7 | `wPicWidthInMBminus1` 120（宽 1936）；`wPicHeightInMBminus1` 2（帧高 48）；`wPicHeightInMBminus1` 1（帧高 32）；场图 `wPicHeightInMBminus1` 34（帧高 1120） | `SIZE` `pic.width` 1936；`OK`；`SIZE` `pic.height` 32；`SIZE` `pic.height` 1120 |
| 8 | `SliceCount` 0 | `SLICE_COUNT`，`slice_count`，值 0 |
| 9 | 一片 `wBadSliceChopping` 1 | `SLICE_CHOP`，`slice.bad_slice_chopping`，值 1 |
| 10 | 一片 `bStartCodeBitOffset` 3 | `START_BIT`，`slice.start_code_bit_offset`，值 3 |
| 11 | 一片 8001 位 | `SLICE_RANGE`，`slice.bits_in_buffer`，值 8001 |
| 12 | 片末越过 `StreamLength`（位置 13、8000 位、码流 1000 字节） | `SLICE_RANGE`，`slice.data_location`，值 13 |
| 13 | 两片，第二片位置小于第一片（1000 与 13） | `SLICE_RANGE`，`slice.data_location`，值 13 |
| 14 | `StreamGpu` `0x10000004`；`QtableGpu` `0x30000020` | `ALIGN` `stream_gpu`，值 `0x10000004`；`ALIGN` `qtable_gpu`，值 `0x30000020` |
| 15 | P 图前向表面号 `0xFFFF`；前向表面号 1 的 `Luma` 为 0 | `SURFACE`，`pp.forward_ref_index`，值 65535 / 1 |
| 16 | 当前表面号 128 | `SURFACE`，`pp.decoded_picture_index`，值 128 |
| 17 | 发出失败：`ResvStart` `0x10000000`、`ResvSize` `0x1000`（只覆盖码流） | `WTAB`；`SubCode` `VCODEC_WTAB_REJ_IOVA_RESV`、`Reg` `0x100`、`Field` `entry.value`、`Value` `0x10000008`；调用后 `State` 与调用前逐字节相同 |

第 4 行的 `0xFFFF` 与第 5、6、7 行的 0、4 是 DXVA 的"没有这个参考"与"未指定""保留"一类取值：真实码流里 I 图的参考号就是 `0xFFFF`，`bChromaFormat` 与 `bPicStructure` 的 0 在宿主没填这几个字段时出现。

MPEG-4 的期望取自参考脚本 `vlleg_ref.out.txt` 第 7 节；CRC 是 zlib 的 crc32。`DXVA_PicParams_MPEG4_PART2` 的大小按 SDK 头文件的 `#pragma pack(1)` 打包核（62 字节）。真实输入：本机 MPEG-4 样本 `packed_bframes.avi` 的 B-VOP 走 (TRB, TRD) = (1, 2) 的节拍，比值用例的其余七组是脚本列出的取值，含 TRD 30000 时 TRB 1 与 29999 两个 27 位边界；量化表没有本机自定义矩阵的码流，Q1 用规律输入核重排方向，上板验证不到（见 [design.md](design.md)）。

| # | 用例 | 期望 |
|---|---|---|
| 1 | DXVA 结构大小 | `sizeof(DXVA_PicParams_MPEG4_PART2)` = 62 |
| 2 | Q0：`quant_type` 0、`Qm` = NULL | 128 字节 CRC32 `0x36B2D527`；[0..7] = 8,17,18,19,21,23,25,27；[64..71] = 16..23 |
| 3 | Q1：`quant_type` 1，帧内 Z 字形第 i 项 = i + 1、帧间 = 100 + i | CRC32 `0xA964A06C`；[0..9] = 8,2,6,7,15,16,28,29,3,5；[64..73] = 100,101,105,106,114,115,127,128,102,104 |
| 4 | 比值 (1,2) | `D0` `0x4000000`、`Dm1` `0x2AAAAAB`、`D1` `0x4CCCCCD` |
| 5 | 比值 (1,3)、(2,3)、(1,4)、(3,4)、(5,7) | 依次 `0x2AAAAAB`/`0x199999A`/`0x36DB6DC`；`0x5555556`/`0x4CCCCCD`/`0x5B6DB6E`；`0x2000000`/`0x124924A`/`0x2AAAAAB`；`0x6000000`/`0x5B6DB6E`/`0x638E38F`；`0x5B6DB6E`/`0x589D89E`/`0x5DDDDDE`（`D0`/`Dm1`/`D1`） |
| 6 | 比值 (1,30000)、(29999,30000) | `0x000117A`/`0x00008BD`/`0x0001A37`；三个都是 `0x7FFEE87` |
| 7 | 比值的前提之外：TRD 0、TRB 0、TRB = TRD | 三个出参全 0（入口拒绝，函数不除零） |
| 8 | `vcodec_mpeg4_reason_name` 0～14 与 15 | 短名依次 `OK`～`WTAB`；15 与更大的码回 `?` |

整份映像（`vcodec_mpeg4_img`）的期望取自参考脚本 `vlleg_ref.out.txt` 第 7 节：`StreamGpu` `0x10000000`、`QtableGpu` `0x30000040`、`DirectMvGpu` `0x31000000`，表面 0 → `0x20000000`（`VopType` 0）、1 → `0x21000000`（1）、2 → `0x22000000`（0）、3 → `0x23000000`（1）；一片、`bStartCodeBitOffset` 0，宏块数据的绝对位号 `B` = `dwSliceDataLocation × 8 + bStartCodeBitOffset + wMBbitOffset`。每个用例先 `vcodec_vdpu121_layout`（按用例的 `vop_width`、`vop_height`）再 `vcodec_mpeg4_img`；映像先填噪声再算，核全部 109 项：表中给出的非 0 项逐项相同，其余项为 0。M1 的前向、后向号是 `0xFFFF`（DXVA 的"没有这个参考"），I-VOP 不取表。

| 用例 | 输入 | 期望的非 0 项（寄存器 = 值） |
|---|---|---|
| M1 I-VOP 320×240 | `vop_quant` 4、`vop_time_increment_resolution` 5、`intra_dc_vlc_thr` 1、当前 0、前后向 `0xFFFF`；一片 `loc` 0、`wMBbitOffset` 50、`StreamLength` 4096 | R50 `0x00000100`、R51 `0x08001000`、R52 `0x00020000`、R53 1、R54 `0x3F`、R56 `0x00100000`、R57 `0x00000030`、R59 `0xFFC03FE8`、R61 `0x30000040`、R62 `0x31000000`、R63 `0x20000000`、R64 `0x10000000`、R120 `0x0A007800`、R122 `0xCA010005`、R131、R134、R135、R148 都为 `0x20000000`、R136 `0x00008800`、R153 `0x05000000` |
| M2 P-VOP 320×240，前向表面 0（记为 I） | `vop_quant` 6、`vop_time_increment_resolution` 5、`vop_rounding_type` 1、`vop_fcode_forward` 2、当前 1、前向 0、后向 `0xFFFF`；`loc` 3、`wMBbitOffset` 45、`StreamLength` 2048 | 与 M1 不同处：R51 `0x0C0007F8`、R57 `0x00004430`、R63 `0x21000000`、R64 `0x10000008`、R122 `0x16000005`、R134、R135 都为 `0x21000000`、R136 `0x00011002`，其余同 M1（R131、R148 仍 `0x20000000`） |
| M3 B-VOP 544×352，后向表面 1（记为 P），TRB 1、TRD 2 | `vop_quant` 8、`vop_time_increment_resolution` 30000、`vop_rounding_type` 1、`vop_fcode_forward` 1、`vop_fcode_backward` 2、`quant_type` 1、`quarter_sample` 1、`alternate_vertical_scan_flag` 1、当前 2、前向 0、后向 1；`loc` 0、`wMBbitOffset` 71、`StreamLength` 9000 | 与 M1 不同处：R51 `0x10002320`、R57 `0x0000C030`、R63 `0x22000000`、R64 `0x10000008`、R120 `0x1100B000`、R122 `0x1F007530`、R134、R135 都为 `0x21000000`、R136 `0x00088915`、R137 `0x04000000`、R138 `0x02AAAAAB`、R139 `0x04CCCCCD`，其余同 M1（R131、R148 仍 `0x20000000`） |
| M4 隔行 P-VOP 720×576，顶场先 | `vop_quant` 31、`vop_time_increment_resolution` 25、`interlaced` 1、`top_field_first` 1、`vop_fcode_forward` 3、当前 3、前向 1、后向 `0xFFFF`；`loc` 8、`wMBbitOffset` 33、`StreamLength` 6000 | 与 M1 不同处：R51 `0x3E001768`、R57 `0x00024430`、R63 `0x23000000`、R64 `0x10000008`、R120 `0x16812020`、R122 `0x86000019`、R131、R148 都为 `0x21000000`、R134、R135 都为 `0x23000000`、R136 `0x00019801`，其余同 M1 |
| H1 H.263 短头 P 176×144，前向表面 1（记为 P） | `short_video_header` 1、`vop_quant` 10、当前 0、前向 1、后向 `0xFFFF`；`loc` 0、`wMBbitOffset` 40、`StreamLength` 1500 | R50 `0x00000100`、R51 `0x140005DC`、R52 `0x00020000`、R53 2、R54 `0x3F`、R56 `0x00100000`、R57 `0x00004030`、R59 `0xFFC03FE8`、R63 `0x20000000`、R64 `0x10000000`、R120 `0x05804800`、R122 `0xA2000000`、R131、R148 都为 `0x21000000`、R134、R135 都为 `0x20000000`、R136 `0x00008801`、R153 `0x05000000`；R61、R62 保持 0 |
| H2 H.263 短头 I 128×96 | `short_video_header` 1、`vop_quant` 1、当前 2、前后向 `0xFFFF`；`loc` 0、`wMBbitOffset` 37、`StreamLength` 800 | R50 `0x00000100`、R51 `0x02000320`、R52 `0x00020000`、R53 2、R54 `0x3F`、R56 `0x00100000`、R57 `0x00000030`、R59 `0xFFC03FE8`、R63、R131、R134、R135、R148 都为 `0x22000000`、R64 `0x10000000`、R120 `0x04003000`、R122 `0x96000000`、R136 `0x00008800`、R153 `0x05000000`；R61、R62 保持 0 |

M1～M4 与 H1、H2 覆盖映像的三个分支（I、P、B）与短头分支：H.263 短头 B-VOP 在入口拒绝（`VOP_TYPE`），映像不单列。寄存器 53 是格式号（MPEG-4 为 1、H.263 为 2），54、56 与 57 的 bit4、bit5 来自 `img_init` 的公共段。`B` 的算式与 H.263 短头寄存器 61、62、134、135 的取舍见 [design.md](design.md)。

### MPEG-4 入口用例

入口的端到端与拒绝用例在 `src/rockchip/vcodec/vcodec_mpeg4_test.c` 的 `case_build_m3`～`case_reject_wtab`。端到端的三组输入取上面 M3、H1、M1 的同名输入：写表逐条与 M3、H1、M1 的映像相同（107 条、寄存器 50～158 除 55、58、偏移升序，地址标志只加在值非 0 且在本格式地址表里的条目上），量化表核 Q1 与 Q0 的 CRC32。拒绝用例各核原因码、字段名与取值；不是写表拒绝时另核 `Err.Reg`、`Err.SubCode` 为 0 与 `Out` 没有被填。

| # | 用例 | 期望 |
|---|---|---|
| 1 | 端到端 M3：B-VOP、`quant_type` 1，`Qm` 取 Q1 的规律输入 | `OK`；格式 `0x201`；`VopType` 2；107 条、标地址 8 条；每条的值等于 M3 的映像；`QtableCpu` CRC32 `0xA964A06C` |
| 2 | 端到端 H1：H.263 短头 P，`QtableCpu` NULL，量化表与直接模式地址给非 0 值 | `OK`；格式 `0x202`；`VopType` 1；标地址 6 条（61、62 为 0）；每条的值等于 H1 的映像 |
| 3 | 端到端 M1：I-VOP、`quant_type` 0、`Qm` NULL、前后向表面号 `0xFFFF` | `OK`；格式 `0x201`；`VopType` 0；标地址 8 条；每条的值等于 M1 的映像；`QtableCpu` CRC32 `0x36B2D527` |
| 4 | `In`、`Pp`、`Slices`、`Surfaces`、`Priv`、`QtableCpu` 各空一次 | `POINTER`，字段名依次 `in`、`pp`、`slices`、`surfaces`、`priv`、`qtable_cpu`，取值 0；短头给空 `QtableCpu` 不拒绝（用例 2） |
| 5 | `vop_coded` 0 | `NOT_CODED`，`pp.vop_coded`，值 0 |
| 6 | `vop_coding_type` 3；短头且 `vop_coding_type` 2 | `VOP_TYPE`，`pp.vop_coding_type`，值 3 / 2 |
| 7 | `sprite_enable` 1；`data_partitioned` 1；`reversible_vlc` 1；`reduced_resolution_vop_enable` 1 | `TOOL`，字段名依次 `pp.sprite_enable`、`pp.data_partitioned`、`pp.reversible_vlc`、`pp.reduced_resolution_vop_enable`，值都是 1 |
| 8 | `vop_quant` 0 / 32 | `QUANT`，`pp.vop_quant`，值 0 / 32 |
| 9 | `vop_width` 1936；`vop_height` 32 | `SIZE` `pic.width` 1936；`SIZE` `pic.height` 32 |
| 10 | `quant_type` 1 且 `Qm` NULL；`bNewQmatrix[1]` 0；`bNewQmatrix[0]` 0 | `QMATRIX`，字段名依次 `qm`、`qm.bNewQmatrix[1]`、`qm.bNewQmatrix[0]`，取值 0 |
| 11 | `wMBbitOffset` 32768（`B / 8` = 码流 4096 字节）；`bStartCodeBitOffset` 8；`SliceCount` 0；一片 `wBadSliceChopping` 1；`loc` 13、8000 位、码流 1000 字节 | `SLICE_RANGE` `slice.mb_bit_offset` 32768；`SLICE_RANGE` `slice.start_code_bit_offset` 8；`SLICE_COUNT` `slice_count` 0；`SLICE_CHOP` `slice.bad_slice_chopping` 1；`SLICE_RANGE` `slice.data_location` 13 |
| 12 | B-VOP 的 `TRD[0]` 0；`TRB[0]` 0；`TRB[0]` 2、`TRD[0]` 2 | `TRB`，`pp.trd` 0；`TRB`，`pp.trb` 0；`TRB`，`pp.trb` 2 |
| 13 | `StreamGpu` `0x10000004`；`QtableGpu` `0x30000020`；`DirectMvGpu` `0x31000020` | `ALIGN` `stream_gpu`、`qtable_gpu`、`direct_mv_gpu`，各取修改后的值 |
| 14 | P-VOP 前向表面号 `0xFFFF`；前向表面号 2 的 `Luma` 为 0；当前表面号 128；B-VOP 后向号 `0xFFFF` | `SURFACE`，字段名依次 `pp.forward_ref_index` 65535、`pp.forward_ref_index` 2、`pp.decoded_picture_index` 128、`pp.backward_ref_index` 65535 |
| 15 | 发出失败：`ResvStart` `0x10000000`、`ResvSize` `0x1000`（只覆盖码流） | `WTAB`；`SubCode` `VCODEC_WTAB_REJ_IOVA_RESV`、`Reg` `0x100`、`Field` `entry.value`、`Value` `0x10000000`；`Out` 没有填；`QtableCpu` 已在发出之前写成缺省表 |

第 3、5 行的 `0xFFFF` 与 `quant_type` 0（`Qm` 为 NULL）是 DXVA 的"没有这个参考"与"本帧不交矩阵"的真实取值：真实码流里 I 图的参考号就是 `0xFFFF`，`packed_bframes.avi` 的 B-VOP 走 (TRB, TRD) = (1, 2)。

VP8 帧头的期望取自参考脚本 `vlleg_ref.out.txt` 第 4 节。真实输入：五帧取本机 VP8 测试样本 `ext-src/libvpx-vp8-vectors/` 下 `vp80-00-comprehensive-001.ivf` 的第 0 帧（关键帧，664 字节）与第 1 帧（帧间帧，554 字节）、`vp80-00-comprehensive-007.ivf` 的第 1 帧（帧间帧，225 字节）、`vp80-00-comprehensive-017.ivf` 的第 0 帧（关键帧，98 字节）与第 1 帧（帧间帧，57 字节）载荷（脚本生成，不手改），拒绝用例在真实帧上只改引起拒绝的那几个字节或截短帧长。

| # | 用例 | 期望 |
|---|---|---|
| 1 | `vcodec_vp8_bool_init(Bool, vp8_001_f0 + 10, 234)`（第一分区自帧内偏移 10 起、长 234 字节） | `Value` = `0x00070885`；`Range` = 255、`Count` = 8、`Shifts` = 0、`Pos` = 4 |
| 2 | 接上读三个 1 位字面量 | 三位都是 0；`Value` = `0x001C2214`、`Range` = 128、`Count` = 6、`Shifts` = 2、`Pos` = 4 |
| 3 | 接上读 `literal(1)`、`literal(6)`、`literal(3)` | 三组都是 0；`Shifts` = 12 |
| 4 | 两张常量更新概率表 | 项数 1,056 与 38；四个系数块首项 255、217、186、248，抽样项 `[0][1][0][0]` = 176、`[1][0][1][0]` = 225；mv 两行首项 237、231，`[0][18]` = 254、`[1][14]` = 251 |
| 5 | `frame_tag(vp8_001_f0, 664)` | 关键帧、版本 0、显示 1、第一分区 234、176×144、缩放 0 与 0、`FirstPartOffset` 10；走读字段全部清 0 |
| 6 | `frame_tag(vp8_001_f1, 554)` | 帧间帧、版本 0、显示 1、第一分区 98、`FirstPartOffset` 3；尺寸字段为 0 |
| 7 | 帧长 2；第 0 帧截到 9 字节 | `FRAME_SHORT`、`frame.length`，值 2 与 9 |
| 8 | 第 0 帧第 3 字节改 `0x9C` | `START_CODE`、`frame.start_code`，值 `0x9C012A` |
| 9 | 第 1 帧首字节改 `0x59`（版本 4） | `VERSION`、`frame_tag.version`，值 4 |
| 10 | 第 0 帧帧标记改 `F0 51 00`（第一分区 655 = 帧长 − 9） | `PART_SIZE`、`frame_tag.first_part_size`，值 655 |
| 11 | `vcodec_vp8_reason_name` 0～14 与 15 | 短名依次 `OK`～`WTAB`；15 与更大的码回 `?` |
| 12 | `hdr_parse(vp8_001_f0, 664)` | 第一分区 234、`HeaderBits` 183、`BoolValue` `0x68`、`BoolRange` `0xE8`、`CtrlBit` 271、1 个分区 244/420；`FilterType` 0、`FilterLevel` 0、`Sharpness` 0、`MbNoCoeffSkip` 1、`YAcQi` 4；分区 1～7 保持 0 |
| 13 | `hdr_parse(vp8_001_f1, 554)` | 第一分区 98、`HeaderBits` 139、`0x85`、`0x8E`、`CtrlBit` 171、1 个分区 101/453；比对字段同用例 12 |
| 14 | `hdr_parse(vp8_007_f1, 225)`（版本 1） | `HeaderBits` 173、`0xBA`、`0xBD`、`CtrlBit` 205、2 个分区 90/45、135/90；`FilterType` 1、`FilterLevel` 8、`Sharpness` 1、`MbNoCoeffSkip` 1、`YAcQi` 12 |
| 15 | `hdr_parse(vp8_017_f0, 98)` | 关键帧、第一分区 71、`HeaderBits` 109、`0x0B`、`0xC0`、`CtrlBit` 197、2 个分区 84/6、90/8；`FilterLevel` 47、`MbNoCoeffSkip` 1、`YAcQi` 105 |
| 16 | `hdr_parse(vp8_017_f1, 57)` | `HeaderBits` 86、`0x00`、`0xB1`、`CtrlBit` 118、2 个分区 41/9、50/7；`FilterLevel` 47、`YAcQi` 126 |
| 17 | 第 0 帧帧标记改 `D0 02 00`（第一分区 22 字节） | `HDR_OVERRUN`、`first_partition.bits`，值 183 |
| 18 | 017 第 0 帧截到 83 字节 | `PARTITION`、`partition.table`，值 84 |
| 19 | 017 第 0 帧截到 89 字节 | `PARTITION`、`partition.size`，值 90 |
| 20 | 017 第 0 帧截到 90 字节 | 通过，2 个分区 84/6、90/0（尾分区长度 0） |

概率表与帧级寄存器的期望取自参考脚本 `vlleg_ref.out.txt` 第 5、6 节；CRC 是 zlib 的 crc32。P2 的两张输入表（RFC 6386 第 13.5 节 `default_coeff_probs`、第 17.2 节 `default_mv_context`）原样取自脚本的 carrays 输出，不手改。`img_lfq` 的四个用例都在清 0 的映像上调用、只核表中列出的寄存器，其余项为 0；公共输入是滤波 40、类型 0、锐度 3、量化基值 100、五个量化差值 −3、2、−15、15、0、模式差值使能（4、−2、63、−63）、参考差值使能（−1、0、1、2）、跳块标志 1、版本 1，分段与版本按用例再改。

| # | 用例 | 期望 |
|---|---|---|
| 1 | P1 概率表，规律输入：`prob_skip_false`..`prob_golden` = 1..4、段树 5..7、亮度模式 8..11、色度模式 12..14、`mv[i][j]` = 20+19i+j、系数第 n 项（按 [i][j][k][l] 展平）= n % 251 + 1 | 1,208 字节 CRC32 `0xD7496BCB`；[0..23] = 1,2,3,4,5,6,7,0,8,9,10,11,12,13,14,0,20,39,21,40,37,38,56,57；[24..31] = 29..36；[40..47] = 22..28,0；[56..63] = 1,2,3,4,12,13,14,15；[1200..1207] = 46..52,0；`Pp` 为 NULL 时输出保持原样 |
| 2 | P2 概率表，RFC 6386 缺省概率：`default_coeff_probs`、缺省 mv 概率，亮度 112,86,140,37、色度 162,101,204、段树 255，其余 0 | CRC32 `0xFEBCB4EF`；[56..59] 都是 128；[440..446] 都是 128；[447] = 0 |
| 3 | L1 不分段 | R50 = 0、R121 `0x00003000`、R129 `0x00A00000`、R130 `0xE8832000`、R151 `0x8BC00000`、R152 0、R132 `0x309F9FC1`、R133 `0x0FE00082`；六抽头的 11 个寄存器全 0 |
| 4 | L2 分段差值：`segment_feature_data[1]` = 10、−50、30、0，`[0]` = 20、−120、40、0 | R129 `0x00C80FE8`、R130 `0xE883C000`、R151 `0x8BC3F864`，其余同 L1 |
| 5 | L3 分段绝对值：`[1]` = 10、63、0、5，`[0]` = 20、127、0、64 | R129 `0x002BF005`、R130 `0xE880A07F`、R151 `0x8BC00040`，其余同 L1 |
| 6 | L4 版本 0、滤波 0、跳块 0、差值不使能 | R50 `0x00000300`、R121 `0x00002000`、R132 `0x30000000`、R133 0；六抽头 R59 `0x00080000`、R153 `0x003FA1EC`、R154 `0x033FFFD4`、R155 `0x1B024FE0`、R156 `0xFDC5D0C8`、R157 `0xFEBF0134`、R158 `0x137F0FE8`、R125 `0x0C85DFDC`、R126 `0xFE0241B0`、R127 `0xFD7FF030`、R128 `0x1EFFA9F6` |

整份映像（`img`）的期望取自参考脚本 `vlleg_ref.out.txt` 第 6 节：`StreamGpu` 0x10000000、`ProbGpu` 0x30000000、`SegmapGpu` 0x31000000，表面 1 = 0x20000000（当前）、0 = 0x21000000（上一帧）、2 = 0x22000000（替代），黄金帧号 `0x7F`（无效，取当前帧）。每个用例对真实帧走 `hdr_parse`，DXVA 的滤波、量化与版本字段取解出值、其余为 0，布局按 176×144；映像先填噪声再算，核全部 109 项：表中是非 0 项全表（V1L、V7 只列与前一用例不同的项），其余项必须为 0。偏移加 `Loc` 的算式与分区布局取码流解出值的取舍见 [design.md](design.md)。

| # | 用例 | 期望的非 0 项（寄存器 = 值） |
|---|---|---|
| 1 | V0：001 第 0 帧（关键帧、单分区、版本 0），`Loc` 0 | R50 `0x00000100`、R51 `0x000001A8`、R53 `0x0000000A`、R54 `0x0000003F`、R56 `0x00100000`、R57 `0x00000030`、R59 `0x00080000`、R61 `0x30000000`、R63 `0x20000000`、R64 `0x100000F0`、R120 `0x05804800`、R121 `0x00002000`、R122 `0x803C68E8`、R124 `0x000000D5`、R125 `0x0C85DFDC`、R126 `0xFE0241B0`、R127 `0xFD7FF030`、R128 `0x1EFFA9F6`、R130 `0x00002000`、R131、R136、R137 都为 `0x20000000`、R145 `0x10000020`、R149 `0x31000000`、R153 `0x003FA1EC`、R154 `0x033FFFD4`、R155 `0x1B024FE0`、R156 `0xFDC5D0C8`、R157 `0xFEBF0134`、R158 `0x137F0FE8` |
| 2 | V1：001 第 1 帧（帧间帧、单分区），替代帧符号偏置 1，`Loc` 0 | 与 V0 不同处：R51 `0x000001CA`、R57 `0x00004030`、R64 `0x10000060`、R122 `0xA0AC858E`、R124 `0x00000056`、R131 `0x21000000`、R137 `0x22000001`、R145 `0x10000010`，其余同 V0 |
| 3 | V1L：同 V1 但帧在码流缓冲偏移 5、符号偏置 0 | 与 V1 不同处：R51 `0x000001C7`、R64 `0x10000068`、R122 `0x404C858E`、R124 `0x00000053`、R137 `0x22000000`、R145 `0x10000018`，其余同 V1 |
| 4 | V7：007 第 1 帧（帧间帧、2 个分区、版本 1），`Loc` 0 | R51 `0x0000008C`、R53 `0x0000000A`、R54 `0x0000003F`、R56 `0x00100000`、R57 `0x00004030`、R61 `0x30000000`、R63 `0x20000000`、R64 `0x10000058`、R120 `0x05804800`、R121 `0xE0003000`、R122 `0x4034BABD`、R124 `0x01000040`、R129 `0x00200000`、R130 `0x00006000`、R131 `0x21000000`、R132 `0x90000000`、R136 `0x20000000`、R137 `0x22000000`、R140 `0x10000080`、R145 `0x10000018`、R149 `0x31000000` |

### VP8 入口用例

入口的端到端与拒绝用例在 `src/rockchip/vcodec/vcodec_vp8_test.c` 的 `case_build_v0`～`case_build_overrun`。端到端的 DXVA 输入取上面 V 系列的同名输入：帧标记四项、宽高、分区数与滤波、量化字段取帧头解出的值，表面 1 = `0x20000000`（当前）、0 = `0x21000000`（上一帧）、2 = `0x22000000`（替代），黄金帧号 `0x7F`，分段图 64 字节。写表逐条与第 6 节的映像相同：107 条、寄存器 50～158 除 55、58、偏移升序，地址标志只加在值非 0 且在本格式地址表里的 8 条上。

| # | 用例 | 期望 |
|---|---|---|
| 1 | 端到端 001 第 0 帧（关键帧），`SegmapCpu` 先填 `0xA5`、`SegmapSize` 64 | `OK`；格式 `0x20A`；107 条、标地址 8 条（61、63、64、131、136、137、145、149；只有一个分区，140～144、146、147 为 0）；每条的值等于 V0 的映像；`SegmapCpu` 64 字节全 0；`ProbCpu` 等于 `vcodec_vp8_probs_pack` 的输出；`Out->Hdr` 等于 `vcodec_vp8_hdr_parse` 的结果；`Out->Mismatch` NULL |
| 2 | 端到端 001 第 1 帧（帧间帧），`SegmapCpu` 填 `0xA5` | `OK`；107 条、标地址 8 条、每条的值等于 V1 的映像；`SegmapCpu` 不变 |
| 3 | 第 1 帧，DXVA `first_part_size` 97 | `TAG`、`first_part_size`，值 98 |
| 4 | 第 1 帧，DXVA `frame_type` 0 | `TAG`、`frame_type`，值 1 |
| 5 | 第 1 帧，DXVA `show_frame` 0 | `TAG`、`show_frame`，值 1 |
| 6 | 第 0 帧，DXVA `width` 160；`height` 128 | `DIMENSION`、`width`，值 176；`DIMENSION`、`height`，值 144 |
| 7 | 第 1 帧，DXVA `filter_level` 5 | `OK`；`Out->Mismatch` `filter_level`、`Out->MismatchHdr` 0、`Out->MismatchDxva` 5；寄存器 129 按 DXVA 的 5 写（`0x00140000`），寄存器 50 的关去块位随非 0 档位清 0 |
| 8 | 第 0 帧，`SliceBytesInBuffer` 比 `StreamLength` 多 1 | `SLICE`、`slice.bytes_in_buffer`，值 664 |
| 9 | 第 0 帧，`wBadSliceChopping` 1 | `SLICE`、`slice.bad_slice_chopping`，值 1 |
| 10 | 第 0 帧，`StreamGpu` `0x10000004`；`ProbGpu` `0x30000010`；`SegmapGpu` `0x31000004` | `ALIGN` `stream_gpu`、`prob_gpu`、`segmap_gpu`，各取修改后的值 |
| 11 | 第 1 帧，当前表面 1 的 `Luma` 0 | `SURFACE`、`CurrPic.Index7Bits`，值 1 |
| 12 | 第 1 帧，黄金帧 `Index7Bits` 3、表面 3 的 `Luma` 0 | `SURFACE`、`gld_fb_idx`，值 3 |
| 13 | 帧头截短：第 0 帧帧标记改 `D0 02 00`（第一分区 22 字节） | `HDR_OVERRUN`、`first_partition.bits`，值 183（原样从解析返回） |
| 14 | 第 0 帧，`ResvStart` `0x30000000`、`ResvSize` `0x1000`（覆盖概率表） | `WTAB`；`SubCode` `VCODEC_WTAB_REJ_IOVA_RESV`、`Reg` `0x0F4`、`Field` `entry.value`、`Value` `0x30000000` |

第 3～6 行的 DXVA 一侧是宿主解析器没更新或填错时的取值；第 7 行覆盖"只报告不拒绝"的一条，寄存器的滤波、量化一律取 DXVA 的值。拒绝用例各核原因码、字段名与取值（写表拒绝另核 `SubCode` 与 `Reg`），并核拒绝之后出参没有被填。

### 映像发出用例

用例在 `src/rockchip/vcodec/vcodec_vdpu121_test.c` 的 `case_emit`。期望按内核共享头 `driver/video_wtab.h` 的规则：单元 4 的 107 个可写偏移各一条、按偏移升序，地址标志只加在值非 0、且在本格式地址表里的条目上；参考脚本 `vlleg_ref.py` 第 1 节列出同一组偏移与条数。

| # | 用例 | 期望 |
|---|---|---|
| 1 | MPEG-2 映像（720×480），寄存器 61、63、64、131、134、135、148 依次为 `0x10000000 + i × 0x00100000`、62 为 0，`emit(…, 0x205, …)`，无预留区 | `OK`；107 条；第一条偏移 `0x0C8`、末条 `0x278`；不出现 `0x0DC`、`0x0E8`；标地址 7 条；`0x0F8` 那条值 0、不标地址 |
| 2 | VP8 映像（176×144），15 个地址寄存器非 0，136 = `0x20040001` | `OK`；标地址 15 条；`0x220` 那条值 `0x20040001` |
| 3 | 同第 1 例，但映像按 `DecMode` 6 初始化（寄存器 53 = 6），格式写 `0x205` | `FORMAT`，`Reg` `0x0D4`，`Value` 6，`Field` `entry.dec_mode` |
| 4 | 同第 1 例，预留区 `[0x10000000, 0x11000000)` | `IOVA_RESV`，`Reg` `0x0F4`，`Value` `0x10000000`，`Field` `entry.value` |
| 5 | 同第 1 例，格式写 `0x300` | 头里单元成 5，共享头按单元 5 的范围拒绝：`RANGE`，`Reg` `0x0C8` |
| 6 | 映像为空；写表为空 | `MAGIC`，`Field` 为 `img` / `priv` |

- 107 条与偏移范围来自共享头的单元 4 范围 0x0C8～0x278 减去 0x0DC、0x0E8；地址表按格式取（MPEG 系 8 个、VP8 15 个），见 [公共层的接口](../common/reference.md)第 2.1 节。
- 第 3 例的 `Value` 6 是写表里 `0x0D4` 的值（寄存器 53 按 `DecMode` 6 写出），共享头比它的低 4 位与格式号低 4 位。

## 开发板测试

本模块为纯逻辑，不直接访问设备；寄存器映像在开发板上的效果由解码探针覆盖，无可见画面。VDPU121 按驱动缺省按需上电（基础 INF 写入 `Parameters\VideoLegacy` = 1，缺项时驱动同样按缺省开；写成 0 才关闭），不需要改开关或重启 GPU 设备：

1. 缺省状态下运行 `vdecprobe-arm64.exe -mpeg2`、`vdecprobe-arm64.exe -mpeg1`、`vdecprobe-arm64.exe -mpeg4` 与 `vdecprobe-arm64.exe -vp8`：末行均为 `fail=0 exit=0`，条数以各自的 `RESULT` 原文为准（`pass` 不为 0），换向量后随生成头重算并更新下面的验证记录。
2. 运行 `vdecprobe-arm64.exe -d3d11legacy`：末行以 `RESULT` 原文为准（`fail=0`、`pass` 不为 0），换向量后随生成头重算。
3. 运行 ARM64、x64、x86 三个架构的 `vdecprobe -d3d9mpeg2`：末行各自以 `RESULT` 原文为准（`fail=0`、`pass` 不为 0），换向量后随生成头重算。
4. 核对 GPU 内核驱动日志：不含 `video: v121 job` 的失败行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | 30.0.1122.648 | `VideoLegacy` = 1 时 `vdecprobe -mpeg2`：满足。`RESULT pass=44 fail=0 exit=0` |
| 2026-11-22 | 30.0.1122.648 | `vdecprobe -d3d11legacy`：满足。`RESULT pass=34 fail=0 exit=0`，`TEST d11_mpeg2-matrixbench PASS` |
| 2026-11-22 | 30.0.1122.648 | ARM64、x64、x86 三个架构的 `vdecprobe -d3d9mpeg2`：满足。均为 `RESULT pass=5 fail=0 exit=0` |
| 2026-11-22 | 30.0.1122.648 | GPU 内核驱动日志：满足。没有 `video: v121 job … failed (`，没有私有数据长度的拒绝行，E 行 0 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-LEGCY:direct`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/vdpu121_regs.h`、`mesa:src/rockchip/vcodec/vcodec_vdpu121*`、`mesa:src/rockchip/vcodec/vcodec_mpeg2*`、`mesa:src/rockchip/vcodec/vcodec_mpeg4*`、`mesa:src/rockchip/vcodec/vcodec_vp8*`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-LEGCY:direct` | — |

- `direct` 判"开发板测试"第 1 条的四种格式直接提交（`-mpeg2`、`-mpeg1`、`-mpeg4`、`-vp8`）与内核日志干净：不写开关、不重启，按缺省状态验证；前提由切片的 `Preflight` 读 `Parameters\VideoLegacy` 判（不是没写或 1 时判 `INVALID`）；离屏、没有可见画面、不需要有人在场。第 2、3 条在判据文件里没有切片，本表不判。