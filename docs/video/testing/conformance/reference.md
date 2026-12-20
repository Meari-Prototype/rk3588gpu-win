# 一致性码流测试的接口

本文件列出一致性码流公共层的结构、函数与回的原因码，三种输出布局的字节排法、逐帧清单与官方整段 MD5 的行形、WebM 拆包认的元素，`-scan` 的用法、`CONF` 与 `CONF-SCAN` 两种输出行的逐字段格式，以及结果分类表。

- 文档号：`VID-TEST-CONF`。

两个头由 `vdecprobe_test` 与 `vdecvecgen_vp9.h` 包含，都写成 `static inline`，只用一部分函数时不报未使用函数。

## `vdecprobe_conf.h` 的结构

| 结构 | 字段 | 含义 |
|---|---|---|
| `VDC_FRAME` | `Luma`、`Chroma` | 亮度平面与色度平面的起点（`const uint8_t *`） |
| | `Stride` | 一行的字节数，两个平面共用 |
| | `Width`、`Height` | 裁剪之后的可见尺寸；MD5 只算这块可见区 |
| | `Layout` | `VDC_LAYOUT_NV12`、`VDC_LAYOUT_P010`、`VDC_LAYOUT_RK10` 之一 |
| `VDC_HASH` | `Frame`、`Stream` | 两个 `VPA_MD5` 上下文：逐帧的每帧清一次，整段的从第一帧累加到收尾 |
| `VDC_DIGEST` | `Digest[16]`、`Hex[33]` | 一份摘要的字节与 32 位小写十六进制 |
| `VDC_EXPECT` | `Entries`、`Count`、`HasList` | 逐帧摘要表（指向调用方存下的 `VPA_MD5_ENTRY` 数组）与它有没有给 |
| | `Whole`、`HasWhole` | 整段摘要与它有没有给 |
| `VDC_VERDICT` | `OutputFrames`、`ExpectedFrames` | 送进来的输出帧数与清单条数 |
| | `FirstBad`、`FirstBadInWhole` | 第一张错帧的输出序号、这张帧的摘要在清单里第一次出现的序号（都是 `VDC_NO_INDEX` 表示没有） |
| | `FramesMatch`、`WholeMatches` | 1 相符、0 不符、-1 没有这项参照 |
| | `WholeHex[33]` | 算得的整段摘要 |

## `vdecprobe_conf.h` 的函数

| 函数 | 用途 |
|---|---|
| `VdcHashInit (VDC_HASH *)` | 整段上下文清成初值；逐帧上下文由 `VdcHashFrame` 每帧清一次 |
| `VdcHashFrame (VDC_HASH *, const VDC_FRAME *, uint8_t Digest[16])` | 把一帧送进两个上下文，给出这一帧的 16 字节摘要 |
| `VdcHashStreamFinal (VDC_HASH *, uint8_t Digest[16])` | 收尾整段上下文，给出整段摘要；调用一次之后整段上下文不可再用 |
| `VdcHex (const uint8_t Digest[16], char Hex[33])` | 摘要写成 32 位小写十六进制 |
| `VdcExpectInit (VDC_EXPECT *)` | 期望清成两项参照都没有 |
| `VdcParseFrameList (const char *, size_t, VPA_MD5_ENTRY *, uint32_t Capacity, uint32_t *Count)` | 读逐帧清单文本；行形规则同 `VpaMd5TextParse`，表由调用方给 |
| `VdcCountFrameLines (const char *, size_t)` | 数清单文本里的非空行；跳过空行的规则与 `VpaMd5TextParse` 相同 |
| `VdcLoadFrameList (const char *, size_t, const char *Path, VPA_MD5_ENTRY **Entries, uint32_t *Count, char *Why, size_t Cap)` | 先数非空行、按行数 `malloc` 表再解析；成功时 `*Entries` 是表（清单为空时为 `NULL`），调用方以 `VdcFrameListFree` 释放；失败时 `*Entries` 为 `NULL`，分配不到时 `Why` 写 `cannot allocate <n> entries for <Path>` |
| `VdcFrameListFree (const VPA_MD5_ENTRY *)` | 释放 `VdcLoadFrameList` 分配的表 |
| `VdcParseWholeDigest (const char *, size_t, VDC_DIGEST *, size_t *Pos)` | 读整段摘要：去掉首尾空白之后必须是 32 位十六进制，大小写都收 |
| `VdcVerdictBegin (VDC_VERDICT *, const VDC_EXPECT *)` | 开始对照 |
| `VdcVerdictFrame (VDC_VERDICT *, const VDC_EXPECT *, const uint8_t Digest[16])` | 送入一帧的摘要，按输出次序每帧一次 |
| `VdcVerdictEnd (VDC_VERDICT *, const VDC_EXPECT *, const uint8_t StreamDigest[16])` | 结束对照：写出整段摘要、补判帧数、比整段 |
| `VdcVerdictResult (const VDC_VERDICT *)` | 1 全部相符、0 有不符、-1 没有参照 |
| `VdcSniffContainer (const uint8_t *, size_t)` | 返回 `VDC_CONTAINER_IVF`、`_WEBM`、`_ANNEXB`、`_UNKNOWN` 之一 |
| `VdcContainerName (int)` | 返回 `ivf`、`webm`、`annexb`、`unknown`，写原因行用 |
| `VdcSegmentName (const char *Path, char *Name, size_t Cap)` | 段名取文件名去掉扩展名 |

## 原因码

| 码 | 取值 | 含义 |
|---|---|---|
| `VDC_OK` | 0 | 成功 |
| `VDC_ERR_TEXT` | 1 | 逐帧清单某行不是摘要行（`VpaMd5TextParse` 的 `VPA_ERR_MD5_TEXT` 转来） |
| `VDC_ERR_CAPACITY` | 2 | 逐帧摘要表容纳不下清单的全部行（`VPA_ERR_CAPACITY` 转来） |
| `VDC_ERR_HEX_LEN` | 3 | 整段摘要去掉首尾空白之后不是 32 位；`Pos` 写出空白之后第一个字符的偏移 |
| `VDC_ERR_HEX_CHAR` | 4 | 整段摘要的某一位不是十六进制；`Pos` 写出那一位的偏移（从 0 计） |
| `VDC_ERR_ALLOC` | 5 | 逐帧摘要表分配不到；`Why` 已写 `cannot allocate <n> entries for <文件>` |

## 三种布局的字节排法

亮度平面与色度平面都从各自的起点起、按 `Stride` 逐行取。色度平面取 `(Width + 1) / 2` 列、`(Height + 1) / 2` 行；每行的样本按 `U0 V0 U1 V1 …` 交错。

| 布局 | 8 位 / 10 位 | 一行里第 S 个样本的位置 | 送进 MD5 的字节 |
|---|---|---|---|
| NV12 | 8 位 | 亮度 `Row[S]`；色度 `Row[2S]` 是 U、`Row[2S + 1]` 是 V | 1 字节原值 |
| P010 | 10 位 | 亮度与色度都是 16 位小端样本，色度的 U、V 也交错 | 16 位样本右移 6 位、取低 10 位，再按 16 位小端写 2 字节 |
| RK 紧凑 10 位 | 10 位 | 一行是一条低位在前的位串，第 S 个样本占第 10 × S 到 10 × S + 9 位；色度的 U 是第 2S 个样本、V 是第 2S + 1 个 | 拆出的 10 位值按 16 位小端写 2 字节 |

RK 紧凑 10 位的一个样本总是跨两个字节：位号 n 在第 n / 8 字节的第 n % 8 位，每 4 个样本恰好 5 字节，第二个字节不超出一行的字节数 `ceil(样本数 × 10 / 8)`。一行从它自己的第一个字节起算，补到 `Stride` 的字节不进 MD5。

## 逐帧清单的行形

逐帧清单是文本，每行一个显示帧，按显示次序排。公共层收下面三种：

| 来源 | 行形 |
|---|---|
| libvpx（`.webm.md5`）与 libaom（`.md5`）的 md5sum 输出 | `<32 位摘要>  <文件名>`，两个空格 |
| md5sum 的二进制标记 | `<32 位摘要> *<文件名>` |
| ChromeOS 转出的 `.ivf.json.md5` | 每行只有 `<32 位摘要>` |

摘要之后只认空格、制表与星号；空行跳过；摘要不足 32 位、含非十六进制字符、或第 33 个字符不是空白与星号时报错。大小写十六进制都收，存下来统一写成小写。示例两行取自本机下载件：

```
69f9028d52f95d2e7f986c57b19fc018  vp90-2-02-size-66x66-66x66-0001.i420
0fb188f9f479022efebd0099578906b6  av1-1-b8-01-size-66x66.ivf-66x66-0001.i420
```

## 官方整段 MD5 的行形

JCT-VC 与 JVT 的压缩包里，整段 MD5 文件有五种行形，本机都出现过：

| 行形 | 例子 |
|---|---|
| 只有 32 位十六进制（整段摘要） | `cd7e815eb47e8138fec2185d4de84304` |
| 摘要加空格加星号加文件名 | `<摘要> *<文件名>.yuv` |
| 摘要加两个空格加文件名 | `<摘要>  <文件名>.yuv` |
| BSD 风格 | `MD5 (<文件名>) = <摘要>` |
| MD5summer 输出 | 以 `#` 开头的注释行加摘要行 |

公共层只收十六进制串一种：整段摘要由调用方从文件里取出来再交给 `VdcParseWholeDigest`。五种行形的解析属于套件生成脚本，不在本层。

## `vdecprobe_webm.h`

| 名称 | 内容 |
|---|---|
| `VDV_WEBM` | 整个文件的字节（`Data`、`Bytes`，缓冲由调用方持有）、选中的轨道号、拆出的块与帧（表按文件里的实际数目分配，各记容量与数目；帧有字节数、时间戳与指向文件缓冲的指针）。块表与帧表的时间戳（`BlockTime`、`Timecode`）存的是「所在簇的 `Timecode` 加块内时间戳」，单位毫秒，与 Matroska 的时间戳同一口径；帧按它排好，读取方不需要再加簇时间戳 |
| `VDV_WEBM_CTX` | 走元素树的状态：轨道表（至多 8 条，各记轨道号、类型、是否 VP9）、当前 TrackEntry、簇的四个字段（是否在簇里、簇时间戳、簇里已拆到的块数、第一个块的偏移）、失败标记与失败行的前缀 |
| `VdwWebmParse (VDV_WEBM *, const char *Prefix)` | 走完整个文件、选轨道、筛帧、按时间序排好；回 1 表示拆包成功（帧数可能为 0，由调用方判），回 0 表示已经写出一行失败原因（已分配的表由它自己释放）。同一结构再拆一次时先释放上一遍的表 |
| `VdwWebmFree (VDV_WEBM *)` | 释放块表与帧表；文件字节的缓冲 `Data` 不动，由调用方释放 |
| `WebmVint`、`WebmReadId`、`WebmReadSize`、`WebmReadUint`、`WebmReadUint64` | vint 的原值、元素 ID（最长 4 字节）、长度（全 1 为未知长度）、整数字段（4 字节与 8 字节两种） |
| `WebmBlock`、`WebmPickTrack`、`WebmOrderByTime`、`WebmWalk` | 拆一个 SimpleBlock/Block、按轨道筛帧、按时间戳（簇时间戳加块内时间戳）稳定排序、深度优先走元素树 |
| `WebmTotalTime (VDV_WEBM_CTX *, int32_t BlockTime, int32_t *Total)` | 簇时间戳加块内时间戳；和超出 `int32_t` 时写一行原因并回 0 |
| `WebmFail (VDV_WEBM_CTX *, const char *What)` | 写第一行失败原因，形如 `<前缀>: webm demux failed: <What>` |

拆包认的元素 ID：EBML 头 `1A 45 DF A3`、Segment `18 53 80 67`、Tracks `16 54 AE 6B`、TrackEntry `AE`、TrackNumber `D7`、TrackType `83`、CodecID `86`（`V_VP9`）、Cluster `1F 43 B6 75`、Timecode `0xE7`、SimpleBlock `A3`、Block `A1`、BlockGroup `A0`。其余元素跳过；未知长度按到父元素末尾为止。

`Timecode` 是簇的 `Timecode`（元素 ID `0xE7`，1～8 字节的无符号整数，簇里的块相对它），只在 `Cluster` 里面认；簇里没有它时簇时间戳按 0 计。拆包写出这几种原因（第一条失败之后停止，前缀由调用方给）：`block track number`、`block header`、`block lacing (these vectors do not use lacing)`、`cluster timecode size`（`Timecode` 的长度不在 1～8 字节内）、`cluster timecode after a block at offset <n>`（簇里先出现块、后出现 `Timecode`）、`cluster timecode <值> + block <值> out of range`（和超出 `int32_t`）、`no memory for <n> block(s)`、`no memory for <n> frame(s) for the track`，以及元素树的 `element id/size`、`element payload outside its parent`、`element payload past end of file`。

## `vdecprobe_av1.h` 的 IVF 入口

| 函数 | 用途 |
|---|---|
| `VpaIvfParseFourCc (const uint8_t *, size_t, const uint8_t FourCc[4], VPA_IVF *)` | 按给定 fourcc 解析 32 字节文件头 |
| `VpaIvfParseFramesFourCc (…, const uint8_t FourCc[4], VPA_IVF *, VPA_IVF_FRAME *, uint32_t Capacity, uint32_t *Count)` | 按给定 fourcc 解析文件头与每帧 12 字节帧头 |
| `VpaIvfParse`、`VpaIvfParseFrames` | 以 `AV01` 调上面两个，行为与出处见[解码探针的接口](../vdecprobe/reference.md) |

