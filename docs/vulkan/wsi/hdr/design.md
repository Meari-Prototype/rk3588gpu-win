# HDR 与 10 位交换链的设计

本文件写格式表的五行、过滤条件、显示器 HDR 状态的判定、色彩空间与元数据的转交，以及设计选择。

## 概述

本模块的判定分成四段，判定函数都是 `static inline` 的纯函数，集中在 `wsi_common_win32_color.h`。表里的 DXGI 数值以整数写进头文件，`wsi_common_win32.cpp` 用 `static_assert` 与 SDK 的常量逐项比对，头文件因此不引 Windows 头，C 与 C++ 都能包含。

| 段 | 输入 | 输出 | 查询时机 |
|---|---|---|---|
| 格式表与过滤 | 硬件路线可用、实例启用了色彩空间扩展、窗口所在显示器打开 HDR | 这次要报的格式与色彩空间 | 每次 `vkGetPhysicalDeviceSurfaceFormatsKHR` 与 `…Formats2KHR` |
| 显示器 HDR 状态 | 窗口句柄 | 显示器是否打开 HDR | 前一项需要查 HDR 时才枚举输出 |
| 建链查表 | `imageFormat` 与 `imageColorSpace` | 表里的行号；表外的一对拒绝建链 | `vkCreateSwapchainKHR` |
| 色彩空间与元数据 | 行号、`VkHdrMetadataEXT` | `SetColorSpace1` 的调用；`SetHDRMetaData` 的参数 | 建链时设置色彩空间；每次呈现之前转交元数据 |

