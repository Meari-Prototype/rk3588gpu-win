# fmtcheck.py：核对日志调用的格式占位符个数与实参个数是否一致。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 驱动的 GpuLog 是自定义的可变参数函数，编译器不核对它的格式串：占位符比实参少时，后面的占位符打出错位的实参
# （例如把字符串指针当成状态码），日志看起来正常而取值是错的。本脚本只数个数，不核对类型。
#
# 用法（电脑上，不访问开发板）：
#   python -I tools\fmtcheck.py driver\*.c
# 结果：每处不一致一行 MISMATCH <文件>:<行号>，末行 fmtcheck: N call(s) checked, S skipped, B mismatch(es)。
# 退出码：0 = 没有不一致；1 = 有不一致。
#
# 宏的处理：格式串里的字符串宏（例如日志前缀、整句格式）与实参里的函数式宏（展开成几个实参）按定义展开一层。
# 定义取自给出的源文件与它们所在目录的 .h。格式串里有查不到定义的标识符时这一处不判，计入 skipped。
import glob
import os
import re
import sys

CALLS = {"GpuLog": 1, "RtlStringCbPrintfA": 2}   # 格式串是第几个实参（从 0 起）
CONV = re.compile(r'%(?:%|[-+ 0#]*(?:\d+|\*)?(?:\.(?:\d+|\*))?(?:ll|l|hh|h|I64|z|w)?[a-zA-Z])')
STRING = re.compile(r'"((?:[^"\\]|\\.)*)"')
TOKEN = re.compile(r'"(?:[^"\\]|\\.)*"|[A-Za-z_]\w*|\S')
BS = chr(92)


def skip_quoted(src, j, q):
    """返回与位置 j 的引号配对的那个引号的位置。"""
    k = j + 1
    while src[k] != q:
        k += 2 if src[k] == BS else 1
    return k


def strip_comments(src):
    """把行注释与块注释换成等长的空白（换行保留），字符串里的注释符号不动。"""
    out = []
    j = 0
    n = len(src)
    while j < n:
        c = src[j]
        if c == '"' or c == "'":
            try:
                k = skip_quoted(src, j, c)
            except IndexError:
                out.append(src[j:])
                break
            out.append(src[j:k + 1])
            j = k + 1
            continue
        if c == '/' and src[j + 1:j + 2] == '/':
            k = src.find('\n', j)
            k = n if k < 0 else k
            out.append(' ' * (k - j))
            j = k
            continue
        if c == '/' and src[j + 1:j + 2] == '*':
            k = src.find('*/', j + 2)
            k = n if k < 0 else k + 2
            out.append(''.join(ch if ch == '\n' else ' ' for ch in src[j:k]))
            j = k
            continue
        out.append(c)
        j += 1
    return ''.join(out)


def split_args(src, i):
    """src[i] 是调用的左括号。返回（实参列表，右括号的位置）；括号不配对时返回 (None, 位置)。"""
    depth = 0
    args = []
    cur = []
    j = i
    while j < len(src):
        c = src[j]
        if c == '"' or c == "'":
            k = skip_quoted(src, j, c)
            cur.append(src[j:k + 1])
            j = k + 1
            continue
        if c == '(':
            depth += 1
            if depth > 1:
                cur.append(c)
        elif c == ')':
            depth -= 1
            if depth == 0:
                args.append(''.join(cur))
                return args, j
            cur.append(c)
        elif c == ',' and depth == 1:
            args.append(''.join(cur))
            cur = []
        else:
            cur.append(c)
        j += 1
    return None, j


def top_level_count(body):
    """宏体里顶层逗号分出的项数。"""
    args, _ = split_args('(' + body + ')', 0)
    return len(args) if args is not None else 1


def collect_macros(paths):
    """从文件里收集字符串宏（名字 → 拼好的串）与函数式宏（名字 → 展开后的实参个数）。"""
    strings = {}
    funcs = {}
    define = re.compile(r'^[ \t]*#[ \t]*define[ \t]+([A-Za-z_]\w*)(\([^)]*\))?[ \t]*(.*)$', re.M)
    for path in paths:
        try:
            raw = open(path, encoding='utf-8').read()
        except (OSError, UnicodeDecodeError):
            continue
        src = strip_comments(raw.replace('\r\n', '\n')).replace(BS + '\n', ' ')
        for m in define.finditer(src):
            name, params, body = m.group(1), m.group(2), m.group(3).strip()
            if params is not None:
                funcs[name] = top_level_count(body)
            elif body and all(t.startswith('"') for t in TOKEN.findall(body)):
                strings[name] = ''.join(STRING.findall(body))
    return strings, funcs


def format_of(arg, strings):
    """格式实参 → 拼好的格式串。含有查不到定义的标识符时返回 None。"""
    parts = []
    for tok in TOKEN.findall(arg):
        if tok.startswith('"'):
            parts.append(tok[1:-1])
        elif tok in strings:
            parts.append(strings[tok])
        else:
            return None
    return ''.join(parts) if parts else None


def given_count(args, funcs):
    """格式之后的实参个数；函数式宏按它展开出的个数计。"""
    n = 0
    for arg in args:
        m = re.match(r'\s*([A-Za-z_]\w*)\s*\(', arg)
        n += funcs[m.group(1)] if m and m.group(1) in funcs and arg.rstrip().endswith(')') else 1
    return n


def main(argv):
    files = []
    for pattern in argv:
        hits = sorted(glob.glob(pattern))
        files.extend(hits if hits else [pattern])
    if not files:
        print('usage: python -I tools/fmtcheck.py <source.c> [...]')
        return 2
    headers = set()
    for path in files:
        headers.update(glob.glob(os.path.join(os.path.dirname(path) or '.', '*.h')))
    strings, funcs = collect_macros(sorted(headers) + files)

    bad = 0
    total = 0
    skipped = 0
    for path in files:
        raw = open(path, encoding='utf-8').read().replace('\r\n', '\n')
        src = strip_comments(raw)
        for name, fi in CALLS.items():
            for m in re.finditer(r'\b' + name + r'\s*\(', src):
                args, _ = split_args(src, m.end() - 1)
                if args is None or len(args) <= fi:
                    continue
                fmt = format_of(args[fi], strings)
                if fmt is None:
                    skipped += 1
                    continue
                convs = [c for c in CONV.findall(fmt) if c != '%%']
                want = len(convs) + sum(c.count('*') for c in convs)
                given = given_count(args[fi + 1:], funcs)
                total += 1
                if want != given:
                    bad += 1
                    line = src.count('\n', 0, m.start()) + 1
                    print(f'MISMATCH {path}:{line}: {name}: expected {want} argument(s) for {want} conversion(s), '
                          f'got {given} argument(s); match format placeholders and arguments: {fmt[:120]}')
    print(f'fmtcheck: {total} call(s) checked, {skipped} skipped, {bad} mismatch(es)')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
