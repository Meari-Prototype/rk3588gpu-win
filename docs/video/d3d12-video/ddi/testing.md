# D3D12 视频接口的测试

本文件写 D3D12 视频接口的单测分组与覆盖、开发板上的 `-vcaps` 步骤与判据。设计与接口见 [design.md](design.md) 与 [reference.md](reference.md)。

## 单测

单测在 mesa 的 `src/panfrost/d3d12/tests/`，套件为 `d3d12`。五个程序覆盖本模块与填表入口的视频部分：

| 程序 | 套件里的名称 | 覆盖 |
|---|---|---|
| `d3d12_video_caps_test` | `VID-D12V-DDI (caps)` | `pfnGetCaps` 的 56 类分派与回答、三类判定、扩展特性登记表 VIDEO 一行、视频事实的只读一次、编码布局常量 |
| `d3d12_video_facts_test` | `VID-D12V-DDI (facts)` | 视频事实的读取：节点映射、四个开关、`0xE08`、实验开关、汇总行与适配器上的只读一次 |
| `d3d12_ext_features_test` | `D12-LOAD-DDI (ext features)` | 扩展特性表四个函数的通用分派：真实登记表（VIDEO 与着色器缓存两行）的两个查询、启用与回调表登记，着色器缓存一行的全部答复，测试登记表两行 |
| `d3d12_ddi_tables_test` | `D12-LOAD-DDI (fill)` | 填表入口的视频表类型、表大小、视频命令列表表的表号与句柄记录 |
| `d3d12_ddi_stubs_test` | `D12-LOAD-DDI` | 视频五张表的成员名单、永久桩名单、填桩与返回值、视频区收到全空容器 |

### `d3d12_video_caps_test` 的分组

| 分组 | 输入 | 核对的内容 |
|---|---|---|
| 真值表 | 七种节点映射（C1、C2、C3、C4、C7、C8、C9）× 四种编码开关组合（`none`、`enc264`、`encHevc`、`both`）× 三种门（常量全 0 且实验关；常量全 0 且实验开；常量全 1 且实验关）× 渲染通道开关 `RK_D3D12_RPASS` 两种（`"0"` 与缺省） | `FEATURE_AREA_SUPPORT` 的三个布尔与参考脚本的真值表逐行相同；扩展特性登记表的 VIDEO 报不报与脚本的 VIDEO 列相同，报出时排第一；恒报的着色器缓存（4）排在其后；渲染通道（10）开关缺省时报、排在着色器缓存之后，`"0"` 时不报，特性个数是 VIDEO 列加 1 再加渲染通道一项；报出 VIDEO 时版本表为 `[30]`；三个门各核一次 |
| `NodeIndex` | 类型 19 的 `NodeIndex` 取 1 | 回 `E_INVALIDARG`，行内写 `NodeIndex=1` 与 `node 0 only`；同一原因第二次不写行 |
| 可收大小与分派 | 56 类各以其全部版本的结构大小查一次，另以最小一版减 4 的错大小查一次 | 正确大小回 `S_OK`（编码 15 类、解码、处理与 47～56 都有回答）；错大小回 `E_INVALIDARG`，行内写可收的大小；分派表 56 项 |
| 表外类型 | 类型 17、57、`0xFFFFFFFF` 各查两次 | 都回 `E_NOTIMPL`，以类型号为原因键仅写一次 |
| `pData` 为空 | 类型 19 的 `pData` 为 NULL | 回 `E_INVALIDARG`，行内写 `pData=NULL` 与可收的 `DataSize=16` |
| 连查 35 次 | C1、实验开关开，类型 19 连查 35 次 | 每次三位相同；`gdi32` 的枚举调用 2 次、转义调用 1 次；汇总行与三类判定行各仅一行 |
| 解码 11 类 | 六个解码 profile 的 GUID、两种输出格式、两种加密 GUID、两种隔行类型、多组尺寸 | profile 清单与计数（6）、每行的输出格式（AV1 两项，其余一项）、加密方案（NONE 一项）、`DECODE_SUPPORT` 的支持判定（尺寸界、加密与隔行）、解码器堆的 L0 与 C 外壳同输入的结果相等、L1 为 0（设备启用的视频扩展特性版本取 `0063_0` 时，`_0033` 在 `Protected` 位置的补齐字节填 `0xCD` 回答不变；没有启用记录时同一块字节读成受保护、L0 为 0）、转换、直方图与受保护资源全 0 |
| 处理与其余 19 类 | 四种输入输出格式组合、颜色空间、缩放与滤镜范围、运动估计两版、扩展命令六类、加密与内容保护四类、架构 | `PROCESS_SUPPORT` 的逐项回答、最大输入 8 路、参考信息 0、处理器大小三版同回答 0（64 位下设备启用的视频扩展特性版本取 `0041_1` 与 `0063_0` 时，`_0032`、`_0043` 在 `Protected` 位置的补齐字节填 `0xCD` 回答不变、不写受保护一行、按旧版回答的一行只写一次；版本取 `0072_0` 与 `0099_0` 时 `_0072` 的 `Protected=1` 照旧写受保护一行；没有启用记录时同一块字节读成受保护）、运动估计 NONE 与全 0、扩展命令 0 条与五类 `E_INVALIDARG`、加密与内容保护四类 `E_INVALIDARG` 各仅一行、架构 `IOCoherent` TRUE（预填非零字节与 FALSE 后查询，日志写 `architecture IOCoherent=TRUE` 与 `answer=io-coherent=1`，并在 x64 与 x86 档核对能力 1002 仍由 `d3d12_caps_iocoherent_for_entity_arch` 独立决定、不受第 46 类改动影响） |
| 编码 15 类与协商 | 见下 | 见下 |
| 47～56 十类 | 开发板实测的 H.264 320×240 一例、45 类的综合查询、39 类的 1920×1080 堆、处理的 NV12→B8G8R8A8、处理器大小 `_0072` | 47 的前九个字段与 43 逐字节相同、`OptionalMetadata` 与六个新出参为 0；54 的验证位、支持位、建议档与每分辨率限制前四项与 45 相同，新字段 0；55 的支持位与两个池容量与 39 相同；52 的旧字段与 5 相同、`SupportLUT` 四个出参 0；53 与 9 的 L0、L1 相同；48、49、50、51、56 回答不支持、原因各写一次、`DataSize` 少 1 字节各拒绝一次 |

