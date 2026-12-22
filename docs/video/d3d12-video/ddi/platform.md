# D3D12 视频接口的平台事实

本文件写 D3D12 视频的规范与运行时规则、列表表句柄的出处、运行时交出视频设备的条件、视频架构 `IOCoherent` 在三种架构进程上的运行时分流，以及上板读回的两项。本模块自己的设计见 [design.md](design.md)。

## 规范的要求

视频函数表是 D3D12 的扩展特性（VIDEO）报出之后才可用的可选表。规范对报出的类有三条要求：

- 每张函数表必须填满。没有报出的队列类型可以把函数表填成空指针；报告某一类时，该类的命令列表表与队列表必须填满 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:74-76]。
- 报告任一视频特性版本的驱动，必须支持设备视频表的 `pfnGetCaps` [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:76]。
- 报告视频特性版本时，至少报一类视频命令类型（解码、处理、编码）[参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:98]。

报出某一类时，该类还要满足：

- 用该类的命令队列支持谓词、时间戳查询与历史缓冲 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:109-148]；
- 该类的命令列表表、队列表与设备视频表里对应的建立、销毁与大小入口必须填满 [参考: ext-src/DirectX-Specs/d3d/D3D12_Video_Motion_Estimation.md:109-148]。

本驱动三个"已实现"常量都是 1：三类的函数表都已填满，谓词与时间戳查询可用（[视频辅助命令](../aux-commands/README.md)）。不设实验开关时三类按能力报出，有能力的类报出、没有能力的类不报。实验开关 `RK_D3D12_VIDEO_CAPS=1` 只顶替常量；三个常量都为 1 时，它不改变报出的结果。

## 表类型与大小

`D3D12DDI_TABLE_TYPE` 的视频表类型与值 [SDK: um/d3d12umddi.h:2494-2509]：

| 表类型 | 值 | 结构 |
|---|---|---|
| `D3D12DDI_TABLE_TYPE_0020_DEVICE_VIDEO` | 4 | `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0` |
| `D3D12DDI_TABLE_TYPE_0022_COMMAND_QUEUE_VIDEO_DECODE` | 11 | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` |
| `D3D12DDI_TABLE_TYPE_0022_COMMAND_LIST_VIDEO_DECODE` | 12 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094` |
| `D3D12DDI_TABLE_TYPE_0022_COMMAND_QUEUE_VIDEO_PROCESS` | 13 | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` |
| `D3D12DDI_TABLE_TYPE_0022_COMMAND_LIST_VIDEO_PROCESS` | 14 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094` |
| `D3D12DDI_TABLE_TYPE_0053_COMMAND_LIST_VIDEO_ENCODE` | 21 | `D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094` |
| `D3D12DDI_TABLE_TYPE_0053_COMMAND_QUEUE_VIDEO_ENCODE` | 22 | `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` |

结构定义见 `d3d12umddi.h` 的 `D3D12DDI_DEVICE_FUNCS_VIDEO_0082_0`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_DECODE_0094`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_PROCESS_0094`、`D3D12DDI_COMMAND_LIST_FUNCS_VIDEO_ENCODE_0094` 与 `D3D12DDI_COMMAND_QUEUE_FUNCS_VIDEO_0020` [SDK: um/d3d12umddi.h:16967-16995、17238-17258、17260-17277、17279-17296、4713-4720]。64 位下的大小依次是 208、120、120、144 与 40 字节；32 位是 104、60、60、72 与 20 字节。

表的项数取结构里的槽位数，按"成员数 × 指针大小"核对表大小。视频队列表的三种表类型共用一个结构，运行时分别给三个表实例；解码与处理是两个独立的队列实例，应用要在两个队列之间自行同步，驱动不得隐式同步 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ne-d3d12umddi-d3d12ddi_command_queue_flags.md:87]。

## 列表表的运行时表句柄

视频命令列表表填好之后，运行时要拿回 `D3D12DDI_HRTTABLE`：

- `pfnFillDDITable` 为该表类型被调用时，驱动必须记下 `D3D12DDI_HRTTABLE`，供以后建命令列表时交给 `pfnSetCommandListDDITableCb` [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3d12umddi/ns-d3d12umddi-d3d12ddi_command_list_funcs_video_decode_0032.md:102]。
- 三张视频命令列表表各记一个句柄，表号只收 0。视频列表没有 Bundle，说明页也没有写表号的可取值；运行时实际给的表号由开发板读回。

