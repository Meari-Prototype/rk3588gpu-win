# EDID 读取与解析的参考

本文件写接口、结果码、常量、注册表开关、日志行与计数器。

## 接口

解析与校验的头文件是 `driver/dispout_edid.h`：这几个函数对内核态与用户态都可用，不包含 `rk3588gpu.h`、`ntddk.h`。读 EDID 与读写显示器 SCDC 的入口要显示上下文，只在内核态。

| 接口 | 声明位置 | 调用方 |
|---|---|---|
| `RkgDispEdidValidate`、`RkgDispEdidParseEx`、`RkgDispEdidModeFromVic`、`RkgDispEdidManufacturerString`、`RkgDispEdidStatusName`、`RkgDispEdidBlockOk` | `driver/dispout_edid.h` | 主机单测与内核 |
| `RkgDispDdcReadEdid` | `driver/dispout_mode_k.h` `RkgDispDdcReadEdid` | 子设备 0 的描述符查询、第二个口点亮与换模式、目标 0 的模式表重建、第一个口接上 |
| `RkgDispDdcScdcRead`、`RkgDispDdcScdcReadEx`、`RkgDispDdcScdcWrite` | `driver/dispout_mode_k.h` | HDMI 控制器的扰码序列、热插拔线程的每秒守护、链路查询；`ReadEx` 只由守护用，多一个 `Flags` |
| `RkgDispCalcDdcIctrl0` | `driver/dispout_calc_decls.h`，实现在 `driver/dispout_calc.c` | `driver/dispout_ddc.c` 的写一个字节与主机单测 |

## RkgDispEdidBlockOk

| 项 | 内容 |
|---|---|
| 原型 | `int RkgDispEdidBlockOk(const uint8_t *Block, uint32_t Index)` |
| 作用 | 单块校验：一块 128 字节的和按 256 取模为 0；`Index` 为 0 时另核基础块头 |
| 入参 | `Block` 指向至少 128 字节；`Index` 是块号 |
| 返回 | 1 = 通过，0 = 不通过（含空指针） |
| 用途 | DDC 每读完一块判一次，坏块只重读这一块；整份校验也调用它 |

## RkgDispEdidValidate

| 项 | 内容 |
|---|---|
| 原型 | `RKG_DISP_EDID_STATUS RkgDispEdidValidate(const uint8_t *Edid, uint32_t Len, uint32_t *OutBlocks)` |
| 作用 | 只校验，不解析：头、总块数、逐块校验和 |
| 入参 | `Edid` 至少 `Len` 字节；`OutBlocks` 可为 NULL |
| 出参 | `OutBlocks` 返回总块数（基础块算 1 块） |
| 返回 | 结果码，见下表 |

## RkgDispEdidParseEx

| 项 | 内容 |
|---|---|
| 原型 | `RKG_DISP_EDID_STATUS RkgDispEdidParseEx(const uint8_t *Edid, uint32_t Len, const RKG_DISP_EDID_LIMITS *Lim, RKG_DISP_EDID_INFO *Info, RKG_DISP_EDID_MODE *Modes, uint32_t MaxModes, uint32_t *OutCount)` |
| 作用 | 收上限参数的解析：先扫描能力块算链路上限，再按上限收模式 |
| 入参 | `Lim` 必填（空指针返回 `BAD_PARAM`）：`MaxClockKhz`、`MaxHActive`、`MaxVActive`、`UseLinkMax`、`Y420` |
| 上限 | 时钟上限为 `UseLinkMax` 时取 min(`MaxClockKhz`, `Info->LinkMaxKhz`)，否则取 `MaxClockKhz`；有效宽或高超过 `MaxHActive`、`MaxVActive` 的模式丢弃。`Y420` 为 1 时，Y420VDB 里的 VIC 也收，像素时钟上限取 min(`MaxClockKhz`, `LinkMaxKhz` × 2) |
| 契约 | `MaxClockKhz` 必须不小于 25 000 kHz（TMDS 点时钟下限）：传 0 时每一条模式都被时钟上限挡掉，模式表为空但结果仍是 `OK`。回退开关 `HdmiMaxPixelKhz` 由调用方夹到 [25000, 600000] 后传进来 |
| 出参 | `Info` 的能力块字段、`LinkMaxKhz` 与 `LinkWhy` 见下面两张表；`OutCount` 必填，先清零再填实际个数 |
| 返回 | 结果码；校验失败时 `OutCount` = 0、`Info` 全 0 |
| 调用方 | VidPn 的两个模式表（目标 0 与目标 1）；主机单测 |