编码一组与协商的用例条目：

| 条目 | 输入 | 期望 |
|---|---|---|
| 1 | C1、`VideoEncodeH264` 为 1、实验开关开 | H.264 `IsSupported` 为真；HEVC 为假并写 `(switch-off)`；AV1 为假并写 `(codec)` |
| 2 | 两个编码开关都开 | HEVC 为真；AV1 仍为假 |
| 3 | C3（没有 VEPU580 的节点） | 三个标准都为假；类写 `video encode not reported`；其余类仍回答"不支持"，不返回错误码 |
| 4 | `PROFILE_LEVEL`：H.264 MAIN、HIGH、HIGH_10；HEVC MAIN、MAIN10 | MAIN 与 HIGH 为真（level 0～16）；HIGH_10 为假；HEVC MAIN 为真（0～10、tier MAIN）；MAIN10 为假 |
| 5 | `OUTPUT_RESOLUTION_RATIOS_COUNT` 与 `OUTPUT_RESOLUTION` | 比例 0 项；范围 64×64～4096×2304；宽高倍数 2 |
| 6 | `INPUT_FORMAT`：NV12、P010、YUY2 | NV12 为真；P010 与 YUY2 为假并写 `(format)` |
| 7 | `RATE_CONTROL_MODE` 的 0～4 | ABSOLUTE_QP_MAP 与 QVBR 为假；CQP、CBR、VBR 为真 |
| 8 | `INTRA_REFRESH_MODE` 的 NONE 与按行；`FRAME_SUBREGION_LAYOUT_MODE` 的 0～6；类型 44 | 仅 NONE 与 FULL_FRAME 为真；44 对 H.264 回 `IsSupported` 假并写 `encode query not supported (codec)` |
| 9 | `CODEC_CONFIGURATION_SUPPORT`：H.264 MAIN、HIGH、HIGH_10；HEVC 的 mesa 六组与库收组合 | H.264 MAIN 报 `0x41`、HIGH 报 `0x49`、去块 `0x7`；HIGH_10 为假；mesa 六组全假并写 `(configuration)`；库收的 CU 8×8～64×64、TU 4×4～32×32、深度 0/0 为真，且把支持位 `0x98` 写进调用方指着的结构；带非对称运动分割的“要求”`0x20` 为假并写 `(am-required)`，带表外的位 `0x100` 为假并写 `(support-flags)` |
| 10 | 按 mesa 的次序协商 H.264 HIGH 1920×1080 CBR | `CODEC`、`PROFILE_LEVEL`、`CODEC_CONFIGURATION_SUPPORT`、`INPUT_FORMAT` 与 `ENCODER_SUPPORT` 都通过；`GENERAL_SUPPORT_OK`、`ValidationFlags` 0、`MaxSubregionsNumber` 1、`QPMapRegionPixelsSize` 16、`SubregionBlockPixelsSize` 16；建议 level 是库按尺寸取的档 |
| 11 | HEVC MAIN 用库收的配置组合 | `GENERAL_SUPPORT_OK`、`ValidationFlags` 0、`MaxSubregionsNumber` 1、`QPMapRegionPixelsSize` 16、`SubregionBlockPixelsSize` 8 |
| 11a | H.264 的 GOP 分别用 POC 类型 0 与 2 | 两种都通过 |
| 12 | CQP、VBR、QVBR；4096×2304、4098×2304 | CQP 与 VBR 通过；QVBR 的验证位 `0x20`；4096×2304 通过；4098×2304 的验证位 `0x200` |
| 13 | `CODEC_PICTURE_CONTROL_SUPPORT` | L0 的 P 一个参考、L0 的 B 0、L1 的 B 0、长期参考 0、DPB 容量 1 |
| 14 | `RESOURCE_REQUIREMENTS` 与 `ENCODER_HEAP_SIZE` | 对齐 8 与 8、元数据大小 152（不小于 96、是 8 的倍数）；堆大小等于三块内部块之和（H.264 1920×1080 与 4096×2304 各一次，后一次用同一结构只换分辨率项再查；HEVC 1920×1080 一次） |
| 15 | `ENCODER_SUPPORT1`，入参与条目 10 相同 | 与条目 10 同一结论；`MaxQualityVsSpeed` 0 |
| 16 | `RESOURCE_REQUIREMENTS1`，输入与条目 14 的 43 类查询相同，`OptionalMetadata` 为 NONE | 前九个字段与 43 类逐字节相同；三个元数据纹理尺寸与三个 PSNR 出参 0；`OptionalMetadata` 不是 NONE 时 `IsSupported` 假并写 `(optional-metadata)` |
| 17 | `ENCODER_SUPPORT2`，输入与条目 11a 的 45 类综合查询相同，四项新输入都不启用 | 验证位、支持位、建议 profile 与 level、每分辨率限制的前四项与 45 类相同；新限制字段 0；四项输入的任一 `Enabled` 为真时支持位与验证位 0 并写 `(input-map)` |
| 18 | `ENCODER_HEAP_SIZE1`，输入与条目 14 的 39 类堆相同，`Pow2DownscaleFactor` 为 0 | 支持位与 L0、L1 与 39 类相同；倍数不是 0 时支持假、两池 0 并写 `(frame-analysis)` |

