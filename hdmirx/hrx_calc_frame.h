// hrx_calc_frame.h：帧 DMA 自检的取亮度、帧布局、画面判读、缓冲状态机与缓存维护协调。
// 文档：HRX-CAP-FDMA
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 由 hrx_calc.h 原样拆出的纯函数子头，规矩同 hrx_calc.h 的文件头：不包含内核头，函数都是 static __inline，
// 内核侧经 hrx.h 在 ntddk.h 之后包含。先包含 hrx_regs.h 与所依赖的子头，可以单独包含；
// 包含方照旧只包含伞头 hrx_calc.h。

#pragma once

#include "hrx_regs.h"
#include "hrx_calc_sig.h"

// 帧 DMA 自检时取画面的亮度：在一帧缓冲上按 HRX_FRAME_PROBE_COLS × HRX_FRAME_PROBE_ROWS 的网格取点，
// 返回取到的点数，*Max 与 *Mean 是这些点的亮度最大值与平均值（0～255）。BGR24（存储格式码 0）按
// (77 R + 150 G + 29 B) >> 8 近似亮度，其余格式只读 Y 平面的一个字节。只用来判断画面是不是一片黑，
// 不做色彩换算。Buf 为 NULL、宽高为 0 或网格点越出 Bytes 时不取该点。
#define HRX_FRAME_PROBE_COLS 16u
#define HRX_FRAME_PROBE_ROWS 9u
// 亮度最大值不超过它时判为一片黑：有限范围的黑是 16，留出噪声余量 [推断]。
#define HRX_FRAME_PROBE_BLACK_MAX 40u

static __inline uint32_t HrxFrameLumaProbe(const uint8_t *Buf, uint32_t Bytes, uint32_t StoreFormat,
                                           uint32_t Width, uint32_t Height, uint32_t YStride,
                                           uint32_t *Max, uint32_t *Mean)
{
    uint32_t r;
    uint32_t c;
    uint32_t count = 0u;
    uint32_t sum = 0u;
    uint32_t max = 0u;

    *Max = 0u;
    *Mean = 0u;
    if (Buf == 0 || Width == 0u || Height == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_PROBE_ROWS; r++) {
        uint32_t y = (uint32_t)(((uint64_t)(2u * r + 1u) * Height) / (2u * HRX_FRAME_PROBE_ROWS));
        for (c = 0u; c < HRX_FRAME_PROBE_COLS; c++) {
            uint32_t x = (uint32_t)(((uint64_t)(2u * c + 1u) * Width) / (2u * HRX_FRAME_PROBE_COLS));
            uint64_t off;
            uint32_t luma;

            if (StoreFormat == 0u) {
                off = (uint64_t)y * YStride + (uint64_t)x * 3u;
                if (off + 3u > Bytes) {
                    continue;
                }
                luma = (77u * Buf[off + 2u] + 150u * Buf[off + 1u] + 29u * Buf[off]) >> 8;
            } else {
                off = (uint64_t)y * YStride + x;
                if (off + 1u > Bytes) {
                    continue;
                }
                luma = Buf[off];
            }
            if (luma > max) {
                max = luma;
            }
            sum += luma;
            count++;
        }
    }
    if (count != 0u) {
        *Max = max;
        *Mean = sum / count;
    }
    return count;
}

// =====================================================================================================================
// 帧布局（HRX-CAP-FDMA-BUF：[HRX-CAP-FDMA] 的"大小"表）
// =====================================================================================================================

// 按信号描述算一块缓冲的布局：存储格式码、DMA_CONFIG6 的交换位、Y 与 UV 平面的行距与偏移、
// 缓冲字节数（按 64 KB 向上取整）与 DMA_CONFIG7 的行标志行号。规则（[HRX-CAP-FDMA] 的
// "大小"表；行距 = 一行的字节数按 64 字节向上取整）：
// - RGB 存为 BGR24（每像素 3 字节，B、G、R 顺序），没有 UV 平面（DMA_CONFIG3 写与 Y 相同的
//   地址）[参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1032-1064]；
// - 4:4:4、4:2:2、4:2:0 的 Y 平面行距 = ALIGN(宽, 64)；UV 平面紧跟 Y 平面（UV 起点 = 缓冲起点 +
//   Y 行距 × 高），UV 行距依次 = ALIGN(2 × 宽, 64)、ALIGN(宽, 64)、ALIGN(宽, 64)，UV 行数依次 =
//   高、高、高 ÷ 2；隔行的高是一帧（两场）的高；
// - 存储格式码（DMA_CONFIG1 [15:12]）：RGB 0、4:2:0 2、4:2:2 4、4:4:4 6
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:64-73、:1147-1170]；
// - DMA_CONFIG6 的 RB_SWAP_EN（bit9，TRM 的正式名称 uv_swap_en）：4:2:2 不置，其余置（主线
//   按 V4L2 的 NV16 判断，NV16 即 4:2:2）
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1181-1186]；
// - 行标志行号：逐行为高 ÷ 2，隔行为高 ÷ 4，与主线驱动相同
//   [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:1636-1645]；
// - 缓冲字节数按 64 KB 向上取整（主线设备树为帧缓冲预留 64 KB 对齐的连续内存）。
// 返回"不支持"的原因码（HRX_UNSUPPORTED_*，与 HrxSignalUnsupported 同一套）：0 为支持；未锁定为
// HRX_UNSUPPORTED_NOT_LOCKED；其余是 HrxSignalLayoutReason 的结果（宽、高、宽高的奇偶、位深、色彩格式）。
// 调用方按它写拒绝日志。不支持时 *Out 不填。像素时钟、EOTF 与色度不影响布局，由 HrxSignalUnsupported
// 判；它的判定包含本函数的各项，HrxSignalUnsupported 为 0 的已锁定信号，本函数一定算得出布局。
// 依据的信号描述字段：Locked、Width、Height（隔行时是帧高）、Interlaced、ColorFormat、BitDepth。

// 行距的对齐：一行的字节数按 64 字节向上取整。
#define HRX_FRAME_ALIGN 64u

// 一块缓冲的字节数按 64 KB 向上取整。最大一块 4096×2160 是 26 542 080 字节（405 × 64 KB），
// 乘法不越 uint32。
#define HRX_FRAME_BUF_ROUND 0x10000u

typedef struct {
    uint32_t StoreFormat; // DMA_CONFIG1 [15:12] 的存储格式码
    uint32_t UvSwapEn;    // DMA_CONFIG6 bit9 的取值：1 = 置位，0 = 清位
    uint32_t YStride;     // Y 平面行距（字节）
    uint32_t UvOffset;    // UV 平面起点相对缓冲起点的偏移（字节）；RGB 为 0
    uint32_t UvStride;    // UV 平面行距（字节）；RGB 为 0
    uint32_t UvRows;      // UV 平面的行数；RGB 为 0
    uint32_t BufferBytes; // 一块缓冲的字节数（按 64 KB 向上取整）
    uint32_t LineFlag;    // DMA_CONFIG7 的行标志行号
    uint32_t Width;       // 输入信号的有效宽（缓冲池分配失败的日志用）
    uint32_t Height;      // 输入信号的有效高，隔行时是帧高（同上）
    uint32_t ColorFormat; // 输入信号的色彩格式（HRX_COLOR_FMT_*，同上）
} HRX_FRAME_LAYOUT;

