# JPEG 的设计

本文件写 rkjpegd 寄存器写表的原理与设计选择：库的约束、量化表与霍夫曼表的来源、量化表转光栅、霍夫曼派生表、缺省表、码流解析、表缓冲、寄存器与提交入口。接口与算式见 [reference.md](reference.md)，单测见 [testing.md](testing.md)。

## 概述

rkjpegd 是 RK3588 上独立的 JPEG 解码单元，只解基线 JPEG。D3D11 的 MJPEG 解码 profile 交来三个 DXVA 结构与码流：`DXVA_PicParams_MJPEG`（图像参数）、`DXVA_QMatrix_MJPEG`（量化表，可缺）、`DXVA_HuffmanTable_MJPEG`（霍夫曼表，可缺）[SDK: um\dxva.h:1824-1856]。库把它们换成两样东西：调用方给出的 1,280 字节表缓冲（量化表与霍夫曼表的派生形式），以及 `RKG_VID_SUB_PRIV` 写表里的 17 个寄存器。

库是纯 C，只包含 C 标准头、`<windows.h>`、`<dxva.h>`、`rk3588gpu_wddm.h` 与本目录的头；不分配内存，不写日志，没有全局可写状态，也没有跨帧状态，每帧的表缓冲都按本帧的输入重写。出错时返回原因码，出错结构给出字段名与取值，由调用方写拒绝原因。

rkjpegd 与 VDPU121 是两个单元，寄存器布局与表缓冲格式都不同，因此不共用任何寄存器写法：JPEG 的文件不包含 `vcodec_vdpu121.h`，Z 字形表在 `vcodec_jpeg_tbl.c` 另存一份。两者只共用写表的容器与核对（`vcodec_wtab`）。

表缓冲的布局、霍夫曼派生表与寄存器的取值照 MPP 的 rkjpegd 一支（`hal_jpegd_rkv.c` 与它调用的 `hal_jpegd_vpu7xx_com.c`）[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:14-167]。与 MPP 不同的地方逐条写在"设计选择"一节。

## 量化表

DXVA 的量化表按 DQT 原样给出，Z 字形次序，每项 16 位 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:56]；硬件按光栅次序读。`vcodec_jpeg_qtbl_raster` 按 T.81 图 A.6 的 Z 字形表把第 i 项放回光栅位置，与 MPP 写量化表时的换算相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:23-31]。

## 霍夫曼派生表

硬件不读 DHT 的 BITS，而读两组派生值：每个码长的第一个码字（`MinCode`）与码长不超过它的码字累计个数（`Acc`）。这两组值对应 T.81 解码流程里的 `MINCODE` 与 `VALPTR`：T.81 按图 C.1、C.2 由 BITS 生成码字，按图 F.15 为每个码长记下第一个码字与它在 HUFFVAL 里的下标；本库的 `Acc[j]` 等于码长 j + 2 的第一个码字在 HUFFVAL 里的下标，码长 j + 2 有码字时即 `VALPTR(j + 2)`。

`vcodec_jpeg_huff_derive` 从 `code = 0` 起逐码长累加：本码长的第一个码字记进 `MinCode`，加上本码长的码字个数后左移一位进入下一码长。码长 1 的第一个码字总是 0，硬件不读这一格，库与 MPP 一样把它改写为码长 16 的最后一个码字。算式与四张缺省表的结果见 [reference.md](reference.md) 第 2.3 节。

## 缺省表

DXVA 说明页规定主机不给量化表或霍夫曼表结构时，加速器用 T.81 附录 K 的缺省表 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:62][参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_huffmantable_mjpeg.md:74]。`vcodec_jpeg_tbl.c` 按表号存表 K.1～K.6：表号 0 是亮度表（K.1、K.3、K.5），表号 1 是色度表（K.2、K.4、K.6）。这六张表只由本文件写表缓冲的函数读取，不对外公开。

## 码流

