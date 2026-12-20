# 注册表参数、日志与诊断入口

本文件写本模块的开关、日志行怎么看、不接调试器时怎么核对频率。

## 注册表

| 项 | 内容 |
|---|---|
| 名称 | `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\GpuClockMHz` |
| 类型 | `REG_DWORD` |
| 缺省值 | 594（没有这个值，或服务键读不了） |
| 有效取值 | 198、297、396、594、750 |
| 表外值 | 改用 198 MHz，记一行 `W` |
| 类型不对 | 改用 198 MHz，记另一行 `W` |
| 在哪读 | `StartDevice` 读启动参数时选频，上电之前 |
| 生效时机 | 启动设备时读一次；每次上电（冷启动与 D0）按它写 CRU |

- 改注册表后要重启设备或重新加载驱动才生效，启动过程中修改不生效。
- 选到 750 MHz 时，每次上电都核对 CPLL；不通过就改用 594 MHz，本次加载后续的上电都用 594。

读法与规则见 `GpuClockSelect`（`driver/hw.c`）与 `GpuClkPick`（`driver/gpuclk.h`）。

## 日志行

| 行 | 含义 |
|---|---|
| `start device: GPU clock %u MHz (源/分频; GpuClockMHz %u)` | 启动完成后的实际频率与选定值 |
| `start device: GPU clock %u MHz (…; GpuClockMHz not set, default 594)` | 同上，注册表没有这个值 |
| `power D0: GPU clock %u MHz …` | D0 之后的实际频率，格式同上 |
| `start device: GpuClockMHz %lu not supported (198, 297, 396, 594, 750): using %u MHz (%s)` | 表外值已按 198 处理 |
| `start device: Parameters\GpuClockMHz is not a REG_DWORD: using %u MHz (%s)` | 类型不对，已按 198 处理 |
| `power P1: CPLL check for CPLL/2: CON0/1/2 … mode_con0 … = 1500 MHz: ok` | 750 MHz 档的前提成立 |
| `power P1: CPLL check … is not 1500 MHz in PLL mode: falling back to GPLL/2 = 594 MHz` | 750 MHz 档退回 594 |
| `power P1: CLKSEL_CON158 %08x (~%u MHz) -> %08x = %s = %u MHz (divider first \| mux first; gate66 … ); CLKSEL_CON159 …` | 写入前后的值、选中的档、先写分频还是先写源 |
| `power P1: CLKSEL_CON158 …: GPU clocks left gated` | 读回不等于目标，四个门保持关闭，上电失败 |
| `clock switch: %u -> %lu MHz (%s), CLKSEL_CON158 %08x -> %08x (divider\|mux first), gates left open, %llu us` | 运行中切换成功：改前频率、新档、写入前后的值、先写哪一半与用时（`D`） |
| `clock switch: … refused: …` | 运行中切换被拒的理由（目标不在表内、CRU 未映射、状态不对），带 HwState 的原始值与名字；每个原因第一次写 `W`，此后该原因每 1000 次写一行 `D`。锁被占按 `GpuClockBusy` 计数，CPLL 核对不过按 `GpuClockCpllBad` 只写第一次 |
| `clock switch: CLKSEL_CON158 …: wrote back …, no more switching in this load` | 读回不一致，已写回原值，本次加载不再调档（`E`） |
| `boot: CRU gpll=… sel158=… (clk_gpu_src ~%u MHz…)` | 开机快照里的频率估算 |

- `GPU clock` 行级别是 `I` 表示实际值等于选定值，`W` 表示不等。
- 实际值由 `CLKSEL_CON158` 与所选源的 PLL 寄存器计算，k 不计；源是 PVTPLL 或别的时显示 0 MHz。
- `~%u MHz` 是改频前值的估算，只用于对照，不参与判断。

## 诊断入口

| 入口 | 用法 |
|---|---|
| `gpudiag pmu` | 打印 `CLKSEL_CON158` 与 `clk_gpu_src GPLL/2 = 594 MHz` 一行 |
| `gpudiag rphys 0xFD7C0578 1` | 直接读 `CLKSEL_CON158`，看源与分频 |
| `gpudiag rphys 0xFD7C01A0 3` | 读 `CPLL_CON0/1/2`，核对 750 MHz 档的前提 |
| `gpudiag rphys 0xFD7C0280 1` | 读 `MODE_CON0`，bit9～bit8 是 CPLL 的模式 |
| `kmtprobe clock <mhz>...` | 运行中逐档切换（Escape 0xE06，管理级 + Level 2）。每档一行 `CLOCK PASS\|FAIL request_mhz=… applied_mhz=… sel=0x… div_first=…`；`-Rounds N` 循环 N 轮，`-Seconds N` 至少运行 N 秒。判据是 `applied_mhz` 等于请求值与 `sel & 0x40FF` 等于该档的编码。末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<code>`：`pass` 是 `CLOCK PASS` 的行数，`skip` 是没有核对的档（750 回落到 594、`-Unchecked` 的表外频率）；出现任一 `CLOCK FAIL` 时 `fail` 不为 0 且退出码为 1。`-Unchecked` 跳过工具本地"只认五档"的检查，把目标频率原样交给驱动；用于检查内核驱动对表外频率的拒绝分支，只用于此，不用于正常调频。带它时 `CLOCK INFO` 首行多 `unchecked=1`。`0` 是清除工具设定（Escape 0xE06 的入参 0：驱动清掉设定过的档、恢复按负载选档，不换档），工具记一行 `CLOCK INFO`、不计 PASS/FAIL；板上清掉测试留下的工具档不必重启 GPU 设备 |

- `gpudiag pmu` 的 CPLL 按写死的 1500 MHz 计算，不读 CPLL 寄存器；CPLL 不是 1500 MHz 时它显示的值会错。
- `kmtprobe clock` 的 750 档在 CPLL 核对不过时驱动回落到 594 MHz，工具记 `INFO`，不算失败。
- 不带 `-Unchecked` 时，`kmtprobe clock` 在参数解析阶段就拒绝五档以外的频率（退出码 2），发不出 0xE06；要检查内核驱动对表外频率的拒绝分支，用 `-Unchecked`，步骤与判据见 [testing.md](testing.md)。
- `clock` 循环复用同一块 Escape 缓冲，每次发送前重填信封与入参（`rkgpu_esc_gpu_clock_refill`）；换用别的方式发 0xE06 时同样要每次重填，见[诊断 Escape › reference.md](../../diagnostics/diag-escapes/reference.md#0xe06-gpu_clock)的信封复用一条。
- 频率也会出现在内核日志的频率段行里，平时不必用工具。

## 系统看到的频率

| 字段 | 内容 |
|---|---|
| `Frequency`、`MaxFrequency` | `Frequency` 是当前档位，`MaxFrequency` 是上限档（注册表 `GpuClockMHz` 选出的档），单位 Hz；运行中切换后 `Frequency` 跟着新档位 |
| 其它字段 | 全 0，含 `Voltage`、温度、带宽 |
| 查询时机 | 系统在适配器运行时反复轮询，见[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据) |
| 任务管理器的显示效果 | 未验证 |
