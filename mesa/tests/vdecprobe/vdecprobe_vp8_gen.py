# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_vp8_vectors.h：自制 VP8 码流的逐帧 MD5 与帧头读数，外加 RFC 6386 的四张概率表。

码流是自制的：图样由本脚本按固定算式逐样本算出（亮度渐变 + 8x8 块台阶 + 定种线性同余噪点 +
一条移动的竖条，色度两组渐变），写成 rawvideo 交本机 ffmpeg 的 libvpx 编出 18 段 IVF；每段取
全部帧、帧数据原样首尾相接。Off[i] 是第 i 帧的起点、Off[帧数] 是总长；Md5 是逐显示帧的摘要
（libvpx 的口径：I420 的 Y、U、V 三个平面逐行喂可见宽度的字节，色度宽高各取 (宽 + 1) / 2、
(高 + 1) / 2），由 ffmpeg 的 VP8 解码器解出显示帧后按同一口径算。没有第三方的码流或像素。

`k_vdv8Scan` 是每段前两帧的帧头读数，由本脚本按 RFC 6386 第 9.2～9.11、13.4、17.2 节独立解析
得出（自带布尔解码器，与探针的 C 解析是两份实现）：关键帧、版本、第一分区长度、帧头结束时已
移出的位数、布尔窗口的高 8 位与区间、分区数、y_ac_qi、环路滤波类型/级别/锐度、五个量化差值。

四张概率表（VDV8_COEFF_UPDATE_PROBS、VDV8_DEFAULT_COEFF_PROBS、VDV8_MV_UPDATE_PROBS、
VDV8_DEFAULT_MV_PROBS）是 RFC 6386 第 20 节参考解码器的表，BSD-3-Clause，已在
THIRD-PARTY-NOTICES.md 登记；本脚本不动它们，按名字从现有文件原样沿用后重写。

自检（不过就报错退出、不生成）：每段解析得通、显示的帧数与解出的帧数相同、段号与帧号自洽；
末行 `SELFCHECK OK`。

用法（ffmpeg 用 --ffmpeg 指定，缺省取 ext-src 里的 Windows x64 静态构建）：

  python -I vdecprobe_vp8_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`--check` 只比较生成的内容与现有文件，相同返回 0、不同返回 1（不写文件）。
