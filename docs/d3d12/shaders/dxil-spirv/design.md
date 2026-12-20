# dxil-spirv 接入的设计

上级：[dxil-spirv 接入](README.md)。来源、许可与复制命令见 [reference.md](reference.md)。

## 构建何时带上翻译库

当 meson 选项 `panfrost-d3d12` 为真时，`src/panfrost/meson.build` 进入 `d3d12` 子目录。`d3d12/meson.build` 在此时调用 `subproject('dxil-spirv')`，取出变量 `dxil_spirv_dep`，放进静态库 `d3d12umd_fe` 的依赖。

当选项为假时，不进入 `d3d12` 子目录，也不配置翻译库。Vulkan 驱动那一档的编译单元与链接行不变。

构建参数带 `--wrap-mode=nodownload`。子项目目录里已经有 `meson.build` 时，meson 直接用该目录，不克隆。因此源码要先复制到位。`.wrap` 记录上游地址、复制时的提交与 `depth = 1`，供以后对照，不在这次构建里下载。

翻译库自己的 `meson.build` 再调用 `subproject('dxbc-spirv')`，选项为 `enable_sm3=false`、`enable_sm5=true`、`enable_spirv=false`。dxbc-spirv 的目录在主项目的 `subprojects/dxbc-spirv`。meson 配置子项目时，子项目再要的子项目从主项目的 `subprojects` 取。

## 导出

翻译库的 C 接口在 `dxil_spirv_c.h`。没有定义 `DXIL_SPV_EXPORT_SYMBOLS` 时，`DXIL_SPV_PUBLIC_API` 为空，函数不带 `dllexport`。`rk3588gpu_umd12.dll` 的模块定义文件列出的名称是 `OpenAdapter12`。

静态库里的对象，在 DLL 已经收进的源文件引用它的符号时才进入 DLL。`d3d12_shader_dxil.c` 调用翻译接口。驱动入口不调用 `d3d12_shader_dxil_translate`，因此这个编译单元不进入 DLL。单测 `d3d12_dxil_spirv_smoke_test` 调用 `dxil_spv_get_version` 与 `dxil_spv_converter_supports_option`。`d3d12_shader_dxil_test` 调用翻译。

子项目传入 `werror=false`。当翻译库按它自己的警告等级编译并产生警告时，构建不因此停止。本项目新写的文件另按警告即错误核对，见 [testing.md](testing.md)。

## 翻译选项

转换器的选项由 `d3d12_shader_dxil.c` 的 `add_common_options` 设置，计算与图形两条路径共用同一组。翻译库的接入只负责把库链进驱动，选项的内容属于被翻译的着色器语义，写在 `D12-SM6` 下的各小模块文档里。

| 类别 | 选项 | 设置 |
|---|---|---|
| 恒设 | `PHYSICAL_STORAGE_BUFFER`、`SSBO_ALIGNMENT`（4 字节）、`SCALAR_BLOCK_LAYOUT`、`BINDLESS_TYPED_BUFFER_OFFSETS`、`BINDLESS_OFFSET_BUFFER_LAYOUT`、`PHYSICAL_ADDRESS_DESCRIPTOR_INDEXING`、`SUBGROUP_PROPERTIES`（上下限都是 16）、`TYPED_UAV_READ_WITHOUT_FORMAT` | 翻译前恒加 |
| 按设备能力 | `MIN_PRECISION_NATIVE_16BIT`、`SHADER_I8_DOT`、`DENORM_PRESERVE_SUPPORT` | 能力为真时加，见 [SM 6.1～6.4 其它](../../sm6/sm61-64/design.md) |
| 计算导数 | `COMPUTE_SHADER_DERIVATIVES`（恒加，`supports_nv` 假、`supports_khr` 取线性组能力）、`COMPUTE_SHADER_DERIVATIVES_QUAD`（四元组组能力为真时加） | 见 [SM 6.6～6.8 其它](../../sm6/sm66-68/design.md) |
| 四元组控制 | `QUAD_CONTROL_RECONVERGENCE`（两项能力都为真时加，`force_maximal_reconvergence` 假） | 见 [SM 6.7](../../sm6/sm67/design.md) |
| 不设 | `STRICT_HELPER_LANE_WAVE_OPS`、`SUBGROUP_PARTITIONED_NV` | 严格辅助线程是翻译库的缺省行为；PanVK 没有 `VK_NV_shader_subgroup_partitioned` |
| 不透明度微图 | `OPACITY_MICROMAP`：`trace_ray_enabled` 取这条管线的管线配置是否带 `ALLOW_OPACITY_MICROMAPS`，`ray_query_force_omm_execution_mode_in_legacy_sm` 恒假 | 只在导出的翻译里设，见[光线追踪的设计](../../advanced/raytracing/design.md)的"不透明度微图" |

