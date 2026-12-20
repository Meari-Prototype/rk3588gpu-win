# 应用与样例的单测与验证

本文件写应用运行器在电脑上的单测、开发板判据与验证记录。清单、构建、运行与判定见 [README.md](README.md)。

- 文档号：`D12-TEST-APPS`。

## 电脑上的纯函数核对项

内部工具单测在电脑上不访问开发板，用 AST 从 `d12-apps.ps1` 取出 23 个纯函数（清单、环境变量、预约拦截、缺文件与顶替运行时的 DLL、D3D12 开关的判法、崩溃原因的写法、`SOURCE.txt` 的核对、样例判定、Godot 的参数、序号、适配器表与判定、会话 1 的输出解析、内核日志段）逐项核对；另从构建脚本 `tools\d12apps\build-d12-samples.ps1` 取出 `Add-D12DescriptorInit`（构建副本的构造函数补初始化，按字节插入，见 [README.md](README.md) 的“与上游不同之处”）；生成驱动包的脚本 `tools\d12apps\pack-d12-samples.ps1` 在临时目录里搭假的产物目录，按脚本本身运行。

| 组 | 覆盖什么 |
|---|---|
| 清单 | 18 项（16 个样例与 2 个 Godot 项），名字唯一；每项的画面说明不为空；画面说明含 `static` 或 `moving`（`fullscreen` 写 `nearly static`），不预约的项含 `static`、预约的项含 `moving`；两项 Godot 共用一个 exe、都不要预约、都不缺运行时文件；`forward_plus` 的横幅名是 `Forward+`，`mobile` 是 `Forward Mobile`；只有两个光追样例的 `LocalChange` 是 `m_descriptorsAllocated(0)`，其余各项为空串 |
| 环境与文件名 | 不给 `-Env` 时子进程的环境只有 `RK_D3D12=1`，`-Trace` 时另加 `RK_D3D12_VERBOSE=1`；`d3d12.dll`、`d3d12core.dll`、`dxgi.dll` 按名挑出；运行时文件的核对取 `Needs` 每项的最后一段；退出码按 32 位十六进制写（`-1073741819` 得 `0xC0000005`） |
| 帧时间读数与 `-Env` | `Get-D3d12FrameStats`：三种窗口标题（`fps: 31.25`、`fps: 0.00` 与没有 `fps:` 的标题）与预热 5 秒的取舍，9 个样本写 `insufficient`、10 个样本写满一行；`-Env` 的变量进会话 1 的输出（`S1_ENV`），其余字段不变；名字不以 `RK_` 开头时退出码 64 |
| 样例判定 | 七组：运行满 20 秒、关窗后 2 秒退出、退出码 0、`d3d12 on: default`、内核无新行、主色不是整屏黑 → 通过；第 8 秒自己退出（退出码 `0x887A0005`）→ 失败并写实测秒数；关窗后 10 秒不退出 → 失败；用户态日志是 `d3d12 off` → 失败并摘出拒绝行；内核段落有一行超时恢复 → 失败并摘那一行；主色纯黑、占比 0.98 → 失败；要预约的程序没给 `-Reserved` → 拒绝并以退出码 1 结束，给了 `-Reserved` 时不拒绝。另核只有一行故障行时仍判失败 |
| D3D12 开关 | `Get-D3d12SwitchState`：放行行 `(d3d12 on: default)`、`(d3d12 on: env)`、`(d3d12 on: file)` 都判打开，同样的干净运行都通过；拒绝行 `(d3d12 off: env RK_D3D12=0)`、两种关闭文件、`(deny: table)`、`(deny: switch, env RK_UMD_OFF=1)`、旧驱动的 `(d3d12 off)` 与读不出进程名的那一行都判没打开，原因里摘出拒绝行；放行与拒绝两行都有 → 没打开并摘拒绝行；没有这两种行、空表与空值 → 无；没有用户态日志行又没有崩溃 → 原因写 `no 'd3d12 on: <source>' line` |
| 开发板实测：光追样例崩溃 | 两个光追样例的用户态日志 8 行与事件两行原文（放行行 `OpenAdapter12: ACCEPT process D3D12RaytracingHelloWorld.exe (d3d12 on: default)`；事件 1000 `faulting module: rk3588gpu_umd12_arm64.dll 26.0.8.0, exception code: c0000005, fault offset: 000000000035e42c`；1001 是乱码、没有进程名），会话 1 记第 12 秒与第 10 秒退出、退出码 `0xC0000005` → 失败，原因第一条是 `crashed in rk3588gpu_umd12_arm64.dll 26.0.8.0, exception code c0000005, fault offset 000000000035e42c (Application Error event 1000 at <时刻>)`，随后是提前退出与没有截屏，不含 `not enabled`。用户态日志为空而有崩溃时，原因写 `no OpenAdapter12 ACCEPT line in the UMD log before the crash`，同样不写 `not enabled` |
| 崩溃原因 | `Format-AppCrashReason`：1001 行排在前面时仍取 1000；只有 1001 时原样取那一行；按消息文本写的 1000（没有模块字段）原样取那一行；没有崩溃行时为空 |
| `SOURCE.txt` 的核对 | `Get-D3d12SampleSourceProblem`：样例构建写的 `local changes` 原文对两个光追样例都无问题；`local changes   none` → 原因写出那一行与重新构建的办法；只补了 `dxr-hello-world` 的构建对它无问题、对 `dxr-simple-lighting` 有问题；没有 `SOURCE.txt`、没有 `local changes` 一行 → 各有原因；不写 `LocalChange` 的项不核对 |
| 生成驱动包拷样例 | `pack-d12-samples.ps1` 按脚本运行：完整的 arm64 产物 → 退出码 0，末行 `PACK-D12-SAMPLES: OK samples=2 out=<目录>`，`PACK dxr-hello-world ok D3D12RaytracingHelloWorld.exe sha256 <哈希>` 与文件哈希相同，`PACK SOURCE.txt` 一行原样带构建时刻与 `local changes`，拷出的恰好是两个样例目录、`SOURCE.txt` 与 `LICENSE`（不拷 `hello-triangle`），拷出的 `SOURCE.txt` 对两个样例都通过上一组核对；`-Out` 不空、缺 `dxr-simple-lighting`（不建 `-Out`）、`arch x64` → 退出码 1，末行 `PACK-D12-SAMPLES: FAIL <原因>` |
| Godot 命令行 | `godot-fwd` 的整行参数；`mobile` 与带空格的工程路径各一行；序号为 -1 时整行不带 `--gpu-index` |
| 本 GPU 的 LUID | 开发板 `-caps` 的原文（DXGI 0 号是虚拟显示器、本 GPU 是 1 号、WARP 是软件适配器，DXCore 只列两个 LUID）得本 GPU 的 LUID；缺 `D12P-DXCORE` 行与缺 `D12P-ADAPTER` 行时给出原因 |
| Godot 表里的序号 | 开发板实测的 Godot 次序（本 GPU、WARP、同名的另一个适配器）得本 GPU 为 0、WARP 为 1；前导 0 与大写按数比较；不在表里、空表、写法不对得 -1；`--gpu-index` 已有时换数，没有时加在末尾；电脑上实际调用一次与 Godot 相同的 DXGI 枚举 |
| Godot 适配器表 | 开发板实测的三行原文，标准输出与日志文件各一份时去重得 3 项；横幅行不算表行 |
| 按设备名判定 | 一份输入（`--gpu-index 1` 选到 `Microsoft Basic Render Driver`，场景写 `RESULT pass`）→ 失败并写设备名，不给序号时同样失败；另一份输入（WARP 横幅、用户态日志没有 `d3d12 on`）→ 失败并写两条原因（第二条是 `no 'd3d12 on: <source>' line`）；序号 0、横幅 `#0` 本 GPU → 通过；不给序号而表里有两项同名 → `info cannot tell whether Godot used this GPU`；不给序号而只有一项同名 → 通过，摘要写 `gpu=auto` |
| 设备横幅 | 电脑上实际运行得到的两行：`D3D12 12_0 - Forward+ - Using Device #0: NVIDIA - NVIDIA GeForce RTX 4070 SUPER` 与 `Forward Mobile` 那一行；点号写法的版本也认；适配器表的 `#0: … - Supported, Discrete` 一类行不是横幅行 |
| Godot 判定 | 十五组：横幅、`RESULT pass`、退出码 0、`d3d12 on: default` 都符合 → 通过；旧驱动的 `d3d12 on: env` 同样通过；`d3d12 off: env RK_D3D12=0` → 失败并摘拒绝行；横幅是 `Vulkan` → 失败并写 `fell back to Vulkan`；缺着色器模型行 → `info prerequisite missing`；`D3D12CreateDevice failed … 0x887a0004ux` → `info prerequisite missing`；场景报某个点不符 → 失败并写该点与退出码；横幅的设备号不是本 GPU → 失败并写两个号；渲染器不符（`godot-fwd` 的横幅是 `Forward Mobile`）→ 失败；同一横幅对 `godot-mobile` → 通过；设备名是另一台 → 失败；用户态日志没有 `d3d12 on` 行 → 失败；被超时结束 → 失败并写秒数；缺 `RESULT` 行 → 失败并写没到第 120 帧；既无横幅也无缺前提行 → 失败 |
| 会话 1 的 Godot 输出 | `Read-Session1Godot`：进程号、退出码、等待秒数、是否被杀、标准输出与标准错误的路径、`S1_END`；被结束的一次；只有错误行（`no console user`）的一次 |
| 构造函数补初始化 | `Add-D12DescriptorInit`：两份光追样例的构造函数原文（初始化列表与花括号按原样写，行尾 CRLF、缩进四格）各补一次后恰好多一项 `m_descriptorsAllocated(0)`，位置紧跟 `m_raytracingOutputResourceUAVDescriptorHeapIndex(UINT_MAX)`、缩进与行尾照原处；补过的再补一次不变；锚点不在（初始化列表改写成别的样子）与锚点出现两次时按原因停下，原因里写出命中数；行尾是 LF 的文件不引入 CRLF；输入里含上游的 cp1252 字节 `0x92` 时按字节补，输出等于输入加上插入的那几个字节、`0x92` 仍在、不含 U+FFFD 的编码 `EF BF BD`，行尾仍是 CRLF、缩进仍是四格 |