static __inline uint32_t HrxFrameAlign64(uint32_t Bytes)
{
    return (Bytes + (HRX_FRAME_ALIGN - 1u)) & ~(HRX_FRAME_ALIGN - 1u);
}

static __inline uint32_t HrxFrameBufRound(uint32_t Bytes)
{
    return (Bytes + (HRX_FRAME_BUF_ROUND - 1u)) & ~(HRX_FRAME_BUF_ROUND - 1u);
}

static __inline uint32_t HrxFrameLayoutCompute(const HRX_SIGNAL *Sig, HRX_FRAME_LAYOUT *Out)
{
    uint32_t store, uvSwap, yStride, uvStride, uvRows, yBytes, uvBytes, reason;

    if (Sig->Locked == 0u) {
        return HRX_UNSUPPORTED_NOT_LOCKED;
    }
    reason = HrxSignalLayoutReason(Sig);
    if (reason != HRX_UNSUPPORTED_NONE) {
        return reason;
    }

    switch (Sig->ColorFormat) {
    case HRX_COLOR_FMT_RGB:
        store = 0u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width * 3u);
        uvStride = 0u;
        uvRows = 0u;
        break;
    case HRX_COLOR_FMT_444:
        store = 6u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width * 2u);
        uvRows = Sig->Height;
        break;
    case HRX_COLOR_FMT_422:
        store = 4u;
        uvSwap = 0u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width);
        uvRows = Sig->Height;
        break;
    case HRX_COLOR_FMT_420:
        store = 2u;
        uvSwap = 1u;
        yStride = HrxFrameAlign64(Sig->Width);
        uvStride = HrxFrameAlign64(Sig->Width);
        uvRows = Sig->Height / 2u;
        break;
    default:
        return HRX_UNSUPPORTED_COLOR_FORMAT;
    }

    yBytes = yStride * Sig->Height;
    uvBytes = uvStride * uvRows;
    Out->StoreFormat = store;
    Out->UvSwapEn = uvSwap;
    Out->YStride = yStride;
    Out->UvOffset = (uvRows != 0u) ? yBytes : 0u;
    Out->UvStride = uvStride;
    Out->UvRows = uvRows;
    Out->BufferBytes = HrxFrameBufRound(yBytes + uvBytes);
    Out->LineFlag = (Sig->Interlaced != 0u) ? (Sig->Height / 4u) : (Sig->Height / 2u);
    Out->Width = Sig->Width;
    Out->Height = Sig->Height;
    Out->ColorFormat = Sig->ColorFormat;
    return HRX_UNSUPPORTED_NONE;
}

// =====================================================================================================================
// 画面判读（HRX-CAP-FDMA-FRAME：[HRX-CAP-FDMA] 的"画面由程序判"）
// =====================================================================================================================
// 自检与 FRAME 导出前的毒值覆盖、覆盖率、行相关、量化越界、网格哈希与两帧比较。都是纯函数，主机单测
// test\hrx\test_fdma.c 的 frame judge 一节用合成帧覆盖（正确布局、行距少 64 字节、UV 互换、末 10 行没写、毒值残留、随机噪声）。

// 毒值只写在 Y 与 UV 平面的首、中、末行。新分配或复用缓冲池时都由 HrxBufPoolEnsure 在 DMA 打开之前
// 写入毒值，写之后清缓存；导出取到块后先失效缓存再数残留，残留为 0 才说明这些行被 DMA 写满。
// 毒值是一段正常画面不会连续出现的 4 字节签名 DE AD BE EF（循环写进整行，从行首对齐）。单字节的灰色
// （例如 BGR 的 165 = 0xA5）几乎整行相同，单字节毒值会把正常画面误判成残留；按签名且连续长度达到
// HRX_FRAME_POISON_MIN_RUN 才判残留，单个或少量偶然出现的签名不算。
#define HRX_FRAME_POISON_B0        0xDEu
#define HRX_FRAME_POISON_B1        0xADu
#define HRX_FRAME_POISON_B2        0xBEu
#define HRX_FRAME_POISON_B3        0xEFu
#define HRX_FRAME_POISON_MIN_RUN   16u
#define HRX_FRAME_POISON_ROW_COUNT 3u
// 行相关比较的两个额外偏移（行起点的字节偏移）：0 与一个 64 字节对齐单位。正确布局时最小值在 0；
// 行距少 64 字节时在 64（按 64 字节平移恰好补偿）。
#define HRX_FRAME_ROW_SHIFT        64u
// 行相关与网格统计的抽样步长：行 4、列 8。开发板 1080p 帧的数值按同一步长算（见 hosttest 的注释）。
#define HRX_FRAME_ROW_STEP         4u
#define HRX_FRAME_COL_STEP         8u

