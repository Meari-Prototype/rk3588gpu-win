# 回归与应用验证的用法

本文件写两个板上脚本与一个电脑侧脚本的用法：回归一步 `vid-regress.ps1` 的参数、步骤表、登记行与汇总行的格式和日志目录；应用验证的运行器 `vid-apps.ps1` 与电脑侧脚本 `r-vid-apps.sh` 的参数与输出行。开发板上的运行步骤与判读见 [testing.md](testing.md)，职责与边界见 [README.md](README.md)，清单、画面与判据见 [testing.md](testing.md)"应用验证"一节。

## 回归一步

### 用法

在开发板上以管理员运行（vdecprobe 与 vencprobe 用管理级 Escape）。脚本随驱动包放在包根，缺省在脚本所在目录找探针：

```
ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1 -DryRun"
ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1"
```

- 本脚本在会话 0 运行。D3D9 各组（`dec-d3d9` 与 `dec-arch` 的会话 1 两项）要交互桌面，脚本为每次调用注册一个一次性的计划任务：principal 是控制台用户（`Win32_ComputerSystem.UserName`）、`LogonType Interactive`、`RunLevel Highest`、不存密码，动作是 `cmd.exe /d /v:on /c "…"`，探针的输出与一行 `VIDREG_EXIT_<退出码>` 写进日志目录，`ExecutionTimeLimit` 取 `-TimeoutSec`；结束后先 `Stop-ScheduledTask` 再 `Unregister-ScheduledTask`。没有控制台用户时这些项记 `INFO` 并写原因；有控制台用户而计划任务注册、启动失败或没有写出输出文件时，这一项没有运行，记 `FAIL`，说明写计划任务的结果码与输出路径。
- 日志目录要在 `C:\rock5t\` 下：控制台用户与运行脚本的账号不一定相同，运行脚本的账号的 `%TEMP%` 控制台用户读不进，`cmd` 只写一行 `Access is denied.`、退出码 5。缺省的 `<GpuRoot>\logs\` 满足这一条。
- 计划任务取 `RunLevel Highest`（以最高权限运行，控制台用户是管理员时即管理员令牌）：`<GpuRoot>\logs` 只给 SYSTEM 与 Administrators（安装脚本 `install-gpu.ps1` 的 `Set-GpuLogDirAcl`，日志目录随之继承），`RunLevel Limited` 以最低权限的用户账户（LUA）运行 [参考: ext-src\ms-docs-taskschd-session\New-ScheduledTaskPrincipal.md:203-206]，`cmd` 的重定向被拒绝访问、以 1 退出，不写出输出文件。开发板实测（不给 `-RunLevel` 时）：会话 1 的三项都记 `FAIL`，说明 `session 1 run produced no output: no output file C:\rock5t\gpu\logs\vid-regress-<时间>\dec-d3d9-arm64.txt (task last result 0x00000001; …)`。写法与截屏脚本 `capture-check.ps1` 的会话 1 计划任务相同。
- 不写注册表，不重启 GPU 设备，不改开关。要改开关的核对（例如关掉 `VideoDecodeH264` 再运行）由运行者在脚本之外改，并在运行之后恢复。

### 参数

| 参数 | 缺省 | 说明 |
|---|---|---|
| `-Package` | 脚本所在目录 | 驱动包目录。ARM64 的 `vdecprobe.exe`、`vencprobe.exe`、`kmtsmoke-arm64.exe`、`gpudiag.ps1` 在包根；x64、x86 的 `vdecprobe.exe` 在 `probe-x64\`、`probe-x86\` |
| `-GpuRoot` | `C:\rock5t\gpu` | 工具的备用位置 `<GpuRoot>\tools\`（同样的相对路径）、内核日志与日志目录的父目录 |
| `-LogDir` | `<GpuRoot>\logs\vid-regress-<yyyyMMdd-HHmmss>` | 本次回归的日志目录 |
| `-KernelLog` | `<GpuRoot>\logs\rk3588gpu-kernel.log` | 内核日志 |
| `-TimeoutSec` | 300 | 每次外部调用的超时秒数（10～3600）。到时结束整个进程树，该项记 `FAIL`，说明写 `hung: killed after <n> s` |
| `-NoFault` | 不给 | `fault` 一步的三项记 `INFO`（`-NoFault is given`） |
| `-NoMultiArch` | 不给 | `dec-arch` 一步的四项记 `INFO`（`-NoMultiArch is given`） |
| `-D3d12Video` | 不给 | 运行 `d3d12` 一步（D3D12 视频各组）。不给时这一步在计划里写 `skipped: not requested` |
| `-Hmft` | 不给 | 运行 `mft` 一步（驱动包里的两个硬件编码 MFT）。八项 `hmftenc` 只在 `VideoEnc` 与对应编码的专利开关读作开时运行，关时这一项记 `SKIP` 并写开关名。不给时同上 |
| `-Baseline` | 空 | 上一次回归的日志目录；给出时最后运行 `baseline` 一步，与它逐份对照。不给时同上 |
| `-Vdecprobe`、`-VdecprobeX64`、`-VdecprobeX86`、`-Vencprobe`、`-Kmtsmoke`、`-Gpudiag` | 空 | 覆盖工具路径；不给时先查 `-Package`，再查 `<GpuRoot>\tools\` |
| `-D3d12probe`、`-D3d12probeX64`、`-Hmftprobe`、`-Hmftenc`、`-HmftencX64` | 空 | 同上；缺省的相对路径是 `d3d12probe.exe`、`probe-x64\d3d12probe.exe`、`hmftprobe.exe`、`hmftenc.exe`、`probe-x64\hmftenc.exe` |
| `-DryRun` | 不给 | 按假定的运行状态打印计划，不运行任何程序、不建目录、不写文件，退出码 0 |

`-DryRun` 不读开发板的状态，计划按"四个专利开关都开、`Parameters` 的 `VideoEnc` 在（没写或为 1）、AV1 节点 2、编码节点 3、IEP2 与 VEPU121 没有节点（`VideoIep`、`VideoJpege` 的缺省）、有控制台用户"假定，并在开头写一行 `assumed run state (a dry run reads nothing): …`。实际运行时按读到的状态重算计划，并在 `=== plan` 一段打印。

### 步骤

会话 0 指运行本脚本的会话，会话 1 指控制台用户的桌面会话。

| 步 | 会话 | 程序与参数 | 条件 | 判据 |
|---|---|---|---|---|
| `precheck` | 0 | — | 总是 | 以管理员运行、`ACPI\RKCP3005\0` 的状态是 `OK`、找得到 `vdecprobe.exe` 与 `gpudiag.ps1`；不满足时 `RESULT: STOPPED (<原因>)`、退出码 1 |
| `state` | 0 | `gpudiag state`；读适配器类键的四个专利开关与 `Parameters` 的 `VideoEnc` | 总是 | `INFO`：节点数、各引擎的节点序（`vdec0`、`av1`、`enc`、`iep2`，以及有节点的 VEPU121 核数）、各解码与编码开关的原值与读数、控制台用户；没有 `video_jobs` 行、该行 `not reported` 或 `nodes` 小于 2 时 `RESULT: STOPPED (video is not running: <原因>)` |
| `dec-kmt` | 0 | `vdecprobe.exe -reject -empty -pcm -h264 -vp9 -hevc`，AV1 有节点时加 `-av1` | 总是 | `RESULT` 的 `pass` 大于 0、`fail=0`、`exit=0` |
| `dec-d3d11` | 0 | `vdecprobe.exe -d3d11caps -d3d11dec -d3d11vp -d3d11e2e -expect-h264 <on\|off> -expect-hevc <on\|off>` | 总是 | 同上 |
| `dec-d3d9` | 1 | `vdecprobe.exe -d3d11mf -d3d9caps -d3d9dec -d3d9mf -d3d9vp -dxvahd -expect-h264 … -expect-hevc …` | 有控制台用户 | 同上 |
| `dec-arch` | 0、1 | `probe-x64\vdecprobe.exe` 与 `probe-x86\vdecprobe.exe`：`-d3d11caps -d3d11dec`（会话 0）与 `-d3d9caps -d3d9dec`（会话 1），开关同上 | 不给 `-NoMultiArch`；会话 1 两项另要控制台用户 | 每次调用各一行，同上 |
| `enc-kmt` | 0 | `vencprobe.exe -reject -h264e -h265e`；`-h264e -rc all`；`-h265e -rc all` | 编码有节点 | 每次调用各一行，同上 |
| `d3d12` | 0 | 子进程环境设 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`：`d3d12probe.exe -vcaps -vdec -venc -vproc -vaux` 与 `probe-x64\d3d12probe.exe -vcaps -vdec`，都带 `-expect-h264 … -expect-hevc … -expect-av1 … -expect-h264e … -expect-hevce …` | 给了 `-D3d12Video` 且找得到 `d3d12probe.exe`；x64 一项另要 `probe-x64\d3d12probe.exe` | 每次调用一行：`pass` 大于 0、`fail=0`、`exit=0`；`SKIP` 只列在说明里 |
| `mft` | 0 | `hmftprobe.exe list -activate`；`hmftenc.exe -codec h264\|hevc -enum -frames 60 -qp 26`（ARM64 与 `probe-x64\hmftenc.exe`）；`hmftenc.exe -codec h264\|hevc -sinkwriter -manager d3d11 -expect-ours -frames 60`；`hmftenc.exe -codec h264\|hevc -sinkwriter -manager d3d12 -frames 60`（只记 `INFO`）；八项 `hmftenc` 的子进程环境设 `RK_D3D12=1` | 给了 `-Hmft` 且找得到 `hmftprobe.exe`；`hmftenc` 各项另要各自的程序与编码节点，并且 `VideoEnc` 与对应编码的专利开关读作开（关时记 `SKIP` 并写开关名） | 见下文"硬件编码 MFT 的判定" |
| `baseline` | — | 与 `-Baseline` 目录里同名的输出对照 | 给了 `-Baseline` | 两边都有的输出每份一行，计数一行；见下文"与上一次回归对照" |
| `jobs` | 0 | `gpudiag state`，与 `state` 一步的读数相减 | 总是 | 各段 `fail`、`timeout`、`reset`、`fault` 的增量为 0；解码段的 `done` 合计增加；AV1 有节点时 `video_jobs_av1` 的 `done` 增加；`enc-kmt` 运行过时 `video_jobs_enc` 的 `done` 增加；任何字段变小（期间重启过设备）判失败 |
| `klog` | 0 | 内核日志 | 总是 | 等 3 秒让日志落盘（驱动的落盘线程每 1 秒把内存环里没落盘的内容写进文件，见[内核日志的设计](../../../kmd/diagnostics/kernel-log/design.md)"落盘与轮转"），只读 `state` 之后新写的一段，其中的 `E` 行种类与 `state` 时整份日志的种类比：没有新的种类。日志在期间轮转时先读 `<日志>.1` 从 `state` 时的长度起的尾段，再读新文件从 0 起；`.1` 不在或比那个长度短（截断，或轮转了两次）时记 `INFO`、不比较。日志文件不在时判失败 |
| `fault` | 0 | `vdecprobe.exe -fault`；AV1 有节点时 `vdecprobe.exe -av1fault`；编码有节点时 `vencprobe.exe -fault` | 不给 `-NoFault` | 每次调用各一行，同上 |
| `after` | 0 | `vdecprobe.exe -pcm`；`kmtsmoke-arm64.exe -Timeout 5000` | 总是 | vdecprobe 同上；kmtsmoke 退出码 0 且有以 `RESULT PASS` 开头的行 |

