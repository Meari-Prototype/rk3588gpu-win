---
id: INS-PKG-BUILD
title: 构建与打包
paths:
  - tools/build.ps1
  - tools/env-dedup.ps1
  - mesa/build.ps1
  - mesa/package.ps1
  - mesa/x4-panfrost.ps1
  - umdfwd/build-umdfwd.ps1
  - mesa/package-opencl.ps1
  - idd/build.ps1
  - tools/build-kmtprobe.ps1
  - tools/build-kmtsmoke.ps1
  - mesa/tests/build-tests.ps1
  - mesa/tests/d3d11probe/build-x86.ps1
  - tools/pkg/abi-headers.txt
---
# 构建与打包

在电脑上把源码编成驱动包：运行自测、编两个内核变体、签名、组包。Vulkan 包、三份 D3D 用户态驱动与三份 D3D12 用户态驱动由 mesa 的脚本先编好；板上程序与转发 DLL 由 `tools\build.ps1` 调各自的脚本现编。驱动包只带长期 GPU 显示一条路径，没有 `disp\`；虚拟显示器驱动缺省编进 `idd\`，给 `-NoIdd` 才不带。

## 职责

- 运行主机自测（编译检查与主机自测两类），不通过就停在自测这一步。
- 编两个内核变体，每个变体要求 0 错误 0 警告。
- 定位并收集其它组件的产物：mesa 包与整套多架构 ICD 件、OpenCL 包、三份 D3D 用户态驱动、三份 D3D12 用户态驱动、板上程序、虚拟显示器驱动包、ACPI 表。
- 包含 `opencl` 部分时，收 OpenCL 包并核对四件 DLL 与三个探针。
- 按档位（`dev`、`release`）决定包含哪些部分，并为每个组件计算内容标识，写进 `build-info.txt` 的组件行。
- 给各份 INF 盖 `DriverVer`，再逐份运行 `infverif`：本项目的 INF 用 `/w`（通用驱动的要求），社区驱动的 INF 用缺省要求。
- 签 `.sys` 与 `.cat`，导出测试证书到包根。
- 核对包里每一份 `.sh` 的换行是 LF；有 CR 时不生成驱动包。
- 写 `build-info.txt` 与 `SHA256SUMS`，各留一份到日志目录。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 组包主流程 | `INS-PKG-BUILD-PIPE` | 按段落顺序编排自测、两变体编译、收件、清单，失败即停 | `tools/build.ps1` 的主流程与 `tools/env-dedup.ps1` |
| 输入定位与 PE 核对 | `INS-PKG-BUILD-RES` | 在 `mesa\out` 中定位 mesa 包、三份 UMD 与 OpenCL 包，核对机器类型、导出名与视图 | `tools/build.ps1` 的 `Find-Umd`、`Test-PeMachine`、`Test-ShimDll`、`Test-IcdEntity`、`Get-ExportNames` |
| INF 盖章与签名 | `INS-PKG-BUILD-STAMP` | 改写 `DriverVer`、运行 `infverif`、生成 `.cat`、签 `.sys` 与 `.cat`、导出 `.cer` | `tools/build.ps1` 的 `Stamp-Inf` 与第 4 段 |
| mesa 驱动的构建 | `INS-PKG-BUILD-MESA` | 按架构编 Vulkan 驱动与 OpenGL 库，配置交叉与本地构建文件 | `mesa/build.ps1`、`mesa/cross/` |
| mesa 包与 ICD 布局 | `INS-PKG-BUILD-MPKG` | 核对各架构 DLL，写 ICD 清单，按 `-WithX64`、`-WithX86` 组多架构包 | `mesa/package.ps1` |
| D3D 用户态驱动与转发 DLL | `INS-PKG-BUILD-UMDF` | 编三架构 D3D 用户态驱动，生成 ARM64X 垫片并核对两个视图 | `mesa/x4-panfrost.ps1`、`umdfwd/build-umdfwd.ps1` |
| 虚拟显示器驱动整包 | `INS-PKG-BUILD-IDD` | 用同一版本号编虚拟显示器驱动整包，原样拷进 `idd\` | `idd/build.ps1`、`tools/build.ps1` 第 6c 段 |
| 板上程序与测试程序的现编 | `INS-PKG-BUILD-PROBE` | 现编 `kmtprobe`、`kmtsmoke`、ARM64 测试程序与 x86 版 `d3d11probe` | `tools/build-kmtprobe.ps1`、`tools/build-kmtsmoke.ps1`、`mesa/tests/build-tests.ps1`、`mesa/tests/d3d11probe/build-x86.ps1` |

## 边界

| 不管什么 | 归谁 |
|---|---|
| Vulkan 驱动、OpenGL 库、D3D 用户态驱动怎么编 | [Vulkan 驱动](../../../vulkan/README.md)、[OpenGL 库](../../../opengl/README.md)、[D3D 用户态驱动](../../../d3d-umd/README.md) |
| INF 装哪些文件、注册哪些值 | [INF 与用户态驱动注册](../inf/README.md) |
| 证书来源与签名规则 | [签名](../signing/README.md) |
| ACPI 表的源与内容 | [ACPI 表](../../acpi/README.md) |
| 装包、升级与回退 | [常驻安装与升级](../../setup/resident/README.md)、[首次安装](../../setup/first-install/README.md) |
| 板上程序在板上运行后判什么 | [测试与诊断工具](../../../testing/README.md) |

## 代码位置

| 文件 | 本模块用到的部分 |
|---|---|
| `tools/build.ps1` | 主流程：自测、两变体编译、组包、签名、清单 |
| `tools/env-dedup.ps1` | 合并重名环境变量，被各构建脚本 dot-source 后调用 |
| `mesa/build.ps1` | Vulkan 驱动与 OpenGL 库 |
| `mesa/package.ps1` | mesa 包与多架构 ICD 布局 |
| `mesa/x4-panfrost.ps1` | D3D 用户态驱动，三种架构 |
| `umdfwd/build-umdfwd.ps1` | ARM64X 垫片；把两份真 UMD 改成包内固定名 |
| `mesa/package-opencl.ps1` | OpenCL 包，本模块只取用，不编 |
| `idd/build.ps1` | 虚拟显示器驱动整包（缺省编；`-NoIdd` 不带） |
| `tools/build-kmtprobe.ps1`、`tools/build-kmtsmoke.ps1`、`mesa/tests/build-tests.ps1`、`mesa/tests/d3d11probe/build-x86.ps1` | 板上程序 |
| `tools/pkg/abi-headers.txt` | mesa 构建读取的 `driver/` 文件清单；`tools\build.ps1` 把列出的文件计入读 mesa 产物的组件路径 |

## 依赖

- 工具链、NuGet 包、测试证书、固件文件：见 [reference.md](reference.md) 的"环境前提"。仓库外的依赖按三个根目录放（外部源码根 `RK3588GPU_EXT_SRC`、工具链根 `RK3588GPU_TOOLS_DL`、NuGet 包根 `RK3588GPU_NUGET_ROOT`，不设时取与仓库同级的 `ext-src\`、`tools-dl\`、`if_re\packages\`），见同一节的"目录约定"与"外部依赖清单"。
- mesa 的构建要 zlib 源码包与 meson 补丁，放在源码树的 `subprojects\packagecache\`（两份文件不进 git）。`mesa\build.ps1`、`mesa\x4-panfrost.ps1` 与 `mesa\build-opencl.ps1` 在配置之前调 `mesa\tools\zlib-packagecache.ps1` 核对，缺了从外部源码根的 `zlib-wrap\` 复制，仍缺或哈希不符时停止。两个脚本打开磁盘着色器缓存（`-Dshader-cache=enabled -Dzlib=enabled`），zlib 按静态库编进驱动，包里不出现 `z.dll`。
- 输入：`mesa\out\` 的 mesa 包与三份 UMD、`mesa\tests\out\<架构>\` 的测试程序。
- 主机自测要 `ref\` 里的头文件。该目录被 git 忽略，工作树里没有（`test/run.ps1`）。
- 被依赖：安装脚本按包内布局取件并核对整包清单（`tools/install-resident.ps1`）；回归脚本用包里的板上程序（`tools/run-stage2-t4b.ps1`）。常驻安装在包里有 `idd\` 时同时装虚拟显示器（设备缺省停用）；`-NoIdd` 出的包不装，见[安装选项](../../../virtual-display/config/install-options/README.md)。旧路径只经回退包。

## 构建步骤

1. 编 ARM64 Vulkan 驱动。

   ```
   pwsh -File mesa\build.ps1 -Arch arm64
   ```

   结果：`mesa\build\arm64\src\panfrost\vulkan\vulkan_panfrost.dll`。

2. 编 ARM64 OpenGL 库。

   ```
   pwsh -File mesa\build.ps1 -Gl -Arch arm64
   ```

   结果：`mesa\build\gl-arm64\` 下的 `opengl32.dll` 与 `libgallium_wgl.dll`。

3. 编 x64 与 x86 的 Vulkan 驱动和 OpenGL 库。四个命令，每条的 `-Arch` 换成 `x64` 或 `x86`：

   ```
   pwsh -File mesa\build.ps1 -Arch x64
   pwsh -File mesa\build.ps1 -Gl -Arch x64
   pwsh -File mesa\build.ps1 -Arch x86
   pwsh -File mesa\build.ps1 -Gl -Arch x86
   ```

   结果：`x64`、`x86` 两个构建目录里各有一份 `vulkan_panfrost.dll` 与 `panfrost_icd.i686.json`（x86），OpenGL 档另有 `opengl32.dll` 与 `libgallium_wgl.dll`。

4. 打 mesa 包。

   ```
   pwsh -File mesa\package.ps1 -WithGl -WithX64 -WithX86
   ```

   结果：`mesa\out\<时间戳>\`，含两个注册名的 ARM64X 垫片 DLL（`vulkan_panfrost.dll`、`libgallium_wgl.dll`）、三架构实体（`*_arm64`、`*_x64`、`*_x86`）、两份 ICD 清单（`panfrost_icd.aarch64.json`、`panfrost_icd.i686.json`）、`opengl32.dll` 与 `install-vulkan.ps1`。独立源码工作树另给 `-Src` 与各架构的构建目录参数。

   > 注意：打包必须带 `-WithGl -WithX64 -WithX86`。缺任一件时组包停在定位 mesa 包这一步——INF 的 `CopyFiles` 写死了整套 ICD 件。

5. 编三份 D3D 用户态驱动。

   ```
   pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Src <源码树> -BuildDir mesa\build\d3d10-arm64
   pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x64 -Src <源码树> -BuildDir mesa\build\d3d10-x64
   pwsh -File mesa\x4-panfrost.ps1 -D3d10umd -Arch x86 -Src <源码树> -BuildDir mesa\build\d3d10-x86
   ```

   结果：三个 `mesa\out\<时间戳>-x4umd\<架构>\`，每份含 UMD、`libgallium_d3d10.dll` 与 `source.txt`。

   > 注意：`-Src` 缺省就是 `mesa\src\mesa-26.0.8`；换了源码树位置时才用 `-Src` 指过去。

6. 编三个架构的 D3D12 用户态驱动。

   ```
   pwsh -File mesa\build.ps1 -D3d12 -Arch arm64
   pwsh -File mesa\build.ps1 -D3d12 -Arch x64
   pwsh -File mesa\build.ps1 -D3d12 -Arch x86
   ```

   结果：构建目录 `mesa\build\d3d12-<架构>\`，产物在 `mesa\out\<时间戳>-d3d12\<架构>\`，含 `rk3588gpu_umd12.dll` 与 `source.txt`。

   > 注意：这一档要用 NuGet 包根里 WDK 与 SDK `10.0.28000.2526` 的头，另要先准备 D3D12 的翻译库子项目，见 [reference.md](reference.md) 的"WDK 与 SDK NuGet 包的取法"。

7. 编三个架构的 OpenCL 驱动。

   ```
   pwsh -File mesa\build-opencl.ps1 -Arch arm64
   pwsh -File mesa\build-opencl.ps1 -Arch x64 -Gallium panfrost
   pwsh -File mesa\build-opencl.ps1 -Arch x86
   ```

   结果：`mesa\out\<时间戳>-opencl\<档>\`，含 `RusticlOpenCL.dll` 与 `source.txt`；三档的目录名是 `arm64`、`x64-panfrost`、`x86`。

   > 注意：`-Arch x64` 要带 `-Gallium panfrost`。不带时编出的是带 llvmpipe 的电脑自测档，导出比 ARM64 实体多两项，打 OpenCL 包时会被拦下。这一档要的工具链（LLVM、libclc、SPIR-V 库）与 Rust、bindgen 见 [reference.md](reference.md) 的"环境前提"与"外部依赖清单"。

8. 编三个架构的测试程序。

   ```
   pwsh -File mesa\tests\build-tests.ps1 -Arch arm64
   pwsh -File mesa\tests\build-tests.ps1 -Arch x64
   pwsh -File mesa\tests\build-tests.ps1 -Arch x86
   ```

   结果：`mesa\tests\out\<架构>\` 与 `build-info.txt`。已是最新的程序打印 `== <程序> (<架构>) up to date`，不重编。只改了个别程序时用 `-Only <程序>[,<程序>…]` 只处理这几个。打 OpenCL 包要三个架构的 `clprobe`，驱动包的 `probe-x64\` 与 `probe-x86\` 要用 x64 与 x86 的程序，所以三个架构都编。

9. 打 OpenCL 包。

   ```
   pwsh -File mesa\package-opencl.ps1
   ```

   结果：`mesa\out\<时间戳>-clpkg\`，含 ARM64X 垫片 `RusticlOpenCL.dll`、三份实体 `RusticlOpenCL_arm64.dll`、`RusticlOpenCL_x64.dll`、`RusticlOpenCL_x86.dll`、三个 `clprobe-<架构>.exe`、`build-info.txt` 与 `SHA256SUMS`。三份实体取第 7 步的产物，三个探针取第 8 步的 `clprobe`；收件清单与核对项见[打包](../../../compute/opencl-reg/package/README.md)（`CMP-REG-PKG`）。

   > 注意：这一个包不含 Khronos ICD 加载器。加载器用 Windows 自带的两份，见[图形接口注册迁移](../api-registration/README.md)的"用系统自带的 OpenCL 加载器"。

10. 组包。

   ```
   pwsh -File tools\build.ps1 -UmdDll mesa\out\<时间戳>-x4umd\arm64\rk3588gpu_umd.dll -UmdX64Dll mesa\out\<时间戳>-x4umd\x64\rk3588gpu_umd_x64.dll -UmdX86Dll mesa\out\<时间戳>-x4umd\x86\rk3588gpu_umd_x86.dll -VulkanPkg mesa\out\<时间戳> -OpenClPkg mesa\out\<时间戳>-clpkg
   ```

   结果：包在 `out\<时间戳>\`，日志在 `logs\build\<时间戳>\`，末行 `output: <包目录>`。

   > 注意：不给 UMD、Vulkan 包与 D3D12 实体的路径时，脚本取 `mesa\out` 里最新的目录（D3D12 取最新的 `*-d3d12`）。最新目录不一定是要发布的版本，出正式包时显式给 `-UmdDll`、`-UmdX64Dll`、`-UmdX86Dll`、`-VulkanPkg`、`-D3d12Dll`、`-D3d12X64Dll`、`-D3d12X86Dll`。
   > 注意：`-OpenClPkg` 不给时取 `mesa\out` 下时间戳最新的 `<yyyyMMdd-HHmmss>-clpkg`。半成品目录也可能被取到，出正式包时显式给这个参数。
   > 注意：虚拟显示器驱动缺省编进 `idd\`；不要它时在命令末尾加 `-NoIdd`，装包入口就不装虚拟显示器。
   > 注意：生成发布版驱动包时在命令末尾加 `-Release`（需配合缺省的 `-Profile release`），包里不放开发用的件，并把 `build-info.txt` 与包内 `logs\` 日志中的本机绝对路径改写成相对仓库的路径；包里的 PE 只嵌 PDB 文件名（各构建入口链接时都加 `/PDBALTPATH:%_PDB%`，两档相同），出包末尾自动对包目录跑隐私扫描（`tools\release\privacy-scan.py`），有阻断项时在包根写 `NOT-RELEASABLE.txt` 并失败退出，通过时 `build-info.txt` 末行记 `privacy-scan` 的结果（公开仓库不带该脚本，打印一行跳过说明）；发布包的 mesa 来源写公开提交：`vulkan\build-info.txt` 不列开发分支的提交标题与补丁名，改写 `mesa\mesa-source.txt` 的公开仓库地址、分支、提交号、根树号与"由 `mesa\fetch-mesa.ps1` 取得对应源码"一行，出包前核对 mesa 产物记下的提交已同步到公开分支（等于 `refs/rk3588/public-synced` 且清单的提交是公开分支的头，或就是清单的提交；公开仓库只核对等于清单的提交或是其后代），不满足时写 `NOT-RELEASABLE.txt` 并失败退出，先跑 `python -I tools/release/mesa-sync.py --mesa mesa/src/mesa-26.0.8 --source mesa/mesa-source.txt` 并按路径提交清单；不加 `-Release` 时包的内容不变。第 1～3、5～7 步的 mesa 脚本出正式件时同样加 `-Release`（`--buildtype=release` 与 `-Db_ndebug=true`）。

### 在打包工作树中生成驱动包

上板用的驱动包可在独立的打包工作树 `<打包工作树>` 中生成，复用同一工作树而不每次另建。这个工作树检出打包分支，已有被 git 忽略的 `ref\`、`mesa\out\` 与 `mesa\tests\out\`；分支合入后，在已有的构建目录上增量编译。

1. 把要生成驱动包的分支合入打包分支。

   ```
   git -C <打包工作树> merge --no-edit <分支>
   ```

   结果：合并没有冲突；`git -C <打包工作树> status --short` 不列出已跟踪文件的改动。

   > 注意：旧版 `tools\build.ps1` 每次生成驱动包都改写已跟踪的 `driver\gpuversion.h`，打包工作树里会留下这一处改动，合入改过 `driver\gpuversion.h` 的分支时 `git merge` 因此中止。合入前先运行一次 `git -C <打包工作树> status --short --untracked-files=no`；只列出 ` M driver/gpuversion.h` 时，它是旧版构建脚本写下的版本号，丢弃后再合入：
   >
   > ```
   > git -C <打包工作树> checkout -- driver/gpuversion.h
   > ```
   >
   > 合入之后的构建脚本不再改写已跟踪的文件，这一步只需做一次。还列出其它文件时不丢弃，先查明是谁的改动。

2. 测试程序改过时，把主仓库的 `mesa\tests\out\` 复制到打包工作树的同一位置。

   结果：打包工作树的 `mesa\tests\out\<架构>\` 与主仓库相同。缺这个目录时，驱动包里没有 Vulkan 与 OpenGL 测试程序，回归跳过相应的步骤。

3. 在打包工作树里组包，命令同第 10 步，不加 `-Clean`。

   结果：两个驱动变体、采集驱动、输入音频驱动与虚拟显示器驱动增量编译；末行 `output: <包目录>`，日志里没有 `board scripts not packaged (missing)`；`git -C <打包工作树> status --short --untracked-files=no` 仍为空（版本头不纳入版本管理）。

4. 上板时从打包工作树的 `out\<时间戳>\` 复制驱动包。

   结果：包留在打包工作树里，不复制回主仓库。打包分支合入 `main` 后删除较旧的包，保留当前包与回退包。

## 档位：dev 与 release

驱动包分两个档位，用 `tools\build.ps1 -Profile` 选择。

| 档位 | 用途 | 内容 | 何时用 |
|---|---|---|---|
| `release` | 完整的驱动包，可以发布 | 档位表的全部部分：`opencl`、`linux`、`mcdm` | 单独运行 `tools\build.ps1` |
| `dev` | 日常上板 | 档位表的部分缺省都不包含；`-PkgInclude` 写出部分名或它的带入组件时才包含 | 给 `-Profile dev` 时 |

三个部分的取舍：

| 部分 | 包含时 | 不包含时省去的工作 | 不包含的代价 | 何时包含 |
|---|---|---|---|---|
| `opencl` | `wddm\` 有 OpenCL 垫片与三份实体，包根有 `opencl\` 的三个 `clprobe`；INF 注册 `OpenCLDriverName`、`OpenCLDriverNameWow` | 三个架构的 OpenCL 实体与 `clprobe` 的构建，以及 OpenCL 包的打包 | INF 删除这两个注册值，系统的 OpenCL 加载器找不到本驱动的 OpenCL 实现，直到装上包含 `opencl` 的包 | 改动命中组件 `umd-cl`，或给 `-PkgInclude opencl` |
| `linux` | `wddm\` 有 Linux 来宾的 ICD 与 GL 载荷，包根有 `vkcompute-linux` | 从打包工作树复制 Linux 来宾的产物（这些产物不纳入版本管理） | 驱动库目录里没有 Linux 来宾的载荷，`install-panvk-linux.ps1` 无法从中安装 PanVK | 给 `-PkgInclude linux` |
| `mcdm` | 包里有只计算变体 `mcdm\` | 第二个 GPU 内核驱动变体的编译、盖章与签名 | 显示侧出问题时无法从这份包换装只计算变体 | 给 `-PkgInclude mcdm` |

- `dev` 档的 `vulkan\` 两个注册名 DLL 是 `wddm\` 实体的 NTFS 硬链接，文件内容与 `release` 档相同。
- 用户态驱动（Vulkan、OpenGL、OpenCL、D3D10/11）的编译口径随档位：`release` 档给 `mesa\build.ps1`、`mesa\build-opencl.ps1`、`mesa\x4-panfrost.ps1` 加 `-Release`（`--buildtype=release` 与 `-Db_ndebug=true`），NDEBUG 同时关掉 assert 与 NIR 每个 pass 之后的校验，板上编译着色器更快，错误路径也不再弹断言；`dev` 档不给这个开关，仍 `--buildtype=debugoptimized`，断言与逐 pass 校验都开着，便于定位。两个档的产物逐字节不同，换档时脚本自己 `meson configure` 改写构建目录里存的 `buildtype`/`b_ndebug`（不必 `-Clean`，整目录会因编译命令行变化重编）。
- 档位写进 `build-info.txt` 的 `profile` 一行，并计入细分组件的内容标识。档位表的改写细节与组件行见 [reference.md](reference.md) 的"档位"与"组件行"。

## 增量构建

- 缺省增量：构建目录已有的产物只在源文件变了时重编。需要全量构建时给 `-Clean`。`tools\build.ps1` 的缺省版本号每分钟不同，但版本号不进 C 的编译命令行：工程按 MSBuild 属性在编译之前把版本写进中间目录里的生成头（内容不变时不写文件，不纳入版本管理），`.rc` 取同一个属性；版本号变化只重编包含生成头的源文件与各工程的 `.rc`。直接运行 MSBuild 时 `.sys` 的 `FileVersion` 与内嵌的版本串同样一致。四个内核工程（GPU 驱动两个变体、采集驱动、输入音频驱动）都增量编译，编完逐个核对版本。做法与理由见 [design.md](design.md) 的"增量编译与版本号"。
- ACPI 表只在输入（`acpi\gpu0-ssdt.asl`、`tools\build-ssdt.ps1` 的 SHA256 与 WSL 发行版名）变化时重新生成，否则复用 `driver\build\ssdt\` 里已有的表，结果行写 `ok (inputs unchanged, reused): …`；给 `-Clean` 时总是重新生成。
- 主机自测缺省运行 `test\run-changed.ps1 -Skip tool,check`，只运行相对 `main` 的改动选中的编译检查与主机自测；没有选中的项时结果行写 `nothing to run (no host-test input changed since main)`。工作树里没有 `test\run-changed.ps1` 或给 `-FullTest` 时，直接运行整套 `test\run.ps1`。
- 出包的自测不运行工具自测与文档检查（`tool`、`check` 两类，标题行写 `-Skip tool,check`）。原因：这两类测的是脚本与文档本身，出包时要挡的是编进包的驱动源文件的逻辑错误，由主机自测与编译检查覆盖。
- 通过记录 `test\out\selftest-pass.txt` 另记一行 `skip     tool,check`。`-TestSincePass` 只在记录跳过的类与本次相同时取记录的提交作起点；类不同、没有 `skip` 一行的旧记录、没有记录或记的提交不是 `HEAD` 的祖先时退回 `main`，标题行写原因。细节见 [reference.md](reference.md) 的"主机自测的起点"。
- 脚本逐个的缺省行为与触发全量的参数见 [reference.md](reference.md) 的"增量构建"。

## 怎样确认成功

- 主机自测：缺省的 `test\run-changed.ps1` 首行以 `; skip tool,check` 结尾，末行 `RUN-CHANGED: PASS (<n> item(s))` 或 `run-changed: nothing to run`；`-FullTest` 运行的 `test\run.ps1` 末行 `SELFTEST: PASS`。不通过时脚本停在自测，不进入编译。
- 两个变体各打一行 `msbuild (<变体>) ok: 0 errors, 0 warnings`。脚本扫描编译日志里的 `warning`、`error` 诊断行，出现任意一条即失败。
- 本项目的各份 INF 过 `infverif /w /v`，日志第一行 `mode: /w /v (Windows Driver requirements ...)`，结论 `INF is VALID`、0 条 `WARNING`；本项目的 INF 有任何 `WARNING` 行即停（`infverif` 遇到警告仍以 0 退出）。`pl330dma.inf` 与 `rk3xi2c.inf` 用缺省要求，日志第一行写出原因：它们的 `.sys` 装进 `DIRID 12`，`/w` 报 1322；这两份的 `WARNING` 只计数。每份 INF 核完一行 `infverif ok (<INF 名>, <模式>, <n> warning(s))`，`build-info.txt` 的 `infverif` 一行逐份写 INF 名、模式与警告条数。
- 组包自检行 `icd check: wddm\ carries ...`，列出 wddm 里的两个注册名垫片、六个实体与两份 ICD 清单及其 `library_path`；缺件、机器类型不对或 `library_path` 不对时组包失败。
- 日志行 `wddm linux-guest ICD: libvulkan_panfrost.so (ELF AArch64, <字节数> bytes) + panfrost_icd.linux.aarch64.json (library_path=/usr/lib/libvulkan_panfrost.so, api_version=<版本>)`；产物目录缺这两件、`.so` 不是 AArch64 的 ELF64 共享对象或清单的 `library_path` 不对时组包失败。
- Vulkan 子目录两行 `icd entity: <注册名> = ARM64, <N> exports (none forwarded), dependencies are system DLLs only`；`vulkan\` 收到转发 DLL 或依赖非系统 DLL 时组包失败。
- 包含 `opencl` 部分时，OpenCL 收件行 `opencl check: wddm\ carries RusticlOpenCL.dll (ARM64X shim) + 3 entities, no loader (the system one is used); opencl\ carries 3 clprobe`；`wddm\` 里出现 `OpenCL.dll`、缺四件之一或 `opencl\` 缺探针时组包失败。不包含时日志行 `=== opencl: not in the package (-Profile <档位> without the opencl part)`，包里出现这四件或 `opencl\` 时组包失败。
- 缺省带虚拟显示器时日志有 `=== idd (idd\build.ps1 -Version <版本> -> idd\)` 与 `idd package copied: <目录> -> <包>\idd`，`build-info.txt` 的 `idd` 行写来源与哈希；`-NoIdd` 时该行写 `not included (-NoIdd given)`。
- 日志行 `sh check: <N> script(s), no CR byte: <清单>`；包里任一份 `.sh` 有 CR 字节时整次生成驱动包失败，失败行写 `FAILED: package script has a CR byte: <文件名> (CR byte at line <行号>)`，生成驱动包时不转换换行。
- 全程没有 `FAILED:` 行，末行是 `output: <包目录>`。
- 板上脚本或测试程序有一件没进包时，生成驱动包停在 `FAILED: board scripts not packaged (missing): <清单>. ...`，命令以非 0 退出：清单每项括号里写 `tools/build.ps1` 找它的源目录，失败行同时写补法（测试程序用 `mesa/tests/build-tests.ps1 -Arch <架构> -Only <名>` 编出，`wasrec` 用 `tools/board/build-wasrec.ps1` 编出，脚本从 git 恢复），补齐后重新生成驱动包。

采集驱动 `rk3588hdmirx.sys`（HDMI 输入，AVStream）与输入音频驱动 `rk3588hdmirxaud.sys`（HDMI 输入音频，KMDF + ACX）与两个 GPU 内核驱动变体一起编译，四个变体都要求 0 错误 0 警告，使用同一个版本号、同一份测试证书。两份 INF 也逐份盖章并运行 `infverif`；`inf2cat` 对 `hdmirx\` 与 `hdmirxaud\` 各自单独生成 `.cat` 并签名。包里有 `hdmirx\` 时，[常驻安装](../../setup/resident/README.md)在 GPU 驱动之后安装采集驱动；包里有 `hdmirxaud\` 时，紧跟采集驱动安装输入音频驱动。

补丁版 `pl330dma` 随包是可选的：构建脚本加 `-Pl330Dir <目录>`，指向从维护者 fork（`https://github.com/Meari-Prototype/Rockchip-Windows-Drivers`）的 `rock5t` 分支构建后的 `build\ARM64\Release\Output\pl330dma\`（`.sys`、`.inf`，缺一件即停）。给出时打包进包的 `pl330dma\`：INF 按本包版本重新盖章（版本高于社区的 1.0.0.0，系统按驱动排名把三个 DMA 设备换到补丁版）、`inf2cat` 对 `pl330dma\` 生成 `.cat`、`.sys` 与 `.cat` 都用本项目的测试证书重新签名，并带上源码树的 `LICENSE.txt`（Apache-2.0 要求修改的分发保留许可证文本）。不给 `-Pl330Dir` 时不打包，构建日志写一行 `pl330dma: not in the package`，不算失败（板上保留已装的社区 `pl330dma`）。

