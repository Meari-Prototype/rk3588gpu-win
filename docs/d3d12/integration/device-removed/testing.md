# 设备移除与恢复的测试

本文件写设备移除的单元测试、电脑上的探针自测、上板时要核对的项与验证记录。流程见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，外部规则见 [platform.md](platform.md)。

## 单元测试

命令里的 `<mesa 工作树>` 与 `<构建目录>` 取本任务所在的工作树，例如 `mesa\src\mesa-26.0.8` 与 `mesa\build\h-x64`。每个目标编完直接运行 exe，不运行整档测试。每组的命令由目标名代入下面两条：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "<目标>"
<构建目录>\src\panfrost\d3d12\<目标>.exe
```

| 组名 | 覆盖内容 | 目标 |
|---|---|---|
| `D12-INTG-RMVD (rules)` | 五个移除码判真且名字与宏名相同；非移除码判假且名字为空；facility 截成 11 位的 `0x80760870` 与把 `STATUS_DEVICE_REMOVED` 当 `HRESULT` 传入的两值判假；后端提交成功、内存不足与其余失败的折算与置位；拆队列的四种结果是否置位；`d3d12_removed_claim` 单线程与两个线程各认领一次。被测的是 `d3d12_removed_rules.h`，不建设备 | `d3d12_removed_rules_test` |
| `D12-LOAD-DEV` | 设备的移除状态一组：未置位时不写行；第一次置位写行并记下 `where` 与返回码；第二次置位返回假、不改两项、不写行；认领报告第一次为真、之后为假并把 `removed_suppressed` 加一；拆已移除设备写汇总行且在关闭行之前；`clear_removed_for_test` 让下一台设备从 0 开始；后端 `device_lost` 为真时按 `backend device_lost` 置位；`E_OUTOFMEMORY` 不置位、移除码置位；两个线程各置位 1000 次只写一行置位行 | `d3d12_device_test` |
| `D12-QUE-QUEUE (object)` | 设备移除后的提交一组：未移除时提交成功；后端返回 `DXGI_ERROR_DEVICE_REMOVED` 时置位、报告一次，之后三批丢弃且不报告；后端内存不足时不置位；后端 `E_FAIL` 按移除处理；拒绝路径置位并报告；`device_lost` 为真时置位；已置位时丢弃并只计数；两条队列各自丢弃一次、只报告一次；两个线程各提交 50 次只有一次报告，丢弃与提交次数之和为 100；拆队列时已移除传 `skip_wait` 且不报告；未移除时后端返回等待超时与移除码各置位；拆队列成功不置位 | `d3d12_queue_test` |
| `D12-MEM-HEAP (object)` | 核心层建分配返回 `D3DDDIERR_DEVICEREMOVED` 时返回值与原因行照旧、设备按 `pfnAllocateCb` 置位；拆分配返回 `DXGI_ERROR_DEVICE_REMOVED` 时按 `pfnDeallocateCb` 置位 | `d3d12_heap_test` |
| `D12-MEM-RES (object)` | 驻留、逐出、让出与收回的失败分支：返回移除码时按回调名置位，其余返回码不置位；同步收回与 `pfnReclaimAllocations2Cb` 共用分支时按实际回调名置位 | `d3d12_residency_test` |
| `D12-PRES-DXGI` | 同步收回经 `pfnReclaimAllocationsCb` 失败时按它置位，返回值与原因行照旧；`E_PENDING` 不置位 | `d3d12_dxgi_test` |
| `D12-CMD-LIST (object)`、`D12-CMD-TSQ (query heap)` | 原有用例在调用 `d3d12_device_clear_removed_for_test` 隔开状态之后运行：校验拒绝路径不被"移除后丢弃"吞掉，成功提交不改变移除状态 | `d3d12_cmd_list_test`、`d3d12_query_heap_test` |

- 前五组的输入取五个码的原值与"未定"一侧的取值；开发板上还没有 D3D12 的移除返回码（见 [platform.md](platform.md) 的"经回调传输的内核调用返回什么"最后一行的"没有依据"一项），因此按 SDK 与 WDK 头文件的取值逐个输入。
- 后两组中的 `clear_removed_for_test` 调用只为隔开用例，断言与改动前相同。

## 电脑上的探针自测

工具是 `mesa/tests/out/x64/d3d12probe.exe`，带 `-hang -dry -warp`。`-dry` 把死循环改成 4096 次的有界循环，设备不会移除，其余各步仍然运行；不带 `-dry` 的 `-hang` 只能在开发板上运行。

1. 构建 x64 的探针：`pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Src <mesa 工作树>`，末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64`。
2. 运行：

   ```
   <工作树>\mesa\tests\out\x64\d3d12probe.exe -hang -dry -warp
   ```

