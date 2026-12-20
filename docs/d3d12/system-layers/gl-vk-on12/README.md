---
id: D12-LAYR-GLVK
title: GLOn12 与 Dozen
paths:
  - tools/board/compat-pack.ps1
---
# GLOn12 与 Dozen

装兼容包后，Vulkan 应用缺省取到本项目的 PanVK，OpenGL 应用取到本项目的 zink；GLOn12 与 Dozen 只作后备。

## 职责

- 记录 GLOn12 与 Dozen 对 D3D12 驱动的要求，以及每项要求在本驱动上的现状。
- 判读装了兼容包之后，Vulkan 加载器给本适配器的第一个设备是不是 PanVK，OpenGL 的渲染器是不是 zink。
- 记录加载器与系统的选路规则，以及它们与驱动无关的部分。

## 边界

| 不管什么 | 归谁 |
|---|---|
| GLOn12 与 Dozen 自身的实现 | 兼容包 `Microsoft.D3DMappingLayers`（第三方），源码取自 mesa 上游 |
| Vulkan 加载器的排序与 AppX 包查找 | 系统的 `vulkan-1.dll`，规则见 [platform.md](platform.md) |
| OpenGL 的选路 | 系统的 `opengl32.dll` 与兼容数据库，规则见 [platform.md](platform.md) |
| 本项目的 PanVK 与 zink | [Vulkan 驱动](../../../vulkan/README.md)（`VK`）、[OpenGL 库](../../../opengl/README.md)（`GL`） |

## 代码位置

本模块不写驱动代码。被测的实现来自兼容包与 mesa 上游：

| 文件或目录 | 内容 |
|---|---|
| `ext-src\mesa-main\src\gallium\drivers\d3d12\d3d12_screen.cpp` | GLOn12 的建设备次序 |
| `ext-src\mesa-main\src\microsoft\vulkan\dzn_device.c` | Dozen 的建设备条件 |
| 兼容包的 `vulkan_dzn.dll`、`dzn_icd.arm64.json`、`dzn_layer.arm64.json` | Dozen 的驱动与它的清单、隐式层清单 |
| `tools/board/compat-pack.ps1` | `vk` 与 `gl` 两项的判读 |

## 现状

