# 启动、停止与撤销的测试

- 文档号：`KMD-LC-START`。

## 单元测试

生命周期 DDI 本身没有主机单测，启动、停止与撤销只能上板测。

`AddDevice` 登记的核心文件调上层的表（`RKG_CORE_HOOKS`，见 [design.md](design.md) 的"核心文件调上层的表"）由 kshim 的 `test_kmd_disp` 覆盖（`pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_disp`）：

| 用例 | 核什么 |
|---|---|
| `core-hooks-table` | 经 `KmdDevAdd` 建的设备上 `Dev->CoreHooks` 非空，每一项按名字就是原来点名调用的那个函数 |
| `core-hooks-route` | 把 `Dev->CoreHooks` 换成记录表（转调原表）：建标准分配经 `VopReady` 读就绪位；描述标准分配经 `DispRotation` 恰好一次、旋转 -1、不经 `DispRefreshRate`；描述 UMD 共享表面经 `DispRefreshRate` 恰好一次、实参是 `(Dev->Disp, 宽, 高)`、回的就是它的返回值；登记过的 `'DBLT'` 记录经 `RkgHwqExecGdiRecord`（持 `PagingLock`）交 `DispBltExec` 恰好一次（记录表只记不转调），栅栏号与交来的记录都对，同一条记录再来（magic 已清）不再交；完成上报节点 0 不查节点表、节点 1 经 `VidNodeTable` 查一次，完成值落在节点表指向的引擎上 |

残留状态恢复的复位后核对是纯函数（`driver/startleft.h` 的 `RkgStartLeftCheck` 与 `RkgStartLeftName`），由 `test\run-core.ps1` 的 `hosttest_core` 一组 `KMD-LC-START start leftover check` 覆盖：

| 输入（`MCU_STATUS`、`GPU_STATUS`） | 来源 | 期望 |
|---|---|---|
| `0`、`0x00000000` | 开发板实测：`BROKEN` 之后的重启，`power on: HwState ON (MCU_STATUS 0)` 与 `soft reset … status 00000000` | `CLEAN` |
| `1`、`0x00000001` | 开发板实测：`dump (mcu boot): MCU_STATUS=1 … GPU_STATUS=00000001` | `MCU_NOT_DISABLED` |
| `0`、`0x00000001` | 构造 | `GPU_ACTIVE` |
| `2`、`0x00000000`；`3`、`0x00000000` | 构造（HALT、FATAL） | `MCU_NOT_DISABLED` |
| `0`、`0x00000002` | 构造（只有 `PWR_ACTIVE`） | `CLEAN`：只看 bit0 |
| `1`、`0`；`0xFFFFFFFF`、`0`；`0`、`0xFFFFFFFE` | 构造 | `MCU_NOT_DISABLED`、`MCU_NOT_DISABLED`、`CLEAN` |

另核对三个结论名非空、互不相同、全为可打印 ASCII，越界的结论回 `?`。

板上脚本 `tools/board/startfail.ps1` 的撤销错误判定（规则见下文"撤销错误的判定"）有自检，在电脑上运行，不访问设备与注册表：

```
pwsh -NoProfile -File tools\board\startfail.ps1 -SelfTest
```

末行 `RESULT pass=5 fail=0`。用例的日志行都是开发板实测原文：

| 用例 | 输入 | 期望 |
|---|---|---|
| `vop2-timeout-broken`、`vop2-timeout-plain` | `W disp.vop2: layer order on port 0 (vp 2): … TIMEOUT waiting for it … waited 50000 us` 一行（`-Points 6 -Broken` 的注入段里唯一含大写 `TIMEOUT` 的显示行），带与不带 `-Broken` 各一次 | 0 条 |
| `mcu-disable-timeout`、`mcu-disable-timeout-broken` | `E mcu: MCU_CONTROL = DISABLE TIMEOUT, MCU_STATUS 1 (enabled)`（固件启动失败后停 MCU 超时），带与不带 `-Broken` 各一次 | 1 条 |
| `broken-expected-lines` | 同一次 `-Points 6 -Broken` 的注入行、`bringup … FAILED`、`gpu suspend: … reported as TIMEOUT`、`E BROKEN: …`、`W fw: BROKEN: …`、`W quiesce (…): BROKEN: nothing touched` 与上面的 vop2 一行，带 `-Broken` | 0 条 |

取回的 `inject.log` 可以离线重算：加 `-ReplayLog <inject.log> -Points <点> [-Broken]`，逐行打印计入的行（`UNWIND-ERROR …`），末行 `REPLAY point=<点> injection_line=<行号> unwind_errors=<条数>`。

## 板上测试

工具是 `tools/board/startfail.ps1`，在开发板上用管理员身份的 pwsh 7 运行。它逐个注入点让启动失败，取回内核日志，核对撤销记录，再删掉开关、恢复设备、运行一次 kmtsmoke。

1. 安装含故障注入的驱动包。
2. 复制脚本到开发板。

   ```
   scp tools/board/startfail.ps1 <开发板>:C:/rock5t/tmp/startfail.ps1
   ```

