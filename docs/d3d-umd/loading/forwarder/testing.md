# 转发 DLL 的测试

本文件写这个模块怎么测、判据是什么。用法见 [reference.md](reference.md)。

## 电脑上

| 项 | 覆盖什么 | 怎么运行 |
|---|---|---|
| 构建脚本自检 | 输入两份驱动的架构与导出名、产物是 ARM64X、两个视图的导出名与实体逐条相同、无转发项、导入只有系统 DLL、版本号一致；`OpenAdapter` 的三种导出组合 | 每次生成驱动包由 `tools/build.ps1` 调用，也可单独运行 |
| 装载演练（正例） | 纯 x64 垫片与 x64 实体同在 `pctest\`，`shimcheck-x64` 用标志 0 装载、调 `D3DKMTCloseAdapter`，核对实体已被装进进程 | 同上，明细在工作目录的 `shimcheck-pc.txt`，摘要抄进 `build-umdfwd.txt` |
| 导出面核对 | `fwdcheck-x64 -shim`：49 个名字全部解析到垫片本身，转发项为 0 | 同上，明细在 `fwdcheck-pc.txt` |
| 装载演练（负例） | 把实体挪走：调用返回失败值、进程不崩溃、捕到含实体全路径与 `GetLastError 126` 的 `RKSHIM` 行；运行完放回并复核哈希 | 同上，明细在 `shimcheck-pc-noentity.txt` |
| 视图静态核对 | 有现成的垫片时，`peview.ps1` 查两个视图的 machine、导出数、导入 DLL | `pwsh -NoProfile -File umdfwd\peview.ps1 <垫片 DLL>` |

- 垫片本身没有单元测试。它是脚本与 PE 核对工具，没有可单测的库代码。
- x86 版驱动走的 32 位专用代码有一项单测：`src/util/tests/hash_table/u64_free_order.c`。它在 `hash_table_u64` 扩容后的条目数组上挂析构回调，检查数组释放时所有键已清空，即键的析构回调先运行。条目数取 16、17、开发板两份转储里出事的 22 与 46、1000，两种释放路径各运行一遍。
  - 64 位构建里它返回 77（跳过）：64 位没有键的析构回调。
  - x86 的 D3D 用户态驱动构建用 `-Dbuild-tests=false`，不编这项单测。要在 x86 上运行，用 x86 构建目录里 `src/util/hash_table.c` 的编译命令编它，链接同一构建目录的 `src/util/libmesa_util.a`、`src/c11/impl/libmesa_util_c11.a`、`src/util/blake3/libblake3.a` 与系统的 `synchronization.lib`，再运行。
  - 判据：末行 `RESULT PASS failures=0`，退出码 0。未改的 x86 库是 `RESULT FAIL failures=13`。
- 电脑上只能核 x64 一侧：ARM64X 映像在 x64 Windows 上报 193 装不进，演练用同一份源码编的纯 x64 垫片。
- mesa 侧的 `src/gallium/targets/d3d10umd/tests/tri.cpp` 是手工测试程序，本包的构建用 `-Dbuild-tests=false`，不编它。

### D3D9 可选导出验证

电脑上覆盖三种输入。输出原文见 [D3D9 可选导出](reference.md#D3D9%20可选导出)。

| 输入 | 结果 |
|---|---|
| ARM64、x64 都导出 `OpenAdapter` | 两个视图各 50 个导出、全部本模块实现；`OpenAdapter` 不是转发项 |
| 两份都不导出 | 正式生成驱动包退出码 0；两个视图各 49 个导出；日志含 `OpenAdapter not exported by the UMD: D3D9 entry not shimmed` |
| 只有一份导出 | 两个方向都以退出码 1 结束；错误分别指出缺失的 ARM64 或 x64 实体路径 |

把 .def 补上 `OpenAdapter` 再链接同一份 `d3dshim.c` 目标文件，链接通过、导出表变成 50 项且没有转发项（`peview`：`VIEW machine=x64 exports=50 forwarded=0`）。

## 板上

判据里的 `<N>` 是当前实体的导出名总数。`OpenAdapter` 是否计入由两份实体决定。

1. 查注册名是不是 ARM64X 垫片（静态，不改任何东西）：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\umdfwd\peview.ps1 -Quiet -Path C:\rock5t\drivers\rk3588gpu\<版本>\wddm\rk3588gpu_umd.dll"
   ```

   判据：两个 `VIEW` 行；`forwarded=0`；`imports=KERNEL32.dll`；`exports=<N>` 与实体相同。

