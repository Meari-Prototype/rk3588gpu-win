# 固件地址空间的测试

- 文档号：`KMD-FW-AS`。

## 主机自测

`mcupt.c` 是纯逻辑，和驱动编进同一个主机自测；表页来自模拟的物理地址分配器，不是池。

```
pwsh -NoProfile -File test\run.ps1
```

结果：末行 `SELFTEST: PASS`，退出码 0；`test\out\hosttest.txt` 的末行是 `RESULT: PASS`。

覆盖内容：

- 用真实固件镜像建 AS0 页表：根表、逐段映射、每段每页走表反查物理地址与属性。
- 未映射的 VA 不翻译：PROT 段、段间空洞、shared 段末尾之后。
- 重复映射同一页返回 `MCUPT_E_BUSY`。
- 描述符个数自检：L0 1 个、L1 1 个、L2 6 个、L3 等于 `PagesMapped`。
- 入口检查：对齐、VA < 2^48、PA < 2^40、模板低两位。
- 四个属性模板与 `McuPtAttr` 逐位相同。

```powershell
pwsh -NoProfile -File test\run-core.ps1
```

核心库自测的页表组（H3）另核对 `McuPtAttr` 的 8 种标志组合逐位等于手算值，以及 `McuPtLockRegion` 的锁定区计算。H3b 组核对 `McuPtVerify` 与 `McuPtFaultDecode`，用例见 [MCU 启动的测试 › 主机自测](../mcu-boot/testing.md#主机自测)。

## 开发板测试

本模块没有独立的板上工具，看 bringup 里装载（`GpuOpFwLoad`）的日志与两个查询的输出。

### 判据

- 出现 `fw: %u L3 pages mapped, %u table pages, pool used 0x%x of 0x%x (WC)`，页描述符数等于各段页数之和。
- 出现 `mmu: AS0 readback ...` 且三个寄存器与写入值相同、`status` 的 bit0 为 0。
- 随后 MCU 能启动并应答，说明 AS0 能取指取数。
- `AS_DUMP` 带 `RK3588GPU_AS_F_WALK` 查 MCU VA 0 时，`WalkPhys` 非 0、`WalkLevels` 为 4。
- `MCU_READ` 读 MCU VA 0x04000000 起的 64 字节，返回 shared 段控制区的内容。

### AS0 停用的次序

AS0 停用是寄存器序列，主机自测编不进，只在板上验证。

1. 普通重启 GPU 设备 10 次。每次 `StopDevice` 的日志里，`mmu: AS0 -> UNMAPPED done` 在 `mmu: AS0 disable: flush caches ... done` 之前；没有 `TIMEOUT`，没有 `E BROKEN`。每次 `StartDevice` 出现 `fw: MCU booted after`，设备的问题码为 0。
2. 整卡复位之后重启一次：按 TDR 测试的[造整卡复位](../../recovery/tdr/testing.md#造整卡复位)把开关 `EngineReset` 写 0 并重启 GPU 设备，运行 `d3d12probe -hang`（开发板上一次运行整卡复位两次），日志出现两行 `ResetFromTimeout done` 之后把 `EngineReset` 改回 1，再重启 GPU 设备一次：这一次重启既是要测的复位之后的启动，也让开关恢复生效。开关缺省开时 `-hang` 只引出单引擎复位，测不到整卡复位之后的停用。期望 `fw: MCU booted after`、`start device: engine reset 1`、问题码 0。失败时取 `fw: fault state after a failed FW_START`、`fw: AS0 page table check (CPU side)` 两行，以及其后的 AS0 停用、清缓存与 `mcu:` 各行；不再重启，按[恢复脚本](../../../install/setup/recovery/README.md)恢复。

### 工具

| 工具 | 命令 | 看什么 |
|---|---|---|
| `gpudiag.ps1` | `gpudiag state` | `PoolPhys`、`PoolSize`、`PoolUsed`、`PtRootPhys`、Flags 的 bit0 与 bit4 |
| `gpudiag.ps1` | `gpudiag as0 [va] [-As n]` | `AS_DUMP`：AS 寄存器与页错误状态；给了 `va` 就带 `RK3588GPU_AS_F_WALK` 走表 |
| `gpudiag.ps1` | `gpudiag mcu <va> [len]` | `MCU_READ`：按 32 位字与 ASCII 打印 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-08 | 0.0.1008.324 | 首次上板建 AS0 并启用成功：9 张表页、224 个页描述符、池 4 MiB write-combine，回读与写入一致 |
| 2026-10-21 | 0.0.1021.2025 | 同一套建表与启用流程在 WDDM 驱动包下重复成功，AS0 回读 status 0 |

## 未覆盖项

- `AS_ACTIVE` 超时（命令前后任一段）没有在板上触发。
- 池分不到、池不满足 4 KiB 或 4 GiB 约束、2 MiB 档、`PAGE_NOCACHE` 档都没有在板上出现。
- 表页不足导致的 `MCUPT_E_NOMEM` 没有在板上出现。
- `MCU_READ` 跨到未映射页、`AS_DUMP` 的 `As` 取 1～7 都没有在板上运行过。
- 池的分配、发页、反查与释放（`mem.c`）和 AS0 的启用与停用（`mmu.c`）不在主机自测里，只有板上验证。