"""

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile

# ext-src 是维护者本机放第三方参考源码与资料的目录，不随仓库发布（docs/external/ext-src.md）。根目录取
# 环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（<仓库根>\..\ext-src）。
EXT_SRC = os.environ.get("RK3588GPU_EXT_SRC") or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "ext-src"))
FFMPEG_DEFAULT = os.path.join(EXT_SRC, "ffmpeg-win64", "ffmpeg-master-latest-win64-gpl", "bin", "ffmpeg.exe")

# qmin/qmax 取 CRF 上下 8，让每段的量化与滤波读数不同；额外参数只取本机 libvpx 编码器暴露的开关。
SEGMENTS = [
    # (段名, 宽, 高, 编码帧数, CRF, 额外参数)
    ("vp8-own-001", 176, 144, 10, 32, []),
    ("vp8-own-002", 176, 144, 10, 40, []),
    ("vp8-own-003", 176, 144, 10, 24, []),
    ("vp8-own-004", 176, 144, 10, 48, []),
    ("vp8-own-005", 176, 144, 10, 32, ["-error-resilient", "partitions"]),
    ("vp8-own-006", 175, 143, 10, 36, []),
    ("vp8-own-007", 176, 144, 10, 44, ["-sharpness", "5"]),
    ("vp8-own-008", 1432, 888, 2, 50, []),
    ("vp8-own-009", 176, 144, 10, 30, ["-g", "5"]),
    ("vp8-own-010", 320, 240, 10, 36, []),
    ("vp8-own-011", 176, 144, 10, 12, []),
    ("vp8-own-012", 176, 144, 10, 46, ["-noise-sensitivity", "2"]),
    ("vp8-own-013", 176, 144, 10, 28, ["-g", "3"]),
    ("vp8-own-014", 175, 143, 10, 38, []),
    ("vp8-own-015", 320, 240, 10, 40, ["-g", "4"]),
    ("vp8-own-016", 176, 144, 10, 52, ["-auto-alt-ref", "1", "-lag-in-frames", "16"]),
    ("vp8-own-017", 176, 144, 10, 20, []),
    ("vp8-own-018", 176, 144, 10, 34, []),
]

# 四张 RFC 6386 概率表的形状（表本身不动，按名字从现有文件沿用）。
TABLES = [
    ("VDV8_COEFF_UPDATE_PROBS", 4 * 8 * 3 * 11),
    ("VDV8_DEFAULT_COEFF_PROBS", 4 * 8 * 3 * 11),
    ("VDV8_MV_UPDATE_PROBS", 2 * 19),
    ("VDV8_DEFAULT_MV_PROBS", 2 * 19),
]

# RFC 6386 的缺省概率（关键帧按它复位；帧头解析要用到）。
DEFAULT_COEFF_PROBS = None   # 从现有文件读
DEFAULT_MV_PROBS = None
COEFF_UPDATE_PROBS = None
MV_UPDATE_PROBS = None

K_YMODE = [112, 86, 140, 37]
K_UVMODE = [162, 101, 204]


def lcg(seed):
    state = seed & 0xFFFFFFFF

    def nxt():
        nonlocal state
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        return (state >> 16) & 0xFF

    return nxt


def pattern(index, width, height):
    """第 index 帧的 I420。移动竖条让帧间有可预测的运动，噪点让熵编码有内容。"""
    noise = lcg(0x51D0C0DE ^ (index * 2654435761 & 0xFFFFFFFF))
    y = bytearray(width * height)
    bar = (index * 7) % max(1, width - 16)
    for row in range(height):
        for col in range(width):
            base = 20 + ((col * 2 + row * 3) >> 2) % 180
            step = 10 if ((col >> 3) ^ (row >> 3)) & 1 else 0
            bar_add = 90 if (col >= bar and col < bar + 16) else 0
            y[row * width + col] = (base + step + bar_add + (noise() >> 3)) & 0xFF
    cw, ch = (width + 1) // 2, (height + 1) // 2
    u = bytearray(cw * ch)
    v = bytearray(cw * ch)
    for row in range(ch):
        for col in range(cw):
            u[row * cw + col] = (72 + col + (row >> 1) + (index * 3)) & 0xFF
            v[row * cw + col] = (188 - row + (col >> 1) - (index * 3)) & 0xFF
    return bytes(y) + bytes(u) + bytes(v)


def run(cmd, stdin_bytes=None):
    proc = subprocess.run(cmd, input=stdin_bytes, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        sys.stderr.write("command failed (%d): %s\n%s\n" % (proc.returncode, " ".join(cmd),
                                                            proc.stderr.decode("utf-8", "replace")))
        raise SystemExit(2)
    return proc.stdout


def encode(ffmpeg, yuv, width, height, frames, crf, extra, work, name):
    ivf = os.path.join(work, name + ".ivf")
    cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p",
           "-s", "%dx%d" % (width, height), "-r", "30", "-i", "-", "-frames:v", str(frames),
           "-c:v", "libvpx", "-pix_fmt", "yuv420p", "-b:v", "0", "-crf", str(crf),
           "-qmin", str(max(0, crf - 8)), "-qmax", str(min(63, crf + 8)), "-g", "10",
           "-deadline", "good", "-cpu-used", "4", "-threads", "1", "-auto-alt-ref", "0",
           "-lag-in-frames", "0", "-f", "ivf"]
    cmd += extra
    run(cmd + ["-y", ivf], stdin_bytes=yuv)
    with open(ivf, "rb") as fh:
        data = fh.read()
    if data[0:4] != b"DKIF":
        raise SystemExit("%s: no IVF signature" % name)
    frames_out = []
    at = 32
    while at + 12 <= len(data):
        size = struct.unpack("<I", data[at:at + 4])[0]
        at += 12
        if at + size > len(data):
            raise SystemExit("%s: frame runs past the file" % name)
        frames_out.append(data[at:at + size])
        at += size
    if len(frames_out) != frames:
        raise SystemExit("%s: %u frame(s) encoded, %u wanted" % (name, len(frames_out), frames))
    return ivf, frames_out


def decode(ffmpeg, ivf):
    return run([ffmpeg, "-hide_banner", "-loglevel", "error", "-i", ivf,
                "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"])


def i420_md5(yuv, width, height):
    """libvpx 的口径：Y 逐行 W 字节，U、V 各逐行 (W+1)/2 字节。"""
    cw, ch = (width + 1) // 2, (height + 1) // 2
    ysize = width * height
    digest = hashlib.md5()
    for row in range(height):
        digest.update(yuv[row * width:(row + 1) * width])
    for base in (ysize, ysize + cw * ch):
        for row in range(ch):
            start = base + row * cw
            digest.update(yuv[start:start + cw])
    return digest.hexdigest()


class Bool(object):
    """RFC 6386 第 7.3 节的布尔解码器（与探针的 C 实现同一算法）。"""

    def __init__(self, buf, length):
        self.buf = buf
        self.length = length
        self.pos = 4
        self.value = (self.byte(0) << 24) | (self.byte(1) << 16) | (self.byte(2) << 8) | self.byte(3)
        self.range = 255
        self.count = 8
        self.shifts = 0

    def byte(self, offset):
        return self.buf[offset] if offset < self.length else 0

    def read(self, prob):
        split = 1 + (((self.range - 1) * prob) >> 8)
        big = split << 24
        if self.value >= big:
            self.range -= split
            self.value -= big
            bit = 1
        else:
            self.range = split
            bit = 0
        while self.range < 0x80:
            self.range <<= 1
            self.value = (self.value << 1) & 0xFFFFFFFF
            self.shifts += 1
            self.count -= 1
            if self.count == 0:
                self.value |= self.byte(self.pos)
                self.pos += 1
                self.count = 8
        return bit

    def literal(self, n):
        value = 0
        for _ in range(n):
            value = (value << 1) | self.read(128)
        return value

    def maybe_signed(self, n):
        if self.read(128) == 0:
            return None
        value = self.literal(n)
        return -value if self.read(128) else value


def parse_header(payload, state):
    """独立解析一帧的帧头（RFC 6386 第 9.2～9.11、13.4、17.2 节）。返回帧头读数与更新后的状态。"""
    if len(payload) < 3:
        raise SystemExit("frame shorter than the 3-byte tag")
    tag = payload[0] | (payload[1] << 8) | (payload[2] << 16)
    key = (tag & 1) == 0
    version = (tag >> 1) & 7
    show = bool((tag >> 4) & 1)
    first_size = tag >> 5
    offset = 10 if key else 3
    if version > 3:
        raise SystemExit("frame tag version %u" % version)
    if key:
        if payload[3:6] != b"\x9d\x01\x2a":
            raise SystemExit("key frame without the start code")
    elif not state["have_key"]:
        raise SystemExit("inter frame before any key frame")
    if first_size == 0 or offset + first_size > len(payload):
        raise SystemExit("first partition size does not fit the frame")
    b = Bool(payload[offset:offset + first_size], first_size)
    if key:
        b.literal(1)                       # color_space
        state["clamp"] = b.literal(1)
        state["seg_enabled"] = 0
        state["seg_abs"] = 0
        state["seg_quant"] = [0] * 4
        state["seg_lf"] = [0] * 4
    state["seg_enabled"] = b.literal(1)
    if state["seg_enabled"]:
        update_map = b.literal(1)
        update_data = b.literal(1)
        if update_data:
            state["seg_abs"] = b.literal(1)
            state["seg_quant"] = [b.maybe_signed(7) or 0 for _ in range(4)]
            state["seg_lf"] = [b.maybe_signed(6) or 0 for _ in range(4)]
        if update_map:
            for _ in range(3):
                if b.literal(1):
                    b.literal(8)
    filter_type = b.literal(1)
    filter_level = b.literal(6)
    sharpness = b.literal(3)
    lf_delta_enabled = b.literal(1)
    if lf_delta_enabled:
        if b.literal(1):
            for index in range(8):
                value = b.maybe_signed(6)
                if value is not None:
                    if index < 4:
                        state["ref_delta"][index] = value
                    else:
                        state["mode_delta"][index - 4] = value
    log2_parts = b.literal(2)
    if offset + first_size + 3 * ((1 << log2_parts) - 1) > len(payload):
        raise SystemExit("partition size table runs past the frame")
    y_ac_qi = b.literal(7)
    dq = [b.maybe_signed(4) or 0 for _ in range(5)]
    if key:
        refresh_golden = refresh_alt = refresh_last = 1
        refresh_entropy = b.literal(1)
    else:
        refresh_golden = b.literal(1)
        refresh_alt = b.literal(1)
        if not refresh_golden:
            b.literal(2)
        if not refresh_alt:
            b.literal(2)
        b.literal(1)                       # sign_bias_golden
        b.literal(1)                       # sign_bias_alternate
        refresh_entropy = b.literal(1)
        refresh_last = b.literal(1)
    if key:
        state["coeff"] = [row[:] for row in DEFAULT_COEFF_PROBS_T]
        state["mv"] = [row[:] for row in DEFAULT_MV_PROBS_T]
        state["ymode"] = list(K_YMODE)
        state["uvmode"] = list(K_UVMODE)
    for i in range(4):
        for j in range(8):
            for k in range(3):
                for l in range(11):
                    if b.read(COEFF_UPDATE_PROBS_T[i][j][k][l]):
                        state["coeff"][i][j][k][l] = b.literal(8)
    if b.literal(1):
        b.literal(8)                       # prob_skip_false
    if not key:
        b.literal(8)                       # prob_intra
        b.literal(8)                       # prob_last
        b.literal(8)                       # prob_golden
        if b.literal(1):
            for i in range(4):
                state["ymode"][i] = b.literal(8)
        if b.literal(1):
            for i in range(3):
                state["uvmode"][i] = b.literal(8)
        for i in range(2):
            for j in range(19):
                if b.read(MV_UPDATE_PROBS_T[i][j]):
                    value = b.literal(7)
                    state["mv"][i][j] = (value << 1) if value else 1
    if key:
        state["have_key"] = True
    return {
        "Key": 1 if key else 0,
        "Ver": version,
        "Show": 1 if show else 0,
        "Fps": first_size,
        "Bits": b.shifts,
        "Value": (b.value >> 24) & 0xFF,
        "Range": b.range & 0xFF,
        "Parts": 1 << log2_parts,
        "YAc": y_ac_qi,
        "Lvl": filter_level,
        "Type": filter_type,
        "Sharp": sharpness,
        "Qd": dq,
    }


def new_state():
    return {
        "clamp": 0, "seg_enabled": 0, "seg_abs": 0, "seg_quant": [0] * 4, "seg_lf": [0] * 4,
        "ref_delta": [0] * 4, "mode_delta": [0] * 4, "have_key": False,
        "coeff": None, "mv": None, "ymode": list(K_YMODE), "uvmode": list(K_UVMODE),
    }


def table_block(text, name):
    """从现有文件里按名字取出一段数组的原文（含 static 行到 }; 行）。"""
    start = text.index("static const uint8_t %s[" % name)
    end = text.index("};", start) + 3
    return text[start:end]


def table_values(block):
    body = block[block.index("{") + 1:block.rindex("}")]
    digits = []
    token = ""
    for ch in body:
        if ch.isdigit():
            token += ch
        elif token:
            digits.append(int(token))
            token = ""
    if token:
        digits.append(int(token))
    return digits


def load_tables(path):
    global COEFF_UPDATE_PROBS_T, DEFAULT_COEFF_PROBS_T, MV_UPDATE_PROBS_T, DEFAULT_MV_PROBS_T
    raw = open(path, encoding="utf-8", newline="").read()
    text = raw.replace(chr(13) + chr(10), chr(10)).replace(chr(13), chr(10))
    blocks = {}
    values = {}
    for name, count in TABLES:
        blocks[name] = table_block(text, name)
        vals = table_values(blocks[name])
        if len(vals) != count:
            raise SystemExit("%s: %u value(s), %u wanted" % (name, len(vals), count))
        values[name] = vals

    def reshape4(flat):
        at = 0
        out = []
        for _ in range(4):
            b = []
            for _ in range(8):
                c = []
                for _ in range(3):
                    c.append(flat[at:at + 11])
                    at += 11
                b.append(c)
            out.append(b)
        return out

    def reshape2(flat):
        return [flat[0:19], flat[19:38]]

    COEFF_UPDATE_PROBS_T = reshape4(values["VDV8_COEFF_UPDATE_PROBS"])
    DEFAULT_COEFF_PROBS_T = reshape4(values["VDV8_DEFAULT_COEFF_PROBS"])
    MV_UPDATE_PROBS_T = reshape2(values["VDV8_MV_UPDATE_PROBS"])
    DEFAULT_MV_PROBS_T = reshape2(values["VDV8_DEFAULT_MV_PROBS"])
    return blocks


# 段号 -> 该段要隐藏的帧号（只清 show_frame 位：非压缩帧头里 key_frame、version、show_frame 都是定长字段，
# 置 0 不影响后面的 first_part_size 与各字段）。
HIDDEN = {18: 5}


def hide_frame(payload):
    out = bytearray(payload)
    out[0] &= 0xEF   # bit4：show_frame
    return bytes(out)


def rewrite_ivf(work, name, width, height, payloads):
    """按改过的帧重写一份 IVF，供 ffmpeg 解出显示帧。"""
    path = os.path.join(work, name + "-hidden.ivf")
    head = struct.pack("<4sHH4sHHIIII", b"DKIF", 0, 32, b"VP80", width, height, 30, 1, len(payloads), 0)
    body = bytearray()
    # 时间戳按 1/30 秒递增：同一时间戳的帧会被 ffmpeg 当成重复帧丢掉。
    for index, payload in enumerate(payloads):
        body += struct.pack("<I", len(payload)) + struct.pack("<Q", index) + payload
    with open(path, "wb") as fh:
        fh.write(head + bytes(body))
    return path


def build(ffmpeg, work):
    segments = []
    scan = []
    for seg_no, (name, width, height, frames, crf, extra) in enumerate(SEGMENTS, start=1):
        yuv = b"".join(pattern(index, width, height) for index in range(frames))
        ivf, payloads = encode(ffmpeg, yuv, width, height, frames, crf, extra, work, name)
        hidden = HIDDEN.get(seg_no)
        if hidden is not None:
            if hidden >= len(payloads):
                raise SystemExit("%s: no frame %u to hide" % (name, hidden))
            payloads[hidden] = hide_frame(payloads[hidden])
            ivf = rewrite_ivf(work, name, width, height, payloads)
        shown = decode(ffmpeg, ivf)
        cw, ch = (width + 1) // 2, (height + 1) // 2
        stride = width * height + 2 * cw * ch
        if len(shown) % stride:
            raise SystemExit("%s: decoded %u byte(s), not a whole number of frames" % (name, len(shown)))
        shown_frames = len(shown) // stride
        if shown_frames != len(payloads):
            raise SystemExit("%s: %u decoded frame(s) from %u payload(s)"
                             % (name, shown_frames, len(payloads)))
        # 帧头的 show_frame 由本脚本解析，显示帧才进 Md5（ffmpeg 把隐藏帧也解出来，不能按输出计数）。
        state = new_state()
        rows = [parse_header(payload, state) for payload in payloads]
        md5 = [i420_md5(shown[index * stride:(index + 1) * stride], width, height)
               for index, row in enumerate(rows) if row["Show"]]
        offs = [0]
        for payload in payloads:
            offs.append(offs[-1] + len(payload))
        for index in (0, 1):
            if index >= len(payloads):
                raise SystemExit("%s: no frame %u for the header scan" % (name, index))
            row = rows[index]
            row["Seg"] = seg_no
            row["Frame"] = index
            scan.append(row)
        segments.append({
            "name": name, "w": width, "h": height, "frames": len(payloads),
            "data": b"".join(payloads), "offs": offs, "md5": md5,
        })
    return segments, scan


def render(segments, scan, blocks):
    out = []
    out.append("""/*
 * vdecprobe_vp8_vectors.h：VP8 一组的内置向量与 RFC 6386 的四张概率表。
 *
 * SPDX-License-Identifier: MIT AND BSD-3-Clause
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 * 码流与像素：本文件的自制码流（Copyright (c) 2026 Meari，MIT）。
 * 四张概率表：RFC 6386 第 20 节参考解码器的表，Copyright (c) 2010, 2011, Google Inc.，
 * BSD-3-Clause（见 THIRD-PARTY-NOTICES.md）。
 *
 * 本文件由脚本生成，不手改：
 *   python -I vdecprobe_vp8_gen.py [-o 本文件] [--check]
 * 图样由脚本按固定算式算出，交本机 ffmpeg 的 libvpx 编出 18 段（每段 10 帧，1432x888 的一段 2
 * 帧），帧数据原样首尾相接。脚本入库，末行 SELFCHECK OK；--check 只比较不写文件。
 *
 * 概率表：RFC 6386 第 20 节参考解码器源码里的 k_coeff_entropy_update_probs、k_default_coeff_probs、
 * k_mv_entropy_update_probs 与 k_default_mv_probs，按 [4][8][3][11] 与 [2][19] 的次序原样展开；
 * 系数概率的更新概率与寄存器库的 vcodec_vp8_coeff_update_probs 是同一张表（-vp8 组开头逐字节核对）。
 *
 * 向量：每段帧数据首尾相接；Off[i] 是第 i 帧的起点，Off[帧数] 是总长。Md5 是逐显示帧的摘要
 * （libvpx 的口径：I420 的 Y、U、V 三个平面逐行喂可见宽度的字节，色度宽高为 (宽 + 1) / 2、
 * (高 + 1) / 2），由 ffmpeg 的 VP8 解码器解出显示帧后按同一口径算。018 的第 5 帧把非压缩帧头里的
 * show_frame 位清 0（隐藏帧，帧数据其余字节不动），该段的 Md5 比 FrameCount 少一项。
 * 每段前两帧的帧头读数表 k_vdv8Scan 也在生成物的范围：脚本按 RFC 6386 独立解析（自带布尔解码器，
 * 与探针的 C 解析是两份实现），换向量时一并重算并重写。
 */
