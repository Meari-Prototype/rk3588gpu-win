#!/usr/bin/env python3
# gen-disp-calc-decls.py：按 driver/dispout_calc.c 与 driver/dispout_calc_*.c 里非 static 函数的定义，整份生成
# driver/dispout_calc_decls.h。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 显示纯函数的原型只有这一份：dispout_calc.h 在 _NTDDK_ || RKG_DISP_CALC_PROTOTYPES 段里包含生成的头，内核（经
# dispout.h）、dispout_calc.c 自己与主机单测都经 dispout_calc.h 看到它，定义与声明不一致时定义所在文件的编译直接报错。
# 源是 driver/dispout_calc.c，再接按文件名排好序的 driver/dispout_calc_*.c；driver/dispout_wb.h 已声明的名字
# （RkgDispCalcWb*）跳过，不重复声明。脚本整份写目标文件，不读写 dispout_calc.h。
#
# 用法（工作树根目录）：
#   python -I tools/gen-disp-calc-decls.py                重写 driver/dispout_calc_decls.h；内容没变时不写文件
#   python -I tools/gen-disp-calc-decls.py --check        只核对：一致回 0；不一致或目标不存在回 1，并写出第一处差异
#   python -I tools/gen-disp-calc-decls.py --out <路径>   写到（或 --check 核对）给的路径；--root <树> 换树根
# 两个源（或同一个源的两处）定义了同名函数，或缺 dispout_calc.c、dispout_wb.h 时回 2，什么都不写（--check 也一样）。
# 比较时 CRLF 按 LF 算；写文件时目标已存在就沿用它的换行，不存在就沿用 dispout_calc.c 的换行。
#
# 认的定义写法（本项目的格式，见 tools/fmtcheck.py）：返回类型独占一行、从第 0 列起，下一行是"函数名 (参数"，
# 参数可以跨行，右括号之后的下一行是"{"。返回类型带 static 的不收；以 ");" 结尾的是前置声明，跳过，从它的下一行
# 接着找。每个源一节，源内按定义在文件里的先后排；每个原型一行，超过 120 列时在逗号后折行，续行对齐左括号之后的
# 第一列。dispout_wb.h 里认的声明：删掉注释与预处理行之后，从第 0 列起、以 ");" 结尾的声明；全大写的名字（宏）不算。
import argparse
import glob
import os
import re
import sys

WIDTH = 120
HEAD = (
    '// dispout_calc_decls.h：dispout_calc.c 与 dispout_calc_*.c 里非 static 函数的原型。\n'
    '// 文档：DSP\n'
    '// SPDX-License-Identifier: MIT\n'
    '// Copyright (c) 2026 Meari\n'
    '//\n'
    '// 由 tools/gen-disp-calc-decls.py 生成，不手改：改了定义的签名或增删函数之后重跑它（--check 只核对）。\n'
    '// 只由 dispout_calc.h 在 _NTDDK_ || RKG_DISP_CALC_PROTOTYPES 段里包含，原型用到的类型都定义在包含点之前，\n'
    '// 不单独包含本头。dispout_wb.h 已声明的名字（RkgDispCalcWb*）不在这里重复。用途与约束写在各定义之前。\n'
    '#ifndef DISPOUT_CALC_DECLS_H\n'
    '#define DISPOUT_CALC_DECLS_H\n')
TAIL = '#endif  // DISPOUT_CALC_DECLS_H\n'


def definitions(src):
  """回 [(返回类型, 函数名, 参数串, 行号)]，按定义的先后；行号从 1 起，是"函数名 (参数"那一行。
  参数串已把换行与多余空白收成一个空格。"""
  lines = src.split('\n')
  out = []
  i = 1
  while i < len(lines):
    m = re.match(r'^([A-Za-z_]\w*) \((.*)$', lines[i])
    prev = lines[i - 1]
    if m and prev and not prev.startswith(('//', '#', ' ', '\t')) and not prev.rstrip().endswith((';', '}', ',')):
      j = i
      sig = m.group(2)
      while not sig.rstrip().endswith((')', ';')) and j + 1 < len(lines):
        j += 1
        sig += ' ' + lines[j].strip()
      if sig.rstrip().endswith(';'):
        i = j + 1   # 前置声明（可能跨行）：跳过，从它的下一行接着找，下一条定义不被吞
        continue
      if j + 1 < len(lines) and lines[j + 1].startswith('{'):
        typ = ' '.join(prev.split())
        if 'static' not in typ.split():
          params = ' '.join(sig.rstrip()[:-1].split())
          out.append((typ, m.group(1), params, i + 1))
      i = j
    i += 1
  return out