- `-expect-h264`、`-expect-hevc` 取两个解码专利开关（`VideoDecodeH264`、`VideoDecodeHevc`）的读数。开关在适配器类键 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<NNNN>`，`<NNNN>` 取 GPU 设备的 `DEVPKEY_Device_Driver`；值不存在为关，`REG_DWORD` 的 1 为开，其它值与其它类型都按关，与驱动的读法相同。类键读不到时四个专利开关都按关，`state` 的说明写原因。
- 不给 `-expect-av1`：vdecprobe 按节点元数据自己推 AV1 的期望。
- `d3d12` 一步的五个 `-expect-*`：`-expect-h264`、`-expect-hevc` 同上取两个专利开关；AV1 解码没有开关，有 AV1 节点时为 `on`；`-expect-h264e`、`-expect-hevce` 在编码有节点时为 `on`。`d3d12probe` 与 `hmftenc` 都是 D3D12 进程，子进程环境设 `RK_D3D12=1` 才被用户态驱动放行（缺省关，见 [D3D12 加载策略](../../../d3d12/loading/policy/reference.md)）；`RK_D3D12_LEVEL=11_0` 只加在 d3d12probe 子进程的环境里，与 d3d12probe 在开发板上的用法相同（见 [D3D12 视频探针的测试](../d3d12probe-video/testing.md)"开发板上的用法"）。
- `d3d12` 与 `mft` 两步缺省不运行：两步都要在开发板上通过之后才进缺省回归，包里有程序不等于功能已经就绪，因此只在显式给出开关时运行。`d3d12` 一步已由切片 `VID-TEST-APPS:regress-d3d12` 运行；`mft` 一步单列切片 `VID-TEST-APPS:regress-hmft`，其 `Preflight` 照 `VID-ENC-REG:hmft-reg` 的 HMFT 注册前提读板上实装包的 `build-info.txt`：没有 `hmft addreg` 一行（包不是 `-WithHmft` 出的）时整片判 `INVALID`，不判 `FAIL`。
- `mft` 一步的八项 `hmftenc` 按开关判：`VideoEnc`（`Parameters`）或对应编码的专利开关（`VideoEncodeH264`、`VideoEncodeHevc`）读作关时，这一项记 `SKIP`，说明写 `skipped: <开关名> off`（`VideoEnc off`、`VideoEncodeH264 off` 或 `VideoEncodeHevc off`）；读作开时这一项要 `PASS`，`d3d12 encoder codec … supported=0` 与 `0xC00D6D76` 都判 `FAIL`，说明引原文并写是哪些开关读作开（不再按"编码还没有做"记 `INFO`）。`hmftprobe list -activate` 是 MFT 注册的核对，不受编码开关影响。
- 例外是 `-sinkwriter -manager d3d12` 的两项（不带 `-expect-ours`）：一律记 `INFO`，超时也是，永不判 `FAIL`；说明依次写 `info only, platform behaviour: …` 与原因、`hmftenc` 的全部 `SINKWRITER` 行（`SINKWRITER transform=0 category=video-encoder module=<模块> name="<友好名>"` 与 `SINKWRITER manager=d3d12 encoder=…`）、末行。原因：系统的 Sink Writer 向 D3D12 设备管理器取 `IDXGIDevice` 得到 `E_NOINTERFACE`，就跳过按适配器的 `MFTEnum2`，激活 `MFTEnumEx` 排序后的第一项；本项目的 HMFT 没有优先级，第一项总是系统或商店的软件编码器（开发板上是 `mfh264enc.dll`、`mfH265Enc.dll`），驱动与注册都改不了（2026-12-24 开发板实测；[硬件 MFT 的系统规则](../../encode/hmft/platform.md)的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"）。要求选中本项目 HMFT 的是 `-manager d3d11 -expect-ours` 的两项。计划行在这两项末尾写 `[INFO only]`。
- `hmftenc` 各项的登记名取程序名之后的头几个参数：`-enum` 取 3 个（`-codec <codec> -enum`），`-sinkwriter` 取 5 个（`-codec <codec> -sinkwriter -manager <d3d11|d3d12>`），两种管理器的登记名与日志名都不同。
- 给了开关而程序找不到时，这些项记 `INFO`（`program not found: <工具>`），不判失败：这两个探针随别的工作进包。
- 两步排在 `enc-kmt` 之后、`jobs` 之前，它们的作业算在 `jobs` 的增量里。
- `dec-kmt` 与 `dec-d3d11` 分成两步：vdecprobe 的 `D3DKMT` 各组与 D3D11、D3D9 各组同一次给出时只运行后者。
- `-d3d11mf` 放在会话 1 的 `dec-d3d9` 一次调用里：它要系统的 Media Foundation H.264 解码器（`CLSID_CMSH264DecoderMFT`），这个解码器在会话 0 无法创建、在会话 1 可以创建（开发板实测：会话 0 的 vencprobe 写 `the system has no Media Foundation H.264 decoder (CoCreateInstance failed)`；会话 1 的 vdecprobe `mf_build`、`mf_main`、`mf_high`、`mf_counters` 四项 `PASS`）。vdecprobe 的 D3D11 与 D3D9 各组可以同一次给出。
- `-reject` 各组按设计使 `reject` 计数增加，`jobs` 一步不判它。`fault` 一步排在 `jobs`、`klog` 之后：`-fault` 与 `-av1fault` 按设计使故障类计数增加、在内核日志写 `E` 行。`after` 之后再取一次 `gpudiag state`，只存档。
- 计数行按行名通收：行名以 `video_jobs` 开头、不是 `video_jobs_inflight`、不含 `not reported` 的每一行都解析成"段名 → 字段 → 值"。解码段是除 `video_jobs_enc` 与 `video_jobs_av1` 以外的各段，因此两核调度多出的解码核行一并算解码。`video_jobs_inflight` 没有或 `not reported` 时（旧驱动），AV1、编码、IEP2 与 VEPU121 按没有节点处理，`state` 的说明写明。
- IEP2 与 VEPU121 有没有节点也取 `video_jobs_inflight` 一行：`gpudiag` 只在有节点时写 `iep2 node <n> max <m>` 与 `vepu121-<k> node <n> max <m>` 一项（没有节点时整项不写），行里没有这一项就是没有节点。`VideoIep`、`VideoJpege` 没有打开时这两个单元不上电、没有节点（开发板实测：`video_jobs_inflight vdec0 node 1 max 0, av1 node 2 max 0, enc node 3 max 0`）。

### 判定规则

- 探针的每次调用只看探针自己的结论：取最后一行以 `RESULT ` 开头的行；没有时取拼在别的输出后面的 `RESULT pass=…`（标准错误与标准输出可能混在一行）。按 `RESULT pass=<n> fail=<n> … exit=<n>` 判：`pass` 大于 0、`fail` 为 0、`exit` 为 0 才通过；`pass=0 fail=0` 说明一项都没有做，判失败并写 `nothing was run (pass=0 fail=0)`；没有 `RESULT` 行写 `no RESULT line`，会话 1 的调用另写退出码与输出的第一行（`cmd` 启动程序失败时只写这一行）。
- 严格 `SKIP`：两个解码专利开关都开、AV1 与编码都有节点时，解码各步与 `enc-kmt` 的 `SKIP` 判失败，说明写 `SKIP not allowed …` 与名字。例外只放过运行状态说明得了的项，计划行的方括号写出正则：
  - `enc-kmt` 三项：名字符合 `^h264e-.+-(decode|drift)$` 的项。这两类项要 Media Foundation 的 H.264 解码器，它在会话 0 无法创建，vencprobe 在会话 0 运行（它的 `0x801`、`0xE02` 是管理级 Escape，要管理员令牌），按设计记 `SKIP`。
  - `dec-d3d11` 与 `dec-d3d9`，IEP2 没有节点时：`vp_deint_adaptive`、`vp_deint_adaptive_order`、`d9vp_deint_adaptive`、`hd_deint_adaptive` 四项。自适应去隔行只由 IEP2 做，用户态驱动在 IEP2 不可用时速率转换只报 bob（[视频处理器的设计](../../d3d11-video/video-processor/design.md)），vdecprobe 这四项按设计记 `SKIP`（[vdecprobe 的参考](../vdecprobe/reference.md)）。开发板实测（`VideoIep` 没有打开）：`TEST vp_deint_adaptive SKIP  rate conversion item 0 does not report adaptive deinterlacing with one previous and one future frame (ProcessorCaps=0x2 PastFrames=0 FutureFrames=0): adaptive deinterlacing not reported`，`vp_deint_adaptive_order` 一项同样。IEP2 有节点时这四项照旧不许 `SKIP`。
  - `enc-kmt` 的 `-reject` 一项，VEPU121 四核都没有节点时：名字以 `reject-u6-` 开头的项。它们要名为 `VEPU121-0`～`VEPU121-3` 的节点，开发板实测（`VideoJpege` 没有打开）二十一项都写 `… no node is named VEPU121-0..VEPU121-3 (the four JPEG cores are not registered, or VideoJpege is off)`。有任一核的节点时照旧不许 `SKIP`。
  - `dec-d3d9` 的 `mf_mpeg2` 与 `d9_mf_mpeg2`，按开发板缺前提放过：`SKIP` 原因的末尾是 `(hr=0xc004f011)` 时。这两项要系统的 MPEG-2 解码器，没有 MPEG-2 解码许可的系统上激活解码器失败，返回 `SL_E_LICENSE_FILE_NOT_INSTALLED`（`0xC004F011`，"the license file is not installed" [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\um\slerror.h:1641-1647]），vdecprobe 按设计记 `SKIP`（[vdecprobe 的参考](../vdecprobe/reference.md)）。开发板实测：两项都是 `ActivateObject of the MPEG-2 decoder MFT failed (the machine has no MPEG-2 decode license, or the decoder cannot be created) (hr=0xc004f011)`。返回值按不分大小写比；同两项的其它 `SKIP`（换成别的返回值、枚举不到解码器、解码器拒绝设备管理器）照旧判失败。计划行的方括号写 `/^(mf_mpeg2|d9_mf_mpeg2)$/ with hr=0xc004f011`。

  其它情况下 `SKIP` 只列在说明里。`fault` 与 `after` 两步不判 `SKIP`。
- 按开发板缺前提放过的项不判失败，写读数：登记行的说明加 `SKIP allowed, prerequisite missing on the board: <项名> hr=<返回值>, …`，登记行之后每项另写一行 `[SKIP] <登记名> - <项名>: hr=<返回值> <返回值的名字与含义>; probe: <探针的原因>`。`[SKIP]` 行不算一步，不进汇总表。
- 没有找到程序的调用判 `FAIL`，说明写工具名与查过的两个目录（`d3d12` 与 `mft` 两步除外，见上文）。

### 硬件编码 MFT 的判定

期望的友好名是驱动包注册的两个上游 MFT：`Microsoft AVC DX12 Encoder HMFT`、`Microsoft HEVC DX12 Encoder HMFT`。

- `hmftprobe list -activate`，每个期望名都要满足：
  - `MFTEnumEx flags=0x44` 一组（硬件、排序与过滤）里恰好一行，`vendor=VEN_50434B52`（本驱动适配器的厂商号）；
  - 紧随其后的 `  activate hr=` 行是 `hr=0x00000000`；
  - `MFTEnum2 flags=0x44` 至少有一个适配器下期望名都在；
  - 输出的最后一行以 `RESULT:` 开头（运行者附加的 `exit=<n>` 行不算）。

  其它枚举组（`0x4`、`0xC4` 等）只记在输出里，不判。不符时说明逐条写名字与读到的值，例如 `"Microsoft AVC DX12 Encoder HMFT" not listed by MFTEnumEx flags=0x44`、`activate hr=0x80040154 (want 0x00000000)`。
- `hmftenc` 的每次调用按结论行判两种结果（开关读作关时这一项根本没运行，记 `SKIP`，见上文）：
  - 通过：最后一行 `hmftenc: PASS (...)` 且退出码 0。`PASS` 而退出码不是 0 判失败并写 `want exit 0`。
  - 失败：其余都判失败，说明写退出码与失败行。三类另加原因：
    - 失败行之前有 `d3d12 encoder codec <codec> supported=0`，或失败行里有 `0xC00D6D76`（`MF_E_UNSUPPORTED_D3D_TYPE`，MFT 取 D3D12 设备时发现不支持这种编码）：本驱动没有向 D3D12 报这种编码。说明引那两行的原文，并写 `VideoEnc and VideoEncodeH264`（HEVC 一项写 `VideoEncodeHevc`）读作开——开关开时这是能力回退，判 `FAIL`，不记 `INFO`。
    - 结论行写 `D3D12CreateDevice failed` 与 `hr=0x887A0004`：说明在原文之后写 `the D3D12 user-mode driver did not admit the process (RK_D3D12=1 is set for this step; check the d3d12umd log for "OpenAdapter12: REFUSE")`。这一步已经给子进程设了开关，这一行说明开关没有生效或用户态驱动拒绝了这个进程。
  - 只记 `INFO`：`-sinkwriter -manager d3d12` 的两项，不论上面判出哪一种结果（超时也是）。说明写 `info only, <原因>; <全部 SINKWRITER 行>; <上面判出的说明>`，没有 `SINKWRITER` 行时写 `no SINKWRITER line`。原因见上文"例外是 `-sinkwriter -manager d3d12` 的两项"一条。

### 与上一次回归对照

`-Baseline <目录>` 给出上一次回归的日志目录（同一台开发板、同样的开关）。对照规则：

- 输出文件按本次计划里的文件名逐份找：两边都有的比，一边有的记 `INFO`（`only in the baseline (…)` 或 `only in this run (…)`），两边都没有的不记。登记名是 `baseline <文件名>`。
- 每份输出：`TEST` 行取"名 状态"的有序表逐项比；含 `crc` 或 `md5`（不分大小写）的行先做两条换算，再取"用例名—值"比较。都相同为通过；不同时说明写前三处不同的 `TEST` 行（同名时写 `TEST <名> base PASS, new FAIL`，错位时写序号与两边的原文）与第一条只在本次出现的 CRC 或 MD5 行（换算之后的原文）。
  - 换算：`luid=0x…:0x…` 换成 `luid=#`（适配器 LUID 每次开机都变）；`<n>-><n>` 形式的前后读数换成 `#->#`。
  - 用例名：行首 `INFO` 之后、第一个冒号之前的一段（比如 `pcm-1920x1080-key`）。
  - 值：行内全部 `crc`、`md5`、`expected` 之后紧跟的一项，依次连成一串。一项是 `0x` 开头的十六进制、32 位十六进制或原文 `(hidden)`（不分大小写）。`(hidden)` 是探针不出值时的写法，照原文比，不当作取不到值。
  - 键：用例名与值都取到时为 `<用例名>#<k>`，`k` 是同一用例名下取到值的行的序号（从 1 起）。同一用例名下可以有多行，例如 `vp9-conf-lf-deltas-25` 的 `array frame 25` 与 `separate frame 25`、同一用例名下多层输出各一行。
  - 用例名或值取不到的行（例如 `dec_av1_counters … md5 mismatch=0`）仍按换算后的整行比。
  - 两张表逐项相同为相同；行数、键或值有不同都判不同。整行里的耗时（`fence 1 in 16 ms` 与 `in 0 ms`）与地址（`va=0x…`）每次运行都可能不同，不参与比较。
