---
id: VRT-GST-D3D
title: D3D 用户态驱动
paths:
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/AdapterPvQuery.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/X3Smoke.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp
  - tools/virt/new-guest-vm.ps1
---
# D3D 用户态驱动

上级：[用户态的来宾适配](../README.md)。各模块总索引见[文档总入口](../../../README.md)。

本模块管 D3D 用户态驱动（`rk3588gpu_umd*.dll`）在来宾里做的三件事。一是认出本 GPU 的适配器与半虚拟化位，二是在来宾里写日志与读开关，三是给"功能级别退回 10.0"多一路来源。宿主上开关的结果与之前相同；日志变了：适配器识别多出 `pv adapter scan:` 行，注册表这一路多一行 `not set`，打开返回后多一次查询。

## 认出半虚拟化适配器

打开适配器时枚举所有适配器，逐个认是不是本驱动，再读选中那个适配器的半虚拟化位。认法照 kmod 的 Windows 后端：类型查询成功且 `IndirectDisplayDevice` 置位的适配器排除；其余适配器的 `KMTQAITYPE_UMDRIVERPRIVATE` 应答头等于 `'QKGR'`（`RKG_QAI_PRIV_MAGIC`）时认定为本驱动。本驱动回 `'QKGR'` 但 `RenderSupported=0` 且类型值非 0 的是显示侧，跳过；有多条本驱动时取第一条渲染侧的。最后读它的 `D3DKMT_ADAPTERTYPE` 的 `Paravirtualized` 位 `[SDK: shared/d3dkmthk.h:1979-2019、:2372]`。做法与失败处理见 [design.md](design.md)。

来宾的 KMT 适配器表有三条：`0x10a` 是本 GPU 的显示侧（`RenderSupported=0`、`DisplaySupported=1`），`0x181` 是本 GPU 的渲染侧（`RenderSupported=1`，带 `Paravirtualized` 位），`0x105` 是别的驱动（`SoftwareDevice`，Hyper-V 一侧的显示适配器与 `Microsoft Basic Render Driver` 都是这一类），为开发板实测。适配器个数以 `pv adapter scan:` 那一行为准。显示侧与渲染侧都返回 `'QKGR'`。取第一条带显示源的适配器时会选到显示侧、判 `pv adapter: 0`；因此跳过显示侧，选渲染侧。

日志行（打开适配器时写，关键行，不受详细开关控制）。逐适配器的行只在枚举结果变化时重写，最后一行在结果变化时重写：

| 情形 | 原文 |
|---|---|
| 枚举个数 | `pv adapter scan: 3 adapter(s)` |
| 显示侧（本驱动，跳过） | `pv adapter scan: [0] luid=00000000:0001f471 sources=0 type=0x0000010a render=0 display=1 verdict=not ours (display side of our driver: 'QKGR' reply, RenderSupported=0); skipped, only a render-capable adapter of ours is used` |
| 选中渲染侧 | `pv adapter scan: [1] luid=00000000:0001f619 sources=0 type=0x00000181 render=1 display=0 verdict=ours ('QKGR' reply)` |
| 不是本驱动 | `pv adapter scan: [2] luid=00000000:0001f52a sources=0 type=0x00000105 render=1 display=0 verdict=not ours (reply magic 0x00000002, not 'QKGR')` |
| 来宾 | `pv adapter: 1 (selected adapter 1 of 3, luid=00000000:0001f619, render=1 display=0, Paravirtualized bit set, KMTQAITYPE_ADAPTERTYPE Value=0x00000181): this process runs in a virtual machine` |
| 宿主 | `pv adapter: 0 (selected adapter 0 of 2, luid=00000000:0042a1f1, render=1 display=1, Paravirtualized bit clear, KMTQAITYPE_ADAPTERTYPE Value=0x0000010b)` |
| 间接显示设备 | `pv adapter scan: [1] luid=... type=0x00000342 render=0 display=1 verdict=indirect display device (IndirectDisplayDevice=1); the private reply is not trusted` |
| 没有渲染侧的本驱动适配器 | `pv adapter: 0 (none of 3 adapters is a render-capable adapter of ours); treating this adapter as not paravirtualized` |
| 类型查询失败 | `pv adapter scan: [1] luid=... type query failed (nt=0xc000000d) render=? display=? verdict=ours ('QKGR' reply); the Paravirtualized bit is unknown`，随后 `pv adapter: 0 (selected adapter 1 of 3, luid=..., by the 'QKGR' reply; the adapter type query failed: nt=0xc000000d; treating this adapter as not paravirtualized)` |
| 枚举本身失败 | `pv adapter: 0 (adapter scan failed: <原因>); treating this adapter as not paravirtualized` |

