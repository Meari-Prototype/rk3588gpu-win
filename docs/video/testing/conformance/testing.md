# 一致性码流测试的测试

本文件写一致性码流公共层的单元测试：用例的输入、期望值与含义，构建与运行方法，以及本机 JVT 全组 205 段 H.264 与另外三种格式共 195 段的扫描读数（合计 400 段）。

- 文档号：`VID-TEST-CONF`。

## 单元测试

用例在 `mesa/tests/vdecprobe/vdecprobe_test_conf.c`、`vdecprobe_test_confseq.c`、`vdecprobe_test_confbuild.c`（共用头 `vdecprobe_test_conf_priv.h`，由骨架 `vdecprobe_test.c` 依次调用）的 `conf-*` 一组，随探针的单测程序一起编、一起运行。期望值按「逐帧 MD5 的口径」与「三种布局的字节排法」（[reference.md](reference.md)）把样本拼成 I420 的字节串后按 RFC 1321 算得，可用同一份字节在任何 MD5 工具上复核。

| 用例 | 输入 | 期望 |
|---|---|---|
| `conf-md5-nv12` | 4×2 的 NV12：亮度 `00 01 02 03 04 05 06 07`（行距 4），色度 `80 10 81 11`（U0 V0 U1 V1） | `728ff8baa06524009c96451a2b225637`；与把 NV12 原样算的 `192b6e6617952855a88f93763a308cc6` 不同 |
| `conf-md5-p010` | 4×2 的 P010：亮度样本 0、1、2、3、512、1023、64、940 左移 6 位、16 位小端，色度 U 512、V 960、U 64、V 448 | `2b01a346aeed5bd9b6c0376fb208fd11`；与不右移算的 `70fa75ae30ad9088911ba67f7fc24ad7` 不同 |
| `conf-md5-rk10` | 同样的样值按 RK 紧凑 10 位排：亮度第 0 行 `00 04 20 c0 00`、第 1 行 `00 fe 0f 04 eb`，色度一行 `00 02 0f 04 70`，行距 5 | 与 P010 同一个 `2b01a346aeed5bd9b6c0376fb208fd11` |
| `conf-md5-rk10-board` | 开发板实测：`vp9-conf-10bit-yuv420` 关键帧输出面亮度第 0 行与色度第 0 行的前 32 字节，拼成 24×2 的一帧（亮度两行相同、行距 32） | `69a58f69df9938720768e34a850201b3` |
| `conf-av1-md5` | 合成两块 AV1 后处理器输出的表面：8 位取 `conf-md5-nv12` 的 4×2 字节（行距 4、色度在第 8 字节），10 位取 `conf-md5-p010` 的 4×2 字节（行距 8、色度在第 16 字节） | AV1 组的表面摘要（`Vpda1OutputMd5` 的正文）与公共层的帧哈希逐字节相同，分别为 `728ff8baa06524009c96451a2b225637` 与 `2b01a346aeed5bd9b6c0376fb208fd11` |
| `conf-vp9-rk10-md5` | `conf-md5-rk10-board` 的同一块表面（开发板实测的亮度两行与色度一行），用 VP9 组的 `Vpp9Sample10` 逐行取样本、排成 P010 的 16 位样值 | `69a58f69df9938720768e34a850201b3`；与直接按 RK 紧凑 10 位算的相同 |
| `conf-md5-odd-size` | 3×3 的 NV12：亮度 10～18（行距 4，每行第 4 字节填 `EE`），色度 2 行、行距 4，第 0 行 `100 200 101 201`、第 1 行 `102 202 103 203`（十进制，U、V 交错） | `cc4e132c1af46c286dd1e6421796e118`；`EE` 与色度之后的字节不进 MD5 |
| `conf-md5-stream` | 把 `conf-md5-nv12` 的帧送两遍 | 整段 `5cedc2c9a2db2746c56e5a25bbd75673`；两遍的逐帧摘要相同 |
| `conf-verdict-order` | 期望表 [A、B、C]，送入 [A、C、B]（三个摘要取上面三个不同值） | 输出帧数 3、期望帧数 3，第一张错帧 1，线索是这张帧的摘要在期望表里的第 2 项，判不符 |
| `conf-verdict-count` | 期望表 [A、B、C]，送入 [A、B] | 帧数 2/3，判不符，第一张错帧为空 |
| `conf-verdict-whole` | 送入 `conf-md5-nv12` 的帧两遍，整段期望取对的摘要、改掉末一位的摘要，以及一项参照都没有 | 前两者各判相符与不符；都没有时结论为「没有参照」 |
| `conf-hex` | `CD7E815EB47E8138FEC2185D4DE84304`、31 位的同类串、第 5 位换成 `g` 的同类串 | 第一条读出并写成小写；后两条各报长度错与字符错，字符错的偏移为 4 |
| `conf-md5-lines` | libvpx 的 `69f9028d52f95d2e7f986c57b19fc018  vp90-2-02-size-66x66-66x66-0001.i420` 与 libaom 的 `0fb188f9f479022efebd0099578906b6  av1-1-b8-01-size-66x66.ivf-66x66-0001.i420` 两行 | 读出 2 条，摘要与行首相同；容量给 1 时报容量不足 |
| `conf-sniff` | `44 4B 49 46…`、`1A 45 DF A3…`、`00 00 00 01 67…`、`00 00 01 40…`、`FF D8 FF DB 00 00 01 43…`、`12 34 56 78…` | 依次 IVF、WebM、Annex B、Annex B、JPEG、不是这四种；JPEG 那一份的量化表里有 `00 00 01`，仍按 SOI 认 JPEG（不当成 Annex B）；另核段名取文件名去扩展名 |
| `conf-ivf-fourcc` | 32 字节文件头（fourcc `VP90`、宽高 64、帧数 1）加 12 字节帧头与 1 字节载荷 | 按 `VP90` 读出一帧；`VpaIvfParseFrames` 以 `AV01` 读它时报 fourcc 不符，字段名与取值是原来的 |
| `conf-webm` | 测试里手拼的最小 WebM：EBML 头、Segment、Tracks 一条 `V_VP9`（轨道号 1、类型 1）、Cluster 带两个 SimpleBlock（块内时间戳 0 与 33，载荷 3 与 2 字节），簇里没有 `Timecode` 元素 | 拆出 2 帧，轨道号、字节、时间戳与拼入的相同（簇时间戳按 0 计）；把第二个块的标志改成带 lacing 时拆包失败、回 0 |
| `conf-list-90` | 开发板实测的 `CVPA1_TOSHIBA_B.md5` 90 行原样嵌入（352×288、场编码，这一段在开发板上报 `more lines than the table holds`） | 数出 90 行；按行数分配后读出 90 项，第 1 项与第 90 项的摘要与文件第 1、90 行相同；同一份清单给 64 项的表时回 `VDC_ERR_CAPACITY` |
| `conf-list-400` | 400 行合成清单，摘要取帧号的十六进制补零到 32 位（`frame-0000.i420` 到 `frame-0399.i420`） | 数出 400 行，读出 400 项；首项 32 个 0，末项为 `0000000000000000000000000000018f` |
| `conf-list-bad` | 三行，第二行是 `xyz` | `VDC_ERR_TEXT`，条数 0，不留表 |
| `webm-frames-many` | 测试里拼的 100 帧 WebM（941 字节：一条 `V_VP9` 轨道，一个 Cluster 带 100 个 SimpleBlock，文件里的时间戳自 99 递减到 0，载荷首字节是拼入时的帧号） | 拆出 100 帧；按时间戳排好后第 1 帧的时间戳 0、载荷首字节 99，第 100 帧的时间戳 99、载荷首字节 0；释放后块表与帧表的计数都为 0 |
| `conf-webm-cluster-order` | 测试里拼的两个簇的 WebM（135 字节）：第 1 个簇的 `Timecode` 0、两个 SimpleBlock 的块内时间戳 0 与 33；第 2 个簇的 `Timecode` 100、两个块 0 与 33；四个块的载荷分别是 3、2、3、2 字节的重复值 `11`、`22`、`33`、`44` | 拆出 4 帧，次序与文件里的块次序相同；`Timecode` 依次 0、33、100、133（簇时间戳加块内时间戳），载荷依次 `11`、`22`、`33`、`44`。只按块内时间戳排会得到 0、0、33、33 |
| `conf-webm-cluster-after-block` | 同上，但簇里先写 SimpleBlock（块内时间戳 33）、后写 `Timecode` 100 | 拆包失败、回 0，帧数 0；程序另写一行 `conf-webm-cluster-after-block: webm demux failed: cluster timecode after a block at offset 68` |
| `conf-webm-cluster-range` | 拆两次：一个簇的 `Timecode` `0x7FFFFFFE`、块内时间戳 1；另一个簇的 `Timecode` `0x7FFFFFFF`、块内时间戳 1 | 前者拆出 1 帧、`Timecode` `0x7FFFFFFF`；后者拆包失败、回 0，另写一行 `conf-webm-cluster-range: webm demux failed: cluster timecode 2147483647 + block 1 out of range` |
| `conf-webm-cluster-blockgroup` | 一个簇（`Timecode` 50），里面一个 BlockGroup 包一个 Block（块内时间戳 3） | 拆出 1 帧，`Timecode` 53 |
| `conf-webm-cluster-file` | 真实输入：`libvpx-vp9-full` 的 `vp90-2-14-resize-fp-tiles-16-1.webm` 整份读进来（6 个簇，簇时间戳 0、100、200、300、400、500，每簇 3 块） | 18 帧；前 6 帧的字节数 15509、3004、11029、2441、141、294，`Timecode` 0、33、66、100、133、166；同一份文件经 `VcfBuildVp9` 建段 18 帧，第 0 帧是 4096×2304 的关键帧、第 3 帧是 432×240 的关键帧 |
| `conf-webm-cluster-superframe` | 真实输入：`vp90-2-14-resize-10frames-fp-tiles-2-1.webm`（3 个簇，簇时间戳 0、333、667，每簇 10 块） | 拆出 30 帧（块的数目），`Timecode` 的第 0 项与第 29 项是 0 与 967；经 `VcfBuildVp9` 拆超帧之后 32 帧、输出 30 帧 |
| `conf-legacy-yuv-identical` | 32×32 的一帧，参照全 100，输出与它逐位相同（`VclCompare`） | 逐位相同 1 帧、偏差大于 2 的样本 0、最大偏差 0、超差块 0 |
| `conf-legacy-yuv-one-sample` | 同上，亮度第 0 个样本改成 103 | 逐位相同 0、偏差大于 2 的样本 1、最大偏差 3；块和差 3 在容差之内，超差块 0 |
| `conf-legacy-yuv-luma2` | 亮度第 (0,0) 块 256 个样本各 +2 | 违例 0、最大偏差 2；块和差 512 等于容差 512，超差块 0 |
| `conf-legacy-yuv-luma3` | 同一块 256 个样本各 +3 | 违例 256、最大偏差 3；块和差 768 超出容差，超差块 1 |
| `conf-legacy-yuv-checker` | 同一块 +3 与 -3 相间（`(x + y) % 2`） | 违例 256、最大偏差 3；块和差 0，超差块 0（逐样本判据会判不符，块和判据不判） |
| `conf-legacy-yuv-cb2` | Cb 第 (0,0) 块 64 个样本各 +2 | 违例 0、最大偏差 2；块和差 128 等于容差，超差块 0 |
| `conf-legacy-yuv-cb3` | 同一块 64 个样本各 +3 | 违例 64、最大偏差 3；块和差 192 超出容差，超差块 1 |
| `conf-legacy-yuv-ref-length` | 写到临时目录的 32×32 参照：比三帧多 1 字节（4609 对 1536） | `VclRefOpen` 回 0，原因含文件长度 4609 与帧字节数 1536 |
| `conf-legacy-yuv-ref-frames` | 正好三帧（4608 字节，全 100） | 帧数 3、帧字节数 1536、块数等于 `VlmBlockCount`（32×32 为 12）；第 2 帧读得进来、视图首样本 100；第 3 帧（从 0 计）拒绝，原因含 `holds 3 frame(s)` |
| `conf-legacy-yuv-count-more` | 输出 4 帧、参照 3 帧（`VclFrameCountVerdict`，参照路径 `tcela-6.yuv`），此前没有超差帧 | 回 `VCF_FAIL`；`first_bad` 取较短一侧的 3；原因含 `the output has 4 frame(s)` 与 `tcela-6.yuv holds 3 frame(s)` |
| `conf-legacy-yuv-count-fewer` | 输出 3 帧、参照 4 帧 | 回 `VCF_FAIL`；`first_bad` 仍是较短一侧的 3；原因含 `the output has 3 frame(s)` 与 `holds 4 frame(s)` |
| `conf-legacy-yuv-count-firstbad` | 输出 5 帧、参照 4 帧，逐帧比较已定下第一张超差帧是输出序号 1 | 回 `VCF_FAIL`；`first_bad` 保留 1，不换成帧数 |
| `conf-legacy-yuv-count-firstbad0` | 同上，已定下的是输出序号 0 | 回 `VCF_FAIL`；`first_bad` 保留 0（0 是有效序号，不是「没有」） |
| `conf-legacy-yuv-count-equal` | 输出 4 帧、参照 4 帧 | 回 `VCF_PASS`、原因不写（帧数这一条不判，结论由逐帧的块和给）；`first_bad` 原样回写 |
| `conf-mpeg2-file-tcela-6` | 真实输入：`iso-13818-4-video` 的 `tcela/tcela-6-slices/tcela-6.bits` | 4 张图 4 帧、`mpeg1` 为 0（有序列扩展）、1 个子段、720×480、类型 I P B B；首场图像号按解码帧号 0 1 2 3，输出次序按解码帧号 0 3 1 2（按输出次序读是第 0、2、3、1 个解码帧） |
| `conf-mpeg2-file-mpeg1` | 真实输入：`mei/MEI.stream16v2/MEI.stream16v2`（首个序列头之后没有序列扩展） | 4 张图、`mpeg1` 为 1、352×240；首场图像号按解码帧号 0 1 2 3，输出次序按解码帧号 0 3 1 2 |
| `conf-mpeg2-file-sony-ct3` | 真实输入：`sony/sony-ct3/sony-ct3.bs`（三对场图像加四张帧图像） | 10 张图 7 帧；第 0 张不是帧图、第 1 张是场对的第二场、第 2 张是帧图；首场图像号按解码帧号 0 2 3 4 6 8 9，输出次序按解码帧号 0 1 3 2 6 4 5（按输出次序读是第 0、1、3、2、5、6、4 个解码帧，首场图号 0 2 4 3 8 9 6） |
| `conf-mpeg2-file-tcela-8` | 真实输入：`tcela/tcela-8-fp-dp/tcela-8.bits`（全是场图像） | 8 张图 4 帧；首场图像号按解码帧号 0 2 4 6，输出次序按解码帧号 0 1 2 3（与解码次序相同） |
| `conf-mpeg2-file-d-picture` | 真实输入：`tcela/tcela-18-d-pict/tcela-18.bits`（31 张 D 图像） | `VclM2Build` 回 `VCF_UNSUPPORTED`，原因含 `picture_coding_type=4` |
| `conf-mpeg2-file-subsegments` | 真实输入：`mei/mei.2conftest.4f/mei_2stream.4f`（704×480）与 `tcela-6.bits`（720×480）首尾拼接 | 2 个子段、8 张图 8 帧；第 2 个子段从第 4 张图起，两个子段各 4 帧，宽度 704 与 720 |
| `conf-mpeg4-file-i-and-b` | 真实输入：`iso-14496-4-video` 的 `a1ge12_asp_L1.bits`（11 个 I、90 个 B，没有 P） | 101 个 VOP 101 帧、1 个子段、352×288；前 12 个 VOP 按解码次序是 I I B B B B B B B B B I；输出次序（解码序号）0 2 3 4 5 6 7 8 9 10 1 12 |
| `conf-mpeg4-file-ipb` | 真实输入：同目录的 `vcon_a1ge_13_asp_l1.bits`（I、P、B 与四分之一像素） | 100 个 VOP 100 帧、`quarter_sample` 1、`interlaced` 0；前 12 个输出帧的解码序号 0 2 3 1 5 6 4 8 9 7 11 12 |
| `conf-mpeg4-file-interlaced` | 真实输入：同目录的 `vcon_ge_1_asp_l4.bits`（隔行） | `interlaced` 1、41 个 VOP 41 帧、1920×1088 |
| `conf-mpeg4-file-two-vols` | 真实输入：`c046298…/nok_720p.cmp`（两个 VOL，尺寸相同） | 1 个子段、60 个 VOP 60 帧、1280×720 |
| `conf-mpeg4-file-gmc` | 真实输入：`C051232…/advanced_simple/vcon-asp5L0.bits`（GMC 与 S-VOP） | `VclM4Build` 回 `VCF_UNSUPPORTED`，原因含 `sprite_enable=2` |
| `conf-mpeg4-file-data-partitioned` | 真实输入：`A6-GE19/ti_vga.cmp`（数据分割） | `VclM4Build` 回 `VCF_UNSUPPORTED`，原因含 `data_partitioned=1` |
| `conf-mpeg4-file-nvop` | `vcon_a1ge_13_asp_l1.bits` 的第 1 个 P-VOP 头把 `vop_coded` 那一位改成 0（位号取 `VLM4_VOP.CodedBit`）、截到该字节，接在第 0 个 VOP 之后 | 2 个 VOP、1 帧输出；不编码的 VOP 计 1 个，它的 `Coded` 为 0、不占输出序号 |
| `conf-mpeg4-file-subsegments` | 真实输入：`vcon_a1ge_13_asp_l1.bits`（352×288）与 `vcon_a1ge_13_asp_l3.bits`（720×576）首尾拼接 | 2 个子段、200 个 VOP 200 帧；第 2 个子段从第 100 个 VOP 起，两个子段各 100 个 VOP，显示 352×288 与 720×576 |
| `conf-vp8-file-001` | 真实输入：`vp8-test-vectors/vp80-00-comprehensive-001.ivf` | 29 帧、29 个输出、1 个子段、176×144；第 0 帧是关键帧且要显示 |
| `conf-vp8-file-018` | 真实输入：同目录的 `vp80-00-comprehensive-018.ivf`（第 0 帧是关键帧、`show_frame` 为 0） | 29 帧、28 个输出；第 0 帧是关键帧但不显示，第 1 帧显示 |
| `conf-vp8-file-006` | 真实输入：同目录的 `vp80-00-comprehensive-006.ivf`（奇数尺寸） | 48 帧、48 个输出、175×143（文件头与关键帧头同一对取值） |
| `conf-vp8-file-list` | 真实输入：同目录的 `vp80-00-comprehensive-001.ivf.md5`（套件的行形是「摘要 + 两个空格 + 帧文件名」） | 读出 29 行，第 0 行摘要 `83c78b5db579710f61f9354d5c51e8c8`（文件第一行的前 32 个字符） |
| `conf-vp8-file-fourcc` | 真实输入：`libvpx-vp9-full/vp90-2-09-subpixel-00.ivf` 交给 `-vp8` 的建段 | `VcfBuild` 回 `VCF_ERROR`，原因含 `VP90` 与 `VP80`（按坏 fourcc 拒绝，不猜容器里是什么） |
| `conf-vp8-file-subsegments` | 真实输入：`vp80-00-comprehensive-001.ivf`（176×144、29 帧）与 `vp80-00-comprehensive-008.ivf`（1432×888、2 帧）的帧表首尾拼成一份 IVF | 2 个子段、31 帧；第 2 个子段从第 29 帧起、2 帧、1432×888，段宽取拼好的文件头（176） |
| `conf-jpeg-file-422` | 真实输入：`jpeg-testimages/fate-jpg/ticket267.jpg`（4:2:2、重启间隔 10） | 建段回 `VCF_PASS`：SOF 0xC0、8 位、1280×720、3 个分量、分量 0 为 2×1、1 个扫描；段 1280×720、编码尺寸 1280×720、1 帧 1 个输出 1 个子段、`codec` 是 `jpeg` |
| `conf-jpeg-file-parse` | 同一份文件，用解码一侧的 `VpjParse` 再读一遍 | 重启间隔 10、采样 4:2:2、3 个分量、1280×720、1 个扫描（帧头概览不带重启间隔，两条不同的读法给同一段） |
| `conf-jpeg-file-444` | 真实输入：`chromium-jpeg-testimages/ycbcr-444.jpg`（三个分量都不降采样、99×99） | 建段回 `VCF_PASS`：99×99，编码尺寸 112×112，分量 0 与分量 1 都是 1×1 |
| `conf-jpeg-file-components-4` | 真实输入：`itu-t83-jpeg/extracted/A1.JPG`（T.83 的 `A1`，四个分量） | 建段回 `VCF_UNSUPPORTED`，原因含 `num_components = 4` |
| `conf-jpeg-file-components-255` | 真实输入：`itu-t83-jpeg/extracted/B2.JPG`（T.83 的 `B2`，255 个分量、255 个扫描） | 回 `VCF_UNSUPPORTED`，原因含 `num_components = 255`（分量数先于扫描数判，与库的次序相同） |
| `conf-jpeg-file-tables` | 真实输入：`itu-t83-jpeg/extracted/B1.JPG`（只含表的简略格式） | 回 `VCF_UNSUPPORTED`，原因 `no frame header (tables-only abbreviated format)`；没有 SOF 也没有 SOS、扫描数 0 |
| `conf-jpeg-file-size` | 真实输入：`jpeg-restart-420/jpeg-js/black-6000x6000.jpg` | 回 `VCF_UNSUPPORTED`，原因含 `width = 6000`（宽或高在 16～4096 之外） |
| `conf-jpeg-file-bit-depth` | 真实输入：`jpeg-testimages/fate-jpg/12bpp.jpg`（SOF1、12 位） | 回 `VCF_UNSUPPORTED`，原因含 `bit_depth = 12`（位深先于 SOF 标记判） |
| `conf-jpeg-file-sof` | 真实输入：`jpeg-testimages/libjpeg-turbo/testimgari.jpg`（SOF9，算术编码） | 回 `VCF_UNSUPPORTED`，原因含 `sof marker = FF C9` |
| `conf-jpeg-file-container` | 真实输入：`itu-t83-jpeg/extracted/A1.JPG` 交给 `-mpeg2` 的建段 | 回 `VCF_ERROR`，原因含 `JPEG` 与 `mpeg2`（容器与格式组不符，不猜文件里是什么） |
| `conf-jpeg-file-build` | 真实输入：`jpeg-testimages/libjpeg-turbo/testorig.jpg` | 建段回 `VCF_PASS`：段名 `testorig`、位深 8、227×149、编码尺寸 240×160、段字节数等于文件长度、段里没有逐帧 CRC（`HasCrc` 0） |

