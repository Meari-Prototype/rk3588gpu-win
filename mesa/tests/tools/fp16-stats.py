#!/usr/bin/env python3
# gpu-win/mesa/tests/tools/fp16-stats.py：统计 pan_nir_replay 重编出的 Mali 着色器里与
# FP16 有关的指令个数，以及每个阶段、每份着色器的指令数与寄存器数。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-PROBE
#
# 用法：python -I fp16-stats.py <反汇编目录> <replay.csv> [<单测输出>...]
#   <反汇编目录>：pan_nir_replay --disasm <目录> 写出的 <散列>.txt。
#   <replay.csv>：同一次 pan_nir_replay 的标准输出（表头含 hash、stage、status、
#     instrs、registers）。
#   <单测输出>：可选。d3d12_gfx_shader_compile_test 的标准输出；其中
#     "info fp16 binary <语料名> variant <n> <阶段>: <n> bytes, xxh64 <散列>" 一行
#     给出语料名与转储散列的对应，散列相同的着色器行末尾加 name=<语料名>。
#
# 输出（只写标准输出）：
#   1. 每类指令一行 "<类> <个数>"，五类与分组规则见 GROUPS。
#   2. 每个阶段一行 "stage <阶段> shaders=<n> instrs=<n> registers=<n>"：按 CSV 的
#      行汇总。IDVS 的顶点着色器在 CSV 里有两行（MESA_SHADER_VERTEX 与
#      vertex.varying），两段各计一次。
#   3. 每份着色器一行，按散列排序：
#      "<散列> <阶段> instrs=<n> registers=<n> v2f16=<n> cvt=<n>"
#      阶段、instrs、registers 取 CSV 里该散列的第一行（IDVS 是位置段）；有
#      vertex.varying 一行时另加 "varying_instrs=<n> varying_registers=<n>"；
#      v2f16 是 packed_v2f16 一类，cvt 是两个方向的转换之和，按整份反汇编计；
#      重放结果不是 match 时加 "status=<结果>"；有语料名时加 "name=<语料名>"。
#   4. 末行 "fp16-stats: done (<n> file(s))"，n 是反汇编文件个数（0 条指令的
#      着色器没有反汇编文件）。
#
# 只读取文本，不运行任何程序；只用标准库。
import csv
import os
import re
import sys

# 按 Valhall 反汇编的助记符分组：打包的与标量的 16 位运算、两种精度之间的转换、
# 32 位的加、乘加与 min、max。
GROUPS = {
    "packed_v2f16": re.compile(r"\b[A-Z0-9_]+\.v2f16\b"),
    "scalar_f16": re.compile(r"\b[A-Z0-9_]+\.f16\b"),
    "cvt_f32_to_f16": re.compile(r"\b(F32_TO_F16|V2F32_TO_V2F16)\b"),
    "cvt_f16_to_f32": re.compile(r"\b(F16_TO_F32|V2F16_TO_V2F32)\b"),
    "fp32_alu": re.compile(r"\b(FADD|FMA|FMIN|FMAX)\.f32\b"),
}

NAME_LINE = re.compile(
    r"info fp16 binary (\S+) variant \d+ \S+: \d+ bytes, xxh64 ([0-9a-f]{16})")


def count_file(path):
    """一份反汇编里每类指令的个数。"""
    counts = {k: 0 for k in GROUPS}
    with open(path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            # 反汇编里同一条指令按调度前后各打印一遍；只数打包后的一段（行首
            # 不带 "=" 的赋值写法）。
            if "=" in line.split("//")[0]:
                continue
            for k, rx in GROUPS.items():
                counts[k] += len(rx.findall(line))
    return counts


def read_names(paths):
    """单测输出里语料名与散列的对应。同一散列出现多个名字时用 "+" 连起来。"""
    names = {}
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as fh:
            for line in fh:
                m = NAME_LINE.search(line)
                if not m:
                    continue
                listed = names.setdefault(m.group(2), [])
                if m.group(1) not in listed:
                    listed.append(m.group(1))
    return {h: "+".join(v) for h, v in names.items()}


def main(argv):
    if len(argv) < 3:
        sys.stderr.write("usage: fp16-stats.py <disasm dir> <replay.csv> "
                         "[<test output>...]\n")
        return 2
    dis_dir, csv_path = argv[1], argv[2]
    if not os.path.isdir(dis_dir):
        sys.stderr.write(f"fp16-stats: disasm dir not found: {dis_dir}\n")
        return 1
    files = sorted(f for f in os.listdir(dis_dir) if f.endswith(".txt"))
    per_file = {}
    totals = {k: 0 for k in GROUPS}
    for name in files:
        counts = count_file(os.path.join(dis_dir, name))
        per_file[name[:-4]] = counts
        for k in GROUPS:
            totals[k] += counts[k]

    per_stage = {}
    per_hash = {}
    with open(csv_path, newline="", encoding="utf-8") as fh:
        for row in csv.DictReader(fh):
            s = per_stage.setdefault(row["stage"], [0, 0, 0])
            s[0] += 1
            s[1] += int(row["instrs"])
            s[2] += int(row["registers"])
            per_hash.setdefault(row["hash"], []).append(row)

    names = read_names(argv[3:])

    for k in GROUPS:
        print(f"{k} {totals[k]}")
    for stage in sorted(per_stage):
        n, ins, regs = per_stage[stage]
        print(f"stage {stage} shaders={n} instrs={ins} registers={regs}")
    for h in sorted(per_hash):
        rows = per_hash[h]
        first = rows[0]
        counts = per_file.get(h, {k: 0 for k in GROUPS})
        line = (f"{h} {first['stage']} instrs={first['instrs']} "
                f"registers={first['registers']} v2f16={counts['packed_v2f16']} "
                f"cvt={counts['cvt_f32_to_f16'] + counts['cvt_f16_to_f32']}")
        for row in rows[1:]:
            if row["stage"] == "vertex.varying":
                line += (f" varying_instrs={row['instrs']} "
                         f"varying_registers={row['registers']}")
        if first["status"] != "match":
            line += f" status={first['status']}"
        if h in names:
            line += f" name={names[h]}"
        print(line)
    print(f"fp16-stats: done ({len(files)} file(s))")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
