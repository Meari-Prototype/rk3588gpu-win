# 温控降频的测试

本文件写温控降频的主机自测与开发板测试步骤、判据。调频的测试见[调频与调压的测试](../dvfs/testing.md)。

## 主机自测

温控的纯逻辑在 `driver/gputhermal.h`，不依赖 WDK 头，主机上直接编。

| 项 | 内容 |
|---|---|
| 组名 | `KMD-PWR-THERM thermal`，对应文档号 `KMD-PWR-THERM` |
| 覆盖 | `GpuThermalCodeValid`、`GpuThermalCodeToDeciC`、`GpuThermalTripPick`、`GpuThermalStep`、`GpuThermalOsPercent`、`GpuThermalOsCap`、`GpuThermalQiCheck`、`GpuDvfsFixedPick`；温度换算与调档、Windows 百分比与接口核对、两个上限的合成、固定档与温控的交接 |
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 判据 | 该节 `0 failed`，末行 `RESULT: PASS`，退出码 0，编译 0 警告 |

- 用例在 `TestGpuThermal` 里。码值表取 `platform.md` 的四个点：215 = −40 °C、285 = 25 °C、350 = 85 °C、395 = 125 °C。
- 插值取区间内与边界附近的点：216、250、300、349、351、375、394。取整方向与 Linux 相同（截断）。
- 有效性：215、285、395 有效；0、1、214、396、511 无效，换算回表两端。
- 降频温度：没有这个值取 85；50、85 保留；49 夹到 50、86 与 `0xFFFFFFFF` 夹到 85，夹取时标记。
- 升降档：85.0 °C 降一档、84.9 °C 保持、83.0 °C 保持、82.9 °C 升一档；降档到 198 为止，升档到注册表上限档为止；`GpuThermalTripC` 为 50 时阈值相应下移。
- 穷举：5 档温度上限 × 0～125.0 °C 的 1251 个步长 × 5 档注册表上限，结果都是档位表里的一档、不超过注册表上限，且每次只移动一档。
- 与选档的接口：86 °C、上限 594 时得到 396，100% 负载与稳定功耗状态都停在 396；`GpuDvfs` 为 0 的固定档模式由 `GpuDvfsFixedPick` 交接，温度上限档低于上限档、当前档高于它时换到温度上限档并置 `ThermalForced`，此后随温度上限档逐档升降；温度上限档不低于上限档且没有标志时不换档，工具经 0xE06 设定的档保持。当前档不高于温度上限档且没有标志时同样不换档（工具档 198、温度上限 396；工具档 297、上限 750、温度上限 594），不置标志；温度上限档低于工具档时照降并置标志。
- 恢复的终点：`GpuDvfsFixedPick` 的第 5 个参数是工具经 0xE06 设定的档，0 表示没有设定。设定了工具档时，温控降档之后回升到的是那一档而不是上限档：当前档 297、上限 594、温度上限回到 594、工具档 396 时得 396 并清标志（终点取上限档时是 594）；上限 750、温度上限回到 396、工具档 297 时得 297 并清标志；工具档高于上限档（工具档 750、CPLL 回退后的上限 594）时按 594 取终点；工具档低于当时的温度上限档（工具档 198、温度上限 396）时降到 198 并清标志。没有设定工具档时（第 5 个参数 0）恢复的终点仍是上限档。
- 穷举：5 个当前档 × 5 个上限档 × 5 个温度上限档 × 标志 × 6 种工具档（没有设定与五档）。带标志时结果等于 `min(温度上限档, 恢复终点)`，下一次的标志只在温度上限档同时低于上限档与恢复终点时置位；没有标志时结果不高于当前档。
- 工具档为 0 时与 `FixedPickOldRule` 逐项相同：该函数按原样冻结在用例文件里，同一组穷举逐项比对，不能复用待测函数生成期望值。
- 一段序列：工具档 396、上限 594，温度上限档依次 594、396、297、396、594，频率依次为 396、396、297、396、396（`FixedPickOldRule` 的最后两步是 594）。
- 开发板实测的升降档（上限 594，空闲）：门限 50 °C、GPU 通道 56.3 °C 时 594 → 396，57.3 °C 时 396 → 297；门限 60 °C、60.0 °C 时 594 → 396，57.3 °C 时 396 → 594。同一次运行的选档：没有工具档时固定档跟着降到 396、297 并置标志；工具档 396 时温度上限档降到 396 又升回 594，两次都不换档。
- 切片 `restore-level` 的 `restore` 一步在开发板空闲温度 56.3 °C 下应走出的序列：上限 594、工具档 396，门限 50 °C 三个周期、再回到缺省 85 °C 三个周期，每个周期先调温度上限档再选档。温度上限档依次 396、297、198、297、396、594，频率依次 396、297、198、297、396、396；`FixedPickOldRule` 的最后一步是 594。
- Windows 百分比：0、100 不夹取，101 与 `0xFFFFFFFF` 夹到 100 并标记。五个上限档分别核对临界百分比；非表内上限 600 MHz 先取 594 MHz。
- Windows 上限档穷举五个上限 × 0～100%：结果属于档位表、不超过上限档，并随百分比不减。上限 594 MHz 时，100% 为 594、67～99% 为 396、50～66% 为 297，其余为 198。
- 接口核对使用开发板实测的版本 1、大小 56；另核大小 64 可接受，版本 0、2 被拒绝，大小 55、0 与空缓冲被拒绝。版本 2 且空缓冲、大小 0 时，先判版本不符。
- 两个上限合成：温度上限 594 与 Windows 67% 得 396；温度上限 297 与 Windows 100% 得 297。固定档在 Windows 66% 时降到 297 并置标志，恢复 100% 后回到 594 并清标志。Windows 100% 与 CPLL 594 MHz 回退保持既有选档结果和固定档工具设定。
- `DSP-PROT-OPM qiname` 使用开发板实测 GUID `ecbe47a8-c498-4bb9-bd70-e867e0940d22`，核对名称 `thermal cooling`、原因 `provided` 与类别；本地 GUID 逐字段等于名表，24 个 GUID 两两不同。

