# 硬件 MFT 的 x86 版的设计

本文件写 32 位进程使用的硬件编码 MFT：x86 构建档的交叉文件与工具链、meson 参数、产物与 `source.txt`、产物的核对读数，以及实体文件名与 32 位注册的位置。上游前端、三架构共用的 meson 参数与每个取舍的理由见[硬件 MFT 的设计](../hmft/design.md)。

## 概述

MFT 的 DLL 里带有上游 mesa 的 d3d12 驱动。编码时 MFT 经它在应用进程的同一个 D3D12 设备上提交作业。32 位进程能装载的只有 x86 映像：ARM64X 垫片同时带 ARM64 与 ARM64EC 两个视图，32 位进程无法装载。因此 32 位进程的 MFT 由一个纯 x86 实体提供，它的 COM 类注册值写在设备软件键的 `WOW6432Node` 下。

```
32 位应用（Sink Writer、MFTEnumEx）
        │ 激活 MFT：COM 类工厂 → IMFTransform
        ▼
rk3588gpu_hmft_h264_x86.dll、rk3588gpu_hmft_hevc_x86.dll（x86 实体，不经垫片）
        │ 上游前端 frontends/mediafoundation → D3D12 设备
        ▼
rk3588gpu_umd12_x86.dll（32 位 D3D12 用户态驱动，UserModeDriverNameWow 的第 4 项）
        │ d3d12 gallium 驱动 → 编码核
```

## 构建档

### 开关

```
pwsh -NoProfile -File mesa\build.ps1 -Hmft -Arch x86 -Src <mesa 源码树> -BuildDir <构建目录>
```

| 项 | 取值 |
|---|---|
| 缺省构建目录 | `build\hmft-x86`，与 ARM64、x64 两份的目录分开 |
| 交叉文件 | `cross/i686-msvc.txt`（主）与 `cross/build-x64-msvc.txt`（build 机） |
| `vcvarsall` 参数 | `x64_x86` |
| 产物 | `mesa\out\<时间>-hmft\x86\msh264enchmft.dll`、`msh265enchmft.dll`，有 `.pdb` 时一并 |
| `source.txt` | 五行：`src`、`head`、`dirty`、`arch`、`builddir`，格式与 ARM64、x64 两份相同 |
| 与其余选项的关系 | 与 `-Gl`、`-D3d10umd`、`-D3d12` 不能同时给；`-Test` 与 `-DriverDir` 拒绝 |

- 结果：末三行是两份 DLL 的 `产物：…（<n> 字节）` 与一行 `产物：<输出目录>；source.txt：head <提交>，dirty 0 tracked file(s) modified`。

### 交叉文件与工具链

| 项 | 取值 | 理由 |
|---|---|---|
| 编译器 | `cross/i686-msvc.txt` 按名字写 `cl`、`link`、`lib` | `vcvarsall x64_x86` 把 `Hostx64\x86` 放在 `PATH` 前面，按名字取到的就是 x86 编译器与链接器；`LIB` 指向 MSVC 与 SDK 的 x86 库 |
| 资源编译器 | `rc`（SDK 的 x64 工具） | 资源编译器与目标架构无关 |
| build 机 | `cross/build-x64-msvc.txt` | 交叉构建时 meson 也探测 build 机的编译器，而 `x64_x86` 环境里 `PATH` 上的 `cl` 是 x86 编译器；这个文件用全路径取 `Hostx64\x64` 的 `cl`、`link`，并用 `/LIBPATH` 给出 x64 的库目录 |
| 运行 host 程序 | `needs_exe_wrapper = false` | 32 位程序在 x64 电脑上直接运行，meson 可以运行 host 程序；本档不编 mesa 单测 |
| 目标机器 | `cpu_family = 'x86'`、`cpu = 'i686'`、`system = 'windows'` | meson 按这两项选 x86 的编译与链接分支 |
| CRT | `b_vscrt = 'mt'`（由 `build.ps1` 的 `-Db_vscrt=mt` 给出） | 静态 CRT，产物不依赖 VC++ 运行库，与上游 CI 相同 |

