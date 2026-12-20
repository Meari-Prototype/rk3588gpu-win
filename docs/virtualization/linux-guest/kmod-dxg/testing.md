# kmod dxg 后端：测试

上级：[kmod dxg 后端](README.md)。类型与头文件的说明见 [reference.md](reference.md)。

## Linux 档单文件编译

用途：在电脑 WSL 里核对 ABI 头的声明、`_Static_assert` 与两个架构的编译结果，不需要 meson，也不运行任何内核调用。

判据：

- `gcc`（x86_64）与 `aarch64-linux-gnu-gcc` 都以 `-std=c11 -Wall -Wextra -Werror` 编过包含两个新头的翻译单元，退出 0，0 警告 0 错误；`_Static_assert` 全过。
- 不定义 `PAN_WDDM` 时，同一组头文件为空，翻译单元仍能编过。

命令（Ubuntu 24.04，gcc 13.3.0）：

```sh
cd <存放探针的临时目录>
MESA_SRC=<mesa 源码树>   # 指向实际参与构建的源码树
INC="$MESA_SRC/src/panfrost/lib/kmod"

gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_probe.c -o abi_probe.x86_64.o
aarch64-linux-gnu-gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_probe.c -o abi_probe.aarch64.o
gcc -std=c11 -Wall -Wextra -Werror -I"$INC" \
    -c abi_empty.c -o abi_empty.o
```

`abi_probe.c` 引用两个头里的每个结构、`LUID`、查询类型与 `Value` 位域；`abi_empty.c` 只包含头文件。两者是一次性的测试文件，不进仓库。

最近一次结果：

```
gcc exit=0
aarch64 exit=0
empty exit=0
```

## 分配类 ABI 头的单文件编译

用途：核对 `pan_wddm_abi_alloc.h` 的结构声明、大小与偏移断言，以及不定义 `PAN_WDDM` 时头文件为空。

`abi_alloc_probe.c` 引用新头里的每个结构与代码实际读写的字段；`abi_alloc_empty.c` 只包含三个头。命令：

```sh
cd <存放探针的临时目录>
MESA_SRC=<mesa 源码树>   # 指向实际参与构建的源码树
INC="$MESA_SRC/src/panfrost/lib/kmod"

gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_alloc_probe.c -o abi_alloc_probe.x86_64.o
aarch64-linux-gnu-gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_alloc_probe.c -o abi_alloc_probe.aarch64.o
gcc -std=c11 -Wall -Wextra -Werror -I"$INC" \
    -c abi_alloc_empty.c -o abi_alloc_empty.o
```

最近一次结果（Ubuntu 24.04，gcc 13.3.0）：

```
gcc exit=0
aarch64 exit=0
empty exit=0
```

## 同步、上下文、Escape 与提交 ABI 头的单文件编译

用途：核对 `pan_wddm_abi_sync.h` 的结构声明、大小与偏移断言，以及不定义 `PAN_WDDM` 和 Windows 档（`-D_WIN32 -DPAN_WDDM`）时头文件为空。

`abi_sync_probe.c` 引用新头里的每个结构与后端实际读写的字段（`Info.Flags.NoGPUAccess`、`Info.Flags.NtSecuritySharing`、`Flags.AllowFenceRewind`、`Flags.WaitAny`、`BroadcastContext[0]` 等）；`abi_sync_empty.c` 只包含四个头。命令：

```sh
cd <存放探针的临时目录>
MESA_SRC=<mesa 源码树>   # 指向实际参与构建的源码树
INC="$MESA_SRC/src/panfrost/lib/kmod"

gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_sync_probe.c -o abi_sync_probe.x86_64.o
aarch64-linux-gnu-gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_sync_probe.c -o abi_sync_probe.aarch64.o
gcc -std=c11 -Wall -Wextra -Werror -I"$INC" \
    -c abi_sync_empty.c -o abi_sync_empty.o
gcc -std=c11 -Wall -Wextra -Werror -D_WIN32 -DPAN_WDDM -I"$INC" \
    -c abi_sync_empty.c -o abi_sync_empty_win.o
```

最近一次结果（Ubuntu 24.04，gcc 13.3.0）：

```
gcc exit=0
aarch64 exit=0
empty exit=0
empty_win exit=0
```

