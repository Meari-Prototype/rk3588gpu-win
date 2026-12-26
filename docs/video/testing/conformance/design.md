# 一致性码流测试的设计

本文件写一致性码流的公共层由哪几部分组成、逐帧 MD5 的口径、对照的规则、容器与段名的取法、WebM 拆包认哪些元素，Annex B 码流的分帧与输出次序，以及由文件建段、子段切分与结果分类。

- 文档号：`VID-TEST-CONF`。

## 组成

公共层分三个头，函数都是 `static inline`、不建窗口、没有全局可写状态；多数由调用方给缓冲与出参数组，两处按文件的实际项数分配表（逐帧清单与 WebM 拆包，见下文）。

| 头 | 内容 | 约束 |
|---|---|---|
| `vdecprobe_conf.h` | 逐帧与整段的 MD5 上下文、一帧的哈希入口、期望的读入、对照结论、容器嗅探、段名、摘要与十六进制互转 | 不调系统接口、没有全局可写状态；逐帧清单的表按文件的实际行数分配（`VdcLoadFrameList`），调用方以 `VdcFrameListFree` 释放 |
| `vdecprobe_webm.h` | WebM/Matroska 最小拆包的结构与函数 | 文件字节的缓冲由调用方持有；块表与帧表按文件里的实际数目分配，调用方以 `VdwWebmFree` 释放；拆包失败时按调用方给的前缀写一行 |
| `vdecprobe_confseq.h` | H.264 与 H.265 的分帧、按 id 存的参数集表、H.265 的输出过程、H.264 的段内 POC 次序 | 同上；参数集表很大，由调用方用 `malloc` 给 |

调用方的分工：解出一帧的人按输出次序把这一帧交给 `VdcHashFrame`，每帧得到 16 字节摘要、同时累加整段上下文；对照的人先读参照（`VdcParseFrameList` 读逐帧清单、`VdcParseWholeDigest` 读整段摘要），再把每帧的摘要交给 `VdcVerdictFrame`，全部送完之后 `VdcHashStreamFinal` 收尾整段、`VdcVerdictEnd` 得出整段是否相符。一帧的三种布局由 `VDC_FRAME.Layout` 选择，与调用方读回的表面排法一一对应。

整段摘要等于把各输出帧按输出次序首尾相接之后的 MD5，整段上下文与逐帧上下文因此收的是同一份字节，不需要另读一遍表面、也不缓存帧数据。这一条决定了「一段的整段 MD5」与参考 YUV 文件（按输出次序写出的 YUV）的 MD5 可以直接比。

## 逐帧 MD5 的口径

每个输出帧按亮度 Y、色度 U、色度 V 三个平面依次送入，平面内按行、行内按样本：

| 项 | 取法 |
|---|---|
| 亮度平面 | `Width × Height` 个样本，行距由调用方给 |
| 色度平面 | `(Width + 1) / 2 × (Height + 1) / 2` 个样本的 U，再同样多个 V |
| 8 位 | 每样本 1 字节，值 0～255 |
| 10 位 | 每样本 2 字节小端，值 0～1023（不左移） |

这个口径与 libvpx、libaom 的逐帧清单相同，也与 JCT-VC、JVT 的参考 YUV 相同：后者的 10 位参考 YUV 是每样本 2 字节的 I420，值不带左移；libvpx 的 10 位清单由 P010 的样本右移 6 位截成 10 位值、再按 16 位小端排成 I420 算得，口径见[解码探针的设计](../vdecprobe/design.md)的「VP9 向量的来源、参照与核对」。整段 MD5 与 fluster 一类运行器把整段输出写成 YUV 文件后算的摘要同口径：整段输出文件就是各输出帧按输出次序首尾相接。

奇数尺寸按 I420 的通行取法，色度平面向上取整：3×3 的帧取 2 列 2 行的色度，亮度第 3 行与色度第 3 行之后的字节不进 MD5。本机的码流宽高都是偶数。

## 输出裁剪的起点

一帧的 MD5 只取参数集给的可见区：HEVC 按一致性窗口（Rec. ITU-T H.265 第 7.4.3.2.1 节），H.264 按帧裁剪（第 7.4.2.1.1 节）。两者都以亮度采样为单位给出一个矩形（左、上、宽、高），`VdcCropRectHevc` 与 `VdcCropRectH264` 按 SPS 的字段给出：

| 格式 | 左、上 | 宽、高 |
|---|---|---|
| HEVC | `SubWidthC × conf_win_left_offset`、`SubHeightC × conf_win_top_offset` | 编码宽高减掉两边：`pic_width_in_luma_samples` 与 `pic_height_in_luma_samples` 各减 `SubWidthC`、`SubHeightC` 乘上左右与上下的偏移 |
| H.264 | `CropUnitX × frame_crop_left_offset`、`CropUnitY × frame_crop_top_offset` | SPS 解析给出的可见宽高（`VPH_SPS` 的 `Width`、`Height`，`VphParseSpsNal` 按第 7.4.2.1.1 节的裁剪尺寸式填入） |

HEVC 的 `SubWidthC`、`SubHeightC` 由 `ChromaArrayType` 决定：4:2:0 各为 2，4:2:2 为 2 与 1，4:4:4 与单色为 1；`separate_colour_plane_flag` 为 1 时按单色处理。H.264 的 `CropUnitX`、`CropUnitY` 由 `ChromaArrayType` 与 `frame_mbs_only_flag` 决定：4:2:0 帧编码时各为 2，场编码时 `CropUnitY` 为 4。

`VdcFrameCrop` 按矩形前移两个平面的起点：亮度从第 `Top` 行、第 `Left` 个样本起；色度从第 `Top / 2` 行、第 `Left` 个交错样本起，也就是色度第 `Left / 2` 列（三种布局都是 4:2:0）。8 位 NV12 的色度是 U、V 交错，一个色度样本 2 字节，左偏移就是字节偏移；P010 的一个色度样本是 U、V 各 2 字节，字节偏移是左偏移的 2 倍；RK 紧凑 10 位按 10 位样本排，字节偏移由位偏移折算。宽高与行距的取法不变，`CONF` 行的尺寸与 `-scan` 也不变。

RK 紧凑 10 位的起点必须落在整字节上：亮度起点是 `Left × 10` 位，色度从第 `Left` 个交错样本起，也是 `Left × 10` 位，两者都是 8 的整数倍才能按指针前移（`Left` 为 4 的倍数时可以：`Left` 为 4 时是 40 位，为 8 时是 80 位；`Left` 为 2 时是 20 位，不行）。不满足时探针不裁剪：写一行原因，含子段号、左偏移、`conf_win_left_offset`、位深与两个位偏移，并把这一段判 `error`，不静默取错样本。8 位 NV12 与 P010 不受这条限制。一致性窗口那一头的向量是自制码流（`vdecprobe_confwin_gen.py` 生成）：8 位 `yuv420p`、编码 416×240、可见 412×236，四边偏移都是 1，按 (2, 2) 起裁出 412×236。

## 三种输出布局

驱动给用户的输出面有三种排法，公共层把它们换成同一个口径：

| 布局 | 亮度 | 色度 | 10 位值的取法 |
|---|---|---|---|
| NV12 | 一行 `Width` 字节 | U、V 交错，每个样本 1 字节（U0 V0 U1 V1 …） | — |
| P010 | 一行 `Width` 个 16 位样本 | U、V 交错的 16 位样本 | 16 位小端样本右移 6 位 |
| RK 紧凑 10 位 | 一行是一条低位在前的位串 | 同样的位串，样值交错为 Cb、Cr | 按位序拆出 10 位值，不左移 |

RK 紧凑 10 位的位序：一行看成一条低位在前的位串，第 S 个样本占第 10 × S 到 10 × S + 9 位，位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本恰好 5 字节；一行从它自己的第一个字节起算，补到行距的字节不进 MD5。这个排法与寄存器库、探针 `-save` 的拆法相同，见[解码探针的接口](../vdecprobe/reference.md)第 5 节。

## 对照规则

每段一个结论，按下面的次序得出：

1. 有逐帧清单时，输出帧数与清单条数不同，或任一帧按同序号的摘要不同，记不符。第一张错帧的摘要若在清单别处出现，另记它的位置作次序线索：常见的情形是输出次序与参照次序被交换，这一行指出这一张本该排在哪里。线索只作提示，不改判定。
2. 有整段摘要时，算得的整段摘要与期望不同记不符。
3. 两项都相符记 `pass`，任一项不符记 `fail`；两项参照都没有时只判五条判据的其余四条，记 `decoded`。

输出帧比清单多或少都记不符：多出的帧与「少一帧」都会让整段摘要对不上，但逐帧清单能指出位置。第一张错帧的序号与清单里的序号都从 0 计。

## 容器与段名

容器按内容认，不看扩展名：

| 开头 | 容器 | 哪个格式组收 |
|---|---|---|
| `44 4B 49 46`（`DKIF`） | IVF | `-av1`（fourcc `AV01`）、`-vp9`（fourcc `VP90`）、`-vp8`（fourcc `VP80`） |
| `1A 45 DF A3` | WebM（EBML 头） | `-vp9` |
| 开头 `FF D8`（`SOI`） | JPEG | `-jpeg`（一份文件一段一帧） |
| 前 64 字节内有 `00 00 01` 起始码 | Annex B | `-h264`、`-hevc`；MPEG-1/2 与 MPEG-4 Part 2 的基本流以及 `.mpg` 一类的系统层封装由 `-mpeg1`、`-mpeg2`、`-mpeg4` 收（MPEG-4 的 VOS 起始码是 `00 00 01 B0`，与序列头同一条起始码前缀） |
| 其余 | 不是这四种 | 不接 |

JPEG 在认 Annex B 之前判：一幅图的量化表或熵编码段里可能出现 `00 00 01`，先认 `FF D8` 才不会把它当成 Annex B。IVF 的 fourcc 与格式组不符时按坏 fourcc 拒绝，不猜容器里是什么。文件头 32 字节与每帧 12 字节帧头见[解码探针的设计](../vdecprobe/design.md)的「AV1 码流的主机侧解析」；VP9 与 VP8 的 `.ivf` 用同一个文件头与帧头，只有 fourcc 分别是 `VP90` 与 `VP80`，读帧表的入口因此按给定 fourcc 取，AV1 传 `AV01`、VP8 传 `VP80`。

段名取文件名去掉扩展名：先取最后一个目录分隔符之后的部分，再截到最后一个点。它与探针 `-av1 -file` 取段名的做法相同，因此同一份码流经不同入口得到的段名一样。

## WebM 拆包

只拆 libvpx 一致性码流用到的结构，不写通用容器库：

| 元素 | ID | 处理 |
|---|---|---|
| EBML 头 | `1A 45 DF A3` | 跳过内容 |
| Segment | `18 53 80 67` | 递归 |
| Tracks | `16 54 AE 6B` | 递归 |
| TrackEntry | `AE` | 递归，记这一条轨道的轨道号、类型与 CodecID |
| TrackNumber | `D7` | 记轨道号（vint 剥标记位） |
| TrackType | `83` | 记类型，1 为视频 |
| CodecID | `86` | 等于 `V_VP9` 时记这一条是 VP9 轨道 |
| Cluster | `1F 43 B6 75` | 递归；进簇时把簇时间戳清零，出簇时恢复 |
| Timecode | `0xE7` | 簇时间戳，1～8 字节的无符号整数；簇里的块相对它 |
| SimpleBlock | `A3` | 拆出轨道号、2 字节有符号的块内时间戳、标志与帧字节 |
| Block | `A1` | 同 SimpleBlock（在 BlockGroup 里） |
| BlockGroup | `A0` | 递归找里面的 Block |

其余元素按「知道不认识」跳过；未知长度按到父元素末尾为止处理。带了 lacing 的块不拆（本机的三段向量都不带），报失败。轨道选 `V_VP9` 的，没有时选类型 1（视频）的，再没有时选第一个；没有 Tracks 元素时全收。

块的时间戳取「所在簇的 `Timecode` 加块内 2 字节有符号时间戳」，帧按这个和升序稳定排序，相同的保持文件序（即解码序）。Matroska 的块内时间戳相对所在簇，多簇文件的每个簇都从 0 起，只按块内时间戳排会得到「各簇第 0 块、各簇第 1 块……」的次序，与文件里的块次序不同。[推断] 本机 333 份 `.webm` 与 `.mkv` 的每个簇都带 `Timecode`、都在簇里第一个块之前，其中 43 份多于一个簇；按这个和排出的次序与文件里的块次序逐块相同，改前只有 41 份的次序与文件不同（39 份 VP9 与两段 AV1 的 `.mkv`）。`libvpx-vp9-full` 的 304 份 WebM 里，改前有 39 份的帧次序与文件不同，其中 22 份 `vp90-2-14-*` 在改前的扫描里是 `error`。

簇里没有 `Timecode` 时簇时间戳按 0 计，和就是块内时间戳（单测手拼的 WebM 没有这个元素）。两种情形按失败处理，各写一行原因：簇里先出现块、后出现 `Timecode`（`cluster timecode after a block at offset <n>`），因为块的绝对时间戳要等读到它才能定，已拆出的块没法补次序；簇时间戳与块内时间戳之和超出 `int32_t`（`cluster timecode <值> + block <值> out of range`），因为截断会把块排到错的次序上。和按 64 位算，簇时间戳本身大于 `0x7FFFFFFF` 时也归后一条。

块表与帧表按文件里的实际数目分配：从 32 项起、不够时加倍，不设固定的项数上限（一致性码流的帧数从几帧到数百帧，内置向量的 64 项表只够那三段）。分配不到时写一行失败原因，含要的项数。拆包失败时已分配的表由 `VdwWebmParse` 自己释放；成功时由调用方以 `VdwWebmFree` 释放，文件字节的缓冲仍由调用方释放。

## 参照的读入次序

五个 `-file` 组（`-h264`、`-hevc`、`-vp9`、`-av1`、`-vp8`）的参照（`-md5` 的逐帧清单与 `-md5all` 的整段摘要）在找适配器、建设备之前读入并核对。逐帧清单的表按文件的实际行数分配：先按 `VdcCountFrameLines` 数非空行（跳过空行的规则与读行的规则相同），再 `malloc` 行数那么多的项，然后解析。

| 情形 | 结论 | 原因 |
|---|---|---|
| 清单读不进来、某行不是摘要行、清单为空、整段摘要不是 32 位十六进制 | `error` | 写读参照的那条说明；`TEST <段名>-init FAIL`，退出码 1，不出现适配器那一项 |
| 表分配不到 | `error` | `cannot allocate <n> entries for <文件>` |
| 参照都对、适配器或设备的前提不通 | `fail` | 第一条失败的前提（电脑上没有本驱动的适配器时就是它） |

`-jpeg -file` 的参照是 WIC 在同一份字节上解出的像素（不是摘要），同样在找适配器、建设备之前取好：段由 `VcfBuildJpeg` 建（只走标记段与能力核对），再由 `VpjParse` 走一遍、`VpjWicDecode` 解一遍。码流读不进来、标记段不成立、WIC 解不出或 WIC 报的宽高与 SOF 不同，都写 `TEST <段名>-init FAIL` 与 `result=error` 的 `CONF` 行，退出码 1，不出现 `TEST adapter`。

