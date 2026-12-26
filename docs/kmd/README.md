---
id: KMD
title: GPU 内核驱动
paths:
  - driver/ddi.c
  - driver/ddi_priv.h
  - driver/ddi_ctx.c
  - driver/ddi_submit.c
  - driver/ddi_tdr.c
  - driver/ddi_misc.c
  - driver/ddi_disp.c
  - driver/qai.c
  - driver/ddilevel.h
  - driver/feature.c
  - driver/feature.h
  - driver/feature_calc.c
  - driver/rk3588gpu.vcxproj
  - driver/rk3588gpu.rc
  - driver/rk3588gpu.inf
  - driver/rk3588gpu-mcdm.inf
  - driver/regs.h
  - driver/gpuclk.h
  - driver/acpi.c
  - driver/fw.c
  - driver/fwpath.h
  - driver/csffw.c
  - driver/csffw.h
  - driver/iface.c
  - driver/mem.c
  - driver/mmu.c
  - driver/mcupt.c
  - driver/mcupt.h
  - driver/paging.c
  - driver/pgproc.h
  - driver/alloc.c
  - driver/surfdesc.h
  - driver/vm.c
  - driver/vmfault.h
  - driver/gem.c
  - driver/host_tblpage.h
  - driver/heap.c
  - driver/heap.h
  - driver/vamap.c
  - driver/vamap.h
  - driver/vopmmu.c
  - driver/vopmmu.h
  - driver/vopmmu_calc.c
  - driver/resvlink.h
  - driver/group.c
  - driver/submit.c
  - driver/jobseq.c
  - driver/jobseq.h
  - driver/jobtimeout.h
  - driver/hwq.c
  - driver/hwq.h
  - driver/hwq_calc.c
  - driver/host_gdi.h
  - driver/reset.c
  - driver/reset.h
  - driver/host_tdr.h
  - driver/engreset.h
  - driver/engreset_calc.c
  - driver/pwrsave_calc.c
  - driver/pwrsave.h
  - driver/rk3588gpu_wddm.h
  - driver/rk3588gpu_wddm_disp.h
  - driver/rk3588gpu_wddm_video.h
  - driver/rk3588gpu_uapi.h
  - driver/escape.c
  - driver/logring.h
  - driver/etw.c
  - driver/etw.h
  - driver/diaginfo.h
  - driver/rk3588gpu_ioctl.h
  - driver/ureq.c
  - driver/ureq.h
  - driver/rk3588gpu.h
  - driver/wddmif.h
  - driver/render.h
  - driver/engine.c
  - driver/dispout.h
  - driver/dispout_state.h
  - driver/dispout_scan_k.h
  - driver/dispout_mode_k.h
  - driver/dispout_diagout.h
  - driver/dispout_regs.h
  - driver/qiname.h
  - driver/vmpolicy.h
---
# GPU 内核驱动

上级：[文档总入口](../README.md)。

GPU 内核驱动 `rk3588gpu.sys` 是 Mali-G610 的 WDDM 适配器驱动：给硬件与固件上电，把 dxgkrnl 的提交变成 CSF 组里的作业，并向 D3D 用户态驱动提供私有接口。同一份 `.sys` 里还带显示输出的 DDI，显示输出是另一个大模块，见[显示输出](../display/README.md)。本文件写下级模块之间怎样配合、共用哪些数据、边界在哪里；各中模块内部的做法见各自的文档。

- 接口级别由构建参数 `RkgDdiLevel` 选择，五档 27、29、30、31、32，缺省 30（`tools/build.ps1` 的 `-DdiLevel` 与 `driver/rk3588gpu.vcxproj` 的 `RkgDdiLevel`）。`driver/qai.c` 的两处 `WDDMVersion` 按级别取值，缺省构建向系统报告 WDDM 3.0（`0x3000`）。`driver/ddilevel.h` 的缺省 27 只在单独编译一个文件时用到。
- 驱动本体按 ARM64 Release 编，`/W4 /WX /utf-8`。两个变体由同一份 `driver/` 源码编出，只计算变体另加 `RKG_MCDM=1` 与单独的输出目录。
- 硬件 ID 是 `ACPI\RKCP3005`，由测试 ACPI 表 `ACPITABL.DAT` 声明。寄存器窗口从 `0xFB000000` 起、长 2 MiB，有 job、mmu、gpu 三路中断。

## 下级模块之间怎样配合

