#!/usr/bin/env python3
# 解析 Mali CSF 固件 mali_csffw.bin，按 Linux panthor_fw.c 的 panthor_fw_load()/
# panthor_fw_load_entry()/panthor_fw_load_section_entry() 同样的规则检查并打印各 entry。
# 只读，不改文件。用法：python fwparse.py <mali_csffw.bin>
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
import struct, sys

MAGIC = 0xC3F13A6E
TYPES = {0: "IFACE", 1: "CONFIG", 2: "FUTF_TEST", 3: "TRACE_BUFFER",
         4: "TIMELINE_METADATA", 6: "BUILD_INFO_METADATA"}
F_RD, F_WR, F_EX, F_PROT, F_SHARED, F_ZERO = 1 << 0, 1 << 1, 1 << 2, 1 << 5, 1 << 30, 1 << 31
CACHE = {0: "NONE", 1: "CACHED", 2: "UNCACHED_COHERENT", 3: "CACHED_COHERENT"}
SUPPORTED = F_RD | F_WR | F_EX | (3 << 3) | F_PROT | F_SHARED | F_ZERO
SHARED_VA = 0x04000000
PAGE = 0x1000


def main(path):
    d = open(path, "rb").read()
    magic, minor, major, _p1, vhash, _p2, size = struct.unpack_from("<IBBHIII", d, 0)
    print(f"file={path} len=0x{len(d):x}")
    print(f"hdr: magic=0x{magic:08x} ({'OK' if magic == MAGIC else 'BAD'}) "
          f"ver={major}.{minor} version_hash=0x{vhash:08x} size=0x{size:x}")
    if magic != MAGIC or major != 0 or size > len(d):
        print("ERROR: header check failed"); return 1
    off = 20
    errors = 0
    total_alloc = 0
    while off < size:
        ehdr, = struct.unpack_from("<I", d, off)
        etype, esize = ehdr & 0xFF, (ehdr >> 8) & 0xFF
        opt, upd = bool(ehdr >> 31 & 1), bool(ehdr >> 30 & 1)
        if (off + 4) % 4 or esize % 4 or esize < 4 or off + esize > size:
            print(f"ERROR: bad entry @0x{off:x} ehdr=0x{ehdr:08x}"); return 1
        body = d[off + 4: off + esize]
        tname = TYPES.get(etype, f"UNKNOWN({etype})")
        line = f"@0x{off:05x} ehdr=0x{ehdr:08x} type={tname} size={esize}{' OPTIONAL' if opt else ''}{' UPDATE' if upd else ''}"
        if etype == 0:
            flags, vs, ve, ds, de = struct.unpack_from("<IIIII", body, 0)
            name = body[20:].split(b"\0", 1)[0].decode("ascii", "replace")
            cm = (flags >> 3) & 3
            fl = "".join(c if flags & b else "-" for c, b in (("R", F_RD), ("W", F_WR), ("X", F_EX)))
            extra = []
            if flags & F_PROT: extra.append("PROT")
            if flags & F_SHARED: extra.append("SHARED")
            if flags & F_ZERO: extra.append("ZERO")
            bad = []
            if flags & ~SUPPORTED & 0xFFFFFFFF: bad.append(f"unsupported flags 0x{flags & ~SUPPORTED & 0xFFFFFFFF:x}")
            if de < ds: bad.append("data.end<data.start")
            if ve < vs: bad.append("va.end<va.start")
            if de > len(d): bad.append("data beyond file")
            if vs % PAGE or ve % PAGE: bad.append("va not 4K aligned")
            if vs == SHARED_VA and not flags & F_SHARED: bad.append("0x04000000 must be SHARED")
            if de - ds > ve - vs: bad.append("data > section")
            gpu_map = ("RO" if not flags & F_WR else "RW") + ("" if flags & F_EX else ",NOEXEC") + \
                      (",CACHED(MAIR idx1)" if cm == 1 else ",UNCACHED(MAIR idx0)")
            skip = " -> SKIP(PROT)" if flags & F_PROT else (" -> SKIP(size 0)" if ve == vs else "")
            if not skip:
                total_alloc += ve - vs
            print(line)
            print(f"    flags=0x{flags:08x} {fl} cache={CACHE[cm]} {' '.join(extra)} name='{name}'")
            print(f"    va=[0x{vs:08x},0x{ve:08x}) size=0x{ve - vs:x}  data=[0x{ds:x},0x{de:x}) len=0x{de - ds:x}  gpu_map={gpu_map}{skip}")
            if bad:
                errors += 1
                print("    ERROR: " + "; ".join(bad))
        elif etype == 6:
            ms, msz = struct.unpack_from("<II", body, 0)
            s = d[ms:ms + msz].split(b"\0", 1)[0].decode("ascii", "replace")
            print(line)
            print(f"    meta=[0x{ms:x}+0x{msz:x}] '{s}'")
        else:
            print(line + ("" if etype in TYPES or opt else "  ERROR: unsupported non-optional"))
        off += esize
    print(f"sections to allocate (non-PROT, non-empty): total 0x{total_alloc:x} bytes")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
