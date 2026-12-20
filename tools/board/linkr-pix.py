# Linkr / 采集画面逐像素统计与程序判读（G8：六种 Judge 模式、SCREEN 行、capture.target 块相关识别）
# 用法：
#   兼容原有读数模式：
#     python -I linkr-pix.py <截图.jpg> [layer|solid]
#     python -I linkr-pix.py <截图.jpg> regions <名>:<x0>,<y0>,<x1>,<y1> ...
#   程序判读模式（G8）：
#     python -I linkr-pix.py judge <截图.jpg> --mode <signal|solid|regions|scene|card|match> [选项]
#       退出码：0 = PASS 或 INFO（match 只记录不阻断）；1 = FAIL；2 = INVALID（无信号 <1000B 或坏图）
#   采集目标识别模式（capture.target，G8）：
#     python -I linkr-pix.py identify <采集图.jpg> <目标0>:<板上截屏0> [<目标1>:<板上截屏1> ...]
# 文档：TST-HLP-SCRPT
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
import argparse
import json
import os
import sys
from collections import Counter

import numpy as np
from PIL import Image

SIGNAL_MIN_BYTES = 1000
BASIS_SIGNAL = 'docs/project/board.md:126'
BASIS_SOLID = 'docs/display/hdmi/port0-mode-switch/testing.md:197'
BASIS_REGIONS = 'docs/display/mpo/yuv-planes/testing.md:64'
BASIS_SCENE = 'mesa/tests/capprobe/cap_judge.h'
BASIS_CARD = 'audit-plan-io.md#V2'
BASIS_MATCH = 'audit-plan-io.md#G8'

# cap_judge.h 常量（mesa/tests/capprobe/cap_judge.h）
CAP_BG_RGB = (26, 26, 31)
CAP_BLOCK_RGB = (0, 204, 179)
CAP_BG_TOL = 4
CAP_BLOCK_TOL = 6
CAP_BLACK_MAX = 4
CAP_BLACK_FRAC = 0.99
CAP_APP_BG_FRAC = 0.90
CAP_STALE_BG_FRAC = 0.10
CAP_BLOCK_PIX_MIN = 1152
CAP_BLOCK_PIX_MAX = 3456
CAP_BLOCK_SIDE_MIN = 40
CAP_BLOCK_SIDE_MAX = 56

# V2 几何卡常量（audit-plan-io.md#V2）
CARD_BG_RGB = (64, 64, 64)
CARD_MARKERS_DEFAULT = (
    ('tl', (0, 204, 179)),
    ('tr', (204, 160, 0)),
    ('bl', (96, 96, 224)),
    ('br', (200, 200, 200)),
    ('center', (0, 204, 179)),
)
CARD_MARKER_SIZE = 64
CARD_MARKER_INSET = 32
CARD_DEFAULT_TOL = 4
CARD_DEFAULT_POS_TOL = 2.0


def _fmt_val(val):
    s = str(val)
    if not s:
        return '-'
    if any(ch in s for ch in (' ', '\t', '"', '=')):
        return '"' + s.replace('"', '\\"') + '"'
    return s


def _fmt_kv(prefix, fields):
    parts = [prefix]
    for k, v in fields:
        if v is None:
            continue
        parts.append(f'{k}={_fmt_val(v)}')
    return ' '.join(parts)


def _parse_rgb(text):
    parts = [int(x.strip()) for x in str(text).split(',')]
    if len(parts) != 3 or any(v < 0 or v > 255 for v in parts):
        raise ValueError(f'bad rgb {text!r}, want r,g,b in 0..255')
    return tuple(parts)


def _parse_rect(text):
    parts = [int(x.strip()) for x in str(text).split(',')]
    if len(parts) != 4:
        raise ValueError(f'bad rect {text!r}, want x0,y0,x1,y1')
    return tuple(parts)


def _parse_size(text):
    s = str(text).strip().lower()
    if 'x' not in s:
        raise ValueError(f'bad size {text!r}, want WxH')
    a, b = s.split('x', 1)
    w, h = int(a), int(b)
    if w <= 0 or h <= 0:
        raise ValueError(f'bad size {text!r}, want positive WxH')
    return (w, h)