## 硬件队列与硬件调度能力 ABI 头的单文件编译

用途：核对 `pan_wddm_abi_sync.h` 里硬件队列的四个结构与 `pan_wddm_abi_dev.h` 里的 `D3DKMT_WDDM_2_7_CAPS`、`KMTQAITYPE_WDDM_2_7_CAPS` 的声明、大小与偏移断言，以及不定义 `PAN_WDDM` 和 Windows 档（`-D_WIN32 -DPAN_WDDM`）时头文件为空。

`abi_hwq_probe.c` 引用这四个结构、能力结构与 `D3DDDI_CREATEHWQUEUEFLAGS`，字段取 `pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c`、`pan_wddm_fence.c` 与 `pan_wddm_xport_dxcore.c` 实际读写的每一项；`abi_hwq_empty.c` 只包含四个头。命令：

```sh
cd <存放探针的临时目录>
MESA_SRC=<mesa 源码树>   # 指向实际参与构建的源码树
INC="$MESA_SRC/src/panfrost/lib/kmod"

gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_hwq_probe.c -o abi_hwq_probe.x86_64.o
aarch64-linux-gnu-gcc -std=c11 -Wall -Wextra -Werror -DPAN_WDDM -I"$INC" \
    -c abi_hwq_probe.c -o abi_hwq_probe.aarch64.o
gcc -std=c11 -Wall -Wextra -Werror -I"$INC" \
    -c abi_hwq_empty.c -o abi_hwq_empty.o
gcc -std=c11 -Wall -Wextra -Werror -D_WIN32 -DPAN_WDDM -I"$INC" \
    -c abi_hwq_empty.c -o abi_hwq_empty_win.o
```

期望值是按 SDK 头手算的，另用一份只包含 SDK 头的断言文件在 Windows 侧编一遍复核，两边的大小与偏移相同。`abi_hwq_sdk_check.c` 包含 `windows.h` 与 `d3dkmthk.h`，对同一批大小与偏移各写一条 `static_assert`；命令（在 `vcvarsall.bat x64` 起的壳里）：

```
cl /nologo /W4 /c /Tc abi_hwq_sdk_check.c
```

所用 SDK：Windows SDK `10.0.26100.0`（`C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0`），结构在 `shared/d3dkmthk.h`、`shared/d3dkmdt.h` 与 `shared/d3dukmdt.h`，行号见 [reference.md](reference.md) 的布局表。

最近一次结果（Ubuntu 24.04，gcc 13.3.0；MSVC 工具集 14.44.35207）：

```
gcc exit=0
aarch64 exit=0
empty exit=0
empty_win exit=0
CL_EXIT=0        （abi_hwq_sdk_check.c，0 警告）
```

## 换宏后的单文件编译（Linux 来宾档）

用途：核对换宏后的四个 `.c` 在 Linux 来宾档能单独编过，并确认不引用只存在于 Windows 的符号。编译在电脑 WSL（Ubuntu 24.04，gcc 13.3.0）里做，`gcc` 与 `aarch64-linux-gnu-gcc` 各一份。

命令（`INC` 按文件所需给出；`FLAGS` 里的宏是 meson 平时提供的构建配置，警告抑制是 Mesa 自身头文件与共享契约头需要的）：

```sh
MESA_SRC=<mesa 源码树>
REPO=<主仓库>
OUT=<临时输出目录>
INC="-I$MESA_SRC/src -I$MESA_SRC/src/panfrost -I$MESA_SRC/src/panfrost/lib \
     -I$MESA_SRC/src/panfrost/lib/kmod -I$MESA_SRC/include -I$REPO/driver"
FLAGS="-std=c11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-multichar \
       -Wno-missing-field-initializers -Wno-unused-function -D_GNU_SOURCE \
       -DHAVE_PTHREAD=1 -DHAVE_STRUCT_TIMESPEC=1 -DUTIL_ARCH_LITTLE_ENDIAN=1 \
       -DUTIL_ARCH_BIG_ENDIAN=0 -DPAN_WDDM"

for f in pan_wddm_kmod pan_wddm_kmod_submit pan_wddm_fence pan_kmod; do
   gcc $FLAGS $INC -c "$MESA_SRC/src/panfrost/lib/kmod/$f.c" -o "$OUT/$f.x86_64.o"
   aarch64-linux-gnu-gcc $FLAGS $INC \
      -c "$MESA_SRC/src/panfrost/lib/kmod/$f.c" -o "$OUT/$f.aarch64.o"
done
```

