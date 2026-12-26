# 能力与格式表的测试

本文件写开发板判据与验证记录。主机单测的十一组输入与对照物见 [README](README.md#测试)。

## 主机单测

命令（x64 主机档，在 mesa 树的 x64 构建目录运行；测试名 `d3d10umd_d3d9_caps`，源文件 `D3D9Caps_test.cpp`）：

```
meson test -C <x64 构建目录> --suite d3d10umd-d3d9
```

## 开发板判据

切片 `D9-LOAD-CAPS:caps`（同目录 `board-checks.psd1`），不需要人在场，不出画面。每个探针架构运行一次：

1. 在控制台会话里设进程环境变量 `D3D10UMD_D3D9_TRACE=1`，运行 `d3d9probe -clear`，等它退出。
2. 按探针的进程号取 `C:\rock5t\tmp\d3d10umd-<pid>.log`，摘出 `GetCaps` 行与格式表自查行。

通过：

| 项 | 判法 |
|---|---|
| 运行时没有停用 HAL | `d3d9probe` 末行 `RESULT pass=<n> fail=0 exit=0 mode=default`，`n` 不小于 1；进程退出码 0 |
| 缺省格式表 | `GetCaps FORMATDATA bytes=940 count=47 ms=0x<8 位>`，行尾不带 ` (round-1)`：裁后 43 行加 4 行视频格式，每行 20 字节 |
| 定长应答 | 没有 `GetCaps: unsupported type=45/46/50/51` 行，也没有这四类的 `rejected` 行 |
| 格式表自查 | 没有 `OpenAdapter: format table breaks a D3D9 runtime rule` 行 |
| 内核日志 | 运行期间没有 E 级行与故障事件 |

只记录不判：运行时是否查询类型 45、46、50、51，以及传入的 `DataSize`（`GetCaps type=<n> (<名字>) answered size=<n>` 行）；其余回 `E_NOTIMPL` 的类型。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-05 | 30.0.1205.343 | 通过（切片 `D9-LOAD-CAPS:caps`，arm64、x64、x86 各一次）：`d3d9probe -clear` 均为 `RESULT pass=7 fail=0 exit=0 mode=default adapters=1`，退出码 0；`GetCaps FORMATDATA bytes=940 count=47 ms=0x00000089`；没有类型 45、46、50、51 的 `unsupported` 或 `rejected` 行，没有格式表自查行；内核日志没有 E 行。这一次运行时没有查询这四类（没有 `GetCaps type=45/46/50/51` 行），也没有其他 `unsupported` 行 |

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`L2` 项在电脑上直接运行表中命令并核对末行，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D9-LOAD-CAPS:caps` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Caps.h`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9CapsR1.h`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d10umd-d3d9` | `^meson test 退出码 0` |
| `caps` | 切片 | `D9-LOAD-CAPS:caps` | — |

- `code` 取 [README.md](README.md)"代码位置"表里的判定头、退回表头与 `D3D9Adapter.cpp`（不含单测；读表的桥 `PanFormatBridge.c` 与 D3D10/11 一侧共用，也不写进来）。`ArchCaps.h` 与 D3D10/11 一侧共用，不写进来；`D3D9Adapter.cpp` 里还有打开适配器的其余代码，别的模块改动这个文件时本模块的读数同样变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档的 x64 构建目录）里运行 `d3d10umd-d3d9` 套件，即上面"主机单测"一节的套件，`d3d10umd_d3d9_caps` 是其中一项（登记在 `src/panfrost/lib/kmod/meson.build`，这个目录里有）；套件里别的 D3D9 单测失败时这一项同样不通过。
- `caps` 是判据文件里唯一的切片：每个探针架构的 `d3d9probe -clear` 运行一次，离屏，不需要人在场。
