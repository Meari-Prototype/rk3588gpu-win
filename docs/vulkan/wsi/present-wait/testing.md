# 呈现标识与等待的测试

本文件写主机单测、可见画面的内容、开发板判据与验证记录。

## 单元测试

本模块的判定在 `wsi_common_win32_pwait.h` 的纯函数里，主机上不建设备、不要窗口。改动 `wsi_common_win32.cpp` 的建链与呈现路径后运行这四个程序。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `wsi_win32_pwait` | 键比较、呈现环、延迟记账、最大延迟、合成链的限流与来源、停滞、一轮判定、截止时刻、一轮毫秒数、帧统计的返回值 | `meson test -C <构建目录> wsi_win32_pwait -v` |
| `wsi_win32_route` | 选路判定与原因枚举 | `meson test -C <构建目录> wsi_win32_route -v` |
| `wsi_win32_present` | 呈现模式到同步间隔、客户区尺寸到返回码、`Present1` 返回值到 `VkResult` | `meson test -C <构建目录> wsi_win32_present -v` |
| `wsi_win32_copy_wait` | 等拷贝完成时每轮的处理与让出方式 | `meson test -C <构建目录> wsi_win32_copy_wait -v` |

四个程序在 `src/panfrost/vulkan/tests/` 下，只在 x86_64 主机上注册，在 `src/panfrost/vulkan/tests/meson.build` 里登记。通过时退出码 0，末行是 `<组名>: all checks passed`。加 `-v` 才看得到这一行。

`wsi_win32_pwait` 覆盖的输入：

- 键比较：两个 32 位计数相差 0、1、2、2^31 的两侧与回绕的十一组取值，全部取 SDK 的类型与开发板读数里的键。
- 呈现环：容量 16；入列与按退回；标识 0 不入列；第 17 次入列挤掉最旧的一项，被挤掉的标识在下一项完成时并入返回值；一项也没有退回时被挤掉的标识仍留着。
- 延迟记账：九个记账序列的每一步（呈现、置位、退回、停滞放行、多余置位），以及开发板读数 L2 的四组呈现与置位总数。
- 最大延迟：缓冲数 0、1、2、3、8，得到 1、1、2、3、3。
- 合成链的限流与来源：`wsi_win32_comp_pacing_for` 的四种组合（启用呈现等待与否 × 等待对象建成与否），只有等待对象建成的链限流，只有启用呈现等待且建成的链来源是 `LATENCY`；只限流、不开呈现等待的链的记账序列（4 个缓冲、最大延迟 3：连续 3 次登记后要等、1 次置位放行、`Present1` 失败退回 `presented`、呈现环一直为空），以及等待入口在这种链上停滞那一条轮不到（截止未到继续等，截止已到 `VK_TIMEOUT`）。
- 停滞：2 s 的前一毫秒、恰好 2 s、没有未完成帧、时刻相同。
- 一轮判定：八个出口各一例，以及几对次序用例（已完成的标识在窗口销毁之后返回成功、`FRAME_STATS` 的遮挡在停滞之前命中、链状态优先于其它条件）。
- 截止时刻：应用给的超时是 0、1 ns、10 s，以及 `UINT64_MAX` 与 2^63（都判为不限时）。
- 一轮毫秒数：剩余 0、1 ns、1 ms、1 ms 加 1 ns、250 ms、不限时，得到 0、1、1、2、100、100。
- 帧统计的返回值：`S_OK`、其它成功值、`DXGI_ERROR_FRAME_STATISTICS_DISJOINT`（`0x887A000B`）与其它失败。

真实输入取自开发板读数：呈现与置位总数用读数 L2 的四组；键用读数 F3 的 `PresentCount` 与 `GetLastPresentCount`（89 与 90 一组）；窗口状态用读数 F4 与 L5 的情形；截止时刻的手臂用 DXVK 的 `UINT64_MAX`。读数见 [reference.md](reference.md)。

三个原有测试的覆盖内容见[硬件呈现的测试](../hw-present/testing.md)。改动这些路径后运行这四个程序，末行是：