def _dominant_color(img):
    h, w, _ = img.shape
    q = (img // 32).reshape(-1, 3)
    keys = q[:, 0] * 64 + q[:, 1] * 8 + q[:, 2]
    cnt = Counter(keys.tolist())
    flat = img.reshape(-1, 3)
    top_k, top_n = cnt.most_common(1)[0]
    sel = flat[keys == top_k]
    dom = tuple(int(v) for v in np.median(sel, axis=0))
    share = float(top_n) / float(w * h) * 100.0
    return dom, share, cnt, keys, flat


def _load_image_checked(path):
    if not path or not os.path.isfile(path):
        return None, 0, f'file does not exist: {path}'
    size = os.path.getsize(path)
    if size < SIGNAL_MIN_BYTES:
        return None, size, f'no signal ({size} bytes, want >= {SIGNAL_MIN_BYTES} bytes)'
    try:
        with Image.open(path) as im:
            arr = np.asarray(im.convert('RGB')).astype(np.int32)
    except Exception as exc:
        return None, size, f'unreadable image ({size} bytes): {exc}'
    if arr.ndim != 3 or arr.shape[0] <= 0 or arr.shape[1] <= 0 or arr.shape[2] != 3:
        return None, size, f'empty image dimensions ({arr.shape})'
    return arr, size, ''


def _save_debug_crop(img, rect, debug_dir, filename):
    if not debug_dir:
        return ''
    try:
        os.makedirs(debug_dir, exist_ok=True)
        h, w, _ = img.shape
        if rect is not None:
            x0, y0, x1, y1 = rect
            cx0, cy0 = max(0, int(x0)), max(0, int(y0))
            cx1, cy1 = min(w, int(x1)), min(h, int(y1))
            sub = img[cy0:cy1, cx0:cx1] if (cx1 > cx0 and cy1 > cy0) else img
        else:
            sub = img
        out_path = os.path.join(debug_dir, filename)
        Image.fromarray(np.clip(sub, 0, 255).astype(np.uint8)).save(out_path)
        return out_path
    except Exception:
        return ''


def _scale_rect(rect, img_w, img_h, src_size):
    x0, y0, x1, y1 = rect
    if not src_size:
        return (x0, y0, x1, y1)
    sw, sh = src_size
    sx = float(img_w) / float(sw)
    sy = float(img_h) / float(sh)
    return (int(round(x0 * sx)), int(round(y0 * sy)), int(round(x1 * sx)), int(round(y1 * sy)))


def _signal_invalid_result(mode, size, err_msg):
    lines = [
        _fmt_kv('ENV linkr-pix', [
            ('case', mode),
            ('obj', 'capture'),
            ('field', 'signal'),
            ('want', f'>={SIGNAL_MIN_BYTES}B'),
            ('got', f'{size}B'),
            ('basis', BASIS_SIGNAL),
            ('ctx', err_msg),
        ]),
        _fmt_kv('STAT linkr-pix', [
            ('mode', mode),
            ('bytes', size),
            ('signal', 'no'),
        ]),
        _fmt_kv('JUDGE linkr-pix', [
            ('mode', mode),
            ('verdict', 'INVALID'),
            ('reason', f'{err_msg}; basis: {BASIS_SIGNAL}'),
        ]),
    ]
    return {'verdict': 'INVALID', 'exit_code': 2, 'lines': lines, 'bytes': size}


def judge_signal(path, **_kwargs):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('signal', size, err)
    h, w, _ = img.shape
    dom, share, _, _, _ = _dominant_color(img)
    mean_rgb = tuple(int(v) for v in np.rint(img.reshape(-1, 3).mean(axis=0)))
    lines = [
        _fmt_kv('STAT linkr-pix', [
            ('mode', 'signal'),
            ('bytes', size),
            ('width', w),
            ('height', h),
            ('signal', 'yes'),
            ('mean_rgb', f'{mean_rgb[0]},{mean_rgb[1]},{mean_rgb[2]}'),
            ('dom_rgb', f'{dom[0]},{dom[1]},{dom[2]}'),
            ('dom_share', f'{share:.2f}'),
        ]),
        _fmt_kv('JUDGE linkr-pix', [
            ('mode', 'signal'),
            ('verdict', 'PASS'),
            ('reason', f'valid signal ({w}x{h}, {size} bytes; basis: {BASIS_SIGNAL})'),
        ]),
    ]
    return {'verdict': 'PASS', 'exit_code': 0, 'lines': lines, 'width': w, 'height': h, 'bytes': size}


def judge_solid(path, rgb=None, tol=24, min_share=95.0, rect=None, src_size=None,
                basis=None, debug_dir=''):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('solid', size, err)
    h, w, _ = img.shape
    used_basis = basis or BASIS_SOLID
    crop_rect = (0, 0, w, h)
    if rect is not None:
        sx0, sy0, sx1, sy1 = _scale_rect(rect, w, h, src_size)
        cx0, cy0, cx1, cy1 = max(0, sx0), max(0, sy0), min(w, sx1), min(h, sy1)
        if cx1 <= cx0 or cy1 <= cy0:
            lines = [
                _fmt_kv('ERR linkr-pix', [
                    ('case', 'solid'),
                    ('obj', 'frame'),
                    ('field', 'rect'),
                    ('want', 'non-empty inside frame'),
                    ('got', f'{rect[0]},{rect[1]},{rect[2]},{rect[3]}'),
                    ('basis', used_basis),
                ]),
                _fmt_kv('JUDGE linkr-pix', [
                    ('mode', 'solid'),
                    ('verdict', 'FAIL'),
                    ('reason', f'crop rect {rect} is outside {w}x{h} frame'),
                ]),
            ]
            return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines}
        crop_rect = (cx0, cy0, cx1, cy1)
        sub = img[cy0:cy1, cx0:cx1]
    else:
        sub = img
    dom, dom_share, _, _, flat = _dominant_color(sub)
    mean_rgb = tuple(int(v) for v in np.rint(flat.mean(axis=0)))
    ref = tuple(rgb) if rgb is not None else dom
    ref_arr = np.array(ref, dtype=np.int32)
    near_pct = float((np.abs(flat - ref_arr).max(axis=1) <= int(tol)).mean() * 100.0)
    dom_near_pct = float((np.abs(flat - np.array(dom, dtype=np.int32)).max(axis=1) <= int(tol)).mean() * 100.0)
    dom_diff = int(np.abs(np.array(dom, dtype=np.int32) - ref_arr).max())
    ok = (near_pct >= float(min_share)) and (rgb is None or dom_diff <= int(tol))
    lines = [
        _fmt_kv('STAT linkr-pix', [
            ('mode', 'solid'),
            ('bytes', size),
            ('width', w),
            ('height', h),
            ('rect', f'{crop_rect[0]},{crop_rect[1]},{crop_rect[2]},{crop_rect[3]}'),
            ('dom_rgb', f'{dom[0]},{dom[1]},{dom[2]}'),
            ('dom_share', f'{dom_share:.2f}'),
            ('dom_near_pct', f'{dom_near_pct:.2f}'),
            ('near_pct', f'{near_pct:.2f}'),
            ('tol', int(tol)),
            ('min_share', f'{float(min_share):.2f}'),
            ('mean_rgb', f'{mean_rgb[0]},{mean_rgb[1]},{mean_rgb[2]}'),
            ('want_rgb', f'{ref[0]},{ref[1]},{ref[2]}'),
        ]),
    ]
    if ok:
        lines.append(_fmt_kv('JUDGE linkr-pix', [
            ('mode', 'solid'),
            ('verdict', 'PASS'),
            ('reason', f'solid near_pct={near_pct:.2f}% >= {float(min_share):.2f}% within +-{int(tol)} of {ref[0]},{ref[1]},{ref[2]} (dom={dom[0]},{dom[1]},{dom[2]} {dom_share:.2f}%)'),
        ]))
        return {'verdict': 'PASS', 'exit_code': 0, 'lines': lines, 'near_pct': near_pct, 'dom': dom, 'dom_share': dom_share}
    dump_file = _save_debug_crop(img, crop_rect, debug_dir, 'fail-solid.png')
    err_fields = [
        ('case', 'solid'),
        ('obj', 'frame'),
        ('field', 'solid_share'),
        ('want', f'>={float(min_share):.2f}%(rgb={ref[0]},{ref[1]},{ref[2]},tol={int(tol)})'),
        ('got', f'{near_pct:.2f}%(dom={dom[0]},{dom[1]},{dom[2]},dom_share={dom_share:.2f}%)'),
        ('basis', used_basis),
        ('ctx', f'rect={crop_rect[0]},{crop_rect[1]},{crop_rect[2]},{crop_rect[3]},dom_near={dom_near_pct:.2f}%'),
    ]
    if dump_file:
        err_fields.append(('dump', dump_file))
    lines.append(_fmt_kv('ERR linkr-pix', err_fields))
    lines.append(_fmt_kv('JUDGE linkr-pix', [
        ('mode', 'solid'),
        ('verdict', 'FAIL'),
        ('reason', f'solid near_pct={near_pct:.2f}% < {float(min_share):.2f}% (dom={dom[0]},{dom[1]},{dom[2]} share={dom_share:.2f}%, want {ref[0]},{ref[1]},{ref[2]} +-{int(tol)}; basis: {used_basis})'),
    ]))
    return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines, 'near_pct': near_pct, 'dom': dom, 'dom_share': dom_share}


