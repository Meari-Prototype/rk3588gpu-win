# 来宾内测试运行的测试

本文件写本模块的自测命令、在来宾里如何运行、检查哪些输出，以及验证记录。参数、十二步的命令与 `FAIL` 的步骤见 [README.md](README.md)。

## 主机自测

在电脑上核对两种模式的命令清单：

```
pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Inventory -DryRun
pwsh -NoProfile -File tools\virt\run-in-guest.ps1 -Name d3d11 -Probe C:\path\d3d11probe.exe -DryRun
```

结果：只打 `MODE`、`INFO`、`CMD`、`FILE` 与末行 `DONE ... dry-run`，不连来宾、不建目录、不写文件，见[输出与退出码](README.md#输出与退出码)。

离线回归用 `-DirectCommand` 注入假的 PowerShell Direct 替身，不连虚拟机，缺省按预设回放来宾的输出与文件；设环境变量 `GUEST_RUN_FAKE_EXEC=<本机目录>` 时在本机用 Windows PowerShell 5.1 实际执行来宾脚本（`C:\rktest` 与 `C:\rock5t\tmp` 映射到该目录下的子目录）。覆盖下列情形：

| 情形 | 判据 | 依据 |
|---|---|---|
| 两种模式互斥、参数不合 | 打 `FAIL usage`，退出码 1 | [参数](README.md#参数) |
| 限时到达 | 末行 `FAIL timeout <秒>s name=<名>`，退出码 1，已取回的文件照样打 `OUTFILE` | [输出与退出码](README.md#输出与退出码) |
| 缺文件 | 先打已取回的 `OUTFILE`，再合成一条 `FAIL`，行里列出全部缺的路径 | [输出与退出码](README.md#输出与退出码) |
| 程序返回非 0 | 脚本自己的退出码仍是 0，程序的退出码在末行 `RESULT exit=<n>` | [输出与退出码](README.md#输出与退出码) |
| 同名再次运行 | 上一次取回的 `stdout.txt`、`stderr.txt` 与日志先删掉，旧结果不会被当成本次结果 | `New-CleanOutStep`、`New-CleanLogStep`（`tools/virt/run-in-guest.ps1`） |
| 开发板实测的空 exit 原文 | 来宾打 `RUN exit= timeout=0 seconds=1`（取自开发板实测）时，宿主仍判 `FAIL run no-result from guest`，取值规则不放宽 | `tools/virt/run-in-guest.ps1` |
| 缓存进程句柄后的同一现场 | 来宾脚本先缓存进程句柄，`RUN exit=0 timeout=0 seconds=1` 取到，宿主末行 `RESULT exit=0` | `tools/virt/run-in-guest.ps1` |
| 清点的加载器三行 | `LOADER name=<文件名> present=<0\|1> version=<版本或 ->` 三行原样透传，不进 `RESULT` 的条数；文件不在时 `present=0`、`version=-`，`none` 的清点里三行照打 | `tools/virt/run-in-guest.ps1` |

限时后结束整棵进程树与令牌解析覆盖下列情形：

| 情形 | 判据 |
|---|---|
| 找子孙进程（函数取自 `-DryRun` 打出的来宾脚本） | 开发板实测的那棵树（`cmd` 起 `conhost.exe` 7524 与 `vkmini-x64.exe` 6896）全部找到，根不在结果里；孙进程找到；进程号被复用的旧进程、早于父进程 1 秒以上的进程不算；父进程已被结束时从旧进程号仍找到孙进程 |
| 来宾报结束了 3 个、没有留下 | 宿主照原样转打 `RUN kill` 与 `RUN tree` 行，不打 `FAIL kill-tree`，末行仍是 `FAIL timeout` |
| 来宾报留下 1 个 | 宿主打 `FAIL kill-tree left=1 vkmini-x64.exe:6896`，末行仍是 `FAIL timeout`；来宾少了汇总行时按 `RUN left` 行数算 |
| 实际执行 | 假的 PowerShell Direct 设 `GUEST_RUN_FAKE_EXEC` 时，在本机用 Windows PowerShell 5.1 真的执行来宾脚本。起约 60 秒 `ping` 的批处理限时 3 秒：`cmd.exe` 与 `PING.EXE` 各一行 `RUN kill`，`RUN tree killed=2 left=0`，`ping` 的进程号随后不在了 |

同一套测试还覆盖令牌行函数（取自 `-DryRun` 打出的来宾脚本）：电脑实测的一组 `whoami` 行（中文系统，组名本地化，标签 `S-1-16-8192`）判 `integrity=Medium rid=0x2000 elevated=0`；`Untrusted`、`Low`、`Medium`、`MediumPlus`、`0x270f` 判 `elevated=0`，`High`、`System`、`Protected`、`0x32c8` 判 1；没有标签 SID 或没有输出时判 `unknown`。

不提权运行（`-Limited`）与"程序没起来时不取回上一次的输出"覆盖下列情形：

| 情形 | 判据 |
|---|---|
| `-DryRun` | `-Limited` 的来宾脚本与命令清单与样例逐行相同，脚本能解析，带 `$Limited = $true`、标签 `S-1-16-8192` 与 `DuplicateTokenEx`、`SetTokenInformation`、`CreateProcessAsUserW`；不含 `ScheduledTask` 与密码；只写一份来宾脚本、只拷程序。不带 `-Limited` 的脚本是 `$Limited = $false`、不带 C# |
| 参数 | `-Limited` 与 `-Inventory` 同给时打 `FAIL usage` |
| 回放：不提权运行结束 | `RUN limited user=... label=S-1-16-8192` 与两行令牌照转，末行 `RESULT exit=0` |
| 回放：某个函数失败 | 末行 `FAIL run limited-start-failed step=CreateProcessAsUserW error=1314 exe=C:\rktest\vkmini-x64.exe`，行里的内容原样转 |
| 回放：令牌仍是提权的 | `-Limited` 下末行 `FAIL limited token elevated=1`；不带 `-Limited` 时同样的输出判 `RESULT exit=0` |
| 回放：程序没起来 | 开发板实测的两行（来宾里留着上一次 `hang-child` 的 `stdout.txt`，计划任务那一版没把程序起来）：末行照原样 `FAIL run limited-start-failed state=Ready lastresult=0x00041303 ...`，宿主输出目录里没有 `stdout.txt` 与 `stderr.txt`。`RUN start-failed` 同样不取回；空 exit 的 `RUN exit=` 照样取回 |
| 实际执行 `-Limited` | `quick-exit.cmd` 末行 `RESULT exit=3`，两行令牌都是 `integrity=Medium rid=0x2000 elevated=0`，两个输出文件取回；`hang-child.cmd` 限时 3 秒后结束 `cmd.exe` 与 `PING.EXE`；内容不是程序的 `.exe` 打 `FAIL run limited-start-failed step=CreateProcessAsUserW error=216 ...`（电脑实测） |
| 实际执行：降级真的生效 | 同一段 C# 在 Windows PowerShell 5.1 里编译，以 `S-1-16-4096` 起 `whoami`，`whoami` 打出的标签是 `S-1-16-4096` |
| 实际执行：来宾先删旧输出 | 缺省方式与 `-Limited` 各在同一个来宾目录里先运行 `quick-exit.cmd`、再运行一个无法启动的程序：来宾 `stdout.txt` 里没有 `quick-exit`，宿主输出目录里没有 `stdout.txt`。旧 `stdout.txt` 被别的进程独占时末行 `FAIL run clean-failed path=...\rktest\stdout.txt`，没有 `GUEST RUN exit=` |

实际执行的那几项是本机真的起进程与结束进程，不连虚拟机，不登记任何东西。只结束 `cmd.exe` 时 `PING.EXE` 会留下；它还继承了来宾脚本的标准输出管道，实际执行时调用方要等它自己退出才返回，因此 `hang-child.cmd` 只让 `ping` 运行约 60 秒，回归时自测慢下来而不是一直等。电脑上的测试进程通常是 `Medium`，降到 `Medium` 看不出令牌改没改，因此另用 `Low` 核对。从 `High` 降到 `Medium` 须在来宾里核对，没有开发板记录。

## 开发板测试

工具：`tools\virt\run-in-guest.ps1`。前提是虚拟机 `rk-guest` 已经起来、PowerShell Direct 能用。

1. 把脚本拷到板上 `C:\rock5t\tmp\`。
2. 以管理员打开 pwsh 7，清点来宾的显示适配器与驱动库目录。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Inventory
   ```

   结果：`ADAPTER name=… status=… driverversion=…`、`PNP status=… friendlyname=… instance=…`、`DRIVERSTORE dir=…` 三类行，加 `LOADER name=… present=<0|1> version=…` 三行，末行 `RESULT inventory adapters=<n> pnp=<n> driverstore=<n>`（`LOADER` 不进条数）。来宾脚本见 `tools/virt/run-in-guest.ps1` 的 `$InventoryScriptTemplate`。三行 `LOADER` 原样记下，交给用户态来宾工作流定要不要拷加载器。
3. 运行包里的 D3D 测试程序，缺省模式、会话 0、不画屏幕。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name d3d11 -Probe <包里的 d3d11probe.exe>
   ```

   结果：`OUTFILE` 三到四行，末行 `RESULT exit=<n>`。
4. 运行包里的 Vulkan 测试程序。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkmini -Probe <包里的 vkmini.exe>
   ```

   结果：同上。这两个程序的退出码只记录，不作判据。
5. 核对限时后结束整棵进程树。在板上 `C:\rock5t\tmp\hang-child.cmd` 写一个启动约 60 秒 `ping` 子进程的批处理（例如 `@ping -n 61 127.0.0.1 >nul`），限时给 20 秒。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name hang-child -Probe C:\rock5t\tmp\hang-child.cmd -TimeoutSec 20
   ```

   结果：`GUEST RUN kill name=cmd.exe pid=<n>` 与 `GUEST RUN kill name=PING.EXE pid=<n>` 各一行（来宾里另有 `conhost.exe` 时也各一行），`GUEST RUN tree killed=<n> left=0`，没有 `FAIL kill-tree`，末行 `FAIL timeout 20s name=hang-child`。随后在来宾里列进程，没有这几个进程号。
6. 不提权运行。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name vkmini-x64-lim -Probe <包里的 x64 vkmini.exe> -Limited -TimeoutSec 120
   ```

   结果：`GUEST RUN limited user=RK-GUEST\rkguest label=S-1-16-8192`；两行 `GUEST RUN token ... integrity=Medium rid=0x2000 elevated=0`；没有 `FAIL limited`。程序的结果按缺省方式判定。设 `VK_LOADER_DEBUG=all` 运行时，`stderr.txt` 里没有 `Loader is running with elevated permissions`。末行是 `FAIL run limited-start-failed ...` 时按 [README.md](README.md) 的"不提权运行"一节查是哪一步。
7. 核对程序没起来时不取回上一次的输出。先执行第 5 步，再用一个宿主上存在、但不是程序的文件以同一个名字运行：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name hang-child -Probe C:\rock5t\tmp\run-in-guest.ps1
   ```

   结果：末行 `FAIL run start-failed type=<异常类型>`；`C:\rock5t\virt\out\hang-child\` 里没有 `stdout.txt`，输出里没有 `hang-child start`。

看什么：

| 项 | 判据 |
|---|---|
| 显示适配器 | `ADAPTER` 行里有一项是本 GPU 的虚拟渲染设备；`adapters=<n>` 不为 0 |
| 宿主驱动库 | `DRIVERSTORE dir=rk3588gpu.inf_arm64_<十六进制>`。这一行空的时候，来宾里看不到 GPU 的可能性最高 |
| 退出码 | `RESULT exit=0` 说明程序在来宾里运行结束、输出文件全部取回。程序自己非 0 时按行里的数字记录 |
| 取回的文件 | `OUTFILE` 覆盖 `stdout.txt`、`stderr.txt` 与来宾的 `C:\rock5t\tmp\d3d10umd-*.log` |
| 宿主内核日志 | 同一段时间里，宿主要有带虚拟机标志的建进程行与提交行，见[能力声明的测试](../../kmd-pv/caps/testing.md) |

> 注意：来宾里的程序以 `-NoNewWindow` 启动，不产生可见画面。本模块不运行会画屏幕的测试程序。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1606 | 部分通过：清点列出 `RK3588 Mali-G610 GPU (WDDM render-only)`；运行模式在来宾里运行完 `d3d11probe`（8 项通过），但来宾脚本取不到退出码，宿主打 `GUEST RUN exit=` 与 `FAIL run no-result from guest` |