// 一行 Y 平面的有效字节数（BGR24 是 3 字节/像素，其余灰度 1 字节/像素）。
static __inline uint32_t HrxFrameYRowBytes(const HRX_FRAME_LAYOUT *Layout)
{
    if (Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    return (Layout->StoreFormat == 0u) ? (Layout->Width * 3u) : Layout->Width;
}

// 一行 UV 平面的有效字节数（Cb、Cr 交替）：4:4:4 是 2 字节/像素，4:2:2 与 4:2:0 是 1 字节/像素对。
static __inline uint32_t HrxFrameUvRowBytes(const HRX_FRAME_LAYOUT *Layout)
{
    if (Layout == NULL || Layout->UvRows == 0u || Layout->Width == 0u) {
        return 0u;
    }
    return (Layout->ColorFormat == HRX_COLOR_FMT_444) ? (Layout->Width * 2u) : Layout->Width;
}

// 一个像素的亮度：BGR24 按 (77 R + 150 G + 29 B) >> 8（与 HrxFrameLumaProbe 同一近似），其余格式取 Y。
static __inline uint32_t HrxFrameLumaAt(const uint8_t *Buf, uint64_t Off, uint32_t StoreFormat)
{
    if (StoreFormat == 0u) {
        return (77u * Buf[Off + 2u] + 150u * Buf[Off + 1u] + 29u * Buf[Off]) >> 8;
    }
    return Buf[Off];
}

// 首、中、末行的行号（按 Rows 去重，返回个数；Rows 为 0 时返回 0）。
static __inline uint32_t HrxFramePoisonRows(uint32_t Rows, uint32_t *Out)
{
    uint32_t n = 0u;
    uint32_t r;

    if (Rows == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_POISON_ROW_COUNT; r++) {
        uint32_t y = (r == 0u) ? 0u : ((r == 1u) ? (Rows / 2u) : (Rows - 1u));
        uint32_t k;
        uint32_t dup = 0u;

        for (k = 0u; k < n; k++) {
            if (Out[k] == y) {
                dup = 1u;
            }
        }
        if (dup == 0u) {
            Out[n++] = y;
        }
    }
    return n;
}

// 毒值签名的第 i 个字节（DE AD BE EF 循环）。
static __inline uint8_t HrxFramePoisonByteAt(uint32_t i)
{
    switch (i & 3u) {
    case 0u: return (uint8_t)HRX_FRAME_POISON_B0;
    case 1u: return (uint8_t)HRX_FRAME_POISON_B1;
    case 2u: return (uint8_t)HRX_FRAME_POISON_B2;
    default: return (uint8_t)HRX_FRAME_POISON_B3;
    }
}

// 一段字节里连续匹配毒值签名、且长度达到 HRX_FRAME_POISON_MIN_RUN 的字节数。以字节为单位滑动查找
// （写入从行首对齐），单个或少量偶然出现的签名不计。
static __inline uint32_t HrxFramePoisonRunBytes(const uint8_t *P, uint32_t Bytes)
{
    uint32_t i = 0u;
    uint32_t left = 0u;

    if (P == NULL) {
        return 0u;
    }
    while (i + 4u <= Bytes) {
        if (P[i] == (uint8_t)HRX_FRAME_POISON_B0 && P[i + 1u] == (uint8_t)HRX_FRAME_POISON_B1 &&
            P[i + 2u] == (uint8_t)HRX_FRAME_POISON_B2 && P[i + 3u] == (uint8_t)HRX_FRAME_POISON_B3) {
            uint32_t start = i;

            while (i + 4u <= Bytes &&
                   P[i] == (uint8_t)HRX_FRAME_POISON_B0 && P[i + 1u] == (uint8_t)HRX_FRAME_POISON_B1 &&
                   P[i + 2u] == (uint8_t)HRX_FRAME_POISON_B2 && P[i + 3u] == (uint8_t)HRX_FRAME_POISON_B3) {
                i += 4u;
            }
            if (i - start >= HRX_FRAME_POISON_MIN_RUN) {
                left += (i - start);
            }
        } else {
            i++;
        }
    }
    return left;
}

// 把毒值写进 Y 与 UV 平面的首、中、末行的有效字节（不写行距填充，不改可见区域以外的字节）。
// 返回写入的字节数（供调用方记一行 STAT）。
static __inline uint32_t HrxFramePoisonFill(uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t n;
    uint32_t r;
    uint32_t i;
    uint32_t written = 0u;

    if (Buf == NULL || Layout == NULL || Bytes == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    n = HrxFramePoisonRows(Layout->Height, rows);
    for (r = 0u; r < n; r++) {
        uint64_t off = (uint64_t)rows[r] * Layout->YStride;

        if (off + yBytes > (uint64_t)Bytes) {
            continue;
        }
        for (i = 0u; i < yBytes; i++) {
            Buf[off + i] = HrxFramePoisonByteAt(i);
        }
        written += yBytes;
    }
    if (uvBytes != 0u) {
        n = HrxFramePoisonRows(Layout->UvRows, rows);
        for (r = 0u; r < n; r++) {
            uint64_t off = (uint64_t)Layout->UvOffset + (uint64_t)rows[r] * Layout->UvStride;

            if (off + uvBytes > (uint64_t)Bytes) {
                continue;
            }
            for (i = 0u; i < uvBytes; i++) {
                Buf[off + i] = HrxFramePoisonByteAt(i);
            }
            written += uvBytes;
        }
    }
    return written;
}

// 毒值覆盖会写进的总字节数（Y 与 UV 平面的首、中、末行，按 Rows 去重；布局不适用时 0）。
// 与 HrxFramePoisonFill 的写入范围一致，供 FRAME 出参的 PoisonBytes 使用。
static __inline uint32_t HrxFramePoisonBytes(const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t ny;
    uint32_t nu;

    if (Layout == NULL || Layout->Width == 0u || Layout->Height == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    ny = HrxFramePoisonRows(Layout->Height, rows);
    nu = (uvBytes != 0u) ? HrxFramePoisonRows(Layout->UvRows, rows) : 0u;
    return yBytes * ny + uvBytes * nu;
}

// 数毒值残留：首、中、末行里仍连续成段（≥ HRX_FRAME_POISON_MIN_RUN 字节）的签名覆盖字节数。调用方先失效缓存再调用。
// 返回残留字节数；*Checked 带出检查的字节数（0 表示缓冲或布局不适用）。
static __inline uint32_t HrxFramePoisonLeft(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                            uint32_t *Checked)
{
    uint32_t yBytes;
    uint32_t uvBytes;
    uint32_t rows[HRX_FRAME_POISON_ROW_COUNT];
    uint32_t n;
    uint32_t r;
    uint32_t left = 0u;
    uint32_t checked = 0u;

    *Checked = 0u;
    if (Buf == NULL || Layout == NULL || Bytes == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    uvBytes = HrxFrameUvRowBytes(Layout);
    n = HrxFramePoisonRows(Layout->Height, rows);
    for (r = 0u; r < n; r++) {
        uint64_t off = (uint64_t)rows[r] * Layout->YStride;

        if (off + yBytes > (uint64_t)Bytes) {
            continue;
        }
        checked += yBytes;
        left += HrxFramePoisonRunBytes(Buf + off, yBytes);
    }
    if (uvBytes != 0u) {
        n = HrxFramePoisonRows(Layout->UvRows, rows);
        for (r = 0u; r < n; r++) {
            uint64_t off = (uint64_t)Layout->UvOffset + (uint64_t)rows[r] * Layout->UvStride;

            if (off + uvBytes > (uint64_t)Bytes) {
                continue;
            }
            checked += uvBytes;
            left += HrxFramePoisonRunBytes(Buf + off, uvBytes);
        }
    }
    *Checked = checked;
    return left;
}

// 指定平面（0 = Y，1 = UV）与行号的残留毒值：行越界或缓冲不适用时返回 0。驱动按首、中、末行分别
// 调用，写进 FRAME 出参的六项，工具据此定位是哪一行的哪一侧（plane=Y|UV）。
static __inline uint32_t HrxFramePoisonRowLeft(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                               uint32_t Plane, uint32_t Row)
{
    uint32_t rowBytes;
    uint64_t off;

    if (Buf == NULL || Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    if (Plane == 0u) {
        rowBytes = HrxFrameYRowBytes(Layout);
        off = (uint64_t)Row * Layout->YStride;
    } else {
        rowBytes = HrxFrameUvRowBytes(Layout);
        if (rowBytes == 0u || Row >= Layout->UvRows) {
            return 0u;
        }
        off = (uint64_t)Layout->UvOffset + (uint64_t)Row * Layout->UvStride;
    }
    if (rowBytes == 0u) {
        return 0u;
    }
    if (Plane == 0u && Row >= Layout->Height) {
        return 0u;
    }
    if (off + rowBytes > (uint64_t)Bytes) {
        return 0u;
    }
    return HrxFramePoisonRunBytes(Buf + off, rowBytes);
}

// 行覆盖率（千分比）：Y 平面每一行的有效字节里至少有一个非零字节就算该行被写。全零帧为 0，
// 正常写出整帧为 1000（frame-a.bmp 实测 1000）。
static __inline uint32_t HrxFrameCoverage(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t yBytes;
    uint32_t rows = 0u;
    uint32_t filled = 0u;
    uint32_t y;
    uint32_t i;

    if (Buf == NULL || Layout == NULL || Layout->Height == 0u) {
        return 0u;
    }
    yBytes = HrxFrameYRowBytes(Layout);
    if (yBytes == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y++) {
        uint64_t off = (uint64_t)y * Layout->YStride;
        uint32_t any = 0u;

        if (off + yBytes > (uint64_t)Bytes) {
            break;
        }
        for (i = 0u; i < yBytes; i++) {
            if (Buf[off + i] != 0u) {
                any = 1u;
                break;
            }
        }
        rows++;
        filled += any;
    }
    return (rows != 0u) ? ((filled * 1000u) / rows) : 0u;
}

// 相邻行在额外字节偏移 Shift 下的平均绝对亮度差（千分比）。行步长 4、列步长 8（与开发板脚本一致）。
// 返回采样点数；*Milli 是平均值 × 1000（四舍五入的整数）。
static __inline uint32_t HrxFrameRowDiff(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                         uint32_t Shift, uint32_t *Milli)
{
    uint64_t sum = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    *Milli = 0u;
    if (Buf == NULL || Layout == NULL || Layout->Width == 0u || Layout->Height < 2u) {
        return 0u;
    }
    for (y = 0u; y + 1u < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off0 = (uint64_t)y * Layout->YStride;
        uint64_t off1 = (uint64_t)(y + 1u) * Layout->YStride + Shift;

        if (off0 + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x + HRX_FRAME_COL_STEP <= Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b0 = off0 + (uint64_t)x * px;
            uint64_t b1 = off1 + (uint64_t)x * px;
            uint32_t a;
            uint32_t b;

            if (b0 + px > (uint64_t)Bytes || b1 + px > (uint64_t)Bytes) {
                continue;
            }
            a = HrxFrameLumaAt(Buf, b0, Layout->StoreFormat);
            b = HrxFrameLumaAt(Buf, b1, Layout->StoreFormat);
            sum += (a > b) ? (a - b) : (b - a);
            n++;
        }
    }
    if (n == 0u) {
        return 0u;
    }
    *Milli = (uint32_t)((sum * 1000u + (uint64_t)n / 2u) / (uint64_t)n);
    return n;
}

// 行相关：在 0 与 64 字节两个额外偏移里取平均差较小的那个。返回该偏移（0 或 HRX_FRAME_ROW_SHIFT），
// *Milli 带出对应的平均差（千分比）。正确布局时返回 0；行距少 64 字节时返回 64。
static __inline uint32_t HrxFrameRowOffset(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout,
                                           uint32_t *Milli)
{
    uint32_t d0;
    uint32_t d64;

    (void)HrxFrameRowDiff(Buf, Bytes, Layout, 0u, &d0);
    (void)HrxFrameRowDiff(Buf, Bytes, Layout, HRX_FRAME_ROW_SHIFT, &d64);
    if (d64 < d0) {
        *Milli = d64;
        return HRX_FRAME_ROW_SHIFT;
    }
    *Milli = d0;
    return 0u;
}

// 量化越界比例（千分比）：Y 平面按行 4、列 8 抽样，亮度小于 16 或大于 235 的点占的比例。
// 只记录，不设门槛。BGR24 是全范围（0～255），不统计越界（返回 0）。
static __inline uint32_t HrxFrameRangeOut(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint64_t out = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    if (Buf == NULL || Layout == NULL || Layout->StoreFormat == 0u || Layout->Width == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off = (uint64_t)y * Layout->YStride;

        if (off + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x < Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b = off + (uint64_t)x * px;
            uint32_t luma;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            luma = HrxFrameLumaAt(Buf, b, Layout->StoreFormat);
            if (luma < 16u || luma > 235u) {
                out++;
            }
            n++;
        }
    }
    return (n != 0u) ? ((uint32_t)((out * 1000u) / (uint64_t)n)) : 0u;
}

// 16×9 网格取点亮度的 FNV-1a 32 位哈希（只记录：同一窗口里两次导出相同即画面没动）。
// 取点位置与 HrxFrameLumaProbe 相同（每格中心）。
static __inline uint32_t HrxFrameGridHash(const uint8_t *Buf, uint32_t Bytes, const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t h = 2166136261u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t r;
    uint32_t c;

    if (Buf == NULL || Layout == NULL || Layout->Width == 0u || Layout->Height == 0u) {
        return 0u;
    }
    for (r = 0u; r < HRX_FRAME_PROBE_ROWS; r++) {
        uint32_t y = (uint32_t)(((uint64_t)(2u * r + 1u) * Layout->Height) / (2u * HRX_FRAME_PROBE_ROWS));

        for (c = 0u; c < HRX_FRAME_PROBE_COLS; c++) {
            uint32_t x = (uint32_t)(((uint64_t)(2u * c + 1u) * Layout->Width) / (2u * HRX_FRAME_PROBE_COLS));
            uint64_t b = (uint64_t)y * Layout->YStride + (uint64_t)x * px;
            uint32_t luma;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            luma = HrxFrameLumaAt(Buf, b, Layout->StoreFormat);
            h = (h ^ luma) * 16777619u;
        }
    }
    return h;
}

// 两帧原始块（同布局）的像素差异（千分比）：Y 平面按行 4、列 8 抽样，亮度差大于 8 的点算不同。
// 画面在动（连续两块不同）时转换对照判 SKIP 并写这个比例。
static __inline uint32_t HrxFrameCompare(const uint8_t *A, const uint8_t *B, uint32_t Bytes,
                                         const HRX_FRAME_LAYOUT *Layout)
{
    uint32_t changed = 0u;
    uint32_t n = 0u;
    uint32_t px = (Layout != NULL && Layout->StoreFormat == 0u) ? 3u : 1u;
    uint32_t y;
    uint32_t x;

    if (A == NULL || B == NULL || Layout == NULL || Layout->Width == 0u) {
        return 0u;
    }
    for (y = 0u; y < Layout->Height; y += HRX_FRAME_ROW_STEP) {
        uint64_t off = (uint64_t)y * Layout->YStride;

        if (off + HrxFrameYRowBytes(Layout) > (uint64_t)Bytes) {
            break;
        }
        for (x = 0u; x < Layout->Width; x += HRX_FRAME_COL_STEP) {
            uint64_t b = off + (uint64_t)x * px;
            uint32_t a;
            uint32_t c;
            uint32_t d;

            if (b + px > (uint64_t)Bytes) {
                continue;
            }
            a = HrxFrameLumaAt(A, b, Layout->StoreFormat);
            c = HrxFrameLumaAt(B, b, Layout->StoreFormat);
            d = (a > c) ? (a - c) : (c - a);
            if (d > 8u) {
                changed++;
            }
            n++;
        }
    }
    return (n != 0u) ? ((changed * 1000u) / n) : 0u;
}

// 两段同样长度的字节里不同的字节数；*FirstOff 是第一个不同的偏移（没有时 0xFFFFFFFF）。
static __inline uint32_t HrxFrameByteDiff(const uint8_t *A, const uint8_t *B, uint32_t Bytes, uint32_t *FirstOff)
{
    uint32_t diff = 0u;
    uint32_t i;

    *FirstOff = 0xFFFFFFFFu;
    if (A == NULL || B == NULL) {
        return 0u;
    }
    for (i = 0u; i < Bytes; i++) {
        if (A[i] != B[i]) {
            if (diff == 0u) {
                *FirstOff = i;
            }
            diff++;
        }
    }
    return diff;
}

// 连续两帧的新鲜与序号：第二帧的序号与 ISR 时刻都严格大于第一帧才返回 1（相等即不通过）。
static __inline uint32_t HrxFrameFresh(uint64_t FirstSeq, uint64_t FirstIsr, uint64_t NextSeq, uint64_t NextIsr)
{
    return (NextSeq > FirstSeq && NextIsr > FirstIsr) ? 1u : 0u;
}

// =====================================================================================================================
// 缓冲状态机（HRX-CAP-FDMA-DMA：[HRX-CAP-FDMA] 的"缓冲状态机"两张表）
// =====================================================================================================================

// DMA_STATUS1 的事件位：位同 DMA_CONFIG4（registers.md"帧 DMA 与 EDID 寄存器"表；DMA_STATUS1
// 是 dma 中断的状态寄存器，ISR 把它按位或进事件变量，DPC 取出后整字输入 HrxRingOnEvents）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.h:287-295]。
// DMA_STATUS10 不是中断状态，它的读数不进 HrxRingOnEvents（两份 Linux 驱动只用它的 bit3 判锁定）。
#define HRX_DMA_EVT_BUS_ERROR       0x00000001u // bit0 总线错误
#define HRX_DMA_EVT_FIFO_UNDERFLOW  0x00000002u // bit1 FIFO 下溢
#define HRX_DMA_EVT_FIFO_OVERFLOW   0x00000004u // bit2 FIFO 上溢
#define HRX_DMA_EVT_AXI_UNFINISHED  0x00000020u // bit5 末帧总线写未完成
#define HRX_DMA_EVT_LOCK_LOST       0x00000040u // bit6 锁定丢失
#define HRX_DMA_EVT_DMA_IDLE        0x00000080u // bit7 DMA 空闲
#define HRX_DMA_EVT_LINE_FLAG       0x00000100u // bit8 行标志
// 要求停止 DMA 的事件位：两位都置输出的 StopDma，DPC 关 DMA 并写一行日志。末帧总线写未完成
// 没有单独的计数（七个计数里没有它），只置这一位。
#define HRX_DMA_EVT_STOP_MASK (HRX_DMA_EVT_BUS_ERROR | HRX_DMA_EVT_AXI_UNFINISHED)
// 把完成的帧标"可能不完整"的事件位：两位各计一次，共用一个待标记标志。
#define HRX_DMA_EVT_INCOMPLETE_MASK (HRX_DMA_EVT_FIFO_OVERFLOW | HRX_DMA_EVT_FIFO_UNDERFLOW)

// 缓冲块的五种状态（[HRX-CAP-FDMA] 的"缓冲状态机"的状态表）。
#define HRX_RING_FREE     0u // 空闲：可以交给 DMA
#define HRX_RING_CURRENT  1u // 当前：地址在 DMA_CONFIG2/3 中，DMA 正在写
#define HRX_RING_NEXT     2u // 下一块：地址已写进 DMA_CONFIG2/3，下一帧开始时生效
#define HRX_RING_DONE     3u // 完成：DMA 已写满一帧，带时刻与序号，等待取走
#define HRX_RING_COPYING  4u // 复制中：引脚正在转换它

// 块数的范围：缓冲池按 4、3、2 块分配（[HRX-CAP-FDMA] 的"数量与分配时机"），状态机按
// 同一范围实现。HrxRingReset 把大于 4 的块数截到 4、把 0 当 1 处理（都不会发生，防越界）。
#define HRX_RING_MAX_BLOCKS 4u

// 硬件开始后的前几帧为全零：DMA 空闲与行标志各自计数，前 6 次不处理（主线 FILTER_FRAME_CNT
// = 6，两个处理函数都按它跳过）
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:53、:2007、:2066]。
#define HRX_RING_FILTER_COUNT 6u

// 一块缓冲在状态机里的记录。序号在完成时加 1 后记入（第 1 个完成的是 1）；主线从 0 起且在
// 每次处理 DMA 空闲时加 1（没有完成块的那次也加），本项目只在真有块完成时加 1，其余的
// DMA 空闲计覆盖
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2018、:2038]。
typedef struct {
    uint32_t State;           // HRX_RING_*
    uint64_t Sequence;        // 完成时记下的序号（第几个完成的帧，从 1 起）
    uint64_t IsrTime;         // 完成时刻（ISR 在 DMA 空闲位上记下的中断时刻）
    uint32_t MaybeIncomplete; // 1 = FIFO 上溢或下溢之后完成的帧，可能不完整，取到的调用方丢弃并计丢帧
} HRX_RING_BLOCK;

// 缓冲状态机。DPC 与"取帧""归还"的调用方持 RingLock 后调用（[HRX-CAP-FDMA] 的
// "并发与加锁"：持锁期间只改状态与写两个地址寄存器）；ISR 不调用。"已中止"之后调用方
// 不再喂事件（DMA 已关、中断已清），下一次"开始"先 HrxRingReset。
typedef struct {
    uint32_t Blocks;            // 块数（2～HRX_RING_MAX_BLOCKS，分配降级后可能是 2 或 3）
    uint32_t Stopping;          // 1 = 停止中（"停止"置位，等最后一次中断；DPC 看它置完成事件）
    uint32_t Aborted;           // 1 = 已中止（HrxRingAbort 置位）
    uint32_t PendingIncomplete; // 1 = FIFO 上溢或下溢已发生，下一个完成的块要带"可能不完整"
    uint64_t CompletedFrames;   // 完成帧数；也是最新完成块的序号
    uint64_t LineFlagCount;     // 行标志事件的次数（含前 6 次不处理的）
    uint64_t DmaIdleCount;      // DMA 空闲事件的次数（同上）
    uint64_t Dropped;           // 丢帧总计数（含缓冲环回收/跳过与引脚侧丢弃）
    uint64_t DropRing;          // 缓冲环内部丢帧计数（行标志回收最旧完成块与取帧跳过旧完成块）
    uint64_t Overwrite;         // 覆盖计数
    uint64_t FifoOverflow;      // FIFO 上溢计数
    uint64_t FifoUnderflow;     // FIFO 下溢计数
    uint64_t BusError;          // 总线错误计数
    uint64_t LockLost;          // 锁定丢失计数
    HRX_RING_BLOCK Block[HRX_RING_MAX_BLOCKS];
} HRX_RING;

// HrxRingOnEvents 的输出：调用方（DPC）按它写 DMA_CONFIG2/3、关 DMA、唤醒信号线程、交付帧。
typedef struct {
    int WriteBlock;      // 要写进 DMA_CONFIG2/3 的块号；无则 -1
    int DoneBlock;       // 本次新完成的块号；无则 -1
    uint32_t StopDma;    // 1 = 要求停止 DMA（总线错误 bit0、末帧总线写未完成 bit5）
    uint32_t WakeSignal; // 1 = 唤醒信号线程（锁定丢失 bit6）
} HRX_RING_EVENTS;

// HrxRingTake 的输出：取到的帧的序号、时刻与"可能不完整"标记随块号一起交给调用方。
typedef struct {
    uint64_t Sequence;        // 取到的帧的序号
    uint64_t IsrTime;         // 取到的帧的时刻
    uint32_t MaybeIncomplete; // 1 = 可能不完整，调用方丢弃它并计丢帧
} HRX_RING_TAKEN;

// 缓冲释放与取帧的协调状态。调用方持 RingLock 修改：Closed 阻止新的 COPYING，Active 记录
// 已取未还的块数；实际等待由驱动在 PASSIVE_LEVEL 用事件完成，纯函数不接触事件或锁。
typedef struct {
    uint32_t Closed;            // 1 = 资源释放或重新开始期间，不再取新帧
    uint32_t Active;            // 已取未还的 COPYING 块数
} HRX_COPY_GATE;

// 复位：全部块空闲，块 0 为"当前"，计数与标志清零。返回要写进 DMA_CONFIG2/3 的块号 0。
static __inline uint32_t HrxRingReset(HRX_RING *Ring, uint32_t Blocks)
{
    uint32_t i;

    if (Blocks > HRX_RING_MAX_BLOCKS) {
        Blocks = HRX_RING_MAX_BLOCKS;
    }
    if (Blocks == 0u) {
        Blocks = 1u;
    }
    Ring->Blocks = Blocks;
    Ring->Stopping = 0u;
    Ring->Aborted = 0u;
    Ring->PendingIncomplete = 0u;
    Ring->CompletedFrames = 0ull;
    Ring->LineFlagCount = 0ull;
    Ring->DmaIdleCount = 0ull;
    Ring->Dropped = 0ull;
    Ring->DropRing = 0ull;
    Ring->Overwrite = 0ull;
    Ring->FifoOverflow = 0ull;
    Ring->FifoUnderflow = 0ull;
    Ring->BusError = 0ull;
    Ring->LockLost = 0ull;
    for (i = 0u; i < HRX_RING_MAX_BLOCKS; i++) {
        Ring->Block[i].State = HRX_RING_FREE;
        Ring->Block[i].Sequence = 0ull;
        Ring->Block[i].IsrTime = 0ull;
        Ring->Block[i].MaybeIncomplete = 0u;
    }
    Ring->Block[0].State = HRX_RING_CURRENT;
    return 0u;
}

// 找一块处于指定状态、下标最小的块；没有则返回 -1。只在 Ring->Blocks 的范围内找。
static __inline int HrxRingFindState(const HRX_RING *Ring, uint32_t State)
{
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == State) {
            return (int)i;
        }
    }
    return -1;
}

// 找"完成"块中序号最小（最旧）的一块；没有则返回 -1。
static __inline int HrxRingFindOldestDone(const HRX_RING *Ring)
{
    int found = -1;
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE &&
            (found < 0 || Ring->Block[i].Sequence < Ring->Block[found].Sequence)) {
            found = (int)i;
        }
    }
    return found;
}

