# 第一个口的模式切换：测试

本文件列第一个口的主机单测、编译、开发板判据与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

各组覆盖的内容：

| 组 | 覆盖 |
|---|---|
| `DSP-HDMI-P0SW snap` | 项表的 86 项（开关 `ColorTransform` = 1（缺省）时 87 项，多一项 3D 表控制寄存器；表尾两项是第一个口的同步极性 `VO1_CON0` `[6:5]` 与颜色字段 `VO1_CON3` `[7:0]`，写回时最先写）：偏移、掩码、块顺序、写回顺序、提交点与合入算式；开关为 0 时没有这一项，其余各项与开关为 1 时逐项相同；两个 Cluster 的 `YRGB_MST` 不在表里、`WIN_CTRL1` 的掩码盖住 bit28/29；`PKTSCHED_PKT_EN` 的掩码盖住音频包 bit1/2/8/15 与 DRM 信息帧 bit17；HDMI0 的 11 项里没有三个挂死偏移；开发板实测的共享寄存器原值各输入一遍 |
| `DSP-HDMI-P0SW port0` | 端口描述表的端口 0 项、三个复位（init、cmn、lane）、PHY 写入计划、两个口的 HPD 电平位、白名单按方向核对（含 11 个音频偏移与 `0x82C` 只写、八个 DRM 信息帧字读写都放行）、五个原因名；整页 16 KiB 扫描能读 31 个、能写 38 个偏移 |
| `DSP-HDMI-P0SW port0 modes` | 三份 EDID 的解析、目标 0 的模式表（解析出的模式都进表、保持 EDID 顺序）、开发板上验过的四种模式都挑得到、锁相环参数、每条模式报告给系统的时序、第一次提交要不要重配 |
| `DSP-HDMI-P0SW stop order` | 停止设备的步骤表（含解绑光标与关 Gamma 表）、换模式失败后的处置、开关的原值 |
| `DSP-HDMI-P0SW port0 relock` | 写回的步骤表、PHY0 重走的位置与时机、写回用的时钟、取快照时第一个口时钟的判定（三个候选与 PHY0 的 12 项核对、按 PHY0 寄存器反算、PHY0 在不在出像素时钟、两个时钟量各取什么）与第 0 步的拒绝 |
| `DSP-HDMI-P0SW port0 layer snap` | ESMART2 的 9 项、块基址、与第 6 步的写入对齐、开发板实测的固件窗口、写回顺序 |
| `DSP-HDMI-P0SW port0 scan pick` | 窗口打包与读回、缓冲够不够长的四组与边界、第 6 步选地址、写回的提交点、停止设备时地址与窗口同一笔提交 |
| `DSP-HDMI-P0SW port0 fw fit` | 目标 0 离开拓扑时按窗口长度判能否改为扫描固件帧缓冲 |
| `DSP-HDMI-P0SW port0 scdc watch` | 白名单新加的 `0x0FC` 与 `0x960`、扰码初状态的三个时钟档、SCDC 守护的放行组合 |
| `DSP-HDR-HDR10 drm infoframe` | DRM 信息帧的八个字（`0xC60`～`0xC7C`）读写都放行、前后两个偏移不认识、`0xC00`～`0xCFF` 里可写的恰好是这八个字与音频信息帧的三个只写字（`0xC20`～`0xC28`），共 11 个；快照项 `PKT_EN` 的掩码含 bit17，保存值 bit17 为 0 时写回把信息帧停掉。写序列本身归 [HDMI 控制器 › testing.md](../controller/testing.md) |
| `DSP-HDMI-P0SW port0 4k60` | 3840×2160@60 进表、固件模式排第一、回退开关与锁相环挡掉 4K60、第 0 步的放行条件、第 6 步的三条去向、软复位之后丢弃一笔 |
| `DSP-HDMI-P0SW port0 wait timing` | 待写描述记下 2 秒仍没写成时那一行写不写的判定 |
| `DSP-HDMI-P0SW port0 write back` | 写回前的显示器判定：六种情形（没换过、换成不声明 SCDC 的显示器、换成能力足够的显示器、取快照时没有 EDID、时钟收得下但没声明 SCDC、第一个口一直空着）× 三处入口；没换过与第一个口一直空着时整组写回快照（PHY0 写过才重走、项表倒序逐项写、一笔提交、扰码那一拍）；换成不声明 SCDC 的显示器时扰码那一拍没有任何 SCDC 位 |
| `DSP-HDMI-P0SW port0 cluster snap` | 快照加 CLUSTER2、CLUSTER3 的 10 项与混合器 4、5 的 8 项；CLUSTER2 的两项缩放寄存器（`SCL_FACTOR_YRGB` 整字、`WIN_CTRL1` 掩码 `0x3000F000`）；写回先关两个 Cluster；`ClusterValid` 为 0 的处置 |
| `DSP-HDMI-P0SW port0 desk layer` | 按当前桌面窗口选写表：使能写（一笔/两笔）、打开写（两笔/三笔）、缓冲长度判定、光标读通道号按桌面窗口取字段 |
| `DSP-MPO-AFBC desk open plan` | 绑定、换窗与"在等"结束按布局选表：布局（线性/AFBC/不认识）× 宽高相等与否 × 端口（0、1、越界）逐格；AFBC 宽高不等时等下一帧；三个输出的英文名；两组真实几何的 AFBC 行距与总长（1920×1080 = 7680 / 8 486 400，1366×768 = 5504 / 4 293 120） |
| `DSP-HDMI-P0SW port0 edid table` | 目标 0 与目标 1 的表按宽高与有理数刷新率逐条相同（固件模式排第一的差异除外）；固件模式在表里与不在表里；`HdmiMaxPixelKhz` = 297 000 时没有 4K60；表里 1080p30 与固件的 1080p60 是各自的一条（提交按系统 pin 的整组时序精确认模式，由 `D136` 核对） |
| `DSP-HDMI-PHY pll sdiv` | 锁相环算式只用表里出现过的后分频：32.5 MHz（1024×768@30）的参数、25～600 MHz 每 5 kHz 一档都算得出、开发板实测的 Linkr EDID 去重后 10 条逐条"锁相环可用"且两个口的表相同。组归 [HDMI PHY 与锁相环 › testing.md](../phy-pll/testing.md) |
| `DSP-HDMI-P0SW port0 1080p30 config` | 1920×1080@30（VIC 34）在第一个口上的全部配置值与 1080p60、720p30 逐项对照（开发板实测的 Linkr EDID）：VP2 时序五笔、后处理区、`bg_dly`、极性与窗口 11 笔同 1080p60；锁相环 13 个参数、135 项锁相环相写入计划、86 笔 lane 写入与链路计划同 720p30；AVI 信息帧只差 VIC 字节与校验和（`0x43`） |
| `DSP-HDMI-VP window pitch` | 宽 720、1360、1366、1920 时源模式报的行距、第二个口绑定的窗口行距（VIR）、第一个口第 6 步的窗口行距都等于表面行距（开发板实测 3072、5632、7680）；窗口描述为宽 × 4 时翻页送来分配行距的缓冲写整张表（VIR 取缓冲行距）；整张表的边界（同行距按原样写、窗口不知道只写地址、行距不到一行与差 1 字节不写）；写回之后 1920×1080 窗口遇到 2560×1440 与 1024×768 的缓冲都不写（宽高与描述不同） |
| `DSP-AUD-PKT audio port 0 points` | 不换模式的三种提交结果、整组写回与停止设备之后要不要配置第一个口的音频（开发板实测的 594 000 / 148 500 kHz、`CMU_STATUS` `0x255`、Pixio 与 Linkr 的 EDID）；条目见 [HDMI 音频 › 音频包与时钟再生 › testing.md](../../audio/packets/testing.md) 第 14 条 |
| `DSP-TOP-VIDPN port0 scale` | 第一个口按缩放计划出图：源 3840×2160（行距 15360）到目标 0 的 1920×1080@60 时"时序相同、只做第 6 步"；1:1 的 1080p 源沿用固件时序；窗口几何（目标矩形、因子、隔行取位）按 Esmart/Cluster 两类桌面各算一遍；"在等"的长度是源行距 × 源高（4K 为 33 177 600 字节、1080p 为 8 294 400 字节），1080p 窗口仍写地址 |
| `DSP-SCAN-FLIP port0 flip plan` | 一笔翻页里第一个口桌面窗口的写法（`RkgDispCalcDeskFlipPlan`）。真实输入取开发板实测：AFBC 桌面（`CLUSTER2`、格式 21），提交 #2 换成 1280×720 行距 5120、新主表面是按页取整 `0x393000` 的 AFBC 分配，整张表；提交之前的 1920×1080 缓冲先到不动窗口；再回 1920×1080（`0x818000`）整张表；Pixio 4K60 的 3840×2160 线性主表面打开窗口，同一窗口下 1080p 缓冲不写。另有行距对齐到 7936、短一字节、行距小于宽 × 4、AFBC 遇到 Esmart、布局值 2、窗口不知道、快照窗口不限提交号、提交号回绕各一格，以及 128 种组合逐格核对 |
| `DSP-HDMI-P0SW port0 close wait` | 进待机之前关桌面窗口的判定：VP2 待机按生效读回与软件缓存两位（`RkgDispCalcVpStandby`，开发板实测的三个 `DSP_CTRL` 值——待机 `0x8001000f`、出图 `0x0001000f`、`0x0000000f`——各输入一遍，含只有一边带位的两格与 bit31 之外不算的两格）；`WAIT`/`SKIP`/`NOWAIT`（`RkgDispCalcPort0CloseWait`）按待机 × 使能位四格，开发板实测的唤醒格是"待机、窗口已关" → `SKIP` |
| `DSP-HDMI-P0SW port0 restore cmu` | 按快照写回的块次序、两笔 `CFG_DONE` 与 `CMU_STATUS` 守卫：写回按 `PHY0 重走 → GRF(2) + VP2(16/17) + IF(2)、CFG_DONE #1（解除 VP2 待机、不写 FwScanPa）→ 读 CMU_STATUS → hdmi0 块(11) → WIN 块(43，先关两个 Cluster、再写 ESMART2) + FwScanPa、CFG_DONE #2 → PHY(12) 跳过` 执行；第 1 笔 `CFG_DONE` 之后读到开发板实测 `0x0000025a`（`off bits 0x0a`，`IPI` bit1 与 `VIDQP` bit3 关，`LINKQP` bit5 开）时跳过 `hdmi0` 块 11 项并记 `W`；读到三路全开（开发板实测 `0x00000255`、`0x00000250`、`0x00000240`）时写入 `hdmi0` 块全部 11 项 |

