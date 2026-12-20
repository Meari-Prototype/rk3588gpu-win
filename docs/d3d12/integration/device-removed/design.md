# 设备移除与恢复的设计

本文件写驱动怎样知道设备已移除、在哪些入口置位、移除之后提交与队列怎样处理，以及几处取舍。外部规则见 [platform.md](platform.md)，接口、码与日志行见 [reference.md](reference.md)，测试见 [testing.md](testing.md)。

## 概述

GPU 停止响应之后系统走超时检测与恢复，整卡复位时清除全部显存分配并失效复位前打开的上下文。复位之后 D3D12 运行时把设备标成已移除：应用的栅栏读到 `UINT64_MAX`，`GetDeviceRemovedReason` 交出移除原因（外部规则见 [platform.md](platform.md) 的"应用经 API 看到什么"一节）。

用户态驱动在移除之后要做三件事：

- 知道设备已不可用：在能读到移除码的入口置一个只置不清的标志，此后各入口按这条标志判断。
- 在允许报告的入口报告一次：提交入口属于允许 `D3DDDIERR_DEVICEREMOVED` 与 `E_OUTOFMEMORY` 的一类，同一码只报告一次。
- 不再动作、完成收尾：之后的提交整批丢弃并计数；拆队列不再等最后一次提交；拆设备写一行汇总。

状态记在设备对象上（`struct d3d12_device` 的末尾）：三个认领/状态标志（`removed`、`removed_reported`、`removed_drop_logged`）与两个计数（`removed_dropped`、`removed_suppressed`）：标志只置不清；`removed_where` 与 `removed_hr` 记第一次置位的地方与返回码，只由置位成功的线程写。设备对象就地构造在运行时给的私有内存里，建立时由 `pfnCreateDevice` 清零，因此落在同一块私有内存上的下一台设备从 0 开始。

## 置位的来源

只有下面四处置位，其余入口不改这个标志：

1. 提交入口报出 `D3DDDIERR_DEVICEREMOVED` 的每一处（`d3d12_queue.c` 的 `d3d12_queue_execute_command_lists`）：
   - 列表数组为空而条数非 0；
   - 逐张校验命令列表不合格；
   - 构建里没有队列后端；
   - 后端提交失败，且折算后的码不是 `E_OUTOFMEMORY`。

   这四处的返回值都是驱动要经 `pfnSetErrorCb` 报告的 `D3DDDIERR_DEVICEREMOVED`。报告之后运行时按设备移除处理，驱动一侧的状态因此同时置位，两边的判断一致。
2. 七个显存类回调返回五个移除码之一：
   - 六个核心层回调：`pfnAllocateCb`、`pfnDeallocateCb`（`d3d12_heap.c`）、`pfnMakeResidentCb`、`pfnEvictCb`、`pfnOfferAllocationsCb`、`pfnReclaimAllocations2Cb`（`d3d12_residency.c`）；
   - 设备回调表里同步收回的 `pfnReclaimAllocationsCb`：没有运行时分页队列时经它同步收回，与 `pfnReclaimAllocations2Cb` 共用一个失败分支（`d3d12_residency_reclaim_impl`）。

   这些回调的原型都带 `_Check_return_`，返回值必须检查。返回码属五个移除码时置位，返回值与原因行照调用方原有的处理，不改。
3. 后端 `device_lost` 查询为真。提交入口在判"已移除"时调一次 `d3d12_device_is_removed`：标志为 0 时读 kmod 设备上的移除标志，为真就按 `backend device_lost` 与 `DXGI_ERROR_DEVICE_REMOVED` 置位。拆队列之前也读一次，把结果交给后端作 `skip_wait`。
4. 后端 `queue_destroy` 交回 `DXGI_ERROR_DEVICE_REMOVED` 或 `DXGI_ERROR_WAIT_TIMEOUT`（`d3d12_queue_destroy`）。拆队列属没有错误的一类，这里不调 `pfnSetErrorCb`，只置位。

不置位的两处：

- 别的模块经 `pfnSetErrorCb` 报告的其它码（`d3d12_shader.c`、`d3d12_state_objects.c`、`d3d12_element_layout.c`）。运行时可能据此判为驱动的关键错误并移除设备，但驱动一侧读不到运行时是否已经移除；这几处不改。当这些入口报告了不允许的码时，运行时的处置见 [platform.md](platform.md) 的"驱动可以报告的码与次数"。
- 着色器缓存的两个回调（`pfnShaderCacheGetValueCb`、`pfnShaderCacheStoreValueCb`）。它们是运行时一侧的缓存存取，与 GPU 是否可用无关；失败按未命中或"没有存进去"处理，不影响正确性。

## 提交入口的判定次序

`pfnExecuteCommandLists` 按下面的次序判定，一处成立即返回：

