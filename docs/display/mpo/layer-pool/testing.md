# 图层池的测试

本文件列图层池的主机单测与开发板判据。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `RESULT: PASS`、`SELFTEST-DISP: PASS`，`hosttest_disp`、`edid_test` 与 `hosttest_mpo` 都是 0 FAIL。
脚本第 4 段编译并运行 `hosttest_mpo`，源文件是骨架 `test/hosttest_mpo.c`、`test/disp/` 下按名序收的 5 份 `mpo_*.c`（共用头 `test/disp/hosttest_mpo.h`）、`driver/dispout_mpo_calc.c` 与共用的
`driver/dispout_calc.c`（`/W4 /WX`，0 警告才算过）。

### `DSP-MPO-POOL pool`

输入是开发板上的两组层序与归属读数，不是设想值：

| 输入 | 来源 |
|---|---|
| 状态 A：`0x76543210` / `0xa5a47738` | 开发板实测（Windows 会话） |
| 状态 B：`0x75643120` / `0xE4E47531` | 开发板实测（Armbian 会话） |

覆盖的用例（`TestMpoPool`，56 条断言）：

1. 状态 A、第一个口（缺省布局）：三个平面，`VP2`、槽 4～7；桌面 ESMART2 在槽 6、混合器 `0x6A0`、总线 1、
   `0x0C`/`0x0D`；层 1 CLUSTER3 在槽 5、混合器 `0x690`、总线 1、`0x06`/`0x07`；层 2 CLUSTER2 在槽 4、混合器 0
   （本口首槽）、总线 1、`0x02`/`0x03`。
2. 同上打开硬件光标：仍是三个平面——ESMART3 是光标占的最上一格，不在任何一张布局里。
3. 第一个口换到 CLUSTER2 桌面（`DeskCluster` bit0、层序 `0x74563210`）：三个平面；桌面 CLUSTER2 在槽 6、混合器
   `0x6A0`、`0x02`/`0x03`；层 1 CLUSTER3 不变；层 2 是槽 4 的 ESMART2（混合器 0、`0x0C`/`0x0D`）；打开光标仍是
   三个平面。桌面记录已是 CLUSTER2 而层序还是状态 A（换窗没写层序）：整口不可用，原因是叠加窗口不在桌面之下
   （层 0 在最上）。
4. 状态 A、第二个口（缺省布局）：两个平面，原因是这个布局没有第二个叠加窗口；`VP1`、槽 0～3；桌面 ESMART0 在槽 2、
   混合器 `0x660`、总线 0、`0x0A`/`0x0B`；层 1 CLUSTER1 在槽 1、混合器 `0x650`、总线 0、`0x06`/`0x07`；没有层 2 的
   窗口。打开光标仍是两个平面（ESMART1 是光标占的最上一格）。
5. 第二个口换到 CLUSTER1 桌面（`DeskCluster` bit1、层序 `0x76543120`）：两个平面；桌面 CLUSTER1 在槽 2、混合器
   `0x660`、`0x06`/`0x07`；层 1 ESMART0 在槽 1、混合器 `0x650`、`0x0A`/`0x0B`；层序还是状态 A（绑定没写层序）：
   整口不可用，原因是叠加窗口不在桌面之下。
6. 开关位只认自己的口：第一个口不吃 bit1（桌面仍是 ESMART2、层 1 仍是 CLUSTER3）；第二个口只有 bit0 时照缺省
   （ESMART0 桌面、CLUSTER1 叠加）；桌面记录优先于开关位——记录是 ESMART0 时第二个口按缺省布局算、没有第二个
   叠加窗口。
7. 一个源接两个目标（`TargetMask` `0x3`）：第一个口照旧三个平面；第二个口只报桌面一个平面（原因是源接两个目标），
   叠加项全 0、桌面 ESMART0 不变；目标改回一个时叠加窗口 CLUSTER1 回来。
8. 状态 B：第一个口不可用（CLUSTER3 归 VP3，原因是叠加窗口不是本口的），另核对读出的槽区间 4～5 与归属 3；
   第二个口不可用（ESMART0 归 VP0 而不是 VP1，原因是桌面窗口不是本口的），归属 0、`VP1`。