| 中模块 | 管什么 | 与哪些中模块衔接 |
|---|---|---|
| [设备生命周期](lifecycle/README.md)（`KMD-LC`） | DDI 表、PnP 的启动停止移除、D3/D0 入口、接口级别与特性接口、两个变体 | 依次调硬件访问、固件与 MCU、调度与提交完成 bringup；报告段与页表格式时取显存管理的数据 |
| [硬件访问](hw-access/README.md)（`KMD-HW`） | 上电与频率、软复位与 L2 上电、清缓存、三路中断 | 设备生命周期在 bringup 前两步调用；调度与提交的 ISR 与 DPC 在这里；故障与恢复的复位序列在这里 |
| [固件与 MCU](firmware/README.md)（`KMD-FW`） | 读镜像、AS0、连续内存池、MCU 启动、全局接口与门铃寄存器 | 设备生命周期在 bringup 后两步调用；故障与恢复、休眠与恢复在复位与 D0 时调重载 |
| [显存管理](memory/README.md)（`KMD-MEM`） | 段、分配、页表、进程地址空间、内核缓冲与 tiler 堆 | 设备生命周期向系统报告段与页表格式；调度与提交在组、环与 fence 上用它；硬件调度映射进度栅栏用它 |
| [调度与提交](scheduling/README.md)（`KMD-SCH`） | 上下文与组、命令环、完成上报、槽位与抢占 | 接 dxgkrnl 的提交；硬件访问的中断唤醒它；故障与恢复在 TDR 时清退役表 |
| [硬件调度](hw-scheduling/README.md)（`KMD-HWS`） | 硬件上下文与硬件队列、进度栅栏、优先级带、挂起恢复与引擎复位 | 开关打开时接替调度与提交的一部分路径；故障与恢复的 `ResetHwEngine` 在这里 |
| [用户态接口](uapi/README.md)（`KMD-UAPI`） | 上下文与提交的私有数据、渲染类 Escape、虚拟机放行 | 调度与提交读提交私有数据；诊断与日志与它共用 `escape.c` 的入口 |
| [诊断与日志](diagnostics/README.md)（`KMD-DIAG`） | 日志环、诊断类 Escape、计数、ETW、注册表读取 | 所有中模块写日志行；注册表读取函数在这里，各模块按自己的时机取用；诊断工具经 Escape 读状态 |
| [故障与恢复](recovery/README.md)（`KMD-RCV`） | 故障检测、TDR 的两个 DDI、单引擎复位、页错误 | 调硬件访问的复位、固件的重载、显存管理的地址空间释放、调度与提交的退役表 |
| [GPU 电源管理](power/README.md)（`KMD-PWR`） | 固定频率、D3/D0 选路、着色器核心空闲关电 | 调硬件访问的频率与上下电；D3/D0 选路调用休眠与恢复的温路径 |
| [休眠与恢复](hibernate/README.md)（`KMD-HIB`） | 组挂起与恢复、温断电与温重启、段的保留标志、电源循环测试 | 调调度与提交的组挂起、固件的温重启、硬件访问的上下电 |

### 从加载到能接受提交

