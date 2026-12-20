# Mali 硬件性能计数器的测试

本文件写本模块的主机自测、开发板上判断计数器"可用"或"不可用"的步骤与判据，以及验证记录。

- 文档号：`KMD-DIAG-HWC`。

## 主机自测

`hosttest_core` 的 `DIAG-HWC hw-counters` 一组，44 条，检查共享头第 19 节的纯函数与 `driver/csffw.h` 的编码：

| 覆盖 | 输入 |
|---|---|
| 样本布局 `RkgpuHwcLayout` | 开发板实测的 `perfcnt_size` `0x19`、`shader_present` `0x50005`、`GPU_MEM_FEATURES` `0x301`：25 块；另有固件块、0 字节、非整块、24 块、空的 `shader_present` 与 L2、连续 4 核、只有核 63 |
| 块的顺序 `RkgpuHwcBlockOf` | 块 0～25 与越界值；19 个着色器核心块里只有核 0、2、16、18 存在 |
| 使能掩码 `RkgpuHwcPhysMask`、`RkgpuHwcValueEnabled` | 全开、全关、块头、单个计数器、64 与 128 个值的边界 |
| 环的样本数 `RkgpuHwcRingCount` | 256 KiB 的环与本板 6400 字节的样本；上限 16、20；放不下 2 个 |
| 环的位置 `RkgpuHwcRingPlan` | 0 个新样本、1 个、超过环长、超过出参容量、32 位计数回绕、出参容量为 0。固件写的位置没有开发板实测值，按 32 位计数的取值范围输入 |
| 固件接口的位与字段 | 四个 `GLB_REQ` 位、请求与事件掩码、启动时写的 `ack_irq_mask` 不含计数器位、`perfcnt_config` 与 `perfcnt_size` 的编码 |
| 码表 | 0x815 只出现一次，管理级 + Level 2，入参 8 字节、最小出参 96 字节；码表共 52 个码 |

`VRT-KPV-ESC escape-policy` 一组按码表逐行检查虚拟机进程的放行，0x815 一行随码表自动加入，判定为不放行。

运行：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：末行 `SELFTEST-CORE: PASS`，`DIAG-HWC hw-counters  44 passed, 0 failed`。

`kmtprobe` 在电脑上只能检查参数：电脑上没有本驱动的适配器时，`hwcnt` 列出适配器，末行 `RESULT pass=0 fail=0 skip=1 exit=0`，退出码 0。

## 开发板测试

前提：驱动包已安装；在包目录里用管理员 pwsh 7 运行下列命令。每次运行不超过 5 分钟，只改 `HwCounters` 一个开关。`vkgfx` 不建窗口，在离屏目标上渲染，没有可见画面。

### 开关关闭

1. 确认服务键下没有 `HwCounters`：

   ```
   reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HwCounters
   ```

   结果：报告找不到该值。
2. 取样：

   ```
   .\kmtprobe-arm64.exe hwcnt -Samples 1
   ```

   结果：一行 `HWCNT sample=1 FAIL … reason=switch-off …`，末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<code>` 的 `fail` 不为 0、`exit=1`，退出码 1。
3. 查内核日志：

   ```
   pwsh -NoProfile -File .\gpudiag.ps1 log
   ```

   结果：驱动加载后第一次被拒时有一行 `W escape HWC_SAMPLE refused: HwCounters 0 …`，之后只计数；没有 `start device: hardware counters` 行，也没有 `hwc:` 开头的行。

### 开关打开

1. 写开关：

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HwCounters /t REG_DWORD /d 1 /f
   ```

2. 重启 GPU 设备：

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：画面黑屏约 2 秒后恢复桌面。
3. 查启动日志（可选，只作记录）：

   ```
   pwsh -NoProfile -File .\gpudiag.ps1 log
   ```

   结果：按驱动加载行往后有 `start device: hardware counters on`、`hwc: ring buffer`、`hwc: enable:`、`hwc: enabled after` 四行。内核日志几十秒就写满一份（`Parameters\LogFileMaxMB` 缺省 64 MiB）并按 `LogFilesKeep`（缺省 4 份）轮转成 `rk3588gpu-kernel.log.1..N`，加载时的那四行常常已经被转走：上板脚本改为跨轮转读（当前文件与 `.log.1..16` 从新到旧各从尾向前扫一段，找到加载行就取其后 64 KiB 里的这几行，前缀 `HWCLOG`）。这一步只作记录，不作判据：开关、计数环与使能改由第 4 步取到的第 1 个样本核（见“判据”）。
