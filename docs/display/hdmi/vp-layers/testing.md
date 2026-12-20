# 视频端口与图层：测试

## 主机单测

时序是纯函数（`driver/dispout_calc.c`），因此"按模式计算得到的时序等于既有常量"这条判据能在电脑上核对。

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-HDMI-VP vp timing`（`test/hosttest_disp.c`） |
| 覆盖 | 1080p60 的四个时序寄存器与 `pre_scan_htiming` 逐字等于既有常量；端口 1 与端口 0 的偏移差 `0x100`，端口 0 的 `pre_scan_max_dly` 按 VP2 的 52 取（`bg_dly` 比端口 1 少 2；port mux 7 时 `bg_dly` 52，与开发板读回的 `0x6E8` = `0x34000000` 一致）；`pre_scan_htiming` 的有效宽取偶（1365 按 1366）与行同步宽度下限 8；表内偏移按字对齐、升序、落在 VOP2 窗内；720p60 四组值；三种负极性的字段值；`bg_ovl_dly`、`bg_dly`、`pre_scan_htiming` 的算式与边界；空模式、端口越界、缓冲不够、四种时序矛盾的拒绝且写表不动；出参可空 |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，`DSP-HDMI-VP vp timing` 一行 27 条全 ok |

- 金标准两组模式按 CTA-861 抄，是 `driver/dispout_edid.c` 的 VIC 表之外的第二份转抄：1080p60 = VIC 16、720p60 = VIC 4。
- 1080p60 的期望值 `0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461`、`0x03ED002C` 是旧驱动写死的那组常量在开发板上读到的值；这一条同时是"时序改由模式计算、画面不变"的判据。
- 720p60 的期望值按同一套换算手算：行 1650/40、有效 260..1540；场 750/5、有效 25..745；`pre_scan` 用 `bg_dly` 46 与有效宽 1280 计算得到 `0x02AD0028`。
- 极性三档按"负极性置位"写：`+/-` 得 `0x0100`、`-/+` 得 `0x0080`、`-/-` 得 `0x0180`；正正得 0 是开发板核对过的情形。
- 同文件的 `DSP-HDMI-VP vop2` 核的是同一批寄存器上的换基址白名单（MST 与 `CFG_DONE` 两笔），不重复列在本模块。
- `CFG_DONE` 轮询与进待机要真寄存器，没有主机单测；它们的判据在开发板上（见下）。

## 图层绑定的主机单测

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-HDMI-VP layer`（`test/hosttest_disp.c`） |
| 覆盖 | 八个窗口的参数表与外部文档逐项一致；按编号查表与不存在的编号；ESMART0 的 11 笔窗口写的偏移、掩码与整字值等于旧实现，ESMART2 整体差 `0x400`；地址不合格与缓冲不够时零写入；两个口的 port mux 与槽区间；槽里找窗口；归属字段；VP1 绑 ESMART0 的绑定计划（槽 2、mux 3、`bg_dly` 46、pre_scan `0x03ED002C`）；端口 0 上加一层（槽 6、mux 加 1、只改本口与本窗口的位）；端口 1 加槽越过下一口起点被拒；六种拒绝（窗口编号、端口越界、mux 矛盾、槽用完、越过下一口、空指针）；`BG_MIX_CTRL` 的读改写 |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，`DSP-HDMI-VP layer` 一行 46 条全 ok |

绑定选表在 `DSP-MPO-AFBC desk open plan`（`test/hosttest_disp.c`）：布局（线性/AFBC/不认识）× 缓冲宽高是否等于新几何 × 端口（0、1、越界）逐格核对 `RkgDispCalcDeskOpenPlan`；当前布局是 AFBC 且宽高不等时回"等下一帧"，第二个口绑定入口据此零写入；两组真实几何的 AFBC 行距与总长（1920×1080 = 7680 / 8 486 400，1366×768 = 5504 / 4 293 120）也逐项核对。

