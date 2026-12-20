# MCU 启动与全局接口的排障

本文件按日志现象检查启动、配置应答与 PING 的问题。下面每一行的检查方法都用 `gpudiag.ps1` 读寄存器或看驱动日志。

- 文档号：`KMD-FW-BOOT`。

## 启动失败

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `fw: Failed to boot MCU (status=disabled) within 1000 ms` | MCU 没有运行：段内容、AS0 页表或向量表不对 | 看同一段日志里的 `fw: sec<k>` 行与 AS0 使能结果；读 `MCU_STATUS` 与 AS0 的 `FAULTSTATUS` | 重启设备重走装载；反复出现时对照镜像的段表（见[固件地址空间](../address-space/README.md)） |
| `fw: Failed to boot MCU (status=enabled) within 1000 ms`，其后 `fault state … no page fault and no bus fault` | MCU 已运行，但没有发出全局接口事件。开发板实测的三次这种失败都有同一前提：上一个适配器上下文里显示 IOMMU 组 0 停在越界读的页错误态，随后在停机交回时被强制复位或停顿失败。详见下一节 | 看同一次失败的三行现场：`fw: fault state after a failed FW_START`、`fw: vop_mmu link: …` 与 `fw: AS0 page table check (CPU side)`。关联行里 `last handback force reset mask` 不为 0 就是这一前提（掩码是交回时被强制复位的那几组）；为 0 而仍有 `Page fault` 时按 GPU 一侧查。`MMU RAWSTAT 00010000` 是 AS0 命令完成，不是故障 | 整机重启开发板。根因的修法在显示侧：交回之前把出错的 IOVA 指到哑页再发命令 5（排空），见下一节 |
| `fw: GPU bus fault on the MCU address space after a failed FW_START` | MCU 访问内存时总线返回错误：映射指向的物理地址不可访问 | 看 `fault state` 行的 `GPU_FAULTSTATUS` 与 `addr`，以及页表核对行 | 驱动先关 AS0 再停 MCU；重复出现时核对池的物理地址范围 |
| `fw: Failed to boot MCU (status=halt)` | MCU 停在 HALT：上一次停机没走完 `MCU_CONTROL = DISABLE` | 读 `MCU_STATUS` 与 `MCU_CONTROL`；看日志里有没有 `mcu: MCU_CONTROL = DISABLE done` | 写 `MCU_CONTROL = DISABLE` 等 `DISABLED` 后再启动（`GpuMcuHaltAndDisable` 已经这样收尾） |
| `fw: Failed to boot MCU (status=fatal)` | 固件 panic | 读 output 区 `halt_status`（`0x4E` 为 panic、`0x4F` 为看门狗）与应用层日志 | 换回配套固件镜像；看[固件读取与解析](../loading/README.md) |
| `glb: Firmware version is 0. Firmware may have failed to boot` | 固件没写控制区，通常等同于没启动 | 读共享段偏移 0 的第一个字 | 同上两条；这一行往往与前一条同时出现 |
| `glb: control area rejected: %s (CSG %d, CS %d)` | 共享段布局与驱动预期不符：`input_va`/`output_va` 越界或各级字段不一致 | 用 `mcu 0x04000000 64` 读控制区，比对 `input_va`、`output_va`、`group_num`、`group_stride` | 换回配套固件镜像；改驱动前先确认镜像（见[固件地址空间](../address-space/README.md)） |
| `glb: interface version %08x, expected %08x` | 固件接口版本变了 | 看日志里的两个值 | 改 `CSF_IFACE_VERSION_EXPECTED` 并复核新增字段，属于代码改动 |

## 固件启动超时且无故障位的前提

本节说明上表 `status=enabled` 一行的前提、检查方法与处理。

### 现象

开发板实测的三次失败，读数相同：

| 读数 | 取值 |
|---|---|
| `MCU_STATUS` | 1（enabled） |
| `GPU_STATUS` | `00000001` |
| `MMU RAWSTAT` | `00010000`（AS0 命令完成，不是故障） |
| `GPU_FAULTSTATUS`、AS0 `FAULTSTATUS` | 0：无页错误、无总线错误 |
| 控制区 `version` | 0：固件没有执行到写接口版本的一步 |
| AS0 页表核对 | 入口段与共享段都是 `match` |
| 失败之后的清缓存 | 100 ms 超时（三次中的一次有这一读数） |

