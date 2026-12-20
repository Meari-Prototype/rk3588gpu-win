#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 文档：GL-ZINK-GL4
r"""从 mesa 的版本判定生成 glprobe 的 OpenGL 4.0～4.6 版本要求表。

读两处输入：
  src/mesa/main/version.c          compute_version 里 `ver_4_0` 至 `ver_4_6` 各级的条件
  src/mesa/main/extensions_table.h EXT(<串名>, <位名>, ...) 行，把扩展位换成 GL 扩展串名

输出去掉 `ver_4_N`（上一级的累加项）与 `consts->` 项，其余条件逐项抄成 C 表。
遇到表外的项、带 `||` 的项或找不到串名的扩展位时报错退出，不猜。

用法（在 mesa 源码树根运行；输出写到本脚本所在目录）：
    python <gpu-win 仓库>\mesa\tests\glprobe\gen_glprobe_reqs.py \
        --version-src src/mesa/main/version.c \
        --extensions-table src/mesa/main/extensions_table.h
"""

import argparse
import os
import re
import sys

# 版本判定里的常量项 → 探针的常量种类。样例：
#   consts->GLSLVersion >= 400
#   consts->Program[MESA_SHADER_VERTEX].MaxUniformBlocks >= 14
# 表外的项报错，不猜它的来源。
CONST_IDS = {
    "GLSLVersion": "GLPROBE_CONST_GLSL_VERSION",
    "MaxTextureSize": "GLPROBE_CONST_MAX_TEXTURE_SIZE",
    "MaxRenderbufferSize": "GLPROBE_CONST_MAX_RENDERBUFFER_SIZE",
    "MaxCubeTextureLevels": "GLPROBE_CONST_MAX_CUBE_TEXTURE_LEVELS",
    "Max3DTextureLevels": "GLPROBE_CONST_MAX_3D_TEXTURE_LEVELS",
    "MaxArrayTextureLayers": "GLPROBE_CONST_MAX_ARRAY_TEXTURE_LAYERS",
    "Program[MESA_SHADER_VERTEX].MaxUniformBlocks": "GLPROBE_CONST_MAX_VERTEX_UNIFORM_BLOCKS",
    "MaxVertexAttribStride": "GLPROBE_CONST_MAX_VERTEX_ATTRIB_STRIDE",
}

LEVELS = [40, 41, 42, 43, 44, 45, 46]


def fail(msg):
    print("gen_glprobe_reqs.py: " + msg, file=sys.stderr)
    sys.exit(1)


def read_text(path):
    try:
        with open(path, "r", encoding="utf-8") as f:
            return f.read()
    except OSError as e:
        fail("cannot read %s: %s" % (path, e))


def parse_version_src(text):
    """取 ver_4_0～ver_4_6 各块的条件项，返回 [(level, [(kind, name, number)])]。

    kind 为 'ext' 时 name 是扩展位名，number 为 None；
    kind 为 'const' 时 name 是常量项名，number 是下限。
    """
    per_level = []
    for level in LEVELS:
        m = re.search(r"const bool ver_4_%d = \(([^;]*)\);" % (level - 40), text)
        if m is None:
            fail("version.c has no `const bool ver_4_%d = (...)` block" % (level - 40))
        items = []
        for raw in m.group(1).split("&&"):
            term = raw.strip()
            if re.fullmatch(r"ver_\d_\d", term):
                continue  # 上一级的累加项，由 reached 的逐级判定表达
            if "||" in term:
                fail("level %d has an `||` condition (%s); the generator does not guess"
                     % (level, term))
            m_ext = re.fullmatch(r"extensions->([A-Za-z0-9_]+)", term)
            if m_ext is not None:
                items.append(("ext", m_ext.group(1), None))
                continue
            m_const = re.fullmatch(r"consts->(.+?)\s*>=?\s*(\d+)", term)
            if m_const is not None:
                name = m_const.group(1).strip()
                if name not in CONST_IDS:
                    fail("level %d uses unknown constant %r; add it to CONST_IDS and "
                         "glprobe_core.h" % (level, name))
                items.append(("const", name, int(m_const.group(2))))
                continue
            fail("level %d has an unparsed condition (%s)" % (level, term))
        per_level.append((level, items))
    return per_level


def parse_extensions_table(text):
    """返回 {位名: [串名, ...]}，位名自己的串排在第一位。"""
    bits = {}
    for m in re.finditer(r"^EXT\(\s*([A-Za-z0-9_]+)\s*,\s*([A-Za-z0-9_]+)\s*,", text, re.M):
        string_name, bit_name = m.group(1), m.group(2)
        bits.setdefault(bit_name, []).append(string_name)
    for bit_name, names in bits.items():
        if bit_name in names:
            names.remove(bit_name)
            names.insert(0, bit_name)
    return bits


