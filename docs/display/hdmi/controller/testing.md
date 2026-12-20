# HDMI 控制器：测试

## 单元测试

能进主机单测的部分在 `dispout_hdmiqp.h` 的纯函数段：端口参数表、`RkgDispHdmiQpPortUsable`、一次性准备的核对判据、`RkgDispHdmiQpAviFrame` 与 AVI 的 VIC 规则（`RkgDispHdmiQpAviVic`、`RkgDispHdmiQpHdmiVicOf`、原因名），它们不包含 `rk3588gpu.h` 与 `ntddk.h`。

`hosttest_disp` 的 `DSP-HDMI-CTRL port0 ctrl` 组覆盖前三项：

- 端口 0 表项的每个值；端口 1 表项与起点相同；两个口都判为可用。
- GRF 核对：输入开发板原值（`CON3` `0x00002e00`、`SOC_CON7` `0x00003a00`、`CON9` `0x00001400`）应通过；逐项去掉本口的位应按块拒绝，去掉另一口的位不影响本口。
- TX_ON 核对：输入开发板原值（`GATE_CON17` `0x00000000`、`EXT_PORT` `0x3f73df24`，方向是输入）应通过；`EXT_PORT` bit9 = 0、`GATE_CON17` bit4 = 1 两组应拒绝，原因名分别是 `tx_on pin reads low`、`gpio pclk gate closed`。
- 控制器配置与清 avmute 访问的偏移都在 hdmi0 白名单里，方向也对。

`DSP-CLR-QUANT quant range` 组另覆盖 AVI 的 VIC 规则与 AVI 帧：七个原因码（`MODE`、`NONE`、`OVER127`、`HDMI_VSI`、`HDMI_ONLY`、`HDMI_NO_VSI`、`HDMI14`）各至少一格；`SinkHdmi20` 用开发板实测的 Pixio（论坛块声明 SCDC、Y420CMDB 列了 VIC）与 SAMZHE（无论坛块、Y420VDB 列了 VIC）两份 EDID 现算，Linux 与 EDK2 两种口径都核对；整帧字节与校验和逐字节核对——1080p60 的 `vic 16`（Q 缺省 `0x5d`、Q = 2 时 `0x55`）、改前 4K60 的 `vic 0 q 2`（`0x65`，开发板实测）、改后 4K60 的 `vic 97 q 2`（`0x04`；色度 BT.2020 时 `0xe4`）与 SAMZHE 4K30 的 `vic 95 q 1`（`0x0a`）；"未定"取值 VIC 0、128、255 与原因名表外值回 `unknown`。

同组另有 AVI 按 Linux 的字段与打包、控制器配置的两支：八组输入（1080p60 RGB 全范围接 HDMI 2.0 与 1.4 显示器、VIC 2 的 YCbCr 4:4:4、Pixio 4K60 4:2:0 BT.2020、详细时序 VIC 0、VIC 98、游戏内容、YCbCr 4:2:2）的 17 字节按 `hdmi_avi_infoframe_pack_only` 手算的值逐字节核对（A0、M、R、YQ、C、EC）；五个字的打包；CEA 宽高比的边界（VIC 1、3、64、65、118、127、194、202）；显示器类型按开发板实测的 Pixio EDID（HDMI 2.0）、它只留块 0 的版本（DVI）与没有 EDID（按 HDMI）；DVI 一支只写 bypass、`OPMODE_DVI` 并清信息帧使能、没有 AVI；HDMI 一支清 `OPMODE_DVI`、AVI 在第 4 笔、最后清视频通路禁用位与两个 FRL 位。

`DSP-HDMI-CTRL hdmi qp cmu guard` 组覆盖时钟守卫的判定本体（`RkgDispCalcHdmiQpCmuClocksOn`）：off 位掩码钉成 `0x2a`（bit1/bit3/bit5），等待预算 100 ms、步进 5 ms；判定按开发板实测的 `CMU_STATUS` 读数逐值核对——`0x255` 与 `0x240` 判开，`0x24a`、`0x25a`、`0x26a` 与三个单 off 位判关，全 0 与"在运行"指示位 `0x15` 判开。