// 一个事件是否到了要处理的次数：过了前 6 次，且逐行时（Interlaced 非 0）只在偶数次处理
// （第 2、4、6…次；主线按行标志计数的偶数判定，两个事件成对到达时与各自计数的结果相同）。
static __inline uint32_t HrxRingEventDue(uint64_t Count, uint32_t Interlaced)
{
    return (Count > HRX_RING_FILTER_COUNT && (!Interlaced || (Count & 1ull) == 0ull)) ? 1u : 0u;
}

// 推进缓冲状态机：Status1 是 ISR 累积的 DMA_STATUS1 事件位（HRX_DMA_EVT_*），IsrTime 是
// ISR 记下的时刻，Interlaced 非 0 为隔行信号。输出写 Out。
// 一次调用内的处理次序：
// 1. 错误与提示类事件位（只计数与置输出标志，不改各块的状态）：总线错误（bit0）计数并要求
//    停止；末帧总线写未完成（bit5）要求停止；FIFO 上溢（bit2）、下溢（bit1）各计一次，并把
//    "下一个完成的块"标为"可能不完整"——上溢发生在一帧的写入过程中，状态位要等 DMA_CONFIG5
//    清除才消失，与这一帧的 DMA 空闲同批到达时，正在完成的这一块就是"下一个完成的块"，所以
//    这两位先于 DMA 空闲处理；锁定丢失（bit6）计数并要求唤醒信号线程。
// 2. DMA 空闲（bit7）：有"下一块"时把"当前"改为"完成"（记下时刻与序号，带上"可能不完整"
//    标记并清除待标记标志）、"下一块"改为"当前"；没有"下一块"时硬件继续写当前块，计一次
//    覆盖。没有"当前"块是不变式被破坏（中止之后不应再喂事件），按覆盖处理，避免越界。
// 3. 行标志（bit8）：没有"下一块"时取一块"空闲"；没有空闲块时取序号最小（最旧）的一块
//    "完成"并计一次丢帧，把它改为"下一块"并输出要写地址的块号。既没有空闲也没有完成块时
//    无处可写（覆盖在 DMA 空闲时计数），不改状态。
// 第 2、3 步的次序与主线驱动的中断处理相同：先 DMA 空闲再行标志
// [参考: ext-src/linux-mainline-hdmirx/drivers/media/platform/synopsys/hdmirx/snps_hdmirx.c:2132-2135]。
// 两个事件各自计数（含不处理的次数），过了前 6 次才处理；隔行时各自只在偶数次处理。
static __inline void HrxRingOnEvents(HRX_RING *Ring, uint32_t Status1, uint64_t IsrTime,
                                     uint32_t Interlaced, HRX_RING_EVENTS *Out)
{
    Out->WriteBlock = -1;
    Out->DoneBlock = -1;
    Out->StopDma = 0u;
    Out->WakeSignal = 0u;

    // 错误与提示类事件位。
    if (Status1 & HRX_DMA_EVT_BUS_ERROR) {
        Ring->BusError++;
        Out->StopDma = 1u;
    }
    if (Status1 & HRX_DMA_EVT_AXI_UNFINISHED) {
        Out->StopDma = 1u;
    }
    if (Status1 & HRX_DMA_EVT_INCOMPLETE_MASK) {
        if (Status1 & HRX_DMA_EVT_FIFO_OVERFLOW) {
            Ring->FifoOverflow++;
        }
        if (Status1 & HRX_DMA_EVT_FIFO_UNDERFLOW) {
            Ring->FifoUnderflow++;
        }
        Ring->PendingIncomplete = 1u;
    }
    if (Status1 & HRX_DMA_EVT_LOCK_LOST) {
        Ring->LockLost++;
        Out->WakeSignal = 1u;
    }

    // DMA 空闲：先于行标志处理（与主线相同）。
    if (Status1 & HRX_DMA_EVT_DMA_IDLE) {
        Ring->DmaIdleCount++;
        if (HrxRingEventDue(Ring->DmaIdleCount, Interlaced)) {
            int next = HrxRingFindState(Ring, HRX_RING_NEXT);
            int cur = HrxRingFindState(Ring, HRX_RING_CURRENT);

            if (next >= 0 && cur >= 0) {
                Ring->CompletedFrames++;
                Ring->Block[cur].State = HRX_RING_DONE;
                Ring->Block[cur].Sequence = Ring->CompletedFrames;
                Ring->Block[cur].IsrTime = IsrTime;
                Ring->Block[cur].MaybeIncomplete = Ring->PendingIncomplete;
                Ring->PendingIncomplete = 0u;
                Out->DoneBlock = cur;
                Ring->Block[next].State = HRX_RING_CURRENT;
            } else {
                // 没有"下一块"：硬件继续写当前块（覆盖）。没有"当前"块时同样按覆盖计。
                Ring->Overwrite++;
            }
        }
    }

    // 行标志。
    if (Status1 & HRX_DMA_EVT_LINE_FLAG) {
        Ring->LineFlagCount++;
        if (HrxRingEventDue(Ring->LineFlagCount, Interlaced)) {
            if (HrxRingFindState(Ring, HRX_RING_NEXT) < 0) {
                int block = HrxRingFindState(Ring, HRX_RING_FREE);

                if (block < 0) {
                    // 没有空闲块：取最旧的完成块当作下一块，丢帧计数加 1。
                    block = HrxRingFindOldestDone(Ring);
                    if (block >= 0) {
                        Ring->Dropped++;
                        Ring->DropRing++;
                    }
                }
                if (block >= 0) {
                    Ring->Block[block].State = HRX_RING_NEXT;
                    Ring->Block[block].MaybeIncomplete = 0u;
                    Out->WriteBlock = block;
                }
            }
        }
    }
}

