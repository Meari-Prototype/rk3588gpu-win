# 接口版本的测试

本文件写接口级别开关测什么、怎么跑、看哪个结果。级别报错会让系统按另一套布局读表，单测与生成驱动包各管一段。

## 单元测试

六个组都在 `test/hosttest_core.c`，与驱动共用 `driver/ddilevel.h`、`driver/feature_calc.c` 与 `driver/feature.h`。运行：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：末行 `RESULT: PASS`，`KMD-LC-UPG`、`H38`、`KMD-LC-UPG`、`H41` 六节都是 `0 failed`。

### `KMD-LC-UPG ddilevel`

| 覆盖什么 | 判据 |
|---|---|
| 五档的接口版本、`WDDMVersion`、名字 | 与 `d3dukmdt.h` 的接口版本、`d3dkmddi.h` 的 `DXGKDDI_WDDMv*` 逐个相等 |
| 三个取值函数与表一致 | `RkgDdiLevelInfo`、`RkgDdiLevelInterfaceVersion`、`RkgDdiLevelWddmVersion`、`RkgDdiLevelName` 回同一组值 |
| `WDDMVersion` 的拼法 | 主版本 × `0x1000` + 次版本 × `0x100`，2.7 = `0x2700`、3.0 = `0x3000` |
| 级别与接口版本同序 | 后者随前者增大，上板按级别递进时两个序不能相反 |
| 不认识的级别 | 0、`0xB004`（2.6 的接口版本）、`0xD001`（2.8 不提供）、28、26、33、`0xFFFFFFFF` 都回 `NULL` / 0 / 0 / `?` |
| 名字不重复 | 五档名字两两不同，日志里能认出装了哪一档 |

- 驱动的 `C_ASSERT` 不在这一组里：它随构建编译，级别或结构大小不符时构建直接失败。
- 单测不判驱动实际报出去的版本值；那由 `C_ASSERT` 与 `loaded` 行锁住。

### `KMD-LC-UPG new DDI slots`

| 覆盖什么 | 判据 |
|---|---|
| 十个槽位的级别、是否设备中断级、名字 | 与 `dispmprt.h` 的追加顺序、`d3dkmddi.h` 的 `_IRQL_requires_max_` 逐个相等 |
| 存在性 | 级别 27 一个都没有；29 有前四个；30、31 有八个；32 有十个；越界下标回 0 |
| 挂不挂 | 级别 27、29、30、31、32 × 开关 0、1、2、`0xFFFFFFFF` × 十个槽位逐格：已实现的 3.0 槽位（`SetAllocationBackingStore` 等）不看开关，其余新槽位仍要开关等于 1 且槽位存在 |
| 表外下标 | 10、11、100、`0xFFFFFFFF` 都回 `NULL` / 0 / 0 |
| 名字不重复 | 十个名字两两不同，`ddi counts` 行靠名字认槽位 |

- 开关的其它取值在 `DriverEntry` 归一成 0 并写一行 `W`，单测按归一之后的值判，2 与 `0xFFFFFFFF` 都必须一个都不挂。
- 槽位名与桩的实现不在这一组：名字进 `ddi counts` 行，桩随构建编进 `.sys`，由 `C_ASSERT(RKG_DIAG_NEWDDI_SLOTS == RKG_DDI_NEWSLOT_COUNT)` 与生成驱动包 0 警告锁住。

### `KMD-LC-CAPS new query types`

34～46 的回答方式 `RkgQaiAnswerInfo`：类型 33～48 × 级别 27 与 32，另加 0、28～31、33 六档看引入级别的边界，以及表外的 3、32、47、48、`0xFFFFFFFF`。判据是"级别不低于引入级别才认得这个类型，34 报物理地址、35 报全 0、其余返回不支持"。

### `KMD-LC-UPG feature interface`

