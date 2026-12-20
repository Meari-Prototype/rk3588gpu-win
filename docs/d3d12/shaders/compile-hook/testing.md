# 编译接入的测试

上级：[编译接入](README.md)。步骤与理由见 [design.md](design.md)。

单测名 `D12-DXIL-HOOK`，可执行文件 `d3d12_shader_compile_test`，套件 `d3d12`。它随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时，该用例的输出含：

```
D12-DXIL-LOWER: binding layouts and shader compile on the internal logical device
  ok   preset kmod device with real DEV_QUERY replies
  ok   internal instance created
  ok   internal physical device built
  ok   internal logical device built
  ok   four binding layouts created: 1,000,000 mutable heap slots, 4080 samplers, one SSBO, 2032 static sampler slots
  info layouts: heap built, samplers built, auxiliary built, static built
  ok   the static sampler layout holds 2032 bindings and 2032 descriptors
  ok   one PanVK descriptor is 32 bytes
  ok   binding i holds one sampler at descriptor index i (byte i x 32 in the set memory)
  info static layout: bindings[0].desc_idx 0, bindings[2031].desc_idx 2031
  ok   corpus program header read
  ok   DXIL translated to SPIR-V: cs_empty
  ok   SPIR-V compiled to a PanVK shader object: cs_empty
  ok   empty program stays a zero-byte Mali binary
  ok   workgroup size is the declared 1x1x1: cs_empty
  ok   no workgroup memory is reported: cs_empty
  info cs_empty: binary 0 bytes, workgroup 1x1x1, shared 0 bytes, push 0 bytes
  ...
  ok   root signature created for cs_wave
  ok   DXIL translated to SPIR-V: cs_wave
  ok   SPIR-V compiled to a PanVK shader object: cs_wave
  ok   resource shader compiles to a non-empty Mali binary: cs_wave
  ok   workgroup size is the declared 8x8x1: cs_wave
  ok   no workgroup memory is reported: cs_wave
  info cs_wave: binary <字节数> bytes, workgroup 8x8x1, shared 0 bytes, push 8 bytes
  ...
  ok   root signature with one static sampler created
  ok   DXIL translated to SPIR-V: cs_static_sample
  ok   SPIR-V compiled to a PanVK shader object: cs_static_sample
  ok   resource shader compiles to a non-empty Mali binary: cs_static_sample
  info cs_static_sample: binary 128 bytes, workgroup 1x1x1, shared 0 bytes, push 4 bytes
  ok   binding layouts create rejects a null device
  ok   binding layouts create rejects a null output
  ok   null device rejected before the compiler
  ok   null binding layouts rejected before the compiler
  ok   all-empty binding layouts rejected before the compiler
  ok   incomplete binding layouts rejected before the compiler
  ok   incomplete binding layouts rejected before the compiler (static sampler set missing)
  ok   non-compute stage rejected
  ok   SPIR-V without the magic word rejected
  ok   four binding layouts built via the real backend
  ok   cs_empty built through pfnCreatePipelineState on the real compile hook
  ok   created line has the board values
  ok   workgroup is 1x1x1
  ok   empty program stays a zero-byte binary
  ok   wrong entry name returns E_FAIL
  ok   reason names the entry point the caller asked for
  ok   reason names the entry point the SPIR-V module has
  info d3d12_panvk_shader_compile: cannot compile the shader: entry_point "nope" is not an entry point of the SPIR-V module (<字节数> bytes, entry points: "main"); vk_spirv_to_nir looks the entry point name up in the code stream, return E_FAIL (0x80004005)
  ok   the same code stream compiles with the module's entry point
  ok   cs_empty program header read
  ok   cs_empty translated to SPIR-V
  ok   SPIR-V to NIR failure returns VK_ERROR_UNKNOWN without a debug break
  ok   no shader object is handed out on the parse failure
  ok   the process continues: the module's entry point still compiles
  ok   destroy clears the four layout handles
  ok   four binding layouts rebuilt after destroy
  ok   rebuilt layouts destroyed
  ok   compiling uploaded allocations through the transport
  ok   transport allocation count equals free count after teardown
  info transport allocations: <n> created, <n> destroyed
RESULT PASS
```