// 取帧：取序号最大（最新）的一块"完成"改为"复制中"，其余"完成"块回空闲并各计一次丢帧；
// 没有完成块返回 -1。取最新的块使延迟最小（[HRX-CAP-FDMA] 的"缓冲状态机"的"取帧"）。
// 取到的块的序号、时刻与"可能不完整"标记写进 Taken（"可能不完整"的帧由调用方丢弃并计丢帧，
// 本函数不为它计丢帧）。
static __inline int HrxRingTake(HRX_RING *Ring, HRX_RING_TAKEN *Taken)
{
    int best = -1;
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE &&
            (best < 0 || Ring->Block[i].Sequence > Ring->Block[best].Sequence)) {
            best = (int)i;
        }
    }
    if (best < 0) {
        return -1;
    }
    for (i = 0u; i < Ring->Blocks; i++) {
        if ((int)i != best && Ring->Block[i].State == HRX_RING_DONE) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
            Ring->Dropped++;
            Ring->DropRing++;
        }
    }
    Taken->Sequence = Ring->Block[best].Sequence;
    Taken->IsrTime = Ring->Block[best].IsrTime;
    Taken->MaybeIncomplete = Ring->Block[best].MaybeIncomplete;
    Ring->Block[best].State = HRX_RING_COPYING;
    return best;
}