3. 跑全部注入点。

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\startfail.ps1 -Smoke <包>\kmtsmoke-arm64.exe"
   ```

   结果：控制台与 `summary.txt` 每个点一行 `RESULT point=N failed_as_expected=1 problem=43 unwind_errors=0 recovered=1 smoke=PASS`，最后一行 `RESULT points=10 pass=10 fail=0`。
4. 读 `summary.txt` 判读。判据四条同时成立：`failed_as_expected=1`、`unwind_errors=0`、`recovered=1`、`smoke=PASS`。
5. 取回的内核日志按点核一遍：`inject.log` 里有注入行、`unwind after status …`、撤销行、`unwind done (… staging buffer freed)`，`recover.log` 里有 `start device: OK`。
6. 让最深的注入点连跑 5 轮，看池与线程计数回落。

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\startfail.ps1 -Smoke <包>\kmtsmoke-arm64.exe -Points 8 -Cycles 5 -Out C:\rock5t\tmp\startfail-p8"
   ```

7. 全部完成后跑回归脚本 `tools/run-stage2-t4b.ps1`，确认功能没有被撤销路径带坏。

### 撤销错误的判定

`unwind_errors` 是 `inject.log` 里注入行（含）之后、同时满足以下三条的行数，计入的行写进同目录的 `unwind-errors.txt`：

1. 行属于 GPU 启停与拆除路径：级别字母之后的模块前缀是下列之一，后接 `:` 或 ` (`。前缀取自驱动里这条路径实际写的日志串。

   | 前缀 | 写出的位置 |
   |---|---|
   | `start device`、`stop device`、`remove device`、`quiesce`、`bringup`、`BROKEN` | `driver/device.c`：启动失败的撤销（`start device: unwind …`）、停机与移除、`GpuQuiesce`；`driver/hw.c`：`GpuEnterBroken` |
   | `engine` | `driver/engine.c`：引擎强停 |
   | `mcu`、`glb`、`fw` | `driver/fw.c`、`driver/iface.c`：`GLB_HALT`、`MCU_CONTROL = DISABLE`、段与镜像副本的收回 |
   | `mmu`、`vm` | `driver/mmu.c`、`driver/vm.c`：AS0 置 `UNMAPPED`；清缓存超时行由 `driver/hw.c` 的 `GpuDevFlushCaches` 按调用方给的前缀写 |
   | `gpu suspend`、`gpu`、`l2` | `driver/hw.c`：L2 下电、软复位 |
   | `power off`、`power P<n>`、`power P<n> rollback` | `driver/hw.c`：PMU 下电序列与上电回退 |
   | `mem`、`video` | `driver/mem.c`：内存池；`driver/video_hw.c`：撤销前先下电的视频单元 |

2. 行是 `E` 级，或含大写的 `TIMEOUT`、`BROKEN`（区分大小写）。小写的 `timeout` 不算，例如调度线程启动行里的 `job timeout` 与 `-Broken` 注入行末尾的 `+ simulated teardown timeout`。
3. 行不是注入本身带来的失败行：`bringup (start device): FAILED`、`prepare hardware failed:`；`-Broken` 且该点会走到 L2 下电时，另外放过含 `BROKEN`、`reported as TIMEOUT`、`unwind done` 的行。

显示一侧的行（`disp.*`、`vopmmu` 等前缀）一律不计入。原因：撤销过程中交还显示时会写出这些子系统自己的等待结果，例如 `W disp.vop2: layer order on port 0 (vp 2): … TIMEOUT waiting for it … waited 50000 us`。这一行是另一个显示口的 `cfg_done` 等待超时，用 `pnputil /restart-device` 正常重启 GPU 设备 10 次时有 5 次出现，与 GPU 的撤销是否完成无关。GPU 撤销是否完成由上表各前缀的行判定。

> 注意：`StartFailAt` 留在注册表里时，GPU 设备每次启动都失败。脚本退出时会删掉它；脚本被强行结束或开发板蓝屏时手工删除。

> 警告：`-Broken` 让撤销进 `BROKEN`，每个点永久占用 4 MB 连续内存到重启。运行完先重启开发板，再做回归。

### 残留状态恢复

