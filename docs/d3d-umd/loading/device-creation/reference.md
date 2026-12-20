# 设备创建的接口、开关与日志

上级：[设备创建与功能等级](README.md)。

## 入口

| 入口 | 做什么 | 代码 |
|---|---|---|
| `OpenAdapter10` | 判拒绝名单、判 `Interface`、记适配器；只填 `pfnCalcPrivateDeviceSize`、`pfnCreateDevice`、`pfnCloseAdapter` | `Adapter.cpp` |
| `OpenAdapter10_2` | 同上，另在 1.1 适配器函数表上填 `pfnGetSupportedVersions`、`pfnGetCaps`；`Interface` 按 MSDN 忽略 | `Adapter.cpp` |
| `CloseAdapter` | 释放适配器记录；最后一个适配器关闭时注销分配日志 | `Adapter.cpp` |
| `CalcPrivateDeviceSize` | 返回 `sizeof(Device)` | `Device.cpp` |
| `CreateDevice` | 建设备、建屏、填函数表 | `Device.cpp` |
| `DestroyDevice` | 冲一次、拆上下文与屏 | `Device.cpp` |

- `GetSupportedVersions` 先看调用方给的槽位够不够，不够返回 `E_OUTOFMEMORY`，够就返回条数与版本值。
- `GetCaps` 先把出参清零。处理 `D3D11DDICAPS_3DPIPELINESUPPORT`（类型 130）且 `DataSize` 不小于结构大小的情况；D3D11.1 开关打开时另应答 11.1 新增的五类（见 [D3D11.1 接口](../d3d11-1/reference.md)），其余类型返回全 0 与 `S_OK`。

## 报的接口版本

回退开关关着时报含 11.1 的 7 项（D3D11.1 开关关着时 6 项；11.0 的两个接口不报），回退开关开着时报前 3 项（`UmdPolicy.h` 的 `SupportedDDIVersions`；`Adapter.cpp` 的 `GetSupportedVersions`）。接口档开关 `RK_UMD_DDI` 不设时缺省 26，报 12 项；为 `111`、适配器键 `RK_UMD_DDI111` 等于 `1` 或两处关闭文件命中时报 7 项；为 `13` 时在 11.1 之后追加 WDDM 1.3 一项（8 项），为 `20` 及以上时再追加后面各档（最多 12 项）。判定次序：环境变量 → 适配器键 → 旧固定路径 → DLL 同目录；判定与字节串比较见 `UmdPolicy.h` 的 `DdiLimitFromEnv`、`EvaluateDdiLimit`。

