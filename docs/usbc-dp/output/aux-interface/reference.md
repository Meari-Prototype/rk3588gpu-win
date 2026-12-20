# DP AUX 系统接口的接口、日志、计数器与开关

本文件写系统侧能看到的四项：五个 DDI 的入参、返回值与日志行，计数器，开关，以及接口的限制。工作原理与请求序列见 [design.md](design.md)，AUX 通道见 [DP 控制器与链路训练](../controller/README.md)，目标 2 的日志与 0xE03 的 DP 块见 [显示目标接入的日志](../target/reference.md)。

## DDI

接口的版本与大小：`Version` 为 1、`Size` 为 `sizeof(DXGK_DP_INTERFACE)` [SDK: km/dispmprt.h 的 DXGK_DP_INTERFACE]。`Context` 是适配器（`PGPU_DEVICE`），`InterfaceReference` 与 `InterfaceDereference` 是空操作。系统经 `DxgkDdiQueryInterface` 取这张表。

### DxgkDdiQueryDPCaps

| 参数 | 值 |
|---|---|
| `NumRootPorts` | 1（DP0） |
| `DPVersionMajor`、`DPVersionMinor` | 1、4 |

- 返回值：`STATUS_SUCCESS`；没有适配器或显示上下文、IRQL 不是 PASSIVE、`PortMask` 不含 bit2 时返回 `STATUS_INVALID_PARAMETER` 或 `STATUS_NOT_SUPPORTED`。
- 调用时机未取到：Microsoft Learn 的 Remarks 不写系统何时查询这个 DDI，本板现有用法下的情形见 [testing.md](testing.md) 的"待核对"。函数只写调用方给的输出结构，重复调用没有副作用。

### DxgkDdiGetDPAddress

| 字段 | 目标 2 |
|---|---|
| `RootPortIndex` | 0 |
| `NumLinks` | 0（直连根端口） |
| `RelAddress` | 全 0 |
| `DPNativeError` | 0 |

- 其他目标返回 `STATUS_INVALID_PARAMETER`，一个字段都不写，日志写出目标号。
- 用途是开发与验证 [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_getdpaddress]。

### DxgkDdiDPAuxIoTransmission

| 字段 | 入 / 出 | 含义 |
|---|---|---|
| `Write` | 入 | 恒为 0 才放行；为 1 时返回 `STATUS_ACCESS_DENIED` |
| `CanUseCachedData` | 入 | 为 1 且整段在 `0x000`～`0x00F` 内时从缓存回答 |
| `RootPortIndex` | 入 | 必须是 0 |
| `DPCDAddress` | 入 | DPCD 的 20 位地址 |
| `NumBytesRequested` | 入 | 1～16 |
| `DPNativeError` | 出 | 失败时是 AUX 的结果码与 `AUX_STATUS` 的应答四位（低 8 位是结果码，高 8 位是应答） |
| `NumBytesDone` | 出 | 已读到的字节数（失败时是失败之前的） |
| `Data` | 出 | 读到的字节 |

- 返回值：`STATUS_SUCCESS`；入参不合格 `STATUS_INVALID_PARAMETER`；写 `STATUS_ACCESS_DENIED`；目标 2 未连接 `STATUS_DEVICE_NOT_CONNECTED`；控制器或组合 PHY 未上电 `STATUS_DEVICE_POWERED_OFF`；AUX 失败 `STATUS_DEVICE_PROTOCOL_ERROR`。

### DxgkDdiDPI2CIoTransmission

