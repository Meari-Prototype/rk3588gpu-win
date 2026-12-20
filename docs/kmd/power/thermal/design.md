# 温控降频的设计

本文件写温度上限档与 Windows 上限档的归属、更新流程、并发规则、日志与设计选择。规则的效果见 [README.md](README.md)，寄存器与开发板事实见 [platform.md](platform.md)。

## 温度上限档

- 一个字段：`GPU_DEVICE.ThermalCapMhz`，单位 MHz，取值是档位表（`driver/gpuclk.h` 的 `GpuClkTable`）里的一档。
- 初值是注册表的上限档 `GpuClockLimitMhz`，等于没有温控限制。只由选档线程写。
- `GPU_DEVICE.ThermalForced` 记固定档的当前档是否是温控降下来的：为 1 时温度上限档回升就逐档升回恢复终点，回到后清零；为 0 时固定档不动，工具经 0xE06 设定的档保持。恢复终点是诊断接口 0xE06 设定的档（`GPU_DEVICE.GpuClockToolMhz`，按上限档、按档位表向下取档），没有设定时是上限档。
- 温度上限档与 Windows 上限档取较低者，作为两个选档函数的温控入参。固定档模式（`GpuDvfs` 为 0）在合成上限低于有效上限档、并且当前档高于合成上限时换到合成上限并置强制标志，恢复后清除强制标志；稳定功耗状态同样受合成上限限制。
- 合成上限是上限，不是目标。固定档的当前档不高于合成上限、又没有强制标志时（工具经 0xE06 设定了较低的档），选档线程不换档：过热时不把频率往上换到合成上限，温度回落后也不往上换。
- 强制标志置位之后不区分当前档原先是不是工具设定的：标志置位期间随合成上限逐档升降，合成上限回到恢复终点以上时回到恢复终点并清标志。恢复终点是工具设定的那一档，温控降档不会把它换成上限档；没有设定工具档时恢复终点就是上限档，与加入工具档参数之前逐项相同。
- 温度上限档不直接调频：换档仍全部经 `GpuClockSetRuntime`，锁、状态闸门、拒绝原因与 `D` 级换档日志只有这一处。
- 映射失败或启动核对不通过时保持初值，GPU 通道不增加温度限制；Windows 的降频请求仍然生效。

## Windows 上限档

### 字段与换算

- `GPU_DEVICE.ThermalOsPercent` 保存 Windows 性能百分比，范围 0～100。AddDevice 初始化为 100，随后只有 `PassiveCooling` 原子写入，选档线程原子读取。
- `ThermalOsCapMhz` 保存前一轮计算的 Windows 上限档，单位 MHz。起线程时按有效上限档初始化，随后只有选档线程读写。
- `ThermalOsLastPercent` 保存选档线程前一轮处理的百分比，用于变化日志；AddDevice 初始化为 100。
- `ThermalOsActiveCalls`、`ThermalOsClamped` 分别记录主动散热调用与越界百分比次数。`ThermalQiVersion`、`ThermalQiBuffer` 分别记录版本不符与缓冲不足次数。交出函数与回调以原子操作递增，第一次写一行 `W`。
- 上下文为空时没有适配器可存计数。交出函数、被动回调与主动回调分别使用文件内计数，同一原因首次写 `W`。

`GpuThermalOsPercent` 把大于 100 的值夹到 100。`GpuThermalOsCap` 先把有效上限取成档位表中的一档，再计算“该档 × 百分比 ÷ 100”，最后向下取档。最低为 198 MHz，上限不超过 750 MHz，乘法不超过 75000。

有效上限是选档线程当时使用的上限。注册表上限为 750 MHz 且 CPLL 核对失败时，有效上限为 594 MHz。百分比为 99、上限为 594 MHz 时，Windows 上限档为 396 MHz。代价：五档频率不能连续表示每个百分比，0% 同样只能降到 198 MHz。

选档线程每 50 ms 计算一次 Windows 上限档，并与 `ThermalCapMhz` 取较低者。结果作为 `GpuDvfsPick` 与 `GpuDvfsFixedPick` 的温控上限入参；两条选档规则不变。固定档下 Windows 限制同样置 `ThermalForced`，两个限制都恢复到上限档后清标志。

### 接口与生命周期

`GpuThermalProvideInterface` 按以下顺序核对请求：

1. 适配器上下文为空，返回 `STATUS_NOT_SUPPORTED`。
2. 版本不是 `THERMAL_COOLING_INTERFACE_VERSION`，返回 `STATUS_NOT_SUPPORTED`。
3. 缓冲为空或大小小于接口结构，返回 `STATUS_BUFFER_TOO_SMALL`。
4. 清零接口结构后填写 `Size`、`Version`、适配器 `Context`、空操作的引用与解除引用、被动散热标志及两个回调，返回 `STATUS_SUCCESS`。

