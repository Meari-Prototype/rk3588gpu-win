# HDR 与 10 位交换链的测试

本文件写主机单测、可见画面的内容、开发板判据与验证记录。

## 单元测试

本模块的判定都在 `wsi_common_win32_color.h` 的纯函数里，主机上不建 D3D11 设备、不要窗口就能传入各种输入。改动 `wsi_common_win32.cpp` 的建链与呈现路径后运行这四个程序。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `wsi_win32_color` | 格式表五行、过滤、查行与三个规则函数、HDR10 元数据换算、选显示器 | `meson test -C <构建目录> wsi_win32_color -v` |
| `wsi_win32_route` | 选路判定与原因枚举 | `meson test -C <构建目录> wsi_win32_route -v` |
| `wsi_win32_present` | 呈现模式到同步间隔、客户区尺寸到返回码、`Present1` 返回值到 `VkResult` | `meson test -C <构建目录> wsi_win32_present -v` |
| `wsi_win32_copy_wait` | 等拷贝完成时每轮的处理与让出方式 | `meson test -C <构建目录> wsi_win32_copy_wait -v` |

四个程序在 `src/panfrost/vulkan/tests/` 下，只在 x86_64 主机上注册，在 `src/panfrost/vulkan/tests/meson.build` 里登记。通过时退出码 0，末行是 `<组名>: all checks passed`。加 `-v` 才看得到这一行。

`wsi_win32_color` 覆盖的输入：

- 格式表五行：`VkFormat`、`VkColorSpaceKHR`、DXGI 格式与色彩空间四项数值，以及硬件路线、实例扩展、显示器 HDR 三个条件位。
- 查行：五对格式与色彩空间；表外的一对；只有格式相同、或只有色彩空间相同的组合。
- 三个规则函数：软件路线只放行行 0 与行 1；设置色彩空间只对行 3、4；转交元数据只对行 3。
- 过滤：三个条件位的八种组合，输出容量 0、1、3、5 时的写入边界；容量不够时返回值仍是真实个数。
- 元数据五组，取值与下表一致：BT.2020 与 D65 白点、P3 与 D65 白点、全 0、非数与负值、极小的最小亮度。
- 选显示器：开发板实测的显示布置（Linkr 1920×1080 在原点，Pixio 3840×2160 在 x=1920），另有窗口完全在外、最小化时的大负坐标、跨两块屏的窗口。
- 显示器的 HDR 判定：`ColorSpace` 0 与 12，以及 1（只用于交换链）、11（`RESERVED`）与 `CUSTOM`（`0xffffffff`）。
- SDR 原因行的去重：开发板实测的扩展布置（Linkr 是 `\\.\DISPLAY9`，1920×1080 在原点；Pixio 是 `\\.\DISPLAY10`，桌面 1920×1080 在 x=1920，`BitsPerColor` 8）。缺省位置的窗口选到 Linkr，放到 Pixio 工作区左上角加 64 的窗口选到 Pixio；同一组只写一次，名字 0 之后的内容不影响比较，名字、`ColorSpace`、`BitsPerColor` 任一不同是新的一组；表满 8 组之后按溢出计数第 1、10、100、200 次写；空指针名与 32 个单元不带 0 的名字。

| 元数据输入 | 色度（五万分之一） | 最大母带亮度 | 最小母带亮度 | `MaxCLL` | `MaxFALL` |
|---|---|---|---|---|---|
| BT.2020 与 D65 白点、600 尼特 | 35400、14600；8500、39850；6550、2300；15635、16450 | 600 | 0 | 600 | 400 |
| P3 与 D65 白点、1000 尼特 | 34000、16000；13250、34500；7500、3000；15635、16450 | 1000 | 10 | 2000 | 500 |
| 全 0 | 全 0 | 0 | 0 | 0 | 0 |
| 非数与负值 | 0、0、50000、25000、0、0、0、0 | 0 | 0 | 65535 | 65535 |
| 最小亮度 0.0001 | 全 0 | 0 | 1 | 1 | 65535 |

非数与正无穷的输入按位型构造（`0x7fc00000` 与 `0x7f800000`），不经浮点常量的算术。

三个原有测试的覆盖内容见[硬件呈现的测试](../hw-present/testing.md)。改动这些路径后运行这四个程序，末行是：

```
wsi_win32_color: all checks passed
wsi_win32_route: all checks passed
wsi_win32_present: all checks passed
wsi_win32_copy_wait: all checks passed
```

## 可见画面

