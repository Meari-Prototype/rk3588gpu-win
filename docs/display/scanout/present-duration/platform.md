# 呈现时长与 48 Hz 刷新的硬件与系统事实

本文件写系统对呈现时长的规则、帧长与刷新率的关系，以及两台 HDMI 显示器上的判读。

VOP2 的寄存器与影子寄存器语义见[显示控制器 VOP2 与 HDMI](../../../external/vop2-hdmi/README.md)。

## 系统的规则

| 规则 | 原文或头文件 | 出处 |
|---|---|---|
| `Duration` 的含义 | "The length of time, in units of 100 nanoseconds, between when the current present operation flips to the screen and the next vertical blanking interrupt occurs." | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_setvidpnsourceaddress]` |
| 为 0 时 | "If zero, the refresh rate should be the default rate based on the current mode." | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_setvidpnsourceaddress]` |
| 两版的字段 | 第 1 版、`…WithMultiPlaneOverlay` 与 `…WithMultiPlaneOverlay3` 都带 `Duration`，只在第 1 版的注释里写了上面两句，另两版同义 | 同上；`[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_setvidpnsourceaddresswithmultiplaneoverlay3]` |
| 常量 | `DXGK_SETVIDPNSOURCEADDRESSWITHMULTIPLANEOVERLAY3_DURATION_MAX` = `0xFFFFFFFF` | `[SDK: shared/d3dkmddi.h:6478]` |
| 时长的变化时机 | `Duration` 只在前一笔翻页完成之后才变化 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/hardware-flip-queue.md:301]` |
| 48 Hz 的要求 | "When WDDM 1.3 and later drivers play 24 frames per second (fps) video content on 60-Hz monitors, they must implement 48-Hz adaptive refresh to conserve power." | `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/adaptive-refresh-for-playing-24-fps-content]` |
| 要实现的接口 | 两个 `CheckPresentDurationSupport` 与三版设扫描地址的 `Duration`，声明同在 `shared/d3dkmddi.h` |
| 用户态的两个回答 | `DesiredPresentDuration` 入，`ClosestSmallerDuration` 与 `ClosestLargerDuration` 出，D3D9 与 DXGI 两版字段相同 | `[SDK: um/dxgiddi.h:492-499]`、`[SDK: um/d3dumddi.h:2856-2861]` |

- 系统把两个最接近值都为 0 当作"不支持"，改为常规呈现。
- `DURATION_MAX` 只有定义，没有语义说明；本模块按 0 处理并在日志里写原因。

## 帧长与刷新率

- 一帧的时长 = `总行数 × htotal ÷ 像素时钟`；刷新率是它的倒数。
- 只改总行数时 htotal 与像素时钟不变，画面几何不变，刷新率随总行数变化。
- 总行数从名义值拉长到最长帧，刷新率从名义值降到链路的最低频率；本模块的固定帧长在两者之间取一项。
- 总行数是 13 位字段，上限 8191 `[参考: ext-src/rk3588-trm/text/part2-ch07-vop.txt:13310-13330]`。
- 名义时序由模式设置写下，最长帧按链路的最低频率计算，见[可变刷新率的硬件事实](../vrr/platform.md#VOP2%20的事实)。

## 两台 HDMI 显示器的判读

两台 HDMI 显示器都不支持可变刷新率（判读见[可变刷新率的硬件事实](../vrr/platform.md#两台%20HDMI%20显示器的判读)），因此：

| 显示器 | 分辨率与刷新率 | 请求 416667 时 |
|---|---|---|
| Pixio PX27U Wave | 3840×2160@60（首选时序） | 两个回答都是 0/0，原因 `target not capable`；24 帧每秒的片源按常规呈现，每帧重复显示 |
| Linkr 1080P60 | 1920×1080@60 | 同上 |

- 两个 HDMI 口的能力位为 0，本源接的每个目标都判不成立，源判定在第一步就返回 `target not capable`。
- 48 Hz 与别的固定帧长只在 DP 的 Adaptive-Sync 显示器上回答；该显示器的判据见 [testing.md](testing.md#第二组：DP%20口的可变刷新率与呈现时长（要预约）)。
- 显示器跟随与否不影响本模块的回答：回答的是链路能力允许的帧长，实际是否跟随由显示器的可变刷新率决定。

## 开发板实测值

| 项目 | 值 |
|---|---|
| 用户态收到的请求 | `VidPnSourceId` = 0；`DesiredPresentDuration` = 416667、417083、333333、200000（100 ns） |
| 用户态的回答 | 四次都是 0/0，D3D11 用户态驱动的行写 `unsupported (closest 0/0)` |
| 探针 | `d3d11probe -pdur -seconds 3` 末行 `RESULT pass=3 fail=0`；第一个回答为 0 时 `pdur_present SKIP` |
| DP 口 | Pixio 经 USB-C 接上时出图（4 × 540 000 kHz，1920×1080），EDID 384 字节、3 块，`disp.vrr: port 2 … the link is not variable refresh capable`；开发板没有声明 Adaptive-Sync 的 DP 显示器，见 [testing.md 的已知限制](testing.md#已知限制) |