结果：各组逐条 `0 failed`。`hosttest_disp` 的汇总行：`hosttest_disp: 4692 ok, 0 FAIL, exit 0 (full log …)`。
同一命令另一支：`edid_test: 1668 checks, 0 failures`。命令最后一行：`SELFTEST-DISP: PASS`。

- 端口 0 的控制器参数表项与一次性准备的核对在 `DSP-HDMI-CTRL port0 ctrl` 组，归 HDMI 控制器，见 [HDMI 控制器 › testing.md](../controller/testing.md)。
- 组汇总表每组一行，容量 96 组；超过容量时多出的组不进汇总表，逐条结果与总数仍然写全。逐条结果在完整日志 `test\out\disp\hosttest_disp.txt`。
- `hosttest_disp` 也链 `driver\dispout_edid.c`：`DSP-HDMI-P0SW`、`D66`、`DSP-HDMI-P0SW` 要输入真实 EDID 的原始字节经真实解析。
- 真实输入：Linkr 的 256 字节 EDID、Pixio 的 384 字节 EDID（开发板实测）；开发板的 VP2 时序读回 `htotal_hs_end 0x0898002c hact_st_end 0x00c00840 vtotal_vs_end 0x04650005 vact_st_end 0x00290461 dsp_ctrl 0x0000000f`；快照的 PHY0 12 项 `7b 7b 11 30 4f 00 03 04 05 05 10 31`；共享寄存器 `OVL_LAYER_SEL` `0x76543210`、`OVL_PORT_SEL` `0xa5a47738`、`PRE_SCAN_HTIMING` `0x03F3002C`、`BG_MIX_CTRL` `0x34000000`；六笔 `SOC_STATUS1` `0x005f2240`、`0x1d7f2240`、`0x009f2240`、`0x1dbf2240`、`0x00df2240`、`0x1dff2240`；`FirstPortModeset` 未设与任意非 0 值各输入一遍。
- `DSP-HDMI-P0SW` 的另一份 EDID（SAMZHE）不是 Linkr：EDK2 开机时 HDMI0 未检测到，从 HDMI1 读到它；`test/edid_test.c` 里沿用旧名 `g_EdidLinkr`。
- 没有单测的部分：驱动侧读写 VOP2 主窗、映射窗口、发提交与等自清、跳过的原因行、两条线程的停止、锁的用法。这些靠开发板验证。

## 编译

```
pwsh -NoProfile -File tools\build.ps1
```

结果：`SELFTEST: PASS`，两个变体 `0 errors, 0 warnings`，生成驱动包的目录写在最后一行 `output:`。不带参数时用 `mesa\out` 下最新的 ICD 包。

只核对改过的内核源文件能否过 `/kernel` 编译（不生成驱动包、不链接）时，逐个或一起单编：

```
pwsh -NoProfile -File test\compile-kernel-one.ps1 <改过的 .c>
```

结果：每个文件一行 `ok    driver\… (0 warnings)`，末行 `RESULT: OK (N file(s), /kernel ARM64 /W4 /WX)`。

## 开发板判据

本节针对 `FirstPortModeset` = 1。开关为 0 时第一个口只有启动时的一次只读快照，其余与接管时逐项相同。

- 前置：确认 Linkr 远程通道有恢复手段。
- 接法不固定，期望按读数推出：两个口各接一台显示器，哪台接第一个口都可以；第 7、8 步要求的换线另写。随显示器与固件模式变的期望都取同一次运行的读数：
  - 固件模式（第一个口的固件时序）取启动后 `disp.vidpn: target 0 timing (VP2 readback): total HxV active WxH, …, pixel P Hz, progressive` 一行，像素时钟 `K` = `P` / 1000；
  - PHY0 快照前五项按 `K` 查驱动的锁相环表（`driver/dispout_pll.c` 的 `sRkgDispHdptxRopllTable`）；
  - EDID 的长度、模式条数与 `link max` 取读第一个口 EDID 的那一段（`disp.ddc: read: port 0 hdmi …` 到 `disp.ddc: read: N byte(s) into target 0 cache`）；
  - 固件帧缓冲是开始时第一个口的目标时序（宽 × 高、行距宽 × 4），地址取接管行 `disp: port 0 taken over: <the acquire receipt|the per-boot record|the esmart2 readback> 0x… recorded as the firmware scan address`；
  - 进待机写下的 `dsp_ctrl` 取进待机那一行。
- 开发板实测的两种接法：

  | 第一个口接 | 固件模式 | `K`（kHz） | PHY0 前五项 | EDID | `link max`（kHz） | 模式条数（去重后） | `FwScanPa` |
  |---|---|---|---|---|---|---|---|
  | Linkr | 1920×1080@60，总 2200×1125 | 148 500 | `7b 7b 11 30 4f` | 256 字节 | 340 000 | 11（10） | `0x00000000e76e0000` |
  | Pixio | 3840×2160@60，总 4400×2250 | 594 000 | `7c 7c 11 00 4f` | 384 字节 | 600 000 | 12（10） | `0x00000000e5d10000` |

