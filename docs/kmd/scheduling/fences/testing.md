# 完成上报与栅栏的测试

本文件写本模块的测试方法、判据和验证记录。完成上报没有独立的 DDI，只能在整套提交路径上验证。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-core.ps1
```

- 脚本用 MSVC x64 编译 `test/hosttest_core.c` 与 `driver/` 下的纯逻辑源文件，不包含内核代码。
- 结果：编译 0 警告；输出最后一行 `RESULT: PASS`，退出码 0。

本模块的退役表与上报在内核对象上，主机单测不覆盖中断上报与退役表并发，这两项由驱动验证器与开发板验证。

页错误报哪个号的判定（`driver/pfplan.h`）在另一个程序里测：

```
pwsh -NoProfile -File test\run-sched.ps1
```

- 结果：编译 0 警告；输出最后一行 `RESULT: PASS`。小节 `page fault report plan` 的用例：
  - 用例按系统一侧的规则建一个最小模型：节点的硬件队列、最后完成值与最后提交值。规则见[调度、提交与完成 › 页错误上报](../../../external/dxgkrnl/scheduling.md#页错误上报)。
  - 保留项被重提交后认领：开发板实测的现场是 1874774 已报完成、1874775 被抢占保留。原号 1874775 在区间内但已不在队，判定只给"记到保留项上"；重提交的新号到表头时才报，号在队。
  - 保留项所在上下文销毁时放掉；组只是被杀时整表留着；判死组上带页错误的项切表时照样保留。
  - 肇事项在退役表上：开发板实测的退役表是 1874707 已报出、1874774 肇事。
  - 回退路径：开发板实测的 `0x119` 子类型 1 现场是 `Arg2` 1874774、`Arg3` 1874775。号低于或等于最后完成值时都不报；下一次提交的号到表头时报。
  - 组上记给下一次提交的页错误（`RkgPfNextTake`）：退役项没带故障时接过，已先记上冷丢失时不接；重提交认领时接过，按认领的新号报。
  - 硬件调度节点：四种位置都当场报类型 12；退役表头的故障项不报类型 9。
  - 扫描最后完成值、最后提交值与号，含 0 与两处 32 位回绕边界：任何输出的类型 9 的号都满足"最后完成值 < 号 ≤ 最后提交值"。
  - 模型里提交、完成、抢占应答与重提交交替 400 次：表头报出的号都在区间内并且在队。

## 开发板测试

工具：`kmtsmoke-arm64.exe`，源码在 `tools/kmtsmoke.c`。提交与多上下文用 `-Contexts K -Submits N`；页错误用 `-Fault`；挂死与 TDR 用 `-Hang -Timeout <ms>`；杀组用 `-Kill N -Contexts K -Submits N`。

判据：

1. 每个进入退役表的 fence 最终都会被报出（被抢占摘掉并重提交的、TDR 清表的除外），报出的 N 严格递增；连续完成的多项合并成一条，只报最大 fence。日志里没有 `not after the last reported`。
2. 多上下文先后完成时，后完成的 fence 压着不报，前项完成后一起报出。
3. monitored fence 在 `DMA_COMPLETED` 之后推进到用户态驱动给的值。
4. 作业带错或被杀组时，fence 仍按序报完成，日志出现 `finished with error`。
5. TDR 之后 `LastCompletedFenceId` 推进到 `LastSubmittedFenceId`，随后表被清空。
6. 抢占时先报已完成的 `DMA_COMPLETED`，再报 `DMA_PREEMPTED`。
7. 页错误与抢占同时发生（硬件调度关闭，制造页错误的探针与持续抢占渲染节点的桌面合成并行，连续 20 次）：没有蓝屏；每次肇事进程的设备被移除，其它进程仍然；每次页错误有一行 `pagefault: DMA_PAGE_FAULTED fence …`，写出报的号与来源。
8. 硬件调度打开时同一探针 20 次：没有蓝屏，页错误上报都是 `HWQUEUE_PAGE_FAULTED`。
9. 肇事进程在被抢占期间退出：没有蓝屏，日志有 `released without DMA_PAGE_FAULTED (context destroyed or its virtual machine closed)`。

> 注意：`DMA_COMPLETED` 有遗漏或值倒退会被 VidSch 判 0x119。看到 `not after the last reported` 时按 [troubleshooting.md](troubleshooting.md) 查。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-10 | 0.0.1010.2233 | 首次原生提交链：`DMA_COMPLETED fence 9` 报出，monitored fence 32 ms 推进到 1。 |
| 2026-10-10 | 未记录 | 退役表一次弹出 2 项（分页包与普通提交混合），只报最大 fence 269。 |
| 2026-10-11 | 0.0.1011.35 | TDR：杀组后带错报 `DMA_COMPLETED fence 3`，表空后补报 `DMA_PREEMPTED`。 |
| 2026-10-21 | 0.0.1021.1139 | 页错误杀组后 fence 带错按序退役。 |
