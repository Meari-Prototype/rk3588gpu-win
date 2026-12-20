# 构建与装载的设计

本文件写 D3D12 用户态驱动的装载链、方案比较、mesa 构建、D3D12 垫片、驱动包与 INF 里的 D3D12 各行，以及设计选择。外部规则见 [platform.md](platform.md)，命令与原文见 [reference.md](reference.md)。

## 概述

```
应用 → d3d12.dll / D3D12Core.dll（D3D12 运行时）
        │ 向 dxgkrnl 查询 KMTUMDVERSION_DX12 的文件名 = UserModeDriverName 第 4 项
        ▼
%13%\rk3588gpu_umd12.dll（ARM64X 垫片，一个导出 OpenAdapter12）
        ├─ 原生视图（ARM64 进程）  → 同目录 rk3588gpu_umd12_arm64.dll
        └─ ARM64EC 视图（x64 进程）→ 同目录 rk3588gpu_umd12_x64.dll
                │
                ▼
        OpenAdapter12：先判开关与拒绝名单，再打开适配器（适配器入口）

32 位进程 → 同目录 rk3588gpu_umd12_x86.dll（不经垫片，按 UserModeDriverNameWow 第 4 项直接装载）
```

- D3D 用户态驱动（`rk3588gpu_umd.dll` 与两份实体）不变。D3D10、D3D11、D3D9 进程不装载 D3D12 的文件。
- 垫片第一次被调用时才装载实体，装载时机与失败处理与 D3D 用户态驱动的垫片相同，见[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/design.md)。

## 方案比较：D3D12 用户态驱动怎样被运行时装载

| 方案 | 做法 | 问题 | 结论 |
|---|---|---|---|
| A | D3D12 驱动是单独的 DLL，有自己的 ARM64X 垫片，注册为第 4 项 | 多四件文件 | 采用 |
| B | D3D 用户态驱动的垫片在原生视图增加导出 `OpenAdapter12`，第 4 项也写 `rk3588gpu_umd.dll` | dwm 装载的垫片随 D3D12 的改动一起变化；垫片要管理两个实体 | 否决 |
| C | 第 4 项直接写 ARM64 的 `rk3588gpu_umd12_arm64.dll` | x64 模拟进程装载纯 ARM64 映像时报 193（`ERROR_BAD_EXE_FORMAT`） | 否决 |
| D | D3D12 前端编进 D3D 用户态驱动的同一个 DLL | 该 DLL 同时链接 gallium 的 panfrost 与 PanVK 两套驱动栈；每个 D3D11 进程都装载 PanVK | 否决 |

