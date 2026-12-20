# Copyright (c) 2026 Meari
# SPDX-License-Identifier: MIT
# 文档：VID-TEST-VDEC
"""生成 vdecprobe_confwin_vectors.h：HEVC 一致性窗口（conformance window）裁剪的向量。

码流是自制的：图样由本脚本按固定算式逐样本算出（亮度渐变 + 8x8 块台阶 + 定种线性
同余的噪点，色度两组渐变），写成 rawvideo 交给 ffmpeg 的 libx265 编一帧 HEVC，再用
ffmpeg 的 HEVC 解码器关掉裁剪窗口（`-flags2 +ignorecrop`）解回 416x240 的 I420 第 0
帧。可见尺寸 414x238、编码尺寸 416x240，四边 conf_win_*_offset 都是 1，所以按
H.265 第 7.4.3.2.1 节算出的裁剪矩形从亮度 (2, 2) 起、412x236 —— 与原先取自 JCT-VC
一致性码流的同名常量同值，单测里的矩形与期望不用动。

本脚本写出三样东西（其余字段与原先一致）：

- `k_vdc_confwin_f0_416`：第 0 帧的 I420（亮度在前，U、V 两个平面在后），是探针
  单测的参照像素；
- `k_vdc_confwin_sps`：同一个码流的第一个 SPS NAL（含 2 字节 NAL 头与防竞争字节），
  单测用它核对裁剪矩形的算法；
- `VDC_CONFWIN_MD5_CROP22` 与 `VDC_CONFWIN_MD5_CROP00`：按 vdecprobe_conf.h 的
  VdcHashFrame 口径（宽度取可见宽、色度宽高各半、U、V 交错成 NV12）对两个矩形做的
  MD5。CROP22 是正确起点（(2, 2)），CROP00 是探针旧版起点（(0, 0)）的读数。

自检（不过就报错退出、不生成）：编码尺寸 416x240 与可见尺寸 414x238、SPS 解析出的
四边 offset 都是 1、SPS 里的宽高与编码尺寸一致、第 0 帧字节数是 416*240*3/2。末行
`SELFCHECK OK`。

用法（ffmpeg 用 --ffmpeg 指定，缺省取 ext-src 里的 Windows x64 静态构建）：

  python -I vdecprobe_confwin_gen.py [-o 输出] [--check] [--ffmpeg ffmpeg.exe] [--keep 目录]

`--check` 只比较生成的内容与现有文件，相同返回 0，不同返回 1（不写文件）。`--keep`
留下中间的 .hevc 与 rawvideo 以便复核。
"""

import argparse
import hashlib
import os
import struct
import subprocess
import sys
import tempfile

WIDTH = 416            # 编码宽（libx265 按最小 CU 补齐后的尺寸）
HEIGHT = 240
VIS_WIDTH = 412        # 可见宽（= 编码宽 - 2 * conf_win_offset * SubWidthC）
VIS_HEIGHT = 236
CROP_LEFT = 2          # SubWidthC(2) * conf_win_left_offset(1)
CROP_TOP = 2
CROP_WIDTH = 412
CROP_HEIGHT = 236
FRAME_BYTES = WIDTH * HEIGHT * 3 // 2

# ext-src 是维护者本机放第三方参考源码与资料的目录，不随仓库发布（docs/external/ext-src.md）。根目录取
# 环境变量 RK3588GPU_EXT_SRC，没设时是仓库旁边的 ext-src（<仓库根>\..\ext-src）。
EXT_SRC = os.environ.get("RK3588GPU_EXT_SRC") or os.path.normpath(
    os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "..", "ext-src"))
FFMPEG_DEFAULT = os.path.join(EXT_SRC, "ffmpeg-win64", "ffmpeg-master-latest-win64-gpl", "bin", "ffmpeg.exe")


def lcg(seed):
    """定种线性同余：样本只由种子与次序决定，重跑同一份字节。"""
    state = seed & 0xFFFFFFFF

    def nxt():
        nonlocal state
        state = (1103515245 * state + 12345) & 0x7FFFFFFF
        return (state >> 16) & 0xFF

    return nxt


