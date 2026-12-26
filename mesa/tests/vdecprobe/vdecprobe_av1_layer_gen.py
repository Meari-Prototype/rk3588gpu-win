# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_av1_layer_vectors.h：自制多层 AV1 码流的 OBU 序列与帧头读数。

码流是自制的：本脚本自带 AV1 位写入器，按规范 5.5 与 5.9 逐字段写出时间分隔符、序列头与
帧头，每个 OBU 都带扩展头的 temporal_id 与 spatial_id。序列头写两层空域、两到三个操作点，每个
操作点的 decoder_model_present_for_this_op 都是 1：一个 idc 为 0（含所有层），其余各只含一层
（0x102 是 temporal_id 1 与 spatial_id 0，0x204 是 temporal_id 2 与 spatial_id 1）。于是规范
5.9.2 里某个操作点的 buffer_removal_time 是否出现在帧头里，取决于本帧头所在 OBU 的 temporal_id
与 spatial_id：目标帧头命中 idc 为 0 的那个与它自己那一个，按基础层号（都取 0，旧版探针的读法）
解析只命中 idc 为 0 的那个，少读一个 buffer_removal_time，后面的字段整体前移。八段各对应旧版
探针报错的一类帧头，见每段前的注释。

期望值（宽、高、tile 列数与行数、非压缩头的位数）由本脚本自带的位级解析器按规范逐字段读回
得出：另一份实现、不调用任何解码库、也不抄现有文件的表。同一份字节按 OBU 层号与按基础层号
各解析一次，两者必须不同，且不同之处就是该段声明的那一处。载荷：帧头 OBU 截到非压缩头的末
字节；整帧 OBU 在非压缩头按字节对齐之后另带一小段定种填出的 tile 数据，好让按基础层号解析的
读法也能读完整个头。tile 组本身不完整，单测只解析帧头与 tile 信息，不读 tile 数据。

本组没有像素读数，不调参照解码器：--ffmpeg 只为与同目录其它生成脚本的接口一致。

自检（不过就报错退出、不生成）：OBU 头与 leb128 长度拼回去再拆开的类型、层号与载荷一致；
序列头按规范读回的字段与写入的一致；每个重放帧头按自己的层号解析得通；目标帧头按层号解析得
通，宽高与 tile 布置和写入的一致；按基础层号解析的结果与按层号解析的不同，且不同之处是各段
声明的那一处（见 CASES 的 diff）；帧头 OBU 的载荷正好放得下非压缩头，整帧 OBU 的 tile 数据从
按字节对齐之后开始。末行 `SELFCHECK OK`。

用法：

  python -I vdecprobe_av1_layer_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`--check` 只比较生成的内容与现有文件，相同返回 0，不同返回 1（不写文件）。`--keep` 把每段
