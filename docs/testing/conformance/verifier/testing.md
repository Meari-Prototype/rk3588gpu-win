# Driver Verifier 运行的测试

Driver Verifier 的设置要重启才生效，清除也要重启才完全生效。流程分两段：设好、重启、运行测试、清除、再重启。

- 文档号：`TST-CONF-VRF`。

## 开法

1. 在开发板上以管理员身份运行：

   ```
   verifier /standard /driver rk3588gpu.sys
   ```

   结果：返回 2，表示要重启才生效。开发板实测返回 2。

2. 运行：

   ```
   verifier /bootmode oneboot
   ```

   结果：返回 2。开发板实测返回 2。`oneboot` 让设置只对下一次启动生效，之后自动恢复，不在板上留下设置。

3. 重启开发板进 Windows。

4. 运行 `verifier /query`。

   结果：输出含 `MODULE: rk3588gpu.sys`。开发板实测有这一行。

5. 第 4 步没有这一行时，`oneboot` 已被上一次启动用掉。从第 1 步重做。

6. 运行 `pnputil /restart-device ACPI\RKCP3005\0`，让驱动在 Verifier 下重新加载。

7. 运行要检查的测试：显存管理用 `kmtprobe alloc`，提交链与压力用 `kmtsmoke`。

   结果：`[verifier]` 行全部 PASS，`RESULT` 为 PASS。开发板实测 32 条 `[verifier]` 行全部 PASS。测试项见[内核测试工具](../../board/kmt-tools/README.md)。

## 关法

1. 运行 `verifier /reset`。

   结果：返回 0 或 2。开发板实测下一次启动的 `Verified Drivers` 为 `None`。

2. 重启开发板。

3. 运行 `verifier /query`。

   结果：输出为 `No drivers are currently verified.`。开发板实测如此。

> 注意：`/reset` 只清持久设置。本次启动的内核在重启前仍核 `rk3588gpu.sys`，回退装上的驱动也在 Verifier 下加载。
> `/query` 看运行态，`/querysettings` 看下一次启动的持久设置。

## 判据

- 没有新的蓝屏转储：重启后 `C:\Windows\Minidump` 没有新文件，System 日志没有 BugCheck。开发板实测无新转储。
- `verifier /query` 的 `Raise IRQLs`、`Acquire Spin Locks`、`Synchronize Executions`、`Pool Allocations Failed` 都是 0。
- 池计数回到装载后的值：开电源、运行测试、关电源后，`Current Pool Allocations` 与 `Current Pool Bytes` 回到起点。开发板实测回到 2 个分配、112 字节。
- 驱动日志没有 `] E ` 行；显存管理测试的 `[verifier]` 行全部 PASS。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 0.0.1008.1731 | `rkgpusmoke` 六个用例、引擎停启、重启设备、池计数：无蓝屏、无新转储；池计数回到 2 个分配、112 字节；b1 b2 有 3 条功能 FAIL，没有蓝屏 |
| 2026-10-09 | 0.0.1009.1943 | 显存管理专项（分配主轮与进程轮）：无蓝屏；21 条 `[verifier]` 行中 3 条 FAIL，都是分配创建被拒引起的功能失败 |
| 2026-10-10 | 0.0.1009.2310 | 显存管理专项（分配主轮与进程轮）：32 条 `[verifier]` 行全部 PASS，驱动日志 E 0 条，无蓝屏；清除后下一次启动的 `Verified Drivers` 为 `None` |
| 2026-10-10 | 0.0.1010.2233 | 提交链 10 次顺序 + 2 进程并发；压力测试 16 连发、4 上下文、64 次提交：全部 PASS，无蓝屏；运行态 Verifier 有效，追加的 oneboot 设置未生效 |