3. 判：十一行 `D12P-HANG` 中九步 `PASS`，`page_fault` 为 `INFO`、`submit_after_removed` 为 `INFO skipped=dry`；`dry_value` 的 `got` 与 `want` 都是 `0x6E7CA678`（探针按小写打印 `0x6e7ca678`）；`breadcrumbs` 的 `hr` 是 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887A0022`）；`removed_reason` 是 `S_OK`；`release` 的 `refs=0`；末行 `RESULT pass=9 fail=0 exit=0`。

## 上板时要核对的项

驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`；内核日志用 `gpudiag log`，TDR 的两行原文见 `docs\kmd\recovery\tdr\reference.md` 第 3 节（`tdr: ResetFromTimeout done in …`、`tdr: RestartFromTimeout done (…)`）。

### A 段：普通时段（不复位 GPU，可与别的判据同一时段）

1. 回归（提交与拆队列路径有改动）：`d3d12probe.exe -cmd`、`-queue`、`-compute` 三组，末行 fail 与本包之前的驱动包相同；驱动日志没有 `removed: first seen at` 行。
2. `d3d12probe.exe -hang -dry`：
   - 探针在每个渲染适配器上各做一遍（开发板上是两个）：每个适配器九步 `PASS`，`dry_value` 为 `0x6e7ca678`，`breadcrumbs` 返回 `0x887a0022`；两个适配器时末行 `RESULT pass=18 fail=0 exit=0`。输出里的十六进制数是小写；
   - 内核日志在这段时间里没有 `tdr:` 行。
   - 这一条证明开发板上的 D3D12 运行时能打开 DRED、探针各步可用，再进 B 段。

### B 段：单独时段（会让 GPU 整卡复位，高风险）

前提（逐条确认后再运行）：

- 硬件调度关：`reg query HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v HwSch` 返回 `0x0` 或"找不到"。理由：本段核对的是用户态驱动在复位之后的行为，与调度方式无关；硬件调度下的整卡复位已由内核一侧的判据单独验证。D3D12 挂死着色器在硬件调度下的复位，留到硬件调度中模块的完整回归时运行，本段不运行。
- 桌面静止：会话 1 不开任务管理器、浏览器、窗口探针等会在 GPU 上持续提交的程序。理由：开着任务管理器时系统 10 s 不判超时（见 [platform.md](platform.md) 的"一直不复位的另一种情形"）。
- 不与别的判据同时运行：每次运行都会让 dwm 与开发板上所有用 GPU 的进程收到设备移除并重建，屏幕黑一下再恢复。
- 次数：系统在 `TdrLimitTime` 窗口内第 6 次整卡复位蓝屏 `0x117`（见 [TDR 的进展与抢占](../../../external/dxgkrnl/tdr.md)）。本段至多运行 2 次，两次之间隔至少 60 s。探针在每个渲染适配器上各挂死一次：开发板上一次运行就是两次挂死，第一次由单引擎复位处理，第二次离第一次不到 5 s，升级为一次整卡复位。

步骤与判据：

