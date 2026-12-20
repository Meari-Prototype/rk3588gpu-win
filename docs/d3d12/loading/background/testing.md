# 后台处理测试

本文件记录本模块的单元测试目标、全部用例清单、探针 `d3d12probe -bgp` 做法以及在开发板上运行的判据。

## 单元测试

单元测可执行目标为 `d3d12_background_test`（源文件 `mesa` 的 `src/panfrost/d3d12/tests/d3d12_background_test.c`），连同受其调用的着色器缓存单元测试 `d3d12_shader_cache_test`（源文件 `mesa` 的 `src/panfrost/d3d12/tests/d3d12_shader_cache_test.c`）与能力/函数表单元测试一起在宿主或目标环境运行；末行输出 `d3d12_background_test: PASS (0 checks failed)`。

| 用例名 | 覆盖场景与核对点 |
|---|---|
| `case_table_and_init` | 设备核心函数表下标 `114`（`pfnSetBackgroundProcessingMode`）已填写 `d3d12_bgp_set_mode`；`d3d12_bgp_init` 在回调非空时输出回调指针日志并初始化 `ALLOWED` 与 `KEEP_ALL`，销毁时写出零计数汇总行且存活控制块归零 |
| `case_set_mode_combinations` | `4×4` 全部合法 `Mode` 与 `MeasurementsAction` 组合均刷新设备状态、将 `*pbFurtherMeasurementsDesired` 置 `FALSE`，缺省仅首次写关键行（`RK_D3D12_VERBOSE=1` 下重复调用同组每次另写详细行） |
| `case_set_mode_validation` | `hDevice` 为空时写一次原因后直接返回，不改写出参（用例先置 `TRUE`，调用后仍为 `TRUE`）；`pbFurtherMeasurementsDesired` 为空时写一次原因，模式与动作仍然更新；`Mode > 3` 或 `MeasurementsAction > 3` 时出参置 `FALSE`、原状态不变；都不崩溃 |
| `case_mode_switch_and_run_now` | `ALLOWED` 下提交工作项并由假运行时 `RUN_NOW` 档立即执行（核对 `D3D12_BGP_QUEUED`、`queued`/`ran`/`drop` 次数与存活计数归零）；切换至 `DISABLE_BACKGROUND_WORK` 与 `DISABLE_ALL_PROFILING` 后提交退回 `D3D12_BGP_RUN_INLINE` 且不调 `clone` 与排队回调（计 `inline_disabled_mode`）；切回 `ALLOW_INTRUSIVE_MEASUREMENTS` 与 `COMMIT_RESULTS` 后恢复排队 |
| `case_defer_mode` | 设模式为 `ALLOW_INTRUSIVE_MEASUREMENTS` 与 `KEEP_ALL` 并启用假运行时 `DEFER` 档（不建管线、不用 `COMMIT_RESULTS`），对 `64` 字节工作项副本先后同步调用 `run_next`、`run_all` 与 `cancel_all` 核对严格 FIFO 执行与释放，并提交 `260` 项验证队列扩容后全数按序执行与存活对象归零 |
| `case_cancel_now_and_fail` | 覆盖 `pfnQueueBackgroundProcessingWorkCb` 在同线程同步调用 `cancel_cb`（`CANCEL_NOW` 档，返回 `D3D12_BGP_RUN_INLINE`、记 `inline_cancelled_while_queuing` 与 `cancelled`）以及返回 `E_OUTOFMEMORY`（`FAIL` 档，回退 `queued`、记 `inline_queue_failed` 并按 `hr=0x8007000e` 仅写一次原因） |
| `case_inline_fallbacks` | 依次验证回调为空（`inline_no_callback`）、`RK_D3D12_BGP=0` 开关关闭（`inline_switch`，两台设备只写一次开关日志）、控制块分配失败与 `clone` 返回 `NULL`（`inline_no_memory`）三组内联回退路径与存活计数归零（`inline_disabled_mode` 见 `case_mode_switch_and_run_now`，`inline_queue_failed` 与 `inline_cancelled_while_queuing` 见 `case_cancel_now_and_fail`；`d3d12_background_test.c` 不测 `d3d12_bgp_submit` 参数无效分支） |
| `case_thread_mode` | 假运行时开启真后台工作线程（`THREAD` 档，不切换或交错模式）：先由单线程提交 `100` 项并经 `d3d12_fake_rt_bgp_drain` 排空验证严格 FIFO 执行，再由 `4` 个 Win32 线程并发各提交 `100` 项（共 `400` 项）并排空，核对全数执行无重复与存活对象归零 |
| `case_incomplete_at_destroy` | 在 `DEFER` 档下销毁仍有未完成工作项的设备（`diff = queued - ran - cancelled != 0`），验证 `d3d12_bgp_finish` 输出警告诊断行且不等待或强行释放；随后调用 `cancel_all` 确认存活对象归零 |
| `case_fake_rt_cache_dynamic_capacity` | 验证假运行时着色器缓存动态扩容（超过初始 `64` 条目与 `128` 次调用记录）后读写全数正确，供大规模并发存入用例使用 |

