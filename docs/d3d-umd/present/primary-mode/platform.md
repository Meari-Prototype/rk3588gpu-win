# 主表面与切换显示模式的外部规则

这里写 D3D 运行时、dwm 与 Mali-G610 一侧的规则。本项目的做法见 [README.md](README.md) 与 [design.md](design.md)。

## D3D 运行时与 DXGI

| 规则 | 内容 | 依据 |
|---|---|---|
| 切换入口的入参 | 设备、资源、子资源号。没有源号，也没有模式 | `[SDK: um/dxgiddi.h:116-121]` |
| 交分配的调用 | `pfnSetDisplayModeCb(hDevice, &cb)`；结构里只有 `hPrimaryAllocation` 与出参 `PrivateDriverFormatAttribute` | `[SDK: um/d3dumddi.h:3500-3504]` |
| 主表面描述 | 入参 `Flags`、`VidPnSourceId`、`ModeDesc`；出参 `DriverFlags`，由驱动填 | `[SDK: um/dxgiddi.h:220-226]` |
| 描述标志 | `OPTIONAL = 0x1`、`NONPREROTATED = 0x2`、`STEREO = 0x4`、`INDIRECT = 0x8` | `[SDK: um/dxgiddi.h:199-211]` |
| 驱动标志 | `DXGI_DDI_PRIMARY_DRIVER_FLAG_NO_SCANOUT = 0x1`。驱动回这一位表示这份资源不能作扫描主表面，系统就不会对它用 flip 式呈现 | `[SDK: um/dxgiddi.h:213-218]` |
| 函数表位置 | 1.0 与 1.1 两张表里都是第 3 项，驱动按同一格填 | `[SDK: um/dxgiddi.h:662、:674]` |

- 回调成功不等于扫描地址写了。源不处于活动状态时，系统只返回成功、不调内核的设地址接口，见[源的活动状态与扫描地址的写入](../../../external/dxgkrnl/flip-vsync.md#源的活动状态与扫描地址的写入)。
- 每次切换之前，系统还会用这份分配去描述分配；刷新率取不到时这次切换直接失败，见[三类 triage 的出处](../../../external/dxgkrnl/flip-vsync.md#三类%20triage%20的出处)。

## dwm 与应用

| 规则 | 内容 | 依据 |
|---|---|---|
| 换主表面就切换一次 | dwm 建一块新主表面之后调一次切换，顺序是建分配、打主表面标记、切换 | 开发板实测 |
| 换的频率 | 约 0.1 s 换一块，日志里的成功序号很快到五位数 | 开发板实测 |
| 主表面的形态 | 1920×1080、`DXGI_FORMAT_B8G8R8A8_UNORM`、pitch 7680、单 mip、单 array、单采样 | 开发板实测 |

- 应用的全屏独占切换没有板上证据，未验证。

## Mali-G610 与 panfrost

| 事实 | 内容 | 依据 |
|---|---|---|
| 光圈段选择 | 带 `F_SCANOUT` 的分配，或标准分配类型为主表面的，在显示开启且 `vop_mmu` 就绪时放光圈段 1、集合 `0x1`；未就绪走普通段 1 路径。段只看分配私有数据，不看运行时的分配信息 | `driver/alloc.c` |
| 退役前板上实测 | 主表面分配落第 2 段，大小 `0x7e9000`，与 1920×1080、pitch 7680 对得上 | 退役前开发板读数 |

- 段的存在与预留见[可扫描内存段](../../../kmd/memory/scanout-segment/README.md)；分配与段的完整规则见[分配与段](../../../kmd/memory/allocations/README.md)。
