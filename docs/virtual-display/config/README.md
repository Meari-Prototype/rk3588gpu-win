---
id: VDP-CFG
title: 启用与配置
paths: []
---
# 启用与配置

本中模块管虚拟显示器的三个值：什么时候报告、报几台、报什么模式。三个值改了就生效，不用停用设备。装包与安装开关也在这里。

## 三个值

| 值 | 类型 | 缺省 | 管什么 | 细节 |
|---|---|---|---|---|
| `Presence` | REG_DWORD | 1 | 只在两个 HDMI 口与 Type-C 的 DP 输出都没接时报告 | [启用策略](policy/README.md) |
| `Count` | REG_DWORD | 1 | 报几台，1～4 | [启用策略](policy/README.md) |
| `Mode` | REG_SZ | `1920x1080@60` | 首选模式与 EDID 里的第一个详细时序 | [模式配置](modes/README.md) |

- 三个值都在设备的硬件键（`HKLM\SYSTEM\CurrentControlSet\Enum\<设备实例路径>\Device Parameters`）下。缺省安装不写这些值，驱动按缺省值工作。旧版本放在 `HKLM\SOFTWARE\RK3588\VirtualMonitor`，能写时升级后第一次读到搬到硬件键；旧值不删，硬件键只能只读打开时每次读都回退旧值。
- 键或值不存在时按缺省，来源记 missing，不写原因。初始化时其它读失败、类型不对、取值超范围时按缺省并写一行原因；设备启用后每 2 秒重读失败时保持当前配置，见[运行时生效](runtime-apply/README.md)。解析见 `idd/idd_vmon_policy.h` 的 `ParsePresence`、`ParseCount` 与 `idd/idd_edid.h` 的 `ParseModeString`。
- 三个值分三次读，注册表读不是原子的。一次读到一新一旧时，按读到的组合对一次账，下一周期再对一次。

## 一次配置变化怎么生效

1. 在开发板上运行 `vmon-config.ps1`，或直接写注册表。
2. 驱动每 2 秒读一次三个值，与上一次生效的配置比较。
3. 有差异时增减槽位，或把在场的虚拟显示器全部重建。
4. 驱动写两行日志：`VMON config … (changed: …)` 与 `VMON config applied … reported=<k>`。
5. 脚本凭第二行确认生效。

- 全程不停用设备、不重启宿主进程，最多约 2 秒生效。
- 读配置失败（不是"找不到"）时保持当前配置，不因为一次读失败撤掉虚拟显示器。
- 差异表、读失败的写法与日志格式见[运行时生效](runtime-apply/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [启用策略](policy/README.md)（`VDP-CFG-POL`）：`Presence` = 1（缺省）时只在两个 HDMI 口与 Type-C 的 DP 输出都没接时报告，到达去抖；GPU 重启或晚于本驱动启动时重新查找 GPU 的适配器。
- [模式配置](modes/README.md)（`VDP-CFG-MODE`）：报一张 28 项的常用模式表，开关 `Mode` 作首选并入；EDID 带建立时序与标准时序。
- [运行时生效](runtime-apply/README.md)（`VDP-CFG-APPLY`）：每 2 秒读一次配置，按差异增减或重建显示器、起停连接检测，不重启设备；板上配置脚本 `vmon-config.ps1`。
- [安装选项](install-options/README.md)（`VDP-CFG-INST`）：随驱动包安装虚拟显示器，新建的设备缺省启用；常驻安装用 `-VirtualMonitor` 参数打开或关闭。
<!-- docs-tree:end -->

## 装进来

- `tools\build.ps1` 缺省把虚拟显示器驱动的整包拷进驱动包的 `idd\` 子目录，给 `-NoIdd` 才不带。
- 常驻安装的第 6b 步按设备的起点装或升级，终态由 `-VirtualMonitor` 决定。新建的设备不给参数时启用。
- 开发板配置脚本 `vmon-config.ps1` 随包分发，装包时拷到 `C:\rock5t\idd\`。细节见[安装选项](install-options/README.md)。

## 边界

- 台号、连接器号、ContainerId 与每台的 EDID 副本归[显示器报告](../driver/monitors/README.md)。
- 0xE03 的掩码与序号归 GPU 内核驱动的[热插拔](../../display/monitors/hotplug/README.md)。本中模块只读它的结果。
- 装包、升级与回归的整个流程归[常驻安装与升级](../../install/setup/resident/README.md)。
- 开发板判据与远程软件的验收流程见[启用策略的测试](policy/testing.md)。
