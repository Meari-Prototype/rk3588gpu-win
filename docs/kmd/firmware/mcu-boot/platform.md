# CSF 全局接口的平台规则

本文件写本模块的初始化做法与本板实测值。共享段布局、全局/CSG/CS 接口的位定义、门铃与 MCU 控制寄存器见 [CSF 固件格式与接口](../../../external/mali-g610/firmware-csf.md)。

- 文档号：`KMD-FW-BOOT`。

## 共享段与三级控制区

- 共享段的布局与各级控制区偏移见 [CSF 固件格式与接口 › 共享段与三级控制区](../../../external/mali-g610/firmware-csf.md#共享段与三级控制区)。
- 本模块把共享段的 MCU VA 换算成 CPU 指针：段起址加 `(va - 0x04000000)`，并检查整块落在段内。
- 本模块从控制区读 `version`、`input_va`、`output_va`、`group_num`、`group_stride` 与各 CSG 的 `stream_num`、`stream_stride`。

## GLB 位

- 请求位、事件位与 `ack_irq_mask` 的定义见 [CSF 固件格式与接口 › 全局接口](../../../external/mali-g610/firmware-csf.md#全局接口)。
- 本模块初始化时翻 `CFG_PROGRESS_TIMER`、`CFG_ALLOC_EN`、`CFG_POWEROFF_TIMER`，置 `COUNTER_EN` 与 `IDLE_EN`；PING 时翻 `GLB_PING`；停机时置 `GLB_HALT`。
- 收到 `GLB_IDLE` 事件就把它抄回 `req`。

## 定时器字段的换算

- 换算公式、上限与 GPU 计数器位见 [CSF 固件格式与接口 › 定时器字段](../../../external/mali-g610/firmware-csf.md#定时器字段)。
- 按本板 `CNTFRQ` 计算，`poweroff_timer` 10000 µs 得 `0xEB`，`idle_timer` 800 µs 得 `0x13`。
- `progress_timer` 按同节的固定值写。

## halt_status

停机后 output 区的 `halt_status` 取值见 [CSF 固件格式与接口 › MCU 控制与状态](../../../external/mali-g610/firmware-csf.md#MCU%20控制与状态)。

## MCU 控制与状态

- `MCU_CONTROL` 与 `MCU_STATUS` 的取值见 [CSF 固件格式与接口 › MCU 控制与状态](../../../external/mali-g610/firmware-csf.md#MCU%20控制与状态)。
- 本模块启动时写 AUTO（2），停机时写 DISABLE（0）。
- 启动完成的硬件信号见 [CSF 固件格式与接口 › MCU 控制与状态](../../../external/mali-g610/firmware-csf.md#MCU%20控制与状态)。

## 故障位

启动失败时的现场判读按下面的位定义。本 GPU 是 CSF 架构（`GPU_ID` 架构 10.8）。

- `MMU_INT_RAWSTAT` 的 bit0～15：bit n 表示 AS n 有页错误。bit16～31：bit n+16 表示 AS n 的命令（例如 `AS_COMMAND UPDATE`）已完成，不是错误 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:655-659]。
- kbase 的 `MMU_BUS_ERROR(n) = 1 << (n + 16)` 只用于非 CSF 的 GPU：清位与开屏蔽时只在 `!MALI_USE_CSF` 下加上这些位 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/mali_kbase_mmu_hw_direct.c:632-635、664-667]；CSF 的 MMU 中断处理只取低 16 位 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/mmu/backend/mali_kbase_mmu_csf.c:360-377]。
- CSF GPU 的总线错误由 GPU 中断的 `GPU_FAULT` 位报告：`GPU_FAULTSTATUS[7:0]` 为 `0x80`（`GPU_BUS_FAULT`），`[11]` 为 JASID 有效，`[15:12]` 为 JASID。JASID 无效或为 0 时属于 MCU，kbase 对这种情况复位整个 GPU [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/device/backend/mali_kbase_device_hw_csf.c:62-84；ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/hw_access/regmap/mali_kbase_regmap_csf_macros.h:350-391]。
- `AS_FAULTEXTRA(n)`（AS 寄存器组偏移 `0x38`，64 位，只读）在架构 10.8 上存在：kbase 的 v10.8 寄存器表登记了它 [参考: ext-src/rockchip-kernel-bifrost/drivers/gpu/arm/bifrost/hw_access/regmap/mali_kbase_regmap_csf.c:206-207]，panthor 定义同一偏移 [参考: ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu_regs.h:67]。
- 本板实测：固件启动失败现场的 `MMU_INT_RAWSTAT` 为 `0x00010000`，即 AS0 命令完成；`GPU_FAULTSTATUS` 与 AS0 的 `FAULTSTATUS`、`FAULTADDRESS` 都是 0，即没有页错误，也没有总线错误。

## 门铃寄存器

门铃是每路一个寄存器，第 n 个在 `0x80000 + n * 0x10000`，写 1 触发；n = 0 是全局门铃寄存器。本模块只用全局那一路，写前先做一次屏障。

## 本板实测值

接口版本、共享段布局、`CNTFRQ` 与 MCU 启动、CFG、PING 的耗时见 [板上实测值 › 固件与共享段](../../../external/mali-g610/board.md#固件与共享段)和[耗时](../../../external/mali-g610/board.md#耗时)。

启动后固件自己发出的第一个事件通常是 `GLB_IDLE`，驱动应答后 CFG 应答才到齐。