## 分帧与输出次序的单元测试

九个次序用例的期望取自参照实现（H.265 附录 C.5.2 的独立实现，输入是解码序的图像表），用例只输入合成序列、不造码流；分帧的两个用例用内置向量的真实字节；撞出与表面占用的用例输入重排序列，两个裁剪的用例读生成器内置段与内置向量的 SPS。

| 用例 | 输入 | 期望 |
|---|---|---|
| `conf-order-hevc-reorder2` | 重排 2、DPB 上限 16；解码序 `a:0` IDR、`b:8`、`c:4`、`d:2`、`e:6`、`f:16`、`g:12`、`h:10`、`i:14` | 输出 `a、d、c、e、b、h、g、i、f` |
| `conf-order-hevc-noprior1` | 重排 1；`a:0` IDR、`b:4`、`c:2`、`d:0` IDR（`no_output_of_prior_pics_flag` 1）、`e:2` | 输出 `a、c、d、e`，`b` 丢弃 |
| `conf-order-hevc-noprior0` | 同上，`d` 的标志为 0 | 输出 `a、c、b、d、e` |
| `conf-order-hevc-rasl-first` | 重排 2；`a:8` CRA（码流第一张）、`b:6` RASL、`c:7` RASL、`d:12` | 输出 `a、d`；`b`、`c` 回「跳过」 |
| `conf-order-hevc-rasl-mid` | 重排 2；`a:0` IDR、`b:8` CRA、`c:6` RASL、`d:12` | 输出 `a、c、b、d` |
| `conf-order-hevc-rasl-eos` | 重排 2；`a:0` IDR、`b:4`、EOS、`c:8` CRA、`d:6` RASL、`e:12` | 输出 `c、e`：`a`、`b` 按 C.5.2.2 清空不输出，`d` 跳过 |
| `conf-order-hevc-outflag0` | 重排 0；`a:0` IDR、`b:1`（`pic_output_flag` 0）、`c:2` | 输出 `a、c` |
| `conf-order-hevc-latency0` | 重排 3、`sps_max_latency_increase_plus1` 0；`a:0` IDR、`b:4`、`c:1`、`d:2`、`e:3` | 输出 `a、c、d、e、b`；按步撞出为 `a` 后无、`b` 后无、`c` 后无、`d` 后 [a]、`e` 后 [c]、末尾 [d、e、b] |
| `conf-order-hevc-latency1` | 同上，`sps_max_latency_increase_plus1` 1（`SpsMaxLatencyPictures` 3） | 最终次序相同；按步撞出为 `d` 后 [a]、`e` 后 [c、d、e、b]、末尾无 |
| `hevc-poc-ex` | 五组输入（NAL 类型、`TemporalId`、`slice_pic_order_cnt_lsb`、`NoRaslOutputFlag`）：`POC_A_Bossen_3` 的五张；`NUT_A_ericsson_5` 第 19～25 张（`prevTid0Pic` 先置为第 14 张 CRA 的 POC 180）；CRA 紧跟 EOS；CRA 不在段首、不紧跟 EOS；一张 IDR 之后两张 `TRAIL_N` 再一张 `TRAIL_R`（SLNR 不更新 `prevTid0Pic`） | `HphePocDeriveEx` 与 `HphePocUpdateEx` 依次给 0、−7、8、16、1；220、200、190、210、54、34、44；4；260；0、120、−56。同一输入下 `HphePocDerive` 与 `HphePocUpdate`（不许变）给 0、−7、−8、0、1；220、200、190、210、310、290、300；260；260；0、120、200 |
| `hevc-poc-ex-stream-poc-a` | 真实输入：`ext-src` 的 `jctvc-conformance\extracted\POC_A_Bossen_3\POC_A_Bossen_3.bin` 整份经 `VcfBuildHevc` 建段 | 5 张图像的 POC 依次 0、−7、8、16、1；`NoRaslOutputFlag` 只有第 0 张（IDR）为 1；输出 5 张 |
| `hevc-poc-ex-stream-nut-a` | 真实输入：`NUT_A_ericsson_5.bit`（36 张、16 种 VCL NAL 类型） | POC 依次 0、10、…、130、180、140、160、150、170、220、200、190、210、54、34、44、24、14、144、124、134、154、234、244、0、−120（`hevc_poc.py` 的 `spec_poc` 列）；`NoRaslOutputFlag` 在第 0、19、23、28、32、34 张为 1；第 26、27 张是跳过的 RASL；输出 34 张 |
| `hevc-poc-ex-size` | — | `sizeof (HPHE_SLICE)` 1136、`sizeof (HPHE_POC_STATE)` 8（x64、/MT、/W4） |
| `hevc-dpb-slnr` | 真实输入：`NUT_A_ericsson_5` 的前 4 张按 `-scan` 的次序走（重解片头、按本帧参考集移出、取表面号、当前图进 DPB），两种 DPB 规则各一遍 | 当前图一律进 DPB：第 3 张（`TSA_N`、POC 30）在 DPB 里找到 POC 10，`VcfHevcDpbForFrame` 回 `HPHE_OK`，POC 10 的表面仍占着。改前的规则（NAL 类型为奇数或 IRAP 才进 DPB）：第 3 张回 `HPHE_ERR_STATE`、字段 `RefPicSetStCurrBefore`、取值 10，与开工基线扫描的 `frame 3: reference set failed at RefPicSetStCurrBefore=10` 对应 |
| `hevc-dpb-slnr-release` | 合成的两张图（POC 2 是 SLNR、POC 4 的参考集为空）与重排 2 的输出状态机 | `Release` 为 1 时 POC 2 在下一帧离开 DPB、表面当场释放；`Release` 为 0 时离开 DPB 后表面仍占着，且这张图还在待输出表里（2 张），码流结束撞出之后表空、表面才释放，撞出的第一张是 POC 2 |
| `conf-order-h264` | 段 0：IDR 0、8、4、2、6；段 1：IDR 0、4、2 | 输出次序的解码序号 `0、3、2、4、1、5、7、6`，第六张的段号为 1 |
| `conf-order-h264-no-prior` | 同上，第二张 IDR 的 `no_output_of_prior_pics_flag` 为 1 | 回「解析器限制」，字段 `no_output_of_prior_pics_flag`、取值 1，不排序 |
| `conf-classify` | 各组的分类函数：H.264 库的 `CHROMA`、库的一个非表内码（19）、HEVC 布局拒绝的 8440、AV1 的单色、H.264 的 `VPH_ERR_MMCO`、`VPH_ERR_GAP`（跳号的新错误码）、SP 片（字段 `slice_type`）、片组（字段 `slice_header`）、解码侧的 `VPH_ERR_STATE`，以及 HEVC 的 `sps_range_extension_flag` | 依次 `unsupported`、`fail`、`unsupported`、`unsupported`、`error`、`error`、`unsupported`、`unsupported`、`error`、`unsupported` |
| `conf-build-h264-vector` | `vdecprobe_vectors.h` 的四段 MF 向量（`baseline`、`main`、`high`、`main-b`）各写成 Annex B 文件，经 `VcfBuildH264` 建段 | 每段的输出单元数等于 `FrameCount`、输出次序的解码序号等于 `Frames[].DecodeIndex`、每张的 POC 与片数与改动前相同（本包不改这一项） |
| `conf-build-h264-walk` | 两段合成 Annex B 码流（Baseline、POC 类型 0、16×16、`max_num_ref_frames` 4，经 `VcsH264Split` 建段）：用例一是丢弃序列（a：0 IDR、b：8 参考、c：4 参考、d：0 IDR 带 `no_output_of_prior_pics_flag` 1、e：4 参考），用例二是 MMCO5 序列（a：0 IDR、b：8 参考、c：4 参考、d：12 参考带命令 5、e：4 参考、f：2 非参考） | 用例一：5 个输出单元、输出 2 个、次序 `d、e`，a、b、c 记为丢弃；用例二：6 个输出单元、次序 `a、c、b、d、f、e`，无丢弃、无不存在帧；两例再逐帧经过解码侧（`VcfH264Prepare` + `VcfH264Check*`，与 `-scan`、`-h264 -file` 的入口相同），每张的撞出、丢弃、不存在帧数与「是否含 MMCO5」都与建段表相同 |
| `conf-check-h264` | 与 `conf-build-h264-walk` 用例一同一段合成码流，三遍都经解码侧那个入口：建段表原样；把丢弃表里 a 的位抹掉；把次序表第二项改成 d（3） | 原样时回 `PASS`；抹掉丢弃位时回 `error`，原因里有 `decode index 3`、`dropped {0,1,2}` 与表里记的 `{1,2}`；改次序时回 `error`，原因里有 `decode index 4`、`emitted {3,4}` 与表里接下来的 `{3,3}` |
| `conf-split-h264-*` | `vdecprobe_vectors.h` 的四段 MF 向量（`baseline`、`main`、`high`、`main-b`），各取 `Data` 整段 | 每段图像数等于 `FrameCount`，每张的片数等于 `SlicesPerFrame`、POC 等于 `DecodePoc`，输出次序的解码序号等于 `Frames[].DecodeIndex` |
| `conf-split-hevc-*` | `vdecprobe_hevc_vectors.h` 的三段：`Params` 之后接各帧 `Data` 拼成一段码流 | 每段图像数等于 `FrameCount`，各帧 POC 等于 `Frames[].Poc`，输出次序等于 `Display[]` |
| `conf-params-hevc` | 合成的两段码流：一个 SPS、两个 PPS（id 0 与 1，`init_qp_minus26` 为 -2 与 3）、两张 IDR 分别引用 | 表里两份 PPS 的 id 与 `init_qp_minus26` 各自正确；两张图像激活的 PPS 是各自引用的那一份（指针落在表里对应的项），都是 IDR |
| `h264-frext1-pps0`～`pps7` | `FRExt1_Panasonic.avc` 的真实参数集 NAL（SPS、六个 PPS、SPS、两个 PPS，共 771 字节原样嵌入）：八张图像之前依次定义 `pps_id` 0，用序列级表、PPS 回退规则、缺省表与三种显式表 | 第 n 个 PPS 定义的六张 4×4 与两张 8×8 表共 224 个值逐个等于按 JM 19.0 与 FFmpeg 推出的期望（表按传送次序） |
| `h264-frext1-param-retain` | 混流 2470 字节：第一份 SPS、第一个 PPS（`pic_scaling_matrix_present_flag` 0）、第 7 张图的片、第二个 PPS（八张表全 1）、第 8 张图的片 | 分帧交出两张图像；第一张的 PPS 标志为 0 且 4×4 第 0～5 张等于序列级表，第二张的八张表全为 1，两张的 PPS 不是同一份 |
| `conf-hevc-param-pps` | `hevc-main-320x240` 与 `hevc-main-1280x720` 的真实 NAL 拼接：SPS 0、PPS A（`init_qp_minus26` 0）、一张 IDR、PPS B（`init_qp_minus26` -7）、同一 IDR | 两张图像；PPS 留存两份、SPS 一份；第一张的 PPS `init_qp_minus26` 0，第二张 -7，两份不是同一份 |
| `conf-hevc-param-same` | 同上，但第二次定义是同一份 PPS 的原样重复 | 两张图像；PPS 只留一份，两张图像的 PPS 是同一份 |
| `conf-hevc-param-sps` | `hevc-main-320x240` 的全部参数集与第 0 帧，接 `hevc-main-1280x720` 的全部参数集与第 0 帧 | 两张图像；SPS 留存两份；第一张的 SPS 宽 320、第二张 1280，两份不是同一份；子段 2 |
| `conf-hevc-param-single` | `hevc-main-320x240` 的全部参数集与八帧（`-dump` 用的内置段） | 八张图像；SPS、PPS 各一份，首末两张图像指向同一份 |
| `conf-hevc-bump-surface` | 重排 2、DPB 上限 16 的序列（解码序 POC 0、8、4、2、6、16、12、10、14）配 17 块表面池，先占掉 0～12 共 13 个号 | 每张图像解码后进 DPB，撞出时它的表面号仍归它，没有被别的未撞出图像拿走；输出 `0、3、2、4、1、7、6、8、5`；末了 DPB 清空，池里只剩先占的 13 个号 |
| `hevc-dpb-for-frame` | 内置 `hevc-main-1280x720` 的解码序 POC 0～7 与各帧的短期参考集（取自 `vdecprobe -dump` 的参考行）；之后只留 POC 0 与 6，再给一张空参考集的 IDR | 每帧按参考集移出 DPB 之后，`RefPicList` 的 POC 次序依次是 {}、{0}、{0, 1}、{0, 1, 2}、{0, 2, 3}、{0, 4, 3}、{0, 5, 3}、{0, 6, 3}（新图填最前面的空项，与 MPP 的解析器对同一码流给出的次序相同）；表尾的两个空项从 `Count` 里去掉，`Count` 为 2；IDR 之后 DPB 与参考表都为空。另建满表：POC 100～114 占满 15 项时 `HpheDpbAdd` 以 `HPHE_ERR_RANGE`（`DPB.Count` 16）拒绝第 16 张、表不变；移出中间的 POC 107 后 `Count` 仍为 15、第 7 项为空，本帧 POC 120 引用 POC 108 与 106 时 `HpheRpsDerive` 的 `RefPicList` 跳过空项共 14 项，`StCurrBefore` 为 {7, 6}（`RefPicList` 的下标）；新图填进第 7 项后表又满，再加一张同样拒绝；`VcfHevcDpbAdd` 在满表时撞出 POC 最小的第 0 项（POC 100）、释放它的表面，新图填进第 0 项 |
| `conf-h264-crop` | 生成器内置 `pcm-1920x1080` 关键帧的 SPS（编码 68 个宏块行、下裁剪 4 个单位） | 编码高 1088；可见 1920×1080，裁剪矩形 (0, 0, 1920, 1080) |
| `conf-hevc-crop` | 内置 `hevc-main-320x240` 的参数集（编码 320×256、一致性窗口下偏移 8） | 可见 320×240，裁剪矩形 (0, 0, 320, 240) |
| `conf-hevc-confwin-crop` | 自制 HEVC 码流的 SPS（编码 416×240、可见 412×236，四边 `conf_win_*_offset` 都是 1；NAL 类型 33 的 41 字节嵌在 `vdecprobe_confwin_vectors.h`，经 `HpheParseSpsNal` 解析） | 裁剪矩形 (2, 2, 412, 236)：`SubWidthC`、`SubHeightC` 各为 2 |
| `conf-h264-crop-field` | 合成的场编码 SPS：`ChromaFormatIdc` 1、`frame_mbs_only_flag` 0（`CropUnitY` 为 4）、`frame_crop_top_offset` 1 | 上为 4，左 0，宽高取 SPS 的可见尺寸 |
| `conf-crop-first-row` | 8×8 的 NV12 表面，亮度与色度都按 `y × 8 + x` 填；矩形 (2, 2, 4, 4) | 亮度第一行 18、19、20、21，色度第一行 10、11；摘要与把这块 4×4 单独排成 NV12 的相同 |
| `conf-confwin-f0-crop` | 自制码流的第 0 帧：FFmpeg 关掉裁剪窗口写出的 416×240 第 0 帧（`vdecprobe_confwin_vectors.h`，149760 字节 I420，单测里交错成 NV12） | (2, 2, 412, 236) 的摘要 `c8f834f8f7b3429bc512b5313ac9f157`；(0, 0, 412, 236) 的摘要 `04fd95ab96267d85fd7e1ff242497afe`（探针旧版按 (0, 0) 取起点时的读数）。两档都是参照解码器的值，开发板解出的第 0 帧要与 (2, 2) 那一档相同，换向量后第一次上板要重取读数 |
| `conf-crop-byte-aligned` | 左偏移 2、4、8，NV12、P010、RK 紧凑 10 位三种布局 | NV12 与 P010 任何左偏移都对齐；RK10 的亮度与色度起点都是 `Left × 10` 位，左偏移 2 不对齐（20 位），左偏移 4 与 8 对齐（40 位、80 位） |
| `conf-crop-rk10` | RK 紧凑 10 位、行距 20 字节的表面，矩形 (8, 0, 8, 2)：色度一行是 16 个交错的 Cb、Cr 样本 | 亮度从第 10 字节起；色度平面在第 40 字节，起点是第 50 字节，即第 8 个交错样本（不是第 4 个） |

## AV1 封装与走读的单元测试

`av1-obu-len-*` 五项只拼缓冲，不读磁盘；`av1-walk-*` 十八项里，十五项读 Argon 解出的码流与 `aom-av1-full` 的向量、三项在测试里手拼时间单元；`av1-layer-*` 八项用 `vdecprobe_av1_layer_vectors.h` 里的自制 OBU 载荷（`vdecprobe_av1_layer_gen.py` 写出，期望值也由它自带的解析器算出），不读磁盘。读文件的目录用环境变量 `VDECPROBE_ARGON_DIR`、`VDECPROBE_AV1_FULL_DIR` 覆盖，两个目录有一个不在时这一组打一行 `TEST av1-walk SKIP` 与两个路径，不判失败；手拼的三项不读目录，目录不在时仍然运行。走读的读数取自 `Vpda1WalkUnits` 交回的 `VPDA1_STAT` 与建段的 `VCF_COMMON`。

