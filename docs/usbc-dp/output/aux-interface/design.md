# DP AUX 系统接口的设计

本文件写系统怎样经 `GUID_DXGK_DP_INTERFACE` 访问 DP0 的 DPCD 与 AUX 上的 I2C：五个 DDI 的分工、入参的判定次序、I2C-over-AUX 的请求序列、两处缓存、锁与 IRQL，以及设计选择。接口逐项、日志行与计数器见 [reference.md](reference.md)；AUX 通道本身的寄存器与一次传输见 [DP 控制器与链路训练的设计](../controller/design.md)。

## DPA-OUT-AUXI-DDI 五个 DDI 的分工

| DDI | 作用 | 拒绝与失败 |
|---|---|---|
| `DxgkDdiQueryDPCaps` | 报一个根端口、DP 1.4 | 没有适配器或显示上下文、IRQL 不是 PASSIVE、开关没把目标 2 报出来 |
| `DxgkDdiGetDPAddress` | 目标 2 的 DP 地址：根端口 0、相对地址全 0、`NumLinks` 为 0 | 目标不是目标 2 |
| `DxgkDdiDPAuxIoTransmission` | 读 DPCD | 入参核对、目标 2 未连接、控制器或组合 PHY 未上电、AUX 失败 |
| `DxgkDdiDPI2CIoTransmission` | 经 AUX 读写 I2C | 入参核对、连接与上电同上、传输失败 |
| `DxgkDdiDPSBMTransmission` | 不转，一律返回 `STATUS_NOT_SUPPORTED` | 只写一行原因，见"边带消息" |

