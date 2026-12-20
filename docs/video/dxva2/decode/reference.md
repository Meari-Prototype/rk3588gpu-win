# 解码能力与格式

上级：[DXVA2 解码](README.md)。

本文件写 D3D9 用户态驱动对八个解码能力类型（`D3DDDICAPS_GETDECODEGUIDCOUNT` ～ `D3DDDICAPS_GETDECODECONFIGURATIONS`）的回答：每个类型的入参、出参与字段布局，报告的 GUID，每个 GUID 的解码目标格式、压缩缓冲与解码配置，这些取值的来源，以及拒绝时的原因。取值与 D3D11 一侧同一份来源：GUID 与报告条件取公共层 `VideoCaps.h` 的 profile 表与门槛函数，缓冲大小取同一组算式，配置取同一个函数；D3D9 一侧只把结果换成 D3D9 DDI 的字节布局。

- 判定与布局：纯逻辑头 `D3D9VideoCaps.h` 第 5 节（单测 `D3D9VideoCaps_test.cpp` 第 7～13 组）。
- 接线：`D3D9Adapter.cpp` 的 `D3D9VideoDecodeCapsQuery`（`D3D9GetCaps` 的默认分支按 `D3D9VideoCaps.h` 的分流表把 `VGROUP_DECODE` 一组交给它）。
- 两个专利开关的读法：`D3D9VideoCaps.h` 第 8 节（单测同文件第 22 组）；接线 `D3D9VideoCaps.cpp` 的 `D3D9VideoRegSwitch`，见本文第 8 节。

## 1. 报告的条件

一个解码 profile 报不报，判据与 D3D11 一侧逐项相同，次序也相同（`VideoCaps.h` 的 `BuildProfilePlan`）：

1. 该编码的寄存器库就绪（现在没有停在这里的行；VDPU121 的六行已接线，见下文表后一段）。
2. 该 profile 的输出格式就绪（现在没有停在这里的行）。
3. 该格式可解码（`CodecNodeAvailable`）：VDPU121 的六行只看 VDPU121 有节点（解码器的主上下文在本单元，不要求 VDPU381 的节点，也不看视频是否在运行）；其余格式还要 VDPU381 有节点、该格式所在单元有节点且视频在运行——H.264、HEVC、VP9 在 VDPU381，AV1 在 VDPU981。读数取内核转义 `0xE08 VIDEO_STATE` 的五项（`Size`、`Version`、`Nodes`、`VideoEnable`、`Running`），单元在哪个节点上取节点映射（见下文"节点映射"），门槛在 `CodecNodeAvailable` 一处，`Nodes` 不参与。
4. 有专利开关的 profile 开关为开：H.264 看 `VideoDecodeH264`，HEVC Main 与 Main10 看 `VideoDecodeHevc`；VP9 与 AV1 没有开关。开关没读到值（键里没有值、类型不对）按关，归类与日志行见第 8 节。

| 编码格式 | profile GUID | 输出格式 | 开关 | 单元 |
|---|---|---|---|---|
| H.264 | `DXVA_ModeH264_E`（别名 `DXVA_ModeH264_VLD_NoFGT`）`[SDK: um/dxva.h:73]` | NV12 | `VideoDecodeH264` | VDPU381 |
| HEVC Main | `DXVA_ModeHEVC_VLD_Main` `[SDK: um/dxva.h:98]` | NV12 | `VideoDecodeHevc` | VDPU381 |
| HEVC Main10 | `DXVA_ModeHEVC_VLD_Main10` `[SDK: um/dxva.h:99]` | P010 | `VideoDecodeHevc` | VDPU381 |
| VP9 Profile 0 | `DXVA_ModeVP9_VLD_Profile0` `[SDK: um/dxva.h:111]` | NV12 | 无 | VDPU381 |
| VP9 Profile 2 | `DXVA_ModeVP9_VLD_10bit_Profile2` `[SDK: um/dxva.h:112]` | P010 | 无 | VDPU381 |
| AV1 Profile 0 | `DXVA_ModeAV1_VLD_Profile0` `[SDK: um/dxva.h:115]` | NV12、P010 | 无 | VDPU981 |