9. 状态 B + bit1：CLUSTER1 归 VP1、在槽 2，桌面项对得上；叠加 ESMART0 归 VP0，整口不可用，原因是叠加窗口不是
   本口的。
10. 端口越界（`2` 与 `0xFFFFFFFF`）：不可用，原因是端口号越界，平面数 0。
11. 开关 `Mpo` 为 0：两个口都不可用，原因是开关是 0，平面数 0。
12. 布局改坏的五种（第一个口缺省布局）：CLUSTER3 的归属改成 VP3 → 不可用，原因是叠加窗口的归属；CLUSTER2 的
    归属改成 VP3 → 两个平面，原因是第二个叠加窗口不是本口的；槽 5 与槽 6 的值对调 → CLUSTER3 在桌面之上，不可用；
    槽 4 与槽 5 的值对调 → CLUSTER2 在 CLUSTER3 之上，两个平面、第二个叠加窗口不在第一个之下、层 1 在槽 4 且
    混合器 0；槽 6 的值换成 CLUSTER3 的 5 → ESMART2 不在本口的槽区间，不可用。
13. 空指针：入参为空回 `bad parameter`，输出为空回不可用。
14. 原因名的英文原文：`ok`、叠加顺序那条（`the overlay window is not below the desktop window (layer 0 is the top
    plane)`）、第二个叠加归属那条、没有第二个叠加窗口那条（写明槽 0 是 VP0 的 CLUSTER0）、不认识的值回 `unknown`。
15. CLUSTER0 归第二个口（`OVL_PORT_SEL` `0xA5A57738`）、层序 `0x74563102`（第二个口 CLUSTER1 桌面）：三个平面，
    `VP1`、槽 0～3、归属 1；桌面 CLUSTER1 槽 2、混合器 `0x660`、`0x06`/`0x07`；层 1 CLUSTER0 槽 1、混合器 `0x650`、
    总线 0、`0x02`/`0x03`；层 2 ESMART0 槽 0、混合器 0（本口首槽）、`0x0A`/`0x0B`。打开光标仍是三个平面。同一组两笔
    下第一个口不变（桌面 ESMART2、层 1 CLUSTER3、层 2 CLUSTER2）。期望值由开发板实测的状态 A 的归属值算出：
    只把 CLUSTER0 的归属字段由 VP0 改成 VP1。
16. CLUSTER0 归第二个口、层序 `0x74563210`（第二个口 ESMART0 桌面）：三个平面；桌面 ESMART0 槽 2、混合器 `0x660`；
    层 1 CLUSTER1 槽 1、混合器 `0x650`；层 2 CLUSTER0 槽 0、混合器 0、`0x02`/`0x03`（两个叠加窗口都是 Cluster）。

### `DSP-MPO-POOL order`

层序计划（`TestMpoOrder`，26 条断言）：第一个口换窗的两种方向、第二个口缺省与 CLUSTER1 桌面、状态 B 的两个口排不下、
混合器取值与桌面混合。另加 4 条 CLUSTER0 归第二个口的用例（共 30 条）：层序 `0x74563120` 在四格布局下把 CLUSTER1 桌面
放回槽 2、CLUSTER0 放到槽 1、ESMART0 放到槽 0，得 `0x74563102`；再算一次不变；换成 ESMART0 桌面得 `0x74563210`；
同一个层序换成 `0xA5A47730`（CLUSTER0 归 VP0）时按三格布局算，槽 0 的 ESMART0 不在区间 1～3 里，回 `NOT_IN_RANGE`、
层序一格不改。输入与期望值同样由开发板实测的状态 A 的归属值算出。

### `DSP-MPO-POOL slots`

目标 2 进出已提交拓扑时的混合槽划分（`TestMpoSlotSplit`，37 条断言）。两个方向由同一个纯函数给出，入参是两个寄存器现值、
目标 2 在不在已提交拓扑、开关 `DpPort` 与第二个口的桌面记录。输入是开发板实测的两个层序读数 `0x74563210`、
`0x76543210` 与 `OVL_PORT_SEL` `0xA5A47738`（状态 A），以及由状态 A 的归属值算出的 `0xA5A57738`：

