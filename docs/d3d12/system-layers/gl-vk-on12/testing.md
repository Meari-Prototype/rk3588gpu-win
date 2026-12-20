# GLOn12 与 Dozen 的测试

本文件写 `compat-pack.ps1` 的 `vk` 与 `gl` 两项的运行方法、结果行、判据与验证记录。要求与设计见 [design.md](design.md)，选路规则见 [platform.md](platform.md)。

## 编译

两个探针由 `build-tests.ps1` 编出，放在驱动包的 `vulkan\` 目录里。

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vkmini,wgltri -Src <mesa 源码目录>
```

结果：末行 `BUILD-TESTS PASS arch=arm64 programs=2 warnings=0 machine=ARM64`。

## 运行

`vk` 一项运行两次：`RK_D3D12` 不设时兼容包不为 Vulkan 列 Dozen，只核 PanVK 是第一个设备；`RK_D3D12=1` 时 Dozen 列出本适配器，另核它排在 PanVK 之后。

```
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item vk
```

```
$env:RK_D3D12='1'; $env:RK_D3D12_LEVEL='11_0'
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item vk
Remove-Item Env:RK_D3D12, Env:RK_D3D12_LEVEL
```

`gl` 一项运行一次 `wgltri`：缺省由 `x8-run1.ps1` 在会话 1 运行它；调用方已经在会话 1（例如判据运行器按 `Session = 'console'` 把这一步转过去）时加 `-GlInProcess`，由脚本在本进程里直接运行它。

```
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item gl
```

```
pwsh -NoProfile -File C:\rock5t\tmp\compat-pack.ps1 -Item vk,gl -GlInProcess
```

- `-Item` 写成 `vk,gl` 时脚本自己拆分。
- 脚本不改环境变量，读数行里的 `rk_d3d12=` 记本次进程里的取值。

## 结果行

```
RESULT vk <pass|fail|skip> devices=<n> mali=<n> first_device="<名称>" first_driver=<驱动> dozen=<n> dozen_same_adapter=<n> order=<panvk-first|first-not-panvk|none> rk_d3d12=<set|unset> package=<版本> vulkan=<版本> [note="Dozen is not listed for this adapter"] [reason="<原因>"]
```

```
RESULT gl <pass|fail|skip> renderer="<GL_RENDERER>" result="pass=<n> fail=<n> exit=<n>" package=<版本> vulkan=<版本> [reason="<原因>"]
```

- 每项先打三行读数：兼容包版本、`vulkan-1.dll` 的文件版本、探针的读数行（`COMPAT vk run …`、`COMPAT vk note …`、`COMPAT gl x8-run1 …` 或 `COMPAT gl in-process …`）。
- 末行 `RESULT summary items=<n> pass=<n> skip=<n> fail=<n> exit=<n>`，有一项 `fail` 时退出码为 1。
- 兼容包不存在时两项都记 `skip`，原因写 `no D3DMappingLayers package`。
- `gl` 一项在会话 1 没有控制台用户登录时记 `skip`，原因写 `session 1 has no logged-on console user`；不加 `-GlInProcess` 且找不到 `x8-run1.ps1` 时，原因写 `session 1 runner not found: <路径>`。

## 判据

- `vk`：第一个设备的 `driverName` 是 `panvk`，`order=panvk-first`；有本适配器的 Dozen 时 `dozen_same_adapter` 不小于 1，且它的次序在 PanVK 之后。没有 Dozen 设备时 `dozen=0` 与读数 `Dozen is not listed for this adapter`，不判失败。
- `gl`：`renderer` 含 `zink`，且 `result` 的 `fail=0`、`exit=0`。渲染器含 `D3D12` 或两者都不含时判失败。
- 脚本自检：

```
pwsh -NoProfile -File tools\board\compat-pack.ps1 -SelfTest -Item vk,gl
```

结果：末行 `SELFTEST PASS`。自检用两段样例文本核对次序判定：一段 PanVK 在前、Dozen 在后，一段次序相反。它不运行探针，不连开发板。

## 开发板切片