// 归还："复制中"的块回空闲。"已中止"时同样回空闲（中止不改变"复制中"的块，由归还或
// 复位收尾）。块号不在范围内或不在"复制中"时不动（调用方不会这样做，防越界）。
static __inline void HrxRingReturn(HRX_RING *Ring, uint32_t Block)
{
    if (Block < Ring->Blocks && Ring->Block[Block].State == HRX_RING_COPYING) {
        Ring->Block[Block].State = HRX_RING_FREE;
        Ring->Block[Block].MaybeIncomplete = 0u;
    }
}

// 带释放协调的取帧与归还，调用方持 RingLock。取帧成功才增加活动计数；关闭后没有完成帧
// 与有待处理帧一样返回 -1，但清零 Taken，调用方仍可安全地走无帧/黑帧判定。
static __inline int HrxRingTakeTracked(HRX_RING *Ring, HRX_COPY_GATE *Gate,
                                       HRX_RING_TAKEN *Taken)
{
    int block;

    Taken->Sequence = 0ull;
    Taken->IsrTime = 0ull;
    Taken->MaybeIncomplete = 0u;
    if (Gate->Closed != 0u) {
        return -1;
    }
    block = HrxRingTake(Ring, Taken);
    if (block >= 0) {
        Gate->Active++;
    }
    return block;
}