1. 目标 2 在已提交拓扑（输入 `0x74563102` / `0xA5A57738`）：`OVL_PORT_SEL` 出 `0xA5A47730`（port mux 0、3、7、7，
   CLUSTER0 归 VP0），层序把 CLUSTER0 与槽 0 的 ESMART0 对调，出 `0x74563120`；两笔都要写。
2. 已是这个划分（`0x74563120` / `0xA5A47730`）：两笔都不变，回"要写"但 `Changed` 为 0。
3. 状态 A：层序不变（CLUSTER0 已在槽 0），`OVL_PORT_SEL` 出 `0xA5A47730`。
4. CLUSTER0 不在槽 0（`0x76543201`）时与槽 0 的窗口对调成 `0x76543210`。
5. 层序里没有 CLUSTER0（八个槽都不带窗口号 0，输入 `0x76543211`）：层序不动（槽 0 的窗口留着），`OrderMissing` 为 1，
   port mux 与归属按原样写。
6. VP0 的 port mux：固件读数 `0xA5A47738` 上是 8（`Vp0Mux` = 8）；输入 `0xA5A47731`（VP0 上已有两层）时是 1，划分
   仍写 VP0 一层、占槽 0，`0xA5A47731` 写成 `0xA5A47730`。
7. 目标 2 不在已提交拓扑（输入 `0x74563120` / `0xA5A47730`，第二个口记录 CLUSTER1）：`OVL_PORT_SEL` 出 `0xA5A57738`
   （VP0 没有槽、mux 8，CLUSTER0 归 VP1），层序出 `0x74563102`；两笔与"在"那一组只差 `OVL_PORT_SEL` 的 `0x00010008`
   （VP0 的 mux 与 CLUSTER0 的归属）与层序的低 16 位，第一个口的高 16 位不变。
8. 目标 2 不在、状态 A、`DeskCluster` bit1（第二个口记录 CLUSTER1）：层序出 `0x76543102`（第一个口的高 16 位仍是
   `0x7654`），`OVL_PORT_SEL` 出 `0xA5A57738`；CLUSTER2/3 与 ESMART2/3 的归属仍是 VP2。
9. 开关 `DpPort` 为 0、状态 A：与第 8 条相同（按"不在"算）。
10. 第二个口的桌面记录是表外的窗口（ESMART2）：层序排不出来（`NOT_IN_RANGE`），一格不改；port mux 与归属照写，
    由调用方写一行 `W`。入参或输出为空：一笔不写。
11. 池与能力：目标 2 离开之后的 `0x76543102` / `0xA5A57738` 下第二个口三个平面（槽 0～3，层 1 CLUSTER0 槽 1、混合器
    `0x650`）；能力 `MaxPlanes` 3、`MaxRgbPlanes` 3、`MaxYuvPlanes` 1、`Caps` `0x00F4`（CLUSTER1 桌面）与
    `MaxYuvPlanes` 0、`Caps` `0x00D4`（ESMART0 桌面，两个叠加窗口都是 Cluster）。
12. 第二个口 CLUSTER1 桌面在区间 1～3 下（`0x76543120` / `0xA5A47730`）：两个平面；桌面槽 2、混合器 `0x660`；层 1
    ESMART0 槽 1、本口首槽、不经混合器；仍没有第二个叠加窗口。固件区间 0～3 下层 1 用混合器 `0x650`。
13. 层序计划在区间 1～3 下：缺省布局不变（三格排得下），CLUSTER1 桌面对调槽 1 与槽 2；第一个口的区间仍是 4～7。
14. 背景延迟：第二个口的 port mux 由 3 算 8（VP0 占槽 0 只挪首个槽，累计层数不变）；VP0（目标 2）的 port mux 由 8
    变 0、算 14。

### `DSP-MPO-POOL apply`

两笔的立即生效写法（`TestMpoSlotSplitApply`，3 条断言）。驱动文件带内核头、链不进主机单测，这里用同一组常量与影子
寄存器的模型核对驱动的两条路径；两条路径做同一个提交，差别只在 bit28：