2. 用 `shimcheck-arm64.exe` 在原生进程里核对垫片装到了同目录实体：

   ```
   ssh <开发板> "C:\rock5t\drivers\rk3588gpu\<版本>\umdfwd\shimcheck-arm64.exe C:\rock5t\drivers\rk3588gpu\<版本>\wddm\rk3588gpu_umd.dll -d3d"
   ```

   判据：`SHIMCHECK-LOAD` 的 `machine=0xAA64`；`SHIMCHECK-CALL D3DKMTCloseAdapter(hAdapter=0) ret=0x…… ok`；`SHIMCHECK-ENTITY path="rk3588gpu_umd_arm64.dll" loaded=1 machine=0xAA64 same_dir=1`；末行 `RESULT pass`。

3. 换成 `shimcheck-x64.exe` 再运行一次。判据：`machine=0x8664`；实体是 `rk3588gpu_umd_x64.dll`、`loaded=1 same_dir=1`；`RESULT pass`。

4. 导出面按运行时的标志核对（`fwdcheck` 的 `fwd` 列全为 `-`）：

   ```
   ssh <开发板> "C:\rock5t\drivers\rk3588gpu\<版本>\umdfwd\fwdcheck-arm64.exe C:\rock5t\drivers\rk3588gpu\<版本>\wddm\rk3588gpu_umd.dll -shim"
   ```

   判据：`FWDCHECK-SUMMARY names=<N> forwarded=0 resolved=<N> failed=0 targets=1 same_dir=1`；`FWDCHECK-SHIM forwarded=0 resolved_in_self=1`；`RESULT pass`。

第 1～4 条写成切片 `D3D-LOAD-FWD:shim`（同目录 `board-checks.psd1`），另用正斜杠写的路径把第 2 条再跑一次，核对检查工具的路径处理。

5. 查各进程装了哪几件：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\tmp\umd-mods.ps1 -Name 'dwm;WUDFHost'"
   ```

   判据：dwm 是 `exe=arm64 umd_files=2`，名字是 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_arm64.dll`；两个 `MOD` 都在 `REGISTERED` 目录。

6. 原地升级换目录后再查第 5 项：`MOD` 里的实体应指向新的 FileRepository 目录，`install-resident.ps1` 不再输出 `still running the previous ARM64 UMD` 警告。

