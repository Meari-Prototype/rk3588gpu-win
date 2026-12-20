# 转发 DLL 的接口与工具

本文件写软件键、构建脚本的参数与检查项、核对工具的用法与输出。设计见 [design.md](design.md)。

## 软件键

| 值名 | 取值 | 谁写、什么时候读 | 依据 |
|---|---|---|---|
| `UserModeDriverName` | `REG_MULTI_SZ`（`0x00010000`），3 个相同的 `%13%\rk3588gpu_umd.dll` | INF 的 `AddReg` 每次安装重写；运行时开适配器时读 | `driver/rk3588gpu.inf` 的 `Gpu_Software_AddReg` |
| `UserModeDriverNameWow` | 同样三项，指向 `%13%\rk3588gpu_umd_x86.dll` | 同上；32 位进程开适配器时读 | 同上 |

- 没有 `NOCLOBBER`：装旧包会把两个值改回旧包的值。
- 三项内容相同，第 3 项供 D3D11 用；写法与系统自带厂商驱动相同。
- 名字里的 `%13%` 在安装时展开成 FileRepository 全路径。
- 注册值本身没有开关，也不改：垫片与实体的对应关系编在文件里，不受注册表影响。

## 构建脚本

`umdfwd/build-umdfwd.ps1` 由 `tools/build.ps1` 每次生成驱动包时调用，也可以单独运行。