1. `OVL_CTRL` 置 bit28（`LAYERSEL_REGDONE_IMD`）写出去时其余位不动（第二个口的 YUV 合成位留着），写完恢复原值。
2. bit28 置起：写完整组立即生效，`OVL_PORT_SEL` 读回 `0xA5A47730`，待生效值也是新值（驱动保留两格记录）。
3. bit28 不置起（第一个口没点亮、没有帧同步）：同一个提交不取走待生效值，读回仍是 `0xA5A47738`，新值留在影子里；
   驱动丢掉两格记录，池与混合器按硬件值算（第二个口仍是 0～3）。

这一节只核写法（bit28 与两组影子寄存器），与两笔的取值无关：启动那一笔现在写"目标 2 不在拓扑"的那一组（VP0
没有槽、CLUSTER0 归第二个口），见 [design.md](design.md) 的"CLUSTER0 的归属"一节。

### `DSP-MPO-POOL enable`

启用与撤回的整字取值。输入是开发板上的寄存器读数，不是设想值：

| 输入 | 值 | 来源 |
|---|---|---|
| ESMART1 的 `CTRL1` | `0x000010C0` | 开发板实测 |
| ESMART0 的 `CTRL1` | `0x0000B0A0`（读通道号已是 `0x0A`/`0x0B`） | 开发板实测 |
| ESMART3 的 `CTRL1` | `0x0000D0C0`，光标绑定后 `0x0000B0A0` | 开发板实测 |
| ESMART1、ESMART3 的 `AXI_CTRL` | `0x0`、`0x2` | 开发板实测 |
| `SMART_DLY_NUM` | `0x17171717` | 开发板实测 |
| `SYS_PD_CTRL` | `0`（Esmart 电源域开着） | 开发板实测 |
| `SYS_STATUS0` | `0x00001002`（bit15 为 0，电源域开着） | 开发板实测 |

启用的一次性写、三条只读核对与光标绑定的三笔读改写的算式在驱动里（`RkgDispCalcMpoPoolInit`、
`RkgDispCalcMpoPoolOpen`、`RkgDispCalcMpoEnableIds`），用例调驱动那几份，测试不另写一份算式。第 1～10 条与第 20 条
测的是光标绑定用的三笔读改写与按读通道号掩码的读改写；图层池的启用只用第 26～29 条的一次性写。覆盖的用例是
37 条（`TestMpoEnable`）：

1. 第二个口的三笔由纯函数计算，窗口延迟落在 `SMART_DLY_NUM` 的字节 1。
2. 第二个口的 `CTRL1` 并进 `0x0C`/`0x01` 后仍是 `0x000010C0`，即板上那笔写的是同值。
3. 第二个口的 `AXI_CTRL` 保持 `0x0`（总线 0），那一笔不写。
4. 第二个口的窗口延迟字节 1（日志里写 `delay 23 in byte 1`）本就是 23，寄存器为 0 时写一次得 `0x00001700`。
5. 第一个口的三笔：窗口延迟落在字节 3。
6. 第一个口的 `CTRL1` 从 `0x0000D0C0` 并进 `0x0A`/`0x0B` 得 `0x0000B0A0`，与光标绑定的板上读数相同。
7. 第一个口的 `AXI_CTRL` 保持 `0x2`（总线 1），与板上 `0x2` 相同。
8. 第一个口的窗口延迟字节 3（日志里写 `delay 23 in byte 3`）同理，寄存器为 0 时写一次得 `0x17000000`。
9. 不是 Esmart 的窗口号在 `SMART_DLY_NUM` 里没有这一字节：拒绝，一笔不写。
10. 入参或输出为空：拒绝。
11. 第二个口按板上读数（`win_en` 0、电源域开着、`0x0C`/`0x01` 与桌面 `0x0A`/`0x0B` 不同）：可以启用。
12. 第一个口按板上读数（`win_en` 0、电源域开着、`0x0A`/`0x0B` 与桌面 `0x0C`/`0x0D` 不同）：可以启用。
13. 叠加窗口已经开着（`win_en` 为 1）：不启用。
14. `SYS_PD_CTRL` bit7 为 1：电源域关着，不启用。
15. `SYS_STATUS0` bit15 为 1：电源域关着，不启用。
16. 叠加窗口的两个读通道号与同总线的桌面窗口相同：不启用。
17. 交叉相同（叠加的 YRGB 等于桌面的 UV）也算重叠：不启用。
18. 同样两个号在另一条总线上：放行。
19. 三条核对入参为空：拒绝。
20. 按读通道号掩码读改写 `CTRL1` 只改 `[8:4]`/`[16:12]`，`YMIRROR`（bit31）保持现值。
21. 撤回的第一笔仅清 `WIN_EN`：ESMART3 是 `0x1E10` 一笔，掩码是 `WIN_EN`，写 0。
22. 第二个口的关窗口是 ESMART1 的 `0x1A10` 一笔。
23. 硬件光标占着 ESMART3 时，第一个口没有可启用的窗口，结论是桌面一个平面，原因是光标那条。
24. 状态 B 的布局下第一个口同样没有窗口可启用。
25. `DeskCluster` bit1 = 1：叠加窗口换成 ESMART0，三笔全是"已是这个值"——`CTRL1` 并进
    `0x0A`/`0x0B` 后仍是板上的 `0x0000B0A0`、`AXI_CTRL` 保持 `0x0` 不写、`SMART_DLY_NUM` 字节 0 本就是 23。