`-Wno-unused-function` 的原因：`pan_kmod.h` 的 Linux 来宾档分支包含 Mesa 的 libdrm 替身头 `src/util/libdrm.h`，该头把 `drmGetMagic` 定义为 `static`。当 `FLAGS` 缺这条抑制时，这四个文件都不引用 `drmGetMagic`，该函数触发 `-Wunused-function`。`-Werror` 使这条警告成为错误，编译在 `src/util/libdrm.h` 的 `drmGetMagic` 定义处失败。该定义在 Mesa 侧的头文件里，四个文件自身的代码行没有警告与错误。meson 的来宾构建本来就带这条抑制：顶层 `meson.build` 的 `_trial_c` 含 `-Wno-unused-function`，随 `c_args` 用到每个 C 目标文件。

最近一次结果（Ubuntu 24.04，gcc 13.3.0）：

```
gcc pan_wddm_kmod.c EXIT=0
aarch64-linux-gnu-gcc pan_wddm_kmod.c EXIT=0
gcc pan_wddm_kmod_submit.c EXIT=0
aarch64-linux-gnu-gcc pan_wddm_kmod_submit.c EXIT=0
gcc pan_wddm_fence.c EXIT=0
aarch64-linux-gnu-gcc pan_wddm_fence.c EXIT=0
gcc pan_kmod.c EXIT=0
aarch64-linux-gnu-gcc pan_kmod.c EXIT=0
```

## 传输层的单文件编译（Linux 来宾档）

用途：核对 `pan_wddm_xport_dxcore.c` 与两个传输共用的 `pan_wddm_xport_enum.c` 在 Linux 来宾档能单独编译，两个架构都不出现来自这两个文件的警告与错误。编译在电脑 WSL（Ubuntu 24.04，gcc 13.3.0）里做，`INC` 与 `FLAGS` 同上一节的换宏编译，含 `-Wno-unused-function`。

```sh
MESA_SRC=<mesa 源码树>
REPO=<主仓库>
OUT=<临时输出目录>
INC="-I$MESA_SRC/src -I$MESA_SRC/src/panfrost -I$MESA_SRC/src/panfrost/lib \
     -I$MESA_SRC/src/panfrost/lib/kmod -I$MESA_SRC/include -I$REPO/driver"
FLAGS="-std=c11 -Wall -Wextra -Werror -Wno-unused-parameter -Wno-multichar \
       -Wno-missing-field-initializers -Wno-unused-function -D_GNU_SOURCE \
       -DHAVE_PTHREAD=1 -DHAVE_STRUCT_TIMESPEC=1 -DUTIL_ARCH_LITTLE_ENDIAN=1 \
       -DUTIL_ARCH_BIG_ENDIAN=0 -DPAN_WDDM"

for f in pan_wddm_xport_dxcore pan_wddm_xport_enum; do
  gcc $FLAGS $INC -c "$MESA_SRC/src/panfrost/lib/kmod/$f.c" \
      -o "$OUT/$f.x86_64.o"
  echo "gcc $f.c EXIT=$?"
  aarch64-linux-gnu-gcc $FLAGS $INC -c "$MESA_SRC/src/panfrost/lib/kmod/$f.c" \
      -o "$OUT/$f.aarch64.o"
  echo "aarch64-linux-gnu-gcc $f.c EXIT=$?"
done
```

最近一次结果（Ubuntu 24.04，gcc 13.3.0）：

```
gcc pan_wddm_xport_dxcore.c EXIT=0
aarch64-linux-gnu-gcc pan_wddm_xport_dxcore.c EXIT=0
gcc pan_wddm_xport_enum.c EXIT=0
aarch64-linux-gnu-gcc pan_wddm_xport_enum.c EXIT=0
```

当 `FLAGS` 缺 `-Wno-unused-function` 时，两个架构的编译都在 Mesa 侧的头文件行上失败，本文件的代码行没有诊断。下面是 x86_64 一次的原文，aarch64 一次的诊断与退出码相同：

