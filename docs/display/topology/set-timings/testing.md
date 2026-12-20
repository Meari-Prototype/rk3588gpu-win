# 时序提交新接口的测试

- 文档号：`DSP-TOP-STIM`。

本文件写本模块的单元测试与验证记录。纯函数由主机单测覆盖；新接口的挂接与提交由正式构建与开发板测试核对。

## 单元测试

纯函数在 `driver/dispout_calc.c`，测试在 `test/disp/test_path.c` 与 `test/disp/test_color.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`，关键行是 `hosttest_disp: <n> ok, 0 FAIL`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `DSP-TOP-STIM set timing paths` | `RkgDispCalcSetTimingPaths`：单路径与两路径（扩展、复制顺序）、更新类型 0～3、四种编码各一档位深、线路格式合计 0 位沿用当前编码（含开发板实测的停设备请求、仅置 `Preference` 位的 `0x1` 与 `0x3`（更新类型 0～3 各一遍）、更新类型 × 活动位逐组）、置 1/2 位、`Preference` 非 0 被忽略、`Intensity`、6 位与 14 位位深、色彩空间 `G22_P709`/`G2084_P2020`/`RESERVED`/已定义的 30/未定义的 1/超出枚举范围的 0xFFFFFFFF、目标号越界、同一目标两条路径、更新类型与活动位越界、三条路径、空指针与容量不足、名表；本批另加 `G2084_P2020` 的两条拓扑门槛（目标 0 在 `FirstPortModeset` = 0、复制模式，各回 `color-unsupported`；同一个开关不拦 0；第二个口不受 `FirstPortModeset` 影响） | `test/run-disp.ps1` |
| `DSP-TOP-STIM set timing paths: target 2 (dp)` | 目标号按已报告的目标位图判：开发板缺省配置下系统送来的三种含目标 2 的请求（`[0] target 1 update 0` + `[1] target 2 update 1`；`[0] target 2 update 1` + `[1] target 1 update 1`；`[0] target 2 update 1`，活动位都是 1，RGB 8 位、cs 0）在位图 `0x7` 下收下，在 `0x3`（`DpPort` = 0）下在目标 2 那条路径回 `field target value 0x2`；三条路径 0/1/2 在 `0x7` 下收下、在 `0x3` 下回 `path-count`，四条回 `path-count`；目标 3、`0xFFFFFFFF` 与目标 2 两条；位图 `0x5` 时目标 1 回 `target`、目标 2 收下；目标 2 上线路格式五个字段 × 六个位深位（30 格）与 `D3DDDI_OUTPUT_WIRE_COLOR_SPACE_TYPE` 的七个取值和 1、11、`0xFFFFFFFF`（`FirstPortModeset` 0/1 各一遍），复制时 12 回 `color-unsupported`；没有选线路格式与被移除的路径沿用目标 2 自己的记录；`RkgDispCalcSetTimingRecord` 对目标 2 的一批只写 `Rec[2]`、HDMI 的记录不变，容量 2 项或目标 2 两条时整批不写 | `test/run-disp.ps1` |
| `DSP-TOP-STIM set timings output` | 每种更新类型（0～3）× 活动位（0/1）× 四种编码（8 位）× 两种色彩空间的解码；`RkgDispCalcSetTimingLinkStatus`（移除恒 `0xE`、不支持或提交失败 `0xD`、成功 `0xE`）；`RkgDispCalcSetTimingValid`（移除或色彩空间不支持不生效，其余生效）；`RkgDispCalcSetTimingHook`（0 不挂、非 0 挂）；编码名表 | `test/run-disp.ps1` |
| `DSP-TOP-STIM set timings kept fields` | `RkgDispCalcSetTimingPaths` 的沿用规则：开发板实测的停设备请求（目标 1 更新类型 0、活动 1、RGB 8 位、色彩空间 0；目标 0 更新类型 3、活动 0、线路格式 0、色彩空间 4）整次成功、被移除的路径沿用 RGB 8 位与色彩空间 0，随后报 `0xE`、记录不生效、不提显示器电源请求；当前色彩空间是 12 时沿用 12，不是 0 或 12 的 8 个取值按 0；选了线路格式的未移除路径上 `RESERVED` 仍返回 `color-unsupported`（更新类型 0～2 × 活动位 0/1）；没有选线路格式的未移除路径上 `RESERVED` 沿用、30 仍不支持、未定义的 1 仍是参数错；被移除的路径上 5 种不合格的线路格式与 8 种不接受的色彩空间都收下，同样的线路格式在未移除的路径上仍返回 `wire`；被移除的路径上色彩空间 12 在复制模式与 `FirstPortModeset` = 0 下不判不支持，改成更新类型 2 仍判；被移除的路径上目标号、活动位与同一目标两条路径仍校验 | `test/run-disp.ps1` |
| `DSP-TOP-STIM default` | 缺省值常量 `RKG_DISP_DEF_SET_TIMINGS` 经 `RkgDispCalcDisplaySwitch` 归一后的取值（没写 → 1、写 0 → 0、写 1、2、`0xFFFFFFFF` → 1），再交三处判定：`RkgDispCalcSetTimingHook`（挂不挂新接口）、`RkgDispCalcWireFormat`（Pixio 1080p60 报不报 4:2:0 的位）、`RkgDispCalcHdrSourceFormat` 与 `RkgDispCalcCommitSourceFormatOk`（HDR 源模式）；开发板实测新接口送来的两条路径；入口不抄路径的两种调用（路径数 3 回 `path-count`、路径数组为空回 `bad-arg`） | `test/run-disp.ps1` |
| `DSP-TOP-STIM target content type` | AVI 的 IT 内容位与 CN 字节：按板上第二个口那一帧（VIC 16、全范围 Q = 2）核对没有内容类型时的 `0x55`，以及图形/照片/影院/游戏四档的数据字节 3 = `0x88`、CN 字节 `0x00`/`0x10`/`0x20`/`0x30`、数据字节 2 保持 0 与校验和 `0xD5`/`0xC5`/`0xB5`/`0xA5`；17 字节求和为 0；没有请求与未定义编号按图形；内容类型与 4:2:0 的 Y 字段同时写；系统的四个枚举值（0、1、2、255）与一个未定义值（3）的映射与名称；`RkgDispCalcContentApplies` 的范围（第二个口、`FirstPortModeset` 0/1 的第一个口、越界端口） | `test/run-disp.ps1` |