- 用 MSVC 而不是 clang-cl 的理由与 ARM64、x64 两份相同：上游前端依赖 MSVC 把联合体 `= {}` 整体清零，理由见[硬件 MFT 的设计](../hmft/design.md)的"工具链"一节。
- 三个架构的 meson 参数相同（`-Dgallium-drivers=d3d12`、`-Dgallium-d3d12-video=enabled`、`-Dgallium-d3d12-graphics=disabled`、`-Dmediafoundation-codecs=h264enc,h265enc` 等）。同一份上游源码，三架构只在目标机器上不同，因此 x86 一支只换交叉文件与 `vcvarsall` 参数。
- 探针的构建档不用 MSVC：`hmftprobe`、`hmfttest`、`hmftenc` 由 `mesa/tests/build-tests.ps1 -Arch x86` 用 clang-cl 编出，与其余测试程序相同。

### 产物与 `source.txt`

| 项 | 取值 |
|---|---|
| 构建目录里的产物 | `<构建目录>\src\gallium\targets\mediafoundation\msh264enchmft.dll`、`msh265enchmft.dll` |
| 输出目录 | `mesa\out\<yyyyMMdd-HHmmss>-hmft\x86\`，与同一档 ARM64、x64 两份的目录并列 |
| DLL 名 | 上游 `targets/mediafoundation/meson.build` 的 `'ms' + codec + 'hmft'`，`codec` 为 `h264enc`、`h265enc` |
| `source.txt` 的五项 | 源码目录、提交、未提交的已跟踪文件数、`arch` 为 `x86`、构建目录 |

- 增量：构建目录已配置（有 `build.ninja`）时不再 `meson setup`，`meson compile` 只重编改过的源文件。
- 首次构建是全量：x86 档使用独立的构建目录，与其它档或架构分开。

### 产物的核对读数

`dumpbin` 取 `VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\dumpbin.exe`。两份 x86 DLL 的读数相同。

| 项 | 读数 |
|---|---|
| `/headers` 的机器类型 | `14C machine (x86)` |
| `/exports` | 恰好 5 个名字，不带 `@<n>` 修饰：`DllCanUnloadNow`、`DllGetActivationFactory`、`DllGetClassObject`、`DllRegisterServer`、`DllUnregisterServer` |
| `/dependents` | `api-ms-win-core-winrt-string-l1-1-0.dll`、`api-ms-win-core-winrt-error-l1-1-0.dll`、`MFPlat.DLL`、`d3d12.dll`、`dxgi.dll`、`api-ms-win-core-synch-l1-2-0.dll`、`KERNEL32.dll`、`ole32.dll`、`OLEAUT32.dll`、`ADVAPI32.dll` |

- 导出名不带修饰，因为上游 `targets/mediafoundation/dx12enchmft.def` 写不带修饰的名字，链接器按 `.def` 导出这个名字。x86 的 `STDAPI` 是 `__stdcall` [SDK: um/winnt.h:785]，若不按 `.def` 导出，`GetProcAddress` 要带 `@<n>` 修饰的名字。
- C 运行库由 `/MT` 静态链接，依赖里没有 `api-ms-win-crt-*`，也没有 `VCRUNTIME140.dll`、`MSVCP140.dll`。
- 没有 `DXIL.dll`、`dxcompiler.dll`：图形关闭，运行时也不建 DXIL 校验器。
- x86 的依赖清单比 ARM64、x64 两份少一项 `SHELL32.dll`；两份清单都来自同一份源码与同一组 meson 参数，差别由链接器丢弃未用的导入项产生。

## 32 位注册的位置与文件名

32 位进程的 COM 类注册值写在设备软件键（`<A>`）的 32 位视图里：`HKR,Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32`。变换键与类别键不另写：开发板实测，32 位进程枚举的是不分位数的 `<A>\MediaFoundation\Transforms`，与 64 位进程共用 `[Hmft_Device_AddReg]` 那一份（放在 `<A>\WOW6432Node\MediaFoundation` 时 11 次枚举都不列出）；激活时它在 `<A>\Classes\WOW6432Node\CLSID` 找 COM 类（放在 `<A>\WOW6432Node\Classes\CLSID` 时列出而激活回 `0x80070002`）。

| 键 | 值名 | 值 |
|---|---|---|
| `HKR,Classes\WOW6432Node\CLSID\{<CLSID 大写>}\InprocServer32` | 缺省值 | `%13%\<注册名>`（`REG_SZ`，安装时换成驱动库目录里的全路径） |
| 同上 | `ThreadingModel` | `Both` |

`HKR,MediaFoundation\Transforms\<CLSID 小写>` 的缺省值、`InputTypes`、`OutputTypes`、`Attributes`、`MFTFlags` 与类别键由 64 位一节写一次，两种位数的进程读同一份；它们的取值见[MFT 注册](../registration/reference.md)的"注册值逐项"一节。

| 编码 | CLSID | 注册名（`InprocServer32` 指向它） | 友好名 |
|---|---|---|---|
| H.264 | `{8994DB7C-288A-4C62-A136-A3C3C2A208A8}` | `rk3588gpu_hmft_h264_x86.dll` | `Microsoft AVC DX12 Encoder HMFT` |
| HEVC | `{E7FFB8EB-FA0B-4FB0-ACDF-1202F663CDE5}` | `rk3588gpu_hmft_hevc_x86.dll` | `Microsoft HEVC DX12 Encoder HMFT` |

- 32 位视图只有 COM 类两行，不重复变换键与类别键；两种位数的进程读到同一份类型与属性仓。
- 注册名带 `_x86` 后缀：驱动包里的两份 x86 实体（H.264、HEVC 各一份）与 ARM64、x64 实体并列放在同一个驱动库目录（`%13%`），名字不同才能共存。
- x86 实体不经垫片：32 位进程无法装载 ARM64X 映像。垫片与 64 位视图的注册名（`rk3588gpu_hmft_h264.dll`、`rk3588gpu_hmft_hevc.dll`）见[MFT 注册](../registration/README.md)。
- 文件版本：x86 实体的版本资源是上游的 `1.0.8.0`（`targets/mediafoundation/meson.build` 的四段常量）。x86 实体不经垫片，打包时无法像 ARM64 与 x64 两份那样改写版本资源；它的版本与驱动包的 `DriverVer` 不同。

## 32 位进程里的 D3D12 编码能力

32 位的上游 MFT 经 32 位 D3D12 用户态驱动（`rk3588gpu_umd12_x86.dll`）取编码能力。这份驱动与 64 位的两份出自同一份源码：编码的文件、四个专利开关的读法与三类判定在 x86 档同样编入，没有按架构排除的分支。编码能力的门槛因此与 ARM64、x64 相同，见 [D3D12 视频接口的设计](../../d3d12-video/ddi/design.md)的"三类判定的门槛与报出"一节：`0xE08` 报视频开且正在运行（内核开关 `VideoEnable` 为 1；取 2 时只对这一次启动生效，驱动读后写回 0）、VEPU580 有节点（内核开关 `VideoEnc` 为 1 或 2、硬件调度不生效，即 `HwSch` 不存在或为 0）、两个编码专利开关至少一个为 1。四项同时满足才报编码；缺省不设这些开关，32 位与 64 位进程都得到"不支持"。

专利开关经 `KMTQAITYPE_QUERYREGISTRY` 读适配器键。查询的私有数据 `D3DDDI_QUERYREGISTRY_INFO` 在 32 位与 64 位下布局相同（只含 4 字节成员与定长的值名，`OutputDword` 在偏移 544，结构 552 字节）[SDK: `shared/d3dukmdt.h`:2219]，读法不需要按位数区分。旁证（开发板实测，不是编码开关本身的读数）：32 位进程里的 D3D9 用户态驱动用同一种 `KMTQAITYPE_QUERYREGISTRY` 读法读适配器键的解码专利开关，`VideoDecodeH264` 与 `VideoDecodeHevc` 都读成 1，`video: caps summary` 一行写 `h264-switch=on(1) hevc-switch=on(1)`；32 位 D3D12 用户态驱动读编码开关的读数要等开关全开的开发板判据。开发板判据要先打开的开关见 [testing.md](testing.md) 的"开发板判据"第 3 步。

## 设计选择

| 选择 | 做法 | 理由 |
|---|---|---|
| 构建档只换交叉文件 | x86 一支沿用 `-Hmft` 档的 meson 参数与工具链种类，只换交叉文件与 `vcvarsall` 参数 | 同一份上游源码；三架构的差别只在目标机器 |
| 32 位视图只写 COM 类 | 变换键与类别键只写一份，32 位视图只写 `Classes\WOW6432Node\CLSID` 下的 `InprocServer32` 与 `ThreadingModel` | 开发板实测：32 位进程枚举不分位数的 `<A>\MediaFoundation\Transforms`，只在 `<A>\Classes\WOW6432Node\CLSID` 找 COM 类 |
| x86 实体不经垫片 | 驱动包直接放纯 x86 实体，`InprocServer32` 指向它 | 32 位进程无法装载 ARM64X 映像 |
| x86 实体与 64 位实体同目录 | 三份实体的注册名都放在 `%13%`，名字带架构后缀 | 一个驱动包要同时服务 64 位与 32 位进程 |
