# D3D12 视频接口的设计

本文件写 D3D12 视频报告的版本、五张视频表的填写、扩展特性表按特性分派、视频事实的读法、三类视频的判定、56 类能力的回答与编码 15 类的回答。接口、回答表与日志行的原文见 [reference.md](reference.md)。

## 概述

D3D12 运行时在视频扩展特性（VIDEO，特性 2）报出之后，向驱动要五张视频函数表。本驱动报两个视频特性版本，新的在前：`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`（44）与 `D3D12DDI_FEATURE_VERSION_VIDEO_0099_0`（30）。启用 44 时设备视频表、处理列表与编码列表按新版结构装，启用 30 时与起点相同（"版本与填表"）。设备视频表的 `pfnGetCaps` 按 `D3D12DDICAPS_TYPE_VIDEO_0020` 的 56 个类型分派，每一类都有回答函数，没有"回答未写出"的占位。

三类视频（解码、处理、编码）各有一个"已实现"常量，三个常量都是 1。不设实验开关 `RK_D3D12_VIDEO_CAPS` 时，`pfnGetCaps` 的 56 类按能力回答，三类中有能力的类报出，VIDEO 扩展特性随之报出；没有能力的类回答"不支持"，加密与内容保护四类回 `E_INVALIDARG`。实验开关 `RK_D3D12_VIDEO_CAPS=1` 只顶替常量、不改能力门槛，用于上板读能力与运行时的调用次序。

编码 15 类的回答取编码库（`src/rockchip/venc/`）的同一份常量与判定：profile、level、码率模式、子区域、CU 与 TU 的取值由 `venc_d3d12.h` 提供，编码器堆的块大小由 `venc_h264_layout` 与 `venc_h265_layout` 计算。D3D12 一侧另定义一帧的不透明元数据与两种缓冲的访问对齐，位置在 `d3d12_video_enc_layout.h`。编码实现模块沿用这两份。

## 视频事实的读法

视频事实是一组只读读数，挂在适配器对象上，由 `d3d12_adapter_video_facts` 在第一次被要时读一次，此后同一适配器的多台设备只读这一份：

1. 经 `gdi32` 的 `D3DKMTEnumAdapters2`、`D3DKMTQueryAdapterInfo`、`D3DKMTEscape` 与 `D3DKMTCloseAdapter` 找到本 GPU 的 KMT 适配器。运行时的适配器回调不提供节点元数据，因此不用回调。与 D3D9 适配器层的读数同一做法。
2. 在认出本 GPU 的那次枚举里、关闭句柄之前，按节点序 1、2、3……查询节点元数据（`KMTQAITYPE_NODEMETADATA`），按答复的 `FriendlyName` 与 `EngineType` 记下五个视频单元的节点序：VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD。内核从节点序 1 起连续编号，未启动的单元没有节点，后面的单元随之前移；`0xE08` 的 `Nodes` 说明不了某个单元在哪个节点上。
3. 读四个专利开关：`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc`。读法为适配器键（`KMTQAITYPE_QUERYREGISTRY`）的 `REG_DWORD` 查询。存在且取值为 1 才视为开；没有这个值、类型不是 4 字节、读数通道缺失或调用失败都按关处理，并记下原因短词。
4. 发一次 `0xE08` 的 `VIDEO_STATE` 转义，取回视频单元的读数。读不到时按"没有视频"处理：`0xE08` 读数不可用，后五项全 0。
5. 读实验开关 `RK_D3D12_VIDEO_CAPS`：未设或取 `0` 为关，取 `1` 为开，其它取值按关并写一行原因。取值在这一次读取时定下，此后只读。

读取结果写一行汇总 `video: caps summary`，带节点映射、四个开关的读数与原因、`0xE08` 的读数（或 `read-failed` 与 NT、status）、实验开关的取值。读不到的项按"没有"处理，不另设回退：

- 节点序为 0 表示该单元没有节点；
- 开关按关；
- `0xE08` 按不可用。

## 三类判定的门槛与报出

三类判定的纯函数在 `d3d12_video_rules.h`，输入是视频事实与由事实计算出的解码 profile 计划，输出给能力分派与扩展特性登记表共用。

| 类 | 有能力 | 报出 |
|---|---|---|
| 解码 | profile 计划至少报出一行。计划的门槛在公共层 `VideoCaps.h` 的 `BuildProfilePlan`：`0xE08` 读数可用、视频开、正在运行，格式所在的单元有节点，该行的专利开关为开或没有专利开关 | 有能力且（解码"已实现"常量为 1 或实验开关为 1） |
| 处理 | 恒真。视频处理在 Mali 的计算管线上，不依赖视频单元 | 有能力且（处理"已实现"常量为 1 或实验开关为 1） |
| 编码 | `0xE08` 读数可用、视频开、正在运行，VEPU580 有节点，且两个编码开关至少一个开 | 有能力且（编码"已实现"常量为 1 或实验开关为 1） |

视频扩展特性（VIDEO）报不报取"三类至少报一类"。每台设备第一次查到 `pfnGetCaps` 时写一行 `video: caps verdict`，带三位的报出取值、三个"已实现"常量的取值与实验开关的取值。

规范要求报出某一类时把那一类的函数表填满，谓词与时间戳查询可用 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:109-148]。三张视频命令列表表与视频队列表都已填满，三个"已实现"常量都是 1：

