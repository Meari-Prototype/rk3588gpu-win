# VP9 的测试

## 主机单测

`rkvcodec_vp9`、`rkvcodec_vp9_state`、`rkvcodec_vp9_build` 与 `rkvcodec_vp9_hdr` 四组的输入按 SDK 的 `DXVA_PicParams_VP9` 与 `DXVA_Slice_VPx_Short` 逐字段构造，"未定、未指定"一类的取值（profile 0～3 与未定义的 4、255、位深四档与两路不同、次采样四种组合、`extra_plane`、`CurrPic` 的两种无效写法、`show_existing_frame`、帧标记 0、1、3、两个头大小的两种越界、片控制 0～2 项、`wBadSliceChopping` 1～3、插值滤波的保留值 5～7、`frame_context_idx` 0～3、保留字段与上报号取 0 与非 0）逐个输入；真实码流与开发板实测写表的输入见下一节 `rkvcodec_vp9_vectors`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `rkvcodec_vp9` | 寄存器字段与地址标志集合、缓冲布局、导入的概率表、缺省表的硬件布局、差分表的帧内与帧间布局 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录>` |
| `rkvcodec_vp9_state` | 跨帧状态 | 同上 |
| `rkvcodec_vp9_build` | 写表入口（含参考池号与名次序错位的变分辨率帧间帧） | 同上 |
| `rkvcodec_vp9_hdr` | 布尔解码器、差分更新与压缩头解析（手工编出的码流逐项解回、越界与标记位拒绝） | 同上（四组都在 `rkvcodec` 套件里） |
| `rkvcodec_vp9_vectors` | 真实码流的三段 54 帧：按 `vdecprobe -dump -c` 的数据文件逐帧重建库的输入，写表、差分表与出参和数组逐字节核对；lf-deltas 段关键帧与第一个帧间帧的参数段与地址段逐字段手算核对（见"真实码流的单测"一节） | 同上（套件 `rkvcodec`） |

用例在 mesa 的 src/rockchip/vcodec/vcodec_vp9_test.c、vcodec_vp9_state_test.c、vcodec_vp9_build_test.c、vcodec_vp9_hdr_test.c 与 vcodec_vp9_vectors_test.c，只包含本目录的头与静态库，不访问设备、不建窗口。五组的结果分别是 `vcodec_vp9: all passed`、`vcodec_vp9_state: all passed`、`vcodec_vp9_build: all passed`、`vcodec_vp9_hdr: all passed` 与 `vectors: 3 segments, 54 frames` 加 `vcodec_vp9_vectors: all passed`；失败时逐条打印 `FAIL 文件:行: 说明`，末行为 `N failure(s)`。H.264 与公共层的单测在同一命令里运行，VP9 的改动不影响它们。

## 写表入口的用例

期望值按 [reference.md](reference.md) 第 2 节的表手算，手算过程写在用例注释里。主用例是 320×240 的关键帧与第一个帧间帧：行距 320、对齐高度 256、码流 48 字节（非压缩头 10 加压缩头 32 加帧数据 6）、上下文块 0x10500000、段图 0x10510000、每帧块 0x10580000、行缓冲 0x10600000、当前表面 3 是亮度 0x10700000 与 colmv 0x10710000，预留区取开发板实测的 `[0x200000, 0x10200000)`。两帧的写表各 164 条、地址条目 44 条，逐条核对偏移、值与地址标志。

| 项 | 输入 | 期望 |
|---|---|---|
| 表头 | 关键帧底稿 | magic `'WKGR'`、版本 1、单元 1、格式 2、条目数 164 |
| 公共段 | 同上 | 23 条：`0x024` 为 2、`0x030` 为 `0x82`、`0x034` 为 `0x01000001`（IDR 位 1）、`0x040` 为 176（补零后的码流长度）、`0x048`、`0x04C` 为 20、`0x050` 为 5120、`0x068` 为 `0x800FFFEF`、`0x070` 为 1（写下标 1、读缺省表）、`0x080` 为 `0xEFFFFF` |
| 参数段 | 同上 | 49 条：`0x104` 为 1（帧号）、reg067～074 为 0（上一帧无段）、`0x12C` 为 `0x48000`（段图轮换与帧内标志）、`0x138` 为 16（帧长减压缩头）、无效参考的 reg079～087 保持 0、reg088～094 帧内帧全 0、`0x188` 为 1、`0x18C`、`0x190` 为 0、`0x19C` 为 `0x0EF00000`、reg106～111 保持 0 |
| 地址段 | 同上 | 70 条：码流 0x10400000、输出 0x10700000、colmv 0x10710000、reg132 为 0；行缓冲十类的块内偏移为 0、0x1B80、0x2300、0x2440、0x2800、0x2F80、0x3700、0x44C0、0x45C0、0x48C0；`0x280` 为每帧块、`0x288` 为上下文块（读缺省表）、reg164～166 与 reg181～183 缺失填当前帧、`0x29C` 为每帧块加 8192、`0x2A0` 为上下文块加 40960 的全 0 段图区（关键帧与过去独立）、`0x2A4` 为段图第 1 块、`0x2A8` 为当前 colmv 0x10710000（关键帧指本帧输出面自己的 colmv）、`0x2B0` 为上下文块加 8192；reg143～159、161、163、173～179 是普通值 0 |
| POC 高位与统计段 | 同上 | 五条全 0；统计 17 条，`0x400` 为 `0xB`、`0x404` 为 1、`0x438` 为 `0x311300FF` |
| 地址条目 | 同上 | 恰 44 条 `Flags` 的 bit0 为 1，且都过 `vdpu381_vp9_reg_is_addr`；条目按偏移升序不重复；整份表再过一遍 `vcodec_wtab_check` |
| 第一个帧间帧 | 关键帧提交后，同一底稿的 DXVA 与码流头都按帧间帧填写 | 164 条与关键帧相同，除 9 条：`0x034` 的 IDR 位落 0、`0x070` 为 `0x11`（读写下标都为 1）、`0x104` 为 2、`0x12C` 为 `0xE0000`（上一帧显示、帧内、尺寸相同）、reg088～093 为 16384（缺失参考缩放 1）、`0x178` 为 `0xFFFC001`（上一帧参考偏移 1、0、−1、−1 的 7 位打包）、`0x18C`、`0x190` 为 1、`0x19C` 为 `0x4E700000`、`0x288` 与 `0x2B0` 为上下文块加 8192、`0x2A0` 为关键帧写过的段图第 1 块、`0x2A4` 为第 0 块 |
| 每帧块 | 两帧 | 计数区 8192～24575 全 0；关键帧差分表带关键帧分割表（偏移 272 起 48 字节）与 y/uv 模式十段（1376 起，每段 128 字节：y 行 90 字节按 27、27、27、9 排在四个块，段内偏移 105 起是 uv 切片）；帧间差分表无更新项时除偏移 2649～2671 的 23 个 `0xFF` 外全 0 |
| 码流补零 | 同上 | 帧尾到 176 全 0，缓冲其余字节不被改写 |
| 上下文 0～3 | `frame_context_idx` 取 0～3（都无效，刷新位 1） | reg028 写下标为号加 1、读下标 0；`0x288` 为上下文块、`0x2B0` 为上下文块加（号 + 1）× 8192；`0x18C` 为 0；提交后该上下文有效 |
| profile 2 | `profile` 2、位深 2、2、行距 448 | 通过；reg018 为 28、reg020 为 7168（10 位的字节宽 400 按行距下界 448 算）；无效参考的 reg085 为 0 |
| 段 feature 与段概率 | 关键帧带段使能、`abs_delta`、feature 数据 q −255、lf −63、ref 3、模式偏移 3、−4、段树 10～70、段预测全 255；随后帧间帧 | 帧内差分表的段预测槽（320）与段树槽（323）照直写；帧间帧的 reg067 为 `0x7C1C07`（负值按 9 位、7 位补码截取）、reg068～074 为 0、reg075 为 `0xF3E03`、reg094 为 `0xFFFC001`；帧间差分表的段两槽（368、371）照直写 |
| 超时阈值 | 320×240、1920×1024、1920×1080、1984×1088、4096×2304、7680×4352；另输入 `TimeoutThreshold` 为 1 | 依次为 `0xEFFFFF`、`0xEFFFFF`、`0x2CFFFFF`、`0x2CFFFFF`、`0x4FFFFFF`、`0xFFFFFFFF`；fault 用例 reg032 为 1。像素数按 64 对齐宽高（320×256、1920×1024、1920×1088、1984×1088、4096×2304、7680×4352）；1920×1088 恰等于第一档的上界，按"小于"落在第二档 |
| 寄存器字段的上界 | 布局：行距 16 × 0x10000；行距 16 × 0xFFFF、对齐高度 4352。入口：行距 16 × 0x10000 | 布局依次返回 `STRIDE`、`HEIGHT_ALIGN`；入口返回 `LAYOUT`，字段 `stride` |
| 本地核对的出参 | 当前表面地址 `0x00800000`（开发板实测的预留区之内） | `WTAB`，`Reg` 为 `0x208`（reg130），`SubCode` 为 11（`IOVA_RESV`） |
| 预留区与地址 | 表面 0x10000（命令缓冲）、码流 0x10200000（第一块解码分配） | 通过（预留区 `[0x200000, 0x10200000)` 之外） |
| 本地核对拒绝 | 表面 0x200000、0x101FF000、0x00800000、0xFFE00000 | 码 25（`WTAB`），`Field` 为 `entry.value`，值为该地址；前两个落在预留区（内核码 `IOVA_RESV`），末个到地址上界（内核码 `IOVA_HI`），内核码本身由写表层自己的单测核对 |
| 拒绝清单 | `In`、`Pic`、`Priv`、`Surfaces`、`Slices`、`StreamCpu`、`PerFrameCpu` 为空；片数 0、2；位置 16；chopping 1～3；DXVA 的 profile 1、3、4、255，码流的 profile 1、3；位深 4 与两路不同；次采样三种非全 1 组合；`extra_plane`；`CurrPic` 的 `0xFF` 与 `0x7F`；帧标记 0、1、3；`show_existing_frame`；末字节 `0xC0`；非压缩头 0；两头之和 110 超帧长 48；宽 63、高 63、行距 200、对齐高度 100；容量 64；压缩头越界（帧间帧压缩头只给 1 字节）与标记位非 0；插值滤波 5；参考宽 4096 越界 | 逐条核对第 6.5 节的码、字段名与取值；压缩头的越界与标记位、布局的宽 63、参考尺寸越界另核 `SubCode` 为下层原因码；每条拒绝都不改状态，也不写码流缓冲与每帧块 |
| 码流与 DXVA 的一致 | 帧长 48 大于容量 40（末字节是超帧索引的标记）与帧长 257 大于容量 256；DXVA profile 0 配码流 profile 2、DXVA profile 2 配码流 profile 0；profile 2 的码流 12 位；关键帧码流宽 640、160 与高 480；同步码第 1 字节 `0x48`；色彩空间 RGB；非压缩头 8 字节装不下帧尺寸；intra_only 帧码流高 256；帧间帧显式宽 640；帧间帧 `found_ref` 选中池号 4、该项宽 640；DXVA 关键帧配帧间帧头、DXVA 帧间帧配关键帧头、DXVA intra_only 帧配 `intra_only` 为 0 的隐藏帧间帧头；`State` 为空 | 依次为 `STREAM_CAPACITY`（字段 `slice[0].SliceBytesInBuffer`，先于读码流）、`PROFILE`（`stream.profile`，值 2、0，`Expected` 0、2）、`BIT_DEPTH`（`stream.bit_depth` 12，`Expected` 10）、`FRAME_SIZE`（`stream.frame_width`、`stream.frame_height`，`Expected` 为 DXVA 的值）、`SYNC_CODE`（`0x488342`）、`SUBSAMPLING`（`stream.color_space` 7）、`HEADER_SIZE`、`FRAME_SIZE`、`FRAME_SIZE`、`FRAME_SIZE`（`ref_frame_coded_width` 640，`Expected` 320）、`FRAME_TYPE`（`stream.frame_type` 1，`Expected` 0）、`FRAME_TYPE`（`stream.frame_type` 0，`Expected` 1）、`FRAME_TYPE`（`stream.intra_only` 0，`Expected` 1）、`STATE_NULL`；同样的头在尺寸一致时通过，`found_ref` 选中的池号在 `ref_frame_map` 里找不到时不核对、通过 |
| 真实码流的非压缩头 | libvpx 一致性码流 vp90-2-09-lf_deltas 第 0 帧的前 10 字节 `82 49 83 42 00 15 F0 0E F4 10`（352×240 关键帧） | DXVA 352×240 通过；DXVA 宽 320 时 `FRAME_SIZE`，`stream.frame_width` 352，`Expected` 320 |
| 关键帧降分辨率 | 320×240 关键帧，三个参考沿用指向 1920×1080 表面的旧值；随后同一组参考的帧间帧 | 关键帧通过，`Out.MissingMask` 为 0，reg079 为 120、reg085 为 130560、reg106、reg107 为 1920、1080，reg088 为 0，reg164 为该表面的亮度；帧间帧按 `STATE`（`ref_frame_coded_width` 1920）拒绝 |
| 保留字段 | `Reserved8Bits`、`Reserved16Bits`、`Reserved32Bits`、`StatusReportFeedbackNumber` 取非 0；tile 列 6 行 2 | 写表与全 0 的底稿逐字节相同 |
| 出参省略 | `Err`、`Out` 为空 | 通过 |

- 码流底稿的前 10 字节是 320×240 profile 0 关键帧的非压缩头 `82 49 83 42 00 13 F0 0E F0 00`（帧标记、profile、`show_existing_frame` 0、关键帧、显示、同步码、色彩空间 0、宽高减 1），与真实码流 lf_deltas 第 0 帧同一排法；帧间帧的用例把这份头换成同一尺寸的帧间帧头（三个 `found_ref` 为 0、带显式宽高），与 DXVA 的帧型一致。改尺寸或 profile 的用例同时改写这份头。压缩头 32 字节全 0（帧间帧的全部更新标志位约 195 位，装得下且全为"不更新"）。
- 无效参考的两帧覆盖地址回退：亮度地址与 colmv 取当前帧，缩放恰为 `1 << 14`，参考帧号 0；reg079～087 与 reg106～111 保持 0，不拒绝。出参的缺失位图在关键帧上为 0（帧内帧不使用参考），在帧间帧上为 7。
- 跨帧状态另有两组：帧内帧的参考（关键帧与 intra_only 帧降分辨率超过 2 倍，参考仍然查槽、取宽高与帧号，缩放为 0、不拒绝；同一组参考的帧间帧三个参考全部越界，按 `REF_DIM` 拒绝；`In`、`State` 为空的字段名分别是 `in`、`state`），与上一帧段使能的保持（关键帧段关 → 帧间帧段开 → 两帧段关仍读到 1 → 关键帧读到 0 并取本帧值 → 段关的关键帧后回到 0）。
- `frame_context_idx` 的四档、容错帧的强制与上下文复位规则的全部组合在跨帧状态的用例里（`vcodec_vp9_state_frame` 的纯计算），入口用例只核对决策值落到寄存器。
- 上下文帧号的跨帧保存：关键帧建上下文 0、帧间帧写回上下文 0（帧号 2）、上下文 2 用三帧之后回到上下文 0，reg099 交回 2；从未建立的上下文 1 读缺省表、reg099 为 0。期望值按 MPP 的 `prob_ref_poc` 逐帧模拟得出 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:548-597]。

## 参考尺寸界与参考位深的用例

规则见 [design.md](design.md) 的"参考与缩放"一节。真实输入取 libvpx 一致性码流 vp90-2-21-resize_inter_320x180_5_1-2 第 0～11 帧的非压缩头（按规范第 6.2 节逐帧解析该码流所得：第 10 帧本帧 160×90、三个参考 320×180；第 11 帧 LAST、GOLDEN 160×90，ALTREF 320×180），按"八个参考槽记表面号与编码宽高"的模拟逐帧提交；其余是在第 11 帧上改槽的宽高、表面号或状态里位深的设想值。

| 项 | 输入 | 期望 |
|---|---|---|
| 真实：第 10 帧 | 第 0～10 帧依次提交 | 接受，`RefDimMask` 与 `MissingMask` 为 0，三个参考的缩放都是 `0x8000` |
| 真实：第 11 帧 | 第 0～10 帧之后 | 接受，`RefDimMask` 为 0；LAST、GOLDEN 缩放 `0x4000`，ALTREF `0x8000`，与寄存器对照台对这份码流的 MPP 读数相同 |
| 真实：提交后的位深 | 第 0～10 帧依次提交 | 各帧输出面的 `SurfaceBitDepth` 为 8 |
| 设想值：只宽越界 | 第 11 帧 ALTREF 所在槽的编码宽 336（大于 2 × 160） | 接受，`RefDimMask` 为 `0x4`；ALTREF 回退为 160×90、缩放 `0x4000`、帧号 0；LAST、GOLDEN 与真实用例逐值相同 |
| 设想值：只高越界 | 同一槽的编码高 181（大于 2 × 90），宽不变 | 同上 |
| 设想值：全部越界 | 八个槽都改为 336×180 | `REF_DIM`，字段 `ref_frame_coded_width`，取值 336；状态逐字节不变 |
| 设想值：一个缺失、其余越界 | LAST 的 `bPicEntry` 为 `0x7F`，八个槽 336×180 | `REF_DIM`（找到槽的参考全部越界），字段 `ref_frame_coded_width`，取值 336 |
| 设想值：三个都缺失 | 三个参考的 `bPicEntry` 为 `0xFF` | 接受，`MissingMask` 为 `0x7`、`RefDimMask` 为 0 |
| 设想值：位深不同 | LAST 表面的 `SurfaceBitDepth` 置 10 | `REF_FORMAT`，字段 `ref_bit_depth`，取值 10 |
| 设想值：位深未记 | 三个参考表面的 `SurfaceBitDepth` 为 0 | 不核对，接受 |
| 设想值：关键帧 | 第 0 帧上三个参考指向 4096×16、位深 10 的表面 | 接受，`RefDimMask` 为 0（帧内帧不核对尺寸界与位深） |
| 设想值：越界参考的写表 | 写表入口的 320×240 帧间帧，LAST、GOLDEN 320×240，ALTREF 宽 672（另一份 640，恰在界内） | 672 时接受，出参 `RefDimMask` 为 `0x4`、`MissingMask` 为 0；ALTREF 的 reg166 与 reg183 为当前帧的亮度与 colmv，reg092、reg093 为 `0x4000`，reg083、reg084、reg087、reg097、reg110、reg111 为 0；LAST、GOLDEN 的寄存器与 640 时逐值相同。三个参考都是 672 时 `STATE`（子码 `REF_DIM`，字段 `ref_frame_coded_width` 672），状态与缓冲不变 |

原有的单个参考越界用例（参考缩放边界的六项、帧内帧降分辨率之后的帧间帧、入口的"参考宽 4096 越界"与"关键帧降分辨率"之后的帧间帧、失败不改状态）里其余参考都缺失或同一表面，找到槽的参考全部越界，期望不变，仍按 `REF_DIM` 拒绝。

内置段与一致性码流的前提：用解析脚本统计清单里 VP9 的 21 份与变分辨率 24 份码流，每帧三个参考的宽高与本帧宽高按规范第 7.2.5 节四个条件判定，并按关键帧与 intra_only 帧的位深记参考槽的位深，末行依次是 `REFBOUND-TOTAL streams=21 frames=713 inter=690 refs=2070 out_of_range=0 all_out=0 depth_differ=0` 与 `REFBOUND-TOTAL streams=24 frames=720 inter=696 refs=2088 out_of_range=0 all_out=0 depth_differ=0`。这些码流没有越界参考与位深不同的参考，新规则下它们的写表不变：内置段的 `vdecprobe -dump -mem` 逐字节不变，寄存器对照台的读数逐行不变。

## 真实码流的单测

`rkvcodec_vp9_vectors`（vcodec_vp9_vectors_test.c，数据在生成的 vcodec_vp9_vectors_data.h）按探针 `vdecprobe -dump -c` 写出的数据文件逐帧重建库的输入。三段 libvpx v1.17.0 一致性码流：vp90-2-09-lf_deltas（352×240，32 帧）、vp90-2-02-size-66x66（66×66，11 帧）与 vp92-2-20-10bit-yuv420（160×90，profile 2，11 帧），54 个提交帧，覆盖关键帧、帧间帧、隐藏帧与 10 位。每帧把数据文件里的 `DXVA_PicParams_VP9`、片控制、码流字节与段头的假地址照原样填进库的输入，在 `vcodec_vp9_state_init` 之后按提交顺序逐帧调 `vcodec_vp9_build`，断言三样与数据文件逐字节相同：整张写表（3088 字节，含头的 magic、版本与格式号 2）、每帧块写出的差分表 8192 字节，以及出参的上下文号、读缺省表还是上下文、段图轮换与缺失参考位图（三段的第 0 帧都是关键帧，缺失参考位图为 0）。每帧的非压缩头都经入口的码流与 DXVA 一致性核对，三段的 54 帧覆盖 profile 0、profile 2（10 位）、66×66 这类不是 64 倍数的尺寸与帧间帧。跨帧的状态流转（上下文的有效与选择、段图轮换、上一帧信息、上一帧 colmv 的换置）由后面帧的逐字节断言间接覆盖：任何一帧的跨帧值错，其后帧的写表就对不上。reg099 不为 0 的五个提交帧另逐值核对，期望值取 MPP 的解析器与 HAL 对同一码流写出的值（寄存器对照测试台的读数）：lf-deltas 第 2、15、16 帧为 1、2、15，size-66x66 与 10bit-yuv420 的第 2 帧为 1。表面表 128 项按段头数组填前 10 项，预留区取开发板实测的 `[0x200000, 0x10200000)`。

lf-deltas 段的关键帧（第 0 帧）与第一个帧间帧（第 1 帧）另把参数段与地址段的每一条（两帧各 119 条）按期望值逐条核对，地址标志一并核对（该是地址条目的恰为第 2.3 节的 44 个，其余写普通值 0）。期望值由 MPP 的 VP9 解析器与 HAL 对同一码流实际运行导出：关键帧与第 1 帧的 `first_partition_size` 分别为 147 与 92；无效参考的 reg079～087 和 reg106～111 为 0，reg132 为 0，reg270 为 `0x311300FF`，段图第 0 帧 reg169 取第 1 块，reg168 指上下文块加 40960 的全 0 段图区（关键帧与过去独立，这一项与 MPP 不同，见 [design.md](design.md) 的"与过去独立的帧上的上一帧段图与上一帧 colmv"一节）；第 1 帧 reg168 取第 1 块、reg169 取第 0 块。两帧 tx_mode 都是 4（TX_MODE_SELECT）、帧间帧参考方式 0（单参考）[参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:845-898][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:524-532][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:701-779][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:189-194]。

首帧另有两项回归，以开发板上实测到的错误写表为反例：reg075 期望 `0x00048000`（帧内帧的 `last_intra_only` 置 1），不得是 `0x00008000`；reg170 期望当前表面 0 的 colmv，不得是 0；第一个帧间帧的 reg170 同样取表面 0 的 colmv。两项期望分别来自 MPP 在写 reg075 前的帧内状态设置与首次出表的 `pre_mv_base_addr` 回退；reg103 在首次出表取上一帧状态，首帧为 `0x0EF00000` [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:469-484][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:649-669][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:762-778]。

第 1 帧是隐藏帧，第 2 帧仍断言 reg170 为表面 0 的 colmv，不能把隐藏帧表面 1 提前变成参考；另有“关键帧→隐藏帧→显示帧→下一帧”的纯状态用例，分别核对参考地址与最近输出地址。

## 开发板判据

两个切片在开发板上判这一库（同目录 `board-checks.psd1`）：`direct` 运行探针的直接提交路径（`vdecprobe -vp9`：内置三段每帧比 CRC32，另核出错状态字、页表与内核日志），`d3d11dec` 判 D3D11 视频接口一侧。两片都已在开发板上通过，见下文验证记录。

- `vdecprobe -d3d11caps`：不带 `-anyadapter` 时 profile 表应有 VP9 profile 0 与 profile 2（profile 2 只收 P010，两者都没有专利开关）；`caps_config_vp9` 要求 VP9 的配置里有一项 `ConfigBitstreamRaw` = 1（Chromium 的要求）。`-expect-h264 off` 时 VP9 两项照判。
- `vdecprobe -d3d11dec`：VP9 四项 `dec_vp9_array`（10 层数组，层数 = 表面池上限）、`dec_vp9_separate`（每帧一块单层纹理，号与层号不同）、`dec_vp9_counters`（`Done` 增加提交的帧数）与 `dec_vp9p2_build`（建 profile 2 的解码器与 P010 输出视图，不提交帧）。前三项解 `vp9-conf-lf-deltas` 与 `vp9-conf-size-66x66` 两段 profile 0 向量，显示帧的 CRC32 与 `-vp9` 组同一份；`vp9-conf-10bit-yuv420` 是 profile 2，不在这里逐帧解，每一项写一行 `INFO` 说明。电脑上（NVIDIA GeForce RTX 4070 SUPER）`dec_vp9_array` 与 `dec_vp9_separate` 已把 lf-deltas 的 30 个显示帧解对（CRC 全同），66×66 一段因该显卡 `GetVideoDecoderConfigCount = 0` 记 `SKIP`；`dec_vp9_counters` 因带 `-anyadapter` 不开 KMT 设备记 `SKIP`。
- profile 2 的逐帧解码只在直接提交路径（`-vp9` 的第三段）上判；经 D3D11 的 10 位输出见 [10 位输出的测试](../../d3d11-video/ten-bit/testing.md)。`vdecvecgen -vp9` 的参照 CRC 只用于直接提交路径与本库的单测。
- `vdecvecgen -mp4 <文件> -vp9` 在本机试过一次：Sink Writer 的 `AddStream`（目标类型 `MFVideoFormat_VP90`）、设 NV12 输入、写入 300 帧都成，`Finalize` 回 `0xC00D4A45`（`MF_E_SINK_HEADERS_NOT_FOUND`），即 MP4 接收器收不到 VP9 的编码头。没有生成可用的 VP9 短片，人眼补看播放的可选项因此没有素材；这个可选分支没有留在程序里。

## 上板失败的离线复核

开发板实测首个超时作业的 174 步回放与电脑上同帧 `-dump` 逐项对照：库的 164 项全部相同（地址按实际分配映射后相同），其余 10 步是内核自管的启动、中断与页目录操作，传输不是差异来源。用 `vdecvecgen -vp9 <头文件> -save-ref <目录>` 导出系统解码器的参照帧，与板上保存的三个关键帧按 8×8 块比较，结果如下。差值幅度是整个平面的平均绝对差；10 位按右移 6 位后的 10 位样值计算。

| 关键帧 | 第一个不同块与样值（板上 / 参照） | 不同块分布 | 亮度 / 色度平均绝对差 |
|---|---|---|---|
| `lf-deltas-0` | 亮度 (0,0)：128 / 89 | 亮度 1320/1320、色度 660/660，全帧 | 72.977 / 19.720 |
| `size-66x66-0` | 亮度 (0,0)：30 / 14 | 亮度 81/81、色度 45/45，全帧 | 39.521 / 9.560 |
| `10bit-yuv420-0` | 亮度 (0,0)：0 / 438 | 亮度 240/240、色度 120/120，全帧 | 399.272 / 304.088 |

三帧都从第 0 块起错，因此先查整帧起点与概率路径。MPP 的输入包仍从帧标记起交给硬件，reg016 是补零后的整帧长度、reg064 为 0、reg078 为帧长减压缩头长度；缺省表的分割组序、UV 行序与系数 27 字节分段也和参考一致。实际差异落在跨帧寄存器：帧内帧的 reg075 没有置 `last_intra_only`，reg170 没有执行首次出表的当前 colmv 回退，并在隐藏帧后提前把隐藏帧输出当成参考。修正后的 Mesa x64 单测共 138 项，137 通过、1 跳过、0 失败；三段 54 帧的写表与差分表逐字节重建通过；之后开发板实测通过（见下文验证记录）。

### MPP 实际产出逐值对照

把 `size-66x66-0` 与 `10bit-yuv420-0` 的前几 KB 输出同探针提交前的缺省表、帧上下文、差分表、段图、行缓冲、计数区和补零码流逐段比较，没有长字节串匹配；10 位先按同一紧凑格式重打包再比。因此这些输出不能用来证明某一块内存被错接到输出地址；硬件运行后的计数与行缓冲内容不在保存文件里，不能进一步据此判读。

随后把 MPP 的 `vp9d_parser.c`、`vp9d_codec.c`、`hal_vp9d_com.c`、`hal_vp9d_vdpu34x.c` 与公共 VDPU34x 函数编成只在电脑上用的对照工具，对三段的关键帧和第 1 个帧间帧实际运行。工具用 MPP 自己的 legacy stride 算式，并记录 `mpp_dev_set_reg_offset` 的最终地址偏移；不是手算对照。初次结果：缺省表 4864 字节与六份码流补零相同，六张差分表共 503 个字节不同；普通寄存器的主要差异如下。

- 探针的 tile 上限少减 1，`lf-deltas` 两帧多读一位，`first_partition_size` 由 147/92 错成 294/184。
- 压缩头系数只读 2 个节点，MPP 与规范读 3 个，后续更新项全部错位；帧间 uv 段末尾另有 23 个 `0xFF` 保留字节。
- 无效参考的 reg079～087 和 reg106～111 应为 0，reg132 应为 0；段图 reg168/169 的方向与 MPP 相反；reg270 应为 `0x311300FF`；段预测概率要沿用非压缩头解析值，不能固定写 255。

修正后六张差分表的 8192 字节逐项全同，码流仍全同。每帧剩余差异只有内核自管的 reg010/011 与统计偏移、项目有意分档的 reg032 超时值，以及段图地址的分配方式：MPP 用两块固定 288 KiB，本探针按实际尺寸取 4 KiB 的倍数，逻辑第 0/1 块已一致 [参考: ext-src/rockchip-mpp/mpp/codec/dec/vp9/vp9d_parser.c:845-1017][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.c:1437-1906][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:460-848][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:177-196]。

对照工具还导出三个关键帧各 164 条的可重定位写表。`vdecprobe -vp9-regs <文件>` 只在关键帧用它替换库的写表，普通值原样保留，地址项换成本探针的分配；帧间帧不变，H.264 与 PCM 不经过这条路径。`-dump -vp9-regs <文件>` 在电脑上打印换算结果而不提交，492 项（3 × 164）已核普通值与 MPP 相同、地址与探针布局相同。板上若 MPP 关键帧写表能解对，问题在本库值；若仍错，查内核自管步骤、时钟、缓存或 IOMMU。

### 10 位输出的离线判定

profile 2 一段（`vp9-conf-10bit-yuv420`，160×90）在 8 位两段全部通过之后仍有 10 个显示帧 CRC 不对，改用 MPP 导出的关键帧写表后输出逐字节不变。离线判定的做法与结论：

- 探针 `-save` 的 `.p010` 是把硬件写的紧凑 10 位按探针的拼法拆出的样值。旧拼法（每 5 字节一组，前 4 字节是低 8 位，第 5 字节每 2 位是一个样本的高 2 位）用到每组的全部 40 位，可以无损还原成硬件写的原样字节。
- 还原后按三种拼法重拆，与 `vdecvecgen -vp9 <头文件> -save-ref <目录>` 的参照逐样本比较。旧拼法：每帧亮度约 13,400/14,400、色度约 6,650/7,200 个样本不同。高位在前的连续 10 位：几乎全部不同。低位在前的连续 10 位：10 帧的亮度 14,400 个与色度 7,200 个样本全部相同，计算的 CRC32 与向量头的期望值逐帧相同（关键帧 `0x47EE632A`）。
- 结论：硬件的 10 位输出正确，写表与内存表不用改；错在探针对紧凑 10 位位序的理解。正确的排法见 [reference.md](reference.md) 的输出格式一段，探针的拆包与 `-save` 已按它改，期望 CRC 不变。行距 256、数据区 200 字节与色度 45 行的取法都无误。
- 探针单测 `vp9-unpack10` 输入开发板实测的关键帧亮度、色度第 0 行前 32 字节，期望值取参照解码器同一位置的 25 个样本。

## 容错帧变分辨率码流的离线核对

libvpx 的 `vp90-2-21-resize_inter_*` 一组 24 份码流，每份 30 帧，全部帧都是容错帧（`error_resilient_mode` 为 1）；第 0 帧是关键帧，第 1～9 帧开段并以 `segmentation_temporal_update` 为 1 预测段号，第 10 帧起变到原尺寸的 1/2 或 3/4。开发板实测 `vp90-2-21-resize_inter_320x180_5_1-2` 第 0～7 帧通过、第 8 帧起各帧输出不同；第 8 帧及其三个参考都是 320×180，不是缩放参考帧。同一包上不是容错码流、但同样用段号预测的 `vp90-2-09-aq2` 与 `vp90-2-15-segkey_adpq` 逐帧通过。

电脑上已核对、与 MPP 或规范一致的项：

- 写表与 MPP 逐项相同：寄存器对照台对这一组 24 份，`CONF-ORACLE streams=24 clean=24 unknown=0 trunc=0 segerr=0 exit=0`。其中 4 份（320×180 与 320×240 的 `_1-2`）第 11～29 帧上一帧段 feature 的 `0x110`、`0x114` 两边不同，原因是探针的 DXVA 按 libvpx 在容错帧清段 feature 而 MPP 的解析器不清，那几帧不开段；对照台按已知差异 `vp9-prev-seg-feature-cleared` 计，依据见 [对照台的测试](../../testing/reg-oracle/testing.md) 的"一致性码流的未解释差异"一节。第 0～10 帧除已登记的超时档（reg032，已知差异 `timeout-tier-vp9`）与已登记的地址偏移（偏移布局表与地址落点表，见下面"电脑上的读数"的"寄存器对照台"一条）外，没有未登记的值、内存表或地址偏移差异。
- 缩放：按规范第 8.5.2.3 节只由帧头计算每个帧间帧三个参考的 `xScale`、`yScale` 与参考宽高，与 `vdecprobe -scan -vp9 -file <码流> -regs` 写出的 reg088～093、reg106～111 逐值比较：`SCALE-CHECK streams=24 values=8352 mismatch=0 frames10_11_values=576 frames10_11_mismatch=0 range_violations=0 result=PASS`。
- 缓冲：段图每个 64×64 超块 32 字节（本库 `vcodec_vp9_layout.c` 的 `vcodec_vp9_layout`），与 MPP 同式 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:66-72]；缺省表在上下文块偏移 0，写回只到第 0～3 个上下文（`vcodec_vp9.h` 的 `VCODEC_VP9_CTX_OFFSET`），不改写缺省表；计数区 16384 字节（`vcodec_vp9.h` 的 `VCODEC_VP9_COUNT_SIZE`）不小于 MPP 的 13208 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_com.h:61]，与差分表不重叠；行缓冲各段按公共系数算（`vcodec_layout.c` 的 `vcodec_layout_rcb`），不小于 MPP 先按公共算式、再对 VP9 细化后的各段大小 [参考: ext-src/rockchip-mpp/mpp/hal/rkdec/common/vdpu34x_com.c:57-74][参考: ext-src/rockchip-mpp/mpp/hal/rkdec/vp9d/hal_vp9d_vdpu34x.c:269-324]；码流块每帧整块清 0 后再拷入，补零之外没有上一帧的残留。
- 参考读出图像底边：可能，证据偏向排除。高不是 8 的倍数的 66×66 与 160×90 两段在开发板上逐帧通过，硬件很可能按 reg107 的参考高夹取 [推断]；探针每帧提交前只把当前输出面填 0xCD，当前输出面不被任何参考槽占用，不改写参考面图像之外的行（`vdecprobe_vp9dec.h` 的 `Vpd9Frame`）。
- 上一帧状态寄存器：第 8 帧的 reg067～075、reg094 与 reg103 与 MPP 逐项相同（对照台第 0～10 帧在这些寄存器上没有差异）。帧内帧上本库与 MPP 都把 reg094 的 ref_deltas 与 reg075 的 mode_deltas 写 0，而规范的缺省值是 1、0、-1、-1，帧内帧之后的帧解码正确，说明硬件在帧内帧上自行复位这两组偏移 [推断]。
- 探针 `-file` 与 `-scan` 的差别：两条路径共用 `VcfBuildVp9`（建段、拆超帧、解帧头）与 `Vpp9FrameBuild`（填 DXVA、轮换参考槽），写表由同一个库计算；`-file` 只多两步，即提交前把当前输出面填 0xCD、把码流块整块清 0 后再拷入本帧（`vdecprobe_vp9dec.h` 的 `Vpd9Frame`），两步都不改变硬件读到的参考与码流内容。

本库在这一类帧上按规范给出与过去独立的两项硬件输入，这两项与 MPP 不同（规则与依据见 [design.md](design.md) 的"与过去独立的帧上的上一帧段图与上一帧 colmv"一节）：

- 段号预测：帧内帧、容错帧与宽高变化的帧，本库的 reg168 指上下文块里的全 0 段图区；MPP 的 reg168 指上一帧写过的段图。硬件不自行屏蔽这次读取时，按 MPP 的写法出错的只有"预测标志为 1、上一帧该处段号不为 0、本块有非零残差"的块，首个出错帧取决于内容 [推断]。
- 上一帧运动矢量：帧内帧与容错帧，本库的 reg170 指本帧输出面自己的 colmv（与 Linux 主线相同）；MPP 的 reg170 在这组码流里一直指关键帧的 colmv。

电脑上的读数：

- 寄存器库单测：`rkvcodec` 套件 `Ok: 20`、`Fail: 0`（测试程序拆分后为 `Ok: 25`）。`rkvcodec_vp9_state`（拆分前在 `rkvcodec_vp9`）以这组码流 `vp90-2-21-resize_inter_320x180_5_1-2` 第 0～10 帧与 `vp90-2-09-aq2` 第 0、1 帧的帧头取值逐帧过跨帧决策：320×180 一段每帧（全是容错帧，第 10 帧另有宽高变化）的 reg168 读全 0 区、reg170 指本帧 colmv，第 8 帧的输出表面与参考表面与开发板诊断行相同；aq2 第 1 帧（不容错、开段且预测段号）reg168 取关键帧写出的那一块、reg170 取关键帧的 colmv。另以设想值核对不容错的宽高变化帧（读全 0 区、colmv 照旧）、`intra_only` 帧；写表入口在关键帧、帧间帧、容错帧与其后帧间帧上 reg168、reg169、reg170 的地址由 `rkvcodec_vp9_build` 核对。
- 上下文块：`vcodec_vp9_ctx_init` 之后全 0 区逐字节为 0、缺省表不变；容量为 40960（只够前五格、不含全 0 区）时以 `SIZE` 拒绝，字段 `size`、取值 40960。
- 寄存器对照台：这组 24 份是 `CONF-ORACLE streams=24 clean=24 unknown=0 trunc=0 segerr=0 exit=0`，其中 4 份按已知差异计，原因见上面"写表与 MPP 逐项相同"一条；VP9 清单的逐份读数见 [对照台的测试](../../testing/reg-oracle/testing.md)。对照台比较地址寄存器时只核两边都不为 0，块内偏移另行比较。reg168、reg170 的块内偏移在偏移布局表里登记了落点规则，只核我方地址的落点、不比 MPP 的偏移：reg168 按 `SEGMAP`（落在段图块里，块内偏移按 4 KiB 对齐且不超过块大小的一半），reg170 按 `SURFACE_COLMV`（落在某块表面里 4:2:0 数据区之后的 colmv 起点）。上述帧上两处与 MPP 的不同另登记在 `regoracle_known.h` 的地址落点表 `RoKnownPlace`：`vp9-segmap-last-zero`（reg168 在 `ctx` 块偏移 40960 的全 0 段图区）与 `vp9-prev-colmv-self`（reg170 与当前帧 colmv 的 reg131 同址），两项的条件都是 reg075 的段图轮换位 bit15 为 1；落点与条件都成立时记为已知差异，不成立时记为未解释的地址偏移差异。

判定验证记录里第 8 帧起出错原因的开发板证据：

1. 这组 24 份各运行一次 `vdecprobe -vp9 -file <码流> -md5 <清单>`。全部逐帧通过时，验证记录里第 8 帧起的出错来自硬件在容错帧上用上一帧的真实段号作预测。
2. 仍有失败的码流加 `-save <目录>` 存下出错帧，与 `ffmpeg` 解出的参照帧按 8×8 块比较：只在高度不是 8 的倍数的尺寸上失败时，查参考读出图像底边的夹取；成片的预测块整体错位时，查运动矢量一侧。
3. 回归：内置 `-vp9` 与不是容错码流的 `vp90-2-09-aq2`、`vp90-2-15-segkey_adpq` 仍逐帧通过。

第 1、3 条是常设切片 `VID-REG-VP9:resize-inter`（同目录 `board-checks.psd1`），另加关键帧降分辨率超过 2 倍的 `vp90-2-05-resize.ivf` 一份：

- 码流包由 `python -I tools/board/vconf-vp9-resize.py` 生成，写到 `mesa/tests/out/vconf/vp9-resize.zip`，分 `resize`（24 份）、`keyresize`（1 份）、`regress`（2 份）三组。
- 板上的 `tools/board/vconf-md5.ps1` 逐份运行驱动包里的 `vdecprobe.exe -vp9 -file <码流> -md5 <清单>`，原样打印 `CONF` 行。每组末行形如 `VP9-RESIZE streams=24 pass=24 fail=0`。
- 判据是三组末行全部通过、内置 `-vp9` 末行 `fail=0`、内核日志没有 E 级行。
- 不画屏，不需要有人在场。按开发板实测约 25 分钟：探针 `-file` 每帧约 1 秒，30 帧的一份约 38～58 秒。第 2 条要按失败的份另做，不在切片里。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.2045 | 格式号通过：内核受理格式号 2，`-reject -empty` `pass=24 fail=0`，格式号 3 按原因码 3 拒绝；`-pcm -h264` 仍全过。不通过：ARM64 `-vp9` `pass=10 fail=50`，x64 相同，再次运行结果相同；通过的只有准备项与 4 个隐藏帧（隐藏帧不比 CRC）。三段的显示帧全部不对，分两类：一类作业超时（`0x380 = 0x00000023`，bit5 超时，出错位置 (0,0)，没有页错误，`lf-deltas` 段 32 帧中 27 帧，含关键帧）；一类几十到几百微秒就报帧完成（`0x380` 末值 `0x107`，状态字全 0、`slices 0`），输出写满但 CRC 不对（两个小尺寸段的关键帧在内）。每段第一帧在 16 行对齐高度以下写出的行数：`lf-deltas` 亮度 0/16，`size-66x66` 亮度 0/48、色度 0/16，`10bit-yuv420` 亮度 0/32、色度 0/16。 |
| 2026-11-10 | 30.0.1110.2253 | 不通过：ARM64 `-vp9` `pass=10 fail=50`，x64 `-pcm -h264 -vp9` `pass=27 fail=50`（H.264 与 PCM 全过），`-reject -empty` `pass=24`。每次 32 个作业超时（出错位置 (0,0)，没有页错误）。帧内帧上一帧帧内标志与参考 colmv 的修正已写进硬件（关键帧写表与上一次相比只有这两项不同），三个关键帧的输出与上一次逐字节相同，帧间帧的输出变了、仍不对。关键帧 `size-66x66-0` 27 us、`10bit-yuv420-0` 42 us 即报完成，`slices 0`；`lf-deltas-0` 超时。 |
| 2026-11-11 | 30.0.1111.109 | 部分通过：profile 0 两段（`vp9-conf-lf-deltas` 32 帧、`vp9-conf-size-66x66` 11 帧）每帧 `PASS`，作业都是 `done (done)`，352×240 关键帧 419 us；ARM64 `-vp9` `pass=50 fail=10`，x64 `-pcm -h264 -vp9` `pass=67 fail=10`（H.264 与 PCM 全过），`-reject -empty` `pass=24`，内核日志 E 0，`video_jobs` `fail 0, timeout 0`。不通过：profile 2 `vp9-conf-10bit-yuv420` 的 10 个显示帧 CRC 不对，硬件写满全部行；三个关键帧改用 MPP 实际运行导出的写表（`-vp9-regs`）后，8 位两个关键帧 `PASS`，10 位关键帧的 CRC 与本库写表逐字相同。 |
| 2026-11-11 | 30.0.1111.109（探针改正紧凑 10 位的拆包） | 通过：ARM64 `-vp9` `pass=60 fail=0`，三段每帧 `PASS`，其中 `vp9-conf-10bit-yuv420` 11 帧全过；x64 `-pcm -h264 -vp9` `pass=77 fail=0`；`-reject -empty` `pass=24 fail=0`；内核日志 48 个作业 `done (done)`，没有错误、超时与页错误。硬件的紧凑 10 位输出正确，上一行的不对是探针按错误的位序拆包。 |
| 2026-11-12 | 30.0.1112.120 | 通过（接到 D3D11 视频接口之后的直接提交部分）：`-reject -empty` `pass=24 fail=0`；`-pcm -h264` `pass=23 fail=0`；ARM64 `-vp9` `pass=60 fail=0`，视频作业完成计数加 54，失败与超时计数不变；x64 `-pcm -h264 -vp9` `pass=77 fail=0`；各步内核日志 E 0，没有超时、页错误与引擎复位。每段第一帧在 16 行对齐的高度之上、64 行对齐的高度之下被写过的行数：`vp9-conf-lf-deltas-0` 亮度 0/16、色度 0/0，`vp9-conf-size-66x66-0` 亮度 0/48、色度 0/16，`vp9-conf-10bit-yuv420-0` 亮度 0/32、色度 0/16，解码单元没有写这些行。能力：专利开关不设时 `-d3d11caps -expect-h264 off` `pass=8 fail=0`，报 VP9 profile 0，profile 2 因 10 位输出未就绪不报，解码配置 `ConfigBitstreamRaw=1`；打开 H.264 开关后 `-d3d11caps -expect-h264 on` `pass=11 fail=0`。`-d3d11dec` 组不通过，三个 VP9 项没有运行，见 [解码器与输出视图的测试](../../d3d11-video/decoder/testing.md) 的验证记录。 |
| 2026-11-29 | 30.0.1129.546 | 部分通过（一致性码流）：内置 `-vp9` `RESULT pass=60 fail=0 exit=0`；`-vp9 -file` 的 `vp90-2-09-aq2` 100/100、`vp90-2-15-segkey_adpq` 150/150 通过，内核日志 E 0。不通过：`vp90-2-21-resize_inter_320x180_5_1-2` `result=fail frames=30/30 first_bad=8`，第 0～7 帧通过，第 8 帧起每帧输出不同；作业都完成，没有超时与页错误，输出行全部被写。原因未查明，候选与区分做法见上一节。 |
| 2026-12-04 | 30.0.1204.157 | 通过（D3D11 一侧）：`-d3d11dec` `RESULT pass=25 fail=0 exit=0`，VP9 四项 `dec_vp9_array`、`dec_vp9_separate`、`dec_vp9_counters`、`dec_vp9p2_build` 全部 `PASS`，各帧 CRC 与期望相同（例如 `vp9-conf-lf-deltas-0` `0xC43AFB01`）；`-d3d11caps` `pass=17 fail=0`；内核日志没有页错误与超时。 |
| 2026-12-04 | 30.0.1204.629 | 满足（变分辨率与回归码流的解码），切片判定不通过只因时限（后 4 份与 `segkey_adpq` 的探针输出另从开发板取回）：`vp90-2-21-resize_inter_*` 24 份全部 `result=pass frames=30/30`，含此前第 8 帧起出错的 `320x180_5_1-2`；`vp90-2-05-resize` 10/10；`vp90-2-09-aq2` 100/100；内置 `-vp9` `RESULT pass=60 fail=0 exit=0`；内核日志 E 0。`vp90-2-15-segkey_adpq` 到单份时限 120 秒时已解到第 109 帧、此前各帧 `PASS`。探针每帧约 1 秒，`resize` 一步 930 秒没跑完（板上进程继续跑完了后 4 份），时限已按实测放宽 |
| 2026-12-10 | 30.26.1210.1245 | 通过：切片 `VID-REG-VP9:resize-inter` 在时限内跑完，`vp90-2-21-resize_inter_*` 24 份、关键帧变分辨率 1 份、回归码流 2 份都是 `result=pass`，没有 `result=fail`；内置 `-vp9` `RESULT pass=60 fail=0 exit=0`。同包 `VID-REG-VP9:direct` 通过，30.26.1210.1631 上 `d3d11dec` 通过 |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-REG-VP9[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

共用的 `vcodec_layout.*`、`vcodec_bits.h`、`vcodec_rbsp.h` 与写表规则写在[公共层](../common/testing.md)的表里，本表不重复：它们一改，公共层与用到它们的格式都要重跑，各自的读数由各自的表判。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/rockchip/vcodec/vcodec_vp9*`、`mesa:src/rockchip/vcodec/vdpu381_vp9_regs.h`、`!mesa:src/rockchip/vcodec/*_test.c`、`!mesa:src/rockchip/vcodec/*_data.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites rkvcodec` | `^meson test 退出码 0（` |
| `direct` | 切片 | `VID-REG-VP9:direct` | — |
| `d3d11dec` | 切片 | `VID-REG-VP9:d3d11dec` | — |
| `resize-inter` | 切片 | `VID-REG-VP9:resize-inter` | — |

- `VID-REG-VP9:d3d11dec` 与 AV1、H.264、HEVC 的同名切片共用 `Share = 'vdec-d3d11dec'`，同批只运行一次 `vdecprobe -d3d11dec`（开发板实测 16.4 s，预算 30 s），各片只判本格式的项。
