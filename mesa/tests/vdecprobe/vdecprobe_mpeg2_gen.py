# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_mpeg2es.h 与 vdecprobe_mpeg2_vectors.h：MPEG-1/2 一组的内置码流与期望值。

码流全部自制，没有第三方的字节，五段各覆盖一类性质：

- `mpeg2-matrixbench`（712x232）：帧图 I/P/B、封闭 GOP；宽高都不是宏块的整数倍，边上的宏块只
  覆盖可见区。图样由本脚本按固定算式算出，交本机 ffmpeg 的 mpeg2video 编码器编出 10 幅。
- `mpeg2-sony-ct3`（320x256，隔行序列）：场图三种排法（顶场先的 I/P 场对、底场先的 B 场对、
  底场先的 I/P 场对）与帧图混在一段里，共 10 幅、7 帧。
- `mpeg2-field`（352x256，隔行序列）：只有四对场图，8 幅、4 帧。
- `mpeg1-zelda`（192x128）：MPEG-1、封闭 GOP、10 幅 I/P/B。
- `mpeg1-japad`（320x192）：MPEG-1，从第二个 GOP 的 I 图起截取；那个 GOP 不封闭，解码次序里
  紧跟第一幅 I 的两幅 B 在显示次序里排在它之前、前向参考落在上一段 GOP 里，取不到就跳过不解，
  12 幅、10 帧。

本机 ffmpeg 的编码器不出场图（libavcodec 的 mpeg12enc.c 断言 picture_structure 恒为帧），所以
两段场图的码流由本脚本按 ISO/IEC 13818-2 的语法逐位写出：序列头、序列扩展、GOP 头、图像头、图像
编码扩展、量化矩阵扩展、片头与宏块层都自己写。I 图的片数据由本脚本把一张半高（帧图是整幅）的图样
交 mpeg2video 编成一幅帧内图后原样接上，所以场图也有真的 DCT 系数；P/B 场图与帧图的宏块由本脚本写
（P 图每个宏块带场预测的零运动矢量、没有残差，B 图前向与后向各一组零运动矢量、没有残差），参考
关系由码流里的锚帧决定。同帧的第二场作 P 场时（前一幅图像与它同 temporal_reference），参考帧里只有
先解出来的那一场：这些图一个宏块也不跳过，field_select 按第一场的实际极性写（第 6.3.17.2 节表 6-18
的绝对极性：0 = 顶场、1 = 底场），见 plain_slices。

期望值分两类。结构性的一律由本脚本自带的解析器逐位读出来：序列头与序列扩展、量化矩阵扩展、图像头、
图像编码扩展、片头（垂直位置、量化码、第一片的宏块地址增量）以及遍历模型（图像类型、结构、第二场、
是否跳过、表面号、前向与后向参考、片数与偏移、完成的输出帧号），与探针里的 C 解析是两份实现。像素
一类取参照解码器的读数：每段码流交本机 ffmpeg 的 mpeg2video / mpeg1video 解码器解出显示帧
（`-fps_mode passthrough`，不复制不丢帧），逐帧算可见区的 NV12 CRC32 与块样本和。

自检（不过就报错退出、不生成）：每段解析得通；参照解码器解出的帧数、逐帧的图像类型次序与遍历模型
相同；跳过的 B 数、场图排法与图像数对得上；量化矩阵扩展载入的表与缺省值不同；片数与块表的长度
自洽；同帧第二场 P 图的 field_select 从码流里读回来必须是第一场的实际极性（0 顶场、1 底场），不得
指向这一场自己（那时它还没解出来）。末行 `SELFCHECK OK`。

用法（ffmpeg 用 --ffmpeg 指定，缺省取 ext-src 里的 Windows x64 静态构建）：

  python -I vdecprobe_mpeg2_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`-o` 给 vdecprobe_mpeg2_vectors.h 的路径，vdecprobe_mpeg2es.h 写在同一个目录里。`--check` 只比较
