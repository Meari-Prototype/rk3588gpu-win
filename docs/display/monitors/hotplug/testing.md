# 热插拔的测试

## 单元测试

本模块的主机单测主要在 `test/hosttest_disp.c`，就绪行一组在 `test/disp/test_ready.c`，另有 kshim 用例；都随 `test/run-disp.ps1` 运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`SELFTEST-DISP: PASS`，`hosttest_disp: <N> ok, 0 FAIL`；本模块各组全部 `0 failed`。

### DSP-MON-HPD hpd

直接编译 `driver/dispout_hpd.h`：状态机是纯函数，头文件不包含内核头。

| 用例 | 期望 |
|---|---|
| 首个采样 | 只播种，不报告变化 |
| 同值重复 | 不报告变化 |
| 单次毛刺（1 之间的一个 0，或反之） | 稳定态不变 |
| 连续 2 个新值 | 翻转一次，返回新稳定态 |
| 翻转后再给同值 | 不报告变化 |
| 非法采样（7、-1） | 不报告变化，状态不动 |
| 开发板六次稳定态的 `SOC_STATUS1` 原值 | bit24 与日志的 `connected` 一致 |
| 同一串原值传入状态机 | 首次播种，之后五次翻转 |

结果：`DSP-MON-HPD hpd  15 passed, 0 failed`。

### DSP-MON-HPD hpd pulse

测的是第二个口的 HPD 脉冲两档规则（`RkgDispCalcHpdPulseStep`）与被忽略的脉冲之后的 EDID 比对（`RkgDispCalcHpdEdidSame`），纯函数在 `driver/dispout_hpd.h`。脉冲时长取开发板实测的 Pixio：第二个口关闭之后 750、800 ms；从无信号收到信号之后 631、642、679 ms；点亮之后 504、796 ms；`HdmiTestMask` = 2 模拟的一段 11 289 ms。另按阈值两侧取 1 999、2 000、2 001 ms 与 5 000 ms。

逐拍序列按热插拔线程的先后模拟：每 250 ms 一拍，采样取开发板实测的 `SOC_STATUS1` 原值，拉低 `0x005f2240`、回到高 `0x1d7f2250`（bit24），去抖两个方向各 2 个采样。

| 用例 | 期望 |
|---|---|
| 下降沿或压着的一段：0、2 000 ms；2 001 ms | 压着；按拔掉 |
| 上升沿、这一段没有压着（已按拔掉上报） | 按接上，与时长无关 |
| 上升沿、这一段压着：2 000 ms；2 001 ms | 忽略并重读比对；先按拔掉再按接上 |
| 七个开发板实测的脉冲（504～800 ms） | 下降沿压着，上升沿忽略 |
| 逐拍：七个开发板实测的脉冲 | 整段忽略一次，不上报拔掉、不上报接上 |
| 逐拍：1 999、2 000 ms；2 001、5 000、11 289 ms | 前两个整段忽略；后三个超过阈值的那一拍按拔掉上报一次，回到高按接上一次 |
| 逐拍：200 ms（只有一个低采样） | 去抖不翻转，什么都不做 |
| EDID 比对：板上 Pixio 的 384 字节 EDID 与自己比 | 相同 |
| EDID 比对：字节 126 翻转（扩展块数那一字节） | 不同，位置 126，两边的值都报得出 |
| EDID 比对：前 256 字节对整份 384 字节，公共前缀相同 | 不同，位置 256，短侧返回"没有字节" |
| EDID 比对：整份对空读 | 不同，位置 0，重读侧返回"没有字节" |
| 两个开发板 `SOC_STATUS1` 原值 | `0x005f2240` 读成低，`0x1d7f2250` 读成高 |

结果：`DSP-MON-HPD hpd pulse  13 passed, 0 failed`。

### DSP-MON-HPD conn state

测的是 0xE03 的连接掩码与序号。端口的 HPD 取自板上 `SOC_STATUS1` 原值：bit16 是端口 0，bit24 是端口 1。并发用模拟的比较交换核对。

| 用例 | 期望 |
|---|---|
| 板上 10 个 `SOC_STATUS1` 原值（拔掉 4 个、插回 6 个） | 拔掉报 `0x1`，插回报 `0x3` |
| 两口都接、只接端口 0、只接端口 1、都不接 | `0x3`、`0x1`、`0x2`、`0x0` |
| `PortMask` 为 `0x1` 或 0 | 不在 `PortMask` 里的口报告未连接 |
| `HpdForceMask` 为 2、3、1，两口都接 | `0x1`、`0x0`、`0x2` |
| 强制位与真实断开叠加 | 强制同一个口不改结果；强制另一个口两者都清 |
| `HpdForceMask` 只有 bit1 以上的位 | 不起作用 |
| 掩码不变 | 不做比较交换，序号不变 |
| 掩码变化；序号到 `0xFFFFFFFF` | 序号加 1；回到 0 |
| 两个、三个查询并发看到同一个变化 | 序号只加一次，各自报同一个序号 |
| 上板步骤：两口都接、再查、开关 2、开关 3、删开关、端口 1 掉 HPD、唤醒 | 掩码与序号依次为 `0x3/1`、`0x3/1`、`0x1/2`、`0x0/3`、`0x3/4`、`0x1/5`、`0x3/6` |
| 开关 2 期间端口 1 真的断开 | 掩码 `0x1` 与序号都不变 |

结果：`DSP-MON-HPD conn state  16 passed, 0 failed`。

### DSP-HDMI-H20 scdc watch step

测的是守护一拍的纯函数 `RkgDispCalcScdcWatchStep`：扰码状态（关、开、未知、三档之外）乘是否在出图乘显示器关没关乘健康判定乘连续次数，期望全是钉字面量。线程里那一段的锁与日志顺序不在主机单测的范围内，靠板上判据核。

| 用例 | 期望 |
|---|---|
| 状态、出图、关显示器、健康判定的 80 格（连续次数从 0 起） | 逐格钉住动作（0 跳过、1 只读、2 重写）与新的连续次数 |
| 状态不是“开”、没在出图、显示器关着 | 一律跳过，且连续次数清零 |
| 状态“开”加在出图加没关显示器 | 只有这四格按健康判定处理：好则只读清零；配置位丢了或没在解扰码则重写加 1；通道没锁则只读加 1 |
| 健康判定表之外的取值 | 只读加 1：判不出就不动笔 |
| 未读（读之前那一次查询）与读不到三项读数 | 只读；前者次数不动，后者次数加 1 |
| 连续次数非 0（1、2、3、4、5、7、9、100） | 重写与只读两类各自加 1；门判不过的格清零 |
| 高码率点亮时应有的那一组读数（`0x20` 为 `0x03`、`0x21` 为 `0x01`、`0x40` 为 `0x0F`）与它的四种退化 | 先按 `RkgDispCalcScdcHealth` 判、再输入这一步：只读、重写、重写、只读、重写 |
| 七拍连续的一段（好、掉配置、又掉、读不到、通道没锁、好、读之前那一次查询） | 次数 0→1→2→3→4→0→0，动作逐拍钉住 |
| 这一步给出重写的每一格 | `RkgDispCalcLinkSteps` 的“可只重写显示器两位”那一格也受理；状态不是“开”的格两处都不动笔 |
| 守护的节拍 | `RKG_DISP_HPD_WATCH_TICKS` = 4，即 250 ms × 4 = 1 s |
| 连续次数的出参为空 | 动作不变 |

结果：`DSP-HDMI-H20 scdc watch step  125 passed, 0 failed`。

### DSP-HDMI-H20 scdc grace

测的是宽限期的起算与判定：`RkgDispCalcScdcGraceStart` 在扰码状态进入“开”或“开”下字符率变化时返回 1，其余返回 0；`RkgDispCalcScdcGraceActive` 在开关为 0、没起过窗口或到点时返回 0。宽限期内“未解扰”只读，配置位丢失不受影响。

结果：`DSP-HDMI-H20 scdc grace  10 passed, 0 failed`。

### DSP-HDMI-P0SW port0 scdc watch

测的是第一个口守护的放行判据 `RkgDispCalcPort0ScdcWatch`：`FirstPortModeset` 与 `Port0ScdcWatch` 的四种组合，只有两者都非 0 时放行；`FirstPortModeset` 为 0 时第一个口不读 EDID，扰码状态为“开”仍要仍然读显示器。

结果：`DSP-HDMI-P0SW port0 scdc watch  26 passed, 0 failed`。

### 信息帧重写的一拍

线程每一拍调 `RkgDispHdmiQpDrmTick`。判据是纯函数 `RkgDispHdmiQpDrmTickWant`（单测在 `test/hosttest_disp.c` 的 `DSP-HDR-HDR10`）：HDR 开着、向本口输出的源待写序号非 0 且与本口已写序号、最近一次尝试的序号都不同才重写；写失败时同一个序号不再每拍重试。序号 0 表示没有收到过元数据，开信息帧时已经发过缺省帧。持 `Disp->Lock` 与写控制器的那一段不在主机单测范围内，归开发板判据。

