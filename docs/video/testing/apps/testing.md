# 回归与应用验证的测试

本文件写回归一步与应用验证的电脑自测、开发板运行步骤与判读，应用验证的清单与判据，以及验证记录。用法、参数与输出行见 [reference.md](reference.md)，取证的分层见 [design.md](design.md)。

## 电脑自测

电脑上没有本驱动，只核纯函数与计划。

1. 回归脚本纯函数核对（由内部工具单测覆盖，不上板）：

   用 AST 从 `tools/board/vid-regress.ps1` 取出十五个纯函数，另核整个脚本无解析错误。输入有开发板实测的原文行：vdecprobe 九组的 110 行 `TEST` 与 `RESULT pass=110 fail=0 exit=0`，vencprobe `-h265e` 的 21 行 `TEST` 与 `RESULT pass=17 fail=4 exit=1`，vencprobe `-reject -h264e` 在会话 0 无法创建 Media Foundation H.264 解码器时记 `SKIP` 的 `-decode`、`-drift` 两行（计划另核 `-d3d11mf` 只在会话 1 的 `dec-d3d9` 一项里），`gpudiag state` 运行九组前后的四行计数（`video_jobs` 的 `done` 增加 339、`video_jobs_av1` 增加 97），内核日志的两行 `E` 与一行 `W`，没有 `E` 行的一段内核日志（种类列表为空），一轮视频回归期间内核日志轮转时的偏移与长度（`offset 53751144`、当前文件 `3300497` 字节：先读 `.1` 的尾段再读新文件）；`VideoIep`、`VideoJpege` 没有打开时回归一步的 `state` 读数（`video_jobs_inflight` 没有 `iep2` 与 `vepu121-<k>` 两项，解析出两者都没有节点）、`dec-d3d11` 的两行自适应去隔行 `SKIP`、`enc-kmt -reject` 的 `reject-u6-` 两行 `SKIP`（这时按计划的例外正则通过；IEP2 或 VEPU121 有节点时同样的行判失败，`-decode` 一类照旧放过，`dec-kmt`、`dec-arch` 与两种 `-rc all` 没有这两个例外），以及会话 1 计划任务取 `RunLevel Highest`、`LogonType Interactive`、动作是 `cmd.exe` 加 `Get-Session1CmdArgs` 的参数（输出路径取开发板实测没有写出的那一份）；另有设想的坏输入：没有 `RESULT` 行、`pass=0 fail=0`、`RESULT` 拼在别的输出后面、计数行 `not reported`、两核调度多出的 `video_jobs_vdec1` 行、计数增加了 `timeout` 或变小、注册表值不存在与取 0、2、`0xFFFFFFFF`、`REG_SZ`、`video_jobs_inflight` 带全部单元（`vdpu121`、`rkjpegd`、`vepu121-0`～`3`、`rga3-0`、`rga3-1`、`iep2`）或只带一个 VEPU121 核、`-d3d9vp` 与 `-dxvahd` 两项自适应去隔行的 `SKIP` 行、名字只是以 `vp_deint_adaptive` 开头的项。

   开发板缺前提的一类按开发板实测的 `dec-d3d9` 输出核对：`mf_mpeg2`、`d9_mf_mpeg2` 两行 `SKIP`（`ActivateObject of the MPEG-2 decoder MFT failed (…) (hr=0xc004f011)`）加同一次的两行自适应去隔行 `SKIP` 与 `RESULT pass=60 fail=0 exit=0`，按计划判通过，每项一行读数（项名、`hr=0xc004f011`、`SL_E_LICENSE_FILE_NOT_INSTALLED` 与探针的原因），说明写 `SKIP allowed, prerequisite missing on the board: …`；同样两行换成 `hr=0x80004005` 时判失败、说明点名两项、没有读数，只换一项时只有那一项判失败。设想的输入另核：返回值写成大写时同样放过；返回值不在原因末尾的括号里（枚举不到解码器的写法）、别的项（`mf_main`）带同一返回值、名字只是以 `mf_mpeg2` 开头的项都判失败；不严格时没有读数行；只有 `dec-d3d9` 带这个例外，IEP2 有节点时照旧带，`dec-d3d11` 的同样两行判失败；计划行的方括号写出 `/^(mf_mpeg2|d9_mf_mpeg2)$/ with hr=0xc004f011`。

   另取写种类文件的 `Write-LineFile`，在 `-WorkDir` 下写文件核对：没有 `E` 行的内核日志得到的空种类列表与 `$null` 都写出 0 字节的文件、不抛异常；单个字符串写出一行；两行 `E` 的种类写出两行，与种类列表逐行相同；`vid-regress.ps1` 全文没有 `[string[]]$(` 的写法（子表达式把空数组展开成 `$null`，写文件时报 `Value cannot be null`）。另取从偏移读内核日志的 `Read-LogFrom`：开发板实测的三行内核日志中间夹一个 CRLF、一个空行与一个单独的 CR，末尾是半行，读出的行与原先的 `-split` 加管道去空行的写法逐行相同，`End` 停在最后一个换行之后；从偏移读与停在半行处各核一次。通过时退出码 0，末行 `all <n> checks passed`（现有 282 条）。

   可选三步另取四个纯函数（`Get-HmftListVerdict`、`Get-HmftencVerdict`、`Compare-ProbeOutput`、`Compare-JobsDelta`）核对：
   - `hmftprobe list -activate` 的开发板实测全文（测试 MFT 注册在适配器软件键下的一次）：期望名取测试 MFT 的 `gpu-win HMFT Test Encoder` 时通过；取两个上游友好名时失败并写缺哪个名字；把 `MFTEnumEx flags=0x44` 之后的 `activate` 行改成 `hr=0x80040154`、厂商号改成 `VEN_1414`、删去 `MFTEnum2 flags=0x44` 各行、截去 `RESULT:` 行、同名列两次、没有 `activate` 行时都失败；按两个上游 MFT 注册后应有的输出构造的一份通过。
   - `hmftenc`（开发板实测）：`PASS` 且退出码 0 通过；`PASS` 而退出码 1、没有结论行、别的 `FAIL` 判失败；`d3d12 encoder codec hevc supported=0` 与 `0xC00D6D76` 判失败（编码能力的回退）。开发板实测的输入有：设 `RK_D3D12=1` 重新运行后的 `d3d12 encoder codec h264|hevc supported=0 hr=0x80004002` 加结论行（判失败，说明引两行原文）；没有设开关时的 `hmftenc: FAIL (D3D12CreateDevice failed … (hr=0x887A0004))`（判失败，说明写 `OpenAdapter12: REFUSE`）。Sink Writer 两组：`-manager d3d11` 一项选中的不是本项目的编码器、末行是 `-expect-ours` 的 `FAIL` 时判失败；`-manager d3d12` 一项（`InfoWhy` 不为空）末行 `PASS` 而 `encoder="-"`（2026-12-24 开发板实测的两行，前面加上 `SINKWRITER transform=0 … module=mfh264enc.dll name="-"`）、末行是 `-expect-ours` 式的 `FAIL`、`supported=0`、没有结论行，都记 `INFO`，说明依次是原因、全部 `SINKWRITER` 行与照常判出的说明。
   - 对照：vdecprobe 九组的 110 行 `TEST` 加三行 CRC 与 MD5 原文（一行带 `luid=`）与它自己相同；一行 `TEST … PASS` 改成 `FAIL` 时失败并写出该名字；只差 `luid=` 时相同；`Av1Done 59->61` 换成开发板实测的 `156->158` 或 `100->102` 而 `delta` 不变时相同，`delta`、`md5 mismatch` 变了时失败；改了 CRC、少了一行 `TEST` 时失败；计数用开发板实测的增量与它自己相同，`done` 差 1 时失败。另一份开发板实测是两次回归同名输出的四对行：`pcm-1920x1080-key` 的 `fence 1 in 16 ms` 对 `in 0 ms`、`vp9-conf-size-66x66-0` 的两个地址、`av1-1-b8-23-film_grain-50-1` 的 `md5 (hidden)` 与两个地址、`after-arm64-vdec.txt` 的 `fence 1 in 0 ms` 对 `in 15 ms`，都判相同；把值改成 `crc 0x00000000`、把用例名改成 `pcm-1920x1088-key` 时判不同，说明里的 `first new-only` 写出本次那一行的原文。
   - 计划：不请求时只比不带可选步的计划多三行 `skipped: not requested`；全部请求时 `d3d12` 两项（环境 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`、五个 `-expect-*`）、八项 `hmftenc`（环境 `RK_D3D12=1`，`hmftprobe list` 一项没有环境；只有 `-sinkwriter -manager d3d12` 两项带 `InfoOnly`、不带 `-expect-ours`，计划行末尾写 `[INFO only]`；`-manager d3d11` 两项带 `-expect-ours`）、`baseline` 一项，日志文件名不重复，登记名（`Get-PlanItemName`）整份计划不重复，Sink Writer 四项的日志名是 `mft-arm64-sinkwriter-<d3d11|d3d12>-<codec>.txt`、登记名带 `-manager <m>`；没有 AV1 与编码节点时 `-expect-av1`、`-expect-h264e`、`-expect-hevce` 为 `off`、`hmftenc` 八项跳过；程序找不到时跳过并写工具名。

2. 计划：

   ```
   pwsh -NoProfile -File tools\board\vid-regress.ps1 -DryRun -Package tools
   ```

   打印十步的计划与可选三步各一行 `[skipped: not requested]`（电脑上找不到探针，程序名写成 `<vdecprobe not found>` 一类），末行 `RESULT: DRYRUN (nothing was run, nothing was written)`，退出码 0，不建目录。同一命令加 `-D3d12Video -Hmft -Baseline C:\x` 时计划写出 `d3d12` 两项、`mft` 七项（电脑上找不到程序，写 `skipped: program not found: …`）与 `baseline` 一项 `compare outputs and counter deltas with C:\x`，同样不建目录。

3. 应用验证运行器的清单与纯函数核对：

   ```
   pwsh -NoProfile -File tools\board\vid-apps.ps1 list
   ```

   内部工具单测另用 AST 从 `tools/board/vid-apps.ps1` 取出三十六个纯函数，核对整个脚本无解析错误。输入有开发板实测的原文：浏览器直接打开 H.264 短片前后的 `gpudiag state` 计数行（`done` 增加 300）、Edge 关闭 GPU 沙箱时浏览器进程的用户态驱动日志（段头、`video: caps summary`、`video: EndFrame decoder`）与同期 `dwm.exe` 的段头、`chrome_debug.log` 的控制台行、`hmftprobe list -activate` 的输出、应用清单里的三个程序路径、会话 0 经 `127.0.0.1:9222` 取回的 Edge 与 Chrome 的 `/json/version` 与 `/json/list`；另有设想的输入：结果行拼在控制台行里、两行取后一行、缺键、`frames=na`、页面写 `error=`、计数行 `not reported`、两核调度多出的解码行、故障类增量、`caps summary` 只在 `not-reported=` 里写 H.264；CDP 的 `Media` 事件（解码器名为 `D3D11VideoDecoder`、为带引号的 `FFmpegVideoDecoder`、没有这个属性）、控制台消息里的结果行、`SystemInfo.getInfo` 的应答（能力表、空表、错误应答、没有 `gpu`）。判定另核：软件解码器名判失败；取不到名字时结论不变，原因写出理由；WebRTC 项不看解码器名。单测还把录屏一项的参数串交给本机的 `node` 打印它收到的参数，核对页面地址带 `&` 与 `?` 时作为一个参数传到程序（计划任务直接启动程序，不经 `cmd.exe`）；核对没有一项带 `--use-fake-ui-for-media-stream`；`wmp-play-h264` 的门槛 270，开发板实测的 `+300` 记 `pass`、`+269` 记 `info`；等按键一行在开发板实测的控制台行行形与 CDP 消息里都认得出。程序没有装在开发板上时记 `skip`，原因写程序名与安装位置（开发板实测：SD 卡上的专业版没有装 Chrome）；`run` 里写 `cdp-media.jsonl` 的赋值在没有 CDP 连接、连上但没有消息时得到空的 `string[]`，不是 `$null`（开发板实测：缺 Chrome 时 `WriteAllLines` 拿到 `$null` 抛异常）。运行器代替人按键的三条 CDP 命令逐字核 JSON（`Emulation.setFocusEmulationEnabled`、`Input.dispatchKeyEvent` 的 `keyDown` 与 `keyUp`，没有 `Runtime` 一类命令），应答按 `id` 读成 `ok`、`error <消息>` 或 `no reply`，事件、数字与别的 `id` 不算。Media Player 一项另核：跳过向导的三个值（两个视图的策略值与控制台用户的一个值，没有 SID 时只有前两个）；窗口清单的行形取本机实测（`winlist explorer` 写出的 `WIN` 行），`WMPlayerApp` 主窗口出现而没有对话框时判就绪，`#32770` 对话框或 `setup_wm` 的窗口判向导，没有 `WINLIST START`、没有主窗口、别的进程与别的类名都不就绪，标题改变时保留第一次出现的时刻；判定在计数达标而界面不就绪时记 `info`，原因末尾写窗口清单的读数。通过时退出码 0，末行 `all <n> checks passed`。盖板项与片源项另核：清单里只有 `edge-av1web-*` 带盖板与片源、页面带 `loop=0`；缺省（`Use-VidAppCover`）每一项都在盖板下，浏览器项的画面说明以盖板一句开头、仍以 `; no flashing` 结尾，参数多出两个后台开关与窗口位置，Media Player 一项的参数不变，前提多一条盖板脚本，调用两次不重复；带 `-NoCover` 的项参数没有这几个开关；盖板脚本的参数（主屏、`202020`、`-ReadyFile`）；片源清单取电脑实测的 `CLIP` 原文（720p 8 位一段 `shown=300 coded=310`），缺行、`coded=0`、缺 `shown=` 与同名的 `P0` 行都取不到帧数；判定在作业数等于 310、页面帧数等于 300 时通过，作业 300（隐藏帧没有解码）、311、帧数 299、AV1 段超时增量 1、解码器名为 `Dav1dVideoDecoder` 时失败。`list` 每项一行 `CASE …`（缺省写盖板下的画面说明，带 `-NoCover` 写清单原样），末行 `VIDAPPS LIST 23 case(s)`，不访问开发板、不建目录。