生成的内容与现有文件，相同返回 0、不同返回 1（不写文件）。`--keep` 留下中间的 .m2v/.m1v。
"""

import argparse
import os
import subprocess
import sys
import tempfile
import zlib

# ext-src 是维护者本机放第三方参考源码与资料的目录，不随仓库发布（docs/external/ext-src.md）。根目录取
# 环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（<仓库根>\..\ext-src）。
EXT_SRC = os.environ.get("RK3588GPU_EXT_SRC") or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "ext-src"))
FFMPEG_DEFAULT = os.path.join(EXT_SRC, "ffmpeg-win64", "ffmpeg-master-latest-win64-gpl", "bin", "ffmpeg.exe")

# ---- ISO/IEC 13818-2 的表 ---------------------------------------------------------------------------------------

# 图 7-2 的 Z 字形扫描次序：第 i 个系数在 8x8 光栅里的位置。
ZIGZAG = [
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63,
]

# 第 6.3.11 节的缺省帧内量化矩阵（光栅次序）；缺省帧间矩阵全为 16。
DEFAULT_INTRA = [
     8, 16, 19, 22, 26, 27, 29, 34,
    16, 16, 22, 24, 27, 29, 34, 37,
    19, 22, 26, 27, 29, 34, 34, 38,
    22, 22, 26, 27, 29, 34, 37, 40,
    22, 26, 27, 29, 32, 35, 40, 48,
    26, 27, 29, 32, 35, 40, 48, 58,
    26, 27, 29, 34, 38, 46, 56, 69,
    27, 29, 35, 38, 46, 56, 69, 83,
]

# 表 B-1：macroblock_address_increment。第 i 项是增量 i + 1 的码字与位长，第 33 项是
# macroblock_escape（加 33），第 34 项是 MPEG-1 的 macroblock_stuffing。
MB_INCR = [
    (0x1, 1), (0x3, 3), (0x2, 3), (0x3, 4), (0x2, 4), (0x3, 5), (0x2, 5),
    (0x7, 7), (0x6, 7), (0xB, 8), (0xA, 8), (0x9, 8), (0x8, 8), (0x7, 8),
    (0x6, 8), (0x17, 10), (0x16, 10), (0x15, 10), (0x14, 10), (0x13, 10), (0x12, 10),
    (0x23, 11), (0x22, 11), (0x21, 11), (0x20, 11), (0x1F, 11), (0x1E, 11), (0x1D, 11),
    (0x1C, 11), (0x1B, 11), (0x1A, 11), (0x19, 11), (0x18, 11), (0x8, 11), (0xF, 11),
]

# 表 B-10：motion_code 0～16 的码字。
MOTION_CODE = [
    (0x1, 1), (0x1, 2), (0x1, 3), (0x1, 4), (0x3, 6), (0x5, 7), (0x4, 7), (0x3, 7), (0xB, 9),
    (0xA, 9), (0x9, 9), (0x11, 10), (0x10, 10), (0xF, 10), (0xE, 10), (0xD, 10), (0xC, 10),
]

# 表 B-3 的 P 图宏块类型；本脚本只用 "mc"（带运动、没有残差）。
MB_TYPE_P = {"mc": (0x1, 3)}

# 表 B-4 的 B 图宏块类型；本脚本只用 "fwd+back"（前向后向各一组矢量、没有残差）。
MB_TYPE_B = {"fwd+back": (0x2, 2)}

# 码流里的 picture_coding_type 与遍历模型里的图像类型字符。
TYPE_CODE = {"I": 1, "P": 2, "B": 3}
TYPE_CHAR = {1: "I", 2: "P", 3: "B"}

# 场图里的 motion_type（第 6.3.17.2 节）：01 是场预测（一个矢量），10 是两个 16x8 的矢量，
# 11 是双基预测，00 是保留值（解码器按错处理）。
MT_FIELD = 1

NOREF = 0xFFFF
SURFACES = 4


def zigzag_matrix(raster):
    """光栅次序的 8x8 矩阵换成码流里的 Z 字形次序。"""
    return [raster[ZIGZAG[i]] for i in range(64)]


def alt_intra_raster():
    """本脚本载入的自定义帧内矩阵（光栅次序）：与缺省值不同、逐项非平坦。"""
    return [8 + ((row * 3 + col * 5) % 24) for row in range(8) for col in range(8)]


def alt_inter_raster():
    """本脚本载入的自定义帧间矩阵（光栅次序）：与全 16 的缺省值不同。"""
    return [16 + ((row * 5 + col * 3) % 16) for row in range(8) for col in range(8)]


# ---- 位读写 -----------------------------------------------------------------------------------------------------

class BitWriter(object):
    """高位在前的按位写。"""

    def __init__(self):
        self.out = bytearray()
        self.acc = 0
        self.bits = 0

    def put(self, value, count):
        for i in range(count - 1, -1, -1):
            self.acc = ((self.acc << 1) | ((value >> i) & 1)) & 0xFF
            self.bits += 1
            if self.bits == 8:
                self.out.append(self.acc)
                self.acc = 0
                self.bits = 0

    def put_vlc(self, code):
        self.put(code[0], code[1])

    def align(self):
        if self.bits:
            self.put(0, 8 - self.bits)

    def data(self):
        if self.bits:
            raise SystemExit("bit writer is not byte aligned")
        return bytes(self.out)


class BitReader(object):
    """高位在前的按位读；越过末尾的位按 0 读并记在 overrun 里。"""

    def __init__(self, data, byte=0, bit=0):
        self.data = data
        self.bit = byte * 8 + bit
        self.overrun = False

    def u(self, count):
        value = 0
        for _ in range(count):
            at = self.bit >> 3
            if at < len(self.data):
                value = (value << 1) | ((self.data[at] >> (7 - (self.bit & 7))) & 1)
            else:
                self.overrun = True
            self.bit += 1
        return value

    def peek(self, count):
        save = self.bit
        value = self.u(count)
        self.bit = save
        return value


# ---- 图样 -------------------------------------------------------------------------------------------------------

def lcg(seed):
    """定种线性同余：样本只由种子与次序决定，重跑同一份字节。"""
    state = seed & 0xFFFFFFFF

    def nxt():
        nonlocal state
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        return (state >> 16) & 0xFF

    return nxt


def source_frames(width, height, count, seed):
    """图样：亮度渐变 + 8x8 块台阶 + 定种噪点 + 一条移动的竖条，色度两组渐变。"""
    cw, ch = (width + 1) // 2, (height + 1) // 2
    out = bytearray()
    for index in range(count):
        noise = lcg(seed + ((index * 2654435761) & 0xFFFFFFFF))
        bar = (index * 11) % max(1, width - 16)
        y = bytearray(width * height)
        for row in range(height):
            base_row = row * width
            for col in range(width):
                base = 24 + ((col * 2 + row * 3) >> 2) % 176
                step = 14 if ((col >> 3) ^ (row >> 3)) & 1 else 0
                add = 88 if (bar <= col < bar + 16) else 0
                y[base_row + col] = (base + step + add + (noise() >> 6)) & 0xFF
        u = bytearray(cw * ch)
        v = bytearray(cw * ch)
        for row in range(ch):
            for col in range(cw):
                u[row * cw + col] = (70 + col + (row >> 1) + index * 3) & 0xFF
                v[row * cw + col] = (186 - row + (col >> 1) - index * 3) & 0xFF
        out += y
        out += u
        out += v
    return bytes(out)


# ---- 自制码流的写 -----------------------------------------------------------------------------------------------

def put_start(writer, code):
    writer.put(0x00000100 | code, 32)


def seq_header(width, height):
    """序列头（6.2.2.1）：不载入量化矩阵，缺省值由解码器补。"""
    w = BitWriter()
    put_start(w, 0xB3)
    w.put(width, 12)
    w.put(height, 12)
    w.put(2, 4)                      # aspect_ratio_information：4:3
    w.put(3, 4)                      # frame_rate_code：25 Hz
    w.put(0x3FFFF, 18)               # bit_rate_value
    w.put(1, 1)                      # marker_bit
    w.put(112, 10)                   # vbv_buffer_size_value
    w.put(0, 1)                      # constrained_parameters_flag
    w.put(0, 1)                      # load_intra_quantiser_matrix
    w.put(0, 1)                      # load_non_intra_quantiser_matrix
    w.align()
    return w.data()


def seq_ext(width, height, progressive):
    w = BitWriter()
    put_start(w, 0xB5)
    w.put(1, 4)                      # sequence_extension
    w.put(0x48, 8)                   # Main Profile @ Main Level
    w.put(progressive, 1)
    w.put(1, 2)                      # chroma_format：4:2:0
    w.put(width >> 12, 2)
    w.put(height >> 12, 2)
    w.put(0, 12)                     # bit_rate_extension
    w.put(1, 1)                      # marker_bit
    w.put(0, 8)                      # vbv_buffer_size_extension
    w.put(0, 1)                      # low_delay
    w.put(0, 2)                      # frame_rate_extension_n
    w.put(0, 5)                      # frame_rate_extension_d
    w.align()
    return w.data()


def gop_header(closed):
    w = BitWriter()
    put_start(w, 0xB8)
    w.put(0, 1)                      # drop_frame_flag
    w.put(0, 5)                      # time_code：时
    w.put(0, 6)                      # 分
    w.put(1, 1)                      # marker_bit
    w.put(0, 6)                      # 秒
    w.put(0, 6)                      # 帧
    w.put(closed, 1)
    w.put(0, 1)                      # broken_link
    w.align()
    return w.data()


def pic_header(tref, ptype):
    w = BitWriter()
    put_start(w, 0x00)
    w.put(tref & 0x3FF, 10)
    w.put(TYPE_CODE[ptype], 3)
    w.put(0xFFFF, 16)                # vbv_delay
    if ptype in ("P", "B"):
        w.put(0, 1)                  # full_pel_forward_vector
        w.put(7, 3)                  # forward_f_code：MPEG-2 里恒为 7
    if ptype == "B":
        w.put(0, 1)                  # full_pel_backward_vector
        w.put(7, 3)                  # backward_f_code
    w.put(0, 1)                      # extra_bit_picture
    w.align()
    return w.data()


def pic_ext(pce):
    w = BitWriter()
    put_start(w, 0xB5)
    w.put(8, 4)                      # picture_coding_extension
    for code in pce["fcode"]:
        w.put(code, 4)
    w.put(pce["idp"], 2)
    w.put(pce["structure"], 2)
    w.put(pce["tff"], 1)
    w.put(pce["fpfd"], 1)
    w.put(pce["cmv"], 1)
    w.put(pce["qst"], 1)
    w.put(pce["ivf"], 1)
    w.put(pce["as"], 1)
    w.put(pce["rff"], 1)
    w.put(pce["c420"], 1)
    w.put(pce["pf"], 1)
    w.put(0, 1)                      # composite_display_flag
    w.align()
    return w.data()


def matrix_ext(intra=None, inter=None):
    """量化矩阵扩展（6.2.3.2）：四个载入标志，载入的矩阵按 Z 字形次序原样给 64 个 8 位值。"""
    w = BitWriter()
    put_start(w, 0xB5)
    w.put(3, 4)                      # quant_matrix_extension
    for matrix in (intra, inter, None, None):
        if matrix is None:
            w.put(0, 1)
            continue
        w.put(1, 1)
        for value in matrix:
            w.put(value, 8)
    w.align()
    return w.data()


def put_addr(w, increment):
    """macroblock_address_increment：超过 33 的先写 macroblock_escape。"""
    while increment > 33:
        w.put_vlc(MB_INCR[33])
        increment -= 33
    w.put_vlc(MB_INCR[increment - 1])


def put_motion(w, structure, directions, field_select=0):
    """零运动矢量。场图先写一个 motion_type（场预测），之后每个预测方向一组 field_select 与两个
    矢量码；帧图的 frame_pred_frame_dct 为 1，motion_type 由解码器取帧预测、不写在码流里。

    `field_select` 只在场图里写（ISO/IEC 13818-2 第 6.3.17.2 节表 6-18），是绝对的场极性：0 选参考
    帧的顶场、1 选底场，不是"与当前场同奇偶/另一场"那种相对说法。同帧第二场作 P 场时参考帧里只有
    先解出来的那一场，必须按那一场的实际极性写（见 plain_slices 的注释）。"""
    if structure != 3:
        w.put(MT_FIELD, 2)
        for _ in range(directions):
            w.put(field_select, 1)   # field_select：0 = 顶场、1 = 底场（绝对极性）
            w.put_vlc(MOTION_CODE[0])
            w.put_vlc(MOTION_CODE[0])
    else:
        for _ in range(directions):
            w.put_vlc(MOTION_CODE[0])
            w.put_vlc(MOTION_CODE[0])


def plain_slices(ptype, structure, rows, mbw, quant, extra_first, field_select=0,
                 allow_skip=True):
    """P/B 图的片，一行一片。P 图每个宏块带运动、没有残差，每四个宏块跳过一个（跳过没有语法，由
    下一个宏块的地址增量带过；行末不跳过）；B 图每个宏块前向后向各一组零矢量、没有残差。

    `allow_skip` 为假时一个宏块也不跳过、全部按编码宏块写，且 `field_select` 由调用者按第一场的实际
    极性给（0 = 顶场、1 = 底场，第 6.3.17.2 节表 6-18 的绝对极性）。这些图是同帧的第二场（前一幅
    图像与它同 temporal_reference，是同一帧的第一场）：它的参考帧就是当前这一帧，帧里只有先解出来
    的第一场。ISO/IEC 13818-2 第 7.6.6.1 节规定 P 场图里跳过的宏块的预测"来自与被预测场同奇偶的
    场"，跳过又没有码字可以改写选法；第二场与第一场极性相反，同奇偶那一场在参考帧里还不存在，于是
    这条预测落到第 7.6.3.8 节禁止的位置（"预测只能取自参考帧或参考场里真正编过的片"）。板上实测
    正是如此：底场那些块读到未初始化的内容（D3D 0x00、direct 0xCD、FFmpeg 0x80 三路不一致，差
    16 KiB = 128×128）。把宏块逐个写出来、field_select 指向第一场实际极性，预测就落在真正解出来的
    样本上。"""
    out = bytearray()
    for row in range(rows):
        w = BitWriter()
        w.put(quant, 5)
        if extra_first and row == 0:
            w.put(1, 1)              # extra_bit_slice
            w.put(0x5A, 8)           # extra_information_slice
            w.put(0, 1)              # extra_bit_slice
        else:
            w.put(0, 1)
        run = 0
        for mbx in range(mbw):
            if allow_skip and (ptype == "P") and (mbx % 4 == 3) and (mbx < mbw - 1):
                run += 1
                continue
            put_addr(w, run + 1)
            run = 0
            if ptype == "P":
                w.put_vlc(MB_TYPE_P["mc"])
                put_motion(w, structure, 1, field_select)
            else:
                w.put_vlc(MB_TYPE_B["fwd+back"])
                put_motion(w, structure, 2)
        if run != 0:
            raise SystemExit("a P slice ends with a skipped macroblock")
        w.align()
        out += b"\x00\x00\x01" + bytes([1 + row]) + w.data()
    return bytes(out)


# ---- 解析：期望值一侧的独立走读 ---------------------------------------------------------------------------------

def start_codes(es):
    """按起始码前缀 00 00 01 切开，给出 (偏移, 起始码值) 的列表。"""
    out = []
    at = 0
    while at + 4 <= len(es):
        if es[at] == 0 and es[at + 1] == 0 and es[at + 2] == 1:
            out.append((at, es[at + 3]))
            at += 3
        else:
            at += 1
    return out


def default_matrices():
    """四张表按 Z 字形次序：帧内亮度、帧间亮度、帧内色度（随亮度）、帧间色度（随亮度）。"""
    intra = zigzag_matrix(DEFAULT_INTRA)
    return [list(intra), [16] * 64, list(intra), [16] * 64]


def first_mb_x(reader, mbw):
    """片里第一个宏块的列：照 ffmpeg mpeg_decode_slice 读增量码，escape 加 33。"""
    column = 0
    for _ in range(256):
        hit = -1
        for index, (code, bits) in enumerate(MB_INCR):
            if reader.peek(bits) == code:
                hit = index
                break
        if hit < 0 or reader.overrun:
            raise SystemExit("the first macroblock_address_increment is not a code of table B-1")
        reader.u(MB_INCR[hit][1])
        if hit == 33:
            column += 33
        elif hit < 33:
            column += hit
            if column >= mbw:
                raise SystemExit("the first macroblock_address_increment points past the picture width")
            return column
    raise SystemExit("macroblock_address_increment runs on")


def parse_es(es, name):
    """按语法逐幅读一段基本流。返回 (段级信息, 逐图像的表)。"""
    seq = {
        "width": 0, "height": 0, "progseq": 1, "chroma": 1, "mpeg2": 0,
        "q": default_matrices(), "closed_gop": 0,
    }
    pics = []
    cur = None
    codes = start_codes(es)
    for index, (at, code) in enumerate(codes):
        is_slice = 0x01 <= code <= 0xAF
        if is_slice:
            if cur is None:
                raise SystemExit("%s: a slice at byte %u has no picture header" % (name, at))
            cur["slices"].append(at)
            continue
        # 一幅图像的片之后出现的第一个非片起始码就是它的末尾；图像头与扩展之间的起始码不结束它。
        if cur is not None and cur["slices"]:
            cur["end"] = at
            cur["q"] = [list(t) for t in seq["q"]]
            pics.append(cur)
            cur = None
        if code == 0xB3:
            reader = BitReader(es, at + 4)
            seq["width"] = reader.u(12)
            seq["height"] = reader.u(12)
            reader.u(4)
            reader.u(4)
            reader.u(18)
            reader.u(1)
            reader.u(10)
            reader.u(1)
            seq["q"] = default_matrices()
            if reader.u(1):
                intra = [reader.u(8) for _ in range(64)]
                seq["q"][0] = list(intra)
                seq["q"][2] = list(intra)
            if reader.u(1):
                inter = [reader.u(8) for _ in range(64)]
                seq["q"][1] = list(inter)
                seq["q"][3] = list(inter)
            if reader.overrun:
                raise SystemExit("%s: the sequence header at byte %u is truncated" % (name, at))
            if seq["width"] == 0 or seq["height"] == 0:
                raise SystemExit("%s: the sequence header at byte %u has size %ux%u"
                                 % (name, at, seq["width"], seq["height"]))
            seq["mpeg2"] = 0
            seq["progseq"] = 1
            seq["chroma"] = 1
        elif code == 0xB5:
            reader = BitReader(es, at + 4)
            ident = reader.u(4)
            if ident == 1:
                reader.u(8)
                seq["progseq"] = reader.u(1)
                seq["chroma"] = reader.u(2)
                seq["width"] |= reader.u(2) << 12
                seq["height"] |= reader.u(2) << 12
                seq["mpeg2"] = 1
            elif ident == 3:
                for slot in range(4):
                    if reader.u(1):
                        table = [reader.u(8) for _ in range(64)]
                        seq["q"][slot] = list(table)
                        if slot == 0:
                            seq["q"][2] = list(table)
                        elif slot == 1:
                            seq["q"][3] = list(table)
            elif ident == 8:
                if cur is None:
                    raise SystemExit("%s: a picture coding extension at byte %u has no picture header"
                                     % (name, at))
                if cur["pce"] is not None:
                    raise SystemExit("%s: the picture at byte %u has two picture coding extensions"
                                     % (name, cur["at"]))
                pce = {}
                pce["fcode"] = [reader.u(4) for _ in range(4)]
                pce["idp"] = reader.u(2)
                pce["structure"] = reader.u(2)
                pce["tff"] = reader.u(1)
                pce["fpfd"] = reader.u(1)
                pce["cmv"] = reader.u(1)
                pce["qst"] = reader.u(1)
                pce["ivf"] = reader.u(1)
                pce["as"] = reader.u(1)
                pce["rff"] = reader.u(1)
                pce["c420"] = reader.u(1)
                pce["pf"] = reader.u(1)
                pce["cdf"] = reader.u(1)
                if pce["structure"] == 0:
                    raise SystemExit("%s: the picture coding extension at byte %u has picture_structure 0"
                                     % (name, at))
                cur["pce"] = pce
            if reader.overrun:
                raise SystemExit("%s: the extension (id %u) at byte %u is truncated" % (name, ident, at))
        elif code == 0xB8:
            reader = BitReader(es, at + 4)
            reader.u(25)
            seq["closed_gop"] = reader.u(1)
        elif code == 0x00:
            reader = BitReader(es, at + 4)
            cur = {
                "at": at, "end": None, "slices": [],
                "tref": reader.u(10), "type": None, "pce": None,
                "mpeg1": 1 if seq["mpeg2"] == 0 else 0, "progseq": seq["progseq"],
                "chroma": seq["chroma"], "q": [list(t) for t in seq["q"]],
                "closed_gop": seq["closed_gop"], "width": seq["width"], "height": seq["height"],
                "fcode": [0, 0, 0, 0],
            }
            cur["type"] = reader.u(3)
            reader.u(16)
            if cur["type"] in (2, 3):
                reader.u(1)
                cur["fcode"][0] = reader.u(3)
            if cur["type"] == 3:
                reader.u(1)
                cur["fcode"][1] = reader.u(3)
    if cur is not None:
        cur["end"] = len(es)
        cur["q"] = [list(t) for t in seq["q"]]
        pics.append(cur)
    return seq, pics


def walk(es, pics, name):
    """探针的遍历模型（vdecprobe_mpeg2.h 的 Vlm2WalkInit/Vlm2Next/Vlm2Finish 同一套规则）：
    表面号、参考、是否跳过、是否完成一帧与输出帧号都在这里定。"""
    a0 = a1 = NOREF
    anchors = 0
    pend = None
    pend_prev = 0
    out = 0
    table = []
    for index, pic in enumerate(pics):
        mpeg1 = pic["mpeg1"]
        if pic["type"] not in TYPE_CHAR:
            raise SystemExit("%s: picture %u has picture_coding_type %u" % (name, index, pic["type"]))
        if mpeg1 == 0 and pic["pce"] is None:
            raise SystemExit("%s: MPEG-2 picture %u has no picture coding extension" % (name, index))
        struct = 3 if mpeg1 else pic["pce"]["structure"]
        is_field = struct != 3
        typ = TYPE_CHAR[pic["type"]]
        second = 0
        surface = NOREF
        fwd = NOREF
        bwd = NOREF
        skip = 0
        if is_field and pend is not None and pend["structure"] != struct:
            second = 1
            surface = pend["surface"]
            skip = pend["skip"]
            if skip == 0:
                if typ == "P":
                    fwd = pend_prev
                elif typ == "B":
                    fwd = pend["fwd"]
                    bwd = pend["bwd"]
            pend = None
        else:
            if is_field and pend is not None:
                raise SystemExit("%s: picture %u is a field of the same parity as the unpaired field "
                                 "before it" % (name, index))
            if typ == "B" and anchors < 2 and pic["closed_gop"] == 0:
                skip = 1
            elif typ != "B":
                prev = a1
                surface = 0
                while surface in (a0, a1):
                    surface += 1
                if surface >= SURFACES:
                    raise SystemExit("%s: no surface left for picture %u" % (name, index))
                a0 = a1
                a1 = surface
                anchors += 1
                pend_prev = prev if prev != NOREF else surface
                fwd = NOREF if typ == "I" else pend_prev
            else:
                if a1 == NOREF:
                    raise SystemExit("%s: B picture %u comes before any I or P picture" % (name, index))
                surface = 0
                while surface in (a0, a1):
                    surface += 1
                if surface >= SURFACES:
                    raise SystemExit("%s: no surface left for picture %u" % (name, index))
                fwd = a0 if a0 != NOREF else a1
                bwd = a1
            if is_field:
                pend = {
                    "structure": struct, "surface": surface, "skip": skip,
                    "fwd": fwd, "bwd": bwd,
                }
        mbw = (pic["width"] + 15) // 16
        if mpeg1 or pic["progseq"]:
            mbh = (pic["height"] + 15) // 16
        else:
            mbh = 2 * ((pic["height"] + 31) // 32)
        if not pic["slices"]:
            raise SystemExit("%s: picture %u has no slice" % (name, index))
        first = pic["slices"][0]
        reader = BitReader(es, first + 4)
        row = {
            "index": index, "seg": name, "pic": pic, "type": typ, "struct": struct,
            "second": second, "skip": skip, "surface": surface, "fwd": fwd, "bwd": bwd,
            "slices": len(pic["slices"]), "first": first, "bytes": pic["end"] - first,
            "done": 1 if (skip == 0 and (not is_field or second)) else 0,
            "tref": pic["tref"], "mbw": mbw, "mbh": mbh, "mpeg1": mpeg1, "pce": pic["pce"],
            "row": es[first + 3] - 1, "quant": 0, "mbbit": 0,
            "first_type": TYPE_CHAR[pics[index - 1]["type"]] if second else typ,
        }
        row["quant"] = reader.u(5)
        extra = 0
        while reader.u(1) != 0 and extra < 64:
            reader.u(8)
            extra += 1
        row["mbbit"] = 32 + 5 + 9 * extra + 1
        first_mb_x(reader, mbw)
        row["out"] = out if row["done"] else NOREF
        if row["done"]:
            out += 1
        table.append(row)
    return table, out


def display_order(table):
    """显示次序：完成一帧的图像按 temporal_reference 排（一场对的两场同号，只有第二场完成一帧）。"""
    done = [row for row in table if row["done"]]
    return sorted(done, key=lambda row: (row["tref"], row["struct"]))


def field_case(row):
    """一幅图像的字段期望（与 VLM2_VEC_FIELD 一一对应）。"""
    pic = row["pic"]
    if row["mpeg1"]:
        fwd_code = pic["fcode"][0] if pic["type"] >= 2 else 0xF
        bwd_code = pic["fcode"][1] if pic["type"] == 3 else 0xF
        fcodes = (fwd_code << 12) | (fwd_code << 8) | (bwd_code << 4) | bwd_code
        pce_value = 0
    else:
        pce = row["pce"]
        fcodes = ((pce["fcode"][0] << 12) | (pce["fcode"][1] << 8) |
                  (pce["fcode"][2] << 4) | pce["fcode"][3])
        pce_value = ((pce["idp"] << 14) | (pce["structure"] << 12) | (pce["tff"] << 11) |
                     (pce["fpfd"] << 10) | (pce["cmv"] << 9) | (pce["qst"] << 8) |
                     (pce["ivf"] << 7) | (pce["as"] << 6) | (pce["rff"] << 5) |
                     (pce["c420"] << 4) | (pce["pf"] << 3))
    intra_default = zigzag_matrix(DEFAULT_INTRA)
    if pic["q"][0] != intra_default:
        matrix = 1
    elif pic["q"][1] != [16] * 64:
        matrix = 2
    else:
        matrix = 0
    return {
        "seg": row["seg"], "index": row["index"], "fcodes": fcodes, "pce": pce_value,
        "widthm1": row["mbw"] - 1, "heightm1": (row["mbh"] >> (0 if row["struct"] == 3 else 1)) - 1,
        "structure": row["struct"], "second": row["second"],
        "intra": 1 if row["type"] == "I" else 0, "backward": 1 if row["type"] == "B" else 0,
        "row": row["row"], "quant": row["quant"], "mbbit": row["mbbit"], "matrix": matrix,
    }


# ---- ffmpeg -----------------------------------------------------------------------------------------------------

def run(cmd, stdin_bytes=None):
    proc = subprocess.run(cmd, input=stdin_bytes, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        sys.stderr.write("command failed (%d): %s\n%s\n"
                         % (proc.returncode, " ".join(cmd), proc.stderr.decode("utf-8", "replace")))
        raise SystemExit(2)
    return proc.stdout


def encode_frames(ffmpeg, codec, width, height, frames, options, payload, work, name):
    """把图样写成 rawvideo 交编码器，回基本流的字节。"""
    path = os.path.join(work, name + ".es")
    cmd = [ffmpeg, "-hide_banner", "-loglevel", "error",
           "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "%dx%d" % (width, height), "-r", "25",
           "-i", "-", "-frames:v", str(frames),
           "-c:v", codec, "-pix_fmt", "yuv420p"] + options + ["-f", codec, "-y", path]
    run(cmd, stdin_bytes=payload)
    with open(path, "rb") as fh:
        return fh.read()


def decode_frames(ffmpeg, es, work, name):
    """参照解码器的读数：显示次序的 I420 显示帧。`-fps_mode passthrough` 保证不复制不丢帧
    （缺省的 vsync 会按时戳补帧，读出的帧数就对不上了）。"""
    path = os.path.join(work, name + ".es")
    with open(path, "wb") as fh:
        fh.write(es)
    return run([ffmpeg, "-hide_banner", "-loglevel", "error", "-i", path, "-fps_mode", "passthrough",
                "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"])


def probe_types(ffprobe, es, work, name):
    path = os.path.join(work, name + "-probe.es")
    with open(path, "wb") as fh:
        fh.write(es)
    text = run([ffprobe, "-hide_banner", "-loglevel", "error",
                "-show_entries", "frame=pict_type", "-of", "csv=p=0", path]).decode("utf-8", "replace")
    return [line.strip() for line in text.splitlines() if line.strip()]


# ---- 像素读数 ---------------------------------------------------------------------------------------------------

def view_crc(frame, width, height):
    """可见区 NV12 的 CRC32：先 Height 行亮度、每行 Width 字节，再 (Height+1)/2 行色度、每行按
    偶数取整的 Width 字节（Cb、Cr 交错）。"""
    cw, ch = (width + 1) // 2, (height + 1) // 2
    buf = bytearray(frame[0:width * height])
    cb = width * height
    cr = cb + cw * ch
    for row in range(ch):
        for col in range(cw):
            buf.append(frame[cb + row * cw + col])
            buf.append(frame[cr + row * cw + col])
    return zlib.crc32(bytes(buf)) & 0xFFFFFFFF


def block_count(width, height):
    """每帧的块数：亮度 16x16 块，加 Cb、Cr 各一组 8x8 块（色度平面宽高按 2 向上取整）。"""
    cw, ch = (width + 1) // 2, (height + 1) // 2
    return ((width + 15) // 16) * ((height + 15) // 16) + 2 * ((cw + 7) // 8) * ((ch + 7) // 8)


def block_sums(frame, width, height):
    """可见区的块样本和，块序与 VlmBlockWhere/VlmBlockSum 相同。"""
    cw, ch = (width + 1) // 2, (height + 1) // 2
    lw, lh = (width + 15) // 16, (height + 15) // 16
    bw, bh = (cw + 7) // 8, (ch + 7) // 8
    out = []
    for by in range(lh):
        for bx in range(lw):
            total = 0
            for row in range(by * 16, min((by + 1) * 16, height)):
                base = row * width
                for col in range(bx * 16, min((bx + 1) * 16, width)):
                    total += frame[base + col]
            out.append(total)
    cb = width * height
    cr = cb + cw * ch
    for plane in (cb, cr):
        for by in range(bh):
            for bx in range(bw):
                total = 0
                for row in range(by * 8, min((by + 1) * 8, ch)):
                    base = plane + row * cw
                    for col in range(bx * 8, min((bx + 1) * 8, cw)):
                        total += frame[base + col]
                out.append(total)
    if len(out) != block_count(width, height):
        raise SystemExit("the block sum count does not follow VlmBlockCount")
    return out


# ---- 五段的定义 -------------------------------------------------------------------------------------------------

# 段名、表名前缀、MPEG-1 标志、宽高与自检的期望。段名与表名是探针的 C 代码按名字用的标识
# （k_vlkRuns 与 k_vlm2*），换码流不改名。
SEGMENTS = [
    {"name": "mpeg2-matrixbench", "prefix": "Matrixbench", "mpeg1": 0, "width": 712, "height": 232,
     "pictures": 10, "frames": 10, "skips": 0, "structs": {3}},
    {"name": "mpeg2-sony-ct3", "prefix": "SonyCt3", "mpeg1": 0, "width": 320, "height": 256,
     "pictures": 10, "frames": 7, "skips": 0, "structs": {1, 2, 3}},
    {"name": "mpeg2-field", "prefix": "Field", "mpeg1": 0, "width": 352, "height": 256,
     "pictures": 8, "frames": 4, "skips": 0, "structs": {1, 2}},
    {"name": "mpeg1-zelda", "prefix": "Zelda", "mpeg1": 1, "width": 192, "height": 128,
     "pictures": 10, "frames": 10, "skips": 0, "structs": {3}},
    {"name": "mpeg1-japad", "prefix": "Japad", "mpeg1": 1, "width": 320, "height": 192,
     "pictures": 12, "frames": 10, "skips": 2, "structs": {3}},
]

# mpeg2-sony-ct3：顶场先的 I/P 场对、两幅 P 帧图、底场先的 B 场对、底场先的 I/P 场对、两幅 B 帧图。
# 解码次序必须让每幅 B 图的两幅锚帧把它夹在显示次序中间（与真正的编码器同一套约束），否则参照
# 解码器的输出次序与遍历模型的显示次序对不上；temporal_reference 按显示次序给，一场对的两场同号。
# 场对里与前一幅图像同号的那一场是这一帧的第二场：它的参考帧就是当前这一帧、里面只有第一场（
# P 场因此不写跳过的宏块，field_select 按第一场的实际极性写，见 plain_slices）。
SONYCT3_PLAN = [
    {"type": "I", "struct": 1, "tref": 0, "source": "intra", "seed": 0x51D0C0DE, "quant": 4},
    {"type": "P", "struct": 2, "tref": 0, "source": "plain", "quant": 8},
    {"type": "P", "struct": 3, "tref": 1, "source": "plain", "quant": 8},
    {"type": "P", "struct": 3, "tref": 3, "source": "plain", "quant": 8},
    {"type": "B", "struct": 2, "tref": 2, "source": "plain", "quant": 10},
    {"type": "B", "struct": 1, "tref": 2, "source": "plain", "quant": 10},
    {"type": "I", "struct": 2, "tref": 6, "source": "intra", "seed": 0x51D0C0DF, "quant": 4},
    {"type": "P", "struct": 1, "tref": 6, "source": "plain", "quant": 8},
    {"type": "B", "struct": 3, "tref": 4, "source": "plain", "quant": 10},
    {"type": "B", "struct": 3, "tref": 5, "source": "plain", "quant": 10},
]

# mpeg2-field：四对场图，第一场是 I 顶场，其后都是 P 图。每对的第二场与第一场极性相反：参考帧是当前
# 这一帧、只有第一场，P 场因此不写跳过的宏块、field_select 按第一场的实际极性写（见 plain_slices）。
FIELD_PLAN = [
    {"type": "I", "struct": 1, "tref": 0, "source": "intra", "seed": 0x0F1E2D3C, "quant": 4},
    {"type": "P", "struct": 2, "tref": 0, "source": "plain", "quant": 10, "extra": 1},
    {"type": "P", "struct": 1, "tref": 1, "source": "plain", "quant": 10},
    {"type": "P", "struct": 2, "tref": 1, "source": "plain", "quant": 10},
    {"type": "P", "struct": 2, "tref": 2, "source": "plain", "quant": 10},
    {"type": "P", "struct": 1, "tref": 2, "source": "plain", "quant": 10},
    {"type": "P", "struct": 1, "tref": 3, "source": "plain", "quant": 10},
    {"type": "P", "struct": 2, "tref": 3, "source": "plain", "quant": 10},
]

# 量化矩阵扩展挂在哪一幅图像上：段名 -> (图像号, 载入哪几张)。载入之后一直生效（与探针的走读
# 相同），所以 VLM2_VEC_FIELD 的 Matrix 列按同一个规则算。
MATRIX_AT = {
    "mpeg2-sony-ct3": (1, "inter"),
    "mpeg2-field": (0, "intra+inter"),
}

# VLM2_FIELD_COUNT 的十二幅图像：(段名, 图像号)。
FIELD_CASES = [
    ("mpeg2-sony-ct3", 0), ("mpeg2-sony-ct3", 1), ("mpeg2-sony-ct3", 2),
    ("mpeg2-sony-ct3", 4), ("mpeg2-sony-ct3", 6), ("mpeg2-sony-ct3", 9),
    ("mpeg2-field", 0),
    ("mpeg1-zelda", 0), ("mpeg1-zelda", 1), ("mpeg1-zelda", 2),
    ("mpeg2-matrixbench", 0), ("mpeg2-matrixbench", 1),
]

# 帧内 VLC 表、帧内 DC 精度、量化映射与扫描次序都由本脚本显式钉住：场图段复用编码器给的片数据，
# 声明这几项的图像编码扩展必须与编码器写的一致（encode_intra_picture 里再核一遍）。
ENCODE_OPTIONS = {
    "mpeg2video": ["-q:v", "12", "-g", "10", "-bf", "1", "-intra_vlc", "0",
                   "-intra_dc_precision", "0", "-non_linear_quant", "0", "-alternate_scan", "0",
                   "-seq_disp_ext", "0"],
    "mpeg1video": ["-q:v", "10", "-g", "18", "-bf", "2", "-seq_disp_ext", "0"],
}


def pce_template():
    """自写的图像编码扩展的缺省值；structure/tff/fpfd/pf/c420 由每幅图像改。"""
    return {"fcode": [7, 7, 7, 7], "idp": 0, "structure": 3, "tff": 0, "fpfd": 1, "cmv": 0,
            "qst": 0, "ivf": 0, "as": 0, "rff": 0, "c420": 1, "pf": 1}


def encode_intra_picture(ffmpeg, width, height, seed, work, tag):
    """一幅帧内图：回它的片数据字节。片数据原样接进自制的码流，宏块数与场图的宏块数相同。"""
    payload = source_frames(width, height, 1, seed)
    es = encode_frames(ffmpeg, "mpeg2video", width, height, 1, ENCODE_OPTIONS["mpeg2video"],
                       payload, work, "intra-%dx%d-%s" % (width, height, tag))
    seq, pics = parse_es(es, tag)
    if len(pics) != 1:
        raise SystemExit("%s: the encoder wrote %u pictures, one expected" % (tag, len(pics)))
    pic = pics[0]
    if pic["type"] != 1 or pic["pce"] is None:
        raise SystemExit("%s: the encoder did not write an intra picture with a picture coding extension"
                         % tag)
    for key in ("idp", "ivf", "as", "cmv", "qst"):
        if pic["pce"][key] != 0:
            raise SystemExit("%s: the encoder set %s, the generated picture headers assume 0"
                             % (tag, key))
    slices = len(pic["slices"])
    spans = []
    for i, at in enumerate(pic["slices"]):
        end = pic["slices"][i + 1] if i + 1 < slices else pic["end"]
        spans.append(es[at:end])
    return b"".join(spans)


def check_skip_reference(name, plan, index):
    """首场 P 图允许跳过宏块的前提：参考帧（本帧之前、temporal_reference 不同的最后那一帧）已经整帧
    解出来、两场都排在它的解码次序前面。第 7.6.6.1 节规定跳过宏块的预测取参考帧里与当前场同奇偶的
    那一场，参考帧缺一场就会落到第 7.6.3.8 节禁止的位置。"""
    tref = plan[index]["tref"]
    before = [row for row in plan[:index] if row["tref"] != tref]
    if not before:
        raise SystemExit("%s: picture %u skips macroblocks without a reference frame" % (name, index))
    ref_tref = before[-1]["tref"]
    fields = [row["struct"] for row in plan[:index] if row["tref"] == ref_tref]
    if len(fields) != 2 or fields[0] == fields[1]:
        raise SystemExit("%s: picture %u skips macroblocks against a half decoded reference frame "
                         "(structures %s)" % (name, index, fields))


def read_vlc(reader, table):
    """按码表把一个可变长码读回来（表按位长递增，前缀无歧义）。"""
    for index, (code, bits) in enumerate(table):
        if reader.peek(bits) == code:
            reader.u(bits)
            return index
    raise SystemExit("a variable length code outside the table")


def check_field_selects(es, name, plan):
    """从写好的码流里把每幅同帧第二场 P 图的 field_select 读回来（与写它的位操作各算一遍），必须是
    第一场的实际极性（0 = 顶场、1 = 底场），不得等于这一幅图像自己的场。"""
    seq, pics = parse_es(es, name)
    if len(pics) != len(plan):
        raise SystemExit("%s: the stream has %u picture(s), the plan has %u"
                         % (name, len(pics), len(plan)))
    mbw = (seq["width"] + 15) // 16
    for index, pic in enumerate(plan):
        same_frame = index > 0 and plan[index - 1]["tref"] == pic["tref"]
        if pic["type"] != "P" or pic["struct"] == 3 or not same_frame:
            continue
        want = plan[index - 1]["struct"] - 1
        if want == pic["struct"] - 1:
            raise SystemExit("%s: picture %u would select its own field (field_select %u)"
                             % (name, index, want))
        values = []
        for at in pics[index]["slices"]:
            reader = BitReader(es, at + 4)
            reader.u(5)                      # quantiser_scale_code
            while reader.u(1) != 0:          # extra_bit_slice
                reader.u(8)                  # extra_information_slice
            for _ in range(mbw):
                increment = read_vlc(reader, MB_INCR) + 1
                if increment != 1:
                    raise SystemExit("%s: picture %u has a macroblock_address_increment %u, 1 expected "
                                     "(these pictures code every macroblock)"
                                     % (name, index, increment))
                if reader.peek(3) != MB_TYPE_P["mc"][0]:
                    raise SystemExit("%s: picture %u has a macroblock that is not 'mc'" % (name, index))
                reader.u(3)
                if reader.u(2) != MT_FIELD:
                    raise SystemExit("%s: picture %u has a macroblock that is not field predicted"
                                     % (name, index))
                values.append(reader.u(1))
                read_vlc(reader, MOTION_CODE)
                read_vlc(reader, MOTION_CODE)
            if reader.overrun:
                raise SystemExit("%s: the slice of picture %u runs past its end" % (name, index))
        if len(values) != mbw * len(pics[index]["slices"]) or [v for v in values if v != want]:
            raise SystemExit("%s: picture %u writes field_select %s, %u (the first field's polarity) "
                             "expected" % (name, index, sorted(set(values)), want))


def build_field_segment(spec, ffmpeg, work):
    """场图段：序列头、序列扩展、GOP 头与逐图像的图像头、图像编码扩展、量化矩阵扩展、片全由本脚本写。"""
    width, height = spec["width"], spec["height"]
    plan = SONYCT3_PLAN if spec["name"] == "mpeg2-sony-ct3" else FIELD_PLAN
    mbw = (width + 15) // 16
    mbh = 2 * ((height + 31) // 32)
    matrix_pic, matrix_kind = MATRIX_AT[spec["name"]]
    intra = zigzag_matrix(alt_intra_raster())
    inter = zigzag_matrix(alt_inter_raster())
    es = bytearray()
    es += seq_header(width, height)
    es += seq_ext(width, height, 0)
    es += gop_header(1)
    cache = {}
    for index, pic in enumerate(plan):
        pce = pce_template()
        pce["structure"] = pic["struct"]
        # top_field_first 恒为 0：ISO/IEC 13818-2 第 6.3.10 节规定场图的这一位为 0，一对场图的先后由图像
        # 在解码次序里的位置表达（顶场先就是先顶场后底场），不由这一位表达。写 1 会把这一位经 DXVA 的
        # wBitstreamPCEelements（bit11）原样送进 VDPU121 寄存器 120 的 bit5（M2_TOPFIELDFIRST_E），与
        # 同一帧另一场的值不一致；ISO/IEC 13818-4 的一致性码流 sony-ct3.bs 里每一幅场图这一位也都是 0。
        pce["tff"] = 0
        if pic["struct"] == 3:
            pce["fpfd"] = 1
            pce["pf"] = 1
            pce["c420"] = 1
        else:
            pce["fpfd"] = 0
            pce["pf"] = 0
            pce["c420"] = 0
        es += pic_header(pic["tref"], pic["type"])
        es += pic_ext(pce)
        if index == matrix_pic:
            es += matrix_ext(intra if matrix_kind == "intra+inter" else None, inter)
        if pic["source"] == "intra":
            field_height = height if pic["struct"] == 3 else height // 2
            key = (field_height, pic["seed"])
            if key not in cache:
                cache[key] = encode_intra_picture(ffmpeg, width, field_height, pic["seed"], work,
                                                  "%s-%u" % (spec["name"], index))
            es += cache[key]
        else:
            rows = mbh >> (1 if pic["struct"] != 3 else 0)
            # 同帧第二场（前一幅图像与它同 temporal_reference）作 P 场时，参考帧就是当前这一帧、
            # 里面只有先解出来的那一场：与当前场同奇偶的参考场还不存在，跳过的宏块会把预测落进还
            # 没解的场（ISO/IEC 13818-2 第 7.6.6.1 节与第 7.6.3.8 节，见 plain_slices 的注释）。
            # 这些图一个宏块也不跳过，field_select 按第一场的实际极性写：第 6.3.17.2 节表 6-18 是
            # 绝对极性（0 = 顶场、1 = 底场），第一场是顶场写 0、是底场写 1，绝不能写成本场自身的极性。
            same_frame = index > 0 and plan[index - 1]["tref"] == pic["tref"]
            second_p_field = pic["type"] == "P" and pic["struct"] != 3 and same_frame
            if second_p_field:
                first = plan[index - 1]["struct"]
                if first not in (1, 2) or first == pic["struct"]:
                    raise SystemExit("%s: picture %u is not the second field of a field pair"
                                     % (spec["name"], index))
                select = first - 1
                if select == pic["struct"] - 1:
                    raise SystemExit("%s: picture %u selects its own field (field_select %u), which is "
                                     "not decoded yet" % (spec["name"], index, select))
            else:
                select = 0
                if pic["type"] == "P" and pic["struct"] != 3:
                    check_skip_reference(spec["name"], plan, index)
            es += plain_slices(pic["type"], pic["struct"], rows, mbw, pic["quant"],
                               pic.get("extra", 0), select, not second_p_field)
    check_field_selects(bytes(es), spec["name"], plan)
    return bytes(es)


def encode_segment(spec, ffmpeg, work):
    """ffmpeg 编码器给整段：mpeg2-matrixbench 编 10 幅帧图；两段 MPEG-1 分别从第一个与第二个
    序列头起截取。"""
    width, height = spec["width"], spec["height"]
    if spec["name"] == "mpeg2-matrixbench":
        return encode_frames(ffmpeg, "mpeg2video", width, height, 10,
                             ENCODE_OPTIONS["mpeg2video"],
                             source_frames(width, height, 10, 0x716236), work, spec["name"])
    # mpeg1-japad 编 48 幅、从第二个序列头起截取前 12 幅图像：-g 18 -bf 2 时一个 GOP 有 16 幅，
    # 第二个 GOP 的 closed_gop 是 0，解码次序里紧跟第一幅 I 的两幅 B 在显示次序里排在它之前、前向
    # 参考落在上一段 GOP 里，取不到就跳过。
    total = 48 if spec["name"] == "mpeg1-japad" else 10
    es = encode_frames(ffmpeg, "mpeg1video", width, height, total, ENCODE_OPTIONS["mpeg1video"],
                       source_frames(width, height, total, 0x2E1DA05A), work,
                       spec["name"] + "-full")
    if spec["name"] == "mpeg1-zelda":
        return es
    heads = [at for at, code in start_codes(es) if code == 0xB3]
    if len(heads) < 2:
        raise SystemExit("%s: the encoder wrote %u sequence header(s), two expected"
                         % (spec["name"], len(heads)))
    _, pics = parse_es(es, spec["name"])
    start = next(i for i, pic in enumerate(pics) if pic["at"] > heads[1])
    if start + 12 >= len(pics):
        raise SystemExit("%s: the second GOP has %u picture(s), thirteen needed"
                         % (spec["name"], len(pics) - start))
    return es[heads[1]:pics[start + 12]["at"]]


def build(ffmpeg, ffprobe, work):
    """五段码流、遍历模型的逐图像表与逐帧的像素读数。"""
    segments = []
    for spec in SEGMENTS:
        if spec["name"] in MATRIX_AT:
            es = build_field_segment(spec, ffmpeg, work)
        else:
            es = encode_segment(spec, ffmpeg, work)
        seq, pics = parse_es(es, spec["name"])
        if (seq["width"], seq["height"]) != (spec["width"], spec["height"]):
            raise SystemExit("%s: the sequence header says %ux%u, the table says %ux%u"
                             % (spec["name"], seq["width"], seq["height"],
                                spec["width"], spec["height"]))
        if (seq["mpeg2"] == 0) != bool(spec["mpeg1"]):
            raise SystemExit("%s: the MPEG-1 flag does not match the stream" % spec["name"])
        table, frames = walk(es, pics, spec["name"])

        order = display_order(table)
        if len(pics) != spec["pictures"] or frames != spec["frames"]:
            raise SystemExit("%s: %u picture(s) and %u frame(s), %u and %u expected"
                             % (spec["name"], len(pics), frames, spec["pictures"], spec["frames"]))
        if len(order) != frames:
            raise SystemExit("%s: %u output frame(s), %u picture(s) complete one"
                             % (spec["name"], len(order), frames))
        skips = len([row for row in table if row["skip"]])
        if skips != spec["skips"]:
            raise SystemExit("%s: %u picture(s) skipped, %u expected"
                             % (spec["name"], skips, spec["skips"]))
        structs = set(row["struct"] for row in table)
        if structs != spec["structs"]:
            raise SystemExit("%s: picture_structure values %s, %s expected"
                             % (spec["name"], sorted(structs), sorted(spec["structs"])))
        if spec["mpeg1"] and any(row["mpeg1"] != 1 for row in table):
            raise SystemExit("%s: a picture is not MPEG-1" % spec["name"])
        # 第 6.3.10 节：场图的 top_field_first 为 0，一对场的先后只由解码次序表达
        if any(row["pce"]["tff"] != 0 for row in table
               if (row["pce"] is not None) and (row["struct"] != 3)):
            raise SystemExit("%s: a field picture sets top_field_first, the standard requires 0" % spec["name"])
        if pics[0]["closed_gop"] != (0 if spec["name"] == "mpeg1-japad" else 1):
            raise SystemExit("%s: closed_gop of the first picture is %u"
                             % (spec["name"], pics[0]["closed_gop"]))

        width, height = spec["width"], spec["height"]
        raw = decode_frames(ffmpeg, es, work, spec["name"])
        stride = width * height + 2 * ((width + 1) // 2) * ((height + 1) // 2)
        if len(raw) % stride:
            raise SystemExit("%s: the reference decoder wrote %u byte(s), not a whole number of frames"
                             % (spec["name"], len(raw)))
        shown = len(raw) // stride
        if shown != frames:
            raise SystemExit("%s: the reference decoder output %u frame(s), the model has %u"
                             % (spec["name"], shown, frames))
        types = probe_types(ffprobe, es, work, spec["name"])
        want = [row["first_type"] for row in order]
        if types != want:
            raise SystemExit("%s: the reference decoder reports %s, the model says %s"
                             % (spec["name"], "".join(types), "".join(want)))

        crc = [0] * frames
        sums = [None] * frames
        for rank, row in enumerate(order):
            frame = raw[rank * stride:(rank + 1) * stride]
            crc[row["out"]] = view_crc(frame, width, height)
            sums[row["out"]] = block_sums(frame, width, height)
        if any(entry is None for entry in sums):
            raise SystemExit("%s: an output frame has no expectation" % spec["name"])

        segments.append({
            "spec": spec, "es": es, "seq": seq, "pics": pics, "table": table,
            "frames": frames, "crc": crc, "sums": sum(sums, []),
            "blocks": block_count(width, height),
        })
    return segments


def field_cases(segments):
    by_name = dict((seg["spec"]["name"], seg) for seg in segments)
    rows = []
    for name, index in FIELD_CASES:
        seg = by_name[name]
        if index >= len(seg["table"]):
            raise SystemExit("%s has no picture %u" % (name, index))
        rows.append(field_case(seg["table"][index]))
    if len(rows) != 12:
        raise SystemExit("%u field case(s), twelve expected" % len(rows))
    if set(row["matrix"] for row in rows) != {0, 1, 2}:
        raise SystemExit("the field cases do not cover the three quantisation matrix classes")
    return rows


def matrix_tables(segments):
    """量化矩阵的参照表：缺省帧内（Z 字形次序）与码流里载入的那一对。"""
    intra_default = zigzag_matrix(DEFAULT_INTRA)
    alt_intra = None
    alt_inter = None
    for seg in segments:
        for row in seg["table"]:
            q = row["pic"]["q"]
            if q[0] != intra_default:
                alt_intra = q[0]
            if q[1] != [16] * 64:
                alt_inter = q[1]
    if alt_intra is None or alt_inter is None:
        raise SystemExit("no segment loads a custom quantisation matrix")
    return intra_default, alt_intra, alt_inter


PSNR_BLOCK = r"""/* 硬件解与软件参照逐帧 PSNR 的判定：亮度与色度分算，都不低于下限；完全相同时按上限写。
   下限取 40 dB：MPEG-2 的反变换不是逐位规定的，硬件与软件只在个别像素的最低位差开。 */
