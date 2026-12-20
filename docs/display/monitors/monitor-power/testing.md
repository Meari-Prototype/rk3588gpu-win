# 显示器电源的测试

## 单元测试

十二组：`DSP-MON-MPWR power steps` 核对关停与恢复的步骤表，`DSP-MON-MPWR power events` 核对关闭期间各事件的处置，`DSP-MON-MPWR default` 核对两个开关的缺省值与缺省配置下门槛的结论，`DSP-MON-MPWR resume retry` 核对电源请求的处置与恢复接管留下的待重试，`DSP-MON-MPWR set timings power` 核对时序提交的 `Active` 位如何接到电源请求上，`DSP-MON-MPWR retry thread` 核对 10 秒重写回线程判有没有出帧，`DSP-MON-MPWR color` 核对关闭期间颜色表的口状态与唤醒末尾的补做，`DSP-MON-MPWR port 0 link off` 核对端口 0 关停步骤顺序与关链路写入决定、白名单及时钟守卫处置，`DSP-MON-MPWR port 0 wake geometry` 核对端口 0 关闭期间提交的几何记录与唤醒三级求解，`port 0 power-on fail` 核对端口 0 上电失败的 1080p60 回落、关输出收口与报告断开、测试开关位隔离及 1080p60 回落图层缩放几何，`port 0 power-on fail disconnect` 核对端口 0 上电两次均失败后的缓存与模式表清理、DDI 外延迟上报、时序路径状态回填及后续提交与子设备查询行为，`port 0 restart edid and clone vsync` 核对上电失败关停后重启设备的关态读 EDID、目标 0 模式表重建、复制模式一亮一待机与无扫描端口时的场同步及翻页完成上报。十二组均在 `test/hosttest_disp.c`。驱动的两个入口按 `RkgDispCalcPowerSteps` 的表执行、按 `RkgDispCalcPowerFail` 处置失败，单测按同一循环执行，因此核对的就是驱动的执行顺序。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`DSP-MON-MPWR power steps  43 passed, 0 failed`，`DSP-MON-MPWR power events  65 passed, 0 failed`，`DSP-MON-MPWR default  23 passed, 0 failed`，`DSP-MON-MPWR resume retry  16 passed, 0 failed`，`DSP-MON-MPWR set timings power  52 passed, 0 failed`，`DSP-MON-MPWR retry thread  12 passed, 0 failed`，`DSP-MON-MPWR color  13 passed, 0 failed`，`DSP-MON-MPWR port 0 link off  14 passed, 0 failed`，`DSP-MON-MPWR port 0 wake geometry  12 passed, 0 failed`，`port 0 power-on fail  25 passed, 0 failed`，`port 0 power-on fail disconnect  35 passed, 0 failed`，`port 0 restart edid and clone vsync  28 passed, 0 failed`，整份 `hosttest_disp: 6077 ok, 0 FAIL`，末行 `SELFTEST-DISP: PASS`。

### DSP-MON-MPWR 关停与恢复的步骤

| 检查 | 内容 |
|---|---|
| 两个口各自的步骤与顺序 | 端口 0 关停：核对、置 avmute、关链路、关桌面窗口、VP 关、PHY 关；恢复：统一为核对、点亮、扫描地址（不再包含快照写回步）。端口 1 关停：置 avmute、关链路、关图层、VP 关、PHY 关、TX_ON 关；恢复：核对、点亮、绑图层、扫描地址；VP1 仍由本驱动点着（`F_LIT`）时前面先执行关停六步，共十步。复制与扩展使用同一张表 |
| 标志仅管自己的口 | 端口 0 不看 `F_LIT` 与保留标志位；端口 1 不看保留标志位；端口 1 的关停表不看任何标志 |
| 方向不混 | 两个口乘标志的 16 种取值乘两个方向共 64 组：每张表不超过 10 步；关停表内没有点亮类步骤，恢复表内没有撤回类步骤（端口 1 带 `F_LIT` 时关停六步整段排在最前）；端口 0 关停仅含核对、置 avmute、关链路、关图层、VP 关与 PHY 关；端口 1 的关停表第一步是置 avmute，其余表（在该前缀之后）均从只读核对开始 |
| 重复调用 | 已关再关、已开再开：两个口、标志的 16 种取值都是 0 步，输出缓冲不动 |
| 参数不合格 | 端口 2、端口 `0xffffffff`、缓冲差一步、缓冲为 NULL：0 步、缓冲不动；最长的两张表正好放进 `RKG_DISP_PWR_STEP_MAX` |
| 失败后的处置 | 端口 0 恢复时点亮失败（1080p60 回落仍失败）：停下收口（不写回固件快照、不进扫描地址）；核对失败停下；扫描地址失败记下、接着做；端口 0 关停时核对失败停在 PHY 关之前，PHY 复位失败停下；端口 1 恢复时核对、点亮失败停下，绑图层失败扫描地址照做 |
| 步骤名 | 0、7、9、13、`0xffffffff` 是 `unknown`，1～6、8 与 10～12 逐字核对 |
| 端口 0 的图层几何 | 板上固件窗口（`ACT_INFO` `0x0437077F`、`VIR` `0x780`）优先于生效模式，得 1920×1080 行距 7680；窗口不知道时按 720p 生效模式得 1280×720 行距 5120，记下的行距 6144 时用 6144；模式全 0、行距装不下一行、没有模式或出参为 NULL 返回 0 |
| 恢复后端口 0 扫哪块 | 换模式回到 1080p 时源的 1080p 缓冲仍然扫描；按快照写回（固件 1080p 窗口）而源是 720p 缓冲时扫描固件帧缓冲 |

- 真实输入：源 0 传入目标 1 的提交 #1 与两块地址，源 1 传入目标 0 的提交 #5 与地址，固件窗口取板上读到的 `ACT_INFO` 与 `VIR`。
- 没有单测的部分：每步调的硬件函数、映射、轮询、日志拼接、`PortPowerOff` 的读写与持锁，只在驱动侧，靠开发板验证。

### DSP-MON-MPWR 关闭期间的事件

驱动在五处先查询 `RkgDispCalcPowerEvent`，再按返回值执行：

| 路径 | 按返回值做什么 |
|---|---|
| 翻页，`RkgDispSetVidPnSourceAddress` | 处置为只记的口从写入位图里去掉；一个口都写不了时只把地址记进源的 `PendingPa`，不写硬件、也不拒绝这次翻页 |
| 第二个口插回，`RkgDispHpdChange` | 只记 `Tgt[1].Connected`、清掉图层绑定标志，不点亮、不读 EDID |
| 第二个口 Commit，`RkgDispCommitPort1Mode` | 只记生效模式与生效标志，一笔寄存器不写 |
| 第一个口 Commit，`RkgDispCommitPort0Mode` | 记录目标模式、行距、生效标志与完整窗口几何 `Port0Geom`（置 `Port0GeomValid`），不清空 `Port0Win` 也不修改 `Port0WantDone`，唤醒时经 `RkgDispCalcPowerPort0Geom` 优先采用 `Port0Geom` |
| 光标的形状与位置，`RkgDispCursorMayWrite` | 处置为跳过时一律不写寄存器，`CursorSkipped` 加一；唤醒后按当前形状与位置补写一次 |

事件表 9 行乘 4 种关闭状态。`normal` 是正常做硬件动作，`recorded only` 是只记录，`skipped` 是这一次硬件动作不做，`cancelled` 是取消定时器。

| 事件 | 口号 | 都开 | 只第一个口关 | 只第二个口关 | 都关 |
|---|---|---|---|---|---|
| `flip` | 0 | normal | recorded only | normal | recorded only |
| `flip` | 1 | normal | normal | recorded only | recorded only |
| `hpd out` | 1 | normal | normal | normal | normal |
| `commit` | 0 | normal | recorded only | normal | recorded only |
| `commit` | 1 | normal | normal | recorded only | recorded only |
| `retry timer` | 0 | normal | cancelled | normal | cancelled |
| `stop device` | 不分口 | normal | normal | normal | normal |
| `cursor` | 0 | normal | skipped | normal | skipped |
| `cursor` | 1 | normal | normal | skipped | skipped |

