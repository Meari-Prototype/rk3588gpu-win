# 性能数据与时钟校准的测试

本文件写怎样在电脑上测 GPU 一侧时基的选择、怎样在开发板上测三个性能数据查询与时钟校准，以及判据与验证记录。三个查询只按固定值填结构，时钟校准直接读寄存器，这两部分没有主机自测。

## 电脑上的检查

GPU 一侧的时基怎样选是纯函数 `CsfTimebasePick`（`driver/csffw.h`），主机自测编同一份。

| 项 | 内容 |
|---|---|
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 用例 | `test\core\test_ddi.c` 的 `TestTimebase`，节名 `KMD-DIAG-PERF timebase` |
| 判据 | 该节 `22 passed, 0 failed`，末行 `SELFTEST-CORE: PASS`，编译 0 警告 |

- 输入是两个频率：QPC 的频率与 `CNTFRQ_EL0` 的读数。
- 开发板实测的第一组输入：没有虚拟机监控程序时 QPC 为 24000000、`CNTFRQ_EL0` 为 24000000，取自启动日志的 `cntfrq:` 行。采用 24000000。
- 开发板实测的第二组输入：虚拟机监控程序下 QPC 为 10000000，取自 `d3d12probe -queue` 的 `qpc_freq`。`CNTFRQ_EL0` 输入没有监控程序时的 24000000，因为监控程序下的启动日志还没有取回。采用 24000000。
- 其余用例输入设想的值：`CNTFRQ_EL0` 读不到、`CNTFRQ_EL0` 不在 1 MHz～100 MHz 之内、两者都不在范围之内，覆盖三个取值次序；1 MHz 与 100 MHz 两个端点，以及端点外一个计数。
- 用 `que_ts` 的算式核对两侧分别折算的结果，计数差取自开发板日志。没有虚拟机监控程序时，GPU 一侧得 107337 µs，CPU 一侧得 107338 µs。虚拟机监控程序下，两个适配器分别得 100485 与 100485 µs、108381 与 108381 µs。

历史缓冲的精度出参、格式化拷贝与分配判定也是纯函数（`driver/histbuf_calc.c`），主机自测编同一份。

| 项 | 内容 |
|---|---|
| 命令 | `pwsh -NoProfile -File test\run-core.ps1` |
| 用例 | `test\core\test_ddi.c` 的 `TestHistBuf`，节名 `KMD-DIAG-PERF histbuf` |
| 判据 | 该节 `72 passed, 0 failed`，末行 `SELFTEST-CORE: PASS`，编译 0 警告 |

- 类型 10 与格式化的输入：开发板实测的启动查询是 `in 4 out 4`、节点数 1；格式化按离线反汇编的 `0xFC00` 字节出参与 `Offset` 初值 0。节点数 2、4 两格的出参大小按说明页的公式推得，不是实测值。
- 分配判定的输入：新位 × 另带六个标志 × 共享的 24 格；不带新位的一格是原路径，含板上实测的私有标志 `0x20` 与 `0x21`；带新位的一格另按开发板实测输入（私有标志 `0x0040`、设备分配、4096 字节）核对输出 `FlagsWddm2` `0x4001`、段集合 `0x1`、私有标志 `0x44`，与开发板驱动日志 `flags2 4001 … priv flags 44` 一致；其余带新位的组合是设想值。

## 开发板测试

开发板上没有专用的测试程序。写一个 PowerShell 探针，经 gdi32 的 `D3DKMTQueryAdapterInfo` 问类型 61、62、63（系统转成驱动的类型 24、25、26），再连续调 `D3DKMTQueryClockCalibration`。

1. 把探针拷到开发板 `C:\rock5t\tmp\`，记下驱动计数。

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 counters
   ```

2. 运行探针，采 6 次、每次相隔 1 s。

   结果：每个适配器一段。本适配器是 `nodeperf` 报出非 0 频率的那一段；另一段是系统的基本渲染适配器，它的节点性能数据返回 `0xC000000D`。

