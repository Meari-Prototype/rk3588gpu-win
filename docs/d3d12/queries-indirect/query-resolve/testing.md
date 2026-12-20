# 查询解析的测试

本文件写查询堆与查询解析在电脑上的单测分组与上板时要核对的项。判定与理由见 [design.md](design.md)，表项与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 套件与程序 | 分组 | 覆盖的内容 |
|---|---|---|
| `D12-QRY-RSLV (rules)`（`tests/d3d12_query_rules_test.c`） | 对照表 | 7 种查询堆类型 × 12 种查询类型（0～8、10，以及表外未定义值 9 与 11）逐个核对；遮挡堆收遮挡与二值遮挡、两类时间戳堆收时间戳、两类统计堆各收同名的一种、流输出统计堆收四种流、视频解码统计堆收一种；表外堆类型与查询类型一律对不上 |
| 同上 | 结果大小 | 遮挡、二值遮挡与时间戳 8，流输出统计 16，管线统计 88，管线统计 1 112，其余 0 |
| 同上 | 统计位 | 13 个位常量的位号、11 位与 13 位全开掩码的取值，两个统计结构的字段偏移与大小，三项的偏移 88、96、104 |
| `D12-CMD-TSQ (query heap)`（`tests/d3d12_query_heap_test.c`） | 建拆三类新堆 | 遮挡堆（`Count=4`）不建查询池，后端收到一块 32 字节的缓冲、一次映射与一次解除映射；假后端的可写映射先填 `0xCD`，映射后 32 字节全 0（去掉驱动的清零时这条断言在 32 处失败）；`PIPELINE_STATISTICS` 建一个统计池（11 位全开）；`PIPELINE_STATISTICS1` 建统计池与网格图元池两个，不变式成立时统计池为 13 位 |
| 同上 | 堆参数的拒绝 | 流输出统计（3）收下，内部设备没有报变换反馈查询时回 `E_NOTIMPL` 并写对象、类型、计数与取值；枚举跳过的 6 与 8 及更大值回 `E_INVALIDARG`；被拒时没有调后端。视频解码统计（4）不拒绝：堆与一块 `Count × 32` 字节的缓冲由本模块建出，映射保持到拆堆；本模块的解析入口不收它的查询，录制与解析归[视频辅助命令](../../../video/d3d12-video/aux-commands/README.md) |
| 同上 | 遮挡堆的失败注入 | 建缓冲、映射、建内部堆三处各失败一次：回后端的 `HRESULT`、写一行原因、按相反次序拆掉已建的对象 |
| 同上 | 统计池的失败注入 | 建池失败回 `E_NOTIMPL`，随后拆池一次，后端建与拆的次数相等 |
| 同上 | 遮挡的解析 | 堆缓冲的一段整段复制：`Start=1, Count=2` 时源偏移 8、大小 16；同一张列表里结束查询后立即解析时，汇集的派发在复制之前 |
| 同上 | 二值遮挡的解析 | 一次派发、推常量 `count` 为 2、源地址是堆地址加 8；前后各一次屏障 |
| 同上 | 两类管线统计的解析 | 统计三项的结果步长 88、目的 264 字节；统计 1 先填 0 共 336 字节，屏障之后按步长 112 复制 |
| 同上 | 时间戳的解析 | 四项时间戳堆（开发板实测序列：只结束 0、3）解析 0～3：一次 `cmd:copy_buffer`，源是堆的内联缓冲、偏移 0、32 字节，目的偏移 0；随后一道屏障（传输读 → 传输写）；不录 `cmd:copy_query_results`；一行"下标 1 从没有结束过、解析为 0"的原因。建堆时内联缓冲 32 字节、映射后全 0；`needs_init` 对时间戳两类为假、对管线统计两类为真 |
| 同上 | 解析的拒绝 | 目的偏移 4、目的区间越过缓冲、`Start+Count` 越过堆、遮挡堆上解析时间戳，各写一行原因、不录；`ElementCount` 为 0 时不录也不写原因 |

运行命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_query_rules_test d3d12_query_heap_test"
```

通过的条件是两个程序的末行分别为 `d3d12_query_rules_test: PASS (0 checks failed)` 与 `d3d12_query_heap_test: PASS (0 checks failed)`。

## 开发板上的检查

上板另核对（`d3d12probe.exe -qry`，脚本 `$env:RK_D3D12_LEVEL='11_0'`；探针由另一个包写）：

- `qry_occ`：全遮挡的结果为 0，半个屏幕被遮挡时结果在 64×32 个样本的范围内，一行 `PASS`。
- `qry_binary`：全遮挡为 0、半遮挡为 1，结果只有 0 与 1，一行 `PASS`。
- `qry_span`：两个绘制之间插入一次拷贝使渲染通道断开，结果是两段之和，一行 `PASS`。
- 驱动日志里除探针有意的反例之外不出现本模块的拒绝行，同一原因只写第一次。
- 解析读回的结果与同一子测试在 WARP 上的结果相同；管线统计的计数允许偏多的项按 D3D11.3 功能规范核对（见[管线统计的测试](../pipeline-stats/testing.md)）。
- 遮挡堆的解析没有引擎复位与页错误；堆的缓冲大小按 `Count × 8` 交出，`Count` 取探针里的取值。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.323 | 开发板（arm64，两个 GPU 适配器，`RK_D3D12_LEVEL=11_0`）：`-qry` 四项两遍 `PASS`，末行 `RESULT pass=8 fail=0 exit=0`。遮挡、二值遮挡与跨通道的解析读数与 WARP 相同（`occ_half=2048`、`bin_half=1`、`occ_span=2048`）；管线统计的解析读数见[管线统计的验证记录](../pipeline-stats/testing.md#验证记录)。没有引擎复位与页错误 |
| 2026-11-29 | 30.0.1129.954 | 开发板：`d12-regress.ps1 -Modules D12-QRY -Suite C:\rock5t\tests\vkd3d-proton\arm64` 测试集 `VKD3D-RUN: done tests=11 pass=9 fail=0 skip=0 crash=2 timeout=0`，两条崩溃是上游已知的 `test_query_heap_cpu_resolve_occlusion`、`test_query_heap_cpu_resolve_timestamp`；`test_resolve_non_issued_query_data` 由 30.0.1129.546 的 `Fail` 变为 `Pass`；探针 `qry` 8/0 |
