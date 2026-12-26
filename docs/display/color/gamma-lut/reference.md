# Gamma 查找表的参考

本文件写 Gamma 查找表的寄存器、开关、日志行与诊断字段。

## 寄存器与窗口

| 项 | 取值 | 说明 |
|---|---|---|
| Gamma 窗口 | `0xFDD95000`/`0x1000` | 独立的 AHB 写窗口，1024 项 × 4 字节 |
| 项数 | 1024 | 每项 32 位 |
| 项布局 | R `[9:0]`、G `[19:10]`、B `[29:20]` | 每通道 10 位，高位保留 |
| 选端口 | `LUT_PORT_SEL`（`0x058`）`[13:12]` | 要写哪个 VP 的表；同一寄存器的其它位读改写保留 |
| 开表 | `DSP_CTRL`（VP 基址 + `0x00`）bit28 | 1 = 表参与输出 |
| 换表 | `DSP_CTRL` bit22 | RK3588 的不关表换表更新位 |

写序：选端口，写 1024 项，置 bit28 与 bit22，写本口 `CFG_DONE`；后两步经中断同步一笔写出。主线 RK3588 一支先置 bit28 再写表，因为 `DSP_CTRL` 是影子寄存器、随 `CFG_DONE` 才生效，两种先后生效的内容相同。关表只清 bit28，再写本口 `CFG_DONE`。主线从不单独清 bit22。

Gamma 表的存储是单口存储器，换表要关表，关表会闪；VOP2 因此做成乒乓双表：一张在用、另一张装新表，切换由 `DSP_CTRL` 位 22（`gamma_update_en`）触发，手册没有单独的 bank 选择寄存器 [参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:1868-1876（§7.4.7.4，TRM 第 818 页）、:12889-12892（§7.5.3.4，位 22）]。所以换表不必先关表：写 1024 项落到另一张表，置位 22 的那一次提交把两张表对调。

`DSP_CTRL` 在 `CFG_DONE` 前读到的是当前生效旧值。主线用 regmap 缓存让连续读改写看到第一笔写入；本驱动同样以访问层的软件缓存为底。`CFG_DONE` 的等待预算是 100 ms，每 5 ms 查一次。

端口与 VP 的对应：第一个口是 VP2，第二个口是 VP1；复制模式时两个目标都由 VP2 扫描，VP1 在待机。

## 开关

| 项 | 值 |
|---|---|
| 注册表位置 | 服务键 `Parameters` 下的 `GammaLut`（`REG_DWORD`） |
| 缺省 | 1 |
| 取值 | 0 = 不装表，后续斜坡接口也不上报 Gamma 能力；其它非 0 值按 1 |
| 生效时机 | 启动设备时读一次，改它要重启 GPU 设备 |
| 日志 | `disp: GammaLut N (registry 或 default): 说明` |