3. 再记一次驱动计数，与第 1 步比。
4. 在驱动日志里找 `ddi: CalibrateGpuClock` 行：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\gpudiag.ps1 log -All
   ```

探针自己写结构布局。`D3DKMT_QUERYCLOCKCALIBRATION` 在 `d3dkmdt.h` 的 `#pragma pack(1)` 区里，`ClockData` 从偏移 12 开始；按自然对齐读会读出乱数 `[SDK: shared/d3dkmdt.h]`（开发板实测）。三个性能数据结构在 `d3dkmthk.h` 里，按自然对齐。

## 判据

| 项 | 期望 |
|---|---|
| 启动日志的时基行 | `cntfrq:` 一行是 `I` 级，写 `QPC frequency 24000000 Hz, CNTFRQ_EL0 24000000 Hz -> using 24000000 Hz` |
| 节点性能数据 | `st=0x00000000`；频率与最大频率都等于启动日志 `start device: GPU clock <n> MHz` 的值 |
| 适配器性能数据 | `st=0x00000000`；`power_state_override=1`，其余为 0 |
| 性能数据能力 | `st=0x00000000`，全为 0 |
| 时钟校准的回码与时基 | 每次 `st=0x00000000`，`gpu_freq=24000000` |
| CPU 计数取样时刻 | `cpu_inside_call=True`：驱动给的 CPU 计数落在调用前后两次 QPC 之间 |
| 两路计数同步 | 相邻两次采样 `d_gpu_ms` 与 `d_cpu_ms` 相等，`drift_ppm` 接近 0；`offset_s` 在同一次开机内不变 |
| 非法节点号 | `calib node=1` 返回 `0xC000000D` |
| 驱动计数 | `CALIBRATEGPUCLOCK` 增加的次数等于探针成功调用的次数 |
| 类型 10 的精度 | 驱动日志 `qai: type 10 (HISTORYBUFFERPRECISION) in 4 out <n> -> 0x00000000`，`out` = 4 × 节点数；每个节点报 64 |
| 历史缓冲的分配（`kmtprobe histbuf`，管理员会话） | 末行 `RESULT pass=12 fail=0 skip=0 exit=0`；`histbuf: caps ok` 写 `caps 0x…` 带 `RKGPU_CAP_HISTORY_BUFFER`；`histbuf: status_before` 一行只记录，没有别的会话打开 DxgKrnl 的 `0x4000` 关键字时 `enabled=0`；`etw ok`（私有会话打开 `0x4001`）、`status ok`（`enabled=1`）；`create`、`lock2`、`write`、`readback` 与两条 `_rejected` 都是 `ok`；驱动日志里 `alloc … created … flags2 4001 … priv flags 44` 一行，以及两条 `W` 拒绝行写出私有标志与原因；同一毫秒内没有这一分配的 `destroy` 行。`create FAIL` 时下一行 `histbuf: create args` 写出字节数、私有标志、建分配的 `Flags` 与回码 |
| `FormatHistoryBuffer` 的调用 | `ddi counts` 里 `FormatHistoryBuffer` 的次数不随启动增加（报 64 后系统不调格式化路径） |
| 端到端（ETW 里出现 GPU 时间标记） | 不在本模块验证：D3D12 用户态的标记一侧已接通，由 D3D12 集成一侧的 `d3d12probe.exe -etw` 在开 WPR 内置 GPU 档时验证（[ETW 与标记的测试](../../../d3d12/integration/etw-markers/testing.md)的"上板时要核对的项"） |

- 上表的期望在没有虚拟机监控程序时适用。虚拟机监控程序下 QPC 的频率与 GPU 时间戳的频率不同，见下一节。
- 类型 26 的驱动计数不随探针增加：系统只在启动时问一次，之后用缓存的结果（开发板实测）。

## 虚拟机监控程序下的一次启动

