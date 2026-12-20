# 老化逐出判据的 ETW 核对：在 tracerpt 导出的 XML 里认出子进程导入的共享分配，
# 列出它的驻留与逐出事件，按 UTC 时刻与探针的 aged ref、aged reread 两行比较次序。
# 用法：python -I aged-etw.py <aged.xml> <子进程 PID> <打开的分配句柄 0x…>
#                           <首次引用的 UTC 时刻> <再次读回的 UTC 时刻>
#   两个时刻取探针 aged ref 与 aged reread 两行的 utc=，格式为 时:分:秒.毫秒。
#   分配句柄取子进程 d3d10umd-<pid>.log 中
#   "OpenResource #1: opened <宽>x<高> … hAllocation=0x<值>" 一行的值。
# 文档：docs/umd-common/kmod-win/device-memory/testing.md 的"老化逐出的核对"一节。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 认法：
#   1. 打开事件：DxgKrnl 的 DeviceAllocation 事件，hThunkAllocation 等于给出的句柄、
#      所属进程是子进程、hDxgSharedResource 不为 0。子进程自建的纹理与导入分配尺寸相同，
#      不能按大小认；导入的分配属于共享资源，自建的分配 hDxgSharedResource 为 0。
#      句柄相同而 hDxgSharedResource 为 0 的事件只计数，用来区分"句柄给错"与
#      "该句柄不是导入分配"。
#   2. 取打开事件的 hVidMmAlloc，此后 pVidMmAlloc 等于它、带 ResidencyCount 字段的
#      事件即这个分配的驻留（VidMmMakeResident）与逐出（VidMmEvict）事件。
#      同一分配的 DeviceAllocation 结束事件之后不再跟踪，因为地址可能被新分配复用。
# 时刻：tracerpt 写的是本地时刻，偏移形如 "+08:59"（UTC+9 被写少一分钟）。
#   时区偏移都是 15 分钟的整数倍，先把偏移取整到 15 分钟再换算成 UTC。
# 文件约数 GB，逐个 <Event> 流式读取，只解析含相关字段的事件。
import re
import sys

DATA_RE = re.compile(r'<Data Name="([^"]*)">\s*(.*?)\s*</Data>', re.S)
TIME_RE = re.compile(r'SystemTime="\d{4}-\d\d-\d\dT(\d\d):(\d\d):(\d\d)\.(\d+)([+-])(\d\d):(\d\d)"')
PID_RE = re.compile(r'<Execution ProcessID="(\d+)"')
# RenderingInfo 中的 Task 是任务名；System 中的 Task 是数字，不取
TASK_RE = re.compile(r'<RenderingInfo[^>]*>.*?<Task>\s*(.*?)\s*</Task>', re.S)
OPCODE_RE = re.compile(r'<RenderingInfo[^>]*>.*?<Opcode>\s*(.*?)\s*</Opcode>', re.S)
NEEDLES = ('"hThunkAllocation"', '"pVidMmAlloc"', '"hVidMmAlloc"')
DAY_NS = 86400 * 10**9


def usage():
    print('usage: python -I aged-etw.py <aged.xml> <child pid> <alloc handle 0x...> '
          '<aged ref hh:mm:ss.fff UTC> <aged reread hh:mm:ss.fff UTC>')
    sys.exit(2)


def hms_ns(h, m, s, frac):
    """时分秒与小数部分换成当日纳秒数，小数按位补齐到 9 位。"""
    return ((int(h) * 60 + int(m)) * 60 + int(s)) * 10**9 + int((frac + '000000000')[:9])


def parse_utc_arg(text):
    m = re.fullmatch(r'(\d\d):(\d\d):(\d\d)(?:\.(\d+))?', text)
    if not m:
        print('ETWX error: bad time "%s", want hh:mm:ss.fff' % text)
        sys.exit(2)
    return hms_ns(m.group(1), m.group(2), m.group(3), m.group(4) or '')