""")
    out.append("\n#ifndef VDECPROBE_VP8_VECTORS_H\n#define VDECPROBE_VP8_VECTORS_H\n\n#include <stdint.h>\n\n")
    for name, _ in TABLES:
        out.append(blocks[name].replace("\r\n", "\n") + "\n\n")
    out.append("""
/* 一段内置向量：Name 是段名，Width、Height 取 IVF 头；Data 是前 FrameCount 帧首尾相接，
   Off 有 FrameCount + 1 项；Md5 是前 FrameCount 帧里显示帧的 MD5（32 个小写十六进制字符），共 Md5Count 个。 */
typedef struct {
  const char          *Name;
  uint32_t             Width;
  uint32_t             Height;
  uint32_t             FrameCount;
  const uint8_t       *Data;
  const uint32_t      *Off;
  const char *const   *Md5;
  uint32_t             Md5Count;
} VDV8_SEGMENT;

/* 每段前两帧的帧头读数（本脚本按 RFC 6386 逐段解析得出，与探针里的 C 解析是两份实现）。段号 1～18、
   帧号、关键帧、版本、第一分区长度、帧头结束时已移出的位数、窗口高 8 位、区间、DCT 分区数、y_ac_qi、
   滤波级别、滤波类型、锐度、五个量化差值（y1dc、y2dc、y2ac、uvdc、uvac）。 */
