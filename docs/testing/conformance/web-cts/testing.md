# WebGL 与 WebGPU 一致性测试的测试

本文件写三个脚本的电脑单测覆盖什么、开发板上的步骤与判据，以及验证记录。套件打包、运行与比对的要求见 [README.md](README.md)。

- 文档号：`TST-CONF-WEB`。

## 电脑上的单元测试

三个脚本都在电脑上运行，不开浏览器，不连接开发板。

```
pwsh -NoProfile -File tools\webcts\test\run-tests.ps1
```

结果：每条一行 `ok <序号> <说明>`；末行 `all 110 checks passed`；有失败时退出码 1。`-WorkDir` 给相对路径时按当前目录换成绝对路径。

| 组名 | 覆盖内容 |
|---|---|
| 组名计算 | WebGL 页面取 `sdk/tests/` 之后的前两段；WebGPU 查询串按 `api`、`shader` 分段，其余取第一段；空路径与带 `webgpu:` 前缀的写法 |
| 适配器核对 | 板上实测的渲染器串命中缺省正则，且不命中参照运行的软件渲染正则 |
| 请求路径 | 以 `__` 开头的先找工作目录再找套件根；越出这两个目录、绝对路径、不存在的文件返回空；`C:\kit2` 不算在 `C:\kit` 之内 |
| Edge 参数 | 参照运行加 `--use-angle=d3d11-warp`；WebGPU 的两个后端各给一组开关；`-Backend d3d12` 时同组的开关不变，`RK_D3D12` 由运行器设；兼容模式仅经页面 URL 传给驱动页 |
| 清单生成 | 三层假清单（带 `#` 注释行）在 1.0.4 与 2.0.1 下各取到的页；`--min-version`、`--max-version` 的继承；末行与退出码 |
| 选组 | 用套件的真实清单、两张组表与选组库计算每版的组与每组条数；`-Modules`、`-Groups`、`-All` 三条路径；路径规则的 5 条 |
| 选页 | `-Pages` 按页面路径逐字选中（区分大小写、不做前缀）；同一目录里的 `texture-size-cube-maps.html` 不被 `texture-size.html` 选中；`-Plan` 对 1.0.4 里算成 `driver` 的五页算出 `pages=5 of 971`；与 `-Groups` 同写、写错页名、用在 WebGPU 上三种情形各以 1 退出并写出原因 |
| 逗号组名 | WebGPU 组名 `api,operation,adapter` 作一项与拆成三项都选中同一组（开发板实测拆成三项时旧写法报 `unknown group: api, operation, adapter`）；两项都是已知组名时照原样；拼不成已知组名的项照原文报错 |
| 会话 0 | 会话号 0 时给出停止行原文，1、2 时不停 |
| 每一轮都真跑 | 计划戳是 12 位小写十六进制、同一份计划同值、换页集/换 `-Limit`/换页序即不同；缺省（不写 `-Resume`）即使有 `finished` 也判 `fresh`；`-Resume` 的四种：同计划同 `finished` 判复用、没有 `finished` 判接着跑、计划不同判忽略旧标记、有 `finished` 但没有戳判忽略；`stale-<yyyyMMdd-HHmmss>` 的写法；`REUSED results of …` 一行原文带上一轮时刻、能被 `^\d{4}-\d\d-\d\d \d\d:\d\d:\d\d REUSED results of ` 配上、不含 `adapter:` |
| 比对七段 | 本次 `fail`、上一轮 `pass` 记 `regress`；参照也失败记 `both`；参照通过且不在清单里记 `driver`；标签全在 `-Tags` 内记 `browser-known` 并带 crbug 号，含 `android` 的不算，没有标签段的算；清单里的失败记 `known` 且先于其余判定；本次 `pass` 而清单写 `fail` 记 `stale`；同一页先 `stall` 后 `pass` 按最后一行算 |
| 退出码 | 没有 `regress` 与 `driver` 时 0；有 `driver` 时 2 |

- 自测用的样本取自开发板实测的原文：渲染器串、UA、运行器在看护时写出的 `stall` 行与正常结果行。

## 运行条件：会话 1

- 运行器必须在会话 1（控制台用户的交互会话）里运行。会话 0 没有交互桌面，Edge 在会话 0 无法取得 GPU 上下文。开发板实测，在会话 0 运行时本 GPU、WARP 参照与 D3D12 后端三种情形相同：
  - Edge 日志有 `DCompositionCreateDevice3 failed: 拒绝访问。 (0x80070005)`、ANGLE 的 `rx::SwapChain11::reset` 报 `Could not create additional swap chains or offscreen surfaces, HRESULT: 0x887A0022`、`eglCreateWindowSurface failed with error EGL_CONTEXT_LOST` 与 `Restarting GPU process due to unrecoverable error. Context was lost.`。
  - WebGL 的适配器核对读到 `renderer=no webgl2 context`；WebGPU 参照与 `-Backend d3d12` 读到 `"adapter":"requestAdapter returned null"`。
  - WARP 参照同样失败，说明原因在会话，不在本驱动。经 `tools\x8-run1.ps1` 在会话 1 起 Edge 时能取到 WebGPU 适配器。