- `D3D12_VIDEO_IMPLEMENTED_DECODE`：1；
- `D3D12_VIDEO_IMPLEMENTED_PROCESS`：1；
- `D3D12_VIDEO_IMPLEMENTED_ENCODE`：1。

VIDEO 扩展特性因此在不设实验开关时按能力报出：有能力的类缺省可见，没有能力的类仍不报。实验开关只顶替常量，不改能力门槛；常量为 1 时打开与关闭的报出集合相同，开关供上板读能力与运行时的调用次序。

## 版本与填表

### 报告的版本与五张表

本驱动报两个视频特性版本，新的在前：`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`（44）与 `D3D12DDI_FEATURE_VERSION_VIDEO_0099_0`（30）。不报 31～43：查找表与 `ResolveInputParamLayout` 的参数结构在 42、43 两版原地改写，公开 WDK 里没有以 41～43 为最新版的头文件，中间版的结构没有原文（查证见[编码扩展的平台事实](../encode-ext/platform.md)的"视频特性版本 41～43 的结构"）；认得旧编排而不认得 44 的运行时退回 30。44 含视频 DDI 0102、0103、0109 各版的内容，与核心构建号无关（每一版都只要求核心 DDI 0095）。

`pfnEnableExtendedFeature` 把启用的版本同时记进设备对象（`ext_feature_version[2]`）与适配器对象。设备对象的那一份供能力回答认解码器堆与处理器大小的旧版（"能力分派"）；适配器对象的那一份供适配器一级的 `pfnFillDDITable` 取五张视频表的结构。启用之前就要视频表时按 30 装，并写一行说明。

| 表 | 表类型 | 启用 30 的结构 | 启用 44 的结构 | 项数 | 64 位大小（30 / 44） |
|---|---|---|---|---|---|
| 设备视频 | 4（`D3D12DDI_TABLE_TYPE_0020_DEVICE_VIDEO`） | `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0` | `D3D12DDI_DEVICE_FUNCS_VIDEO_0110` | 26 | 208 / 208 |
| 视频解码命令列表 | 12（`D3D12DDI_TABLE_TYPE_0022_COMMAND_LIST_VIDEO_DECODE`） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094` | 同左 | 15 | 120 / 120 |
| 视频处理命令列表 | 14（`D3D12DDI_TABLE_TYPE_0022_COMMAND_LIST_VIDEO_PROCESS`） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094` | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0106` | 15 | 120 / 120 |
| 视频编码命令列表 | 21（`D3D12DDI_TABLE_TYPE_0053_COMMAND_LIST_VIDEO_ENCODE`） | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094` | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0103` | 18 / 19 | 144 / 152 |
| 视频队列 | 11、13、22（解码、处理、编码队列） | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` | 同左 | 5 | 40 / 40 |

表类型与结构的位置见 `d3d12umddi.h` 的表类型枚举 [SDK: um/d3d12umddi.h:2494-2509]；基表的五个结构各在自己的定义处 [SDK: um/d3d12umddi.h:16967-16995、17238-17258、17260-17277、17279-17296、4713-4720]，新版的三张在 [SDK: um/d3d12umddi.h:20604-20631、20284-20301、20043-20065]。视频队列的三种表类型共用一个结构，运行时分别给三个表实例；填表入口在容器里另记是哪一类。

表大小按"成员数 × 指针大小"计算，64 位与 32 位分别核对；32 位大小是上表的一半。视频表与其它必需表同一口径，取精确相等。两个版本的设备视频表同大小（第 7、8、23、24 项换原型，项数不变），编码列表表多一项，处理列表表与解码列表表的两个版本同大小。

### 新版表的转换

填表入口先在局部变量上按基表（设备视频 0082_0、三张列表表 0094）填桩、调用视频区，再按启用的版本写进运行时给的表：启用 30 时整表复制，启用 44 时由 `d3d12_video_ddi_ver.c` 转换。同型项逐项赋值，换型项装该文件的换型入口，新增项装新函数。三类名单由 `gen_ddi_members.py` 按 WDK 头计算（`D3D12_DDI_VIDEO_DEVICE_0110_SAME`、`_CHANGED`、`_NEW` 与处理、编码两张表的同名三类）。

设备视频表 0110 的四个换型入口：

| 项 | 入口 | 新版参数与旧版的关系 |
|---|---|---|
| 7 `pfnCalcPrivateVideoProcessorSize` | `d3d12_ddi_0110_pfnCalcPrivateVideoProcessorSize` | `D3D12DDIARG_CREATE_VIDEO_PROCESSOR_0106` 的五个字段与 `_0072` 同偏移；每路输入描述是 `_0043` 加表尾的 `ConfigurationLUT` |
| 8 `pfnCreateVideoProcessor` | `d3d12_ddi_0110_pfnCreateVideoProcessor` | 同上 |
| 23 `pfnCalcPrivateVideoEncoderHeapSize` | `d3d12_ddi_0110_pfnCalcPrivateVideoEncoderHeapSize` | `D3D12DDIARG_CREATE_VIDEO_ENCODER_HEAP_0110_0` 是 `_0080_2` 加表尾的 `Pow2DownscaleFactor` |
| 24 `pfnCreateVideoEncoderHeap` | `d3d12_ddi_0110_pfnCreateVideoEncoderHeap` | 同上 |

