# 插件与编译运行时的外部规则

上级：[离线编译插件](README.md)。本文件写插件 DDI 的外部规则与原文、参考资料的本机路径、"参考待补"三条的现状，以及跨机编译时必须相同的取值。本项目的做法见 [design.md](design.md)。

## 依据资料

| 资料 | 位置 | 用途 |
|---|---|---|
| Advanced Shader Delivery 的插件规范 | `ext-src\DirectX-Specs\d3d\ShaderCompilerPlugin.md`（135,514 字节） | 插件 DDI 的设计与逐条规则 |
| 插件 DDI 的正式头 | `%RK3588GPU_NUGET_ROOT%\Microsoft.Windows.WDK.ARM64.10.0.28000.2526\c\Include\10.0.28000.0\um\d3d12compilerddi.h`（17,805 字节） | 结构、原型、版本宏与成员次序 |
| 用户态 DDI 头（`0114`、`0118` 两节与表类型 30） | 同一包内的 `um\d3d12umddi.h` | 着色器缓存的 `0114`、`0118` 版类型 |
| 编译缓存的应用侧接口 | `ext-src\DirectX-Specs\d3d\ShaderCache.md` | 缓存会话与值的语义 |

- 构建用的头是 WDK 10.0.28000.2526 的 `um` 目录，`mesa\build.ps1` 的 `-D3d12` 档把它前插到 `INCLUDE`。`d3d12compilerddi.h` 直接包含 `d3d12umddi.h`，两张表与入参因此直接取正式头。
- 规范与正式头有出入时按正式头。已核对的出入：编译器版本的查询，规范里叫 `PFND3D12DDI_COMPILER_GET_COMPILER_VERSION`，正式头里叫 `PFND3D12DDI_COMPILER_ENUMERATE_ADAPTER_FAMILY_COMPILER_VERSION`，成员名是 `pfnGetEnumerateAdapterFamilyCompilerVersion` [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:988]、[SDK: um/d3d12compilerddi.h:157]、[SDK: um/d3d12compilerddi.h:191]；ABI 版本的查询同样多出 `ENUMERATE_ADAPTER_FAMILY`，规范里叫 `PFND3D12DDI_COMPILER_GET_ADAPTER_FAMILY_ABI_VERSIONS`，正式头里叫 `PFND3D12DDI_COMPILER_ENUMERATE_ADAPTER_FAMILY_ABI_VERSIONS`，成员名是 `pfnEnumerateAdapterFamilyABIVersions` [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:935]、[SDK: um/d3d12compilerddi.h:150]、[SDK: um/d3d12compilerddi.h:190]。两项的入参、返回类型与成员位置都与规范一致，差别仅在名字。值类型标志的 `enum` 标签与 `typedef` 名不同（见 [reference.md](reference.md) 的"头文件的 C 兼容处理"）。

## 规则

判定一列的取值：`原文` 为资料直接写明；`推断` 为由结构与几处原文推出，结论一列写出推断链；`查不到` 写明查过的位置与搜过的词。

| 要点 | 结论 | 依据 | 判定 |
|---|---|---|---|
| 插件必须能在没有适配器的机器上工作 | "Compiler plugins must be usable without a hardware adapter present to support cloud compilation"；"it must not require being installed or having an adapter present" | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:298-301] | `原文` |
| 插件版本的拼法 | 四段 16 位数打包进一个 `UINT64`：`PLUGIN_INTERFACE_VERSION = (MAJOR << 16) \| MINOR`，`PLUGIN_DDI_VERSION = ((UINT64)PLUGIN_INTERFACE_VERSION << 32) \| (BUILD << 16 \| REVISION)` | 正式头的宏同形：接口版本取 `D3D12DDI_MAJOR_VERSION`（12）与 0，`0002` 的构建号是 2，因此取值 `0x000c000000020000` [SDK: um/d3d12compilerddi.h:22-34] | `原文` |
| 每个插件 DDI 版本对应一个用户态 DDI 版本 | "Each Compiler DDI version has exactly one usermode DDI version associated with it at design time"；选定版本时由编译运行时一并给出 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:318-324]、[参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:539] | `原文` |
| 导出名 | IHV "export this from plugin DLLs as \"D3D12OpenCompilerDDI\"" | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:476] | `原文` |
| 版本查询的两步 | 先以 `*puEntries` 为 0、数组为空取个数；再以数组取值 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:555-559] | `原文` |
| 适配器族 | 族以字符串标识，"a grouping of adapters that can share precompiled shaders"；族名区是 128 个 `WCHAR` | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:330-332]、[SDK: um/d3d12compilerddi.h:125-132] | `原文` |
| 编译器版本 | 族内一个四段版本号 `Major.Minor.Build.Revision`，每段 16 位 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:336] | `原文` |
| ABI 版本 | 编译产物的接口版本；驱动报告支持的范围，插件报告能编出的版本，两边对上才可用 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:342-346] | `原文` |
| ABI 版本的保留值与起点 | "ABIVersion 0x0 and UINT64_MAX(0xffffffffffffffffui64) are reserved and must not be returned"；初始版本是 1 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:982] | `原文` |
| ABI 版本枚举的五条 | 族不存在返回 `DXGI_ERROR_NOT_FOUND` 且计数写 0；计数指针为空返回 `E_INVALIDARG`；数组为空时写个数并返回 `S_OK`；最新的在 `[0]`，容量不够返回 `DXGI_ERROR_MORE_DATA` 并尽可能多写；容量足够时写全并置计数 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:974-986] | `原文` |
| 能力查询的类型名单 | `SHADER`、`D3D12_OPTIONS`、`OPTIONS_*`、`SHADER_MODEL_6_8_OPTIONS_0110`、`0011_SHADER_MODELS`、`0081_3DPIPELINESUPPORT1`；回答要与同族的适配器驱动一致 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:883-892] | `原文` |
| 一次编译可以存多份值 | "Multiple values may be stored per compile"；版本一类的信息放元数据，避免目标代码因此比较失败 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:360]、[参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1659] | `原文` |
| 交键的次数 | "The driver must call ... SET_OBJECT_VALUE_KEYS_CB once before returning" | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1663] | `原文` |
| 编译运行时与命令行工具由微软提供 | "Microsoft makes the compiler API and command line tool available"；插件也直接提交给编译服务 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:287-288] | `原文` |
| 调用方的实现 | 编译运行时把 API 侧的状态对象描述校验、翻译成 DDI 参数后调插件，插件分解、编译并经回调存值，最后交值组 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:373-375] | `原文` |
| `0001` 与 `0002` 的差别 | `0002` 改了加状态对象两个入口的入参并去掉重复结构 | [SDK: um/d3d12compilerddi.h:28-34] | `原文` |
| 运行时怎样选版本 | "The runtime typically picks the latest version supported by both the plugin and the compiler runtime" | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:571] | `原文` |
| 编译器对象与插件对象谁先拆 | 资料只写取回的函数据此表有效到销毁，没有写两者的次序 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:511-519]；搜过 `lifetime`、`destroy order` | `查不到` |
| 插件 DDI 的线程约束 | 查不到。规范与正式头都没有写插件入口能否并发调用 | 搜过 `thread`、`concurrent`、`synchron` | `查不到` |
| 状态对象在本驱动上能否回答 | 本驱动没有光线追踪与工作图，规范允许 IHV 按自己的支持范围项目；求大小返回 0、编译返回 `E_NOTIMPL` 后调用方按不支持处理 | [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:1665-1710] | `推断` |