- 开发板上装了兼容包 1.2608.3.0，包里 `arm64\` 有 `vulkan_dzn.dll`，包根有 `dzn_icd.arm64.json` 与 `dzn_layer.arm64.json`；`vulkan-1.dll` 的文件版本是 `1.3.300.0`。
- 兼容包不经注册表登记。Vulkan 程序可能多列出一个本适配器的 Dozen 设备，每个 Vulkan 进程都会加载隐式层 `VK_LAYER_MSFT_driver_sorting` `[推断]`；开发板上的设备列表与加载的层未验证。OpenGL 的选路由 `opengl32.dll` 按兼容数据库决定。
- 脚本的 `vk` 与 `gl` 两项：电脑上没装兼容包时两项记 `skip`；执行 `-Item gl` 要用会话 1 的 `x8-run1.ps1`，电脑上按脚本自检核对。
- 开发板上尚未运行两项：Dozen 是否列出本适配器、它是否排在 PanVK 之后、`wgltri` 的渲染器是不是 zink 都未验证，原因是要上板运行。

## 本目录的文件

- [design.md](design.md)：两项对驱动的要求与现状、脚本的判据与设计选择。
- [platform.md](platform.md)：Vulkan 加载器的排序、AppX 包查找、隐式层与 OpenGL 的选路。
- [testing.md](testing.md)：两项的运行方法、结果行、判据与验证记录。

## 测试脚本

`tools/board/compat-pack.ps1` 的 `vk` 与 `gl` 两项判读装了兼容包之后，本项目的 Vulkan 与 OpenGL 驱动是否仍被优先选中：Vulkan 程序缺省取到的是 PanVK，OpenGL 程序取到的是 zink；Dozen 与 GLOn12 只作后备。两项与 `cl` 一项在同一个脚本里，共用兼容包的定位与输出约定。

### 运行

探针放在驱动包的 `vulkan\` 目录，脚本放在包根。`vk` 一项运行两次：`RK_D3D12` 不设时 D3D12 关闭，兼容包不为 Vulkan 列出 Dozen，`vk` 一项只核 PanVK 是第一个设备；`RK_D3D12=1` 时 Dozen 列出本适配器，`vk` 一项另核它排在 PanVK 之后。`gl` 一项运行一次：它的判据不依赖 `RK_D3D12`，理由见下方的说明。

```
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item vk
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item gl
```

```
$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item vk
Remove-Item Env:RK_D3D12, Env:RK_D3D12_LEVEL
```

- `-Item` 写成 `vk,gl` 时脚本自己拆分：`pwsh -File` 不按逗号把参数拆成数组。
- 脚本不改环境变量，读数行里的 `rk_d3d12=` 记本次进程里的取值。
- `gl` 一项由 `x8-run1.ps1` 经计划任务启动 `wgltri`：计划任务的环境变量只来自 `x8-run1.ps1` 的 `-SetEnv`，父进程的环境变量不会带进会话 1（脚本没有传 `-SetEnv`），在设了 `RK_D3D12` 的进程里运行 `gl` 也一样。这不影响判据：`gl` 判的是 `opengl32` 选中哪个 GL 实现，是本项目的 zink 还是兼容包的 GLOn12；`RK_D3D12` 只开关本项目的 D3D12 用户态驱动，两者的选路都不依它。因此 `gl` 只运行一次。

| 参数 | 内容 |
|---|---|
| `-Item` | 要运行的项，逗号分隔或分开写，缺省 `cl`。本节的项为 `vk`、`gl`。 |
| `-ProbeDir` | 探针所在的基目录，缺省脚本所在目录。 |
| `-VkProbe` | `vkmini.exe` 的完整路径，缺省 `<ProbeDir>\vulkan\vkmini.exe`。 |
| `-WglProbe` | `wgltri.exe` 的完整路径，缺省 `<ProbeDir>\vulkan\wgltri.exe`。 |
| `-X8Run1` | 会话 1 的运行脚本，缺省 `C:\rock5t\tmp\x8\x8-run1.ps1`。 |
| `-VulkanDll` | 打印文件版本的 `vulkan-1.dll`，缺省 `C:\Windows\System32\vulkan-1.dll`。 |
| `-OutDir` | 探针输出与 x8-run1 日志的目录，缺省 `C:\rock5t\tmp\compat-pack`。 |
| `-TimeoutSec` | 单项超时秒数，缺省 300。`gl` 一项同时用它作 x8-run1 的硬超时。 |
| `-SelfTest` | 只用脚本内的样例文本核对抽取与判定函数，末行 `SELFTEST PASS`；不运行探针，不连开发板。 |

### 项

| 项 | 程序与参数 | 运行位置 | 画面 |
|---|---|---|---|
| `vk` | `vulkan\vkmini.exe`，不带参数 | 会话 0 | 无窗口 |
| `gl` | `vulkan\wgltri.exe -t 60000` | 会话 1，经 `x8-run1.ps1` | 隐藏窗口，屏幕上没有画面 |

- `gl` 一项在会话 1 运行，与其余 OpenGL 判据取同一个会话。
- `wgltri` 要在包的 `vulkan\` 里运行：它静态导入 `opengl32.lib`，运行时从 exe 所在目录按 app-local 解析 GL 的两个 DLL。
- `wgltri` 建 256×256 的隐藏窗口，从不显示；它把窗口清成蓝底、画一个红色的三角形，随后读回判色。`-t 60000` 是它自己的看门狗，程序停止响应时由它结束进程，不等 x8-run1 的硬超时。

### 输出

每项一行：

```
RESULT <项> <pass|fail|skip> <字段…>
```

| 字段 | 项 | 内容 |
|---|---|---|
| `devices` | `vk` | 加载器列出的物理设备数。 |
| `mali` | `vk` | `vkmini` 的末行 `RESULT devices=<n> mali=<k> exit=<码>` 里的 Mali 设备数，只作读数。 |
| `first_device` | `vk` | 第一个设备的 `deviceName`。 |
| `first_driver` | `vk` | 第一个设备的 `driverName`。 |
| `dozen` | `vk` | 名为 Dozen 或驱动名为 Dozen 的设备数。 |
| `dozen_same_adapter` | `vk` | 其中列本适配器的台数：设备名里的适配器描述含 `-DeviceName`（缺省 `RK3588`）；`-DeviceName` 为空时写 `unknown`。 |
| `order` | `vk` | 次序判读：`panvk-first`、`first-not-panvk` 或 `none`。 |
| `rk_d3d12` | `vk` | 本次进程里 `RK_D3D12` 的取值，`set` 或 `unset`。 |
| `renderer` | `gl` | `wgltri` 末行里的 `GL_RENDERER` 原文。 |
| `result` | `gl` | `wgltri` 末行的 `pass=`、`fail=` 与 `exit=`。 |
| `package` | 两项 | 兼容包的版本。 |
| `vulkan` | 两项 | `vulkan-1.dll` 的文件版本。 |
| `note` | `vk` | 没有 Dozen 设备时的读数 `Dozen is not listed for this adapter`。 |
| `reason` | 两项 | 记 `fail` 与 `skip` 的原因，写判据用到的读数原文。 |

- 每项先打三行读数：兼容包版本、`vulkan-1.dll` 的文件版本、探针的读数行（`COMPAT vk run …`、`COMPAT vk note …`、`COMPAT gl x8-run1 …`）。
- 末行 `RESULT summary items=<n> pass=<n> skip=<n> fail=<n> exit=<n>`，有一项 `fail` 时退出码为 1。
- 兼容包不存在时两项都记 `skip`，原因写 `no D3DMappingLayers package`。
- `gl` 一项在会话 1 没有控制台用户登录时记 `skip`，原因写 `session 1 has no logged-on console user`。

### 判读

- `vk` 按加载器给出的次序取设备列表，第一个设备的 `driverName` 必须是 `panvk`（PanVK 报告的是小写 `panvk`，比较不区分大小写）。加载器给同一适配器上的各驱动按 LUID 排序，第一台是 PanVK 即同适配器的 Dozen 只能排在它之后；第一台是 Dozen 时判失败，原因写第一台的设备名与驱动名。
- 本适配器的 Dozen 按设备名判：Dozen 的 `deviceName` 是 `Microsoft Direct3D12 (<D3D12 适配器描述>)`，描述里含 `-DeviceName`（缺省 `RK3588`，与其它几项认本适配器的子串相同）即视为列的是本适配器；WARP 的那一台描述是 `Microsoft Basic Render Driver`，不算。不拿 PanVK 的型号对照：Dozen 设备名里的是 INF 的设备名，与 PanVK 报的型号无关。`dozen_same_adapter=` 记本适配器的台数。
- `vkmini` 不打印 `VkPhysicalDeviceIDProperties` 的 `deviceLUID`，上一条按适配器描述判，不按 LUID 比较。需要 LUID 读数时用 `vkinterop`。
- 没有 Dozen 设备时记 `dozen=0` 与读数，不判失败：兼容包为 Vulkan 列 Dozen 要 D3D12 打开，`RK_D3D12` 不设时这是预期。
- Dozen 排在 PanVK 之前时，先核 `vulkan-1.dll` 的版本（读数第二行）与两个设备的 `deviceName`、`driverName`，再查加载器的排序规则，见 [Vulkan 加载器](../../../external/vulkan-loader/README.md)。
- `gl`：渲染器含 `zink` 为通过；含 `D3D12` 为失败，即兼容包的 GLOn12 盖过了原生 ICD；两者都不含时也是失败，原因写渲染器原文。渲染器含 `zink` 但退出码非 0 时判失败，原因写末行的读数。
- `gl` 的渲染器与末行原文从 `x8-run1.ps1` 的输出文件取；它在会话 1 的完整日志存 `-OutDir` 下的 `gl-x8run1.txt`。

### 画面

`gl` 一项的 `wgltri` 建隐藏窗口，屏幕上没有画面；`vk` 一项不建窗口。两项都符合[测试画面的防闪烁规则](../../../testing/display-safety.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）
被依赖：无
<!-- docs-tree:deps:end -->