上面的判据写成同目录 `board-checks.psd1` 的切片 `vk-gl`，由判据运行器 `tools\ci\board-run.ps1` 运行。切片从包根运行 `compat-pack.ps1`（`tools/board/compat-pack.ps1` 在 `tools/build.ps1` 的生成驱动包脚本名单里，拷成包根的 `compat-pack.ps1`），判它写出的 `RESULT` 行与读数行；探针位置由脚本自己按 `-ProbeDir` 的缺省（脚本所在目录，`vkmini.exe` 与 `wgltri.exe` 在它的 `vulkan\` 子目录下）取，切片不写死路径。

`gl` 一项在切片里加 `-GlInProcess`：驱动包里没有 `x8-run1.ps1`，这一步由运行器按 `Session = 'console'` 转到会话 1，与 `x8-run1.ps1` 转过去的会话相同，脚本就在本进程里运行 `wgltri`。

| 切片 | 运行 | 通过 |
|---|---|---|
| `vk-gl` | 包根 `compat-pack.ps1 -Item vk,gl -GlInProcess` 一次，会话 1；`compat-pack.ps1 -Item vk` 一次（`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`），会话 0 | 第一步末行 `RESULT summary items=2 pass=2 skip=0 fail=0 exit=0`，`RESULT vk pass … driver=panvk … order=panvk-first rk_d3d12=unset …`，`RESULT gl pass renderer="…zink…" result="pass=5 fail=0 exit=0"`；第二步 `RESULT summary items=1 pass=1 …`、`RESULT vk pass … order=panvk-first rk_d3d12=set`，`dozen` 与 `dozen_same_adapter` 都不为 0（不列 Dozen 时该条判 `SKIP` 并写出读数）；两步的内核日志干净；兼容包没装时整片 `SKIP` |

- 读数行原文（`tools/board/compat-pack.ps1` 的 `Format-VkRunLine`）：`COMPAT vk run args=vkmini secs=<秒> rk_d3d12=<set|unset> devices=<n> first="<设备名>" driver=<驱动名> dozen=<n> dozen_same_adapter=<n>`；两项各有一行包与加载器的读数：`COMPAT vk package version=<版本> dir=<目录>`、`COMPAT vk vulkan-1.dll version=<版本> path=<路径>`。
- 次序的判法：Dozen 的设备名是 `Microsoft Direct3D12 (<D3D12 适配器描述>)`，加载器按 LUID 排同一适配器上的各驱动，所以“第一个设备的 `driverName` 是 `panvk`”就是同一条判读（`compat-pack.ps1` 的 `order=panvk-first`）。
- `RK_D3D12` 是这一步进程的环境变量，不改注册表：不设时 D3D12 关闭、兼容包不为 Vulkan 列 Dozen；设为 `1` 时列出本适配器的 Dozen。不列 Dozen 时那一条判 `SKIP`，与“没有 Dozen 设备时记读数、不判失败”的判读一致。
- `wgltri` 的判据行原文（`mesa/tests/wgltri/wgltri.c` 文件头）：`RESULT pass=%d fail=%d exit=%d renderer="%s"`，5 项全对为 `PASS`；GL 三行原文是 `    GL_VENDOR   %s`、`    GL_RENDERER %s`、`    GL_VERSION  %s`。渲染器含 `D3D12` 而不是 `zink` 时判不通过，即兼容包的 GLOn12 盖过了原生 ICD。切片另判 `compat-pack.ps1` 的 `result=` 字段仍是 `pass=5 fail=0 exit=0`，不只看 `pass`。
- `wgltri` 要在包的 `vulkan\` 里运行：它静态导入 `opengl32.lib`，运行时从 exe 所在目录按 app-local 解析 `opengl32.dll` 与 `libgallium_wgl.dll`。它建 256×256 的隐藏窗口，屏幕上没有画面。

### 没补的项

- 兼容包版本与 `vulkan-1.dll` 的文件版本两项只有读数行（`COMPAT vk package …`、`COMPAT vk vulkan-1.dll …`），切片按 `info` 记，不判相等：包版本随 Windows 应用更新变，加载器版本也要与装的那一份对照，不写成固定值。
- `-icd` 直连兼容包里的 `vulkan_dzn.dll` 一项仍没有：包目录是 `C:\Program Files\WindowsApps\Microsoft.D3DMappingLayers_*`，路径随包版本变，切片里不写死。
- 脚本自检 `compat-pack.ps1 -SelfTest` 在电脑上运行（`SELFTEST PASS`），不是板上判据。

## 验证记录

| 日期 | 驱动包 | 运行 | 现象 | 结论 |
|---|---|---|---|---|
| 2026-11-26 | 未取 | `compat-pack.ps1 -Item vk`，电脑 | `RESULT vk skip reason="no D3DMappingLayers package" vulkan=1.4.363.0`，`RESULT summary items=1 pass=0 skip=1 fail=0 exit=0` | 电脑上没有兼容包，按"兼容包不存在时两项都记 skip"记；本次没有取得设备读数，判定函数对非 RK3588 机器的结论未验证 |
| 2026-11-26 | 未取 | `compat-pack.ps1 -SelfTest -Item vk,gl` | `SELFTEST summary checks=112 pass=112 fail=0`，末行 `SELFTEST PASS` | 通过 |
| 2026-12-13 | 未取 | `compat-pack.ps1 -SelfTest -Item vk,gl,cl`，电脑 | `SELFTEST log.gl-run-in-process PASS`，`SELFTEST result.vk-line PASS`，`SELFTEST result.gl-line PASS`，`SELFTEST summary checks=118 pass=118 fail=0`，末行 `SELFTEST PASS` | 通过。本次加了 `-GlInProcess` 的读数行、`-ProbeDir` 按位宽取 `clprobe-<架构>.exe`，以及三种 `RESULT` 行写法的自检，自检数从 112 增到 118 |
| 2026-12-13 | 未取 | `pwsh -NoProfile -File tools\test\test-board-run.ps1 -SpecsOnly docs\d3d12\system-layers\gl-vk-on12\board-checks.psd1` | 末行 `all 1 checks passed (specs-only)` | 通过。切片改成从包根运行 `compat-pack.ps1` 后的读入与写法核对 |
| — | 未取 | 开发板，`-Item vk`，`RK_D3D12` 不设与设为 1 各一次 | — | 未验证。Dozen 是否列出本适配器、它的次序要上板取回 |
| — | 未取 | 开发板，`-Item gl` | — | 未验证。`wgltri` 的渲染器是不是 zink 要上板取回 |