对实现的含义：

- 打开插件不建 GPU 环境，编译设备到第一次需要时才建，插件对象销毁时拆。这样在没有适配器的编译机上也能打开插件、回答问题。
- 只报告正式头里有的一版；表结构与入参按正式头，不按规范里的旧写法。
- 能力回答与用户态驱动共用同一组函数：能力、格式与多重采样都走 `d3d12_caps_get`、`d3d12_format_check_support` 与 `d3d12_format_check_multisample_quality_levels`，回答的字节因此与驱动一致。

## 跨机编译时必须相同的取值

- `RK_VK_GS`：内部设备是否启用几何着色器由这个环境变量的开关决定，缺省启用，取值为 `"0"` 时关闭。编译设备与用户态驱动都经 `panvk_d3d12_internal_logical_device_create` 取同一份特性交集，两个进程的取值不同时，同一份输入编出的顶点段字节可能不同。因此插件与用户态驱动必须在取值相同的两台机器（或同一台机器）上运行。
- 能力回答随进程开关变化：能力查询按建立编译设备时读下的开关快照回答，同一份输入在两台机器上回答不同时，编出的对象也可能不同。跨机编译时两台机器的开关取值必须一致。
- 去掉这两项差异之后，编译出的二进制只由离线传输的常量、DXIL 输入与变体号决定，同一产品号的芯片共用一份。

## 共用前端代码的日志

插件的入口与编译设备都调用与用户态驱动同一份前端代码，这部分代码经 `d3d12_log.c` 写 `C:\rock5t\tmp\d3d12umd-<进程号>.log`。编译机上通常没有这个目录，文件打不开时关键行与错误行退回 `OutputDebugStringA`，详细行丢弃。插件自身的原因行另写 `%TEMP%\d3d12plugin-<进程号>.log`，见 [reference.md](reference.md)。

## 参考待补三条的现状

| 条 | 现状 |
|---|---|
| 1. 编译插件 DDI 的正式头 | 已满足。正式头在 WDK 10.0.28000.2526 的 `c\Include\10.0.28000.0\um\d3d12compilerddi.h`，含五项入口表、两张函数表、缓存回调表、编译入参与两个状态对象入口。本驱动的两张表按它核对过成员次序与关键偏移，编译期断言见 `d3d12_plugin_ddi.h` |
| 2. `0114`、`0118` 版着色器缓存接口的 DDI 参考页 | 未取得。本机的 DDI 说明页快照只有 `0021` 版的四个回调页，`0114`、`0118` 两节只在头文件里。未用回调的调用时机、两个取值标志的含义按名字推断，推断处已写在 [着色器缓存的设计](../shader-cache/design.md)与 [design.md](design.md) |
| 3. 支持 `0118` 版的微软编译运行时 | 未取得。本机没有 `D3D12StateObjectCompiler.dll` 与 `D3D12CompilerHost.exe`，开发板上也没有能加载插件的编译运行时。插件因此只在电脑上以假编译运行时验收，见 [testing.md](testing.md) |

## 未在开发板上核对的项目

插件的每一处行为都没有在开发板上运行过，原因是没有能加载插件的编译运行时（"参考待补"第 3 条）。开发板上与插件有关的一项核对着色器缓存的 `0118` 版是否被现装运行时启用，见[着色器缓存的规则](../shader-cache/platform.md)的"未在开发板上核对的项目"。