```
In file included from $MESA_SRC/src/panfrost/lib/kmod/pan_kmod.h:37,
                 from $MESA_SRC/src/panfrost/lib/kmod/pan_wddm_xport.h:55,
                 from $MESA_SRC/src/panfrost/lib/kmod/pan_wddm_xport_dxcore.c:38:
$MESA_SRC/src/util/libdrm.h:55:1: error: ‘drmGetMagic’ defined but not used [-Werror=unused-function]
   55 | drmGetMagic(int fd, drm_magic_t * magic)
      | ^~~~~~~~~~~
cc1: all warnings being treated as errors
```

`$MESA_SRC/src/util/libdrm.h` 是 Mesa 的 libdrm 替身头，其中的 `drmGetMagic` 定义为 `static`，来宾档的传输不引用它。该头经 `pan_wddm_xport.h` 的 `#include "pan_kmod.h"` 与 `pan_kmod.h` 的 Linux 来宾档分支 `#include "util/libdrm.h"` 进入本翻译单元。`-Werror` 使 `-Wunused-function` 成为错误，因此单文件命令与 `-Wno-unused-function` 一起使用。meson 的来宾构建带同一条抑制，仍编译通过 `pan_wddm_xport_dxcore.c`。

## 传输层枚举核对

用途：核对新传输经 `libdxcore.so` 枚举到的适配器个数与 LUID 与 `dxgprobe` 相同。测试程序只在 Linux 编，是一次性的，不进仓库；它引用 `pan_wddm_xport_dxcore` 的 `enum_adapters`，并按 `dxgprobe` 的格式打出 `ADAPTERS` 与 `ADAPTER` 行。`mesa_log` 在测试程序里给一个最小的 stderr 实现，只为链接，不改生产代码的日志依赖。

```sh
gcc $FLAGS $INC "$OUT/xport_dxcore_selftest.c" \
    "$OUT/pan_wddm_xport_dxcore.x86_64.o" "$OUT/pan_wddm_xport_enum.x86_64.o" \
    -o "$OUT/xport_dxcore_selftest" -ldl
"$OUT/xport_dxcore_selftest"
<dxgprobe 的路径> | grep ADAPTER
```

最近一次结果（电脑 WSL，x86_64）：

```
TRANSPORT enum_adapters ret=0
ADAPTERS count=2
ADAPTER 0 LUID=0x00000000:0x6A150553 sources=0
ADAPTER 1 LUID=0x00000000:0x6A150664 sources=0
```

`dxgprobe` 的两行：

```
ADAPTERS count=2
ADAPTER 0 LUID=0x00000000:0x6A150553 sources=0
ADAPTER 1 LUID=0x00000000:0x6A150664 sources=0
```

两边的个数与每个 LUID 相同。

## Windows 档的三架构构建

用途：核对换宏没有把 Windows 档编坏，并取得改动前后的目标文件做代码段比较。

命令（`-Src` 指向独立源码树，各架构用自己的构建目录；Vulkan 与 D3D 用户态驱动各编一遍）：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch <arch> -Src <源码树> -BuildDir <构建目录>
pwsh -NoProfile -File mesa\x4-panfrost.ps1 -D3d10umd -Arch <arch> -Src <源码树> -BuildDir <构建目录>
```

`<arch>` 取 `arm64`、`x64`、`x86`。六次构建都退出 0，改到的文件没有警告。

## Windows 档代码段比较

用途：验收要求 Windows 档编出的代码逐字节不变。比较的是目标文件的 `.text`，不看调试信息与字符串表。

命令：

```sh
OBJDUMP=<LLVM 的 llvm-objdump>
"$OBJDUMP" -d --section=.text <目标文件> | sed '1,2d' | sha256sum
```

目标文件在构建目录的 `src/panfrost/lib/kmod/` 下：`pan_kmod.c`、`pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c` 在 `libpankmod_lib.a.p/`，`pan_wddm_fence.c` 在 `libpankmod_fence_lib.a.p/`。

最近一次结果：三个架构、Vulkan 与 D3D 两套构建、四个目标文件的哈希全部相同。例如 arm64 的 Vulkan 构建：

```
before pan_kmod              8b1ad74027074712a44c5075a264e0a9
after  pan_kmod              8b1ad74027074712a44c5075a264e0a9
before pan_wddm_kmod         e2c8816351e0ad83bada92e33840ecd8
after  pan_wddm_kmod         e2c8816351e0ad83bada92e33840ecd8
before pan_wddm_kmod_submit  87ad192639a93f5a2e737f9eced6bc00
after  pan_wddm_kmod_submit  87ad192639a93f5a2e737f9eced6bc00
before pan_wddm_fence        4d3a47ef96772c3994e22d064521cf63
after  pan_wddm_fence        4d3a47ef96772c3994e22d064521cf63
```

`pan_kmod.c` 与 `pan_wddm_kmod.c` 里的 assert 把 `__LINE__` 编成常量。两处改动都用 `#line` 把行号接回改动前的编号，才得到相同的 `.text`。其后 `#line` 已去掉，该比对结果只对当时的提交成立。