上板判据认 `pv adapter: 1` 与 `pv adapter: 0` 两个前缀。判"选中的是渲染侧"看前一行 `pv adapter scan: [<下标>] ... render=1 ... verdict=ours ('QKGR' reply)`，下标与最后一行 `selected adapter <下标> of <个数>` 相同。显示侧那一行是 `verdict=not ours (display side of our driver: ...)`；不是本驱动那一行是 `verdict=not ours (reply magic 0x..., not 'QKGR')`，私有查询失败时是 `verdict=not ours (private query failed, nt=...)`；三种都含 `verdict=not ours`。`Value=` 后面是系统给的原值，`render=` 与 `display=` 是 `D3DKMT_ADAPTERTYPE` 的两位，可据此核对判定用了哪条规则。表里来宾三行的 LUID、类型值与应答头都是板上原文。宿主那一行的 LUID 与 `Value=0x0000010b` 为开发板实测的宿主日志原文，`selected adapter 0 of 2` 的第二条是 `Microsoft Basic Render Driver`。`0x10b` 是宿主本 GPU 的类型值，`RenderSupported` 与 `DisplaySupported` 都是 1，为开发板实测。

## 来宾里的日志与开关

日志、开关文件与允许列表的位置在来宾里不改：

- 日志写在 `C:\rock5t\tmp\d3d10umd-<pid>.log`，目录不存在时不写，只留 `OutputDebugStringA`。目录由建盘脚本在来宾硬盘上建好，用户态驱动自己不建（`src/gallium/frontends/d3d10umd/Debug.cpp` 的 `x1log_open`）。
- 开关的四处来源在来宾里同样可用，次序与宿主相同，见 [reference.md](reference.md) 与 [D3D 用户态驱动 › 开关与日志](../../../d3d-umd/loading/README.md)。四处依次是环境变量、适配器键的注册表值、固定路径 `C:\rock5t\…`、DLL 同目录文件。来宾里 DLL 同目录是 `%windir%\system32\HostDriverStore\FileRepository\` 下的那份拷贝，往里放文件要管理员权限。
- 允许列表缺省放行所有进程，只拒绝 DLL 同目录 `rk_umd_deny.txt` 列出的进程；名单文件随驱动库进来宾，不用改。

来宾镜像里这三个目录的建法见 [来宾虚拟机的搭建与运行 › Disk：做来宾硬盘](../../platform/guest-vm/reference.md)。

## 开关的适配器键来源：宿主驱动的注册表

来宾里读不到宿主的驱动注册表。系统的注册表查询是绕开这一点的办法。用户态驱动经第 2 版适配器查询回调（`pfnQueryAdapterInfoCb2`）查询适配器键里的一项。回答这一查询的是宿主一侧的驱动。开发板实测：宿主适配器键设 `RK_UMD_FL100` = 1 时，来宾 `fl=10_0`。

本模块只给"功能级别退回 10.0"这一个开关加了这一路。它紧接环境变量，次序是环境变量、适配器键的 `REG_DWORD` `RK_UMD_FL100`、固定路径文件、DLL 同目录文件。前一处赢，每次打开适配器读一次；读回 `0x88760873` 时在 `GetSupportedVersions` 里再读一次。只读 `REG_DWORD`。取值为 1 时只报 D3D10.0 的 DDI，探针的 `fl=` 变成 `10_0`。宿主上注册表没设值时，开关结果与之前相同，日志多一行 `not set`，打开返回后多一次查询。

| 项 | 内容 |
|---|---|
| 键 | 适配器键，宿主上是 `HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<实例号>` |
| 值 | `RK_UMD_FL100`，`REG_DWORD`，1 = 只报 10.0 |
| 日志 | 结果变化时写一行，前缀 `reg switch RK_UMD_FL100`。打开返回后的重读在 `GetSupportedVersions` 里另写一行，前缀相同 |

值不存在、类型或长度不是 4 字节、回调缺失、回调返回失败都按没设处理。各写一行原因，不阻止打开适配器。原文见 [reference.md](reference.md)。

## 来宾里不走的路径

没有。用户态驱动只发七个 Escape：`0xC00`、`0xC04`、`0xC0A`、`0xC0B`、`0xC0C` 由 kmod 发，`0xC41` 是交帧登记，`0xE08` 是视频能力查询与 kmod 读视频状态；七个在码表里都带来宾属性，虚拟机进程可发，见 [Escape 与诊断接口的限制](../../kmd-pv/escape-policy/README.md)。其余码用户态驱动不发，来宾里没有要跳过的路径，本模块也不按适配器类型拦截任何调用。

## 测试

主机上的单元测试组是 `d3d10umd_umd_policy`，覆盖适配器识别与选法、注册表回执的解析（含 `0x88760873` 的两种时机）。上板判四处：宿主上 `pv adapter: 0`；来宾里 `pv adapter: 1` 且 `selected adapter` 指向 `verdict=ours ('QKGR' reply)` 的那一行；设了适配器键的值后探针的 `fl=` 变成 `10_0`；删掉后日志写 `not set`、`fl=` 回到宿主不设开关时的缺省功能等级。步骤与验证记录见 [D3D 用户态驱动的测试](testing.md)。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 虚拟机进程能发哪些 Escape、拒绝的日志 | [Escape 与诊断接口的限制](../../kmd-pv/escape-policy/README.md) |
| 来宾提交的私有数据格式与长度上限 | [提交与私有数据](../../kmd-pv/submit-private/README.md) |
| 总开关与其它开关的几处来源、允许列表、打开适配器的门 | [D3D 用户态驱动 › 开关与日志](../../../d3d-umd/loading/README.md) |
| 来宾里 Vulkan、OpenGL、OpenCL 怎样找到本驱动 | [Vulkan 与 OpenGL 的注册](../icd/README.md) |
| 拷进来宾 `System32` 的文件与 INF 子键 | [INF 与驱动库](../inf/README.md) |

## 代码位置

| 位置 | 做什么 |
|---|---|
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `AdapterPvKmtResolve` | 从 gdi32 按名字取 `D3DKMTEnumAdapters2`、`D3DKMTQueryAdapterInfo`、`D3DKMTCloseAdapter`；由 `InitOnceExecuteOnce` 每进程取一次 |
| `src/gallium/frontends/d3d10umd/common/AdapterPvQuery.h` 的 `AdapterPvQueryEntry`（`Adapter.cpp` 与 `D3D9Adapter.cpp` 共用） | 查一个适配器的 `KMTQAITYPE_ADAPTERTYPE` 与 `KMTQAITYPE_UMDRIVERPRIVATE` 应答头 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `AdapterPvScanAll` | 枚举所有适配器、逐个查、查完关句柄；失败时写原因 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `AdapterPvScanAndLog` | 每次打开适配器调用；写 `pv adapter scan:` 与 `pv adapter:` 两行，把结果留在进程内，重复的枚举结果不重写 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `d3d10umd_adapter_pv` | 读最近一次的结果（`PvAdapterState`） |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `AdapterReadFl100Registry` | 打开适配器时读一次适配器键的 `RK_UMD_FL100`，写一行，把结果交给 `OpenAdapterCommon` 存进适配器（`Adapter::fl100_registry`） |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` 的 `AdapterRereadFl100Registry` | `GetSupportedVersions` 里再读一次，读到值就重判 `fl101`；仍是 `0x88760873` 时写 `not set` |
| `src/gallium/frontends/d3d10umd/common/X3Smoke.cpp` 的 `x3_fl100_switch` | 判四处来源，前一处赢；适配器结果作为参数传进来，排在环境变量之后（第二处） |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `ClassifyPvAdapterEntry`、`SelectPvAdapter` | 逐个适配器的判定与选法（纯函数） |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `PvAdapterEntryLogText`、`PvAdapterPickLogText`、`PvAdapterScanFailLogText` | 识别日志的文本（纯函数） |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` 的 `ParseAdapterRegistrySwitch`、`RegSwitchLogText` | 注册表回执的解析与那一行日志的文本（纯函数） |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp` 中"半虚拟化适配器的识别"与"开关的第四处来源：宿主驱动的注册表"两节 | 适配器识别与选法、注册表回执解析的主机单测 |
| `tools/virt/new-guest-vm.ps1` 的 `guest-rock5t-dir` 一步 | 建盘时在来宾硬盘上建 `C:\rock5t\tmp` |

## 依赖

- 依赖：系统导出的 `D3DKMTEnumAdapters2`、`D3DKMTQueryAdapterInfo`、`D3DKMTCloseAdapter`（`gdi32.dll`）；主仓库共享头 `driver/rk3588gpu_wddm.h` 的 `RKG_QAI_PRIV_HDR` 与 `RKG_QAI_PRIV_MAGIC`；[来宾虚拟机的搭建与运行](../../platform/guest-vm/README.md) 建的来宾硬盘里要有 `C:\rock5t\tmp`。
- 被依赖：以后的开关来源与按来宾分流的路径读这个结果。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [README.md](README.md) | 认适配器的结论、来宾里的日志与开关位置、注册表这一路开关、不走的路径、代码位置 |
| [design.md](design.md) | 取法、结果存放、失败处理、来宾属性的核对结论、设计选择 |
| [reference.md](reference.md) | 开关的每一处来源、注册表键与值、日志行原文、读的顺序 |
| [testing.md](testing.md) | 主机单元测试、上板步骤、判据与验证记录 |
