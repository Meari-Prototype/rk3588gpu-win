# GPU 内核驱动 rk3588gpu.sys

GPU 内核驱动 `rk3588gpu.sys` 是 Mali-G610 的 WDDM 适配器驱动。它给硬件与固件上电，把 dxgkrnl 的提交变成 CSF 组里的作业，并向 D3D 用户态驱动提供私有接口。同一份 `.sys` 里还带显示输出的 DDI，显示输出是另一个大模块。

- 文档号：`KMD`。
- 读者：项目维护者和贡献者。

| 项 | 取值 |
|---|---|
| 接口级别 | 由构建参数 `RkgDdiLevel` 选择，27、29、30、31、32 五档，缺省 30；缺省构建向系统报告 WDDM 3.0 |
| 显示 DDI | 由注册表 `Parameters\GpuDisplay` 或启动标记 `RKGPUDISPLAY` 决定挂不挂，缺省挂 27 项；改开关要重载驱动 |
| 硬件 ID | `ACPI\RKCP3005`，由测试 ACPI 表 `ACPITABL.DAT` 声明 |
| 寄存器窗口 | 物理地址 `0xFB000000`，长 2 MiB |
| 中断 | job、mmu、gpu 三路 GPU 中断，外加显示侧的 VOP2 一路 |
| 显存 | WDDM 的 GpuMmu 虚拟寻址模型，全部来自系统内存 |

驱动本体按 ARM64 Release 编，`/W4 /WX /utf-8`；两个变体由同一份 `driver/` 源码编出。固件接口、调度与复位等流程移植自 Linux 的 Mali 内核驱动 panthor；panthor 按 GPL-2.0 或 MIT 许可，本项目按 MIT 使用 `[参考: ref/linux/panthor/panthor_device.c:1]`。

## 主要功能

### 上电与固件加载

`StartDevice` 依次上电、软复位 GPU、给 L2 上电，再装载固件、启动 MCU 与渲染引擎；任一步失败时按已到达的状态反序撤销。上电、复位与中断可用的流程见[硬件访问](../docs/kmd/hw-access/README.md)，固件装载与 MCU 启动的交接见[固件与 MCU](../docs/kmd/firmware/README.md)。