入口只做参数换算，新字段为缺省值时复制前缀后调用现有函数（`d3d12_video_vp.c`、`d3d12_video_enc.c`）：每路输入的 `ConfigurationLUT` 全 0（`ConfigFlags` 为 NONE）才算缺省，`Pow2DownscaleFactor` 为 0 才算缺省。查找表开着、降采样倍数不是 0 时写原因拒绝：建立回 `E_INVALIDARG`，私有大小回旧参数的大小（`SIZE_T` 装不下错误码）。两处都是本驱动不做的功能（不做 3DLUT 变换与帧分析），不是新版的必做项。

处理列表 0106 与编码列表 0103 的换型项与新增项由同一个文件装：

| 表 | 项 | 入口 | 新版参数与旧版的关系 |
|---|---|---|---|
| 处理列表 0106 | 9 `pfnProcessFrame` | `d3d12_ddi_0106_pfnProcessFrame` | 一帧的每路输入参数是 `D3D12DDIARG_VIDEO_PROCESS_INPUT_STREAM_ARGUMENTS_0043` 加表尾的 `LUTMode`；输出参数两版同一结构 |
| 编码列表 0103 | 15 `pfnResolveEncoderOutputMetadata` | `d3d12_ddi_0103_pfnResolveEncoderOutputMetadata` | 输入是 `_0080_2` 加表尾的可选元数据开关与编解码配置；输出是 `_0082_0` 加表尾的五个可选元数据出参 |
| 编码列表 0103 | 16 `pfnEncodeFrame` | `d3d12_ddi_0103_pfnEncodeFrame` | 输入不是前缀关系：图像控制描述的内嵌编解码数据换成 `_0108_0` 并在表尾追加四项，其后的三个字段因此换了偏移；输出是 `_0102_0`，第一项换成带通知模式的压缩码流，另加帧分析的重建帧 |
| 编码列表 0103 | 18 `pfnResolveInputParamLayout` | `d3d12_ddi_0103_pfnResolveInputParamLayout` | 新增项，旧版没有对应项 |

三个换算入口只做参数换算，新字段为缺省值时把参数换成旧版交给现有函数（`d3d12_video_vp_record.c`、`d3d12_video_enc.c`），不是缺省值时写原因拒绝；新增项没有换算，见下面最后一条。命令列表入口的现行规则是不调 `pfnSetErrorCb`：拒绝时把列表置为出错态，运行时经 `pfnSetCommandListErrorCb` 得知，这一帧或这条命令不录，日志记下对象（入口名与命令列表）、字段与取值。处理列表背后是 3D 列表对象，置出错态用 `d3d12_cmd_list_backend_failed`（与 `d3d12_video_vp_record.c` 的录制入口相同）。编码列表用视频列表对象：入口先经 `d3d12_video_list_record` 取对象（与 `d3d12_video_enc.c` 的录制入口同一先导，列表未建出或不在录制态时它已写出与现有入口相同的一行、本条不往下走），拒绝时经 `d3d12_video_list_fail` 置出错态。

- 处理帧：每路的 `LUTMode` 全 0 才算缺省（`ConfigFlags` 没有 ENABLE 位、`UpdateFlags` 为 NONE、三个句柄为空、两个子资源为 0、矩阵全 0）。不是缺省时写一行原因（入口名、命令列表、路号与各字段的取值）并把列表置为出错态，结果 `E_INVALIDARG`；同一路只写第一次。`_0106` 的每帧参数是 `_0043` 的逐字段前缀，偏移关系由编译期断言核对。
- 编码帧：可选元数据开关为 NONE、运动矢量与脏区域没有给出映射来源、纹理 QP 图没有给出缓冲、帧分析没有给出降采样帧与参考、HEVC 编解码数据的十个新字段为 0、压缩码流是整帧通知、输出的帧分析重建帧为空，这些同时成立才算缺省。不是时逐项写原因并把列表置为出错态。编解码数据按外层 `DataSize` 认编码标准：H.264 两版指向同一结构，原样交给现有入口；HEVC 的指针换成 `_HEVC2_0108_0`，前缀复制成 `_HEVC_0082_0` 版并把 `DataSize` 换成它的大小（现有入口按它核编码标准）。
- 解析元数据：可选元数据为 NONE 时转调；0102 版另有的编解码配置只用于解释可选元数据，选项关时旧入口不读它，不复制、也不拒绝。输出里新加的五项出参在选项关时保持调用方的原内容。
- `pfnResolveInputParamLayout` 一律拒绝：能力类 51 回答 `IsSupported=FALSE`，写 `pfnResolveInputParamLayout: input map resolve is not supported (D3D12DDICAPS_TYPE_VIDEO 51 IsSupported=FALSE)` 一行并把列表置为出错态（`E_NOTIMPL`），同一原因只写第一次。

### 列表表句柄与表号

视频解码、处理与编码三张命令列表表是可选表的表实例，每张表各一个运行时表句柄 `D3D12DDI_HRTTABLE`。运行时报 "this table type 被填时，驱动必须记下 `D3D12DDI_HRTTABLE`，供以后建命令列表时交给 `pfnSetCommandListDDITableCb`" [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_command_list_funcs_video_decode_0032.md:102]。三张表各记一个句柄，写进适配器对象的填表状态。

视频命令列表表的表号只收 0，其它取值写原因后回 `E_INVALIDARG`。视频列表没有 Bundle，说明页也没有写表号的取值；运行时实际给的表号由开发板读回。

