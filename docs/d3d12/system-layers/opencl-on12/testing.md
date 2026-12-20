# OpenCLOn12 的测试

本文件写 `clprobe` 与 `compat-pack.ps1` 的编译、运行方法、结果行、判据与验证记录。要求与设计见 [design.md](design.md)，加载器的规则见 [platform.md](platform.md)。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only clprobe -Src <mesa 源码目录>
```

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only clprobe -Src <mesa 源码目录>
```

结果：末行 `BUILD-TESTS PASS arch=<架构> programs=1 warnings=0 machine=<X64|ARM64>`。

## `clprobe`

```
mesa\tests\out\arm64\clprobe.exe -icd <兼容包>\arm64\OpenCLOn12.dll -device <本适配器名称子串>
```

```
mesa\tests\out\arm64\clprobe.exe -loader -platform OpenCLOn12
```

- 每项一行 `RESULT`，末行 `RESULT pass=<n> fail=<n> exit=<n>`。
- 判据：两次运行都列出 OpenCLOn12 平台，`vecadd` 项与 CPU 结果相同，末行 `fail=0`。
- 没有匹配的平台时，程序打印全部平台名，`platforms` 一项以 `reason=no_match` 失败；其后各项记 `TEST <名字> SKIP` 并写 `not run:` 原因，不计入 `pass` 与 `fail`，退出码 1。没有匹配的设备时，程序打印 `SKIP step=devices … reason=no_match` 与全部设备名，`devices` 与其后各项记 `TEST <名字> SKIP` 并写 `not run:` 原因，不计入 `pass` 与 `fail`，没有别的失败时退出码 0。D3D12 开关不开时 `OpenCLOn12` 平台照样先打一行 `SKIP platform=OpenCLOn12 reason=d3d12_switch_off …`，列设备名时这个平台写 `not queried (OpenCLOn12 skipped)`，不查它的设备。写法与例子见 [clprobe 的测试](../../../compute/opencl-testing/clprobe/testing.md)。
- 开发板判据：`clprobe -loader -device <不存在的名字>` 一次，`OpenCLOn12` 被跳过并有原因行，有 `SKIP step=devices … reason=no_match` 一行，`devices`、`context`、`build`、`vecadd` 为 `SKIP`，末行 `RESULT pass=2 fail=0 exit=0`、退出码 0；`clprobe -loader -device Mali` 一次，只选中本驱动的设备，末行 `fail=0`。

## `compat-pack.ps1`

```
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item cl
```

脚本按 `Get-AppxPackage Microsoft.D3DMappingLayers` 取 `InstallLocation`，先以 `-icd <InstallLocation>\arm64\OpenCLOn12.dll -device <本适配器名称子串>` 运行一次，再以 `-loader -platform OpenCLOn12` 运行一次。

结果行：

```
RESULT cl <pass|fail|skip> icd="pass=<n> fail=<n> exit=<n>" loader="pass=<n> fail=<n> exit=<n>" device=<名称> luid=<读数> luid_check=<pass|fail|skip> expect=<LUID> package=<版本> [luid_reason="<原因>"] [reason="<原因>"]
```

- 每次运行另打一行 `COMPAT cl <icd|loader> args=… secs=… platforms=… devices=…`，一行 `COMPAT cl package version=… dir=…`。
- 判据：`icd` 与 `loader` 两段的 `fail=0`；`luid_check` 为 `pass`，或为 `skip` 并写出原因；末行 `RESULT summary items=<n> pass=<n> skip=<n> fail=<n> exit=<n>` 中 `fail=0`。
- 没有兼容包时记 `RESULT cl skip reason="no D3DMappingLayers package"`，退出码 0。
- 脚本自检：

```
pwsh -NoProfile -File tools\board\compat-pack.ps1 -SelfTest -Item cl
```

结果：末行 `SELFTEST PASS`。自检只用样例文本核对解析与判定函数，不运行探针，不连开发板。

## 开发板切片

上面 `clprobe` 的两条与 `compat-pack.ps1` 的 `cl` 一项写成同目录 `board-checks.psd1` 的切片 `cl-on12`，由判据运行器 `tools\ci\board-run.ps1` 运行。切片从包根运行 `compat-pack.ps1`（`tools/board/compat-pack.ps1` 在 `tools/build.ps1` 的生成驱动包脚本名单里，拷成包根的 `compat-pack.ps1`），判它写出的 `RESULT` 行与读数行。

