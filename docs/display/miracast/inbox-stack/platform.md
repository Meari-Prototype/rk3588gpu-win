# 系统 Miracast 栈的接入的外部规则

本文件写 Windows 自带 Miracast 栈对显卡一侧的规则，每条标出处（对照微软 Learn 投屏指南、HLK 测试页与 Windows 驱动文档）。

## 系统栈与厂商栈

- Windows 10（WDDM 2.0）起，系统自带 Miracast 栈，适用于任何 GPU；驱动开发者不应再实现自己的 Miracast 栈；微软可能在以后的版本中删除对厂商栈的支持 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/wireless-displays--miracast-]`。同一段话也写在 Windows 8.1 的 Miracast 说明开头 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/supporting-miracast-in-windows-8-1]`。
- 厂商栈的内核接口是 `DXGK_MIRACAST_DISPLAY_INTERFACE`：`DxgkDdiMiracastQueryCaps`、`DxgkDdiMiracastCreateContext`、`DxgkDdiMiracastIoControl`、`DxgkDdiMiracastDestroyContext`，经 `DxgkDdiQueryInterface` 交给系统 `[SDK: km/dispmprt.h:970-1098]`；用户态是独立的 Miracast 驱动 DLL（`netdispumdddi.h`）。本驱动不提供这些接口。
- 系统栈的组成：系统提供连接界面（Win+K、"投放"）、针对 Miracast 调整过的 RTSP 栈、用户输入回传、受保护内容（有 HDCP 密钥时）、PIN 配对、持久配置 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-understanding]`。

## 显卡一侧的判定

- 微软给整机厂商的显卡要求 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-pc-manufacturers]`：

  | 项目 | 要求 |
  |---|---|
  | 显卡驱动类型 | WDDM 2.0 或更高：必需 |
  | 硬件加速的 AVC（H.264）编码 | 必需 |
  | 硬件加速的 HEVC（H.265）编码 | 推荐 |
  | HDCP 2.x 发送密钥 | 推荐（投放主要视频服务的受保护内容时需要） |
  | 音频 | 必须支持 LPCM |

- 本驱动的接口版本：编译级别 2.7 至 3.2，`WDDMVersion` 按级别取值，见[适配器能力的外部规则](../../../kmd/lifecycle/adapter-caps/platform.md)。各级别都满足"WDDM 2.0 或更高"。
- 读出判定的方法：
  - `netsh wlan show drivers` 输出 `Wireless Display Supported: Yes (Graphics Driver: Yes, Wi-Fi Driver: Yes)` 一行 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-validation-misc]`。没有无线网卡时整个命令只输出 `There is no wireless interface on the system.`（开发板实测）。
  - `D3DKMTQueryAdapterInfo` 的查询类型 `KMTQAITYPE_QUERY_MIRACAST_DRIVER_TYPE`（33）返回 `D3DKMT_QUERY_MIRACAST_DRIVER_TYPE`，取值 `D3DKMT_MIRACAST_DRIVER_NOT_SUPPORTED`（0）、`D3DKMT_MIRACAST_DRIVER_IHV`（1）、`D3DKMT_MIRACAST_DRIVER_MS`（2）`[SDK: shared/d3dkmthk.h:2149-2159]` `[SDK: shared/d3dkmthk.h:2396]`。同组还有 `KMTQAITYPE_MIRACASTCOMPANIONDRIVERNAME`（29，Miracast 配套驱动名）`[SDK: shared/d3dkmthk.h:2392]`。
  - 两处读数是同一个内核函数的结果，见下一小节：`netsh` 的 `Graphics Driver` 与类型 33 在开发板上同时改变（开发板实测，见"开发板读数"）。

### 系统组件里的判定条件

下列条件来自 dxgkrnl 10.0.26100.9444 ARM64 的反汇编，函数名只对这一版本有效（系统的处理见 [dxgkrnl 的虚拟模式与合成后参数](../../../external/dxgkrnl/virtual-mode.md)）：

1. `netsh` 的"支持无线显示"一行与 `D3DKMTQueryAdapterInfo` 类型 33 经过同一条链：`gdi32.dll` 的 `D3DKMTNetDispQueryMiracastDisplayDeviceSupport`（转发到 API set `ext-ms-win-dx-d3dkmt-dxcore-l1-1-5` 的第 94 号），`win32u.dll` 的 `NtGdiDdDDINetDispQueryMiracastDisplayDeviceSupport`（`svc #0x1211`），`dxgkrnl!DxgkNetDispQueryMiracastDisplayDeviceSupport`，`dxgkrnl!DxgkMiracastQueryMiracastSupportInternal`。
2. 类型 33 的分支在 `DxgkQueryAdapterInfoImpl` 里直接调 `DxgkMiracastQueryMiracastSupportInternal`，不经过 `DxgkMiracastQueryMiracastSupportNoLock`（后者只有适配器遥测调用）。
3. `DxgkMiracastQueryMiracastSupportInternal` 先调 `DpiMiracastGetForcedMode` 取强制模式，再对会话的渲染适配器（`DpiMiracastFindRenderAdapterForSession`）或显示适配器的厂商栈（`DpiMiracastFindDisplayAdapterFdoIhv`）调 `DpiMiracastQueryMiracastSupportForFDO`，后者读适配器对象与虚拟拓扑标志。