- 参考值取自开发板：`OVL_PORT_SEL` `0xA5A47738`、`OVL_LAYER_SEL` `0x76543210`；同一条日志给出 VP1 的槽 0～3 与 ESMART0 在槽 2，`bg_dly` 46 与 pre_scan `0x03ED002C` 在同目录的 bg dly 行。
- "VP1 绑 ESMART0 计算得到的值等于既有写入值"这一条靠三组核对成立：11 笔窗口写的偏移、掩码与整字值等于旧实现的 `Vop2SetSmartWin`；`pre_scan` 等于既有算式的计算结果；两笔共享寄存器的读改写值与开发板读值相同（重复绑定是幂等的）。
- 下一口的起点有两条反例：端口 1 加 CLUSTER2（id 4 不在槽 0～3 里）会落到槽 4，与 VP2 的槽冲突，返回 `REJ_FULL`；VP1 没有层而 VP2 从槽 0 起时，VP1 的第一层同样被拒。反证一条：VP2 没有层（mux 8）时，同一笔在端口 1 上落到槽 4 并放行。
- 空指针按参数拒绝：`NULL` 的 `Bind` 或 `Out` 返回 `RKG_DISP_LAYER_REJ_PARAM`，与端口越界（`REJ_PORT`）分开。
- 端口 0 的桌面图层计划只用纯函数核对（加一层、槽 6、只改本口字段）：绑定入口对端口 0 只受理 ESMART3（硬件光标），桌面图层这一段没有执行侧的单测。

## 图层几何的主机单测

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-HDMI-VP layer geom`（`test/hosttest_disp.c`） |
| 覆盖 | `RkgDispCalcLayerGeomPitch` 按 EDID 模式计算宽高、行距、行同步宽度与整面长度：1080p60 等于旧实现的固定常量；Pixio 的 2560×1440@60 得到行距 10240、行同步 32、整面 14,745,600；`RkgDispCalcLayerGeom` 按窗口几何（源宽高、行距与缩放计划）核对并回整面字节数（源行距 × 源高），两种几何写出的窗口 11 笔里 `VIR` 与 `ACT/DSP` 的值；出参可空；空几何、缩放计划拒绝、源宽高为 0、行距不合格、整面到 4 GiB 的拒绝；窗口写的几何拒绝（宽 0、高 0、行距非 4 的倍数、行距装不下一行、宽超出 16 位、缩放计划拒绝）；行同步宽度为 0、`hdisplay`/`vdisplay` 为 0 的模式拒绝在 `LayerGeomPitch` |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，`DSP-HDMI-VP layer geom` 一行 20 条全 ok |

- 2560×1440@60 的原值取自 `test/edid_test.c` 的 Pixio 样本解析结果（行 2560/2608/2640/2720，场 1440/1443/1448/1481），是真实 EDID 的值。
- 1080p60 的期望值与 `DSP-HDMI-VP` 的固定几何用例相同（行距 7680、行同步 44、`VIR` 1920、`ACT/DSP` `0x0437077F`）：几何改成按模式取之后，1080p60 的画面参数不变；写表改吃窗口几何后，1:1 的写表逐笔不变。
- 行距按缓冲取的几何（`RkgDispCalcLayerGeomPitch`）、源模式报的行距（`RkgDispCalcPrimaryPitch`）、翻页按缓冲行距写整张表的判定（`RkgDispCalcDeskFlipPlan`）在 `DSP-HDMI-VP window pitch` 组：第二个口 720×480 用开发板实测的分配行距 3072 绑定，`VIR` = 768；行距小于宽 × 4、不是 4 的倍数、超过 VIR 的 16 位或为 0 时回 0。见 [第一个口的模式切换 › testing.md](../port0-mode-switch/testing.md#主机单测)。

## 窗口缩放的主机单测

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-HDMI-VP scale factor`、`DSP-HDMI-VP scale plan`、`DSP-HDMI-VP scale support`、`DSP-HDMI-VP scaled writes`（`test/hosttest_disp.c`） |
| 覆盖 | 因子照 `vop2_scale_factor`：1080p↔4K 的算例 `0x7FF7`/`0x7FF0`/`0x2002`、2560↔1920 与 1440↔1080、逐次减 1 的校准循环（1920→480 得 `0x4019`）、源只有 1 像素的轴（放大到 2、4、8 与缩小到 1 都得 0，不回绕成 `0xFFFFFF9C`）与源 2 像素的下界（放大到 8 得 `0x2492`、缩小到 1 得 `0xFFF`）；缩放计划按 Linkr 1080p 与 Pixio 4K 双向四种缩放（IDENTITY 尺寸不等拒、CENTERED 源大于目标拒、STRETCHED 与 ARCMAX 的目标矩形、因子、模式与隔行取档位）、2560×1440 的 ARCMAX（`0x1556` 两轴）、1366×768 的居中与偶数取整（矩形 (0,1,1920,1078)、因子 `0xB618`/`0xB650`）、Cluster 4.01 倍拒、Esmart 9 倍拒、源宽 4098 拒、Esmart 横向缩小奇数宽拒（源奇与目标奇各一例，Cluster 奇数宽放行）；支持位按同一函数判（没 pin 报四种、尺寸相等只报 Identity、4K 源到 1080p 不报 Centered、Cluster 5 倍全不报）；带缩放的窗口写表（4K→1080p 的 `SCL_FACTOR_YRGB` `0x00002002`、`SCL_CTRL` `0x46`、`GT2` 并进 `WIN_EN` 那一笔；1080p→4K 的 `0x7FF07FF7`/`0x55`；居中的 `DSP_ST` `0x021C03C0`；1 像素宽的源：1×1080→4×1080 的 `0x00000000`/`0x45`，1×2→8×8 的 `0x24920000`/`0x55`，竖向因子留在 `[31:16]`、不被横向因子盖掉） |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，四组的条数见该组小计行 |

