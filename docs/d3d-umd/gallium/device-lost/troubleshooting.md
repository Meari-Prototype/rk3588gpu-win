# 设备丢失的排障：重启 GPU 设备后桌面外壳不重画

本文件写一个偶发现象的判法与绕法：重启 GPU 设备或超时恢复之后，桌面只剩纯色深灰底，或没有任务栏。还写目前排除了什么、还剩哪几条可能的路径，以及怎样用采集脚本把它们分开。倒数第二节写原地升级与重启设备时长寿命进程停止响应的转储结论：候选 #10 在探针与 dwm 里证实，用户态驱动对它的处理也写在该节。最后一节写设备被移除后映射纹理时资源管理器断言退出：原因、现在的行为与判法。

- 外壳：资源管理器（`explorer.exe`）画的桌面层与任务栏，加上开始菜单、搜索、表情面板等外壳进程。
- 桌面层：`Progman` 窗口和它下面的 `SHELLDLL_DefView`（桌面图标），以及壁纸。
- 文中代码位置指 mesa 源码树 `mesa/src/mesa-26.0.8/`（派生仓库 `rk3588gpu-mesa`）。

## 现象

重启 GPU 设备（`pnputil /restart-device`、原地升级时装包脚本的那次重启）或整卡超时恢复之后，偶发下面两种画面：

- 桌面层是纯色深灰 (21,21,21) 或 (20,20,20)，没有壁纸与图标，任务栏可能还在；
- 没有任务栏，或任务栏只剩开始、搜索、任务视图三个图标，没有托盘和时钟；有时屏幕正中一个忙碌光标，30 秒不变。

开发板实测：复制与扩展模式下都出现过；`Mpo` = 0 时也出现过，与多平面无关；原地升级与之后的重启设备 7 次里出现 2 次。出现之后再重启 GPU 设备不会自己恢复，重启资源管理器后恢复。都出现在外壳进程使用本驱动的配置下；外壳进程在拒绝名单里、使用 WARP 时没有出现过。

## 结论

- 触发条件未查明。出现的那几次里本驱动没有返回过错误：外壳的用户态驱动日志里没有 `REFUSE`、`REJECT`、建屏失败、`device lost at`、`ABORT` 一类的行，下表的 #1～#5、#7、#8 不成立。
- 每次重启设备，桌面要变两次：停设备时驱动对 `StopDeviceAndReleasePostDisplayOwnership` 回 `NOT_SUPPORTED`（两个口都亮着），系统在停与启之间没有显示器，桌面缩成 640x480；驱动启动后系统提交两个 1920x1080，桌面恢复 3840x1080。驱动报的模式里没有 640x480 被提交过 `[推断]`。正常的重启也是这样，因此这一步本身不是触发条件。
- 出现时的共同点：资源管理器的设备丢了或正在重建时，正好遇到一次显示变化，之后它不再重建、不再跟随显示变化。开发板上抓到的两次：
  - 资源管理器的 `Progman` 由 3840x1080 缩成 640x480、副任务栏隐藏，说明它处理了停设备时那次显示变化；之后 4 次重启、约 2 分钟里一直停在 640x480，而系统早已是两块 1920x1080。它的用户态驱动日志最后一行是停设备那一刻的一次共享资源屏障（`SharedSync #81 (ResourceCopyRegion) … ret=-138 wait=257.344 ms … timeouts=1`），之后不再销毁旧设备、不再打开适配器；内核日志里它只有一行 `pg destroy_process`，dwm 与另外三个外壳进程正常重建。
  - 资源管理器在设备起来后 0.47 秒重新打开适配器，建设备、建上下文、交一次提交，0.12 秒后由运行时销毁，之后再没建过；销毁紧跟在系统的第二轮模式核对（一串 `IsSupportedVidPn` 与 `EnumVidPnCofuncModality`，没有提交）之后。截图正中是系统的忙碌光标。同一次开机里另一次重启正常：那一次资源管理器在第二轮核对之后才建设备，设备一直留着。
