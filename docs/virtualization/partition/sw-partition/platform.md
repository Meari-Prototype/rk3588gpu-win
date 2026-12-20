# 软件分区接口：dxgkrnl 的做法

本文件记录 Windows 如何选择 GPUP 与 PARAV，以及分区 DDI 的实际用途。依据是 10.0.26100.9444 ARM64 版 dxgkrnl.sys 的函数反汇编。函数名是复查入口；换系统版本后需重新核对。

## 管理器的选择条件

`DpiGetVirtualGpuType` 把类型 1 映射为 PARAV，另一类型映射为 GPUP。`ADAPTER_RENDER::GetVirtualGpuManager` 分别读取两个管理器指针。类型不是由 `VirtualizationFlags` 的 `0x400` 决定。

| 管理器 | 可用条件 | 初始化是否询问驱动 |
|---|---|---|
| GPUP | `DpiFdoInitializeGpuVirtualization` 取得完整 GPU 分区接口 | `DXGVIRTUALGPUMANAGER_GPUP::InitializeVirtualGpuManager` 调 `DdiSetGpuPartitionCount` |
| PARAV | 驱动声明 `ParavirtualizationSupported`，系统启用半虚拟化设备接口 | `DXGVIRTUALGPUMANAGER_PARAV::InitializeVirtualGpuManager` 只分配系统侧对象数组 |

`ParavirtualizationSupported` 是显存能力位。[SDK: shared/d3dkmddi.h:2255-2276] 当前驱动由 `GpuPv` 控制它（`RkgQaiDriverCaps`，`driver/qai.c`；`GpuReadStartParams`，`driver/device.c`）。

`ADAPTER_RENDER::SetGpuPartitionCount` 按需创建对应管理器。PARAV 的分区信息查询也会经 `SetGpuPartitionCount` 初始化缺省数量。两条路径分别调用 `ADAPTER_RENDER::GetGpuPartitionInfo` 的不同分支。

GPUP 与 PARAV 的设备接口独立注册。`DpiFdoInitializeGpuVirtualization` 没有以 GPUP 成功为条件注销 PARAV 的分支。完整启用 GPUP 后，`Get-VMHostPartitionableGpu` 应显示 GPUP 与原 `GPUPARAV` 两项。[推断]

### 启动失败与 PARAV 是否受影响

- `QueryInterface` 返回 `STATUS_NOT_SUPPORTED` 时，`DpiFdoInitializeGpuVirtualization` 采用无 GPUP 的可选路径。开发板实测：适配器继续启动。
- `QueryInterface` 返回成功但必需函数指针为空时，同一函数返回 `STATUS_UNSUCCESSFUL`。`DpiFdoStartAdapter` 传播失败，适配器启动失败，PARAV 也不可用。
- 接口表中的 `InterfaceReference`、`InterfaceDereference` 和十二个 DDI 指针都不能为空。不能只实现其中几个 DDI。

启动阶段还会查询类型 30 `GPUPCAPS`。该查询只在完整分区接口可用后发生。WDK 定义它只含休眠、热更新等能力位。[SDK: shared/d3dkmddi.h:2531-2554]

## 分区 DDI 的调用顺序

下表的“驱动 DDI”指 `ADAPTER_RENDER::Ddi*` 最终经接口表调用的函数。没有列出的 PARAV 同名方法不代表会进入驱动。