- 方案 A 的理由：D3D12 的改动只落在四件新文件上。当 D3D12 驱动出错时，dwm 与 D3D11 进程不受影响。
- 第 4 项不存在时运行时的行为，以及前 3 项与第 4 项的对应关系，见 [platform.md](platform.md#D3D12%20运行时怎样找到用户态驱动)。

## mesa 构建

### 选项与目标

- meson 选项 `panfrost-d3d12`（布尔，缺省 `false`）。打开时 `src/panfrost/meson.build` 进入 `d3d12` 子目录。选项关闭时，构建结果与没有本模块时相同。
- 前端源文件编成静态库 `d3d12umd_fe`，DLL 与单测都链接它。DLL 不用 `link_whole`：lld-link 按导出名从静态库拉入对象（电脑实测：导出名只在静态库成员里、DLL 正常导出）。
- DLL 目标名 `rk3588gpu_umd12`，`name_prefix` 为空，产物 `rk3588gpu_umd12.dll`。链接对象：前端静态库、按 GPU 架构编的函数表库与版本资源；编出 Vulkan 驱动（`libpanvk` 存在）时另带 PanVK 的静态库、内部设备库与它们的依赖——依赖来自设备创建，建设备要建 PanVK 一侧的对象（[静态链接](../../backend/static-link/design.md)与[内部设备](../../backend/device-mode/design.md)）；`-Dvulkan-drivers` 不含 panfrost 时不带这些库。导出仍只有 `OpenAdapter12`。
- 导出表由 `d3d12umd.def.in` 经 mesa 的 `gen_vs_module_defs_normal_command` 生成，写法同 `src/gallium/targets/d3d10umd/meson.build` 的 `d3d10.def`。条目写成 `OpenAdapter12@4`：32 位构建按 `stdcall` 加后缀，64 位构建去掉后缀。
- 前端用 C 编写，与 PanVK 一致。
- 单测只在 x64 档登记（arm64 交叉档 `needs_exe_wrapper`，meson test 无法运行）；测试名与套件按[单测框架](../../testing/unit-harness/README.md)：测试名 `D12-LOAD-ADPT`，套件 `d3d12`。
- 前端当前的实现范围：`OpenAdapter12` 的参数校验、开关判定、日志、适配器对象与版本协商都已实现，按[日志](../logging/README.md)、[开关与放行](../policy/README.md)、[适配器入口](../adapter/README.md)与[版本协商](../../loading/versions/README.md)各模块文档执行；能力回答、函数表与设备创建也已实现，按[能力回答](../caps/README.md)、[函数表与未实现项](../ddi-tables/README.md)与[设备创建与销毁](../device/README.md)各模块文档执行，这三项已在包 30.0.1106.2320 上板验证。

### WDK 头

- `d3d12umddi.h` 只在 WDK 里有，普通 SDK 没有。`-D3d12` 档把 WDK NuGet 包的 `um\` 与 `shared\` 前插进 `INCLUDE`（`mesa/build.ps1` 的 WDK 头一段）。WDK 头不复制进 mesa 树。
- 版本：`-D3d12` 档取 WDK `10.0.28000.2526`（`if_re\packages\Microsoft.Windows.WDK.ARM64.10.0.28000.2526\c\Include\10.0.28000.0`）与 Windows SDK `10.0.28000.2526`（`if_re\packages\Microsoft.Windows.SDK.CPP.10.0.28000.2526\c\Include\10.0.28000.0`）；`-D3d10umd` 档仍取 WDK `10.0.26100.6584`。0111～0118 的 DDI 定义只在 28000 的头里，版本档表与各档的换型入口要用它们（[版本协商](../../loading/versions/README.md)）。
- 前插顺序：SDK 28000 的 `um`、`shared`，再 WDK 28000 的 `um`、`shared`，之后是原来的 `INCLUDE`。要 SDK 28000 的原因：WDK 包的 `shared\d3dkmddi.h` 用 `D3DDDI_CREATEHWQUEUEFORUSERMODESUBMISSION_FLAGS` 与 `D3DDDI_UMS_PDD_SIZE`（第 1689、1693、10517、10584 行），这两个定义不在 WDK 包里（WDK 包不带 `d3dukmdt.h`），SDK 26100 里也没有，只在 SDK 28000 的 `shared\d3dukmdt.h` 里（第 2058、2470 行）。SDK 段放在 WDK 段之前，两者的同名头取 SDK 28000 那份，与 WDK 头同版本。
- `INCLUDE` 不在 meson 的构建选项里，已配置的构建目录换头之后不会重新生成 `build.ninja`。`mesa/build.ps1` 把这次前插的目录表写进构建目录的 `rk-wdk-include.txt`，与目录里存的不同时运行一次 `meson setup --reconfigure`；日志打印 `== INCLUDE 前插 WDK 头：<目录…>`，写的是实际路径。
- 前端在 `src/panfrost/d3d12/d3d12_device.h` 开头核 `D3D12DDI_SUPPORTED_0118`，头文件更旧时报 `#error`，消息写明要用 WDK 10.0.28000 或更新的 `d3d12umddi.h`。
- 不定义 `D3D_UMD_INTERFACE_VERSION`。头文件按缺省值 `D3D_UMD_INTERFACE_VERSION_WDDM3_2` 展开 [SDK: shared/d3dukmdt.h:149-151]。
- `d3d12umddi.h` 以引号包含 `d3d10umddi.h` [SDK: um/d3d12umddi.h:21]。D3D12 目标不使用 mesa 自带的 `include/winddk`，避免两份 `d3d10umddi.h` 冲突。

### 版本资源

- 版本资源按 D3D 用户态驱动的写法：版本号取 mesa 版本的三段加 0，例如 `26.0.8.0`。
- 交叉构建档（ARM64、x86）与电脑上的 x64 原生档都编译版本资源（`src/panfrost/d3d12/meson.build` 的版本资源一段）。x64 原生档的 native file `mesa/cross/win-x64-clangcl.ini` 写了 `windres = llvm-rc`，meson 用 `llvm-rc` 编 `.rc`。native file 不写 `windres` 时，meson 退回 `rc.exe` 包装，把 clang-cl 的 `--target` 当成 `rc.exe` 的参数，报 `RC1106`（`src/gallium/targets/d3d10umd/meson.build` 的注释）。
- 三份实体都带 mesa 版本的版本资源；垫片 `rk3588gpu_umd12.dll` 的版本资源由组包时的 `umdfwd\build-umdfwd.ps1 -FileVersion` 盖成包版本（[组包](../../../install/package/build/design.md)）。

### `-D3d12` 档

- 在主档（PanVK 档）的 meson 参数上增加 `-Dpanfrost-d3d12=true`，并把 WDK 头前插进 `INCLUDE`。其余 meson 参数与主档逐字相同，`vulkan_panfrost.dll` 照编。
- 缺省构建目录 `build\d3d12-<arch>`，独立于主档的 `build\<arch>`，不给本开关时主档的构建参数与产物不变。
- 同一构建目录在带与不带 `-D3d12` 之间切换时，meson setup 因 `build.ninja` 已在而跳过，ninja 的 regenerate 只用 setup 时存的参数，选项翻不过来。`mesa\build.ps1` 读构建目录 `meson-info\intro-buildoptions.json` 里存的值，与本次要求不同时运行一次 `meson setup --reconfigure`：要 `true` 就带参数；不带开关而目录里存着 `true`，就显式传 `false` 翻回去，构建结果与从没给过 `-D3d12` 的目录相同。本机的 meson（1.12.x）的 `--reconfigure` 要构建目录与源码目录两个位置参数都给。
- 编译成功后，把 `rk3588gpu_umd12.dll`（有 `.pdb` 时一并）与 `source.txt` 复制到 `mesa\out\<时间>-d3d12\<arch>\`。`source.txt` 的格式与 `mesa\x4-panfrost.ps1` 写的相同：`src`、`head`、`dirty`、`arch`、`builddir` 五行，打包脚本按 `head` 与 `dirty` 两行核对三份实体是否同一提交。
- `-D3d12` 与 `-Gl`、`-D3d10umd` 不能同时给。
- ARM64 产物用于驱动包；x64 产物既用于电脑上的单测，也作为驱动包的 x64 实体；x86 产物作为驱动包的 x86 实体，由 32 位进程按 `UserModeDriverNameWow` 的第 4 项直接装载。

## D3D12 垫片

- 源码 `umdfwd/d3d12shim.c`，包含 `umdfwd/shimcore.h`，编译与链接由 `umdfwd/build-umdfwd.ps1` 的通用垫片路径完成（`-Kind d3d12`）。
- 只有一个导出：`HRESULT APIENTRY OpenAdapter12(D3D12DDIARG_OPENADAPTER *pOpenData)`。入参结构只声明为不透明类型，垫片不包含 WDK 头。原型必须写全，ARM64EC 视图调用 x64 实体的出口转换靠原型生成。
- 实体装载失败或缺少 `OpenAdapter12` 时，导出返回 `E_FAIL`（`0x80004005`），并按 `shimcore.h` 的规则写一行 `RKSHIM` 诊断。
- 电脑上演练装载：`shimcheck-x64.exe <垫片> -d3d12` 调用 `OpenAdapter12(NULL)`。实体对空参数返回 `E_INVALIDARG`（`0x80070057`），不经开关判定。演练据此区分"实体已装载并执行"与"垫片自身失败"（`E_FAIL`）。

## 驱动包与 INF

- `tools\build.ps1` 缺省打包：
  1. 取 ARM64、x64 与 x86 三份 mesa 产物（参数或 `mesa\out` 下最新的 `*-d3d12` 目录）。
  2. 调 `umdfwd\build-umdfwd.ps1` 的通用路径编垫片，垫片与 ARM64、x64 两份实体放进 `wddm\`；x86 实体原样复制进 `wddm\`，不经垫片。
  3. 四件缺一即停，`Fail` 写出缺的文件与来源参数；盖章的 INF 只改 `DriverVer`，D3D12 四行与两个第 4 项在仓库的 INF 里。
- 32 位进程读 `UserModeDriverNameWow`，直接装载同目录的 x86 实体，因此 x86 实体只需与 ARM64 实体导出同名，不经 ARM64X 垫片。
- `-WithD3d12` 保留为参数，给出时只写一行说明它已不再需要，不改包内容。
- 仓库的 `driver/rk3588gpu.inf` 直接写入 `[SourceDisksFiles]` 与 `[Gpu_CopyFiles]` 各四行、`UserModeDriverName` 与 `UserModeDriverNameWow` 的第 4 项；生成时按包内容核对四件各恰一次、两个注册行各 4 项、仍为 ASCII。原文见 [reference.md](reference.md#INF%20里的%20D3D12%20各行)。
- 同时把三个架构的 `d3d12probe.exe` 放进驱动包（ARM64 在包根、x64 与 x86 在 `probe-x64\` 与 `probe-x86\`）；缺了记 `missing`，不停止生成。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| D3D12 驱动注册为 `UserModeDriverName` 的第 4 项 | 当本项目只写 3 项时，运行时查询 D3D12 一项得到 `0xC000000D`，不装载任何用户态驱动。因此注册第 4 项 | D3D 用户态驱动的垫片增加导出 `OpenAdapter12` 而不写第 4 项 | 开发板实测，D3D12 一项返回 `0xC000000D`；`[SDK: shared/d3dkmthk.h:1830-1839]` |
| D3D12 驱动有自己的 ARM64X 垫片 | 当 x64 模拟进程装载纯 ARM64 映像时，装载失败。因此第 4 项写 ARM64X 垫片，x64 进程装载 x64 实体 | 第 4 项写纯 ARM64 DLL；D3D 垫片兼管 D3D12 | 见[转发 DLL 与多架构](../../../d3d-umd/loading/forwarder/README.md)的排障表 |
| 32 位进程按 `UserModeDriverNameWow` 的第 4 项直接装载 x86 实体，不经垫片 | 32 位进程只能装载 x86 映像，ARM64X 垫片没有 x86 视图；32 位进程读 `UserModeDriverNameWow`，在第 4 项写 x86 实体即可装载。D3D 用户态驱动的 x86 实体用同一做法 | 为 x86 另建一个垫片；不写第 4 项（D3D12 一项取不到，x86 实体不会被装载） | 开发板实测：`UserModeDriverNameWow` 原为 3 项，32 位进程读这个值并直接装载 x86 实体；`[SDK: shared/d3dkmthk.h:1830-1839]` |
| 缺省驱动包带 D3D12 四件，仓库 INF 直接写入四行与两个第 4 项 | D3D12 已缺省开放；仓库 INF 列出四件后，包必须带这四件，否则安装失败 [推断] | 只在 `-WithD3d12` 时带四件、打包时改写盖章的 INF（两套内容） | `tools\build.ps1` 的包内核对与 `driver\rk3588gpu.inf` |
| x64 实体与 ARM64 实体同时提供 | 通用垫片构建要求两份实体导出名逐条相同；x64 产物在电脑单测档已经编出 | 第一版只给 ARM64，ARM64EC 视图指向不存在的实体 | `umdfwd/build-umdfwd.ps1` 的输入核对 |
| 前端用 C 编写，WDK 头经 `INCLUDE` 引入 | 与 PanVK 一致；不把 WDK 头复制进 mesa 树 | C++ 前端；复制 WDK 头 | `mesa/build.ps1` 的 WDK 头一段 |