def judge_regions(path, regions, default_tol=8, src_size=None, basis=None, debug_dir=''):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('regions', size, err)
    h, w, _ = img.shape
    used_basis = basis or BASIS_REGIONS
    if not regions:
        lines = [
            _fmt_kv('ERR linkr-pix', [
                ('case', 'regions'),
                ('obj', 'spec'),
                ('field', 'regions'),
                ('want', '>=1 region'),
                ('got', '0'),
                ('basis', used_basis),
            ]),
            _fmt_kv('JUDGE linkr-pix', [
                ('mode', 'regions'),
                ('verdict', 'FAIL'),
                ('reason', 'no regions supplied to judge'),
            ]),
        ]
        return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines}
    lines = []
    bad_count = 0
    first_bad = ''
    for idx, reg in enumerate(regions):
        rname = str(reg.get('name') or f'r{idx}')
        raw_rect = reg['rect']
        if isinstance(raw_rect, str):
            raw_rect = _parse_rect(raw_rect)
        want_rgb = reg['rgb']
        if isinstance(want_rgb, str):
            want_rgb = _parse_rgb(want_rgb)
        tol = int(reg.get('tol') if reg.get('tol') is not None else default_tol)
        r_basis = str(reg.get('basis') or used_basis)
        r_src = reg.get('src_size') or src_size
        if isinstance(r_src, str) and r_src:
            r_src = _parse_size(r_src)
        sx0, sy0, sx1, sy1 = _scale_rect(raw_rect, w, h, r_src)
        cx0, cy0, cx1, cy1 = max(0, sx0), max(0, sy0), min(w, sx1), min(h, sy1)
        if cx1 <= cx0 or cy1 <= cy0:
            bad_count += 1
            if not first_bad:
                first_bad = f'{rname} outside frame'
            lines.append(_fmt_kv('ERR linkr-pix', [
                ('case', 'regions'),
                ('obj', rname),
                ('field', 'rect'),
                ('want', f'inside {w}x{h}'),
                ('got', f'{sx0},{sy0},{sx1},{sy1}'),
                ('basis', r_basis),
            ]))
            continue
        sub = img[cy0:cy1, cx0:cx1].reshape(-1, 3)
        med = tuple(int(v) for v in np.rint(np.median(sub, axis=0)))
        mean = tuple(int(v) for v in np.rint(sub.mean(axis=0)))
        diff = int(max(abs(med[c] - want_rgb[c]) for c in range(3)))
        lines.append(_fmt_kv('STAT linkr-pix', [
            ('mode', 'regions'),
            ('region', rname),
            ('rect', f'{cx0},{cy0},{cx1},{cy1}'),
            ('median_rgb', f'{med[0]},{med[1]},{med[2]}'),
            ('mean_rgb', f'{mean[0]},{mean[1]},{mean[2]}'),
            ('want_rgb', f'{want_rgb[0]},{want_rgb[1]},{want_rgb[2]}'),
            ('diff', diff),
            ('tol', tol),
            ('pixels', len(sub)),
        ]))
        if diff > tol:
            bad_count += 1
            if not first_bad:
                first_bad = f'{rname} median={med[0]},{med[1]},{med[2]} want={want_rgb[0]},{want_rgb[1]},{want_rgb[2]}+-{tol} (diff={diff})'
            dump_file = _save_debug_crop(img, (cx0, cy0, cx1, cy1), debug_dir, f'fail-region-{rname}.png')
            err_fields = [
                ('case', 'regions'),
                ('obj', rname),
                ('field', 'median_rgb'),
                ('want', f'{want_rgb[0]},{want_rgb[1]},{want_rgb[2]}+-{tol}'),
                ('got', f'{med[0]},{med[1]},{med[2]}'),
                ('basis', r_basis),
                ('ctx', f'rect={cx0},{cy0},{cx1},{cy1},diff={diff},mean={mean[0]},{mean[1]},{mean[2]}'),
            ]
            if dump_file:
                err_fields.append(('dump', dump_file))
            lines.append(_fmt_kv('ERR linkr-pix', err_fields))
    if bad_count == 0:
        lines.append(_fmt_kv('JUDGE linkr-pix', [
            ('mode', 'regions'),
            ('verdict', 'PASS'),
            ('reason', f'all {len(regions)} region(s) within per-channel median tolerance (basis: {used_basis})'),
        ]))
        return {'verdict': 'PASS', 'exit_code': 0, 'lines': lines, 'failed': 0}
    lines.append(_fmt_kv('JUDGE linkr-pix', [
        ('mode', 'regions'),
        ('verdict', 'FAIL'),
        ('reason', f'{bad_count} of {len(regions)} region(s) out of tolerance; first: {first_bad}'),
    ]))
    return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines, 'failed': bad_count}