4. 桌面静止时取 5 个样本：

   ```
   .\kmtprobe-arm64.exe hwcnt -Samples 5 -IntervalMs 1000
   ```

   前提是开关进了这一次加载。判法不看加载行：Escape 0x815 的受理与拒绝都由驱动按 `StartDevice` 读到的 `HwCounters` 判，第 1 个样本被受理就说明开关是 1（脚本写出 `HWC switch=on`）；被拒时驱动的 `reason` 有两种——`switch-off`（开关没进本次加载）与 `not-active`（开关是 1 但环或使能不成），脚本写出 `HWC switch=none reason=…`，这一次判 INVALID 并写原因，不判 FAIL。开发板实测曾有两次按加载行判：日志已轮转、加载行找不到，都判 INVALID，而同时 5 个样本全部取到了。

   `HWCNT summary` 的 `gpu_active` 是 5 个逐次读数。第 1 个读数累计了从设备启动到这一次读取之间的整圈样本（上板实测 `data_samples=32/32`、`GPU_ACTIVE=41586100`），与后面 4 个同样本尺度的读数不在一把尺上：丢掉第 1 个，其余按 `-IntervalMs` 折算成每毫秒的 `GPU_ACTIVE`（这里除以 1000），取最大值。
5. 在后台运行 `vkgfx` 的持续提交负载（`--loop`：只提交、不核对）：

   ```
   $j = Start-Job { param($d) & "$d\vulkan\vkgfx.exe" -s 2048 -t 20000 -q --loop 60 --loop-every 25 } -ArgumentList (Get-Location).Path
   ```

   等到 `Receive-Job $j -Keep` 的输出里出现第一行 `LOOP submits=<累计提交数> …`、且那一刻 `vkgfx` 进程还在，再往下；记下这一行的提交数。20 秒内等不到这一行、或作业先结束，这一次的读数不作数，切片判 INVALID 并写原因，不判 FAIL。

   原来这里是 `1..60 | ForEach-Object { & … -s 2048 -t 20000 -q }`，等两行 `TEST`：那个负载不是持续的——每一项只提交一次（`submit+wait` 14～18 ms），之后在 CPU 上逐像素核对 2048×2048（`verify_image`），2.5 秒的取样窗口落在核对里，GPU 一行活都不做（连续两轮 INVALID）。`TEST` 行也判不出窗口里到底有没有提交；`--loop` 的进度行带负载自己的提交计数，这个数才判得出。
6. 在 `vkgfx` 运行期间取 5 个样本：

   ```
   .\kmtprobe-arm64.exe hwcnt -Samples 5 -IntervalMs 500
   ```

   取样后再读一次同一行的累计提交数：比取样前大，说明这 2.5 秒里它一直在提交，读数才说明计数器；不涨、进程与作业都停了、或输出里有 `TIMEOUT:`／`ERROR:` 时判 INVALID 并写原因（不判 FAIL）。计数不涨时原因原文写明是负载的提交被挡住、不是计数器坏了，并点名要量的两处：`GpuHwcSample` 与 Escape 0x815 持有 `Dev->ReqLock`、`CtlLock` 的时长。读数同样丢掉第 1 个样本（它是上一次取样之后的累计），其余按 500 ms 折算成每毫秒的 `GPU_ACTIVE`，取最小值。
7. 停止后台负载：

   ```
   Stop-Job $j; Remove-Job $j -Force; Get-Process -Name vkgfx -ErrorAction SilentlyContinue | Stop-Process -Force
   ```

8. 查内核日志：

   ```
   pwsh -NoProfile -File .\gpudiag.ps1 log
   ```

### 恢复

1. 删除开关：

   ```
   reg delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HwCounters /f
   ```

2. 重启 GPU 设备：

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

3. 运行 `.\kmtprobe-arm64.exe hwcnt -Samples 1`，结果同"开关关闭"第 2 步。

## 判据