D3D9 一侧用的就是这张表的这六个 GUID，值与 D3D11 一侧逐字节相同（`VideoCaps.h` 的 `PROFILE_TABLE`）。`PROFILE_TABLE` 另有 VDPU121 单元（单元号 4）的六行：MPEG-2、MPEG-1、MPEG-2 与 1、MPEG-4 Part 2 Simple、MPEG-4 Part 2 Advanced Simple（无 GMC）、VP8。这六行的寄存器库与解码路径已接线：VDPU121 的单元有节点时报出（解码组十二个 GUID，前六个次序不变、六个旧格式按表序在后），没有节点时不报，状态 `node-unavailable`：14、15 两类不列它们，16～21 六类对它们的 GUID 按 `not-reported` 拒绝（GUID 在表里，不归 `unknown-guid`），汇总行的 `not-reported=[...]` 逐行写出。DXVA2 的应用层头里没有 AV1 的 `DXVADDI_Mode*` 名字，AV1 行用 `dxva.h` 的同值 GUID；D3D9 运行时把 GUID 当不透明值转交 `[推断]`，驱动文档也没有写 DXVA2 的 GUID 只能取某一份清单 `[网页: providing-capabilities-for-video-decoding.md 的 GETDECODEGUIDCOUNT 一段]`。

视频不可用（`VideoEnable` = 0）时内核不为视频上电，`Nodes` = 1、`Running` = 0，一个 profile 都不报：14、15 两类回 0 项、返回值仍是 `S_OK`；16～21 六类对每个 GUID 回 `E_INVALIDARG`，原因写 `not-reported`。原因不在这里逐类型重复写，第一次读适配器的视频读数时写的那行 `video: caps summary`（行形与 D3D11 一侧相同，前缀 `d3d9ddi: `）的 `not-reported=[...]` 已逐行给出，例如 `H.264:node-unavailable`、`HEVC Main:switch-off`。

### 节点映射

D3D9 一侧在第一次读适配器的视频读数时（`D3D9VideoCaps.cpp` 的 `D3D9VideoCapsAcquire`），在按 QKGR 认出的本 GPU 适配器上、读 `0xE08` 与两个开关之前查节点元数据，按名字记下各视频单元的节点序，存进该适配器的槽位（`D3D9Video.h` 的 `struct D3D9VideoCaps`）。查询与判定与 D3D11 一侧是同一份（`AdapterPvQuery.h` 的 `AdapterPvQueryNodes`、`VideoCaps.h` 的 `VideoNodeMapAdd`），名字表、判定次序、拒收行与汇总行的 `node-map …` 一段见 [D3D11 能力的参考](../../d3d11-video/caps/reference.md)的"节点映射"；D3D9 的拒收行行首是 `d3d9ddi:`。AV1 关、编码开时（节点 2 是编码节点）AV1 不报，与 D3D11 一侧相同。没有认出本 GPU、gdi32 缺导出或枚举失败时映射全 0，一个解码 profile 都不报，汇总行写 `node-map not-read (<原因>)`。

## 2. 八个类型

类型值 `[SDK: um/d3dumddi.h:2102-2109]`；每个元素的大小由 `D3D9Adapter.cpp` 对 SDK 结构的 `static_assert` 锁住。