| 用例 | 输入 | 期望 |
|---|---|---|
| `av1-obu-len-leb128` | 五字节的 leb128 `80 81 80 80 00`（Argon 的错误套件这样写多余的续位） | 读 5 字节、值 128 |
| `av1-obu-len-annexb` | 手拼的附录 B 三个 OBU：带 `obu_size` 的时间分隔符与序列头，以及不带 `obu_size` 的帧 OBU（外层给 `obu_length` 2） | 三个都解出：帧 OBU 的载荷 2 字节、`HeaderBytes` 1、`HasSizeField` 0、`Skip` 0；外给长度时照样解得出来，层的取舍留给调用方 |
| `av1-obu-len-size-mismatch` | 序列头的 `obu_size` 比 `obu_length` 减头长少 1；同一 OBU 另拼进附录 B 时间单元 | `VPA_ERR_OBU`，字段 `obu.obu_size`、取值 2、`Pos` 0；时间单元一层的原因同时写 `obu_size 2` 与 `is 5` |
| `av1-obu-len-section5` | 头字节 `0x10`（`obu_has_size_field` 为 0）分别按低开销格式与按 IVF 读 | 低开销格式拒绝，原因写 `obu_has_size_field=0` 与 `byte 0`；IVF 的一条路照读，载荷 2 字节 |
| `av1-obu-len-annexb-unit` | 手拼的附录 B 时间单元：三个 OBU（时间分隔符、序列头、帧）与各一字节的长度前缀 | 单元 15 字节；读出 3 个 OBU，末一个载荷 2 字节 |
| `av1-walk-frame-header-copy` | 测试里手拼的一个时间单元：帧头、`tg_end` 未到末 tile 的第一组、与前一帧头逐字节相同的再一个帧头、其余 tile 组 | 一个单元、一次提交，这一帧 2 个 tile 组；`Stream` 从首组载荷起点起、到末组载荷终点止；复本不占输出序号，1 个显示帧、1 个输出帧；把复本改一个字节后记 `error`，原因写 `a second frame header` 与 `differs from the open one` |
| `av1-walk-two-frames-same-header` | 测试里手拼的一个时间单元里两个完整的帧，两个帧头逐字节相同，第二个出现在第一个的 tile 组收齐之后 | 两帧都提交（2 次提交，起点各是手拼时的起点）；两帧都是显示帧，只输出后一帧（1 个输出帧） |
| `av1-walk-tile-group-gap` | 同一个手拼单元，把第二组的 `tg_start` 改成比第一组的 `tg_end` 大 2 | 记 `error`、一帧都不提交，原因写 `tg_start 2 does not follow tg_end 0` |
| `av1-walk-test1228` | `profile0_core/streams/test1228.obu`（附录 B） | 1 个时间单元、1 次提交、1 个输出帧、10 位、1 个子段 |
| `av1-walk-test133` | `profile0_core/streams/test133.obu` | 10 个单元、7 次提交、9 个输出帧；一帧最多 2 个 tile 组，这一帧在第 5 个单元；第 0 个单元不输出 |
| `av1-walk-test6041` | `profile0_core/streams/test6041.obu`（空域层） | 7 个单元、8 次提交、7 个输出帧；第 1、3 个单元各提交 2 帧、各输出 1 帧，输出的那一帧是空域层 1 |
| `av1-walk-test1251` | `profile0_core/streams/test1251.obu` | 按操作点 0 丢弃 17 个 OBU；5 个单元、5 次提交、5 个输出帧 |
| `av1-walk-test12207` | `profile0_not_annexb/streams/test12207.obu`（低开销格式） | 7 个单元、7 次提交、6 个输出帧 |
| `av1-walk-test12153` | `profile0_not_annexb/streams/test12153.obu`（低开销格式） | 丢弃 22 个 OBU；5 个单元、2 次提交、2 个输出帧 |
| `av1-walk-svc` | `av1-1-b8-22-svc-L1T2.ivf`、`L2T1`、`L2T2`（IVF） | 各 8 个单元、8 个输出帧；`L1T2` 8 次提交，`L2T1` 与 `L2T2` 各 16 次；首帧 3 个 tile 组，`Stream` 从载荷起点加 45、47、52 起、40,625 字节；`L2T1` 第 2 帧是空域层 1、2 个 tile 组、从 40,708 起 23,530 字节，且是这个单元里唯一输出的帧 |
| `av1-walk-matroska` | `av1-1-b8-03-sizeup.mkv` | 20 个单元、22 次提交、20 个输出帧 |
| `av1-walk-test57171` | `profile0_stress/streams/test57171.obu`（4096×2176、10 位） | 120 个单元、120 次提交、120 个输出帧，不报容量 |
| `av1-walk-test1357-subsegments` | `profile0_core/streams/test1357_9975.obu`（第 0 个单元 10 位、其后 8 位） | 2 个子段，子段 0 是 10 位；9 个单元、9 次提交、9 个输出帧 |
| `av1-walk-error-suite` | `profile0_error/streams/test223.obu` 与 `test101.obu` 按低开销格式读 | 两段都 `error`：`test223` 的原因写 `obu_has_size_field=0 in a low-overhead stream at byte 0`；`test101` 的原因指 `obu.obu_forbidden_bit`（按低开销格式读时头一字节 `0x82` 的禁止位为 1，先于后面缺 `obu_size` 的 OBU 报出） |
| `av1-walk-test11051` | `profile0_core/streams/test11051.obu`（一帧 2048 个 tile） | `unsupported`，原因写 `NumTiles=2048` 与 `at most 128` |
| `av1-walk-monochrome` | `profile0_core_special/streams/test27.obu`（单色） | `unsupported`，原因写 `mono_chrome=1` |
| `av1-walk-test3014-subsegment-sequence-header` | `profile0_core/streams/test3014_10526.obu`：第 9 个单元带新序列头，单元里唯一的帧不属于新的操作点 0 | 2 个子段，子段 1 从第 9 个单元开始；单独走子段 1 走得通；15 个输出帧 |
| `av1-walk-argon-layers` | 带增强层与解码器模型的 18 段 Argon 合规码流（CORE 17 段、NON-ANNEX-B 的 `test12294`），整段走读 | 17 段走得通，子段数与输出帧数等于全组扫描的读数（如 `test5805` 1 个子段、2 个输出帧，`test7980_6204_7930` 3 个子段、19 个）；`test6097_8804_10466` 的第三段单色，整段 `unsupported`、原因写 `mono_chrome=1`；`test8067` 同一单元里增强层按 `found_ref` 抄前一层的尺寸，第一遍走读不除以 0 |
| `av1-layer-*` 八项 | 自制的多层 OBU 序列（`vdecprobe_av1_layer_vectors.h` 由 `vdecprobe_av1_layer_gen.py` 生成）：两层空域、三个操作点的序列头，重放用的帧头与目标帧头，每个 OBU 带自己的 `temporal_id`/`spatial_id`；八段各对应旧版探针报错的一类帧头，即整帧 OBU 的 tile 组起点、非字节对齐的头末、分段特征、胶片颗粒、均匀与非均匀的 tile 信息、`error_resilient_mode` 下的 `refresh_frame_flags=0`、`frame_refs_short_signaling` | 重放之前的序列头与帧头；目标帧头按 OBU 的层号解析，宽、高、tile 列数与行数和非压缩头位数等于表里的值（`key-framebu-s1` 208×112、1×1、125 位，`key-uniform-tiles` 4×2，`key-nonuniform-tiles` 3×2，`key-film-grain` 438 位）；同一份字节按层号 0（基础层）解析时结果不同，且不同之处就是该段声明的那一处 |
| `av1-frame-found-ref-empty-slot` | `av1-frame-short-refs` 的帧头，命中的参考槽 1 置为空槽 | `VPA_ERR_CONFORM`，字段 `ref_frame_idx`、取值 1 |
| `av1-tail-zero-width` | `av1-tail-key-lossless` 的帧头，前半读完后把 `MiCols` 置 0 | `VPA_ERR_CONFORM`，字段 `MiCols`，不做除法 |

## 共用帧循环的单元测试

`confrun-*` 一组测 `vdecprobe_confrun.h`。读回口径的十项不读磁盘：按固定图样造一块"读回的表面"（亮度在偏移 0，色度在 行距 × 纹理高 处，行填充与纹理高之外的行填 `0xCD`；10 位样值存成 `(值 << 6) | 杂位`），裁剪、哈希之后与一份独立的 Python 实现计算的摘要比，另核存错帧写出的字节串的 MD5 等于逐帧摘要。经假后端的各项读 `ext-src` 下的真实码流（目录用 `VDECPROBE_EXT_SRC` 覆盖；码流不在时写一行 `SKIP` 与路径，不判失败）。假后端记下每个子段 `Open` 的参数、每个表面最近一次写进的解码序号；`View` 时核对表面里的解码序号等于循环给的那一帧，不等时回 `error`；读回的内容按解码序号与表面号填。

| 用例 | 输入 | 期望 |
|---|---|---|
| `confrun-readback-nv12-pitch384`、`-compact` | 352×288 的 NV12，行距 384 与 352，裁 282×173 | 两种行距的摘要都是 `f28ee4cdcd0cf9ee0727646fc19d4133` |
| `confrun-readback-nv12-320x240` | 320×256，裁 320×240 | `fa02ccc1ef2404ae319fbb686bccf2cb` |
| `confrun-readback-nv12-pitch768` | 640×360，行距 768（开发板实测的 D3D11 映射） | `1dc4616f80ccb624d188320ea6b34522` |
| `confrun-readback-nv12-66x66` | 66×96，裁 66×66 | `2d0cb6479581e9cb327ed01d9bbef6fc` |
| `confrun-readback-nv12-confwin` | 416×256，裁 2,2 起 412×236 | `93760343619fb576c8669d0e645028a4` |
| `confrun-readback-p010-640x360`、`-pitch1536` | 640×384 的 P010，行距 1280 与 1536，裁 640×360；低 6 位是杂位 | 两种行距都是 `e26427c2a65749d146baed480f878402` |
| `confrun-readback-p010-left` | 320×256 的 P010，裁 2,0 起 318×238 | `02a30f544707c8588be11f5c85cca5ec` |
| `confrun-readback-whole` | 第一项与第三项两帧依次 | 逐帧摘要不变，整段 `646d8d2fd053b04d5dfd5e1fe481d08a` |
| `confrun-dxva-*` 十八项 | 设计表内的六行与表外的取值：H.264 的单色、4:2:2、10 位；HEVC 的 `general_profile_idc` 2 而位深 8、4:2:2；VP9 profile 1、3 与 profile 2 的 12 位；AV1 `seq_profile` 1 与 12 位 | 表内给出所列的选用与格式（HEVC profile 2 而 8 位选 Main 与 NV12）；表外记 `unsupported`，原因写格式名 |
| `confrun-vp9-lfdeltas` | `vp90-2-09-lf_deltas.webm` | `Open` 1 次（VP9 profile 0、NV12、352×240、10 层）；`Submit` 32 次、`View` 30 次，解码序号 1 与 15（隐藏帧）从不读回，读回次序是 0、2～14、16～31；`decoded`、30 帧 |
| `confrun-vp9-resize` | `vp90-2-05-resize.ivf` | `Open` 1 次 352×288；`View` 10 次，帧尺寸依次 352×288 三次、282×173 三次、352×288 四次 |
| `confrun-vp9-resize-inter` | `vp90-2-21-resize_inter_320x180_5_1-2.webm` | `Open` 1 次 320×180；`View` 30 次，前 10 次 320×180、后 20 次 160×90 |
| `confrun-av1-grain` | `av1-1-b8-23-film_grain-50.ivf` | `Open` 1 次（AV1、NV12、352×288、10 层）；`Submit` 11 次、`View` 10 次，其中 3 次之前没有新的提交（`show_existing_frame`） |
| `confrun-av1-10bit` | `av1-1-b10-00-quantizer-00.ivf` | `Open` 1 次（AV1、P010、640×360）；`Submit` 2 次、`View` 2 次 |
| `confrun-backend-fail-open`、`-submit`、`-view` | 假后端在 `Open` 回 `unsupported`；在解码序号 5 的 `Submit` 回 `error`；在第 4 次 `View` 回 `error` | 依次 `unsupported`（原因以 `sub 0:` 开头）、`error`（原因 `frame 5: DecoderEndFrame returned 0x80004005 (fake)`、`Submit` 6 次）、`error`；出错之后没有再提交，段末 `Close` 1 次 |
| `confrun-verdict` | `vp90-2-09-lf_deltas.webm` 先不给参照，再以得到的整段摘要作 `-md5all`，再改掉一位 | `decoded`、`pass`、`fail`（原因 `the whole-stream md5 … differs from the expected …`，补一行 `-whole` 的 `FAIL`） |
| `confrun-expect-short`、`-hex`、`-missing` | `-md5all` 给 31 位、给一个非十六进制字符；`-md5` 指向不存在的文件 | 原因串与直通方式逐字相同：`… (the length is not 32 digits at offset 0)`、`… (a digit is not hexadecimal at offset 5)`、`cannot open <路径>` |
| `confrun-h264-paff` | `CVPA1_TOSHIBA_B.264`（图像级场帧自适应） | `Submit` 138 次、`View` 90 次；48 个场对的第二场写进第一场的表面，读回发生在第二场提交之后 |
| `confrun-h264-field` | `CVFI1_Sony_D.jsv`（场编码） | `Submit` 34 次、`View` 17 次；17 个场对 |
| `confrun-h264-mbaff` | `CVMA1_TOSHIBA_B.264` | `Submit` 90 次、`View` 90 次 |
| `confrun-h264-mmco` | `MR1_BT_A.h264`（MMCO 1、3、4，POC 类型 1） | `Submit` 62 次、`View` 62 次 |
| `confrun-h264-frext` | `FRExt1_Panasonic.avc` | `Open` 1 次（H.264、NV12、352×288）；`Submit` 8 次、`View` 8 次 |
| `confrun-hevc-wpp` | `WPP_A_ericsson_MAIN_2.bit` | `Open` 1 次（HEVC Main、NV12、416×240、17 层）；`Submit` 48 次、`View` 48 次 |
| `confrun-hevc-main10` | `WPP_A_ericsson_MAIN10_2.bit` | `Open` 1 次（HEVC Main10、P010）；48 与 48 |
| `confrun-hevc-rapb` | `RAP_B_Bossen_2.bit` | `Open` 3 次，尺寸依次 448×256、416×240、448×256；`Submit` 83 次、`View` 80 次；在后一个子段 `Open` 之后读回前一个子段的表面 3 次，假后端正常回答（读数随 `INFO` 行写出） |
| `confrun-hevc-confwin` | `CONFWIN_A_Sony_1.bit` | `View` 60 次，每次裁剪后为 412×236 |

每项另核：结论、输出帧数、三个回调的次数与帧循环自己的计数一致，假后端的自核没有一次不符，段末 `Close` 恰好一次。

## D3D11 后端的单元测试

`d3d11conf-*` 一组测 `vdecprobe_d3d11_conf.h` 里不调 D3D 的部分（单测程序定义 `VDECPROBE_D3D11_CONF_PURE` 后单独包含它）；`vp9-interp-dxva` 测帧循环交给后端的 VP9 图像参数里滤波器一项的换算。

| 用例 | 输入 | 期望 |
|---|---|---|
| `d3d11conf-guid-*` 七项 | 开发板实测报出的六个 profile GUID（H.264 不带胶片颗粒、HEVC Main 与 Main10、VP9 profile 0 与 profile 2、AV1 profile 0），另加现有 D3D11 各组同样认作 H.264 的另一个值 | 各自映射到帧循环的 profile（两个 H.264 都是 H.264） |
| `d3d11conf-guid-zero`、`-av1-tail` | 全零 GUID；前段与 AV1 profile 0 相同、只改最后一个字节 | 都不映射（整块比较，不按前段认） |
| `d3d11conf-format` | NV12、P010 与帧循环不认识的格式号；`DXGI_FORMAT` 的 103、104、0（`UNKNOWN`）、87（`B8G8R8A8_UNORM`） | NV12 与 103、P010 与 104 往返映射；不认识的格式号映射到 `DXGI_FORMAT_UNKNOWN`，0 与 87 没有对应的输出格式 |
| `d3d11conf-want-raw` | 各 profile | H.264 要 `ConfigBitstreamRaw` 2，其余要 1，没有选上时 0 |
| `d3d11conf-config-h264-board`、`-h264-both`、`-h264-raw1-only` | H.264 的配置只有 2（开发板实测）、1 与 2 都有、只有 1 | 取 2 的那一项；只有 1 时没有可用的配置（不退回） |
| `d3d11conf-config-hevc-board`、`-vp9-p2`、`-av1-none`、`-unknown-profile` | 只有 1；先 2 后 1；配置数为 0；profile 没有选上 | 依次取第 0 项、第 1 项、没有、没有 |
| `d3d11conf-config-list` | 原因里 `offered:` 一段的写法：两项配置 1、2；配置数为 0 | `1, 2`；`none` |
| `vp9-interp-dxva` | 帧间帧的滤波器原值 0、1、2、3 与可切换；关键帧；只帧内帧 | DXVA 的 `interp_filter` 依次为 1、0、2、3、4；帧内帧为 0 |

`vp9-vectors` 一项对内置 VP9 向量逐帧核图像参数，滤波器一项按同一换算（`literal_to_type`）求期望值。

## 电脑端到端（D3D11 后端）

