---
id: KMD-LC-ENTRY
title: 驱动入口与 DDI 表
paths:
  - driver/ddi.c
  - driver/ddi_disp.c
  - driver/feature.c
  - driver/core_state.c
  - driver/wddmif.h
  - driver/rk3588gpu.h
  - driver/rk3588gpu_wddm.h
  - driver/dispout_core.c
  - driver/ddilevel.h
  - driver/rk3588gpu.vcxproj
  - test/hosttest_core.c
---
# 驱动入口与 DDI 表

`DriverEntry` 填一张 `DRIVER_INITIALIZATION_DATA`，把系统会调的每个函数登记进去，再交给 `DxgkInitialize`。本模块只管登记与版本声明；每个 DDI 做什么由它所属的模块负责。

## 职责

- 声明接口版本。级别 27、29、30、31、32 由构建属性 `RkgDdiLevel` 选，展开成编译宏 `DXGKDDI_INTERFACE_VERSION` 与 `RKG_DDI_LEVEL`。`Init.Version` 取前者。
- 逐项挂 A 类 37 个（只计算变体 36 个）、B 类 13 个、显示 DDI（24 个无条件项与两个条件项）。显示段只在显示开关打开时挂，只计算变体不挂显示段，也不挂 `NotifyAcpiEvent` 与 `NotifyFocusPresent`。
- 让没挂的项保持 NULL。表在填之前清零，漏赋值的项就是 NULL。
- 开关 `Parameters\HwSch` 为 1 时另挂硬件调度一族的 14 个 DDI，3.2 档另加 `CollectDbgInfo2`。这些入口的文档在[硬件调度](../../hw-scheduling/README.md)。
- 2.9、3.0 与 3.2 在表尾追加十个槽位。3.0 的 `SetAllocationBackingStore`、`CreateCpuEvent`、`DestroyCpuEvent` 已实现，级别够就挂；其余七个缺省保持 NULL，开关 `Parameters\NewDdiStubs` 为 1 时按编译级别挂记录桩：3.2 的 `NotifyContextPriorityChange` 只记录并返回成功，其余返回 `STATUS_NOT_SUPPORTED`。
- 给返回 `NTSTATUS` 的入口套一层诊断包装 `RkgLog*`。包装原样调本体、原样返回，只在返回后记日志。
- 在 `DxgkInitialize` 之前定下显示开关与三个特性开关，决定挂不挂显示 DDI 与记录桩。
- 先初始化日志并保存服务键路径。`StartDevice` 之后经它读 `Parameters`。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 挂表与版本声明 | `KMD-LC-ENTRY-TABLE` | 读开关、清零整表、分四段挂 DDI、交表、记首行日志 | `driver/ddi.c` 的 `DriverEntry` |
| 诊断包装 | `KMD-LC-ENTRY-WRAP` | 原样调本体并在返回后记日志；失败时输出 DDI 名与状态码 | `driver/ddi.c` 的 `RkgDdiRet` 与 `RkgLog*`；`RkgDdiNames` 提供名字 |
| 桩 | `KMD-LC-ENTRY-STUB` | 三个变体桩与十个记录桩；只计数、按需写原因 | `driver/ddi_disp.c` 的 `RkgDxgkSubmitCommandStub`、`RkgDxgkControlInterruptStub`、`RkgDxgkPresentStub`；`driver/ddi.c` 的 `RkgNewDdi*` |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `driver/ddi.c` | `DriverEntry`、表的四段、十个记录桩、`RkgLog*` 包装、`RkgDdiNames` 名字表、`RkgNewDdiStubsReadSwitch` |
| `driver/ddi_disp.c` | 三个变体桩（`RkgDxgkSubmitCommandStub`、`RkgDxgkControlInterruptStub`、`RkgDxgkPresentStub`） |
| `driver/feature.c` | 挂表之前读的开关 `HwSch`、`HwFlipQueue`、`Vrr`（`RkgHwSchReadSwitch`、`RkgHwfqReadSwitch`、`RkgVrrReadSwitch`）与它们的取值函数 |
| `driver/core_state.c` | `RkgSetDriverObject`：登记本驱动的驱动对象（`RkgDriverObject` 给工作项与设备接口通知取） |
| `driver/wddmif.h` | `RKG_DDI_*` 计数下标与全部 DDI 入口声明；`RKG_DDI_COUNT` 锁在 63 |
| `driver/rk3588gpu.h` | `GPU_DRIVER_VERSION`；`Diag.NewDdi[]` 与它的长度 `RKG_DIAG_NEWDDI_SLOTS` |
| `driver/rk3588gpu_wddm.h` | `RKGPU_WDDM_ABI_VERSION`；首行日志里的 ABI 号 |
| `driver/dispout_core.c` | `RkgDispWantedAtLoad`：显示开关在挂表之前读一次 |
| `driver/ddilevel.h` | 级别到接口版本、`WDDMVersion`、名字的对照；`RKG_DDI_LEVEL` 的缺省与不认识级别时的 `#error`；记录桩的槽位表与挂不挂的判定 |
| `driver/rk3588gpu.vcxproj` | 属性 `RkgDdiLevel`；编译宏 `DXGKDDI_INTERFACE_VERSION`、`RKG_DDI_LEVEL`、`RKG_MCDM` |
| `test/hosttest_core.c` | 组 `KMD-LC-UPG new DDI slots`：槽位表与挂不挂的判定 |

