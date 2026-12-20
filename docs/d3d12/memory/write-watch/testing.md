# 写监视堆的测试

本文件写写监视堆建堆参数的单测与开发板上的检查。运行时的路径见 [design.md](design.md)，标志、参数与探针字段见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`D12-MEM-HEAP (object)` 一行的 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测在 `tests/d3d12_heap_test.c` 的 `case_write_watch_heaps` 里，与堆对象的其他用例同一个程序。

## 单测的用例

| 覆盖的内容 | 期望 |
|---|---|
| 开发板实测的写监视上传堆描述 | 建成行写出 `MemoryPool=0, CPUPageProperty=1, Flags=0x0000002e`；分配私有数据、取整后的大小、GPU 地址对齐、CPU 可映射与内存对象属性与参数相同的普通堆逐项相同（`memcmp` 为 0） |
| 写监视回读堆描述 | 同上，`CPUPageProperty=2` |
| 取掉写监视位的同参数描述 | 与写监视堆得到同一个结果，没有拒绝行 |
| DDI 标志里出现 0x200（单独或与 0x2e 混合） | 按未知位拒绝，拒绝行写出 `Flags` 与取值 |
| `CPUPageProperty=NOT_AVAILABLE`（0）、`MemoryPool=L0` | 建堆成功，映射返回 `E_INVALIDARG`，拒绝行写出堆对象、`hAllocation`、`CPUPageProperty=0` 与原因 |
| `MemoryPool=L1`（1）、`CPUPageProperty=NOT_AVAILABLE` | 建堆成功，映射同样拒绝 |
| 用例结束 | 存活分配数回到用例开始时的值 |

## 真实输入

- 堆描述取开发板实测的写监视堆：`ByteSize=65536`、`Alignment=65536`、`MemoryPool=0`、`CPUPageProperty=1`（回读堆为 2）、`Flags=0x2e`、两个节点掩码为 1。
- API 侧的标志取事实：写监视堆 `0x2c0`，手动写入跟踪堆 `0x20c0`；核心级与 11_0 的建堆结果相同。
- `CPUPageProperty=NOT_AVAILABLE`（0）与 `MemoryPool=L1`（1）是 DDI 的合法取值，各输入一次；它们不该出现在普通 CPU 可见堆上，用例核对驱动仍按参数拒绝映射。
- 分配句柄取开发板实测的 `0x40000740`，运行时堆资源句柄取相邻值。

## 开发板上的检查

运行 `d3d12probe -mem`，按下面的读数列判定：

1. `default` 的 `create_hr=0x80070057`，用户态驱动日志没有这个堆的入口行。
2. `upload`、`readback`、`custom_wc`、`custom_wb` 都建成，每行 `ww_ret=0`、`count=3`、`gran=4096`、`offsets=0x0,0x5000,0xf000`、`reset_count=0`；11_0 上 `data_fnv=0x83d09dc5`。
3. `gpu_upload` 在 11_0 建成、核心级由运行时返回 `0x80070057`，此时 `judged=0`。
4. `mem_manual_track` 的 `manual_track=0`、`create_hr=0x80070057`，PASS。
5. 用户态驱动日志里写监视堆的建堆行是 `MemoryPool=0 CPUPageProperty=1` 或 `2 Flags=0x2e`，没有写监视位。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | — | 开发板，两个架构，11_0：`default` 返回 `0x80070057`；`upload`、`readback`、`custom_wc`、`custom_wb`、`gpu_upload` 五种建成，写监视三页、复位后 0 页，`data_fnv=0x83d09dc5`；`mem_manual_track` 的 `create_hr=0x80070057` |
| 2026-11-28 | — | 开发板，两个架构，缺省核心级：`default` 返回 `0x80070057`；`upload`、`readback`、`custom_wc`、`custom_wb` 建成，写监视三页、复位后 0 页；`gpu_upload` 由运行时拒绝（`judged=0`） |
| 2026-11-28 | — | 开发板，用户态驱动日志：建堆行 `ByteSize=65536 Alignment=65536 MemoryPool=0 CPUPageProperty=1\|2 Flags=0x2e`；`default` 与手动写入跟踪的组合没有入口行 |
| 2026-11-28 | — | 电脑，`D12-MEM-HEAP (object)`：0 失败；写监视堆与参数相同的普通堆逐项相同；0x200 按未知位拒绝；`NOT_AVAILABLE` 与 L1 的映射拒绝写出字段与取值 |
| 2026-11-28 | — | 电脑，WARP 的 `-mem`：五种堆都建成，写监视三页、复位后 0 页；`default` 与手动写入跟踪的组合由运行时拒绝 |
| 2026-11-29 | 30.0.1129.20 | 开发板，两个架构，缺省核心级：`-mem` 30/0；`mem_write_watch PASS`，`upload`、`readback`、`custom_wc`、`custom_wb`、`gpu_upload` 五种建成，写监视三页、复位后 0 页，`data_fnv=0x83d09dc5`；`default` 返回 `0x80070057`；`mem_manual_track PASS` |
