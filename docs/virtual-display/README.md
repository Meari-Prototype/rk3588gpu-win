---
id: VDP
title: 内置虚拟显示器
paths: []
---
# 内置虚拟显示器

本大模块让开发板不接显示器时也有桌面。虚拟显示器驱动向 Windows 报告 1～4 台虚拟显示器。dwm 在 GPU 上合成桌面，驱动取到帧后立即交还，不输出画面。

## 组件总览

| 中模块 | 管什么 | 主要入口 | 文档 |
|---|---|---|---|
| 虚拟显示器驱动 | 报告 1～4 台虚拟显示器、取帧与交还、GPU 更换后恢复 | `idd/rk3588idd.cpp` | [虚拟显示器驱动](driver/README.md) |
| 启用与配置 | 什么时候报告、报几台、报什么模式、改值怎么生效、怎么装进来 | 设备硬件键里的三个值、`vmon-config.ps1` | [启用与配置](config/README.md) |

- 虚拟显示器是桌面存在的地方，不是画面出口。它没有任何接口把画面送到 HDMI 或网络。
- 缺省配置下，只有两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时才报告虚拟显示器。
- 设备本身由 `install-resident.ps1` 装入，新建的设备缺省启用。

## 下级模块

<!-- docs-tree:begin -->
- [启用与配置](config/README.md)（`VDP-CFG`）
- [虚拟显示器驱动](driver/README.md)（`VDP-DRV`）
<!-- docs-tree:end -->

## 一帧画面的去向

1. 虚拟显示器到达后，Windows 在 GPU 上为它分配交换链。
2. dwm 把桌面合成到这个交换链里。
3. 驱动取到一帧，放掉表面引用后交还。
4. 驱动不读回像素、不保存位图，也不向 HDMI 送帧。

- 桌面只存在于 GPU 的合成结果里，没有第二个副本。
- 取帧与交还的细节见[虚拟显示器驱动](driver/README.md)。渲染适配器换了以后怎么恢复见 [GPU 重启恢复与失败保护](driver/recovery/README.md)。

## 不接显示器时用远程软件进桌面

用途：开发板不接显示器时，用远程软件连上 Windows 桌面。开发板上装的是 RustDesk。

前提：

