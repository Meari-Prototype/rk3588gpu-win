# DDC/CI 的接口与代码参考

本文件写系统取 I2C 接口时的 GUID、结构与版本，`RkgDxgkQueryInterface` 的核对与填写，两个收发 DDI 的入参、目标号映射、返回码与日志。切换序列与位操作时序见 [design.md](design.md)，外部规则与寄存器见 [platform.md](platform.md)，测试见 [testing.md](testing.md)。

## I2C 接口

| 项 | 第 1 版 | 第 2 版 |
|---|---|---|
| GUID | `GUID_DEVINTERFACE_I2C` {2564AA4F-DDDB-4495-B497-6AD4A84163D7} | `GUID_DEVINTERFACE_I2C_VERSION_2` {15CCA904-0671-4876-9413-E302D87D887A} |
| 结构 | `DXGK_I2C_INTERFACE` | `DXGK_I2C_INTERFACE_2` |
| `Version` | `DXGK_I2C_INTERFACE_VERSION_1` = 1 | `DXGK_I2C_INTERFACE_VERSION_2` = 2 |
| 64 位下的 `Size` | 48 字节 | 56 字节 |
| 函数 | `DxgkDdiI2CTransmitDataToDisplay`、`DxgkDdiI2CReceiveDataFromDisplay` | 同左，另加 `DxgkDdiI2CTransmitAndReceiveDataFromDisplay` |

- 两个 GUID 与两个结构在 `dispmprt.h` 里无条件定义 [SDK: km/dispmprt.h:362-368、:460-535]。
- 结构前五项相同：`USHORT Size`、`USHORT Version`、`PVOID Context`、`PINTERFACE_REFERENCE InterfaceReference`、`PINTERFACE_DEREFERENCE InterfaceDereference`；之后是函数指针。
- 第 2 版的合并收发 DDI 把一次写与一次读合并为一笔事务。系统要求第 2 版的三个 DDI 都不为空，本驱动未实现合并收发，因此仅提供第 1 版；第 2 版查询返回 `STATUS_NOT_SUPPORTED`，系统改为查询第 1 版。

## `RkgDxgkQueryInterface` 的核对与填写

`driver/ddi_misc.c` 的 `RkgDxgkQueryInterface` 在 3.2 特性接口一段之后处理第 1 版 I2C GUID。第 2 版 GUID 没有分支，按未提供的接口返回 `STATUS_NOT_SUPPORTED`。

1. 核对第 1 版 GUID 的请求：`Version` = 1、`Size` 不小于 48。
2. `Version` 不符回 `STATUS_NOT_SUPPORTED`；`Interface` 为空或 `Size` 不够回 `STATUS_BUFFER_TOO_SMALL`。这两种情况一个字节都不写。
3. 合格时把结构清零，填 `Size`（结构自身大小）、`Version`、`Context`（`MiniportDeviceContext`，即适配器）、`InterfaceReference` 与 `InterfaceDereference`（都是空操作，接口是驱动里的静态函数表），以及两个收发 DDI。
4. 返回 `STATUS_SUCCESS`。`RkgLogQueryInterface` 的 I 行写 GUID、名字、`version`、`size`、`uid` 与返回码；名字表 `driver/qiname.h` 把第 1 版标为 `provided`，第 2 版写不提供的原因。

只计算变体（`RKG_MCDM=1`）没有显示输出，不提供这个接口：两个 GUID 都返回 `STATUS_NOT_SUPPORTED`，不写入任何字节，两个收发 DDI 不参与编译。第 1 版 GUID 第一次被查询时写一行 `W ddi: QueryInterface I2C {<GUID>}: version <v> size <s> requested, the compute-only variant has no display output and does not provide this interface -> 0xc00000bb; further queries are only counted`，之后仅计数。

两个 DDI 在 `driver/ddi_misc.c` 里是薄包装：从 `MiniportDeviceContext` 取 `Dev->Disp`，为空时回 `STATUS_GRAPHICS_I2C_NOT_SUPPORTED`，否则把 `VidPnTargetId` 当端口号交给 `driver/dispout_ddcci.c` 的 `RkgDispDdcciTransmit` / `RkgDispDdcciReceive`。

## 两个 DDI