在电脑上用本机显卡核对 `-via d3d11` 的帧循环与后端本身（结论不进开发板判据）。名单是编写者的十五段电脑自测名单（H.264、HEVC、VP9、AV1 五个套件，避开本机显卡的小尺寸限制）：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names <电脑自测名单> -OutDir <T>\pc
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d11 -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteFile <T>\pc\suite.tsv -Root ext-src -WorkDir <T>\pc-d3d11 -ExtraArgs '-anyadapter'
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d11 -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteFile <T>\pc\suite.tsv -Root ext-src -WorkDir <T>\pc-d3d11-intel -ExtraArgs '-anyadapter','-Luid','<Intel 的 LUID>'
```

第一条末行 `NEW-VCONF-SUITE: OK suites=5 entries=15 missing=0 ambiguous=0 nomd5=0 framemd5=6`。

电脑实测（同一份清单、同一个程序）：

| 显卡 | 末行 | 不是 `pass` 的段 |
|---|---|---|
| Intel UHD Graphics 770 | `RUN-VCONF: DONE mode=d3d11 ran=15 skipped=0 total=15 pass=15 fail=0 unsupported=0 parser=0 other=0` | 无 |
| NVIDIA GeForce RTX 4070 SUPER | `RUN-VCONF: DONE mode=d3d11 ran=15 skipped=0 total=15 pass=12 fail=1 unsupported=0 parser=0 other=2` | 见下 |

NVIDIA 上不是 `pass` 的三段在 Intel 上都是 `pass`，属该显卡的行为，只记录：

- `RAP_B_Bossen_2`：`fail`，80 帧全部输出，整段摘要与期望不符。
- `vp90-2-21-resize_inter_320x180_5_1-2`：`error`，`frame 10: SubmitDecoderBuffers returned 0x80070057`。第 10 帧是第一个 160×90 的帧间帧，解码器按段内最大尺寸 320×180 建；该显卡的 `ConfigDecoderSpecific` 是 `0x4000`，没有"非关键帧换分辨率"一位，前 10 帧逐帧相符。
- `av1-1-b8-02-allintra`：`crash`，进程在显卡的用户态驱动里以 `0xC0000409` 退出，发生在第 24 帧（关键帧、只有 V 平面开环路复原）的提交里。

每段日志里有 `INFO <段名>: via d3d11 adapter "<显卡>" …` 一行与每个子段一行 `INFO`，`RAP_B_Bossen_2` 有三行子段 `INFO`。VP9 两段变尺寸在两块显卡上都从第一个固定滤波的帧间帧起解错，是帧循环交给后端的 `interp_filter` 填了 2 位原值；按规范换成滤波器类型之后两段在 Intel 上 `pass`（[设计](design.md)的"D3D11 后端"）。

## D3D12 后端的纯逻辑核对

`d3d12probe_vconf.h` 里不调 D3D 的三件事写成 `d3d12probe_vpure.h` 的纯函数，由 `d3d12probe -vpure` 的三项核对（项的输入与期望见 [D3D12 视频探针的测试](../d3d12probe-video/testing.md)）：

| 项 | 核什么 |
|---|---|
| `vpure_vconf_readback` | 读回口径：按纹理尺寸取整（高度按 32 对齐，开发板实测 66×66 → 96、HEVC 编码 320×256 → 256、P010 640×360 → 384）与紧凑排法造一层，经帧循环的裁剪与 `VdcHashFrame` 算出的 MD5 与编写者脚本的读数相同；两个平面行字节数不同时不交出 |
| `vpure_vconf_guard` | 小尺寸护栏：不是本驱动的适配器上宽或高小于 196 拒绝、原因写尺寸与 196，本驱动的适配器上不拒 |
| `vpure_vconf_profile` | 帧循环的六种 profile 选择经 `VcrPickProfile` 映射到 D3D12 的六个 profile GUID 与 NV12、P010，AV1 的 8 位与 10 位各一行；表外的取值不映射 |

## 电脑端到端（D3D12 后端）

与 D3D11 后端同一份十五段电脑自测名单、同一份清单（"电脑端到端（D3D11 后端）"一节的第一条命令），`-Exe` 换成 `d3d12probe.exe`，`-ExtraArgs` 给 `-Luid`（LUID 取 `d3d12probe.exe -caps` 的 `D12P-ADAPTER` 行）：

```
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d12 -Exe mesa\tests\out\x64\d3d12probe.exe -SuiteFile <T>\pc\suite.tsv -Root ext-src -WorkDir <T>\pc-d3d12 -ExtraArgs '-Luid','<NVIDIA 的 LUID>'
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d12 -Exe mesa\tests\out\x64\d3d12probe.exe -SuiteFile <T>\pc\suite.tsv -Root ext-src -WorkDir <T>\pc-d3d12-intel -ExtraArgs '-Luid','<Intel 的 LUID>'
```

电脑实测（同一份清单、同一个程序）：

| 显卡 | 末行 | 不是 `pass` 的段 |
|---|---|---|
| Intel UHD Graphics 770 | `RUN-VCONF: DONE mode=d3d12 ran=15 skipped=0 total=15 pass=13 fail=0 unsupported=2 parser=0 other=0` | `MR1_BT_A`（176×144）与 `vp90-2-21-resize_inter_320x180_5_1-2`（最大 320×180）按小尺寸护栏记 `unsupported` |
| NVIDIA GeForce RTX 4070 SUPER | `RUN-VCONF: DONE mode=d3d12 ran=15 skipped=0 total=15 pass=12 fail=1 unsupported=2 parser=0 other=0` | 同上两段 `unsupported`；`RAP_B_Bossen_2` `fail` |

- 护栏的原因是 `sub 0: <宽>x<高> is below 196 on an adapter that is not this driver's (…)`；本驱动的适配器上不设护栏，这两段在开发板上照常解。
- `RAP_B_Bossen_2` 在 NVIDIA 上 80 帧全部输出、整段摘要不符，摘要与同一块显卡经 D3D11 后端的读数逐字相同，在 Intel 上 `pass`，属该显卡的行为，只记录。
- 与 D3D11 后端同一份清单的结果逐段比 `result`、`frames`、`md5` 三列：Intel 上 13 段相同，不同的两段就是上面护栏的两段；NVIDIA 上 12 段相同（含 `RAP_B_Bossen_2` 的同一个错摘要），另三段是护栏的两段与 D3D11 一侧在该显卡用户态驱动里崩溃的 `av1-1-b8-02-allintra`（经 D3D12 为 `pass`）。
- 每段日志里有 `INFO <段名>: via d3d12 adapter "<显卡>" … this-driver=0` 与每个子段一行 `INFO`（两块显卡都是 `tier=2`、`flags=0x0`），`RAP_B_Bossen_2` 有三行子段 `INFO`（448×256、416×240、448×256）。
- 用法与互斥六条（不带 `-via`、`-via d3d11`、与 `-vdec` 同给、与 `-expect-hevc` 同给、两个格式组、电脑上不带 `-Luid`）：前五条退出码 2，标准错误各一行点名冲突开关的原因；第六条写 `CONF vp90-2-05-resize codec=vp9 result=error … reason=no adapter of this driver among the enumerated adapters (…)`，退出码 1。
- 现有各组不变：`-vpure` 原有十九项逐行相同、多三项，末行 `RESULT pass=22 fail=0 exit=0 skip=0`；NVIDIA 上 `-vdec -Luid <LUID>` 的逐行 `TEST` 与改动之前相同（`RESULT pass=5 fail=0 exit=0 skip=3`）。

## 构建与运行

单元测试只在 x64 上编，构建脚本编完立即运行，失败即构建失败：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vdecprobe,vdecprobe_test,vdecvecgen,vencprobe,vencprobe_test,d3d12probe -Src mesa\src\mesa-26.0.8
```

单独运行与逐项看 `TEST` 行：

```
mesa\tests\out\x64\vdecprobe_test.exe
```

末行 `RESULT pass=<n> fail=0 exit=0`，退出码 0。`conf-*` 一组共 96 项。`conf-webm` 的失败路径另打印一行 `conf-webm-fail: webm demux failed: block lacing (these vectors do not use lacing)`，这是给它的前缀，属预期输出。

列表行、容器与段名、IVF 帧表、分帧与输出次序几项只读常量与拼出的缓冲（分帧的两个用例读的是编进程序的内置向量），不读磁盘，因此在没有下载件的电脑上也能运行。`conf-md5-rk10-board` 的输入是开发板实测的字节，抄在用例里。`conf-webm-cluster-file` 与 `conf-webm-cluster-superframe` 读环境变量 `VDECPROBE_VP9_STREAMS` 指向的目录（缺省是本机的 libvpx 一致性码流目录）下的两个文件，文件不在时各写一行 `SKIP` 与路径，不判失败。

## 运行脚本的自测

三个工具脚本（生成运行清单与套件包、逐段运行、对照预期清单）由 `tools\vconf\test\run-tests.ps1` 自测，在仓库根目录运行：

```
pwsh -NoProfile -File tools\vconf\test\run-tests.ps1
```

末两行 `checks: 175`、`ALL PASSED`，退出码 0；失败时写 `FAILED <k> of <n>:` 与各项名，退出码 1。自测的样本由脚本在系统临时目录里现建、结束时删掉；超时、崩溃、不写结果行与多行四条路径由假程序 `tools\vconf\test\fake-vdecprobe.ps1` 按码流文件名里的记号造出，预期清单与结果文件的样本放在 `tools\vconf\test\`。生成运行清单一组里有三项按本机 `ext-src` 作真实输入（全组、Argon 的四个套件、旧格式与 JPEG 的六个套件；`ext-src` 不在时这三项失败并写出路径），另有 `iso` 与 `list` 两种布局、按段名打包与参照拷贝各一项；运行脚本一组核 `-obu` 与 `-yuvref` 的有无、四个旧格式与 JPEG 的格式组、十列与九列与旧八列三种清单；`d3d11` 一行的拼法（`-via d3d11` 在 `-obu` 之后、`-md5` 之前，不带 `-yuvref`）、`-ExtraArgs` 原样附在末尾而不给时命令逐字不变；`d3d12` 一行的拼法（只有 `-md5all` 时为 `-hevc -file <路径> -via d3d12 -md5all <摘要>`，`-obu section5` 的位置与 `decode`、`d3d11` 两行相同，`-ExtraArgs '-Luid','<LUID>'` 原样附在末尾）、`-Mode d3d13` 的报错列出 `scan, decode, d3d11, d3d12`。

## 开发板命令与判据

下面的四段码流与内置向量同源或同类，用来证明运行器的读入、次序与 MD5 口径在硬件输出上成立。程序与码流放在开发板的 `C:\rock5t\vconf\`（码流与清单在 `smoke\` 下），以管理员运行：

```
C:\rock5t\vconf\vdecprobe-arm64.exe -vp9 -file C:\rock5t\vconf\smoke\vp90-2-02-size-66x66.webm -md5 C:\rock5t\vconf\smoke\vp90-2-02-size-66x66.webm.md5
C:\rock5t\vconf\vdecprobe-arm64.exe -vp9 -file C:\rock5t\vconf\smoke\vp92-2-20-10bit-yuv420.webm -md5 C:\rock5t\vconf\smoke\vp92-2-20-10bit-yuv420.webm.md5
C:\rock5t\vconf\vdecprobe-arm64.exe -av1 -file C:\rock5t\vconf\smoke\av1-1-b8-01-size-226x226.ivf -md5 C:\rock5t\vconf\smoke\av1-1-b8-01-size-226x226.ivf.md5
C:\rock5t\vconf\vdecprobe-arm64.exe -av1 -file C:\rock5t\vconf\smoke\av1-1-b8-02-allintra.ivf -md5 C:\rock5t\vconf\smoke\av1-1-b8-02-allintra.ivf.md5
```

判据：四行 `CONF` 依次为 `result=pass frames=10/10`（8 位 VP9）、`result=pass frames=10/10`（10 位 VP9）、`result=pass frames=2/2`、`result=pass frames=39/39`；四行的 `first_bad=-`，退出码 0。

两段 AV1 在视频节点 2 上按需上电解码，驱动与 INF 缺省均为开（`Parameters\VideoAv1` 没写或为 1 即启用，写成 0 才关闭）。开关被手动关闭时 `CONF` 记 `fail`，原因为 `the node 2 video context could not be created (set Parameters\VideoAv1=1)`。

AV1 的整段 MD5 口径用同两段核对：只给 `-md5all`，摘要取上游套件定义的 `result`，码流取[开发板短判据](#开发板短判据)的套件包：

```
C:\rock5t\vconf\vdecprobe-arm64.exe -av1 -file C:\rock5t\vconf\suite-smoke\streams\AV1-TEST-VECTORS\av1-1-b8-01-size-226x226.ivf -md5all 8717076838a34fced3d230c0827e1319
C:\rock5t\vconf\vdecprobe-arm64.exe -av1 -file C:\rock5t\vconf\suite-smoke\streams\AV1-TEST-VECTORS\av1-1-b8-02-allintra.ivf -md5all 4f00f5a1a173a99c1bf0406dea809182
```

判据：两行 `CONF` 都是 `result=pass`，`md5=` 左右两边相同，退出码 0。开发板实测两行 `CONF` 如下，末行分别为 `RESULT pass=8 fail=0 exit=0` 与 `RESULT pass=45 fail=0 exit=0`：

```
CONF av1-1-b8-01-size-226x226 codec=av1 result=pass frames=2/- first_bad=- md5=8717076838a34fced3d230c0827e1319/8717076838a34fced3d230c0827e1319 reason=-
CONF av1-1-b8-02-allintra codec=av1 result=pass frames=39/- first_bad=- md5=4f00f5a1a173a99c1bf0406dea809182/4f00f5a1a173a99c1bf0406dea809182 reason=-
```

两段算得的整段 MD5 与上游 `result` 相同，AV1 的整段 MD5 与上游同口径。因此，来源表 `vconf-sources.psd1` 的 AV1 一项给 `-md5all`（[接口](reference.md)的「来源表 `vconf-sources.psd1`」）。

`-h264 -file` 与 `-hevc -file` 另有七段 HEVC 与四段 H.264，用来把开发板的结论与电脑上 `-scan` 的结论逐段对照（同一目录、同一程序）：

```
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\WPP_A_ericsson_MAIN_2.bit -md5 C:\rock5t\vconf\smoke\WPP_A_ericsson_MAIN_2.md5 -md5all cd7e815eb47e8138fec2185d4de84304
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\WPP_A_ericsson_MAIN10_2.bit -md5 C:\rock5t\vconf\smoke\WPP_A_ericsson_MAIN10_2.md5 -md5all e68b9d75ff9cf1d9486e964051351f69
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\TMVP_A_MS_3.bit -md5 C:\rock5t\vconf\smoke\TMVP_A_MS_3.md5 -md5all 168f8096e56b8a8c1aa03fa5fffdfd23
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\AMVP_A_MTK_4.bit -md5all 5dd1b1099391ad659225fbf94965a6c7
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\CONFWIN_A_Sony_1.bit -md5all a3ce3f936ff69ff1ec2621a622dd37ac
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\NoOutPrior_A_Qualcomm_1.bit -md5all 1c5f20a08ab8dfa0f44d9a0ca23d174d
C:\rock5t\vconf\vdecprobe-arm64.exe -hevc -file C:\rock5t\vconf\smoke\PICSIZE_B_Bossen_1.bin -md5all e5c4c20a8871aa446a344efb1755bcf9
C:\rock5t\vconf\vdecprobe-arm64.exe -h264 -file C:\rock5t\vconf\smoke\FRExt1_Panasonic.avc -md5 C:\rock5t\vconf\smoke\FRExt1_Panasonic_D.md5 -md5all f7023a3a93cc98c0c8d83c1deaf11048
C:\rock5t\vconf\vdecprobe-arm64.exe -h264 -file C:\rock5t\vconf\smoke\HCAFR1_HHI.264 -md5 C:\rock5t\vconf\smoke\HCAFR1_HHI_C.md5 -md5all a8720257ffe53ce4bb0861e3ae72dbf2
C:\rock5t\vconf\vdecprobe-arm64.exe -h264 -file C:\rock5t\vconf\smoke\MR1_BT_A.h264 -md5 C:\rock5t\vconf\smoke\MR1_BT_A.md5 -md5all 6ea31a214aadd8bdc8e7d37195d91c81
C:\rock5t\vconf\vdecprobe-arm64.exe -h264 -file C:\rock5t\vconf\smoke\CVPA1_TOSHIBA_B.264 -md5 C:\rock5t\vconf\smoke\CVPA1_TOSHIBA_B.md5 -md5all 6c1d64160a6a4d81a3c8176e7ba304c4
```

判据：电脑上 `-scan` 记 `unsupported` 或 `parser` 的段，开发板上 `CONF` 的结论与原因相同；`-scan` 记 `ok` 的段是 `pass` 或 `fail`。`fail` 是解码问题的发现，记下 `first_bad` 与原因，用 `-save C:\rock5t\vconf\save` 再运行一次取回错帧。`PICSIZE_B_Bossen_1` 预期 `unsupported`，原因写出宽 8440；`WPP_A_ericsson_MAIN_2` 连续运行两遍，两行 `CONF` 逐字相同。

## 开发板判据：解析修复（parse-fix 切片）

HEVC 的 DPB 与 POC、VP9 的 WebM 多簇拆包两处修复在开发板上的判据，写成切片 `VID-TEST-CONF:parse-fix`（同目录 `board-checks.psd1`），在开发板上运行，不出画面。

- 码流表是 `tools/board/vconf-parse-fix.txt`：每行写组、码流相对 `ext-src` 的路径、整段摘要（fluster 套件定义的 `result`，没有时写 `-`）与期望输出帧数，帧数的出处写在每组上方的注释里。
- 上板前在电脑上生成码流包：`python -I tools/board/vconf-pack.py --list tools/board/vconf-parse-fix.txt --out mesa/tests/out/vconf/vconf-parse-fix.zip`，末行 `VCONF-PACK OK files=45 bytes=2503858 out=…`。包里每份码流旁放 `<码流>.md5`（源目录有逐帧清单时）、`<码流>.md5all`（整段摘要）与 `<码流>.frames`（期望帧数）。
- 板上的 `tools/board/vconf-md5.ps1` 每组运行一次：逐份运行驱动包里的 `vdecprobe.exe -<格式> -file <码流>`，有逐帧清单时加 `-md5`，有整段摘要时加 `-md5all`，原样打印 `CONF` 行；探针判 `pass` 之后再核 `frames=` 左边等于期望帧数，不等时补一行 `result=fail reason=frames-<n>-expected-<m>`。每组末行形如 `VCONF-HEVC streams=4 pass=4 fail=0`。

| 组 | 段 | 覆盖的修复 | 期望帧数 |
|---|---|---|---|
| `hevc` | `NUT_A_ericsson_5`、`SLPPLP_A_VIDYO_2`、`VPSID_A_VIDYO_2`、`POC_A_Bossen_3` | DPB 收子层非参考图、POC 按第 8.3.1 节 | 34、33、33、5 |
| `vp9` | `vp90-2-14-resize-fp-tiles-16-1`、`-1-2`、`resize-10frames-fp-tiles-2-1`、`vp90-2-07-frame_parallel-1`、`vp90-2-22-svc_1280x720_1` | WebM 按簇时间戳加块内时间戳排帧 | 18、18、30、40、400 |
| `regress-hevc` | `WPP_A_ericsson_MAIN_2`、`RAP_B_Bossen_2` | 同一条 DPB 的已通过段 | 48、80 |
| `regress-vp9` | `vp90-2-02-size-66x66.webm`、`vp90-2-05-resize.ivf` | 单簇 WebM 与 IVF | 10、10 |

判据：四组末行的 `pass` 等于段数、`fail=0`；四步的内核日志没有错误级的行、页错误与超时恢复；设备状态正常。`fail` 是解码问题的发现：记下 `first_bad` 与原因，先用对照台对同一份码流比写表（`mesa/tests/regoracle/run-conf-oracle.ps1`），分清寄存器库与硬件，再修。

开发板实测：四组末行依次是 `VCONF-HEVC streams=4 pass=4 fail=0`、`VCONF-VP9 streams=5 pass=5 fail=0`、`VCONF-REGRESS-HEVC streams=2 pass=2 fail=0`、`VCONF-REGRESS-VP9 streams=2 pass=2 fail=0`；十三段的输出帧数都等于码流表的期望值（VP9 各段 `frames=<输出>/<清单行数>` 两数相等，400 帧的 SVC 一段同样），整段摘要与 fluster 的 `result` 逐段相同；四步的内核日志没有错误级的行、页错误与超时恢复。整个切片约 19 分钟。

## 开发板短判据

十二段码流用来证明三个脚本在开发板上可用：在电脑上把它们连同逐帧清单拷成一个套件包，再到开发板上以解码方式运行一次并对照入库的预期清单。名单是 `tools\vconf\vconf-smoke.txt`（每行 `<套件>/<段名>`，`#` 起到行尾是注释），生成套件包：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke.txt -PackTo <输出目录>\vconf-smoke
```

末行 `NEW-VCONF-SUITE: OK suites=6 entries=12 missing=0 ambiguous=0 nomd5=0 framemd5=6`；包内 `streams\` 下是十二份码流与六份逐帧清单，共 18 个文件、3,312,786 字节，包根另有清单 `suite.tsv`（13 行、1,975 字节；AV1 三段的 `md5all` 列是上游的 `result`）。把 `<输出目录>\vconf-smoke\` 整个拷到开发板的 `C:\rock5t\vconf\suite-smoke\`，把 `run-vconf.ps1`、`compare-vconf.ps1` 与 `vconf-expect.txt` 拷到 `C:\rock5t\vconf\`。

前提：缺省状态下运行（`Parameters\VideoAv1` 按驱动与 INF 缺省为 1，两段 8 位 AV1 在视频节点 2 上按需上电解码，不要手动设为 0）。以管理员运行：

```
pwsh -NoProfile -File C:\rock5t\vconf\run-vconf.ps1 -Mode decode -Exe C:\rock5t\vconf\vdecprobe-arm64.exe -SuiteDir C:\rock5t\vconf\suite-smoke -WorkDir C:\rock5t\vconf\run-smoke
pwsh -NoProfile -File C:\rock5t\vconf\compare-vconf.ps1 -Results C:\rock5t\vconf\run-smoke\results.tsv
```

若 `Parameters\VideoAv1` 被手动关闭，两段 8 位 AV1 记 `fail`，原因为 `the node 2 video context could not be created (set Parameters\VideoAv1=1)`，比对脚本把这两段列为意外结果。此时恢复开关（设为 1 或删去）并重启 GPU 设备，在运行命令末尾加 `-Retry fail`，只重新运行这两段，再运行比对命令。

判据：

- 运行脚本末行 `RUN-VCONF: DONE mode=decode ran=12 skipped=0 total=12 …`，退出码 0；`results.tsv` 13 行；没有 `timeout`、`crash`、`noline`、`missing`。原样再运行一次时末行 `ran=0 skipped=12`，`results.tsv` 的字节不变。
- 比对脚本末行 `COMPARE-VCONF: OK (no unexpected results)`，退出码 0：`PICSIZE_B_Bossen_1`、`av1-1-b10-24-monochrome` 与 `MR1_BT_A` 三段在预期清单里，记 `known`。
- 十二段的结论与电脑上同一份码流的扫描相符的部分：`PICSIZE_B_Bossen_1` 与 `av1-1-b10-24-monochrome` 是 `unsupported`（原因分别是 `layout refused width=8440 (SIZE_MAX)` 与 `sequence header failed at mono_chrome=1`），`MR1_BT_A` 是 `parser`（`slice_header=4338 at decode index 0 (parser code 5)`；解析器的 H.264 片头补全之后这一段变成 `pass` 或 `fail`），其余九段是 `pass`。
- 解码方式下的 `fail` 是解码问题的发现，不是这三个脚本的缺陷：记下 `first_bad` 与原因，按[设计](design.md)「运行脚本与预期清单」一节的判读次序处理。

开发板实测：

- 开关关闭时运行十二段：十段的结论与上面的判据相同，`PICSIZE_B_Bossen_1` 与 `av1-1-b10-24-monochrome` 是 `unsupported`，`MR1_BT_A` 是 `parser`，其余七段是 `pass`。两段 8 位 AV1 的原因为 `the node 2 video context could not be created (set Parameters\VideoAv1=1)`。
- 打开开关后以 `-Retry fail` 重新运行这两段：运行脚本末行 `RUN-VCONF: DONE mode=decode ran=2 skipped=10 total=12 pass=2 fail=0 unsupported=0 parser=0 other=0`。
- 比对脚本末行 `COMPARE-VCONF: OK (no unexpected results)`。
- 原样再运行一次时末行 `ran=0 skipped=12`、`results.tsv` 的字节不变：这十二段没有在开发板上原样再运行过；同一条由切片 `rerun` 在 Argon 名单的四段上判（下一节）。
- 两段 8 位 AV1 的整段 MD5 另行单独核对，读数见[开发板命令与判据](#开发板命令与判据)。

## 开发板短判据（Argon）

十五段码流用来证明 Argon 的三种封装、按操作点 0 丢弃 OBU、一帧几个 tile 组与每个时间单元只输出最后一个显示帧在开发板上按预期解出：输出帧数与电脑上的扫描相同，整段 MD5 与上游相同，或与登记的已知偏差相同。名单是 `tools\vconf\vconf-smoke-argon.txt`（每行 `<套件>/<段名>`，`#` 起到行尾是注释）。