26. 图层池启用 ESMART1，`SMART_DLY_NUM` 取板上的 `0x17171717`：0 笔，字节 1。
27. 启用 ESMART3，字节 3 为 0：只有 `0x6F8` 一笔整字写 `0x17171717`，没有读通道号与总线号的写。
28. 启用 CLUSTER3：0 笔（窗口延迟保持开机值）。
29. CLUSTER0（一个 Cluster 窗口；CLUSTER0 归第二个口时它是第二个口的第二层叠加窗口）：0 笔（Cluster 没有一次性写，
    窗口延迟保持开机值）；未定义的窗口号或输出为空：拒绝。

第 23、24 条按 `RkgDispCalcMpoPool` 的返回值判，不读 `RKG_DISP_MPO_POOL.State`：纯函数不填这个字段，
驱动按返回值判，返回值不是 ok 就一个寄存器都不写。

### `DSP-MPO-POOL cluster0 move`（`test/disp/test_vop.c`）

CLUSTER0 搬口的七条，在 `hosttest_disp` 的 `DSP-HDMI-VP layer` 之后那一节跑。这一支另链 `driver/dispout_mpo_calc.c`：两笔目标值
出自混合槽划分的同一个纯函数 `RkgDispCalcMpoSlotSplit`，不在单测里重写算式。输入是开发板实测的状态 A 与自己算出的两笔
（目标 2 不在拓扑 `0x74563102` / `0xA5A57738`，在拓扑 `0x74563120` / `0xA5A47730`），`DeskCluster` 3：

| # | 输入 | 期望 |
|---|---|---|
| 1 | 给 VP0，现值 `0x74563102` / `0xA5A57738`，CLUSTER0 开着（第二个口层 1 在它上面） | 步骤：关 CLUSTER0（含等自清）→ 写 port mux 与归属（含等读回）→ 层序随写组提交；目标 `0x74563120` / `0xA5A47730`；不写混合器（层 1 是槽 1 的 ESMART0，本口首槽） |
| 2 | 同上，CLUSTER0 关着 | 没有关窗一步，两笔目标值与步骤次序不变 |
| 3 | 还给第二个口，现值 `0x74563120` / `0xA5A47730`，CLUSTER0 关着 | 写两笔 → 层序与层 1 的混合器 → 按池核对；目标 `0x74563102` / `0xA5A57738`；混合器 `0x650`（层 1 是槽 1 的 CLUSTER0） |
| 4 | 还给第二个口，CLUSTER0 使能位为 1 | 拒绝，原因 `the cluster0 window of target 2 is still on`，一步不排、两笔不写 |
| 5 | 两个方向，已是目标值 | 一笔不写、一步不排、回成功 |
| 6 | 两个方向 | 第一个口的格（层序高 16 位）、VP2 与 VP3 的 port mux、VP1 的 port mux 3、CLUSTER2/3 与 ESMART2/3 的归属逐位不变；给 VP0 时 CLUSTER0 的归属是 0（VP0） |
| 7 | 还给第二个口，现值取固件原值 `0x76543210` / `0xA5A47738`（CLUSTER0 是目标 2 的桌面窗口，关着），目标值由同一个纯函数算出 | 划分把第二个口的四格排成 `0x3102`、CLUSTER0 归第二个口：目标 `0x76543102` / `0xA5A57738`（高 16 位是第一个口的格，逐位保持固件的 `0x7654`；前面六条的现值 `0x7456` 是第一个口换过 CLUSTER2 桌面之后的形状）。步骤同第 3 条：写两笔 → 层序与层 1 的混合器 → 按池核对，混合器 `0x650`，3 步 |

