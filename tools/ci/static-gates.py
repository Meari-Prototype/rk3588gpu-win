# static-gates.py：主机测试（tools/ci/host-ci.py）的三项静态闸门（ruff 的 pyflakes 类规则、驱动里没有调用者的函数、驱动圈复杂度只降不升）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 用法（电脑上，不访问开发板；host-ci.py 按改动的文件选中，见那里的 static_gate_items）：
#   python -I tools/ci/static-gates.py ruff <tools/ 下的 .py…>   ruff check --select F（未用的导入与变量、未定义的名字等）
#   python -I tools/ci/static-gates.py unref [--print]          driver/ 里定义了、产品代码却没有任何调用者的函数
#   python -I tools/ci/static-gates.py ccn [--print] [--all | <driver 文件…>]
#                                                               圈复杂度超过 CCN_LIMIT 的函数只许降、不许新增或升高
# 公共选项：--root <仓库根>（缺省本文件往上两级）。--print 只打印按当前代码生成的名单（写进清单文件时用），退出码 0。
# 结果：问题每处一行（FAIL …，写明对象、期望、实际与改法），清单里已不成立的条目每条一行 NOTE（不算失败），
# 末行 static-gates <子命令>: PASS|FAIL …。退出码：0 = 通过；1 = 有问题；2 = 用法错或缺工具。
#
# 名单文件（只许减不许增；行内 # 之后是理由）：
#   tools/ci/unref-known.txt   <路径> <函数名>   允许没有产品调用者的函数（入口、只给主机单测观测状态用的函数等）
#   tools/ci/ccn-baseline.txt  <CCN> <路径> <函数名>   现有超过 CCN_LIMIT 的函数与它们现在的圈复杂度
import argparse
import csv
import io
import re
import shutil
import subprocess
import sys
from pathlib import Path

CCN_LIMIT = 50
UNREF_KNOWN = 'tools/ci/unref-known.txt'
CCN_BASELINE = 'tools/ci/ccn-baseline.txt'
C_EXTS = ('.c', '.h', '.cpp', '.hpp', '.inl')
# 查调用者时不算数的目录：主机单测（只被它们调用的函数也算没有产品调用者）与板上日志的副本。
NOT_PRODUCT = ('test/', 'tools/test/', 'logs/')
# mesa/ 下的文件只有包含了 driver/ 头文件的（板上探针用驱动头里的内联函数）才算调用者的来源。
DRIVER_INCLUDE = re.compile(r'^\s*#\s*include\s*[<"][^>"]*driver[/\\]', re.M)
_SKIP = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
_TOKEN = re.compile(r'[A-Za-z_]\w*|[{}]')
_KEYWORDS = frozenset('if for while switch return sizeof do else case defined __declspec __pragma _Pragma'.split())


def git_files(root: Path, *specs: str) -> list:
    out = subprocess.run(['git', '-C', str(root), 'ls-files', '-z', '--', *specs], capture_output=True, check=True).stdout
    return sorted(p for p in out.decode('utf-8').split('\0') if p)


def read(root: Path, rel: str) -> str:
    return (root / rel).read_bytes().decode('utf-8', 'replace')


def strip_code(text: str) -> str:
    """注释、字符串与字符常量换成等长的空白（换行保留），位置与行号不变。"""
    return _SKIP.sub(lambda m: re.sub(r'[^\n]', ' ', m.group(0)), text)


def pp_lines(code: str) -> set:
    """预处理行（含续行）的行号集合，从 0 起。"""
    out, cont = set(), False
    for i, line in enumerate(code.split('\n')):
        if cont or line.lstrip().startswith('#'):
            out.add(i)
            cont = line.rstrip().endswith('\\')
        else:
            cont = False
    return out


def _skip_ws(code: str, i: int) -> int:
    while i < len(code) and code[i].isspace():
        i += 1
    return i