- 运行器开头取自己的会话号，为 0 时不启动 Edge，写一行 `WEB-CTS: stop reason=session0 (Edge needs the interactive desktop of session 1; run this script through x8-run1.ps1)`，退出码 1（输入有错的退出码）。`-Plan` 不启动 Edge，不受这一条限制。没有"允许会话 0"的开关：会话 0 里的失败要运行几十分钟才显现。
- ssh 落在会话 0。从 ssh 经 `x8-run1.ps1` 的一次性计划任务在会话 1 起运行器（`x8-run1.ps1` 放在板上 `C:\rock5t\tmp\x8\`，要求控制台有用户登录）：

  ```
  ssh <开发板> "& C:\rock5t\tmp\x8\x8-run1.ps1 -Name webcts-webgl -Probe 'C:\Program Files\PowerShell\7\pwsh.exe' -ProbeArgs '-NoProfile -File C:\rock5t\tests\web-cts\<套件名>\run-web-cts.ps1 -Suite webgl -Kit C:\rock5t\tests\web-cts\<套件名> -Versions 2.0.1 -Limit 10 -WorkDir C:\cts\webgl-s1' -HardTimeoutSec 4500 -SettleSec 3"
  ```

  - 运行器的输出与末行在 `C:\rock5t\tmp\x8\out\<Name>.txt`，末尾一行 `X8RUN1_EXIT_<退出码>`；运行器自己的日志在 `-WorkDir` 下的 `web-cts.log`。
  - `-ProbeArgs` 里不写双引号：`x8-run1.ps1` 把它原样拼进 `cmd.exe /c` 的命令行。路径不含空格时不用引号；`-Groups api,operation,adapter` 不加引号即可，选组库把拆开的各项拼回成组名。
  - `-HardTimeoutSec` 要大于本次运行最长可能的时长，不能让硬超时先到。按条目数与版本数估计：`-Versions` 给几版就依次运行几版，每版运行 `-Limit` 条（不给 `-Limit` 时是该版选中的全部页），时长约为两者之积乘以每条的耗时，再留足余量（停止响应后的重启、Edge 的启动、末尾的比对）。`-StallSec`（缺省 420 秒）只限制驱动页连续没有请求的时长：超过它看护判停止响应并重启 Edge；一条用例只要还在发请求就不受它限制，因此"条目数 × `-StallSec`"不是运行时长的上限。上例 1 版 10 条，取 4500 秒，余量充足。
  - 硬超时到达时的后果：`x8-run1.ps1` 先停计划任务，再按 `-Probe` 的进程名结束全部同名进程。这里的进程名是 `pwsh`，结束的除了运行器，还有 `x8-run1.ps1` 自己所在的那个 `pwsh` 进程：经 ssh 运行时缺省 shell 是 PowerShell 7（开发板上的命令经 ssh 在板上的管理员 PowerShell 7 会话里运行），`x8-run1.ps1` 在这个 `pwsh` 里运行 [推断]。`x8-run1.ps1` 被结束之后，后面的步骤都不执行：`finally` 里注销计划任务的一步不执行，计划任务留在板上；输出文件不读回，ssh 一侧看不到 `out:` 行与 `X8RUN1_EXIT_` 的退出码；运行器在结束 Edge 之前被结束，Edge 的进程留在板上。硬超时之后要手工注销计划任务（任务名是 `rock5t-x8run1-<Name>-<时刻>`）、结束本次 `-WorkDir` 的 Edge 进程，再到 `C:\rock5t\tmp\x8\out\<Name>.txt` 与 `-WorkDir` 下的 `web-cts.log` 取输出。

## 开发板测试

1. 上板前用 `tools\webcts\pack-web-cts.ps1` 重新打包（命令见 [README](README.md)）：运行器与选组库在运行时都从套件目录里取，套件目录里的 `lib\test-select.ps1` 是打包时拷进去的副本，旧套件里的这份副本没有把拆开的 `-Groups` 各项拼回组名的规则，旧套件里的运行器也没有会话 0 的检查。再把套件目录整个拷到板上 `C:\rock5t\tests\web-cts\<套件名>\`。以下各步在会话 1 运行，写法见上一节；`-Plan` 可以在会话 0 运行。
2. 打开 PowerShell 7，运行 `-Plan`。判据：每版一行 `PLAN`，写出组数、选中的页数与总页数；`WEB-CTS: plan` 是末行。
3. 运行 WebGL 一轮，两版依次运行完。判据：

   - 开头一行 `WEB-CTS: start` 记下套件、版本、套件根、工作目录与适配器正则，其中 `round=fresh`（写 `-Resume` 时为 `round=resume`）、`adapterwait=<秒>`。
   - 适配器核对行 `adapter: renderer=…` 读到的串含 `RK3588` 或 `Mali-G610`，UA 为 `Edg/`。
   - 每版的条目数与 `__list-<版本>.json` 的页数一致。
   - 末行 `WEB-CTS: done` 的 `results` 等于每次运行写下的条数（`total` 是结果文件里的总条数），`relaunches` 与日志里的 `launch` 次数对得上，`adapters` 等于核对到适配器的版本数。
   - 没有 `adapter: not seen`：出现它说明本次运行真跑了但一次都没拿到 `__info` 行，退出码 4，渲染器未核对，不能记成适配器不对。
4. 同一个 `-WorkDir` 再运行同一条命令就是新的一轮。判据：
   - 多出一行 `FRESH moved N file(s) of a previous round to <WorkDir>\stale-<时刻>: …`，`results-<版本>.jsonl` 从空开始，上一轮的在那个 `stale-` 目录里。
   - 加 `-Resume` 且上一轮没跑完（没有 `finished-<版本>[-ref].txt`）：一行 `RESUME version=<版本> results=<已有条数> …`，`results-<版本>.jsonl` 不从头写，只补没跑过的条目。
   - 加 `-Resume` 且上一轮已跑完、计划相同：一行 `REUSED results of <上一轮时刻> …`、末行前的 `WEB-CTS: skip reason=reused …`、退出码 3，没有 `adapter:` 行也没有 `WEB-CTS: done`。**本次运行一页没跑，是 SKIP，不是 PASS**：按它判过等于把上一轮的读数当成新的。
   - 加 `-Resume` 但计划变了（换了 `-Pages`、`-Limit` 或选组）：一行 `finished marker ignored (plan changed: …)` 之后照常真跑，退出码 0。
5. 运行比对。判据：

   - 各失败段与 `pass`、`skip`、`warn` 的条数之和等于结果文件的条目数。`stale` 的条目同时算在 `pass` 里。
   - 逐条核对 `driver` 段。判据：每条能归到驱动的问题，或能说明属浏览器一侧。
   - 退出码 0，或 2 且 `driver` 与 `regress` 都能归因。
6. 运行 WebGPU 一轮。判据：适配器信息一行写出，末行 `WEB-CTS: done suite=webgpu …`；`-Compat` 时比对改用 `compat-expectations.txt`。
7. 1.0.4 里算成 `driver` 的五页单独复跑：`-Pages` 按页面路径只跑列出的五页，不按组，会话与写法同第 3 步，版本取 `-Versions 1.0.4`：

   ```
   ssh <开发板> "& C:\rock5t\tmp\x8\x8-run1.ps1 -Name webcts-104-five -Probe 'C:\Program Files\PowerShell\7\pwsh.exe' -ProbeArgs '-NoProfile -File C:\rock5t\tests\web-cts\<套件名>\run-web-cts.ps1 -Suite webgl -Kit C:\rock5t\tests\web-cts\<套件名> -Versions 1.0.4 -Pages sdk/tests/conformance/context/context-attributes-alpha-depth-stencil-antialias.html,sdk/tests/conformance/extensions/webgl-polygon-mode.html,sdk/tests/conformance/rendering/out-of-bounds-array-buffers.html,sdk/tests/conformance/textures/misc/texture-size.html,sdk/tests/conformance/textures/misc/texture-size-cube-maps.html -WorkDir C:\cts\webgl-104-five' -HardTimeoutSec 900 -SettleSec 3"
   ```

   - 页名照 `__list-1.0.4.json` 里的写法逐字给，区分大小写；给错一项时运行器以 1 退出并写出那一项，不会静默跑 0 页。先加 `-Plan` 核对一行 `PLAN 1.0.4: pages=5 of 971 (by page)`。
   - 缺省每轮真跑，不必加 `-Fresh`（它与缺省等价，写明只是把"本次运行真跑"写在调用处）。上一轮在同一目录留下的五条结果会挪进 `<WorkDir>\stale-<时刻>\`，跑完时先看到一行 `FRESH moved …`。
   - 判据：适配器核对行含 `RK3588` 或 `Mali-G610`；`results-1.0.4.jsonl` 五条，五页各一条，都是本次运行写下的；末行 `WEB-CTS: done suite=webgl versions=1.0.4` 的 `results=5`；没有 `WEB-CTS: stop reason=session0`（出现即这一步没在会话 1 里跑）；没有 `REUSED results of` 与 `WEB-CTS: skip reason=reused`（出现即本次运行复用了上一轮的结果、一页没跑，退出码 3）；没有 `adapter: not seen`（出现即运行器没拿到 `__info` 行，退出码 4）。切片 `TST-CONF-WEB:webgl-104-five-pages` 判的就是这几条。
   - 上一轮若一页没跑、只留下 `version 1.0.4 already finished: <时刻> …` 一行就打出 `done … results=5`，那是旧运行器把上一轮的结果当成了新的：换成仓库里当前的 `run-web-cts.ps1` 再跑，见 [README](README.md) 的"每一轮都是真跑、继续运行与看护"。
   - 五页现在通过还是失败是读数，不是判据。仍在失败的，按页读结果行的 `msgs`（下表是那一轮的原文），在 `d3d10umd` 一侧看对应状态。

8. 单页复跑（探针）：切片 `TST-CONF-WEB:x-t484-page-context-attrs` 与 `TST-CONF-WEB:x-t484-page-oob-array-buffers` 各跑一页，工作目录 `C:\cts\t484-page-<名>`，判据只有 info、一条 `absent` 与 `klog-clean`。与第 7 步的关系：那一片判“五页各有一条结果、适配器是本 GPU、没停在会话 0”，是常设判据；这两片是探针，答完就删（去留写在 `board-checks.psd1` 的逐页切片那一段注释里）。

   - 两片都把结果行原文（`RAW` 行）、本次启动的 Edge 日志里的错误行（`GLLOG` 行）与驱动自己那份日志里的抗锯齿读数（`UMLOG` 行）打进证据。
   - `UMLOG` 行取自板上 `C:\rock5t\tmp\d3d10umd-<pid>.log`（`d3d10umd` 的 `DebugPrintf` 关键行，口径见 `UmdPolicy.h` 与 `Debug.h` 的文件头），只要本次运行之后写过的文件；`GLLOG` 行取自 Edge 的 `edge-*.log`，两条不要混。抗锯齿那一页的判读：

     | `UMLOG` 里有 | 结论 |
     |---|---|
     | 一行都没有 | ANGLE 没要到多重采样：查它挑 EGL 配置那一步，不是我们的资源路径 |
     | 有 `CheckMultisampleQualityLevels: … samples=4 -> 1`、没有 `CreateResource … multisampled` | ANGLE 问到了档数，运行环境没拿它去建目标 |
     | 两行都有 | 多重采样目标建了：问题在覆盖或解析，按像素读数继续查 |

   - 越界取数那一页（`out-of-bounds-array-buffers`）判两件事：结果行的 `pass:6 fail:0`，以及 `klog-clean`（页面 PASS 却打出 GPU 页错误时整片 FAIL）。失败的形状是“越界取顶点读到缓冲之外的内容”：属性缓冲 24 B、stride 16、顶点号到 1199，越界 19176 B。修法在 `d3d10umd` 建顶点缓冲时挂 32 KiB 全零尾巴（`VbRobustPolicy.h`），以及 panfrost 把描述符的大小夹到资源宽度（`pan_vb_range.h`）；两处都有主机单测（`d3d10umd_vb_robust`、`pan_vb_range`，都进 `panfrost` 套件）。

#### 1.0.4 里算成 driver 的五页

1.0.4 的那一轮（971 页里 9 页 `fail`）中，这五页是按七段口径算成 `driver` 的那五页。原文取自 `tools\webcts\test\samples\board-1.0.4-9fail-10pass.jsonl`：

| 页（`sdk/tests/` 之后） | 那一轮的 `pass`/`fail` | 第一条 `msgs` | 复跑仍在失败时看什么 |
|---|---|---|---|
| `conformance/context/context-attributes-alpha-depth-stencil-antialias.html` | 525/8 | `redChannels[0] should not be 0.`（8 条同一句） | 抗锯齿那 8 条：页只在上下文自称 `antialias:true` 时做这条断言，判的是 2×2 画布上斜边穿过像素 (1,1) 中心那一格——4× 标准采样是 2/4 覆盖（应约 127），读到 0 就是按像素中心上色（没有覆盖或解析取单采样）。按 `UMLOG` 行判 ANGLE 到底有没有要 4x，见下面第 8 步 |
| `conformance/extensions/webgl-polygon-mode.html` | 37/2 | `should be 255,255,255,255 at (2, 17) expected: 255,255,255,255 was 255,0,0,255` | 线框填充：光栅化状态的 `FillMode` 与线宽这一路 |
| `conformance/rendering/out-of-bounds-array-buffers.html` | 5/1 | `should be 0,255,0,255 at (0, 0) expected: 0,255,0,255 was 255,0,0,255` | 越界顶点缓冲应读到 0：输入装配的缓冲范围与零填充 |
| `conformance/textures/misc/texture-size.html` | 211/2 | `cube map of size 32x32 with mips should draw with cyan at (0, 0) expected: 0,255,255,255 was 0,128,128,128` | 读到半强度 cyan：mip 层数与 LOD 夹取这一路 |
| `conformance/textures/misc/texture-size-cube-maps.html` | 332/30 | `TEXTURE_CUBE_MAP_NEGATIVE_X should be red at (0, 0) expected: 255,0,0,255 was 0,0,0,0` | 六个面全读到 0：立方体贴图的视图与面序映射 |

- 上表最后一列按 `msgs` 指向的 D3D11 状态写，是排查方向，不是结论；复跑读数回来按那一列查。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module TST-CONF-WEB[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../board/README.md#单独运行判据)。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/webcts/run-web-cts.ps1`、`gpu-win:tools/webcts/pack-web-cts.ps1`、`gpu-win:tools/webcts/gen-webgl-list.ps1`、`gpu-win:tools/webcts/compare-web-cts.ps1`、`gpu-win:tools/webcts/webgl-groups.psd1`、`gpu-win:tools/webcts/webgpu-groups.psd1`、`gpu-win:tools/lib/test-select.ps1` | — |
| `unit` | L2 | `pwsh -NoProfile -File tools/webcts/test/run-tests.ps1` | `^all [0-9]+ checks passed$` |
| `session0` | 切片 | `TST-CONF-WEB:session0` | — |
| `five-pages` | 切片 | `TST-CONF-WEB:webgl-104-five-pages` | — |