三张视频命令列表表与视频队列表的命令项由解码、处理、编码、视频队列与视频辅助命令各模块实现，都经视频区（`d3d12_video_area.c`）装上；设备视频表的 `pfnGetCaps` 也由视频区装上。

### 可选表与扩展特性表

`pfnGetOptionalDDITables` 维持回 0 张，不报视频的七种表类型。运行时不先查询可选表，而是在 VIDEO 特性报出后直接要视频各表。微软示例驱动的可选表入口也回 0 张 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:406-416]，`FillDdiTable` 里列着视频各表类型 [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:476-500]。不报与开发板实测和示例驱动一致；报七种各一张的做法在风险上不对称：报出之后运行时按别的版本大小来要，填表返回 `E_INVALIDARG` 会让整个 D3D12 设备无法创建；不报时最坏只是视频不可用。

扩展特性表（表类型 27）的四个函数按一张登记表分派。登记表现有三行，按特性号升序：VIDEO（特性 2）、着色器缓存（特性 4，恒报，见[着色器缓存回调](../../../d3d12/cache/shader-cache/README.md)）与渲染通道（特性 10，`D3D12DDI_FEATURE_0043_RENDER_PASS`，版本 2，与 1006 的 RenderPassTier 同一判定）。VIDEO 一行：

- 特性号 2（`D3D12DDI_FEATURE_0020_VIDEO`）[SDK: um/d3d12umddi.h:4063]；
- 可报版本两项，新的在前：`D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`（44）与 `D3D12DDI_FEATURE_VERSION_VIDEO_0099_0`（30）；
- "本设备报不报"取三类判定里的 VIDEO 一位；
- 启用函数把启用的版本记进设备对象与适配器对象，写一行 `pfnEnableExtendedFeature: video feature (2) version %u enabled ...`。

缺省 VIDEO 不报，两个查询报着色器缓存一个特性 `[4]`；VIDEO 报出时报两个，次序 `[2, 4]`。两个查询按两段式回答：`pFeatures` 为空时仅写个数；数组不足时回 `E_INVALIDARG`；数组够时写满并置个数。特性不在登记表里或本设备不报时，版本查询回 `S_OK`、0 个；启用回 `E_INVALIDARG`。VIDEO 没有回调表（回调表类型 0）；`pfnSetExtendedFeatureCallbacks` 只有表类型 10 有登记行（着色器缓存），其余表类型回 `E_INVALIDARG`。

`pfnGetSupportedExtendedFeatures` 只列特性号不大于 `HighestAllowedFeatureNumber` 的行。该入参的含义在微软文档与示例驱动里都查不到原文，按名字推断为"运行时不打算启用高于它的特性" [推断]；开发板读回见 [platform.md](platform.md) 的"上板待读回"。

## 能力分派

`d3d12_video_caps_getcaps` 是设备视频表 `pfnGetCaps` 的实现，做法照设备核心表的 `pfnGetCaps`：

1. `pArgs` 为空或设备句柄为空时回 `E_INVALIDARG` 并写原因。
2. 按类型查 56 项的回答表。表外类型（枚举里没有的 17、56 以上与 `0xFFFFFFFF`）回 `E_NOTIMPL`，以类型号为原因键仅写一次。
3. `pData` 为空或 `DataSize` 不在该类的任一版结构大小里时回 `E_INVALIDARG`，行内写出类型、实际大小与可收的大小。
4. 由该类的回答函数取出输入、写回答。回答只写出参，见下文"回答只写出参"。
5. 带 `NodeIndex` 的类只收 0；带 `NodeMask` 的类只收 0（缺省）与 1（节点 0）；其它取值回 `E_INVALIDARG`，不写 `pData`。
6. 同一类第一次回答写一行 `pfnGetCaps(video): Type=<类型> DataSize=<大小> answer=<摘要>`；详细开关打开时每次写一行详细行。失败的回答（扩展命令五类与内容保护四类）有自己的原因行。

同一类有几版结构时收几个大小，按大小认版本。两版同大小同布局时用一份公共视图读写：

- 解码器堆的 `_0033` 与 `_0072`：`_0072` 的 `Protected` 落在 `_0033` 堆描述之后的 4 个补齐字节上（编译期断言核对偏移）。版本按设备启用的视频扩展特性版本认：早于 `D3D12DDI_FEATURE_VERSION_VIDEO_0072_0` 时按 `_0033` 回答，不读那 4 个字节，按不受保护处理，调用方没清补齐字节也不会被当成"受保护"；没有启用记录时按本驱动唯一可报的 `0099_0` 读 `Protected`；
- 处理器大小的 `_0032`、`_0043` 与 `_0072`：64 位下 `_0072` 的 `Protected` 落在 `_0032`、`_0043` 处理器描述末尾的 4 个尾部补齐字节上（描述含指针、按 8 字节对齐，以 `NumInputStreams` 结尾；编译期断言核对偏移），版本判定与解码器堆共用同一个函数：早于 `0072_0` 时按旧版回答，不读那 4 个字节，按不受保护处理。32 位下旧版没有补齐字节、比 `_0072` 小 8 字节，按 `DataSize` 分开读写。按旧版回答时每类第一次写一行，写出类型、启用的版本与界限 `16`；
- `ENCODER_SUPPORT` 的 `_0082_0` 与 `_0083_0`。