理由：参照文件错是输入错误，与驱动无关，在电脑上就应报出；先前表按 64 项定长开、又在找适配器之后才读，电脑上没有适配器时先报「no adapter」，90 行的场编码段清单在交回前没有暴露。现在五组在找适配器、建设备之前读入并核对参照，参照的问题因此在电脑上就能判；读码流与建段仍在码流组内、前提通过之后进行（建段本身不需要适配器，但组的入参是建好的段，拆成两段没有收益）。

## 旧格式的参照与判据

MPEG-1/2 与 MPEG-4 Part 2 的反变换只规定精度（ISO/IEC 13818-2 附录 A），另一个同样合规的参照解码器会在个别样本的最低位上与本硬件不同，因此这两类格式不用逐样本判据，也不用逐帧清单与整段摘要那两项参照（那两项按 H.264、HEVC、VP9、AV1 的码流定义）。参照是整段 I420 YUV（`-yuvref <文件>`），判据与内置向量的 MPEG 各组同一口径：

- 参照的帧字节数按显示尺寸算：`W × H + 2 × ((W + 1) / 2) × ((H + 1) / 2)`，`W`、`H` 取序列头的显示宽高。文件长度不是帧字节数的整数倍时记 `error`，原因写文件长度、帧字节数与尺寸，并在找适配器之前报出（`VclRefOpen`）。
- 参照按帧读（每帧一次 `fread`，`VclRefRead`），不整段读进内存；读出来的那一帧另按输出的排法（色度 U、V 交错）重排一份，比较对着一份视图做（`VclRefView`）。
- 逐帧四个读数（`VclCompare`）：是否逐位相同（最大偏差为 0）、偏差大于 2 的样本数（一致性测试工具 fluster 的 `PixelComparisonTest` 的违例数，`compare_yuv_files` 的容差 2）、最大偏差、超出块和容差的块数。
- 判据只有块和一项：16×16 亮度块与 8×8 色度块的样本和之差不超过块内样本数的 2 倍，用的是 `vdecprobe_mpeg2.h` 的 `VlmViewCrc`、`VlmBlockSum` 与 `VlmCheck`（内置向量各组同一份实现），不另写一份块和。
- 结论：输出帧数等于参照帧数、且每一帧超出的块数为 0 记 `pass`；否则记 `fail`，`first_bad` 写第一张超出的输出帧序号（帧数不同时写较短一侧的长度，原因写两边的帧数；已经比出更早的超差帧时保留那张，不换成帧数——规则在 `VclFrameCountVerdict`）。没有给 `-yuvref` 时只判解出帧来，记 `decoded`。
- 读数写进段末一行 `INFO`：`<段名>: legacy: <k> of <n> frame(s) bit-exact; <v> sample(s) beyond 2 (fluster pixel); max sample diff <d>; <b> of <m> block(s) beyond the tolerance (2 per sample); worst block <平面> (<x>,<y>) frame <f>`。没有超出容差的块时 `worst block` 的空位写 `-`。
- 整段摘要按输出次序算（`VclHashBegin`、`VclHashPush`、`VclHashEnd`）：锚帧的输出比解码晚一帧，因此锚帧的字节留一份，等下一次输出事件再送进摘要上下文，B 帧直接送；段的末尾补出留着的最后一张锚帧。内存里同时只有一帧。

理由：逐样本判据会把合规的硬件判成失败。同一批码流另用 FFmpeg 的 `-idct faani` 解一遍（换一种反变换，不换码流），可解的 40 段 MPEG-2 里有 9 段、18 段 MPEG-4 里有 14 段出现偏差大于 2 的样本，而块和容差只在 5 段越界。块和容差是内置向量各组一直在用的判据，两种入口因此同一口径。

## MPEG-1/2 的分帧与输出次序

一段 MPEG-1/2 基本流由 `vdecprobe_conflegacy.h` 的 `VclM2Build` 建成段。起始码走读复用 `vdecprobe_mpeg2.h` 的 `Vlm2WalkInit`、`Vlm2Next`（序列头、序列扩展、GOP 头、图像头、图像编码扩展与片的区间），`VclM2Build` 只补它不做的事：

- 图像：走读按起始码切，`00 00 01 00` 起一幅图像，起始码 `01`～`AF` 是它的片。系统层封装（`.mpg`）里的 pack、系统头与 PES 起始码由同一遍起始码扫描跳过，段里只留图像。
- 帧：帧图像（`picture_structure` 3）一幅一帧；两张场图像（1 与 2，奇偶相反）合成一帧，第二场完成这一帧（H.262 第 6.3.10 节）。`repeat_first_field` 不多出帧：它「does not affect the decoding process」（第 6.3.10 节），FFmpeg 用 `-fps_mode passthrough` 解同一批码流时也不多出帧。
- 输出次序照第 6.1.1.11 节：B 帧输出自己；I、P 帧输出上一张 I 或 P 帧，开头没有上一张时不输出；子段末尾补出最后一张。`tcela-6` 的解码次序 I P B B 因此按第 0、2、3、1 个解码帧的次序输出（这一段的帧表记 0 3 1 2）。
- 没有前向参考的 B 帧（不封闭的 GOP 开头、解过的锚帧不到两张）由走读标 `Skip`，不解、不占帧号也不占输出序号，与参照解码器跳过的帧相同。
- 语法：首个序列头之后没有序列扩展的按 ISO/IEC 11172-2 解，`codec=` 写 `mpeg1`、库的模式取 `VCODEC_MPEG2_MODE_MPEG1`；有序列扩展的写 `mpeg2`、`VCODEC_MPEG2_MODE_MPEG2`。命令行给 `-mpeg1` 还是 `-mpeg2` 不改读法，也不改段结论。
- 建段前先按同一读法扫描图像的起始码（`VclM2CheckPictureTypes`）：D 图像（`picture_coding_type` 4，11172-2 的 DC 帧内编码图像）记 `unsupported`，H.262 第 6.3.9 节那张取值表里不用的那几个（`000`、`101`～`111`）记 `error`，两种都写一行带字段与取值的原因，发生在找适配器之前。
- 子段：序列头换了显示宽高时另起子段，走读从那个序列头重新起（表面号与锚帧重新算），输出序号跨子段连续。子段表记起点、图像数、帧数、显示宽高、宏块宽高与最长的一幅图像的字节数（`VCL_M2_SUB`，码流块按 `StreamMax` 分配）；解码与扫描在每个子段开头重建缓冲。

## MPEG-4 Part 2 的分帧与输出次序

一段 MPEG-4 Part 2 基本流由 `vdecprobe_conflegacy.h` 的 `VclM4Build` 建成段。走读复用 `vdecprobe_mpeg4.h` 的 `Vlm4WalkInit` 与 `Vlm4Next`（VOS、VO、VOL、GOV 与 VOP 头，时间、参考关系与跳过），`VclM4Build` 只补它不做的事：子段切分、VOP 与帧的编号、输出次序，以及按个记下位置与长度。

- 图像单元：一个 `00 00 01 B6` 起始码一个 VOP，它的字节从起始码到下一个起始码之前（`VCL_M4_VOP` 的 `Offset`、`Bytes`）；码流块按子段里最长的一个 VOP 分配。
- 输出帧：`vop_coded` 为 1 的 VOP 一帧；`vop_coded` 为 0 的 VOP（N-VOP）不起作业、不出帧，只计数并在 `-file` 的一条 `INFO` 里报出——参照解码器对它也不出帧（FFmpeg `mpeg4videodec.c` 在 `vop_coded` 为 0 时回 `FRAME_SKIPPED`，`h263dec.c` 收到它不出帧），出帧会让帧数与参照错位。两个套件里没有这样的 VOP，单测用改写的真实 VOP 头覆盖。
- 跳过：没有两张参考的 B-VOP（不封闭 GOP 开头、`TRB`/`TRD` 的次序不成立）由走读标 `Skip`，不解、不占输出序号，与参照解码器跳过的帧相同。
- 输出次序照 H.262 第 6.1.1.11 节（FFmpeg `h263dec.c` 的 B-VOP 与 `low_delay` 两个分支同此）：B-VOP 输出自己，I、P 的 VOP 输出上一张锚帧，子段末补出最后一张。走读的 `VLM4_VOP.OutIndex` 是解码次序里的序号（内置向量那一侧按它取 CRC 与块和），带 B-VOP 的码流里它与输出次序不同，因此段表另按这条规则算一遍 `VCL_M4_VOP.Out`。
- 子段：VOL 换了显示宽高时另起子段，走读从那一串起始码重新起（表面号、参考与时间重算），输出序号跨子段连续。两个 VOL 尺寸相同（`nok_720p`）时不切子段。
- 能力之外：`Vlm4Vol` 拒绝的非矩形形状、`sprite_enable`、`not_8_bit`、复杂度估计头、`newpred_enable`、`scalability` 与 S-VOP 记 `unsupported`，原因写字段与取值（走读的 `VLM4_WALK.Reject` 由 `Vlm4RejectText` 写成一行）。库在 MPEG-4 入口对数据分割、RVLC 与降分辨率报 `TOOL`（硬件的写表没有这三项），建段时也按 `unsupported` 报出，字段取 `data_partitioned`、`reversible_vlc`、`reduced_resolution_vop_enable`：`-file` 的建段在找适配器之前，`-scan` 也不必逐帧过库才看得出这一段解不了。
- 没有 VOP 的码流（MPEG-4 短头，H.263 的语法）记 `parser`：它没有 VOS、VOL 与 VOP 起始码，探针不读。

## VP8 的 IVF

一段 VP8 的 IVF 文件由 `vdecprobe_conflegacy.h` 的 `VclV8Build` 建成段。帧表用 `vdecprobe_av1.h` 的 `VpaIvfParseFramesFourCc` 以 fourcc `VP80` 取（文件头 32 字节、每帧 12 字节帧头，见[解码探针的设计](../vdecprobe/design.md)的「AV1 码流的主机侧解析」），每帧再用 `vdecprobe_vp8.h` 的 `Vp8hParse` 读帧标记与帧头（RFC 6386 第 9.1、19.2 节），只留两项：`show_frame` 与关键帧的显示尺寸。