#define VPD_MPEG2_PSNR_MIN 40.0
#define VPD_MPEG2_PSNR_MAX 99.99

/* 两个等长平面的 PSNR（dB）。完全相同回上限；差值平方和与样本数都按字节算（NV12 色度平面
   交错，Cb 与 Cr 的样本同权）。 */
static double
Mpeg2Psnr (const uint8_t *A, const uint8_t *B, size_t N)
{
  size_t i;
  double sse = 0.0;

  for (i = 0; i < N; i++) {
    double d = (double)A[i] - (double)B[i];

    sse += d * d;
  }
  if (sse <= 0.0) {
    return VPD_MPEG2_PSNR_MAX;
  }
  return 10.0 * log10 (65025.0 / (sse / (double)N));
}"""


# ---- 生成两个头文件 ---------------------------------------------------------------------------------------------

def es_table(name, data, per_line=16):
    out = ["static const uint8_t %s[%u] = {\n" % (name, len(data))]
    for at in range(0, len(data), per_line):
        out.append("  " + " ".join("0x%02X," % byte for byte in data[at:at + per_line]) + "\n")
    out.append("};\n")
    return "".join(out)


def u16_table(name, values, per_line=16):
    out = ["static const uint16_t %s[%u] = {\n" % (name, len(values))]
    for at in range(0, len(values), per_line):
        out.append("  " + ", ".join("%u" % value for value in values[at:at + per_line]) + ",\n")
    out.append("};\n")
    return "".join(out)


def u32_table(name, values, per_line=6):
    out = ["static const uint32_t %s[%u] = {\n" % (name, len(values))]
    for at in range(0, len(values), per_line):
        out.append("  " + " ".join("0x%08Xu," % value for value in values[at:at + per_line]) + "\n")
    out.append("};\n")
    return "".join(out)


def pic_table(name, table):
    out = ["static const VLM2_VEC_PIC %s[%u] = {\n" % (name, len(table))]
    for row in table:
        out.append("  { '%s', %u, %u, %u, 0x%04Xu, 0x%04Xu, 0x%04Xu, %u, %u, %u },\n"
                   % (row["type"], row["struct"], row["second"], row["skip"], row["surface"],
                      row["fwd"], row["bwd"], row["slices"], row["first"], row["bytes"]))
    out.append("};\n")
    return "".join(out)


def render_es(segments):
    """vdecprobe_mpeg2es.h：k_mpeg2Es 与样本表，加本项目自己的 PSNR 纯函数。"""
    first = segments[0]
    es = first["es"]
    width = first["spec"]["width"]
    height = first["spec"]["height"]
    # 样本 i 从第 i 幅图像的起始码起（不是第一片的起始码）：第 0 个样本含序列头，所以从 0 起。
    offs = [0]
    for row in first["table"][1:]:
        offs.append(row["pic"]["at"])
    offs.append(len(es))
    # 单测按起始码前缀逐字节数图像起始码（00 00 01 00，命中后跳 3 字节），片数据里出现同样的字节
    # 会让它多数一幅，所以这里先按同一规则核一遍。
    counted = 0
    at = 0
    while at + 4 <= len(es):
        if es[at] == 0 and es[at + 1] == 0 and es[at + 2] == 1 and es[at + 3] == 0:
            counted += 1
            at += 3
        else:
            at += 1
    if counted != len(first["table"]):
        raise SystemExit("the byte scan finds %u picture start code(s), the walk has %u"
                         % (counted, len(first["table"])))
    out = []
    out.append("""/*
 * vdecprobe_mpeg2es.h：-d3d11mf 与 -d3d9mf 的 MPEG-2 项（系统 MPEG-2 解码器）内置码流，
 * 以及两路输出逐帧比较用的 PSNR（纯函数，vdecprobe_test_legacy.c 直接包含本头单测它）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 码流是自制的，没有第三方的字节：图样由同目录的 vdecprobe_mpeg2_gen.py 按固定算式逐样本算出
 * （亮度渐变 + 8x8 块台阶 + 定种线性同余的噪点 + 一条移动的竖条，色度两组渐变），写成 rawvideo
 * 交本机 ffmpeg 的 mpeg2video 编码器编出 10 幅帧图（I、P、B 混排，第一个 GOP 封闭）。宽高都不是
 * 宏块的整数倍（712x232），边上那一列、一行宏块只覆盖可见区，输出按序列头裁到 712x232。
 *
 * 本文件由脚本生成，不手改：
 *
 *   python -I vdecprobe_mpeg2_gen.py [-o 输出] [--check]
 *
 * 与这段码流配套的逐图像、逐帧期望值在 vdecprobe_mpeg2_vectors.h 里（同一个脚本一起写出）。
 * 下面的 PSNR 等纯函数是本项目写的，与码流无关。
 */