### DSP-HDMI-H20 hpd test switches

测的是 `RkgDispCalcHpdMasked`、`RkgDispCalcTestBitRising`、`RkgDispCalcEdidTestAccept` 三个纯函数。线程里读注册表、写显示器 SCDC 与替换缓存那几段要内核线程与注册表，不在主机单测范围内。

| 用例 | 期望 |
|---|---|
| 掩码后的电平：原始电平 0、1 乘掩码 `0`、`0x2`、`0x200`、`0x202`、`0xFFFFFFFF` 乘端口 0、1 共 20 格 | 端口 0 的十格全都等于原值，端口 1 只有掩码含 bit1 时返回 0 |
| 端口号不是 1 的另外四格（2 与 `0xFFFFFFFF`） | 与端口 0 同一条判据：原值不变 |
| 出参形状 | 每一格的返回值都还是 0 或 1 |
| 板上八次 `SOC_STATUS1` 原值 | 按 bit24 取端口 1、bit16 取端口 0 的电平；八次读数的 bit16 全是 1，五种掩码都改不动端口 0 |
| bit9 的上升沿：旧值与新值的四种组合 | 只有旧 0 新 1 返回 1 |
| 上升沿的补充组合 | `0x2 → 0x202` 返回 1、`0x202 → 0x2` 返回 0、只有 bit1 在变时返回 0、一次写满 `0xFFFFFFFF` 返回 1、一次清光返回 0、位宽传 0 一律返回 0 |
| bit9 那一笔到底写不写：状态、出图、显示器关没关、声明 SCDC、真实 HPD 共 64 格 | 只有一格写；判据取守护那一拍的 `RkgDispCalcScdcWatchStep` |
| 门判的每一格单独去掉 | 四种都是跳过 |
| `EdidTestPort1` 的受理：两份真实 EDID（Linkr 256 字节、Pixio 384 字节） | 都受理；Linkr 那份解析出的厂商字符串是 `RDX`、型号 `0x0404` |
| 四种坏输入：长度 0、255、257、全 0 的 128 字节 | 前三种按长度拒，全 0 那份按校验拒 |
| 类型不是 `REG_BINARY` 的那一份同样的字节 | 按类型拒 |
| 四个结论的英文名与表外的取值 | 都印得出 |

结果：`DSP-HDMI-H20 hpd test switches  74 passed, 0 failed`。

### DSP-MON-HPD port0 hotplug

测的是第一个口的五个纯函数与计数去抖。真实输入取两批插拔的 `SOC_STATUS1` 原值：`0x1dff2240`（两口都接）、`0x1de24240`（端口 0 先掉）、`0x00024240` 与 `0x00024250`（都掉）、`0x001f2240`（线拔着开机后插上 Linkr）。

| 用例 | 期望 |
|---|---|
| 线程采哪几个口：`GpuDisplay`、`PortMask`、`Port0Hotplug` 共 10 格 | 钉字面量；`Port0Hotplug` 为 0 时与改动前相同；`Hdmi1Port` 为 0、开关为 1 时只为端口 0 起线程 |
| 板上五个 `SOC_STATUS1` 原值按端口取电平 | 与日志的 `port 0 hpd` 与第二个口的 `connected` 一致；端口号越界返回 0 |
| 计数去抖两个方向都传 2，与第二个口的状态机逐拍对比（27 个采样） | 0 处不同，5 次翻转 |
| 计数去抖传 0 或 1 | 按 2 算 |
| 端口 0：1～7 个低采样再回高 | 不报告 |
| 端口 0：连续 8 个低采样；之后 1 个高；再 2 个高 | 第 8 个报告拔掉；1 个高不报告；第 2 个高报告接上 |
| 板上运行中拔掉两根线（每 250 ms 一拍：两口都接 4 拍、端口 0 先掉 14 拍、都掉 8 拍） | 端口 0 报告一次拔掉（第 11 拍）；端口 1 在第 19 拍报告 |
| 子设备 0 报什么：没在采、在采 | 没在采恒 1；在采取 `Tgt[0].Connected` |
| 线拔着开机（`0x00024240` 播种） | 不报告变化，子设备 0 从第一次查询起报告断开 |
| 之后插上 Linkr（`0x001f2240`） | 第 2 个采样报告接上 |
| 翻转之后做哪几步：拔掉三种、接上三种 | 拔掉只清缓存与模式表计数；接上另重读 EDID；`FirstPortModeset` 为 0 时不读；没有别的步骤 |
| `HdmiTestMask` bit0 的位与上升沿 | 与第二个口的四位不重叠；0→1 起、保持 1 不再起；`RkgDispCalcHpdMasked` 对端口 0 仍原样返回 |
| 照线程顺序执行一遍模拟拔掉 | 按低读 80 拍 = 20 000 ms；第 8 拍报告拔掉、第 82 拍报告接上；改开关到报告接上最多 21 500 ms |
| 模拟期间再来一次上升沿 | 从 80 拍重新数，不叠加 |

结果：`DSP-MON-HPD port0 hotplug  45 passed, 0 failed`。1000/1001 一档与 25 200 / 25 175 kHz 的核对随快照时的判定移到 `DSP-HDMI-P0SW port0 relock`。

### DSP-MON-HPD port 1 connect readiness

测的是第二个口接上时补做就绪准备的门判与清位两个纯函数，与设备启动共用。真实输入取同一次开机的两拍：开机时 Pixio 关着（`hpd 0 miss, hdmi1_free 0x000a2029 miss`）与之后打开 Pixio（`hpd 1 ok, hdmi1_free 0x000a2029 miss`）；另取重启设备收尾之后的 `hdmi1_free 0x000a2009 ok`。收尾的寄存器读写、读回与复检编排要内核 MMIO，主机单测不模拟，与 DSP-MON-MPWR 同一口径。

| 用例 | 期望 |
|---|---|
| 开机没接（`hdmi1_free 0x000a2029`，HPD 0，另一个缺项） | 门判 0：不做收尾、一笔不写 |
| 之后接上（同一 `dsp_if_en`，HPD 1，没有别的缺项） | 门判 1：接上路径补做与设备启动同一个收尾 |
| 清位 `0x000a2029` | `0x000a2009`：只清 hdmi1_en，第一个口字段与其它位不变 |
| 接上但另一个前提项仍缺 | 门判 0：不写、不点亮、报未接 |
| 收尾之后 `0x000a2009` | 门判 0，清位不改任何位：不重复收尾 |

结果：`DSP-MON-HPD port 1 connect readiness  5 passed, 0 failed`。

### DSP-MON-HPD port ready line

测的是结论行的组装 `RkgDispCalcReadyLine` 与步骤名 `RkgDispCalcReadyStepName`（`test/disp/test_ready.c`）。输入按开发板
实测两个口的提交行原值：第一个口接收端 `PX27U Wave`、首选 3840x2160 clk 594000 khz（4400x2250）；第二个口接收端
`Linkr 1080P60`、首选 1920x1080 clk 148500 khz（2200x1125）。用时、原因、断开与名字里的坏字节是设想值。

| 用例 | 期望 |
|---|---|
| 两个口的就绪行（开发板实测的两个提交模式，都是 60 Hz） | 逐字等于 `port 0: ready in 0 ms (receiver PX27U Wave, preferred 3840x2160@60, committed 3840x2160@60, scan ok)` 与第二个口的 `port 1: ready in 16 ms (receiver Linkr 1080P60, preferred 1920x1080@60, committed 1920x1080@60, scan ok)` |
| 换模式失败、硬件回到提交前的模式 | `port 1: not ready: apply the requested mode was not applied (back to the old mode) (…, committed 3840x2160@60, scan not ok)` |
| 没有 EDID、没有点亮、没接 | 接收端 `unknown`、首选与生效 `none`、扫描一栏 `not connected` |
| 名字里有控制字符 | 换成 `?`；15 个字符的名字整段保留 |
| 12 字节缓冲 | 截断为 11 个字符加 NUL，下一个字节不动；没有输入或容量 0 回 0 |
| 步骤名 | `none`、`connect`、`apply`、`bind`，表外是 `unknown` |

结果：`DSP-MON-HPD port ready line  10 passed, 0 failed`。驱动侧的留存与 0xE0E 出参另有 kshim 用例 `disp-port-states`
（`test/kshim/test_kmd_disp.c`）：在真建起来的显示上下文里写一行就绪与一行未就绪，核对两个口、七项合计与没有
显示上下文时只回块头。

### 口关着时插回

测的是读 EDID 的时钟判据，纯函数 `RkgDispCalcHdmiQpLinkClockOn`；用例在 `DSP-MON-MPWR power events` 一组。接上一律只读 EDID、不点亮，不经事件表。读 EDID 的寄存器序列（TX_ON、锁相、I2CM、撤回）要内核 MMIO，主机单测不模拟，由开发板判据核对。