- 期望值逐条按 Linux 厂商内核 `vop2_scale_factor` 的算式在单测注释里写出（放大 `((源 − 1) << 16) / (目标 − 1)`、双线性缩小 `((源 − 1) << 12) / (目标 − 1)`、初值逐次减 1 校准），算例与[显示控制器 VOP2 与 HDMI › 位置、尺寸与缩放](../../../external/vop2-hdmi/README.md#位置、尺寸与缩放)一致。
- 源与目标宽高取开发板的两台显示器：Linkr 最高 1920×1080、Pixio 最高 3840×2160@60；2560×1440 取 Pixio 的 1440p 模式，1366×768 是宽高比不同时的居中用例（源宽高设想值）。
- 1:1 的写表逐笔不变这条判据在 `DSP-HDMI-VP`（11 笔的偏移、掩码与整字值等于旧实现）与 `DSP-HDMI-VP`（1080p60 与 2560×1440 的参照值）；多平面叠加两个因子函数的新期望值在 `hosttest_mpo` 的 `DSP-MPO-FLIP win` 与 `DSP-MPO-AFBC cluster`，CLUSTER2 桌面写表的带缩放用例在 `DSP-MPO-AFBC desk layer`。
- AFBC 布局带缩放在 `DSP-MPO-AFBC flip afbc` 的后一段：第二个口绑定（开发板实测的源 1920×1080 → 3840×2160、因子 `0x7FF7`/`0x7FF0`）按缓冲与几何的源宽高比、开 AFBC 表，AFBC 入参的几何与缩放几格（`DSP_INFO` `0x086F0EFF`、`SCL_FACTOR` `0x7FF07FF7`）与同一份几何的线性表相同；翻页按窗口几何记录填出的入参与绑定入口相同。条目见 [Cluster 窗口与 AFBC › AFBC 布局带缩放的单测](../../mpo/cluster-afbc/testing.md#AFBC%20布局带缩放的单测)。
- 第二个口绑定 CLUSTER1 的线性 13 笔在同一节（`TestDeskLinearScale`）：目标矩形在原点（开发板实测的 16:9 与 1:1）时入参与改动前逐字节相同；源 1280×1024 在 1080p 上保持宽高比时目标矩形 (285, 0, 1350, 1080)，`DSP_ST` `0x0000011D`、`DSP_INFO` `0x04370545`，与 ESMART0 的 11 笔同值。条目见 [Cluster 窗口与 AFBC › 线性桌面表带缩放的单测](../../mpo/cluster-afbc/testing.md#线性桌面表带缩放的单测)。

## 后处理区与 LINE_FLAG 的主机单测

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-HDMI-VP post region`（`test/hosttest_disp.c`） |
| 覆盖 | `RkgDispCalcPostRegion` 与 `RkgDispCalcLineFlag`：1080p60 得到 `0x00C00840` / `0x00290461` / NUM0 `0x461`（既有常量）；720p60 与 Pixio 2560×1440@60 的值与 `RkgDispCalcVpTiming` 写出的 `HACT_ST_END` / `VACT_ST_END` 逐字相等；`LINE_FLAG` 只取低 13 位；出参可空；空模式、几何为 0、同步宽度为 0、前肩为 0、总数不超过同步起点的拒绝且出参全清 |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，`DSP-HDMI-VP post region` 一行 16 条全 ok |

- 1080p60 的期望值是旧实现写死的后处理与 `LINE_FLAG` 常量，与 `DSP-HDMI-VP` 的 `HACT_ST_END` / `VACT_ST_END` 同值：后处理改由纯函数计算之后，1080p60 的画面参数不变。
- 三组真实模式各输入一遍：1080p60（VIC 16）、720p60（VIC 4）、Pixio 的 2560×1440@60（`test/edid_test.c` 的 Pixio 样本）。第三组的 `HACT_ST_END` / `VACT_ST_END` 也与时序表逐字对照，防止两处算法分叉。

## 桌面窗口记录与第二个口绑定计划的主机单测

| 项目 | 内容 |
|---|---|
| 组名 | `DSP-MPO-AFBC desk cluster`（`test/hosttest_disp.c`） |
| 覆盖 | 记录到 MST 偏移的换算（Esmart 桌面等于端口表常量、CLUSTER1 `0x1210`、CLUSTER2 `0x1410`，记录为 0 或别的窗口时回退）；绑定窗口的选择（调用方仍传 ESMART0，记录是 CLUSTER1 时换绑，别口与别的请求原样返回）；第二个口的绑定计划在状态 A 与状态 B 各一遍（槽、port mux、归属字段、`bg_dly`、混合器：状态 A 的 CLUSTER1 在槽 1 用混合器 0，状态 B 在槽 2 且是 VP1 首槽不经混合器）；开关 0 时 ESMART0 计划与起点逐笔相同 |
| 命令 | `pwsh -NoProfile -File test\run-disp.ps1` |
| 结果 | 脚本最后一行 `SELFTEST-DISP: PASS`，`DSP-MPO-AFBC desk cluster` 一行 18 条全 ok |

- 状态 A 取 `0x76543210` / `0xa5a47738`，状态 B 取 `0x75643120` / `0xE4E47531`，出处与 `DSP-HDMI-VP` 相同（开发板实测）。
- 换基址两笔按记录取偏移（开关 0 与 CLUSTER1 各一遍）在 `DSP-HDMI-VP vop2`，不重复列。
- 混合器四笔写 0 的偏移与值在 `hosttest_mpo` 的 `DSP-MPO-POOL pool` 核对（`hosttest_disp` 不链 `dispout_mpo_calc.c`）。

## 开发板测试

点亮与撤回序列由模式设置调用：第二个口由点亮序列调 `RkgDispVpLightUp`，关输出与显示器电源调 `RkgDispVpRestore`；第一个口由换模式的接管与写回调用。判据：

1. 第二个口点亮后读回四个时序寄存器与 `0x6E4`、`0xD30`，与 `DSP-HDMI-VP` 计算得到的写表逐字一致。
2. `CFG_DONE` 轮询在点亮路径上应两次以内自清（旧实现实测两次）。
3. 撤回时进待机不轮询提交位；开了图层时等 `DSP_HOLD_VALID` 置位再释放缓冲。
4. 点亮后 `DSP_CLK_CTRL` 读回 `2`、`DSP_CTRL` 的 `OUT_MODE` 读回 `0xF` 且 standby 为 0、`CFG_DONE` 读回只剩 `0x00008000`。
5. 撤回后 `VO1_CON0`、`VOP_CON2`、`CLKSEL_CON112` 与进入前值逐位相同（日志的 entry 行与 restored 行对得上），`DSP_CTRL` 的 standby 为 1。
6. 撤回可重复调：第二次调用是空操作，日志里不出现第二组写。

点亮与撤回合不进主机单测：它们要映射 CRU 与两个 GRF 页、要睡眠轮询，`dispout_vop2.c` 也带内核头。能进单测的部分（时序算式、背景延迟）在 `DSP-HDMI-VP`，见上。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1016 | 代码在包内，未接入调用路径：既有显示路径回归、本驱动路径开机两次的驱动日志里都没有本模块的日志行，两条路径的行为与 0.0.1022.137 相同 |
| 2026-10-22 | 0.0.1022.1310 | 按窗口与端口泛化的图层绑定在包内，未接入调用路径：既有显示路径回归、本驱动路径开机的驱动日志里都没有 `disp.vop2:` 行 |
| 2026-10-29 | 0.0.1029.17 | 第二个口在 4K60、4K50、1440p120 与 1080p60 之间切换：点亮按模式写时序、后处理与提交，撤回后可再次点亮 |
| 2026-11-05 | 0.0.1105.158 | 撤回带 YCbCr 的会话时写回落地：日志 `port 1 restore: write-back committed before standby confirmed`，下一次点亮的入口 `dsp_ctrl` 为 `0x8000000f`，第二个口回到 RGB 后 `DSP_CTRL` 读回 `0x0000000F`，与开发板刚重启时相同 |