- 前提：第一个口读不到接收端时各步的期望推不出。切片开始前读一次 `gpudiag disp` 的 `connected` 一行与 `gpudiag ports` 的 `port 0` 一行，HPD 低、EDID 没读到或认不出接收端名与首选模式时整批判 INVALID，原因里写出读到的值，不判 FAIL。
- 前提：第 1～3 步与第 6 步（`takeover`、`stop-restore`）还要本次开机固件点亮了第一个口，即整板上电时第一个口的显示器开着。上电时它关着，固件只点第二个口，第一个口的 VP2 留在待机，快照就是待机；这次开机里每次停止设备都把待机写回去（`cfg_done` 不自清、`cmu_status 0x25a`，E 行 `port 0 link: cmu_status has clock off bits`），下一次加载的快照仍是待机，显示器后开、唤醒或重启 GPU 设备都改不回来，只有两台显示器都开着时整板重启才行。这两片开始前读内核日志文件里最后一行驱动加载行之后的 `disp: port 0 takeover scan state:` 一行，不是 `vp2 is scanning out` 时判 INVALID，原因写出那一行并提示整板重启，不判 FAIL。不重启设备的各步不受影响，不读这一行。
- 换时序的步骤一律用 `display-mode.ps1 -Native`：只换桌面分辨率时系统可能保留显示器的首选时序（4K 显示器上桌面 1280×720、输出仍是 3840×2160），驱动只做第 6 步，判不到换时序的各行。
- 各步开始时记下第一个口的目标时序（即固件模式），结束时按它 `-Native` 恢复。要看"第一次提交沿用固件时序"与"写回同值"的步骤（第 1～3 步、第 6 步）先把桌面设成固件模式、1:1，存进显示配置（`-Native -Save`）：显示配置里存着别的桌面分辨率时（例如 1920×1080 缩放到 3840×2160），重启设备之后的第一次提交只做第 6 步。
- 日志行照格式串写，`…` 是变量。
- 回退：把 `FirstPortModeset` 设为 0（`reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v FirstPortModeset /t REG_DWORD /d 0 /f`）并重启 GPU 设备，第一个口不再换模式、寄存器留给固件；仍不行就重启开发板，固件开机时重设第一个口。

> 警告：换模式会改第一个口正在用的 PHY0、VP2 与 ESMART2 寄存器，失败回退也改。画面可能闪一下；黑屏且不恢复时按上面的回退做。

1. 不写开关、不重启 GPU 设备：`FirstPortModeset` 的缺省就是 1，写 1 什么也不改。看描述符时驱动自行读缺省值。

   结果：依次有五类行。
   - `FirstPortModeset 1 (default): port 0 mode switches are allowed (snapshot restore on stop)`。
   - `port 0 snapshot: cmu_status 0x…, phy 12: …`，PHY0 前五项是固件像素时钟 `K` 在锁相环表里那一档（Linkr 的固件 1080p60 是 `7b 7b 11 30 4f`，Pixio 的固件 3840×2160@60 是 `7c 7c 11 00 4f`）。
   - `port 0 snapshot: esmart2 9: … window WxH pitch P (0 = not known), esmart3 6: …`：`W`×`H` 是固件模式的宽高，`P` = `W` × 4（1080p 是 `1920x1080 pitch 7680`，4K 是 `3840x2160 pitch 15360`）。
   - `port 0 snapshot: cluster2 10: …, cluster3 10: …, mixer4 4: …, mixer5 4: …`；开发板实测这几块的固件值在 Windows 下没有读过，第一次读到什么记什么（全 0 是预期）。
   - `port 0 snapshot clock check ok: K khz (refresh 0 hz, 0 = 60 assumed), ropll rate K0 khz matches all 12 phy0 items (candidate vp2 timing)`（码率是 `K` × 10，1080p60 是 `148500` 与 `1485000`），计数行 `87 of 87 item(s) read (… esmart2 9, esmart3 6, cluster2 10, cluster3 10, mixers 8, 0 skipped), pixel clock K khz (phy0 matched, the firmware clock is kept), relock K khz, dclk_vop2 mux 1`。

   核对失败时那一行是 `port 0 snapshot clock check FAILED`，两个时钟量记 0：之后每次换模式都在第 0 步拒绝，写回不重走 PHY0。有 `hdmi0 block skipped` 时第一个口的 hdmi0 时钟关着，写回时那 11 项也跳过。

2. 看描述符与模式表。系统重启设备后自己查描述符、要模式，不用另做操作。

   结果：`disp.ddc:` 前几行写出端口 0、HPD 位 16、`cmu guard` 通过、`ddc post: … refused 0`、产品名、EDID 的摘要行 `disp.ddc: edid cta … link max L khz; N mode(s) within …` 与 `disp.ddc: read: E byte(s) into target 0 cache, edid valid`；接着 `disp.child: descriptor: uid 0 (hdmi0) edid read once (direct): status 0x00000000, E byte(s) cached` 与 `256 byte(s) at offset 0 of E`（系统先取 256 字节）；模式表一行 `disp.vidpn: target 0 mode list: N mode(s) from edid (N pll-usable), reported R after dedup, first WxH clk K khz (the firmware mode, the first commit keeps it), link max L khz (…)`，其后去重后的每条模式一行 `disp.vidpn: target 0 mode i: …`，共 `R` 行；最后 `disp.vidpn: monitor modes: target 0 added R of R (status 0x00000000)`。`E`、`N`、`L` 取摘要行与读进缓存那一行，`R` 是 `target 0 mode i` 的行数，首条是固件模式。

   开发板实测：Linkr 接第一个口时 `E` = 256、`N` = 11、`R` = 10、`L` = 340000，与 Linkr 接第二个口时 `target 1 mode list` 那一行的条数相同；去重后的 10 行里 1080p60 总 2200×1125、60 Hz、行频 67 500 Hz，1080p30 总 2200×1125、30 Hz，720p 总 1650×750，1360×768 总 1792×795，1600×1200@30 报告为 30 Hz。Pixio 接第一个口时 `E` = 384、`N` = 12、`R` = 10、`L` = 600000，首条 3840×2160 594 000 kHz。

   读失败时 `read once over ddc` 那行是 `W`、`0 byte(s) cached`，描述符返回 `no EDID cached yet -> generic monitor`，目标 0 退回接管模式（与开关为 0 时相同）。原因在前面的 `disp.ddc:` 行。

3. 看启动后的第一次提交。

   结果：有一行 `disp.mode: port 0 keeps the firmware timing: WxH clk K khz total HxV is what the firmware set (snapshot clock K khz); no register written, the window is 1:1 with the active area, phy0 untouched, recorded as the applied mode`，宽高、时钟与总尺寸都是固件模式（Linkr 是 `1920x1080 clk 148500 khz total 2200x1125`）。只有桌面与固件模式 1:1 时才沿用，所以这一步之前先按上面的约定把桌面存成固件模式。从重启设备到换 720p 之前，不应有 `disp.phy: port 0` 行、`port 0 commit` 行与 `prep check` 行。Linkr 接第一个口时截图是固件模式的桌面，没有断一下信号（Linkr 接第二个口时截到的是第二个口，只备查）。