- `code` 取 [README.md](README.md)"代码位置"表里运行器、打包、清单、比对与两张组表，加上打包时拷进套件的选组库 `tools/lib/test-select.ps1`。两个驱动页与已知失败清单不在内：它们只影响一轮 CTS 的结果，不影响本表两项。
- `unit` 是"电脑上的单元测试"一节的整份自测。
- `five-pages` 是"开发板测试"第 7 步：1.0.4 里算成 `driver` 的五页在会话 1 里经 `-Pages` 逐页跑一遍，判五页各有一条本次运行写下的结果、适配器是本 GPU、没有停在会话 0、没有复用上一轮（`REUSED results of` 与 `WEB-CTS: skip reason=reused` 都不出现，出现即退出码 3 的 SKIP）、没有 `adapter: not seen`（出现即渲染器未核对）。五页的通过与否是读数，不是本项的条件；仍在失败的按第 7 步查 `d3d10umd`。
- `session0` 是"运行条件：会话 1"一节的停止行与逗号组名两条在开发板上的核对：经 ssh 在会话 0 运行时不启动 Edge、写停止行并以 1 退出；`-Plan -Groups api,operation,adapter` 选中同一组、没有 `unknown group`。整轮 WebGL 与 WebGPU 的结果按"开发板测试"一节在会话 1 运行，记进下面的验证记录，不进本表：一轮要运行数小时，结果随浏览器与驱动两侧变化，不作为本模块的通过条件。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | 30.0.1114.155 | WebGL 1.0.4 运行完 971 页：962 `pass`、9 `fail`；2.0.1 运行 1,487 页（全集 2,865）：1,445 `pass`、41 `fail`、1 页 `stall` 后重起 Edge，随后按要求停止，是半轮。渲染器串为 `ANGLE (0x50434B52, RK3588 Mali-G610 GPU (WDDM render-only) (0x35303033) Direct3D11 vs_5_0 ps_5_0, D3D11)`，UA 为 `Edg/157.0.0.0`。1.0.4 的 9 页失败按当前口径算得 5 页 `driver`、4 页 `browser-known`。内核日志 `E` 0 行、`tdr` 0 行、页错误 0 行 |
| 2026-12-09 | 30.0.1208.2355 | 切片 `TST-CONF-WEB:session0` 通过（开发板实测）：会话 0 里写 `WEB-CTS: stop reason=session0` 并以 1 退出；`-Plan -Groups api,operation,adapter` 写 `WEB-CTS: plan suite=webgpu`、没有 `unknown group`、以 0 退出。本机自测 `all 78 checks passed` |
