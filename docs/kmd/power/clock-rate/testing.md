# 运行频率的测试

本文件写选频的主机自测、开发板步骤与判据，以及各档的实测结果。

## 主机自测

选频的纯逻辑在 `driver/gpuclk.h`，不依赖 WDK 头，主机上直接编。

| 项 | 内容 |
|---|---|
| 组名 | `KMD-PWR-CLK gpuclk`、`KMD-PWR-CLK gpuclk runtime` 与 `KMD-PWR-CLK gpu-clock envelope`，对应文档号 `KMD-PWR-CLK` |
| 覆盖 | 表内五档的频率与分频、`GpuClkFind`、`GpuClkPick` 的缺省与表外规则、PLL 解码、CPLL 核对、写入顺序与中间频率上界；运行中切换的状态闸门、读回核对与写回原值；0xE06 同一缓冲连续调用的入参重填（`rkgpu_esc_gpu_clock_refill`，用开发板实测的 198/594 两档） |
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 判据 | 该节 `0 failed`，末行 `RESULT: PASS`，退出码 0，编译 0 警告 |

- 用例在 `TestGpuclk` 与 `TestGpuclkRuntime` 里。前者按"源 ÷(分频+1) = 频率"逐档核对，并要求第一档是 198 MHz。
- 表外值覆盖 0、1、100、200、237、300 到 1000 以及 `0xFFFFFFFF`。
- CPLL 核对覆盖 24 MHz 慢速模式、32 kHz 模式、掉电位、小数模式、参数不对五种不通过。
- 写入顺序用冷启动值 `0x1F80` 与 Linux 的 `0x1F05` 各计算一遍，并穷举 6 种写入前的值与 5 个档，核对每笔写之后的中间频率不超过两端较大值。
- 运行中切换按 CRU 的 hiword 写使能模拟寄存器，逐类覆盖升档、降档、同源换分频与跨源四类，输入取板上的 `0x1F05`、`0x1F01`、`0x1F21`；同时核对第一笔写之后的中间频率、两笔写与 bit14 = 0 之后的读回、写回原值，以及 `ON`、`FW_LOADED`、`FW_RUNNING` 三个可调档的状态。

## 开发板测试

准备：把 `$P` 设为 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`；`gpudiag` 指板上 `C:\rock5t\gpu\tools\gpudiag.ps1`。

1. 装驱动包，重启设备。
2. 设参数：

   ```
   reg add $P /v GpuClockMHz /t REG_DWORD /d <MHz> /f
   ```

3. 重启设备以重读参数：

   ```
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