- 路径的 `Active` 位接到显示器电源的判定（`RkgDispCalcSetTimingPower`）由 `DSP-MON-MPWR set timings power` 一组核对，内容见[显示器电源的测试](../../monitors/monitor-power/testing.md)的“DSP-MON-MPWR 时序提交的 Active 位”。
- 输入取值：更新类型、活动位、线路格式与色彩空间的每个取值都单独输入一遍；`RESERVED`（4）、已定义的 30 与超出枚举范围的 `0xFFFFFFFF` 各输入一遍。板上读数：停设备时系统送来的两条路径（目标 1 一条带 RGB 8 位、目标 0 一条 `SelectedWireFormat` 整值 `0x0`，更新类型 0、活动 1、cs 0）按原样输入，核对整次调用成功且线路格式合计 0 位的路径沿用当前编码 RGB 8 位；合计 0 位的一组另按更新类型 0～3 与活动位 0/1 逐组核对沿用值，仅置 `Preference` 位（`0x1` 与 `0x3`）在更新类型 0～3 下各输入一遍，行为与整值 0 相同。
- 扩展与复制在路径输入里都是目标 0 与目标 1 各一条；源的关系不在这份输入里，测试按两种顺序各输入一遍，核对目标、更新类型与扩展时的编码原样输出。复制由 `In[].Copy` 显式输入：两个目标在 `G2084_P2020` 下都回 `color-unsupported`；非复制时第二个口在 `FirstPortModeset` = 0 下仍放行，目标 0 被拦。
- 内容类型的真实输入取开发板上第二个口那一帧：VIC 16、Q 全范围，Q = 2 的校验和是 `0x55`（板上 Q 缺省时是 `0x5d`，见 [AVI 信息帧](../../hdmi/controller/platform.md#AVI%20信息帧)）。系统值的四个枚举值（0、1、2、255）各输入一遍，另加一个未定义值（3）。

## 开发板测试

新接口缺省挂上，测试不用先写开关。前提：注册表 `Parameters` 下没有 `SetTimings`。

1. 启动日志：有一行 `disp: Parameters\SetTimings 1 (default): DxgkDdiSetTimingsFromVidPn is hooked (…)`，显示 DDI 一行写 `ddi: display DDIs hooked (GpuDisplay=1, 27 entries …)`。
2. 系统经新接口提交：换分辨率、旋转、切扩展与复制、显示器关再开、停 GPU 设备，每一步都有 `disp.mode: set timings: <n> path(s); … -> status 0x00000000 (commit 0x00000000)`；`gpudiag` 的 DDI 计数里 `CommitVidPn` 不增加。
3. 没有拒绝：全程没有 `set timings: … request rejected` 与 `parameter error, no commit`；停设备时线路格式整值 0 的路径写 `no wire format selected (unchanged request), keeping the current encoding …`，不是参数错；同一条被移除的路径色彩空间是 4 时写 `output color space 0x4 not selected (removed path), keeping the current color space 0 (1 so far)`，聚合行里这条路径是 `cs 0 status 0xe`，没有 `field color value 0x4 -> color-unsupported: request rejected`。
4. 显示器关再开：关是 `active 0` 的聚合行，之后有 `disp.power: port <n> off step …` 与 `disp.mode: set timings: power: target <n> active 1 -> 0 stopped: …`，两台显示器无信号；开是 `active 1` 的聚合行，之后有 `disp.power: port <n> on step …` 与 `… active 0 -> 1 woken: …`，第一个口回到桌面。口关着期间来的提交只记录：模式没变时是 `port 0 commit: … both unchanged …: no register written`，变了时是 `port 0 commit: … recorded, no register written: the display is off`。内核日志没有 `tdr:` 行。逐行判据见[显示器电源的测试](../../monitors/monitor-power/testing.md)的“开发板测试”。
5. `gpudiag disp` 的 `wire` 行写 `SetTimings 1`。
6. 目标 2（`DpPort` = 1，DP 显示器经 USB-C 接上）：系统送来含目标 2 的路径时，聚合行里这条路径写出编码、位深与色彩空间，状态 `0xe`，返回 `status 0x00000000`；没有 `field target value 0x2 -> target: request rejected`；随后有 `disp.mode: target 2 commit:`、`disp.dp: link trained` 与 `disp.dp: video on`。

回退对照：`reg add` 把 `SetTimings` 写成 0 并重载驱动（重启开发板）。启动日志写 `disp: Parameters\SetTimings 0 (registry): DxgkDdiSetTimingsFromVidPn is not hooked, timing commits use DxgkDdiCommitVidPn` 与 `24 entries`；上面第 2 步的操作改由 `disp.vidpn: commit:` 行体现，没有 `set timings:` 行；`wire` 行写 `SetTimings 0`。对照完删掉这个值。

## 判据汇总

本表列出本模块的源码范围与本机单测（`L2`）：`L2` 可直接在本机运行表中命令。

`源码` 行只列文件头写着本模块文档号的 `driver/dispout_vidpn.c`（入口、输出回填、目标记录与内容类型入口）与纯函数所在的 `driver/dispout_calc.c`。`dispout_vidpn.c` 同时是 [VidPn 与模式枚举](../vidpn/README.md)与复制模式的文件，`dispout_calc.c` 是显示各模块共用的纯函数文件，它们的改动同样让本模块的读数变旧。读开关与挂接的 `driver/ddi.c` 与 `driver/dispout_core.c` 只有本模块的调用点，按目标记录重写 AVI 内容位的 `driver/dispout_hdmiqp.c` 主体归 HDMI 控制器；`dispout.h` 与 `dispout_regs.h` 是共用头，`test/` 下的单测，都不写进来。

同目录没有 `board-checks.psd1`："开发板测试"一节的 6 条与回退对照还没有写成切片，本表只有主机单测一项。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-02 | 0.0.1102.1721（未上板） | 仅运行主机自测与正式构建：主机单测通过（`hosttest_disp 2519 ok, 0 FAIL`）；正式构建 `tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 警告 0 错误；未上板 |
| 2026-11-02 | 0.0.1102.1820（未上板） | 新接口接入后：`test\run-disp.ps1` 通过（`hosttest_disp 2592 ok, 0 FAIL`，`DSP-AUD-ELD set timings output` 73 条）、`test\run-core.ps1` 通过（`hosttest_core 3827 ok, 0 FAIL`）；`tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 警告 0 错误（`SELFTEST: PASS`）；未上板 |
| 2026-11-02 | 0.0.1102.1848（未上板） | 小修后：`test\run-disp.ps1` 通过（`hosttest_disp 2597 ok, 0 FAIL`，`DSP-AUD-ELD set timings output` 78 条）、`test\run-core.ps1` 通过（`hosttest_core 3827 ok, 0 FAIL`）；`tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 警告 0 错误（`SELFTEST: PASS`）；未上板 |
| 2026-11-02 | 0.0.1102.1904（未上板） | 第二条路径的拒绝序号修正后：`test\run-disp.ps1` 通过（`hosttest_disp 2597 ok, 0 FAIL`）、`test\run-core.ps1` 通过（`hosttest_core 3827 ok, 0 FAIL`）；`tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 警告 0 错误（`SELFTEST: PASS`）；未上板 |
| 2026-11-03 | 0.0.1103.409（未上板） | 内容类型入口接入后：`test\run-disp.ps1` 通过（`hosttest_disp 2752 ok, 0 FAIL`，`DSP-TOP-STIM target content type` 12 条）；正式构建 `tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 警告 0 错误（`SELFTEST: PASS`，同时跑过 `hosttest_core 3827 ok, 0 FAIL`）；工具自测 275 条全过（含 952 字节出参的 `wire` 块与 200/440 字节的短出参）；未上板 |
| 2026-11-03 | 0.0.1103.743（未上板） | 最终状态：`test\run-disp.ps1` 通过（`hosttest_disp 2759 ok, 0 FAIL`、`edid_test 1366 checks, 0 failures`、`hosttest_mpo 520 ok, 0 FAIL`）、`test\run-core.ps1` 通过（`hosttest_core 3827 ok, 0 FAIL`）；`tools\build.ps1` 的 wddm 与 mcdm 两个变体 0 错误 0 警告；文档树检查通过；未上板 |
| 2026-11-03 | 0.0.1103.1343 | 开发板：`SetTimings` = 1 并重启 GPU 设备后显示 DDI 为 24 项（当时的表，加入 `SetTimingsFromVidPn` 与两个连接变化 DDI 之前；现为 27 项），系统改走新入口（`set timings: 2 path(s); … rgb 8-bit cs 0 status 0xe … -> status 0x00000000`），停设备时的 DDI 计数里没有 `CommitVidPn`；扩展、第二个口换 1280×720 再换回、显示器关再开、复制、回扩展都成功，没有超时恢复；删开关后回到 23 项（现为 24 项）。停 GPU 设备时系统送来线路格式为 0 的路径被判为参数错（`field wire value 0x0 -> wire: request rejected`，整次回 `0xc000000d`），新实例启动后的提交都成功 |
| 2026-11-30 | 30.0.1130.2029 | 上面第 6 条：不满足。`DpPort` = 1、`SetTimings` = 1，Pixio 经 USB-C 接上，目标 2 的模式表建好（10 条）之后系统三次设置时序都被拒：`path 1 target 2 port 2 field target value 0x2 -> target: request rejected (1 so far)`，聚合行 `[1] target 2 update 1 active 1 - -> status 0xc000000d (commit 0x00000000)`，单路径 `[0] target 2 update 1 active 1 - -> status 0xc000000d`；没有 `link trained` 与 `video on`。`SetTimings` 写 0 并重启 GPU 设备后同一拓扑经 `DxgkDdiCommitVidPn` 点亮（`target 2 mode set: 1920x1080 … video on`） |
| 2026-12-09 | 30.0.1209.2345 | 上面第 6 条：满足。Pixio 经 USB-C 接上、Linkr 接第二个口，没写任何开关：含目标 2 的聚合行都写 `[1] target 2 update 2 active 1 rgb 8-bit cs 0 status 0xe id 8 -> status 0x00000000 (commit 0x00000000)`，`request rejected` 与 `parameter error, no commit` 都是 0 行，随后有 `disp.mode: target 2 commit: … 2560x1440 clk 497760 khz`。系统在板上没有调目标 2 的内容类型入口（没有 `target content` 行），这一项只有单元测试覆盖 |
