# 全屏独占的测试

本文件写主机单测、可见画面的内容、开发板判据与验证记录。

## 单元测试

本模块的判定在 `wsi_common_win32_fse.h` 的纯函数里，主机上不建设备、不要窗口。改动 `wsi_common_win32.cpp` 的建链与呈现路径后运行这四个程序。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `wsi_win32_fse` | 能力、选链、取得与放掉的结果、呈现前判定、接管 | `meson test -C <构建目录> wsi_win32_fse -v` |
| `wsi_win32_route` | 选路判定与原因枚举 | `meson test -C <构建目录> wsi_win32_route -v` |
| `wsi_win32_present` | 呈现模式到同步间隔、客户区尺寸到返回码、`Present1` 返回值到 `VkResult` | `meson test -C <构建目录> wsi_win32_present -v` |
| `wsi_win32_copy_wait` | 等拷贝完成时每轮的处理与让出方式 | `meson test -C <构建目录> wsi_win32_copy_wait -v` |

四个程序在 `src/panfrost/vulkan/tests/` 下，只在 x86_64 主机上注册，在 `src/panfrost/vulkan/tests/meson.build` 里登记。通过时退出码 0，末行是 `<组名>: all checks passed`。加 `-v` 才看得到这一行。

`wsi_win32_fse` 覆盖的输入：

- 能力：四个条件位的全部 16 种组合。
- `fullScreenExclusive` 的取值：`DEFAULT`、`ALLOWED`、`DISALLOWED`、`APPLICATION_CONTROLLED` 各一，越界的 4 与 `MAX_ENUM`；尺寸相同、只有宽不同、只有高不同、输出找不到、硬件路线不可用。
- 取得：`S_OK`；开发板实测的两个 `0x887A0001`（合成交换链 `SetFullscreenState` 被拒、切换后不调 `ResizeBuffers` 时的 `Present1`）；设备移除类三个 `0x887A0005`～`0x887A0007`；`E_OUTOFMEMORY`；两个状态码 `0x087A0008` 与 `0x887A0022`；以及第一步成功而 `ResizeBuffers` 失败的组合。
- 呈现前判定：链种类、是否取得、`GetFullscreenState` 三态的组合。
- 接管：新旧链种类与是否同一表面的组合。
- 放掉：窗口在或不在。

显示器矩形取开发板实测的显示布置：Linkr 1920×1080、Pixio 3840×2160。`HRESULT` 取 SDK 的常量，`VK_FULL_SCREEN_EXCLUSIVE_*` 的数值取 `vulkan_win32.h`（`APPLICATION_CONTROLLED` 是 3，`MAX_ENUM` 是 `0x7FFFFFFF`）。

三个原有测试的覆盖内容见[硬件呈现的测试](../hw-present/testing.md)。改动这些路径后运行这四个程序，末行是：

```
wsi_win32_fse: all checks passed
wsi_win32_route: all checks passed
wsi_win32_present: all checks passed
wsi_win32_copy_wait: all checks passed
```

## 可见画面

`vkswap -fse` 的画面与运行模式相同：盖满目标显示器的无边框窗口，客户区固定深灰背景加一个 48×48 的慢速平移灰块，窗口出现时已是深灰。进入全屏、退出全屏各一次，每次停留不少于 3 s；进入与退出之间不换色、不闪烁，符合[显示安全](../../../testing/display-safety.md)的防闪烁规则。

| 形态 | 画面 | 判什么 |
|---|---|---|
| `vkswap -fse acquire -frames 120` | 整屏深灰背景加一个小灰块；切换各停留 3 s | 取得、呈现、放掉、丢失、再取得五步的返回值 |
| `vkswap -fse release -frames 120` | 同上 | 放掉之后的呈现返回丢失 |
| `vkswap -fse off` | 同上，但不进独占 | 不进独占时呈现正常 |

命令与输出字段见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）的 `vkswap` 一节。

## 开发板判据

1. 在主屏（Linkr，`hmonitor` 为 DISPLAY1）走完取得与放掉。

   ```
   vkswap -fse acquire -frames 120
   ```

   结果：其余五步返回 `VK_SUCCESS`，`fse present after release` 返回 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT`；末行 `RESULT fse mode=… frames=120 failures=0 exit=0`。

2. 画面。Linkr 截图：全屏时整屏深灰加一个小灰块；退出之后桌面恢复。

3. 窗口状态。退出之后普通 `vkswap -show` 的合成交换链窗口仍能显示，没有残留的视觉。

4. 日志。取得与放掉的行里 `foreground` 与 `keyboard focus` 都是 `yes`；没有 `the acquire failed and the rollback to windowed failed`；没有 `present lost full-screen exclusive mode before Present1`（放掉之后 `-fse release` 的那一帧除外）。

5. 扩展与能力。`vkswap -list` 的 `fullScreenExclusiveSupported` 在会话 1 且窗口所在的显示器属于本适配器时为真；会话 0 为假。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-25 | 30.0.1125.1350 | 满足：`vkswap -list` `fullScreenExclusiveSupported 1`；`vkswap -fse acquire -frames 120` 取得独占，放掉时 `SetFullscreenState(FALSE)` 与 `ResizeBuffers` 都 `0x00000000`，之后的呈现 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT (expected)`，再取得 `VK_SUCCESS`，`RESULT fse mode=acquire frames=120 failures=0 exit=0` |

主机单测 `wsi_win32_fse` 与三个原有单测通过；开发板判据未运行。