名单的挑选规则：前十一行按全组扫描的结果选，条件是段的特性（位深、序列的操作点个数、胶片颗粒、一帧的 tile 组数、按操作点 0 丢弃的 OBU 数、一个时间单元里的显示帧数、`show_existing_frame` 的次数、序列的最大宽高、位深是否变化、是否单色），逐条写在下表的第一列：每条规则在扫描为 `ok`、满足条件的段里取文件最小的一段，同为最小时取段名在前的；一段同时满足几条规则时只列一次。后四行是 libaom 的两段可伸缩层 IVF 与两段 Matroska（`sizeup`、`sizedown`），四段都有逐帧清单。

| 要覆盖的行为 | 段 | 文件字节 |
|---|---|---|
| 附录 B 的基本形状：8 位、一个操作点、无颗粒、一帧一个 tile 组、位深不变 | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test7573` | 19,483 |
| 10 位，位深不变 | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1115` | 987 |
| 一帧分成几个 tile 组（一帧最多 4 个组，7 个输出帧里 4 帧不止一组） | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1056` | 7,901 |
| 按操作点 0 丢弃 OBU（21 个） | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test2759_3214` | 186,551 |
| 一个时间单元有两个以上显示帧（4 个单元） | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test10803` | 145,176 |
| 胶片颗粒，8 位 | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test8625` | 11,410 |
| 胶片颗粒，10 位；同时是 `show_existing_frame` 三次的一段 | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test9228` | 3,209 |
| 低开销格式（来源表给 `-obu section5`） | `AV1-ARGON-PROFILE0-NON-ANNEX-B/test33` | 92,533 |
| 压力：4096×2176、30 个时间单元、一帧最多 48 个 tile 组 | `AV1-ARGON-PROFILE0-STRESS-ANNEX-B/test24115` | 104,738 |
| 预期 `unsupported`：单色的序列 | `AV1-ARGON-PROFILE0-NON-ANNEX-B/test12259` | 173 |
| 预期 `unsupported`：实际帧宽 22（序列头声明最大帧宽 63），库的尺寸下限拒绝 | `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1228` | 136 |
| 可伸缩层与 Matroska 两种封装，带逐帧清单 | `AV1-TEST-VECTORS` 的 `av1-1-b8-22-svc-L2T2`、`-L1T2`、`av1-1-b8-03-sizeup`、`-sizedown` | 119,907、48,883、35,794、35,780 |

整段摘要的参照口径：上游 `result` 就是 `md5_ref/<段名>.md5`，也就是 `aomdec --annexb --rawvideo --i420` 的输出——每个输出帧按自己的可见尺寸写 I420（8 位每样本 1 字节，10 位 16 位小端），全部帧顺序拼接后取 MD5，与探针 `-md5all` 的口径逐字节相同（`mesa/tests/vdecprobe/vdecprobe_av1dec.h` 的 `Vpda1OutputMd5` 与 `vdecprobe.c` 的整段上下文）。主机上逐段复核：除 `test10803` 外七段与 `md5_ref` 逐位相同；`test10803` 的 `md5_ref/test10803.md5` 里那一份与本包上游 `result` 和上表那行的整段摘要都不同（`aomdec` 与后者逐位相同），所以那份文件是包里过期的读数，不拿它当参照。八段里有五段的帧尺寸在段内变化（`test7573` 三种、`test2759_3214` 两种、`test1056` 的 `180x100` 与一帧 `787x72`、`test10803` 四种、`test8625` 三种），所以整段摘要不能用一趟固定尺寸的 rawvideo 输出复现：`ffmpeg -f obu`（libdav1d）只在整段每帧同一个尺寸时与 `aomdec` 相同（`test9228`、`test24115`、`test33` 三段逐位相同），`test1056` 写成另一个摘要、`test8625` 报 `Invalid color space` 并留下空文件——都是写文件的尺寸被首帧钉住，与解码是否一致无关，逐帧口径的参照仍用 `aomdec`。八段里有五段的参照带胶片颗粒（`md5_no_film_grain/<段名>.md5` 与 `md5_ref` 不同：`test2759_3214`、`test9228`、`test8625`、`test10803`、`test24115`）；库对 `test8625` 第 0 帧把寄存器 `0x01C` 的 bit7（`apply_grain`，与 mainline `rockchip_vpu981_hw_av1_dec.c` 的 `av1_apply_grain` 同位）写成 1，本机 `-scan -regs` 对第 0 帧读到 `value=0x084D79C1`（bit7 为 1），所以判定用带颗粒的那份参照，无颗粒的那份只在整段不符时用来分出颗粒与解码两块。

一帧多个 tile 组这一条的读数（按 OBU 数实测，含非操作点 0 的层，取上界）：`test7573`、`test8625`、`test33` 都是 1；`test9228` 2（10 个输出帧、5 个帧头各带 2 个组）；`test1056` 4（10 个帧头里 4 个各带 2 个组、1 个带 4 个组）；`test2759_3214` 8；`test10803` 108；`test24115` 48（30 个帧头里 29 个不止一组）。两段可伸缩层向量 `AV1-TEST-VECTORS/av1-1-b8-22-svc-L1T2` 与 `-L2T2` 的每个显示帧都是 3 个 tile 组（`L2T2` 另有 8 帧是 2 个），与 `av1-walk-svc` 一项的读数一致。所以"一帧多个 tile 组"在名单里已有两重覆盖（Argon 的 `test1056`、`test24115`，加四段 libaom 向量），不必再加段。

序列之间位深变化的一条没有入选：全组扫描里 `bd_change` 为 1 的 179 段，其中 175 段是 `unsupported`、4 段是 `error`，没有扫描为 `ok` 的段可选。175 段 `unsupported` 的原因有三类：140 段在序列头因单色被拒（`sequence header failed at mono_chrome=1`）；31 段的某个子段尺寸落在库的界外，其中小于下限 16 段、超过上限 4 段、逐帧核对编码宽高时按 `LAYOUT` 拒 11 段（例 `sub-segment 0: the library refused the buffer layout: width = 5504 (SIZE_MAX)`）；4 段一帧的 tile 数超过 128。4 段 `error` 不是尺寸原因，是待查的解析缺陷：「全组 1,991 段」一节 `error` 三类里 Argon 的 18 段中含这四段，原因是 `tile_group.byte_alignment`、`feature_enabled`、`point_y_value` 与缺序列头各一种字段违规。把条件放宽到位深在段内变化、且各序列头都不是单色，36 段仍是 33 段 `unsupported` 与 3 段 `error`、没有 `ok`，名单里这一条因此空缺。位深变化与逐帧摘要的口径由单测 `av1-walk-test1357-subsegments` 与两段 libaom 的 `sizeup`、`sizedown` 覆盖。

在电脑上生成套件包：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-argon.txt -PackTo <输出目录>\vconf-smoke-argon
```