| 用例 | 期望 |
|---|---|
| `cmu_status 0x0000024a`（开发板实测：PHY1 锁相、VP1 待机） | 链路时钟判据回 1，可以读 EDID |
| `cmu_status 0x0000026a`（PHY1 在复位中） | 链路时钟判据回 0，不读 |
| `cmu_status 0x00000255`（出图时） | 链路时钟判据回 1 |
| 三路全开的判据对 `0x0000024a` | 回 0：这一档只放行 I2CM，不放行控制器配置 |

口点着时的脉冲过滤由 `DSP-MON-HPD hpd pulse` 核对，用例与期望不变。

### DSP-MON-HPD port0 edid while off

测的是第一个口读 EDID 的计划纯函数 `RkgDispCalcPort0EdidReadPlan`（接上的处置与上电后的补读共用）与锁相前后的链路时钟判据。真实输入是开发板实测的那一拍：模拟拔掉到点、第一个口接上时 `Tgt[0].Connected` 翻 1 而 `PortPowerOff` 1（vp2 待机、phy0 三个复位在复位里、快照有效），直接读被拒在 `cmu_status 0x0000026a`；锁相之后是 `0x0000024a`。

| 用例 | 期望 |
|---|---|
| 开发板实测的接上那一拍（不亮 0、没有一次性准备 0、phy0 复位着 0、快照有效 1） | `PHY_LOCK`：先锁相再读 |
| 口在出图（亮 1、复位已放开 1、快照有效） | `DIRECT`：直接读 |
| 不亮加一次性准备做过；不亮加 phy0 已出复位 | 都 `REFUSE`：既不亮也不关，锁相会打断做到一半的序列 |
| 不亮、复位着、快照无效 | `REFUSE`：写回按快照时钟重走不了 phy0 |
| 亮但另三格都不满足 | 仍 `DIRECT`：亮判定在前 |
| 三格拒绝输入同时成立 | `REFUSE` |
| `RkgDispCalcHdmiQpLinkClockOn(0x0000026a)`（锁相前，开发板实测） | 0：不读 |
| `RkgDispCalcHdmiQpLinkClockOn(0x0000024a)`（锁相后，开发板实测） | 1：可以读（`DSP-MON-MPWR` 也核过这两个值） |

固件点亮着的一档（计划函数多一项输入"固件点亮"与原因出参；上面 6 条的固件点亮一项取 0，结果不变）。真实输入：开机快照时钟 148 500 kHz、固件点亮的第一个口 `CMU_STATUS` `0x00000255`、关停之后接上那一拍 `0x0000026a`、锁相后 `0x0000024a`（都是开发板实测）。

| 用例 | 期望 |
|---|---|
| 不亮 0、准备 0、复位着 0、快照有效 1、固件点亮 1（开机后、换模式之前） | `DIRECT`，原因 `FW_LIT` |
| 同上而固件点亮 0（口被电源关停过） | `PHY_LOCK`，原因 `OFF`（现有行为不变） |
| 亮 1、固件点亮 0；亮 1、固件点亮 1 | `DIRECT`，原因 `VP_LIT`：本层点亮先判 |
| 既不亮也不关；快照无效 | `REFUSE`，原因 `MIDWAY`、`NO_SNAP` |
| 原因的说明串与越界值 | 固件点亮有自己的英文说明；越界回 `unknown` |
| 记录：快照有效、148 500 kHz、`Port0PhyTouched` 0、`PortPowerOff` 0 | 1 |
| 记录：关停过（写过 1、关停 1）；只关停 1；只写过 1；快照时钟 0；快照无效 | 都 0 |
| 记录：640×480 开机、取快照时认下的 25 175 kHz | 1 |
| 记录 1 加 `0x00000255`；记录 1 加 `0x0000024a` | 固件点亮 1 |
| 记录 1 加 `0x0000026a`；记录 1 但没读到；记录 0 加 `0x00000255` | 固件点亮 0 |
| 整条链：开机后接上（148 500 kHz、写过 0、关停 0、`0x00000255`） | `DIRECT` |
| 整条链：关停之后接上（写过 1、关停 1、没读） | `PHY_LOCK` |

读 EDID 的寄存器序列（读 `CMU_STATUS`、锁相、I2CM、收尾复位）与上电后的补读要内核 MMIO，主机单测不模拟，由开发板判据核对。

结果：`DSP-MON-HPD port0 edid while off  29 passed, 0 failed`。

### DSP-MON-HPD port0 vp halt

测的是第一个口的 VP2 出不出帧（`RkgDispCalcPort0VpHalt`）与关窗口的做法（`RkgDispCalcPort0CloseWait`）的组合，换模式第 1 步与关显示器的关图层、VP 两步都按它决定等不等。真实输入：开发板实测接上 Linkr 那一拍的两行 `port 0 desktop window 6 close: cfg_done after closing the desktop window did not self clear` 与 `port 0 standby NOT confirmed`（窗口 6 是 CLUSTER2）；VP2 `DSP_CTRL` 的出图值 `0x0000000f`、`0x0001000f` 与待机值 `0x8001000f`（开发板实测）。

| 用例 | 期望 |
|---|---|
| 窗口 6 的关窗口笔数 | `RKG_DISP_WIN_CLUSTER2` = 6，2 笔 |
| 接上那一拍：`0x0000000f` 两边、PHY0 写过 1、复位放开 0 | `NO_CLOCK`；窗口开着 `NOWAIT`，已关 `SKIP` |
| `0x0001000f` 两边、写过 1、放开 0 | `NO_CLOCK` |
| 刚接上、待机 `0x8001000f` 两边、写过 1、放开 0，窗口 6 开着 | `STANDBY`，`NOWAIT`：不等提交位 |
| 待机加任意 PHY0 记录 | `STANDBY`：待机先判 |
| 固件点亮（写过 0、放开 0）、`0x0000000f` | `RUN`，窗口开着 `WAIT`：仍关窗口并等提交位 |
| 本驱动点亮（写过 1、放开 1）、`0x0001000f` | `RUN`，`WAIT` |
| 写过 0、放开 1 | `RUN` |
| 三个结论的说明串与越界值 | 各自的英文说明；越界回 `unknown` |

关窗口与进待机的寄存器序列要内核 MMIO，主机单测不模拟，由开发板判据核对。

结果：`DSP-MON-HPD port0 vp halt  12 passed, 0 failed`。

### port0 edid no sink

测的是第一个口读 EDID 之前看热插拔的纯函数 `RkgDispCalcPort0EdidPlanHpd`、`no sink` 那一行只写第一次的 `RkgDispCalcPort0NoSinkLog` 与计划的日志名 `RkgDispCalcPort0EdidPlanName`。真实输入：只接第二个口、第一个口空着时重启 GPU 设备，停机补读那一拍（`FirstPortModeset` 1、快照有效、EDID 缓存空；VP2 待机、PHY0 在复位中），同一轮 `SOC_STATUS1` 为 `0x1d200240`、`0x1d200270`（开发板实测，bit16 为 0）；第一个口接着显示器时 `0x1d3fe270`（开发板实测，bit16 为 1）。

| 用例 | 期望 |
|---|---|
| 停机那一拍：`RkgDispCalcRestoreStopReadEdid(1, 1, 0)`，计划 | 补读；`PHY_LOCK`，原因 `OFF` |
| `PHY_LOCK` 加 `0x1d200270`；`DIRECT` 加 `0x1d200240` | `NO_SINK`，原因 `HPD_LOW`：不读、PHY0 一笔不写 |
| `no sink` 之后再判停机补读 | 仍为 1：缓存仍无效，与读失败之后的输入相同 |
| 计数 1；计数 2、3、`0xFFFFFFFF`；计数 0 | 写一行；不写；不写 |
| 计划函数的 32 种输入，各加 `0x1d3fe270`（热插拔为高）与"读不到热插拔" | 计划与原因都与不做这一判时逐项相同（读成功与读失败的处置随之不变） |
| `REFUSE` 加热插拔为低；表外的计划值 | 原样返回，原因不变 |
| 计划名与原因名 | 四档依次是 `direct`、`phy lock`、`refused`、`no sink`；越界回 `unknown` |

热插拔的读取（只读映射 `SYS_GRF` 一页）与 DDC、PHY0 要内核 MMIO，主机单测不模拟，由开发板判据核对。

结果：`port0 edid no sink  16 passed, 0 failed`。

### 第一个口空着时写回不判"换过"（DSP-HDMI-P0SW port0 write back 一节）

测的是写回前"换过没有"的纯函数 `RkgDispCalcPort0EdidChanged` 与写回判定 `RkgDispCalcPort0WriteBack`。真实输入：只接第二个口、第一个口空着时停止设备，写回那一行的取值为参考指纹 0（0 字节）、现在的指纹 0（0 字节）、has edid 0、链路上限 340 000 kHz、scdc declared 0、写回用的时钟 148 500 kHz（开发板实测）；有 EDID 的一边用板上 Linkr 与 Pixio 两份真实 EDID 的指纹。