| 类型 | 值 | 入参（`pInfo`） | 出参（`pData`） | 项数 |
|---|---|---|---|---|
| `GETDECODEGUIDCOUNT` | 14 | 无 | 一个 `UINT` | — |
| `GETDECODEGUIDS` | 15 | 无 | `GUID` 数组 | 报出的 profile 数 |
| `GETDECODERTFORMATCOUNT` | 16 | 一个 `GUID` | 一个 `UINT` | — |
| `GETDECODERTFORMATS` | 17 | 一个 `GUID` | `D3DDDIFORMAT` 数组（`UINT` 每个） | 该 profile 的输出格式数 |
| `GETDECODECOMPRESSEDBUFFERINFOCOUNT` | 18 | `DXVADDI_DECODEINPUT` | 一个 `UINT` | — |
| `GETDECODECOMPRESSEDBUFFERINFO` | 19 | `DXVADDI_DECODEINPUT` | `DXVADDI_DECODEBUFFERINFO` 数组（16 字节每个） | H.264、HEVC 四类；VP9、AV1 三类 |
| `GETDECODECONFIGURATIONCOUNT` | 20 | `DXVADDI_DECODEINPUT` | 一个 `UINT` | — |
| `GETDECODECONFIGURATIONS` | 21 | `DXVADDI_DECODEINPUT` | `DXVADDI_CONFIGPICTUREDECODE` 数组（100 字节每个） | 报出时为 1；未报出的 profile 按 `not-reported` 拒绝 |

16、17 两类的入参只有一个 GUID，其余四类是 `DXVADDI_DECODEINPUT`（GUID 指针加 `DXVADDI_VIDEODESC`）`[网页: providing-capabilities-for-video-decoding.md 的各类型一段]`；`DXVADDI_DECODEINPUT` 的第一个成员是 GUID 指针 `[SDK: um/d3dumddi.h:2358-2362]`。

`DXVADDI_CONFIGPICTUREDECODE` 的大小是 100 字节：三个 `GUID` 共 48 字节、十二个 `UINT` 共 48 字节、两个 `USHORT` 共 4 字节 `[SDK: um/d3dumddi.h:1086-1105]`。出参写不出一项（`pData` 为空，或 `DataSize` 小于该类型的需要值）时回 `E_INVALIDARG`。

## 3. 解码目标格式

出参是 `D3DDDIFORMAT` 值。解码目标只收 NV12 与 P010：VDPU381 只写得出这两种解码输出。D3D9 的 `D3DDDIFORMAT` 里没有这两个名字，两者按 FOURCC 写字面量（`D3D9VideoCaps.h` 的 `FMT_NV12`、`FMT_P010`）：

| 格式 | D3DDDIFORMAT 值 | D3D11 一侧的 DXGI 格式号 |
|---|---|---|
| NV12 | `MAKEFOURCC('N','V','1','2')` = `0x3231564e` | 103 `[SDK: shared/dxgiformat.h:116]` |
| P010 | `MAKEFOURCC('P','0','1','0')` = `0x30313050` | 104 `[SDK: shared/dxgiformat.h:117]` |

每个 profile 报哪种、报几种由 D3D11 一侧的同一处判定给出（`VideoCaps.h` 的 `ProfileAcceptsOutput` 对 103 与 104 的回答）：8 位的 profile 报 NV12、10 位的报 P010、AV1 两种都报，次序 NV12 在前。入参 `DXVADDI_VIDEODESC::Format` 换算成 DXGI 格式号（`D3D9VideoCaps.h` 的 `DecodeTargetDxgiOf`）后交同一个判定；不是该 profile 收的格式时写原因回 `E_INVALIDARG`。

## 4. 压缩缓冲

出参 `DXVADDI_DECODEBUFFERINFO` 四个字段 `[SDK: um/d3dumddi.h:2364-2370]`，D3D9 一侧的填法：

| 字段 | 值 |
|---|---|
| `CompressedBufferType` | 该缓冲的 `D3DDDIFORMAT`（150～158） |
| `CreationWidth` | 该缓冲的字节数（D3D11 一侧同一组算式的出参） |
| `CreationHeight` | 1 |
| `CreationPool` | `D3DDDIPOOL_STAGINGMEM`（5） |

