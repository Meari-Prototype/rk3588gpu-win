# 内核态 CPU 事件的测试

- 文档号：`KMD-UAPI-CPUEV`。

本文件写电脑上的自测、开发板上 `kmtprobe cpuevent` 的各步判据与验证记录。接口与判定次序见 [reference.md](reference.md)，系统侧的调用条件见 [platform.md](platform.md)，工具的使用方法见[内核测试工具](../../../testing/board/kmt-tools/README.md)。

## 电脑上的自测

| 命令 | 覆盖什么 | 判据 |
|---|---|---|
| `pwsh -NoProfile -File test\run-core.ps1` | `hosttest_core` 的 `KMD-UAPI-CPUEV` 一组：建对象判定 `RkgCpuevCreateVerdict`（`Flags` × 设备 × `hDxgCpuEvent` 共 16 格）、用途判定 `RkgCpuEvUsageVerdict`（`Usage[0]` × `Usage[2]～Usage[7]`）、长度与类型判定、待报环的合并 `RkgCpuEvRingMerge`（已被覆盖的不入环：同进程同组的组故障、反复的复位、满环时的重复页错误；不同组号、不同目标、不同种类各占一格；满环收缩为 {种类并集, 全部, 任意组}，之后同种类不再入环、新种类追加）、对象与事件的匹配 `RkgCpuEvMatch`（216 格，另有收缩项的任意组放过组过滤、并集种类按任一位匹配）、原因名 | 末行 `SELFTEST-CORE: PASS` |
| `pwsh -NoProfile -File tools\build-kmtprobe.ps1` | `tools/kmtprobe.c` 的 `cpuevent` 子命令与它的 Escape 打包 | 末行 `BUILD-KMTPROBE: OK`，两个架构各 `compile: ok (<架构>, 0 warnings)` |
| `pwsh -NoProfile -File tools\check-abi.ps1` | 共享头的 `rkgpu_esc_cpuev_fire_in`、`rkgpu_esc_cpuev_fire_out` 与码表属性的大小、偏移 | 末行 `RESULT: OK` |
| `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` | `test_kmd_sched` 的 `cpuev-workitem-driver-object` 用例：`StartDevice` 以 `DriverEntry` 登记的驱动对象作 `IoObject`（kshim 替 `DriverEntry` 登记，工作项例程收到的第一个参数就是这个对象，且不是 ACPI 的物理设备对象）、引擎复位的事件进环并排一次工作项、例程取空环之后回到空闲、`StopDevice` 反初始化并释放工作项；没有登记驱动对象时不分配工作项、事件只计数（`NoWorkCount` 加一），停止设备的计数行写出 | 末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)` |

- 单测的输入除自行设想的值外，按 SDK 头文件把每个"未定""未指定"一类的取值各输入一遍：`DXGK_CREATECPUEVENTFLAGS` 只有保留位，取 1、最高位、全 1；`Usage[0]` 取五个种类位、`0x20`、最高位与 0；结构长度取 0、3、47、48、56；`D3DDDI_DRIVERESCAPETYPE` 取 0～3、`MAX` 与越界值。
- 电脑上没有本驱动的适配器时 `kmtprobe cpuevent` 打印头行（`kmtprobe: user-mode probe … cmd=cpuevent`）与 `T4A-00 INFO` 枚举行，之后输出 `SKIP: no rk3588gpu adapter (nothing to test)`，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0，可用来核对子命令的入口路径；这一步不建同步对象，也不发 Escape。
- 工作项的绑定对象、排队、执行与停止设备时的收回由 kshim 覆盖（`test_kmd_sched` 的 `cpuev-workitem-driver-object`，见上一表）。其余部分依赖系统回调与真实设备，只能在开发板上测：`DxgkCbSignalEvent` 的置位（kshim 不提供这个回调）、两个 DDI 的实体、停止设备时链上的对象计数（见 [design.md](design.md)的"置位路径"）。

## 开发板测试

前提：驱动包已安装；在包目录里用管理员 pwsh 7 运行（`0x817` 是管理级 + Level 2）。`kmtprobe cpuevent` 建一个自动复位的 Win32 事件与一个带 `SignalByKmd` 的同步对象、报用途、让驱动置位一次，不画任何画面。

### 1. 特性与能力位

1. 查系统的特性开关：

   ```
   .\kmtprobe-arm64.exe features
   ```

   结果：`FEATURE id=3 name=KMD_SIGNAL_CPU_EVENT version=1 enabled=1 known=1 drv=1 cfg=1 …`（3.0 与 3.2 档各看一次）。
2. 读能力位：

   ```
   .\kmtprobe-arm64.exe cpuevent
   ```

   结果：`cpuevent:` 开头的两行 `cpuevent: open ok …` 与 `cpuevent: caps ok caps=0x… kmd_cpu_event=1`（在头行与 `T4A-00 INFO` 枚举行之后）。`kmd_cpu_event=0` 时下一行是 `SKIP: kmd cpu event not enabled (caps 0x…)`（末行），退出码 0。

### 2. 各步的判据

`cpuevent` 的每一行是一步，前缀 `cpuevent:`：

| 行 | 判据 |
|---|---|
| `open ok adapter=0x…:0x… hdevice=0x…` | `D3DKMTOpenAdapterFromLuid` 与 `D3DKMTCreateDevice` 成功 |
| `caps ok caps=0x… kmd_cpu_event=1` | `rkgpu_version.caps` 带 `RKGPU_CAP_KMD_CPU_EVENT`（bit 6），即 `StartDevice` 查询特性时 3 号已打开 |
| `event ok handle=… auto_reset=1 initial=nonsignaled` | `CreateEventA` 给出手动未置位的自动复位事件 |
| `syncobject ok hsyncobject=0x… type=4 signal_by_kmd=1` | 系统接受 `D3DDDI_CPU_NOTIFICATION` + `SignalByKmd`；内核日志随即有 `ddi: CreateCpuEvent object <对象> (kmd device handle <句柄>, dxg event <事件对象>, device <设备>)` |
| `usage ok usage0=0xC usage1=0` | 已知 Escape 类型 2 收下；内核日志有 `escape: CPUEVENTUSAGE object <对象> (device <设备>, kinds 0xc, group filter 0)` |
| `fire ok matched=0 wait=signal wait_ms=<小值>` | `0x817` 成功，事件在 2 s 内被置位；`Matched` 恒 0（它不是计数，见 [reference.md](reference.md#cpuev_fire0x817)） |
| `single ok wait=timeout wait_ms=<约 200>` | 自动复位事件只被置位一次：同一个 fire 不会让对象在一轮里置位两次 |
| `reserved_usage ok usage0=0x2C nt=0xC000000D` | `Usage[0]` 的 bit 5 是保留位，驱动拒绝；内核日志有一行 `escape: CPUEVENTUSAGE object <对象>, Usage[0] 0x2c (defined kinds 0x1f) -> STATUS_INVALID_PARAMETER (…)`，之后同一原因只计数 |
| `reset skipped …`（不带 `-reset`）或 `reset ok status=… engine_state=1 hw_state=… reason=7 elapsed_us=… wait_ms=…`（带 `-reset`） | 带 `-reset` 时手动复位也置位：回 `STATUS_SUCCESS` 或 `STATUS_TIMEOUT`（`0x102`，复位仍在调度线程里做，不算失败），`engine_state` 回到 READY（1）、`reason` = 7，再等一次为 `signal` |
| `destroy ok hsyncobject=0x…` | 系统销毁同步对象并调 `DestroyCpuEvent`；内核日志有 `ddi: DestroyCpuEvent object <对象> (dxg event <事件对象>, <n> signal(s))`，`<n>` 不小于 1 |
| `after_destroy ok matched=0 wait=timeout` | 对象已离开适配器的链：同一个 fire 仍然成功，但事件不再被置位（2 s 内超时） |

末行 `RESULT pass=<n> fail=<f> skip=<k> exit=<e>`，`<e>` 与退出码相同，退出码 0 = 全部 `ok`。

- `-reset` 会让 GPU 引擎复位一次，桌面短暂停顿。那一步的复位走 `0xCC0` 的 `RESET`（取值同 `gpudiag engine reset`：`op` 3、`flags` 0、`timeout_ms` 0 由驱动夹到 4 s），要求引擎处于 READY；引擎没起来时驱动回 `STATUS_INVALID_DEVICE_STATE`，这一行记 FAIL 并写出 `engine_state`。
- `reserved_usage` 与 `usage` 之间没有再发合格用途：拒绝路径让对象的种类位保持 `0xC`；`after_destroy` 之前的那次 fire 仍然匹配得到。

### 3. 内核日志

```
pwsh -NoProfile -File .\gpudiag.ps1 log -All
```

- 应当有三行 `I`：建对象的 `ddi: CreateCpuEvent object …`、收下用途的 `escape: CPUEVENTUSAGE object …`、销毁的 `ddi: DestroyCpuEvent object … (dxg event …, <n> signal(s))`。
- 一行 `W`：保留位的拒绝 `escape: CPUEVENTUSAGE object …, Usage[0] 0x2c (defined kinds 0x1f) -> STATUS_INVALID_PARAMETER`。之后同一原因只在 `cpu event: refusal <原因>: <n> time(s)` 里计数。
- 带 `-reset` 时另有 `engine_ctl op 3 flags 0 timeout 4000 ms begin …` 与 `reset: …(manual)` 一类复位行。

### 4. 停止设备时

`cpu event: stop device dropped <n> pending event(s) …` 与 `cpu event: <n> objects still registered at stop device …`：`cpuevent` 在退出前销毁了对象，正常时后者为 0、不出现。出现非 0 时对象还挂在链上，见 [design.md](design.md)的"停止设备"。

## 判据

| 结论 | 条件 |
|---|---|
| 特性关闭时行为不变 | `features` 的 3 号 `enabled=0`；`cpuevent` 输出 `SKIP: kmd cpu event not enabled (caps 0x…)` 后结束，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0；`bstor` 与其余子命令的行为不变 |
| 可用 | `cpuevent` 每步 `ok`，末行 `RESULT pass=<n> fail=0 skip=<k> exit=0` 且 `<n>` 不小于 1；内核日志有 `ddi: CreateCpuEvent`、`escape: CPUEVENTUSAGE`、`ddi: DestroyCpuEvent` 三行，销毁行的置位次数不为 0；`single` 与 `after_destroy` 都是超时 |
| 不可用 | 下列任一项：`syncobject` 返回失败（系统拒绝 CPU 通知对象）；`fire` 等待超时（驱动没置位）；`single` 又等到一次信号（一轮里置位两次）；`reserved_usage` 没有被拒；销毁之后仍然置位；内核日志没有 `ddi: DestroyCpuEvent` 行 |
| 必须停止 | 内核日志出现 `cpu event: object …: DxgkCbSignalEvent -> 0x…`、巡查、页错误或整机复位。保留日志后再写结论 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 特性与能力位满足（3.0 档）：开机日志有 `I feature: KMD_SIGNAL_CPU_EVENT os enabled 1 ver 1 known 1 drv 1 cfg 1 via qfs` 与 `I wddm3: kmd cpu event on, share backing store on`；`features` 的 3 号一行 `version=1 enabled=1 known=1 drv=1 cfg=1`；`cpuevent` 一行 `caps ok caps=0xE0 kmd_cpu_event=1` |
| 2026-11-26 | 30.0.1126.737 | 各步满足：`cpuevent` 末行 `RESULT pass=10 fail=0`；`cpuevent -reset` 运行两次，各 `RESULT pass=11 fail=0`，复位一行 `reset ok status=0x00000000(OK) engine_state=1 hw_state=3 reason=7`，桌面停顿、不闪烁 |
| 2026-11-26 | 30.0.1126.737 | 内核日志满足：`CreateCpuEvent` 2 行、`CPUEVENTUSAGE` 3 行（含保留位被拒的 `W` 行 `Usage[0] 0x1c (defined kinds 0xf) -> STATUS_INVALID_PARAMETER`；当时的 bit 4 还是保留位，现在 0x10 是显示口变化）、`DestroyCpuEvent` 2 行，`E` 行 0 |
| 2026-11-26 | 30.0.1126.737 | 进程被终止时满足：运行中以 `Stop-Process` 结束 `cpuevent` 之后，日志有系统代为销毁的 `DestroyCpuEvent` 行；其后的引擎复位没有 `DxgkCbSignalEvent` 失败行 |
| 2026-11-26 | 30.0.1126.737 | 3.2 档未做：本包只有 3.0 档 |
| — | 30.0.1126.737 之前的包 | `CreateCpuEvent` 与 `DestroyCpuEvent` 一次也没被调过：3.0 档挂记录桩时 `stop device` 的 ddi counts 行里没有这两项 |

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/cpuev.c` `gpu-win:driver/cpuev_calc.c` `gpu-win:driver/cpuev.h` `gpu-win:driver/ddi.c` `gpu-win:driver/escape.c` `gpu-win:driver/ddilevel.h` `gpu-win:tools/kmtprobe.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `kshim` | L2 | `pwsh -NoProfile -File test\run-kshim.ps1 -Only test_kmd_sched` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `stop-objects` | 切片 | `KMD-UAPI-CPUEV:stop-objects` | `—` |
| `level32` | 切片 | `KMD-UAPI-CPUEV:level32` | `—` |

- `unit` 与 `kshim` 即"电脑上的自测"一表的两条命令。
- `stop-objects` 在 3.0 档的包上运行 `kmtprobe cpuevent`（不带 `-reset`），判第 2 小节的各步、第 3 小节的建对象、用途与销毁三行（销毁行的置位次数不少于 1）与没有 `DxgkCbSignalEvent` 失败行；随后重启一次 GPU 设备，判第 4 小节：停止设备时没有 `objects still registered at stop device` 一行，`stop device dropped` 一行只记录。
- `level32` 在 3.2 档的包上判同一组内容，另用 `kmtprobe features` 核特性表的 3 号在这一档打开。板上装的是别的档位时判 INVALID，换档位包装这一档。
