# EDID 读取与解析的设计

本文件写 EDID 的校验、解析、模式收集、能力块与链路上限、I2CM 传输、缓存与显示器 SCDC 的工作原理。寄存器与时间约束见 [platform.md](platform.md)。

## 概述

解析的输入是一段 EDID 原始字节、长度与一组上限，输出是 `RKG_DISP_EDID_INFO`（厂商、名称、范围限制、能力块与链路上限）与一张 `RKG_DISP_EDID_MODE` 模式表。全过程只读输入、只写输出，不用堆、不取锁、不写日志。

读取的输入是一个端口号，输出是 `Tgt[].Edid`、`Tgt[].EdidLen`、`Tgt[].EdidValid`。读取先经 I2CM 把字节取回来，再交给校验与解析，因此分在两个文件：`dispout_ddc.c` 管硬件，`dispout_edid.c` 管字节。

## DSP-MON-EDID-CHK 校验与基础块

### 触发条件

当 DDC 读完一块或整份 EDID 到手时，校验函数按块核对。

### 流程

1. 入参指针非空、长度至少 128 字节，否则返回 `BAD_PARAM` 或 `SHORT`。
2. 基础块头 8 字节必须是 `00 FF FF FF FF FF FF 00`，否则返回 `BAD_HEADER`。
3. 总块数为字节 126 加 1。超过 8 块返回 `BAD_EXT_COUNT`；缓冲区装不下声明的块数返回 `SHORT`。
4. 每块 128 字节的和按 256 取模必须为 0，否则返回 `BAD_CHECKSUM`。逐块判调用 `RkgDispEdidBlockOk`，与 DDC 读一块判一块是同一段代码。

单块校验只核自己那一块：块 0 另核头 8 字节，其它块只核校验和。DDC 读完一块就能决定重读，不必等整份读完。

基础块字节 8～19 给出厂商 ID、产品码、序列号与生产日期，18、19 是 EDID 版本。字节 20 的 bit7 是数字输入；修订号为 4 及以上且字节 20 的 bit7 为 1 时，字节 20 的 bit6:4 是位深码（1～6 对应 6、8、10、12、14、16 位，0 未定义、7 是保留值），字节 24 的 bit3 与 bit4 是 YCbCr 4:4:4 与 4:2:2 的支持位。这三项记进 `DigitalBpc`、`Edid14Ycbcr444`、`Edid14Ycbcr422`；修订号小于 4 或模拟输入时三项写 0，位深码为 0 或 7 时 `DigitalBpc` 写 0。取法照 Linux 的 `update_display_info` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6835-6879]。字节 54 起是 4 个 18 字节描述符：字节 0 与 1 都为 0 时是显示描述符，否则是 DTD。显示描述符只读两种：`0xFC` 名称（最多 13 个字符，遇到 `0x0A` 或 `0x00` 结束，去掉尾部空格）与 `0xFD` 范围限制（垂直与水平频率范围，最大像素时钟按字节 9 乘 10 MHz）。`0x10` 哑描述符、`0xFE` 等其它描述符忽略。