| 时机 | 系统调用链与驱动 DDI | 返回值与出参的用途 |
|---|---|---|
| 查询分区信息 | `DxgkDdiGetGpuPartitionInfo` → `ADAPTER_RENDER::GetGpuPartitionInfo` → `DdiGetGpuPartitionInfo`，仅 GPUP 进驱动 | 成功才采用可选数量与当前数量。当前数量不一致时，GPUP 分支继续 `SetGpuPartitionCount`；失败原样返回 |
| 设置分区数 | `DxgkDdiSetGpuPartitionCount` → `ADAPTER_RENDER::SetGpuPartitionCount` → GPUP `InitializeVirtualGpuManager` → `DdiSetGpuPartitionCount` | 失败向上返回并清理 GPUP 数组与数量。PARAV 初始化不调此 DDI，不受其失败影响 |
| 查询引擎 | 接口启动校验要求 `DxgkDdiGetGpuEngines` 非空 | 未查到实际调用者与出参消费者。已搜 `DpiFdoDispatchIoctl`、GPUP 创建与虚拟化初始化函数 |
| 查询 profile | `DxgkDdiGetVirtualGpuProfile` → `ADAPTER_RENDER::GetVirtualGpuProfile` → GPUP `DdiGetVirtualGpuProfile` | 成功才复制完整 profile 与 flags；失败原样返回。PARAV 分支直接写系统常量 |
| 创建虚拟 GPU | `DxgkDdiCreateVirtualGpu` → GPUP `CreateVirtualGpu` → `DdiCreateVirtualGpu` | 保存 LUID 与 provider CLSID；段信息用于建立并固定分配。失败进入 GPUP 清理 |
| 配置段资源 | GPUP `CreateVirtualGpu` 在 `DdiCreateVirtualGpu` 成功后调 `DdiSetVirtualGpuResources` | 输入是刚建立的段分配。失败使创建过程回滚 |
| 读取单份资源 | 创建请求完成 `DxgkDdiCreateVirtualGpu` 后调 `DxgkDdiGetVirtualGpuInfo`，GPUP 最终进 `DdiGetVirtualGpuInfo` | 成功才复制四类 Min/Max/Current。失败时调用 Destroy 回滚新建对象 |
| 挂接 VMBus | `DpiSetPartitionVmbus` 或 `DpiSetPartitionFlexIovVmbus` → `DxgkDdiSetVirtualGpuVmBus` → GPUP `DdiSetVirtualGpuVmBus` | 驱动收下虚拟 GPU 序号与通道句柄；失败向上返回。未证明两个入口必须同时经过 |
| 私有 Escape | `DxgkDdiVirtualGpuDriverEscape` 按虚拟 GPU 类型分派，GPUP 可调 `DdiVirtualGpuDriverEscape` | 私有输入输出缓冲由驱动解释。未查到上层具体触发条件 |
| 挂起与恢复 | 启动校验要求 `DxgkDdiSuspendVirtualGpu`、`DxgkDdiResumeVirtualGpu` 非空 | 未查到驱动 DDI 的实际调用点。PARAV 的 `SuspendDevices`、`ResumeDevices` 是另一条 VidMm 路径 |
| 停止与回滚 | GPUP `DestroyVirtualGpuCoreState` → `DdiDestroyVirtualGpu`；创建后查询失败也走 Destroy | 正常销毁的返回状态在 void 清理路径中被忽略；对象与段分配仍由系统释放 |

`Set-VMHostPartitionableGpu` 对应设置分区数路径。虚拟机创建 GPUP 分区时，已核顺序为 Create、段资源配置、GetInfo，随后才是 VMBus 挂接。创建、资源配置或挂接失败会导致虚拟机启动失败属[推断]；dxgkrnl 直接证明的是错误返回与 GPUP 回滚。

除“成功交出一张不完整接口表”外，已核 GPUP DDI 失败分支没有删除 PARAV 管理器或注销其设备接口。不能把 GPUP 回滚写成整个适配器失效。

## 来宾看到的设备与 provider

| 项 | GPUP | PARAV |
|---|---|---|
| PCI 身份 | `DXGK_VIRTUAL_GPU_GPUP::GetVendorAndDevice` 经 `ADAPTER_RENDER::DdiGetVendorAndDevice` 调 SR-IOV 接口 | `DXGK_VIRTUAL_GPU_PARAV::GetVendorAndDevice` 使用微软身份 |
| BAR/MMIO | `GetResourceForBar` 调 SR-IOV 接口；`GetMmioRanges` 还使用 mitigable-device 接口 | `GetResourceForBar` 清资源描述符；`GetMmioRanges` 清范围 |
| 中断 | `WriteVirtualizedInterrupt` 填虚拟 MSI-X 地址、数据与向量，再调独立 DDI | 当前来宾调用经 VMBus，不经过这套厂商虚拟功能中断路径 |
| provider CLSID | 驱动在 `DXGKARG_CREATEVIRTUALGPU.UserModeVirtualDeviceProvider` 返回 | 系统固定为 `{240acdd2-8597-4e04-84d7-fa0068da460b}` |

GPUP 的 `CreateVirtualGpu` 把 CLSID 存进虚拟 GPU 对象，复用对象时比较 CLSID 与 LUID。最终由哪个 dxgkrnl 外组件加载这个 CLSID，未查到。已搜 WDK 的字段与固定 GUID，并跟踪 GPUP 对象的保存和比较。

开发板实测：当前 PARAV 来宾出现 `PCI\VEN_1414` 的微软虚拟渲染设备，并运行用户态驱动。GPUP 暴露厂商 Vendor/Device 与 BAR，因此来宾需要匹配的厂商虚拟功能内核驱动 [推断]。现有证据没有来宾 INF 或加载记录可直接证明这一点。

因此，GPUP 完整路径需要分区表之外的 SR-IOV、BAR/MMIO 与 MSI-X 支持。纯软件模拟全部虚拟功能是否可行，未证实。本结论不依赖“宿主 GPU 必须是 PCIe 设备”这一未证条件。

## `VirtualizationFlags` 的 `0x400`

WDK 把 `0x400` 定义为主设备共享、由软件完成虚拟化。[SDK: km/dispmprt.h:3491-3500]

