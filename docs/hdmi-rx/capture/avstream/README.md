---
id: HRX-CAP-AVS
title: Windows 采集接口
paths:
  - hdmirx/rk3588hdmirx.vcxproj
  - hdmirx/rk3588hdmirx.inf
  - hdmirx/rk3588hdmirx.rc
  - hdmirx/hrx.h
  - hdmirx/hrx_hw.c
  - hdmirx/hrx_diag.h
  - hdmirx/hrx_regs.h
  - hdmirx/hrx_driver.c
  - hdmirx/hrx_filter.c
  - hdmirx/hrx_calc.h
  - hdmirx/hrx_calc_pwr.h
  - hdmirx/hrx_calc_pin.h
  - hdmirx/hrx_log.c
  - hdmirx/hrx_diag.c
  - hdmirx/hrx_conv.c
  - hdmirx/hrx_pin.c
  - tools/hrxdiag.ps1
  - tools/build.ps1
  - tools/install-resident.ps1
  - test/hosttest_hrx.c
  - test/hrx/hosttest_hrx.h
  - test/hrx/test_res.c
  - test/hrx/test_power.c
  - test/hrx/test_diag.c
  - test/hrx/test_edid.c
  - test/hrx/test_pin.c
  - test/hrx/test_fdma.c
  - test/run-hrx.ps1
  - driver/dispout_edid.c
---
# Windows 采集接口

本模块是采集驱动 `rk3588hdmirx.sys` 的 AVStream 外壳：驱动与设备的骨架、资源与映射、日志、诊断属性集与 `hrxdiag`；对外报告一个视频采集过滤器与一个采集引脚，把转换好的帧交给相机应用、OBS 与会议软件。

## 职责

- 负责：`DriverEntry` 与 `KSDEVICE_DISPATCH`；资源解析、寄存器窗口与 PMU、CRU、GRF、IOC、GPIO2 的映射；日志环与落盘；INF、安装类与设备接口类别；过滤器工厂、引脚描述与数据范围；引脚状态与处理函数；信号锁定状态与丢帧计数两个标准属性；私有诊断属性集与 `tools/hrxdiag.ps1`；构建、打包与安装中属于采集驱动的部分。
- 不负责：接收控制器的硬件操作，归[HDMI 接收控制器](../controller/README.md)（`HRX-CAP-CTRL`）。诊断属性的处理函数调用它。
- 不负责：缓冲、帧 DMA、缓存维护与格式转换，归[帧写入与缓冲](../frame-dma/README.md)（`HRX-CAP-FDMA`）。
- 不负责：录音端点，归[输入音频](../audio/README.md)（`HRX-CAP-AUD`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 驱动与设备 | `HRX-CAP-AVS-DRV` | 骨架、资源解析与映射、开关、日志、INF、构建与安装 | `hdmirx/hrx_driver.c`、`hdmirx/hrx_calc.h`（伞头）、`hdmirx/hrx_calc_pwr.h`、`hdmirx/hrx_calc_pin.h`、`hdmirx/hrx_log.c`、`hdmirx/hrx.h`、`hdmirx/rk3588hdmirx.vcxproj`、`hdmirx/rk3588hdmirx.inf`、`hdmirx/rk3588hdmirx.rc` |
| 过滤器与数据范围 | `HRX-CAP-AVS-FLT` | 过滤器工厂、类别、引脚描述、数据范围与交集处理 | `hdmirx/hrx_filter.c`（过滤器与引脚描述、数据范围的生成、交集处理）；`hdmirx/hrx_driver.c` 的过滤器工厂 |
| 引脚与帧交付 | `HRX-CAP-AVS-PIN` | 引脚状态、处理函数、时间戳、无信号帧的节拍 | `hdmirx/hrx_pin.c`；`hdmirx/hrx_filter.c` 的引脚分派表 |
| 属性与诊断 | `HRX-CAP-AVS-PROP` | 信号锁定状态、丢帧计数；私有诊断属性集；`hrxdiag` | `hdmirx/hrx_diag.h`、`hdmirx/hrx_diag.c`、`tools/hrxdiag.ps1` |

## 代码位置