- 计数一行（`baseline jobs`）：两边各用 `state-0.txt` 与 `state-1.txt` 算增量，逐段比 `done` 的增量，都相同为通过；只有一边有的段写进说明；没有两边都有的段时记 `INFO`。
- 含累计计数的行（例如 vdecprobe 的 `dec_av1_counters: luid=… Av1Done 59->61 (delta 2, …), …, md5 mismatch=0`）含 `md5`，也逐行比；`59->61` 是驱动的累计计数，取决于这次之前设备做过多少作业，换成 `#->#` 后不参与比较，`delta`、`mismatch` 等增量照比。计数的增量另由 `baseline jobs` 比较。两次回归之间不必重启 GPU 设备。

### 登记行与汇总行

每次调用一行登记，格式与 D3D11 可选能力的完整回归相同，只是登记名与说明之间的分隔符是 ASCII 的 ` - `（不用破折号）：运行器的步骤脚本按控制台代码页转写子进程的输出，936 一类双字节代码页上破折号往返有损（变成 `??` 并吞掉其后的空格）。

```
  [PASS] dec-kmt arm64 s0 vdecprobe -reject -empty - last RESULT: RESULT pass=<n> fail=0 exit=0
  [FAIL] enc-kmt arm64 s0 vencprobe -reject -h264e - last RESULT: RESULT pass=17 fail=4 exit=1; FAIL: h265e_hevc_176x144-qp, …; want pass>0 fail=0 exit=0
  [INFO] dec-d3d9 arm64 s1 vdecprobe -d3d11mf -d3d9caps - skipped: no console user (Win32_ComputerSystem.UserName is empty): session 1 cannot be used
  [PASS] dec-d3d9 arm64 s1 vdecprobe -d3d11mf -d3d9caps - last RESULT: RESULT pass=60 fail=0 exit=0; SKIP: mf_mpeg2, d9_mf_mpeg2, …; SKIP allowed, prerequisite missing on the board: mf_mpeg2 hr=0xc004f011, d9_mf_mpeg2 hr=0xc004f011
  [SKIP] dec-d3d9 arm64 s1 vdecprobe -d3d11mf -d3d9caps - mf_mpeg2: hr=0xc004f011 SL_E_LICENSE_FILE_NOT_INSTALLED (the license file is not installed: the system has no MPEG-2 decode license); probe: ActivateObject of the MPEG-2 decoder MFT failed (…)
```