末行 `NEW-VCONF-SUITE: OK suites=4 entries=15 missing=0 ambiguous=0 nomd5=0 framemd5=4`；包内 `streams\` 下是十五份码流与四份逐帧清单，共 19 个文件、816,897 字节，包根另有清单 `suite.tsv`（16 行、2,487 字节），合计 20 个文件、819,384 字节。把 `<输出目录>\vconf-smoke-argon\` 整个拷到开发板的 `C:\rock5t\vconf\suite-smoke-argon\`，三个脚本与 `vconf-expect.txt` 的拷法同上一节。

经运行器上板时用同目录 `board-checks.psd1` 的切片 `argon-smoke`：先把套件目录与运行脚本、比对脚本、预期清单打成一个包，放进出包工作树的探针产物目录：

```
python -I tools\vconf\zip-vconf-suite.py --suite <输出目录>\vconf-smoke-argon --out <出包工作树>\mesa\tests\out\vconf\vconf-smoke-argon.zip
```

末行 `ZIP-VCONF: OK files=24 …`：套件目录的 20 个文件、三份脚本，加清单 `manifest.txt`（每个文件的 SHA-256、字节数与包内路径）。切片把包传到开发板、展开到 `C:\rock5t\tmp\vconf-smoke-argon\`，不写开关、不重启 GPU 设备，按缺省状态验证（前提由切片的 `Preflight` 读 `gpudiag video units` 与 `Parameters\VideoAv1` 核对 AV1 单元与开关均已启用、视频节点表正常，有一项不满足时判 `INVALID`），以驱动包根目录的 ARM64 `vdecprobe.exe` 运行下面两条命令（路径换成展开的目录），判据相同。时长预算 `Seconds = 270`（删去原先包含在 300 秒内的两次重启 GPU 设备，按 `run` 一步开发板实测 238 秒加其余步骤与余量）。

前提同上一节：缺省状态下运行（`Parameters\VideoAv1` 按驱动与 INF 缺省为 1，十一段 Argon 与四段 libaom 都在视频节点 2 上按需上电解码）。以管理员运行：

```
pwsh -NoProfile -File C:\rock5t\vconf\run-vconf.ps1 -Mode decode -Exe C:\rock5t\vconf\vdecprobe-arm64.exe -SuiteDir C:\rock5t\vconf\suite-smoke-argon -WorkDir C:\rock5t\vconf\run-smoke-argon
pwsh -NoProfile -File C:\rock5t\vconf\compare-vconf.ps1 -Results C:\rock5t\vconf\run-smoke-argon\results.tsv
```

判据：

- 运行脚本末行 `RUN-VCONF: DONE mode=decode ran=15 skipped=0 total=15 …`，退出码 0；`results.tsv` 16 行；没有 `timeout`、`crash`、`noline`、`missing`。
- 五段 `pass`（`test1115` 与 libaom 四段）：`CONF` 行的 `result=pass`，`md5=` 左右两边相同，即整段 MD5 与上游套件定义的 `result` 相同（来源表给 `-md5all`），逐段的上游值见下表。`CONF` 行 `frames=` 的前半是输出帧数，与表中 `output` 相同；后半是逐帧清单的行数，只有 libaom 的四段有清单（与 `output` 相同），其余十一段是 `-`。表中 `output` 的数与电脑上 `CONF-SCAN` 行的 `output=` 相同。
- 八段已知偏差 `fail`：输出帧数与表中 `output` 相同；整段 MD5 与上游 `result` 不同，与下面"已知偏差"一表登记的开发板读数相同。整段 MD5 与登记不同即判失败，变好或变坏都要重新判读后再改登记。
- 两段 `unsupported`：`test12259` 的原因写 `sequence header failed at mono_chrome=1`，`test1228` 写 `the library refused the buffer layout: width = 22 (SIZE_MIN)`；两段都不提交作业，与 `VideoAv1` 开关无关。
- 比对脚本末行 `COMPARE-VCONF: OK (no unexpected results)`，退出码 0：两段 `unsupported` 与八段已知偏差的 `fail` 在预期清单里，记 `known`；报告的 `notrun` 一列列出清单里其余的段（这一次的名单里没有这些段），不影响结论。
- 原样再运行一次时末行 `ran=0 skipped=15`，`results.tsv` 的字节不变。`argon-smoke` 每次先删旧目录、只运行一次，不判这一条；它由切片 `rerun` 判：同一个上传件展开到 `C:\rock5t\tmp\vconf-rerun\`，以 `-Suite AV1-ARGON-PROFILE0-CORE-ANNEX-B -Filter 'test1*'` 取名单里的四段（`test1115`、`test1056`、`test10803`、`test1228`，结论是一段 `pass`、两段已知偏差 `fail`、一段 `unsupported`，开发板上每段 0.1～1.1 秒），同一条命令运行两次。第一次末行 `ran` 等于 `total`、`skipped=0`、`parser=0`、`other=0`，`results.tsv` 的行数是 `total` 加表头一行；第二次末行 `ran=0`、`skipped` 等于第一次的 `total`、各结论计数为 0，`results.tsv` 的 SHA-256 与行数与第一次相同；两次的退出码都是 0。期望全部由第一次的读数推出，各段的结论由 `argon-smoke` 判，这一片不判。电脑上以扫描方式照同样两次运行的读数：第一次 `RUN-VCONF: DONE mode=scan ran=4 skipped=0 total=4 pass=3 fail=0 unsupported=1 parser=0 other=0`、5 行，第二次 `ran=0 skipped=4 total=4 pass=0 fail=0 unsupported=0 parser=0 other=0`，两次 SHA-256 相同。
- 切片另有 `lib` 一步：包里的 `vdecprobe.exe -scan -av1 -file <test8625.obu> -obu annexb -regs`（不建设备）的写表里，第 0 帧（`chroma_scaling_from_luma` 为 1）寄存器 `0x070` 一行写 `value=0x00008000`（色度乘数 0、亮度乘数 64、偏移 0，与 MPP 相同；硬件按寄存器算色度 scaling LUT 的下标，不看从亮度缩放的标志位），`CONF-SCAN` 行 `result=ok`。写 `0x00000000` 说明包里的探针是修复之前的寄存器库编的，整段 MD5 的结论不能用来判这次修复。

| 段 | `decode`/`output`（电脑扫描） | 上游 `result` |
|---|---|---|
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test7573` | 7/5 | `431064d49d1a7140f8bb020de8897fa3` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1115` | 1/1 | `fbb746a9e8e2c5697cff589cbe2d511c` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1056` | 6/7 | `9926dac43c849826ee484c01ba7038ec` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test2759_3214` | 12/13 | `2ec09ce9af231a35f70b0a73249727e9` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test10803` | 11/4 | `282db92909ceb9ddd7eb01b991bce540` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test8625` | 7/7 | `96e80912a506911023c8a63812a578d9` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test9228` | 7/10 | `e10765264a2a0f7e9dd0e180c37be9b2` |
| `AV1-ARGON-PROFILE0-NON-ANNEX-B/test33` | 6/8 | `cf8a35045229ac475ac89fdd9567d4d0` |
| `AV1-ARGON-PROFILE0-STRESS-ANNEX-B/test24115` | 30/30 | `a16668eba84e825847d526f5333fd7c7` |
| `AV1-ARGON-PROFILE0-NON-ANNEX-B/test12259` | 0/0，`unsupported` | `85f4eb40368c8b4d87abd5c158e33a8c` |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1228` | 0/1，`unsupported` | `1a1b226ae58178a1d12e0adb5bc04517` |
| `AV1-TEST-VECTORS/av1-1-b8-22-svc-L2T2` | 16/8 | `4d86bc8f55bae0ac0e688fb7fa2fe741` |
| `AV1-TEST-VECTORS/av1-1-b8-22-svc-L1T2` | 8/8 | `3987b4852874d3fba06999ee9b4d117c` |
| `AV1-TEST-VECTORS/av1-1-b8-03-sizeup` | 22/20 | `9fc474a2842a5632757e4e0cb7492ad4` |
| `AV1-TEST-VECTORS/av1-1-b8-03-sizedown` | 22/20 | `075252f55c207f437c412e0f45eb7b84` |

上表的 `decode`/`output` 与上游 `result` 取自电脑上对同一份套件包的扫描（十五段 13 段 `ok`、2 段 `unsupported`，比对末行 `COMPARE-VCONF: OK (no unexpected results)`）。

已知偏差：八段 Argon 在开发板上的整段 MD5 与上游 `result` 不同，原因是 VDPU981 解 AV1 时与规范不同的硬件行为（开发板实测：板上逐个解码帧的分块摘要与电脑上的参照解码器逐块比对）。八段里有五段（`test2759_3214`、`test9228`、`test8625`、`test10803`、`test24115`）的上游 `result` 是带胶片颗粒的整段摘要，判定用的就是带颗粒的那份：库把 `apply_grain` 写进寄存器 `0x01C` 的 bit7（与 mainline 的 `av1_apply_grain` 同位），主机 `-scan -regs` 对 `test8625` 第 0 帧读到 `value=0x084D79C1`，所以整段不符不能归到颗粒这一层。

- shear 参数无效的扭曲照样扭曲：规范 7.11.3.6 在 shear 参数无效时不做全局或局部扭曲，硬件仍按参数扭曲。
- 参考帧缩放时仍做全局扭曲：规范对缩放的参考帧不做全局扭曲。
- 色度越界取样：`test9228` 里 GOLDEN 参考上的 32×8 NEWMV 块，运动矢量指向参考帧下沿以外很远，板上 U 的预测为 0、V 低 2；规范要求按参考帧边缘复制取样。按对齐后的尺寸复制边缘的四种写法都不能复现板上的样值，是哪一级取样不夹边未核实。

参照解码器按前两条改写之后，`test2759_3214` 与 `test7573` 的全部解码帧与开发板相同；其余六段在改写之后仍有不符的块，没有逐类定性。库按规范写表，帧级写表与 MPP 逐项核过；扭曲与 GLOBALMV 的运动矢量候选由同一组参数推出，改写参数会改坏候选，库无法补偿。

逐块检视的参照由 libaom 的 `examples/inspect.c`（v3.15.3，`CONFIG_INSPECTION=1`、`CONFIG_ACCOUNTING=1`）给，但原件对 Argon 各段在第一帧就写 `Failed to decode frame.: Unspecified internal error`，同一份 `aomdec` 能整段解完。两处原因都在示例，不在码流：一是它没把附录 B 的状态告诉解码器（`common/video_reader.c` 的 `aom_video_reader_open` 对 OBU 文件固定 `obu_ctx.is_annexb = 1`，`inspect.c` 却按缺省的第 5 节建解码器，也没调 `aomdec` 调用的 `AV1D_SET_IS_ANNEXB` 控制），解码器于是把附录 B 的长度前缀当成 OBU 头解，返回 `AOM_CODEC_ERROR`；二是续接——一个时间单元里有多帧时 `read_frame()` 把剩余缓冲整个再交给解码器，解码器会在这个位置（帧单元长度前缀）再读一次时间单元长度前缀，第二个帧单元必然失败。`tools\vconf\inspect-annexb.patch` 补的就是这两处，不动 `ext-src` 也不动构建目录：把 `examples/inspect.c` 拷到工作树的 `tmp\` 下打上补丁，再按该构建目录 `build.ninja` 里 `inspect.exe` 那一行列出的 `.obj`（去掉原来的 `examples\inspect.c.obj`）与 `aom.lib` 一起交给 `cl /O2 /MD` 链接成另一个可执行文件；输入用原来的附录 B 码流，不必先转第 5 节。只发布第 5 节的那一段（`AV1-ARGON-PROFILE0-NON-ANNEX-B` 的 `test33`）仍然读不进来：读入侧对 OBU 文件固定按附录 B 切时间单元，要另改 `common\video_reader.c`；同一段没有附录 B 的副本（`profile0_core_special` 的同名文件解出的像素不同），所以按块统计的五段里 `test33` 缺读数。核对：补丁版对 `test7573`、`test1056`、`test10803`、`test8625`、`test9228`、`test24115` 解出 7、6、11、7、7、30 帧，与上表 `decode` 逐段相同，而补丁之前每段只有 3 字节的空 JSON。逐块的层用 `-mm`（motion_mode）、`-m`（mode）、`-r`（参考帧）、`-mv`（运动矢量）、`-bs`（块大小），统计单位是 4×4 单元。按块统计的读数（补丁版、整段）：`WARPED_CAUSAL` 单元 `test10803` 1196、`test2759_3214` 1376、`test24115` 前 3 帧 1,054,640（对 616,528 个 `SIMPLE_TRANSLATION`），`test7573`、`test1056`、`test8625`、`test9228` 为 0；`GLOBALMV` 单元 `test10803` 12,368、`test2759_3214` 8,528、`test1056` 1160、`test8625` 684、`test7573` 536、`test9228` 130。两条已定性的偏差（shear 参数无效时的扭曲、缩放参考帧上的全局扭曲）都落在这些单元上；其余六段"还有不符的块"先在 `WARPED_CAUSAL` 与 `GLOBALMV` 两类单元里找，不必整帧盲比。

预期清单把八段记 `fail`，切片按下表逐段核对输出帧数与整段 MD5：

| 段 | 输出帧 | 开发板整段 MD5 | 偏差 |
|---|---|---|---|
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test7573` | 5 | `e7eb1516d513024a99ce2894d42067d2` | 两种扭曲行为 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test2759_3214` | 13 | `eca639cae4bea2858d9a389f825a11ec` | 两种扭曲行为 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test9228` | 10 | `348d3531329fa6760c6610baab116c0e` | 两种扭曲行为与色度越界取样 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test1056` | 7 | `473b5508eb3497addb42868d14cac5d8` | 未逐类定性 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test10803` | 4 | `7eb4267570078d9eb9d778f17139f656` | 未逐类定性；有参考缩放与超分辨率 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B/test8625` | 7 | `06cf073db5ef3375f6fc6c8a60677df2` | 未逐类定性；有参考缩放与超分辨率 |
| `AV1-ARGON-PROFILE0-NON-ANNEX-B/test33` | 8 | `56e82a58123d6269db1e0fa99e3bafd1` | 未逐类定性 |
| `AV1-ARGON-PROFILE0-STRESS-ANNEX-B/test24115` | 30 | `2465b2545fad5334771d124dc7376e1c` | 未逐类定性；BILINEAR 插值 |

## 开发板短判据（旧格式与 JPEG）

十九段码流用来证明显式文件的读入、分帧与参照比较在开发板上与电脑上的扫描结论相同：在电脑上把它们连同参照与逐帧清单拷成一个套件包，再到开发板上以解码方式运行一次并对照入库的预期清单。名单是 `tools\vconf\vconf-smoke-legacy.txt`（每行 `<套件>/<段名>`，`#` 起到行尾是注释），生成套件包：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-legacy.txt -PackTo <输出目录>\vconf-smoke-legacy
```

末行 `NEW-VCONF-SUITE: OK suites=6 entries=19 missing=0 ambiguous=0 nomd5=0 framemd5=4`；包内 `streams\` 下是十九份码流与四份逐帧清单（MPEG 两类的码流按段名命名，扩展名为 `.m2v` 与 `.m4v`），`refs\` 下是十份参照 YUV，共 33 个文件、206,535,686 字节；包根另有清单 `suite.tsv`（二十行）。把 `<输出目录>\vconf-smoke-legacy\` 整个拷到开发板的 `C:\rock5t\vconf\legacy\`，把 `run-vconf.ps1`、`compare-vconf.ps1` 与 `vconf-expect.txt` 拷到 `C:\rock5t\vconf\`。

前提：缺省状态下运行（`Parameters\VideoLegacy` 与 `Parameters\VideoJpeg` 按驱动与 INF 缺省均为 1，VDPU121 与 rkjpegd 按需上电；`HwSch` 取缺省即可，硬件调度下视频节点照报）。以管理员运行：

```
pwsh -NoProfile -File C:\rock5t\vconf\run-vconf.ps1 -Mode decode -Exe C:\rock5t\vconf\vdecprobe-arm64.exe -SuiteDir C:\rock5t\vconf\legacy -WorkDir C:\rock5t\vconf\run-legacy
pwsh -NoProfile -File C:\rock5t\vconf\compare-vconf.ps1 -Results C:\rock5t\vconf\run-legacy\results.tsv
```

| 段（套件） | 情形 | 期望结论 | 期望 `frames=` |
|---|---|---|---|
| `tcela-6`（MPEG-2） | 帧图像，I、P、B 重排 | `pass` | `4/4` |
| `sony-ct3`（MPEG-2） | 场图像对与 `repeat_first_field`，10 张图 7 帧 | `pass` | `7/7` |
| `tcela-8`（MPEG-2） | 全是场图像，8 张图 4 帧 | `pass` | `4/4` |
| `MEI`（MPEG-2） | MPEG-1 语法（`codec=mpeg1`） | `pass` | `4/4` |
| `tcela-18`（MPEG-2） | MPEG-1 的 D 图像 | `unsupported` | — |
| `att`（MPEG-2） | 32×32，小于下限 48 | `unsupported` | — |
| `a1ge12_asp_L1`（MPEG-4 ASP） | 四分之一像素，I 与 B-VOP | `pass` | `101/101` |
| `vcon_ge_1_asp_l4`（MPEG-4 ASP） | 隔行，1920×1088，B-VOP | `pass`（参照已改为参考软件，见下；FFmpeg 参照下曾记 `fail`） | `41/41` |
| `vcon-asp5L0`（MPEG-4 ASP） | GMC 与 S-VOP | `unsupported` | — |
| `ti_vga`（MPEG-4 SP） | 数据分割 | `unsupported` | — |
| `vp80-00-comprehensive-001`（VP8） | 整段摘要与逐帧清单都对 | `pass` | `29/29` |
| `vp80-00-comprehensive-018`（VP8） | 第 0 帧不显示 | `pass` | `28/28` |
| `vp80-00-comprehensive-006`（VP8） | 奇数尺寸 175×143 | `pass` | `48/48` |
| `vp80-05-sharpness-1443`（VP8） | 1920×96 的宽幅 | `pass` | `8/8` |
| `ticket267`（JPEG） | 4:2:2，DRI 10（与内置向量同一文件） | `pass` | `1/1` |
| `pixel-1280x720-yuv444`（JPEG） | 4:4:4 | `pass` | `1/1` |
| `truncated_exif_dpi`（JPEG） | 480×640 4:2:0，DRI 30 | `pass` | `1/1` |
| `A1`（JPEG-T83） | 4 分量 | `unsupported` | — |
| `black-6000x6000`（JPEG） | 宽高大于 4096 | `unsupported` | — |

期望帧数的出处是 `ffref-list.tsv` 与 `vp8-expect.tsv`（每个套件的段名与参照在手，清单的 `ref` 列给出参照的路径）；VP8 四段的整段摘要取清单的 `md5all` 列，与上游 `result` 相同。

判据：

- 期望 `pass` 的十三段：MPEG 两类的 `INFO` 行里"超出块和容差的块数"为 0（门槛与内置向量的 MPEG 各组相同，每样本 2，按 16×16 亮度块与 8×8 色度块的样本和判）；VP8 的每帧 MD5 与清单相同、`md5=` 斜杠两边相同；JPEG 的亮度与色度 PSNR 都不低于 40 dB（`VPJ_PSNR_MIN`）。MPEG 两类与 JPEG 的逐位相同帧数、fluster 违例数与最大偏差只记读数。
- 期望 `unsupported` 的六段：结论与电脑上 `-scan` 相同，原因行写出字段与取值，不提交作业。
- `vcon_ge_1_asp_l4`（隔行 B-VOP；偏的曾是参照一侧的场 direct）：按参考软件的参照判 `pass`，判法是 41 个 VOP 全部解出（`frames=41/41`）、逐帧比对没有超差块（开发板读数 0 / 1003680，最大每样本差 2）。换参照之前按 FFmpeg 的参照记 `fail`，那时的读数是 `first_bad` 为 1、第一张超差帧里超差的块少于 100（52 / 24480）。口径与切片相同：亮度 16×16 块、色度 8×8 块的样本和之差超过每样本 2 倍（亮度 512、色度 128）。按这个口径，参考软件对 FFmpeg 在输出帧 1 上有 52 个块超差（亮度 50、色度 2，最大一块的块和之差 945，全段 2902 / 1003680），开发板对 FFmpeg 是 2899 / 1003680 块，帧 1 的 52 块坐标与参考软件逐个相同，这 52 块上开发板与参考软件的块和之差最多 6、24 块相同、47 块不超过 2。所以这一段不是硬件缺陷：开发板与参考软件一致，偏的是 FFmpeg 的场 direct（`libavcodec\mpeg4video.c` 的 `ff_mpeg4_set_direct_mv` 把竖直差值 `my` 以场单位加到已缩放的场矢量上，参考软件按帧半像素加）。预期清单里没有它的 `fail` 行。B-VOP 不作参考所以不扩散，I、P 五帧每样本差不过 2。场 direct 的矢量由硬件按三个时间比值推导，库写的比值、隔行位与顶场优先位与 MPP 的 `hal_m4vd_vdpu1.c` 逐项相同。读数、口径与做法见下文的「场 direct 的参照」。
- 运行脚本末行 `RUN-VCONF: DONE mode=decode ran=19 skipped=0 total=19 pass=13 fail=0 unsupported=6 parser=0 other=0`（参照换成参考软件之前这一行是 `pass=12 fail=1`），退出码 0（各段结论交给比对脚本）；`results.tsv` 二十行；没有 `timeout`、`crash`、`noline`、`missing`。
- 比对末行 `COMPARE-VCONF: OK (no unexpected results)`：六段 `unsupported` 在清单里记 `known`；`vcon_ge_1_asp_l4` 这一段按 `pass` 与 `frames=41/41` 判，清单里不再有它的 `fail` 行。
- 解码方式下的 `fail` 是解码问题的发现，不是这三个脚本的缺陷：记下 `first_bad` 与 `INFO` 行，用 `-save` 再运行一次取回错帧与同序号的参照帧，按[设计](design.md)「运行脚本与预期清单」的判读次序处理。
- `att` 在解码方式下的原因是 `sub-segment 0: vcodec_vdpu121_layout refused 32x32 (SIZE)`：探针在找适配器之前按 VDPU121 的布局核每个子段的宽高（[设计](design.md)「结果分类」），与扫描的原因 `picture 0: vcodec_mpeg2_build refused pic.width = 32 (SIZE)` 字面不同、结论相同。电脑上 `vdecprobe.exe -mpeg2 -file att.m2v` 即得这一行，末行 `RESULT pass=0 fail=0 exit=0`。

场 direct 的参照：ISO/IEC 14496-5:2001 Amd 5:2004 的参考软件（Microsoft v2.5，来源与编法见本机 `tools-dl\iso-14496-5-dl\SOURCE.md`、`tools-dl\iso-mpeg4-ref-build\`；本机解出的整段 I420 在 `ext-src\vconf-legacy-isoref\MPEG4_VIDEO-AdvancedSimpleProfile\`，30 段 ASP 全建，帧数与 `ffref-list.tsv` 的 `frames` 逐段相同）是这一段现在的参照。判它比 FFmpeg 可信的读数（口径同切片：亮度 16×16 块、色度 8×8 块的样本和之差超过每样本 2 倍）：参考软件与 FFmpeg 在输出帧 1 上都有 52 个块超差、坐标逐个相同（亮度 50、色度 2，最大一块的块和之差 945），全段参考软件对 FFmpeg 是 2902 / 1003680 块、开发板对 FFmpeg 是 2899 / 1003680 块（开发板实测），两者最大每样本差同为 89；这 52 块上开发板与参考软件的块和之差最多 6、24 块相同、47 块不超过 2，最大单块 945 两边一样——**开发板复现的是参考软件，FFmpeg 的场 direct 是偏的一侧**。差在缩放单位：`libavcodec\mpeg4video.c` 的 `ff_mpeg4_set_direct_mv` 把直接模式的竖直差值 `my` 以场单位加到已经缩放的场矢量上（场时间 `pp_field_time`、`pb_field_time` 在 `mpeg4videodec.c` 的 `decode_vop` 里乘过 2），参考软件 `sys\mc.cpp` 的 `motionCompDirectMode` 按帧半像素加、向零截断，再在取场行时压到「偶帧行 + 半场行」；把参考软件这一步换成 FFmpeg 的粒度，41 帧的输出与 FFmpeg 的差从最大 89 降到 2，另两处（取共位的哪个场矢量也是 `motionCompDirectMode`，场色度是 `motionCompFieldUV`）两边逐位等价。早先「ISO 与 FFmpeg 每帧 700～1380 个宏块大面积不一致」的读数用的是「16×16 块内每样本最大差 > 2」的像素口径（本机旧比对脚本按这个数），不是块和口径、也不是本项目的判据；同一个块和口径下两个套件其余 32 段最多 61 块（`vcon_a1ge_10_asp_l3`，与 `SOURCE.md` 的反变换敏感列同批段，是 IDCT 舍入），sprite 段硬件不解、不在范围里，**范围只这一段**。查过的地方：`ext-src`、`docs\external` 与 `tools-dl` 里没有比 Amd 5（2004）更新的参考实现；fluster 的四个 MPEG-4 套件一条期望 MD5 都不带（`ext-src\fluster\test_suites\mpeg4v\*.json` 的 `result` 全空），MPEG-4 的一致性判定只有按像素对参照 YUV 比。14496-2 与 14496-5 的勘误看参考软件自带的更新记录：`update-021205.txt:29` 的 VP 4.18（四分之一像素下 GMC 的矢量范围被除以 2）、`update-021205.txt:30` 的 VP 4.19（隔行 direct 的 TRD、TRB 未含 Tframe）、`update-040207.txt:15` 按 DCOR1:2004 修正隔行 FGS，本机编的 v2.5（040207）已含这些修正；`update-980102.txt:198,203` 另自述 direct 模式有两套实现、只测过隔行那套。参照的落地：`tools\vconf\vconf-sources.psd1:55` 的 `YuvRef` 已指到 `vconf-legacy-isoref\MPEG4_VIDEO-AdvancedSimpleProfile`，探针的 `-yuvref` 与运行脚本的 `ref` 列都不用改；SimpleProfile 不换（`nok_720p` 参考软件解不出、另两段是 unsupported）。复测命令：`vdecprobe.exe -mpeg4 -file <码流> -yuvref <参照>.yuv -save <目录>`，`<目录>` 下是 `<段名>-<VOP 序号>-f1.nv12` 与 `<段名>-<VOP 序号>-ref-f1.nv12`（NV12，只保存第一张超差帧）；参考软件这一侧用 `mpeg4ref_dec-x86.exe <码流> <输出前缀> 1920 1088` 一次解出整段 `<输出前缀>.yuv`，再按输出次序取第 1 帧（没有单帧开关）。

经运行器上板时用同目录 `board-checks.psd1` 的切片 `legacy-smoke`：先把套件目录与三份脚本打成一个包，放进出包工作树的探针产物目录：

```
python -I tools\vconf\zip-vconf-suite.py --suite <输出目录>\vconf-smoke-legacy --out <出包工作树>\mesa\tests\out\vconf\vconf-smoke-legacy.zip
```

末行 `ZIP-VCONF: OK files=38 bytes=129419314 …`：套件目录的 33 个文件与 `suite.tsv`、三份脚本，加清单 `manifest.txt`。切片把包传到开发板、展开到 `C:\rock5t\tmp\vconf-smoke-legacy\`，不写开关、不重启 GPU 设备，按缺省状态验证（前提由切片的 `Preflight` 读 `gpudiag video units` 与 `Parameters\VideoLegacy`、`VideoJpeg` 核对两个单元与开关均已启用、视频节点表正常，有一项不满足时判 `INVALID`），以驱动包根目录的 ARM64 `vdecprobe.exe` 运行上面两条命令（路径换成展开的目录）。时长预算 `Seconds = 120`（按开发板实测切片步骤 105.8 秒与 109.5 秒）。切片比上面的手工步骤多三项：运行前后各一次 `gpudiag.ps1 state`，核 VDPU121 与 rkjpegd 都有节点、运行后两个单元的在途作业最大值不为 0；`-mpeg2`、`-mpeg1`、`-mpeg4`、`-vp8`、`-jpeg -jpegreject` 五组内置向量的基线各运行一次，`fail=0` 且 `pass` 不为 0；五组与逐段运行的内核日志没有 E 行、页错误、超时恢复与 `engine reset (` 行。逐段的期望写在切片的 `decoded` 与 `refused` 两张表里，与上表相同。

开发板实测：未运行。这一段的上板在全部改动并入之后进行，读数写进"验证记录"。

## 开发板短判据（D3D11 后端）

同一个套件包在开发板上依次以直通方式（`decode`）与经 D3D11 视频接口（`d3d11`）运行，逐段比两份结果，证明 `-via d3d11` 的帧循环与后端在本驱动上与直通方式结论相同。两个包：`tools\vconf\vconf-smoke.txt` 的十二段（[开发板短判据](#开发板短判据)），与补充名单 `tools\vconf\vconf-smoke-via.txt` 的八段（HEVC 子段换尺寸与一致性窗口、H.264 场编码与 MBAFF、VP9 环路滤波增量与帧间换尺寸、AV1 10 位与胶片颗粒，每段一条共用帧循环的规则，名单里逐行注释）。生成两个包：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke.txt -PackTo <输出目录>\vconf-smoke
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-via.txt -PackTo <输出目录>\vconf-via
```

末行依次 `NEW-VCONF-SUITE: OK suites=6 entries=12 missing=0 …` 与 `NEW-VCONF-SUITE: OK suites=4 entries=8 missing=0 ambiguous=0 nomd5=0 framemd5=4`。

判据写成切片 `VID-TEST-CONF:d3d11-smoke`（同目录 `board-checks.psd1`），在开发板上运行，不出画面；不写开关、不重启 GPU 设备，按缺省状态验证（`Parameters\VideoEnable`、`VideoAv1` 与适配器键 `VideoDecodeH264`、`VideoDecodeHevc` 均按驱动缺省与测试板装包时补写的值启用，前提由切片的 `Preflight` 读 `gpudiag video units` 与这四项开关核对，不满足时判 `INVALID`）。时长预算 `Seconds = 120`（开发板实测 93.6 秒）。两个包各以两种方式运行（四条）：

```
pwsh -NoProfile -File <包>\run-vconf.ps1 -Mode decode -Exe <驱动包>\vdecprobe.exe -SuiteDir <包>\suite -WorkDir <包>\run-decode
pwsh -NoProfile -File <包>\run-vconf.ps1 -Mode d3d11 -Exe <驱动包>\vdecprobe.exe -SuiteDir <包>\suite -WorkDir <包>\run-d3d11
```

判据：

- 十二段一包两种方式的末行都是 `… ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0`（`PICSIZE_B_Bossen_1` 与 `av1-1-b10-24-monochrome` 是 `unsupported`）；八段一包两种方式都是 `… ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0`。没有 `timeout`、`crash`、`noline`、`missing`。
- 同一个包的 `decode` 与 `d3d11` 两份 `results.tsv` 逐段比：`decode` 一方 `pass` 的段 `result`、`frames`、`md5` 三列都相同，`decode` 一方不是 `pass` 的段 `result` 相同（[设计](design.md)的"直通方式与后端方式的对照"）；二十段都相同（切片的 `pair` 一步，末行 `PAIR DONE same=20 diff=0`）。
- 两份 `d3d11` 结果各过一遍比对脚本（同一份预期清单），末行 `COMPARE-VCONF: OK (no unexpected results)`。
- D3D11 各组不变：`vdecprobe.exe -d3d11dec` 与 `-d3d11caps` 各运行一次，`fail=0`、`exit=0`。
- 四条运行与 `-d3d11dec` 期间内核日志没有错误级的行、页错误与超时恢复，也没有 `engine reset (` 行。
- `d3d11` 一方 `fail` 或 `error` 而 `decode` 一方 `pass`：是经 D3D11 解码的问题的发现，归 D3D11 视频接口的实现，不是运行脚本或帧循环的缺陷。记下 `first_bad` 与原因，按日志 `logs\<套件>\<段名>.txt` 开头的命令行加 `-save <目录>` 单独运行这一段，取回错帧。

开发板实测（驱动包 `30.0.1208.413`，整片 93.6 秒）：

- 四条运行的末行与判据相同：十二段一包两种方式都是 `pass=10 fail=0 unsupported=2 parser=0 other=0`，八段一包两种方式都是 `pass=8 fail=0 unsupported=0 parser=0 other=0`；两份比对都是 `COMPARE-VCONF: OK (no unexpected results)`。
- D3D11 各组：`-d3d11dec` 为 `RESULT pass=25 fail=0 exit=0`，`-d3d11caps` 为 `RESULT pass=17 fail=0 exit=0`；四条运行与 `-d3d11dec` 的内核日志干净。
- 逐段对照：十八段 `pass` 与 `av1-1-b10-24-monochrome` 三列都相同。`PICSIZE_B_Bossen_1` 两种方式都是 `unsupported`、`frames=0/-`，只有摘要栏不同：直通方式写空串的 MD5（`d41d8cd98f00b204e9800998ecf8427e`），后端写 `-`，后端的原因是 `sub 0: CreateVideoDecoder(HEVC Main NV12 8440x1056, ConfigBitstreamRaw=1) returned 0x80070057`。首轮 `pair` 按三列比，记了这一段 `diff`；按上面的判据（直通方式不是 `pass` 的段只比结论）改过之后用同一份结果演练为 `PAIR DONE same=20 diff=0`，复跑（驱动包 `30.0.1208.428`）为 `PAIR DONE same=20 diff=0`，整片 PASS，读数见"验证记录"。

## 开发板短判据（D3D12 后端）

与 D3D11 后端同两个套件包（`vconf-smoke.txt` 的十二段与 `vconf-smoke-via.txt` 的八段），同一个驱动包上依次以直通方式（`decode`）与经 D3D12 视频接口（`d3d12`）运行，逐段比两份结果，证明 `-via d3d12` 的帧循环与后端在本驱动上与直通方式结论相同。D3D12 用户态驱动缺省打开，不设环境变量。

判据写成切片 `VID-TEST-CONF:d3d12-smoke`（同目录 `board-checks.psd1`），在开发板上运行，不出画面；不写开关、不重启 GPU 设备，按缺省状态验证（`Parameters\VideoEnable`、`VideoAv1` 与适配器键 `VideoDecodeH264`、`VideoDecodeHevc` 均按驱动缺省与测试板装包时补写的值启用，前提由切片的 `Preflight` 读 `gpudiag video units` 与这四项开关核对，不满足时判 `INVALID`）。时长预算 `Seconds = 120`（开发板实测 97.5 秒，不再按 180 秒粗估）。两个包各以两种方式运行（四条）：

```
pwsh -NoProfile -File <包>\run-vconf.ps1 -Mode decode -Exe <驱动包>\vdecprobe.exe -SuiteDir <包>\suite -WorkDir <包>\run-decode
pwsh -NoProfile -File <包>\run-vconf.ps1 -Mode d3d12 -Exe <驱动包>\d3d12probe.exe -SuiteDir <包>\suite -WorkDir <包>\run-d3d12
```

判据：

- 十二段一包两种方式的末行都是 `… ran=12 skipped=0 total=12 pass=10 fail=0 unsupported=2 parser=0 other=0`；八段一包两种方式都是 `… ran=8 skipped=0 total=8 pass=8 fail=0 unsupported=0 parser=0 other=0`。没有 `timeout`、`crash`、`noline`、`missing`。
- 同一个包的 `decode` 与 `d3d12` 两份 `results.tsv` 逐段比，规则与 D3D11 后端相同（`decode` 一方 `pass` 的段三列相同，不是 `pass` 的段只比 `result`）；二十段都相同（切片的 `pair` 一步，末行 `PAIR DONE same=20 diff=0`）。
- 两份 `d3d12` 结果各过一遍比对脚本，末行 `COMPARE-VCONF: OK (no unexpected results)`。
- 二十段的日志都有 `INFO <段名>: via d3d12 adapter "RK3588 Mali-G610 GPU" … this-driver=1`（取的是本驱动的适配器；切片的 `adapter` 一步，末行 `ADAPTER DONE own=20 other=0`）。
- D3D12 视频各组不变：`d3d12probe.exe -vcaps` 与 `-vdec` 各运行一次，`fail=0`、`exit=0`；`-vpure` 为 `RESULT pass=22 fail=0 exit=0`。
- 四条运行与 `-vdec` 期间内核日志没有错误级的行、页错误与超时恢复，也没有 `engine reset (` 行。
- `d3d12` 一方 `fail` 或 `error` 而 `decode` 一方 `pass`：是经 D3D12 解码的问题的发现，归 D3D12 视频解码的实现，不是运行脚本或帧循环的缺陷。记下 `first_bad` 与原因，按日志开头的命令行加 `-save <目录>` 单独运行这一段，取回错帧。

开发板实测（驱动包 `30.0.1208.532`，整片 97.5 秒）：

- 四条运行的末行与判据相同：十二段一包两种方式都是 `pass=10 fail=0 unsupported=2 parser=0 other=0`，八段一包两种方式都是 `pass=8 fail=0 unsupported=0 parser=0 other=0`；两份比对都是 `COMPARE-VCONF: OK (no unexpected results)`。
- 两段 `unsupported` 经 D3D12 的原因：`PICSIZE_B_Bossen_1` 是 `sub 0: HEVC Main NV12 8440x1056: DECODE_SUPPORT SupportFlags=0x0 ConfigurationFlags=0x0 DecodeTier=0 (not SUPPORTED)`（驱动在能力查询里就不报这个尺寸，不建对象）；`av1-1-b10-24-monochrome` 与直通方式相同，停在建段（`sequence header failed at mono_chrome=1`）。
- 逐段对照 `PAIR DONE same=20 diff=0`；二十段都取本驱动的适配器（`ADAPTER DONE own=20 other=0`）。
- D3D12 视频各组：`-vcaps` 为 `RESULT pass=16 fail=0 exit=0 skip=0`，`-vdec` 为 `RESULT pass=15 fail=0 exit=0 skip=1`，`-vpure` 为 `RESULT pass=22 fail=0 exit=0 skip=0`；四条运行与 `-vdec` 的内核日志干净，没有 `engine reset (` 行。

## 电脑扫描读数

扫描读 `extracted\` 里解出的码流，不读压缩包；输出只到 `tmp\`。H.264 一支按 JVT 全组（205 段）取，另三种格式仍取原来的三个套件（HEVC 147、VP9 28、AV1 20）。JVT 全组的码流分散在子目录里，`extracted\*\*` 的通配取不全，必须用 `-Recurse`：

```
$o='<输出目录>'; $x='mesa\tests\out\x64\vdecprobe.exe'; $e='ext-src'
$h=@(Get-ChildItem "$e\jvt-conformance-full\extracted" -Recurse -File -Include *.264,*.h264,*.jsv,*.avc,*.jvt,*.26l | Sort-Object FullName)
$sets=@(
  @{G='-h264'; F=$h},
  @{G='-hevc'; F=@(Get-ChildItem "$e\jctvc-conformance\extracted\*\*" -Include *.bit,*.bin)},
  @{G='-vp9';  F=@(Get-ChildItem "$e\libvpx-vectors\*.webm","$e\libvpx-vp9-resize\*.webm","$e\libvpx-vp9-resize\*.ivf")},
  @{G='-av1';  F=@(Get-ChildItem "$e\aom-test-data\*.ivf","$e\aom-av1-vectors\*.ivf")})
& { foreach ($s in $sets) { foreach ($f in $s.F) { & $x -scan $s.G -file $f.FullName } } } *> "$o\scan-all.txt"
Select-String -Path "$o\scan-all.txt" -Pattern '^CONF-SCAN ' | ForEach-Object { $_.Line } | Set-Content -Encoding utf8NoBOM "$o\scan.txt"
```

| 格式 | `ok` | `unsupported` | `parser` | `error` | 合计 |
|---|---|---|---|---|---|
| H.264 | 175 | 30 | 0 | 0 | 205 |
| HEVC | 144 | 3 | 0 | 0 | 147 |
| VP9 | 28 | 0 | 0 | 0 | 28 |
| AV1 | 18 | 2 | 0 | 0 | 20 |
| 合计 | 365 | 35 | 0 | 0 | 400 |

上表是四种格式各自那一批码流的读数，其中的 VP9 28 段不含 `libvpx-vp9-full` 下的 `vp90-2-14-*`。后者的读数取三个套件的重新运行（命令见「全组 904 段」一节，带 `-Suite JCT-VC-HEVC_V1,VP9-TEST-VECTORS,VP9-TEST-VECTORS-HIGH`）：WebM 拆包改动之前末行 `RUN-VCONF: DONE mode=scan ran=458 skipped=0 total=458 pass=363 fail=0 unsupported=70 parser=3 other=22`，拆包按「簇时间戳加块内时间戳」排帧之后 `RUN-VCONF: DONE mode=scan ran=458 skipped=0 total=458 pass=385 fail=0 unsupported=70 parser=3 other=0`，子层非参考图进 DPB 与 POC 按第 8.3.1 节推之后 `RUN-VCONF: DONE mode=scan ran=458 skipped=0 total=458 pass=388 fail=0 unsupported=70 parser=0 other=0`。最后一版与开工基线的 `results.tsv` 去掉 `seconds` 列之后有 25 行不同：22 行是 `vp90-2-14-*`（拆包），3 行是 `NUT_A_ericsson_5`、`SLPPLP_A_VIDYO_2`、`VPSID_A_VIDYO_2`（`parser` 改 `ok`，原因消失）；`POC_A_Bossen_3` 与其余 17 段多簇 WebM 的行不变。

单色（4:0:0）与 10 位这两类四段另有解码探针的专组：`vdecprobe.exe -h264conf <目录>`（目录下按段名分
`HPCAMOLQ_BRCM_B`、`HPCVMOLQ_BRCM_B`、`FREH10-1`、`FREH10-2` 四个子目录），每段一行 `TEST h264conf-<段名>`，
寄存器库接住这两类之后从 SKIP 变成 PASS；组与行形的说明见[解码探针的测试](../vdecprobe/testing.md)。

H.264 的 30 段 `unsupported` 按原因归类（同一原因的行逐字相同；片组三行的错误位置各不相同，按位置分行）：

| 原因 | 段 |
|---|---|
| `frame 0: decode picture refused chroma_format_idc=2 (VPH_ERR_UNSUPPORTED)`（4:2:2） | `FREXT1_TANDBERG_A`、`FREXT2_TANDBERG_A`、`FREXT3_TANDBERG_A`、`Hi422FR1_SONY_A`、`Hi422FR2_SONY_A`、`Hi422FR3_SONY_A`、`Hi422FR4_SONY_A`、`Hi422FR6_SONY_A`、`Hi422FR7_SONY_A`、`Hi422FR8_SONY_A`、`Hi422FR9_SONY_A`、`Hi422FR10_SONY_B`、`Hi422FR11_SONY_B`、`Hi422FR12_SONY_B`、`Hi422FR13_SONY_B`、`Hi422FR14_SONY_B`、`Hi422FR15_SONY_B`、`Hi422FREXT16_SONY_A`、`Hi422FREXT17_SONY_A`、`Hi422FREXT18_SONY_A`、`Hi422FREXT19_SONY_A` |
| `frame 0: decode picture refused chroma_format_idc=0 (VPH_ERR_UNSUPPORTED)`（4:0:0） | `HPCAMOLQ_BRCM_B`、`HPCVMOLQ_BRCM_B` |
| `frame 0: decode picture refused bit_depth_luma_minus8=2 (VPH_ERR_UNSUPPORTED)`（10 位） | `WB_10bit_QP21_1920x1088`、`WB_10bit_QP21_I-Only_1920x1088` |
| `slice_header=138 at decode index 0 (parser code 4)`（片组，`num_slice_groups_minus1` 非 0） | `FM1_BT_B` |
| `slice_header=93873 at decode index 0 (parser code 4)`（同上） | `FM1_FT_E` |
| `slice_header=26 at decode index 0 (parser code 4)`（同上） | `FM2_SVA_C` |
| `slice_type=3 at decode index 0 (parser code 4)`（SP 片） | `sp1_bt_a`、`sp2_bt_b` |

另三种格式的 5 段 `unsupported`：

| 段名 | 原因 |
|---|---|
| `PICSIZE_A_Bossen_1` | `layout refused height=8440 (SIZE_MAX)` |
| `PICSIZE_B_Bossen_1` | `layout refused width=8440 (SIZE_MAX)` |
| `TSUNEQBD_A_MAIN10_Technicolor_2` | `library refused bit_depth_chroma_minus8=1 (BIT_DEPTH)` |
| `av1-1-b8-24-monochrome` | `ext-src\aom-av1-vectors\av1-1-b8-24-monochrome.ivf: sequence header failed at mono_chrome=1` |
| `av1-1-b10-24-monochrome` | `ext-src\aom-av1-vectors\av1-1-b10-24-monochrome.ivf: sequence header failed at mono_chrome=1` |

`parser` 的原来三段都是 AV1 的增强层码流（`av1-1-b8-22-svc-L1T2`、`L2T1`、`L2T2`），原因是 `unit 0: tile group without a frame header`：增强层的 OBU 被跳过之后，空域层的 tile 组前面没有本层的帧头。现在按 5.3.1 的 `drop_obu()` 丢弃操作点 0 里没有的 OBU，三段都是 `ok`（`decode`/`output` 依次 8/8、16/8、16/8，另写一行 `INFO  av1: …OBU(s) dropped`）。

HEVC 的三段（`NUT_A_ericsson_5`、`SLPPLP_A_VIDYO_2`、`VPSID_A_VIDYO_2`）原来是 `parser`，原因是探针把子层非参考图挡在 DPB 之外：这三段的第 3 张是更高子层的 `TSA_N`，它要的参考是一张 SLNR 图（分别是 POC 10 与 POC 2），探针按 8.1.3 第 4 步让当前图一律进 DPB 之后三段都是 `ok`，`frames` 依次 34/34、33/33、33/33。`POC_A_Bossen_3` 仍是 `ok`（5/5），它的 POC 与第 8.3.1 节逐张相同（见 [vdecprobe/design.md](../vdecprobe/design.md)「POC（第 8.3.1 节）」）。

H.264 原来记 `error` 的五段是探针自身的三处缺陷，修复之后三段 `ok`、两段按 `unsupported` 登记：

| 段名 | 原来的原因 | 根因 | 现状 |
|---|---|---|---|
| `CABAST3_Sony_E` | `frame 1: decode picture returned 2` | 解图的入口要求同一图像各片的 `slice_type` 相同；这一段每张图由多个片型组成，第 2 张的四个片依次是 I、P、I、P | `ok`（25/25） |
| `CABASTBR3_Sony_B` | `frame 1: decode picture returned 2` | 同上 | `ok`（25/25） |
| `CVFC1_Sony_C` | `library refused output.stride=320 (STRIDE)` | 扫描按裁剪后的宽 300 算表面行距（320），库按编码宽 352 核对，要求行距不小于 align(352, 64) = 384 | `ok`（50/50） |
| `FM1_BT_B` | `pic_parameter_set_rbsp=36 at decode index 0 (parser code 2)` | 片组的 PPS 语法漏了 `slice_group_map_type` 为 1 的分支，该类型的 PPS 里没有额外的语法元素，读到 1 当成不合语法 | `unsupported`（片组） |
| `FM1_FT_E` | `pic_parameter_set_rbsp=93864 at decode index 0 (parser code 2)` | 同上 | `unsupported`（片组） |

依据：

- 同一图像各片的 `slice_type` 可以不同：第 7.4.3 节只要求 `slice_type` 落在 5～9 时其余各片取同值或该值减 5；第 7.4.1.2.4 节判新图像的各条不含片类型。参考解码器按第一片填图一级的字段、逐片按自己的片类型解释。
- 表面行距与对齐高度按编码尺寸核对：库由 `wFrameWidthInMbsMinus1` 与 `wFrameHeightInMbsMinus1` 得出编码宽高，硬件按 SPS 的宏块数写满整帧，表面偏小时写到表面之外；裁剪后的可见尺寸只用于读数行。
- 片组的语法按第 7.3.2.2 节：`slice_group_map_type` 为 1 时 PPS 里没有额外的字段。写表里没有切片组表，参考解码器 MPP 对 `num_slice_groups_minus1` 不为 0 的 PPS 直接拒绝，因此这两段按 `unsupported` 登记。

与按库的能力表推得的读数有一处不同：`TSUNEQBD_A_MAIN10_Technicolor_2` 的亮度 10 位、色度 8 位，按亮度看是 Main10，按色度看是 Main，两个位深不同，库按 `BIT_DEPTH` 拒绝，因此记 `unsupported`。

接上参考标记、跳号与输出过程之后，H.264 的读数变了两类。第一类原来记 `parser` 的十七段现在全部 `ok`（片头解析在 `slice_header` 上返回状态码 5，原因写的是片头而不是参考标记）：`MR1_BT_A` 62、`MR2_MW_A`、`MR2_TANDBERG_E`、`MR3_TANDBERG_B`、`MR4_TANDBERG_C`、`MR5_TANDBERG_C` 各 300、`HCBP1_HHI_A`、`HCBP2_HHI_A`、`HCHP1_HHI_B`、`HCHP2_HHI_A`、`HCMP1_HHI_A` 各 250、`FRExt_MMCO4_Sony_B` 60、`FRExt2_Panasonic` 22、`MR6_BT_B` 120、`MR7_BT_B` 66、`MR8_BT_B` 116、`MR9_BT_B` 64（`decode=` 与 `output=` 同时给出，场编码段按主编码图像数计）。第二类是 SP、SI 两段：原因从 `slice_header=…` 改为 `slice_type=3`，结论仍是 `unsupported`。片头解析现在没有一段失败。

跳号生成的不存在帧在扫描里另写一行合计：`MR3_TANDBERG_B` 为 278，`MR4_TANDBERG_C` 与 `MR5_TANDBERG_C` 各 154；其余 202 段没有不存在帧，不写这一行。

HEVC 原来三段都在参考集推导上失败：探针按 H.265 第 8.3.2 节标长期参考、按图移除，DPB 按 16 项模拟（[vdecprobe/design.md](../vdecprobe/design.md)"HEVC 的 DPB 与参考图像标记"），`NUT_A_ericsson_5`、`SLPPLP_A_VIDYO_2`、`VPSID_A_VIDYO_2` 的"用于本帧"的图在探针模拟的 DPB 里找不到，原因是上一段说的子层非参考图没有进 DPB；改动之后三段都是 `ok`。剩下的三段 `parser` 是 AV1 的增强层码流：`temporal_id` 或 `spatial_id` 不为 0 的 OBU 被跳过，输出帧数为 0，`tile` 组前面没有本层帧头。它们不是库的拒绝，归 `parser`。

### 全组 1,991 段

`ext-src` 里十个套件的全部 1,991 段由三个工具脚本运行（扫描方式不访问 GPU、无需管理员，每段一个进程、串行）：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -OutDir <输出目录>
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode scan -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteDir <输出目录> -WorkDir <工作目录>
```

| 套件 | `ok` | `unsupported` | `parser` | `error` | 合计 |
|---|---|---|---|---|---|
| `JVT-AVC_V1` | 130 | 5 | 0 | 0 | 135 |
| `JVT-FR-EXT` | 44 | 25 | 0 | 0 | 69 |
| `JCT-VC-HEVC_V1` | 144 | 3 | 0 | 0 | 147 |
| `VP9-TEST-VECTORS` | 243 | 62 | 0 | 0 | 305 |
| `VP9-TEST-VECTORS-HIGH` | 1 | 5 | 0 | 0 | 6 |
| `AV1-TEST-VECTORS` | 208 | 34 | 0 | 0 | 242 |
| `AV1-ARGON-PROFILE0-CORE-ANNEX-B` | 76 | 739 | 0 | 0 | 815 |
| `AV1-ARGON-PROFILE0-NON-ANNEX-B` | 14 | 56 | 0 | 0 | 70 |
| `AV1-ARGON-PROFILE0-STRESS-ANNEX-B` | 39 | 49 | 0 | 0 | 88 |
| `AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B` | 0 | 0 | 0 | 114 | 114 |
| 合计 | 899 | 978 | 0 | 114 | 1,991 |

- 末行 `RUN-VCONF: DONE mode=scan ran=1991 skipped=0 total=1991 pass=899 fail=0 unsupported=978 parser=0 other=114`；与其它构建同时运行，全程约 15 分钟，各段用时之和 853.5 秒，Argon 的 `ok` 段都不超过 2.2 秒。
- `unsupported` 与 `parser` 两种结论的段，加上错误套件的非 `ok` 段，按原因归并成十七组、共 1,072 行，登记在 `tools\vconf\vconf-expect.txt`，每组前一行注释写原因与段数（[设计](design.md)的「预期清单的首版与维护」）。
- `unsupported` 的 974 段按原因分五类：H.264 26 段（`JVT-FR-EXT` 的色度 4:2:2 21 段；`JVT-AVC_V1` 的 SP 片 2 段与 FMO 3 段）、HEVC 3 段（宽或高 8440 的 2 段、色度位深不同的 1 段）、VP9 67 段（宽或高小于 64 的 60 段、profile 1 与 3 的 6 段、12 位的 1 段）、AV1 34 段（宽或高小于 64 的 32 段、单色的 2 段）、Argon 844 段（五个原因组见下表）。
- `parser` 为 0：AV1 增强层的三段 `av1-1-b8-22-svc-L1T2`、`L2T1`、`L2T2` 按操作点 0 丢弃 OBU 之后都是 `ok`（`decode`/`output` 依次 8/8、16/8、16/8），两段 Matroska 码流 `av1-1-b8-03-sizedown`、`sizeup` 也是 `ok`（`decode=22 output=20`）。`VP9-TEST-VECTORS` 的 `vp90-2-14-*`（分块与帧并行的码流）36 段同样 `ok`：WebM 拆包按「簇时间戳加块内时间戳」排帧（[设计](design.md)的「WebM 拆包」），每块含一帧显示帧，超帧里的另一帧是隐藏帧。其中不带 `10frames` 的 22 段（`resize-fp-tiles-*`，6 个簇各 3 块，没有超帧）各是 `decode=18 output=18`；带 `10frames` 的 14 段里，12 段（3 个簇各 10 块、2 个超帧）是 `decode=32 output=30`，`vp90-2-14-resize-10frames-fp-tiles-1-2-4-8` 与 `vp90-2-14-resize-10frames-fp-tiles-8-4-2-1` 两段（5 个簇各 10 块、4 个超帧）是 `decode=54 output=50`。

Argon 三个合规套件的 `unsupported` 按原因归并成五组（SIZE_MAX 一组按 7680×4320 的上限重扫之后是 61 段，五组共 828 段；每行是结果文件 `reason` 列的原文，段名与组见预期清单）：

| 组 | 段 | 一行原因原文 |
|---|---|---|
| 单色序列 | 543 | `sequence header failed at mono_chrome=1` |
| 宽或高小于 64 | 134 | `the library refused the buffer layout: width = 33 (SIZE_MIN)` |
| 宽超过 7680 或高超过 4320（上限从 4096×2304 改来，见下） | 61 | `the library refused the buffer layout: width = 8192 (SIZE_MAX), over the 7680 width limit` |
| 编码宽或高小于 64（逐帧核对） | 74 | `library refused coded_width=36 (LAYOUT)` |
| 一帧 tile 数超过 128 | 16 | `temporal unit 0: NumTiles=2496 (the library takes at most 128)` |

- 单色、尺寸与 tile 数三类都是库的能力之外（`docs\video\decode-regs\av1\reference.md` 的尺寸界与 tile 信息块），不是探针的解析失败：单色 543 段在序列头就整段不提交，其余三类在建解码缓冲时由库拒绝。
- 单色一组的依据是手册不支持：5.4.6 节的特性表给 VDPU981 的输出格式只有 YCbCr 4:2:0 半平面、FBC 与 Tiled 半平面，没有 4:0:0（同一章 VDPU121/381 的 H.264 表与 VDPU720 的表都把 4:0:0 单列出来），5.1.1 节也写 yuv420 [参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258、:537、:1069、:55-57]；主线同样把寄存器 7 的 bit30 写 0 [参考: ext-src/linux-mainline-video/drivers/media/platform/verisilicon/rockchip_vpu981_hw_av1_dec.c:2096]。MPP 的 RK3588 路径把 `mono_chrome` 写进这一位 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/av1d/hal_av1d_vdpu.c:2051]，要放开得先上板验 `av1-1-b10-24-monochrome` 的亮度面（步骤与判据见[解码寄存器库的测试](../../decode-regs/av1/testing.md)「开发板」一节）。
- 尺寸两组的拒绝值都落在界外：`SIZE_MIN` 的宽或高在 16～63 之间；`SIZE_MAX` 一组按库现在的上限 7680×4320（由 4096×2304 改来，[参考: ext-src/rk3588-trm/text/part1-ch05-vpu.txt:1230-1258]，见[解码寄存器库的接口](../../decode-regs/av1/reference.md)第 1 节）重扫之后是 61 段，留下的宽在 8,192～16,640、高在 4,352～8,960 之间，每行的原因写出超过的是哪一个界。原来只因尺寸被拒、宽高却落在 7680×4320 之内的 16 段（`test8541_2348_10547`、`test3014_10526`、两套件各一段 `test53`、`test10072_2027`、`test10053_10523`、`test10062`、`test10460_122_8193`、`test10485`、`test10186`、`test10461`、`test10100_579_8614`、`test10230`、`test10444_10224_831`、`test15`、`test12318`）布局不再被拒，已从 `tools\vconf\vconf-expect.txt` 撤下（清单只登记不通过的段），按现在的代码应当解出；它们的结论（解出记 `ok`，解不出或整段摘要与上游不符时补一行）要上板跑一遍才能定。上表的读数与末行是上限 4096×2304 那一版清单的扫描记录，重跑一次会少 16 段 `unsupported`、多 16 段 `ok`。第四组是逐帧核对编码宽高时按 `LAYOUT` 拒的同一个 64 下限（字段 `coded_width` 或 `height`），取值 16～61，与上限无关。