视频队列表没有对应的运行时表句柄记录。

## 视频事实的读数

四个专利开关与 `0xE08` 的读数由适配器层经 `gdi32` 读取，读法与 D3D9 适配器层相同。开关是适配器键（`D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_QUERYREGISTRY`）里的 `REG_DWORD`；`0xE08` 是 `D3DKMTEscape` 的 `VIDEO_STATE` 转义。

开发板实测：

- `0xE08` 的读数（旧驱动包，包号未记）为版本 5、`size` 264、回填 264；现行内核按 `RKGPU_VIDEO_STATE_VERSION` 回版本 10、1400 字节；
- 内核按 VDPU381、VDPU981、VEPU580、VDPU121、RKJPEGD 的次序从节点序 1 起连续编号，没起来的单元没有节点。

读不到时按"没有"处理，不另设回退。读数在适配器第一次被要视频能力时读一次，之后同一适配器的多台设备只读这一份。

## 运行时交出视频设备的条件

开发板实测，应用第一次取 `ID3D12VideoDevice` 时，运行时按以下次序调用驱动：

1. `pfnEnableExtendedFeature` 启用 VIDEO 特性（版本 30）；
2. `pfnFillDDITable` 依次填表类型 4、11、12、13、14、21、22，表号都是 0；
3. 设备视频表的 `pfnGetCaps` 查类型 22、19、29、30、10、1、6，再对每个解码 profile 查类型 11、2、28；
4. `pfnCheckFormatSupport` 查解码输出格式 NV12（DXGI 格式 103）、P010（DXGI 格式 104）与 YUY2（DXGI 格式 107）。

开发板实测，这三个查询的回答依次为 `format 103 -> 0x242e7`、`format 104 -> 0x242a7`、`format 107 -> 0x80`。前两者含解码输出位（0x20）；107 的回答只有视频处理输入位（0x80）时，运行时在它之后拆掉设备，应用得 `E_NOINTERFACE`（`0x80004002`）。运行时要求解码输出格式在格式支持里有相应的位，才交出视频设备 [推断]。依据：107 的格式支持查询是拆设备之前最后的调用，其余调用都成功；规范与说明页没有查到这条规则的原文。补齐之后同一查询应包含 0x20。

本驱动按三类判定回答这三个格式的视频位：NV12 与 P010 在报出解码时带解码输出位；YUY2 另要报出收 YUY2 的解码 profile（JPEG 4:2:2 两行）。各格式的取值见[视频资源的参考](../resources/reference.md)的"视频位表"。

以上次序在开发板以往的 26100 系统上测得。

### 清单包含 MPEG-1 时不返回视频设备

`D3D12Core.dll` 10.0.26100.10248（Windows 26300.10251）与 Agility 运行时 1.620.2 在清单（类型 1）中发现 MPEG-1（`6f3ec719-3735-42cc-8063-65cc3cb36616`）时终止，不再查询后面的类型，应用得到 `E_NOINTERFACE`（`0x80004002`），解码、处理与编码因此都不可用。开发板实测，六个旧格式各自单独报告（其余五个不报告，其他格式正常报告）时：

| 单独报告的旧格式 | `QueryInterface(ID3D12VideoDevice)` |
|---|---|
| MPEG-1 | `0x80004002` |
| MPEG-2 | 成功 |
| MPEG-2 与 1 | 成功 |
| MPEG-4 Part 2 Simple | 成功 |
| MPEG-4 Part 2 Advanced Simple | 成功 |
| VP8 | 成功 |

六个全部报告时失败；仅去除 MPEG-1、报告其余五个时成功。MPEG-1 是驱动可报告的 18 个 profile 中唯一未在 D3D12 头文件中定义的 [SDK: um/d3d12video.h:6334-6370，10.0.28000 版]，仅 D3D11 的头文件定义了它（`D3D11_DECODER_PROFILE_MPEG1_VLD`）[SDK: um/d3d11.h]。运行时因此拒绝它 [推断]，未查到说明这条规则的文档。

这是系统变化带来的兼容问题，不是驱动的回归：30.26.1218.312 的 D3D12 用户态驱动在以往的 26100 系统上报告 18 个 profile（含 MPEG-1）时可以取得视频设备，同一份文件在 26300 系统上同样得到 `0x80004002`；它与 30.26.1222.1355 之间，视频能力回答的源码仅许可头不同。未查明具体是哪个系统组件收紧了检查：以往的系统上未使用 Agility 1.620.2 测试。

