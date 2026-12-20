# ETW 与标记的测试

本文件写分配日志与标记的单元测试、电脑上的探针自测、上板时要核对的项与验证记录。流程见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)，系统规则见 [platform.md](platform.md)。

## 单元测试

命令里的 `<mesa 工作树>` 与 `<构建目录>` 取本任务所在的工作树，例如 `mesa\src\mesa-26.0.8` 与 `mesa\build\f-d12-x64`。每个目标编完直接运行 exe，不运行整档测试。每组的命令由目标名代入下面两条：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "<目标>"
<构建目录>\src\panfrost\d3d12\<目标>.exe
```

| 组名 | 覆盖内容 | 目标 |
|---|---|---|
| `D12-LOAD-ADPT` | provider 的注册计数：打开一个适配器后计数为 1、关闭后回到 0；同一进程两个适配器为 2，第二个不写关键行；设备持有一个引用时关闭适配器计数不减，销毁设备后才回到 0；打开在注册之前失败时计数不变 | `d3d12_adapter_test` |
| `D12-MEM-HEAP (object)` | 运行时堆在导入成功之后设属主为堆的驱动句柄；驱动自建的内嵌堆不设；打开的堆设属主为打开出的堆；销毁时属主在 `memory_free` 之前清 0（按假后端的调用序号核对）。输入取开发板实测的堆大小 262144、对齐 65536 与分配句柄 | `d3d12_heap_test` |
| `D12-MEM-BUF (object)` | 提交资源把同一块分配的属主从堆改成资源；放置资源挂 `Packed` 记录，六个字段与堆的分配句柄、偏移、分配大小相同；销毁的第一步解除记录；与堆一起建出的资源不挂记录 | `d3d12_resource_test` |
| `D12-SHR-RES (create)` | 打开的缓冲与打开的纹理把同一块分配的属主改成打开出的资源；打开失败不设 | `d3d12_shared_test` |
| `D12-CMD-LIST (object)` | 不带 `ENABLE_MARKERS` 的列表与改动前相同；带 0x1 的列表按判定建查询池、内嵌堆（私有标志 0x40）、缓冲并驻留一次，`pfnSetMarker` 记下标 2 起的低位并写时间戳，关闭时写下标 1、一次拷进历史缓冲；判定为关时只写一行原因 | `d3d12_cmd_list_test` |
| `D12-CMD-LIST (marker state)` | 标记纯函数：连续三个标记的下标 2～4、高位变化只计数、容量 1022、重试时刻的边界、历史缓冲头的 16 字节 | `d3d12_marker_test` |
| `D12-QUE-SUB` | 提交一侧的标记收集：一张带历史缓冲的列表按列表次序组一项，多项同序同数；同一张列表一次调用里只一项；没有带历史缓冲的列表时调原来的 `queue_submit`；历史缓冲头 16 字节；`RenderCBSequence` 从 1 起、回绕跳过 0；后端表缺项时退回并写一行原因 | `d3d12_queue_test` |
| `D12-LOAD-CAPS` | 1071 按判定回答：开关打开且内核能力位在时输出 `TRUE`（摘要 `SupportedBatchedMarkers=TRUE`），开关关闭或能力位缺时 `FALSE`；`DataSize` 0、3、8 与改动前相同回 `E_INVALIDARG` | `d3d12_caps_test` |
| `D12-INTG-ETW` | provider 的注册计数、登记表的建删、事件 1/2/3 的负载、改属主时的事件、rundown（`overlap` 与注销路径同样核对） | `pan_wddm_umdetw_test`、`pan_wddm_kmod_umdetw_test`（`<构建目录>\src\panfrost\lib\kmod\`） |

- 假后端把属主调用单独记一份，序号与内存调用共用，用例据此核对属主在放掉内存对象之前还是之后。
- 开发板的取值（堆的大小、对齐、分配句柄）按原样输入；尚无实测的取值按 SDK 头逐个输入。

## 电脑上的探针自测

工具是 `mesa/tests/out/x64/d3d12probe.exe`。`-etw` 组不开窗口、不画任何东西，电脑上运行：

```
<工作树>\mesa\tests\out\x64\d3d12probe.exe -etw -warp -hold 0
```

判：八行对象读数的 `hr` 都是 0；`heap` 的 `size=262144`；两个放置缓冲的 `size=65536`、`offset` 为 0 与 65536；`committed_buf` 与 `upload_buf` 的 `size=65536`；`committed_tex` 的 `size=262144`；`-hold 0` 时 `released=placed_buf1` 与 `released=all` 两行之间只有释放对象的时间；`etw_markers` 的 `record_hr=0x00000000`、`wait=0`；末行 `RESULT pass=3 fail=0 exit=0`。

`-etw -core -warp` 的三项都打 `SKIP` 与 `reason=core_level`。电脑上的 WARP 没有本驱动的适配器，`hr` 全 0 只证明探针的步骤可用，分配日志本身的判据在开发板上。

- `-hold <毫秒>` 取 0～600000，缺省 10000；`0` 表示释放第一个放置缓冲之后不等待。
- `-Luid <高>:<低>` 让三项子测试只在这个 LUID 的适配器上运行（写法同 `D12P-ADAPTER` 行的 `luid=`）；LUID 不在目标适配器里时写一行原因，退出码为 1。
- 看门狗按要运行的适配器数 n 取 `max(60000, n × (2000 + hold) + 30000)` 毫秒，开始时打印 `D12P-ETW plan adapters=<n> hold_ms=<毫秒> limit_ms=<限时>`；超时打印一行 `WATCHDOG` 与 `RESULT ... exit=4` 之后终止进程。

## 上板时要核对的项

### 分配日志

两个架构各运行一次。驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`；探针打印的对象大小与 GPU 地址记进验证记录。