范围描述符的三个字节另按原值记下：基础块字节 24 记进 `Features`，范围描述符字节 4 与字节 10 记进 `RangeOffsets`、`RangeFlags`。`Features` 的 bit0 是"支持连续频率"，`RangeOffsets` 的 bit0、bit1 是最低与最高频率的 +255 偏移位，`RangeFlags` 为 `0x01` 时范围描述符"只给范围"。可变刷新率的判定读这三项，见[可变刷新率的设计](../../scanout/vrr/design.md#DSP-SCAN-VRR-CAP%20链路能力与上报)。HDMI Forum VSDB 的 VRRmin（载荷字节 9 的 `[5:0]`）与 VRRmax（字节 9 的 `[7:6]` 与字节 10）另记 `HfVrrMin`、`HfVrrMax`，只写日志。

### 并发与加锁

- IRQL：任意。
- 持有的锁：无。
- 只用栈上的局部量，没有全局可变状态。

## DSP-MON-EDID-MODE 模式收集与排序

### 触发条件

当整份 EDID 通过校验、链路上限也已计算时，收集基础块与 CTA 块的模式。

### 流程

1. 基础块的 DTD 与 CTA 块内的 DTD、视频数据块里的 SVD 各自转成 `RKG_DISP_EDID_MODE`。开关 `SetTimings` 为 1 时，Y420VDB 里的 VIC 也各转成一条模式（只支持 4:2:0）。
2. 依次过滤 DTD 合法性（时钟为 0、超过上限、立体声编码）、DTD 合理性（有效区小于 64、同步脉宽为 0、宽高超过上限）与 VIC 查表结果。隔行 DTD 按 CEA 隔行表换算成整帧值后收下，见本节末段。只支持 4:2:0 的模式另按 4:2:0 的字符率与链路上限过滤（见下一节）。
3. 按完整时间参数去重：时钟与八个 h/v 边界、两个极性全相同才视为重复。合并时 `Vic` 取最小非零，`Native` 只增不减。
4. 选首选模式：第一个有效 DTD、第一个 native SVD、第一个 SVD，至多一个。
5. 稳定插入排序：首选置顶，其次面积降序，再按刷新率降序。

VIC 表有 91 档逐行模式与 9 档隔行模式，逐行时钟最高 594 000 kHz，数值逐档取自 Linux 的 `edid_cea_modes_1` [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c]，含 VIC 91、92（2560×1080@100/120）与 108～116（48 Hz 各档）。隔行的九项是 5、10、11、20、25、26、39、40、46；10、11、25、26 是 2880 宽的像素重复格式，查表之后按隔行的 1440 与 2880 宽丢掉。不收的是字符率高于 600 MHz 的 VIC 117 起各档与宽度超过视频端口上限的 5120×2160 档。表里没有的 VIC 跳过；查到的模式再过一遍时钟与宽高上限。需要像素重复的 VIC 8、9、23、24 不收，结构里没有重复标记。

隔行 DTD 的换算照 Linux `drm_mode_do_interlace_quirk`：标志位 bit7 置位时标记隔行；有效宽高等于 CEA 隔行表某项的（宽，整帧高的一半）时纵向四值乘 2、总行数再或 1，否则纵向值不变。表有七项：1920×1080、720×480、1440×480、2880×480、720×576、1440×576、2880×576。立体位仍拒绝。HDMI VSDB 的 3D 字段、逐条 `Fp3d` 与显示器级 `Stereo3d` 在解析时确定，规则见[立体 3D](../../topology/stereo/design.md)；它与这里的同步编码位无关。隔行模式的纵向四值一律存整帧值，隔行位参与模式比较与去重；隔行的细节见[隔行输出的设计](../../topology/interlace/design.md)（`DSP-TOP-ILACE`）。

`RKG_DISP_EDID_MODE` 用 DRM 的 h/v 六元组：`HSyncStart` 为有效宽加前肩，`HSyncEnd` 为 `HSyncStart` 加脉宽，`HTotal` 为有效宽加消隐，垂直方向同名。下游计算后肩、计算消隐都从这三个数相减得到，因此不变量 `display ≤ sync_start < sync_end ≤ total` 由本模块保证。

极性按 DTD 字节 17：bit 1 为水平正极性，bit 2 为垂直正极性；VIC 表里两个极性按 CTA-861 逐档写死。

### 并发与加锁

- IRQL：任意。
- 持有的锁：无。
- 模式收集表放栈上，32 项，连收集状态共约 1.1 KB。

## DSP-MON-EDID-CAP 能力块与链路上限

### 触发条件

当整份 EDID 通过校验后，先扫描每个 CTA-861 扩展块的数据块集合，再收模式。

### 流程

1. 识别 HDMI VSDB（标签 3、OUI `03 0C 00`、载荷至少 5 字节）、HF-VSDB（标签 3、OUI `D8 5D C4`）、HF-SCDB（标签 7、扩展标签 `0x79`）、Y420VDB（标签 7、扩展标签 `0x0E`）与 Y420CMDB（标签 7、扩展标签 `0x0F`）。
2. HDMI VSDB 的字节 6 记深色能力位：bit4、bit5、bit6 为 DC_30BIT、DC_36BIT、DC_48BIT，bit3 为 DC_Y444。论坛块的字节 7 的 bit0～bit2 记 4:2:0 的深色位：DC_30bit_420（10 位）、DC_36bit_420（12 位）、DC_48bit_420（16 位）。多条 VSDB 的深色位按或合并。
3. 论坛块取字符率最大的那条，字符率相同时保留先扫描到的那条；`SCDC_Present`（字节 6 bit7）与“340 MHz 以下也要扰码”（bit3）按或合并。
4. 色度块、HDR 静态元数据块与视频能力数据块也在这一遍记进 `Info`：色度块的声明字节（多条按位或）；HDR 静态元数据块的传递特性、是否声明静态元数据类型 1、亮度码个数与三个亮度码（多条取最后一条，与 Linux `drm_parse_hdr_metadata_block` 相同）；视频能力数据块的 QS 与 QY。
5. 视频数据块与 Y420VDB 的 SVD 原字节按在 EDID 里出现的先后记成一张表，每项注明是否出自 Y420VDB，每个块记下自己那一段的终点。CTA 数据块只在这一处迭代（Linux 同样只用一个迭代器 `cea_db_iter` 走数据块 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:4996-5002]）：色度覆盖（`RkgDispEdidColorimetryOf`）取 `Info`，收模式（`RkgDispEdidParseCtaBlock`）按块读这张表收 SVD，再收块内 DTD，不读数据块头。表的容量按最坏情形取（7 个扩展块、每块 123 个字节的数据块区、每字节一个 SVD，共 861 项），不会截断。
6. 记 4:2:0 的能力：Y420VDB 列出的 VIC 记成“只支持 4:2:0”的位图；Y420CMDB 的位图按视频数据块里 SVD 的顺序排（Y420VDB 的项不计序号），扫完所有 CTA 块后按 VIC 换成“也能 4:2:0”的位图。Y420CMDB 的位图长度为 0 时表示前 64 个视频数据块 SVD 都支持 4:2:0（Linux 记成全 1 的 64 位图 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5315-5326]）。两张位图各 128 位，位号是 VIC。SVD 为 0（或换不出 VIC）在视频数据块的顺序里也占一格，位图的下标才与 SVD 的序号对齐 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6063-6069]。
7. 按三条规则计算 `LinkMaxKhz` 与来源 `LinkWhy`。链路上限只看显示器的能力块，与 Linux 的 `max_tmds_clock` 同口径 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:6284-6290]，与收模式的上限、开关 `SetTimings` 无关：