- 两次的窗口状态都更接近 #9（外壳的窗口线程停住，不再取消息）`[推断]`，原因更可能在资源管理器与系统一侧。#10 是唯一落在本驱动里的候选：现在的用户态驱动在设备移除后不会停在无限 CPU 等待里，见"原地升级与重启设备时长寿命进程停止响应"一节。分辨 #6、#9、#10 看"判法"里的 `hung=` 与转储。

已经排除的说法：

| 说法 | 结论 |
|---|---|
| 灰屏期间某个 pid 反复"建设备、不建上下文就销毁"，是外壳在重试 | 不是外壳，是运行 `gpudiag.ps1` 的 pwsh：它每个请求都打开适配器、建一个 D3DKMT 设备、发 Escape、再销毁，内核日志里就是 `create device` → `destroy device (0 context(s) still open)`，且带 `admin 1`（`tools/gpudiag.ps1`） |
| 建了设备却不建上下文本身不正常 | 常见：一次加载里 `CreateDevice=346`、`CreateContext=106`，多出来的是 gpudiag、能力问答一类只发 Escape 的设备 |
| `Present (flip) … no display to flip`、flags `0xc` 是故障 | 缺省档下这是正常行（`docs/display/mpo/plane-flip/troubleshooting.md` 第 8 行） |
| dwm 随设备重启而重启 | 没有。dwm 从开机一直活到恢复之后；重启设备后它自己重建设备、换模式、交帧 |
| 内核日志里每次重启设备都有两轮停启，是驱动自己又停了一次 | 不是。那是连续运行了两次 `pnputil /restart-device`：输出里有两段 `Restarting device`；装包脚本的那次重启只有一轮 |
| 资源管理器建了设备 0.12 秒就销毁，是本驱动的 FL 10_1 退路（设备没建对象就被销毁时，本进程以后只报 10.0） | 不是。退路触发时 `DestroyDevice` 先写一行 `fl101 fallback: …`，资源管理器日志里建设备与销毁统计之间没有这一行；那次 `OpenAdapter` 仍报 11.1 接口 `0x000b000f00000000`（`Device.cpp`、`X3Smoke.cpp`） |
| 热装后外壳还映射着已删除的旧驱动库，这是触发条件 | 不是。热装驱动包之后的对照里资源管理器同样映射新旧两个目录，5 次重启都正常 |
| 从 ssh 看 `Get-Process` 的 `Responding` 是 True，说明资源管理器没卡 | 不能这样判。会话 0 里找不到资源管理器的主窗口，`Responding` 恒为 True；要在会话 1 看，见"判法" `[推断]` |

## 还剩的路径

外壳进程在设备移除后要重新打开适配器、重建设备。下表是能让这一步失败或让外壳停下来的路径，以及在采集结果里分辨它们的行。#1～#8 与 #10 在用户态驱动里，#9 在外壳与系统一侧。

