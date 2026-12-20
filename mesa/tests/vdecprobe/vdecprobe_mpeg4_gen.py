# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_mpeg4_vectors.h：两段自制 MPEG-4 Part 2 基本流的逐 VOP 表与逐帧读数。

码流是自制的：图样由本脚本按固定算式逐样本算出（亮度渐变 + 8x8 块台阶 + 定种线性同余的噪点
+ 一条移动的竖条，色度两组渐变），写成 rawvideo 交本机 ffmpeg 的 mpeg4 编码器（恒定 qscale、
单线程、bitexact 因而没有用户数据），编出两条基本流：

- mpeg4-demo   320x240，5 帧每秒编 4 帧、不启用 B、-ps 2048：rtp_mode 因此打开，VOL 写
               resync_marker_disable = 0，编出的 VOP 里约每 2 KB 一个视频包。VOP 是 I、P、P、P；
               vop_time_increment_resolution 按帧率取 5（时间增量应占 3 位）。
- mpeg4-packed 544x352，30000/1001 帧每秒编 12 帧、-bf 2：Advanced Simple 的 VOL（vo_verid 5、
               res 30000），解码次序是 I P B B P B B P B B P B。

编码器给不了的两处属性由本脚本改自己的码流（改完的码流照样能解，自检用参照解码器核对）：

- demo 段留着头部怪例：VOL 说时间增量占 3 位，本脚本把每个 VOP 头里的时间增量加宽到 15 位
  （值不变、高 12 位补 0），宏块数据整体后移 12 位。后移会让视频包不再落在字节边界上，而参照
  解码器按 resync marker 的对齐查前缀表，所以每个视频包前的 stuffing 要按新的偏移重算，VOP
  末尾也按 MPEG-4 的 stuffing 补齐字节。主机侧照参照解码器的做法，在时间增量之后的标记位不是
  1 时按码流重新推出位数并沿用。
- packed 段：编码器启用 B 时把 VOL 的 low_delay 写 0，本脚本改成 1，参照解码器因此逐帧立刻
  出帧，CRC 与块样本和的次序就是解码次序（与 vdecprobe_mpeg2_vectors.h 的口径一致）；另在每组
  两个 B 之后、下一个 P 之前插入一个自制的 N-VOP（vop_coded = 0，7 字节，时间增量与它前面那个
  锚帧相同），它不起作业、不出帧。

期望值：

- 逐 VOP 表（类型、vop_coded、是否跳过、三个表面号、TRB/TRD、宏块数据起点、偏移与字节数、
  N-VOP 的内容等于哪个输出帧号、PicOut）由本脚本位级解析码流后按 vdecprobe_mpeg4.h 的
  Vlm4Next/Vlm4Vop 同一套规则算出——自带位解析器，与探针的 C 实现是两份实现。
- VOL 与 VOP 头的字段期望同理，也是这份解析算出来的。
- 逐帧的 CRC32（NV12 可见区）与块样本和取自参照解码器：ffmpeg 的 mpeg4 解码器按原样输入、
  逐帧不丢不重（-fps_mode passthrough）、单线程（这份构建的解码器多线程时同一输入两次输出不同）
  解出 yuv420p 后按 vdecprobe_mpeg2.h 的 VlmViewCrc 与 VlmBlockSum 的口径算。

自检（不过就报错退出、不生成）：两段的 VOP 类型串与预期一致、改动的位解回来与改前一致、
视频包仍落在字节边界上、参照解码器不报损坏的宏块且它报的逐帧类型与帧数与解析器的跳过与出帧
决定一致、packed 段 low_delay 两种取值解出的帧逐帧相同（只是按显示次序重排）、CRC32 与 C 侧
同一个算法。末行 `SELFCHECK OK`。

用法（ffmpeg 用 --ffmpeg 指定，缺省取 ext-src 里的 Windows x64 静态构建）：

  python -I vdecprobe_mpeg4_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`--check` 只比较生成的内容与现有文件，相同返回 0、不同返回 1（不写文件）。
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

# 表面号池与"没有这个参考"：与 vdecprobe_mpeg2.h 的 VLM_SURFACES、VLM_NOREF 同值。
SURFACES = 4
NOREF = 0xFFFF

# (段名, 宽, 高, 编码帧数, 帧率, qscale, 编码器额外参数, 期望的 VOP 类型串)
# 类型串按解码次序，N-VOP 是 vop_coding_type 为 P 的不编码 VOP，所以 packed 段每组的两个 B
# 之后跟着两个 P（前一个是不编码的 N-VOP）。
SEGMENTS = [
    ("mpeg4-demo", 320, 240, 4, "5", 8, ["-g", "4", "-bf", "0", "-ps", "2048", "-level", "1"],
     "IPPP"),
    ("mpeg4-packed", 544, 352, 12, "30000/1001", 12,
     ["-g", "12", "-bf", "2", "-level", "5"], "IPBBPPBBPPBBPPB"),
]


def lcg(seed):
    """定种线性同余：样本只由种子与次序决定，重跑同一份字节。"""
    state = seed & 0xFFFFFFFF

    def nxt():
        nonlocal state
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        return (state >> 16) & 0xFF

    return nxt


def pattern(index, width, height):
    """第 index 帧的 I420：渐变 + 块台阶 + 噪点 + 一条移动的竖条，色度两组渐变。"""
    noise = lcg(0x4D503447 ^ (index * 2654435761 & 0xFFFFFFFF))
    y = bytearray(width * height)
    bar = (index * 9) % max(1, width - 24)
    for row in range(height):
        for col in range(width):
            base = 20 + ((col * 2 + row * 3) >> 2) % 180
            step = 10 if ((col >> 3) ^ (row >> 3)) & 1 else 0
            bar_add = 90 if (bar <= col < bar + 24) else 0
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


# ---------------------------------------------------------------- 编码