- 登记名是"步 架构 s<会话> <程序> <前两个参数>"（`hmftenc` 取前三个参数）。程序名用来区分参数相同的调用，例如 `fault arm64 s0 vdecprobe -fault` 与 `fault arm64 s0 vencprobe -fault`。说明写对象、读数与期望。
- 末尾是汇总表（序号、登记名、结论、耗时秒数、说明）、一行 `total <秒> s` 与一行结论：

| 结论行 | 含义 | 退出码 |
|---|---|---|
| `RESULT: PASS (0 failed step(s))` | 没有失败项 | 0 |
| `RESULT: FAIL (<n> failed step(s))` | 有失败项 | 失败项数 |
| `RESULT: STOPPED (<原因>)` | 前置不满足或视频没有运行，没有运行探针 | 1 |
| `RESULT: DRYRUN (nothing was run, nothing was written)` | `-DryRun` | 0 |

`-DryRun` 的计划行写"步、会话、架构、程序与参数"，末尾方括号写判据档（`SKIP not allowed`、`SKIP not allowed except /<正则>/`、`SKIP listed only`；按缺前提放过的例外接在后面，写 `and /<名字正则>/ with hr=<返回值>`，没有名字正则时直接写在 `except` 之后）、`INFO only`（`mft` 一步 `-sinkwriter -manager d3d12` 的两项）或 `skipped: <原因>`。三个可选步没有请求时各占一行、写 `[skipped: not requested]`，其余各行与不带这三步时相同；带子进程环境的行在程序名前写出全部变量（`d3d12` 的 `RK_D3D12=1 RK_D3D12_LEVEL=11_0`、八项 `hmftenc` 的 `RK_D3D12=1`）。