def _close_paren(code: str, i: int) -> int:
    """code[i] 是 '('：返回配对的 ')' 之后的位置；配不上时返回 -1。"""
    depth = 0
    for j in range(i, len(code)):
        c = code[j]
        if c == '(':
            depth += 1
        elif c == ')':
            depth -= 1
            if depth == 0:
                return j + 1
        elif c in '{}':
            return -1                       # 括号里出现花括号：不是参数表
    return -1


def scan(code: str):
    """逐个标识符给出 (名字, 位置, 行号, 是否在预处理行, 花括号深度)。extern "C" { … } 不算一层。"""
    pp = pp_lines(code)
    line, last = 0, 0
    depth, stack = 0, []
    for m in _TOKEN.finditer(code):
        pos = m.start()
        line += code.count('\n', last, pos)
        last = pos
        tok = m.group(0)
        in_pp = line in pp
        if tok == '{':
            if not in_pp:
                ext = re.search(r'\bextern\s*$', code[max(0, pos - 40):pos]) is not None
                stack.append(ext)
                depth += 0 if ext else 1
            continue
        if tok == '}':
            if not in_pp and stack:
                depth -= 0 if stack.pop() else 1
            continue
        yield tok, pos, line, in_pp, depth


def classify(code: str, pos: int, name: str) -> str:
    """深度 0、不在预处理行的一处标识符：'def'（函数定义）、'decl'（原型或角色类型声明）或 'ref'。"""
    k = pos - 1
    while k >= 0 and code[k].isspace():
        k -= 1
    if k >= 0 and not (code[k].isalnum() or code[k] in '_*'):
        return 'ref'                        # = Foo、(Foo、, Foo、&Foo 等：取地址或调用
    j = _skip_ws(code, pos + len(name))
    if j < len(code) and code[j] in ';,':
        return 'decl'                       # DRIVER_INITIALIZE DriverEntry; 一类
    if j >= len(code) or code[j] != '(':
        return 'ref'
    e = _close_paren(code, j)
    if e < 0:
        return 'ref'
    e = _skip_ws(code, e)
    if e < len(code) and code[e] == '{':
        return 'def'
    if e < len(code) and code[e] in ';,':
        return 'decl'
    return 'ref'


def unref_scan(root: Path):
    """返回 (定义表 {名字: (路径, 行号)}, 产品调用次数 {名字: n}, 单测调用次数 {名字: n})。"""
    defs = {}
    files = git_files(root, *(f'driver/*{e}' for e in ('.c', '.h')))
    files = [f for f in files if f.count('/') == 1]
    codes = {f: strip_code(read(root, f)) for f in files}
    for f, code in codes.items():
        for name, pos, line, in_pp, depth in scan(code):
            if depth == 0 and not in_pp and name not in _KEYWORDS and classify(code, pos, name) == 'def':
                defs.setdefault(name, (f, line + 1))
    prod, tests = {}, {}
    for f in git_files(root, *(f'*{e}' for e in C_EXTS)):
        is_test = f.startswith(NOT_PRODUCT[:2])
        if f.startswith('logs/'):
            continue
        if f in codes:
            code = codes[f]
        else:
            text = read(root, f)
            if f.startswith('mesa/') and not DRIVER_INCLUDE.search(text):
                continue
            code = strip_code(text)
        into = tests if is_test else prod
        for name, pos, line, in_pp, depth in scan(code):
            if name not in defs:
                continue
            if depth == 0 and not in_pp and classify(code, pos, name) != 'ref':
                continue
            into[name] = into.get(name, 0) + 1
    return defs, prod, tests


def read_list(path: Path, fields: int) -> dict:
    """名单文件：每行 fields 个以空白分开的字段，# 之后是理由。返回 {(字段…): 行号}。"""
    out = {}
    if not path.is_file():
        return out
    for i, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        body = raw.split('#', 1)[0].strip()
        if body:
            parts = body.split()
            if len(parts) != fields:
                raise SystemExit(f'static-gates: {path.name}:{i}: expected {fields} field(s), got {len(parts)}: {raw}')
            out[tuple(parts)] = i
    return out


