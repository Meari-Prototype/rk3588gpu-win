# HDMI PHY 与锁相环：工作原理

本文件写 HDPTX PHY 的写入顺序、写入计划、锁相环参数、lane 的时钟档与失败收口。四个微模块共用一份端口描述表 `RkgDispPortHw` 与按口记录的 TMDS 码率。

## 概述

顺序照 EDK2 的 `HdptxRopllCmnConfig`、`HdptxRopllTmdsModeConfig` 与 Linux `phy-rockchip-samsung-hdptx.c` 的同名步骤。锁相环相与 lane 相分开，两相之间插 HDMI 控制器的配置。步骤 2 开头的 APB 复位脉冲 EDK2 没有，照 BSP 的 `rk_hdptx_pre_power_up` 加 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1129-1143]`。

| 步 | 动作 | 落在哪一块 |
|---|---|---|
| 1 | 映射本口 PHY、本口 HDPTX GRF、PMU1CRU、CRU 四个窗 | 无写 |
| 2 | APB 复位置位 → 等 20 µs → 放开；三个复位置位；GRF 关 PLL / BIAS / BGR | CRU、PMU1CRU、GRF |
| 3 | 清 `LC_REF_CLK_SEL`；写 CMN 固定块 `0x20-0x140` | GRF、PHY 本体 |
| 4 | 锁相环表项值、四处读改写、CMN 后半块 | PHY 本体 |
| 5 | BIAS/BGR 开 → 放 init 复位 → PLL_EN → 放 cmn 复位；等 `PHY_CLK_RDY` | GRF、PMU1CRU |
| 6 | SB 块、LNTOP 块（时钟档按码率选：1/10 或 1/40）、4 条 lane 两阶段 | PHY 本体 |
| 7 | 放 lane 复位；BIAS/BGR 再写一次（EDK2 原样，幂等）；LNTOP lane 全使能 | PMU1CRU、GRF、PHY 本体 |
| 8 | 等 `PHY_RDY | PLL_LOCK_DONE` | 无写 |

- 步骤 2～5 是锁相环相，步骤 6～8 是 lane 相。两相各自映射与解映射。
- 步骤 5 的四笔写之间各有 10 µs 延时；步骤 3～4 之间没有延时。
- APB 复位脉冲的 20 µs 是写入计划里的一项延时（`RKG_DISP_PHY_SP_DELAY`），夹在两笔 CRU 写之间，由执行侧原地忙等。BSP 上电前用 `usleep_range(20, 25)`、关断时用 `usleep_range(20, 30)`，驱动取两处共同的下限 20 µs。
- 1080p60 的锁相环相 135 项（APB 脉冲三项 + 132 笔写）、lane 相 86 笔写、关断 15 项（APB 脉冲三项 + 12 笔写）。
- APB 复位把 PHY 的寄存器恢复成缺省值。步骤 2 先做这一步，因此关断计划写入的 lane 与 SB 空闲值（见 [DSP-HDMI-PHY-EXEC](#DSP-HDMI-PHY-EXEC%20映射、轮询与失败收口)）不会留到下一次点亮。
- 三个复位的置位照 EDK2 写两笔（init 一笔，cmn 与 lane 一笔）；BSP 是 lane、cmn、init 各一笔。三个都在 GRF 写之前置位，两种写法置位后的状态相同。
- CMN 固定块（步骤 3）是 EDK2 按 `CMN_REG0008`～`CMN_REG0050` 写的 71 笔，偏移 = 寄存器号 × 4，从 `0x20` 到 `0x140` 严格递增 `[参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Library/DisplayLib/PhyRockchipSamsungHdptxHdmi.c:119-136]`。

## DSP-HDMI-PHY-PLL 锁相环参数

### 触发条件

当调用方要按一个像素时钟点屏、或按快照时钟重走 PHY0 时，本微模块先计算锁相环参数；算不出来时调用方一笔都不写。

### 流程

- 一项表项 13 个字段：码率、分频、SDM 与 SDC 参数，分别写进 CMN 的 `0x144`、`0x154`、`0x164`、`0x168`、`0x178`、`0x180`、`0x190`、`0x194`、`0x1A4`、`0x1B0`、`0x1C0`。
- 参数按当前模式的像素时钟要：`RkgDispHdptxRopllFromPixelClock` 先按码率（像素时钟乘 10）查 21 档的表（EDK2 `ROPLL_TMDS_CONFIG` 的 20 档加一档），查不到用 EDK2 `HdptxPhyClkPllCalc` 的算式作为最后的处理；算式找后分频的方向与 EDK2 不同，见 [platform.md](platform.md)。
- 算式的后分频取 1 与 2～16 的偶数；字符率不低于 74.25 MHz 时从 16 往下找，低于时从 1 往上找，与 Linux 相同。取值与依据见 [platform.md › 锁相环参数](platform.md#锁相环参数)。连分数逼近另补了一处除以 0 的防护（上一收敛值是 0/1 时）。
- 模式表的"锁相环可用"就是 `RkgDispHdptxRopllFromPixelClock` 回 1：两个口建模式表时对每条 EDID 模式各调一次（`RkgDispPortModeTable`），同一个函数、同一份表与算式，换模式时取参数也是它，模式表里有的模式锁相环一定算得出参数。可算的范围是像素时钟 25～600 MHz。
- 像素时钟上限 600 MHz、码率上限 6 000 000 kHz：这是 HDMI 2.0 的 TMDS 字符率上限，8 位 RGB 时两个数相等，也是 VP1 与 VP2 的点时钟上限。按像素时钟或按码率计算，超过任一条都无法计算参数、一笔不写；10 位时码率先到上限，像素时钟 480 MHz 就不能再高。字符率高于 600 MHz 的模式属 HDMI 2.1 FRL，本项目不实施。
- 锁相环相入口 `RkgDispHdptxPhyCmnInit` 收 TMDS 码率（kHz）与线路位深；无法计算时不写任何寄存器，记一行 `W` 后返回 FALSE。
- 像素时钟由调用方（换模式）从模式里取。本模块不看模式表，也不判断哪些模式该报。一台显示器能收到多高的字符率也不在这里判，那按显示器的 EDID 算，见 [HDMI 2.0 高码率](../hdmi20-tmds/README.md)与 [EDID 读取与解析](../../monitors/edid/README.md)。
- 锁相环按码率取档：执行入口收 TMDS 码率（kHz）与线路位深，8 位 = 像素时钟乘 10、10 位 = 像素时钟乘 12.5；表与算式本身不分位深，同一档参数给两个位深共用。诊断与快照写回两个入口按 8 位折算。
- YCbCr 4:2:0 的码率是同位深 RGB 的一半：调用方用 `RkgDispCalcWireY420PhyRateKhz` 算（8 位 = 像素时钟 × 5、10 位 = 像素时钟 × 6.25），本模块的表与算式不变。1080p60 的 742 500 与 928 125 kHz、4K60 的 2 970 000 kHz 都是表项。见 [platform.md › 4:2:0 的半速字符率](platform.md#4:2:0%20的半速字符率)。
- `0x218` 的 `[3:1]`（`PLL_PCG_CLK_SEL`）按位深分频给 VOP 的像素时钟：值 = (位深 − 8) / 2，8 位写 0、10 位写 1。位深取 `RkgDispCalcWirePhyBpc`：YCbCr 4:2:2 恒为 8（码率按像素时钟，厂商同样 [参考: ext-src/rockchip-bsp-hdmi-qp-rockchip/dw_hdmi_qp-rockchip.c:2700-2705]），其余编码取线路位深。它与 `[7:4]` 的 sdiv 合成同一次读改写（掩码 `[7:1]`），之后再单独写 bit0 的 `PLL_PCG_CLK_EN`。8 位的最终寄存器值与 EDK2 的两笔相同；10 位的计划同样是 135 项（`0x218` 从三笔并成两笔）。
- 模式上限的来源与 EDID 侧同一个数，见 [TMDS 码率与档位上限](../../../external/vop2-hdmi/README.md#TMDS%20码率与档位上限)。
- 反算：`RkgDispHdptxRopllRateFromRegs` 按 PHY 里记着的锁相环参数回算它正在出的频率，照 Linux `rk_hdptx_phy_clk_calc_rate_from_pll_cfg` 的算式 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:2753-2871]`：`fout = 24 MHz × mdiv`，SDM 打开时按 `24 MHz × sdc_deno × mdiv × sdm_num ÷ (16 × sdm_deno × (sdc_deno × sdc_n − sdc_num))` 加或减，再 `Hz = fout × 2 ÷ (sdiv × 10)` 得 TMDS 字符率；最后照 Linux `rk_hdptx_phy_clk_recalc_rate` 按 `Hz × 8 ÷ 位深` 四舍五入换成像素时钟，再按 Hz 四舍五入到 kHz。位深按 `0x218` 的 `[3:1]`（`PLL_PCG_CLK_SEL`）反推：配置时写入的是 (位深 − 8) >> 1，反推得位深 = 8 + 2 × `CLK_SEL`；Linux 读回用软件里记着的位深，固件留下的寄存器没有对应的软件状态，只能按写入的编码反推。8 位时字符率就是像素时钟；10 位时字符率是像素时钟的 1.25 倍。9 个偏移（`0x144`、`0x178` bit6、`0x190` bit3、`0x194`、`0x180`、`0x1A4` `[2:0]`、`0x1B0`、`0x1C0`、`0x218` `[7:1]`）有一项没取到、SDC 的分母不为正、或 `CLK_SEL` 不是 8、10、12、16 位的编码（0、1、2、4）时回 0。`0x218` 的 bit0（`PLL_PCG_CLK_EN`）不影响反算：像素时钟输出门开没开由第一个口的时钟判定单独看。第一个口的快照用它读出固件实际在出的像素时钟，见 [第一个口的时钟](../port0-mode-switch/design.md#DSP-HDMI-P0SW-CLK%20第一个口的时钟)。

### 并发与加锁

纯算术，任意 IRQL，不访问寄存器。

## DSP-HDMI-PHY-CMN 锁相环相

### 触发条件

当点亮序列或换模式要锁相时，调 `RkgDispHdptxPhyCmnInit`。它映射四个窗，按 `RkgDispHdptxPhyCmnPlan` 的写入计划落寄存器。

### 流程

1. `RkgDispHdptxPhyCmnPlan` 产出步骤 2～5 的写入计划，并返回步骤 5 的起点。计划用 `RKG_DISP_PHY_WRITE` 表示：落在哪一块（`Space`）、块内偏移、字段值、位掩码。`Space` 为 `RKG_DISP_PHY_SP_DELAY` 的一项不是写，是原地等 `Val` 微秒。
2. `Mask` 为 0 是整字写；非 0 是只改这些位。PHY 本体有 4 处读改写；GRF、PMU1CRU 与 CRU 是 hiword 写，写入值 = `(Mask << 16) | (Val & Mask)`。
3. 映射 PHY 本体、HDPTX GRF、PMU1CRU 与 CRU（`0xFD7C0000` 一页，APB 复位所在）。四个都映射上才写。
4. 按计划逐笔写：计划开头是 APB 复位脉冲（置位、20 µs、放开）；步骤 5 的四笔之间延时 10 µs。
5. 轮询 HDPTX GRF 的 `STATUS`，等 `O_PHY_CLK_RDY`。预算 50 次乘 20 µs。
6. 成功时把这一档的码率记进本口的模块静态量 `mBitRateKhz[]`，供 lane 相使用。

- 这一相照 EDK2 只等 `PHY_CLK_RDY`，判据不变。`PHY_CLK_RDY` 到了而 `PLL_LOCK_DONE` 还是 0 时只多写一行 `W`（码率、`mdiv`、`sdiv`、`sdm_en` 与 `STATUS` 原值），成功行也带上 `pll_lock_done`。开发板实测：能出图的各档到这里 `STATUS` 都已是 `0x0c`；锁相环没锁上时是 `0x04`，随后 lane 相等 `PLL_LOCK_DONE` 超时，按失败收口。

- 计划缓冲从分页池外的池分配：一次最多 160 项、2.5 KB，不压内核栈。
- 容量不足、端口没有 PHY 参数或码率为 0 时计划返回 0，一笔都不写。
- 把计划做成纯函数的原因：执行部分要访问 `MmMapIoSpaceEx` 与 `ntddk.h`，进不了电脑上的单测；而这一层要守住的正是"写序列与 EDK2 逐笔一致"。因此把序列与执行分开，序列可在一份金标准上比对（见 [testing.md](testing.md)）。

### 并发与加锁

- IRQL：PASSIVE。轮询用 `KeStallExecutionProcessor`。
- 锁：调用方持 `Disp->Lock`。映射成功之后到本相结束持本口的 `Disp->Ddc.DdcLock[Port]`（`RkgDispDdcLinkHold`，锁序先 `Disp->Lock` 后 DDC 锁）：置 PHY 复位与重配锁相环会停本口链路时钟，DDC 事务途中停会 SError；持锁让进行中的事务先做完，新事务等本相写完再查时钟守卫。

## DSP-HDMI-PHY-LANE lane 相

### 触发条件

当控制器配置完成、要点亮 TMDS 输出时，调 `RkgDispHdptxPhyLaneInit`。它不收像素时钟，读本口在锁相环相记下的 TMDS 码率。

### 流程

lane 相的 LNTOP `0x804`～`0x814` 五笔决定 TMDS 时钟线与字符率的比：字符率高于 340 MHz（码率高于 3 400 000 kHz）写 1/40 档的 `00 00 0f ff ff`，其余写 1/10 档的 `07 c1 f0 7c 1f`；其余 81 笔与码率无关。

1. 判据取"高于"，与开扰码的门槛同一个数：EDK2 的 lane 用 `>= 3 400 000`，Linux 主线用字符率 `> 340 MHz`。两处一致才不会出现在 340 MHz 整点上"1/40 档却没扰码"的组合。
2. 锁相环相进入时先把本口的码率记录清成 0（这一次没有锁上）。
3. 锁相环相成功时写下这一档的码率。
4. 关断时清成 0——失败收口、停止设备、显示器关闭停输出都走同一份关断计划。
5. lane 相只读这条记录；读到 0 就判失败，写出端口号与"没有码率记录"，lane 寄存器一笔不写。
6. `RkgDispHdptxPhyLanePlan` 按码率产出 86 笔计划；`RkgDispHdptxLaneRun` 落寄存器并等 `PHY_RDY | PLL_LOCK_DONE`，预算 50 次乘 100 µs。两位都置上才算成功；超时写一行 `phy_rdy | pll_lock_done poll timeout (… grf status 0x…)`，按关断计划关断，本相返回失败（第一个口的换模式据此判"第 4 步 PHY0 lane 失败"）。

- 记在软件里而不读寄存器：LNTOP 那一组只写不读，读回来的是 0（PHY 本体的读回只有 4 处读改写，见 [platform.md › PHY 本体](platform.md#PHY%20本体)）。这与"放开过复位"记在模块静态量里是同一做法。
- 第一个口按快照写回时重走两相（`RkgDispHdptxPhyRelock`），lane 相用的是这次锁相环相按快照时钟计算得到的码率：开发板上的快照时钟 148 500 kHz 落在 1/10 档，重走后的 lane 序列与接入之前逐笔相同。

### 并发与加锁

- IRQL：PASSIVE。轮询用 `KeStallExecutionProcessor`。
- 锁：映射成功之后到本相结束持本口的 `Disp->Ddc.DdcLock[Port]`，理由同锁相环相。

## DSP-HDMI-PHY-EXEC 映射、轮询与失败收口

### 触发条件

当点亮、换模式、快照写回或停止设备要映射 PHY、按计划写、轮询或恢复复位时，调本微模块。

### 流程

- `RkgDispHdptxMapCru`、`RkgDispHdptxMap`、`RkgDispHdptxUnmap` 按块映射与解映射四个窗；`RkgDispHdptxApply` 按空间分派整字写、读改写、hiword 写与延时项。
- `RkgDispHdptxPoll` 按次数与间隔轮询 `STATUS`；超时时 `RkgDispHdptxFailSet` 记录步骤、轮询次数、读到的值与期望位。
- 关断计划 `RkgDispHdptxDisablePlan` 按 BSP `rk_hdptx_phy_disable` 的顺序逐笔按原样写，共 15 项 `[参考: ext-src/rockchip-bsp-hdptx-phy/phy-rockchip-samsung-hdptx.c:1208-1231]`：
  1. APB 复位脉冲：CRU `SOFTRST_CON72`（`+0xB20`）本口位置位（第一个口 bit5、第二个口 bit6），等 20 µs，放开。
  2. `LNTOP_REG(0207)`（`0x81C`）= 0，关四条 lane。
  3. `LANE_REG(0300)`（`0xC00`）= `0x82`、`SB_REG(010f)`（`0x43C`）= `0xc1`、`SB_REG(0110)`（`0x440`）= `0x01`。
  4. 四条 lane 的 `LANE_REG(0301/0401/0501/0601)`（`0xC04`、`0x1004`、`0x1404`、`0x1804`）= `0x80`。
  5. 复位按 lane → cmn → init 各置一笔（第二个口 `CON04` 的 bit1、bit0 与 `CON03` 的 bit15；第一个口都在 `CON03`：`0x2000`、`0x1000`、`0x800`）。
  6. GRF `CON0` 清 `PLL_EN`、`BIAS_EN`、`BGR_EN`。
- 偏移 = 寄存器号 × 4（BSP 的 `HDPTX_REG`，同文件 `:40-50`）。`RkgDispHdptxDisable` 执行关断计划，并把"放开过复位"与码率记录清掉。
- 第 2～4 步写入的空闲值不留到下一次点亮：锁相环相的步骤 2 先给 APB 一个复位脉冲，PHY 的寄存器回到缺省值，这与 BSP 的上电顺序相同。GRF 的三个使能由锁相环相的步骤 2 与 5 重新写。
- 关断的三个入口（`RkgDispHdptxPhyAbort`、`RkgDispHdptxStopCleanup`、`RkgDispHdptxPhyPowerOff`）把四个窗分开映射，映射上几个写几个：PHY 或 GRF 窗映射失败时复位仍写进 PMU1CRU；CRU 没映射上时 APB 脉冲不做，写一行 `W`（CRU 地址、`SOFTRST` 偏移与位）；PMU1CRU 没映射上时三个复位留在原状，写一行 `W`。
- 失败：轮询超时先关断，写日志，本相返回失败，驱动继续启动。后续步骤失败由 `RkgDispHdptxPhyAbort` 写同一份关断计划。
- 第一个口在 `FirstPortModeset` = 0 时被拒：锁相环相、lane 相、显示器关闭三个入口各只写第一行 `W`，之后只计数。
- 停止设备：`RkgDispHdptxStopCleanup` 只在本次启动放开过复位时才写；第二次调用是空操作。"放开过复位"记在模块静态量里、按端口分开。本驱动的显示上下文只有一个。
- 第一个口按快照写回（换模式失败、10 秒重写回、停止设备）时，PHY0 不逐个写回锁相环寄存器：自快照以来换模式写过 PHY0，就在写回的最前面经 `RkgDispHdptxPhyRelock` 按快照时的像素时钟重走一遍两相初始化（锁相环相与 lane 相，顺序同 `RkgDispHdptxPhyCmnInit` 与 `RkgDispHdptxPhyLaneInit`），这样才能解开换模式留下的 lane 复位，后面的写入也有像素时钟；没写过就不访问 PHY0。失败时多写一行 `E`，写出哪一步与 GRF `STATUS` 的读数和期望位。
- 重走用的快照时钟在取快照时先核对一次：按它查本模块的锁相环参数，照 `RkgDispHdptxPhyCmnPlan` 的写入计划计算 PHY0 快照 12 项该是什么，与快照逐项比，对不上就记 0、不重走，第一个口也不再换模式。

### 并发与加锁

| 项目 | 规则 |
|---|---|
| IRQL | PASSIVE。轮询用 `KeStallExecutionProcessor`，一次最多 50 乘 20 µs 加 50 乘 100 µs |
| 锁 | 本模块不拿 `Disp->Lock`：它被夹在 HDMI 控制器配置两侧调用，调用方已持。锁相环相、lane 相与三个关断入口（失败收口、停止清理、显示器关闭）在写 PHY 期间持本口的 `Disp->Ddc.DdcLock[Port]`（`RkgDispDdcLinkHold`），与本口的 DDC 事务串行，并把本口 I2CM 记为要重新初始化 |
| 调用方 | 点亮与撤回序列在 PASSIVE 持 `Disp->Lock` |
| 分配 | 每次调用分配一份计划缓冲（最多 160 项），返回前释放 |

## 依赖

- 依赖端口描述表的端口表项、`GpuLog`、`MmMapIoSpaceEx`。
- 被点亮与撤回序列调用，调用时给出当前模式的像素时钟。入口在 `dispout_hdptx.h` 末尾的 `_NTDDK_` 段。
- lane 相自己不收像素时钟：它用本模块按口记下的 TMDS 码率，这条记录由锁相环相成功时写下、复位重新置位时清掉。
- 第一个口的写回与换模式依赖本模块的重走初始化，调用方在[第一个口的模式切换](../port0-mode-switch/README.md)。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 写入计划放头文件、做成纯函数 | 序列要能在电脑上逐笔比对金标准 | 序列写在 `.c` 里，直接写寄存器 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyCmnPlan` |
| 两相各自映射与解映射 | 两相之间要插控制器配置，长映射不必要 | 一个入口一次映射完成两相 | `driver/dispout_hdptx.c` 的 `RkgDispHdptxCmnRun` 与 `RkgDispHdptxLaneRun` |
| 基址与复位位取自端口描述表 | 端口 0 有自己的参数，不能写死 hdmi1 的地址 | 照旧写死 hdmi1 的地址 | `driver/dispout_regs.h` 的 `RkgDispPortHw` |
| 本模块不拿锁 | 调用方已经持锁；两层都拿锁会让锁序难读 | 每相各自拿 `Disp->Lock` | `driver/dispout_hdptx.c` 的 `RkgDispHdptxBegin` |
| 失败只记日志、返回 FALSE | 显示失败不能影响 GPU 的其余功能 | 失败即停设备 | `driver/dispout_hdptx.c` 的 `RkgDispHdptxPoll` |
| 锁相环参数先查表、再算式 | 表是厂商按硬件调过的值；算式对同一码率给出另一组值（1 485 000 kHz 计算得到 `mdiv` 124，表里是 123） | 一律用算式，不要表 | `driver/dispout_pll.c` 的 `RkgDispHdptxRopllFromBitRate` |
| 表与算式取自 EDK2（BSD-2-Clause-Patent）、做成纯函数 | 21 档与各计算档要能在电脑上核对；参考的写法绑着 regmap 与延时，迁移不了 | 照参考的写法迁移寄存器序列 | `driver/dispout_pll.c` |
| 算式的后分频按 Linux 取（高速从 16 往下、低速从 1 往上，奇数只允许 1） | 与参考一致；高速一侧取 VCO 最高的一档 | 一律从 1 往上找（EDK2）；或按开发板现象排除 10 与 14 | `driver/dispout_pll.c` 的 `RkgDispHdptxRopllCalc` |
| 小数部分的分数逼近自写、与 HDMI 输入共用 | EDK2 的 `RationalBestApproximation` 与 Linux `lib/math/rational.c`（GPL-2.0）逐字同源，许可不清；它在上一收敛值为 0/1 时还会除以 0。另写的版本取上限内离目标最近的分数，在本驱动的全部码率上与原来的结果逐项相同 | 沿用 EDK2 的连分数写法，只修除以 0 | `common/ratapprox.h` 的 `RkgRatApprox` |
| 锁相环相只等 `PHY_CLK_RDY`，`PLL_LOCK_DONE` 为 0 只写一行 | 判据与 EDK2 相同，第二个口与写回的重走不受影响；没锁上的档在 lane 相按失败收口，日志在锁相环相就能看出原因 | 锁相环相也等 `PLL_LOCK_DONE` | `driver/dispout_hdptx.c` 的 `RkgDispHdptxPhyCmnInit` |
| 入口收像素时钟（kHz） | 调用方手上是模式；码率是派生量，让一个地方乘 10 就不会两处不一致 | 让调用方自己计算码率传进来 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyCmnInit` |
| lane 相的时钟档按码率判，门槛取"高于 3 400 000 kHz" | 扰码与 1/40 时钟比是同一件事，与开扰码的门槛用同一个数才不会写出不一致的组合；Linux 主线也按字符率高于 340 MHz 判 | 照 EDK2 的 `>= 3 400 000`：正好 340 MHz 字符率时 lane 走 1/40 档而扰码不开 | `driver/dispout_hdptx.h` 的 `RkgDispHdptxPhyLaneIs1_40` |
| 4:2:0 的码率由调用方按半速算，表与算式不动 | 厂商 glue 在 4:2:0 时把字符率除以 2；三个常用半速码率都是现成表项，改表反而多一处要维护的数值 | 在 PHY 模块里按编码再判一次，或给 4:2:0 加表项 | `driver/dispout_calc.c` 的 `RkgDispCalcWireY420PhyRateKhz` |
| 本口码率记在模块静态量里，lane 相读它 | 两相之间插控制器配置，入口是分开的两个；LNTOP 只写不读，档位依据只能自己留 | lane 相自己再收一次像素时钟（改两个公共入口的签名，调用方跟着改） | `driver/dispout_hdptx.c` 的 `RkgDispHdptxSetBitRate` |
| 没有码率记录时 lane 相判失败 | 锁相环没锁上时放 lane 复位，PHY 会输出没有时钟通道的信号；判失败让调用方按现有分支撤回 | 按 1/10 档默认写下去 | `driver/dispout_hdptx.c` 的 `RkgDispHdptxLaneRun` |