1. 按[用户态驱动的分配日志](../../../kmd/diagnostics/etw/testing.md)的"开发板上采集"开采集。采集窗口（`-Seconds`）要覆盖 `10 s + 适配器数 × (2 + hold) s` 以上：10 s 给启动与建设备，每个适配器保持 `2 + hold` 秒（`hold` 按秒计）。给 `-Luid` 时适配器数为 1，`-hold 40000` 要 52 s 以上，取 `etw-capture.ps1 -Seconds 60 -WprSeconds 5`。
2. 先运行一次 `.\d3d12probe.exe -caps`，从 `D12P-ADAPTER` 行取本驱动适配器的 `luid=`。脚本打印 `now run the test program` 之后，在另一个管理员会话运行：

   ```
   $env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -etw -hold 40000 -Luid <高>:<低>
   ```

   探针末行为 `exit=0`、没有 `WATCHDOG` 行，才继续解码。

3. 等脚本打印 `RESULT: fail=0`，把 `umd.etl`、`dxgk.etl`、`umdrundown.etl` 与 `etw-capture-<时间>.txt` 拷回电脑。
4. 解码本次探针进程：`pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl -ProcessId <探针进程号>`；再不带进程号解码 rundown。
5. 判据照[解码与判读](../../../kmd/diagnostics/etw/testing.md)的表，另加下面几条：
   - `records` 大于 0；`left open` 与 `unmap without map` 都是 0；`anomalies` 里没有 `owner is non-zero but semantic`、`internal allocation with semantic 0`、`size is zero`。
   - 同一个 `hDxgAllocation` 上有两条 `Packed` 记录，`Offset` 为 0 与 65536、`Size` 都是 65536；`placed_buf1` 的解除早于探针退出，与探针的 `released=placed_buf1` 时刻相符。
   - 提交缓冲、上传缓冲与提交纹理各有一条属主非 0、`Semantic` 0 的记录。
   - 描述符堆与查询堆背后是内嵌堆：它们的记录属主为 0，`Semantic` 按标签（5～7 之一），不按属主判。这两类对象在本驱动里建在内嵌堆上，没有自己的运行时分配，属主无从设。
   - 堆的分配记录与放置缓冲的记录在同一块分配上，属主分别是堆与资源。
   - rundown（不加进程号）里有探针进程的事件 2，条数与采集窗口内现存的映射相符。
6. 对照：同一会话里运行一次 `d3d11probe` 的一项绘制，解码结果与上一包相同，证明采集链路正常。

### 标记

标记的数据流与历史缓冲的用户态一侧已接通（[design.md](design.md) 的"标记"与"提交一侧"）。开发板判据的切片在同目录 `board-checks.psd1`：前提（GPU 设备 `PNPPROB 0 OK` 与 `-caps` 读到的 `markers=1`）、缺省状态的 `default` 切片、回退开关的 `off` 切片。切片表达不了的步骤按下面执行：