`DSP-HDR-HDR10 drm infoframe` 组覆盖 DRM 静态元数据信息帧的写序列（`RkgDispCalcDrmWriteTable`）与使能位（`RkgDispCalcDrmPktEn`）：Pixio 的 30 字节帧按 dw-hdmi-qp 的打包逐字核对八个字（`0xC60`～`0xC7C`）、缺省帧、容量不足与空指针、`PKT_EN` 的 bit17 置清；另核第一个口的白名单恰好放行这八个字（`0xC5C` 与 `0xC80` 不认识），以及快照项 `PKT_EN` 的掩码含 bit17、保存值 bit17 为 0 时写回把信息帧停掉。

运行：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`hosttest_disp: N ok, 0 FAIL`，最后一行 `SELFTEST-DISP: PASS`。

## 编译

```
pwsh -NoProfile -File tools\build.ps1 -UmdDll <arm64 umd> -UmdX64Dll <x64 umd> -UmdX86Dll <x86 umd> -VulkanPkg <vulkan 包>
```

结果：`SELFTEST: PASS`，各变体 `0 errors, 0 warnings`。本模块只在 `rk3588gpu.sys` 的 ARM64 与 MCDM 两个变体里编。

## 开发板测试

第二个口由模式设置的点亮序列调用，第一个口由换模式调用。第二个口的判据：能识别模式、显示器出图、停止设备后 TX_ON 回到进入前状态。

第一个口（`FirstPortModeset` = 1、换目标 0 的模式）的判据：

- 每次换模式驱动日志有两行 `disp.hdmi: port 0 prep check: firmware state ok, nothing written (…)`（PHY0 锁相环之前一行，控制器配置开头一行），其中 `vo_con 0x0c 0x00002e00`、`soc_con7 0x00003a00`、`vo_con9 0x24 0x00001400`、`ext_port` bit9 = 1。
- 没有 `disp.hdmi: port 0 prep check refused:` 与 `port 0 hdmi0 offset … refused` 两类行。
- 没有 `disp.hdmi: port 0 tx_on:` 开头的写入行：GPIO4 一笔都不写。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-18 | 0.0.1018.214 | 第二个口 PHY 锁相、lane 就绪；控制器配置被 CMU 守卫跳过（时钟关）。第一个口桌面正常 |
| 2026-10-19 | 0.0.1019.2345 | 控制器配置实际执行，AVI 信息帧按 1080p60（VIC 16）发出；TX_ON 回读为输出高 |
| 2026-10-22 | 0.0.1022.1016 | 代码在包内，未接入调用路径：既有显示路径回归、本驱动路径开机两次的驱动日志里都没有 `disp.hdmi` 行，两条路径的行为与 0.0.1022.137 相同 |
| 2026-10-29 | 0.0.1029.17 | 第二个口点亮时控制器配置走完 `step 1/6`～`6/6`（`cmu_status 0x00000255`，三路时钟全开），AVI 帧 `type 0x82 len 13 vic 16`、Q = 0、校验和 `0x5d`，清 avmute 成功 |
| 2026-11-03 | 0.0.1103.8 | 第二个口 74.25 MHz 的四条换模式（1080p30 两条、720p60 两条）：VP 提交确认后 13~26 µs 读 `cmu_status 0x0000024a`（ipi+vidqp 关），守卫（当时读到 off 位就跳过）跳过控制器配置、换模式仍报 `applied`，画面错位/横纹/停格；同一条 720p60 隔一拍重试守卫读到 `0x240` 放行、六步走完 `0x255`；提交确认之后的图层绑定按一帧自清（像素流已在运行）。据此守卫改为等待，包 0.0.1103.330 起生效；复核判据是 74.25 MHz 换模式没有 `waiting` 与 `refused` 行、六步走完 |
| 2026-11-03 | 0.0.1103.707 | 对调线缆（Linkr 接第二个口）：第二个口切 1920×1080@30，`ctrl config guard: … clocks off (0x0a); waiting up to 100 ms`，17 ms 后 `clocks came on`，随后 `port 1 commit: … clk 74250 khz`，没有跳过行，Linkr 截图为桌面；切回 @60 正常。 |

- 前三行是 HDMI 显示驱动的记录与未接线时的回归，用来给本驱动路径的寄存器取值与顺序作对照。控制器配置由点亮与换模式两条路调用：第二个口点亮时走完六步，第一个口换模式时打印 `port 0 commit … applied`（见 [platform.md](platform.md) 的开发板实测值）。