- 一帧一解码：每个 IVF 帧都提交（`show_frame` 为 0 的帧同样提交，后面的帧会参考它），`show_frame` 为 0 的帧不哈希、不占输出序号，段末在一条 `INFO` 里计数。两个套件里有这样的帧：`vp80-00-comprehensive-018` 是第 0 帧（29 帧输出 28）、`vp80-05-sharpness-1439` 是第 1 帧（16 帧输出 15）。
- 尺寸：段的宽高取 IVF 文件头声明的尺寸，`CONF` 与 `CONF-SCAN` 的 `size` 是它；子段的尺寸取那个关键帧头的 14 位宽高。两者不同的码流（`vp80-03-segmentation-1425`、`-1436`）因此按文件头的尺寸报读数、按关键帧的尺寸建缓冲。理由：IVF 的文件头是容器声明的显示尺寸，也是套件清单与 libvpx 工具用的那一对取值；关键帧头给的是这一段实际编出来的尺寸，建缓冲要按它。
- 子段：关键帧换了显示尺寸时另起子段，子段开头按新尺寸重建解码缓冲（四个原生缓冲、分段表与概率表），参考号重新建立（关键帧把三个参考都换成本帧），输出序号与整段摘要跨子段连续。段里的关键帧尺寸不变时只有 1 个子段。
- 判据是逐帧清单与整段摘要（`-md5`、`-md5all`）：每个显示帧按 I420 口径算 MD5，与清单同序号的一项比、同时送进整段摘要。「[对照规则](#对照规则)」的一、二两条因此原样适用；`show_frame` 为 0 的帧不进摘要，整段摘要与 fluster 套件定义的 `result` 相同。
- 建段失败（IVF 头坏、fourcc 不是 `VP80`、帧表越出文件、帧标记或关键帧头不成立）记 `error`，原因写帧序号、字段与取值。尺寸越界由库的布局一层拒（`vcodec_vdpu121_layout` 的 `SIZE`），扫描记 `unsupported`；其余被库拒的帧（帧标记、分区、表面号、写表核对）扫描记 `error`。
- `-save` 不接：比对失败的帧不写成文件。目录在启动时按 `-save` 的通用规则建好，一帧也不写，错帧的定位只用 `CONF` 的 `first_bad=` 与逐帧 `INFO` 行；H.264、HEVC、VP9、AV1 与旧格式各组的比对失败仍写成文件（排法见[解码探针的第 5 节](../vdecprobe/reference.md)）。

## JPEG 文件

一份以 `FF D8` 起头的文件由 `vdecprobe_conffile.h` 的 `VcfBuildJpeg` 建成段，一个文件一段一帧，没有子段表。

- 帧头概览：`vdecprobe_jpeg.h` 的 `VpjFrameInfo` 走一遍标记段，记 SOF 的标记、精度、宽高、分量数与前四个分量的采样因子，以及 SOS 的个数与第一个的偏移。与解码一侧的 `VpjParse` 同一读法（同一个 `VpjEntropyEnd` 跳过熵编码段），只是分量数与扫描数不设上限：判定"能力之外"要用原值，而 `VpjParse` 的四分量、四扫描是解码路径的取法（T.83 的 `B2` 有 255 个分量与 255 个扫描，`B1` 连 SOF 都没有）。没有 SOF 也没有 SOS 不算读错：它是一份只含表的简略格式——T.81 的简略格式有两类，只含表的简略格式在第 B.5 节，压缩图像数据的简略格式在第 B.4 节，完整交换格式在第 B.2、B.3 节 [参考: ext-src/itu-t81-w3c/itu-t81.pdf:31]。
- 能力核对：`VpjFileReject` 按寄存器库入口的判定次序看帧头（[JPEG 寄存器库](../../decode-regs/jpeg/reference.md)第 5 节的第 2～5、7、11 步）——没有帧头、`numComponents` 不是 1 或 3、`bitDepth` 不是 8、宽或高不在 16～4096、扫描不是 1、采样不是 4:2:0／4:2:2／4:4:4（三分量时 Cb、Cr 必须是 1×1）、SOF 不是基线 `0xC0`。库的第 5 步 `SAMPLING` 核的是调用方给的采样，不核流里的采样因子；`-jpeg -file` 建段时按 Y 的因子选定那一档，因此在这一步永不拒绝。流里的采样因子要到第 11 步随 SOF 一起核，三分量的采样核对因此排在扫描数之后：多扫描而采样也不合的流先报 `MULTI_SCAN`。步次与库相同，`-scan` 报出的第一项因此与库报出的是同一项；建段在找适配器之前，电脑上没有设备也判得出结论。
- 段的读数：宽高取 SOF 的显示尺寸，编码尺寸按 16 取整（硬件按 align16 写输出），位深恒 8，帧数与输出数都是 1，子段数 1。
- 解码与判据（`-jpeg -file`）：`VpjParse` 的结果与 WIC 的像素参照在找适配器之前取好，这一帧经 `VpjFileImage` 在 RKJPEGD 的上下文上直接提交，判据沿用 `-jpeg` 组（`VpjJudgeNv12`：亮度与色度 PSNR 都不低于 40 dB）。`CONF` 行 `frames=1/1`，`md5=` 是硬件输出按 I420 口径算的一帧摘要、右边恒为 `-`（参照是像素不是摘要），PSNR 写进 `INFO` 行。
- 参照的限制：WIC 的平面 Y/Cb/Cr 变换（`IWICPlanarBitmapSourceTransform`）对 RGB 源不支持——三个分量都不降采样、分量号是 R、G、B 的图在 `DoesSupportTransform` 上回 `Supported=0`，这一段记 `error`，原因写 WIC 那一步与 `hr`。扫描不看 WIC，同一段仍是 `ok`：它判的是硬件的能力，不判输出。

## H.264 的分帧

一段 Annex B 码流按「主编码图像」切开，规则取 Rec. ITU-T H.264 第 7.4.1.2.4 节：当前 VCL NAL 与本图像第一片的片头在下面任一项上不同，它就是新图像的第一片。

| 条件 | 比较的语法元素 |
|---|---|
| 1 | `frame_num` |
| 2 | `pic_parameter_set_id` |
| 3 | `field_pic_flag` |
| 4 | `bottom_field_flag`（两片都是场时） |
| 5 | `nal_ref_idc`，且其中一个是 0（等价于两片的「是否为参考」不同） |
| 6 | `pic_order_cnt_type` 都为 0 时的 `pic_order_cnt_lsb` 与 `delta_pic_order_cnt_bottom` |
| 7 | `pic_order_cnt_type` 都为 1 时的两个 `delta_pic_order_cnt` |
| 8 | `IdrPicFlag` |
| 9 | 两片都是 IDR 时的 `idr_pic_id` |

片之前的非 VCL NAL（AUD、SPS、PPS、SEI、序列与码流结束、填充、扩展）也结束上一张图像，依据是同节的 NOTE 2。每张图像给出各片在整段码流里的位置与长度、激活的 SPS 与 PPS、第一片的 NAL 类型、POC（按 8.2.1 推出的两场 `TopFieldOrderCnt` 与 `BottomFieldOrderCnt`）、是否 IDR；H.264 没有 `pic_output_flag`，每张图像都记要输出。

片数据分割（NAL 类型 2、3、4）与 FMO 不处理：前者没有完整的片头，后者的片组映射表探针不解析，遇到时按不支持拒绝并写出 `nal_unit_type` 的取值。

## H.265 的分帧

`first_slice_segment_in_pic_flag` 为 1 的片段 NAL 是新图像的第一片，其余片段归上一张图像。`end_of_sequence_rbsp()`（NAL 类型 36）与 `end_of_bitstream_rbsp()`（37）不是图像，它们把「下一张图像紧跟 EOS」记在分帧现场；第 8.1.3 节的 `NoRaslOutputFlag` 随图像交出。每张图像另给出 `pic_output_flag`（PPS 的 `output_flag_present_flag` 为 1 时才有此语法元素，缺省为 1）与 `no_output_of_prior_pics_flag`（只有 IRAP 有）。

片头的解析按第 7.3.7.1 节。DXVA 的两项核对（`ucNumDeltaPocsOfRefRpsIdx`、`wNumBitsForShortTermRPSInSlice`）在显式参考集上要先知道参考集合的项数与位数，解析器因此按解析结果重试，最多三次；这与向量生成器的做法相同。

## 参数集表

id 的取值范围按第 7.4.2.2 节：H.264 的 SPS 32 个、PPS 256 个；H.265 的 VPS 16 个、SPS 16 个、PPS 64 个。遇到即解析存入，同 id 覆盖；图像开始时按片头的 `slice_pic_parameter_set_id` 激活 PPS，再按 PPS 的 `pps_seq_parameter_set_id` 找 SPS。VPS 只记 id：它的取值不影响解码。

表按 id 存，同一 id 的再次定义覆盖同一项，因此一张图像不能只留指向表项的指针。H.264 的分帧在交出一张图像时把它当时激活的 SPS 与 PPS 复制到这张图像上（`VCF_H264_PIC` 的 `Sps`、`Pps`），图像的 `Sps`、`Pps` 指回副本，解码前填 DXVA 与重解片头都读副本。带图像级缩放表的码流会在每张图像之前重新定义同一个 `pps_id`：`FRExt1_Panasonic` 的八张图像依次用序列级表、回退规则、缺省表与三种显式表定义 `pps_id` 0，只读表项的最后一次定义会让八张图像的缩放表都变成最后那一份。

H.265 一侧不按图像各复制一份 SPS：一张图像一份 18 KB，一段数百张图像时可达数 MB，而绝大多数码流从不重定义。分帧交出图像时，把这一张激活的 SPS、PPS 与同一 id 上一份留存的定义逐字节比较：相同则共用一份，不同则另存一份（`VCF_HEVC_SPS_DEF`、`VCF_HEVC_PPS_DEF`），图像的 `Sps`、`Pps` 指向它激活的那一份。内存与「被图像用到的定义」数成正比，不重定义的码流只有一份；建段函数在段结束时释放全部留存。VPS 只记 id，其取值解码不用，不需要留存。`RAP_B_Bossen_2` 的 `sps_id` 0 先后定义为 448×256（一致性窗口裁到 416×240）、416×240 与 448×256，每张图像按自己那一份建段，这一段因此有 3 个子段。

表的大小与做法：H.264 的一份 SPS 约 1.7 KB、一份 PPS 约 0.5 KB，整表约 190 KB；H.265 的一份 SPS 约 18 KB（含 64 组短期参考集），整表约 360 KB。`sizeof (HPHE_SPS)` 为 18360 字节、`sizeof (HPHE_PPS)` 为 1328 字节，每留存一份定义就另占这么多；留存的份数不超过图像数（每张图像至多新增一份），不重定义的码流只有一份。表由调用方用 `malloc` 给，不放在线程栈上。分帧函数不再用「只取第一段 SPS 与第一段 PPS」的做法：只有一份参数集的码流两者结果相同，多份时只有按 id 存表才解得对（本机的 `PPS_A_qualcomm_7` 有 6 个 PPS、`VPSSPSPPS_A_MainConcept_1` 有 6 个 SPS）。

## HEVC 的输出次序

按 Rec. ITU-T H.265 附录 C.5.2.2～C.5.2.4 写成与解析无关的状态机：输入是每张图像的 POC、是否 IRAP（IDR、CRA、BLA）、是否 RASL、`pic_output_flag`、`no_output_of_prior_pics_flag` 与第 8.1.3 节的 `NoRaslOutputFlag`（建段按「段首」「紧跟 EOS」算好随图像交出，状态机读它、不另算），输出是这一步撞出的图像。

解码前的处理（C.5.2.2）：

| 当前图像 | 处理 |
|---|---|
| IRAP 且 `NoRaslOutputFlag` 为 1，不是码流第一张 | 先定 `NoOutputOfPriorPicsFlag`：CRA 一律为 1，其余取片头的 `no_output_of_prior_pics_flag`。为 1 时清空 DPB、不输出；为 0 时反复撞出全部 |
| 其余 | 清掉不待输出且不作参考的图像，再在三个条件之一成立时反复撞出 |

三个撞出条件（原文）：

1. 待输出图像数大于 `sps_max_num_reorder_pics[HighestTid]`。
2. `sps_max_latency_increase_plus1[HighestTid]` 不为 0，且至少有一张待输出图像的 `PicLatencyCount` 不小于 `SpsMaxLatencyPictures[HighestTid]`。
3. DPB 内图像数不小于 `sps_max_dec_pic_buffering_minus1[HighestTid] + 1`（`TwoVersionsOfCurrDecPicFlag` 取 0）。这一条只在解码前判。

解码后的处理（C.5.2.3）：当前图像 `PicOutputFlag` 为 1 时，先把 DPB 里待输出、输出次序在当前图像之后的图像的 `PicLatencyCount` 加一，再把当前图像记为待输出、计数置 0；然后按前两个条件反复撞出。撞出（C.5.2.4）取待输出图像里 POC 最小的一张。码流结束时撞出全部。

`SpsMaxLatencyPictures` 按规范的公式算：`sps_max_num_reorder_pics + sps_max_latency_increase_plus1 - 1`。三个参数都取最高子层的值。

`NoRaslOutputFlag` 按第 8.1.3 节：IDR、BLA、码流第一张、紧跟 EOS 的第一张为 1，其余 CRA 为 0。与 `NoRaslOutputFlag` 为 1 的 IRAP 关联的 RASL（NAL 类型 8、9）不解码、不输出，依据是第 8.3.3.1 节的 NOTE；状态机对它们回「跳过」，建段函数因此不建这一帧。关联按解码次序判，中间夹着 RADL 等别的图也算，因此状态机的「跳过 RASL」标志留到下一个 IRAP 再改：`NUT_A_ericsson_5` 的第 23 张 `BLA_W_LP` 之后先有两张 RADL、再是两张 RASL，36 张图像输出 34 张。

撞出与排序用的 POC 按第 8.3.1 节推：高位取 0 的条件是 IRAP 且 `NoRaslOutputFlag` 为 1（不是片头的 `no_output_of_prior_pics_flag`），`prevTid0Pic` 不取 RASL、RADL 与子层非参考图。建段时每张图像的 POC 与 `NoRaslOutputFlag` 由 `vdecprobe_confseq.h` 的 `VcsHevcClosePicture` 一次算出（`HphePocDeriveEx`、`HphePocUpdateEx`），输出过程直接用这个 POC 与这个 `NoRaslOutputFlag`，不另算。推法与本机 147 份码流的读数见 [vdecprobe/design.md](../vdecprobe/design.md)「POC（第 8.3.1 节）」。

状态机不模拟参考标记：不输出的图像不进 DPB，输出过的图像立即离开 DPB。因此上表第 3 条里的「DPB 内图像数」等于待输出图像的个数，参考标记参与的那部分撞出时机（参考图像占满 DPB 时的提前撞出）要等参考标记与输出撞出一起做。

## H.264 的参考标记与不存在帧

参考图像的标记按 Rec. ITU-T H.264 第 8.2.5 节，一次调用处理一张图像（`vdecprobe_h264.h` 的 `VphDecodePictureEx`）：IDR 图像先把全部参考标为「不再被参考」（第 8.2.5.1 节第 2 步 a），`long_term_reference_flag` 为 1 时这一帧记长期下标 0、`MaxLongTermFrameIdx` 取 0，否则 `MaxLongTermFrameIdx` 取「没有长期下标」；每一张参考图像各做一次标记，帧图像与场图像（含互补参考场对的第二场）都一样：非 IDR 的参考图像按 `adaptive_ref_pic_marking_mode_flag` 二选一，为 0 时走滑动窗口（第 8.2.5.3 节），为 1 时按码流次序执行 `memory_management_control_operation`（第 8.2.5.4 节）；没有被命令 6 记成长期参考的图像记成短期参考（第 8.2.5.1 节第 3 步）。非参考图像不做标记。IDR 帧只在第一场上清参考：同一帧的第二场也是 IDR 图像，再照第 8.2.5.1 节第 2 步 a 清一次会把第一场一起清掉，而第一场正是这一帧自己要用的参考。同一张图像的各片只清一次这一点与 FFmpeg 相同：`idr_cleared` 是 `decode_nal_units` 的局部变量，一张图像里清过一次之后各片不再清 [参考: ext-src/ffmpeg-libavcodec/libavcodec/h264dec.c:636,641,698-701]。

六种命令的语义（第 8.2.5.4.1～8.2.5.4.6 节）。记 `picNumX = CurrPicNum − ( difference_of_pic_nums_minus1 + 1 )`，`CurrPicNum` 在帧图是 `frame_num`、在场图是 `2 × frame_num + 1`：

| 命令 | 作用 |
|---|---|
| 1 | 取消 `picNumX` 指的短期参考。帧图作用于整帧或整个互补参考场对；场图只作用于那一场，同一帧另一场的标记不变。 |
| 2 | 取消 `LongTermPicNum` 等于 `long_term_pic_num` 的长期参考，帧图与场图的分别同上。 |
| 3 | 把 `picNumX` 指的短期参考改成长期参考、下标取 `long_term_frame_idx`。这个下标已分给别的图像时先取消那一张（本场所在的那一帧不动）；`picNumX` 不得指不存在帧。 |
| 4 | `MaxLongTermFrameIdx` 取 `max_long_term_frame_idx_plus1 − 1`，为 0 时取「没有长期下标」；下标更大的长期参考取消。 |
| 5 | 全部参考取消，`MaxLongTermFrameIdx` 取「没有长期下标」。 |
| 6 | 本张记长期下标 `long_term_frame_idx`；这个下标已分给别的图像时先取消，占用者是本场所在的那一帧时不动。 |

图片号按第 8.2.4.1 节：短期参考的 `FrameNumWrap` 取 `FrameNum`，比当前 `frame_num` 大时减 `MaxFrameNum`；帧与互补参考场对的 `PicNum` 是 `FrameNumWrap`，场的 `PicNum` 与当前场同奇偶时是 `2 × FrameNumWrap + 1`、异奇偶时是 `2 × FrameNumWrap`。长期参考的 `LongTermPicNum` 在帧图是 `LongTermFrameIdx`，在场图同奇偶是 `2 × LongTermFrameIdx + 1`、异奇偶是 `2 × LongTermFrameIdx`。

滑动窗口（第 8.2.5.3 节）：参考帧、互补参考场对与不成对的参考场合计等于 `Max( max_num_ref_frames, 1 )` 时，`FrameNumWrap` 最小的那个短期参考取消参考，帧与场对连两场一起。第 8.2.5.3 节首款只豁免一种情形：当前的场是互补参考场对的第二场、第一场已被标为短期参考，这时不做滑动窗口，第二场随之记短期参考。第一场不是短期参考（例如已是长期参考）时第二场仍然做滑动窗口，之后按第 8.2.5.1 节第 3 步记短期参考，于是那一项出现一场长期、一场短期。参考 DPB 一帧一项：两场可以一场短期、一场长期（MMCO 作用于单个场的中间态），两场都不再被参考时这一项离开参考 DPB（第 8.2.5 节的 NOTE 2）。

接不上 `PrevRefFrameNum` 的 `frame_num` 算跳号。`PrevRefFrameNum`（第 7.4.3 节）在 IDR 取 0、上一张含 MMCO5 时取 0、跳号之后取最后一个不存在帧的 `frame_num`，否则取上一个参考图像的 `frame_num`；非参考图像不更新它，也会触发跳号（第 8.2.5.2 节的 NOTE 1）。`gaps_in_frame_num_value_allowed_flag` 为 1 时按第 7.4.3 节伪代码里 `UnusedShortTermFrameNum` 的取值次序（从 `( PrevRefFrameNum + 1 ) % MaxFrameNum` 起逐个加一，到当前 `frame_num` 之前为止）逐个处理，每个先做滑动窗口，再生成一张标为「不存在帧」且「短期参考」的帧：这类帧进参考 DPB、占一个表面号、不解码也不输出，在 `RefFrameList` 里置 `NonExistingFrameFlags` 的对应位。标志为 0 而 `frame_num` 接不上时是码流不合规或探针的 DPB 与码流不一致，运行器按 `error` 记，写出 `frame_num` 与 `PrevRefFrameNum`。参考标记指的图像不在参考 DPB 里、或长期下标超过 `MaxLongTermFrameIdx` 时同样按 `error` 记：一致性码流合规，找不到说明两个 DPB 已经不一致，继续解下去会把错传到后面每一张图像。

含 MMCO5 的图像（第 8.2.1 节末段与第 7.4.3 节）：解码用归零之前的 POC，进参考 DPB 与排输出次序用归零之后的 POC。`tempPicOrderCnt` 是 `PicOrderCnt( CurrPic )`：帧取两场较小值；场图像（互补参考场对的每一场各是一张图像，各做一次归零）取它自己的那一项——顶场取 `TopFieldOrderCnt`、底场取 `BottomFieldOrderCnt`。按第 8.2.1 节末段的两个式子，`TopFieldOrderCnt` 与 `BottomFieldOrderCnt` 都减这同一个值：本场那一项减后为 0，另一场是库里按同一偏移推出来的一个值（只为场对那一项备用，不参与本场），也一起减。此后这一张按 `frame_num` 为 0 推断，`PrevRefFrameNum` 取 0。下一张图像的 POC 从归零之后的值起算：第 8.2.1.1 节的 `prevPicOrderCntMsb` 取 0、`prevPicOrderCntLsb` 取上一张归零之后的 `TopFieldOrderCnt`（上一张是底场时取 0）；第 8.2.1.2、8.2.1.3 节的 `prevFrameNum` 与 `prevFrameNumOffset` 取 0。按这四条改写「上一条图像」的几个值之后，下一张不需要另存「上一张含 MMCO5」的标志。

## H.264 的输出次序

按 Rec. ITU-T H.264 附录 C.4 写成第二个与解析无关的状态机（`vdecprobe_confseq.h` 的 `VCS_H264_OUTPUT`；`VcsH264OutputStep` 走一步、`VcsH264OutputFlush` 收尾）。输入是每张图像的输出单元号、归零之后的 `PicOrderCnt( )`、是否参考、是否 IDR、`no_output_of_prior_pics_flag`、是否含 `memory_management_control_operation` 5、是否互补场对的第二场，以及「这一步之后不再被参考的单元号」；输出是这一步撞出（含非参考图的直接输出）与被丢弃的单元号，都不带表面号。

帧缓冲表 16 项，每项记输出单元号、`PicOrderCnt( )`、「待输出」与「仍被参考」两个标志；表里用着的项数就是 C.4 的 DPB fullness。「仍被参考」不自己推：参考 DPB（`vdecprobe_h264.h`）每步报出这一步不再被参考的单元号，状态机在 C.4.4 之前先清掉这些单元的参考位——标记（第 8.2.5 节）本来就在 C.4.4 与 C.4.5 之前做，同一步里就能把失去参考的帧缓冲清掉。

一步的次序照 C.4.1。不存在帧由调用方按 C.4.2 逐个作为独立的一步传入，在它所跟随的那张图像之前：

| 这一张 | 做法 | 依据 |
|---|---|---|
| 不存在帧 | 清掉「不待输出且不被参考」的帧缓冲；没有空帧缓冲时反复撞出；存入，记「不待输出」且仍被参考 | C.4.2 |
| IDR 或含 MMCO5 | IDR 且 `no_output_of_prior_pics_flag` 为 1 时清空全部帧缓冲，其中待输出的记为丢弃；否则先清掉「不待输出且不被参考」的，再反复撞出到没有待输出的 | C.4.4 |
| 其余图像 | 清掉「不待输出且不被参考」的帧缓冲 | C.4.4 首段 |
| 互补场对的第二场 | 第一场所在帧缓冲还在时并入它，把这一对重新记成「待输出」（第一场那一项若已被撞出而仍被参考，不重新置上就不会再输出），第二场仍是参考图时补上参考位，帧缓冲的 `PicOrderCnt( )` 取两场较小值，不占新的帧缓冲 | C.4.5.1、C.4.5.2 首款 |
| 参考图 | 没有空帧缓冲时反复撞出；存入，记「待输出」 | C.4.5.1 |
| 非参考图 | 有空帧缓冲时存入并记「待输出」；没有时，本张的 `PicOrderCnt( )` 小于全部待输出图像则直接输出（不占帧缓冲），否则撞出一张后重复本款。待输出的图像一个也没有时「小于全部待输出图像」空真成立，本张直接输出 | C.4.5.2 |
| 撞出 | 取待输出帧缓冲里 `PicOrderCnt( )` 最小的一个输出、记「不待输出」；它不被参考时清空这个帧缓冲 | C.4.5.3 |
| 码流结束 | 反复撞出到没有待输出的帧缓冲；仍被参考的留下 | C.4.5.3 |

撞出不释放仍被参考的帧缓冲：「撞出一张」不等于「腾出一个空位」。非参考图那一款里撞出的若是参考图，DPB 仍是满的，要接着比 `PicOrderCnt( )` 或再撞一张；待输出撞空之后本款以直接输出结束，待输出的集合为空时不会再去撞。`no_output_of_prior_pics_flag` 为 1 时被丢弃的图像仍然解码（后面的图像可能已经引用过它），只是不输出、不占输出序号。

撞出时没有待输出的帧缓冲返回 `VCS_ERR_STATE`，只有参考图与不存在帧两款能走到：两者都要一个空帧缓冲（C.4.5.1 的存入、C.4.2 的存入），而 DPB 已满、待输出又已撞空，说明调用方报出的参考状态与输出状态不一致。

限制：场对的第二场带 `memory_management_control_operation` 5 时，C.4.4 按原文先把待输出的帧缓冲全部撞出，第一场那一项仍被参考、留在表里随第二场并入，这一帧于是输出两次；本机的场编码码流没有这种组合。第二场是 IDR 图像时 C.4.4 的另一支只清待输出的、把第一场记为丢弃，帧缓冲随即为空，第二场存进新的帧缓冲，这一帧此后只输出一次。按定义 3.37（第 1945～1950 行），第二场是 IDR 图像或带 `memory_management_control_operation` 5 时两场不构成互补参考场对。并场规则（`vdecprobe_conffile.h` 的 `VcfH264Units`）两者都查：第二场的 `VPH_MARKING` 带命令 5 时不并，两场各自成一个输出单元，第二场因此不带「第二场」标志、走不到上一句的限制；尝无这样的场编码码流。

DPB 大小由 Init 的参数给，调用方按 A.3.1 算：`Min( MaxDpbMbs / ( PicWidthInMbs × FrameHeightInMbs ), 16 )`，`MaxDpbMbs` 按 `level_idc` 取表 A-1（`level_idc` 为 11、`constraint_set3_flag` 为 1 且 profile 不是 High 一族时按 level 1b 的 396）；SPS 带 `bitstream_restriction` 时取 `Max( 1, max_dec_frame_buffering )`。子段开始时重新 Init，切之前先把上一子段撞完。

与 HEVC 一侧（C.5.2）的异同：两侧都是「一步一张、撞出取 POC 最小、结束时撞完」，结果都写成输出次序表；H.264 的撞出时机取决于帧缓冲占用（参考图占着的缓冲撞出后仍是满的），要维护「仍被参考」，HEVC 那侧的撞出条件只看待输出数与 reorder、时延参数，不需要参考标记。HEVC 的 RASL 跳过与 H.264 的丢弃相对应：都不占输出序号。

文件建的段与扫描用的是本节这个状态机：`VcfH264OrderAndSplit` 在建段时走一遍得到输出次序表与丢弃表，`-h264 -file` 按这张表哈希与释放表面。旧的段内次序 `VcsH264OutputOrder`（段内 POC 升序）保留不删，它的两项单元测试不改即过，文件建的段不再调用它；`no_output_of_prior_pics_flag` 为 1 的 IDR 在新路径里由 C.4.4 记为丢弃，不再因它拒绝整段。

## 由文件建段与子段

一段磁盘上的码流先按内容认容器，再由 `VcfBuild`（`vdecprobe_conffile.h`）按格式建成段。段结构沿用各组向量头的段结构，另记输出次序表与「没有 CRC、按输出次序给 MD5」的标记（`HasCrc` 为 0）。建段函数分配缓冲，`VcfSegFree` 释放；失败时写一行原因，含对象、字段与取值。段名取文件名去掉扩展名。

| 格式 | 建段的来源 | 段的尺寸与位深 | 子段切分 |
|---|---|---|---|
| H.264 | `VcsH264Split` 按片头切开主编码图像（片头用 `VphParseSliceHeaderNalEx`，每张带自己的 `VPH_MARKING`；SP、SI 片按[结果分类](#结果分类)报 `unsupported`），记每张的片位置与 POC；`VcfH264OrderAndSplit` 一步里同时走参考 DPB（`VphDecodePictureEx`）与输出 DPB（附录 C.4 的状态机），得到输出次序表、丢弃表与每张图像之前新加的不存在帧数 | 首张 SPS 裁剪后的宽高；亮度位深加 8 | IDR 处 SPS 的宽、高、色度格式或两个位深变化时另起一段 |
| HEVC | `VcsHevcSplit` 分帧并激活按 id 存的 SPS、PPS；逐帧按附录 C.5.2 的输出过程排序，被跳过的 RASL 不建帧 | 首张 SPS 去掉一致性窗口后的宽高；亮度位深加 8 | IRAP 处上述五项之一变化时另起一段 |
| VP9 | WebM 用 `VdwWebmParse`、IVF 用 `VpaIvfParseFramesFourCc` 以 `VP90` 拆帧；每帧用 `Vpp9SplitSuperframe` 拆超帧、`Vpp9ParseHeader` 记显示与隐藏 | 全段最大的宽高；位深与 profile 取首个帧头 | 不切 |
| AV1 | IVF 帧表、Matroska 的块，或由 `-obu` 点明的附录 B 长度前缀与第 5.2 节的时间分隔符（`Vpda1WalkUnits` 走一遍）；这一遍同时数提交帧、显示帧与按操作点 0 丢弃的 OBU，取每个时间单元的位深与最大帧尺寸 | 位深取第一个有帧的时间单元；宽高在 IVF 取文件头，其余取子段内最大的帧尺寸（`Pic`） | 序列头之间的位深变化时另起一段（`VcfBuildAv1` 排 `SubStart`） |
| VP8 | `VclV8Build`（`vdecprobe_conflegacy.h`）按 fourcc `VP80` 取 IVF 帧表，逐帧用 `Vp8hParse` 读帧标记与关键帧头，按个记下位置、是否显示与所属子段 | IVF 文件头声明的宽高（个别码流留 0 时取第一个关键帧头）；位深恒 8 | 关键帧换了显示尺寸时另起一段 |
| MPEG-1/2 | `VclM2Build`（`vdecprobe_conflegacy.h`）按起始码切图像与片，走读复用 `Vlm2WalkInit`、`Vlm2Next`，只补子段切分、图像与帧的编号、输出次序，并按幅记下位置与长度 | 首个子段的显示宽高；位深恒 8 | 序列头换了显示宽高时另起一段 |
| JPEG | `VcfBuildJpeg`（同一头）读一份以 `FF D8` 起头的文件，`VpjFrameInfo` 走一遍标记段取帧头概览，`VpjFileReject` 按库的判定次序核能力 | SOF 的显示宽高（编码尺寸按 16 取整）；位深恒 8 | 不切（一个文件一帧） |
| MPEG-4 Part 2 | `VclM4Build`（同一头）按起始码切 VOS、VO、VOL、GOV 与 VOP，走读复用 `Vlm4WalkInit`、`Vlm4Next`，只补子段切分、VOP 与帧的编号、输出次序，并按个记下位置与长度 | 首个子段的显示宽高；位深恒 8 | VOL 换了显示宽高时另起一段（两个 VOL 尺寸相同时不切） |

当同一段的后续 IRAP 换了编码尺寸、位深或色度格式时，按旧取值分配的解码缓冲不能再用。因此，建段时记下每个子段的第一张图像（`SubStart`）与每张图像的子段号（`SubOf`），扫描与解码在每个子段开头重算假地址与私有表。

VP9 的帧间分辨率变化不换编码缓冲：帧头只改显示尺寸。因此 VP9 不切子段，段的宽高取全段最大值。AV1 的段存码流字节的私有拷贝与每个时间单元的起止（`Units`、`UnitCount`、`UnitKind`），提交帧、显示帧与丢弃的 OBU 数由 `Vpda1WalkEx` 走一遍得出（`VCF_AV1_SEG.Dropped` 取自 `VPDA1_STAT`）；这一遍的计数回调与 `-dump` 的走读是同一个入口，四种封装的读法见「AV1 的封装、操作点与输出」。

H.264 的输出次序不再按 IDR 段内 POC 升序排，而是按附录 C.4 的状态机走一遍：每个子段重新初始化参考 DPB 与输出 DPB，DPB 大小用 `VphDpbSizeFrames` 由该子段的 SPS 算（附录 A.3.1）；不存在帧由 `VcfH264PickSurface` 取表面号（与 `-scan`、`-h264 -file` 同一个取法），只占一块表面、不提交、不读回。IDR 的 `no_output_of_prior_pics_flag` 为 1 时，在它之前待输出的帧缓冲记为丢弃；丢弃的图像仍然解码（后面的图像可能已经引用过它），只是不哈希、不占输出序号。含 `memory_management_control_operation` 5 的图像把 POC 归零，输出次序在它那里重新起算。

建段时的走读与解码时的走读是同一份输入走两遍，第二遍在 `-scan`（含 `-regs`）与 `-h264 -file` 里都执行：每张图像 `VcfH264Prepare` 之后，用同一次调用报出的 `VPH_PICTURE_INFO` 与参考 DPB 再走一步 `VcsH264OutputStep`（`VcfH264Check*` 一组），把这一步的撞出、丢弃与不存在帧数与建段表（`Seg->Output`、`Seg->Dropped`、`Seg->NonExist`）逐项比对；子段末再撞完一遍并核次序表与丢弃表都走完。第一处不同即记 `error`，原因写解码序号、两边的撞出与丢弃单元号以及两边的不存在帧数；撞出与丢弃仍以建段表为准（哈希与输出序号不变），第二遍只作核对。

第二遍自己发号（最小的、不在参考 DPB 里、也不被待输出的帧占着的号），与走读同一规则：解码用的真实表面号在帧尚未输出时就会被后面的图像重用（`-scan` 不传 `Held`），拿它推「是否仍被参考」会把别的图像当成本帧；真实表面号经一张对照表换成这一遍的号，参考 DPB 的项因此仍按第 8.2.5 节对得上。不存在帧的个数取取号回调数出来的那个：`VPH_PICTURE_INFO` 的 `NewNonExistingCount` 与两张表只到 `VPH_MAX_DPB` 项，一张图的跳号超过 16 个时它是截断的。

走读在某一张停下时（码流不合规、能力之外的取值或表面号取不到），输出次序退回解码次序、没有丢弃（`Seg->OrderFallback` 记 1），这一段不做第二遍；解码一侧走同一个入口，走到同一张时以同一行原因报出。

MPEG-1/2 与 MPEG-4 Part 2 的段没有第二遍核对可做：内置向量那一侧由 `vdecprobe_mpegdec.h` 的 `VlkM2Scan`、`VlkM4Scan` 把走读结果与生成文件时的逐图像表、逐 VOP 表逐项比对，磁盘上的码流没有这份表。`-scan` 的这一段只把每张图像按 `VcfScanMpeg2` 送进 `vcodec_mpeg2_build`、把每个 VOP 按 `VcfScanMpeg4` 送进 `vcodec_mpeg4_build`（假地址分码流、量化表、原生缓冲与 MPEG-4 的直接模式缓冲四块），期望值改由 `-yuvref` 的参照逐帧给出。

## H.264 扫描的表面号

`-scan`、`-scan -regs` 与 `-h264 -file` 用同一个取号函数 `VcfH264PickSurface`：取最小的、不在当前子段参考 DPB 里、也不被尚未输出的帧占着的号，并排除本张图像自己已经占下的号（场对的第二场与第一场同一块表面）。不存在帧经同一函数（`VcfH264PickFrame` 回调）取号，占到它离开参考 DPB 为止，不提交、不读回。每张图送库之前把表面表里本张图那一项的 `FieldCoded` 写成本张的 `field_pic_flag`。每个子段重新初始化参考 DPB 与表面表，因此号不会与仍被参考的表面相同，IDR 帧的两场也不会因号不同而在 DPB 里拆成两项。取法与理由见[解码探针的设计](../vdecprobe/design.md)的「H.264 的 DXVA 填法、表面号与 `FieldCoded`」一节。取不到号时写一行原因（解码序号、DPB 项数、表面数），段结论记 `error`。

假地址与私有表按子段的编码尺寸算：宽高取 `pic_width_in_mbs`（即 `pic_width_in_mbs_minus1` 加 1）与 `frame_height_in_mbs` 各乘 16，表面行距再按 64 字节向上对齐。原因：硬件按 SPS 的宏块数写满整帧，库由 `wFrameWidthInMbsMinus1` 得出编码宽并按它核对行距，而裁剪后的可见宽高偏小（`CVFC1_Sony_C` 的可见宽 300 给出行距 320，编码宽 352 要求 384）。裁剪后的宽高只用于读数行与按帧裁剪的 MD5。

## AV1 的封装、操作点与输出

`-av1 -file` 与 `-scan -av1 -file` 认四种封装：fourcc 为 `AV01` 的 IVF（照旧）、Matroska（由文件头 `1A 45 DF A3` 认）、附录 B 的 Annex B 与第 5.2 节的低开销格式。后两种没有文件头、扩展名也相同，读法只能由 `-obu annexb` 或 `-obu section5` 点明：[参考: ext-src/fluster/fluster/decoders/av1_aom.py:44-59] 也只按扩展名与 `--annexb` 开关分开这两种。不给 `-obu` 时 `VcfContainerForCodec` 报 `an AV1 stream that is neither IVF nor Matroska needs -obu annexb or -obu section5`；给了 `-obu` 而文件头是 IVF 或 Matroska 时打印用法行、退出码 64。

- 附录 B 的长度前缀逐个套在时间单元、帧单元与 OBU 上：`Vpda1UnitNext` 按 `obu_length` 调 `VpaObuNextLen`（`Length` 不为 0），OBU 头里的 `obu_has_size_field` 为 0 时载荷长就是 `obu_length` 减头长；为 1 时头里的 `obu_size` 必须与 `obu_length` 对得上，不一致记 `error`，原因写偏移与两个取值。`Length` 给 0 表示外面不给长度、这时读头里的 `obu_size`，用于 IVF、低开销格式与 Matroska 的块三支。低开销格式要求这一位恒为 1（规范第 5.2 节），为 0 时载荷到哪里结束无从得知，按 `obu_has_size_field=0 in a low-overhead stream at byte <n>` 拒绝。
- 操作点取 0：序列头的 `operating_point_idc[0]` 为 0 时不可伸缩，所有 OBU 都进；不为 0 时按 5.3.1 的 `drop_obu()` 丢弃 `temporal_id` 与 `spatial_id` 不在其中的 OBU（序列头与时间分隔符不丢，`Vpda1ObuDropped`）。丢掉的数目记进 `VPDA1_STAT.Dropped`，建段写一行 `INFO  av1: <段>: operating point 0 idc=0x<十六进制>, <n> OBU(s) dropped`；与 `aomdec` 不带 `--all-layers` 解基础层同一取舍 [参考: ext-src/libaom/av1/decoder/decoder.c:389-410]。
- 帧头按所在 OBU 的层号解析：序列头带解码器模型（`decoder_model_info_present_flag` 为 1）且帧头的 `buffer_removal_time_present_flag` 为 1 时，规范 5.9.2 对每个带模型的操作点看本 OBU 的 `temporal_id`、`spatial_id` 是否属于它，属于才读这个操作点的 `buffer_removal_time`。走读用 `VpaFrameHeaderFromObu`，层号取 OBU 扩展头；`VpaFrameHeaderParse` 是只有一层的码流用的入口，层号取 0。增强层的帧头按 0 判断会多读或少读这几段，其后的帧尺寸、tile 信息与非压缩头长度全部错位，扫描在帧头后段或 tile 组上报出各种语法错误（Argon 合规码流里有 18 段如此）。
- 一帧的多个 tile 组 OBU 合成一次提交：`Vpda1WalkUnits` 交出的 `Stream` 从首组载荷的起点到末组载荷的终点，tile 表的偏移相对它（`Item->TileGroups` 记组数）。`tg_start` 与上一组的 `tg_end` 接不上、时间分隔符关闭了一个还缺 tile 组的帧，都记 `error`。帧头的复本（规范 7.5 的 `frame_header_copy()`）与打开的那一份逐字节相同时略过，不同时记 `error`。复本只在帧打开期间成立：规范的 `SeenFrameHeader` 在收到帧头时置 1，在这个帧的 `tg_end` 等于 `NumTiles` 减 1 的那个 tile 组处清 0，此后逐字节相同的帧头是新的一帧。
- 每个时间单元只输出最后一个显示帧：走读分两遍。第一遍按帧头最前面的几位（`show_existing_frame`、`frame_type`、`show_frame`，`Vpda1FrameShown`）定下这个单元里最后一个显示帧的序号；第二遍逐个 OBU 解析、按解码次序列出帧，只给那一帧置 `Display`。第一遍也按 `SeenFrameHeader` 跟踪帧何时打开、何时关上（收到帧头置打开，该帧最后那个 tile 组处关上，`show_existing_frame` 的帧头没有 tile 组、不打开），只在打开期间把与打开的那一份逐字节相同的帧头当复本略过；第一遍因此不只读帧头前几位：帧头的 tile 信息（`NumTiles`）与每个 tile 组的组头（`tg_end`）都要读，读法与第二遍是同一组函数。理由：不知道帧何时关上，一个已收齐 tile 组的帧之后再来的同一个帧头就会被当成复本，第一遍数出的帧比第二遍少一个，这个单元的最后一个显示帧落在前一帧上，交出的一帧被标成不显示。第一遍的参考状态用一份副本，每一帧（含整帧 OBU 与 `show_existing_frame`）解析之后用 `VpaFrameBuild` 写回，与第二遍同一做法：多层码流里增强层的帧常按 `found_ref` 抄同一单元里前一层刚写回的尺寸，副本不跟着写回时抄到旧值或空槽，tile 数随之算错。`found_ref` 指到的槽必须有效（规范 6.8.2 要求 `RefValid[ref_frame_idx[i]]` 为 1），空槽按符合性拒绝，字段 `ref_frame_idx`；tile 信息遇到 0 个超级块的行或列同样拒绝（字段 `MiCols` 或 `MiRows`），不做除法。隐藏帧仍然提交但不显示，`Item->Unit` 记时间单元号。`aomdec` 的 `output_all_layers` 为 0 时每次调用只输出一帧，取法与这里相同 [参考: ext-src/libaom/apps/aomdec.c:910-923]。
- 序列之间的位深变化时切子段：`VcfBuildAv1` 按每个时间单元的位深排 `SubStart`、`SubBitDepth`、`SubFrames`、`SubDisplay`，`-av1 -file` 与 `-scan` 在每个子段重新 Init、表面表与假地址重算，解码序号与显示序号按 `IndexBase`、`DisplayBase` 接续。切点是新位深第一个有帧的单元之前、最近一个带序列头的单元（`Vpda1UnitHasSeq`；只越过没有帧的单元）：新序列头所在单元的帧可能都不属于新的操作点 0、全被丢掉，子段若从第一个有帧的单元开始，单独走这个子段时读不到序列头（`test3014_10526` 的第 9 个单元即如此）。单色在能力之外，整段 `unsupported`，不切子段。

## AV1 扫描的表面表与 CDF

`-scan` 的 AV1 一支（`vdecprobe_confscan.h` 的 `VcfAv1ScanVisit`，经伞头 `vdecprobe_conffile.h` 包含）每帧的次序与 `-dump` 的 `Vpda1DumpVisit` 相同：

1. `Vpda1CdfSource` 取 CDF 源（`primary_ref_frame` 为 7 或 primary ref 的表面无效时为空），`vcodec_av1_cdf_prepare` 组装本帧的 CDF 输入表。源要在第 4 步提交表面之前取。
2. `vcodec_av1_build_ex` 出写表与私有表。
3. 建表成功后 `vcodec_av1_state_derive` 推导本帧的跨帧状态（`OrderHints[8]` 等）；它拒绝时扫描记 `error`，原因写函数名、帧序号、字段、取值与原因码。
4. CDF 输出表按输入表原样填，`vcodec_av1_cdf_finish` 取回本帧表面的 CDF 副本，`vcodec_av1_surface_commit` 把本帧写进表面表并置有效。

电脑上不解码，第 4 步的输出表相当于"硬件没有更新 CDF"。对照台的设备替身对 MPP 一侧用同一约定（`mesa/tests/regoracle/rofake_dev.c` 的 `ro_dev_av1_cdf_copy` 把输入表原样拷进输出表），MPP 再从输出表读回 CDF 存进参考槽 [参考: ext-src/rockchip-mpp/mpp/codec/dec/av1/av1d_parser.c:1380-1400]。两边因此给下一帧同一张 CDF 源。建表失败的帧不做第 3、4 步，表面保持无效，与真实前端相同。

表面表按库的 128 个纹理号分配，与 `-dump` 相同。缺少第 3、4 步时表面表一直无效：后续帧的七个参考都按不可用处理（[AV1 寄存器库的参考](../../decode-regs/av1/reference.md)第 9.1、10.1 节），运动矢量投影的三组都不选、skip 两个参考取 LAST、符号位全 0，CDF 每帧按本帧 `base_q_idx` 取默认表，写表与真实主机给的输入不同。

## 扫描写表的停写点

`-scan -regs` 只写每个被库接受的帧的写表条目（`entries=` 与 `entry` 两种行），不写 `-dump` 的要点行。要点行（尺寸、POC、片位置、量化矩阵）给人读，比较器只读条目与 `not submitted`；一份 300 帧的码流的输出因此小一半以上。写的取址函数、私有表与写表入口与 `-dump` 是同一套（同一批 `VpDumpBlocks` 一类的函数与各组的 `build` 入口），行形也逐字相同，比较器不必另写一种读入。

旧格式（`-mpeg1`、`-mpeg2`、`-mpeg4`）、`-vp8` 与 `-jpeg` 不给写表：这几组的文件一侧只建段、过库与算摘要，写表的比对留给内置向量与对照台。因此 `-regs` 与它们同给时写一行原因 `vdecprobe: -scan -regs is not available for the legacy formats, -vp8 and -jpeg (their write tables are not dumped)`，打印用法行，退出码 64。

停写点由探针写出（`DUMPSTOP <段> at <r>: <原因>`），比较器只读这一行，不从 `CONF-SCAN` 的 `result` 与 `decode` 反推：

- 停写不只来自 `unsupported` 与 `parser`：`error` 也停，而且四个格式组的 `decode` 计数口径各不相同（HEVC 的 RASL 不计入 `decode`、VP9 与 AV1 的 `show_existing_frame` 不提交、H.264 的场对并成一项）。由写表的一方写出 `r`，比较器不必复算这四种口径。
- 子段变化时块图变化：比较器一段只收一份块图，要求块图写在第一张表之前；`-mem` 的块图与每帧的表因此只写第一个子段，第二个子段开始处停写。让比较器支持「按帧号换块图」要改读入与地址偏移的比较，代价大于收益：清单里只有一份码流有多个子段（`RAP_B_Bossen_2` 的子段切在 CRA 与 EOS 处，共 3 个）。
- HEVC 被跳过的 RASL 不写任何行：MPP 对它不建任务（`poc <= max_ra` 的 RASL 不解码 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h265/h265d_flow.c:1097-1104]），写成图像会在作业数等于图像数时让按图像号对齐的计数错配。

两种停写情形可能同时成立（第二个子段开始之后某一帧又被拒）：`DUMPSTOP` 只写一行，取先出现的那个。两种情形的 `r` 相同（停写之后不再写表，后到的拒绝之前也没有新表），先出现的那个原因就是真正的停写原因。

帧号是解码序号，与各组的段结构一致：H.264、HEVC 是子段内图像的下标（`Seg->Pic[]`，跳过的 RASL 占号），VP9 是超帧拆开后的帧下标（`Seg->Frames[]`），AV1 是帧头的序号（`Vpda1Walk` 的 `Item->Index`）。

## 结果分类

每段一个结论：`pass`、`fail`、`unsupported`、`parser`、`decoded`、`error`。扫描另用一种记法：`pass` 写 `ok`，`fail` 与 `decoded` 不出现，出现时按 `error` 写出。

| 来源 | 归 `unsupported` 的 | 归 `parser` 的 | 其余 |
|---|---|---|---|
| H.264 库 | `CHROMA`（4）、`LUMA_DEPTH`（5）、`CHROMA_DEPTH`（6）、`SLICE_GROUPS`（7）、布局层拒绝了宽或高（`LAYOUT`，16） | — | `fail` |
| H.264 探针解析 | 色度格式、两个位深与 FMO 的 `VPH_ERR_UNSUPPORTED`（片头解析只在 FMO 上回它；`VphDecodePictureEx` 只在色度格式、两个位深与 FMO 上回它）、SP 与 SI 片（`VCS_ERR_UNSUPPORTED`，字段 `slice_type`、取值为原值） | `VCS_ERR_PARSER`（旧次序函数 `VcsH264OutputOrder` 的 `no_output_of_prior_pics_flag=1`；文件建的段不再走它，改为 C.4.4 丢弃）、`VCS_ERR_MISSING`、字段为 `nal_unit_type`（片数据分割）的 `VCS_ERR_UNSUPPORTED`、能力取值以外的 `VPH_ERR_UNSUPPORTED`（表面号、SPS 与 PPS 不一致等） | `error`（截断、语法、范围、缓冲不足，以及 `VCS_ERR_GAP`（frame_num 跳号而 `gaps_in_frame_num_value_allowed_flag` 为 0）、`VCS_ERR_STATE`（参考标记所指的图像找不到、DPB 状态不一致）、`VPH_ERR_GAP` 与 `VPH_ERR_STATE`） |
| HEVC 库与解析 | 色度格式、位深、尺寸越界、CTB 越界、四个 SPS 与 PPS 扩展标志、非 0 的 `nuh_layer_id`、使能缩放表却没有量化矩阵（库的 `SCALING`，6） | 其余 `VCS_ERR_UNSUPPORTED`；参考集推不出（`VcfHevcDpbForFrame` 或 `HpheRpsDerive` 在 DPB 里找不到"用于本帧"的图）与库的 `RPS`（14） | `fail` / `error`（不带 MSB 的长期项按低位找到多于一张，`PocLsbLt`，记 `error`） |
| VP9 库与解析 | profile 1、3，12 位，尺寸越界 | — | `fail` / `error` |
| AV1 库与解析 | profile 1、2，12 位，单色，尺寸越界，tile 总数超过库的 128 项 | — | `fail` / `error`：封装读不下去、OBU 头不合规、时间单元里第二个帧头与打开的不一样、tile 组接不上 |
| MPEG-1/2 库与解析 | D 图像（`picture_coding_type` 4，11172-2 的 DC 帧内编码图像）、库的 `CHROMA`（3，`bChromaFormat` 不是 1）与 `SIZE`（5，宽或帧高越出布局的上下限） | — | `fail`（库的其余拒绝）／`error`（截断、起始码之间的语法不合法、H.262 第 6.3.9 节的取值表里不用的图像类型、建段与分配不到） |
| JPEG 库与解析 | 没有帧头（只含表的简略格式）、分量数不是 1 或 3、位深不是 8、宽或高不在 16～4096、采样不是 4:2:0／4:2:2／4:4:4、扫描不是 1、SOF 不是基线 `0xC0`（库的 `COMPONENTS`、`BIT_DEPTH`、`SIZE`、`SAMPLING`、`MULTI_SCAN`、`SOF` 六项，按库的次序取第一项） | — | `fail`（库的其余拒绝：SOS 的参数、量化表、霍夫曼表、码流尾、写表核对）／`error`（标记段长度越界、截断、WIC 在电脑上解不出参照） |
| MPEG-4 Part 2 库与解析 | 库的 `TOOL`（4：`sprite_enable`、`data_partitioned`、`reversible_vlc`、`reduced_resolution_vop_enable`）、`VOP_TYPE`（3：S-VOP）与 `SIZE`（2，`vop_width` 或 `vop_height` 越出布局的上下限）；探针走读拒绝的非矩形形状（`video_object_layer_shape`）、`sprite_enable`、`not_8_bit`、复杂度估计头、`newpred_enable`、`scalability` 与 S-VOP；建段另报的数据分割、RVLC 与降分辨率 | 没有 VOP 的码流（MPEG-4 短头，H.263 的语法：没有 VOS、VOL 与 VOP 起始码） | `fail`（库的其余拒绝：量化矩阵、片位置、B-VOP 的三个比值、表面号、写表核对）／`error`（截断、VOP 在 VOL 之前、VOL 的时间分辨率或尺寸为 0、分配不到） |

- H.264 的 SP 与 SI 片归 `unsupported`：分帧在第一张这样的图像上报出（字段 `slice_type`、取值为原值）。依据：MPP 读出这两种片型时直接拒绝，不读余下的片头 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_slice.c:480-483]；VDPU381 的写表里也没有切换片的语义。
- H.264 的参考标记不再归 `parser`：命令所指的图像在探针的 DPB 里找不到、长期下标超过 `MaxLongTermFrameIdx`、frame_num 跳号而 `gaps_in_frame_num_value_allowed_flag` 为 0，都是码流不合规或探针的 DPB 与码流不一致，归 `error`。
- MPEG-1/2 的 D 图像归 `unsupported`：11172-2 的 DC 帧内编码图像（`picture_coding_type` 4）只给搜索用，硬件的写表按 H.262 只有 I、P、B 三种图，探针在建段之前的预扫里就报出，字段 `picture_coding_type`、取值为 4。H.262 第 6.3.9 节那张取值表里不用的那几个（`000`、`101`～`111`）是码流不合规，归 `error`。
- JPEG 的七条在**建段**时报出，扫描不必逐帧过库才看得出这一段解不了：帧头概览与库的入口逐条相同，只有第 9 步以后的条件（SOS 的参数、量化表、霍夫曼表、码流尾、写表核对）留给过库的那一遍。
- MPEG-4 Part 2 的 `TOOL` 与 `VOP_TYPE` 归 `unsupported`：GMC 与静态 sprite、数据分割、RVLC、降分辨率、S-VOP 都在 VDPU121 的 MPEG-4 入口被拒（[解码寄存器库的设计](../../decode-regs/legacy/design.md)的「MPEG-4 入口」），硬件的写表没有这几项。数据分割、RVLC 与降分辨率由探针在**建段**时报出（走读只记不拒），字段取 `data_partitioned`、`reversible_vlc`、`reduced_resolution_vop_enable`；sprite、非矩形形状、`not_8_bit`、复杂度估计头、newpred、scalability 与 S-VOP 由走读报出。两处都在找适配器之前，扫描因此不必逐帧过库才看得出这一段解不了。MPEG-4 短头（H.263）的码流没有 VOS、VOL 与 VOP 起始码，探针不读，记 `parser`。
- 旧格式（MPEG-1/2、MPEG-4 Part 2、VP8）的解码方式在建段之后、找适配器之前，按 VDPU121 的布局一层（`vcodec_vdpu121_layout` 只核尺寸，48..1920 × 48..1088）核每个子段的宽高：越界的段记 `unsupported`、不提交作业，原因写 `sub-segment <k>: vcodec_vdpu121_layout refused <宽>x<高> (SIZE)`。扫描逐幅过库，在同一条件上由库的 `SIZE` 报出（例 `picture 0: vcodec_mpeg2_build refused pic.width = 32 (SIZE)`），两处结论相同、原因字面不同；不先核时解码方式在建解码缓冲处被拒，段会被记成 `fail`。