1. 普通重启：用 `pnputil /restart-device <实例>` 重启 GPU 设备 10 次。每次都有 `fw: MCU booted after`，问题码 0；没有 `start device: GPU power domain already on before power-on` 一行，没有 `E fw:`、`E BROKEN`。
2. 人为造出 `BROKEN` 再恢复：注入点 6 加 `0x100` 时，撤销中 MCU 已按 `GLB_HALT` 正常停下，只有 L2 下电被报成超时，电源域开着，可以安全造出。

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\startfail.ps1 -Smoke <包>\kmtsmoke-arm64.exe -Points 6 -Broken -Out C:\rock5t\tmp\startfail-broken6"
   ```

   - `summary.txt` 一行 `RESULT point=6 failed_as_expected=1 problem=43 unwind_errors=0 recovered=1 smoke=PASS … pass=1`，末行 `RESULT points=1 pass=1 fail=0`。
   - `inject.log` 有 `start device: fault injection StartFailAt 6 (after fw start)` 与 `E BROKEN: … reboot required`。
   - `recover.log` 依次有 `power P3: GPU domain already on`、`start device: GPU power domain already on before power-on …`、`gpu: soft reset (GPU_CMD 101) done`、`start device: leftover GPU state cleared: CLEAN …`、`fw: MCU booted after`、`start device: OK`。
   - 脚本只在注入那一段（`inject.log`）统计撤销错误，`recovered` 只看恢复那一段有没有 `start device: OK (` 与新的注入行；恢复路径的 `W` 行与 `I` 行落在 `recover.log`，不影响这两项判定。
   - 做完之后整机重启一次：`-Broken` 占用的 4 MB 连续内存只有重启才释放。
3. MCU 真的停不下的情形不能安全地人为造出，不作判据。遇到 `E BROKEN: MCU could not be stopped …` 之后的下一次启动，记下残留状态恢复的三行与 `bringup` 一行，不再重启 GPU 设备，整机重启。

### 开机时序（`start-timing`）

一整板重启一次，取这一次开机的内核日志，按行首 `[秒.微秒]` 判两段：

| 项 | 起 | 止 | 门槛 | 出处 |
|---|---|---|---|---|
| StartDevice | `I start device: rk3588gpu <版本> (WDDM` | `I start device: OK (rk3588gpu <版本>` | 200 ms | 产品指标 |
| GPU 引擎就绪 | 同一条 `start device` 首行 | `I engine: READY (gen 1)` | 80 ms | 同上（从 StartDevice 开始算） |

- 现状（普查 2.1 节的开发板开机日志）：StartDevice 515 ms；GPU 上电与引擎就绪排在显示接管与第二个口读 EDID 之后，引擎就绪在 StartDevice 开始后 286 ms。
- 改动之后（GPU 先上电）：GPU 上电与引擎就绪在显示接管之前（`device.c` 的 Bringup 与 `RkgDispStart` 次序），第二个口的锁相与读 EDID 交给热插拔线程，逐步同步落盘只在"上一次开机没走完上电链"时启用（`GpuLogPersistStep`）。两块切片只判时间，不判画面：第一个口的接管与第二个口的点亮仍由 `DSP-MON-HPD` 的 `ports` 切片判。
- 预算：5 分钟（一次整板重启、等 Windows 回来并取回本次开机的内核日志）。
- 读法的两个注意点：门槛在 `board-checks.psd1` 的 `MaxMs`，门槛出处写在同一条的 `Source`；日志不是本次开机（`KLOGR` 头不符）时判 INVALID，重跑一次。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/device.c` `gpu-win:driver/dispout_core.c` `gpu-win:driver/dispout_mode.c` `gpu-win:driver/dispout_hpd.c` `gpu-win:driver/dispout_child.c` `gpu-win:driver/dispout_vop2.c` `gpu-win:driver/vopmmu.c` `gpu-win:driver/video_hw.c` `gpu-win:driver/log.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `start-timing` | 切片 | `KMD-LC-START:start-timing` | `—` |
| `broken-recover` | 切片 | `KMD-LC-START:broken-recover` | `—` |

- `unit` 跑整份核心主机自测（生命周期 DDI 没有自己的主机单测，见上文"单元测试"）；其余节的失败同样让这一项不通过。
- `start-timing` 的门槛与出处见上一节；它需要装上驱动并整板重启，只有切片能判。
- `broken-recover` 是"残留状态恢复"的撤销进 BROKEN 一种：包根的 `startfail.ps1 -Points 6 -Broken` 让启动在注入点 6 失败、撤销按 L2 下电超时进 BROKEN（电源域开着），再删开关、恢复设备、跑一次 `kmtsmoke`。判脚本的点结论（问题码 43、撤销错误 0、恢复成功、`kmtsmoke` 通过）与收尾行（开关已删、设备 OK），内核日志的注入行、`BROKEN` 行、上电前电源域已开的一行与 `leftover GPU state cleared: CLEAN` 一行（在 `BROKEN` 之后）、固件启动与 `start device: OK`。BROKEN 永久占用 4 MB 连续内存，切片随后整板重启一次，判这次开机没有遗留的 `StartFailAt`、`kmtsmoke` 通过。期间 GPU 设备启动失败一次、恢复一次，整板重启一次。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-17 | 0.0.1017.851 | 10 个注入点逐个触发，撤销无错，设备恢复到 OK，kmtsmoke 通过 |
| 2026-10-17 | 0.0.1017.851 | 注入点 8 连跑 5 轮，非分页池与线程数量不随轮次增长 |
| 2026-10-17 | 0.0.1017.1041 | 10 个注入点复测通过 |

- 三轮都运行完并停在 `cleanup: StartFailAt present 0, device status OK` 这一行，没有蓝屏。
- `-Broken` 的模拟没有在开发板上运行过，`BROKEN` 分支的依据只有代码核对。
