---
id: D3D-LOAD-FWD
title: 转发 DLL 与多架构
paths:
  - umdfwd/d3dshim.c
  - umdfwd/shimcore.h
  - umdfwd/build-umdfwd.ps1
  - umdfwd/rk3588gpu_umd.rc
  - umdfwd/forwarder.rc
  - umdfwd/fwdcheck.c
  - umdfwd/shimcheck.c
  - umdfwd/peview.ps1
  - umdfwd/umd-mods.ps1
  - mesa:src/gallium/targets/d3d10umd/d3d10.def.in
  - mesa:src/gallium/targets/d3d10umd/rk3588gpu_umd.rc.in
  - mesa:src/gallium/targets/d3d10umd/meson.build
  - mesa:src/gallium/targets/d3d10umd/d3d10_gdi.c
  - mesa:src/gallium/targets/d3d10umd/d3d10_panfrost.c
  - driver/rk3588gpu.inf
---
# 转发 DLL 与多架构

D3D 运行时按 GPU 软件键装载的用户态驱动是一个 ARM64X 垫片 DLL：它按调用进程的架构，在自己所在目录按全路径装载 ARM64 版或 x64 版 D3D 用户态驱动，再把全部导出转调过去。32 位进程不经它，运行时按另一个软件键直接装载 x86 版。目录名仍叫 `forwarder`，D3D 的这份在纯转发时代定下这个结构，现在用同一种垫片做法。

同一份垫片代码（`shimcore.h`）也用于 Vulkan、OpenGL、OpenCL 与 D3D12 的注册名（D3D12 的注册名是 `rk3588gpu_umd12.dll`，源码 `umdfwd/d3d12shim.c`）；那四套的注册、打包与测试分别见[图形接口注册迁移](../../../install/package/api-registration/README.md)、[OpenGL 加载方式](../../../opengl/loading/README.md)、[OpenCL 多架构](../../../compute/opencl-reg/multi-arch/README.md)与[D3D12 构建与装载](../../../d3d12/loading/build-load/README.md)。

## 职责

- 负责：按进程架构选择并装载实体、转发全部导出、给出驱动版本、在装载失败时写诊断行。
- 不负责：哪些进程能用本驱动，归[拒绝名单](../allowlist/README.md)；驱动报哪个接口版本，归[设备创建与功能等级](../device-creation/README.md)。