三个可见形态都符合[显示安全](../../../testing/display-safety.md)的防闪烁规则：画面静止，或只有一个小方块慢速平移；不换色，不闪烁。命令、画面内容与输出字段见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。

| 形态 | 画面 | 判什么 |
|---|---|---|
| `vkswap -show -fmt rgb10 -cs hdr10 -hdrmeta` | 静止深灰背景加一个 48×48 的慢速平移灰块；背景 40 尼特，灰块 80 尼特，按 ST2084 取 10 位码值 429 与 497 | HDR10 的链建成、元数据可设、颜色正常 |
| `vkswap -show -fmt fp16 -cs scrgb` | 同上，按 scRGB 取 0.5 与 1.0（1.0 为 80 尼特） | FP16 的链建成、颜色正常 |
| `d3d11probe -wsicaps` | 无边框窗口，客户区固定深灰 (26,26,31)；D 段的全屏窗口同色；E 段的合成链画面是 (30,30,36) | DXGI 一侧的返回值与开发板事实 |

`vkswap` 的两种画面要在 Pixio 上、HDR 打开时运行，颜色是否正常与有没有被截成 8 位条带要人现场看一眼；Linkr 截图只判窗口出现。`-wsicaps` 全屏切换各停留不少于 3 s。

切片 `VK-WSI-HDR:stutter` 先经 `route` 一步调 `display-route.ps1` 与 `gpudiag.ps1 ports` 认出支持 HDR 的 HDMI 目标及其原生分辨率（不写死目标 0 与 3840×2160；无 HDR 输出时停在该步并列出读到的输出），在 setup 里把它换到原生模式并打开 HDR，在 restore 里关 HDR 并按存档恢复拓扑（`stutter-diag` 仍按原写法）。换模式与开关 HDR 各让屏上黑一下再亮，两次之间隔 3 秒以上（`display-mode.ps1` 与 `advcolor.ps1` 各一次）。之后是 480×270 的深灰窗口，一个 48×48 的灰块按时间慢速左右平移，不换色、不闪烁。

查原因的切片 `dda-reset` 同样先换 3840×2160、打开 HDR，不开窗口：HDR 打开与关闭时各建一次桌面复制（`capprobe -maxlost 0`，第一次失效即停）。这一切片当初用来查"建复制让 dwm 重建设备、两块屏各黑一次约 0.5～0.7 秒"：dwm 的复制帧在 D3D10/11 用户态驱动里回了不支持。用户态驱动改为对拷贝程序不能直接读的源走中转之后，`stutter` 三步里建复制时内核日志没有源变为不可见的行，`capprobe` 没有 `desktop duplication lost`（开发板实测）。每次复制最多一轮、与开关 HDR 之间隔 3 秒以上的做法保留。

## 开发板判据

前提：驱动包已安装，HDR 的几步要 Pixio 在扩展模式下；复制模式下这几步不可用。切换与恢复用 `display-topo.ps1` 与 `advcolor.ps1`，恢复后核对。`vkswap` 与 `advcolor.ps1` 都在会话 1 运行：会话 0 里 `QueryDisplayConfig` 返回 5（拒绝访问），读不到高级色彩状态，`vkswap` 的非 8 位格式也走软件路线被拒。

扩展模式下哪块是主显示器由拓扑决定，`vkswap` 的窗口缺省开在主显示器上；HDR 的几步一律用 `-monitor <设备名>` 把窗口放到 Pixio，设备名取 `-monitor` 列出的那一行（下文以 `\\.\DISPLAY10` 为例）。

1. 读系统的高级色彩状态（会话 1）。

   ```
   advcolor.ps1
   ```

   结果：Pixio 一行 `activeColorMode=HDR(2)`。不满足时停在这一步：问题在显示输出一侧（系统没有打开 HDR），后面各步不判。

2. 隐藏窗口放到 Pixio，列出格式与扩展。

   ```
   vkswap -list -monitor \\.\DISPLAY10
   ```

   结果：`window monitor` 一行是 Pixio，`window monitor DXGI` 一行 `ColorSpace 12`；格式表 5 行，含 `format 64 … colorSpace 1000104008`（HDR10）与 `format 97 … colorSpace 1000104002`（scRGB）；标准错误有 `has HDR on` 一行，显示器名与 `window monitor DXGI` 一行相同；`fullScreenExclusiveSupported` 为真。

3. 同一命令放到 Linkr（`-monitor` 换成 Linkr 的设备名）。

   结果：格式表 3 行；标准错误有 `is SDR` 一行，显示器是 Linkr、`ColorSpace 0`。