## RkgDispEdidModeFromVic

| 项 | 内容 |
|---|---|
| 原型 | `int RkgDispEdidModeFromVic(uint32_t Vic, RKG_DISP_EDID_MODE *Out)` |
| 作用 | CTA VIC 查时间参数表（80 档逐行，最高 594 000 kHz） |
| 返回 | 1 = 命中并填 `Out`（`Vic` 字段也填）；0 = 表里没有，`Out` 不动 |
| 注意 | 本函数不判时钟与宽高上限：594 000 kHz 的六档在这里命中，能不能报告由解析器的上限判 |

## RkgDispEdidManufacturerString

| 项 | 内容 |
|---|---|
| 原型 | `void RkgDispEdidManufacturerString(uint16_t ManufacturerId, char Out[4])` |
| 作用 | 5:5:5 厂商 ID 换成三字母加结尾 0 |
| 注意 | 每个 5 位组不在 1～26 时该位写 `?`，不报错 |

## RkgDispEdidStatusName

| 项 | 内容 |
|---|---|
| 原型 | `const char *RkgDispEdidStatusName(RKG_DISP_EDID_STATUS Status)` |
| 作用 | 结果码换成固定英文名，供日志用；不分配内存 |

## 能力块的字节位置

几种能力块都在 CTA-861 扩展块的数据块集合里。下表的下标以数据块的头字节为 0（头字节高 3 位是标签、低 5 位是载荷字节数）：

| 数据块 | 识别 | 用到的字节 | 出处 |
|---|---|---|---|
| HDMI VSDB | 标签 3；字节 1～3 = OUI `03 0C 00`；载荷至少 5 | 字节 6 的 bit4、bit5、bit6 为 DC_30BIT、DC_36BIT、DC_48BIT，bit3 为 DC_Y444；字节 7 乘 5 为最大 TMDS 时钟（MHz）。载荷不足 6 时没有深色位，不足 7 时没有最大 TMDS 字段 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/Edid.c:69]、[网页: HDMI 1.4a 的 HDMI VSDB 字节 D] |
| HF-VSDB | 标签 3；字节 1～3 = OUI `D8 5D C4`；载荷至少 7 | 字节 4 版本；字节 5 乘 5 为最大 TMDS 字符率（MHz）；字节 6 bit7 为 `SCDC_Present`、bit3 为“340 MHz 以下也要扰码”；字节 7 的 bit0～bit2 为 DC_30bit_420、DC_36bit_420、DC_48bit_420 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/Edid.c:174]、[参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6175-6183] |
| HF-SCDB | 标签 7；字节 1 = 扩展标签 `0x79`；载荷至少 7 | 与 HF-VSDB 同样的字节位置 | 同上 |
| Y420VDB | 标签 7；字节 1 = 扩展标签 `0x0E`；SVD 列表从字节 2 起 | 列出的 VIC 只支持 4:2:0，`Y420` = 0 时不进模式表；链路上限不变 | [参考: edk2-rk3588-pr/edk2-rk3588/edk2-rockchip/Silicon/Rockchip/Drivers/LcdGraphicsOutputDxe/Edid.c:272] |
| Y420CMDB | 标签 7；字节 1 = 扩展标签 `0x0F`；位图从字节 2 起，最多 8 字节 | 位号 = 视频数据块里 SVD 的顺序，置起的表示该 SVD 也能以 4:2:0 输出；位图长度为 0 表示视频数据块里所有 SVD 都支持 4:2:0 | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5308-5351] |

- 两个 OUI 都按小端三字节比（`03 0C 00` 是 HDMI 组织、`D8 5D C4` 是 HDMI 论坛）。
- 板上两台：Pixio 有 HF-VSDB，字符率 600 MHz、`SCDC_Present` 为 1（原始字节 `6D D8 5D C4 01 78 80 …`），它的 HDMI VSDB 字节 6 为 `0x18`，声明 DC_30BIT 与 DC_Y444；第一个口的 Linkr 只有一条载荷 5 字节的 HDMI VSDB，没有论坛块，深色位按未声明记。

## 能力块与链路上限的字段

