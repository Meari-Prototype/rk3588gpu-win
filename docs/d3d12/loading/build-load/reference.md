# 构建与装载的参考

本文件写构建命令、打包参数、INF 里的 D3D12 各行与产物目录。设计理由见 [design.md](design.md)。

## mesa 构建

| 用途 | 命令 | 产物 |
|---|---|---|
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `mesa\out\<时间>-d3d12\arm64\rk3588gpu_umd12.dll` |
| x64 实体与电脑上的单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `mesa\out\<时间>-d3d12\x64\rk3588gpu_umd12.dll` |
| x86 实体 | `pwsh -File mesa\build.ps1 -Arch x86 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `mesa\out\<时间>-d3d12\x86\rk3588gpu_umd12.dll` |
| x86 实体与电脑上的单测 | `pwsh -File mesa\build.ps1 -Arch x86 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | `mesa\out\<时间>-d3d12\x86\rk3588gpu_umd12.dll` |

- `-BuildDir` 不给时缺省 `mesa\build\d3d12-<arch>`。
- `-D3d12` 档用的头：WDK `10.0.28000.2526` 与 Windows SDK `10.0.28000.2526`，按"SDK 28000 的 `um`、`shared`，再 WDK 28000 的 `um`、`shared`"的顺序前插进 `INCLUDE`（`-D3d10umd` 档仍只前插 WDK `10.0.26100.6584`）。日志第一行附近写 `== WDK 头（-D3d12）：…` 与 `== INCLUDE 前插 WDK 头：<实际目录…>`。
- 前插的目录表存进构建目录的 `rk-wdk-include.txt`；与目录里存的不同时构建脚本自动运行一次 `meson setup --reconfigure`（`INCLUDE` 不在 meson 的构建选项里，不重新配置就不会重新生成 `build.ninja`）。换头之后不必手工清空构建目录。
- `-Test` 与 `-Arch x64`、`-Arch x86` 可以同给：x86 的交叉配置 `needs_exe_wrapper = false`，32 位程序在 x64 电脑上直接运行，`d3d12` 套件在 x86 档登记同一套用例；ARM64 交叉档不能运行单测。
- 每个产物目录另有 `source.txt`，格式与 `mesa\x4-panfrost.ps1` 写的相同，共五行：`src <源码目录>`、`head <提交>`、`dirty <已改的受跟踪文件数> tracked file(s) modified`、`arch <架构>`、`builddir <构建目录>`。打包脚本按 `head` 与 `dirty` 两行核对三份实体是否同一提交。
- 同一构建目录在带与不带 `-D3d12` 之间切换时，构建脚本按目录里存的选项值自动 `meson setup --reconfigure`（写法见 [design.md](design.md) 的"`-D3d12` 档"一节）；不带 `-D3d12` 时把翻成 `true` 的目录翻回 `false`，构建结果与从没给过 `-D3d12` 的目录相同。
- 不给 `-D3d12` 时，构建参数与产物与没有本模块时相同。
- `-D3d12` 不能与 `-Gl`、`-D3d10umd` 同时给。

| meson 选项 | 取值 | 缺省 | 作用 |
|---|---|---|---|
| `panfrost-d3d12` | `true`、`false` | `false` | 编 `src/panfrost/d3d12/` 与 DLL `rk3588gpu_umd12.dll` |

## 导出

| 导出 | 原型 | 依据 |
|---|---|---|
| `OpenAdapter12` | `HRESULT APIENTRY OpenAdapter12(D3D12DDIARG_OPENADAPTER *pOpenData)` | [SDK: um/d3d12umddi.h:2686-2694] |

- `dumpbin /exports rk3588gpu_umd12.dll` 只列出这一项。

## 打包

```
pwsh -NoProfile -File tools\build.ps1 <现有参数> [-D3d12Dll <ARM64 产物>] [-D3d12X64Dll <x64 产物>] [-D3d12X86Dll <x86 产物>]
```