#ifndef VDECPROBE_MPEG2ES_H
#define VDECPROBE_MPEG2ES_H

#include <stdint.h>
#include <stddef.h>
#include <math.h>

""")
    out.append("/* 图像（样本）个数：喂入与取出的帧数都按它判。宽高取序列头（喂入与输出类型用的标称值，\n"
               "   解码器经 MF_MT_FRAME_SIZE 给的真实输出大小以它为准）。 */\n")
    out.append("#define VPD_MPEG2_PICTURES %d\n" % len(first["table"]))
    out.append("#define VPD_MPEG2_WIDTH %uu\n" % width)
    out.append("#define VPD_MPEG2_HEIGHT %uu\n\n" % height)
    out.append("/* 码流。k_mpeg2EsPic[i] 是第 i 个样本的起点、k_mpeg2EsPic[VPD_MPEG2_PICTURES] 是总字节数：\n"
               "   样本 i = [k_mpeg2EsPic[i], k_mpeg2EsPic[i+1])，第 0 个样本含序列头。 */\n")
    out.append(es_table("k_mpeg2Es", es))
    out.append("\nstatic const uint32_t k_mpeg2EsPic[VPD_MPEG2_PICTURES + 1] = {\n  ")
    out.append(", ".join("%uu" % value for value in offs))
    out.append("\n};\n\n")
    out.append(PSNR_BLOCK)
    out.append("\n\n#endif /* VDECPROBE_MPEG2ES_H */\n")
    return "".join(out)


def render_vectors(segments):
    """vdecprobe_mpeg2_vectors.h：五段码流、逐图像表、逐帧像素读数与量化矩阵参照表。"""
    fields = field_cases(segments)
    q_intra, q_alt_intra, q_alt_inter = matrix_tables(segments)
    out = []
    out.append("""/*
 * vdecprobe_mpeg2_vectors.h：-mpeg2、-mpeg1、-d3d11legacy 与 -d3d9mpeg2 的 MPEG-1/2 内置码流与期望值。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 码流是自制的，没有第三方的字节。本文件由脚本生成，不手改：
 *
 *   python -I vdecprobe_mpeg2_gen.py [-o 本文件] [--check]
 *
 * 五段各覆盖一类性质（段名与表名是探针的 C 代码按名字用的标识，换码流不改名）：
 *   mpeg2-matrixbench  712x232，10 幅帧图（I、P、B），第一个 GOP 封闭，宽高不是宏块的整数倍。
 *                      码流就是 vdecprobe_mpeg2es.h 的 k_mpeg2Es，本文件只带期望值。
 *   mpeg2-sony-ct3     320x256 隔行序列，10 幅 7 帧：顶场先的 I/P 场对、一幅帧内帧图、底场先的
 *                      B 场对、底场先的 I/P 场对，再加两幅 P 帧图与两幅 B 帧图。
 *   mpeg2-field        352x256 隔行序列，8 幅 4 帧，全是场对（第一场 I 顶场，其后都是 P 图）。
 *   mpeg1-zelda        192x128，MPEG-1，10 幅 10 帧（I、P、B），第一个 GOP 封闭。
 *   mpeg1-japad        320x192，MPEG-1，12 幅 10 帧：从第二个 GOP 的 I 图起，那两幅紧跟 I 的 B
 *                      没有前向参考，照参照解码器跳过不解。
 *
 * 码流怎么来的：mpeg2-matrixbench 与两段 MPEG-1 由图样脚本算出 rawvideo、交本机 ffmpeg 的
 * mpeg2video / mpeg1video 编码器编出（MPEG-1 的第二段从第二个序列头起截取）；两段场图的码流由
 * 脚本按 ISO/IEC 13818-2 的语法逐位写出（本机 ffmpeg 的编码器不出场图），其中 I 图的片数据是
 * 把半高（帧图整幅）的图样交编码器编成一幅帧内图后原样接上的，P/B 图的宏块由脚本写。P 场图里同帧
 * 的第二场不写跳过的宏块、field_select 按第一场的实际极性写（第 6.3.17.2 节表 6-18，0 = 顶场、
 * 1 = 底场）：跳过的宏块按"与当前场同奇偶的参考场"预测（第 7.6.6.1 节），而同帧第二场的那一场还
 * 没解出来，预测会落到第 7.6.3.8 节禁止的位置。
 *
 * 期望值怎么来的：结构性的一律由脚本自带的解析器逐位读出（序列头与序列扩展、量化矩阵扩展、图像头、
 * 图像编码扩展、片头与遍历模型），与探针里的 C 解析是两份实现；像素一类取参照解码器的读数，每段
 * 码流交本机 ffmpeg 的 mpeg2video / mpeg1video 解码器解出显示帧后按下面的口径算。
 *
 * 每帧两样（按"这幅图像自己完成的那一帧"排：输出帧号是解码完成次序，像素取该图像在显示次序里的
 * 位置，两者不是一个次序，帧图与场对的第二场各完成一帧）：
 *   Crc   可见区的 NV12 的 CRC32（多项式 0xEDB88320，初值 0xFFFFFFFF，末了取反）：先 Height 行
 *         亮度、每行 Width 字节，再 Height/2 行色度、每行 Width 字节（Cb、Cr 交错）。
 *   Sums  可见区的块样本和：先亮度按 16x16 块，再 Cb、Cr 各按 8x8 块（色度平面 Width/2 x Height/2），
 *         每个平面按块行、块列的次序；边上不满的块只加可见的样本。每帧 VlmBlockCount(Width, Height) 个。
 * Pics 是主机侧遍历的逐图像结果（解码次序）：图像类型、picture_structure、是否第二场、是否跳过、
 * 当前、前向与后向的表面号（0xFFFF = 不用）、片数、第一片在码流里的偏移与这幅图像的片数据字节数。
 * PicOut 是这幅图像完成的输出帧号（0xFFFF = 不完成一帧：第一场或跳过）。单测按它们逐项核对
 * vdecprobe_mpeg2.h 的遍历。
 */