fourcc 不符时报 `VPA_ERR_MAGIC`，`Err.Field` 为 `ivf.fourcc`、`Err.Value` 为 fourcc 按小端读出的 32 位值、`Err.Pos` 为 8。

## `-scan` 的用法

`-scan` 读磁盘上的一份码流，建段后逐帧过寄存器库，每份码流写一行 `CONF-SCAN`。

```
mesa\tests\out\x64\vdecprobe.exe -scan -hevc -file ext-src\jctvc-conformance\extracted\WPP_A_ericsson_MAIN_2\WPP_A_ericsson_MAIN_2.bit
mesa\tests\out\x64\vdecprobe.exe -scan -regs -mem -hevc -file ext-src\jctvc-conformance\extracted\WPP_A_ericsson_MAIN_2\WPP_A_ericsson_MAIN_2.bit
```

| 项 | 取值 |
|---|---|
| 格式组 | `-h264`、`-hevc`、`-vp9`、`-av1`、`-mpeg1`、`-mpeg2`、`-mpeg4`、`-vp8`、`-jpeg` 之一，决定容器怎么读。`-mpeg1` 与 `-mpeg2` 等价（语法由码流定），`-mpeg4` 读 MPEG-4 Part 2 的基本流，`-vp8` 读 fourcc 为 `VP80` 的 IVF，`-jpeg` 读一份以 `FF D8` 起头的文件 |
| `-file` 的容器 | H.264 与 HEVC 读 Annex B；VP9 读 WebM 或 fourcc 为 `VP90` 的 IVF；VP8 读 fourcc 为 `VP80` 的 IVF；AV1 读 fourcc 为 `AV01` 的 IVF、Matroska，或由 `-obu` 点明是哪种 OBU 封装；旧格式（MPEG-1/2 与 MPEG-4 Part 2）读 Annex B，MPEG-1/2 的 `.mpg` 一类的系统层封装同样读（pack、系统头与 PES 的起始码在走读时跳过），MPEG-4 的 VOS 起始码是 `00 00 01 B0`；JPEG 读以 `FF D8`（SOI）起头的文件，一个文件一段一帧 |
| `-obu annexb`、`-obu section5` | 可缺，只与 `-av1 -file` 同给：点明没有文件头的 AV1 码流按附录 B（长度前缀的时间单元、帧单元与 OBU，OBU 头里可以不带长度）还是第 5.2 节的低开销格式（以时间分隔符为界）读。AV1 的文件头是 IVF 或 Matroska 时打印用法行、退出码 64；其余取值也这样 |
| `-regs` | 可缺。逐帧写写表（`DUMP` 行）与停写行（`DUMPSTOP`），行形见「`-scan -regs` 的写表输出」。`-mpeg1`、`-mpeg2`、`-mpeg4`、`-vp8`、`-jpeg` 与 `-regs` 同给时先写一行 `vdecprobe: -scan -regs is not available for the legacy formats, -vp8 and -jpeg (their write tables are not dumped)`，再打印用法行，退出码 64：这几组的写表比对留给内置向量与对照台 |
| `-mem` | 可缺，只与 `-scan -regs` 同给。另写块图（`DUMPMAP`）与私有表（`DUMPMEM`） |
| 同时给出的项 | 仅 `-scan`、`-file`、一个格式组、`-regs [-mem]` 与 AV1 的 `-obu`；与 `-dump`、`-md5`、`-md5all`、`-yuvref`、`-save`、`-load`、`-vp9-regs` 及其余测试组同给时打印用法行，退出码 64 |
| 设备与权限 | 不建设备、不提交作业、不读日志，不访问 GPU，无需管理员 |
| 参照 | 不读逐帧清单与整段摘要，不解码，不产生 `fail` 与 `decoded` |
| 输出 | 每份码流一行 `CONF-SCAN`，末行 `RESULT pass=<n> fail=<n> exit=<n>`；`error` 记一次失败，`ok`、`unsupported` 与 `parser` 各记一次通过 |

H.264 一支在 `CONF-SCAN` 行之外另写一行不存在帧的合计（跳号生成的帧按第 8.2.5.2 节取表面，不提交、不写表）：

```
INFO  h264: <段名>: <n> non-existing frame(s) took a surface
```

`n` 是本段全部图像之前新加的不存在帧数之和，为 0 时不写这一行；行形与 `-h264 -file` 的 `INFO` 行一致（`INFO` 之后两个空格、编码格式在前），行内不带解码序号；逐张的明细只在 `-h264 -file` 里写（见「`-h264 -file` 与 `-hevc -file` 的用法」）。

## `-md5` 与 `-md5all` 的读入

五个 `-file` 组（`-h264`、`-hevc`、`-vp9`、`-av1`、`-vp8`）的参照在找适配器、建设备之前读入并核对：参照文件错是输入错误，与驱动无关，在电脑上就应报出。

| 情形 | 输出 |
|---|---|
| 清单读不进来 | `TEST <段名>-init FAIL  <读文件的原因>` 与 `CONF` 行 `result=error`，退出码 1；不出现 `TEST adapter` |
| 某行不是摘要行 | 原因 `<文件> is not a per-frame MD5 list (a line is not a digest)` |
| 清单没有一行 | 原因 `<文件> holds no MD5 line` |
| 表分配不到 | 原因 `cannot allocate <n> entries for <文件>`，`<n>` 是非空行数 |
| 整段摘要不是 32 位十六进制 | 原因 `-md5all "<取值>" is not a 32-digit hexadecimal digest (<原因> at offset <偏移>)`，`<原因>` 为 `the length is not 32 digits` 或 `a digit is not hexadecimal` |
| 参照都对、适配器或设备的前提不通 | `CONF` 行 `result=fail`，原因是第一条失败的前提（没有本驱动的适配器时是 `no adapter of this driver was found (install the driver package)`） |

`-jpeg -file` 不读这两项：它的参照是 WIC 在同一份字节上解出的像素，按 PSNR 判；与 `-md5` 同给时打印用法行、退出码 64。

逐帧清单的表按文件里的非空行数分配，不设固定的项数上限。场编码段 `CVPA1_TOSHIBA_B` 的清单 90 行超过内置向量的 64 项，按行数分配后能读进。

## `-vp9 -file` 与 `-av1 -file` 的用法

两组读磁盘上的一段码流，按显示帧逐帧解，段末写一行 `CONF`：

```
mesa\tests\out\x64\vdecprobe.exe -vp9 -file ext-src\libvpx-vectors\vp90-2-02-size-66x66.webm -md5 ext-src\libvpx-vectors\vp90-2-02-size-66x66.webm.md5
mesa\tests\out\x64\vdecprobe.exe -av1 -file ext-src\aom-av1-vectors\av1-1-b8-01-size-226x226.ivf -md5 ext-src\aom-av1-vectors\av1-1-b8-01-size-226x226.ivf.md5 -md5all <整段摘要>
```

| 项 | 取值 |
|---|---|
| 格式组与容器 | `-vp9` 读 WebM 或 fourcc 为 `VP90` 的 IVF；`-av1` 读 fourcc 为 `AV01` 的 IVF、Matroska，或由 `-obu` 点明的 Annex B 与低开销格式（见「`-scan` 的用法」的 `-obu`）。段名取文件名去掉扩展名 |
| `-md5 <文件>` | 逐显示帧的清单，行形见「逐帧清单的行形」；可缺 |
| `-md5all <32 位十六进制>` | 整段摘要；可缺。两项都缺时结论为 `decoded` |
| `-save <目录>` | 比对失败的显示帧写成文件：VP9 为 `<目录>\<段名>-<帧号>.nv12`、10 位为 `.p010`；AV1 为 `<目录>\<段名>-<解码序号>.nv12` 或 `.p010`。字节排法见[解码探针的第 5 节](../vdecprobe/reference.md) |
| 同时给出的项 | 一个格式组、`-file` 与上面三项；与其余测试组、`-dump` 同给时打印用法行，退出码 64。与 `-scan` 同给时只扫描、不解码（那一组的参照与 `-save` 也不能给） |
| 设备与权限 | 经内核写表直通路径解码，需要本驱动与管理员，与内置各组相同 |

逐帧的 `TEST`、`INFO` 行与内置向量相同（[解码探针的输出格式](../vdecprobe/reference.md) 第 2、8 节）。建段或库的布局以能力之外、解析器限制的原因拒绝时写一行 `SKIP`，不逐帧报：

```
TEST <段名>-init SKIP <原因：字段与取值>
```