### D3D 接口

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Umd <ARM64 版路径> -X64Umd <x64 版路径> [-FileVersion <a.b.c.d>] [-OutDir <目录>] [-WorkDir <目录>]
```

| 参数 | 必填 | 说明 |
|---|---|---|
| `-Arm64Umd` | 是 | ARM64 版驱动。必须是纯 ARM64 映像，不能是垫片 |
| `-X64Umd` | 是 | x64 版驱动。必须是纯 x64 映像，不能是 ARM64EC |
| `-FileVersion` | 否 | 垫片版本资源的版本号，四段十进制、每段不大于 65535。`tools\build.ps1` 传驱动包版本（与 INF 的 `DriverVer` 相同）；不传时取 ARM64 实体的 `FileVersion` |
| `-OutDir` | 否 | 给了就把三件按固定名复制进去，并复核哈希 |
| `-WorkDir` | 否 | 工作目录，缺省 `out\umdfwd\<yyyyMMdd-HHmmss>`；日志为其中的 `build-umdfwd.txt` |

缺省工作目录为 `out\umdfwd\<时间>\`。成功时最后几行是 `UMDFWD shim rk3588gpu_umd.dll sha256 <64 位十六进制> version <版本> …` 与两行 `UMDFWD arm64 …` / `UMDFWD x64 …`，`tools/build.ps1` 从中取哈希与版本写进 build-info。

### 通用接口

Vulkan、OpenGL、OpenCL、D3D12 与硬件编码 MFT 的垫片用同一脚本的通用参数，只是垫片源码、实体名与核对口径不同：

```
pwsh -NoProfile -File umdfwd\build-umdfwd.ps1 -Arm64Dll <ARM64 DLL> -X64Dll <x64 DLL> -OutputName <垫片文件名> -Arm64Target <ARM64 目标文件名> -X64Target <x64 目标文件名> -ShimSource <vkshim.c | wglshim.c | clshim.c | d3d12shim.c | mftshim.c> -Kind <vk | wgl | cl | d3d12 | mft> [-FileVersion <a.b.c.d>] [-OutDir <目录>] [-WorkDir <目录>]
```

| 参数 | 要求 |
|---|---|
| `-Arm64Dll`、`-X64Dll` | 输入实体的路径。两份导出名及顺序必须相同 |
| `-OutputName` | 只写垫片的文件名，不写目录 |
| `-Arm64Target`、`-X64Target` | 只写同目录目标的文件名。三个文件名必须不同 |
| `-ShimSource` | 垫片源码：Vulkan 用 `vkshim.c`，OpenGL 用 `wglshim.c`，OpenCL 用 `clshim.c`，D3D 用 `d3dshim.c`，D3D12 用 `d3d12shim.c`，硬件编码 MFT 用 `mftshim.c` |
| `-Kind` | 电脑演练调哪个导出：`vk` 协商接口版本，`wgl` 调 `DrvValidateVersion`，`cl` 调 `clGetExtensionFunctionAddress("clIcdGetPlatformIDsKHR")`，`d3d` 调 `D3DKMTCloseAdapter`，`d3d12` 调 `OpenAdapter12(NULL)`，`mft` 调 `DllGetClassObject`（空 CLSID） |
| `-FileVersion` | 可选。传了时取它，不传时取 ARM64 实体的 `FileVersion`。D3D12 与硬件编码 MFT 的垫片由 `tools\build.ps1` 构建，传驱动包版本；Vulkan、OpenGL 垫片由 `mesa\package.ps1` 构建，OpenCL 垫片由 `mesa\package-opencl.ps1` 构建，都不传，取 ARM64 实体的 `FileVersion` |
| `-RequiredExport` | 可选的必需导出名，多个名字用逗号分隔（`pwsh -File` 把它当作一个字符串传入）。D3D 接口固定检查 `OpenAdapter10`、`OpenAdapter10_2`，`OpenAdapter` 按实体可选；D3D12 检查 `OpenAdapter12`；MFT 检查 `DllGetClassObject`、`DllCanUnloadNow` |
| `-OutDir` | 可选。复制三个 DLL 并复核哈希 |
| `-WorkDir` | 可选。通用接口缺省目录带输出文件名后缀 |

日志保留 `UMDFWD` 前缀，兼容现有组包脚本。实体比垫片源码多一个导出时链接报 `LNK2001`，少一个导出时核对报错——导出面由链接器与核对双重保证。D3D 的 `OpenAdapter` 例外：垫片源码里一直有它的定义，实体导出它时 `.def` 才列它。

### 自动检查

任一项不通过，脚本以退出码 1 结束。

| 阶段 | 检查内容 |
|---|---|
| 输入 | ARM64 实体是纯 ARM64 映像；x64 实体是纯 x64 映像。两份导出名逐条相同且不含转发项；含 `OpenAdapter10` 与 `OpenAdapter10_2` |
| 版本 | 传了 `-FileVersion` 时取它（`tools\build.ps1` 对 D3D 与 D3D12 传驱动包版本），格式不对即失败；不传时取 ARM64 实体的 `FileVersion`，x64 实体与它不同只警告 |
| 产物 | `dumpbin /headers` 显示 `(ARM64X)`；原生视图导入只有 `KERNEL32.dll`；两个视图的导出名与实体逐个相同、导出全部本模块实现、导入只有系统 DLL（`__os_arm64x_dispatch_*` 也落在 kernel32）；垫片的 `FileVersion` 等于上一行定下的版本号 |
| 装载演练 | 纯 x64 垫片与 x64 实体同放 `pctest\`，`shimcheck` 用标志 0 装载并调用一个导出：同目录实体被垫片装进进程。D3D 另用 `fwdcheck-x64 -shim` 核"导出全在本模块、没有转发项" |
| 负例 | 把实体挪走再运行一次：调用返回失败值、进程不崩溃、DBWIN 捕到 `RKSHIM` 诊断行（含实体全路径与 `GetLastError 126`），运行完放回并复核哈希 |

两个视图各自的核对靠 `peview.ps1`：ARM64X 的 EC 视图机器类型、导出目录、导入目录都由 ARM64X 动态重定位换出来，`dumpbin` 只读得到原生视图。电脑演练用纯 x64 垫片（同一份源码、同一套实体名规则），因为 ARM64X 文件只在 ARM64 Windows 上装得进（x64 主机报 193）。

两份 D3D 用户态驱动来自不同 mesa 提交时，脚本只输出警告。通用接口也从目标旁的 `source.txt` 读取提交信息；没有该文件时记为未知。

### D3D9 可选导出

`OpenAdapter` 按两份实体的实际导出处理。

1. 两份都导出时，垫片的两个视图都导出它，转调到实体。50 个导出时的 `peview` 行：

   ```
     peview native: machine=arm64 exports=50 implemented_here=50 imports=KERNEL32.dll: yes
     peview ec: machine=x64 exports=50 implemented_here=50 imports=KERNEL32.dll: yes
   ```

2. 两份都不导出时，两个视图都不导出它。输出原文：

   ```
   OpenAdapter not exported by the UMD: D3D9 entry not shimmed
   ```

3. 只有一份导出时，脚本以退出码 1 结束。缺少 x64 实体时输出：

   ```
   UMDFWD FAILED: OpenAdapter export mismatch: x64 UMD <x64 路径> does not export OpenAdapter
   ```

   缺少 ARM64 实体时输出：

   ```
   UMDFWD FAILED: OpenAdapter export mismatch: ARM64 UMD <ARM64 路径> does not export OpenAdapter
   ```

## 垫片的诊断行

装实体失败时垫片往 `OutputDebugStringA` 写一行英文：

```
RKSHIM <垫片注册名> view <arm64|arm64ec|x64>: <操作> failed for <实体全路径>, GetLastError <码>
```

| 操作的取值 | 含义 |
|---|---|
| `LoadLibraryExW(entity, LOAD_WITH_ALTERED_SEARCH_PATH)` | 同目录实体打不开，`126` = `ERROR_MOD_NOT_FOUND` |
| `GetModuleFileNameW(shim)` | 取不到垫片自身路径 |
| `entity name does not fit next to the shim` | 自身路径太长，实体名放不进同一个缓冲区 |
| `GetProcAddress(<名字>) first of <N> missing exports` | 实体少导出，`127` = `ERROR_PROC_NOT_FOUND` |

- 一行一条，每进程每原因至多一条；调试器与 DebugView 可见，经 ssh 抓控制台不会带上它。
- 开发板上采集这一行用 `shimcheck-<arch>.exe`：它带一个 DBWIN 读取线程，把捕到的行以 `SHIMCHECK-DBG ` 前缀输出。

## fwdcheck

用法：`fwdcheck-<arch>.exe <rk3588gpu_umd.dll 的完整路径> [-plain] [-shim]`。

- 照运行时的标志 `LOAD_WITH_ALTERED_SEARCH_PATH` 装载 DLL，逐个名字 `GetProcAddress`，看落进哪个模块。不调用驱动函数。
- `-plain` 改用标志 0 作对照。垫片在标志 0 下也能解析，因为导出不再是转发项。
- `-shim` 判据换成垫片口径：导出一个都不许是转发项，每个名字都要解析到本文件里。

| 输出行 | 含义 |
|---|---|
| `FWDCHECK-PROC build=<arm64\|x64> process_machine=0x…. native_machine=0x….` | 工具自身的架构与宿主机的原生架构 |
| `FWDCHECK-LOAD path="…" flags=0x8 load=ok module_machine=0x…. exports=<N>` | 装载成功，`module_machine` 是本进程看到的文件头 machine |
| `FWDCHECK-LOAD … load=err=<码>` | 装载失败，码是 `GetLastError` |
| `FWDCHECK-EXPORT <名字> fwd=<转发串或 -> resolved=<模块文件名> machine=0x….` | 该名字解析到的模块；垫片的 `fwd` 全为 `-` |
| `FWDCHECK-TARGET path="…" machine=0x…. same_dir=<0\|1>` | 解析目标的全路径，`same_dir` 表示与本 DLL 同目录 |
| `FWDCHECK-SUMMARY names=<N> forwarded=<F> resolved=<R> failed=<X> targets=<T> same_dir=<0\|1>` | 汇总 |
| `FWDCHECK-SHIM forwarded=<F> resolved_in_self=<0\|1>` | 只在 `-shim` 时出现 |
| `RESULT pass\|fail` | 末行 |

退出码：0 = 通过，1 = 失败，2 = 用法错误。

电脑上垫片的正常结果（纯 x64 版，`pctest\` 里放 x64 实体）：

```
FWDCHECK-SUMMARY names=49 forwarded=0 resolved=49 failed=0 targets=1 same_dir=1
FWDCHECK-SHIM forwarded=0 resolved_in_self=1
RESULT pass
```

## shimcheck

用法：`shimcheck-<arch>.exe <垫片或注册名的路径> -vk | -wgl | -d3d | -cl | -d3d12 | -mft`。

- 路径可以是绝对或相对路径，分隔符可以是反斜杠或正斜杠，最长 519 个字符。垫片目录与基名取自装载后 `GetModuleFileNameW` 给出的全路径；参数不以 `.dll` 结尾或超长时，输出一行 `SHIMCHECK-LOAD path error` 并以 `RESULT fail` 结束。
- 用标志 0 装载（系统加载器与系统 `opengl32` 的方式；D3D 也用这种方式作对照），调一个已知安全的导出触发垫片的第一次调用初始化，再核对同目录实体是否已被装进本进程。
- `-d3d` 调 `D3DKMTCloseAdapter`，入参里的 `hAdapter` 填 0（无效句柄）：实体返回 `STATUS_SUCCESS`，垫片自己没装到实体时返回 `0xC0000001`；"不是这个值"就说明转调到了实体。`-vk` 调 `vk_icdNegotiateLoaderICDInterfaceVersion(5)`，期望返回 0；`-wgl` 调 `DrvValidateVersion(2)`，期望非 0；`-cl` 调 `clGetExtensionFunctionAddress("clIcdGetPlatformIDsKHR")`，期望非 NULL；`-d3d12` 调 `OpenAdapter12(NULL)`，期望 `0x80070057`；`-mft` 调 `DllGetClassObject(&GUID_NULL, &IID_IClassFactory, &ppv)`，期望 `0x80040111`（`CLASS_E_CLASSNOTAVAILABLE`）且 `ppv` 为 `NULL`；垫片没有装载到实体时返回 `0x8000FFFF`（`E_UNEXPECTED`）。
- 实体名按本工具的架构推导：x64 找 `*_x64.dll`，ARM64 找 `*_arm64.dll`。

| 输出行 | 含义 |
|---|---|
| `SHIMCHECK-PROC build=<arm64\|x64> entity=<实体名>` | 工具架构与它要找的实体名 |
| `SHIMCHECK-LOAD path="…" flags=0x0 load=ok machine=0x…. exports=<N>` | 装载结果 |
| `SHIMCHECK-CALL D3DKMTCloseAdapter(hAdapter=0) ret=0x…… ok\|bad` | 调用结果与判定 |
| `SHIMCHECK-ENTITY path="…" loaded=<0\|1> machine=0x…. same_dir=<0\|1>` | 实体在不在本进程、在哪 |
| `SHIMCHECK-DBG <垫片诊断行的原文>` | 捕到的 `RKSHIM` 行 |
| `RESULT pass\|fail` | 末行；退出码 0 / 1 |

## peview.ps1

用法：`pwsh -NoProfile -File umdfwd\peview.ps1 [-Quiet] -Path <文件>`。多个文件用分号分隔。

- 自己按装载配置里的动态重定位把 ARM64X 映像铺成两个视图，输出 `FILE`、`VIEW`、`EXPORT` 三类行。`-Quiet` 不输出 `EXPORT` 行。
- `VIEW <native|ec> machine=… arm64x=… chpe=… exports=<N> forwarded=<M> targets=<模块,…> imports=<DLL,…>`：垫片的 `forwarded` 恒为 0、`targets` 为 `-`，`imports` 只有 `KERNEL32.dll`。
- 垫片的正常输出：`VIEW native machine=arm64 … forwarded=0 imports=KERNEL32.dll` 与 `VIEW ec machine=x64 … forwarded=0 imports=KERNEL32.dll`，`exports` 与实体导出名总数相同。
- x86 PE32 与 ARM64、x64 PE32+ 文件输出一个 `native` 视图。电脑和开发板上都能运行，只读。

## umd-mods.ps1

用法：`pwsh -NoProfile -File <路径>\umd-mods.ps1 [-Name 'dwm;msedge'] [-All]`。开发板上只读。

| 输出行 | 含义 |
|---|---|
| `REGISTERED <路径>` | 当前注册的 UMD 全路径，即 `UserModeDriverName` 的第 1 项 |
| `UMDMODS <进程名> pid=<进程号> s<会话> exe=<架构> umd_files=<数量> names=<文件名,…>` | 该进程装了哪几件本驱动 |
| `  MOD <文件名> <全路径>` | 每一件的全路径 |
| `UMDMODS … modules=unreadable` | 读不了该进程的模块表 |

- `-Name` 里的进程没装本驱动时也输出一行，`umd_files=0`。不给 `-Name` 时只列装了的进程，加 `-All` 才列全部。
- 判读：dwm 与 WDDM 宿主进程应是 `umd_files=2`，两件都在 `REGISTERED` 目录；实体路径不在那个目录，说明进程还在用旧驱动包的文件。
- 驱动包的 `umdfwd\` 与开发板的 `C:\rock5t\tmp\` 各有一份。
