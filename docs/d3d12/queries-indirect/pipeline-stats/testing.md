# 管线统计的测试

本文件写管线统计在电脑上的单测分组与上板时要核对的项。判定与理由见 [design.md](design.md)，表项与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 套件与程序 | 分组 | 覆盖的内容 |
|---|---|---|
| `D12-CMD-TSQ (query heap)`（`tests/d3d12_query_heap_test.c`） | 统计的开始与结束 | 开始之前开着的通道先被结束（后端总表里 `end_rendering` 在 `begin_query` 之前）；开始与结束各一条记录，`precise` 为 0、`reset` 为 1；两类统计堆都录 |
| 同上 | 拒绝 | 遮挡查询落到统计堆上（类型与堆不对应）、两个入口的下标越过查询个数，各写一行原因、不录 |
| 同上 | 统计池的建立与初始化 | `PIPELINE_STATISTICS` 建一个统计池、统计位前 11 位全开；`PIPELINE_STATISTICS1` 先建网格图元池，建成时统计池为 13 位，无法创建时退回 11 位并写原因；建池失败注入回 `E_NOTIMPL` 并拆池一次；首次提交时经查询堆的初始化认领（`d3d12_query_heap_claim_init`）初始化两个池，同一批只初始化一次 |
| `D12-PVK-DEV`（`tests/d3d12_cmd_panvk_cases.c`、`tests/d3d12_queue_panvk_cases.c`） | 真后端的统计入口 | 建 4 个槽的统计池（11 位全开），开始（`precise` 假、`reset` 真）、结束、按步长 88 复制，命令缓冲正常结束；步长 4 与 80 各被拒一次并写一行原因；建池类型为流输出统计、遮挡池带统计位各被拒一次；遮挡池与统计池各交一次首次提交初始化，提交返回成功、点前进 |
| `D12-PVK-DEV`（`tests/d3d12_panvk_device_test.c`） | 启用特性 | 交集函数的名单是一百零五项（含光线追踪的 `ray_tracing_pipeline` 与 `rayTraversalPrimitiveCulling`）；假 kmod 设备上建出的内部逻辑设备，`occlusionQueryPrecise`、`pipelineStatisticsQuery` 与 `hostQueryReset` 为真；四项网格特性随扩展与开关启用；名单之外的特性不启用 |
| `D12-PVK-API (C)`、`D12-PVK-API (C++)`（`tests/d3d12_panvk_api_test.c` 与 `.cpp`） | 符号解析 | 新增的主机复位、开始查询与结束查询三个入口的函数指针各解析一次 |

运行命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_query_heap_test d3d12_panvk_device_test"
```

通过的条件是两个程序的末行分别为 `d3d12_query_heap_test: PASS (0 checks failed)` 与 `RESULT PASS`。

## 开发板上的检查

上板另核对（`d3d12probe.exe -qry` 与 `-draw`，脚本 `$env:RK_D3D12_LEVEL='11_0'`；探针由另一个包写）：

- `qry_stats`：与 WARP 上同一子测试逐项相同；对 D3D11.3 功能规范允许偏多的项（例如裁剪计数），取值不少于 WARP。`PSInvocations` 例外：规范允许这一项包含或不包含 2×2 块里的辅助像素（[参考: ext-src/d3d11-functional-spec/D3D11_3_FunctionalSpec.htm 的管线统计一节："The value of PSInvocations may include or exclude helper pixels(3.5.7) for 2x2 stamps."]），WARP 计入辅助像素，开发板不计；开发板上这一项可以比 WARP 少。一行 `PASS`，末行 fail 为 0。
- 探针输出里 PanVK 写的内部设备建成行（`MESA: info: panvk_d3d12: internal logical device ready: …, enabled features: …`，每个适配器一行；这一行不在驱动日志里）的启用特性一段含 `occlusionQueryPrecise=1, pipelineStatisticsQuery=1, hostQueryReset=1`。
- 启用 `pipelineStatisticsQuery` 改变了片元着色器的编译，因此另运行一条回归：`d3d12probe.exe -draw` 的末行 fail 与这一项启用之前的驱动包相同。
- 驱动日志里除探针有意的反例之外不出现统计池与开始、结束的拒绝行，同一原因只写第一次。
- 统计查询在渲染通道外开始与结束：带详细开关时日志里 `end_rendering` 在 `begin_query` 之前；上板运行时没有引擎复位。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.323 | 开发板（arm64，两个 GPU 适配器，`RK_D3D12_LEVEL=11_0`）：`TEST qry_stats PASS` 两遍。两个适配器的读数相同：`IAVertices=3 IAPrimitives=1 VSInvocations=3 GSInvocations=0 GSPrimitives=0 CInvocations=1 CPrimitives=1 PSInvocations=2016 HSInvocations=0 DSInvocations=0 CSInvocations=128`；电脑上 WARP 除 `PSInvocations=2112` 之外逐项相同，差的 96 是 WARP 计入的辅助像素，规范允许。探针输出的内部设备建成行两遍都含 `occlusionQueryPrecise=1`、`pipelineStatisticsQuery=1, hostQueryReset=1`。回归：`-draw` 40 行与 30.0.1118.242 相同（末行 `pass=36 fail=2`，两个失败是着色器缓存的 `draw_wire`），`-cmd`、`-compute`、`-gsh` 与上一包相同；内核日志 E 级 0，`unreleased after teardown` 全为 0 |