4. 电脑侧脚本与测试页：

   ```
   bash -n tools/board/r-vid-apps.sh
   bash tools/board/r-vid-apps.sh -h
   node mesa\tests\vidapps\vid-selftest.js
   ```

   `bash -n` 无输出、退出码 0；`-h` 打印用法（两组的项、画面一句、截图时刻、末行格式），退出码 0，不访问开发板；不带参数时打印用法，退出码 2。Node 自测的末行 `VIDAPP SELFTEST PASS (<n> checks)`。

## 回归一步的开发板步骤

前提：驱动包带 `vid-regress.ps1`、ARM64 的 `vdecprobe.exe` 与 `vencprobe.exe`、`probe-x64\` 与 `probe-x86\` 下的 `vdecprobe.exe`；缺省状态下运行（`Parameters` 下 `VideoEnable`、`VideoAv1`、`VideoEnc` 与适配器类键的 `VideoDecodeH264`、`VideoDecodeHevc` 均已按驱动缺省与测试板装包时补写的值启用，`HwSch` 为 0）；控制台用户已登录，并且是管理员组的成员（会话 1 的计划任务以 `RunLevel Highest` 运行，要写只给管理员的日志目录）。`VideoIep`、`VideoJpege` 按驱动缺省也已启用，开不开都可以：没有打开时自适应去隔行四项与 `reject-u6-` 各项按计划的例外记 `SKIP`，打开时它们不许 `SKIP`。系统有没有 MPEG-2 解码许可都可以：没有时 `dec-d3d9` 的 `mf_mpeg2`、`d9_mf_mpeg2` 记 `SKIP`（`hr=0xc004f011`），登记行之后各有一行 `[SKIP]` 读数，不判失败。回归一步的可见画面只有一种：会话 1 的三次调用（`dec-d3d9` 与 `dec-arch` 的两项）各在控制台用户的桌面上出现一个控制台窗口（深色背景、浅色标题栏，没有文字），探针结束时消失；每次出现与消失各一次，相隔数秒以上，符合防闪烁规则，不必预约。

1. 计划：`ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1 -DryRun"`。正常：计划列出 `state`、`dec-kmt`、`dec-d3d11`、`dec-d3d9`、`dec-arch`（四项）、`enc-kmt`（三项）、`jobs`、`klog`、`fault`（三项）、`after`（两项），可选的 `d3d12`、`mft`、`baseline` 各一行 `[skipped: not requested]`，末行 `RESULT: DRYRUN (nothing was run, nothing was written)`。
2. 回归：`ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\vid-regress.ps1"`。正常：
   - 末行 `RESULT: PASS (0 failed step(s))`，退出码 0，全程不超过 10 分钟；汇总表写每项的耗时。
   - 通过数不低于此前的读数：`dec-d3d11` 与 `dec-d3d9` 两项合计、去掉 `-dxvahd` 一组的项之后不低于 110；`dec-arch` 的两个 `-d3d11caps -d3d11dec` 各 40；`enc-kmt` 的 `-reject -h264e` 部分 41、`-h265e` 部分 22、两种 `-rc all` 各 5。少于这些数时逐项列出少了哪几项（`TEST` 名）。
   - `jobs`：各段 `fail`、`timeout`、`reset`、`fault` 的增量为 0，`video_jobs`、`video_jobs_av1`、`video_jobs_enc` 的 `done` 都增加。`klog` 没有新的 `E` 行种类。`fault` 与 `after` 通过。
     带 `-D3d12Video` 时这两条按 `-vaux` 放宽：`d3d12` 一步的错误帧一段按设计造出失败作业（`vdec: job … failed (fail)` 与 `(timeout)` 两种 `E` 行，`fail` 增 16～18），脚本在带 `-vaux` 的那一步跑过之后把 `video_jobs` 段（H.264，节点 1）的 `fail`、`timeout` 只记读数（`reset`、`fault` 仍要 0，其余各段照旧判），`klog` 一步只放过这一种 `E` 行种类。见 [`VID-TEST-APPS:regress-d3d12`](#`VID-TEST-APPS:regress-d3d12`) 与 `tools/board/vid-regress.ps1` 文件头 `jobs`、`klog` 两条。
3. 推期望的核对：
   1. 删去适配器类键的 `VideoDecodeH264`（不必重启 GPU 设备），再运行第 2 步的命令。正常：`state` 的说明写 `VideoDecodeH264=absent -> off`，`dec-d3d11`、`dec-d3d9`、`dec-arch` 各项的命令行带 `-expect-h264 off` 并通过，SKIP 只列在说明里。恢复原值。
   2. 设 `Parameters` 下 `VideoEnc` = 0 并重启 GPU 设备，再运行。正常：`enc-kmt` 三项与 `fault` 的 vencprobe 一项记 `INFO`（`no encoding node`），其余通过。恢复原值并重启 GPU 设备。
4. D3D12 视频（前提：D3D12 视频各部分已进包并在开发板上通过；包根有 `d3d12probe.exe`，`probe-x64\` 有它的 x64 版）：第 2 步的命令加 `-D3d12Video`。正常：`d3d12 arm64 s0 d3d12probe -vcaps -vdec` 与 `d3d12 x64 s0 d3d12probe-x64 -vcaps -vdec` 两行 `PASS`，命令行的五个 `-expect-*` 与 `state` 一步的读数相符；其余各步与第 2 步相同。
5. 硬件编码 MFT（前提：驱动包带两个 MFT 的注册与 `hmftprobe.exe`、`hmftenc.exe`，`probe-x64\` 有 `hmftenc.exe`）：第 2 步的命令加 `-Hmft`。正常：`mft arm64 s0 hmftprobe list -activate` 一行 `PASS`，说明写 `MFTEnum2 flags=0x44: all under <LUID>`；`hmftenc` 六行 `PASS`（`-enum` 四行与 `-sinkwriter -manager d3d11` 两行），`-sinkwriter -manager d3d12` 两行记 `INFO`，说明里的 `SINKWRITER transform=0` 写出选中的系统或商店软件编码器（开发板上是 `mfh264enc.dll`、`mfH265Enc.dll`，见 [reference.md](reference.md) 的"硬件编码 MFT 的判定"）。`VideoEnc` 或对应编码的专利开关（`VideoEncodeH264`、`VideoEncodeHevc`）读作关时，这八项按项记 `SKIP` 并写是哪个开关；读作开时 `supported=0` 与 `0xC00D6D76` 判失败（能力回退，不记 `INFO`；d3d12 的两项除外）。
6. 与上一次对照：运行第 2 步，记下日志目录 `<上一次>`；换包后再运行，命令加 `-Baseline <上一次>`。正常：`baseline <文件名>` 各行 `PASS`，`baseline jobs` 一行 `PASS`；两次开关不同时，只在一边运行的项记 `INFO`。

## 判读

| 现象 | 先查 |
|---|---|
| `RESULT: STOPPED (video is not running: …)` | 括号里的原因：`not reported` 说明驱动没有回答 `0xE08`；`nodes` 小于 2 说明 `VideoEnable` 没有生效或视频上电链没有完成（内核日志的 `vdec: nodes` 一行） |
| 会话 1 的项记 `INFO` 且说明写 `no console user` | 控制台用户是否登录（`Win32_ComputerSystem.UserName`） |
| 会话 1 的项 `no RESULT line`，第一行是 `Access is denied.` | 日志目录与程序是否在 `C:\rock5t\` 下、控制台用户能否读写 |
| 会话 1 的项 `FAIL` 且说明写 `session 1 run produced no output`（有控制台用户而这一项没有运行） | 说明里的计划任务结果码与 `run level`：`0x800710E0` 说明用户没有登录或拒绝；`0x00000001` 说明 `cmd` 写不进输出文件，日志目录只给管理员，查 `run level` 是否为 `Highest`、控制台用户是不是管理员组的成员；注册失败的原文 |
| 某项 `SKIP not allowed` | 该项名字对应的开关或节点：`state` 一步的说明（两个开关、AV1、编码与 IEP2 的节点序、有节点的 VEPU121 核数）；计划行方括号里的例外正则。`mf_mpeg2`、`d9_mf_mpeg2` 看探针原因末尾的返回值：只有 `hr=0xc004f011`（没有 MPEG-2 解码许可）按缺前提放过；`d9_mf_mpeg2` 另放过原因是 `MFT_MESSAGE_SET_D3D_MANAGER` 被拒、末尾 `hr=0x80004002`（E_NOINTERFACE：系统先找到的商店 MPEG-2 扩展只用 D3D11，不接 Direct3D 9 设备管理器）。别的返回值说明许可在而解码器建不起来或拒绝设备管理器 |
| 登记行之后有 `[SKIP] … hr=0xc004f011 SL_E_LICENSE_FILE_NOT_INSTALLED` | 不是失败：开发板的系统没有 MPEG-2 解码许可，两项 MPEG-2 没有测到。要测时在有许可的系统上运行 |
| 登记行之后有 `[SKIP] d9_mf_mpeg2 … hr=0x80004002 E_NOINTERFACE` | 不是失败：系统的 MPEG-2 解码器不接 Direct3D 9 设备管理器，`d9_mf_mpeg2` 没有测到；`mf_mpeg2`（D3D11）照常测 |
| 某组通过数比上一次少 | 少的 `TEST` 名；该组所属模块最近的改动 |
| `jobs` 写某段 `timeout +n` 或 `fail +n` | 哪一项之后增加（各项的输出里探针自己读的 `0xE08` 计数）；内核日志里该段的 `failed`、`timed out` 行 |
| `jobs` 写 `went down` | 回归期间 GPU 设备是否重启过（内核日志的启动行） |
| `klog` 写 `new: …` | 新种类的原文在内核日志里出现的时刻与前后的作业行 |
| `klog` 记 `INFO`（`truncated or rotated twice`） | `<日志>.1` 是否还在：日志在期间截断或轮转了两次，`state` 之后写下的前一段已不在任何文件里，需要时重新运行一次 |
| 末行之前一项 `[FAIL] aborted` | 说明里的异常原文与位置：脚本遇到意外异常后不再运行其余各项，直接汇总 |
| 某项 `hung: killed after <n> s` | 该探针的输出最后一行；内核日志里同一时刻的作业超时与复位行 |
| `mft … list -activate` 写 `not listed by MFTEnumEx flags=0x44` | 驱动包是否带 MFT 的注册；适配器软件键下的 `MediaFoundation\Transforms` 是否写入；`0x4` 一组里有没有这个名字（有而 `0x44` 没有，说明被排序与过滤去掉） |
| `mft … list -activate` 写 `activate hr=0x…` | 该 MFT 的 DLL 是否在注册的路径、ARM64 与 x64 两份实体是否都在 |
| `hmftenc` 某项 `FAIL` | 说明里的失败行；同一输出里的 `ACTIVATE`、`step <名>: FAIL hr=` 与 `ENCODE` 行。`supported=0` 时是本驱动没有向 D3D12 报这种编码，能力回退判失败；先核对应编码的专利开关与 `Parameters\VideoEnc` 是否读作开 |
| `baseline <文件名>` 写 `first new-only: …` | 说明里那一行与基线同一用例名的行：值（`crc`、`md5`、`expected` 之后的项）或用例名不同，或行数不同；整行里的耗时与地址不参与比较 |
| `baseline <文件名>` 写 `TEST <名> base PASS, new FAIL` | 该项在新包上的输出原文；该项所属模块在两包之间的改动 |
| `baseline jobs` 写 `done deltas differ` | 两次回归的开关与可选步是否相同（`d3d12`、`mft` 两步的作业也算在增量里） |

## 应用验证

应用验证在会话 1 启动浏览器或 Windows Media Player，放本项目生成的测试内容，以内核的作业计数增量为主证据判断硬件是否解码或编码。运行器是 `tools/board/vid-apps.ps1`：`list` 打印清单，`run <项>` 运行一项，末行 `APP <项> RESULT pass|fail|info <原因>`。

### 前提与运行

- 页面（`mesa/tests/vidapps/` 下的五个文件）、三份短片（`pattern-720p-h264.mp4`、`pattern-720p-hevc.mp4`、`pattern-720p-av1.mp4`）、MSE 用的两份 WebM（`pattern-720p-vp9.webm`、`pattern-720p-av1.webm`）与 `vid-apps.ps1` 放在开发板的 `C:\rock5t\tmp\vidapps\`。
- 以管理员在会话 0 运行（例如经 ssh）：`pwsh -NoProfile -File C:\rock5t\tmp\vidapps\vid-apps.ps1 run <项>`。控制台用户必须已登录；没有时记 `info` 并写原因。
- `gpudiag.ps1` 缺省取 `C:\rock5t\drivers\rk3588gpu\<现装驱动版本>\gpudiag.ps1`，`hmftprobe.exe` 在同一目录；可用 `-Gpudiag` 指定。
- 运行器不改开关；只有 `wmp-play-h264` 一项临时写跳过第一次启动向导的注册表值，结束时恢复（见"一项的过程与输出"）。前提按运行状态读：两个专利开关读适配器类键，AV1 与编码有没有节点读 `gpudiag state` 的 `video_jobs_inflight` 行，H.264 硬件编码 MFT 读 `hmftprobe list` 在 `MFTEnum2 flags=0x44` 一组里有没有 `Microsoft AVC DX12 Encoder HMFT`。前提不满足时不启动程序，记 `info` 并写缺什么。这一项的程序没有装在开发板上（清单里的安装位置没有程序文件，例如 SD 卡上的专业版没有装 Chrome）时更早停下：不读前提、不开盖板、不起计划任务，打印 `PROGRAM-MISSING <项> <程序> <路径>`，记 `skip`，原因 `<程序> is not installed (<路径> not found)`；`apps` 与 `apps-h264ltr` 两片里 Chrome 各项与 Media Player 一项对它判 `SKIP`（Edge 随系统安装，照常判）。

### 清单

每张测试页都只有一种图样：静止的灰度渐变上一个 32×32 的浅色方块平移（[design.md](design.md)"测试内容"与"测试页"两节）；`edge-av1web-*` 四项的片源是缓慢平移的深灰渐变上一个 48×48 的灰色方块（[design.md](design.md)"AV1 网页片源"）。页面背景是深灰 `#202020`，浏览器带 `--force-dark-mode`，直接打开页面，不经新标签页。计划任务直接启动浏览器或播放器，不经 `cmd.exe`。

运行器缺省让每一项都在盖板下运行（[design.md](design.md)"盖板"）：先在主屏开一块静止的深灰（202020）全屏置顶窗口，程序整项在它下面，程序结束后撤去；屏上每项的大面积变化只有盖板脚本（与 `wmp-play-h264` 的窗口清单）的深色控制台窗口出现、盖板出现、盖板与控制台窗口消失，彼此相隔 1 秒以上；运行器在每项结束后停 3 秒再返回，相邻两项相隔不少于 3 秒。这样运行不预约、不需要遮挡 Linkr 画面，开发板切片 `VID-TEST-APPS:apps` 就这样运行。

两处画面还没有在开发板上核实，盖板下不出现在屏上；带 `-NoCover` 运行时（电脑侧脚本 `r-vid-apps.sh` 为 Linkr 截图而运行）按不符合画面规则处理（先遮住显示器与 Linkr 预览窗口，只用采集卡截图判读）：

- 浏览器新窗口的第一帧是否深色。`--force-dark-mode` 只管浏览器自己的界面，页面提交之前客户区画什么没有依据；开发板桌面是浅色壁纸，白底一帧与深色页面之间是整窗口的高对比变化。核实方法见下文"开发板步骤"第 1 步。
- Windows Media Player 一项（`wmp-play-h264`）的窗口：播放器的窗口框架、媒体库视图、放完短片之后停在哪个视图都没有查清。第一次启动的设置向导由运行器写注册表跳过，是否出现由会话 1 的窗口清单判（"一项的过程与输出"）。这一项不在 `r-vid-apps.sh` 的任何组里，只能按项名单独运行。

`edge-av1web-*` 四项在清单里就是盖板项，带 `-NoCover` 也在盖板下运行。

| 项 | 程序与打开的内容 | 画面 | 窗口时长 | 前提 | 期望 |
|---|---|---|---|---|---|
| `edge-play-h264`、`chrome-play-h264` | Edge、Chrome；`vid-play.html?src=pattern-720p-h264.mp4&secs=20&codec=avc1.4D4028` | 深色页面上 640×360 的视频：1280×720 短片，方块每帧右移 8 像素，10 秒循环 | 约 25 秒 | H.264 开关开 | `hw` |
| `edge-play-h264-nosb` | Edge 加 `--disable-gpu-sandbox`；同上 | 同上 | 约 25 秒 | 同上 | `hw`，另核用户态驱动日志 |
| `chrome-play-hevc` | Chrome；`vid-play.html?src=pattern-720p-hevc.mp4&secs=20&codec=hvc1.1.6.L93.90` | 同上 | 约 25 秒 | HEVC 开关开 | `hw` |
| `edge-play-hevc` | Edge；同上 | 同上 | 约 25 秒 | 同上 | `info` |
| `chrome-play-av1` | Chrome；`vid-play.html?src=pattern-720p-av1.mp4&secs=20&codec=av01.0.08M.08` | 同上 | 约 25 秒 | AV1 有节点、短片在 | `hw` |
| `edge-mse-vp9`、`chrome-mse-vp9` | `vid-mse.html?codec=vp9&src=pattern-720p-vp9.webm&secs=10`，另加 `--allow-file-access-from-files` | 640×360 的视频经 MediaSource 放 1280×720 的 VP9 短片一遍（同一图样，方块每帧右移 8 像素，300 帧） | 约 25 秒 | 短片在 | `hw` |
| `edge-mse-av1`、`chrome-mse-av1` | `vid-mse.html?codec=av1&src=pattern-720p-av1.webm&secs=10`，同上另加该开关 | 同上，AV1 短片 | 约 25 秒 | AV1 有节点、短片在 | `hw` |
| `edge-mse-vp9-rec` | Edge；`vid-mse.html?codec=vp9&secs=10` | 左上角 320×180 的画布画 640×360 的图样（方块每帧 4 像素）录 10 秒，再在 640×360 的视频里播放录下的内容 | 约 30 秒 | — | `info` |
| `wmp-play-h264` | `C:\Program Files (x86)\Windows Media Player\wmplayer.exe` 打开 H.264 短片 | 播放器窗口放 H.264 短片一遍（10 秒，同一图样）；窗口框架与媒体库视图未核实，只在盖板下运行（`-NoCover` 时按不符合画面规则处理） | 25 秒 | 有 `wmplayer.exe`、H.264 开关开 | `info`（计数达标且界面就绪时 `pass`） |
| `edge-rtc-h264`、`chrome-rtc-h264` | `vid-rtc.html?codec=h264&secs=20&stats=gum` | 左边 640×360 的画布，右边它的 WebRTC 回环副本 | 约 30 秒 | 编码有节点、MFT 已列出 | `info`（已知限制：签名策略） |
| `edge-rtc-h264-nosb`、`chrome-rtc-h264-nosb` | Edge、Chrome；同上，另加 `--disable-gpu-sandbox --disable-features=D3D12VideoEncodeAccelerator`（编码走 Media Foundation，见下文“已知限制：D3D12 视频编码器”） | 同上 | 约 30 秒 | 同上 | `hw`（编码） |
| `edge-rtc-h264-3p` | Edge；同上，另加 `--allow-third-party-modules`（只撤掉沙箱的"只装载微软签名的映像"），保留缺省特性 | 同上 | 约 30 秒 | 同上 | `info`（对照；已知限制：D3D12 视频编码器） |
| `chrome-rtc-vp9`、`chrome-rtc-av1`、`chrome-rtc-hevc` | `vid-rtc.html?codec=<编码>&secs=20&stats=gum` | 同上 | 约 30 秒 | — | `info` |
| `edge-rtc-h264-d3d12`、`edge-rtc-h264-d3d12-l1t2` | Edge 加 `--disable-gpu-sandbox`；`vid-rtc.html?codec=h264&secs=20&stats=gum`（l1t2 另加 `&scalability=L1T2` 与 `--vmodule=rtp_video_stream_receiver2=2,packet_buffer=2,rtp_frame_reference_finder*=2,h264_sps_pps_tracker=2`） | 同上 | 约 30 秒 | 编码有节点、页面在 | `hw`（编码器是 D3D12VEA；l1t2 另记分辨率稳定之后那一段的帧数，判据仍是整段） |
| `edge-rtc-h264-sw-l1t2` | Edge 加 `--disable-gpu-sandbox --disable-accelerated-video-encode` 与上面同一条 `--vmodule`；页面同上（L1T2） | 同上 | 约 30 秒 | 同上 | `info`（对照：编码走软件 OpenH264，只记读数） |
| `edge-rec-h264` | `vid-rec.html?src=canvas&secs=10` | 640×360 的画布，录 10 秒 | 约 15 秒 | 编码有节点 | `info`（计数达标时 `pass`） |
| `edge-rec-screen` | `vid-rec.html?src=screen&secs=10`，另加 `--auto-select-screen-capture-source` | 同上；录整个屏幕（盖板下录到的是盖板），浏览器显示自己的"正在共享"提示条；页面等一次按键后开始，按键由运行器经 CDP 发 | 约 25 秒 | 编码有节点 | `info` |
| `edge-av1web-720p-8bit`、`edge-av1web-1080p-8bit-grain`、`edge-av1web-720p-10bit-grain`、`edge-av1web-1080p-10bit` | Edge，另加 `--disable-backgrounding-occluded-windows --disable-background-media-suspend --window-position=0,0 --window-size=1280,800`；`vid-play.html?src=av1web-<片源>.mp4&secs=30&loop=0` | 主屏整项盖着静止的深灰（202020）全屏窗口，浏览器在它下面；盖板下的页面把片源放一遍（缓慢平移的深灰渐变上一个 48×48 灰色方块，10 秒） | 盖板约 30～50 秒 | AV1 有节点；片源、`av1web-manifest.txt` 里该片源的 `CLIP` 行、`paint-screen.ps1` 都在 | `hw`（片源项） |

- 开发板没有商店应用（[platform.md](platform.md)"开发板上的应用"）：清单不含"电影和电视"与媒体播放器；Edge 的 HEVC 经 MFT 要商店的 HEVC 视频扩展，`edge-play-hevc` 只记读数。
- MSE 期望 `hw` 的四项放电脑上编好的 WebM 短片：页面自己录的内容帧数取决于开发板上软件编码器的速度（驱动包 30.0.1207.653 上 216～295 帧，`chrome-mse-vp9` 216、`chrome-mse-av1` 217 低于门槛 225）。门槛不变。按分辨率给解码器排序与 MSE 无关：`DecoderSelector` 只对不支持配置变化的流排序，MSE 的流支持配置变化（Chromium `media/filters/decoder_selector.cc` 的 `FilterAndSortAvailableDecoders`，本机 `ext-src/chromium-media-select/`），以前加的 `--disable-features=ResolutionBasedDecoderPriority` 已去掉。`edge-mse-vp9-rec` 保留录制的做法只记读数，它的 `cdpmsg:` 行写出平台解码器没被选中的原因。
- 已知限制：签名策略（[README.md](README.md#已知限制)）。沙箱里的 GPU 进程在降权时打开"只装载微软签名的映像"，测试签名的 `rk3588gpu_hmft_h264.dll` 与 `rk3588gpu_umd12.dll` 被拒（代码完整性事件 3033，`D12-LAYR-WGPU:sigpolicy` 读到过 `msedge.exe` 的记录），带沙箱的 `edge-rtc-h264`、`chrome-rtc-h264` 编码为 OpenH264，只记录，原因末尾写 `known limitation: signature policy …`。关 GPU 沙箱的 `edge-rtc-h264-nosb`、`chrome-rtc-h264-nosb` 按 `hw` 判，证明本驱动的 MFT 在浏览器里可用；`edge-rtc-h264-3p` 只撤掉签名策略，只记读数。
- 已知限制：D3D12 视频编码器（[README.md](README.md#已知限制)）。能建 D3D12 设备时 Edge 158 先选浏览器自己的 D3D12 H.264 编码器，它要求驱动报长期参考帧（本驱动报 0），初始化失败后 WebRTC 退回 OpenH264、不再试 Media Foundation；开发板实测关沙箱与 `-3p` 两次都是这样（`declog:` 有 `D3D12VideoEncoder doesn't support long term reference for H264`，`cievent:` 0 条）。关沙箱的两项因此另带 `--disable-features=D3D12VideoEncodeAccelerator`，门槛不变；`-3p` 保留缺省特性，原因末尾写 `known limitation: D3D12 video encoder …`。
- `codec=` 只给页面查 `MediaCapabilities`，结果写进 `powerefficient=`，不参与判定。三串按三份短片的 `avcC`、`hvcC`、`av1C` 取：H.264 Main、Level 4.0；HEVC Main、Level 3.1、约束字节 `0x90`；AV1 Main、8 位、`seq_level_idx` 8。
- 浏览器的共同参数：独立的用户数据目录 `C:\rock5t\tmp\vidapps\prof-<项>-<时刻>`、`--no-first-run --no-default-browser-check --force-dark-mode --autoplay-policy=no-user-gesture-required --enable-logging --v=1 --log-file=<用户数据目录>\chrome_debug.log`；WebRTC 与录制另加 `--auto-accept-camera-and-microphone-capture`（跳过摄像头与麦克风的授权提示，不作用于屏幕采集），录屏以外另加 `--use-fake-device-for-media-stream`（假摄像头与麦克风）；录屏不给假设备，`getDisplayMedia` 取真实屏幕。各开关的依据见 [platform.md](platform.md)"命令行开关"。

### 判据

计数段：H.264、HEVC、VP9 看解码段（`video_jobs_enc`、`video_jobs_av1` 以外各段的 `done` 合计，两核调度多出的解码行一并算），AV1 看 `video_jobs_av1`，编码看 `video_jobs_enc`。故障类字段是各段的 `fail`、`timeout`、`reset`、`fault`；`reject` 不算。

| 期望 | 判定 |
|---|---|
| `hw`，播放与 MSE | 页面结果行在、`error=na`；`frames` 不低于门槛（播放 20 秒 450 帧，MSE 播放 10 秒 225 帧）；计数增量不低于 `frames` 的 0.9 倍（向上取整）；故障类增量为 0。全部相符为 `pass`，第一项不符为 `fail` 并写读数与期望 |
| `hw`，WebRTC | 同上，帧数取 `framesencoded`，门槛 300（20 秒的一半帧率），计数取编码段；另要页面结果行的 `encimpl=` 不是 OpenH264（软件编码器）。只计硬件编码段：`chrome_debug.log` 里有 `FALLBACK_SOFTWARE`（带宽受限、分辨率来回变时 Chromium 逐段换软件编码，这些帧不经本驱动）的那一遍不按 0.9 倍判，硬件编过的段至少一帧、故障类增量为 0 即算数，回落按段数写进原因末尾（`software fallback in <段数> segment(s) (graded, not counted: …)`），不混进比例；没有回落时照旧 |
| `hw`，片源项（`edge-av1web-*`） | 页面结果行在、`error=na`；`frames` 等于清单 `CLIP` 行的 `shown`（显示帧，300）；`video_jobs_av1` 的 `done` 增量等于清单的 `coded`（要解码的帧，一帧一个作业，现为 310）；故障类增量为 0；解码器名的规则同下。期望值的出处是片源的码流头（[design.md](design.md)"AV1 网页片源"），不估门槛；页面只放一遍，多一个、少一个作业都判 `fail` |
| `edge-play-h264-nosb` 另加 | 浏览器进程的用户态驱动日志里有 `video: caps summary` 且 `reported=[…]` 含 `H.264`，并有 `video: EndFrame decoder` 一行。日志默认只写关键行，H.264 建解码器时不写 `video: CreateVideoDecoder`；`EndFrame decoder` 开发板实测只有 `frame=1` 一行 |
| `info` | 记计数增量、故障类增量与页面结果行。`wmp-play-h264` 解码计数不低于 270（播放器只放一遍 10 秒、每秒 30 帧的短片，最多 300 个解码作业，取 0.9 倍；开发板实测浏览器直接打开同一短片放一遍为 300）、`edge-rec-h264` 编码计数不低于 135 且故障类增量为 0 时记 `pass` |
| 前提不满足 | `info`，原因写 `prerequisite not met:` 与缺的各项 |

- 用户态驱动日志按段头 `=== d3d10umd … log, pid <n>, process <路径>` 的路径只取本项浏览器的段落，且段落开始的 tick 不早于本项开始：同一时段 `dwm.exe` 也写日志，不能混进来。只有 `nosb` 一项核日志：启用 GPU 沙箱时浏览器的日志只有视频处理一类行，没有 `caps summary` 与 `EndFrame`（开发板实测）。
- `chrome_debug.log` 里没有解码器名（开发板实测：`kVideoDecoderName`、`D3D11VideoDecoder`、`VDAVideoDecoder`、`FFmpegVideoDecoder` 都没有），解码器名只从 CDP 取（[design.md](design.md)"取证的分层"）。
- 播放类（`play`、`mse`）的 `hw` 项取得解码器名时：名字里有软件解码器（`FFmpegVideoDecoder`、`VpxVideoDecoder`、`Dav1dVideoDecoder`、`AomVideoDecoder`、`Dav2dVideoDecoder`）判 `fail` 并写名字；`D3D11VideoDecoder`、`VDAVideoDecoder` 与其它名字不改结论，名字写在原因末尾。取不到名字时原因末尾写 `decoder name: not available (<原因>)`，结论不变。`info` 项同样在原因末尾记解码器名。WebRTC 与录制两类不看解码器名。

#### L1T2 一步：判据仍是整段，另记分辨率稳定之后那一段

`edge-rtc-h264-d3d12-l1t2` 的解码帧数判据**没有变**：整段的 `framesdecoded` 不低于 `ceil(0.9 × framesencoded)`。帧都发到了、接收端却丢了一批，正是这一项要判的缺陷；按分辨率稳定之后那一段来判，会把这个缺陷放过。

- 开发板上的三批读数（`declog:` 与 `chrome_debug.log` 的逐秒统计）：丢帧集中在编码器重建的爬坡期——编码器每换一次分辨率就重建一次（`keyenc=3` 对应三次建编码器，每次约 40～46 帧、约 1.5 秒），接收端在这几段里成段丢帧（`framesrecv + framesdropped ≈ framessent`、`pktlost=0`、`nack=0`、`pli=0`），分辨率稳定在 1280×720 之后不再丢，`pixerr` 一直 0.9～1.5。这一段的分布是读数，不是放宽判据的理由。
- 页面（`vid-rtc.html`）每秒取一次 `getStats`，结束时算出稳定段：从最后一个读数往回，与前一个读数分辨率相同的样本连成一串，最后一个样本仍在的这一串（不少于 3 次读数）就是稳定段；结果行多写 `steadysecs`、`steadyw`、`steadyh`、`steadyenc`、`steadydec`、`steadyrecv`、`steadydropped`（纯函数 `vid-common.js` 的 `vidSteadyStats`，`node mesa/tests/vidapps/vid-selftest.js` 逐条核）。原因行末尾另写 `; steady window (resolution unchanged for <秒> s, <宽>x<高>): decoded=<n> of <m> encoded, dropped=<k> (reading only)`，判据不看它。
- 同一片另有对照步 `edge-rtc-h264-sw-l1t2`：同一页面、同样 L1T2，Edge 加 `--disable-accelerated-video-encode` 用软件编码（OpenH264），只记读数。它用来分「Chromium 在 L1T2 加分辨率爬坡时本来就丢」还是「我们的码流让它丢」。
- **判据换不换等对照步的读数**：对照步的 `framesdropped` 比例与这一项一比，若同样在两成左右（Chromium 自己就丢），下一轮把这一项改成只计分辨率稳定之后那一段（`steadydec` 不低于 `ceil(0.9 × steadyenc)`），并在这一节写明依据；若对照步基本不丢，判据维持整段，按下面的 refmark 与丢帧原因继续定因。
- 这一步另开 D3D12 用户态驱动的详细开关（运行期间写 `C:\rock5t\tmp\rk_d3d12_verbose.txt`，结束时删），把每帧的 `h264 refmark` 行写进日志：`umd12-refmark:` 一行写总行数与 `nonref=1`、`nonref=0`、`other` 三个计数，其后是前 40 行原文（`fn`、`poc`、`sessfn`、`maxlt`、`ltmask` 都在里面）；`umd12-session:` 写按原因码 `SESSION` 拒绝的片数与原文（有这一行说明应用请求了本会话没有建立过的长期参考，没有这一行而接收端仍丢帧则说明请求自洽）。`--vmodule` 带出来的接收端丢帧原因按四类源合并成直方图：`declog-reasons:` 一行写总行数、合并后的项数与每个源的行数，其后每项一行 `<次数>x <源文件>: <首次出现的那一句原文>`（`packet_buffer`、`rtp_frame_reference_finder*`、`h264_sps_pps_tracker`、`rtp_video_stream_receiver2`）。这三段都只记录。

### 一项的过程与输出

1. 程序不在开发板上时打印 `PROGRAM-MISSING …` 后直接记 `skip`（见上文），以下各步都不做。读前提，结束残留的 `msedge`、`chrome`、`wmplayer`、`setup_wm` 进程，第一次 `gpudiag state`。片源项另读清单里该片源的 `CLIP` 行，打印 `clip: <原文>`。打印 `d3d12 off: …` 一行：D3D12 的两处关闭文件（`C:\rock5t\rk_d3d12_off.txt` 与驱动库目录 `rk3588gpu.inf_*` 下的 `rk_d3d12_off.txt`）在不在，只记录。
2. 开盖板（带 `-NoCover` 时只有 `edge-av1web-*` 开）：另一个一次性交互计划任务运行 `paint-screen.ps1`（打印 `cover: <命令行>`），等它写出"已在屏上"的文件，打印 `COVER-SHOWN <项> <HH:mm:ss> after <n> s: shown …`；30 秒内等不到时撤去盖板任务、不启动程序，末行 `fail`，原因 `cover not shown: …`（[design.md](design.md)"盖板"）。
3. `wmp-play-h264` 另做两件事：
   - 跳过第一次启动的向导（只在带 `-WmpFirstRun` 时写；`apps` 切片的 `wmp-play-h264` 一步带这个开关；不带时只打印 `WMP-FIRSTRUN <项> skipped: …`，向导挡住时这一项按窗口清单记 `info`）：先读后写，把机器策略 `HKLM\SOFTWARE\Policies\Microsoft\WindowsMediaPlayer` 的 `GroupPrivacyAcceptance`（64 位与 32 位两个视图）与控制台用户 `HKU\<SID>\Software\Microsoft\MediaPlayer\Preferences` 的 `AcceptedPrivacyStatement` 写成 `REG_DWORD 1`，打印 `WMP-FIRSTRUN <项> preset: <值> <原值> -> 1; …`。值名按 [platform.md](platform.md)"开发板上的应用"，本机没有原文。
   - 窗口清单：第三个一次性交互计划任务在会话 1 运行本脚本的 `winlist wmplayer,setup_wm`（打印 `winlist: <命令行>`），每 0.5 秒列一次这两个进程的可见顶层窗口，写类名、标题、尺寸与出现、消失的秒数；等它写出 `WINLIST START`（最多 20 秒），打印 `WINLIST-STARTED after <n> s`。它的 pwsh 控制台窗口在盖板下面。
4. 注册一次性交互计划任务，在启动它之前打印 `PROGRAM-LAUNCH <项> <HH:mm:ss.fff>`，启动；任务进入运行后打印 `CASE-STARTED <项> <HH:mm:ss>`。`PROGRAM-LAUNCH` 比 `CASE-STARTED` 早：后者要等计划任务进入运行，开发板实测晚到约 6 秒，主机侧据此拍第一帧的截图那时已经是短片的第 178 帧。开始前先注销上一次运行被中断时留下的 `rock5t-vidapps-*` 任务，每个写一行 `stale task <名字> unregistered`。
5. 每秒读一次 `chrome_debug.log`（与 CDP 收到的控制台消息）：页面写出 `VIDAPP INFO waiting for a key press` 时打印一次 `PAGE-WAITING-KEY <项> <HH:mm:ss>`，随即在页面目标上发三条 CDP 命令（`Emulation.setFocusEmulationEnabled`，`Input.dispatchKeyEvent` 的空格键按下与抬起），收 1.5 秒应答，打印 `KEY-SENT <项> <HH:mm:ss> … id 3 ok, id 4 ok, id 5 ok`；页面目标还没有连上时下一秒再试，到结束都没连上时打印 `KEY-NOT-SENT <项> … (<原因>)`。找到最后一行 `VIDAPP RESULT` 后再等 2 秒；最多等运行秒数加 40 秒。`wmp-play-h264` 到 25 秒结束。
6. 结束计划任务与进程，注销任务；窗口清单见到播放器结束后写 `WINLIST DONE`，运行器最多等 5 秒再结束它的任务；再等 1 秒撤盖板，打印 `COVER-REMOVED <项> <HH:mm:ss>`；`wmp-play-h264` 按原值恢复注册表（写之前没有的值删去、本次新建的空键删去），打印 `WMP-FIRSTRUN <项> restored: …`（有一项失败时 `restore-failed: …`），并按窗口清单打印 `WMP-UI <项> ready|not-ready: <读数>`；等 2 秒后第二次 `gpudiag state`。
7. 取用户态驱动日志段；浏览器项另从 `chrome_debug.log` 取解码与编码相关源文件写的行（源文件路径含 `video_decoder`、`decoder_selector`、`decoder_stream`、`generic_decoder`、`video_encoder`、`media\gpu\`、`d3d` 或 `media\base\status.h`，控制台行不取），按消息去重，`ERROR` 在前，最多 20 条，打印 `declog: <n> line(s), <n> distinct, …` 与每条 `declog: <次数>x <级别>:<源文件>:<行号>] <消息>`；再从 CDP 的 `Media.playerMessagesLogged` 取媒体日志文字，`error`、`warning`、提到解码器的（含 `Cannot select <解码器> for video decoding. status=…`）在前，最多 12 条、每条至多 600 个字符，打印 `cdpmsg: …`。所有项另读代码完整性日志（`Microsoft-Windows-CodeIntegrity/Operational`）本项开始以来的事件 3033，按本程序被拒绝装载的文件合并，打印 `cievent: <n> image load refusal(s) …` 与每条 `cievent: <次数>x <文件名> (RequestedPolicy=… ValidatedPolicy=… Status=0x…) <路径>`。这几行只记录。判定，停 3 秒，打印末行。

`WMP-UI` 的判法：窗口清单里 `wmplayer` 的主窗口（类是 `WMPlayerApp` 或 `WMP Skin Host`，同类名多块时按面积取最大的一块）出现、没有 `wmplayer` 的对话框（`#32770`）也没有 `setup_wm` 的窗口时为 `ready`，否则 `not-ready` 并写原因（向导的候选、没有主窗口、没有窗口清单）。`WMP Skin Host` 是开发板实测的主窗口类名（`20261213-0259` 那一批的 `wmp-windows.txt`：`wmplayer` 的四块窗口都是这个类，最大一块 676x621，另三块 660x458 与两块控制条）；`WMPlayerApp` 是 WMP 12 那一代的写法 [推断]。界面不就绪时 `wmp-play-h264` 即使计数达标也只记 `info`。运行器在中途被结束（例如 ssh 超时）时注册表来不及恢复，留下的值只关掉 Media Player 的首次使用对话框。

输出目录 `C:\rock5t\tmp\vidapps\out\<项>-<HHmmss>\`：`state-0.txt`、`state-1.txt`、`chrome_debug.log`、`result.txt`（结果行）、`umd-browser.txt`（本项浏览器的日志段）、命中的 `d3d10umd-<pid>.log`、`hmftprobe-list.txt`（WebRTC H.264 两项）、`cover-ready.txt`（盖板脚本写的 `shown …` 一行）、`wmp-windows.txt`（`wmp-play-h264` 的窗口清单）、`verdict.txt`（末行）。片源项的输出目录在 `-AppsDir` 下（开发板切片里是 `C:\rock5t\tmp\vidapps-av1web\out\`）。

### 开发板步骤

前提：驱动包已装；缺省状态下运行（`Parameters` 下 `VideoEnable`、`VideoAv1`、`VideoEnc` 与适配器类键的 `VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264` 均已按驱动缺省与测试板装包时补写的值启用，`HwSch` 为 0；编码一组另需带 `-WithHmft` 的驱动包以注册硬件编码 MFT）；控制台用户已登录。三份短片已由 `vdecvecgen -mp4` 在电脑上写好（[design.md](design.md)"三份短片"）。

`edge-av1web-*` 四项不在下面各组里，由 AV1 解码寄存器库的开发板切片 `VID-REG-AV1:edge-av1web` 运行，不预约：片源与文件由 `tools/board/vid-av1web.py` 在电脑上生成并打包，切片自己上传，步骤与判定见 [AV1 的测试](../../decode-regs/av1/testing.md)"浏览器播放（Edge）"。

本节各步用电脑侧脚本 `r-vid-apps.sh` 为 Linkr 截图而运行，它给运行器 `-NoCover`，窗口直接出现在屏上。不需要截图时由开发板切片 `VID-TEST-APPS:apps` 运行同样的各项（盖板下，不预约，见"开发板判据"）。测试页本身符合防闪烁规则，但浏览器新窗口的第一帧是否深色还没有核实。第 1 步核实之前，后面各步按不符合画面规则处理：先遮住显示器与 Linkr 预览窗口，只用采集卡截图判读。第 1 步核实为深色之后，解码、编码两组才直接运行。`wmp-play-h264` 一直按不符合规则处理，直到播放器的窗口框架与媒体库视图查清。

1. 第一帧核实（先遮住显示器与 Linkr 预览窗口，只用采集卡截图判读）：`bash tools/board/r-vid-apps.sh firstframe <证据目录>`，约 2 分钟。只运行 `edge-play-h264` 与 `chrome-play-h264` 各一次，运行器打出 `PROGRAM-LAUNCH` 之后每 0.25 秒拍一张 Linkr 截图，共 24 张（`linkr-<项>-ff-01.jpg`～`-24.jpg`）。等 `PROGRAM-LAUNCH` 而不是 `CASE-STARTED`：后者晚到约 6 秒，拍到的已经是第 178 帧。判据：从桌面（浅色壁纸）变成浏览器窗口的那一帧起，客户区都是深灰（`#202020`）或已有页面内容，没有白色或系统缺省色的客户区；前几张里桌面还在，那是窗口尚未出现的帧。截图是抽样，短于 0.25 秒的一帧可能拍不到。结论写进 [platform.md](platform.md)"开发板上的应用"与 `docs/testing/board/README.md` 的可见画面表：深色时把"未核实"改为开发板实测的结论；看到白底时两组继续按不符合规则处理，另查让第一帧变深色的做法。
2. 解码一组：在电脑的 `rk3588gpu-win` 目录下运行 `bash tools/board/r-vid-apps.sh decode <证据目录>`，约 11 分钟。

   | 项 | 画面与时长 | 正常 |
   |---|---|---|
   | `edge-play-h264`、`chrome-play-h264` | 深色页面上 640×360 的视频（1280×720 短片缩小显示）：静止渐变上一个 32×32 浅色方块每帧右移 8 像素，10 秒循环；窗口约 25 秒 | `APP … RESULT pass`：`frames` 不低于 450，解码计数增量不低于 `frames` 的 0.9 倍，故障类增量 0；原因末尾 `decoder D3D11VideoDecoder` [推断]；两张截图里方块位置不同、背景是渐变 |
   | `edge-play-h264-nosb` | 同上，Edge 带 `--disable-gpu-sandbox` | 同上，另：原因含 `umd: caps summary reports H.264, EndFrame decoder seen` |
   | `chrome-play-hevc` | 同上，HEVC 短片 | 同 `chrome-play-h264` |
   | `edge-play-hevc` | 同上 | `info`：记解码计数与解码器名（Edge 的 HEVC 要商店扩展） |
   | `chrome-play-av1` | 同上，AV1 短片 | 同 `chrome-play-h264`，计数看 `video_jobs_av1` |
   | `edge-mse-vp9`、`chrome-mse-vp9`、`edge-mse-av1`、`chrome-mse-av1` | 640×360 的视频经 MediaSource 放 720p 的 WebM 短片一遍（同一图样，方块每帧右移 8 像素，10 秒）；窗口约 25 秒 | `frames` 不低于 225；VP9 看解码段、AV1 看 `video_jobs_av1`，增量不低于 `frames` 的 0.9 倍；读不到短片（浏览器没带 `--allow-file-access-from-files` 或文件不在）时页面写 `error=load_failed_<文件>` |

3. Windows Media Player（先遮住显示器与 Linkr 预览窗口，只用采集卡截图判读）：`bash tools/board/r-vid-apps.sh wmp-play-h264 <证据目录>`。运行器先写注册表跳过第一次启动的向导（`WMP-FIRSTRUN … preset`），播放器窗口放 H.264 短片一遍，窗口 25 秒，结束后恢复（`WMP-FIRSTRUN … restored`）。正常：`WMP-UI wmp-play-h264 ready`，解码计数增量不低于 270 记 `pass`，否则 `info`；截图里的播放器界面写进 `docs/testing/board/README.md` 的可见画面表，`wmp-windows.txt` 里主窗口与对话框的类名写进 [platform.md](platform.md)"开发板上的应用"。
   开发板实测（`20261213-0259` 那一批，包 30.26.1212.2345）的读数是：`WMP-UI wmp-play-h264 not-ready: no visible WMPlayerApp window …`——
   播放器的四块窗口类名都是 `WMP Skin Host`，主窗口 676x621，判据当时只认 `WMPlayerApp`（上面已按实测改正）；
   `jobs: video_jobs … submit +11, ok +11, done +11`（门槛 270），窗口是白标题栏加黑色主体、没放出画面；Linkr 截图里
   也没有短片图样。改类名之后这一项应报 `ready`，但视频为什么只解了 11 帧还没有查清，以下读数要上板取回才能定：
   `WMP-UI wmp-play-h264 ready|not-ready: …`、`jobs: video_jobs … done +<n>`、`wmp-windows.txt` 的全部 `WIN` 行、
   `PROGRAM-LAUNCH` 之后 6 秒内拍的 Linkr 截图，以及 `umd-browser.txt` 里播放器进程的 `video: caps summary` 行
   （有没有选中硬件解码器）。这三样齐了再判"播放器的窗口框架与媒体库视图画什么"。

4. 编码一组（前提：硬件编码 MFT 已进包并在回归一步的 `mft` 一步通过；浏览器把 D3D11 设备管理器交给 MFT，要等 D3D11 与 D3D12 的共享资源完成）：`bash tools/board/r-vid-apps.sh encode <证据目录>`，约 6 分钟。

   | 项 | 画面与时长 | 正常 |
   |---|---|---|
   | `edge-rtc-h264`、`chrome-rtc-h264` | 左边 640×360 的画布（1280×720 图样缩小显示，方块每帧右移 8 像素），右边它的回环副本，内容相同、略有延迟；窗口约 30 秒 | `info`（已知限制：签名策略）：测试签名的驱动包下 `encimpl=OpenH264`、编码计数增量 0，原因末尾写 `known limitation: signature policy …` |
   | `edge-rtc-h264-nosb`、`chrome-rtc-h264-nosb` | 同上，浏览器关 GPU 沙箱并关掉 D3D12 编码器 | `framesencoded` 不低于 300，编码计数增量不低于它的 0.9 倍；页面结果行的 `encimpl=` 不是 OpenH264，预期含 `MediaFoundationVideoEncodeAccelerator`、`encpe=true`（这两个字段没有暴露时只按计数判）[推断] |
   | `chrome-rtc-vp9`、`chrome-rtc-av1`、`chrome-rtc-hevc` | 同上，编码由浏览器的软件编码器做或协商不到 | `info`：记计数增量与页面结果行的 `decimpl=` |
   | `edge-rec-h264` | 640×360 的画布录 10 秒；窗口约 15 秒 | 编码计数增量不低于 135 记 `pass`，否则 `info` |
   | `edge-rec-screen` | 同上，录整个屏幕 10 秒，浏览器显示自己的"正在共享"提示条；运行器打印 `PAGE-WAITING-KEY` 之后（页面已挂上按键监听，最多等 30 秒）经 CDP 发空格键（`KEY-SENT`），电脑侧脚本再用 Linkr 按一次作后备（页面只认第一次）；窗口约 25 秒；第一次运行时在按键之后的截图里核对没有出现屏幕共享的选择框 | `info`：录制格式、字节数与编码计数增量；`KEY-SENT` 三条应答都是 `ok` |

5. 末行 `R-VID-APPS DONE pass=<n> fail=<n> info=<n> skip=<n>`；每项的输出目录取回到证据目录下。

Edge 播放 H.264 短片的检验由 `edge-play-h264` 一项完成：判据是作业计数、页面帧数与 CDP 的解码器名；`edge://gpu` 的"Video Decode"一行不作证据（[platform.md](platform.md)"解码路径与解码器名"）。

### 应用验证的判读

| 现象 | 先查 |
|---|---|
| 计数不增加而页面 `frames` 正常 | 浏览器选了软件解码：原因末尾的解码器名；`cdp sysinfo:` 一行的解码能力表里有没有该 profile；`edge-play-h264-nosb` 的 `video: caps summary`（`reported=` 与开关读数） |
| 原因写 `decoder name: not available (no CDP connection: …)` | 括号里的端点与错误；`exe:` 一行里有没有 `--remote-debugging-port`；端口是否被别的程序占用 |
| 原因写 `decoder name: not available (no kVideoDecoderName property in <n> CDP message(s), <m> player(s))` | `cdp-media.jsonl` 里 `Media.playerPropertiesChanged` 的属性名；`m` 为 0 时页面目标是否找对（`cdp:` 一行的页面地址） |
| 没有结果行 | `chrome_debug.log` 是否生成（`--log-file` 的目录在 `C:\rock5t\` 下）；`cdp-media.jsonl` 里有没有 `VIDAPP ERROR`；Linkr 截图里页面是否打开 |
| `prerequisite not met: …` | 缺的开关、节点、文件或 MFT；短片是否复制到了开发板（`<证据目录>\a\copy.txt`） |
| `no console user` | 控制台用户是否登录 |
| WebRTC 的 `decimpl=` 写 `FFmpeg (fallback from: ExternalDecoder (D3D11VideoDecoder))` 一类 | 该项的 `declog:` 行：渲染进程的 `rtc_video_decoder_adapter.cc` 写换软件解码的原因（`Unsupported resolution`、`ReinitializeSync failed`、`Failed parsing stream to get resolution`、`Too many decoder instances`、`Pending buffers overflow happens too many times`）；没有这几行而解码计数为 0 时是解码器自己报错（它的媒体日志是 `NullMediaLog`，不进 CDP），要关 GPU 沙箱取用户态驱动日志。Edge 的 `ReinitializeSync failed` 前有 `d3d_video_decoder.cc` 的 `DecoderStatus::202` 一行时是 Edge 自己的缺陷（[platform.md](platform.md)"解码路径与解码器名"），不查驱动 |
| 编码计数不增加 | 回归一步的 `mft` 一步是否通过；页面结果行的 `encimpl=`；该项的 `cievent:` 行有没有 `rk3588gpu_hmft_h264.dll`、`rk3588gpu_umd12.dll`（沙箱的签名策略拒绝装载）；`edge-rtc-h264-3p` 与两个 `-nosb` 项的 `encimpl=` 与编码计数；`declog:` 有 `d3d12_video_encode_h264_delegate.cc` 的行时浏览器选了自己的 D3D12 编码器（`-nosb` 项的 `exe:` 一行里有没有 `--disable-features=D3D12VideoEncodeAccelerator`） |
| MSE 选了软件解码器 | 该项的 `cdpmsg:` 行里 `Cannot select D3D11VideoDecoder …` 的 `status=`（错误码与配置）；没有这一行时平台解码器不在候选里 |
| `STOP: board not answering after <项>` | 该项的 `app-<项>.txt` 最后几行；开发板是否蓝屏或重启（`bash tools/board/reboot-wait.sh now`） |

## 验证记录

回归一步与应用验证的运行器都在开发板上运行过，读数见下表；运行器之前浏览器直接打开 H.264 短片的读数见 [platform.md](platform.md)"开发板上的应用"。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-18 | 30.0.1118.1753（带 MFT） | `vid-regress.ps1 -DryRun` 末行 `RESULT: DRYRUN (nothing was run, nothing was written)`。 |
| 2026-11-18 | 30.0.1118.1753（带 MFT） | 视频开关全开（`-Hmft`）、删去 `VideoDecodeH264`、`VideoEnc` = 0、`-Baseline` 四次运行都在 `precheck` 通过、`state` 记 `INFO` 之后退出：`[FAIL] aborted — Value cannot be null. (Parameter 'contents') at …`（位置是 `vid-regress.ps1` 写 `e-kinds-before.txt` 的一行），`RESULT: FAIL (1 failed step(s))`。`state` 一步的节点与格式开关读数与当时的开关一致。解码、编码各步没有运行。 |
| 2026-11-18 | 电脑（不上板） | 种类列表为空时写空文件（含开发板实测没有 `E` 行的内核日志写出 0 字节的 `e-kinds` 文件）；`vid-regress.ps1 -DryRun` 末行 `RESULT: DRYRUN (nothing was run, nothing was written)`。开发板上的完整运行待核。 |
| 2026-11-18 | 30.0.1118.1901 | 浏览器播放（`vid-play.html` 的 1280×720 H.264 图样短片，会话 1 的 Chrome 普通窗口，关 GPU 沙箱，软件解码、视频处理器出图上叠加平面）：Linkr 截图视频区是完整的渐变，底部没有绿带；页面结果行 `frames=454 dropped=8`。 |
| 2026-12-10 | 30.26.1210.1844 | 切片 `VID-TEST-APPS:apps`（缺省开关，带硬件 MFT 的包）通过：Chrome 的 H.264、HEVC、AV1 普通播放与 VP9、AV1 的 MSE 播放，Edge 的 H.264 普通播放（含关沙箱一项）与 VP9、AV1 的 MSE 播放都是 `RESULT pass`，解码器 `D3D11VideoDecoder`，帧数与作业数达标，页错误增量 0；WebRTC H.264 关沙箱的 Chrome 与 Edge 两项 `framesencoded=552`、编码作业 +557 与 +556。只记录的项：Edge 的 HEVC 播放 `media_error_4`（没有商店的 HEVC 扩展）；带沙箱的 WebRTC H.264 用 OpenH264；Edge 录制两项编码作业 +0；Media Player 一项没有等到可见窗口 |
| 2026-12-11 | 30.26.1211.100 | 切片 `VID-TEST-APPS:regress`：`RESULT: PASS (0 failed step(s))`，18 步 PASS、4 步 INFO、2 步 SKIP；`jobs` 一步 `video_jobs done +1083, video_jobs_av1 done +327, video_jobs_enc done +2956; fail/timeout/reset/fault deltas all 0`，用时 266 秒 |
| 2026-12-12 | 30.26.1212.557 | 切片 `VID-TEST-APPS:regress-d3d12`（判 `d3d12` 两步）通过：ARM64 `RESULT pass=85 fail=0 exit=0 skip=13`，x64 `RESULT pass=31 fail=0 exit=0 skip=1`。同一轮的 `jobs` 一步 FAIL：`video_jobs fail +18 (want 0)`，切片不判这一步；这一包上 D3D12 视频队列的拆除计数也不对（见 [D3D12 视频队列的测试](../../d3d12-video/queue/testing.md)），作业失败的来源未查 |
| 2026-12-12 | 30.26.1212.2101（电脑上回放 21:13 那轮的证据，不连开发板） | 两项都查明，都不是驱动缺陷，判据与登记的期望值过时。`jobs` 一步的 `fail +16` 与 `klog` 一步的两种 `E` 行都来自 `d3d12` 一步的 `-vaux` 错误帧一段：`pid 0x1D0C` 就是那一步的 `d3d12probe.exe`（`D12P-PROC pid=7436`），`vaux_decode_stats` 的坏帧 `first_mb`、`slice_type`、`drop_first`、`start_code` 读数 `Status=3`、`NumMacroblocksAffected=300`，`vaux_resolve` 又重解一遍 `main` 段的五种坏帧——每帧判失败是这条读数成立的前提（[辅助命令的测试](../../d3d12-video/aux-commands/testing.md)的坏帧判读）。12 条坏帧里解出 16 个失败作业与上面几条对得上（坏帧数与失败数不逐条一一对应，两轮 16 与 18 的差值即此）。它们与同一个包上 D3D12 视频队列拆除计数多出的 10 个组无关：那 10 个组是视频处理队列的组（RGA3 与 IEP2 的上下文），一行解码作业也不在上面。`jobs`、`klog` 两步的改法归 `tools/board/vid-regress.ps1` |
| 2026-12-12 | 电脑（用 21:13 那轮 regress-d3d12 的原文回放，不连开发板） | 按上一条的根因改掉 `jobs`、`klog` 两步：`jobs` 一步在带 `-vaux` 的那一步跑过之后把 `video_jobs` 段的 `fail`、`timeout` 只记读数（`reset`、`fault` 与其余各段照旧判 0），`klog` 一步只放过 `vdec: job … failed (fail|timeout)` 这一种 `E` 行种类。用那一轮的两行计数与两种 `E` 行原文回放：`jobs` 由 `video_jobs fail +16 (want 0)` 改为 `video_jobs fail +16 (recorded: -vaux decodes corrupted frames on purpose)` 并 PASS，`klog` 由 2 种新 `E` 行改为 0 种新、2 种放过；同一份原文不带 `-vaux` 重判仍 FAIL，`reset`、`video_jobs_enc` 的 `fail` 与别的 `E` 行种类也仍判 FAIL。 |
| 2026-12-22 | 30.26.1222.1355 | 开发板，Windows 26300.10251（`dxgkrnl.sys`、`D3D12Core.dll` 10.0.26100.10248），直接运行 `vid-regress.ps1` 两次。第一次专利开关为缺省的关闭状态，参数为 `-D3d12Video -Hmft` 与故障注入：`RESULT: FAIL (2 failed step(s))`，未通过的是 `d3d12` 的 ARM64 与 x64 两步（没有视频设备，见 [D3D12 视频接口的验证记录](../../d3d12-video/ddi/testing.md#验证记录)），其余各步通过，故障注入后均恢复。第二次四个专利开关为 1，使用 `-NoFault`，不包含 D3D12 与 MFT 两步：`RESULT: FAIL (1 failed step(s))`，未通过的是 `dec-d3d9` 的 `-d3d11mf -d3d9caps`：`pass=62 fail=0`，但 `mf_mpeg2` 与 `d9_mf_mpeg2` 记 SKIP，而专利开关全部打开时不允许 SKIP。这个系统有 MPEG-2 许可；`mf_mpeg2` 输出了硬件帧，但系统解码器拒绝 `CODECAPI_AVDecVideoAcceleration_MPEG2 = 0`（`0x80070057`），无法获得软件参考；`d9_mf_mpeg2` 是因为系统解码器拒绝 D3D9 设备管理器（`0x80004002`）。以往的系统没有 MPEG-2 许可，这两项在激活时即跳过，因此没有可比较的通过记录。其余各步通过，内核日志没有新的 E 行种类 |

## 开发板判据

本模块的四条开发板判据写成切片 `VID-TEST-APPS:regress`、`VID-TEST-APPS:regress-d3d12`、`VID-TEST-APPS:apps` 与 `VID-TEST-APPS:apps-h264ltr`（同目录 `board-checks.psd1`），
由运行器按切片名选取；判据取自“回归一步的开发板步骤”与“应用验证”的“判据”“开发板步骤”两节，这里只写
切片怎么组织。

两个切片都运行驱动包与测试内容，都要控制台用户已登录。视频开关（`Parameters` 下的 `VideoEnable`、`VideoAv1`、`VideoEnc`，以及适配器类键的专利开关 `VideoDecodeH264`、`VideoDecodeHevc`、`VideoEncodeH264`）均已按驱动缺省与测试板装包时补写的值启用：两个切片都不写开关、不重启 GPU 设备，从缺省状态验证，前提由各自切片的 `Preflight` 读 `gpudiag video units` 与注册表核对（任一项关闭、节点未报或单元不可用时判 `INVALID`）。`apps` 的关沙箱 WebRTC H.264 两项依赖硬件编码 MFT（该 MFT 目前未随基础 INF 缺省注册，由 `tools/build.ps1 -WithHmft` 写入），其 `Preflight` 另核适配器类键下 H.264 编码 MFT 的变换键已注册。驱动包要带 ARM64 的 `vdecprobe.exe`、`vencprobe.exe` 与包根的 `vid-regress.ps1`；`gpudiag.ps1` 本来就在包根。不给 `-D3d12Video`、`-Hmft`、`-Baseline`，这三个可选步不在缺省回归里。两个切片的末步都核对设备状态：GPU 设备（`ACPI\RKCP3005\0`）的问题码为 0、状态为 `OK`（`pnp-check`），设备被移除或停用时该步判 `FAIL`。

### `VID-TEST-APPS:regress`

一步运行包根的回归脚本 `pwsh -NoProfile -File <包>\vid-regress.ps1 -Package <包>`，只用缺省计划，约 10 分钟。判据是
末行 `RESULT: PASS (0 failed step(s))` 与退出码 0（“回归一步的开发板步骤”第 2 步）：各步的探针结论、通过数不低于此前
的读数、作业计数的增量、内核日志没有新的 `E` 行种类，以及 `fault` 与 `after` 的核对都在脚本内判，脚本判 PASS 即全部
成立。会话 1 的三次调用各起一个控制台窗口（深色背景、浅色标题栏、没有文字），每次出现与消失各一次、相隔数秒以上，
符合防闪烁规则，不必预约；画面静止，切片记 `Visible = 'static'`。不需要有人在场。会话 1 的计划任务以 `RunLevel Highest`
运行，控制台用户要是管理员组的成员。切片不写 `VideoIep`、`VideoJpege`，两者保持开发板上的取值：没有打开时 IEP2 与
VEPU121 没有节点，自适应去隔行四项与 `reject-u6-` 各项按计划的例外记 `SKIP`（[reference.md](reference.md)"判定规则"）。
开发板的系统没有 MPEG-2 解码许可时 `mf_mpeg2`、`d9_mf_mpeg2` 记 `SKIP`（`hr=0xc004f011`），脚本放过并各写一行 `[SKIP]`
读数，切片的 `steps` 一条记录这些行。时长预算 `Seconds = 300`，出处写在切片的 `Why`：开发板实测整片 300.3 秒，其中
15 次探针调用约 207 秒（解码 126.2 秒、编码 78.6 秒、故障与收尾 2.3 秒），三次 `gpudiag state` 约 25 秒，内核日志
约 47 秒（开头读整份 66 MB 日志约 23 秒、`klog` 一步固定等 15 秒加读新写的一段 9.3 秒），运行器在脚本之外 20.7 秒。
`klog` 改为等 3 秒、读日志改用 `String.Split` 之后预计少约 30 秒，预算待下一次上板的实测再定。

### `VID-TEST-APPS:regress-d3d12`

同一个回归脚本加 `-D3d12Video`，即“回归一步的开发板步骤”第 4 步：`pwsh -NoProfile -File <包>\vid-regress.ps1 -Package <包> -D3d12Video -NoFault -NoMultiArch`。
判据只取 `d3d12` 一步的两行登记，`[PASS] d3d12 arm64 s0 d3d12probe -vcaps -vdec - …` 与
`[PASS] d3d12 x64 s0 d3d12probe-x64 -vcaps -vdec - …`：脚本按每次调用的 `RESULT pass>0 fail=0 exit=0` 判 PASS，五个
`-expect-*` 由脚本按专利开关与节点推出。汇总行、退出码与 `jobs`、`klog` 两步的登记只记录：`-vaux` 的错误帧一段按设计
造出失败作业（[作业执行与完成](../../engine/jobs/testing.md)的切片用它判完成行），`jobs` 一步要求故障类计数的增量为 0、
`klog` 一步要求没有新的 `E` 行种类，加 `-D3d12Video` 时这两步会判 FAIL；开发板两轮读数已证实（`video_jobs fail +18` 与
`+16`，内核日志新增的两种 `E` 行是 `vdec: job # failed (fail)` 与 `(timeout)`，`pid` 是 `d3d12` 一步的 `d3d12probe.exe`，
`0x1D0C`）。这是两步的判法过时，不是驱动缺陷：错误帧一段要的 `Status` 2 与 3（[辅助命令的测试](../../d3d12-video/aux-commands/testing.md)）
正是作业判失败或超时之后才有，`vaux_decode_stats` 的读数（`first_mb`、`slice_type`、`drop_first`、`start_code` 为 3）也对得上。
按这一点，`tools/board/vid-regress.ps1` 的 `jobs` 一步在带 `-vaux` 的那一步跑过之后把 `video_jobs` 段的 `fail`、`timeout`
只记读数（结果行写“recorded: -vaux decodes corrupted frames on purpose”），`reset`、`fault` 与其余各段照旧判；`klog` 一步
只放过 `vdec: job … failed (fail|timeout)` 这一种 `E` 行种类（结果行写“let through: …”），其余种类照旧算新的。用上面两轮
读数回放这两步：`video_jobs fail +16` 由 FAIL 改为 PASS，两种 `E` 行都不再算新的；不带 `-vaux` 的同一份读数照旧 FAIL。
`-NoFault` 不做故障注入，`-NoMultiArch` 不重复多架构解码，会话 1 只剩 `dec-d3d9`
一次调用、一个控制台窗口，切片记 `Visible = 'static'`。不写开关、不重启 GPU 设备，前提与 `regress` 相同。时长预算
`Seconds = 420` 是估计：`regress` 的 300.3 秒去掉故障一步与四次多架构解码约剩 225 秒，`d3d12` 一步的两次调用估 90～150 秒。

### `VID-TEST-APPS:apps`

应用验证清单 27 项里余下的 22 项（`edge-av1web-*` 五项由 AV1 解码寄存器库的切片 `VID-REG-AV1:edge-av1web` 与
`edge-av1web-nosb` 运行，不在这里），按“应用验证”的“开发板步骤”分三组运行：解码一组十一项、Windows Media Player 一项、
编码一组十项；每项一个步骤，运行器在会话 1 的盖板下启动浏览器或播放器，另停 3 秒再返回。时长预算 `Seconds = 1440`，
出处写在切片的 `Why`：运行器还没有在开发板上运行过，按每项约 65 秒估计（页面或短片 20～30 秒、开盖板 3～6 秒、两次
`gpudiag state` 各约 8 秒、CDP 能力表至多 10 秒、固定等待 6 秒），第一次上板之后按实测改写。

- 上板前在电脑上把测试内容打成一个包。四个测试页（`vid-play.html`、`vid-mse.html`、`vid-rec.html`、`vid-rtc.html`）与
  `vid-common.js` 在 `mesa/tests/vidapps/`，运行器在 `tools/board/vid-apps.ps1`，盖板脚本在 `tools/board/paint-screen.ps1`；
  三份短片（`pattern-720p-h264.mp4`、`pattern-720p-hevc.mp4`、`pattern-720p-av1.mp4`）由 `vdecvecgen -mp4` 写到
  `mesa/tests/out/vidapps/`（命令见 [design.md](design.md)"三份短片"）；MSE 用的两份 WebM 由下面的两条 FFmpeg 命令从其中
  两份生成（`ext-src` 的 FFmpeg：VP9 由 H.264 短片转码、AV1 只换封装；电脑实测各 1280×720、30 帧每秒、300 帧，
  VP9 Profile 0、AV1 Main，VP9 转码约 1 秒）。在 `rk3588gpu-win` 仓库根目录运行：

  ```
  $src = 'mesa/tests/vidapps'
  $clips = 'mesa/tests/out/vidapps'
  $out = 'mesa/tests/out/vidapps'
  $ff = '../ext-src/ffmpeg-win64/ffmpeg-master-latest-win64-gpl/bin/ffmpeg.exe'
  & $ff -hide_banner -loglevel error -y -i "$clips/pattern-720p-h264.mp4" -an -c:v libvpx-vp9 -pix_fmt yuv420p -b:v 2M -deadline good -cpu-used 4 -row-mt 1 -g 60 "$clips/pattern-720p-vp9.webm"
  & $ff -hide_banner -loglevel error -y -i "$clips/pattern-720p-av1.mp4" -an -c:v copy "$clips/pattern-720p-av1.webm"
  $files = @(
    "$src/vid-play.html", "$src/vid-mse.html", "$src/vid-rec.html", "$src/vid-rtc.html",
    "$src/vid-common.js", 'tools/board/vid-apps.ps1', 'tools/board/paint-screen.ps1',
    "$clips/pattern-720p-h264.mp4", "$clips/pattern-720p-hevc.mp4", "$clips/pattern-720p-av1.mp4",
    "$clips/pattern-720p-vp9.webm", "$clips/pattern-720p-av1.webm"
  )
  New-Item -ItemType Directory -Force $out | Out-Null
  $manifest = foreach ($f in $files) {
    "$([IO.Path]::GetFileName($f)) $((Get-Item -LiteralPath $f).Length) sha256=$((Get-FileHash -LiteralPath $f -Algorithm SHA256).Hash.ToLower())"
  }
  Set-Content -LiteralPath "$out/manifest.txt" -Value $manifest -Encoding ascii
  Compress-Archive -Path @($files + "$out/manifest.txt") -DestinationPath "$out/vidapps.zip" -Force
  ```

  压缩包共十三个文件（十二个文件加包根的 `manifest.txt`，清单每行写文件名、字节数与 SHA-256），写到
  `mesa/tests/out/vidapps/vidapps.zip`：`Upload` 相对 `mesa/tests/out`，包不在这里时整片不运行、判 `INVALID <前缀>.upload`，原文写出生成命令
  （见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)的上传件说明）。切片第一步把它展开到
  `C:\rock5t\tmp\vidapps\`，正常判定是末行 `STAGE DONE 13 file(s) in C:\rock5t\tmp\vidapps` 一行；每个文件的
  `STAGED <文件> <字节数> sha256=<值>` 与清单原文只记录（步骤写法照 [AV1 的测试](../../decode-regs/av1/testing.md)"步骤与判定"）。
- 判据按“判据”表：期望 `hw` 的播放、MSE 与关 GPU 沙箱的 WebRTC H.264 两项，页面结果行的 `frames` 达标、计数增量不低于它的 0.9 倍、
  故障类增量为 0（WebRTC 另要 `encimpl=` 不是 OpenH264），末行 `APP <项> RESULT pass`；带 GPU 沙箱的 WebRTC H.264 两项是已知限制
  （[README.md](README.md#已知限制)），判据只核对 `RESULT info`；期望 `info` 的项（Edge 的 HEVC、其它 WebRTC 编码、`edge-rtc-h264-3p`、`wmp-play-h264`、
  `edge-rec-h264`、`edge-rec-screen`）记读数，`wmp-play-h264` 计数达标且界面就绪时 `pass`、`edge-rec-h264` 计数达标时
  `pass`，其余 `info`。
- **不需要有人在场**。下面三件事都由运行器做：
  - 画面：浏览器新窗口的第一帧是否深色、Media Player 的窗口框架与媒体库视图都没有在开发板上核实，运行器因此缺省让
    每一项都在盖板下运行（[design.md](design.md)"盖板"），未核实的窗口不出现在屏上。屏上每项是静止的深灰（202020）
    全屏盖板，盖板脚本的深色控制台窗口在它上面（`wmp-play-h264` 另有窗口清单的一个），出现与消失各一次、彼此相隔
    1 秒以上，相邻两项之间桌面停 3 秒以上，任意 1 秒内的大面积变化不超过 3 次，切片记 `Visible = 'slow'`，不带
    `Attended`。盖板显示不出来时运行器不启动程序、判 `fail`，该项的判定一条不过。
  - Media Player 第一次启动的向导：运行器启动播放器之前写跳过向导的注册表值、结束后恢复（`WMP-FIRSTRUN` 两行，判据
    `wmp.firstrun` 记录，`wmp.restore` 在出现 `restore-failed` 时判 `FAIL`）；界面是否就绪由会话 1 的窗口清单判
    （`WMP-UI` 一行，判据 `wmp.ui` 记录），不就绪时该项记 `info` 并写读数，不看截图。
  - `edge-rec-screen` 的空格键：页面写出等按键的一行（`PAGE-WAITING-KEY`）之后，运行器经 CDP 在页面目标上发
    `Emulation.setFocusEmulationEnabled` 与 `Input.dispatchKeyEvent` 的按下、抬起，打印 `KEY-SENT` 与三条命令的应答
    （判据 `enc-edge-rec-screen.key` 记录）；浏览器带 `--auto-select-screen-capture-source` 自动选一块屏，不出选择框
    （[platform.md](platform.md)"自动播放与屏幕录制"）。页面等按键的时限是 30 秒（`vid-rec` 的总时限 `secs + 30` 秒）。
- 第一帧核实（“开发板步骤”第 1 步）与逐项截图是电脑侧脚本 `tools/board/r-vid-apps.sh` 的事，不在切片里：它给运行器
  `-NoCover`，窗口直接出现在屏上，先遮住显示器与 Linkr 预览窗口、只用采集卡截图判读。

### `VID-TEST-APPS:apps-h264ltr`

验证适配器类键开关 `VideoEncodeH264Ltr = 1`（`Switches` 写入，`Scope = 'ClassKey'`、`Restart = 'none'`，切片结束恢复）下的 D3D12 H.264 长期参考与 Edge 缺省特性 WebRTC 硬件编码（不带 `--disable-features=D3D12VideoEncodeAccelerator`）：

- `vcaps`：`d3d12probe.exe -vcaps -expect-h264e on -expect-hevce on`（`-expect-h264ltr` 不给即按驱动缺省值核 `ltr=1 dpb=2`；要核显式关的那一侧加 `-expect-h264ltr off`），核对 H.264 报 `ltr=1 dpb=2`、HEVC 保持 `ltr=0 dpb=1`；
- `venc-ltr`：`d3d12probe.exe -venc -only venc_h264_ltr -expect-h264e on -expect-h264ltr on`，编 30 帧 L1T1 LTR/MMCO 序列并逐帧解析片头核对 `long_term_reference_flag`、`ref_pic_list_modification_l0` 与 MMCO `[4:1, 6:0]`；
- `enc-edge-rtc-h264-d3d12` 与 `enc-edge-rtc-h264-d3d12-l1t2`：Edge 关 GPU 沙箱、保留缺省 D3D12VEA，跑 L1T1 与 L1T2 回环。除编码帧数与 `video_jobs_enc` 增量门槛外，另判 `encimpl` 不为 `OpenH264` 或 `MediaFoundation`、`framesdecoded >= ceil(0.9 * framesencoded)`、`pli == 0`、离屏像素比对 `pixsamples >= 3` / `pixerr <= 20` / `pixmoved >= 2`，且 `declog` 无委托错误或软件回退、`d3d12umd-*.log` 无 `pfnEncodeFrame: invalid argument` 或 `venc_h264_slice_poc2 failed`；
- `enc-edge-rtc-h264-nosb` 与 `enc-chrome-rtc-h264-nosb`：开关打开下回归 HMFT 编码路径。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-APPS[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

两个切片都有可见画面：`regress` 是 `Visible = 'static'` 的控制台窗口，`apps` 是 `Visible = 'slow'` 的静止深灰盖板（浏览器与播放器在它下面）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:tools/board/vid-regress.ps1`、`gpu-win:tools/board/vid-apps.ps1`、`gpu-win:tools/board/r-vid-apps.sh`、`gpu-win:mesa/tests/vidapps/`、`gpu-win:mesa/tests/vdecprobe/vdecvecgen.c`、`gpu-win:mesa/tests/vdecprobe/vdecprobe_gen.h`、`gpu-win:tools/board/vid-av1web.py`、`gpu-win:tools/board/paint-screen.ps1` | — |
| `regress` | 切片 | `VID-TEST-APPS:regress` | — |
| `regress-d3d12` | 切片 | `VID-TEST-APPS:regress-d3d12` | — |
| `apps` | 切片 | `VID-TEST-APPS:apps` | — |
| `apps-h264ltr` | 切片 | `VID-TEST-APPS:apps-h264ltr` | — |
| `regress-hmft` | 切片 | `VID-TEST-APPS:regress-hmft` | — |

- 五个切片都不需要有人在场，可以无人值守运行；`apps`、`apps-h264ltr` 与 `regress-hmft` 的结论只取运行器的输出行，不看 Linkr 截图。