`error` 的 114 段都是错误套件：

- Argon 三个合规套件此前报 `error` 的 18 段（帧头后段与 tile 组语法 7 类，起因是增强层帧头按基础层号读 `buffer_removal_time`，见[设计](design.md)「AV1 的封装、操作点与输出」）修好后 2 段 `ok`、16 段 `unsupported`，分别归入上表的单色、尺寸与布局三组。
- 错误套件的 114 段是预期：上游把它标为反向测试，每一段故意违反一条码流一致性要求，`error` 就是这一段应有的结论。按低开销格式读时 63 段是 `obu_has_size_field=0 in a low-overhead stream at byte 0`，51 段是 `the OBU at byte 0 failed at obu.obu_forbidden_bit (1)`；这 114 段登记进预期清单（[设计](design.md)的「预期清单的首版与维护」）。

错误套件的 114 段另按附录 B 扫过一遍（`suite.tsv` 的 `obu` 列改成 `annexb` 再运行）：14 段 `ok`、58 段 `unsupported`（单色、宽或高小于 64）、42 段 `error`，没有一段 `crash`、`timeout` 或 `noline`。这一遍只核探针遇到违规码流不崩、不挂住，读数不入预期清单。

### 旧格式与 JPEG 的六个套件（182 段）

六个套件由同三个工具脚本运行（扫描方式不访问 GPU、无需管理员，每段一个进程、串行）：

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Suite MPEG2_VIDEO-MAIN,MPEG4_VIDEO-SimpleProfile,MPEG4_VIDEO-AdvancedSimpleProfile,VP8-TEST-VECTORS,JPEG-T83,JPEG-LOCAL -OutDir <输出目录>
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode scan -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteFile <输出目录>\suite.tsv -Root ext-src -WorkDir <工作目录>
pwsh -NoProfile -File tools\vconf\compare-vconf.ps1 -Results <工作目录>\results.tsv -Expect tools\vconf\vconf-expect.txt
```

| 套件 | `ok` | `unsupported` | `parser` | `error` | 合计 |
|---|---|---|---|---|---|
| `MPEG2_VIDEO-MAIN` | 40 | 3 | 0 | 0 | 43 |
| `MPEG4_VIDEO-SimpleProfile` | 1 | 2 | 0 | 0 | 3 |
| `MPEG4_VIDEO-AdvancedSimpleProfile` | 17 | 13 | 0 | 0 | 30 |
| `VP8-TEST-VECTORS` | 61 | 0 | 0 | 0 | 61 |
| `JPEG-T83` | 0 | 21 | 0 | 0 | 21 |
| `JPEG-LOCAL` | 15 | 9 | 0 | 0 | 24 |
| 合计 | 134 | 48 | 0 | 0 | 182 |

- 末行 `RUN-VCONF: DONE mode=scan ran=182 skipped=0 total=182 pass=134 fail=0 unsupported=48 parser=0 other=0`；各段用时之和 150.1 秒，最慢的一段是 `JPEG-T83/K1`（6.2 秒）。
- 比对末行 `COMPARE-VCONF: OK (no unexpected results)`：这一遍的 182 行里 `ok` 的 134 段算通过，`unsupported` 的 48 段在清单里记 `known`；清单里其余 1,092 行是原来的十个套件，这一遍没有运行，记 `notrun`，不影响退出码。
- `unsupported` 的 48 段按原因归并成十组登记在 `vconf-expect.txt`：MPEG-1/2 3 段（宽 32、宽 16、D 图像）、MPEG-4 15 段（GMC 13 段、数据分割 2 段）、JPEG 30 段（4 分量 19 段、255 分量 1 段、12 位 1 段、宽 6000 1 段、SOF9 的算术编码 1 段、多扫描 6 段、只含表的简略格式 1 段）。
- `ok` 的 134 段里，VP8 的 61 段另有逐帧清单与整段摘要；MPEG 两类 58 段的参照是 FFmpeg 解出的整段 I420 YUV（`ref` 列），JPEG 的 15 段没有本机参照、与开发板上 WIC 解同一文件比 PSNR。这一遍只核读入与结论，不解码，因此结论只有 `ok` 与 `unsupported` 两种。
- MPEG-1 语法不另算一类：`MPEG2_VIDEO-MAIN` 的 6 段没有序列扩展（`MEI`、`MEI.stream16`、`tcela-16`、`tcela-18`、`tcela-19`、`ccm1`），格式组是 `-mpeg2`，扫描仍然给出 `ok` 或 `unsupported`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-03 | 30.0.1203.1212 | H.264 参考标记、跳号与输出过程满足。十段码流取 JVT 全组，拷到 `C:\rock5t\vconf\h264\`，逐段运行 `-h264 -file … -md5all <上游 result>`：`MR1_BT_A` 62/62（另给 `-md5` 逐帧清单）、`MR2_TANDBERG_E` 300、`MR4_TANDBERG_C` 300、`MR9_BT_B` 58、`MR6_BT_B` 60、`FRExt_MMCO4_Sony_B` 60 都是 `result=pass`，整段 MD5 与上游相同；`MR4_TANDBERG_C` 有不存在帧的 `INFO` 行（例 `decode index 23: non-existing frame_num 9 takes surface 1`）。`sp1_bt_a` 是 `result=unsupported`，原因 `slice_type=3 at decode index 0 (parser code 4)`，退出码 0，运行前后 `video_jobs` 的 `submit` 都是 906（没有提交作业）。已通过的三段 `CVPA1_TOSHIBA_B` 90、`FRExt1_Panasonic` 8、`HCAFR1_HHI` 10 仍是 `pass`。十段运行完 `submit` 1062、`fail 0 timeout 0`，没有页错误与 `engine reset (` 行。"两场长期位不同"的 `INFO` 行在 `MR6_BT_B`、`MR9_BT_B` 的输出里没有找到，只记录 |
| 2026-12-05 | 30.0.1205.615 | Argon 短判据（切片 `argon-smoke`，`VideoAv1` = 1）不满足。四段 libaom 向量 `pass`，帧数与摘要都对；两段 `unsupported` 的原因与电脑扫描相同；九段 Argon 全是 `fail`：输出帧数都等于电脑扫描的 `output=`，整段 MD5 都与上游 `result` 不符，其中只有一帧的 `test1115`（10 位、142×67）同样不符。运行期间没有超时与崩溃，内核日志没有 E 行；4096×2176、30 帧的压力段用时 122 秒。比对末行 `COMPARE-VCONF: FAIL (9 unexpected: regress=0 unique=9 changed=0)`。口径的两条结论（基本形状 `test7573`、一个时间单元两个显示帧 `test10803`）都未得出，原因待逐帧参照查明 |
| 2026-12-08 | 30.0.1208.428 | D3D11 后端短判据满足（切片 `d3d11-smoke`，整片 93.6 秒）。十二段一包与八段一包各以 `decode` 与 `d3d11` 运行，末行依次 `pass=10 fail=0 unsupported=2 parser=0 other=0`（两种方式相同）与 `pass=8 fail=0 unsupported=0 parser=0 other=0`（两种方式相同）；两份 `d3d11` 比对 `OK`；逐段对照 `PAIR DONE same=20 diff=0`；`-d3d11dec` `RESULT pass=25 fail=0 exit=0`、`-d3d11caps` `RESULT pass=17 fail=0 exit=0`；内核日志干净 |
| 2026-12-08 | 30.0.1208.532 | D3D12 后端短判据满足（切片 `d3d12-smoke`，整片 97.5 秒）。十二段一包与八段一包各以 `decode` 与 `d3d12` 运行，末行依次 `pass=10 fail=0 unsupported=2 parser=0 other=0`（两种方式相同）与 `pass=8 fail=0 unsupported=0 parser=0 other=0`（两种方式相同）；两份 `d3d12` 比对 `OK`；逐段对照 `PAIR DONE same=20 diff=0`；二十段都取本驱动的适配器；`-vcaps` `RESULT pass=16 fail=0 exit=0`、`-vdec` `RESULT pass=15 fail=0 exit=0 skip=1`、`-vpure` `RESULT pass=22 fail=0 exit=0`；内核日志干净 |
| 2026-12-08 | 30.0.1208.721 | Argon 短判据满足（切片 `argon-smoke`）。运行脚本末行 `ran=15 skipped=0 total=15 pass=5 fail=8 unsupported=2`：`test1115` 与 libaom 四段 `pass`；八段已知偏差 `fail`，输出帧数与整段 MD5 与"已知偏差"一表登记的相同；两段 `unsupported` 的原因与电脑扫描相同。比对末行 `COMPARE-VCONF: OK (no unexpected results)`（`known=10`），`lib` 一步写 `value=0x00008000`，运行期间内核日志没有 E 行。 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-CONF[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`vdecprobe_av1.h` 只有 IVF 任意 fourcc 的文件头与帧表一段、`vdecvecgen_vp9.h` 只有 `Vp9LoadWebm` 一段属于本模块，两个头
文件也分别归 AV1 与 VP9 的解码寄存器模块，改它们时本模块的读数一并变旧。单测骨架 `vdecprobe_test.c` 与各主题分片（`vdecprobe_test_av1.c`、`vdecprobe_test_hevc.c`、`vdecprobe_test_h264.c`、`vdecprobe_test_conf.c` 等）只在本机的 `unit` 一项里跑，不写进 `源码` 行：改别的组的用例不该让本模块的上板读数变旧。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/vdecprobe/vdecprobe_conf.h`、`gpu-win:mesa/tests/vdecprobe/vdecprobe_webm.h`、`gpu-win:mesa/tests/vdecprobe/vdecprobe_av1.h`、`gpu-win:mesa/tests/vdecprobe/vdecvecgen_vp9.h`、`!gpu-win:mesa/tests/vdecprobe/vdecprobe_test.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vdecprobe_test -Src {mesa-src}` | `^BUILD-TESTS PASS arch=x64 programs=1 warnings=0 ` |
| `parse-fix` | 切片 | `VID-TEST-CONF:parse-fix` | — |
| `argon-smoke` | 切片 | `VID-TEST-CONF:argon-smoke` | — |
| `legacy-smoke` | 切片 | `VID-TEST-CONF:legacy-smoke` | — |
| `d3d11-smoke` | 切片 | `VID-TEST-CONF:d3d11-smoke` | — |
| `d3d12-smoke` | 切片 | `VID-TEST-CONF:d3d12-smoke` | — |
| `rerun` | 切片 | `VID-TEST-CONF:rerun` | — |

- `legacy-smoke` 的判据是五组内置向量的基线 `fail=0`、十二段 `pass`、一段已知偏差 `fail`、六段 `unsupported`、比对末行 `OK` 与两个单元的在途作业最大值不为 0（“开发板短判据（旧格式与 JPEG）”一节）。
- `d3d11-smoke` 的判据是两个包各以两种方式运行的末行、两份 `d3d11` 结果的比对 `OK`、逐段对照二十段相同与 D3D11 各组 `fail=0`（"开发板短判据（D3D11 后端）"一节）。
- `d3d12-smoke` 的判据是两个包各以两种方式运行的末行、两份 `d3d12` 结果的比对 `OK`、逐段对照二十段相同、二十段都取本驱动的适配器与 D3D12 视频各组 `fail=0`（"开发板短判据（D3D12 后端）"一节）。
- 六个切片都离屏解码、屏幕上不绘制任何内容。`parse-fix` 的判据是四组末行的 `pass` 等于段数、`fail=0`（“开发板判据：解析修复（parse-fix 切片）”一节）；`argon-smoke` 的判据是五段 `pass`、八段已知偏差 `fail` 的输出帧数与整段 MD5 与登记相同、两段 `unsupported` 与比对末行 `OK`（“开发板短判据（Argon）”一节）；`rerun` 的判据是同一条运行命令的第二次 `ran=0`、`skipped` 等于第一次的 `total`、`results.tsv` 的 SHA-256 与行数不变（同一节）。