| 字段 | 入 / 出 | 含义 |
|---|---|---|
| `Read`、`Write` | 入 | 至少一个为 1；一并写入 `0x6E` 的请求受第 5 条限制 |
| `EDDCMode` | 入 | 为 1 时地址只收 `0xA0`、`0xA4`，按段指针与字偏移读写 |
| `OffsetSizeInBytes` | 入 | 0～4；其余设备按它写偏移字节（高位在前） |
| `CanUseCachedData` | 入 | 为 1 时 E-DDC 的只读请求可从未过期的 EDID 缓存回答 |
| `RootPortIndex` | 入 | 必须是 0 |
| `I2CAddress` | 入 | 8 位写法，偶数 |
| `Offset` | 入 | 非 E-DDC 是设备内的地址；E-DDC 时 `bit7:0` 是 `WordOffset`、`bit14:8` 是 `SegmentPointer` |
| `BufferSizeSupplied` | 入 | 不小于读写的较大值，不大于 128 |
| `BytesToWrite`、`BytesToRead` | 入 | 一次事务里先写的字节数与随后读的字节数 |
| `DPNativeError` | 出 | 失败时同 DPCD 一支 |
| `BytesWritten`、`BytesRead` | 出 | 已写成的与已读到的字节数，失败时照实回填 |
| `Data` | 入 / 出 | 写的数据，读到的数据写回起点 |

- 返回值：与 DPCD 一支相同的五类，另有 `STATUS_ACCESS_DENIED`（写非 `0x6E` 的地址）。

### DxgkDdiDPSBMTransmission

- 一律返回 `STATUS_NOT_SUPPORTED`，`DPNativeError` 与 `ActualReplyLength` 写 0，`Data` 不动。第一次调用写一行原因（含请求长度与回复缓冲长度）。

## 日志行

行首是前缀，级别 `I` 为信息、`W` 为异常但可继续、`E` 为失败。拒绝与失败的每一类原因只写第一次，之后只加计数，行尾写明"further … are only counted"。

| 行 | 级别 | 含义 |
|---|---|---|
| `ddi: QueryInterface DisplayPort 2d09818e-dfeb-4173-b5e9-aefd66b202f3: version 1 (… bytes) handed out, one root port (dp0)` | I | 交出接口表，写出填进表的版本与大小 |
| `ddi: QueryInterface DisplayPort …: adapter … display …, the interface is not provided -> 0x…` | W | 没有适配器或显示上下文 |
| `ddi: QueryInterface DisplayPort …: the dp target is not reported (port mask 0x…) -> 0x…` | W | `DpPort` 为 0，目标 2 不在 `PortMask` 里 |
| `ddi: QueryInterface DisplayPort …: version … size … requested, this driver answers version … (… bytes) -> 0x…` | W | 系统要的版本不是 1 |
| `ddi: QueryInterface DisplayPort …: version … size … requested … buffer … is null or smaller than … -> 0x…` | W | 缓冲为空或不够大 |
| `disp.dp.aux: <DDI>: adapter … display …, nothing done -> 0x…` | E | 没有适配器或显示上下文（没有地方记原因，每次都写） |
| `disp.dp.aux: <DDI>: irql … is not PASSIVE, nothing done -> 0x…` | E | IRQL 不是 PASSIVE |
| `disp.dp.aux: <DDI>: the dp target is not reported (port mask 0x…), nothing done -> 0x…` | E | `PortMask` 不含 bit2 |
| `disp.dp.aux: <DDI>: the argument structure is null, nothing done -> 0x…` | W | 入参结构指针为空 |
| `disp.dp.aux: aux io rejected: <原因> (root port …, dpcd address 0x…, … byte(s), write …) -> 0x…` | W | DPCD 的入参不合格，写出原因码的名字与请求 |
| `disp.dp.aux: aux io failed: dpcd address 0x…, … byte(s), … done, native 0x…, status 0x…` | W | AUX 读失败，写出已读字节数、`DPNativeError` 与 NTSTATUS |
| `disp.dp.aux: i2c io rejected: <原因> (root port …, i2c address 0x…, buffer … byte(s), write …, read …, offset size …, offset 0x…, flags 0x…) -> 0x…` | W | I2C 的入参不合格，写出全部相关字段 |
| `disp.dp.aux: i2c io rejected: the request does not fit the plan (… byte(s) to write, … to read, offset size …) -> 0x…` | W | 请求排不进 18 步的序列（入参核对之后不会出现） |
| `disp.dp.aux: i2c io failed: i2c address 0x…, … byte(s) written, … byte(s) read, native 0x…, status 0x…` | W | I2C 事务失败，写出已写与已读的字节数 |
| `disp.dp.aux: GetDPAddress: target … is not the dp target (2), nothing filled -> 0x…` | W | 系统查询的不是目标 2 |
| `disp.dp.aux: DPSBMTransmission: DP0 is single-stream only, sideband messages are not sent (root port …, request length … byte(s), reply length at most …) -> 0x…` | W | 边带消息不转发 |