原因码取自各格式的 `reference.md`（[解码寄存器库](../../decode-regs/README.md)）。表里没有的码按「其余」归。

`unsupported` 是库或解析器因能力之外的取值拒绝：色度格式、位深、FMO、尺寸越界、profile、单色、参数集扩展、非 0 的 `nuh_layer_id`。这类段在扫描与开发板上都不提交作业，结论相同。

`parser` 是探针解析器的限制，不是硬件限制。H.264 的片数据分割、片头引用的参考图像表里找不到参数集，以及 `VphDecodePictureEx` 返回能力取值以外的失败，记在这里。参考标记（MMCO）现在由 `VphDecodePictureEx` 按 8.2.5.4 执行，不再因它停在片头；命令所指的图像在探针的 DPB 里找不到、长期下标超过 `MaxLongTermFrameIdx`、frame_num 跳号而 `gaps_in_frame_num_value_allowed_flag` 为 0，都是码流不合规或探针的 DPB 与码流不一致，归 `error`，原因写命令号、`picNumX` 或 `LongTermPicNum` 与当前 `frame_num`。`no_output_of_prior_pics_flag=1` 不再归 `parser`：它在附录 C.4.4 里决定在它之前待输出的帧哪些被丢弃，段结论不因此改。

HEVC 的三处归类：