全部用例共用文首的单测命令与可执行文件，不另给逐条命令。

与着色器缓存交界的 10 项异步存入与回退用例（`case_bgp_store_*`）见 [着色器缓存回调测试](../../cache/shader-cache/testing.md)。

## 探针 `d3d12probe -bgp`

探针子命令 `-bgp`（可配 `-warp` 在 PC 上用 WARP 自测）在 `mesa\tests\d3d12probe\d3d12probe_bgp.h` 实现，不开窗口、不绘制，按 `11_0`（失败退回 `1_0_CORE`）建设备后依次执行四个子测试：

| 子测试名 | 执行内容 | 判据与输出 |
|---|---|---|
| `bgp_caps` | 调用 `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6)` | `SUCCEEDED(hr)` 即通过，输出 `BackgroundProcessingSupported=<0|1>` |
| `bgp_mode` | `QueryInterface` 取 `ID3D12Device6`（失败则从本项起剩余项打 `SKIP reason=no_device6`）；`further` 预置 `TRUE`，调用 `SetBackgroundProcessingMode(ALLOWED, KEEP_ALL, NULL, &further)` | `hr == S_OK` 即通过；打印 `further`（本驱动期望为 `0`，WARP 只记录） |
| `bgp_commit` | 创建 `cs_root_uav_raw` 计算管线状态与事件 `hEvent`，调用 `SetBackgroundProcessingMode(ALLOWED, COMMIT_RESULTS, hEvent, &further)` 后 `WaitForSingleObject(hEvent, 5000)` | `hr == S_OK` 且等到 `WAIT_OBJECT_0` 即通过；输出建管线耗时与等待耗时（毫秒与微秒） |
| `bgp_disable` | 调用 `SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK, KEEP_ALL, NULL, NULL)` 记录 `disable_hr`，再建 `cs_root_constants` 计算管线状态，最后恢复 `ALLOWED` | 只记录，直接计入 `PASS`；输出 `disable_hr`、`pso_hr` 与 `restore_hr` |

更完整的命令行开关、行格式与 PC 自测记录见 [probe-compute 文档](../../testing/probe-compute/README.md) 与 [probe-compute testing.md](../../testing/probe-compute/testing.md)。

## 开发板判据

在目标开发板上运行 `d3d12probe -bgp`（并开启驱动日志 `verbose=1`）时，按以下逐条核对：

1. **能力查询与模式返回**：
   - 探针标准输出中 `TEST bgp_caps PASS` 且 `D12P-BGP a1 test=bgp_caps hr=0x00000000 BackgroundProcessingSupported=1`；
   - `TEST bgp_mode PASS` 且 `D12P-BGP a1 test=bgp_mode hr=0x00000000 further=0`（确认 `*pbFurtherMeasurementsDesired` 经运行时写回 `0`）；
   - `TEST bgp_commit PASS` 且 `hr=0x00000000`、`wait=0x00000000`（`WAIT_OBJECT_0`），等待耗时合理；
   - `TEST bgp_disable PASS`，记录开发者模式开启与关闭两态下观测到的 `disable_hr`；末行 `RESULT pass=4 fail=0 exit=0`。
2. **驱动日志初始化、设置与销毁**：
   - 设备建立可见 `d3d12_bgp_init: device <地址> pfnQueueBackgroundProcessingWorkCb=<非空地址>`；
   - 应用调用 `SetBackgroundProcessingMode` 后可见 `pfnSetBackgroundProcessingMode: device <地址> mode ... action ..., further measurements desired = FALSE`，且不应再出现 `ddi stub: device core pfnSetBackgroundProcessingMode`；
   - 设备销毁可见 `d3d12_bgp_finish: device <地址> background work: queued ..., ran ..., cancelled ..., inline ...`，且一般运行场景下 `queued == ran + cancelled`、**不出现** `incomplete background work items at destroy` 警告行；
   - 结合 `d3d12probe -cache`（或其它创建多条管线的场景），销毁时 `shader cache summary` 中 `deferred stores=` 非零且 `store failures=0`，后台存入路径实实在在由运行时工作线程执行。
3. **回退开关复测**：
   - 设定 `RK_D3D12_BGP=0` 后再次运行 `d3d12probe -bgp` 或 `-cache`，驱动日志应见 `background processing disabled by RK_D3D12_BGP=0`，销毁汇总中 `queued 0`，全部存盘计入 `inline ... (switch <n>, ...)` 且缓存摘要 `deferred stores=0`、`stores=<n>`，验证开关关闭后可无损回到调用线程同步存盘。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查项见上一节。 |
