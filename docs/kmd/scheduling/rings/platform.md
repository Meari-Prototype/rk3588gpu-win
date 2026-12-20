# 命令环与门铃的平台规则

本文件记本模块用到的 Mali-G610 队列环、指令编码、同步对象与门铃规则，以及本模块在提交侧怎么配合 dxgkrnl 与 VidSch。Mali-G610 的硬件事实见 [CSF 固件格式与接口](../../../external/mali-g610/firmware-csf.md)，本文件只留本模块的用法与开发板实测值。

## Mali-G610：队列环与接口页

- 环大小、接口页布局、`insert`/`extract` 的单调字节偏移与固件的读写分工见 [CSF 固件格式与接口 › CS 接口与队列环](../../../external/mali-g610/firmware-csf.md#CS%20接口与队列环)。
- 环本身在 GPU 可访问的内存里；接口页必须在 MCU 能访问的地址空间（AS0）里。
- 固件读到环的哪里由 `output.extract` 表示；作业是否完成看同步对象的 seqno。

## Mali-G610：CS 指令编码

- 指令是 64 位字，操作码在 63:56 位；操作码表与取指规则见 [CSF 固件格式与接口 › CS 接口与队列环](../../../external/mali-g610/firmware-csf.md#CS%20接口与队列环)。
- 地址寄存器对必须落在非保留寄存器区，`addr_reg = cs_reg_count − unpreserved_cs_reg_count`，`val_reg = addr_reg + 2`。
- `WAIT` 的掩码是 scoreboard 数的低位全 1，本板为 `0xFF`；CS0 的 `features` 与工作寄存器、scoreboard、非保留寄存器数见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)。开发板实测。
- 环里的指令按缓存行取指，因此每个作业补齐到 16 条（128 B）。

## Mali-G610：同步对象

- 同步对象的 16 B 布局与作业末尾的 `SYNC_ADD64` 见 [CSF 固件格式与接口 › 同步对象](../../../external/mali-g610/firmware-csf.md#同步对象)。
- 同一组的同步对象在一条 BO 里，按队列号乘 16 取地址。
- 驱动只读 `seqno`；组终止时驱动把 `status` 写成 `~0`、`seqno` 写成最后分配的序号。
- 开发板实测：同一组的队列 0、1、2 的同步地址是 `202000`、`202010`、`202020`。

## Mali-G610：门铃

- 门铃寄存器地址与全局门铃寄存器 0 见 [CSF 固件格式与接口 › 门铃](../../../external/mali-g610/firmware-csf.md#门铃寄存器)。
- 队列门铃号是槽号加 1，范围 1～8。
- 写门铃寄存器前先做一次屏障；原因见 [CSF 固件格式与接口 › 门铃](../../../external/mali-g610/firmware-csf.md#门铃寄存器)。
- 固件不会因为 CPU 改了内存就重评挂起的 `SYNC_WAIT`。驱动在队列停滞时写一次全局门铃寄存器 0，让固件重扫。
- 开发板实测：CSG 0 的提交日志里门铃号是 1，CSG 1 是 2。

## 本板取值

CSG 与 CS 的槽数见 [板上实测值 › GPU 与 CS 能力](../../../external/mali-g610/board.md#GPU%20与%20CS%20能力)。

| 项 | 值 | 依据 |
|---|---|---|
| 每队列同步对象间隔 | 16 B | `JS_SYNCOBJ_STRIDE`，开发板实测 |
| 每个作业的环空间 | 128 B | `JS_JOB_BYTES`，开发板实测 |

开发板日志里同一个队列的 `ring` 区间按 0x80 递增（例如 `bf80`、`c000`、`c080`），与每作业 128 B 一致。

## dxgkrnl 与 VidSch

- 提交入口、私有数据的切分、提交顺序与 fence 的系统规则见[调度与提交的系统规则](../../../external/dxgkrnl/scheduling.md#提交入口)。本节只写本模块怎么用。
- `DxgkDdiSubmitCommandVirtual` 是唯一入口，在 PASSIVE 调用；本驱动在这条路径上拿 `SchedLock` `[SDK: d3dkmddi.h:5236-5245]`。物理模式的 `SubmitCommand` 挂桩返回 `STATUS_NOT_SUPPORTED`（`RkgDxgkSubmitCommandStub`）。
- 本驱动按 `RKG_USRCTX_PRIVATE_DATA_SIZE`（336 B）分配私有数据缓冲，D3D 用户态驱动的 `RKG_SUB_PRIV` 头在开头。
- 提交的 DMA 缓冲是进程 GPU VA 上的 CS 指令流，驱动不复制它，只把地址与长度写进环。
- 一次提交可以带最多 8 个队列项，每项有自己的指令流与 `latest_flush`。
- DDI 里只入队并唤醒调度线程，不等 GPU 事件。
- VidSch 已经把跨上下文的顺序与 GPU 等待处理完。本驱动不再重排；带 `Flags.Resubmission` 的重提交按原序认领，不重写环。重提交的私有数据与原包相同 `[推断]`（驱动按私有数据的内容散列认领）。
- 一个 fence 可以覆盖一次提交里的多个队列项。
- 带 Present 类标志、没有 DMA 的包仍会到达 `SubmitCommandVirtual`，驱动按空包按序完成。

## 未确认

- 复位后沿用旧组时，固件是否把 `output.extract` 清零。本驱动不复用复位前的组，因此不受影响 `[推断]`。
- 用户态驱动给各队列选的环大小没有逐个核对 `[推断]`。
- 环满到 0 B 时固件的具体行为。驱动只在剩余不少于 128 B 时写一个作业，不足时停在队头；写完一个作业后剩余可能正好为 0（4 KiB 环 32 个作业）。0 B 时驱动停推，固件继续取环内作业并前移 extract，之后驱动再写 `[推断]`。
