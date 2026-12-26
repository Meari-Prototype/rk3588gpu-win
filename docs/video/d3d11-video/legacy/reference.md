# 旧格式解码的参考

上级：[旧格式解码](README.md)。

本文件写旧格式解码器状态（`src/rockchip/vcore/VideoLegacyState.h`）的判定值与取值：一帧的缓冲规则、DXVA 结构大小、表面号表、块大小与组库输入的对齐要求。判定逻辑的设计与理由见 [design.md](design.md)；寄存器映像与量化表的算式见[解码寄存器库：旧格式的参考](../../decode-regs/legacy/reference.md)。

## 1. 缓冲规则与结构大小

六个解码 profile 与缓冲规则（`VideoLegacyState.h` 的 `LegacyBufferSetRule`；判定用 `VideoDecoderState.h` 的 `CheckBufferSet`）：

| profile | 图像参数 | 量化矩阵 | 片控制一项 | 每帧片上限 |
|---|---|---|---|---|
| MPEG-2、MPEG-1、MPEG-2 and 1 | `DXVA_PictureParameters` = 44 | `DXVA_QmatrixData` = 516（可缺、至多一份） | `DXVA_SliceInfo` = 22 | 544 |
| MPEG-4 Part 2 Simple、Advanced Simple | `DXVA_PicParams_MPEG4_PART2` = 62 | `DXVA_QmatrixData` = 516（可缺、至多一份） | `DXVA_SliceInfo` = 22 | 544 |
| VP8 | `DXVA_PicParams_VP8` = 1168 | 无（交了按 `quantMatrix` 拒） | `DXVA_Slice_VPx_Short` = 10 | 1 |

三个结构都在 dxva.h 的 `#pragma pack(1)` 区内 `[SDK: um/dxva.h]`：44 = 6 × WORD + 26 × BYTE + 2 × WORD + 2 × BYTE；516 = 4 + 4 × 64 × WORD；22 = 2 + 2 + 4 + 4 + 1 + 1 + 2 + 2 + 2 + 2；62 与 1168 由单测按 `sizeof` 锁定；10 = 4 + 4 + 2。

每帧片上限 544 = 68 × 8：1920 × 1088 的一幅图有 68 个宏块行，每行至多 8 片。片控制交了多份：MPEG 系按 `sliceControl.count` 报（H.264 的口径），VP8 按项数报（`sliceControl.sliceCount`，VP9 的口径——VP8 与 VP9 用同一份 DXVA_VPx 规范 `[SDK: um/dxva.h DXVA_Slice_VPx_Short]`）。

片控制之外的类型（宏块控制、残差、去块、运动矢量、胶片颗粒、霍夫曼表）一律拒：本驱动的六种 profile 都是 VLD（`ConfigBitstreamRaw` = 1），宏块层与残差缓冲只属于位宽压缩的早期配置 `[SDK: um/dxva.h]`。

## 2. 表面号表

表就是寄存器库的 `VCODEC_VDPU121_SURFACE[128]`（`vcodec_vdpu121.h`），按 DXVA 表面号索引：

| 字段 | 含义 |
|---|---|
| `Luma` | 这一号的原生缓冲的 32 位 GPU 地址；0 = 这一号没有块 |
| `VopType` | MPEG-4：最近一次解进这块的 `vop_coding_type`（0 I、1 P、2 B）；作业提交成功之后由结束帧记入；其它格式不用 |

表面号的有效范围是 0～127：MPEG 系与 MPEG-4 的表面号字段是 WORD，0xFFFF 表示没有这个参考，128 以上的取值都视为无效；VP8 的号是 `DXVA_PicEntry_VPx` 的 `Index7Bits`，127（`bPicEntry` 为 0xFF 或 0x7F）是无效号 `[SDK: um/dxva.h]`。帧宽高：MPEG 系取 (`wPicWidthInMBminus1` + 1) × 16 与 (`wPicHeightInMBminus1` + 1) × 16，MPEG-4 取 `vop_width` 与 `vop_height`，VP8 取 `width` 与 `height`。

