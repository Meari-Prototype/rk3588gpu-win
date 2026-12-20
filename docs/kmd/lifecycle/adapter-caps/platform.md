# 适配器能力查询的系统行为

- 文档号：`KMD-LC-CAPS`。

本文件写本模块在开发板上量到的数字与应答取值依赖的平台数值。系统在什么时候问哪些类型、容忍哪些失败，见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md)，这里只给链接与本模块自己的结论。

## 1. 询问的时机

系统在哪些时机问哪些类型、启动序列里的先后、运行期的反复询问，见[询问的时机](../../../external/dxgkrnl/adapter-startup.md#询问的时机)与[诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。本模块在开发板上取到的读数：

- 会话内计数：0 被问 7 次、24 被问 245 次、25 被问 76 次，其余各 1～4 次。开发板实测。
- 类型号与它在启动序列里的位置对得上，就能判断某个查询失败在启动的哪一步。开发板实测。

## 2. 系统容忍与不容忍

| 类型或字段 | 系统的行为 |
|---|---|
| 16 `DISPLAY_DRIVERCAPS_EXTENSION` | 不支持时系统无法创建显示相关对象，事件 549 返回 `0xC00000BB` |
| 24/25/26 | 不支持被容忍，但每次留一行 `W` |

`64BITONLYCAPS` 的失败被容忍、`FlipOnVSyncMmIo` 为 0 时返回 `0xC000000D`、`PHYSICALADAPTERCAPS` 回 0 句柄蓝屏 `0x7E`、不声明运行时电源管理就不问 `NUMPOWERCOMPONENTS`，这四处的条件与系统的行为见[启动的检查顺序](../../../external/dxgkrnl/adapter-startup.md#启动的检查顺序)、[FlipOnVSyncMmIo 必须置位](../../../external/dxgkrnl/adapter-startup.md#FlipOnVSyncMmIo%20必须置位)与[运行时电源组件](../../../external/dxgkrnl/adapter-startup.md#运行时电源组件)。本模块的应答里，能力位报假、组件数回 0，见第 3 节与 [reference.md](reference.md)。

## 3. 应答取值依赖的平台数值

GPU 地址空间的能力（页表 4 级、每级 9 位索引、4 KiB 页、VA 48 位、PA 40 位）见[GPU 页表格式的地址空间能力](../../../external/mali-g610/paging.md#地址空间能力)，这里只列本模块的应答取值。

| 数值 | 值 |
|---|---|
| `HighestAcceptableAddress` | 0xFFFFFFFFFF，取物理地址上限 |
| 内部 VA 段 | 2^47 至 2^48 |
| `WDDMVersion` | 按编译级别取：2.7 = `0x2700`、2.9 = `0x2900`、3.0 = `0x3000`、3.1 = `0x3100`、3.2 = `0x3200`；缺省级别 30 |
| `_CCA` | 0，因此不报缓存一致 |

开发板实测：预留区落在 `[0x200000, 0x4200000)`，不在内部 VA 段内。可见 `BaseAddress = 0` 时 VidMm 不从该段选址，该字段与驱动预留区无关。

## 4. 开发板实测的输出长度

系统给的长度与本驱动的结构大小逐项对得上；逐类型的入出字节数与它们在启动序列里的位置见[询问的入出长度](../../../external/dxgkrnl/adapter-startup.md#询问的入出长度)。本驱动对各类型的返回见 [reference.md 的失败返回码](reference.md#5.%20失败返回码)：47 `64BITONLYCAPS` 返回不支持，其余类型成功。开发板实测。

- 第二趟 `QUERYSEGMENT4` 的步长是 104，比本驱动的 96 字节大；驱动按 104 步进写。开发板实测。
- 旧 HDMI 显示驱动对类型 47、20 返回不支持，对 16 清零返回成功；本驱动开着显示时也答 16。开发板实测。
- 24/25/26 的输入长度都是 4，按一个 `UINT` 读；非 0 返回参数错。