| 次序 | 版本 | 值（`GetSupportedVersions` 返回的原值） | 依据 |
|---|---|---|---|
| 0 | D3D10.0 | `0x000a000100040000` | `[SDK: um/d3d10umddi.h:7687-7689]`；开发板实测：日志第 1 项就是这个值 |
| 1 | D3D10.0_x | `0x000a000600000000` | `[SDK: um/d3d10umddi.h:7724-7726]` |
| 2 | D3D10.0_7 | `0x000a000900000000` | `[SDK: um/d3d10umddi.h:7748-7750]` |
| 3 | D3D10.1 | `0x000a000200010000` | `[SDK: um/d3d10umddi.h:7697-7699]` |
| 4 | D3D10.1_x | `0x000a000700000000` | `[SDK: um/d3d10umddi.h:7736-7738]` |
| 5 | D3D10.1_7 | `0x000a000a00000000` | `[SDK: um/d3d10umddi.h:7754-7756]` |
| 6～8 | D3D11.0、D3D11.0_7、D3D11.1 | 见 [D3D11.1 接口](../d3d11-1/reference.md#接口版本与能力应答) | 同上 |
| 9 | WDDM 1.3 | `0x000b001000010000` | `[SDK: um/d3d10umddi.h:7797-7800]`；接口值 `0x000b0010`、构建号 1 |
| 10～13 | WDDM 2.0、2.1、2.2、2.6 | `0x000b002000090000`、`0x000b002200020000`、`0x000b002300050000`、`0x000b002700040000` | `[SDK: um/d3d10umddi.h:7806-7920]`；缺省 26 全报，`RK_UMD_DDI` 为 `20` 及以上时追加 |

- 这张表是 `UmdPolicy` 的纯函数常量（值对 WDK 头有 `static_assert` 对齐）；`State.h` 的 `SUPPORT_D3D10_1` 宏只管 `OpenAdapter10` 收不收，`SUPPORT_D3D11` 保持 0（legacy 入口不收 11.x）；11.x 的设备函数表编进来，收不收在运行时由 D3D11.1 开关定。
- D3D11.1 开关开着、报出 7 项后，运行时会拿 D3D11.1 的接口项来建设备；`CreateDevice` 收 11.1 接口并填 11.1 函数表（11.1 之前的 11.x 接口写原因回 `E_FAIL`），本构建共 155 项（不含 `#ifdef D3D10PSGP` 的两个槽），全部有实现或桩；文档里常写的 157 是含那两个槽的头文件口径（见 [D3D11.1 接口](../d3d11-1/reference.md#建设备与函数表)）。
- `RK_UMD_DDI=13` 时报告里多一项 WDDM 1.3，运行时用 `Interface=0x000b0010` 建设备；`CreateDevice` 收这一档并填 1.3 表（前 155 项同 11.1，尾部 9 个新槽里 7 个平铺入口已接上、两个标记入口不做事，两个槽换签名，见 [WDDM 1.3 接口表](../../../d3d11/optional/ddi-1-3/README.md)）。`RK_UMD_DDI` 报到 `20` 及以上（含缺省 26）时，`CreateDevice` 按接口选填 2.0、2.1、2.2、2.6 四档表；电脑上的软件设备在之后的软件 KMT thunk 路径失败（`KMTQAITYPE_WDDM_2_0_CAPS` 回 `STATUS_NOT_IMPLEMENTED`），硬件适配器不受这条路径影响，见 [WDDM 2.x 接口表](../../../d3d11/optional/ddi-2-x/README.md)与[测试](../../../d3d11/optional/ddi-2-x/testing.md)。
- `GetCaps` 的 3D 管线支持值按 `1 << 档位` 编码：10_0 是 0、10_1 是 1、11_0 是 2 `[SDK: um/d3d10umddi.h:7291-7315]`。
- 回退开关关着时报 10_0 与 10_1 两档，回退开关开着时报 0；D3D11.1 开关不改这个值。第二段起缺省硬件屏另报 11_0 与 11_1，共 `0xF`；软件屏、几何着色器关与两个关闭开关把上限压到 10_1 时报 `0x3`，压到 11_0 时报 `0x7`。开发板实测（第二段之前）：缺省日志是 `GetCaps: 3DPIPELINESUPPORT Caps=0x3`。第二段之后的档位行与关闭开关见[功能等级上报](../../../d3d11/feature-level/reporting/README.md#档位缺省关闭开关与测试开关)。
- `D3D11DDICAPS_SHADER`（类型 129）的计算位：报告的最高档到 11_0 及以上时报 `0x2`，只报 10_x 时全 0。

## `CreateDevice` 的返回码

| 情形 | 返回值 | 代码 |
|---|---|---|
| `Interface` 不在可收的项里（10.1 三项要回退开关关着；11.0 / 11.1 三项要 D3D11.1 开关开着且回退开关关着；WDDM 1.3 一项还要 `RK_UMD_DDI` 的上限不低于 `13`；WDDM 2.0 / 2.1 / 2.2 / 2.6 各一项还要上限分别不低于 `20` / `21` / `22` / `26`，且核心层回调带 `pfnSetErrorCb`） | `E_FAIL` | `Device.cpp` 的 `CreateDevice` |
| 建屏失败 | `E_FAIL` | 同上 |
| 缺省模式下选中 11_x 档的整套核对不过 | `E_FAIL`，日志写 `REJECT device pipeline level …` | 同上 |
| gallium 上下文无法创建 | `E_OUTOFMEMORY` | 同上 |
| 硬件屏建成 | `S_OK` | 同上 |
| 软件屏建成 | `DXGI_STATUS_NO_REDIRECTION` | 同上 |

- 建屏失败按"适配器不可用"报 `E_FAIL`，不按内存不足报。

## 开关

| 名称 | 取值 | 缺省 | 作用 | 什么时候读 | 代码 |
|---|---|---|---|---|---|
| 环境变量 `RK_UMD_FL100` | 字符串 `1` | 不设 | 只上报 D3D10.0 的 3 项，`GetCaps` 返回 0 | 每次打开适配器 | `X3Smoke.cpp` 的 `x3_fl100_switch` |
| 文件 `C:\rock5t\rk_umd_fl100.txt` | 存在且不是目录 | 不存在 | 同上 | 每次打开适配器 | 同上 |
| DLL 同目录的 `rk_umd_fl100.txt` | 存在且不是目录 | 不存在 | 同上 | 每次打开适配器 | 同上 |
| 适配器键的 `REG_DWORD` | 值名 `RK_UMD_FL100`（`UmdPolicy.h` 的 `D3D10UMD_FL100_REG_VALUE_W`） | 不设 | 同上；排在环境变量之后、两处旧文件之前，打开返回后的重读读到值时由它赢 | 每次打开适配器，首次返回 `D3DDDIERR_INVALIDHANDLE`（值不存在或此时读不到）时由 `GetSupportedVersions` 再读一次 | `Adapter.cpp` 的 `AdapterReadFl100Registry`、`AdapterRereadFl100Registry` |
| 适配器键的 `REG_DWORD` `VideoDecodeH264` | `1` 开，其余与不设关 | 不设（关） | 报不报 H.264 解码 profile，见 [D3D11 视频能力](../../../video/d3d11-video/caps/reference.md)第 2 节 | 每个设备第一次查视频 profile 时读一次，记在该设备的视频记录上 | `VideoCaps.cpp` 的 `ReadAdapterSwitch` |
| 适配器键的 `REG_DWORD` `VideoDecodeHevc` | 同上 | 不设（关） | HEVC 两个 profile 的开关（当前寄存器库未就绪，开了也不报），同上 | 同上 | 同上 |
| 适配器键的 `REG_DWORD` `VideoVpHw` | `0` 关，其余与不设开 | 不设（开） | 视频处理是否交给 RGA3：为 0 时全部在 GPU 上画，见 [D3D11 视频处理](../../../video/d3d11-video/rga-iep/reference.md)；分流对应用不可见，能力答复不变 | 每个设备第一次查视频 profile 时读一次（与两个解码开关同一步），记在该设备的视频记录上；D3D9 在它读视频开关的同一处读 | `VideoCaps.cpp` 的 `ReadAdapterSwitch`、`VideoCaps.h` 的 `VpHwAllowed`；D3D9 一侧 `D3D9VideoCaps.cpp` |
| 环境变量 `RK_UMD_NOABORTHOOK` | 字符串 `1` | 不设（装 abort 钩子） | 关掉 DLL 加载时装上的 abort 钩子；与故障注入 `RK_UMD_TESTABORT`（装完立刻 `abort()`）互为对照 | 进程加载 DLL 时 | `Debug.cpp` 的 `x1env_is` |
| 环境变量 `RK_D3D10_SW` | 字符串 `1` | 不设 | 用 softpipe 软件屏，不用 panfrost 屏 | 每次建设备 | `d3d10_gdi.c` 的 `d3d10_create_device_screen` |
| 环境变量 `RK_D3D10_FAKE_SCREEN` | 字符串 `pan10` | 不设 | 电脑上按 Mali-G610 的格式表回答格式问题，资源仍交软件屏 | 进程内第一次格式问答 | `Device.cpp` 的 `CheckFormatSupport` |
| 环境变量 `RK_UMD_FL11` | 恰好 `1` 是测试开关；恰好 `0` 是退到 10_1 的关闭开关 | 不设 | `1`：照报到 11_1，预核与整套核对只写日志；`0`：最高档压到 10_1 | `GetCaps`（类型 130、129）每次现读；`CreateDevice` 按适配器读一次（测试开关每次 `CreateDevice` 现读） | `UmdPolicy.h` 的 `PipelineSupportCaps`、`FlLevelCapFor`；`X3Smoke.cpp` 的 `d3d10umd_fl11_enabled`、`d3d10umd_fllevel_cap` |
| 文件 `C:\rock5t\rk_umd_fl11_off.txt`、DLL 同目录的 `rk_umd_fl11_off.txt` | 存在且不是目录 | 不存在 | 最高档压到 10_1 | 同上 | 同上 |
| 适配器键的 `REG_DWORD` `RK_UMD_FL11` | `1` 关（压到 10_1），其余与不设不动 | 不设 | 最高档压到 10_1 | 打开时读一次；打开返回后由 `GetSupportedVersions` 重判（与其它适配器键同一次），`GetCaps` 与 `CreateDevice` 用适配器上的结论 | `X3Smoke.cpp` 的 `d3d10umd_fllevel_cap` |
| 环境变量 `RK_UMD_FL111`、适配器键的 `REG_DWORD` `RK_UMD_FL111`、`C:\rock5t\rk_umd_fl111_off.txt`、DLL 同目录的 `rk_umd_fl111_off.txt` | 环境变量恰好 `0`；适配器键等于 `1`；文件存在且不是目录 | 不设/不存在 | 最高档压到 11_0 | 同上 | 同上 |
| 环境变量 `RK_UMD_DDI` | `111`、`13`、`20`、`21`、`22`、`26` | 不设（缺省 26） | 接口档上限：决定 `GetSupportedVersions` 报到哪一档，也决定 `CreateDevice` 收不收 1.3 与 2.x 接口；`111` 是关闭开关 | 每次 `GetSupportedVersions` 与 `CreateDevice` 现读 | `UmdPolicy.h` 的 `DdiLimitFromEnv`；`Adapter.cpp` 的 `GetSupportedVersions`；`Device.cpp` 的 `CreateDevice` |
| 适配器键的 `REG_DWORD` `RK_UMD_DDI111` | `1` | 不设 | 与 `RK_UMD_DDI=111` 同：接口档压回 111（报 7 项） | 打开时读一次；打开返回后由 `GetSupportedVersions` 重判（此时适配器键读得到），`CreateDevice` 用适配器上的结论 | `UmdPolicy.h` 的 `EvaluateDdiLimit`；`X3Smoke.cpp` 的 `d3d10umd_ddi_limit` |

- `RK_UMD_DDI` 另有适配器键 `RK_UMD_DDI111` 与两处关闭开关：`C:\rock5t\rk_umd_ddi111.txt`、DLL 同目录的 `rk_umd_ddi111.txt`，读法与优先次序同 D3D11.1 接口的关闭开关（环境变量 → 适配器键 → 旧固定路径 → DLL 同目录）。
- 四处回退开关（环境变量、适配器键、两处旧文件）任一命中就只上报 10.0。都没命中时，日志写出查过的来源。
- 开发板核对：开关文件一放进去，下一次打开适配器就输出 `fl101 switch: OFF … [changed]`，接着 `Caps=0x0`、`reporting 3 versions`、`Interface=0x000a0009`。
- 回退开关只在打开适配器时读，适配器键那一路在打开返回后的 `GetSupportedVersions` 里补读一次；已经用着本适配器的进程要重开才生效。
- 两个关闭开关在 `GetCaps`（类型 130、129）每次现读，`CreateDevice` 在本适配器第一个设备时读一次并记在适配器上；测试开关每次 `CreateDevice` 现读。进程内改环境变量后下一次 `GetCaps` 就生效，`CreateDevice` 读的是本适配器记下的答案，重开适配器才更新；dwm 用文件或适配器键，重建 dwm 或重启后生效。
- 两个关闭开关内按 env → 适配器键 → 旧固定路径 → DLL 同目录取，前面的赢；两个开关同时在场时取更低的一档（退到 10_1 先判）。
- `RK_D3D10_FAKE_SCREEN` 只给电脑上的复现与回归用，开发板上不设。
- 进程内退路不是开关：运行时拒过一次 10.1 设备后，本进程后续打开适配器只上报 10.0，直到进程退出（`X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected`）。
- 停用整套驱动用另一个开关，见[拒绝名单](../allowlist/README.md)的"`*` 与 `!*`"一节。

## 日志行

缺省只写关键行。日志文件的位置、大小上限、详细开关与采样口径见 `UmdPolicy.h` 第二节与 `Debug.cpp` 的文件头。

- 关键行的落盘（`FlushFileBuffers`）缺省距前一次落盘满 1000 ms 才做一次：零星的关键行写完即落盘，成串的行（例如 D3D11 运行时建设备时的格式问答，一个进程约 425 行）合并成一次，串尾不满 1000 ms 的行在整机蓝屏时可能丢。文件头与崩溃现场照旧写完即落盘。口径的判定在 `UmdPolicy.h` 的 `KeyLineFlushDue`。
- 逐行落盘是排查整机蓝屏用的开关：环境变量 `RK_UMD_LOG_FLUSH=each`，或文件 `C:\rock5t\tmp\rk_umd_log_flush_each.txt` 存在（与详细开关同一次每 5 s 复核，对已在运行的 dwm 也生效）。文件头第二行写明本进程用的口径（`key lines flushed to disk at most once per 1000 ms` 或 `after each key line`），中途切换时另写一行 `=== key lines: …`。
- 运行时认下第一台设备时写一行 `log: key-line flushing after the runtime format checks, <n> ms after the log opened: <行数> key lines, <次数> flushes (<口径>), <合计> ms in FlushFileBuffers, slowest <最慢> ms; flushing each key line would take about <估算> ms`。估算值是这些关键行逐行落盘按实测平均用时要花的毫秒数，用来判建设备慢不慢在日志落盘上。

| 行 | 含义 | 代码 |
|---|---|---|
| `OpenAdapter10_2: Interface=0x… Version=0x…` | 运行时给的接口版本与版本号原值 | `Adapter.cpp` 的 `OpenAdapter10_2` |
| `fl101 switch: on -> report D3D10.0 + D3D10.1 DDI (FL 10_1) (…)` | 本次打开适配器的开关答案，括号里是查过的三处 | `X3Smoke.cpp` 的 `d3d10umd_fl101_enabled` |
| `GetSupportedVersions: reporting N versions` 与 `[i] 0x…` | 报告了哪几项。D3D11.1 开关打开时 N = 9（接口档关闭时），接口档缺省 26 时 N = 14 | `Adapter.cpp` 的 `GetSupportedVersions` |
| `GetCaps: 3DPIPELINESUPPORT Caps=0x3` | 3D 管线支持的值。缺省硬件屏是 `0xf`，软件屏是 `0x3`，退到 11_0 是 `0x7`，回退开关是 0 | `Adapter.cpp` 的 `GetCaps` |
| `GetCaps: fl level: highest 11_1 (3) (source default, precheck 11_1, test switch off)` | 报告的最高档、起作用的那一处（关闭开关或测试开关）、预核结论与测试开关的答案。前 3 次全写，之后按采样口径；变了必写并带 ` [changed]` | `Adapter.cpp` 的 `GetCaps` |
| `GetCaps: fl11 switch: on -> report FL 11_0 and 11_1 in 3DPIPELINESUPPORT (env RK_UMD_FL11=1)` | 功能等级测试开关开着。只认进程环境变量恰为 `1`；关的时候不输出，行尾 ` [changed]` 的口径同其它开关 | `X3Smoke.cpp` 的 `d3d10umd_fl11_enabled` |
| `CreateDevice: device pipeline level 11_1 (3, Flags=0x…, source default)` | 运行时选中的 3D 管线等级（档名加数值）、`Flags` 原值与来源。每次 `CreateDevice` 都写 | `Device.cpp` 的 `CreateDevice`；`UmdPolicy.h` 的 `Extract3DPipelineLevel` |
| `CreateDevice: REJECT device pipeline level …: item=… subject=… stage=… required=… actual=…` | 缺省模式下选中的这一档整套核对不过。对象、项名、字段、阶段、要求值与实际值；同一原因第一次写全，之后带次数 | `Device.cpp` 的 `CreateDevice` |
| `CreateDevice: Interface=0x… Version=0x… Flags=0x…` | 运行时建设备时给的接口与标志 | `Device.cpp` 的 `CreateDevice` |
| `CreateDevice: pKTCallbacks=… WDDM2 callbacks (1 = non-NULL): …` | 九个 WDDM 2 回调有没有 | 同上 |
| `CreateDevice: offer/reclaim callbacks (1 = non-NULL): …` | 五个让出与收回回调有没有 | 同上 |
| `CreateDevice: D3D10.1 DDI device (FL 10_1)` | 收下的是 10.1 接口。运行时拒绝时也会输出，不能当判据 | 同上 |
| `CreateDevice: WDDM1.3 DDI device (FL …)` | 收下的是 WDDM 1.3 接口（`Interface=0x000b0010`，要接口档开关上限不低于 `13`） | 同上 |
| `CreateDevice: using the WDDM 1.3 DDI device funcs table (…)` | 1.3 表已填：前 155 项同序、尾部 9 个新槽（7 个平铺入口已接上、两个标记入口不做事）、查询入口用 1.3 签名 | `DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm1_3` |
| `CreateDevice: WDDM2.6 DDI device (FL …)`（档位名取 `WDDM2.0`、`WDDM2.1`、`WDDM2.2`、`WDDM2.6` 之一） | 收下的是 WDDM 2.x 接口（`Interface` 为 2.0、2.1、2.2、2.6 之一，要接口档上限与核心层回调满足） | `Device.cpp` 的 `CreateDevice` |
| `CreateDevice: using the WDDM 2.6 DDI device funcs table (…)`（档位名取 `2.0`、`2.1`、`2.2`、`2.6` 之一） | 2.x 表已填：公共前部同序，尾部补本档新槽 | `DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm2_0`、`2_1`、`2_2`、`2_6` |
| `CreateDevice: REJECT Interface=0x… Version=0x… (<原因>; fl101=…, d3d11=…, RK_UMD_DDI=…)` | 2.x 设备被拒。原因按序取：接口高于 2.6 时 `the requested higher-version device funcs table is not implemented`；回退开关关着时 `a WDDM 2.x device requires fl101 to be enabled`；D3D11.1 开关关着时 `a WDDM 2.x device requires d3d11 to be enabled`；接口档上限不够时 `the WDDM 2.x interface exceeds the configured RK_UMD_DDI limit`。括号里另带三处开关与上限 | `Device.cpp` 的 `CreateDevice` |
| `CreateDevice: REJECT object=… field=pWDDM2_xUMCallbacks value=… pfnSetErrorCb=0: a WDDM 2.x device requires a core-layer error callback` | 2.x 核心层回调缺 `pfnSetErrorCb`，拒绝建设备 | 同上 |
| `CreateDevice: DXGI base table 1.1 (pfnResolveSharedResource filled)` | 运行时给的是 1.1 表，第 8 项已填 | 同上 |
| `d3d10_panfrost_create_device_screen: panfrost screen ok (xctx=…, gpu_id=0x…)` | panfrost 屏建成，带回调传输上下文与 GPU 型号 | `d3d10_panfrost.c` 的 `d3d10_panfrost_create_device_screen` |
| `fl101: runtime accepted the FL 10_1 device …` | 运行时认下了 10.1 设备。每进程一行 | `Device.cpp` 的 `CreateDevice` |
| `fl101 fallback: … -> report the D3D10.0 DDI only for the rest of this process` | 10.1 设备被判失败，本进程退回 10.0。括号里是最后一次格式问答 | `Device.cpp` 的 `DestroyDevice`；`X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected` |
| `CreateDevice: REJECT Interface=0x… (SUPPORTED: …)` | 接口不在可收的项里 | `Device.cpp` 的 `CreateDevice` |
| `d3d10_create_device_screen failed` | panfrost 建屏失败，设备没建出来 | `Device.cpp` 的 `CreateDevice` |