末行 `RESULT PASS`，退出码非 0 表示失败。

## 图形一至五段的单测

单测名 `D12-GSH-COMP`，可执行文件 `d3d12_gfx_shader_compile_test`，套件 `d3d12`。它与上面的用例共用假 kmod 设备，另经 T2 的图形翻译入口把语料现译成 SPIR-V。通过时输出含：

```
D12-GSH-COMP: vertex and fragment stages compiled and linked on the internal logical device
  ok   preset kmod device with real DEV_QUERY replies
  ok   internal instance created
  ok   internal physical device built
  ok   internal logical device built
  ok   four binding layouts created for the graphics compile
  ok   the vertex program version is the board's 0x00010060 (vs_6_0)
  info gfx_vs_position: 1108 bytes, program version 0x00010060
  ok   graphics DXIL translated to SPIR-V: gfx_vs_position
  ok   vertex-only pipeline compiles
  ok   vertex-only pipeline hands out no fragment object
  ok   vertex-only summary has no fragment stage
  ok   vertex-only summary reports a zero-byte fragment stage
  ok   the vertex stage does not write a point size
  info vertex-only: vertex binary 128 bytes, shared 0 bytes, fragment absent
  ...
  ok   vertex and constant-color fragment compile and link together
  ok   linked summary has the fragment stage
  ok   the constant-color fragment compiles to a non-empty binary
  info vertex+fragment: vertex 128 bytes, fragment 128 bytes, shared 0/0 bytes
  ok   the compiled vertex binary does not depend on the topology
  info point/triangle: binary 128/128 bytes
  ...
RESULT PASS
```

用例的输入：

| 用例 | 输入 | 核对 |
|---|---|---|
| 只有顶点段 | `gfx_vs_position`（dxc 编出的同形顶点着色器，1108 字节；开发板实测的内部顶点着色器是 1064 字节、`vs_6_0`、没有输入、一个 `SV_Position` 输出）；点拓扑、0 个渲染目标、采样数 1 | 编成；片元段为空；摘要的 `has_fragment` 为假、`fragment_binary_size` 为 0、`vertex_writes_point_size` 为假，片元段的五项摘要都为假；二进制 128 字节 |
| 顶点加常量颜色像素 | 同一顶点着色器加 `gfx_ps_constant`；三角形拓扑、1 个 `VK_FORMAT_R8G8B8A8_UNORM` 渲染目标、采样数 1 | 两段一起编成；`has_fragment` 为真；片元的二进制非空（128 字节） |
| 几何段 | 同一顶点与像素，加直通的几何段语料 `gfx_gs_passthrough`（三角形进、三角形条带出） | 三段一起编成；摘要记有片元段、`vertex_software_variant` 为真（顶点段链到几何段）、顶点段不写点大小 |
| 细分四段与五段 | 补片列表拓扑下 `hs_quad_spv`、`tes_quad_spv` 与顶点、像素一起编；再加几何段编五段；另有一对外壳输出 0 个控制点的码流 | 四段与五段都编成；外壳对象是 `MESA_SHADER_TESS_CTRL`、记 4 个输出控制点，域对象是 `MESA_SHADER_TESS_EVAL`、记四边形域与等分间距、逆时针一位为假（顺时针）；0 个控制点的一对编成、外壳记 1 个控制点（入口把 0 改成 1）；只给外壳或只给域时返回 `VK_ERROR_INITIALIZATION_FAILED` |
| 带流输出的编译 | 不带表；只捕获位置（缓冲 0、偏移 0、步长 16）；捕获位置与两个插值量（步长 32，分量 xy 与 zw 各两项）；域段带一张只捕获位置的表 | 不带表时 `stream_output_items` 为 0、顶点段的 `xfb_info` 为空；位置表编出 1 项（槽 POS、掩码 `0xf`、步长 16、流 0），顶点段为流输出编软件变体；插值量表编出 3 项，两个插值量的分量偏移与掩码是 0/`0x3` 与 2/`0xc`；域段的表挂在域段上，顶点段不带流输出 |
| 线框与实心 | 设备报告 `fillModeNonSolid` 时同一对顶点与像素各编一次，填充模式分别为实心与线框 | 两次都编成；顶点段不写内存；软件变体在两种填充模式下都编（设备启用了 `geometryShader`）；硬件变体有二进制 |
| 点与三角形两种拓扑 | 同一顶点着色器各译一次（变体键的点标志不同），各编一次 | 两次都编成，二进制字节数相同：拓扑不进入编译 |
| 设备没有几何或细分能力 | 临时把物理设备报告的 `geometryShader`、`tessellationShader` 改为假，各编一次带该段的管线 | 都返回 `VK_ERROR_FEATURE_NOT_PRESENT`，该段的对象都没有交出去；内部设备的图形能力同样报假 |
| 参数与状态 | 空设备、空布局、缺一套的布局（含缺静态采样器那一套）、空状态、空顶点码流、片元段只给一项（两种）、没有外壳与域的补片列表拓扑、9 个渲染目标、采样数 32 | 都返回 `VK_ERROR_INITIALIZATION_FAILED`，两个对象都没有交出去 |
| 空附件与 16 采样 | 一个渲染目标的格式是 `VK_FORMAT_UNDEFINED`；采样数 16 | 两次都编成，两段对象都交出 |
| 码流头 | 首字 `0xdeadbeef`；字节数不是 4 的倍数；16 字节 | 都返回 `VK_ERROR_INITIALIZATION_FAILED` |
| 码流截断与坏码流 | 只留 20 字节的 SPIR-V 头；头部后一个零长度的指令字 | 都返回 `VK_ERROR_UNKNOWN`，进程不中断（`skip_os_break_in_debug_build`） |
| 拆除 | 各段对象成对销毁；空指针对 | 假传输的分配数与销毁数相等，`info transport allocations` 一行的两个数相同 |


