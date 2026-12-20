# x64 与 x86 的测试

本文件写 x64 与 x86 两个架构在电脑上的检查，以及验证记录。开发板上的判据见[构建与装载的测试](../../loading/build-load/testing.md)（`D12-LOAD-BUILD`），单测框架本身见[单测框架](../../testing/unit-harness/README.md)（`D12-TEST-UNIT`）。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| x86 实体 | `pwsh -File mesa\build.ps1 -Arch x86 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /headers` 的机器类型是 `14C`；`dumpbin /exports` 只列出 `OpenAdapter12`（按 stdcall 修饰成 `_OpenAdapter12@4`） |
| x86 单测 | `pwsh -File mesa\build.ps1 -Arch x86 -Test -D3d12 -Suites d3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `d3d12` 套件 112 项、111 过；唯一失败项是起点自带的 `D12-TEX-FMT (support)`（视频格式支持位表的断言，见 `tests/d3d12_format_support_test.c` 的 `case_video_bits`）。末行 `meson test 退出码 1（明细：<构建目录>\meson-logs\testlog.txt）`，汇总 `Ok: 111`、`Fail: 1`。x86 档共登记 152 项，其余 40 项（`util`、`panfrost`、`format`、`compiler+nir`、`compiler+spirv`）没有按 32 位核过，命令因此加 `-Suites d3d12` |
| x64 实体与 `d3d12` 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Suites d3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `d3d12` 套件 112 项、111 过，失败项与 x86 档同一项；末行 `meson test 退出码 1（明细：<构建目录>\meson-logs\testlog.txt）`，汇总 `Ok: 111`、`Fail: 1`；`dumpbin /exports` 只列出 `OpenAdapter12` |
| x64 全档单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 全部单测 327 项，除三项基线确定性失败外全过；条数不比基线少 |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；改动的单元 0 警告（构建日志里仍有 panvk 一侧既有的 12 行警告）；`dumpbin /exports` 只列出 `OpenAdapter12` |
| 三个架构的结构大小与字段位移 | 见[构建与装载的测试](../../loading/build-load/testing.md)的“各架构的结构大小与字段位移的核对命令” | x64 与 x86 各打印的行数与 `d3d12_layout_assert.h` 对应那一支的断言条数相同，ARM64 只编不运行 |

- 两档的构建目录不同：x64 与 x86 各自一份，`-BuildDir` 指过去，`-Src` 指同一个源码树。x86 档的交叉配置 `needs_exe_wrapper = false`，32 位程序在 x64 电脑上直接运行，单测不用上板。
- x86 档的驱动编译与单测可以同一条命令做（`-Test` 与 `-Arch x86` 同给）。驱动产物在 `mesa\out\<时间>-d3d12\x86\`，`source.txt` 的格式与另两个架构相同。
- 单测在 x86 档第一次按 32 位编：结构大小、表大小、指针对齐与 `SIZE_MAX` 的期望按 `sizeof` 或按指针宽度取两支，开发板实测的取值保持原值并在用例旁写明哪一支是实测、哪一支是按头文件推算。
- 空指针的日志文本由 `%p` 写，64 位是 16 位十六进制、32 位是 8 位；用例按架构生成期望片段，不写死位数。
- Windows 的安装程序检测把文件名含 `patch` 的无清单 32 位程序当作安装程序，运行它要求提升权限（`CreateProcess` 报 `740`）。单测的可执行文件名因此避开 `patch`、`setup`、`install`、`update` 这几个词；64 位程序不受这条检测影响。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | — | 电脑上核对，未生成驱动包。x86 档 `-Test -Suites d3d12`：112 项、111 过，失败项 `D12-TEX-FMT (support)`；x64 档 `-Test -Suites d3d12`：112 项、111 过，失败项与 x86 同一项。x64 全档 `-Test`：327 项、323 过、三项基线确定性失败、一项跳过。x86 实体 23076864 字节、机器类型 `14C`、只导出 `OpenAdapter12`；x64 与 ARM64 实体 26724864 与 22461952 字节、只导出 `OpenAdapter12` |
| 2026-11-22 | 30.0.1122.1437 | 开发板，三个架构的 `d3d12probe` 取自包内（根目录、`probe-x64\`、`probe-x86\`）。装包前 x86 版 `-caps`：`umd12=status_0xc000000d`，建设备 `hr=0x887a0004`。装包后：`UserModeDriverNameWow` 4 项，第 4 项是 `rk3588gpu_umd12_x86.dll`；x86 版 `-caps` 的进程架构 `arch=x86`、`umd12=` 为 x86 实体的全路径、`loaded=` 含 `rk3588gpu_umd12_x86.dll`，日志有 `OpenAdapter12: ACCEPT process d3d12probe.exe`，`RESULT pass=4 fail=0`。`-device`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-sm6` 与 11_0 的 `-tex`、`-gfx`、`-draw`、`-gsh`、`-qry`、`-gts`、`-ebar`、`-cache` 十六组，x86 与 x64 的末行都与 ARM64 逐组相同（1/16/16/14/10/16/16/10/20/12/38/24/8/8/14/22 项全过）。视频两组（另设 `RK_D3D12_VIDEO_CAPS=1`）：`-vres` 三个架构都是 10 项全过；`-vcaps` ARM64 与 x86 10 项全过，x64 `pass=8 fail=1`，失败项是视频能力"架构"一项 x64 实体答 `IOCoherent` 1，另行处理。`-present`（11_0，会话 1）三个架构都是 8 项全过。x86 版 `fl11probe` 缺省组、`vkmini` 与装包前相同，`d3d9probe` 缺省组在会话 1 建设备 5 项全过、装载 `rk3588gpu_umd_x86.dll`。内核日志 `E` 0、页错误 0、超时恢复 0 |