| 结论 | 条件 |
|---|---|
| 开关关闭时行为不变 | 启动日志与改动前相同：没有 `hardware counters`、`hwc:` 行；`hwcnt` 返回 `switch-off`、非 0 退出 |
| 可用 | 开关进了这一次加载（第 1 个样本被受理，脚本写出 `HWC switch=on`；被拒的 `switch-off` 与 `not-active` 两种都判 INVALID，不判 FAIL）；静止与 `vkgfx` 期间的 10 次 `hwcnt` 都是一行汇总加若干块行，末行 `RESULT pass=<n> fail=0 skip=0 exit=0`；第 1 个样本行里 `ring_gva` 非 0（环已映射）、`enable` 掩码非 0（计数器开着）、`perfcnt_status=0`（`PERFCNT_EN` 已应答）；`HWCNT summary` 的 `gpu_active` 按每毫秒折算（两步都丢掉第 1 个样本，它是整圈或上一段取样之后的累计）后，`vkgfx` 期间的最小值大于静止时的最大值；`vkgfx` 那一段确有一次持续提交的负载在跑（取样前输出里有一行带提交计数的 `LOOP submits=<n>` 进度、取样后同一个计数变大、取样前后负载还在（进程在或作业仍在跑）、没有 `TIMEOUT:` 与 `ERROR:`）；着色器核心块的 `FRAG_ACTIVE`、`COMPUTE_ACTIVE` 或 `SHADER_CORE_ACTIVE` 增大。`vkgfx` 没跑起来、或窗口里提交计数不涨（负载的提交被挡住）时这一段判 INVALID 并写原因，不判 FAIL |
| 不可用 | 下列任一项：样本行或拒绝行里出现 `reason=not-active`（开关是 1 但布局不符或 `PERFCNT_EN` 没有应答）；`hwcnt` 的 `reason=timeout`；样本全为 0 或块行全部缺失；`perfcnt_status` 不为 0 且与没有数据同时出现 |
| 必须停止 | 内核日志出现固件超时、`CS_FAULT`、`CS_FATAL`、超时恢复，或整机复位。保留日志，删除开关后再写结论 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 尚未上板 |

## 术语

本文件的术语见 [platform.md › 术语](platform.md#术语)。

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/fw.c` `gpu-win:driver/iface.c` `gpu-win:driver/device.c` `gpu-win:driver/escape.c` `gpu-win:driver/csffw.h` `gpu-win:driver/rk3588gpu.h` `gpu-win:driver/rk3588gpu_wddm.h` `gpu-win:tools/kmtprobe.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `switch-off` | 切片 | `KMD-DIAG-HWC:switch-off` | `—` |
| `counters` | 切片 | `KMD-DIAG-HWC:counters` | `—` |

- `unit` 跑整份核心主机自测，本模块的一组是 `DIAG-HWC hw-counters`（见"主机自测"）。
- `switch-off` 对应"开关关闭时行为不变"：缺省开关下取 1 个样本，`hwcnt` 按 `reason=switch-off` 拒绝、以 1 退出，内核日志没有 `hardware counters` 与 `hwc:` 行。板上常设了 `HwCounters` 时测不到缺省行为，判 INVALID。
- `counters` 对应"可用"：切片的开关段写 `HwCounters` = 1 并重启 GPU 设备，组末恢复原值再重启一次。前提“开关进了这一次加载”由第 1 个样本是否被受理判（驱动按 `StartDevice` 读到的值判受理），不看内核日志的加载行——日志几十秒轮转一次，加载行常被转走（开发板实测连判两次 INVALID）。静止与 `vkgfx --loop` 的持续提交负载下各取 5 个样本，两步都丢掉第 1 个样本（它累计了从设备启动或上一次取样以来的整圈数据，实测 `data_samples=32/32`、`GPU_ACTIVE=41586100`），其余按 `-IntervalMs` 折算成每毫秒的 `GPU_ACTIVE`，负载一段取最小值、静止一段取最大值；`vkgfx` 那一段还要确认负载真在提交（取样前读到一行带累计提交数的 `LOOP submits=<n>`、取样后这个数变大、取样后进程在或作业仍在跑、输出没有 `TIMEOUT:` 与 `ERROR:`），没跑起来或计数不涨（提交被挡住）时切片判 INVALID 并写原因，不判 FAIL。另判两段各 5 次成功、第 1 个样本行里的环映射（`ring_gva` 非 0）、使能掩码（`enable` 非 0）与固件应答（`perfcnt_status=0`）、着色器块的计数在负载下非 0；`gpu_active` 的门槛由同一次运行推出：负载下的每毫秒最小值大于静止时的每毫秒最大值。启动日志的那四行按跨轮转读取，只作记录。两个切片都不出画面，不需要人在场。