def judge_scene(path, expect='app', rect=None, src_size=None,
                bg_tol=CAP_BG_TOL, block_tol=CAP_BLOCK_TOL, basis=None, debug_dir=''):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('scene', size, err)
    h, w, _ = img.shape
    used_basis = basis or BASIS_SCENE
    crop_rect = (0, 0, w, h)
    if rect is not None:
        sx0, sy0, sx1, sy1 = _scale_rect(rect, w, h, src_size)
        cx0, cy0, cx1, cy1 = max(0, sx0), max(0, sy0), min(w, sx1), min(h, sy1)
        if cx1 <= cx0 or cy1 <= cy0:
            lines = [
                _fmt_kv('ERR linkr-pix', [
                    ('case', 'scene'),
                    ('obj', 'frame'),
                    ('field', 'rect'),
                    ('want', 'inside frame'),
                    ('got', 'empty'),
                    ('basis', used_basis),
                ]),
                _fmt_kv('JUDGE linkr-pix', [
                    ('mode', 'scene'),
                    ('verdict', 'FAIL'),
                    ('reason', 'region outside frame'),
                ]),
            ]
            return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines}
        crop_rect = (cx0, cy0, cx1, cy1)
        sub = img[cy0:cy1, cx0:cx1]
    else:
        sub = img
    sh, sw, _ = sub.shape
    area = sh * sw
    dom, dom_share, _, _, _ = _dominant_color(sub)
    bg_arr = np.array(CAP_BG_RGB, dtype=np.int32)
    blk_arr = np.array(CAP_BLOCK_RGB, dtype=np.int32)
    is_blk = np.abs(sub - blk_arr).max(axis=2) <= int(block_tol)
    is_bg = (~is_blk) & (np.abs(sub - bg_arr).max(axis=2) <= int(bg_tol))
    is_black = sub.max(axis=2) <= CAP_BLACK_MAX
    black_frac = float(is_black.sum()) / float(area)
    bg_frac = float(is_bg.sum()) / float(area)
    blk_count = int(is_blk.sum())
    bx = by = bw = bh = 0
    bg_outside_frac = bg_frac
    if blk_count > 0:
        ys, xs = np.nonzero(is_blk)
        bx, bx1 = int(xs.min()), int(xs.max())
        by, by1 = int(ys.min()), int(ys.max())
        bw, bh = bx1 - bx + 1, by1 - by + 1
        outside_mask = np.ones((sh, sw), dtype=bool)
        outside_mask[by:by1 + 1, bx:bx1 + 1] = False
        outside_area = int(outside_mask.sum())
        if outside_area > 0:
            bg_outside_frac = float((is_bg & outside_mask).sum()) / float(outside_area)
        else:
            bg_outside_frac = 0.0

    reason_other = ''
    if black_frac >= CAP_BLACK_FRAC:
        scene_cls = 'black'
    elif expect == 'desktop':
        scene_cls = 'other'
    else:
        if (blk_count > 0 and CAP_BLOCK_PIX_MIN <= blk_count <= CAP_BLOCK_PIX_MAX
                and CAP_BLOCK_SIDE_MIN <= bw <= CAP_BLOCK_SIDE_MAX
                and CAP_BLOCK_SIDE_MIN <= bh <= CAP_BLOCK_SIDE_MAX
                and bg_outside_frac >= CAP_APP_BG_FRAC):
            scene_cls = 'app'
        elif bg_frac < CAP_STALE_BG_FRAC:
            scene_cls = 'stale'
        else:
            scene_cls = 'other'
            if blk_count == 0:
                reason_other = 'no cyan block found'
            elif not (CAP_BLOCK_PIX_MIN <= blk_count <= CAP_BLOCK_PIX_MAX):
                reason_other = f'block pixel count {blk_count} outside {CAP_BLOCK_PIX_MIN}..{CAP_BLOCK_PIX_MAX}'
            elif not (CAP_BLOCK_SIDE_MIN <= bw <= CAP_BLOCK_SIDE_MAX and CAP_BLOCK_SIDE_MIN <= bh <= CAP_BLOCK_SIDE_MAX):
                reason_other = f'block bbox {bw}x{bh} outside {CAP_BLOCK_SIDE_MIN}..{CAP_BLOCK_SIDE_MAX}'
            else:
                reason_other = f'background outside block {bg_outside_frac:.4f} < {CAP_APP_BG_FRAC:.2f}'

    ok = (scene_cls != 'black') if expect == 'desktop' else (scene_cls == 'app')
    lines = [
        _fmt_kv('STAT linkr-pix', [
            ('mode', 'scene'),
            ('bytes', size),
            ('width', w),
            ('height', h),
            ('expect', expect),
            ('scene', scene_cls),
            ('bg_frac', f'{bg_frac:.4f}'),
            ('bg_outside_frac', f'{bg_outside_frac:.4f}'),
            ('black_frac', f'{black_frac:.4f}'),
            ('block_px', blk_count),
            ('block_bbox', f'{bx},{by},{bw},{bh}'),
            ('dom_rgb', f'{dom[0]},{dom[1]},{dom[2]}'),
            ('dom_share', f'{dom_share:.2f}'),
        ]),
    ]
    if ok:
        lines.append(_fmt_kv('JUDGE linkr-pix', [
            ('mode', 'scene'),
            ('verdict', 'PASS'),
            ('reason', f'scene={scene_cls} (bg_outside={bg_outside_frac:.4f}, block_px={blk_count}, bbox={bw}x{bh}; basis: {used_basis})'),
        ]))
        return {'verdict': 'PASS', 'exit_code': 0, 'lines': lines, 'scene': scene_cls}

    dump_file = _save_debug_crop(img, crop_rect, debug_dir, 'fail-scene.png')
    want_str = 'non-black' if expect == 'desktop' else 'app'
    ctx = f'bg_frac={bg_frac:.4f},black_frac={black_frac:.4f},block_px={blk_count},dom={dom[0]},{dom[1]},{dom[2]}({dom_share:.2f}%)'
    if reason_other:
        ctx += f',why={reason_other}'
    err_fields = [
        ('case', 'scene'),
        ('obj', 'frame'),
        ('field', 'scene'),
        ('want', want_str),
        ('got', scene_cls),
        ('basis', used_basis),
        ('ctx', ctx),
    ]
    if dump_file:
        err_fields.append(('dump', dump_file))
    lines.append(_fmt_kv('ERR linkr-pix', err_fields))
    lines.append(_fmt_kv('JUDGE linkr-pix', [
        ('mode', 'scene'),
        ('verdict', 'FAIL'),
        ('reason', f'scene is {scene_cls}, want {want_str} (bg_frac={bg_frac:.4f}, block_px={blk_count}, dom={dom[0]},{dom[1]},{dom[2]} {dom_share:.2f}%; basis: {used_basis})'),
    ]))
    return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines, 'scene': scene_cls}