- 参考集推不出记 `parser`：探针按 H.265 第 8.3.2 节在自己模拟的 DPB 里找图、标长期参考（[vdecprobe/design.md](../vdecprobe/design.md)"HEVC 的 DPB 与参考图像标记"），一致性码流本身合规，"用于本帧"的图找不到说明模拟的 DPB 与码流不一致，是解析这一侧的差，与驱动能力无关。不带 MSB 的长期项按低位找到多于一张违反第 7.4.7.1 节，记 `error`。
- 库的 `RPS`（14）记 `parser`：它在参考集表上拒绝同一件事，与前一处在同一处暴露解析器的限制。
- 库的 `SCALING`（6）记 `unsupported`：SPS 或 PPS 使能了缩放表而码流没有带量化矩阵，库要求这份输入而不做推导。它要求的是另一份输入，按能力之外的取值处理。

AV1 不再把增强层当解析器的限制：按 5.3.1 的 `drop_obu()`，操作点 0 里没有的时域层与空域层的 OBU 在走读时丢弃并计数，段的结论不因此改（两段 svc 码流 `decode=16 output=8`）。造不出的情形记 `error`：时间单元里第二个帧头与打开的那个不逐字节相同、时间分隔符关闭了一个还缺 tile 组的帧、`tg_start` 不接续。tile 总数超过 128 改记 `unsupported`，原因写 `NumTiles=<n> (the library takes at most 128)`：上限来自库的 tile 信息块，属能力之外。

