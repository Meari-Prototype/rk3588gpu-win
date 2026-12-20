# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：VID-TEST-CONF
r"""把 new-vconf-suite.ps1 -PackTo 生成的套件目录打成开发板切片上传的 zip 包。

包里的布局：
  suite\              套件目录原样（suite.tsv、streams\ 与 refs\）
  run-vconf.ps1       本目录的运行脚本
  compare-vconf.ps1   本目录的比对脚本（缺省读同目录的 vconf-expect.txt）
  vconf-expect.txt    本目录的预期清单
  manifest.txt        以上每个文件一行：SHA-256、字节数、包内路径
切片的 stage 一步把包展开到开发板的固定目录，run 与 compare 两步按包内的相对位置调用，所以脚本与预期清单
随码流一起上传，开发板上不需要另拷。套件目录只读。
用法：python -I tools/vconf/zip-vconf-suite.py --suite <套件目录> --out <zip>
"""
import argparse
import hashlib
import pathlib
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
SCRIPTS = ('run-vconf.ps1', 'compare-vconf.ps1', 'vconf-expect.txt')


def main():
    ap = argparse.ArgumentParser(description='zip a vconf suite directory with the board-side scripts')
    ap.add_argument('--suite', required=True, help='suite directory written by new-vconf-suite.ps1 -PackTo')
    ap.add_argument('--out', required=True, help='zip file to write')
    a = ap.parse_args()
    suite = pathlib.Path(a.suite)
    out = pathlib.Path(a.out)
    if not (suite / 'suite.tsv').is_file():
        sys.exit(f'ZIP-VCONF FAIL no suite.tsv in {suite}')
    items = [(p, 'suite/' + p.relative_to(suite).as_posix()) for p in sorted(suite.rglob('*')) if p.is_file()]
    items += [(HERE / n, n) for n in SCRIPTS]
    lines = [f'{hashlib.sha256(p.read_bytes()).hexdigest()} {p.stat().st_size} {arc}' for p, arc in items]
    out.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for p, arc in items:
            z.write(p, arc)
        z.writestr('manifest.txt', '\n'.join(lines) + '\n')
    print(f'ZIP-VCONF: OK files={len(items) + 1} bytes={out.stat().st_size} -> {out}')


if __name__ == '__main__':
    main()