取值规则：

- 翻页与 Commit 按口号取本口的关闭标志；口号不小于 2 返回 `normal`。
- 10 秒重写回与光标只看第一个口的关闭标志。
- 拔线与停止设备一律返回 `normal`，与关闭状态无关。
- 不认识的事件码返回 `normal`，一个笔误不会把硬件动作全部停掉。

第一个口的开关四组合。门槛返回 1 才真的动硬件，返回 0 只记一行原因。

| `Port0PowerOff` | `FirstPortModeset` | 门槛 | 日志里的英文原因 |
|---|---|---|---|
| 0 | 0 | 0 | `Port0PowerOff is 0: the first port keeps its output` |
| 1 | 0 | 0 | `FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing` |
| 0 | 1 | 0 | `Port0PowerOff is 0: the first port keeps its output` |
| 1 | 1 | 1 | `port 0 stops with the display` |

两个开关取非 0 的非 1 值也算打开。门槛为 0 时驱动打一行 `disp.child: power: uid N -> D3 recorded, no hardware action (…)`；门槛为 1 时才执行关停与恢复的步骤表。

事件名与处置名：`RkgDispCalcPowerEventName` 的 1 是 `flip`、3～7 依次是 `hpd out`、`commit`、`retry timer`、`stop device`、`cursor`，0、2、8、`0xffffffff` 是 `unknown`；`RkgDispCalcPowerActionName` 的 0～3 依次是 `normal`、`recorded only`、`skipped`、`cancelled`，其余是 `unknown`。

第二个口的处置只按它自己的关闭状态判，不等第一个口：第一个口关着时第二个口的 Commit 返回 `normal`。

- 真实输入：DSP-MON-MPWR 的输入是事件码、口号与两个关闭标志，取值集已全取：两个口乘四种关闭状态、口号 0、1、2 与不分口码 `0xffffffff`、事件码 1～7 与 0、8、`0xffffffff`；两个开关按板上 `REG_DWORD` 的取值习惯传入 0、1、2、7、`0xffffffff`。
- 没有单测的部分：各路径上的持锁、日志拼接、跳过与记录之后唤醒时的补写（桌面窗口、图层几何、光标），只在驱动侧，靠开发板验证。唤醒时重写桌面窗口的判定是翻页的 `RkgDispCalcDeskFlipPlan`，单测在 `DSP-SCAN-FLIP port0 flip plan`。

### DSP-MON-MPWR default 开关的缺省值

两个缺省值只引用 `driver/dispout_regs.h` 的 `RKG_DISP_DEF_PORT0_POWER_OFF` 与 `RKG_DISP_DEF_FIRST_PORT_MODESET`，单测里不另写数值。驱动读这两个开关时把同一对常量传给 `RkgDispCalcDisplaySwitch`。

| 检查 | 内容 |
|---|---|
| 两个开关的读法 | 没写返回 1；注册表写 0 返回 0；写 1、2、`0xFFFFFFFF` 返回 1。两个开关各 6 条 |
| 两个都没写 | 门槛 1，原因 `port 0 stops with the display` |
| `Port0PowerOff` 写 0 | 门槛 0，原因 `Port0PowerOff is 0: the first port keeps its output` |
| `FirstPortModeset` 写 0 | 门槛 0，原因 `FirstPortModeset is 0: Port0PowerOff is ignored, the first port keeps the firmware timing` |
| 两个都写 0 | 门槛 0，原因按 `Port0PowerOff` 给出 |
| 两个都写 1、2、`0xFFFFFFFF` | 门槛 1 |
| 门槛为 1 时第一个口的步骤表 | 关停：核对、置 avmute、关链路、关桌面窗口、VP 关、PHY 关；唤醒：统一为核对、点亮、扫描地址 |
| 唤醒失败的处置 | 点亮失败停下（关输出并报断开，不写回快照）；扫描地址失败记下、接着做；PHY 关失败停下 |
| 第一个口关着的期间 | 10 秒重写回取消，光标跳过，翻页与 Commit 只记录 |

- 真实输入：`Port0PowerOff` 写 0 的原因串是开发板实测 `disp.child: power: uid 0 -> D3 recorded, no hardware action (Port0PowerOff 0, FirstPortModeset 1: Port0PowerOff is 0: the first port keeps its output)` 一行里的原文；步骤表的期望是开发板实测 `Port0PowerOff` 为 1 时关停两步、唤醒三步的顺序。注册表开关没有“未定”取值，没写、0、1、2 与 `0xFFFFFFFF` 各输入一遍。
- 没有单测的部分：读注册表、启动日志的拼接与子设备电源的分派，只在驱动侧，靠开发板验证。

### DSP-MON-MPWR resume retry 恢复接管留下的待重试

驱动的 `RkgDispChildPower` 先查询 `RkgDispCalcChildPowerAction`，再按返回值只记录、做硬件动作，或重做一次唤醒步骤。

| 检查 | 内容 |
|---|---|
| 处置表 | 门槛 1：D3、D0 都是硬件动作，有没有待重试都一样。门槛 0：没有待重试时 D3、D0 都只记录；有待重试时 D3 仍只记录，D0 重做唤醒步骤。三个输入的非 0 非 1 值按非 0 算 |
| 接到开关上 | `Port0PowerOff` 写 0：四种“方向乘有没有待重试”里只有“D0 且有待重试”重做。两个开关都没写：门槛 1，待重试不改变处置。`FirstPortModeset` 写 0：门槛 0，请求只记录 |
| 重做用的步骤表 | 这一口记着关时统一为核对、点亮、扫描地址；重做之后记成开着，再来一次 D0 是 0 步 |

- 真实输入：门槛 0、没有待重试时关与开都只记录，对应开发板实测 `Port0PowerOff` 为 0 时每次请求的那一行 `disp.child: power: uid 0 -> D3 recorded, no hardware action (Port0PowerOff 0, FirstPortModeset 1: …)`。开关的取值经 `RkgDispCalcDisplaySwitch` 与 `RkgDispCalcPowerPort0Gate` 得到，缺省值引用 `dispout_regs.h` 的常量。
- 没有单测的部分：恢复接管入口置 `PortResumeRetry`、唤醒步骤清它、重做时的日志与随后的重写回、光标补写，只在驱动侧。恢复接管重做第一个口失败在开发板上没有出现过，这条路径没有开发板验证。

### DSP-MON-MPWR 时序提交的 Active 位

单测把三个纯函数按驱动的接法接起来：`RkgDispCalcSetTimingPower` 判要不要提请求，`RkgDispCalcChildPowerAction` 判做硬件动作还是只记录，`RkgDispCalcPowerSteps` 取步骤表；步骤表非空才算走过一遍序列。子设备电源请求经同一份状态与同一张步骤表模拟。

| 检查 | 内容 |
|---|---|
| 关显示器 | 两条路径、更新类型 0、`Active` 0，缺省门槛：两个口各提一次“关”，各执行一遍关停步骤。第一个口的关停表为核对、置 avmute、关链路、关桌面窗口、VP 关、PHY 关共六步，第二个口六步、前两步为置 avmute 与关链路 |
| 开显示器 | 同样两条路径、`Active` 1：两个口各提一次“开”。第一个口记着关时的唤醒表是核对、点亮、扫描地址，与生效时序有没有变无关 |
| 同一个请求重复到达 | 关之后再来 `Active` 0（含更新类型 2）、开之后再来 `Active` 1：不提请求，序列仍只走过一遍 |
| 只有一个目标变化 | 目标 1 保持 `Active` 1、目标 0 由 1 变 0：只关第一个口；反过来一个关、一个开时各做各的 |
| `Port0PowerOff` 为 0 | 第二个口仍然关；第一个口只记录一次、不走序列。同一请求再来不再记录；开的时候同样记录一次。有恢复接管留下的待重试时 `Active` 没变也提“开”，唤醒步骤重做一次；没有待重试时不提 |
| 路径被移除 | 更新类型 3、`Active` 0：不提请求，记下的 `Active` 保持原值；路径带 `Active` 1 回来而口开着时不走唤醒。口关着时被移除：不再走关停；带 `Active` 0 回来留在关着，带 `Active` 1 回来唤醒一次。更新类型 3、`Active` 1 同样不提。口开着而新增的路径就是 `Active` 0：提“关” |
| 两个来源先后到达 | 时序提交关之后子设备 D3：关停只走一遍。子设备 D0 之后时序提交 `Active` 1：唤醒只走一遍。子设备请求把口改成与 `Active` 不符之后，下一次时序提交按口的状态提请求。两个来源随机交替 64 次：每次之后口的状态等于最后一次请求的方向，走序列的次数等于状态变化的次数 |
| 没被收下的路径 | `Active` 0 或 1 而提交失败或色彩空间不支持：不提请求，记下的 `Active` 不变；之后被收下的 `Active` 1 仍然唤醒 |
| 取值边界 | 更新类型 0～3 各输入一遍；`Active`、口的状态、门槛与上一次的 `Active` 取非 0 非 1 值按非 0 算；输入为空不提请求；输出为空仍返回动作；六个原因码都有名字，表外的是 `unknown` |
| 目标 2 的 record-only 判定 | `PowerTimingActive[2]` 为 0 或 UID 2 明确在 D1/D2/D3 时只记录；Unspecified、D0 与未知值不拦 |