- 设备、上下文、提交、TDR 与节点元数据的入口已拆到 `driver/ddi_ctx.c`、`ddi_submit.c`、`ddi_tdr.c`、`ddi_misc.c`（共用观察宏与句柄换算在 `driver/ddi_priv.h`）。它们的文档在各自所属的小模块，本目录不重写。
- `driver/ddi.c` 的计数与名字一节（`RkgDiagLogCounters`）归[诊断与日志](../../diagnostics/README.md)，本模块只用 `RkgDdiNames` 取名字。

## 依赖

- 依赖系统按这张表分发调用。`DxgkInitialize` 由 WDK 的 `displib` 提供。
- 依赖[接口版本升级与特性接口](../ddi-upgrade/README.md)：接口级别与版本值的对照只有一份，在 `driver/ddilevel.h`。
- 被[启动、停止与撤销](../start-stop/README.md)依赖：生命周期入口都从这里挂进去。
- 被[构建变体](../build-variants/README.md)影响：编译开关决定编出哪一个变体，也决定挂不挂三个变体桩。

## 测试

表的判定分三处测：主机单测判纯函数，构建期的 `C_ASSERT` 判布局，开发板判系统是否真的按表调。

| 项 | 内容 |
|---|---|
| 主机单测 | 组 `KMD-LC-UPG new DDI slots`，与驱动共用 `driver/ddilevel.h` |
| 覆盖 | 十个槽位的级别、是否设备中断级、名字；`RkgDdiNewSlotExists` 与 `RkgDdiNewSlotHooked` 逐格；表外下标 |
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 判据 | `H37` 一节 `0 failed`，末行 `RESULT: PASS` |
| 构建期 | `driver/ddi.c` 的 `C_ASSERT` 锁接口版本、表大小、各档新增槽位的起点、两个已有槽位的偏移（`SubmitCommand` 208、`CollectDiagnosticInfo` 1208），2.7 档另锁 `ControlInterrupt3` 1224，以及 `RKG_DIAG_NEWDDI_SLOTS == RKG_DDI_NEWSLOT_COUNT` |
| 生成驱动包 | `pwsh -NoProfile -File tools\build.ps1` 两个变体各 `0 errors, 0 warnings` |