7. x64 程序用 `d3d11probe -appsel`：`APPSEL-PROC` 的 `build=x64`；`APPSEL-UMDFILE` 的 `machine=arm64x`；`APPSEL-UMDLOAD` 是 `load=ok`；每一项的 `mods=` 里有 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_x64.DLL`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.1623 | 纯转发：两个视图各 49 个名字全部解析到同目录目标，`RESULT pass`；dwm 与 WDDM 宿主进程各装两件，路径都在当前 FileRepository 目录；x64 程序的模块列表里有两件 |
| 2026-10-16 | 0.0.1016.1543（回退演练） | 单件式旧包里 dwm 只装 `rk3588gpu_umd.dll` 一件，`umd_files=1` |
| 2026-10-28 | 0.0.1027.9986 | 电脑上：两个视图各 49 个导出全在本模块、`forwarded=0`、导入只有 `KERNEL32.dll`；`shimcheck-x64` 正例 `RESULT pass`、负例 `RESULT fail` 并捕到 `RKSHIM … GetLastError 126`。开发板上未验证 |
| 2026-12-05 | 30.0.1205.146 | 通过（切片 `D3D-LOAD-FWD:shim`）：`shimcheck-arm64`、`shimcheck-x64`、正斜杠路径一项与 `fwdcheck-arm64 -shim` 都是 `RESULT pass`，`peview.ps1` 一步判据 PASS |
| 2026-12-12 | 30.26.1212.1450 | 打开垫片跟踪开关的核对由切片 `D3D-LOAD-FWD:trace-switch` 判，全项通过：开关关时日志文件不增长（`SHIMTRACE off before=126795076 after=126795076 grew=0 stderr_trace=0 exit=0`），开时增长 4524 字节（`SHIMTRACE on before=126795076 after=126799600 grew=4524 stderr_trace=49 exit=0`），文件与标准错误各 17 行 `RKSHIM TRACE`（首行 `RKSHIM TRACE pid=2964 entity-load ok path=…ulkan_panfrost_arm64.dll`）。同一个包上先跑的一轮读数相同（`grew=4524`、`stderr_trace=49`，pid 与 FileRepository 目录不同），两轮都通过。出处 `20261212-1457-board-run/summary.txt` 第 10～17 行与 `20261212-1431-board-run/summary.txt` 第 10～17 行（日志不入库） |

## 判读要点

- `fwdcheck` 与 `shimcheck` 都只装载与解析（`shimcheck` 另调一个不创建对象的导出），通过只说明装载链对，不说明驱动能建设备。
- 垫片在标志 0 下也能工作，`fwdcheck -plain` 不再是对照负例；要核"导出不是转发项"看 `-shim` 的 `FWDCHECK-SHIM` 行。
- 板上的 `shimcheck-x64.exe` 是 x64 模拟进程，看到的是 EC 视图。判它落在哪一侧看 `SHIMCHECK-ENTITY` 的文件名与 machine。
- 换包后 dwm 不重启就还装着旧目录的实体，这时 `umd-mods.ps1` 的 `MOD` 路径会指向旧目录；设备重建后应出现新目录那一份。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-LOAD-FWD:<切片名>` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:umdfwd/d3dshim.c`、`gpu-win:umdfwd/shimcore.h`、`gpu-win:umdfwd/rk3588gpu_umd.rc`、`gpu-win:umdfwd/build-umdfwd.ps1`、`gpu-win:umdfwd/shimcheck.c`、`gpu-win:umdfwd/fwdcheck.c`、`gpu-win:umdfwd/peview.ps1`、`mesa:src/gallium/targets/d3d10umd/rk3588gpu_umd.rc.in` | — |
| `shim` | 切片 | `D3D-LOAD-FWD:shim` | — |
| `trace-switch` | 切片 | `D3D-LOAD-FWD:trace-switch` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的 D3D 垫片源码、两份版本资源、构建脚本与切片用到的三个核对工具。`shimcore.h` 与 `build-umdfwd.ps1` 也是 Vulkan、OpenGL、OpenCL 与 MFT 垫片的公共部分（[umdfwd/README.md](../../../../umdfwd/README.md)），切片核对的装载链（`rk_ensure`、`rk_load_entity`）就在 `shimcore.h` 里，所以照样写进来；别的垫片改动这两个文件时本模块的读数同样变旧。不写进这一行的有：`forwarder.rc`（Vulkan 与 OpenGL 垫片的版本资源）、`umd-mods.ps1`（开发板步骤第 5、6 条用，不在切片里）、实体的导出表 `d3d10.def.in`（D3D9 与 D3D12 的模块也写它）、实体的编译单元 `d3d10_gdi.c`、`d3d10_panfrost.c` 与目标的 `meson.build`（归 D3D 用户态驱动的别的模块），以及 `driver/rk3588gpu.inf`。
- 本表没有 `L2` 行。"电脑上"一节的检查都在 `umdfwd/build-umdfwd.ps1` 里（输入核对、产物核对、`shimcheck-x64` 的正负两例与 `fwdcheck-x64 -shim`），它要两份已编好的 D3D 用户态驱动实体（`-Arm64Umd`、`-X64Umd`）；`peview.ps1` 同样依赖已生成的垫片产物。x86 的 `u64_free_order` 单测测的是上游 `src/util` 的代码，也不写进来。
- `shim` 即"板上"一节第 1～4 条，另用正斜杠写的路径把第 2 条再跑一次；只装载与解析，离屏，不需要人在场。第 5～7 条不在判据文件里。
- `trace-switch` 核对 `shimcore.h` 的跟踪开关（开关的定义见[来宾里 ICD 查找的设计](../../../virtualization/umd-guest/icd/design.md)）：同一个驱动包上运行两次 `vkmini`，经系统的 Vulkan 装载器装垫片、再装实体。不设 `RKSHIM_TRACE` 的一次，跟踪文件 `C:\rock5t\tmp\vkshim-trace.log` 不增长、标准错误没有 `RKSHIM TRACE` 行；设 `RKSHIM_TRACE=1` 的一次，文件增长，文件与标准错误都有 `entity-load ok` 一行。两次都以 0 退出。期望由同一次运行的前后读数推出；离屏，不需要人在场。