压缩缓冲的两套编号相差 149：D3D9 DDI 用 `D3DDDIFMT` 150～158 `[SDK: shared/d3dukmdt.h:898-907]`，DXVA 结构（D3D11 一侧所用）用 1～9 `[SDK: um/dxva.h:220-227]`。本驱动用到的四类：

| 缓冲 | DXVA 编号 | D3DDDIFORMAT | 大小 |
|---|---|---|---|
| 图像参数 | 1 | 150 `PICTUREPARAMSDATA` | `sizeof(DXVA_PicParams_*)` |
| 量化矩阵 | 5 | 154 `INVERSEQUANTIZATIONDATA` | `sizeof(DXVA_Qmatrix_*)`（只有 H.264、HEVC 有这一类） |
| 片控制 | 6 | 155 `SLICECONTROLDATA` | 每帧片数上限 × `sizeof(DXVA_Slice_*_Short)`；AV1 是 128 × `sizeof(DXVA_Tile_AV1)` |
| 码流 | 7 | 156 `BITSTREAMDATA` | `max(⌈宽 × align16(高) × 152 ÷ 100⌉, 2 MiB)` 向上取整到 64 KiB |

大小与 D3D11 一侧同一个函数（`VideoCaps.h` 的 `DecoderBufferInfo`），算式与手算例子见 [D3D11 视频能力](../../d3d11-video/caps/reference.md) 第 4 节。D3D9 一侧的差别只在两处：类型值是 150～158，大小落在 `CreationWidth` 上（本驱动把压缩缓冲建成宽度即字节数、高 1 的表面，见 [Lock 与上传](../../../d3d9/resources/lock/README.md) 的"视频格式表面与压缩缓冲的锁"一节）。例：H.264 320 × 240 的片控制是 10 × min(300, 4096) = 3000 字节，码流是 2 MiB。

`CreationPool` 取 5（`D3DDDIPOOL_STAGINGMEM` `[SDK: shared/d3dukmdt.h:1188-1197]`）：压缩缓冲只建 CPU 后备、程序 Lock 写入、解码执行时读，与 D3D11 一侧解码缓冲的 `D3D10_DDI_USAGE_STAGING`（3）同一用途。本驱动对运行时实际送来的任何 Pool 的处置相同。

## 5. 解码配置

出参 `DXVADDI_CONFIGPICTUREDECODE`，字段与取值 `[SDK: um/d3dumddi.h:1086-1105]`：

| 字段 | 值 |
|---|---|
| `guidConfigBitstreamEncryption` | `DXVA_NoEncrypt` `[SDK: um/dxva.h:129]` |
| `guidConfigMBcontrolEncryption` | `DXVA_NoEncrypt` |
| `guidConfigResidDiffEncryption` | `DXVA_NoEncrypt` |
| `ConfigBitstreamRaw` | H.264 为 2；HEVC、VP9、AV1 为 1 |
| 其余十一个 `Config*` 的 `UINT` | 0 |
| `ConfigMinRenderTargetBuffCount`、`ConfigDecoderSpecific` | 0 |

三个 GUID 与 `ConfigBitstreamRaw` 取 D3D11 一侧同一个函数（`VideoCaps.h` 的 `DecoderConfigSpecForProfile`），其余字段与 D3D11 一侧同样清 0；`ConfigBitstreamRaw` 的取值依据见 [D3D11 视频能力](../../d3d11-video/caps/reference.md) 第 3 节。没有报出的 profile 不回配置：20、21 两类对该 GUID 拒绝，原因见第 6 节的 `not-reported`。

## 6. 入参的核对与原因

带 GUID 的六类按下面的次序取第一个不成立的项（`D3D9VideoCaps.h` 的 `DecodeInputVerdict`）：