| # | 路径 | 依据 | 外壳日志里的行 | 内核日志里外壳 pid 的样子 |
|---|---|---|---|---|
| 1 | 重新打开适配器时被拒：拒绝名单或总开关每次 `OpenAdapter` 都重读 | `X3Smoke.cpp` 的 `d3d10umd_process_allowed`，由 `Adapter.cpp` 的 `OpenAdapter10` 与 `OpenAdapter10_2` 每次调用 | `OpenAdapter10_2: REFUSE process explorer.exe (deny: …)` | 没有 `create device` |
| 2 | 建设备时拒接口版本：11.x 接口要求适配器的 10.1 与 D3D11 开关都开 | `Device.cpp` 的 `CreateDevice`（`REJECT Interface` 一段） | `CreateDevice: REJECT Interface=…` | `create device` 后马上 `destroy device (0 context(s) still open)` |
| 3 | 建屏失败：设备刚重启时内核还不能回答能力查询，`PANTHOR_DEV_QUERY` 失败，CreateDevice 回 `E_FAIL` | `Device.cpp` 的 `CreateDevice`（建屏一段）；`src/gallium/targets/d3d10umd/d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen`；`src/panfrost/lib/kmod/pan_wddm_kmod.c` 的 `pan_wddm_kmod_dev_create_with_xport` | `d3d10_panfrost_create_device_screen: pan_wddm_kmod_dev_create_from_rt failed` 与 `CreateDevice: d3d10_create_device_screen failed`。kmod 层说明具体哪项查询失败的 `PANTHOR_DEV_QUERY failed …` 写 stderr，外壳进程的 stderr 不重定向进日志，看不到 | 同 #2 |
| 4 | 建上下文失败：分组或 tiler 堆无法创建，CreateDevice 返回 `E_OUTOFMEMORY` | `Device.cpp` 的 `CreateDevice`（建上下文一段） | `CreateDevice: context_create failed` | 有 `CreateContext` 又马上销毁，或分组创建失败行 |
| 5 | 新设备一建好就判丢，外壳反复重建 | 检查点 `State.h` 的 `CheckDeviceLost`；新设备的粘滞位在 `Device.cpp` 的 `CreateDevice` 里清零 | 同一进程重启后多次 `device lost at <检查点>` | 同一 pid 反复建设备与上下文 |
| 6 | 外壳没有得知设备已移除，一直不重建：静止的桌面不 Flush、不交帧，不会经过检查点 | 检查点只在 Flush、Present、映射、查询、屏障触发（[README](README.md) 的检查点表） | 重启后外壳日志没有新行，也没有 `device lost at` | 外壳 pid 没有新的 `create device` |
| 7 | 呈现拷贝程序失败一次后整进程退回 GDI 读回 | `Device.cpp` 的 `PresentKitFail`（`s_present_kit_off`） | `every present of this process keeps gdi_readback` | 不影响；这条只让交帧变慢，画面照出，可能性低 |
| 8 | 外壳在本驱动里中止 | 资源管理器以 `c0000409` 退出过，见最后一节 | `X1 ABORT hook`；应用程序日志事件 1000 | 进程消失，pid 变 |
| 9 | 外壳的窗口线程在重启设备途中停住，不再取消息：既不重画，也不跟随之后的显示变化 | 开发板上抓到的窗口状态与截图（见"结论"） | 重启后没有新行，或只有一段建设备与销毁 | 没有新的 `create device`，或建了一个随即销毁 |
| 10 | 外壳停在本驱动的 CPU 等待里：无限等待登记后设备被停掉，栅栏不再前进、也不置饱和值，事件再不置位 | 在长时窗口探针与 dwm 的转储里证实；用户态驱动现在的处理见"原地升级与重启设备时长寿命进程停止响应"一节。外壳那两次是不是这一条，没有转储可判 | 最后一行停在某次建分配失败或某次 `DestroyDevice` 汇总之后，之后没有行 | 同 #6 |

## 判法

用 `tools/board/shell-redraw-capture.ps1` 在开发板上采：

```
pwsh -NoProfile -File C:\rock5t\tmp\shell-redraw-capture.ps1 -OutDir C:\rock5t\tmp\shellcap -Restarts 5
```

- 管理员 pwsh 7；控制台要有用户登录（窗口状态在会话 1 取）。
- 脚本不改注册表与系统设置，不结束进程。动作只有两样：重启 GPU 设备；判出 `gray` 或 `notaskbar` 时给资源管理器存一份完整转储（转储期间它的线程被挂起几秒）。
- `-OutDir` 所在的盘要留 2 GB 以上。资源管理器的完整转储约几百 MB。
- 转储由脚本自己调 `dbghelp.dll` 的 `MiniDumpWriteDump` 写（类型 `0x1026`：整进程内存、句柄、已卸载模块、线程信息）。开发板实测：`comsvcs.dll` 的 `MiniDump` 没写出文件，这条路写出了。`capture.txt` 里的 `DUMP` 行带 `ok=` 与 `lasterror=`，`lasterror` 只在 `ok=0` 时有意义（板上成功时也读到 6）。
- 每次重启后一行 `RESULT restart <n> shell=<ok|gray|notaskbar|unknown> …`，末行 `RESULT summary`。

判定依据：

| 结果 | 条件 |
|---|---|
| `notaskbar` | 会话 1 里没有可见的 `Shell_TrayWnd`（不存在、不可见或高度不足 8 像素），或没有资源管理器进程 |
| `gray` | 任务栏在，但 `Progman` 不存在或不可见；或没有可见的 `SHELLDLL_DefView`；或任一块屏（除底部 80 像素）48 个取样点颜色一致且各通道不超过 48 |
| `ok` | 以上都不满足 |
| `unknown` | 会话 1 的探测没有结果 |