- 真实输入：开发板实测的时序提交聚合行。关显示器 `2 path(s); [0] target 1 update 0 active 0 …; [1] target 0 update 0 active 0 …`；开显示器同样两条、`active 1`；目标 0 离开拓扑 `[0] target 1 update 0 active 1 …; [1] target 0 update 3 active 0 …`；换模式与新增路径 `update 2 active 1`、`update 1 active 1`。门槛取开发板实测的两行：缺省 `Port0PowerOff 1 (default), FirstPortModeset 1 …: port 0 stops with the display`，与 `Port0PowerOff` 写 0 时的 `uid 0 -> D3 recorded, no hardware action (Port0PowerOff 0, FirstPortModeset 1: …)`。`DXGK_PATH_UPDATE` 的四个取值 `[SDK: d3dkmddi.h:9102-9107]` 各输入一遍，这个枚举没有“未定”一类的取值。
- 没有单测的部分：入口里取 `Accepted` 的条件、`PowerTimingActive` 的读写与持锁、`PowerReqLock`、日志拼接、共用入口里收重写回线程与补写光标的次序，只在驱动侧，靠开发板验证。

### DSP-MON-MPWR retry thread 重写回线程判有没有出帧

| 检查 | 内容 |
|---|---|
| 计数涨了 | 镜像取 `0x00`、`0x20`、`0x40`、`0x60` 四种，计数增量 1 与 600：都判在出帧 |
| 计数没涨、中断开着 | 镜像 `0x20`、`0x60`：判没有出帧，再写回 |
| 计数没涨、中断被屏蔽 | 镜像 `0x00`、`0x40`：计数不算证据，要看 `INT_RAW` |
| 只看镜像的 `FS_FIELD` 一位 | `0x7D`、`0xFFFFFFFF` 判没有出帧，`0xFFFFFFDF` 要看 `INT_RAW`；64 位增量回绕时仍算涨了 |
| 观察窗口之后 | `INT_RAW` 为 `0x000002AF`、`0x000002EF`、`0x20` 判在出帧；`0`、`0x28F`、`0x40`、`0xFFFFFFDF`（都没有 `FS_FIELD`）判没有出帧；观察期间计数涨了时不看 `INT_RAW`，判在出帧 |
| 观察窗口的长度 | `RKG_DISP_P0RETRY_PROBE_MS` 不小于 24 Hz 的两帧（84 ms） |

- 真实输入：镜像的四种取值是开发板实测的 `IrqEnable`（系统关着 `CRTC_VSYNC` 时是 `0x00`，第二个口点亮时多 `0x40`）；`INT_RAW` 的 `0x000002AF` 与 `0x000002EF` 是开发板实测的两个读数。
- 没有单测的部分：线程里写 `INT_CLR`、等待与读 `INT_RAW` 的次序，只在驱动侧。“中断被屏蔽时 `INT_RAW` 的 `FS_FIELD` 仍然置位”没有开发板验证。

### DSP-MON-MPWR color 关闭期间的颜色表

| 检查 | 内容 |
|---|---|
| 口状态 | 不在待机、电源开着：在出帧。不在待机、`PortPowerOff` 为 1（第一个口关着）：没有像素时钟。在待机、`PortPowerOff` 为 1（第二个口关着）：待机。在待机、电源开着：待机。两个输入的非 0 值都按非 0 算 |
| 接到按目标的处置上 | 没有像素时钟时把“待机”一格传给 `RkgDispCalcTgtGammaPlan`：1D 斜坡与类型 4 的矩阵都是只存不装；在出帧时是装表 |
| 唤醒末尾的补做 | Gamma 表与 3D 表的次数都没变：两样都补。只有 3D 表的次数变了（Gamma 表不在用，3D 表已在换模式的事件里重装）：只补 Gamma 表。只有 Gamma 表的次数变了：只补 3D 表。都变了：不补。次数回绕按变了算 |

- 真实输入：第一个口关着时的状态取自开发板实测的关停日志 `phy0 init/cmn/lane resets asserted, vp2 and esmart2 untouched`（VP2 的待机位为 0、`PortPowerOff[0]` 为 1）；第二个口关停时 VP1 进待机。
- 没有单测的部分：`RkgDispCtmStore` 的缓存与状态字段、按目标入口的日志、唤醒后的重装，只在驱动侧，靠开发板验证。

### DSP-MON-MPWR port 0 link off 端口 0 关停的关链路

| 检查 | 内容 |
|---|---|
| 关停步骤顺序 | 端口 0 关停表为核对、置 avmute、关链路、关桌面窗口、VP 关、PHY 关共六步，关链路位于置 avmute 之后、关窗口与 VP2 待机之前，名称为 `link off`；端口 1 关停六步表保持不变 |
| 扰码开且显示器声明 SCDC | 端口 0 在 594 000 kHz 对应扰码状态“开”、Pixio EDID 声明 SCDC、真实 HPD 高且 `CMU_STATUS` 三路时钟全开（`0x00000255`）时，执行写源端扰码关（`0x960`）与清除显示器 SCDC `0x20` = `0x00`；真实 HPD 低（`0x1de24240`）时仅关闭源端扰码；核对关链路与清除 SCDC 访问的全部 hdmi0 偏移均在 `RkgDispCalcHdmi0Access` 白名单内（`0x0B0` 只读，`0x960`/`0x0EC`/`0x0FC` 只写，`0x10C` 只读，`0x0F4`/`0x3020`/`0x3024`/`0x3028` 读写，`0x0E0` 跳过，`0x148` 挂起拦截）；唤醒时从“关”或“未知”重入 4K60 写显示器 `0x20`（`0x02 -> 0x03`）与 `0x960` = 1 |
| 扰码关，或未知而显示器未声明 SCDC | 148 500 kHz 对应状态“关”（无论显示器是否声明 SCDC），或状态“未知”（含未定义枚举值）且 Linkr EDID 未声明 SCDC（或无 EDID）时，`RkgDispCalcLinkSteps` 与 `RkgDispCalcLinkOffCmuPlan` 均返回零写入且不判失败 |
| 扰码未知且本口时钟关闭 | 状态“未知”（含未定义枚举值）且 `CMU_STATUS` 为开发板实测时钟关闭读数（`0x0000025a`、`0x0000024a`、`0x0000026a`）时，返回零写入且不判失败；对照：状态“开”且时钟关闭返回时钟失败（同样零写入），状态“未知”、声明 SCDC 且时钟全开（`0x00000255`）清除两端 |

- 真实输入：Pixio 与 Linkr 的开发板实测 EDID；开发板实测 `SYS_GRF SOC_STATUS1`（`0x1dff2240`、`0x001f2240`、`0x1de24240`）；开发板实测 `CMU_STATUS`（`0x00000255`、`0x0000025a`、`0x0000024a`、`0x0000026a`）；594 000 kHz 与 148 500 kHz 时钟；扰码状态枚举之外的未定义取值（`RKG_DISP_LINK_STATE_COUNT` 与 `0xFFFFFFFF`）。
- 未覆盖单测的部分：`RkgDispModeLinkOff`、`RkgDispHdmiQpLinkOff` 与 `RkgDispDdcScdcWrite` 的 MMIO 映射、只读准备核对、持锁与内核日志输出，需通过开发板验证。

