# INF 的安装内容与注册值

本文件按节列出普通变体 INF 装了什么，再列出它写的注册值和拒绝名单文件。只计算变体的差别见[构建变体 › 两个变体的差别](../../../kmd/lifecycle/build-variants/reference.md)。

## 普通变体的每一节

| 节 | 装了什么、写了什么 |
|---|---|
| `[Version]` | `Class = Display`、类 GUID、`CatalogFile = rk3588gpu.cat`、`PnpLockdown = 1` |
| `[DestinationDirs]` | 主文件与固件都到 `13`（驱动库） |
| `[SourceDisksNames]` | 一个源盘标识 `1` |
| `[SourceDisksFiles]` | 二十五个文件：`.sys`、固件、四个 UMD DLL、拒绝名单、ICD 十件、OpenCL 四件、MJPEG 解码 MFT 四件 |
| `[Manufacturer]` 与型号节 | `ACPI\RKCP3005` 绑到 `Gpu_Device` |
| `[Gpu_Device.NT]` | `FeatureScore = 0xD1`，一个 `CopyFiles`，两行 `AddReg`（适配器软件键、MJPEG 的两节注册），`DelReg` 只删编码 MFT 的旧注册 |
| `[Gpu_CopyFiles]` | `.sys`、`mali_csffw.bin`、四个 UMD DLL、`rk_umd_deny.txt`、ICD 十件、OpenCL 四件、MJPEG 解码 MFT 四件 |
| `[Gpu_Software_AddReg]` | 适配器软件键的两个用户态驱动值、图形接口的八个值与 OpenCL 的两个值。四个视频专利开关（`VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`、`VideoEncodeHevc`）不写：H.264 与 HEVC 受专利授权约束，装好后缺省关，由管理员自行写 `1` 打开；`tools/build.ps1` 核对包里一行都没有 |
| `[Mjpgdec_Device_AddReg]`、`[Mjpgdec_WowDevice_AddReg]` | MJPEG 解码 MFT 的变换键、类别键与两处 COM 类，节体与 `driver\rk3588gpu-mjpgdec-addreg.inf` 的同名节逐行相同 |
| `[Hmft_Device_DelReg]` | 删旧包留下的编码 MFT 注册；编码 MFT 等基础包也带 D3D12 用户态驱动后再改为注册 |
| `[Gpu_Device.NT.Services]`、`[Gpu_Service]` | 服务 `rk3588gpu`：内核驱动、按需启动、失败不升级、`Video` 组，映像在 `%13%`；`DelReg` 删旧的 `FirmwarePath` |
| `[Gpu_Service_AddReg]` | 服务键 `Parameters` 的 `LiveLog` 与十个面向用户开关的缺省值 |
| `[Gpu_Service_DelReg]` | 删 `Parameters\FirmwarePath`（旧包的缺省路径） |
| `[Strings]` | `Provider`、`Mfg`、`DiskName`、设备描述、服务描述 |