给 `-RkI2cDir <目录>` 时，构建脚本从指定的 ARM64 输出目录（从 fork 的 `rock5t` 分支构建后的 `build\ARM64\Release\Output\rk3xi2c\`）打包补丁版 `rk3xi2c`。脚本重新盖章 INF，生成目录文件并签名，附带 `LICENSE.txt`。未给参数时，日志写 `rk3xi2c: not in the package`，平台保留已安装的 I2C 驱动。补丁用途见 [I2C 控制器的补丁](../../../external/rockchip-windows-drivers/README.md#i2c-控制器的补丁)。

## 驱动包目录

| 位置 | 放什么 | 给谁用 |
|---|---|---|
| `wddm\` | `.sys`、盖章 INF、`.cat`、固件、三份真 UMD、转发 DLL（ARM64X 垫片）、拒绝名单 `rk_umd_deny.txt`、整套多架构 ICD 件（注册名的两个 ARM64X 垫片、三架构实体与两份 ICD 清单）、Linux 来宾的 ICD 载荷（`libvulkan_panfrost.so` 与 `panfrost_icd.linux.aarch64.json`，只经 `CopyFiles` 进驱动库，不登记注册值；仅包含 `linux` 部分时）、OpenCL 的垫片 `RusticlOpenCL.dll` 与三份实体（仅包含 `opencl` 部分时） | 常驻安装的主驱动包；ICD 件与 OpenCL 四件由 `rk3588gpu.inf` 装进驱动库，见[图形接口注册迁移](../api-registration/README.md) |
| `opencl\` | 三个探针 `clprobe-arm64.exe`、`clprobe-x64.exe`、`clprobe-x86.exe`，来自 OpenCL 包，不装进系统；仅包含 `opencl` 部分时在包里 | 板上每个架构各运行一次 `clprobe -loader`，回归的 OpenCL 轮取这里的三件 |
| `mcdm\` | 只计算变体的 `.sys`、`rk3588gpu-mcdm.inf`、`.cat`、固件；仅包含 `mcdm` 部分时在包里 | 显示侧出问题时换装，见[构建变体](../../../kmd/lifecycle/build-variants/README.md) |
| `hdmirx\` | 采集驱动 `rk3588hdmirx.sys`、盖章的 `rk3588hdmirx.inf`、`.cat`；安装类 `Camera`，硬件 ID `ACPI\RKCP3008` | `install-resident.ps1` 用 `pnputil /add-driver /install` 安装；设备随测试 ACPI 表出现 |
| `hdmirxaud\` | 输入音频驱动 `rk3588hdmirxaud.sys`、盖章的 `rk3588hdmirxaud.inf`、`.cat`；安装类 `MEDIA`，硬件 ID `ACPI\RKCP3009` | `install-resident.ps1` 用 `pnputil /add-driver /install` 安装；设备随测试 ACPI 表的 `HRXA` 节点出现 |
| `pl330dma\` | 补丁版 DMA 驱动 `pl330dma.sys`、按本包版本盖章的 `pl330dma.inf`、`.cat`、`LICENSE.txt`；安装类 `System`，硬件 ID `ACPI\ARMH0330`；仅 `-Pl330Dir` 给出时在包里 | `install-resident.ps1` 用 `pnputil /add-driver /install` 安装，按驱动排名替换社区 `v0.2`；退回社区版用 `pnputil /delete-driver` 删补丁版的包 |
| `rk3xi2c\` | 补丁版 I2C 驱动 `rk3xi2c.sys`、盖章的 `rk3xi2c.inf`、`rk3xi2c.cat`、`LICENSE.txt`。给出 `-RkI2cDir` 时打包 | 常驻安装按 Windows 驱动排名更新 `ACPI\RKCP3001` 控制器 |
| `idd\` | 虚拟显示器驱动的整包（缺省带；`-NoIdd` 不带）：`idd\rk3588idd.*`、`install-idd.ps1`、`uninstall-idd.ps1`、`ccd-topo.ps1`、它自己的 `SHA256SUMS`。设备名 `RK3588 Virtual Monitor` | `install-resident.ps1` 装或升级它（设备缺省停用，`-VirtualMonitor` 定终态）；`install-idd.ps1` 核对清单后安装；其余脚本在板上单独运行：卸设备、设显示拓扑 |
| `vulkan\` | 注册名的两个 ARM64 实体（`vulkan_panfrost.dll`、`libgallium_wgl.dll`，源为 mesa 包的 `*_arm64.dll`，改名落地，`dev` 档是 `wddm\` 里对应 `*_arm64.dll` 的硬链接；多架构垫片组只进 `wddm\`）、ICD JSON、`opengl32.dll`、`install-vulkan.ps1`、Vulkan 与 OpenGL 测试程序 | Vulkan 安装，以及回归在包目录里直接运行的程序；`wgltri` 的 app-local 链与 `vkmini --load-icd` 都在这里解析注册名的导出 |
| `umdfwd\` | 转发 DLL 的核对工具：`fwdcheck-arm64.exe`、`fwdcheck-x64.exe`、`shimcheck-arm64.exe`、`shimcheck-x64.exe`、`peview.ps1`、`umd-mods.ps1` | 板上只读核对垫片与已装的 UMD |
| `probe-x64\`、`probe-x86\` | x64 与 32 位程序：`fl11probe.exe`、`d3d9probe.exe`、`d3d11probe.exe`（x86 版，ARM64 版在包根）、视频解码探针 `vdecprobe.exe`；`probe-x64\` 另有截屏探针 `capprobe.exe`；探针名单里的程序另按架构放进这两个目录（`-Probes` 的 x64 版进 `probe-x64\`，`-ProbesX86` 的进 `probe-x86\`） | 板上按架构各运行一次；硬件视频回归 `vid-regress.ps1` 的多架构一步运行这里的 `vdecprobe.exe` |
| 包根 | ACPI 表与它的源、反汇编、构建日志；测试证书；板上脚本（`.sh` 为 LF 换行），含 Linux 来宾的 `install-panvk-linux.ps1` 与计算程序 `vkcompute-linux`（仅包含 `linux` 部分时）、硬件视频回归 `vid-regress.ps1`；截屏判据脚本 `capture-check.ps1`；休眠诊断脚本 `hiber-diag.ps1`；`kmtprobe-arm64.exe`、`kmtsmoke-arm64.exe`、`fl11probe.exe`、`d3d9probe.exe`、`d3d11probe.exe`、截屏探针 `capprobe.exe`、`opmprobe.exe`、Gamma 斜坡探针 `gammaprobe.exe`、视频解码与编码探针 `vdecprobe.exe`、`vencprobe.exe`、MJPEG 解码 MFT 的探针 `mjpgprobe.exe`；总是另有 `d3d12probe.exe`、`d3d12probe-agility.exe` 与 `D3D12\D3D12Core.dll`（同目录有 Agility SDK 的许可条款 `D3D12\LICENSE.txt`），仅 `-WithHmft` 时另有 `hmftprobe.exe`、`hmftenc.exe`；探针名单（`-Probes`）里的其余程序放 ARM64 版，例如 OpenGL 基准 `glbench.exe`、Vulkan 绘制探针 `vkgfx.exe` 与几何探针 `vkgeom.exe`，名单里的程序缺产物时出包停下并写明程序与目录；许可文件 `LICENSE`、`THIRD-PARTY-NOTICES.md` 与 `LICENSES\`（第三方清单与许可正文不一一对应时出包停下）；两份清单 | 首次安装、恢复、回归（`run-stage2-t4b.ps1 -Video` 调用 `vid-regress.ps1`），以及在板上装 Linux 来宾的 PanVK |

- 安装脚本逐个核 `SHA256SUMS` 里列出的文件。`vulkan\` 与（缺省带的）`idd\` 自带的清单不进根清单。`opencl\` 没有自己的清单，三件都在根清单里。
- 路径形如 `wddm\rk3588gpu.sys`，分隔符是反斜杠。

## 本目录的文件

| 文件 | 写什么 |
|---|---|
| [design.md](design.md) | 各微模块的工作原理、顺序约束与设计选择 |
| [reference.md](reference.md) | 各构建脚本的参数、档位与组件行、增量构建、环境前提、日志与输出行 |
| [testing.md](testing.md) | 主机自测、组包自检与开发板验证记录 |
