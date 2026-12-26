# 离线编译插件的测试

上级：[离线编译插件](README.md)。本文件列插件与编译设备的单测目标、端到端单测的做法、输入取值、构建自测与开发板判据。函数表与日志行见 [reference.md](reference.md)。

## 单测目标

五个目标，都在 x64 档上运行。meson 测试名由 `D12-CACH-` 接下表的一列组成，例如第 1 行是 `D12-CACH-` 接 `OFFLINE`：

| 目标 | meson 测试名的后段（本列是 meson 测试名，不是文档号） | 末行原文 | 核对的内容 |
|---|---|---|---|
| `d3d12_offline_kmod_test.exe` | `OFFLINE` | `d3d12_offline_kmod_test: PASS (0 checks failed)` | 离线传输：设备查询参数、64 KiB 分配的地址与对齐、GPU 虚拟地址递增不重叠、提交计数与监视栅栏、适配器与共享入口的拒绝、两线程各建拆 1000 个分配 |
| `d3d12_compile_device_test.exe` | `COMPILE` | `d3d12_compile_device_test: PASS (0 checks failed)` | 编译设备：建拆 20 次不留分配、后端表副本的 `memory_import_ex` 与 `address_stats` 为空（内嵌堆只在主机内存里，不交给 PanVK 导入；整表复制时漏清会让带静态采样器的根签名建不出）、计算语料与九组图形管线状态与假 kmod 设备的序列化字节逐字节相同、能力回答、没有 `pfnSetErrorCb` 时的报错路径 |
| `d3d12_asd_test.exe` | `SHC (asd)` | `d3d12_asd_test: PASS (0 checks failed)` | 版本拼法、ABI 版本等于缓存头格式版本、编译器版本等于 `d3d12_version.h`、族名表、`pfnShaderCacheGetCaps` 的 `0118` 与 `0114` 两版回答与拒绝 |
| `d3d12_plugin_test.exe` | `PLUGIN` | `d3d12_plugin_test: PASS (0 checks failed)` | 插件入口、两步版本查询、取表、回调表、族枚举、ABI 枚举五条、编译器版本与应用配置版本、能力回答、格式与多重采样；插件日志的进程号复用，以及写满上限之后（单测上限 1024、余量 512）原因行走余量写出、运行中打开详细开关恢复写入、余量用尽时的说明行；另一段用 `LoadLibrary` 加载构建出的 DLL 重复协商与族枚举 |
| `d3d12_plugin_e2e_test.exe` | `PLUGIN-E2E` | `d3d12_plugin_e2e_test: PASS (0 checks failed)` | 插件与用户态驱动的端到端：33 个计算管线状态与 11 组图形管线（9 组命中，2 组按设计不查缓存、插件也不存）的命中、编译次数 0、键逐字节相同；顶点段元数据的配对记录；插件的顶点段条目配另一个像素段时判 `NOPERSPECTIVE`；带几何段的管线状态之后同一顶点段的顶点加像素管线状态不命中；深度范围测试而没有像素着色器时插件不存、交 0 个键 |

- 前两个目标与 `d3d12_asd_test` 不加载 DLL；`d3d12_plugin_test` 与端到端目标依赖 `rk3588gpu_d3d12plugin` 这个构建目标，测试程序链接插件的三个源文件，另一段再加载 DLL。
- 目标都只输出文本，不建窗口，不访问开发板。

## 端到端单测的做法

