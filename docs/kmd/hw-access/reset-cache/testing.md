# 复位与缓存维护的测试

本模块只有开发板测试：四条序列都是寄存器动作，没有可以脱离硬件的分支。

## 主机自测

没有主机单测。命令字与超时的数值由编译期断言核对，例如 `GPU_SOFT_RESET == 0x101`、`GPU_FLUSH_CLEAN_INV == 0x00003304`。

## 开发板测试

先装上驱动包，再执行回归脚本 `run-stage2-t4b.ps1`，它覆盖上电、复位、TDR 与显存用例。本模块的判据是内核日志里的几行：

1. 上电与拆除：`gpu: soft reset (GPU_CMD 101) done`、`l2: power on done: L2_READY 00000001 L2_PWRTRANS 00000000`、`l2: power off done`。
2. 复位路径：`fw: engine reset: …` 之后有 `reset: done in … us`。
3. TDR：`tdr: ResetFromTimeout done in … us (stage 4, failed 0, hard reset 0)`；`hard reset 1` 表示经过了 CRU 硬复位。
4. 失败判据：出现 `TIMEOUT`、`BROKEN:` 或 `reset: FAILED` 即失败。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 0.0.1008.324 | 软复位、L2 上下电、清缓存都在板上通过；软复位 4.9～5.4 ms，L2 上电 4.2～4.8 ms |
| 2026-10-08 | 0.0.1008.1731 | 复位路径整段 22.6～47.2 ms，五次手动复位全部成功 |
| 2026-10-13 | 未记包号 | TDR 复位 4.8 ms 与 9.6 ms，`hard reset 0` |

## 未覆盖

- CRU 硬复位没有在板上执行过：需要软复位先超时才会执行，而板上从未出现软复位超时。
- `GPU_CMD = 0x201`（GPU 内部硬复位）没有执行路径，未测。