""")
    out.append("#ifndef VDECPROBE_MPEG2_VECTORS_H\n#define VDECPROBE_MPEG2_VECTORS_H\n\n")
    out.append("#include <stdint.h>\n\n")
    out.append("#include \"vdecprobe_mpeg2es.h\"   /* mpeg2-matrixbench 一段的码流 k_mpeg2Es */\n\n")
    out.append("""/* 一幅图像的主机侧遍历结果（脚本独立算出，单测对照）。 */
typedef struct {
  char     Type;          /* 'I'、'P'、'B' */
  uint8_t  Structure;     /* picture_structure：1 顶场、2 底场、3 帧图 */
  uint8_t  SecondField;   /* 1 = 场对的第二场 */
  uint8_t  Skip;          /* 1 = 不封闭 GOP 开头没有前向参考的 B，不解 */
  uint16_t Surface;       /* 当前表面号；跳过时 0xFFFF */
  uint16_t Fwd;           /* 前向参考表面号；0xFFFF = 不用 */
  uint16_t Bwd;           /* 后向参考表面号；0xFFFF = 不用 */
  uint16_t Slices;        /* 片数 */
  uint32_t First;         /* 第一片的起始码在码流里的偏移 */
  uint32_t Bytes;         /* 第一片起到最后一片末尾的字节数 */
} VLM2_VEC_PIC;