| 用例 | 期望 |
|---|---|
| 参考 0、现在 0（开发板实测） | 不算换过，原因名 `there was no edid at the snapshot and there is none now` |
| 参考 0、现在 Linkr | 换过，`there was no edid at the snapshot` |
| 参考 Pixio、现在 0 | 换过，`there is no edid now` |
| 参考 Pixio、现在 Linkr | 换过，`the edid is different` |
| 参考 Linkr、现在 Linkr | 不算换过，`the edids are the same` |
| 写回判定，开发板实测那一组，三处入口 | 不算换过；整组写回快照的时序、不扰码、不访问显示器的 SCDC |
| 同一组时钟与能力，参考 0、现在 Linkr | 仍算换过；两档的写回序列逐笔相同（"换过没有"只影响日志） |
| 原因名出参为 NULL | 结论照回 |

同一节另有五种情形（没换过、换成不声明 SCDC 的显示器、换成能力足够的显示器、取快照时没有 EDID、时钟收得下但没声明 SCDC），各按三处入口核结论与写回序列，说明见[第一个口的模式切换 › testing.md](../../hdmi/port0-mode-switch/testing.md) 的 `DSP-HDMI-P0SW port0 write back` 一行。

### scdc relink tdr gate

测的是整卡复位期间链路重建延后的纯函数 `RkgDispCalcScdcRelinkGate`（`test/disp/test_link.c` 的 `TestScdcRelinkTdrGate`）。这一项只做代码审查与主机单测，开发板上不做插拔：复现要在整卡复位的那几百毫秒到几秒里让第二台显示器停在“不解扰”，只能靠拔插或换显示器。锁的次序（复位一段取锁在清队列之前、放锁在关窗之后与放显示组件的引用之前，重启一段在放锁之前清标记）由 `test/hosttest_hwfq.c` 的“tdr display order”一节按 `driver/ddi_tdr.c` 的源文本核对。

| 用例 | 期望 |
|---|---|
| 标记置着 + 判据要重建（重写 0、重建 1，这一拍之前重写 5） | 延后；重写回到 5、重建回到 0 |
| 标记清着 + 判据要重建 | 重建；计数照判据留下的不动 |
| 标记置着 + 判据不重建 | 不重建；计数不动 |
| 标记清着 + 判据不重建 | 不重建；计数不动 |
| 标记 `0xFFFFFFFF`、判据结论 7 | 非 0 的标记一律延后，非 0 的结论一律按要重建 |
| 计数指针为空（重建入口持锁复核那一次） | 只判不改：标记置着延后，清着重建 |
| 重建次数已是 0 时延后 | 不下溢 |
| 开发板实测的读数序列（出问题那一次开机，Pixio 4K60 一直 `0x20` `0x03`、`0x21` `0x00`、`0x40` `0x4f`）：第 0～6 拍不置标记 | 五次重写，不重建 |
| 同一序列第 7～9 拍置标记（本来第 7 拍重建） | 三拍都延后，重写 5、重建 0、重建总数 0 |
| 第 10 拍标记清掉 | 重建（第 1 次），重写清零 |
| 600 拍、第 7～29 拍置标记 | 重建总数仍为 3，第一次在第 30 拍或之后 |

结果：`scdc relink tdr gate  11 passed, 0 failed`。

### port 1 queued disconnect

测的是第二个口换模式全部失败之后登记的断开怎样处置的纯函数 `RkgDispCalcPort1DiscAct`（`test/disp/test_path.c` 的 `TestPort1QueuedDisc`），用例与期望见[模式设置的测试](../../topology/mode-set/testing.md)的“提交失败之后的恢复”一组。线程里取值、清登记的比较交换与锁外上报不在主机单测范围内，归代码审查与开发板判据。

结果：`[port 1 queued disconnect after every mode change try failed]` 下 5 行全部 `ok`。

## 开发板测试

判据（第二个口关着时插回；扩展模式，Pixio 是主显示器、桌面 1920×1080 放大到 3840×2160；软件模拟，不插拔线缆）：

1. 设 `HdmiTestMask` = `0x2`，约 25 s 后删除。判：拔下一段有 `port 1 edid cache cleared`、`PortPowerOff 1` 与 `set timings: power: target 1 update 3 active 0: the path is removed …`。
2. 删除后判：先有 `disp.mode: port 1 edid while off: tx_on set, phy1 pll locked at 1485000 khz, cmu_status 0x0000024a …`，再有 `disp.ddc: read: 384 byte(s) into target 1 cache, edid valid` 与 `port 1 edid while off: edid read ok …`，之后才是 `port 1 connected while the port is off (PortPowerOff 1): edid 384 byte(s) read before the report …`。
3. 判：`QueryDeviceDescriptor uid 1 offset 0 … -> 0x00000000`；`monitor modes: target 1 added 10 of 10`；`enum: path 0->1 … tgt added 10 mode(s) first 3840x2160 … scaling support 0x0f`；没有 `rejects: path scaling fit`。
4. 运行 `display-topo.ps1 -Mode query`。判：目标 1 是 `monitor="PX27U Wave"`（`PXO2700`），不是 `Default_Monitor`；排列与第 1 步之前相同，`targetMode=3840x2160`。
5. 看一眼 Pixio：任务栏在 Pixio 上。


判据（第二个口已点亮时的插拔）：

1. 第二个口已点亮时拔掉第二台：不少于 2 s 后日志出现 `disp.hpd: hdmi1 status change: … -> connected 0`（第二个口的低电平要超过 `RKG_DISP_HPD_PULSE_MS` = 2000 ms 才按拔掉处置，第一个口要 8 次采样即 2 s，见 [platform.md](platform.md) 的"开发板实测"），随后各有一行 `disp.mode: port 1 off: …`、`disp.hpd: port 1 edid cache cleared (…)` 与 `disp.hpd: child 1 reported disconnected (port 1 output off)`；系统里第二台消失。
2. 插回：出现 `-> connected 1`，随后一行 `port 1 connect: edid <N> byte(s) read (port lit/off), connection recorded; the os commit lights the port`（口关着时先有 `disp.mode: port 1 edid while off: … edid read ok`），点亮由系统随后的提交做；系统里第二台重新出现，Commit 应用 EDID 首选模式，并出现 `port 1 bind …: esmart0 bound to vp1 …`。换上的那台 EDID 与原来不同时，不看 `target 1 mode list:` 那一行：它只在第一次建表时写。按同一行的 `edid <N> byte(s)` 判，`<N>` 是新那台的 EDID 字节数。
3. 开机时先不接线：日志有 `port 1 connect deferred` 与 `poll thread started … initial hpd 0`；接上后按第 2 条点亮。
4. 停设备：日志先出现 `poll thread stopped (…)`，之后才有第一个口的交还行。

判据（开机时第二个口没接，之后接上）：

1. 关掉第二个口的显示器，重启开发板；开机日志有 `port 1 preflight:`（`hpd 0 miss`，固件留着接口位时另有 `hdmi1_free … miss`）与 `port 1 connect deferred`。
2. 开机后打开那台显示器：5 s 内日志依次出现 `hdmi1 status change … -> connected 1`、`port 1 start preflight: hdmi1 is still enabled (…)`、`port 1 off: …`、`port 1 start preflight: hdmi1 enable clear succeeded (…)`、`port 1 start preflight recheck: … ready`、`port 1 connect: edid <N> byte(s) read (port off), connection recorded; the os commit lights the port`；系统提交后 Pixio 显示桌面，系统里出现第二台。整段没有 `port 1 connect skipped`。
3. 就绪准备失败时（例如另一个前提项仍缺）：日志有 `port 1 connect skipped: preflight did not report ready`，同一行后面写出这一路做过的写入（`no cleanup and no write`，或 `the device-stop cleanup ran` 与 `hdmi1_en` 清位的状态）；紧随一行 `port 1 readiness: missing <项名…> from the read-only check`（收尾过时是 `after the cleanup and recheck`），各项取值在前面的 `port 1 preflight` 行；子设备 1 报未接，Pixio 无信号。
4. 开机时两台都接着：启动入口按原路径点亮，两个口与改动前相同；接上入口的核对直接通过，不收尾。

判据（第二个口 SCDC 的每秒守护，不插拔线缆）：

