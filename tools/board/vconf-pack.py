# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
"""按码流表把一组一致性码流打成开发板切片要上传的 zip 包。

码流表每行四列（空白分隔）：<组> <码流相对 ext-src 的路径> <整段摘要或 -> <期望输出帧数>；# 起到行尾是注释。
包里每组一个子目录，每份码流旁放：
  <码流>.md5      源目录里有同名加 .md5 的逐帧清单时原样拷入
  <码流>.md5all   整段摘要一行（表里写了摘要时）
  <码流>.frames   期望输出帧数一行
包根另放板上的运行脚本 vconf-md5.ps1 与 manifest.txt（每个文件的字节数与 SHA-256）。
码流只读，取自 ext-src。逐帧清单与整段摘要都没有的行算表写错，退出。
用法：python -I tools/board/vconf-pack.py --list <码流表> --out <zip> [--ext-src <目录>]
"""
import argparse
import hashlib
import pathlib
import re
import sys
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[2]
EXT_DEFAULT = REPO.parent / 'ext-src'
GROUP_RE = re.compile(r'^[a-z0-9][a-z0-9-]*$')
DIGEST_RE = re.compile(r'^[0-9a-f]{32}$')


def fail(msg):
    sys.exit(f'VCONF-PACK FAIL {msg}')


def read_list(path):
    """返回 [(组, 相对路径, 摘要或 None, 帧数)]；行形不对时退出并写出行号。"""
    rows = []
    for no, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = raw.split('#', 1)[0].strip()
        if not line:
            continue
        cols = line.split()
        if len(cols) != 4:
            fail(f'{path.name}:{no}: {len(cols)} column(s), expected 4')
        group, rel, digest, frames = cols
        if not GROUP_RE.match(group):
            fail(f'{path.name}:{no}: group "{group}" is not lower-case letters, digits and "-"')
        if digest != '-' and not DIGEST_RE.match(digest):
            fail(f'{path.name}:{no}: digest "{digest}" is not 32 lower-case hexadecimal digits')
        if not frames.isdigit() or int(frames) == 0:
            fail(f'{path.name}:{no}: frames "{frames}" is not a positive integer')
        rows.append((group, rel, None if digest == '-' else digest, int(frames)))
    if not rows:
        fail(f'{path.name}: no stream rows')
    return rows


def build(rows, ext):
    """返回 [(包内路径, 本机路径或 None, 文本或 None)]。"""
    items = []
    seen = set()
    for group, rel, digest, frames in rows:
        src = ext / rel
        if not src.is_file():
            fail(f'missing {src}')
        arc = f'{group}/{src.name}'
        if arc in seen:
            fail(f'duplicate {arc}')
        seen.add(arc)
        items.append((arc, src, None))
        md5 = src.with_name(src.name + '.md5')
        if md5.is_file():
            items.append((arc + '.md5', md5, None))
        elif digest is None:
            fail(f'{rel}: neither {md5.name} nor a digest in the list')
        if digest is not None:
            items.append((arc + '.md5all', None, digest + '\n'))
        items.append((arc + '.frames', None, f'{frames}\n'))
    items.append(('vconf-md5.ps1', REPO / 'tools' / 'board' / 'vconf-md5.ps1', None))
    return items


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--list', type=pathlib.Path, required=True)
    ap.add_argument('--out', type=pathlib.Path, required=True)
    ap.add_argument('--ext-src', type=pathlib.Path, default=EXT_DEFAULT)
    a = ap.parse_args()
    items = build(read_list(a.list), a.ext_src)
    lines = []
    total = 0
    blobs = []
    for arc, src, text in items:
        data = src.read_bytes() if src is not None else text.encode('ascii')
        total += len(data)
        blobs.append((arc, data))
        lines.append(f'FILE {arc} {len(data)} sha256={hashlib.sha256(data).hexdigest()}')
    a.out.parent.mkdir(parents=True, exist_ok=True)
    tmp = a.out.with_suffix('.zip.tmp')
    with zipfile.ZipFile(tmp, 'w', zipfile.ZIP_DEFLATED) as z:
        for arc, data in blobs:
            z.writestr(arc, data)
        z.writestr('manifest.txt', '\n'.join(lines) + '\n')
    tmp.replace(a.out)
    print(f'VCONF-PACK OK files={len(items)} bytes={total} out={a.out}')


if __name__ == '__main__':
    main()
