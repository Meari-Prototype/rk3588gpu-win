# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_jpeg_vectors.h：自制基准 JPEG 的字节与标记走读读数。

图片全部是本脚本自己编出来的，没有第三方的码流、像素或表：图样按固定算式逐样本算出（亮度
渐变 + 8x8 块台阶 + 定种线性同余的噪点，色度两组平滑渐变），基准编码器也在本脚本里（浮点
DCT、T.81 附录 K.1、K.2 的量化表按质量缩放、附录 K.3～K.6 的霍夫曼表、4:2:0、4:2:2、4:4:4
与单分量、可选的重启间隔、可省略 DHT 让解码器用缺省表、可按分量选量化表与霍夫曼表）。

`VDVJ_IMAGE` 的每个字段由本脚本自带的标记解析器从自己写出的字节里读回来（自己走段长、自己
定采样、自己数扫描、自己取表号），与探针里的 C 解析是两份实现；拒绝图的原因短名由同一份解析
器按寄存器库的判定次序推出，因此换图时字段跟着重算，不需要手改。

像素一侧没有读数要写进头文件（这个结构不放像素），但每张 ffmpeg 解得开的图都与本机 ffmpeg 的
mjpeg 解码器逐平面比过：解的尺寸与分量数要一致，逐样本与本脚本的重建（反量化 + 反 DCT）相差
不超过 LEVEL_PEAK 个灰阶，与原图样的 PSNR 不低于 PSNR_MIN。ffmpeg 只在生成时当参照解码器调用，
不随本仓库与驱动包分发。

自检（不过就报错退出、不生成）：逐图的标记走读与编码时的设定一致、拒绝图的原因是想要的那一个、
ffmpeg 解得开的图逐平面核对通过、拒绝图的帧头与包边界能被 ffprobe 走通、拼图块正好是每个 MCU 行一个
重启间隔（16 个间隔）、按 VpjSpliceBig 的算法拼出的 4096x4096 长度与 CRC32 由本脚本重算、拼图
本身也交给 ffmpeg 解一遍并逐 MCU 行比亮度。末行 `SELFCHECK OK`。

用法（ffmpeg 用 --ffmpeg 指定，缺省取 ext-src 里的 Windows x64 静态构建）：

  python -I vdecprobe_jpeg_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`--check` 只比较生成的内容与现有文件，相同返回 0、不同返回 1（不写文件）。`--keep` 留下中间的