1. 高码率稳定出图时守护读成功不写行：连续 60 s 的日志里 `disp.hpd: scdc watch` 零行。
2. 显示器用面板键关掉再开、HPD 没掉：约 2 s 内出现一行 `scdc watch port 1: tmds config bits lost (scdc 0x20 0x00, …) -> rewrite the sink tmds config`，随后 2 s 内一行 `healthy again after 1 beat(s) (…, rewrites 1)`；画面自己回来。同一段里再掉一次时不重复写第一行。
3. Windows 关显示器、或第二个口没在出图：整段不出现 `scdc watch` 的行，驱动也不读、不写显示器的 SCDC。
4. 通道没锁（`0x40` 不齐）：写一行 `… clock or lanes not locked (…) -> read only`，不重写。
5. DDC 读不通：一行 `cannot read the sink scdc (0x20, 0x21, 0x40; …): offset 0x.. count 0x1 failed: <原因>, …`；重写失败则是一行 `rewrite failed (<原因>): offset 0x20 value 0x..: <DDC 的原因>, …`。两行都在点亮后的宽限期内写 `W`；宽限期外的第一次约 1 s 后才写出，这期间 HPD 变低过（拔线）写 `I`，否则写 `E`。

判据（0xE03 的连接态，不插拔）：

1. 两个口都接：`gpudiag disp` 的 `connected` 行报 `port0 port1`，记下序号。
2. 设 `HpdForceMask` = 2：报只有 `port0`，序号加 1；系统里仍是两台显示器。
3. 改成 3：报 `none`，序号再加 1。
4. 删掉开关：报 `port0 port1`，序号再加 1。每次改开关，日志各有一行 `HpdForceMask 0x… -> 0x…`。

判据（两个测试开关，不插拔线缆、不按面板键）：