### 日志目录

| 文件 | 内容 |
|---|---|
| `vid-regress.txt` | 屏幕输出的全文：计划、每次调用的原文（`    | ` 开头）、登记行、汇总 |
| `state-0.txt`、`state-1.txt`、`state-2.txt` | `state`、`jobs` 两步与 `after` 之后的 `gpudiag state` 原文 |
| `e-kinds-before.txt`、`e-kinds-after.txt` | 内核日志的 `E` 行种类（十六进制数换成 `0x#`、十进制数换成 `#`，排序去重）：前者取 `state` 之后的整份日志，后者取 `klog` 一步读到的新写的一段。日志里没有 `E` 行时种类列表为空，文件仍然写出，长度 0 字节，回归继续运行 |
| `dec-kmt-arm64.txt`、`dec-d3d11-arm64.txt`、`dec-d3d9-arm64.txt` | 三步的探针输出 |
| `dec-arch-<x64\|x86>-<d3d11\|d3d9>.txt` | 两个架构各两项的探针输出；会话 1 的两项末行是 `VIDREG_EXIT_<退出码>` |
| `enc-kmt-arm64-reject.txt`、`enc-kmt-arm64-rc-h264.txt`、`enc-kmt-arm64-rc-h265.txt` | vencprobe 三次调用的输出 |
| `fault-arm64-vdec.txt`、`fault-arm64-av1.txt`、`fault-arm64-venc.txt` | 三项故障注入的输出 |
| `after-arm64-vdec.txt`、`after-arm64-kmtsmoke.txt` | 收尾两项的输出 |
| `d3d12-arm64.txt`、`d3d12-x64.txt` | `d3d12` 一步两次调用的输出 |
| `mft-arm64-list.txt` | `hmftprobe list -activate` 的输出 |
| `mft-<arm64\|x64>-enum-<h264\|hevc>.txt`、`mft-arm64-sinkwriter-<d3d11\|d3d12>-<h264\|hevc>.txt` | `hmftenc` 八次调用的输出 |

## 进包与整套回归

### 进包位置

`tools/build.ps1` 把回归一步要用的文件放进驱动包，位置与 `vid-regress.ps1` 查找工具的相对路径一致：

| 包内路径 | 来源 |
|---|---|
| `vid-regress.ps1`（包根） | `tools/board/vid-regress.ps1` |
| `vdecprobe.exe`（包根） | `mesa/tests/out/arm64/vdecprobe.exe` |
| `probe-x64\vdecprobe.exe`、`probe-x86\vdecprobe.exe` | `mesa/tests/out/x64/`、`mesa/tests/out/x86/` 的 `vdecprobe.exe` |
| `vencprobe.exe`（包根） | `mesa/tests/out/arm64/vencprobe.exe` |

- 探针由 `mesa/tests/build-tests.ps1` 先编好；生成驱动包的脚本只取件并核 PE 机器类型。缺了生成驱动包停在 `FAILED: board scripts not packaged (missing): …`，列出缺的文件与补法。
- `build-info.txt` 有 `probe vdec` 与 `probe venc` 两行，写每份的包内路径与 SHA256。
- `gpudiag.ps1` 与 `kmtsmoke-arm64.exe` 本来就在包根；`d3d12probe.exe` 总在包里；`hmftprobe.exe`、`hmftenc.exe` 在生成驱动包时给出硬件编码 MFT 的开关才进包。

### 整套回归的调用

