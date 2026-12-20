# 翻页的硬件与系统事实

本文件写翻页遇到的硬件与系统约束。VOP2 的寄存器偏移、`CFG_DONE` 提交值、MST 的写与读语义见
[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)，这里不重复。

## 写扫描地址的约束

- 一般约束见[地址约束](../../../external/vop2-hdmi/README.md#地址约束)。
- 整面也不许跨 4 GiB，起点与长度一起核。
- `vop_mmu` 未就绪时整面必须落在光圈段的物理区间内；光圈段簿记不可用时按越界处理。
- 就绪之后扫描地址是光圈的 IOVA：整面必须落在 `[B, B + 1 GiB)` 内，`B` 是段描述符报的 IOVA 基址。分页打开时
  写进 MST 的是 IOVA，不再是物理地址（见[外部组件文档的分页一节](../../../external/vop2-hdmi/README.md#地址约束)）。
- 就绪之后还要核首页与末页的表项：有效且不指向驱动哑页或 VidMm 撤下时给的 `DummyPage`（`RkgVopMmuScanCheck`）。

## 整面长度

- 长度 = (高 − 1) × 行距 + 宽 × 4，不是 高 × 行距。
- 原因：VOP2 最后一行只读宽 × 4 字节。
- 行距小于宽 × 4、几何为 0、长度到 4 GiB 时都算不可用。

## 能直接扫描的像素格式

- 只有 `D3DDDIFMT_A8R8G8B8`（21）与 `D3DDDIFMT_X8R8G8B8`（22）能直接交给 VOP2。
- 别的格式要经 blit 换，直接翻转不做 blit。
- 行距带填充仍能扫描：VOP2 按字节行距取每行首地址。

## 系统给的主表面地址

系统只给段号与段内地址，不给分配的格式、行距与尺寸，两种地址口径都可能给，见
[flip-vsync.md](../../../external/dxgkrnl/flip-vsync.md#翻页的输入)。本模块自己的约束：

- 驱动只能用提交模式核对能不能直接扫描。
- 开发板实测：`PrimaryAddress` 等于光圈段基址，即含段基址的口径。
- 未就绪时驱动只按含段基址的口径换算；段内偏移的数值换不过，按拒绝处理。原因与光圈段的基址要求见
  [光圈段与 `vop_mmu` 映射的地址换算](../../../kmd/memory/scanout-segment/design.md#渲染页表的页表项对光圈页的换算)。
- 就绪之后段地址就是光圈的 IOVA：驱动只核段号 1、地址按页对齐、整面落在 `[B, B + 1 GiB)` 内。小于基址的数值
  按段内偏移口径（2）拒绝，拒绝行写出段号、地址、长度与光圈基址、长度。

## 调用时机

- 系统在合成完成后调一次 `SetVidPnSourceAddress` 交出新的主表面，见
  [flip-vsync.md](../../../external/dxgkrnl/flip-vsync.md#翻页的输入)。
- `ContextCount` 在系统侧没有定义。驱动按自己的划分：为 0 且在 PASSIVE 时走慢路径，否则退回每帧路径。系统侧的
  读法见 [ContextCount](../../../external/dxgkrnl/flip-vsync.md#ContextCount)。
- DDI 允许在 DISPATCH_LEVEL 调用，因此这条路径不能睡眠。
- 驱动声明 `FlipCaps.FlipOnVSyncMmIo`。为什么必须置位见
  [FlipOnVSyncMmIo 必须置位](../../../external/dxgkrnl/adapter-startup.md#FlipOnVSyncMmIo%20必须置位)。
- 端口 1 没点亮时，源 1 接目标 1 的翻页一律拒绝；点亮之后，源 1 接目标 1 时翻页写端口 1 的扫描地址。
  写哪个口由该源的目标位图决定，与源号无关；源 1 接目标 0 时写端口 0，不受端口 1 点亮状态影响。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 提交模式 | 1920×1080、行距 7680、格式 21 |
| 模式切换的记账 | 开发板实测：段 2、地址 `00000000dec20000`、`pa 00000000dec20000`、`form 1`，已确认 |
| 每帧翻页 | 那次上板 `disp.flip` 只有模式切换一行，没有每帧记录 |
| 每帧翻页第一次走通 | 开机约 2 分钟 `flip 424 / reject 0`；扫描地址从 `0xDEC20000` 换到 `0xDF409000`，Linkr 出登录画面与桌面 |

- 慢路径的写入与确认读数见[第一个口接管的硬件事实](../port0-takeover/platform.md#开发板实测值)。
- 那次上板在换地址之后因退役前的扫描段换出蓝屏，历史背景见[光圈段与 vop_mmu 映射的排障](../../../kmd/memory/scanout-segment/troubleshooting.md)。
- 拒绝路径与慢路径超时都有上板记录（开发板实测）：拒绝路径按开关 `FlipRejectOnce` = 1 注入，一笔都不写
  （`no register written`），`gpudiag disp` 的 `reject` 计 1；慢路径超时按值 3 注入一次，日志写
  `switch port 1 -> 0xd6a10000 TIMEOUT (injected by FlipRejectOnce 3)`，随后回写旧地址并确认
  （`port 1 rollback -> 0xd6a10000 confirmed`）。复现步骤见 [testing](testing.md)。
- 每帧路径的写点拒绝注入（值 2）未上板验证。
