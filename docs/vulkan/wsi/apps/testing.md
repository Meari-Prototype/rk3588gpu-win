# 实际应用的测试

本文件写测过的程序、运行做法、判据与验证记录。

## 测过的程序

| 应用 | 文件 | 来源 | 校验 |
|---|---|---|---|
| vulkaninfo 1.4.363.0 | `vulkan-runtime-components.zip`，取其中 ARM64 的 `vulkaninfo.exe` | LunarG 的 `sdk.lunarg.com` | — |
| Godot 4.7.2 | `Godot_v4.7.2-stable_windows_arm64.exe.zip` | GitHub 的 `godotengine/godot` 发布页 | SHA-512 与官方的 `SHA512-SUMS.txt` 相同 |
| Blender 5.2.3 | `blender-5.2.3-windows-arm64.zip` | `download.blender.org` | SHA-256 与官方的 `blender-5.2.3.sha256` 相同 |

- 电脑上放在本地下载目录（如 `<下载目录>\vk-apps\`），不进版本库。开发板上解到 `C:\rock5t\vk-apps\`，不安装，不修改系统的 Vulkan 加载器（板上是 1.3.300）。
- Godot 用一个最小的测试项目：一个灰色方块、固定相机、一盏平行光，没有动画 （开发板实测）。

## 判据

每个程序都按下面几条判。

1. 会话 1 启动，不崩溃；进程里加载的是本项目的 Vulkan 驱动，用 `vulkaninfo` 或 `VK_LOADER_DEBUG=driver` 看是否报告 Mali-G610。
2. 窗口在第一个口的桌面上，Linkr 截图里画面正确。
3. 连续运行 5 分钟，GPU 内核驱动的日志里没有超时恢复与设备丢失；进程正常退出。
4. 帧率：采用硬件路线时 vkcube 不低于 55 帧/秒。
5. 每帧 CPU 时间低于同一程序在软件路线（`MESA_VK_WSI_DEBUG=sw`）下的值。
6. 退出后 GPU 设备的状态是 Code 0，当前路径的回归测试 0 项失败。

## 做法

1. 在会话 0 运行 `vulkaninfo --summary` 与完整输出。只复制 `vulkaninfo.exe`，使用系统的加载器。

   ```
   vulkaninfo --summary
   ```

2. 在会话 1 运行有窗口的程序。截图脚本在进程出现后的第 10、18、26 秒各截一张 Linkr。`-ProbeArgs` 的值以 `--` 开头时写成 `-ProbeArgs:'…'`，否则 PowerShell 不把它当参数值。
3. Godot 的命令行：`--path <项目目录> --rendering-driver vulkan --rendering-method forward_plus|mobile --print-fps --quit-after 1500`；编辑器加 `-e`；兼容模式用 `--rendering-driver opengl3 --rendering-method gl_compatibility`。
4. Blender 后台渲染默认场景一帧：`blender.exe -b --factory-startup [--gpu-backend vulkan] --python bl-render.py -- <输出 png>` （开发板实测）。
5. 运行前确认画面符合[显示测试的安全规则](../../../testing/display-safety.md)：上面几个程序的界面与测试场景都是静止的。

## 开发板判据

判据文件是 [board-checks.psd1](board-checks.psd1)。上一节第 4 步的 Blender 后台渲染写成切片 `blender`，不建窗口，无人值守。

| 切片 | 判什么 | 判据 |
|---|---|---|
| `blender` | 会话 0 运行 `blender.exe -b --factory-startup --gpu-backend vulkan`，渲染器取 EEVEE，把工厂设置的缺省场景渲染成一张 320×180 的 PNG | 进程退出码 0；渲染脚本写到最后一行；PNG 存在且不是空文件；渲染之后 `gpu.platform` 报的后端是 `VULKAN`（后台模式取不到时这一条记 `SKIP`）；内核日志干净 |

- 程序取开发板 `C:\rock5t\vk-apps\` 下解好的一份（上面"测过的程序"一节），不安装，不进驱动包；找不到 `blender.exe` 时整片记 `SKIP`。渲染脚本由步骤写进临时目录。
- 步骤设 `VK_LOADER_DRIVERS_SELECT=*panfrost*`，加载器只装本驱动的清单，开发板上另装的 Dozen 不进来。
- 步骤自己写的行（都只记录，判据只用上面那几条）：`BL-STAGE`（第一行，含时刻）、`BL-ENV`（这次的 pwsh 版本、会话号、`TEMP`、工作目录）、`BLENDER-EXE` / `BLENDER-MISSING`、`BL-PATH`（渲染脚本、PNG 与日志的路径）、`BL-EXIT`、`BL-LOG`、`BL-PNG`、`BL-ELAPSED`，异常时另有 `BL-ERROR`。`BL-EXIT`、`BL-LOG`、`BL-PNG`、`BL-ELAPSED` 写在 `finally` 里，所以 Blender 抛异常或提前退出时证据照样有这四行。
- 判据第 2～6 条要窗口、截图或连续 5 分钟，不在判据文件里；vulkaninfo 与 Godot 两个程序也不在。

### 空输出的排查

`blender` 切片在开发板上连续四次复跑的证据 `blender.txt` 都是 0 字节，判出来的是 `blender.txt is empty (0 bytes)`。0 字节不是"Blender 没输出"：这一步由 pwsh 起一段多行 `-Command`，运行器在生成的步骤脚本末尾还会写一行 `exit=$LASTEXITCODE`（`tools\ci\lib\board-exec.ps1` 的 `New-BoardStepScript`），四次证据里连这一行都没有，说明步骤脚本没跑到末尾，失败在"步骤脚本 → 内层 pwsh"这一段。步骤本身跑到了：同一轮的证据里有 `KLOGR from …` 头，也没有 `INVALID` 行；把这一步生成出来的脚本原样回放到板上同一个入口（`tools\board\board-agent.ps1 run-step`），输出四行正常，参数与路径本身不产生 0 字节。剩下的可能只在开发板一侧的上传或运行：`Put` 是 `scp -q`、失败不报（`board-exec.ps1` 的注释写明），而单步路径没有 `run-steps` 那样的 `#@CRIT-BUNDLE <标记>` 新鲜度核对，板上留着空文件或旧同名文件时就会"退出码 0、什么也没打印"。