DXVA 只给 SOS 标记的位置（`scanOffset[0]`）与扫描的字节数（`scanSize[0]`），不给各分量的霍夫曼表号（Td/Ta）与采样因子 [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_picparams_mjpeg.md:78-84]，也没写码流缓冲与 `scanSize` 含不含 EOI。库因此自己读三样东西：

- SOS 段：`vcodec_jpeg_sos_parse` 在 `scanOffset[0]` 处读出 Td/Ta 与熵编码段起点。硬件只读熵编码段，SOS 之前的标记段都由软件处理。
- SOF 段：采样格式由解码 profile 定，SOF 只用来核对。`vcodec_jpeg_sof_walk` 从 SOI 起按段长逐段走到 SOS，不在字节里搜 `FF C0`：Exif 段里可能嵌着缩略图，缩略图的 SOF 先于真正的 SOF 出现。例如 ffmpeg 测试图 `fate-exif/image_small.jpg` 在偏移 5274 有缩略图的 `FF C0`（4:2:0），真正的 SOF0 在 9886（4:2:2），按字节搜会读到缩略图的采样因子而误拒。缓冲不从 SOI 起，或段长对不上 SOS 的位置时，没有可核的 SOF，只按 profile 定采样。
- 码流尾：`vcodec_jpeg_tail` 从数据末尾往前找最后一个 `FF D9`，以它为数据末尾。熵编码段里的 `FF` 后面只会跟 `00`（填充）或 `D0`～`D7`（重启标记），因此最后一个 `FF D9` 就是 EOI；EOI 之后的字节（例如 ffmpeg 测试图 `fate-jpg/20242.jpg` 末尾的 6 字节）不计入数据末尾。找不到 EOI 时补 `FF D9`、余量清 0 到 16 字节对齐，因为硬件的错误细节里有"end without EOI"一位，补上才合硬件的结束判据 `[推断]`。MPP 的 jpegd 用整包长度算寄存器 8 的 `STREAM_LEN`（`(align(pkt_len − 起始偏移, 16) − 1) >> 4`），EOI 之后的字节也参与取整，因此 MPP 一侧不小于本库 `[参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:343]`；只在 EOI 之后还有字节的图上两边这一项不同，对照台按码流长度规则登记为 `jpeg-stream-len`。

## 表缓冲与寄存器

表缓冲分三个区：量化区、霍夫曼 min code 区与霍夫曼值区，每区按帧的分量次序每个分量一组，硬件经寄存器 9、10、11 分别读三个区，读几组由寄存器 4 的 `QTABLES_SEL`、`HTABLES_SEL` 与寄存器 7 的三个表长决定。库每帧把整块清 0 后重写，表缓冲里不留上一帧的内容。

寄存器由 `vcodec_jpeg_regs` 一次计算 1～17 共 17 个寄存器，全部发出，取值为 0 的寄存器也写：MPP 每帧先把整套寄存器清零再填写，整套交给内核 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:434]，本库同样不依赖硬件里留下的旧值。寄存器 1 的启动位由内核在写完其它寄存器之后最后写，库写 0。寄存器 30、31（性能计数）不在用户可写范围，不写。

输出的行距与色度偏移取调用方输出纹理的实际布局：D3D11 前端把解码输出直接写进应用的纹理，纹理的行距与色度平面位置由纹理布局定，不能按宽高另算。MPP 按自己分配的紧凑布局算这两个值（宽按 16 对齐），用在本项目的纹理上会写错位置。4:2:2 与 4:4:4 由硬件转 NV12，补齐位 `FILL_DOWN_E` 按 MPP 对 NV12 输出的规则强制置位 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:147-151]；对照台上的 MPP 不转换输出格式，4:2:2 时按 `fill_bottom` 写，`fill_bottom` 为 0 时 4:2:2 两边的这一位不同。4:4:4 转 NV12 后色度平面每行的字节数等于亮度行距，`UV_HOR_VIRSTRIDE` 与 `Y_HOR_VIRSTRIDE` 同值，与 MPP 转 NV12 时的算式相同 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:252-253]；MPP 不转换时按 4:4:4 半平面写亮度行距的两倍 [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:237-239]，4:4:4 两边的色度行距因此不同。