注册表路径是 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters`。每次改开关都到日志里认一行 `HdmiTestMask 0x<旧> -> 0x<新>` 或 `EdidTestPort1 replaced …`，没看到这一行就是值没写进去或类型不对。

1. 模拟显示器重新上电（HPD 不掉）：高码率稳定出图时设 `HdmiTestMask` = `0x200`，等 5 s，再设回 0。判：一行取值变化，紧接着一行 `cleared the sink scdc once …`；同一拍之后的守护行 `tmds config bits lost … -> rewrite`，再 2 s 内 `healthy again after 1 beat(s)`。设回 0 时只有取值那一行。
2. 模拟插拔：设 `HdmiTestMask` = `0x2`，等 10 s，再设回 0，等 15 s。判：约 3.5 s 内出现 `-> connected 0`（目标 1 出图时低电平先压 2 s 再按拔出处理），随后 `port 1 off`、`port 1 edid cache cleared`、`child 1 reported disconnected`；设回 0 后采用接上那一路。整个过程中第一个口都是桌面。
3. 模拟开机时没接：先设 `HdmiTestMask` = `0x2`，再重启 GPU 设备，等设备启动后设回 0。判：启动日志先有 `HdmiTestMask 0x0 -> 0x2 (registry)`，接着 `port 1 preflight: … hpd 0 miss …`、`port 1 connect deferred: preflight not ready (hpd low or a clock gate closed)`，再起线程那一行是 `poll thread started (… initial hpd 0 …)`。
4. 模拟换一台 EDID 不同的显示器：把要换的那份字节写成 `EdidTestPort1`（`REG_BINARY`），再按第 2 条模拟一次插拔。判：替换生效一行写清字节数与厂商、型号；目标 1 的模式表、链路上限与“有没有声明 SCDC”都按替换后的字节计算；第一个口的缓存不变。坏值按没设处理。

判据（第一个口的插拔；前提：复制模式开机，Linkr 接第一个口、Pixio 接第二个口。本板第一个口的 +5V 按永久损坏处理，这组不运行（已知限制），见 [troubleshooting.md](troubleshooting.md#Linkr%20接第一个口时热插拔一直为低)）：

1. 缺省开关开机：日志有 `Port0Hotplug 1 (default)` 与 `poll thread started (… port 0 bit16 initial hpd 1 …)`；`disp.child: status: uid 0 connection = connected 1 (debounced hpd)`。
2. 软件模拟拔掉（`HdmiTestMask` 0 → 1）：约 2 s 后 `hdmi0 status change: … -> connected 0 (child 0, hpd read as low by HdmiTestMask bit0)`、`port 0 disconnected: …`、`child 0 reported disconnected (port 0 output kept, the os moves the desktop to the other displays; source: hotplug, context: hpd thread, connected 0)`；Windows 的在场显示器少了 Linkr。约 20 s 后 `-> connected 1 (child 0)`、`port 0 connected: edid re-read (<direct/phy lock>) status 0x00000000, 256 byte(s) …`、`child 0 reported connected …`；第一个口按 Linkr 的 EDID 回到 1080p。之后将开关写回 0。两个方向的 `port 0 disconnected/connected: …` 之后各有一行 `disp.audio: port 0 disconnected|connected: audio packet record cleared …`；拔掉时 `disp.audio: port 0 status sent: flags 0x0 (connected 0, …)`。第一个口接支持音频的显示器（Pixio）时，第一个口的音频端点在拔掉期间是未连接，接回后系统的那一次提交之后有 `disp.audio: port 0 config: writing 14 audio registers …`，判据见 [HDMI 音频 › 音频包与时钟再生 › testing.md](../../audio/packets/testing.md) 的开发板验证第 10 条。第一个口上电两次失败后的延迟断开上报单测见 [显示器电源 › testing.md](../monitor-power/testing.md) 的 `port 0 power-on fail disconnect` 一节。
3. `Port0Hotplug` = 0：日志有 `Port0Hotplug 0 (registry)`、`poll thread started (… port 0 bit16 initial hpd -1 …)` 与 `uid 0 connection = connected (always)`；行为与改动前相同。
4. 真插拔：拔掉两根线后约 2 s 内有 `hdmi0 status change: … -> connected 0`，Windows 只剩虚拟显示器。线拔着重启：启动日志有 `port 0 disconnected: …` 与 `uid 0 connection = connected 0`。插回 Linkr：`-> connected 1`、`port 0 connect: snapshot clock is 0 …`、`snapshot clock check ok: 25175 khz …`、`snapshot clock set to 25175 khz`、`port 0 connected: edid re-read …`，系统提交 1080p60 后第一个口出一行 `disp.mode: port 0 layer: … waiting for a buffer of at least 8294400 bytes`，第一张 1080p 缓冲送来时一行 `disp.flip: … port 0 layer opened at pa …`。

判据（第一个口关着时接上，模拟拔掉跨过一次显示器关停；前提：复制模式或扩展模式开机、第一个口接着显示器）：

1. 缺省开关开机，让第一个口走一次关停（显示器电源关掉第一个口，或按显示器电源测试的步骤 `-Off`）。日志有 `disp.power: port 0 off done: all steps done (PortPowerOff 1, failures 0)`。
2. 设 `HdmiTestMask` = 1，约 25 s 后删除（模拟拔掉约 20 s）。接上时判：日志有 `port 0 edid while off: prep verified, phy0 pll locked at <码率> khz, cmu_status 0x0000024a …`（开发板实测的锁相后值）与随后一行 `port 0 edid while off: edid read ok (status 0x00000000, edid 256 byte(s), valid 1); phy0 back in reset …`；汇总行是 `port 0 connected: edid re-read (phy lock) status 0x00000000, …`。没有 `edid read … refused` 与 `no EDID cached yet -> generic monitor`；目标 0 的模式表按 EDID 重建（`target 0 mode list: 11 mode(s) …` 一类，按这台显示器的模式数）。
3. 之后系统提交、第一个口重新上电时判：有 `disp.power: port 0 on done`；上电那一刻缓存已有效，没有 `port 0 on: edid read after power on:` 一行（它只在缓存还空着时出现）。Linkr 截图是桌面；`display-mode.ps1 -Width 1280 -Height 720 -Native` 再换回正常（写回与换模式按重走的 PHY0）。
4. 对照（锁相失败或时钟没开时）：汇总行写 `port 0 connected: edid re-read (phy lock: <原因>) status …, 0 byte(s) cached …`，同一拍有 `port 0 edid while off: phy0 pll locked … but cmu_status 0x… has the linkqp clock off …` 一行 `W`；不出现 `generic monitor` 之外的崩溃与蓝屏。
5. 上电之后的补读：让第一个口在缓存空着的状态下上电（例如接上那一步被拒之后系统提交点亮）。判：上电成功之后有一行 `disp.power: port 0 on: edid read after power on: status 0x00000000, 256 byte(s) cached (valid 1) …`，且没有因它引发的断开与再一次关停。

判据（接上之后的提交在 VP2 不出帧时不等；前提：两根线都拔着开机，第一个口由固件点亮）：

1. 接上 Linkr。判：取快照那一行已经认了 25 175 kHz（`snapshot clock check ok: 25175 khz … (candidate 1000/1001)`），读 EDID 按固件点亮直接读，有 `port 0 edid read while lit (lit by the firmware, link clock on, cmu_status 0x… read 1): edid read ok …` 与 `port 0 connected: edid re-read (direct) …`，没有锁相与 `phy0 back in reset` 的行；提交里没有 `cfg_done after closing the desktop window did not self clear` 与 `standby NOT confirmed`；随后 `port 0 commit: 1920x1080 … applied`，Linkr 截图是桌面。若有 `records say lit by the firmware … has the linkqp clock off` 一行（没接显示器时固件点亮的口链路时钟关着），读 EDID 按原判定走 `phy lock`，这时判：提交有一行 `I disp.mode: port 0 commit: phy0 is held in reset by the driver, vp2 has no pixel clock (phy0 touched 1, resets released 0, dsp_ctrl 0x…): desktop window 6 …; no cfg_done wait and no standby hold wait (skip #1 …)`，同样没有上面两行。
2. `HdmiTestMask` 模拟拔掉再接上第一个口（设 1，约 25 s 后删除）：整段同样没有这两行。

判据（第一个口由固件点亮时接上，直接读 EDID；前提：缺省开关开机，第一个口接着 Linkr。本板第一个口的 +5V 按永久损坏处理，这组不运行（已知限制），见 [troubleshooting.md](troubleshooting.md#Linkr%20接第一个口时热插拔一直为低)）：

1. 重启开发板，开机后不换模式（第一个口由固件点亮），设 `HdmiTestMask` = 1，约 25 s 后删除。接上时判：有 `port 0 edid read while lit (lit by the firmware, link clock on, cmu_status 0x… read 1): edid read ok (status 0x00000000, edid 256 byte(s), valid 1)` 与 `port 0 connected: edid re-read (direct) status 0x00000000 …; no register written`；没有 `port 0 edid while off` 的锁相与 `phy0 back in reset` 行，没有 `did not self clear`、`standby NOT confirmed`；Linkr 截图是桌面，不黑屏。
2. 模拟拔掉期间系统把第一个口关停（日志有 `PortPowerOff 1`）时，第 1 条的前提不成立：插拔第一个口的线一次（Linkr），判据同第 1 条。
3. 显示器电源关停再接上（`monitor-power.ps1` 关、开一次）：仍走锁相读，日志与"第一个口关着时接上"一组的第 2 条相同（`port 0 edid while off: prep verified, phy0 pll locked …`、汇总行 `(phy lock)`）。
4. 固件点亮而读失败时（对照，不必人为触发）：一行 `W port 0 edid read while lit by the firmware failed: port 0 edid offset 0x00 status 0x…, cmu_status 0x… before the read, 0x… after …; no phy lock fallback …`，之后没有锁相的行。

判据（只用第一个口时的 HPD 脉冲；Pixio 保持通电，全程不插拔线缆）：

1. 运行 `display-topo.ps1 -Mode single -Target 0`，在后台等 5 分钟。第 1、3、5 分钟各运行一次 `gpudiag link`：`port1` 行是 `pixel_khz 0`、`mode 0x0`、`vp_total 0x0`、`vp_active 0x0`、`scrambler off`；`lit` 仍是 `on`，这一格只看 `PortMask` 与 `PortPowerOff`，不表示有输出。同一时刻 `gpudiag rphys` 读 VP1 的 `DSP_CTRL`（`0xFDD90D00`）为 `0x8000000F`（bit31 standby = 1，`OUT_MODE` = 0xF）。
2. 同一段内核日志里没有 `hdmi1 status change` 行；有脉冲时是一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`，`<N>` 约 750～1 000 ms（从原始电平算，含一个轮询周期的量化），随后一行 EDID 重读比对的结论。
3. 设 `HdmiTestMask` = 2，约 10 s 后删除（模拟一次真正的拔插）。判：约 2.5 s 内 `-> connected 0`、`port 1 edid cache cleared`、`child 1 reported disconnected`；删除后 `-> connected 1`、`port 1 edid while off: … edid read ok`、`port 1 connect: edid <字节数> byte(s) read (port off), connection recorded; the os commit lights the port`，没有 `port 1 lit at 1080p60`。之后第二个口不出信号，直到系统提交把目标 1 加进拓扑。30 s 后 `gpudiag link` 的 `port1` 仍是第 1 条的读数。
4. 运行 `display-topo.ps1 -Mode restore -File C:\rock5t\tmp\topo-base.json`。判：`VERIFY early ok (1500 ms after APPLY)` 之后 `VERIFY ok: active paths match the file 6000 ms after APPLY`，末行 `RESULT … verify=ok`；提交把目标 1 加进拓扑、点亮第二个口约 1.6 s 后 Pixio 的那次拉低只写一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`（`<N>` 约 600～900 ms），之后没有 `hdmi1 status change … -> connected 0`、`child 1 reported disconnected` 与 `commit: source 0 -> target 1 is not connected, rejected`；APPLY 之后 10 s 运行 `gpudiag link`，`port1` 行 `pixel_khz 594000`、`scrambler on`，桌面已绑定；纯色判读通过。SCDC 守护若写了 `tmds config bits lost … -> rewrite`，2 s 内应有 `healthy again`。

判据（开机时第二个口点亮之后的 HPD 拉低；扩展模式，两台显示器都通电，全程不插拔线缆）：

1. 安装驱动包后重启两次。每次开机后运行 `display-topo.ps1 -Mode query`。判：两个目标都活动，`dbTopology=EXTEND`。
2. 每次开机的内核日志里，第二个口按 3840×2160 点亮约 1.3 s 后 Pixio 的那次拉低只写一行 `port 1 hpd pulse <N> ms ignored (at most 2000 ms) …`，随后一行 EDID 重读比对的结论；开机的这一段没有 `hdmi1 status change … -> connected 0`、`child 1 reported disconnected` 与 `port 1 hpd high again after` 行。

判据（第一个口空着时读 EDID 不读；只接第二个口，全程不插拔线缆）：

1. 重启 GPU 设备一次，取这一段内核日志。判：
   - `E` 行为 0；没有 `E disp.ddc: edid read: port 0 offset 0x00 blocks 0x4 failed: hpd is low, the sink is not connected`；没有 `port 0 edid while off:` 的行（不为读 EDID 锁相 PHY0）。
   - 有且只有一行 `I disp.mode: port 0 edid read: no sink on port 0 (soc_status1 0x<原值>, hpd bit16 0), the edid is not read; plan phy lock skipped, no register written, handled as no edid (first time; later ones are only counted)`（原值开发板实测为 `0x1d200240` 或 `0x1d200270`）。
   - 停机补读一行：`I disp.mode: port 0 restore (stop): edid cache was empty, re-read before write back (no sink): status 0xc000009d, edid 0 byte(s) valid 0, reason: no sink on port 0 (hpd is low)`。
   - 没有 `port 0 restore (stop): the display on port 0 changed` 的行。
   - 写回不重走 PHY0（`no sink` 不置 `Port0PhyTouched`，开机快照之后没有任何一步写过 PHY0）：有 `I disp.mode: port 0 restore (stop): phy0 untouched since the snapshot, not re-initialized`；没有 `port 0 restore (stop): phy0 relock clock` 行与 `disp.phy: port 0 relock (stop)` 行；值行以 `I disp.mode: port 0 restore (stop): phy0 relock 148500 khz skipped (untouched since the snapshot), if 2: ` 开头。
   - 计数行：`I disp.mode: port 0 restore (stop): 64 written, 64 already equal, 11 skipped, 2 commit(s), 12 phy0 item(s) not written one by one (phy0 not re-initialized), 0 no-clock refusal(s)`。前四个计数是这一拓扑写回的开发板实测：VP2 待机、hdmi0 控制器的链路时钟关着，hdmi0 块 11 项跳过，同一段有一行 `W disp.mode: port 0 restore (stop): hdmi0 block skipped: cmu_status 0x<值> has clock off bits 0x<位> (0 = on); no offset above 0x0b0 is written`。
   - 末行：`W disp.mode: port 0 restore (stop) incomplete: cfg_done NOT self cleared (port may be in standby) after <N> poll(s) <M> ms, cmu_status 0x<值>, phy0 relock skipped (untouched since the snapshot)`。第一个口空着、VP2 待机时 CFG_DONE 不自清，这一行 `W` 属这一拓扑的预期。
2. 对照（第一个口接着显示器、开机后不换模式）：重启 GPU 设备。判：没有 `no sink` 行，没有 `edid cache was empty, re-read before write back` 行（EDID 缓存有效，不补读），没有 `the display on port 0 changed` 行；写回第一行是 `I disp.mode: port 0 restore (stop): phy0 untouched since the snapshot, not re-initialized`，计数行与末行见[第一个口的模式切换 › testing.md](../../hdmi/port0-mode-switch/testing.md) 开发板验证第 6 条"不改模式时"一段。

### 排障：按保存的拓扑恢复两路之后目标 1 掉出拓扑

| 项 | 内容 |
|---|---|
| 现象 | `display-topo.ps1 -Mode restore` 的 `VALIDATE` 与 `APPLY` 都回 0，核对时只剩一条活动路径（`source=0 target=0`），`VERIFY mismatch: target 1 is not active`；数据库仍记 `dbTopology=EXTEND paths=2`。 |
| 原因 | 系统提交了两路，驱动点亮第二个口、绑定了桌面。第二个口此前关着，Pixio 从无信号收到信号约 1.6 s 后自己把 HPD 拉低 642 ms（开发板实测）。出图时的拉低按拔插处置时，驱动报告目标 1 断开；系统先按两路重试提交（驱动以"目标 1 未连接"拒绝），再提交只含目标 0 的拓扑；回到高、驱动报告接上之后，系统没有把目标 1 加回，10 s 后驱动关了第二个口。 |
| 检查 | 恢复那一刻的内核日志：`commit: … 2 path(s), recorded 2` 之后约 1.5 s 有没有 `hdmi1 status change … -> connected 0` 与 `child 1 reported disconnected`，随后有没有 `commit: source 0 -> target 1 is not connected, rejected` 与只含目标 0 的提交；有没有 `port 1 hpd pulse <N> ms ignored: target 1 is in the topology and port 1 is lit`。 |
| 处理 | 目标 1 在拓扑里且第二个口点着时，不超过 2 000 ms 的拉低按显示器自己的脉冲忽略，不报告断开，见[设计的"出图时的 HPD 脉冲"](design.md#第二个口的%20HPD%20脉冲)。`display-topo.ps1` 在 APPLY 后 1.5 s 与 6 s 各核对一次，晚到的掉线也判 `verify=mismatch`。 |

## 开发板判据

开机时第二个口的接上与读 EDID 在热插拔线程里做，不在 `StartDevice` 里：

- `StartDevice` 读到 HPD 已高、前提核对通过时只把 `Tgt[1].Connected` 记成 1（子设备状态查询立刻报已连接），锁相与读 EDID（开发板实测约 155 ms，普查 2.1 节）交给热插拔线程的第一拍（`dispout_hpd.c` 的 `RkgDispHpdPort1BootConnect`），读完经连接变化队列报一次连接态。
- 系统的描述符查询在 EDID 读完之前到来时，`RkgDispQueryDeviceDescriptor` 等这一次读完，上限 2 200 ms（DDC 事务自身 2 s 的截止加锁相与链路时钟的等待，出处写在 `driver/dispout.h` 的 `RKG_DISP_PORT1_EDID_WAIT_MS`）。等不到时回"没有描述符"，读完那次上报之后系统会再查一次。
- HPD 在开机时是低（第二个口没接）时既不等也不读：子设备报断开，描述符立刻回"没有"。
- 判定看两行：`port 1 start: hpd high, connection recorded … before the edid is read`（或低电平时的 `port 1 start: hpd low …`）、`port 1 boot connect: edid read ok … child 1 reported 1`；描述符等待只在真等过时写 `descriptor: uid 1 …: waited <N> ms for the boot edid read`。
- 主机上的三个用例在 `test/kshim` 的 `test_kmd_disp`：`disp-port1-edid-background`（先报已连接、读完才有描述符、两行的先后）、`disp-port1-edid-read-failed`（读失败回"没有描述符"、读期间拔线报断开）、`disp-port1-not-connected-at-boot`（开机没接时不等、不读）。

切片写在同目录的 `board-checks.psd1`（模块 `DSP-MON-HPD`）。

| 切片 | 前提 | 步骤与判据 |
|---|---|---|
| `ports` | 至少一个 HDMI 口显示桌面（`display.paths` ≥ 1） | 从缺省状态验证：不写开关、不重启设备。步骤先运行 `gpudiag ports`（Escape 0xE0E），再运行 `display-topo.ps1 -Mode query` 取 `QueryDisplayConfig` 的活动路径，按目标号把"活动路径对应的口"与"该口有一行就绪结论"逐项配对，末尾输出一行 `PORTS-BIND targets=<活动口> ready=<就绪口> all=<0/1>`，`all=1` 只在每个活动口都就绪时为 1（两个口都接显示器时 `targets=0,1`，要求 0 与 1 都在 `ready` 里；只接一个口时只要求那一个口）。判据另判 `ports: OK`、`size 304`、`version 1`、`query … ms after start, 2 port(s)`、至少一个口有一行结论（`ready in … ms` 或 `not ready: …`）、`PORTS-BIND … all=1`、`hwfq` 合计行随时可读。口是哪一只由系统当前的活动路径决定，切片不假定；带 `child=` 的目标号（虚拟模式下的高位编号）按 `child` 识别为目标 0 或 1 |

步骤里两个工具各起一个 `$PSHOME\pwsh.exe -NoProfile -File` 子进程再收标准输出，不在步骤进程里用 `&` 收管道：`gpudiag.ps1` 的 `Out-Line` 走 `[Console]::Out.WriteLine`、`display-topo.ps1` 的 `Say` 走 `Write-Host`，两者都不进管道，`& … | Out-String` 恒为空，`PORTS-BIND … all=0` 会恒成立。子进程用步骤自身的 `$PSHOME\pwsh.exe` 而不是裸 `pwsh`：步骤由 SSH 服务会话运行，那里的 `PATH` 可能没有 `C:\Program Files\PowerShell\7`。活动路径仍由步骤运行时跑 `display-topo.ps1 -Mode query` 得到，不用 `display.targets` 事实：事实由运行器在电脑侧从同一次查询整理进证据目录的 `facts.json`（`board-exec.ps1` 的 `ConvertFrom-BoardTopo`），只用来判切片前提（`Needs`），不进板上步骤的参数；步骤要拿同一时刻的活动路径与端口结论配对，只能在板上再查一次。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MON-HPD[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行列文件头写着本模块文档号的 `driver/dispout_hpd.c` 与 `driver/dispout_hpd.h`，以及第一个口、SCDC 守护、连接掩码与测试开关的纯函数所在的 `driver/dispout_calc.c`（显示各模块共用的纯函数文件，它的改动同样让本模块的读数变旧）。`driver/dispout_mode.c` 的接上处置、`driver/dispout_vidpn.c` 的就绪行与 `driver/dispout_core.c` 的起停线程只有本模块的个别函数，主体归别的模块；`dispout_calc.h` 是共用头，`test/` 下的单测，切片用的 `tools/gpudiag.ps1` 与 `tools/board/display-topo.ps1` 是各模块共用的工具，都不写进来。

`unit` 跑"单元测试"一节的各组，`unit-kshim` 跑 "DSP-MON-HPD port ready line" 一节提到的 kshim 用例 `disp-port-states`（同一程序还含别的显示用例）。`ports` 是"开发板判据"一节的切片：不写开关、不重启设备、不带 `Attended`，自动批次收它。"开发板测试"一节的两组插拔判据（软件模拟拔插与第二个口已点亮时的插拔）还没有写成切片。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_hpd.c`、`gpu-win:driver/dispout_hpd.h`、`gpu-win:driver/dispout_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `unit-kshim` | L2 | `pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_disp` | `^SELFTEST-KSHIM: PASS \([0-9]+ ok, 0 warnings\)$` |
| `ports` | 切片 | `DSP-MON-HPD:ports` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1404 | 主机单测通过；板上插拔未验证 |
| 2026-10-24 | 0.0.1024.2118 | 0xE03 连接态：两口都接报 `port0 port1 (mask 0x00000003)`。`HpdForceMask` = 2 报 `port0`、= 3 报 `none`、删掉后两口都报，序号依次 2、3、4，重复查询不变；其间 Windows 一直看到两台显示器。系统关显示器后，Pixio 只在约 13 秒、26 秒各拉低 HPD 约 0.75 秒，之后保持高电平，持续断开在板上触发不了 |
| 2026-10-29 | 0.0.1029.1713 | 真插拔：Pixio 按电源键断电时第二个口 HPD 掉了约 20 秒，关扰码、关输出、清 EDID 缓存、报告断开，上电后按 1080p60 点亮、读 EDID、报告连接，系统提交的是 1080p 而不是原来的 4K60。拔掉两根线时 0xE03 依次报 `0x2`、`0x0`；第一个口没有断开的报告。不接显示器开机时第一个口按固件的 640×480 接管、模式表为空；插上 Linkr 后 0xE03 报 `0x1`，但不重读 EDID、不通知系统，一直是 640×480 |
| 2026-10-28 | 未生成驱动包（只运行主机自测） | 两个测试开关的判据过了主机单测；板上按上面四条判据验证未做 |
| 2026-10-29 | 0.0.1029.2338 | 第一个口的插拔：主机单测 `DSP-MON-HPD port0 hotplug 50 passed, 0 failed`；上面“第一个口的插拔”四条板上判据未验证 |
| 2026-10-30 | 0.0.1030.33 | 第一个口的插拔判据 1～3 通过：缺省开机 `uid 0 connection = connected 1 (debounced hpd)`，目标 0 模式表与短回归同改前；`HdmiTestMask` 0 → 1 约 1.8 s 后报告拔掉，系统只剩 Pixio，20 s 后自动接回、重读 256 字节 EDID、回到复制 1080p，Linkr 是桌面；`Port0Hotplug` = 0 时 `connected (always)` |
| 2026-10-30 | 0.0.1030.33 | 第一个口的插拔判据 4 通过（真插拔）：拔两根线后两个子设备都报告断开；线拔着开机 `uid 0 connection = connected 0`，RustDesk 正常；在第一个口接上 Pixio 后 `snapshot clock set to 25175 khz`、重读 384 字节 EDID，模式表 `3 verified mode(s) left out: longer than the firmware framebuffer`，停在 640×480。冷开机时第二个口的 SCDC 守护重写后 Pixio 掉一次 HPD |
| 2026-11-03 | 0.0.1103.242 | 不接显示器开机（Pixio 关着、Linkr 的线拔着）：两个口初始 HPD 都是 0，系统只枚举到虚拟显示器。插回 Linkr：`hdmi0 status change … connected 1 (child 0)`，第一个口提交 1920×1080@60，Linkr 为桌面。打开 Pixio：第二个口 `connect skipped: preflight did not report ready`，向系统报未接，Pixio 无信号；重启 GPU 设备后点亮。同一次开机里驱动重新启动（热更新）时，第一个口接管快照仍是固件的 640×480，锁相环对不上，此后第一个口的换模式都被拒，画面保持 1920×1080。两项都未通过 |
| 2026-11-03 | 0.0.1103.707 | Pixio 关着重启：开机时第二个口初始 HPD 为 0，`port 1 connect deferred: preflight not ready`，不写寄存器。开机后打开 Pixio：`hdmi1 status change … connected 1` 之后 0.49 s `port 1 commit: requested 1920x1080, applied 1920x1080`，操作者约 3 s 看到桌面；没有 `connect skipped` 与 `port 1 readiness` 行。两台都开着重启：系统先把第二个口提交成 3840×2160，约 1.4 s 后 Pixio 的 HPD 掉一次，驱动清 EDID 缓存，0.5 s 后重新接上并按 1080p60 点亮，两个口最后都是 1920×1080@60。 |
| 2026-11-06 | 30.0.1106.1358 | 复制时 `HdmiTestMask` = 2 约 39 s 后设回 0：报告拔掉、关第二个口，设回后重新点亮，约 2 s 后 Pixio 的 HPD 脉冲再触发一次拔插，最后两条路径都在源 0。关显示器时的脉冲只写 `port 1 connected while the display is off`，不点亮。只用第一个口时未通过：第二个口关闭约 18 s 后的脉冲把它点亮成黑底，一直 `lit on`，Pixio 进不了待机，现象见 [排障](troubleshooting.md) |
| 2026-11-09 | 30.0.1109.1902 | 只用第一个口：单口 `verify=ok`；第 1、3、5 分钟 `port1` 为 `pixel_khz 0`、VP1 `DSP_CTRL` `0x8000000F`；脉冲忽略一行（764 ms），没有 `port 1 lit at 1080p60`。`HdmiTestMask` = 2 约 10 s 后删除：拔出、接上点亮，Pixio 收到信号约 1.8 s 后又拉低 794 ms、按接上处理，10 s 后关第二个口，顺序符合判据。按 `topo-base.json` 恢复：系统提交两路、第二个口按 3840×2160 点亮并绑定桌面，约 1.6 s 后 Pixio 拉低 642 ms，驱动报告断开，系统提交只含目标 0 的拓扑，接上之后 60 s 内没有加回，`verify=mismatch`。开机时 Pixio 拉低 631 ms，驱动同样报告断开、0.6 s 后接上。原因与处理见上面的排障 |
| 2026-11-12 | 30.0.1112.2225 | 第二个口关着时插回（`HdmiTestMask` = 2 约 25 s 后删除，拔下 25 724 ms）：拔下后 `PortPowerOff 1`、路径被撤。插回时 `cmu_status 0x0000024a` 下读到 384 字节（块 0 第 2 次读通过，共 239 ms，超时与无应答都是 0），PHY1 回到复位，之后上报；描述符查询返回成功，目标 1 的模式表 10 项、`scaling support 0x0f`，没有 `path scaling fit`。`display-topo` 查询：目标 1 是 `PX27U Wave`，Pixio 仍是主显示器，`targetMode=3840x2160`。没有蓝屏。30.0.1112.2238 重做一次，结果相同。任务栏在哪台显示器上未由人查看 |
| 2026-12-01 | 30.0.1130.2029 | 热插拔线变低时关链路的一行为信息级：`I disp.hdmi: port 1 link: hpd is low, the sink scdc is left as is (pixel 594000 khz, char rate 594000 khz, scramb_config0 last wrote 0x0, state on; …)`，日志里没有 `E disp.hdmi`，满足。未通过一处：第一个口在 3840×2160 下拔线，`hdmi0 status change: … -> connected 0` 之前约 2 s，SCDC 守护读到 `scdc 0x20 0x00, 0x21 0x00, 0x40 0x00` 后重写被拒，写一条 `E disp.hpd: scdc watch port 0: rewrite failed (scdc tmds_config write failed): … nacks 3 …`；下一拍为 `hpd is low, this beat is skipped` |
| 2026-11-14 | 30.0.1114.155 | 扩展模式、Pixio 为主显示器时，`HdmiTestMask` = 2 保持 20 s 后删除：拔下时 `-> connected 0`、`port 1 off done: all steps done (PortPowerOff 1, failures 0)`、`port 1 edid cache cleared`、`child 1 reported disconnected`；插回时先 `edid checksum ok (384 bytes, 3 block(s), status OK)`，再 `port 1 connected while the port is off (PortPowerOff 1): edid 384 byte(s) read before the report`；目标 1 `tgt added 10 mode(s) first 3840x2160 … scaling support 0x0f`，没有 `rejects: path scaling fit`。`display-topo -Mode query`：目标 1 为 `PX27U Wave`，主显示器，`targetMode=3840x2160`，`dbTopology=EXTEND`；第二个口 4K60 `scdc21 0x01`。操作者确认任务栏在 Pixio 上 |
| 2026-12-10 | 30.0.1210.147 | 第一个口在 3840×2160@60（594 MHz、扰码开）下真拔一次 HDMI 线约 12 s 后插回：拔线时 SCDC 守护那一拍落在 HPD 低里，只写一行 `W disp.hpd: scdc watch port 0: hpd is low, this beat is skipped: … (char rate 594000 khz, state on), streak 0 unchanged`，约 1.5 s 后 `hdmi0 status change: … -> connected 0`，0xE03 掩码 `0x3 -> 0x2`；插回后 `-> connected 1`、掩码 `0x2 -> 0x3`，第一个口回到 594 MHz、扰码开、`scdc20 0x03`。这一段新增 11119 行日志里 E 行 0，没有 `rewrite failed`，满足 |
| 2026-12-18 | 30.26.1217.1818 | 第一个口拔线（仅第二个口 Linkr 1080p60 亮着）下连续重启 GPU 设备 3 次：原无接入判据全过，3 轮均 `ddc_err=0`、`while_off=0`、`changed=0`、`relock=0`，每轮均打出 `I disp.mode: port 0 edid read: no sink on port 0 (soc_status1 0x1d220270/0x1d220240, hpd bit16 0)`、`edid cache was empty, re-read before write back (no sink)` 与 `phy0 untouched since the snapshot`。顺带暴露 1 处停机交回缺陷：每轮停机必出 2 条 `E disp.post: stop+release: port 0 window 8 visibility not confirmed ... commit TIMEOUT (polls 21 102 ms), readback 0x00000000 (win_en 0)` 与 `the kept port 0 is not visible; returning failure`（因 `dispout_post.c` 仍以 `FwScanPa` 可用代替 `Tgt[0].Connected`，导致误选已待机 VP2 的 port 0 保留） |
| 2026-12-19 | 30.26.1219.1202 | 复测上条修复（第一个口拔掉 Pixio，仅第二个口 Linkr 1080p60 亮着，连续 `pnputil /restart-device ACPI\RKCP3005\0` 3 轮，均 `rc=0`、`ProblemCode=0`）：3 轮新增 14,458 / 14,962 / 15,505 行内核日志全部 **`E` 行 0**；原先每轮必出的 2 条 `E disp.post` 彻底消失，3 轮均为 `W disp.post: stop+release: target 1 -> keep port none (neither port can be kept: target 1 cannot stay and port 0 has no monitor); returning failure so the system calls StopDevice`；第 2、3 轮（稳定空首口）完整满足 `no sink on port 0`、`edid cache was empty, re-read before write back (no sink)`、`phy0 untouched since the snapshot`、`64 written, 64 already equal, 11 skipped, 2 commit(s), 12 phy0 item(s) not written one by one, 0 no-clock refusal(s)` 与 `0 of 64 written item(s) differ from the snapshot` 全部判据；结束后 `port 1` Linkr 1920×1080@60 正常在线 |