- `<DDI>` 取 `QueryDPCaps`、`GetDPAddress`、`DPAuxIoTransmission`、`DPI2CIoTransmission`、`DPSBMTransmission`。
- `<原因>` 取原因码的名字：`root port index is not 0`、`length is 0 or above 16 bytes`、`dpcd address is out of range`、`write is not allowed (dpcd is read only)`、`write is not allowed (i2c writes go only to the mccs address 0x6e)`、`neither read nor write is set`、`buffer size is below the larger of read and write, or above 128 bytes`、`i2c address is above 0xff or odd`、`e-ddc address is not 0xa0 or 0xa4`、`offset size is above 4 bytes`。DPCD 的写与 I2C 的写是两个原因，各有自己的第一行日志，先出现的一种不会遮住另一种。
- AUX 与 I2C 的发包一层另有自己的失败行（`disp.dp: aux request 0x… address 0x… len … failed: …`），见 [DP 控制器与链路训练](../controller/README.md)。两层各写第一次，同一处失败最多两行。

## 计数器

计数器在 `RKG_DP` 里，都由 `Interlocked` 改。它们不进 0xE03 的布局，只能用内核调试器读；系统侧的调用次数因此以日志为准。

| 字段 | 含义 |
|---|---|
| `AuxiCalls[0]` | `DxgkDdiQueryDPCaps` 的调用次数 |
| `AuxiCalls[1]` | `DxgkDdiGetDPAddress` |
| `AuxiCalls[2]` | `DxgkDdiDPAuxIoTransmission` |
| `AuxiCalls[3]` | `DxgkDdiDPI2CIoTransmission` |
| `AuxiCalls[4]` | `DxgkDdiDPSBMTransmission` |
| `AuxiReasonSeen` | 拒绝与失败的原因位图，位 = `1 << 原因码`；置位的那一次写日志 |
| `AuxiReasonCount[原因码]` | 每个原因的累计次数；原因码见 `dispout_dp.h` 的 `RKG_DP_AUXI_*` |

- 入口计数包含被拒绝的调用；原因计数每个拒绝与失败加 1，成功不加。
- 驱动加载以来不清，GPU 设备重启（禁用再启用适配器）也不重新加载驱动，因此计数从最后一次加载算起。

## 开关

接口有没有提供由 [显示目标接入的开关](../target/reference.md#开关) `DpPort` 决定：

| 值名 | 缺省 | 读的时机 | 对本模块的作用 |
|---|---|---|---|
| `DpPort` | 1 | 显示上下文建立时读一次 | 非 0 时 `PortMask` 置 bit2，五个 DDI 都提供；0 时 `QueryInterface` 返回 `STATUS_NOT_SUPPORTED`，即使已经交出的表也不再用（系统在设备重启之后重新查询） |

## 限制

- DPCD 不可写：链路的速率、通道数、训练图样与电源状态由驱动自己的训练维护。
- I2C 只放行 MCCS 的 `0x6E` 写入；`0x50`、`0xA0`、`0xA4` 等只读。
- 一笔 DPCD 最多 16 字节；一笔 I2C 的数据缓冲最多 128 字节、偏移最多 4 字节。
- 只有一个根端口，没有转接头后面的相对地址；边带消息不转发。
- 系统是否查询这个接口取决于它的用法：本板现有用法下没有任何 `QueryInterface … DisplayPort` 日志（见 [testing.md](testing.md)）。
