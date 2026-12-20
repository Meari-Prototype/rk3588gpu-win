# 构建变体的差别

本文件逐项对照两个变体：怎么编、INF 写什么、装完能用的图形接口有哪几条路、装之前要写哪个注册表值。

## 逐项差别

| 项 | 普通 WDDM 变体 | 只计算变体（MCDM） |
|---|---|---|
| MSBuild 属性 | `/p:RkgMcdm=0` | `/p:RkgMcdm=1` |
| 编译输出 | `driver\build\ARM64\Release\` | `driver\build\ARM64\Release-Mcdm\` |
| 编译定义 | 不定义 `RKG_MCDM` | `RKG_MCDM=1` |
| INF | `rk3588gpu.inf` | `rk3588gpu-mcdm.inf` |
| 目录与签名 | `rk3588gpu.cat` | `rk3588gpu-mcdm.cat` |
| 设备类 | `Display` | `ComputeAccelerator` |
| ClassGuid | `{4d36e968-e325-11ce-bfc1-08002be10318}` | `{f01a9d53-3ff6-48d2-9f97-c8a7004be10c}` |
| 硬件 ID | `ACPI\RKCP3005` | `ACPI\RKCP3005` |
| 设备描述 | `RK3588 GPU`（更早的驱动包是 `RK3588 Mali-G610 GPU`，再早带 ` (WDDM render-only)`） | `RK3588 GPU Compute Accelerator (MCDM)` |
| 服务名 | `rk3588gpu` | `rk3588gpuc` |
| `FeatureScore` | `0xD1` | 不写 |
| 装的文件 | `.sys`、四个 UMD、拒绝名单、固件、Vulkan 与 OpenCL 各件 | `.sys`、固件 |
| `UserModeDriverName` | 三条同值，指向 `%13%` 里的 UMD | 不写 |
| 三个变体桩 | 挂 `SubmitCommand`、`ControlInterrupt`、`Present` | 不挂，由系统自填 |
| 包目录 | `out\<时间>\wddm\` | `out\<时间>\mcdm\` |

- 相同的项：`StartType = 3`、`ErrorControl = 0`、`LoadOrderGroup = Video`、`ServiceBinary = %13%\rk3588gpu.sys`、固件与 `.sys` 同装进驱动库 `%13%`、服务键 `Parameters` 只剩 `LiveLog`（`FirmwarePath` 由 `DelReg` 删掉，缺席是正常）。
- 显示 DDI 的 27 项（24 个无条件项，缺省加 `SetTimingsFromVidPn` 与两个连接变化 DDI；`SetTimings` 写 0 时这三项都不挂，共 24 项）与变体无关，只由显示开关决定挂不挂。
- INF 里没有 `MinDxgKrnlVersion`。它不是 INF 指令，写了也没用。

## INF 的关键设置

| 设置 | 取值 | 作用 |
|---|---|---|
| `Class` | `Display` 或 `ComputeAccelerator` | 决定类安装器、缺省枚举与开机设备判定 |
| `FeatureScore` | `0xD1` | 显示类的驱动分数。HLK 的 `Verify run from driver store support and file versioning` 只接受 `0xD1`、`0xD0`、`0xCF`；系统自带驱动的取值是 `0xF8` |
| `PnpLockdown` | `1` | 允许驱动把文件装在 DriverStore 并在那里运行 |
| `DefaultDestDir` | `13` | 主文件与固件都装进 DriverStore，固件与 `.sys` 同目录 |
| `Gpu_CopyFiles` | `.sys`、`mali_csffw.bin`、UMD 与 ICD 各件 | 固件不再单独写 `Gpu_Firmware_CopyFiles = 12`，随 `DefaultDestDir` 进 `%13%` |
| `StartType` | `3` | `SERVICE_DEMAND_START`，WDDM 驱动按需启动 |
| `ErrorControl` | `0` | `SERVICE_ERROR_IGNORE`，只渲染适配器失败不升级成启动失败 |
| `UserModeDriverName` | `REG_MULTI_SZ`，三条同值，`%13%\rk3588gpu_umd.dll` | 系统在 `AddAdapter` 时读它，读不到就返回 `0xC0000034` |
| `UserModeDriverNameWow` | `REG_MULTI_SZ`，三条同值，`%13%\rk3588gpu_umd_x86.dll` | 32 位进程读这一项，直接装 x86 镜像 |
| `AddReg` 的 `NOCLOBBER` | 不加 | 每次安装与升级都重写这两个值，指到新包 |
| `Parameters\LiveLog` | `REG_DWORD`，缺省 `0`，保留已有值 | 日志写盘开关；开发板要读日志时安装脚本写 1 |
| `DelReg` 的 `Parameters\FirmwarePath` | 删除旧包留下的值 | 固件改放驱动库目录后不再写这个值；驱动按服务键 `ImagePath` 同目录找固件 |

- 两个 INF 的 `Class` 不同，服务名也不同，两个变体可以同时留在 DriverStore 里，但同一个设备只有一个在运行。

## 装完能用的图形接口

| 路径 | 普通 WDDM 变体 | 只计算变体 |
|---|---|---|
| D3D 用户态驱动 | INF 装四个 UMD 并注册 | 不装、不注册 |
| Vulkan | INF 装 Vulkan ICD 的 DLL 与 JSON，并注册 `VulkanDriverName` | 不装、不注册 |
| 缺省适配器枚举 | 在 `D3DKMTEnumAdapters2` 的缺省结果里 | 不在。用户态要用带 `IncludeComputeOnly` 的枚举 |
| 呈现路径 | 驱动自己挂 `Present`、`SubmitCommand`、`ControlInterrupt` | 系统填默认桩，一律返回不支持 |

- Vulkan 的注册路径见[图形接口注册迁移](../../../install/package/api-registration/README.md)。
- `Present` 在普通变体上返回什么码，见[内核侧呈现](../../../display/present/README.md)。

## 安装前要写的注册表值

| 值 | 何时写 | 谁写 |
|---|---|---|
| `HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\DisableAutoAcpiPostDeivce` = `REG_DWORD 1` | 装普通变体之前 | `tools/install-gpu.ps1 -Variant wddm` |

- 值名照系统的拼写，是 `Deivce`。缺这个值时系统把 ACPI 总线上的非只计算设备选成开机设备，只渲染适配器随即失败，见[POST 设备必须有显示内核对象](../../../external/dxgkrnl/adapter-startup.md#POST%20设备必须有显示内核对象)。
- 写不进时安装脚本直接失败退出，一个文件都不装。
- 只计算变体、显示骨架包、KMDF 包与卸载都不修改这个值。卸载也不删它。
- 值只在 `AddDevice` 时读一次。写完重启设备即可，不必重启系统。

## 装包与换包

| 步骤 | 做法 |
|---|---|
| 装普通变体 | `install-gpu.ps1 -Variant wddm` |
| 装只计算变体 | `install-gpu.ps1 -Variant mcdm` |
| 换变体 | 两个 INF 硬件 ID 相同，必须显式强制换绑 |
| 常驻安装 | `install-resident.ps1` 只装普通变体 |
| 回归 | `run-stage2-t4b.ps1 -Variant wddm` 或 `-Variant mcdm`，缺省 `mcdm` |
