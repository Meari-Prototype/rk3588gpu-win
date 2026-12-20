# x64 与 x86 的参考

本文件写 D3D12 的 x64 与 x86 实体在驱动包里的文件名、打包参数与 INF 里的 D3D12 各行。

- 模块文档：`D12-INTG-ARCH`。
- 设计见本目录的 `design.md`，外部规则见 `platform.md`，检查见 `testing.md`。

## 打包参数

```
pwsh -NoProfile -File tools\build.ps1 <现有参数> [-D3d12Dll <ARM64 产物>] [-D3d12X64Dll <x64 产物>] [-D3d12X86Dll <x86 产物>]
```

| 参数 | 取值 | 缺省 |
|---|---|---|
| `-WithD3d12` | 开关（已不再需要） | 驱动包总是带 D3D12 文件；给出时只写一行说明，不改包内容 |
| `-D3d12Dll` | mesa ARM64 产物 `rk3588gpu_umd12.dll` 的路径 | `mesa\out` 下最新 `*-d3d12` 目录的 `arm64\rk3588gpu_umd12.dll` |
| `-D3d12X64Dll` | mesa x64 产物的路径 | 同上，取 `x64\rk3588gpu_umd12.dll` |
| `-D3d12X86Dll` | mesa x86 产物的路径 | 同上，取 `x86\rk3588gpu_umd12.dll` |

- 每个参数都可给文件、含该文件的目录，或 `mesa\out\<时间>-d3d12` 目录。
- 找不到产物时生成失败，失败行写出查找的路径。
- 三份实体各有一份 `source.txt`（`mesa\build.ps1` 写在产物旁）。任一份的提交与 ARM64 那份不同时只写一行 `WARNING`，不停止生成，口径与 D3D 用户态驱动相同。

## 包内文件

| 文件 | 映像 | 来源 | 谁装载它 |
|---|---|---|---|
| `rk3588gpu_umd12.dll` | ARM64X 垫片 | `umdfwd\d3d12shim.c`，打包时现编 | 原生 ARM64 进程与 x64 模拟进程，按 `UserModeDriverName` 的第 4 项 |
| `rk3588gpu_umd12_arm64.dll` | ARM64 | ARM64 产物，打包时改名 | 垫片的原生视图 |
| `rk3588gpu_umd12_x64.dll` | x64 | x64 产物，打包时改名 | 垫片的 ARM64EC 视图 |
| `rk3588gpu_umd12_x86.dll` | x86 | x86 产物，打包时改名 | 32 位进程，按 `UserModeDriverNameWow` 的第 4 项直接装载，不经垫片 |

- 四件文件都放进包的 `wddm\`，安装到 `%13%`（驱动库的 FileRepository 目录）。
- 三份实体都只导出 `OpenAdapter12`；x86 实体的导出与 ARM64 实体逐条相同。x86 实体的机器类型是 `14C`。

## INF 里的 D3D12 各行

仓库的 `driver\rk3588gpu.inf` 直接写入下列各行与项；打包时不再改写，盖章只改 `DriverVer`。与 x86 实体有关的三处：

1. `[SourceDisksFiles]` 一节末尾的一行：

   ```
   rk3588gpu_umd12_x86.dll = 1
   ```

2. `[Gpu_CopyFiles]` 一节末尾的一行：

   ```
   rk3588gpu_umd12_x86.dll
   ```

3. `UserModeDriverNameWow` 是 4 项。前 3 项保持 D3D 用户态驱动的 x86 实体，第 4 项是本包的 x86 实体：

   ```
   HKR,,UserModeDriverNameWow,0x00010000,"%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd_x86.dll","%13%\rk3588gpu_umd12_x86.dll"
   ```

- 另一处（`UserModeDriverName` 的第 4 项）见[构建与装载的参考](../../loading/build-load/reference.md#INF%20里的%20D3D12%20各行)。
- 生成驱动包时按包内容核对四件在 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各恰一次、两个注册行各 4 项、仍为 ASCII；缺一处即停。
- 仓库里的 `driver\rk3588gpu.inf` 就是这些行的出处，驱动包内的盖章 INF 与它相同（除 `DriverVer` 外）。

## 32 位进程装载 x86 实体

- 32 位进程读 `UserModeDriverNameWow`，取其中的第 4 项装载 `rk3588gpu_umd12_x86.dll`。三个架构的进程各读哪个注册值见[构建与装载的外部规则](../../loading/build-load/platform.md#各架构的进程读哪个注册值)。
- x86 实体不放进垫片：ARM64X 映像没有 x86 视图，32 位进程只能装载 x86 映像。x86 实体对运行时来说与 64 位实体相同，入口只有一个 `OpenAdapter12`。