是否具备颜色功能看显示上下文的 `Gamma` 指针：空表示窗口映射失败，装表层据此拒绝装表，显示其余部分不受影响。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `start device: gamma LUT window from the ACPI resource list: 00000000fdd95000/1000` | I | 7 块表，Gamma 取自资源 |
| `start device: gamma LUT window self-mapped at fixed address fdd95000/1000 (6 memory resources: the table has no gamma window)` | I | 6 块表，Gamma 按固定地址 |
| `start device: display windows self-mapped at fixed addresses (older table: 1 memory resource); gamma LUT self-mapped at fdd95000/1000` | I | 旧表只有 1 块内存 |
| `start device: resource 7 type 3 length 0x800: expected 6 or 7 memory resources (1 GPU + 5 display windows + optional gamma), got 6 display windows; self-mapped at fixed addresses; gamma LUT self-mapped at fdd95000/1000` | W | 资源不合格，报告第一个不合格资源的序号、类型与长度 |
| `disp: gamma LUT window mapped at 00000000fdd95000 (4096 bytes, ACPI resource list)` | I | 映射成功；来源是 `ACPI resource list` 或 `fixed address` |
| `disp: cannot map the gamma LUT at 00000000fdd95000 (4096 bytes, fixed address): color features disabled` | W | 映射失败；颜色功能关闭，显示其余部分不受影响 |
| `disp: GammaLut 1 (default): gamma tables are installed` | I | 开关值与来源；设值后，来源为 `registry`，0 时末尾是 `no gamma table (color install disabled)` |
| `disp.color: install on port 0: GammaLut is 0, no table written` | I | 开关为 0；同一原因只写第一次，之后只计数 |
| `disp.color: install rejected on port 0: gamma LUT window is not mapped; nothing written` | W | 窗口没映射；同一原因只写第一次，之后只计数 |
| `disp.color: install rejected on port 0: 1000 entries at 0000000000000000, the table needs 1024; nothing written` | W | 项数或表指针不合格；同一原因只写第一次，之后只计数 |
| `disp.color: install rejected on port 0: port not in the port mask (port mask 0x3, clone 0); nothing written` | W | 计划被拒；行里有原因、端口掩码与复制状态；同一原因只写第一次 |
| `disp.color: install skipped on port 1 (vp1): dsp_ctrl 0x8000000f, the port is in standby (shadow registers are not taken); nothing written` | I | 目标口不在出帧（待机，或显示器电源关着而没有像素时钟，后者的说明是 `the display is powered off and the port has no pixel clock (cfg_done would not self clear)`），只记不写；同一原因只写第一次，之后只计数 |
| `disp.color: gamma LUT readback on port 0 (vp2): entry 0 0x…/0x…, 511 0x…/0x…, 1023 0x…/0x…: readback differs (AHB read semantics are not verified; not an install verdict)` | I | 第一次装表的三项采样；三项一致时末尾是 `three sampled entries match (not an install verdict)`。每个口只一次，不判装表成败 |
| `disp.color: gamma table installed on port 0 (vp2): 1024 entries, lut_port_sel [13:12] 2 (0x… -> 0x…), dsp_ctrl 0x… -> 0x…, cfg_done self cleared (polls …, … ms), range compression off (table values written as-is)` | I | 装表成功；末尾的压缩状态是 `on (10-bit 64..940 written)` 或 `off (table values written as-is)` |
| `disp.color: gamma enable readback failed on port 0 (vp2): dsp_ctrl before 0x…, wrote 0x…, readback 0x…; bit28 is 0, install failed` | W | 提交后 bit28 未留下；三个值依次是写前、第二笔写入与读回；此次不记成功 |
| `disp.color: gamma table on port 1 (vp1): CFG_DONE 0x00000002 did not self clear (polls …, … ms); dsp_ctrl before 0x…, written 0x…, read 0x… (old value, not checked); wrote back 0x… (bit22 cleared, bit28 as before: the previous table stays on) and CFG_DONE` | W | 提交位超时；读回是旧生效值，不拿它核对；按写前值清 bit22、bit28 按写前值回滚并写 `CFG_DONE`。写前表开着时结尾是 `the previous table stays on`，写前关着时是 `the previous table stays off` |
| `disp.color: DSP_CTRL readback mismatch on port 0 (vp2): wrote 0x…, read 0x…, bits other than 28/22 changed 0x…; wrote back 0x… and turned the table off` | W | 读回发现其它位变化；按写前值清 bit28/bit22 写回并关表 |
| `disp.color: gamma table off on port 0 (vp2): dsp_ctrl 0x… -> 0x…, cfg_done 0x…` | I | 关表完成 |
| `disp.color: disable skipped on port 1 (vp1): dsp_ctrl 0x…, <口的状态>; nothing written` | I | 不在出帧的口关表：只记不写 |
| `disp.color: install rejected: port 2 is out of range (0..1); nothing written` | W | 端口号越界（装表与关表都会写） |
| `disp.color: event mode switch ok on port 0 (vp2, table on 1, standby 0, installed 1, usable 1, pending 0): reinstall, the port was lit or reprogrammed, the table in use goes back in` | I | 一次时机处置：事件、端口、VP、五个状态字段、处置与原因；同一（端口，原因）只写第一次 |
| `disp.color: event port 1 lit on port 1 (…): nothing, no gamma table is in use on this port` | I | 不动的一行；原因是固定的英文句子 |
| `disp.color: event 7: port 2 is out of range (0..1); nothing written` | W | 事件里的端口号越界 |
| `disp.color: event 9 on port 0: event number out of range; nothing written` | W | 事件号越界 |
| `disp.color: stop device: port 0 table off, port 1 table off (the tables are off before the firmware gets the ports back)` | I | 停止设备的汇总行；写不进去时是 `table off, the write was dropped (port in standby), reinstalled when the port lights` |
| `disp.color: stop device color counts: port 0 installs N, fails N (reasons 0x…), events N (reasons 0x…); port 1 installs N, fails N (reasons 0x…), events N (reasons 0x…); target ramps N and N, stored N, rejected N (reasons 0x…)` | I | 停止设备的颜色计数，排在关表之后 |