整套回归在显示设备轮之后、汇总之前运行回归一步（开关 `-Video`）：

```
pwsh -NoProfile -File <Package>\vid-regress.ps1 -Package <Package> -GpuRoot <GpuRoot> -LogDir <-base 目录>\vid-regress
```

- `-VideoD3d12` 加 `-D3d12Video`，`-VideoHmft` 加 `-Hmft`；这两个开关要同时给 `-Video`。超时 1800 秒，到时结束整个进程树。
- 整套回归的汇总表只记一行，步骤号 `VID-TEST-APPS`：退出码 0 且最后一行是 `RESULT: PASS` 判 PASS，否则 FAIL；说明写退出码、最后一行与各 `[FAIL]` 行的登记名。各步的明细在 `<-base 目录>\vid-regress\`（上文"日志目录"的各文件），子进程的屏幕输出另存 `<-base 目录>\vid-regress-run.txt`。
- 不给 `-Video` 时记一行 INFO `video round not requested (-Video not given)`；包根没有 `vid-regress.ps1` 时记 INFO 并写找的路径。
- 放在整套回归的内核日志窗口之外：`fault` 一步写 `E` 行与复位行，放进窗口会改变那一步的判据。整套回归的判据见[回归的判据 › 视频轮的判据](../../../testing/board/regression/testing.md#视频轮的判据（VID-TEST-APPS）)。

## 应用验证

### `vid-apps.ps1` 的用法

```
pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 list
pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 run <项> [-CdpPort <端口>] [-NoCdp] [-NoCover]
```

- `list` 在电脑上与开发板上都可运行，不访问开发板、不建目录。每项一行 `CASE <项> <edge|chrome|wmp> secs=<秒数> expect=<hw|info> picture=<英文画面说明>`（缺省写盖板下的说明，带 `-NoCover` 写清单原样），末行 `VIDAPPS LIST <n> case(s)`。
- `run` 在开发板上以管理员在会话 0 运行（例如经 ssh），一次运行一项。程序经一次性交互计划任务在控制台用户的会话 1 里启动；做法见 [platform.md](platform.md)"会话 1 与计划任务"。缺省每一项都在盖板下运行（[design.md](design.md)"盖板"）；`-NoCover` 只在测试者遮挡 Linkr 画面之后、为截图运行时给。
- 不改开关：两个专利开关、AV1 与编码节点、硬件编码 MFT 都只读。只有 `wmp-play-h264` 一项临时写跳过第一次启动向导的注册表值，结束时恢复（[testing.md](testing.md)"一项的过程与输出"第 3、6 步）。
- `winlist` 是 `run` 为 `wmp-play-h264` 在会话 1 起的窗口清单（`winlist <进程名,…> -Seconds <n> -OutFile <文件>`），不单独使用；写出的行见下文输出目录一表的 `wmp-windows.txt`。

| 参数 | 缺省 | 说明 |
|---|---|---|
| `-Command`（第一个位置参数） | `list` | `list`、`run` 或 `winlist` |
| `-Name`（第二个位置参数） | 空 | `run` 的项名；`winlist` 的进程名，逗号分隔 |
| `-AppsDir` | `C:\rock5t\tmp\vidapps` | 页面、短片与运行器所在的目录；浏览器的用户数据目录 `prof-<项>-<HHmmss>` 也建在这里 |
| `-OutDir` | `<AppsDir>\out` | 各项输出目录的上层 |
| `-Gpudiag` | `C:\rock5t\drivers\rk3588gpu\<现装驱动版本>\gpudiag.ps1` | 版本取 Mali 适配器的 `Win32_VideoController.DriverVersion`；`hmftprobe.exe` 在同一目录找 |
| `-UmdLogDir` | `C:\rock5t\tmp` | 用户态驱动日志 `d3d10umd-<pid>.log` 所在的目录 |
| `-TimeoutSec` | 0 | 等结果行的时限；0 为清单的运行秒数加 40 秒 |
| `-CdpPort` | 9222 | 浏览器的远程调试端口，只在 `127.0.0.1` 上连 |
| `-NoCdp` | 不给 | 浏览器不带远程调试端口，不取 CDP；判定说明写 `decoder name: not available (-NoCdp is given)`；`edge-rec-screen` 的空格键发不出（`KEY-NOT-SENT`） |
| `-NoCover` | 不给 | 不开盖板（`edge-av1web-*` 照开）：程序窗口直接出现在屏上，按不符合画面规则处理 |
| `-Seconds`、`-OutFile` | 30、空 | 只给 `winlist`：最多列多少秒、写到哪个文件 |

### `run` 的输出行

| 行 | 含义 |
|---|---|
| `=== <项>: <程序> <页面> secs=<n> expect=<hw\|info>` | 开始 |
| `picture: <英文画面说明>` | 与 `list` 的 `picture=` 相同 |
| `out dir: <目录>; console user: <用户>; gpudiag: <路径>` | 本项的输出目录、控制台用户与 `gpudiag.ps1` |
| `state: nodes <n>, av1 node <n>, enc node <n>; H.264 <on\|off>, HEVC <on\|off> (<类键读数>)[; hmftprobe list: …]` | 前提的读数 |
| `stale task <名字> unregistered` | 上一次运行被中断时留下的计划任务（含盖板与窗口清单的计划任务），已注销 |
| `clip: CLIP <片源> … shown=<n> coded=<n> …` | 片源项：清单里该片源的一行，`shown`、`coded` 作本项的期望值 |
| `cover: "<pwsh>" -NoProfile -File "<paint-screen.ps1>" -Screen primary -Color 202020 -Seconds <n> -ReadyFile "<文件>"` | 盖板计划任务的动作 |
| `COVER-SHOWN <项> <HH:mm:ss> after <n> s: shown …` | 盖板已在屏上（盖板脚本写的 `shown` 一行），随后才启动程序 |
| `WMP-FIRSTRUN <项> skipped: …` | `wmp-play-h264`：没带 `-WmpFirstRun`，不写注册表（手工运行时的缺省；`apps` 切片带这个开关） |
| `WMP-FIRSTRUN <项> preset: <值> <原值> -> 1; …` | `wmp-play-h264`：跳过向导的值与写之前的原值（`absent` 或 `<类型> <值>`）；写不进时写 `not written (<原因>)` |
| `winlist: "<pwsh>" -NoProfile -File "<vid-apps.ps1>" winlist wmplayer,setup_wm -Seconds <n> -OutFile "<文件>"`、`WINLIST-STARTED after <n> s` | `wmp-play-h264`：窗口清单的计划任务与它开始列窗口；开不起来时 `winlist: <原因>`，该项照常运行，`WMP-UI` 判不就绪 |
| `exe: "<程序>" <参数>` | 计划任务的动作：直接启动的程序与完整参数 |
| `CASE-STARTED <项> <HH:mm:ss>` | 计划任务进入运行；电脑侧脚本以它为截图时刻的起点 |
| `PAGE-WAITING-KEY <项> <HH:mm:ss>` | 页面写出 `VIDAPP INFO waiting for a key press`（已挂上按键监听） |
| `KEY-SENT <项> <HH:mm:ss> Space via CDP (…): id 3 <应答>, id 4 <应答>, id 5 <应答>` | 运行器在页面目标上发了 `Emulation.setFocusEmulationEnabled` 与空格键的按下、抬起；应答为 `ok`、`error <消息>` 或 `no reply` |
| `KEY-NOT-SENT <项> <HH:mm:ss> <原因>` | 页面在等按键而空格键没有发出（CDP 没有连上页面目标、发送失败或给了 `-NoCdp`） |
| `cdp: <浏览器> page target <地址> after <n> s` | 连上页面目标 |
| `result line taken from the CDP console messages` | `chrome_debug.log` 里没有结果行，从 CDP 的控制台消息取到 |
| `no VIDAPP RESULT line after <n> s`、`the program exited before the result line (<n> s)` | 没有取到结果行 |
| `COVER-REMOVED <项> <HH:mm:ss>` | 程序的进程都结束之后撤去盖板 |
| `WMP-FIRSTRUN <项> restored: <值> -> <原值或 absent>; …` | `wmp-play-h264`：按原值恢复（反序）；有一项恢复不了时写 `restore-failed: …` |
| `WMP-UI <项> ready\|not-ready: <读数>` | `wmp-play-h264`：按窗口清单判播放器的界面（[testing.md](testing.md)"一项的过程与输出"） |
| `gpu process pid(s): …; umd: <n> file(s) of this program, <n> line(s), caps summary <seen\|not seen>` | 用户态驱动日志的读数 |
| `jobs: <段> <字段> +<n>, …` | 每段的计数增量 |
| `page: <结果行>` | 页面结果行 |
| `cdp: <n> message(s), <n> player(s), <n> player error(s), decoder name(s) <名字\|not available (<原因>)>, platform decoder <true\|false\|na>` | CDP 的媒体事实 |
| `cdp sysinfo: decode [<profile> max <宽>x<高>; …]; encode [<profile> max <宽>x<高>@<分子>/<分母>; …]` | 浏览器报的视频能力；取不到时写原因 |
| `declog: <n> line(s), <n> distinct, from decoder and encoder sources in chrome_debug.log[; first <n> shown]`、`declog: <次数>x <级别>:<源文件>:<行号>] <消息>` | 浏览器项：`chrome_debug.log` 里解码与编码相关源文件写的行，去重、`ERROR` 在前、最多 20 条（[testing.md](testing.md)"一项的过程与输出"第 7 步），只记录 |
| `cdpmsg: <n> media log message(s), <n> distinct, from Media.playerMessagesLogged[; first <n> shown]`、`cdpmsg: <次数>x <级别>: <消息>` | 浏览器项：CDP 收到的媒体日志文字，`error`、`warning`、提到解码器的在前，最多 12 条、每条至多 600 个字符；平台解码器没被选中时有 `Cannot select <解码器> for video decoding. status=…`，只记录 |
| `cievent: <n> image load refusal(s) (CodeIntegrity 3033) of <n> file(s) by <程序> since the case started; <n> by other programs`、`cievent: <次数>x <文件名> (RequestedPolicy=<n> ValidatedPolicy=<n> Status=0x<状态>) <路径>` | 代码完整性日志里本项开始以来本程序被拒绝装载的映像；读不到日志时写 `cievent: CodeIntegrity/Operational not read: <原因>`，只记录 |
| `d3d12 off: C:\rock5t\rk_d3d12_off.txt present\|absent; rk_d3d12_off.txt next to the driver in <n> of <n> rk3588gpu.inf_* driver store dir(s)[: <目录>]` | D3D12 的两处关闭文件在不在，只记录 |
| `PROGRAM-MISSING <项> <程序> <路径>` | 这一项的程序没有装在开发板上：之后只有末行，结果 `skip` |
| `APP <项> RESULT pass\|fail\|info\|skip <原因>` | 末行 |

原因的写法：

- 通过：`frames=<n> (want >= <门槛>), <计数段> +<n> (want >= <n>), fault deltas 0`（片源项写 `frames=<n> (want <shown>), video_jobs_av1 jobs +<n> (want <coded>), fault deltas 0`），播放类另加 `; decoder <名字>` 或 `; decoder name: not available (<原因>)`，`nosb` 一项另加 `; umd: caps summary reports H.264, EndFrame decoder seen`。`wmp-play-h264` 末尾另加 `; ui ready: <读数>` 或 `; ui not ready: <读数>`；界面不就绪时即使计数达标也记 `info`，读数前写 `(pass needs >= 270 and a ready player window)`。
- 失败：第一项不符的读数与期望，再加计数与页面结果行；播放类同样在末尾加解码器名。解码器名是软件解码器时写 `decoder <名字> is a software decoder (want D3D11VideoDecoder or VDAVideoDecoder)`。
- WebRTC 编码的 `hw` 项（两个 `-nosb`）页面结果行的 `encimpl=` 是 OpenH264 时判 `fail`，原因写 `encimpl=<值> is the software encoder (want the hardware MFT)`，再加计数与页面结果行。
- 只记录：计数增量（有 `pass` 门槛的项另写 `(pass needs >= <n>)`）、故障类增量与页面结果行；清单里带已知限制的项（`edge-rtc-h264`、`chrome-rtc-h264`，见 [README.md](README.md#已知限制)）末尾另加 `; known limitation: signature policy: …`。
- 片源项的失败另有两种写法：`frames=<n> (want <shown> = the clip's shown frames)` 与 `video_jobs_av1 jobs +<n> (want <coded> = the clip's coded frames, one job each)`。
- 盖板没有显示出来：`cover not shown: <原因>; the program was not started (…)`，判 `fail`，不启动程序。
- 程序没有装在开发板上：`<程序> is not installed (<路径> not found)`，记 `skip`，不读前提、不开盖板、不启动任何东西（`<程序>` 是清单的 `edge`、`chrome` 或 `wmp`）。
- 前提不满足：`prerequisite not met: <缺的各项>`，不启动程序。片源项缺清单里的一行时写 `clip frame counts: no CLIP line for <片源> …`，缺盖板脚本时写 `paint-screen.ps1 not found …`。
- 没有控制台用户：`no console user (Win32_ComputerSystem.UserName empty): …`。

输出目录 `<OutDir>\<项>-<HHmmss>\` 的文件：

| 文件 | 内容 |
|---|---|
| `state-0.txt`、`state-1.txt` | 启动之前与结束之后的 `gpudiag state` |
| `hmftprobe-list.txt` | `hmftprobe list` 的输出（只有前提含 H.264 硬件编码 MFT 的两项） |
| `chrome_debug.log`、`result.txt` | 浏览器日志的副本与取到的结果行 |
| `umd-browser.txt`、`d3d10umd-<pid>.log` | 本项浏览器进程的用户态驱动日志段与命中的日志文件 |
| `cdp-media.jsonl` | 页面目标上收到的 CDP 消息，每行一条 JSON（命令的应答与事件） |
| `cdp-sysinfo.json` | `SystemInfo.getInfo` 的应答原文（取到时才有） |
| `cover-ready.txt` | 盖板脚本写的 `shown …` 一行 |
| `wmp-windows.txt` | `wmp-play-h264` 的窗口清单：`WINLIST START`、每个窗口出现或改名时一行 `WIN <秒> hwnd=<句柄> pid=<n> proc=<进程名> class=<类名> size=<宽>x<高> title=<标题>`、不再可见时 `GONE <秒> hwnd=<句柄>`、末行 `WINLIST DONE samples=<n> (<为什么结束>)` |
| `verdict.txt` | 末行 |

### `vid-av1web.py` 的用法

生成 `edge-av1web-*` 四项的片源、核对、写清单并打包（电脑上，`rk3588gpu-win` 目录下）：

```
python -I tools/board/vid-av1web.py [--force] [--ffmpeg <ffmpeg.exe>] [--out <目录>] [--zip <文件>] [--work <目录>]
```

| 参数 | 缺省 | 说明 |
|---|---|---|
| `--ffmpeg` | `..\ext-src\ffmpeg-win64\ffmpeg-master-latest-win64-gpl\bin\ffmpeg.exe` | 要带 libaom-av1 与 libdav1d；`ffprobe` 取同一目录 |
| `--out` | `mesa/tests/out/vidapps/av1web/` | 四段 `.mp4` 与清单 `av1web-manifest.txt` |
| `--zip` | `mesa/tests/out/vidapps/av1web.zip` | 开发板切片 `VID-REG-AV1:edge-av1web` 的 `stage` 一步上传它（`Upload` 相对 `mesa\tests\out`） |
| `--work` | `tmp/vid-av1web/` | 颗粒表 `av1web-grain.tbl` |
| `--force` | 不给 | 重新编码四段；不给时已有的片源只核对 |

- 次序：片源不在（或给了 `--force`）时编码（每段一行 `encode <文件>: <参数>`）→ 逐段核对码流头（`trace_headers`）、`ffprobe -count_frames` 与 libdav1d 解出的全部帧，打印清单的 `CLIP` 与 `P0` 两行 → 写清单 → 打包，每个文件一行 `ZIP <文件> <字节数> bytes sha256=<值>`。
- zip 里有四段片源、清单、`vid-apps.ps1`、`vid-play.html`、`vid-common.js` 与 `paint-screen.ps1`，取打包那一刻的工作树；后四个文件改过之后要再运行一次。
- 末行 `AV1WEB PASS 4 clip(s), zip <路径> <字节数> bytes`，退出码 0；有不符时先列 `PROBLEM <文件>: <哪一项与读数>`，末行 `AV1WEB FAIL <n> problem(s)`，退出码 1，不打包。核对的项与口径见 [design.md](design.md)"AV1 网页片源"。
- 生成四段约 2 分钟，只核对与打包约 1 分钟（主要是 libdav1d 解码）。

### `r-vid-apps.sh` 的用法

在电脑的 `rk3588gpu-win` 目录下运行：

```
bash tools/board/r-vid-apps.sh decode <证据目录>
bash tools/board/r-vid-apps.sh encode <证据目录>
bash tools/board/r-vid-apps.sh <项> [<项>…] <证据目录>
bash tools/board/r-vid-apps.sh -h
```

- 参数的最后一个是证据目录，前面是组名或项名，可混用。不带参数或只有一个参数时打印用法，退出码 2；`-h` 打印用法，退出码 0，不访问开发板。
- 三组：

  | 组 | 项 | 时长 |
  |---|---|---|
  | `firstframe` | `edge-play-h264`、`chrome-play-h264`；`CASE-STARTED` 之后每 0.25 秒拍一张 Linkr 截图，共 24 张 `linkr-<项>-ff-<序号>.jpg`，核实浏览器新窗口的第一帧是不是深色 | 约 2 分钟 |
  | `decode` | `edge-play-h264`、`chrome-play-h264`、`edge-play-h264-nosb`、`chrome-play-hevc`、`edge-play-hevc`、`chrome-play-av1`、`edge-mse-vp9`、`chrome-mse-vp9`、`edge-mse-av1`、`chrome-mse-av1` | 约 11 分钟 |
  | `encode` | `edge-rtc-h264`、`chrome-rtc-h264`、`chrome-rtc-vp9`、`chrome-rtc-av1`、`chrome-rtc-hevc`、`edge-rec-h264`、`edge-rec-screen` | 约 6 分钟 |

- 每项都给运行器 `-NoCover`（为 Linkr 截图），窗口直接出现在屏上；不需要截图时用开发板切片 `VID-TEST-APPS:apps`（盖板下，不预约）。
- `wmp-play-h264` 不在任何组里，只能按项名单独运行：播放器的窗口框架与媒体库视图没有查清，按不符合画面规则处理；第一次启动的向导由运行器跳过。浏览器新窗口的第一帧是否深色由 `firstframe` 核实，核实之前 `decode`、`encode` 两组同样按不符合画面规则处理（[testing.md](testing.md)"应用验证"的开发板步骤）。
- 复制：把 `mesa/tests/vidapps/` 的四张页面与 `vid-common.js`、`tools/board/vid-apps.ps1`（都按脚本所在的工作树取）与三份短片复制到开发板的 `C:\rock5t\tmp\vidapps\`。短片放在环境变量 `CLIPS=<目录>` 指定的目录（脚本的缺省目录是它自己工作树里的临时目录，不随仓库发布）；缺的短片只记一行，相应的项由运行器记 `info`。
- 每项：后台 `ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 run <项> -NoCover"`（ssh 超时 600 秒），输出存 `<证据目录>\app-<项>.txt`；出现 `CASE-STARTED` 后 +12 秒与 +20 秒用 Linkr 各拍一张 `linkr-<项>-12.jpg`、`linkr-<项>-20.jpg`。`edge-rec-screen` 等运行器打印 `PAGE-WAITING-KEY`（最多 30 秒，没等到时照样按并记一行）：运行器随即经 CDP 发空格键，本脚本再用 Linkr 按一次作后备（页面只认第一次，在按键事件里开始录屏），按键之后 +4 秒与 +12 秒各拍一张。ssh 结束后按 `out dir:` 一行取回该项的输出目录，再等 3 秒进入下一项。
- 一项没有 `APP` 末行而开发板也连不上时，打印 `STOP: board not answering after <项>` 并以退出码 3 结束，不继续下一项。
- 结束时打印 `=== results`、每项的 `APP … RESULT` 行，末行 `R-VID-APPS DONE pass=<n> fail=<n> info=<n> skip=<n>`。时刻记在 `<证据目录>\a\r-vid-apps-times.txt`，各项的末行另存 `<证据目录>\a\results.txt`。
- 不改开发板设置：开关与驱动由运行者事先设好。