类没报出时仍然回答"不支持"，不返回错误码：运行时与 mesa 会在查 `FEATURE_AREA_SUPPORT` 之外单独查各类，返回错误码会让调用方把一条查询当作失败。加密与内容保护四类（13～16）回 `E_INVALIDARG`，因为扩展特性登记表没有 CONTENT_PROTECTION 行；扩展命令五类（23～27）在 0 条扩展命令下同样回 `E_INVALIDARG`。

### 回答只写出参

WDK 头 `d3d12umddi.h` 在每个能力结构里把字段标为 input 或 output。各类回答只写标为 output 的字段：先把这些字段清零，再填非零的取值。入参（`NodeIndex`、`Codec`、`Profile`、`Level`、各模式与尺寸等）、调用方给的存储描述（`DataSize` 与指针，例如第 32 类的 `MinSupportedLevel`、第 40 类的 `CodecSupportLimits`、第 41 与 45 类的 `SuggestedProfile`、`SuggestedLevel`、`pResolutionDependentSupport`）与输出数组的指针一律不改；出参经这些指针写进调用方的存储。第 45 类的 `SubregionFrameEncodingData` 是入参，同样不改。

原因：调用方会用同一个结构连续再查，只改一项入参。上游 mesa 对第 38 类连试四种切片方式，对 HEVC 第 40 类连试六组配置，都复用同一个结构 [参考: mesa/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:501-588、887-899]。回答若把整个结构清零，第二次查询读到的 profile 与 level 是空描述，解码清单读到的个数与数组指针是 0；上游 mesa 对 HEVC 第 40 类每一轮还经 `Profile.pHEVCProfile` 取 profile 值，结构被清零后下一轮解引用空指针。

出参在结构里排成一段时，`d3d12_video_caps.c` 用宏 `VIDEO_CAPS_CLEAR_OUTPUTS(结构, pData, 第一个出参, 最后一个出参)` 把这一段清零；只有一两项出参的类直接赋值。运动估计两类的两版结构出参偏移不同或相同，按结构头部之后或四个池大小清零，偏移由编译期断言核对。

## 编码 15 类的回答

编码库的枚举值在 `venc_d3d12.h` 另定一份，供没有 WDK 头的档使用；`d3d12_video_caps.c` 用编译期断言逐项锁住两边相等。能力回答取库的取值，不另写常数。

| 类型 | 回答 |
|---|---|
| 31 `ENCODER_CODEC` | 类报出且该标准的专利开关为开时支持；H.264 与 HEVC 之外的编码标准不支持 |
| 32 `ENCODER_PROFILE_LEVEL` | H.264 的 MAIN 与 HIGH、HEVC 的 MAIN 支持；支持时经调用方指着的存储写 level 的上下界：H.264 枚举 0～16，HEVC 枚举 0～10 且 tier 为 MAIN |
| 33 `OUTPUT_RESOLUTION_RATIOS_COUNT` | 0 项。分辨率范围是一段连续区间，不按比例分段 |
| 34 `OUTPUT_RESOLUTION` | 64×64～4096×2304，宽与高的倍数要求都是 2。入参 `ResolutionRatiosCount` 必须等于第 33 类的回答（0）[参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:479-507]，不等时回 `E_INVALIDARG`、写一行原因，不写任何出参，也不写 `pResolutionRatios` 指着的数组 |
| 35 `INPUT_FORMAT` | 只收 NV12。P010 与 YUY2 不支持 |
| 36 `RATE_CONTROL_MODE` | CQP、CBR、VBR 支持；ABSOLUTE_QP_MAP 与 QVBR 不支持 |
| 37 `INTRA_REFRESH_MODE` | 先核 profile 与 `Level` 入参，再判模式：只收 NONE。VEPU580 不做按行刷新的帧内刷新 |
| 38 `FRAME_SUBREGION_LAYOUT_MODE` | 先核 profile 与 `Level` 入参，再判模式：只收 FULL_FRAME。一帧一片 |
| 39 `ENCODER_HEAP_SIZE` | 堆描述与建堆共用一处核对（`Flags` 只收 NONE、清单只收一项、级别容纳得下这一项）；L0 是三块内部块之和，L1 为 0。核对次序与容量算式见[视频编码的设计](../encoder/design.md)的"编码器堆" |
| 40 `CODEC_CONFIGURATION_SUPPORT` | H.264 按出参语义报支持的配置位与去块方式：MAIN 0x41（CABAC 加受限帧内预测）、HIGH 0x49（另加自适应 8×8 变换）、去块 0x7；HEVC 按入参语义判，库收 CTU 64、CU 8×8～64×64、TU 4×4～32×32、两个变换层次深度 0/0，支持时把收下的支持位 0x98（含非对称运动分割的支持位 0x10） 写进调用方指着的结构；入参带非对称运动分割的“要求”（0x20）时回答不支持（这一位表示“恒开”，本驱动不恒开，原因行写 am-required），mesa 依次试的六组都不相合。结构本身只写 `IsSupported` |
| 41 `ENCODER_SUPPORT` | 按入参逐项判，不通过的项写验证位；全部通过时置 `GENERAL_SUPPORT_OK`。`_0080_2` 版另判 profile 与 level，`_0082_0` 起的版不判这两项。建议级别按分辨率清单逐项、帧率、码率与参考帧数求最高需求，求法见[视频编码的设计](../encoder/design.md)的"建议级别" |
| 42 `CODEC_PICTURE_CONTROL_SUPPORT` | 一帧一个 P，P 帧一个参考：`MaxL0ReferencesForP` 1、`MaxL0ReferencesForB` 0、`MaxL1ReferencesForB` 0；缺省（`VideoEncodeH264Ltr` 缺省开）时 H.264 报 `MaxLongTermReferences` 1、`MaxDPBCapacity` 2，HEVC 为 0 与 1；键里显式写非 1 关闭时两者均为 `MaxLongTermReferences` 0、`MaxDPBCapacity` 1 |
| 43 `RESOURCE_REQUIREMENTS` | 码流缓冲与元数据缓冲都按 8 字节对齐；元数据缓冲大小是 `struct d3d12_video_enc_metadata` 的大小（152 字节） |
| 44 `FRAME_SUBREGION_LAYOUT_CONFIG` | H.264 与 HEVC 都回答不支持，不返回错误码。该结构的联合只有 AV1 的瓦片一项 |
| 45 `ENCODER_SUPPORT1` | 与 `_0083_0` 的判定同一组，另带子区域布局的输入；`MaxQualityVsSpeed` 回答 0（本驱动没有可调的质量档） |