查询结构的入参与出参（`case_encode_query_inputs`）：

| 条目 | 输入 | 期望 |
|---|---|---|
| 1 | 回答不解引用指针的 23 种结构（解码、处理、运动估计两类各两版、扩展命令计数、`FEATURE_AREA`、编码 31、33、36 类；第 9 类 `_0072` 的 `pInputStreams` 是入参指针，回答不解引用）：入参填 `0x5A`、节点置 0；出参区先预填 `0x5A` 查一次、再预填 `0xA5` 查一次；解码两种开关都开与编码两种开关都开各一遍 | 查询后入参逐字节不变；出参区逐个 4 字节字在两次查询里取值相同，即每个出参字段都被写过，没有只写一部分出参；同一结构直接再查，回答逐字节相同 |
| 2 | 第 33 类；第 34 类 `ResolutionRatiosCount` 1、比例数组与出参预填 `0xCD` | 第 33 类回答 0；第 34 类回 `E_INVALIDARG`，结构与数组逐字节不变，写 `ResolutionRatiosCount=1, Type 33 answers 0 ratios` 一行 |
| 3 | 第 34 类开发板实测的输入：项数 0、指针为空 | 支持，范围 64×64～4096×2304；同一结构再查回答相同 |
| 4 | 第 37、38 类 H.264 MAIN，`Level` 枚举 17（6.0）、14（5.0）、16（5.2）；描述 `DataSize` 为 0、指针为空 | 17 时 NONE 与 FULL_FRAME 都假，写 `(level) Codec=0 Level=17 Tier=0, the supported range is 0..16 (Type 32)`；14 与 16 为真；描述读不出时为假，另写 `(level-desc) Codec=0 Level desc invalid (DataSize=0 pointer=non-NULL)` 与 `(DataSize=4 pointer=NULL)` 两行，不被前面的 `(level)` 行吞掉 |
| 5 | 第 37、38 类 HEVC MAIN，`Level` 枚举 11（6.1）与 7（5），tier MAIN | 11 时都假，范围写 `0..10`；7 时为真 |
| 6 | 第 38 类按开发板实测的次序：H.264 MAIN、`Level` 取第 32 类的最高级别 16，同一结构依次查 `SubregionMode` 4、3、2、1，再查 FULL_FRAME | 前四次为假，每次之后 `Codec`、`Profile` 与 `Level` 的描述指针与 `DataSize` 不变；FULL_FRAME 为真 |
| 7 | 第 32 类同一结构连查两次 | 两次都为真，level 上下界 0 与 16 写进调用方的存储，描述不变 |
| 8 | 第 40 类 HEVC：mesa 的六组配置连试同一结构，再试库收的一组 | 六组为假、第七组为真且支持位 `0x98`；`Profile` 与 `CodecSupportLimits` 的指针与 `DataSize` 每次之后不变 |
| 9 | 第 41 类 `_0083_0`（H.264 1920×1080 CBR）与 `_0080_2`（`TargetLevel` 1.0）；第 45 类开发板实测的综合查询（DPB 16、320×240、CQP、GOP 30/1、POC 类型 2），子区域布局数据带一份切片描述 | 同一结构连查两次，结构逐字节相同；第 45 类建议 2.2（枚举 7），`SubregionFrameEncodingData` 不变，`MaxQualityVsSpeed` 写 0 |
| 10 | 第 42、43、44 类同一结构连查 | 结构逐字节相同；第 44 类只把 `IsSupported` 写成假 |
| 11 | 第 37、38、42、43 类走不支持的一支，出参预填 `0xCD`：第 37 类 `ROW_BASED`、第 38 类 `SubregionMode` 4、第 42 类 profile 枚举 0x7F（`PictureSupport` 指着的结构预填 `0xCD`）、第 43 类输入格式 0 | `IsSupported` 都为假；第 42 类 `PictureSupport` 指着的五个上限清零，描述的指针与 `DataSize` 不变；第 43 类两个对齐与元数据大小仍然写出 |

