# HDR 与 10 位交换链的参考

本文件写格式与色彩空间的取值、DXGI 的常量、元数据的单位与日志行的格式。

## 表面格式表

`vkGetPhysicalDeviceSurfaceFormatsKHR` 与 `vkGetPhysicalDeviceSurfaceFormats2KHR` 报告下表里满足条件的行，次序固定。

| 行 | `VkFormat` | 取值 | `VkColorSpaceKHR` | 取值 | DXGI 格式 | 取值 | DXGI 色彩空间 | 取值 |
|---|---|---|---|---|---|---|---|---|
| 0 | `B8G8R8A8_SRGB` | 50 | `SRGB_NONLINEAR_KHR` | 0 | `B8G8R8A8_UNORM` | 87 | `RGB_FULL_G22_NONE_P709` | 0 |
| 1 | `B8G8R8A8_UNORM` | 44 | `SRGB_NONLINEAR_KHR` | 0 | `B8G8R8A8_UNORM` | 87 | `RGB_FULL_G22_NONE_P709` | 0 |
| 2 | `A2B10G10R10_UNORM_PACK32` | 64 | `SRGB_NONLINEAR_KHR` | 0 | `R10G10B10A2_UNORM` | 24 | `RGB_FULL_G22_NONE_P709` | 0 |
| 3 | `A2B10G10R10_UNORM_PACK32` | 64 | `HDR10_ST2084_EXT` | 1000104008 | `R10G10B10A2_UNORM` | 24 | `RGB_FULL_G2084_NONE_P2020` | 12 |
| 4 | `R16G16B16A16_SFLOAT` | 97 | `EXTENDED_SRGB_LINEAR_EXT` | 1000104002 | `R16G16B16A16_FLOAT` | 10 | `RGB_FULL_G10_NONE_P709` | 1 |

条件：行 0、1 任何时候都报；行 2 要求硬件呈现路线；行 3、4 还要求实例启用了 `VK_EXT_swapchain_colorspace` 且窗口所在的显示器打开 HDR。`force_bgra8_unorm_first` 为真时只把行 0 与行 1 换次序。

DXGI 的数值以整数写在 `wsi_common_win32_color.h`，驱动里由 `static_assert` 与 SDK 的常量比对，取值见 `[SDK: shared/dxgiformat.h:100、:37、:23]` 与 `[SDK: shared/dxgicommon.h:29-41]`。

## DXGI 常量

| 名称 | 取值 | 用在 |
|---|---|---|
| `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709` | 0 | 8 位与 10 位 SDR 的链；不调 `SetColorSpace1`，缺省即它 |
| `DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709` | 1 | FP16 的 scRGB 链，显式设置 |
| `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020` | 12 | HDR10 的链，显式设置；也用来判显示器的 HDR 状态 |
| `DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT` | 0x1 | `CheckColorSpaceSupport` 的 `PRESENT` 位，为 0 时写一行 |
| `DXGI_HDR_METADATA_TYPE_HDR10` | 1 | `SetHDRMetaData` 的类型 |

FP16 的链不设置时按 `RGB_FULL_G10_NONE_P709` 处理；10 位的链不设置时按 sRGB 处理，因此要显式设置。依据是 `[网页: https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range]`。

`IDXGIOutput6::GetDesc1` 的 `ColorSpace` 为 12 时判为 HDR 打开。同一结构里的 `BitsPerColor` 写进日志；`MaxLuminance` 不参与判定，也不写日志。复制显示或 EDID 无效时 `GetDesc1` 返回 SDR 的缺省值 `[参考: ext-src/ms-dxgi-swapchain/nf-dxgi1_6-idxgioutput6-getdesc1.md:72]`。

`DXGI_OUTPUT_DESC1` 各字段的含义 `[参考: ext-src/ms-dxgi-swapchain/ns-dxgi1_6-dxgi_output_desc1.md:85-95]`：

- `ColorSpace`：显示器当前的高级色彩能力。`RGB_FULL_G22_NONE_P709`（0）表示只有 SDR/sRGB；`RGB_FULL_G2084_NONE_P2020`（12）表示支持高级色彩；`RGB_FULL_G10_NONE_P709`（1）不是显示器使用的色彩空间，只是交换链的中间色彩空间。
- `BitsPerColor`：显示器当前线路格式每个颜色通道的位数。

显示器的色彩与亮度读数在系统运行中会随用户操作变化：应用定期查 `IDXGIFactory::IsCurrent`，为假时重建工厂，再从新工厂的对应输出读 `GetDesc1` `[参考: ext-src/ms-dxgi-swapchain/nf-dxgi1_6-idxgioutput6-getdesc1.md:74]`。