- 输入出处：横幅行取自电脑上用 `--rendering-driver d3d12` 实际运行 Godot 4.7.2 的标准输出；适配器行取自开发板实测；会话 1 的输出行取自电脑上按同一脚本运行一遍写出的 `session1.txt`。
- 样例判定的输入行按板上的日志格式拼：用户态日志的行、内核日志的 `[<秒>] <级别> <消息>`、应用程序事件的属性表。

## 开发板判据

1. `prepare`：16 个样例都记 `ok`（模型文件在、PIX 包在时），Godot 两项在包里有 `<PkgDir>\godot\` 时记 `ok`，没有时记 `skip`；退出码 0。
2. `run hello-triangle`：静止的红、绿、蓝三角在深蓝底色上，20 秒后窗口关闭。末行 `APP hello-triangle RESULT pass`；Linkr 截图里有三角。x64 一份用 `-PkgDir ...\pkg-x64 -AppsDir C:\rock5t\apps\d3d12-x64` 同样运行一次。
3. `run godot-fwd`：黑底上静止的红、绿、白三个方块，约 2 秒后窗口关闭。末行 `APP godot-fwd RESULT pass`；输出里有 `gpu: session 1 index=<n> via=gpu_preference …` 与 `gpu: used --gpu-index <n>`，横幅行是 `D3D12 … - Forward+ - Using Device #<n>: … - RK3588 GPU`，`<n>` 与前者相同（开发板上是 0）。上板脚本只按末行判：末行不是 `RESULT pass` 即不通过，不另按 `gpu:` 行判序号。驱动能力不够时记 `info prerequisite missing` 并写出 Godot 那一行，不算本模块的失败。`run godot-mobile` 同样运行一次，横幅的渲染器是 `Forward Mobile`。
4. 预约的项（`hello-constbuffers`、`execute-indirect`、`multithreading`、`nbody-gravity`、`predication-queries`）以 `-Reserved` 运行，画面按 Linkr 截图判读；不运行时它们不影响其余各项。
5. 切片 `dxr`（`board-checks.psd1`）：`prepare dxr-hello-world -PkgDir <包根>\d12-samples` 与 `prepare dxr-simple-lighting -PkgDir <包根>\d12-samples` 各一行 `PREP <名字> ok … <exe 名> sha256 <哈希>; SOURCE.txt records m_descriptorsAllocated(0)`，哈希与生成驱动包的日志 `pack-d12-samples.txt` 的 `PACK` 行相同（核对方法见 README.md 的"两个光追样例随驱动包上板"）；包里的 `SOURCE.txt` 没记补初始化时 `prepare` 记 `fail`，不运行旧构建。随后各 `run` 一次，末行 `APP <名字> RESULT pass`。运行器的判定里已经含正常关窗与退出码 0、本进程的用户态日志有放行行 `d3d12 on: <来源>`、没有拒绝行与设备移除、应用程序事件日志没有 1000/1001 崩溃事件、运行期间的内核日志没有超时恢复与页错误行、关窗前一刻的截屏主色既不是纯黑也不是桌面背景色，因此 `RESULT pass` 一并代表这几项；切片另按步骤期间的内核日志段落核一遍。两个样例都在建好状态对象之后走 `DispatchRays`：`dxr-hello-world` 是静止的三角形（视口外四周的红到绿渐变），`dxr-simple-lighting` 是缓慢转动的立方体，画面按 README.md 清单里那两行，不闪烁。