清项两支（`VideoLegacyState.h`）：按 Luma 地址清项，清掉的号由调用方写日志；按号清项（forget），应用销毁这一号的输出视图或解码目标时调用，表项整项清 0、原生块保留。

## 3. 等关键帧

提交失败、拒绝或设备丢失之后置位，等待中只收关键帧（状态机 `VideoDecoderState.h` 的 `RecoveryWait`）。关键帧的判定字段与拒绝行的取值：

| 格式 | 关键帧判定 | 拒绝行的字段 | 取值 |
|---|---|---|---|
| MPEG 系 | `bPicIntra` = 1 | `wait-key` | 本帧 `bPicIntra` 的值 |
| MPEG-4 | `vop_coding_type` = 0 | `wait-key` | 本帧 `vop_coding_type` 的值 |
| VP8 | `frame_type` = 0 | `wait-key` | 本帧 `frame_type` 的值 |

等待中拒绝的关键帧字段名（写日志的补充字段）按格式为 `bPicIntra`、`vop_coding_type`、`frame_type`。当前号与参考号的日志字段：MPEG 系 `wDecodedPictureIndex`、`wForwardRefPictureIndex`、`wBackwardRefPictureIndex`；VP8 `CurrPic.Index7Bits`、`alt_fb_idx`、`gld_fb_idx`、`lst_fb_idx`。

## 4. 块大小

`LegacyBlockSizes` 调 `vcodec_vdpu121_layout`，原生块每表面号一块。布局算式（`vcodec_vdpu121.h` 的 `VCODEC_VDPU121_LAYOUT`：行距 = 宏块宽 × 16，帧大小 = align(行距 × 宏块高 × 24, 4096)）与它的依据见[解码寄存器库：旧格式的参考](../../decode-regs/legacy/reference.md)。常用尺寸的取值：

| 尺寸 | 原生块 `FrameSize` | VP8 分段图 `SegmapSize` | MPEG-4 直接模式 `DirectMvSize` |
|---|---|---|---|
| 48 × 48 | 4096 | 64 | 192 |
| 176 × 144 | 40960 | 64 | 1600 |
| 720 × 576 | 622592 | 448 | 25920 |
| 1920 × 1080 | 3133440 | 2048 | 130560 |
| 1920 × 1088 | 3133440 | 2048 | 130560 |
| 1432 × 888 | 1937408 | 1280 | 80640 |

受理范围是宽 48～1920、高 48～1088（`VCODEC_VDPU121_MIN_DIM`、`VCODEC_VDPU121_MAX_WIDTH`、`VCODEC_VDPU121_MAX_HEIGHT`）；越界透传 `VCODEC_VDPU121_REJ_SIZE`。作业槽辅助块固定 4096 字节，MPEG-1/2 的量化表（256）、MPEG-4 的量化表（128）与 VP8 的概率表（1,208）都放偏移 0。

## 5. 组库输入

三个 `Prepare*Build` 填寄存器库的 `VCODEC_MPEG2_BUILD_IN`、`VCODEC_MPEG4_BUILD_IN`、`VCODEC_VP8_BUILD_IN`（`vcodec_mpeg2.h`、`vcodec_mpeg4.h`、`vcodec_vp8.h`）；三个入口的判定次序与跨帧状态写在各头的入口注释里，算式与原因码见[解码寄存器库：旧格式的参考](../../decode-regs/legacy/reference.md)。地址要求：