一个根端口：本板只有 DP0（接 USB-C 口 J11），DP1 的 AUX 与两对通道悬空，见 [平台事实](../controller/platform.md#本板用哪一个%20DP%20控制器)。DP 版本报 1.4，来自 TRM 第 9 章的 DPTX 特性 [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:20-58]。

入口的共同核对按下面的次序，先满足的先用：

1. 适配器上下文与显示上下文非空。没有时每次都写一行日志（没有地方记原因的去重位）。
2. IRQL 为 PASSIVE。三个 DDI 在 SDK 头里都标了 `PASSIVE_LEVEL` [SDK: km/dispmprt.h]。
3. 开关把目标 2 报出来：`PortMask` 含 bit2。不含时五个 DDI 都返回 `STATUS_NOT_SUPPORTED`（`GetDPAddress` 与 `QueryDPCaps` 也是如此：没有 DP 目标就没有根端口可报）。
4. 入参结构指针非空。
5. 各请求自己的核对：`RkgDpCalcAuxIoCheck` 与 `RkgDpCalcI2cIoCheck`（见下一节）。
6. 缓存能不能回答（见"缓存"）。
7. 目标 2 已连接：`Tgt[2].Connected`，在 `Disp->Lock` 内取一次。
8. DP 控制器与组合 PHY 已上电：`Dp->Powered`、`Dp->PhyOn`，在 `Dp->Lock` 内取一次。
9. 发 AUX：`RkgDpAuxRead` 或 `RkgDpI2cTransfer`，见"锁与 IRQL"。

## DPA-OUT-AUXI-REQ 入参的判定次序

### DPCD

| 次序 | 条件 | 原因码 | 返回值 |
|---|---|---|---|
| 1 | `RootPortIndex` 不是 0 | `ROOTPORT` | `STATUS_INVALID_PARAMETER` |
| 2 | 长度为 0 或大于 16 | `LENGTH` | 同上 |
| 3 | 地址大于 `0xFFFFF`，或地址加长度越过 `0x100000` | `ADDRESS` | 同上 |
| 4 | 写请求 | `WRITE` | `STATUS_ACCESS_DENIED` |

- 一笔最多 16 字节 [SDK: km/dispmprt.h 的 `MAX_DP_NATIVE_AUX_IO_SIZE`]，与 AUX 的一笔相同。
- 写一律拒绝：Windows 10 version 2004 起系统一侧也不发写，链路的设置由驱动自己的训练维护 [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_dpauxiotransmission]。

### I2C

| 次序 | 条件 | 原因码 | 返回值 |
|---|---|---|---|
| 1 | `RootPortIndex` 不是 0 | `ROOTPORT` | `STATUS_INVALID_PARAMETER` |
| 2 | `Read` 与 `Write` 都为 0 | `NOOP` | 同上 |
| 3 | 缓冲小于读写的较大值，或大于 128 字节 | `BUFFER` | 同上 |
| 4 | 地址大于 `0xFF` 或是奇数 | `I2C_ADDRESS` | 同上 |
| 5 | 写请求而地址不是 `0x6E` | `MCCS` | `STATUS_ACCESS_DENIED` |
| 6 | E-DDC 而地址不是 `0xA0`、`0xA4` | `EDDC_ADDRESS` | `STATUS_INVALID_PARAMETER` |
| 7 | 偏移长大于 4 字节 | `OFFSET` | 同上 |

- 地址按 8 位写法传入，比较时用 `I2CAddress >> 1` 换成 7 位 [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-dxgkarg_dpi2ciotransmission]。
- 写只放行 MCCS 的 `0x6E` [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_dpi2ciotransmission]。`DXGK_I2C_ADDRESS_TYPE` 的四个取值是 `0x60`、`0x6E`、`0xA0`、`0x7F`（最后一个是枚举的上界，不是真实地址）。
- 缓冲上限 128 字节，与 SDK 的说明一致；读与写共用同一块缓冲，因此只要求不小于两者的较大值。
- 偏移长在 E-DDC 时用不到，但仍按第 7 条判：系统若送来大于 4 的值，请求被拒绝并在日志里写出取值。这样做的原因是没有开发板实测的取值可依，宁可拒绝并在日志里露出，也不按猜测的字节数发 I2C。

## DPA-OUT-AUXI-PLAN I2C-over-AUX 的请求序列

一次请求按下面的规则排成 AUX 请求序列（纯函数 `RkgDpCalcI2cIoPlan`，单测逐笔核对）：

- 每一笔都带"事务未结束"（MOT），最后一笔零长度、不带 MOT，方向取最后一段的方向（读长为 0 时是写）。
- E-DDC：段指针不为 0 时先向 `0x30` 写一字节段指针，再向 `I2CAddress >> 1` 写一字节 `WordOffset`，再按 16 字节分笔读。
- 其余设备：偏移的 `OffsetSizeInBytes` 个字节（高位在前）与要写的 `BytesToWrite` 个字节合成一段，按 16 字节分笔写，再按 16 字节分笔读。
- 读到的数据从 `Data` 的起点写回：缓冲只保证不小于读写的较大值，一写一读共用同一块。

次序与 Linux 的 `drm_dp_i2c_xfer` 相同 [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:2148-2226]，差别按 `aux->no_zero_sized` 的取值分两种情形。为假时：Linux 在每一段之前先发一笔零长度的空地址包开始事务（`if (!aux->no_zero_sized)`），即起始包只在 `aux->no_zero_sized` 为假时发 [参考: 同一文件:2167-2176]，本驱动不发起始空地址包；收尾时 Linux 也发一笔零长度、不带"事务未结束"的空地址包 [参考: 同一文件:2215-2223]，与本驱动在 `RkgDpI2cTransfer` 里单独发的结束请求相同（`driver/dispout_dp.c`，该函数的收尾）。为真时：Linux 既不发起始空地址包，也不发收尾空地址包，而是把最后一段的"事务未结束"位直接清掉 [参考: 同一文件:2195-2196]；本驱动没有这个开关，不发起始包，收尾仍单独发一笔零长度的结束请求（与驱动自己的读 EDID 相同）。偏移字节高位在前是推断：文档只说"按 `OffsetSizeInBytes` 写 `Offset` 的字节"，没有写字节序；MCCS 与常见 I2C 设备的寄存器地址高位在前 [推断]。

三个例子（单测的期望值与此相同）：

| 请求 | 步数 | 序列 |
|---|---|---|
| EDID 段 1、偏移 `0x80`、读 128 | 11 | 写 `0x30` 1 字节（段指针 1）、写 `0x50` 1 字节（`0x80`）、8 笔读 `0x50` 16 字节、零长度读 `0x50` |
| EDID 段 0、偏移 0、读 128 | 10 | 写 `0x50` 1 字节（`0x00`）、8 笔读 `0x50` 16 字节、零长度读 `0x50` |
| MCCS `0x6E`、偏移长 1、偏移 `0x51`、写 5 读 11 | 3 | 写 `0x37` 6 字节（`0x51` 加 5 个数据字节）、读 `0x37` 11 字节、零长度读 `0x37` |

执行按从机地址分组：同一地址的写段（偏移字节加数据）与读段拼成一段，调一次 `RkgDpI2cTransfer`。E-DDC 的段指针写向 `0x30`、数据读向 `0x50`（DisplayID 为 `0x52`），因此有段指针时是两次事务、没有段指针时是一次。

系统的一次 E-DDC 读因此分两步：写段指针（从机 `0x30` 的一次事务）与写偏移并读（从机 `0x50` 的一次事务），每一步各自整段持 `AuxLock`。整串计划（含两步之间的间隙）持目标 2 的`Dp->OpLock`，而驱动自己的 EDID 重读也在目标 2 操作里持同一把锁，因此重读不能在两步之间插入并改写粘滞的段指针；原先"可能读到另一段"的窗口已消除。

## DPA-OUT-AUXI-CACHE 缓存

| 缓存 | 条件 | 来源 |
|---|---|---|
| DPCD `0x000`～`0x00F` | `CanUseCachedData` 为 1，整段落在这个范围内，且能力区已读到（`CapsValid`） | 接上时读进的那 16 字节（`Dp->Dpcd`） |
| EDID 的 E-DDC 读 | `CanUseCachedData` 为 1、`EDDCMode` 为 1、地址 `0xA0`、只读，且从段指针 × 256 加 `WordOffset` 起的整段落在已读的 EDID 缓存里（`Dp->EdidLen`） | 读 EDID 的缓存（`Dp->Edid`） |

- 缓存不命中时仍然发 AUX：系统的请求不因为缓存没有而失败。
- 两处缓存的命中判定与复制都在 `Dp->Lock` 内完成，判定用纯函数 `RkgDpCalcDpcdCacheHit` 与 `RkgDpCalcEdidCacheHit`（减法边界，不靠可能溢出的地址加长度）。写侧也在同一把锁内整代发布：`RkgDpDetect` 的 AUX 读只写本地副本，最后一次写入 16 字节能力区、解析结果与有效位；`RkgDpReadEdid` 读满本地缓冲后一次复制最多 512 字节并写 `EdidLen`。因此缓存命中不会拼出半代字节；不持锁发 AUX 的规则不变。

## DPA-OUT-AUXI-LOCK 锁与 IRQL

- IRQL：五个 DDI、两个通用入口全部 PASSIVE。AUX 用轮询，一次最长 10 ms。
- 锁的次序：`Dp->OpLock` → `Disp->Lock` → `Dp->Lock` → `Dp->AuxLock`；前三者不交叉持有超过取一份快照的时间。
  - `Dp->OpLock`：就绪核对与真实传输整段持有。它把系统 DDI 与驱动自己的接上、训练、守护、换模式、断电串行起来：控制器或组合 PHY 不能在"已上电"核对之后、第一笔 AUX 之前被关掉。
  - `Disp->Lock`：只在入口取一次 `Tgt[2].Connected`，取完放锁再发 AUX。持它时一个 `RkgDp*` 都不调。
  - `Dp->Lock`：取 `Powered`、`PhyOn`，以及在缓存路径里做命中判定并拷 `Dpcd` 与 `Edid`；写缓存的一方也用同一把锁整代发布。
  - `Dp->AuxLock`：`RkgDpAuxRead` 与 `RkgDpI2cTransfer` 整段持它。一笔 I2C 事务中间不能插进别的 AUX 请求，否则对端的"事务未结束"状态会错。同一个锁与驱动自己的接上、训练与每秒一次的守护串行，AUX 请求按到达次序排队。
- 计数与日志去重用 `Interlocked` 改 `RKG_DP` 里的字段：系统可能从多个线程同时调这些 DDI，而去重只影响日志行，不影响返回码。

## DPA-OUT-AUXI-SBM 边带消息

- 系统经边带消息访问转接头与转接头后面的设备（`GET_MESSAGE_TRANSACTION_VERSION`、`LINK_ADDRESS`、`QUERY_PAYLOAD`、`REMOTE_DPCD_READ`、`REMOTE_I2C_READ`、`QUERY_STREAM_ENCRYPTION_STATUS` 六类查询）[网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_dpsbmtransmission]。
- 本芯片的 DP0 只支持单流（TRM 第 9.2 节写明 DPTX 不支持 MST，见 [DP 多流](../mst/README.md)），控制器的两个边带缓冲区不用于转发。因此这个 DDI 一律返回 `STATUS_NOT_SUPPORTED`，第一次调用写一行原因并附请求长度，之后只计数。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| DPCD 只放行读 | 链路的速率、通道数与训练由驱动自己的训练维护，系统的写会破坏链路；系统一侧也不发写 | 放行写，或放行 `0x100`～`0x10F` 之外的白名单 | [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_dpauxiotransmission] |
| I2C 的写只放行 `0x6E` | 系统的实际用途是 MCCS 的亮度与画面控制；其余设备的写在 Windows 10 version 2004 之后也没有获得允许 | 放行全部地址的写 | [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/nc-dispmprt-dxgkddi_dpi2ciotransmission] |
| 开关没把目标 2 报出来时不提供接口 | `DpPort` 为 0 时没有 DP 目标，`NumRootPorts` 只能是 0；提供一张 0 个端口的表不如不提供 | 总是提供、报 0 个根端口 | 同 [中模块的设计](../README.md) |
| `CanUseCachedData` 时用两处缓存回答 | 系统在轮询画面控制一类状态时会带这个标志；缓存回答省掉一次 AUX，也不与驱动的训练抢通道 | 忽略这个标志，每次都发 AUX | [网页: https://learn.microsoft.com/windows-hardware/drivers/ddi/dispmprt/ns-dispmprt-dxgkarg_dpauxiotransmission] |
| E-DDC 的段指针单独一次事务 | 一次 `RkgDpI2cTransfer` 只有一个从机地址；段指针在 `0x30`、数据在 `0x50` | 把段指针写进同一个写段（要求一个事务跨两个地址） | 同"请求序列"一节的参考 |
| 驱动自己的 EDID 读（`RkgDpEdidReadBlock`）保持原有的 AUX 写法，不改为调 `RkgDpAuxRead` 与 `RkgDpI2cTransfer` | 它在接上、每秒一次的守护与重读三处使用，行为与日志都已上板验证，改为调用会动到已验证的路径；单笔传输共用 `Dp->AuxLock`，跨事务的段指针一致性由目标 2 的`Dp->OpLock`保证 | 一并改为调通用入口，使两条路径只有一处 AUX 代码 | 同"请求序列"与"锁与 IRQL"两节 |
| 边带消息一律拒绝 | 本芯片的 DP0 只支持单流，没有要转的边带通道；实现六类查询要另做转接头的状态机 | 照文档的六类请求实现 | [参考: ext-src/rk3588-trm-dptx-text/part2-ch09-dptx.txt:20-58] |
| 计数放 `RKG_DP` | 五个 DDI 都只与 DP0 有关；显示上下文的统计块是给 0xE03 的 DP 块用的，不加宽它的布局 | 在 `RKG_DISP` 里新开一块统计 | [显示诊断的字段](../target/reference.md#0xE03%20末尾的%20DP%20块) |
