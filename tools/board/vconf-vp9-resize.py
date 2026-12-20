# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
"""生成 VID-REG-VP9:resize-inter 切片要上传的码流包 mesa/tests/out/vconf/vp9-resize.zip。

包里放 libvpx 的三组 VP9 码流，每份配一份逐帧 MD5 清单，另放板上的运行脚本与一份清单：
  resize/     vp90-2-21-resize_inter_* 全组 24 份：全部帧是容错帧，第 10 帧起帧间缩放到 1/2 或 3/4
  keyresize/  vp90-2-05-resize.ivf：关键帧变分辨率，降幅超过 2 倍
  regress/    vp90-2-09-aq2、vp90-2-15-segkey_adpq：不是容错帧的分段码流，用作回归
  vconf-md5.ps1、manifest.txt（每个文件的字节数与 SHA-256）
码流取自 ext-src 下的两个目录，只读，来源与许可写在各目录的 SOURCE.md。
用法：python -I tools/board/vconf-vp9-resize.py [--ext-src <目录>] [--out <zip>]
"""
import argparse
import hashlib
import pathlib
import sys
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[2]
EXT_DEFAULT = REPO.parent / 'ext-src'
OUT_DEFAULT = REPO / 'mesa' / 'tests' / 'out' / 'vconf' / 'vp9-resize.zip'
RESIZE_COUNT = 24


def pick(ext):
    """返回 [(包内路径, 本机路径)]；码流与清单缺一份即退出。"""
    resize_dir = ext / 'libvpx-vp9-resize'
    full_dir = ext / 'libvpx-vp9-full'
    groups = {
        'resize': sorted(resize_dir.glob('vp90-2-21-resize_inter_*.webm')),
        'keyresize': [resize_dir / 'vp90-2-05-resize.ivf'],
        'regress': [full_dir / 'vp90-2-09-aq2.webm', full_dir / 'vp90-2-15-segkey_adpq.webm'],
    }
    if len(groups['resize']) != RESIZE_COUNT:
        sys.exit(f'VP9-RESIZE-ZIP FAIL resize_inter streams={len(groups["resize"])} expected={RESIZE_COUNT} in {resize_dir}')
    items = []
    for group, streams in groups.items():
        for s in streams:
            for f in (s, s.with_name(s.name + '.md5')):
                if not f.is_file():
                    sys.exit(f'VP9-RESIZE-ZIP FAIL missing {f}')
                items.append((f'{group}/{f.name}', f))
    items.append(('vconf-md5.ps1', REPO / 'tools' / 'board' / 'vconf-md5.ps1'))
    return items


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--ext-src', type=pathlib.Path, default=EXT_DEFAULT)
    ap.add_argument('--out', type=pathlib.Path, default=OUT_DEFAULT)
    a = ap.parse_args()
    items = pick(a.ext_src)
    lines = []
    total = 0
    for arc, src in items:
        data = src.read_bytes()
        total += len(data)
        lines.append(f'FILE {arc} {len(data)} sha256={hashlib.sha256(data).hexdigest()}')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.out.with_suffix('.zip.tmp')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED) as z:
        for arc, src in items:
            z.write(src, arc)
        z.writestr('manifest.txt', '\n'.join(lines) + '\n')
    tmp.replace(a.out)
    print(f'VP9-RESIZE-ZIP OK files={len(items)} bytes={total} out={a.out}')


if __name__ == '__main__':
    main()