def main():
    ap = argparse.ArgumentParser(description="generate glprobe_reqs.h from mesa version.c")
    ap.add_argument("--version-src", default="src/mesa/main/version.c")
    ap.add_argument("--extensions-table", default="src/mesa/main/extensions_table.h")
    # 缺省写回本脚本所在目录，命令里只需给出两个输入文件的相对路径。
    ap.add_argument("--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                  "glprobe_reqs.h"))
    args = ap.parse_args()

    per_level = parse_version_src(read_text(args.version_src))
    bits = parse_extensions_table(read_text(args.extensions_table))

    # 本表用到的扩展位，按首次出现的顺序编号，生成名字数组。
    used_bits = []
    for _, items in per_level:
        for kind, name, _ in items:
            if kind == "ext" and name not in used_bits:
                if name not in bits:
                    fail("extension table has no row for bit %s" % name)
                used_bits.append(name)

    out = []
    out.append(
        "/* 生成命令（在 mesa 源码树根运行）：python <gpu-win 仓库>\\mesa\\tests\\glprobe\\gen_glprobe_reqs.py "
        "--version-src src/mesa/main/version.c --extensions-table "
        "src/mesa/main/extensions_table.h；输入相对路径：src/mesa/main/version.c、"
        "src/mesa/main/extensions_table.h。不手工修改。 */")
    out.append("// SPDX-License-Identifier: MIT")
    out.append("// Copyright (c) 2026 Meari")
    out.append("/*")
    out.append(" * 本文件由上面的命令从 mesa 的 compute_version（OpenGL 4.0～4.6）与")
    out.append(" * extensions_table.h 生成。每个版本列出该级新增的条件；ver_4_N 上累加的")
    out.append(" * 上一级由 glprobe_evaluate 按级顺序处理。扩展位换成该位对应的全部 GL 扩展串名，")
    out.append(" * 任意一个出现在 GL_EXTENSIONS 里即算满足。")
    out.append(" */")
    out.append("#ifndef GLPROBE_REQS_H")
    out.append("#define GLPROBE_REQS_H")
    out.append("")
    out.append('#include "glprobe_core.h"')
    out.append("")
    out.append("/* 版本判定覆盖的级，升序。 */")
    out.append("static const int glp_levels[] = {%s};" % ", ".join(str(l) for l in LEVELS))
    out.append("")
    out.append("/* 扩展位对应的 GL 扩展串名，第一位是该位自己的名字。 */")
    for bit in used_bits:
        names = ", ".join('"GL_%s"' % n for n in bits[bit])
        out.append("static const char *const glp_names_%s[] = {%s};" % (bit, names))
    out.append("")
    out.append("/* 各级的扩展条件。 */")
    out.append("static const glprobe_ext_req glp_ext_reqs[] = {")
    for level, items in per_level:
        for kind, name, _ in items:
            if kind != "ext":
                continue
            count = len(bits[name])
            out.append("   {%d, glp_names_%s, %d}, /* %s */" % (level, name, count, name))
    out.append("};")
    out.append("#define GLP_EXT_REQ_COUNT ((int)(sizeof(glp_ext_reqs) / sizeof(glp_ext_reqs[0])))")
    out.append("")
    out.append("/* 各级的常量条件，need 是下限。 */")
    out.append("static const glprobe_const_req glp_const_reqs[] = {")
    for level, items in per_level:
        for kind, name, number in items:
            if kind != "const":
                continue
            out.append("   {%d, %s, %d}," % (level, CONST_IDS[name], number))
    out.append("};")
    out.append("#define GLP_CONST_REQ_COUNT ((int)(sizeof(glp_const_reqs) / sizeof(glp_const_reqs[0])))")
    out.append("#define GLP_LEVEL_COUNT ((int)(sizeof(glp_levels) / sizeof(glp_levels[0])))")
    out.append("")
    out.append("#endif /* GLPROBE_REQS_H */")

    text = "\n".join(out) + "\n"
    try:
        with open(args.out, "w", encoding="utf-8", newline="\n") as f:
            f.write(text)
    except OSError as e:
        fail("cannot write %s: %s" % (args.out, e))
    print("wrote %s: %d levels, %d extension conditions, %d constant conditions"
          % (args.out, len(LEVELS),
             sum(1 for _, items in per_level for k, _, _ in items if k == "ext"),
             sum(1 for _, items in per_level for k, _, _ in items if k == "const")))


if __name__ == "__main__":
    main()