拼成完整 OBU 的码流（含 OBU 头、扩展头与 leb128 长度）写到该目录，便于复核。
"""

import argparse
import os
import sys

# ---- 规范里的常量（第 3 节符号表、5.5、5.9） ----------------------------------------------------

SELECT_SCREEN_TOOLS = 2
SELECT_INTEGER_MV = 2
PRIMARY_REF_NONE = 7
NUM_REF_FRAMES = 8
REFS_PER_FRAME = 7
LAST_FRAME = 1
MAX_TILE_COLS = 64
MAX_TILE_ROWS = 64
MAX_TILES = 128
MAX_TILE_WIDTH = 4096
MAX_TILE_AREA = (4096 * 2304)
WARPEDMODEL_PREC_BITS = 16
GM_ABS_ALPHA_BITS = 12
GM_ALPHA_PREC_BITS = 15
GM_ABS_TRANS_BITS = 12
GM_TRANS_PREC_BITS = 6
GM_ABS_TRANS_ONLY_BITS = 9
GM_TRANS_ONLY_PREC_BITS = 3
MAX_GRAIN_Y_POINTS = 14
MAX_GRAIN_CB_POINTS = 10
MAX_GRAIN_CR_POINTS = 10

KEY_FRAME = 0
INTER_FRAME = 1
INTRA_ONLY_FRAME = 2
SWITCH_FRAME = 3

GM_IDENTITY = 0
GM_TRANSLATION = 1
GM_ROTZOOM = 2
GM_AFFINE = 3

# 分段特征的下标（规范 6.8.16 的 SEG_LVL_*），与下面三张表的下标一一对应。
SEG_LVL_ALT_Q = 0
SEG_LVL_ALT_LF_Y_V = 1
SEG_LVL_REF_FRAME = 5
SEG_LVL_GLOBALMV = 7
SEG_LVL_MAX = 8
SEG_BITS = [8, 6, 6, 6, 6, 3, 0, 0]
SEG_SIGNED = [1, 1, 1, 1, 1, 0, 0, 0]
SEG_MAX = [255, 63, 63, 63, 63, 7, 0, 0]

OBU_SEQUENCE_HEADER = 1
OBU_TEMPORAL_DELIMITER = 2
OBU_FRAME_HEADER = 3
OBU_FRAME = 6


class A1Err(Exception):
    """解析失败：字节不合规范，或载荷不够读。"""


def clip3(low, high, value):
    return low if value < low else (high if value > high else value)


def tile_log2(blk_size, target):
    """规范 5.9.15 的 tile_log2：使 blkSize << k 不小于 target 的最小 k。"""
    k = 0
    while (blk_size << k) < target:
        k += 1
    return k


# ---- 位写入器 ----------------------------------------------------------------------------------

class BitWriter(object):
    def __init__(self):
        self.bits = []

    def w(self, count, value):
        if count == 0:
            return
        if (value < 0) or (value >= (1 << count)):
            raise SystemExit("BitWriter：%d 位放不下 %d" % (count, value))
        for shift in range(count - 1, -1, -1):
            self.bits.append((value >> shift) & 1)

    def wbytes(self, data):
        for byte in data:
            self.w(8, byte)

    def uvlc(self, value):
        """规范 4.10.3：value 加 1 的二进制，前面补「位数减 1」个 0。"""
        code = value + 1
        width = code.bit_length()
        self.w(width - 1, 0)
        self.w(width, code)

    def su(self, count, value):
        """规范 4.10.6：最高位当符号位写 count 位。"""
        self.w(count, value & ((1 << count) - 1))

    def ns(self, count, value):
        """规范 4.10.7 的反向：count 个取值里的第 value 个。"""
        width = count.bit_length()
        split = (1 << width) - count
        if value < split:
            self.w(width - 1, value)
        else:
            total = value + split
            self.w(width - 1, total >> 1)
            self.w(1, total & 1)

    def byte_align(self):
        while len(self.bits) % 8:
            self.bits.append(0)

    def trailing_bits(self):
        self.bits.append(1)
        self.byte_align()

    def tobytes(self):
        # 最后不足 8 位的一组靠左放：补的 0 在字节的低位，与按字节对齐的口径相同。
        out = bytearray()
        for at in range(0, len(self.bits), 8):
            group = self.bits[at:at + 8]
            value = 0
            for bit in group:
                value = (value << 1) | bit
            out.append((value << (8 - len(group))) & 0xFF)
        return bytes(out)

    def bitcount(self):
        return len(self.bits)


# ---- 位读取器（期望值只从这里来） --------------------------------------------------------------

class BitReader(object):
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def r(self, count, field):
        if count == 0:
            return 0
        if (self.pos + count) > (len(self.data) * 8):
            raise A1Err("读 %s 的 %d 位时越过载荷末尾（位 %d，载荷 %d 字节）"
                        % (field, count, self.pos, len(self.data)))
        value = 0
        for _ in range(count):
            value = (value << 1) | ((self.data[self.pos >> 3] >> (7 - (self.pos & 7))) & 1)
            self.pos += 1
        return value

    def uvlc(self, field):
        zeros = 0
        while not self.r(1, field):
            zeros += 1
            if zeros > 32:
                raise A1Err("%s 的前导 0 超过 32 个" % field)
        return ((1 << zeros) - 1) + self.r(zeros, field)

    def su(self, count, field):
        value = self.r(count, field)
        if count and (value & (1 << (count - 1))):
            return value - (1 << count)
        return value

    def ns(self, count, field):
        if count == 0:
            raise A1Err("%s：ns(0) 没有合法取值" % field)
        width = count.bit_length()
        split = (1 << width) - count
        value = self.r(width - 1, field)
        if value < split:
            return value
        return (value << 1) - split + self.r(1, field)


# ---- OBU 的头、扩展头与长度（规范 5.3.1～5.3.4） -----------------------------------------------

def obu_bytes(obu_type, temporal_id, spatial_id, payload):
    """拼一个完整的 OBU：头字节、扩展头（层号不为 0 时）、leb128 长度、载荷。

    写入向量的只有载荷与层号：AV1_RAW_OBU 的 TemporalId/SpatialId 就是扩展头里的那两个值，
    单测按它们重建 OBU。这里拼整份供 --keep 与自检用。
    """
    has_ext = (temporal_id != 0) or (spatial_id != 0)
    header = bytearray()
    header.append((obu_type << 3) | (0x04 if has_ext else 0) | 0x02)   # 禁止位 0、带长度字段
    if has_ext:
        header.append((temporal_id << 5) | (spatial_id << 3))
    size = len(payload)
    while True:
        group = size & 0x7F
        size >>= 7
        header.append(group | (0x80 if size else 0))
        if not size:
            break
    return bytes(header) + payload


def parse_obu_stream(data):
    """按规范 5.3.1 拆完整 OBU 流，返回 (类型, temporal_id, spatial_id, 载荷) 的列表。"""
    out = []
    pos = 0
    while pos < len(data):
        first = data[pos]
        if first & 0x80:
            raise A1Err("OBU 头的禁止位不是 0")
        obu_type = (first >> 3) & 0x0F
        has_ext = (first >> 2) & 1
        has_size = (first >> 1) & 1
        pos += 1
        temporal_id = 0
        spatial_id = 0
        if has_ext:
            if (pos + 1) > len(data):
                raise A1Err("OBU 扩展头越过缓冲末尾")
            temporal_id = (data[pos] >> 5) & 0x07
            spatial_id = (data[pos] >> 3) & 0x03
            pos += 1
        if not has_size:
            raise A1Err("OBU 没有长度字段")
        size = 0
        shift = 0
        while True:
            if pos >= len(data):
                raise A1Err("leb128 长度越过缓冲末尾")
            group = data[pos]
            pos += 1
            size |= (group & 0x7F) << shift
            shift += 7
            if not (group & 0x80):
                break
            if shift > 56:
                raise A1Err("leb128 长度超过 8 字节")
        if (pos + size) > len(data):
            raise A1Err("OBU 载荷越过缓冲末尾")
        out.append((obu_type, temporal_id, spatial_id, data[pos:pos + size]))
        pos += size
    return out


# ---- 序列头（规范 5.5） ------------------------------------------------------------------------

SEQ_BASE = dict(
    num_units_in_display_tick=1,
    time_scale=30,
    buffer_delay_length_minus_1=7,     # decoder_buffer_delay 取 8 位
    num_units_in_decoding_tick=1,
    brt_length_minus_1=5,              # buffer_removal_time 取 6 位
    fpt_length_minus_1=7,
    width_bits=9,
    height_bits=8,
    max_width=256,
    max_height=160,
    use_128x128=0,
    enable_filter_intra=1,
    enable_intra_edge_filter=1,
    enable_interintra_compound=1,
    enable_masked_compound=1,
    enable_warped_motion=0,            # 关掉，帧头里就没有 allow_warped_motion 这一位
    enable_dual_filter=1,
    enable_order_hint=1,
    enable_jnt_comp=0,
    enable_ref_frame_mvs=0,
    order_hint_bits=3,
    enable_superres=0,                 # 关掉，帧头里就没有 use_superres 与 coded_denom
    enable_cdef=1,
    enable_restoration=1,
    film_grain_present=1,
)

# 三个操作点（两层空域、三层时间）：0 含所有层、0x102 只含 temporal_id 1 与 spatial_id 0、
# 0x204 只含 temporal_id 2 与 spatial_id 1。目标帧头的层号取 (2, 1)（空域增强层）时命中 0 与
# 0x204 两个操作点；按基础层号（0, 0，旧版探针的读法）解析只命中 0，于是少读一个 6 位的
# buffer_removal_time，后面的字段整体前移。
OPS_SPATIAL = [
    dict(idc=0x000, level=0, decoder_buffer_delay=0x11, encoder_buffer_delay=0x22, low_delay=0),
    dict(idc=0x102, level=0, decoder_buffer_delay=0x33, encoder_buffer_delay=0x44, low_delay=0),
    dict(idc=0x204, level=0, decoder_buffer_delay=0x55, encoder_buffer_delay=0x66, low_delay=0),
]

# 两个操作点：0 含所有层、0x102 只含 temporal_id 1 与 spatial_id 0。目标帧头的层号取 (1, 0) 时
# 命中两个操作点，基础层号（0, 0）只命中第一个，同样少读一个 buffer_removal_time。
OPS_TEMPORAL = [
    dict(idc=0x000, level=0, decoder_buffer_delay=0x11, encoder_buffer_delay=0x22, low_delay=0),
    dict(idc=0x102, level=0, decoder_buffer_delay=0x33, encoder_buffer_delay=0x44, low_delay=0),
]


def seq_params(**overrides):
    seq = dict(SEQ_BASE)
    seq["ops"] = [dict(op) for op in OPS_SPATIAL]
    seq.update(overrides)
    return seq


def op_includes(op, temporal_id, spatial_id):
    """规范 5.9.2：某个操作点的 buffer_removal_time 是否出现。idc 为 0 的操作点含所有层。"""
    if op["idc"] == 0:
        return True
    return bool(((op["idc"] >> temporal_id) & 1) and ((op["idc"] >> (spatial_id + 8)) & 1))


def write_seq_header(seq):
    w = BitWriter()
    w.w(3, 0)                          # seq_profile：0（8 位 4:2:0）
    w.w(1, 0)                          # still_picture
    w.w(1, 0)                          # reduced_still_picture_header
    w.w(1, 1)                          # timing_info_present_flag
    w.w(32, seq["num_units_in_display_tick"])
    w.w(32, seq["time_scale"])
    w.w(1, 1)                          # equal_picture_interval：帧头里不读 frame_presentation_time
    w.uvlc(0)                          # num_ticks_per_picture_minus_1
    w.w(1, 1)                          # decoder_model_info_present_flag
    w.w(5, seq["buffer_delay_length_minus_1"])
    w.w(32, seq["num_units_in_decoding_tick"])
    w.w(5, seq["brt_length_minus_1"])
    w.w(5, seq["fpt_length_minus_1"])
    w.w(1, 0)                          # initial_display_delay_present_flag
    w.w(5, len(seq["ops"]) - 1)        # operating_points_cnt_minus_1
    for op in seq["ops"]:
        w.w(12, op["idc"])
        w.w(5, op["level"])            # 不大于 7，所以不写 seq_tier
        w.w(1, 1)                      # decoder_model_present_for_this_op
        w.w(seq["buffer_delay_length_minus_1"] + 1, op["decoder_buffer_delay"])
        w.w(seq["buffer_delay_length_minus_1"] + 1, op["encoder_buffer_delay"])
        w.w(1, op["low_delay"])
    w.w(4, seq["width_bits"] - 1)
    w.w(4, seq["height_bits"] - 1)
    w.w(seq["width_bits"], seq["max_width"] - 1)
    w.w(seq["height_bits"], seq["max_height"] - 1)
    w.w(1, 0)                          # frame_id_numbers_present_flag
    w.w(1, seq["use_128x128"])
    w.w(1, seq["enable_filter_intra"])
    w.w(1, seq["enable_intra_edge_filter"])
    w.w(1, seq["enable_interintra_compound"])
    w.w(1, seq["enable_masked_compound"])
    w.w(1, seq["enable_warped_motion"])
    w.w(1, seq["enable_dual_filter"])
    w.w(1, seq["enable_order_hint"])
    if seq["enable_order_hint"]:
        w.w(1, seq["enable_jnt_comp"])
        w.w(1, seq["enable_ref_frame_mvs"])
    w.w(1, 0)                          # seq_choose_screen_content_tools
    w.w(1, 0)                          # seq_force_screen_content_tools：强制 0，帧头里不读这一位
    w.w(3, seq["order_hint_bits"] - 1)
    w.w(1, seq["enable_superres"])
    w.w(1, seq["enable_cdef"])
    w.w(1, seq["enable_restoration"])
    w.w(1, 0)                          # high_bitdepth：8 位
    w.w(1, 0)                          # mono_chrome
    w.w(1, 0)                          # color_description_present_flag
    w.w(1, 0)                          # color_range
    w.w(2, 0)                          # chroma_sample_position
    w.w(1, 0)                          # separate_uv_delta_q
    w.w(1, 1 if seq["film_grain_present"] else 0)
    w.trailing_bits()
    return w.tobytes()


def parse_seq_header(payload):
    """按规范 5.5 读序列头，只留下解析帧头要用到的字段。"""
    r = BitReader(payload)
    seq = {"reduced": 0, "decoder_model_info_present": 0, "equal_picture_interval": 0,
           "fpt_length": 0, "brt_length": 0, "ops": [], "enable_jnt_comp": 0,
           "enable_ref_frame_mvs": 0, "order_hint_bits": 0, "frame_id_numbers_present": 0}
    if r.r(3, "seq_profile") != 0:
        raise A1Err("seq_profile 不是 0")
    seq["still_picture"] = r.r(1, "still_picture")
    seq["reduced"] = r.r(1, "reduced_still_picture_header")
    if seq["reduced"]:
        raise A1Err("本脚本不写 reduced_still_picture_header 为 1 的序列头")
    if not r.r(1, "timing_info_present_flag"):
        raise A1Err("本脚本总是写 timing_info_present_flag 为 1")
    seq["num_units_in_display_tick"] = r.r(32, "num_units_in_display_tick")
    seq["time_scale"] = r.r(32, "time_scale")
    seq["equal_picture_interval"] = r.r(1, "equal_picture_interval")
    if seq["equal_picture_interval"]:
        r.uvlc("num_ticks_per_picture_minus_1")
    seq["decoder_model_info_present"] = r.r(1, "decoder_model_info_present_flag")
    if seq["decoder_model_info_present"]:
        seq["buffer_delay_length"] = r.r(5, "buffer_delay_length_minus_1") + 1
        seq["num_units_in_decoding_tick"] = r.r(32, "num_units_in_decoding_tick")
        seq["brt_length"] = r.r(5, "buffer_removal_time_length_minus_1") + 1
        seq["fpt_length"] = r.r(5, "frame_presentation_time_length_minus_1") + 1
    initial_display_delay = r.r(1, "initial_display_delay_present_flag")
    for _ in range(r.r(5, "operating_points_cnt_minus_1") + 1):
        op = {"model_present": 0}
        op["idc"] = r.r(12, "operating_point_idc")
        if r.r(5, "seq_level_idx") > 7:
            r.r(1, "seq_tier")
        if seq["decoder_model_info_present"]:
            op["model_present"] = r.r(1, "decoder_model_present_for_this_op")
            if op["model_present"]:
                r.r(seq["buffer_delay_length"], "decoder_buffer_delay")
                r.r(seq["buffer_delay_length"], "encoder_buffer_delay")
                r.r(1, "low_delay_mode_flag")
        if initial_display_delay and r.r(1, "initial_display_delay_present_for_this_op"):
            r.r(4, "initial_display_delay_minus_1")
        seq["ops"].append(op)
    seq["width_bits"] = r.r(4, "frame_width_bits_minus_1") + 1
    seq["height_bits"] = r.r(4, "frame_height_bits_minus_1") + 1
    seq["max_width"] = r.r(seq["width_bits"], "max_frame_width_minus_1") + 1
    seq["max_height"] = r.r(seq["height_bits"], "max_frame_height_minus_1") + 1
    seq["frame_id_numbers_present"] = r.r(1, "frame_id_numbers_present_flag")
    if seq["frame_id_numbers_present"]:
        seq["delta_frame_id_length"] = r.r(4, "delta_frame_id_length_minus_2") + 2
        seq["additional_frame_id_length"] = r.r(3, "additional_frame_id_length_minus_1") + 1
    seq["use_128x128"] = r.r(1, "use_128x128_superblock")
    seq["enable_filter_intra"] = r.r(1, "enable_filter_intra")
    seq["enable_intra_edge_filter"] = r.r(1, "enable_intra_edge_filter")
    seq["enable_interintra_compound"] = r.r(1, "enable_interintra_compound")
    seq["enable_masked_compound"] = r.r(1, "enable_masked_compound")
    seq["enable_warped_motion"] = r.r(1, "enable_warped_motion")
    seq["enable_dual_filter"] = r.r(1, "enable_dual_filter")
    seq["enable_order_hint"] = r.r(1, "enable_order_hint")
    if seq["enable_order_hint"]:
        seq["enable_jnt_comp"] = r.r(1, "enable_jnt_comp")
        seq["enable_ref_frame_mvs"] = r.r(1, "enable_ref_frame_mvs")
    if r.r(1, "seq_choose_screen_content_tools"):
        seq["seq_force_screen_content_tools"] = SELECT_SCREEN_TOOLS
    else:
        seq["seq_force_screen_content_tools"] = r.r(1, "seq_force_screen_content_tools")
    if seq["seq_force_screen_content_tools"] > 0:
        if r.r(1, "seq_choose_integer_mv"):
            seq["seq_force_integer_mv"] = SELECT_INTEGER_MV
        else:
            seq["seq_force_integer_mv"] = r.r(1, "seq_force_integer_mv")
    else:
        seq["seq_force_integer_mv"] = SELECT_INTEGER_MV
    if seq["enable_order_hint"]:
        seq["order_hint_bits"] = r.r(3, "order_hint_bits_minus_1") + 1
    seq["enable_superres"] = r.r(1, "enable_superres")
    seq["enable_cdef"] = r.r(1, "enable_cdef")
    seq["enable_restoration"] = r.r(1, "enable_restoration")
    # color_config：profile 0 只有 8 位与 10 位两种位深，子采样固定 4:2:0。
    if r.r(1, "high_bitdepth"):
        raise A1Err("本脚本只写 8 位")
    seq["monochrome"] = r.r(1, "mono_chrome")
    if seq["monochrome"]:
        raise A1Err("mono_chrome 为 1")
    if r.r(1, "color_description_present_flag"):
        primaries = r.r(8, "color_primaries")
        transfer = r.r(8, "transfer_characteristics")
        matrix = r.r(8, "matrix_coefficients")
    else:
        primaries, transfer, matrix = 2, 2, 2
    if (primaries == 1) and (transfer == 13) and (matrix == 0):
        seq["color_range"] = 1
        seq["subsampling_x"] = 0
        seq["subsampling_y"] = 0
    else:
        seq["color_range"] = r.r(1, "color_range")
        seq["subsampling_x"] = 1
        seq["subsampling_y"] = 1
        r.r(2, "chroma_sample_position")
    seq["separate_uv_delta_q"] = r.r(1, "separate_uv_delta_q")
    seq["film_grain_present"] = r.r(1, "film_grain_params_present")
    return seq


# ---- 帧头的一份完整参数（写入用；读回不经过这里） ----------------------------------------------

FRAME_BASE = dict(
    frame_type=KEY_FRAME,
    show_frame=1,
    showable_frame=0,
    error_resilient=None,          # None：按规范推导（SWITCH 或「关键帧且显示」恒为 1）
    disable_cdf_update=0,
    frame_size_override=None,      # None：帧内帧取 0
    order_hint=0,
    primary_ref_frame=PRIMARY_REF_NONE,
    brt_present=1,
    brt_values=(0x21, 0x22, 0x23),
    refresh_flags=0xFF,
    ref_order_hint=(0, 1, 2, 3, 4, 5, 6, 7),
    width=None,
    height=None,
    render_different=0,
    render_width=None,
    render_height=None,
    short_signaling=0,
    last_frame_idx=0,
    gold_frame_idx=0,
    ref_indices=(0, 1, 2, 3, 4, 5, 6),
    found_ref=None,
    high_precision_mv=0,
    filter_switchable=1,
    interpolation_filter=0,
    motion_mode_switchable=0,
    disable_frame_end_cdf=0,
    uniform_tiles=1,
    tile_cols_log2=0,
    tile_rows_log2=0,
    col_widths=None,
    row_heights=None,
    context_update_tile_id=0,
    tile_size_bytes_minus_1=3,
    base_q_idx=0,
    delta_q_y_dc=0,
    delta_q_u_dc=0,
    delta_q_u_ac=0,
    using_qmatrix=0,
    segmentation_enabled=0,
    seg_update_map=1,
    seg_temporal=0,
    seg_update_data=1,
    seg_features=None,             # {(段号, 特征号): 取值}
    delta_q_present=0,
    delta_q_res=0,
    delta_lf_present=0,
    delta_lf_res=0,
    delta_lf_multi=0,
    lf_levels=(0, 0, 0, 0),
    lf_sharpness=0,
    lf_delta_enabled=0,
    lf_delta_update=0,
    cdef_damping_minus_3=0,
    cdef_bits=0,
    cdef_y=((0, 0), (0, 0)),
    cdef_uv=((0, 0), (0, 0)),
    lr_types=(0, 0, 0),
    lr_unit_shift=0,
    lr_uv_shift=0,
    tx_mode_select=0,
    reference_select=0,
    skip_mode_present=0,
    reduced_tx_set=0,
    gm_types=(GM_IDENTITY, GM_IDENTITY, GM_IDENTITY, GM_IDENTITY, GM_IDENTITY,
              GM_IDENTITY, GM_IDENTITY),
    grain=dict(apply=0),
    tile_data=None,                # 整帧 OBU 里非压缩头之后的 tile 数据（不解析）
)


def frame_params(**overrides):
    p = dict(FRAME_BASE)
    p.update(overrides)
    return p


def image_size(width, height):
    """规范 5.9.9 的 compute_image_size。"""
    return 2 * ((width + 7) >> 3), 2 * ((height + 7) >> 3)


def lossless_flags(p, width, upscaled):
    """规范 5.9.2 的 CodedLossless 与 AllLossless：逐段用 get_qindex(1, 段号) 判无损。"""
    coded = 1
    for seg in range(8):
        qindex = p["base_q_idx"]
        if p["segmentation_enabled"] and ((seg, SEG_LVL_ALT_Q) in (p["seg_features"] or {})):
            qindex = clip3(0, 255, qindex + p["seg_features"][(seg, SEG_LVL_ALT_Q)])
        if not ((qindex == 0) and (p["delta_q_y_dc"] == 0) and (p["delta_q_u_dc"] == 0) and
                (p["delta_q_u_ac"] == 0)):
            coded = 0
    return coded, (1 if (coded and (width == upscaled)) else 0)


def write_delta_q(w, value):
    """规范 5.9.13 的 read_delta_q。"""
    w.w(1, 1 if value else 0)
    if value:
        w.su(7, value)


# ---- tile 信息（规范 5.9.15）的写入 -------------------------------------------------------------

def write_tile_info(w, seq, width, height, p):
    """按参数写 tile 信息，返回写入器算出的（列数, 行数）；读回的数只从解析器来。"""
    sb_shift = 5 if seq["use_128x128"] else 4
    sb_size = sb_shift + 2
    max_tile_width_sb = MAX_TILE_WIDTH >> sb_size
    max_tile_area_sb = MAX_TILE_AREA >> (2 * sb_size)
    mi_cols, mi_rows = image_size(width, height)
    align = 31 if seq["use_128x128"] else 15
    sb_cols = (mi_cols + align) >> sb_shift
    sb_rows = (mi_rows + align) >> sb_shift
    if (sb_cols == 0) or (sb_rows == 0):
        raise SystemExit("tile 信息：超级块行列数为 0")
    min_log2_cols = tile_log2(max_tile_width_sb, sb_cols)
    max_log2_cols = tile_log2(1, min(sb_cols, MAX_TILE_COLS))
    max_log2_rows = tile_log2(1, min(sb_rows, MAX_TILE_ROWS))
    min_log2_tiles = max(min_log2_cols, tile_log2(max_tile_area_sb, sb_rows * sb_cols))
    w.w(1, 1 if p["uniform_tiles"] else 0)
    if p["uniform_tiles"]:
        cols_log2 = min_log2_cols
        while cols_log2 < max_log2_cols:
            step = 1 if cols_log2 < p["tile_cols_log2"] else 0
            w.w(1, step)
            if not step:
                break
            cols_log2 += 1
        if cols_log2 != p["tile_cols_log2"]:
            raise SystemExit("tile 信息：列数 log2 的增量写不到 %d" % p["tile_cols_log2"])
        tile_width_sb = (sb_cols + (1 << cols_log2) - 1) >> cols_log2
        cols = (sb_cols + tile_width_sb - 1) // tile_width_sb
        rows_log2 = max(0, min_log2_tiles - cols_log2)
        while rows_log2 < max_log2_rows:
            step = 1 if rows_log2 < p["tile_rows_log2"] else 0
            w.w(1, step)
            if not step:
                break
            rows_log2 += 1
        if rows_log2 != p["tile_rows_log2"]:
            raise SystemExit("tile 信息：行数 log2 的增量写不到 %d" % p["tile_rows_log2"])
        tile_height_sb = (sb_rows + (1 << rows_log2) - 1) >> rows_log2
        rows = (sb_rows + tile_height_sb - 1) // tile_height_sb
    else:
        start_sb = 0
        cols = 0
        for want in p["col_widths"]:
            max_width = min(sb_cols - start_sb, max_tile_width_sb)
            w.ns(max_width, want - 1)
            start_sb += want
            cols += 1
        if start_sb != sb_cols:
            raise SystemExit("tile 信息：列的超级块宽度加起来不是 %d" % sb_cols)
        cols_log2 = tile_log2(1, cols)
        if min_log2_tiles > 0:
            area_sb = (sb_rows * sb_cols) >> (min_log2_tiles + 1)
        else:
            area_sb = sb_rows * sb_cols
        max_height_sb = max(area_sb // max(p["col_widths"]), 1)
        start_sb = 0
        rows = 0
        for want in p["row_heights"]:
            max_height = min(sb_rows - start_sb, max_height_sb)
            w.ns(max_height, want - 1)
            start_sb += want
            rows += 1
        if start_sb != sb_rows:
            raise SystemExit("tile 信息：行的超级块高度加起来不是 %d" % sb_rows)
        rows_log2 = tile_log2(1, rows)
    if (cols_log2 + rows_log2) > 0:
        w.w(cols_log2 + rows_log2, p["context_update_tile_id"])
        w.w(2, p["tile_size_bytes_minus_1"])
    return cols, rows


# ---- 参考状态与 set_frame_refs（规范 7.8）、skip_mode_params 的允许判定（规范 5.9.22） ----------

def new_refs():
    """八个参考槽的初值：全空。只留解析帧头要用到的几项。"""
    return {
        "valid": [0] * NUM_REF_FRAMES,
        "order_hint": [0] * NUM_REF_FRAMES,
        "upscaled_width": [0] * NUM_REF_FRAMES,
        "frame_height": [0] * NUM_REF_FRAMES,
        "render_width": [0] * NUM_REF_FRAMES,
        "render_height": [0] * NUM_REF_FRAMES,
    }


def get_relative_dist(seq, a, b):
    """规范 5.9.3：把两个 order hint 的差按 OrderHintBits 做符号扩展。"""
    if not seq["enable_order_hint"]:
        return 0
    diff = (a - b) & ((1 << seq["order_hint_bits"]) - 1)
    m = 1 << (seq["order_hint_bits"] - 1)
    return (diff & (m - 1)) - (diff & m)


def set_frame_refs(seq, refs, order_hint, last_frame_idx, gold_frame_idx):
    """规范 7.8：由 last、gold 两个下标与各槽的 order hint 推出七个参考帧下标。

    返回的列表按 LAST、LAST2、LAST3、GOLDEN、BWDREF、ALTREF2、ALTREF 排（下标 0～6）。
    """
    indices = [None] * REFS_PER_FRAME
    indices[0] = last_frame_idx
    indices[3] = gold_frame_idx
    used = [0] * NUM_REF_FRAMES
    used[last_frame_idx] = 1
    used[gold_frame_idx] = 1
    cur = 1 << (seq["order_hint_bits"] - 1)
    shifted = [cur + get_relative_dist(seq, refs["order_hint"][slot], order_hint)
               for slot in range(NUM_REF_FRAMES)]
    if (shifted[last_frame_idx] >= cur) or (shifted[gold_frame_idx] >= cur):
        raise A1Err("lastOrderHint 或 goldOrderHint 不小于当前帧")
    # ALTREF：order hint 最晚的那个后向参考。
    ref = None
    best = None
    for cand in range(NUM_REF_FRAMES):
        if used[cand] or (shifted[cand] < cur):
            continue
        if (ref is None) or (shifted[cand] >= best):
            ref, best = cand, shifted[cand]
    if ref is not None:
        indices[6] = ref
        used[ref] = 1
    # BWDREF、ALTREF2：最早的、次早的后向参考。
    for slot in (4, 5):
        ref = None
        best = None
        for cand in range(NUM_REF_FRAMES):
            if used[cand] or (shifted[cand] < cur):
                continue
            if (ref is None) or (shifted[cand] < best):
                ref, best = cand, shifted[cand]
        if ref is not None:
            indices[slot] = ref
            used[ref] = 1
    # 其余前向参考按 Ref_Frame_List 的次序各补最近的一个。
    for slot in (1, 2, 4, 5, 6):
        if indices[slot] is not None:
            continue
        ref = None
        best = None
        for cand in range(NUM_REF_FRAMES):
            if used[cand] or (shifted[cand] >= cur):
                continue
            if (ref is None) or (shifted[cand] >= best):
                ref, best = cand, shifted[cand]
        if ref is not None:
            indices[slot] = ref
            used[ref] = 1
    ref = None
    best = None
    for cand in range(NUM_REF_FRAMES):
        if (ref is None) or (shifted[cand] < best):
            ref, best = cand, shifted[cand]
    for slot in range(REFS_PER_FRAME):
        if indices[slot] is None:
            indices[slot] = ref
    return indices


def skip_mode_frames(seq, refs, order_hint, indices, intra, reference_select):
    """规范 5.9.22 的允许判定与两个参考，返回 (允许, (第一个, 第二个))。"""
    if intra or (not reference_select) or (not seq["enable_order_hint"]):
        return 0, (0, 0)
    forward = None
    backward = None
    forward_hint = 0
    backward_hint = 0
    for index in range(REFS_PER_FRAME):
        ref_hint = refs["order_hint"][indices[index]]
        dist = get_relative_dist(seq, ref_hint, order_hint)
        if dist < 0:
            if (forward is None) or (get_relative_dist(seq, ref_hint, forward_hint) > 0):
                forward, forward_hint = index, ref_hint
        elif dist > 0:
            if (backward is None) or (get_relative_dist(seq, ref_hint, backward_hint) < 0):
                backward, backward_hint = index, ref_hint
    if forward is None:
        return 0, (0, 0)
    if backward is not None:
        return 1, (LAST_FRAME + min(forward, backward), LAST_FRAME + max(forward, backward))
    second = None
    second_hint = 0
    for index in range(REFS_PER_FRAME):
        ref_hint = refs["order_hint"][indices[index]]
        if get_relative_dist(seq, ref_hint, forward_hint) < 0:
            if (second is None) or (get_relative_dist(seq, ref_hint, second_hint) > 0):
                second, second_hint = index, ref_hint
    if second is None:
        return 0, (0, 0)
    return 1, (LAST_FRAME + min(forward, second), LAST_FRAME + max(forward, second))


def update_refs(refs, parsed):
    """规范 7.20 的写回：把本帧的尺寸与 order hint 写进 refresh_frame_flags 指到的槽。

    参数取读回的那一份（与探针写回时用的是同一组字段），不取写入器的中间结果。
    """
    for slot in range(NUM_REF_FRAMES):
        if not (parsed["refresh"] >> slot) & 1:
            continue
        refs["valid"][slot] = 1
        refs["order_hint"][slot] = parsed["order_hint"]
        refs["upscaled_width"][slot] = parsed["upscaled"]
        refs["frame_height"][slot] = parsed["height"]
        refs["render_width"][slot] = parsed["render_width"]
        refs["render_height"][slot] = parsed["render_height"]


# ---- 帧头的写入（规范 5.9.2 的次序） ------------------------------------------------------------

def write_film_grain(w, p, seq):
    grain = p["grain"]
    if not (seq["film_grain_present"] and (p["show_frame"] or p["showable_frame"])):
        return
    w.w(1, grain.get("apply", 0))
    if not grain.get("apply", 0):
        return
    w.w(16, grain["seed"])
    if p["frame_type"] == INTER_FRAME:
        w.w(1, 1)                          # update_grain：本组不写从参考载入的那条路
    w.w(4, len(grain["y"]))
    for value, scaling in grain["y"]:
        w.w(8, value)
        w.w(8, scaling)
    w.w(1, 0)                              # chroma_scaling_from_luma
    num_pos_luma = 2 * grain["ar_lag"] * (grain["ar_lag"] + 1)
    if grain["y"]:
        num_pos_chroma = num_pos_luma + 1
    else:
        num_pos_chroma = num_pos_luma
    if not (seq["subsampling_x"] and seq["subsampling_y"] and not grain["y"]):
        w.w(4, len(grain["cb"]))
        for value, scaling in grain["cb"]:
            w.w(8, value)
            w.w(8, scaling)
        w.w(4, len(grain["cr"]))
        for value, scaling in grain["cr"]:
            w.w(8, value)
            w.w(8, scaling)
    w.w(2, grain["scaling_minus_8"])
    w.w(2, grain["ar_lag"])
    if grain["y"]:
        for _ in range(num_pos_luma):
            w.w(8, grain["ar_y"])
    if grain["cb"]:
        for _ in range(num_pos_chroma):
            w.w(8, grain["ar_cb"])
    if grain["cr"]:
        for _ in range(num_pos_chroma):
            w.w(8, grain["ar_cr"])
    w.w(2, grain["ar_shift_minus_6"])
    w.w(2, grain["scale_shift"])
    if grain["cb"]:
        w.w(8, grain["cb_mult"])
        w.w(8, grain["cb_luma_mult"])
        w.w(9, grain["cb_offset"])
    if grain["cr"]:
        w.w(8, grain["cr_mult"])
        w.w(8, grain["cr_luma_mult"])
        w.w(9, grain["cr_offset"])
    w.w(1, grain["overlap"])
    w.w(1, grain["clip"])


def write_frame_size(w, seq, p, override):
    if seq["enable_superres"]:
        raise SystemExit("本脚本不写 use_superres 为 1 的帧头")
    if override:
        width = p["width"]
        height = p["height"]
        w.w(seq["width_bits"], width - 1)
        w.w(seq["height_bits"], height - 1)
    else:
        width = seq["max_width"]
        height = seq["max_height"]
    return {"width": width, "height": height, "upscaled": width,
            "render_width": width, "render_height": height}


def write_render_size(w, p, geometry):
    w.w(1, p["render_different"])
    if p["render_different"]:
        w.w(16, p["render_width"] - 1)
        w.w(16, p["render_height"] - 1)
        geometry["render_width"] = p["render_width"]
        geometry["render_height"] = p["render_height"]


def write_frame_header(spec, seq, refs, temporal_id, spatial_id):
    """按参数写一个帧头的载荷。

    返回 {"payload", "bits", "width", "height", "tile_cols", "tile_rows", "refresh"}；
    载荷截到非压缩头的末字节，带 tile_data 的整帧 OBU 先按字节对齐再跟那一段。
    """
    p = dict(FRAME_BASE)
    p.update(spec)
    w = BitWriter()
    intra = p["frame_type"] in (KEY_FRAME, INTRA_ONLY_FRAME)

    w.w(1, 0)                                                   # show_existing_frame
    w.w(2, p["frame_type"])
    w.w(1, p["show_frame"])
    if not p["show_frame"]:
        w.w(1, p["showable_frame"])
    if (p["frame_type"] == SWITCH_FRAME) or ((p["frame_type"] == KEY_FRAME) and p["show_frame"]):
        err_res = 1
    else:
        err_res = 0 if p["error_resilient"] is None else p["error_resilient"]
        w.w(1, err_res)
    w.w(1, p["disable_cdf_update"])                              # disable_cdf_update
    # allow_screen_content_tools 与 force_integer_mv 被序列头强制为 0，这两位不写
    if p["frame_type"] == SWITCH_FRAME:
        fso = 1
    else:
        fso = 0 if p["frame_size_override"] is None else p["frame_size_override"]
        w.w(1, fso)
    w.w(seq["order_hint_bits"], p["order_hint"])
    if intra or err_res:
        primary = PRIMARY_REF_NONE
    else:
        primary = p["primary_ref_frame"]
        w.w(3, primary)
    if seq["decoder_model_info_present"]:
        w.w(1, p["brt_present"])
        if p["brt_present"]:
            for index, op in enumerate(seq["ops"]):
                if op["model_present"] and op_includes(op, temporal_id, spatial_id):
                    w.w(seq["brt_length"], p["brt_values"][index % len(p["brt_values"])])
    if (p["frame_type"] == SWITCH_FRAME) or ((p["frame_type"] == KEY_FRAME) and p["show_frame"]):
        refresh = 0xFF
    else:
        refresh = p["refresh_flags"]
        w.w(8, refresh)
    if (not intra) or (refresh != 0xFF):
        if err_res and seq["enable_order_hint"]:
            for slot in range(NUM_REF_FRAMES):
                w.w(seq["order_hint_bits"], p["ref_order_hint"][slot])
    if intra:
        geometry = write_frame_size(w, seq, p, fso)
        write_render_size(w, p, geometry)
        indices = None
    else:
        if seq["enable_order_hint"]:
            w.w(1, p["short_signaling"])
            if p["short_signaling"]:
                w.w(3, p["last_frame_idx"])
                w.w(3, p["gold_frame_idx"])
                indices = set_frame_refs(seq, refs, p["order_hint"], p["last_frame_idx"],
                                         p["gold_frame_idx"])
            else:
                indices = list(p["ref_indices"])
        else:
            indices = list(p["ref_indices"])
        if not p["short_signaling"]:
            for index in range(REFS_PER_FRAME):
                w.w(3, indices[index])
        if fso and not err_res:
            found = p["found_ref"] or [0] * REFS_PER_FRAME
            for index in range(REFS_PER_FRAME):
                w.w(1, found[index])
                if found[index]:
                    slot = indices[index]
                    if not refs["valid"][slot]:
                        raise SystemExit("found_ref 指到空槽 %d" % slot)
                    geometry = {"width": refs["upscaled_width"][slot],
                                "height": refs["frame_height"][slot],
                                "upscaled": refs["upscaled_width"][slot],
                                "render_width": refs["render_width"][slot],
                                "render_height": refs["render_height"][slot]}
                    break
            else:
                geometry = write_frame_size(w, seq, p, fso)
                write_render_size(w, p, geometry)
        else:
            geometry = write_frame_size(w, seq, p, fso)
            write_render_size(w, p, geometry)
        w.w(1, p["high_precision_mv"])                            # allow_high_precision_mv
        w.w(1, p["filter_switchable"])                            # is_filter_switchable
        if not p["filter_switchable"]:
            w.w(2, p["interpolation_filter"])
    width = geometry["upscaled"]
    height = geometry["height"]
    upscaled = geometry["upscaled"]

    # 后半（规范 5.9.11～5.9.30）
    if not intra:
        w.w(1, p["motion_mode_switchable"])
        if (not err_res) and seq["enable_ref_frame_mvs"]:
            w.w(1, 0)                                             # use_ref_frame_mvs
    if (not seq["reduced"]) and (p["disable_cdf_update"] == 0):
        w.w(1, p["disable_frame_end_cdf"])
    tile_cols, tile_rows = write_tile_info(w, seq, width, height, p)
    w.w(8, p["base_q_idx"])                                       # base_q_idx
    write_delta_q(w, p["delta_q_y_dc"])
    write_delta_q(w, p["delta_q_u_dc"])
    write_delta_q(w, p["delta_q_u_ac"])
    w.w(1, p["using_qmatrix"])
    if p["using_qmatrix"]:
        w.w(4, 0)                                                 # qm_y
        w.w(4, 0)                                                 # qm_u
    w.w(1, p["segmentation_enabled"])                             # segmentation_enabled
    update_data = 0
    if p["segmentation_enabled"]:
        if primary == PRIMARY_REF_NONE:
            update_data = 1                                       # 规范强制 update_map 与 update_data
        else:
            w.w(1, p["seg_update_map"])
            if p["seg_update_map"]:
                w.w(1, p["seg_temporal"])
            update_data = p["seg_update_data"]
            w.w(1, update_data)
        features = p["seg_features"] or {}
        if update_data:
            for seg in range(8):
                for level in range(SEG_LVL_MAX):
                    value = features.get((seg, level))
                    w.w(1, 0 if value is None else 1)
                    if value is not None:
                        if SEG_SIGNED[level]:
                            w.su(SEG_BITS[level] + 1, value)
                        else:
                            w.w(SEG_BITS[level], value)
    delta_q_present = 0
    if p["base_q_idx"] > 0:
        delta_q_present = p["delta_q_present"]
        w.w(1, delta_q_present)
    if delta_q_present:
        w.w(2, p["delta_q_res"])
        w.w(1, p["delta_lf_present"])
        if p["delta_lf_present"]:
            w.w(2, p["delta_lf_res"])
            w.w(1, p["delta_lf_multi"])
    coded_lossless, all_lossless = lossless_flags(p, width, upscaled)
    if not coded_lossless:
        w.w(6, p["lf_levels"][0])
        w.w(6, p["lf_levels"][1])
        if p["lf_levels"][0] or p["lf_levels"][1]:
            w.w(6, p["lf_levels"][2])
            w.w(6, p["lf_levels"][3])
        w.w(3, p["lf_sharpness"])
        w.w(1, p["lf_delta_enabled"])
        if p["lf_delta_enabled"]:
            w.w(1, p["lf_delta_update"])
            if p["lf_delta_update"]:
                for _ in range(8 + 2):
                    w.w(1, 0)                                     # 不更新任何差值
    if (not coded_lossless) and seq["enable_cdef"]:
        w.w(2, p["cdef_damping_minus_3"])
        w.w(2, p["cdef_bits"])
        for index in range(1 << p["cdef_bits"]):
            entry = min(index, len(p["cdef_y"]) - 1)
            w.w(4, p["cdef_y"][entry][0])
            w.w(2, p["cdef_y"][entry][1])
            w.w(4, p["cdef_uv"][entry][0])
            w.w(2, p["cdef_uv"][entry][1])
    if (not all_lossless) and seq["enable_restoration"]:
        for plane in range(3):
            w.w(2, p["lr_types"][plane])
        if any(p["lr_types"]):
            w.w(1, p["lr_unit_shift"])                            # use_128x128 为 0 时的 lr_unit_shift
            if p["lr_unit_shift"]:
                w.w(1, 0)                                         # lr_unit_extra_shift
            if any(p["lr_types"][1:]):
                w.w(1, p["lr_uv_shift"])
    if not coded_lossless:
        w.w(1, p["tx_mode_select"])
    if not intra:
        w.w(1, p["reference_select"])
    if not intra:
        allowed, _ = skip_mode_frames(seq, refs, p["order_hint"], indices,
                                      intra, p["reference_select"])
        if allowed:
            w.w(1, p["skip_mode_present"])
    if (not intra) and (not err_res) and seq["enable_warped_motion"]:
        w.w(1, 0)                                                 # allow_warped_motion
    w.w(1, p["reduced_tx_set"])
    if not intra:
        for ref in range(REFS_PER_FRAME):
            w.w(1, 1 if p["gm_types"][ref] else 0)                 # is_global
            if p["gm_types"][ref]:
                raise SystemExit("本脚本只写全局运动为 identity 的帧")
    write_film_grain(w, p, seq)
    bits = w.bitcount()
    if p["tile_data"] is not None:
        w.byte_align()
        w.wbytes(p["tile_data"])
    return {"payload": w.tobytes(), "bits": bits, "width": width, "height": height,
            "tile_cols": tile_cols, "tile_rows": tile_rows, "refresh": refresh}


# ---- 帧头的读回（规范 5.9.2；期望值只从这里来） ------------------------------------------------

def read_delta_q(r):
    """规范 5.9.13 的 read_delta_q。"""
    if not r.r(1, "delta_coded"):
        return 0
    return r.su(7, "delta_q")


def read_frame_size(r, seq, override):
    """规范 5.9.5 的 frame_size；超分关掉时 FrameWidth 就是 UpscaledWidth。"""
    if seq["enable_superres"]:
        raise A1Err("本组不写超分的帧头")
    if override:
        width = r.r(seq["width_bits"], "frame_width_minus_1") + 1
        height = r.r(seq["height_bits"], "frame_height_minus_1") + 1
    else:
        width = seq["max_width"]
        height = seq["max_height"]
    return width, height, width


def read_render_size(r, upscaled, height):
    """规范 5.9.6 的 render_size。"""
    if r.r(1, "render_and_frame_size_different"):
        return (r.r(16, "render_width_minus_1") + 1, r.r(16, "render_height_minus_1") + 1)
    return upscaled, height


def read_tile_info(r, seq, width, height):
    """规范 5.9.15 的 tile_info()，返回 (列数, 行数)。"""
    sb_shift = 5 if seq["use_128x128"] else 4
    sb_size = sb_shift + 2
    max_tile_width_sb = MAX_TILE_WIDTH >> sb_size
    max_tile_area_sb = MAX_TILE_AREA >> (2 * sb_size)
    mi_cols, mi_rows = image_size(width, height)
    align = 31 if seq["use_128x128"] else 15
    sb_cols = (mi_cols + align) >> sb_shift
    sb_rows = (mi_rows + align) >> sb_shift
    if (sb_cols == 0) or (sb_rows == 0):
        raise A1Err("超级块行列数为 0")
    min_log2_cols = tile_log2(max_tile_width_sb, sb_cols)
    max_log2_cols = tile_log2(1, min(sb_cols, MAX_TILE_COLS))
    max_log2_rows = tile_log2(1, min(sb_rows, MAX_TILE_ROWS))
    min_log2_tiles = max(min_log2_cols, tile_log2(max_tile_area_sb, sb_rows * sb_cols))
    if r.r(1, "uniform_tile_spacing_flag"):
        cols_log2 = min_log2_cols
        while cols_log2 < max_log2_cols:
            if not r.r(1, "increment_tile_cols_log2"):
                break
            cols_log2 += 1
        tile_width_sb = (sb_cols + (1 << cols_log2) - 1) >> cols_log2
        cols = (sb_cols + tile_width_sb - 1) // tile_width_sb
        rows_log2 = max(0, min_log2_tiles - cols_log2)
        while rows_log2 < max_log2_rows:
            if not r.r(1, "increment_tile_rows_log2"):
                break
            rows_log2 += 1
        tile_height_sb = (sb_rows + (1 << rows_log2) - 1) >> rows_log2
        rows = (sb_rows + tile_height_sb - 1) // tile_height_sb
    else:
        start_sb = 0
        cols = 0
        widest = 0
        while start_sb < sb_cols:
            if cols >= MAX_TILE_COLS:
                raise A1Err("tile 的列数超过 %d" % MAX_TILE_COLS)
            max_width = min(sb_cols - start_sb, max_tile_width_sb)
            width_sb = r.ns(max_width, "width_in_sbs_minus_1") + 1
            widest = max(widest, width_sb)
            start_sb += width_sb
            cols += 1
        cols_log2 = tile_log2(1, cols)
        if min_log2_tiles > 0:
            area_sb = (sb_rows * sb_cols) >> (min_log2_tiles + 1)
        else:
            area_sb = sb_rows * sb_cols
        max_height_sb = max(area_sb // widest, 1)
        start_sb = 0
        rows = 0
        while start_sb < sb_rows:
            if rows >= MAX_TILE_ROWS:
                raise A1Err("tile 的行数超过 %d" % MAX_TILE_ROWS)
            max_height = min(sb_rows - start_sb, max_height_sb)
            start_sb += r.ns(max_height, "height_in_sbs_minus_1") + 1
            rows += 1
        rows_log2 = tile_log2(1, rows)
    if (cols_log2 + rows_log2) > 0:
        update_id = r.r(cols_log2 + rows_log2, "context_update_tile_id")
        r.r(2, "tile_size_bytes_minus_1")
    else:
        update_id = 0
    if update_id >= (cols * rows):
        raise A1Err("context_update_tile_id 越界")
    if (cols * rows) > MAX_TILES:
        raise A1Err("tile 总数 %d 超过 %d" % (cols * rows, MAX_TILES))
    return cols, rows


def read_film_grain(r, seq, show_frame, showable, frame_type):
    """规范 5.9.30 的 film_grain_params。"""
    if not (seq["film_grain_present"] and (show_frame or showable)):
        return
    if not r.r(1, "apply_grain"):
        return
    r.r(16, "grain_seed")
    if frame_type == INTER_FRAME:
        if not r.r(1, "update_grain"):
            raise A1Err("本组不写从参考载入颗粒参数的帧")
    num_y = r.r(4, "num_y_points")
    if num_y > MAX_GRAIN_Y_POINTS:
        raise A1Err("num_y_points 超过 %d" % MAX_GRAIN_Y_POINTS)
    last = -1
    for _ in range(num_y):
        value = r.r(8, "point_y_value")
        if value <= last:
            raise A1Err("point_y_value 不是严格递增")
        last = value
        r.r(8, "point_y_scaling")
    chroma_from_luma = 0
    if not seq["monochrome"]:
        chroma_from_luma = r.r(1, "chroma_scaling_from_luma")
    if seq["monochrome"] or chroma_from_luma or \
            (seq["subsampling_x"] and seq["subsampling_y"] and (num_y == 0)):
        num_cb = 0
        num_cr = 0
    else:
        num_cb = r.r(4, "num_cb_points")
        if num_cb > MAX_GRAIN_CB_POINTS:
            raise A1Err("num_cb_points 超过 %d" % MAX_GRAIN_CB_POINTS)
        last = -1
        for _ in range(num_cb):
            value = r.r(8, "point_cb_value")
            if value <= last:
                raise A1Err("point_cb_value 不是严格递增")
            last = value
            r.r(8, "point_cb_scaling")
        num_cr = r.r(4, "num_cr_points")
        if num_cr > MAX_GRAIN_CR_POINTS:
            raise A1Err("num_cr_points 超过 %d" % MAX_GRAIN_CR_POINTS)
        last = -1
        for _ in range(num_cr):
            value = r.r(8, "point_cr_value")
            if value <= last:
                raise A1Err("point_cr_value 不是严格递增")
            last = value
            r.r(8, "point_cr_scaling")
    r.r(2, "grain_scaling_minus_8")
    lag = r.r(2, "ar_coeff_lag")
    num_pos_luma = 2 * lag * (lag + 1)
    if num_y:
        num_pos_chroma = num_pos_luma + 1
        for _ in range(num_pos_luma):
            r.r(8, "ar_coeffs_y_plus_128")
    else:
        num_pos_chroma = num_pos_luma
    if chroma_from_luma or num_cb:
        for _ in range(num_pos_chroma):
            r.r(8, "ar_coeffs_cb_plus_128")
    if chroma_from_luma or num_cr:
        for _ in range(num_pos_chroma):
            r.r(8, "ar_coeffs_cr_plus_128")
    r.r(2, "ar_coeff_shift_minus_6")
    r.r(2, "grain_scale_shift")
    if num_cb:
        r.r(8, "cb_mult")
        r.r(8, "cb_luma_mult")
        r.r(9, "cb_offset")
    if num_cr:
        r.r(8, "cr_mult")
        r.r(8, "cr_luma_mult")
        r.r(9, "cr_offset")
    r.r(1, "overlap_flag")
    r.r(1, "clip_to_restricted_range")


def decode_subexp(r, num_syms):
    """规范 5.9.28 的 decode_subexp，返回值在 0～num_syms-1。"""
    index = 0
    mk = 0
    k = 3
    while True:
        if index > 24:
            raise A1Err("decode_subexp 的迭代次数超过 24")
        bits = (k + index - 1) if index else k
        step = 1 << bits
        if num_syms <= (mk + 3 * step):
            return r.ns(num_syms - mk, "subexp_final_bits") + mk
        if r.r(1, "subexp_more_bits"):
            index += 1
            mk += step
        else:
            return r.r(bits, "subexp_bits") + mk


def inverse_recenter(ref, value):
    """规范 5.9.29 的 inverse_recenter。"""
    if value > (2 * ref):
        return value
    if value & 1:
        return ref - ((value + 1) >> 1)
    return ref + (value >> 1)


def read_gm_param(r, allow_high_precision_mv, gm_type, index, prev):
    """规范 5.9.25 的 read_global_param。返回以 1/16 像素为单位的参数。"""
    abs_bits = GM_ABS_ALPHA_BITS
    prec_bits = GM_ALPHA_PREC_BITS
    if index < 2:
        if gm_type == GM_TRANSLATION:
            abs_bits = GM_ABS_TRANS_ONLY_BITS - (0 if allow_high_precision_mv else 1)
            prec_bits = GM_TRANS_ONLY_PREC_BITS - (0 if allow_high_precision_mv else 1)
        else:
            abs_bits = GM_ABS_TRANS_BITS
            prec_bits = GM_TRANS_PREC_BITS
    prec_diff = WARPEDMODEL_PREC_BITS - prec_bits
    sub = (1 << prec_bits) if (index % 3) == 2 else 0
    mx = 1 << abs_bits
    ref_value = (prev[index] >> prec_diff) - sub
    num_syms = (mx + 1) - (-mx)
    value = decode_subexp(r, num_syms)
    if (ref_value * 2) <= num_syms:
        value = inverse_recenter(ref_value, value)
    else:
        value = num_syms - 1 - inverse_recenter(num_syms - 1 - ref_value, value)
    value += -mx
    return value * (1 << prec_diff) + ((1 << WARPEDMODEL_PREC_BITS) if (index % 3) == 2 else 0)


def read_global_motion(r, allow_high_precision_mv, intra):
    """规范 5.9.24 的 global_motion_params。

    上一帧的参考参数只影响读到的值、不影响位数（每个参数的 numSyms 只由模型与分量决定），
    所以这里取规范初值即可。
    """
    if intra:
        return
    prev = [(1 << WARPEDMODEL_PREC_BITS) if (index % 3) == 2 else 0 for index in range(6)]
    for _ in range(REFS_PER_FRAME):
        if not r.r(1, "is_global"):
            continue
        if r.r(1, "is_rot_zoom"):
            gm_type = GM_ROTZOOM
        else:
            gm_type = GM_TRANSLATION if r.r(1, "is_translation") else GM_AFFINE
        if gm_type >= GM_ROTZOOM:
            read_gm_param(r, allow_high_precision_mv, gm_type, 2, prev)
            read_gm_param(r, allow_high_precision_mv, gm_type, 3, prev)
            if gm_type == GM_AFFINE:
                read_gm_param(r, allow_high_precision_mv, gm_type, 4, prev)
                read_gm_param(r, allow_high_precision_mv, gm_type, 5, prev)
        if gm_type >= GM_TRANSLATION:
            read_gm_param(r, allow_high_precision_mv, gm_type, 0, prev)
            read_gm_param(r, allow_high_precision_mv, gm_type, 1, prev)


def read_frame_header(payload, temporal_id, spatial_id, seq, refs):
    """按规范 5.9.2 读整份非压缩头。

    返回 {"bits", "width", "height", "tile_cols", "tile_rows"}：宽高与 tile 列行都是读到的值，
    bits 是非压缩头的位数（规范里 byte_alignment 之前的位偏移）。不合规范时抛 A1Err。
    """
    r = BitReader(payload)
    id_len = 0
    if seq["frame_id_numbers_present"]:
        id_len = seq["additional_frame_id_length"] + seq["delta_frame_id_length"]
        if id_len > 16:
            raise A1Err("idLen 超过 16")
    if seq["reduced"]:
        raise A1Err("本组不写 reduced_still_picture_header 的序列头")
    if r.r(1, "show_existing_frame"):
        raise A1Err("本组不写 show_existing_frame 为 1 的帧头")
    frame_type = r.r(2, "frame_type")
    intra = frame_type in (KEY_FRAME, INTRA_ONLY_FRAME)
    show_frame = r.r(1, "show_frame")
    if show_frame and seq["decoder_model_info_present"] and (not seq["equal_picture_interval"]):
        r.r(seq["fpt_length"], "frame_presentation_time")
    if show_frame:
        showable = 1 if (frame_type != KEY_FRAME) else 0
    else:
        showable = r.r(1, "showable_frame")
    if (frame_type == SWITCH_FRAME) or ((frame_type == KEY_FRAME) and show_frame):
        err_res = 1
    else:
        err_res = r.r(1, "error_resilient_mode")
    disable_cdf_update = r.r(1, "disable_cdf_update")
    allow_sct = seq["seq_force_screen_content_tools"]
    if allow_sct == SELECT_SCREEN_TOOLS:
        allow_sct = r.r(1, "allow_screen_content_tools")
    force_int_mv = 0
    if allow_sct:
        if seq["seq_force_integer_mv"] == SELECT_INTEGER_MV:
            force_int_mv = r.r(1, "force_integer_mv")
        else:
            force_int_mv = seq["seq_force_integer_mv"]
    if intra:
        force_int_mv = 1
    allow_hp = 0
    if seq["frame_id_numbers_present"]:
        r.r(id_len, "current_frame_id")
    if frame_type == SWITCH_FRAME:
        fso = 1
    else:
        fso = r.r(1, "frame_size_override_flag")
    order_hint = r.r(seq["order_hint_bits"], "order_hint")
    if intra or err_res:
        primary = PRIMARY_REF_NONE
    else:
        primary = r.r(3, "primary_ref_frame")
    if seq["decoder_model_info_present"]:
        if r.r(1, "buffer_removal_time_present_flag"):
            for op in seq["ops"]:
                if op["model_present"] and op_includes(op, temporal_id, spatial_id):
                    r.r(seq["brt_length"], "buffer_removal_time")
    if (frame_type == SWITCH_FRAME) or ((frame_type == KEY_FRAME) and show_frame):
        refresh = 0xFF
    else:
        refresh = r.r(8, "refresh_frame_flags")
    if (not intra) or (refresh != 0xFF):
        if err_res and seq["enable_order_hint"]:
            for _ in range(NUM_REF_FRAMES):
                r.r(seq["order_hint_bits"], "ref_order_hint")
    indices = None
    if intra:
        width, height, upscaled = read_frame_size(r, seq, fso)
        render_width, render_height = read_render_size(r, upscaled, height)
    else:
        short = 0
        if seq["enable_order_hint"]:
            short = r.r(1, "frame_refs_short_signaling")
            if short:
                last_idx = r.r(3, "last_frame_idx")
                gold_idx = r.r(3, "gold_frame_idx")
                indices = set_frame_refs(seq, refs, order_hint, last_idx, gold_idx)
        if not short:
            indices = []
            for _ in range(REFS_PER_FRAME):
                indices.append(r.r(3, "ref_frame_idx"))
                if seq["frame_id_numbers_present"]:
                    r.r(seq["delta_frame_id_length"], "delta_frame_id_minus_1")
        elif seq["frame_id_numbers_present"]:
            for _ in range(REFS_PER_FRAME):
                r.r(seq["delta_frame_id_length"], "delta_frame_id_minus_1")
        if fso and (not err_res):
            for index in range(REFS_PER_FRAME):
                if r.r(1, "found_ref"):
                    slot = indices[index]
                    if not refs["valid"][slot]:
                        raise A1Err("found_ref 指到空槽 %d" % slot)
                    upscaled = refs["upscaled_width"][slot]
                    width = upscaled
                    height = refs["frame_height"][slot]
                    render_width = refs["render_width"][slot]
                    render_height = refs["render_height"][slot]
                    break
            else:
                width, height, upscaled = read_frame_size(r, seq, fso)
                render_width, render_height = read_render_size(r, upscaled, height)
        else:
            width, height, upscaled = read_frame_size(r, seq, fso)
            render_width, render_height = read_render_size(r, upscaled, height)
        allow_hp = 0
        if not force_int_mv:
            allow_hp = r.r(1, "allow_high_precision_mv")
        if not r.r(1, "is_filter_switchable"):
            r.r(2, "interpolation_filter")

    # 后半（规范 5.9.11～5.9.30）
    if not intra:
        r.r(1, "is_motion_mode_switchable")
        if (not err_res) and seq["enable_ref_frame_mvs"]:
            r.r(1, "use_ref_frame_mvs")
    if (not seq["reduced"]) and (disable_cdf_update == 0):
        r.r(1, "disable_frame_end_update_cdf")
    tile_cols, tile_rows = read_tile_info(r, seq, width, height)
    base_q_idx = r.r(8, "base_q_idx")
    delta_q_y_dc = read_delta_q(r)
    delta_q_u_dc = read_delta_q(r)
    delta_q_u_ac = read_delta_q(r)
    if r.r(1, "using_qmatrix"):
        r.r(4, "qm_y")
        r.r(4, "qm_u")
    features = {}
    segmentation = r.r(1, "segmentation_enabled")
    if segmentation:
        if primary == PRIMARY_REF_NONE:
            update_data = 1
        else:
            update_data = 0
            if r.r(1, "segmentation_update_map"):
                r.r(1, "segmentation_temporal_update")
            update_data = r.r(1, "segmentation_update_data")
        if update_data:
            for seg in range(8):
                for level in range(SEG_LVL_MAX):
                    if not r.r(1, "feature_enabled"):
                        continue
                    if SEG_SIGNED[level]:
                        value = r.su(SEG_BITS[level] + 1, "feature_value")
                        features[(seg, level)] = clip3(-SEG_MAX[level], SEG_MAX[level], value)
                    else:
                        value = r.r(SEG_BITS[level], "feature_value")
                        features[(seg, level)] = clip3(0, SEG_MAX[level], value)
    delta_q_present = 0
    if base_q_idx > 0:
        delta_q_present = r.r(1, "delta_q_present")
    if delta_q_present:
        r.r(2, "delta_q_res")
        if r.r(1, "delta_lf_present"):
            r.r(2, "delta_lf_res")
            r.r(1, "delta_lf_multi")
    coded_lossless = 1
    for seg in range(8):
        qindex = base_q_idx
        if segmentation and ((seg, SEG_LVL_ALT_Q) in features):
            qindex = clip3(0, 255, qindex + features[(seg, SEG_LVL_ALT_Q)])
        if not ((qindex == 0) and (delta_q_y_dc == 0) and (delta_q_u_dc == 0) and
                (delta_q_u_ac == 0)):
            coded_lossless = 0
    all_lossless = 1 if (coded_lossless and (width == upscaled)) else 0
    if not coded_lossless:
        level0 = r.r(6, "loop_filter_level[0]")
        level1 = r.r(6, "loop_filter_level[1]")
        if level0 or level1:
            r.r(6, "loop_filter_level[2]")
            r.r(6, "loop_filter_level[3]")
        r.r(3, "loop_filter_sharpness")
        if r.r(1, "loop_filter_delta_enabled"):
            if r.r(1, "loop_filter_delta_update"):
                for _ in range(8):
                    if r.r(1, "update_ref_delta"):
                        r.su(7, "loop_filter_ref_deltas")
                for _ in range(2):
                    if r.r(1, "update_mode_delta"):
                        r.su(7, "loop_filter_mode_deltas")
    if (not coded_lossless) and seq["enable_cdef"]:
        r.r(2, "cdef_damping_minus_3")
        cdef_bits = r.r(2, "cdef_bits")
        for _ in range(1 << cdef_bits):
            r.r(4, "cdef_y_pri_strength")
            r.r(2, "cdef_y_sec_strength")
            r.r(4, "cdef_uv_pri_strength")
            r.r(2, "cdef_uv_sec_strength")
    if (not all_lossless) and seq["enable_restoration"]:
        lr_types = [r.r(2, "lr_type") for _ in range(3)]
        if any(lr_types):
            if r.r(1, "lr_unit_shift"):
                r.r(1, "lr_unit_extra_shift")
            if any(lr_types[1:]):
                r.r(1, "lr_uv_shift")
    if not coded_lossless:
        r.r(1, "tx_mode_select")
    if not intra:
        reference_select = r.r(1, "reference_select")
        allowed, _ = skip_mode_frames(seq, refs, order_hint, indices, intra, reference_select)
        if allowed:
            r.r(1, "skip_mode_present")
    if (not intra) and (not err_res) and seq["enable_warped_motion"]:
        r.r(1, "allow_warped_motion")
    r.r(1, "reduced_tx_set")
    read_global_motion(r, (not intra) and allow_hp, intra)
    read_film_grain(r, seq, show_frame, showable, frame_type)
    return {"bits": r.pos, "width": width, "height": height,
            "tile_cols": tile_cols, "tile_rows": tile_rows,
            "refresh": refresh, "frame_type": frame_type,
            "upscaled": upscaled, "render_width": render_width, "render_height": render_height,
            "order_hint": order_hint}


# ---- 八段用例 ----------------------------------------------------------------------------------

def frame(temporal_id, spatial_id, obu=OBU_FRAME_HEADER, **kwargs):
    spec = frame_params(**kwargs)
    spec["tid"] = temporal_id
    spec["sid"] = spatial_id
    spec["obu"] = obu
    return spec


def tile_fill(seed):
    """整帧 OBU 之后的一小段 tile 数据。

    只有帧头会被解析：这段字节的作用是让按基础层号解析的读法也能读完整个非压缩头（否则它就
    停在载荷末尾，看不出读错成了什么）。内容由定种线性同余算出，重跑同一份字节。
    """
    state = (0x9E3779B1 ^ (seed * 2654435761)) & 0xFFFFFFFF
    out = bytearray()
    for _ in range(40):
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        out.append((state >> 16) & 0xFF)
    return bytes(out)


CASES = [
    dict(
        name="key-framebu-s1",
        slug="framebu_s1",
        stream="td+seq(3op)+frame_obu tid=2 sid=1",
        old_error="tile group without a frame header",
        about="以整帧 OBU 收尾，非压缩头的末位决定随后的 tile 组从哪个字节开始，"
              "层号读错时 tile 组的起止接不上帧头。",
        diff="bits",
        seq=seq_params(),
        frames=[
            frame(2, 1, obu=OBU_FRAME, frame_type=KEY_FRAME, frame_size_override=1,
                  width=208, height=112, order_hint=1, base_q_idx=96,
                  lf_levels=(12, 8, 6, 4), lf_sharpness=2, cdef_bits=1,
                  cdef_y=((4, 1), (4, 1)), cdef_uv=((2, 1), (2, 1)),
                  lr_types=(1, 2, 0), tx_mode_select=1, tile_data=tile_fill(1)),
        ],
    ),
    dict(
        name="key-unaligned-s1",
        slug="unaligned_s1",
        stream="td+seq(2op)+frame_obu tid=1 sid=0",
        old_error="tile_group.byte_alignment=1",
        about="非压缩头的末位不落在字节边界上（本段核对位数不是 8 的倍数），"
              "tile 组要按字节对齐才开始。",
        diff="bits",
        seq=seq_params(ops=[dict(op) for op in OPS_TEMPORAL]),
        frames=[
            frame(1, 0, obu=OBU_FRAME, frame_type=KEY_FRAME, frame_size_override=1,
                  width=192, height=112, order_hint=2, render_different=1,
                  render_width=180, render_height=100, base_q_idx=40,
                  lf_levels=(0, 0, 0, 0), lf_sharpness=1, cdef_bits=0,
                  cdef_y=((1, 0), (1, 0)), cdef_uv=((1, 0), (1, 0)),
                  lr_types=(0, 1, 1), lr_unit_shift=0, tx_mode_select=0,
                  tile_data=tile_fill(2)),
        ],
    ),
    dict(
        name="key-seg-features",
        slug="seg_features",
        stream="td+seq(3op)+frame_header_obu tid=2 sid=1",
        old_error="frame header tail failed at feature_enabled",
        about="带分段参数，primary_ref_frame 为 7，update_map 与 update_data 由规范强制为 1，"
              "八个段各八个 feature_enabled 位加若干 feature_value。",
        diff="bits",
        seq=seq_params(),
        frames=[
            frame(2, 1, frame_type=KEY_FRAME, frame_size_override=0, order_hint=3,
                  base_q_idx=100, segmentation_enabled=1,
                  seg_features={(0, SEG_LVL_ALT_Q): 20, (2, SEG_LVL_ALT_LF_Y_V): -8,
                                (5, SEG_LVL_REF_FRAME): 3, (7, SEG_LVL_GLOBALMV): 1},
                  lf_levels=(8, 4, 2, 2), lf_sharpness=3, cdef_bits=0,
                  cdef_y=((2, 1), (2, 1)), cdef_uv=((1, 1), (1, 1)),
                  lr_types=(0, 0, 0), tx_mode_select=1),
        ],
    ),
    dict(
        name="key-film-grain",
        slug="film_grain",
        stream="td+seq(2op)+frame_header_obu tid=1 sid=0",
        old_error="frame header tail failed at point_y_value",
        about="带胶片颗粒，亮度三个点、色度各两个点，点值严格递增，后面跟 AR 系数与两组乘数。",
        diff="bits",
        seq=seq_params(ops=[dict(op) for op in OPS_TEMPORAL]),
        frames=[
            frame(1, 0, frame_type=KEY_FRAME, frame_size_override=1, width=224, height=128,
                  order_hint=0, base_q_idx=64, lf_levels=(20, 12, 8, 8), lf_sharpness=0,
                  cdef_bits=1, cdef_y=((6, 2), (6, 2)), cdef_uv=((4, 2), (4, 2)),
                  lr_types=(3, 0, 0), lr_unit_shift=1, tx_mode_select=1,
                  grain=dict(apply=1, seed=0x1234,
                             y=[(16, 40), (60, 120), (200, 90)],
                             cb=[(32, 50), (160, 110)], cr=[(48, 60), (180, 100)],
                             scaling_minus_8=1, ar_lag=1, ar_shift_minus_6=2, scale_shift=1,
                             cb_mult=0x80, cb_luma_mult=0x60, cb_offset=0x100,
                             cr_mult=0x70, cr_luma_mult=0x50, cr_offset=0x1C0,
                             ar_y=0x80, ar_cb=0x81, ar_cr=0x7F, overlap=1, clip=0)),
        ],
    ),
    dict(
        name="key-uniform-tiles",
        slug="uniform_tiles",
        stream="td+seq(3op)+frame_obu tid=2 sid=1",
        old_error="tile_size_minus_1",
        about="tile 信息取均匀间距，列 log2 为 2、行 log2 为 1，随后是 "
              "context_update_tile_id 与 tile_size_bytes_minus_1。",
        diff="tiles",
        seq=seq_params(brt_length_minus_1=7),
        frames=[
            frame(2, 1, obu=OBU_FRAME, frame_type=KEY_FRAME, frame_size_override=0,
                  order_hint=1, base_q_idx=120, tile_cols_log2=2, tile_rows_log2=1,
                  context_update_tile_id=5, tile_size_bytes_minus_1=1,
                  lf_levels=(16, 8, 8, 4), lf_sharpness=1, cdef_bits=1,
                  cdef_y=((5, 1), (5, 1)), cdef_uv=((3, 1), (3, 1)),
                  lr_types=(2, 2, 1), lr_unit_shift=0, lr_uv_shift=1, tx_mode_select=1,
                  tile_data=tile_fill(5)),
        ],
    ),
    dict(
        name="key-nonuniform-tiles",
        slug="nonuniform_tiles",
        stream="td+seq(2op)+frame_obu tid=1 sid=0",
        old_error="tile_start_and_end_present_flag=1",
        about="tile 信息取非均匀间距，三列宽 2/1/1 个超级块、两行高 2/1，"
              "每列每行的宽高各用一个 ns() 读；整帧 OBU 的 tile 组从非压缩头之后开始。",
        diff="tiles",
        seq=seq_params(ops=[dict(op) for op in OPS_TEMPORAL]),
        frames=[
            frame(1, 0, obu=OBU_FRAME, frame_type=KEY_FRAME, frame_size_override=0,
                  order_hint=2, base_q_idx=88, uniform_tiles=0,
                  col_widths=[2, 1, 1], row_heights=[2, 1],
                  context_update_tile_id=2, tile_size_bytes_minus_1=2,
                  lf_levels=(14, 10, 6, 6), lf_sharpness=2, cdef_bits=1,
                  cdef_y=((3, 2), (3, 2)), cdef_uv=((2, 1), (2, 1)),
                  lr_types=(1, 1, 1), lr_unit_shift=0, lr_uv_shift=0, tx_mode_select=0,
                  tile_data=tile_fill(6)),
        ],
    ),
    dict(
        name="inter-refresh-zero",
        slug="refresh_zero",
        stream="td+seq(3op)+key_fh+inter_fh tid=2 sid=1",
        old_error="refresh_frame_flags=0",
        about="帧间帧的 error_resilient_mode 为 1，在 refresh_frame_flags 之前先读八个 ref_order_hint，"
              "层号读错时这一整段错位。",
        diff="bits",
        seq=seq_params(),
        frames=[
            frame(0, 0, frame_type=KEY_FRAME, frame_size_override=0, order_hint=0,
                  base_q_idx=80, lf_levels=(8, 8, 4, 4), cdef_bits=1,
                  cdef_y=((4, 1), (4, 1)), cdef_uv=((2, 1), (2, 1)),
                  lr_types=(1, 2, 0), tx_mode_select=1),
            frame(2, 1, frame_type=INTER_FRAME, error_resilient=1, frame_size_override=1,
                  width=160, height=96, order_hint=5, refresh_flags=0x00,
                  ref_order_hint=(0, 1, 2, 3, 4, 5, 6, 7), ref_indices=(0, 0, 0, 0, 0, 0, 0),
                  high_precision_mv=1, filter_switchable=0, interpolation_filter=2,
                  motion_mode_switchable=1, base_q_idx=72, lf_levels=(10, 6, 4, 4),
                  lf_sharpness=1, cdef_bits=1, cdef_y=((4, 2), (4, 2)),
                  cdef_uv=((2, 2), (2, 2)), lr_types=(2, 0, 0), lr_unit_shift=1,
                  tx_mode_select=1, reduced_tx_set=1),
        ],
    ),
    dict(
        name="inter-short-refs",
        slug="short_refs",
        stream="td+seq(2op)+key_fh+inter_obu tid=1 sid=0",
        old_error="lastOrderHint=1",
        about="帧间帧的 frame_refs_short_signaling 为 1，七个参考下标由 last、gold 与各槽的 order hint "
              "推出（规范 7.8），尺寸再按 found_ref 从参考槽抄；层号读错时这几个字段全部错位。",
        diff="tiles",
        seq=seq_params(ops=[dict(op) for op in OPS_TEMPORAL]),
        frames=[
            frame(0, 0, frame_type=KEY_FRAME, frame_size_override=1, width=192, height=112,
                  order_hint=0, base_q_idx=64, lf_levels=(6, 6, 2, 2), cdef_bits=0,
                  cdef_y=((2, 1), (2, 1)), cdef_uv=((2, 1), (2, 1)),
                  lr_types=(0, 0, 0), tx_mode_select=0),
            frame(1, 0, obu=OBU_FRAME, frame_type=INTER_FRAME, error_resilient=0,
                  frame_size_override=1, short_signaling=1, last_frame_idx=0,
                  gold_frame_idx=0, primary_ref_frame=0, order_hint=4,
                  found_ref=[1, 0, 0, 0, 0, 0, 0], refresh_flags=0x03,
                  high_precision_mv=0, filter_switchable=1, base_q_idx=60,
                  lf_levels=(12, 6, 4, 4), lf_sharpness=2, cdef_bits=0,
                  cdef_y=((3, 1), (3, 1)), cdef_uv=((1, 1), (1, 1)),
                  lr_types=(1, 0, 0), lr_unit_shift=0, tx_mode_select=1,
                  tile_data=tile_fill(8)),
        ],
    ),
]

DIFF_TEXT = {"bits": "非压缩头的位数", "tiles": "tile 列数与行数"}


def check_seq(written, parsed):
    """自检：序列头读回的字段与写入的一致。"""
    checks = [
        ("max_width", written["max_width"], parsed["max_width"]),
        ("max_height", written["max_height"], parsed["max_height"]),
        ("frame_width_bits", written["width_bits"], parsed["width_bits"]),
        ("frame_height_bits", written["height_bits"], parsed["height_bits"]),
        ("buffer_removal_time_length", written["brt_length_minus_1"] + 1, parsed["brt_length"]),
        ("order_hint_bits", written["order_hint_bits"], parsed["order_hint_bits"]),
        ("enable_order_hint", written["enable_order_hint"], parsed["enable_order_hint"]),
        ("film_grain_params_present", written["film_grain_present"], parsed["film_grain_present"]),
        ("decoder_model_info_present_flag", 1, parsed["decoder_model_info_present"]),
    ]
    for name, want, got in checks:
        if want != got:
            raise SystemExit("自检失败：序列头 %s 写入 %s、读回 %s" % (name, want, got))
    if len(written["ops"]) != len(parsed["ops"]):
        raise SystemExit("自检失败：操作点个数读回的不一致")
    for index, (wo, po) in enumerate(zip(written["ops"], parsed["ops"])):
        if (wo["idc"] != po["idc"]) or (1 != po["model_present"]):
            raise SystemExit("自检失败：操作点 %d 的 idc 或解码器模型读回的不一致" % index)


def check_frame(written, parsed):
    """自检：写入器与读回器算出的宽高、tile 列行与位数一致。"""
    for name in ("bits", "width", "height", "tile_cols", "tile_rows"):
        if written[name] != parsed[name]:
            raise SystemExit("自检失败：%s 写入器算 %s、读回器算 %s"
                             % (name, written[name], parsed[name]))


def build_case(spec):
    """写出一段用例：序列头、重放帧头与目标帧头，并算出期望值与基础层号的读数。"""
    seq_payload = write_seq_header(spec["seq"])
    seq = parse_seq_header(seq_payload)
    check_seq(spec["seq"], seq)
    obus = [(OBU_SEQUENCE_HEADER, 0, 0, seq_payload)]
    refs = new_refs()
    for replay in spec["frames"][:-1]:
        written = write_frame_header(replay, seq, refs, replay["tid"], replay["sid"])
        parsed = read_frame_header(written["payload"], replay["tid"], replay["sid"], seq, refs)
        check_frame(written, parsed)
        update_refs(refs, parsed)
        obus.append((replay["obu"], replay["tid"], replay["sid"], written["payload"]))
    target = spec["frames"][-1]
    written = write_frame_header(target, seq, refs, target["tid"], target["sid"])
    parsed = read_frame_header(written["payload"], target["tid"], target["sid"], seq, refs)
    check_frame(written, parsed)
    payload = written["payload"]
    need = (parsed["bits"] + 7) // 8
    if target["obu"] == OBU_FRAME_HEADER:
        # 帧头 OBU 截到非压缩头的末字节：tile 数据不在向量里。
        if len(payload) < need:
            raise SystemExit("%s：载荷比非压缩头短" % spec["name"])
        payload = payload[:need]
    else:
        # 整帧 OBU：非压缩头按字节对齐之后就是那一小段 tile 数据。
        tile = target.get("tile_data") or b""
        if len(payload) != (need + len(tile)):
            raise SystemExit("%s：整帧 OBU 的 tile 数据不是从对齐之后开始的" % spec["name"])
    obus.append((target["obu"], target["tid"], target["sid"], payload))
    if spec["diff"] == "bits" and (parsed["bits"] % 8) == 0 and spec["name"] == "key-unaligned-s1":
        raise SystemExit("自检失败：%s 的非压缩头正好落在字节边界上" % spec["name"])
    try:
        base = read_frame_header(payload, 0, 0, seq, refs)
    except A1Err as err:
        base = err
    # 与按 OBU 层号解析的结果比：整体必须不同，且不同之处就是本段声明的那一处。
    if not isinstance(base, A1Err):
        same = ((base["bits"] == parsed["bits"]) and (base["width"] == parsed["width"]) and
                (base["height"] == parsed["height"]) and
                (base["tile_cols"] == parsed["tile_cols"]) and
                (base["tile_rows"] == parsed["tile_rows"]))
        if same:
            raise SystemExit("自检失败：%s 按基础层号解析的结果与按 OBU 层号解析的相同" % spec["name"])
        if spec["diff"] == "bits" and base["bits"] == parsed["bits"]:
            raise SystemExit("自检失败：%s 只在宽高或 tile 上不同，位数相同" % spec["name"])
        if spec["diff"] == "tiles" and \
                ((base["tile_cols"] == parsed["tile_cols"]) and
                 (base["tile_rows"] == parsed["tile_rows"])):
            raise SystemExit("自检失败：%s 的 tile 列行在两种读法下相同" % spec["name"])
    return dict(spec=spec, obus=obus, parsed=parsed, base=base)


def describe_base(base):
    if isinstance(base, A1Err):
        return "按基础层号解析时报错：%s" % base
    return ("按基础层号解析时读成 %ux%u、tile %ux%u、非压缩头 %u 位"
            % (base["width"], base["height"], base["tile_cols"], base["tile_rows"],
               base["bits"]))


OBU_TEXT = {OBU_SEQUENCE_HEADER: "序列头", OBU_FRAME_HEADER: "帧头", OBU_FRAME: "整帧",
            OBU_TEMPORAL_DELIMITER: "时间分隔符"}


def case_comment(built):
    spec = built["spec"]
    parsed = built["parsed"]
    target = spec["frames"][-1]
    layout = "、".join("%s（层号 %u/%u，%u 字节）" % (OBU_TEXT[obu], tid, sid, len(data))
                      for obu, tid, sid, data in built["obus"])
    return (
        "%s：%s\n"
        "   目标是最后一个 OBU（%s，temporal_id %u，spatial_id %u，载荷 %u 字节），之前的 OBU 依次是 %s。\n"
        "   按 OBU 层号解析：%ux%u、tile %ux%u、非压缩头 %u 位。%s，两者在%s上不同，本段核对的"
        "就是这一处。\n"
        "   旧版探针在这一类帧头上报 %s。 */\n"
        % (spec["name"], spec["about"], OBU_TEXT[target["obu"]], target["tid"], target["sid"],
           len(built["obus"][-1][3]), layout, parsed["width"], parsed["height"],
           parsed["tile_cols"], parsed["tile_rows"], parsed["bits"],
           describe_base(built["base"]), DIFF_TEXT[spec["diff"]], spec["old_error"]))


HEADER_INTRO = """/* 自制多层 AV1 码流的帧头原样字节，供 vdecprobe_test_av1.c 的 av1-layer-* 用例重放。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件由脚本生成，不手改：
 *   python -I vdecprobe_av1_layer_gen.py [-o 本文件] [--check]
 *
 * 码流与期望值都是自制的：脚本自带 AV1 位写入器，按规范 5.5 与 5.9 逐字段写出时间分隔符、
 * 序列头与帧头，每个 OBU 带扩展头的 temporal_id 与 spatial_id。没有第三方的码流字节，也没有
 * 像素读数（本组只解析帧头，不需要参照解码器）。存入向量的是 OBU 的载荷，不含 OBU 头、扩展头
 * 与 leb128 长度字段；层号记在 AV1_RAW_OBU 的 TemporalId 与 SpatialId 里，单测按它们重建 OBU。
 *
 * 序列头写两层空域、两到三个操作点，每个操作点都有解码器模型：一个 idc 为 0（含所有层），
 * 其余各只含一层（0x102 是 temporal_id 1 与 spatial_id 0，0x204 是 temporal_id 2 与
 * spatial_id 1）。于是规范 5.9.2 里某个操作点的 buffer_removal_time 是否出现在帧头里，取决于
 * 本帧头所在 OBU 的 temporal_id 与 spatial_id：目标帧头命中 idc 为 0 的那个与它自己那一个，
 * 按基础层号（都取 0，旧版探针的读法）解析只命中 idc 为 0 的那个，少读一个
 * buffer_removal_time，后面的字段整体前移。八段各对应旧版探针报错的一类帧头，见每段前的注释。
 *
 * 期望值（宽、高、tile 列数与行数、非压缩头的位数）由脚本自带的位级解析器按规范读回得出，
 * 与探针里的 C 解析是两份实现；同一份字节再按基础层号解析一次，结果必须与按层号解析的不同，
 * 且不同之处就是该段声明的那一处，否则脚本报错退出。
 *
 * 载荷：帧头 OBU 截到非压缩头的末字节；整帧 OBU 在非压缩头按字节对齐之后另带一小段 tile
 * 数据，让按基础层号解析的读法也能读完（单测只解析帧头与 tile 信息，不读 tile 数据，tile
 * 组本身不完整）。
 */

