---
id: VDP-DRV
title: 虚拟显示器驱动
paths: []
---
# 虚拟显示器驱动

本中模块是虚拟显示器驱动 `rk3588idd`：报告 1～4 台虚拟显示器、处理交换链、在 GPU 更换或反复失败后恢复。三个小模块共用一份显示器上下文与一套渲染适配器账本。

## 三个小模块怎么配合

| 小模块 | 管什么 | 文档 |
|---|---|---|
| 显示器报告 | 台号、连接器号、ContainerId、EDID 与三个模式回调 | [显示器报告](monitors/README.md) |
| 交换链处理 | 接收系统分配的交换链，循环取帧后交还 | [交换链处理](swapchain/README.md) |
| GPU 重启恢复与失败保护 | 选渲染适配器、回退 WARP、停滞看门狗、宿主进程预算 | [GPU 重启恢复与失败保护](recovery/README.md) |

- 到达的顺序固定：先由显示器报告建对象并报到达，系统随后分配交换链，交换链处理才起线程。
- 离开的顺序固定：先停取帧线程，再报离开。
- 三个小模块都不输出画面。桌面留在 GPU 的合成结果里。

## 交换链的建立与退出

1. 虚拟显示器到达后，Windows 分配交换链，驱动收到回调。
2. 处理线程在渲染适配器上建 D3D11 设备，把它交给交换链。
3. 循环取帧。取到后放掉表面引用并交还；`E_PENDING` 时等 16 ms 再取。
4. 取帧失败或交换链被收回时线程退出，交换链由 Windows 重新分配。
5. 连续失败时改渲染适配器，长期取不到第一帧时回收宿主进程。

- 取帧失败预算与停滞看门狗的判定条件见 [GPU 重启恢复与失败保护](recovery/README.md)。
- 交换链只用一种取帧方式：缓冲在系统内存且开关置位时采用系统内存路径，否则采用表面路径。

## 渲染适配器由谁定

- 适配器初始化：用 DXGI 枚举找到本 GPU，调 `IddCxAdapterSetRenderAdapter` 把它设为渲染适配器。
- 交换链分配到新的 GPU 实例：改记为新 GPU，并换渲染适配器。
- 一个宿主进程的第 4 个 GPU 实例：改为 WARP，此后只用 WARP，直到设备重启。
- 初始化没找到 GPU、轮询时找到，且未报过显示器：一并记为渲染适配器。已有显示器时只更新 0xE03 用的 LUID。
- 0xE03 用的 LUID 单独记，与渲染适配器的账本分开。轮询只改这一份，例外是上面"初始化没找到"那条。
- 选择规则、WARP 预算与看门狗的参数见 [GPU 重启恢复与失败保护](recovery/README.md)。

## 日志与单测

| 位置 | 内容 |
|---|---|
| `C:\rock5t\idd\logs\rk3588idd-<进程号>.log` | 驱动日志，每个宿主进程一个文件。达到 16 MiB 时改名为 `.1`。 |
| `C:\rock5t\idd\logs\install-<时间>.log`、`uninstall-<时间>.log` | 安装和卸载脚本的日志。 |
| `ccd-topo.ps1` 的 `-LogPath` | 拓扑脚本日志。缺省为 `%TEMP%\rk3588idd-ccd-topo.log`。 |

- 驱动日志同时输出到 `OutputDebugString`。日志目录由 `install-idd.ps1` 创建，并授予所有用户修改权限。
- 渲染适配器与 GPU 更换的前缀：`RENDER_SELECT`、`SET_RENDER_ADAPTER`、`GPU_INSTANCE`、`RENDER_REBIND`、`GPU_REMOVED`、`RENDER_FALLBACK_WARP`。
- 交换链的前缀：`ASSIGN_SWAPCHAIN`、`SET_DEVICE`、`SURFACE`、`FIRST_FRAME`、`FRAMES`。
- 恢复的前缀：`WATCHDOG`、`RECOVER_RECYCLE`、`RECOVER_GIVEUP`、`HOST_STATE`。
- 前缀清单与含义见[显示器报告](monitors/README.md)、[交换链处理](swapchain/README.md)与 [GPU 重启恢复与失败保护](recovery/README.md)的日志表。
- 单元测试在电脑上运行：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：末行 `ALL PASSED`。

## 下级模块

<!-- docs-tree:begin -->
- [显示器报告](monitors/README.md)（`VDP-DRV-MON`）：用 IddCx 报告 1～4 台虚拟显示器（开关 `Count`），渲染适配器设为 GPU；每台的连接器号、ContainerId 与 EDID 序列号固定。
- [交换链处理](swapchain/README.md)（`VDP-DRV-SWAP`）：从交换链取帧后直接交还，不读回、不输出。
- [GPU 重启恢复与失败保护](recovery/README.md)（`VDP-DRV-RECOV`）：GPU 重启后改用新的 GPU；反复失败时改用 WARP，系统收回交换链的失效不算失败。
<!-- docs-tree:end -->

## 边界

- 什么时候报告归[启用与配置](../config/README.md)；模式表与 EDID 的取值归[模式配置](../config/modes/README.md)。
- 物理 HDMI 口的点亮与连接状态归[显示输出](../../display/README.md)。
- 设备怎么装进驱动包、怎么装到开发板上归[安装选项](../config/install-options/README.md)。
- D3D 用户态驱动拒绝 dwm 时，dwm 会反复崩溃。此时运行 `resident-recover.ps1 -Mode umd-off`，该模式同时停用虚拟显示器设备。