借窗口那一条：`RkgDispCalcMpoPool` 对本节的第二个口（`0x74563102` / `0xA5A57738`，`DeskCluster` 3）报三个平面、
`Overlay.Win` 是 `CLUSTER0`；立体源右视图借第一个叠加窗口按平面数判，编号 0 也借得到。

本节 11 项用例：上面 7 行、借窗口 1 条，另有三条拒绝——入参或输出为空回 `RKG_DISP_CL0_PARAM`（入参为空与输出为空都试，
目标值一格不填）、两笔目标值与方向不符回 `RKG_DISP_CL0_TARGET`（例如方向是给 VP0 而目标值仍归第二个口）、层序排不出来回
`RKG_DISP_CL0_ORDER`（`OrderResult` 取 `RKG_DISP_MPO_ORD_FULL`）。还给第二个口时 CLUSTER0 还开着那一条
（`RKG_DISP_CL0_CL0_ON`）就是上面第 4 行，不另算。这 11 项由 16 条 check 判：第 1、3、7 行各两条（混合槽划分一条、搬口计划
一条），第 5、6 行两个方向各一条，入参为空与输出为空合在一条里。

池的启用、撤回与蓝屏关窗对 CLUSTER0 也成立：启用与撤回按窗口号判（`MpoOverlayOn` 判有没有这一格），蓝屏与复位的清单
按有效位判（`WinOn`），CLUSTER0 的编号 0 不再表示"没有窗口"，`RkgDispMpoBsClose` 也不必另按归属字段补关一次（见
[设计](design.md)的"窗口编号 0 与没有窗口"一节）。

### `DSP-MPO-POOL cl0 window`（`test/disp/mpo_cluster.c`）

CLUSTER0 当第一个口的第二个叠加窗口时，关窗的三条路都关得到它；没有窗口的那一层不关任何窗口。输入是开发板实测的状态 A
（`OVL_LAYER_SEL` `0x76543210`、`OVL_PORT_SEL` `0xA5A47738`，CLUSTER0 归 VP0）与由它算出的 `0xA5A57738` 加层序
`0x74563102` / `0x74563210`（CLUSTER0 归 VP1，第二个口三平面）：

