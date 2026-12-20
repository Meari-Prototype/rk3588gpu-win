#!/usr/bin/env python3
# gpu-win/mesa/tests/tools/gen-unit-tests.py：从 meson 的 intro-tests.json 导出板上用的单元测试清单 mesa-unit-tests.json。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-BRD-PROBE
#
# 用法：python gen-unit-tests.py <build 目录（mesa/build/arm64）> <输出 json>
# 规则：
#   * 只要 cmd[0] 是构建目录里的 .exe 的条目（26 个 exe、27 条：process_test 有两组环境变量）；
#     cmd[0] 是 python 的 3 条（nir_algebraic_parser、valhall_asm、panvk symbols check）是主机脚本，放进 skipped。
#   * exe 写成相对构建目录的路径（正斜杠），板上 run-mesa-tests.ps1 按 -Dir 拼；打包时保持同样的相对路径（unit/ 下）。
#   * env 里等于该 exe 绝对路径的值（process_test 的 BUILD_FULL_PATH）换成占位符 "@EXE@"，运行时换成板上的真实路径；
#     其它值里若还含构建目录的绝对路径就报错（板上不存在，不能原样带过去）。
#   * args、timeout、protocol（exitcode / gtest）、suite、is_parallel 原样保留；workdir 为 null（meson 在构建目录根跑，
#     板上脚本在 -Dir 根跑，相同）。
# 只用标准库；输出 UTF-8、LF、缩进 1。
import json
import os
import sys
import time


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: gen-unit-tests.py <meson build dir> <out.json>\n")
        return 2
    build = os.path.abspath(argv[1])
    out = argv[2]
    src = os.path.join(build, "meson-info", "intro-tests.json")
    tests = json.load(open(src, encoding="utf-8"))
    norm_build = os.path.normcase(build)
    entries, skipped, exes = [], [], set()
    for t in tests:
        cmd = t["cmd"]
        exe_abs = os.path.abspath(cmd[0])
        if not (exe_abs.lower().endswith(".exe") and os.path.normcase(exe_abs).startswith(norm_build + os.sep)):
            skipped.append({"name": t["name"], "reason": "host-side script (%s), not a test exe" % os.path.basename(cmd[0]),
                            "suite": t.get("suite", [])})
            continue
        rel = os.path.relpath(exe_abs, build).replace("\\", "/")
        if not os.path.isfile(exe_abs):
            sys.stderr.write("gen-unit-tests: %s does not exist (build first)\n" % exe_abs)
            return 1
        env = {}
        for k, v in (t.get("env") or {}).items():
            if os.path.normcase(os.path.abspath(v)) == os.path.normcase(exe_abs):
                env[k] = "@EXE@"
            elif norm_build in os.path.normcase(v):
                sys.stderr.write("gen-unit-tests: %s: env %s=%s refers to the build dir\n" % (t["name"], k, v))
                return 1
            else:
                env[k] = v
        for a in cmd[1:]:
            if norm_build in os.path.normcase(a):
                sys.stderr.write("gen-unit-tests: %s: argument %s refers to the build dir\n" % (t["name"], a))
                return 1
        if t.get("workdir"):
            sys.stderr.write("gen-unit-tests: %s: workdir %s not supported\n" % (t["name"], t["workdir"]))
            return 1
        exes.add(rel)
        entries.append({
            "name": t["name"],
            "suite": t.get("suite", []),
            "exe": rel,
            "args": cmd[1:],
            "env": env,
            "timeout": t.get("timeout", 30),
            "protocol": t.get("protocol", "exitcode"),
            "is_parallel": t.get("is_parallel", True),
        })
    doc = {
        "format": 1,
        "generated": time.strftime("%Y-%m-%d %H:%M:%S"),
        "source": "mesa/build/%s/meson-info/intro-tests.json" % os.path.basename(build),
        "note": ("exe is relative to run-mesa-tests.ps1 -Dir (the package's unit/ folder, same layout as the meson build dir); "
                 "@EXE@ in env is replaced by the absolute path of that exe; the working directory is -Dir; "
                 "pass = exit code 0 (gtest tests also return non-zero on any failed case)"),
        "exe_count": len(exes),
        "tests": entries,
        "skipped": skipped,
    }
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        json.dump(doc, f, indent=1, ensure_ascii=False)
        f.write("\n")
    print("gen-unit-tests: %d tests (%d exes), %d skipped -> %s" % (len(entries), len(exes), len(skipped), out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
