# 模式配置的测试

本文件写 `Mode` 解析、模式表与 EDID 的单元测试和开发板验收。

- 文档号：`VDP-CFG-MODE`。

## 单元测试

- 用例在 `idd/test/idd_edid_test.cpp`，与另外三份单测编进同一个程序。
- 命令（电脑上）：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；脚本部分的倒数第二行是 `PASS vmon-config: <n> checks`，末行是 `Logs: <临时目录>`。

| 用例 | 覆盖什么 |
|---|---|
| `TestParseMode` | 合法值（含 `1280x720@60`）、首尾空白与大小写 `x`、缺 `@`、带尾巴、`0x0@60`、超大值、刷新率越界、像素时钟越界、空指针；回缺省并给原因。 |
| `TestModeTable` | 28 项、无重复、顺序按面积与刷新率；`Mode` 在表里与不在表里两种的首选下标；`BuildModeList` 在容量 0、1、28、29 时的返回个数与写入项数。 |
| `TestModeListPlan` | 输入 0、1、28、29、30 的动作、个数与首选下标（0 与 1 是开发板上系统先后给的值）；按计划填一次表核对写入。 |
| `TestEdidLayout` | 128 字节校验和为 0；头、版本 1.4、无扩展块、HDMI-a 数字输入、显示器名描述符、建立时序两字节、8 格标准时序、字节 24 的首选时序位。 |
| `TestDmtDtd` | 1920x1080@60 与 1280x720@60 逐字段等于 DMT 82 / DMT 4（= CTA-861 VIC 16 / VIC 4）的标准时序；800x600@60、1024x768@60、1280x1024@60 同样按表核对。 |
| `TestDtdFixedVectors` | 详细时序描述符的字节版面，不经过单测的解码函数：`1920x1080@60` 的 18 字节逐字节等于 CTA-861 1080p60 的常见描述符 `02 3A 80 18 71 38 2D 40 58 2C 45 00 xx xx xx 00 00 1E`（图像尺寸 `xx` 按 0 比较）；`1280x720@60`（VIC 4）与 `1024x768@60`（DMT，负极性）按标准时序手工编码的 18 字节逐字节相等。另用超过低位宽度的取值直接调 `FillDtd`，核对字节 10、11 的拆分与字节 17 的同步类型、极性。模式表 28 项按 `driver/dispout_edid.c` 的拆法解码后，前廊加同步宽小于消隐，字段等于 `BuildTiming`，字节 17 为数字分离同步、非隔行、非立体。 |
| `TestFormulaModes` | CVT-RB 公式模式的消隐常量、实际刷新率回到整 60 Hz、往返一致。 |
| `TestEdidSlots` | 台号 0～3 的序列号与名字，越界台号按最近的边界。 |
| `TestEdidRejects` | `ParseEdidPreferredMode` 对坏头、坏校验和、坏版本、全零时序、缓冲太小的拒绝原因。 |

## 开发板测试

前提与脚本见[启用策略的测试](../policy/testing.md)的"开发板测试"。

1. 模拟两个 HDMI 口与 DP 输出都没接（`HpdForceMask` = 7）后，列模式表。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -ListModes -Display \\.\DISPLAYn
   ```

   结果：`MODES count=28`，各项与[模式表](README.md#模式表)一致。
2. 依次设 `2560x1440@60`、`1920x1080@144`、`1920x1080@60`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 2560 -Height 1440 -Hz 60
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 1920 -Height 1080 -Hz 144
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Display \\.\DISPLAYn -Width 1920 -Height 1080 -Hz 60
   ```

   结果：每次 `changed=yes`；拓扑查询的模式与请求一致；日志有对应的 `SURFACE … <宽>x<高>`。
3. 改首选模式再回到缺省。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Mode 1280x720@60
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
   ```

   结果：`RESULT: applied`，日志有 `MONITOR_CREATE … mode=1280x720@60`；`-Reset` 后回到 `1920x1080@60`。
4. 设置 › 系统 › 屏幕里确认分辨率下拉有 12 种；1920×1080 的刷新率有 30、60、120、144 Hz。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1713 | 真插拔后系统里虚拟屏有 12 种分辨率，1920×1080 下 144/120/60/30 Hz；RustDesk 与锁屏正常。 |
| 2026-10-27 | 0.0.1027.2148 | `MODES count=28` 与模式表一致；三次改分辨率与刷新率都 `changed=yes`，拓扑与请求一致；`Mode` 改 `1280x720@60` 后系统随即改用该模式，`-Reset` 回到 1920×1080@60。 |