| # | 输入 | 期望 |
|---|---|---|
| 1 | 状态 A，第二个口 | 池两个平面、叠加窗口 `ESMART0`，CLUSTER0 不进第二个口的池 |
| 2 | 状态 A，层 1 开着而记录里没有窗口（`WasOn` 0）、层 2 列出而关着且记录也是空的 | 分派回 OK、`CloseOn` 为 0；关窗表在 `OverOn` 为 0 时 0 笔（编号留着 0 也不关 CLUSTER0） |
| 3 | `0x74563102` / `0xA5A57738`，第二个口 | 池三个平面、层 1 的窗口是 `CLUSTER0`；层 1 AFBC 分到 `CLUSTER0`（编号 0 也能分到窗口） |
| 4 | 同上，层 1 列出而关着、记录是 `CLUSTER0`（`WasOn` 1），没有层落在它上面 | 分派把 `CLUSTER0` 排进关窗（`CloseOn` 位 0）；翻页写清单 3 笔，`0x1000` 与 `0x1100` 两笔清使能排在各个平面之前 |
| 5 | 同上，按层关窗的关窗表（`OverWin` `CLUSTER0`、`OverOn` 1） | 3 笔（第 0 笔留位）、`CloseWin[0]` 是 `CLUSTER0`、`CloseOn` 1 |
| 6 | 同上，复位清单里层 1 的翻页记录是 `CLUSTER0`（`WinOn` 位 4） | 3 笔关掉它（`0x1000`/`0x1100` 加本口 `CFG_DONE`），`ClosedOn` 位 4，`DeskSkip` 0 |
| 7 | 同上，那一格编号留着 0 而 `WinOn` 位为 0 | 0 笔、`ClosedOn` 0、也不算成桌面窗口跳过（`DeskSkip` 0） |
| 8 | 同上，层 1 没列出而开着、又没有窗口记录，同时层 2 开着 | 按层序拒（`RKG_DISP_MPO_AS_ORDER`），层号 1，原因 `layer 1 is open and no window is recorded for it; the layer order needs it on CLUSTER0` |

## 开发板判据

在开发板上按下列步骤运行。前提：标准接法（Pixio 接第一个口、Linkr 接第二个口），两个口扩展、
主屏在第二个口；注册表不写 `Mpo`、`DeskCluster`、`DpPort`（取缺省 1、3、1）。`slots` 另要本次开机固件点亮了第一个口
（整板上电时 Pixio 开着）：开始前读内核日志文件里最后一行驱动加载行之后的 `disp: port 0 takeover scan state:` 一行，
不是 `vp2 is scanning out` 时判 INVALID。上电时 Pixio 关着，快照是待机，`slots` 重启 GPU 设备时停止设备把待机写回第一个口，
带出 E 行 `port 0 link: cmu_status has clock off bits`；两台显示器都开着时整板重启才恢复。切片 `DSP-MPO-POOL:slots` 按第 1、2 步判，
切片 `DSP-MPO-POOL:dp-move` 按第 5 步判（标 `Attended`，需要人在场看 DP 显示器的画面）。两个切片都不插拔线缆：
第 5 步的拓扑用包里的 `display-topo.ps1` 切。拓扑与画面写在 `board-checks.psd1` 的文件头。