`error` 是其余失败：码流损坏、语法不合法、容量不足、文件读不进来。`fail` 只在开发板上出现（输出与参照不同）；扫描不解码，不产生 `fail`，也不产生 `decoded`（扫描不读参照）。`decoded` 表示两项参照都没有给。

## 后端与共用的帧循环

磁盘上的一段码流也可以经系统的视频接口解码（`-via <后端>`）：建段、逐帧准备、输出过程、裁剪与 MD5 都与直通方式相同，只有"建解码对象、提交一帧、读回一个表面"三件事交给后端，经 D3D11（`vdecprobe … -via d3d11`）或 D3D12（`d3d12probe … -via d3d12`）完成。帧循环写在纯逻辑头 `vdecprobe_confrun.h`，两个程序包含同一份；直通方式（`-<格式> -file` 不带 `-via`）仍走 `vdecprobe.c` 里它自己的四个循环，行为与输出不变。

### 后端接口

帧循环经一组回调调后端（`VCR_BACKEND`）：

| 回调 | 何时调 | 后端做什么 |
|---|---|---|
| `Open` | 每个子段一次，参数是 `VCR_SUB`：格式、子段号、profile 与输出格式、位深、解码尺寸、层数、子段内最大一帧的码流字节数、子段的解码序号范围 | 查 profile 与输出格式，建解码器、`Surfaces` 层的纹理数组与读回用的暂存资源 |
| `Submit` | 每个提交帧一次，参数是 `VCR_SUBMIT`：子段号、解码序号、`CurrPic` 的表面号（场对第二场与第一场相同）、图像参数、量化矩阵（可缺）、片控制或 tile 表、码流，各带字节数；H.264 与 HEVC 另给片控制缓冲的 `NumMBsInBuffer` | 开始帧、按格式交缓冲、结束帧 |
| `View` | 每个输出帧一次，参数是子段号、表面号与"循环认为这个表面里的那一帧"的解码序号 | 把这一层整块读回，交出 `VDC_FRAME`（纹理尺寸、两个平面的起点与共用的行字节数），内容在下一次 `View` 或 `Close` 之前有效 |
| `Close` | 段末一次 | 拆掉全部子段的对象 |
| `Line` | 写 `INFO` 与 `TEST` 行时 | 按程序自己的计数写出 |

`Open`、`Submit`、`View` 回 `pass`、`unsupported` 或 `error`，后两种把原因写进 `Why`；帧循环加上 `sub <k>: ` 或 `frame <解码序号>: ` 的前缀，写成这一段的原因。子段的对象全部留到段末才 `Close`：HEVC 的撞出可以跨子段读旧子段的表面（与直通方式相同）。

### 四种格式的循环

| 格式 | 子段与解码尺寸 | 层数 | 表面的取号与释放 | 输出 |
|---|---|---|---|---|
| H.264 | 每个 SPS 子段一次 `Open`：`PicWidthInMbs × 16` 与 `FrameHeightInMbs × 16`（场编码时是整帧的高） | 子段帧数与 16 取小 | `VcfH264PickSurface`：不在参考 DPB、也不被尚未输出的帧占着的最小号；场对的第二场写第一场的表面；跳号的不存在帧经 `VCF_H264_SURFACES` 取号 | 建段给的附录 C.4 输出表；场对在第二场提交之后读回整帧；C.4.4 丢弃的输出单元解完即释放、不读回、不占输出序号；裁剪 `VdcCropRectH264` |
| HEVC | 每个 SPS 子段一次 `Open`：`pic_width_in_luma_samples`、`pic_height_in_luma_samples` 按 2 向上取整 | 17 | 子段自己的表面池；两个条件都成立才释放：不在本子段的参考 DPB、也不在输出过程的待输出表 | 第 C.5.2 节的输出过程每帧一步、段末清空；跳过的 RASL 不提交、不占表面、不输出；裁剪 `VdcCropRectHevc` |
| VP9 | 一个子段，全段最大的编码尺寸 | 10 | 没被 8 个参考槽占用的最小号（`Vpp9FrameBuild`） | 显示帧提交之后读回；隐藏帧只提交；`show_existing_frame` 不提交、读回所指参考槽的表面；按这一帧自己的宽高从左上角裁剪 |
| AV1 | 位深变化处分子段（与直通方式相同）；子段内提交帧的最大 `width`、`height` | 10 | 走读给的表面号（`Vpda1Walk`） | 一帧多组合成一次提交；每个时间单元输出最后一个显示帧；`show_existing_frame` 不提交、读回所指的表面，宽高取那个表面最近一次解进的帧 |

VP9 与 AV1 按最大尺寸建解码器与纹理，小尺寸的帧从左上角解进去，输出时按这一帧的宽高裁剪（DXVA VP9 规范的分配规则；`vp90-2-05-resize.ivf` 第 3～5 帧 282×173 解进 352×288 的层）。

### profile 与输出格式

帧循环按建段的读数选 profile 与输出格式（`VcrPickProfile`），后端把它映射到各自的 GUID 与 `DXGI_FORMAT`：

| 格式 | 条件 | 选用 | 输出格式 |
|---|---|---|---|
| H.264 | 8 位、`chroma_format_idc` 为 1 | H.264 VLD（不带胶片颗粒） | NV12 |
| HEVC | 位深 8、`chroma_format_idc` 为 1 | HEVC Main | NV12 |
| HEVC | 位深 10、`chroma_format_idc` 为 1 | HEVC Main10 | P010 |
| VP9 | profile 0、8 位 | VP9 profile 0 | NV12 |
| VP9 | profile 2、10 位 | VP9 profile 2 10 位 | P010 |
| AV1 | `seq_profile` 0、位深 8 或 10 | AV1 profile 0 | 8 位 NV12、10 位 P010 |

其余组合记 `unsupported`，原因写格式、profile、位深与色度格式。HEVC 按 SPS 的位深选、不按 `general_profile_idc` 选：本驱动的 Main10 解码器只收 P010（开发板实测 `HEVC Main10 NV12 supported=0`），8 位码流交给它时样值要左移。

### 结论与停下