| 参数 | 取值 | 缺省 |
|---|---|---|
| `-WithD3d12` | 开关（已不再需要） | 驱动包总是带 D3D12 文件。给出时只写一行 `-WithD3d12 is no longer needed: the package always carries the D3D12 driver`，不改包内容 |
| `-D3d12Dll` | mesa ARM64 产物 `rk3588gpu_umd12.dll` 的路径 | `mesa\out` 下名字以 `-d3d12` 结尾的目录中最新的那个的 `arm64\rk3588gpu_umd12.dll` |
| `-D3d12X64Dll` | mesa x64 产物的路径 | 同上，取 `x64\rk3588gpu_umd12.dll` |
| `-D3d12X86Dll` | mesa x86 产物的路径 | 同上，取 `x86\rk3588gpu_umd12.dll` |

- 找不到产物时生成失败，写出查找的路径与来源参数。
- 三份产物的 `source.txt` 提交与 ARM64 那份不同时只写警告，口径与 D3D 用户态驱动相同。
- 驱动包 `wddm\` 总是增加四件文件：`rk3588gpu_umd12.dll`、`rk3588gpu_umd12_arm64.dll`、`rk3588gpu_umd12_x64.dll`、`rk3588gpu_umd12_x86.dll`。x86 实体不经垫片，由 32 位进程按 `UserModeDriverNameWow` 的第 4 项直接装载。
- 同时把测试程序 `d3d12probe.exe` 放进驱动包：ARM64 版在包根，x64 与 x86 版在 `probe-x64\` 与 `probe-x86\`。`mesa\tests\out\<arch>\` 里没有它时只记一行 `missing`，不停止生成。

## INF 里的 D3D12 各行

仓库的 `driver\rk3588gpu.inf` 直接写入下面四处；打包时不再改写 INF，盖章只改 `DriverVer`。

1. `[SourceDisksFiles]` 一节末尾有四行：

   ```
   rk3588gpu_umd12.dll = 1
   rk3588gpu_umd12_arm64.dll = 1
   rk3588gpu_umd12_x64.dll = 1
   rk3588gpu_umd12_x86.dll = 1
   ```

2. `[Gpu_CopyFiles]` 一节末尾有四行：

   ```
   rk3588gpu_umd12.dll
   rk3588gpu_umd12_arm64.dll
   rk3588gpu_umd12_x64.dll
   rk3588gpu_umd12_x86.dll
   ```

3. `UserModeDriverName` 是 4 项：

   ```
   HKR,,UserModeDriverName,0x00010000,"%13%\rk3588gpu_umd.dll","%13%\rk3588gpu_umd.dll","%13%\rk3588gpu_umd.dll","%13%\rk3588gpu_umd12.dll"
   ```

4. `UserModeDriverNameWow` 是 4 项：

   ```
   HKR,,UserModeDriverNameWow,0x00010000,"%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd12_x86.dll"
   ```

- `[SourceDisksFiles]` 的四行紧跟该节末尾的 `RusticlOpenCL_x86.dll = 1`（`[Manufacturer]` 之前）；`[Gpu_CopyFiles]` 的四行紧跟该节末尾的 `RusticlOpenCL_x86.dll`（`[Gpu_Software_AddReg]` 之前）。两个注册行是原来的 3 项行在原地加第 4 项。
- 生成驱动包时按包内容核对：四件在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各恰一次，两个注册行各 4 项，仍为 ASCII；缺一处即停。INF 头部有一行英文注释说明这四件与第 4 项的用途。

## 装载失败时的诊断行

垫片装载实体失败时写一行到 `OutputDebugStringA`，格式由 `umdfwd/shimcore.h` 的 `rk_fail` 决定。进程的环境变量 `RKSHIM_TRACE` 为 `1` 时，同一行另以 `RKSHIM TRACE pid=<进程号>` 开头写进 `C:\rock5t\tmp\vkshim-trace.log` 与本进程的标准错误；未设时不写这两处（`umdfwd/shimcore.h` 的 `rk_trace`）：

```
RKSHIM rk3588gpu_umd12 view <arm64|arm64ec>: LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH) failed for <实体全路径>, GetLastError <码>
```

| 现象 | 原因 | 处理 |
|---|---|---|
| 诊断行带 `GetLastError 126` | 实体不在垫片的同一目录 | 四件文件放进同一个 `%13%` 目录 |
| `GetProcAddress(OpenAdapter12) first of 1 missing exports` | 实体不是 D3D12 产物 | 用 `-D3d12` 档的产物重新打包 |