本驱动在 D3D12 一侧不报告 MPEG-1：能力回答、建解码器与建解码器堆都使用 `vcore_c_build_profile_plan_d3d12`（公共层 `VideoCaps.h` 的 `ProfilePlanForD3d12`），这一行的原因短词是 `d3d12-unsupported`。MPEG-1 的码流在 D3D12 下使用 `D3D12_VIDEO_DECODE_PROFILE_MPEG1_AND_MPEG2` 解码。D3D11 与 D3D9 仍报告 MPEG-1。

## 视频架构 IOCoherent 的运行时分流

本驱动在设备视频表第 46 类（`D3D12DDICAPS_TYPE_VIDEO_0098_ARCHITECTURE`）[SDK: um/d3d12umddi.h:17835-17838] 的 `answer_architecture`（`src/panfrost/d3d12/d3d12_video_caps.c`）中，三个架构实体（ARM64、x64、x86）均返回 `IOCoherent = TRUE`（不引用能力 1002 的 `d3d12_caps_iocoherent_for_entity_arch`，能力 1002 保持原有按实体架构返回）。开发板上三种进程查询 `D3D12_FEATURE_VIDEO_ARCHITECTURE`（`17`）[SDK: um/d3d12video.h:313] 均获得 `1`：

- 原因与运行时校验：Windows 11 `D3D12Core.dll` 的 `ValidateEncodeFrame` 与 `ValidateResolveEncoderOutputMetadata`（依据：编译电脑 `System32\D3D12Core.dll` `10.0.26100.9818` 的反汇编）在查得 `D3D12_FEATURE_VIDEO_ARCHITECTURE.IOCoherent == 0` 时，直接拒收位于 `D3D12_HEAP_TYPE_READBACK` 或 `CUSTOM + WRITE_BACK` 堆上的码流缓冲与解析后元数据缓冲，并以 `E_INVALIDARG`（`0x80070057`）毒化编码命令列表（不调用驱动 `pfnEncodeFrame` / `pfnResolveEncoderOutputMetadata`）。Edge 158 / Chromium 的 `D3D12VideoEncodeAccelerator` 不查询 `D3D12_FEATURE_VIDEO_ARCHITECTURE`，直接将码流与解析后元数据建在 `READBACK` 堆上；在原返回 `FALSE` 时，`Close()` 失败触发 Chromium 错误码 32（`kD3D12CloseCommandListFailed`），导致原生 ARM64 下的 Edge 退回 OpenH264（见 [编码平台事实](../encoder/platform.md)）。
- 内存一致性安全：内核驱动（`driver/gem.c`）将包括 `READBACK` / `WRITE_BACK` 在内的全部 CPU 可见堆均按写合并（`MmWriteCombined`，非缓存）映射（见[CPU 映射与缓存属性](../../../d3d12/memory/cpu-access/README.md)），不存在会脏或陈旧的 CPU 缓存行。因此在第 46 类返回 `IOCoherent = TRUE` 对硬件内存一致性安全，不需要额外 CPU 缓存刷新（若未来内核引入可缓存的 CPU 写回映射，须重新评估本项）。

Windows 11 26100 的 `D3D12Core.dll`（10.0.26100.9818，`System32` 与 `SysWOW64` 两份）与 `KernelBase.dll` 的运行时分流机制保持如下 `编译电脑实测`：

- `D3D12Core.dll` 在初始化视频接口时调用 `GetNativeSystemInfo`，将 `SYSTEM_INFO` 缓存在设备对象中；在 `ID3D12VideoDevice::CheckFeatureSupport` 处理 `D3D12_FEATURE_VIDEO_ARCHITECTURE` 时，判断缓存的 `wProcessorArchitecture` 是否等于 `PROCESSOR_ARCHITECTURE_ARM`（`5`）或 `PROCESSOR_ARCHITECTURE_ARM64`（`12`）：仅当等于 `5` 或 `12` 且视频特性版本不低于 29（`0098_0`）时，才调用驱动设备视频表的 `pfnGetCaps(Type=46)`；其余取值不调用驱动 DDI，直接写入 `*pData = 1`（`IOCoherent = TRUE`）并返回 `S_OK` `编译电脑实测`。

开发板（Windows 11 ARM64）上三种进程的执行路径如下：