| 项 | 做什么 | 代码 |
|---|---|---|
| 按架构分派 | 原生 ARM64 进程的调用进 ARM64 版驱动，x64 模拟进程的调用进 x64 版驱动 | `umdfwd/shimcore.h` 的 `RK_ENTITY_W`、`RK_FWD_ARM64`、`RK_FWD_X64` 与 `rk_ensure` |
| 提供一个注册名 | 两个软件键里只有 `UserModeDriverName` 指向本 DLL，架构差异对运行时与 INF 不可见 | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` |
| 导出表与实体相同 | 49 个名字逐条由垫片自己实现（实体带 D3D9 时 50 个）：`OpenAdapter10`、`OpenAdapter10_2`、47 个 `D3DKMT*` | `umdfwd/d3dshim.c` 的各导出函数 |
| 按自己目录装载实体 | 第一次被调用时取自身全路径、换文件名，`LoadLibraryExW(全路径, LOAD_WITH_ALTERED_SEARCH_PATH)` 装载 | `umdfwd/shimcore.h` 的 `rk_load_entity` |
| 给出驱动版本 | 垫片的版本资源：`tools\build.ps1` 传 `-FileVersion` 时取驱动包版本（与 INF 的 `DriverVer` 相同），不传时取 ARM64 实体的 `FileVersion`。DXGI 的 `UMDVersion` 读它 | `umdfwd/build-umdfwd.ps1` 的 `-FileVersion`；`umdfwd/rk3588gpu_umd.rc` |
| 失败可诊断 | 装不到实体时各导出返回本接口的失败值，并写一行英文到 `OutputDebugStringA` | `umdfwd/shimcore.h` 的 `rk_fail`；`umdfwd/d3dshim.c` 的失败返回 |

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| 垫片与全路径装载 | `D3D-LOAD-FWD-SHIM` | 按视图定实体名，第一次调用时从垫片所在目录装载实体，逐个解析导出，失败写诊断并返回本接口的失败值 | `umdfwd/shimcore.h` 的 `rk_ensure`、`rk_load_entity`、`rk_proc`、`rk_fail`；`umdfwd/d3dshim.c` 的各导出函数 |
| 构建、导出表与版本资源 | `D3D-LOAD-FWD-BUILD` | 从实体导出名生成 .def，编两个视图，链接 ARM64X，核对产物与版本，给出固定文件名 | `umdfwd/build-umdfwd.ps1` 的 `Write-Def`、`Invoke-Vc` |
| 导出与装载核对 | `D3D-LOAD-FWD-CHECK` | 按运行时的方式装载并逐名字解析，判导出是否落在本模块；调一个不创建对象的导出，核对实体已装进进程 | `umdfwd/fwdcheck.c`、`umdfwd/shimcheck.c` |
| PE 视图与进程模块 | `D3D-LOAD-FWD-VIEW` | 静态列出 ARM64X 两个视图的 machine、导出、导入；列出进程加载的驱动文件 | `umdfwd/peview.ps1`、`umdfwd/umd-mods.ps1` |

## 三种架构

| 进程 | 读的软件键 | 运行时装载的文件 | 实际执行代码的驱动 | 依据 |
|---|---|---|---|---|
| 原生 ARM64：dwm、WUDFHost、Edge | `UserModeDriverName` | `rk3588gpu_umd.dll` 的原生视图 | `rk3588gpu_umd_arm64.dll` | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`；`umdfwd/shimcore.h` 的 `rk_shim_entity_name` |
| x64 模拟 | `UserModeDriverName`：64 位进程，不读 `Wow` 值 | 同一个 `rk3588gpu_umd.dll` 的 ARM64EC 视图 | `rk3588gpu_umd_x64.dll` | 同上 |
| 32 位 x86（WoW64） | `UserModeDriverNameWow` | `rk3588gpu_umd_x86.dll`，不经垫片 | `rk3588gpu_umd_x86.dll` | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg`；`mesa/README.md` |

- 原生与 x64 模拟进程各装两件：垫片加它自己架构的那份驱动。dwm 装 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_arm64.dll`；x64 模拟进程装 `rk3588gpu_umd.dll` 与 `rk3588gpu_umd_x64.dll`。开发板实测：`umd-mods.ps1` 列出的 dwm 是这两件，路径都在当前驱动库目录。
- 32 位进程只装 `rk3588gpu_umd_x86.dll` 一件，载入方式不改：INF 的 `UserModeDriverNameWow` 直接指它。
- 实体在第一次调用垫片导出时才装，不在装载时装：垫片没有 `DllMain`（`/NOENTRY`），装实体的代码运行在调用线程的 `InitOnceExecuteOnce` 回调里。

## 包里的文件名与改名规则

| 来源 | 包里的名字 | 谁改的名 |
|---|---|---|
| `umdfwd/build-umdfwd.ps1` 现编 | `rk3588gpu_umd.dll`（ARM64X 垫片） | 链接时 `/out` 直接给这个名字 |
| mesa 的 ARM64 产物 `rk3588gpu_umd.dll` | `rk3588gpu_umd_arm64.dll` | 打包时按固定名复制 |
| mesa 的 x64 产物 `rk3588gpu_umd_x64.dll` | `rk3588gpu_umd_x64.dll`（不改名） | — |
| mesa 的 x86 产物 `rk3588gpu_umd_x86.dll` | `rk3588gpu_umd_x86.dll`（不改名） | — |

