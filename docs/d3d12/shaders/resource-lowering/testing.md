# 资源访问降低的测试

上级：[资源访问降低](README.md)。设计与理由见 [design.md](design.md)。

单测名 `D12-DXIL-HOOK`，可执行文件 `d3d12_shader_compile_test`，套件 `d3d12`。这个用例在[编译接入](../compile-hook/testing.md)那一步登记，本步在同一个用例里加了四套布局的核对与编译入口的布局参数。它随 D3D12 档的全部单测一起运行：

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
  ok   corpus program header read
  ok   DXIL translated to SPIR-V: cs_empty
  ok   SPIR-V compiled to a PanVK shader object: cs_empty
  ok   empty program stays a zero-byte Mali binary
  info cs_empty: binary 0 bytes, workgroup 1x1x1, shared 0 bytes, push 0 bytes
  ...
  ok   root signature created for cs_root_uav_raw
  ok   DXIL translated to SPIR-V: cs_root_uav_raw
  ok   SPIR-V compiled to a PanVK shader object: cs_root_uav_raw
  ok   resource shader compiles to a non-empty Mali binary: cs_root_uav_raw
  info cs_root_uav_raw: binary <字节数> bytes, workgroup 1x1x1, shared 0 bytes, push 8 bytes
  ...
  ok   binding layouts create rejects a null device
  ok   binding layouts create rejects a null output
  ok   null binding layouts rejected before the compiler
  ok   incomplete binding layouts rejected before the compiler
  ok   destroy clears the four layout handles
  ok   four binding layouts rebuilt after destroy
  ok   rebuilt layouts destroyed
  ok   transport allocation count equals free count after teardown