| 顺序 | 条件 | 链路上限 | `LinkWhy` |
|---|---|---|---|
| 1 | 没有 EDID，或没有 HDMI VSDB 与论坛块 | 340 000 kHz | `NO_CAP` |
| 2 | HDMI VSDB 声明了最大 TMDS 时钟 | min(声明值, 340 000) kHz | `VSDB` |
| 3 | 论坛块有 `SCDC_Present`，且 min(声明的字符率, 600 000) 高于第 2 条的结果 | min(声明的字符率, 600 000) kHz | `FORUM` |
| 3' | 论坛块没有 `SCDC_Present`，且 340 000 kHz 高于第 2 条的结果 | 340 000 kHz | `FORUM_NO_SCDC` |

论坛块的两条都先计算候选上限，候选值高于第 2 条的结果时才覆盖。例：VSDB 声明 300 MHz、论坛块声明 200 MHz 的显示器，上限仍是 300 000 kHz、来源仍是 `VSDB`。字符率为 0 或个位数 MHz 这类缺值不另作处理。

第 3 条的 600 000 kHz 是 HDMI 2.0 的 TMDS 上限，也是 VOP2 每个视频端口的上限；再高要 HDMI 2.1 的 FRL 链路，本项目不实施。

Y420VDB 列出的高码率档只能以 4:2:0 传输；"只能 4:2:0"由收模式的过滤处理，不压链路上限。

收模式按 `RKG_DISP_EDID_LIMITS` 过滤，4:2:0 的两类模式按 4:2:0 的字符率（像素时钟的一半，8 位）判，像素时钟上限取 min(`MaxClockKhz`, 链路上限 × 2)：

- 只支持 4:2:0（Y420VDB 列出的 VIC）：`Y420` = 1 时按 4:2:0 判，`Y420` = 0 时一律不进表。例如 SAMZHE 的 4K60（594 MHz）在 300 MHz 的链路上可以出，因为 4:2:0 8 位的字符率是 297 MHz。
- 也能 4:2:0（Y420CMDB 声明的 VIC）：先按 RGB 判；RGB 超出时 `Y420` = 1 再按 4:2:0 判，放得下就进表。做法与 `drm_hdmi_connector_mode_valid` 对 `drm_mode_is_420_also` 的模式相同 [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/display/drm_hdmi_state_helper.c:941-965]。这类模式上报给系统的线路格式由 `RkgDispCalcWireFormat` 定（见 [YCbCr 线路格式](../../hdr/wire-format/design.md)）。

上限的唯一构造是纯函数 `RkgDispEdidLimitsFor(HdmiMaxPixelKhz, SetTimings)`：像素时钟取回退开关与源端 600 000 kHz 的小者（PHY 的像素上限同为 600 000 kHz，驱动侧有编译期断言），宽高 4096×2304，与链路上限取小，`SetTimings` 非 0 时 `Y420` = 1。写缓存时的解析、模式表日志与类型 19 的位深并集都用它。

深色位只记进 `Info`，本模块不按它过滤模式：输出位深由颜色模块的策略函数按这些位、模式码率与链路上限判。“340 MHz 以下也要扰码”只记进 `Info->HfLte340Scramble`，扰码是点亮序列的事。4:2:0 的深色位由目标模式的线路格式位使用（见 [YCbCr 线路格式](../../hdr/wire-format/design.md)）。

