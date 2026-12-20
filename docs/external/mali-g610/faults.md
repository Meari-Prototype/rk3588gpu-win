# 异常与故障码

本文件记 Mali-G610 的 MMU 故障状态字、异常码、CS 的事件与阻塞原因，以及固件的进展计时器事件。页错误上报给系统的字段见 `docs/external/dxgkrnl/` 与 `docs/kmd/recovery/page-faults/`。

- 文档号：`EXT-MALI-FLT`。

## MMU 故障状态

- 寄存器：`AS_FAULTSTATUS(n)` 32 位、`AS_FAULTADDRESS(n)` 64 位、`AS_FAULTEXTRA(n)` 64 位。
- 故障位在 MMU 中断的低 16 位：bit n 表示 AS n 出错；bit16～31 是命令完成。
- MMU 中断是电平触发；对应位写 `INT_CLEAR` 之前一直有效。

`AS_FAULTSTATUS` 的位：

| 位 | 含义 |
|---|---|
| `[7:0]` | 异常码 |
| `[9:8]` | 访问类型 |
| 10 | 0 = slave fault，1 = decoder fault |
| `[31:16]` | 来源 ID |

访问类型 `[参考: linux/panthor/panthor_mmu_regs.h:41-45]`：

| 值 | 含义 |
|---|---|
| 0 | atomic |
| 1 | execute |
| 2 | read |
| 3 | write |

异常码 `[参考: linux/panthor/panthor_device.h:457-468]`：

| 码 | 含义 |
|---|---|
| `0xC0`～`0xC3` | translation fault，尾数 = 硬件查表失败的表级 0～3 |
| `0xC4` | translation fault 4 |
| `0xC8`～`0xCB` | permission fault，尾数 = 硬件查表失败的表级 0～3 |
| `0xD9`～`0xDB` | access flag fault，尾数 1～3 |

- 硬件查表级 0 是根级，级数随查表失败的位置增加 `[参考: linux/panthor/panthor_device.h:457-461]`。
- AS0 是 MCU 的地址空间。

## CS 的事件

- CS 的事件位：`TILER_OOM`（`0x04000000`）、`PROTM_PENDING`（`0x08000000`）、`FATAL`（`0x40000000`）、`FAULT`（`0x80000000`）。
- `CS_FATAL` 的 `Fatal` 字段低 8 位是异常类型；`0x40` = 配置错误，`0x41` = 命令流不可恢复。
- `CS_FAULT` 的 `Fault` 字段同样按低 8 位分类型，`FaultInfo` 记录附加信息。
- 事件位的掩码是 `0xCC000000`。

## CS 的阻塞原因

- `CS_OUTPUT.StatusBlockedReason` 的低 4 位是阻塞原因：

| 值 | 含义 |
|---|---|
| 0 | 未阻塞 |
| 1 | 等 scoreboard |
| 2 | 等进展 |
| 3 | 等同步 |
| 4 | 延迟 |
| 5 | 等资源 |
| 6 | 等清缓存 |

- `StatusScoreboards` 是当前挂起的 scoreboard 位图。

## 进展计时器

- `progress_timer` 的值是 `0x271000`，来源是 `5 × 500 × 1024 × 1024` 个周期右移 10 位。
- 到期时固件向 CSG 发 `PROGRESS_TIMER_EVENT`（`0x80000000`）。
- 计时器对应的实际时长由固件实现决定，未在板上确认 `[推断]`；按 500 MHz 计约 5.2 s。

## GPU 故障

- GPU 路中断 bit0（`GPU_IRQ_FAULT`）与 bit1（`GPU_IRQ_PROTM_FAULT`）报告 GPU 与保护模式的故障。
- 现场在 `GPU_FAULT_STATUS`（`0x03C`）与 `GPU_FAULT_ADDR`（`0x040`，64 位）。

## 术语

| 术语 | 定义 |
|---|---|
| translation fault | 页表里找不到该 VA 的有效映射 |
| permission fault | 映射存在，但访问类型不被允许 |
| access flag fault | 页表项的访问标志没有置位 |
| scoreboard | CS 指令用来等待异步操作完成的计数器 |