1. `hQueue` 为空或魔数不符：写原因行，不提交。与置位无关。
2. `Count` 为 0：直接返回，不提交、不推进完成时间线。
3. `d3d12_device_is_removed(dev)` 为真：整批丢弃，不再校验列表。丢弃的批数加一；每台设备第一次丢弃时写一行；再按"只报一次"的规则报告一次。这一支不再读列表数组与列表内容，因为此时列表所属的对象可能正在被销毁。
4. 列表数组为空：写原因行，置位，报告一次。
5. 逐张校验命令列表：任一张不合格时整批不交，写原因行（第几张、字段与取值），置位，报告一次。
6. 主机内存不够拼命令缓冲数组或认领名单：报告 `E_OUTOFMEMORY`，不置位、不认领。内存不足与设备无关，运行时不因它移除设备。
7. 没有队列后端：写原因行，置位，报告一次。
8. 后端提交：成功即止；失败时按 `d3d12_removed_submit_report` 取要报告的码与是否置位。要置位时先置位再认领，两个线程同时失败时只有一个置位成功，也只有一个认领成功。

所有回报都在队列锁外：`pfnSetErrorCb` 是运行时的回调，持有队列锁时回调可能重入。

## 只报一次与原子认领

"已移除"只有一个标志，`d3d12_device_mark_removed` 用 `InterlockedCompareExchange` 认领：第一次置位的线程写下 `removed_where`、`removed_hr` 并写一行置位行，返回真；之后的调用返回假，不写行、不改这两项。

报告同样只做一次：`d3d12_device_claim_removed_report` 在 `removed_reported` 上认领，第一次返回真，之后返回假并把 `removed_suppressed` 加一。

- 当两个线程同时失败时，会有一个线程置位成功、另一个失败；报告也只成功一次。因此置位行与报告都只出现一次，计数记下被压下的次数。
- 运行时允许驱动在设备已移除时不报告移除码："The driver is not required to return DEVICEREMOVED if the device has been removed. However, the runtime allows the driver to return DEVICEREMOVED"（`ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:41`）。因此报告一次既让运行时知道状态，又不把日志填满。
- 置位之后运行时的调用可能继续到来（同一份说明推断运行时仍会调入口，见 [platform.md](platform.md) 的"设备移除之后仍会来的调用"）。只报告一次、其余只计数，符合一次调用可以报告多次而同一原因只写第一次的规则。

## 丢弃与计数

提交入口在设备已移除时不把这一批交给后端。原因是队列上的提交不会再完成：设备移除之后寄存器与上下文都已失效，等待栅栏只会等到饱和值或一直等待。因此这一批整批丢弃并计数，与"提交失败"分开记账。

- `removed_dropped` 记丢弃的批数，由 `d3d12_device_note_removed_drop` 原子加一。
- 每台设备第一次丢弃写一行，由 `removed_drop_logged` 认领。之后只计数，避免日志被重复行占满。
- 丢弃不校验命令列表：列表可能在应用或运行时的销毁路径上，读它的内容没有意义。

## 等待与 `skip_wait`

PanVK 一侧有两处 CPU 等待：拆队列时等最后一个提交点，复用查询池初始化的命令缓冲时等它上一次的提交点。两处都先读 kmod 设备的移除标志（`pan_wddm_kmod_dev_is_removed`，只读标志，不进内核、不发 Escape）：

- 已移除时不等。拆队列返回 `VK_ERROR_DEVICE_LOST`，查询池初始化返回同一个码，整批不交，等待之后仍然拆。
- 没有移除时按原上限等：10 秒（`PANVK_D3D12_QUEUE_DESTROY_TIMEOUT_NS`）。超时返回 `VK_TIMEOUT`。

前端拆队列时先读一次设备状态，把结果作为 `skip_wait` 传给后端（`queue_destroy(dev, queue, skip_wait)`）：

- 已移除（`skip_wait` 为真）：PanVK 一侧不等，返回 `VK_SUCCESS`，拆队列正常完成。
- 未移除：PanVK 一侧等最后一个点，结果原样交回。返回 `DXGI_ERROR_DEVICE_REMOVED` 或 `DXGI_ERROR_WAIT_TIMEOUT` 时前端置位，并且不调 `pfnSetErrorCb`。

10 秒的上限大于内核的作业超时与系统 `TdrDelay`。正常的作业在这之前要么完成、要么被系统复位收掉；超时只在"一直被抢占、系统不判超时"时出现，那时队列实际已不再完成，因此把它按移除处理。

## 拆设备汇总

`pfnDestroyDevice` 在关闭行之前写一行汇总，只在标志置位过时写：第一次置位的地方、返回码、丢弃的批数与没再报出的次数。位置在释放保留地址之后、关闭行之前：此时设备对象与日志仍然有效，读者按这一行判断这台设备在移除之后还剩多少未处理的动作。

## 设备移除之后的对象创建、缓存与管线库

移除之后建对象的入口仍然走现有规则，不额外失败：没有资料要求驱动拒绝建对象，运行时在建对象失败时会移除设备（见 [platform.md](platform.md) 的"设备移除之后仍会来的调用"）。销毁类入口正常完成，不调 `pfnSetErrorCb`。

着色器缓存与管线库不参与置位。建管线状态时仍然查缓存、存缓存、从管线库换用；缓存回调的失败按未命中处理，与设备是否移除无关。本驱动没有给这两处加移除判断，也没有加单测。