1. **WPR 会话**：判据第 2 条要开内置 GPU 档：`wpr -start GPU -filemode`，运行完 `wpr -stop <文件>`。切片不控制 WPR，开与关在这一步做；采集期间运行 `d3d12probe.exe -etw -hold 5000`。
2. **WPR 期间的读数与判据**（D3D12 日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log`）：
   - 列表建立行 `created: type 0, queue flags 0x<…>, flags 0x1` 或 `0x3`（`ENABLE_MARKERS` 或两者都有）；有 `markers: command list … history buffer created: allocation 0x<…>, 1024 timestamp slots` 行；
   - 至少一行 `markers: queue … submit RenderCBSequence <n>: <k> command list(s), <h> history buffer(s), <m> marker(s)`，`h` 等于 `k`，`k` 不大于同一次调用里带 `ENABLE_MARKERS` 的列表数（由同一份日志的建立行推出）；
   - 内核日志有这块分配的建立行，`flags2 4001`（`HistoryBuffer 0x4000` 与 `CpuVisible 0x1`），私有标志含 `0x40`（`RKG_ALLOC_PRIV_F_HISTORY_BUFFER`）；
   - 探针末行 `RESULT pass=6 fail=0 exit=0`；没有设备移除（驻留次数不足时系统把设备判错 `0x11`）；内核日志 `E` 行数与页错误数不比缺省状态多；
   - 只记读数：`pfnSetMarker` 参数的前 10 个值（判"同一列表内递增"，依据 `nc-d3dumddi-pfnd3ddi_setmarker.md` 的 "Increment the value of the APISequenceNumber"）；WPR 文件里 DxgKrnl 历史缓冲事件的个数（没有解码工具，只记个数）。
3. **有 `flags 0x1` 的列表但只有 `history buffer unavailable` 行**：只记返回码。判读属"无参考"第 1 条——没有一方对这台设备发 `D3DKMT_ESCAPE_HISTORY_BUFFER_STATUS`；据此补参考（反汇编 `D3D12Core.dll`，查 Escape 21 的调用点与条件），另写单。
4. **开 WPR 时仍是 `flags 0x0`**：只记读数。判读属"无参考"第 5 条——运行时另要它自己的 ETW 关键字；用加了 `Microsoft-Windows-Direct3D12` 提供程序（全部关键字）的 WPR 档采集一次，结果写进本文件。
5. **回归**（改了已上板的提交路径）：`d3d12probe.exe -draw`、`-present` 末行与上一包相同；Vulkan 的基本提交 `vkcompute` 末行 `RESULT pass=3`（出处：`docs/vulkan/commands/compute/testing.md` 的"计算三项"）；内核日志 `E` 行数与页错误数不增。
6. **判读表**：

   | 现象 | 先查 |
   |---|---|
   | 1071 仍答假 | 关键行的 `markers=` 与括号里的原因；VERSION 载荷的 `caps` |
   | 设备移除，内核日志里提交返回 `0xC0000001` | 历史缓冲的驻留次数（[design.md](design.md) 的"列表一侧"）；提交时的句柄是不是这台设备的分配 |
   | 有 `history buffer created` 但没有提交行 | 关闭时是否录了复制；提交时是否取到列表的历史缓冲；后端表是否有 `queue_submit_markers` |
   | 有提交行，但内核日志里这次提交没有历史缓冲 | PanVK 队列的提交模式（不是立即模式时丢弃）；是否走了硬件队列一路；最后一个包的判定 |
   | `-draw`、`-present` 或 `vkcompute` 变了 | 不带标记的提交是否逐字节相同（验收要点第 2 条） |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-29 | 30.0.1129.546 | 通过（两个架构）：`etw-capture.ps1` `RESULT: fail=0 files=3`；`d3d12probe -etw -hold 40000` `RESULT pass=3 fail=0 exit=0`，没有 `WATCHDOG`；按进程号解码 `records 112`、`left open 0`、`unmap without map 0`、`packed 2`、`bad payloads 0`、`RESULT: ok`；内核日志 `ControlEtwLogging enable=1` 与 `enable=0` 各一行 |
| 2026-12-05 | 30.0.1205.1712 | 标记现状（开发板实测）：不开 WPR（进程 6840）与开内置 GPU 档 `wpr -start GPU -filemode`（进程 7472）两次相同。每次建两个命令列表的参数行都是 `created: type 0, queue flags 0x7, flags 0x0, node mask 0x1, id 1`，即 `flags 0x0`、没有 `ENABLE_MARKERS`；两次都没有 `pfnSetMarker` 行。`pfnGetCaps: Type=1071 ... answer=SupportedBatchedMarkers=FALSE` 每次运行查询 2 次；类型 10 为 `qai: type 10 (HISTORYBUFFERPRECISION) in 4 out 16 -> 0x00000000`；探针两次末行都是 `RESULT pass=6 fail=0 exit=0`。只记录读数，不判失败 |
| 2026-12-06 | （未上板） | 提交一侧与 1071 接通；开发板判据见 `board-checks.psd1`，读数的上板结果尚未填入本表 |
| 2026-12-06 | 30.0.1206.1242 | 通过：切片 `default` 与 `off` 两个架构的探针六项都通过，结果行 `RESULT pass=6 fail=0 exit=0 skip=0`。当次判据的结果行少写末尾的 ` skip=0`，判为不通过；改判据后用同一份开发板输出重判通过 |
