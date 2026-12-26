# 第一个口接管的硬件与系统事实

本文件写本模块读写的寄存器、写路径与开发板读回。VOP2 的寄存器定义、字段布局、地址约束与写读语义见
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，这里不复述。

## 本模块读的寄存器

| 寄存器 | 偏移 | 读来做什么 |
|---|---|---|
| ESMART2 `REGION0_YRGB_MST` | `0x1C14` | 接管时读固件正在扫描的地址 |
| VP2 `DSP_CTRL` | `0xE00` | 接管时读 bit31，判断是否 standby |
| VP2 `DSP_HTOTAL_HS_END` | `0xE48` | 接管时读，存进 `Disp->Post.Timing` |
| VP2 `DSP_HACT_ST_END` | `0xE4C` | 同上 |
| VP2 `DSP_VTOTAL_VS_END` | `0xE50` | 同上 |
| VP2 `DSP_VACT_ST_END` | `0xE54` | 同上 |

- 接管只在 `GpuDisplay` 打开且端口表里有第一个口时读这些寄存器。
- 时序读在判断 MST 之前，因此接管失败时时序仍然可用。

## 本模块写的寄存器

| 写路径 | 寄存器 | 偏移 | 写什么 |
|---|---|---|---|
| `RkgDispIssueBaseLayout`（每帧只写地址的一支，只写不读） | ESMART2 `REGION0_YRGB_MST`、`CFG_DONE` | `0x1C14`、`0x000` | 新地址，再写 `0x00048004` |
| `RkgDispSwitchScanBase`（PASSIVE，写后轮询） | 同上 | 同上 | 同上；超时回写旧值 |
| `RkgDispStop`（停机交还） | 同上 | 同上 | 接管时读到的地址，再提交；等 40 ms |
| `RkgDispPort0DeskSwitchTo` 正向（接管之后换 CLUSTER2） | CLUSTER2 块（`0x1400` 起）13 笔、ESMART2 `REGION0_CTRL`、`CFG_DONE` | `0x1400`～`0x1500`、`0x1C10`、`0x000` | CLUSTER2 按[Cluster 窗口与 AFBC](../../mpo/cluster-afbc/README.md)的打开写表（地址与几何取 ESMART2 的读回，含 `0x146C` 的行缓冲半块位），ESMART2 的 WIN_EN 清 0，一笔提交后轮询读回；不符按快照原样写回 3 笔（`0x1C10`、`0x1400`、`0x1500`） |
| `RkgDispPort0DeskSwitchTo` 反向（停机换回 ESMART2） | ESMART2 的 MST 与 `REGION0_CTRL`、CLUSTER2 两个使能位、`CFG_DONE` | `0x1C14`、`0x1C10`、`0x1400`、`0x1500`、`0x000` | ESMART2 的 MST 写当前扫描地址（CLUSTER2 的 MST 读回值），一笔提交 |

- 表中的换址入口都经唯一写点 `RkgDispIssueBaseLayout`（慢路径 `RkgDispSwitchDesk`），它只写本口的 MST 与 `CFG_DONE`（AFBC 布局另写 `AFBCD_HDR_PTR`）。
- 换地址路径的其它显示控制器寄存器只读；中断屏蔽、清除、使能在另一条写路径，见[垂直同步中断的设计](../vsync/design.md#接入与使能)。
- 停机交还在扫描地址已等于接管值时只读、不写。
- 换桌面窗口的两条路径不经唯一写点（与按快照原样写回的提交点、换模式第 6 步同一类）：14 笔或 4 笔要与地址在同一笔
  `CFG_DONE` 里生效，唯一写点只认 MST 与 `CFG_DONE` 两笔。

## 地址约束

- 本模块按[地址约束](../../../external/vop2-hdmi/README.md#地址约束)核对接管读回的 MST 与每次换址的目标地址。

## 写与读的语义

- 见[写与读的语义](../../../external/vop2-hdmi/README.md#写与读的语义)。本模块在交还时等扫描地址读回一致。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 冷启动读到的第一个口 MST | `0x00000000E76E0000` |
| 旧 HDMI 显示驱动在运行时读到的 MST | `0x00000000EE6F7000` |
| VP2 时序读回 | `0x0898002C`、`0x00C00840`、`0x04650005`、`0x00290461` |
| VP2 `DSP_CTRL` 读回 | `0x0000000F`（standby 0、非隔行、`OUT_MODE` = 0xF） |
| 时序换算结果 | 总 2200×1125、有效 1920×1080、60 Hz、行频 67 500 Hz、像素时钟 148.5 MHz、逐行 |
| 板上实测：换到扫描段块 | 写 `0xDEC20000`，轮询 3 次、22 ms，读回一致；`cfg_done` 读回 `0x00008000` |

- 固件给第一个口设的就是 1080p60。
- `DSP_CTRL` 的 `OUT_MODE` 读回 0xF，standby 为 0 表示第一个口在出图。