## 与 D3D11 前端的对照

D3D11 前端的检测链、粘滞位与补查栅栏写在[设备丢失的设计](../../../d3d-umd/gallium/device-lost/design.md)。逐项对照表在 [platform.md](platform.md) 的"与 D3D11 前端的对照"一节，这里只写三处不能照搬的：

- 不在每个允许提交的入口报告。D3D12 的多数入口返回 `VOID` 且各有允许的错误类别，随地报告会被运行时判为关键错误。
- 不用超时 0 补查栅栏。D3D12 的栅栏由运行时建与推进，驱动没有可查的栅栏对象。
- 读完不清零。移除是终态，标志只置不清；清掉会把"丢弃与只报一次"的判定翻回去。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 移除码取五个，不收 `DXGI_ERROR_WAIT_TIMEOUT` | 四个 DXGI 码的说明都写 GPU 或驱动无法继续（例如 `DXGI_ERROR_DEVICE_HUNG`："The GPU will not respond to more commands"）；`D3DDDIERR_DEVICEREMOVED` 本身就是移除。`DXGI_ERROR_WAIT_TIMEOUT` 只说明一次等待在时限内没有完成，命令流仍可能前进 | 把 `DXGI_ERROR_WAIT_TIMEOUT` 也算移除；只收 `D3DDDIERR_DEVICEREMOVED` | `[SDK: shared/winerror.h:59387、59396、59406、59444、59499]`、`[SDK: um/d3dumddi.h:4716、4723]`；判定见 `d3d12_removed_rules.h` |
| 每台设备只经 `pfnSetErrorCb` 报告一次移除码 | 说明页明许移除之后不报告，报告一次让运行时知道状态即可；重复报告不改变结果，只会把日志填满。因此用设备上的标志认领一次 | 每次提交都报告；一次也不报告 | "The driver is not required to return DEVICEREMOVED if the device has been removed"（`ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:41`）；`d3d12_device_claim_removed_report` |
| 移除之后整批丢弃，不再交给后端 | 设备移除之后队列不再完成，交给后端只会换来又一次失败与等待；丢弃并计数让汇总行报出丢弃了多少批 | 继续交后端，让后端失败；丢弃但不计数 | `d3d12_queue_execute_command_lists` 的丢弃分支；[platform.md](platform.md) 的"CPU 等待的结果" |
| 置位来源是七个回调，着色器缓存的两个回调不算 | 六个核心层回调与同步收回的 `pfnReclaimAllocationsCb` 都直接改显存状态，返回值带 `_Check_return_`，回移除码说明设备已不可用；缓存回调只存取运行时的缓存，与 GPU 是否可用无关，失败已按未命中处理 | 七个回调再加着色器缓存的两个回调都置位；只收六个核心层回调 | `[SDK: um/d3dumddi.h:4303-4306、4356-4359、4371-4374、4421-4425]`；`d3d12_device_note_callback_hr` 的调用点 |
| 每台设备一次的行用设备上的标志判定，不用按键的 `D3D12_LOG_ONCE` | 设备对象在运行时给的私有内存里，移除之后新建的设备可能落在同一地址；按地址做键会把新设备的行吞掉。设备上的标志随对象清零，每台设备各记各的 | 用 `D3D12_LOG_ONCE` 按键（按地址或入口名）去重 | `d3d12_device_mark_removed`、`d3d12_device_claim_removed_drop_log`；[platform.md](platform.md) 的"设备移除之后仍会来的调用" |
| 后端 `queue_destroy` 带 `skip_wait`，并交回等待那一步的结果 | 前端是唯一持有"已移除"状态的一方，PanVK 一侧没有本前端的设备对象可写；把结果交回前端，置位只写在一处。10 秒上限不改，它大于内核的作业超时与系统 `TdrDelay` | 签名不变，PanVK 一侧只按 kmod 标志早退、超时不置位 | `d3d12_queue_destroy`、`d3d12_panvk_queue_destroy`；[命令队列的设计](../../queues/command-queues/design.md)的"后端表的队列五项" |
| `d12_hr_to_nt` 补认四个 DXGI 移除码并折成 `STATUS_DEVICE_REMOVED`，仍各写一次原始码 | kmod 的移除标记不置位时，D3D12 模式下 CPU 等待与释放类调用都不走移除路径。把四个码折成 `STATUS_DEVICE_REMOVED` 之后，`PAN_WDDM_CALL` 才把标记置上，两套处理随之生效 | 折算表不动，只靠前端自己的移除标志 | `[参考: ext-src/windows-driver-docs/windows-driver-docs-pr/display/handling-errors.md:41]` 的 `AllowDeviceRemoved` 与 `[SDK: shared/winerror.h:59387、59396、59406、59444]`；开发板上出现过 `0x887A0005` 一类原始码（`pan_wddm_xport_d3d12_test.c` 第 6 组） |
| 汇总行只在标志置位过时写 | 没有移除的设备没有丢弃的批与压下的报告，写一行全 0 只会让日志多一行；只在移除过时写，读者按这一行找第一次置位的地方 | 每台设备都写 | `d3d12_device_destroy` |