- GPU 时钟由注册表参数 `GpuClockMHz` 选择，缺省 594 MHz；电压固定 750 mV，由固件在开机时设定。各档与取舍见[运行频率](../docs/kmd/power/clock-rate/README.md)。
- 注册表参数 `StartFailAt` 让指定的注入点失败，用于验证撤销；十个注入点与返回的状态码见[启动的十个注入点](../docs/kmd/lifecycle/start-stop/design.md#十个注入点)与[效果与状态码](../docs/kmd/lifecycle/start-stop/reference.md#效果与状态码)。

### 显存与 GPU 页表

显存由 VidMm 从系统内存分配。驱动报告两个段，记录分配，并在分页 DDI 中生成页表更新记录，提交时由 CPU 执行。段、分配、页表与进程地址空间的关系，以及一次分页操作的全过程，见[显存管理](../docs/kmd/memory/README.md)。

### 任务提交与完成通知

普通上下文对应一个任务组；系统上下文和空上下文不建组，空上下文的提交按序直接完成。提交路径、命令环与门铃寄存器、分页任务和完成上报见[调度与提交](../docs/kmd/scheduling/README.md)。

- 提交的私有数据 `RKG_SUB_PRIV` 给出每个队列的命令流地址和长度（`rk3588gpu_wddm.h`）。

### 多上下文调度与任务间切换

固件按优先级调度最多 8 个 CSG 槽上的组；槽或地址空间不够时，驱动先挂起空闲组，再按进程换出，最后按时间片轮转。抢占时切下没完成的提交，挂起仍在执行被切下提交的组，组离槽后才应答系统，重提交认领后恢复。槽位、优先级与让出顺序见[槽位调度的设计](../docs/kmd/scheduling/slot-scheduling/design.md)，抢占见[抢占](../docs/kmd/scheduling/preemption/README.md)，上下文数量上限见[上下文的接口](../docs/kmd/scheduling/contexts/reference.md)。

### 硬件调度与硬件队列

`HwSch` 为 1 时，`DriverEntry` 另挂硬件调度一族的 DDI；提交经硬件队列进来，由本驱动的调度线程与 CSF 固件决定执行顺序。硬件上下文、进度栅栏、优先级带与引擎复位的分工见[硬件调度](../docs/kmd/hw-scheduling/README.md)。

### 故障检测与复位

故障按影响范围分任务组、引擎和整卡处理。检测只记录状态；整卡复位由 Windows 的 TDR 发起；单引擎复位在 `EngineReset` 打开时只复位出错的引擎，开关缺省开。检测点、阈值与判死见[故障检测](../docs/kmd/recovery/fault-detection/README.md)，分级处理与 TDR 步骤见[故障与恢复](../docs/kmd/recovery/README.md)，单引擎复位的判定见[单引擎复位](../docs/kmd/recovery/engine-reset/README.md)。

### 跨进程共享表面

共享表面由 D3D 用户态驱动在资源私有数据里带上宽、高、格式与行距。驱动校验后随分配记录；另一个进程打开共享资源时增加引用计数，最后一个引用释放后才释放记录。创建、打开、描述与共享表面的校验规则见[分配与共享](../docs/kmd/memory/allocations/README.md)。页表归 VidMm，映射由它通过分页引擎完成，见[显存管理](../docs/kmd/memory/README.md)。

- Flip 类 Present 返回成功，不写 DMA 缓冲。Blt 与 ColorFill 类 Present 的返回码见[blit 与颜色填充类 Present](../docs/display/present/blt-present/reference.md#接口)。

### Escape 诊断接口

Escape 是用户态工具与内核驱动之间的私有通信通道（`D3DKMTEscape`）。码表与参数结构放在与用户态共用的头文件里，共享头的 ABI 版本是 5，入口另受理 4。0x800 段诊断码的内容、调用者权限与失败返回值见[诊断类 Escape 的码表](../docs/kmd/diagnostics/diag-escapes/reference.md#码表)，0xC00 段渲染码见[渲染类 Escape 的码表](../docs/kmd/uapi/render-escapes/reference.md#码表)。

## 构建变体

同一份 `driver/` 源码编出普通 WDDM 变体与只计算变体（MCDM）；显示侧出问题时换装只计算变体，常驻安装只用普通变体。MSBuild 属性、输出目录、INF 与设备类、装完能用的图形接口与换包步骤逐项对照见[构建变体](../docs/kmd/lifecycle/build-variants/reference.md)，按开关分叉的代码路径与保留两个变体的理由见[构建变体的设计](../docs/kmd/lifecycle/build-variants/design.md)。

## 构建

生成驱动包用 `tools\build.ps1`，环境前提、参数、步骤、判读与包内布局见[构建与打包](../docs/install/package/build/README.md)与[构建的参数与判读](../docs/install/package/build/reference.md)。`build.ps1` 没有只编内核驱动的选项；只检查能否编译时，用 64 位 MSBuild 直接编工程，见[只编内核驱动](../docs/install/package/build/reference.md#只编内核驱动)。

## 配置项

- 注册表参数：名字、类型、缺省值、读取时机与所属模块见[注册表参数的参考](../docs/kmd/diagnostics/registry/reference.md)。`StartFailAt` 的效果见[启动的十个注入点](../docs/kmd/lifecycle/start-stop/design.md#十个注入点)。
- INF 设置：服务启动类型、错误控制、固件安装位置与两个 `UserModeDriverName` 见[构建变体 › INF 的关键设置](../docs/kmd/lifecycle/build-variants/reference.md#INF%20的关键设置)。拒绝名单 `rk_umd_deny.txt` 由 `build.ps1` 生成，与 D3D 用户态驱动装在同一目录；名单缺省放行，只拒绝列出的进程。

## 日志

日志行格式是 `[秒.微秒] L 消息`，时间从开机算起，级别分 E、W、I、D 四级。行先进 2 MB 的内存环，同时送内核调试器；按风险点落盘，文件到 64 MiB 轮转，停机时把环尾存进注册表 `SavedLog`。日志文件是 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`。环、落盘、轮转与读环的入口见[内核日志](../docs/kmd/diagnostics/kernel-log/README.md)，行的格式与日志行原文见[内核日志的格式与读取入口](../docs/kmd/diagnostics/kernel-log/reference.md)。

## 测试工具

| 工具 | 运行环境 | 文档 |
|---|---|---|
| `test\run.ps1`（含 `run-core.ps1`）、`test\compile-kernel-one.ps1` | 电脑 | [GPU 内核驱动单元测试](../docs/testing/host/kmd-unit/README.md) |
| `kmtprobe`、`kmtsmoke` | 开发板 | [内核测试工具](../docs/testing/board/kmt-tools/README.md) |
| `gpudiag.ps1`、`fetch-logs.ps1` | 开发板、电脑 | [诊断与开发板辅助](../docs/testing/helpers/diag-tools/README.md) |

- 电脑上的测试在生成驱动包之前运行；`build.ps1` 第 1 步运行 `test\run.ps1`，不通过就停在自测。
- `build.ps1` 把 `kmtprobe-arm64.exe` 和 `kmtsmoke-arm64.exe` 放在驱动包根目录；`install-gpu.ps1` 把前者复制为 `C:\rock5t\gpu\tools\kmtprobe.exe`。

## 已知限制

| 限制 | 详见 |
|---|---|
| 不按负载调频，空闲时不整体断电 | [GPU 电源管理 › 为什么现在不按负载调频、不做运行时断电](../docs/kmd/power/README.md#按负载调频与运行时断电的现状) |
| 普通睡眠 S1～S3 不可用，S0 低电量待机不实施，休眠缺省关闭 | [休眠平台前提](../docs/kmd/hibernate/platform/README.md) |
| 复位时不在槽上的组一律标为连带，包括被中途抢占挂起的组；只影响诊断接口查询到的组状态 | [TDR 复位与重启](../docs/kmd/recovery/tdr/README.md) |
| `CreateContext` 带 `HwQueueSupported` 只在硬件调度打开且系统允许时接受 | [硬件调度](../docs/kmd/hw-scheduling/README.md) |

## 相关文档

| 文档 | 内容 |
|---|---|
| [GPU 内核驱动的模块文档](../docs/kmd/README.md) | 十一个中模块的分工、跨中模块的流程、共用数据、代码位置与术语 |
| 架构与路线图 | 模块注册表与工作项，只在开发仓库维护，不随公开仓库发布 |
| [README.md](../README.md) | 项目首页 |

## 术语

| 术语 | 指代 | 详见 |
|---|---|---|
| WDDM | Windows 显示驱动模型；本驱动的接口级别由构建参数选择 | [接口版本升级与特性接口](../docs/kmd/lifecycle/ddi-upgrade/README.md) |
| MCDM | Microsoft 计算驱动模型；只计算变体使用 | [构建变体](../docs/kmd/lifecycle/build-variants/README.md) |
| dxgkrnl、VidMm | Windows 图形内核、显存管理器 | [外部组件 dxgkrnl](../docs/external/dxgkrnl/README.md) |
| TDR | Windows 的超时检测与恢复；任务超时后，系统让驱动复位 GPU | [TDR 复位与重启](../docs/kmd/recovery/tdr/README.md) |
| CSF、MCU | Mali 的命令流前端；固件在 GPU 内的微控制器 MCU 上运行，负责调度命令流 | [外部组件 Mali-G610](../docs/external/mali-g610/README.md) |
| CSG | 命令流组，固件调度的单位；一个普通上下文对应一个组 | [调度与提交 › 术语](../docs/kmd/scheduling/README.md#术语) |
| AS | GPU MMU 的地址空间槽，共 8 个；AS0 给 MCU，AS1～AS7 给用户进程 | [进程地址空间](../docs/kmd/memory/process-vm/README.md) |
| tiler 堆 | 分块渲染时存放中间数据的 GPU 内存，按需增长 | [内核缓冲与 tiler 堆](../docs/kmd/memory/kernel-buffers/README.md) |

其他术语见 [GPU 内核驱动的模块文档 › 术语](../docs/kmd/README.md#术语)与 ROADMAP.md 的"术语"一节。