| # | 条件 | 读的字段或注册表 | 本板取值 | 满足 |
|---|---|---|---|---|
| 1 | 没有强制关闭 | `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 的 DWORD `MiracastForceDisable`：1 = 直接返回不支持，其余取值 = 不关闭 | 不存在 | 是 |
| 2 | 驱动是 WDDM 2.0 及以上 | 适配器对象里的驱动版本（`D3DKMT_DRIVERVERSION`），与 2000 比较 | 3000（WDDM 3.0） | 是 |
| 3 | 虚拟拓扑可用 | 适配器显示信息里的虚拟拓扑标志：来自驱动在类型 16 应答里报的 `VirtualModeSupport`，注册表 `ForceEnableDWMClone` 存在时以它为准 | 0：本驱动缺省不报 `VirtualModeSupport` | 否 |
| 4 | 第 1～3 字节不参与否决 | 内容保护用户态驱动名与适配器上的另外四个字段 | — | 只写进另外两项输出，不改第 0 字节 |

- 第 3 条是唯一不满足的一条。`DpiMiracastQueryMiracastSupportForFDO` 的输出第 0 字节只由虚拟拓扑标志决定；它为 0 且强制模式为缺省时，`DxgkMiracastQueryMiracastSupportInternal` 返回 `0xC00000BB`（`STATUS_NOT_SUPPORTED`），类型 33 据此写 0，`netsh` 写 `Graphics Driver: No`。
- 结果按全系统给出，不按被查询的适配器：类型 33 的处理函数只交出输出缓冲区，函数自己找会话的渲染适配器与显示适配器，因此全部适配器得到同一个回答（开发板实测：三个适配器同时从不支持改为微软栈）。
- `D3DKMT_MIRACAST_DRIVER_IHV`（1）只在查询输出的第 2 字节非 0 时给出：适配器上负责厂商栈的两个字段，一个有效（不等于 `0xFFFFFFFF`）且另一个非 0。内容保护用户态驱动名与适配器的另一字段只影响输出的第 1 字节，不参与这一判定（第 1～3 字节由 `DpiMiracastQueryMiracastSupportForFDO` 写，`DxgkMiracastQueryMiracastSupportInternal` 只读第 2 字节，非 0 时按 1 返回）。其余情况给出微软栈（2）。本驱动不提供厂商栈接口，因此不会出现 1。
- 强制模式的另一个值：`HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` 的 DWORD `MiracastUseIhvDriver`，1 = 只找厂商栈，0 = 一律给出微软栈，缺省（2）= 按上面第 3 条判定。
- 这条链不读视频编码组件，也不读设备描述。开发板实测：带硬件编码组件的包与不带它的包上判定都是 `No`；把开关 `PostComp` 置 1、判定变为 `Yes` 时，系统里仍只有软件编码组件。因此整机厂商清单里的"硬件 H.264 编码必需"是整机的要求，不是这条判定的条件；硬件编码组件影响的是会话建立之后的编码（见"编码"一节）。
- 判定条件在驱动一侧只有第 3 条：本驱动在类型 16 应答里报 `VirtualModeSupport` 即满足。报它的代价见[合成后缩放的设计](../../mpo/post-composition/design.md#设计选择)：复制方式、缺省缩放、模式列表与光标坐标随之改变，因此本驱动把它放在开关 `PostComp` 之后，缺省 0。
- 未查到：谁把类型 33 的结果（或同一函数经 `D3DKMTNetDispQueryMiracastDisplayDeviceSupport` 的结果）翻成 `netsh` 的 `Graphics Driver: Yes/No`。两处读数在开发板上逐次一致，`wlancfg.dll` 按同一个内核结果转写的可能性最大 `[推断]`，未查它的反汇编。

## 编码

- Media Foundation 的 H.264 编码：存在经过认证的硬件编码器时，Media Foundation 的场景一般用它代替系统自带的编码器；认证要求编码器支持一组 `ICodecAPI` 属性（码率控制、质量、GOP、强制关键帧等）`[网页: https://learn.microsoft.com/en-us/windows/win32/medfound/h-264-video-encoder]`。
- 系统自带的软件编码器只接受 `MFVideoFormat_I420`、`MFVideoFormat_NV12`、`MFVideoFormat_YUY2` 输入，输出 `MFVideoFormat_H264`（同一网页）。
- HLK 对硬件编码组件有 Miracast 专项测试（例如"H264 Miracast Encode Test #1306"，帧内刷新模式），属于 `Device.Streaming.HMFT.H264.Encoding`，平台含 Windows 10 ARM64 `[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/e8b308e3-c45b-4c56-a23e-98fbacd73c9d]`。这说明系统栈经 H.264 编码组件编码 [推断]；硬件编码组件的要求归[硬件编码](../../../video/encode/README.md)。
- 没有硬件编码器时系统栈的行为：未查到。搜索过上述网页、投屏指南各页、`windows-driver-docs` 的 `display/`，搜索词"software encod""fallback""hardware accelerated"。
- Media Foundation 视频编码组件的注册位置：类别 `MFT_CATEGORY_VIDEO_ENCODER`，GUID `{f79eac7d-e545-4387-bdee-d647d7bde42a}` `[SDK: um/mfapi.h:1801-1803]`。开发板上读该类别下注册的组件，可知系统能选到哪些编码器。

## HLK 的无线显示测试

- `Device.Graphics.WDDM13.DisplayRender.WirelessDisplay.BasicWirelessDisplay` 下的测试（显示器到达与离开、EDID、模式切换、拓扑、协议延迟、画面质量）安装一个软件设备模拟接收端，测的是显卡驱动在 Miracast 会话中的行为；平台只有 Windows 10 的 x86 与 x64，发行版到 1903 `[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/2a99f7a8-f7e5-4bb9-9028-c4223491df91]` `[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/da3935d3-6c3a-4e68-9fee-692e72effe33]`。
- 它们针对实现厂商栈的驱动，不适用于本驱动（ARM64、Windows 11、系统栈）[推断]。

## 经现有网络投屏

- Windows 10 1703 起支持；发现仍用 Wi-Fi Direct，码流经 RTSP 走现有网络；接收端在每个信标与探测响应里带 MS-MICE 的厂商扩展属性，注册 mDNS 记录 `_display._tcp.local`，监听 TCP 7250 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-implementing-over-existing-network]`。
- 系统只在连接可信（以太网或安全的 Wi-Fi）时经现有网络投屏，接收端支持时自动选用；对电脑的无线驱动与硬件没有额外要求 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-understanding]`。
- 判断一次会话走了哪条路径：会话中任务管理器"性能"页的 Wi-Fi 一栏出现带 `Direct` 的 SSID 时是 Wi-Fi Direct，否则是现有网络 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-validation-projection-over-existing-network]`。

## 未确认项与确认方法

| 未确认 | 确认方法（开发板，只读） |
|---|---|
| `DpiMiracastQueryMiracastSupportForFDO` 输出第 1～3 字节的确切含义 | 反汇编该函数与写这三个字节的适配器字段；已读到条件（见"显卡一侧的判定"第 4 行），含义未确认 |
| 注册表值 `PlatformSupportMiracast` 的读取者 | 它在 dxgkrnl 初始化时读进全局结构，判定链的四个函数都不读它；读取者未查到，可查 `wlansvc.dll` 与 `WiFiDisplay.dll` 的导入与字符串 |
| `netsh` 的 `Graphics Driver` 由哪个用户态组件写出 | 已确认与类型 33 同源同值；写出者未查（`wlancfg.dll` 最可能）`[推断]` |
| 没有硬件编码器时能否投屏 | 第一次投屏会话（[design.md](design.md#取帧与编码)的三种结果） |
| 投屏显示器挂在哪个适配器上 | 会话中运行 `tools/board/display-topo.ps1` 与 `kmtprobe enum`，看新增的显示目标 |
| 分辨率与帧率 | 接收端显示的分辨率；会话中的系统事件日志（日志名由 `mira-state.ps1` 列出） |
| 板上有线网络是否算可信 | 投屏会话走的路径 |

## 开发板读数

开发板实测（Windows 运行中，Wi-Fi 驱动在 WiFiCx 模式、未连接，GPU 内核驱动显示两个 HDMI 口）：

- `netsh wlan show drivers`：`Wireless Display Supported: No (Graphics Driver: No, Wi-Fi Driver: Yes)`。系统判 Wi-Fi 一侧支持、显卡一侧不支持。
- `netsh wlan show wirelesscapabilities`：`Miracast Sink : Supported`；`Wi-Fi Direct Device`、`GO`、`Client` 都是 `Supported`；`P2P Device Discovery : Not Supported`、`Action Frame : Not Supported`。
- 视频编码组件：注册表 `HKLM\SOFTWARE\Classes\MediaFoundation\Transforms\Categories\f79eac7d-e545-4387-bdee-d647d7bde42a`（键名不带花括号）下有 5 个子键，按 CLSID 都是系统自带的软件编码器，其中 `6ca50344-051a-4ded-9779-a43305165e35` 是 Microsoft H.264 Encoder MFT；没有硬件编码器。`HKLM\SOFTWARE\Microsoft\Windows Media Foundation\HardwareMFT` 不存在。
- 有线网络 `Get-NetConnectionProfile`：类别 `Public`，`IPv4Connectivity` 为 `Internet`。
- `kmtprobe miracast`：三个适配器（GPU、内置虚拟显示器的宿主适配器、Microsoft Basic Render Driver）都是 `type=NOT_SUPPORTED`。
- 注册表 `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers`：没有 `MiracastForceDisable` 与 `MiracastUseIhvDriver`；`PlatformSupportMiracast` 为 1。
- 判定随虚拟模式开关改变，这是第 3 条条件的直接证据：

  | 开关 `PostComp` | 驱动日志的类型 16 应答 | `netsh` 的显卡一项 | `kmtprobe miracast` 的三个适配器 |
  |---|---|---|---|
  | 缺省（0） | `VirtualModeSupport 0 in the display driver caps extension` | `Graphics Driver: No` | 都是 `type=NOT_SUPPORTED` |
  | 1 | `VirtualModeSupport 1 in the display driver caps extension` | `Graphics Driver: Yes` | 都是 `type=MS` |

  同一轮里注册的硬件编码组件没有变化，因此判定与硬件编码组件无关。删去开关、重启 GPU 设备后驱动日志回到 `PostComp 0 (default)`，判定回到 `No`。
- 带硬件编码组件的包与不带它的包上判定都是 `No`（读数见 [testing.md](testing.md) 的验证记录）；更早的包上三个适配器也都是 `type=NOT_SUPPORTED`。
- 结论：显卡一侧判"不支持"的原因是第 3 条条件（虚拟拓扑不可用），不是硬件编码组件，也不是驱动版本。
- DXGI 的适配器描述：本驱动适配器（LUID `0xB475`）与内置虚拟显示器的宿主适配器（LUID `0x14FB6`，内核侧描述是 `RK3588 Virtual Monitor`）都报 `RK3588 Mali-G610 GPU (WDDM render-only)`：DXGI 对间接显示适配器取它所关联的渲染适配器的描述 `[推断]`。`render-only` 是当时 INF 里的设备描述，驱动实际以显示形态启动（驱动日志 `loaded (WDDM 3.0 interface 0xf003 display, ABI 5)`）；描述不参与 Miracast 判定。INF 现行的设备描述是 `RK3588 Mali-G610 GPU`（`driver/rk3588gpu.inf` 的 `Gpu.DeviceDesc`），按描述认适配器的测试与探针都只看其中的 `RK3588`。