def judge_unref(defs: dict, prod: dict, tests: dict, known: dict) -> tuple:
    """返回 (问题行, NOTE 行)。"""
    fails, notes = [], []
    unref = {n: v for n, v in defs.items() if not prod.get(n)}
    known_names = {name: (path, ln) for (path, name), ln in known.items()}
    for name, (path, line) in sorted(unref.items(), key=lambda x: x[1]):
        if name in known_names:
            continue
        t = tests.get(name, 0)
        who = f'{t} reference(s) in host tests only' if t else 'no reference at all'
        fails.append(f'FAIL {path}:{line} {name}: expected a caller in product code, got {who}; fix: delete it '
                     f'(and its prototype and tests), or list "{path} {name}  # <reason>" in {UNREF_KNOWN}')
    for name, (path, ln) in sorted(known_names.items()):
        if name not in defs:
            notes.append(f'NOTE {UNREF_KNOWN}:{ln} {name}: no longer defined in driver/; delete the entry')
        elif name not in unref:
            notes.append(f'NOTE {UNREF_KNOWN}:{ln} {name}: has a product caller now; delete the entry')
        elif defs[name][0] != path:
            notes.append(f'NOTE {UNREF_KNOWN}:{ln} {name}: defined in {defs[name][0]}, not {path}; fix the path')
    return fails, notes


def lizard_rows(root: Path, files: list) -> dict:
    """{(路径, 函数名): CCN}，同一文件同名（条件编译的两份）取较大的。"""
    exe = shutil.which('lizard')
    if not exe:
        raise SystemExit(2)
    p = subprocess.run([exe, '--csv', *files], cwd=root, capture_output=True, text=True, encoding='utf-8', errors='replace')
    out = {}
    for r in csv.reader(io.StringIO(p.stdout)):
        if len(r) < 8 or not r[1].isdigit():
            continue
        path = r[6].replace('\\', '/')
        if path.startswith('./'):
            path = path[2:]
        key = (path, r[7])
        out[key] = max(out.get(key, 0), int(r[1]))
    return out


def judge_ccn(rows: dict, scanned: set, base: dict) -> tuple:
    """rows：本次量到的 {(路径, 函数名): CCN}；scanned：本次量过的文件；base：{(CCN, 路径, 函数名): 行号}。"""
    fails, notes = [], []
    limit = {(p, n): (int(c), ln) for (c, p, n), ln in base.items()}
    for (path, name), ccn in sorted(rows.items()):
        if ccn <= CCN_LIMIT:
            continue
        if (path, name) not in limit:
            fails.append(f'FAIL {path} {name}: expected cyclomatic complexity <= {CCN_LIMIT} for a function not in '
                         f'{CCN_BASELINE}, got {ccn}; fix: split it, or add "{ccn} {path} {name}  # <reason>"')
        elif ccn > limit[(path, name)][0]:
            was, ln = limit[(path, name)]
            fails.append(f'FAIL {path} {name}: expected cyclomatic complexity <= {was} ({CCN_BASELINE}:{ln}), got {ccn}; '
                         f'fix: split out the new branches, or raise the number on that line with a reason')
    for (path, name), (was, ln) in sorted(limit.items()):
        if path not in scanned:
            continue
        now = rows.get((path, name))
        if now is None:
            notes.append(f'NOTE {CCN_BASELINE}:{ln} {name}: not found in {path}; delete the entry')
        elif now <= CCN_LIMIT:
            notes.append(f'NOTE {CCN_BASELINE}:{ln} {name}: now {now} <= {CCN_LIMIT}; delete the entry')
        elif now < was:
            notes.append(f'NOTE {CCN_BASELINE}:{ln} {name}: now {now} < {was}; lower the number')
    return fails, notes


