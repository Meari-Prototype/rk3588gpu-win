# 窗口表面与交换链的测试

本文件写交换链维护扩展（`VK_KHR_surface_maintenance1` 与 `VK_KHR_swapchain_maintenance1`）与 `FIFO_LATEST_READY` 呈现模式的开发板测试、判据与画面说明。两种行为用 `vkswap` 的 `-maint1` 与 `-mode latest` 两个参数核对，探针的命令与全部输出字段见[图形测试程序 › vkswap](../../../testing/board/graphics-probes/README.md)。

## 单元测试

主机单测在 `src/panfrost/vulkan/tests/wsi_win32_present_test.c` 的 `wsi_win32_present`：呈现模式兼容组纯函数按板上的 FIFO、硬件路线的 IMMEDIATE 与软件路线各喂一组；逐帧换模式之后的同步映射有断言（FIFO 是间隔 1，允许撕裂时 IMMEDIATE 是间隔 0 加撕裂）。

`vkswap -selftest` 是探针自己的纯函数自测（L2），不加载 `vulkan-1.dll`、不开窗口，在电脑上运行 x64 构建：

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vkswap -Src <mesa 源码树>
mesa\tests\out\x64\vkswap.exe -selftest
```

它按 8 组输入核对维护扩展两代名字的选择（`maint1_instance_missing` 与 `maint1_pick_device`）：第一组是开发板实测的实例侧（加载器 1.3.300.0 没有列出 `VK_KHR_surface_maintenance1`，驱动两代都报），其余是两代在实例侧与设备侧各自列出与否的组合。每组一行 `TEST selftest_maint1_<n> PASS|FAIL`，末行 `RESULT pass=8 fail=0 skip=0 exit=0`。

开发板上的两种行为是 `vkswap` 的探针参数，结果按开发板上的输出行判定。改动 `wsi_common_win32.cpp` 的建链与呈现路径时，按[硬件呈现的测试](../hw-present/testing.md)与[呈现标识与等待的测试](../present-wait/testing.md)运行 `wsi_win32_*` 各程序。

主机上的等价核对是探针自身的输出对照：不带 `-maint1`、`-mode latest` 时，`vkswap -h` 除版本行外只多出新参数的说明；探针模式、运行模式与 `-list` 的输出与 1.5 逐行相同（时间数字除外）。`-pwait` 单用时输出也不变；与显式 `-mode` 组合时按下面的统计行规则多一行 STATS。`-list` 的模式列表仍把 `FIFO_LATEST_READY` 印作 `?`，旧板上证据因此可以按行对照。

## 可见画面

两个切片都在控制台会话里开一个 480×270 的窗口，画面与运行模式相同：背景是固定深灰（显示值 0x40，40 尼特，SRGB 交换链上换算成线性值后显示出来仍是 0x404040），半高处一个 48×48 的灰块（显示值 0x90，80 尼特）按时间以约 240 像素每秒左右往返。背景每帧相同，只有灰块的位置变，符合[显示安全](../../../testing/display-safety.md)的防闪烁规则。`-maint1` 只用主窗口，不建第二个窗口。

## 开发板测试

前提：驱动包已安装，控制台会话已登录，窗在控制台会话里呈现。帧数与尺寸沿用既有 WSI 回归的形态：600 帧、480×270。

1. 交换链维护扩展。

   ```
   vkswap -show -maint1 -frames 300 -size 480x270
   ```

   扩展名：探针在加载器列出的一代上运行（[窗口表面与交换链](README.md)"交换链维护扩展的行为"一段）。实例侧两代里列出的都启用；设备侧先取 `VK_KHR_swapchain_maintenance1`，实例没有 KHR 一代或设备没列出时取 `VK_EXT_swapchain_maintenance1`，`vkReleaseSwapchainImages` 的入口名与设备扩展同一代。`maint1: loader instance version <版本> (…); VK_KHR_surface_maintenance1 listed|not listed, VK_EXT_surface_maintenance1 listed|not listed` 一行写出加载器的实例版本与两代名字，`MAINT1 ext device=<设备扩展> release=<入口名>` 一行写出实际启用的一代。两代都不可用或特性为假时写 `maint1: unsupported (…)`，末行 `RESULT maint1 frames=0 failures=0 skip=unsupported missing=<缺项> exit=0`。

   结果：五项 `TEST maint1_<名>` 都是 `PASS`；`MAINT1 compat mode=fifo count=2 modes=fifo,fifo_latest_ready`（兼容组由 `wsi_common.h` 的纯函数给出，`FIFO` 与 `FIFO_LATEST_READY` 互兼容）；`MAINT1 frames=300 fence_timeouts=0 mode_switches=<n>` 一行里 `fence_timeouts=0`、`mode_switches` 不小于 1；`STATS` 行里 `d3d11=yes dcomp=yes`；末行 `RESULT maint1 frames=300 failures=0 exit=0`。

   兼容组只有一项时探针也会跑（`TEST maint1_modes PASS count=1 mode_switches=0`），但本切片的判据要求两项兼容组。

2. 新呈现模式，再以 `FIFO` 作对照。

   ```
   vkswap -show -mode latest -pwait 2 -frames 600 -size 480x270
   vkswap -show -mode fifo -pwait 2 -frames 600 -size 480x270
   ```

   结果：第一次的 `STATS` 行 `mode=fifo_latest_ready`、`d3d11=yes dcomp=yes`，`PWAIT wait gen=2 … timeouts=0`，末行 `RESULT pwait gen=2 frames=600 failures=0 exit=0`；第二次的 `STATS` 行 `mode=FIFO`，其余两项同样成立。两次的 `fps` 只记读数：规范不规定这一模式的帧率，没有可引的门槛。`-pwait` 与显式 `-mode` 组合时写这一行子集 STATS；单用 `-pwait` 不写，输出与 1.5 相同。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)，两个切片都在控制台会话里运行，画面按慢速变化记。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `maint1` | 第 1 段：兼容组、缩放能力、逐帧换模式、呈现栅栏与释放图像 | 末行带 `skip=unsupported` 时整片 `SKIP`；否则 `RESULT maint1 .* failures=0 exit=0`；`MAINT1 compat mode=fifo count=2 modes=fifo,fifo_latest_ready`；`TEST maint1_present .* fence_timeouts=0`；`TEST maint1_modes .* mode_switches=[1-9]`；`TEST maint1_release PASS`；`STATS … d3d11=yes dcomp=yes`；没有 `TEST … FAIL`；内核日志没有页错误与 `CS_FATAL` |
| `latest-ready` | 第 2 段：新模式的统计与呈现等待，另跑一次 `FIFO` 对照 | 两次都 `STATS … d3d11=yes dcomp=yes`；`latest` 一次 `STATS … mode=fifo_latest_ready`、`PWAIT wait gen=2 … timeouts=0`、`RESULT pwait gen=2 .* failures=0 exit=0`；`fifo` 一次 `mode=FIFO`、同样两项成立；没有 `TEST … FAIL`；内核日志没有页错误与 `CS_FATAL` |

- `maint1` 的末行带 `skip=unsupported` 时整片判 `SKIP`，原文接这一行（写明缺哪一项），其余判据不判：探针没有跑维护扩展的各项，判不出驱动对错（`docs/testing/board/criteria.md` 第 4 节的 `SkipWhen`）。末行多出 `skip`、`missing` 两个字段不再让 `result` 一条判 `FAIL`；跑完的一次照常按上表各条判，`TEST … FAIL` 或 `failures` 不为 0 仍判 `FAIL`。
- `maint1` 另记两条读数（`INFO`，不判）：`maint1: loader instance version …` 一行（加载器版本与两代名字各列没列出）与 `MAINT1 ext …` 一行（实际启用的一代）。
- `maint1` 的兼容组判据按两项的值写。
- 板上的兼容组来自 `wsi_common.h` 的纯函数表，`FIFO` 与 `FIFO_LATEST_READY` 互相兼容；它与 NVIDIA 驱动在电脑上上报的兼容组不是同一来源：后者由该驱动按自己的呈现模型决定，验证记录里的 `MAINT1 compat … count=3` 是那份读数，只作对照，不能用来推定板上的 `count=2`。
- `mode_switches` 在兼容组多于一个模式时等于帧数减一：探针每帧在组内轮换，第 0 帧不换。组内只有一项时 `mode_switches=0`，`TEST maint1_modes` 仍为 `PASS`。
- 释放一项按 CTS `vktWsiMaintenance1Tests.cpp` 的次序：取一张图像不呈现、还回，再连续取 `imageCount - minImageCount + 1` 张，全部在 3 s 内取到。
- 内核日志的干净判法同其他切片：没有 `E` 级的行，也没有页错误与超时恢复事件。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-06 | — | 电脑上 vkswap 1.7：`-selftest` 末行 `RESULT pass=8 fail=0 skip=0 exit=0`；`-maint1 -frames 30`（NVIDIA，加载器 1.4.363，两代都列出）`MAINT1 ext device=VK_KHR_swapchain_maintenance1 release=vkReleaseSwapchainImagesKHR`，五项 `TEST` 全 `PASS`，末行 `RESULT maint1 frames=30 failures=0 exit=0`。EXT 一代的路径电脑上走不到（加载器两代都列），只由 `-selftest` 与判据回放核对 |
| 2026-12-06 | 30.0.1206.1242 | `maint1`：vkswap 1.6 只认 KHR 名字，加载器 1.3.300.0 列出的 14 个实例扩展里没有 `VK_KHR_surface_maintenance1`，探针在实例扩展一步跳过，末行 `RESULT maint1 frames=0 failures=0 skip=unsupported missing=VK_KHR_surface_maintenance1 exit=0`；当时的判据因多出两个字段判 `FAIL`，按现判据为 `SKIP`。维护扩展各项没有在开发板上跑过 |
| 2026-12-05 | — | 电脑上 NVIDIA：`-maint1` 五项 `TEST` 全 `PASS`，`MAINT1 compat mode=fifo count=3 modes=fifo,immediate,mailbox`，`MAINT1 frames=300 fence_timeouts=0 mode_switches=299`，末行 `RESULT maint1 frames=300 failures=0 exit=0`；`-mode latest -pwait 2` 的 `PWAIT wait gen=2 … timeouts=0`，末行 `RESULT pwait gen=2 frames=600 failures=0 exit=0`，`STATS … mode=fifo_latest_ready` |
