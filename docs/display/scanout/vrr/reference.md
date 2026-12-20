# 可变刷新率的参考

本文件写注册表开关、日志行原文、计数器、常量与原因码。

## 注册表开关

服务键 `Parameters`，类型 `REG_DWORD`。

| 名称 | 取值 | 缺省 | 生效时机 |
|---|---|---|---|
| `Vrr` | 0 / 1 | 1（INF 写入 1，不覆盖已有值；不设或读不出时按 1） | `DriverEntry` 读一次；改了要重载驱动 |

- 只认 0 与 1。其它取值按 0 处理，并写一行 W，写明取值与"改了要重载驱动"。
- 为 1 或不设时写一行 I，写明报告 `VariableRefresh`、DP 链路置 DPCD `0x107` 的 bit7。
- 写 0 时写一行 I，能力位恒 0，DPCD `0x107` 的 bit7 恒 0，翻页与中断不经过引擎，不写能力行也不写模式行。三个用户态驱动的呈现时长回答仍按[呈现时长](../present-duration/reference.md#日志行)的各条走，回答都是 0/0。

## 日志行

| 行 | 级别 | 含义 |
|---|---|---|
| `disp.vrr: switch 1 from Parameters\Vrr: VariableRefresh is reported for capable targets and DP links enable MSA timing parameter ignore (reload the driver after changing it)` | I | 开关读到 1 |
| `disp.vrr: switch 1 (default): VariableRefresh is reported for capable targets and DP links enable MSA timing parameter ignore (reload the driver after changing it)` | I | 开关未设，按缺省 1 处理（键打不开时括号里带状态码） |
| `disp.vrr: switch 0 from Parameters\Vrr: VariableRefresh is not reported and DPCD 0x107 bit7 stays 0 (reload the driver after changing it)` | I | 开关显式写 0 关闭 |
| `disp.vrr: Parameters\Vrr read failed (0x<状态>) -> treated as 1 (VariableRefresh is reported for capable targets and DP links enable MSA timing parameter ignore; reload the driver after changing it)` | W | 值读不出来（例如类型不是 `REG_DWORD`），按缺省 1 处理 |
| `disp.vrr: switch <值> from Parameters\Vrr is not 0 or 1 -> treated as 0 (VariableRefresh is not reported and DPCD 0x107 bit7 stays 0; reload the driver after changing it)` | W | 开关取值不合法，按 0 处理；只写一次 |
| `disp.vrr: target <t> variable refresh <capable\|not capable>: <reason> (link <hdmi\|dp>, msa ignore <0\|1>, edid <v>.<rv> continuous <0\|1>, range <lo>-<hi> Hz flags 0x<f>, hf-vsdb vrr <min>-<max>)` | I | 本目标的能力结论与依据；开关为 1、每目标第一次与结论变化时写一行 |
| `disp.vrr: port <p> nominal timing <h>x<v> (pclk <k> khz, vtotal <n> lines, vs end <e>, active <a>-<b>, max <m> lines): <why>` | I | 记下名义时序与最长帧；时序变化时才写。`<why>` 是 `link range`、`the link is not variable refresh capable`、`the mode is above the link range, variable refresh is off for this timing` 或 `nominal timing unavailable` |
| `disp.vrr: port <p> mode <nominal\|variable\|fixed> (vtotal <v>, nominal <n>, max <m>, reason <why>)` | I | 模式变化；由 DPC 写，`<why>` 取 `none`、`no-tearing flip`、`flip without the no-tearing flag`、`vidpn commit` 或 `present duration` |
| `disp.vrr: port <p> reset at <timeout recovery\|stop handback\|device stop>: mode nominal, <the next frame start writes the nominal total\|the timing is stale until the next mode commit>` | I | 清空点；每口每种原因第一次写一行 |
| `disp.vrr: port <p>: nominal timing unavailable (pclk <k> khz, htotal <h>, vtotal <v>, limit 8191 lines): the engine keeps writing nothing until the next mode commit` | W | 提交成功但算不出可用的时序；每口第一次写一行 |
| `disp.vrr: port <p> has no applied mode: the engine stays nominal and writes nothing` | I | 记名义时序时本口没有生效的模式（口关着、DP 没有出图）；每口第一次写一行 |
| `disp.vrr: counts port <p>: notear <n>, wrote nominal <n>, wrote line+guard <n>, no write <n>, fixed <n>, vcnt retries <n>, stale skips <n>` | I | 停设备时每口一行计数 |

- `port` 后是目标号：0 = 第一个 HDMI 口、1 = 第二个 HDMI 口、2 = DP 目标。
- `notear` 只在不撕裂立即翻页写入了当前帧时加 1，不论写入的是名义值、当前行加保护行数还是判定为不写。

## 计数器

计数器在 `RKG_DISP_VRR_PORT` 里，每目标一份。写方都在中断同步里（ISR 或与 ISR 串行的翻页路径），停设备时只读。

| 字段 | 含义 |
|---|---|
| `CntNoTear` | 带不撕裂位、本口可拉长的翻页笔数 |
| `CntWroteNominal` | 写了名义总行数的次数 |
| `CntWroteLineGuard` | 写了"当前行 + 保护行数"的次数 |
| `CntNoWrite` | 判定为不写的次数，含范围不成立与"已在最长帧"两种 |
| `CntFixed` | 固定模式下帧开始写入的次数 |
| `CntVcntRetries` | 读当前行时连读不成立的次数 |
| `CntStaleSkips` | 因"过期"位而没有写的次数 |

## 常量

| 名称 | 值 | 用途 |
|---|---|---|
| `RKG_VRR_GUARD_LINES` | 8 | 写入值与当前行之间至少留的行数 |
| `RKG_VRR_VTOTAL_LIMIT` | 8191 | `dsp_vtotal` 的 13 位上限 |
| `RKG_VRR_MIN_SPAN_HZ` | 10 | 链路范围的最低与最高频率至少要差这么多，才算支持可变刷新率 |
| `RKG_DISP_VRR_TARGETS` | 3 | 引擎的端口数，索引即目标号 |

寄存器位的取值：

| 名称 | 值 | 含义 |
|---|---|---|
| `RKG_VRR_VTOTAL_SHIFT` | 16 | 总行数在写值的 `[28:16]` |
| `RKG_VRR_VTOTAL_IMD` | `0x8000` | bit15 置 1 时立即生效 |
| `RKG_VRR_VS_END_MASK` | `0x1FFF` | 场同步结束行在 `[12:0]` |
| `RKG_VRR_VCNT_MASK` | `0x1FFF` | 当前行的 13 位掩码 |
| `RKG_VRR_PLANE_ENABLED` | `0x1` | 平面开着 |
| `RKG_VRR_PLANE_NO_TEAR` | `0x20` | 不撕裂立即翻页 |

## 原因码

能力判定与 EDID 判读共用一套原因码，日志里写英文名。

| 码 | 名字 | 条件 |
|---|---|---|
| 0 | `ok` | 成立 |
| 1 | `switch off` | 开关不是 1 |
| 2 | `no edid` | 没有 EDID 缓存 |
| 3 | `hdmi vrr not implemented` | HDMI 口 |
| 4 | `no msa timing ignore` | DPCD `0x007` 的 bit6 为 0 |
| 5 | `edid below 1.4` | EDID 版本低于 1.4 |
| 6 | `no continuous frequency` | 特征字节 bit0 为 0 |
| 7 | `no range descriptor` | 没有范围描述符 |
| 8 | `range descriptor is not limits-only` | 标志字节不是 `0x01` |
| 9 | `range too narrow` | 最高减最低不大于 10 Hz |
| 10 | `edid too short` | EDID 不足 128 字节 |
