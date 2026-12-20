#!/usr/bin/env python3
# vid-av1web.py：Edge 播放 AV1 一项（VID-REG-AV1 的 edge-av1web 切片）的片源。在电脑上用本机 FFmpeg 的 libaom-av1
# 生成四段合成片源，核对帧数、时长、码流头与画面的防闪烁读数，写清单，再把片源、清单与板上要用的运行器、页面、
# 盖板脚本打成一个 zip，开发板判据的第一步把它上传到板上展开。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（电脑上，在 gpu-win 目录下）：
#   python -I tools/board/vid-av1web.py              片源不在时生成，已在时只核对；然后写清单、打包
#   python -I tools/board/vid-av1web.py --force      重新生成四段片源
#   python -I tools/board/vid-av1web.py --ffmpeg <ffmpeg.exe>   另给 FFmpeg（缺省见 FFMPEG；ffprobe 取同一目录）
# 产物（不入库）：mesa/tests/out/vidapps/av1web/ 下四段 .mp4 与清单 av1web-manifest.txt；
#   mesa/tests/out/vidapps/av1web.zip（判据 Upload 所相对的目录是 mesa/tests/out）。颗粒表写在 --work 目录（缺省 tmp/vid-av1web/）。
# 运行器、页面或盖板脚本改过之后要再运行一次：zip 里放的是打包那一刻的副本。
# 末行：AV1WEB PASS <n> clip(s), zip <路径> <字节数> bytes；有不符时 AV1WEB FAIL <n> problem(s)，退出码 1。
#
# 画面（防闪烁规则见 docs/testing/display-safety.md，判读见 docs/video/testing/apps/design.md 的"AV1 网页片源"）：
#   背景是深灰的余弦渐变：亮度 40 + 20·(1 - cos(2π·(x/W + n/300))) + 16·y/H（8 位刻度，10 位乘 4），只有灰色，
#   每帧向左平移 W/300 像素，300 帧走完一个周期，首尾相接；每个像素每帧的变化不到 0.5 级。
#   标记是一个 48×48、亮度 180 的灰色方块，水平每帧 4 像素、垂直每帧约 2.7 像素往返，周期 300 帧与 150 帧。
#   胶片颗粒只加在两段上，颗粒表把亮度噪声限在 ±8 级以内（8 位刻度）、色度减半，均值接近 0。
#   画面不得有整屏换色、红色交替、高对比条纹或边长超过 64 像素的变化：闪烁画面会诱发光敏性癫痫。
import argparse
import hashlib
import re
import subprocess
import sys
import zipfile
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parents[2]
FFMPEG = REPO.parent / 'ext-src' / 'ffmpeg-win64' / 'ffmpeg-master-latest-win64-gpl' / 'bin' / 'ffmpeg.exe'
OUT = REPO / 'mesa' / 'tests' / 'out' / 'vidapps' / 'av1web'
ZIP = REPO / 'mesa' / 'tests' / 'out' / 'vidapps' / 'av1web.zip'
WORK = REPO / 'tmp' / 'vid-av1web'
MANIFEST = 'av1web-manifest.txt'
# 随片源进 zip 的板上文件：运行器、播放页与它的公共脚本、盖板（画屏脚本）。
BOARD_FILES = [
    REPO / 'tools' / 'board' / 'vid-apps.ps1',
    REPO / 'mesa' / 'tests' / 'vidapps' / 'vid-play.html',
    REPO / 'mesa' / 'tests' / 'vidapps' / 'vid-common.js',
    REPO / 'tools' / 'board' / 'paint-screen.ps1',
]

FPS = 30
FRAMES = 300
GOP = 150
# 四段按位深、胶片颗粒与分辨率三个因素各取两档，每个因素的两档各出现两次：8 位输出 NV12、10 位输出 P010；
# 颗粒由 VDPU981 的后处理器施加；1080p 用两列 tile，解码器级布局按尺寸、位深与 tile 列数分配。
CLIPS = [
    {'name': 'av1web-720p-8bit.mp4', 'w': 1280, 'h': 720, 'bits': 8, 'grain': False, 'tile_log2': 0},
    {'name': 'av1web-1080p-8bit-grain.mp4', 'w': 1920, 'h': 1080, 'bits': 8, 'grain': True, 'tile_log2': 1},
    {'name': 'av1web-720p-10bit-grain.mp4', 'w': 1280, 'h': 720, 'bits': 10, 'grain': True, 'tile_log2': 0},
    {'name': 'av1web-1080p-10bit.mp4', 'w': 1920, 'h': 1080, 'bits': 10, 'grain': False, 'tile_log2': 1},
]