## 诊断

`gpudiag disp` 的 `color` 行给出两个口的状态与现场读回：

```
color: LUT_PORT_SEL [13:12] 1; port0 dsp_ctrl bit28 0, bit22 0, table off, installs 0, last 5 (table off); port1 ...
```

显示上下文建好时两个口的 `GammaPortLast` 预置为 5（`table off`）。有上下文但未装过表时 `last` 因此是 5；0 只表示装表成功。

| 字段 | 含义 |
|---|---|
| `LUT_PORT_SEL [13:12]` | 现场读 `LUT_PORT_SEL` 的 `[13:12]`，即最近一次选中的 VP |
| `dsp_ctrl bit28` | 现场读该口 VP 的 `DSP_CTRL` 开表位：1 = 表参与输出 |
| `dsp_ctrl bit22` | 现场读该口 VP 的换表位：1 = 正在换表 |
| `table` | 装表层记的“是否装表”（成功装表后为 `on`，关表或失败后为 `off`） |
| `installs` | 成功装表的次数，饱和到 2047 |
| `last` | 最后一次结果码与其英文名，见下表；上下文建好时为 5（`table off`） |

结果码与名：

| 码 | 名 | 含义 |
|---|---|---|
| 0 | `installed` | 装表成功 |
| 1 | `port number out of range` | 端口号越界 |
| 2 | `port not in the port mask` | 端口不在 `PortMask` 里 |
| 3 | `port is in standby (clone mode)` | 目标口在待机（复制模式的第二个口或读到的 standby 位） |
| 4 | `null argument` | 输出指针为空 |
| 5 | `table off` | 关表完成或表本来就没开 |
| 6 | `GammaLut is 0` | 开关为 0，不装表 |
| 7 | `gamma LUT window not mapped` | Gamma 窗口没映射 |
| 8 | `entry count is not 1024` | 项数或表指针不合格 |
| 9 | `CFG_DONE did not self clear` | 提交位超时 |
| 10 | `DSP_CTRL readback changed other bits` | 提交后核对失败：其它位变化，或 bit28 未留下；具体原因看 `W` 行 |
| 11 | `event number out of range` | 时机判定的事件号越界 |
| 其他 | `unknown` | 未定义的结果码 |

数据在 0xE03 `DISP_STATE` 出参末尾的 Gamma 块（`RKG_DISP_GAMMA_DIAG`，出参偏移 1032，64 字节；结构在 `driver/dispout_diagout.h`，填充是 `driver/dispout_diag.c` 的 `RkgDispGammaStateFill`）：

| 偏移 | 字段 | 内容 |
|---|---|---|
| 0 | `Size` | 64 |
| 4 | `Version` | 1 |
| 8 | `Valid` | 1 = 有显示上下文；0 时其余字段为 0，`color` 行不出现 |
| 12 | `RegsValid` | 1 = 本次查询读了 VOP2 寄存器（适配器在 D0、VOP2 窗口已映射） |
| 16 | `RegsSkipped` | 驱动加载以来因适配器不在 D0 而没读寄存器的查询次数 |
| 20 | `LutPortSel` | `LUT_PORT_SEL` 的 `[13:12]` |
| 24 | `Port[2]` | 每口 20 字节：最后一次结果码、是否装表、装表次数、`DSP_CTRL` bit28、bit22 |

`DSP_CTRL` 两位与 `LUT_PORT_SEL` 在查询时现场读 VOP2，其余取装表层记下的状态。适配器不在 D0 时 VOP2 可能已断电，读出的值没有定义。这时驱动不读寄存器：`RegsValid` 为 0，`color` 行的这几格打 `unread`，第一次写一行 `W escape 0xE03: gamma block: VOP2 registers not read ...`，之后只计数。