| 覆盖什么 | 判据 |
|---|---|
| 特性表的 13 项 | 号 0～5、31～37，名字逐个相等、都不标实验，号与名字两两不重复 |
| 两个版本常量 | 1 版 48 字节、2 版 56 字节、版本范围 1～1 |
| `QueryFeatureSupport` 逐格 | 特性号 0～5、6、31～37、38、`0x10000000`、`0xFFFFFFFF` × `HwSch` 0/1/2 × `FeatureProbe` 0/1 × `AllowExperimental` 真假：只有 `HWSCH` 在 `HwSch` = 1、`NATIVE_FENCE` 在 `FeatureProbe` 位 0 为 1 时报支持，版本 1～1，其余回不在表里或版本 0～0。出参先填 `0xAA`，函数必须清掉 |
| `QueryFeatureInterface` 逐格 | 同一批特性号 × 版本 0、1、2 × `HwSch` 0/1/2 × `FeatureProbe` 0/1：不支持的特性与越界版本都不成功，版本 1 报支持的成功且接口大小为 0 |
| 出参为空 | 判定照旧、不写内存 |
| 开关归一 | `FeatureProbe` 只有写 1 算打开；没有、0、2、`0xFFFFFFFF` 都按 0 |

- 真实输入：开发板上系统在 `StartDevice` 之前先要特性接口 2 版（56 字节）、再要 1 版（48 字节），版本 2 的每一格都必须落进"不支持"。`DXGK_FEATURE_ID` 没有"未定 / 未指定"成员，表外的取值用 6（保留号）、38（越过最后一个号）、`0x10000000`（系统类）与 `0xFFFFFFFF`。
- 特性接口的题面（GUID、48 字节的填法、2 版的返回码）不在这一组：它只在 32 档编进 `.sys`，由 `driver/feature.c` 的 `C_ASSERT`、生成驱动包 0 警告与上板日志锁住。

### `KMD-LC-UPG feature probe`

| 覆盖什么 | 判据 |
|---|---|
| 选路 | 有系统接口（级别 27、32）走 `iface`；没有接口时 29、30、31、32 走 `qfs`，27 走 `ife`；26 与 0 回 `NONE` |
| 三条路乘三种答复 | `iface`、`qfs`、`ife` × 系统允许、不允许、调用失败：调用失败时 `os` 与四项全 0；`qfs` 的 `drv` 与 `ver` 报 1；`ife` 的 `drv` 取表值、`ver` 报 0 |
| 真实输入 | 2.7 档的包问 `HWSCH`：回调成功、`os allows 0` 按 `ife` 原样输入，结果是 `os 0 call ok 1 known 1 drv 1 cfg 0 ver 0` |
| 出参为空与路名 | 出参为空时只回选中的路；不认识的路回 `NONE`；`iface` / `qfs` / `ife` 的英文名与 `NONE` 的 `?` |

- 三条路的分支只在驱动里调 WDK 回调；纯函数只拿"回调是否成功"与系统答复，单测不需要 WDK 头，也不需要上板。
- `qfs` 一路的 `DriverSupportState` 传 2 不在这一组：它是调用参数，由 `driver/feature.c` 直接写死，生成驱动包 0 警告与上板日志核对。

### `KMD-LC-UPG alloc cpuvis 3.0`

`RkgDdiLevelAllocCpuVisible`，段规则先过 `RkgDispCalcAllocSegPlan`，顺序与 `driver/alloc.c` 相同。

| 覆盖什么 | 判据 |
|---|---|
| 开发板上五类分配 × 五档 | dwm 主表面（私有标志 8、集合 `0x2`、`cpuvis 1`）在 27、29 档报 1，30、31、32 档报 0；CDD 标准主表面（私有标志 0、集合 `0x2`）、可显示修正档（`0x21`、`cpuvis 0`）、可显示（`0x20`、集合 `0x3`）、普通分配（集合 `0x1`）五档都与开发板原值相同 |
| 主表面退回普通段 1 | 显示开关为 0 或 `vop_mmu` 未就绪时，主表面集合 `0x1`，五档都照报 1 |
| 逐格 | 12 个级别（五档加 0、26、28、33、`0xB004`、`0xD001`、`0xFFFFFFFF`）× 主表面 0/1 × 原值 0/1 × 集合 0～3：只有 3.0 起、主表面、原值 1、集合无光圈段时回 0；不认识的级别一律原样返回 |
| 常量 | `F_SCANOUT` = 8；规则从 `WDDMVersion` `0x3000` 起，2.9 档不在内、3.0 档正好在内 |