RESULT PASS
```

末行 `RESULT PASS`，退出码非 0 表示失败。

## 设备

用例用 `d3d12_fake_kmod.c` 的假 kmod 设备建出真的内部实例、物理设备与逻辑设备（`props` 为真时按开发板实测的 `DEV_QUERY` 应答）。四套布局建在这块内部逻辑设备上，因此核对走的是 PanVK 真实的 `GetDescriptorSetLayoutSupport` 与 `CreateDescriptorSetLayout`。用例不建适配器、不建窗口。

## 输入

| 用例 | 输入 | 核对 |
|---|---|---|
| 四套布局 | 逻辑设备；`out_layouts` 指向一个清零的结构 | 返回 `VK_SUCCESS`，四个句柄非空。第 0 套的 1,000,000 个可变类型描述符由 PanVK 的支持查询核对，建成即表示被接受 |
| 编译 cs_empty | 语料里的空函数（哈希全 0），四套布局整组交进编译入口 | 编译成功。空程序的二进制 0 字节，工作组 1×1×1，共享内存 0 字节，推常量 0 字节 |
| 根 UAV、根 CBV、根常量 | 语料的 cs_root_uav_raw、cs_root_cbv、cs_root_constants，各配一个覆盖资源的根签名（根 UAV 一个；根 CBV 加根 UAV；根常量 4 个字加根 UAV） | 都编译成功，`binary_size > 0`，工作组 1×1×1，共享内存 0 字节；推常量分别是 8、16、24 字节 |
| 表里的结构化、原始、类型化与无界范围 | cs_table_structured（一张表里 SRV `t0` 与 UAV `u0`）、cs_table_raw、cs_table_typed（一张表里 UAV `u0`）、cs_table_unbounded（UAV `u0`、space1 的无界 SRV `t0`） | 同上；推常量都是 4 字节（每张表 1 个双字） |
| 表里的计数器 | cs_counter（结构化 UAV `u0`，`IncrementCounter`），配一张表 UAV `u0` 4 个 | 同上：编译成功，`binary_size > 0`（256 字节），工作组 1×1×1，共享内存 0 字节，推常量 4 字节。计数器地址与类型化缓冲的元素偏移从第 2 套的辅助数组读 |
| 动态资源的四份语料 | `sm66_heap_srv_uav`（堆里的 SRV 读后写 UAV）、`sm66_heap_cbv_typed`（堆里的常量缓冲与类型化 UAV）、`sm66_heap_sampler`（堆里的纹理与采样器）、`sm66_heap_counter`（堆里的结构化 UAV 调 `IncrementCounter`），都用 `cs_6_6`、工作组 16×1×1，配带 `0xC00` 的根签名 | 四份都编译成功，`binary_size > 0`；推常量按根签名计算 |
| cs_wave | 波操作着色器，工作组 8×8×1，写 `u0` 的原始 UAV；配根 UAV `u0` | 编译成功，`binary_size > 0`，工作组 8×8×1，共享内存 0 字节，推常量 8 字节 |
| 空参数（建布局） | `device=NULL`；`out_layouts=NULL` | `VK_ERROR_INITIALIZATION_FAILED` |
| 空参数（编译） | `binding_layouts=NULL`；`binding_layouts` 里第 2 套句柄为空；`device=NULL` | `VK_ERROR_INITIALIZATION_FAILED`，对象没有交出去 |
| 四个句柄全空（编译） | `binding_layouts` 指向全零的结构，四套的句柄都是 `VK_NULL_HANDLE` | `VK_ERROR_INITIALIZATION_FAILED`，着色器没有交出去 |
| 拆与重建 | 建好的四套销毁一次，再建一次，再销毁 | 销毁后四个句柄都是 `VK_NULL_HANDLE`；重建返回 `VK_SUCCESS`；重复销毁没有第二次效果 |
| 拆除 | 销毁布局、着色器、逻辑设备、物理设备与实例 | 假传输的分配数与销毁数相等 |

没有根参数覆盖的拒绝不在这里：它在 `D12-DXIL-NIR` 用例里核对（cs_root_uav_raw 配空根签名，原因写出种类、空间与寄存器）。本用例只核对带根签名的语料编得出非空二进制。

## 绑定单测

映射规则与辅助数组的绑定在另一个单测里核对：可执行文件 `d3d12_dxil_bindings_test`，用例 `D12-DXIL-LOWER (bindings)`，套件 `d3d12`。与本步相关的是：

- 描述符表里的 SRV 与 UAV：`offset_binding` 的 `set`、`binding` 为 2、0，`use_heap` 为假，`root_constant_index` 与 `heap_root_offset` 为 0，类型是 SSBO。纹理与根描述符不填 `offset_binding`（`set` 为 0）。
- 带计数器的 UAV：`counter_binding` 的 `set`、`binding` 为 2、0，`use_heap` 为真，堆内偏移与表偏移字与 `buffer_binding` 相同，类型是 `IDENTITY`；不带计数器的 UAV 的 `counter_binding` 为零。
- DirectML 半精度加法的根签名形状。开发板实测：1.2 版、`Flags=0x00000000`、0 个静态采样器；参数 0 是描述符表、1 个范围、3 个描述符；参数 1 是空间 0、寄存器 0（b0）的 46 个根常量；用这个根签名建的另一条计算管线记 `uav=3 cbv=1`；用它翻译半精度着色器时报 `SSBO offset buffer must be a bindless buffer.`。日志不记范围的类型与起始寄存器，也不记缓冲的种类与步长。范围类型 UAV、起始寄存器 u0 [推断]：同一根签名下的那条管线用到 3 个 UAV 与 1 个 CBV，CBV 由参数 1 的根常量覆盖，3 个 UAV 只能落在参数 0 的 3 个描述符里；起始寄存器日志未记，单测取 0。缓冲是元素为 `half` 的结构化 UAV [推断]：翻译库只在对齐不是 4 的倍数时检查偏移绑定是否在堆里并报上述错误 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1694-1712]`；原始缓冲的对齐恒为 16，结构化缓冲的对齐取结构步长的最低位 `[参考: ext-src\dxil-spirv\dxil_converter.cpp:1900]`，因此报错只能来自步长不是 4 的倍数的结构化缓冲，半精度加法的元素为 `half`、步长 2。单测按此输入：u0～u2 的结构化 UAV、对齐 2，`buffer_binding` 在第 0 套、`use_heap` 为真、堆内偏移 0～2、表偏移字 46、类型 SSBO；`offset_binding` 按上一条；b0 映射到推常量的第 0 个字。
- 辅助数组的字节位置与单位：0～7、8～15、16～23、24～31 四段依次相接，每段一对 32 位字；换算出 `BINDING_AUX_LAYOUT_UNTYPED`、`_TYPED`、`_STRIDE`、`_COUNTER` 为 0、1、4、2。
- 带计数器的根描述符拒绝，原因里有类别、种类、空间、寄存器与根参数序号。
- 动态资源（三项都是 `UINT32_MAX`）的六组输入：SRV、UAV、带计数器的 UAV、类型化缓冲、CBV 与采样器各自映射到堆的套与绑定，`root_constant_index` 为 `UINT32_MAX`、`heap_root_offset` 为 0；SRV 与 UAV 的 `offset_binding` 在第 2 套，带计数器的另填 `counter_binding`。
- 缺标志的拒绝（视图项配 `0` 的根签名、采样器项配 `0x400`、以及根签名为空）：返回假，原因串含三项 `0xffffffff`、要求的标志名与 `Flags`，输出全零。
- 与改动前相同的对照：空间 0、寄存器 0 的普通 SRV 配一张覆盖它的描述符表，映射结果不变。