| 地址 | 要求 | 用途 |
|---|---|---|
| `StreamGpu` | 8 字节对齐 | 码流块的 32 位地址；两侧把整份码流缓冲原样复制到码流块偏移 0 |
| `StreamLength` | — | 本帧复制的字节数；片位置相对码流缓冲起点 |
| `StreamCpu`（VP8） | — | 码流块的 CPU 映射，库在 CPU 上解帧头 |
| `QtableGpu` / `QtableCpu`（MPEG-1/2） | 64 字节对齐 | 本作业槽辅助块偏移 0 的 256 字节量化表，CPU 侧由库写 |
| `QtableGpu` / `QtableCpu`（MPEG-4） | 64 字节对齐 | 本作业槽辅助块偏移 0 的 128 字节量化表，CPU 侧由库写 |
| `ProbGpu` / `ProbCpu`（VP8） | 64 字节对齐 | 本作业槽辅助块偏移 0 的 1,208 字节概率表，CPU 侧由库写 |
| `DirectMvGpu`（MPEG-4） | 64 字节对齐 | 解码器级的直接模式缓冲，P-VOP 硬件写、B-VOP 读；H.263 短头不用 |
| `SegmapGpu` / `SegmapCpu`（VP8） | — | 解码器级的分段图，跨帧持久；关键帧时库整块清 0，之前调用方 CPU 等本解码器上一个作业完成 |

MPEG-1/2 的 `Mode` 按解码器 profile 映射：MPEG-2 为 `VCODEC_MPEG2_MODE_MPEG2`（0）、MPEG-1 为 `_MPEG1`（1）、MPEG-2 and 1 为 `_BOTH`（2）；BOTH 由库按 PCE 的 `picture_structure` 判 MPEG-1 还是 MPEG-2（DXVA 说明页：PCE 对非 MPEG-2 码流不用且为 0）。写表核对用的预留区 `ResvStart`、`ResvSize` 置 0。

VP8 量化矩阵的缺失是规则的一部分（第 1 节）：`qmSize` 为 0 的语义是"带了按 `quantMatrix` 拒"，不忽略。MPEG-4 的量化矩阵在 `quant_type` = 1 时必须每帧显式交齐（库按 `QMATRIX` 拒缺），`quant_type` = 0 时用库的缺省表。

## 6. 结束帧

结束帧在 `vcore_decode_legacy.cpp`（`core_end_frame_legacy`），D3D11 与 D3D9 共用，日志行的入口名与对象名按侧取（D3D11 `EndFrame` 与 `video decoder`，D3D9 `DecodeEndFrame` 与 `decode device`），行尾的格式标记按帧格式为 ` (mpeg2)`、` (mpeg1)`、` (mpeg2and1)`、` (mpeg4)`、` (vp8)`。同一原因每个解码器只写第一次；`native copy` 一类没有解码器状态可记的原因写全进程限频。

一帧的结果与 stage：

| 结果 | stage | 含义 |
|---|---|---|
| OK | `EndFrame` | 已提交、已拷贝（N-VOP 为已拷贝） |
| REJECTED | `EndFrame` | 入参或本帧内容不收（原因见下），D3D11 跳过这一帧、D3D9 回 `E_FAIL` |
| FAILED | `Submit` / `native-copy` / `block-copy` / `vp8-key-wait` | 等待、提交或提交之后的拷贝失败（`native-copy` 时参考仍有效） |
| OUT_OF_MEMORY | `EndFrame` | 当前号的原生块无法创建 |
| DEVICE_LOST | `vp8-key-wait` 等 | 设备丢失（已上报） |

拒绝与失败行写出对象、字段与取值：

| 行 | 字段 | 取值 |
|---|---|---|
| 回调缺失 | `native_copy` / `block_copy` | `NULL` |
| 作业槽无效 | `jobSlot` | 槽号、槽总数与两块的指针 |
| 缓冲集合 | `BufferSetFieldText` 的串（如 `sliceControl.count`） | 该类的份数或 offending 的大小；行尾 counts=四类份数 |
| 等关键帧中拒非关键帧 | `wait-key` | 本帧关键帧字段的值（`bPicIntra` / `vop_coding_type` / `frame_type`） |
| 当前号无效 | `wDecodedPictureIndex`（VP8 为 `CurrPic.Index7Bits`） | 交来的号 |
| 本帧大于解码器 | `size` | 本帧宽高与解码器宽高 |
| N-VOP 前向参考没有原生块 | `wForwardRefPictureIndex` | 参考号 |
| 原生块无法创建 | `surfaceIndex` | 表面号与布局的 FrameSize（OUT_OF_MEMORY） |
| VP8 关键帧等待失败 | `keyframe.waitFence` | 等的栅栏值与 `cpu_wait` 的返回值 |
| 32 位地址放不下 | `address` | 码流块与辅助块的地址 |
| 帧大于码流块 | `stream` | 本帧字节数与块容量 |
| 库拒绝 | 库的出错字段（如 `slice.bad_slice_chopping`） | 库的取值、原因码与短名（`SLICE_CHOP` 等；写表核对拒绝另带 `reg` 与 `subcode`） |
| 复位窗口连续未执行 | `reset-defer` | 尝试次数（超过 `LEGACY_RESET_RETRY_MAX` = 4 次仍落在单元复位窗口内未执行）与栅栏值；按提交失败返回并置等待 |
| 拷贝失败 | `native copy` / `block copy` | `failed`（进程限频；前者不置等待，后者置） |