依赖 [窗口表面与交换链](../swapchain/README.md)（`VK-WSI-SWAP`）：格式查询与建链都在该模块的入口里，本模块只决定表里的取值与设置。依赖 [硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）：行 2～4 只在硬件路线可用时报告，建链时由该模块建共享纹理与合成交换链。原因：软件路线按 32 位 8 位通道的 DIB 逐行拷贝，10 位与 FP16 的内容在它上面会变成错误的颜色，报告一行应用也无法使用。

## VK-WSI-HDR-TABLE 格式表与过滤

### 触发条件

`wsi_win32_surface_get_formats` 与 `wsi_win32_surface_get_formats2` 各调一次 `wsi_win32_surface_format_rows`。

### 流程

表五行，次序固定。

| 行 | `VkFormat` | `VkColorSpaceKHR` | DXGI 格式 | DXGI 色彩空间 | 条件 |
|---|---|---|---|---|---|
| 0 | `B8G8R8A8_SRGB`（50） | `SRGB_NONLINEAR_KHR`（0） | 87 | 0 | 无 |
| 1 | `B8G8R8A8_UNORM`（44） | 0 | 87 | 0 | 无 |
| 2 | `A2B10G10R10_UNORM_PACK32`（64） | 0 | 24 | 0 | 硬件路线 |
| 3 | 64 | `HDR10_ST2084_EXT`（1000104008） | 24 | 12 | 硬件路线、实例扩展、显示器 HDR |
| 4 | `R16G16B16A16_SFLOAT`（97） | `EXTENDED_SRGB_LINEAR_EXT`（1000104002） | 10 | 1 | 硬件路线、实例扩展、显示器 HDR |

- 前两行没有条件，任何组合都出现。行 2 的 SDR 10 位格式只要求硬件路线：核心枚举里的 `SRGB_NONLINEAR_KHR` 不要求实例扩展。
- `wsi_win32_color_filter` 按行序输出满足条件的行号，`cap` 限住写入的项数但不改变返回值。应用分两次查询（第二次取数组）时，两次得到同一个个数。
- `force_bgra8_unorm_first` 为真时只把前两行换次序，其余行不动。应用通常取第一项，因此取到 `B8G8R8A8_UNORM`。
- 硬件路线可用与否在查询时判定，取法见下一节。查询不建 D3D11 设备。

`wsi_win32_hw_expected` 的两种取法：

- 设备级建立做过时（`present_inited` 为真）取 `d3d11.route.path`，与建链时用的是同一个结果。
- 没做过时按 `wsi_win32_precheck_present_route` 的原因是否为 `NONE` 判，只读会话号、适配器 LUID 与导入回调，现取现算，不写进 WSI 对象。

查询格式早于第一次建链，因此不能指望设备级结果已经存在；预判通过而建设备失败的机器，在查表时仍报告硬件路线可用的那几行，建链时按后面的失败写明原因。

### 并发与加锁

- 纯函数，没有锁，不读全局状态。
- 预判用的三样每次现取；导入回调由驱动在建 WSI 之后挂上，查询时已经存在。

## VK-WSI-HDR-OUT 显示器选择与 HDR 状态

### 触发条件

前一行三段都成立时（硬件路线可用、实例启用了 `VK_EXT_swapchain_colorspace`）才查显示器；不成立时连输出都不枚举，避免为一次格式查询枚举全部显示器。

### 流程

`wsi_win32_output_is_hdr` 的顺序如下。

1. 取格式查询专用的 DXGI 工厂。`IDXGIFactory1::IsCurrent` 为假说明显示拓扑变过，放掉旧的重建。这个工厂与设备级建立的 `dxgi.factory` 分开：查询早于设备级建立，dozen 的 D3D12 路线也不用它。
2. `GetWindowRect` 取窗口矩形。最小化时是很小的负坐标，与任何显示器的交叠面积都是 0。
3. 遍历全部适配器的全部输出，取各自的 `DXGI_OUTPUT_DESC.DesktopCoordinates`，用 `wsi_win32_color_pick_output` 选与窗口交叠面积最大的一个，面积相等时取先枚举到的一个。
4. 对这个输出查询 `IDXGIOutput6`，读 `GetDesc1`。`wsi_win32_color_output_is_hdr` 判定：`ColorSpace` 为 `RGB_FULL_G2084_NONE_P2020`（12）表示 HDR 打开，其余取值都按 SDR。
5. 是 HDR 时第一次写一行：显示器名、`ColorSpace`、`BitsPerColor`。
6. 是 SDR 时写一行原因：显示器名（`DXGI_OUTPUT_DESC1.DeviceName`）、`ColorSpace`、`BitsPerColor`、窗口与它的交叠面积，以及窗口与显示器的桌面矩形。去重见下文。

上板判"打开 HDR 后格式表没有新增"时先看第 5、6 步的两行：有 SDR 一行时，行里的显示器名说明窗口在哪块显示器上，`ColorSpace` 说明 WSI 读到的状态。

SDR 一行的去重：键是"显示器名、`ColorSpace`、`BitsPerColor`"这一组取值。`wsi_win32_output_note_should_log` 在 `color_mutex` 内查 `sdr_notes` 表，同一组只写第一次；窗口移动或改尺寸只改变交叠面积，不再重复写；显示器的状态变了（例如关掉 HDR 后 `ColorSpace` 从 12 变成 0）是新的一组，会再写一行。表有 8 格，满了之后新的一组按溢出计数，第 1、10 次与 100 的倍数次写。

不用 `IDXGISwapChain::GetContainingOutput`：工厂过时之后它返回的是旧输出。合成交换链没有所在的输出，`GetContainingOutput` 在它上面失败。

任一步失败都按 SDR 处理并写一行原因，同一原因只写第一次。少报一行比多报安全：SDR 显示器上报告 HDR 格式会让画面偏暗。

窗口矩形的几种情形：

| 情形 | `GetWindowRect` 的值 | 选到的输出 |
|---|---|---|
| 隐藏窗口 | 窗口建立时的位置；位置为 `CW_USEDEFAULT` 时由系统放在主显示器上 `[推断]` | 交叠面积最大的一块，通常是主显示器 |
| 最小化 | 很大的负坐标（约 -32000） | 没有交叠，写 `no DXGI output overlaps the window`，按 SDR |
| 完全在全部输出之外 | 原值 | 同上 |
| 跨两块显示器 | 原值 | 交叠面积大的一块；相等时取先枚举到的一块 |

隐藏窗口的矩形与可见窗口一样有效：`GetWindowRect` 不看可见性 `[推断]`。窗口不在 HDR 显示器上时格式表没有两个 HDR 行，这是按显示器判定的结果，不是缺陷；测试程序要用参数把窗口放到要判定的显示器上。

输出的状态随用户操作变化：微软文档要求定期查 `IDXGIFactory::IsCurrent`，为假时重建工厂，再从新工厂的输出读 `GetDesc1` `[参考: ext-src/ms-dxgi-swapchain/nf-dxgi1_6-idxgioutput6-getdesc1.md:74]`。第 1 步在每次查询时做这件事。克隆显示或 EDID 无效时系统给出标准 SDR 显示器的缺省值 `[参考: ext-src/ms-dxgi-swapchain/nf-dxgi1_6-idxgioutput6-getdesc1.md:72]`。

### 并发与加锁

- 工厂与枚举都在 `color_mutex` 里，另一个线程重建工厂时不会与这里的枚举重叠。SDR 一行的去重表 `sdr_notes` 也在这把锁里读写。
- `color_factory` 在 `wsi_win32_finish_wsi` 里放掉；没有查询过格式时为空。

## VK-WSI-HDR-SET 色彩空间、元数据与建链

### 触发条件

- 建链时按行设置色彩空间：只有行 3 与行 4 要调 `IDXGISwapChain3::SetColorSpace1`。
- 元数据转交在每帧呈现之前、`Present1` 之前做一次：`hdr_metadata_dirty` 为真时。

### 流程

建链查表在 `wsi_win32_surface_create_swapchain` 的入口。

1. 驱动注册了 `get_d3d12_command_queue` 时行号记 -1，不查表。该路线的格式表是它自己的，格式仍是 `B8G8R8A8_UNORM`。
2. 其余情况用 `wsi_win32_color_find` 查 `imageFormat` 与 `imageColorSpace` 这一对。表外的一对写一行原因并返回 `VK_ERROR_INITIALIZATION_FAILED`：`vkCreateSwapchainKHR` 的错误码里没有格式不支持的码。
3. 行号记在链上（`color_row`），合成交换链与共享纹理的 DXGI 格式、要不要设置色彩空间、元数据要不要转交都按这一行。

设置色彩空间在 `wsi_win32_create_composition_swapchain_once` 与 `wsi_win32_create_window_swapchain` 里，做法相同：

1. 需要设置时先调一次 `CheckColorSpaceSupport`，`PRESENT` 位没有置位或调用失败时写一行。
2. 随后仍然调 `SetColorSpace1`。失败时这一条链的硬件建立失败：合成链由调用方按软件路线重建，而这一行不能走软件路线，因此最终建链失败；窗口链直接返回失败。
3. 行 0～2 不调：8 位与 10 位 SDR 的缺省色彩空间就是 sRGB 非线性。

支持位只作记录。微软文档写明没有报告支持的色彩空间仍可能设置成功并显示，且支持位按窗口所在的输出判定，而合成交换链没有所在的输出。查询格式之后窗口移到 SDR 显示器、或 HDR 被关掉时，建链也不应因此失败。

元数据转交：

1. `vkSetHdrMetadataEXT` 的链级回调 `wsi_win32_set_hdr_metadata` 只存副本并置 `hdr_metadata_dirty`，不加锁。外部同步按规范由应用负责。
2. 呈现线程在 `Present1` 之前、持即时上下文的锁时调 `wsi_win32_apply_hdr_metadata`，先把 `dirty` 清掉再转交，失败不重试，避免每帧重复同一行日志。
3. 只有行 3 转交：`wsi_win32_color_metadata_ok` 为真时换算成本地结构，再查询 `IDXGISwapChain4`，调 `SetHDRMetaData(HDR10)`。DXGI 的 HDR10 元数据类型只对 ST2084 有意义。
4. 其余行（含行 -1）存下元数据但不转交，写一行原因。`pNext` 不解析。

规范规定元数据在下一次 `vkQueuePresentKHR` 时生效，因此换算与转交都放在呈现路径上，不在 `vkSetHdrMetadataEXT` 里做。

元数据换算的字段与单位：

| 本地的字段 | DXGI 的字段 | 单位与换算 |
|---|---|---|
| `red_primary[2]` 等四个色度对 | `RedPrimary` 等 | 色度乘以 50000 后四舍五入，上限 50000 |
| `max_mastering_luminance` | `MaxMasteringLuminance` | 整数尼特 |
| `min_mastering_luminance` | `MinMasteringLuminance` | 万分之一尼特，乘以 10000 后四舍五入 |
| `max_content_light_level` | `MaxContentLightLevel` | 整数尼特，上限 65535 |
| `max_frame_average_light_level` | `MaxFrameAverageLightLevel` | 整数尼特，上限 65535 |

非数与负值按 0（规范允许未知的元数据填 0）；超过上限的按上限，正无穷因此落到上限。输入是 float，先转 double 再乘，避免色度在乘法里损失精度。

公共层按链取元素：`wsi_SetHdrMetadataEXT` 给第 i 条链传 `&pMetadata[i]`。规范写明 `pMetadata` 是长度为 `swapchainCount` 的数组；只传 `pMetadata`（第 0 个元素）时，一个 `VkPresentInfoKHR` 里除第一条之外都会取得第 0 个元素的元数据。

### 共享纹理的格式与行距

共享纹理与合成交换链的 DXGI 格式都取表里的行：行 0、1 是 87（`B8G8R8A8_UNORM`），行 2、3 是 24（10 位），行 4 是 10（FP16）。D3D 用户态驱动按共享资源建线性纹理，行距 256 字节对齐。每像素的字节数与行距：

| 行 | 每像素字节 | 1920×1080 的行距 | 1920×1080 按页取整后的字节数 |
|---|---|---|---|
| 0、1、2、3 | 4 | 7680 | 8294400 |
| 4 | 8 | 15360 | 16588800 |

10 位的每像素字节数与 8 位相同，行距因此不变；FP16 是它的两倍。导入一侧按纹理的格式核对行距，格式不对时导入被拒。

### 并发与加锁

- 建链的查表与设置色彩空间在建链的调用线程上执行，不取额外的锁。
- 元数据转交在即时上下文的锁里，与 `Present1` 同一次持锁；`hdr_metadata_dirty` 的读写由应用的外部同步保证。

## VK-WSI-HDR-LOG 日志与原因计数

### 触发条件

显示器判不出 HDR、显示器判为 SDR、建链被拒、色彩空间支持位不足、元数据没有转交时各写一行。

### 流程

格式与原因表见 [reference.md](reference.md)。计数按原因分键，同一原因只写第一次、第 10 次与 100 的倍数次：

- 显示器判不出的九种原因各一个键。
- 显示器判为 SDR：每组"显示器名、`ColorSpace`、`BitsPerColor`"一个键，表满之后共用一个溢出计数（见上一节）。
- 建链被拒的三种情形各一个键：表外的一对、硬件路线失败且这个格式不能走软件路线、选路本身就是软件。
- 色彩空间支持位两类：调用失败、`PRESENT` 位没有置位。
- 元数据未转交两类：这一行不是 HDR10、建链没有查表。
- 元数据设置失败两类：取不到 `IDXGISwapChain4`、`SetHDRMetaData` 失败。

### 并发与加锁

SDR 一行的去重表在 `color_mutex` 内读写。其余计数是函数内的静态变量，用 `p_atomic_inc_return`（`util/u_atomic.h`）原子自增，次数不会重复；写日志不加锁，行与行之间的先后不固定。这个计数只用于避免日志被重复行占满。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 只在窗口所在的显示器打开 HDR 时报告 HDR10 与 scRGB | 状态是 SDR 显示器上报告 HDR 色彩空间会让应用以为可以输出 HDR，画面偏暗；支持位与显示器状态一致。因此查询时枚举输出读 `GetDesc1`，不成立时这两行不报 | scRGB 始终报告；按 `CheckColorSpaceSupport` 的支持位决定报告 | `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]` |
| 显示器判为 SDR 时也写一行，按"显示器名、`ColorSpace`、`BitsPerColor`"去重 | 状态是只在 HDR 时写一行，SDR 时看不出 WSI 选了哪块显示器、读到什么色彩空间，"窗口不在 HDR 显示器上"与"系统没有打开 HDR"无法区分。因此 SDR 时写出所选显示器与读数；交叠面积不进键，窗口移动时不重复写 | 只在 HDR 时写；每次查询都写；按原因计数而不按取值 | `[推断]` |
| 10 位 SDR 只要求硬件路线，不要求实例扩展 | 状态是 `SRGB_NONLINEAR_KHR` 是核心枚举，10 位的内容在硬件路线上不经 CPU 拷贝。因此行 2 的条件只有硬件路线 | 与两个 HDR 行同样要求实例扩展 | `[参考: src/vulkan/wsi/wsi_common_display.c:1345]` |
| 非 8 位格式的硬件路线失败时不退回软件路线 | 状态是软件路线按 32 位 8 位通道的 DIB 逐行拷贝，10 位与 FP16 的内容会变成错误的颜色。因此建链返回 `VK_ERROR_INITIALIZATION_FAILED` 并写一行格式、色彩空间与失败的那一步。依据是 `wsi_win32_color_sw_ok` 的注释与 `wsi_win32_queue_present` 的软件分支 | 软件路线加格式转换 | `[推断]` |
| 支持位只写日志，不作建链成败的依据 | 状态是微软文档写明没有报告支持的色彩空间仍可能设置成功并显示，且支持位按窗口所在的输出判定。因此只记支持位，成败由 `SetColorSpace1` 决定 | 支持位为 0 时拒绝建链 | `[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiswapchain3-checkcolorspacesupport]` |
| 元数据只对 HDR10 那一行转交 | 状态是 DXGI 的 HDR10 元数据类型只对 ST2084 有意义，给 scRGB 或 SDR 的链送去会与这一行的色彩空间不符。因此其余行存而不交并写一行 | 全部转交；按应用给的 `pNext` 判类型 | `[参考: src/vulkan/wsi/wsi_common_display.c:2665]` |
| 元数据在呈现路径上转交，dirty 先清 | 状态是规范规定元数据在下一次 `vkQueuePresentKHR` 时生效。因此在 `Present1` 之前转交，失败不重试 | 在 `vkSetHdrMetadataEXT` 里立即转交；失败时每帧重试 | `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:8843]` |
