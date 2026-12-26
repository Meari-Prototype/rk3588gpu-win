---
id: DSP-MON-DDCCI
title: DDC/CI 与 I2C 接口
paths:
  - driver/ddi_misc.c
  - driver/qiname.h
  - driver/dispout_ddcci.c
  - driver/dispout_ddcci.h
  - driver/dispout_ddc.c
  - driver/rk3588gpu.vcxproj
  - test/hosttest_ddcci.c
  - test/run-disp.ps1
  - tools/board/ddcci.ps1
---
# DDC/CI 与 I2C 接口

系统经 I2C 接口的两个 DDI 在显示器的 DDC/CI 地址上收发 Monitor Control Command Set 命令。HDMI 控制器内部的 I2C 主控不支持 DDC/CI 所需的多字节读写，因此本模块把本口的 DDC 两根线临时切成 GPIO，以位操作收发，再切回 HDMI 功能，并把本口 I2CM 记为要重新初始化。外部规则、引脚与寄存器见 [platform.md](platform.md)，切换序列、错误码与设计选择见 [design.md](design.md)，接口合同、代码位置与返回码见 [reference.md](reference.md)，主机单测与上板步骤见 [testing.md](testing.md)。传输的实现、日志与主机单测见 design.md 的"实现"一节。

## 职责

- 负责：核对 I2C 接口的 `Size` 与 `Version` 并填写两个 DDI（仅提供第 1 版；第 2 版返回不支持，系统改为查询第 1 版）；核对目标号、地址参数与长度；持本口的 DDC 锁完成引脚切换、位操作收发、切回与清本口 I2CM 的"已初始化"标记；地址参数只受理 MCCS 的 `0x6E`、`0x6F` 与 `0x37`，总线上一律发七位地址 `0x37`，拒绝 HDCP 地址与其余地址并写原因；记录事务结果与耗时。
- 不负责：显示器配置接口的用户态调用与能力串解析，归 [板级脚本](../../../testing/helpers/board-scripts/README.md) 的 `ddcci.ps1`；EDID 读取、显示器 SCDC 读写与 HDCP 探测，归 [EDID 读取与解析](../edid/README.md)；DDC 锁、端口 0 的时钟守卫与 I2CM 软复位的硬件细节，归 `driver/dispout_ddc.c`；VidPn 目标与连接状态的判定，归[子设备与连接状态](../../topology/child-devices/README.md)。

## 组成

