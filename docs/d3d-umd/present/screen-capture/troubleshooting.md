# 截屏与录屏的排障

本文件按"现象 → 原因 → 怎么查 → 处理"列出截屏截不到画面、系统录屏失败的情形。判读规则见 [testing.md](testing.md)，入口与做法见 [design.md](design.md)。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 经 ssh 运行时打出 `session 1 exit ?`，`-- session 1 output --` 之后停在某一行，没有 `CAPFG`、`CAPCHECK` 行，末行 `RESULT pass=0 fail=0 skip=0 exit=2`。开发板实测：三个截屏切片都停在 `CAPMON selected monitor[1] 1920x1080 at (0,0)` | 会话 1 的子进程没有写出 `CAPCHECK_EXIT_<n>` 一行，会话 0 拿不到它的退出码。现行脚本里未处理的终止错误都写成 `ERROR` 行、`RESULT … exit=2` 与 `CAPCHECK_EXIT_2`，会话 0 拿得到退出码 2；仍是 `exit ?` 说明子进程崩溃、在脚本开始运行之前失败（例如参数绑定失败）或被停掉。开发板实测的一次（没有补救的旧脚本）：计划任务以控制台用户的受限令牌运行，内核日志目录只给 SYSTEM 与 Administrators，第一个截法记内核日志位置时 `Test-Path` 被拒绝访问，错误只进了计划任务隐藏窗口的标准错误；见 [design.md](design.md)"会话 1 的运行身份" | 有 `ERROR: capture-check stopped on an unhandled error (<异常类型>): <错误文本>` 一行时，读其后的 `ERROR:   At <脚本>:<行> char:<列>`、出错的那一行代码与 `ERROR:   stack:` 的调用链。异常类型是 `System.UnauthorizedAccessException`、路径在 `C:\rock5t\gpu\logs` 下时，子进程没有管理员令牌：会话 0 的 `console user ...` 一行写 `run level Highest` 才是现行脚本。只有 `ERROR: the session 1 run wrote no CAPCHECK_EXIT_ line ...` 与 `ERROR:   output file <文件> (<行数>); task state <状态> after <秒> s; last task result 0x<码>` 两行时按结果码判：`0x00000001` 是 pwsh 以 1 退出而没有经过脚本的补救，多是参数在脚本运行之前绑定失败；`0x00041301`（`SCHED_S_TASK_RUNNING`）是任务仍在运行时会话 0 停止了等待，状态是 `unknown` 时是查询任务状态没有返回；`0x00041306`（`SCHED_S_TASK_TERMINATED`）是任务被停掉 [SDK: shared/winerror.h:33784、33829]；`0xC0000005` 一类是进程崩溃。输出文件就是会话 1 写的那一份，`nothing written` 说明脚本一行都没有运行 | 按 `ERROR` 行指出的位置处理。内核日志拒绝访问：用现行脚本（计划任务以 `RunLevel Highest` 运行）；在会话 1 的终端里直接运行时用管理员 pwsh 7，不是管理员时脚本以 2 退出并写出原因 |
| `dflip`、`fsfront` 两个场景三种截法截到的帧全是场景以外的画面（`dflip` 判 `stale`，`fsfront` 各帧 `bg` 为 0），`dda` 只有一两帧；`mpo`、`mpoyuv` 两个场景三种截法都截到 | 截屏在场景程序退出之后才开始，截到的是桌面；不是驱动的问题。这两个场景等场景输出里的一行出现后才启动 `capprobe`。`d3d11probe` 的标准输出重定向到文件时，C 运行库按 4096 字节整块缓冲；分步行不带换行、当时也不主动写出，而 `-dflip` 的全部输出约 2.5 KB、`-fsfront` 约 3.9 KB，都不足一块，要到进程退出才落盘。脚本在场景退出后读到这一行，就把它当作就绪。`mpo`、`mpoyuv` 按固定秒数等待，截屏落在场景运行期间，截到的是场景。开发板实测（内核日志的时刻，单位秒）：`dflip` 的 `dda` 一次，场景进程 7448.998 建设备、7455.905 销毁设备，`capprobe` 7456.364 才建设备；`wgc` 一次是 7464.198、7470.952 与 7471.269；`fsfront` 的 `dda` 一次是 7522.431、7524.529 与 7524.980。电脑实测：场景运行的约 6.9 秒里输出文件长度一直是 0，退出后是 2696 字节 | 这一段的内核日志增量里，比较场景进程与 `capprobe` 两个进程号的 `ddi: create device ... pid <进程号>` 与 `ddi: destroy device` 行的时刻；场景输出版本行（`d3d11probe <版本>`，`-dflip` 时是第二行）的版本低于 `d3d11probe 1.51` 即是没有主动写出分步行的旧程序 | 用版本行为 `d3d11probe 1.51` 或更高的场景程序（每一步开始时写出分步行）与现行的 `capture-check.ps1`：场景已退出时不算就绪，判 `FAIL reason=scene exited before the capture`，不截屏 |
| `fsfront` 一行判 `FAIL reason=scene exited during the capture`，或 `gdi` 有一两帧全黑、`dda` 判 `AcquireNextFrame failed` | 截屏没有落在稳定的全屏画面上：不带 `-hold` 的 `-fsfront` 交一帧之后随即做读回、退出全屏、换交换链进出全屏并退出，开发板实测从交帧到进程退出约 1.2 秒，短于 `capprobe` 的启动（约 0.6 秒）加截取；全黑帧落在这些过渡上，见 [design.md](design.md)"独占全屏场景里的过渡帧" | 场景输出里有没有 `fsfront: hold in fullscreen` 一行与其后的 `fsfront hold <H> s: presents=...` 一行；版本行低于 `d3d11probe 1.54` 的程序没有保持段 | 用 `d3d11probe 1.54` 或更高与现行的 `capture-check.ps1`（场景带 `-hold 12`，等保持段的行出现后截 6 秒） |
| `dflip`、`fsfront` 一行判 `SKIP reason=foreground window blocks the scene (kind=other ...)`；或 `fsfront` 判 `FAIL reason=scene exited before the capture (exit 1; scene error: SetFullscreenState(TRUE, primary output) failed, hr=0x887a0022 (exclusive fullscreen unavailable); ...)`，`dflip` 的帧全是 `other`、判 `app frames below 95%` | 桌面上有别的顶层窗口占着前台，不是驱动的问题。开发板实测是系统的设置窗口与任务栏的快捷面板：场景程序的窗口无法取得前台，系统的 DXGI 一层对进独占全屏返回 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887a0022`），请求没有到驱动；`dflip` 的窗口被盖住。与接哪个口、显示拓扑无关 | 这一次运行的 `CAPFG` 行：`kind=other` 时 `process`、`class`、`title` 写出占着前台的窗口。判 `FAIL` 而 `CAPFG` 是 `kind=self` 的，是运行本脚本的终端窗口没有让出前台。判读规则见 [testing.md](testing.md)"前台窗口" | 关掉或最小化那个窗口后重新运行。开发板实测：经 Linkr 按 `Escape` 与 `Win+D` 清空桌面后，`fsfront` 与 `dflip` 的 `dda` 都判 `PASS`。在板上的终端里直接运行而被拦时，改为经 ssh 运行 |
| `dflip` 一行判 `FAIL reason=too few frames`，场景在截屏期间一直运行；`dda`、`wgc` 是 `frames=0 timeouts=0`，或只有一两帧而且是 `app`；`gdi` 有 9 帧左右全是 `app` | 截取时间不够，不是驱动的问题。旧安排是第 1 段 2 秒、截 1 秒，`capprobe` 的秒数又从进程启动起算：开发板上建设备加建截屏会话超过 1 秒，时限在取第一帧之前用完（0 帧、0 次超时）；`gdi` 不建设备，1 秒里每帧约 0.11 秒，取到 9 帧，不满 10 帧 | `cap-<截法>.txt` 的 `TEST cap_<截法>` 行：`frames=0 timeouts=0 lost=0` 说明一次取帧都没有做；有 `capprobe capture starts, setup took <毫秒> ms` 一行的是秒数不含准备时间的新程序 | 用 `d3d11probe 1.52` 或更高（`-dflip -seconds 12`）、打印 `capprobe capture starts` 一行的 `capprobe` 与现行的 `capture-check.ps1`（截 6 秒） |
| 场景程序在截屏期间一直运行（`CAPCHECK` 行没有 `scene exited` 的原因），截取时间足够（上一行不适用），`dflip` 仍截不到场景 | 没有出现过这种情形，原因要取证。电脑实测（NVIDIA 显卡，同一组程序）：这个场景三种截法都截到，截屏的约半秒里合成方式由 `overlay` 退回 `composed`（`dflip seg1 mode composed=25～28 overlay=38～42`），不截屏时整段是 `overlay` | 按下文"整屏翻转截不到的取证"一节取 | 按取到的事实对照 [dwm › 截屏时系统怎样取得画面](../../../external/dwm/screen-capture.md) 的各行 |
| `dflip` 或 `mpo` 不设环境变量时三段 `dflip seg<N> mode` 全是 `composed`（或 `mpo mode overlay=0`），内核日志有层 1 的 `an afbc plane needs a cluster window` 拒绝 | 应用的交换链缓冲按 AFBC 建，而这个口的第一层叠加窗口不是 Cluster 窗口：目标 2 在已提交拓扑时，第二个口的第一层叠加窗口回到没有 AFBC 解码器的 ESMART0，核对按硬件规则拒绝，属预期。不是截屏的问题，三种截法仍然截到合成后的画面。目标 2 不在拓扑时第二个口的第一层叠加是 CLUSTER0，出现这一行说明内核的回答没有读到（`notread`）、缓冲被分错了类，或者第二个口的池不是三个平面（[图层池](../../../display/mpo/layer-pool/testing.md)） | 内核日志 `W disp.mpo: check source <n> rejected (Mpo 1): plane <i> layer 1 window ESMART0, field window for the layer, ...; an afbc plane needs a cluster window` 与其后的取证行（`pid`、`kind`）；场景进程的用户态日志里 `OpenAdapter: afbc scanout read` 或 `not read` 一行与 `afbc displayable:` 一行 | 按切片 `dflip-overlay` 的判读表（[testing.md](testing.md)"开发板判据"）分清是没有读到回答、资源被分错了类，还是被拒的分配属于别的进程；做法见 [design.md](design.md)"AFBC 交换链缓冲在整屏翻转场景里进直接扫描" |
| 内核日志 `ddi: Present ... (blt/fill) ...` 的 W 级拒绝行写 `blt/fill on a non-null context without a present blt registration`，上下文是 dwm 的 | dwm 的上下文没有登记位块呈现模板，输出复制的拷贝被拒 | 看同一上下文有没有 `escape PRESENT_BLT_REG: context <上下文> registered` 行，或 `escape PRESENT_BLT_REG refused` 的原因 | 登记见 [blit 交换链](../blt-swapchain/README.md) |

## 系统录屏失败

系统录屏程序（Xbox Game Bar、Snipping Tool 一类）选编码器与取帧方式的规则不开源（[编码器 MFT › 平台](../../../video/encode/hmft/platform.md)）。失败时按两个切片的读数定位到本驱动的哪一段：`D3D-PRES-CAPT:record` 在缺省开关下跑三种组合，`D3D-PRES-CAPT:record-hwenc` 在缺省状态下只跑 `rec-hw-gpu`（硬件变换开关加 D3D11 设备管理器，Sink Writer 选本项目 HMFT）。读数行是 `CAPCHECK scene=dflip method=rec-sw-cpu|rec-sw-gpu|rec-hw|rec-hw-gpu`，以及加前缀 `CAPOUT` 转出的 `REC stage=…`、`REC transform[…]`、`REC frames …`、`REC color=…`、`REC-ENUM …`、`REC-APPREC …`；判读规则见 [testing.md](testing.md) 的"录屏（rec-*）"一节。

| 读数 | 结论 | 归哪个模块 |
|---|---|---|
| `rec-sw-cpu` 在 `capture` 失败（`CAPOUT REC stage=capture FAIL`），`D3D-PRES-CAPT:dflip-capture` 的 `wgc` 一行同样不通过 | WGC 取帧本身不通 | `D3D-PRES-CAPT` |
| `rec-sw-cpu` 通过、`rec-sw-gpu` 在 `encoder-create` 或 `write` 失败（`CAPOUT REC stage=encoder-create\|write FAIL`），`CAPOUT REC transform[…]` 里有 `category=video-processor` 一项 | DXGI 表面输入或视频处理器的读回不通（`CAPUMD` 的 `vpblt` 大于 0 时才经 D3D11 视频处理） | D3D 用户态驱动的拷贝与映射；`vpblt` 大于 0 时 `VID-D11V-VP` |
| 缺省开关下 `CAPOUT REC-ENUM hardware count=0`，`record-hwenc` 通过 | 系统按排序找不到硬件 H.264 编码器；系统录屏程序要硬件编码器时因此不能录 [推断] | `VID-ENC-HMFT`（缺省开关） |
| `record` 的 `rec-hw` 一行 `CAPOUT REC encoder="-" hardware_url=- manager=d3d12`，`CAPOUT REC-HWTRY result=accepted`，`CAPOUT REC-ENUM approved count=0` | 已知限制：D3D12 设备管理器下 Sink Writer 不选本项目 HMFT，HMFT 本身接受同一组设置；只记录。成因是平台行为：Sink Writer 向 D3D12 设备管理器取 `IDXGIDevice` 得到 `E_NOINTERFACE`，不按适配器枚举硬件 MFT，激活 `MFTEnumEx` 排序后的第一项，即系统的软件编码器；本项目 HMFT 没有微软签发的优先级，排在它之后（[编码器 MFT › 平台](../../../video/encode/hmft/platform.md)的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）。`REC-ENUM approved count=0` 是另一件事（批准的插件策略不列出没有优先级的 MFT），不是这一行的成因 | — |
| `record-hwenc` 的 `CAPOUT REC encoder=` 不是 `"Microsoft AVC DX12 Encoder HMFT"`（`manager=d3d11`），切片 `FAIL` | D3D11 设备管理器下 Sink Writer 没选中本项目 HMFT，与开发板实测不符：先看 `CAPOUT REC-ENUM hardware` 有没有它（没有时查注册与 `-WithHmft`），再看 `CAPOUT REC-HWTRY`：`result=rejected step=<调用> hr=<值>` 时看 `CAPDIAG rec-hw-gpu umd12` 里驱动的拒收行，落在 D3D12 编码能力时归 `VID-D12V-ENC`，落在 HMFT 前端的类型检查时归 `VID-ENC-HMFT` | `VID-ENC-HMFT` 或 `VID-D12V-ENC` |
| `record-hwenc` 选中了本项目 HMFT，`CAPCHECK … method=rec-hw-gpu` 不是 `PASS`；`CAPOUT REC color=… readback=` 约为 `0,135,0`、`readback_verdict=stale` | HMFT 编码时读到的输入全是 0：D3D12 一侧打开 HMFT 另建的可共享 NV12 时没有视频布局（行距按 0 读）。看 `CAPDIAG rec-hw-gpu umd12` 的打开与 `pfnEncodeFrame` 输入行 | `D12-SHR-RES`、`VID-D12V-ENC` |
| 同上，底色与写出值差一个固定偏差，方块位置对 | 视频处理器 RGB 换 NV12 的色彩范围或矩阵与编码器、解码器的约定不符 | `VID-D11V-VP` |
| 同上，`CAPOUT REC frames` 的 `stale` 不为 0 而底色对，或 `first_bad`、`last_bad` 只落在个别帧 | 编码器读到的是别的帧（D3D11 拷贝与 D3D12 编码之间的共享栅栏没有排好次序）；`VID-ENC-HMFT:d3d11-input` 的 `FRAMES` 一行能分出 `previous`、`sentinel` | `VID-ENC-HMFT` |
| `CAPOUT REC-APPREC` 的 `can_record=0` 与某个细项为 1 | 系统给出的不能录的原因，原样记 | 按细项 |
| `VID-ENC-HMFT:d3d11-input` 通过而 `record-hwenc` 的画面不对 | HMFT 的 D3D11 输入路径本身对（同样的不可共享 NV12 与拷贝），差在视频处理器或 Sink Writer 接上的变换链 | `VID-D11V-VP` |
| 各组合都通过 | 本驱动的录屏链路可用；实际遇到的失败要按所用程序再查 | — |

- 两片的结论取法：`record` 的 `rec-sw-cpu`、`rec-sw-gpu` 判 `PASS`，`rec-hw` 只记录（缺省开关下判 `SKIP`，选不中本项目 HMFT 时 `FAIL`，见上表的已知限制一行）；`record-hwenc` 要 Sink Writer 选中本项目 HMFT，且 `rec-hw-gpu` 判 `PASS`。`SKIP`（缺省开关下的 `rec-hw`）不计入失败；`record-hwenc` 的两片没有 `SKIP`，前提由 `Preflight` 判，不满足时整片 `INVALID`。
- `[推断]` 的依据：`REC-ENUM` 的 hardware 与 software 两组分别对应 `MFT_ENUM_FLAG_HARDWARE` 与不带该标志的一次列举，见 [图形测试程序 › capprobe](../../../testing/board/graphics-probes/README.md)。硬件一组为 0 而驱动在缺省开关下不报编码能力，二者相符；系统程序是否只查硬件一组查不到。

## 整屏翻转截不到的取证

本节用于上表最后一行：场景程序在截屏期间一直运行，仍截不到场景。`CAPCHECK` 行的原因是 `scene exited before the capture` 或 `scene exited during the capture` 时不用取证，按上表前两行处理。

`capture-check.ps1` 按 `-ProbeDir`（缺省是脚本所在目录）找 `d3d11probe.exe`、`capprobe.exe` 与 `probe-x64\capprobe.exe`。驱动包里没有这三个程序时，先把它们复制到脚本所在目录；找不到时脚本以 4 退出并报 `capprobe not found`，这一次取证没有任何截屏结果。

在开发板的管理员 pwsh 7 中运行。`capture-check.ps1` 放在 `C:\rock5t\tmp\`，`dflip-trace.ps1` 在 `C:\rock5t\gpu\tools\board\`（板上 `C:\rock5t\gpu` 是 `rk3588gpu-win` 工具的拷贝）。

1. 打开用户态日志的完整档（开关见[共享资源 › 开关](../../resources/shared-resources/reference.md#开关)）。dwm 不能设环境变量，用开关文件；进程内每 5 秒复核一次，对已在运行的 dwm 同样生效：

   ```
   if (-not (Test-Path C:\rock5t\tmp\rk_umd_verbose.txt)) { New-Item -ItemType File C:\rock5t\tmp\rk_umd_verbose.txt | Out-Null }
   Start-Sleep -Seconds 6
   $dwm = (Get-Process dwm).Id; $log = "C:\rock5t\tmp\d3d10umd-$dwm.log"
   Select-String -Path $log -Pattern '=== log mode: verbose (ON|off)', '=== log capped at' | Select-Object -Last 2
   ```

   正常：最后一条模式行是 `=== log mode: verbose ON`，没有 `=== log capped at`。完整档的日志上限是 64 MiB，到顶后其后的行丢弃；出现 `log capped` 时记下这一行，本次 dwm 的完整档日志不能用。
2. 在另一个管理员 pwsh 7 窗口启动 ETW 采集，录 90 秒，覆盖第 3 步的一次截屏运行：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\board\dflip-trace.ps1 -Seconds 90 -Out C:\rock5t\tmp\dflip-cap
   ```