def encode(ffmpeg, path, width, height, frames, rate, qscale, extra):
    """把自制图样编成基本流。恒定 qscale、单线程、bitexact：同一份输入重跑同一份字节。"""
    yuv = b"".join(pattern(index, width, height) for index in range(frames))
    cmd = [ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p",
           "-s", "%dx%d" % (width, height), "-r", rate, "-i", "-", "-frames:v", str(frames),
           "-c:v", "mpeg4", "-pix_fmt", "yuv420p", "-qscale:v", str(qscale), "-threads", "1",
           "-flags:v", "+bitexact", "-f", "m4v"] + extra + ["-y", path]
    run(cmd, stdin_bytes=yuv)
    with open(path, "rb") as fh:
        return fh.read()


# ---------------------------------------------------------------- 位解析


class Bits(object):
    """大端位读取器（越界读 0），位置可以回看，与探针 VLM_BITS 的取法相同。"""

    def __init__(self, data, bit=0):
        self.data = data
        self.bit = bit

    def _at(self, index):
        return (self.data[index >> 3] >> (7 - (index & 7))) & 1 if (index >> 3) < len(self.data) else 0

    def peek(self, count):
        value = 0
        for i in range(count):
            value = (value << 1) | self._at(self.bit + i)
        return value

    def bits(self, count):
        value = self.peek(count)
        self.bit += count
        return value

    def skip(self, count):
        self.bit += count