## 开发板测试

### GPU 通道温控

准备：把 `$P` 设为 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`。停负载、改参数都用管理员窗口。

1. 装驱动包，重启设备。
2. 把降频温度设成 60 °C，再重启 GPU 设备以重读参数：

   ```
   reg add $P /v GpuThermalTripC /t REG_DWORD /d 60 /f
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

3. 在内核日志里找 `start device: thermal trip 60 C` 与 `thermal: TSADC` 两行。
4. 测试者拔下风扇插头（方法与风险见 `platform.md` 的"风扇"一节），同时运行 8 核 CPU 负载与 GPU 负载 `vkgfx.exe -s 2048 -t 600000`。
5. 温度升到 60 °C 后取连续多行 `thermal:` 与同一时段的 `clock switch:` 行。任何通道超过 85 °C 时立即停负载。
6. 停掉负载，取恢复期间的 `thermal:` 行。
7. 打开任务管理器，性能页的 GPU 一项应显示温度。
8. 测完删除 `GpuThermalTripC`、插回风扇插头、重启设备。

判据：

- 第 3 步两行都在：`thermal trip 60 C`，`thermal: TSADC 0xfec00000 ready (AUTO_CON … bit0 = 1, AUTO_SRC_CON … bit5 = 1)`，没有 `thermal: TSADC … check failed` 的 `W` 行。
- 降档：温度到 60 °C 后每秒一行 `thermal:`，`thermal cap` 依次降一档（594 → 396 → 297 → 198），最低停在 198，没有跳档。
- 每行 `clock switch:` 的目标不高于当时 `thermal:` 行的温度上限档。
- 恢复：停负载后温度降到 58 °C 以下，每秒一行 `thermal:`，每次升一档，最高回到 594 后不再升。
- 任务管理器显示的温度与最近一行 `thermal:` 的温度相差不超过 1 °C。
- 全程没有 `E` 行、没有复位、没有超时恢复。
- `GpuDvfs` 写 0 时温控仍然降档，判据同上；`GpuDvfs` 恢复为 1 后按负载调频与温控同时生效。