3. 记下 dwm 日志的长度，运行一次截屏，再记一次长度，把这一段原样存下（`capture-check.ps1` 收集的 dwm 增量按关键字过滤，完整档的入口行不在其中）：

   ```
   $a = (Get-Item $log).Length
   pwsh -NoProfile -File C:\rock5t\tmp\capture-check.ps1 -Scene dflip -Method dda -Dump -Out C:\rock5t\tmp\cap-dflip-v
   $b = (Get-Item $log).Length
   $fs = [IO.File]::Open($log, 'Open', 'Read', 'ReadWrite'); $fs.Position = $a
   $buf = [byte[]]::new($b - $a); [void]$fs.Read($buf, 0, $buf.Length); $fs.Close()
   [IO.File]::WriteAllBytes('C:\rock5t\tmp\cap-dflip-v\dwm-window.log', $buf)
   ```

4. 第 2、3 步换 `-SceneEnv RK_UMD_AFBC_PRIMARY=0`（输出目录 `cap-dflip-noafbc`）各做一次；再换 `-Scene mpo`（输出目录 `cap-mpo-v`）做一次，作 dwm 合成时的对照窗口。
5. 取完后删除开关文件：`Remove-Item C:\rock5t\tmp\rk_umd_verbose.txt`。
6. 取回 `C:\rock5t\tmp\dflip-cap\`、三个 `cap-*` 输出目录与 `capture-check.ps1` 的输出原文。在电脑上解 ETW：`pwsh -NoProfile -File tools\board\dflip-decode.ps1 -Csv <dflip-cap 里的 .csv> -Out <txt>`。

要读的事实：

- 场景输出（`scene-dda.txt`）的 `dflip seg<N> mode composed=… overlay=…` 行：截屏期间是 `overlay` 还是 `composed`，两次运行是否相同。电脑实测的参照：截屏的约半秒里系统把场景由 `overlay` 退回 `composed`，这一段的计数里两种都有；全是 `overlay` 说明系统没有为截屏退回合成，全是 `composed` 说明场景本来就没有进入直接扫描。
- Dwm-Core 事件 144（`fDirectFlip`）在截屏期间是否保持 1，事件 146 的 `fSupported` 与尺寸；事件的含义见 [dwm › 直接翻转](../../../external/dwm/direct-flip.md)。
- `dwm-window.log`：`_Present1`、`DrawIndexed`、`Draw`、`CreateShaderResourceView1` 各几行，与 `cap-mpo-v` 的同名文件比；有没有尺寸 1920x1080、pitch 7680 的 `OpenResource #<n>: opened ...` 行，以及 `QueryScanoutCaps ... modifier=0x800000000000051` 行（dwm 打开了 AFBC 缓冲）。`OpenResource ... opened` 行每个进程只写前 8 次、之后每 256 次一次，看不到时不能当作没有打开。
- 场景的 `hAllocation`（开发板实测 `0x40000a00`、`0x40000a80`、`0x40000b00`）是场景进程的句柄，dwm 打开同一资源时得到自己的句柄，不按句柄值对照，按尺寸、pitch、modifier 与时刻对照。
- 内核日志增量里的 `ddi: Present combo #<组> first seen:` 行：dwm 的上下文有没有带 `Blt` 的组合，不带上下文的 `RedirectedFlip` 组合的标志值。
- `cap-dda-*.png`：截到的是什么画面。