class BitsOut(object):
    """大端位写入器。"""

    def __init__(self):
        self.bits = []

    def put(self, count, value):
        for i in range(count - 1, -1, -1):
            self.bits.append((value >> i) & 1)

    def copy(self, data, start, end):
        for b in range(start, end):
            self.bits.append((data[b >> 3] >> (7 - (b & 7))) & 1 if (b >> 3) < len(data) else 0)

    def stuff(self):
        """MPEG-4 的 stuffing：位数补齐到字节，先一个 0 再若干个 1（末位是 1，不会凑出起始码）。"""
        pad = (-len(self.bits)) & 7
        if pad:
            self.put(1, 0)
        if pad > 1:
            self.put(pad - 1, (1 << (pad - 1)) - 1)

    def bytes(self):
        out = bytearray((len(self.bits) + 7) // 8)
        for i, bit in enumerate(self.bits):
            if bit:
                out[i >> 3] |= 0x80 >> (i & 7)
        return bytes(out)


def time_bits(res):
    """时间增量的位数：av_log2(res − 1) + 1，res 为 1 时取 1 位（与探针 Vlm4TimeBits 同）。"""
    value = (res - 1) if res > 1 else 0
    count = 0
    while value:
        count += 1
        value >>= 1
    return count or 1


def find_starts(data):
    """逐字节找 00 00 01 起始码（与探针 VlmNextStart 同），回 (偏移, 起始码最后一个字节)。"""
    out = []
    at = 0
    while at + 3 < len(data):
        if data[at] == 0 and data[at + 1] == 0 and data[at + 2] == 1:
            out.append((at, data[at + 3]))
            at += 3
        else:
            at += 1
    return out


def parse_vol(data, at):
    """VOL 头（ISO/IEC 14496-2 第 6.2.3 节），只取本脚本与探针都要的字段。"""
    b = Bits(data, (at + 4) * 8)
    vol = {"off": at}
    b.skip(1)                                   # random_accessible_vol
    vol["vo_type"] = b.bits(8)
    if b.bits(1):                               # is_object_layer_identifier
        vol["verid"] = b.bits(4)
        b.skip(3)                               # video_object_layer_priority
    else:
        vol["verid"] = 1
    if b.bits(4) == 15:                         # aspect_ratio_info = extended_PAR
        b.skip(16)
    vol["low_delay"] = 1                        # 没有 vol_control_parameters 时的缺省（参照解码器同）
    vol["low_delay_bit"] = None
    if b.bits(1):                               # vol_control_parameters
        b.skip(2)                               # chroma_format
        vol["low_delay_bit"] = b.bit
        vol["low_delay"] = b.bits(1)
        if b.bits(1):                           # vbv_parameters
            for width in (15, 1, 15, 1, 15, 1, 3, 11, 1, 15, 1):
                b.skip(width)
    vol["shape"] = b.bits(2)
    b.skip(1)                                   # marker_bit
    vol["res"] = b.bits(16)
    b.skip(1)
    if b.bits(1):                               # fixed_vop_rate
        b.skip(time_bits(vol["res"]))
    b.skip(1)
    vol["width"] = b.bits(13)
    b.skip(1)
    vol["height"] = b.bits(13)
    b.skip(1)
    vol["interlaced"] = b.bits(1)
    b.skip(1)                                   # obmc_disable
    vol["sprite"] = b.bits(1 if vol["verid"] == 1 else 2)
    vol["not8"] = b.bits(1)
    vol["quant_type"] = b.bits(1)
    vol["q_intra"] = None
    vol["q_inter"] = None
    if vol["quant_type"]:
        for shape in (0, 1):
            matrix = None
            if b.bits(1):
                matrix = [0] * 64
                last = 0
                index = 0
                while index < 64:
                    value = b.bits(8)
                    if value == 0:
                        break
                    last = value
                    matrix[index] = value
                    index += 1
                for fill in range(index, 64):
                    matrix[fill] = last
            if shape == 0:
                vol["q_intra"] = matrix
            else:
                vol["q_inter"] = matrix
    if vol["verid"] != 1:
        vol["quarter"] = b.bits(1)
    else:
        vol["quarter"] = 0
    vol["complexity"] = b.bits(1)
    vol["resync_disable"] = b.bits(1)
    vol["data_part"] = b.bits(1)
    vol["rvlc"] = b.bits(1) if vol["data_part"] else 0
    if vol["verid"] != 1:
        vol["newpred"] = b.bits(1)
        vol["redres"] = b.bits(1)
    else:
        vol["newpred"] = 0
        vol["redres"] = 0
    vol["scalability"] = b.bits(1)
    vol["end_bit"] = b.bit - at * 8
    return vol


def parse_vop(data, at, end, vol, tib):
    """VOP 头（第 6.2.5 节）到宏块数据之前。tib 是之前沿用的时间增量位数，回读出的位数。"""
    b = Bits(data, (at + 4) * 8)
    vop = {"off": at, "end": end, "bytes": end - at}
    vop["type"] = b.bits(2)
    incr = 0
    while b.bits(1) != 0 and incr < 64:          # modulo_time_base
        incr += 1
    vop["mtime"] = incr
    b.skip(1)                                   # marker_bit
    derived = tib
    if (b.peek(tib + 1) & 1) == 0:              # 时间增量之后的标记位不是 1：按码流重新推出位数
        for width in range(1, 16):
            if vop["type"] == 1:
                if (b.peek(width + 6) & 0x37) == 0x30:
                    break
            elif (b.peek(width + 5) & 0x1F) == 0x18:
                break
        derived = width
    vop["tib_vol"] = tib
    vop["tib_used"] = derived
    vop["ti_bit"] = b.bit - at * 8
    vop["ti_width"] = derived
    vop["ti"] = b.bits(derived)
    b.skip(1)                                   # marker_bit
    vop["coded_bit"] = b.bit - at * 8
    vop["coded"] = b.bits(1)
    vop["quant"] = 0
    vop["dc_thr"] = 0
    vop["rounding"] = 0
    vop["fcode_f"] = 1
    vop["fcode_b"] = 1
    vop["mb_bit"] = 0
    if vop["coded"]:
        if vop["type"] == 1:
            vop["rounding"] = b.bits(1)
        if vol["redres"] and vop["type"] <= 1:
            b.skip(1)                           # vop_reduced_resolution
        vop["dc_thr"] = b.bits(3)
        if vol["interlaced"]:
            b.skip(2)                           # top_field_first、alternate_vertical_scan_flag
        vop["quant"] = b.bits(5)
        if vop["type"] != 0:
            vop["fcode_f"] = b.bits(3)
        if vop["type"] == 2:
            vop["fcode_b"] = b.bits(3)
        vop["mb_bit"] = b.bit - at * 8
    return vop


def parse_es(data):
    """一遍走完起始码：VOS 的 profile_and_level_indication、VOL、GOV 的 time_code 与逐 VOP 的头。"""
    codes = find_starts(data)
    pli = 0
    gop_time_base = 0
    vol = None
    tib = 0
    vops = []
    for index, (at, code) in enumerate(codes):
        if code == 0xB0:
            pli = data[at + 4] if at + 4 < len(data) else 0
        elif 0x20 <= code <= 0x2F:
            vol = parse_vol(data, at)
            tib = time_bits(vol["res"])
        elif code == 0xB3:
            b = Bits(data, (at + 4) * 8)
            if b.peek(23) != 0:
                hours = b.bits(5)
                minutes = b.bits(6)
                b.skip(1)
                seconds = b.bits(6)
                gop_time_base = seconds + 60 * (minutes + 60 * hours)
        elif code == 0xB6:
            if vol is None:
                raise SystemExit("a VOP at byte %u comes before any VOL" % at)
            end = len(data)
            for at2, _ in codes[index + 1:]:
                end = at2
                break
            vop = parse_vop(data, at, end, vol, tib)
            tib = vop["tib_used"]
            vops.append(vop)
    if vol is None:
        raise SystemExit("no VOL start code")
    if not vops:
        raise SystemExit("no VOP start code")
    return {"limits": {"pli": pli, "time_base": gop_time_base}, "vol": vol, "vops": vops,
            "tib": tib}


# ---------------------------------------------------------------- 改自己的码流


def resync_marks(raw, vop):
    """VOP 体里每个视频包的 resync marker：回 (stuffing 起点, stuffing 位数, marker 起点)。

    编码器在每个视频包前写 MPEG-4 的 stuffing（一个 0 加若干个 1），让 16 个 0 加一个 1 的
    resync marker 落在字节边界上；参照解码器按「当前位置 mod 8」查前缀表，所以这个对齐要留住。
    """
    base = vop["off"] * 8
    total = vop["bytes"] * 8

    def bit(index):
        return (raw[(base + index) >> 3] >> (7 - ((base + index) & 7))) & 1

    marks = []
    zeros = 0
    for index in range(vop["mb_bit"], total):
        if bit(index) == 0:
            zeros += 1
            continue
        if 16 <= zeros <= 17:
            start = index - 16
            ones = 0
            if zeros == 16:
                probe = start - 1
                while probe >= 0 and bit(probe) == 1:
                    ones += 1
                    probe -= 1
            if start % 8 == 0:
                marks.append((start - ones - 1, ones + 1, start))
        zeros = 0
    return marks


def widen_vop(raw, vop, width):
    """把一个 VOP 的时间增量加宽到 width 位（值不变），并把其后的视频包重新对齐到字节边界。"""
    base = vop["off"] * 8
    end = base + vop["bytes"] * 8
    out = BitsOut()
    out.copy(raw, base, base + vop["ti_bit"])
    out.put(width, vop["ti"])
    at = base + vop["ti_bit"] + vop["ti_width"]
    delta = (width - vop["ti_width"]) % 8
    for stuff_start, stuff_len, mark_start in resync_marks(raw, vop):
        out.copy(raw, at, base + stuff_start)
        keep = (stuff_len - delta) % 8 or 8
        out.put(1, 0)
        if keep > 1:
            out.put(keep - 1, (1 << (keep - 1)) - 1)
        delta = 0
        at = base + mark_start
    out.copy(raw, at, end)
    out.stuff()
    return out.bytes()


def widen_time_increments(raw, parsed, width):
    """逐 VOP 加宽时间增量（见 widen_vop），VOP 之外的字节原样留着。"""
    out = bytearray()
    pos = 0
    for vop in parsed["vops"]:
        out += raw[pos:vop["off"]]
        out += widen_vop(raw, vop, width)
        pos = vop["off"] + vop["bytes"]
    out += raw[pos:]
    return bytes(out)


def set_low_delay(raw, vol, value):
    """改 VOL 的 low_delay 一位（编码器在启用 B 时写 0）。"""
    if vol["low_delay_bit"] is None:
        raise SystemExit("the VOL has no vol_control_parameters: low_delay is not written")
    out = bytearray(raw)
    mask = 0x80 >> (vol["low_delay_bit"] & 7)
    if value:
        out[vol["low_delay_bit"] >> 3] |= mask
    else:
        out[vol["low_delay_bit"] >> 3] &= (0xFF ^ mask)
    return bytes(out)


def make_nvop(mtime, ti, width):
    """自制 N-VOP：P 类型的 VOP 头、vop_coded = 0，时间增量与它前面那个锚帧相同。"""
    w = BitsOut()
    w.put(32, 0x000001B6)
    w.put(2, 1)                                 # vop_coding_type = P
    for _ in range(mtime):
        w.put(1, 1)
    w.put(1, 0)                                 # modulo_time_base 结束
    w.put(1, 1)                                 # marker_bit
    w.put(width, ti)
    w.put(1, 1)                                 # marker_bit
    w.put(1, 0)                                 # vop_coded
    w.stuff()
    return w.bytes()


def insert_nvops(raw, parsed, anchor_type=2):
    """每组两个 B 之后、下一个 P 之前插一个 N-VOP（时间增量取它前面那个锚帧的）。"""
    out = bytearray()
    pos = 0
    previous = None
    anchor = None
    inserted = 0
    for vop in parsed["vops"]:
        if (vop["type"] == 1) and (previous is not None) and (previous["type"] == anchor_type):
            if anchor is None:
                raise SystemExit("no anchor before the P-VOP at byte %u" % vop["off"])
            out += raw[pos:vop["off"]]
            out += make_nvop(anchor["mtime"], anchor["ti"], vop["tib_used"])
            pos = vop["off"]
            inserted += 1
        if vop["type"] != 2:
            anchor = vop
        previous = vop
    if inserted == 0:
        raise SystemExit("no N-VOP was inserted")
    out += raw[pos:]
    return bytes(out)


# ---------------------------------------------------------------- 主机侧遍历


def pick_surface(a0, a1):
    """池里第一个不是两个锚帧的表面号（与探针 VlmPickSurface 同）。"""
    for surface in range(SURFACES):
        if surface != a0 and surface != a1:
            return surface
    return NOREF


def dxva_resolution(res, tib):
    """交给加速器的 vop_time_increment_resolution（与探针 Vlm4DxvaResolution 同）。"""
    if time_bits(res) == tib:
        return res
    return (1 << (tib - 1)) + 1


def host_walk(parsed):
    """按 vdecprobe_mpeg4.h 的 Vlm4Vop 同一套规则逐 VOP 求时间、跳过、表面号与输出帧号。"""
    vol = parsed["vol"]
    res = vol["res"]
    time_base = parsed["limits"]["time_base"]
    last_time_base = 0
    last_non_b = 0
    pp_time = 0
    a0 = NOREF
    a1 = NOREF
    anchors = 0
    out_count = 0
    last_anchor_out = NOREF
    feedback = 0
    rows = []
    for index, vop in enumerate(parsed["vops"]):
        kind = vop["type"]
        skip = 0
        pb_time = 0
        if kind != 2:
            last_time_base = time_base
            time_base += vop["mtime"]
            time = time_base * res + vop["ti"]
            pp_time = time - last_non_b
            last_non_b = time
        else:
            time = (last_time_base + vop["mtime"]) * res + vop["ti"]
            pb_time = pp_time - (last_non_b - time)
            if pp_time <= pb_time or pp_time <= pp_time - pb_time or pp_time <= 0:
                skip = 1
        if vop["coded"] == 0:
            skip = 1
        if kind == 3:
            raise SystemExit("VOP %u is an S-VOP" % index)
        if kind == 2 and vop["coded"] and anchors < 2:
            skip = 1
        surface = NOREF
        fwd = NOREF
        bwd = NOREF
        same_as = NOREF
        if vop["coded"] == 0:
            surface = pick_surface(a0, a1)
            fwd = a1
            same_as = last_anchor_out
        elif skip:
            same_as = NOREF
        elif kind != 2:
            previous = a1
            surface = pick_surface(a0, a1)
            a0 = a1
            a1 = surface
            anchors += 1
            fwd = NOREF if kind == 0 else (previous if previous != NOREF else surface)
        else:
            surface = pick_surface(a0, a1)
            fwd = a0
            bwd = a1
        index_out = NOREF
        if skip == 0:
            index_out = out_count
            if kind != 2:
                last_anchor_out = out_count
            out_count += 1
        trb = 0
        trd = 0
        if kind == 2 and skip == 0:
            trb = pb_time
            trd = pp_time
        feedback += 1
        rows.append({
            "Type": "IPBS"[kind], "Coded": vop["coded"], "Skip": skip, "Surface": surface,
            "Fwd": fwd, "Bwd": bwd, "Trb": trb, "Trd": trd, "MbBit": vop["mb_bit"],
            "Off": vop["off"], "Bytes": vop["bytes"], "SameAs": same_as, "Out": index_out,
            "Time": time, "Quant": vop["quant"], "DcThr": vop["dc_thr"],
            "Rounding": vop["rounding"], "FcodeF": vop["fcode_f"], "FcodeB": vop["fcode_b"],
            "Feedback": feedback, "TibUsed": vop["tib_used"], "Ti": vop["ti"],
            "MbWidth": (vol["width"] + 15) // 16, "MbHeight": (vol["height"] + 15) // 16,
        })
    return rows, out_count


# ---------------------------------------------------------------- 参照解码器


def decode_frames(ffmpeg, path, width, height):
    """解出逐帧的 yuv420p。单线程：这份构建的 mpeg4 解码器多线程时同一份输入两次输出不同。"""
    out = run([ffmpeg, "-hide_banner", "-loglevel", "error", "-threads", "1", "-f", "m4v",
               "-i", path, "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "yuv420p",
               "-"])
    stride = width * height * 3 // 2
    if len(out) % stride:
        raise SystemExit("%s: decoded %u byte(s), not a whole number of yuv420p frames"
                         % (os.path.basename(path), len(out)))
    return [out[at:at + stride] for at in range(0, len(out), stride)]


def decode_warnings(ffmpeg, path):
    """解一遍只看告警：改过的位若把宏块数据顶错了位，参照解码器会报损坏的宏块。"""
    proc = subprocess.run([ffmpeg, "-hide_banner", "-loglevel", "warning", "-threads", "1", "-f",
                           "m4v", "-i", path, "-fps_mode", "passthrough", "-f", "null", "-"],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        raise SystemExit("%s: the reference decoder failed: %s"
                         % (os.path.basename(path), proc.stderr.decode("utf-8", "replace")))
    bad = [line for line in proc.stderr.decode("utf-8", "replace").splitlines()
           if "damaged" in line or "Error at" in line or "concealing" in line]
    if bad:
        raise SystemExit("%s: the reference decoder reports %u damaged macroblock(s): %s"
                         % (os.path.basename(path), len(bad), bad[0]))


def frame_types(ffprobe, path):
    proc = subprocess.run([ffprobe, "-hide_banner", "-loglevel", "error", "-threads", "1",
                           "-f", "m4v", "-i", path, "-show_frames", "-show_entries",
                           "frame=pict_type", "-of", "csv=p=0"],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        raise SystemExit("%s: ffprobe failed: %s"
                         % (os.path.basename(path), proc.stderr.decode("utf-8", "replace")))
    return [token.strip() for token in proc.stdout.decode("utf-8", "replace").split()
            if token.strip()]


def nv12_view(yuv, width, height):
    """yuv420p 的可见区拼成 NV12（亮度在前，U、V 交错在后）。"""
    cw = (width + 1) // 2
    ch = (height + 1) // 2
    ysize = width * height
    uv = bytearray(2 * cw * ch)
    uv[0::2] = yuv[ysize:ysize + cw * ch]
    uv[1::2] = yuv[ysize + cw * ch:ysize + 2 * cw * ch]
    return yuv[:ysize] + bytes(uv)


def crc32_slow(data):
    """VlmCrcUpdate 的同一算法（多项式 0xEDB88320、初值与末了取反），自检用。"""
    crc = 0xFFFFFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = ((crc >> 1) ^ 0xEDB88320) if (crc & 1) else (crc >> 1)
    return crc ^ 0xFFFFFFFF


def block_sums(view, width, height):
    """按 vdecprobe_mpeg2.h 的 VlmBlockSum：亮度 16x16 块，然后 Cb、Cr 各一组 8x8 块。"""
    mbw = (width + 15) // 16
    mbh = (height + 15) // 16
    cw = (width + 1) // 2
    ch = (height + 1) // 2
    bw = (cw + 7) // 8
    bh = (ch + 7) // 8
    sums = []
    for by in range(mbh):
        for bx in range(mbw):
            total = 0
            for row in range(by * 16, min((by + 1) * 16, height)):
                total += sum(view[row * width + bx * 16:row * width + min((bx + 1) * 16, width)])
            sums.append(total)
    uv = view[width * height:]
    for plane in (0, 1):
        for by in range(bh):
            for bx in range(bw):
                total = 0
                for row in range(by * 8, min((by + 1) * 8, ch)):
                    start = row * width + 2 * bx * 8 + plane
                    total += sum(uv[start:start + 2 * min(8, cw - bx * 8):2])
                sums.append(total)
    return sums


# ---------------------------------------------------------------- 建表


def build(ffmpeg, ffprobe, work):
    segments = []
    for name, width, height, frames, rate, qscale, extra, expect in SEGMENTS:
        raw = encode(ffmpeg, os.path.join(work, name + ".m4v"), width, height, frames, rate,
                     qscale, extra)
        parsed = parse_es(raw)
        vol = parsed["vol"]
        if vol["width"] != width or vol["height"] != height:
            raise SystemExit("%s: the VOL says %ux%u" % (name, vol["width"], vol["height"]))
        if name == "mpeg4-demo":
            patched = widen_time_increments(raw, parsed, 15)
            other = None
        else:
            patched = insert_nvops(set_low_delay(raw, vol, 1), parsed)
            other = insert_nvops(set_low_delay(raw, vol, 0), parsed)
        path = os.path.join(work, name + "-vectors.m4v")
        with open(path, "wb") as fh:
            fh.write(patched)
        after = parse_es(patched)
        rows, out_count = host_walk(after)
        es_bytes = after["vops"][-1]["end"]
        if es_bytes != len(patched):
            raise SystemExit("%s: %u byte(s) after the last VOP" % (name, len(patched) - es_bytes))
        es = patched[:es_bytes]

        kinds = "".join(row["Type"] for row in rows)
        if kinds != expect:
            raise SystemExit("%s: VOP types are %s, expected %s" % (name, kinds, expect))
        if name == "mpeg4-demo":
            if (after["vol"]["res"], after["vol"]["resync_disable"], after["tib"]) != (5, 0, 15):
                raise SystemExit("%s: res %u, resync_marker_disable %u, derived bits %u"
                                 % (name, after["vol"]["res"], after["vol"]["resync_disable"],
                                    after["tib"]))
            if (after["vol"]["verid"], after["limits"]["pli"]) != (1, 1):
                raise SystemExit("%s: not a Simple profile VOL (verid %u, pli %u)"
                                 % (name, after["vol"]["verid"], after["limits"]["pli"]))
            if rows[0]["TibUsed"] != 15 or [row["Ti"] for row in rows] != \
                    [vop["ti"] for vop in parsed["vops"]]:
                raise SystemExit("%s: the widened time increments changed a value" % name)
            if dxva_resolution(after["vol"]["res"], 15) != 16385:
                raise SystemExit("%s: the DXVA resolution is not 2^14 + 1" % name)
            packets = [len(resync_marks(es, vop)) for vop in after["vops"] if vop["coded"]]
            if min(packets) < 1:
                raise SystemExit("%s: a coded VOP has no video packet (%s)" % (name, packets))
        else:
            if after["vol"]["low_delay"] != 1 or parsed["vol"]["low_delay"] != 0:
                raise SystemExit("%s: low_delay was not patched from 0 to 1" % name)
            if (after["vol"]["verid"], after["limits"]["pli"]) != (5, 0xF5):
                raise SystemExit("%s: not an Advanced Simple VOL (verid %u, pli %u)"
                                 % (name, after["vol"]["verid"], after["limits"]["pli"]))
            if after["vol"]["resync_disable"] != 1:
                raise SystemExit("%s: the VOL is not without resync markers" % name)
            if sum(1 for row in rows if row["Coded"] == 0) != 3:
                raise SystemExit("%s: %u N-VOP(s)" % (name, sum(1 for row in rows
                                                               if row["Coded"] == 0)))
            packets = []

        decoded = decode_frames(ffmpeg, path, width, height)
        decode_warnings(ffmpeg, path)
        types = frame_types(ffprobe, path)
        shown = [row["Type"] for row in rows if row["Skip"] == 0]
        if len(decoded) != out_count or len(types) != out_count:
            raise SystemExit("%s: the walk says %u frame(s), the decoder gave %u and %u"
                             % (name, out_count, len(decoded), len(types)))
        if types != shown:
            raise SystemExit("%s: the decoder's picture types are %s, the walk's %s"
                             % (name, "".join(types), "".join(shown)))
        if other is not None:
            # low_delay 为 0 时参照解码器按显示次序出帧：按时间排出的次序重排后应与解码次序逐帧相同。
            other_path = os.path.join(work, name + "-reordered.m4v")
            with open(other_path, "wb") as fh:
                fh.write(other)
            reordered = decode_frames(ffmpeg, other_path, width, height)
            if len(reordered) != out_count:
                raise SystemExit("%s: the low_delay = 0 decode gave %u frame(s)"
                                 % (name, len(reordered)))
            times = [row["Time"] for row in rows if row["Skip"] == 0]
            order = sorted(range(len(times)), key=lambda k: times[k])
            for rank, source in enumerate(order):
                if reordered[rank] != decoded[source]:
                    raise SystemExit("%s: display frame %u differs between the two decodes"
                                     % (name, rank))

        views = [nv12_view(frame, width, height) for frame in decoded]
        if crc32_slow(views[0][:4096]) != (zlib.crc32(views[0][:4096]) & 0xFFFFFFFF):
            raise SystemExit("%s: zlib.crc32 differs from the C algorithm" % name)
        crc = [zlib.crc32(view) & 0xFFFFFFFF for view in views]
        sums = []
        for view in views:
            sums.extend(block_sums(view, width, height))
        blocks = len(sums) // len(views)
        if blocks != (width + 15) // 16 * ((height + 15) // 16) + \
                2 * (((width + 1) // 2 + 7) // 8) * (((height + 1) // 2 + 7) // 8):
            raise SystemExit("%s: %u block(s) per frame" % (name, blocks))
        if max(sums) > 0xFFFF:
            raise SystemExit("%s: a block sum does not fit uint16" % name)

        segments.append({
            "name": name, "width": width, "height": height, "es": es, "vops": rows,
            "PicOut": [row["Out"] for row in rows], "crc": crc, "sums": sums,
            "frames": out_count, "blocks": blocks, "parsed": after,
            "packets": sum(packets),
        })

    # 两段各自的字段期望
    demo = segments[0]
    packed = segments[1]
    vol = demo["parsed"]["vol"]
    rows = demo["vops"]
    demo_header = [
        demo["parsed"]["limits"]["pli"],
        dxva_resolution(vol["res"], demo["parsed"]["tib"]),
        vol["res"],
        demo["parsed"]["tib"],
        rows[0]["Quant"], rows[1]["Quant"], rows[0]["DcThr"], rows[0]["FcodeF"],
        rows[0]["MbBit"], rows[1]["MbBit"],
        vol["resync_disable"], vol["width"], vol["height"],
        rows[0]["MbWidth"] * rows[0]["MbHeight"], 1, [1, 1, 0, 0],
        16 if vol["quant_type"] == 0 else vol["q_intra"][0],
        16 if vol["quant_type"] == 0 else vol["q_inter"][63],
        rows[1]["Rounding"], rows[1]["Feedback"],
    ]
    vol = packed["parsed"]["vol"]
    rows = packed["vops"]
    packed_header = [
        packed["parsed"]["limits"]["pli"],
        dxva_resolution(vol["res"], packed["parsed"]["tib"]),
        vol["resync_disable"],
        2 if rows[2]["Type"] == "B" else 0, rows[2]["Quant"], rows[2]["FcodeF"],
        rows[2]["FcodeB"],
        rows[2]["Trb"], rows[2]["Trd"], 0,
        rows[4]["Coded"], rows[4]["Skip"], 1 - rows[4]["Skip"], rows[4]["SameAs"], rows[4]["Fwd"],
        rows[4]["Bytes"] * 8,
    ]
    if demo_header[3] != 15 or packed_header[8] == 0:
        raise SystemExit("the header tables do not hold what the segments show")
    return segments, demo_header, packed_header


# ---------------------------------------------------------------- 写出


def render(segments, demo_header, packed_header):
    demo = segments[0]
    packed = segments[1]
    out = []
    out.append("""/*
 * vdecprobe_mpeg4_vectors.h：-mpeg4 与 -d3d11legacy 的 MPEG-4 Part 2 内置码流与期望值。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 本文件由脚本生成，不手改：
 *   python -I vdecprobe_mpeg4_gen.py [-o 本文件] [--check]
 * 码流是自制的，没有第三方的码流或像素：图样由脚本按固定算式逐样本算出（亮度渐变、8x8 块台阶、
 * 定种线性同余的噪点与一条移动的竖条，色度两组渐变），交本机 ffmpeg 的 mpeg4 编码器按固定参数
 * （恒定 qscale、单线程、bitexact）编出基本流，再按下面两段的需要改自己的码流。
 *
 * 两段：
 *   mpeg4-demo    320x240，Simple profile，I、P 各 VOP，有视频包（resync_marker_disable = 0，
 *                 编码时打开 rtp_mode，约每 2 KB 一个视频包）。这一段留着头部怪例：VOL 写
 *                 vop_time_increment_resolution = 5（时间增量应占 3 位），生成脚本把 VOP 头里的
 *                 时间增量加宽到 15 位（值不变、宏块数据后移 12 位）；后移之后每个视频包前的
 *                 stuffing 按新偏移重算，让 resync marker 仍落在字节边界上，VOP 末尾按 stuffing
 *                 补齐字节。主机侧照参照解码器的做法，在时间增量之后的标记位不是 1 时按码流重新
 *                 推出位数并沿用，交给加速器的分辨率因此是 2^14 + 1 = 16385。
 *   mpeg4-packed  544x352，Advanced Simple（vo_verid 5、res 30000）：I、P、B 与 N-VOP。打包 B
 *                 帧在基本流上就是普通的 B-VOP；N-VOP（vop_coded = 0，7 字节）由脚本在每组两个 B
 *                 之后、下一个 P 之前插入，时间增量与它前面那个锚帧相同，不起作业、不出帧。这一段
 *                 VOL 的 low_delay 由编码器的 0 改成 1，参照解码器因此逐帧立刻出帧。
 *
 * 期望值：
 *   逐 VOP 表由生成脚本的位级解析按 vdecprobe_mpeg4.h 的 Vlm4Next/Vlm4Vop 同一套规则算出——自带
 *   位解析器，与探针的 C 实现是两份实现。表里是解码次序的类型、vop_coded、是否跳过、当前/前向/
 *   后向表面号、B-VOP 的 TRB 与 TRD（以 vop_time_increment_resolution 为单位）、宏块数据起点
 *   （自 VOP 起始码第一个字节起的位数）、VOP 的偏移与字节数，以及 N-VOP 内容所等于的输出帧号
 *   （前向参考解出的那一帧）。PicOut 是这个 VOP 完成的输出帧号（0xFFFF = 不出帧）。
 *   VOL 与 VOP 头的字段期望（VLM4_VEC_DEMO_HEADER、VLM4_VEC_PACKED_HEADER）同样由这份解析重算。
 *   逐帧的 CRC32（NV12 可见区）与块样本和取自参照解码器：ffmpeg 的 Windows x64 构建，用 libavcodec
 *   的 mpeg4 解码器按原样输入、逐帧不丢不重（-fps_mode passthrough）、单线程（这份构建的解码器
 *   多线程时同一份输入两次输出不同）输出 yuv420p，再按 vdecprobe_mpeg2.h 的 VlmViewCrc 与
 *   VlmBlockSum 的口径算。次序是解码次序：low_delay 为 1 时参照解码器逐帧立刻出帧，两者一致。
 */
""")
    out.append("\n#ifndef VDECPROBE_MPEG4_VECTORS_H\n#define VDECPROBE_MPEG4_VECTORS_H\n\n")
    out.append("#include <stdint.h>\n\n")
    out.append("""/* 一个 VOP 的主机侧遍历结果（生成脚本独立算出，单测对照）。 */
typedef struct {
  char     Type;          /* 'I'、'P'、'B'、'S' */
  uint8_t  Coded;         /* vop_coded */
  uint8_t  Skip;          /* 1 = 不起作业：N-VOP，或没有两个锚帧、时间关系不成立的 B */
  uint16_t Surface;       /* 当前表面号；跳过的 B 为 0xFFFF（N-VOP 也分配一个号，供经 D3D 接口时拷前向参考） */
  uint16_t Fwd;           /* 前向参考表面号；0xFFFF = 不用 */
  uint16_t Bwd;           /* 后向参考表面号；0xFFFF = 不用 */
  uint32_t Trb;           /* B-VOP 的 TRB；其余 0 */
  uint32_t Trd;           /* B-VOP 的 TRD；其余 0 */
  uint16_t MbBit;         /* 宏块数据起点（位）；N-VOP 为 0 */
  uint32_t Off;           /* VOP 起始码在码流里的偏移 */
  uint32_t Bytes;         /* 到下一个起始码的字节数 */
  uint16_t SameAs;        /* N-VOP：内容等于这个输出帧号；其余 0xFFFF */
} VLM4_VEC_VOP;

/* 一段向量。 */
typedef struct {
  const char          *Name;
  uint32_t             Width;      /* VOL 的宽高 */
  uint32_t             Height;
  const uint8_t       *Es;
  uint32_t             EsBytes;
  uint32_t             Vops;       /* VOP 数 */
  uint32_t             Frames;     /* 输出帧数 */
  const VLM4_VEC_VOP  *VopTable;   /* Vops 项 */
  const uint16_t      *PicOut;     /* Vops 项 */
  const uint32_t      *Crc;        /* Frames 项 */
  const uint16_t      *Sums;       /* Frames × VlmBlockCount(Width, Height) 项 */
} VLM4_VEC_SEGMENT;

/* demo 段（mpeg4-demo）VOL 与 VOP 头字段的期望（生成脚本的独立解析得出；换向量时一并重算）。 */
typedef struct {
  uint32_t ProfileAndLevel;
  uint32_t TimeIncrementResolution;   /* 按码流推后的 15 位值 16385 */
  uint32_t VolRes;                    /* VOL 里写的 5 */
  uint32_t Tib;                       /* VOP 0 之后沿用的位数 15 */
  uint32_t VopQuant0;
  uint32_t VopQuant1;
  uint32_t IntraDcVlcThr;
  uint32_t VopFcodeForward0;
  uint32_t MbBit0;
  uint32_t MbBit1;
  uint32_t ResyncMarkerDisable;
  uint32_t Width;
  uint32_t Height;
  uint32_t SliceMBs;
  uint32_t HaveQm;
  uint32_t NewQm[4];
  uint32_t Qm00;
  uint32_t Qm1_63;
  uint32_t VopRoundingType1;
  uint32_t StatusReportFeedbackNumber1;
} VLM4_VEC_DEMO_HEADER;

/* packed 段（mpeg4-packed）的字段期望。 */
typedef struct {
  uint32_t ProfileAndLevel;
  uint32_t TimeIncrementResolution;
  uint32_t ResyncMarkerDisable;
  uint32_t VopCodingType;
  uint32_t VopQuant;
  uint32_t VopFcodeForward;
  uint32_t VopFcodeBackward;
  uint32_t Trb;
  uint32_t Trd;
  uint32_t Trb1;
  uint32_t NvopCoded;
  uint32_t NvopSkip;
  uint32_t NvopDone;
  uint32_t NvopSameAs;
  uint32_t NvopForward;
  uint32_t NvopSliceBits;
} VLM4_VEC_PACKED_HEADER;

""")
    out.append("static const VLM4_VEC_DEMO_HEADER k_vlm4DemoHeader = {\n")
    out.append("  " + ", ".join(_num(v) for v in demo_header[:10]) + ",\n")
    out.append("  " + ", ".join(_num(v) for v in demo_header[10:15]) + ", " +
               _num(demo_header[15]) + ", " +
               ", ".join(_num(v) for v in demo_header[16:]) + ",\n")
    out.append("};\n\n")
    out.append("static const VLM4_VEC_PACKED_HEADER k_vlm4PackedHeader = {\n")
    out.append("  " + ", ".join(_num(v) for v in packed_header[:8]) + ",\n")
    out.append("  " + ", ".join(_num(v) for v in packed_header[8:]) + ",\n")
    out.append("};\n\n")

    for seg, prefix, note in (
            (demo, "k_vlm4Demo",
             "/* mpeg4-demo：自制基本流（320x240，Simple profile，I、P 各 VOP，有视频包；VOP 头里的\n"
             "   时间增量是生成脚本加宽的 15 位）。整段的字节，从 VOS 起到最后一个 VOP 的末尾。 */\n"),
            (packed, "k_vlm4Packed",
             "/* mpeg4-packed：自制基本流（544x352，Advanced Simple，I、P、B 与三个 N-VOP；low_delay\n"
             "   由生成脚本改成 1）。整段的字节，从 VOS 起到最后一个 VOP 的末尾。 */\n")):
        out.append(note)
        out.append("\nstatic const uint8_t %sEs[%u] = {\n" % (prefix, len(seg["es"])))
        data = seg["es"]
        for at in range(0, len(data), 16):
            out.append("  " + " ".join("0x%02X," % byte for byte in data[at:at + 16]) + "\n")
        out.append("};\n\n")
        out.append("static const uint32_t %sCrc[%u] = {\n" % (prefix, len(seg["crc"])))
        for at in range(0, len(seg["crc"]), 4):
            out.append("  " + " ".join("0x%08Xu," % value for value in seg["crc"][at:at + 4]) + "\n")
        out.append("};\n\n")
        out.append("static const uint16_t %sPicOut[%u] = {\n" % (prefix, len(seg["PicOut"])))
        for at in range(0, len(seg["PicOut"]), 8):
            out.append("  " + ", ".join("%u" % value for value in seg["PicOut"][at:at + 8]) + ",\n")
        out.append("};\n\n")
        out.append("static const uint16_t %sSums[%u] = {\n" % (prefix, len(seg["sums"])))
        for at in range(0, len(seg["sums"]), 16):
            out.append("  " + ", ".join("%u" % value for value in seg["sums"][at:at + 16]) + ",\n")
        out.append("};\n\n")
        out.append("static const VLM4_VEC_VOP %sVops[%u] = {\n" % (prefix, len(seg["vops"])))
        for row in seg["vops"]:
            out.append("  { '%s', %u, %u, 0x%04Xu, 0x%04Xu, 0x%04Xu, %u, %u, %u, %u, %u, 0x%04Xu },\n"
                       % (row["Type"], row["Coded"], row["Skip"], row["Surface"], row["Fwd"],
                          row["Bwd"], row["Trb"], row["Trd"], row["MbBit"], row["Off"],
                          row["Bytes"], row["SameAs"]))
        out.append("};\n\n")

    out.append("static const VLM4_VEC_SEGMENT k_vlm4_segments[] = {\n")
    for seg, prefix in ((demo, "k_vlm4Demo"), (packed, "k_vlm4Packed")):
        out.append('  { "%s", %uu, %uu, %sEs, (uint32_t)sizeof (%sEs), %uu, %uu, %sVops, '
                   '%sPicOut, %sCrc, %sSums },\n'
                   % (seg["name"], seg["width"], seg["height"], prefix, prefix, len(seg["vops"]),
                      seg["frames"], prefix, prefix, prefix, prefix))
    out.append("};\n\n")
    out.append("#define VLM4_SEGMENT_COUNT ((uint32_t)(sizeof (k_vlm4_segments) / "
               "sizeof (k_vlm4_segments[0])))\n\n\n#endif /* VDECPROBE_MPEG4_VECTORS_H */\n")
    return "".join(out)


def _num(value):
    if isinstance(value, list):
        return "{ " + ", ".join(_num(item) for item in value) + " }"
    return "%uu" % value


# ---------------------------------------------------------------- 入口


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_mpeg4_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_mpeg4_vectors.h"))
    parser.add_argument("--check", action="store_true", help="compare with the existing file")
    parser.add_argument("--ffmpeg", default=None)
    parser.add_argument("--keep", default=None, help="keep the intermediate streams here")
    args = parser.parse_args()

    ffmpeg = args.ffmpeg or (FFMPEG_DEFAULT if os.path.exists(FFMPEG_DEFAULT) else "ffmpeg")
    ffprobe = os.path.join(os.path.dirname(ffmpeg),
                           "ffprobe.exe" if ffmpeg.endswith(".exe") else "ffprobe")
    if os.path.dirname(ffmpeg) and not os.path.exists(ffprobe):
        ffprobe = "ffprobe"

    work = args.keep or tempfile.mkdtemp(prefix="vdecprobe-mpeg4-")
    if not os.path.isdir(work):
        os.makedirs(work)
    segments, demo_header, packed_header = build(ffmpeg, ffprobe, work)
    text = render(segments, demo_header, packed_header)
    data = text.encode("utf-8").replace(b"\n", b"\r\n")

    summary = ("segments %u, vops %u, frames %u, bytes %u, blocks %u, video packets %u"
               % (len(segments), sum(len(seg["vops"]) for seg in segments),
                  sum(seg["frames"] for seg in segments),
                  sum(len(seg["es"]) for seg in segments),
                  sum(seg["blocks"] for seg in segments),
                  sum(seg["packets"] for seg in segments)))
    if args.check:
        try:
            with open(args.out, "rb") as fh:
                old = fh.read()
        except OSError:
            old = b""
        if old == data:
            print("SELFCHECK OK (%s is up to date, %s)" % (os.path.basename(args.out), summary))
            return 0
        print("SELFCHECK FAIL (%s differs from the generated content)"
              % os.path.basename(args.out))
        return 1
    with open(args.out, "wb") as fh:
        fh.write(data)
    print("SELFCHECK OK (wrote %s, %s)" % (os.path.basename(args.out), summary))
    return 0


if __name__ == "__main__":
    sys.exit(main())