4. 关掉 HDR 后在 Pixio 上再运行第 2 步的命令。

   结果：格式表 3 行；`is SDR` 一行，显示器是 Pixio、`ColorSpace 0`。

5. 三种格式与色彩空间各运行一次（Pixio，HDR 打开）。

   ```
   vkswap -show -frames 300 -size 480x270 -fmt rgb10 -monitor \\.\DISPLAY10
   vkswap -show -frames 300 -size 480x270 -fmt fp16 -cs scrgb -monitor \\.\DISPLAY10
   vkswap -show -frames 300 -size 480x270 -fmt rgb10 -cs hdr10 -hdrmeta -monitor \\.\DISPLAY10
   ```

   结果：三行的末行都是 `RESULT pass`，日志没有 `imageFormat` 与硬件失败行，没有 `HDR metadata … was not set` 行；目视 Pixio 上的颜色正常。

6. 会话 0 里非 8 位格式被拒。

   ```
   vkswap -fmt rgb10
   ```

   结果：返回 `VK_ERROR_INITIALIZATION_FAILED`（退出码 4），标准错误里有一行 `the selected present path is software`，写出格式、色彩空间、选路原因与会话号；`-fmt bgra8` 仍通过，`MESA_VK_WSI_DEBUG=sw` 的 `-fmt rgb10` 同样被拒。

7. 查 `SetColorSpace1` 与支持位。

   结果：行 3、4 的链上 `SetColorSpace1` 返回 0；`CheckColorSpaceSupport` 的日志行可以出现，不影响成败。行 0～2 的链上没有这两行。

8. 回退核对：三种交换链各运行一次，每次另起一个进程用桌面复制跟踪灰块（切片 `VK-WSI-HDR:stutter` 的写法，`capprobe` 用电脑上 `mesa\tests\out\arm64\` 的那一份）。

   ```
   vkswap -show -frames 900 -t 60000 -size 480x270 -fmt rgb10 -monitor \\.\DISPLAY10
   capprobe -method dda -track vkswap -wait 20 -seconds 8 -every 50
   vkswap -show -frames 900 -t 60000 -size 480x270 -fmt fp16 -cs scrgb -monitor \\.\DISPLAY10
   capprobe -method dda -track vkswap -wait 20 -seconds 8 -every 50
   vkswap -show -frames 900 -t 60000 -size 480x270 -fmt rgb10 -cs hdr10 -hdrmeta -monitor \\.\DISPLAY10
   capprobe -method dda -track vkswap -wait 20 -seconds 8 -every 50
   ```

   结果：三次 `TEST cap_track PASS`、`backsteps=0`、`valid` 不少于 10（8 秒约 480 帧）；`capprobe track window` 一行的客户区是 480×270，`format` 是桌面复制实际交出的格式。sRGB 一项是对照：它与 HDR10 用同一 DXGI 格式，只差色彩空间；对照也出现回退时问题不限于 HDR 的两种链。有 `backsteps` 时按 `reason` 与 `CAPTRACK` 行的 `verdict=back` 查是哪一帧；`noblock` 的 `reason=no contrast` 是灰块没在截到的画面里（窗口被盖住或格式表选错），`several runs`、`width` 是认灰块的段不合规。跟踪的规则与局限见[图形测试程序](../../../testing/board/graphics-probes/README.md)的 `-track` 一节。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-25 | 30.0.1125.1350 | SDR 部分满足：会话 1 格式表 3 项（`B8G8R8A8_SRGB`、`B8G8R8A8_UNORM`、`A2B10G10R10_UNORM_PACK32`，都是 `colorSpace 0`），`VK_EXT_swapchain_colorspace` 与 `VK_EXT_hdr_metadata` 列出；会话 0 不列非 8 位格式（`-fmt rgb10` `surface-format-unsupported exit=4`）。HDR 打开后的格式表与颜色要人在场查看，未运行 |
| 2026-11-28 | 30.0.1128.1854 | 未判出：格式表 3 项，没有 HDR10 与 scRGB；`-fmt fp16 -cs scrgb` 与 `-fmt rgb10 -cs hdr10` 都是 `surface-format-unsupported exit=4`。打开 HDR 的一步在会话 0 运行，`QueryDisplayConfig` 返回 5，系统状态没有读到；扩展模式下主显示器是 Linkr（在原点），隐藏窗口按缺省位置开在主显示器上，WSI 判的是 Linkr `[推断]`；当时的 WSI 在 SDR 时不写日志，无法直接确认 |
| 2026-12-03 | 30.0.1203.1745 | 第一个口 Pixio 换 3840×2160 并打开系统 HDR：Pixio 一侧 `window monitor DXGI: … ColorSpace 12`，格式表多出 `A2B10G10R10_UNORM_PACK32` `colorSpace 1000104008`（HDR10）与 `R16G16B16A16_SFLOAT` `colorSpace 1000104002`（scRGB）；Linkr 一侧 `ColorSpace 0`、不列这两种色彩空间。`-fmt rgb10`、`-fmt fp16 -cs scrgb`、`-fmt rgb10 -cs hdr10 -hdrmeta` 三种交换链 `RESULT pass exit=0`，没有 `HDR metadata … was not set`。关 HDR 后 Pixio 回到 `ColorSpace 0`。第 6 步：会话 0 的格式表不列非 8 位格式，`-fmt rgb10` 与 `MESA_VK_WSI_DEBUG=sw` 的 `-fmt rgb10` 都在取格式表一步停下（`RESULT step=vkGetPhysicalDeviceSurfaceFormatsKHR result=surface-format-unsupported exit=4`），走不到建交换链时的 `the selected present path is software` 一行，非 8 位格式在会话 0 不可用这一结论满足。画面颜色要人在 Pixio 上看，未判 |
| 2026-12-08 | 30.0.1208.2132 | 切片 `VK-WSI-HDR:stutter` 通过：10 位 sRGB、半精度浮点 scRGB 与 HDR10 三种交换链的移动灰块都 `RESULT pass`，回退次数 `backsteps=0`；三步建桌面复制时没有 `desktop duplication lost`，内核日志没有源变为不可见的行 |
| 2026-12-17 | 30.26.1217.1818 | 第一个口 Pixio 开启系统 HDR（`advcolor -Set on -Target 0`），经板上交互向导在 Pixio 上逐项常驻目视核对 `-fmt rgb10`、`-fmt fp16 -cs scrgb`、`-fmt rgb10 -cs hdr10 -hdrmeta` 三种交换链：三项均 `RESULT pass`、目视确认 Pixio 画面颜色与亮度正常，关回 SDR 正常，内核日志 E 行 0 |
未经开发板运行的主机单测：`wsi_win32_color` 与三个原有单测通过；开发板判据未运行。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-HDR:stutter`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/vulkan/wsi/wsi_common_win32_color.h`、`mesa:src/vulkan/wsi/wsi_common_win32.cpp` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panfrost` | `^meson test 退出码 0（` |
| `stutter` | 切片 | `VK-WSI-HDR:stutter` | — |