接口大小由编译期断言固定为 56 字节，与开发板实测查询一致。结构与标志取自 WDK。[SDK: poclass.h:598-660]

- 接口从 AddDevice 后即可交出，不依赖 StartDevice、硬件映射或选档线程。[参考: ../ext-src/windows-driver-docs/windows-driver-docs-pr/kernel/thermal-management-implementation.md:33]
- `PassiveCooling` 不访问硬件、不等待、不使用分页内存，只夹取与原子记录请求；非法百分比和空上下文各在首次写 `W`。`ActiveCooling` 不控制散热硬件，首次请求写 `W`，之后仅计数。
- 线程重建不清 `ThermalOsPercent`。D3 暂停或停止设备期间收到的百分比保留，线程恢复后的第一轮参与选档。
- `ThermalOsCapMhz` 在每次起线程时按有效上限初始化。D3 期间整个选档循环跳过，Windows 上限档与硬件都不更新。
- 百分比为 100 时，合成上限可能因有效硬件上限而低于 `ThermalCapMhz`。原有选档函数本就夹取有效上限，因此选档结果与强制标志保持原行为。

## 读取温度

- `GpuThermalProbe`（`driver/hw.c`）在 StartDevice 末尾按固定地址映射 TSADC，读取 `AUTO_CON` 与 `AUTO_SRC_CON`，两项都成立时置 `ThermalReady`。任一项不成立或映射失败时写一行 `W`、解除映射，选档线程不读温度。
- 映射使用 `PAGE_READONLY`，驱动的任何写入都会在第一次写时失败，不会改动固件与温度传感器驱动设置的采样参数。
- `GpuThermalReadCode` 读 `DATA(5)` 的低 9 位。`GpuThermalCodeValid` 判 215～395；`GpuThermalCodeToDeciC` 按 `platform.md` 的四点表在区间内线性插值，整数截断，与 Linux 的换算相同。
- 换算结果是 0.1 °C 的整数，存进 `GPU_DEVICE.ThermalTempDeciC`；`qai.c` 只读这个字段。

## 每 50 ms 与每 1 s

选档线程的每轮循环（周期 50 ms）依次做：

0. 到了重读时刻（起线程后立即一次，此后 1 s 一次）时调 `GpuThermalSwitchesRefresh`：重读 `Parameters\GpuThermalTripC` 与 `GpuDvfs`（`driver/device.c`），值变了写一行 `I`，没变不写；读到的门限在本次循环的温度上限档里就生效，`GpuDvfs` 在本次循环的选档里就生效。参数键整个打不开时保持当前值。
1. 读一次码值并换算。无效读数把 `ThermalTempDeciC` 置 0，`InterlockedIncrement` 记一次，第一次写一行 `W`，此后每 1000 次写一行 `D`。
2. 到了 `ThermalDue` 的时刻（起线程后 50 ms 第一次，此后 1 s 一次）且这次读有效时，用 `GpuThermalStep` 算新档；档位变化时写一行 `I`，更新 `ThermalCapMhz`。无效读数的那一次只推进到期时刻，不调档。
3. 按当时有效上限与 Windows 百分比计算 Windows 上限档，与 `ThermalCapMhz` 取较低者。按负载模式使用 `GpuDvfsPick`，固定档使用 `GpuDvfsFixedPick`，换档经 `GpuClockSetRuntime`。

- 到期时刻按 `GpuNow100ns` 计算，不累计循环次数：换档耗时较长时不会把 1 s 的周期越拖越长。
- 回差固定 2 °C：降频温度减 2 °C 是升档的下沿。降档没有回差，到温度就降一档，避免在阈值附近来回跳。
- 温度上限档的最低档是 198 MHz，最高是注册表的上限档。
- D3 与关机把 `DvfsPauseEvent` 置位，线程整段跳过读温度与调档；恢复后到期即调整一次。

## 并发

- `ThermalTempDeciC` 与 `ThermalCapMhz` 只有选档线程写，`qai.c` 只读。32 位对齐的读写在 ARM64 上是原子的，两次读之间不要求一致：性能数据每次查询独立取值。
- `ThermalInvalid` 只在选档线程里用 `InterlockedIncrement` 递增。
- 换档与上电、下电、复位、D3 的互斥沿用按负载选档的原有做法：选档线程经 `GpuClockSetRuntime` 换档，该函数取 `CtlLock` 等待 0 并核对 `HwState`；TDR 复位期间线程不换档。
- StopDevice 与 RemoveDevice 先停掉选档线程，再由 `GpuUnmapAll` 解除 TSADC 映射，因此线程不会读已经解除的映射。
- `ThermalOsPercent` 使用 `InterlockedExchange` 写、`InterlockedCompareExchange` 读；Windows 回调与线程不共享锁。前一轮档位与百分比只有选档线程使用。

## 降频日志