`RKG_DISP_EDID_INFO` 里与链路上限及深色能力有关的字段（其余字段是厂商、名称、位深与线路编码的支持位；范围描述符与论坛块的可变刷新率字段在表的末尾）：

| 字段 | 含义 | 0 或空值的意思 |
|---|---|---|
| `HasHdmiVsdb` | 有 HDMI VSDB | 没有这条块 |
| `VsdbMaxTmdsMhz` | VSDB 声明的最大 TMDS 时钟（MHz） | 0 = 没声明，或载荷不足 7 字节 |
| `VsdbDc30Bit` | VSDB 字节 6 bit4：DC_30BIT，声明能收 30 位深色 | 0 = 没声明，或载荷不足 6 字节 |
| `VsdbDc36Bit` | VSDB 字节 6 bit5：DC_36BIT | 0 = 同上 |
| `VsdbDc48Bit` | VSDB 字节 6 bit6：DC_48BIT | 0 = 同上 |
| `VsdbDcY444` | VSDB 字节 6 bit3：DC_Y444，深色下仍支持 YCbCr 4:4:4 | 0 = 同上 |
| `HasHfBlock` | 有 HDMI 论坛能力块（两种形式任一） | 没有 |
| `HfFromScdb` | 论坛块的形式 | 0 = HF-VSDB（标签 3 加 OUI），1 = HF-SCDB（扩展标签 `0x79`） |
| `HfVersion` | 论坛块字节 4 的版本号 | 0 |
| `HfMaxTmdsCharMhz` | 论坛块字节 5 乘 5 的最大 TMDS 字符率（MHz） | 0 |
| `HfScdcPresent` | 论坛块字节 6 bit7：显示器有 SCDC | 0 = 没有，高码率的比率与扰码写不进去 |
| `HfLte340Scramble` | 论坛块字节 6 bit3：340 MHz 以下也要扰码 | 0 |
| `HfDc30Bit420` | 论坛块字节 7 bit0：DC_30bit_420（能收 10 位 4:2:0） | 0 = 没声明，或载荷不足 7 字节 |
| `HfDc36Bit420` | 论坛块字节 7 bit1：DC_36bit_420（12 位） | 0 = 同上 |
| `HfDc48Bit420` | 论坛块字节 7 bit2：DC_48bit_420（16 位，本项目不报） | 0 = 同上 |
| `Y420CmdbVic` | Y420CMDB 换成的 VIC 位图：这一位为 1 的 VIC 在 RGB/YCbCr 之外也能以 4:2:0 输出 | 全 0 = 没有 Y420CMDB |
| `Y420VdbVic` | Y420VDB 的 VIC 位图：这一位为 1 的 VIC 只支持 4:2:0 | 全 0 = 没有 Y420VDB |
| `DigitalBpc` | EDID 1.4 数字输入的位深：字节 20 的 bit6:4 换成 6、8、10、12、14、16 位 | 0 = 修订号小于 4、模拟输入（字节 20 的 bit7 为 0）、位深码未定义（0）或保留值（7） |
| `Edid14Ycbcr444` | EDID 1.4 数字输入的字节 24 bit3：能收 YCbCr 4:4:4 | 0 = 没声明，或修订号小于 4、模拟输入 |
| `Edid14Ycbcr422` | EDID 1.4 数字输入的字节 24 bit4：能收 YCbCr 4:2:2 | 0 = 同上 |
| `LinkMaxKhz` | 链路上限：这台显示器能收的最大字符率（kHz） | 没有能力块时 340 000 |
| `LinkWhy` | 上面这个值的来源，见下表 | `NO_CAP` |
| `Features` | 基本块字节 24（特征字节）的原值 | 0 = 没有 EDID；bit0 是“支持连续频率” |
| `RangeOffsets` | 范围描述符字节 4：垂直频率的 +255 偏移位（bit0 给最低、bit1 给最高） | 0 = 没有范围描述符，或两位都不置 |
| `RangeFlags` | 范围描述符字节 10：时序公式标志（`0x00` 缺省 GTF、`0x01` 只给范围、`0x02` 第二套 GTF、`0x04` CVT） | 0 = 没有范围描述符，或标志为缺省 GTF |
| `HfVrrMin` | 论坛块的 VRRmin：字节 9 的 bit5:0（Hz） | 0 = 没有论坛块，或载荷不足 9 字节 |
| `HfVrrMax` | 论坛块的 VRRmax：字节 9 的 bit7:6 与字节 10（Hz，10 位） | 0 = 同上 |