失败时取回证据目录：会话 1 的输出、两张截屏、用户态日志、内核日志段落、Godot 的三份输出。

## 验证记录

表中日期是记录该结果的日期；开发板上的运行另记驱动包版本，电脑上的运行没有驱动包，驱动包一列写运行环境。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | —（电脑，WARP） | `hello-triangle` 带 `-warp`：静止三角形，5 秒后窗口关闭，退出码 0 |
| 2026-11-28 | —（电脑，本机的 D3D12 适配器） | Godot 静态场景以 `--rendering-driver d3d12` 实际运行两种渲染器（`forward_plus` 与 `mobile`），22 个取样点全对，打印 `RKD12-GODOT RESULT pass`，退出码 0 |
| 2026-11-28 | —（电脑，本机的 D3D12 适配器） | 按运行器端到端运行一次 Godot 一项：电脑上没有本驱动的用户态日志，判定记 `fail d3d12 not enabled for the process`，与预期的判定行为一致 |
| 2026-12-04 | —（电脑，arm64 与 x64 各重编一次） | 两个光追样例的构建副本补上 `m_descriptorsAllocated(0)` 后重编：末行 `BUILD-D12-SAMPLES: OK arch=arm64 built=16 skipped=0 …` 与 `arch=x64 built=16 skipped=0 …`，两份 `SOURCE.txt` 的 `local changes` 一行记下补过的两项；x64 那一轮另证明补法是幂等的（`init <文件> unchanged`） |
| 2026-12-04 | —（电脑，arm64 重编一次） | 插入改成按字节做之后重编 arm64：`init D3D12RaytracingHelloWorld.cpp patched: …`、`init D3D12RaytracingSimpleLighting.cpp patched: …`，末行 `BUILD-D12-SAMPLES: OK arch=arm64 built=16 skipped=0 …`。两份源文件与上游逐字节比较：除插入的 32 字节（`,`、CRLF、四格缩进与 `m_descriptorsAllocated(0)`）外完全相同，上游的 cp1252 字节 `0x92` 各一处仍在，没有 U+FFFD |
| 2026-12-05 | `30.0.1205.1341` | 切片 `dxr`：两个 `prepare` 记 `ok`，两个 `run` 都在建设备之后第 12 秒与第 10 秒访问违例退出（`fault offset: 000000000035e42c`，`rk3588gpu_umd12_arm64.dll`），结果行把原因写成 `d3d12 not enabled …`，而用户态日志有放行行 `d3d12 on: default`。按该包 DLL 的 PDB，偏移落在 `d3d12_descriptor_heap_from_cpu_handle`（读 CPU 句柄所指描述符记录的所属堆字段）。运行的样例是开发板上另放的 `pkg-arm64` 里没补 `m_descriptorsAllocated(0)` 的旧构建：那时驱动包不带样例，`prepare` 取的是那份目录 |
| 2026-12-05 | —（电脑） | `pack-d12-samples.ps1` 对电脑上的 arm64 构建运行：`PACK dxr-hello-world ok D3D12RaytracingHelloWorld.exe sha256 e79ca62aa409814517b0ccb0ef7e6992892aa6835bbb66bc4dbc8df3654e9b7c`、`PACK dxr-simple-lighting ok D3D12RaytracingSimpleLighting.exe sha256 898e5eeebdf55c95dbf564fa87e4dfd5ce65e0cdea23c0454f9940cedbaa1591`，末行 `PACK-D12-SAMPLES: OK samples=2`；对拷出的目录运行 `prepare dxr-hello-world` 记 `ok` 并带同一哈希，把 `local changes` 改成 `none` 的一份记 `fail` |
| — | — | 开发板上尚未运行：其余样例的 `prepare` 与 `run`、Godot 两项，以及从驱动包 `d12-samples\` 取样例的切片 `dxr` 都还没有结果 |

- 开发板上的预期：不设 `RK_D3D12_LEVEL` 时驱动按逐项判定报出最高等级（开发板上是 `11_1`），开关只作上限；运行器不设开关，Godot 请求 `11_0` 建设备一步不因等级失败，`godot-fwd` 与 `godot-mobile` 的结论按设备横幅与场景的 `RESULT` 行判定。只有开关把上限设在 `11_0` 以下时，`D3D12CreateDevice` 才返回失败，两项记 `info prerequisite missing`。