# libaom 的颗粒表（格式见 libaom aom_dsp/grain_table.c 的文件头，与本机 FFmpeg 所带的 libaom v3.15.3 同一版本）。
# p 行依次是 ar_coeff_lag、ar_coeff_shift、grain_scale_shift、scaling_shift、chroma_scaling_from_luma、overlap_flag、
# cb_mult、cb_luma_mult、cb_offset、cr_mult、cr_luma_mult、cr_offset。亮度缩放值处处为 32、scaling_shift 为 9：
# 颗粒模板的取值限在 -128～127（8 位刻度），噪声不超过 128·32/512 = 8 级（参照解码器 libdav1d 解出的样本值实测：
# 8 位 8 级，10 位 32 级即 8 位刻度 8 级）；色度缩放值 16，减半。
# lag 为 1，四个亮度自回归系数与两组色度系数都取小正值（除以 2^7），走到硬件的自回归滤波而不放大噪声。
GRAIN_TABLE = (
    'filmgrn1\n'
    'E 0 9223372036854775807 1 7391 1\n'
    '\tp 1 7 0 9 0 1 128 192 256 128 192 256\n'
    '\tsY 2  0 32 255 32\n'
    '\tsCb 2 0 16 255 16\n'
    '\tsCr 2 0 16 255 16\n'
    '\tcY 4 8 4 8\n'
    '\tcCb 2 4 2 4 0\n'
    '\tcCr 2 4 2 4 0\n'
)
GRAIN_MAX_8 = 8
# 防闪烁读数的口径：相邻两帧亮度差超过 24 级（8 位刻度，10 位为 96）的像素算"变了"，取颗粒上限 8 级的两倍再加 8 级，
# 使颗粒不计入；每对相邻帧（含末帧接回首帧）变了的像素不超过 64×64（边长超过 64 像素的区域按大面积算）。
CHANGE_T_8 = 24
CHANGE_LIMIT = 64 * 64
# 标记的外框：亮度不低于 140 级（8 位刻度）的像素。背景最亮 96 级加颗粒 8 级，标记 180 级减颗粒 8 级，两边不重叠。
MARK_T_8 = 140


def geq_filter(bits):
    """lavfi 的 geq：背景是平移的余弦渐变，标记是往返的 48×48 方块；色度为中性值，没有颜色。"""
    k = 1 if bits == 8 else 4

    def tri(u):
        return f'(1-abs(mod({u},2)-1))'

    cx = f'(W/2+300*(2*{tri("N/150")}-1))'
    cy = f'(H/2+100*(2*{tri("N/75")}-1))'
    mark = f'lt(abs(X-{cx}),24)*lt(abs(Y-{cy}),24)'
    bg = f'{40 * k}+{20 * k}*(1-cos(2*PI*(X/W+N/{FRAMES})))+{16 * k}*Y/H'
    c = 128 * k
    return f"geq=lum='if({mark},{180 * k},{bg})':cb={c}:cr={c}"


def pix_fmt(bits):
    return 'yuv420p' if bits == 8 else 'yuv420p10le'