| 进程 | `D3D12Core.dll` 取得的 `GetNativeSystemInfo` 架构号 | 是否调用驱动 `Type=46` | 应用获得的 `IOCoherent` |
|---|---|---|---|
| 原生 ARM64 | `12`（`PROCESSOR_ARCHITECTURE_ARM64`） | 调用 ARM64 实体，返回 `1`（历史返回 `0` `开发板实测`） | `1` |
| 32 位 x86 WoW64 | `SysWOW64\KernelBase.dll!GetNativeSystemInfo` 检查调用方返回地址所在模块，识别微软操作系统签名的内置模块 `C:\Windows\SysWOW64\D3D12Core.dll` 后豁免架构伪装，转调系统调用 `RtlGetNativeSystemInformation`（`0x1f6`）返回真实宿主架构 `12`（`ARM64`）`编译电脑实测` | 调用 x86 实体，返回 `1`（历史返回 `0` `开发板实测`） | `1` |
| 64 位 x64 仿真 | `System32\KernelBase.dll!GetNativeSystemInfo` 与 `GetSystemInfo` 逐指令相同，均调用 `ZwQuerySystemInformation(SystemProcessorInformation)`，无 `IsWow64Process2` 分支与内置模块豁免，对 `IMAGE_FILE_MACHINE_AMD64` 仿真进程返回 `9`（`PROCESSOR_ARCHITECTURE_AMD64`）`编译电脑实测` | 不调用驱动，直接写入 `1` | `1` `开发板实测` |

- 未签名的 32 位程序自行调用 `GetNativeSystemInfo` 时，不满足 `SysWOW64\KernelBase.dll` 的内置模块豁免条件，收到伪装后的 `9`（`AMD64`），与同进程内 `SysWOW64\D3D12Core.dll` 获得的 `12`（`ARM64`）不同 `编译电脑实测`。用户态测试程序不得以自身调用 `GetNativeSystemInfo` 的结果推断运行时的分支。

## 上板读回

探针 `-vcaps` 的一轮里读回下面两项，结论写入本表与 [testing.md](testing.md) 的验证记录。

| 项 | 读什么 | 结论 |
|---|---|---|
| B1 | `ID3D12VideoDevice4`、`ID3D12VideoEncodeCommandList4` 的 `QueryInterface` 结果，以及运行时要视频表的次序与表号 | 两个接口没有读到：取不到视频设备（见上一节）。运行时在启用 VIDEO 特性之后依次要表类型 4、11、12、13、14、21、22，表号都是 0；没有要表类型 7。`pfnGetOptionalDDITables` 回 0 张不影响运行时来要视频表 |
| B2 | `pfnGetSupportedExtendedFeatures` 的 `HighestAllowedFeatureNumber` 取值，与 VIDEO 报出前后两个查询的答复 | `HighestAllowedFeatureNumber` 为 12，两段式查询（先 `*puFeatures` 为 0 取个数，再取列表）。VIDEO 不报时回答 1 个（特性 4），运行时随后查特性 4 的版本、启用特性 4 版本 1。VIDEO 报出时回答 2 个（次序 2、4），运行时只查特性 2 的版本（回答 30），建设备时启用特性 4 版本 1；特性 2 到应用第一次取视频设备时才启用 |

## 本机参考

| 参考 | 路径 |
|---|---|
| WDK 头（表类型、扩展特性、视频能力类型与结构） | `%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0\um\d3d12umddi.h` |
| DDI 说明页（列表表句柄、队列表标志） | `ext-src\windows-driver-docs-ddi\wdk-ddi-src\content\d3d12umddi\` |
| 规范（视频特性与三类要求） | `ext-src\DirectX-Specs\d3d\D3D12_Video_Motion_Estimation.md`、`D3D12_Video_Encoding_H264_HEVC.md` |
| 微软示例驱动（扩展特性与填表） | `ext-src\graphics-driver-samples\compute-only-sample\cosumd12\CosUmd12ExtendedFeaturesDdi.cpp`、`CosUmd12Adapter.cpp` |
| 解码寄存器库、视频处理器状态与编码库 | mesa 工作树的 `src/rockchip/vcore/`、`src/rockchip/vdec/`、`src/rockchip/venc/` |
| mesa 的 D3D12 视频调用方 | `mesa\src\mesa-26.0.8\src\gallium\drivers\d3d12\d3d12_video_screen.cpp`、`d3d12_video_enc.cpp` |