用一次性启动项开一次虚拟机监控程序（`tools\board\hv-boot.ps1 arm`）。运行前这一步要访问外网。全部离屏，不看屏幕。

1. 开机后取回内核日志与 `RK_D3D12=1 d3d12probe.exe -queue` 的输出。
2. 运行 `kmtsmoke -LongMs 3000` 与 `vkcompute`。
3. 正常重启，监控程序关闭。

| 项 | 期望 |
|---|---|
| 启动日志的时基行 | `I cntfrq: QPC frequency 10000000 Hz, CNTFRQ_EL0 24000000 Hz -> using 24000000 Hz for the GPU timestamps and the firmware timers (CNTFRQ_EL0 is in 1 MHz..100 MHz); QPC differs from the system counter (for example under a hypervisor); the GPU timestamps and the firmware timers use the system counter` |
| 固件定时器 | `glb: init` 行的 `poweroff_timer 0xeb`、`idle_timer 0x13`、`cntfrq 24000000`，与没有监控程序时相同 |
| 探针的时基 | `que_ts` 的两个适配器 `PASS`：`freq=24000000`、`qpc_freq=10000000`、`diff_permille` 不超过 10 |
| 其余 | `kmtsmoke -LongMs 3000` 与 `vkcompute` 通过 |

- 本节的判据未验证：监控程序下还没有取回过启动日志的 `cntfrq:` 行。
- 监控程序下的 `que_ts` 若得 `freq=10000000`，说明 GPU 一侧的时基没有取到 `CNTFRQ_EL0`：此时 `gpu_us` 是 `cpu_us` 的 2.4 倍（开发板实测）。看启动日志 `cntfrq:` 行里的 `CNTFRQ_EL0` 读数。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.122 | 历史缓冲部分通过。类型 10 回 `in 4 out 8 -> 0x00000000`；`kmtprobe histbuf` 能力位 `0x20` 在，建分配失败：驱动建成后系统回 `0xC0000001` 并立即销毁；`FormatHistoryBuffer` 计数未取；`d3d12probe -mem` 与 `kmtprobe alloc` 与上一包相同。端到端未验证，由 D3D12 集成一侧验证 |
| 2026-10-25 | 0.0.1025.218 | 通过。节点频率 594000000 Hz；适配器性能数据只有 `PowerStateOverride` 为 1；时钟校准 11 次都成功，两路计数漂移 0～0.3 ppm，GPU 计数比 QPC 大约 13.87 s（重启后 13.868 s）；节点号 1 被系统挡下 |
| 2026-11-29 | 30.0.1129.20 | 历史缓冲通过。`kmtprobe histbuf`（管理员会话 0）末行 `RESULT pass=12 fail=0`：`etw ok`（私有会话 `0x4001`）、`status ok`（`enabled=1`），`create`、`lock2`、`write`、`readback` 与两条 `_rejected` 都是 `ok`；驱动日志有 `created 0/1 … flags2 4001 … priv flags 44` 一行与两条 `W` 拒绝行，该分配的 `destroy` 行在两条拒绝行之后，是探针自行销毁。类型 10 `in 4 out 8 -> 0x00000000`（两个节点）；停设备时的 `ddi counts` 不含 `FormatHistoryBuffer`，即调用 0 次 |

- 30.0.1126.122 那一次的 `0xC0000001` 是系统的设备开关没有打开（见 [platform.md](platform.md) 的"建分配时设备的开关"），驱动的标志与段集合满足系统的核对；那一版 `kmtprobe histbuf` 没有先开 ETW 会话、发 `D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS`。
- 类型 10 报 64、`kmtprobe histbuf` 与 `FormatHistoryBuffer` 的计数以装上带历史缓冲的包后的那一轮填入本表；端到端（ETW 里出现 GPU 时间标记）由 D3D12 集成一侧的 `d3d12probe.exe -etw` 在开 WPR 内置 GPU 档时验证，读数写进 [ETW 与标记的测试](../../../d3d12/integration/etw-markers/testing.md) 的验证记录。