- `DriverEntry` 只填表：读开关、填 DDI 表、交 `DxgkInitialize`。表交出后由 dxgkrnl 按表调各入口，`StartDevice` 不再改表。
- `StartDevice` 本体依次做完句柄与回调表、资源与映射、参数与池、显示上下文，再持 `CtlLock` 进 bringup 六步：上电与频率、软复位与 L2 上电（硬件访问）→ 读固件、建 AS0、启动 MCU 与全局初始化（固件与 MCU）→ 启动引擎、起调度线程与看门狗（调度与提交）。
- 接受提交要三个条件同时成立：`HwState` 为 `FW_RUNNING`、引擎状态为 `READY`、`Started` 为真。三者的判定与顺序见[设备生命周期 › 从加载到能接受提交](lifecycle/README.md#从加载到能接受提交)。
- bringup 全程靠轮询：`IrqConnected` 在本体成功之后才置，中断不参与启动。
- 显示上下文在 `StartDevice` 体内建立，建立失败只降级，不让设备启动失败；包装层在本体成功之后放行 VOP2 中断。
- 回到 D0 复用同一条六步，区别是固件从主机侧内存副本装，不读文件。

### 一次提交从用户态到完成通知

- 用户态驱动把每个队列的命令流地址与长度填进 `RKG_SUB_PRIV`，随提交交出（用户态接口）。
- dxgkrnl 在节点 0 调 `SubmitCommandVirtual`。调度与提交建一个退役表项与每个子队列一个作业，追加到表尾，再推环；固件取环执行，并在作业末尾写完成值。
- 中断只当提示：硬件访问的 ISR 读 `INT_STAT`、清位、排 DPC；DPC 唤醒调度线程。
- 退役表弹出连续完成的项、只报告最大的 fence；报告 `DMA_COMPLETED` 之后由 dxgkrnl 推进 monitored fence。
- 空包、空上下文、系统上下文空包与分页包不建作业，也不经过槽位与门铃寄存器。
- 硬件调度开关打开时，提交先进硬件队列，见[硬件调度](hw-scheduling/README.md)。

### 一次故障从检测到恢复

- 判死只记录状态：置 `Faulted` 后不推环、不扫描完成、不上报，等 dxgkrnl 的 TDR。
- TDR 的两个 DDI 由故障与恢复处理：停止阶段让在槽组尽力终止，重启阶段重装并重启固件；末尾补报 `DMA_COMPLETED` 到最后提交值、清退役表。
- 单引擎复位在 `EngineReset` 打开时只复位出错的引擎，开关缺省开；关闭时 `ResetEngine` 返回失败，系统改为整卡复位。
- 页错误只关出错的地址空间并报 `DMA_PAGE_FAULTED`；AS0 页错误没有可归属的进程，转成 MCU 故障，按整卡处理。
- 复位失败不向系统返回失败：返回失败会让系统蓝屏，失败只在驱动内记成 `LOST`。

## 共用的数据

| 数据 | 写在哪 | 谁写、谁读 |
|---|---|---|
| 启动状态 `Started`、`IrqConnected`、`HwState`、`PowerState` | `GPU_DEVICE`（`driver/rk3588gpu.h`） | 设备生命周期写；每个入口先查。字段清单见[设备生命周期 › 共用的数据](lifecycle/README.md#共用的数据) |
| `HwState` 的六个取值 | 状态机归硬件访问 | 硬件访问、设备生命周期、休眠与恢复都读写。六个取值的含义见[温断电与温重启 › `HwState` 取值](hibernate/warm-power/reference.md#HwState%20取值) |
| 组、队列、作业与槽 | `driver/render.h` | 调度与提交写全，见[调度与提交 › 共用的数据结构](scheduling/README.md#共用的数据结构) |
| 退役表与 fence 计数 | 调度与提交 | 提交、完成上报与 TDR 补报都读写 |
| 计数快照 `RKG_DIAG` | `GPU_DEVICE.Diag`（`driver/rk3588gpu.h`） | 各中模块原子累加，诊断与日志读出，见[诊断计数与故障注入](diagnostics/counters-fault-injection/README.md#计数存在哪三个结构里) |
| 日志环 | 诊断与日志 | 所有中模块写行，诊断 Escape 与 `CollectDbgInfo` 读 |
| 注册表开关 | 读取函数在诊断与日志 | 各中模块按自己的读取时机取用。开关的总表见[注册表参数的参考](diagnostics/registry/reference.md#总表) |
| 接口级别与初始化表布局 | 设备生命周期（`RKG_DDI_LEVEL`） | 全驱动按编译期常量分叉，见[接口版本升级与特性接口](lifecycle/ddi-upgrade/README.md) |
| 固件接口页与门铃寄存器 | 固件与 MCU | 调度与提交写队列门铃寄存器。布局与写序见[外部组件 Mali-G610](../external/mali-g610/firmware-csf.md) |

## 边界

| 不归本大模块 | 归谁 |
|---|---|
| 显示 DDI 的行为、显示源与子设备、扫描与翻页 | [显示输出](../display/README.md) |
| 半虚拟化能力、来宾进程的权限与 Escape 放行 | [虚拟化](../virtualization/README.md) |
| 旧显示路径的 HDMI 显示驱动 `rk3588disp.sys`：已退役，独立适配器，与本驱动不直接通信 | — |
| 用户态驱动的提交构造与 D3D 运行时一侧 | [D3D 用户态驱动](../d3d-umd/README.md)、[用户态公共层](../umd-common/README.md) |
| Vulkan 驱动与 ICD 注册 | [Vulkan 驱动](../vulkan/README.md) |
| 虚拟显示器驱动 | [虚拟显示器驱动](../virtual-display/README.md) |
| 装包、升级与回退 | [安装与发布](../install/README.md)、[安装与恢复](../install/setup/README.md) |
| 驱动包的生成与包内布局 | [构建与打包](../install/package/build/README.md) |
| 测试与诊断工具的运行与判据 | [测试与诊断工具](../testing/README.md) |
| dxgkrnl、Mali-G610、VOP2 等外部组件的规则 | [外部组件](../external/README.md) |

- 本大模块只写 `.sys` 内的行为。用户态一侧的实现在[用户态公共层](../umd-common/README.md)，驱动只守共享头的布局。
- 每个中模块另有一张"不归本模块"表，写明与同级中模块的分工。例如日志行的含义归各模块的 `reference.md`，归[诊断与日志](diagnostics/README.md)。

## 代码位置

| 中模块 | 文件 | 内容 |
|---|---|---|
| 设备生命周期 | `ddi.c` | `DriverEntry`、DDI 表、`RkgLog*` 包装、`RkgDiagLogCounters`、十个记录桩与 `RkgDispResetDisplayEngine` |
| | `ddi_priv.h` | `ddi*.c` 之间共用的观察宏/枚举与 `RkgContextFromHandle` |
| | `ddi_ctx.c` | 设备与三类上下文的建毁（`CreateDevice`/`DestroyDevice`/`CreateContext`/`DestroyContext`）与管理员判定 |
| | `ddi_submit.c` | `RkgSubmitUser`、`RkgSubmitNull`、`SubmitCommandVirtual` 与 `PreemptCommand` |
| | `ddi_tdr.c` | `ResetFromTimeout`、`RestartFromTimeout`、`RkgTdrAbandon`、`CollectDbgInfo`/`2`、`QueryDependentEngineGroup`、`QueryEngineStatus` 与 `ResetEngine` |
| | `ddi_misc.c` | 节点元数据、子设备、时钟校准、历史缓冲、虚拟机数据、`QueryInterface`、I2C、取消命令、ACPI 事件与 `DestroyProcess` 编排 `RkgDxgkDestroyProcess` |
| | `ddi_disp.c` | 三个变体桩（含 `RkgDxgkPresentStub`）、Present 组合诊断与周期帧通知开关读取 |
| | `device.c` | 适配器生命周期：`AddDevice`、`StartDevice`（含 bringup）、`StopDevice`、`RemoveDevice`、`SetPowerState` |
| | `qai.c` | `QueryAdapterInfo`：驱动能力、内存段、GPU 页表格式、节点信息 |
| | `ddilevel.h` | 接口级别到接口版本、`WDDMVersion` 与初始化表槽位的对照 |
| | `feature.c`、`feature.h`、`feature_calc.c` | 驱动类特性表、两个特性查询与系统侧查询 |
| | `rk3588gpu.vcxproj`、`Directory.Build.props`、`Directory.Build.targets` | 工程文件与 NuGet 版 WDK、SDK 的引入 |
| | `rk3588gpu.rc`、`rk3588gpu.inf`、`rk3588gpu-mcdm.inf` | 版本资源与两个变体的 INF |
| 硬件访问 | `hw.c` | PMU 与 CRU 的上下电序列、中断服务例程与 DPC、软复位与 CRU 硬复位、L2 上电、清缓存 |
| | `regs.h` | GPU、PMU、CRU 的寄存器偏移、期望值与超时常量 |
| | `gpuclk.h` | 纯逻辑：频率表、PLL 寄存器解码、时钟源与分频的写入顺序 |
| | `acpi.c` | 调用 GPU 设备的 ACPI 方法，只用于诊断 |
| 固件与 MCU | `fw.c`、`fwpath.h` | 固件读取与装载、MCU 启停、复位后的重载、固件路径的比较 |
| | `csffw.c`、`csffw.h` | 纯逻辑：固件镜像解析、固件全局接口结构 |
| | `iface.c` | 固件全局接口：初始化、PING、停机请求、门铃寄存器 |
| | `mem.c` | 连续内存池，存放固件段与固件页表 |
| | `mmu.c` | AS0 的启用与关闭、页表查询 |
| | `mcupt.c`、`mcupt.h` | 纯逻辑：AS0 四级页表的生成与查询；全部地址空间共用的页描述符属性与 TLB 锁定区域计算 |
| 显存管理 | `paging.c` | 分页引擎：`CreateProcess`、`BuildPagingBuffer`、`SetRootPageTable`、预留区叶表 |
| | `pgproc.h` | `DestroyProcess` 在 `paging.c` 的两段（前半 `RkgPgDestroyBegin`、摘出活进程表 `RkgPgProcLiveRemove`）的原型，只给 `ddi_misc.c` 的编排包含 |
| | `alloc.c` | 分配 DDI：创建、销毁、打开、关闭、描述，以及标准分配 |
| | `surfdesc.h` | 纯逻辑：共享表面描述的校验与格式转换 |
| | `vm.c` | 进程 VM、地址空间槽、TLB 刷新、内核对象映射、页错误的分段入口 |
| | `vmfault.h` | 页错误的处置入口 `RkgSchedHandleMmuFaults`（在 `group.c`）与 `vm.c` 分段入口的原型、锁与 IRQL 前提 |
| | `gem.c` | 内核缓冲对象的分配与映射，例如命令环与固件接口页 |
| | `host_tblpage.h` | 宿主窄头：表页缓存的三个取还页原型；`render.h` 包含它，视频文件只包含它、不包含 `render.h` |
| | `heap.c`、`heap.h` | tiler 堆的创建、增长与回收 |
| | `vamap.c`、`vamap.h` | 纯逻辑：区间树、VA 分配器 |
| | `vopmmu.c`、`vopmmu.h`、`vopmmu_calc.c` | 光圈段（段 1）的 IOVA 规划、页表对象与 MAP/UNMAP 映射 |
| | `resvlink.h` | 预留区叶表的链接判定 |
| 调度与提交 | `group.c` | CSG 槽表、组的创建销毁与挂起恢复、时间片轮转、固件优先级 |
| | `submit.c` | 作业提交、命令环写入、完成扫描、作业超时、完成上报、抢占请求、调度线程主循环 |
| | `jobseq.c`、`jobseq.h` | 纯逻辑：作业指令序列、环形缓冲写入、tiler 堆参数 |
| | `jobtimeout.h` | 作业超时的判定 |
| 硬件调度 | `hwq.c`、`hwq.h` | 硬件上下文与硬件队列的建毁、提交入队、进度栅栏、优先级带、挂起恢复与引擎复位 |
| | `hwq_calc.c` | 纯逻辑：队列号分配、提交路由、栅栏记录、复位与恢复的判定 |
| | `host_gdi.h` | 宿主窄头：给显示文件的 GDI 记录登记 `RkgGpuGdiRecRegister` 与队列参数寄存器 `RkgGpuCsParamRegs`，实现在 `hwq.c` |
| 故障与恢复 | `reset.c`、`reset.h` | 固件看门狗、复位请求、手动慢复位 |
| | `engreset.h`、`engreset_calc.c` | 纯逻辑：单引擎复位的成败判定、受害组与快照 |
| | `host_tdr.h` | 宿主窄头：`RkgHostTdrActive`（实现在 `core_state.c`），视频运行时电源与显示引擎复位经它读整卡复位进行中 |
| GPU 电源管理 | 无独立源文件 | 行为分布在 `device.c` 的 `SetPowerState`、`hw.c` 的频率段、`gpuclk.h`、`iface.c` 的核心空闲参数 |
| 休眠与恢复 | `pwrsave_calc.c`、`pwrsave.h` | 纯逻辑：逐槽挂起、温路径选路、段保留标志、电源循环测试的判定；引擎挂起与恢复的原型 |
| 用户态接口 | `rk3588gpu_wddm.h` | 与用户态共用的接口：Escape 码表、上下文与提交的私有数据、诊断计数结构 |
| | `rk3588gpu_wddm_disp.h`、`rk3588gpu_wddm_video.h` | 契约头的显示段与视频段，只经 `rk3588gpu_wddm.h` 包含 |
| | `rk3588gpu_uapi.h` | 渲染类 Escape 的参数结构，布局沿用 panthor |
| 诊断与日志 | `escape.c` | Escape 分发与权限检查、诊断段、渲染段、诊断计数与页表遍历 |
| | `log.c`、`logring.h` | 内存环形日志、日志文件与轮转、注册表 `SavedLog`、注册表读取函数 |
| | `etw.c`、`etw.h` | ETW provider 与 14 个事件 |
| | `diaginfo.h` | 启动失败的诊断数据块 |
| | `rk3588gpu_ioctl.h` | 诊断类 Escape 参数结构与常量的 `RK3588GPU_*` 名字：定义在 `rk3588gpu_wddm.h`，本头只写别名；另有上一代 KMDF 驱动诊断口的 IOCTL 码与驱动内部上电、复位、固件启动的结构 |
| | `ureq.c`、`ureq.h` | 纯逻辑：Escape 参数缓冲的解析 |
| 共用 | `rk3588gpu.h` | 设备上下文 `GPU_DEVICE`、寄存器访问函数、日志宏、计数存储、持锁断言宏 `RkgLockAssertHeld` |
| | `wddmif.h` | WDDM 部分各源文件之间的内部声明、计数下标与锁序全表（第 10 节） |
| | `render.h` | 渲染引擎、进程、VM、组、队列、作业等内核对象与常量；`HwGate` 的持锁断言宏 |
| | `engine.c` | 引擎启停与状态、参数应用、中断分派、`DEVICE_INFO` 与 `ENGINE_CTL`、时间戳 |
| 显示输出（另一个大模块） | `dispout_*.c`、`dispout.h`、`dispout_regs.h` | 显示源与子设备、扫描与翻页、HDMI、颜色、光标、热插拔 |
| | `dispout_state.h`、`dispout_scan_k.h`、`dispout_mode_k.h`、`dispout_diagout.h` | 只由 `dispout.h` 包含：成员类型与显示上下文 `RKG_DISP` 的 28 个子结构；内核侧扫描与平面、模式（热插拔、电源与链路）、0xE03 出参追加块与显示诊断三组原型 |
| | `qiname.h` | `QueryInterface` 的接口名表，归显示输出的受保护输出 |
| 虚拟化（另一个大模块） | `vmpolicy.h` | GPU 半虚拟化的纯判定：`GpuPv` 开关、虚拟机进程的权限与优先级、按码表来宾属性判 Escape 放不放行 |

- 同一个文件可以被两个中模块写到不同部分，例如 `escape.c` 的 0x800 段与 0xC00 段、`device.c` 的启动序列与电源状态入口。归属按各模块文档的职责划分。
- 纯逻辑文件不调用内核接口，主机单测直接编译它们，见[电脑上的测试 › GPU 内核驱动单元测试](../testing/host/kmd-unit/README.md)。

## 术语

| 术语 | 指代 | 详见 |
|---|---|---|
| 适配器 | 一块 GPU 在 WDDM 里的一份驱动实例；本驱动对应 `ACPI\RKCP3005` 一个设备 | [设备生命周期](lifecycle/README.md) |
| bringup | 从上电到引擎 `READY` 的六步 | [设备生命周期 › 术语](lifecycle/README.md#术语) |
| 变体 | 同一份源码编出的构建产物：普通 WDDM 或只计算 | [设备生命周期 › 术语](lifecycle/README.md#术语) |
| 接口级别 | 构建参数 `RkgDdiLevel` 选定的 WDDM 接口版本档位，五档 27～32 | [接口版本升级与特性接口](lifecycle/ddi-upgrade/README.md) |
| 提交 | 一次 `SubmitCommandVirtual`，对应一个 fence 与一个退役表项 | [调度与提交 › 术语](scheduling/README.md#术语) |
| 判死 | 置 `Faulted`，停止推环与上报，等 TDR | [故障与恢复 › 术语](recovery/README.md#术语) |
| 信封 | Escape 缓冲开头的 32 字节 `rkgpu_esc_hdr` | [用户态接口 › 术语](uapi/README.md#术语) |

## 下级模块

<!-- docs-tree:begin -->
- [诊断与日志](diagnostics/README.md)（`KMD-DIAG`）
- [固件与 MCU](firmware/README.md)（`KMD-FW`）
- [休眠与恢复](hibernate/README.md)（`KMD-HIB`）
- [硬件访问](hw-access/README.md)（`KMD-HW`）
- [硬件调度](hw-scheduling/README.md)（`KMD-HWS`）
- [设备生命周期](lifecycle/README.md)（`KMD-LC`）
- [显存管理](memory/README.md)（`KMD-MEM`）
- [GPU 电源管理](power/README.md)（`KMD-PWR`）
- [故障与恢复](recovery/README.md)（`KMD-RCV`）
- [调度与提交](scheduling/README.md)（`KMD-SCH`）
- [用户态接口](uapi/README.md)（`KMD-UAPI`）
<!-- docs-tree:end -->