`-av1 -file` 的第一帧被库按能力拒绝时也只写这一行，余下的帧不提交；这两种结论记 `unsupported` 或 `parser`（见[结果分类表](#结果分类表)）。`CONF` 行的 `frames=` 左边是输出帧数，`first_bad=` 是第一张与清单或整段摘要不符的输出帧，`md5=` 是算得的整段摘要与期望值。

AV1 一支另有四处：每个时间单元只输出最后一个显示帧（隐藏帧仍然提交、不显示），一帧的多个 tile 组 OBU 合成一次提交，按操作点 0 丢弃的 OBU 写一行 `INFO  av1: …OBU(s) dropped`，序列之间的位深变化分子段（每段各行按解码序号接续）。读法与取舍见 [design.md](design.md) 的「AV1 的封装、操作点与输出」。

`-vp8 -file` 读 fourcc 为 `VP80` 的 IVF，其余各项与上面两组相同，`-save` 一项不接：

```
mesa\tests\out\x64\vdecprobe.exe -vp8 -file ext-src\vp8-test-vectors\vp80-00-comprehensive-001.ivf -md5 ext-src\vp8-test-vectors\vp80-00-comprehensive-001.ivf.md5
```

- 每个 IVF 帧都提交；`show_frame` 为 0 的帧不哈希、不占输出序号，写一行 `INFO` 说明，段末另写一行 `INFO  <段名>: vp8: <n> frame(s) in <s> sub-segment(s); <k> display frame(s) hashed; <h> hidden frame(s)`。
- 关键帧换了显示尺寸时另起子段（各子段重建解码缓冲），`CONF` 的 `frames=` 是显示帧数，`size` 取 IVF 文件头的宽高。
- 每帧一行 `INFO` 写帧类型、`show_frame`、分区数、量化与滤波参数、三个参考更新标志、表面号与概率表条目数，显示帧另写 `INFO <段名>-<帧号>: surface <n> output <k> md5 <算得> expected <期望>`。
- 建段或库的布局以能力之外的原因拒绝时写 `SKIP`，其余建段失败写 `FAIL`，随后写 `CONF`（行形与上面两组相同）。
- `-save` 不接：给出 `-save <目录>` 时既不打印用法行、也不写文件。目录在启动时按 `-save` 的通用规则建好，一帧也不写（本组没有把比对失败的帧写成文件的代码）；错帧只能从 `CONF` 的 `first_bad=` 与逐帧 `INFO` 行认。

## `-h264 -file` 与 `-hevc -file` 的用法

两组读磁盘上的一段 Annex B 码流，建段之后逐帧解码，按输出次序算每个输出帧的 MD5，段末写一行 `CONF`：

```
mesa\tests\out\x64\vdecprobe.exe -h264 -file ext-src\jvt-conformance\extracted\FRExt1_Panasonic_D\FRExt1_Panasonic.avc -md5 <逐帧清单> -md5all f7023a3a93cc98c0c8d83c1deaf11048
mesa\tests\out\x64\vdecprobe.exe -hevc -file ext-src\jctvc-conformance\extracted\WPP_A_ericsson_MAIN_2\WPP_A_ericsson_MAIN_2.bit -md5 <逐帧清单> -md5all cd7e815eb47e8138fec2185d4de84304
```

| 项 | 取值 |
|---|---|
| 格式组与容器 | `-h264` 与 `-hevc` 只读 Annex B：前 64 字节内有 `00 00 01` 起始码。IVF 与 WebM 不读，写 `TEST <段名>-init FAIL` 与原因。段名取文件名去掉扩展名 |
| `-md5 <文件>` | 逐输出帧的清单，行形见「逐帧清单的行形」；每行一个输出帧，场对只占一行；可缺 |
| `-md5all <32 位十六进制>` | 整段摘要；可缺。两项都缺时结论为 `decoded` |
| `-save <目录>` | 比对失败的输出帧写成 `<目录>\<段名>-out<输出序号>.nv12`；HEVC 的 10 位段为 `.p010`。字节排法见[解码探针的第 5 节](../vdecprobe/reference.md) |
| 同时给出的项 | 一个格式组、`-file` 与上面三项；与其余测试组、`-dump` 同给时打印用法行，退出码 64。与 `-scan` 同给时只扫描、不解码（参照与 `-save` 也不能给） |
| 设备与权限 | 经内核写表直通路径解码，需要本驱动与管理员，与内置各组相同 |

提交成功的图像逐帧一行 `TEST <段名>-<解码序号>`，行形与内置向量相同；每个输出帧另写一行 `INFO`，写输出序号、解码序号、表面号与这一帧的 MD5；场对的第二场再写一行：

```
INFO  <段名>-out<输出序号>: output frame <k>: decode index <d> surface[<s>], output md5 <摘要>
INFO  <段名>-out<输出序号>: output frame <k>: decode index <d> (second field of the pair on surface[<s>])
```

每张提交成功的图像另写一行，写它落在哪块表面、可见区的宽高与起点，以及驱动给的表面布局：

```
INFO  <段名>-<解码序号>: decode index <d> surface[<s>] sub-segment <n>; visible <宽>x<高> at (<左>, <上>), bit depth <位深>; stride <行距> aligned height <对齐高>
```

`visible` 是这一张的可见宽高，`at` 是可见区左上角在编码图像里的坐标（都按亮度采样计，见 [design.md](design.md) 的"输出裁剪的起点"）；`sub-segment` 是这个子段的序号，`stride` 是表面一行的字节数，`aligned height` 是按 64 行对齐的编码高度。

H.264 还写三种行：跳号生成的不存在帧取表面、`no_output_of_prior_pics_flag=1` 丢弃的输出单元，以及两场长期位不同的帧（DXVA 每帧只有一个长期位）：

```
INFO  h264: <段名>: decode index <d>: non-existing frame_num <f> takes surface <s>
INFO  h264: <段名>: <n> non-existing frame(s) took a surface (at most 8 line(s) were written per segment; after that only counted)
INFO  h264: <段名>: output unit of decode index <d> dropped (no_output_of_prior_pics_flag=1)
INFO  h264: <段名>: decode index <d>: frame_num <f> has one long-term and one short-term field
INFO  h264: <段名>: <n> frame_num(s) had one long-term and one short-term field (at most 32 line(s) were written; after that only counted)
```

不存在帧不提交、不读回，也不占解码序号（`-scan -regs` 不为它写表）；逐张的那一行同一段只写前 8 行（解码序号、`frame_num`、表面号），第 9 个起只计数，段末的合计行写出本段共多少个不存在帧（合计为 0 时不写）。`frame_num` 两场长期位不同的那一行同一段里同一个 `frame_num` 只写一次；32 个之后不再写行、只计数，段末写合计行（合计为 0 时不写）。

`-h264 -file` 的输出次序按 H.264 附录 C.4 的输出过程（[design.md](design.md) 的"H.264 的输出次序"与"H.264 的参考标记与不存在帧"两节）：撞出的图像在撞出的那一步哈希，可能比当前解码的图像早若干帧；`no_output_of_prior_pics_flag` 为 1 的 IDR 之前待输出的图像解码但不哈希、不占输出序号（`CONF` 的 `frames=` 只数输出的帧）。同一 `frame_num`、同一 PPS、同为参考或同为非参考、一顶一底、连续解码的两个场并成一个输出帧（互补场对）：第二场写第一场那块表面，第二场解完之后才把整帧送进 MD5；不成对的场单独输出一帧，结论不改，没有别的失败时 `CONF` 的 `reason=` 写明个数。H.264 组只有 8 位，表面是 NV12，宽高取 SPS 帧裁剪之后的可见尺寸。

`-hevc -file` 的输出次序按 H.265 C.5.2.2～C.5.2.4 的输出过程（[design.md](design.md) 的"HEVC 的输出次序"一节）：撞出的图像在撞出的那一步哈希，可能比当前解码的图像早若干帧；跳过的 RASL 不提交、不输出、不占表面。8 位取 NV12，10 位取 RK 紧凑 10 位，宽高按 SPS 的一致性窗口裁剪。表面从分配起留到它既不在参考 DPB、也不在待输出表里，撞出之前不会被分给别的图像。

子段：编码尺寸、位深或色度格式在 IRAP（H.264 为 IDR）处变化时，建段把码流切成子段，每个子段各建一次解码缓冲；输出序号与整段摘要跨子段连续（[design.md](design.md) 的"由文件建段与子段"一节）。撞出可以跨子段，因此旧子段的解码缓冲留到整段结束。

某一张被解析器或库拒绝时按[结果分类表](#结果分类表)记 `unsupported` 或 `parser`，并在这一帧停下：余下的帧不提交（它们多半引用被拒的帧），另写一行：

```
INFO  h264: <段名>: the segment was stopped at decode index <n>; the remaining frame(s) were not submitted
```

HEVC 的前缀是 `hevc:`。`CONF` 的 `frames=` 是停下之前的输出帧数，`reason=` 写这一帧的原因，且每次拒绝都带它的解码序号：解析拒绝的 `Why` 由 `VcfHevcPrepare`、`VcfH264Prepare` 写好，本身就以 `frame <解码序号>` 开头（片段级拒绝的冒号在片段序号之后），原样写进 `CONF`（`-scan` 用同一个 `Why` 写 `CONF-SCAN`，同一拒绝在两种行里的原因逐字相同）；库拒绝与进库之前的放弃由这一段在前面补上同一个解码序号，措辞与 `CONF-SCAN` 不同。`first_bad=` 只在失败能定位到输出帧时写输出序号：输出帧的哈希不符写那一帧；HEVC 的库拒绝写库拒绝所在的输出序号（此时已走的输出帧数）；解析拒绝与 H.264 的库拒绝定位不到输出帧，写 `-`。

建段阶段就拒绝时（容器不符、能力之外、解析器限制）不写逐帧行，只写一行 `TEST <段名>-init SKIP <原因>`（能力之外与解析器限制）或 `TEST <段名>-init FAIL <原因>`（其余），随后写 `CONF`。建解码缓冲时库在布局一层拒绝尺寸或位深，也写同一行 `SKIP`，结论记 `unsupported`；这一行还没有帧，`reason=` 只写布局拒绝的字段与取值，不带帧序号。

## `-mpeg1 -file`、`-mpeg2 -file` 与 `-mpeg4 -file` 的用法

三组读磁盘上的一段旧格式基本流（MPEG-1/2 的图像，MPEG-4 Part 2 的 VOP），建段之后逐个解码，每完成一帧与 `-yuvref` 的参照帧比一次，按输出次序算整段摘要，段末写一行读数 `INFO` 与一行 `CONF`：

```
mesa\tests\out\x64\vdecprobe.exe -mpeg2 -file <码流>.m2v -yuvref <参照>.yuv
mesa\tests\out\x64\vdecprobe.exe -mpeg1 -file <码流>.mpg -yuvref <参照>.yuv -save <目录>
mesa\tests\out\x64\vdecprobe.exe -mpeg4 -file <码流>.m4v -yuvref <参照>.yuv
```

| 项 | 取值 |
|---|---|
| 格式组与容器 | 三组都只读 Annex B：前 64 字节内有 `00 00 01` 起始码（MPEG-1/2 的 `.mpg` 一类的系统层封装同样读）。`-mpeg1` 与 `-mpeg2` 给哪一个都不改读法：段按码流取格式（首个序列头之后没有序列扩展的按 ISO/IEC 11172-2 解），`CONF` 的 `codec=` 因此写 `mpeg1` 或 `mpeg2`，与命令行给的组可以不同；`-mpeg4` 的 `codec=` 恒写 `mpeg4`（VOS、VOL 与 VOP 的语法与 MPEG-1/2 不同，读法不由开关定）。段名取文件名去掉扩展名 |
| `-yuvref <文件>` | 整段 I420 YUV：一帧先是 `W × H` 的亮度，再是 `((W + 1) / 2) × ((H + 1) / 2)` 的 V 与 U，`W`、`H` 是显示宽高；可缺。缺时只判解出帧来，结论记 `decoded`。长度不是帧字节数的整数倍时在找适配器之前报 `error` |
| `-save <目录>` | 第一张超出容差的输出帧与同序号的参照帧各写一份：`<目录>\<段名>-<图像号>-f<输出序号>.nv12` 与 `<目录>\<段名>-<图像号>-ref-f<输出序号>.nv12`。`<图像号>` 是完成这一帧的图像在段里的次序，与同一幅的 `TEST <段名>-<图像号>` 同号；场对完成一帧时写第二场的图像号。字节排法见[解码探针的第 5 节](../vdecprobe/reference.md) |
| `-md5`、`-md5all` | 不读：旧格式的参照是整段 YUV，与逐帧清单、整段摘要的形状不同，同给时打印用法行、退出码 64 |
| 同时给出的项 | 一个格式组、`-file` 与上面两项；与其余测试组、`-dump` 同给时打印用法行，退出码 64。与 `-scan` 同给时只扫描、不解码（`-yuvref` 与 `-save` 也不能给） |
| 设备与权限 | 经内核写表直通路径解码，需要本驱动与管理员，与内置各组相同 |
| 判据 | 只有块和一项：输出帧数等于参照的帧数，且每一帧的 16×16 亮度块与 8×8 色度块的样本和之差不超过块内样本数的 2 倍。逐位相同的帧数、偏差大于 2 的样本数与最大偏差只记录，不改判定（见 [design.md](design.md) 的"旧格式的参照与判据"） |

每幅图像一行 `INFO` 写类型、`picture_structure`、表面号、前向与后向参考表面号、片数与字节数，另有写表行（`entries=`、`addresses=`）与日志行，每幅图像一行 `TEST <段名>-<图像号>`。跳过的图像不提交、不写 `TEST`：

```
INFO  <段名>-<图像号>: I picture, structure 3, surface 0, forward 0xFFFF, backward 0xFFFF, 30 slice(s), 12345 byte(s)
INFO  <段名>-<图像号>: B picture skipped: no forward reference in an open GOP (the reference decoder skips it too)
```

每完成一帧按块和的口径写一行明细（行形与内置向量各组相同），段末另写本段的合计：

```
INFO  <段名>-<图像号>: crc 0x<算得> expected 0x<参照> (<bit-exact|differs>); <b> of <m> block(s) beyond the tolerance (2 per sample); worst block <平面> (<x>,<y>): sum <算得> expected <参照> over <n> sample(s)
INFO  <段名>: legacy: <k> of <n> frame(s) bit-exact; <v> sample(s) beyond 2 (fluster pixel); max sample diff <d>; <b> of <m> block(s) beyond the tolerance (2 per sample); worst block <平面> (<x>,<y>) frame <f>
```

`CONF` 的其余字段见下一节：`frames=` 左边是输出帧数、右边是参照的帧数，`md5=` 左边是按输出次序算得的整段摘要、右边恒为 `-`（旧格式没有官方整段摘要），`first_bad=` 是第一张超出容差的输出帧（帧数不同时写较短一侧的长度；已经比出更早的超差帧时保留那张，不换成帧数）。

建段在找适配器之前：容器不符、D 图像、H.262 第 6.3.9 节的取值表里不用的图像类型、MPEG-4 的 sprite、数据分割、RVLC、降分辨率、非矩形形状与其他走读拒绝、码流里没有图像（或没有 VOP）、参照长度不是帧字节数的整数倍，都写 `TEST <段名>-init SKIP <原因>`（能力之外与解析器限制）或 `FAIL <原因>`，随后写 `CONF`，不出现 `TEST adapter`。

## `-jpeg -file` 的用法

一组读磁盘上的一份 JPEG 文件：一个文件一段一帧，段末写一行读数 `INFO` 与一行 `CONF`。

```
mesa\tests\out\x64\vdecprobe.exe -jpeg -file <文件>.jpg
mesa\tests\out\x64\vdecprobe.exe -scan -jpeg -file <文件>.jpg
```

| 项 | 取值 |
|---|---|
| 格式组与容器 | 只读以 `FF D8`（SOI）起头的文件；其余容器报 `a -jpeg stream is one JPEG file starting with FF D8; the container here is <容器>`，记 `error`。段名取文件名去掉扩展名 |
| 能力之外 | 建段在找适配器之前核：没有帧头（只含表的简略格式，原因 `no frame header (tables-only abbreviated format)`）、`num_components` 不是 1 或 3、`bit_depth` 不是 8、宽或高不在 16～4096、采样不是 4:2:0／4:2:2／4:4:4、扫描不是 1、SOF 不是基线 `0xC0`。原因是 `unsupported`，写 `TEST <段名>-init SKIP <原因>` 与 `result=unsupported` 的 `CONF` 行，不找适配器 |
| 参照 | WIC 的 JPEG 解码器（`CLSID_WICImagingFactory`，平面 YCbCr 输出）在电脑上解同一份字节，在找适配器之前取好；解不出或宽高与 SOF 不同记 `error` |
| 判据 | 与 `-jpeg` 组相同：NV12 输出的亮度与色度 PSNR 都不低于 40 dB（色度按两种降采样取较高者）。PSNR 写进 `INFO` 行 |
| `-md5`、`-md5all`、`-yuvref` | 不读：三者的形状与本组的参照不同，同给时打印用法行，退出码 64。`-save` 也不写文件：目录按通用规则在启动时建好，一帧也不写（这一帧的定位用 `CONF` 的 `first_bad=` 与 PSNR 行，与 `-vp8` 同一口径） |
| 同时给出的项 | 一个格式组与 `-file`；与其余测试组、`-dump`、`-scan -regs` 同给时打印用法行，退出码 64 |
| 设备与权限 | 经内核写表直通路径解码，需要本驱动与管理员，与 `-jpeg` 组相同 |

段末的读数行与 `CONF` 行：

```
INFO  <段名>: jpeg: <宽>x<高> <采样>, <n> component(s), <n> scan(s), restart <n>; one frame of the file, compared with WIC
CONF <段名> codec=jpeg result=<pass|fail|unsupported|error> frames=1/1 first_bad=<0|-> md5=<输出的一帧摘要>/- reason=<原因|->
```

PSNR 的那一行形同 `-jpeg` 组的表（`psnr y <f> dB, chroma <f> dB …` 或灰度图的 `psnr y <f> dB against WIC (8bppGray)`）。`md5=` 是硬件输出按 I420 口径算的一帧摘要（NV12 布局），右边恒为 `-`；PSNR 不到 40 dB 时记 `fail`、`first_bad=0`。

## `CONF` 行

`VcfWriteConf`（`vdecprobe_conffile.h`）写这一行：

```
CONF <名> codec=<h264|hevc|vp9|av1|mpeg1|mpeg2|mpeg4|vp8|jpeg> result=<pass|fail|unsupported|parser|decoded|error> frames=<输出帧数>/<期望帧数|-> first_bad=<输出序号|-> md5=<整段摘要|->/<期望摘要|-> reason=<原因|->
```

| 字段 | 取值 |
|---|---|
| `CONF` 之后 | 段名，取文件名去掉扩展名 |
| `codec` | `h264`、`hevc`、`vp9`、`av1`、`mpeg1`、`mpeg2`、`mpeg4`、`vp8`、`jpeg`。MPEG-1/2 按码流取（首个序列头之后有没有序列扩展），与命令行给的 `-mpeg1`、`-mpeg2` 可以不同；`mpeg4` 是 MPEG-4 Part 2 基本流的段 |
| `result` | `pass` 全部相符；`fail` 有不相符；`unsupported` 库或解析器因能力之外的取值拒绝；`parser` 探针解析器的限制；`decoded` 两项参照都没有给；`error` 其余失败（参照读不进、码流损坏、建对象或提交失败，见[设计](design.md)的"结果分类"与"后端与共用的帧循环"） |
| `frames` | 左边输出帧数，右边期望帧数；没有逐帧清单时右边写 `-` |
| `first_bad` | 第一处失败能定位到的输出帧序号（输出帧的哈希不符、HEVC 的库拒绝）；定位不到时写 `-` |
| `md5` | 左边算得的整段摘要，右边期望的整段摘要；任一项没有时该项写 `-` |
| `reason` | 原因，到行尾，可含空格；没有时写 `-` |

## `vdecprobe_confrun.h`

经系统视频接口解码时的共用帧循环（[设计](design.md)的"后端与共用的帧循环"）。纯逻辑：只依赖 `vdecprobe_conf.h`、`vdecprobe_confseq.h`、`vdecprobe_conffile.h` 的纯逻辑区与 `vdecprobe_av1dec.h` 的纯逻辑段，不包含 D3D、D3DKMT 与寄存器库的头，不调 `printf`。

| 名字 | 内容 |
|---|---|
| `VCR_DXVA_H264`、`VCR_DXVA_HEVC_MAIN`、`VCR_DXVA_HEVC_MAIN10`、`VCR_DXVA_VP9_P0`、`VCR_DXVA_VP9_P2_10`、`VCR_DXVA_AV1_P0` | 帧循环选用的解码 profile（`VCR_DXVA_NONE` 为没有选上）；后端映射到各自的 GUID |
| `VCR_FMT_NV12`、`VCR_FMT_P010` | 输出格式；后端映射到 `DXGI_FORMAT_NV12`、`DXGI_FORMAT_P010` |
| `VcrPickProfile (Codec, Profile, BitDepth, ChromaFormatIdc, *Out, Why, Cap)` | 按设计的表选 profile 与输出格式；表外回 `VCF_UNSUPPORTED`，原因写格式名、profile、位深与色度格式 |
| `VCR_SUB` | 一个子段要建的东西：`Codec`、`Sub`、`Profile`、`BitDepth`、`Width`、`Height`、`Surfaces`、`MaxStreamBytes`、`FirstDecode`、`LastDecode` |
| `VCR_SUBMIT` | 一次提交：`Codec`、`Sub`、`Decode`、`Surface`、`Pic`/`PicBytes`、`Qm`/`QmBytes`（可为空）、`Slices`/`SliceBytes`、`Data`/`DataBytes`、`MbCount` |
| `VCR_BACKEND` | `Ctx` 与 `Open`、`Submit`、`View`、`Close`、`Line` 五个回调；前三个回 `VCF_PASS`、`VCF_UNSUPPORTED` 或 `VCF_ERROR` |
| `VCR_LINE_INFO`、`VCR_LINE_PASS`、`VCR_LINE_FAIL`、`VCR_LINE_SKIP` | `Line` 回调的 `Kind`：`INFO` 时 `Name` 是段名，三种 `TEST` 时 `Name` 是用例名（`<段名>-init`、`<段名>-<输出序号>` 或 `<段名>-whole`） |
| `VCR_ARGS` | 一段的输入：`Codec`、`Path`、`Obu`（`-obu` 的取值，0 未给）、`SaveDir`（`-save` 的目录，空为不存） |
| `VCR_OUT` | 一段的结果：`Conf` 交给 `VcfWriteConf`；`Opens`、`Submits`、`Views` 是三个回调的调用次数，`FailLines`、`FailMore` 是写出与没写出的逐帧 `FAIL` 行数，`LastCrop`、`CropChanges` 是最后一次读回的裁剪与相邻两次裁剪尺寸不同的次数 |
| `VcrExpectLoad (Md5Path, Md5All, *Expect, Why, Cap)`、`VcrExpectFree` | 读 `-md5` 的逐帧清单与 `-md5all` 的整段摘要（两项都可缺）；直通方式的 `VpConfExpect` 调同一个函数，原因串逐字相同 |
| `VcrFrameBytes (*F, Out)` | 把一帧（已裁剪）按送进 MD5 的次序写成字节串（Y、U、V，8 位一字节，10 位 16 位小端）；`Out` 为空时只回字节数。存错帧用 |
| `VcrRunFile (*Args, *Expect, *Backend, *Out)` | 一段：建段 → 按子段 `Open` → 逐帧准备与 `Submit` → 按输出过程 `View`、裁剪、哈希、对照 → 填 `CONF` 的各字段 → `Close`；返回结论 |

逐帧不符时写 `TEST <段名>-<输出序号> FAIL <原因> (decode <解码序号>, surface <表面号> of sub <子段号>)`，同一段只写前 8 行，其余计数，段末写一行 `INFO <段名>: <n> more output frame(s) differ; only the first 8 are listed`；整段不符而逐帧都没写 `FAIL`（帧数或整段摘要不符）时补一行 `TEST <段名>-whole FAIL`。建段或建对象被拒写 `TEST <段名>-init` 的 `SKIP`（能力之外）或 `FAIL`。

## `-via d3d11` 的用法

```
vdecprobe <-h264|-hevc|-vp9|-av1> -file <码流> -via d3d11 [-obu annexb|section5] [-md5 <逐帧清单>] [-md5all <整段摘要>] [-save <目录>] [-anyadapter [-Luid <高>:<低>]]
```

经 D3D11 视频解码接口解一段码流，写一行与直通方式同形的 `CONF`（设计见[设计](design.md)的"后端与共用的帧循环"与其中的"D3D11 后端"）。不带 `-via` 时 `-file` 仍走直通方式，用法与输出不变。

| 开关 | 与 `-via d3d11` |
|---|---|
| `-file <码流>` | 必须 |
| `-h264`、`-hevc`、`-vp9`、`-av1` | 恰好一个；`-mpeg1`、`-mpeg2`、`-mpeg4`、`-vp8`、`-jpeg` 没有 D3D11 后端 |
| `-md5`、`-md5all`、`-save` | 可选，含义与直通方式相同 |
| `-obu annexb` 或 `-obu section5` | 可选，规则与 `-av1 -file` 相同 |
| `-anyadapter [-Luid <高>:<低>]` | 可选：缺省用本驱动的适配器；`-anyadapter` 用系统缺省的硬件适配器，再加 `-Luid` 点名一块；`-Luid` 不带 `-anyadapter` 是用法错误 |
| 直通方式的开关：`-scan`、`-regs`、`-mem`、`-dump`、`-c`、`-load`、`-frame-gap`、`-vp9-regs`、`-yuvref`、`-grid`、`-decmd5`、`-rect`、`-av1exp` | 不可同用 |
| 其他各组：内置向量各组（`-reject`、`-empty`、`-pcm`、`-fault`、`-av1fault`、`-mcore*`、`-enginetdr`、`-rga3*`、`-iep2*`、`-jpegreject`）、`-d3d11*`、`-d3d9*`、`-dxvahd` | 不可同用 |
| `-adapter <序号>`、`-expect-*` | 不可同用 |

用法错误都写一行英文原因、用法与 `RESULT pass=0 fail=0 exit=64`，退出码 64：

| 情形 | 原因 |
|---|---|
| `-via` 没有取值 | `-via has no value; usage: -via d3d11 (with -file and one of -h264, -hevc, -vp9 or -av1)` |
| 取值不是 `d3d11` | `-via has '<取值>', this program decodes through d3d11 only` |
| 没有 `-file` | `-via d3d11 needs -file <stream> and exactly one of -h264, -hevc, -vp9 or -av1` |
| 格式组不是恰好一个 | `-via d3d11 needs exactly one of -h264, -hevc, -vp9 or -av1 (-mpeg1, -mpeg2, -mpeg4, -vp8 and -jpeg have no d3d11 backend)` |
| 与上表不可同用的开关同给 | `-via d3d11 cannot be combined with <第一个冲突的开关> (one run decodes one stream through d3d11 and writes one CONF line)` |
| `-Luid` 没有 `-anyadapter` | `-Luid with -via d3d11 needs -anyadapter (without it the adapter of this driver is used)` |

一次运行的输出依次是：适配器的 `TEST` 与 `INFO` 行（与 D3D11 各组相同）；下面两类 `INFO`；帧循环的 `TEST` 行（上一节）；段末可能有的 `E_PENDING` 计数；一行 `CONF`；`RESULT`。退出码有失败时 1，否则 0。

```
INFO  <段名>: via d3d11 adapter "<说明>" luid=0x<高>:0x<低> this-driver=<0|1>
INFO  <段名>: sub <k> frames <首>-<末>: <profile> <NV12|P010> decoder <宽>x<高> texture <宽>x<高>x<层数> raw=<ConfigBitstreamRaw> specific=0x<ConfigDecoderSpecific>
INFO  <段名>: DecoderBeginFrame answered E_PENDING <n> time(s); each was retried after 1 ms
```

- `this-driver` 按适配器的厂商号判断是不是本驱动；子段一行每个子段一行（`RAP_B_Bossen_2` 有三行）；`E_PENDING` 一行只在重试过时写。
- 缺省找不到本驱动的适配器时不解码，写 `CONF <段名> codec=<格式> result=error frames=0/- first_bad=- md5=-/- reason=no adapter of this driver among the enumerated adapters (adapter[n] lines above); give -anyadapter to decode on another GPU`，退出码 1。

后端写进 `reason=` 的原因（帧循环在前面加 `sub <k>: ` 或 `frame <解码序号>: `）：

| 原因 | `result` |
|---|---|
| `the adapter does not report the <profile> decode profile (<n> profile(s) enumerated)` | `unsupported` |
| `<profile> does not take <格式> output (CheckVideoDecoderFormat hr=0x<hr> supported=<0|1>)` | `unsupported` |
| `<profile> <格式> <宽>x<高> has no decoder configuration (GetVideoDecoderConfigCount hr=0x<hr> count=<n>)` | `unsupported` |
| `<profile> <格式> <宽>x<高> has no configuration with ConfigBitstreamRaw=<所要值> (offered: <各项的取值>)` | `unsupported` |
| `CreateVideoDecoder(<profile> <格式> <宽>x<高>, ConfigBitstreamRaw=<值>) returned 0x80070057` | `unsupported` |
| `the bitstream buffer holds <容量> bytes and the frame has <字节数>` | `unsupported` |
| `CreateVideoDecoder(…)` 的其余 `hr`、`CreateTexture2D(…)`、`CreateVideoDecoderOutputView(…)`、`GetDecoderBuffer(…)`、`ReleaseDecoderBuffer(…)`、`DecoderBeginFrame returned 0x<hr> (after <n> E_PENDING retries)`、`SubmitDecoderBuffers returned 0x<hr> (<n> buffer(s): picture <字节>, slice <字节>, bitstream <字节> bytes)`、`DecoderEndFrame returned 0x<hr>`、`Map(staging copy of layer <层>) returned 0x<hr>` | `error` |

## `-via d3d12` 的用法

```
d3d12probe <-h264|-hevc|-vp9|-av1> -file <码流> -via d3d12 [-obu annexb|section5] [-md5 <逐帧清单>] [-md5all <整段摘要>] [-save <目录>] [-Luid <高>:<低>] [-debuglayer]
```

经 D3D12 视频接口解一段码流，写一行与直通方式同形的 `CONF`（设计见[设计](design.md)的"D3D12 后端"）。`-file`、四个格式组开关、`-md5`、`-md5all`、`-obu`、`-save` 在 `d3d12probe` 里只与 `-via d3d12` 同用。

| 开关 | 与 `-via d3d12` |
|---|---|
| `-file <码流>` | 必须 |
| `-h264`、`-hevc`、`-vp9`、`-av1` | 恰好一个 |
| `-md5`、`-md5all`、`-save` | 可选，含义与直通方式相同 |
| `-obu annexb` 或 `-obu section5` | 可选，只与 `-av1` 同用；文件是 IVF 或 Matroska 时为用法错误 |
| `-Luid <高>:<低>` | 可选：缺省用第一个本驱动的适配器，给了时用这个 LUID 的硬件适配器 |
| `-debuglayer` | 可选：建设备之前打开 D3D12 调试层，段末把消息打成 `D12P-DBG` 行 |
| 其余任一组（图形各组、视频各组、`-vpure`、`-caps`、`-handletypes`）、`-warp`、`-core`、`-expect-*` | 不可同用 |

用法错误都向标准错误写一行英文原因，再打印用法，退出码 2（`d3d12probe` 一贯的用法错误退出码）：

| 情形 | 原因 |
|---|---|
| `-via` 没有取值 | `-via has no value; usage: -via d3d12 (with -file and one of -h264, -hevc, -vp9 or -av1)` |
| 取值不是 `d3d12` | `-via has '<取值>', this program decodes through d3d12 only` |
| 没有 `-file`，或格式组不是恰好一个 | `-via d3d12 needs -file <stream> and exactly one of -h264, -hevc, -vp9 or -av1 (<n> given)` |
| 与上表不可同用的开关同给 | `-via d3d12 cannot be combined with <第一个冲突的开关> (one run decodes one stream through d3d12 and writes one CONF line)` |
| `-obu` 与 `-av1` 以外的格式组同给 | `-obu is only valid together with -av1 -file -via d3d12` |
| `-obu` 给了而文件是 IVF 或 Matroska | `-obu reads an OBU stream, "<路径>" is an IVF file (an IVF stream needs no -obu)`（Matroska 同形） |
| 只与 `-via` 同用的开关单独给出 | `<开关> requires -via d3d12 (with -file and one of -h264, -hevc, -vp9 or -av1)` |

一次运行的输出依次是：进程与适配器的 `D12P-PROC`、`D12P-ADAPTER` 行；下面两类 `INFO`；建设备的 `D12P-VID a<n> test=vconf device …` 一行；帧循环的 `TEST` 行；一行 `CONF`；`D12P-MODS` 与 `RESULT pass=<n> fail=<n> exit=<0|1> skip=<n>`。退出码有失败时 1，否则 0。

```
INFO <段名>: via d3d12 adapter "<说明>" luid=0x<高>:0x<低> this-driver=<0|1>
INFO <段名>: sub <k> frames <首>-<末>: <profile> <NV12|P010> decoder <宽>x<高> texture <宽>x<高>x<层数> flags=0x<ConfigurationFlags> tier=<DecodeTier> stream_cap=<字节>
```

- `this-driver` 是 `-vdec` 一样的本驱动判别（说明含 RK3588、厂商号 `0x50434b52`、类型位不是间接显示且支持渲染）；子段一行每个子段一行（`RAP_B_Bossen_2` 有三行），纹理高是要求高度按 32 对齐时取整后的值。
- 找不到适配器时不解码，写 `<段名>-init` 的 `FAIL` 与 `CONF <段名> codec=<格式> result=error frames=0/- first_bad=- md5=-/- reason=no adapter of this driver among the enumerated adapters (<各适配器>); give -Luid <high>:<low> to decode on another GPU`，括号里每个适配器写 `a<n> "<说明>" ven=0x<厂商号> luid=<高>:<低> type_bits=0x<类型位> software=<0|1> own=<0|1>`；给了 `-Luid` 而没有这一块时原因是 `no hardware adapter with luid=<高>:<低> among the enumerated adapters (…)`。建不成设备或取不到视频接口时原因是 `D3D12CreateDevice on a<n> returned 0x<hr>` 或 `QueryInterface(ID3D12VideoDevice) on a<n> returned 0x<hr>`。

后端写进 `reason=` 的原因（帧循环在前面加 `sub <k>: ` 或 `frame <解码序号>: `）：

| 原因 | `result` |
|---|---|
| `<宽>x<高> is below 196 on an adapter that is not this driver's (creating a decoder heap at 66x66 and 160x90 removed the device on another vendor's GPU)` | `unsupported` |
| `<profile> <格式> <宽>x<高>: DECODE_SUPPORT SupportFlags=0x<值> ConfigurationFlags=0x<值> DecodeTier=<值> (not SUPPORTED)` | `unsupported` |
| 同上，括号里是 `(REFERENCE_ONLY_ALLOCATIONS_REQUIRED: this backend decodes into the reference texture array)` | `unsupported` |
| `<profile> <格式> <宽>x<高>, <n> layer(s): create_decoder returned 0x80070057`（`create_decoder_heap` 同） | `unsupported` |
| `the bitstream buffer holds <容量> bytes and the frame has <字节数>` | `unsupported` |
| `<步骤> returned 0x<hr>`：建对象的其余步骤（`decode_support`、`create_decoder`、`create_decoder_heap`、`create_texture`、`decode_queue`、`direct_queue`、`stream_buffer`、`upload_buffer`、`upload_map`），提交的 `stream_copy`、`decode_begin`、`decode_execute`，读回的 `readback` | `error` |
| `<步骤>: the fence wait timed out after 5000 ms (hr=0x80070102)` | `error` |
| `the readback rows of the two planes differ: luma <n> bytes, chroma <n> bytes` | `error` |

设备被移除时，`error` 的原因后面接 `; the device was removed, GetDeviceRemovedReason=0x<hr>`。

## `CONF-SCAN` 行

`VcfWriteScanLine` 写这一行：

```
CONF-SCAN <名> codec=<h264|hevc|vp9|av1|mpeg1|mpeg2|mpeg4|vp8|jpeg> result=<ok|unsupported|parser|error> size=<宽>x<高> bitdepth=<8|10> segments=<子段数> decode=<过库的帧数（MPEG-4 是 VOP 数）> output=<输出帧数> reason=<原因|->
```

| 字段 | 取值 |
|---|---|
| `CONF-SCAN` 之后 | 段名，取文件名去掉扩展名；建段失败时也写 |
| `codec` | 同 `CONF` 行 |
| `result` | `ok` 全部帧过库且没有限制；`unsupported`、`parser` 同 `CONF` 行；`error` 其余失败。扫描不写 `fail` 与 `decoded` |
| `size` | 裁剪后的可见宽高；建段失败、还不知道尺寸时写 `-` |
| `bitdepth` | 8 或 10；建段失败时写 `-` |
| `segments` | 子段数；建段失败时写 0 |
| `decode` | 被库接受的帧数 |
| `output` | 输出帧数：显示帧，`show_existing_frame` 每次显示算一次，隐藏帧不计；被跳过的 RASL 不建帧 |
| `reason` | 原因，到行尾，可含空格；没有时写 `-` |

示例两行取自本机扫描：

```
CONF-SCAN WPP_A_ericsson_MAIN_2 codec=hevc result=ok size=416x240 bitdepth=8 segments=1 decode=48 output=48 reason=-
CONF-SCAN PICSIZE_A_Bossen_1 codec=hevc result=unsupported size=1056x8440 bitdepth=8 segments=1 decode=0 output=10 reason=layout refused height=8440 (SIZE_MAX)
```

两种行的十六进制一律小写，输出序号从 0 计，缺项写 `-`。

## `-scan -regs` 的写表输出

`-scan -regs` 在 `CONF-SCAN` 行之外写每个被寄存器库接受的帧的写表，停写处写一行 `DUMPSTOP`。这些行由对照台（[寄存器对照测试台](../reg-oracle/reference.md)）与 MPP 的写表逐帧逐寄存器比较。开关经 `VcfScanOne` 的 `Flags`（`VCF_SCAN_REGS`、`VCF_SCAN_MEM` 两位）传到 `VcfScanSeg` 与四个扫描函数。不带 `-regs` 时 `-scan` 的输出与改动前逐字节相同。

| 行 | 出现 | 内容 |
|---|---|---|
| `DUMP <段> frame <k>: entries=<条目数> addresses=<地址条目数>` | `-regs` | 这一帧的写表，条目数与地址条目数（`flags` 带 `RKG_VID_REG_F_IOVA` 的条目数） |
| `DUMP <段> frame <k>: entry <i> reg=0x<偏移> flags=0x<标志> value=0x<值>` | `-regs` | 第 i 条，紧跟上面一行；i 从 0 到条目数减 1 |
| `DUMP <段> frame <k>: show_existing_frame; not submitted` | `-regs`，VP9 与 AV1 | `show_existing_frame` 不提交，没有写表 |
| `DUMPMAP <段>: block <名> gpu=0x<基址> size=<字节>` | `-mem` | 块图，写在第一条 `DUMP` 与第一张表之前；块名、次序与 size 的取法与 `-dump -mem` 相同（[解码探针的第 28 节](../vdecprobe/reference.md)） |
| `DUMPMEM <段> frame <k>: table <名> reg=0x<偏移> off=0x<块内偏移> bytes=<字节数> crc=0x<CRC32>` 与 `DUMPMEM <段> frame <k>: table <名> +0x<起点> <十六进制>` | `-mem` | 这一帧的私有表，写在该帧最后一条 `entry` 之后；表名、寄存器、长度与 `-dump -mem` 相同 |
| `DUMPSTOP <段> at <r>: <原因>` | `-regs`，见下 | 停写处；`r` 是已写表的帧数（`entries=` 行数） |

前两种行与 `-dump` 的 H.264 `entries=` 与 `entry` 两行逐字同形；`-dump` 的要点行（尺寸、POC、片位置、量化矩阵）不写，比较器只读前两种行与 `not submitted`。帧号 `k` 是解码序号：H.264 与 HEVC 取段内图像的下标（`Seg->Pic[]`，被跳过的 RASL 占号），VP9 取超帧拆开后的帧下标（`Seg->Frames[]`，含隐藏帧与 `show_existing_frame`），AV1 取帧头的序号（`Vpda1Walk` 的 `Item->Index`）。同一段里帧号严格递增。

HEVC 与 NoRaslOutputFlag 为 1 的 IRAP 关联的 RASL 不过库，也不写任何行：MPP 对它不建作业，写成图像会让按图像号对齐的计数错位。

停写在两种情形发生，此后本段不再写上面三类行，扫描本身照旧走完（`CONF-SCAN` 的 `decode=` 仍是整段过库的帧数）：

| 情形 | 原因 |
|---|---|
| 扫描的结论不是 `ok`（`unsupported`、`parser`、`error`） | `<结论名> <CONF-SCAN 的 reason 原文>`，例如 `parser frame 11: reference set failed at RefPicSetLtCurr=0`、`error cannot open <文件>` |
| H.264 与 HEVC 的第二个及以后的子段开始 | `sub-segment <n> starts (the block map changes)`，`n` 是子段号（从 0 计） |

两个情形可能同时成立（第二个子段开始之后某一帧被拒）：`DUMPSTOP` 只写一行，取先出现的那个，`at` 是两种情形共同的那一帧数（停写之后不再写表）。扫描在第一个子段走完（结论是 `ok` 且 `segments=1`）时不写 `DUMPSTOP`。这一行写在 `CONF-SCAN` 之前。

子段换块图时必须停写：比较器一段只收一份块图，而 `-mem` 的块图只写第一个子段，第二个子段的假地址与私有表与第一个不同。理由见[设计](design.md)的「扫描写表的停写点」。

用法错误（先写一行原因，再照别的用法错误写 `Usage` 与 `RESULT pass=0 fail=0 exit=64`，退出码 64）：

| 用法 | 第一行 |
|---|---|
| `-regs`（没有 `-scan`） | `vdecprobe: -regs is only valid together with -scan` |
| `-mem`（没有 `-dump`，也没有 `-scan -regs`） | `vdecprobe: -mem is only valid together with -dump or -scan -regs` |

## 结果分类表

每段一个结论。分类的代码在 `vdecprobe_conffile.h` 的 `VcfClassify*` 一组；原因码取自各格式的 `reference.md`（[解码寄存器库](../../decode-regs/README.md)）。表里没有的码按「其余」归。

| 来源 | 归 `unsupported` 的 | 归 `parser` 的 | 其余 |
|---|---|---|---|
| H.264 库 | `CHROMA`（4）、`LUMA_DEPTH`（5）、`CHROMA_DEPTH`（6）、`SLICE_GROUPS`（7）、布局层拒绝了宽或高（`LAYOUT`，16） | — | `fail` |
| H.264 探针解析 | 色度格式、两个位深与 FMO 的 `VPH_ERR_UNSUPPORTED`（片头解析只在 FMO 上回它；`VphDecodePictureEx` 只在色度格式、两个位深与 FMO 上回它）、SP 与 SI 片（`VCS_ERR_UNSUPPORTED`，字段 `slice_type`、取值为原值） | `VCS_ERR_PARSER`（旧次序函数 `VcsH264OutputOrder` 的 `no_output_of_prior_pics_flag=1`；文件建的段不再走它，改为 C.4.4 丢弃）、`VCS_ERR_MISSING`、字段为 `nal_unit_type`（片数据分割）的 `VCS_ERR_UNSUPPORTED`、能力取值以外的 `VPH_ERR_UNSUPPORTED`（表面号、SPS 与 PPS 不一致等） | `error`（截断、语法、范围、缓冲不足，以及 `VCS_ERR_GAP`、`VCS_ERR_STATE`、`VPH_ERR_GAP`、`VPH_ERR_STATE`） |
| HEVC 库与解析 | 色度格式、位深、尺寸越界、CTB 越界、四个 SPS 与 PPS 扩展标志、非 0 的 `nuh_layer_id`、使能缩放表却没有量化矩阵（库的 `SCALING`，6） | 其余 `VCS_ERR_UNSUPPORTED`；参考集推不出与库的 `RPS`（14） | `fail` / `error` |
| VP9 库与解析 | profile 1、3，12 位，尺寸越界 | — | `fail` / `error` |
| AV1 库与解析 | profile 1、2，12 位，单色，尺寸越界，tile 总数超过库的 128 项 | — | `fail` / `error`（封装读不下去、OBU 头不合规、时间单元里第二个帧头与打开的不一样、tile 组接不上） |
| JPEG 库与解析 | 没有帧头（只含表的简略格式）、分量数不是 1 或 3、位深不是 8、宽或高不在 16～4096、采样不是 4:2:0／4:2:2／4:4:4、扫描不是 1、SOF 不是基线 `C0`（`COMPONENTS`、`BIT_DEPTH`、`SIZE`、`SAMPLING`、`MULTI_SCAN`、`SOF`） | — | `fail`（SOS 的参数、量化表、霍夫曼表、码流尾、写表核对）／`error`（标记段长度越界、截断、WIC 解不出参照） |
| MPEG-1/2 库与解析 | D 图像（`picture_coding_type` 4）、库的 `CHROMA`（3）与 `SIZE`（5） | — | `fail`（库的其余拒绝）／`error`（截断、起始码之间的语法不合法、H.262 第 6.3.9 节的取值表里不用的图像类型、建段与分配不到） |

- 参考集推不出与库的 `RPS` 归 `parser`：探针按码流的 RPS 推参考集，不模拟参考图像的标记，两者都在同一处暴露解析器的限制。
- H.264 的 SP 与 SI 片归 `unsupported`：探针在分帧时就在第一张这样的图像上报出（字段 `slice_type`、取值为原值）。依据：MPP 在片头读出这两种片型时拒绝，VDPU381 的写表里没有切换片的语义 [参考: ext-src/rockchip-mpp/mpp/codec/dec/h264/h264d_slice.c:480-483]。
- H.264 的参考标记（MMCO）不再归 `parser`：`VphDecodePictureEx` 按 8.2.5.4 执行各条命令，命令所指的图像在探针的 DPB 里找不到、长期下标超过 `MaxLongTermFrameIdx`、frame_num 跳号而 `gaps_in_frame_num_value_allowed_flag` 为 0，都归 `error`，原因写命令号、`picNumX` 或 `LongTermPicNum` 与当前 `frame_num`。`no_output_of_prior_pics_flag=1` 也不再归 `parser`：附录 C.4.4 把它之前待输出的帧缓冲记为丢弃，段结论不因此改。
- 库的 `SCALING` 归 `unsupported`：SPS 或 PPS 使能了缩放表而码流没有带量化矩阵，库要求这份输入而不做推导。
- AV1 增强层 OBU 不再归 `parser`：按 5.3.1 的 `drop_obu()`，操作点 0 里没有的时域层与空域层的 OBU 在走读时丢弃并计数，段末另写一行 `INFO  av1: <段>: operating point 0 idc=0x<十六进制>, <n> OBU(s) dropped`，结论不因此改，输出帧数仍少于逐帧清单。造不出的情形记 `error`；tile 总数超过 128 记 `unsupported`（原因 `NumTiles=<n> (the library takes at most 128)`），上限来自库的 tile 信息块。
- `fail` 只在开发板上出现（输出与参照不同）。扫描不解码，库拒绝的其余码在扫描里写成 `error`。

## 套件清单

`new-vconf-suite.ps1`（`tools\vconf\`）在电脑上读上游套件定义与本机的码流目录，生成运行清单 `suite.tsv`；给 `-PackTo` 时另把码流与清单拷成一个自带清单的套件包。运行脚本与比对脚本只认 `suite.tsv`，不认上游套件定义的格式，因此"找文件"只发生在电脑上。

### 来源表 `vconf-sources.psd1`

来源表与脚本同目录，每个套件一项，共十一项字段：`Suite`、`Json`、`Group`、`Layout`、`FrameMd5`、`WholeMd5` 六项必给，`Root` 在非 `list` 布局必给，`Obu`、`SrcPrefix`、`Ext`、`YuvRef` 四项可以缺省。

| 字段 | 取值 | 说明 |
|---|---|---|
| `Suite` | 套件名 | 等于上游定义顶层的 `name`，与来源表不同时脚本报错；名单型套件（`list`）没有上游定义，按名单文件的写入 |
| `Json` | 相对 `<ExtSrc>\fluster\test_suites\` 的路径 | 上游套件定义；`Layout` 为 `list` 时是名单文件，相对脚本目录（可以给绝对路径） |
| `Group` | `-h264`、`-hevc`、`-vp9`、`-av1`、`-mpeg2`、`-mpeg4`、`-vp8`、`-jpeg` | 探针的格式组参数，原样写进 `suite.tsv` 的 `group` 列 |
| `Root` | 相对 `<ExtSrc>` 的路径，或这样的路径的数组 | 码流目录。数组只用于 `iso` 布局：按次序找，同名件在两个 `Root` 下都命中记 `ambiguous`。`list` 布局不写这一项 |
| `Layout` | `tree`、`flat`、`path`、`iso` 或 `list` | `tree`：每个测试项一个包目录，码流在包内任一层；`flat`：全部码流平铺在 `Root` 下；`path`：码流就在 `<Root>\<input_file>`，即上游的包内路径；`iso`：按上游 `source` 的 URL 找解出的件；`list`：按名单文件一行一个文件 |
| `SrcPrefix` | URL 前缀 | `iso` 布局要用：`source` 去掉这个前缀之后就是解出目录里的相对路径 |
| `Ext` | 带点的扩展名，例如 `.m2v`、`.m4v` | `iso` 布局要用：打包时码流按 `<段名><Ext>` 命名 |
| `YuvRef` | 相对 `<ExtSrc>` 的目录 | 参照 YUV 的目录，参照是 `<YuvRef>\<段名>.yuv`；没有参照的套件写空或省略，`ref` 列为空 |
| `Obu` | 空、`annexb` 或 `section5` | 给不给探针 `-obu`、给哪个：`annexb` 是附录 B，`section5` 是低开销格式，空表示不给（IVF 与 Matroska 按文件头认）。可以缺省，缺省按空处理；原样写进 `suite.tsv` 的 `obu` 列 |
| `FrameMd5` | `$true` 或 `$false` | 有没有逐帧清单，清单是 `<码流路径>.md5` |
| `WholeMd5` | `$true` 或 `$false` | 给不给探针 `-md5all`，取值取上游的 `result` |

来源表原有的十项：

| `Suite` | `Json` | `Group` | `Root` | `Layout` | `Obu` | `FrameMd5` | `WholeMd5` | 条数 |
|---|---|---|---|---|---|---|---|---|
| `JVT-AVC_V1` | `h.264\JVT-AVC_V1.json` | `-h264` | `jvt-conformance-full\extracted` | `tree` | 空 | `$false` | `$true` | 135 |
| `JVT-FR-EXT` | `h.264\JVT-FR-EXT.json` | `-h264` | `jvt-conformance-full\extracted` | `tree` | 空 | `$false` | `$true` | 69 |
| `JCT-VC-HEVC_V1` | `h.265\JCT-VC-HEVC_V1.json` | `-hevc` | `jctvc-conformance\extracted` | `tree` | 空 | `$false` | `$true` | 147 |
| `VP9-TEST-VECTORS` | `vp9\VP9-TEST-VECTORS.json` | `-vp9` | `libvpx-vp9-full` | `flat` | 空 | `$true` | `$true` | 305 |
| `VP9-TEST-VECTORS-HIGH` | `vp9\VP9-TEST-VECTORS-HIGH.json` | `-vp9` | `libvpx-vp9-full` | `flat` | 空 | `$true` | `$true` | 6 |
| `AV1-TEST-VECTORS` | `av1\AV1-TEST-VECTORS.json` | `-av1` | `aom-av1-full` | `flat` | 空 | `$true` | `$true` | 242 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B` | `av1\AV1-ARGON-PROFILE0-CORE-ANNEX-B.json` | `-av1` | `argon-av1-streams\extracted` | `path` | `annexb` | `$false` | `$true` | 815 |
| `AV1-ARGON-PROFILE0-NON-ANNEX-B` | `av1\AV1-ARGON-PROFILE0-NON-ANNEX-B.json` | `-av1` | `argon-av1-streams\extracted` | `path` | `section5` | `$false` | `$true` | 70 |
| `AV1-ARGON-PROFILE0-STRESS-ANNEX-B` | `av1\AV1-ARGON-PROFILE0-STRESS-ANNEX-B.json` | `-av1` | `argon-av1-streams\extracted` | `path` | `annexb` | `$false` | `$true` | 88 |
| `AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B` | `av1\AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B.json` | `-av1` | `argon-av1-streams\extracted` | `path` | `section5` | `$false` | `$false` | 114 |

旧格式与 JPEG 的六项另用三个键（`SrcPrefix`、`Ext`、`YuvRef`；后三项没有这三项，`Obu` 与 `YuvRef` 都为空）：

| `Suite` | `Json` | `Group` | `Root` | `Layout` | `SrcPrefix` | `Ext` | `YuvRef` | 条数 |
|---|---|---|---|---|---|---|---|---|
| `MPEG2_VIDEO-MAIN` | `mpeg2v\MPEG2_VIDEO-MAIN.json` | `-mpeg2` | `iso-13818-4-video\extracted`、`iso-13818-4-video-long\extracted`（数组） | `iso` | `https://standards.iso.org/ittf/PubliclyAvailableStandards/ISO_IEC_13818-4_2004_Conformance_Testing/` | `.m2v` | `vconf-legacy-ffref\MPEG2_VIDEO-MAIN` | 43 |
| `MPEG4_VIDEO-SimpleProfile` | `mpeg4v\MPEG4_VIDEO-SimpleProfile.json` | `-mpeg4` | `iso-14496-4-video\extracted` | `iso` | `https://standards.iso.org/ittf/PubliclyAvailableStandards/` | `.m4v` | `vconf-legacy-ffref\MPEG4_VIDEO-SimpleProfile` | 3 |
| `MPEG4_VIDEO-AdvancedSimpleProfile` | `mpeg4v\MPEG4_VIDEO-AdvancedSimpleProfile.json` | `-mpeg4` | `iso-14496-4-video\extracted` | `iso` | `https://standards.iso.org/ittf/PubliclyAvailableStandards/` | `.m4v` | `vconf-legacy-ffref\MPEG4_VIDEO-AdvancedSimpleProfile` | 30 |
| `VP8-TEST-VECTORS` | `vp8\VP8-TEST-VECTORS.json` | `-vp8` | `vp8-test-vectors` | `flat` | — | — | — | 61 |
| `JPEG-T83` | `vconf-jpeg.txt` | `-jpeg` | — | `list` | — | — | — | 21 |
| `JPEG-LOCAL` | `vconf-jpeg.txt` | `-jpeg` | — | `list` | — | — | — | 24 |

十六个套件合计 2,173 条，逐帧清单 614 份（Argon 的四个套件没有逐帧清单；旧格式的六个套件里只有 VP8 有，61 份）。上游定义的顶层有 `name`、`codec`、`description`、`test_vectors` 四项，HEVC 那份另有 `test_method`（取值 `md5`）[参考: ext-src\fluster\test_suites\h.265\JCT-VC-HEVC_V1.json:1330]；脚本读顶层的 `name` 与 `test_vectors`，`test_method` 不读，整段 MD5 给不给由来源表的 `WholeMd5` 决定。每条测试项有 `name`、`source`、`source_checksum`、`input_file`、`output_format`、`result` 六项，脚本读其中的 `name`、`input_file`、`output_format`，`WholeMd5` 为真时另读 `result`，`iso` 布局另读 `source` [参考: ext-src\fluster\test_suites\h.264\JVT-FR-EXT.json:6-13]。

- `WholeMd5` 对十个套件里的九个为真，这九个套件的段都给 `-md5all`。VP9 与 AV1 的三个套件另有逐帧清单，这三个套件的段两项参照都给。Argon 的错误套件为假：上游的 `result` 是空串（它的每一项都故意违反一条码流一致性要求，参照解码器没有输出），有意不比整段摘要，不靠空串碰巧省掉。
- AV1 的整段 MD5 与上游 `result` 口径相同：两段 8 位 AV1 码流带 `-md5all <上游 result>` 在开发板上运行，`CONF` 行都是 `pass`，算得的整段 MD5 与上游 `result` 相同。开发板实测：`av1-1-b8-01-size-226x226` 输出 2 帧，整段摘要 `8717076838a34fced3d230c0827e1319`；`av1-1-b8-02-allintra` 输出 39 帧，整段摘要 `4f00f5a1a173a99c1bf0406dea809182`。
- 三个 JVT 与 HEVC 的套件没有逐帧清单：包里同名的 `.md5` 是上游发布的整段文件摘要，不是逐帧清单。
- 不校验上游的 `source_checksum`：它是上游压缩包的校验值，本机存的是解出的文件，完整性由各码流目录的 `MANIFEST.tsv` 负责。
- 旧格式与 JPEG 的六个套件里，`WholeMd5` 只有 VP8 为真（上游的 `result` 是整段摘要，口径已在开发板上核对）；MPEG 两类的上游 `result` 是空串，不比对。MPEG 两类的参照是 FFmpeg 解出的整段 I420 YUV，写在 `YuvRef` 与 `ref` 列，探针的 `-yuvref` 用它；JPEG 的参照是开发板上 WIC 解同一文件，不在本机，因此 `YuvRef`、`md5`、`md5all` 三列为空。
- MPEG-1 语法的码流不另设套件：`MPEG2_VIDEO-MAIN` 的 43 段里有 6 段没有序列扩展（`MEI`、`MEI.stream16`、`tcela-16`、`tcela-18`、`tcela-19`、`ccm1`），格式组仍是 `-mpeg2`，语法由码流决定（`CONF` 行的 `codec=mpeg1`）。

### 参数

| 参数 | 必给 | 说明 |
|---|---|---|
| `-ExtSrc` | 是 | 本机 ext-src 的根目录，下面有 `fluster\test_suites\` 与各码流目录 |
| `-Sources` | 否 | 来源表，缺省是脚本同目录的 `vconf-sources.psd1` |
| `-OutDir` | 二选一 | 只写运行清单：`suite.tsv` 写进这个目录，目录不存在时建 |
| `-PackTo` | 二选一 | 生成套件包：码流与清单拷进这个目录，目录必须不存在或为空 |
| `-Suite` | 否 | 只取这些套件，逗号分隔；名字不在来源表里时报错 |
| `-Names` | 否 | 名单文件，每行 `<Suite>/<name>`，`#` 起是注释；名字不在选出的套件里时报错，写出文件、行号与原文 |

- `-OutDir` 与 `-PackTo` 给且只给一个。
- `-Suite` 与 `-Names` 可以同时给出，取交集；只给 `-Names` 时按名单里的套件读定义。
- `-Names` 的用途是取一段短名单（例如开发板上的短判据），不必为几段拷整个套件。入库的名单是该短判据的 `tools\vconf\vconf-smoke.txt`：十二行，六个套件，每组前有注释写出这一组的用途（[测试](testing.md)的「开发板短判据」）；旧格式与 JPEG 的短判据是 `tools\vconf\vconf-smoke-legacy.txt`：十九行，六个套件（[测试](testing.md)的「开发板短判据（旧格式与 JPEG）」）。

### 找本机码流的规则

码流文件名取上游 `input_file` 的最后一段：`input_file` 是上游压缩包内的路径，正斜杠分隔，可以带目录，例如 `FRExt_MMCO4_Sony_B/FRExt_MMCO4_Sony_B.264`。

- `flat`：`<Root>\<文件名>`。
- `tree`：在 `<Root>\<name>\` 下递归找同名文件，必须恰好一个，比较不分大小写（包内层数不定，码流文件名也可以与 `name` 无关，大小写还可以不同）。
- `path`：`<Root>\<input_file>`，上游的包内路径原样接在 `Root` 下（正斜杠换成反斜杠）。解出目录保持了压缩包里的相对路径，一条 `input_file` 对应一个文件；`input_file` 的第一段是压缩包的顶层目录名，`Root` 不再重复它。
- `iso`：按上游 `source` 的 URL 找。`source` 去掉 `SrcPrefix` 之后是解出目录里的相对路径：以 `.gz` 结尾的去掉 `.gz` 就是那一个文件（例如 `Video/bitstreams/main-profile/att/att_mismatch/att.bits`）；以 `.zip` 或 `.tgz` 结尾的去掉扩展名是包目录，在其中按 `input_file` 的末段递归找，必须恰好一个（包内层数不定，例如 `c041935_…_Bitstreams.zip\vcon_a1ge_13_asp_l4.bits` 就多一层）。`Root` 是数组时按次序找：命中两个以上记 `ambiguous`。扩展名不是这三种时按写法错误报出 `source`。
- `list`：名单文件一行一个文件，行形是 `<套件><TAB><相对 <ExtSrc> 的路径>`，`#` 起到行尾是注释（`tools\vconf\vconf-jpeg.txt`）。段名取文件名去掉扩展名；同一份名单可以放几个套件，各套件只取第一列等于自己的行。这类套件没有上游定义，`format`、`md5`、`md5all`、`obu`、`ref` 五列为空。
- 找不到时该行记 `missing`，多于一个时记 `ambiguous: <个数>`；两种都仍写进运行清单，原因写进 `note` 列，`file` 列写按规则找过的路径。末行报出两种的个数，任一不为 0 时退出码 2。
- 逐帧清单（`FrameMd5` 为真）取 `<码流路径>.md5`，不在时该列留空并计入末行的 `nomd5`。
- 同一套件里段名不重，重名时报错并写出两条的文件名与 `name`：打包时同名会互相覆盖，运行时也分不出是哪一段。段名取打包名的文件名去掉扩展名，`iso` 布局的打包名是 `<段名><Ext>`，其余布局是码流的文件名——因此 `MPEG2_VIDEO-MAIN` 里三段 `bit_stream`、两段 `conf4.bit` 能共存（段名 `gi_9_bit_stream` 一类不重）。

### `suite.tsv` 的列

UTF-8 无 BOM、制表符分隔、首行列名，每条测试项一行，次序为来源表的次序与上游定义的次序。

| 列 | 内容 |
|---|---|
| `suite` | 套件名 |
| `name` | 上游的 `name`，按原样写（VP9 的带扩展名，AV1 的不带） |
| `group` | 来源表的 `Group` |
| `file` | 码流的路径 |
| `md5` | 逐帧清单的路径，没有时留空 |
| `md5all` | 整段 MD5，来源表的 `WholeMd5` 为假时留空 |
| `format` | 上游的 `output_format` |
| `note` | `missing`、`ambiguous: <个数>`，或空 |
| `obu` | 来源表的 `Obu`：`annexb`、`section5`，或空（不给探针 `-obu`） |
| `ref` | 参照 YUV 的路径（`<YuvRef>\<段名>.yuv`），来源表没有 `YuvRef` 时留空（不给探针 `-yuvref`） |

- `obu` 与 `ref` 是依次加在最后的两个可缺省列：八列、九列（带 `obu`）与十列（带 `obu`、`ref`）的表头运行脚本都认，缺列的行按该列为空处理，开发板上已有的套件包不用重做。
- `file`、`md5` 与 `ref` 相对套件根：不打包时套件根是 `-ExtSrc`，路径就是本机相对路径（例如 `jvt-conformance-full\extracted\sp2_bt_b\H26L\BitstreamExchange\sp2_bt_b.h264`）；打包时套件根是 `-PackTo` 给的目录，码流放在 `streams\<Suite>\<文件名>`，参照放在 `refs\<Suite>\<段名>.yuv`。
- 套件包里的码流与逐帧清单按 `streams\<Suite>\<文件名>` 存放、参照按 `refs\<Suite>\<段名>.yuv` 存放，清单在同一套件内段名不重，因此同一层目录下不会撞名。

### 末行与退出码

| 情形 | 末行 | 退出码 |
|---|---|---|
| 全部找到 | `NEW-VCONF-SUITE: OK suites=<n> entries=<n> missing=<n> ambiguous=<n> nomd5=<n> framemd5=<n>` | 0 |
| 有 `missing` 或 `ambiguous` | 同上，`OK` 换成 `INCOMPLETE` | 2 |
| 参数或输入出错 | `NEW-VCONF-SUITE: FAIL (<原因>)` | 1 |

- `entries` 是写进清单的条数，`suites` 是其中出现的套件数，`framemd5` 是有逐帧清单的条数，`nomd5` 是要了逐帧清单却没有的条数。
- 末行之前的两行只是说明：`NEW-VCONF-SUITE: wrote <suite.tsv 的路径>`，打包时另有 `NEW-VCONF-SUITE: copied <文件数> file(s), <字节数> byte(s) to <目录>`。
- `FAIL` 一律写出对象与取值：文件、字段、项序号或行号。打包时目标目录不空、`-OutDir` 与 `-PackTo` 同时给出、来源表或上游定义读不进、码流目录不在，都属于这一类。
- 打包时拷完逐个核对字节数与源相同；不等时报错，不留下一个拷了一半的套件包。

## 运行脚本

`run-vconf.ps1`（`tools\vconf\`）按运行清单 `suite.tsv` 每段起一个 `vdecprobe` 进程，把结论写进 `results.tsv`。电脑上用扫描方式，开发板上用解码方式与经 D3D11 视频接口的 `d3d11` 方式，脚本与两份文件的格式在各处相同。脚本只认 `suite.tsv`，不读上游套件定义，也不读本机码流目录的层数（见「套件清单」），因此整个文件可以原样拷到开发板上运行，路径全部由参数给出。

### 参数

| 参数 | 必给 | 说明 |
|---|---|---|
| `-Mode` | 是 | 运行方式，取命令模板表里的方式名（现在是 `scan`、`decode` 与 `d3d11`，不区分大小写） |
| `-Exe` | 是 | `vdecprobe.exe` 或 `d3d12probe.exe` 的路径。`.ps1` 以 `pwsh -NoProfile -File` 启动，其余按程序直接启动 |
| `-SuiteDir` | 二选一 | 套件目录：里面有 `suite.tsv`，清单里的相对路径以它为根 |
| `-SuiteFile`、`-Root` | 二选一 | 运行清单的路径，与清单里相对路径的根目录；两个同时给出 |
| `-WorkDir` | 是 | 工作目录，放 `results.tsv` 与 `logs\`；不存在时建，也是子进程的当前目录 |
| `-TimeoutSec` | 否 | 一段的超时秒数，缺省 300，0 表示不限 |
| `-Retry` | 否 | 先重新运行这些结论的段，逗号分隔，例如 `crash,timeout`；取值要在结论词表里 |
| `-Suite` | 否 | 只运行这些套件，逗号分隔 |
| `-Filter` | 否 | 只运行 `name` 匹配这个通配的段，写法同 `-like`，例如 `*resize*` |
| `-DryRun` | 否 | 只打印每段要运行的命令，不起进程、不写结果文件 |
| `-ExtraArgs` | 否 | 原样附在每段命令末尾的参数，例如 `-ExtraArgs '-anyadapter'` 或 `-ExtraArgs '-anyadapter','-Luid','<高>:<低>'`；不给时每段的命令与不带这个参数时逐字相同 |

- `-SuiteDir` 与 `-SuiteFile`、`-Root` 给且只给一组。
- `-Suite` 与 `-Filter` 可以同时给出，取交集；一条也没选出来时报错，写出清单的路径、选的是哪些套件与哪个通配。
- 结论词表：探针的 `pass`、`fail`、`unsupported`、`parser`、`decoded`、`error`，扫描的 `ok`，以及脚本自己判的 `timeout`、`crash`、`noline`、`missing`。
- `-Retry` 点名的行先移进 `results.tsv.bak-<时间>`，再重新运行。
- `-ExtraArgs` 的每一项按逗号再拆开、去掉两侧的单引号或双引号、丢掉空项：`pwsh -File` 把 `'a','b'` 传成一个以逗号连接的字符串，两种传法因此得到同样的命令。清单、方式表与结果文件都不因它改变。

### 命令模板

运行方式与命令模板是脚本里的一张表（`$script:ModeTable`），一行一种方式。一行的四类列：

| 列 | 内容 |
|---|---|
| `Name` | 方式名，`-Mode` 的取值（不区分大小写），也写进 `results.tsv` 的 `mode` 列与续跑的键 |
| `Prefix` | 结果行的前缀：从这一段进程的输出里找以它开头的行 |
| `Args` | 参数的拼法。`{花括号}` 里的取值来自 `suite.tsv` 的 `group`、`file`、`obu`、`ref`、`md5`、`md5all`（路径含空格仍按一个参数给）；方括号括起来的整组在取值为空时整组省略 |
| `Frames`、`FirstBad`、`Md5` | 结果文件这三列各取结果行的哪几个字段、按 `/` 拼；空表示这一种方式不比这项参照，结果文件里写 `-` |

表里现在的四行：

| `Name` | `Prefix` | `Args` | `Frames` | `FirstBad` | `Md5` |
|---|---|---|---|---|---|
| `scan` | `CONF-SCAN` | `-scan {group} -file {file} [-obu {obu}]` | `decode` 与 `output` | 空 | 空 |
| `decode` | `CONF` | `{group} -file {file} [-obu {obu}] [-yuvref {ref}] [-md5 {md5}] [-md5all {md5all}]` | `frames` | `first_bad` | `md5` |
| `d3d11` | `CONF` | `{group} -file {file} [-obu {obu}] -via d3d11 [-md5 {md5}] [-md5all {md5all}]` | `frames` | `first_bad` | `md5` |
| `d3d12` | `CONF` | `{group} -file {file} [-obu {obu}] -via d3d12 [-md5 {md5}] [-md5all {md5all}]`（`-Exe` 给 `d3d12probe.exe`） | `frames` | `first_bad` | `md5` |

- 加一种方式（后端）在表里加一行，判定次序、超时、日志、结果文件与续跑这些与方式无关的部分不改；`d3d11`、`d3d12` 两行与 `decode` 只差 `-via <后端>`，不带 `-yuvref`（旧格式不经后端）。
- `-Mode` 的取值不在表里时写 `RUN-VCONF: FAIL (-Mode has '<取值>', expected one of <表里的方式名>)`，退出码 1。
- `{group}` 取 `suite.tsv` 的 `group` 列原样，取值限定在这八个里：`-h264`、`-hevc`、`-vp9`、`-av1`、`-mpeg2`、`-mpeg4`、`-vp8`、`-jpeg`；清单里写了别的组时按行形错误报出文件、行号与白名单。`{file}`、`{ref}`、`{md5}` 是清单里那一列的路径接在根目录之后。
- `{obu}` 取 `suite.tsv` 的 `obu` 列原样，位置在 `-file <码流>` 之后：各方式都带它，`.obu` 的封装由它给出（附录 B 与低开销格式的扩展名相同，探针不猜）。`obu` 列为空时不给 `-obu`。
- `{ref}` 取 `suite.tsv` 的 `ref` 列原样，位置在 `-obu` 之后、`-md5` 之前：只有解码方式带它，是 MPEG-1/2 与 MPEG-4 Part 2 的整段 I420 YUV 参照（`-yuvref`）。`ref` 列为空时不给 `-yuvref`。
- `md5` 与 `md5all` 两列为空时方括号里那一组整组省略：探针按没有这项参照处理，结论可能是 `decoded`。
- 参数按数组逐个传给子进程，路径含空格时不拼命令行。
- 标准输出与标准错误一起写进 `<WorkDir>\logs\<suite>\<name>.txt`；工作目录是 `-WorkDir`，探针的相对路径（`-save` 一类）因此落在工作目录下。
- 自测按表里的每一行核对前缀、结果文件三列的取法与参数的拼法；表里多一行而自测没有对应的期望时那一项失败（这一项不许缺）。

### 结论的判定次序

一段一个结论，先中先得：

1. 码流文件不在：`missing`，不起进程，也没有日志。
2. 进程在 `-TimeoutSec` 内没有退出：杀掉进程树，`timeout`。`-Exe` 是 `.ps1` 时被杀的是 `pwsh`，只杀一个进程会留下它的子进程。
3. 输出里有以所取前缀开头、段名等于码流文件名去掉最后一个扩展名的行：取它的 `result` 作结论，其余字段按原样写。有多行时取最后一行，并在 `reason` 前加 `multiple lines;`。
4. 没有这样的行，退出码也不是 0、1、64：`crash`，`reason` 写退出码的十六进制与输出的最后一个非空行。`d3d12probe` 的用法错误退出码是 2，按命令模板拼参数时不会遇到；遇到时按这一条记 `crash`。
5. 其余：`noline`，`reason` 写输出的最后一个非空行。

- 结果文件的 `frames`、`first_bad`、`md5` 三列取结果行的哪几个字段，由命令模板表的同名列给出：扫描方式是 `decode=` 与 `output=` 两个值按 `/` 拼（形如 `48/48`），另两列写 `-`（扫描不比参照）；解码方式与 `d3d11`、`d3d12` 方式按原样写 `CONF` 行的 `frames`、`first_bad`、`md5`，探针对某一项没有值时写的就是 `-`。
- 段名一律由码流文件名计算，与清单的 `name` 列无关：VP9 的 `name` 带扩展名，HEVC 有一段的码流文件叫 `str.bin`。
- `reason` 逐字取 `reason=` 之后的原文，可含空格、逗号与等号。

### `results.tsv` 的列

在 `-WorkDir` 下，UTF-8 无 BOM、制表符分隔、首行列名，每段追加一行。

| 列 | 内容 |
|---|---|
| `suite` | 套件名，取清单 |
| `name` | 段名，取清单的 `name` 列 |
| `mode` | 方式名：`scan`、`decode` 或 `d3d11` |
| `result` | 结论，取自结果行或由脚本判定 |
| `frames` | 解码方式按原样写 `CONF` 的 `frames`；扫描方式写 `decode/output`；判为 `missing`、`timeout`、`crash`、`noline` 时为 `-` |
| `first_bad` | 解码方式按原样写 `CONF` 的 `first_bad`，其余为 `-` |
| `md5` | 解码方式按原样写 `CONF` 的 `md5`，其余为 `-` |
| `seconds` | 这一段的用时，三位小数；`missing` 记 `0.000` |
| `exit` | 进程的退出码，有符号十进制（崩溃是 `-1073741819` 一类）；`missing`（没有起进程）与 `timeout`（杀掉进程树，退出码不是探针给的）记 `-` |
| `reason` | 原因，最后一列：结果行 `reason=` 之后的原文，或脚本写的原因 |

- `reason` 放最后一列、原文里的制表符换成空格，因此不用转义，逗号与等号不影响解析。
- `(suite, name, mode)` 是续跑的键：同一段在电脑上扫描过、在开发板上还要解码，两者各有一行。
- 文件头只在新建时写一次；每段先写日志、再追加结果。

### 末行与退出码

| 情形 | 末行 | 退出码 |
|---|---|---|
| 运行结束 | `RUN-VCONF: DONE mode=<方式> ran=<n> skipped=<n> total=<n> pass=<n> fail=<n> unsupported=<n> parser=<n> other=<n>` | 0 |
| `-DryRun` | `RUN-VCONF: DRYRUN mode=<方式> total=<n> skipped=<n> (no process started, no results written)` | 0 |
| 清单、程序或参数出错 | `RUN-VCONF: FAIL (<原因>)` | 1 |

- `ran` 是本次写进结果文件的段数（含 `missing`），`skipped` 是已有结果而跳过的段数，`total` 是清单按 `-Suite`、`-Filter` 过滤之后的段数。
- `pass` 含扫描的 `ok`；`other` 是其余各结论之和（`decoded`、`error`、`timeout`、`crash`、`noline`、`missing`）。各结论的计数只算本次运行的段，整份结果文件的计数由比对脚本给。
- 每段运行结束在屏幕上写一行进度：`[<序号>/<总数>] <suite>/<name> <result> <seconds>s`，序号是这一段在选出的清单里的位置。
- 各段的结论不影响退出码：运行与判定分开，判定交给比对脚本。
- `FAIL` 一律写出对象与取值：清单的文件与行号、缺少的字段、`-Exe` 的路径、无法追加结果的文件与原因。

### 日志

- 一段一个文件：`<WorkDir>\logs\<suite>\<name>.txt`，内容是这一段进程的全部输出（标准输出在前，标准错误在后）。
- `missing` 的段没有日志，也没有进程。
- 日志是判读的依据：结果行的原文、崩溃时的最后几行、超时时打印到一半的内容都在这里，结果文件只留结论与原因。

## 预期清单与比对

`compare-vconf.ps1`（`tools\vconf\`）把结果文件对照入库的预期清单 `vconf-expect.txt` 与上一轮的结果归类，写一份报告。它只读结果文件与清单，不认识 `suite.tsv`、上游套件定义与 `vdecprobe`：运行与判定分开，运行脚本只把每段的结论写下来。参数与行形见表，取法与理由见[设计](design.md)的「运行脚本与预期清单」一节。

### `vconf-expect.txt` 的行形

入库的数据文件，与脚本同目录，一段一行：

| 项 | 内容 |
|---|---|
| 段名 | `<suite>/<name>`，两段与 `suite.tsv` 的 `suite`、`name` 两列相同；`name` 按原样写（VP9 的带扩展名） |
| 分隔 | 段名与结论之间是制表符或空格，多个空格也可以 |
| 结论 | `unsupported`、`parser`、`fail`、`error`、`timeout`、`crash` 之一 |
| 注释 | `#` 起到行尾是注释，写原因的摘要，或给同一原因的一组段写一行小标题 |
| 行尾 | LF 与 CRLF 都读；空行忽略 |

```
# H.264 的 SP 片：2 段，片头解析记 slice_type=3，按 unsupported 记
JVT-AVC_V1/SP1_BT_A	unsupported	# slice_type=3 at decode index 0 (parser code 4)
JVT-AVC_V1/sp2_bt_b	unsupported	# slice_type=3 at decode index 0 (parser code 4)
# HEVC 的参考集推导：3 段，本帧要用的图在模拟的 DPB 里找不到
JCT-VC-HEVC_V1/NUT_A_ericsson_5	parser	# frame 3: reference set failed at RefPicSetStCurrBefore=10
JCT-VC-HEVC_V1/SLPPLP_A_VIDYO_2	parser	# frame 3: reference set failed at RefPicSetStCurrBefore=2
JCT-VC-HEVC_V1/VPSID_A_VIDYO_2	parser	# frame 3: reference set failed at RefPicSetStCurrBefore=2
```

- 只登记不通过的段，通过的不写：清单记的是「本项目知道这些段不通过、原因是这些」，不是结果文件的副本。
- 结论词只有上面六种。`pass` 与 `ok` 是运行脚本的结论词，`decoded` 表示没有给参照，三者都不是清单里的词，写了是清单的错。
- 同一段只能有一行：两行时判读不知道该信哪一行，按行形错处理。
- 一段在两种方式下各有一行结果时，清单只写一行、两种方式共用；哪几种结论在哪一种方式下比，见下面的「归类表」。
- 清单由电脑上的扫描结果生成，`unsupported` 与 `parser` 两种结论电脑与开发板相同，因此首版不等开发板；开发板上才有的 `fail` 按读数补。

### 参数

| 参数 | 必给 | 说明 |
|---|---|---|
| `-Results` | 是 | 结果文件，十列，见「运行脚本」一节的「`results.tsv` 的列」 |
| `-Expect` | 否 | 预期清单，缺省是脚本同目录的 `vconf-expect.txt`。文件不在时报错，不当成空清单 |
| `-Previous` | 否 | 上一轮的结果文件，用来判回退。按（`suite`、`name`）配对，不看方式 |
| `-Report` | 否 | 把同一份报告另存一份到这个文件；目录不存在时建 |
| `-ShowKnown` | 否 | 逐段列出 `known` 一类；不给时只报个数 |

- 路径按当前目录解析，报告与错误消息里写完整路径。
- `-Expect` 缺省指向脚本同目录：脚本拷到开发板上时，清单跟它放同一个目录（`C:\rock5t\vconf\`），不必每次给 `-Expect`。
- `-Previous` 可以给电脑上的扫描结果：上一轮扫描的 `ok` 也算「这一段的上一轮通过」，因此开发板上第一次解码运行时就能认出「扫描通过、解码不通过」的段。

### 归类表

每行结果按次序判一次，先中先得。表的次序是判定的次序：

| 次序 | 本次（`mode`、`result`） | 清单里这一段 | `-Previous` 里这一段 | 归类 |
|---|---|---|---|---|
| 1 | 通过：`decode` 的 `pass`、`scan` 的 `ok` | 有 | — | `stale`：清单过期，这一行可以删掉 |
| 1 | 通过 | 没有 | — | 通过：只计数，报告里不列段 |
| 2 | `decoded`（两项参照都没有给） | — | — | `noref`：只列出，不算失败 |
| 3 | 不通过 | 有，结论相同 | — | `known`：本项目已知 |
| 4 | 不通过 | 有，结论不同 | — | `changed`：清单里的结论要改 |
| 5 | 不通过 | 没有 | 通过 | `regress`：两次运行之间的改动引入 |
| 6 | 不通过 | 没有 | 没有或不通过 | `unique`：本项目独有，要人判读 |
| — | 清单有、结果里一段都没有 | — | — | `notrun`：这一次没有运行，只列出 |

- 「通过」是 `pass` 与 `ok` 两种：解码方式的 `pass`、扫描方式的 `ok`。其余结论都算不通过（`decoded` 走第 2 行，不算不通过）。
- 一个 `(suite, name, mode)` 一行结果，各算一次：同一段扫描过、又解码过时，两行各有一条归类；清单的键不带方式，因此两行查的是同一条登记。
- 扫描方式的另一条：清单登记为 `fail`、`timeout`、`crash` 的段在扫描方式下当作「清单里没有登记」。扫描不解码，这三种结论在扫描里产生不了，因此扫描里通过不记 `stale`，不通过时按第 5、6 行归 `regress` 或 `unique`。`unsupported` 与 `parser` 两种方式都比。
- `mode` 列的 `scan` 不分大小写。

### 报告的形状

```
compare: results=<结果文件的完整路径>
compare: expect=<预期清单的完整路径>
compare: previous=<上一轮结果文件的完整路径>            （给了 -Previous 时才有这一行）
compare: rows=<结果文件的数据行数> expect=<清单登记的段数> previous=<上一轮的数据行数>
regress: <个数>
  <suite>/<name> <mode> <本次结论> [expected <清单的结论>] <原因>
unique: <个数>
  …
changed: <个数>
  …
known: <个数>
  …（只在给 -ShowKnown 时逐段列）
stale: <个数>
  …
noref: <个数>
  …
notrun: <个数>
  …
summary: pass=<n> known=<n> stale=<n> noref=<n> notrun=<n> regress=<n> unique=<n> changed=<n>
COMPARE-VCONF: OK (no unexpected results)
```

- 七类的次序固定：先看会造成失败的三类（`regress`、`unique`、`changed`），再看清单要维护的三类（`known`、`stale`、`noref`）与没有运行的 `notrun`。每类先一行 `<类名>: <个数>`，个数在前，一眼看出有没有意外结果。
- 逐段的行以两个空格缩进，依次是段名、方式、本次结论；清单里有这一段时加 `[expected <清单的结论>]`（`known`、`changed`、`stale`、`notrun` 四种有这一项）；最后是结果文件 `reason` 列的原文，原文是 `-`（探针没有给原因）时不写。
- 通过的结果不列段：全组 904 段里通过的是多数，逐段列出会把报告冲淡；个数见 `summary` 行。
- `notrun` 的段没有结果行，方式写 `-`、本次结论写 `notrun`，原因写 `no result row`。
- `summary` 是倒数第二行，各类的个数都在这一行，便于存档与核对；`stale` 提示清单要删行，`notrun` 提示这一次没有运行到它。
- 同一份结果文件与清单反复运行时报告相同：脚本只读，不写结果文件与清单。
- `-Report` 另存的那份与屏幕输出相同（同一段文本，CRLF 换行）。

### 末行与退出码

| 情形 | 末行 | 退出码 |
|---|---|---|
| 没有 `regress`、`unique`、`changed` | `COMPARE-VCONF: OK (no unexpected results)` | 0 |
| 有 | `COMPARE-VCONF: FAIL (<n> unexpected: regress=<n> unique=<n> changed=<n>)` | 2 |
| 输入读不进或行形不对 | `COMPARE-VCONF: FAIL (<原因>)` | 1 |

- `<n>` 是 `regress`、`unique`、`changed` 三类之和。
- `stale`、`noref`、`notrun` 不影响退出码：清单过期要人删行，`noref` 是参照没给，`notrun` 是这一次没有运行，三者都不是「结果比预期差」。
- 输入错与「有意外结果」用不同的退出码：调用脚本的一方不必解析末行就能分开「判读有问题」与「结果有问题」。
- `FAIL` 一律写出对象与取值：清单的文件与行号、结论词与段名、结果文件的文件与行号、字段个数与应有的个数、缺的列名。清单不在时报出路径，不当作空清单：空清单会把每一个不通过的段都算成本项目独有，判读时看不出是清单没找到。