def fmt_ns(ns):
    ns %= DAY_NS
    s, frac = divmod(ns, 10**9)
    return '%02d:%02d:%02d.%09d' % (s // 3600, s // 60 % 60, s % 60, frac)


def diff_ns(a, b):
    """a - b，两者都是当日纳秒数；结果落在 [-12 h, 12 h)，以处理跨 UTC 零点。"""
    return (a - b + DAY_NS // 2) % DAY_NS - DAY_NS // 2


def hexval(v):
    try:
        return int(v, 16) if v.lower().startswith('0x') else int(v)
    except ValueError:
        return None


def events(path):
    """逐个产出含相关字段的 <Event> 文本；编码按 BOM 判，没有 BOM 按 UTF-8。"""
    with open(path, 'rb') as f:
        bom = f.read(4)
    if bom[:2] in (b'\xff\xfe', b'\xfe\xff'):
        enc = 'utf-16'
    elif bom[:3] == b'\xef\xbb\xbf':
        enc = 'utf-8-sig'
    else:
        enc = 'utf-8'
    buf, keep = [], False
    with open(path, encoding=enc, errors='replace') as f:
        for line in f:
            if line.lstrip().startswith('<Event '):
                buf, keep = [], False
            buf.append(line)
            if not keep and '<Data Name=' in line and any(n in line for n in NEEDLES):
                keep = True
            if '</Event>' in line:
                if keep:
                    yield ''.join(buf)
                buf, keep = [], False


def main():
    if len(sys.argv) != 6:
        usage()
    path, cpid, handle = sys.argv[1], int(sys.argv[2]), hexval(sys.argv[3])
    ref, reread = parse_utc_arg(sys.argv[4]), parse_utc_arg(sys.argv[5])
    if handle is None:
        usage()

    tz_min = None
    opened = None          # 打开事件的字段
    closed = False
    unshared = 0           # 同句柄、同进程而 hDxgSharedResource 为 0 的事件数
    moves = []             # (UTC 纳秒, 'resident'|'evict', ResidencyCount, 任务名)

    for ev in events(path):
        tm = TIME_RE.search(ev)
        if not tm:
            continue
        off = (int(tm.group(6)) * 60 + int(tm.group(7))) * (1 if tm.group(5) == '+' else -1)
        off = int(round(off / 15.0)) * 15
        if tz_min is None:
            tz_min = off
        t = (hms_ns(*tm.group(1, 2, 3, 4)) - off * 60 * 10**9) % DAY_NS
        d = dict(DATA_RE.findall(ev))
        tk = TASK_RE.search(ev)
        task = tk.group(1) if tk else '-'

        if opened is None:
            if hexval(d.get('hThunkAllocation', 'x')) != handle:
                continue
            pid = hexval(d['hProcessId']) if 'hProcessId' in d else None
            if pid is None:
                pm = PID_RE.search(ev)
                pid = int(pm.group(1)) if pm else None
            if pid != cpid or 'hDxgSharedResource' not in d or 'hVidMmAlloc' not in d:
                continue
            if hexval(d['hDxgSharedResource']) == 0:
                unshared += 1
                continue
            opened = d
            opened['t'] = t
            print('ETWX open t=%s hVidMmAlloc=%s hVidMmGlobalAlloc=%s hThunkAllocation=%s task=%s'
                  % (fmt_ns(t), d['hVidMmAlloc'], d.get('hVidMmGlobalAlloc', '-'),
                     d['hThunkAllocation'], task))
            continue

        if closed:
            continue
        alloc = hexval(opened['hVidMmAlloc'])
        if (hexval(d.get('hVidMmAlloc', 'x')) == alloc and task == 'DeviceAllocation'):
            op = OPCODE_RE.search(ev)
            if op and op.group(1) == 'Stop':
                closed = True
            continue
        if hexval(d.get('pVidMmAlloc', 'x')) != alloc or 'ResidencyCount' not in d:
            continue
        kind = 'evict' if 'Evict' in task else 'resident'
        count = int(d['ResidencyCount'])
        moves.append((t, kind, count, task))
        print('ETWX %s t=%s count=%d task=%s' % (kind, fmt_ns(t), count, task))

    tz = tz_min if tz_min is not None else 0
    if opened is None:
        print('ETWX verdict found=0 unshared_same_handle=%d tz_offset_min=%d' % (unshared, tz))
        return

    def rel(x):
        return diff_ns(x[0], ref)

    span = diff_ns(reread, ref)
    before = sum(1 for x in moves if x[1] == 'evict' and rel(x) < 0)
    between = [x for x in moves if x[1] == 'evict' and 0 <= rel(x) <= span]
    after = 0
    if between:
        first = rel(between[0])
        after = sum(1 for x in moves
                    if x[1] == 'resident' and x[2] == 1 and first < rel(x) <= span)
    ms = rel(between[0]) // 10**6 if between else -1
    print('ETWX verdict found=1 before_ref=%d between=%d resident_after=%d '
          'evict_ms_after_ref=%d tz_offset_min=%d' % (before, len(between), after, ms, tz))


if __name__ == '__main__':
    main()
