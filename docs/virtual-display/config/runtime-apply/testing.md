# 运行时生效的测试

本文件写配置差异、定时器分工与板上配置脚本的单元测试和开发板验收。

- 文档号：`VDP-CFG-APPLY`。

## 单元测试

- 用例在 `idd/test/idd_vmon_policy_test.cpp`；板上脚本的判断与等待在 `idd/test/test-vmon-config.ps1`，系统边界全部替换，不读写注册表与设备。
- 命令（电脑上）：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；脚本部分的倒数第二行是 `PASS vmon-config: <n> checks`，末行是 `Logs: <临时目录>`。

| 用例 | 覆盖什么 |
|---|---|
| `TestDiffConfig` | 开发板上三组真实配置两两组合；`Count` 1↔4；`Mode` 变化触发重建；`Presence` 0→1 清序号、1→0 整组到达；`Presence` = 1 且没报时改 `Count` / `Mode` 保持现状。 |
| `TestConfigReadFailure` | 读配置失败（0xC0000022 一类）保持当前配置；同一个返回码只写第一次，换一个返回码再写一次。 |
| `TestPresenceSwitchSeq` | `Presence` 1→0→1 时旧读数作废；两次掩码 0 必须来自两个周期。 |
| `TestPollHandoff` | 新宿主刚启动时定时器的起点；采样阻塞时对账仍然进行；超过两个周期只写一行；迟到的读数下一周期用；D0 退出时刚派出的两项被取消（设想输入），复位后下一周期能再派。 |
| `test-vmon-config.ps1` | 参数校验、退出码、`RESULT` 行的判定、写入时刻之后的日志才认、生效配置不变时的 `(unchanged)`、设备停用时的 `saved`。 |

## 开发板测试

前提与脚本见[启用策略的测试](../policy/testing.md)的"开发板测试"。

1. 不停用设备改台数。先记下日志文件名，再改。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 4
   ```

   结果：`RESULT: applied … count=4 … reported=4`；在场 4 台；日志文件名不变，没有新的 `D0_ENTRY`；4 个槽各有 `FIRST_FRAME`。
2. 改回一台，并记一次显存用量。

   ```
   Get-Counter '\GPU Adapter Memory(*)\Shared Usage'
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 1
   ```

   结果：3 台离开，`reported=1`。用量只记录。
3. 改首选模式，再回到缺省。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Mode 1280x720@60
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
   ```

   结果：`RESULT: applied`；`-Reset` 后回到 `1920x1080@60`。
4. 两个 `Presence` 各试一次。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 0
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 1
   ```

   结果：`Presence` = 0 时虚拟显示器出现；改回 1 且两个口都接着时它离开。
5. 设备停用时只写值。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\resident-recover.ps1 -Mode idd-disable
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 2
   pwsh -NoProfile -File C:\rock5t\tmp\resident-recover.ps1 -Mode idd-enable
   ```

   结果：第二条末行是 `RESULT: saved (device disabled; applies when enabled)`。启用后设 `HpdForceMask` = 7（盖住两个 HDMI 口与 DP 输出；DP 上没有显示器时 3 也够），两台到达。
6. 生效配置不变时直接确认。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
   ```

   结果：`RESULT: applied gen=0 presence=1 count=1 mode=1920x1080@60 reported=0 (unchanged)`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-29 | 0.0.1029.1713 | 不停用设备改台数与模式都能生效，宿主进程未更换；`-Reset` 回到缺省。 |
| 2026-10-28 | 0.0.1028.242 | 4 台改回 1 台两次都停在交换链拆除，不通过；`-Reset` 在生效配置不变时直接报 `(unchanged)`，通过。 |
| 2026-10-27 | 0.0.1027.2148 | `Count` 4 生效、4 台各有首帧；`Count` 1 时宿主不再写日志，`Count` = 1 没被读到；设备停用时只写值；`Presence` 0/1 切换正常。 |