## 单元测试

本模块的 ABI 头只做类型与大小断言，没有可单测的行为；断言在每次编译时执行。设备、分配与提交的行为测试见后续实现与 `pan_wddm_*_test.c`。

两个传输共用的两段式适配器枚举由 `pan_wddm_xport_enum_test.c`（meson 测试名 `pan_wddm_xport_enum`，`panfrost` 套件，只在 x64 主机运行）覆盖。假的 `D3DKMTEnumAdapters3` 与 `D3DKMTEnumAdapters2` 按用例回给定的 `NTSTATUS` 与个数，核对以下几点：

- `D3DKMTEnumAdapters3` 为 `NULL` 时只调 `D3DKMTEnumAdapters2`；存在且两段都成功时不调 `D3DKMTEnumAdapters2`，`Filter` 带计算专用与显示专用两位。
- 第一段回 `STATUS_BUFFER_TOO_SMALL` 或 `STATUS_BUFFER_OVERFLOW` 时仍按返回的个数分配数组。
- `D3DKMTEnumAdapters3` 第一段失败、没有适配器、第二段失败时改用 `D3DKMTEnumAdapters2`。
- 两段之间个数减少时按第二段的个数截断，增加时枚举失败。
- `D3DKMTEnumAdapters2` 任一段失败时返回 -1、出参为 `NULL` 与 0；每种原因只在第一次写日志，其后只计数。

输入取开发板实测的个数（宿主第二段 2 个、来宾 3 个）与来宾适配器的 LUID。电脑上单独链接运行一次的结果（Windows x64，clang-cl）：末行 `RESULT PASS`，退出码 0，标准错误输出四行原因，每种原因一行。

