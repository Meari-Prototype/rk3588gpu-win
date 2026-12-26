# D3D 用户态驱动在来宾里的开关与日志

上级：[D3D 用户态驱动](README.md)。本文写本模块在来宾里用到的开关：每一处的名字、取值、谁优先、什么时候生效，以及读开关写出的日志行。逐项写，供上板判读。

## 功能级别退回 10.0 的四处来源

这个开关让驱动只报 D3D10.0 的 DDI，运行时据此给功能等级 10_0，探针的 `fl=` 变成 `10_0`。四处来源按下面的次序判，第一处命中就开；四处都没命中就不开（`src/gallium/frontends/d3d10umd/common/X3Smoke.cpp` 的 `x3_fl100_switch`）。

| 次序 | 来源 | 名字 | 取值 |
|---|---|---|---|
| 1 | 环境变量 | `RK_UMD_FL100` | 恰好 `1` |
| 2 | 适配器键的注册表值 | `RK_UMD_FL100` | `REG_DWORD` 等于 `1` |
| 3 | 旧固定路径文件 | `C:\rock5t\rk_umd_fl100.txt` | 文件存在 |
| 4 | DLL 同目录文件 | `rk_umd_fl100.txt` | 文件存在 |

- dwm 由 winlogon 启动，无法获得调用方设的环境变量；文件与适配器键这两路在 dwm 里都能用。
- 注册表这一路在宿主与来宾上用同一个查询。来宾里由宿主一侧的驱动实例回答，来宾里不用放开关文件。开发板实测：宿主适配器键设 `RK_UMD_FL100` = 1 时，来宾 `fl=10_0`；删除后回到宿主当时的缺省功能等级（`fl=10_1`）。
- 每次打开适配器读一次。打开期间的适配器键查询回 `0x88760873`（`D3DDDIERR_INVALIDHANDLE`，值不存在或此时读不到），开关链那时读到的是"没设"、回去看两处旧文件；`GetSupportedVersions` 在打开返回后再读一次，这次读到值就按它重判，适配器键因此赢过旧文件。改注册表或放删文件后重开进程即生效，已经在用本驱动的进程要重启。

其它开关也先看环境变量、再看适配器键的 `REG_DWORD`，旧固定路径文件与 DLL 同目录文件排在后面：D3D11.1 接口 `RK_UMD_D3D11`、功能等级两个关闭开关 `RK_UMD_FL11`/`RK_UMD_FL111`、接口档关闭值 `RK_UMD_DDI111`、每进程开关 `RK_UMD_NOCOMP`/`RK_UMD_BLTGPU`/`RK_UMD_MPO`。例外是总开关 `RK_UMD_OFF`：它只在打开适配器时的放行门上判，那里适配器键查询回 `0x88760873` 读不到，实际仍以环境变量与两处文件为准。见 [D3D 用户态驱动 › 开关与日志](../../../d3d-umd/loading/README.md) 与[设备创建与功能等级 › 开关](../../../d3d-umd/loading/device-creation/reference.md)。

## 注册表这一路的键与值

