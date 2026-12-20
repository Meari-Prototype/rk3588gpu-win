# 直接翻转的排障

本文件写直接翻转不生效时的判读：现象、怎么查、处理，以及哪些变量已被排除、哪些未确认。dwm 一侧的判定链、事件号与拒绝原因见[桌面窗口管理器 dwm 的直接翻转](../../../external/dwm/direct-flip.md)。

## 现象与原因

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 用户态驱动的日志有 `CheckDirectFlipSupport11_1 #n: pSupported=TRUE (compatible)`，停设备时 `flip_displayable=0`，转变表只有 `other -> dwm primary surface` | 未确认。dwm 的候选在最终裁剪判定被拒（原因 3），没有进入支撑检查与转变；驱动侧的原因没有隔离 | 见下文"怎么查"与"未确认的原因与板上对照" | 按板上对照隔离变量后再定；不要直接改缺省开关 |
| dwm 的事件里每帧有 `DISPLAYSURFACE_REJECTCANDIDATE`，拒绝原因是 `REJECT_CANDIDATE_REASON_EMPTY_FINAL_CLIP`；没有 `ETWGUID_DIRECTFLIP_TRANSITIONEVENT`、没有 `ETWGUID_DIRECTFLIP_SUPPORTEVENT` | 候选矩形与这个输出的裁剪矩形相交后为空，判定停在候选阶段 `[推断]` | 290 的条数与 186、291 相等（每帧一条）；289 每帧两条 | 与上一条一并查 |
| 有 `ETWGUID_DIRECTFLIP_TRANSITIONEVENT` 但 `fDirectFlip` 先 1 后 0，`Pinning_Stop` 返回负值 | dwm 尝试过直接翻转，内核固定应用缓冲失败 | 看 `Pinning_Stop` 的 `hr`、用户态日志有没有 `CheckDirectFlipSupport` 回 `FALSE` 的行 | 按 [README](README.md) 的"翻页何时真正进入直接翻转"查分配的内部位与段 |
| DxgKrnl 事件有 `IndependentFlip`（多平面叠加的日志也有应用缓冲在叠加层上翻页的 `disp.mpo: flip3 ... layer 1 enabled 1 ... window CLUSTER3` 行），停设备转储却只有层 0 的 dwm 主表面，也没有 `disp present counts` 行 | 旧版诊断只记层 0：叠加层上的翻页不进环形与转变表；分类计数挂在 `disp present counts` 行上，而这一行只在有 Present 调用时写，dwm 的帧走第 3 版多平面翻页、没有 Present 调用 | 看驱动版本的转储行带不带 `layer`、有没有 `disp flip counts` 行 | 换用带按层诊断的驱动，打开 `FlipTrace` 重新运行：叠加层出现 `layer 1 ...: none -> displayable allocation`、`layer1_displayable` 增长，即应用缓冲由叠加层扫出，直接翻转已经发生 |
| 类型 19 返回 0 | 能力未上报：`GpuDisplay` 为 0，或 `vop_mmu` 未就绪；光圈段长不低于 200 MB 门槛时系统才保留 `SupportDirectFlip` | 内核日志的 `qai` 警告行与能力报告 | 见 [README 的“段长为什么够 200 MiB 门槛”](README.md#段长为什么够%20200%20MiB%20门槛) |

## 未确认的原因与板上对照

已确认的只有 dwm 一侧的门：失败的那次运行里，候选每帧被记为 `DISPLAYSURFACE_REJECTCANDIDATE`（原因 3），没有支撑检查、没有转变、没有固定。驱动侧的原因没有隔离，下面四个变量都在两组读数之间。

| 变量 | 支持它是原因的证据 | 反对或未隔离的证据 |
|---|---|---|
| 多平面叠加开关 `Mpo` | 失败的那次运行 `Mpo 0 (default)`、没有 `qai: multi-plane overlay support` 行；直接翻转成功的那次运行 `Mpo 1 (registry)`、有能力行 | 另一份包的运行里没有 `disp.mpo` 与 `multi-plane overlay support` 行，直接翻转仍然发生：`flip_displayable=191`、144 `fDirectFlip=1` 4 次、`Pinning_Stop hr=0x0`。这一条单独否掉"Mpo 是必要条件" |
| 共享可显示分配的 Primary 位与源号（改动） | 改动之前的包 `flip_displayable=128`；改动之后的包 `flip_displayable=0` | 改动之后的应用缓冲读数为 `flags 0x21`、`alloc2 Flags=0x1`、`VidPnSourceId=0`；改动之前的 `-dflip` 探针用户态日志没有取到，不能逐字段对照 |
| 显示 DDI 的其它改动（时序提交、内容类型、HDR 能力扩展） | 与改动同在两包之间 | 与直接翻转的判定链没有直接联系；未单独核对 |
| 系统状态：虚拟显示器适配器 | 改动之前的包适配器列表 2 项；改动之后的包 3 项 | dwm 仍只有两个输出（`TargetStats` 两个 target），虚拟显示器的路径全部 inactive；未隔离 |

- 改动前后的直接翻转分类代码没有改动：`driver/alloc.c` 与 `driver/dispout_flip.c` 不在两包之间的改动里；改动集中在用户态的共享可显示分配判据、以及内核的显示 DDI 与能力报告。
- 结论写"未确认"：不把 `Mpo`、改动或系统状态中的任何一个当成原因，也不把改 `RKG_DISP_DEF_MPO` 当成修法。

### 板上对照

按排除力从大到小。第 1、2、3 条需要重装驱动包或改系统设置并重启。

1. 重装改动之前的包，`Parameters\Mpo` 设为 1（与 `flip_displayable=128` 的那次一致，那次是 `Mpo 1 (registry)`），`RK_UMD_DISPLAYABLE_PRIMARY` 按那次保持未设（该包同批的其它探针日志为 `default -> on`，`-dflip` 那次未核），保持当前系统状态（虚拟显示器适配器启用），用同一探针、同一录法与用户态日志再运行。判据：① 若 `flip_displayable` 增长、144 `fDirectFlip=1`、`Pinning_Stop hr=0x0` 都出现，原因在两包之间的驱动改动；若读数与失败的那次相同，原因在系统状态。② 取该次 `CreateSharedResource #n: displayable surface ... alloc2 Flags=... VidPnSourceId=...` 行与失败的那次逐字段对照：字段不同指向改动，字段相同把改动的分配字段这一面排除。
2. 同一失败包把 `Parameters\Mpo` 设为 1、重启 GPU 设备，同一录法再运行。判据：若直接翻转恢复，`Mpo` 与这次失败有关（与较早运行"无 Mpo 仍成功"的结论冲突，需要再查两次的其它差别）；若不恢复，排除 `Mpo`。
3. 同一失败包停用虚拟显示器适配器（`ROOT\DEVGEN\RK3588IDD`），同一录法再运行。判据：若直接翻转恢复，原因是系统状态，不需要改驱动；若不恢复，排除虚拟显示器。
4. 第 1 条②若字段相同而 ① 指向两包之间的驱动改动，改动的分配字段不是原因；把两包之间的显示 DDI 改动（时序提交、内容类型、HDR 能力扩展）逐个回退后生成驱动包，`Mpo 1` 保持不变，各运行一次。判据：恢复的那一包对应的改动是原因。

- 基准读数：较早的一次运行（另一份包）`setenv=[RK_UMD_DISPLAYABLE_PRIMARY=1]`、`hwcomp outputs=1`，没有多平面叠加能力，仍然有 `flip_displayable=191`、`disp.flip: trace trans #2 ... priv 0x21`、144 `fDirectFlip=1`、`Pinning_Stop hr=0x0`。

## 怎么查

1. 用户态日志的 `CheckDirectFlipSupport11_1 #n: pSupported=TRUE (compatible)` 只表示用户态驱动回答兼容，不表示 dwm 进入了直接翻转。
2. 用 `tools\board\dflip-trace.ps1` 录 dwm 与 DxgKrnl 的事件，再用 `tools\board\dflip-decode.ps1` 解。计数：289 每帧两条、291 与 186 每帧一条；290 与 186、291 相等表示每帧都停在候选阶段。没有 144、146、218～220、`Pinning_*` 表示没有尝试提升。
3. 停设备看 `disp present counts`、`disp flip counts` 与 `disp.flip: trace trans`。`FlipTrace` 关着时没有转变表，也没有 `disp flip counts` 行，只能看 `disp present counts` 的 `flip_displayable`（有 Present 调用时才有这一行）。打开后才有 `disp flip counts`、`disp.flip: trace dump` 与逐条转变；转变按层分开，叠加层上的直接翻转看 `layer 1`、`layer 2` 的转变与 `layer1_displayable`、`layer2_displayable`。
4. 内核日志的 `disp.mpo: Mpo …`、`qai: multi-plane overlay support …`、`disp.mpo: caps source …` 只作为变量记录：它们描述多平面叠加能力，不能单独判直接翻转的成败（见"未确认的原因与板上对照"）。
5. dwm 用户态日志的 `CreateDevice: DXGI base table 1.2 (… MPO unsupported)` 是日志文字：1.2 表实际填了多平面叠加四槽，dwm 不调用它们，这行字不表示能力缺失。

## 三组读数

| 行 | 改动之前的包 | 改动之后的包 | 较早的一次运行（另一份包） |
|---|---|---|---|
| `flip_displayable` | 128（停设备日志，没有转变表） | 0 | 191 |
| 转变表 | 没有录到（`FlipTrace` 关） | 只有 `other -> dwm primary surface` | `#2 dwm primary surface -> displayable allocation`，`priv 0x21` |
| 144 `fDirectFlip=1` | 没有录 ETW | 0 | 4 次 |
| `Pinning_Stop` | 没有录 ETW | 没有 | `hr=0x0` |
| `disp.mpo: Mpo …` | `Mpo 1 (registry)` | `Mpo 0 (default)` | 没有 `disp.mpo` 行 |
| `qai: multi-plane overlay support` | 有，`max 3 plane(s)` | 没有 | 没有 |
| Dwm-Compositor `Present_MPO` / `Present_Legacy` | 没有录 ETW | 0 / 511 | 未核 |
| 虚拟显示器适配器 | 适配器列表 2 项 | 适配器列表 3 项 | 未核 |
| `hwcomp outputs` | 2 | 2 | 1 |
| 探针环境 | 未核（同包其它探针为 `default -> on`） | 未设（`default -> on`） | `RK_UMD_DISPLAYABLE_PRIMARY=1` |
| 类型 19、类型 28、`CheckDirectFlipSupport` | 1、1、TRUE | 1、1、TRUE | 1、1、未核（该次证据里没有 `CheckDirectFlipSupport` 行） |

- `flip_displayable=128` 与转变表不是同一件事：前者来自停设备计数，后者要 `FlipTrace` 打开并转储。三组读数里只有较早的那次同时有转变表与 144。
- 表中"较早的一次运行"没有多平面叠加能力，直接翻转仍然发生；`Mpo` 不能单独解释失败的那次运行。

## 限制

- 驱动侧的原因未确认。本文件只给出判据与隔离变量的顺序，不给出缺省值的改法。
- 本文件只覆盖基本直接翻转。高级直接翻转（`IsAdvancedDirectFlipCompatible`）与 HDR 下的直接翻转不在范围内。
- dwm 的候选结构里各状态字段的含义未核实，判定条件按事件与反汇编的取值记录，见[桌面窗口管理器 dwm 的直接翻转](../../../external/dwm/direct-flip.md)。