第 37、38 类的 `Level` 是要检查的入参 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:649-652、670-672、728-751]。描述按该标准读不出（`DataSize` 与标准不符或指针为空），或 level 与 tier 超出第 32 类回答的范围时，回 `S_OK` 且 `IsSupported = FALSE`，原因短词 `level`。判定是 `d3d12_video_enc_rule_level`，与第 39 类、建堆和综合查询的目标级别同一份；编码库的级别上限（H.264 枚举 16 即 5.2，HEVC 枚举 10 即 6）就是第 32 类回答的 `MaxSupportedLevel`。

## 视频特性版本 44 增加的十类

启用 `D3D12DDI_FEATURE_VERSION_VIDEO_0113_0`（44）的运行时可能只用新类查询，因此 47～56 各有确定回答。47、54、55 由旧类 43、45、39 对同一输入的回答推出，前一段字段与旧结构同偏移同含义；52、53 由旧类 5、9 推出。新加的出参写 0（枚举为 NONE 的写 NONE），新加的输入不是缺省值时写原因并回答不支持。48、49、50、51、56 是本驱动不实现的功能，回答不支持。

| 类型 | 回答 |
|---|---|
| 47 `ENCODER_RESOURCE_REQUIREMENTS1` | 前九个字段（到 `MaxEncoderOutputMetadataBufferSize`）与 43 类对同一输入的回答逐字节相同。`OptionalMetadata` 与 `CodecConfiguration` 是入参；请求的统计元数据不是 NONE 时写原因（`optional-metadata`）、回答 `IsSupported=FALSE`。三个元数据纹理尺寸与三个 PSNR 出参一律 0 |
| 48 `ENCODER_QPMAP_INPUT` | 不支持：`IsSupported=FALSE`，块大小与偏好排序 0，写一行 `not supported by this driver` 原因 |
| 49 `ENCODER_DIRTY_REGIONS` | 不支持：`SupportFlags` NONE，偏好排序 0，写一行原因 |
| 50 `ENCODER_MOTION_SEARCH` | 不支持：`SupportFlags` NONE，运动提示、偏差、偏好排序与运动单位精度 0，写一行原因 |
| 51 `ENCODER_RESOLVE_INPUT_PARAM_LAYOUT` | 不支持：`IsSupported=FALSE`，最大解析缓冲大小 0，写一行原因 |
| 52 `PROCESS_SUPPORT1` | 到 `FilterRangeSupport` 为止与 5 类对同一输入的回答相同。查找表不实现：`SupportLUT` 的四个出参为 0（`Flags` NONE），三个入参不改 |
| 53 `PROCESSOR_SIZE2` | 处理器描述换成 `_0106` 版（输入流描述多出 `ConfigurationLUT`），`NodeMask`、`Protected` 与两个池容量偏移不变；回答与 9 类相同（L0、L1 都是常量块大小，受保护的处理器写原因后仍为 0） |
| 54 `ENCODER_SUPPORT2` | 到 `MaxQualityVsSpeed` 为止与 45 类同偏移，四项新输入（`QPMap`、`DirtyRegions`、`MotionSearch`、`FrameAnalysis`）都未启用时回答与 45 类相同，每分辨率限制的新字段为 0；任一 `Enabled` 为真时 `SupportFlags` 与 `ValidationFlags` 回 0 并写原因（`input-map`） |
| 55 `ENCODER_HEAP_SIZE1` | 堆描述换成 `_0110_0` 版（表尾多 `Pow2DownscaleFactor`）。倍数为 0 时回答与 39 类相同（旧类回答按描述前缀计算后写进新结构的出参位置，因为新描述让出参整体后移）；不是 0 时写原因（`frame-analysis`）、`IsSupported=FALSE`、两个池容量 0 |
| 56 `ENCODER_RATE_CONTROL_FRAME_ANALYSIS` | 不支持：`SupportFlags` NONE，写一行原因。结构里只有这一项出参 |

47、52～55 的新旧结构对照（字段与偏移）：