4. 换到 720p，再换到 1080p，最后恢复开始时的模式（固件模式；Linkr 接第一个口时就是 1080p，这一下什么也不改）：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Query
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1280 -Height 720 -Hz 60 -Native -Display <显示名>
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width 1920 -Height 1080 -Hz 60 -Native -Display <显示名>
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Width <开始时的宽> -Height <高> -Hz <刷新率> -Native -Display <显示名>
   ```

   结果：成功时依次有 `port 0 prep check: firmware state ok, nothing written (…)`、`disp.phy: port 0 cmn init start (tmds 742500 khz, bpc 8, …)`（码率是 8 位色深时像素时钟 74 250 kHz 的 10 倍）、`step 4/8: ropll entry (mdiv 124 pdiv 1 refdiv 1 sdiv 7 sdm_en 1)`、`pll locked`、`disp.vop2: port 0 light up 1280x720 rgb 8 bit: …`、第二行 `prep check`、`lane locked`、第 6 步 `disp.mode: port 0 layer: L closed (…); the window description 1280x720 pitch 5120 target rect (0,0,1280,720) in 1280x720 waits for the new scan address of commit #N, …`、`port 0 commit: 1280x720 clk 74250 khz vic 4 applied (…)`。`L` 是当前桌面窗口的名字（AFBC 桌面是 `CLUSTER2`，线性桌面是 `ESMART2`）。换到 1080p 时 `step 4/8` 是 `mdiv 123 pdiv 1 refdiv 1 sdiv 3 sdm_en 1`，第 6 步的描述是 `1920x1080 pitch 7680 target rect (0,0,1920,1080) in 1920x1080`，提交行 `port 0 commit: 1920x1080 clk 148500 khz vic … applied`。第 6 步只关窗口、记下描述，窗口由送来新主表面的翻页按整张表写（第 9 步）。Linkr 接第一个口时两次的截图都没有画面错乱。

   上一次换模式失败、重写回线程还在时，拿锁之前先有 `port 0 retry: cancelled after … vsync(s), no second write back` 与 `port 0 retry thread stopped (commit)`。

5. 720p 下把拓扑改为只用第二台：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-topo.ps1 -Mode single -Target 1
   ```

   结果：有一行 `disp.vidpn: commit: port 0 scan address 0x… -> 0x… (firmware framebuffer) confirmed: target 0 left the topology (source … -> none); port 0 mode 1280x720 pitch 5120 (applied by the port 0 mode change) fits the framebuffer WxH pitch P; mst and cfg_done only, timing unchanged`，`W`×`H` 是开始时第一个口的目标时序（固件模式）、`P` = `W` × 4（Linkr 是 `1920x1080 pitch 7680`，Pixio 是 `3840x2160 pitch 15360`），新地址是 `FwScanPa`。第一个口仍输出 720p，内容是固件帧缓冲（开发板实测是全黑），行距不等、画面是斜的，属预期。

6. 先把桌面存成固件模式（同第 1 步之前的约定），换到 720p 后重启 GPU 设备，再在不改模式时重启一次：

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：停止设备时系统先把目标 0 撤出拓扑，驱动把第一个口的扫描地址换成固件帧缓冲：`disp.vidpn: commit: port 0 scan address 0x… -> 0xF (firmware framebuffer) confirmed: target 0 left the topology (source 1 -> none); …`。换过模式时随后依次有 `disp.hpd: poll thread stopped`、`disp.phy: port 0 relock (stop): re-running the phy init at K khz (pll, then lanes)`、`relock (stop) done: pll locked and lanes ready at K khz`、`port 0 restore (stop): phy0 relock clock K khz from exact`、`port 0 restore (stop): phy0 relock K khz ok, if 2: …`、`port 0 restore (stop): esmart2 9: …, esmart3 6: …, scan address F -> firmware framebuffer F: already the firmware framebuffer, not written`（桌面窗口从 CLUSTER2 搬回 ESMART2 时用的已是固件帧缓冲的地址）、计数行 `75 written, … already equal, 0 skipped, 2 commit(s), 12 phy0 item(s) not written one by one (phy0 re-initialized), 0 no-clock refusal(s)`（没有 `hdmi0 block skipped`）、`restore (stop) done: cfg_done self cleared …`、`disp: port 0 released: scan address is already the firmware value 0xF (no write)`（开发板实测：每一次停止设备都是这三行）。`K` 是固件像素时钟，取重启之后新起的这一次读回的固件时序（写回把固件状态整组写回）；`F` 是 `FwScanPa`，取新起的这一次的接管行。75 是 87 项除去 PHY0 的 12 项（开关 `ColorTransform` 缺省为 1 时含 3D 表控制寄存器；为 0 时是 74）。画面回到固件模式的固件画面，换模式与停止之间没有画面错乱。

   不改模式时写回第一行是 `port 0 restore (stop): phy0 untouched since the snapshot, not re-initialized`，没有 `disp.phy:` 行；计数行 `75 written, N already equal, 0 skipped, 2 commit(s), 12 phy0 item(s) not written one by one (phy0 not re-initialized), 0 no-clock refusal(s)`，紧跟差异行 `T of 75 written item(s) differ from the snapshot: …; by group grf 0, if 0, vp2 0, hdmi0 H, layer …`。`T` 加 `N` 等于 75；GRF、接口位与 VP2 时序三组都是 0；HDMI0 至多一项，只能是 `hdmi0 0xaa8`（`PKTSCHED_PKT_EN`）的音频包位，`^` 之后只含 ACR 0x2、音频采样 0x4、音频元数据 0x100 与音频信息帧 0x8000；窗口块与层序的项可以不同。这几行合起来证明"不改模式时，时序、出口与 HDMI 链路写回同值"，PHY0 一位不写。驱动不写差异行时这一步判 `INVALID`。桌面不是固件模式 1:1 时重启之后的第一次提交只做第 6 步（改窗口），所以先存成固件模式。

   开发板实测（Pixio 接第一个口，桌面 1920×1080 缩放到 3840×2160）：两次不改模式的写回都是 `75 written, 62 already equal`（当时的驱动还不写差异行）。按代码，13 项不同里能确定的 12 项是：CLUSTER2 6 项——桌面在接管时搬到 CLUSTER2（`desktop switch -> cluster2 (takeover)`），停止设备时搬回 ESMART2 只关 CLUSTER2 的使能位（`desktop switch back -> esmart2 (stop)`），缩放模式、行距、窗口尺寸、缩放系数与 `CLUSTER_CTRL` 的 bit1 留着桌面的值；混合器 5 的四个 Alpha（CLUSTER2 作桌面时写的）；光标 ESMART3 的 `CTRL0`（解绑光标只写 `WIN_EN`、Alpha 与 `CTRL1` 的读通道号，CSC 位留着）；HDMI0 `PKTSCHED_PKT_EN` 的音频包位（点亮后按显示器配置音频包，停止设备按设计不关音频，快照里这几位是关的）。第 13 项从日志推不出，看差异行。所以桌面在 CLUSTER2 时达不到"75 项都同值"，判据读差异行判是哪几组不同。

7. Pixio 接第一个口（对调线缆一次，做完复原）：

   结果：开机 `port 0 snapshot clock check ok: 594000 khz`；`target 0 mode list: 12 mode(s) from edid (12 pll-usable), reported 10 after dedup, first 3840x2160 clk 594000 khz (the firmware mode, the first commit keeps it)`，与 Pixio 接第二个口时的表按宽高与整数刷新率逐条相同；其后 `target 0 mode 0: 3840x2160 reported as total 4400x2250, 60 hz, hsync 135000 hz, pixel 594000000 hz`。第一次提交是 `port 0 keeps the firmware timing: 3840x2160 clk 594000 khz total 4400x2250 …`，没有 `port 0 commit:` 行。`gpudiag link` 显示端口 0 扰码开，`scdc40` 低 4 位是 `0xF`，`sink_ver` 不是 EDID 的字节（不是 `0x90`）。在显示设置里换到 1920×1080 再换回 3840×2160，两次各一行 `port 0 commit: … applied`；`disp.hdmi: port 0 link set:` 两行里 `sink version 1`、`scdc tmds_config` 的读数合法（没有 `(not valid)`）。按一次 Pixio 的电源键，日志写出守护重写（`scdc watch port 0: … -> rewrite the sink tmds config`）或 HPD 掉了又接上，之后第一个口回到 3840×2160@60。

8. 第一个口换成另一台显示器：Pixio 接第一个口开机（固件 4K60），运行中拔线换 Linkr，再重启设备一次。

   结果：停止设备有一行 `W`：`port 0 restore (stop): the display on port 0 changed (the edid is different): snapshot edid 384 byte(s) 0x…, current edid 256 byte(s) 0x… (has edid 1, link max 340000 khz, scdc declared 0); write-back clock 594000 khz, current pixel clock 148500 khz; disposition: keep the current mode (the sink link max is below the write-back clock)`，随后一行 `I`：`the snapshot timing is not written back (keep the current mode …); the current mode is kept, the scan address … -> firmware framebuffer …`。这一档没有写快照的任何一项，PHY0 没重走。`gpudiag link` 显示端口 0 扰码关；没有 `scdc tmds_config 0x00 -> 0x03` 这一行。Linkr 截图是桌面。

   换线之后不再换线（Linkr 仍接第一个口）重复一次重启设备：日志里没有 `the display on port 0 changed` 这一行，写回与平常逐笔相同。

9. 换分辨率（含缩放）：扩展模式，第一个口依次切 1280×720、1920×1080（换时序，`-Native`），再把源换成 3840×2160、目标保持
   1920×1080（缩放）一次，切回 1920×1080，最后恢复开始时的模式。

   结果：每次换模式有一行 `disp.mode: port 0 layer: L closed (…); the window description WxH pitch P target rect (…) in
   WxH waits for the new scan address of commit #N, the flip writes the whole window table with the address in one cfg_done`
   （`L` 是当前桌面窗口，`CLUSTER2` 或 `ESMART2`），随后同一次切换的 `disp.flip: port 0 window description of commit #N:
   the whole window table is written by a flip (buffer WxH pitch P layout …, desktop window …)` 一行（或每帧路径的
   `flip issued`）在一帧之内到达；Linkr 接第一个口时截图是按新几何出图的桌面。日志没有 `port 0 window description … not written after`
   一行，内核日志 E 0。源换成 3840×2160、目标保持 1920×1080 的那一次与切回 1920×1080 的那一次都不换时序（走只做第 6 步的
   `layer only` 一档），描述行是 `disp.mode: port 0 commit: layer only: the window description 3840x2160 pitch 15360 (target rect
   (0,0,1920,1080) in 1920x1080) is recorded, waiting for the new scan address of commit #N; no register written`，整表写仍由
   这次提交的翻页完成（开发板实测 30.26.1214.1709：`disp.flip: port 0 window description of commit #6: the whole window table
   is written by a flip (buffer 3840x2160 pitch 15360 layout afbc, desktop window 6)`）。