def cmd_ruff(root: Path, files: list) -> int:
    exe = shutil.which('ruff')
    if not exe:
        print('static-gates ruff: FAIL (ruff not on PATH; install it with: python -m pip install ruff)')
        return 2
    files = [f for f in files if f.replace('\\', '/').startswith('tools/') and f.endswith('.py')]
    if not files:
        print('static-gates ruff: PASS (no tools/*.py given)')
        return 0
    p = subprocess.run([exe, 'check', '--select', 'F', '--isolated', '--no-cache', '--output-format', 'concise', *files],
                       cwd=root, capture_output=True, text=True, encoding='utf-8', errors='replace')
    hits = [ln for ln in p.stdout.splitlines() if re.match(r'^\S.*:\d+:\d+: F\d+ ', ln)]
    for ln in hits:
        print(f'FAIL {ln.replace(chr(92), "/")}; fix: remove the unused name or define it, or append '
              f'"# noqa: <code>  <reason>" when it is intended')
    if p.returncode not in (0, 1) or (p.returncode == 1 and not hits):
        print((p.stdout + p.stderr)[-1500:])
        print(f'static-gates ruff: FAIL (ruff exit code {p.returncode})')
        return 1
    print(f'static-gates ruff: {"FAIL" if hits else "PASS"} ({len(files)} file(s), {len(hits)} finding(s), '
          f'ruff --select F)')
    return 1 if hits else 0


def cmd_unref(root: Path, show: bool) -> int:
    defs, prod, tests = unref_scan(root)
    if show:
        for name, (path, line) in sorted(defs.items(), key=lambda x: x[1]):
            if not prod.get(name):
                print(f'{path} {name}  # {tests.get(name, 0)} host-test reference(s)')
        return 0
    fails, notes = judge_unref(defs, prod, tests, read_list(root / UNREF_KNOWN, 2))
    for ln in fails + notes:
        print(ln)
    print(f'static-gates unref: {"FAIL" if fails else "PASS"} ({len(defs)} function(s) defined in driver/, '
          f'{len(fails)} without a product caller and not in {UNREF_KNOWN}, {len(notes)} note(s))')
    return 1 if fails else 0


def cmd_ccn(root: Path, files: list, all_files: bool, show: bool) -> int:
    if not shutil.which('lizard'):
        print('static-gates ccn: FAIL (lizard not on PATH; install it with: python -m pip install lizard)')
        return 2
    if all_files or show:
        files = [f for f in git_files(root, 'driver/*.c', 'driver/*.h') if f.count('/') == 1]
    files = [f.replace('\\', '/') for f in files if re.match(r'^driver/[^/\\]+\.[ch]$', f.replace('\\', '/'), re.I)
             and (root / f).is_file()]
    rows = lizard_rows(root, files) if files else {}
    if show:
        for (path, name), ccn in sorted(rows.items(), key=lambda x: (-x[1], x[0])):
            if ccn > CCN_LIMIT:
                print(f'{ccn} {path} {name}')
        return 0
    fails, notes = judge_ccn(rows, set(files), read_list(root / CCN_BASELINE, 3))
    for ln in fails + notes:
        print(ln)
    print(f'static-gates ccn: {"FAIL" if fails else "PASS"} ({len(files)} file(s), {len(rows)} function(s), '
          f'limit {CCN_LIMIT} outside {CCN_BASELINE}, {len(notes)} note(s))')
    return 1 if fails else 0


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description='host-ci static gates')
    ap.add_argument('gate', choices=('ruff', 'unref', 'ccn'))
    ap.add_argument('files', nargs='*')
    ap.add_argument('--root', default=str(Path(__file__).resolve().parents[2]))
    ap.add_argument('--all', action='store_true')
    ap.add_argument('--print', dest='show', action='store_true')
    a = ap.parse_args(argv)
    root = Path(a.root)
    if a.gate == 'ruff':
        return cmd_ruff(root, a.files)
    if a.gate == 'unref':
        return cmd_unref(root, a.show)
    return cmd_ccn(root, a.files, a.all, a.show)


if __name__ == '__main__':
    sys.exit(main())