- 47 对 43：`NodeIndex`、`Codec`、`Profile`、`InputFormat`、`PictureTargetResolution`、`IsSupported`、`CompressedBitstreamBufferAccessAlignment`、`EncoderMetadataBufferAccessAlignment`、`MaxEncoderOutputMetadataBufferSize` 同偏移；其后是 `OptionalMetadata`（入参）、`CodecConfiguration`（入参）与六个出参。
- 52 对 5：到 `FilterRangeSupport` 为止同偏移；其后是 `SupportLUT`（三个入参、四个出参）。
- 53 对 9：`NodeMask`、`OutputStream`、`pInputStreams`、`NumInputStreams`、`Protected`、`MemoryPoolL0Size`、`MemoryPoolL1Size` 同偏移，指针指向的输入流描述换成 `_0106` 版；两版结构同大小（编译期断言核对）。
- 54 对 45：到 `MaxQualityVsSpeed` 为止同偏移；每分辨率限制换成 `_0107` 版，前四个字段（`MaxSubregionsNumber`、`MaxIntraRefreshFrameDuration`、`SubregionBlockPixelsSize`、`QPMapRegionPixelsSize`）与 45 的元素相同。
- 55 对 39：`HeapDesc` 到 `pResolutionList` 为止同偏移，表尾多 `Pow2DownscaleFactor`；因此 `IsSupported` 与两个池容量的偏移比 39 类各后移 8 字节。

### 编码器堆与不透明元数据

编码器堆的三块内部块（输入副本面、H.264 的 POC 类型 2 暂存、元数据暂存与临时重建帧区）与容量算式 `d3d12_video_enc_heap_bytes` 见[视频编码的设计](../encoder/design.md)的"编码器堆的驱动自有内存"。码流缓冲与应用的重建帧纹理不进堆。

一帧的不透明元数据是 `struct d3d12_video_enc_metadata`，共 152 字节。前 96 字节与可读布局逐字节相同（72 字节的 `D3D12DDI_VIDEO_ENCODER_OUTPUT_METADATA_0083_0` 之后紧跟一项 24 字节的 `D3D12DDI_VIDEO_ENCODER_FRAME_SUBREGION_METADATA_0083_0`，本驱动一帧一片），解析只把这 96 字节拷进应用的可读布局缓冲；之后是只进日志与单测的诊断字段。字段说明见[视频编码的设计](../encoder/design.md)的"不透明元数据与解析"。开发板实测的第 43 类回答是对齐 8/8、元数据 152 字节。

元数据由 CPU 在编码作业完成后填写，没有硬件访问约束；访问对齐报 8，因为结构里有 64 位字段，起点按 8 对齐时它们不跨 8 字节边界。码流缓冲的访问对齐报 8：VEPU580 的码流写指针 `0x402C` 的地址取第 30～3 位，按 8 字节一档；VEPU121 的输出起点同样按 8 字节对齐。宿主把参数集写在码流缓冲开头，并补零到该对齐的倍数。

两种编码标准的子区域块像素大小取库的取整常量：H.264 是宏块 16，HEVC 是最小 CB 8。调用方（mesa）写参数集的编码宽高按它向上对齐；报小了编码宽高与硬件编出的不一致。

### ENCODER_SUPPORT 的验证位

判定按 `venc_d3d12_h264_ps` 与 `venc_d3d12_hevc_ps` 的同一组次序。不通过的项各置一位：

| 位 | 取值 | 判定 |
|---|---|---|
| `CODEC` | 0x1 | 编码标准不在表里、开关关、类没报出 |
| `PROFILE` | 0x2 | profile 不在 H.264 MAIN/HIGH、HEVC MAIN |
| `LEVEL` | 0x4 | level 或 tier 超出库收的范围 |
| `FORMAT` | 0x8 | 输入格式不是 NV12 |
| `CONFIG` | 0x10 | 配置标志不在收下的位；H.264 的直接预测或去块方式超出；HEVC 的 CU 不是 8×8～64×64 |
| `RC_MODE` | 0x20 | 码率模式不是 CQP、CBR、VBR |
| `RC_CONFIG` | 0x40 | 码率标志或码率参数不合；或清单某一项按帧率与码率在本驱动最高级别之内求不出级别 |
| `INTRA` | 0x80 | 帧内刷新不是 NONE |
| `SUBREGION` | 0x100 | 子区域布局不是 FULL_FRAME |
| `RESOLUTION` | 0x200 | 分辨率清单为空或有一项超出 64×64～4096×2304 或不是偶数 |
| `TARGET_MISMATCH` | 0x400 | 只用于 `_0080_2`：`TargetLevel` 低于求出的级别，或 `TargetProfile` 与建议档次不同 |
| `GOP` | 0x800 | `PPicturePeriod` 不是 1（0 为全帧内，大于 1 含 B 帧）；H.264 的 POC 类型不是 0 或 2；两个长度位超过库的上限 |

`_0082_0` 起的验证位枚举没有 PROFILE 与 LEVEL 的单独位，回答时折进 CODEC 位。输入 `MaxReferenceFramesInDPB` 不是判据，规则与依据见[视频编码的平台规则](../encoder/platform.md)的"综合查询的 `MaxReferenceFramesInDPB`"。`GENERAL_SUPPORT_OK` 仅在判定位为 0 时置。