骨架、资源解析与映射、日志、私有诊断属性集（`STATE`、`LOG`、`POWER`、`PROBE`、`EDID`、`HPD`、`FIVEV`、`EDID_WRITE`、`DDC`、`SIGNAL` 与 `REPLUG`）、`hrxdiag`，以及接收控制器的寄存器定义、只读快照、两项判定、按需上电下电、EDID 写入回读与 HPD 已进入代码。下表中不带标注的行是实有文件；标注"设计位置"的行进入代码后更新本表。

| 文件 | 内容 |
|---|---|
| `hdmirx/rk3588hdmirx.vcxproj` | 驱动工程：ARM64 Release（带 LTCG），`/W4 /WX`，WDM，链接 `ks.lib` 与 `ksguid.lib`，不用 KMDF |
| `hdmirx/rk3588hdmirx.inf`、`hdmirx/rk3588hdmirx.rc` | 安装信息与版本资源（ASCII，注释为英文）：安装类 `Camera`、硬件 ID `ACPI\RKCP3008`、四个类别各一个 `AddInterface`（引用串 `GLOBAL`；三个相机类别的接口键写 ksproxy 的 `CLSID` 与 `FriendlyName`，私有类别只写 `FriendlyName`，见 reference.md 的"INF 与设备接口"） |
| `hdmirx/hrx.h` | 设备上下文 `HRX_DEVICE`（资源解析结果、`HRX_BLOCK_COUNT` 块的映射表、Start 读出的快照、最近一次上电前的快照、接收控制器状态、EDID 的"已写入"标记与档位、HPD 电平与最近一次撤销时刻、5V 中断的计数器与连接状态、当前运行的采集引脚 `RunningPin`）、日志级别，日志、管理员检查与 `hrx_hw.c` 函数（含上电 `HrxPowerOn`、下电 `HrxPowerOff`、EDID 写入回读、HPD 与 5V 采样的契约）的原型、过滤器描述与过滤器自动化表的外部声明、引脚的协商格式 `HRX_PIN_FORMAT` 与运行上下文 `HRX_PIN_CONTEXT`、引脚分派（状态切换、处理函数与无信号节拍的 DPC）的原型 |
| `hdmirx/hrx_diag.h` | 私有类别 GUID `HRX_CAP_CATEGORY_PRIVATE`、属性集 GUID `HRX_CAP_PROPSET_DIAG`、属性号与共用出参结构（`HRX_DIAG_STATE` 含快照与两项判定、`HRX_DIAG_LOG`、`HRX_DIAG_POWER`、`HRX_DIAG_PROBE`、`HRX_DIAG_EDID`（读与 `EDID_WRITE` 写共用，版本 2 尾部是 `Variant@276`）、`HRX_DIAG_HPD`、`HRX_DIAG_FIVEV`、`HRX_DIAG_DDC`、`HRX_DIAG_SIGNAL`、`HRX_DIAG_REPLUG`（属性 17，诊断 replug 的登记与时刻）、只读探测的 11 个偏移 `HrxProbeOffsets`、`DDC` 读出的偏移表 `HrxDiagDdcPinOffsets` 与 `HrxDiagDdcCtrlOffsets` 与快照比较排除的下标 `HrxDiagSnapCompareSkip`，各结构含版本与大小字段，版本与大小见 [reference.md](reference.md)），驱动与 `hrxdiag` 共用 |
| `hdmirx/hrx_regs.h` | 寄存器定义（`HRX-CAP-CTRL-REG`）：块的映射下标、快照 29 项的偏移与位、选源分频的字段、母钟频率、快照容器 `HRX_SNAPSHOT`；接收控制器自身的 EDID 存储与 HPD 寄存器的偏移与位 |
| `hdmirx/hrx_driver.c` | `DriverEntry`（`HrxLogInit` 后 `KsInitializeDriver`）、设备分派（`Add`、`Start`、`Stop`、`Remove`、`SetPower` 各写一行日志）、`Start` 解析资源（`HrxGatherResources` 摊平后交给 `HrxParseResources`，失败返回 `STATUS_DEVICE_CONFIGURATION_ERROR`）、映射 8 块（`HrxMapBlocks`，单块失败写 `W` 行继续）、连接 5V 的 GPIO 中断（`HrxFiveVConnect`：ISR 计数排 DPC，连接失败写原因改轮询）、以引用串 `GLOBAL` 建过滤器工厂（描述用 `hrx_filter.c` 的 `HrxFilterDescriptor`：私有类别加相机的三个类别、一个采集引脚）、成功后读一次快照（`HrxHwSnapshot`）并写两行 `hdmirx: snapshot` 日志；`Add` 建落盘工作项（`HrxLogAttachDevice`）并初始化 5V 的 DPC；`Stop`、`Remove` 断开中断（`HrxFiveVDisconnect`）并解除映射（`HrxUnmapBlocks`），`Remove` 先落盘并释放工作项（`HrxLogDetachDevice`） |
| `hdmirx/hrx_calc.h`（伞头）、`hdmirx/hrx_calc_pwr.h` | 纯函数（驱动与主机单测共用）：伞头保留资源解析 `HrxParseResources`（输出窗口、`dma` 与 5V 两个中断的下标、第一个不合格描述符，状态码 16 起为失败）与自映射块表 `HrxBlockDesc`；`hrx_calc_pwr.h` 含快照表 `HrxSnapRegs`、"能否上电"`HrxCheckPowerReady` 与"能否访问"`HrxCheckAccessReady`（返回第一个不满足的项、寄存器与读数）、快照解码 `HrxDecodeSnapshot`（电源域、五个时钟的源分频频率、门控与复位位、引脚复用与上下拉、5V 电平）、5V 去抖 `HrxFiveVDebounce`（10 个采样、至少 7 次为 0 判有 5V）、上电与恢复步骤表的生成 `HrxBuildPowerOnPlan`/`HrxBuildPowerOffPlan` 与执行器 `HrxRunSteps`（回调：读、写、延时、每一步之前的通知） |
| `hdmirx/hrx_hw.c` | 接收控制器的硬件访问：只读快照 `HrxHwSnapshot`（先读常开域的 PMU、CRU、PMU1CRU、SYS_GRF、IOC，再查门控读 `VO1_GRF` 与 `GPIO2`）与两行快照日志 `HrxHwLogSnapshot`；上电 `HrxPowerOn`（已上电时幂等返回成功）与下电 `HrxPowerOff`（MMIO 回调、"能否上电"判定、每步写前落盘、回退与 FAILED 状态；IDLE 先撤销 HPD；诊断属性 POWER 与 PROBE 调用）；只读探测 `HrxHwProbeRead`（先查窗口已映射与"能否访问"，落盘后按 `hrx_diag.h` 的 11 个偏移顺序读）；EDID 写入与回读 `HrxHwEdidWrite`/`HrxHwEdidReadback`（守卫与落盘后按 `DMA_CONFIG11`、`DMA_CONFIG10`、`DMA_STATUS14` 的四步，写入前撤销 HPD）；HPD `HrxHwHpdSet`（`SCDC_CONFIG` 的 HPDLOW 与 `CORE_CONFIG`，撤销时记时刻）；5V 采样 `HrxHwFiveVSample`（读 GPIO2 前查 `PCLK_GPIO2`，间隔 1 ms 采样 10 次） |
| `hdmirx/hrx_log.c` | 日志：256 KB 内存环（`HrxLogLine`，行进环并送内核调试输出）、工作项落盘（`C:\rock5t\hdmirx\logs\hdmirx-kernel.log`，8 MB 轮转为 `.1`）、同步落盘 `HrxLogPersist`、拒绝原因只写第一次并计数（`HrxLogRejectOnce`）、日志读取 `HrxLogRead` 与拒绝计数的读取 `HrxLogGetRejects` |
| `hdmirx/hrx_diag.c` | 私有诊断属性集：属性条目表 `HrxDiagPropertyItems` 与属性集表 `HrxDiagPropertySets`（过滤器的自动化表在 `hrx_filter.c` 把它与标准属性集合成一张）与 `STATE`、`LOG`、`POWER`、`PROBE`、`EDID`（读）、`HPD`、`FIVEV`、`EDID_WRITE`（写）、`DDC`、`SIGNAL`、`FRAME` 与 `REPLUG`（属性 17，GET 带 8 字节入参，信号线程执行 HPD 脉冲）的处理函数，全部只支持 GET（改变状态的属性把参数作为 4 字节专属输入，`SET` 的出参缓冲不交给处理函数，见 design.md 的"私有诊断属性集"）：`STATE` 返回快照与两项判定；`POWER` 上电下电、`PROBE` 上电与只读探测、`EDID` 读回读、`EDID_WRITE` 写回读、`HPD` 置位撤销——这五者互斥于单飞闸 `HrxDiagPowerInFlight`，`PROBE` 结束时把最后一次快照写回；`FIVEV` 只读采样并把失败返回值放进 `Result`；`DDC` 任何时候读 DDC 两脚的引脚寄存器，经单飞闸、已上电时再读接收控制器的 10 个寄存器；`FRAME` 模式 0 只读计数与布局、模式 1/2 导出一帧（模式 2 另取第二块完成帧，用同一份 `hrx_conv.c` 生成 NV12、YUY2、RGB32 三份并写文件；按引脚同一规则领占用凭据，凭据被占——引脚在运行或其他导出——时以 `STATUS_DEVICE_BUSY` 拒绝，转换耗时从运行引脚的上下文拷出；发现信号代号变化时排一次设备接口缓存的更新）；EDID、EDID_WRITE、HPD 与 FIVEV 要求已上电，POWER、PROBE、EDID、EDID_WRITE、HPD、REPLUG 与 FRAME 的模式 1/2 检查管理员；REPLUG 的 handler 只登记参数并等完成/退出事件（不取单飞闸），由信号线程持闸执行；管理员检查公共函数 `HrxCheckAdminRequest` |
| `hdmirx/hrx_filter.c` | 过滤器的自动化表 `HrxFilterAutomation`（私有诊断属性集与 `PROPSETID_VIDCAP_VIDEODECODER` 标准属性的合成表：CAPS 只声明"能报告锁定状态"，STATUS 与 STATUS2 持 `SigLock` 复制信号描述判锁定）与设备接口缓存的更新（引脚处理函数、FRAME 诊断与一个 1 秒周期的定时器 DPC 三处走同一个排队判定，工作项调 `KsFilterFactoryUpdateCacheData`，资源挂第一个过滤器实例的 Create 初始化、最后一个实例的 Close 收尾）、过滤器与引脚的描述模板、过滤器 `Create`（按当前信号与 EDID 档位生成数据范围表：`hrx_calc_pin.h` 的 `HrxModeTableBuild` 算模式表，KsEdit 复制本实例的描述再换上生成的表，内存挂本实例的对象包）、交集处理 `HrxIntersectHandler`（两段式：0 长缓冲返回 `STATUS_BUFFER_OVERFLOW` 与所需长度；接受时返回调用方的宽高与帧间隔，`biSizeImage` 按紧密排列）、引脚 `Create`（协商格式记进 `HRX_PIN_CONTEXT` 的 `Format`，初始化无信号节拍的定时器与 DPC，分配器帧描述改为图像大小）与 `SetDataFormat`（核对格式在本实例的范围内；`STOP` 状态更新记录，其余状态只接受与当前格式相同的请求）；类别为私有类别加相机的三个类别，引脚的处理函数与状态切换由分派表引用 `hrx_pin.c` |
| `hdmirx/hrx_pin.c` | 引脚的自动化表 `HrxPinAutomation`（标准属性集 `PROPSETID_VIDCAP_DROPPEDFRAMES` 的丢帧计数）、引脚的状态切换、处理函数与帧交付：`STOP` → `ACQUIRE` 分配映射表（挂引脚的对象包）、登记运行引脚（`RunningPin`，持 `RingLock`）并"开始"；`PAUSE` → `RUN` 开无信号节拍并取参考时钟接口；任何 → `STOP` 先清运行指针再"停止"再 `KeFlushQueuedDpcs`。处理函数按 avstream/design.md"处理函数"的七步循环处理领先边沿：代号变化先停后开并排一次设备接口缓存的更新、"可能不完整"与锁定不足 1 秒的帧归还并计丢帧、转换写进应用的帧缓冲（行距按 `lSurfacePitch`）、节拍到期的黑帧、`STATUS_PENDING`、填流头与 `KS_FRAME_INFO`（时间戳按参考时钟）、`KsStreamPointerAdvance` 交出；无信号节拍的定时器 DPC 只在未锁定或锁定不足 1 秒时触发处理 |
| `tools/hrxdiag.ps1` | 诊断工具：枚举私有类别的设备接口、以 `IOCTL_KS_PROPERTY` 发请求并解码；`state`（含快照解码）、`log [-Follow]`、`power on|off`、`probe <0|1> [次数]`、`edid write [档位]`（属性 `EDID_WRITE`）、`edid read`（打印结果、档位、变体与 256 字节解码，结果非 0 时不打印字节）、`hpd on|off`、`replug <毫秒> [变体]`（属性 `REPLUG`，由信号线程执行一次 HPD 脉冲并打印 `REPLUG ...` 一行）、`5v`、`-Help`；全部请求都是 `KSPROPERTY_TYPE_GET` |
| `tools/build.ps1`、`tools/install-resident.ps1` | 构建、签名、打包与安装中属于采集驱动的段落（安装时创建 `C:\rock5t\hdmirx\logs`） |
| `test/hosttest_hrx.c`、`test/hrx/hosttest_hrx.h`、`test/hrx/test_res.c`、`test/hrx/test_power.c`、`test/hrx/test_diag.c`、`test/hrx/test_edid.c`、`test/hrx/test_pin.c`、`test/hrx/test_fdma.c`、`test/run-hrx.ps1` | 主机单测（骨架 `test/hosttest_hrx.c` 放检查与分节小计、共用夹具与开发板原始读数、`main`，共用头 `test/hrx/hosttest_hrx.h`；下列各组在 `test/hrx/` 下按主题分文件：`HRX-CAP-AVS-DRV` 与 `HRX-CAP-CTRL-REG` 在 `test_res.c`，`HRX-CAP-CTRL-PWR` 与 `HRX-CAP-CTRL-HPD` 在 `test_power.c`，`HRX-CAP-AVS-PROP` 在 `test_diag.c`，`HRX-CAP-AVS-FLT` 与 `HRX-CAP-AVS-PIN` 在 `test_pin.c`（`HRX-CAP-AVS-PIN` 的 `dma start fence` 一节在 `test_fdma.c`），`HRX-CAP-CTRL-EDID` 在 `test_edid.c`）：组 `HRX-CAP-AVS-DRV`（资源解析，输入含 `HRX0` 的 `_CRS` 真实顺序）、组 `HRX-CAP-CTRL-REG`（快照表、EDID 与 HPD 寄存器的偏移位与两项判定，输入含 `controller/platform.md`"开发板读数"的 Armbian 与 Windows 两组实测读数）、组 `HRX-CAP-CTRL-PWR`（步骤表与执行器，模拟寄存器）、组 `HRX-CAP-AVS-PROP`（诊断结构的布局，含 POWER、PROBE、EDID、EDID_WRITE、HPD、FIVEV 与只读探测的 11 个偏移；拒绝路径出参的 Result 用开发板实测的 `STATUS_DEVICE_NOT_READY` / `STATUS_DEVICE_DATA_ERROR`，快照比较排除项用两份开发板快照核对）、组 `HRX-CAP-CTRL-HPD`（5V 去抖的 7 次与 6 次边界）、组 `HRX-CAP-AVS-FLT`（过滤器的模式表与交集：EDID 两档 13 与 15 个模式、帧间隔的 ±0.5% 容差、`biSizeImage` 与交集判定，真实输入是开发板实测的 1080p 与 720p 读数解码出的信号描述）、组 `HRX-CAP-AVS-PIN`（引脚处理函数的判定：输入画面能否交出——未锁定、锁定不足 1 秒与不受支持的位深交黑帧，一个领先边沿的处置——"可能不完整"与锁定不足 1 秒的归还计丢帧、可交出的转换、节拍残留不闪黑，行距按 `lSurfacePitch` 取绝对值，代号变化的判定；真实输入同上）与组 `HRX-CAP-CTRL-EDID`（两档 EDID 的生成，另编译 `driver/dispout_edid.c`，用 `RkgDispEdidParseEx` 解析核对），与运行脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[ACPI 表](../../../install/acpi/README.md)（`INS-ACPI`）
被依赖：无
<!-- docs-tree:deps:end -->

- 依赖测试 ACPI 表中的 `HRX0` 节点，见 [HDMI 接收控制器的设计](../controller/design.md#HRX-CAP-CTRL-ACPI%20ACPI%20节点)。

## 本目录的文件

- [design.md](design.md)：驱动的骨架与生命周期、资源与映射、日志、INF 与类别、数据范围、引脚状态与处理函数、时间戳、属性与诊断属性集、`hrxdiag` 命令、并发、设计选择。
- [reference.md](reference.md)：私有诊断属性集与结构布局、`hrxdiag` 命令、日志行与落盘、注册表开关。
- [platform.md](platform.md)：AVStream、相机框架与 OBS 中本模块用到的规则，逐条标出处。
- [testing.md](testing.md)：主机单测、开发板测试与验证记录。