| 原因 | 不成立的条件 | 日志里的值 |
|---|---|---|
| `no-info` | `pInfo` 为空 | 类型与 `DataSize` |
| `no-guid` | `pInfo` 里的 GUID 指针为空 | 同上 |
| `unknown-guid` | GUID 不在 profile 表里 | GUID 的前三段与尾段前两字节 |
| `not-reported` | 该 profile 本次没被报出，原因按 `BuildProfilePlan` 的次序取第一个（与汇总行 `not-reported=[...]` 的状态短词相同，`VideoCaps.h` 的 `ProfileReasonText`）：寄存器库未就绪 `lib-not-ready`（现在没有这样的行）、输出格式未就绪 `10bit-output-not-ready`（现在没有这样的行）、该格式不可解码 `node-unavailable`（旧格式的六行只看 VDPU121 有节点，其余格式还要 VDPU381 的节点与视频在运行）、专利开关关 `switch-off` | 同上，另带格式与尺寸 |
| `format` | `DXVADDI_VIDEODESC::Format` 不是该 profile 收的解码目标 | GUID、格式值与尺寸 |
| `geometry` | `SampleWidth` 或 `SampleHeight` 为 0（只核 18、19 两类） | 同上 |

六类都回 `E_INVALIDARG`。格式一项 18～21 四类都核；几何只有 18、19 两类核：`CreationWidth` 是按宽高计算的字节数，宽或高为 0 时缓冲大小不可用，20、21 两类的配置不用尺寸。

14、15 两类没有入参。一个 profile 都没报出时不拒绝这两类：计数回 0、列表一项不写，返回值仍是 `S_OK`。

计数与列表两类还要核 `DataSize`：小于该类型的需要值（计数 4 字节；列表是项数乘元素字节数）时写原因（带需要值与项数）回 `E_INVALIDARG`。

## 7. 日志行

日志按（类型，原因）只写第一次：每个类型一个原因位图（`D3D9Adapter.cpp` 的 `D3D9VideoCapsLogged`，经 `D3D9VideoLogOncef` 原子置位），回答成功占 0 号位，每种拒绝原因各占一位（出参太小、出参放不下项数、入参判定的每个短词）。同一类型的成功行与各种拒绝各写一次，一种原因不会吞掉另一种的第一行。拒绝行带 `WARNING: ` 前缀，回答行不带。三种行形：

- 出参放不下：`GetCaps video decode type=<值> (<名字>) size=<字节数> pData=<指针> -> hr=0x80070057 reason=bad-args (needed-at-least=4)`
- 带 GUID 的入参被拒：`GetCaps video decode type=<值> (<名字>) guid=<a-b-c-dd> format=<值> sample=<宽>x<高> size=<字节数> -> hr=0x80070057 reason=<原因短词>`
- 回答：`GetCaps video decode type=<值> (<名字>) guid=<a-b-c-dd> format=<值> sample=<宽>x<高> size=<字节数> state=<read|read-failed> nt=<值> status=<值> -> hr=0x0 reason=ok (count=<项数> written=<字节数>)`

`guid=` 对 14、15 两类写 `(none)`。`state=read-failed` 或一个 profile 都没报出时，14、15 两类照样回答（计数 0、列表不写），16～21 六类对每个 GUID 按 `not-reported` 拒绝；读数失败的原值与原因在第一次读数写的 `video: caps summary` 行与 `GetCaps video state` 行里。

## 8. 专利开关的读法

第 1 节第 4 条的两个开关（`VideoDecodeH264`、`VideoDecodeHevc`）是适配器键里的 `REG_DWORD`。D3D9 在 WDDM1_3 档编，`D3DDDI_ADAPTERCALLBACKS` 里没有 `pfnQueryAdapterInfoCb2`，读键直接调 `D3DKMTQueryAdapterInfo`（`KMTQAITYPE_QUERYREGISTRY`，私有数据 `D3DDDI_QUERYREGISTRY_INFO`，`QueryType` 填 `D3DDDI_QUERYREGISTRY_ADAPTERKEY`），返回值是 NTSTATUS；回执结构与状态的取值 `[SDK: shared/d3dukmdt.h:2028-2064]`。返回码与回执的归类在 `D3D9VideoCaps.h` 的 `RegSwitchReadFromKmt`，按下面的次序取第一个成立的：

