# 多平面完成上报的测试

本文件列完成上报的主机单测与开发板判据。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `SELFTEST-DISP: PASS`，`hosttest_disp` 0 FAIL。本模块的用例分八组：类型判据在 `hosttest_disp` 的
`DSP-MPO-VSYNC mpo flip done` 一组，整笔生效的判据在 `DSP-SCAN-FLIP flip per port` 一组，一笔提交的记账与通知的平面项在 `hosttest_mpo` 的
`DSP-MPO-VSYNC vsync` 一组，写入、发布、帧起点与 DPC 的整段模型在 `DSP-MPO-VSYNC commit` 一组，开着的叠加层与等待行的判据在 `DSP-MPO-VSYNC wait`
一组，关掉的层的编号在 `DSP-MPO-VSYNC close id` 一组，层 0 关着的那一笔在 `DSP-MPO-FLIP desk off` 一组，被拒翻转
记下的编号怎样报出去（改报类型 10、两个图层在同一张通知里、同一份记录再报一次内容不变）在 `DSP-MPO-FLIP refuse` 与
`hosttest_disp` 的 `DSP-SCAN-FLIP flip refuse` 两组。

### 输入

| 输入 | 来源 |
|---|---|
| dwm 的呈现 flags：探查档 `0x100c`，缺省档 `0xc` | 开发板实测 |
| 阻塞的翻页项：图层 0、PresentId 10、段 2 地址 `0xd7409000`；驱动的 `Src[0]` 是 `ScanPa 0xd7409000`、`PendingPa 0` | 蓝屏转储 |
| 模式切换写的扫描地址 `0xd6c20000` | 开发板实测（`source 0 mode switch` 行） |
| 三个缓冲轮转的图层 0 编号与地址：编号 1、2、3，地址 `0xd7409000`、`0xd7bf2000`、`0xd6c20000` | 开发板实测（`plane flip done: layer 0 present id 1, pa 00000000d7409000` 三行） |
| 第一次呈现 31.1 s、第一次超时恢复 33.4 s；转储那次开机共 10 次超时恢复 | 开发板实测；`TDR_RECOVERY_CONTEXT` 的历史表 |
| 撤回叠加窗口后的层 1 记录：全部多平面记录由撤回经中断同步清 0（关输出、桌面解绑、复制模式进出） | `RkgDispMpoPoolDisable` 与 `RkgDispMpoLayerRecordsClear`，`driver/dispout_mpo.c`；主机单测不覆盖这一步，撤回落要硬件 |
| 两屏扩展的接法：源 0 接端口 1（叠加窗口 ESMART0），源 1 接端口 0（叠加窗口 CLUSTER3） | 开发板实测（`flip3 source 0 … port 1 … window ESMART0`、`flip3 source 1 … port 0 … window CLUSTER3`） |
| 源 0 层 1 的编号与地址：19968 在 `0xd9b96000`、1024 在 `0xd9d91000`，三块轮转，因此 19969 在 `0xd9d91000` | 开发板实测（同一包的通过行）；19969 的地址 `[推断]` |
| 层 0 的编号：源 0 是 237，源 1 是 445；源 1 层 1 编号 3 在 `0xd9f8c000` | 开发板实测（同一包两次短探针的通过行） |
| 关层那一笔：源 0（端口 1、ESMART0）层 0 编号 625、地址 `0xd8bc4000`，层 1 `enabled 0`、编号 20013，层 1 之前最后报的是 20012；源 1（端口 0、CLUSTER3）层 0 编号 808、地址 `0xd7409000`，层 1 编号 1334，之前最后是 1333 | 开发板实测（两次超时恢复之前的集合变化行与之后 `gpudiag disp` 的 `mpo vsync` 行） |
| 关层之前层 0 正在扫的编号与地址：源 0 取 624、源 1 取 807，地址取另一块缓冲 | `[推断]`：静止时 dwm 不翻层 0，没有行 |

### `DSP-MPO-VSYNC mpo flip done`