## 偏移数组的翻译

可执行文件 `d3d12_shader_dxil_test`，用例 `D12-DXIL-NIR`，套件 `d3d12-dxil`，第 21 项：

- 输入：单测文件里的 `cs_table_structured_f16`（`cs_6_2`、`-enable-16bit-types`，三个 `RWStructuredBuffer<half>`，`c[1] = a[1] + b[1]`；dxc 写出的三处访问的 alignment 都是 2；HLSL 源与命令行在单测文件的注释里），配 DirectML 半精度加法的根签名形状（同上一节的第三条，开发板实测项与推断项按该条区分）。
- 核对：翻译成功，3 个 UAV；SPIR-V 带块名 `SSBO_Offsets`、能力 `StorageBuffer16BitAccess`（4433），描述符集只有第 0 套与第 2 套；日志里没有 `SSBO offset buffer must be a bindless buffer.`。
- 对照：`offset_binding.use_heap` 为真时同一份输入翻译失败，日志一行 `convert failed: dxil_spv_result=-2, … reason=SSBO offset buffer must be a bindless buffer.`，与开发板实测相同（DirectML 用上述根签名建管线时报同一行）。
- 偏移绑定的取值不进入其余用法的翻译：cs_table_typed、cs_counter、cs_table_raw（配资源个数一节的表）与 sm66_heap_cbv_typed、sm66_heap_counter（配 `0xC00` 的根签名）各译一次，打印 `aux digest <名字>: spirv=<字节数> fnv=<摘要>`。改 `use_heap` 前后五行相同：

```
aux digest cs_table_typed: spirv=1396 fnv=ff6d218c
aux digest cs_counter: spirv=1608 fnv=5becb65f
aux digest cs_table_raw: spirv=848 fnv=7bcbcfeb
aux digest sm66_heap_cbv_typed: spirv=1684 fnv=327a1791
aux digest sm66_heap_counter: spirv=1552 fnv=f2b784a5
```

摘要随翻译库与翻译选项变化，单测只打印不判定。

## 不支持的分支