## 设备

用例用 `d3d12_fake_kmod.c` 的假 kmod 设备建出真的内部实例、物理设备与逻辑设备（`props` 为真时按开发板实测的 `DEV_QUERY` 应答）。`full_xport` 提供建拆逻辑设备与上传代码块要的 VM、分配、CPU 映射与驻留。用例不建适配器、不建窗口。

翻译入口与 D3D12 前端的日志经 `d3d12_log_set_sink` 换成钩子，不写真实日志文件：多数用例用丢弃钩子，开发板的建管线状态路径与入口名不在码流里的两条用例用收集钩子，并断言日志原文。PanVK 自己的日志（`MESA: info:`、`MESA: error:`）与 `vk_spirv_to_nir` 的 `SPIR-V parsing FAILED` 仍然输出到标准错误，读日志时按前缀区分。

## 输入

| 用例 | 输入 | 核对 |
|---|---|---|
| cs_empty | 语料里的空函数，哈希传全 0（没有实测值，运行时总会交来 16 字节）。根签名为空。四套布局整组交进编译入口 | 程序头读出、译成 SPIR-V、编译成功；二进制 0 字节；工作组 1×1×1；共享内存 0 字节 |
| cs_entry_cs | 语料里入口函数名为 `cs` 的空函数（884 字节，与 cs_empty 同形），哈希取开发板实测的一份，根签名为空 | 同 cs_empty；DXIL 一侧的入口名是 `cs`，交给编译入口的是 SPIR-V 的入口名 `main` |
| cs_wave | 语料里的波操作着色器，工作组 8×8×1，写 `u0` 的原始 UAV。配一个根 UAV `u0` 的根签名（推常量 8 字节）；哈希同样传全 0 | 翻译与编译成功；`binary_size > 0`；工作组 8×8×1；共享内存 0 字节 |
| 带资源的语料 | 根 UAV、根 CBV、根常量、表里的结构化 SRV、原始 UAV、类型化 UAV 与 space1 的无界数组各一份，各配一个覆盖它的根签名 | 都编译成功；`binary_size > 0`；工作组按语料表；共享内存 0 字节 |
| 静态采样器语料 | cs_static_sample（1496 字节语料，纹理 t0 经描述符表进第 0 套堆，采样器 s0 按静态采样器先于表匹配进第 3 套的绑定 0，采样结果写回 u0）；根签名带一个静态采样器（线性过滤、WRAP 寻址等常用取值按 DDI 头的枚举给，可见性 ALL、Flags 为 NONE——开发板上还没有实测的静态采样器参数）；哈希传全 0 | 编译成功；二进制 128 字节；工作组 1×1×1；共享内存 0 字节；推常量 4 字节 |
| 第 3 套布局的 desc_idx | 读建出的第 3 套布局结构，不编译 | 2032 个绑定、2032 个描述符，每个绑定类型 SAMPLER、1 个描述符、`desc_idx` 是绑定号 i（描述符下标按绑定次序累加，单个采样器的 stride 是 1，一个描述符 32 字节，绑定 i 的描述符在集合内存第 i × 32 字节）；`bindings[0].desc_idx` 0、`bindings[2031].desc_idx` 2031 |
| 缺第 3 套 | 四套布局里把第 3 套的句柄换成空，其余参数合法 | `VK_ERROR_INITIALIZATION_FAILED`，对象没有交出去，在进编译器之前拒绝（静态采样器那一套同样是四套之一） |
| 设备为空 | `device=NULL`，其余参数合法 | `VK_ERROR_INITIALIZATION_FAILED`，对象没有交出去，日志写出各参数的空/有效 |
| 阶段不是计算 | `stage=VK_SHADER_STAGE_VERTEX_BIT` | 同上，日志写出阶段号与只收的那一个 |
| 码流头不合法 | 20 字节、首字 `0xdeadbeef` | 同上，日志写出字节数与首字。不调用 `vk_spirv_to_nir` |
| 开发板的建管线状态路径 | 设备对象就地构造，四套布局经真的后端表入口（`d3d12_device_panvk.c` 的表）建出；cs_empty 配开发板实测的哈希经真的 `pfnCreatePipelineState`（着色器对象、根签名、管线状态三个 DDI 入口都采用真的实现） | 建成；摘要工作组 1×1×1、二进制 0 字节、哈希为开发板实测的那一份；建成行含开发板实测的取值。拆着色器与拆管线状态按开发板实测的次序。cs_entry_cs（DXIL 入口名 `cs`）走同一路径再建成一次，结果相同：管线状态交给编译入口的是 SPIR-V 的 `main` |
| 入口名不在码流里 | 经后端表入口注入 `entry_point="nope"`（cs_empty 翻译出的码流，入口点是 `main`） | `E_FAIL`，不交出对象，进程不中断；同一码流用 `main` 仍能编出。cs_entry_cs 译出的码流（翻译报告的入口名是 `cs`）交入 DXIL 一侧的 `cs` 同样 `E_FAIL`、不交出对象，用 `main` 编出 |
| PanVK 一侧的入口名不对 | 同一码流，直接调用 `panvk_d3d12_internal_shader_compile`，`entry_point="nope"`；图形入口按顶点段的入口名、片元段的入口名各试一次 | `VK_ERROR_UNKNOWN`，不交出对象，进程不中断；同一码流用 `main` 仍能编出 |
| 内部逻辑设备未启用的能力 | cs_empty 码流的第一条 `OpCapability` 改成 `FragmentFullyCoveredEXT`（5265）；另在 5 个字的码流头之后逐项插入能力，直接调用 `panvk_d3d12_shader_spirv_to_nir` | 未启用的能力返回 `VK_ERROR_FEATURE_NOT_PRESENT`，不交出 NIR；原码流仍能编出。原因行区分“物理设备报告”与“物理设备也不报告” |
| 换算不出的拓扑与采样数 | 后端表的图形编译入口收拓扑类型 4、99 与采样数 3 | `E_FAIL`，不交出对象；日志写出 D3D12 的原值 |
| 拆除 | 销毁着色器、四套布局、逻辑设备、物理设备与实例 | 假传输的分配数与销毁数相等 |

