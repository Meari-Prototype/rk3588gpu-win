# 完成上报与栅栏的平台规则

本文件写本模块用到的外部事实：Mali-G610 固件怎样写完成值，dxgkrnl 与 VidSch 怎样看待完成上报和 monitored fence。本项目自己的设计见 [design.md](design.md)。

## Mali-G610 与 CSF

- 完成判定只读组内存里每队列的 64 位 seqno，不依赖中断位。中断位只当提示，事件处理自己读接口区，没连中断时轮询也能推进。
- 同步对象的 16 B 布局、按队列号乘 16 取地址，以及作业末尾的 `SYNC_ADD64`、`ERROR_BARRIER`，见 [CSF 固件格式与接口 › 同步对象](../../../external/mali-g610/firmware-csf.md#同步对象)与同文件的 [CS 接口与队列环](../../../external/mali-g610/firmware-csf.md#CS%20接口与队列环)。

## dxgkrnl 与 VidSch

- 提交号由系统分配、完成上报的字段与路径、monitored fence 的推进方式、TDR 后的补报要求，见[调度、提交与完成](../../../external/dxgkrnl/scheduling.md#完成上报)。本节只写本模块的退役表怎么配合。
- 本模块在 `RetireLock` 下从表头取连续完成的项，只报其中最大的 fence；重复或倒退的值被拦下，不再上报。开发板实测：首次原生提交链里，monitored fence 在提交后 32 ms 推进到 1。
- TDR 重启末尾，若最后提交大于最后完成，本模块补报一次 `DMA_COMPLETED` 并清退役表。完整流程见 [TDR 的外部规则与板上时序](../../recovery/tdr/platform.md)。
- 分页包带 `Flags.Resubmission` 重放时，本模块的处理见 [design.md](design.md)。
- `DMA_PREEMPTED` 的数据与时机见[抢占的外部行为](../preemption/platform.md)。