- mesa 的产物本来叫 `libgallium_d3d10.dll`。构建脚本按架构把它复制成 `rk3588gpu_umd.dll`（ARM64）、`rk3588gpu_umd_x64.dll`、`rk3588gpu_umd_x86.dll`；打包时 ARM64 那份再改成 `rk3588gpu_umd_arm64.dll`（`mesa/build.ps1`、`mesa/x4-panfrost.ps1`）。
- 四件都进驱动包的 `wddm\`，INF 装进 `%13%`，即驱动库的同一个 FileRepository 目录（`driver/rk3588gpu.inf` 的 `Gpu_CopyFiles`、`tools/build.ps1`）。
- 拒绝名单 `rk_umd_deny.txt` 也在同一目录，由各份驱动按自身路径读。名单的格式与规则见[拒绝名单](../allowlist/README.md)。
- 开发板上核对用的 `fwdcheck-arm64.exe`、`fwdcheck-x64.exe`、`shimcheck-arm64.exe`、`shimcheck-x64.exe`、`peview.ps1`、`umd-mods.ps1` 放在包根的 `umdfwd\`，INF 不装它们。

## 边界

| 不管什么 | 归谁 |
|---|---|
| 哪些进程能用这份驱动、名单文件写什么 | [拒绝名单](../allowlist/README.md) |
| 驱动报哪个接口版本与功能等级、建设备时向 panfrost 要什么 | [设备创建与功能等级](../device-creation/README.md) |
| 被装载的驱动做什么 | 本大模块其余中模块 |
| 驱动包怎样生成、装到 `%13%`、签名 | [驱动包](../../../install/package/README.md) |
| 运行时怎样找到并装载 UMD 的完整规则 | [platform.md](platform.md) |
| 装包原地升级后长寿命进程怎样换到新目录的实体 | [用户态驱动按目录载入](../../../install/hot-update/umd-reload/README.md) |
| Vulkan、OpenGL、OpenCL 三个注册名 | [图形接口注册迁移](../../../install/package/api-registration/README.md) |

## 构建入口

`umdfwd/build-umdfwd.ps1` 由 `tools/build.ps1` 每次生成驱动包时调用，也可以单独运行：

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Umd <ARM64 版路径> -X64Umd <x64 版路径> [-OutDir <目录>] [-WorkDir <目录>]
```