10. 宽度不是 64 倍数的模式与表外码率：扩展模式，第一个口依次切 720×576@50、720×480@60、1360×768@60、1024×768@30（`-Native`），每次间隔不少于 10 秒（切片里每档单独一步，切换之后等 2 秒取日志，两步之间另有约 20 秒的投递与取回），最后恢复开始时的模式。每一档只在第一个口的模式表里有时才切（`display-mode.ps1 -ListModes` 列出的 `MODE WxH@Hz`，刷新率差 1 Hz 以内算同一档）；没有时那一档写 `SKIP-MODE`，这一档的判据各判 SKIP。开发板实测：Linkr 接第一个口时四档都在表里；Pixio 接第一个口时只有 720×480（59.94 Hz）。

    结果：每次 `disp.vidpn: commit: source … stride S` 的 `S` 与第 6 步窗口描述行 `port 0 layer: L closed (…); the window description WxH pitch P …` 的 `P` 相等（720 宽 3072、1360 宽 5632）；`surf alloc … WxH … pitch Q` 的 `Q` 与 `disp.flip: port 0 window description of commit #N: the whole window table is written by a flip (buffer WxH pitch Q layout …` 一行按主表面布局核：线性时 `Q` = `S`，AFBC（桌面缺省）时 `Q` = ⌈W ÷ 16⌉ × 64（720 宽 2880、1360 宽 5440），窗口表按缓冲的布局与行距写，不按 `P` 扫；停止设备的计数行 `downgrade_pitch=0`。1024×768@30 的 `step 4/8: ropll entry (mdiv 109 pdiv 1 refdiv 1 sdiv 15 sdm_en 1)`，`pll locked (grf status 0x0000000c phy_clk_rdy 1 pll_lock_done 1, …)`，随后 `lane locked` 与 `port 0 commit: 1024x768 clk 32500 khz vic 0 applied (…)`。日志没有 `failed at` 与 `writing the snapshot back`，Linkr 接第一个口时截图是不斜的桌面。第二个口切 720×480@60（`-Native`）时 `disp.vop2: layer: window 1 port 1 plan: … mode 720x480 pitch 3072`（AFBC 桌面缺省在 `CLUSTER1`，窗口号 1），随后恢复第二个口开始时的模式。

11. 不换模式的提交之后的音频（Pixio 接第一个口、带两个音频节点的 ACPI 表）：冷开机、只改源分辨率、`HdmiTestMask` = 1 模拟拔插、重启 GPU 设备四种情形，判据见 [HDMI 音频 › 音频包与时钟再生 › testing.md](../../audio/packets/testing.md) 的开发板验证第 10 条。本模块要看的是：这四种情形下第一个口的提交行与改动前相同（`layer only`、`no register written` 或 `keeps the firmware timing`，没有多出的 `port 0 commit: … applied` 与 `disp.phy: port 0` 行），音频的写入只出现在 `disp.audio: port 0 config` 行里。模拟拔插一档：显示器一拔，驱动按 `Port0PowerOff` 关第一个口；接回时先短暂锁 PHY0 读 EDID，再重新上电。这一段的 `disp.phy: port 0` 行是关口与上电本身，从 `disp.power: port 0 on done: all steps done` 之后起看。重启 GPU 一档：第一个口通过电之后，停设备的写回会按快照重建 PHY0（`relock (stop)`），从写回的计数行 `port 0 restore (stop): N written, …` 之后起看。

12. 显示器关开与关停中的换模式（第 1 步进待机之前关窗口的三种情形，唤醒经同一入口）：`monitor-power.ps1 -Off`，再 `-On`；再 `-Off`，显示器关着时 `display-mode.ps1 -Width 1280 -Height 720 -Hz 60 -Native` 换模式，再 `-On`，最后恢复开始时的模式。关开显示器由 `monitor-power.ps1` 做，`display-mode.ps1` 没有 `-Off`、`-On`。`monitor-power.ps1` 每次约 14 秒，进待机与唤醒的行都在它返回之前到（开发板实测），之后等 3 秒再取日志；切片里每一下是单独一步，两下之间另有每步约 20 秒的投递与取回。

    结果：内核日志没有 `desktop window was not closed before standby` 与 `cfg_done after closing the desktop window did not self clear`；两次唤醒的第 1 步各有一行 `disp.mode: port 0 …: WxH: the desktop window N is already closed and vp2 is in standby (dsp_ctrl 0xD): nothing to close, no wait`（`SKIP`），`D` 是那一次进待机写下的值，取进待机那一行 `disp.vop2: port 0 standby committed: dsp_ctrl 0x… (readback 0x…) -> 0xD, …`（开发板实测 Linkr 接第一个口时是 `0x8001000f`）；`disp.vop2: port 0 standby: already in standby` 照旧；Linkr 接第一个口时每次唤醒之后截图是桌面。