| 情形 | `result` | 原因 |
|---|---|---|
| 建段不是 `pass` | 原样（`unsupported`、`parser` 或 `error`） | 原样 |
| 参照读不进或格式不对 | `error` | 与直通方式逐字相同（两条路径调同一个 `VcrExpectLoad`） |
| 位深、色度格式或 profile 不在上表内 | `unsupported` | 格式、profile、位深、色度格式 |
| 没有可用的适配器、设备或视频设备无法创建 | `error` | 调用名与 `hr` |
| profile 没有报出、输出格式不受支持、配置数为 0 | `unsupported` | profile、格式、尺寸与读数 |
| 建解码器返回 `E_INVALIDARG` | `unsupported` | profile、格式、尺寸与 `hr` |
| 其余建对象失败；提交或读回时出错 | `error` | `frame <解码序号>: <调用名> returned 0x<hr>`（建对象时写 `sub <k>:`） |
| 一帧的码流大于解码缓冲的容量 | `unsupported` | `frame <n>: the bitstream buffer holds <容量> bytes and the frame has <字节数>` |
| 逐帧准备不是 `pass` | 原样 | 与 `-scan` 的原因逐字相同 |
| 全部解完 | `pass`、`fail` 或 `decoded` | 与直通方式相同的对照规则 |

一处失败之后这一段停下，余下的帧不提交、不读回；帧不符不停下。接口只给 `hr`，库在提交时的拒绝在后端一侧只能记 `error`，判读时与直通方式同一段的原因对照。给了 `-save` 时，第一个与清单不符的输出帧把送进 MD5 的那串字节（I420，10 位为 16 位小端）写到 `<目录>\<段名>-<输出序号>.yuv`，这串字节的 MD5 就是这一帧的逐帧摘要。

### 与直通方式共用与不共用

- 共用：建段（`VcfBuild`）、逐帧准备（`VcfH264Prepare`、`VcfHevcPrepare`、`Vpp9FrameBuild`、`Vpda1Walk`）、输出过程、裁剪与 MD5（`VdcFrameCrop`、`VdcHashFrame`）、参照的读入（`VcrExpectLoad`）与 `CONF` 行（`VcfWriteConf`）。为此 `VcfHevcPrepare` 一块放在建段头的纯逻辑区里，单测程序与 D3D12 的程序都能包含。
- 不共用：直通方式的四个循环与硬件判据缠在一起（D3DKMT 的节点与上下文、作业计数、寄存器读数），整段改调新循环会改变直通方式的输出，因此直通方式不动，帧循环按同一套建段与输出函数另写一份，不依赖硬件，每段的结论与直通方式相同。
- 表面的生命期是后端最容易错而不报错的地方（循环在表面释放之前取号、或在撞出之前复用表面，都会解出错帧）。单测的假后端在每次 `View` 时核对表面里最近一次写进的解码序号等于循环给的 `Decode`，不等时返回 `error`（`surface <s> of sub <k> holds decode <a>, the loop expects <b>`）；四种格式的真实码流经假后端时一次不符都没有（[测试](testing.md)的"共用帧循环的单元测试"）。

### D3D11 后端