建议级别一组（`case_encode_level`）的分辨率清单用例先查单项清单，再用同一结构只换清单与输出数组直接再查两项清单。分派一组每次查询前把共用缓冲清零：回答不清入参，上一类写下的出参不能当作下一类的入参。

真实输入：节点表取内核 `driver/ddi.c` 的 `FriendlyName` 与引擎类型（节点 0 "GPU CSF" 报 `DXGK_ENGINE_TYPE_3D`，解码节点报 `VIDEO_DECODE`，编码节点报 `VIDEO_ENCODE`）；`0xE08` 取开发板实测的版本 2 读数（`size` 104、`version` 2、回填 104）；四个开关的回法照 D3D9 视频能力的板上证据；编码的入参取 mesa `d3d12_video_screen.cpp` 的 `get_video_param` 与 `d3d12_video_enc.cpp` 的协商次序，HEVC 的六组配置取 `d3d12_video_encode_get_hevc_codec_support`。编码的枚举取值按 WDK 头输入。

### 命令与判据

构建四个程序：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Target "d3d12_video_caps_test d3d12_ext_features_test d3d12_ddi_tables_test d3d12_ddi_stubs_test"
```

运行四个程序（在仓库根目录）：

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_video_caps_test.exe
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_ext_features_test.exe
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_ddi_tables_test.exe
```