## 按级别生成驱动包

同一组输入按五档各生成一次驱动包，`-DdiLevel` 分别取 27、29、30、31、32。不带这个参数时 `tools\build.ps1` 缺省 30（包报 WDDM 3.0）。包版本号的第一段就是这一级的 WDDM 版本号、第二段为 `0`，手给 `-Version` 时要与 `-DdiLevel` 对上（下面是接口级别 32 的写法），对不上时脚本在开头就停：

```
pwsh -NoProfile -File tools\build.ps1 -Version 32.0.<月日>.<时分> `
  -VulkanPkg <mesa ICD 包> -UmdDll <ARM64 UMD> -UmdX64Dll <x64 UMD> -UmdX86Dll <x86 UMD> `
  -DdiLevel 32
```

判据：

1. 末行 `SELFTEST: PASS`。
2. 两个变体各一行 `msbuild (wddm|mcdm) ok: 0 errors, 0 warnings`。
3. `kmtprobe`、`kmtsmoke` 两个架构编译通过。
4. 包的 `build-info.txt` 里 `msbuild` 行写着本次级别。

## 上板读数：能力结构与特性

| 命令 | 读什么 | 判据 |
|---|---|---|
| `kmtprobe -wddmcaps` | `KMTQAITYPE_WDDM_2_7_CAPS`、`2_9`、`3_0`、`3_1` 四代能力结构，逐位打印 | 2.7 查不到判 FAIL；2.9～3.1 查不到只记 INFO |
| `kmtprobe -features` | `D3DKMTIsFeatureEnabled` 查驱动类特性 0～5、31～37，打印版本、`enabled`、`known`、`drv`、`cfg` | 调用失败判 FAIL |
| 回归 `T4b-W` | 内核日志 `loaded` 行与 `start device:` 行的级别对 `-ExpectWddm`（缺省 `3.0`）；再跑上面两条并存档 | 两行都等于期望值；两行都没有只记 INFO |

