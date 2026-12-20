# 帧写入与缓冲的硬件事实

本文件汇总本模块用到的帧 DMA 事实与 Windows 的内存接口。接收控制器的完整事实在 [RK3588 HDMI 接收控制器](../../../external/rk3588-hdmirx/README.md)（`EXT-HRX`）与 [registers.md](../../../external/rk3588-hdmirx/registers.md)（`EXT-HRX-REG`），Windows 一侧在 [Windows 视频采集与录音设备的接口](../../../external/windows-capture/README.md)（`EXT-WCAP`）。本文件只写结论并链接到出处。

## 帧 DMA

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| 帧 DMA 把一帧写进一块物理连续的缓冲；Y 与 UV 平面的地址分别写 `DMA_CONFIG2`、`DMA_CONFIG3`，32 位 | 缓冲在 4 GB 以下，物理连续 | [帧怎样写进内存](../../../external/rk3588-hdmirx/README.md#帧怎样写进内存) |
| 接收控制器不经 IOMMU；不经缓存一致的互连 | `_CCA` 为 0；使用 4 GB 以下物理连续可缓存内存加 `KeFlushIoBuffers` 显式缓存维护 | [寄存器窗口、中断与地址宽度](../../../external/rk3588-hdmirx/README.md#寄存器窗口、中断与地址宽度) |
| 行距 = 一行字节数按 64 字节向上取整；UV 平面紧跟 Y 平面 | 缓冲大小与平面偏移 | [帧怎样写进内存](../../../external/rk3588-hdmirx/README.md#帧怎样写进内存) |
| 硬件不做色彩空间转换，存储格式随输入色彩格式而定 | 转换在驱动内完成 | 同上 |
| 地址寄存器在行标志中断里写入下一块，在 DMA 空闲中断时生效 | 缓冲状态机 | [帧 DMA](../../../external/rk3588-hdmirx/registers.md#帧%20DMA) |
| 开始后的前 6 次行标志与 DMA 空闲不处理 | 同左 | 同上 |
| 隔行时一块缓冲收两场，交织存放，行标志与 DMA 空闲每场一次 | 仅在偶数次处理；按逐行帧转换 | 同上 |
| `dma` 中断为 SPI 179（GSIV 211），状态在 `DMA_STATUS1`，写 `DMA_CONFIG5` 清除 | ISR | [帧 DMA 与 EDID 寄存器](../../../external/rk3588-hdmirx/registers.md#帧%20DMA%20与%20EDID%20寄存器) |
| 信号变化时 Linux 驱动关 DMA 并复位 `axi` | 停止 DMA 后由接收控制器模块复位 | [信号变化与拔出](../../../external/rk3588-hdmirx/registers.md#信号变化与拔出) |
| 主线设备树为帧缓冲预留 160 MiB、4 GB 以下、64 KB 对齐的连续内存 | 缓冲按 64 KB 取整 | [寄存器窗口、中断与地址宽度](../../../external/rk3588-hdmirx/README.md#寄存器窗口、中断与地址宽度) |

## 存储格式与内存布局

| 输入色彩格式 | `DMA_CONFIG1` 存储格式 | `DMA_CONFIG6` 的 `RB_SWAP_EN` | 内存布局（V4L2 名称） |
|---|---|---|---|
| RGB | 0 | 1 | BGR24：每像素 B、G、R 三字节 |
| 4:4:4 | 6 | 1 | NV24：Y 平面；UV 平面每像素 Cb、Cr 两字节 |
| 4:2:2 | 4 | 0 | NV16：Y 平面；UV 平面每两像素 Cb、Cr 两字节，行数与 Y 相同 |
| 4:2:0 | 2 | 1 | NV12：Y 平面；UV 平面每 2×2 像素 Cb、Cr 两字节，行数为 Y 的一半 |

- 依据：存储格式与 `RB_SWAP_EN` 的取值 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1148-1195]；四种格式与 V4L2 名称的对应 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1032-1064]。
- 主线驱动的注释写明 `RB_SWAP_EN` 实际作用于 UV 的顺序，RB 不能交换，硬件文档有误 [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1183]。上表的内存布局是按主线驱动的设置得到 V4L2 格式的推论 [推断]，由开发板的帧导出核对。
- V4L2 格式的定义：BGR24 的字节顺序为 B、G、R；NV12、NV16、NV24 的 UV 平面先 Cb 后 Cr [网页: https://docs.kernel.org/userspace-api/media/v4l/pixfmt-rgb.html][网页: https://docs.kernel.org/userspace-api/media/v4l/pixfmt-yuv-planar.html]。
- `UV_WID`、`Y_WID`、`ABANDON_EN` 的含义没有公开文档，按主线驱动的取值写入。

TRM 第 25 章写明的补充事实（位名以 TRM 为准，第 25.4.3 节）：

- `DMA_CONFIG6` bit9 的正式名称是 `uv_swap_en`（"Input data uv swap enable"）[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3074 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11746-11755]。操作顺序表写它的取值规则：格式为 YCbCr422 时置 0，其余置 1 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3129 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:16748-16752]。主线注释"RB 不能交换，只交换 UV"与 `uv_swap_en` 的字面含义一致。
- 4:2:0 的存储图（图 25-10、图 25-11）：奇数行只存 Y；偶数行存 Y 与 UV，UV 字节在不交换时是 Cr、Cb 交替，交换后为 Cb、Cr，即 NV12 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 2944 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:545-582]。
- `DMA_CONFIG8` bit0 `reg_mirror_en`：置 1 时寄存器配置在下一帧开始时生效 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3075 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:11836-11846]。操作顺序表建议置 1 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3128～3129 页]。
- `DMA_STATUS6`、`DMA_STATUS7` 是总线错误时最后一笔 AXI 写的地址（`awaddr[31:0]`）与属性（Awvalid、Awlen 等）；`DMA_STATUS8`、`DMA_STATUS9` 是倒数第二笔 [参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3077 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12012-12052]。
- `DMA_STATUS10`（`0x4454`）的其余位：bit4 `hdmirx_dma_idle`、bit5 `interlace_en`、bit17 `line_flag_raw_int`（行标志的原始中断）、`[15:6]` `axi_unfinish_frame_num`（总线写未完成的帧数）[参考: ext-src/rk3588-trm/Rockchip RK3588 TRM V1.0-Part2 20220309.pdf:PDF 第 3078 页][参考: ext-src/rk3588-trm/text/part2-ch25-hdmirx.txt:12102-12126]。bit3 `hdmirx_lock` 见 [registers.md](../../../external/rk3588-hdmirx/registers.md)。

与参考不同之处：

- TRM 的操作顺序表建议置 `reg_mirror_en`（地址等寄存器在下一帧开始时生效）；两份 Linux 驱动都不写它，地址寄存器"行标志时写、DMA 空闲时生效"的做法在两份驱动上已经工作，本模块同样不写。开发板上出现帧内切换缓冲的撕裂时再按 TRM 改。

## Windows 的内存与中断

| 事实 | 本模块的用法 | 出处 |
|---|---|---|
| `IoGetDmaAdapter` 按 `DEVICE_DESCRIPTION` 取得适配器；`AllocateCommonBufferEx` 按 `MaximumAddress` 限定的逻辑地址范围与 `CacheEnabled` 分配公共缓冲，返回内核虚拟地址与逻辑地址 | 缓冲分配（版本 3 的描述：总线主、地址宽 32 位） | [SDK: km/wdm.h:34719-34725][SDK: km/wdm.h:39249-39273][SDK: km/wdm.h:39706-39713] |
| ARM64 上公共缓冲是否可缓存由系统按设备 ACPI 的 `_CCA` 决定，`CacheEnabled` 被忽略；`_CCA` 为 0 的设备得到不可缓存的映射 | 帧缓冲改用 `MmAllocateContiguousNodeMemory`（`PAGE_READWRITE`）配 `KeFlushIoBuffers` 维护缓存 | [参考: ext-src/windows-driver-docs-stream/windows-driver-docs-pr/kernel/using-common-buffer-bus-master-dma.md:33-37] |
| 释放公共缓冲逐块调 `FreeCommonBuffer`；适配器用完调 `PutDmaAdapter` | 设备停止与移除时逐块调 `IoFreeMdl`、`MmFreeContiguousMemory` 并 `PutDmaAdapter` | [SDK: km/wdm.h:39557-39563][SDK: km/wdm.h:39923-39925] |
| AVStream 分配器给出的应用帧缓冲不保证物理连续与 4 GB 以下 | DMA 写驱动自己的缓冲 | [AVStream 小端口驱动](../../../external/windows-capture/README.md#AVStream%20小端口驱动) |
| 共享缓冲区方式：在 `PASSIVE_LEVEL` 传 `Asynchronous = FALSE` 调 `KsPinAttemptProcessing` 会在当前线程同步执行处理分派 | DPC 置事件唤醒优先级 16 的专用系统线程同步调用 `KsPinAttemptProcessing(Pin, FALSE)` | [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/ks/nf-ks-kspinattemptprocessing.md:56-65] |
| ARM64 内核驱动使用浮点与 NEON 无需保存状态 | `hrx_conv_neon.c` 对 BGR24 源的 NV12、YUY2、RGB32 输出采用 NEON 向量化 | [ARM64 内核中使用 NEON](../../../external/windows-capture/README.md#ARM64%20内核中使用%20NEON) |
| NV16、NV24 在 Media Foundation、MF 视频处理器与 OBS 中都不可用 | 对外报告 NV12、YUY2、RGB32 | [媒体类型](../../../external/windows-capture/README.md#媒体类型) |

## 色彩标准

| 标准 | 用途 | 出处 |
|---|---|---|
| ITU-R BT.601 | 高小于 720 的信号的 RGB 与 YCbCr 换算系数 | [网页: https://www.itu.int/rec/R-REC-BT.601] |
| ITU-R BT.709 | 高不小于 720 的信号的换算系数 | [网页: https://www.itu.int/rec/R-REC-BT.709] |
| 有限范围 | 8 位 Y 为 16～235，Cb、Cr 为 16～240 | 同上 |
| ITU-R BT.601 的 Kr、Kb | design.md"色彩"系数表的实数来源：Kr = 0.299、Kb = 0.114 | [网页: https://www.itu.int/rec/R-REC-BT.601] |
| ITU-R BT.709 的 Kr、Kb | 同上：Kr = 0.2126、Kb = 0.0722 | [网页: https://www.itu.int/rec/R-REC-BT.709] |

## 开发板实测

- 1920×1080 60 Hz 全范围 BT.709 RGB 24 位采集（标量转换加普通优先级系统工作项基线）：单帧缓存失效平均 99～133 µs、最大 276～345 µs；标量转换平均为 NV12 13,124 µs、YUY2 13,592 µs、RGB32 8,185 µs，受异构小核迁移与普通优先级工作项抢占影响最大值达 48,098 µs、46,866 µs、17,946 µs。启用 ARM64 NEON、专用高优先级处理线程与 4 帧分配器后（处理线程未固定亲和性），同一输入各 10 秒：转换平均 / 最大 NV12 6,730 / 18,503 µs（五档 416/42/52/93/0），YUY2 9,641 / 11,626 µs（125/479/0/0/0），RGB32 3,194 / 3,631 µs（603/0/0/0/0）；缓存失效最大 351～376 µs，处理内等待最大 10～17 µs。同一驱动 NV12 采集 480 秒（期间拔插与改 1280×720）：转换平均 8,477 µs、最大 24,937 µs，五档 19980/3566/1579/2517/42。