| 部分 | 职责 | 代码 |
|---|---|---|
| I2C 接口接入 | 按 GUID、大小与版本填写 `DXGK_I2C_INTERFACE`（第 1 版），把两个 DDI 转到本口的事务入口 | `driver/ddi_misc.c` 的 `RkgDxgkQueryInterface`、`driver/qiname.h` |
| 地址与长度核对 | 地址过滤、长度核对、位序列生成与应答判读，纯函数 | `driver/dispout_ddcci.h` |
| 引脚切换与位操作收发 | 复用号切换、开漏模拟、START/地址/数据/应答/STOP、时钟拉伸、切回与清"已初始化"标记 | `driver/dispout_ddcci.c` |
| I2CM 复位入口 | 切回 HDMI 功能后清 I2CM 状态 | `driver/dispout_mode_k.h` 的 `RkgDispDdcI2cmInvalidate`（内联） |
| 主机单测 | 地址、长度、位序列与应答判读的用例 | `test/hosttest_ddcci.c`、`test/run-disp.ps1` |
| 显示器配置接口查询 | 对每台显示器只读查询一次能力串与 VCP 0x10，不设 VCP | `tools/board/ddcci.ps1` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_misc.c` | `RkgDxgkQueryInterface` 对 `GUID_DEVINTERFACE_I2C` 的分支 |
| `driver/qiname.h` | 接口名表里 I2C 一项的状态，第 2 版 GUID 的名字与不提供的原因 |
| `driver/dispout_ddcci.c` | 引脚切换、位操作收发、超时、错误码与日志 |
| `driver/dispout_ddcci.h` | 纯函数与常量：地址过滤、长度上限、位序列与应答判读 |
| `driver/dispout_mode_k.h` | `RkgDispDdcI2cmInvalidate`（内联，只经 `driver/dispout.h` 包含）：切回 HDMI 功能后把本口 I2CM 记为要重新初始化，不访问寄存器 |
| `driver/rk3588gpu.vcxproj` | 登记新文件 |
| `test/hosttest_ddcci.c`、`test/run-disp.ps1` | 主机单测与运行入口 |
| `tools/board/ddcci.ps1` | 板级只读查询脚本 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[HDMI 输出通路](../../hdmi/README.md)（`DSP-HDMI`）
被依赖：[HDMI 音频](../../audio/README.md)（`DSP-AUD`）、[受保护内容](../../protected/README.md)（`DSP-PROT`）、[DP 输出](../../../usbc-dp/output/README.md)（`DPA-OUT`）、[虚拟显示器驱动](../../../virtual-display/driver/README.md)（`VDP-DRV`）
<!-- docs-tree:deps:end -->

## 使用方式

- 系统经 `GUID_DEVINTERFACE_I2C`（{2564AA4F-DDDB-4495-B497-6AD4A84163D7}）取第 1 版、经 `GUID_DEVINTERFACE_I2C_VERSION_2`（{15CCA904-0671-4876-9413-E302D87D887A}）取第 2 版。`RkgDxgkQueryInterface` 仅提供第 1 版：核对 `Version`（1）与 `Size`（不小于结构的大小），不合格时返回 `STATUS_NOT_SUPPORTED` 或 `STATUS_BUFFER_TOO_SMALL`；版本或大小不符时另写一行 W 日志，写出 GUID、请求的 `Version`/`Size`、驱动支持的版本/大小与返回码。合格时填 `Size`、`Version`、`Context`（适配器）、两个空操作的引用/解除引用，以及两个收发 DDI。
- 第 2 版一律返回 `STATUS_NOT_SUPPORTED`，系统随后取第 1 版。返回成功而合并收发 DDI 为空时，系统会使整个设备添加失败，因此不能这样返回，见 [platform.md](platform.md#系统取哪一版接口)。
- 两个 DDI 的 `VidPnTargetId` 就是本驱动的端口号：0 = 第一个口、1 = 第二个口；越界值由传输层按错误码表拒绝，不切引脚。适配器或显示上下文为空时回 `STATUS_GRAPHICS_I2C_NOT_SUPPORTED`，并写一行 E 日志，写出适配器指针、显示上下文、目标号、地址、方向与长度。
- 两个 DDI 在 `PASSIVE_LEVEL` 调用；一次事务从取 DDC 锁到放锁独占本口，与 EDID 读取、SCDC 读写、HDCP 探测串行。
- 地址参数不是 `0x6E`、`0x6F` 或 `0x37` 时返回 `STATUS_NOT_SUPPORTED` 并写出端口、地址参数原值、方向与长度；系统在写 DDI 上送的是 `0x6E`；同一对（端口，结果）只写第一行，之后仅计数。
- 第一个口的开关 `FirstPortModeset` 为 0 时不切换引脚，返回 `STATUS_GRAPHICS_I2C_NOT_SUPPORTED`。
- 事务无论成功或失败，都先把引脚切回复用号 5、调 `RkgDispDdcI2cmInvalidate` 把本口 I2CM 记为要重新初始化、再放锁；引脚停在 GPIO 功能时系统读 EDID 会失败。
- 每次事务写一行 `disp.ddcci:` 日志：成功写端口、地址、方向、长度、耗时与复用原值/切回值；失败另写第几个字节、状态码与结果名，同一（端口，结果）只写第一次。
- 板级脚本对每台显示器只读查询一次，不设任何 VCP 值，不建窗口，没有可见画面。用法与输出见 [板级脚本的 ddcci.ps1 一节](../../../testing/helpers/board-scripts/README.md)。

## 本目录的文件

- [README.md](README.md)：本模块。
- [platform.md](platform.md)：I2C 接口与地址、DDI 合同、引脚、IOMUX 与 GPIO 寄存器、开发板要取的读数。
- [design.md](design.md)：可行性结论、切换序列、位操作收发、互斥、错误码与设计选择。
- [reference.md](reference.md)：I2C 接口的 GUID、结构与版本、两个 DDI 的入参、目标号映射、返回码与日志。
- [testing.md](testing.md)：主机单测的用例与判据、公共自测、开发板判据第 8 步的步骤。
