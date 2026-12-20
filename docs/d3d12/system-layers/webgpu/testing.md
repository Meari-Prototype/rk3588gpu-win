# WebGPU 的测试

本文件写页面与脚本的运行方法、结果行、判据与验证记录。要求与设计见 [design.md](design.md)，组件介绍见 [README.md](README.md)。

## 页面

页面是 `mesa/tests/webgl/webgpu-d3d12.html`。在 Edge 里打开后，页面写一行结果到控制台：

```
WEBGPU-D3D12 RESULT <pass|fail> adapter=<vendor/architecture/description> pixel=<r,g,b,a> sum=<n> reason=<原因>
```

- 取不到适配器时 `adapter=none`、`pixel=none`、`sum=none`，`reason=requestAdapter returned null`。
- 计算结果的 `out[255]` 另在 `reason` 之前写出。

## 脚本

```
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12
```

```
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12 nosandbox
```

```
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12 thirdparty
```

- 第三条参数 `d3d12` 选 D3D12 页面；不给时运行兼容页 `webgpu-compat.html`。
- 第四条参数 `nosandbox` 另加 `--disable-gpu-sandbox`，用于与缺省（带 GPU 沙箱）的一次对照。写 `thirdparty` 时保留 GPU 沙箱，只加 `--allow-third-party-modules`：这个开关只撤掉沙箱进程"只装载微软签名的映像"这一项缓解策略（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)）。其他取值报用法并以 2 退出。
- `d3d12` 模式另取两项读数：
  - Edge 运行中（截图之后），各 `gpu-process` 进程的进程号与命令行带没带两个开关，存进证据目录的 `gpu-process.txt`，并打印 `D3D12 NOTE GPUPROC pid=<进程号> allow-third-party-modules=<0|1> disable-gpu-sandbox=<0|1>`。只写这两个开关的有无，不写整条命令行。`thirdparty` 那一次用它核对浏览器确实把开关抄给了 GPU 进程。
  - Edge 结束后，取启动前记下的开发板时刻以来代码完整性日志 `Microsoft-Windows-CodeIntegrity/Operational` 的 3033、3089 事件，以及缓解日志 `*Security-Mitigations*` 里 `msedge.exe` 的事件，存进 `ci-events.txt`，每个事件一行，只写 `EventData` 的字段名与取值（英文与路径，不写本地化的消息文字）。脚本打印 `D3D12 NOTE codeintegrity since <时刻>: msedge.exe refused rk3588gpu_umd12.dll <n> time(s), vulkan_panfrost.dll <m> time(s) …`，计数取自 3033 一行里 `ProcessNameBuffer` 是 `msedge.exe`、`FileNameBuffer` 是这两个文件的行。