建议的 profile 与 level 是出参，经调用方给的描述指针写：建议 profile 对 H.264 按请求的配置标志写相配的档（请求自适应 8×8 变换时 HIGH，其余 MAIN），对 HEVC 写 MAIN；建议 level 对清单逐项按尺寸、帧率、码率与参考帧数求最低级别后取最高的一个（`d3d12_video_enc_rule_min_level`，求法见[视频编码的设计](../encoder/design.md)的"建议级别"）。每分辨率的限制按清单项数逐项写 `MaxSubregionsNumber` 1、`MaxIntraRefreshFrameDuration` 0、子区域块像素大小 16/8、QP 图块像素大小 16/16。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 三类视频按"该类已实现"才报，实验开关只顶替常量 | 规范要求报出某一类就把那一类做全。与 D3D11 的"库未就绪不报"、增强屏障的"能力位最后单独报"同一做法 | 本模块就按能力报 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:74-76、109-148] |
| `pfnGetOptionalDDITables` 回 0 张，`pfnFillDDITable` 收到视频表类型时照填 | 该函数的语义查不到原文；开发板实测运行时回 0 张之后直接要第 27 号表；微软示例驱动回 0 张、填表里列着视频表类型；风险不对称 | 报五张视频表各一张 | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12Adapter.cpp:406-416、476-500] |
| 视频事实在适配器一层经 `gdi32` 读一次 | D3D9 已这样读；D3D12 运行时回调查不了节点元数据；不改动后端表 | 在设备一层经运行时回调读，要加后端表项与内核转义 | 本文件"视频事实的读法" |
| 21 个永久桩装通用桩，列表一级行为留给后续的视频命令模块 | 置列表错误要命令列表对象与 `pfnSetCommandListErrorCb`；本模块之后视频队列仍被拒绝。设备视频表的 10 个永久桩是最终形态 | 本模块就装列表一级的 `SetProtectedResourceSession` 与置错误 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:98] |
| 成员名单由脚本生成并提交，填表按名单进行，构建期不运行脚本 | 构建不依赖 Python 与 WDK 的安装路径；名单变化在自测与提交评审里可见 | 构建期重新生成名单；手写十二份名单 | 生成脚本 `gen_ddi_members.py` |
| 扩展特性报 VIDEO 一行、视频表照填 | 本驱动要实现 D3D12 视频；微软示例驱动一个扩展特性都不报、视频表类型回 `E_UNEXPECTED` | 照示例驱动不报 VIDEO | [参考: ext-src/graphics-driver-samples/compute-only-sample/cosumd12/CosUmd12ExtendedFeaturesDdi.cpp:3-44] |
| 视频事实在适配器层读，不在设备一层读 | D3D11 视频在设备一层经运行时回调读专利开关与 `0xE08`；D3D12 运行时回调不搬查询类型 | 照 D3D11 的做法 | 本文件"视频事实的读法" |
| 规范要求报出即做全，未实现的类不报，实验开关下报出只供读数 | 应用看到的视频支持与实际能力一致 | 规范与示例驱动都没有"未实现也报"的做法 | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:109-148] |
| `pfnGetSupportedExtendedFeatures` 只列不大于 `HighestAllowedFeatureNumber` 的特性 | 规范与示例都没有写这个入参的用法；按名字推断为运行时不打算启用高于它的特性 | 忽略这个入参，列出登记表全部可报行 | [推断]；开发板读回见 [platform.md](platform.md) |
| 表外类型回 `E_NOTIMPL`；加密与内容保护四类回 `E_INVALIDARG` | 与设备核心表的表外类型一致；加密与内容保护没有扩展特性行，运行时把它们当作"没有这类可查" | 表外类型也回 `E_INVALIDARG`；加密与内容保护回答全 0 | [SDK: um/d3d12umddi.h:4327-4379] |
| 各类回答只清零并填写出参，入参与存储描述不动 | 调用方复用同一结构连续再查；只写出参时不必逐类列出要恢复的入参，新增入参字段也不会漏恢复 | 整个结构清零后再恢复 Node、Codec、Profile、Level 等入参 | [SDK: um/d3d12umddi.h:16129-16150]（各结构逐字段的 input / output 标注） |
| 第 34 类的比例项数不等于第 33 类的回答时回 `E_INVALIDARG` | 编码规范写明两者必须相等；项数不符是调用方的参数错误，不是"不支持" | 回 `S_OK` 且 `IsSupported = FALSE` | [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Encoding_H264_HEVC.md:479-481] |

## 上板读回

开发板实测运行时在填完扩展特性表之后是否查询 VIDEO、之后按什么次序要五张视频表，与 `HighestAllowedFeatureNumber` 的实际取值、视频列表表的实际表号，都在探针 `-vcaps` 的一轮里读回。读回的两项（完整读数见[视频接口的平台事实](platform.md)的"上板读回"）：

| 项 | 读什么 | 结论 |
|---|---|---|
| B1 | `ID3D12VideoDevice4`、`ID3D12VideoEncodeCommandList4` 的 `QueryInterface` 结果与运行时的调用次序 | 两个接口没有读到：取不到视频设备。运行时在启用 VIDEO 特性之后依次要表类型 4、11、12、13、14、21、22，表号都是 0；没有要表类型 7 |
| B2 | `pfnGetSupportedExtendedFeatures` 的 `HighestAllowedFeatureNumber` 取值，与 VIDEO 报出前后两个查询的答复 | `HighestAllowedFeatureNumber` 为 12。VIDEO 不报时回答 1 个（特性 4），报出时回答 2 个（次序 2、4），运行时只查特性 2 的版本、建设备时启用特性 4 版本 1 |