1. `.\d3d12probe.exe -hang`（缺省超时 10000 ms），记下进程号。
2. 探针输出：
   - `fence_wait` 在 10 s 内返回，读到的值不小于 1；打印的 `elapsed_ms` 与 `saturated` 记进验证记录（`elapsed_ms` 预期约 2000～3000）。
   - `fence_after_removed` 读到设备已移除，移除之后栅栏为 `0xFFFFFFFFFFFFFFFF`；打印的 `waited_ms` 记进验证记录。
   - `removed_reason` 为 `0x887A0005`、`0x887A0006`、`0x887A0007` 之一。
   - `breadcrumbs` 的 `pCommandHistory[last]` 为 6（`DISPATCH`），`last >= 1`。
   - `release` 返回 0；`recover` `PASS`；每个适配器九步 `PASS`，两个适配器时末行 `RESULT pass=18 fail=0 exit=0`（不带 `-dry` 时 `dry_value` 打一行 `INFO step=dry_value skipped=not_dry`，不计入 `pass`）。
   - 没有 `WATCHDOG` 行，进程正常退出。
3. 内核日志：这次运行恰有一行 `tdr: ResetFromTimeout done` 与一行 `tdr: RestartFromTimeout done`（另有第一次挂死的一行 `tdr: ResetEngine node 0: done in …`）；没有蓝屏；之后 `ssh <开发板>` 仍然应答。
4. 探针进程的驱动日志：
   - 旧设备至多一行 `removed: first seen at`；有这一行时，同一台设备拆除时有一行 `was removed (first at …)`；新设备（`recover` 一步）没有置位行。
   - `submit_after_removed` 之后若有 `is removed, … command list(s) dropped` 一行，记下：运行时在移除之后仍把提交交给驱动。没有时记下：运行时不再调提交入口。两种都记进本文件的验证记录与 [platform.md](platform.md) 的"设备移除之后仍会来的调用"。
   - 回调传输写出的原始返回码行（`d12_hr_code_once` 的那几行）逐个记下，填进[回调传输的外部规则](../../backend/transport/platform.md)的"已确认与未确认"表最后一行（"核心层回调负责的项的返回码折算 … D3D12 的同一返回码未观测"）与本文件 [platform.md](platform.md) 的"显存类回调返回什么码"与"经回调传输的内核调用返回什么"两节。
5. 本段结束后同一次开机再运行一次 `d3d12probe.exe -compute`：末行与 A 段相同（复位之后 GPU 可用）。
6. 可见画面：探针不建窗口；每次运行屏幕黑一下再恢复，只黑一次，不是周期性的画面。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1134 | A 段：`-cmd` 16/0、`-queue` 14/0、`-compute` 16/0，与上一包相同；整段驱动日志没有 `removed: first seen at`；`-hang -dry` 两个适配器 18/0，内核日志没有 `tdr:` 行。 |
| 2026-11-18 | 30.0.1118.1134 | B 段（硬件调度关，运行 1 次）：两个适配器的 `fence_wait` 分别在 3542 ms、2093 ms 返回 `0xffffffffffffffff`；`removed_reason` 都是 `0x887a0006`（`device_hung`）；`release` 0、`recover` 通过，没有 `WATCHDOG`。内核日志一行单引擎复位、一行 `ResetFromTimeout done`、一行 `RestartFromTimeout done`，没有蓝屏，复位之后 `-compute` 16/0。两台旧设备各一行置位（`first seen at pfnDestroyCommandQueue`、`first seen at backend device_lost`，都是 `0x887a0005`）与一行拆除汇总，恢复用的新设备没有置位；运行时在移除之后没有调用提交入口（汇总行 `0 batch(es) dropped`）；没有回调传输的原始返回码行。不满足：`breadcrumbs` 两个适配器都是 `hr=0x00000000 nodes=0 found=0`，自动面包屑的输出为空，末行 `RESULT pass=14 fail=2 exit=1`。 |
| 2026-11-29 | 30.0.1129.954 | 上一行不满足的面包屑一项随自动面包屑修好：三轮 `d3d12probe -hang` 两个适配器 `removed_reason` 都是 `0x887a0006`，`breadcrumbs PASS … nodes=1 found=1 count=4 last=3 op=6`，读数与判读见 [DRED 的验证记录](../dred/testing.md) |