.jpg 以便复核。
"""

import argparse
import math
import os
import struct
import subprocess
import sys
import tempfile
import zlib

# ext-src 是维护者本机放第三方参考源码与资料的目录，不随仓库发布（docs/external/ext-src.md）。根目录取
# 环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（<仓库根>\..\ext-src）。
EXT_SRC = os.environ.get("RK3588GPU_EXT_SRC") or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "ext-src"))
FFMPEG_DEFAULT = os.path.join(EXT_SRC, "ffmpeg-win64", "ffmpeg-master-latest-win64-gpl", "bin", "ffmpeg.exe")

# T.81 图 A.6 的 Z 字形次序：第 i 个系数在 8×8 块里的光栅位置。
ZIGZAG = [
    0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
]

# T.81 表 K.1（亮度）与表 K.2（色度）的量化表，按光栅次序给出。
Q_LUMA = [
    16, 11, 10, 16, 24, 40, 51, 61,
    12, 12, 14, 19, 26, 58, 60, 55,
    14, 13, 16, 24, 40, 57, 69, 56,
    14, 17, 22, 29, 51, 87, 80, 62,
    18, 22, 37, 56, 68, 109, 103, 77,
    24, 35, 55, 64, 81, 104, 113, 92,
    49, 64, 78, 87, 103, 121, 120, 101,
    72, 92, 95, 98, 112, 100, 103, 99,
]

Q_CHROMA = [
    17, 18, 24, 47, 99, 99, 99, 99,
    18, 21, 26, 66, 99, 99, 99, 99,
    24, 26, 56, 99, 99, 99, 99, 99,
    47, 66, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99,
]

# T.81 表 K.3～K.6：BITS 是码长 1～16 的码字个数，HUFFVAL 按码字次序给出。
DC_LUMA_BITS = [0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0]
DC_CHROMA_BITS = [0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0]
DC_VALS = [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]
AC_LUMA_BITS = [0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7D]
AC_LUMA_VALS = [
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07,
    0x22, 0x71, 0x14, 0x32, 0x81, 0x91, 0xA1, 0x08, 0x23, 0x42, 0xB1, 0xC1, 0x15, 0x52, 0xD1, 0xF0,
    0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0A, 0x16, 0x17, 0x18, 0x19, 0x1A, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2A, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48, 0x49,
    0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69,
    0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89,
    0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7,
    0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3, 0xC4, 0xC5,
    0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA, 0xE1, 0xE2,
    0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF1, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8,
    0xF9, 0xFA,
]
AC_CHROMA_BITS = [0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77]
AC_CHROMA_VALS = [
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71,
    0x13, 0x22, 0x32, 0x81, 0x08, 0x14, 0x42, 0x91, 0xA1, 0xB1, 0xC1, 0x09, 0x23, 0x33, 0x52, 0xF0,
    0x15, 0x62, 0x72, 0xD1, 0x0A, 0x16, 0x24, 0x34, 0xE1, 0x25, 0xF1, 0x17, 0x18, 0x19, 0x1A, 0x26,
    0x27, 0x28, 0x29, 0x2A, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4A, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5A, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68,
    0x69, 0x6A, 0x73, 0x74, 0x75, 0x76, 0x77, 0x78, 0x79, 0x7A, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87,
    0x88, 0x89, 0x8A, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99, 0x9A, 0xA2, 0xA3, 0xA4, 0xA5,
    0xA6, 0xA7, 0xA8, 0xA9, 0xAA, 0xB2, 0xB3, 0xB4, 0xB5, 0xB6, 0xB7, 0xB8, 0xB9, 0xBA, 0xC2, 0xC3,
    0xC4, 0xC5, 0xC6, 0xC7, 0xC8, 0xC9, 0xCA, 0xD2, 0xD3, 0xD4, 0xD5, 0xD6, 0xD7, 0xD8, 0xD9, 0xDA,
    0xE2, 0xE3, 0xE4, 0xE5, 0xE6, 0xE7, 0xE8, 0xE9, 0xEA, 0xF2, 0xF3, 0xF4, 0xF5, 0xF6, 0xF7, 0xF8,
    0xF9, 0xFA,
]

# 自定的 DC 表 0：bits[1] 为 0（标准表 K.3 是 1），12 个码字仍覆盖类别 0～11，前缀码合法但不
# 完备。crtab0 用它把 HuffBitsDc01 这个判据变成 0。
DC_CUSTOM_BITS = [1, 0, 2, 2, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0]

LEVEL_PEAK = 3          # 与 ffmpeg 的解码结果允许的最大差（两边反 DCT 的舍入不同）
PSNR_MIN = 28.0         # 与原始图样的 PSNR 下限（dB），低于它就是编错了图

# 十张解码图。sub 是采样（420、422、444、400），seed 决定图样，q 是量化质量，dri 是重启间隔
# （MCU 数，0 = 没有 DRI），dht 为 0 时不写 DHT（解码器按 T.81 附录 K 的缺省表解）。
IMAGES = [
    dict(name="jpeg-testorig", w=227, h=149, sub="420", q=80, seed=0x51D0C0DE,
         source="自制基准图：4:2:0，质量 80，DHT 取 T.81 K.3～K.6"),
    dict(name="jpeg-ticket267", w=1280, h=720, sub="422", q=78, seed=0x6B2F1C41,
         dri=10, source="自制 4:2:2 大图：质量 78，每 10 个 MCU 一段重启（DRI 10）"),
    dict(name="jpeg-image-small", w=400, h=225, sub="422", q=74, seed=0x2C7E5A11,
         app_bytes=9700, source="自制 4:2:2：SOS 前带 9,700 字节自制 APP2 段（大段头的走读）"),
    dict(name="jpeg-mjpeg-field", w=468, h=156, sub="422", q=70, seed=0x33A0F10B,
         dht=False, source="自制 4:2:2 不带 DHT：解码器按 T.81 附录 K 的缺省霍夫曼表解"),
    dict(name="jpeg-landscape5", w=200, h=300, sub="420", q=76, seed=0x7B9C2D63,
         one_quant=True, source="自制 4:2:0 竖图：三个分量共用 0 号量化表（只有一张 DQT）"),
    dict(name="jpeg-20242", w=807, h=538, sub="420", q=74, seed=0x4C51E2F7,
         trailing=6, source="自制 4:2:0 奇尺寸（807x538，右、下各有一个不满的 MCU）：EOI 之后另补 6 字节"),
    dict(name="jpeg-ycbcr444", w=227, h=149, sub="444", q=80, seed=0x1F8E0D35,
         source="自制 4:4:4：三个分量都是 1x1 采样"),
    dict(name="jpeg-ycbcr420-dri4", w=227, h=149, sub="420", q=78, seed=0x60D71A29,
         dri=4, source="自制 4:2:0：每个 MCU 四段重启（DRI 4，RST0～RST7 轮转）"),
    dict(name="jpeg-gray", w=227, h=149, sub="400", q=80, seed=0x2E4B93C5,
         source="自制单分量图（灰度）：只有 0 号量化表与 0 号霍夫曼表"),
    dict(name="jpeg-crtab0", w=227, h=149, sub="420", q=78, seed=0x5A93B7D1,
         cr_tables=(1, 0), cr_quant=0, dc0_custom=True,
         source="自制 4:2:0：Cr 用 1 号 DC 表与 0 号 AC 表、量化表 0；DC 表 0 自定（bits[1] = 0）"),
]

# 拼图块：256x256、4:2:0、每个 MCU 行一个重启间隔（DRI = 16 = 宽 / 16），VpjSpliceBig 的前提。
TILE = dict(name="jpeg-tile", w=256, h=256, sub="420", q=72, seed=0x1234ABCD, dri=16,
            source="自制 4:2:0 拼图块：每个 MCU 行一个重启间隔（DRI 16）")

# 四张拒绝图。kind 决定结构怎么拼，reason 是寄存器库应回的原因短名。
REJECTS = [
    dict(name="jpeg-reject-arith", w=227, h=149, sub="420", q=78, seed=0x71C2B405,
         kind="arith", reason="SOF",
         source="自制算术编码图（SOF9 + DAC）：熵编码段是占位字节，库在 SOF 处就拒"),
    dict(name="jpeg-reject-12bit", w=640, h=480, sub="400", q=48, seed=0x2143FE07,
         kind="12bit", reason="BIT_DEPTH",
         source="自制 12 位单分量图（SOF1，量化表 Pq 为 1）：库按精度拒"),
    dict(name="jpeg-reject-progressive", w=64, h=43, sub="444", q=78, seed=0x3D8A6C29,
         kind="progressive", reason="MULTI_SCAN",
         source="自制渐进图（SOF2，四个扫描：三个分量的 DC 一个，Y、Cb、Cr 的 AC 各一个）"),
    dict(name="jpeg-reject-truncated", w=200, h=120, sub="420", q=78, seed=0x0BADF00D,
         kind="truncated", reason="SCAN",
         source="自制的半张图：写完帧头后在 SOS 段的最后一个字节前截断，熵编码段与 EOI 都没有"),
]


def lcg(seed):
    """定种线性同余：样本只由种子与次序决定，重跑同一份字节。"""
    state = seed & 0xFFFFFFFF

    def nxt():
        nonlocal state
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        return (state >> 16) & 0xFF

    return nxt


def pattern(seed, width, height):
    """全分辨率的 (Y, Cb, Cr)：亮度渐变 + 8x8 块台阶 + 定种噪点，色度两组平滑的台阶。

    噪点只加在亮度上：色度带噪点会让色度 AC 系数变多，文件大而信息少。
    """
    noise = lcg(0x4A50C0DE ^ ((seed * 2654435761) & 0xFFFFFFFF))
    y = bytearray(width * height)
    cb = bytearray(width * height)
    cr = bytearray(width * height)
    for row in range(height):
        base_row = row * width
        for col in range(width):
            value = 20 + ((col * 2 + row * 3) >> 2) % 180
            value += 10 if ((col >> 3) ^ (row >> 3)) & 1 else 0
            y[base_row + col] = (value + (noise() >> 5) - 4) & 0xFF
            cb[base_row + col] = (72 + ((col + (row >> 1)) >> 3) % 60 + seed * 3) & 0xFF
            cr[base_row + col] = (176 - ((row + (col >> 1)) >> 3) % 60 - seed * 3) & 0xFF
    return y, cb, cr


def components_of(spec):
    """分量的 (标识, H, V, 量化表号, DC 表号, AC 表号)；H、V 是采样因子。"""
    sub = spec["sub"]
    if sub == "400":
        return [(1, 1, 1, 0, 0, 0)]
    h0, v0 = {"420": (2, 2), "422": (2, 1), "444": (1, 1)}[sub]
    chroma_quant = 0 if spec.get("one_quant") else 1
    cr_dc, cr_ac = spec.get("cr_tables", (1, 1))
    return [(1, h0, v0, 0, 0, 0),
            (2, 1, 1, chroma_quant, 1, 1),
            (3, 1, 1, spec.get("cr_quant", chroma_quant), cr_dc, cr_ac)]


def scale_quant(base, quality):
    """IJG 的质量缩放：质量 50 时等于 K.1、K.2 原值，越大越细。"""
    scale = 5000 // quality if quality < 50 else 200 - quality * 2
    return [min(255, max(1, (value * scale + 50) // 100)) for value in base]


# 8×8 的 DCT 基：COS[u][x] = C(u) / 2 * cos((2x + 1) u π / 16)。
COS = [[(math.sqrt(0.125) if u == 0 else 0.5) * math.cos((2 * x + 1) * u * math.pi / 16.0)
        for x in range(8)] for u in range(8)]


def fdct(block):
    """8×8 的前向 DCT（行、列各一遍）；block 是 64 个已减 128 的样本，返回光栅次序的系数。"""
    rows = [block[0:8], block[8:16], block[16:24], block[24:32],
            block[32:40], block[40:48], block[48:56], block[56:64]]
    tmp = [[sum(COS[u][x] * row[x] for x in range(8)) for u in range(8)] for row in rows]
    out = [0.0] * 64
    for u in range(8):
        col = [tmp[r][u] for r in range(8)]
        for v in range(8):
            basis = COS[v]
            out[v * 8 + u] = sum(basis[i] * col[i] for i in range(8))
    return out


def idct(coef):
    """反 DCT：只用于核对像素（与 ffmpeg 的解码结果比），不进头文件。"""
    tmp = [[0.0] * 8 for _ in range(8)]
    for v in range(8):
        row = coef[v * 8:(v + 1) * 8]
        for x in range(8):
            tmp[v][x] = sum(COS[u][x] * row[u] for u in range(8))
    out = [0] * 64
    for y in range(8):
        for x in range(8):
            out[y * 8 + x] = sum(COS[v][y] * tmp[v][x] for v in range(8))
    return out


def qround(value, step):
    """按 T.81 A.3.3 取整：就近取整，.5 远离 0。"""
    x = value / step
    return int(math.floor(x + 0.5)) if x >= 0 else -int(math.floor(-x + 0.5))


def magnitude(value):
    return abs(value).bit_length()


def codes_of(bits, vals):
    """T.81 图 C.2 的规则：按码长递增给出每个符号的码与码长。"""
    table = {}
    code = 0
    at = 0
    for length in range(1, 17):
        for _ in range(bits[length - 1]):
            table[vals[at]] = (code, length)
            code += 1
            at += 1
        code <<= 1
    return table


class Entropy(object):
    """熵编码段的位写入：整字节落盘，0xFF 之后补一个 0x00（T.81 B.1.1.5 的字节填充）。"""

    def __init__(self):
        self.data = bytearray()
        self.acc = 0
        self.bits = 0

    def put(self, value, count):
        for shift in range(count - 1, -1, -1):
            self.acc = (self.acc << 1) | ((value >> shift) & 1)
            self.bits += 1
            if self.bits == 8:
                byte = self.acc & 0xFF
                self.data.append(byte)
                if byte == 0xFF:
                    self.data.append(0x00)
                self.acc = 0
                self.bits = 0

    def flush(self):
        """补齐到字节边界（T.81 F.1.2.3：补 1）。"""
        if self.bits:
            self.put((1 << (8 - self.bits)) - 1, 8 - self.bits)


def emit_dc(e, table, diff):
    size = magnitude(diff)
    if size not in table:
        raise SystemExit("DC 类别 %u 不在表里" % size)
    code, length = table[size]
    e.put(code, length)
    if size:
        e.put(diff if diff > 0 else diff + (1 << size) - 1, size)


def emit_ac(e, table, zz):
    """AC 系数（Z 字形第 1～63 个），末尾补 EOB。"""
    run = 0
    for k in range(1, 64):
        value = zz[k]
        if value == 0:
            run += 1
            continue
        while run > 15:
            code, length = table[0xF0]
            e.put(code, length)
            run -= 16
        size = magnitude(value)
        symbol = (run << 4) | size
        if symbol not in table:
            raise SystemExit("AC 符号 0x%02X 不在表里" % symbol)
        code, length = table[symbol]
        e.put(code, length)
        e.put(value if value > 0 else value + (1 << size) - 1, size)
        run = 0
    if run:
        code, length = table[0x00]
        e.put(code, length)


def segment(marker, body):
    return b"\xff" + bytes([marker]) + struct.pack(">H", len(body) + 2) + body


def jfif():
    """APP0 的 JFIF 标识段：版本 1.1、单位 0、密度 1:1，没有缩略图。"""
    return segment(0xE0, b"JFIF\x00" + bytes([1, 1, 0]) + struct.pack(">HH", 1, 1) + bytes([0, 0]))


def app_filler(count, seed):
    """自制 APP2 填充段：字节取 0x01～0xFE，段里不会出现 FF（走读只看段长）。"""
    if count <= 0:
        return b""
    nxt = lcg(seed ^ 0x5BD1E995)
    return segment(0xE2, bytes(1 + (nxt() % 0xFE) for _ in range(count)))


def quant_tables(spec):
    """这张图用到的量化表：表号 → 光栅次序的 64 个步长。

    12 位图的样本放大到 0～4080，量化步长跟着乘同样的倍数，量化后的系数与 8 位图逐项相同。
    """
    mult = spec.get("qscale", 1)
    tables = {}
    for _, _, _, tq, _, _ in components_of(spec):
        if tq not in tables:
            tables[tq] = [min(65535, value * mult)
                          for value in scale_quant(Q_LUMA if tq == 0 else Q_CHROMA, spec["q"])]
    return tables


def huff_tables(spec):
    """要写进 DHT 的内容：(类别, 表号) → (BITS, HUFFVAL)，只含第一个 SOS 引用到的表。"""
    dc0 = DC_CUSTOM_BITS if spec.get("dc0_custom") else DC_LUMA_BITS
    tables = {}
    for _, _, _, _, td, ta in components_of(spec):
        tables.setdefault((0, td), (dc0 if td == 0 else DC_CHROMA_BITS, DC_VALS))
        tables.setdefault((1, ta), (AC_LUMA_BITS if ta == 0 else AC_CHROMA_BITS,
                                    AC_LUMA_VALS if ta == 0 else AC_CHROMA_VALS))
    return tables


def dqt_segment(spec):
    tables = quant_tables(spec)
    body = bytearray()
    for tq in sorted(tables):
        if spec.get("q_precision", 0):
            body.append(0x10 | tq)
            for k in range(64):
                body += struct.pack(">H", tables[tq][ZIGZAG[k]])
        else:
            body.append(tq)
            for k in range(64):
                body.append(tables[tq][ZIGZAG[k]])
    return segment(0xDB, bytes(body))


def dht_segment(spec):
    tables = huff_tables(spec)
    body = bytearray()
    for key in sorted(tables):
        bits, vals = tables[key]
        body.append((key[0] << 4) | key[1])
        body += bytes(bits)
        body += bytes(vals)
    return segment(0xC4, bytes(body))


def sof_segment(spec, marker=0xC0, precision=8):
    comps = components_of(spec)
    body = bytearray([precision])
    body += struct.pack(">HH", spec["h"], spec["w"])
    body.append(len(comps))
    for cid, hs, vs, tq, _, _ in comps:
        body += bytes([cid, (hs << 4) | vs, tq])
    return segment(marker, bytes(body))


def sos_segment(comps, ss=0, se=63, ah=0, al=0, override=None):
    body = bytearray([len(comps)])
    for index, comp in enumerate(comps):
        body += bytes([comp["id"],
                       override[index] if override else (comp["td"] << 4) | comp["ta"]])
    body += bytes([ss, se, (ah << 4) | al])
    return segment(0xDA, bytes(body))


def average(src, width, height, hs, vs, pw, ph):
    """把全分辨率样本按 H、V 取平均成该分量的平面；越界坐标夹到边缘（补齐块用它）。"""
    out = bytearray(pw * ph)
    if hs == 1 and vs == 1:
        for row in range(ph):
            source = min(height - 1, row) * width
            target = row * pw
            for col in range(pw):
                out[target + col] = src[source + min(width - 1, col)]
        return out
    area = hs * vs
    for row in range(ph):
        target = row * pw
        base_row = min(height - 1, row * vs)
        for col in range(pw):
            base_col = min(width - 1, col * hs)
            acc = 0
            for dy in range(vs):
                base = min(height - 1, base_row + dy) * width
                for dx in range(hs):
                    acc += src[base + min(width - 1, base_col + dx)]
            out[target + col] = (acc + area // 2) // area
    return out


def build_planes(spec):
    """按分量算出补齐到 MCU 网格的样本平面，返回 (分量表, MCU 列数, MCU 行数)。"""
    width, height = spec["w"], spec["h"]
    factors = components_of(spec)
    hmax = max(c[1] for c in factors)
    vmax = max(c[2] for c in factors)
    mcu_w, mcu_h = 8 * hmax, 8 * vmax
    mcu_cols = (width + mcu_w - 1) // mcu_w
    mcu_rows = (height + mcu_h - 1) // mcu_h
    y, cb, cr = pattern(spec["seed"], width, height)
    full = {1: y}
    if len(factors) > 1:
        full = {1: y, 2: cb, 3: cr}
    tables = quant_tables(spec)
    comps = []
    for cid, hs, vs, tq, td, ta in factors:
        pw, ph = mcu_cols * hs * 8, mcu_rows * vs * 8
        plane = average(full[cid], width, height, hs, vs, pw, ph)
        if spec.get("sample_scale", 1) != 1:
            plane = [value * spec["sample_scale"] for value in plane]
        comps.append(dict(id=cid, h=hs, v=vs, tq=tq, td=td, ta=ta, pw=pw, ph=ph,
                          cw=(width * hs + hmax - 1) // hmax,
                          ch=(height * vs + vmax - 1) // vmax,
                          qtable=tables[tq], plane=plane))
    return comps, mcu_cols, mcu_rows


def blocks_of(comp, shift=128):
    """按 8×8 分块、减掉电平位移、DCT、按表量化，返回 Z 字形次序的系数（第 0 行在前）。"""
    pw = comp["pw"]
    qtable = comp["qtable"]
    rows = []
    for by in range(comp["ph"] // 8):
        line = []
        for bx in range(pw // 8):
            block = []
            for yy in range(8):
                base = (by * 8 + yy) * pw + bx * 8
                block.extend(comp["plane"][base:base + 8])
            coef = fdct([value - shift for value in block])
            line.append([qround(coef[ZIGZAG[k]], qtable[ZIGZAG[k]]) for k in range(64)])
        rows.append(line)
    return rows


def rebuild(comp, shift=128, limit=255):
    """反量化 + 反 DCT 得到重建的样本平面（只用于核对像素，不写进头文件）。"""
    qtable = comp["qtable"]
    out = bytearray(comp["pw"] * comp["ph"]) if limit == 255 else [0] * (comp["pw"] * comp["ph"])
    for by, line in enumerate(comp["blocks"]):
        for bx, zz in enumerate(line):
            coef = [0.0] * 64
            for k in range(64):
                coef[ZIGZAG[k]] = zz[k] * qtable[ZIGZAG[k]]
            samples = idct(coef)
            for yy in range(8):
                base = (by * 8 + yy) * comp["pw"] + bx * 8
                for xx in range(8):
                    value = int(math.floor(samples[yy * 8 + xx] + shift + 0.5))
                    out[base + xx] = 0 if value < 0 else (limit if value > limit else value)
    return out


def tables_by_class(spec):
    dc = {}
    ac = {}
    for (tc, th), (bits, vals) in huff_tables(spec).items():
        (dc if tc == 0 else ac)[th] = codes_of(bits, vals)
    return dc, ac


def encode_baseline(spec, comps, mcu_cols, mcu_rows):
    """顺序编码：一个扫描，可选的重启间隔（间隔之间插 RST0～RST7，DC 预测从 0 重起）。"""
    tables_dc, tables_ac = tables_by_class(spec)
    dri = spec.get("dri", 0)
    total = mcu_cols * mcu_rows
    e = Entropy()
    pred = {comp["id"]: 0 for comp in comps}
    done = 0
    for my in range(mcu_rows):
        for mx in range(mcu_cols):
            for comp in comps:
                for by in range(comp["v"]):
                    for bx in range(comp["h"]):
                        zz = comp["blocks"][my * comp["v"] + by][mx * comp["h"] + bx]
                        emit_dc(e, tables_dc[comp["td"]], zz[0] - pred[comp["id"]])
                        pred[comp["id"]] = zz[0]
                        emit_ac(e, tables_ac[comp["ta"]], zz)
            done += 1
            if dri and (done % dri == 0) and (done != total):
                e.flush()
                e.data += b"\xff" + bytes([0xD0 + ((done // dri - 1) & 7)])
                pred = {comp["id"]: 0 for comp in comps}
    e.flush()
    return bytes(e.data)


def encode_progressive(spec, comps, mcu_cols, mcu_rows):
    """渐进编码：DC 一个交错扫描，Y、Cb、Cr 各一个 AC 扫描（不交错，一块一个 MCU）。

    只有这一种扫描脚本来得上：不交错扫描的块数与交错扫描补出来的块数在 4:4:4 上相等，
    所以这里的图必须是 4:4:4（拒绝图就是这样定的）。
    """
    tables_dc, tables_ac = tables_by_class(spec)
    out = bytearray()
    e = Entropy()
    pred = {comp["id"]: 0 for comp in comps}
    for my in range(mcu_rows):
        for mx in range(mcu_cols):
            for comp in comps:
                for by in range(comp["v"]):
                    for bx in range(comp["h"]):
                        zz = comp["blocks"][my * comp["v"] + by][mx * comp["h"] + bx]
                        emit_dc(e, tables_dc[comp["td"]], zz[0] - pred[comp["id"]])
                        pred[comp["id"]] = zz[0]
    e.flush()
    out += sos_segment(comps, ss=0, se=0) + bytes(e.data)
    for comp in comps:
        e = Entropy()
        for by in range(comp["ph"] // 8):
            for bx in range(comp["pw"] // 8):
                emit_ac(e, tables_ac[comp["ta"]], comp["blocks"][by][bx])
        e.flush()
        out += sos_segment([comp], ss=1, se=63) + bytes(e.data)
    return bytes(out)


def placeholder(spec, count):
    """占位熵编码数据：0xFF 之后照样补 0x00，段里不会冒出标记，末尾落在整字节上。"""
    nxt = lcg(spec["seed"] ^ 0x9E3779B9)
    out = bytearray()
    while len(out) < count:
        byte = nxt()
        out.append(byte)
        if byte == 0xFF:
            out.append(0x00)
    return bytes(out)


def encode_image(spec):
    """按 kind 编出一张图的字节；分量与系数留在 spec 上供自检核对像素。"""
    kind = spec.get("kind", "baseline")
    if kind == "12bit":
        # 12 位图按 T.81 的电平位移取 2048，样本与量化步长同步放大，量化后的系数与 8 位图相同。
        spec["sample_scale"] = 16
        spec["qscale"] = 16
        spec["shift"] = 2048
        spec["limit"] = 4095
        spec["q_precision"] = 1
    comps, mcu_cols, mcu_rows = build_planes(spec)
    for comp in comps:
        comp["blocks"] = blocks_of(comp, spec.get("shift", 128))
    spec["comps"] = comps
    out = bytearray(b"\xff\xd8")
    out += jfif()
    if kind == "baseline":
        out += app_filler(spec.get("app_bytes", 0), spec["seed"])
        out += dqt_segment(spec)
        if spec.get("dht", True):
            out += dht_segment(spec)
        out += sof_segment(spec)
        if spec.get("dri", 0):
            out += segment(0xDD, struct.pack(">H", spec["dri"]))
        out += sos_segment(comps)
        out += encode_baseline(spec, comps, mcu_cols, mcu_rows)
        out += b"\xff\xd9"
        out += bytes(spec.get("trailing", 0))
    elif kind == "progressive":
        out += dqt_segment(spec)
        out += dht_segment(spec)
        out += sof_segment(spec, marker=0xC2)
        out += encode_progressive(spec, comps, mcu_cols, mcu_rows)
        out += b"\xff\xd9"
    elif kind == "arith":
        # 算术编码：本脚本没有 QM 编码器，段结构与表手拼到 SOS 为止，熵编码段是占位字节。
        out += dqt_segment(spec)
        out += segment(0xCC, bytes([0x00, 0x00, 0x10, 0x00]))     # DAC：DC、AC 各一组条件表
        out += sof_segment(spec, marker=0xC9)
        out += sos_segment(comps, override=[0x00, 0x11, 0x11])
        out += placeholder(spec, 3900)
        out += b"\xff\xd9"
    elif kind == "12bit":
        out += dqt_segment(spec)
        out += dht_segment(spec)
        out += sof_segment(spec, marker=0xC1, precision=12)
        out += sos_segment(comps)
        out += encode_baseline(spec, comps, mcu_cols, mcu_rows)
        out += b"\xff\xd9"
    elif kind == "truncated":
        # 只写帧头与 SOS 段，再把 SOS 段的最后一个字节（Ah/Al）截掉：段长因此比文件剩下的字节多，
        # 库按 sos.length 拒。少截一格（整段齐）库会往后找熵编码段并在余量里补 EOI 而接受。
        out += dqt_segment(spec)
        out += dht_segment(spec)
        out += sof_segment(spec)
        out += sos_segment(comps)
        out = out[:-1]
    else:
        raise SystemExit("%s：不认识的 kind %s" % (spec["name"], kind))
    return bytes(out)


# ---- 自带的标记解析器（与仓库里的 C 解析是两份实现） ----------------------------------------


def entropy_end(data, pos):
    """熵编码段到下一个不是填充（FF 00）也不是 RSTn 的标记为止。"""
    while pos + 1 < len(data):
        if data[pos] == 0xFF and data[pos + 1] != 0x00 and not (0xD0 <= data[pos + 1] <= 0xD7):
            return pos
        pos += 1
    return len(data)


def parse(data):
    """从 SOI 起按段长逐段走一遍，返回 VDVJ_IMAGE 的字段。"""
    info = dict(width=0, height=0, components=0, precision=0, sof=0, sos=0, scans=0, restart=0,
                have_huff=0, have_qm=0, eoi=0, ids=[], tq=[], hv=[], dc_bits0=0, sos_ids=[],
                sos_tables=[], sos_len=0, sos_ns=0, ss=0, se=0, ahal=0, dqt={}, dht={})
    if len(data) < 4 or data[0] != 0xFF or data[1] != 0xD8:
        raise SystemExit("码流不以 SOI 开头")
    pos = 2
    while pos + 1 < len(data):
        if data[pos] != 0xFF:
            raise SystemExit("偏移 %u 的字节 0x%02X 不是标记" % (pos, data[pos]))
        while pos + 1 < len(data) and data[pos + 1] == 0xFF:
            pos += 1
        marker = data[pos + 1]
        if marker == 0xD9:
            info["eoi"] = pos + 2
            break
        if marker == 0xD8 or marker == 0x01 or 0xD0 <= marker <= 0xD7:
            pos += 2
            continue
        if pos + 4 > len(data):
            raise SystemExit("偏移 %u 的标记 FF %02X 没有段长" % (pos, marker))
        length = (data[pos + 2] << 8) | data[pos + 3]
        if length < 2:
            raise SystemExit("偏移 %u 的段 FF %02X 段长 %u 太小" % (pos, marker, length))
        # SOS 段长比文件剩下的字节多，是截断用例的那一种形态（寄存器库按 sos.length 拒），
        # 其余标记的段长越过末尾就是码流不成立。
        short = pos + 2 + length > len(data)
        if short and marker != 0xDA:
            raise SystemExit("偏移 %u 的段 FF %02X 段长 %u 越过末尾" % (pos, marker, length))
        body = pos + 4
        body_len = min(length - 2, len(data) - body)
        if marker == 0xDB:
            at = 0
            while at < body_len:
                pq, tq = data[body + at] >> 4, data[body + at] & 15
                step = 128 if pq else 64
                if at + 1 + step > body_len:
                    raise SystemExit("DQT 的表 %u 放不下" % tq)
                info["dqt"][tq] = [
                    ((data[body + at + 1 + 2 * k] << 8) | data[body + at + 2 + 2 * k]) if pq
                    else data[body + at + 1 + k] for k in range(64)]
                info["have_qm"] = 1
                at += 1 + step
        elif marker == 0xC4:
            at = 0
            while at < body_len:
                tc, th = data[body + at] >> 4, data[body + at] & 15
                if at + 17 > body_len:
                    raise SystemExit("DHT 的表 %u 放不下" % th)
                bits = list(data[body + at + 1:body + at + 17])
                count = sum(bits)
                if at + 17 + count > body_len:
                    raise SystemExit("DHT 的表 %u 有 %u 个值放不下" % (th, count))
                info["dht"][(tc, th)] = (bits, list(data[body + at + 17:body + at + 17 + count]))
                info["have_huff"] = 1
                at += 17 + count
        elif 0xC0 <= marker <= 0xCF and marker not in (0xC4, 0xC8, 0xCC):
            if body_len < 6:
                raise SystemExit("SOF%X 段只有 %u 字节" % (marker - 0xC0, body_len))
            nf = data[body + 5]
            if nf == 0 or body_len < 6 + 3 * nf:
                raise SystemExit("SOF%X 的分量数 %u 放不下" % (marker - 0xC0, nf))
            info["sof"] = marker
            info["precision"] = data[body]
            info["height"] = (data[body + 1] << 8) | data[body + 2]
            info["width"] = (data[body + 3] << 8) | data[body + 4]
            info["components"] = nf
            info["ids"] = [data[body + 6 + 3 * i] for i in range(nf)]
            info["hv"] = [(data[body + 7 + 3 * i] >> 4, data[body + 7 + 3 * i] & 15)
                          for i in range(nf)]
            info["tq"] = [data[body + 8 + 3 * i] for i in range(nf)]
        elif marker == 0xDD:
            if body_len < 2:
                raise SystemExit("DRI 段只有 %u 字节" % body_len)
            info["restart"] = (data[body] << 8) | data[body + 1]
        elif marker == 0xDA:
            if info["scans"] == 0:
                ns = data[body] if body_len else 0
                info["sos"] = pos
                info["sos_len"] = length
                info["sos_ns"] = ns
                if ns >= 1 and body_len >= 1 + 2 * ns:
                    info["sos_ids"] = [data[body + 1 + 2 * i] for i in range(ns)]
                    info["sos_tables"] = [data[body + 2 + 2 * i] for i in range(ns)]
                at = body + 1 + 2 * ns
                if at + 3 <= body + body_len:
                    info["ss"], info["se"], info["ahal"] = data[at], data[at + 1], data[at + 2]
            info["scans"] += 1
            if short:
                break                      # SOS 段自己就越过末尾：没有熵编码段，也没有 EOI
            pos = entropy_end(data, body + body_len)
            continue
        pos += 4 + body_len
    if info["scans"] == 0:
        raise SystemExit("整份数据没有 SOS")
    if info["dht"].get((0, 0)):
        info["dc_bits0"] = info["dht"][(0, 0)][0][1]
    info["sampling"] = sampling_of(info)
    return info


def sampling_of(info):
    """按 SOF 的采样因子定采样：0 = 4:2:0，1 = 4:2:2，2 = 4:4:4，3 = 单分量，4 = 其它。"""
    hv = info["hv"]
    if info["components"] == 1:
        return 3
    if info["components"] == 3 and hv[1] == (1, 1) and hv[2] == (1, 1):
        if hv[0] == (2, 2):
            return 0
        if hv[0] == (2, 1):
            return 1
        if hv[0] == (1, 1):
            return 2
    return 4


def library_reason(data, info):
    """按寄存器库 vcodec_jpeg_build 的判定次序给出原因短名（解码图为 OK）。

    次序：分量数、精度、尺寸、扫描数、SOS 段（标记、段长、Ns、Ss/Se/AhAl、分量标识、表号）、
    SOF（标记、精度、分量数、采样因子）、量化表号、霍夫曼表的大小。库的第 4 步核的是调用方
    给的采样（由 Y 的因子推出，永远落在三档里），这里因此不判。
    """
    if info["components"] not in (1, 3):
        return "COMPONENTS"
    if info["precision"] != 8:
        return "BIT_DEPTH"
    if not 16 <= info["width"] <= 4096 or not 16 <= info["height"] <= 4096:
        return "SIZE"
    if info["scans"] > 1:
        return "MULTI_SCAN"
    if info["sos"] + 4 > len(data) or data[info["sos"]] != 0xFF or data[info["sos"] + 1] != 0xDA:
        return "SCAN"
    if info["sos_len"] < 6 or info["sos"] + 2 + info["sos_len"] > len(data):
        return "SCAN"
    if info["sos_len"] != 6 + 2 * info["sos_ns"]:
        return "SCAN"
    if info["sos_ns"] != info["components"]:
        return "SOS_PARAM"
    if info["ss"] != 0 or info["se"] != 63 or info["ahal"] != 0:
        return "SOS_PARAM"
    for index, cid in enumerate(info["sos_ids"]):
        if cid != info["ids"][index]:
            return "SOS_PARAM"
        if (info["sos_tables"][index] >> 4) > 1 or (info["sos_tables"][index] & 15) > 1:
            return "SOS_PARAM"
    if info["sof"] != 0xC0:
        return "SOF"
    if info["components"] != info["sos_ns"]:
        return "SOF"
    if info["components"] == 3:
        want = {0: (2, 2), 1: (2, 1), 2: (1, 1)}.get(info["sampling"])
        if info["hv"][0] != want or info["hv"][1] != (1, 1) or info["hv"][2] != (1, 1):
            return "SOF"
    for tq in info["tq"]:
        if tq > 3:
            return "QTABLE"
        if info["have_qm"] == 0 and tq > 1:
            return "QTABLE"
        if info["have_qm"] and not any(info["dqt"].get(tq, [0])):
            return "QTABLE"
    for index in range(info["sos_ns"]):
        tdta = info["sos_tables"][index]
        dc = info["dht"].get((0, tdta >> 4))
        ac = info["dht"].get((1, tdta & 15))
        if dc is None or ac is None:
            continue                       # 没有 DHT 时库用缺省表，不核大小
        if sum(dc[0]) == 0 or sum(dc[0]) > 12:
            return "HUFFMAN"
        if sum(ac[0]) == 0 or sum(ac[0]) > 162:
            return "HUFFMAN"
    return "OK"


def splice_big(tile, size):
    """按 VpjSpliceBig 的算法拼大图，返回 (字节, 长度, CRC32, SOS 偏移)。

    与探针里的 C 实现同一取法：帧头（SOI 到 SOS 段末）照抄、SOF 的宽高换成 size，第 r 个
    MCU 行用拼图块第 r % 行数 个重启间隔，间隔之间按序插 RST0～RST7，末尾一个 EOI。C 那份是
    单测的被测对象，这里重算的长度与 CRC32 是它的期望值来源。
    """
    info = parse(tile)
    if info["sampling"] != 0 or info["scans"] != 1 or info["width"] % 16 or info["height"] % 16:
        raise SystemExit("拼图块不是 4:2:0 的单扫描整 MCU 图")
    if info["restart"] != info["width"] // 16:
        raise SystemExit("拼图块的重启间隔 %u 与每行 MCU 数 %u 不同"
                         % (info["restart"], info["width"] // 16))
    head = info["sos"] + 2 + info["sos_len"]
    sof = None
    pos = 2
    while pos < info["sos"]:
        if tile[pos + 1] == 0xC0:
            sof = pos
        pos += 2 + ((tile[pos + 2] << 8) | tile[pos + 3])
    if sof is None:
        raise SystemExit("拼图块没有 SOF0")
    intervals = []
    start = head
    pos = head
    while pos + 1 < len(tile):
        if tile[pos] == 0xFF and 0xD0 <= tile[pos + 1] <= 0xD7:
            intervals.append(tile[start:pos])
            pos += 2
            start = pos
            continue
        if tile[pos] == 0xFF and tile[pos + 1] == 0xD9:
            break
        pos += 1
    intervals.append(tile[start:pos])
    rows = info["height"] // 16
    if len(intervals) != rows:
        raise SystemExit("拼图块有 %u 个重启间隔，MCU 行是 %u" % (len(intervals), rows))
    out = bytearray(tile[:head])
    out[sof + 5], out[sof + 6] = (size >> 8) & 0xFF, size & 0xFF
    out[sof + 7], out[sof + 8] = (size >> 8) & 0xFF, size & 0xFF
    placed = 0
    for row in range(size // 16):
        for _ in range(size // info["width"]):
            if placed:
                out += b"\xff" + bytes([0xD0 + ((placed - 1) & 7)])
            out += intervals[row % rows]
            placed += 1
    out += b"\xff\xd9"
    return bytes(out), len(out), zlib.crc32(bytes(out)) & 0xFFFFFFFF, info["sos"]


# ---- 参照解码器的核对 ----------------------------------------------------------------------


def run(cmd, stdin_bytes=None):
    proc = subprocess.run(cmd, input=stdin_bytes, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        sys.stderr.write("command failed (%d): %s\n%s\n"
                         % (proc.returncode, " ".join(cmd), proc.stderr.decode("utf-8", "replace")))
        return None, proc.stderr.decode("utf-8", "replace")
    return proc.stdout, ""


PIX_FMT = {"420": "yuv420p", "422": "yuv422p", "444": "yuv444p", "400": "gray"}


def ffmpeg_decode(ffmpeg, path, sub):
    """用 ffmpeg 的 mjpeg 解码器解成原采样的平面（不做色度重采样）。"""
    return run([ffmpeg, "-hide_banner", "-loglevel", "error", "-i", path, "-frames:v", "1",
                "-f", "rawvideo", "-pix_fmt", PIX_FMT[sub], "-"])


def decode_samples(ffmpeg, path, spec):
    """解出一张图的像素：8 位图取原采样平面，12 位图取 16 位灰度（ffmpeg 的输出放大 16 倍）。"""
    if spec.get("kind") == "12bit":
        raw, err = run([ffmpeg, "-hide_banner", "-loglevel", "error", "-i", path, "-frames:v", "1",
                        "-f", "rawvideo", "-pix_fmt", "gray16le", "-"])
        if raw is None:
            return None, err
        return [raw[2 * i] | (raw[2 * i + 1] << 8) for i in range(len(raw) // 2)], ""
    raw, err = ffmpeg_decode(ffmpeg, path, spec["sub"])
    return (None, err) if raw is None else (list(raw), "")


def compare(spec, decoded):
    """比 ffmpeg 的解码结果与重建（最大差）以及与原始图样的 PSNR。

    12 位图的样本是 12 位值、ffmpeg 的输出又放大 16 倍，两边都先归一到 8 位再比 PSNR。
    """
    divisor = 16 if spec.get("kind") == "12bit" else 1
    scale = spec.get("sample_scale", 1)
    worst = 0
    total = 0
    count = 0
    offset = 0
    for comp in spec["comps"]:
        for row in range(comp["ch"]):
            base = offset + row * comp["cw"]
            ref = row * comp["pw"]
            for col in range(comp["cw"]):
                got = decoded[base + col] // divisor
                worst = max(worst, abs(got - comp["rebuild"][ref + col]))
                diff = got // scale - comp["plane"][ref + col] // scale
                total += diff * diff
                count += 1
        offset += comp["cw"] * comp["ch"]
    psnr = 99.99 if total == 0 else 10.0 * math.log10(255.0 * 255.0 * count / float(total))
    return worst, psnr


# ---- 构建与渲染 ----------------------------------------------------------------------------


def build(ffmpeg, work):
    """编出全部图片并跑自检，返回渲染要用的内容。"""
    images = []
    for spec in IMAGES + REJECTS:
        images.append(dict(spec))
    tile = dict(TILE)
    ffprobe = os.path.join(os.path.dirname(ffmpeg), "ffprobe.exe" if ffmpeg.endswith(".exe")
                           else "ffprobe")
    if not os.path.exists(ffprobe):
        ffprobe = "ffprobe"

    tile["array"] = "k_vdvj_tile"
    for spec in images:
        spec["array"] = "k_vdvj_" + spec["name"].replace("-", "_")
    for spec in images + [tile]:
        spec["data"] = encode_image(spec)
        spec["parse"] = parse(spec["data"])
        spec["reason"] = library_reason(spec["data"], spec["parse"])
        spec["path"] = os.path.join(work, spec["name"] + ".jpg")
        with open(spec["path"], "wb") as fh:
            fh.write(spec["data"])

    checks = []
    for spec in images + [tile]:
        info, data = spec["parse"], spec["data"]
        name = spec["name"]
        checks.append(("%s 的尺寸" % name, (info["width"], info["height"]), (spec["w"], spec["h"])))
        checks.append(("%s 的采样" % name, info["sampling"],
                       {"420": 0, "422": 1, "444": 2, "400": 3}[spec["sub"]]))
        checks.append(("%s 的分量数" % name, info["components"], len(components_of(spec))))
        checks.append(("%s 的原因" % name, spec["reason"], spec.get("reason", "OK")))
        checks.append(("%s 的量化表" % name, info["tq"], [c[3] for c in components_of(spec)]))
        checks.append(("%s 的精度" % name, info["precision"],
                       12 if spec.get("kind") == "12bit" else 8))
        if spec.get("kind", "baseline") == "baseline":
            checks.append(("%s 的 DHT" % name, info["have_huff"], 1 if spec.get("dht", True) else 0))
            checks.append(("%s 的 DRI" % name, info["restart"], spec.get("dri", 0)))
            checks.append(("%s 的扫描数" % name, info["scans"], 1))
            checks.append(("%s 的 EOI" % name, info["eoi"],
                           len(data) - spec.get("trailing", 0)))
            # ScanSize 记到 EOI 之后：确认这个刻度正好落在 EOI 的两个字节上。
            checks.append(("%s 的扫描尾" % name, data[info["eoi"] - 2:info["eoi"]], b"\xff\xd9"))
        if spec.get("kind") == "truncated":
            checks.append(("%s 的截点" % name, len(data), info["sos"] + info["sos_len"] + 1))
            checks.append(("%s 没有 EOI" % name, info["eoi"], 0))
        if spec.get("kind") == "progressive":
            checks.append(("%s 的扫描数" % name, info["scans"], 4))
            checks.append(("%s 的 EOI" % name, info["eoi"], len(data)))
    for name, got, want in checks:
        if got != want:
            sys.stderr.write("%s: %r，期望 %r\n" % (name, got, want))
            raise SystemExit("SELFCHECK FAIL: %s" % name)

    # 拼图块的重启间隔：一个 MCU 行一个，正好 16 段，段里不再冒出别的标记。
    tile_info = tile["parse"]
    if tile_info["restart"] != tile_info["width"] // 16:
        raise SystemExit("SELFCHECK FAIL: 拼图块的重启间隔不是每行一个")
    restarts = 0
    pos = tile_info["sos"] + 2 + tile_info["sos_len"]
    while pos + 1 < len(tile["data"]):
        if tile["data"][pos] == 0xFF and 0xD0 <= tile["data"][pos + 1] <= 0xD7:
            restarts += 1
        pos += 1
    if restarts + 1 != tile_info["height"] // 16:
        raise SystemExit("SELFCHECK FAIL: 拼图块有 %u 个重启标记（%u 个间隔）"
                         % (restarts, restarts + 1))

    # 参照解码器：每张 ffmpeg 解得开的图逐平面比像素与 PSNR（算术编码与截断图没有能解的数据）。
    notes = []
    for spec in images + [tile]:
        if spec.get("kind") in ("arith", "truncated"):
            continue
        decoded, err = decode_samples(ffmpeg, spec["path"], spec)
        if decoded is None:
            raise SystemExit("SELFCHECK FAIL: %s ffmpeg 解不开：%s" % (spec["name"], err.strip()))
        want = sum(comp["cw"] * comp["ch"] for comp in spec["comps"])
        if len(decoded) != want:
            raise SystemExit("SELFCHECK FAIL: %s 解出 %u 个样本，期望 %u"
                             % (spec["name"], len(decoded), want))
        for comp in spec["comps"]:
            comp["rebuild"] = rebuild(comp, spec.get("shift", 128), spec.get("limit", 255))
        worst, psnr = compare(spec, decoded)
        if worst > LEVEL_PEAK:
            raise SystemExit("SELFCHECK FAIL: %s 与 ffmpeg 的解码结果差 %u 个灰阶"
                             % (spec["name"], worst))
        if psnr < PSNR_MIN:
            raise SystemExit("SELFCHECK FAIL: %s 与原始图样的 PSNR 只有 %.2f dB"
                             % (spec["name"], psnr))
        notes.append("%s %d %.2f dB" % (spec["name"], worst, psnr))

    # 拒绝图：ffprobe 走一遍帧头与包边界。四张都只该是一个包（整份文件一帧），非算术图还要报出
    # SOF 的尺寸；算术图 ffmpeg 认不出 SOF9，尺寸留 0，包边界仍能证明段链没断。
    for spec in images:
        if spec.get("kind") not in ("arith", "12bit", "progressive", "truncated"):
            continue
        text, err = run([ffprobe, "-hide_banner", "-loglevel", "error", "-select_streams", "v:0",
                         "-count_packets", "-show_entries", "stream=width,height,nb_read_packets",
                         "-show_entries", "packet=size", "-of", "default=nw=1", spec["path"]])
        fields = {}
        for line in (text or b"").decode("utf-8", "replace").splitlines():
            if "=" in line:
                key, value = line.split("=", 1)
                fields.setdefault(key.strip(), value.strip())
        shown = [("%s 的包数" % spec["name"], fields.get("nb_read_packets"), "1"),
                 ("%s 的包长" % spec["name"], fields.get("size"), str(len(spec["data"])))]
        if spec["kind"] != "arith":
            shown.append(("%s 的帧头宽" % spec["name"], fields.get("width"), str(spec["w"])))
            shown.append(("%s 的帧头高" % spec["name"], fields.get("height"), str(spec["h"])))
        for name, got, want in shown:
            if got != want:
                print("%s: %r，期望 %r（stderr %r）" % (name, got, want, err.strip()),
                      file=sys.stderr)
                raise SystemExit("SELFCHECK FAIL: %s" % name)

    big, big_bytes, big_crc, big_sos = splice_big(tile["data"], 4096)
    big_info = parse(big)
    if big_info["sos"] != big_sos:
        raise SystemExit("SELFCHECK FAIL: 拼图的 SOS 偏移 %u 与算出的 %u 不同"
                         % (big_info["sos"], big_sos))
    if (big_info["width"], big_info["height"], big_info["scans"]) != (4096, 4096, 1):
        raise SystemExit("SELFCHECK FAIL: 拼出的图不是 4096x4096 的单扫描图")
    if library_reason(big, big_info) != "OK":
        raise SystemExit("SELFCHECK FAIL: 库会拒绝拼出的 4096x4096 图")
    big_path = os.path.join(work, "jpeg-big-4096.jpg")
    with open(big_path, "wb") as fh:
        fh.write(big)
    shown, err = ffmpeg_decode(ffmpeg, big_path, "420")
    if shown is None:
        raise SystemExit("SELFCHECK FAIL: 拼出的 4096x4096 图 ffmpeg 解不开：%s" % err.strip())
    if len(shown) != 4096 * 4096 * 3 // 2:
        raise SystemExit("SELFCHECK FAIL: 拼图解出 %u 字节" % len(shown))
    plain, _ = ffmpeg_decode(ffmpeg, tile["path"], "420")
    for row in range(4096):
        src = row * 4096
        ref = (row % tile_info["height"]) * tile_info["width"]
        for col in range(4096 // tile_info["width"]):
            start = src + col * tile_info["width"]
            if shown[start:start + tile_info["width"]] != plain[ref:ref + tile_info["width"]]:
                raise SystemExit("SELFCHECK FAIL: 拼图第 %u 行第 %u 块的亮度与拼图块不同"
                                 % (row, col))

    return dict(images=images, tile=tile, notes=notes,
                big=dict(bytes=big_bytes, crc=big_crc, sos=big_sos))


SAMPLING_NAME = ["420", "422", "444", "GRAY", "OTHER"]


def fmt(value, sentinel):
    return "0xFFFFu" if value == sentinel else "%uu" % value


def row_text(spec):
    """一行 VDVJ_IMAGE 初始化：不适用的位写 0xFFFFu（SosTable2 写 0xFFu）。"""
    info = spec["parse"]
    ncomp = info["components"]
    ids = [info["ids"][i] if i < ncomp else 0xFFFF for i in range(4)]
    tqs = [info["tq"][i] if i < ncomp else 0xFFFF for i in range(4)]
    huff_dc01 = fmt(info["dc_bits0"], -1) if info["have_huff"] else "0xFFFFu"
    sos_table2 = info["sos_tables"][2] if len(info["sos_tables"]) > 2 else 0xFF
    eoi = fmt(info["eoi"], 0)
    decode = spec.get("reason", "OK") == "OK"
    # ScanSize 算到 EOI 之后为止（桩件 MjpParse 的 Pp.scanSize[0] 也是这么算的），
    # EOI 之后补的字节不计入。
    scan_size = fmt(info["eoi"] - info["sos"], -1) if decode else "0xFFFFu"
    return ("{ \"%s\", \"%s\", k_vdvj_%s, %uu, %uu, %uu, %uu, %uu, %uu, %s, %s, %uu, %s, %uu, "
            "%s, %s, %s, %s, %s, %s, %s, %s, { %s }, { %s }, %s }"
            % (spec["name"], spec["source"], spec["name"].replace("-", "_"), len(spec["data"]),
               info["width"], info["height"], ncomp, info["sampling"], info["sos"],
               fmt(info["restart"], 0xFFFF), fmt(info["have_huff"], 0xFFFF), info["precision"],
               "0x%02Xu" % info["sof"], info["scans"],
               fmt(info["tq"][1] if ncomp > 1 else 0xFFFF, 0xFFFF),
               fmt(info["ids"][2] if ncomp > 2 else 0xFFFF, 0xFFFF), huff_dc01,
               fmt(info["tq"][2] if ncomp > 2 else 0xFFFF, 0xFFFF),
               "0xFFu" if sos_table2 == 0xFF else "0x%02Xu" % sos_table2,
               fmt(info["have_qm"], 0xFFFF), eoi, scan_size,
               ", ".join(fmt(v, 0xFFFF) for v in ids), ", ".join(fmt(v, 0xFFFF) for v in tqs),
               "NULL" if decode else '"%s"' % spec["reason"]))


def render(state):
    out = []
    out.append(("""/*
 * vdecprobe_jpeg_vectors.h：JPEG 一组（-jpeg、-jpegreject、-d3d11jpeg 与 MJPEG 的 MFT）的内置图像。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 * 图像：本文件的自制 JPEG（Copyright (c) 2026 Meari，MIT）。
 *
 * 本文件由脚本生成，不手改：
 *   python -I vdecprobe_jpeg_gen.py [-o 本文件] [--check]
 * 十张解码图、一张拼图块与四张拒绝图都是同目录的生成脚本自己编出来的：图样按固定算式逐样本
 * 算出（亮度渐变 + 8x8 块台阶 + 定种线性同余的噪点，色度两组平滑渐变），基准编码器也在脚本里
 * （浮点 DCT、T.81 附录 K.1、K.2 的量化表按质量缩放、附录 K.3～K.6 的霍夫曼表、4:2:0、4:2:2、
 * 4:4:4 与单分量、可选的重启间隔、可省略 DHT 让解码器按缺省表解、可按分量选量化表与霍夫曼表）。
 * 没有第三方的码流、像素或表。
 *
 * 每张图的 Width、Height、Components、Sampling 与 SosOffset 由生成脚本自带的标记解析器从自己
 * 写出的字节里走读得出（SOF 的尺寸与各分量 H、V，第一个 SOS 标记 FF DA 在文件里的偏移），与
 * 探针里的 C 解析是两份实现。Sampling：0 = 4:2:0，1 = 4:2:2，2 = 4:4:4，3 = 单分量，
 * 4 = 其它（非常规采样）。拒绝的图另有 Reason：寄存器库应回的原因码短名
 * （vcodec_jpeg_reason_name 的返回值）。
 * 特性判据与 Width 等字段同在生成物的范围：重启间隔、有无 DHT、样本精度、SOF 标记、扫描数、
 * SOF 的量化表号与分量标识、DC 表 bits[1] 都由同一个解析器从同一份字节里读回后写入，换图时一并
 * 重算。MFT 侧解析判据用的 EOI 字节数、第一扫描长度、SOF 分量标识与量化表号也在生成物的范围。
 * 拒绝图的原因按寄存器库的判定次序从同一份字节推出（先分量数、精度、尺寸、扫描数，再 SOS 段的
 * 段长与各分量表号，再 SOF 的标记、精度与采样因子，最后量化表号与霍夫曼表的大小）。
 *
 * 像素一侧不在本文件的范围内（这个结构不放像素）：生成脚本每次都用本机 ffmpeg 的 mjpeg 解码器
 * 把每张能解开的图逐平面解一遍（12 位图解成 16 位灰度），与脚本自己的反量化 + 反 DCT 结果逐样本
 * 比（相差不超过 3 个灰阶），并与原始图样比 PSNR（不低于 28 dB）；ffmpeg 只在生成时当参照解码器
 * 调用，不随本仓库与驱动包分发。算术编码与截断这两张 ffmpeg 解不了（前者没有 QM 解码器、后者
 * 没有熵编码数据），只能由自带的解析器与 ffprobe 的帧头、包边界走读核对。
 *
 * 4096x4096 的图不内置（整张 %u 字节）：内置 256x256、每个 MCU 行一个重启间隔的 k_vdvj_tile，
 * 探针运行时拼成 4096x4096（vdecprobe_jpeg.h 的 VpjSpliceBig）；VDVJ_BIG_BYTES 与 VDVJ_BIG_CRC32
 * 是生成脚本按同一算法（帧头照抄、SOF 换尺寸、逐 MCU 行搬重启间隔、间隔之间按序插 RST0～RST7）
 * 拼出的结果，单测核对两边相同。拼出的这张也交给 ffmpeg 解过一遍，逐 MCU 行的亮度与拼图块相同。
 */