1. 打开插件，用假编译运行时（`tests/d3d12_fake_compiler_rt.c`）扮演编译运行时：两步取版本、选定版本、取能力表与编译表、设缓存回调表。缓存会话是内存里的一张键值表，键与值各按字节复制。
2. 插件按 `OBJECT_CODE | METADATA` 编译每个阶段的管线状态，把每个阶段的两份值存进会话，再交一次 `SetObjectValueKeys`。
3. 用户态驱动一侧在假 kmod 设备上建同一台设备、启用 `0118` 版着色器缓存，用同样的输入建同一条管线状态。驱动按同一个键取值：编译次数为 0，各阶段的序列化字节与关掉缓存直接编出的那份逐字节相同。
4. 逐项核对：驱动取用的键与插件交给会话的键逐字节相同；键数等于阶段数、次序按阶段号升序；每个阶段的键各不相同。
5. 图形语料里的两组不查缓存：带几何段的一组与带细分段的一组按驱动的设计不查、不存运行时缓存，插件对这两组也不存值，`SetObjectValueKeys` 仍调一次、键数为 0。这两组核对的是：插件存值次数为 0；会话里没有驱动这两条管线状态任何一段键的值；驱动一次缓存也不查、仍然把各段一起编。带几何段的一组（全套语料里第一条这类管线状态）另核插件的原因行写出 `geometry=1 tessellation=0 stream_output=0 view_instancing=0 depth_bounds_empty_pixel=0`。因此 11 组图形里有 9 组命中。
6. 同一管线状态编两次：第二次查到已有值，不再存值，`SetObjectValueKeys` 仍调一次。
7. `ValueTypeFlags` 的五种取值：仅存目标代码、仅存元数据、两份都存、`NONE`、仅要求调试 PDB 与性能数据。五种都交键，后两种不存值。仅要求调试 PDB 与性能数据的一种写出忽略位的原因行，行内写出目标代码（`0x1`）与元数据（`0x2`）之外的位；`NONE` 不写原因行，只写成功行的 `(stored bits 0x0)`，单测对这一种期望的正是成功行里的 `value type flags 0x0 (stored bits 0x0)`。
8. 编译失败的输入：一例非法管线状态（结构化 SRV 的语料配空根签名）返回 `E_INVALIDARG`、写原因、不存值、不交键。
9. 编译器版本不同：把会话里每份元数据值的最后 8 字节改成另一个版本，用户态驱动全部未命中、仍然编译，未用回调每个阶段一次。
10. 带输入布局的图形管线状态：插件的 `pElementLayout` 一路送到编译设备建出元素布局对象，键与驱动建出的相同。
11. 配对记录：每组图形管线状态的顶点段元数据，有像素段时种类 2、掩码等于后端从片元段取出的 noperspective 掩码，没有时种类 1、掩码 0；像素段种类 0。后两组图形是同一个输出纹理坐标的顶点段（`gfx_vs_uv_vertexid`）分别配缺省插值（`gfx_ps_uv_linear`）与 noperspective（`gfx_ps_uv_noperspective`）的像素段，掩码分别为 0 与非 0（实测 `0x2`）。驱动命中时日志没有"carries no pairing record"一行。
12. 插件的顶点段条目配另一个像素段：同一会话里插件先编（纹理坐标顶点段，缺省插值），再编（同一顶点段，noperspective）。两次的顶点段键相同，第二次不再存顶点段。驱动建后一条时两段都命中，判 `NOPERSPECTIVE`（顶点 `0x0`、像素非 0），两段重编，`pair_mismatches` 加一，两段的命中改计成未命中。三份着色器给互不相同的 `ShaderCodeHash`：两个像素段的码流一样长、签名都为空，哈希都为 0 时两段的键相同。
13. 带几何段的管线状态之后建同一顶点段的顶点加像素管线状态：同一会话里插件先编"顶点、几何与常量颜色像素"一条，不存值、交 0 个键；两条管线状态的顶点段键逐字节相同（顶点段的键不记后面接着几何段）；用户态驱动随后建"顶点与常量颜色像素"一条，命中数不变、未命中数加 2、编译一次。
14. 深度范围测试而没有像素着色器：`DepthBoundsTestEnable=1`、`DSVFormat` 为 `DXGI_FORMAT_D32_FLOAT`（40）、不给像素着色器，后端补一份只有序言的片元段。插件返回 `S_OK`，`SetObjectValueKeys` 调一次、键数为 0，存值次数不变；日志有补片元段的一行（`DepthBoundsTestEnable=1 and DSVFormat=40 with no pixel shader`）。用户态驱动建同一条管线状态时一次缓存也不查、编译一次，建成的管线状态有像素段，会话里没有它顶点段键的值。插件的原因行只在第一条这类管线状态（第 5 项的几何一组）写出，这一例不核。

## 输入取值

- `ShaderCodeHash`：`cs_empty` 配开发板实测的一份 16 字节哈希；其余语料没有实测哈希，按两个编译单测的做法传全 0。
- 字节码长度：各语料取语料本身（`cs_empty` 为 888 字节）。
- 设备参数：GPU 号 `0xa8670005`、核心掩码 `0x50005`，与离线传输逐字段相同；离线传输的这一条由 `d3d12_offline_kmod_test` 对照假 kmod 设备核对。
- 能力与格式的对照基准：假 kmod 设备上的用户态驱动按开发板参数回答；插件经编译设备回答，两边逐字节比对。
- 开关：单测把能力回答用到的开关原文固定成空，两台机器上的回答一致。

## 构建自测

x64 与 ARM64 各编一次插件目标：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <x64 构建目录> -DriverDir <仓库>\driver -Target rk3588gpu_d3d12plugin
```

结果：退出码 0；产物目录 `mesa\out\<时间>-d3d12\x64\` 下有 `rk3588gpu_d3d12plugin.dll` 与 `.pdb`，另有一份 `source.txt`。构建目录里还有 `rk3588gpu_umd12.dll` 时，它与插件在同一目录；只编插件目标而构建目录里没有它时，目录里只有插件。

ARM64 把 `-Arch` 换成 `arm64`、`-BuildDir` 换成交叉构建目录。产物的依赖见 [reference.md](reference.md) 的"产物依赖的 DLL"：`GDI32.dll` 来自共用的 KMT 传输被链接进来，离线路径一次也不调 `D3DKMT*`。

## 开发板判据

插件不在开发板上验收：

- 开发板上没有能加载插件的编译运行时（`D3D12StateObjectCompiler.dll` 与 `D3D12CompilerHost.exe` 都没有取得），插件装上去也没有调用方 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:287-288]。
- 插件按设计不依赖适配器与显示栈，能力与编译结果在电脑上以假 kmod 设备作对照基准，对照的是同一份开发板实测参数。
- 插件不进驱动包、不写 INF，驱动包安装之后没有东西可测。

开发板上与插件相关的唯一一项，是用户态驱动在驱动报出着色器缓存 `[1, 3]` 之后是否启用版本 3、是否要表类型 30。这一项的判据与待核项见[着色器缓存的测试](../shader-cache/testing.md)的"开发板判据"。