- `DriverVer` 由 `tools/build.ps1` 每次生成驱动包时改写成前一天的日期与包版本（`Stamp-Inf`）。包版本的第一段是 WDDM 版本号、第二段固定 `0`（WDDM 3.0 为 `30.0.<月日>.<时分>`），见[构建的参数与判读](../build/reference.md)。
- 带与 `DriverVer` 相同文件版本的是内核驱动的 `.sys` 与 `UserModeDriverName` 列出的转发层 DLL（`rk3588gpu_umd.dll`；给了 `-WithD3d12` 时另加 `rk3588gpu_umd12.dll`）：HLK 的 `Verify run from driver store support and file versioning` 的 `Checking file version against INF version` 行只出现这几份。`UserModeDriverNameWow` 只有在场核对（`Win32Succeeded(queryResult): Expecting to find regkey UserModeDriverNameWow`），之后没有 `Checking file version` 行；OpenCL 与 Vulkan、OpenGL 的注册值在原文里没有任何核对行（开发板实测）。各件实际的版本与收下的差异见[包内文件的版本资源](../build/design.md#为什么包内文件的版本资源等于%20DriverVer)。
- 固件与 `.sys` 都落 `13`（驱动库），两份文件同目录。驱动不靠 INF 给的绝对路径找固件：它取服务键 `ImagePath` 的目录再拼 `mali_csffw.bin`，见[固件随驱动库目录](../../hot-update/firmware-store/README.md)。
- 显示类的 IHV 驱动要写 `FeatureScore`，取值 `0xD1`：HLK 的同一项只接受 `0xD1`、`0xD0`、`0xCF`，其它取值判那一项不通过（开发板实测：`0xF6` 时报 `IsTrue(FeatureScore == 0xD1 || FeatureScore == 0xD0 || FeatureScore == 0xCF)`）。系统自带的显示驱动写 `0xF8`。
- `FeatureScore` 只在同一个设备有多个匹配的 INF 时参与排序。本驱动的两个变体共用硬件 ID `ACPI\RKCP3005`，但换变体一律显式强制换绑，不靠这个值挑，见[构建变体](../../../kmd/lifecycle/build-variants/README.md)。

## 适配器软件键的值

| 值 | 类型 | 取值 |
|---|---|---|
| `UserModeDriverName` | `REG_MULTI_SZ`（`0x00010000`），三条相同 | `%13%\rk3588gpu_umd.dll` |
| `UserModeDriverNameWow` | `REG_MULTI_SZ`，三条相同 | `%13%\rk3588gpu_umd_x86.dll` |

图形接口的八个值也在本软件键：原生进程读 `VulkanDriverName`、`OpenGLDriverName`、`OpenGLVersion`、`OpenGLFlags`，32 位（WoW64）进程读对应的 `VulkanDriverNameWow`、`OpenGLDriverNameWow`、`OpenGLVersionWow`、`OpenGLFlagsWow`。类型与取值见[图形接口注册迁移](../api-registration/README.md)。

OpenCL 的两个值同样在本软件键：`OpenCLDriverName` 与 `OpenCLDriverNameWow`，都是 `REG_MULTI_SZ`，分别指 `%13%\RusticlOpenCL.dll` 与 `%13%\RusticlOpenCL_x86.dll`。注册值的含义见[ICD 注册](../../../compute/opencl-reg/icd/README.md)。

- 写进类键 `Class\{4d36e968-…}\000N`：`AddReg` 在 DDInstall 节里，指向软件键，不是 `.HW` 子键。
- 64 位进程读不带 `Wow` 的值；32 位（WoW64）进程读 `Wow` 值，直接装 x86 映像，不经垫片（D3D 用户态驱动与 Vulkan、OpenGL、OpenCL 的件都是这个分法）。
- 不加 `NOCLOBBER`：每次安装与升级都重写，指向新包在驱动库里的目录。
- 运行时谁读、三条的含义、`%13%` 何时展开，见[转发 DLL 与多架构 › 软件键](../../../d3d-umd/loading/forwarder/reference.md#软件键)。

## 拒绝名单文件

- 文件名 `rk_umd_deny.txt`，由 `tools/build.ps1` 每次生成驱动包时生成，ASCII、CRLF。D3D 用户态驱动缺省放行所有进程，只拒绝名单里列出的进程。
- 缺省内容只有注释头，不拦任何进程。
- INF 把它与四个 DLL 一起装进 `%13%`，与 DLL 同目录。
- 条目格式、被拒进程的表现与停用方式见[拒绝名单](../../../d3d-umd/loading/allowlist/README.md)。

## 服务键的值

| 值 | 类型 | 取值 | 作用 |
|---|---|---|---|
| `LiveLog` | `REG_DWORD` 且不覆盖已有值（`0x00010003`） | `0` | 日志写盘的开关，驱动加载时读一次（[内核日志 › 注册表开关](../../../kmd/diagnostics/kernel-log/reference.md)）；INF 写 0（发行版缺省，不写日志文件，见 `driver/rk3588gpu.inf` 的 `[Gpu_Service_AddReg]` 一节），开发板要读日志时由装包脚本在设备启动之前显式写 1（`driver/log.c` 的 `GpuLogInit` 读不到旧值或类型不对时同样按 0） |
| `GpuDisplay`、`PostComp`、`HwSch`、`HwFlipQueue`、`Vrr`、`PeriodicFrame`、`GpuPv`、`GpuRtpm`、`VideoRtpm`、`DisplayRtpm` | `REG_DWORD` 且不覆盖已有值（`0x00010003`） | 与代码里的缺省相同：`GpuDisplay`、`Vrr`、`PeriodicFrame`、`GpuPv` 为 1，`VideoRtpm` 为 2，其余为 0 | 面向用户的开关随包带上缺省值，升级保留开发板上的设置；驱动在加载或设备启动时读（[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)） |
| `FirmwarePath` | `REG_SZ` | INF 不写，`DelReg` 按 INF 语义删掉旧包留下的值 | 没有这个值时驱动读服务键 `ImagePath` 目录里的固件；值是自定义路径时按覆盖用 |

- `LiveLog` 与十个面向用户的开关都在服务键 `Parameters` 下，服务安装节的 `AddReg` 指向 `[Gpu_Service_AddReg]`，那里的 `HKR` 指服务键。驱动运行时写回的值（一次性开关写回的 0、`SavedLog`）不在 `Parameters`：按系统规定 `Parameters` 只读，驱动写在自己的持久状态键（`IoOpenDriverRegistryKey` 的 `DriverRegKeyPersistentState`）。
- `FirmwarePath` 的两条规则：没有这个值时驱动读服务键 `ImagePath` 目录里的 `mali_csffw.bin`；值是别的路径时按覆盖读。取值与日志见[固件随驱动库目录](../../hot-update/firmware-store/README.md)。
- 服务安装节在装包与升级时都执行，`DelReg` 按 INF 语义删旧值。
- 限制：装过旧包的板子上这个值是否真被删掉，未在开发板上确认。留着也能工作：驱动把旧缺省路径当"没有覆盖"，仍读驱动库那份（`driver/fw.c` 的 `GpuFwLoadFromFile`）。

## 只计算变体

- 只装 `.sys` 与固件，不装 DLL 与拒绝名单。
- 服务名 `rk3588gpuc`，与普通变体的 `rk3588gpu` 分开，两个包可以同时留在驱动库。
- 适配器软件键不写任何值。
- 服务键 `Parameters` 与普通变体一样写 `LiveLog` 与十个面向用户开关的缺省值（显示专用的几个在只计算变体里不读），`DelReg` 删旧的 `FirmwarePath`。
