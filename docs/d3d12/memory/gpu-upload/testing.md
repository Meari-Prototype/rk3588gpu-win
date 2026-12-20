# GPU 上传堆的测试

本文件写能力 1080 的单测与 GPU 上传堆在开发板上的检查。行为见 [design.md](design.md)，日志行与探针字段见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`D12-LOAD-CAPS` 一行的 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

## 单测的用例

用例在 `tests/d3d12_caps_test.c` 的 `case_options_0098` 里，与能力查询的其他用例同一个程序：

| 覆盖的内容 | 期望 |
|---|---|
| 四个驱动等级各查一次（NULL、core、generic、11_0） | 返回 `S_OK`，`L1MemoryFullyCpuAccessible` 为 `TRUE` |
| `DataSize=4` 时结构的字节 | 第 5 个字节保持调用方的 `0xAA`，说明只写了结构的 4 个字节 |
| 日志 | 含 `pfnGetCaps: Type=1080 DataSize=4 answer=L1MemoryFullyCpuAccessible=TRUE` |
| `DataSize=8` | 返回 `E_INVALIDARG`（0x80070057），`pData` 一个字节都不变，日志写出 `DataSize=8` 与接受的 `DataSize=4` |
| 能力查询汇总表 | 1080 一行的期望是 `answer=L1MemoryFullyCpuAccessible=TRUE`，其余各行不变 |

## 真实输入

- `DataSize=4` 取自开发板实测：运行时的查询是 `pfnGetCaps: Type=1080 DataSize=4`。
- GPU 上传堆的期望属性取自开发板实测的 `uma=1`、`ccuma=0`：`CPUPageProperty=2`（`WRITE_COMBINE`）、`MemoryPoolPreference=1`（`L0`）；WARP 的 `ccuma=1` 给出 `3`、`1`，作为对照输入一次。
- 堆的 DDI 参数取自开发板实测的建堆行：`ByteSize=65536`、`Alignment=65536`、`MemoryPool=0`、`CPUPageProperty=1`、`Flags=0x2e`。

## 开发板上的检查

在本驱动的设备上运行 `d3d12probe -mem`，GPU 上传堆一项按下面的读数列判定：

1. `mem_heap_caps` 一行里 `gpu_upload=1`。
2. `mem_gpu_upload` 的 `PASS`：`create_hr=0x00000000`、`cpu_to_gpu_fnv=0x37929dc5`、`gpu_to_cpu_fnv=0x83d09dc5`、`mismatch=0`。
3. 用户态驱动日志有 `pfnGetCaps: Type=1080 DataSize=4 answer=L1MemoryFullyCpuAccessible=TRUE`。
4. 同一个 GPU 上传缓冲的建堆行是 `MemoryPool=0 CPUPageProperty=1`（DDI 的 L0、写合并）。
5. 开发者模式的读取值 `AllowDevelopmentWithoutDevLicense` 为 1。

核心级设备上运行时在调用驱动之前拒绝 `GPU_UPLOAD`，`mem_gpu_upload` 记 SKIP；此时核对 `gpu_upload=1` 与用户态驱动日志里没有这个堆的入口行即可（[design.md](design.md) 的"核心级设备上的拒绝"）。

## 验证记录

| 日期 | 范围 | 结论 |
|---|---|---|
| 2026-11-28 | 开发板，两个架构，11_0 | `mem_heap_caps` 的 `gpu_upload=1`；`mem_gpu_upload PASS`（`props_cpu=2 props_pool=1`、两个方向 `mismatch=0`）；建堆行 `MemoryPool=0 CPUPageProperty=1 Flags=0x2e` |
| 2026-11-28 | 开发板，两个架构，缺省核心级 | `gpu_upload=1`；`GPU_UPLOAD` 的提交缓冲由运行时返回 `0x80070057`，用户态驱动日志没有这个堆的入口行；探针改为记 SKIP 之后的板级核对未验证 |
| 2026-11-28 | 开发板，用户态驱动日志 | 收到 `pfnGetCaps: Type=1080 DataSize=4` 的查询；运行时的 `GPUUploadHeapSupported` 为 1 |
| 2026-11-28 | 电脑，`D12-LOAD-CAPS` | 0 失败；1080 四档回答 `TRUE`，`DataSize=8` 返回 `E_INVALIDARG` 且不写 `pData` |
| 2026-11-29 | 开发板，两个架构，缺省核心级（30.0.1129.20） | `-mem` 30/0：`mem_gpu_upload PASS`（`props_cpu=2 props_pool=1`、`supported=1`、`create_hr=0x00000000`、`mismatch=0`）；`mem_heap_caps` `gpu_upload=1` |

`L1MemoryFullyCpuAccessible=TRUE` 的回答已在开发板上核对。