`DigitalBpc` 与两个 YCbCr 位只有 1.4 的数字输入才有，取法照 Linux 的 `update_display_info` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6817-6821、:6843-6879]。目标 2（DP）的线路格式位按这三项判编码与位深上限；两个 HDMI 口不看这三项，仍按 HDMI VSDB 与论坛块的深色位判。

| `LinkWhy` | 名字 | 链路上限的来源 |
|---|---|---|
| 0 | `RKG_DISP_EDID_LINK_WHY_NO_CAP` | 没有 EDID，或没有 HDMI VSDB 与论坛块：按 HDMI 1.4 的 340 000 kHz |
| 1 | `RKG_DISP_EDID_LINK_WHY_VSDB` | HDMI VSDB 声明了最大 TMDS：取它与 340 000 kHz 的小者 |
| 2 | `RKG_DISP_EDID_LINK_WHY_FORUM` | 论坛块有 `SCDC_Present`：候选上限 min(声明的字符率, 600 000) kHz，只有高于 VSDB 那条的结果时才覆盖 |
| 3 | `RKG_DISP_EDID_LINK_WHY_FORUM_NO_SCDC` | 有论坛块但没有 `SCDC_Present`：候选上限 340 000 kHz，同样只在高于 VSDB 那条的结果时才覆盖 |

`Features`、`RangeFlags`、`RangeOffsets` 是可变刷新率判定要读的三个字节：EDID 1.4、`Features` 的 bit0 为 1、`RangeFlags` 为 `0x01`（只给范围）三条同时成立，才按范围描述符的最低与最高垂直频率判断链路范围（照 Linux `get_monitor_range` 的判据 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6542-6599]）；`RangeOffsets` 的两位决定最低与最高是否各加 255。`HfVrrMin`、`HfVrrMax` 只写日志：HDMI 口一律按不支持处理，两个值供排查。位置与掩码见 Linux 头文件的 VRR 一组定义 [参考: ext-src/linux-drm-vrr/drm_edid.h:264-270]。这五项与 `MinVertRate`、`MaxVertRate` 一样是解析时的原值，链路能力的判定另按同一份缓存字节走 `RkgVrrCalcEdidRange` 与 `RkgVrrCalcCaps`（`driver/dispout_vrr.h`），结论与这几个字段同源。