- 取样条件对应纯色 (21,21,21)：板上壁纸是多色图，正常时取样点不会一致。采集期间不要开窗口盖住桌面。
- "任务栏只剩几个图标、没有托盘"窗口状态看不出。`tray=<0|1>` 记 `TrayNotifyWnd` 是否可见，只备查。

`RESULT restart` 行的字段：

| 字段 | 含义 | 对应路径 |
|---|---|---|
| `explorer_pid`、`explorer_before` | 任务栏窗口的属主 pid；重启前的资源管理器 pid。不同 = 资源管理器换过进程 | #8 |
| `dwm_pid`、`dwm_before` | 重启后与重启前的 dwm pid | — |
| `refuse` | 外壳进程新写的 `REFUSE process` 行数 | #1 |
| `reject` | `CreateDevice: REJECT Interface` 行数 | #2 |
| `screen` | 建屏失败行数 | #3 |
| `ctx` | `context_create failed` 行数 | #4 |
| `devlost` | `device lost at` 行数 | #5 |
| `abort` | `ABORT hook` 行数 | #8 |
| `kitoff` | 整进程退回 GDI 读回的行数 | #7 |
| `umd_logs` | 重启后写过的用户态驱动日志份数（所有进程，副本在 `r<n>\umd\`） | — |
| `app_errors`、`sys_4101_4102` | 应用程序日志里提到外壳进程的错误；系统日志 4101、4102 | #8 |
| `klog_lines`、`klog_E`、`klog_faults` | 内核日志增量的行数、错误行数、页错误行数 | — |
| `hung` | 只在会话 1 的窗口判为 `gray` 或 `notaskbar` 时取，否则 `na`。`progman:<a>,<b>,<c>/tray:<a>,<b>,<c>`：a = `IsHungAppWindow`（1 = 系统认为该窗口的线程约 5 秒没取消息）；b = `SendMessageTimeout(WM_NULL, SMTO_ABORTIFHUNG, 2000 ms)` 的返回（1 = 消息被处理）；c = b 为 0 时的错误码（1460 = 超时）。窗口不在记 `none`。原始行是 `win-after.txt` 里的 `HUNG …`，另有线程号 `tid` 与等待毫秒数 `smto_ms` | #6、#9、#10 |
| `dump` | 只在判为 `gray` 或 `notaskbar` 时存，否则 `na`。字节数 = `r<n>\explorer-<pid>.dmp` 已存；`same` = 这个 pid 前面已存过；`none` = 没有资源管理器；`skip` = 剩余空间不足 2 GB；`fail` = 没写出文件，看 `capture.txt` 里的 `DUMP …` 行 | #9、#10 |

判出 `gray` 或 `notaskbar` 之后：

1. 计数里有非零项时，按上表的"对应路径"去看 `r<n>\umd\d3d10umd-<pid>.log` 的那几行。
2. 计数全为 0 时，在 `r<n>\kernel.txt` 里搜资源管理器 pid 的十六进制形式（例如 7364 = `0000000000001CC4`）：
   - 没有 `create device`：外壳没有重建，看第 3 步。
   - `create device` 之后没有 `CreateContext` 就销毁：看 #2～#3。
   - 建了设备与上下文、随即销毁、之后不再建（"结论"里的第二次那样）：看第 3 步。
   - 建了上下文却仍灰：看外壳日志里重启后有没有 `Present` 行。
3. 看 `hung=` 判断资源管理器是停止响应还是仍在运行：
   - `progman` 的 a = 1，或 b = 0 且 c = 1460：桌面窗口的线程不取消息，是 #9 或 #10。用 `win-after.txt` 里 `HUNG Progman` 行的 `tid` 在转储里找这条线程，看它停在哪个模块。
   - 两个窗口都是 `0,1,0`：线程正常取消息，资源管理器仍在运行却没重建，是 #6。
   - 只有 `tray` 不取消息：任务栏线程停住，桌面线程正常，按 #9 处理，转储里看任务栏那条线程。
   - 电脑上自测时，一个停了 6 秒的窗口是 `is_hung=1 smto_ret=0 smto_err=1460 smto_ms=2003`：带 `SMTO_ABORTIFHUNG` 也等满了 2 秒，因此 `smto_ms` 接近 2000 不说明其他问题。
4. 转储由脚本存，脚本不分析。分析转储时：
   - 用 `cdb -z explorer-<pid>.dmp -cf <命令文件>` 打开，按线程号切到 `HUNG` 行里的线程，看调用栈；再列一遍所有线程的栈，找停在 `rk3588gpu_umd*.dll` 里的线程。命令文件的写法见最后一节"读转储的命令"。
   - 调试命令写进命令文件，读回检查后再运行；标准输入从只含 `q` 的文件重定向，外面加超时。命令出错时 `cdb` 会跳过余下的命令转入交互，没有 `q` 就一直不退出。
   - 系统模块（`user32`、`win32u`、`dxgi`、`d3d11`、`dcomp`、`explorer`）的符号要从微软的公开符号服务器下载，这一步要访问外网。命令行上要用 `-y <本地目录>`：不给时 `cdb` 的初始符号路径是 `srv*`，会去连符号服务器。

## 绕法

- 在会话 1 重启资源管理器。从 ssh 结束它后它不一定自动重启（开发板实测有一次没有），要用会话 1 的计划任务启动 `explorer.exe`。
- 重启开发板。
- 截图判据要用时，先看 Linkr 是不是纯色 (21,21,21)，是就先做上面两步之一，再继续测。

## 原地升级与重启设备时长寿命进程停止响应

同一次开机里先后做过：从驱动包 A 升级到驱动包 B（装包脚本又重启一次设备）、`pnputil /restart-device`、降到包 A、升到包 B、升到包 C（又重启一次）。停设备时刻按内核日志是 3856、3879、4442、4643、5046、5632、5653 秒（开发板实测，2026-10-31）。

### 现象

下表三行都是开发板实测（2026-10-31）。

| 进程 | 触发 | 表现 |
|---|---|---|
| 长时窗口探针 `d3d11probe -longwin`（静止画面） | 两次换映像（3856 秒升级、4643 秒降级） | 心跳停止，最后两行是 `BO cache wait timed out … timeout_ms=1000` 与 `D3DKMTCreateAllocation2 failed (nt=0xC00002B6, size=65536)`，到 400 秒被结束 |
| 同一探针 | 4442 秒的 `pnputil /restart-device` | 仍正常收到移除：`longwin removal 1: Present(1,0) hr=0x887a0005` |
| dwm（pid 3476） | 4442 秒的 `pnputil /restart-device` | 合成线程从此不交帧。19:09 起第一个口纯黑，`present calls 0`；结束 dwm 后新 dwm 立刻恢复 |

### 转储里停在哪

- 探针（`dump/longwin-hang-5568.dmp`）0 号线程，也是唯一画图的线程：`Draw` → `prepare_draw` → `panfrost_get_fresh_batch_for_fbo` → `panfrost_get_batch` → `panfrost_pool_init` → `panfrost_bo_create` → `panfrost_bo_cache_fetch` → `wddm_bo_wait` → `pan_wddm_fence_wait_from_cpu` → `WaitForSingleObjectEx`。`timeout_ns` 是 `INT64_MAX`，折成无限（`abs_timeout_ns = 0xFFFFFFFFFFFFFFFF`）；等 VM 时间线栅栏（句柄 `0x40000780`）到 `0x4f8`，栅栏值停在 `0x4f7`。这是 `panfrost_bo_create` 在建分配失败之后那次无限取缓存。另两条线程是探针的看门狗（`SleepEx`）与空闲的线程池。
- dwm（`dump/dwm-3476.dmp`）1 号线程 `DWM Compositor Thread`（tid `0x106c`）：`d3d11` → `DestroyDevice` → `panfrost_destroy` → `csf_cleanup_context` → `pan_wddm_fence_wait_from_cpu` → `WaitForSingleObjectEx`，同样是无限等待；等上下文栅栏（句柄 `0x400046c0`）到 `ctx->point = 0x272d`，栅栏值停在 `0x272a`，差 3 个点。所在实体是包 B 的目录 `rk3588gpu.inf_arm64_db53be749947dc48` 的那份。这个设备 `DeviceLost = 0`、`reset_status = PIPE_NO_RESET`：前端始终不知道设备没了。其余 16 条线程都不在本驱动里。
- 两处都已进到 `WaitForSingleObject`，说明等待登记（`WaitForSynchronizationObjectFromCpu`）在设备移除后仍返回成功；复位状态仍是 `PIPE_NO_RESET`，登记入口在 `src/panfrost/lib/kmod/pan_wddm_fence.c` 的 `pan_wddm_fence_wait_from_cpu` 一带。探针那次登记之前，同一设备的 `CreateAllocation2` 刚返回 `0xC00002B6`。
- 这个设备在日志里是第 2204 行建的那个（`Flags=0x13`、三个 1920x1080 扫描面、`xctx=0000015CBA3ECB40`，与转储里 kmod 设备的 `xctx` 相同），`PresentSync #1024` 记的 VM 栅栏句柄也是 `0x400046c0`。它的 `DestroyDevice` 汇总在第 2228～2234 行，与另一个设备的销毁交错；第 2236 行那条 `Escape(TILER_HEAP_DESTROY) failed` 是另一个设备的，它自己的那条一直没有出现。