- `code` 取 [README.md](README.md)"代码位置"表里本模块的两个文件（不含单测）。`wsi_common_win32.cpp` 同时是[硬件呈现](../hw-present/README.md)（`VK-WSI-HWP`）的代码，两个模块的改动互相让对方的读数变旧；本模块的显示器 HDR 状态、建链时设置色彩空间与元数据转交都在这个文件里，因此写进来。公共层的 `wsi_common.c` 与实例扩展表 `panvk_instance.c` 别的模块也改，不写进来。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panfrost` 套件。`wsi_win32_color` 只登记在 `panfrost` 套件里，不在 `panvk` 套件里；`panfrost` 套件同时含"单元测试"一节的另外三个程序与 `src/panfrost/` 下的其余单测，其中任一失败时这一项同样不通过。
- `stutter` 判"开发板判据"第 8 步（三种交换链各运行 900 帧，桌面复制跟踪灰块不往回跳）。前提是任一 HDMI 口接支持 HDR 的显示器（由 `display-route.ps1` 与 `gpudiag.ps1 ports` 动态认出目标号、GDI 名与原生分辨率，无 HDR 输出时停在 `route` 并列出读到的输出）、扩展模式、控制台会话已登录；预算 150 s；画面见上面"可见画面"一节。查原因的切片 `stutter-diag` 只在 `stutter` 判失败时运行、只记录读数，不写进本表。`dda-reset` 是只读诊断（不开 `vkswap`，HDR 开、关各建一次桌面复制，取 dwm 的用户态日志增量与内核的可见性行），同样不写进本表。
- "开发板判据"第 1～7 步（读高级色彩状态、两块显示器上的格式表、关 HDR 后的格式表、三种格式的建链、会话 0 拒绝非 8 位格式、`SetColorSpace1` 的返回值）在判据文件里没有切片，本表不判。
