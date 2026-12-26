# 回归的判据与测试

本文件写回归脚本每一步在新表与旧表两种板况上判什么、按 `EngineReset` 开关怎么换判据，以及它自己的测试。

- 文档号：`TST-BRD-REG`。

## 新表与旧表上的判据

回归只在长期 GPU 显示上运行。开发板可能装的是新 ACPI 表（没有 HDMI 显示设备），也可能还是旧表（设备存在但已停用）。两种板况只改下面几步，其余各步不变。

| 步骤 | 旧表（HDMI 显示设备存在、停用） | 新表（没有 HDMI 显示设备） |
|---|---|---|
| 开头 | 输出一行 `display path: gpu (依据)` | 同一行，依据写启动项标记或开关值 |
| R1（`-Resident`） | 不动设备与 dwm，按长期 GPU 显示判：`GpuDisplay` 非 0、`DisableAutoAcpiPostDeivce` = 0、GPU 设备 OK/Display、HDMI 显示设备已停用、虚拟显示器不存在、全停用或启用而未报屏；包里拒绝名单上的进程不许持有用户态驱动，其余持有者只记 INFO；源数只记 INFO | 同上；HDMI 显示设备不存在算通过 |
| R9（`-Resident`） | 用 R1 的判据再判一次，另核 GPU 设备版本与包一致；不启用虚拟显示器，也不重启任何设备 | 同上 |
| T4b-1（`-Resident`） | 运行 `install-resident.ps1 -Display gpu`，即原地升级：GPU 驱动更新并重启设备，HDMI 显示设备保持停用。虚拟显示器是否未报屏由 R1/R9 核对。判设备 OK、类 `Display`、版本与包一致 | 同上 |
| T4b-1（不带 `-Resident`） | 运行 `install-gpu.ps1` 装包，判设备 OK、类与版本 | 同上 |
| T4b-2a、2b | 形态：`render=1`、`display=1`、`soft=0`、驱动版本不低于 2700（WDDM 2.7）、描述含 `RK3588`；源数只记 INFO | 同上 |
| T4b-3k | 带 `-KillSharedCounters`：context、`kobj`、alloc 三对建删差值只记 INFO，逐个打出差值并写明原因；已销毁 == 已释放仍判 | 同上 |
| T4b-5 | 已销毁 == 已释放、`CREATEPROCESS` == `DESTROYPROCESS` 仍判；`created`/`destroyed`、`kobj`、上下文、设备四对只记 INFO，打出差值并写明原因 | 同上 |
| T4b-6 | 丢掉的组数与无辜的组数判"不少于旧路径的预期"；复位次数、肇事组数、`E` 行白名单、超时恢复对数照旧 | 同上 |
| S2 | HDMI 显示设备存在、类 `Display`，且已停用：问题码 22，或 32 且它的服务 `Start` = 4 | 设备不存在，判通过；不报错 |
| S8 | 回归前后 `GpuDisplay`、`DisableAutoAcpiPostDeivce`、GPU 显示设备状态、HDMI 显示设备在不在四项必须相同 | 同上 |

- R1 与 R9 的显示状态判据写在 `Get-NewPathStateVerdict`。GPU 条件不变：`GpuDisplay` 非 0、`DisableAutoAcpiPostDeivce` = 0、设备 `OK/Display`。HDMI 显示设备必须不存在或已停用。虚拟显示器按下表判；失败时写出原因。

| 当前 RK3588IDD 状态 | 结果 |
|---|---|
| 设备不存在 | PASS |
| 所有设备的问题码都是 22 | PASS；无需查询 Monitor 属性 |
| 设备问题码均为 0 或 22，至少一台启用，且未报显示器 | PASS；包括两个 HDMI 口都接着的情况 |
| 至少一台启用，且有报出的显示器 | FAIL；写 `reported monitors=<数量>` 和 Monitor 实例路径 |
| 问题码未知或不是 0/22、设备枚举失败 | FAIL；写问题码或枚举失败原因 |
| 启用设备的 Monitor 归属无法确认 | FAIL；写 `reported monitors unknown`、实例路径和属性读取错误 |

`Read-IddDisplayState` 一次枚举所有当前在场的 PnP 设备。它保留 `IddCodes`，并查询 Monitor 类的 `DEVPKEY_Device_ContainerId`。四个固定 GUID 从 `b1f0a1c3-2d4e-4f60-9a71-0c1d2e3f4a50` 到末尾 `53`，只匹配这四个完整值。它们来自驱动的 `kMonitorContainerIds`。

虚拟显示器启用时，每次采集对每台在场 Monitor 查一次属性，物理屏也查。开发板实测：`ccd-topo.ps1` 用同一个 `Get-PnpDeviceProperty` 查一台约 19 秒，回归一次要采 4 次状态，两个 HDMI 口都接着时会多出约 2.5 分钟。

只计当前在场的 RK3588IDD Monitor 子设备，不计拔掉后留下的记录。Monitor 不在活动 CCD 路径上，或 Monitor 自身被停用，仍算已经报告。不能用旧宿主日志的 `reported=0`、所有屏的总数或活动路径数代替当前采集。任意在场 Monitor 的 ContainerId 读取失败，就不能证明虚拟显示器为零。

- 停用判据：问题码 22 = 手动停用；问题码 32 = 服务停用，只有该设备的服务（旧显示驱动）`Start` = 4 时才算停用。两者由 `Test-DisplayOff` 判，与安装脚本的 `Get-DisplayOffState` 用同一规则。
- S2 的设备不存在不是错误：新表没有 `DSP0`，`ACPI\RKCP3006\1` 不存在，判据直接通过。
- S8 由 `Read-DisplayStateSnapshot` 直接读注册表与设备状态，再由 `Compare-DisplayState` 比四项；不调 `display-path.ps1`。取不到时记 INFO。
- R1 与 R9 的载入进程判据：`Get-DenylistNames` 读包里的 `wddm\rk_umd_deny.txt`，`Get-DeniedHolders` 按 exe 文件名、不分大小写比持有者。名单上的进程持有用户态驱动判 FAIL。
- `Get-DenylistNames` 拆条目与注释的规则与 UMD 的 `ScanList` 相同：逐行处理，行内按 `;` 拆；`#` 开头的条目丢掉这一行余下的部分。缺省名单现在只有注释头，Note 写 `(0 name(s))`。
- R1 读的 `ConfigManagerErrorCode` 比 `DEVPKEY_Device_ProblemCode` 可靠：虚拟显示器停用又未连接时，后者为空。
- 源数由 `Get-AdapterSources` 从 `kmtprobe enum` 的原文里取：找 `ours=1` 的适配器，取它的 `sources` 与 `display`。结果只写进 R1、R9 与 2a、2b 结果行的 INFO 部分，不判。
- 其余各步（`T4b-0`～`7`、`T4b-W`、V 轮、S4～S7、V9）在两种板况上判据相同。
- 回归不切显示路径：`install-resident.ps1` 只有 `-Display gpu` 一种装法；旧显示路径已退役。

判据的依据（"旧路径"指已退役的 HDMI 显示驱动出图配置，回归不运行它）：

- 源数：系统在所有适配器上都报 0。旧路径上正在出画面的 HDMI 显示驱动适配器是 `sources=0`，GPU 显示上 `display=1` 的本项目的适配器也是 `sources=0`（开发板实测，两条路径与 `DisableAutoAcpiPostDeivce` = 0 的那次开机都一样）。因此"源数 ≥ 1"不作为判据。
- 计数：GPU 显示上 dwm 在 GPU 上合成，回归中途的几次超时恢复会让它重建设备与分配，两次运行差值的方向相反（开发板实测两次分别为 `created=1678 destroy=1714` 与 `created=1652 destroy=1245`）；旧路径两次都平衡。
- 组数：GPU 显示的窗口里能数到的组比旧路径多，多出来的是 dwm 的组（两次运行是 `3+6` 与无辜 9、`2+6` 与无辜 8），因此只判"不少于"。
- 杀进程：GPU 显示上 dwm 的设备与分配重建落在 3k 的窗口里。旧路径三对差值全平（context 60/60、kobj 120/120、alloc 24/24/24）；GPU 显示上 context 60/60、kobj 120/120 仍平，alloc 建 29、销毁 404、释放 404（开发板实测）。销毁比创建多，说明多出的拆除是别的进程做的。

## Vulkan 与 OpenGL 注册的判法

四个 ICD 注册值按"挂在哪把适配器软件键上"分支。四个值挂在 GPU 内核驱动适配器的软件键上，长期 GPU 显示都判这把键。回归不按包判，按注册的实际位置三级分：

| 注册在哪把键上 | 回归的判法 | 结果行与存档 |
|---|---|---|
| GPU 适配器的键 | V4w、S6 要 loader 从 DriverStore 的 `rk3588gpu.inf_` 目录取到 ICD 且 mali == 1；S7（Khronos 已拆）同判且去重命中为 0；S5 核四个值与目录里的三件 | `gpu INF %13% key`、`gpu software key`；`gpu-key-S5.txt` |
| 只有 HDMI 显示驱动适配器的键（旧显示路径留下的值） | 同上一行的判法，按 disp 键核 `rk3588disp.inf_`，结果行写明 `legacy package`，不判失败 | `disp-key-S5.txt` |
| 两把键都没有 | V4w、S6 改按 Khronos 键判；S7 只存档记 INFO；S5 按 GPU 设备类分：只计算变体记 INFO，Display 类判失败 | `no ICD registration ...`；`gpu-key-S5.txt` |

- 键路径用 `DEVPKEY_Device_Driver` 取：GPU 是设备 `ACPI\RKCP3005\0` 的键，HDMI 显示驱动是设备 `ACPI\RKCP3006\1` 的键。
- S5 的三件：JSON 同目录要有 `vulkan_panfrost.dll` 与 `libgallium_wgl.dll`，缺哪件写在结果行。
- loader 来源统计的 manifest 计数同时认 `rk3588gpu.inf_` 与 `rk3588disp.inf_` 两个 DriverStore 目录，结果行分开给出两边的命中数，例如 `ds-manifest 4 (gpu.inf_ 4 / disp.inf_ 0)`。
- Khronos 键在时另要求去重命中 `dup >= 1`：加载器按 JSON 文件名去重。
- 只计算变体的软件键不写这四个值（`driver/rk3588gpu-mcdm.inf`），两把键都没有时它记 INFO、不算失败。

## 开关 EngineReset 的判据

开关 `Parameters\EngineReset` 选超时恢复的做法：没有或非 0 = 开（缺省，单引擎复位），写 0 = 关（整卡复位）。回归先读注册表，再与驱动日志里最后一条 `start device: engine reset <0|1>` 核对。两者不一致时判失败。注册表读失败时不当作 0，改用启动行选判据。两边都无法识别时按关判，`T4b-6` 与 `T4b-3m` 都用开关关的判据。

| 判据 | 开关关 | 开关开 |
|---|---|---|
| 超时恢复 | `sched: pre-reset (reason 8)` 2 条；`E tdr: ResetFromTimeout` 2 + 4c | 没有 `reason 8` 行；改数 `tdr: ResetEngine node 0: done` 与 `sched: engine-reset group … culprit` 各 2 条；`aborted` 行 0 条；`E tdr: ResetFromTimeout` 只剩 4c |
| 原因码 | `pre-reset (reason 8)` 2 条；4c 的 `pre-reset (reason 1)` 1 条 | 4c 的 `pre-reset (reason 1)` 不变；`gpudiag engine info` 的最近原因在 4c 之后仍是 1 |
| 丢掉的组 | `groups lost 1+4`，无辜 3 组（判"不少于"） | 逐组行 `culprit` 2 条、`aborted` 0 条；没有被终止的无辜组 |
| `ResetEngine` 的状态行 | 每次挂死 2 条 `W ddi: ResetEngine -> 0xc0000001`，只计入 `W` 行总数，不另判 | 只剩 4c 的 1 条 `W tdr: ResetEngine … STATUS_UNSUCCESSFUL`，原因写 `engine faulted (reason 1)`；同一条件的 `D … same condition, occurrence #2` 与两条 `W ddi` 不另计（按超时恢复的次数判，不按 DDI 调用的次数） |
| `gpudiag` 的整卡复位次数 | 4c 之后 +1 | 不变（4c 仍整卡）；单引擎复位次数另记 INFO，期望 3g、3i 各一次（作业超时收尾的轮次不计） |

- 开关关时不加判据、不加步骤，只多旁观者一步 `T4b-3m`；开关开时另加两条 `T4b-6` 判据（单引擎复位次数、`ResetEngine` 状态行）。开关缺省开，板上不写这个值时按开判。
- 判据在纯函数 `Get-EngineResetState`：没有这个值（`Read-EngineResetRegistry` 返回 `unset`）= 开，0 = 关，其余非 0（含 `0xFFFFFFFF`，读回来是 -1 或 4294967295）= 开。
- 旁观者一步 `T4b-3m` 在 `T4b-6` 取完日志窗口之后运行。它自己会挂死一次并触发一次超时恢复；若落在窗口里，开关关时 `reason 8` 会多一条、开关开时单引擎复位会多一次，`T4b-6` 的判据就不再与改动前相同。

旁观者一步在 `T4b-6` 之后运行 `kmtsmoke -Timeout 10000 -Hang -Bystanders 3`：

| 开关 | 期望 |
|---|---|
| 开 | 汇总行 `bystanders_alive=3/3`，`RESULT PASS`，没有 `alive=0` 的旁观者 |
| 关 | 汇总行 `bystanders_alive=0/3`，每个旁观者 `alive=0 reason=device_removed`，`RESULT INFO` |

- 工具在开关关时按设计退出 1，这一步的判据不看退出码。
- 取汇总字段时用 `step=bystanders_summary` 或 `mode=bystanders ` 限定。每个旁观者子进程自己也打 `bystanders_alive=0/1`（`mode=bystander_child`），直接抓字段会捕获子进程的。
- 这一步同时核对开关：注册表与启动行不一致时这一步判失败。

## D3D11.1 接口的判据（T4b-2m）