13. 固件把第一个口克隆成 4K、接收端收不下：第一个口接的显示器链路上限低于固件的像素时钟，整板重启（开发板实测的接法：Linkr 接第一个口、Pixio 接第二个口，固件把第二个口的 4K60 克隆到第一个口）。第一个口接的显示器收得下固件时序时（快照时钟核对通过、没有 `phy0 is not driving a pixel clock`）没有这个情形，这一步整步判 SKIP。

    结果：取快照一行是 `port 0 snapshot: phy0 is not driving a pixel clock (pcg clk_en 0; phy0 readback 298858 khz, vp2 timing 594000 khz, dclk_vop2 mux M): no firmware mode, mode switches program phy0 from scratch, write backs relock phy0 at 594000 khz`，计数行没有 `mode switches refused`，没有 `snapshot clock check FAILED`。第一个口报接上、系统提交 1920×1080 之后依次有第 2 步的 CRU 一行（`port 0 cru 0x4c0 … -> [11] = 1 (phy pixel clock)`）、`disp.phy: port 0 cmn init start (tmds 1485000 khz, bpc 8, …)`、`pll locked`、`lane locked` 与 `port 0 commit: 1920x1080 clk 148500 khz … applied`，没有 `refused at step 0`；Linkr 截图是 1080p 桌面。`M` 记进验证记录。

### 时序不变、只换窗口（复制模式改分辨率）

这一组判据针对复制模式下在设置页改分辨率：提交先到、新主表面的翻页后到，两个口都不能在旧缓冲上先套新几何。

1. 复制 1920×1080 后依次改 1280×720、1920×1080、1600×900、1280×720（复制之后第一个口跟着复制组的源，显示名在切换之后重新查询），每次 Linkr 截图。截图里没有错乱帧：目视没有重复与错位，截图文件大小与相邻帧相近（开发板实测的错乱帧是 361 KB 与 33 KB，相邻正常帧约 115 KB）。1600×900 两台显示器的模式表里都没有，按 `DISP_CHANGE_BADMODE (-2)` 拒绝，属正常。被拒之后桌面仍是 1920×1080，再改 1920×1080 是同一模式、系统不提交，判不到翻页写整表的行，所以最后一下改回 1280×720；被拒的那一下与它在同一步里前后相接。
2. 每次切换的内核日志：
   - 第一个口只有翻页写窗口：先有第 6 步的关窗口行（`port 0 layer: L closed (…); the window description …`）或只换窗口的描述行（`layer only: the window description …`），同一次切换的 `disp.flip: port 0 window description of commit #N: the whole window table is written by a flip (…)` 一行（或每帧路径的 `flip issued`）之前没有另一笔按新几何写窗口的行。
   - 第二个口没有 `layer unbind (window … port 1)` 一行；有 `port 1 window description (commit): … the flip that brings a buffer of this size writes the whole window table` 一行，随后同一次切换的 `disp.flip: port 1 window description of commit #N: the whole window table is written by a flip (…)` 一行（或每帧路径的 `flip issued`）写的是新主表面。
   - 没有 `port 0 window description … not written after … ms` 一行。
   - 内核日志 E 0。
3. 扩展模式下用 `display-mode.ps1` 改分辨率一次：两个口正常出图，有一行 `port 0 commit:`，内核日志 E 0；最后恢复开始时的模式（拓扑改过，第一个口的显示名重新查询）。
4. AFBC 桌面（AFBC 主表面打开，第一个口的时序固定在 1920×1080 不变，接法不固定）：`display-mode.ps1 -Display <第一个口的显示名> -Width 1280 -Height 720 -Hz 60`，5 秒后会话 1 画纯色 `203040`（整屏一种颜色，不变化），Linkr 截图（Linkr 接第一个口时截到的是这一屏）。
   - 截图判读 `[32,48,64]` 占比不低于 95%；切回 1920×1080 之后再判一次。
   - 每次切换的内核日志在 `layer only: the window description 1280x720 pitch 5120 … is recorded` 一行之后（切回时是 `1920x1080 pitch 7680`），没有 `port 0 window description … not written after` 一行。
   - 停止设备的计数行 `flip_downgraded` 为 0。

### 出现就说明有问题的行

| 日志行 | 级别 | 说明 |
|---|---|---|
| `disp.mode: port 0 snapshot clock check FAILED: NOCLOCK\|UNREAD …` | E | 两个时钟量都是 0（PHY0 的 12 项没取全，或 VP2 时序读回不可用而 PHY0 又没在出像素时钟），之后换模式都在第 0 步拒绝 |
| `disp.mode: port 0 commit: WxH clk K khz refused at step 0: no relock clock (NOCLOCK\|UNREAD: …)` | E | 同上，换模式时那一行（只写第一次） |
| `disp.hdmi: port 0 prep check refused: …` | E | 固件做的一次性准备对不上，换模式一笔不写 |
| `disp.ddc: port 0 offset 0x…: read\|write offset refused: …` | E | hdmi0 访问白名单拒了一笔，EDID 读取判失败 |
| `disp.child: descriptor: uid 0 (hdmi0) edid read once (<direct/phy lock/refused>): status 0x…, 0 byte(s) cached[ (<原因>)]` | W | 第一个口接着显示器而 EDID 没读到（读失败或被拒），目标 0 退回接管模式。第一个口空着时是 `(no sink)` 的 `I` 行，不属此列 |
| `disp.phy: port 0: phy_clk_rdy poll timeout …` / `disp.phy: port 0: phy_rdy \| pll_lock_done poll timeout …` | W | PHY0 等锁定或等 lane 就绪超时 |
| `disp.phy: port 0: pll_lock_done is still 0 after phy_clk_rdy (grf status 0x…, tmds … khz, mdiv … sdiv … sdm_en …); the lane step waits for it` | W | 锁相环相之后锁相环尚未锁定；随后多半是 lane 相超时、换模式按快照写回。行里的码率与参数交给锁相环模块 |
| `disp.phy: port 0 relock (…) FAILED at …` | E | 写回时 PHY0 重走失败，第一个口可能黑屏 |
| `disp.mode: port 0 restore (…): phy0 not re-initialized: relock clock 0 khz …` | E | 要重走 PHY0 却没有写回用的时钟（正常不会出现） |
| `disp.vop2: port 0 cfg_done TIMEOUT (polls … ms[, write group NOT issued]): standby cleared, vp timing on` | W | 换模式写 VP2 时序的一步提交位没有自清（超时） |
| `disp.mode: port 0 layer: … no layer register written` / `… rejected by the geometry check` | W | 换模式第 6 步失败 |
| `disp.mode: port 0 commit: … refused at step 0: the new window is longer than …` | W | 第 6 步没有够长的缓冲可扫，换模式一笔没写；正常路径上这种模式不进表 |
| `disp.mode: port 0 commit: WxH is not in the target 0 mode list (requested N hz, M mode(s) from edid); no hardware change` | W | 系统提交的宽高不在目标 0 的模式表里，不动硬件 |
| `disp.vidpn: commit: target T pinned mode WxH total HxV pixel P hz vsync N/D is not one of the K mode(s) reported for this target (…): rejected …` | W | 钉住的目标模式不在该目标报告给系统的模式表里，整次提交按不支持拒绝、一笔硬件都不写；同一目标只写第一次 |
| `disp.hdmi: port 0 link set: … scdc tmds_config 0x… (not valid) …` | I | 端口 0 的 SCDC 读数仍不合规范：丢弃那一笔没起作用，设 `HdmiTestMask` = `0x400` 看 `scdc diag: port 0` 行 |
| `disp.mode: port 0 restore (…) incomplete: …` | W | 写回不完整。只有 `NOT self cleared (port may be in standby)` 且端口在待机时是预期结果 |
| `disp.mode: port 0 item skipped (…): block … slot … off …` | W | 写回或快照跳过了一项，行里写出是哪一项 |
| `disp.mode: port 0 retry: no vsync in the 10000 ms after the write back …` | W | 写回之后第一个口 10 秒没有垂直同步 |
| `disp.mode: port 0 retry thread did not exit within 5000 ms after cancel (…)` | E | 重写回线程没等到退出 |
| `disp.mode: port 0 commit: WxH clk K khz refused: the retry thread of an earlier failure did not exit …` | W | 因上一行，这次换模式拒绝 |
| `disp: context kept: the port 0 retry thread has not exited …` | E | 停止设备时线程还在，上下文故意不放 |
| `disp: port 0 release FAILED: … (leaked on purpose, VOP2 may still scan it): reboot required` | E | 交还未经确认，置 `Dev->Leaked`，要重启开发板 |
| `disp.vidpn: commit: port 0 scan address kept at 0x…, not switched to the firmware framebuffer …` | W | 目标 0 离开拓扑时端口 0 没换到固件帧缓冲，停在源的旧缓冲上 |
| `disp.mode: port 0 restore (…): the display on port 0 changed (…): …` | W | 第一个口的显示器换过了：行里写出两份 EDID 的长度、快照与当前的像素时钟、选的处置 |
| `disp.hdmi: port 0 link set: the sink declares no scdc, the scrambler is not turned on and the sink scdc is not touched (pixel … khz)` | W | 防御性关口，正常路径不会触发：看到这一行说明上游又送来一个扰码格与 SCDC 声明不一致的链路计划 |
| `disp.mode: port 0 commit: layer only: the window description … is recorded, waiting for the new scan address of commit #N; no register written` | I | 正常：提交只记下描述，等翻页带来新主表面。随后没有 `port 0 window not written` 以外的写窗口行；描述 2 秒没写成时有 `port 0 window description … not written after … ms` |
| `disp.flip: source N flip (#K of this reason): port 0 window not written (<原因>): …` | I | 这一笔不写第一个口。提交之后先到一笔旧尺寸或更早提交的缓冲时出现属正常；此后一直有这一行、并出现 2 秒那一行时，窗口停在关着或旧几何上 |
| `disp.mode: port 1 window description (commit): … of commit #N; the flip that brings a buffer of this size writes the whole window table` | I | 正常：提交只记下第二个口的描述，窗口由送来新主表面的翻页按整张表写，没有解绑 |
| `disp.vop2: layer unbind (window … port 1)` | I | 第二个口解绑。换分辨率时出现说明走了旧的"先关窗口再开"路径，按判据 2 判不通过 |