据此把这一步的输出结构改成：第一行 `BL-STAGE`（立即写，先于找 `blender.exe` 与目录扫描），`BL-EXIT`/`BL-LOG`/`BL-PNG`/`BL-ELAPSED` 放进 `finally`，异常时先写 `BL-ERROR`；另加 `BL-ENV` 与 `BL-PATH`，并给这几个只记录的行加判据（`engine`/`done`/`exit`/`png` 四条判据没动）。渲染脚本的 `$src` 数组改成逗号分隔的元素，不再依赖换行；整段 `-Command` 被接成一行时仍会解析错，但会打出一行 `ParserError`，不会 0 字节——0 字节的防线是 `BL-STAGE` 与 `finally` 那几行。

- 还要在开发板上复跑一次：先看有没有 `BL-STAGE` / `BL-ENV` 两行。有 → 这条路是通的，后面的 `BL-EXIT`/`BL-PNG` 就是渲染的真实结论；连 `BL-STAGE` 都没有 → 问题在板端的上传或运行，不在判据文件里。
- 若确属上传或运行，改法在运行器一侧：给单步路径补一条与 `run-steps` 同类的核对（上传前在本地写标记与字节数，`run-step` 读到不一致就不跑并答一行 `ERROR`）。影响面是 `tools/ci/lib/board-exec.ps1` 的单步路径（`Invoke-BoardRunStep`）与 `tools/board/board-agent.ps1` 的 `run-step`，本模块的判据文件改不动它。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的路径，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-WSI-APPS[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:docs/vulkan/wsi/apps/` | — |
| `blender` | 切片 | `VK-WSI-APPS:blender` | — |

- 本模块不写代码（见 [README.md](README.md) 的"职责"），`源码` 行取本目录：判据文件与渲染做法改动时读数变旧。被验证的驱动代码归各自的模块，那些模块改动不使本模块的读数变旧。
- 表里没有 `L2` 行：本模块没有主机单测。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-25 | 0.0.1025.2001 | vulkaninfo：`deviceName` 是 `Mali-G610 MC4`，`apiVersion` 是 1.4.335，`driverName` 是 `panvk`，`conformanceVersion` 是 1.4.1.2；`geometryShader`、`tessellationShader`、`fillModeNonSolid` 为假 |
| 2026-10-25 | 0.0.1025.2001 | Godot 的 Vulkan Forward+：通过：`Vulkan 1.4.335 - Forward+ - Using Device #0: ARM - Mali-G610 MC4`，`present path d3d11`，60 帧/秒，退出码 0，内核无故障与超时复位 |
| 2026-10-25 | 0.0.1025.2001 | Godot 的 Vulkan Mobile：通过：`Forward Mobile`，60 帧/秒，退出码 0 |
| 2026-10-25 | 0.0.1025.2001 | Godot 编辑器（Vulkan）：通过：完整界面与 3D 视口，`Editor FPS: 145` |
| 2026-10-25 | 0.0.1025.2001 | Godot 兼容模式：不通过：zink 只有 OpenGL 2.1，Godot 改用 ANGLE；ANGLE 的 D3D11 设备被允许列表拒绝。放行后场景的顶点着色器编译失败，`R10G10B10A2_UNORM` 的 BitBlt 交换链交帧失败 |
| 2026-10-25 | 0.0.1025.2001 | Blender：不通过：Vulkan 后端缺几何着色器、顶点阶段存储与原子操作、多视口、裁剪距离四项；退回 OpenGL 后后台模式崩溃，开窗口时弹出"需要 OpenGL 4.3" |
| 2026-10-26 | 0.0.1026.945 | Godot 的 Vulkan Forward+：通过：60 帧/秒 24 行，退出码 0；`not offered` 0 行、`MESA: error` 0 行，内核日志没有 `BuildPagingBuffer -> 0xc01e0001`，只剩进程退出时的两条正常 `W` 行 |
| 2026-10-26 | 0.0.1026.945 | Godot 兼容模式（放行后）：通过：`OpenGL ES 3.0 (ANGLE ...) - Compatibility - Using Device: ... RK3588 Mali-G610 GPU (WDDM render-only) ... Direct3D11`，画出测试场景，`Project FPS` 72 行（20～21 帧/秒）；没有着色器编译失败与交帧失败。`R10G10B10A2_UNORM` 的帧经 GDI 读回加缩位，每帧约 17.5 ms，帧率受它限制 |
| 2026-10-26 | 0.0.1026.1455 | Godot 的 Vulkan Forward+ 连续 5 分钟（判据第 3 条）：通过：`--quit-after 19800` 运行 5 分 28 秒，`Project FPS: 60 (16.66 mspf)` 328 行、全是 60，退出码 0；这段时间的内核日志没有 `E` 行、`CS_FATAL`、`FATAL_FAULT` 与复位，系统日志没有超时恢复事件；第 30、150、290 秒的 Linkr 截图都是测试场景 |

- 表中各行来自三次运行；连续 5 分钟那一轮另在一次收尾运行中取得。
- 判据第 3 条用 Godot 的 Vulkan Forward+ 做完。那一轮截图脚本取到的内核日志片段是空的（日志在运行中轮转），因此改为直接查板上 `rk3588gpu-kernel.log` 与 `.log.1` 覆盖的 15:47:08～15:53:28 一段。
- 表中前六行所用的驱动里，Godot 每轮有上千行 `not offered` 与十几行 `0xc01e0001`，都是把正常情况按错误级别输出；现在的驱动不输出这两类行。
- 表中两行兼容模式的测试要把 Godot 加进当时的允许列表。现在的放行策略是缺省放行、只按拒绝名单拒绝，不需要再放行，见[拒绝名单](../../../d3d-umd/loading/allowlist/README.md)（`D3D-LOAD-ALLOW`）。
- Blender 缺的四项 PanVK 能力分别是几何着色器、顶点阶段的存储与原子操作、多视口、裁剪距离。前两项归[几何、细分与流输出](../../gs-tess-so/README.md)（`VK-GTS`），后两项归[光栅化补齐](../../raster/README.md)（`VK-RAST`）。
