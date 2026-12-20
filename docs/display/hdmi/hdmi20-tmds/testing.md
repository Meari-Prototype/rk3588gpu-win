# HDMI 2.0 高码率：测试

这里写这条链路在电脑上怎么回归、上了开发板用哪个观察手段读哪几格。每一格的含义与取值来源在 [reference.md](reference.md)，出参布局与失败返回在[诊断类 Escape › reference.md](../../../kmd/diagnostics/diag-escapes/reference.md#0xE04%20DISP_LINK)。

## 单元测试（电脑上）

```
pwsh -NoProfile -File test\run-disp.ps1
```

纯函数都进这支主机单测（`dispout_calc.c` 与 `dispout_edid.c` 在 x64 用户态编译运行，`/W4 /WX` 零警告才通过）。本模块相关的十四组：

| 组名 | 判什么 | 用的真实输入 |
|---|---|---|
| `DSP-HDMI-H20 ddc ictrl0` | `I2CM_INTERFACE_CONTROL0`（`0xF4`）的三段取值：从机 `0x50`/`0x54`、字节地址、读/扩展读/写三种操作位，只动 `[19:1]` 里该动的位 | 开发板读到的原值 `0x0007FA00` 与一个其余位全 1 的值；原值出处见 [platform.md › 开发板实测值](platform.md) |
| `DSP-HDMI-H20 link plan` | 链路计划：字符率、码率、要不要扰码、走哪一档时钟比与七种拒因；写 `0x20` 的三个值（`0x02`、`0x03`、`0x00`），16 组入参都不置保留位 | 594 000 / 497 760 / 148 500 / 1 188 000；Pixio 与 Linkr 的链路上限；位深 10 |
| `DSP-HDMI-H20 link write decision` | 这一拍动哪几步（写入决定）：状态乘要不要扰码乘有无 SCDC 乘真实 HPD 逐项，"关 + 不扰码"必须零写入，"未知 + 不扰码 + 没声明 SCDC"也零写入 | 状态三档与三档之外乘四种组合逐项 |
| `DSP-TOP-VIDPN port1 pick` | 第二个口按每条模式自己的时序与刷新率报、Commit 按宽高与刷新率挑 | Pixio 经新入口与旧入口的两份模式表 |
| `DSP-HDMI-H20 port1/0 wiring tables` | 接线后的模式表：开关 `HdmiMaxPixelKhz` = 297 000 时两份真实 EDID 的两个口模式表与接入之前逐条相同 | Pixio 与 Linkr 的 EDID 原始字节 |
| `DSP-HDMI-H20 scdc watch step` | 守护一步走哪一格（跳过 / 只读 / 重写）与连续次数：状态乘在不在出图乘关没关显示器乘健康判定乘连续次数；另有本口时钟关着（跳过、清零）与读数不合规范（只读、加 1） | 健康判定本身不重做，只把 `DSP-HDMI-H20` 的结论输入；连续次数 40 与 84 取自开发板上那段守护 |
| `DSP-HDMI-H20 scdc watch edid gate` | 守护的 EDID 门判：端口 × `FirstPortModeset` × 有没有有效 EDID × 声没声明 SCDC 共 16 格；第一个口读 EDID 时空缓存整拍跳过，不读 EDID 的例外保留；第二个口行为不变 | Linkr 的 256 字节 EDID 无 SCDC、Pixio 的 384 字节 EDID 声明 SCDC，以及 Pixio 换 Linkr 时 EDID 缓存为空的输入（开发板实测） |
| `DSP-HDMI-H20 scdc grace` | 宽限期的起算（进入"开"或"开"下换字符率）、边界（0 / 未起算 / 1999 ms / 2000 ms / 时钟倒退）、宽限期内"没解扰"只读且加次数、宽限期后重写、配置位丢失仍然重写、通道没锁只读、开关为 0 同不设宽限期 | 开发板失败值 `0x03/0x00/0x00`、健康值 `0x03/0x01/0x4f` 与字符率 594 000 |
| `DSP-HDMI-H20 scdc fail level` | 失败行的级别：调用方不接管时每个原因第一次 `E`、之后不写；接管时每个原因都不写 `E`、不置位，诊断位打开时写 `D`；守护的失败不占掉别的调用方的第一条 `E`，反过来也一样；宽限期内 1350 ms 写 `W`，2500 ms 第一次 `E`、第二次 `W`，`ScdcGraceMs` = 0 第一次就 `E`；时钟关着、HPD 低与未定义的取值写 `W`；失败细节的初值；重写入口受理前返回的两条（端口号不是显示口归 `PARAM`，扰码状态不是"开"归 `NOTREADY` 并按关、未知、三档之外分三句原因）与 `Info` 为空时一个字段都不写；守护三拍的起算、动作、连续次数与重写次数 | 开发板上 Pixio 接第一个口、重启 GPU 设备的三拍：读不到（字符率 0、状态"开"）、`0x00/0x00/0x40`、`0x03/0x01/0x4f`，时刻差 1053 ms 与 1033 ms；端口取板上在用的 0、1 与不是显示口的 2，扰码状态取 `RKG_DISP_LINK_STATE_OFF` / `ON` / `UNKNOWN` 与三档之外的取值 |
| `DSP-HDMI-H20 scdc relink` | 恢复阶梯的第二级：纯函数的边界（空指针、HPD 低、第 5 次与第 6 次该重写的拍、3 次上限、第一个口不重建、只读的异常不计、跳过清零、连续健康第 59 与第 60 拍）；再按守护的一拍（健康判定 → 宽限期 → 一步 → 重建判定）走完整序列：一直不报解扰的显示器在第 7 拍转为重建、600 拍里正好 3 次、单拍健康不复位；正常开机只重写一次、没有重建；重建后持续健康 60 拍或口被关掉再点亮，下一段异常重新有 3 次 | 开发板实测的两组 SCDC 读数序列：出问题的那次开机（宽限期内 `0x03/0x00/0x00`、HPD 低、`0x00/0x00/0x4f`、其后 `0x03/0x00/0x4f`，40.12 s 与 423.07 s 各一拍 `0x03/0x01/0x4f`，约每 19 s 一次 HPD 低；前 20 拍按日志里的 `healthy again after 10 beat(s) … rewrites 9` 与 `streak 7 unchanged` 核对拍序）；同一包三次正常开机（`0x00/0x01/0x4f` 或 `0x00/0x00/0x40` 之后一拍健康，另一轮约 212 s 处的 `0x01/0x01/0x4f`） |
| `DSP-HDMI-H20 hpd test switches` | 测试开关：HPD 掩码对原始电平 0/1 乘五种掩码乘两个口，`bit9` 的上升沿四格，`EdidTestPort1` 的受理 | 真实 EDID 与开发板电平取值 |
| `DSP-HDMI-H20 hdmi20 rework` | 读到的字节合不合规范（26 个读数）与守护按开发板旧字节的处置；写 `0x20` 的取值与读数无关；端口 1 关停表里关链路排在撤回 VP1 之前；扰码初值按回退开关；第一次 1080p60 点亮在 Pixio 与 Linkr 上的写入决定；恢复时 VP1 仍点着先走关停表；时钟关着时守护跳过；0xE04 现场读的前提（`RkgDispCalcScdcErrSkip`）两个输入四种组合与三档名表：口关着整段不做且不看时钟，口点着而时钟没全开也不做；`0x50`～`0x55` 的拆解（`RkgDispCalcScdcErrCounts`）按 15 位计数：`0x88/0x00` = `0x800`、`0xFF/0xFF` = `0x7FFF`、有效位为 0 时报无效、出参为空时拒绝 | 错误计数六个字节开发板上还没有读到过，取边界值（高字节 `0x88`、`0xFF`、`0x7F`、`0xC5`）；开发板旧字节 `0x90`、`0x4f`、`0x00`；Pixio EDID 末字节 `0x90`；开发板 `SOC_STATUS1` 的 `0x1dff2240` 与 `0x00df2240`；`DSP_IF_EN` 的 `0x00060028`；单口时段的 `lit 0` 与那次被拒查询读到的 `cmu_status 0x0000026a`（三路都关）、出图时的 `0x00000255`；Pixio 与 Linkr 两份真实 EDID |
| `DSP-HDMI-H20 port 0 write-back link order` | 第一个口整组写回的链路步骤表（`RkgDispCalcPort0WbSteps`）：写回之后的固件时序不要扰码、状态"开"时第一步关链路，之后才恢复视频端口与 PHY，最后设链路且判零写入；状态"关"、"未知"而不声明 SCDC 时与改前相同；"未知"与枚举之外的取值而声明 SCDC 时同"开"；固件 4K60 不先关；保持当前模式只有恢复；计划不可用时没有链路一步；上限与空出参；两个口的关停表逐项不变 | 开发板实测：Pixio 接第一个口、4K60 下重启 GPU 设备，按快照写回 148 500 kHz，写回之前 `scramb_config0 last wrote 0x1, state on`，写回之前 `cmu_status 0x255`、之后 `0x25a`；Pixio 与 Linkr 两份 EDID；扰码状态三档、`RKG_DISP_LINK_STATE_COUNT` 与 `0xFFFFFFFF` |
| `DSP-MON-MPWR power steps` | 显示器电源的步骤表：端口 1 关停五步以关链路开头；带 `F_LIT` 的端口 1 恢复先走关停五步再核对（9 步，正好是 `RKG_DISP_PWR_STEP_MAX`）；64 种端口、标志、方向组合里关停表没有点亮类的步、恢复表除前缀外没有撤回类的步 | 步骤表本身 |

诊断出口这一侧另经离线脚本回归与 ABI 核对（`pwsh -NoProfile -File tools\check-abi.ps1`）覆盖两项：

- 第 209 条：拿一份按 `driver\rk3588gpu_wddm.h` 的 `rkgpu_disp_link` 逐字段偏移造的 272 字节模拟出参，输入 `gpudiag.ps1` 的 `link` 真函数，逐字段核对打印出来的每一格。两份真实 EDID 应有的读数钉在期望里：端口 0 是开发板上那台 Linkr（`link_max_khz 340000`、`link_why 0` = 没有能力块），端口 1 是 Pixio（`600000`、`link_why 2` = 论坛块）；端口 0 的 `scramb_last`、`scdc20`、`reg_age_ms` 按驱动里"这个口从没被守护过"的真实形状填 `none`/`unread`（两个口的 `ScrambLast` 与 `TmdsConfig` 初值就是标记值、守护只运行在端口 1）。再核三组变体：错误计数四格都填 `0xFFFFFFFF` 时端口 1 写 `unread`、端口 0 写 `n/a`；扰码状态的"未知"档与九个非 `none` 的拒因码逐个输入一遍，每个都按码表的字面量核对（落到数字作为最后的处理就判错）；出参少 1 字节与版本号被改成 2 两种情况都回错并置退出码 2、不打印半截；最后核对脚本的字段顺序与头文件逐项一致。
- 第 210 条：把门判的字面量钉住——函数体的三格与条件、注释里的 8 组真值表（只有"出图 + 声明 SCDC + 真实 HPD 高"读）、`0x50`～`0x55` 的位取（有效位 `0x80`、计数 = 高字节低三位左移 8 位再并低字节）、起始偏移 `0x50` 与长度 6；并核对整个 `driver\` 里定义一处、原型一处、调用点只有 `dispout_mode.c` 一处，端口 0 不会有 SCDC 读事务，`RkgDispLinkQuery` 与 `RkgDispLinkQueryVpTiming` 两个函数体里不出现 `VP INT_CLR`（范围收在这两个函数体，整个文件钉住会在别处合法用到时误报）。

这两条用的都是电脑上的模拟出参，不代表开发板上读到过这些取值。

## 编译

```
pwsh -NoProfile -File tools\build.ps1 -VulkanPkg <vulkan 包> -UmdDll <arm64 umd> -UmdX64Dll <x64 umd> -UmdX86Dll <x86 umd>
```

结果：`SELFTEST: PASS`，两个内核变体各 `0 errors, 0 warnings`。这一支还同时核 0xE04 的布局：`gpudiag.ps1` 的 `selftest -EmitC` 为 `rkgpu_disp_link` 逐字段生成 `C_ASSERT`（大小 272、`ScdcErrLane0` 在 240、`DeepPack` 在 256、`DeepTmdsKhz` 在 264），编不过就是脚本的布局与共享头不一致。

## 开发板测试：用 `gpudiag link` 读

```
pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 link
```

管理级 + Level 2（要带 `hDevice`、设备由 elevated 管理员进程创建、置 `HardwareAccess`）。一次 `link` 最多发一笔 DDC 事务（现场读端口 1 显示器的 `0x50`～`0x55`）；口点着时另读一次控制器的 `CMU_STATUS`（`0xB0`）判三路时钟，口关着时控制器窗不映射、DDC 一笔不发。故障总线上这一笔最坏多等约 2 s，加上排在点亮与守护重写那两把锁后面的时间，上界是十秒量级（判据第 11 步那种隔 10 s 运行两次的用法，运行完再记下一次）；这一笔发不发的门判与读不到时的行为写在 [reference.md › 现场读错误计数：门判、一笔、一个预算](reference.md#现场读错误计数：门判、一笔、一个预算)。

| 板上第几步 | 读哪几格 | 期望 |
|---|---|---|
| 第 1 步（装包重启一次，缺省 1080p60） | 两个口的 `lane`、`scrambler`、`scramb_last`；端口 1 的 `scdc_present` | 两个口都是 `lane 1/10`、`scrambler off`；端口 1 `scdc_present yes`（Pixio 在论坛块里声明 SCDC）。`writes`/`fails` 都是 0：低码率那一拍走零写入 |
| 第 1 步 | 端口 1 的 `err_lanes` 与 `err_age_ms` | 三格读到的是数字（不是 `unread`）、`err_age_ms 0`：这一拍三格门判都成立，查询真的发了一笔读。端口 0 恒 `err_lanes n/a` |
| 第 2 步（换到 3840×2160@60） | 端口 1 的 `char_khz`、`lane`、`scrambler`、`scramb_last`、`scdc20`、`scdc21`、`scdc40`、`vp_total`、`clk_src109`、`link_max_khz` | `char_khz 594000`、`lane 1/40`、`scrambler on`、`scramb_last 1`、`scdc20 0x03`、`scdc21` 的 bit0 = 1、`scdc40` 低 4 位 = `0xF`（时钟检测到 + 三条通道锁定）、`vp_total 4400x2250`、`clk_src109 2`、`link_max_khz 600000`。日志里同一拍有端口 1 的 `disp.hdmi: port 1 link set:` 一行，与本行的数对得上 |
| 第 3 步（3840×2160@50、2560×1440@120、1920×1080@60，再回 4K60） | 端口 1 的 `scrambler`、`scramb_last`、`scdc20`、`scdc40`、`char_khz`、`pixel_khz` | 前两个高码率：`scrambler on` 且 `scdc40` 低 4 位 = `0xF`；1080p60：`scrambler off`、`scramb_last 0`、`scdc20 0x00`，且 `pixel_khz` 是 148500 那一条而不是 297000 |
| 第 11 步（4K60 下运行 `vkswap -show` 的探查，隔 10 s 运行两次 `link`） | 端口 1 的 `int_raw` 的 `post_buf_empty` 与 `err_lanes` 三格、`err_age_ms` | 记两次原文对比。**这两次比对 `int_raw` 只能判"有没有出现过欠载"**：那一位是锁存的事件位，本驱动开中断之后没有人再清它，第一次欠载以后两次都会读得到置位（口径见 [reference.md › `int_raw` 只读不清的原因](reference.md)）；要数这 10 s 里欠了几次看中断计数（同一台机器上运行 `gpudiag disp` 的 `IsrCount` 前后差）。`err_lanes` 三条计数是现场读显示器自己的计数，两次之间变大说明这段时间线上有新字符错误（线缆/信号完整性），不变说明没有；三条都是 `0x7fff` 时是 15 位计数满了，看不出再加多少。`err_age_ms` 每次都是 0 才说明这两笔现场读都成了；出现 `unread` 或年龄变大要连着驱动日志里的 `disp.ddc: scdc read: port 1 offset 0x50` 那行一起看 |

其余几步（关显示器、模拟重新上电、模拟插拔、换 EDID、设备重启、休眠恢复）都以"端口 1 回到第 2 步那一行的读数、`restores` 或 `writes` 按该步的预期加"判。

### 宽限期

- 缺省 `ScdcGraceMs` = 2000，冷开机第一次给 Pixio 提交 4K60 后：宽限期内只有 `D disp.hpd: ... sink is not descrambling yet, <剩余> of 2000 ms of grace left ...` 行，没有 `W ... -> rewrite the sink tmds config`；第 2 秒那一拍仍没报解扰才有 `W` 行。启动日志里有一行 `I disp: ScdcGraceMs 2000 (registry/default): ...`。
- Pixio 冷开机在 4K60 换模式行之后约 1.45 s 仍会掉一次 HPD，这是显示器自身的行为，判据只看掉之前有没有 `W` 行。
- 设 `ScdcGraceMs` = 0 冷开机一次：复现不设宽限期时第一拍的 `W` 行，用来对照；之后删掉这个值。
- 运行中第二个口 1080p → 4K60 → 1080p：宽限期从进入 4K60 那一拍起算，1080p 下状态"关"整拍跳过；`restores` 不因每次换模式增加。
- 宽限期只压住"没解扰"：若日志里是 `tmds config bits lost` 或 `clock or lanes not locked`，即使还在 2000 ms 内也照旧重写/只读（配置位丢失重写，通道没锁只读），这不是宽限期失效。

### 宽限期内的读失败

| 看什么 | 期望 |
|---|---|
| Pixio 接第一个口、复制模式，重启 GPU 设备之后 10 s 内的内核日志 | 没有 `E` 行。守护的第一拍读不到时是一行 `W disp.hpd: scdc watch port 0: cannot read the sink scdc (…): offset 0x20 count 0x1 failed: byte failed after retries (timeout / nack), timeouts <n> nacks <n>, <剩余> of 2000 ms of grace left, streak 1 -> read only`；显示器清掉配置位时随后是 `tmds config bits lost … -> rewrite the sink tmds config` 与 `healthy again after <n> beat(s)`；第一个口回到 3840×2160 出图 |
| 宽限期外的真实失败（未安排上板） | 比失败晚约 1 s，守护写一条 `E`，行尾 `(first time outside the grace for this port and reason; the hpd stayed high for one beat after the failure)`，没有对应的 `E disp.ddc: scdc read` 行；同一原因之后只有 `W` |
| 第一个口在 3840×2160 下拔线一次（操作者在场） | 拔线之后的内核日志没有 `E` 行。守护在 HPD 变低之前读写不成时，约 1 s 后有一行 `I disp.hpd: scdc watch port 0: rewrite failed (…) … (one line per reason; the hpd went low within one beat after the failure: …)` 或 `I … cannot read the sink scdc …`；随后照旧是 `W … hpd is low, this beat is skipped` 与 `hdmi0 status change: … -> connected 0 (child 0)` |

### 链路重建

恢复阶梯第二级的开发板判读（第二个口接 Pixio，3840×2160@60）。判读只用日志与 `gpudiag link`，不需要插拔线缆；Pixio 的画面持续保持，请操作者看一次即可。

| 看什么 | 期望 |
|---|---|
| 正常开机三次，每次点亮 4K60 之后 120 s 内：`gpudiag link` 端口 1 的 `restores` 与日志 | `restores` 不超过 2；日志里没有 `link rebuild` 字样；Pixio 显示桌面 |
| 复现到"一直不报解扰"的循环时（日志里 `sink is not descrambling` 之后约每 19 s 一次 `edid re-read after the ignored … pulse`） | 60 s 内出现 `scdc watch port 1: still … after 5 rewrite(s) … -> link rebuild 1 of 3`，其后是 `disp.power: port 1 off step …` 五步与 `port 1 on step …` 四步都 done，再一行 `link rebuild 1 of 3 done in <ms> ms`；之后出现 `healthy again after <n> beat(s) (…, link rebuilds <n>)`，`gpudiag link` 端口 1 读到 `scdc21 0x01`、`restores` 不再每秒增加；Pixio 回到桌面 |
| 重建三次仍没恢复时 | 一行 `the rebuild limit is reached`，之后只有重写，没有第四次 `link rebuild` |
| 没有复现循环时 | 第二行记"未复现"；第一行仍按期望判 |

### 读回、关输出与模拟恢复的判读

SCDC 读回、关输出顺序与模拟恢复三处的开发板判读（复制模式开机，Linkr 接第一个口、Pixio 接第二个口）：

| 看什么 | 期望 |
|---|---|
| 4K60 下端口 1 的 `sink_ver`、`scdc21`、`scdc40`、`restores` | `sink_ver` 在两次重启 GPU 设备前后相同（Pixio 应为 1）；`scdc21` bit0 = 1；`scdc40` 低 4 位 = `0xF`；隔 10 s 两次读 `restores` 不变（守护不再每秒重写） |
| 关显示器、模拟拔线、切复制、重启设备四条路径的内核日志 | 没有 `cmu_status has clock off bits` 行；`port 1 off: link off, ...` 之前有一行 `disp.hdmi: port 1 link off: ...` 或 `link set: scrambler off ...`，其中 `scdc tmds_config <读数> -> 0x00`（清了显示器的 `0x20`） |
| 驱动重启（第 7、9 步）之后 60 s | 端口 1 没有 `hdmi1 status change`：接上读到 EDID 之后有一行 `port 1 link set: ... scdc tmds_config ... -> 0x00, ... state off` |
| Pixio 接第一个口、复制模式 4K60，重启 GPU 设备（停止设备把第一个口交还固件的 1080p） | `port 0 restore (stop)` 各行之前先有一行 `disp.mode: port 0 restore (stop): write-back steps 3: [link off] [restore vp2 and phy0] [link set] (write timing 1, applied mode <0|1>, link plan ok 1 scramble 0, scrambler state on, scdc declared 1)`，实际次序以这一行为准，与下面各行的先后一致；随后依次有 `disp.mode: port 0 restore (stop): link off first: scrambler state on …` 与 `disp.hdmi: port 0 link off: … scdc tmds_config <读数> -> 0x00, scramb_config0 wrote 0, state off`；恢复之后一行 `port 0 link set: … scrambler state is already off: nothing written`；没有 `E disp.hdmi: port 0 link: cmu_status has clock off bits` 行。停止到再启动之间（或交还后停在 Basic Display 时）Pixio 显示固件画面，不是无信号 |
| 4K60 下 `kmtprobe dispresume` | 末行 `RESULT pass=<n> fail=0 skip=0 exit=0`、`ports lit=0x3 wanted=0x3`；`disp.power: port 1 on step 1/9 link off` 起九步都 done；没有 `E disp.ddc: scdc read ... refused: cmu_status` 行 |
| 读回的成因（可选，诊断位） | 按 [platform.md › 软复位之后的第一笔](platform.md#软复位之后的第一笔) 末尾的四步设 `HdmiTestMask` 的 bit10、bit11，看 `disp.ddc: scdc diag` 行 |

## 读不到时的判读边界

- `reg_age_ms` 大 = 守护那三项（`0x20`/`0x21`/`0x40`）很久没读了；它不是错误计数那笔的新鲜度，后者看 `err_age_ms`。
- `err_lanes` 里某一条是 `unread` 而另两条是数字：那一次现场读成功了，但显示器把这一条通道标成无效（高字节 bit7 = 0）。
- 第二个口关着（`lit off`，例如单口拓扑移走目标 1 之后）或 hdmi1 三路时钟没全开时，`err_lanes` 三格与 `err_age_ms` 都是 `unread`，驱动日志有一行 `disp.mode: link query: port 1 scdc error counters not read: ...`（同一原因只写第一次），没有 `disp.ddc:` 的 `E` 行。`lit off` 加这一组 `unread` 就是"没有读：口关着"的完整读法；`gpudiag link` 的输出文字不变。
- 端口 0 的 `clk_src109` 与 `err_lanes` 恒 `n/a`：查询在第一个口不发 DDC 事务、不访问 hdmi0 控制器窗（端口 0 的 VP2 时序、`DSP_CTRL` 与 `INT_RAW` 照读）。
- 查询不改变链路状态：除现场读那一笔走的 SCDC 入口自己的 I2CM 初始化与收尾（与守护、读 EDID 同一口径）之外不写寄存器，因此运行 `link` 不会改变画面，也不会清掉欠载位。

## 第一个口

第一个口用同一套执行入口，回归分两层：

- 电脑上：白名单 `0x0FC` 与 `0x960` 只写、按快照时钟的扰码初状态（148 500 / 594 000 / 0 三档）、SCDC 守护的放行（`FirstPortModeset` 乘 `Port0ScdcWatch` 乘扰码状态逐项）都在 `DSP-HDMI-P0SW port0 scdc watch` 组里；EDID 门判的 16 格与 Pixio 换 Linkr 的实际输入在 `DSP-HDMI-H20 scdc watch edid gate` 组里。第一个口自身的测试见 [第一个口的模式切换 › testing.md](../port0-mode-switch/testing.md)。
- 开发板上（只验不回退）：判据是第一个口零新增的 hdmi0 寄存器写与 DDC 访问。两档各靠一条拦下：`FirstPortModeset` = 0 时换模式入口与整组写回都在第一行按开关返回，这一路一笔 hdmi0 高位偏移都不写；开关为 1（驱动缺省就是 1，开发板上最近一次也是 1）时这两路都进链路设置，而 Linkr 接第一个口时快照与模式字符率都 ≤ 148 500 kHz、扰码状态是"关"，链路步骤判为零写入，在映射控制器窗之前就返回——日志里那一行 `disp.hdmi: port 0 link set: … nothing written` 是零写入的结论行，不是一次寄存器访问。守护那一拍两档都运行，扰码状态"关"时整拍跳过，对第一个口一次 DDC 事务都不发，hdmi0 的写入序列与起点逐笔相同，`gpudiag link` 端口 0 读到的仍是 `scrambler off`、`scramb_last none`（开发板实测）。
- 第一个口真按高码率点亮与守护的路径（固件把第一个口点成 4K60、或 `FirstPortModeset` = 1 换到 4K60）在本板验不了：Linkr 最高 1080p60、没有 HDMI 论坛能力块，要对调一次线缆才能验。
- 开发板换显示器判据：Pixio 接第一个口开机并由固件点成 4K60，不先切 1080p，直接拔下 Pixio、接上 Linkr。从拔下 Pixio 到 Linkr 的 EDID 读入之间，第一个口没有 `disp.hpd: scdc watch port 0` 行，也没有任何 SCDC 事务；Linkr 的 256 字节 EDID 读入后仍不访问 SCDC。系统提交 1080p 后 Linkr 截图是桌面，第二个口的守护行为不变。`FirstPortModeset` = 0 的保留例外不能用 Linkr 验，要用固件 4K60 的 Pixio 验配置位丢失后的恢复。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-HDMI-H20[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行列本模块自己的三个文件（README“代码位置”）。纯函数所在的 `driver/dispout_calc.c` 与写回本体所在的 `driver/dispout_mode.c` 同时属于别的显示模块，不写进 `源码` 行；判据文件的 `Paths` 另列了 `driver/dispout_mode.c`，改动时要重跑本模块的切片。

`port0-linkoff` 判上面“读回、关输出与模拟恢复的判读”一表里第一个口接 4K60 显示器重启 GPU 设备那一行，重启三次。期望由读数推出：第一个口的目标号与 GDI 名取 `display-route.ps1` 的 `ROUTE` 行；固件时序取内核日志文件里最后一次驱动加载之后的 `target 0 timing (VP2 readback)` 行，像素时钟超过 340 000 kHz 时固件自己就要扰码、写回不关链路，判 `INVALID`；要扰码的模式取这台显示器模式表里有效像素率不低于 3840 × 2160 × 50 的逐行模式中最小的一个，没有时判 `INVALID`，换过去之后 `gpudiag link` 读不到 `scrambler on` 时同样判 `INVALID`。每次重启之前把第一个口换到这个模式（不保存），每次重启的内核日志判：

- `write-back steps 3: [link off] [restore vp2 and phy0] [link set] (write timing 1, …, link plan ok 1 scramble 0, scrambler state on, scdc declared 1)`；
- `link off first: scrambler state on, the write-back timing <固件像素时钟> khz …`；
- `disp.hdmi: port 0 link off: … scramb_config0 wrote 0, state off`，排在写回计数行之前；
- 没有 `cmu_status has clock off bits` 与 `link off: cmu_status 0x…` 行。

每次重启之后第一个口能再换回那个模式并读到 `scrambler on` 与这个模式的宽高；末步换回开始时的时序（不保存）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_ddc.c`、`gpu-win:driver/dispout_hdmiqp.c`、`gpu-win:driver/dispout_hdmiqp.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `linkoff` | 切片 | `DSP-HDMI-H20:port0-linkoff` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 无（只运行电脑回归与正式构建，未上板） | 电脑回归全过：`hosttest_disp: 1767 ok, 0 FAIL`、`edid_test: 1248 checks, 0 failures`、`hosttest_core: 1237 ok, 0 FAIL`、工具自测 210 条全过；正式构建 `SELFTEST: PASS`、两个变体 0 错误 0 警告。0xE04 出参与 `gpudiag link` 的每一格读数都是电脑上的模拟出参：按头文件偏移造一份 272 字节缓冲输入打印函数，不代表板上读到过 |
| 2026-10-29 | 0.0.1029.17（4K60 判据第 2～13 步） | 链路与回退开关通过：4K60、4K50、1440p120、1080p60 都点得亮，`HdmiMaxPixelKhz` = 297000 时没有 4K。三处问题：SCDC 单字节读回是上一次 DDC 读的旧字节；四条关输出路径在撤回 VP1 之后才关链路、时钟守卫不放行；4K60 下模拟恢复第二个口点不亮 |
| 2026-10-29 | 无（只运行电脑回归与正式构建） | `hosttest_disp: 1891 ok, 0 FAIL`（`DSP-HDMI-H20 hdmi20 rework` 49 条）、`hosttest_core: 2511 ok, 0 FAIL`、`edid_test: 1248 checks, 0 failures`；正式构建 `SELFTEST: PASS`、两个变体 0 错误 0 警告。上面"读回、关输出与模拟恢复的判读"一表没有开发板记录 |
| 2026-10-30 | 0.0.1030.1139（宽限期） | 缺省冷开机三次：点亮后约 0.6 s 一行 `D ... 2000 of 2000 ms of grace left ... nothing written`，没有重写；Pixio 仍在换模式行之后约 1.45 s 掉一次 HPD、0.55 s 后接回。`ScdcGraceMs` = 0：第一拍 `W` 行重写，掉 HPD 的时刻相同，判为显示器自身行为。运行中第二个口 1080p → 4K60 → 1080p 没有重写、没有掉 HPD |
| 2026-11-01 | 0.0.1101.1652（未上板） | `hosttest_disp: 2349 ok, 0 FAIL`（`DSP-HDMI-H20 scdc watch edid gate` 19 条）、`edid_test: 1287 checks, 0 failures`、`hosttest_core: 3827 ok, 0 FAIL`；正式构建 `SELFTEST: PASS`，两个变体 0 错误 0 警告。第一个口读 EDID 时的空缓存跳过、不读 EDID 的例外与第二个口行为不变只经主机真值表核对，开发板判据未执行 |
| 2026-11-24 | 无（只运行电脑回归与正式构建，未上板） | 第一个口交还时先关链路：`hosttest_disp: 5325 ok, 0 FAIL`（`DSP-HDMI-H20 port 0 write-back link order` 10 条）；两个内核变体 0 错误 0 警告。上面"读回、关输出与模拟恢复的判读"一表中 Pixio 接第一个口重启 GPU 设备那一行没有开发板记录 |
| 2026-11-01 | 0.0.1101.2011 | 第一个口的守护：平常接法下重启 GPU 设备、重启开发板，第一个口没有守护行与 SCDC 事务，第二个口照旧。Pixio 在第一个口开机（固件 4K60）时守护重写一次配置位后恢复健康。带 4K 扰码直接换成 Linkr：拔下后约 2 秒内有一次 SCDC 读因 HPD 低被拒，判为断开到读到 Linkr 的 EDID 之间守护整拍跳过，Linkr 没有收到 SCDC 写入，系统提交 1080p 后是桌面 |

| 2026-11-14 | 无（只运行电脑回归与正式构建，未上板） | 恢复阶梯第二级：`hosttest_disp: 4177 ok, 0 FAIL`（`DSP-HDMI-H20 scdc relink` 28 条，按开发板两组读数序列核对）；ARM64 Release 两个内核变体增量构建 0 错误 0 警告。"链路重建"一表没有开发板记录 |
| 2026-11-14 | 30.0.1114.155 | 正常开机三次：每次开机后 120 秒，第二个口 4K60 的 `restores` 为 1、2、1，`scdc21 0x01`，没有 `link rebuild <n> of <n>` 行；Pixio 上是桌面。一次开机里始终解不了扰的循环没有复现，链路重建一级未在开发板上触发。 |
| 2026-11-25 | 30.0.1125.1200 | 未运行：复制模式下重启 GPU 设备三次、核对第一个口停机一侧的 `link off` 与 3840×2160 重新点亮，每次整屏黑亮，需要人在场 |

- 0xE04 的现场读、`int_raw` 与错误计数在板上的取值，以及"读回、关输出与模拟恢复的判读"一表，后续驱动包上板后补。