### dwm 卡在哪一次停设备

日志没有时间戳，按适配器 LUID 对：每次启动设备都换一个 LUID。包 B 实体的日志段从开机后 3860 秒开始，包 C 实体从 5634 秒开始；两者之间有 5 个 LUID，正好对应 3857、3880、4443、4644、5047 秒的 5 次启动（开发板实测）。dwm 阻塞时所用的设备建在 `007be199` 上（3880 秒那次启动），销毁发生在下一次停设备，即 4442 秒的 `pnputil /restart-device` `[推断]`。旁证：换映像那几次启动的适配器类型是 `0x103`，重启设备那几次是 `0x10b`，与这个对应一致。

- 因此 dwm 不是在换映像时停止响应，而是在普通的重启设备时停止响应。探针两次都停在换映像时，那一次重启设备没有停止响应。是否停止响应取决于停设备那一刻有没有在途的栅栏信号、之后有没有无限等待，不取决于换不换映像 `[推断]`。
- 之后日志里的"建设备随即销毁"不是失败重试：合成线程已经停住，那些 `Flags=0x2`、带 1024x832 共享面的设备是 dwm 别的线程建的，本驱动的 `CreateDevice` 每次都成功（没有 `REJECT`、`REFUSE`、建屏失败行）；每个销毁的 `TILER_HEAP_DESTROY` 都回移除，是随后的停设备把它们拆掉的。是 dwm 的哪个部件建的，没有系统模块的符号读不出。
- 转储里三个目录的实体都在：包 A、包 C 的实体是 dwm 别的线程装的，合成线程一直停在包 B 的实体里，新实体对它不生效。