系统的高级色彩状态（`DisplayConfigGetDeviceInfo` 的 `GET_ADVANCED_COLOR_INFO_2`）里 `activeColorMode` 为 `HDR`（2）时，系统按 HDR 输出；这一读数的计算方法见[高级颜色与 HDR 的判定](../../../external/dxgkrnl/advanced-color.md)。`activeColorMode` 与 `GetDesc1` 的 `ColorSpace` 在系统打开 HDR 而 DWM 尚未切换的瞬间是否一致，本机参考查不到。

## HDR 元数据的单位

`VkHdrMetadataEXT` 换算成 `DXGI_HDR_METADATA_HDR10`。

| `VkHdrMetadataEXT` 的字段 | `DXGI_HDR_METADATA_HDR10` 的字段 | 单位 | 换算 |
|---|---|---|---|
| `displayPrimaryRed`、`displayPrimaryGreen`、`displayPrimaryBlue`、`whitePoint` | `RedPrimary`、`GreenPrimary`、`BluePrimary`、`WhitePoint`，各两项 | CIE 的归一化色度 | 乘以 50000 后四舍五入，上限 50000 |
| `maxLuminance` | `MaxMasteringLuminance` | 尼特 | 取整，上限 `0xffffffff` |
| `minLuminance` | `MinMasteringLuminance` | 尼特 | 乘以 10000 后四舍五入，上限 `0xffffffff` |
| `maxContentLightLevel` | `MaxContentLightLevel` | 尼特 | 取整，上限 65535 |
| `maxFrameAverageLightLevel` | `MaxFrameAverageLightLevel` | 尼特 | 取整，上限 65535 |

单位的依据是 `[网页: https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_5/ns-dxgi1_5-dxgi_hdr_metadata_hdr10]`：色度 "normalized to 50,000"，`MaxMasteringLuminance` "in whole nits"，`MinMasteringLuminance` "1/10000th of a nit"。