- 字段与开发板样张见[内核测试工具 › wddmcaps](../../../testing/board/kmt-tools/README.md#wddmcaps（2.7～3.1%20的能力结构）)与[内核测试工具 › features](../../../testing/board/kmt-tools/README.md#features（驱动类特性的打开状态）)。
- `HwSchSupported` 跟驱动在 `StartDevice` 里问没问过系统走，与节点元数据无关。
- 按级别生成驱动包做二分时，回归带同一档的 `-ExpectWddm`；不带时按 3.0 判，装其它档的包判 FAIL 是预期。`tools\build.ps1`、工程文件与回归的缺省都是 30（WDDM 3.0）。
- 前两行由切片 `caps-features` 在开发板上运行（见“判据汇总”）：判的是两件事——2.7 的能力结构查得到、13 项特性各问一次且没有调用失败（`fail=0`），另外按 3 号 `KMD_SIGNAL_CPU_EVENT` 打开核一行。字段的取值见上面两条的字段表 [推断]，切片只记录不判。30.26.1212.1450 上已实跑通过，读数见“验证记录”最后一行。
- 第三行的两行级别由切片 `level-lines` 在开发板上判（见“判据汇总”）：期望值不写死档位，取板上包 `build-info.txt` 的 `version` 行第一段（就是这一级包的 WDDM 版本号，见“按级别生成驱动包”一节），与两行报出的级别逐个相等。回归 `T4b-W` 跑的就是上面这一张表：两行级别对 `-ExpectWddm`，随后跑 `kmtprobe wddmcaps` 与 `kmtprobe features` 并存档。这个回归步骤整段只在电脑上 `-DryRun` 空跑过；它在开发板上的两条读数分别由切片 `level-lines`（级别两行）与 `caps-features`（两个工具）取，回归脚本本身不带单独判据。

### 级别两行的读法

切片 `level-lines` 一次 GPU 设备重启用出两行——级别在加载时选定，只能靠重新加载观察，所以本片含一步 `restart-gpu`，不写注册表开关：

- 加载行（`driver/ddi.c`）：`[秒.微秒] I rk3588gpu <版本> loaded (WDDM <级别> interface 0x<…> <…>, ABI <n>, build <…>): DxgkInitialize 0x<…>`。
- 设备启动行（`driver/device.c`）：`I start device: rk3588gpu <版本> (WDDM <级别>, driver interface version 0x<…>), LUID <…>…`。

判据两条：两行的级别化成数字（主版本 × 10 + 次版本，例如 `3.0` → 30）等于包版本号第一段（例如 `30.26.1212.1450` → 30）；两行的级别彼此相同。读数行与 `DDIUPG version=… ddi=…` 一行都留在证据里。两行缺一行、或包根的 `build-info.txt` 没有 `version` 行时判 `INVALID`（不判 `FAIL`）：读不到级别说明装的包或环境不对，不是被测功能的错。

## 上板判据：3.0 档的主表面与 3.2 档的显示路径

### 级别 30 与 29 的对照

装同一份代码生成的级别 30 与级别 29 两个包，按下面的顺序做。

1. 装级别 30 的包，原地升级，再重启一次。
   - Linkr 截图是正常桌面。
   - `gpudiag disp` 的 `present` 行 `flip` 远多于 `blt`。
   - 内核日志 `loaded` 与 `start device:` 两行都是 WDDM 3.0。
   - 内核日志有一行 `alloc <指针>: WDDM 3.0: scanout primary (priv flags 8, segment set 2) reported without CpuVisible …`，整个开机只出现一次；随后有 dwm 主表面的 `DescribeAllocation` 与 `class dwm primary surface` 的模式切换行。
   - dwm 的用户态驱动日志（`C:\rock5t\tmp\d3d10umd-<dwm 的 pid>.log`）有 `CreateSharedResource #1: scanout primary src 0 1920x1080` 与 `SetDisplayMode ok`，没有 `pfnAllocateCb failed`。
2. 在级别 30 上跑回归 `run-stage2-t4b.ps1 -Resident -Session1 -GlExpect pass -ExpectWddm 3.0`。判据：只差回归脚本自己的判据问题。
3. 装级别 29 的包。判据：回归结果与 2.9 档的包相同；内核日志没有上面那行 `reported without CpuVisible`。

- 只想先确认分配被拒时的现象、不装新包：装级别 30 的包，取回 dwm 的用户态驱动日志。原因成立时，日志有 `CreateSharedResource #1: pfnAllocateCb failed hr=0x80070057 (1920x1080 …)`，下一行是 `alloc2 Flags=0x1 VidPnSourceId=0 priv flags 0x8; pPrimaryDesc present`。
- 退役前命令 `kmtprobe scanseg` 的测试分配在 3.0 起的档上仍被系统拒绝，命令判 FAIL 是预期；这个命令只在 2.9 档用。退役后的光圈段探针仍是 `kmtprobe scanseg`（测试分配落光圈段，段号 1）。

### 级别 32 的显示路径

级别 32 的包在开发板上开机出桌面。dwm 在这一级走 DDisplay 输出路径：建 D3D11 设备，先核对单平面，再经第 3 版多平面入口翻页。判据分三步：

1. 建设备：dwm 的用户态驱动日志（`C:\rock5t\tmp\d3d10umd-<dwm 的 pid>.log`）有 `CreateDevice: D3D11.1 DDI device (FL 11_1)`，没有拒绝行。附调试器采集时，`D3DWrapper11.inl(53)` 的 `0x887A0004` 组不再出现。
2. 多平面能力：内核日志有 `qai: multi-plane overlay support 1, max <n> plane(s) incl. the primary (Mpo <K>, port 0 pool <n>, port 1 pool <n>)`。叠加池不够两个平面时 `max 1`，行尾带 `; primary plane only: from WDDM 3.2 the desktop is presented through the multi-plane entry`。没有这一行时 dxgkrnl 不调驱动的核对，直接返回不支持。
3. 桌面：不设 `DisableDDisplay`，装级别 32 的包并重启。Linkr 截图是正常桌面；`gpudiag disp` 的 `mpo` 行 `v3 count` 与 `scan` 行的 `flip` 都远多于 `present` 行的 `blt`，`mpo` 行 `v3` 的 `reject` 为 0；`loaded` 与 `start device:` 两行都是 WDDM 3.2。

第 3 步不满足时按下面的顺序取证：

1. 第 3 版翻页的原始参数行：内核日志搜 `disp.mpo: flip3 source <N> raw #`，记下前 6 次与其后 4 次关平面调用的分类（`present that turns the planes off` 还是 `system plane off`）、各平面的 `present id`、`word@4`、上下文与地址。行的格式见[多平面翻页的设计](../../../display/mpo/plane-flip/design.md#第%203%20版调用的原始参数行)。
2. 时序提交入口的对照：设 `SetTimings` = 0（驱动不挂 `DxgkDdiSetTimingsFromVidPn`，时序提交走 `DxgkDdiCommitVidPn`）再重启，看桌面与原始参数行有没有变化。
3. 旧路径的对照：设 `DisableDDisplay` = 1 再重启。桌面回来说明旧路径可用，剩下的是 DDisplay 路径的问题。

- 这一路径的建设备归[设备创建与功能等级](../../../d3d-umd/loading/device-creation/README.md)（`D3D-LOAD-DEV`），多平面的核对与翻页归[多平面翻页](../../../display/mpo/plane-flip/README.md)。
- 在这一级，dwm 的翻页经 `PresentMultiPlaneOverlay3` 到达驱动，计在 `mpo` 行的 `v3 count` 与 `scan` 行的 `flip` 上。`present` 行只统计 `DxgkDdiPresent`，即位块传输一路，所以这一行的 `flip` 在这一级始终为 0。
- 现状：三步都已通过。第 3 步的读数为 `present calls 132 (flip 0, blt 132 …)`、`mpo … v3 count 778 / off 0 / reject 0`、`scan … flip 778 / reject 0`，内核日志有 `disp.mpo: flip3 source 0 raw #1 (present (a plane is enabled) …)`。
- 未知分页操作的日志没有上板。不设任何开关时，这一行只在系统真的送这种分页操作时才出现 [推断]。

### `TestContext` 的处理

`D3DDDI_CREATECONTEXTFLAGS` 的 `TestContext`（`0x00000040`）是用户态建上下文时可以填的标志，自接口 2.3 起存在 [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\shared\d3dukmdt.h:684-688]。它表示内核态测试用的上下文；内核态测试要求驱动报告 `DXGK_FEATURE_KERNEL_MODE_TESTING` 并实现 `DXGKDDI_KERNELMODETESTINGINTERFACE` [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\kernel-mode-testing-of-wddm-features.md]。本驱动不声明这个特性。

系统不替驱动拒绝这个标志，而是把它放进内核结构 `DXGK_CREATECONTEXTFLAGS` 的 `0x20` 位交给驱动（开发板实测：3.0 档驱动收到 `flags 0x24`，即 `VirtualAddressing` 加 `0x20`）。内核结构只在 `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WDDM3_2` 时把 `0x20` 位定义为 `TestContext`，低于 3.2 时同一位属 `Reserved` [SDK: ext-src\wdk-arm64-28000.2526\extracted\c\Include\10.0.28000.0\shared\d3dkmddi.h:1532-1537]。因此期望按驱动的接口版本分两种：

| 驱动档位 | 驱动的处理 | 工具的判定 |
|---|---|---|
| 3.2 及以上 | `RkgDxgkCreateContext` 读 `Flags.TestContext`，拒绝并写原因行 | 建上下文失败为 `testctx_refused PASS` |
| 低于 3.2 | 该位属 `Reserved`，驱动按规范不读，按普通上下文建成（带私有数据、建调度组） | `testctx_refused` 记 `SKIP`；建成且能销毁为 `testctx_accepted_as_normal PASS` |

工具经 `D3DKMTQueryAdapterInfo(KMTQAITYPE_DRIVERVERSION)` 自己查驱动版本，与 `KMT_DRIVERVERSION_WDDM_3_2`（3200）比较 [SDK: C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\shared\d3dkmthk.h:1980]。档位不由命令行给出，期望因此总与所装的驱动一致。

1. 做法：在会话 0 运行 `kmtsmoke -TestContext`。
   - 工具先查驱动版本，打印 `SMOKE-48 INFO step=driver_version version=<值> nt=<NTSTATUS> expect=<refused|accepted_as_normal>`。查询失败时打印 `SMOKE-48 FAIL step=driver_version …` 并结束，不猜档位。
   - 工具经 `D3DKMTCreateContextVirtual` 在节点 0 建一个带该标志的上下文，其余参数与缺省链建上下文相同。
   - 除 3.2 档上带标志的上下文建成（`testctx_refused FAIL`）以外，工具随后在同一设备上再建一个不带标志的普通上下文并销毁（`testctx_device_usable`）。
2. 3.0 档的期望：
   - 输出有 `step=driver_version version=3000 … expect=accepted_as_normal`、`TEST testctx_refused SKIP reason=driver_below_wddm_3_2 …`、`TEST testctx_accepted_as_normal PASS`、`TEST testctx_device_usable PASS`，末行 `RESULT PASS mode=testcontext fails=0`。`SKIP` 不计失败。
   - 这次运行的 GPU 内核日志有一行 `I ddi: CreateContext device … flags 0x24 …`（系统打开硬件调度时为 `0x34`，多出 `HwQueueSupported`）；没有 `CreateContext refused` 行；没有 `E` 行。
3. 3.2 档的期望：
   - 输出有 `expect=refused`、`TESTCTX status=0x<非 0 的 NTSTATUS>`、`TEST testctx_refused PASS status=0x<值>`、`TEST testctx_device_usable PASS`，末行 `RESULT PASS mode=testcontext fails=0`；这次运行期间 GPU 内核日志没有 `E` 行。
4. 只记录：
   - 3.2 档：内核日志有没有 `ddi: CreateContext refused: device <指针> rt context <指针> Flags 0x<值> has TestContext=1: …`。系统把该标志交给驱动时应有这一行。
   - 两档：`bcdedit` 的 `testsigning` 状态。文档写明该标志只在测试签名打开时起作用 [参考: ext-src\windows-driver-docs\windows-driver-docs-pr\display\kernel-mode-testing-of-wddm-features.md]。

- 3.0 档上"拒绝"无从验证：系统把请求交给驱动，3.0 的内核结构没有这一位，驱动按普通上下文建成。工具不把 3.2 的位强行读进 3.0 档的驱动，那样是按更新的结构解释保留位。
- 失败的情形：低于 3.2 时带标志的上下文没有建成，或建成后销毁失败，打印 `TEST testctx_accepted_as_normal FAIL create nt=<…> …`；3.2 及以上时带标志的上下文建成，工具销毁它并打印 `TEST testctx_refused FAIL the context with TestContext=1 was created …`。两种情形末行都是 `RESULT FAIL`。
- `kmtsmoke -TestContext` 与其它模式开关不能同时使用：同时给出时工具打印原因与用法，退出码 2。

### 开关 `NewDdiStubs` 的两种取值

以 3.0 档的包为准。开关的位置、取值与日志行见[接口版本的参考](reference.md)的"开关 `NewDdiStubs`"一节与[驱动入口的参考](../driver-entry/reference.md)。每改一次开关都重启一次 GPU 设备，使驱动重新加载。

1. 取值 1：写 `Parameters\NewDdiStubs` = 1，重启 GPU 设备。
   - 期望：内核日志有一行 `ddi: switch 1 from Parameters\NewDdiStubs: … (WDDM 3.0, 8 of 10; …)`（3.0 档挂 8 个槽位，含三个已实现的槽位）；`kmtsmoke`（缺省模式）末行 `RESULT PASS`。
   - 只记录：再重启一次 GPU 设备，取 `diag: stop device: ddi counts:` 一行，记下其中出现的新槽位名。`ddi counts` 行只列计数不为 0 的槽位，某个记录桩的名字出现，说明系统在这个级别会调用它 [推断]。
2. 取值 0：删掉 `NewDdiStubs`，重启 GPU 设备。
   - 期望：内核日志没有 `ddi: switch … NewDdiStubs` 一行；`kmtsmoke` 末行 `RESULT PASS`；`ddi counts` 一行里没有记录桩的槽位名。3.0 档的记录桩是 2.9 的四个（`SetFlipQueueLogBuffer`、`UpdateFlipQueueLog`、`CancelQueuedFlips`、`SetInterruptTargetPresentId`）与 `CancelFlips`；3.2 档另有 `NotifyContextPriorityChange` 与 `ResetDisplayEngine`。
3. 其它值：写 `NewDdiStubs` = 2，重启 GPU 设备。
   - 期望：内核日志有一行 `ddi: switch 2 from Parameters\NewDdiStubs is not 0 or 1 -> treated as 0`。
   - 收尾：删掉开关，再重启一次 GPU 设备。

- 开关 `HwFlipQueue` 在这三步里都不设：为 1 时翻转队列的五个槽位改挂实体，`ddi counts` 里的名字不再表示记录桩。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 0.0.1027.9999 | 五档各出一次包：0 错误 0 警告，`SELFTEST: PASS` |
| 2026-10-28 | 0.0.1027.9999 | 记录桩与特性接口编入后，27、29、30、32 档各生成驱动包通过，27 档的特性接口整段不编 |
| 2026-10-28 | 0.0.1028.2302，级别 32 | 上板：`loaded (WDDM 3.2 interface 0x11007 …)`；原地升级后与两次重启后都全黑，`DisableDDisplay` = 1 不能让桌面起来 |
| 2026-10-29 | 0.0.1029.133，级别 30 | 生成驱动包通过，两个变体 0 错误 0 警告，`SELFTEST: PASS`；`rk3588gpu.sys` 里有 `reported without CpuVisible` 一行。没有上板 |
| 2026-10-29 | 0.0.1029.136，级别 29 | 生成驱动包通过，同一份代码；`rk3588gpu.sys` 里没有那一行。没有上板 |
| 2026-11-08 | 32.0.1108.650，级别 32 | 上板：`loaded (WDDM 3.2 interface 0x11007 display, ABI 5)`；dwm 建 `D3D11.1 DDI device (FL 11_1)`；`qai: multi-plane overlay support 1`（`Mpo` 1 为 `max 3`，`Mpo` 0 为 `max 1 … primary plane only`）。两种取值桌面都全黑：`mpo check` 两个源 `calls 0`，`v3 count 0 / off 33`（`Mpo` 0 为 `off 29`），`present` 全是 `blt` |
| 2026-11-22 | 32.0.1122.556，级别 32 | 上板：开机出桌面；`present calls 132 (flip 0, blt 132 …)`，`mpo … v3 count 778 / off 0 / reject 0`，`scan … flip 778 / reject 0`。第 3 步按 `v3 count` 与 `scan` 的 `flip` 判读，满足 |
| 2026-11-29 | 30.0.1129.255，级别 30 | 上板 `kmtsmoke -TestContext`（判据按 3.2 档的拒绝写）：`TESTCTX status=0x00000000`，`create_test_context … flags=0x00000040 hcontext=0x40000200 nt=0x00000000(SUCCESS)`，`TEST testctx_refused FAIL`，末行 `RESULT FAIL mode=testcontext fails=1`。内核日志 `I ddi: CreateContext device … flags 0x24 node 0 affinity 0x1 private 104 bytes -> 0x00000000`，同包其它建上下文没有 `0x24`。结论：系统把 `TestContext` 放进内核结构的 `0x20` 位交给 3.0 档驱动，驱动按 `Reserved` 不检查、按普通上下文建成；3.0 档上拒绝无从验证，判据改为按驱动版本分两种期望 |
| 2026-11-29 | 30.0.1129.801，级别 30 | 通过。`kmtsmoke -TestContext`：`TEST testctx_refused SKIP reason=driver_below_wddm_3_2`，`testctx_accepted_as_normal PASS`（`hcontext=0x40000200`），`testctx_device_usable PASS`，末行 `RESULT PASS mode=testcontext fails=0`；内核日志 `CreateContext … flags 0x24 … -> 0x00000000`，`CreateContext refused` 0 行 |

- 上表级别 30 与级别 29 生成驱动包的两行只在电脑上编出来，没有上板。版本值是否被系统接受，要上板看 `loaded` 行与适配器能否启动 [推断]。
| 2026-12-04 | 32.0.1204.210，级别 32 | 上板：`loaded (WDDM 3.2 interface 0x11007 display, ABI 5)`；开机出桌面；四次重启 GPU 设备，其中开队列后与恢复后两张 Linkr 截图桌面完整；`scan … flip 50 / reject 0`；系统对硬件翻转队列回答允许（`os enabled 1 … via iface`），详见硬件翻转队列的 testing.md；内核日志没有页错误与超时恢复 |
| 2026-12-12 | 30.26.1212.1450，级别 30 | 通过（切片 `caps-features`，两个工具在板上实跑）：`kmtprobe wddmcaps` 末行 `RESULT pass=1 fail=0 skip=0 exit=0`，2.7 一行 `WDDMCAPS 2.7 adapter=0x00000000:0x003AD21D ours=1 HwSchSupported=1 HwSchEnabled=1 HwSchEnabledByDefault=0 IndependentVidPnVSyncControl=0 raw=0x00000003`，2.9～3.1 三代结构各一行；`kmtprobe features` 末行 `RESULT pass=13 fail=0 skip=0 exit=0`，13 行 `FEATURE id=…`，其中 `FEATURE id=3 name=KMD_SIGNAL_CPU_EVENT version=1 enabled=1 known=1 drv=1 cfg=1 raw=0x001F`；这一步的内核日志 0 条 `E` 级行、0 个页错误与超时恢复事件。证据：开发板实测的 `caps-features` 切片输出（`wddmcaps.txt`、`features.txt` 与两份 `-klog.txt`） |

## 判据汇总

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/ddilevel.h` `gpu-win:driver/feature.c` `gpu-win:driver/feature_calc.c` `gpu-win:driver/feature.h` `gpu-win:driver/ddi.c` `gpu-win:driver/qai.c` `gpu-win:tools/kmtprobe.c` | `—` |
| `unit` | L2 | `pwsh -NoProfile -File test\run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `caps-features` | 切片 | `KMD-LC-UPG:caps-features` | `—` |
| `level-lines` | 切片 | `KMD-LC-UPG:level-lines` | `—` |

- `unit` 跑整份核心主机自测，本模块的六个组都在 `test/hosttest_core.c`（见"单元测试"）。
- `level-lines` 是第三行的开发板写法：一次 GPU 设备重启用出加载行与 `start device:` 行，两行的级别（主版本 × 10 + 次版本）等于板上包 `build-info.txt` 的 `version` 行第一段，且彼此相同；读数行留在证据里（见"级别两行的读法"）。
- `caps-features` 即"上板读数"一表的前两行，两种档位的包上都能运行：`WDDMCAPS 2.7` 一行查得到、末行 `fail=0`；`features` 13 项各一行、末行 `fail=0`，其中 3 号 `KMD_SIGNAL_CPU_EVENT` 打开（3.0 与 3.2 档都打开）。2.9～3.1 的能力结构与各特性的取值只记录。只查询，不出画面。