""" % state["big"]["bytes"]))
    out.append("\n#ifndef VDECPROBE_JPEG_VECTORS_H\n#define VDECPROBE_JPEG_VECTORS_H\n\n")
    out.append("#include <stdint.h>\n\n")
    out.append("""typedef struct {
  const char    *Name;
  const char    *Source;
  const uint8_t *Data;
  uint32_t       Bytes;
  uint32_t       Width;
  uint32_t       Height;
  uint32_t       Components;
  uint32_t       Sampling;
  uint32_t       SosOffset;
  uint32_t       RestartInterval;   /* DRI 的重启间隔（像素）；0 = 没有 DRI，0xFFFFu = 该用例不核 */
  uint32_t       HaveHuff;          /* 1 = 有 DHT；0 = 没有（MJPEG 图）；0xFFFFu = 不核 */
  uint32_t       BitDepth;          /* SOF 的样本精度（8 或 12）；0xFFFFu = 不核 */
  uint32_t       SofMarker;         /* SOF 标记的低字节（C0 = SOF0，C1 = SOF1，C9 = 算术）；0xFFFFu = 不核 */
  uint32_t       ScanCount;         /* 扫描数；0xFFFFu = 不核 */
  uint32_t       QTableSelector1;   /* SOF 里第 2 个分量的量化表号（Tq）；0xFFFFu = 不核 */
  uint32_t       ComponentId2;      /* SOF 里第 3 个分量的分量标识；0xFFFFu = 不核 */
  uint32_t       HuffBitsDc01;      /* DC 表 0 的 bits[1]；0xFFFFu = 不核 */
  uint32_t       QTableSelector2;   /* SOF 里第 3 个分量的量化表号（Tq）；0xFFFFu = 不核 */
  uint32_t       SosTable2;         /* 第一个 SOS 里第 3 个分量的 Td/Ta 字节（低 4 位是 AC 表号）；0xFFu = 不核 */
  uint32_t       HaveQm;            /* 1 = 有 DQT；0xFFFFu = 不核 */
  uint32_t       EoiBytes;          /* 截到第一个 EOI 的字节数；0xFFFFu = 不核 */
  uint32_t       ScanSize;          /* 第一个扫描从 SOS 到 EOI 之后的字节数；0xFFFFu = 不核 */
  uint32_t       Id[4];             /* SOF 的 4 个分量标识；0xFFFFu = 该位不核（分量少于 4 个时后面是不核） */
  uint32_t       Tq[4];             /* SOF 的 4 个量化表号；0xFFFFu = 该位不核 */
  const char    *Reason;     /* 拒绝的图：库应回的原因码短名；解码的图为 NULL */
} VDVJ_IMAGE;
""")
    for spec in state["images"]:
        info = spec["parse"]
        out.append("\n/* %s：%s；%ux%u，%u 分量，%s，SOF%X，%u 位，第一个 SOS 在 %u，%u 字节。 */\n"
                   % (spec["name"], spec["source"], info["width"], info["height"],
                      info["components"], SAMPLING_NAME[info["sampling"]],
                      info["sof"] - 0xC0, info["precision"], info["sos"], len(spec["data"])))
        out.append("static const uint8_t %s[%u] = {\n" % (spec["array"], len(spec["data"])))
        data = spec["data"]
        for at in range(0, len(data), 16):
            out.append("  " + " ".join("0x%02X," % b for b in data[at:at + 16]) + "\n")
        out.append("};\n")
    tile = state["tile"]
    info = tile["parse"]
    out.append("\n/* 拼图块：%s；%ux%u，%u 分量，%s，SOF%X，%u 位，第一个 SOS 在 %u，%u 字节。 */\n"
               % (tile["source"], info["width"], info["height"], info["components"],
                  SAMPLING_NAME[info["sampling"]], info["sof"] - 0xC0, info["precision"],
                  info["sos"], len(tile["data"])))
    out.append("static const uint8_t %s[%u] = {\n" % (tile["array"], len(tile["data"])))
    data = tile["data"]
    for at in range(0, len(data), 16):
        out.append("  " + " ".join("0x%02X," % b for b in data[at:at + 16]) + "\n")
    out.append("};\n")
    big = state["big"]
    out.append("#define VDVJ_BIG_SIZE   4096u\n")
    out.append("#define VDVJ_BIG_BYTES  %uu\n" % big["bytes"])
    out.append("#define VDVJ_BIG_CRC32  0x%08Xu\n" % big["crc"])
    out.append("#define VDVJ_BIG_SOS    %uu\n\n" % big["sos"])
    out.append("#define VDVJ_DECODE_COUNT %uu\n" % len(IMAGES))
    out.append("static const VDVJ_IMAGE k_vdvj_decode[VDVJ_DECODE_COUNT] = {\n")
    for spec in state["images"][:len(IMAGES)]:
        out.append("  %s,\n" % row_text(spec))
    out.append("};\n\n")
    out.append("#define VDVJ_REJECT_COUNT %uu\n" % len(REJECTS))
    out.append("static const VDVJ_IMAGE k_vdvj_reject[VDVJ_REJECT_COUNT] = {\n")
    for spec in state["images"][len(IMAGES):]:
        out.append("  %s,\n" % row_text(spec))
    out.append("};\n\n#endif /* VDECPROBE_JPEG_VECTORS_H */\n")
    return "".join(out)


def verify_render(state, text):
    """把渲染出来的文本再读回来：每段字节数组的个数与内容、每行的字节数都要与生成时的一致。

    这一段只检查渲染，与码流无关：格式写错（少写一个字节、个数不对）在这里就报错，不必等编译。
    """
    for spec in state["images"] + [state["tile"]]:
        head = "static const uint8_t %s[" % spec["array"]
        at = text.find(head)
        if at < 0:
            raise SystemExit("SELFCHECK FAIL: 渲染结果里没有 %s" % spec["array"])
        at += len(head)
        count = int(text[at:text.index("]", at)])
        body = text[text.index("{", at) + 1:text.index("};", at)]
        values = [int(token, 16) for token in body.replace(",", " ").split()]
        if count != len(values) or bytes(values) != spec["data"]:
            raise SystemExit("SELFCHECK FAIL: 渲染出来的 %s 是 %u 字节（声明 %u），与生成的 %u 字节不同"
                             % (spec["array"], len(values), count, len(spec["data"])))
    for spec in state["images"]:
        at = text.find('  { "%s", ' % spec["name"])
        if at < 0:
            raise SystemExit("SELFCHECK FAIL: 渲染结果里没有 %s 的那一行" % spec["name"])
        fields = text[at:].split("\n")[0].split(", ")
        if fields[3] != "%uu" % len(spec["data"]):
            raise SystemExit("SELFCHECK FAIL: %s 的行里字节数是 %r" % (spec["name"], fields[3]))
    for key, value in (("VDVJ_BIG_BYTES", "%uu" % state["big"]["bytes"]),
                       ("VDVJ_BIG_CRC32", "0x%08Xu" % state["big"]["crc"]),
                       ("VDVJ_BIG_SOS", "%uu" % state["big"]["sos"])):
        line = "#define %s " % key
        at = text.find(line)
        if at < 0 or text[at + len(line):].split("\n")[0].strip() != value:
            raise SystemExit("SELFCHECK FAIL: 渲染出来的 %s 不是 %s" % (key, value))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_jpeg_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_jpeg_vectors.h"))
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--ffmpeg", default=None)
    parser.add_argument("--keep", default=None)
    args = parser.parse_args()

    ffmpeg = args.ffmpeg or (FFMPEG_DEFAULT if os.path.exists(FFMPEG_DEFAULT) else "ffmpeg")
    work = args.keep or tempfile.mkdtemp(prefix="vdecprobe-jpeg-")
    if not os.path.isdir(work):
        os.makedirs(work)
    state = build(ffmpeg, work)
    text = render(state)
    verify_render(state, text)
    data = text.encode("utf-8").replace(b"\n", b"\r\n")

    total = sum(len(spec["data"]) for spec in state["images"]) + len(state["tile"]["data"])
    summary = ("images %u + rejects %u + tile %u, %u bytes, big %u bytes crc 0x%08X"
               % (len(IMAGES), len(REJECTS), len(state["tile"]["data"]), total,
                  state["big"]["bytes"], state["big"]["crc"]))
    if args.check:
        try:
            with open(args.out, "rb") as fh:
                old = fh.read()
        except OSError:
            old = b""
        if old == data:
            print("SELFCHECK OK (%s is up to date, %s)" % (os.path.basename(args.out), summary))
            return 0
        print("SELFCHECK FAIL (%s differs from the generated content)" % os.path.basename(args.out))
        return 1
    with open(args.out, "wb") as fh:
        fh.write(data)
    print("SELFCHECK OK (wrote %s, %s)" % (os.path.basename(args.out), summary))
    print("  " + "; ".join(state["notes"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