`vdecprobe <格式组> -file <码流> -via d3d11` 经 D3D11 视频解码接口解一段（`vdecprobe_d3d11_conf.h`）。设备用现有 D3D11 各组的 `VpD3d11Open`（带 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT`），不建交换链、不开窗口；用法、互斥与输出行见[接口](reference.md)的「`-via d3d11` 的用法」。

| 回调 | 做什么 | 理由 |
|---|---|---|
| `Open` | 查 profile 是否报出、`CheckVideoDecoderFormat`；取 `ConfigBitstreamRaw` 等于所要值的第一项配置（H.264 要 2，其余要 1），没有时记 `unsupported`、不退回别的配置；建解码器（`E_INVALIDARG` 记 `unsupported`）、`Surfaces` 层的纹理数组（`BIND_DECODER`）、每层一个输出视图与一块同尺寸同格式的暂存纹理 | H.264 的片控制结构随配置而变：长片格式的配置收到短片格式的片控制会解错而不报错；本驱动的 H.264 只有 `ConfigBitstreamRaw=2`（[解码器设计](../../d3d11-video/decoder/design.md)） |
| `Submit` | `DecoderBeginFrame`（回 `E_PENDING` 时重试到 2,000 ms，次数写进段末的 `INFO`）；按图像参数、量化矩阵（有时）、片控制或 tile 表、码流的次序交缓冲，H.264 与 HEVC 的片控制与码流两项带 `NumMBsInBuffer`；`DecoderEndFrame` | 交缓冲的次序与现有 D3D11 各组相同；`GetDecoderBuffer` 给的容量小于这一帧的码流时记 `unsupported`，它是解码器的容量，不是本段的错 |
| `View` | 把这一层复制进暂存纹理并映射（`VpD3d11CopyMapRead`），色度起点是 `pData + RowPitch × 纹理高`，下一次 `View` 或 `Close` 之前取消映射 | 暂存纹理映射的布局；摘要的口径仍在帧循环的 `VdcHashFrame` 一处，与直通方式逐位可比 |
| `Close` | 依次拆掉全部子段的视图、纹理、暂存纹理与解码器 | 撞出可以跨子段读旧子段的表面，对象留到段末 |

- 适配器：缺省只用本驱动的适配器，找不到时这一段记 `error`，原因写"枚举到的适配器见前面的 `adapter[n]` 行，给 `-anyadapter` 可用别的显卡"；一次运行只用一个适配器。别的显卡只用于电脑上核对探针本身，结论不进开发板判据。
- `INFO` 行写出所用适配器（说明、LUID、是不是本驱动）与每个子段的 profile、输出格式、解码器与纹理尺寸、`ConfigBitstreamRaw` 与 `ConfigDecoderSpecific`：解码器按子段内最大尺寸建、段内不重建，不依赖 `ConfigDecoderSpecific` 的"非关键帧换分辨率"一位；这一位写进 `INFO` 供判读别家显卡上的拒绝。
- 帧循环交给后端的 DXVA 结构与直通方式是同一份（`Vpp9FrameBuild` 等），后端是这些结构在第三方解码器上的第一位读者：VP9 的 `interp_filter` 要填规范的滤波器类型（2 位原值按 `literal_to_type` 换算，原值 0 与 1 互换），照抄原值时固定滤波的帧间帧在电脑显卡上从第一个这样的帧起解错；本驱动的寄存器库只看这一项是否为可切换（4），寄存器写表不受这一换算影响。

### D3D12 后端

`d3d12probe <格式组> -file <码流> -via d3d12` 经 `ID3D12VideoDecodeCommandList::DecodeFrame` 解一段（`d3d12probe_vconf.h`）。解码会话用 `-vdec` 的公共解码路径（`d3d12probe_vdec.h` 的 `D12V_DEC`：解码器、解码器堆、输出与参考共用的纹理数组、解码队列、直接队列与码流缓冲），不建交换链、不开窗口；用法、互斥与输出行见[接口](reference.md)的「`-via d3d12` 的用法」，资源模型与适配器的取舍见 [D3D12 视频探针的设计](../d3d12probe-video/design.md)的「一致性码流经 D3D12 解码」。

| 回调 | 做什么 | 理由 |
|---|---|---|
| `Open` | 把帧循环选的 profile 与输出格式映射到 D3D12 的 profile GUID 与 `DXGI_FORMAT`；查 `DECODE_SUPPORT`（没有置 `SUPPORTED` 或要求 `REFERENCE_ONLY` 分配记 `unsupported`）；按子段最大编码尺寸建解码器、解码器堆（`MaxDecodePictureBufferCount` 是层数）、`Surfaces` 层的纹理数组（要求高度按 32 对齐时纹理高向上取整）与两条队列；码流缓冲按子段最大一帧向上取整到 256 字节；建解码器或解码器堆回 `E_INVALIDARG` 记 `unsupported` | 本驱动只报 Tier 1，参考必须在一块纹理数组里；没有置"非关键帧换分辨率"，参考用的堆必须与当前帧的堆是同一个，所以一个子段一个堆、按最大尺寸建，小尺寸帧解进它 |
| `Submit` | 码流经上传缓冲拷进码流缓冲（直接队列，等完），解码列表上按图像参数、片控制、量化矩阵（有时）的次序交 `DecodeFrame`，参考表列出整个数组、`ppHeaps` 都是本子段的堆，输出子资源是表面号那一层；执行、等栅栏（上限 5,000 ms） | 与 `-vdec` 同一份公共路径；场对的第二场与第一场是同一层，两次 `DecodeFrame` 写同一个输出子资源，中间不读回 |
| `View` | 经直接队列把这一层读回成紧凑排列，亮度在起点、色度在 `纹理高 × 行字节数` 处，两个平面的行字节数相同（不同时记 `error`） | 摘要的口径仍在帧循环的 `VdcHashFrame` 一处，与直通方式逐位可比 |
| `Close` | 拆掉全部子段的会话与读回缓冲 | 撞出可以跨子段读旧子段的表面，会话留到段末 |

- 适配器：缺省取枚举次序里第一个本驱动的适配器（开发板上两个适配器说明相同，只按类型位分：虚拟显示器的适配器不支持渲染，不选它），`-Luid` 点名一块；都没有时这一段记 `error`，原因列出枚举到的各适配器（说明、厂商号、LUID、类型位、是不是本驱动）。一次运行只用一个适配器。
- 别家显卡的小尺寸护栏：不是本驱动的适配器上，子段的解码宽或高小于 196 时不建任何对象，记 `unsupported`。电脑上一块显卡在 66×66、160×90 建解码器堆时设备被移除，能建堆的最小一段是 196×196；本驱动的适配器上不设护栏（开发板上 66×66、160×90 都能解）。
- 不开解码时转换（`ConversionArguments.Enable` 恒为 `FALSE`）：输出层就是参考层，本驱动不要求参考专用分配，直接读回即可；解码时转换另有探针组测，不在一致性测试里。
- `INFO` 行写出所用适配器（说明、LUID、是不是本驱动）与每个子段的 profile、输出格式、解码尺寸、纹理尺寸与层数、`ConfigurationFlags`、`DecodeTier` 与码流缓冲容量。

## 运行脚本与预期清单

运行脚本 `run-vconf.ps1` 按运行清单每段起一个进程，把结论写进结果文件；预期清单登记不通过的段，比对脚本把结果对照它归类。两个脚本都不认识上游套件定义：一条码流在哪、用哪个格式组，在生成清单时定下（「套件清单」在[接口](reference.md)），运行与判定只读清单与结果。参数、行形与退出码见[接口](reference.md)的「运行脚本」一节，这里写取法与理由。

### 一张表写运行方式

运行方式、参数的拼法、结果行的前缀、结果文件三列的取法放在脚本里的一张表（`$script:ModeTable`），一行一种方式。

- 后端方式各自只是另一种拼法：`d3d11` 一行与 `decode` 只差 `-via d3d11` 一项，`Frames`、`FirstBad`、`Md5` 三列的取法相同；以后的 D3D12 同样加一行。判定次序、超时、日志、结果文件与续跑这些与方式无关的部分一行不改。
- 选显卡属于运行环境，不进命令模板：`-ExtraArgs` 的各项原样附在每段命令的末尾，清单、方式表与结果文件都不变。`pwsh -File` 把 `'a','b'` 传成一个以逗号连接的字符串，脚本把每项按逗号拆开、去掉两侧的引号、丢掉空项，两种传法得到同样的命令。
- 表外不按方式名判断。否则每加一种方式要在四处补分支（`-Mode` 的取值、结果行的前缀、参数的拼法、结果文件取哪几列），少写一处的症状是"某一种方式的结论看着对、字段却错位"，判读时看不出来。
- 参数的拼法按整行写出来（`-scan {group} -file {file} [-obu {obu}]` 与 `{group} -file {file} [-obu {obu}] [-yuvref {ref}] [-md5 {md5}] [-md5all {md5all}]`），与[接口](reference.md)里的表逐字相同；方括号表示取值为空时整组省略，不必在表外写"给不给这一项"。
- 表里每一行都在自测里有一项期望（前缀、结果文件三列、有参照与无参照两种拼法）；加一行而没有加期望时自测失败，表与自测因此一起长。
- 一个反例是旧格式与 JPEG 的六个套件：它们不是新方式，复用 `decode` 与 `scan` 两行，只给 `decode` 加了 `[-yuvref {ref}]` 一项。因此"加一种方式只加一行"只对结果行与取法都不同的方式成立；加一种**格式组**与加**清单的一列**是另外两处，表外还要改：格式组白名单（读清单时核 `group` 列）与清单的列（`suite.tsv` 的表头、列数与取值），自测里各有一项。改漏白名单的症状是清单读不进去、报出行号与白名单，改漏列的症状是清单的行形不符——两种都当场报出，不会读到别的段上去。
- 旧格式的参照放 `ref` 列，不复用 `md5` 列：`md5` 是逐帧清单、`md5all` 是整段摘要，两者对 MPEG 两类都不适用（判据是块和容差，不是逐位相同）。放进 `md5` 列要在表外按格式组判断"这一列是清单还是 YUV"，加一个格式组就要再判一次。

### 每段一个进程

一段一条命令：脚本为每个选中的段起一个新的进程，运行结束取它输出里的结果行，进程退出即丢掉它的全部状态。

- 结论只来自这一段的输出与退出方式，因此一段超时或崩溃只影响这一段，其余段仍然运行，结果文件里也是每段一行。
- 解码的状态（设备、表面、参考图像的模拟、解析器的缓冲）随进程退出一起释放，上一段留下的状态不会影响下一段。一个进程连续运行几段时，一段的状态错误会让后面几段的结果无法判读，而结论只有"这一段对不上"一个词，看不出错在哪一段。
- 探针的命令行本来只收一份码流（[接口](reference.md)的各组 `-file` 用法），一个进程运行多段要给它加批量入口，那是另一个接口，且那个入口的结论还要能逐段分开。
- 代价是每段一次进程启动。开发板上启动一个进程约几十毫秒，与一段的解码用时相比可以忽略；换来的是"一段一个结论"的因果清楚。

### 串行

一次只运行一段。

- 开发板只有一组解码核，两段并行时互相抢硬件与带宽：一段的用时既是自己的也是别人的，`seconds` 列的读数与超时都失去意义，而整组运行的用时本来也没有门槛（[测试](testing.md)的判据里只有结论）。
- 超时用来回收挂住的进程。并行时一段挂住会让别的段一起等，杀进程树时还要分清哪几个进程属于哪一段。
- 电脑上的扫描不访问 GPU，只逐帧过寄存器库，全组 1,991 段在电脑上约 18 分钟，不需要并行。
- 另一种做法是按 `-Jobs` 并行、每段一个槽位，本项目的 CTS 运行就是这样（[参考: tools/cts/run-deqp-vk.ps1:47]）。那边的收益来自用例数以万计，这里的清单是几百段，收益抵不过上面两条代价。

### 超时的取值

缺省 300 秒，命令行可改，0 表示不限。

- 超时只用来回收挂住的进程，不是性能判据。一段挂住时要有结论（`timeout`）并留在结果文件里，否则续跑会一遍遍撞在同一段上。
- 300 秒取自本项目先例 `-TestTimeoutSec` 的缺省值 [参考: tools/cts/run-deqp-vk.ps1:51]，那边的运行时间已经按这个值安排了多轮。
- 上游运行器的缺省是 30 秒 [参考: ext-src\fluster\fluster\main.py:208-213]。本机没有 4K 段在开发板上逐帧读回与哈希的用时读数，30 秒够不够没有依据；整组解码在认证阶段才做，届时按 `seconds` 列的读数定，改的是命令行参数，不改脚本。
- 每一段的实际用时都写进结果文件的 `seconds` 列，超时值以后按读数调整有依据。

### 续跑与重跑

- 结果文件的键是 `(suite, name, mode)`，已有这一行就跳过，不管结论是什么。超时与崩溃也算有结果：自动重新运行同一段多半是再挂一次，把整轮拖成一遍遍等超时；要重新运行由人用 `-Retry` 点名。扫描与解码分开记，同一段在电脑上扫描过、开发板上还要解码，两者各有一行、各算一次结论。
- 每段先写日志、再追加结果。日志是判读一段的依据（结果行的原文、崩溃前的最后几行），结果先落盘而日志后写时，中断会留下"有结论、没有日志"的行，那一行无法判读。
- 追加结果时文件可能正被别的进程读（开发板上有人用编辑器或 `Get-Content -Wait` 看进度）：按固定间隔重试，次数与总时长都有上限，照先例的常量与写法 [参考: tools/cts/run-deqp-vk.ps1:83-85]、[参考: tools/cts/run-deqp-vk.ps1:607-650]；仍写不进去时停下整轮并写出文件与原因，宁可停下也不丢行。
- `-Retry` 先写备份再改结果文件：被移走的行原样留在 `results.tsv.bak-<时间>` 里，重新运行前后有什么变化可以对照；先写备份，中途断电时那些行还在备份里。

### 两种方式共用一份清单

预期清单 `vconf-expect.txt` 只有一份，不按方式分成两份。

- `unsupported` 与 `parser` 在两种方式下结论相同：扫描时是寄存器库与解析器拒绝这份输入，开发板上是同一个库、同一个解析器，硬件还没有参与。模块已有的判据是「电脑上 `-scan` 记 `unsupported` 或 `parser` 的段，开发板上 `CONF` 的结论与原因相同」（[测试](testing.md)的「开发板命令与判据」），这两类登记一次，两边都适用。
- `fail` 只在解码方式下成立（输出与参照不同），`timeout` 与 `crash` 是进程的行为。扫描不解码，这三类在扫描方式下没有意义。清单仍然只写一行，比对脚本在扫描方式下把这三类当作「清单里没有登记」：扫描里通过不记 `stale`（扫描通过是正常的，不代表清单该删这一行），不通过时按「清单里没有」归 `regress` 或 `unique`。
- 分成两份清单时，同一段的两行要在两处维护，「这一段的 `parser` 是哪一边的结论」也要按方式各判一次；一份清单的键是段名，与上一轮结果配对的键相同，两处都用同一个键。
- 代价是清单里看不出哪一行属于哪种方式。这一项由比对脚本按方式处理，判读时看报告：逐段的行都带 `mode`。
- 清单由电脑上的扫描结果生成，不等开发板：`unsupported` 与 `parser` 两边相同（上一条）；开发板上才有的 `fail` 留到上板后按读数补，补的是数据，不改脚本。

### 直通方式与后端方式的对照

同一个套件包在开发板上依次以 `decode`（直通方式）与 `d3d11`（经 D3D11 视频接口）或 `d3d12`（经 D3D12 视频接口）运行，两份结果各过一遍比对脚本，用同一份预期清单。

| 两种方式的读数 | 判读 |
|---|---|
| 逐段的 `result`、`frames`、`md5` 三列相同 | 两条路径一致 |
| 直通方式 `pass`，后端 `fail` 或 `error` | 归该接口的实现（D3D11 是 `VID-D11V`，D3D12 是 `VID-D12V-DEC`）：建段、逐帧准备与寄存器库两边相同，差别只在接口层的缓冲、表面与读回 |
| 直通方式本身不是 `pass` | 两种方式的结论与原因类别相同即可；后端只能拿到 `hr`，库在提交时的拒绝在后端记 `error`，按直通方式同一段的原因对照 |

- 一份清单够用：后端方式与直通方式共用建段、逐帧准备与对照规则，同一段在两种方式下应有同一个结论；不同正是要查的问题，分开登记会把它藏进清单。
- 结果文件按 `(suite, name, mode)` 记行，两种方式的结果可以放在同一个工作目录，也可以分开；比对报告的逐段行带 `mode`。

### 判读的次序

比对脚本按次序判一次，先中先得：通过 → `stale` 或通过；`decoded` → `noref`；不通过时按清单（`known` 或 `changed`）、按上一轮（`regress`）、其余（`unique`）；清单里有而结果里没有的段另记 `notrun`。表在[接口](reference.md)的「预期清单与比对」一节，这里写每一条的取法与理由。

- 通过的先判：一段从失败变成通过是「清单过期」，要做的动作是删掉清单里的那一行。把它算成通过就看不出这份清单已经与现状不符，一份不再更新的清单很快会把真正的回退埋掉。
- `decoded` 在清单之前判：`decoded` 表示两项参照都没有给（解码方式下 `suite.tsv` 的 `md5` 与 `md5all` 两列为空），这一段没有可比的东西，既不能算通过也不能算失败，单列一类、只列出。清单里不会有 `decoded` 这个词，它先判也就不会被误当成 `changed`。
- `changed` 单列一类而不并进 `unique`：清单里登记为 `parser` 的段变成 `fail`，通常是解析器补全之后露出的解码问题（H.264 解析补全之后就出现过这种情况），与「从来没见过的失败」判读不同——前者按已有的登记理由继续查，后者先怀疑清单漏登。
- `regress` 在 `unique` 之前判：`-Previous` 里这一段通过、这一次不通过，两者的差别来自两次运行之间的改动；`unique` 是清单与上一轮都没有这一段的通过记录。两者的动作不同：前者与最近的改动对照，后者要人看一遍再决定登记进清单还是当缺陷。
- `unique` 是最后一条：新加的套件、新加的段一进来就是 `unique`，这正是它该有的样子。
- 清单与结果文件的行形错各报行号、退出码 1，与「有意外结果」的 2 分开：脚本之间调用的那一方不必解析末行；人看报告时也能分清是数据写错了还是结果变差了。
- 报告里逐段的行带 `mode`：同一段可能在两种方式下各有一行结果，行里不写方式时两行看起来一样。

### 与寄存器对照测试台的分工

同一份码流有两套测试各自回答一个问题，两者不共用清单，也不共用结果文件：

- [寄存器对照测试台](../reg-oracle/README.md)（`VID-TEST-ORCL`）在电脑上用本项目的工具链编 MPP 的解析器与 HAL，让 MPP 自己解同一份码流，把它的写表与本项目寄存器库逐帧逐寄存器比较，回答「寄存器写得对不对」。清单是 `mesa/tests/regoracle/conf-oracle-list.txt` 的代表码流，末行 `CONF-ORACLE …`。
- 本模块的三个脚本回答「每段码流的结论是什么、与上一轮比有没有变」：电脑上用扫描方式（`-scan`，不写表、不访问 GPU），开发板上用解码方式（比逐帧清单与整段摘要），清单是六个套件的全组。

开发板上解码方式的结论是 `fail` 时，判读的次序是先用对照台对同一份码流运行一次、看它写出的寄存器与 MPP 的写表是否相同：

- 写表相同：寄存器库与参考实现给出同一组值，问题在硬件或输出的读回（表面的布局、位深换算、读回后的字节），按解码路径查。
- 写表不同：问题在寄存器库或写表之前的解析，按对照台的分类查（已知差异、取调用方的布局、未解释）。

### 预期清单的首版与维护

- 首版由电脑上的全组扫描得出（[测试](testing.md)的「电脑扫描读数」）。不等开发板：`unsupported` 与 `parser` 两种结论两边相同（上一节）；解码方式下才有的 `fail` 留到开发板上按读数补。清单是入库的数据，只写扫描得出来的结论，不按语法特性手写推断的结论；推断与读数不同时以读数为准。
- 来源表加套件或探针改了解析之后，清单整份按新的全组扫描重新生成，不在旧清单上追加行。旧清单反映的是它写出时的程序：其中的行在现状下已经通过的段会被比对脚本报成 `stale`，一份带大批过期行的清单看不出真正的回退，逐行删又容易漏。整份重新生成的依据是这一次扫描的结果文件，行里带的是这次扫描写出的原因原文。
- 只登记 `unsupported` 与 `parser`。`error` 是探针读不进这一份输入的结论（容器、语法与缓冲），`timeout`、`crash`、`noline` 是进程的行为，四者都不属于「项目知道这一段的结论」：它们在报告里归 `unique`，由人判读；探针补齐之后这些行自己消失，提前登记进清单等于把缺陷固化成预期。
- 例外是上游标为反向测试的错误套件（`AV1-ARGON-PROFILE0-ERROR-*`，顶层有 `negative_test`）：它的每一段故意违反一条码流一致性要求，`error` 就是这一段应有的结论（[参考: ext-src\fluster\test_suites\av1\AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B.json:920]），因此它的非 `ok` 段登记进清单。三个合规套件里的 `error` 不是预期，不进清单，逐段列出、按缺陷查。
- 同一原因的段排在一起，前面一行注释写原因与段数。判读时先看这一行的原因，再决定这一组由哪项改动消掉（例如 H.264 的 19 段 MMCO 由解析器的片头补全消掉），删行时按组核对段数。
- 解析器或寄存器库改动之后，比对脚本报 `stale`（清单过期，删掉这一行）与 `changed`（清单里的结论变了，改这一行），改的是数据，不改脚本。删完之后 `stale` 回到 0，清单才与读数一致。

### Argon 的子集名单

`vconf-argon-subset.txt` 登记 Argon 三个合规套件里扫描为 `ok` 的段，一行一段（`<套件>/<段名>`），按套件分组、组前一行注释写段数。

- 它是认证阶段整组运行的输入：`new-vconf-suite.ps1 -Names vconf-argon-subset.txt -PackTo` 取这些段的码流与清单，`run-vconf.ps1` 再用它运行一遍。名单因此与预期清单一起入库，随脚本走；码流与摘要仍不进仓库。
- 只收扫描为 `ok` 的段：`unsupported` 的段是库的能力之外（单色、尺寸越界、tile 数超限），进了名单也只会再得一次同一个结论；`error` 的段是待查的缺陷，收进名单等于把缺陷带进认证记录。
- 结论只取自那一次全组扫描，不按语法特性手挑：清单里每一段的结论都能在结果文件里找到同一行。

## 设计选择

| 取法 | 原因 | 另一种做法的问题 |
|---|---|---|
| 纯函数头，缓冲与出参数组由调用方给 | 探针、单测与以后的 D3D11、D3D12 后端共用同一份口径；按实际项数分配表的只是逐帧清单、WebM 拆包与 `vdecprobe_conflegacy.h` 的旧格式建段（`VclM2Build` 的图像、帧、子段表与 `VclM4Build` 的 VOP、子段表，三者都随码流长度增长；参照的三个缓冲同样按显示尺寸分配），其余不分配内存 | 做成独立编译单元时要另加导出与链接，且三个程序各编一遍 |
| 一帧的字节同时送进逐帧与整段上下文 | 整段摘要与逐帧摘要一定出自同一份字节；只读一遍表面 | 先缓存帧再算整段要按帧数乘一份缓冲；整段另读一遍表面会把读回的错误算两次 |
| 10 位统一拆成 16 位小端的 10 位值再算 | 与 libvpx、libaom 的清单和参考 YUV 同口径；RK 紧凑 10 位与 P010 两种排法得到同一个值 | 按 16 位原样算会带上左移 6 位的移位，与清单对不上 |
| 三种布局各一条取样本的路径，不先换成中间缓冲 | 每种布局的取法只写一处，样本不进临时缓冲，8K 的一帧也不占额外内存 | 先转成 I420 再算要一块与帧同大的缓冲，且多一次拷贝 |
| 次序线索只作提示 | 输出次序与参照次序不同是解析与 DPB 的问题，不该由一致性运行器判成解码错误 | 拿线索改判定会把次序问题与解码问题混在一起 |
| 容器按内容嗅探，四组只收各自的容器 | 下载件的扩展名不可靠（`.jvt`、`.bin`、`.bit`、无扩展名都有）；fourcc 与组不符时早报原因 | 按扩展名分流会把 `.bin` 的 HEVC 认错，且看不出 fourcc 不符 |
| WebM 拆包移进共享头，失败行的前缀由调用方给 | 探针的 `-vp9 -file` 与生成器要拆同一批文件，拆包只写一份；生成器的输出行形由它自己给前缀，逐字不变 | 在探针里复制一份拆包会让两处的元素表与选轨规则各自演化 |
| 逐帧清单与 WebM 拆包的表按实际项数分配 | 一致性码流的帧数从几帧到数百帧（场编码段 `CVPA1_TOSHIBA_B` 的 90 行、`vp90-2-22-svc_1280x720_1.webm` 的 400 帧），固定 64 只够内置向量；分配失败时写出要的项数，仍判 `error` | 把上限调大只是把同一个失败推迟到更大的段，表也白占内存 |
| 参照在找适配器之前读入 | 参照文件错是输入错误、与驱动无关；先找适配器时电脑上没有适配器，参照的问题就报不出来（90 行清单在开发板上才暴露） | 先建段再找适配器再读参照时，同一份错要上板才看得见 |
| 输出次序写成与解析无关的状态机 | 单测可以直接输入合成的图像序列（HEVC 的九个与 H.264 的十个次序用例都不造码流），解析的改动不牵动次序；HEVC 与 H.264 各一套，各自的规范依据分开写 | 把次序埋在解码循环里时，次序的回归要造码流或上板才看得见 |
| 参数集表另起，不改「只取第一段 SPS 与第一段 PPS」的函数 | `vencprobe`、`d3d12probe` 用原函数，行为与出错码不变；多份参数集的码流在文件建的段一支上按 id 取 | 改原函数的语义会让两个探针的输出与向量生成器的结果一起变 |
| H.264 的输出 DPB 与参考 DPB 分成两个纯状态机 | 参考 DPB 在共享头里给 DXVA 用，编码探针与 D3D12 探针也包含它；输出过程只有一致性运行器要，照 HEVC 一侧的做法另写一个，单测可以直接输入合成序列 | 合成一个状态机要给共享头加输出用的帧缓冲与出参，测次序也得先造出参考标记的中间态 |
| RK 紧凑 10 位的裁剪起点要求整字节对齐，否则判 `error` | 一行是 10 位样本首尾相接，起点偏离字节边界时按字节指针取样本会错位；探针的帧视图只给字节起点，没有位偏移 | 按截断的字节偏移静默取会把 10 位段算成「像素不对」，错因看不出来；给帧视图加位偏移要改三种布局的取样本路径，而本机没有这样的码流 |