### DSP-MON-MPWR port 0 wake geometry 端口 0 关闭期间记录与唤醒几何

| 检查 | 内容 |
|---|---|
| 关闭期间提交记录 | 目标 3840×2160（594 000 kHz），源 0 为 1920×1080 行距 7680、目标矩形 `(0,0,3840,2160)`：`RkgDispCalcPowerEvent` 返回 `RECORD`，`RkgDispCalcPowerPort0Record` 返回 1 并保留完整几何，覆盖 `CLUSTER2` 与 `ESMART2` |
| 唤醒采用已记录几何 | 传入上一步记录的 `Port0Geom`（`RecordedValid = 1`）：`RkgDispCalcPowerPort0Geom` 返回来源 `recorded geometry`，源 1920×1080 行距 7680 → 目标 `(0,0,3840,2160)`，缩放因子 `0x7FF7`、`0x7FF0`，覆盖 `CLUSTER2` 与 `ESMART2` |
| 无有效几何时的源模式回退 | `Port0GeomValid = 0`，源 0 提交模式 1920×1080 行距 7680，目标 3840×2160，缩放输入遍历 `0`、`IDENTITY`、`STRETCHED`、`ARCENTEREDMAX`、`254`、`255`：返回来源 `source mode fallback`，结果同上（`0x7FF7`、`0x7FF0`） |
| 开发板原文输入对照 | 目标 3840×2160 与行距 7680、无 `Port0Geom` 且 `Port0Win = 0`：断言 `RkgDispCalcPort0WinPack(3840, 2160, 7680)` 与既有 `RkgDispCalcPowerPort0Layer` 均保持返回 0；传入源 0 提交模式 1920×1080 行距 7680 时新入口经 `source mode fallback` 成功；源模式亦为 0 时返回 0（`none`） |
| 1:1 模式无回归 | 源 3840×2160 行距 15360 → 目标 3840×2160，在 `recorded geometry`、`source mode fallback` 与 `window fallback` 三条路径及两类窗口下均返回 1:1，缩放因子 `0`、`0`，与 `RkgDispCalcGeomIdentity` 逐字段一致 |
| 开发板实测 720p 缩放 | 源 1280×720 行距 5120 → 目标 3840×2160（`CLUSTER2` 与 `ESMART2`，源模式回退与已记录几何）：缩放因子 `0x5549`、`0x5541` |
| 边界与参数核对 | 目标尺寸不匹配的陈旧 `Port0Geom`（1920×1080 ≠ 3840×2160）自动跳过并转入 `source mode fallback`；无 `Port0Geom` 且无源提交模式时按固件 `Port0Win`（`0x0437077F` / `0x780`）返回 `window fallback`；640×480 → 3840×2160（6 倍）在 `ESMART2` 通过、在 `CLUSTER2` 拒绝且不回退陈旧 `Port0Win`；非 4 字节对齐行距、无效计划、空指针及来源名称纯函数均返回预期值 |

- 真实输入：开发板实测的 Pixio 3840×2160（594 000 kHz）复制模式输入（源 0 1920×1080 行距 7680）、开发板实测 1280×720 行距 5120 → 3840×2160 缩放因子（`0x5549`、`0x5541`）、开发板实测固件窗口（`0x0437077F`、`0x780`）与缩放枚举的未指定取值（`0`、`254`、`255`）。
- 未覆盖单测的部分：`RkgDispCommitPort0Mode`、`RkgDispCommitPort0Left`、`RkgDispVisibilityApply` 与 `RkgDispPowerProgram` 的持锁、日志输出与硬件写入序列，需通过开发板验证。

### port 0 power-on fail 第一个口上电失败处置

| 检查 | 内容 |
|---|---|
| 4K60 失败回落 1080p60 | 从开发板实测 Pixio EDID 解析真实 3840×2160@60（594 000 kHz）与 CTA VIC 16 1080p60（148 500 kHz，1920/2008/2052/2200 × 1080/1084/1089/1125）；`RkgDispCalcPort0PowerOnNextTry` 给出 `REQUEST` → `FALLBACK` → `NONE`；配合 `DispTestCommitFail = 0x10`（bit4）模拟完整上电循环，回落 1080p60 点亮并执行扫描地址，连接态保持 1 |
| 4K60 与 1080p60 均失败 | 配合 `DispTestCommitFail = 0x20`（bit5）模拟完整上电循环：步骤在 `program` 停下（不写回固件快照、不进入扫描地址），按端口 0 关停五步硬件序列收口，`Tgt[0].Connected = 0`、`Port0LeftOff = 1` 并报告断开 |
| 请求已是 1080p60 且失败 | `RkgDispCalcPort0PowerOnNextTry` 直接返回 `NONE`（不重复试 1080p60），1 次尝试后直接关输出并报告断开；空指针与未定义枚举值（`BACK`、`99`、`0xFFFFFFFF`）均安全返回 `NONE` |
| 上电失败处置与步骤表 | 遍历步骤码 0..14 与 `0xFFFFFFFF`，`RkgDispCalcPowerFail(0, Step)` 仅对 `SCAN` 返回 `NEXT`，对 `PROGRAM` 及其他步全部返回 `STOP`，不再返回 `RESTORE`；步骤码 9 名称为 `unknown`；端口 0 上电统一为 `check -> program -> scan` |
| Commit 失败表与停止设备不变 | `RkgDispCalcPort0FailAction` 各格期望值不变（步骤 0 回 0，步骤 1..6 回 `RESTORE | RETRY`）；`StopWalk(1, 1)` 顺序不变（停 HPD → 停重试 → 关 Gamma → 按快照写回 → 交还） |
| `DispTestCommitFail` 位隔离 | `0x10`（bit4）仅令端口 0 上电请求模式失败、1080p60 正常通过；`0x20`（bit5）与 `0x30` 令上电每次尝试都失败；`0x1`/`0x2`/`0x4`/`0x8`/`0xF` 及保留位 `0x40` 对上电无影响；`0x10`/`0x20` 对 Commit 无影响；越界口号与未定义尝试类返回 0 |
| 1080p60 回落图层与缩放几何 | 核对原始 VOP2 缩放因子（3840→1920 `0x2002`、2160→1080 `0x2003`、1280→3840 `0x5549`、720→2160 `0x5541`）；3840×2160 行距 15360 回落 1080p60 在 `CLUSTER2` 与 `ESMART2` 上均得满屏 `(0,0,1920,1080)`、横向 `0x2002` DOWN + 纵向 GT2 抽行 `Skip = 2`（`FactorY = 0`）；1920×1080 得 1:1 恒等；2560×1440 得双轴常规缩小；超 8 倍缩小源（16384×1080）返回 0 触发驱动退回 1:1 作为最后的处理 |
| 第二个口上电与回落不变 | `RkgDispCalcPort1NextTry`、`RkgDispCalcPowerSteps(1, ...)` 与 `RkgDispCalcPowerFail(1, ...)` 原有期望值逐条不变 |

- 真实输入：Pixio 开发板实测 EDID 中的 3840×2160@60（594 000 kHz）、CTA VIC 16 1080p60（148 500 kHz）、VOP2 实测缩放因子（`0x2002`/`0x2003`/`0x5549`/`0x5541`）、未定义枚举值（`99`、`0xFFFFFFFF`）。
- 未覆盖单测的部分：`RkgDispPort0TryModeLocked`、`RkgDispModeOffLocked`（端口 0）、`RkgDispReadTestCommitFail`、`RkgDispHpdQueuePort0PowerDisc` 与翻页/中断/可见性/光标对 `Port0LeftOff` 的内核路径交互，需通过开发板验证。

### port 0 power-on fail disconnect 上电两次失败后的缓存清理与延迟断开上报