def judge_card(path, src_size=None, tol=CARD_DEFAULT_TOL, pos_tol=CARD_DEFAULT_POS_TOL,
               center_rgb=None, basis=None, debug_dir=''):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('card', size, err)
    h, w, _ = img.shape
    used_basis = basis or BASIS_CARD
    sw, sh = src_size if src_size else (w, h)
    sx = float(w) / float(sw)
    sy = float(h) / float(sh)
    inset = CARD_MARKER_INSET
    msz = CARD_MARKER_SIZE
    marker_specs = [
        ('tl', (inset, inset, inset + msz, inset + msz), CARD_MARKERS_DEFAULT[0][1]),
        ('tr', (sw - inset - msz, inset, sw - inset, inset + msz), CARD_MARKERS_DEFAULT[1][1]),
        ('bl', (inset, sh - inset - msz, inset + msz, sh - inset), CARD_MARKERS_DEFAULT[2][1]),
        ('br', (sw - inset - msz, sh - inset - msz, sw - inset, sh - inset), CARD_MARKERS_DEFAULT[3][1]),
        ('center', (sw // 2 - msz // 2, sh // 2 - msz // 2, sw // 2 + msz // 2, sh // 2 + msz // 2),
         tuple(center_rgb) if center_rgb is not None else CARD_MARKERS_DEFAULT[4][1]),
    ]
    lines = []
    bad = []
    pad_x = max(16, int(round(24 * sx)))
    pad_y = max(16, int(round(24 * sy)))
    exp_area = max(1, int(round(msz * sx)) * int(round(msz * sy)))

    for mname, (mx0, my0, mx1, my1), want_rgb in marker_specs:
        ex0, ey0 = int(round(mx0 * sx)), int(round(my0 * sy))
        ex1, ey1 = int(round(mx1 * sx)), int(round(my1 * sy))
        want_cx = (ex0 + ex1 - 1) / 2.0
        want_cy = (ey0 + ey1 - 1) / 2.0
        wx0, wy0 = max(0, ex0 - pad_x), max(0, ey0 - pad_y)
        wx1, wy1 = min(w, ex1 + pad_x), min(h, ey1 + pad_y)
        win = img[wy0:wy1, wx0:wx1]
        want_arr = np.array(want_rgb, dtype=np.int32)
        mask = np.abs(win - want_arr).max(axis=2) <= int(tol)
        cnt = int(mask.sum())
        if cnt < int(exp_area * 0.5):
            # 取期望盒内的实际中位数，便于立即识别 R/B 交换或整体错位
            inner = img[max(0, ey0):min(h, ey1), max(0, ex0):min(w, ex1)].reshape(-1, 3)
            got_med = tuple(int(v) for v in np.rint(np.median(inner, axis=0))) if len(inner) else (0, 0, 0)
            bad.append(f'{mname}:missing(px={cnt}/{exp_area},inner={got_med})')
            dump_file = _save_debug_crop(img, (wx0, wy0, wx1, wy1), debug_dir, f'fail-card-{mname}.png')
            ef = [
                ('case', 'card'),
                ('obj', f'marker.{mname}'),
                ('field', 'color'),
                ('want', f'{want_rgb[0]},{want_rgb[1]},{want_rgb[2]}+-{int(tol)}'),
                ('got', f'{got_med[0]},{got_med[1]},{got_med[2]}'),
                ('basis', used_basis),
                ('ctx', f'matched_px={cnt},want_px>={int(exp_area * 0.5)},out={w}x{h},src={sw}x{sh}'),
            ]
            if dump_file:
                ef.append(('dump', dump_file))
            lines.append(_fmt_kv('ERR linkr-pix', ef))
            continue
        ys, xs = np.nonzero(mask)
        got_cx = float(wx0) + float(xs.mean())
        got_cy = float(wy0) + float(ys.mean())
        dx = abs(got_cx - want_cx)
        dy = abs(got_cy - want_cy)
        med = tuple(int(v) for v in np.rint(np.median(win[mask], axis=0)))
        lines.append(_fmt_kv('STAT linkr-pix', [
            ('mode', 'card'),
            ('marker', mname),
            ('cx', f'{got_cx:.2f}'),
            ('cy', f'{got_cy:.2f}'),
            ('want_cx', f'{want_cx:.2f}'),
            ('want_cy', f'{want_cy:.2f}'),
            ('dx', f'{dx:.2f}'),
            ('dy', f'{dy:.2f}'),
            ('median_rgb', f'{med[0]},{med[1]},{med[2]}'),
            ('pixels', cnt),
        ]))
        if dx > float(pos_tol) or dy > float(pos_tol):
            bad.append(f'{mname}:shift({dx:.2f},{dy:.2f})')
            dump_file = _save_debug_crop(img, (wx0, wy0, wx1, wy1), debug_dir, f'fail-card-{mname}.png')
            ef = [
                ('case', 'card'),
                ('obj', f'marker.{mname}'),
                ('field', 'centroid'),
                ('want', f'{want_cx:.1f},{want_cy:.1f}+-{float(pos_tol):.1f}'),
                ('got', f'{got_cx:.1f},{got_cy:.1f}'),
                ('basis', used_basis),
                ('ctx', f'dx={dx:.2f},dy={dy:.2f},out={w}x{h},src={sw}x{sh}'),
            ]
            if dump_file:
                ef.append(('dump', dump_file))
            lines.append(_fmt_kv('ERR linkr-pix', ef))

    # 背景采样（避开 5 个标记的中心水平带左右两块，核 404040 底色）
    bg_x0, bg_x1 = max(0, int(w * 0.20)), min(w, int(w * 0.35))
    bg_y0, bg_y1 = max(0, int(h * 0.45)), min(h, int(h * 0.55))
    if bg_x1 > bg_x0 and bg_y1 > bg_y0:
        bg_sub = img[bg_y0:bg_y1, bg_x0:bg_x1].reshape(-1, 3)
        bg_med = tuple(int(v) for v in np.rint(np.median(bg_sub, axis=0)))
        bg_diff = int(max(abs(bg_med[c] - CARD_BG_RGB[c]) for c in range(3)))
        lines.append(_fmt_kv('STAT linkr-pix', [
            ('mode', 'card'),
            ('marker', 'bg'),
            ('median_rgb', f'{bg_med[0]},{bg_med[1]},{bg_med[2]}'),
            ('want_rgb', f'{CARD_BG_RGB[0]},{CARD_BG_RGB[1]},{CARD_BG_RGB[2]}'),
            ('diff', bg_diff),
            ('tol', int(tol)),
        ]))
        if bg_diff > int(tol):
            bad.append(f'bg:rgb={bg_med}')
            lines.append(_fmt_kv('ERR linkr-pix', [
                ('case', 'card'),
                ('obj', 'card.bg'),
                ('field', 'median_rgb'),
                ('want', f'{CARD_BG_RGB[0]},{CARD_BG_RGB[1]},{CARD_BG_RGB[2]}+-{int(tol)}'),
                ('got', f'{bg_med[0]},{bg_med[1]},{bg_med[2]}'),
                ('basis', used_basis),
            ]))

    if not bad:
        lines.append(_fmt_kv('JUDGE linkr-pix', [
            ('mode', 'card'),
            ('verdict', 'PASS'),
            ('reason', f'all 5 geometry card markers and background within centroid +-{float(pos_tol):.1f}px and rgb +-{int(tol)} (basis: {used_basis})'),
        ]))
        return {'verdict': 'PASS', 'exit_code': 0, 'lines': lines}
    lines.append(_fmt_kv('JUDGE linkr-pix', [
        ('mode', 'card'),
        ('verdict', 'FAIL'),
        ('reason', f'geometry card mismatch ({len(bad)}): ' + ', '.join(bad[:3])),
    ]))
    return {'verdict': 'FAIL', 'exit_code': 1, 'lines': lines}


def compute_block_grid(img, cols=32, rows=18):
    h, w, _ = img.shape
    ys = np.linspace(0, h, rows + 1, dtype=int)
    xs = np.linspace(0, w, cols + 1, dtype=int)
    grid = np.zeros((rows, cols, 3), dtype=np.float64)
    for r in range(rows):
        y0, y1 = ys[r], max(ys[r] + 1, ys[r + 1])
        y1 = min(y1, h)
        for c in range(cols):
            x0, x1 = xs[c], max(xs[c] + 1, xs[c + 1])
            x1 = min(x1, w)
            grid[r, c] = img[y0:y1, x0:x1].mean(axis=(0, 1))
    return grid


def compare_block_grids(grid_a, grid_b):
    a = grid_a.reshape(-1)
    b = grid_b.reshape(-1)
    diff = np.abs(a - b)
    mae = float(diff.mean())
    max_diff = float(diff.max())
    sa = float(a.std())
    sb = float(b.std())
    if sa < 2.0 and sb < 2.0:
        # 两张图均为纯色/极低方差时，相关系数无意义，按通道均差映射相似度
        corr = max(0.0, 1.0 - mae / 255.0)
    elif sa < 2.0 or sb < 2.0:
        corr = 0.0
    else:
        corr = float(np.corrcoef(a, b)[0, 1])
        if np.isnan(corr):
            corr = 0.0
    return {'corr': corr, 'mae': mae, 'max_diff': max_diff}


def judge_match(path, ref_path='', basis=None):
    img, size, err = _load_image_checked(path)
    if img is None:
        return _signal_invalid_result('match', size, err)
    h, w, _ = img.shape
    used_basis = basis or BASIS_MATCH
    if not ref_path or not os.path.isfile(ref_path):
        lines = [
            _fmt_kv('STAT linkr-pix', [
                ('mode', 'match'),
                ('bytes', size),
                ('width', w),
                ('height', h),
                ('grid', '32x18'),
                ('ref', 'missing'),
            ]),
            _fmt_kv('JUDGE linkr-pix', [
                ('mode', 'match'),
                ('verdict', 'INFO'),
                ('reason', f'match mode is record-only; reference image missing ({ref_path or "none"})'),
            ]),
        ]
        return {'verdict': 'INFO', 'exit_code': 0, 'lines': lines}
    try:
        with Image.open(ref_path) as rim:
            ref_img = np.asarray(rim.convert('RGB')).astype(np.int32)
    except Exception as exc:
        lines = [
            _fmt_kv('STAT linkr-pix', [
                ('mode', 'match'),
                ('bytes', size),
                ('grid', '32x18'),
                ('ref', 'unreadable'),
            ]),
            _fmt_kv('JUDGE linkr-pix', [
                ('mode', 'match'),
                ('verdict', 'INFO'),
                ('reason', f'match mode is record-only; reference unreadable: {exc}'),
            ]),
        ]
        return {'verdict': 'INFO', 'exit_code': 0, 'lines': lines}
    g1 = compute_block_grid(img, 32, 18)
    g2 = compute_block_grid(ref_img, 32, 18)
    m = compare_block_grids(g1, g2)
    lines = [
        _fmt_kv('STAT linkr-pix', [
            ('mode', 'match'),
            ('bytes', size),
            ('width', w),
            ('height', h),
            ('grid', '32x18'),
            ('corr', f'{m["corr"]:.4f}'),
            ('mae', f'{m["mae"]:.2f}'),
            ('max_diff', f'{m["max_diff"]:.2f}'),
            ('basis', used_basis),
        ]),
        _fmt_kv('JUDGE linkr-pix', [
            ('mode', 'match'),
            ('verdict', 'INFO'),
            ('reason', f'32x18 block-mean match corr={m["corr"]:.4f} mae={m["mae"]:.2f} max_diff={m["max_diff"]:.2f} (record-only, non-blocking)'),
        ]),
    ]
    return {'verdict': 'INFO', 'exit_code': 0, 'lines': lines, **m}


def identify_capture_target(capture_path, candidates, min_corr=0.70, max_mae=45.0):
    img, size, err = _load_image_checked(capture_path)
    if img is None:
        line = _fmt_kv('CAPTURE-TARGET', [
            ('target', 'none'),
            ('reason', 'no-signal'),
            ('bytes', size),
            ('detail', err),
        ])
        return {'target': 'none', 'corr': 0.0, 'mae': 255.0, 'scores': {}, 'lines': [line]}
    if not candidates:
        line = _fmt_kv('CAPTURE-TARGET', [
            ('target', 'none'),
            ('reason', 'no-candidates'),
            ('bytes', size),
        ])
        return {'target': 'none', 'corr': 0.0, 'mae': 255.0, 'scores': {}, 'lines': [line]}
    cap_grid = compute_block_grid(img, 32, 18)
    scores = {}
    best_t = None
    best_corr = -2.0
    best_mae = 999.0
    for tgt, ref_path in candidates:
        if not ref_path or not os.path.isfile(ref_path):
            continue
        try:
            with Image.open(ref_path) as rim:
                ref_img = np.asarray(rim.convert('RGB')).astype(np.int32)
        except Exception:
            continue
        ref_grid = compute_block_grid(ref_img, 32, 18)
        m = compare_block_grids(cap_grid, ref_grid)
        scores[str(tgt)] = m
        if m['corr'] > best_corr or (abs(m['corr'] - best_corr) < 1e-6 and m['mae'] < best_mae):
            best_t = str(tgt)
            best_corr = m['corr']
            best_mae = m['mae']
    score_str = ','.join(f'{t}:{scores[t]["corr"]:.4f}/{scores[t]["mae"]:.1f}' for t in sorted(scores.keys()))
    if best_t is None:
        line = _fmt_kv('CAPTURE-TARGET', [('target', 'none'), ('reason', 'no-readable-grabs'), ('bytes', size)])
        return {'target': 'none', 'corr': 0.0, 'mae': 255.0, 'scores': scores, 'lines': [line]}
    if best_corr < float(min_corr) or best_mae > float(max_mae):
        line = _fmt_kv('CAPTURE-TARGET', [
            ('target', 'none'),
            ('reason', 'low-corr'),
            ('best', best_t),
            ('corr', f'{best_corr:.4f}'),
            ('mae', f'{best_mae:.2f}'),
            ('scores', score_str),
        ])
        return {'target': 'none', 'corr': best_corr, 'mae': best_mae, 'scores': scores, 'lines': [line]}
    line = _fmt_kv('CAPTURE-TARGET', [
        ('target', best_t),
        ('corr', f'{best_corr:.4f}'),
        ('mae', f'{best_mae:.2f}'),
        ('scores', score_str),
    ])
    return {'target': best_t, 'corr': best_corr, 'mae': best_mae, 'scores': scores, 'lines': [line]}


def _parse_region_cli(spec):
    # 格式：name:x0,y0,x1,y1=r,g,b[:tol]
    if ':' not in spec or '=' not in spec:
        raise ValueError(f'bad --region {spec!r}, want name:x0,y0,x1,y1=r,g,b[:tol]')
    name, _, rest = spec.partition(':')
    rect_s, _, color_s = rest.partition('=')
    tol = None
    if ':' in color_s:
        color_s, _, tol_s = color_s.partition(':')
        tol = int(tol_s)
    return {'name': name, 'rect': _parse_rect(rect_s), 'rgb': _parse_rgb(color_s), 'tol': tol}


def _run_judge_cli(argv):
    p = argparse.ArgumentParser(prog='linkr-pix.py judge')
    p.add_argument('image')
    p.add_argument('--mode', required=True, choices=['signal', 'solid', 'regions', 'scene', 'card', 'match'])
    p.add_argument('--rgb', default='')
    p.add_argument('--rect', default='')
    p.add_argument('--tol', type=int, default=None)
    p.add_argument('--min-share', type=float, default=95.0)
    p.add_argument('--region', action='append', default=[])
    p.add_argument('--expect', default='app', choices=['app', 'desktop'])
    p.add_argument('--bg-tol', type=int, default=CAP_BG_TOL)
    p.add_argument('--block-tol', type=int, default=CAP_BLOCK_TOL)
    p.add_argument('--ref', default='')
    p.add_argument('--src-size', default='')
    p.add_argument('--pos-tol', type=float, default=CARD_DEFAULT_POS_TOL)
    p.add_argument('--center-rgb', default='')
    p.add_argument('--basis', default='')
    p.add_argument('--debug-dir', default='')
    p.add_argument('--spec-json', default='')
    args = p.parse_args(argv)

    spec = {}
    if args.spec_json:
        raw_j = args.spec_json
        if raw_j.startswith('@'):
            with open(raw_j[1:], 'r', encoding='utf-8') as f:
                spec = json.load(f)
        else:
            spec = json.loads(raw_j)

    rgb = _parse_rgb(args.rgb) if args.rgb else (_parse_rgb(spec['rgb']) if spec.get('rgb') else None)
    rect = _parse_rect(args.rect) if args.rect else (_parse_rect(spec['rect']) if spec.get('rect') else None)
    src_size = _parse_size(args.src_size) if args.src_size else (_parse_size(spec['src_size']) if spec.get('src_size') else None)
    basis = args.basis or spec.get('basis') or ''
    debug_dir = args.debug_dir or spec.get('debug_dir') or ''

    if args.mode == 'signal':
        res = judge_signal(args.image)
    elif args.mode == 'solid':
        tol = args.tol if args.tol is not None else int(spec.get('tol', 24))
        min_share = args.min_share if args.min_share != 95.0 else float(spec.get('min_share', 95.0))
        res = judge_solid(args.image, rgb=rgb, tol=tol, min_share=min_share, rect=rect,
                          src_size=src_size, basis=basis, debug_dir=debug_dir)
    elif args.mode == 'regions':
        regions = []
        for rs in args.region:
            regions.append(_parse_region_cli(rs))
        for rs in spec.get('regions', []):
            regions.append(rs)
        default_tol = args.tol if args.tol is not None else int(spec.get('tol', 8))
        res = judge_regions(args.image, regions=regions, default_tol=default_tol,
                            src_size=src_size, basis=basis, debug_dir=debug_dir)
    elif args.mode == 'scene':
        expect = spec.get('expect', args.expect)
        bg_tol = int(spec.get('bg_tol', args.bg_tol))
        block_tol = int(spec.get('block_tol', args.block_tol))
        res = judge_scene(args.image, expect=expect, rect=rect, src_size=src_size,
                          bg_tol=bg_tol, block_tol=block_tol, basis=basis, debug_dir=debug_dir)
    elif args.mode == 'card':
        tol = args.tol if args.tol is not None else int(spec.get('tol', CARD_DEFAULT_TOL))
        pos_tol = float(spec.get('pos_tol', args.pos_tol))
        center_rgb = _parse_rgb(args.center_rgb) if args.center_rgb else (_parse_rgb(spec['center_rgb']) if spec.get('center_rgb') else None)
        res = judge_card(args.image, src_size=src_size, tol=tol, pos_tol=pos_tol,
                         center_rgb=center_rgb, basis=basis, debug_dir=debug_dir)
    elif args.mode == 'match':
        ref_path = args.ref or spec.get('ref', '')
        res = judge_match(args.image, ref_path=ref_path, basis=basis)
    else:
        raise SystemExit(2)

    for line in res['lines']:
        print(line)
    sys.exit(res['exit_code'])


def _run_identify_cli(argv):
    p = argparse.ArgumentParser(prog='linkr-pix.py identify')
    p.add_argument('capture')
    p.add_argument('candidates', nargs='*')
    p.add_argument('--min-corr', type=float, default=0.70)
    p.add_argument('--max-mae', type=float, default=45.0)
    args = p.parse_args(argv)
    pairs = []
    for item in args.candidates:
        if ':' not in item:
            raise ValueError(f'bad candidate {item!r}, want <target>:<path>')
        tgt, _, fpath = item.partition(':')
        pairs.append((tgt, fpath))
    res = identify_capture_target(args.capture, pairs, min_corr=args.min_corr, max_mae=args.max_mae)
    for line in res['lines']:
        print(line)
    sys.exit(0)


def _run_legacy_cli(argv):
    path = argv[0]
    mode = argv[1] if len(argv) > 1 else ''
    raw = open(path, 'rb').read()
    if len(raw) < SIGNAL_MIN_BYTES:
        print(f'{path}: {len(raw)} bytes (no signal)')
        sys.exit(0)
    img = np.asarray(Image.open(path).convert('RGB')).astype(np.int32)
    h, w, _ = img.shape
    print(f'{path}: {w}x{h}, {w * h} pixels')

    dom, share, cnt, keys, flat = _dominant_color(img)
    print('top colors (bucket median, count, share):')
    for k, n in cnt.most_common(8):
        sel = flat[keys == k]
        med = tuple(int(v) for v in np.median(sel, axis=0))
        print(f'  {med}  {n}  {n / (w * h) * 100:.2f}%')

    if mode == 'regions':
        for spec in argv[2:]:
            name, _, rect = spec.partition(':')
            try:
                x0, y0, x1, y1 = (int(v) for v in rect.split(','))
            except ValueError:
                print(f'region {name} rect={rect} mean=none pixels=0 (bad rectangle, want x0,y0,x1,y1)')
                continue
            cx0, cy0, cx1, cy1 = max(x0, 0), max(y0, 0), min(x1, w), min(y1, h)
            if cx1 <= cx0 or cy1 <= cy0:
                print(f'region {name} rect={x0},{y0},{x1},{y1} mean=none pixels=0')
                continue
            sub = img[cy0:cy1, cx0:cx1].reshape(-1, 3)
            m = np.rint(sub.mean(axis=0)).astype(int)
            print(f'region {name} rect={x0},{y0},{x1},{y1} mean={m[0]},{m[1]},{m[2]} pixels={len(sub)}')
        sys.exit(0)

    if mode == 'solid':
        dom_arr = np.array(dom, dtype=np.int32)
        near = float((np.abs(flat - dom_arr).max(axis=1) <= 24).mean() * 100.0)
        print(f'solid: most common color {dom} share {share:.2f}%; '
              f'within +-24 per channel {near:.2f}%')
        sys.exit(0)

    def segments(line, axis_name):
        segs = []
        start = 0
        for i in range(1, len(line) + 1):
            if i == len(line) or np.abs(line[i] - line[start]).max() > 60:
                seg = line[start:i]
                segs.append((start, i - 1, tuple(int(v) for v in np.median(seg, axis=0))))
                start = i
        merged = [s for s in segs if s[1] - s[0] >= 3]
        print(f'{axis_name} segments (len >= 4): {len(merged)}')
        for a, b, c in merged[:24]:
            print(f'  {a}..{b} ({b - a + 1}) {c}')

    if mode != 'layer':
        segments(img[h // 2], f'row {h // 2}')
        sys.exit(0)

    regions = [
        ('border left   x0..15      y0..1079', 0, 16, 0, 1080, (255, 0, 255)),
        ('border right  x1904..1919 y0..1079', 1904, 1920, 0, 1080, (255, 0, 255)),
        ('border top    x0..1919    y0..15', 0, 1920, 0, 16, (255, 0, 255)),
        ('border bottom x0..1919    y1064..1079', 0, 1920, 1064, 1080, (255, 0, 255)),
        ('top-left      x16..959    y16..539 red', 16, 960, 16, 540, (255, 0, 0)),
        ('top-right     x960..1903  y16..539 green', 960, 1904, 16, 540, (0, 255, 0)),
        ('bottom-left   x16..959    y540..1063 blue', 16, 960, 540, 1064, (0, 0, 255)),
        ('bottom-right  x960..1903  y540..1063 white', 960, 1904, 540, 1064, (255, 255, 255)),
    ]
    tol = 48
    total_bad = 0
    for name, x0, x1, y0, y1, exp in regions:
        sub = img[y0 + 2:y1 - 2, x0 + 2:x1 - 2] if (y1 - y0 > 6 and x1 - x0 > 6) else img[y0:y1, x0:x1]
        px = sub.reshape(-1, 3)
        med = tuple(int(v) for v in np.median(px, axis=0))
        ok = (np.abs(px - np.array(exp)).max(axis=1) <= tol)
        bad = int((~ok).sum())
        total_bad += bad
        print(f'{name}: median {med} expect {exp}; within +-{tol}: {int(ok.sum())}/{len(px)}')
    print(f'pixels outside tolerance (inner regions): {total_bad}')
    segments(img[270], 'row 270')
    segments(img[810], 'row 810')
    segments(img[:, 480], 'col 480')
    segments(img[:, 1440], 'col 1440')


def main(argv=None):
    args = sys.argv[1:] if argv is None else list(argv)
    if not args:
        print('usage: linkr-pix.py <image> [layer|solid|regions ...] | judge <image> --mode <...> | identify <cap> <t:img>...', file=sys.stderr)
        sys.exit(2)
    if args[0] == 'judge':
        _run_judge_cli(args[1:])
    elif args[0] == 'identify':
        _run_identify_cli(args[1:])
    else:
        _run_legacy_cli(args)


if __name__ == '__main__':
    main()