### 原因

- 停设备时，提交后排在上下文上的 GPU 信号（`SignalSynchronizationObjectFromGpu`）没有执行：栅栏停在差几个点的值上，dxgkrnl 也没有把它置成超时恢复时用的饱和值 `UINT64_MAX`。等待登记照样成功，事件不再置位，本驱动的无限 CPU 等待就停住了。
- 内核驱动一侧：3856、3879 秒两次停设备时 `sched counts (stop device)` 是 `fence submitted 87655 completed 87655` 与 `2634/2634`，交给内核驱动的提交都已报完成（开发板实测）。这两个数是 `Dev->LastSubmittedFenceId` 与 `Dev->LastCompletedFenceId` `[核实: driver/submit.c:1965-1981]`。因此没有执行的信号没有到达内核驱动，停在 dxgkrnl 的调度队列里 `[推断]`。内核驱动没有能补发的东西，不改。4442、4643 秒两次停设备的这两行没有取回，可在板上 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` 里查。

### 用户态驱动的处理

- kmod 后端：设备级的内核调用一律经 `PAN_WDDM_CALL` 发，回 `0xC00002B6` 就把设备标成已移除（粘滞，不清）。
- CPU 等待（`pan_wddm_fence_wait_from_cpu`）：设备已移除就不进内核等，回 `-ENODEV`；等待按 100 ms 分段，每段到点先读栅栏（饱和返回 `-ENODEV`，到点返回成功），再发一个只读的 Escape（`0xC04 VM_GET_STATE`，内核驱动只读簿记、不进引擎）查询设备，得到移除就停止等待。无限等待在设备移除后约 0.1 秒内返回。
- `panfrost_bo_create`：设备已移除就不做那次 1 秒的缓存等待；分配回移除后直接回 NULL，不再无限取缓存。建批失败时 `panfrost_get_fresh_batch_for_fbo` 回 NULL，绘制跳过。
- 复位状态：`get_device_reset_status` 看到移除标志就报未知复位，下一个检查点经 `pfnSetErrorCb` 报一次 `D3DDDIERR_DEVICEREMOVED`。`fence_finish` 的只查路径看到标志也按完成处理，轮询查询结果的应用不会一直等。
- 日志 `Escape(TILER_HEAP_DESTROY) failed` 写 `… device removed (STATUS_DEVICE_REMOVED)`，不写 TDR：移除不只来自超时恢复，从返回码分不出。

### 新日志行

| 行 | 含义 |
|---|---|
| `pan_wddm_kmod: <调用> returned STATUS_DEVICE_REMOVED (0xC00002B6): device marked removed; …` | 这个设备第一次有内核调用回移除，`<调用>` 是传输表的入口名（例如 `create_allocation2`、`escape`）。每个设备一行 |
| `pan_wddm_fence: CPU wait stopped, device removed: fence 0x<句柄> at <值>, waiting for <点>, after <毫秒> ms (stop <n>)` | 一次 CPU 等待因设备移除没等或停等。每个进程只写前 3 次 |
| `pan_wddm_kmod: removed device destroyed: first STATUS_DEVICE_REMOVED from <调用>, <n> call(s) returned it` | 已移除的设备拆掉时的总数 |

### 读转储的命令

1. 准备同一次构建的 DLL 与 PDB（三个驱动包的 `rk3588gpu_umd_arm64.dll` 是同一份，sha256 `973a990d…`），放在开发板上的同一个目录里，例如 `C:\rock5t\tmp\dump\`。
2. 写命令文件，读回核对：

   ```
   .exepath <DLL 与 PDB 所在目录>
   .sympath <DLL 与 PDB 所在目录>
   .reload
   lmv m rk3588gpu_umd_arm64*
   ~*kn 50
   ~1s
   .frame /c 2
   dv /t /v
   q
   ```

3. 在 Git Bash 里运行，`-y` 与 `-i` 让初始路径就是本地目录：

   ```
   timeout 600s "/c/Program Files (x86)/Windows Kits/10/Debuggers/x64/cdb.exe" -y '<目录>' -i '<目录>' -z '<转储>' -cf '<命令文件>' < q.txt
   ```

结果：`lmv` 列出每份实体的目录；`~*kn` 里停在 `pan_wddm_fence_wait_from_cpu+0x294` 的线程就是这一类；`dv` 给出 `abs_timeout_ns`。栅栏值用 `dt rk3588gpu_umd_arm64_<基址>!panfrost_context <地址> point` 与 `dq <cpu_va> L1` 读；同名模块有几份时，`cdb` 给后装的那几份加 `_<基址>` 后缀。

## 设备被移除后映射纹理时资源管理器断言退出

### 现象

- 开发板实测：两个口都接显示器，设 `DeepColor` = 1，再连续运行两次 `pnputil /restart-device` 重启 GPU 设备。第二次重启时资源管理器崩溃，系统重新启动它。
- WER 报告：`AppCrash_Explorer.EXE`，故障模块 `rk3588gpu_umd_arm64.dll`，异常 `c0000409`，子码 7。
- 整套回归中故意触发 GPU 超时恢复的那一步，资源管理器也以同一签名崩溃过一次。
- 资源管理器的 D3D 用户态驱动日志末尾（开发板实测，原文）：

  ```
  MESA: error: pan_wddm_kmod: escape returned STATUS_DEVICE_REMOVED (0xC00002B6): device marked removed; CPU waits on it stop with -ENODEV and the next check point reports the device as lost
  SharedSync #1061 (ResourceCopyRegion): hAllocation=0xc0003a80 barrier on group=1 fence=0xc00064c0 value=16 -> ret=-19 wait=174.404 ms (ctx vm point=53 completed=53) | n=1061 blocked(>=0.5ms)=63 timeouts=0 errors=6 nosys=0 max=34.807 ms
  d3d10umd: device lost at SharedSync barrier (reset status 3), 设备丢失已上报 D3DDDIERR_DEVICEREMOVED
  MESA: error: D3DKMTCreateAllocation2 failed (nt=0xC00002B6, size=45056)
  Assertion failed: staging, file ../../src/mesa-d9.t1-t22/src/gallium/drivers/panfrost/pan_resource.c, line 2128
  ```

### 原因

- 异常码 `c0000409` 是 `STATUS_STACK_BUFFER_OVERRUN` [SDK: shared/ntstatus.h:8998]。子码 7 是 `FAST_FAIL_FATAL_APP_EXIT` [SDK: um/winnt.h:23048]。在 ARM64 上，CRT 的 `abort` 以这个子码调用 `__fastfail` [SDK: Source/10.0.26100.0/ucrt/startup/abort.cpp:74]。断言失败调用 `abort`，因此 WER 报告的是这个签名。
- 资源管理器在 `ResourceCopyRegion` 中拷贝一张 AFBC 或 AFRC 布局的纹理。`util_resource_copy_region` 把源纹理映射到 CPU。这类布局无法直接映射，`panfrost_ptr_map` 先创建一份线性暂存资源 [推断]。
- 设备此时已被移除，`D3DKMTCreateAllocation2` 返回 `0xC00002B6`（`STATUS_DEVICE_REMOVED`），暂存资源无法创建。映射路径对这个结果断言 `assert(staging)`，进程退出。

### 现在的行为

- 映射路径上的失败一律使映射返回 NULL：传输对象无法分配、暂存资源无法创建、BO 无法映射到 CPU、分块布局的中转缓冲无法分配。释放已创建的对象，把传出的传输对象置空。
- 每个原因在进程内第一次出现时写一行 `panfrost: map failed: …`，之后仅计数。行的格式与字段见 [reference.md](reference.md)。
- 在"现象"一节的场景中，日志在 `D3DKMTCreateAllocation2 failed` 之后依次出现两行：

  ```
  MESA: error: panfrost: map failed: AFBC/AFRC staging resource creation (resource_create returned NULL), rsc=<指针> alloc=0x<分配句柄> owner=0x<D3D 资源句柄> format=<格式> modifier=0x<布局> level=<mip 级> box=<范围> bytes=<字节数> device_removed=1; map returns NULL, later ones with this reason are only counted (NTSTATUS on the preceding pan_wddm_kmod line)
  MESA: error: util_resource_copy_region: mapping src-texture failed
  ```

- 第二行由 `util_resource_copy_region` 写出，这次拷贝跳过。设备丢失已在 `SharedSync barrier` 检查点上报过一次，不再重复上报。
- 前端的其余映射入口对 NULL 都有处理：`ResourceMap`、创建资源时写初始数据与 `ResourceUpdateSubresourceUP` 经 `MapFailed` 检查设备丢失，已丢失时上报 `D3DDDIERR_DEVICEREMOVED`，未丢失时返回 `E_FAIL`；D3D9 的 `Lock` 返回失败；UAV 的清除与计数器读写、`PresentGdiBlt` 写一行原因后返回。

### 判法

1. 按"现象"一节的操作重启 GPU 设备两次。
2. 查 WER 报告与资源管理器的 D3D 用户态驱动日志。

- 正常：没有新的 `AppCrash_Explorer.EXE` 报告；日志中没有 `Assertion failed`。若日志中有 `D3DKMTCreateAllocation2 failed (nt=0xC00002B6, …)`，其后有 `panfrost: map failed: … device_removed=1`。
- 异常：仍有 `Assertion failed`，或资源管理器以 `c0000409` 崩溃。取回日志末尾与 WER 报告，按断言所在的文件与行号查是哪一处。
