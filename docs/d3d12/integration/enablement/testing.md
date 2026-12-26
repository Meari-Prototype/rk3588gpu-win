# 缺省开放与等级上限的测试

上级：[缺省开放与等级上限](README.md)。

## 单测覆盖

| 单测 | 覆盖 | 期望值来源 |
|---|---|---|
| `d3d12_policy_test` | 总开关 2 × `RK_D3D12` 六种取值（`NULL`、`"0"`、`"1"`、`"00"`、`" 0"`、`"true"`）× 两处关闭文件 × 拒绝名单 2，共 96 组；结论计数 `ACCEPT 5`、`REFUSE_DENYLIST 5`、`REFUSE_D3D12_OFF 38`、`REFUSE_SWITCH 48`。另核关闭开关先后、驱动内名单表、日志行与旧打开文件说明 | [reference.md](reference.md) 的"开关"与"日志行"两表 |
| `d3d12_caps_test` | `RK_D3D12_LEVEL` 七种取值 × 两处 `rk_d3d12_fl11_off.txt` 共 28 组，逐组核等级、来源串与"不认识"标志；1007 随等级（`11_0` 时为 10）；1074 取等级与运行时等级的较低者 | [reference.md](reference.md) 的"开关"表与 [design.md](design.md) 的"等级上限" |
| `d3d12_adapter_test` | 打开适配器的关键行：缺省 `caps level=11_0 source=default` | 开发板实测（G610 的硬件事实） |

- 单测的输入钩子不读这台电脑的环境变量与 `C:\rock5t`，放行门与读开关的两面都按"已读出的输入"判定。

## 自测命令

在 `rk3588gpu-win` 仓库根目录下运行（PowerShell；`<构建目录>` 为 D3D12 档 x64 构建目录）：

```powershell
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src mesa\src\mesa-26.0.8 -BuildDir <构建目录> -DriverDir driver -Target "d3d12_policy_test d3d12_caps_test d3d12_adapter_test"
& <构建目录>\src\panfrost\d3d12\tests\d3d12_policy_test.exe
& <构建目录>\src\panfrost\d3d12\tests\d3d12_caps_test.exe
& <构建目录>\src\panfrost\d3d12\tests\d3d12_adapter_test.exe
```

- 三个程序的末行应为 `<exe 名>: PASS (0 checks failed)`，退出码 0。
- 单文件编译可在 x64 与 ARM64 两个构建目录各核对一次，0 新增警告。

## 上板判据

1. 用缺省生成的包（总是带四件 D3D12 文件与两个注册值的第 4 项）开机，不设任何 `RK_D3D12`。运行一个建 D3D12 设备的探针，应建出 `11_0` 设备；日志关键行为 `caps level=11_0 source=default`，放行为 `d3d12 on: default`。
2. 建 `C:\rock5t\rk_d3d12_off.txt`，重启探针：`OpenAdapter12` 应回 `E_FAIL`，日志为 `d3d12 off: file C:\rock5t\rk_d3d12_off.txt`。删掉文件后重启，应恢复。
3. 建 `C:\rock5t\rk_d3d12_fl11_off.txt`，重启探针：1007 与 1074 应报 `1_0_CORE`，关键行 `source=file C:\rock5t\rk_d3d12_fl11_off.txt`。删掉文件后重启，应回到 `11_0`。
4. 设 `RK_D3D12_LEVEL=11_1`：等级仍是 `11_0`，日志写 `ignored (accepted: core, generic, 11_0; the level stays 11_0)`。
5. 缺省打开之后，开机 5 分钟运行 `tasklist /m rk3588gpu_umd12_arm64.dll` 与 `tasklist /m rk3588gpu_umd12_x64.dll`，核对装载的进程；桌面应正常，内核日志无新的 `E` 行或页错误。有系统进程建设备失败或桌面异常时停止并回报，先排查那个进程。

这五条写成同目录 [board-checks.psd1](board-checks.psd1) 的两个切片，各项的正则与理由写在文件的注释里：

| 切片 | 覆盖 | 做法 |
|---|---|---|
| `default-on` | 第 1、5 条 | 删掉两个关闭文件与旧日志，核对没有机器级的 `RK_D3D12`、`RK_D3D12_LEVEL` 与 DLL 同目录的关闭文件，整板重启；开机满 300 秒后对四个 DLL 名各运行一次 `tasklist /m`（只记录），读开机以来写过的驱动日志：没有 `d3d12 off:`，`caps level=` 一律是 `11_0 source=default`。随后不设开关，各架构的 `d3d12probe -caps` 在本驱动的每个适配器上 `11_0` 可以创建、`12_0` 无法创建，驱动日志写 `d3d12 on: default`；ARM64 另运行一次 `-draw`。Linkr 截一张桌面留作记录 |
| `fallback` | 第 2、3、4 条 | 不重装、不重启：依次建 `rk_d3d12_fl11_off.txt`（等级 `1_0_CORE`，`11_0` 无法创建）、换成 `rk_d3d12_off.txt`（放行门拒绝，没有设备）、删掉文件并设 `RK_D3D12=0`（同样拒绝）、设 `RK_D3D12_LEVEL=11_1`（一行原因，等级仍是 `11_0`），最后不设开关再运行一次，回到 `11_0` |

- 驱动日志按进程号命名、以追加方式打开：进程号被重用时旧文件里留着上一个进程的行。两个切片开头都先删掉不在使用中的旧日志。
- 第 5 条"桌面正常"由 `desk` 一步的 Linkr 截图记录；装载 D3D12 的进程由系统决定，`tasklist` 的结果只记录，不设期望。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D12-INTG-ENBL[:<切片名>]`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

放行判定与等级上限各在一个文件里：`d3d12_policy.*` 定"缺省打开、三处关闭"，`d3d12_caps_rules.h` 的 `d3d12_caps_level_cap` 定"缺省 `11_0`、只向下压"。能力回答的其余部分（`d3d12_caps.c`）归[能力回答](../../loading/caps/testing.md)，不写进本表。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/d3d12/d3d12_policy.cpp`、`mesa:src/panfrost/d3d12/d3d12_policy.h`、`mesa:src/panfrost/d3d12/d3d12_caps_rules.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites d3d12-load` | `^meson test 退出码 0（明细：[^）]*）$` |
| `default-on` | 切片 | `D12-INTG-ENBL:default-on` | — |
| `fallback` | 切片 | `D12-INTG-ENBL:fallback` | — |