```
wsi_win32_pwait: all checks passed
wsi_win32_route: all checks passed
wsi_win32_present: all checks passed
wsi_win32_copy_wait: all checks passed
```

## 可见画面

本模块的可见形态只有 `vkswap -pwait` 的运行模式，画面与不带参数时相同：静止深灰背景加一个 48×48 的慢速平移灰块，背景 40 尼特、灰块 80 尼特。窗口最小化、被另一窗口盖住、还原都由人手动操作，程序自己不换色。符合[显示安全](../../../testing/display-safety.md)的防闪烁规则。命令与输出字段见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）的 `vkswap` 一节。

| 形态 | 画面 | 判什么 |
|---|---|---|
| `vkswap -show -frames 600 -pwait 1`、`-pwait 2` | 静止深灰背景加慢速平移的小灰块 | 每帧的等待用时、五项小测 |
| `vkswap -pwait-present-only` | 同上 | 限速：总用时不小于刷新周期数 |
| 等待期间最小化 5 s、用另一窗口盖住 5 s | 同上，窗口不可见 | 等待不挂住、停滞次数 0 |

## 开发板判据

1. 两代标识与五项小测各运行一次。

   ```
   vkswap -show -frames 600 -pwait 1
   vkswap -show -frames 600 -pwait 2
   ```

   结果：两条的末行都是 `RESULT pwait`，`failures=0`，五项小测各 `PASS`；`PWAIT` 行的 `timeouts=0`、`stalls=0`，等待均值在一个刷新周期的 0.8～1.2 倍，最大用时不超过约 2 个刷新周期。

2. 限速。

   ```
   vkswap -pwait-present-only -frames 600
   ```

   结果：`cycles` 不小于 595，`RESULT` 行 `failures=0`。

3. 窗口不可见时的等待。`-pwait 2 -show` 期间用键盘最小化 5 s 再还原、用另一窗口盖住 5 s 再移开。

   结果：等待均值与第 1 步相同，`stalls=0`，`timeouts=0`，没有 `no present progress for 2 s` 行。

4. 扩展模式与第二台屏。窗口放到 Pixio 再运行一次 `-pwait 2`。

   结果：与第 1 步相同。

5. 查日志。

   结果：没有 `rebuilding the composition swapchain without the frame latency waitable object`；`draining the initial frame latency waitable object signals` 不出现，或取到的次数等于最大延迟；没有 `a signal arrived with no outstanding frame`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-03 | 30.0.1203.1745 | 扩展模式，会话 1 `vkswap -show -frames 600 -pwait 2 -monitor <Pixio>`，窗口在第一个口的 Pixio 上（`window monitor: … rect (1920,0)-(3840,1080)`）：`RESULT pwait gen=2 frames=600 failures=0`，`avg_ms=14.528 max_ms=15.227 timeouts=0 stalls=0`，满足 |
| 2026-11-26 | 30.0.1126.430 | 会话 1：`vkswap -show -frames 600 -pwait 2` `avg_ms=13.509 timeouts=0 stalls=0`，`-pwait 1` `avg_ms=13.562`，两条末行都是 `RESULT pwait … frames=600 failures=0`，满足。`-pwait 2` 建交换链时带上第二代的建链标志之后，第二代呈现等待可用。扩展模式与 Pixio、最小化与遮挡要人到场，未运行 |
| 2026-11-25 | 30.0.1125.1350 | 会话 1，只有 Linkr 一条路径：`vkswap -show -frames 600 -pwait 1` `avg_ms=14.368 max_ms=15.145 timeouts=0 stalls=0`，满足；`-pwait-present-only` `cycles=604.8 required=595 pass`，满足。`-pwait 2` 不满足：`check zero-timeout VK_TIMEOUT … FAIL`，`pwait frame 30/600: … timeouts 30 stalls 30`，120 秒看门狗结束；原因是 `vkswap` 建交换链没有带 `VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR`（`VUID-vkWaitForPresent2KHR-None-10816`），另行处理。扩展模式与 Pixio、最小化与遮挡要人到场，未运行 |

主机单测 `wsi_win32_pwait` 与三个原有单测通过；开发板判据未运行。