4. 在内核日志里找 `power P1` 与 `GPU clock` 两行。
5. 核对寄存器与工具显示：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 pmu
   ```

6. 测性能与回归：`kmtsmoke-arm64.exe -LongMs 6000`、`vkgfx.exe -s 2048 -t 20000`、回归脚本与压力脚本。

判据：

- `power P1` 行末段的档位与选定值一致，括号里注明先写分频还是先写源。
- `start device: GPU clock …` 的级别是 `I`，频率等于选定值；没设参数时括号里是 `GpuClockMHz not set, default 594`。
- `gpudiag pmu` 显示 `clk_gpu_src GPLL/2 = 594 MHz`。
- 594 MHz 时 `power P1` 行读回 `CLKSEL_CON158` 为 `00001f01`；750 MHz 为 `00001f21`；198 MHz 为 `00001f05`。
- 750 MHz 档先出现 `CPLL check … = 1500 MHz: ok`，再出现 `= CPLL/2 = 750 MHz`。
- 收尾删掉参数再重启设备，回到缺省 594 MHz。

> 注意：750 MHz 档在压力测试上已连续通过，但电压余量比 594 MHz 小。长时间运行这一档之前先看 [platform.md](platform.md) 的"第一嫌疑"。

复现 750 MHz 档的失败时，压力与单独循环之外，每分钟记一次 TSADC 温度，失败轮另存当时的内核日志末尾。

## 运行中切换的测试

先关闭按负载选档，在压力负载下用诊断入口逐档轮换：

0. 注册表 `GpuDvfs` 写 0 并重启设备。不关闭时选档线程会在 50 ms 内覆盖工具设定的档。
1. 让 GPU 持续有负载，例如 `vkgfx.exe -s 2048 -t 600000`。
2. 另开一个管理员窗口，每 50 ms 切一档，持续 10 分钟：

   ```
   kmtprobe-arm64.exe clock 198 594 750 -Seconds 600
   ```

3. 每档一行 `CLOCK PASS`，最后两行是 `CLOCK INFO switches=… elapsed_ms=…` 与 `RESULT pass=<n> fail=0 skip=<n> exit=0`，退出码 0。出现任一 `CLOCK FAIL` 时末行的 `fail` 不为 0、`exit=1`，退出码为 1。
4. 结束后切回缺省档（`kmtprobe-arm64.exe clock 594`）。下一次上电按最后一次切换的档位写。
5. 测完把 `GpuDvfs` 恢复为 1 并重启设备。

信封复用：`clock` 循环对全部档复用同一块 Escape 缓冲。出参写在入参同一偏移并使信封 `args_size` 变成 32，因此每次发送前工具重填信封与入参（共享头 §19 的 `rkgpu_esc_gpu_clock_refill`）。不重填时同一进程的第二次调用被信封校验拒成 `STATUS_INVALID_PARAMETER`（此前一个驱动包上板实测），内核日志只剩 ddi.c 的通用拒绝行；修正后分发层四个公共校验点拒绝 0xE06 时会写带取值的原因行（见[诊断 Escape › reference.md](../../diagnostics/diag-escapes/reference.md#0xe06-gpu_clock)）。

判据：

- 每行 `CLOCK PASS` 的 `sel & 0x40FF` 与该档的编码一致：198 为 `0x0005`、297 为 `0x0003`、396 为 `0x0002`、594 为 `0x0001`、750 为 `0x0021`。
- 750 档的 CPLL 核对不过时驱动回落到 594，工具记 `INFO`，内核日志有一行 `clock switch: 750 MHz refused, CPLL …`。
- 切换期间不关门控：日志里每次切换有一行 `clock switch: … gates left open`，没有别的 `gate66` 关闭行。
- 10 分钟轮换期间没有 `clock switch: CLKSEL_CON158 … wrote back`（读回不一致会让本次加载不再调档），也没有超时恢复与复位。

## 检查内核驱动的拒绝分支

`kmtprobe` 本地只认五档：不带 `-Unchecked` 时，表外频率（例如 500）在参数解析阶段就被工具拒绝（`bad clock target …`，退出码 2），发不出 0xE06，内核驱动对表外频率的拒绝分支执行不到。`-Unchecked` 跳过工具本地的检查，把频率原样发进 0xE06；它只用于检查内核驱动的拒绝分支，不用于正常调频。这一分支在检查 CRU 映射与硬件状态之前就拒绝，不需要负载与特定档位：

1. 发一个表外频率：

   ```
   kmtprobe-arm64.exe clock 500 -Unchecked
   ```

2. 紧接着发一个表内频率，确认拒绝没有改变频率：

   ```
   kmtprobe-arm64.exe clock 594
   ```

判据：

- 内核日志有一行 `W` 级 `clock switch: 500 MHz refused: not one of 198, 297, 396, 594, 750 (HwState … …); later refusals of this reason are counted only`。
- 工具有 `CLOCK FAIL request_mhz=500 result_status=0xC000000D(…) step=1 applied_mhz=0 …` 行，末行的 `fail` 不为 0、`exit` 非 0，退出码非 0；`CLOCK INFO` 首行带 `unchecked=1`。
- 第 2 步 `CLOCK PASS`、读回 594 MHz，说明拒绝发生在写寄存器之前。

## 各档实测结果

同一批驱动包在三个档上各测一遍，`rate_per_ms` 取自 `-LongMs` 的第一轮：

| 档 | `rate_per_ms` | vkgfx 三角形 | 顶点缓冲 | 深度 | 清屏 | 压力 |
|---|---|---|---|---|---|---|
| 198 MHz | 11606 | 9.407 ms | 9.363 ms | 10.793 ms | 18.953 ms | 未测 |
| 594 MHz | 34745 | 3.494 ms | 3.691 ms | 4.162 ms | 19.884 ms | 30 分钟 280 轮 0 失败 |
| 750 MHz | 44035 | 3.064 ms | 3.065 ms | 3.499 ms | 18.728 ms | 10 分钟 97 轮 2 失败；15 分钟 142 轮 0 失败；另一驱动包上 30 分钟 280 轮 0 失败 |

- `vkgfx` 中不含 16 位 varying 用例的六项在三个档上全 PASS（开发板实测）。
- 594 比 198 快约 3 倍；清屏几乎不变，它受带宽与 CPU 侧准备限制 [推断]。
- 750 比 594 只快约 1.2 倍，收益远小于频率比，受带宽与固定开销限制 [推断]。
- 594 与 750 的回归都是 `RESULT: PASS (0 failed step(s))`（开发板实测）。
- 750 MHz 的两次失败都是 `-LongMs 3000`，内核没有复位、没有 `E` 行，判据行没有留存。
- 30 分钟压力末行 `stress done … runs 280 fails 0`，其中 `-LongMs 3000` 56 次（开发板实测）。
- 同一压力全程 GPU 通道 49.9～51.8 °C，七个 TSADC 通道最高 53.6 °C（开发板实测）。
- 750 MHz 的 `-LongMs 3000` 单独循环：`rate_per_ms` 43312～44061，`short_max_ms` 26.3～56.5 ms（94 次），门限是长包时长的 1/4，约 900～1070 ms（开发板实测）。
- 表外值与 `REG_DWORD` 以外的类型在板上没有验证，只由主机自测覆盖。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-17 | 0.0.1017.427 | 594 MHz 定为缺省档，回归与 30 分钟压力全过；198 MHz 回退有效；750 MHz 可用但有 2 次未解释的失败，保留为可选档 |
| 2026-10-23 | 0.0.1022.2300 | 750 MHz 压力 30 分钟 280 轮 0 失败，`kmtsmoke -LongMs 3000` 单独循环 15 分钟 209 次 0 失败，没有复现前一次失败；这段时间的内核日志没有 `E` 行、没有固件进度超时；电压、温度与规格都不支持是原因；仍为可选档，缺省 594 MHz |