def declared(hdr):
  """回头文件里已声明的函数名集合：删掉注释与预处理行（含续行）之后，从第 0 列起、以 ");" 结尾的声明；
  全大写的名字（宏）不算。"""
  text = re.sub(r'//[^\n]*', '', hdr)
  text = re.sub(r'/\*.*?\*/', ' ', text, flags=re.S)
  kept = []
  cont = False
  for line in text.split('\n'):
    if cont or line.lstrip().startswith('#'):
      cont = line.rstrip().endswith('\\')
      continue
    kept.append(line)
  names = set()
  for m in re.finditer(r'(?m)^[A-Za-z_][\w \t\*]*?\b([A-Za-z_]\w*)\s*\([^;{}]*\)\s*;', '\n'.join(kept)):
    if not m.group(1).isupper():
      names.add(m.group(1))
  return names


def prototype(typ, name, params):
  """一个原型，按 WIDTH 列折行。"""
  head = (typ + name) if typ.endswith('*') else (typ + ' ' + name)
  head += '('
  parts = [p.strip() for p in params.split(',')] if params else ['void']
  indent = ' ' * len(head)
  lines = []
  cur = head
  for k, p in enumerate(parts):
    piece = p + (', ' if k + 1 < len(parts) else ');')
    if cur != head and cur != indent and len(cur) + len(piece.rstrip()) > WIDTH:
      lines.append(cur.rstrip())
      cur = indent
    cur += piece
  lines.append(cur.rstrip())
  return '\n'.join(lines)


def read(path):
  with open(path, encoding='utf-8', newline='') as f:
    return f.read()


def sources(root):
  """回 [(相对路径, 绝对路径)]：driver/dispout_calc.c 在前，再接按文件名排好序的 driver/dispout_calc_*.c。"""
  drv = os.path.join(root, 'driver')
  rest = sorted(glob.glob(os.path.join(drv, 'dispout_calc_*.c')), key=os.path.basename)
  return [('driver/' + os.path.basename(p), p) for p in [os.path.join(drv, 'dispout_calc.c')] + rest]


def render(root):
  """回 (文本, 原型数, 错误行表)。文本按 LF；错误行表非空时文本为 None，调用方回 2。"""
  srcs = sources(root)
  wb_path = os.path.join(root, 'driver', 'dispout_wb.h')
  missing = [p for p in (srcs[0][1], wb_path) if not os.path.isfile(p)]
  if missing:
    return None, 0, ['gen-disp-calc-decls: %s is missing' % p for p in missing]
  skip = declared(read(wb_path).replace('\r\n', '\n'))
  seen = {}
  errors = []
  blocks = []
  count = 0
  for rel, path in srcs:
    protos = []
    for typ, name, params, line in definitions(read(path).replace('\r\n', '\n')):
      if name in seen:
        errors.append('gen-disp-calc-decls: %s defined in both %s:%d and %s:%d' % ((name,) + seen[name] + (rel, line)))
        continue
      seen[name] = (rel, line)
      if name not in skip:
        protos.append(prototype(typ, name, params))
    count += len(protos)
    blocks.append('// ---- %s ----\n' % rel + ''.join(p + '\n' for p in protos))
  if errors:
    return None, 0, errors
  return HEAD + '\n' + '\n'.join(blocks) + '\n' + TAIL, count, []


def main(argv=None):
  ap = argparse.ArgumentParser(description='generate driver/dispout_calc_decls.h from the definitions in '
                                           'driver/dispout_calc.c and driver/dispout_calc_*.c')
  ap.add_argument('--check', action='store_true', help='only compare, exit 1 when the file is out of date or missing')
  ap.add_argument('--root', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
  ap.add_argument('--out', help='output file (default <root>/driver/dispout_calc_decls.h)')
  a = ap.parse_args(argv)
  out_path = a.out or os.path.normpath(os.path.join(a.root, 'driver', 'dispout_calc_decls.h'))
  new, count, errors = render(a.root)
  if errors:
    for e in errors:
      print(e)
    return 2
  raw = read(out_path) if os.path.isfile(out_path) else None
  old = raw.replace('\r\n', '\n') if raw is not None else None
  if old == new:
    print('gen-disp-calc-decls: up to date (%d prototype(s))' % count)
    return 0
  if a.check:
    if old is None:
      print('gen-disp-calc-decls: OUT OF DATE: %s does not exist (run tools/gen-disp-calc-decls.py)' % out_path)
      return 1
    have, want = old.split('\n'), new.split('\n')
    for k in range(max(len(have), len(want))):
      o = have[k] if k < len(have) else '<none>'
      n = want[k] if k < len(want) else '<none>'
      if o != n:
        print('gen-disp-calc-decls: OUT OF DATE at %s line %d:\n  file:   %s\n  wanted: %s' % (out_path, k + 1, o, n))
        break
    return 1
  crlf = ('\r\n' in raw) if raw is not None else ('\r\n' in read(sources(a.root)[0][1]))
  with open(out_path, 'w', encoding='utf-8', newline='') as f:
    f.write(new.replace('\n', '\r\n') if crlf else new)
  print('gen-disp-calc-decls: wrote %d prototype(s) into %s' % (count, out_path))
  return 0


if __name__ == '__main__':
  sys.exit(main())