恢复、完成与诊断行：

- 置等待：`legacy waits for a keyframe (… field=recovery value=wait reason=…)`，reason 是置位的原因（`rejected`、`build`、`submit`、`device-lost` 等）。
- 恢复：`legacy recovery (… field=<关键帧字段名> value=<取值> frame=…)`。
- 复位窗口补提：`legacy resubmits after engine reset (… field=reset-defer value=<第几次补提> fence=… frame=… slot=…)`（每解码器第一次；前序失败作业的后台复位使第一次提交按不执行延迟完成跳过，原位补提同一写表）。
- 单元报错诊断：`legacy unit reported a decode error (… field=0x4dc value=0x<LegLast> fail=<前>->\<后> fence=… frame=… slot=…; the kernel resets VDPU121 asynchronously)`（每解码器第一次；只记录不令 `EndFrame` 失败）。
- 完成：`<格式> decoder slot=… frame=… fence=… entries=… slices=… stream=… surface=… vop=…`（`vop` 只有 MPEG-4 非零）。
- N-VOP 完成：`<格式> nvop slot=… frame=… forward=… surface=… vop=… bytes=…`。
- VP8 与 DXVA 不符的字段（只报告不拒绝，每解码器第一次）：`vp8 header differs from DXVA, reported only (… field=<Mismatch 字段> streamValue=… dxvaValue=… frame=…)`。

表面号表在提交成功后写当前号的 Luma（原生块的地址）与 MPEG-4 的 VopType；失败帧不写（N-VOP 的 `block_copy` 失败同样不写），跨帧状态记最近一次提交的栅栏值。

## 7. 3D 拷贝的状态对象、日志与计数

拷贝在公共层（`d3d10umd/video/VideoCore.cpp` 的 `VideoCoreNativeCopy`）实现，每台设备一份状态对象 `VideoCoreNative`：顶点着色器、亮度与色度两个片元着色器、混合/深度模板/光栅化/顶点元素/采样器五个状态对象与本设备的计数。对象在第一次拷贝时建，着色器与状态对象在第一次要画时一次建齐（建不齐记 failed，此后按同一原因拒绝、不再重试）；设备销毁时拆（D3D11 的 `DestroyVideoDevice`、D3D9 的 `DestroyDevice`）。计数与日志照 10 位转换的同一套（`VideoCoreB10Reason` 与 `VideoCoreB10LogFirst`）：每个原因只写第一行，成功计数。

一次拷贝的资源读数 `VideoCoreNativeDesc`：源块资源（`PIPE_BUFFER`、`R8_UINT`）、布局的 FrameSize、Pitch、ChromaOffset、本帧像素宽高与两个目标平面别名（R8 亮度、R8G8 色度）。源块的 texel buffer 视图按 `u.buf.offset` 0、`u.buf.size` = FrameSize 建；`{Pitch, ChromaOffset}` 从 0 号常量缓冲读（绑定在状态保存与还原之间，还原写回应用的绑定）。

日志行（前缀 `video: native copy`）：