### Windows 温控区

本组使用 `\_TZ.TZG0` 与封装中心传感器，不运行 GPU 负载、不拔风扇插头。开发板实测 `ACPI\RKCP3004\0` 为 `Started`，驱动为 `rk3588tsadc.inf`；测试前确认传感器仍已启动。

1. 安装正常表并重启。GPU 设备应正常启动，`TZG0` 与 `TZ00` 的设备状态应为 `OK`，WMI `MSAcpi_ThermalZoneTemperature` 应列出两个区。

   ```powershell
   Get-PnpDevice -Class ThermalZone
   ```

   内核日志应有成功查询，且没有紧接的 `W ddi: QueryInterface` 或散热接口的 `W` 行：

   ```text
   I ddi: QueryInterface {ecbe47a8-c498-4bb9-bd70-e867e0940d22} (thermal cooling) version 1 size 56 uid 0xffffffff -> 0x00000000
   ```

   桌面空闲时应无 `I thermal: Windows passive cooling`。没有查询行时，记录 `ACPI\RKCP3004\0` 与 `TZG0` 的状态，查明系统要求后再决定处理，不重复换包测试。

2. 重启 GPU 设备一次。成功查询应再次出现，桌面恢复且不蓝屏。

   ```powershell
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

3. 按 [ACPI 表的换表步骤](../../../install/acpi/README.md#换表) 安装测试表 `ACPITABL-tztest.DAT`，设 `GpuDvfs` 为 0、保持上限 594 MHz，重启后运行 8 核 CPU 负载约 2 分钟。

   判据：封装温度比初始值高 3 °C 后，出现 Windows 上限档降低的 `I thermal: Windows passive cooling`；同一时段固定档的 `clock switch` 目标不高于新上限。停止负载、温度回落后，百分比回到 100，Windows 上限与固定档都回到 594 MHz。

   记录每次百分比及对应温度、日志时间间隔，用于核对 `_TC1`、`_TC2` 和降频公式的温度单位。该组没有可见测试画面。

   > 警告：任一通道超过 85 °C 时立即停止负载。

4. 换回正常表、删除 `GpuDvfs` 并重启。成功接口查询应再次出现。

### 温控降档后的恢复终点（切片 `restore-level`）

切片在开发板上自动运行，不加负载、不加热、不拔风扇插头、不需要人在场，约半分钟。诊断类切片：开关在运行中改，不重启 GPU 设备（选档线程每 1 s 重读 `GpuThermalTripC` 与 `GpuDvfs`）。组首写 `GpuDvfs` = 0（固定档，组末运行器还原）。

原理：温度上限档由降频温度推动，不必让温度本身变化。`GpuThermalTripC` 写成 50（开关的下限）时，只要 GPU 通道的空闲温度不低于 50 °C，温度上限档就每 1 s 降一档；删去这个值（回到缺省 85 °C），它每 1 s 升一档，回到上限档为止。开发板实测空闲温度 56.3～57.3 °C，不加负载就够。用负载升温的做法不可靠：开发板上 8 核 CPU 负载加 `vkgfx.exe` 运行约三分钟，GPU 忙比例只有 0%～1%，GPU 通道最高 60.0 °C，温度上限档只降了一档，没有降到工具档以下。

档位不写死：`tiers` 一步读驱动写出的前两行降档行，第一行的起点是上限档、终点是它下面一档，第二行的终点再下一档，即驱动档位表里上限档往下的三档（上限 594 MHz 时是 594、396、297，上限 750 MHz 时是 750、594、396）。下文记作 `<a>`、`<b>`、`<c>`；工具档取 `<b>`。

等待都按条件：每 0.5 s 读一次标记之后的内核日志，看到要等的行就往下走；次数上限只用于判超时，超时写一行 `<原因>-TIMEOUT`（等待的对象与模式）并结束这一步。

1. `tiers`：`kmtprobe clock 0` 清掉上一次运行可能留下的工具档（Escape 0xE06 的入参 0 清除设定，不换档），写 `TIER clock 0 exit=<退出码>`。删去 `GpuThermalTripC`，等温度上限档停稳：连续 3 s 没有新的 `thermal cap` 行，最多 15 s（`SETTLE-TIMEOUT`）。记下日志长度，写 `GpuThermalTripC` = 50，等两行 `thermal: GPU <t> C, trip 50 C: thermal cap <a> -> <b> MHz (step down)` 与 `… <b> -> <c> …`，最多 10 s（`IDLE-TIMEOUT`）；写出 `THERMAL idle=<t> trip=50`、`TIERS walk=<a>,<b>,<c>` 与 `TIERS upper=<a> tool=<b> below=<c>`。再删去门限，等 `thermal cap … -> <a> MHz (step up)`，最多 10 s（`STEP-UP-TIMEOUT`）。
2. `restore`：取上一步的 `TIERS walk`（运行器的 Capture）；取不到时写 `NO-TIERS`。`kmtprobe clock <b>` 设定工具档，写 `TIER clock <b> exit=<退出码>`，等 `clock switch: … -> <b> MHz`（`TOOL-TIMEOUT`）。写 `GpuThermalTripC` = 50：温度上限档 `<a> -> <b>` 时不换档（当前档不高于它），`<b> -> <c>` 时固定档跟着降到 `<c>` 并置强制标志；等后一行与 `clock switch: <b> -> <c> MHz`（`DOWN-TIMEOUT`）。删去门限：温度上限档逐档升回，`<c> -> <b>` 时固定档回到工具档 `<b>` 并清标志，`<b> -> <a>` 时不换档；等后一行（`UP-TIMEOUT`）。最后 `kmtprobe clock 0` 清除工具档，驱动写 `escape gpu_clock: tool setting cleared, … (now <档> MHz)`（`CLEAR-TIMEOUT`）；本步写 `TIER clock 0 exit=<退出码>` 与 `RECOVER step-up lines: first=<True|False> upper=True now=<档>`。
3. `cleanup`：无条件运行。`kmtprobe clock 0`；删去 `GpuThermalTripC` 与 `GpuDvfs`，各读回一次。写 `CLEANUP clock 0 exit=<退出码>`、`CLEANUP GpuThermalTripC deleted`、`CLEANUP GpuDvfs deleted`。
4. `state`：GPU 设备的问题码、状态与驱动版本。

`tiers` 与 `restore` 失败时在各自的 `finally` 里删去门限，缺省 85 °C 在下一个 1 s 重读时生效。

判据共 26 条，另有 1 条只记录 `THERMAL` 与 `TIERS` 行；`<a>`、`<b>`、`<c>` 取自 `TIERS upper=<a> tool=<b> below=<c>` 一行：

- `tiers` 的输出：`TIER clock 0 exit=0`；`THERMAL idle=<t> trip=50`；没有 `SETTLE-TIMEOUT`、`IDLE-TIMEOUT`、`STEP-UP-TIMEOUT`。
- `tiers` 的内核日志：`GpuThermalTripC … -> 50 C` 与 `50 -> … C` 两行；`trip 50 C: thermal cap <a> -> <b> MHz (step down)` 与 `trip 50 C: thermal cap <b> -> <c> MHz (step down)`；升回 `<a>` 的 `(step up)` 一行。
- `restore` 的内核日志：`clock switch: … -> <b> MHz`；`trip 50 C: thermal cap <a> -> <b> MHz (step down)`；`thermal cap <b> -> <c> MHz (step down)` 与 `clock switch: <b> -> <c> MHz`；`thermal cap <c> -> <b> MHz (step up)` 与 `clock switch: <c> -> <b> MHz`；`thermal cap <b> -> <a> MHz (step up)`；整个窗口里没有换到 `<a>` 的 `clock switch` 行；清除工具档那一行是 `now <b> MHz`。
- `restore` 的输出：`TIER clock <b> exit=0`、`TIER clock 0 exit=0`；没有超时行与 `NO-TIERS`；`RECOVER step-up lines: first=True upper=True now=<b>`。
- `cleanup` 的三行收尾都在。

恢复终点取上限档的旧规则在 `<b> -> <a>` 那一周期换到 `<a>`："没有换到 `<a>`"、清除行的 `now` 与 `RECOVER` 一行这三条判 FAIL。空闲温度低于 50 °C 时温度上限档不动，`tiers` 写 `IDLE-TIMEOUT` 并判 FAIL：这块板在这个温度下无法运行本切片，结果不说明驱动有错。

耗时：两趟降档与升档每趟至多五档、每档 1 s，加 3 s 的停稳与四次 `kmtprobe`，约 30 s；切片预算 90 s，含四步的启动与取日志，尚未在开发板上实测。运行器被强制结束时各步的 `finally` 不执行，`GpuThermalTripC` 可能留在板上（50）；下一次运行的 `tiers` 第一件事就是删去它。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-03 | 0.0.1103.1343 | 开发板，风扇插头未拔（风扇在 85 °C 前不转），`GpuThermalTripC` = 75（空闲时 GPU 已是 68～69 °C，高于 60 °C）：8 核 CPU 与 GPU 负载下 `thermal: GPU 75.7 C, trip 75 C` 起 594 → 396 → 297 → 198 MHz 逐档降；停负载后 `GPU 72.0 C` 起 198 → 297 → 396 → 594 MHz 每秒升一档，到 594 后不再升；系统温度区最高 78.6 °C；任务管理器 71 °C，驱动紧接着读到 71.1 °C；`E` 行 0、`tdr:` 行 0。`GpuDvfs` = 0 的一轮未做 |
| 2026-11-06 | 30.0.1106.2006 | 测试温控区 `TZG0` 生效，`MSAcpi_ThermalZoneTemperature` 读到 3232（50 °C）。系统查询散热接口 `{ecbe47a8-c498-4bb9-bd70-e867e0940d22}`（version 1、size 56），驱动返回 `0xc00000bb`，紧接的 `W` 行是失败 DDI 的通用记录。 |
| 2026-11-22 | 30.0.1122.846 | 开发板测试 1～4 全部满足，风扇插头未拔，没有可见画面。1：缺省表开机 5.5 s 时 `QueryInterface {ecbe47a8-…} (thermal cooling) version 1 size 56 … -> 0x00000000`，没有散热接口的 `W` 行；`ACPI\THERMALZONE\TZG0` 与 `TZ00` 都是 `OK`（`Get-PnpDevice -Class ThermalZone` 列不出，按实例号查到），`TZG0` 的 `_PSV` 3582、`_TC1` 2、`_TC2` 3、`_TSP` 10；空闲时没有 Windows 降档行。2：重启 GPU 设备后查询再次成功，`E` 行 0，桌面恢复。3：测试表锁存的触发点为 3316（58.4 °C）；空闲桌面开机约 12 s 就越过，负载前已有 33 行 Windows 降档行。8 核 CPU 负载 120 s，`TZG0` 最高 60.1 °C、`TZ00` 61.1 °C；Windows 上限档 594 → 396 → 297 → 198 MHz，百分比最低到 0%，降温后约 11 s 回到 100%、594 MHz；12 行 `clock switch` 的目标都不高于当时的 Windows 上限档，`E` 行 0、`tdr:` 行 0。百分比按整 K 计算：高出触发点 1.7 °C 时每秒降约 5%，低出 3.8 °C 时每秒升约 11%。4：换回缺省表、删除 `GpuDvfs` 后查询再次成功 |
| 2026-12-22 | 30.26.1222.1355 | 开发板，Windows 26300.10251（`dxgkrnl.sys`、`D3D12Core.dll` 10.0.26100.10248），按切片 `restore-level` 的步骤直接运行（未经上板队列）：空闲 53.6 °C，`GpuThermalTripC` 写 50 后上限逐档 594 → 396 → 297 MHz，删值后每秒一档回到 594 MHz；工具设 396 MHz、触发降档再恢复，清除工具设定时读数为 396 MHz。内核日志 E 行 0，`GpuDvfs` 与 `GpuThermalTripC` 已恢复为不存在。未施加负载，也未验证 85 °C 门限在实际高温下的动作；未测试系统温控区（`ACPI\RKCP3004\0` 没有驱动） |
