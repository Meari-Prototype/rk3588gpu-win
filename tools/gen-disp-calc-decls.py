#!/usr/bin/env python3
# gen-disp-calc-decls.py：按 driver/dispout_calc.c 里非 static 函数的定义，生成 driver/dispout_calc.h 的原型段。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 显示纯函数的原型只有这一份：内核（经 dispout.h）、dispout_calc.c 自己与主机单测都包含 dispout_calc.h，
# 定义与声明不一致时 dispout_calc.c 的编译直接报错。原型段夹在两行标记之间，脚本只重写这一段，标记之外的内容不动。
#
# 用法（工作树根目录）：
#   python -I tools/gen-disp-calc-decls.py           重写原型段；内容没变时不写文件
#   python -I tools/gen-disp-calc-decls.py --check   只核对：原型段与定义一致回 0，不一致回 1 并写出第一处差异
#
# 认的定义写法（本项目的格式，见 tools/fmtcheck.py）：返回类型独占一行、从第 0 列起，下一行是"函数名 (参数"，
# 参数可以跨行，右括号之后的下一行是"{"。返回类型带 static 的不收。原型按定义在文件里的先后排，每个原型一行，
# 超过 120 列时在逗号后折行，续行对齐左括号之后的第一列。
import argparse
import os
import re
import sys

BEGIN = '// <<< gen-disp-calc-decls begin >>>'
END = '// <<< gen-disp-calc-decls end >>>'
WIDTH = 120


def definitions(src):
  """回 [(返回类型, 函数名, 参数串)]，按定义的先后。参数串已把换行与多余空白收成一个空格。"""
  lines = src.split('\n')
  out = []
  i = 1
  while i < len(lines):
    m = re.match(r'^([A-Za-z_]\w*) \((.*)$', lines[i])
    prev = lines[i - 1]
    if m and prev and not prev.startswith(('//', '#', ' ', '\t')) and not prev.rstrip().endswith((';', '}', ',')):
      j = i
      sig = m.group(2)
      while not sig.rstrip().endswith(')') and j + 1 < len(lines):
        j += 1
        sig += ' ' + lines[j].strip()
      if j + 1 < len(lines) and lines[j + 1].startswith('{'):
        typ = ' '.join(prev.split())
        if 'static' not in typ.split():
          params = ' '.join(sig.rstrip()[:-1].split())
          out.append((typ, m.group(1), params))
      i = j
    i += 1
  return out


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


def main():
  ap = argparse.ArgumentParser(description='generate the prototype block of driver/dispout_calc.h')
  ap.add_argument('--check', action='store_true', help='only compare, exit 1 when the block is out of date')
  ap.add_argument('--root', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
  a = ap.parse_args()
  c_path = os.path.join(a.root, 'driver', 'dispout_calc.c')
  h_path = os.path.join(a.root, 'driver', 'dispout_calc.h')
  with open(c_path, encoding='utf-8', newline='') as f:
    src = f.read().replace('\r\n', '\n')
  with open(h_path, encoding='utf-8', newline='') as f:
    raw = f.read()
  crlf = '\r\n' in raw
  hdr = raw.replace('\r\n', '\n')
  if hdr.count(BEGIN) != 1 or hdr.count(END) != 1 or hdr.index(BEGIN) > hdr.index(END):
    print('gen-disp-calc-decls: %s must hold exactly one pair of the begin/end marker lines' % h_path)
    return 2
  defs = definitions(src)
  body = '\n'.join(prototype(t, n, p) for t, n, p in defs)
  head = hdr[:hdr.index(BEGIN) + len(BEGIN)]
  tail = hdr[hdr.index(END):]
  new = head + '\n' + body + '\n' + tail
  if new == hdr:
    print('gen-disp-calc-decls: up to date (%d prototype(s))' % len(defs))
    return 0
  if a.check:
    old = hdr[hdr.index(BEGIN):hdr.index(END)].split('\n')
    cur = new[new.index(BEGIN):new.index(END)].split('\n')
    for k in range(max(len(old), len(cur))):
      o = old[k] if k < len(old) else '<none>'
      n = cur[k] if k < len(cur) else '<none>'
      if o != n:
        print('gen-disp-calc-decls: OUT OF DATE at block line %d:\n  header: %s\n  wanted: %s' % (k, o, n))
        break
    return 1
  if crlf:
    new = new.replace('\n', '\r\n')
  with open(h_path, 'w', encoding='utf-8', newline='') as f:
    f.write(new)
  print('gen-disp-calc-decls: wrote %d prototype(s) into %s' % (len(defs), h_path))
  return 0


if __name__ == '__main__':
  sys.exit(main())