- 降档与恢复各一行 `I`：`thermal: GPU 85.3 C, trip 85 C: thermal cap 594 -> 396 MHz (step down)`。温度是一位小数的摄氏度，旧档与新档是 MHz。
- 启动时两行 `I`：`start device: thermal trip 85 C (GpuThermalTripC; throttling starts at this temperature, recovery 2 C below)`，以及 `thermal: TSADC 0xfec00000 ready (AUTO_CON … bit0 = 1, AUTO_SRC_CON … bit5 = 1): reading DATA(5) at …`。核对不通过或映射失败时，第二行换成一行 `W`，内容是寄存器地址、两个寄存器的值、两位的值与结论。
- 码值越界：第一次一行 `W`，内容是通道、码值、有效范围与当前温度上限档；此后每 1000 次一行 `D`，内容是累计次数与最后一次码值。
- 注册表值超出 50～85：启动时一行 `W`，内容是原值与实际取值。
- Windows 上限档变化：`I thermal: Windows passive cooling 67%: cap 594 -> 396 MHz (upper 594 MHz)`，内容为百分比、旧档、新档与有效上限。恢复到 100% 同样记录上限档恢复。
- 百分比变化但 Windows 上限档不变：`D thermal: Windows passive cooling 67% -> 99%: cap 396 MHz (upper 594 MHz)`。
- 百分比前后均为 100 时，仅由有效硬件上限变化引起的档位更新不写 Windows 温控 `I` 或 `D`。
- `PassiveCooling` 越界百分比：首次 `W thermal: PassiveCooling adapter <上下文> percent <原值> outside 0..100: clamped to 100`；空上下文另写首次 `W`，包含百分比与忽略结论。
- `ActiveCooling`：首次 `W thermal: ActiveCooling adapter <上下文> Engaged <取值>: not an active cooling device, request ignored`。
- 接口失败：上下文为空、版本不符、缓冲不足分别在首次写 `W`，包含适配器、请求版本与大小、支持版本与大小及返回状态；后两种还包含缓冲地址。缓冲不足不经通用日志包装重复写 `W`。
- 接口成功由 `ddi: QueryInterface {ecbe47a8-c498-4bb9-bd70-e867e0940d22} (thermal cooling) version 1 size 56 uid 0xffffffff -> 0x00000000` 记录。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 温度上限档作为选档的夹取 | 换档步骤、锁与日志只有 `GpuClockSetRuntime` 一处，按负载调频、固定档与稳定功耗共用 | 温控直接写 CRU 换档 | 设计文档"选档"第 5 条 |
| 固定档的恢复终点取工具经 0xE06 设定的档 | 温控是临时限制：降档与恢复都不应把诊断工具设定的档换掉；没有设定时恢复终点是上限档，行为与加入这一参数之前相同 | 恢复终点一律取上限档 | 本文件"温度上限档" |
| 每 1 s 调整一档 | 8 核满载、风扇不转时封装温度每秒上升约 0.2 °C，每秒一档跟得上；一次降到最低会让升降档反复 | 每 50 ms 按温度直接选档 | 开发板实测 |
| 降档温度与 2 °C 回差 | 与 Linux 主线的 GPU 温控区相同，便于对照厂商与主线的参数 | 厂商内核对封装中心通道降温 | `platform.md` 的"厂商与主线的温控参数" |
| 只读 TSADC，不写任何寄存器 | 固件已启动 7 个通道的自动采样，温度传感器驱动与固件的 `_TMP` 也只读；写寄存器会与它们冲突 | 驱动自己启动采样 | `platform.md` 的"固件对 TSADC 的设置" |
| 只读映射 `PAGE_READONLY` | 写入在第一条指令上失败，不可能悄悄改掉采样参数 | 可写映射加注释约束 | 同 PMU、CRU 之外的只读区域做法 |
| 无效读数不调整上限档 | 一次偶发的越界读数不应引起降频或恢复；计数与首行 `W` 足以在日志里发现 | 按上下限夹取后继续调整 | `README.md` 的"温度来源" |
| Windows 性能百分比按频率比例向下取档 | 系统传入连续的性能限制，映射到本设备的频率档；最低档为 198 MHz | 把百分比换成冷却状态序号 | [参考: ../ext-src/ms-learn/thermal-design-guide.html:1316-1317] |
| Windows 上限档与温度上限档取较低者 | 封装温度与 GPU 通道温度均可限制选档，两条选档规则共用结果 | 让一个温度来源覆盖另一个限制 | 本文件"Windows 上限档" |
| 百分比由适配器保存，线程重建不清零 | 回调可早于 StartDevice，限制须跨 D3 与停止设备保留 | 在线程启动时恢复 100% | [参考: ../ext-src/windows-driver-docs/windows-driver-docs-pr/kernel/thermal-management-implementation.md:33、:52] |
