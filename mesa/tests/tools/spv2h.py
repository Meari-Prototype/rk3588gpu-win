#!/usr/bin/env python3
# gpu-win/mesa/tests/tools/spv2h.py：把 SPIR-V 二进制（.spv）转成 C 头文件（uint32_t 数组 + 字数）。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-PROBE
#
# 用法：python spv2h.py <输入.spv> <输出.h> <数组名> [--license <SPDX 表达式>] [--copyright "<版权行>[;<版权行>…]"]
#   生成：static const uint32_t <名>[] = {...};  #define <名大写>_WORDS <字数>  #define <名大写>_SHA256 "<.spv 的 sha256>"
#   许可头缺省 `MIT` + `Copyright (c) 2026 Meari`；派生自第三方的着色器（例如取自 VK-GL-CTS 的 SPIR-V）
#   要显式给来源许可与权利人，重新生成时才不会把文件头改回本项目的 MIT，例如：
#     --license Apache-2.0 --copyright "Copyright (c) 2016 The Khronos Group Inc."
# 检查：长度是 4 的倍数、至少 5 个字（头）、首字是 SPIR-V 魔数 0x07230203（小端；spirv-as 输出就是小端）。
# 头里记下 .spv 的 sha256，mesa/tests/build-tests.ps1 编译前核对它与磁盘上的 shader.spv 一致（防止改了 .spvasm 忘了重生成头）。
# 只用标准库；输出 LF 换行、UTF-8 无 BOM。
import hashlib
import os
import struct
import sys

SPIRV_MAGIC = 0x07230203


def main(argv):
    lic = 'MIT'
    copy = 'Copyright (c) 2026 Meari'
    pos = []
    rest = [a for a in argv[1:]]
    i = 0
    while i < len(rest):
        if rest[i] == '--license' and i + 1 < len(rest):
            lic = rest[i + 1]
            i += 2
        elif rest[i] == '--copyright' and i + 1 < len(rest):
            copy = rest[i + 1]
            i += 2
        else:
            pos.append(rest[i])
            i += 1
    if len(pos) != 3:
        sys.stderr.write("usage: spv2h.py <in.spv> <out.h> <array_name> "
                         "[--license <SPDX 表达式>] [--copyright \"<版权行>[;<版权行>…]\"]\n")
        return 2
    src, dst, name = pos
    if not name.isidentifier():
        sys.stderr.write("spv2h: array name '%s' is not a C identifier\n" % name)
        return 2
    data = open(src, "rb").read()
    if len(data) % 4 != 0 or len(data) < 20:
        sys.stderr.write("spv2h: %s: size %d is not a multiple of 4 or too small\n" % (src, len(data)))
        return 1
    words = struct.unpack("<%dI" % (len(data) // 4), data)
    if words[0] != SPIRV_MAGIC:
        sys.stderr.write("spv2h: %s: bad magic 0x%08x (want 0x%08x, little endian)\n" % (src, words[0], SPIRV_MAGIC))
        return 1
    ver = words[1]
    sha = hashlib.sha256(data).hexdigest()
    up = name.upper()
    out = []
    out.append("/* 由 mesa/tests/tools/spv2h.py 从 %s 生成，勿手改（改 .spvasm 后重新汇编并重新生成）。 */" % os.path.basename(src))
    out.append("/* SPIR-V %d.%d，generator 0x%08x，bound %d，%d 字（%d 字节），sha256 %s */"
               % ((ver >> 16) & 0xff, (ver >> 8) & 0xff, words[2], words[3], len(words), len(data), sha))
    out.append("/* SPDX-License-Identifier: %s */" % lic)
    for c in [x.strip() for x in copy.split(';') if x.strip()]:
        out.append("/* %s */" % c)
    out.append("#pragma once")
    out.append("#include <stdint.h>")
    out.append("")
    out.append("#define %s_WORDS %du" % (up, len(words)))
    out.append("#define %s_SHA256 \"%s\"" % (up, sha))
    out.append("")
    out.append("static const uint32_t %s[%s_WORDS] = {" % (name, up))
    for i in range(0, len(words), 6):
        out.append("   " + " ".join("0x%08xu," % w for w in words[i:i + 6]))
    out.append("};")
    out.append("")
    with open(dst, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    print("spv2h: %s -> %s (%d words, sha256 %s)" % (src, dst, len(words), sha))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