| 检查 | 内容 |
|---|---|
| 两次尝试均失败后的状态与派发 | 从开发板实测 Pixio 384 字节 EDID 建出 12 条模式，输入实测唤醒路径（`[0] target 1 update 0 active 1`、`[1] target 0 update 0 active 1`）与 `DispTestCommitFail = 0x20`：关输出、`Tgt[0].Connected = 0`、`Port0LeftOff = 1`，EDID 缓存与目标 0 模式表清空且 `Port0EdidTried = 1`；在 DDI 调用栈内（`DdiInFlight` 非 0）`RkgDispCalcPort0DiscDispatch` 返回 `NONE`，离开 DDI 后唤醒热插拔线程（线程未启动时排队系统工作项）；本次时序提交中目标 1 报告 `0xE`、失败的目标 0 报告 `0xD`（移除路径 3 仍报告 `0xE`） |
| 失败后的双路径与单路径提交 | 强制连接检查下送来实测双路径（目标 1 `active 1`、目标 0 `active 0`）且提交因路径 `0->0` 未连接返回 `0xC01E0300` 时，两条路径状态均报告 `0xD`、电源侧按 `WHY_NOT_ACCEPTED` 不动作；仅含目标 1 的单路径提交（`update 1 active 1`）通过并报告 `0xE`；推荐拓扑在目标 0 断开时返回 0 条 |
| 失败后查询子设备 0 与恢复条件 | 物理显示器保持连接（实测 `SOC_STATUS1 = 0x1d3fe270`，bit16 为 1）连续轮询 32 拍：`Tgt[0].Connected` 与 `RkgDispCalcPort0Reported` 保持 0，`0xE03` 连接掩码由 `0x3` 变为 `0x2`；经真实 HPD 拔插边沿（`0x1de24240` 8 拍低 → `0x1d3fe270` 2 拍高）、`HdmiTestMask` bit0 的 20 s 模拟拔掉窗口（`0x1d3f6240`）或重启 GPU 设备重新播种后，子设备 0 恢复返回 1 |
| 模拟拔掉与端口 1、目标 2 不变 | `HdmiTestMask` bit0 模拟拔掉的清缓存、清模式表与上报步骤保持不变；端口 1 上电回落顺序、目标 2 状态判定与其余路径时序状态期望值保持不变 |
| 休眠恢复重做端口 0 失败收口 | 开发板实测 `DispTestCommitFail = 0x20` 两次上电失败关输出后，`RkgDispCalcResumePort0FailAction` 返回 `DISCONNECT`（不再置矛盾的 `PortPowerOff[0] = 1 / PortResumeRetry[0] = 1`）；重写回线程未退出或核对未改状态即失败时返回 `RETRY` |
| 息屏期间正常拔线不误改 `0xD` | 息屏期间正常拔线（`Tgt[0].Connected = 0, Port0PwrDisc = 0`）后收到 `SetTimings(Active = 1)` 且 `OutWakeFailedDisc = FALSE`：路径状态保持 `0xE` 不误判为 `0xD`，不触发延迟断开 |
| 关输出写序、重新点亮不改连接态及 `0xE03` 同口径 | 关输出（先 `Port0PwrDisc = 1` 再 `Connected = 0`）中间态无撕裂；Commit 重新点亮成功时 `Tgt[0].Connected` 保持原值，只在点亮前 `Port0PwrDisc` 为 1 时清 0：失败处置之后物理显示器仍接着（实测 `0x1d3fe270`，32 拍去抖不翻转），在采端口 0（`HpdPorts = 0x7`）时子设备 0 与 `0xE03` 仍报 0（掩码 `0x2`），不采端口 0（`0x2`、`0`）时回到恒连接的 1；正常换模式（`Connected = 1, Port0PwrDisc = 0`）两项都不变；点亮之后只有真实 HPD 翻转（`0x1de24240` 8 拍 → `0x1d3fe270` 2 拍）重新算接上；`RkgDispCalcPort0QueryConn` 在 `HpdPorts = 0x2 / 0x0` 且 `Port0PwrDisc = 1, Connected = 0` 时对开发板实测高电平 `0x1d3fe270` 同样报 `0`（`0xE03` 掩码 `0x2`），恢复后回到 `1`（掩码 `0x3`） |

- 真实输入：开发板实测 Pixio 384 字节 EDID、开发板实测唤醒与回退的 `SetTimings` 路径参数、`DispTestCommitFail = 0x20`、开发板实测 `SOC_STATUS1`（`0x1d3fe270`、`0x1d3f6240`、`0x1de24240`）与未定义来源及上下文枚举值（`99`、`0xFFFFFFFF`）。
- 未覆盖单测的部分：`RkgDispHpdDrainPort0PowerDisc` 的内核事件等待、工作项排队与 `DxgkCbIndicateChildStatus` 调用，需通过开发板验证。

### port 0 restart edid and clone vsync 重启后关态读 EDID、模式表重建与场同步上报

| 检查 | 内容 |
|---|---|
| 关态读 EDID 的时钟开关与恢复 | 输入上电失败关停后重启接管的开发板实测状态（`cmu_status = 0x0000026a`，关闭位 `0x2a`；`dsp_ctrl = 0x8001000f`；`pll_en = 0`；PHY0 12 项实测值）：`RkgDispCalcPort0SnapClock` 判为 `DARK`（`SnapKhz = 0`、`RelockKhz = 148500`），`RkgDispCalcPort0EdidReadPlan` 返回 `PHY_LOCK`（`WHY_OFF`）；按 1080p60 8 位（`1485000 kHz`）生成 135 项锁相计划打开 `LINKQP` 时钟（实测 `0x0000024a`），读完按 15 项关断计划重新置位 PHY0 三个复位（`0x2000`/`0x1000`/`0x0800`）并关闭 `PLL`/`BIAS`/`BGR`；停机写回 `RkgDispCalcRestoreStopReadEdid` 在缓存为空时返回 1 先补读 EDID |
| 实测 384 字节 EDID 重建模式表 | 校验开发板实测 Pixio 384 字节 EDID 指纹为 `0x88f1d775`，补读后 `RkgDispCalcPort0WriteBack` 对 594 000 kHz 快照恢复完整时序与扰码；无论停机已恢复 4K60 快照或从 `DARK` 接管补读，重建的目标 0 模式表均含 12 条模式且包含 `3840×2160@60`（VIC 97） |
| 复制模式一亮一待机的场同步 | 接管读回 `FwScanPa = 0xe5d10000` 可用且 `Port0LeftOff = 0` 时，只要 VP2 处于待机（`0x8001000f`）或无像素时钟（`DARK`），`RkgDispCalcPort0TakeoverStandby` 返回 1、统一就绪掩码 `RkgDispCalcReadyMask` 清零 bit0 得 `0x2`；复制源 `0x3` 的写入与确认集合仅为端口 1（`0x2`），端口 1 锁存到 `180`（端口 0 停在 `179`）即确认生效，目标 0 归入代报集（`0x1`）由端口 1 代为上报完成 |
| 无扫描端口时的翻页完成 | 源 0 下无任何扫描端口（`Ready = 0x0`、`Needed = 0x0`）时，已发布写组（如关平面 `present id 307`）当场确认生效，未就绪拒绝分支（`present id 180`）返回成功并记为已扫描，`RkgDispCalcOffTargetReportable` 对多平面通知及普通通知均判为可由合成 DPC 上报 |
| 未点亮目标 0 的时序状态与兼容 | 时序提交活动路径目标 0 已连接但仍停在待机时 `RkgDispCalcSetTimingPort0Unlit` 返回 1 并使输出状态报告 `0xD`；息屏正常拔线、移除路径、`Active = 0`、固件已点亮、端口 1 回落及目标 2 状态期望值全部不变 |
| 共享不出帧谓词与停机交还零超时 | 全组合核对 `RkgDispCalcPort0NotScanning`（`PortPowerOff`、`Port0LeftOff`、`Port0VpStandby` 三项全 0 才判出帧）；输入开发板实测停机现场（窗口 9 解绑、`CLUSTER2` `0xd6290000` 换回 `ESMART2`、固件帧缓冲 `0xe5d10000`），不出帧态下 `RkgDispCalcPort0DeskBackMst` 直接取 `0xe5d10000` 写入影子寄存器而不写入光圈段内地址，`RkgDispCalcStopHandoverNoScanWrite` 同时核对活动读回与软件缓存确保影子寄存器与软件缓存必为 `0xe5d10000`；启动接管正向换窗在 `Port0VpStandby = 1` 时即使 `DspCtrl` 未置待机位仍返回 `STANDBY` 跳过 |
| 点亮中途失败置回待机、写回保持档光标守卫、恢复待机与颜色端口状态 | 点亮第 3～6 步失败或 PHY0 关断将 `Port0VpStandby` 置回 1 时，`RkgDispCalcReadyMask` 清零 bit0（`0x2`）；输入开发板实测 `CursorPa = 0xe5250000`，`RkgDispCalcPort0CursorLateBind` 在待机或上电中延后、点亮出帧后补绑一次，`RkgDispCalcWbKeptCursorLateBind` 在停止设备写回落入保持当前模式档时禁止补绑；`RkgDispCalcResumePort0Standby` 在 `DSP_CTRL = 0x0001000f` 且 PHY0 无像素时钟时保持返回 1；颜色端口状态在 `Port0VpStandby` 或 `Port0LeftOff` 非 0 时按 `NO_CLOCK` 仅保存不装表 |