能力矩阵逐项覆盖：

- 放行描述符、地址与内存模型对应的 18 项能力、`ShaderViewportIndexLayerEXT`，以及几何、多视口、数值类型、存储、点积、子组属性与 `StencilExportEXT` 例外等回归项。人为插入的能力若使后续 SPIR-V→NIR 返回 `VK_ERROR_UNKNOWN`，只要没有返回 `VK_ERROR_FEATURE_NOT_PRESENT`，就证明能力检查已经放行。
- 放行内部逻辑设备已启用对应特性的 `QuadControlKHR`、`ComputeDerivativeGroupLinearKHR`、`ComputeDerivativeGroupQuadsKHR` 与 `StorageImageMultisample`；这四项的期望不随环境变化。
- `MultiView` 的期望取 `ldev->vk.enabled_features.multiview`：内部设备为视图实例化启用 `multiview`，缺省环境下期望放行。
- 拒绝物理设备报告但内部逻辑设备未启用的 `StorageInputOutput16` 与 `FloatControls2`，同时回归物理设备也不报告的 `FragmentFullyCoveredEXT`、`Float64` 与 `MinLod`。这五项在任何环境下都期望拒绝。
- `StorageInputOutput16` 连续调用两次都拒绝。原因行由 PanVK 写到标准错误，按能力编号仅写第一次：物理设备报告的能力含 `the physical device reports it`，物理设备也不报告的能力含 `the physical device does not report it either`。用例不检查标准错误的内容。
- 缺省环境下，几何相关的五项、`Tessellation`、`TessellationPointSize` 与 `GeometryPointSize` 放行。以 `RK_VK_GS=0` 再运行整个可执行文件时，`Geometry`、`MultiViewport`、`ShaderViewportIndex`、`ShaderLayer`、`ShaderViewportIndexLayerEXT`、`Tessellation`、`TessellationPointSize` 与 `GeometryPointSize` 改为期望拒绝。用例按 `geometryShader`、`tessellationShader` 与 `shaderTessellationAndGeometryPointSize` 三项启用特性选择期望，并打印几何与细分两个分支；`Tessellation` 另按开关本身核对一次。
- `TransformFeedback` 与 `GeometryStreams` 的期望分别取 `ldev->vk.enabled_features.transformFeedback` 与 `geometryStreams`。Vulkan 注册表把这两项能力分别交给 `VkPhysicalDeviceTransformFeedbackFeaturesEXT` 的同名特性，并要求 `VK_EXT_transform_feedback` [参考: ext-src/mesa-main/src/vulkan/registry/vk.xml:35463-35468]。PanVK 在 v10 上随 `RK_VK_GS` 报告这两项特性与该扩展。缺省环境下两项放行；以 `RK_VK_GS=0` 运行时两项期望拒绝。用例另按开关本身核对两次：内部设备的 `transformFeedback`、`geometryStreams` 等于开关，两项能力在开关打开时放行、关闭时拒绝。
- 读数（x64，假 kmod 设备报 v10）：缺省环境与 `RK_VK_GS=0` 各运行一次，都是 523 条 `ok`、0 条 `FAIL`，末行 `RESULT PASS`，退出码 0。`RK_VK_GS=0` 时打印 `info capability matrix geometry branch: disabled, tessellation branch: disabled`，两项的核对行如下：

  ```
    ok   transformFeedback and geometryStreams are 0 with v10 and RK_VK_GS=0
    ok   TransformFeedback (53): expected VK_ERROR_FEATURE_NOT_PRESENT, VkResult -8
    ok   TransformFeedback (53) follows the RK_VK_GS switch (off): VkResult -8
    ok   GeometryStreams (54): expected VK_ERROR_FEATURE_NOT_PRESENT, VkResult -8
    ok   GeometryStreams (54) follows the RK_VK_GS switch (off): VkResult -8
  ```