| 输入 | 归类 | 依据 |
|---|---|---|
| `nt` = 0 | 交 `UmdPolicy.h` 的 `ParseAdapterRegistrySwitch` 按回执 `Status` 判，与 D3D11 一侧同一份解析：`Status` 0 且读到 4 字节是读到值（1 归 `on`、别的值归 `off-value`）；`Status` 0 与别的长度、或 1（缓冲不够，值比 4 字节长）归 `wrong-type`；2（失败）归 `missing`；其余 `Status` 归 `bad-status` | `Status` 的三个取值 `[SDK: shared/d3dukmdt.h:2037-2043]` |
| `nt` = `0xC0000034`（`STATUS_OBJECT_NAME_NOT_FOUND`） | `missing`：键里没有这个值 | 开发板实测：适配器键里没有 `VideoDecodeH264` 时 `vkregprobe` 读到 `nt=0xC0000034`（`REG_SZ` 与 `REG_MULTI_SZ` 两种请求相同）`[参考: docs/virtualization/umd-guest/icd/testing.md:240]` |
| `nt` = `0xC000000D`（`STATUS_INVALID_PARAMETER`） | `wrong-type`：值的类型与请求的 `REG_DWORD` 不符 | 电脑实测：按 `REG_MULTI_SZ` 查一个 `REG_SZ` 值回这个码 `[参考: docs/virtualization/umd-guest/icd/testing.md:246]`；开发板实测：值写成 `REG_DWORD` 后按字符串类型查时 `vkregprobe` 读到的码 |
| 其余非 0 的 `nt` | `call-failed`，`hr` 带原值 | `[推断]`：`D3DKMTQueryAdapterInfo` 失败回最高位为 1 的码，`0xC0000034`、`0xC000000D` 与 `0x88760873` 之外判不出更细的原因 |

`ParseAdapterRegistrySwitch` 的输入是运行时回调的 HRESULT，对最高位为 1 的值只特判 `0x88760873`（D3D11 一侧的 `D3DDDIERR_INVALIDHANDLE` `[SDK: um/d3dumddi.h:4726]`）；那一份特判不在 D3D9 这条路上——`0x88760873` 是运行时回调的错误码，`D3DKMTQueryAdapterInfo` 不回它。后两行 NTSTATUS 也不经 `ParseAdapterRegistrySwitch`：直接构造读数（`hr` 带 nt 原值，`size`、`dword`、`status` 带回执原值），不经解析。

归类的短词与汇总行（`video: caps summary` 的 `h264-switch=<短词>(<值>)` 两栏）同一套，取公共层 `VideoCaps.h` 的 `SwitchKindText`：`on`、`off-value`、`missing`、`wrong-type`、`call-failed`、`bad-status`。`no-callback` 与 `not-ready` 只出在 D3D11 一侧的运行时回调路径上，D3D9 这条路出不了。汇总行的格式不因这条读法改变。

第一次读每个值时另写一行（`D3D9VideoCaps.cpp` 的 `D3D9VideoRegLog`，经 `D3D9VideoLogOncef` 每个值只写第一次；没读到值的行带 `WARNING: ` 前缀，读到值的不带）：

```
d3d9ddi: video: reg switch <值名> object=adapter luid=<高>:<低> call=D3DKMTQueryAdapterInfo(QUERYREGISTRY) nt=0x<nt> status=<Status> size=<OutputValueSize> dword=<OutputDword> -> <短词>
```

`nt`、`status`、`size`、`dword` 是调用与回执的原值：没读到值时行里的 nt 就是归类的那一个码。