/* 一段向量。 */
typedef struct {
  const char          *Name;
  uint32_t             Mpeg1;      /* 1 = MPEG-1（没有序列扩展），0 = MPEG-2 */
  uint32_t             Width;      /* 序列头的可见宽高 */
  uint32_t             Height;
  const uint8_t       *Es;
  uint32_t             EsBytes;
  uint32_t             Pictures;   /* 图像数（场图各算一幅） */
  uint32_t             Frames;     /* 解码完成的输出帧数 */
  const VLM2_VEC_PIC  *Pics;       /* Pictures 项 */
  const uint16_t      *PicOut;     /* Pictures 项 */
  const uint32_t      *Crc;        /* Frames 项 */
  const uint16_t      *Sums;       /* Frames x VlmBlockCount(Width, Height) 项 */
} VLM2_VEC_SEGMENT;

/* 一幅图像的字段期望（脚本的独立解析按语法直接读图像头、图像编码扩展与第一片片头得出）。段名、图像号
   （解码次序）、f_code、PCE、宽高（宏块数减 1）、picture_structure、第二场、帧内、后向预测、第一片的
   垂直位置、量化码、wMBbitOffset，以及量化矩阵的类别：0 = 缺省帧内与全 16 的帧间，1 = 码流载入的一组，
   2 = mpeg2-sony-ct3 载入的帧间。 */