规则之间的覆盖顺序与理由见 [design.md › 能力块与链路上限](design.md#DSP-MON-EDID-CAP%20能力块与链路上限)。

## RkgDispDdcReadEdid

| 项 | 内容 |
|---|---|
| 原型 | `NTSTATUS RkgDispDdcReadEdid(PRKG_DISP Disp, ULONG Port)` |
| 作用 | 经本口 HDMI 控制器的 I2CM 读 EDID，校验后写进 `Tgt[Port]` 的缓存 |
| 入参 | `Disp` 非空；`Port` 取 0 或 1。端口 0 只在 `FirstPortModeset` 非 0 时读；越界端口、`GpuDisplay` 为 0、端口表没有 HDMI 基址一律拒绝 |
| 出参 | 成功时 `Tgt[Port].Edid`、`.EdidLen`、`.EdidValid` = 1；失败时缓存不动 |
| 返回 | `STATUS_SUCCESS`；DDC 或校验失败 `STATUS_IO_DEVICE_ERROR`；端口 0 与开关为 0 `STATUS_NOT_SUPPORTED`；空参数与越界 `STATUS_INVALID_PARAMETER`；映射失败或端口表缺基址 `STATUS_DEVICE_NOT_READY`；缓冲分配失败 `STATUS_INSUFFICIENT_RESOURCES` |
| IRQL | PASSIVE（等 I2C、`KeDelayExecutionThread`） |
| 锁 | 读的全程不持 `Disp->Lock`，只在写缓存时持；从 I2CM 初始化到收尾持本口的 `Disp->Ddc.DdcLock[Port]`，写缓存在放掉它之后 |
| 上限 | 最多读 4 块 512 字节；声明更多块时截断并改小块 0 的扩展块数 |

## RkgDispDdcScdcRead 与 RkgDispDdcScdcReadEx

| 项 | 内容 |
|---|---|
| 原型 | `NTSTATUS RkgDispDdcScdcRead(PRKG_DISP Disp, ULONG Port, ULONG Reg, ULONG Count, PUCHAR Buf)`；`RkgDispDdcScdcReadEx` 多一个 `RKG_DISP_DDC_FAILINFO *Info` |
| 作用 | 经本口 HDMI 控制器的 I2CM 读显示器上 I2C 从机 `0x54` 的 SCDC，从寄存器号 `Reg` 起逐字节读 `Count` 个字节 |
| 入参 | `Port` 取 0 或 1；`Reg` 不大于 `0xFF`；`Count` 在 1～8 且 `Reg + Count` 不越过 `0x100`；`Buf` 非空 |
| 返回 | `STATUS_SUCCESS`；端口号越界 `STATUS_INVALID_PARAMETER`（先于其余参数检查，无条件写一行）；其余参数不合格 `STATUS_INVALID_PARAMETER`；端口 0 且 `FirstPortModeset` 为 0、`GpuDisplay` 为 0 时 `STATUS_NOT_SUPPORTED`；映射失败、端口表缺基址、时钟守卫没过 `STATUS_DEVICE_NOT_READY`；HPD 低 `STATUS_DEVICE_NOT_CONNECTED`；传输失败 `STATUS_IO_DEVICE_ERROR` |
| IRQL | PASSIVE |
| 锁 | 传输全程持本口的 `Disp->Ddc.DdcLock[Port]`，本函数不拿 `Disp->Lock`：点亮与换模式持 `Disp->Lock` 调进来，每秒的守护读只持 DDC 锁 |
| `Info` | 可以为空。非空时失败由调用方定级并写行：入口不写 `E` 行、不置"写过 `E`"的位，把归类、原因、寄存器号、取值、超时与 NACK 的笔数写进 `*Info`（没有失败时归类是 `RKG_DISP_DDC_FAIL_NONE`），`HdmiTestMask` 的 bit10 打开时另写一行 `D`；访问序列与返回值不变。每原因的次数照加，只有本口时钟关着（`STATUS_DEVICE_POWERED_OFF`）与进传输之前 HPD 低（`STATUS_DEVICE_NOT_CONNECTED`）不加。只有每秒的 SCDC 守护传 `Info`。`RkgDispDdcScdcWriteEx` 的 `Info` 相同 |
| 日志 | 成功不写；失败一行 `E` 加 `GpuLogPersist`，写端口、SCDC 寄存器号、请求的字节数与原因，同一原因每口只写第一次；端口号越界那一行不经去重。`Info` 非空时不写这一行 |
| 前提 | 两个口都先过 `CMU_STATUS` 守卫，再查 HPD；端口 0 还要 `Port0ScdcWatch` 非 0 |

## RkgDispDdcScdcWrite

| 项 | 内容 |
|---|---|
| 原型 | `NTSTATUS RkgDispDdcScdcWrite(PRKG_DISP Disp, ULONG Port, ULONG Reg, ULONG Val)` |
| 作用 | 往显示器的 SCDC 写一个字节：`0xFC` 放值、`0xF4` 写从机 `0x54`、寄存器号与 `FM_WRITE`，等完成位或 NACK 位 |
| 入参 | `Reg` 不大于 `0xFF`；`Val` 不大于 `0xFF`；端口与开关的检查同 `RkgDispDdcScdcRead` |
| 返回 | 同 `RkgDispDdcScdcRead`。端口 0 的访问白名单里没有 `0xFC`，写它返回 `STATUS_IO_DEVICE_ERROR` 并写原因 |
| IRQL | PASSIVE |
| 锁 | 同 `RkgDispDdcScdcRead` |
| 日志 | 同 `RkgDispDdcScdcRead`，失败行里写的是要写的值 |

## RkgDispCalcDdcIctrl0

| 项 | 内容 |
|---|---|
| 原型 | `uint32_t RkgDispCalcDdcIctrl0(uint32_t Old, uint32_t Slave7, uint32_t Reg, uint32_t Op)` |
| 作用 | 合出 `I2CM_INTERFACE_CONTROL0`（`0xF4`）一笔传输要写的整字值：从机地址进 bit 11～5、字节地址进 bit 19～12、操作位进 bit 4～1，bit 19～1 之外的位沿用 `Old` |
| 入参 | `Old` 是本机刚读到的 `0xF4` 整字值；`Slave7` 只取 7 位、`Reg` 只取 8 位、`Op` 只取 bit 4～1，越界部分丢掉 |
| 返回 | 整字写回 `0xF4` 用的值 |
| 调用方 | `driver/dispout_ddc.c` 的写一个字节；主机单测 D57 组 |

## RkgDispPort0EdidReadOnce

| 项 | 内容 |
|---|---|
| 原型 | `NTSTATUS RkgDispPort0EdidReadOnce(PRKG_DISP Disp, PCSTR Where)` |
| 作用 | 第一个口的 EDID 每次接上只读一次：缓存空、`Port0EdidTried` 为 0 时置位并经 `RkgDispDdcReadEdid` 读一次，开关 `FirstPortModeset` 为 0 时不读 |
| 调用方 | 子设备 0 的描述符查询与目标 0 的模式表重建；调用在 `Disp->Lock` 之外 |

## 结果码

| 值 | 名字 | 含义 |
|---|---|---|
| 0 | `RKG_DISP_EDID_OK` | 通过 |
| 1 | `RKG_DISP_EDID_SHORT` | 长度不足，或声明了扩展块但缓冲区装不下 |
| 2 | `RKG_DISP_EDID_BAD_HEADER` | 基础块头 8 字节不匹配 |
| 3 | `RKG_DISP_EDID_BAD_CHECKSUM` | 某块 128 字节和按 256 取模不为 0 |
| 4 | `RKG_DISP_EDID_BAD_EXT_COUNT` | 扩展块数超过 7 块 |
| 5 | `RKG_DISP_EDID_BAD_PARAM` | 空指针、`Modes` 为 NULL 但 `MaxModes` 非 0、`RkgDispEdidParseEx` 的 `Lim` 为空等调用方错误 |

## 常量与规模上限

| 常量 | 值 | 用处 |
|---|---|---|
| `RKG_DISP_EDID_BLOCK_SIZE` | 128 | 一个 EDID 块的字节数 |
| `RKG_DISP_EDID_MAX_BLOCKS` | 8 | 基础块加 7 个扩展块 |
| `RKG_DISP_EDID_MAX_MODES` | 32 | 单次解析收集与输出的模式上限 |
| `RKG_DISP_EDID_CLOCK_LIMIT_KHZ` | 297000 | 主机单测按固定上限解析时的像素时钟上限（kHz），4K30；驱动不用它 |
| `RKG_DISP_EDID_LINK_DEFAULT_KHZ` | 340000 | 没有能力块时的链路上限：HDMI 1.4 的 TMDS 字符率上限 |
| `RKG_DISP_EDID_SOURCE_MAX_KHZ` | 600000 | 源端最大字符率：HDMI 2.0 的 TMDS 上限，也是 VOP2 每个视频端口的上限 |
| `RKG_DISP_EDID_PORT_MAX_HACTIVE` | 4096 | VP1 与 VP2 的最大有效宽（像素） |
| `RKG_DISP_EDID_PORT_MAX_VACTIVE` | 2304 | VP1 与 VP2 的最大有效高（像素） |
| `RKG_DISP_EDID_MAX` | 512 | 目标的 EDID 缓存字节数 |
| `RKG_DISP_DDC_MAX_BLOCKS` | 4 | 缓存放得下的块数（512 / 128） |
| `RKG_DISP_DDC_BUDGET_MS` | 2000 | 一次读的总时限 |
| `RKG_DISP_DDC_BLOCK_TRIES` | 4 | 每块最多尝试次数（首读加至多 3 次重读） |
| `RKG_DISP_DDC_SCDC_ADDR` | `0x54` | 显示器 SCDC 的 7 位 I2C 地址 |
| `RKG_DISP_DDC_SCDC_MAX_BYTES` | 8 | SCDC 一次最多读几个字节 |

## 注册表开关

本模块不读注册表；读不读由调用方决定。两个开关由别的模块读进字段，本模块只看字段：

| 名称 | 取值 | 缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `FirstPortModeset` | 0 / 1 | 1 | 启动设备时 | 为 0 时端口 0 的 EDID 读取与 SCDC 读写一律拒绝 |
| `Port0ScdcWatch` | 0 / 1 | 1 | 启动设备时 | 为 0 时端口 0 的 SCDC 事务被拒；读 EDID 不受它影响 |
| `HdmiMaxPixelKhz` | 25000～600000 | 600000 | 启动设备时 | 调用方把它夹好，作为 `RkgDispEdidParseEx` 的 `MaxClockKhz` |

## 日志行

前缀 `disp.ddc:`。全部是英文，`I`、`W` 与 `E` 三级：读 EDID 用 `I` 与 `W`，SCDC 的失败行用 `E`。

| 日志行 | 含义 |
|---|---|
| `disp.ddc: read: port …` | 开始读：端口、HDMI 基址、映射长度、缓存块数 |
| `disp.ddc: ddc pre:` / `disp.ddc: ddc post:` | I2CM 的寄存器读数（读前、读后）、耗时、超时与 NACK 计数、字节重试数 |
| `disp.ddc: block N ok (try T, M ms)` | 第 N 块读成功 |
| `disp.ddc: block N try T checksum or header bad, re-reading` | 某块校验不过，正在重读 |
| `disp.ddc: block 0 reports E extension block(s): reading B block(s) only …` | 声明的块数超过缓存，已截断 |
| `disp.ddc: read failed at block N byte M: …` | 读失败的原因与位置；缓存不动 |
| `disp.ddc: read: N byte(s) read but the checksum does not hold` | 读到了字节但整份校验不过；缓存不动 |
| `disp.ddc: edid checksum …` / `edid monitor …` / `edid mode N:` | 解析摘要：校验结果、厂商与名称、范围限制、逐个模式、首选模式 |
| `disp.ddc: edid 0NN: …` | 读到的字节的十六进制转储，每行 16 字节 |
| `disp.ddc: read: port 0 refused …` | 端口 0 被拒绝（`FirstPortModeset` 为 0、没有时钟、端口表缺基址） |
| `disp.ddc:  port 0 offset 0xNNN: write offset refused: <名字> (access check #N)` | 端口 0 的访问白名单拒掉这一笔；同一偏移只写一行，次数在括号里累加 |
| `disp.ddc: read: N byte(s) into target P cache, edid valid` | 已写进 `Tgt[P]` 的缓存 |
| `disp.ddc: scdc read/write: port N offset 0xNN count 0xV failed: <原因> (first time for this port and reason)` | SCDC 的传输失败：端口、寄存器号、请求的字节数或值与原因都写出来；同一原因每口只写这一行；每秒守护的失败由守护写（`disp.hpd: scdc watch port N: …`），不写这一行 |
| `disp.ddc: scdc read/write: port N offset 0xNN … refused: cmu_status 0x… has clock off bits 0x… (0 = on), …` | 时钟守卫没过：本口一个高位偏移都不访问 |
| `disp.ddc: scdc read/write: port 0 refused (FirstPortModeset …, hdmi0 is not touched)` | 开关为 0 时第一个口的 SCDC 调用被拒 |
| `disp.ddc: scdc read/write: port N is not a display port` | SCDC 的两个入口收到不是显示端口的端口号：返回 `STATUS_INVALID_PARAMETER`，不经去重 |

SCDC 的两个入口成功时不写日志：每秒一次的守护读三个寄存器，每次成功写一行会把内核日志刷满。`RkgDispDdcAccess` 的端口 0 拒绝行以 `disp.ddc:` 开头后有一个空格。

`disp.child:` 下另有两行与读取的入口有关：`edid: uid 0 (hdmi0) refused (FirstPortModeset N, no ddc read)` 与 `edid: uid N is not reported (PortMask 0x…)`。

## 计数器

本模块自己不计量；超时与 NACK 的次数只出现在 `disp.ddc: ddc post:` 一行里。显示上下文里有两组按口的 SCDC 失败记录，供诊断与停止设备读：

| 字段 | 含义 |
|---|---|
| `Disp->Ddc.DdcScdcFailSeen[Port]` | 位图，位为 `1 << RKG_DISP_DDC_FAIL_*`：这一位已经置起时，同一口的同一原因不再写日志 |
| `Disp->Ddc.DdcScdcFailCount[Port][Why]` | 这一口这一原因失败的总次数，每次失败都加一，与日志是否写无关 |

两个计数不加锁：改它们的两小段在 DDC 锁之外，而守护的那一次读只持 DDC 锁、不持 `Disp->Lock`，与持 `Disp->Lock` 的点亮序列可以并发。它们是尽力计数：最坏是同一原因多写或少写一行日志、总次数不准，不影响正确性。

八个原因码 `RKG_DISP_DDC_FAIL_*`：时钟守卫、HPD、总时限、单字节重试到顶、白名单拒掉、窗口没映射上、参数不合格、本口不可读。