typedef struct {
  uint32_t Seg, Frame, Key, Ver, Fps, Bits, Value, Range, Parts, YAc, Lvl, Type, Sharp;
  int32_t  Qd[5];
} VDV8_SCAN_ROW;

""")
    for seg in segments:
        out.append("/* %s：%ux%u，%u 帧（%u 显示帧），%u 字节。 */\n"
                   % (seg["name"], seg["w"], seg["h"], seg["frames"], len(seg["md5"]), len(seg["data"])))
        out.append("static const uint8_t %s_data[] = {\n" % seg["name"].replace("-", "_"))
        data = seg["data"]
        for at in range(0, len(data), 16):
            out.append("  " + " ".join("0x%02X," % b for b in data[at:at + 16]) + "\n")
        out.append("};\n")
        out.append("static const uint32_t %s_off[%u] = { %s };\n"
                   % (seg["name"].replace("-", "_"), len(seg["offs"]),
                      ", ".join(str(v) for v in seg["offs"])))
        out.append("static const char *const %s_md5[%u] = {\n" % (seg["name"].replace("-", "_"), len(seg["md5"])))
        for value in seg["md5"]:
            out.append('  "%s",\n' % value)
        out.append("};\n\n")
    out.append("#define VDV8_SEGMENT_COUNT %uu\n" % len(segments))
    out.append("static const VDV8_SEGMENT k_vdv8_segments[VDV8_SEGMENT_COUNT] = {\n")
    for seg in segments:
        out.append('  { "%s", %uu, %uu, %uu, %s_data, %s_off, %s_md5, %uu },\n'
                   % (seg["name"], seg["w"], seg["h"], seg["frames"],
                      seg["name"].replace("-", "_"), seg["name"].replace("-", "_"),
                      seg["name"].replace("-", "_"), len(seg["md5"])))
    out.append("};\n\n")
    out.append("#define VDV8_SCAN_COUNT %uu\n" % len(scan))
    out.append("static const VDV8_SCAN_ROW k_vdv8Scan[VDV8_SCAN_COUNT] = {\n")
    for row in scan:
        out.append("  { %2u, %u, %u, %u, %5u, %6u, 0x%02X, 0x%02X, %u, %3u, %2u, %u, %u, "
                   "{ %d, %d, %d, %d, %d } },\n"
                   % (row["Seg"], row["Frame"], row["Key"], row["Ver"], row["Fps"], row["Bits"],
                      row["Value"], row["Range"], row["Parts"], row["YAc"], row["Lvl"], row["Type"],
                      row["Sharp"], row["Qd"][0], row["Qd"][1], row["Qd"][2], row["Qd"][3],
                      row["Qd"][4]))
    out.append("};\n\n#endif /* VDECPROBE_VP8_VECTORS_H */\n")
    return "".join(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_vp8_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_vp8_vectors.h"))
    parser.add_argument("--tables", default=os.path.join(here, "vdecprobe_vp8_vectors.h"),
                        help="file the RFC 6386 tables are taken from (the current header)")
    parser.add_argument("--check", action="store_true")
    parser.add_argument("--ffmpeg", default=None)
    parser.add_argument("--keep", default=None)
    args = parser.parse_args()

    ffmpeg = args.ffmpeg or (FFMPEG_DEFAULT if os.path.exists(FFMPEG_DEFAULT) else "ffmpeg")
    blocks = load_tables(args.tables)
    work = args.keep or tempfile.mkdtemp(prefix="vdecprobe-vp8-")
    if not os.path.isdir(work):
        os.makedirs(work)
    segments, scan = build(ffmpeg, work)
    text = render(segments, scan, blocks)
    data = text.encode("utf-8").replace(b"\n", b"\r\n")

    frames = sum(seg["frames"] for seg in segments)
    shown = sum(len(seg["md5"]) for seg in segments)
    summary = ("segments %u, frames %u, shown %u, scan rows %u, bytes %u"
               % (len(segments), frames, shown, len(scan), sum(len(seg["data"]) for seg in segments)))
    if args.check:
        try:
            old = open(args.out, "rb").read()
        except OSError:
            old = b""
        if old == data:
            print("SELFCHECK OK (%s is up to date, %s)" % (os.path.basename(args.out), summary))
            return 0
        print("SELFCHECK FAIL (%s differs from the generated content)" % os.path.basename(args.out))
        return 1
    open(args.out, "wb").write(data)
    print("SELFCHECK OK (wrote %s, %s)" % (os.path.basename(args.out), summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