## 提交入口

`vcodec_jpeg_build` 把一帧的处理分为“核对 → 码流尾 → 表缓冲 → 17 个寄存器 → 发出”。核对先只读输入结构与码流：指针、分量数、位深、尺寸、采样格式、输出纹理布局、扫描个数、GPU 地址对齐、SOS、能逐段走读到的 SOF、量化表与霍夫曼表。全部通过后才调 `vcodec_jpeg_tail`；此前的拒绝都不会补 EOI 或清码流余量。

输出核对以调用方的纹理布局为准：NV12 色度必须位于完整的亮度平面之后，YUY2 没有色度平面；行距既要容纳一行，也要能放进硬件的 16 位行距字段。入口不检查 `OutputGpu`、`TableGpu` 或 `StreamGpu` 非 0，因为本地写表规则允许未标地址的 0 值；实际地址是否可用由调用方的分配与映射保证。

选中的量化表不能全为 0，`Huff` 非空时选中的霍夫曼表也不能全为 0。DXVA 说明页用全 0 表示表不存在，而这里已经有 `Qm`、`Huff` 是否缺省以及 SOS 表号可表达“使用哪张表”；把全 0 表交给硬件只会产生错误输出。DC 与 AC 的码字总数还分别受硬件值区的 12 与 162 项容量约束。

码流尾成功后，每帧重写整块表缓冲并计算完整的 17 个寄存器。入口不另存地址寄存器表，而是对每个非 0 值调用 `vcodec_wtab_is_addr`：地址表只由内核与用户态共享的 `video_wtab.h` 提供，避免两处规则漂移。所有 17 条都发出，最后由 `vcodec_wtab_finish` 再按同一共享规则核对。写表核对是唯一可能在补 EOI 后失败的步骤；补写的字节位于调用方预留的码流余量内，不影响原有码流数据。