非数与负值按 0。规范写明未知的元数据可以填 0，且元数据在下一次 `vkQueuePresentKHR` 时生效 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:8843]`。

探针与测试程序用的两组取值：

| 名称 | 主色与白点（五万分之一） | `MaxMasteringLuminance` | `MinMasteringLuminance` | `MaxCLL` | `MaxFALL` |
|---|---|---|---|---|---|
| BT.2020 与 D65 白点、600 尼特 | 35400、14600；8500、39850；6550、2300；15635、16450 | 600 | 0 | 600 | 400 |
| P3 与 D65 白点、1000 尼特 | 34000、16000；13250、34500；7500、3000；15635、16450 | 1000 | 10 | 2000 | 500 |

## 接口

| 接口 | 参数与返回值 | 说明 |
|---|---|---|
| `vkGetPhysicalDeviceSurfaceFormatsKHR`、`vkGetPhysicalDeviceSurfaceFormats2KHR` | 见上表 | 两次查询的结果相同；显示器状态在每次查询时现取 |
| `vkCreateSwapchainKHR` | `imageFormat` 与 `imageColorSpace` | 表外的一对返回 `VK_ERROR_INITIALIZATION_FAILED`；非 8 位格式在软件路线上同样返回它 |
| `vkSetHdrMetadataEXT` | `pSwapchains` 与 `pMetadata` 两个数组 | 公共层给每条链传 `pMetadata[i]`；本驱动只存副本，下一次呈现时转交 |
| `IDXGISwapChain4::SetHDRMetaData` | 类型 `HDR10`、长度与指针 | 只在行 3 调用；失败只写一行，不重试 |

`vkSetHdrMetadataEXT` 的 `pNext` 不解析，`VK_EXT_hdr_metadata` 之外的元数据类型不转交。扩展 `VK_EXT_hdr_metadata` 由本驱动对全部平台报告；Win32 链的转交能力随本模块加入。

## 开关

本模块不新增环境变量。硬件路线的强制与退回仍只由 `MESA_VK_WSI_DEBUG=sw` 决定，见[硬件呈现的参考](../hw-present/reference.md)。

## 日志行

日志写在进程的标准错误。原因文字用英文：程序输出经 ssh 传回时中文会乱码。每条原因只写第一次、第 10 次与 100 的倍数次，行末的 `(this reason N times)` 是这个原因在本进程里的累计次数。

### 显示器判不出 HDR

格式：

```
wsi: surface formats: <原因文字>, result 0x%08x; treating the display as SDR (this reason <次数> times)
```

| 原因文字 | 出现条件 |
|---|---|
| `creating the DXGI factory for display queries failed` | 取格式查询用的工厂失败 |
| `enumerating DXGI adapters failed` | 枚举适配器失败 |
| `enumerating the outputs of a DXGI adapter failed` | 枚举某个适配器的输出失败 |
| `DXGIOutput::GetDesc failed` | 读输出的 `DXGI_OUTPUT_DESC` 失败 |
| `GetWindowRect failed` | 取窗口矩形失败 |
| `running out of memory while collecting DXGI outputs` | 收集输出时分配内存失败；这一条的结果写 0 |
| `no DXGI output overlaps the window` | 没有显示器与窗口相交；结果写 0 |
| `QueryInterface(IDXGIOutput6) on the output failed` | 取 `IDXGIOutput6` 失败 |
| `IDXGIOutput6::GetDesc1 failed` | 读 `DXGI_OUTPUT_DESC1` 失败 |

`result` 是那一步的 `HRESULT`，按 32 位十六进制。判不出时按 SDR 处理，格式表只有前几行。

判出 HDR 时写一行，只写第一次：

```
wsi: surface formats: output "<显示器名>" has HDR on: ColorSpace <取值>, BitsPerColor <取值>; reporting the HDR10 and scRGB formats
```

判出 SDR 时写一行，每组"显示器名、`ColorSpace`、`BitsPerColor`"只写第一次；8 组之后的新组按溢出计数，第 1、10 次与 100 的倍数次写：

```
wsi: surface formats: output "<显示器名>" is SDR: ColorSpace <取值>, BitsPerColor <取值>, window overlap <像素数> pixels (window (<左>,<上>)-(<右>,<下>), output (<左>,<上>)-(<右>,<下>)); not reporting the HDR10 and scRGB formats
```

- `<显示器名>` 是 `DXGI_OUTPUT_DESC1.DeviceName`，例如 `\\.\DISPLAY10`，与 `vkswap -monitor` 列出的设备名相同。
- 两个矩形是 `GetWindowRect` 与 `DXGI_OUTPUT_DESC.DesktopCoordinates`，右下边不含在矩形内。
- 这一行只在硬件路线可用、实例启用了 `VK_EXT_swapchain_colorspace` 时出现：其余情况不查显示器。

### 建链被拒

三种情形各写一行：

```
wsi: swapchain: imageFormat <取值> with imageColorSpace <取值> is not a pair the Win32 backend reports (see vkGetPhysicalDeviceSurfaceFormatsKHR); vkCreateSwapchainKHR returns VK_ERROR_INITIALIZATION_FAILED (this reason <次数> times)
wsi: swapchain: imageFormat <取值> with imageColorSpace <取值>: the hardware present path failed at <步骤>, result 0x<返回码>; the software present path copies rows of 32-bit 8-bit-channel pixels, so this format would show wrong colors; vkCreateSwapchainKHR returns VK_ERROR_INITIALIZATION_FAILED (this reason <次数> times)
wsi: swapchain: imageFormat <取值> with imageColorSpace <取值>: the selected present path is software (reason: <选路原因>, session <会话号>) and the software path copies rows of 32-bit 8-bit-channel pixels, so this format would show wrong colors; vkCreateSwapchainKHR returns VK_ERROR_INITIALIZATION_FAILED (this reason <次数> times)
```

- 第一行：格式与色彩空间不在表里。
- 第二行：硬件路线建链失败，且这一行不能走软件路线。`<步骤>` 是失败的那一步，例如 `CreateSwapChainForComposition`、`binding the composition swapchain to the window`、`creating the swapchain images`；`<返回码>` 是该步的返回码，那一步没有记返回码时取整次建链的返回值。
- 第三行：选路本身就是软件（会话 0、`MESA_VK_WSI_DEBUG=sw`）。`<选路原因>` 的文字见[硬件呈现的参考](../hw-present/reference.md)。

### 色彩空间的支持位

```
wsi: swapchain: CheckColorSpaceSupport for DXGI color space <取值> (row <行号>, imageFormat <取值>, imageColorSpace <取值>): <the call failed|the PRESENT bit is not set>, result 0x<返回码>, support 0x<支持位>; calling SetColorSpace1 anyway (this reason <次数> times)
```

两类原因各一个计数：调用失败、`PRESENT` 位没有置位。这一行不影响建链：随后仍然调 `SetColorSpace1`。

### 元数据没有转交与转交失败

```
wsi: present: HDR metadata for swapchain <链地址> is stored but not sent to DXGI: color row <行号> (imageFormat <取值>, imageColorSpace <取值>) is not the HDR10 row; only A2B10G10R10 with HDR10_ST2084_EXT forwards metadata (this reason <次数> times)
wsi: present: HDR metadata for swapchain <链地址> is stored but not sent to DXGI: the swapchain was built without the Win32 format table (the D3D12 queue route) (this reason <次数> times)
wsi: present: HDR metadata for swapchain <链地址> was not set: <QueryInterface(IDXGISwapChain4)|SetHDRMetaData>, result 0x<返回码>; the frame is presented without it (this reason <次数> times)
```

- 前两行：这一行不是 HDR10（含 dozen 的 D3D12 路线，建链没有查表）。
- 第三行：取不到 `IDXGISwapChain4`，或 `SetHDRMetaData` 失败。这一帧仍然呈现，之后不重试。