typedef struct {
  const char *Seg;
  uint32_t    Index;
  uint32_t    Fcodes;
  uint32_t    Pce;
  uint32_t    WidthM1;
  uint32_t    HeightM1;
  uint32_t    Structure;
  uint32_t    Second;
  uint32_t    Intra;
  uint32_t    Backward;
  uint32_t    Row;
  uint32_t    Quant;
  uint32_t    MbBit;
  uint32_t    Matrix;
} VLM2_VEC_FIELD;

""")
    out.append("#define VLM2_FIELD_COUNT %uu\n\n" % len(fields))
    out.append("static const VLM2_VEC_FIELD k_vlm2FieldCases[VLM2_FIELD_COUNT] = {\n")
    for row in fields:
        out.append('  { "%s", %u, 0x%04Xu, 0x%04Xu, %u, %u, %u, %u, %u, %u, %u, %u, %u, %u },\n'
                   % (row["seg"], row["index"], row["fcodes"], row["pce"], row["widthm1"],
                      row["heightm1"], row["structure"], row["second"], row["intra"],
                      row["backward"], row["row"], row["quant"], row["mbbit"], row["matrix"]))
    out.append("};\n\n")
    out.append("/* 量化矩阵按 Z 字形次序（DXVA 的次序）的前 8 项与末项（下标 63）：缺省帧内（按第 6.3.11 节的\n"
               "   光栅表与图 7-2 的 Z 字形次序算出）、全 16 的缺省帧间，以及两段场图的码流里载入的那一对\n"
               "   （脚本从量化矩阵扩展原样读出）。 */\n")
    out.append("static const uint16_t k_vlm2QmIntraZzDefault[9] = { %s };\n"
               % ", ".join("%uu" % q_intra[i] for i in (0, 1, 2, 3, 4, 5, 6, 7, 63)))
    out.append("static const uint16_t k_vlm2QmFlat16[9] = { %s };\n"
               % ", ".join("%uu" % value for value in [16] * 9))
    out.append("static const uint16_t k_vlm2QmAltIntra[9] = { %s };\n"
               % ", ".join("%uu" % q_alt_intra[i] for i in (0, 1, 2, 3, 4, 5, 6, 7, 63)))
    out.append("static const uint16_t k_vlm2QmAltInter[9] = { %s };\n\n"
               % ", ".join("%uu" % q_alt_inter[i] for i in (0, 1, 2, 3, 4, 5, 6, 7, 63)))
    for seg in segments:
        spec = seg["spec"]
        prefix = "k_vlm2" + spec["prefix"]
        base = "%s (%s：%ux%u，%u 幅图像，%u 帧，%u 字节)" % (
            spec["name"], "MPEG-1" if spec["mpeg1"] else "MPEG-2", spec["width"], spec["height"],
            len(seg["table"]), seg["frames"], len(seg["es"]))
        if spec["prefix"] != "Matrixbench":
            out.append("/* %s：码流。 */\n\n" % base)
            out.append(es_table(prefix + "Es", seg["es"]))
            out.append("\n")
        else:
            out.append("/* %s：码流见 vdecprobe_mpeg2es.h 的 k_mpeg2Es（同一份字节）。 */\n\n" % base)
        out.append(u32_table(prefix + "Crc", seg["crc"]))
        out.append("\nstatic const uint16_t %sPicOut[%u] = {\n  %s,\n};\n\n"
                   % (prefix, len(seg["table"]),
                      ", ".join("%u" % row["out"] for row in seg["table"])))
        out.append(u16_table(prefix + "Sums", seg["sums"]))
        out.append("\n")
        out.append(pic_table(prefix + "Pics", seg["table"]))
        out.append("\n")
    out.append("static const VLM2_VEC_SEGMENT k_vlm2_segments[] = {\n")
    for seg in segments:
        spec = seg["spec"]
        prefix = "k_vlm2" + spec["prefix"]
        es_name = "k_mpeg2Es" if spec["prefix"] == "Matrixbench" else prefix + "Es"
        out.append('  { "%s", %uu, %uu, %uu, %s, (uint32_t)sizeof (%s), %uu, %uu, %sPics, %sPicOut, '
                   '%sCrc, %sSums },\n'
                   % (spec["name"], spec["mpeg1"], spec["width"], spec["height"], es_name, es_name,
                      len(seg["table"]), seg["frames"], prefix, prefix, prefix, prefix))
    out.append("};\n\n")
    out.append("#define VLM2_SEGMENT_COUNT ((uint32_t)(sizeof (k_vlm2_segments) / "
               "sizeof (k_vlm2_segments[0])))\n\n")
    out.append("#endif /* VDECPROBE_MPEG2_VECTORS_H */\n")
    return "".join(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_mpeg2es.h and "
                                                 "vdecprobe_mpeg2_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_mpeg2_vectors.h"))
    parser.add_argument("--check", action="store_true", help="compare with the existing files")
    parser.add_argument("--ffmpeg", default=None)
    parser.add_argument("--keep", default=None, help="keep the intermediate streams in this directory")
    args = parser.parse_args()

    ffmpeg = args.ffmpeg or (FFMPEG_DEFAULT if os.path.exists(FFMPEG_DEFAULT) else "ffmpeg")
    ffprobe = os.path.join(os.path.dirname(ffmpeg),
                           "ffprobe.exe" if ffmpeg.endswith(".exe") else "ffprobe")
    if os.path.dirname(ffmpeg) and not os.path.exists(ffprobe):
        ffprobe = "ffprobe"
    es_out = os.path.join(os.path.dirname(os.path.abspath(args.out)), "vdecprobe_mpeg2es.h")

    work = args.keep or tempfile.mkdtemp(prefix="vdecprobe-mpeg2-")
    if not os.path.isdir(work):
        os.makedirs(work)
    segments = build(ffmpeg, ffprobe, work)
    texts = [(es_out, render_es(segments)), (args.out, render_vectors(segments))]

    pictures = sum(len(seg["table"]) for seg in segments)
    frames = sum(seg["frames"] for seg in segments)
    payload = sum(len(seg["es"]) for seg in segments)
    summary = ("segments %u, pictures %u, frames %u, stream bytes %u, sums %u"
               % (len(segments), pictures, frames, payload,
                  sum(len(seg["sums"]) for seg in segments)))
    if args.check:
        for path, text in texts:
            old = b""
            try:
                with open(path, "rb") as fh:
                    old = fh.read()
            except OSError:
                old = b""
            if old != text.encode("utf-8").replace(b"\n", b"\r\n"):
                print("SELFCHECK FAIL (%s differs from the generated content)" % os.path.basename(path))
                return 1
        print("SELFCHECK OK (both files are up to date, %s)" % summary)
        return 0
    for path, text in texts:
        with open(path, "wb") as fh:
            fh.write(text.encode("utf-8").replace(b"\n", b"\r\n"))
    print("SELFCHECK OK (wrote %s and %s, %s)"
          % (os.path.basename(es_out), os.path.basename(args.out), summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