1. 安装与布局（`slots`，重启 GPU 设备之后）：
   - `gpudiag.ps1 vop2`：`OVL_LAYER_SEL 0x604 = 0x74563102, OVL_PORT_SEL 0x608 = 0xA5A57738`；`port VP0 mux 8 slots none`、
     `port VP1 mux 3 slots 0..3`；`owners` 一行有 `CLUSTER0->VP1`。两笔由开发板实测的状态 A 按
     [槽位表](design.md#槽位表：按%20CLUSTER0%20的归属分两组)算出，四个 VP 的 port mux 保持固件的 8、3、7、7。
   - 内核日志：`disp.mpo: port 1 pool ok: 3 plane(s), desktop CLUSTER1 slot 2 mixer 0x660, overlay CLUSTER0 slot 1
     mixer 0x650, overlay2 ESMART0 slot 0 …`；`qai: afbc overlay scanout 1: port 0 first overlay CLUSTER3, port 1 first
     overlay CLUSTER0`；`disp.vop2: slot partition (DpPort 1) for target 2 not in the committed topology: vp0 has no
     slot …`（启动的划分按“目标 2 不在拓扑”写）。
   - 同一总线上没有重复的读通道号：`gpudiag.ps1 vop2` 没有 `chan DUP` 行（CLUSTER0 用 2/3，与同一总线上的 ESMART1、
     ESMART0、CLUSTER1 都不重复）。
2. 第一个口不退步：`disp.mpo: port 0 pool ok: 3 plane(s), desktop CLUSTER2 slot 6 mixer 0x6A0, overlay CLUSTER3 slot 5
   mixer 0x690, overlay2 ESMART2 slot 4 …` 照旧（`slots` 判这一行）；`flip3 source 1 pass … window CLUSTER3`（`rgb1.window`）
   由 `DSP-MPO-YUV:caps-rgb` 判。
3. 应用缓冲进第二个口的叠加层：判据在 `D3D-PRES-CAPT:dflip-overlay`。第二个口的第一层叠加窗口是 CLUSTER0 之后，内核给
   用户态的回答改成可以扫描 AFBC（`qai: afbc overlay scanout 1`），应用缓冲按 AFBC 建、进得了叠加层。本模块提供那一格
   窗口，判定写在[截屏与录屏的测试](../../../d3d-umd/present/screen-capture/testing.md)。
4. AFBC 裁剪：判据在[Cluster 窗口写表的测试](../cluster-afbc/testing.md)。源矩形只要求在分配之内，早先那次那一类
   `field SrcRect.height (afbc superblock alignment)` 的拒绝不再出现；仍在拒绝时记下完整一行作读数。
5. 目标 2 进出拓扑（`dp-move`；前提：DP 显示器接在 USB-C 口并能出图，`DPA-OUT-TGT` 的判据通过；不插拔）：
   1. `display-topo.ps1 -Mode extend -Targets 0,1,2`。判据：日志有搬口一行（给 VP0，两笔的读回等于目标值，
      `disp.vop2: cluster0 moved (target 2 mode set, to vp0) …`）；`gpudiag.ps1 vop2` 是 `0x74563120`、`0xA5A47730`，
      `port VP0 mux 0 slots 0..0`；第二个口的池两个平面、第一层叠加 ESMART0；DP 显示器上显示扩展桌面。
   2. 在第二个口运行 `d3d11probe -dflip`。判据：探针 `RESULT … fail=0`；内核日志有 `an afbc plane needs a cluster window`
      （目标 2 在拓扑时第二个口没有 Cluster 叠加窗口，见[设计选择](design.md#设计选择)），dwm 合成，画面正常。
   3. `display-topo.ps1 -Mode extend -Targets 0,1`。判据：日志有搬口一行（还给第二个口）；两笔回到 `0x74563102`、
      `0xA5A57738`；第二个口的池三个平面；再运行一次 `-dflip`，`overlay` 不少于 1。
   4. 全程没有 TDR、没有蓝屏，Linkr 截图是桌面。
   - 第 5 步的前提不满足时切片判 SKIP，记“等 DP 出图”，不算本模块不满足；第 1～4 步照常判。
   - 已知限制：第 5 步要三台显示器同时出图，开发板这边只有两台，这一步没有运行，也不进判据汇总（见下一节）。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MPO-POOL[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块的两个实现文件。`driver/dispout_mpo.c` 与 `driver/dispout_mpo_calc.c` 同时含
[多平面翻页](../plane-flip/README.md)与[YUV 平面](../yuv-planes/README.md)的实现，`driver/dispout_vop2.c` 的层序写入归
[视频端口与图层](../../hdmi/vp-layers/README.md)，`driver/qai.c` 还有回答之外的代码，`test/hosttest_mpo.c` 与 `test/disp/` 下的 `mpo_*.c` 是单测，
都不写进来：这几处一改，两个模块的读数同时变旧，这一层无法再细分。

`dp-move` 不进本表，记为已知限制：第 5 步要目标 0、1、2 同时在拓扑里出图，也就是三台显示器（第一个口、第二个口
与 USB-C 口各一台），开发板这边只有 Pixio 与 Linkr 两台；维护者决定不为这一组添置显示器。切片保留在
`board-checks.psd1`，带 `Attended`，接上第三台显示器后可以单独提交。目标 2 进出拓扑时第二个口的层序不受搬口影响，
由[显示目标接入](../../../usbc-dp/output/target/testing.md)的 `linkr-keep` 在两台显示器下按 `port 1 check` 核过；
目标 2 在拓扑时第二个口的 `-dflip` 走 dwm 合成这一条没有核过。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mpo.c`、`gpu-win:driver/dispout_mpo_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `slots` | 切片 | `DSP-MPO-POOL:slots` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 启用与撤回有主机单测；验证记录中没有单列这两步的上板结论 |
