# 上下文与任务组的测试

## 主机自测

本模块没有主机单元测试。`driver/ddi_ctx.c` 与 `driver/group.c` 依赖 WDK 和硬件，主机自测不编译它们；`test/run.ps1` 编译 `test/hosttest.c`、`driver/csffw.c`、`driver/mcupt.c` 的纯逻辑，覆盖固件解析、uapi 布局和页表。

可以离线检查的部分：

```
pwsh -NoProfile -File test\run.ps1
```

结果：固件解析与 uapi 布局的检查通过，末行 `SELFTEST: PASS`。它不覆盖上下文 DDI 和组生命周期。

## 开发板测试

### 工具与命令

| 工具 | 命令 | 看什么 |
|---|---|---|
| kmtsmoke | `kmtsmoke-arm64.exe -Contexts 8 -Submits 16` | 多上下文建毁、组绑槽、组计数平衡。 |
| kmtsmoke | `kmtsmoke-arm64.exe -Queues 3` | 一个普通上下文带 3 个队列，一次提交带 3 条独立流。 |
| kmtsmoke | `kmtsmoke-arm64.exe -Queues 8` | 队列数到本板 CS 槽上限；超过时工具自己拒绝。 |
| kmtsmoke | `kmtsmoke-arm64.exe -Kill 6 -Contexts 8 -Submits 16` | 进程被杀时上下文和组的拆除、计数平衡。 |
| kmtsmoke | `kmtsmoke-arm64.exe -Hang -Contexts 4 -HoldMs 3000 -GroupState` | TDR 后组置 `DEAD`，上下文销毁后计数平衡。 |
| kmtsmoke | `kmtsmoke-arm64.exe -Fault -GroupState` | 页错误杀组，组的 `FATAL_FAULT` 状态。 |

### 判据

- 普通上下文建成后日志有 `ddi: create context ... (wddm group N)` 与 `sched: wddm group N built ... not bound`；建组时点组未绑槽。
- 组第一次有作业且根表已记录后出现 `sched: wddm group N bound: CSG ...`；日志里的 `root` 来源是 `SetRootPageTable` 或 `lvl-3 UPDATE`。开发板实测。
- `-Queues 3` 与 `-Queues 8` 都应通过：`SMOKE-33 ... slots_ok=3/3`，8 队列组也能建成。开发板实测。
- 多上下文轮结束时 `sched counts` 的 `ctx A/B` 应相等，`bind` 的 `fail` 为 0。开发板实测。
- 普通上下文回给 dxgkrnl 的 `ContextInfo` 应为 `dma 65536 segset 0x1 priv 336 alloclist 0 patch 0 caps 0x3`。开发板实测。
- GDI 空上下文应为 `flags 0x6`、`private 0 bytes`，`ContextInfo` 为 `segset 0x1 ... alloclist 256 ... caps 0x1`。开发板实测。
- TDR 后日志出现 `sched: pre-reset group N ... culprit` 或 `innocent`，随后该上下文上的提交只按取消完成，不再上 GPU。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-11 | 0.0.1011.331 | 3 队列和 8 队列的普通上下文都建成并工作，多队列提交前进。 |
| 2026-10-12 | 0.0.1012.319 | 多上下文轮建毁平衡（`ctx 30/30`），日志出现 `bound: CSG 7`，第 8 个槽也被用过。 |
| 2026-10-15 | 0.0.1015.1609 | GDI 空上下文建成，段集合 0x1、分配列表 256。 |
| 2026-10-15 | 0.0.1015.2117 | 普通上下文段集合改 0x1 后，Blt / flip 交帧不再蓝屏。 |
| 2026-10-16 | 0.0.1016.1623 | 普通上下文 `ContextInfo` 为 segset 0x1、caps 0x3；组按根表绑槽。 |

## 未覆盖的路径

- 64 个组的准入门没有在板上遇到；日志中没有 `64 WDDM groups already exist`。
- 进程没有预留区时的 `STATUS_INSUFFICIENT_RESOURCES` 没有单独构造；正常创建进程都会带预留区。
- 系统上下文残留到 `DestroyDevice` 的路径没有在板上触发；日志中没有 `context(s) still open` 非 0 的记录。