def source_frame():
    """第 0 帧的 I420（可见尺寸）。图样：亮度渐变 + 8x8 块台阶 + 噪点，色度两组渐变。"""
    noise = lcg(0x5EED1234)
    y = bytearray(VIS_WIDTH * VIS_HEIGHT)
    for row in range(VIS_HEIGHT):
        for col in range(VIS_WIDTH):
            base = 16 + ((col * 3 + row * 5) >> 2) % 200
            step = 12 if ((col >> 3) ^ (row >> 3)) & 1 else 0
            y[row * VIS_WIDTH + col] = (base + step - (base + step) // 32 + (noise() >> 3)) & 0xFF
    cw, ch = VIS_WIDTH // 2, VIS_HEIGHT // 2
    u = bytearray(cw * ch)
    v = bytearray(cw * ch)
    for row in range(ch):
        for col in range(cw):
            u[row * cw + col] = (64 + col * 2 + (row >> 1)) & 0xFF
            v[row * cw + col] = (192 - row * 2 + (col >> 1)) & 0xFF
    return bytes(y) + bytes(u) + bytes(v)


def run(cmd, stdin_bytes=None):
    proc = subprocess.run(cmd, input=stdin_bytes, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if proc.returncode != 0:
        sys.stderr.write("command failed (%d): %s\n%s\n" % (proc.returncode, " ".join(cmd),
                                                            proc.stderr.decode("utf-8", "replace")))
        raise SystemExit(2)
    return proc.stdout


def encode(ffmpeg, src, work):
    hevc = os.path.join(work, "confwin.hevc")
    run([ffmpeg, "-hide_banner", "-loglevel", "error", "-f", "rawvideo", "-pix_fmt", "yuv420p",
         "-s", "%dx%d" % (VIS_WIDTH, VIS_HEIGHT), "-r", "25", "-i", "-", "-frames:v", "1",
         "-c:v", "libx265", "-pix_fmt", "yuv420p",
         "-x265-params", "log-level=error:keyint=1:min-keyint=1:bframes=0:scenecut=0",
         "-f", "hevc", "-y", hevc], stdin_bytes=src)
    with open(hevc, "rb") as fh:
        return hevc, fh.read()


def decode(ffmpeg, hevc):
    return run([ffmpeg, "-hide_banner", "-loglevel", "error", "-flags2", "+ignorecrop",
                "-i", hevc, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-"])


def probe_size(ffprobe, hevc):
    out = run([ffprobe, "-hide_banner", "-loglevel", "error", "-select_streams", "v:0",
               "-show_entries", "stream=width,height,coded_width,coded_height", "-of", "json", hevc])
    text = out.decode("utf-8", "replace")
    values = {}
    for key in ("width", "height", "coded_width", "coded_height"):
        marker = "\"%s\":" % key
        at = text.find(marker)
        if at < 0:
            raise SystemExit("ffprobe did not report %s" % key)
        end = at + len(marker)
        while text[end] == " ":
            end += 1
        start = end
        while text[end].isdigit():
            end += 1
        values[key] = int(text[start:end])
    return values


def annexb_nals(stream):
    """按起始码切开 Annex B 码流，给出 (NAL 头起, NAL 末) 的切片。"""
    starts = []
    i = 0
    while i + 3 <= len(stream):
        if stream[i] == 0 and stream[i + 1] == 0 and stream[i + 2] == 1:
            starts.append(i + 3)
            i += 3
        else:
            i += 1
    nals = []
    for n, start in enumerate(starts):
        end = starts[n + 1] - 3 if n + 1 < len(starts) else len(stream)
        if n + 1 < len(starts) and end > start and stream[end - 1] == 0:
            end -= 1
        nals.append(stream[start:end])
    return nals


def rbsp(nal):
    """去掉防竞争字节 0x03（H.265 7.3.1）。"""
    out = bytearray()
    zeros = 0
    for byte in nal:
        if zeros >= 2 and byte == 0x03:
            zeros = 0
            continue
        out.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    return bytes(out)


class Bits(object):
    def __init__(self, data):
        self.data = data
        self.bit = 0

    def u(self, count):
        value = 0
        for _ in range(count):
            byte = self.data[self.bit >> 3]
            value = (value << 1) | ((byte >> (7 - (self.bit & 7))) & 1)
            self.bit += 1
        return value

    def ue(self):
        zeros = 0
        while self.u(1) == 0:
            zeros += 1
        if zeros == 0:
            return 0
        return (1 << zeros) - 1 + self.u(zeros)


def parse_sps(nal):
    """按 H.265 7.3.2.2.1 读到 conf_win 四边 offset：只读本脚本要核的几个字段。"""
    bits = Bits(rbsp(nal[2:]))
    bits.u(4)                      # sps_video_parameter_set_id
    sub_layers = bits.u(3)         # sps_max_sub_layers_minus1
    bits.u(1)                      # sps_temporal_id_nesting_flag
    bits.u(2)                      # general_profile_space
    bits.u(1)                      # general_tier_flag
    bits.u(5)                      # general_profile_idc
    bits.u(32)                     # general_profile_compatibility_flags
    bits.u(48)                     # general_constraint_indicator_flags
    bits.u(8)                      # general_level_idc
    for _ in range(sub_layers):
        present = bits.u(1)
        flags = bits.u(1)
        if present:
            bits.u(88)
        if flags:
            bits.u(8)
    bits.ue()                      # sps_seq_parameter_set_id
    chroma = bits.ue()             # chroma_format_idc
    if chroma == 3:
        bits.u(1)                  # separate_colour_plane_flag
    width = bits.ue()
    height = bits.ue()
    window_flag_bit = bits.bit
    window = bits.u(1)
    offsets = (0, 0, 0, 0) if window == 0 else (bits.ue(), bits.ue(), bits.ue(), bits.ue())
    return width, height, window, offsets, window_flag_bit, bits.bit


def bitslice(data, start, end):
    """取一段比特（高位在前），作为 '0'/'1' 字符的列表。"""
    out = []
    for bit in range(start, end):
        out.append((data[bit >> 3] >> (7 - (bit & 7))) & 1)
    return out


def ue_bits(value):
    """ue(v) 的位串（高位在前）。"""
    code = value + 1
    body = []
    while code:
        body.append(code & 1)
        code >>= 1
    body.reverse()
    return [0] * (len(body) - 1) + body


def escape(bits):
    """把比特串按字节对齐（不足补 0）后放回防竞争字节，给出 NAL 的载荷。"""
    while len(bits) % 8:
        bits.append(0)
    raw = bytearray()
    for i in range(0, len(bits), 8):
        value = 0
        for bit in bits[i:i + 8]:
            value = (value << 1) | bit
        raw.append(value)
    out = bytearray()
    zeros = 0
    for byte in raw:
        if zeros >= 2 and byte <= 0x03:
            out.append(0x03)
            zeros = 0
        out.append(byte)
        zeros = zeros + 1 if byte == 0 else 0
    return bytes(out)


def widen_confwin(nal, offsets=(1, 1, 1, 1)):
    """把 SPS 的一致性窗口改成四边都是 offsets（x265 只在右、下补，左、上的路径没路可走）。

    RBSP 尾部按 rbsp_trailing_bits 的口径截到停止位再补 0 对齐：改动前后的比特长度不同，
    原样搬尾部会让最后的对齐失效。只改窗口，编码尺寸、CTU 划分与切片头都不动，所以解出
    的整帧字节不变（关掉裁剪窗口时仍是 416x240），变的只是解码器给出的可见矩形。
    """
    _, _, have_window, _, flag_bit, after_flag = parse_sps(nal)
    body = rbsp(nal[2:])
    total = len(body) * 8
    prefix = bitslice(body, 0, flag_bit)
    suffix = bitslice(body, after_flag, total)
    while suffix and suffix[-1] == 0:
        suffix.pop()
    if not suffix:
        raise SystemExit("the SPS has no rbsp_stop_one_bit")
    new_bits = prefix + [1]
    for value in offsets:
        new_bits += ue_bits(value)
    new_bits += suffix
    if have_window == 0:
        raise SystemExit("the encoded SPS has no conformance window to widen")
    return nal[:2] + escape(new_bits)


def nv12_md5(frame, left, top, width, height):
    """VdcHashFrame 的口径：亮度逐行取 width 字节，色度先 U 平面、后 V 平面。

    色度行距是亮度宽（NV12 的交错对按 2 字节一个样本），行内取 width / 2 个样本；
    裁剪的起点是亮度 (left, top)、色度 (left / 2, top / 2)。
    """
    luma = frame[:WIDTH * HEIGHT]
    chroma = frame[WIDTH * HEIGHT:]
    cplane = (WIDTH // 2) * (HEIGHT // 2)
    digest = hashlib.md5()
    for row in range(height):
        start = (top + row) * WIDTH + left
        digest.update(luma[start:start + width])
    for plane in range(2):
        base = WIDTH * HEIGHT + plane * cplane
        for row in range(height // 2):
            start = base + (top // 2 + row) * (WIDTH // 2) + left // 2
            digest.update(frame[start:start + width // 2])
    return digest.hexdigest()


def build(ffmpeg, ffprobe, keep_dir):
    src = source_frame()
    work = keep_dir or tempfile.mkdtemp(prefix="vdecprobe-confwin-")
    if not os.path.isdir(work):
        os.makedirs(work)
    hevc_path, stream = encode(ffmpeg, src, work)
    nals = annexb_nals(stream)
    sps_index = None
    for index, nal in enumerate(nals):
        if len(nal) >= 2 and ((nal[0] >> 1) & 0x3F) == 33:
            sps_index = index
            break
    if sps_index is None:
        raise SystemExit("the encoded stream has no SPS NAL")
    sps = widen_confwin(nals[sps_index])
    # 把改过窗口的 SPS 放回码流：解码器的出参仍是整帧（关掉裁剪时），SPS 与第 0 帧依旧同源。
    rebuilt = bytearray()
    for index, nal in enumerate(nals):
        rebuilt += b"\x00\x00\x00\x01"
        rebuilt += sps if index == sps_index else nal
    with open(hevc_path, "wb") as fh:
        fh.write(rebuilt)
    size = probe_size(ffprobe, hevc_path)
    frame = decode(ffmpeg, hevc_path)
    sps_width, sps_height, window, offsets, _, _ = parse_sps(sps)

    checks = [
        ("coded size", (size["coded_width"], size["coded_height"]), (WIDTH, HEIGHT)),
        ("visible size", (size["width"], size["height"]), (VIS_WIDTH, VIS_HEIGHT)),
        ("SPS size", (sps_width, sps_height), (WIDTH, HEIGHT)),
        ("conformance window", window, 1),
        ("conformance offsets", offsets, (1, 1, 1, 1)),
        ("decoded bytes", len(frame), FRAME_BYTES),
    ]
    for name, got, want in checks:
        if got != want:
            sys.stderr.write("%s: %r, expected %r\n" % (name, got, want))
            raise SystemExit("SELFCHECK FAIL: %s" % name)

    crop22 = nv12_md5(frame, CROP_LEFT, CROP_TOP, CROP_WIDTH, CROP_HEIGHT)
    crop00 = nv12_md5(frame, 0, 0, CROP_WIDTH, CROP_HEIGHT)
    return frame, sps, crop22, crop00


def render(frame, sps, crop22, crop00):
    out = []
    out.append("""/*
 * gpu-win/mesa/tests/vdecprobe/vdecprobe_confwin_vectors.h：HEVC 一致性窗口（conformance
 * window）裁剪的第 0 帧参照像素与 SPS（单测用，不要手改）。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-VDEC
 *
 * 生成：python -I vdecprobe_confwin_gen.py（同目录的脚本入库，末行 SELFCHECK OK）。码流是
 * 自制的：图样由脚本按固定算式算出（亮度渐变 + 8x8 块台阶 + 定种噪点，色度两组渐变），
 * 写成 rawvideo 交 ffmpeg 的 libx265 编一帧 HEVC（可见 412x236、编码 416x240）。x265 只
 * 在右、下补边，四边 offset 因此是 0、2、0、2；左、上偏移那半条路没有码流可走，所以生成
 * 脚本把同一个 SPS 的一致性窗口写成四边 1（编码尺寸、CTU 划分与切片头都不动，可见区仍在
 * 编码区内），可见矩形因此从亮度 (2, 2) 起、412x236。改完的码流用 ffmpeg 的 HEVC 解码器
 * 关掉裁剪窗口（-flags2 +ignorecrop）解出整帧 416x240。没有第三方的码流、像素或表。
 *
 * 文件是 I420，不是探针的输出布局：单测把 U、V 两个平面按 U0 V0 U1 V1 交错成 NV12，再按
 * 裁剪矩形取像素，MD5 的口径不变（亮度逐行，色度先 U 平面后 V 平面，见 VdcHashFrame）。
 *
 * 按 H.265 第 7.4.3.2.1 节，四边 offset 都是 1、色度 4:2:0 时 SubWidthC 与 SubHeightC
 * 各为 2，裁剪矩形从亮度 (2, 2) 起、412x236。VDC_CONFWIN_MD5_CROP22 是这个正确起点上
 * 的摘要，VDC_CONFWIN_MD5_CROP00 是探针旧版起点 (0, 0) 的摘要（两者不同，旧版按 (0, 0)
 * 取出的因此是另一档读数）。
 *
 * 参照解码器的读数，没有开发板的读数：本向量是换掉 JCT-VC 一致性码流（CONFWIN_A_Sony_1）
 * 之后的自制码流，开发板解出的第 0 帧要与本文件的摘要相同才算过，第一次上板要重取读数。
 *
 * 编码用的是本机现成的 x265 编码器：只在生成时调用它的可执行文件，不随本仓库与驱动包分发；
 * 本文件存的是自制图样编出的 SPS 与解出的像素，没有它的代码。
 *
 * 这一段码流第一个 SPS 的字节（k_vdc_confwin_sps）也在本文件的范围内，与第 0 帧同源；换
 * 码流时两者一起换，不要在其它手写的单测里留旧字节。
 */
""")
    out.append("\n#ifndef VDECPROBE_CONFWIN_VECTORS_H\n#define VDECPROBE_CONFWIN_VECTORS_H\n\n")
    out.append("#include <stddef.h>\n#include <stdint.h>\n\n")
    out.append("#define VDC_CONFWIN_WIDTH     %du\n" % WIDTH)
    out.append("#define VDC_CONFWIN_HEIGHT    %du\n" % HEIGHT)
    out.append("#define VDC_CONFWIN_BYTES     %du\n\n" % FRAME_BYTES)
    out.append("/* 第 0 帧按两个矩形裁剪后的 NV12 摘要（参照解码器的读数，见文件头的说明）。 */\n")
    out.append("#define VDC_CONFWIN_MD5_CROP22 \"%s\"\n" % crop22)
    out.append("#define VDC_CONFWIN_MD5_CROP00 \"%s\"\n" % crop00)
    out.append("#define VDC_CONFWIN_SPS_BYTES %du\n\n" % len(sps))
    out.append("static const uint8_t k_vdc_confwin_f0_416[VDC_CONFWIN_BYTES] = {\n")
    for i in range(0, len(frame), 16):
        chunk = frame[i:i + 16]
        out.append("  " + " ".join("0x%02X," % byte for byte in chunk) + "\n")
    out.append("};\n\n")
    out.append("/* 自制码流的第一个 SPS（NAL 类型 33，%u 字节，四边 conf_win_*_offset 都是 1），"
               "单测用它核对 HEVC\n   裁剪矩形的计算。与上面的第 0 帧同源，换码流时随本文件一起换。 */\n"
               % len(sps))
    out.append("static const uint8_t k_vdc_confwin_sps[VDC_CONFWIN_SPS_BYTES] = {\n")
    for i in range(0, len(sps), 12):
        chunk = sps[i:i + 12]
        out.append("  " + " ".join("0x%02X," % byte for byte in chunk) + "\n")
    out.append("};\n\n#endif /* VDECPROBE_CONFWIN_VECTORS_H */\n")
    return "".join(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    parser = argparse.ArgumentParser(description="generate vdecprobe_confwin_vectors.h")
    parser.add_argument("-o", "--out", default=os.path.join(here, "vdecprobe_confwin_vectors.h"))
    parser.add_argument("--check", action="store_true", help="compare with the existing file")
    parser.add_argument("--ffmpeg", default=None)
    parser.add_argument("--keep", default=None, help="keep the intermediate .hevc in this directory")
    args = parser.parse_args()

    ffmpeg = args.ffmpeg or (FFMPEG_DEFAULT if os.path.exists(FFMPEG_DEFAULT) else "ffmpeg")
    ffprobe = os.path.join(os.path.dirname(ffmpeg), "ffprobe.exe" if ffmpeg.endswith(".exe") else "ffprobe")
    if os.path.dirname(ffmpeg) and not os.path.exists(ffprobe):
        ffprobe = "ffprobe"

    frame, sps, crop22, crop00 = build(ffmpeg, ffprobe, args.keep)
    text = render(frame, sps, crop22, crop00)
    data = text.encode("utf-8").replace(b"\n", b"\r\n")

    if args.check:
        try:
            with open(args.out, "rb") as fh:
                old = fh.read()
        except OSError:
            old = b""
        if old == data:
            print("SELFCHECK OK (%s is up to date, frame %dx%d, sps %d bytes, crop22 %s, crop00 %s)"
                  % (os.path.basename(args.out), WIDTH, HEIGHT, len(sps), crop22, crop00))
            return 0
        print("SELFCHECK FAIL (%s differs from the generated content)" % os.path.basename(args.out))
        return 1

    with open(args.out, "wb") as fh:
        fh.write(data)
    print("SELFCHECK OK (wrote %s, frame %dx%d %d bytes, sps %d bytes, crop22 %s, crop00 %s)"
          % (os.path.basename(args.out), WIDTH, HEIGHT, len(frame), len(sps), crop22, crop00))
    return 0


if __name__ == "__main__":
    sys.exit(main())