`GetDescriptorSetLayoutSupport` 判为不支持的那条路径没有注入手段：核对在真的 PanVK 逻辑设备上按固定的四套取值进行，用例改不了 PanVK 的回答，也不能另造一个不支持可变类型描述符的设备。这一分支只在别的 GPU 上出现，日志按套号写出类型与个数（见 [reference.md](reference.md) 的"日志行"）。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。按 `compile_commands.json` 取原命令、末尾加 `/WX` 另编改动的单元（产物写到临时目录）：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/vulkan/panvk_d3d12_shader.c` | ARM64、x64 | 各退出码 0、`warning:` 0 行 |
| `src/panfrost/d3d12/d3d12_shader_dxil.c` | ARM64 | 退出码 0、`warning:` 0 行 |
| `tests/d3d12_shader_compile_test.c`、`tests/d3d12_dxil_bindings_test.c` | x64 | 各退出码 0、`warning:` 0 行 |
| `tests/d3d12_panvk_api_test.c`、`.cpp` | x64 | 各退出码 0、`warning:` 0 行 |

- 带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的 `um` 与 `shared` 两个目录，或按原命令另加 `/I`。缺了它报 `d3d12umddi.h file not found`，与警告无关。
- ARM64 档不编单测，因此测试源文件只在 x64 档核。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | —（未上板） | 加入三套布局与编译入口的布局参数后，x64 单测 148 条、`Ok: 147`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 24 条。1,000,000 个可变类型描述符被 PanVK 接受，三套建、拆、重建都成功；两个空程序带着三套布局编成 0 字节、工作组 1×1×1；拆完之后假传输的 6 个分配全部销毁。改动的四个单元按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行（ARM64 的 `panvk_d3d12_shader.c` 另编一次同样 0 警告）。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,607,680 字节（与基线相同，增大 0），仍只导出 `OpenAdapter12`。子项目检查 `d3d12-subprojects.ps1 -Check` 末行 `subprojects ok`，退出码 0。 |
| 2026-11-09 | —（未上板） | 四个重映射回调接上之后，带根签名的语料都编成非空二进制：根 UAV 128 字节（推常量 8）、根 CBV 128（16）、根常量 128（24）、表里的结构化 SRV 128（4）、原始 UAV 128（4）、类型化 UAV 256（4）、space1 的无界数组 128（4）；cs_wave 5248 字节、工作组 8×8×1（8）。cs_empty 仍是 0 字节，推常量 0。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,352,064 字节（比基线增大 5,632），仍只导出 `OpenAdapter12`。子项目检查末行 `subprojects ok`，退出码 0；`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。 |
| 2026-11-09 | —（未上板） | 偏移数组与计数器绑定接上之后：cs_table_typed 256 字节、cs_counter 256 字节，两者推常量 4 字节，其余语料的字节数与上一条相同。绑定单测核对 `offset_binding` 与 `counter_binding` 的取值（第 2 套 0 号、堆内偏移与表偏移字同 buffer 绑定、类型 SSBO 与 `IDENTITY`）与字节位置的换算，0 项失败。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,353,088 字节（比上一条增大 1,024），仍只导出 `OpenAdapter12`。改动的三个单元按原命令加 `/WX` 另编：退出码 0、`warning:` 0 行。子项目检查末行 `subprojects ok`，退出码 0；`%TEMP%` 的 `MEM????.tmp` 在运行前后都是 178 个。 |
| 2026-11-14 | —（未上板） | 绑定布局由三套扩为四套（新增第 3 套：静态采样器集合，2032 个绑定各 1 个采样器，阶段标志改 `VK_SHADER_STAGE_ALL`）之后：单测核对第 3 套逐绑定 `bindings[i].desc_idx == i`（绑定 i 的描述符在集合内存第 i × 32 字节）；带静态采样器的计算语料 `cs_static_sample`（1496 字节）与像素语料 `gfx_ps_sampler` 各编成非空二进制（128 与 896 字节）。不改第 3 套的十二份计算语料改前改后二进制逐份同大小（cs_empty 0、cs_wave 6144、cs_int64 512，其余 128～256）。x64 单测 214 条、`Ok: 214`、`Fail: 0`、`Skipped: 1`，退出码 0。ARM64 的 `-D3d12` 档构建退出码 0（既有警告都在别的单元），改动的编译单元 0 警告，`rk3588gpu_umd12.dll` 19,769,344 字节，仍只导出 `OpenAdapter12`。子项目检查末行 `subprojects ok`，退出码 0。 |
| 2026-11-14 | —（未上板） | 改动的两个编译单元（`src/panfrost/vulkan/panvk_d3d12_shader.c`、`panvk_d3d12_gfx_shader.c`，ARM64 档各编一份，带 `-DPAN_ARCH=10`）按 `ninja -t commands` 取原命令、末尾加 `/WX` 另编（放行别的单元既有的 `-Wunused-function` 与 `-Wc23-extensions` 两条）：各退出码 0、`warning:` 0 行。上一条记录的"ARM64 构建 `warning:` 0 行"按"改动的编译单元 0 警告"口径更正：构建档不开 `/WX`，构建日志没有 `warning:` 行不等于改动的单元 0 警告。 |
| 2026-11-29 | —（未上板） | 偏移绑定改为不在堆里（`use_heap` 为假、堆内偏移与根常量字为 0）之后：`cs_table_structured_f16` 配开发板实测的根签名形状译成功（改前报 `SSBO offset buffer must be a bindless buffer.`）；类型化缓冲、计数器、4 字节对齐的原始缓冲与堆里的两份语料的 SPIR-V 改前改后大小与摘要相同。`d3d12_dxil_bindings_test` 与 `d3d12_shader_dxil_test` 各 0 项失败。 |
| 2026-11-29 | 30.0.1129.801 | 整合探针通过（两个架构）：`-sm6` `RESULT pass=62 fail=0 exit=0`，`-pso` 两次 16/0，`-gfx` 两次 12/0，`-gts` 60/0，`-gsh` 26/0，`-cache` 22/0；驱动日志 `0x887A0020` 0 行。本模块没有单独的开发板项 |

## 术语

本节术语见 [README.md](README.md) 的术语表。