| 项 | 取值 |
|---|---|
| 键 | 适配器键（`D3DDDI_QUERYREGISTRY_ADAPTERKEY`）。宿主上是 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<实例号>`，实例号是四位数字 |
| 值名 | `RK_UMD_FL100` |
| 类型 | 只认 `REG_DWORD`。类型或长度不是 4 字节的值按没设处理 |
| 取值 | `1` = 只报 10.0；`0` 与其它值 = 不动 |
| 读法 | `pfnQueryAdapterInfoCb2` + `D3DDDICB_QUERYADAPTERINFO2`，查询类型是注册表查询，`D3DDDI_QUERYREGISTRY_INFO.QueryType` 是适配器键 `[SDK: um/d3dumddi.h:3407-3419、:4629-4640][SDK: shared/d3dukmdt.h:2028-2064]` |
| 路径翻译 | 不翻译（`QueryFlags` 全 0）。读的是 4 字节的值，不是文件路径 |
| 物理适配器 | 0。来宾的 DXGI 适配器表里有两个本 GPU 适配器（LUID `0x00000000:0x0001f4e5` 与 `0x00000000:0x0001f68d`），另有 `Microsoft Basic Render Driver`；驱动选第一个本 GPU 适配器，为开发板实测 |

选适配器键而不是服务键的 `Parameters`：适配器键是系统按设备实例给的，来宾里也有这一个实例键；服务键的 `Parameters` 在来宾里读到的可能是宿主安装服务时的副本 `[推断]`。开发板实测：宿主适配器键设 `RK_UMD_FL100` = 1 时，来宾 `fl=10_0`，即来宾读得到适配器键的值。没有在来宾里读服务键 `Parameters` 的开发板记录。

## 日志行

读开关写一行，不受详细开关控制：结果变化时写一行。打开返回后的重读另写一行，前缀同为 `reg switch RK_UMD_FL100`，时机是 `GetSupportedVersions`。上板按开头 `reg switch RK_UMD_FL100` 找这两行。

| 情形 | 原文 |
|---|---|
| 值 = 1 | `reg switch RK_UMD_FL100=1 (adapter key, REG_DWORD): report the D3D10.0 DDI only` |
| 值是别的 | `reg switch RK_UMD_FL100=0 (adapter key, REG_DWORD): no fallback requested` |
| 值不存在 | `reg switch RK_UMD_FL100: not set (the adapter key has no such value, or the runtime reports its type as not REG_DWORD); the three file sources decide` |
| 长度不是 4 字节 | `reg switch RK_UMD_FL100: not set (the value is not a 4-byte REG_DWORD: 8 bytes); the three file sources decide` |
| 回调自身失败 | `reg switch RK_UMD_FL100: not read (pfnQueryAdapterInfoCb2 returned 0x80070057); the three file sources decide` |
| 打开中回 `0x88760873` | `reg switch RK_UMD_FL100: not read (pfnQueryAdapterInfoCb2 returned 0x88760873, D3DDDIERR_INVALIDHANDLE: the D3D11 runtime's code for STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034, no such value in the adapter key, and for STATUS_INVALID_HANDLE 0xC0000008, see its QueryAdapterInfo journal entry); the three file sources decide, read again after OpenAdapter returns` |
| 打开后仍是同一返回码 | `reg switch RK_UMD_FL100: not set (pfnQueryAdapterInfoCb2 returned 0x88760873, D3DDDIERR_INVALIDHANDLE, again after OpenAdapter returned: the D3D11 runtime's code for STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034, no such value in the adapter key); the three file sources decide` |
| 运行时没给回调 | `reg switch RK_UMD_FL100: not read (the runtime gave no pfnQueryAdapterInfoCb2, DDI older than WDDM 2.4); the three file sources decide` |
| 请求换了键或查询类型 | `reg switch RK_UMD_FL100: not read (the query asked for another key or another query type); the three file sources decide` |
| 返回状态不在表内 | `reg switch RK_UMD_FL100: not set (unexpected registry query status 3); the three file sources decide` |

- "not set" 与 "not read" 都按没设处理，开关的结果回到前三路文件与环境变量。
- "请求换了键或查询类型"不会出现在正常路径上。查询固定用适配器键加注册表查询，走到这一行说明请求的构造与 SDK 不再一致（`src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `ParseAdapterRegistrySwitch`）。
- 值不存在与类型不对在回执里分不开。回执只有 `Status` 与 `OutputValueSize` 两个字段，`FAIL` 一种状态同时表示"没有这个值"和"类型与请求的 `REG_DWORD` 不符"。两者合成一行，不猜原因 `[SDK: shared/d3dukmdt.h:2050-2064]`。
- 长度信号有两个：回执要的字节数超过请求（`BUFFER_OVERFLOW`），或成功后给的字节数不是 4。

### `0x88760873` 是什么

`0x88760873` 是 `D3DDDIERR_INVALIDHANDLE`。它由 `MAKE_D3DDDIHRESULT(2163)` 生成：设施码 `0x876`、错误码 2163（0x873）`[SDK: um/d3dumddi.h:4717、:4726]`。

D3D11 运行时把内核查询的几种失败都换成这个码交给驱动，其中有 `STATUS_OBJECT_NAME_NOT_FOUND`（`0xC0000034`，适配器键里没有这个值）与 `STATUS_INVALID_HANDLE`（`0xC0000008`），驱动分不出是哪一种；内核原码在运行时的 `JournalEntry` 事件里。开发板实测：值不存在时，打开期间有 `Code=0xC0000034` 的 `JournalEntry`；值设为 1 时，进程第一次打开适配器同样回这个码，后一次打开读到值；值不存在时，打开返回后的查询仍返回这个码，值存在时返回成功。因此打开中收到它写 `not read`，打开后的第二次查询仍回这个码时写 `not set`。判定重读时机看 `GetSupportedVersions` 里那一行：设值时是 `reg switch RK_UMD_FL100=1`，删掉后是 `not set`；这两行出现即证明重读在打开返回后执行。依据见 [D3D 一侧的设计 › 为什么读两次](design.md#为什么读两次)。

## 适配器识别的日志行

打开适配器时先写一行 `pv adapter scan: <个数> adapter(s)`。随后每个适配器写一行 `pv adapter scan: [<下标>] luid=<高>:<低> sources=<个数> type=<类型> render=<0/1/?> display=<0/1/?> verdict=<判定>`。最后写一行 `pv adapter: 0/1`。`render=` 与 `display=` 是 `D3DKMT_ADAPTERTYPE` 的 `RenderSupported` 与 `DisplaySupported`。类型查询失败时两位不可读，写 `?`。verdict 有四种写法。`verdict=ours ('QKGR' reply)` 是渲染侧的本驱动。`verdict=not ours (display side of our driver: 'QKGR' reply, RenderSupported=0)` 是本驱动的显示侧，跳过。`verdict=not ours (reply magic 0x..., not 'QKGR')` 与 `verdict=not ours (private query failed, nt=...)` 都不是本驱动。`verdict=indirect display device (...)` 是间接显示设备。前缀 `pv adapter:` 的两类行原文与读法见 [README.md](README.md)。

逐适配器的行只在枚举结果变化时重写，最后一行只在结果变化时重写。一个进程打开几次适配器时，后几次不重复写同样的行。

## 读的顺序

1. 打开适配器，进程名单门放行之后。
2. 读适配器键的 `RK_UMD_FL100`，写上面那一行。回 `0x88760873` 时写 `not read`，并留待第 4 步重读。
3. 判四处来源，前一处赢。
4. 运行时问支持的 DDI 版本（`GetSupportedVersions`）时，第 2 步回过 `0x88760873` 的再读一次：读到值就重判第 3 步，仍是 `0x88760873` 时写 `not set`。
5. 按结果决定报不报 10.1 的 DDI，写 `fl101 switch:` 一行。第 4 步改了答案时这一行带 `[changed]`。

本目录还有 [design.md](design.md) 写取法与设计选择。