def run(cmd, cwd=None):
    p = subprocess.run(cmd, cwd=cwd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    return p.returncode, p.stdout, p.stderr


def encode(ffmpeg, clip, out, work):
    src = f"color=c=black:s={clip['w']}x{clip['h']}:r={FPS}:d={FRAMES / FPS:g},format={pix_fmt(clip['bits'])},{geq_filter(clip['bits'])}"
    cmd = [str(ffmpeg), '-hide_banner', '-nostdin', '-loglevel', 'error', '-y', '-f', 'lavfi', '-i', src,
           '-frames:v', str(FRAMES), '-c:v', 'libaom-av1', '-cpu-used', '6', '-row-mt', '1',
           '-tile-columns', str(clip['tile_log2']), '-tile-rows', '0', '-crf', '30', '-b:v', '0',
           '-g', str(GOP), '-keyint_min', str(GOP)]
    if clip['grain']:
        # aom-params 用冒号分隔各项，盘符里的冒号会被拆开：颗粒表放在工作目录，以相对名传入。
        cmd += ['-aom-params', 'film-grain-table=av1web-grain.tbl']
    cmd += ['-pix_fmt', pix_fmt(clip['bits']), '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709',
            '-color_trc', 'bt709', '-movflags', '+faststart', '-an', str(out)]
    print(f"encode {clip['name']}: {' '.join(cmd[9:])}", flush=True)
    rc, _, err = run(cmd, cwd=work)
    return rc, err.strip()


TRACE_FIELD = re.compile(r'^\[trace_headers @ [^\]]+\]\s+\d+\s+(\S+)\s+[01]+\s+=\s+(-?\d+)\s*$')


def trace(ffmpeg, path):
    """trace_headers 逐个 OBU 打出的语法元素。返回序列头的字段与每个帧头（不含冗余帧头）的字段表。"""
    rc, _, err = run([str(ffmpeg), '-hide_banner', '-nostdin', '-loglevel', 'info', '-i', str(path), '-c', 'copy',
                      '-bsf:v', 'trace_headers', '-f', 'null', '-'])
    seq, frames, obu, cur = {}, [], None, None
    for line in err.splitlines():
        m = TRACE_FIELD.match(line)
        if not m:
            continue
        name, val = m.group(1), int(m.group(2))
        if name == 'obu_type':
            obu, cur = val, None
            continue
        if obu == 1:
            seq.setdefault(name, val)
        elif obu in (3, 6):
            # 帧头（OBU_FRAME_HEADER = 3）与带 tile 的帧（OBU_FRAME = 6）；冗余帧头（7）不计。
            if name == 'show_existing_frame':
                cur = {'show_existing_frame': val}
                frames.append(cur)
            elif cur is not None:
                cur.setdefault(name, val)
    return rc, seq, frames


def count_frames(frames):
    coded = [f for f in frames if f['show_existing_frame'] == 0]
    shown_coded = sum(1 for f in coded if f.get('show_frame') == 1)
    existing = sum(1 for f in frames if f['show_existing_frame'] == 1)
    return {
        'coded': len(coded),
        'shown': shown_coded + existing,
        'hidden': len(coded) - shown_coded,
        'showexisting': existing,
        'keyframes': sum(1 for f in coded if f.get('frame_type') == 0),
        'grainframes': sum(1 for f in coded if f.get('apply_grain') == 1),
        'tilecols': sorted({1 << f['tile_cols_log2'] for f in coded if 'tile_cols_log2' in f}),
    }


def probe(ffmpeg, path):
    ffprobe = ffmpeg.with_name('ffprobe.exe' if ffmpeg.suffix.lower() == '.exe' else 'ffprobe')
    rc, out, err = run([str(ffprobe), '-v', 'error', '-count_frames', '-select_streams', 'v:0', '-show_entries',
                        'stream=codec_name,profile,width,height,pix_fmt,nb_read_frames,r_frame_rate:format=duration',
                        '-of', 'default=nw=1', str(path)])
    kv = {}
    for line in out.splitlines():
        if '=' in line:
            k, v = line.split('=', 1)
            kv.setdefault(k.strip(), v.strip())
    return rc, kv, err.strip()


def read_exact(stream, n):
    buf = bytearray(n)
    view = memoryview(buf)
    got = 0
    while got < n:
        r = stream.readinto(view[got:])
        if not r:
            return None
        got += r
    return buf


def decode_luma(ffmpeg, path, clip, grain=True):
    """libdav1d 解出原样的 4:2:0 帧（不做范围换算），逐帧产出亮度平面的 int32 数组，取值即码流里的样本值。
    grain 为假时导出颗粒参数而不施加（得到不带颗粒的输出）。"""
    fmt = pix_fmt(clip['bits'])
    cmd = [str(ffmpeg), '-hide_banner', '-nostdin', '-loglevel', 'error', '-c:v', 'libdav1d']
    if not grain:
        cmd += ['-export_side_data', 'film_grain']
    cmd += ['-i', str(path), '-f', 'rawvideo', '-pix_fmt', fmt, '-']
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    bps = 1 if clip['bits'] == 8 else 2
    luma = clip['w'] * clip['h']
    size = luma * bps * 3 // 2
    dtype = np.uint8 if clip['bits'] == 8 else np.dtype('<u2')
    try:
        while True:
            b = read_exact(p.stdout, size)
            if b is None:
                break
            yield np.frombuffer(b, dtype=dtype, count=luma).reshape(clip['h'], clip['w']).astype(np.int32)
    finally:
        p.stdout.close()
        p.wait()


def picture_stats(ffmpeg, path, clip):
    """防闪烁读数：相邻两帧变了的像素数（含末帧接回首帧）、帧均值、标记外框、颗粒的最大幅度。"""
    k = 1 if clip['bits'] == 8 else 4
    t, mark_t = CHANGE_T_8 * k, MARK_T_8 * k
    n, first, prev = 0, None, None
    changed_max, mark_w, mark_h, means, grain_max = 0, 0, 0, [], 0
    plain = decode_luma(ffmpeg, path, clip, grain=False) if clip['grain'] else None
    for y in decode_luma(ffmpeg, path, clip):
        n += 1
        if first is None:
            first = y
        if prev is not None:
            changed_max = max(changed_max, int(np.count_nonzero(np.abs(y - prev) > t)))
        prev = y
        means.append(float(y.mean()) / k)
        rows = np.nonzero((y >= mark_t).any(axis=1))[0]
        cols = np.nonzero((y >= mark_t).any(axis=0))[0]
        if rows.size:
            mark_h = max(mark_h, int(rows[-1] - rows[0] + 1))
            mark_w = max(mark_w, int(cols[-1] - cols[0] + 1))
        if plain is not None:
            q = next(plain, None)
            if q is not None:
                grain_max = max(grain_max, int(np.abs(y - q).max()))
    if plain is not None:
        plain.close()
    if first is not None and prev is not None and n > 1:
        changed_max = max(changed_max, int(np.count_nonzero(np.abs(first - prev) > t)))
    steps = [abs(b - a) for a, b in zip(means, means[1:] + means[:1])] if means else [0.0]
    return {
        'decoded': n, 'changed_max': changed_max, 'change_t': t, 'mark_w': mark_w, 'mark_h': mark_h,
        'mean_min': min(means) if means else 0.0, 'mean_max': max(means) if means else 0.0,
        'mean_step_max': max(steps), 'grain_max': grain_max,
    }


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def tool_versions(ffmpeg):
    _, out, _ = run([str(ffmpeg), '-hide_banner', '-version'])
    ff = out.splitlines()[0] if out else 'ffmpeg version unknown'
    _, _, err = run([str(ffmpeg), '-hide_banner', '-nostdin', '-loglevel', 'verbose', '-f', 'lavfi', '-i',
                     'color=c=black:s=64x64:r=30:d=0.1,format=yuv420p', '-c:v', 'libaom-av1', '-cpu-used', '8', '-f', 'null', '-'])
    m = re.search(r'\[libaom-av1 @ [^\]]+\] (v\d+\.\d+\.\d+\S*)', err)
    return ff, (m.group(1) if m else 'unknown')


def check_clip(ffmpeg, clip, path, problems):
    """核对一段片源，返回清单的两行（CLIP 与 P0）；不符的各项加进 problems。"""
    name = clip['name']

    def want(cond, text):
        if not cond:
            problems.append(f'{name}: {text}')

    rc, seq, frames = trace(ffmpeg, path)
    want(rc == 0, f'trace_headers exit {rc}')
    c = count_frames(frames)
    bits = 10 if seq.get('high_bitdepth') == 1 else 8
    want(seq.get('seq_profile') == 0, f"seq_profile {seq.get('seq_profile')} (want 0, Main)")
    want(bits == clip['bits'], f"bit depth {bits} (want {clip['bits']})")
    want(seq.get('film_grain_params_present') == int(clip['grain']),
         f"film_grain_params_present {seq.get('film_grain_params_present')} (want {int(clip['grain'])})")
    want(c['shown'] == FRAMES, f"shown frames {c['shown']} (want {FRAMES})")
    want(c['tilecols'] == [1 << clip['tile_log2']], f"tile columns {c['tilecols']} (want [{1 << clip['tile_log2']}])")
    want((c['grainframes'] > 0) == clip['grain'], f"frames with apply_grain=1: {c['grainframes']}")
    prc, kv, perr = probe(ffmpeg, path)
    want(prc == 0, f'ffprobe exit {prc}: {perr}')
    want(kv.get('nb_read_frames') == str(FRAMES), f"ffprobe nb_read_frames {kv.get('nb_read_frames')} (want {FRAMES})")
    want(kv.get('width') == str(clip['w']) and kv.get('height') == str(clip['h']),
         f"ffprobe size {kv.get('width')}x{kv.get('height')}")
    try:
        dur = float(kv.get('duration', 'nan'))
    except ValueError:
        dur = float('nan')
    want(abs(dur - FRAMES / FPS) <= 0.05, f'duration {dur} s (want {FRAMES / FPS:g} s)')
    s = picture_stats(ffmpeg, path, clip)
    want(s['decoded'] == FRAMES, f"libdav1d decoded {s['decoded']} frames (want {FRAMES})")
    want(s['changed_max'] <= CHANGE_LIMIT,
         f"{s['changed_max']} pixels change by more than {s['change_t']} between two frames (limit {CHANGE_LIMIT})")
    want(0 < s['mark_w'] <= 64 and 0 < s['mark_h'] <= 64, f"marker box {s['mark_w']}x{s['mark_h']} (want 1..64)")
    k = 1 if clip['bits'] == 8 else 4
    if clip['grain']:
        want(0 < s['grain_max'] <= GRAIN_MAX_8 * k, f"grain amplitude {s['grain_max']} (want 1..{GRAIN_MAX_8 * k})")
    level = seq.get('seq_level_idx[0]', -1)
    tiles = f"{1 << clip['tile_log2']}x1"
    line = (f"CLIP {name} size={clip['w']}x{clip['h']} bitdepth={bits} grain={int(clip['grain'])} tiles={tiles} "
            f"level={level} frames={FRAMES} shown={c['shown']} coded={c['coded']} hidden={c['hidden']} "
            f"showexisting={c['showexisting']} keyframes={c['keyframes']} duration={dur:.3f} "
            f"bytes={path.stat().st_size} sha256={sha256(path)}")
    p0 = (f"P0 {name} changed_px_max={s['changed_max']} above={s['change_t']} limit={CHANGE_LIMIT} "
          f"marker={s['mark_w']}x{s['mark_h']} grain_max={s['grain_max']} mean_min={s['mean_min']:.1f} "
          f"mean_max={s['mean_max']:.1f} mean_step_max={s['mean_step_max']:.3f}")
    return line, p0


def main():
    ap = argparse.ArgumentParser(description='Make the four synthetic AV1 clips for the Edge AV1 board slice and pack them.')
    ap.add_argument('--ffmpeg', type=Path, default=FFMPEG)
    ap.add_argument('--out', type=Path, default=OUT)
    ap.add_argument('--zip', type=Path, default=ZIP)
    ap.add_argument('--work', type=Path, default=WORK)
    ap.add_argument('--force', action='store_true', help='encode the clips again even if they exist')
    a = ap.parse_args()
    if not a.ffmpeg.is_file():
        print(f'AV1WEB FAIL ffmpeg not found: {a.ffmpeg}')
        return 1
    a.out.mkdir(parents=True, exist_ok=True)
    a.work.mkdir(parents=True, exist_ok=True)
    (a.work / 'av1web-grain.tbl').write_text(GRAIN_TABLE, encoding='ascii', newline='\n')
    problems = []
    for clip in CLIPS:
        path = a.out / clip['name']
        if a.force or not path.is_file():
            rc, err = encode(a.ffmpeg, clip, path, a.work)
            if rc != 0 or not path.is_file():
                problems.append(f"{clip['name']}: ffmpeg exit {rc}: {err[-400:]}")
    if problems:
        for p in problems:
            print(f'PROBLEM {p}')
        print(f'AV1WEB FAIL {len(problems)} problem(s)')
        return 1
    ff, aom = tool_versions(a.ffmpeg)
    lines = [f'# av1web manifest written by tools/board/vid-av1web.py; {ff}; libaom {aom}',
             '# CLIP: shown = frames shown by a decoder; coded = frames to decode (one hardware job each; '
             'show_existing_frame needs none)']
    for clip in CLIPS:
        line, p0 = check_clip(a.ffmpeg, clip, a.out / clip['name'], problems)
        print(line)
        print(p0, flush=True)
        lines += [line, p0]
    (a.out / MANIFEST).write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    for p in problems:
        print(f'PROBLEM {p}')
    if problems:
        print(f'AV1WEB FAIL {len(problems)} problem(s)')
        return 1
    a.zip.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(a.zip, 'w', compression=zipfile.ZIP_DEFLATED) as z:
        for f in [a.out / c['name'] for c in CLIPS] + [a.out / MANIFEST] + BOARD_FILES:
            z.write(f, f.name)
            print(f'ZIP {f.name} {f.stat().st_size} bytes sha256={sha256(f)}')
    print(f'AV1WEB PASS {len(CLIPS)} clip(s), zip {a.zip} {a.zip.stat().st_size} bytes')
    return 0


if __name__ == '__main__':
    sys.exit(main())