- D3D12 页面的两处开关：
  - 文件开关 `C:\rock5t\rk_d3d12_on.txt`：运行前没有时脚本建它，内容是本次运行的标记串，并用 `icacls … /grant *S-1-5-32-545:R *S-1-15-2-1:R` 给 `BUILTIN\Users` 与 `ALL APPLICATION PACKAGES` 授读。Edge 结束后，或脚本被中断、出错退出时（`trap`），在开发板上核对文件内容等于本次标记串再删掉；运行前已有的不动。脚本打印两行：`D3D12 NOTE switch file C:\rock5t\rk_d3d12_on.txt: created, grant exit 0`（或 `exists`）与 `D3D12 NOTE switch file C:\rock5t\rk_d3d12_on.txt cleanup: removed`（或 `gone`、`kept: …`、`remove-failed`）。证据目录的 `d3d12-on-file.txt` 存带 `D3D12-ONFILE` 前缀的结果行、授权与 `icacls` 的输出和删除结果；脚本按前缀取结果行，不受 ssh 警告行的影响。文件存在期间，开发板上所有调用 `D3D12CreateDevice` 的进程都用本驱动。清理结果为 `unknown`（清理时 ssh 不通，或清理的 ssh 运行中再次被中断）时，文件可能留在开发板上：连上后运行 `ssh <开发板> "Get-Content -LiteralPath 'C:\rock5t\rk_d3d12_on.txt'"` 核对内容，以 `created by r-edge-webgpu.sh` 开头的是脚本建的，用 `Remove-Item -LiteralPath 'C:\rock5t\rk_d3d12_on.txt'` 删掉。
  - 环境变量 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`：经 `x8-run1.ps1` 设给 Edge。D3D12 缺省打开，这两个开关不改变放行结果：放行行固定写 `(d3d12 on: default)`；等级与它的来源串在适配器的关键行 `OpenAdapter12: adapter … caps level=<等级> source=<来源>` 里。因此这一项只能说明进程走没走到放行门，不能说明它看没看到环境变量。
- 脚本结束时列出本次新出现的 `C:\rock5t\tmp\d3d12umd-*.log`，复制到证据目录，并打印其中的 `OpenAdapter12:` 行；没有新日志时写一行 `D3D12 NOTE`，不判失败。
- 语法自检：

```
bash -n tools/board/r-edge-webgpu.sh
```

结果：退出码 0，无输出。

## 判据

- 缺省（带 GPU 沙箱）与 `nosandbox` 两次运行的结果行都是 `WEBGPU-D3D12 RESULT pass adapter=RK3588 Mali-G610 GPU`。
- 计算 `sum=98176`，`out[255]=766`。
- 像素 `pixel=89,166,255,255`。
- 缺省那一次：`d3d12-on-file.txt` 有 `D3D12-ONFILE created`、`D3D12-ONFILE grant exit 0` 与 `D3D12-ONFILE removed`（或运行前已有时 `D3D12-ONFILE exists`），`icacls` 输出里有 `BUILTIN\Users:(R)` 与 `ALL APPLICATION PACKAGES:(R)`；`edge://gpu` 的 Dawn Info 一节列 `D3D12 backend - RK3588 Mali-G610 GPU`；调试输出里为页面取适配器的进程有 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: default)`。
- 缺省那一次只记录、不作判据的两项：Dawn Info 有没有 `Vulkan backend - Mali-G610 MC4`（用于[可能的原因](platform.md#带沙箱时缺少本适配器的可能原因)一节）；`chrome_debug.log` 有没有 `D3D12CreateDevice failed`（出自 Chromium 视频编码一侧，与页面取适配器不是同一次调用）。
- 缺省那一次的判据在测试签名的驱动包上能否满足，取决于 GPU 沙箱的映像签名策略（[可能的原因](platform.md#带沙箱时缺少本适配器的可能原因)一节）。原因经下文"开发板判据"判清、维护者定下是否列为已知限制之前，这一项照旧运行并记录。
- `nosandbox` 那一次：为页面取适配器的 GPU 进程的 D3D12 日志有 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: default)`。启用 GPU 沙箱的 GPU 进程不写驱动日志，这一项只在 `nosandbox` 运行里核对；浏览器启动后另起的第二个 `gpu-process` 进程的日志不算，识别方法见下一节。
- Linkr 截图是深灰底色上一帧静止的浅蓝三角形，与兼容页的画面相同。
- 兼容页 `r-edge-webgpu.sh webgpu-compat <证据目录>` 的结果与上一包相同。

## 取适配器的取证

页面结果是 SwiftShader 时，按下面的次序取证。各步的判定依据见 [platform.md](platform.md)。

1. 每次运行前删除用户数据目录 `C:\rock5t\tmp\edge-webgpu-d3d12`。原因：浏览器启动后另起的第二个 `gpu-process` 进程在同一目录的两次运行里行为不同，删除后每次运行的起点相同。
2. 找出为页面取适配器的 GPU 进程：`chrome_debug.log` 里第一行 `No entry found for gpu-process/global` 的进程号，该行的时刻早于 `WEBGPU-D3D12 RESULT` 一行。页面结果之后才出现的第二个 `gpu-process` 进程号不算；带沙箱时只有这个进程写驱动日志，不能把它当作为页面取适配器的进程。
3. 同一次开机里先后运行两次，一次取证就能判定原因在不在 GPU 沙箱：
   1. 缺省（带 GPU 沙箱）运行，同时在开发板上开着调试输出的接收程序（例如 Sysinternals DebugView，勾选 Capture Global Win32），收用户态驱动经 `OutputDebugStringA` 写出的 `OpenAdapter12` 行与 `caps level=` 行，存成文件。沙箱里的 GPU 进程不写驱动日志文件，这是带沙箱时唯一的驱动侧记录。命令行版 `dbgviewcli` 在没有接受过许可的会话里报 `Use --accepteula to accept, or run the GUI version.` 并以退出码 1 结束，不收任何输出（开发板实测），启动时要带 `--accepteula`。接收程序要在会话 1 里随运行脚本一起启动；收不到时这一次只记页面结果。
   2. 删除用户数据目录后用 `nosandbox` 运行，参数同下。两次的差别只有 GPU 沙箱。
   
   两次运行的 Edge 参数都在现有的 `--enable-logging --v=1` 之外加：

   ```
   --vmodule=*/gpu/*=2,*/ui/gl/*=2,*/content/browser/gpu/*=2 --remote-debugging-port=9222
   ```

   - `--vmodule` 按源文件路径匹配，使 Chromium 的 `gpu/`、`ui/gl/`、`content/browser/gpu/` 三处源码里级别不高于 2 的 `VLOG` 写进 `chrome_debug.log`。Dawn 自己的原因文字不经 `--v` 与 `--vmodule`，这个开关不会带出 Dawn 丢弃适配器的原因；官方构建的沙箱进程里 Dawn 的警告整条丢弃（[platform.md](platform.md)"Dawn 的 D3D12 后端怎样建物理设备"一节）。路径模式的写法按 Chromium 的 `base/logging.h` 与 `base/vlog.cc` 的规则 `[推断]`，未核对。
   - `--remote-debugging-port=9222` 用于第 4 步读 `edge://gpu`。
4. 经开发者工具协议（CDP）打开 `edge://gpu`，取页面全文。连接方法与 `tools/board/vid-apps.ps1` 取解码器名的做法相同。`edge://gpu` 的内容在 shadow DOM 里，`document.body.innerText` 为空，要逐层遍历各元素的 `shadowRoot` 取文字（开发板实测）。要看四处：
   - "Version Information"里 `Sandboxed` 一行：`true` 表示 GPU 进程在沙箱里。
   - "Graphics Feature Status"里 WebGPU 一行：`Hardware accelerated` 还是 `Software only`。后者对应"强制回退"。
   - `GL_RENDERER`：ANGLE 的 D3D11 设备在本适配器上，还是在 `Microsoft Basic Render Driver` 或 SwiftShader 上。WebGPU 只请求 ANGLE 那台适配器的 LUID。
   - "Dawn Info"一节列出的 D3D12 适配器与其说明。
5. 带沙箱那一次的调试输出按下表判定：

| 带沙箱运行的调试输出（为页面取适配器的进程） | 页面结果 | 结论 | 接着查 |
|---|---|---|---|
| 文件开关在，没有 `OpenAdapter12` 行，也没有 `d3d12umd: cannot open the log file` 行 | SwiftShader | 沙箱里的 GPU 进程没有运行到本驱动的 `OpenAdapter12`。按源码，D3D12 运行时在降权之后映射测试签名的垫片 `rk3588gpu_umd12.dll` 时被映像签名策略拒绝，垫片一行都没有运行（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)）。有 `RKSHIM rk3588gpu_umd12 view arm64: … failed for <路径>, GetLastError <n>` 一行时则是垫片已运行、装不上实体，行里写出实体路径与错误码 | 记下 Dawn Info 有没有 `Vulkan backend - Mali-G610 MC4`；按下文"开发板判据"运行切片 `sigpolicy` 与 `thirdparty` 一次；有 RKSHIM 行时按它的错误码查装载 |
| 文件开关在，有 `d3d12umd: cannot open the log file … GetLastError=<n>`，放行行是 `REFUSE … (d3d12 off)` | SwiftShader | 实体已装载、`OpenAdapter12` 已运行，但进程既看不到环境变量也读不到文件开关：沙箱挡住了读取 `C:\rock5t\` 下的文件 | 核对 `d3d12-on-file.txt` 的授权结果；在驱动里记下 `GetFileAttributesA` 的 `GetLastError` |
| `ACCEPT … (d3d12 on: file)`，没有 `caps switch: RK_D3D12_LEVEL` 行 | 本 GPU 的名字 | 沙箱里的 GPU 进程看不到浏览器的环境变量，靠文件开关打开 D3D12，等级由驱动逐项判定 | 不再查。环境变量不能作为浏览器的开关来源；Vulkan 一项的缺失另查 |
| `ACCEPT`，没有 `caps level=11_0` | SwiftShader | 放行之后报的等级低于 11_0 | 按 `nosandbox` 那一次的驱动日志对照逐项判定的结论行 |
| `ACCEPT`、`caps level=11_0` | SwiftShader | 沙箱里也打开了本适配器且等级对，Dawn 在其后丢弃 | 按 `nosandbox` 那一次的驱动日志查能力回答 |

6. 按第 2 步的进程号找 `nosandbox` 那一次的 `C:\rock5t\tmp\d3d12umd-<进程号>.log`，按下表判定：

| `nosandbox` 运行里该进程的 D3D12 日志 | 页面结果 | 结论 | 接着查 |
|---|---|---|---|
| 没有这个文件 | SwiftShader | Chromium 没有走到 D3D12：强制回退，或 ANGLE 不在本适配器上 | 看第 4 步的 WebGPU 一行与 `GL_RENDERER` |
| `OpenAdapter12: REFUSE process msedge.exe (d3d12 off)`，或没有 `caps level=11_0` | SwiftShader | 进程看不到 D3D12 开关或等级开关，Dawn 建 11_0 设备失败 | 核对 Edge 的启动环境 |
| `ACCEPT`、`caps level=11_0`，设备建成后在页面结果之前销毁 | SwiftShader | Dawn 在建物理设备之后丢弃，或 Chromium 的适配器检查不通过 | 把该日志的能力回答与 [platform.md](platform.md) 的硬性步骤表逐项对照；取 Dawn 的原因文字 |
| `ACCEPT`、`caps level=11_0`，设备在页面结果之后仍在用 | 本 GPU 的名字 | `nosandbox` 下页面用本适配器。同一次开机带沙箱那一次仍是 SwiftShader 时，原因在 GPU 沙箱 | 按第 5 步的表看带沙箱那一次的调试输出，再按下一节的判读表定原因 |

## 开发板判据

切片 `D12-LAYR-WGPU:sigpolicy`（`board-checks.psd1`）在开发板上直接核对"只装载微软签名的映像"这一进程缓解策略对本驱动用户态驱动文件的作用，用于判清[带沙箱时缺少本适配器的原因](platform.md#带沙箱时缺少本适配器的可能原因)。它不启动 Edge，屏幕上不绘制任何内容，不改注册表与开关文件，不需要有人在场，约 1 分钟。

- `on` 一步：一个 `pwsh` 进程先给自己打开 `ProcessSignaturePolicy` 的 `MicrosoftSignedOnly` 位（`SetProcessMitigationPolicy`，策略号 8，标志 1）并读回，再逐个映射下列文件。`ProcessSignaturePolicy` 在 `PROCESS_MITIGATION_POLICY` 里排第 9 项，值为 8 `[SDK: winnt.h:13012-13021]`；`MicrosoftSignedOnly` 是第 0 位 `[SDK: winnt.h:13136-13140]`。
- `off` 一步：另一个 `pwsh` 进程不开策略，映射同一组文件作对照；再写出各文件的签名，读近 15 分钟的代码完整性日志（含 `on` 一步留下的事件）、`msedge.exe` 以往被拒的本驱动文件，以及缓解日志。
- 映射用 `LoadLibraryExW` 加 `DONT_RESOLVE_DLL_REFERENCES` `[SDK: libloaderapi.h:361]`：只建映像映射，不解析导入、不调入口，文件里的代码不运行；签名策略在映射时由内存管理器核对 `[参考: ext-src/ms-learn-process-signature/exploit-protection-reference.html:951]`。
- 文件：系统目录的 `d3d12.dll`（微软签名，对照）；注册表 `UserModeDriverName` 里的 `rk3588gpu_umd12.dll` 与 `rk3588gpu_umd.dll`；`VulkanDriverName` 清单同目录的 `vulkan_panfrost.dll`；系统目录与 Edge 安装目录的 `vulkan-1.dll`，Edge 安装目录的 `vk_swiftshader.dll`。文件不存在时写 `result=missing`。
- 输出行：`UMDPATH <名字> <路径>`；`POLICY readback MicrosoftSignedOnly=<0|1> flags=0x<标志>`；`LOADTEST policy=<on|off> name=<名字> result=<ok|err <错误码>|missing>`；`SIG name=<名字> status=<状态> type=<签名类型> signer=<签名者>`；`CIEVENT recent|edge …` 与 `MITEVENT …`（`EventData` 的字段名与取值）；`CICOUNT recent=<n> edge=<m>`。
- 对开发板的改动只有一处：被拒的映射在代码完整性日志与缓解日志里各留一条事件。

判据（全部成立时切片为 PASS，即"测试签名的 D3D12 与 Vulkan 用户态驱动在这一策略下被拒"成立）：

| 判据 | 来源 | 要求 |
|---|---|---|
| `path` | `on` | 注册表里找到本驱动的 D3D12 用户态驱动：`UMDPATH rk3588gpu_umd12.dll <路径>` |
| `policy` | `on` | 策略已打开：`POLICY readback MicrosoftSignedOnly=1` |
| `ms` | `on` | 策略下 `d3d12.dll` 正常映射 |
| `plain.umd12`、`plain.vk` | `off` | 不开策略时 `rk3588gpu_umd12.dll` 与 `vulkan_panfrost.dll` 都能映射 |
| `umd12`、`vk` | `on` | 策略下这两个文件映射失败（`result=err <错误码>`，预期 577） |

`umd11`、`loaders`、`sig`、`ci`、`cicount`、`mit` 只记录。

同一次上板里，另以 `r-edge-webgpu.sh` 运行两次（每次前删除用户数据目录，缺省那一次照"取适配器的取证"第 3 步开调试输出的接收程序）：

```
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12 thirdparty
```

判读：

| 读数 | 结论 |
|---|---|
| 切片 PASS：`on` 一步 `rk3588gpu_umd12.dll` 与 `vulkan_panfrost.dll` 为 `result=err 577`，`off` 一步的 `CIEVENT recent` 有 `pwsh.exe` 对这两个文件的 3033（`RequestedPolicy=8`） | 测试签名模式下，本驱动的测试签名文件同样过不了 `MicrosoftSignedOnly`。剩下的一环是 Edge 是否打开这一策略，看下面几行 |
| 切片 PASS，且 `CIEVENT edge` 有 `msedge.exe` 对 `rk3588gpu_umd12.dll` 的 3033，或缺省一次打印 `msedge.exe refused rk3588gpu_umd12.dll <n> time(s)`，n 不小于 1 | 结论成立：带 GPU 沙箱的 Edge 因映像签名策略装不上本驱动的 D3D12 用户态驱动。`vulkan_panfrost.dll` 也有 3033 时，Vulkan 一项同因。处理见 [platform.md](platform.md#带沙箱时缺少本适配器的可能原因)"修法" |
| `thirdparty` 一次：`GPUPROC … allow-third-party-modules=1`，结果行 `adapter=RK3588 Mali-G610 GPU`，调试输出有 `OpenAdapter12: ACCEPT … (d3d12 on: file)` 或 `(d3d12 on: env)`，`ci-events.txt` 没有 `msedge.exe` 对本驱动文件的 3033 | 只撤掉签名策略、保留沙箱的其余部分就能用上本适配器：结论成立，沙箱的其他限制不挡本驱动 |
| `thirdparty` 一次：`GPUPROC … allow-third-party-modules=0` | Edge 没有把开关抄给 GPU 进程，这一次不作对照，按前两行判定 |
| `thirdparty` 一次：`allow-third-party-modules=1`，仍有 `msedge.exe` 对本驱动文件的 3033 | Edge 收到开关仍打开了这一策略（与上游不同）：结论仍成立，开发板验证只能用 `nosandbox` |
| `thirdparty` 一次：`allow-third-party-modules=1`，页面仍是 SwiftShader，没有 `msedge.exe` 对本驱动文件的 3033 | 签名策略撤掉后仍缺本适配器：沙箱另有挡住的一步。记下调试输出有没有 `OpenAdapter12`、`RKSHIM` 行，按 platform.md"剩下的可能"第二行接着查 |
| 切片 FAIL 于 `umd12`：`on` 一步 `rk3588gpu_umd12.dll` 为 `result=ok` | 测试签名模式下测试签名的映像能通过这一策略：签名策略不是原因。按 platform.md"剩下的可能"第二行接着查，结论连同读数写进 platform.md |
| `on` 一步被拒，但错误码不是 577 | 被拒的原因不是签名核对：记下错误码；`off` 一步同一文件也失败时文件本身装不上，看 `UMDPATH` 的路径 |
| `path`、`policy` 或 `ms` 不成立 | 取证无效，不得出结论：注册表里没有本驱动的 D3D12 一项（驱动包未装或档位不对）、策略没有打开，或微软签名的文件也被拒 |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 未取 | `WEBGPU-D3D12 RESULT pass adapter=nvidia/lovelace/NVIDIA GeForce RTX 4070 SUPER pixel=89,166,255,255 sum=98176`。通过。页面逻辑正确，绘制与计算的判据都能给出数值 |
| 2026-11-26 | 未取 | 退出码 0。通过 |
| 2026-11-27 | 30.0.1127.1549 | `WEBGPU-D3D12 RESULT pass adapter=google/swiftshader/SwiftShader Device (LLVM 10.0.0) pixel=89,166,255,255 sum=98176`。唯一的 D3D12 日志来自页面结果约两分钟后的第二个 `gpu-process` 进程：`ACCEPT (d3d12 on: env)`、五次打开适配器、`caps level=11_0`，建设备后正常销毁，没有拒绝行。不通过：页面用 SwiftShader。这份 D3D12 日志与页面取适配器无关，但给出了 Dawn 各项硬性要求的驱动回答，开关与等级都打开时全部满足 |
| 2026-11-27 | 30.0.1127.1827 | 页面结果同上；`d3d12umd` 新日志 0 行；为页面取适配器的 GPU 进程在 `--v=1` 下只有 5 行，没有 Dawn 的行；第二个 `gpu-process` 进程只建了 D3D11 设备。不通过：页面用 SwiftShader。GPU 进程在沙箱里不写驱动日志，未能判定它是否打开本适配器 |
| 2026-11-28 | 30.0.1128.1454 | 缺省：`adapter=google/swiftshader/SwiftShader Device (LLVM 10.0.0)`；为页面取适配器的 GPU 进程没有驱动日志；Dawn Info 里本适配器只有 `D3D11 backend` 一项，另有 `D3D12 backend - Microsoft Basic Render Driver`、`Vulkan backend - SwiftShader Device (LLVM 10.0.0)` 与 `D3D11 backend - Microsoft Basic Render Driver`；`Sandboxed: true`。该进程在页面结果之后 43 秒（16:34:17.367）由视频编码一侧写 `D3D12CreateDevice failed: … (0x887A0004)`（`media\gpu\windows\d3d12_helpers.cc`，不带适配器）。唯一的新 D3D12 日志来自页面结果之后的第二个 `gpu-process` 进程。`nosandbox`：`adapter=RK3588 Mali-G610 GPU`，该进程日志 `ACCEPT (d3d12 on: env)`，页面结果之前（16:39:25.601）建成一台设备，页面结果约 48 秒后（16:40:15）又建两台；Dawn Info 另列本适配器的 `D3D12 backend` 与 `Vulkan backend - Mali-G610 MC4`。两次 WebGPU 都是 `Hardware accelerated`，`GL_RENDERER` 都是本适配器上的 ANGLE D3D11。调试输出未收到（`dbgviewcli` 未带 `--accepteula`）。不通过（缺省）。已排除强制回退与 ANGLE 不在本适配器上；带沙箱时本适配器的 D3D12 与 Vulkan 两项都缺失，原因未区分：看不到环境变量开关，或沙箱挡住了两个驱动共有的某一步（[platform.md](platform.md)"带沙箱时缺少本适配器的可能原因"）。脚本另建文件开关并显式授读；待复测 |
| 2026-12-05 | 30.0.1205.615 | 缺省：`adapter=google/swiftshader/SwiftShader Device (LLVM 10.0.0) pixel=89,166,255,255 sum=98176`；文件开关建成、授读退出码 0、运行后删除；调试输出 1,324 行，为页面取适配器的 GPU 进程写了 `OpenAdapter10_2: ACCEPT process msedge.exe (default)` 与 `d3d10umd: cannot open the log file … GetLastError=5`，没有 `OpenAdapter12`、`d3d12umd: cannot open the log file` 与 `RKSHIM` 行。`nosandbox`：`adapter=RK3588 Mali-G610 GPU pixel=89,166,255,255 sum=98176`，为页面取适配器的进程的 D3D12 日志有 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: env)`、`caps level=11_0`，设备建成。两次的 Linkr 截图都是深灰底上一个静止的浅蓝三角形；内核日志没有 E 行。不通过：带沙箱时页面仍用 SwiftShader。`nosandbox` 时页面用本适配器，绘制与计算的读数都对。按"取适配器的取证"第 5 步的表第一行：沙箱里的 GPU 进程没有调用到本驱动的 `OpenAdapter12`，也没有垫片装不上实体的行；"看不到环境变量"一种原因排除（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)）。余下的判定要 Chromium 的源码 |
| 2026-12-05 | 未取 | `on`：`POLICY readback MicrosoftSignedOnly=1 flags=0x5`；`d3d12.dll`、Edge 自带的 `vulkan-1.dll` 与 `vk_swiftshader.dll` 为 `ok`，系统目录的 `vulkan-1.dll`（LunarG 签名）为 `err 577`；电脑上没有本驱动，三个本驱动文件为 `missing`。`off`：全部 `ok`；代码完整性日志有 `pwsh.exe` 对系统 `vulkan-1.dll` 的 3033（`RequestedPolicy=8 ValidatedPolicy=1 Status=3221226536`）与 3089，缓解日志有事件 12。另以同一做法映射 Intel 与 NVIDIA 的 WHQL 签名用户态驱动，全部 `ok`。上板运行一次（1 个切片、不出画面、1 分钟）。通过（电脑）。切片脚本可用，签名策略的读数与拒绝记录都能取到；开发板上尚无读数 |
| 2026-12-05 | 30.0.1205.1047 | `sigpolicy`：`on` 一步 `POLICY readback MicrosoftSignedOnly=1 flags=0x5`，`rk3588gpu_umd12.dll`、`rk3588gpu_umd.dll`、`vulkan_panfrost.dll` 为 `err 577`，`d3d12.dll`、系统与 Edge 的 `vulkan-1.dll`、`vk_swiftshader.dll` 为 `ok`；`off` 一步全部 `ok`。缺省：`GPUPROC … allow-third-party-modules=0 disable-gpu-sandbox=0`，`adapter=google/swiftshader/SwiftShader Device (LLVM 10.0.0) pixel=89,166,255,255 sum=98176`，代码完整性日志有 `msedge.exe` 对 `rk3588gpu_umd12.dll` 的 3033 一次，缓解日志有同一时刻 `msedge.exe` 的事件 12；`vulkan_panfrost.dll` 没有被拒的记录。`thirdparty`：`GPUPROC … allow-third-party-modules=1 disable-gpu-sandbox=0`，`adapter=RK3588 Mali-G610 GPU pixel=89,166,255,255 sum=98176`，D3D12 日志 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: default)`，没有 `msedge.exe` 对本驱动文件的 3033。两次的 Linkr 截图都是深灰底上一个静止的浅蓝三角形。通过：判读表第 1、2、3 行成立。带 GPU 沙箱的 Edge 因映像签名策略装不上本驱动的 D3D12 用户态驱动；只撤掉签名策略、保留沙箱其余部分时页面用本适配器，绘制与计算的读数都对。列为已知限制（[README.md](README.md#已知限制)） |

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-LAYR-WGPU:sigpolicy`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

- `源码` 行是本目录 [README.md](README.md) 的"代码位置"表里的两个文件。兼容页 `webgpu-compat.html` 归[应用与样例的验证](../../../d3d11/validation/samples-apps/README.md)（`D11-VAL-APPS`），不写进这一行。
- `L2` 一项是脚本的语法自检。`bash -n` 成功时没有输出，而判据汇总匹配命令输出的最后一个非空行，因此在同一条命令里接着打印一行标记。它只证明 `r-edge-webgpu.sh` 的语法没改坏；页面要在 Edge 里运行，不在本机运行，本模块也没有 mesa 单测。
- 切片只有 `sigpolicy`，它不启动 Edge，核对"只装载微软签名的映像"这一进程缓解策略对本驱动的 D3D12 与 Vulkan 用户态驱动的作用，判定与判读表写在上文"开发板判据"一节。Edge 的缺省、`nosandbox` 与 `thirdparty` 三次运行由 `tools/board/r-edge-webgpu.sh` 运行，不在判据文件里，本表不写这三项。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/webgl/webgpu-d3d12.html`、`gpu-win:tools/board/r-edge-webgpu.sh` | — |
| `unit` | L2 | `bash -n tools/board/r-edge-webgpu.sh && echo WEBGPU-SCRIPT: syntax ok` | `^WEBGPU-SCRIPT: syntax ok$` |
| `sigpolicy` | 切片 | `D12-LAYR-WGPU:sigpolicy` | — |