1. 呈现分类：`0x100c` 与 `0xc` 都是翻页类。
2. 转储那一刻（报告了多平面叠加、现在扫编号 10、没有等确认的翻页）：报 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`。
3. 开关 `Mpo` 为 0（不报多平面叠加）：编号为 0、为 10、有第 3 版翻页在等确认，都报 `CRTC_VSYNC`。
4. 报告了多平面叠加时：模式切换之后报 `CRTC_VSYNC`；等确认的是普通翻页时报 `CRTC_VSYNC`；下一张第 3 版翻页在等确认时
   仍按现在扫的编号报；编号 1 与 `UINT64_MAX` 按编号报；能力位 `0xFFFFFFFF` 按开着算。
5. 按驱动的顺序走一遍第一帧：模式切换 → 第 3 版翻页交来、未生效 → ISR 确认。前两步报 `CRTC_VSYNC`，
   第三步按编号 10 报，正是转储里翻页项等的编号。
6. 探查档的自退出（属[能力与配置核对](../caps-check/README.md)，同组核对）。

关着的目标代报只取已生效的一笔，没有单独挑编号的函数；需要确认的口为 0 时整笔生效的判据在 `DSP-SCAN-FLIP flip per port`
（`RkgDispCalcFlipConfirmed`：已发布即生效、未发布不生效）与 `DSP-MPO-VSYNC commit`（端口 1 关着时由端口 0 的中断搬源 0
的一笔，层 0 与层 1 同一张通知）。

### `DSP-SCAN-FLIP flip per port`（`hosttest_disp`）

整笔生效的判据 `RkgDispCalcFlipConfirmed`（写组序号与两个口的锁存序号）：复制时两个口都锁存到这一笔才生效，一个口
还在上一笔、或从没锁存过（还在扫描固件帧缓冲）都不生效；扩展与单路径只看本口，另一个口的锁存序号不管；同一缓冲连续
两次呈现、锁存序号还是上一笔时不提前生效；没有需要确认的口、没有待生效的一笔、位图里没有认识的口都不生效；序号
回绕后按有符号差仍对。

### `DSP-MPO-VSYNC vsync`（`hosttest_mpo`）

1. 记账：平面数 1 时待生效的一笔只有层 0；平面数 2 时两层在同一笔、整笔合进已生效的一笔；之后只提层 1 的一笔不动
   层 0；同一层在一笔里写两次时后一次为准；同一层在一笔生效之前被提两次的判定（`RkgDispCalcMpoSetOverwrite`：编号不同才算，
   同一编号、关层不带编号、没在这一笔里的别的层、关着而没编号的层再打开都不算；空指针与越界层号回 0）；空的一笔不改任何层；关窗（编号 0）的一笔生效后这一层去掉。编号与地址取
   板上三个缓冲轮转的 1、2、3 与同一批段地址的低 32 位 `[推断]`。
2. 通知的平面项：平面数 1 仅报图层 0 一项；两平面时报两项，层号 0、1 与 PresentId 跟翻页记下的编号一致；
   编号 0 的层不占一项；项数与层号不越过 `MaxOverlayPlanes`（报 1 时没有层 1，容量 1 时仅报一项，容量 0 时一项也不报）。
3. 适配器没报多平面叠加（`CapsOn` = 0）时没有平面项，调用方照旧报 `CRTC_VSYNC`。

### `DSP-MPO-VSYNC commit`（`hosttest_mpo`）

单测照驱动的接法（`RkgDispMpoPend`、`RkgDispMpoLatch`、`RkgDispIsrSource` 与 `RkgDispVsyncFill`）抄成一个小模型：写点、
发布、帧起点（硬件消费本口 `CFG_DONE`，然后中断）与 DPC，纯函数用驱动的同一份；中断与 DPC 本身在主机上不运行。
板上输入：两屏扩展，源 0 接端口 1、源 1 接端口 0，层 1 的编号 19968、19969 与三块轮转的地址，两个源的层 0 编号 237、445。

1. 写入、未发布：不生效；已发布、本口 `CFG_DONE` 还在（写在帧起点之后）：不生效、不报；帧起点之后：层 0 与层 1 同一张
   通知报出。端口 0 的帧起点只读源 1 的记录。
2. 同一缓冲连续两次呈现（地址相同、编号 19968 → 19969）：19969 那一笔生效之前仍报 19968，之后报 19969。
3. 一个源的提交不动另一个源。平常的关窗（编号 0）生效后这一层不再报。
4. 同一帧两次调用各翻一层：沿用第一次的写组序号，同一个帧起点生效，两层在同一张通知里。
5. 复制：一个口锁存、另一个口没有时不生效；两个口都锁存后生效。
6. 三缓冲轮转 8 帧：每一笔在自己的帧起点之后报出；写在帧起点与中断之间的那两笔晚一帧。
7. 口关着（没有需要确认的口）：写组没发布时不生效；发布之后另一个还在出帧的口的中断把这一笔整笔搬成已生效，层 0 与
   层 1 在同一张通知里；口恢复后下一笔在它自己的帧起点生效。口刚进需要确认的集合、锁存序号还是很久以前的：等它自己的
   帧起点。写组序号回绕：发布序号为 -1 时打标跳过 0 取 1，多等一次发布。
8. 直接记成已生效的判据（`RkgDispCalcMpoRecordDirect`）：口在出帧、源可见时不直接记；源不可见时两个口都直接记；只看本口
   自己的关停状态；传入源的口找不到（端口 2、`0xFFFFFFFF`）时直接记。源 0（端口 1）不可见时层 1 的编号不等帧起点直接进
   已生效的一笔，地址记 0，没有待生效的一笔。
9. 被拒（零写入）的一笔直接合进已生效的一笔，下一张通知报出，地址记 0。

### `DSP-MPO-VSYNC wait`（`hosttest_mpo`）

1. 开着的叠加层（`RkgDispCalcMpoSetOpen`）：已生效的翻页、更新的一次在等、第一次未生效时开着；待生效的是关窗、已生效
   的一笔里这一层关掉时关着（编号仍在报也算关着）；两层都开时 0x3；没有记录时关着；入参为空回 0。
2. 等待行，时刻取板上那一次（开发板实测：探针设备销毁 2329.927528 s，`CollectDbgInfo` 2332.911645 s；收下 19969 的时刻
   2329.920000 s 是推断）：499 ms 不写，500 ms 写一行；到 `CollectDbgInfo` 那一刻已等 2991 ms；同一个编号仅写一次；
   报出过不写；平常每帧报出的编号 10 秒后也不写。
3. 同一源两行至少隔 1 秒：上一行在 0.9 秒前不写，1.0 秒前写。
4. 未记上时刻、钟比收下时刻早、这一层没收过、入参为空：都不写。

### `DSP-MPO-VSYNC close id`（`hosttest_mpo`）

1. 纯函数：关掉的层记成关掉、地址 0；生效后照报它的编号；下一笔没提它时去掉；没有编号的关窗生效即去掉；同一笔里
   先关后开时开着的记录为准；层 0 不记关掉；层号越界与入参为空不改。
2. 板上两次（源 0 接端口 1：层 0 625、关层 20013、之前 20012；源 1 接端口 0：层 0 808、关层 1334、之前 1333），用 DSP-MPO-VSYNC 的
   模型各走一整笔：关窗那一处记编号 0、DDI 入口补上关层编号；帧起点之前仍报旧的两层；帧起点那一张层 0 是这一笔的
   编号、层 1 是关层编号；没有新的一笔时下一张照报；下一笔只提层 0 时层 1 去掉。一个源关层不动另一个源。
3. 层已经关着又来一笔关层（不写关窗）：同一判据，与它自己的层 0 一起报。
4. 探针进出的整段（编号接着 `M19` 的板上那一次 `[推断]`）：层 0 关、层 1 开两笔，层 0 开、层 1 关掉并带编号一笔，
   只有层 0 一笔，层 1 再开一笔，普通翻页关窗一笔；每一笔的层 0 与层 1 逐张核对。
5. 关层那一笔被拒（零写入）：层 0 与关掉的层直接记成已生效，同一张通知报出。

### `DSP-MPO-FLIP desk off`（`hosttest_mpo`）

层 0 列在表里而关着的那一笔，输入是开发板实测的 `-dflip` 一笔（层 0 关、`present id 984`；层 1 开、`present id 19970`）。

1. 归位与写清单：只写 CLUSTER3 与它的混合器，不访问桌面窗口 CLUSTER2 与光标的 ESMART3。
2. 记账：层 1 的编号与 MST、层 0 的 984（没有地址，不记关掉）在同一笔。生效之前通知仍报上一笔的 983；生效之后层 0 984
   与层 1 19970 同一张、类型 10。之后只提叠加层的一笔不去掉层 0。
3. 层 0 关着而这一笔一个寄存器都没写：下一个帧起点照样生效。
4. 拒绝路径从平面表取出层 0 的 984 与层 1 的 19970（层 0 关着时没有段与地址），直接记成已生效，同一张通知报出。

## 开发板判据

在开发板上按下列步骤运行。

1. 不设 `Mpo`：回归 `run-stage2-t4b.ps1` 的结果与改动前的包相同；日志里没有 `plane flip done`。
2. 设 `Mpo` = 2 并重启 GPU 设备：10 分钟内没有 `E tdr: ResetFromTimeout`；Linkr 截图是桌面。
3. 第 2 步的内核日志有多平面翻页与它的完成上报：
   - `disp.irq: source 0 target 0 plane flip done: layer 0 present id <N>, pa <地址>; reported as CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`，
     编号逐行变化，最多 8 行；
   - 之后约每分钟一行 `disp.irq: <N> plane vsync reports so far`，数字在涨。
4. 设 `Mpo` = 1 并运行 `d3d11probe -mpo`（系统真发两个平面）时的完成行多一段：`(2 plane(s): layer 1 present id <M>, report #<K>)`。
   判：`<M>` 等于某一条通过行里层 1 平面的编号（`disp.mpo: flip3 source <N> pass #<n> plane <i>: layer 1 … present id <M>`）；
   探针运行中没有超时恢复；`gpudiag disp` 的 `mpo port<P>` 行 `scanned pa` 是探针缓冲的地址、`present id` 非 0。
5. 探针结束、通过行写出 `overlay layers closed 0x1`（或关平面行）之后 10 秒内没有超时恢复；关层那一张之后完成行不再
   出现 `2 plane(s)`。关掉这一层的翻页要报它带的编号，随同一笔报出（见 [design.md](design.md#关掉的平面的编号)）。
6. 两屏扩展、`DeskCluster` = 3、`Mpo` = 1：第一个显示器静止 10 分钟加探针退出，第二个显示器短测加退出各两次，都没有
   超时恢复。这一条判关掉的层的编号（见 [design.md](design.md#关掉的平面的编号)）。日志里看：
   - 探针启动与退出各有一条 `disp.mpo: flip3 source <N> set #<n> (Mpo 1): overlay layers 0x0 -> 0x1` 与 `0x1 -> 0x0`，
     退出那一条带 `layer 1 closed, close present id <C> pending (reported with the same commit once it takes effect)`，
     平面行里层 1 `enabled 0` 的 `present id` 就是 `<C>`；
   - 全程没有 `disp.mpo: source <N> layer <L> present id <id> was handed over <ms> ms ago and is not reported yet`；
   - 全程没有 `disp.mpo: source <N> layer <L> was submitted twice before one commit took effect`；有这一行时记下原文
     （层与前后两个编号），它说明系统在报 `MaxQueuedMultiPlaneOverlayFlipVSync` = 0 时仍对同一层送了覆盖翻页；
   - 探针退出后几秒取一次 `gpudiag disp`：`mpo vsync source <N>` 行层 1 `handed over` 的是 `<C>`，`reported`。
7. 设 `Mpo` = 2 时运行一次回归脚本，按脚本中的多平面叠加步骤判读。

8. 被拒翻转的完成：设 `FlipRejectOnce` = 1，等 1 s（热插拔线程重读到新值，不必重启 GPU 设备），第一笔翻页被拒。判：
   - 拒绝行的 `status` 是 `0x00000000`，行尾有 `<已写入的笔>, … recorded as scanned …, reported once by the
     next vertical sync of the running port`；开关命中在写点之前，所以这一句是 `no register written`；
   - 之后的多平面完成行里层 0 报的就是这一笔的编号（开发板那次是 `present id 1`），编号逐行变化，没有重复完成同一次；
   - 10 分钟内没有超时恢复；`gpudiag disp` 的 `reject` 为 1，`flip` 继续增长。删开关重启设备回到基准。

9. 第一个口关着、另一个目标仍在出帧时的平面全关：复制模式下只让第一个口的显示器关停（`PortPowerOff[0]` 为 1，第二个口
   仍出桌面），运行一次叠加探针并让它退出。判：探针退出那一笔的 `all planes off` 行里第二个口在 `closed on` 或 `kept on`
   位图里；之后 10 秒内没有 `overlaps active scanout`、没有 `vopmmu: grp[01] fault:`、没有超时恢复；关掉的层的编号在
   第二个口的下一个垂直同步之后报出（`gpudiag disp` 的 `mpo vsync source <N>` 行为 `reported`）。开发板上没有办法单独关停
   第一个口时不做，记"未运行"。

> 注意：第 3 版设扫描地址在中断同步里执行，那里由设扫描地址自己写的日志会被丢弃。入口自己的拒绝与翻页本体的拒绝
> 都经日志环由 DPC 写出（`RkgDispMpoFlipRejectNote` / `RkgDispMpoFlipRefuseNote`），带叠加层的通过行同样；仅换桌面的
> 普通翻页没有行，从第 3 步的完成行看。本体拒绝时只出这一条（本体自己的那行不写），行尾写清已经写进硬件的是什么
> （慢路径超时与写点拒绝不是"零写入"）。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 未生成驱动包 | 主机单测 `DSP-MPO-VSYNC mpo flip done` 29 ok、0 FAIL；板上未验证 |
| 2026-10-29 | 未生成驱动包 | 主机单测 `DSP-MPO-VSYNC vsync` 25 ok、`DSP-MPO-FLIP close` 25 ok、`DSP-MPO-FLIP flip` 42 ok、0 FAIL；板上未验证 |
| 2026-11-01 | 0.0.1101.9 | 核对放行两个平面之后约 3 秒超时恢复（`CollectDbgInfo reason 0x117`，栅栏 2233/2233，8 组无辜）；同一段第 3 版翻页被拒 48 次、没有原因行；超时之后 `gpudiag disp` 的层 1 `present id 0x0`、`win_en 0`。结论：超时恢复是被拒的翻页阻塞翻页队列，不是缺报叠加层 |
| 2026-11-01 | 0.0.1101.753（未上板） | 完成上报的判据没改，DPC 入口多了写出日志环；仅换叠加平面的翻页走同一套读回确认与按层上报；主机单测 `DSP-MPO-VSYNC vsync` 26 ok、0 FAIL |
| 2026-11-01 | 0.0.1101.1055 | 两屏扩展：两个口各一次短探针退出、单屏一次退出都没有超时恢复；第一个显示器静止 10 分钟的探针退出后约 3 秒一次超时恢复（`reason 0x117`，栅栏 54166/54166），没有转储。推断是关窗盖掉了一次没确认的叠加翻页 |
| 2026-11-01 | 未生成驱动包 | 关窗补报：主机单测 `DSP-MPO-VSYNC close` 19 ok、`DSP-MPO-VSYNC vsync` 26 ok、0 FAIL；板上未验证 |
| 2026-11-01 | 未生成驱动包 | 集合变化行、等待行与 `gpudiag disp` 的 `mpo vsync` 行：主机单测 `DSP-MPO-VSYNC wait` 20 ok、0 FAIL；板上未验证 |
| 2026-11-01 | 0.0.1101.1602 | 两屏扩展：两个口各一次短探针退出、单屏一次、回退都通过；第一个显示器静止 10 分钟的探针退出与第二个显示器的又一次短测退出后各一次超时恢复。集合变化行都是 `nothing carried`，关层那一笔给层 1 带的编号（20013、1334）没交出、没报出，没有等待行 |
| 2026-11-01 | 未生成驱动包 | 关层编号：主机单测 `DSP-MPO-VSYNC close id` 36 ok、`DSP-MPO-VSYNC close` 19 ok、`DSP-MPO-VSYNC vsync` 26 ok、0 FAIL；板上未验证 |
| 2026-11-08 | 30.0.1108.543 | 缺省档（只接第一个口）：静止 10 分钟 `overlay=605`，关层编号按时报出。未通过：`-dflip` `pass=2 fail=1`，系统送来层 0 关、层 1 在 CLUSTER3 的一笔，层 0 的编号没报，2.3 秒后 `E tdr: ResetFromTimeout` |
| 2026-11-08 | 30.0.1108.623 | `-dflip` `RESULT pass=3 fail=0`：层 0 关、层 1 开的那一笔按时完成，没有超时恢复 |
| 2026-11-15 | 未生成驱动包 | 各层编号与层 0 地址按一笔提交整笔生效（不再有补报值、关层编号与层 0 关着的特例）：主机单测 `DSP-MPO-VSYNC vsync` 19 ok、`DSP-MPO-VSYNC commit` 34 ok、`DSP-MPO-VSYNC wait` 21 ok、`DSP-MPO-VSYNC close id` 32 ok、`DSP-MPO-FLIP desk off` 12 ok、`DSP-SCAN-FLIP flip per port` 0 FAIL；板上未验证 |