`DpiGetVirtualizationFlags` 经 `DpiIovGetVirtualizationFlags` 调用 `DxgkDdiGetVirtualGpuProfile`。后者再进入 `ADAPTER_RENDER::GetVirtualGpuProfile`。`DpiIovGetVirtualizationFlags` 把 profile 中的 flags 原样交给调用者。

GPUP 分支由驱动 `DdiGetVirtualGpuProfile` 填 flags，因此可以返回 `0x400`。PARAV 分支直接写 `0x900`，即 `DXGK_VIRTUALIZED_HOST_VIRTUAL_DEVICE | DXGK_VIRTUALIZED_UNIQUE_RID`。

在上述函数中未发现测试 `0x400` 的分支。它不是 PARAV 管理器的选择条件，也没有在已核 dxgkrnl 路径中把 GPUP 改成 PARAV。外部调用者取得 flags 后怎样改变设备建模，未确认。

## PARAV 的分区数与资源来源

`DXGADAPTER` 构造函数把分区数缺省值写为 32。`DXGADAPTER::ReadConfig` 在内部 caps 对应字段非零时覆盖它。该覆盖字段的最终来源未查到，因此不能断言任何系统配置都固定为 32。

`DXGVIRTUALGPUMANAGER_PARAV::InitializeVirtualGpuManager` 用该值限制请求数量。`ADAPTER_RENDER::GetGpuPartitionInfo` 的 PARAV 分支返回一个可选项与当前数量。当前驱动没有参与这些步骤。

`ADAPTER_RENDER::GetVirtualGpuProfile` 的 PARAV 分支直接填写下表。所有 Min 都为 0，Total 与 Available 相同，Max 与 Optimal 等于 Total。

| 资源 | Total / Available / Max / Optimal |
|---|---:|
| Memory | `1000000000` |
| Encode | `18446744073709551615`（`UINT64_MAX`） |
| Decode | `1000000000` |
| Compute | `1000000000` |

开发板实测：完整 `Get-VMHostPartitionableGpu` 输出也报告 `TotalVRAM` 为 `1000000000`，简化探针显示显存 `n/a`。因此 `n/a` 不是 dxgkrnl 未提供显存值，而是探针的字段映射或展示问题 [推断]。

类型 30 `GPUPCAPS` 没有分区数或资源字段，不能修改这些值。[SDK: shared/d3dkmddi.h:2536-2554] 上述 PARAV 函数未读取 `MiscCaps.VirtualGpuOnly`，也未为四类资源读取注册表。分区数的 `ReadConfig` 覆盖来源仍未确认，不能把它直接称为驱动注册表开关。

## 热更新内存保存

`DpiFdoInitializeGpuVirtualization` 只在完整 GPUP 接口可用后查询 `GPUPCAPS`。`HotDriverUpdate` 是位 1。[SDK: shared/d3dkmddi.h:2542-2544]

保存链为 `DpiSriovDetach` → `DpiKsrDoKsrSave` → `DpiKsrSaveMemoryCallback` → `DpiDxgkDdiSaveMemoryForHotUpdate`。保存回调检查 `HotDriverUpdate`，最后调用驱动的 `DxgkDdiSaveMemoryForHotUpdate`。[SDK: km/dispmprt.h:2975-2977]

恢复链为 `DpiFdoStartAdapter` → `DpiKsrRestoreAdapterDriverState` → `DpiClaimPersistedMemoryBlock` → `DpiDxgkDdiRestoreMemoryForHotUpdate`。`DpiKsrRestoreMemoryCallback` 还发出 `RestoreComplete` 通知。

`DXGVIRTUALGPUMANAGER_PARAV::SaveKsrState` 只把输出大小清零并返回成功。PARAV 不调用这对热更新内存 DDI。当前不实施的结论见[热更新内存保存](../hot-update-memory/README.md)。

## 未确认项与板上核对方法

| 项 | 当前状态 | 将来只读核对方法 |
|---|---|---|
| GPUP 出现后的列表 | 两项为[推断] | 用 `Get-VMHostPartitionableGpu` 核对项数与名称后缀 |
| 纯软件 GPUP 与来宾驱动 | 未证实 | 核对来宾 PNP 身份、BAR、MSI-X、INF 与已加载服务 |
| provider 最终消费者 | dxgkrnl 外未查到 | 在创建返回后读取 CLSID，再跟踪来宾设备提供者 |
| PARAV 数量覆盖来源 | `ReadConfig` 输入未跟完 | 只读观察内部 caps 与适配器分区数字段，不改注册表 |
| GetGpuEngines、Suspend、Resume | 未查到实际调用点 | 若将来实现 GPUP，在对应驱动入口记录一次调用与参数 |