| 项 | 写 `DxgkDdiI2CTransmitDataToDisplay` | 读 `DxgkDdiI2CReceiveDataFromDisplay` |
|---|---|---|
| 入参 | `MiniportDeviceContext`、`VidPnTargetId`、`SevenBitI2CAddress`、`DataLength`、`Data` | 同左，另加 `Flags`；`DataLength` 是输出缓冲长度，`Data` 是出参 |
| 目标号 | 0 = 第一个口、1 = 第二个口；其余拒绝 | 同左 |
| 地址参数 | `0x6E`、`0x6F` 或 `0x37`（开发板实测系统送 `0x6E`），总线上发 `0x6E`；其余拒绝 | `0x6E`、`0x6F` 或 `0x37`（WDK 文档规定必须服务 `0x6F`），总线上发 `0x6F`；其余拒绝 |
| 长度 | 1～64 | 0～64；`I2C_DEVICE_TRANSMITS_DATA_LENGTH` 时先收两字节，第二字节低七位算总长 |
| IRQL | `PASSIVE_LEVEL` | `PASSIVE_LEVEL` |

- 目标号越界、目标未接显示器、第一个口 `FirstPortModeset` = 0、地址参数不是 MCCS、长度不合格等拒绝，全部在 `dispout_ddcci.c` 的传输入口判定，并在取 `DdcLock[Port]` 之前写原因日志。
- 两个 DDI 不设 VCP、不解析能力串；能力串与 VCP 0x10 的读取由板级脚本 `tools/board/ddcci.ps1` 经 dxva2 的显示器配置接口完成。

## 返回码

| 情形 | 返回码 |
|---|---|
| 成功 | `STATUS_SUCCESS` |
| 目标号越界、目标未接显示器 | `STATUS_GRAPHICS_MONITOR_NOT_CONNECTED` |
| 该输出无 I2C 总线、第一个口 `FirstPortModeset` = 0、适配器没有显示上下文 | `STATUS_GRAPHICS_I2C_NOT_SUPPORTED` |
| 地址参数不是 `0x6E`、`0x6F` 或 `0x37` | `STATUS_NOT_SUPPORTED` |
| 写长度为 0 或超过 64、读长度超过 64 | `STATUS_INVALID_PARAMETER` |
| 地址阶段无应答 | `STATUS_GRAPHICS_I2C_DEVICE_DOES_NOT_EXIST` |
| 数据阶段无应答或超时（写） | `STATUS_GRAPHICS_I2C_ERROR_TRANSMITTING_DATA` |
| 数据阶段无应答或超时（读） | `STATUS_GRAPHICS_I2C_ERROR_RECEIVING_DATA` |
| `I2C_DEVICE_TRANSMITS_DATA_LENGTH` 且缓冲不足 | `STATUS_BUFFER_TOO_SMALL` |

## 日志

- 接口查询：`ddi: QueryInterface {2564aa4f-dddb-4495-b497-6ad4a84163d7} (I2C) version 1 size 48 uid 0xffffffff -> 0x00000000`。系统先取第 2 版时，前面另有一行 `ddi: QueryInterface {15cca904-0671-4876-9413-e302d87d887a} (I2C v2) version 2 size 56 uid 0xffffffff -> 0xc00000bb: no combined transmit and receive DDI, the OS falls back to I2C version 1`。
- 传输：成功写 `disp.ddcci:` I 行（端口、地址参数原值与总线地址、方向、长度、耗时、复用原值/切回值）；失败写 E 行（另加第几个字节、状态码与结果名），同一（端口，结果）只写第一次，之后只计数。
- 拒绝与失败的完整口径见 [design.md](design.md) 的"错误码与日志"。

## 代码位置

| 文件 | 内容 |
|---|---|
| `driver/ddi_misc.c` | `RkgDxgkQueryInterface` 的第 1 版 GUID 分支、两个 DDI 薄包装、引用与解除引用 |
| `driver/qiname.h` | 接口名表的 `I2C` 与 `I2C v2` 两项 |
| `driver/dispout_ddcci.h` | 地址与长度核对、位序列、应答判读的纯函数 |
| `driver/dispout_ddcci.c` | `RkgDispDdcciTransmit`、`RkgDispDdcciReceive`：引脚切换、位操作、切回与日志 |
| `driver/dispout_mode_k.h` | `RkgDispDdcI2cmInvalidate`（内联）：切回 HDMI 功能后把本口 I2CM 记为要重新初始化 |
| `tools/board/ddcci.ps1` | 板级只读查询：能力串与 VCP 0x10 |
