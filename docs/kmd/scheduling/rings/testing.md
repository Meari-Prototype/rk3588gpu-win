# 命令环与门铃的测试

主机自测覆盖指令编码与环的纯逻辑。开发板上验证的是：写环之后固件确实执行了作业，seqno 与门铃号符合规则。

## 主机自测

```
pwsh -NoProfile -File test\run-core.ps1
```

- 组名 `KMD-SCH-RING jobseq`，编进 `driver/jobseq.c`，与其余纯逻辑库一起运行。
- 覆盖：CS_FEATURES 解码与寄存器参数、三组参数下的 16 条指令逐条比、环大小校验、环空间、回绕写入、`extract` 归属。
- 期望输出：`KMD-SCH-RING jobseq 22 passed, 0 failed`、`RESULT: PASS`、`SELFTEST-CORE: PASS`，退出码 0。
- 全量输出在 `test/out/core/hosttest_core.txt`。

## 开发板测试

判据都在内核日志里，用 `GpuLogPersistIfOpen` 落盘后的文件读（`driver/log.c`）。

| 判据 | 怎么看 |
|---|---|
| 作业写进了环 | `sched: fence ... (push #N)` 行的 `ring [起, 止)` 长度是 0x80。这一行前 32 次每次都写，之后每 1024 次一行（[内核日志](../../diagnostics/kernel-log/reference.md)的“限频的行”），逐个作业核对只看前 32 行；之后看 `#N` 是否前进与 `sched counts` 的 `pushed` |
| seqno 按队列递增 | 同一 `CS` 号的连续 push 行（前 32 次逐次都有），`seqno` 每次加 1。开发板实测 |
| 同步地址与绑槽日志一致 | `sched: wddm group ... bound` 行的 `syncobjs` 加队列号乘 16，等于 push 行的 `sync`。开发板实测 |
| 门铃号 = 槽号 + 1 | `doorbell` 字段在 CSG 0 为 1，CSG 1 为 2。开发板实测 |
| 用户态指令流真的执行了 | 旧私有接口的 `counter += 1` 用例返回 ok。开发板实测 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 0.0.1008.1840 | 旧私有接口的 GROUP_SUBMIT 写环、写门铃寄存器后固件执行了 CS 流并完成。 |
| 2026-10-11 | 0.0.1011.1223 | 队列 0～2 的同步对象地址相差 16 B，队列门铃号是 1。 |
| 2026-10-21 | 0.0.1021.2025 | WDDM 提交按队列递增 seqno，环位置每个作业加 0x80；`sched counts` 的 `jobs` 与 `pushed` 相等（`jobs 49 pushed 49`）。 |

## 未覆盖

- 日志打印的是单调偏移，看不出环内回绕；回绕只在主机自测里验过。
- 没有专门制造环满。环满时推入会停在队头，等固件前移 extract。
- 空流标记没有在板上日志里出现。用户态当前不提交空流，空包走的是另一条按序完成的路径。
- 64 KiB 环与多队列同时大量在途的组合没有单独核对 `[推断]`。