// 返回 1 表示本次有效归还是最后一次活动复制，驱动应在锁内把完成事件置位。无效重复归还
// 或计数不变式已被破坏时不递减，避免无符号下溢让释放方永久等待。
static __inline uint32_t HrxRingReturnTracked(HRX_RING *Ring, HRX_COPY_GATE *Gate, uint32_t Block)
{
    if (Block >= Ring->Blocks || Ring->Block[Block].State != HRX_RING_COPYING || Gate->Active == 0u) {
        return 0u;
    }
    HrxRingReturn(Ring, Block);
    Gate->Active--;
    return (Gate->Active == 0u) ? 1u : 0u;
}

// 关闭与打开都在 RingLock 内执行。关闭返回仍需等待的活动复制数；已经关闭时重复调用安全。
static __inline uint32_t HrxCopyGateClose(HRX_COPY_GATE *Gate)
{
    Gate->Closed = 1u;
    return Gate->Active;
}

static __inline void HrxCopyGateOpen(HRX_COPY_GATE *Gate)
{
    Gate->Closed = 0u;
}

// 中止：除"复制中"外全部回空闲，置"已中止"。"复制中"的块由归还或复位完成。中止之后
// 不再输入事件；下一次"开始"先 HrxRingReset。
static __inline void HrxRingAbort(HRX_RING *Ring)
{
    uint32_t i;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State != HRX_RING_COPYING) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
        }
    }
    Ring->Aborted = 1u;
}

