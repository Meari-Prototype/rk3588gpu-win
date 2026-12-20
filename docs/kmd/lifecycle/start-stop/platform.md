# 系统在启动、停止与移除时的行为

- 文档号：`KMD-LC-START`。

本文件写本模块依赖的系统事实：dxgkrnl 与 PnP 在适配器启动失败、停止、移除时的动作。各 DDI 的 IRQL 与调用时机见[适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md)，这里不重复。

## 启动失败之后

系统在 `StartDevice` 返回非成功之后的动作，见[启动失败之后](../../../external/dxgkrnl/adapter-startup.md#启动失败之后)；各 DDI 的 IRQL 见[启动与电源回调的 IRQL](../../../external/dxgkrnl/adapter-startup.md#启动与电源回调的%20IRQL)。本模块在开发板上核对过下面几点，并据此定撤销的做法。

- 日志里 `ddi: StartDevice -> 0x…` 之后没有 `stop device:` 行，紧接着就是 `remove device:`。开发板实测。
- 十个注入点的设备都停在问题码 43、`pnp_problem_status` 为 0，十轮注入都运行完、没有蓝屏。开发板实测。
- 因此撤销必须在 `StartDevice` 内做完：后面的 `RemoveDevice` 只做最后的处理。
- 问题码 43 是开发板实测值。头文件与微软文档里没有查到"启动失败对应哪个问题码"的明文，[推断] 该码由 PnP 按驱动返回失败生成。
- 删掉 `StartFailAt` 之后 `pnputil /restart-device` 能让同一设备重新启动成功。开发板实测，恢复手段记的是 restart。

## 停止与移除

| 事实 | 依据 |
|---|---|
| 移除期间系统不再并发调用其它 DDI（系统约定，未在反汇编中核对），那里遍历设备簿记不加锁 | 代码注释 |
| `ResetDevice` 的调用时机与 IRQL 见[启动与电源回调的 IRQL](../../../external/dxgkrnl/adapter-startup.md#启动与电源回调的%20IRQL)。这个时机不能等锁，本驱动只记计数、不访问硬件 | [SDK: km/dispmprt.h:2341-2346] |
| `StartDevice` 返回成功后系统才建进程、设备与上下文；此前只有 `WDDMDEVICECAPS` 一类不依赖硬件的查询 | [适配器启动与显示能力查询](../../../external/dxgkrnl/adapter-startup.md) |
| 关机类 `ActionType` 之后系统可能不再发 `StopDevice`，关机路径自己做一遍拆除并落盘 | 代码注释 |