```powershell
<构建目录>\src\panfrost\d3d12\d3d12_ddi_stubs_test.exe
```

四个程序的末行都是 `: PASS (0 checks failed)`。也可以用 `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -Test -Suites d3d12`，从 `meson-logs\testlog.txt` 看这几个名称都 `OK`；同一条命令还运行 `VID-D12V-DDI (facts)`。

ARM64 只核产物能否链接：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -Arch arm64 -D3d12 -Src mesa\src\mesa-26.0.8 -BuildDir <ARM64 构建目录> -Target rk3588gpu_umd12
```

结果为 0 警告，`rk3588gpu_umd12.dll` 链接成功。

## 开发板上的检查

驱动包与探针从同一份源码生成，驱动日志在 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。探针用 `d3d12probe` 的 `-vcaps` 组；子测试 `vcaps_encode_h264` 与 `vcaps_encode_hevc` 也在同一组。第 2、3 步用探针的 `-vcaps` 组；该组不可用时第 1 步用任一能建 D3D12 设备的现有组代替。

内核开关 `VideoEnable`、`VideoAv1`、`VideoEnc`、`HwSch` 写在服务键 `Parameters`；专利开关写在适配器键（见[注册表与诊断](../../../kmd/diagnostics/registry/reference.md)）：

| 开关 | 取值 | 作用 |
|---|---|---|
| `VideoEnable` | 1 | 视频单元上电 |
| `VideoAv1` | 1 | AV1 单元上电，VDPU981 有节点 |
| `VideoEnc` | 1 | 编码单元上电，VEPU580 有节点 |
| `HwSch` | 0 | 不建硬件队列 |

步骤：

1. 缺省（不设实验开关）：设 `RK_D3D12_LEVEL=11_0`，运行 `d3d12probe.exe -vcaps`。判据按 [design.md](design.md) 的能力门槛：有能力的类缺省报视频——探针取得到 `ID3D12VideoDevice`、`FEATURE_AREA` 的视频项为真，扩展特性的查询答复 VIDEO（排第一）与着色器缓存；没有能力的类不报视频，探针记 SKIP。驱动日志有一行 `video: caps summary`，节点映射为 `VDPU381=1 VDPU981=2 VEPU580=3`，四个专利开关按当时的注册表，`e08=read`；视频表类型的 `pfnFillDDITable` 行按报出情况出现。再运行 `-compute`、`-draw` 两组，末行与上一个包相同。
2. 实验开关：设 `RK_D3D12_VIDEO_CAPS=1`、`RK_D3D12_LEVEL=11_0`、`VideoDecodeH264=1`、`VideoDecodeHevc=1`，两个编码开关不设。运行 `d3d12probe.exe -vcaps`。判据：`-vcaps` 打印的答复与[能力回答表](reference.md)的解码与处理各行一致（六个解码 profile 与格式、`DecodeTier` 1、处理 8 路）；编码的 `ENCODER_CODEC` 两个标准都为假（编码开关关）；照 mesa 的查询次序连查 35 次结果相同；读回 B1（`ID3D12VideoDevice4`、`ID3D12VideoEncodeCommandList4` 的 `QueryInterface` 结果与运行时调用次序，见 [platform.md](platform.md)）。
3. 再加 `VideoEncodeH264=1`，实验开关仍为 1。运行 `d3d12probe.exe -vcaps`。判据：编码各类按[能力回答表](reference.md)回答（H.264 的 profile 与 level、输入格式 NV12、码率模式 CQP、CBR、VBR、`ENCODER_SUPPORT` 在 CBR 下 `GENERAL_SUPPORT_OK`）；HEVC 仍为假。完成后删除两个编码开关的值。
4. 读回 B2（`pfnGetSupportedExtendedFeatures` 的 `HighestAllowedFeatureNumber` 取值，与 VIDEO 报出前后两个查询的答复），把 B1、B2 与结果写进 [platform.md](platform.md) 的"上板待读回"与本文件的验证记录。

驱动日志里要看的行：

| 看什么 | 日志行 | 判据 |
|---|---|---|
| 视频事实的汇总 | `video: caps summary ...` | 每次建适配器一行；节点映射与注册表、`0xE08` 的读数一致 |
| 三类判定 | `video: caps verdict device ...` | 第 1 步三位全 0、VIDEO 0；第 2 步解码与处理为 1、VIDEO 1；第 3 步编码为 1 |
| 视频表的填写 | `pfnFillDDITable: filled video device table, TableType=4 TableSize=208 TableNum=0` 与另外六种表类型的同形行 | 第 2 步之后出现；表大小与[平台事实](platform.md)的表一致；三张列表表的表号是 0 |
| 表大小不符或表号越界 | `pfnFillDDITable: invalid size:`、`video command list table number out of range:` | 不应出现；出现时取日志里的取值 |
| 能力回答 | `pfnGetCaps(video): Type=<类型> DataSize=<大小> answer=<摘要>` | 每类一行，摘要与探针打印一致 |
| 编码的不支持原因 | `pfnGetCaps(video): Type=<类型>: encode query not supported (<原因>)` | 第 1 步每一编码类型一行 `(not-reported)`；开关关的标准写 `(switch-off)` |
| 扩展特性 | `pfnGetSupportedExtendedFeatures: ... wrote 2 feature(s), first=2` 与版本查询的 `[30]` | 第 2、3 步 VIDEO 报出时出现，次序 2、4；第 1 步是 `wrote 1 feature(s), first=4` |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1341 | 第 1 步满足：探针报没有视频设备；汇总行节点映射 `VDPU381=1 VDPU981=2 VEPU580=3`、`e08=read`；扩展特性回答 1 个（特性 4）；没有视频表的填表行；`-compute` 16/0、`-draw` 38/0 与上一个包逐项相同 |
| 2026-11-18 | 30.0.1118.1341 | 第 2、3 步未完成：运行时启用 VIDEO 特性、填七张视频表并查能力，查到 NV12、P010 的格式支持为 0 之后不交出视频设备（`E_NOINTERFACE`）；能力答复与 B1 读不到，推迟到 NV12、P010 的格式支持实现之后。B2 已读回，写在[平台事实](platform.md) |
| 2026-12-22 | 30.26.1222.1355 | 开发板，Windows 26300.10251（`dxgkrnl.sys`、`D3D12Core.dll` 10.0.26100.10248）：缺省开关下不满足。ARM64 与 x64 的 `d3d12probe -vcaps` 都得到 `no_video_device hr=0x80004002`；驱动判 `decode=1 process=1`，运行时查询类型 1（解码 profile 列表，15 项）后终止，不再查询类型 6。四个专利开关的六种组合结果相同；包内 Agility 运行时 1.620.2 同样拒绝。`Parameters\VideoJpeg = 0` 仍失败，`Parameters\VideoLegacy = 0` 后返回视频设备：四个专利开关为 1 时，ARM64 `-vcaps -vdec -venc -vproc -vaux` 为 `RESULT pass=87 fail=0 exit=0 skip=11`，x64 `-vcaps -vdec` 为 `RESULT pass=31 fail=0 exit=0 skip=1`。原因见 [platform.md](platform.md#清单包含-mpeg-1-时不返回视频设备)；测试后开关已恢复 |
| 2026-12-22 | 30.26.1222.1355，D3D12 用户态驱动替换为修复版（不报告 MPEG-1） | 同一系统，`VideoLegacy` 为缺省的 1，四个专利开关临时为 1，经软件键 `UserModeDriverName` 第 4 项指向修复版，测试后恢复：满足。ARM64 `-vcaps -vdec -venc -vproc -vaux` 为 `RESULT pass=87 fail=0 exit=0 skip=11`，x64 `-vcaps -vdec` 为 `RESULT pass=31 fail=0 exit=0 skip=1`；`d3d12probe-agility -vcaps`（装载 1.620.2）为 `RESULT pass=16 fail=0 exit=0 skip=0`；编码 MFT 的 `-enum`（两种编码、ARM64 与 x64）与 `-sinkwriter -manager d3d11`（两种编码）共 6 次 PASS。`-vdeclegacy -vdecjpeg` 中 MPEG、JPEG 各项没有失败，MPEG-1 的两段码流经 `MPEG1_AND_MPEG2` 解码通过；VP8 十八段未能测试：探针的项名还是 `vleg_vp8-comprehensive-*`，内置码流已改名 `vp8-own-*`，每段报 `the probe has no run or segment named …`。D3D11 与 D3D9 使用包内原有的驱动：`vdecprobe -d3d11caps -d3d11legacy` 为 `RESULT pass=51 fail=0 exit=0`，`-d3d9caps -d3d9dec` 为 `RESULT pass=25 fail=0 exit=0`，两者都仍报告 MPEG-1，D3D9 没有解码 MPEG-1 的测试项。电脑单测 `rkvcore`、`d3d12-video`、`d3d12-tex` 三组 45 项通过；两处调用改回原函数时能力与建解码器两项单测失败 |
| 2026-12-22 | 同上，探针的 VP8 项名改为 `vleg_vp8-own-001`～`018` | 同一系统，`VideoLegacy` 为缺省的 1，四个专利开关不设，经 `UserModeDriverName` 第 4 项指向修复版，测试后恢复：满足。ARM64 `-vdeclegacy -vdecjpeg` 为 `RESULT pass=82 fail=0 exit=0 skip=4`，两个适配器上的 VP8 十八段都通过，各显示帧的 MD5 与向量表相同；4 项 SKIP 是两个适配器的 `vleg_mpeg1-zelda`（`profile_not_reported`）与第二个适配器的 `vleg_counters`、`vjpg_counters`（`video_state_unreadable`） |
| 2026-12-22 | `30.26.1222.1751`（发布档、开发证书签名的本地包，源码提交 `1222e3f6b`，mesa `09e3c342c`） | 同一系统，驱动包正常安装：满足。缺省开关（四个专利开关不设、`VideoLegacy` 为 1）下 ARM64 `-vcaps -vproc -vdeclegacy -vdecjpeg` 为 `RESULT pass=127 fail=0 exit=0 skip=7`，x64 与 x86 的 `-vcaps -vdeclegacy` 各为 `pass=68 fail=0 exit=0 skip=6`，`d3d12probe-agility -vcaps` 为 `pass=13 fail=0 exit=0 skip=3`。四个专利开关临时为 1 时，ARM64 `-vcaps -vdec -venc -vproc -vaux` 为 `pass=87 fail=0 exit=0 skip=11`，x64 与 x86 的 `-vcaps -vdec` 各为 `pass=31 fail=0 exit=0 skip=1`，Agility 为 `pass=16 fail=0 exit=0 skip=0`；编码 MFT 的 `-enum`（两种编码、ARM64 与 x64）与 `-sinkwriter -manager d3d11 -expect-ours`（两种编码）共 6 次 PASS；`vdecprobe -d3d11caps -d3d11legacy` 为 `pass=51 fail=0 exit=0`，`-d3d9caps -d3d9dec` 为 `pass=25 fail=0 exit=0`。测试后开关已恢复 |
| 2026-12-22 | `30.26.1222.1827`（发布候选包） | 同一系统，首次安装并重启之后：满足。缺省开关与四个专利开关临时为 1 两种设置下的命令同上一行，各项合计也与上一行相同，没有失败项；编码 MFT 6 次 PASS，D3D11 为 `pass=51 fail=0`，D3D9 为 `pass=25 fail=0`。测试后开关已恢复 |
| 2026-12-22 | `30.26.1222.2231`（发布候选包） | 同一系统，覆盖升级并重启之后：满足。命令与各项合计同上一行，没有失败项 |