### 并发与加锁

- IRQL：任意。
- 持有的锁：无。

## DSP-MON-EDID-XFER I2CM 传输

I2CM 分初始化与事务两层，做法按厂商驱动的 `dw_hdmi_i2c_init`、`dw_hdmi_i2c_read`、`dw_hdmi_i2c_write` 与 `dw_hdmi_i2c_xfer` [参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1085-1121][参考: ext-src/rockchip-bsp-hdmi-qp/dw-hdmi-qp.c:1137-1340]。读 EDID、读写 SCDC 与 HDCP 端口探测共用同一套准备与收尾（`RkgDispDdcXferStart`、`RkgDispDdcXferStop`）。

### 触发条件

当读 EDID、读写显示器 SCDC 或探测 HDCP 端口时，入口按端口准备 I2CM。

### 流程

1. 拒绝不合格的调用：上下文为空、端口越界、`GpuDisplay` 为 0、端口表没有 HDMI 基址。端口 0 另要 `FirstPortModeset` 非 0（SCDC 另有 `Port0ScdcWatch` 例外）。
2. 映射本口 HDMI 控制器的 `0x0000-0x3FFF` 与 `SYS_GRF` 一页。
3. 拿本口的 DDC 锁，再过时钟守卫：读 `CMU_STATUS`。读 EDID 只要求链路时钟（LINKQP）开着；SCDC 与 HDCP 探测要求三路全开。不满足就放锁、解映射、返回 `STATUS_DEVICE_POWERED_OFF`，不访问 `0xB0` 以上的任何偏移。守卫在锁里查：PHY 写锁相环、lane 或关断与控制器配置在动寄存器之前也拿这把锁（`RkgDispDdcLinkHold`），守卫放行之后到事务做完，本口链路时钟不会被关。
4. HPD 低就放锁、返回 `STATUS_DEVICE_NOT_CONNECTED`。
5. 放开 `OP_DONE` 与 `NACK` 两位中断（厂商驱动每次传输同样放开，结束不恢复）。
6. 本口"已初始化"标记 `Disp->Ddc.DdcI2cmReady[Port]` 为 0 时做初始化：软复位、写 `I2CM_SM_SCL_CONFIG0`（`0x0E0`）= `0x085F085F`、清 `FM_EN`、清完成与 NACK；过程中没有一笔被拒或失败才置 1，否则保持 0，下一次事务再做。端口 0 的 `0x0E0` 不在 hdmi0 的访问白名单里，不写，沿用固件留下的时序，第一次跳过时写一行原因。
7. 软复位之后先读一笔本次事务从机上的只读寄存器并丢掉，等 1 ms 再清完成位（EDID 读 `0x50` 的 `0x00`、SCDC 读 `0x54` 的 `0x01`、HDCP 读 `0x3A` 的 `0x40`）。原因：软复位之后的第一笔在数据进 `RDDATA` 之前就报完成，读到上一次 DDC 读剩下的字节（开发板实测，见 [platform.md › SCL 时序与总线恢复](platform.md#SCL%20时序与总线恢复)）。参考没有这一笔。
8. 逐字节传输：写从机与字节地址、触发、等完成（前 2 ms 每 50 µs 忙等一次，之后每次睡 1 ms 再读，满 20 ms 判超时，见 [platform.md › 时间约束](platform.md#时间约束)）。只有超时或 NACK 之后才软复位并重试，软复位之后同样丢弃一笔；NACK 之后另等 10 ms。每读一个字节前查一次 HPD；位按端口取，端口 0 是 `SYS_GRF` `+0x384` 的 bit16，第二个口是 bit24。
9. 收尾：改过段指针时恢复原值，清操作位，放锁、解映射。

事务开头与每笔之后的动作由纯函数 `RkgDispCalcDdcStartActs`、`RkgDispCalcDdcByteActs` 给出，等完成位的每一步由 `RkgDispCalcDdcWaitStep` 给出，"已初始化"标记的新值由 `RkgDispCalcDdcReadyNext` 给出，SCL 计数由 `RkgDispCalcDdcSclConfig` 算（计数 = 时长 × 参考时钟 ÷ 10^9，参考时钟 428 571 429 Hz、高低各 5000 ns）。

"已初始化"标记在以下时刻清 0（`RkgDispDdcI2cmInvalidate`，不访问寄存器）：驱动加载（初值 0）、控制器配置（点亮、换模式与电源恢复都经过它）、PHY 写锁相环、lane 或关断、DDC/CI 事务把引脚切回 HDMI 功能之后。标记的读、置 1 与清 0 都在本口的 DDC 锁里，清除不会落在事务"读到 0"与"初始化后置 1"之间而丢失。

一次传输只读一个字节：`I2CM_NBYTES` 非 0 时完成位会提前报，读到的是错值。

端口 0 的每一笔读写都先过访问白名单，被拒的一笔把整次事务判失败；白名单与判据见[第一个口的模式切换 › hdmi0 控制器的访问守卫](../../hdmi/port0-mode-switch/design.md#DSP-HDMI-P0SW-ACC%20hdmi0%20的访问守卫与%20SCDC)。

### 并发与加锁

- IRQL：PASSIVE（等 I2C、`KeDelayExecutionThread`）。
- 持有的锁：本口的 `Disp->Ddc.DdcLock[Port]`，一次事务从时钟守卫到收尾独占。PHY 写锁相环、lane 或关断（`dispout_hdptx.c`）与控制器配置（`RkgDispHdmiQpCtrlConfig`）在写寄存器期间也持这把锁，与事务串行：进行中的事务先做完，新事务等它们写完再查时钟守卫。
- 锁序：持 `Disp->Lock` 时可以拿 DDC 锁；持 DDC 锁时不许拿 `Disp->Lock`。

## DSP-MON-EDID-READ 读 EDID 与缓存

### 触发条件

当子设备的描述符查询遇到空缓存、第二个口点亮之后、第二个口关着时插回（上报连接之前，只让 PHY1 锁相、不点亮，见[热插拔的设计](../hotplug/design.md)的“口关着时插回先读 EDID”）、目标 0 的模式表重建或第一个口接上（经 `RkgDispPort0EdidRead`，见[热插拔的设计](../hotplug/design.md)的“接上时口关着先锁相再读 EDID”）时调用。

### 第一个口的两种读法

第一个口有两种读法（直接读按原因分两行），都不点亮、不出信号：

| 读法 | 何时 | 做法 |
|---|---|---|
| 直接读 | 口在出图（VP2 由本层点亮着，含显示器上电成功之后的补读） | 三路时钟开着，直接走下面的流程，时钟守卫仍然放行 |
| 直接读（固件点亮） | 开机后换模式之前、第一个口由固件点亮着：快照有效、快照时钟非 0、`Port0PhyTouched` 为 0、没有关停，且读一次 `CMU_STATUS` 确认 LINKQP 时钟开着（固件点亮时 `0x00000255`，开发板实测） | 直接走下面的流程，PHY0 一笔不写；读失败也不退回锁相（锁相的收尾会关掉固件的输出），缓存留空 |
| 锁相后读 | 口关着（VP2 待机、PHY0 在复位中、快照有效）：热插拔接上的那一步 | 先核对一次性准备（只读），PHY0 按 1080p60 8 位锁相给出链路时钟（板上锁相前 `CMU_STATUS` `0x0000026a` 读被拒、锁相后 `0x0000024a` 可读，开发板实测），再走下面的流程；读完 PHY0 三个复位置位。锁相之前置 `Port0PhyTouched`，之后的写回按快照时钟重走 PHY0 |

锁相那一支的入口是 `RkgDispPort0EdidRead`：计划判（direct / phy lock / refused）是 `dispout_calc.c` 的纯函数 `RkgDispCalcPort0EdidReadPlan`，次序为本层点亮、固件点亮、口关着、其余拒绝（固件点亮的取法见 [热插拔 › design.md](../hotplug/design.md#接上时口由固件点亮着直接读%20EDID)），既不亮也不关（点亮序列做了一半，锁相会打断它）与快照无效（写回按快照时钟重走不了 PHY0）都不读。端口 0 的 GRF 复用与 TX_ON 归固件与 Windows 的 GPIO 驱动，那两步只核对、一笔不写；VP2、图层与控制器的配置寄存器一笔不写。

### 流程

1. 做完 I2CM 的准备与时钟守卫（上一节，读 EDID 只要求链路时钟）。
2. 逐块读：每块 128 字节，读完用 `RkgDispEdidBlockOk` 判一次，坏块重读至多 3 次（每块最多尝试 4 次）；第 0 块读成功后按它的扩展块数字节定总块数。
3. 收尾（上一节第 9 步），记一行收尾状态，放掉 DDC 锁。
4. 成功时按 `RkgDispEdidLimitsFor` 的上限解析一次（`RkgDispEdidParseEx`），把字节、解析结果与有效位一起写进 `Tgt[Port]`：`Edid`、`EdidLen`、`EdidValid`、`EdidInfo`（含基本块字节 25～34 的色度坐标 `Chroma`）、模式列表 `EdidModes`/`EdidModeCount`、`EdidInfoValid`，缓存序号 `EdidSeq` 加 1。写缓存只在这一小段持 `Disp->Lock`。读侧取 `EdidInfo`，不再各自解析。校验或解析不通过时缓存不动。测试开关 `EdidTestPort1` 的替换同样一起换这几格；第二个口拔掉清缓存时 `EdidInfoValid` 与 `EdidModeCount` 一并清 0。

`Tgt[].Edid` 只有 512 字节，等于 4 块；解析器允许 8 块。两者不一致，读取按缓存截断：第 0 块声明超过 4 块时只读 4 块，记一行 `W` 说明声明了几块、读了几块；截断后把块 0 的扩展块数字节改成实际块数减 1，并把差值补到块 0 的校验和字节上。不这么做时缓存里的 EDID 声明 7 个扩展块却只有 3 个，整份校验会返回 `SHORT`，缓存永远无效，系统也会当它缺块。

DDC 失败（超时、NACK、HPD 掉了、超过 2 s、端口 0 的偏移被白名单拒掉）或校验不通过时，只记日志，不动缓存：已有的好 EDID 不会因为一次拔线重读被清掉。块与字节的定位写进日志，部分读成功也把读到的字节按十六进制写出。读到的模式只进日志，不填 `Tgt[].Mode` 与 `ModeCount`。

### 并发与加锁

- IRQL：PASSIVE。
- 读的过程本身不拿 `Disp->Lock`，只在写 `Tgt[]` 时短暂持锁。
- 第二个口的读 EDID 都由调用方持着 `Disp->Lock`：接上、启动与被忽略的 HPD 脉冲之后的重读经 `RkgDispPort1EdidRead`（口亮着直接读；口关着先让 PHY1 锁相，读完撤回），点亮序列（`RkgDispModeProgram`）在序列内读。持锁挡住提交在读到一半时关 PHY；代价是一次读（最多 2 s）期间提交等着。
- 第一个口经 `RkgDispPort0EdidRead` 的两处（热插拔接上的处置、显示器上电之后的补读；上电那一路在调用方持有的 `Disp->Lock` 里读）全程持 `Disp->Lock`，锁序与第二个口相同；描述符查询与模式表重建的补读（`RkgDispPort0EdidReadOnce`）仍在 `Disp->Lock` 之外读。
- 持 `Disp->Lock` 读时锁序仍是先 `Disp->Lock` 后 DDC 锁；写缓存再拿一次 `Disp->Lock` 是同一线程重入 KMUTEX，允许。
- 从准备到收尾持本口的 `Disp->Ddc.DdcLock[Port]`，写缓存在放掉它之后。

## DSP-MON-EDID-SCDC 显示器的 SCDC

### 触发条件

当 HDMI 控制器设置扰码、热插拔线程每秒守护或链路查询要读显示器状态时调用。

### 流程

1. 不合格的检查同读 EDID：端口越界、`FirstPortModeset` 为 0 的端口 0、`GpuDisplay` 为 0、端口表没有 HDMI 基址；另加本入口特有的两条：寄存器号与值要装进一个字节，读的字节数要在 1～8 且不与 `0xFF` 相加越界。端口号先判，越界时写一行原因。
2. 映射本口控制器的 `0x0000-0x3FFF` 与 `SYS_GRF` 一页。
3. 拿本口的 DDC 锁，两个口都过 `CMU_STATUS` 守卫，要求三路时钟全开：守护随时可能在没点亮的口上调 SCDC。
4. HPD 低就放锁、返回 `STATUS_DEVICE_NOT_CONNECTED`。
5. 准备、一个或几个字节级传输与收尾同 [I2CM 传输](#DSP-MON-EDID-XFER%20I2CM%20传输)。

段指针这一趟没动过，因此收尾不写 `I2CM_INTERFACE_CONTROL1`。端口 0 写 SCDC 用到的 `0xFC`、`0xF4`、`0x3020`、`0x3028` 都在 hdmi0 的访问白名单里。

失败行写端口、SCDC 寄存器号、请求的字段与取值和原因；同一原因每口只写第一行，之后只计数。成功不写日志：每秒一次的守护调用这一对入口。

### 并发与加锁

- IRQL：PASSIVE。
- 传输全程持本口的 `Disp->Ddc.DdcLock[Port]`；本函数不拿 `Disp->Lock`，点亮与换模式持着 `Disp->Lock` 调进来。
- 失败去重用的两个计数在 DDC 锁之外改，是不加锁的尽力计数：只影响日志去重与计数，不影响正确性。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 范围描述符的三个字节按原值记下 | 可变刷新率的判定与日志都要原始值：版本、特征字节的连续频率位、范围描述符的标志与 +255 偏移；解析处只填一次，判定不必再读 EDID | 判定时回头读 EDID 的字节 | `driver/dispout_edid.h` 的 `Features`、`RangeOffsets`、`RangeFlags` |
| 上限由调用方传，本模块不猜 | 时钟上限同时取决于回退开关与 PHY 的像素上限，两处都在别的模块 | 把 600 MHz 写死在解析器里 | 维护者决定 |
| 先走一遍 CTA 数据块、计算链路上限，再按记下的 SVD 收模式 | 首选模式常就是要被滤掉的那条 4K60；先收再过滤会让“首选落到下一个 DTD”的规则失效 | 解析完再过滤 | `driver/dispout_edid.c` 的 `RkgDispEdidParseEx` |
| 旧入口保留、输出逐字节不变，另加收上限参数的新入口 | 每张单都能单独编译、单独验，现有行为不动 | 一张单里同时改解析和调用方 | 维护者决定 |
| 论坛块的候选上限高于 VSDB 的结果时才覆盖 | VSDB 的最大 TMDS 字段是 HDMI 1.4 时代写的，论坛块是它的后续；候选值不更高时保留第 2 条的上限与来源 | 无条件覆盖；两者取小者（Pixio 会被自己的 330 MHz VSDB 挡住 4K60） | `driver/dispout_edid.c` 的 `RkgDispEdidCalcLinkMax` |
| 论坛块声明的字符率不抬到 340 000 kHz | 候选值低于 VSDB 时保留 VSDB；高码率本来就出不了 | 先把候选值抬到 340 000 kHz 再覆盖 | `driver/dispout_edid.c` 的 `RkgDispEdidCalcLinkMax` |
| 字符率上限夹到 600 000 kHz | HDMI 2.0 的 TMDS 与 VOP2 的每个视频端口都是 600 MHz；再高要 FRL，不实施 | 照 EDID 声明放行 4K@120 这类模式 | 维护者决定 |
| 链路上限只看显示器的能力块，"只能 4:2:0"由收模式的过滤挡 RGB | 与 Linux 的 `max_tmds_clock` 同口径；压上限会把同一台显示器的 RGB 高码率模式一起挡掉 | Y420VDB 有高码率档且 `SetTimings` = 0 时压回 340 MHz | `driver/dispout_edid.c` 的 `RkgDispEdidCalcLinkMax` |
| 只支持 4:2:0 的模式按 4:2:0 的字符率过滤（像素时钟上限 = 链路上限 × 2） | 链路能收的是字符率；594 MHz 的 4K60 以 4:2:0 8 位出时字符率 297 MHz，300 MHz 的链路放行 | 仍按像素时钟与链路上限比较，4K50/60 永远报不出来 | `driver/dispout_edid.c` 的 `RkgDispEdidModeWithinLimits` |
| Y420CMDB 的位图按 VIC 重新索引 | EDID 的位图按 SVD 在视频数据块里的顺序排，下游按模式的 VIC 查表，只有一张表可用 | 把 SVD 顺序也传给下游 | `driver/dispout_edid.c` 的 `RkgDispEdidFinishY420` |
| Y420CMDB 的位图长度为 0 时记成前 64 个视频数据块 SVD | CTA-861 规定长度 0 表示全部支持；留空会让这类显示器得不到 4:2:0 的位 | 当成“没有 4:2:0 能力” | [参考: ext-src/linux-hdmi-audio/drivers/gpu/drm/drm_edid.c:5320-5324] |
| 只支持 4:2:0 的模式只在 `SetTimings` = 1 时收进模式表 | 旧入口只能出 RGB，报出来系统也选不了；`SetTimings` = 0 的模式表与改动前逐项相同 | 两种入口都收，再在模式集里过滤 | 维护者决定 |
| 多条论坛块取字符率最大的那条，字符率相同时保留先扫描到的那条，能力位按或合并 | 与 EDK2 的逐块累积同口径；取第一条会让后一条更强的声明失效 | 同字符率时取后一条 | `driver/dispout_edid.c` 的 `RkgDispEdidNoteHfBlock` |
| 去重按完整时间参数 | 同分辨率不同消隐是不同模式，合并会丢掉可切的分辨率 | 按宽高去重 | `driver/dispout_edid.c` 的 `RkgDispEdidModeTimingEqual` |
| 不收需要像素重复的 VIC 8、9、23、24 | 逻辑时钟 13.5 MHz 的 720(1440)x240 类模式在 HDMI 上要像素重复，结构里没有重复标记 | 收下并在下游补重复标记 | `driver/dispout_edid.c` 的 VIC 表 |
| 输出稳定排序 | 调用方按顺序取模式，顺序不稳定会让每次枚举结果不同 | 按收集顺序输出 | `driver/dispout_edid.c` 的 `RkgDispEdidSortModes` |
| 校验失败也清零 Info | 调用方可以无条件读 Info，不会读到未初始化数据 | 只在成功路径清零 | `driver/dispout_edid.c` 的 `RkgDispEdidParseEx` |
| 缓存按 512 字节截断，截断后改小扩展块数 | 缓存的字节必须自洽，否则整份校验与系统都判它缺块 | 照读 8 块；截断后不改块 0 | `driver/dispout_edid.h` 的 `RkgDispEdidClampExtCount`（DDC 读缓存与目标 2 的接上处置共用） |
| 读失败不动缓存 | 拔线时的重读很常见，清掉好数据会让桌面掉回通用监视器 | 失败时清零 | `driver/dispout_ddc.c` 的 `RkgDispDdcReadEdid` |
| 每块独立校验与重读 | 一块坏只重读一块，不必整份重来 | 整份读完再校验 | `driver/dispout_ddc.c` 的 `RkgDispDdcReadBlock` |
| 每口一把 DDC 锁，一次传输从时钟守卫到收尾独占；PHY 写锁相环、lane 或关断与控制器配置也持它 | 读 EDID 与读写显示器的 SCDC 用的是同一台 I2CM 主机，交错在一起写出的是错字节；两口互不相干 | 用 `Disp->Lock` 代替；一把全局 DDC 锁 | `driver/dispout_state.h` 的 `DdcLock`（`RKG_DISP` 的 `Ddc` 子结构） |
| 写缓存之前放掉 DDC 锁 | 锁序是持 `Disp->Lock` 时可以拿 DDC 锁、反过来不行 | 写缓存时两把锁一起持 | `driver/dispout_ddc.c` 的 `RkgDispDdcReadEdid` |
| `0xF4` 的三段由纯函数合入读到的原值 | 这一笔还有 `FM_EN` 与 bit 31～20 的配置位，整字写会改掉不属于本次传输的位 | 按常量整字写 `0xF4` | `driver/dispout_calc.c` 的 `RkgDispCalcDdcIctrl0` |
| 一次只写一个字节的写入口 | I2CM 一次读多个字节会在真正结束前就报完成位，EDK2 与 Linux 都一字节一次 | 做多字节写 | `driver/dispout_ddc.c` 的 `RkgDispDdcWriteByte` |
| SCDC 入口成功不写日志，失败按每口每原因去重 | 守护每秒读一次三个寄存器，每次成功都写一行会把内核日志刷满 | 每次都写一行 `I` | `driver/dispout_ddc.c` 的 `RkgDispDdcXferFail` |
| 端口 0 另过两道检查 | 第一个口的 hdmi0 有几个偏移读了会使总线停止响应、有一个读一下就复位；时钟没全开时读改写会蓝屏 | 两个口采用同一套访问 | `driver/dispout_ddc.c` 的 `RkgDispDdcAccess` |
| 读 EDID、SCDC 与 HDCP 探测两个口都过时钟守卫；读 EDID 只要求链路时钟 | 守护可能在没点亮的口上读 SCDC；第二个口关着时读 EDID 只让 PHY1 锁相，这时只有链路时钟开着（开发板实测 `CMU_STATUS` 0x24a） | 按端口号决定过不过守卫 | `driver/dispout_ddc.c` 的 `RkgDispDdcXferStart` |
| 第一个口由固件点亮着时直接读 EDID，读失败不退回锁相 | 固件点亮时链路时钟已开（`CMU_STATUS` `0x255`，开发板实测）；本层没有点亮记录，按口关着锁相会改锁 PHY0、收尾置复位，固件的输出断开 | 当成口关着锁相读 | `driver/dispout_calc.c` 的 `RkgDispCalcPort0FwLit`、`driver/dispout_mode.c` 的 `RkgDispPort0EdidRead` |
| 第一个口关着时读 EDID 先让 PHY0 锁相，读完三个复位置位 | 两个口关停后 PHY 的状态相同，链路时钟都由本口锁相环给出（第一个口锁相前后是 `0x26a` 与 `0x24a`，开发板实测）；不锁相读会被时钟守卫拒掉，第一个口的模式表只剩接管模式 | 给第一个口另写一套读法 | `driver/dispout_mode.c` 的 `RkgDispPort0EdidRead` |

## 未做的部分

- DisplayID 扩展块（tag `0x70`）不解析。Pixio 的第 3 块就是 DisplayID，模式全靠前两块；它在 DisplayID 里声明的 4K@144/160 因此不会被报告出来。
- `Tgt[].Mode` 与 `ModeCount` 不由读取填，模式表由 VidPn 那一步按缓存重新解析后填。
