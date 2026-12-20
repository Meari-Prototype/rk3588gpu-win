# 全屏呈现的测试

单测见 [全屏呈现](README.md) 的"单测"一节。本文写开发板测试与验证记录。

## 开发板测试

### 窗口建设备后 Reset 到全屏

- 工具：`d3d9probe -fsreset`，x86 与 ARM64 两个版本。
- 画面：先在主屏开一个 640×480 的窗口，随即切到 1920×1080 全屏，只画一帧恒定中灰（128,128,128），约 10 秒后回到桌面。不闪烁，可以直接运行。
- 运行位置：探针要在控制台用户的交互会话（会话 1）里运行，ssh 所在的会话 0 没有桌面。做法与 [D3D9 实际程序的测试](../../testing/apps/testing.md) 的 `run` 相同：一次性计划任务，Principal 是控制台登录用户、`LogonType Interactive`，cmd 行先设环境变量再启动探针，输出重定向到文件。
- 环境变量：`RK_UMD_ALLOW=d3d9probe-x86.exe`；要看建资源行时再设 `RK_UMD_VERBOSE=1` 与 `D3D10UMD_D3D9_TRACE=1`。`set` 与 `&` 之间不留空格。
- 截图：全屏期间用 Linkr 截主屏，探针启动后约 4～8 秒内。

### 判据

- 探针末行 `RESULT pass=8 fail=0`；`fr_reset` 的 `Reset` 回 `0x00000000`。
- `fr_rect`：`final client rect 1920x1080 want=1920x1080 match=yes`。
- `fr_coop`：10 秒内 `TestCooperativeLevel` 只有一次变化，从开始到结束都是 `0x00000000`。
- 用户态驱动日志：两个 1920×1080 主表面的建资源行是 `flags=0x00018881`、`primary=1`，并有 `carries the Primary allocation bit` 行。
- 内核日志：两份 `size 7e9000` 的分配在光圈段 1（`seg 1`）、`cpuvis 1`；没有 `scanout primary` 的拒绝行，也没有 E 行。
- Linkr 截图：全屏期间整屏中灰；结束后回到桌面。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-03 | 0.0.1103.707 | `-fs`（ARM64，会话 1）通过：`CreateDeviceEx(HAL, fullscreen 1920x1080@60 fmt=0x00000016) hr=0x00000000`；`fs_window`、`fs_read1`～`fs_read3`、`fs_mode720`、`fs_modeback`、`fs_reset`、`fs_rebuild`、`fs_gamma`、`fs_exit` 都 PASS，`RESULT pass=13 fail=0`；Linkr 截图为全屏中灰，切换模式时 3 张截图取不到信号，结束后第一个口回到 1920×1080，桌面正常。 |
| 2026-11-07 | 30.0.1107.1147 | `-fsreset`（x86）通过：`pass=8 fail=0`，客户区 1920×1080，`TestCooperativeLevel` 10 秒内一直是 `D3D_OK`；两份主表面 `flags=0x00018881`；旧显示路径时的段读数是 `seg 2`、`cpuvis 0`；Linkr 截图整屏中灰。ARM64 版未运行。 |
| 2026-11-09 | 30.0.1109.350 | D3D9 完整回归，通过：ARM64 `-fs` `pass=13 fail=0`；三个架构 `-fsreset` `pass=8`、`-fsblack` `pass=14`，都是 `fail=0`；内核 E 0、超时恢复与页错误 0。 |
| 2026-11-11 | 30.0.1111.109 | D3D9 完整回归，通过：ARM64 `-fs` `pass=13 fail=0`，这一段的内核日志有 `flip: source 0 mode switch` 行；三个架构 `-fsreset` `pass=8`、`-fsblack` `pass=14`，都是 `fail=0`。 |