每次设置的选项由 `add_option` 判断库是否接受，库拒绝时翻译失败并写出选项名。不透明度微图一项置位之后，翻译库只对 `TraceRay` 一侧发出 `SPV_KHR_opacity_micromap` 与能力 5381，对光线查询无影响：本驱动用 `VK_EXT_opacity_micromap`，启用它之后处理光线查询不需要给入口加 `OpacityMicromapIdKHR` 执行模式，因此第二项恒假。自检与接口的其余部分见 [reference.md](reference.md)。

翻译出的码流声明的 SPIR-V 能力由编译入口逐条核对：内部逻辑设备启用的扩展决定哪些能力可用。层级 1.2 的两条能力（`ShaderInvocationReorderEXT` 5388 与 `RayTracingOpacityMicromapEXT` 5381）不另写例外，随 `VK_EXT_ray_tracing_invocation_reorder` 与 `VK_EXT_opacity_micromap` 的启用一起放行，与其余能力走同一张表。

## 复制进去的范围

`mesa/tools/d3d12-subprojects.ps1` 做三件事：

1. 把 dxil-spirv 复制到 `<源码树>\subprojects\dxil-spirv\`。范围是 `meson.build` 列出的源文件、包含目录 `bc`、`debug`、`util`、`third_party/bc-decoder`、`third_party/glslang-spirv`，以及这些文件以引号包含、且能在源码树里找到的头。同时复制 `LICENSE.MIT`。不复制 `.git`、`reference`、`reference-dxbc`、`shaders`。
2. 把 dxbc-spirv 复制到 `<源码树>\subprojects\dxbc-spirv\`。不复制 `.git`。
3. 把本机 Vulkan SDK 的 `Include\spirv\unified1\` 复制到 `subprojects\dxil-spirv\third_party\spirv-headers\include\spirv\unified1\`。翻译库的包含目录指向这里的 `spirv.hpp`。浅克隆里的 `third_party/spirv-headers` 是空目录，不从那里复制。

每处写 `SOURCE.txt`。字段见 [reference.md](reference.md)。

翻译库的 `meson.build` 还写了 `include_directories('subprojects/dxbc-spirv')`。这个变量没有交给编译目标，但 meson 在配置时要求该目录存在，不存在就停止配置。脚本因此在 `subprojects/dxil-spirv/subprojects/dxbc-spirv` 建一个目录连接，指向主项目的 `subprojects/dxbc-spirv`。这一步不改翻译库的源文件。

## 本项目对翻译库的补丁

翻译库的源码按上一节原样复制；本项目需要而上游没有的改动写成补丁，随 mesa 树提交在 `subprojects/packagefiles/<库名>/*.patch`（`subprojects/.gitignore` 放行 `packagefiles/`；同目录的 `.gitattributes` 把补丁设为 `text eol=lf`，以 LF 保存、以 LF 检出）。`mesa/tools/d3d12-subprojects.ps1` 复制之后按文件名的序数次序逐个 `git apply`，`SOURCE.txt` 每个补丁记一行名字与 sha256；`-Check` 核对记下的补丁与补丁目录一一对应、sha256 相同、每个补丁能反向打（即已经打上）。补丁目录不存在或没有补丁时不打、不记，结果与没有补丁时相同。

- 行尾：`ext-src` 下的原件仓库按本机 `core.autocrlf` 检出，可能是 CRLF 也可能是 LF。脚本打每个补丁之前把补丁涉及的文件规范成 LF，`git apply` 与 `-Check` 的反向核对都以 `-c core.autocrlf=false` 运行，补丁因此与原件的行尾无关（CRLF 原件与 `core.autocrlf=false` 克隆出的 LF 原件两种都实测能打上、`-Check` 都是 `subprojects ok`）。
- 静默跳过：`git apply` 在某个仓库里运行时按该仓库的根目录解释补丁路径，跳过不在当前目录下的文件（输出 `Skipped patch`，退出码仍是 0）；环境里的 `GIT_DIR`、`GIT_WORK_TREE`、`GIT_INDEX_FILE` 同样改变它找仓库的方式。脚本开头清掉这三个变量，运行 `git apply` 时把 `GIT_CEILING_DIRECTORIES` 设成翻译库目录的上一级，并加 `--verbose`：退出码非 0、输出含 `Skipped patch`、或补丁里有文件没有 `Applied patch <文件> cleanly.`（`-Check` 时是 `Checking patch <文件>...`）都判失败。
- 不留半成品：复制、打补丁与写 `SOURCE.txt` 都先在 `subprojects\.d3d12-subprojects.stage` 里做，全部成功后才删掉旧目录、换上新目录；任何一步失败时删掉暂存目录、末行 `missing: ... (subprojects left unchanged)`、退出码 1，原有的两个目录不动。对打过补丁的目录再次运行，结果相同。
- 编译期核对：每个补丁在 `dxil_spirv_c.h` 定义一个标记宏（下表），`src/panfrost/d3d12/d3d12_shader_dxil.c` 缺任何一个时以 `#error "dxil-spirv lacks packagefiles patch; run mesa/tools/d3d12-subprojects.ps1"` 停止。其他 mesa 工作树的 `subprojects\dxil-spirv` 是没打补丁或少打补丁的旧拷贝时，编 D3D12 驱动在这里报错，先在该树运行一次脚本。
- 补丁之间的上下文不重叠：`-Check` 对每个补丁单独做反向核对，后一个补丁改了前一个补丁的上下文行时，前一个的反向核对失败。两个补丁改同一个文件时，改动处至少相隔前一个补丁的 3 行上下文（`dxil_spirv_c.h` 里 0002 的标记宏放在版本号之后，0001 的放在接口版本号之后）。
- 补丁里的代码注释只用 ASCII 英文：MSVC 按本地代码页读源文件，非 ASCII 字符报 C4819。

现有的补丁：

| 库 | 补丁 | 内容 |
|---|---|---|
| dxil-spirv | `0001-geometry-input-patch.patch` | 几何段收未细分的补丁作输入（`InputPatch<T, N>`，N 为 1～32）。`dxil.hpp` 的 `InputPrimitive` 加 `ControlPointPatch1`（8）与 `ControlPointPatch32`（39）；`dxil_converter.cpp` 的几何段输入图元是补丁时不写输入图元的执行模式，`stage_input_num_vertex` 取控制点数（输入数组按它声明，`dxil_spv_converter_get_patch_vertex_count` 交出它）；`bc/module_dxbc_ir.cpp` 把 dxbc-spirv 的补丁输入（`ePatch + N`）换成 `ControlPointPatchN`；`dxil_spirv_c.h` 定义标记宏 `DXIL_SPV_GPU_WIN_GS_INPUT_PATCH`。用法见[几何着色器的设计](../../gs-tess-so/geometry/design.md)的"未细分的补丁作几何段输入" |
| dxil-spirv | `0002-dxil-udiv-operand-type.patch` | DXIL 的 UDiv 运算（`dx.op.binaryWithTwoOuts.i32`，操作码 43）按被除数的类型生成除法与取余的辅助函数；`dxil_spirv_c.h` 定义标记宏 `DXIL_SPV_GPU_WIN_DXIL_UDIV`。原因见下文"SM 5 着色器转出的 DXIL 里的 UDiv" |

dxbc-spirv 没有补丁：本驱动的 DXBC 着色器经 dxil-spirv 的 DXBC 前端（`bc/module_dxbc_ir.cpp`）译成 SPIR-V，只用 dxbc-spirv 的解析与中间表示；dxbc-spirv 自己的 SPIR-V 后端（`spirv/spirv_builder.cpp`，对补丁输入的几何段走 `dxbc_spv_unreachable`）不在这条路径上。dxbc-spirv 的解析已认 `dcl_inputprimitive patchN`（`dxbc/dxbc_types.cpp` 换成 `ePatch + N`）。

### SM 5 着色器转出的 DXIL 里的 UDiv

- 应用交给 D3D12 运行时的 SM 5 DXBC，运行时先转成 DXIL 再交 `pfnCreateComputeShader`（开发板实测：DirectML 的 GEMM 着色器原件是 `cs_5_0` 的 DXBC 容器，8840 字节；驱动收到的是程序版本 `0x00050060`、7696 字节的 DXIL 程序，用户态驱动日志记作 `cs_6_0, 7696 bytes`）。转出的 DXIL 把 DXBC 的 `udiv`（商与余数两个结果）写成 `dx.op.binaryWithTwoOuts.i32(i32 43, a, b)`，返回 `dx.types.twoi32`，第 0 项是商、第 1 项是余数。dxc 编出的 DXIL 用 LLVM 的 `udiv` 与 `urem`，不出现这个运算。
- 原库 `opcodes/dxil/dxil_arithmetic.cpp` 的 `emit_dxbc_udiv_instruction` 把调用的返回类型（结构体）交给 `build_udiv_umod`（`spirv_module.cpp`）当作辅助函数的类型；后者取标量位宽时 glslang 的 `getScalarTypeWidth`（`third_party/glslang-spirv/SpvBuilder.h` 第 198 行）断言 `getTypeClass(scalarTypeId) == OpTypeInt || getTypeClass(scalarTypeId) == OpTypeFloat`。补丁改取第 1 个操作数（被除数，`i32`）的类型；结果仍按两个 32 位无符号整数拼成二维向量，`extractvalue` 按分量取商与余数，与同文件 IMul、UMul 的写法相同。辅助函数在除数为 0 时商与余数都回 `0xFFFFFFFF`，与 D3D 的 `udiv` 相同。
- 上游：本机 `ext-src\dxil-spirv` 是浅克隆，与子项目同一提交（[reference.md](reference.md) 的 `SOURCE.txt`），其中没有这项改正；更新的上游提交没有核对（未联网）。
- DXBC 一路（驱动收到 DXBC 令牌流时）不经过这个运算：dxbc-spirv 的 `eUDiv` 在 `bc/module_dxbc_ir.cpp` 里转成 LLVM 的 `udiv`。

## 翻译库内的断言

翻译库（dxil-spirv、glslang 的 SPIR-V 构造器、dxbc-spirv）带断言编译：遇到内部不变式不成立时 C 运行库把断言文本写到标准错误，再调用 `abort()`，进程以 `0xC0000409` 结束。驱动把翻译库的解析（`dxil_spv_parse_dxil`、`dxil_spv_parse_dxil_blob`）、建转换器（`dxil_spv_create_converter`）与转换（`dxil_spv_converter_run`）三步放在 `d3d12_abort_guard_run` 里调用（`src/panfrost/d3d12/d3d12_abort_guard.c`）：

- `abort()` 先调用 SIGABRT 的处理函数，处理函数返回后才结束进程；`raise` 把处理函数复位为 `SIG_DFL`，在放开信号锁之后才调用它；本模块的处理函数在 `longjmp` 之前重新装上自己，其余仍在保护区内的线程随后的 `abort()` 照样拦得住 [参考: C:\Program Files (x86)\Windows Kits\10\Source\10.0.26100.0\ucrt\startup\abort.cpp:61-81] [参考: C:\Program Files (x86)\Windows Kits\10\Source\10.0.26100.0\ucrt\misc\signal.cpp:462-541]。保护区内本线程的 `abort()` 由处理函数 `longjmp` 回到 `d3d12_abort_guard_run`，这一步按失败返回。
- 翻译按失败返回，原因行 `d3d12_shader_dxil_translate: <parse|convert> failed: dxil_spv_result=-2, hash=<哈希>, reason=the translation library aborted in <parse|convert> (an assertion inside the library failed; its text is on standard error), the shader is rejected, the parsed blob and converter objects are leaked and the process continues`；同一阶段的同一原因全进程只写第一行，其后只计数（原因串不含哈希）；断言文本在它之前由 C 运行库写到标准错误。建管线状态回 `E_INVALIDARG`，进程继续运行。
- 被打断的库对象（解析结果、转换器）停在中途，不再使用、不释放；翻译库的线程分配器上下文仍然正常结束，它管理的内存一次释放。泄漏只有这两个对象本身。
- 处理函数只在有线程处于保护区内时装着，最后一个线程离开时放回原来的处理函数。x64 的驱动 DLL 用私有 UCRT；ARM64 与 x86 用系统共享的 `ucrtbase.dll`，处理函数在保护期间对全进程生效，这期间别的线程的 `abort()` 交给原来的处理函数（是函数时）后照原行为结束进程。
- 错误模式为消息框时（共享 UCRT 下的窗口程序），C 运行库在调用 `abort()` 之前先弹出断言消息框，拦截在消息框关闭之后才生效。控制台程序（探针）写标准错误，不弹框。
- 拦截之外的中止（`__fastfail`、访问违例、翻译之后 PanVK 编译里的断言）不在本模块范围。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 先复制到 `subprojects`，源码不提交 | 当构建使用 nodownload 且目录里已有 `meson.build` 时，meson 直接用该目录，不克隆。因此 wrap 记录上游与提交 | 把第三方源码提交进 mesa；构建时从网络克隆 | `subprojects/.gitignore` 放行的是 `*.wrap` 与 `packagefiles/` |
| dxbc-spirv 放在主项目的 `subprojects` | 翻译库调用 `subproject('dxbc-spirv')`。meson 从主项目的 `subprojects` 取子项目的子项目 | 放在 `dxil-spirv/subprojects` 里、不在主项目的 `subprojects` | [参考: ext-src\dxil-spirv\meson.build:98-106] |
| 用目录连接满足 `include_directories('subprojects/dxbc-spirv')` | 该目录不存在时 meson 停止配置。变量没有被目标使用。连接使该目录存在，配置才能通过 | 修改翻译库的 `meson.build` | [参考: ext-src\dxil-spirv\meson.build:100-102] |
| 翻译库的改动写成补丁，由复制脚本打上 | 上游没有本项目要的功能（补丁输入的几何段）；补丁随 mesa 树提交，各工作树用同一个脚本得到同一份源码，`SOURCE.txt` 与 `-Check` 能核对打了哪些补丁 | 改 `ext-src` 下的原仓库（各工作树共用，来源与上游提交对不上）；把改过的翻译库整份提交进 mesa | 本节"本项目对翻译库的补丁" |
| UDiv 的改正写成本地补丁 0002 | 本机的上游浅克隆与子项目同一提交，没有这项改正；补丁只改一行类型的取法，与同文件 IMul、UMul 的写法一致 | 在驱动一侧改写 DXIL（要重写位码，范围大于一行改正） | 本节"SM 5 着色器转出的 DXIL 里的 UDiv" |
| 翻译库内的断言由驱动以 SIGABRT 处理函数加 `longjmp` 拦下 | 不改翻译库的构建方式，dxil-spirv、glslang 与 dxbc-spirv 三处的断言一并覆盖；断言仍然检查，文本仍然写到标准错误 | 翻译库编译期关闭断言（不变式不成立时继续执行，生成无效的 SPIR-V 或在后面崩溃，驱动没有校验 SPIR-V 的手段）；把断言换成 C++ 异常（dxbc-spirv 以 `cpp_eh=none` 编译，要改三个库的断言宏与构建） | 本节"翻译库内的断言" |
| SPIR-V 头取本机 Vulkan SDK 的 `spirv.hpp` | 浅克隆没有 spirv-headers 子模块。SDK 这份头的 `SPV_VERSION` 是 `0x10600`，修订 1 | 下载翻译库固定的 spirv-headers 提交 | [参考: C:\VulkanSDK\1.4.363.0\Include\spirv\unified1\spirv.hpp:40-41] |