参数、检查项与通用接口（Vulkan / OpenGL / OpenCL / D3D12 四套用 `-Kind` 与 `-ShimSource` 选垫片源码）见 [reference.md](reference.md#构建脚本)。

## 代码位置

| 层 | 文件与函数 |
|---|---|
| 垫片源码 | `umdfwd/d3dshim.c`：49 个导出的原型与转调；`umdfwd/shimcore.h`：`rk_ensure`、`rk_init`、`rk_load_entity`、`rk_proc`、`rk_fail` |
| 构建脚本 | `umdfwd/build-umdfwd.ps1`：`Write-Def`、`Invoke-Vc`、输入核对、产物核对与电脑上演练装载 |
| 版本资源 | `umdfwd/rk3588gpu_umd.rc`；通用版本资源 `umdfwd/forwarder.rc` |
| 核对工具 | `umdfwd/fwdcheck.c`、`umdfwd/shimcheck.c`、`umdfwd/peview.ps1`、`umdfwd/umd-mods.ps1` |
| 导出表 | `mesa/src/mesa-26.0.8/src/gallium/targets/d3d10umd/d3d10.def.in` |
| 版本资源模板 | `mesa/src/mesa-26.0.8/src/gallium/targets/d3d10umd/rk3588gpu_umd.rc.in` |
| 目标 DLL 的编译单元 | `mesa/src/mesa-26.0.8/src/gallium/targets/d3d10umd/meson.build`、`d3d10_gdi.c`、`d3d10_panfrost.c` |
| 注册值 | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` |

## 依赖与被依赖

- 依赖：D3D 运行时的装载方式；Windows 加载器对 ARM64X 动态重定位与全路径装载的支持；两份真驱动导出名逐条相同。
- 被依赖：所有用本 GPU 的 D3D10/11 进程，包括 dwm；[驱动热更新](../../../install/hot-update/README.md)要求它在原地升级后按自己目录取实体。

## 排障

| 现象 | 原因 | 怎么查 | 处理 |
|---|---|---|---|
| x64 程序的 `APPSEL-UMDLOAD … load=err=193`（`ERROR_BAD_EXE_FORMAT`） | 注册值指向的是纯 ARM64 驱动，不是 ARM64X 垫片 | `APPSEL-UMDFILE` 的 `machine=arm64`；`umd-mods.ps1` 的 `REGISTERED`；用 `peview.ps1` 看包里 `rk3588gpu_umd.dll` 的 `arm64x=` | 装带垫片的包，然后重启 |
| 调试输出有 `RKSHIM rk3588gpu_umd view …: LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH) failed for <实体全路径>, GetLastError 126`，D3D 退回 WARP | 实体没跟垫片在同一目录 | 照诊断行给的全路径查文件在不在；`peview.ps1` 看注册名的导出数 | 四件放进同一个 `%13%` 目录；单件拷贝的安装脚本要另带实体 |
| `SHIMCHECK-ENTITY … loaded=0 same_dir=0` | 同上，垫片没装到同目录实体 | `shimcheck-<arch>.exe <注册名> -d3d`，看 `SHIMCHECK-CALL` 的返回值是不是 `0xC0000001` | 同上 |
| 换了驱动包，dwm 与 WDDM 宿主进程仍装旧目录的实体 | 实体按全路径装，进程里已有的旧件留到进程结束；垫片自己不会卸载它 | `umd-mods.ps1 -Name 'dwm;WUDFHost'`，`MOD` 的路径不在 `REGISTERED` 目录 | 重启开发板；设备重建后会在新目录再装一份 |
| 构建报 `is not a plain ARM64 image` 或 `is not a plain x64 image` | `-Arm64Umd` 给成了垫片或 ARM64EC 映像，`-X64Umd` 给成了 ARM64EC 映像 | 报错原文带 machine、`arm64x`、`chpe` 三个值 | 换成 mesa 编出来的那份 |
| 构建报 `export names differ` | 两份驱动不是同一个 mesa 提交编的 | 报错里列出两份的导出数与名字 | 用同一个提交重编两份 |
| 链接报 `LNK2001: unresolved external symbol <名字>` | 实体的导出里有垫片源码没有写的名字 | 链接日志里缺的符号名 | 在 `umdfwd/d3dshim.c` 里按原型补这个导出 |
| 32 位程序没有用上本 GPU，退回 WARP | `UserModeDriverNameWow` 指向的 x86 驱动不存在，或指向了装不进的 ARM64X 文件 | `resident-recover.ps1 -Mode status` 的 `UserModeDriverNameWow` 一行；`umd-mods.ps1` 里该进程的 `exe=x86` 与 `umd_files` | 装四件式的包，重启 |
| 32 位程序编着色器时偶发 `CRASH: exception 0xc0000005`，位置在 `rk3588gpu_umd_x86.dll` 内，x64、ARM64 版不出现 | mesa 公共代码 `src/util/hash_table.c` 的 32 位专用路径：`hash_table_u64` 的键另行分配，释放表时由析构回调遍历条目数组逐个释放。表扩容后新分配的条目数组比析构回调先被释放，回调读写已释放的内存；堆把那一页收回时才访问违例，表现为偶发。64 位构建没有这个析构回调 | 用同一提交的 `libgallium_d3d10.pdb` 解转储：栈顶是 `_mesa_hash_table_u64_delete_keys` 内联的 `_mesa_hash_table_clear`，往下是 `ralloc_free` ← `bi_compile_variant` ← `panfrost_shader_compile` | 用含本项修复的 mesa 重编 x86 驱动：32 位表的条目数组挂在比析构回调先建的子 context 下，写法见 [design.md](design.md#x86%20版走的%2032%20位专用代码) |

## 本目录的文件

- [design.md](design.md)：为什么从纯转发改成垫片、导出表怎样生成、失败时返回什么值、x86 版走的 mesa 32 位专用代码。
- [reference.md](reference.md)：软件键、构建脚本参数与检查项、三个核对工具的用法与输出行、退出码。
- [platform.md](platform.md)：D3D 运行时的装载标志、加载器对全路径与同名模块的规则、各架构读哪个软件键。
- [testing.md](testing.md)：电脑上的检查、开发板上的判据与验证记录。