- 换模式与写回的判据要看 `ms` 与轮询次数：提交位按 `RkgDispVpPollCfgDone` 最多等 100 ms、每次 5 ms，超时就是那一步失败。
- 值行与计数行是两行：合成一行会超过 `GpuLog` 的单行上限，末尾的计数被截掉。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-HDMI-P0SW[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行取 `README.md` 的代码位置表里属于本模块的驱动文件；`dispout.h` 与 `dispout_regs.h` 是显示各模块共用的公共头，`test/hosttest_disp.c` 是主机自测，都不写进表。这些驱动文件与别的显示模块共用（同一内核驱动按机制拆文件、文件内按函数分模块），路径只能写到文件，别的模块改动这些文件时本模块的读数同样会变旧。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_calc.c`、`gpu-win:driver/dispout_mode.c`、`gpu-win:driver/dispout_vidpn.c`、`gpu-win:driver/dispout_core.c`、`gpu-win:driver/dispout_hdptx.c`、`gpu-win:driver/dispout_hdmiqp.c`、`gpu-win:driver/dispout_ddc.c`、`gpu-win:driver/dispout_flip.c`、`gpu-win:driver/dispout_hpd.c`、`gpu-win:driver/dispout_child.c`、`gpu-win:driver/dispout_vop2.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test\run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `takeover` | 切片 | `DSP-HDMI-P0SW:takeover` | — |
| `mode-720p-topo` | 切片 | `DSP-HDMI-P0SW:mode-720p-topo` | — |
| `stop-restore` | 切片 | `DSP-HDMI-P0SW:stop-restore` | — |
| `resolutions` | 切片 | `DSP-HDMI-P0SW:resolutions` | — |
| `odd-timings` | 切片 | `DSP-HDMI-P0SW:odd-timings` | — |
| `standby-wake` | 切片 | `DSP-HDMI-P0SW:standby-wake` | — |
| `clone-oversize` | 切片 | `DSP-HDMI-P0SW:clone-oversize` | — |
| `clone-flip-window` | 切片 | `DSP-HDMI-P0SW:clone-flip-window` | — |
| `afbc-solid` | 切片 | `DSP-HDMI-P0SW:afbc-solid` | — |
| `attended-pixio` | 切片 | `DSP-HDMI-P0SW:attended-pixio` | — |
| `attended-pixio-port0` | 切片 | `DSP-HDMI-P0SW:attended-pixio-port0` | — |

- 切片按“开发板判据”一节的步骤分：`takeover` 是第 1～3 步，`mode-720p-topo` 是第 4、5 步，`stop-restore` 是第 6 步，`resolutions` 是第 9 步，`odd-timings` 是第 10 步，`standby-wake` 是第 12 步，`clone-oversize` 是第 13 步，`clone-flip-window` 与 `afbc-solid` 是“时序不变、只换窗口”一组，`attended-pixio` 是第 7、8、11 步，`attended-pixio-port0` 是第 7、11 步。
- `attended-pixio-port0` 是去掉换线的短版：开始前 Pixio 接第一个口、Linkr 接第二个口，运行中只按一次 Pixio 的电源键，判据照 `attended-pixio` 去掉第 8 步那几条。第一个口给 Linkr 的 5V 不通时用它（开发板实测：第一个口 +5V 的二极管开路，Linkr 在第一个口没有 HPD 与 EDID，第 8 步的换线做不了）。第 8 步与 `clone-oversize` 记为已知限制：这块板第一个口的 +5V 按永久损坏处理。两步要的其实是"第一个口上一台链路上限低于 594 MHz 的显示器"，切片按读数认显示器，换一台自带电源的 1080p 显示器或电视接第一个口也能跑。
- `attended-pixio` 要人在场换线、按电源键，须人工在场运行；它的判定只取 testing.md 第 7、8 步的日志行与第 11 步“没有多出的提交与 PHY0 行”，音频写入行只记录。
- `afbc-solid` 的截图判读（纯色占比不低于 95%）在证据里由读证据的人判；切片自己判日志行与停止设备的计数。
- 第 2 步的 `disp.mode: port 0 cru …` 一行属于换模式第 2 步的端口复用，判据文件写在 `clone-oversize`；主机单测 `DSP-HDMI-P0SW port0 4k60` 与 `DSP-HDMI-P0SW port0 relock` 已覆盖对应的纯函数。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.1143 | 开发板实测：描述的九节中八节通过。描述符读到 Linkr 的 EDID、模式表 4 档；第一次提交保持固件时序；换到 720p 与换回 1080p 六步都成功；720p 下只用第二台时只换扫描地址；720p 下停止设备按快照时钟重走 PHY0；不改模式停止时 `38 already equal`（当时项表 50 项）、PHY0 不写。"换模式中途失败"无法人为触发 |
| 2026-10-29 | 0.0.1029.1713 | Pixio 接第一个口开机：固件 4K60 的接管通过，快照时钟 594 000 kHz 核对通过；约 6 秒后系统提交 1080p，六步成功；链路设置读回 `scdc tmds_config 0x90 (not valid)`，是 Pixio EDID 的末字节 |
| 2026-10-30 | 0.0.1030.33 | 4K60 判据 1：平时接法目标 0 模式表 4 档、首条 1080p60，与改动前相同；短回归 0 失败。判据 2（Pixio 接第一个口）：固件 4K60 接管，`snapshot clock check ok: 594000 khz … matches all 12 phy0 items`；切 4K60 后 `pixel_khz 594000 … scrambler on … scdc21 0x01`，4K60 与 1080p 来回切都成功；按 Pixio 电源键后守护重写 `tmds config bits lost … -> rewrite the sink tmds config` |
| 2026-10-30 | 0.0.1030.321 | 判据 1 通过；判据 2 蓝屏 `0x0000003B`：进"在等"取时刻把 `KeQueryInterruptTimePrecise` 的输出指针传成 `NULL`，出错指令 `str x0,[x19]`、`x19 = 0`，栈上 `RkgDispPort0SetMode`。改为经 `GpuNow100ns()` 取时刻，差值由 `RkgDispCalcQpcAgeMs` 计算；改过之后未上板 |
| 2026-10-30 | 0.0.1030.925 | 判据 2 通过（`Port0FwBufTestBytes` = 1228800）：两轮 1080p → 720p → 1080p 没有蓝屏；第二次切换出现 `layer OFF (enable bits 0): waiting for a buffer of at least 8294400 bytes`，下一次翻页 `port 0 layer opened at 0xd76ac000`，两轮从关到开都是 15.8 ms；Linkr 截图是 1080p 桌面 |
| 2026-10-30 | 0.0.1030.2350 | 主机单测：写回前判显示器换过没有、收不下快照的时序就不写回那一档、没声明 SCDC 时扰码不开；`hosttest_disp` 2221 ok（`DSP-HDMI-P0SW port0 write back` 47 条）、`edid_test` 1287 checks、`hosttest_core` 2810 ok、`SELFTEST: PASS`、两个变体 0 警告。未上板 |
| 2026-10-31 | 0.0.1031.48 | 写回保护的判据 1 通过（平常接法，复制模式）：重启 GPU 设备、原地升级、重启开发板，每次写回写同值（`already equal` 等于 `written`）、`1 commit(s)`，链路 `148500 khz … scrambler off … nothing written`，没有 `the display on port 0 changed` 行，Linkr 截图是桌面。换显示器的判据 2 要插拔，未做 |
| 2026-10-31 | 0.0.1031.404 | 主机单测：快照加 CLUSTER2、CLUSTER3 的窗口项与混合器 4、5 的 Alpha（84 项，提交点移到倒序第 71 项），写回先关两个 Cluster；`hosttest_disp` 2240 ok（`DSP-HDMI-P0SW snap` 115 条、`DSP-HDMI-P0SW port0 cluster snap` 9 条）、`hosttest_mpo` 316 ok、`edid_test` 1287 checks、`hosttest_core` 2810 ok、正式构建两个变体 0 警告。未上板 |
| 2026-10-31 | 0.0.1031.843 | 主机单测：第 6 步与"在等"的打开、回退按当前桌面窗口分流，失败写回把桌面记录迁移回 ESMART2，光标读通道号按桌面窗口取字段；`hosttest_disp` 2280 ok（`DSP-HDMI-P0SW port0 desk layer` 10 条）、`hosttest_mpo` 323 ok、`edid_test` 1287 checks、正式构建两个变体 0 警告。未上板 |
| 2026-11-01 | 0.0.1101.2011 | 插拔判据通过：不接显示器开机后接 Linkr，第一个口出 1080p60 桌面；Pixio 热插到第一个口时模式表有 3840×2160@60（固件画面缓冲 640×480），切 4K60 与切回 1080p 都出画面；Pixio 在第一个口开机（固件 4K60）后换成 Linkr，再重启 GPU 设备，日志有换过显示器的 `W` 行，快照时序不写回，第一个口不开扰码、没有 SCDC 写入，Linkr 是桌面。不接显示器开机时，接管写一条快照时钟核对失败的 `E` 行（固件点的是 25 175 kHz），接上显示器时再核对通过 |
| 2026-11-01 | 0.0.1101.2156 | 主机单测：目标 0 的模式表改为按 EDID 生成、与目标 1 同一条规则，换模式按宽高与整数刷新率挑；`hosttest_disp` 2363 ok（`DSP-HDMI-P0SW port0 edid table` 13 条）、`edid_test` 1287 checks、`hosttest_mpo` 520 ok、`SELFTEST: PASS`、两个变体 0 警告。按两份 EDID 计算：Linkr 11 条、去重后 10 条；Pixio 12 条、去重后 10 条。未上板 |
| 2026-11-01 | 0.0.1101.2328 | 主机单测：源模式报分配行距、两个口的窗口行距跟随扫描缓冲（`DSP-HDMI-VP window pitch` 32 条）；锁相环算式只用表里出现过的后分频、连分数补除以 0 的防护（`DSP-HDMI-PHY pll sdiv` 21 条）；1080p30 的配置值与 1080p60、720p30 逐项对照（`DSP-HDMI-P0SW port0 1080p30 config` 6 条）。`hosttest_disp` 2422 ok、`edid_test` 1287 checks、`hosttest_mpo` 520 ok、`hosttest_core` 3827 ok、`SELFTEST: PASS`、两个变体 0 警告。未上板 |
| 2026-11-08 | 未生成驱动包 | 主机单测：第一个口按缩放计划出图（`DSP-TOP-VIDPN port0 scale` 13 条）：源 3840×2160 缩到目标 0 的 1920×1080@60 判"只做第 6 步"、1:1 的 1080p 源沿用固件时序、"在等"长度 33 177 600 字节；快照的 CLUSTER2 两项缩放寄存器含 `WIN_CTRL1` 的 bit28/29。`hosttest_disp` 3190 ok、`edid_test` 1487 checks、`hosttest_mpo` 631 ok、`SELFTEST: PASS`、正式构建两个变体 0 警告。未上板 |
| 2026-11-20 | 未生成驱动包 | 主机单测：第一个口的时钟拆成两个量，三个候选（VP2 时序、1000/1001、PHY0 反算）依次核对，`DARK` / `RATE` 时按驱动自己的参数写回；第一个口换模式把 `dclk_vop2` 切到 PHY0（`CLKSEL_CON112` 的 `[12:11]`）。`DSP-HDMI-P0SW port0 relock` 77 条、`DSP-MON-HPD port0 hotplug` 45 条、`hosttest_disp` 4692 ok、`edid_test` 1668 checks、`SELFTEST-DISP: PASS`、正式构建两个变体 0 警告。未上板 |
| 2026-11-22 | 30.0.1122.433 | Pixio 接第一个口（3840×2160）、复制模式，重启 GPU 设备一次，停止设备按快照写回不跳过 hdmi0 块：满足。`port 0 restore (stop): 75 written, 63 already equal, 0 skipped, 2 commit(s), 12 phy0 item(s) not written one by one (phy0 not re-initialized), 0 no-clock refusal(s)`，没有 `hdmi0 block skipped` |
| 2026-11-22 | 30.0.1122.433 | 停止设备写回之后第一个口重新出图：满足。`scrambler on`、`scdc tmds_config 0x03 -> 0x03`，`port 0 pool ok … desktop CLUSTER2` |
| 2026-11-22 | 30.0.1122.433 | 显示器唤醒时两次尝试都失败（`DispTestCommitFail` = 32）不按快照写回：满足。`port 0 on failed (…bit5): shutting port 0 output off, clearing Tgt[0].Connected, and reporting target 0 disconnected (no snapshot write back, no 10s retry)` |
| 2026-12-10 | 30.0.1209.2345 | `attended-pixio-port0`（第 7、11 步的短版）：满足。Pixio 接第一个口、Linkr 接第二个口，固件 4K 保持（`port 0 keeps the firmware timing: 3840x2160 clk 594000 khz total 4400x2250 is what the firmware set`），4K→1080p→4K 两次提交与扰码、SCDC 都对；按 Pixio 电源键时有 `scdc watch port 0: hpd is low`，开回后 `port0: lit on, pixel_khz 594000 … scrambler on`；第 11 步四档没有多出的 `applied` 提交。判据按驱动现状修正后重判 27 条全过。第 8 步换线与 `clone-oversize` 要 Linkr 接第一个口，第一个口给接收端的 +5V 不通，没有运行 |
| 2026-12-12 | 30.26.1212.2 | `takeover`、`mode-720p-topo`、`resolutions`、`stop-restore`、`clone-flip-window`、`odd-timings`、`standby-wake` 七片全部 PASS（开发板实测）。 |
