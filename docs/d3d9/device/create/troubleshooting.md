# 设备创建排障

本文写 D3D9 建设备失败时怎么查。建设备的步骤、函数表与运行时的整表规则见[设备创建与函数表](README.md)（`D9-DEV-CREAT`）。

## 现象与处理

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| `CreateDeviceEx(HAL, …) hr=0x8876086a`，用户态日志的最后几行是 `panfrost screen ok`、`CreateDevice #1: ok … runtime-rule=<规则名> (0x…)`，紧跟 `DestroyDevice #1` | 函数表不合运行时的整表规则，运行时在 `pfnCreateDevice` 回 `S_OK` 之后拒收 | 看 `runtime-rule=` 与 `funcs: VolBlt/BufBlt/TexBlt/CreateResource/Flush/Present=` 的六位 | 按[运行时对函数表的整表校验](README.md#运行时对函数表的整表校验)改 `D3D9FillDeviceFuncs` |
| 同上，但 `runtime-rule=ok (0x00)`、六位是 `000000`，仍紧跟 `DestroyDevice #1` | 运行时还有本驱动没有收录的规则。规则只按电脑上的 `d3d9.dll` 10.0.26100.9549 收录，开发板上的版本不同（见下一节） | 进程设 `RK_UMD_D3D9_WIN7=1` 再运行一次作对照：Win7 档运行时不查这几条。Win7 档能建、WDDM1_3 档不能建，就是 WDDM1_3 档的规则；再反汇编开发板上那一版 `d3d9.dll` 的建设备函数 | 规则补进 `D3D9FuncTable.h` 的 `RuntimeFuncsViolations` 与单测 |
| `CreateDeviceEx` 回 0x8876086a，日志里没有 `CreateDevice #` 行，也没有 `CreateDevice: REJECT` 一类的行 | 运行时没调本驱动的 `pfnCreateDevice`：在查询能力时就停用了 HAL，或设备不在本驱动的适配器上 | 看 `GetDeviceCaps(HAL)` 的返回码（也是 0x8876086a 时是能力应答被运行时判错，见[能力应答](../../loading/caps/README.md)）；看探针的 `d3d9: using adapter` 行 | — |
| `CreateDeviceEx` 成功，但本进程的用户态日志只有 `OpenAdapter` 几行，没有 `panfrost screen ok` | 设备建在别的适配器上，运行时只向本驱动查询能力。开发板上 D3D9 的 0 号适配器可以是只显示的软件适配器，标识是 `driver="d3d10warp.dll" desc="Microsoft Basic Render Driver" vendor=0x1414 device=0x008c`（开发板实测），在它上面建的设备整个运行在 WARP 上 | 探针的 `d3d9: using adapter[N] … reason=` 行；`-ff` 的 `ff_umdlog … umd_devices=`；dwm 用户态日志的 `pv adapter scan:` 各行（见下一节） | 应用自己选适配器。探针缺省按驱动名选本 GPU（[d3d9probe](../../testing/d3d9probe/README.md)） |
| 同一个驱动包有时能建设备，有时每次 0x8876086a，重启 GPU 设备、断开第二个口、整机重启都不恢复 | 能建的那几次设备不在本驱动上，见下一节 | 比两次运行的 `adapter[0]: GetAdapterIdentifier` 行：`driver="d3d10warp.dll"` 时设备在 WARP 上，`driver="rk3588gpu_umd.dll"` 时才进本驱动 | 按前三行查本驱动那一次为什么失败 |
| 设了详细开关，日志头仍写 `=== log mode: key lines only, …` | 日志头第二行只写缺省口径与开关的名字，开没开不写在这一行 | 看紧跟日志头的 `=== log mode: verbose ON`，以及 `OpenAdapter: d3d9 log switches: trace=… verbose=…` 行。两个都是 0 时，检查进程环境变量的名字有没有带上引号一类的多余字符 | — |

## D3D9 的 0 号适配器跟着显示归属变

D3D9 每个显示源列一个适配器，0 号是主显示所在的那个。应用和探针缺省用 0 号，设备建在哪个驱动上取决于此时谁占着显示。这一条由开发板上的两组实测对出（见下表）[推断]。

开发板实测的两种状态：

| 状态 | 内核适配器（`pv adapter scan:` 行的 `type=`） | D3D9 的适配器 | 建设备 |
|---|---|---|---|
| 本 GPU 是 POST 设备 | 本 GPU `0x10b`（渲染、显示、POST），WARP `0x105`；没有别的显示适配器 | 0 号、1 号都是 `rk3588gpu_umd.dll`（单屏时只有 0 号） | 进本驱动的 `pfnCreateDevice` |
| 本 GPU 不是 POST 设备 | 本 GPU `0x103`（渲染、显示，没有 POST 位），另有一个 `0x106`（只显示、软件设备、1 个源），WARP `0x105` | 0 号是那个只显示适配器（`d3d10warp.dll`，GetAdapterLUID 与 `0x106` 那一行的 LUID 相同），1 号才是本驱动 | 0 号上的设备建在 WARP 上，本驱动不建设备 |

- 类型的位：`0x1` 渲染、`0x2` 显示、`0x4` 软件设备、`0x8` POST、`0x100` ACG [SDK: shared/d3dkmthk.h:1991-2001]。
- `0x106` 那个适配器是基本显示驱动 [推断]：它只显示、是软件设备、有 1 个源，与[适配器启动](../../../external/dxgkrnl/adapter-startup.md)里"没有 POST 设备时基本显示驱动占着固件帧缓冲"相符。
- 开发板实测：GPU 设备热更新（装包时 `start device: OK 0 -> 1`，不重启系统）之后进入"不是 POST 设备"的状态；之后又回到"是 POST 设备"的状态，整机重启后也是这个状态。哪一次重启 GPU 设备让它回来的没有记录。
- 整机重启后本 GPU 是 POST 设备，这是常态，本驱动在常态下要能建设备。热更新之后那段时间能建设备，是因为设备由 WARP 建，不是本驱动的状态不同。

## 受持久状态影响的步骤

从应用调 `CreateDeviceEx` 到本驱动交回设备，下面几步的结果取决于进程以外、会留到下一个进程甚至下一次开机的状态：

| 步骤 | 依赖的状态 | 状态在哪、什么时候变 | 日志里怎么看 |
|---|---|---|---|
| 运行时选适配器 | 谁占着主显示（POST 设备、基本显示驱动在不在、显示拓扑） | 内核；GPU 设备重启、热更新、换拓扑、整机重启时变 | 探针的 `d3d9: using adapter` 与 `adapter[N]: GetAdapterIdentifier` 行；dwm 日志的 `pv adapter scan:` 行 |
| `OpenAdapter` 放行 | 拒绝名单 `rk_umd_deny.txt`、总开关文件 `C:\rock5t\rk_umd_off.txt` | 文件；随装包或手工改 | `OpenAdapter: ACCEPT process …` 或拒绝行 |
| 运行时查询能力并决定用不用 HAL | 运行时 `d3d9.dll` 的版本 | 系统文件；Windows 更新时变 | `GetDeviceCaps(HAL)` 的返回码 |
| 建屏、建上下文 | 内核驱动与 GPU 的状态 | 内核；GPU 设备重启或整机重启时清掉 | `panfrost screen ok` 或 `CreateDevice: d3d10_create_device_screen failed …`、`CreateDevice: context_create failed …` |
| 运行时查函数表 | 运行时 `d3d9.dll` 的版本 | 系统文件；Windows 更新时变 | `CreateDevice #n: ok … runtime-rule=…` 之后是否紧跟 `DestroyDevice #n` |

- 本驱动的 D3D9 开关（`RK_UMD_D3D9_WIN7`、`RK_UMD_D3D9_CAPS_R1`、`D3D10UMD_D3D9_TRACE`）只读进程环境变量，不留到下一个进程。
- 详细开关文件 `C:\rock5t\tmp\rk_umd_verbose.txt` 留到删掉为止，但只改写哪些日志，不改建设备的结果。