- `H37` 按级别 27、29、30、31、32 与开关 0、1、2、`0xFFFFFFFF` 的组合逐格判"编译级别里有这个槽位，且槽位已实现或开关等于 1 才挂"。开关的其它取值在 `DriverEntry` 归一成 0，单测按归一之后的值判。
- `H37` 还判槽位名两两不同：`stop device` 的 `ddi counts` 行靠名字认槽位。
- 表的四段、包装与桩不在单测里：它们在 `DriverEntry` 与各桩内部，随构建编进 `.sys`。`C_ASSERT` 与 0 警告挡住布局漂移。
- 开发板判据：`loaded` 行报出级别名、接口版本与变体说明；`stop device` 的 `diag: stop device: ddi counts:` 行按名字列出被调过的入口。开关 `NewDdiStubs` 为 1 时另有 `ddi: switch 1 from Parameters\NewDdiStubs …` 一行，写出本档挂上几个槽位。

### 无效参数（WDDM Toaster）

`WDDM Toaster - Invalid Param` 的六组把无效参数交给用户态显示驱动，判的是内核驱动与系统是否仍然稳定，不是用户态驱动是否返回错误 [网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/52b00b65-1f5a-4904-af00-3b94a8c7ab9c]。开发板实测：测试按用例起子进程，命令行形如 `child:\\.\Toaster,ToasterSemaphore,<序号>`；子进程退出后父进程接着下一条。崩溃发生在加载了本驱动用户态 DLL 的测试进程内，崩溃报告的模块列表含 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_arm64.dll`；它不是内核驱动拒绝或接受参数的证据 [推断]。

- 判据：整组运行结束，系统没有蓝屏，也没有停止响应。子进程以 `0xC0000374`（`STATUS_HEAP_CORRUPTION`）或 `0xC0000409`（`__fastfail`）退出，是测试进程自己的堆检查报出的用户态结果。系统没有蓝屏 [推断]：整轮运行中最新转储仍是 01:38 写入的 `110626-31703-01.dmp`，没有出现新的转储文件。
- 内核侧的拒绝点：`RkgDxgkQueryAdapterInfo`（`driver/qai.c`）按输入与输出长度分别回 `STATUS_INVALID_PARAMETER` 与 `STATUS_BUFFER_TOO_SMALL`，见[适配器能力报告](../adapter-caps/reference.md)的“失败返回码”；`RkgDxgkCreateContext`（`driver/ddi_ctx.c`）校验私有数据的魔数、版本、标志与队列数，见[上下文与任务组](../../scheduling/contexts/reference.md)的“DDI”；`RkgDxgkEscape`（`driver/escape.c`）校验信封的长度、魔数、`abi`、`total_size` 与入参 `status`，见[渲染类 Escape 的设计](../../uapi/render-escapes/design.md)的“入口、码表与放行”。这些入口的输出经 dxgkrnl 的内核缓冲转交，内核不直接写测试进程的堆。
- 开发板实测：子进程崩溃 26 次，全部落在 ntdll 的堆检查与快速失败两处；用例从 08:30:14 运行到 09:35:16，约 65 分钟，超过 30 分钟的预估。系统在 09:32:03 重启，最后一次子进程崩溃在 09:22:52；`Failed` 落在重启处，不能归到子进程崩溃上 [推断]。重启原因不明：整轮运行中系统重启 5 次（08:10、08:26、09:32、10:00、11:15），没有新增转储，据此排除蓝屏 [推断]；停止响应、超时复位、断电或人工重启，以及 HLK 执行引擎自身的重启，都没有排除。
- 修法：内核侧不改。作业目录里的 `Te.wtl`（`30-toaster-sample.txt:31`，08:30:21，51756 B）可能是上一次作业留下的文件：结果收集取到 0 个文件，不能确认它是本组的记录。下一轮该文件已不在时，重新运行这一组。取回 `Te.wtl` 后按两处判：`Te.wtl` 把子进程崩溃记为用例失败时，改用户态驱动 `d3d10umd` 的参数校验；`Te.wtl` 只在机器重启处中断时，按内核停止响应查同一窗口的 `tdr:`、`hwq:` 与 `ddi:` 行。这一项的实际耗时约一小时，按 30 分钟的预估排进批次会超时。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | `DriverEntry` 的步骤与顺序、表分几段、NULL 项的含义、诊断包装、桩的行为、设计选择 |
| [reference.md](reference.md) | DDI 索引（每个 DDI 由哪个模块实现）、接口版本、开关、本模块的日志行 |
