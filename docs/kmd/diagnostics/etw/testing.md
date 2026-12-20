# ETW 事件与诊断报告的测试

本文件写采集步骤、解码命令、判据与验证记录。做法见 [design.md](design.md)，系统侧的规则见 [D3D 运行时的分配日志](../../../external/d3d-runtime/README.md#用户态驱动的分配日志)。

## 内核驱动的事件

1. 开会话：

   ```
   logman start rkkmd -p {396706f7-045a-57af-ac75-04ce12ebcd0e} 0xff 5 -o C:\rock5t\tmp\etw\kmd.etl -ets
   ```

2. 用 `gpudiag` 的引擎判死注入造一次 TDR，见[诊断计数与故障注入](../counters-fault-injection/README.md)。
3. 停会话：

   ```
   logman stop rkkmd -ets
   ```

4. 拷回电脑，转成文本：

   ```
   tracerpt kmd.etl -of CSV -o kmd.csv
   ```

   结果：依次有 `ResetRequest`、`ResetFromTimeout`（开始、结束）、`FirmwareHalt`、`FirmwareReload`、`RestartFromTimeout`，字段与同一时刻的日志行一致。

## `ControlEtwLogging`

1. 开一个只带 `DriverEvents` 的会话：

   ```
   logman start dxkdrv -p Microsoft-Windows-DxgKrnl 0x400 4 -o C:\rock5t\tmp\etw\dxk.etl -ets
   ```

2. 停会话：

   ```
   logman stop dxkdrv -ets
   ```

   结果：内核日志多两行 `ddi: ControlEtwLogging`，先 `enable=1 flags=0x0 level=4`，后 `enable=0`。

## 用户态驱动的分配日志

三个工具：板上采集 `tools\board\etw-capture.ps1`、采集档 `tools\board\umdlog.wprp`、电脑上解码 `tools\etw-umd-decode.ps1`。provider 与负载格式见 [design.md](design.md#用户态驱动的分配日志)。

### 解码脚本的自测

1. 在电脑上运行：

   ```
   pwsh -NoProfile -File tools\etw-umd-decode.ps1 -SelfTest
   ```

   结果：末行 `selftest: PASS (47 report lines match, 2 xml events match)`，退出码 0。

2. 报告与脚本内的预期表逐行比对，不一致时打印 `selftest: line N differs` 并以退出码 1 结束。

- 自测只用脚本内的 19 条样例负载与一段内置的 `tracerpt` XML，不读 `.etl`、不连开发板。
- 样例覆盖事件 1、2、3，`Packed` 与 `Renamed` 位，属主 0 的内部分配，重命名的一对 1/3。
- `Semantic` 取遍 0～5 与范围外的 `0x10000`，`Get-SemanticName` 的每个分支都走到。
- 异常各有一条：`Size` 为 0、属主非 0 但 `Semantic` 非 0、内部分配 `Semantic` 为 0。
- 坏负载两条：只有 8 字节、不是十六进制。
- 两条样例的（属主，句柄）相同但进程不同，核对配对按进程分开。
- 内置的 XML 走 `Get-EtwEvents`：本 provider 两条（开发板上采集的原文，事件 1 与 3，负载都在 `<BinaryEventData>` 里），另一条别的 provider 的丢掉。
- 内置 XML 不造 `<Binary>`、`<Data>` 两种写法：那两个分支只是后备写法，没有采集证据支撑。

### 开发板上采集

采集期间要运行一个用本驱动的 D3D 程序，事件才有内容。

1. 把 `etw-capture.ps1` 与 `umdlog.wprp` 拷到板上同一个目录。结果：脚本按自己的目录找档。
2. 用管理员 pwsh 7 运行：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\board\etw-capture.ps1 -Seconds 20
   ```

3. 屏幕出现 `now run the test program` 后，在另一个会话运行 `d3d11probe` 的一项绘制。
4. 等脚本打印 `RESULT: fail=0`。结果：`umd.etl`、`dxgk.etl`、`umdrundown.etl` 与 `etw-capture-<时间>.txt` 落在同一目录。
5. 把这几个文件拷回电脑。

- 三个会话都是临时会话：两路 `logman -ets` 与一路 `wpr -filemode`。脚本退出前一定停会话，不改系统设置。
- 拷到板上之前先核对采集档合法，这一步不需要管理员：

  ```
  wpr -profiledetails tools\board\umdlog.wprp
  ```

  结果：打印 `Profile   : UmdLog.Verbose.Memory`、`a688ee40-…: 0x1: 0x05` 与 `CaptureState Providers on Start`，退出码 0。

- WPR 在 `logman` 停之后才起，那时测试程序一般已经退出。它的映射因此不进 rundown，rundown 判据不带 `-ProcessId`。
- 常驻进程（例如 `dwm`）的映射在采集窗口内不解除，留在 rundown 与 `left open` 里。其余判据只看测试进程。

### D3D12 探针的采集

D3D12 进程的分配日志用同一个采集脚本与解码脚本，探针是 `d3d12probe.exe` 的 `-etw` 组：它对每个目标适配器建一组大小已知的对象（262144 字节、对齐 65536 的缓冲堆，偏移 0 与 65536 各一个 65536 字节的放置缓冲，两个 65536 字节的提交缓冲，一张 256×256 的 `R8G8B8A8_UNORM` 提交纹理，一个 1024 项的着色器可见描述符堆与一个 16 项的时间戳查询堆），等 2000 ms 之后释放一个放置缓冲，再等 `-hold` 毫秒，最后释放全部对象；本组不开窗口、不画任何东西。

1. 按本文件"开发板上采集"一节开采集：`etw-capture.ps1 -Seconds 30 -WprSeconds 5`。
2. 屏幕出现 `now run the test program` 后，在另一个管理员会话运行：

   ```
   $env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -etw -hold 40000
   ```

3. 等脚本打印 `RESULT: fail=0`，把这几个文件拷回电脑。
4. 解码探针进程：`pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl -ProcessId <探针进程号>`；再不带进程号解码 rundown。

判读的项与普通 D3D 程序相同，另有两条 D3D12 的口径：

- 放置资源在堆的那块分配上多一条 `Packed` 记录；同一 `hDxgAllocation` 上的两条记录写 `Offset` 0 与 65536、`Size` 65536。
- 描述符堆与查询堆在本驱动里建在内嵌堆上，记录属主为 0、`Semantic` 按标签；提交缓冲、上传缓冲与纹理的属主非 0。

### 解码与判读

1. 解码分配日志：

   ```
   pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl -Report umd.txt
   ```

2. 看报告的 `--- processes`，记下测试进程的进程号。常驻进程的事件也在里面。报告只给 pid，不给进程名；从任务管理器或 `Get-Process` 取测试程序的 pid 与名字对照。
3. 带上进程号重新运行，判据只看这个进程：

   ```
   pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umd.etl -ProcessId <进程号> -Report umd.txt
   ```

4. 解码 rundown，不加进程号。判据看全部进程，常驻进程的映射在里面：

   ```
   pwsh -NoProfile -File tools\etw-umd-decode.ps1 -Path umdrundown.etl -Report umdrundown.txt
   ```

5. 按下面的判据看两份报告。

| 项 | 判据 |
|---|---|
| 采集 | 脚本末行 `RESULT: fail=0 files=3` |
| 进程 | 加 `-ProcessId` 后 `pid filter` 一行是测试进程的号，`records` 是它的条数 |
| 事件条数 | `records` 大于 0；`map (1)`、`unmap (3)` 都有 |
| 配对 | 加 `-ProcessId` 时，测试进程退出后 `left open` 与 `unmap without map` 都是 0 |
| 属主与用途 | `anomalies` 里没有 `owner is non-zero but semantic`，没有 `internal allocation with semantic 0` |
| 大小 | `anomalies` 里没有 `size is zero`，没有 `hDxgAllocation is zero` |
| 负载 | `bad payloads` 为 0 |
| rundown | 不加 `-ProcessId` 时 `rundown (2)` 大于 0；条数不判，常驻进程的映射也在里面 |
| `ControlEtwLogging` | 内核日志多两行 `ddi: ControlEtwLogging`，先 `enable=1 flags=0x0 level=4`，后 `enable=0` |

- 负载节点叫 `<BinaryEventData>`：这个 provider 没有 manifest，`tracerpt -of XML` 不切字段，把 40 字节负载原样写成与 `System` 同级的一个 `<BinaryEventData>`。脚本先找它，没有再找 `<Binary>`、最后把一串 `<Data>` 拼起来。`bad payloads` 不为 0 时，先用 `-Xml` 留住中间 XML，看负载节点的名字。
- 同一份 `.etl` 解出来的记录不随 XML 写法变：`<BinaryEventData>` 与临时改写成 `<Binary>` 的两份是同一批记录，条数与 `RESULT` 一致。改脚本后先拿这两份对比，再看 `.etl`。

> 注意：`tracerpt` 没有 manifest 时写 `<BinaryEventData>`，不写 `<Binary>`。`<Binary>` 与 `<Data>` 两条路只是后备写法，没有采集证据支撑。加了自写 manifest 或换 `tracerpt` 版本后写法变了，脚本仍能解；真解不出来时报告会打出 `bad payloads`，改用 WPA 看原始负载。

## 启动失败的诊断数据

启动失败时系统调 `DxgkDdiCollectDiagnosticInfo`。开发板上用 `StartFailAt` 注入一次失败，看内核日志与 `LiveKernelReports`。接口、两个字符串与日志行见 [reference.md](reference.md#启动失败的诊断数据)。内核日志只有类型与字节数那一行；分桶与说明两个字符串只写进系统的 live dump。

1. 把 `tools\board\startfail.ps1` 与 `kmtsmoke-arm64.exe` 拷到板上。
2. 用管理员 pwsh 7 注入一个点：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\board\startfail.ps1 -Smoke C:\rock5t\gpu\tools\kmtsmoke-arm64.exe -Points 4,8 -Out C:\rock5t\tmp\startfail-diag
   ```

   结果：脚本写 `Parameters\StartFailAt`、重启 GPU 设备，收日志后删掉这个值。`summary.txt` 里每个点有一行设备状态与预期状态码。
3. 在收上来的内核日志里找这一行：

   ```
   ddi: CollectDiagnosticInfo type 2: wrote <n> bytes (buffer <m>, ring tail <t>, dropped <d>)
   ```

   结果：每个注入点各一行，`type` 是 2（`StartDevice` 失败）。`n` 大于 0，说明日志环尾交出去了。两个字符串不在这行里，只在 live dump 里。
4. 看系统有没有落盘 live dump：

   ```
   Get-ChildItem C:\Windows\LiveKernelReports -Recurse | Where-Object LastWriteTime -gt (Get-Date).AddMinutes(-10)
   ```

   结果：系统策略允许时出现新的 `.dmp`。文件名与目录名随系统版本变化，按时间找。

判据：

| 项 | 判据 |
|---|---|
| 被调过 | 日志有 `ddi: CollectDiagnosticInfo type 2` 一行 |
| 分桶字符串 | 内核日志看不到它；live dump 里是 `RK3588GPU_START_STEP_<步骤>_<返回码>`；注入点 4 是 `RK3588GPU_START_STEP_AFTER_L2_ON_C000007B` |
| 数据块 | `wrote` 的字节数大于 0，且不大于 `BufferSizeIn`；系统缺省给的缓冲足够时是日志环最后若干字节 |
| 截断 | 系统给的缓冲大于 16 KiB 时另有一行 `log tail truncated to 16384 of <m> bytes` |
| live dump | 有新的 `.dmp` 才看得到两个字符串；没有新文件不代表 DDI 没被调，先看上面的日志行 |

- `LiveKernelReports` 的落盘由系统策略决定，没落盘时只能靠日志行判断 DDI 被调过（未验证：未在开发板上确认 live dump 文件）。
- 类型 3（黑屏）在内核驱动里没有注入手段，未验证；它走同一段代码，报同样的两个字符串与数据块。
- `AddDevice` 失败（类型 1、没有设备）只在 `AddDevice` 内存分配失败时出现，开发板上没有注入点；这一路由主机单测覆盖（`hosttest_core` 的 KMD-DIAG-ETW 输入无设备的取值）。
- 注入值由脚本删除。脚本被强行中断时，手工删 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` 下的 `StartFailAt` 再重启设备，否则下次启动还会失败。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.2300 | 用户态驱动的分配日志在开发板上采到：`umd.etl` 带 `-ProcessId 7780` 解出 418 条、209 对，`left open` 与 `unmap without map` 都是 0、`bad payloads` 0，`RESULT: ok`；`umdrundown.etl` 不带进程号，`rundown (2)` 153。`tracerpt` 把负载写成 `<BinaryEventData>`，解码脚本当时只认 `<Binary>`，418 条全报 `payload is missing or not hex`；这一行是改过取负载之后的运行 |
