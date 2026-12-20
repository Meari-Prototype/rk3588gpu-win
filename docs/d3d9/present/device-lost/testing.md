# 设备丢失与移除 › 测试

本文写设备丢失与移除怎么测、开发板判据是什么、哪些项未补。要求与设计见 [README.md](README.md)。

## 单元测试

`D3D9Lost_test.cpp`（注册在 `src/panfrost/lib/kmod/meson.build`，x64 主机档运行）九组，覆盖 SDK 码值、`ClassifyCallbackHr`、`NextState`、`StateForCallback`、`StateAfterResetRebuild`、`EntryResultHr`、`PipeResetIsRemoval`、`DeviceStateName` 与开发板实测的应用侧返回码，逐组内容见 [README.md](README.md) 的“测试”一节。

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <构建目录>
```

## 开发板切片

本模块的两项（可恢复丢失的恢复路径、设备移除）里，能自动判的那一项写成同目录 `board-checks.psd1` 的切片 `lost-reset`，由判据运行器 `tools\ci\board-run.ps1` 运行：探针 `d3d9probe -fs` 在全屏独占里失去焦点、还原、`ResetEx` 并重建，其中 `fs_reset` 与 `fs_rebuild` 就是“运行时 `Reset` 重建主表面时清掉可恢复的丢失”这条路径。

| 切片 | 运行 | 通过 |
|---|---|---|
| `lost-reset` | `{包}\d3d9probe.exe -fs`，会话 1 | 没有 `FAIL` 与 `SKIP` 项，末行 `RESULT pass=<n> fail=0 exit=0 mode=default adapters=<n>`；`fs_window`、`fs_reset`、`fs_rebuild` 三项 `PASS`；内核日志干净 |
| `removed-reset` | 会话 1 后台起 `{包}\d3d9probe.exe -removed -rmwait 30000`（`Background`），随后运行器在会话 0 重启 GPU 设备（`restart-gpu` 步骤），再 `join` 取回探针输出 | 探针确实等到移除：`rm_alive`、`rm_removed`、`rm_calls` 三项 `PASS`，末行 `RESULT pass=<n> fail=0 exit=0 mode=default adapters=<n>`；移除之后逐个入口的返回码只记录 |

- 结果行原文（`mesa/tests/d3d9probe/d3d9probe.c`）：`RESULT pass=%d fail=%d exit=%d mode=%s adapters=%u`，没有 `skip=` 字段，所以判据按行判、不用 `probe-result`。`-fs` 不在 `g_mode_name` 的单列里，`mode` 一栏写 `default`。
- 判据行原文：`TEST %-13s PASS`（无返回码）与 `TEST %-13s PASS hr=0x%08lx`（带返回码，`test_hr`）。`fs_window` 走后者，`fs_reset`、`fs_rebuild` 走前者。
- 读数的原文：失去焦点时一行 `  fs: minimized TestCooperativeLevel=0x%08lx lost=%s after %lu ms`，还原后一行 `  fs: restored TestCooperativeLevel=0x%08lx after %lu ms`，四次换模式各一行 `  fs: ResetEx(...) hr=0x%08lx (display switch <n>: …)`。前两行只记录：`TestCooperativeLevel` 在 D3D9Ex 恒为 `S_OK`，判不了丢失。
- 片上有画面：全屏时整屏中灰 `0x808080`，每次换模式、最小化与 `Reset` 各黑一次再回来，不闪烁（[测试画面的防闪烁规则](../../../testing/display-safety.md)）。切片标注 `Visible = 'static'`，可无人值守运行。
- 用时按探针自己的节拍推：两次整屏变化之间等 3 秒（`FS_SWITCH_MS`），-fs 一共六处，加上建设备与四次换模式，预算 60 秒。
- 上板读数（-fs 的 pass 数与 -removed 加整卡复位的四项）见 [D3D9 测试与验证](../../testing/d3d9probe/testing.md)的验证记录。
- 判据只取 `fs_reset` 与 `fs_rebuild` 做主判，另带 `fs_window`（没有全屏窗口就没有后面的 `Reset`）与两条“没有 `FAIL`、没有 `SKIP`”。

### 会话：D3D9 设备运行必须在会话 1

两条切片的探针步骤都写 `Session = 'console'`（会话 1）。理由：D3D9 的硬件设备只在已登录的控制台会话里取得到物理适配器；在会话 0 里 `d3d9probe` 连运行时都拿不到设备，后面的每一项都退成 `SKIP`，判出来的不是设备丢失而是“没有设备”。

- 板上实测（`removed-reset` 上一次跑，`Session = 'service'` 时）：探针输出第 2 行 `session=0`，`TEST runtime FAIL hr=0x8876086a`（`D3DERR_NOTAVAILABLE`），`adapter_enum`、`adapter_ident`、`caps_hal`、`rm_window`、`rm_alive`、`rm_removed`、`rm_calls` 七项全 `SKIP`，末行 `RESULT pass=0 fail=1 exit=1 mode=default adapters=0`，`modules: rk3588gpu_umd=absent`（会话 0 里没有 D3D9 设备，用户态驱动也就没被加载）。同一台机器、同一个包，会话 1 里探针能建成设备：`-removed -rmwait 60000` 加整卡复位那一次 `RESULT pass=6 fail=0`、`rm_window`、`rm_alive`、`rm_removed`、`rm_calls` 都 `PASS`（[D3D9 测试与验证](../../testing/d3d9probe/testing.md)的验证记录），该文件“做法”一节也写明 D3D9 探针要在会话 1 跑。
- 只把探针挪进会话 1：`restart-gpu` 是纯 PnP 动作（`pnputil /restart-device`），留在会话 0 照旧；后台步骤在会话 1 由运行器经常驻代理或计划任务起，`join` 用 `bg-wait` 取回同一个 `out-<名>.txt`，两条路径不看会话。切片的输出里 `bg-start` 的 `INFO` 一行写 `session=console`，下一次复跑先看这一行与 `probe.txt` 的 `session=1`。
- Go/No-Go 判据不变：`TEST runtime` 必须是 `PASS`（不是 `SKIP` 也不是 `FAIL`）；判据只按 `rm_alive`、`rm_removed`、`rm_calls` 与末行的 `RESULT` 判，不另加。

### 设备移除的触发手段

`removed-reset` 切片自己触发移除：后台起 `-removed`，随后运行器重启 GPU 设备（`pnputil /restart-device`），再 `join`。重启设备把显示设备的对象移除一次，探针在 `-rmwait` 窗口内的下一次轮询就会读到移除类返回码，不需要人在场，也不改注册表。

- 故障注入的挂起（`kmtsmoke -Hang`，`KMD-RCV-ENG:last-aborted` 用的那条）只让系统做一次**引擎**复位（软件调度下走 `ResetEngine`）：组被终止、栅栏作废，设备对象不重建。README 记录单引擎复位时运行时怎么报没有量过，整卡复位后 `CheckDeviceState` 才回 `0x88760874`；拿它当触发手段要先量到那次复位里 D3D9 设备确实进入 removed，否则切片判的是另一件事。所以这一片不复用挂起注入。
- `disable-enable`（`pnputil /disable-device` 再 `/enable-device`）同样移除对象，但停用期间设备不在位，探针的轮询在停用那一刻就回 `D3DERR_DEVICEREMOVED`，与重启的读数未必一致；要判它得先把两种触发的读数比较一次。

### 没补的项

- `-removed` 在会话 0（服务会话）里建不出 D3D9 设备：板上实测 `TEST runtime FAIL hr=0x8876086a`，后面七项全 `SKIP`（见上面“会话”一节）。切片因此改成会话 1 的后台步，`restart-gpu` 留在会话 0，`tools/` 不用改。会话 1 里的隐藏焦点窗口会不会抢走桌面的焦点还没有单独量过（`-rmwait` 窗口内最多 30 秒、不调 Present），下一次复跑看桌面有没有被抢焦点即可。
- 回调返回 `D3DDDIERR_DEVICEREMOVED`、全屏翻页交帧失败这两种进入方式同样没有切片：开发板上没有触发它们的场景（README 的“现状”），回调失败码只由单测逐值覆盖。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-18 | 30.26.1217.1818 | `D9-PRES-LOST:lost-reset` PASS：`RESULT pass=13 fail=0 exit=0 mode=default adapters=2`，`fs_window`/`fs_reset`/`fs_rebuild` 全 `PASS`，`FAIL=0`、`SKIP=0`，内核日志 `E=0`、无故障与超时复位 |