读法：MCU 已在运行，但它发出的取指与访存没有返回 [推断]。

### 已判定

- 失败的共同前提：上一个适配器上下文里，显示 IOMMU 组 0 停在越界读的页错误态，之后停机交回时该组被强制复位或停顿失败。开发板实测三次失败三次。
- 组 0 进入这种状态的过程：AFBC 窗口仍在扫描光圈段的缓冲时，系统撤下了该缓冲的映射。表项改指哑页之后，AFBC 解码器从哑页读超块头，拼出光圈之外的地址。开发板实测的三次中，两次发生在整卡复位返回之后 3～8 ms，一次发生在可见性关闭之后，因此整卡复位本身不是必要条件。
- 组 1 的强制复位不影响固件启动：开发板实测组 1 页错误被强制复位之后，下一次固件启动成功。
- 不是概率性失败：没有这一前提的重启 GPU 设备，开发板实测 13 次全部成功。
- 不是固件段内容残留：新的适配器上下文每次都是冷启动，见[设计 › 段内容与冷启动](design.md#段内容与冷启动)。失败的那次启动与成功的启动相比，装载日志去掉时间戳与指针后逐行相同，直到 `MCU_CONTROL = AUTO` 为止。
- 软复位不能清除这一状态：上电时电源域已开着、软复位读到 `CLEAN` 之后，固件启动仍然失败（开发板实测）。
- 排空收工、不强制复位也不够（开发板实测 30.0.1207.1129，`DSP-MPO-YUV:caps-rgb` 重启 GPU 设备）：交回前组 0 是 `0x0000032b`（分页开、页错误进行中、写、bus id `0x0c`，IOVA 0，不是 AFBC 读），`handback drain: grp0 drained after 1 round(s) and 1 table write(s)`、`force reset mask 0x0`，GPU 电源域从断电干净上电，下一次固件启动照样同一现场失败。那次停机先断 GPU 电源域（`quiesce`，6420.90 s），420 ms 之后显示交回才排空（6421.32 s）；接管在 GPU 上电之前 250 ms 已重新打开分页，所以"GPU 上电时 VOP 按物理地址扫描"不是前提。同一天 `record-hwenc` 那次失败的关联行读回的上一次交回也是 `0x32b`、IOVA 0、掩码 0。
- 未判定的是"GPU 断电那一刻有组带着页错误"是否就是前提：交回记录只有交回那一刻的读数。版本 2 的交回记录与 `vopmmu: at the GPU power-off` 一行补上断电那一刻的读数，下一次复现时看 `fw: vop_mmu power order 2/3`。

### 可能的原因

组 0 有一笔 AFBC 读停在显示 IOMMU 的页错误里。GPU 断电、组 0 被强制复位之后，这笔读在 SoC 互连上没有完成；GPU 再上电时，它的访存通路被占住 [推断]。依据：GPU 在组 0 页错误期间仍然正常运行（开发板实测 23 s 与 90 s），失败都出现在"GPU 断电 → 组 0 强制复位或停顿失败 → GPU 上电"之后。

### 本机参考查不到

- RK3588 的显示与 GPU 在互连上是否共用读通路。
- 显示 IOMMU 强制复位对挂起事务的处置。主线驱动的 `rk_iommu_force_reset` 只写 `FORCE_RESET` 命令并等复位完成，没有处理挂起事务的步骤 [参考: ext-src/linux-mainline-video/drivers/iommu/rockchip-iommu.c:510-541]。

因此，GPU 一侧不加规避；显示侧改的是交回之前的那一步：停机交回时先把出错的 IOVA 指到哑页、发命令 5，让挂起的读做完，排空收工的组不再强制复位（`driver/vopmmu_calc.c` 的 `RkgVopMmuDrainGroup`，见[光圈段的排障 › 排空](../../memory/scanout-segment/design.md#排空把出错的-iova-指到哑页再发命令-5)）。运行期也做同一件事：ISR 在目录项无效的地址上把该目录项改指哑页表，组不再带着页错误跑上几分钟。携带未完成读的强制复位这条路径保留为排空失败之后的兜底。

### 检查方法

失败时 `GpuFwStartFailReport` 写三行现场（另有接在中间那行之后的三行位读法，见下）。第一行是故障位判读，最后一行是 AS0 页表核对；中间那行 `fw: vop_mmu link:` 把显示 IOMMU 的两端写进同一行，先看它：

| 字段 | 含义 |
|---|---|
| `last handback force reset mask 0x…` | 上一次停机交回时被强制复位的组（bit0 组 0、bit1 组 1）。不为 0 就是本节这一前提；为 0 说明交回时排空收工、没有组带着页错误被复位 |
| `grp0 status 0x…, grp1 status 0x…`（掩码之后那一组） | 交回时两组最后的 `STATUS`：强制复位的组取复位前那一刻的读数，例如 `0x0000020b`（分页开、页错误进行中）；干净交回是 `0x00000018` |
| `fault iova 0x… in grpN` | 交回前最后一次页错误的 IOVA 与组号；交回时没有页错误为 0 |
| `now grp0 status 0x…, grp1 status 0x… (registers mapped\|no vop_mmu window mapped)` | 失败这一刻两组 `vop_mmu` 的 `STATUS` 即时读数 |
| `PMU 0x118 … (GPU ack bit0 N, VOP bits 13:14 N), PMU 0x120 … (GPU idle bit0 N, VOP bits 13:14 N)` | PMU 的总线空闲应答与空闲状态原值，另解出 GPU（bit0）与 VOP（bit 13、14）那几位 |

紧接着的三行 `fw: vop_mmu power order 1/3`～`3/3` 把上一行的十六进制写成位（`paging`、`idle`、`replay empty`，页错误进行中时是 `fault write|read 0x<iova> bus 0x<id>`，否则 `no fault`），并补上先后：

| 行 | 看什么 |
|---|---|
| `1/3: last handback (…, record version N, force reset mask 0x…)` | 交回那一刻两组的位。`fault iova 0x00000000` 是 IOVA 0 的页错误还是没有页错误，看组 0 有没有 `fault` |
| `2/3: GPU power domain before that handback: cut, at the cut …` | 交回之前 GPU 电源域被断电、断电那一刻两组的位；`fault mask` 不为 0（行尾 `a group held a faulted access across the cut`）就是"GPU 带着显示 IOMMU 的页错误断电"。`on (…)` 说明交回时 GPU 没在驱动断的电里；`not recorded (a version 1 record …)` 是升级之前那一版写的记录 |
| `3/3: now …; last GPU power-off in this image: …` | 此刻两组的位；TDR 里电源域循环过一次时，后半是那一次断电那一刻的位 |

判读：下一次复现时 `2/3` 的 `fault mask` 为 0，则"断电时带着页错误"这一前提被否定，转查 GPU 一侧；成功的重启里 `vopmmu: at the GPU power-off` 一行也带着页错误（`W`），则这一前提不充分。

这一行的交回读数从哪来：停机交回的收尾把记录写进该设备硬件键下的一个易失子键 `RkgVopMmuHandback`，值名 `Last`，`REG_BINARY` 64 字节（版本 2；升级之前写的 40 字节版本 1 照样读回，按固定字节序打包，见[光圈段的设计 › 交回记录的持久化](../../memory/scanout-segment/design.md)）；固件启动失败时先读回这份，读不到才用这份映像里记的那份。只放在适配器上下文里不够，是因为 PnP 重启 GPU 设备会让驱动映像重载（内核日志里能看到重新装载与 `DxgkInitialize` 的行），文件级的静态变量随之清零，重启之后那一行就写不出任何读数。标为易失是为了整机重启之后不留：它要跨的是映像重载，不是重启。写不进去时另有一行 `W vopmmu: the handback record was NOT written to the device key (subkey … value … REG_BINARY 64 bytes): status 0x…`，此后重启之后的关联行退回"没有交回记录"。读不回来也一样有一行 `W vopmmu: the handback record was NOT read back: …`，括号里是原因（记录为空、字节数不够、标识不对、版本不认识、长度项不对、类型不是 `REG_BINARY`、`ZwQueryValueKey` 失败、子键打不开、不在 `PASSIVE`）与标识、版本、长度、类型、字节数、状态码的实际取值——这一行说明设备键里其实有值、只是没读成，别当成"本次开机没有交还过"；子键打不开那一行的原因写在括号外（`the device key could not be opened` … `status 0x…`），按"读不到存储"处理。用配置管理器接口写自己的设备键是驱动行为，不需要手工改注册表。

在没有关联行之前，只能在上一次运行的日志里找下面三行。出现其中任一行，即属于这一前提：

| 日志行 | 含义 |
|---|---|
| `W vopmmu: grp0 fault: … last iova 0x… (read access), outside every mapped interval … the directory entry of that iova was pointed at the dummy page table N time(s)` | 组 0 有窗口读了映射区间之外的 IOVA。开发板实测的 IOVA 都是 `0xa4…` 或 `0xa5…`。行尾的次数为 0 说明 ISR 没有写表（地址在光圈、自管区或恒等窗口里） |
| `I vopmmu: handback drain: grp0 drained after …` / `W vopmmu: handback drain: grp0 still in the page fault state after …` | 交回时排空收工 / 没收工。收工的那一次不会再有强制复位 |
| `W vopmmu: grp0 active fault (status 0x0000020b) cleared by force reset during handback after stall timed out (drain: …)` | 停机交回时排空没成，组 0 由强制复位清零；行里的括号是排空的最后读数 |
| `E vopmmu: handback: paging off failed at grp0 step …` | 停机交回时关闭组 0 的分页失败，下一次接管强制复位 |

### 处理

1. 整机重启开发板。重启 GPU 设备与软复位都不能清除这一状态。
2. 查明组 0 为什么在撤下映射时仍在扫描。根因的修法在显示侧：整卡复位返回之前，以及可见性关闭与平面全关时，关掉扫描光圈段缓冲的窗口并等关窗锁存。判读与日志行见[光圈段的排障](../../memory/scanout-segment/troubleshooting.md)中以"整卡复位（`ResetFromTimeout -> 0x00000000`）之后数毫秒内"开头的一行。
3. 交回路径与运行期现在的做法：交回时把出错的 IOVA 指到哑页、发命令 5，排空收工的组不强制复位；运行期在 ISR 里对目录项无效的地址做同一件事。原先预期修复之后这一节的现场只出现在排空失败（`vopmmu: handback drain: … still in the page fault state`）的那一次；开发板实测排空收工、掩码 0 之后仍见到同一现场（见"已判定"末两条），这一预期不成立。排空失败时按关联行里的排空读数查为什么那一笔没有被指到哑页；排空收工仍失败时看 `fw: vop_mmu power order 2/3` 判"GPU 断电时带着页错误"这一前提。

## 配置应答与 PING

| 现象 | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `glb: CFG request NOT acked: req … ack … (by poll)` | 固件没处理 CFG 请求，或门铃寄存器没生效 | 看 `req` 与 `ack` 的差位；确认 `glb: events` 行有没有应答过 `GLB_IDLE` | 等下一次 bringup；看导出的控制区与 `req`/`ack`，判断是门铃寄存器还是固件侧问题 |
| `ping: req … ack …, TIMEOUT after … us (by poll)` | 固件停止响应，或此刻引擎状态不对 | 读 `MCU_STATUS` 与 `halt_status`；看 CSG/CS 的 ack | 用 `engine fault <reason>` 让复位接手（见[固件重载](../reload/README.md)） |
| `watchdog: ping req … ack …, TIMEOUT …` | 同上，看门狗判固件无响应 | 看其后是否出现 `watchdog: FW ping timeout` 与复位记录 | 同上；复位失败进入 `BROKEN` 时只能重启设备或系统 |
| `stage 0 operation refused: render engine is running (ENGINE_CTL STOP first)` | `PING`、`WRITE_REG` 一类码在引擎非 `OFF` 时被拒 | 看 `engine info` 的引擎状态 | 先 `gpudiag.ps1 engine stop`，再发 PING |
| `op fw start -> status 0xc00000bb` | WDDM 版把固件生命周期码退役了，恒返回"不支持" | 看命令回执的提示 | 用 `pnputil /restart-device` 或 `gpudiag.ps1 bringup`，不要用 `fw start` |

- 现场统一由 `GpuDumpState` 导出，参数名分别是 `cfg ack timeout`、`ping timeout`、`watchdog ping timeout`、`mcu boot`、`mcu halt/disable`。
- 启动失败的现场包含三组 `RAWSTAT`（MMU 那组在行末拆成 `mmu pagefault-as`/`done-as`，`done-as 0x00ff` 只是 8 个 AS 的命令都做完了）、`AS_FAULTSTATUS`/`FAULTADDRESS` 与 `MCU_STATUS`，另有故障位判读与 AS0 页表核对各一行，写法见[设计 › 启动失败的现场判读](design.md#启动失败的现场判读)。
