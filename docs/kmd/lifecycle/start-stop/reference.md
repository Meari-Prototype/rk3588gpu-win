# StartFailAt 与日志行

- 文档号：`KMD-LC-START`。

本文件写本模块注入开关的效果、返回给系统的状态码与日志行。

## 效果与状态码

`StartFailAt` 的名字、类型、缺省值、取值范围、在哪读、什么时候读，都记在[注册表参数的 `StartFailAt` 行](../../diagnostics/registry/reference.md#总表)，本文件不重复。

- 注入值生效时启动一定失败；删掉这个值并重启设备才能恢复。
- 哪个注入点落在哪一步、撤销做什么，见 [design.md](design.md#十个注入点)。注入点 9、10 在资源阶段，不进 `GpuStartUnwindHwLocked`：只解映射，再进收尾。
- bit8（`0x100`）让撤销中的 `GpuQuiesce` 把一次 L2 下电成功报成超时，进入现有的失败分支并停在 `BROKEN`；撤销里没有 L2 下电步骤时记一行 `bit 8 not used`。

| 注入点 | `StartDevice` 返回 |
|---|---|
| 1、2、3、5 | `STATUS_IO_TIMEOUT`（`0xC00000B5`） |
| 4 | `STATUS_INVALID_IMAGE_FORMAT`（`0xC000007B`） |
| 6、7、8 | `STATUS_DEVICE_HARDWARE_ERROR`（`0xC0000483`） |
| 9 | `STATUS_DEVICE_CONFIGURATION_ERROR`（`0xC0000182`） |
| 10 | `STATUS_INSUFFICIENT_RESOURCES`（`0xC000009A`） |

- 失败之后设备停在哪种状态，见 [platform.md](platform.md#启动失败之后)。
- 真实失败用的是各步自己的状态码，与注入值一致：上电、软复位与 L2 超时是 `STATUS_IO_TIMEOUT`，固件解析失败是 `STATUS_INVALID_IMAGE_FORMAT`，MCU 启动超时是 `STATUS_IO_TIMEOUT`，引擎启动失败是 `STATUS_DEVICE_HARDWARE_ERROR`。
- 入参检查失败返回 `STATUS_INVALID_PARAMETER`，此时不计 DDI 计数。

## 日志行

| 行（原文格式） | 级别 | 什么时候写 |
|---|---|---|
| `add device: PDO <指针> -> adapter <指针> (rk3588gpu <版本>, WDDM <名字>)` | `I` | 适配器对象已建 |
| `add device: cannot allocate the adapter context (<n> bytes)` | `E` | 分配设备上下文失败 |
| `start device: rk3588gpu <版本> (WDDM <名字>, driver interface version 0x<接口版本>), LUID …, dxgkrnl interface version 0x<系统版本> size <字节数>, HwState <状态>` | `I` | 存下回调表与句柄之后 |
| `start device: StartFailAt %lu armed (fault injection at '<名称>'…): this start fails on purpose; …` | `W` | 读到非 0 的合法注入值 |
| `start device: StartFailAt 0x%x is not a valid injection point (1..10, optional 0x100): ignored` | `W` | 注入值不在范围内 |
| `start device: fault injection StartFailAt %lu (<名称>)` | `W` | 每次注入命中 |
| `start device: system memory %lld MiB, highest PA %016llx` | `I` | 取到设备信息之后 |
| `start device: resource list %u: %u descriptor(s)` | `I` | 逐个完整资源描述符 |
| `start device: display windows from the ACPI resource list: …` 或 `… self-mapped at fixed addresses …` | `I` / `W` | 显示窗口的来源定了之后 |
| `cntfrq: QPC frequency %lld Hz, CNTFRQ_EL0 %llu Hz -> using %llu Hz for the GPU timestamps and the firmware timers (%s)…` | `I` | GPU 一侧的时基定了之后。`%s` 是采用的来源；QPC 的频率与采用值不等时，行尾另有 `; QPC differs from the system counter (for example under a hypervisor); the GPU timestamps and the firmware timers use the system counter` |
| `prepare hardware failed: <什么> (status 0x%08x)` | `E` | 资源或映射失败 |
| `bringup (<原因>): HwState <状态>, engine <n>` | `I` | 每次 bringup 入口 |
| `bringup (<原因>): OK` 或 `FAILED: last step '<步>' status 0x%08x step %u, HwState <状态>, engine <n> (%llu ms)[; this start recovered leftover GPU state (soft reset done) first]` | `I` / `E` | 每次 bringup 出口；`step` 是步代码。方括号里的尾巴只在残留状态恢复核对为 `CLEAN` 之后、本次启动仍失败时出现 |
| `start device: GPU power domain already on before power-on (PMU 290=%08x): the previous adapter context did not power it off (for example it stopped in BROKEN); stopping the MCU, then a soft reset. MCU_STATUS %u MCU_CONTROL %u GPU_STATUS %08x RAWSTAT gpu=%08x job=%08x mmu=%08x L2_READY %08x AS0 TRANSCFG %016llx AS0 STATUS %08x` | `W` | `StartDevice` 上电前电源域已开着，上电之后、停 MCU 与软复位之前，写一次现场 |
| `start device: leftover hard reset 1 (StartLeftoverHardReset; leftover GPU state that a soft reset does not clear gets one CRU hard reset, then a power-domain cycle; 0 = BROKEN, reboot required)` | `I` | `StartDevice` 读到开关为 1（没有这个值时即 1，缺省）；写 0 时不写 |
| `start device: leftover GPU state cleared: CLEAN after the soft reset (MCU_STATUS %u, GPU_STATUS %08x); continuing with the L2 power-on and the firmware` | `I` | 开关为 0（缺省）：残留状态恢复的复位后核对通过 |
| `start device: leftover GPU state not cleared: <结论>, soft reset <done 或 timed out> (MCU_STATUS %u, GPU_STATUS %08x): no hard reset and no power-off, reboot required (StartLeftoverHardReset 0: the hard reset at start is switched off)` | `E` | 开关写成 0 时：软复位超时或核对不过；结论是 `CLEAN`、`MCU_NOT_DISABLED` 或 `GPU_ACTIVE`（`CLEAN` 只在软复位超时时出现）。随后一行 `BROKEN: leftover GPU state from the previous adapter context not cleared at start. …` |
| `start device: leftover GPU state cleared: CLEAN after the <soft reset 或 CRU hard reset and the soft reset> (MCU_STATUS %u, GPU_STATUS %08x); continuing with the power-domain cycle, the L2 power-on and the firmware` | `I` | 开关为 1：残留状态恢复的复位后核对通过，接着电源域循环一次 |
| `start device: leftover GPU state not cleared: <结论>, soft reset <done 或 timed out> (MCU_STATUS %u, GPU_STATUS %08x): pulsing a CRU SRST_GPU hard reset and retrying once` | `E` | 开关为 1：软复位超时或核对不过；结论是 `CLEAN`、`MCU_NOT_DISABLED` 或 `GPU_ACTIVE`（`CLEAN` 只在软复位超时时出现）。随后是复位线一行与重试的停 MCU、软复位 |
| `start device: leftover GPU state not cleared after one CRU hard reset: <结论>, soft reset <done 或 timed out or not run> (MCU_STATUS %u, GPU_STATUS %08x): reboot required` | `E` | 开关为 1：补的那一次硬复位之后仍核对不过。随后一行 `BROKEN: leftover GPU state from the previous adapter context not cleared at start, not even by one CRU hard reset. …` |
| `start device: unwind after status 0x%08x: HwState <状态>, engine <n>, power path <n>, HwOn <n>, fw image <p>, pool <p>` | `I` | 撤销之前，记撤销前的现场 |
| `start device: unwind done (status 0x%08x): … mmio <p>, pmu <p>, cru <p>, pool <p>[, (kept: BROKEN)], fw image <p>, staging buffer freed 或 none` | `I` / `E` | 各失败出口；`BROKEN` 时是 `E` |
| `start device: OK (rk3588gpu <版本>: mmio …/%x, %u interrupt resources, HwState <状态>, engine READY)` | `I` | 启动成功 |
| `stop device: HwState <状态>, power path <n>, HwOn <n>[, CtlLock busy for 5 s (an operation is stuck): waiting without a limit, the hardware and the adapter context are released after this]` | `I` | 停止入口；`remove device (no StopDevice before)` 同样格式。方括号里的一段只在 5 s 内取不到 `CtlLock` 时出现，之后驱动继续等锁 |
| `shutdown: HwState <状态>, power path <n>, HwOn <n>[, CtlLock busy for 5 s (an operation is stuck): teardown skipped]` | `I` | 关机入口。方括号里的一段只在 5 s 内取不到 `CtlLock` 时出现，这一次关机不拆硬件 |
| `<原因>: CtlLock acquired after the 5 s limit, teardown continues` | `W` | 停止设备等满 5 s 之后取得了 `CtlLock`，继续拆除 |
| `<原因>: done, HwState <状态>` | `I` | 拆除结束 |
| `quiesce (<原因>): HwState <状态>, HwOn <n>, power path <n>` | `I` | 拆除开始 |
| `quiesce (<原因>): BROKEN: nothing touched` | `W` | 处于 `BROKEN`，直接返回 |
| `quiesce (<原因>): the MCU did not confirm the stop (status 0x…, MCU_STATUS <n>): continuing, the GPU step does a soft reset instead of the L2 power-off` | `W` | 停 MCU 时 HALT 或 DISABLE 超时（含温断电那一次）；继续拆，GPU 一段改做软复位 |
| `quiesce (<原因>): done, HwState <状态>, PMU 290=%08x` | `I` / `W` | 拆除结束；下电序列失败时是 `W` |
| `remove device: adapter <p>, HwState <状态>` | `I` | 移除入口 |
| `remove device: done (%lu device object(s) were still open)` | `I` / `W` | 移除结束；个数非 0 时是 `W` |
| `rk3588gpu <版本> unloading` | `I` | 驱动卸载 |
| `BROKEN: <原因>. Pool kept (cpu=… pa=… used 0x…), GPU registers no longer touched, power left as is: reboot required` | `E` | 拆除失败 |
| `engine: stop (<原因>) from <状态>`、`engine: OFF, HwState <状态>` | `I` | 引擎强停 |

- 驱动还会在任一生命周期 DDI 返回失败时记一行 `ddi: <DDI 名> -> 0x<status>`。
- `power on:`、`reset:`、`l2:`、`fw:`、`mcu:` 这些行归各步的模块，见[硬件访问](../../hw-access/README.md)、[固件与 MCU](../../firmware/README.md)。
- `power:`、`power D0:`、`power D3:` 归[设备电源状态](../../power/device-power-states/README.md)。