- 真实输入：开发板实测 `cmu_status`（`0x0000026a`、`0x0000024a`）、`dsp_ctrl = 0x8001000f`、`esmart2 mst = 0xe5d10000`、`cluster2 mst = 0xd6290000`、`CursorPa = 0xe5250000`、PHY0 12 项读数、Pixio 384 字节 EDID（指纹 `0x88f1d775`）、复制模式 `present id 180` / `179` 及关平面 `present id 307`。
- 未覆盖单测的部分：`RkgDispPort0EdidReadOnce`、`RkgDispRestorePort0` 与 `RkgDispQueueNoScanVsync` 的内核锁与 `DxgkCbQueueDpc` 调度，需通过开发板验证。

## 编译

```
pwsh -NoProfile -File tools\build.ps1
```

结果：`SELFTEST: PASS`，各变体 `0 errors, 0 warnings`，最后一行 `output:` 是生成驱动包的目录。

只核对改过的内核源文件能否过 `/kernel` 编译时：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\dispout_mode.c driver\dispout_hdptx.c driver\dispout_calc.c
```

结果：每个文件一行 `ok    driver\… (0 warnings)`，末行 `RESULT: OK (3 file(s), /kernel ARM64 /W4 /WX)`。

## 脚本

`tools/board/monitor-power.ps1` 在电脑上就能核语法、两条不动显示器的形态与状态块的解析，上板前先运行这四条。

1. 语法检查：

   ```
   pwsh -NoProfile -Command '$e=$null; [System.Management.Automation.Language.Parser]::ParseFile("tools\board\monitor-power.ps1",[ref]$null,[ref]$e) | Out-Null; "parse errors: " + $e.Count'
   ```

   结果：`parse errors: 0`。

2. 关显示器的形态，只打印要做的事：

   ```
   pwsh -NoProfile -File tools\board\monitor-power.ps1 -Off -DryRun
   ```

   结果：`RESULT action=off session=<会话号> dry_run=yes changed=no failed=no`，退出码 0。

3. 查询形态：

   ```
   pwsh -NoProfile -File tools\board\monitor-power.ps1 -Query
   ```

   结果：`RESULT action=query session=<会话号> dry_run=no changed=no failed=no`，退出码 0。不在开发板上时先有一行 `NOTE: <机器名> is not the board (no rk3588gpu service)`，不当作失败。

4. 对取回电脑的内核日志核对状态块（不访问设备；电脑上没有 `gpudiag` 时 0xE03 一段写 `gpudiag not found`，不当作失败）：

   ```
   pwsh -NoProfile -File tools\board\monitor-power.ps1 -Query -KernelLog <取回的内核日志文件>
   ```

   结果：状态块 `-- display power (last request per target, from the driver log) --` 下每个目标两行，写法见下文“脚本的状态块”。

### 脚本的状态块

状态块按驱动日志取每个目标最后一次显示器电源请求的结果行。两种来源的行都认，并在输出里写明来源：

| 来源 | 驱动日志行的开头 | 状态块里的 `source:` |
|---|---|---|
| 时序提交的 `Active` 位（缺省配置） | `disp.mode: set timings: power: target N active A -> B` | `set timings Active (active A -> B)` |
| 子设备电源请求（`SetTimings` 写 0） | `disp.child: power: uid N -> D0\|D3` | `child power request (D0\|D3)` |

每个目标第一行是 `tgt[N] port N (linkr|pixio): <状态>; source: <来源>`，第二行是日志原文。`<状态>` 按结果词给：

| 日志里的结果词 | `<状态>` |
|---|---|
| `stopped` | `off (stopped)` |
| `NOT stopped` | `still on (the stop FAILED)` |
| `woken` | `on (woken)` |
| `NOT woken` | `wake-up FAILED` |
| `recorded, no hardware action` | `on requested, recorded only (the port keeps its output)` 或 `off requested, …` |
| `not applied`（只有时序提交来源） | `on requested, not applied (the port state is unchanged)` 或 `off requested, …` |

- 开头之后紧跟冒号的说明行不算结果，不取；其中 `…: port 1 woken after port 0 …` 记到目标 1。时序提交来源的 `target N update 3 active A: …` 一行不是请求，不取。
- 日志尾部两种行都没有时，状态块写 `no display power line in the log tail: neither "disp.mode: set timings: power:" nor "disp.child: power:" (no request since the driver loaded)`。
- 两种来源的行都有时取时间上最后的一条，与来源无关。

> 注意：`-Off` 与 `-On` 不加 `-DryRun` 只能在开发板上运行。不在开发板上时脚本自己拒绝，打 `ERROR: not the board: only -Query, or -Off/-On with -DryRun, runs here`，退出码 2。

## 开发板测试

系统的请求有两个来源，日志的开头不同，`disp.power:` 的步骤行相同：

| 配置 | 系统送什么 | 结果行的开头 | 关显示器时目标 0 的路径 |
|---|---|---|---|
| 缺省（挂 `DxgkDdiSetTimingsFromVidPn`） | 时序提交，两条路径 `update 0`，`active 0` 或 `active 1` | `disp.mode: set timings: power: target N active A -> B` | 仍在拓扑里；系统随后把两个源设为不可见 |
| `SetTimings` 写 0 并重载驱动 | 子设备 D3 与 D0 | `disp.child: power: uid N -> D3\|D0` | 系统先提交 0 条路径，目标 0 离开拓扑，然后发 D3 |

按下面的判据看日志，先运行 `-Query` 记一次状态，再运行 `-Off` 与 `-On`。下面各条写的是子设备来源的行；缺省配置下把结果行的开头换成时序提交的那一种，并按“缺省配置的判据”一条核对。

- 缺省配置的判据（时序提交来源；这一来源的关口与唤醒在开发板上走过：切片 `DSP-TOP-PWR:default-on` 里两个目标都是 `set timings: power: target <n> active 1 -> 0 stopped` 与 `active 0 -> 1 woken`，见[显示电源的测试](../../topology/display-power/testing.md)）：
  - `-Off`：聚合行 `disp.mode: set timings: 2 path(s); [0] target 1 update 0 active 0 …; [1] target 0 update 0 active 0 … -> status 0x00000000 (commit 0x00000000)` 之后，依次是端口 1 的六行 `disp.power: port 1 off step …` 与 `disp.mode: set timings: power: target 1 active 1 -> 0 stopped: the port sequence in the disp.power lines above (PortPowerOff 1, off cycles C)`，再是端口 0 的六行 `disp.power: port 0 off step 1/6 check: done: …`、`step 2/6 avmute on: …`、`step 3/6 link off: done: …`（4K60 扰码状态下其前输出 `disp.hdmi: port 0 link off: … scdc tmds_config 0x03 -> 0x00, scramb_config0 wrote 0, state off`）、`step 4/6 layer off: done: desktop window 8 closed`、`step 5/6 vp off: …`、`step 6/6 phy off: done: …` 与 `disp.mode: set timings: power: target 0 active 1 -> 0 stopped: …`。Linkr 与 Pixio 都无信号。
  - `-On`：聚合行（`active 1`）之前，提交本体对端口 0 写的是 `disp.mode: port 0 commit: … both unchanged …: no register written`，这是口关着时的正常现象。聚合行之后是端口 1 的 `check`、`program`、`layer on`、`scan` 四行与 `… target 1 active 0 -> 1 woken: …`，再是端口 0 换模式自己的几行（结尾 `disp.mode: port 0 commit: WxH clk K khz vic V applied (…)`）、`disp.power: port 0 on step 1/3 check`、`2/3 program`、`3/3 scan` 三行与 `… target 0 active 0 -> 1 woken: all power steps done (PortPowerOff 0, failures F)`。Linkr 回到桌面。
  - `program` 之前有一行 `disp.mode: port 0 layer: … closed (…); the window description … waits for the new scan address`：换模式第 6 步把桌面窗口关着，唤醒后的第一帧翻页按描述写整张表打开它。纯色判读要在画过一帧之后做。
  - 显示器关着期间系统再提交 `active 0` 时没有第二遍 `disp.power: port N off step …`；`-On` 之后再提交 `active 1` 时没有第二遍 `on step …`。
  - 脚本的状态块：`-Off` 之后两个目标都是 `off (stopped); source: set timings Active (active 1 -> 0)`，`-On` 之后都是 `on (woken); source: set timings Active (active 0 -> 1)`。驱动加载后第一次 `-Off` 之前的状态块写 `no display power line in the log tail …`，是正常现象。
- 前置：新路径（`GpuDisplay` = 1），两台扩展，目标 0 接 Linkr、目标 1 接 Pixio。板上管理员 pwsh 7 运行脚本。
- `-Off` 的脚本输出：依次打印 `-- state before off --`、`-- session 1 output --`、`-- state after off --` 三块，末行 `RESULT action=off session=<会话号> dry_run=no changed=yes failed=no`，退出码 0。子设备来源下，前一个状态块每个目标是 `on (woken); source: child power request (D0)`（驱动加载后还没有请求时写 `no display power line …`），后一个是 `off (stopped); source: child power request (D3)`；`Port0PowerOff` 写 0 时目标 0 是 `off requested, recorded only (the port keeps its output)`。
- `-Off` 之后端口 1 有关停日志：依次五行 `disp.power: port 1 off step 1/5 link off: done` 到 `step 5/5 tx_on off: done`，再有 `disp.power: port 1 off done: all steps done (PortPowerOff 1, failures 0)`。中间夹着 `disp.vop2: port 1 standby confirmed` 与 `disp.phy: port 1: resets re-asserted`。Pixio 无信号或待机。
- 启动日志（缺省开关，`Port0PowerOff` 未设）：`disp: Port0PowerOff 1 (default), FirstPortModeset 1 (read by the takeover snapshot): port 0 stops with the display`。
- `-Off` 之后端口 0 的判据（缺省开关，子设备来源）：系统先把两个源设为不可见，再提交 0 条路径，目标 0 离开拓扑，然后发 D3。端口 0 依次输出六步：`disp.power: port 0 off step 1/6 check: done: FirstPortModeset 1, snapshot valid, relock clock K khz, Port0AppliedValid A`、`step 2/6 avmute on: …`、`step 3/6 link off: done: …`、`step 4/6 layer off: done: desktop window 8 closed`（`DeskCluster` bit0 为 1 时窗口号是 6）、`step 5/6 vp off: …` 与 `step 6/6 phy off: done: phy0 init/cmn/lane resets asserted, …`，再有 `disp.power: port 0 off done: all steps done (PortPowerOff 1, failures 0)` 与 `disp.child: power: uid 0 -> D3 stopped: …`。两个口都关，Linkr 无信号；这段时间 Linkr 截图取不到画面是正常现象。
- `Port0PowerOff` 写 0 并重启 GPU 设备之后的判据：启动日志是 `disp: Port0PowerOff 0 (registry), FirstPortModeset 1 (read by the takeover snapshot): Port0PowerOff is 0: the first port keeps its output`；`-Off` 之后驱动只记录 `disp.child: power: uid 0 -> D3 recorded, no hardware action (Port0PowerOff 0, FirstPortModeset 1: Port0PowerOff is 0: the first port keeps its output)`，没有 `disp.power: port 0 off step …` 行；第一个口保持输出，扫描固件帧缓冲，画面黑，但信号没有断。
- 关闭期间翻页的处理（子设备来源）：系统在关闭显示器前已经提交 0 条路径，关闭期间不翻页，因此 `flip recorded` 与拒绝行在板上都是 0 条。系统事件日志里没有超时恢复记录。时序提交来源下路径仍在拓扑里，关闭期间有没有翻页没有实测；有翻页时是 `disp.flip: source S flip recorded, no register written: …`，停止设备那行的 `flips recorded` 非 0，都不算失败。
- 只有一个口关着、另一个口仍在出帧时（例如 `Port0PowerOff` 写 0，第二个口关着而第一个口在出帧），关闭期间有完成上报。停止设备那行的 `flips reported` 增长。
- 整张适配器没有出帧的口时（例如两个口都关停），子设备来源下系统先提交 0 条路径，关闭期间没有翻页；若时序提交来源下关闭期间仍有翻页到达，由合成 DPC（`RKG_DISP_PEND_OFF_SYNTH`）上报完成，系统事件日志里没有超时恢复，`-On` 之后恢复硬件帧起点上报。
- `-On` 之后端口 1 恢复：有 `check`、`program`、`layer on`、`scan` 四行，`layer on` 的 `desktop bound 1`，结尾 `disp.power: port 1 on done: all steps done (PortPowerOff 0, …)`。
- `-On` 之后端口 0 恢复（缺省开关）：有 `check`、`program`、`scan` 三行 `disp.power: port 0 on step …: done`，`program` 一行之前是换模式自己的几行，其中有 `disp.mode: port 0 commit: WxH clk K khz vic V applied (…)`；结尾 `disp.power: port 0 on done: all steps done (PortPowerOff 0, failures 0)` 与 `disp.child: power: uid 0 -> D0 woken: …`。Linkr 回到桌面。
- `-On` 之后端口 0（`Port0PowerOff` 写 0）：只有 `disp.child: power: uid 0 -> D0 recorded, no hardware action …`，第一个口一直有信号。
- 停止设备时看计数：`disp: power counters: …` 一行。系统关显示器时先提交 0 条路径，关闭期间不翻页，因此两个口的 `flips recorded` 与拒绝行都是 0；`cursor writes skipped` 非 0 说明光标没等满轮询预算。
- 端口 0 唤醒时请求模式失败并回落 1080p60（开发板可用 `DispTestCommitFail = 0x10` 复现）：依次出现 `disp.power: port 0 on try (requested): … FAILED at step 4 (phy lane failed (DispTestCommitFail bit4)…), retrying at 1080p60 (vic 16)`、`disp.power: port 0 on try (1080p60 fallback): 1920x1080 clk 148500 khz vic 16 ok (…)`、`disp.power: port 0 on fallback ok: …` 与 `disp.power: port 0 on done: all steps done, fell back after: …`；无 `disp.mode: port 0 restore` 行，无 `disp.mode: port 0 retry: armed` 行。
- 端口 0 唤醒时全部尝试失败（开发板可用 `DispTestCommitFail = 0x20` 复现）：依次出现请求模式与 1080p60 回落两条 `FAILED at step 4` 行、`disp.power: port 0 on step 2/3 program: FAILED: … no snapshot write back, shutting port 0 off`、`disp.power: port 0 on failed (…): shutting port 0 output off, clearing Tgt[0].Connected, edid cache and target 0 mode list, and deferring target 0 disconnect report outside the DDI (no snapshot write back, no 10s retry)`、`disp.mode: port 0 off: … Port0AppliedValid 0, Port0GeomValid 0, Tgt[0].Connected 0, Port0LeftOff 1`、`disp.mode: port 0 disconnected (power-on failure): edid cache cleared …, target 0 mode list emptied …`、`disp.power: port 0 on FAILED: … (PortPowerOff 0, failures F)`、`<请求的说明> NOT woken: …` 与 `disp.child: child 0 disconnect queued after the power request …`；时序提交返回后由热插拔线程输出 `disp.hpd: child 0 reported disconnected (source: power-on failure, context: hpd thread, connected 0; port 0 output off, Port0LeftOff 1, Tgt[0].Connected 0; reason: …)`，之后 `display-topo.ps1 -Mode query` 中目标 0 为 `available=False`；无 `disp.mode: port 0 restore` 行，无 `disp.mode: port 0 retry: armed` 行。
- 关闭期间送颜色表（缺省开关）：`-Off` 之后运行 `kmtprobe ctm 0 1`，再运行 `-On`。`-Off` 期间应有一行 `disp.ctm: matrix on port 0 stored, no register written: …`，没有 `disp.ctm: … cfg_done … did not self clear` 行，`CTM` 输出的 `status` 为 0（这时读回的 3D 表仍是关着的，表在唤醒后才装）；`-On` 之后有一行 `disp.ctm: reinstall on port 0 …`，Linkr 截图的颜色与显示器开着时运行同一条命令的结果相同。做完运行 `kmtprobe ctm 0 0` 关表。
- 唤醒之后 3D 表还在：显示器开着时先运行 `kmtprobe ctm 0 1`（Gamma 表不在用），再 `-Off`、`-On`。`-On` 之后 Linkr 截图的颜色与 `-Off` 之前相同，日志里没有 `disp.ctm:` 的 W 行。重装只写一遍这一点在开发板上没有计数可看（事件重装的日志只写第一次，次数不进诊断输出），由主机单测 `DSP-MON-MPWR color` 核对判定。
- 恢复接管留下的待重试：只有恢复接管重做某个口失败时才出现，正常的 `kmtprobe -dispresume` 不触发。出现时的判据：`disp.resume: … port 0 re-takeover … FAILED: … (PortPowerOff[0] 1, …); port 0 stays recorded off and is retried at the next child D0 of uid 0 …`，之后的子设备 D0 有 `disp.power: port 0 on step …` 行；`Port0PowerOff` 写 0 时这之前另有一行 W `… but an earlier resume takeover failed and left it recorded off …: running the wake-up steps once to bring it back`。
- 休眠恢复时第一个口点亮失败（开发板可用 `DispTestCommitFail = 0x20` 加 `kmtprobe -dispresume` 复现；模拟接管换了第一个口的时序，恢复入口按恢复表重做第一个口）：依次出现请求模式与 1080p60 回落两条 `disp.power: port 0 on try (…): … FAILED at step 4 (phy lane failed (DispTestCommitFail bit5)…)`、`disp.power: port 0 on failed (…): shutting port 0 output off, …`、`disp.mode: port 0 off: … Tgt[0].Connected 0, Port0PwrDisc 1, Port0LeftOff 1` 与 `disp.mode: port 0 disconnected (power-on failure): edid cache cleared …`；恢复行为 `disp.resume: disp resume test: port 0 re-takeover by the mode switch six steps (…) FAILED: … (PortPowerOff[0] 0, PortResumeRetry[0] 0, failures F); port 0 output is off (Port0PwrDisc 1, Port0LeftOff 1, Tgt[0].Connected 0), child 0 disconnect will be reported outside the DDI`，没有 `port 0 stays recorded off and is retried at the next child D0` 字样；随后 `disp.child: child 0 disconnect queued after the power request (Tgt[0].Connected 0, Port0LeftOff 1, Port0PwrDisc 1; reason: …; reported outside the DDI)`，恢复入口返回之后有 `disp.hpd: child 0 reported disconnected (source: power-on failure, context: hpd thread|work item, connected 0; …)`。之后的子设备 D0 不再执行 `disp.power: port 0 on step …`；`0xE03` 的连接掩码第 0 位为 0；系统查询子设备 0 时日志写 `connected 0 (power-on failure, …)`。做完把 `DispTestCommitFail` 写回 0，经插拔或重启 GPU 设备恢复第一个口。
- 关闭期间的蓝屏：缺省开关下 `-Off` 之后两个口都没有信号，这段时间发生蓝屏时 Linkr 上没有蓝屏画面，属于已知现状，原因见 [design.md 的“关闭期间的蓝屏”](design.md#关闭期间的蓝屏)。蓝屏画面的判据要在显示器开着时做。
- 回退：`-On` 之后第一个口没有信号时，把 `Port0PowerOff` 写成 0（`reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v Port0PowerOff /t REG_DWORD /d 0 /f`）并重启 GPU 设备，停止设备的写回会先重新锁定 PHY0；仍不行就重启开发板。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.1814 | 通过：两条路径回归 0 失败；缺省开关下端口 1 关停与恢复正确；`Port0PowerOff` 为 1 时两个口都关，唤醒时端口 0 重新执行换模式六步、Linkr 恢复桌面；没有超时恢复。系统关显示器时先提交 0 条路径再发 D3，关闭期间没有翻页，缺省开关下第一个口改为扫描固件帧缓冲，画面黑但有信号 |
| 2026-10-24 | 0.0.1024.2241 | `-Query` 经 ssh 通过：`the state query runs in this session (0): no scheduled task, 0xE03 needs the admin token`，`connected port0 port1 (mask 0x00000003), seq 1`，`RESULT action=query session=0 dry_run=no changed=no failed=no`。`-Off`、`-On` 这次没运行 |
| 2026-11-22 | 30.0.1122.433 | 复制模式下显示器关（`monitor-power.ps1 -Off`）时第一个口关链路：满足。`port 0 off step 3/6 link off: done: scrambler state now off` 一行在 VP 关一行之前 |
| 2026-11-22 | 30.0.1122.433 | 约 10 秒后显示器开（`-On`）时第一个口按记下的几何恢复 3840×2160：满足。`port 0 on step 2/3 program: done: 3840x2160 clk 594000 khz vic 97: … layer 1920x1080 pitch 7680 -> (0,0,3840,2160) scale 0x7ff7 0x7ff0 skip 0 (recorded …)` |
| 2026-11-22 | 30.0.1122.433 | 唤醒后第一个口的扫描地址等于源 0 的主表面地址：满足。`port 0 on step 3/3 scan: done: source 0 main 0x00000000d6290000, scan 0x00000000d6290000` |
| 2026-11-22 | 30.0.1122.433 | 唤醒后第一个口的桌面窗口与链路：满足。桌面在 `CLUSTER2`，`scdc tmds_config 0x00 -> 0x03` |
| 2026-11-22 | 30.0.1122.433 | `HdmiTestMask` bit0 由 0 写 1 模拟拔插（20 秒后电平恢复）：满足。先报告 `child 0 reported disconnected (port 0 output kept, …)`，电平恢复后上电各行与显示器开时相同 |
| 2026-11-22 | 30.0.1122.433 | 唤醒时请求的模式失败（`DispTestCommitFail` = 16）后回落 1080p60：满足。`port 0 on fallback ok: 1920x1080 clk 148500 khz vic 16 …`，目标 0 仍为接上、活动 |
| 2026-11-22 | 30.0.1122.433 | 唤醒时两次尝试都失败（`DispTestCommitFail` = 32）后系统仍把目标 0 视为可用：不满足。关输出与报告断开两行都在（`escape 0xE03 connected mask 0x3 -> 0x2`），`display-topo.ps1 -Mode query` 里目标 0 为 `active=False available=True` |
| 2026-11-22 | 30.0.1122.433 | 删去 `DispTestCommitFail` 并重启 GPU 设备后第一个口恢复 3840×2160：满足。`port 0 link set: pixel 594000 khz … scdc tmds_config 0x00 -> 0x03`，桌面在 `CLUSTER2`，拓扑为复制模式 |
| 2026-11-22 | 30.0.1122.433 | 关开、模拟拔插、失败路径与停止设备四段的内核日志：满足。E 行 0，页错误与超时行 0；测试开关造成的失败行为 W 级 |