用户态驱动报 D3D11.1 接口（11.0 的两个接口不报），缺省开；开关和日志行见 [D3D11.1 接口 › 开关](../../../d3d-umd/loading/d3d11-1/reference.md#开关)。T4b-2m 在 `kmtprobe` 之后运行 `d3d11probe`（包根 `probe-x86\d3d11probe.exe`，也认 `<GpuRoot>\tools\d3d11probe.exe`；两处都没有时整步记 INFO）并读 UMD 日志。mcdm 变体上 D3D11 无法创建设备（计算类适配器），整步记 INFO 跳过。

开关状态按开发板上的关闭文件判：有 `C:\rock5t\rk_umd_d3d11_off.txt` 才按关判，否则按开判。UMD 日志里的 `d3d11 switch:` 行反过来要与它一致，说明关闭文件真的起了作用。

| 判据 | 开关开（缺省，没有关闭文件） | 开关关（有关闭文件） |
|---|---|---|
| 探针缺省套 | 末行 `RESULT … fail=0` 且 `fl=10_1`（功能等级不动），两种板况都运行 | 同左 |
| UMD 日志 | `reporting 7 versions` 与 `CreateDevice: Interface=0x000b000f`（接口档 111），或 `reporting 12 versions` 与 `CreateDevice: Interface=0x000b0027`（缺省接口档 26）；`d3d11: runtime accepted the D3D11.1 DDI device` 在场；没有 `d3d11 switch: off` 行 | `d3d11 switch: off` 行在场；11.x 接口才有的行一种都不出现（`d3d11 switch: on`、`D3D11.x DDI device`、`runtime accepted the D3D11`、`CreateResource11 #`、`Blt1 #` 等，全表在 `Get-D3d11OffLineMarkers`）；`reporting 6 versions`、`CreateDevice: Interface=0x000a000a`、`fl101: runtime accepted the FL 10_1 device` 各在场 |
| `-d3d111` | 四项 `TEST d3d111_ifaces` / `d3d111_clearview` / `d3d111_discard` / `d3d111_vs_cb1` 各 1 次 PASS，且同样的 RESULT 判据 | 只存档记 INFO：10.1 接口上的表现是上板基线，自动判没有依据 |

- 结果行写明按哪种状态判：开时是 `on by default: no C:\rock5t\rk_umd_d3d11_off.txt`，关时是 `off: C:\rock5t\rk_umd_d3d11_off.txt present`。Note 里有每份日志自己的开关行与来源，例如 `log switch line: on (default)`。
- 开关关时，"UMD 日志与 10.1 包逐行相同"的自动核对只查 11.x 行缺席：11.x 接口在 `CreateDevice` 就被拒，这些行一条都到不了。日志比 10.1 包只多 `d3d11 switch: off` 一种行。两包日志的逐行 diff 由测试者拿两包的日志存档做。
- 探针的 TEST 判定接在明细行尾，判据按行尾匹配（`TEST <名>\s+PASS\s*$`），不用行首锚。名字与 `PASS` 之间允许一个或多个空白；`RESULT` 行独占一行，按行首判。
- UMD 日志读两份：探针进程自己的 `C:\rock5t\tmp\d3d10umd-<探针 pid>.log`（缺席判失败——探针开了适配器就必有日志）与 dwm 的那份（缺席只写进 Note，不判：没有桌面会话或 dwm 刚启动时可能没有这份日志）。两份按同一个状态判。
- dwm 在关闭文件放下或删掉之前起的，会沿用打开适配器时的答案，dwm 那份判失败，Note 写 `end dwm and rerun`。换开关状态后先结束 dwm（`Stop-Process -Name dwm -Force`），再运行回归。
- 判据在 `Get-D3d11UmdVerdict` / `Get-D3d11LogVerdict` / `Get-D3d11ProbeVerdict`（纯函数，电脑上单测）；`d3d11probe` 经 `Invoke-Kmt` 运行，返回值带进程号用于定位日志。

## 拒绝名单三判据的日志取法（T4b-2n）

T4b-2n 运行三次 `d3d11probe`：缺省放行、`RK_UMD_DENY=d3d11probe.exe`、`RK_UMD_DENY=*`，判 `RESULT` 行与探针自己的用户态日志。名单的语法与判定次序见[拒绝名单 › 板上测试](../../../d3d-umd/loading/allowlist/testing.md)。

| 判据 | 缺省放行 | 点名拒绝 / `*` |
|---|---|---|
| `RESULT` 行 | `fl=10_1` | `fl=none`、`exit=1` |
| 用户态日志 | 有 `ACCEPT process d3d11probe.exe (default)` | 有 `REFUSE process d3d11probe.exe (deny: env)`，没有 `ACCEPT` |

- 只读探针进程自己、本次运行的段落。同一 pid 的日志文件里可能有别的进程写的段落：系统的 DXGI 适配器缓存程序 `dxgiadaptercache.exe` 不带探针的环境变量，按缺省放行，它的 `ACCEPT` 不算。开发板实测：`d3d10umd-2172.log` 在同一时段有它的 `OpenAdapter10_2: ACCEPT process dxgiadaptercache.exe (default) #1`。
- 段落头的 `tick` 是 32 位值，上一次开机运行得更久时它比本次起点还大，单看 `tick` 会把上一次开机的探针段落当成本次运行。因此再比段落头 `log start` 的本地时间：不早于启动探针的时刻（允许 1 秒）才算。
- 判定在 `Get-DenylistVerdict`：段落的 `process` 字段要是探针程序名，`log start` 也要在本次运行之内；两个条件都满足的段落里才数 `ACCEPT` 与 `REFUSE` 行。
- 电脑单测回放开发板形状：混有 `dxgiadaptercache.exe` 的 `ACCEPT` 时仍判过，上一次开机的探针段落（`tick` 更大）不计入，探针自己在本次运行写了 `ACCEPT` 时判失败。

## D3D11 功能等级的判据（T4b-2p）

功能等级的缺省是 11_1。`T4b-2p` 在 D3D11.1 接口那一步之后运行，只在 Display 变体上运行。包根没有 `fl11probe.exe` 时整步记 INFO 跳过，不判失败。每轮只给探针进程设环境变量；探针不在内置允许名单里，放行靠 `RK_UMD_ALLOW=fl11probe.exe`。

| 轮次 | 环境变量 | 运行什么 | 判什么 |
|---|---|---|---|
| 缺省 | `RK_UMD_FL11`、`RK_UMD_FL111` 都不设 | 缺省套（请求 11_0）、`-rep -fmt -f111 -fl 11_1`、`-tess` | 缺省套 `RESULT fail=0`、`fl=11_0`，等级行不低于 `11_0`；11_1 组 `fail=0`、`fl=11_1`，等级行不低于 `11_1`，SKIP 只许两个 16 位格式项；两轮的等级行来源须是 `default`；`-tess` 判 `fail=0`、`skip=0` |
| 退到 10_1 | `RK_UMD_FL11=0` | 缺省套 | 档位行最高档 `10_1`、来源 `env RK_UMD_FL11=0`；10_1 驱动上无法创建 11_0 设备，设备项不计 |
| 退到 11_0 | `RK_UMD_FL111=0` | 缺省套 | `RESULT fail=0`、`fl=11_0`，等级行不低于 `11_0`；档位行最高档 `11_0`、来源 `env RK_UMD_FL111=0` |
| 测试开关 | `RK_UMD_FL11=1` | `-cs`、`-uav`、`-pipe`、`-rep -fmt -f111 -fl 11_1`、`-opt -fl 11_1`、`-tess` | 前三项 `fail=0`、`fl=11_0`，等级行不低于 `11_0`；11_1 组 `fail=0`、`fl=11_1`，等级行不低于 `11_1`；`-opt` 那轮同样 `fail=0`、`fl=11_1`，SKIP 一律判失败；`-tess` 同缺省轮 |

`-tess` 现在判 `fail=0`、`skip=0`，没有白名单。六项曾有的已知失败（`tess_domain_so`、`tess_cull`、`tess_raster`、`tess_primid`、`tess_inst`、`tess_indirect`）在 30.0.1108.649 起全部通过：见 [tess-gs-so 的验证记录](../../../d3d11/tessellation/tess-gs-so/testing.md)，ARM64 与 x64 都是 pass=14 fail=0，30.0.1205.251 三个架构是 `RESULT pass=14 fail=0 skip=0`。任何失败项都判失败并写出项名。SKIP 一律判失败：没有验证到的项不能算通过。

档位行与等级行的行样：

```
GetCaps: fl level: highest 11_1 (3) (source default, precheck 11_1, test switch off)
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)
```

- 档位行（`GetCaps`）报最高档与起作用的那一处；等级行（`CreateDevice`）每建一次设备写一次，写等级名、数值、`Flags` 与来源。来源串取自 `UmdPolicy.h` 的 `FlLevelCapSourceName`：`default`、`env RK_UMD_FL11=0`、`env RK_UMD_FL111=0`、固定路径与 DLL 同目录的关闭文件、`env RK_UMD_FL11=1 (test switch)`。
- 等级行写运行时按 `Flags` 选中的 DDI 设备档，与探针请求的应用可见等级不一定相同：电脑实测测试开关开着时，探针请求 11_0 的那几轮等级行仍是 11_1。因此判据只要求等级行不低于请求的等级，档位与来源另判。
- 旧的 `d3d11: runtime accepted the D3D11.1 DDI device (FL 10_1)` 一行仍按 10.1 设备写，不用于判档。
- 判据在 `Get-Fl11LevelRowFacts`、`Get-Fl11LevelSourceVerdict`、`Get-Fl11ProbeVerdict`、`Get-Fl11TessVerdict`（纯函数，电脑上单测）。三架构的探针由 `tools/build.ps1` 打进包：ARM64 在包根，x64 与 x86 在 `probe-x64\` 与 `probe-x86\`。上板时 ARM64 版由这一步运行，x64 与 x86 版手工各运行一次。

## 显存换出时的分配对象判据（T4b-2f）

普通 `kmtprobe alloc`（含 `-Evict`）按调用进程的增量判平衡，不判整块适配器的增量。

| 输出 | 判据 |
|---|---|
| `step=objects` | `proc_created == proc_destroyed` 且 `proc_opened == proc_closed` 时 PASS；否则 FAIL。本进程没有 `freed` 计数，不用适配器的 `freed` 代替 |
| `step=adapter_objects` | 保留适配器的建、毁、释放、打开、关闭等增量，只记 INFO |
| `step=other_process_alloc` | 适配器与本进程的四项建毁开关增量不同时记 INFO，说明其它进程在同一窗口改变了分配对象 |
| `step=ddi_calls` | 普通运行只记 INFO。`-Procs` 仍按原规则判 WARN 或 FAIL |

`-Procs` 是例外：父进程的本进程计数不含子进程活动，因此 `step=objects` 仍判适配器的 `created == destroyed == freed` 与 `opened == closed`。详细输出与自测见 [内核测试工具 › alloc 的分配对象判据](../kmt-tools/README.md#alloc%20的分配对象判据)。

旧判据曾把 dwm 的活动计入探针窗口。两组开发板差值分别为 `25/23` 与反向 `9/25`，探针自己的调用仍平衡。

## 桌面有 GPU 活动时的挂死测试

`T4b-3g`、`T4b-3i` 与旁观者一步本来依赖 VidSch 判超时。GPU 显示上 dwm 在 Mali 上合成；另一个程序（任务管理器、浏览器）也在提交时，VidSch 会不停抢占挂死的组。每次完成的抢占都算节点有进展，`TdrDelay` 重新计时，因此 10 s 内可能看不到 TDR。系统规则见 [TDR 与引擎复位 › 进展与抢占](../../../external/dxgkrnl/tdr.md#进展与抢占)，驱动的应答见 [TDR 复位与重启 › 桌面在 GPU 上合成时的抢占](../../../kmd/recovery/tdr/platform.md#5.%20桌面在%20GPU%20上合成时的抢占)。

驱动自己有第二道：组的队列都在等外部（`SYNC_WAIT`、没有 scoreboard）、同组没有能运行的队列时，5 s 作业超时到点杀组。桌面有活动时由它收尾，没有超时恢复。

| 情形 | 判据 |
|---|---|
| 旧路径（已退役，dwm 退出 GPU） | 不变：`SMOKE-18 PASS step=hang_observed`，`wait_ms` 约 2 s；`T4b-6` 不加新步骤 |
| GPU 显示、桌面静止 | 不变：同上（系统 2 s 的超时仍先到，作业超时是 5 s） |
| GPU 显示、桌面有活动、有超时恢复 | 不改：`SMOKE-18 PASS step=hang_observed`，与旧路径同判 |
| GPU 显示、桌面有活动、作业超时收尾 | `SMOKE-18 PASS step=job_timeout_observed`（`wait_ms >= 1 s`，`0xE01` 的 `reset_engine` / `reset_from_timeout` / `restart_from_timeout` / `collect_dbg_info` 没增加，`device_removed=1`：杀组已上报，系统把这台设备置错），且驱动日志里有 `sched: job timeout: group … waited … ms, deadline …; killing the group` → PASS，备注"作业超时收尾" |
| GPU 显示、桌面有活动、两者都没有 | `SMOKE-18 INFO step=tdr_not_seen`，或 `job_timeout_observed` 但驱动日志没有杀组行，或 `SMOKE-18 FAIL step=job_timeout_unreported`（作业超时杀了组但设备没被置错：杀组没有上报）→ FAIL |

- `T4b-3` 从 `SMOKE-18 PASS step=job_timeout_observed` 认轮次（`Test-JobTimeoutRound`）；只在 GPU 显示上记。
- `T4b-3` 单步只按 `kmtsmoke` 判 PASS；杀组行在 `T4b-6` 判。总 `RESULT` 要两者齐才 PASS，因此 `T4b-3` 先显示 PASS 不代表该轮已通过。
- `T4b-6` 的 `Get-LogJudge` 按轮次少算：`sched: pre-reset (reason 8)`、`E tdr: ResetFromTimeout`（开关关）、`tdr: ResetEngine node 0: done` 与逐组 `culprit`（开关开）各少一次；3i 少一次时无辜组期望也从 3 降到 0。另加一条 `log: job-timeout group kills`：杀组行数不少于轮次数，少了判失败。
- `T4b-4d` 的单引擎复位 INFO 期望也从 `+2` 减去 3g/3i 里作业超时收尾的轮次数。
- 判据只看 `SMOKE-18` 的 PASS 与否，以及驱动日志的那一行；`tdr_not_seen` 不是作业超时，不能当 PASS。
- 运行 `T4b-3g`/`T4b-3i` 前确认没有额外的 GPU 活跃程序（任务管理器、浏览器）。`T4b-R1` 只核对持有用户态驱动的进程，覆盖不到这一步。
- `job_timeout_observed` 之后进程能正常退出（fence 带错退役，`DestroyContext` 不再等）；`tdr_not_seen` 之后仍会停在 `D3DKMTDestroyContext`，强杀后也要数分钟，脚本按既有 120 s 超时处理。
- `T4b-3m` 的旁观者一步在 `T4b-6` 窗口之后运行，开关关时仍按整卡复位的预期判；作业超时收尾只针对 3g/3i。

## Vulkan 硬件呈现的判据（V11、V11b）

加 `-Session1` 时，回归在会话 1 运行 `vkswap` 两次，判 Vulkan 的呈现走的是硬件路径。不加 `-Session1` 时这两步不运行，其余步骤与判定不变。

| 步骤 | 命令 | 判据 | 只记录 |
|---|---|---|---|
| V11 | `<Package>\vulkan\vkswap.exe -show -frames 300 -size 1920x1080`，工作目录 `<Package>\vulkan` | 退出码 0；有 `RESULT pass` 行；设备级选路行是 `wsi: device: present path d3d11`；没有 `wsi: swapchain:` 行；没有 `wsi: present:` 行；`fps` 不低于 55 | `fps`、`cpu_per_frame_ms`、`d3d11=`、`dcomp=` |
| V11b | 同一条命令，进程环境加 `MESA_VK_WSI_DEBUG=sw` | 退出码 0；有 `RESULT pass` 行；设备级选路行写 `wsi: device: present path software, reason: MESA_VK_WSI_DEBUG=sw forces the software path` | 同上 |

- 判据写在纯函数 `Get-VkswapPresentVerdict`：输入程序输出全文、退出码与档位，输出 PASS/FAIL 与原因，调用点不另加条件。
- 不判 `d3d11=`、`dcomp=`：它们只表示进程里加载了这两个 DLL。WSI 试过硬件路径又退回软件路径时也是 `yes`。
- 选路日志按"行内含 `wsi: `"匹配，不锚行首：WSI 写在标准错误，可能与程序自己的行拼在同一行，开发板上原文是 `[    96.621 ms] vkCreateSwapchainKHR   wsi: device: …`。
- 计划任务的 `cmd` 行用 `2>&1` 把标准错误收进输出文件，因此选路日志取得到，不用另找日志。`MESA_VK_WSI_DEBUG=sw` 用 `set` 设在与 exe 同一条命令行上，退出码仍是 exe 的。
- 两类行出现即判失败：任何含 `wsi: swapchain: ` 的行（例如 `wsi: swapchain: present path software, reason: …`）说明硬件路径建链失败；每帧失败行 `wsi: present: <原因>, result 0x…` 说明这一帧没交出去。改尺寸那一行（`wsi: present: the window client area is …`，返回 `VK_SUBOPTIMAL_KHR`）也按失败判。
- 两档都用 `-Session1` 已有的会话 1 机制（一次性计划任务、Principal = 控制台用户、90 s 上限），不另写计划任务代码，也不另加超时。
- V10 的 note 另摘 zink 那次的 WSI 选路行，只记录不判。
- 判不过时摘要行写出缺的那一项与原文片段，例如 `missing: exit 0, RESULT pass, fps >= 55, no wsi: swapchain fallback; got: …`。

对照的开发板原文：

| 情形 | 关键行 |
|---|---|
| 硬件路径走通 | `wsi: device: present path d3d11, reason: none …`、`fps=59.87 cpu_per_frame_ms=0.530` |
| 强制软件路径 | `… reason: MESA_VK_WSI_DEBUG=sw forces the software path …`、`fps=83.23 cpu_per_frame_ms=9.688 d3d11=no dcomp=no` |
| 设备级就是软件路径 | `… reason: the Vulkan driver does not import D3D11 shared textures …` |
| 链级退回 | `wsi: swapchain: present path software, reason: importing the NT handle into Vulkan failed …` |

## D3D11 窗口交帧的判据（V12）

加 `-Session1` 时，回归在会话 1 运行一次 `d3d11probe -window 60 2`，判传统窗口程序（BitBlt 模型交换链）的帧由 GPU 交帧，不再读回 CPU 用 GDI 画。不加 `-Session1` 时不运行；mcdm 变体或包里没有探针时记 INFO skipped。

| 项 | 判据 |
|---|---|
| 探针输出 | 退出码 0；`RESULT` 行 `fail=0`。`window_frames` 这一项已含整屏取点：最后一帧之后屏上左上 1/4 中心是三角色、右下 1/4 中心是清屏色（±4） |
| 用户态日志 | 探针自己的 `C:\rock5t\tmp\d3d10umd-<pid>.log` 至少一条 `Present … path=gpu_copy_present_cb`；没有 `path=gdi_readback` |

- 命令是 `<Package>\probe-x86\d3d11probe.exe -window 60 2`，工作目录是探针所在目录。屏上取点要交互桌面，因此在会话 1 运行。60 帧、2 s 保持，远低于计划任务的 90 s 上限。
- 探针的日志只取本次运行的段落。用户态驱动按 pid 追加日志，同 pid 复用时旧进程的段落仍留在文件中，因此不按第一行或最后一段认。段落头 `=== log start:` 的 `tick` 不小于启动探针之前取得的 `[Environment]::TickCount64` 时，该段落属于本次运行；段落头没有 `tick` 的旧格式按 `=== log start:` 的本地时间与启动时刻比较。计划任务不给进程号，因此不按 pid 拼路径。取段在纯函数 `Get-UmdLogSection`，与拒绝名单等其余读用户态驱动日志的步骤共用；没有本次运行的段落时，`Get-UmdLogMissNote` 写出文件名、段落数与最后一个段落的 `tick`。
- 判定写在纯函数 `Get-WindowPresentVerdict`：输入探针输出全文、UMD 日志全文与退出码，输出 PASS/FAIL 与原因，调用点不另加条件。不通过时 Note 写缺的那一项与原文，例如 `missing: UMD path=gpu_copy_present_cb; got: UMD routes: gdi_readback`。
- `path=gdi_readback` 任意一条都判失败：它说明 BitBlt 模型的帧还在读回 CPU，新路线没有全程生效。
- 路线名的原文来自用户态驱动的 `PresentRouteName`：新路线 `gpu_copy_present_cb`，旧的 GDI 读回路线 `gdi_readback`。
- 回退：在板上放 `C:\rock5t\rk_umd_bltgpu_off.txt` 后重开程序，路线回到 `gdi_readback`，这一步按设计判失败。回归不开这个开关。
- 用户态驱动还不选 GPU 交帧的旧驱动包运行 `-Session1` 时 V12 判失败：路线是 `gdi_readback`，不是 INFO。这是判据的设计行为，不是新代码坏了，与 V11 在旧包上判失败同一口径。
- V12 依赖会话 1 的控制台用户能写 `C:\rock5t\tmp`。写不进去时用户态驱动静默不建日志（`Debug.cpp` 的日志初始化），V12 只能报 `not found` 判失败。
- 电脑上的单测用屏上取点行与开发板原文回放：`RESULT` 与 UMD 日志的 `Present` 行字段取开发板原文，旧路线的 `path=gdi_readback` 判失败；缺日志、非 0 退出码、`fail=1`、缺 `RESULT` 行各判失败。

板上要得到的原文：

```
    window: screen pixels after DWM composition(tri want ~0,255,153 bg want ~255,0,77, tol 4) screen px tri(480,270) = 0,255,153; bg(1440,810) = 255,0,76 ok
TEST window_frames  PASS
RESULT pass=7 fail=0 exit=0 fl=10_1 adapter="RK3588 Mali-G610 GPU (WDDM render-only)"
```

```
    umd: Present #1: hSurface=… srcSub=0 hDst=0000000000000000 dstSub=0 Flags=0x1 FlipInterval=0 pDXGIContext=yes path=gpu_copy_present_cb src=0x8/0xa0
```

## D3D11 应用让出与收回的判据（V13）

加 `-Session1` 时，回归运行一次 `d3d11probe -offer`（无压力），判应用的显存让出与收回。判据是退出码 0、两个基本项都返回 `S_OK` 且读回一致、用户态日志有让出资源的汇总行。这一步是只读判据，不改开发板状态。不加 `-Session1` 时不运行；mcdm 变体或包里没有探针时记 INFO skipped。

| 项 | 判据 |
|---|---|
| 退出码 | 0 |
| `offer2_basic` | `offer=0x00000000`、`reclaim=0x00000000`、`readback=match` |
| `offer1_basic` | `offer=0x00000000`、`reclaim=0x00000000`、`readback=match` |
| 用户态日志 | 探针自己的 `C:\rock5t\tmp\d3d10umd-<pid>.log` 至少一条 `OfferResources #<n>: Priority=<p> offered=<n> refused=<n> unresolved=<n> bos=<n> Resources=<n>` |

- 命令是 `<Package>\probe-x86\d3d11probe.exe -offer`。这一步不需要交互桌面，因此在会话 0 运行。日志按探针的进程号从 `C:\rock5t\tmp` 取。同 pid 的下一次运行会往同一份日志追加，因此只把最后一个探针段交给判据。
- `offer2_basic` 走 `IDXGIDevice2` 的 `OfferResources` / `ReclaimResources`，`offer1_basic` 走 `IDXGIDevice4` 的同名 `…1` 接口。开发板实测：板上无压力那次两者都是 `offer=0x00000000 reclaim=0x00000000`、`readback=match`。
- 让出行由 D3D 用户态驱动打印，不是探针自己的输出。`offered` 是全部 BO 都让出的资源数，`refused` 是有 BO 没让出的资源数，`bos` 是交给资源级让出的 BO 块数。
- 只判上面四项。`offer2_mapped`、`offer2_immutable` 由运行时返回 `0x80070057`，`offer2_pressure` 在无压力时不运行，`offer1_decommit` 只记录：这些都不判。设备销毁时的让出统计 `offer stats at device destroy: …` 也不判。
- 放 `C:\rock5t\rk_umd_d3d11_off.txt` 时运行时不给 DXGI 1.2 表，应用让出到不了驱动。这一步这时只存档、记 INFO，不判失败，与 `T4b-2m` 的 `-d3d111` 同口径。
- 判定写在纯函数 `Get-D3d11OfferVerdict`：输入探针输出全文、退出码与探针的 UMD 日志全文，输出 PASS/FAIL 与原因。不通过时 Note 写 `missing: …` 与 `got: …`。

板上要得到的原文：

```
    offer2_basic     offer=0x00000000 reclaim=0x00000000 discarded=FALSE result=n/a           readback=match
    offer1_basic     offer=0x00000000 reclaim=0x00000000 discarded=n/a   result=ok            readback=match
```

```
OfferResources #1: Priority=1 offered=1 refused=0 unresolved=0 bos=1 Resources=1 hDevice=00000182EA161F80
```

- 探针两行的字段形状取自开发板原文。让出行的格式取自用户态驱动的 `DebugPrintf`。

## 致命错误遇到挂起的判据（V14）

加 `-Session1` 时，回归运行一次 `kmtsmoke -FatalPreempt`：上下文 0 交一条自调用 `CALL` 流，触发 CS 致命错误（异常 0x4a）；上下文 1 的阻塞长任务让 VidSch 发抢占请求。工具在提交肇事流之前先用驱动的测试钩子（`ENGINE_CTL` op 5，管理级 + Level 2）设 300 ms 推迟——不推迟时挂起请求每次都落在别的组上，开发板上 4 次都没相遇——压住的致命错误活到竞争组的挂起请求之后，两个请求落在同一个调度轮。判的是收尾：只终止出错的组、竞争组继续运行，没有单引擎复位也没有整卡复位。不加 `-Session1` 时不运行。

| 项 | 判据 |
|---|---|
| 退出码与末行 | 0；`RESULT PASS mode=fatalpreempt` |
| `fatal_defer` | 有 `step=fatal_defer armed_ms=<n> nt=0x00000000…`（测试钩子设成；设失败工具记 FAIL 退出 1） |
| `fatal_summary` | `device_alive=1`、`drained == blockers`（竞争组的每个包都完成）、`post_ok=1`（放行后再交一条正常流也完成），这三项看竞争上下文所在的设备；`culprit_removed=1`（肇事上下文单独一个设备，杀组上报之后系统把它置错）。汇总行没有 `culprit_removed` 的旧工具输出判失败：旧工具让两个上下文共用一个设备，杀组上报之后竞争组跟着被置错 |
| `fatal_ddi` | `reset_engine`、`reset_from_timeout`、`restart_from_timeout` 都是 `+0`；`preempt` 增量 `>= 1`（这一步 VidSch 真的发过抢占请求，0 = 没遇到） |
| KMD 窗口 | 有 `W sched: CS_FATAL group g CSG n deferred by the test hook (… ms)`（钩子真压住了致命错误）与 `W sched: CSG n suspend ended (…) with a pending fatal error on CS c (…)`（挂起等待结束时按致命错误收尾）；没有 `E reset: CSG ack timeout`、`W sched: pre-reset (reason …)` 与 `E tdr: ResetFromTimeout` |

- 命令是 `<Package>\kmtsmoke-arm64.exe -FatalPreempt`。这个模式不需要交互桌面，因此在会话 0 运行（与 V13 同一种形态）；`-Session1` 只是把它归在那一组额外覆盖里。
- KMD 窗口在运行之前取日志长度，运行完成用 `Get-LogWindow` 取到 `fatalpreempt-kernel-window-V14.txt`。窗口不完整（驱动没落盘、环形缓冲被覆盖）时 KMD 那一行只记 INFO，判据仍按工具输出，与 `T4b-6` 的口径一致。
- `fatal_ddi` 的 `preempt=+0` 说明 VidSch 没发抢占请求，这一步没造出现场：判失败，Note 写 `rerun`。KMD 窗口里没有 `deferred by the test hook`（旧驱动或旧工具，钩子没压住致命错误）或没有那条 `suspend ended … pending fatal error` 行（没遇到，或遇到了但没收尾——推迟到时会看到 `deferral expired without a suspend`）时也判失败并写 `rerun`。
- 判定写在纯函数 `Get-FatalPreemptVerdict`：输入工具输出全文、退出码、KMD 窗口全文与窗口是否完整，输出 PASS/FAIL 与原因。不通过时 Note 写 `missing: …` 与 `got: …`。
- 这一步不改开发板状态：上下文与分配由工具自己建、自己销毁，判据不启用也不重启任何设备。引擎被判死时会升级整卡复位，V14 判失败。

板上要得到的原文（钩子版工具）：

```
SMOKE-44 INFO step=fatal_defer armed_ms=300 nt=0x00000000(SUCCESS) note=ENGINE_CTL op 5 (admin, Level 2): …
SMOKE-44 INFO step=fatal_ddi ddi{preempt=+1 reset_engine=+0 reset_from_timeout=+0 restart_from_timeout=+0 destroy_context=+1} preempt_in_window=1 note=…
SMOKE-44 PASS step=fatal_summary fatal_nt=0x00000000 device_alive=1 blockers=4 drained=4 post_ok=1 verdict=1 note=…
RESULT PASS mode=fatalpreempt fails=0 note=the device and the competing group survived the CS fatal
```

```
[  102.xxx] I engine_ctl: DEFER_FATAL armed 300 ms: the next CS fatal read by the scheduler thread is held up to 300 ms (one shot)
[  102.xxx] W sched: CS_FATAL group 4099 CSG 2 deferred by the test hook (300 ms)
[  102.xxx] W sched: CSG 2 suspend ended (group 4099, 0xc00000b5 acked 00000000 state 1, 114238 us) with a pending fatal error on CS 0 (exception 0x4a data 0x0 info 0x800000010050): fatal finish this CSG only, treat it as yielded
```

## 电源循环的判据（V15）

加 `-Session1` 时，回归运行一次 `kmtsmoke -powercycle 3`：工具起一个线程提交 24 B 的命令流作业（两次提交之间隔 50 ms），主线程每 2 s 发一次[电源循环 Escape 0x813](../../../kmd/hibernate/power-cycle-test/README.md)，共 3 轮。判的是温路径在程序自己提交作业的过程中能把 GPU 断电再上电，而设备、同步对象与作业结果都不出问题。不加 `-Session1` 时不运行。

这一步改开发板状态，而且改的是服务键：`Parameters\PowerCycleTest` 只在 `StartDevice` 读一次，因此顺序固定为"写 1 → 重启 GPU 设备 → 运行工具 → 删开关 → 再重启一次 GPU 设备"。收尾这次重启有两个用处：让 `StartDevice` 读到开关已删（之后 `0x813` 回到拒绝），以及用它的 `StopDevice` 把日志环写进文件，给 KMD 窗口一个终点。开关在任何结局都删掉（含异常与失败路径），删完还要确认键上已经没有这个值，否则打印一行提醒。装包之后的 `start device:` 行会重新变成 `power cycle test 0`。

| 项 | 判据 |
|---|---|
| 退出码与末行 | 0；`RESULT pass=3 fail=0 exit=0` |
| 每轮结果 | 3 行 `TEST powercycle 1..3 PASS`，没有 `FAIL` 行；轮号 1、2、3 齐 |
| 断电确实发生 | 每行 `hw=5/3`（断电后 `OFF_KEPT`、重启后 `FW_RUNNING`）；`groups=<n>/0` 且 n >= 1（提交线程的组被保留） |
| 每轮的温路径 | 恰 3 行 `escape POWER_CYCLE done: mode warm`，每行两处 `status 0x00000000` 且一处 `0 terminated` |
| 温重启走完 | 恰 3 行 `power cycle: warm resume: GPU up` |
| 没有退回冷路径 | 窗口里没有 `escape POWER_CYCLE done: mode cold`、`warm suspend FAILED`（温断电失败，退回冷拆除）、`D3: warm path not taken`（选路没选中温断电，直接冷拆除）、`reclaiming the kept memory before the cold bringup`（温重启失败或走不了温重启）、`kept memory released`（收回保留的内存）；出现任一行即判失败，Note 写 `no cold-path line` 与第一行原文。温断电失败与收回保留内存这两种情形按驱动现行的行判 FAIL，不再看不出。`D3: cold teardown` 不算：冷模式与 `WarmPower` 为 0 的正常 D3 每次都写这一行，温断电失败时已有 `warm suspend FAILED` |
| 日志环没溢出 | 窗口里没有 `log bytes overwritten`；有就判失败，原因写 `kernel log ring overflowed` |
| E 行 | 窗口里没有 `E` 行（本步骤白名单为空：窗口是"重启设备 + 3 轮电源循环 + 收尾重启"） |
| 开关被读到 | `start device: power cycle test 1` 有没有出现只记 INFO（它证明 `StartDevice` 读到了开关） |

- 命令是 `<Package>\kmtsmoke-arm64.exe -powercycle 3`。这个模式不需要交互桌面，在会话 0 运行（与 V13、V14 同一种形态）；`-Session1` 只是把它归在那一组额外覆盖里。
- KMD 窗口从探针开始前记的日志长度起。探针运行完成、删掉开关之后再重启一次 GPU 设备，窗口取到这次停设备的计数块为止。这样窗口里有探针前那次重启与收尾这次的两块停设备块，`Find-StopBlockEnd` 取第二块。窗口因别的原因不完整（驱动没落盘、文件不在）时 KMD 那几项只记 INFO，判据仍按工具输出，与 `T4b-6`、V14 的口径一致；只有溢出行是例外，见上表。
- 判定写在纯函数 `Get-PowerCycleVerdict`：输入工具输出全文、退出码、轮数、KMD 窗口全文与窗口是否完整，输出 PASS/FAIL 与原因。不通过时 Note 写 `missing: …` 与 `got: …`。开关不是 1 时这一步判不出（INFO），因为那时 `0x813` 每轮都拒绝，`TEST` 行全是 FAIL。
- 溢出不按"窗口不完整"退 INFO：判定函数自己看 `log bytes overwritten` 这一行，有就判失败。理由：溢出时无法确定哪一轮的行被丢掉。
- 每轮的细节（`seq`、`completed`、`data`、`groups`、`hw`、`alive`）在 `TEST` 行里，字段含义见[内核测试工具 › 电源循环](../kmt-tools/README.md#电源循环（-powercycle%20/%20-coldcycle）)。`note` 里的失败项逐项对应一条判据：`submit_failed` = 温断电期间提交被拒；`issued_seq_not_completed` = 已发的序号没等到；`data_mismatch` = 数据页与已完成数不符；`device_removed` = `0xE01` 取不到；`hw_not_off_kept` = 断电后不是 `OFF_KEPT`（电没断，`hw=3/3` 这种伪成功）；`groups_not_suspended` = 没有组被保留；`groups_terminated` = 温模式终止了组。
- 这一步的失败多半是温路径的缺陷（挂起期间提交被拒、恢复后 fence 不再前进、组被误终止），按 `note` 与 KMD 窗口里的 `escape POWER_CYCLE …` 行定位。设备被整卡复位时 `alive=0`，随后各步会以 `DEVICE_REMOVED` 失败。
- 冷模式（`kmtsmoke -coldcycle`）不在回归里，按[开发板判据](../../../kmd/hibernate/power-cycle-test/testing.md#开发板测试)单独运行；它的判据是"设备不消失、组全终止、旧上下文失效或需要重建、新上下文与新的同步对象能提交"，不是"设备移除后重建"——驱动不删自己的设备对象。

板上原文（工具三轮都 PASS，判 FAIL 出在窗口取早了）：

```
TEST powercycle 1 PASS mode=warm seq=22984 completed=22984 data=22984 groups=4/0 status=0x00000000 step=0 hw=5/3 alive=1 errors=0 nonmono=0 ms=250
TEST powercycle 2 PASS mode=warm seq=39808 completed=39808 data=39808 groups=1/0 status=0x00000000 step=0 hw=5/3 alive=1 errors=0 nonmono=0 ms=234
TEST powercycle 3 PASS mode=warm seq=54246 completed=54246 data=54246 groups=1/0 status=0x00000000 step=0 hw=5/3 alive=1 errors=0 nonmono=0 ms=219
RESULT pass=3 fail=0 exit=0
```

窗口改到收尾重启之后，板上完整内核日志 `rk3588gpu-kernel.log` 里的温路径原文是这样（第 3 轮；第 1、2 轮的行被日志环溢出丢掉了，溢出原因与算法见 [reference.md › 工具输出](../../../kmd/hibernate/power-cycle-test/reference.md#工具输出)）：

```
[  969.938872] I power cycle: warm suspend: HwState FW_RUNNING, power path 1, 0 render files
[  969.939181] I power cycle: step 1/4 engine suspended: 4 group(s) kept, 3 AS slot(s) unbound, HwState FW_RUNNING
[  969.986770] I power cycle: step 2/4 MCU halted, caches flushed, AS0 off: HwState FW_LOADED
[  969.986786] I power cycle: step 3/4 L2 off: HwState FW_LOADED
[  969.986799] I power cycle: step 4/4 GPU power off, HwState OFF_KEPT (power off, memory kept: firmware sections, AS0 page tables, pool and the image copy), PMU 290=ffff8001
[  970.098653] I power cycle: warm resume: HwState OFF_KEPT, engine 4, 4 group(s) kept, 3 VM(s) unbound
[  974.095693] I fw: warm restart: done, HwState FW_RUNNING, MCU_STATUS 1
[  974.095723] I power cycle: warm resume: GPU up, firmware sections reloaded, MCU running (HwState FW_RUNNING)
[  974.095746] I escape POWER_CYCLE done: mode warm, suspend 20229 us (status 0x00000000), off 104091 us, resume 31459 us (status 0x00000000), 1 group(s) suspended, 0 terminated, HwState FW_RUNNING
```

- 前缀是 `power cycle`，不是 `power D3`；也没有 `power D0: warm resume OK`。Escape 的温模式与 D3、D0 共用同一对函数，前缀取自调用者传的 `Why`，见 [reference.md › 温路径与 D3、D0 的关系](../../../kmd/hibernate/power-cycle-test/reference.md#温路径与%20D3、D0%20的关系)。

## D3D9 清屏读回的判据（V16）

加 `-Session1` 时，回归在会话 1 运行一次 `d3d9probe -clear`，判 D3D9 运行时能在本 GPU 上建成硬件（HAL）设备、清成红色、`Present` 并把帧读回。不加 `-Session1` 时不运行；包里与 `<GpuRoot>\tools\` 都没有 `d3d9probe`、或 mcdm 变体（D3D9 的 HAL 设备要 Display 类适配器）时整步记 INFO 跳过。

| 项 | 判据 |
|---|---|
| 退出码 | 0 |
| `RESULT` 行 | 末行 `fail=0`：探针自己的判据全过，`clear_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功）与 `clear_present`（`BeginScene`/`Clear`/`EndScene`/`Present` 都成功）在内 |
| 读回 | `TEST clear_red PASS`：`GetRenderTargetData` 拷到系统内存表面逐像素全红。失败时探针在 `clear_red:` 行打首个坏像素坐标与取值，判定函数把这一行摘进 Note |

- 命令是 `<Package>\d3d9probe.exe -clear`（也认 `<GpuRoot>\tools\d3d9probe.exe`）。可见窗口与读回前的约 2 秒保持要交互桌面，因此在会话 1 经一次性计划任务运行，与 V9～V12 同一套机制；保持加读回远低于计划任务的 90 s 上限。
- 探针进程由计划任务 cmd 行上的 `set RK_UMD_ALLOW=d3d9probe.exe` 放行。进程门现行是缺省放行＋拒绝名单（`UmdPolicy.h` 的 `EvaluateDeny`），旧允许名单里的放行条目不再起作用，探针按缺省放行通过；保留这一设置，使同一命令行在旧驱动包上仍能放行。`set` 与 exe 在同一条 cmd 行上，退出码仍是 exe 的，与 V11b 设 `MESA_VK_WSI_DEBUG=sw` 同法。
- 判定写在纯函数 `Get-D3d9ClearVerdict`：输入探针输出全文与退出码（从 `WGLTRI_EXIT_` 行取），输出 PASS/FAIL 与原因。不通过时 Note 写 `missing: …` 与 `got: …`，原文摘自 `RESULT` 行、`TEST clear_red` 行与 `clear_red:` 读回行。开头的 `session=` 与 `RESULT` 行里的 `mode=` 只记录不判。
- 读回的比对由探针自己做（`clear_red` 逐像素比对 X8R8G8B8/A8R8G8B8，判据表见 [d3d9probe › 判据](../graphics-probes/README.md#d3d9probe)），回归判它的 `TEST` 行。
- 旧驱动包（D3D 用户态驱动不导出 `OpenAdapter`）上这一步判失败：D3D9 运行时取不到 `OpenAdapter` 就返回 `E_FAIL`，`Direct3DCreate9Ex` 给不出对象，`TEST runtime FAIL`、后面的项打 SKIP、`RESULT` 行 `fail=1`。这是判据的设计行为，与 V11、V12 在旧包上判失败同一口径。

板上要得到的原文（行的形状取自探针源码与电脑上 `-warp -clear` 的原文；板上 `mode=` 应是 `default`、`session=1`）：

```
TEST clear_window  PASS hr=0x00000000
  clear: BeginScene/Clear/EndScene/Present hr=0x00000000/0x00000000/0x00000000/0x00000000 color=0x00ff0000
TEST clear_present PASS hr=0x00000000
  clear_red: 256x256 format=0x00000016 match=yes
TEST clear_red     PASS
RESULT pass=7 fail=0 exit=0 mode=default adapters=1
```

## D3D9 状态与查询的判据（V17、V18）

加 `-Session1` 时，回归在会话 1 运行完成清屏读回（V16）后接着运行 `d3d9probe -states`（V17）与 `d3d9probe -query`（V18）。`-states` 的十七相与 `-query` 的六项查询都由探针自己在相内读回比对，回归只判它自己的结论，不逐相解析。不加 `-Session1` 时不运行；包里与 `<GpuRoot>\tools\` 都没有 `d3d9probe`、或 mcdm 变体（D3D9 的 HAL 设备要 Display 类适配器）时两步都记 INFO 跳过。

| 步骤 | 命令 | 判据 |
|---|---|---|
| V17 | `<Package>\d3d9probe.exe -states` | 退出码 0；末行 `RESULT` 行 `fail=0`。某相 SKIP（例如 D24S8 无法创建时的双面模板相）不影响 `fail`，`pass=` 计数会少 |
| V18 | `<Package>\d3d9probe.exe -query` | 退出码 0；末行 `RESULT` 行 `fail=0`。六项查询是事件完成、两个遮挡计数、两个时间戳与时间戳频率 |

- 命令也认 `<GpuRoot>\tools\d3d9probe.exe`；两步都在会话 1 经一次性计划任务运行，与 V16 同一套机制，cmd 行上设 `RK_UMD_ALLOW=d3d9probe.exe`。
- `-states` 十七相各保持约 1.1 秒，加对象建毁与读回约 20 秒；`-query` 约 2 秒。两者都远低于计划任务的 90 s 上限。
- 判定写在纯函数 `Get-D3d9FailZeroVerdict`：输入探针输出全文、退出码（从 `WGLTRI_EXIT_` 行取）、步骤号与子命令，输出 PASS/FAIL 与原因。不通过时 Note 写 `missing: …` 与 `got: …`，原文摘自 `RESULT` 行与第一个 FAIL 的 `TEST` 行。`pass=` 与 `mode=` 只记录不判。
- 探针自己的判据见 [d3d9probe › 判据](../graphics-probes/README.md#d3d9probe)：`-states` 是 `st_read1～17`，`-query` 是 `q_queries`、`q_event`、`q_occl`、`q_occl_zero`、`q_ts_inc`、`q_ts_freq`、`q_read`。回归判它的 `RESULT` 行。
- 旧驱动包（D3D 用户态驱动不导出 `OpenAdapter`）上这两步判失败，`TEST runtime FAIL`、后面的项打 SKIP、`RESULT` 行 `fail=1`。行为与 V16 相同。
- 电脑上 x64 `-warp -states` 是 `RESULT pass=42 fail=0`，`-warp -query` 是 `RESULT pass=11 fail=0`（`q_ts_freq` 在 `-warp` 下 SKIP，板上应 PASS）。

板上要得到的原文（形状取自电脑上 `-warp` 的原文；板上 `mode=` 应是 `default`、`session=1`）：

```
  st_read[0] alpha: (128,100) got=0x0000ff00 want=0x0000ff00 (128,170) got=0x00404040 want=0x00404040 match=yes
TEST st_read1      PASS
  ...
  st_read[16] vertextex: (128,145) got=0x00ffff00 want=0x00ffff00 match=yes
TEST st_read17     PASS
RESULT pass=40 fail=0 exit=0 mode=default adapters=1

  q_event: GetData(NULL,0,flush) complete after 0 ms hr=0x00000000; GetData(dw,4,0) hr=0x00000000 dw=0x1
TEST q_event       PASS
  q_occl: count=5768 want=5824 tol=291 delta=-56 after 0 ms hr=0x00000000 ok
TEST q_occl        PASS
  q_occl_zero: count=0 want=0 after 0 ms hr=0x00000000
TEST q_occl_zero   PASS
  q_ts_freq: freq=…（约 1e9 的合理值）
TEST q_ts_freq     PASS
  q_ts_inc: ts1=… ts2=… delta=… ticks after 0 ms hr=0x00000000
TEST q_ts_inc      PASS
  q_read: in=(128,145) got=0x0000ff00 want=0x0000ff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST q_read        PASS
RESULT pass=10 fail=0 exit=0 mode=default adapters=1
```

## 系统 opengl32 的判据（V9、V9d）

V9 检查程序不经自带的 Mesa `opengl32.dll` 也能用上本项目的 ICD。`wgltri` 只把程序本身拷进一个干净目录：加 `-Session1` 时是 `C:\ProgramData\rk3588gpu-t4b-v9-s1-<时间戳>`，不加时（会话 0）是 `%TEMP%\rk3588gpu-v9-<时间戳>`。目录里没有 GL 的 DLL，GL 就走 `C:\Windows\System32\opengl32.dll`。ICD 由 dxgkrnl 从 HDC 所属适配器的软件键里回答。渲染器含 zink 即为 PASS。

| 步骤 | 运行位置 | 判据 |
|---|---|---|
| V9 | 会话 1，`C:\ProgramData` 下的干净目录，`wgltri -t 20000` | 末行 `RESULT` 的 `renderer="…"` 含 `zink`。退出码只记录 |
| V9 | 会话 0（不加 `-Session1`），`%TEMP%` 下的干净目录 | 只记录，不判：会话 0 的呈现不通 |
| V9d | 会话 1，同一个干净目录，`wgltri -diag` | 不判。Note 记 HDC 适配器类型与 `umopengl` 原文 |

- 判定写在纯函数 `Get-SystemGlVerdict`：输入程序输出全文与退出码，输出 PASS/FAIL 与原因，调用点不另加条件。
- 判不过时 Note 写 `missing: renderer zink; got: …`。`got:` 后面是渲染器的实际取值；没有 `RESULT` 行时写 `no RESULT line`。
- 会话 1 的目录不建在 `%TEMP%` 下。那一步的计划任务以控制台用户的令牌运行，且不提升；`%TEMP%` 是运行回归那个账号的 `C:\Users\<账号>\AppData\Local\Temp`，它的访问控制只给该账号、`SYSTEM` 与 `Administrators`，最后一项在未提升的令牌里不生效。控制台用户是另一个账号时读不进去，cmd 启动不了程序，输出文件里只有一行 `Access is denied.` 与退出码 5，探针一行都没有。控制台用户与运行回归的账号是同一个时不会出现这一层；两者不同时 V9 与 V9d 都是这个结果。`C:\ProgramData` 对 `BUILTIN\Users` 授 `(OI)(CI)RX`，任何交互用户都能穿行、读取与执行，拷入的 `wgltri.exe` 继承这一条。目录的取法在 `Get-Session1CleanDir`；没有 `C:\ProgramData` 时退回 `%PUBLIC%`，两个都没有时退回 `[IO.Path]::GetTempPath()`。最后一级正好退回这一层缺陷所在的目录（运行回归那个账号的 `C:\Users\<账号>\AppData\Local\Temp`）。它只在 `%ProgramData%` 与 `%PUBLIC%` 两个环境变量都不存在时才走到；正常的 Windows 安装上两者都在。会话 0 的 V9 在运行回归的账号自己的会话里运行，没有换用户，仍在 `%TEMP%` 下。
- 程序无法启动时输出文件里没有 `RESULT` 行：判定行在 `got: no RESULT line` 之后写 `first output line: '…'`，内容是输出文件的第一行，也就是 cmd 自己的原文。只看得到退出码时判不出是启动失败，还是探针运行到一半退出。
- V9 与 V9d 的判定行另写 `clean dir: …`，即那次运行用的目录；无法启动时先看这一处。
- 两处都不看 `-GlExpect`：那个开关判的是与 exe 同目录放着 Mesa `opengl32.dll` 的 V8 与 V10。
- 这条判据替代了"系统 opengl32 在本架构下恒 GDI Generic"的旧结论。旧结论的前提是 HDC 归 HDMI 显示驱动（只显示的适配器）。dxgkrnl 对它回空名与 `ver=0`。长期 GPU 显示上 HDC 归 GPU 适配器，值写在它的软件键上。
- HDC 适配器类型取 `-diag` 里 `hdc=match` 那行的 `type` 与四个能力位。四个位是 `R` 渲染、`D` 显示、`Sw` 软件、`Co` 只计算。`umopengl` 行按原样记入 Note，取 `hdc=match` 那行同一适配器编号的那条：`-diag` 的枚举包含只显示与只计算适配器，第一条 `umopengl` 常常是别的适配器的。没有同一编号的行时记第一条，并写 `(+N more)` 说明另有几条。上板时它应是 DriverStore 里的 `libgallium_wgl.dll`、`ver=2 flags=1`。这两项只记录不判。

对照的开发板原文：

| 情形 | 关键行 |
|---|---|
| 系统 opengl32 用上本项目的 ICD | `RESULT pass=5 fail=0 exit=0 renderer="zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))"` |
| 落到 GDI Generic（旧 KMDOD 架构、会话 1） | `RESULT pass=0 fail=0 exit=3 renderer="GDI Generic"` |
| 程序无法启动：控制台用户读不了干净目录 | `Access is denied.`、`WGLTRI_EXIT_5` 两行，没有 `RESULT` 行 |
| V9d：HDC 归只显示适配器，`umopengl` 空名 | `DIAG adapter=0 luid=00000000:003174d3 hdc=match nt-type=0x00000000 type=0x0000010a R=0 D=1 Sw=0 Co=0`、`DIAG adapter=0 umopengl: nt=0x00000000 name='' ver=0 flags=0x00000000` |

## 回归的 OpenCL 轮的判据

Vulkan 轮之后、`T4b-6` 重启设备之前运行一轮 OpenCL。它判的是注册值、系统自带的加载器与三份实体，不是单独一份 DLL。探针在包根的 `opencl\`，由 `tools/build.ps1` 从 OpenCL 包拷进去。

| 步骤号 | 运行什么 | 判据 | 存档 |
|---|---|---|---|
| `CMP-REG-ICD` | 读 GPU 适配器软件键（`DEVPKEY_Device_Driver` 指的 `Class` 子键）的 `OpenCLDriverName` 与 `OpenCLDriverNameWow` | 两个值都在，类型都是 `REG_MULTI_SZ`，数据是一条 `%13%` 全路径（在 `DriverStore\FileRepository\rk3588gpu.inf_` 目录下），文件存在 | `opencl-reg.txt` |
| `CMP-REG-ICD` | 同一步核 `C:\Windows\System32\OpenCL.dll` 与 `C:\Windows\SysWOW64\OpenCL.dll` | 两份都在。只核在不在，文件版本、产品版本与字节数记进存档 | `opencl-reg.txt` |
| `CMP-CTS-PROBE` | `clprobe-arm64.exe -icd <OpenCLDriverName 指的 RusticlOpenCL.dll>` | 末行 `RESULT` 的 `fail=0` | `clprobe-arm64-icd.txt` |
| `CMP-REG-ICD` | `clprobe-arm64.exe -loader` | `fail=0`，且平台恰好一个、名字是 `rusticl` | `clprobe-arm64-loader.txt` |
| `CMP-REG-ARCH` | `clprobe-x64.exe -loader` | `fail=0`，平台恰好一个 `rusticl`，模块行有 `RusticlOpenCL_x64.dll` | `clprobe-x64-loader.txt` |
| `CMP-REG-ARCH` | `clprobe-x86.exe -loader` | `fail=0`，平台恰好一个 `rusticl`，模块行有 `RusticlOpenCL_x86.dll` | `clprobe-x86-loader.txt` |

- 汇总表里 `CMP-REG-ICD` 记两行：注册值与系统加载器合为一步，`-loader` 那一步另算。
- 跳过：`-NoOpenCl` 时整轮记一条 INFO，原因写 `-NoOpenCl`。包根没有 `opencl\` 时整轮记 INFO 跳过，结果行写找的是哪个路径。单个探针不在包里时，那一步记 INFO 跳过，同样写路径。
- 只计算变体（`-Variant mcdm`）上 GPU 软件键没有这两个值：`rk3588gpu-mcdm.inf` 不写 `OpenCLDriverName` 与 `OpenCLDriverNameWow`，OpenCL 由安装脚本写的 Khronos 全局键注册。这时注册值一步记 INFO 并写原因，不判 FAIL；`CMP-CTS-PROBE` 没有可载入的路径，也记 INFO 跳过；两步 `-loader` 仍然判，因为三个架构都经 Khronos 键找到同一份垫片或实体。
- 注册值判不过时 `CMP-CTS-PROBE` 不一定跳过：只有 `OpenCLDriverName` 不在或它的数据为空时才记 INFO 跳过并写原因。值在而类型不是 `REG_MULTI_SZ`、路径不在 `%13%`、文件不在时，`CMP-REG-ICD` 判 FAIL，探针仍然用该路径运行，按 `fail=0` 判。

### 判读

- 只看探针标准输出的 `TEST`、`RESULT`、`platform[<n>] name=` 与 `module ` 行。标准错误另存进同一个存档文件，判读不受它影响。
- 标准错误的噪声是 `MESA: info: panfrost: BO cache fetch miss/put/hit …` 一类行，每运行一次几十行（开发板实测）。回归把标准输出与标准错误分开收，正是为了不把这些行当判据。
- `-icd` 那一步只判 `fail=0`，不判平台名：直连时实现只有一个。平台名只在 `-loader` 那两步判。
- 模块行判的是"这个位数的进程装的是哪一份实体"。x64 模拟进程经 ARM64X 垫片的 ARM64EC 视图装 `RusticlOpenCL_x64.dll`；32 位进程直接装 `RusticlOpenCL_x86.dll`，不经垫片。原生 ARM64 与 x64 模拟两个进程的名单含垫片 `RusticlOpenCL.dll`，32 位进程只有 `RusticlOpenCL_x86.dll`。取法与三个进程的名单见 [clprobe › 模块行](../../../compute/opencl-testing/clprobe/README.md#模块行)（`CMP-CTS-PROBE`）。

### 依据

- 值名：加载器按进程位宽选值名，64 位进程读 `OpenCLDriverName`，32 位进程读 `OpenCLDriverNameWow`。两条加载路径共用一个取值名的函数。
- 值类型：INF 的 `Gpu_Software_AddReg` 写 `0x00010000`，即 `REG_MULTI_SZ`（`driver/rk3588gpu.inf`）。设备管理器与 D3DKMT 两条路都接受这个类型，别的类型跳过该设备，因此判据要求 `REG_MULTI_SZ`（[OpenCL 注册的设计](../../../compute/opencl-reg/icd/design.md) 的"加载器接受哪种值类型"）。
- 路径：`"%13%\RusticlOpenCL.dll"` 在安装时展开成 FileRepository 的全路径，因此判据是"在 `rk3588gpu.inf_` 目录下且文件存在"。
- 系统加载器：驱动包不带加载器，INF 也不往 `System32`、`SysWOW64` 复制文件，因此回归只核这两份在不在。开发板实测版本是 3.0.6.0：`System32` 那份机器类型 AA64（ARM64X）、169,472 字节，`SysWOW64` 那份 14C（x86）、66,560 字节。
- 子进程环境：每次运行探针前清掉 `OCL_ICD_FILENAMES` 与所有 `RUSTICL_*`，结果行写清掉几个变量。理由见[回归与实际程序 › 回归的 OpenCL 轮](../../../compute/opencl-testing/apps/README.md#回归的%20OpenCL%20轮)（`CMP-CTS-APPS`）。
- 内核日志：该轮的进程退出拆除会在 `T4b-6` 的窗口里留 `I pg … unlink` 与 `I pg … evict hook … idle group(s) suspended` 两类行，都是 `I`，不进 `T4b-6` 的 W 行判据。脱链时组还有在途作业，驱逐钩子行记 `W`，另有 `W sched: group … kept on CSG … after the reservation unlink` 行，两者前缀 `pg `、`sched: ` 都在 `T4b-6` 的 W 行白名单里（判法见[页表 › 排障](../../../kmd/memory/page-tables/troubleshooting.md)的"进程退出时的预留区脱链"）。
- 计划：`-DryRun` 的计划里多一段 `CL opencl round (steps CMP-REG-ICD / CMP-CTS-PROBE / CMP-REG-ARCH; after the vulkan round and before 6)`，下面列出四步与命令原文。`-NoOpenCl -DryRun` 只有一行 `CL opencl round skipped (-NoOpenCl)`，三个步骤号都不出现。

### 上板要得到的原文

三份探针的输出都以 `RESULT pass=6 fail=0 exit=0` 结尾。平台名是 `rusticl`（开发板实测）。模块行按程序打印的格式写：

```
   module C:\Windows\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\RusticlOpenCL.dll
   module C:\Windows\System32\DriverStore\FileRepository\rk3588gpu.inf_arm64_<哈希>\RusticlOpenCL_x64.dll
```

32 位进程只有一行，是同一目录的 `RusticlOpenCL_x86.dll`。

## 视频轮的判据（VID-TEST-APPS）

给 `-Video` 时，显示设备轮之后、汇总之前运行一轮硬件视频。它以子进程运行包根的 `vid-regress.ps1`，汇总表里只记一行，步骤号是 `VID-TEST-APPS`。

| 情形 | 记什么 |
|---|---|
| 不给 `-Video` | INFO `video round not requested (-Video not given)` |
| 包根没有 `vid-regress.ps1` | INFO `video round skipped (no vid-regress.ps1 in the package)`，结果行写找的路径 |
| 装包失败 | INFO `video round skipped (install failed)`（不给 `-Video` 时仍记"没有请求"那一行） |
| 运行了 | 退出码 0、没有超时、标准输出最后一个非空行以 `RESULT: PASS` 开头判 PASS，否则判 FAIL |

- 命令：`pwsh -NoProfile -File <Package>\vid-regress.ps1 -Package <Package> -GpuRoot <GpuRoot> -LogDir <-base 目录>\vid-regress`；`-VideoD3d12` 加 `-D3d12Video`，`-VideoHmft` 加 `-Hmft`。计划行打印的就是这条命令。
- 超时 1800 秒：视频回归全程预计 6～8 分钟，两个可选步各约 1 分钟。到时结束整个进程树，连同正在运行的探针，结果行写 `HUNG: killed after 1800 s`。
- 退出码与末行都要看：`vid-regress.ps1` 的退出码是失败步数，末行写 `RESULT: PASS`、`FAIL` 或 `STOPPED` 及原因。只看退出码会把被结束的子进程或不完整的输出当成通过。
- 结果行写退出码、最后一行原文与 `vid-regress.ps1` 各 `[FAIL]` 行的步名（截到 ` — ` 为止，同名只写一次）。各步的输出与汇总在 `-base` 目录的 `vid-regress\` 里，子进程的标准输出另存 `vid-regress-run.txt`。
- 位置：视频回归的故障一步会在内核日志里写 `E` 行与复位行，放进 `T4b-6` 的窗口会改变那一步的判据，因此放在 `T4b-6` 与显示设备轮之后。
- 判定写在 `Get-VideoRoundVerdict`，命令行写在 `Get-VideoRoundArgs`，两者都是纯函数。
- 计划：`-Video -DryRun` 的计划在 `S` 之后多一行 `VID video round (step VID-TEST-APPS; …)`，写出命令；不给 `-Video` 时只有一行 `VID video round not requested (-Video not given)`，其余计划行不变。`-VideoD3d12` 或 `-VideoHmft` 单独给出而没有 `-Video` 时，脚本按参数错误停下。

## D3D12 轮的判据（D12-TEST-REG）

给 `-D3d12` 时，视频轮之后、汇总之前运行一轮 D3D12。它以子进程运行包根的 `d12-regress.ps1`，汇总表里只记一行，步骤号是 `D12-TEST-REG`。

| 情形 | 记什么 |
|---|---|
| 不给 `-D3d12` | INFO `d3d12 round not requested (-D3d12 not given)` |
| 包根没有 `d12-regress.ps1` | INFO `d3d12 round skipped (no d12-regress.ps1 in the package)`，结果行写找的路径 |
| 装包失败 | INFO `d3d12 round skipped (install failed)`（不给 `-D3d12` 时仍记"没有请求"那一行） |
| 运行了 | 退出码 0、没有超时、标准输出最后一个非空行以 `RESULT: PASS` 开头判 PASS，否则判 FAIL |

- 命令：`pwsh -NoProfile -File <Package>\d12-regress.ps1 -Package <Package> -GpuRoot <GpuRoot> -LogDir <-base 目录>\d12-regress -All`；给 `-D3d12Modules` 时把 `-All` 换成 `-Modules <号,…>`，给 `-D3d12Suite` 时另加 `-Suite <目录>`。计划行打印的就是这条命令。`-D3d12Modules` 或 `-D3d12Suite` 单独给出而没有 `-D3d12` 时，脚本按参数错误停下。
- 超时 3600 秒：到时结束整个进程树，连同正在运行的探针与测试程序，结果行写 `HUNG: killed after 3600 s`。
- 退出码与末行都要看：`d12-regress.ps1` 的退出码是失败组数，末行写 `RESULT: PASS`、`FAIL` 或 `STOPPED` 及原因。只看退出码会把被结束的子进程或不完整的输出当成通过。
- 结果行写退出码、最后一行原文与各 `[FAIL] <组名> — <说明>` 行的组名（截到 ` — ` 为止，同名只写一次）。各组的输出与测试集的 `results.csv` 在 `-base` 目录的 `d12-regress\` 里，子进程的标准输出另存 `d12-regress-run.txt`。
- 位置：放在视频轮之后、汇总之前。`T4b-6` 的日志窗口早已取完，D3D12 轮写出的 `E` 行与复位行不影响那一步的判据。
- D3D12 轮不给 `-Session1` 与 `-Fault`，因此 `present`、`dflip`、`hang` 三组不选，计划里写 `skipped: needs -Session1` 或 `skipped: needs -Fault`；`hang` 组的整卡复位会让屏幕短暂黑屏，只在单独运行时给 `-Fault`。
- 判定写在 `Get-D3d12RoundVerdict`，命令行写在 `Get-D3d12RoundArgs`，两者都是纯函数。
- 计划：`-D3d12 -DryRun` 的计划在 `VID` 那一行之后多一行 `D12 D3D12 round (step D12-TEST-REG; …)`，写出命令、超时与判定；不给 `-D3d12` 时只有一行 `D12 D3D12 round not requested (-D3d12 not given)`，其余计划行不变。

## 接口级别与特性读数（T4b-W）

回归在 `T4b-6` 取完日志窗口之后、`T4b-3m` 之前运行一步 `T4b-W`：核内核日志报的接口级别，再运行两条只读 `kmtprobe` 并存档。它不依赖新旧表，两种板况判据相同。

| 项 | 判据 | 依据 |
|---|---|---|
| 内核日志的级别 | `loaded` 行的 `loaded (WDDM <名> interface 0x<版本>` 与 `start device:` 行的 `(WDDM <名>, driver interface version 0x<版本>)` 都等于 `-ExpectWddm`（缺省 `3.0`） | `Get-WddmLevelVerdict`，纯函数 |
| `kmtprobe wddmcaps` | 没有超时、退出码 0、末行 `RESULT` 折算后不是 FAIL；输出存档 `kmtprobe-wddmcaps.txt` | 调用点；折算在 `Get-KmtResultVerdict` |
| `kmtprobe features` | 没有超时、退出码 0、末行 `RESULT` 折算后不是 FAIL；输出存档 `kmtprobe-features.txt` | 同上 |

- 窗口里两行都没有（驱动未落盘）时只记 INFO；只有一行时按那一行判；两行互相不一致、或有一行不等于期望值时判 FAIL，原因写出两行的实际级别与接口版本。
- `-ExpectWddm` 认 2.7、2.9、3.0、3.1、3.2 五档，与 `tools\build.ps1 -DdiLevel` 的档位一一对应。按级别生成驱动包做二分时回归也带同一档；不带时缺省按 3.0 判。生成驱动包脚本的缺省级别是 30（WDDM 3.0），工程文件的缺省同样是 30，三者一致。
- 末行的折算（`Get-KmtResultVerdict`；回归运行 `kmtprobe` 与 `kmtsmoke` 的各步共用，`Invoke-Kmt` 取输出里最后一行 `RESULT` 交给它）：
  - 计数写法 `RESULT pass=<n> fail=<n> skip=<n>[ exit=<e>][ 说明…]`（`kmtprobe` 现行的写法，契约见 `mesa/tests/common/probe_result.h`）：`fail` 或 `exit` 不为 0 折成 FAIL；否则 `pass` 不少于 1 折成 PASS，`pass` 为 0（跳过、只记录、没识别到本项目的适配器）折成 INFO。
  - 以 `pass=`、`fail=` 或 `info=` 起头却不合上面写法的行（例如缺 `skip=`）折成 FAIL。
  - 旧写法 `RESULT PASS|FAIL|INFO …`（`kmtsmoke`）照原样取这个词。
  - 与上板判据 `Kind = 'probe-result'` 同一口径：折成 PASS 的行不写 `AllowZeroPass` 也通过，折成 INFO 的行只在写了 `AllowZeroPass` 时通过。
  - 这两步的 Note 以 `exit <退出码>, RESULT <折算结果>` 开头。
- 两条工具只按退出码与末行 `RESULT` 判：查询失败的细节（哪个类型、哪个特性的 `nt=`）在工具自己的 `FAIL` 行与归档文件里。2.7 的能力查询失败、特性接口调用失败都在工具里计 `FAIL`，这一步会跟着 FAIL（`CmdWddmCaps`、`CmdFeatures`）。
- 依据：`loaded` 行的格式在 `driver/ddi.c` 的加载与接口版本打印处，`start device:` 行在 `driver/device.c` 的启动打印处；两处都写 `RkgDdiLevelName(RKG_DDI_LEVEL)` 的级别名与 `DXGKDDI_INTERFACE_VERSION` 的数值。
- 工具输出的字段与判读见[内核测试工具 › wddmcaps](../kmt-tools/README.md#wddmcaps（2.7～3.1%20的能力结构）)与[内核测试工具 › features](../kmt-tools/README.md#features（驱动类特性的打开状态）)。

## 硬件调度（T4b-H）

加 `-HwSch` 时，回归在 `T4b-6` 重启前排两步，在该次重启的内核日志窗口里再判一步。不加这个开关时，计划、命令与判据都不增加这些步骤。

| 步骤 | 命令或输入 | 判据 |
|---|---|---|
| H1 | `kmtprobe wddm27caps` | 退出码 0，输出同时含 `HwSchSupported`、`HwSchEnabled`、`HwSchEnabledByDefault`，且末行 `RESULT` 不是旧写法的 `RESULT FAIL`、按计数写法折算也不是 FAIL（见上一节的折算）。三个位的取值原样记录；`HwSchEnabled=0` 本身不是查询失败 |
| H2 | `kmtsmoke -hwqueue` | 退出码 0 且 `RESULT PASS mode=hwqueue`。两个硬件队列各提交一串离屏命令流，等进度栅栏并核对数据 |
| H3 | H2 之后 `T4b-6` 的完整内核日志窗口 | `stop device: ddi counts` 的 `CreateHwQueue` 与 `SubmitCommandToHwQueue` 都大于 0。`CreateHwContext` 只记录，缺失按 0 记，不判失败 |

- 系统未打开硬件调度时，H2 的工具输出含 `step=hwqueue_skip`，末行是 `RESULT INFO mode=hwqueue ... exit=2`。回归把 H2 记 INFO 跳过，不把退出码 2 当失败。H3 随后也记 INFO，不用未运行的测试证明 DDI 被调用。
- H2 发生其他失败时记 FAIL。H3 不重复判失败；H2 未通过或日志窗口不完整时，H3 记 INFO。
- H1 缺能力行、查询失败或超时判 FAIL。H3 在完整窗口里找不到含 `CreateHwQueue` 的计数块，或 `CreateHwQueue`、`SubmitCommandToHwQueue` 任一为 0，判 FAIL。
- H3 按 `CreateHwQueue` 找计数块，不按 `CreateHwContext`：计数块只写非零项，而本系统的 `D3DKMTCreateHwContext` 到不了驱动，系统是在带 `HwQueueSupported` 的上下文上建队列（见[硬件上下文与硬件队列 › 用户态建上下文的系统条件](../../../kmd/hw-scheduling/hw-queues/design.md#用户态建上下文的系统条件)）。开发板实测的停止设备计数有 `CreateContext=118`、`CreateHwQueue=124`、`DestroyHwQueue=124`、`SubmitCommandToHwQueue=7053`，没有 `CreateHwContext`。`CreateHwContext` 的取值仍写进 Note，缺失时按 0 记。
- 判据分别在 `Get-HwSchCapsVerdict`、`Get-HwSchSmokeVerdict`、`Get-HwSchLogVerdict`。电脑单测用开发板能力行原文、显式跳过样例、计数正例与反例回放，另有一条没有 `CreateHwContext` 的计数块。
- H1 存 `kmtprobe-hwsch-caps.txt`，H2 存 `kmtsmoke-hwqueue.txt`，H3 使用既有 `kernel-log-window.txt`。这些步骤不改注册表、不重启额外设备；只有既有 `T4b-6` 仍然重启一次。
- 空运行：`pwsh -NoProfile -File tools\run-stage2-t4b.ps1 -Package <包目录> -HwSch -DryRun`。H1～H3 的计划行列出命令、两个必须大于 0 的计数、`CreateHwContext` 只记录与跳过规则。
- 硬件队列工具输出与画面规则见[内核测试工具 › hwqueue](../kmt-tools/README.md#hwqueue（硬件队列提交与优先级）)。它只做离屏写值与读回，不产生可见画面。
- 限制：`-HwSch` 与 `kmtsmoke -hwqueue` 只做过主机自测；系统不允许时的跳过已在判据单测覆盖，真实硬件队列提交、优先级次序和内核计数未验证。

## 热更新的交回判据（T4b-6）

`T4b-6` 的日志窗口来自一次 `pnputil /restart-device`。系统停设备前可能先调交回入口 `DxgkDdiStopDeviceAndReleasePostDisplayOwnership`，也可能直接调 `StopDevice`。交回判据只有一项，按下表从上往下取第一条成立的结论：

| 窗口里有什么 | 结论 | 为什么 |
|---|---|---|
| 拒绝行：`is not the POST display`，或规则不是"两个口都亮"的 `keep port none (<规则>)` | FAIL | 驱动回了不支持，系统改调停设备，升级期间一直黑屏 |
| 交回行：`disp.post: stop+release: target <入参> -> keep port <保留口> (<规则>)` | PASS | 这一行只在交返回成功、停设备在交回函数里做完时写 |
| 两个口都亮的拒绝行 `keep port none (both ports are lit; …)`，且行里 `port 0 connected 1`、`port 1 connected 1` | PASS | 设计行为，见下文"两个口都亮时的拒绝" |
| 计数里有交回入口，或窗口里有 `stop+release` 行，但上面三种行都没有 | FAIL | 系统调了交回入口，驱动走了别的失败分支 |
| 没有 `stop+release` 行，计数里也没有交回入口 | INFO | 系统这次没调交回入口，没有可判的内容 |

- 计数指停设备时的 `diag: stop device: ddi counts` 行。驱动只打非零项，交回入口每调一次，`StopDeviceAndReleasePostDisplayOwnership` 加 1（`driver/ddi.c` 的 `RkgDiagLogCounters`、`driver/dispout_core.c` 的 `RkgDispStopDeviceAndReleasePostDisplayOwnership`）。
- 交回行写在 `driver/dispout_post.c` 的交回处理里，拒绝行也写在同一文件（W 与 E 两级）。旧版驱动的拒绝行写 `is not the POST display`。
- 交回行的正则只认 `keep port <数字>`。因此 `keep port none` 不会被当成交回行。
- 判定在 `Get-LogJudge` 里，判据名以 `log: stop+release hand-back line present` 开头。Note 写出交回行、设计拒绝行、拒绝行各几条，以及计数里交回入口的次数。
- 窗口不完整时，这一项与 `T4b-6` 的其它判据一样只记 INFO。
- 泄漏行与第二个口的待机行由 `tools/board/hot-update-check.ps1` 判。它把前一态从这次升级的安装日志取，日志窗口从尾部回溯到最后一段停止与启动。
- 旧驱动包的窗口只有 `is not the POST display` 一行，判失败。
- 空运行：`pwsh -NoProfile -File tools\run-stage2-t4b.ps1 -Package <包目录> -DryRun` 的第 6 行写出上表的几种结论。

### 两个口都亮时的拒绝

- 交回只保留一个口，另一个口没有停设备的收尾。因此两个口都接着显示器时，驱动返回不支持，系统改调停设备，由停设备收尾两个口。
- 驱动只按两个口的 `connected` 选这条规则（`driver/dispout_calc.c` 的交接规则判定）。判据核对行里报的两个口的 `connected` 都是 1。有一个不是 1 时，规则与状态对不上，这一行算拒绝行，判 FAIL。
- 开发板的常态是两个口都亮。系统调了交回入口时，窗口里就是这一行，判 PASS：

  ```
  [ 1193.542720] W disp.post: stop+release: target 1 -> keep port none (both ports are lit; accepting the hand back would leave the other port without cleanup); port 0 connected 1 active 0 mode 1920x1080, port 1 connected 1 active 1 mode 1920x1080; nothing was touched, returning NOT_SUPPORTED so the system calls StopDevice
  ```

- 旧版驱动的这一行在第二个口的 `mode` 之后还有 `, clone <n>`。判据两种都认，`clone` 这一段可有可无。

- 只亮一个口时不放宽：系统调了交回入口，就必须有交回行。这时驱动保留第一个口，交回行写 `target 0 -> keep port 0 (target 0 keeps the firmware framebuffer)` 与 `port 1 not lit`。
- 两个口都亮时，这一步不验证交回本身。只亮一个口时的交回由 `tools/board/hot-update-check.ps1` 对着一次原地升级判。

### 系统没调交回入口

- 重启设备时调不调交回入口由系统决定，驱动无法控制。因此没调时只记 INFO，不判失败。
- 同一块开发板上两种情况都出现过：有的回归里系统调了交回入口（计数 `StopDeviceAndReleasePostDisplayOwnership=1`），驱动写了两个口都亮的拒绝行；原地升级到另一个包时，系统直接调了 `StopDevice`，计数里没有交回入口，窗口里没有 `stop+release` 行。
- INFO 要两个条件同时成立：窗口里没有 `stop+release` 行，计数里也没有交回入口。计数显示系统调过、窗口里却没有交回行与拒绝行时，判 FAIL：驱动在入口里走了别的失败分支，或者没写原因。

## 电脑上的单测

回归脚本的离线单测用 `-DryRun` 与开发板原文回放核对下列判定函数，不访问开发板。用例在 `tools/test/cases/tools/` 下，由 `tools/test/test-tools.ps1` 按次序点源运行，主要是 `02-stage2-plan.ps1` 与 `04-stage2-rounds.ps1`；虚拟显示器采集、`T4b-S2` 的 HDMI 显示设备判据、旧路径代码已删净的静态核对与 V14～V18 在 `05-install-display.ps1`，热更新检查脚本、`T4b-6` 的交回判据与 OpenCL 轮在 `06-gpudiag-disp.ps1`。

| 组 | 覆盖什么 |
|---|---|
| 显示路径判定 | 用两条 `SystemStartOptions` 原文传入 `Get-DisplayPath`：带标记、只有开关、两者都有、标记是别的词的一部分、词首带 `/` |
| 显示状态比较 | 用开发板读数拼的四项传入 `Compare-DisplayState` 与 `Format-DisplayState`：同一组相同；HDMI 显示设备从 present 变 absent 只报 `Hdmi` 一项；只有 `AutoAcpiPost` 变、`GpuDisplay` 与 GPU 设备状态同时变各报出来；取不到时不判 |
| 长期 GPU 显示的状态与源数 | 保留旧表、新表、旧路径的原值判据。GPU 设备不在场、HDMI 问题码 32 但 `Start` 3 仍失败。`IddCodes` 覆盖数字、枚举、多设备与未知值。整份状态为空时不判，仅 IDD 采集失败时判 FAIL。源数只认 `ours=1`，不作通过条件 |
| 当前虚拟显示器采集 | AST 提取 `Read-DisplayStateSnapshot`、`Read-IddDisplayState` 及判据，只替换系统 I/O。覆盖不存在、全停用、启用无屏、双 HDMI、四个 ContainerId、非活动或停用 Monitor、多 IDD 设备、残留的非在场设备、枚举部分返回后失败、属性缺失或 GUID 无效。保存的快照必须与格式化结果相同。板上 `problem 0` 原值缺少 Monitor 信息时不能假通过 |
| `T4b-S2` 的 HDMI 显示设备判据 | 传入 `Get-HdmiDisplayVerdict` 与 `Test-DisplayOff`：设备不存在判通过；存在且问题码 22 判通过；存在、问题码 32 且 `Start` 4 判通过；存在且启用、32 但 `Start` 3、类不是 `Display` 各判失败；设备不存在时不写错误 |
| R1 / R9 的拒绝名单读法 | 传入 `Get-DenylistNames` 与 `Get-DeniedHolders` 四份名单：开发板那份只有注释的原文读出 0 个名字；撤出前带四条的缺省名单读出正好四个，开发板上四个壳层进程的持有者都算被拦（外壳报小写 `explorer`），dwm 不算；现在的 `$denyText` 读出 0 个；行中间的 `;#` 丢掉这一行余下的条目，单独一行 `*` 拦全部 |
| 旧路径代码已删净 | 静态查 `run-stage2-t4b.ps1`：没有 `Get-DisplayStateSnapshot` / `Get-LegacyPathCheck`、没有 `-Display legacy`、没有 `idd-disable` / `idd-enable`、没有 `T4b-D` / `T4b-S1` / `T4b-S3` / `D4v` / `D4w`、没有 `-NoDisplay` / `-DisplayPath` / `$DispFault` 一类变量 |
| `T4b-5` 的计数判定 | 传入 `Get-CounterVerdict` 三组开发板差值：旧路径全平衡；GPU 显示第一次只有 `alloc` 的建与销毁不等（转 INFO）、第二次四对都不等（四条 INFO）；已销毁 != 已释放、进程建删不等在两种判法下都判失败 |
| `T4b-6` 的组数判定 | 传入 `Get-LogJudge` 开发板两次复位的原文（`3+6`、无辜 7），按窗口完整：GPU 显示判通过，同样的数据按旧路径判失败，`0+6` 判失败，多一个肇事组也判失败 |
| `T4b-3k` 的杀进程计数判定 | 传入 `Get-KillBalanceVerdict` 开发板原文：带开关时建 29、销毁 404、释放 404 判通过（建删差值记 INFO，原因含 dwm）；不带开关判失败；销毁 != 释放时带开关也判失败；没有 `kill_balance` 行时不判 |
| `EngineReset` 开关判定 | 传入 `Get-EngineResetState` 注册表值与启动行：没有 = 开、0 = 关、非 0 = 开、`0xFFFFFFFF` 也是开；日志读不到时只按注册表；注册表读失败时按启动行（`Read-EngineResetRegistry` 返回 `unknown`，有单独的单测）；两者不一致判不一致；值不是数字且没有启动行时判不出 |
| 旁观者轮的判据 | 传入 `Get-BystanderVerdict` 的 `SMOKE-42` / `SMOKE-43` / `RESULT` 行：开时 3/3 通过、有丢失判失败；关时 0/3 加 `reason=device_removed` 通过，有幸存者或原因不是设备拔掉判失败；子进程的 `bystander_check` 行不计入汇总；没有汇总行时不判；开关无法识别时按关判 |
| 按开关选的日志判据 | 开关关传入开发板两次整卡复位加 4c 的窗口（丢 1+4、无辜 3、每次挂死两条 `ResetEngine -> 0xc0000001`），判据与改动前相同，不新增步骤；开关开传入单引擎复位的行（`reason 8` 必须 0、`ResetEngine node 0: done` 与逐组 `culprit` 各 2、4c 的升级行带原因）。开关开但窗口没变、出现 `aborted` 行、升级行没写原因都判失败；同一份开关开的窗口按开关关判也失败 |
| 单引擎复位改过之后的日志判据 | 传入三段原文：4c 的 `W`、`W ddi`、`D … same condition #2`、`W ddi` 四行只算一次升级（判据通过）；`E vm: … process destroyed while groups are still on CSG slots` 与 546.011 的 `0 group(s) terminated` 仍判失败（这两处改驱动，不改判据）；补上逐组 `culprit` 与 `1 group(s) terminated`、去掉 `E vm` 行后全部通过 |
| `kmtprobe` 的形态与预期 | 本机没有标记与开关时预期 `display=0`，`-GpuDisplay 1` 时预期 `display=1`，源数只打 INFO。`shapetest` 保留 9 条形态测试，另测 15 条真实识别函数与自动选择判据（含 INF 现行的设备描述两条）。板上虚拟适配器 `type=0x342`、版本 3200、`qai-magic` 必须先被排除；描述匹配也不能绕过排除。真正 GPU、旧 `rk3588disp`、WARP、类型查询失败与零值分别核对（`CmdShapeTest`） |
| 注册键的三态判定 | 传入 `Test-VkValueOnKey` 与 `Get-IcdKeyMode` 三种注册表快照：四个值在 GPU 键、只在 disp 键（旧显示路径留下的值）、两把键都没有；两边都有时 GPU 键优先；空值与键读不到都算没有 |
| 计划行 | `-DryRun` 打印 `display path:` 一行与旁观者一步 `3m`，计划里没有 D 轮，S 轮写 S2 / S4～S7 / V9。`1` 那行写 `install-resident … -Display gpu` 与原地升级的说明，`R1` / `R9` 两行写显示状态判据与"源数只记 INFO"；先写 `-NoDisp` 时计划里没有 S 轮。加 `-Session1` 时另列会话 1 的九步 V9、V9d、V10、V11、V11b、V12、V16、V17、V18。V15（电源循环）的计划行有单测（要写 `PowerCycleTest` = 1、重启设备、3 轮 `escape POWER_CYCLE done: mode warm`、3 轮 `warm resume: GPU up`、没有 `E` 行与冷路径行、删开关），V16（清屏读回）与 V17 / V18（状态与查询）的计划行也有单测，`T4b-W` 的计划行也测（缺省 3.0 与 `-ExpectWddm 2.7` 两档，列出 `kmtprobe-wddmcaps.txt` / `kmtprobe-features.txt`） |
| D3D11.1 接口的回归判据 | 传入 `Get-D3d11UmdVerdict` / `Get-D3d11ProbeVerdict`，开关状态按关闭文件传入。关：开发板原文形状的 10.1 日志加关闭行判通过；缺关闭行、混入 11.x 行或开着的开关行都判失败。开：开发板 dwm 的原文配缺省开的开关行判通过，配板上旧打开文件的开关行也判通过；版本条数与设备接口不配（7 项配 11.1、12 项配 2.6）、仍报 9 项（含 11.0）或缺认下行判失败；期望开但日志是关判失败。期望关而 dwm 仍是开（关闭文件放下前起的）判失败，Note 提示结束 dwm。Note 写出日志自己的开关来源。探针 RESULT 判 `fail=0` 与 `fl=10_1`。`-d3d111` 用开发板四行原文，两个对齐空格与一个空格都判 PASS；一项 FAIL、缺项或 `fail=1` 都判失败；空日志判失败 |
| `kmtprobe` 的分配对象判定 | 运行 x64 `balancetest`：开发板适配器差值 `25/23` 与 `9/25` 配本进程 `4/4`，均判 PASS 并识别其它进程活动；本进程少一次销毁或关闭都判 FAIL；`-Procs` 不被父进程的全零增量掩盖，原有 DDI 失败例仍判 FAIL |
| V11 / V11b 的呈现判据 | 传入 `Get-VkswapPresentVerdict` 四段开发板原文：硬件路径走通的那段（`fps=59.87 cpu_per_frame_ms=0.530`）判 PASS；设备级判成软件路径的那段、链级退回的那段（`exit=4`）判 FAIL，摘要行写出缺的那一项与原文；`MESA_VK_WSI_DEBUG=sw` 那段按 V11b 判 PASS、按 V11 判 FAIL，硬件那段按 V11b 判 FAIL。另传入帧率 54.9、退出码非 0、缺 `RESULT` 行、多一行 `wsi: present:` 各一组，四组都判 FAIL |
| V12 的窗口交帧判据 | 传入 `Get-WindowPresentVerdict` 屏上取点行与开发板原文形状：`RESULT fail=0` 加 `path=gpu_copy_present_cb` 判 PASS；`path=gdi_readback` 原文判 FAIL 并写出 `UMD routes: gdi_readback`；新路线加一条 `gdi_readback` 判 FAIL；退出码非 0、`fail=1`、缺 `RESULT` 行、缺 UMD 日志各判 FAIL。只缺屏上取点行时仍判 PASS（判据只用 `RESULT` 与路线名）。另经 `Get-UmdLogSection` 回放同 pid 追加的两个段落：旧段落为 `gdi_readback`、本次段落为 `gpu_copy_present_cb` 时，无论旧段落在前还是在后都判 PASS；本次段落为 `gdi_readback` 时判 FAIL |
| 计划任务命令行 | 直接运行 `Get-Session1CmdArgs` 生成的 `cmd.exe` 参数串：`exit 3` 记成 `WGLTRI_EXIT_3`，标准输出重定向进文件，`set` 的环境变量在同一条命令行里生效（V11b 的设 `MESA_VK_WSI_DEBUG=sw` 靠它） |
| V9 / V9d 的系统 opengl32 判据 | 传入 `Get-Session1Verdict`（内部走 `Get-SystemGlVerdict`）：开发板会话 0 那段含 zink 的原文判 PASS，`-GlExpect` 为 `pass` 与 `none` 都判；GDI Generic 那段、缺渲染器行、缺 `RESULT` 行各判 FAIL，Note 写出缺的项与原文。另传入启动失败的那两行（`Access is denied.` 与 `WGLTRI_EXIT_5`）：V9 判 FAIL，Note 在 `got: no RESULT line` 之后带 `first output line: 'Access is denied.'`；V9d 记 INFO 并带同一句。有 `RESULT` 行的三段不写这一项。V9d 传入三段 `-diag` 原文：`hdc=match` 在 adapter 0 的那段，Note 有 hdc 适配器类型与 `umopengl` 原文；`hdc=match` 在 adapter 1、adapter 0 是空名的那段，Note 记 adapter 1 那条 `umopengl`（`name='…\libgallium_wgl.dll' ver=2 flags=1`），不出现 adapter 0 那条；没有 `hdc=match` 行的那段退回第一条并写 `(+1 more)` |
| 会话 1 干净目录的取法 | 传入 `Get-Session1CleanDir`：`ProgramData` 有值时目录在它下面，名字是 `rk3588gpu-t4b-v9-s1-<时间戳>`；没有时退回 `PUBLIC`。另有一条静态检查：脚本里不再用 `[IO.Path]::GetTempPath()` 拼 `rk3588gpu-v9-s1-` 的目录（会话 1 的启动失败就是从那里来的） |
| V15 的电源循环判据 | 传入 `Get-PowerCycleVerdict` 十八组：3 轮 PASS、`RESULT pass=3 fail=0 exit=0`、窗口 3 行 `escape POWER_CYCLE done: mode warm`（两处 `status 0x00000000`、`0 terminated`）与 3 行 `power cycle: warm resume: GPU up`、没有 `E` 行 → PASS（KMD 用开发板原文）；窗口取早（只有探针前那次重启的停设备段）→ FAIL 并写出缺的 `done: mode warm` 行；窗口有 `log bytes overwritten` → FAIL，原因写 `kernel log ring overflowed` 且不出现"缺几行"那一项；某轮 `resume status` 不是 0 → FAIL；温重启失败的整段（`warm resume FAILED … reclaiming the kept memory before the cold bringup` 与 `kept memory released`）→ FAIL；`done: mode cold`、`warm suspend FAILED`、`D3: warm path not taken`、温重启失败、`warm resume not taken`、`kept memory released` 各单独一行 → 各判 FAIL，Note 带 `no cold-path line`；只有一行 `D3: cold teardown` → PASS；有一轮 FAIL（温循环里提交被拒）→ FAIL 并写出缺的轮次与 `note`；`hw=3/3`（电没断）→ FAIL；窗口只有 2 轮 → FAIL；窗口多一条 `E fw: …` → FAIL（本步骤白名单为空）；窗口不完整且没有溢出行 → KMD 几项只记 INFO，判据仍按工具输出；`PowerCycleTest` 不是 1 → 不判（`Ok` 为空） |
| 热更新检查脚本的判据 | 用 AST 从 `tools/board/hot-update-check.ps1` 取 `Get-HotUpdDevState`、`Get-HotUpdBeforeState`、`Get-HotUpdWindowStart`、`Get-HotUpdKernelChecks`、`Get-HotUpdUmdDirs`、`Test-HotUpdOemInf`、`Test-HotUpdUmdDir`、`Test-HotUpdUmdDirIsPackage`、`Get-HotUpdPoolVerdict` 的真定义。传入安装日志的四条设备状态行与 dwm 的 WARNING 行：状态、类、问题码、`oem*.inf`、版本都读出来，`after the restart:` 那一行没有 INF 时字段留空；多条时最后一条生效；第一条状态行是前一态，没有安装日志时前一态留空由脚本写 `unknown`。传入旧包的日志窗口：旧包判交回行缺失、拒绝行 1 条、没有泄漏行、没有停设备汇总与启动行，它的待机行是旧版驱动的写法（`port 1 standby NOT confirmed`），新判据既不认它是泄漏行也不认它是第一次关的失手；同一窗口换成新驱动要写的行（交回行、已在待机的行、三个计数为 0 的汇总、`start device: OK`）后全部通过；第一次关没回执的 W 行 `port 1 standby was not confirmed by the close` 只记个数，第二次也没回执的 E 行 `port 1 standby still NOT confirmed after the second close` 判失败；再补泄漏行判失败。汇总行 `0/0/1`（第三个计数是重试后成功的）判通过，`0/1/0` 判失败。窗口起点传入三段原文：两段停止与启动的日志只取后一段（前一段的行不进判定）；真实日志起点落在最后一次 `start device: OK` 之后、窗口里一段停止；没有停止行时窗口为空；`-Since 1` 按行首秒数取。目录：mcdm 变体 `rk3588gpu-mcdm.inf_arm64_<哈希>` 与普通目录是同一种形状，别的包与 32 位目录不是；dwm 的旧包目录过形状判据，但与 `registration:` 行里本包的目录比对判失败。非分页池：逐轮都涨判失败、涨一轮后持平判通过、只有一轮不判、某轮取不到时跳过并在 Note 里写出、一轮都取不到时不判。前一态的回退取值：包信息那种只写 `class` 与 `version` 的行、少了问题码的设备行都不算，前一态从下一行三项齐的取。另测 `-DryRun`（不给 `-InstallLog` 时 `plan.before` 写 `unknown`）与 `run-stage2-t4b -DryRun` 的计划列出 `T4b-6` 的判据、`-InstallLog` 与 `-Since`、以及 `-LoopGapSec` 抬到 20 s；`-Loop -1` 与 `-Since -1` 各退出 2。`T4b-6` 的禁行另把 `Get-LogJudge` 用 AST 取出传入四段：交回行过；`keep port none` 与旧包的 `is not the POST display` 各算一条拒绝行、且都不算交回行；交回行旁边多一条拒绝行仍判失败 |
| `T4b-6` 的交回判据 | 用 AST 取 `Get-LogJudge`，逐字传入开发板原文：两个口都亮的拒绝行加三行停设备计数判 PASS，Note 写出两口状态；另一次回归的同一行也判 PASS；只亮第一个口时的四行交回判 PASS；旧包的 `is not the POST display`、第一个口被当成没接显示器的 `keep port none` 各判 FAIL；设计拒绝行旁边多一条真拒绝也判 FAIL；计数里没有交回入口、也没有 `stop+release` 行判 INFO。设想值两组：设计拒绝行的 `port 1 connected` 改成 0 判 FAIL；只有显示调过入口的计数行、没有 `stop+release` 行判 FAIL。窗口不完整时设计拒绝只记 INFO。另测空运行计划的第 6 行写出 PASS 与 INFO 两种结论 |
| V16 的清屏读回判据 | 传入 `Get-D3d9ClearVerdict` 七组：缺省模式的板上形状（`RESULT pass=7 fail=0 exit=0 mode=default adapters=1`）与电脑上 `-warp -clear` 的原文判 PASS；退出码非 0、`RESULT fail=1`、`clear_red` FAIL（Note 摘出首个坏像素坐标与取值）、缺 `RESULT` 行、缺 `clear_red` 行各判 FAIL。计划行另测：`-Variant wddm -D3d9probe d3d9probe.exe -Session1 -DryRun` 列出 V16 与 cmd 行上的 `RK_UMD_ALLOW=d3d9probe.exe`；不给探针时列出 skipped |
| V17 / V18 的状态与查询判据 | 传入 `Get-D3d9FailZeroVerdict` 七组：`-states` 与 `-query` 各传入缺省模式的板上形状与电脑上 `-warp` 的原文，四组都判 PASS；退出码非 0、`RESULT fail=1`（Note 摘出第一个 FAIL 的 `TEST` 行）、缺 `RESULT` 行各判 FAIL。计划行另测：`-Variant wddm -D3d9probe d3d9probe.exe -Session1 -DryRun` 列出 V17 / V18、两步的输出文件名与 `RK_UMD_ALLOW`；不给探针时两步都列出 skipped |
| `T4b-W` 的级别判定 | 传入 `Get-WddmLevelVerdict` 六组：3.2 的两行对 3.2 判通过；2.7 的两行对 3.2 判失败并写出两行的实际级别，对 2.7 判通过（按级别二分）；窗口里没有级别行时不判（`Ok` 为空）；`loaded` 报 3.2 而 `start device:` 报 2.9 判失败并写"两行不一致"；只有 `loaded` 行时仍判（`start-device line: absent`） |
| OpenCL 轮的步骤与判读 | 两条计划行：缺省的计划里有 `CMP-REG-ICD`、`CMP-CTS-PROBE`、`CMP-REG-ARCH` 与两份实体名；`-NoOpenCl` 的计划里三个号都不出现，另有 `opencl round skipped (-NoOpenCl)`。六个判读函数（`Get-OpenClRegProblem`、`Get-OpenClProbeResult`、`Get-OpenClPlatformNames`、`Get-OpenClModules`、`Get-OpenClVerdict`、`Get-OpenClStripEnv`）用 AST 从 `run-stage2-t4b.ps1` 取出后传入输入：开发板原文的第一次运行带着标准错误的 `MESA: info` 行，`-icd` 判通过、平台名只有一个 `rusticl`，按模块模式判那一段时判不过并写出缺 `RusticlOpenCL_x64.dll`；模块行按程序打印的格式拼，有 `_x64` 实体判通过、要 `_x86` 实体判不过，32 位那组有 `_x86` 实体判通过；`fail=2`、两个平台、平台名不是 `rusticl`、没有 `RESULT` 行各判不过；注册值传入值不在、`REG_SZ`、`REG_MULTI_SZ` 的正确值、路径不在 `%13%`、文件不在、数据为空六种；另核清掉的环境清单含 `OCL_ICD_FILENAMES` 与 `RUSTICL_ENABLE`、`RUSTICL_DEBUG` |
| `T4b-H` 的硬件调度判定 | 缺省空运行没有 H1～H3；`-HwSch` 空运行列出三个能力位、硬件队列命令、三个正计数与退出码 2 的跳过规则。三个判据函数覆盖能力查询通过与失败、显式跳过、提交通过、无跳过行的退出码 2、三个计数全正、计数为 0、日志不完整与未运行后的 INFO。能力步的末行两种写法各测：旧写法 `RESULT PASS`、`RESULT FAIL`，计数写法 `pass=1 fail=0 skip=0 exit=0` 判通过，`fail=1`、`exit=1`、缺 `skip=` 的各判失败（退出码为 0 也判失败），只有末行而缺能力行的判失败。`kmtsmoke -hwqueue` 的电脑空运行核两个队列与离屏计划，`-prio` 单独使用核用法错 |

- V13 用 `-Session1 -DryRun` 与手工回放核对；V14、V15、V16、V17 / V18 均经离线回放覆盖。

## 判据运行器的离线验证

判据运行器 `tools/ci/board-run.ps1`（用法与规则见 [reference.md](reference.md)）可用 `-List`、`-Replay` 与假开发板 `tools/ci/test/fake-board.ps1` 在电脑上离线验证，不连开发板：

```
pwsh -NoProfile -File tools\ci\board-run.ps1 -List
pwsh -NoProfile -File tools\ci\board-run.ps1 -Replay <证据目录> [-Module <文档号>[:<切片名>]]
pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>:<切片名> -Backend tools\ci\test\fake-board.ps1
```

离线回归覆盖以下两部分：

| 对象 | 覆盖什么 | 相关路径 |
|---|---|---|
| 判定库（`board-checks.ps1`） | 判定库 `board-checks.ps1` 的函数：来源文件的四种状态、占位符、所需条件、`Extract`、各种判据、汇总与退出码、按改动选模块。仓库里每份 `board-checks.psd1` 都能读入、文档号已登记。用入库的夹具 `tools\ci\test\fixture\` 回放：`kmtprobe scanline` 与 `vkgeom -gs` 的输出取自开发板实测，另有一份取日志工具报错时留下的 81 字节文件。第 2 版：切片的键与缺省值、第 1 版即名为 `all` 的一个切片、写错时的拒绝原因；`Attended` 与 `Screen` 的写法（有画面必写、不出画面不许写、类型与 200 字符的长度上限）；`probe-result`（开发板实测的末行，以及按末行契约构造的各种不符）；开关的 `Value` 超出 32 位时拒绝；按开关分组、对开发板的扰动、切片判定与失败摘录；`-List -Json` 切片目录、第 2 版证据布局的回放、`-Replay -SummaryOut` 写出的 `summary.json`、`Share`、`RebootShare`、`OnlyIfFail`、`Premise` 与 `Carry`、`Seconds`/`Why`、`Latency`/`Each`/`Value` 的 `Source` 门槛出处 | `tools/ci/board-run.ps1`、`tools/ci/lib/board-checks.ps1`、`tools/ci/test/`、`tools/test/test-board-run.ps1`（入口与 `tools/test/cases/board-run/` 下 `01-judge-runner.ps1`～`05-premise-fast.ps1` 五份用例文件）、任一 `board-checks.psd1` |
| 执行层（`board-exec.ps1`） | 执行层 `board-exec.ps1` 的纯函数：显示拓扑的整理、步骤脚本的生成。`board-agent.ps1` 里不依赖开发板硬件的动作：`now`、`umdmark` 与 `umdlogs`、`klen`、`kread`、`kread-gz` 与 `kjudge` 的 `-KeepHex` 筛行、`wait-klog` 的增量读、`run-step`（含步骤时限）、`step-kill`、`probe` 的认包与开关值换算。`board-run.ps1 -Run` 经假开发板 `tools\ci\test\fake-board.ps1` 的整条路径：探测、两种会话、上传、内核日志与用户态驱动日志、写开关与还原、组末还原、`AfterMatch`、`Capture`、`WaitFor`、步骤超时结束进程树、整板重启与 `RebootShare`、`Share`、`OnlyIfFail`、`Preflight`、`window` 窗口、收尾事件与设备状态核对、中断（退出码 4）与还原失败 | `tools/ci/board-run.ps1`、`tools/ci/lib/board-exec.ps1`、`tools/board/board-agent.ps1`、`tools/ci/test/`、`tools/test/test-board-exec.ps1`（入口与 `tools/test/cases/board-exec/` 下 `p01-06.ps1`、`p07-10.ps1`、`p11-14.ps1`、`p15-16.ps1`、`p17-18.ps1`、`p19-20.ps1` 六份用例文件） |

## 上板判据

1. 旧表（长期 GPU 显示，HDMI 显示设备存在但停用）：`RESULT: PASS (0 failed step(s))`，步骤数比现在少显示轮的 21 步与 S1、S3 两步；多一行 `display path:`。`T4b-S2` 的 Note 是 `present … (disabled)`，问题码 32、`rk3588disp Start 4`。
2. 新表（装新包、换表并重启后，HDMI 显示设备不存在）：
   - `RESULT: PASS (0 failed step(s))`，路径行写 `display path: gpu`。
   - `T4b-1` 记 PASS，判据写 `install-resident -Display gpu (in-place upgrade; …)`：设备 OK、类 `Display`、版本等于包。HDMI 显示设备仍停用或不存在；虚拟显示器的当前报屏状态由 `T4b-R1` 与 `T4b-R9` 核对。
   - `T4b-R1` 与 `T4b-R9` 都判 `GpuDisplay` 非 0、`autoacpi_post` = 0、GPU 显示设备 OK/Display、HDMI 显示设备不存在或已停用、虚拟显示器不存在、全停用或启用而未报屏；Note 里 `denylisted holders (FAIL if any):` 为 `none`。没有任何设备被启用或重启。
   - `T4b-S2` 记 PASS，Note 写 `absent (the new ACPI table has no HDMI display device): nothing to disable`。
   - `T4b-2a` / `T4b-2b` 的 `sources` 只出现在 INFO 行里，值是 0 也算通过。
   - `T4b-5` 若建删差值不等，多一行 `counter deltas the dwm teardown moves (INFO only: …)`，平衡那一条仍是 PASS。
   - `T4b-3k` 的 `SMOKE-29 INFO step=kill_balance …` 带 context、kobj、alloc 各差值，原因含 `dwm`；`step=kill_balance_freed` 判已销毁 == 已释放。
   - 回归前后的 `GpuDisplay`、`DisableAutoAcpiPostDeivce`、GPU 显示设备状态、HDMI 显示设备在不在四项相同（`T4b-S8` 记 PASS）。
   - Linkr 截图回归前后都是桌面。
3. 不写 `EngineReset`（DWORD，`HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`；缺省开）并重启 GPU 设备后：
   - 驱动日志有 `I start device: engine reset 1 (EngineReset; …)`，回归开头的 `engine reset: on …` 行与它一致，Note 写 `registry EngineReset unset`。
   - `RESULT: PASS (0 failed step(s))`；开关开时 `T4b-6` 加两条判据、`T4b-4d` 加一行 INFO。`T4b-2m` 开关关时第三步是 `-d3d111` 存档 INFO、开关开时是四项 TEST 判据，步数不变。
   - `T4b-3m` 为 PASS，汇总行 `bystanders_alive=3/3`，挂死的设备仍是 `DEVICE_REMOVED`。
   - `T4b-6` 的 reason 8 判据通过（0 条），`ResetEngine node 0: done` 与逐组 `culprit` 各 2 条，`aborted` 0 条，`E tdr: ResetFromTimeout` 1 条（4c）；3g、3i 的 `done` 行各带 `1 group(s) terminated`，没有 `E vm: … process destroyed while groups are still on CSG slots`，复位后的抢占请求没有 `dropped (take)`；`ResetEngine` 的状态行只数 `W` 级，4c 那次算一条。
   - `T4b-4d` 的整卡 `resets` 仍是 +1，另有一行 INFO 给出单引擎复位次数（期望比 `T4b-0` 的基线多 2，减去 3g/3i 里作业超时收尾的轮次）。
   - 回退：把 `EngineReset` 写成 0 并重启 GPU 设备，判据回到开关关那一列。
4. 注册判法：V4w 的结果行写 `gpu INF %13% key: ICD from DriverStore`，S5 的结果行写 `gpu software key` 并存档 `gpu-key-S5.txt`，两种板况相同。
   - 值只在 HDMI 显示驱动适配器的键上时（旧显示路径留下的）：结果行写 `legacy package: values still on the disp key, judged by it`，S5 存档 `disp-key-S5.txt`，判法同前，不判失败。
   - 回退：把四个值拆掉（只计算变体除外）后，V4w、S5 写明两把键都没有值；Display 类适配器上 S5 判失败是预期。
5. D3D11.1 接口开着时，`kmtprobe alloc -Evict` 连续运行三次，末行都是 `fail=0`、`exit=0` 且 `pass` 不少于 1（折算为 PASS）；适配器差值只记 INFO。GPU 显示上的回归为 0 失败，`T4b-2m` 的 `-d3d111` 四项都识别为 PASS。开关关时也为 0 失败。
6. D3D11.1 接口缺省开以后：
   - 不放任何开关文件：`T4b-2m` 的 UMD 日志一步写 `on by default: no C:\rock5t\rk_umd_d3d11_off.txt`，Note 有 `log switch line: on (default)`、`versions: 12`、`0x000b0027`（接口档 111 时是 `versions: 7`、`0x000b000f`）；`-d3d111` 四项 PASS。
   - 放 `C:\rock5t\rk_umd_d3d11_off.txt` 并结束 dwm：这一步写 `off: C:\rock5t\rk_umd_d3d11_off.txt present`，Note 有 `log switch line: off (file C:\rock5t\rk_umd_d3d11_off.txt)`、`versions: 6`、`0x000a000a`、`D3D11.1-only lines x0`；`-d3d111` 记 INFO 存档。
   - 两种状态下 GPU 显示上的回归都为 0 失败。
7. `-Session1` 时 V9、V11、V11b、V12、V13、V14、V16、V17、V18 记 PASS，V9d 记 INFO：
   - V9 记 PASS，Note 的 `renderer:` 是 `zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))` 一类含 zink 的字样。
   - V9d 记 INFO，Note 有 `hdc adapter … type=0x…` 与 `umopengl DIAG adapter=… name='…\libgallium_wgl.dll' ver=2 flags=1`。这两项只记录。
   - V11 的 Note 写 `wsi device route 'd3d11'`，`fps` 不低于 55，`cpu_per_frame_ms` 低于软件路径基线 9.167（板上硬件路径那次是 `fps=59.87 cpu_per_frame_ms=0.530`）；`d3d11=`、`dcomp=` 只记录，值是什么都不判。
   - V11b 的 Note 写 `wsi device route 'software' (MESA_VK_WSI_DEBUG=sw)`。
   - V12 的 Note 写 `UMD gpu_copy_present_cb x…, gdi_readback x0`，并摘 `RESULT` 与 `screen px` 原文；`path=gdi_readback` 一条都不许有。
   - V13 的 Note 写 `offer2_basic offer=0x00000000 reclaim=0x00000000 readback=match`、`offer1_basic` 同一组值，以及用户态日志的 `OfferResources #…` 让出行。
   - V14 的 Note 写 `device_alive=1 blockers=4 drained=4 post_ok=1 culprit_removed=1`、`preempt=+1 reset_engine=+0 reset_from_timeout=+0 restart_from_timeout=+0` 与 KMD 窗口的 `deferred-by-hook x1`、`suspend-met-fatal x1`、三种整卡复位行各 0 条。
   - V16 的 Note 写 `clear_red PASS`、`session=1`，并摘 `RESULT` 行与 `clear_red: 256x256 format=… match=yes` 原文。
   - V17 / V18 的 Note 写 `exit 0`、`RESULT pass=… fail=0` 与最后一个 `TEST` 行；`-query` 在板上应看到 `q_ts_freq PASS`（电脑 `-warp` 下是 SKIP）。
   - 失败时 Note 写 `missing: …` 与 `got: …`，照它查是哪一项不对（退出码、`RESULT` 行、选路行、链级退回行、每帧失败行、帧率、交帧路线、让出与读回、致命错误的收尾）。
   - 不加 `-Session1` 时 V9d、V11、V11b、V12、V13、V14、V16～V18 不出现，V9 只记录不判；其余步骤与判定和改前相同。
   - 放 `C:\rock5t\rk_umd_d3d11_off.txt` 时 V13 只存档、记 INFO，回归仍为 0 失败。
8. `T4b-W` 记三条 PASS：级别那条的 Note 写 `loaded line: WDDM 3.2 interface 0x11007`（或该档的值）与同一档的 `start-device line`；`kmtprobe wddmcaps` 与 `features` 两条的 Note 都是 `exit 0, RESULT PASS`。归档 `kmtprobe-wddmcaps.txt` 里 2.7 的 `HwSchSupported` 与 `kmtprobe -wddm27caps` 的同一位相等；`kmtprobe-features.txt` 里 `HWSCH` 一行写 `version=1 enabled=<0|1> known=1 drv=<0|1> cfg=<0|1>`，与内核日志 `feature: HWSCH os enabled …` 行相符。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1515 | 新路径上有 4 步失败（R1、2a、2b、S2），另两步改了开发板状态（S1、R9） |
| 2026-10-22 | 0.0.1022.1906 | 旧路径 0 失败（68 步）。新路径上路径行正确，R1、R9、S1、S2、S3、S8 都按新判据通过，显示状态前后相同，Vulkan、OpenGL 全过。仍有 3 步失败：2a、2b 的源数（系统在所有适配器上都报 0），`T4b-5` 的计数（dwm 在 GPU 上合成，两次差值方向相反）。日志窗口两次都不完整，日志判定都是 INFO |
| 2026-10-22 | 0.0.1022.2020 | 旧路径 0 失败（68 步），源数只在 INFO 行，`T4b-5` 五对全平衡。新路径不加 `-SkipInstall` 也 0 失败（70 步）：`T4b-1` 记 INFO、不装包；2a、2b 通过；`T4b-5` 的建删差值记 INFO（`alloc created=1668 != destroyed=1317`），平衡那一条 PASS；S8 前后相同。`T4b-6` 的组数 `3+6`、无辜 9 满足新判据，但窗口里有 14 个 `overwritten` 记号，日志判定没判 |
| 2026-10-22 | 0.0.1022.2215 | 新路径上只有 `T4b-3k` 失败：`SMOKE-29 FAIL step=kill_balance`，alloc 建 29、销毁 404、释放 404；context 与 kobj 平衡。旧路径同一步通过（24/24/24） |
| 2026-10-24 | 0.0.1024.805 | 旧路径 0 失败（69 步），开头一行 `legacy path: complete (rk3588disp Start 3, ACPI\RKCP3006\1 and ROOT\DEVGEN\RK3588IDD status OK)`。新路径 0 失败（72 步）。两条路径上 V4w 都写 `gpu INF %13% key: ICD from DriverStore`，S5 写 `gpu software key` 并存档 `gpu-key-S5.txt`，S6、S7 都是 `ds-manifest 4 (gpu.inf_ 4 / disp.inf_ 0)`。HDMI 显示驱动的键上还留着旧的四个值，回归按 GPU 键判 |
| 2026-10-24 | 0.0.1024.1143 | 新路径上设备装的仍是 0.0.1024.805：`T4b-1` 记 INFO，后面各步跳过，末行却是 `RESULT: PASS (0 failed step(s))`，退出码 0。判据改为 `RESULT: STOPPED (…)`、退出码 1，括号里写两个版本与"先在旧路径安装" |
| 2026-10-24 | 0.0.1024.2157 | 安装缺省改走 GPU 显示上板。旧路径 0 失败（75 步），`T4b-1 install-resident -Display legacy ... PASS`。长期 GPU 显示上 1 步失败（75 步）：`T4b-1` 真正运行了原地装法（同包，三个组件跳过），`T4b-R1`、`T4b-R9` 按长期 GPU 显示判通过；`T4b-S8` 失败，`CHANGED: Rk3588disp service_disabled -> disabled`，是安装脚本把 HDMI 显示设备又停用了一次，判据本身没错 |
| 2026-10-24 | 0.0.1024.2316 | 长期 GPU 显示上同包 1 步失败：`T4b-S8` 仍是 `service_disabled -> disabled`，这次安装脚本没动设备，是第 7 步 `display-path.ps1 -Path gpu -Persist` 停用的。旧路径 1 步失败：`T4b-2m` 32 位探针 `CRASH: exception 0xc0000005 during step 'clear + staging readback'`，单独连续运行 10 次崩溃 1 次，按偶发处理 |
| 2026-10-25 | 0.0.1025.12 | 长期 GPU 显示上同包 0 失败：`T4b-S8` 通过，安装与第 7 步的切换脚本都不再动两个显示设备 |
| 2026-10-25 | 0.0.1025.1928 | 加 `-Session1 -GlExpect pass` 上板，77 步 1 失败。V8、V9、V10 PASS，渲染器都是 `zink Vulkan 1.4(Mali-G610 MC4 (MESA_PANVK))`；V10 的 WSI 选路行是 `present path d3d11`。V9d 记 `hdc=match ... type=0x0000010b` 与 `umopengl DIAG adapter=0 ... libgallium_wgl.dll ver=2 flags=0x00000001`。V11 PASS：`wsi device route 'd3d11', fps 59.77, cpu_per_frame_ms 0.260`。V11b PASS：`software (MESA_VK_WSI_DEBUG=sw), fps 85.86, cpu_per_frame_ms 9.115`。V12 FAIL：`UMD gpu_copy_present_cb x0, gdi_readback x3`，原因是包里的 D3D 用户态驱动没带 GPU 交帧路线的用户态改动；探针 `RESULT pass=7 fail=0`，屏上取点通过。不加 `-GlExpect pass` 时 V8、V10 只记 INFO |
| 2026-10-25 | 0.0.1025.2001 | 带 GPU 交帧改动的用户态驱动，加 `-Session1 -GlExpect pass`，77 步 1 失败。V8～V11b PASS（V11 `fps 59.67`、`cpu_per_frame_ms 1.979`；V11b `fps 85.80`）。V12 仍 FAIL：`UMD gpu_copy_present_cb x0, gdi_readback x3`，原因是用户态认屏检查写错，拷贝程序没建（`present kit: screen vendor Arm is not panfrost`），判据本身判对了 |
| 2026-10-26 | 0.0.1026.945 | 合流后的 Vulkan 与 D3D 用户态驱动，加 `-Session1 -GlExpect pass`，77 步 1 失败。V8～V11b PASS（V11 `fps 59.76`、`cpu_per_frame_ms 1.823`；V11b `fps 84.76`）。V12 FAIL：`exit 10, UMD gpu_copy_present_cb x0, gdi_readback x0`，探针在第一次交帧时被 NIR 校验 `abort()`（拷贝程序的 `load_ubo` 没填 `range`），判据本身判对了 |
| 2026-10-26 | 0.0.1026.1455 | 带 BLT 内核改动的驱动，加 `-Session1 -GlExpect pass`，77 步 0 失败。V8～V11b PASS（V11 `fps 59.93`、`cpu_per_frame_ms 1.302`；V11b `fps 84.32`）。V12 第一次 PASS：`exit 0, UMD gpu_copy_present_cb x3, gdi_readback x0`，`RESULT pass=7 fail=0`。以后加这两个参数的基线是 0 失败 |
| 2026-10-26 | 0.0.1026.2020 | 内核与用户态驱动同包，`-Session1 -GlExpect pass`，78 步 0 失败。新加的 V13 第一次上板通过：`OfferResources #3: Priority=1 offered=1 refused=0 unresolved=0 bos=1 Resources=1` |
| 2026-10-26 | 0.0.1026.2042 | 单引擎复位缺省开，加 `-Session1 -GlExpect pass`：V14 处脚本自身出错退出，`ABORTED at step 79: 无法处理参数 'KmdComplete' 上的自变量转换`。此前各步全过，V11 通过 |
| 2026-10-26 | 0.0.1026.2102 | 合流内核与旧起点的用户态驱动，加 `-Session1 -GlExpect pass`，3 步失败：V11 `CreateSwapChainForComposition failed, step result 0x8007000e` 后退回软件呈现；V12 x86 探针交帧时 `NIR validation failed` 后 abort；V13 没有让出行 |
| 2026-10-26 | 0.0.1026.2243 | 内核与 D3D 用户态驱动同前，Vulkan 驱动更新，加 `-Session1 -GlExpect pass`：0 失败 |
| 2026-10-26 | 0.0.1026.2302 | 单引擎复位版本：1 步失败，V14 `device_alive=0`（复现工具设推迟太晚，阻塞组被超时复位），其余各步通过 |
| 2026-10-26 | 0.0.1026.2316 | 合流内核与另一版用户态驱动：2 步失败，V11 `CreateSwapChainForComposition failed, step result 0x8007000e`，V12 两个翻页模型子项 `CreateSwapChain (flip model) failed, hr=0x8007000e`，都是系统拒绝共享可显示缓冲 |
| 2026-10-26 | 0.0.1026.2328 | 单引擎复位版本：0 失败，V14 第一次通过；`EngineReset` = 0 时再运行一次也 0 失败 |
| 2026-10-27 | 0.0.1026.2337 | 退役前板上读数：合流内核与用户态驱动，`ScanSegMB` = 128：0 失败。V12 的窗口只有 256×256，查不出扫描段 256 MiB 时全屏大小的翻页窗口失败 |
| 2026-10-27 | 0.0.1027.0034 | 多架构 Vulkan 驱动包：10 步失败。V4 `RESULT devices=0 mali=0 exit=3`，加载器报取不到驱动库目录里 `vulkan_panfrost.dll`（ARM64X 转发 DLL）的 `vk_icdGetInstanceProcAddr`；V8～V11 跟着失败，V9 退回 `GDI Generic`；V3 `--load-icd` 与 V12 通过 |
| 2026-10-27 | 0.0.1027.0125 | 退役前板上读数：`ScanSegMB` = 256（系统打开直接翻转）：0 失败，V11 `fps 59.88` 没有退回，V14 通过 |
| 2026-10-29 | 0.0.1029.225、0.0.1029.232 | 两次回归都只有 `T4b-6` 的交回判据失败：两个口都亮，系统调了交回入口，驱动按设计拒绝。改判据后，同两份窗口离线重判都是 PASS |
| 2026-11-03 | 0.0.1103.707 | 只接第一个口：0 失败，96 步。`T4b-2n` 只取本次运行的日志段落后，缺省接受、按名拒绝与拒绝全部进程三项都 PASS；`T4b-6` 写出只亮一个口时的交回行，PASS |
| 2026-11-06 | 30.0.1106.1358 | 关闭硬件调度：86 个通过，2 个失败。`T4b-2p` 是曲面细分的已知失败；`T4b-2n` 是脚本误判，日志里的 `ACCEPT` 是同一时段系统进程 `dxgiadaptercache.exe` 写的 |
| 2026-11-06 | 30.0.1106.1358 | 打开硬件调度，带 `-SkipFaultInject`（整卡复位仍挂住）：85 个通过，3 个失败。`T4b-2p` 同上；`T4b-H3` 是判定过时，计数块有 `CreateHwQueue=124`、`SubmitCommandToHwQueue=7053`，系统不调 `CreateHwContext`；`T4b-3e` 是驱动没有上报页错误，见[页错误处理](../../../kmd/recovery/page-faults/testing.md) |
| 2026-11-07 | 30.0.1107.353 | 关闭硬件调度：87 个通过，1 个失败，是曲面细分的已知失败 `T4b-2p`。第二个口没有显示器 |
| 2026-11-07 | 30.0.1107.353 | 打开硬件调度，带 `-SkipFaultInject`（没有测整卡复位）：86 个通过，1 个失败，同样是 `T4b-2p`；`T4b-H3` 通过，`CreateHwQueue=125`。第二个口没有显示器 |