// 进入 RUN 前丢弃预热或暂停期间留在环中未被消费的完成块（回 FREE，不计丢帧），
// 使进入 RUN 后的首帧是新到达的实时画面，不改动 CURRENT、NEXT 与 COPYING 块，也保留
// 已通过的前 6 帧过滤计数与单调序号。ResetWarmupCounters 非 0 时（首次进入 RUN，尚未交出
// 任何帧），一并清零预热期间产生的完成、丢帧与覆盖计数，避免开流前预热溢出污染统计。
static __inline uint32_t HrxRingDiscardDone(HRX_RING *Ring, uint32_t ResetWarmupCounters)
{
    uint32_t i;
    uint32_t discarded = 0u;

    for (i = 0u; i < Ring->Blocks; i++) {
        if (Ring->Block[i].State == HRX_RING_DONE) {
            Ring->Block[i].State = HRX_RING_FREE;
            Ring->Block[i].MaybeIncomplete = 0u;
            discarded++;
        }
    }
    if (ResetWarmupCounters != 0u) {
        Ring->CompletedFrames = 0ull;
        Ring->Dropped = 0ull;
        Ring->DropRing = 0ull;
        Ring->Overwrite = 0ull;
    }
    return discarded;
}

// ---- 可缓存帧缓冲的缓存维护协调（HRX-CAP-FDMA-CACHE）----
// ARM64 缓存行按 64 字节计：1920x1080 BGR24 单块 6,225,920 字节对应 97,280 条缓存行。
// 当 HRX0 的 _CCA 为 0 时，接收控制器 DMA 不经缓存一致互连，CPU 还可能在 DMA 写入期间投机预取
// 可缓存映射的缓存行。由于除分配时一次清零外 CPU 严格只读帧缓冲像素、绝不产生脏行，ARMv8-A
// 干净缓存行逐出不会回写 DRAM，因此只需两次定位维护即可闭合脏行回写与投机预取污染：
// 1. 分配清零后交给硬件 DMA 之前做一次整块维护（HRX_CACHE_SYNC_FOR_DEVICE），清刷初始化留下的
//    脏行并标记为已清脏；后续复用池或冷启动紧接着调 HrxDmaCachePreparePool 时跳过已清脏块，消除双刷；
// 2. DMA 完成之后、CPU 读取帧缓冲转换或导出之前做一次整块失效维护（HRX_CACHE_SYNC_FOR_CPU），
//    失效旧干净行与 DMA 期间的投机预取行；读完归还前不再重复刷写。
#define HRX_CACHE_LINE_BYTES      64u
#define HRX_CACHE_SYNC_FOR_DEVICE 0u
#define HRX_CACHE_SYNC_FOR_CPU    1u

#define HRX_CACHE_STATE_UNSYNCED  0u  // 刚分配清零，CPU 缓存可能含脏行，交给 DMA 前须清刷一次
#define HRX_CACHE_STATE_CLEAN     1u  // 已清脏，CPU 此后严格只读，不再产生脏行

typedef void (*HRX_CACHE_SYNC_FN)(void *Context, uint32_t Block, uint32_t Bytes, uint32_t Op);

typedef struct {
    uint32_t Blocks;
    uint32_t BlockBytes;
    uint32_t State[HRX_RING_MAX_BLOCKS];
} HRX_DMA_CACHE_TRACKER;

// 计算给定字节数按 64 字节缓存行向上取整的维护条数。
static __inline uint32_t HrxCacheLineCount(uint32_t Bytes)
{
    if (Bytes == 0u) {
        return 0u;
    }
    return (uint32_t)(((uint64_t)Bytes + (uint64_t)HRX_CACHE_LINE_BYTES - 1ull) /
                      (uint64_t)HRX_CACHE_LINE_BYTES);
}

static __inline void HrxDmaCacheInit(HRX_DMA_CACHE_TRACKER *Tracker, uint32_t Blocks, uint32_t BlockBytes)
{
    uint32_t i;

    if (Blocks > HRX_RING_MAX_BLOCKS) {
        Blocks = HRX_RING_MAX_BLOCKS;
    }
    Tracker->Blocks = Blocks;
    Tracker->BlockBytes = BlockBytes;
    for (i = 0u; i < HRX_RING_MAX_BLOCKS; i++) {
        Tracker->State[i] = HRX_CACHE_STATE_UNSYNCED;
    }
}

// 缓冲池分配后或 DMA 开始前：仅对尚未清脏（UNSYNCED）的块做整块维护并标记为已清脏。
// 已清脏的块在冷启动紧邻调用或池复用时直接跳过，避免整池重复清刷。
static __inline void HrxDmaCachePreparePool(HRX_DMA_CACHE_TRACKER *Tracker, HRX_CACHE_SYNC_FN SyncFn,
                                            void *Context)
{
    uint32_t i;

    for (i = 0u; i < Tracker->Blocks; i++) {
        if (Tracker->State[i] == HRX_CACHE_STATE_UNSYNCED) {
            if (SyncFn != NULL && Tracker->BlockBytes != 0u) {
                SyncFn(Context, i, Tracker->BlockBytes, HRX_CACHE_SYNC_FOR_DEVICE);
            }
            Tracker->State[i] = HRX_CACHE_STATE_CLEAN;
        }
    }
}

// DMA 帧完成并取走后、CPU 读取之前：对整块缓冲做失效维护，保证读到硬件刚写入 DRAM 的新像素。
static __inline void HrxDmaCacheBeforeCpuRead(HRX_DMA_CACHE_TRACKER *Tracker, uint32_t Block,
                                              HRX_CACHE_SYNC_FN SyncFn, void *Context)
{
    if (Block >= Tracker->Blocks) {
        return;
    }
    if (SyncFn != NULL && Tracker->BlockBytes != 0u) {
        SyncFn(Context, Block, Tracker->BlockBytes, HRX_CACHE_SYNC_FOR_CPU);
    }
    Tracker->State[Block] = HRX_CACHE_STATE_CLEAN;
}
