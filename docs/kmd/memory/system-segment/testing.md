# 系统内存段的测试

## 主机测试

`qai.c` 依赖 WDK 与内核结构，不直接进入用户态单测；生成驱动包或增量构建时编译显示与只计算两个变体，由编译期常量与 `C_ASSERT` 核对结构大小与接口版本条件。光圈段标志合成纯函数 `RkgQaiApertureSegFlags`（`driver/ddilevel.h`）编入 `test/hosttest_core.c` 的 `KMD-MEM-SYS` 组（运行 `test\run-core.ps1`），覆盖：

- 基础位 `0x5`（`Aperture | CpuVisible`）不含 `PopulatedFromSystemMemory`（`0x40`）。
- 未置预算组位时的段 1 标志 `0x00000185`（基础位 `0x5` 或入保留位 `0x180`，即改前的开发板实测值 `0x000001C5` 去掉 `0x40`）在五档 DDI 级别（27、29、30、31、32，接口版本 `0xC004`～`0x11007`，显示与只计算变体共用同一接口版本）及 WDDM 2.0 起点 `0x5023` 下合成 `0x00080185`（置 `LocalBudgetGroup`，不置 `ApplicationTarget` 与 `NonLocalBudgetGroup`）。
- 低于 `0x5023` 的接口版本（例如 WDDM 1.3 的 `0x4002`）以及未识别级别返回的 `0` 不置 `0x00080000`，保持 `0x00000185`。
- `KMD-MEM-SCAN apertureseg` 组核 `RkgDispCalcApertureSeg`（`driver/dispout_calc.c`）给的光圈段标志：未就绪 `0x185`、就绪 `0x585`，都不含 `0x40`。

判据：脚本输出主机自测的 `SELFTEST-CORE: PASS`，两个变体 `0 errors, 0 warnings`。

## 开发板测试

工具：内核日志里的 `qai:` 行；`gpudiag` 的查询计数。

1. 装包并重启开发板。
2. 打开内核日志，找 `QUERYSEGMENT4 first pass`。结果：`NbSegment out 1`，驱动只报光圈段一个。
3. 对照就绪与未就绪两种取值：未就绪时段基址 0、长 256 MiB；`vop_mmu` 就绪时段基址为光圈 IOVA、长 1 GiB、带 `DirectFlip`。

判据：

- 首趟与第二趟的 `NbSegment` 相同，恒为 1。
- 第二趟的 `stride` 不小于 96，`NbSegment` 不超过调用方传入的槽数。
- 没有 `W qai: QUERYSEGMENT4 second pass` 的槽位告警。
- 启动日志包含 `qai: segment 0 (aperture) flags 0x00080185`（就绪时加 `DirectFlip` 为 `0x00080585`）。
- 用户态本地段组预算采样行 `status=ok`、`segment_group=0`，活跃进程（例如 `dwm`）的 `current_usage` 非 0，与相邻时刻性能计数器 `\GPU Process Memory(*)\Shared Usage` 及稳态下的 `\GPU Process Memory(*)\Local Usage` 中同一进程、同一 LUID 的用量处于同一量级，`budget` 与相邻时刻 ETW `VidMmProcessBudgetChange`（`MemorySegmentGroup=0`）的 `NewBudget` 相等。

## 验证记录

下表记录是连续块（段 2）退役之前的路径读数，只作历史记录。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.1102 | 缺省 `NbSegment out 1`；设 `ScanSegMB` 后 out 2，系统接受第 2 段；删开关后回到 1 |
| 2026-10-20 | 0.0.1020.2224 | 设 `GpuDisplay` = 1 时第 2 段 128 MB，`NbSegment out 2`；缺省仍为 1 |
| 2026-10-21 | 0.0.1021.1139 | 第 2 段 128 MB，`NbSegment out 2` |
