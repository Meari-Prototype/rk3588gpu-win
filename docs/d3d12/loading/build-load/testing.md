# 构建与装载的测试

本文件写构建与装载在电脑上的检查、开发板上的判据与验证记录。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| Vulkan 驱动不变 | 同一构建目录不带 `-D3d12` 再编一次 ARM64 | `vulkan_panfrost.dll` 的 `dumpbin /exports` 与带 `-D3d12` 时逐行相同 |
| x64 实体与单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 全部单测通过，条数不比不带 `-D3d12` 的基线少；`d3d12` 套件在 `testlog.txt` 里（套件名 meson 报作 `d3d12:`），套件共 9 项：`D12-LOAD-ADPT`（参数校验）、`D12-LOAD-VER`（版本协商）、`D12-LOAD-LOG`（日志）、`D12-LOAD-POL`（开关判定）、`D12-LOAD-CAPS`（能力回答）、`D12-LOAD-DDI`（函数表的桩）、`D12-LOAD-DDI (fill)`（填表入口）、`D12-LOAD-DEV`（建设备与销毁）、`D12-TEST-UNIT`（模拟运行时走全程） |
| 各架构的结构大小与字段位移 | 见下面“各架构的结构大小与字段位移的核对命令” | 三次 `clang-cl` 退出码 0；x64 与 x86 各打印 52 行并运行通过，取值与 `d3d12_layout_assert.h` 对应那一支的 52 条静态断言一致；ARM64 只编不运行，静态断言即核对。任一条编不过，说明该架构的实体对运行时给的同一段 `pData` 的解释与本文件记的不同 |
| 垫片 | `pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <ARM64 产物> -X64Dll <x64 产物> -OutputName rk3588gpu_umd12.dll -Arm64Target rk3588gpu_umd12_arm64.dll -X64Target rk3588gpu_umd12_x64.dll -ShimSource d3d12shim.c -Kind d3d12 -RequiredExport OpenAdapter12` | 末行 `UMDFWD workdir`，退出码 0；电脑演练的 `SHIMCHECK-` 行显示实体已从同目录装载，`OpenAdapter12(NULL)` 返回 `0x80070057` |
| INF 里的 D3D12 各行 | 打包时由 `tools\build.ps1` 与 `infverif` 核对 | 四件在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各恰一次，两个注册值都是 4 项，`infverif /w /v` 0 警告 |
| 驱动包 | `tools\build.ps1 <现有参数>`（缺省） | `SELFTEST: PASS`；`wddm\` 有四件文件；盖章的 INF 的 `UserModeDriverName` 与 `UserModeDriverNameWow` 各有第 4 项；日志有四件的定位行 |
| `-WithD3d12` 不再需要 | `tools\build.ps1 <现有参数> -WithD3d12` | 只多一行 `-WithD3d12 is no longer needed: ...`，文件清单与 build-info 与不给时相同 |

### 各架构的结构大小与字段位移的核对命令

`src/panfrost/d3d12/tests/d3d12_layout_probe.c` 打印能力回答与十二张函数表用到的 35 个结构的 `sizeof` 与 17 项 `offsetof`，并按同目录 `d3d12_layout_assert.h` 的静态断言核对。`d3d12_layout_assert.h` 按指针宽度分两支：64 位一支对 x86_64 与 aarch64，`_M_IX86` 一支对 i686，每一支 52 条。两个文件都不属于任何构建目标：驱动产物与单测都不包含它们，只有下面这一段命令会编。在同一个 cmd 会话里逐行运行：

```cmd
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64
set WDK=%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.x64.10.0.26100.6584\c\Include\10.0.26100.0
set INCLUDE=%WDK%\um;%WDK%\shared;%INCLUDE%
cd /d <仓库根目录>
if not exist tmp\d3d12-layout mkdir tmp\d3d12-layout
clang-cl /nologo /std:c17 mesa\src\mesa-26.0.8\src\panfrost\d3d12\tests\d3d12_layout_probe.c /Fe:tmp\d3d12-layout\d3d12_layout_probe.exe
tmp\d3d12-layout\d3d12_layout_probe.exe
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvarsall.bat" x64_x86
set INCLUDE=%WDK%\um;%WDK%\shared;%INCLUDE%
clang-cl /nologo /std:c17 /clang:-target /clang:i686-pc-windows-msvc mesa\src\mesa-26.0.8\src\panfrost\d3d12\tests\d3d12_layout_probe.c /Fe:tmp\d3d12-layout\d3d12_layout_probe_x86.exe
tmp\d3d12-layout\d3d12_layout_probe_x86.exe
clang-cl /nologo /std:c17 /clang:-target /clang:aarch64-pc-windows-msvc /c mesa\src\mesa-26.0.8\src\panfrost\d3d12\tests\d3d12_layout_probe.c /Fo:tmp\d3d12-layout\d3d12_layout_probe_arm64.obj
```

- 第三次 `vcvarsall` 换成 `x64_x86` 是为了链 i686 的程序：链接要用 x86 的库，先按 x64 编完再换。32 位程序在这台电脑上直接运行，取值是该架构的实际值。
- x86_64 与 i686 各编出来运行一次，读 64 位与 32 位的取值；最后一行按 `aarch64-pc-windows-msvc` 只编不运行，静态断言即核对 ARM64。ARM64 一侧的核对走的是这一条，不是 mesa 的 ARM64 构建：mesa 的 ARM64 是交叉档，单测不编也运行不了，编不到 `tests/` 下的文件。
- 同一构建目录上的 `-D3d12` 档与 `-D3d10umd` 档不能直接互换。两档的差别里，主档每次都显式传 `-Dgallium-drivers=`、`-Dopengl=false`、`-Dbuild-tests=true`、`-Dmesa-clc=system`、`-Dvulkan-drivers=panfrost`、`-Dpanthor-win=enabled`，`meson setup --reconfigure` 会把这六项改回主档取值；唯一没有显式传、会被留在目录里的是 d3d10umd 档的 `-Dgallium-d3d10umd=true`，于是 `-D3d12` 档的 `meson setup --reconfigure` 报 `meson.build:774: ERROR: The d3d10umd state tracker requires gallium softpipe/llvmpipe`。
- 正式出 ARM64 实体不在被别的档用过的目录上做：换主档自己的构建目录，或在该目录用 `build.ps1 -Clean`（`meson setup --wipe`）重配一次。只为编这一次核对文件，在该目录 `meson configure -Dgallium-d3d10umd=false` 就够。
- 改了 WDK 头、换了编译器或换了 WDK 包的版本之后重做这一段；取值要改时按打印出来的实际值重写 `d3d12_layout_assert.h`，三个目标各编一遍才算核完。

## 开发板测试

1. 安装缺省生成的驱动包（常驻配置用 `install-resident.ps1`）。

   结果：安装的第 5 步对 `UserModeDriverName` 按 4 项核对——前 3 项是 `%13%\rk3588gpu_umd.dll`，第 4 项是 `%13%\rk3588gpu_umd12.dll`——`registration:` 行判 `ok`；`UserModeDriverNameWow` 同样按 4 项核对——前 3 项是 `%13%\rk3588gpu_umd_x86.dll`，第 4 项是 `%13%\rk3588gpu_umd12_x86.dll`——同判 `ok`。从旧包（两个注册值各 3 项）升级到这个包时，两个值都按 4 项核对（`Get-UmdRegVerdict`，判据见[常驻安装与升级](../../../install/setup/resident/README.md)）。

2. 运行 `d3d12probe.exe -caps`（ARM64 与 x64 各一次），用法见[探针：能力与计算](../../testing/probe-compute/README.md)。

   结果：`D12P-KMT` 行的 `umd12=` 是 `%13%` 目录下 `rk3588gpu_umd12.dll` 的全路径；`D12P-CREATE` 行的 `loaded=` 含 `rk3588gpu_umd12.dll` 与对应架构的实体；进程的日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 有 `OpenAdapter12` 一行。

3. 运行 D3D11、D3D9 与 Vulkan 的冒烟测试各一项，截取 Linkr 画面。

   结果：与上一个驱动包相同；桌面正常显示。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-06 | 30.0.1106.1358 | `RK_D3D12=1`，`d3d12probe -device`，一个进程里四次建设备。ARM64：`1_0_core`、`1_0_generic` 都是 `hr=0x887a0005`；第一次建设备查完 1002、1003、1059、1082 再调根签名表的两个桩后销毁设备，其余三次走到 1082 就销毁设备、不调这两个桩。x64：`hr=0x887a0020`，四次都查完 `Type=1002` 后即销毁设备（最后一次相隔 14 ms），没有 1003、1059、1082 与根签名的桩。到 `Type=1002` 为止两个架构的调用序列与回答逐行相同。`D12P-CREATE` 的 `loaded=` 逐次比：第一次建设备 ARM64 多六个运行时自己的模块（`dxilconv.dll`、`USERENV.dll`、`D3DSCache.dll`、`windows.storage.dll`、`SHCORE.dll`、`shlwapi.dll`），其余三次只多 `dxilconv.dll`（ARM64 为 `rk3588gpu_umd12.dll,dxilconv.dll`，x64 为 `rk3588gpu_umd12.dll`）；排除项与未上板核对项见[运行时对设备的调用](../device/platform.md)的"x64 与 ARM64 的停止点不同" |
| 2026-11-22 | 30.0.1122.1437 | 开发板，驱动包带四件 D3D12 文件。常驻安装第 5 步 `registration: ok`；软件键 `UserModeDriverName` 4 项（前 3 项 `rk3588gpu_umd.dll`、第 4 项 `rk3588gpu_umd12.dll`），`UserModeDriverNameWow` 4 项（前 3 项 `rk3588gpu_umd_x86.dll`、第 4 项 `rk3588gpu_umd12_x86.dll`），都在 `DriverStore\FileRepository
k3588gpu.inf_arm64_<哈希>\` 下。32 位进程经第 4 项装载 x86 实体，建设备成功；三个架构十六组探针结果相同，见 [D3D12 x64 与 x86 的测试](../../integration/multi-arch/testing.md) |