typedef struct {
  uint32_t       Type;        /* obu_type */
  uint32_t       TemporalId;  /* OBU 扩展头的 temporal_id */
  uint32_t       SpatialId;   /* OBU 扩展头的 spatial_id */
  uint32_t       Bytes;       /* 载荷字节数（不含 OBU 头、扩展头与长度字段） */
  const uint8_t *Data;
} AV1_RAW_OBU;

typedef struct {
  const char        *Name;        /* 用例名，单测里记成 av1-layer-<Name> */
  const char        *Stream;      /* 本段 OBU 的组成，失败时由单测打印 */
  const char        *OldError;    /* 旧版探针在这一类帧头上报的错 */
  const AV1_RAW_OBU *Obus;
  uint32_t           ObuCount;    /* 最后一个是目标帧头 */
  uint32_t           Width;
  uint32_t           Height;
  uint32_t           TileCols;
  uint32_t           TileRows;
  uint32_t           HeaderEndBits;
} AV1_LAYER_CASE;

"""


def render(built_cases):
    out = [HEADER_INTRO]
    for built in built_cases:
        spec = built["spec"]
        obus = built["obus"]
        out.append("/* ")
        out.append(case_comment(built))
        out.append("\n")
        for index, (obu_type, tid, sid, data) in enumerate(obus):
            out.append("static const uint8_t k_%s_%u[%u] = {\n"
                       % (spec["slug"], index, len(data)))
            for at in range(0, len(data), 16):
                out.append("  " + ",".join("0x%02x" % byte for byte in data[at:at + 16]) + ",\n")
            out.append("};\n")
        out.append("static const AV1_RAW_OBU k_%s[%u] = {\n" % (spec["slug"], len(obus)))
        for index, (obu_type, tid, sid, data) in enumerate(obus):
            out.append("  { %uu, %uu, %uu, %uu, k_%s_%u },\n"
                       % (obu_type, tid, sid, len(data), spec["slug"], index))
        out.append("};\n\n")
    out.append("static const AV1_LAYER_CASE k_av1_layer_cases[%u] = {\n" % len(built_cases))
    for built in built_cases:
        spec = built["spec"]
        parsed = built["parsed"]
        out.append('  { "%s", "%s", "%s", k_%s, %uu, %uu, %uu, %uu, %uu, %uu },\n'
                   % (spec["name"], spec["stream"], spec["old_error"], spec["slug"],
                      len(built["obus"]), parsed["width"], parsed["height"],
                      parsed["tile_cols"], parsed["tile_rows"], parsed["bits"]))
    out.append("};\n")
    return "".join(out)


def check_rendered(text, built_cases):
    """自检：生成文本里的数组与初值项数自洽（生成的东西要能过 C 编译器，这里逐项核对）。"""
    if text.count("{") != text.count("}"):
        raise SystemExit("自检失败：生成文本的大括号不配对")
    for built in built_cases:
        slug = built["spec"]["slug"]
        for index, (obu_type, tid, sid, data) in enumerate(built["obus"]):
            head = "static const uint8_t k_%s_%u[%u] = {" % (slug, index, len(data))
            if head not in text:
                raise SystemExit("自检失败：%s 的第 %u 个载荷数组没写对" % (slug, index))
        table = "static const AV1_RAW_OBU k_%s[%u] = {" % (slug, len(built["obus"]))
        if table not in text:
            raise SystemExit("自检失败：%s 的 OBU 表没写对" % slug)
        for index, (obu_type, tid, sid, data) in enumerate(built["obus"]):
            entry = "  { %uu, %uu, %uu, %uu, k_%s_%u },\n" % (obu_type, tid, sid, len(data),
                                                             slug, index)
            if entry not in text:
                raise SystemExit("自检失败：%s 的第 %u 项 OBU 初值没写对" % (slug, index))
    table = "static const AV1_LAYER_CASE k_av1_layer_cases[%u] = {" % len(built_cases)
    if table not in text:
        raise SystemExit("自检失败：用例表的项数不是 %u" % len(built_cases))
    rows = 0
    for line in text.split("\n"):
        if line.startswith('  { "') and line.endswith("},"):
            rows += 1
            if len(line.rstrip(",").split(",")) != 10:
                raise SystemExit("自检失败：用例表的一行不是十项：%s" % line)
    if rows != len(built_cases):
        raise SystemExit("自检失败：用例表写了 %u 行，应是 %u 行" % (rows, len(built_cases)))


def write_keep(built_cases, directory):
    """--keep：把每段拼成完整 OBU 的码流写出来，含时间分隔符。"""
    if not os.path.isdir(directory):
        os.makedirs(directory)
    for built in built_cases:
        stream = obu_bytes(OBU_TEMPORAL_DELIMITER, 0, 0, b"")
        for obu_type, tid, sid, data in built["obus"]:
            stream += obu_bytes(obu_type, tid, sid, data)
        path = os.path.join(directory, built["spec"]["name"] + ".obu")
        with open(path, "wb") as handle:
            handle.write(stream)


def selfcheck_obus(built_cases):
    """自检：把每段的 OBU 按头、扩展头与长度拼回去再拆开，类型、层号与载荷一致。"""
    for built in built_cases:
        for obu_type, tid, sid, data in built["obus"]:
            odd = parse_obu_stream(obu_bytes(obu_type, tid, sid, data))
            if len(odd) != 1:
                raise SystemExit("自检失败：%s 的 OBU 拼回去不是一段" % built["spec"]["name"])
            if odd[0] != (obu_type, tid, sid, data):
                raise SystemExit("自检失败：%s 的 OBU 头或长度读回的不一致"
                                 % built["spec"]["name"])


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_av1_layer_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_av1_layer_vectors.h"))
    parser.add_argument("--check", action="store_true", help="compare with the existing file")
    parser.add_argument("--ffmpeg", default=None,
                        help="unused: this group has no pixel readout, kept for the shared interface")
    parser.add_argument("--keep", default=None, help="write the assembled .obu streams here")
    args = parser.parse_args()

    built_cases = [build_case(spec) for spec in CASES]
    names = set(spec["name"] for spec in CASES)
    slugs = set(spec["slug"] for spec in CASES)
    if (len(names) != len(CASES)) or (len(slugs) != len(CASES)):
        raise SystemExit("自检失败：用例名或数组名重复")
    if len(CASES) != 8:
        raise SystemExit("自检失败：用例应是 8 段")
    selfcheck_obus(built_cases)
    if args.keep:
        write_keep(built_cases, args.keep)

    text = render(built_cases)
    check_rendered(text, built_cases)
    data = text.encode("utf-8").replace(b"\n", b"\r\n")
    total = sum(len(entry[3]) for built in built_cases for entry in built["obus"])
    summary = ("cases %u, obus %u, bytes %u, widths %s"
               % (len(built_cases), sum(len(built["obus"]) for built in built_cases), total,
                  ",".join("%ux%u" % (built["parsed"]["width"], built["parsed"]["height"])
                           for built in built_cases)))
    if args.check:
        try:
            with open(args.out, "rb") as handle:
                old = handle.read()
        except OSError:
            old = b""
        if old == data:
            print("SELFCHECK OK (%s is up to date, %s)"
                  % (os.path.basename(args.out), summary))
            return 0
        print("SELFCHECK FAIL (%s differs from the generated content)"
              % os.path.basename(args.out))
        return 1
    with open(args.out, "wb") as handle:
        handle.write(data)
    print("SELFCHECK OK (wrote %s, %s)" % (os.path.basename(args.out), summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())