| 行 | 字段 | 取值 |
|---|---|---|
| 规划拒绝（REJECT） | `nativePlanFieldText` 的串（`size` / `pitch` / `frameSize`） | 源块指针、宽高、Pitch、ChromaOffset、FrameSize 与需要的大小（着色器会读到的最大下标 + 1；只有宽高为 0 的 `size` 拒绝在规划计算它之前返回，写 0。奇数尺寸收下：VP8 的 175 × 143 布局按对齐后的 176 × 144 收，图像尺寸只决定画到的有效区域） |
| 资源缺项（REJECT） | `resource` | 源块与两个目标平面的指针（三者都要求非空） |
| 视图无法创建（REJECT） | `sampler view` | 源块指针、FrameSize 与 `value=NULL` |
| 建对象失败（REJECT） | `vs` / `blend` / `dsa` / `rasterizer` / `velems` / `sampler` / `fs` | `NULL` |
| 保存失败（REJECT） | `VideoPipeStateSave` | `failed` |
| 绘制失败（FAIL） | `vertex upload` | 宽高、FrameSize 与 `value=NULL` |
| 首次成功 | — | 宽高、Pitch、ChromaOffset、FrameSize 与 3D 上下文的提交点（`point`） |
| 销毁合计 | — | `video: native copy totals copied=<成功次数> plan=<规划拒绝> view=<视图> build=<建立> save=<保存> draw=<绘制>` |

电脑上没有本驱动的适配器，拷贝的绘制路径（texel buffer 视图建立、状态保存与恢复、常量缓冲绑定、两次绘制、提交点与各项计数）没有可在电脑上运行的单测；规划与着色器由 `VideoNativeState_test.cpp` 与 `VideoNativeNir_test.c` 覆盖，绘制路径按开发板验证核对：提交成功而表面读回全 0 或旧内容时，先查拷贝的成功行与 totals 行的计数。

## 7.1 `device lost` 行的判读

`video: device lost (object=video decoder field=… fence=… nt=…)` 由前端自己标记：公共层与 kmod 层把"视频栅栏读到饱和值（全 1）"与"提交返回的 NT 码是 GPU 异常或设备移除"、"等待回 `-ENODEV`"三路都当作设备丢失上报（`pan_wddm_kmod_video_core.c` 的提交与 CPU 等待、`VideoSubmit.cpp` 的 `submit_lost_report`），报过一次置粘滞位，此后的建解码器与提交一律拒绝。判读时先看内核日志：内核有页错误、引擎超时或 `removed` 计数增长才是内核报的移除；三者都没有时，全 1 栅栏值是栅栏读数本身（开发板实测 `dec_vp8_006` 的 `decoder-destroy fence=18446744073709551615 nt=0x00000000`：作业 51 已完成、`LegFail` 不变、`sched counts` 的 `removed 0` 与 `pagefault 0`，全 1 来自读栅栏的 CPU 可见值，前端据此自标丢失并级联到后续解码器建不成）。这一行出现时先查它前面的 REJECT/FAIL 行——失败帧让应用立即拆解码器，拆时的等待最容易读到它。

## 8. 依据

- DXVA 结构与字段：`[SDK: um/dxva.h DXVA_PictureParameters]`、`DXVA_QmatrixData`、`DXVA_SliceInfo`、`DXVA_PicParams_MPEG4_PART2`、`DXVA_PicParams_VP8`、`DXVA_Slice_VPx_Short`、`DXVA_PicEntry_VPx`。
- DXVA_VPx 的片控制与码流组织：`[参考: ext-src/ms-dxva-specs/DXVA_VPx.pdf]`；MPEG-4 Part 2 的缓冲组织：`[参考: ext-src/ms-dxva-specs/DXVA_MPEG4pt2_VLD.pdf]`；MPEG-1/2 的图像参数、量化矩阵与片表填法：`[参考: ext-src/ffmpeg-libavcodec/libavcodec/dxva2_mpeg2.c fill_picture_parameters]`。
- 布局算式与原因码：`vcodec_vdpu121.h`、`vcodec_mpeg2.h`、`vcodec_mpeg4.h`、`vcodec_vp8.h` 的入口注释。
- 缓冲集合判定与"等关键帧"的状态机：`VideoDecoderState.h` 的 `BufferSetRule`、`CheckBufferSet`、`RecoveryWait`。