空程序编出 0 字节的理由见 [design.md](design.md) 的"空程序"。带资源的语料要有可观察的结果就得写 UAV，翻译入口按根签名把 UAV 落到绑定之后才编得出非空二进制；没有根参数覆盖的拒绝在 `D12-DXIL-NIR` 用例里。

## 与内部设备的单测共用假 kmod 设备

`D12-PVK-DEV`（`d3d12_panvk_device_test.c`）原先自带一份假传输表。本节把公共部分移到 `d3d12_fake_kmod.c`、`.h`，两个用例各编一份这个源文件。移动之后 `D12-PVK-DEV` 的用例与结果不变，另加两个分配记账成员（`allocs`、`alloc_frees`），内部设备的用例不读它们。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编改动的单元：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/vulkan/panvk_d3d12_shader.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c` | x64、ARM64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_fake_kmod.c`（各用例各编一份） | x64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_shader_compile_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_gfx_shader_compile_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_panvk_device_test.c` | x64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_panvk_api_test.c`、`.cpp` | x64 | 各退出码 0、`warning:` 0 行 |

- 带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录，或按原命令另加 `/I`。缺了它报 `d3d12umddi.h file not found`，与警告无关。
- ARM64 档不编单测，因此测试源文件只在 x64 档核。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-19 | 30.0.1119.2309 | 通过（能力检查按内部设备启用的特性）：`d3d12probe -gts`（功能等级 11_0）两个适配器的 `gts_vp_vs` 都通过，`RESULT pass=8 fail=0`；`-compute` `pass=16`、`-sm6` `pass=10`、`-gsh`（11_0）`pass=24`、`-draw`（11_0）`pass=38`，全部 0 失败；各次运行的驱动日志没有含 `OpCapability` 的编译拒绝行 |
| 2026-11-14 | —（未上板） | 绑定布局扩为四套的三组用例加入：第 3 套布局逐绑定核对（2032 个绑定、2032 个描述符，每个绑定 1 个采样器、`desc_idx` 是绑定号 i，一个描述符 32 字节，绑定 i 的描述符在集合内存第 i × 32 字节）；带静态采样器的 cs_static_sample（1496 字节语料，根签名带一个静态采样器）编成非空二进制（128 字节、推常量 4 字节、工作组 1×1×1）；四套里缺第 3 套也在进编译器之前拒绝。通过输出样例按真实输出更新（建四套的行、第 3 套下标的四行、静态采样器语料的各行、缺第 3 套拒绝的行）。x64 增量重编退出码 0，`D12-DXIL-HOOK` 与 `D12-GSH-COMP` 再次运行 2 条全过（`Ok: 2`、`Fail: 0`）。改动的 `panvk_d3d12_shader.c`、`panvk_d3d12_gfx_shader.c` 按原命令加 `/WX` 另编：ARM64 各退出码 0、`warning:` 0 行。 |
| 2026-11-12 | —（未上板） | 加入图形两段的编译入口与单测 `D12-GSH-COMP` 后，x64 单测 209 条、`Ok: 209`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 60 条（此前 59 条）。图形用例：同形顶点着色器单独编出 128 字节、点大小一位为假；顶点加常量颜色像素两段一起编成（各 128 字节）；点与三角形拓扑编出的二进制字节数相同；截断码流返回 `VK_ERROR_UNKNOWN` 且进程继续。拆除后假传输的 8 个分配全部销毁。新用例在起点上不能编译（图形入口尚不存在），实现后才可运行。改动的 `panvk_d3d12_gfx_shader.c` 在 x64、ARM64 与测试源文件在 x64 按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,712,512 字节（加入之前相同），仍只导出 `OpenAdapter12`；DLL 里没有这段代码的原因串，链接器没有收进该目标文件。`-device`、`-pso`、`-compute` 的 WARP 运行末行分别是 `pass=1`、`pass=8`、`pass=8` 且 `fail=0`，与开工基线逐行相同（pid、耗时、句柄数、私有内存、GPU 地址与时间戳按惯例归一）。探针 x64、ARM64 两次 up to date、0 警告。 |
| 2026-11-10 | —（未上板） | 开发板实测（驱动包 30.0.1109.2258）：运行时建设备时在 `pfnCreatePipelineState` 里把 DXIL 入口名 `cs` 传入编译入口，码流里的入口点是 `main`，`vk_spirv_to_nir` 的 `vtn_fail` 在调试版先停在断点上，探针以 `0x80000003` 退出。修改之后新增三条用例：开发板实测的 848 字节计算着色器（DXIL 入口名 `cs`）经真的 `pfnCreatePipelineState`（真后端表、假 kmod 设备）建成，摘要工作组 1×1×1、二进制 0 字节；经后端表入口注入入口名 `nope`，原因行写出要找的名字与码流里的入口点 `main`，返回 `E_FAIL`，进程不中断；绕过守卫直接调用 `panvk_d3d12_internal_shader_compile` 并传入 `nope`，返回 `VK_ERROR_UNKNOWN`，不交出对象，进程继续。修改之前：第一条使整个用例以 `0x80000003` 退出（meson 报告 `exit status 2147483651 or 0x80000003`），标准错误是 `Entry point not found for compute shader "cs"`；第二条的标准错误是 `Entry point not found for compute shader "nope"`，标准输出在缓冲处截断，没有 `RESULT` 行；第三条在 `skip_os_break_in_debug_build` 不设为真时以 `-2147483645`（`0x80000003`）退出，没有 `RESULT` 行。x64 单测 165 条、`Ok: 164`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 30 条（三条新用例并入本用例的可执行文件，条数不变）。拆除后假传输的 8 个分配全部销毁。改动的五个 x64 单元与三个 ARM64 单元按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行。 |
| 2026-11-09 | —（未上板） | 加入编译入口与销毁入口后，x64 单测 148 条、`Ok: 147`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 24 条（此前 23 条），新增 `D12-DXIL-HOOK` 一条。两条空语料都编成 0 字节（空程序），工作组 1×1×1；`cs_wave` 在翻译入口被拒绝（`Failed to remap UAV 0:0.`），非空二进制归资源访问降低接上之后的单测。拆除后假传输的 6 个分配全部销毁。改动的八个单元按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,607,680 字节（与加入之前相同，增大 0），仍只导出 `OpenAdapter12`。子项目检查 `d3d12-subprojects.ps1 -Check` 末行 `subprojects ok`，退出码 0。 |
| 2026-11-09 | —（未上板） | 编译入口的参数改为三套布局、参数不合法的那行日志按 `panvk_d3d12_shader.c` 的原文改准（六个参数各写 `NULL` 或 `valid`，套布局写 `valid` 或 `incomplete`）、本文件的通过输出样例按真实输出更新后，x64 单测 148 条、`Ok: 147`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 24 条，`D12-DXIL-HOOK` 一条。改动的单元按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行（ARM64 的 `panvk_d3d12_shader.c` 另编一次同样 0 警告）。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,607,680 字节（与基线相同，增大 0），仍只导出 `OpenAdapter12`。子项目检查 `d3d12-subprojects.ps1 -Check` 末行 `subprojects ok`，退出码 0。 |
| 2026-11-09 | —（未上板） | 资源访问降低接上之后，cs_wave 配根 UAV `u0` 编译成功：二进制 5248 字节、工作组 8×8×1、推常量 8 字节。另加七份带资源的语料（根 UAV、根 CBV、根常量、表里的结构化 SRV、原始 UAV、类型化 UAV 与 space1 的无界数组），二进制 128～256 字节、推常量 4～24 字节；两个空程序仍是 0 字节。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。拆除后假传输的分配数与销毁数相等。改动的三个单元按原命令加 `/WX` 另编（x64 的 `d3d12_shader_dxil.c` 与两个测试源文件），退出码 0、`warning:` 0 行；ARM64 的 `d3d12_shader_dxil.c` 另编一次同样 0 警告。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,352,064 字节（比基线 19,346,432 增大 5,632），仍只导出 `OpenAdapter12`。子项目检查末行 `subprojects ok`，退出码 0；`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。 |
| 2026-11-29 | 30.0.1129.801 | 整合探针通过（两个架构）：`-sm6` `RESULT pass=62 fail=0 exit=0`，`-pso` 两次 16/0，`-gfx` 两次 12/0，`-gts` 60/0，`-gsh` 26/0，`-cache` 22/0；驱动日志 `0x887A0020` 0 行。本模块没有单独的开发板项 |

## 术语

本模块的术语见 [README.md](README.md) 的术语表。