| 切片 | 运行 | 通过 |
|---|---|---|
| `cl-on12` | 包根 `compat-pack.ps1 -Item cl -ProbeDir {包}\opencl`，会话 0，进程设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0` | `RESULT cl pass icd="pass=6 fail=0 exit=0" loader="pass=6 fail=0 exit=0"` 且 `device` 含 `RK3588`；读数行 `COMPAT cl loader args=-loader -platform OpenCLOn12 …` 的 `platforms` 列表里有 `OpenCLOn12`；末行 `RESULT summary items=1 pass=1 skip=0 fail=0 exit=0`；内核日志干净；兼容包没装时整片 `SKIP` |

- 读数行原文：`tools/board/compat-pack.ps1` 的 `Format-ClPackageLine` 与 `Format-ClRunLine` 打出 `COMPAT cl package version=%s dir=%s`、`COMPAT cl %s args=%s secs=%s platforms=%s devices=%s`（`%s` 依次是 `icd` 或 `loader`、参数、耗时、平台名逗号表、`<平台号>:<设备名>` 分号表）。
- 探针取包的 `opencl\`：`tools\build.ps1` 生成驱动包时把三个位宽的 `clprobe` 放在那里（`clprobe-arm64.exe`、`-x64`、`-x86`），`compat-pack.ps1` 的 `-ProbeDir` 指到该目录后按 `-Arch` 找 `clprobe-<架构>.exe`，找不到再找不带位宽的 `clprobe.exe`。
- 六项是 `clprobe.c` 的 `g_baseTests`：`load`、`platforms`、`devices`、`context`、`build`、`vecadd`，全过时 `pass=6`；`-icd` 直连与 `-loader` 两次都要 `pass=6 fail=0 exit=0`。
- 设备名子串取 `RK3588`，与 `compat-pack.ps1` 的 `-DeviceName` 缺省相同：本项目的原生 rusticl 平台那台设备叫 `Mali-G610 MC4 (Panfrost)`，不含这个子串，所以选中的设备名含 `RK3588` 就说明它是 OpenCLOn12 为这个适配器列出的那台。
- `RK_D3D12` 是这一步进程的环境变量，不改注册表：不设时 OpenCLOn12 打一行 `SKIP platform=OpenCLOn12 reason=d3d12_switch_off` 并跳过它的设备，`cl` 一项判 `fail` 并把原因写进 `reason` 字段；OpenCLOn12 要建 D3D12 设备才能回答，所以这一步必须设它。
- 探针随驱动包的 `opencl` 部分走，切片写了 `Parts = @('opencl')`：板上是别的档、缺 `opencl` 部分时整片判 `INVALID` 不运行。

### 没补的项

- `compat-pack.ps1` 的 `cl` 一项里 `-icd <InstallLocation>\arm64\OpenCLOn12.dll` 直连一次现在由脚本自己做（它的 `icd=` 字段就是这一次），包目录随包版本变，切片里不写死。
- 包版本读数、`luid_check` 两项只有读数行与字段，切片不判相等：`clprobe` 只对报 `cl_khr_device_uuid` 的设备打 `luid` 一行，OpenCLOn12 的设备不报这个扩展，所以 `luid_check` 板上是 `skip` 并带原因，切片不把它当失败。
- 脚本自检 `compat-pack.ps1 -SelfTest -Item cl` 在电脑上运行（`SELFTEST PASS`），不是板上判据。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 未取 | `RESULT cl skip reason="no D3DMappingLayers package"`，`RESULT summary items=1 pass=0 skip=1 fail=0 exit=0`。未装兼容包的机器上按约定记 `skip` |
| 2026-11-26 | 未取 | 打印全部平台名，该项 `reason=no_match`，退出码非 0。不匹配时的行为符合判据 |
| 2026-11-27 | 30.0.1127.1549 | `SKIP platform=OpenCLOn12 reason=d3d12_switch_off`；`FAIL step=devices … reason=no_match`；列名时仍查了 `OpenCLOn12` 的设备（`device names platform[1]: "RK3588 Mali-G610 GPU" "Microsoft Basic Render Driver"`）；`devices`、`context`、`build`、`vecadd` 四项 FAIL，`RESULT pass=2 fail=4 exit=1`。不通过：没有匹配之后其后各项记成 FAIL，列名时没有跳过 `OpenCLOn12` |
| 2026-11-27 | 30.0.1127.1549 | 选中 `Mali-G610 MC4 (Panfrost)`，`RESULT pass=6 fail=0 exit=0`。通过 |
| 2026-11-27 | 未取 | 前者 `TEST devices FAIL` 后三项 `SKIP`，`RESULT pass=2 fail=1 exit=1`，退出码 1；后者 `RESULT pass=6 fail=0 exit=0`。电脑上通过，与 x64 相同 |
| 2026-11-27 | 未取 | `TEST devices FAIL` 后三项 `SKIP`，`RESULT pass=2 fail=1 exit=1`；`TEST platforms FAIL` 后四项 `SKIP`，`RESULT pass=1 fail=1 exit=1`；`-device NVIDIA`、`-device intel` 与不带筛选项各一次 `RESULT pass=6 fail=0 exit=0`。电脑上通过；`OpenCLOn12` 一支要上板核 |
| 2026-11-28 | 未取 | 第 1 条 `SKIP step=devices … reason=no_match`、两行设备名清单、`TEST devices SKIP` 与其后三项 `SKIP`，`RESULT pass=2 fail=0 exit=0`，退出码 0；第 2 条 `TEST platforms FAIL` 后四项 `SKIP`，`RESULT pass=1 fail=1 exit=1`，退出码 1；第 3 条选中 `platform[1] device[0]`，`RESULT pass=6 fail=0 exit=0`；不带筛选项一次与改前逐行比较，只差入口地址与耗时。电脑上通过；`OpenCLOn12` 跳过时的设备名清单要上板核 |
| 2026-11-26 | 未取 | `SELFTEST PASS`。通过 |
| 2026-12-13 | 未取 | `compat-pack.ps1 -SelfTest -Item cl` 末行 `SELFTEST PASS`；`pwsh -NoProfile -File tools\test\test-board-run.ps1 -SpecsOnly docs\d3d12\system-layers\opencl-on12\board-checks.psd1` 末行 `all 1 checks passed (specs-only)`。通过，切片改成从包根运行 `compat-pack.ps1` 后的读入与写法核对 |
| — | 未取 | 未验证：OpenCLOn12 是否列出本适配器、向量加是否一致要上板取回 |