出参只报告调用方提交后需要知道的结果：是否单分量、熵编码段起点、是否补了 EOI。单分量时硬件只写亮度，NV12 色度由前端填 `0x80`。拒绝结构保留静态字段名与实际取值；写表核对失败还保留下层原因码与寄存器偏移，调用方无需从硬件错误反推输入问题。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 量化表与霍夫曼表取 DXVA 的两个表结构；结构缺省时用表 K.1～K.6 | DXVA 已把 DQT、DHT 原样交来，说明页规定缺省时用附录 K 的表。MPP 从码流读 DQT、DHT，缺 DHT 时装表 K.3～K.6 | 照 MPP 在库里再解析一遍码流的 DQT、DHT | [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:62][参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:608-674] |
| Z 字形表在本文件另存一份 | rkjpegd 与 VDPU121 不共用寄存器写法，JPEG 的文件不包含 VDPU121 的头 | 引用 VDPU121 公共段的扫描表 | `vcodec_vdpu121.h` 的文件头注释 |
| 派生算法不写 MPP 的"本码长没有码字"一支 | MPP 在该码长取 `max(code, MinCode[j−1] << 1)`，按累加式归纳 `code` 总不小于后者，结果相同；少一支更易核对 | 逐行按 MPP 的写法写 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:89-106] |
| `Acc` 每项一个字节 | MPP 把两项拼成一个 16 位字写进表缓冲，每项实际占一个字节；合法的表至多 162 个码字 | 每项 16 位 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:144-154] |
| Td/Ta 从码流的 SOS 读；SOF 只在能从 SOI 按段长逐段走到 SOS 时读来核对 | DXVA 不给 Td/Ta 与采样因子；按段走读不会读到 APP 段里嵌的缩略图的 SOF | MPP 解析器从码流读 SOF、SOS；在 SOS 之前的字节里搜 `FF C0` | [参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:754-860] |
| 以最后一个 `FF D9` 为数据末尾；缺 EOI 时补 `FF D9`、清 0 到 16 字节对齐 | DXVA 没写码流与 `scanSize` 含不含 EOI，拒绝会让只交到熵编码段末尾的调用方停播；EOI 之后的字节不交给硬件 | MPP 的 `stream_len` 覆盖到整个包的末尾（含 EOI 之后的字节），缺 EOI 时解析器报 "EOI marker not found!"、不解 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:339-352][参考: ext-src/rockchip-mpp/mpp/codec/dec/jpeg/jpegd_parser.c:898-903] |
| 三个码流函数只看字节、不判 DXVA 字段 | 拒绝的次序与原因码由入口统一决定；单测能直接用测试图的字节核对 | 在码流函数里判分量数与表号 | `[推断]` |
| 派生函数是公开的纯函数 | 单测能直接用表 K.3～K.6 的 BITS 核对每一项，不必经过整块表缓冲 | 只作为写表缓冲函数的内部步骤 | `[推断]` |
| 三分量时 `QTABLES_SEL` 一律写 3 | 表缓冲总按分量写三块量化表，硬件读三块总是对的；不必再数主机交了几张量化表 | MPP 在码流只有一张 DQT 时写 2，否则写 3 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:182-184][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:23-32] |
| 霍夫曼表三组按各分量自己的 Td/Ta 写；Cr 与 Cb 的 Td/Ta 相同时 `HTABLES_SEL` 写 2，不同时写 3 | T.81 允许每个分量各选霍夫曼表；照 MPP 让 Cr 复用 Cb 的表时，Cr 用表 0 的图会按 Cb 的表解坏。MPP 的取值注释写 3 表示"3 table entries, one for luma, one for cb, one for cr"，硬件在 3 时按分量读第三组 `[推断]` | MPP 让第三个分量复用第二个分量的表，三分量时实际总写 2 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.c:71-78][参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_vpu7xx_com.h:53-60] |
| 寄存器 1 不置启动位 | 启动位由内核在写完其它寄存器、刷新 IOMMU 之后最后写，用户态写入的值不能直接启动硬件 | MPP 在寄存器值里置 `dec_e`，由厂商内核另行处理 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:167-169][参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_jpgdec.c:315-334] |
| 行距与色度偏移取调用方纹理的布局（`OutputPitch / 16`、`OutputChromaOffset`）；YUY2 时色度行距与色度偏移写 0 | 输出直接写应用的纹理，位置由纹理布局定；YUY2 只有一个平面，没有色度平面 | MPP 按宽 16 对齐、高 8 或 16 对齐的紧凑布局自算，YUY2 时仍写亮度平面大小 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:215-300] |
| 寄存器 7 的 `Y_HOR_VIRSTRIDE_H`（行距除以 16 的第 17 位）恒写 0，入口拒绝行距除以 16 超过 `0xFFFF` 的输入 | 色度行距字段只有 16 位，NV12 输出用不上亮度行距的第 17 位；宽不超过 4096 时行距除以 16 至多 512 | MPP 写行距除以 16 的第 17 位 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:302] |
| 选中的量化表 64 项全为 0、或选中的霍夫曼表 BITS 全为 0 时拒绝 | DXVA 用全 0 表示表不存在；缺省表已经由空指针与表号表达，全 0 表交给硬件只会解出错误图像 | MPP 从码流取表，不另判全 0 | [参考: ext-src/ms-learn-dxva-legacy/ns-dxva-dxva_qmatrix_mjpeg.md:56] |
| 只出光栅 NV12 与 YUY2：4:0:0 与 4:2:0 不转换，4:2:2 转 NV12 或 YUYV，4:4:4 转 NV12 | 解码器报告的输出格式只有 NV12 与 YUY2（4:2:2 另报 YUY2）；RGB 与块状输出不在报告的格式里 | MPP 另支持 RGB888、RGB565 与块状输出 | [参考: ext-src/rockchip-mpp/mpp/hal/vpu/jpegd/hal_jpegd_rkv.c:99-143] |
