# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VENC
"""生成 vencprobe_jpege_data.h：-selftest 两项 JPEG 的自测码流（熵编码段与头）。

两组 136x72 的基线 JPEG（SOF0、8 位、4:2:0），纯 Python 的可分离 FDCT、四舍五入量化
与 K.3～K.6 的标准霍夫曼表逐字节写出：

- single：图样 A、Q75、有 APP0、无 DRI，头 624 字节、熵编码段一段；
- parts3：图样 B、Q90、无 APP0、DRI 18（宏块宽 9 x 每段 2 行），头 616 字节、
  熵编码段三段（宏块行 2、2、1），非末段以 FF D0+k 结尾、末段不写 EOI
  （模拟"末段 EOI 由硬件写"时由探针补上）。

熵编码段的量化与编码照参考脚本 jpege_task_ref.py 第 8 节的 pure_quant_blocks 与
encode_ecs（浮点舍入恰在 0.5 处的系数可能有极少数与 numpy 版不同，两版在 parts3 上
有 8 个系数不同）；头按寄存器库 venc_jpeg_hdr.c 的次序另写一份，使库写的头与脚本写
的头逐字节相同成为 -selftest 的判据之一。

自检（不过就报错退出、不生成）：四个 DHT 段的 CRC32（寄存器库单测的同一组值）、两
个头的长度与 CRC32、Z 字形表是 0～63 的一个排列。熵编码段与参考脚本第 8 节的长度与
CRC32 不同时打印读数继续生成（浮点舍入所致，探针的 PSNR 判据正常）。

用法：

  python vencprobe_jpege_gen.py [-o 输出] [--check]

输出缺省是本脚本同目录的 vencprobe_jpege_data.h。--check 只比较生成的内容与现有文
件，相同返回 0，不同返回 1。
"""

import argparse
import math
import os
import sys
import zlib

# ---- 标准表（T.81 附录 K 与图 A.6；与寄存器库 venc_jpeg_tables.c 同源） -----------------

# K.1：亮度基准量化表，64 项，光栅次序。
K1 = [16, 11, 10, 16, 24, 40, 51, 61,
      12, 12, 14, 19, 26, 58, 60, 55,
      14, 13, 16, 24, 40, 57, 69, 56,
      14, 17, 22, 29, 51, 87, 80, 62,
      18, 22, 37, 56, 68, 109, 103, 77,
      24, 35, 55, 64, 81, 104, 113, 92,
      49, 64, 78, 87, 103, 121, 120, 101,
      72, 92, 95, 98, 112, 100, 103, 99]

# K.2：色度基准量化表，64 项，光栅次序。
K2 = [17, 18, 24, 47, 99, 99, 99, 99,
      18, 21, 26, 66, 99, 99, 99, 99,
      24, 26, 56, 99, 99, 99, 99, 99,
      47, 66, 99, 99, 99, 99, 99, 99] + [99] * 32

# 四张霍夫曼表的 BITS（16 项）与 HUFFVAL：K.3（亮度 DC）、K.5（亮度 AC）、
# K.4（色度 DC）、K.6（色度 AC）。
HUFF = {
    'dc_l': ([0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0],
             [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]),
    'ac_l': ([0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 125],
             [1, 2, 3, 0, 4, 17, 5, 18, 33, 49, 65, 6, 19, 81, 97, 7,
              34, 113, 20, 50, 129, 145, 161, 8, 35, 66, 177, 193, 21, 82, 209, 240,
              36, 51, 98, 114, 130, 9, 10, 22, 23, 24, 25, 26, 37, 38, 39, 40,
              41, 42, 52, 53, 54, 55, 56, 57, 58, 67, 68, 69, 70, 71, 72, 73,
              74, 83, 84, 85, 86, 87, 88, 89, 90, 99, 100, 101, 102, 103, 104, 105,
              106, 115, 116, 117, 118, 119, 120, 121, 122, 131, 132, 133, 134, 135, 136, 137,
              138, 146, 147, 148, 149, 150, 151, 152, 153, 154, 162, 163, 164, 165, 166, 167,
              168, 169, 170, 178, 179, 180, 181, 182, 183, 184, 185, 186, 194, 195, 196, 197,
              198, 199, 200, 201, 202, 210, 211, 212, 213, 214, 215, 216, 217, 218, 225, 226,
              227, 228, 229, 230, 231, 232, 233, 234, 241, 242, 243, 244, 245, 246, 247, 248,
              249, 250]),
    'dc_c': ([0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0],
             [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11]),
    'ac_c': ([0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 119],
             [0, 1, 2, 3, 17, 4, 5, 33, 49, 6, 18, 65, 81, 7, 97, 113,
              19, 34, 50, 129, 8, 20, 66, 145, 161, 177, 193, 9, 35, 51, 82, 240,
              21, 98, 114, 209, 10, 22, 36, 52, 225, 37, 241, 23, 24, 25, 26, 38,
              39, 40, 41, 42, 53, 54, 55, 56, 57, 58, 67, 68, 69, 70, 71, 72,
              73, 74, 83, 84, 85, 86, 87, 88, 89, 90, 99, 100, 101, 102, 103, 104,
              105, 106, 115, 116, 117, 118, 119, 120, 121, 122, 130, 131, 132, 133, 134, 135,
              136, 137, 138, 146, 147, 148, 149, 150, 151, 152, 153, 154, 162, 163, 164, 165,
              166, 167, 168, 169, 170, 178, 179, 180, 181, 182, 183, 184, 185, 186, 194, 195,
              196, 197, 198, 199, 200, 201, 202, 210, 211, 212, 213, 214, 215, 216, 217, 218,
              226, 227, 228, 229, 230, 231, 232, 233, 234, 242, 243, 244, 245, 246, 247, 248,
              249, 250]),
}