- 驱动包里有 `idd\`。常驻安装脚本会装上虚拟显示器驱动。
- 新建的虚拟显示器设备装完缺省启用。
- `Presence` 缺省 1：只在两个 HDMI 口与 Type-C 的 DP 输出都没接显示器时才报告。

### 启用

1. 在开发板上以管理员身份打开 PowerShell 7。
2. 运行常驻安装脚本。

   ```
   pwsh -NoProfile -File <包目录>\install-resident.ps1
   ```

   结果：汇总里有一行 `vmon`，例如 `installed <版本>, enabled`。
3. 查看三个值的原值与设备状态。

   ```
   pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Show
   ```

   结果：打印三个值的原值与类型、设备状态，以及日志里最后一行 `VMON config applied`。
4. 拔掉两个口的 HDMI 线，Type-C 口上接着 DP 显示器时也拔掉。不用动线时，把 `HpdForceMask` 设为 7 做模拟（3 只盖两个 HDMI 口）。
5. 在驱动日志里确认虚拟显示器到达。

   结果：依次有 `VMON arrival pending`、`VMON arrival`、`MONITOR_ARRIVE … slot=0`、`FIRST_FRAME`。
6. 用 RustDesk 连开发板，在它的显示器菜单里选虚拟显示器。

   结果：看到 Windows 桌面，鼠标与开始菜单可用。

> 注意：不接显示器开机时，两个 HDMI 口与 DP 输出都报没接，Windows 只认到虚拟显示器，远程软件截的就是它。

### 三个开关

三个值都在设备的硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）下。缺省安装不写这些值，驱动按缺省值工作。旧版本放在 `HKLM\SOFTWARE\RK3588\VirtualMonitor`，能写时升级后第一次读到把它们搬进硬件键；旧值不删，硬件键只能只读打开时每次读都回退旧值。

| 开关 | 类型 | 缺省 | 管什么 |
|---|---|---|---|
| `Presence` | REG_DWORD | 1 | 1 = 只在两个 HDMI 口与 Type-C 的 DP 输出都没接时报告；0 = 设备启用就报告 |
| `Count` | REG_DWORD | 1 | 报几台，1～4。台号从 0 起，连接器号等于台号 |
| `Mode` | REG_SZ | `1920x1080@60` | 首选模式，形如 `<宽>x<高>@<刷新>`，是模式表里的一项 |

- 三个模式回调都报同一张 28 项模式表，`Mode` 在里面时标为首选。
- 改值不用停用设备：驱动每 2 秒读一次，最多约 2 秒生效。
- 键或值不存在时按缺省，不写原因。初始化时其它读失败、类型不对、取值超范围时按缺省并写一行原因；设备启用后每 2 秒重读失败时保持当前配置。
- 只接着显示器、又想要一台常驻扩展屏时，把 `Presence` 设为 0。

### vmon-config.ps1 怎么用

| 参数 | 作用 |
|---|---|
| 不给参数、`-Show` | 只查看：三个值的原值与类型、设备状态、最后一行 `applied` |
| `-Presence 0\|1` | 写 `Presence`，REG_DWORD |
| `-Count 1..4` | 写 `Count`，REG_DWORD |
| `-Mode <宽>x<高>@<刷新>` | 写 `Mode`，REG_SZ |
| `-Reset` | 删掉三个值，回到驱动缺省 |
| `-Restart` | 写完重启设备。虚拟显示器会全部消失再出现，只在等不到生效时用 |
| `-WaitSec <秒>` | 等生效的秒数，缺省 10 |
| `-DryRun` | 只打印要做的事，不写注册表 |

命令（开发板上，管理员 pwsh 7）：

```
pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Show
pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Presence 1
pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Count 2
pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Mode 1280x720@60
pwsh -NoProfile -File C:\rock5t\idd\vmon-config.ps1 -Reset
```

结果：写值那次末行是 `RESULT: applied gen=<g> presence=… count=… mode=… reported=<k>`。

- 等不到生效时末行是 `RESULT: TIMEOUT (no 'VMON config applied' within <s> s; rerun with -Restart)`。
- 设备停用时只写值，末行是 `RESULT: saved (device disabled; applies when enabled)`。
- 退出码：0 生效、已保存或只查看；1 超时或驱动拒绝写入值；2 环境问题；4 用法错误或取值不合格。
- 参数、`RESULT` 行与退出码的完整说明见[运行时生效](config/runtime-apply/README.md)的"板上脚本"。

### 插上与拔掉显示器时的表现

下表的"显示器"指两个 HDMI 口与 Type-C 的 DP 输出上的任一台，三处同等对待。

| 时刻 | 驱动看到的 | 系统与屏幕 |
|---|---|---|
| 开机前接了任一台显示器 | 掩码非 0 | 不报虚拟显示器，远程软件只看到接着的那台 |
| 运行中接上任一台显示器 | 掩码变为非 0，当次就撤 | 约 2 秒内虚拟显示器离开，桌面回到接着的显示器 |
| 运行中拔掉最后一台显示器 | 第一次读到掩码 0 | 只写 `VMON arrival pending`，还不出现 |
| 拔线后约 2 秒 | 第二次检测仍是掩码 0 | 虚拟显示器到达，`reported` 等于 `Count` 的值 |
| 显示器休眠让 HPD 拉低约 0.75 秒 | 只看到一次掩码 0 | 不出现，也不离开 |

- 到达要连续两次读到掩码 0，拔线后因此晚约 2 秒出现。离开不去抖，插上就撤。
- 拔线后重启开发板，虚拟显示器在开机后重新到达。`Count` 大于 1 时每台各有一个槽与一条交换链。
- `HpdForceMask` 只骗过本驱动。Windows 仍看到接着的显示器，它因此不能代替真插拔的验收。

## 与其他大模块的接口

- GPU 内核驱动 › 显示器管理 › 热插拔：诊断查询 0xE03 报出两个 HDMI 口与 DP 输出的连接掩码与变化序号。本大模块只读这个结果，判定规则见[启用策略](config/policy/README.md)。测试开关 `HpdForceMask` 的取值与影响见[热插拔的开关说明](../display/monitors/hotplug/reference.md)的"开关"表。
- 显示输出：物理显示器的点亮、EDID 与拓扑归它。虚拟显示器不参与物理口的输出。
- D3D 用户态驱动：dwm 用它在本 GPU 上合成桌面。D3D 用户态驱动拒绝 dwm 时桌面会反复崩溃，处理见[虚拟显示器驱动](driver/README.md)的"边界"一节。
- 安装与发布：驱动包缺省带 `idd\`，常驻安装的第 6b 步装或升级本设备，见[安装选项](config/install-options/README.md)。
- 测试与诊断工具：开发板脚本 `screen-grab.ps1`、`display-mode.ps1 -ListModes`、`paint-screen.ps1` 用来采判据，见[开发板辅助脚本](../testing/helpers/board-scripts/README.md)。判据与验收流程见[启用策略的测试](config/policy/testing.md)。

## 边界

- 不管物理口的插拔检测与连接状态，归 GPU 内核驱动的[热插拔](../display/monitors/hotplug/README.md)。
- 不管画面的输出与呈现。虚拟显示器没有输出接口。
- 不提供远程协议与网络传输。用哪台屏、怎么编码由远程软件自己决定。
- 不保证窗口不开在看不见的屏上。接着显示器又设 `Presence` = 0 时，系统仍可能把窗口放到虚拟显示器上。
- 旧显示路径已退役。

## 术语

| 术语 | 含义 |
|---|---|
| 虚拟显示器 | 本驱动向 Windows 报告的一台 HDMI 类型显示器，没有物理接口。 |
| 台号、槽位 | 第几台虚拟显示器，从 0 起。台号等于连接器号，也是驱动里槽的下标。 |
| 首选模式 | 系统第一次见到这台显示器时使用的模式，取自 EDID 的第一个详细时序。 |
| 0xE03 | GPU 内核驱动的只读诊断查询，返回两个 HDMI 口与 DP 输出的连接掩码与变化序号。 |