mesa 的 x64 单测（含 panfrost kmod 的测试程序）：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <源码树> -BuildDir <构建目录>
```

最近一次结果见 `testlog.txt`：94 条测试，`Ok: 93`、`Fail: 0`、`Skipped: 1`、退出 0；改到的文件（`pan_wddm_kmod.c`、`pan_wddm_xport_dxcore.c` 与四个 ABI 头）在三个架构的 Windows 构建里都没有警告，Windows 档编译出的目标文件包含 `pan_wddm_kmod.c`、`pan_wddm_kmod_submit.c` 与 `pan_wddm_xport_kmt.c`（`libpankmod_lib.a`）。

## 开发板测试

本模块在来宾里的功能判据（适配器枚举、建设备、四条 `0xC00` DEV_QUERY）见 [Linux 来宾](../README.md)与 [design.md](design.md)。

[design.md](design.md)"上板结果与未验证"里的两项由切片 `VRT-LNX-DXG:wsl-enum3`（同目录 `board-checks.psd1`）判，判定全部取读数，不需要有人在场。它要开虚拟机监控程序的那次启动（这次启动可能停止响应或蓝屏，前提与恢复见[平台与工具的测试](../../platform/testing.md)）与板上已装好的 WSL 发行版；切片自己不改启动项、不重启整板，普通启动下前提不满足，判 INVALID。

1. 只读一步：这次开机有没有监控程序与 `vmms`（前提）。
2. 展开 `virt-tools.zip`（与 `VRT-PLAT-VM:recover` 同一个包，生成方法见[来宾搭建的测试](../../platform/guest-vm/testing.md)的"开发板切片"），其中有电脑上的 WSL 交叉编出的 aarch64 `dxgprobe`。
3. 列出发行版（至少一个，前提），`wsl --shutdown` 让 WSL 的虚拟机停下，再在缺省发行版里运行 `dxgprobe -enum3`。WSL 的虚拟机这时重新开机，系统把它的工作者进程交给驱动，内核日志写一行 `SetVirtualMachineData`（原文见[虚拟机数据的参考](../../kmd-pv/vm-data/reference.md)）。

| 项 | 判据 |
|---|---|
| 主流程 | `RESULT libdxcore=1 dxg=1 adapters=<n> rk3588=1 exit=0` |
| `D3DKMTEnumAdapters3` | `ENUM3 RESULT export=1 nt=0x00000000 count=<n> in_enum2=<n> exit=0`；本 GPU 在 `EnumAdapters2` 里的 LUID 也出现在 `ENUM3 ADAPTER` 行里，`in_enum2=1` |
| 适配器名与芯片名 | 末行 `ADAPTERREGISTRYINFO RESULT … ours=ok`：本适配器的 `ADAPTERREGISTRYINFO` 答得出来（判据 `reg.ours`）。`ours=bad other_ok>=1` 表示同一路查询对别家适配器成、对本驱动不成，只有本驱动失败；`ours=bad other_ok=0` 表示两家都不成，归 WSL 一侧。板上的 WSL 只给出本 GPU 一个适配器时 `other_*=0`，没有对照，仍按 `ours` 判 |
| Linux 位 | 这一步的内核日志有 `SetVirtualMachineData … linux 1`（`DXGK_VIRTUALMACHINEDATAFLAGS` 位 1，见[虚拟机数据的平台说明](../../kmd-pv/vm-data/platform.md)） |
| 内核日志 | 没有 `E` 级行，没有页错误与超时恢复 |

`-enum3` 的调法与 mesa 的传输相同：`Filter` 置计算专用与显示专用两位，两段式调用。导出不在时探针写 `ENUM3 RESULT export=0`，切片判 FAIL；这时传输照旧退回 `D3DKMTEnumAdapters2`，结论写进 [design.md](design.md)。探针的输出行见 [WSL 探针的参考](../wsl-probe/reference.md)。

适配器名与芯片名这一项：`ADAPTERREGISTRYINFO` 读的是适配器软件键（`Control\Class\{4d36e968-…}\000N`，与 `Control\Video\{GUID}\000N` 同一份内容）上的 `HardwareInformation.*`，本驱动由 INF 的 `[Gpu_Device.NT]` 引用的 `[Gpu_HardwareInformation_AddReg]` 写。INF 一个都不写、以及写在设备硬件键（`[Gpu_Device.NT.HW]`）上时，来宾里这一项都回 `0xC0000033`（`STATUS_OBJECT_NAME_INVALID`，即注册表值名不在读的那一处；硬件键上五个值都在时也回这个码，读数见包 30.26.1214.1718；落点依据见[注册表参数的参考](../../../kmd/diagnostics/registry/reference.md)的"不由驱动读取的值"）。探针同时对每个适配器查一次这一项、只有 `EnumAdapters3` 才给出的适配器（`in_enum2=0`：计算专用、显示专用、WARP）另查一次，就是把"只有本驱动失败"与"都失败"分开的那份对照读数。判据运行器的输出里这两行原文（`ADAPTER <i> ADAPTERREGISTRYINFO`、`ADAPTERREGISTRYINFO RESULT`）就是结论，不需要另外跑命令。

## 判据汇总

本表列出本模块的源码范围与开发板切片：`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VRT-LNX-DXG:wsl-enum3`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/lib/kmod/pan_wddm_xport_dxcore.c`、`mesa:src/panfrost/lib/kmod/pan_wddm_xport_enum.c` | — |
| `wsl-enum3` | 切片 | `VRT-LNX-DXG:wsl-enum3` | — |

- `code` 取本模块的 Linux 传输与两个传输共用的两段式枚举，切片判的就是这两处依赖的 `libdxcore` 入口。ABI 头与 `meson.build` 是 Windows 档与来宾档共用的文件，不写进来。
- 本表暂不列 `L2` 行：枚举的单测在 mesa 的 x64 构建里运行，见上文"单元测试"一节。