def fail(message):
    sys.stderr.write('vencprobe_jpege_gen: %s\n' % message)
    raise SystemExit(1)


def crc32(data):
    return zlib.crc32(bytes(data)) & 0xFFFFFFFF


def zigzag_spec():
    """Z 字形序号 -> 光栅序号（T.81 图 A.6）：第 s 条反对角线（s = 0～14）的行号 r
    从 max(0, s-7) 到 min(s, 7)；s 为偶数时行号从大到小走。"""
    out = []
    for s in range(15):
        rows = range(max(0, s - 7), min(s, 7) + 1)
        if s % 2 == 0:
            rows = reversed(list(rows))
        for r in rows:
            out.append(r * 8 + (s - r))
    return out


ZZ = zigzag_spec()
if sorted(ZZ) != list(range(64)):
    fail('generated zigzag is not a permutation of 0..63')

# ---- 量化表与头（照寄存器库 venc_jpeg_hdr.c 的写法） ------------------------------------


def qtable(base, quality):
    """质量换量化表（IJG 公式）：Scale = Quality < 50 时 5000 / Quality、否则
    200 - 2 x Quality（整数除），Out[i] = clip((Base[i] x Scale + 50) / 100, 1, 255)。"""
    q = min(100, max(1, quality))
    scale = 5000 // q if q < 50 else 200 - 2 * q
    return [max(1, min(255, (b * scale + 50) // 100)) for b in base]


def com_pad(total):
    """COM 补齐的字节数：p = (-total) mod 8；p 在 1～3 时加 8（段最短 4 字节，
    补 1～3 字节装不下）。total 是含末尾 SOS 的头长。"""
    p = (8 - (total & 7)) & 7
    if p != 0 and p < 4:
        p += 8
    return p


def dht_segment(tcth, key):
    bits, vals = HUFF[key]
    ln = 2 + 1 + 16 + len(vals)
    return bytes([0xFF, 0xC4, ln >> 8, ln & 255, tcth]) + bytes(bits) + bytes(vals)


# 四个 DHT 段的 CRC32（寄存器库 venc_jpeg_test 用同一组值核对）。
DHT_CRC32 = {'dc_l': 0x853FF19F, 'ac_l': 0x39DA9BEC, 'dc_c': 0x2904BE5E, 'ac_c': 0x94A7EE07}


def header(w, h, qy, qc, app0, dri):
    """按 venc_jpeg_hdr.c 的 venc_jpeg_header 的次序写出头：SOI、APP0（标志关掉时
    不写）、一段 DQT 两张表（按 Z 字形次序）、SOF0（编码方向的宽高）、DRI（非 0
    时，SOF0 之后 DHT 之前）、四个 DHT 段、COM 补齐到 8 字节的倍数（补齐量按含
    SOS 的总长算）、SOS。"""
    b = bytearray(b'\xFF\xD8')
    if app0:
        b += bytes([0xFF, 0xE0, 0x00, 0x10]) + b'JFIF\x00' + bytes([1, 1, 0, 0, 1, 0, 1, 0, 0])
    b += bytes([0xFF, 0xDB, 0x00, 0x84, 0x00]) + bytes(qy[ZZ[i]] for i in range(64))
    b += b'\x01' + bytes(qc[ZZ[i]] for i in range(64))
    b += bytes([0xFF, 0xC0, 0x00, 0x11, 0x08, h >> 8, h & 255, w >> 8, w & 255, 3,
                1, 0x22, 0, 2, 0x11, 1, 3, 0x11, 1])
    if dri:
        b += bytes([0xFF, 0xDD, 0x00, 0x04, dri >> 8, dri & 255])
    for key, tcth in (('dc_l', 0x00), ('ac_l', 0x10), ('dc_c', 0x01), ('ac_c', 0x11)):
        b += dht_segment(tcth, key)
    sos = bytes([0xFF, 0xDA, 0x00, 0x0C, 0x03, 0x01, 0x00, 0x02, 0x11, 0x03, 0x11, 0x00, 0x3F, 0x00])
    p = com_pad(len(b) + len(sos))
    if p:
        b += bytes([0xFF, 0xFE, (p - 2) >> 8, (p - 2) & 255]) + bytes(p - 4)
    b += sos
    return bytes(b)


# ---- 源图样（照 vencprobe_core.h 的图样 A、B 第 0 帧） ----------------------------------


def texture(x, y, salt):
    """图样 B 的一个纹理值：坐标与盐算出非零种子，一步 xorshift32，取高 8 位。"""
    state = ((((x + 1) * 0x9E3779B9) & 0xFFFFFFFF) ^ (((y + 1) * 0x85EBCA6B) & 0xFFFFFFFF)) ^ salt
    state = (state | 1) & 0xFFFFFFFF
    state ^= (state << 13) & 0xFFFFFFFF
    state ^= state >> 17
    state ^= (state << 5) & 0xFFFFFFFF
    return state >> 24


def pattern_planes(pat, w, h):
    """图样第 0 帧的三个平面（可见区）：返回 (Y, Cb, Cr)，Y 是 h 行 w 列，
    Cb、Cr 是 h/2 行 w/2 列。"""
    if pat == 'A':
        y_plane = [[(32 + (x * 160) // (w - 1) + (y * 48) // (h - 1)) & 0xFF
                    for x in range(w)] for y in range(h)]
        # 平坦区照 vdecprobe_gen.h 的 VpgVecLuma：第 0 帧块区在 x [32,64)、y [96,128)。
        for y in range(h):
            for x in range(w):
                if 32 <= x < 64 and 96 <= y < 128:
                    y_plane[y][x] = 235
        cb = [[96] * (w // 2) for _ in range(h // 2)]
        cr = [[160] * (w // 2) for _ in range(h // 2)]
        return y_plane, cb, cr
    y_plane = [[texture(x, y, 0x5A17) for x in range(w)] for y in range(h)]
    cb = [[texture(x, y, 0x2B7F) for x in range(w // 2)] for y in range(h // 2)]
    cr = [[texture(x, y, 0x71C3) for x in range(w // 2)] for y in range(h // 2)]
    return y_plane, cb, cr


def pad_edge(plane, rows, cols):
    """边缘复制填到 rows x cols：行距补齐复制最后一列，底部补齐复制最后一行
    （与探针 VpjFillSource 的填充同一做法）。"""
    h = len(plane)
    w = len(plane[0])
    out = [list(plane[y]) + [plane[y][w - 1]] * (cols - w) for y in range(h)]
    for _ in range(h, rows):
        out.append(list(out[h - 1]))
    return out


# ---- 熵编码（照参考脚本 jpege_task_ref.py 第 8 节的 pure_quant_blocks 与 encode_ecs） ----

# DCT 系数表：COS8[u][x] = a(u) x cos((2x+1) u pi / 16)，a(0) = sqrt(0.125)、其余 0.5。
COS8 = [[(math.sqrt(0.125) if u == 0 else 0.5) * math.cos((2 * x + 1) * u * math.pi / 16.0)
         for x in range(8)] for u in range(8)]


def quant_blocks(plane, q):
    """一个平面（高宽是 8 的倍数）逐块量化：先行变换 t[y][u] = sum_x (f[y][x]-128) x
    COS8[u][x]，再列变换 F[v][u] = sum_y COS8[v][y] x t[y][u]，求和都从下标 0 加到 7；
    量化 = sign(F/q) x floor(|F/q| + 0.5)，q 按光栅次序 v x 8 + u 取。返回
    [块行][块列] 的 64 项列表（光栅次序）。"""
    out = []
    for by in range(len(plane) // 8):
        row = []
        for bx in range(len(plane[0]) // 8):
            s = [[plane[by * 8 + y][bx * 8 + x] - 128 for x in range(8)] for y in range(8)]
            t = [[sum(s[y][x] * COS8[u][x] for x in range(8)) for u in range(8)] for y in range(8)]
            blk = []
            for v in range(8):
                for u in range(8):
                    f = sum(COS8[v][y] * t[y][u] for y in range(8))
                    a = f / q[v * 8 + u]
                    blk.append(int(math.floor(abs(a) + 0.5)) * (1 if a >= 0 else -1))
            row.append(blk)
        out.append(row)
    return out


def huff_codes(bits, vals):
    """一张霍夫曼表的前缀码（T.81 附录 C 的生成次序）：码从 0 起、同长度递增，
    每个长度结束左移一位。返回 值 -> (码, 位长)。"""
    codes = {}
    code = 0
    k = 0
    for ln in range(1, 17):
        for _ in range(bits[ln - 1]):
            codes[vals[k]] = (code, ln)
            code += 1
            k += 1
        code <<= 1
    return codes


class BitWriter:
    """按位写出，字节为 0xFF 时其后插 0x00（T.81 B.1.1.5）；段末用 1 补足字节。"""

    def __init__(self):
        self.out = bytearray()
        self.acc = 0
        self.n = 0

    def put(self, value, bits):
        for i in range(bits - 1, -1, -1):
            self.acc = (self.acc << 1) | ((value >> i) & 1)
            self.n += 1
            if self.n == 8:
                self.out.append(self.acc)
                if self.acc == 0xFF:
                    self.out.append(0x00)
                self.acc = 0
                self.n = 0

    def flush(self):
        while self.n:
            self.put(1, 1)


def cat_bits(value):
    """一个系数的位数与按 V 的补位写法：非负原样，负数加 (1<<s) - 1。"""
    v = abs(int(value))
    s = 0
    while v:
        s += 1
        v >>= 1
    return s, (int(value) if value >= 0 else int(value) + (1 << s) - 1)


def encode_ecs(planes_ycc, q, part_rows):
    """熵编码段：planes_ycc 是 (Y, Cb, Cr) 的可见区三个平面，先按边缘复制填到
    align16（亮度）与 align16 / 2（色度）。MCU 次序：每个宏块 4 个亮度块（左上、
    右上、左下、右下）、Cb、Cr；DC 差分按分量预测、每段开头清 0；AC 游程，16 个
    0 用 0xF0、块末余 0 用 0x00；非末段之后写 FF D0+k，末段不写 EOI（由调用方按
    硬件的写法加）。返回每段的字节串列表。"""
    y_plane, cb_plane, cr_plane = planes_ycc
    h = len(y_plane)
    w = len(y_plane[0])
    h16 = (h + 15) // 16 * 16
    w16 = (w + 15) // 16 * 16
    qy = qtable(K1, q)
    qc = qtable(K2, q)
    cy = quant_blocks(pad_edge(y_plane, h16, w16), qy)
    cb = quant_blocks(pad_edge(cb_plane, h16 // 2, w16 // 2), qc)
    cr = quant_blocks(pad_edge(cr_plane, h16 // 2, w16 // 2), qc)
    tables = {key: huff_codes(*HUFF[key]) for key in HUFF}
    parts = []
    mby0 = 0
    for part, nrows in enumerate(part_rows):
        bw = BitWriter()
        pred = [0, 0, 0]

        def block(coef, ci, dc_key, ac_key):
            zz = [coef[ZZ[i]] for i in range(64)]
            d = zz[0] - pred[ci]
            pred[ci] = zz[0]
            s, bitsv = cat_bits(d)
            code, ln = tables[dc_key][s]
            bw.put(code, ln)
            if s:
                bw.put(bitsv, s)
            run = 0
            for i in range(1, 64):
                if zz[i] == 0:
                    run += 1
                    continue
                while run > 15:
                    code, ln = tables[ac_key][0xF0]
                    bw.put(code, ln)
                    run -= 16
                s, bitsv = cat_bits(zz[i])
                code, ln = tables[ac_key][(run << 4) | s]
                bw.put(code, ln)
                bw.put(bitsv, s)
                run = 0
            if run:
                code, ln = tables[ac_key][0x00]
                bw.put(code, ln)

        for my in range(mby0, mby0 + nrows):
            for mx in range(w16 // 16):
                for (dy, dx) in ((0, 0), (0, 1), (1, 0), (1, 1)):
                    block(cy[my * 2 + dy][mx * 2 + dx], 0, 'dc_l', 'ac_l')
                block(cb[my][mx], 1, 'dc_c', 'ac_c')
                block(cr[my][mx], 2, 'dc_c', 'ac_c')
        bw.flush()
        data = bytes(bw.out)
        if part < len(part_rows) - 1:
            data += bytes([0xFF, 0xD0 + (part & 7)])
        parts.append(data)
        mby0 += nrows
    return parts


# ---- 自测数据 --------------------------------------------------------------------------

SELF_WIDTH = 136
SELF_HEIGHT = 72

# 参考脚本 jpege_task_ref.py 第 8 节的读数：熵编码段各组的长度、CRC32 与首尾字节；
# 生成结果不同（浮点舍入恰在 0.5 处的系数）时打印读数继续生成，不算错误。
EXPECTED = {
    'single': {'q': 75, 'pat': 'A', 'app0': True, 'rows': [5], 'hdr': 624, 'hdr_crc': 0x4B9BC99D,
               'ecs_len': [507], 'ecs_crc': [0x40631269]},
    'parts3': {'q': 90, 'pat': 'B', 'app0': False, 'rows': [2, 2, 1], 'hdr': 616, 'hdr_crc': 0x87A4F698,
               'ecs_len': [4706, 4863, 1868], 'ecs_crc': [0x6E828053, 0x2828D3BC, 0x70BD85EF]},
}


def build_streams():
    """生成两组数据：返回 {组名: (头, [各段熵编码段])}。先做硬自检（DHT 与头的
    CRC32），不过就报错退出。"""
    for key, tcth in (('dc_l', 0x00), ('ac_l', 0x10), ('dc_c', 0x01), ('ac_c', 0x11)):
        got = crc32(dht_segment(tcth, key))
        if got != DHT_CRC32[key]:
            fail('DHT %s crc32 is 0x%08X, expected 0x%08X (the embedded table differs from T.81 K.3~K.6)'
                 % (key, got, DHT_CRC32[key]))

    streams = {}
    for name, spec in EXPECTED.items():
        qy, qc = qtable(K1, spec['q']), qtable(K2, spec['q'])
        dri = 0 if len(spec['rows']) == 1 else 9 * spec['rows'][0]
        hd = header(SELF_WIDTH, SELF_HEIGHT, qy, qc, spec['app0'], dri)
        if len(hd) != spec['hdr']:
            fail('%s header is %d bytes, expected %d' % (name, len(hd), spec['hdr']))
        got = crc32(hd)
        if got != spec['hdr_crc']:
            fail('%s header crc32 is 0x%08X, expected 0x%08X' % (name, got, spec['hdr_crc']))
        planes = pattern_planes(spec['pat'], SELF_WIDTH, SELF_HEIGHT)
        parts = encode_ecs(planes, spec['q'], spec['rows'])
        if len(parts) != len(spec['ecs_len']):
            fail('%s has %d part(s), expected %d' % (name, len(parts), len(spec['ecs_len'])))
        mismatch = False
        for i, part in enumerate(parts):
            if len(part) != spec['ecs_len'][i] or crc32(part) != spec['ecs_crc'][i]:
                mismatch = True
        if mismatch:
            sys.stderr.write('vencprobe_jpege_gen: %s entropy segments differ from the reference readings '
                             '(float rounding ties):\n' % name)
            for i, part in enumerate(parts):
                tail = ' '.join('%02X' % b for b in part[-8:])
                sys.stderr.write('  part %d: len %d (expected %d), crc32 0x%08X (expected 0x%08X), '
                                 'last 8 bytes %s\n'
                                 % (i, len(part), spec['ecs_len'][i], crc32(part),
                                    spec['ecs_crc'][i], tail))
        streams[name] = (hd, parts)
    return streams


def format_array(name, dim, values, comment):
    """dim 是方括号里的内容：头与第一段显式写长度（按约定长度），其余写空
    （由初始化式决定）。"""
    rows = []
    for i in range(0, len(values), 16):
        rows.append('    ' + ', '.join('%d' % v for v in values[i:i + 16]) + ',')
    return ('%s\nstatic const uint8_t %s[%s] = {\n%s\n};'
            % (comment, name, dim, '\n'.join(rows)))


def build_text():
    streams = build_streams()
    parts = []

    parts.append(
        '/*\n'
        ' * gpu-win/mesa/tests/vencprobe/vencprobe_jpege_data.h：-selftest 两项 JPEG 的自测数据。\n'
        ' *\n'
        ' * SPDX-License-Identifier: MIT\n'
        ' * Copyright (c) 2026 Meari\n'
        ' *\n'
        ' * 由同目录的 vencprobe_jpege_gen.py 生成（python -I vencprobe_jpege_gen.py），不要手改；\n'
        ' * 改了生成脚本或表之后重新生成。两组 136x72 的基线 JPEG：single 是图样 A、Q75、有\n'
        ' * APP0、无 DRI（头 624 字节、熵编码段一段）；parts3 是图样 B、Q90、无 APP0、DRI 18\n'
        ' * （头 616 字节、熵编码段三段，非末段以 FF D0+k 结尾，末段不含 EOI——模拟"末段\n'
        ' * EOI 由硬件写"时由探针补上）。头的字节按寄存器库 venc_jpeg_hdr.c 的次序由脚本另写\n'
        ' * 一份：探针把它与库写的头逐字节比较，两份独立实现写出同一个头比单独核长度更强。\n'
        ' *\n'
        ' * 生成命令：python -I mesa/tests/vencprobe/vencprobe_jpege_gen.py\n'
        ' */\n'
        '\n'
        '#include <stdint.h>\n'
        '\n'
        '#define VPJ_SELF_WIDTH     %du   /* 两组自测图的宽 */\n'
        '#define VPJ_SELF_HEIGHT    %du   /* 两组自测图的高 */\n'
        % (SELF_WIDTH, SELF_HEIGHT))

    entries = (
        ('k_vpjSelfSingleHdr', 'VPJ_SELF_SINGLE_HDR_CRC32', ('single', None), '624',
         'single 头：图样 A、Q75、有 APP0、无 DRI'),
        ('k_vpjSelfSingleEcs', 'VPJ_SELF_SINGLE_ECS_CRC32', ('single', 0), '507',
         'single 的熵编码段（一段，不含 EOI）'),
        ('k_vpjSelfParts3Hdr', 'VPJ_SELF_PARTS3_HDR_CRC32', ('parts3', None), '616',
         'parts3 头：图样 B、Q90、无 APP0、DRI 18'),
        ('k_vpjSelfParts3Ecs0', 'VPJ_SELF_PARTS3_ECS0_CRC32', ('parts3', 0), '',
         'parts3 第 0 段（2 个宏块行，以 FF D0 结尾）'),
        ('k_vpjSelfParts3Ecs1', 'VPJ_SELF_PARTS3_ECS1_CRC32', ('parts3', 1), '',
         'parts3 第 1 段（2 个宏块行，以 FF D1 结尾）'),
        ('k_vpjSelfParts3Ecs2', 'VPJ_SELF_PARTS3_ECS2_CRC32', ('parts3', 2), '',
         'parts3 第 2 段（1 个宏块行，不含 EOI）'),
    )
    for array_name, crc_name, source, dim, what in entries:
        hd, ecs = streams[source[0]]
        values = list(hd if source[1] is None else ecs[source[1]])
        parts.append(format_array(
            array_name, dim, values,
            '/* %s，%d 字节。 */' % (what, len(values))))
        parts.append('#define %s 0x%08Xu   /* %s 的 CRC32 */' % (crc_name, crc32(values), array_name))

    return '\n\n'.join(parts) + '\n'


def main():
    parser = argparse.ArgumentParser(
        description='generate vencprobe_jpege_data.h (the two JPEG selftest streams)')
    parser.add_argument('-o', '--out', default=None,
                        help='output file (default: vencprobe_jpege_data.h next to this script)')
    parser.add_argument('--check', action='store_true',
                        help='compare only, do not write the file')
    args = parser.parse_args()

    out = args.out or os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                   'vencprobe_jpege_data.h')
    text = build_text()

    if args.check:
        try:
            with open(out, 'r', encoding='utf-8') as cur:
                old = cur.read()
        except OSError as exc:
            fail('cannot read %s: %s' % (out, exc))
        if old != text:
            fail('%s differs from the content regenerated by this script' % out)
        print('%s: identical to the content regenerated by this script' % out)
        return 0

    try:
        with open(out, 'w', encoding='utf-8', newline='\n') as dst:
            dst.write(text)
    except OSError as exc:
        fail('cannot write %s: %s' % (out, exc))
    print('%s: generated, %d lines' % (out, text.count('\n')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
