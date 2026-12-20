# 图形阶段编译的设计

上级：[图形阶段编译](README.md)。接口、日志行与计数见 [reference.md](reference.md)。

本模块实现像素、顶点、几何、外壳、域、网格与放大七种图形阶段的着色器对象与图形翻译入口，以及 PanVK 一侧的七段编译与链接；图形管线状态的组装在 `pfnCreatePipelineState` 里调用这些入口。变体键的位置号表由[阶段链接与插值](../linkage/design.md)算。外壳与域两种阶段的接线归[外壳与域着色器](../../gs-tess-so/tessellation/design.md)；网格与放大两种阶段的入口与两组网格签名归[网格与放大着色器](../../advanced/mesh-shaders/design.md)。三种入口的对象与校验用同一份实现。

## 为什么多种种类共用一个对象布局

多种着色器的建着色器入口共用 DDI 的原型与参数结构 `D3D12DDIARG_CREATE_SHADER_0026`（[对照 DDI](reference.md)的"对照 DDI"一节）。参数结构里的字段对各阶段相同：根签名句柄、代码、签名、`Flags`、库引用与代码哈希；顶点、几何与像素取联合体的标准签名两组，外壳与域取细分签名三组（归[外壳与域着色器](../../gs-tess-so/tessellation/reference.md)）。对象里要保存的输入也相同；区别只在程序头的种类、入口接受的种类与签名组数。

因此各阶段用同一个对象结构、同一个私有大小函数与同一份校验。各创建入口只在核对入口种类时不同；`pfnCalcPrivateShaderSize` 与 `pfnCalcPrivateTessellationShaderSize` 没有入口，分别按程序头的种类接受基本四种与外壳、域两种。代价是对象头里多存一个种类字段；好处是计算路径的对象与计算路径的行为不变。

## 什么时候建对象、什么时候翻译

开发板实测的次序是：`pfnCalcPrivateShaderSize` → 对应的建着色器入口 → `pfnCalcPrivatePipelineStateSize` → `pfnCreatePipelineState` → `pfnDestroyShader`。管线状态建成之后运行时立即销毁着色器对象。因此翻译与编译只能在管线状态的创建里做，着色器对象只保存输入：整段代码、两组签名条目的副本、根签名句柄、`Flags`、`ShaderCodeHash`、程序版本与种类。

由此有两条约束：

- 着色器对象不得引用运行时的 `pShaderCode`：创建返回之后运行时可能立即释放该缓冲。对象里放一份代码副本。
- 对象不得引用 `IOSignatures.Standard` 指向的条目数组：运行时给的签名数组同样可能被释放。对象里放两组条目副本。

## 私有内存与签名副本

运行时按 `pfnCalcPrivateShaderSize` 的返回值分配私有内存，随后的创建入口在这块内存里就地构造对象。两处用同一个函数算大小。

| 部分 | 大小 | 对齐 |
|---|---|---|
| 对象头 | `sizeof(struct d3d12_shader)`，8 的倍数 | 运行时给的私有内存 |
| 代码副本 | 整段代码的字节数，按 8 字节向上取整 | 紧接对象头 |
| 输入签名条目 | 输入条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)`（每条 20 字节） | 紧接代码副本 |
| 输出签名条目 | 输出条目数乘 `sizeof(D3D12DDIARG_SIGNATURE_ENTRY_0012)` | 紧接输入签名条目 |

签名条目必须复制，不能只记指针。DDI 对签名的说明是：一组签名是共用该签名的各阶段的寄存器的并集，可以是某个着色器实际读写的超集；图形阶段编译要按全部寄存器重排输入输出，因此链接阶段需要完整的两组条目，而运行时给的数组不保证在创建返回之后仍然有效。

开发板实测的内部顶点着色器给出 `in=0 out=1`，程序 1064 字节，因此它的私有大小是对象头、按 8 字节取整的 1064 字节与一条 20 字节输出条目之和。计算着色器的两份签名都是 0 项，因此计算着色器的私有大小与加入签名副本之前相同。

## 入口种类与程序头的核对

程序头由 `d3d12_dxil_program.h` 的纯函数读出（[DXIL 容器](../../shaders/dxil-container/README.md)）。DXIL 程序版本的低 16 位接受 6.0～6.6，5.1 与 6.7 及以上拒绝，位码必须以 `BC C0DE` 开头；DXBC 容器里有 `DXIL` 部分时取该部分再按程序头校验。种类的规则分两处：

- `pfnCalcPrivateShaderSize` 没有入口。它按程序头高 16 位接受像素（0）、顶点（1）、几何（2）与计算（5），其余种类写原因并返回 0。开发板实测运行时在 `RK_D3D12_LEVEL=11_0` 上建设备时用它查一个 `vs_6_0` 程序的大小；它若继续假定计算阶段，会返回 0，运行时随后移除设备。
- 四个创建入口各收自己的一种。入口种类与程序头种类不符时，原因串写出对象、两个种类与程序版本，返回 `E_INVALIDARG`。运行时不把种类不符的代码当作可建的着色器；这样管线状态在取对象时不会取得种类不对的代码。

## 签名条目的字段

`D3D12DDIARG_SIGNATURE_ENTRY_0012` 的五个字段按 WDK 头的顺序为：

| 字段 | 含义 |
|---|---|
| `SystemValue` | 系统值；没有系统值时是 `D3D10_SB_NAME_UNDEFINED`（0） |
| `Register` | 寄存器号 |
| `Mask` | 分量掩码，低 4 位分别是 x、y、z、w |
| `RegisterComponentType` | 分量类型；3 是 32 位浮点 |
| `MinPrecision` | 最小精度；0 是缺省精度 |

开发板实测的内部顶点着色器只有一个输出条目：`SystemValue=1`（`SV_Position`）、`Register=0`、`Mask=0xf`、`RegisterComponentType=3`、`MinPrecision=0`。`_0012` 版本另有一个 `Stream` 字节，条目按原样复制，本驱动不在对象层校验流号。

创建入口在复制之前核对两组条目：项数非 0 而指针为空，或条目所在的连续内存读不满项数乘条目大小，都写原因并回 `E_INVALIDARG`。原因串写方向、项数、指针与可读字节数。项数为 0 时不看指针。

## 拒绝与返回码

`pfnCalcPrivateShaderSize` 拒绝时回 0，运行时不分配私有内存。创建入口用同一份判断再拒绝一次，写出原因并经 `pfnSetErrorCb(hRTDevice, hr)` 把错误交给运行时：

| 条件 | 回给运行时的码 |
|---|---|
| 程序头被拒绝（空指针、长度、种类不在 0、1、2、5、着色器模型、位码魔数、只有令牌流） | `E_INVALIDARG` |
| 入口种类与程序头种类不符 | `E_INVALIDARG` |
| 签名条目数与指针不符 | `E_INVALIDARG` |
| `LibraryReference.hLibrary` 非空 | `E_NOTIMPL` |
| 设备或对象句柄为空 | `E_INVALIDARG`（设备为空时只写日志，没有回调可调） |

`LibraryReference.hLibrary` 非空表示代码取自管线库。管线库归 `D12-CACH`，它没有实现时运行时无法获得库句柄；这里回 `E_NOTIMPL` 而不是 `E_INVALIDARG`，因为参数的形式没有错。

私有内存的清零在拒绝检查之后：拒绝的调用不写运行时的私有内存。运行时若在失败的创建路径上仍调用 `pfnDestroyShader`，对象头里的建成标记不是常量，销毁只写一行原因，不改计数。

## 日志

每一类拒绝有固定的原因键，第一次写全文（对象、字段与取值），之后只计数。计算着色器的建成行与只收计算着色器时逐字相同；顶点、几何与像素的建成行另写程序版本与两组签名的项数，见 [reference.md](reference.md) 的"日志行"。

详细开关下，参数行逐条写出两组签名：每一条写成 `in[<序号>]` 或 `out[<序号>]` 后接五个字段。项数为 0 时不写该组，行里仍保留 `in=<项数> out=<项数>` 一段。

## 图形三阶段的翻译入口

计算阶段继续走 `d3d12_shader_dxil_translate`，签名、选项、四个资源回调与结果的处理都不变。图形三阶段走 `d3d12_shader_dxil_translate_gfx`，两个入口共用内部的 `translate_impl`：同一次解析、同一套八个通用选项、同一份根签名与推常量设置、同样的 SPIR-V 与入口名复制；像素阶段另设三个输出的翻译选项（归[像素着色器系统值](../ps-sysvals/design.md)的"三个输出选项"：降为辅助线程恒设，双源混合与光栅器采样数由调用方按混合状态与采样描述经参数传入，与变体键的同名字段一致）。区别只有三处：

- 图形入口按程序头的种类接受像素（0）、顶点（1）与几何（2），其余种类在解析之前拒绝；计算路径不检查种类，与改动之前相同。
- 两个入口都不做系统值检查（图形管线状态在翻译之前按 DDI 签名条目做）；资源不预先拒绝，四个回调按翻译库在绑定里给出的阶段交给映射函数，映射失败按翻译失败处理。
- 图形入口不取工作组三维（那是计算才有的），结果的三个维度保持 0；计算路径照旧取。

结果的 `stage` 是程序头高 16 位的种类，两条路径都填。`unsupported` 只在图形入口的"本段不做"类拒绝里置真，计算路径恒为假（结果结构由 `memset` 清零）。

## 图形各段的位置号

照参考实现 vkd3d-proton 的 `vkd3d_shader_compile_dxil` 装回调 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:1600-1630]：

- 顶点输入装只回起始行的回调（vkd3d-proton 的 `dxil_input_remap` [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:404-410]），位置号就是输入寄存器号；与不装时翻译库的缺省相同 [参考: ext-src\dxil-spirv\dxil_spirv_c.cpp:244-247]。
- 阶段输入与阶段输出不装回调。翻译库按 DXIL 元数据的起始行与起始列给位置号与分量号 [参考: ext-src\dxil-spirv\dxil_converter.cpp:5047]、[参考: ext-src\dxil-spirv\dxil_converter.cpp:5809]，这就是 D3D 的寄存器直连，顶点输出与像素输入因此对上。vkd3d-proton 只给网格着色器与网格之后的像素着色器装这两个回调 [参考: ext-src\vkd3d-proton\libs\vkd3d\state.c:3105-3113]。网格管线的每图元像素输入同样不走回调：阶段链接按寄存器号与掩码对位，编译入口把对上的像素输入标成 `per_primitive`，见[网格与放大着色器](../../advanced/mesh-shaders/design.md)的"内部编译、阶段掩码与链接"。
- 像素输出全是 `SV_Target`，翻译库按语义索引定位置号。

不装阶段输入回调时，翻译库也不把片元着色器的 SPIR-V 版本强制提到 1.4（它只在装了阶段输入回调时这样做 [参考: ext-src\dxil-spirv\dxil_spirv_c.cpp:299-301]）；`Location` 与 `Component` 不受影响。

`SV_Position` 等系统值由翻译库发 Vulkan 的内建变量，不经位置号：顶点的输出是 `Position`，像素的输入是 `FragCoord`。几何段的输入与输出同一条规则：用户语义按寄存器与分量对位，`SV_Position`、`SV_PrimitiveID` 等系统值发内建变量。插值修饰由翻译库按 DXIL 元数据（DXBC 是令牌流的 `dcl_input_ps` 声明）发出。

单入口程序不需要 `dxil_spv_converter_set_entry_point`：不设时翻译库取位码里的唯一入口。参考实现只在管线库的导出上按名字设入口 [参考: ext-src\vkd3d-proton\libs\vkd3d-shader\dxil.c:2008]。

## PanVK 一侧的七段编译与链接

翻译之后，给出的各段的 SPIR-V 交给编译接入的图形入口 `panvk_d3d12_internal_gfx_shader_compile`（mesa 的 `src/panfrost/vulkan/panvk_d3d12_gfx_shader.c`）。它做一次编译，输入是七段中给出的各段（顶点管线至多五段；网格管线为任务、网格与片元三段，任务段与片元段可空）的码流、同一组四套描述符集布局、推常量字节数与图形状态子集，输出各段 PanVK 着色器对象、顶点段与片元段的二进制字节数、共享内存字节数与顶点段是否写点大小。外壳与域两段的约束（0 个输出控制点、细分特性的拒绝）见[外壳与域着色器的设计](../../gs-tess-so/tessellation/design.md)；任务与网格两段的阶段掩码与每图元输入见[网格与放大着色器](../../advanced/mesh-shaders/design.md)。

步骤与计算入口相同，只是按给出的段数取 NIR：

1. 各段各按自己的阶段取 NIR 与 SPIR-V 选项，各调一次 `vk_spirv_to_nir` 与 `preprocess_nir`。入口名是 SPIR-V 模块里的 `main`。
2. 填给出的各段各一份 `vk_shader_compile_info`：阶段各不同；每段的 `next_stage_mask` 指向实际给出的下一段（任务段是网格段；网格段是片元段；顶点段有外壳段时是外壳，没有外壳与域段而有几何段时是几何，再没有则片元）；四套布局同一组；推常量各一条范围。两段以上时每份都带 `VK_SHADER_CREATE_LINK_STAGE_BIT_EXT`；没有任务段时网格段另带 `VK_SHADER_CREATE_NO_TASK_SHADER_BIT_EXT`。
3. 一次 `shader_ops->compile` 调用，着色器数 1 至 7，次序按 `vk_shader_cmp_graphics_stages`（顶点、外壳、域、几何、任务、网格、片元）。PanVK 的 `compile_shaders` 倒着遍历，先编片元段，再按相反的阶段次序编其余各段，把片元段编出的静态插值方式作为下一段编译的输入，链接因此在这一调用里完成。没有单独的链接入口，也不需要建 Vulkan 管线对象。几何段由 `panvk_nir_lower_gs.c` 降成计算作业。
4. 成功时取各段的变体。顶点段取硬件变体（`variants[0]`，实际绘制的那个），摘要另取 `info.vs.writes_point_size`；网格管线的网格段与放大段各交回对象；外壳、域、几何与片元段各交回对象；片元段的五项摘要（写深度、写模板、写覆盖、按采样执行、提前深度测试）取该段的 `pan_shader_info.fs`，见[像素系统值](../ps-sysvals/design.md)的"PanVK 一侧"。几何段的模拟与它的边界见[几何着色器的设计](../../gs-tess-so/geometry/design.md)。

只有顶点段时着色器数取 1、不带链接位。Vulkan 允许只有顶点段的图形管线，PanVK 的编译回调接受顶点段单独编；它只是取不到片元段的插值方式，绘制时从图形状态的 sysval 取同一组值。

编译所需的状态子集只包含 PanVK 编图形各段时真正读的两项：渲染通道状态的 `view_mask`（D3D12 恒为 0）与多重采样状态的 `sample_shading_enable`（D3D12 恒为假，因为没有 Vulkan 的 `sampleShadingEnable` 开关）。这一位为假不表示片元段不按采样编：像素着色器读 `SV_SampleIndex` 或按采样插值时，SPIR-V 前端自己置 `uses_sample_shading`，PanVK 只是再按这位置位一次（[像素系统值](../ps-sysvals/design.md)的"按采样执行"）。拓扑、渲染目标格式、采样数与 alpha 转覆盖只做合法性检查，不改变编出的二进制；光栅化描述只有填充模式一项（`wireframe`）进入编译，它只决定顶点段多不多编一份软件变体；深度模板描述没有字段进入编译。理由与字段表见[编译接入的设计](../../shaders/compile-hook/design.md)的"编译所需的状态子集"。

失败的原因与返回码：参数或状态不合法时返回 `VK_ERROR_INITIALIZATION_FAILED`，任一码流译不成 NIR 时返回 `VK_ERROR_UNKNOWN`，几何段非空而内部设备没有启用 `geometryShader`、外壳与域两段非空而内部设备没有启用 `tessellationShader`、网格段非空而内部设备没有启用 `meshShader`、任务段非空而内部设备没有启用 `taskShader` 时返回 `VK_ERROR_FEATURE_NOT_PRESENT`（都在译成 NIR 之前拒绝，PanVK 一次也不调），编译调用失败时原样返回编译器的 `VkResult`。PanVK 没有单独的链接入口，两段以上时的失败按链接失败写一行原因，只有顶点段时按编译失败写。各段对象由 `panvk_d3d12_internal_gfx_shader_destroy` 按片元、几何、域、外壳、网格、任务、顶点的次序收回。

## 点图元与点大小

D3D 没有点大小的概念，DXIL 也没有对应的语义；翻译库的 C 接口与转换器没有点大小选项：`dxil_spirv_c.h` 的选项表里没有对应项，转换器也不读这类语义（`subprojects/dxil-spirv/subprojects/dxbc-spirv/ir/ir.h` 的 `ePointSize` 属于另一套 IR 枚举，本驱动不使用）。

PanVK 在绘制点图元时补缺省值：`PAN_ARCH` 小于 13 时，若顶点着色器没有写点大小，绘制路径取 `primitive_size=1.0`；13 及以上硬件本身按 1.0 处理 [参考: mesa\src\mesa-26.0.8\src\panfrost\vulkan\csf\panvk_vX_cmd_draw.c:1336-1366]。后端只有在着色器自己写了 `gl_PointSize` 时才夹取并收窄（bifrost 的 `nir_lower_point_size`，`bifrost_compile.c` 的 `bifrost_postprocess_nir`；midgard 的同名调用）。

因此本段不在翻译里写点大小，编译接入也不在 NIR 一侧补：拓扑类型是否为点只进变体键，由管线状态把拓扑交给 PanVK 的图形状态；编译摘要给出顶点段的 `vertex_writes_point_size`（PanVK 编译结果里的 `info.vs.writes_point_size`），单元测试核对同一条顶点着色器在点与三角形两种拓扑下编出的二进制字节数相同、这一位都是假。驱动不报支持应用写点大小的能力（`polygonModePointSize=false` 等与 D3D 无关的项不涉及）。

单测的输入里，同形顶点着色器按点拓扑单独编一次（对应开发板实测的内部图形管线：只有顶点着色器、点拓扑、没有渲染目标），再与常量颜色像素按三角形拓扑一起编一次。

## 不支持的写法

- 阶段：图形入口接像素、顶点、几何、外壳、域、网格与放大七种，其余种类拒绝，结果的 `unsupported` 置真，管线状态返回 `E_NOTIMPL`。
- 系统值：图形管线状态在翻译之前按 DDI 签名条目的 `SystemValue` 调 `d3d12_shader_dxil_check_gfx_sysvals`，表与理由见[像素着色器系统值](../ps-sysvals/design.md)。翻译入口本身不查系统值，不读反汇编文本。
- 不进签名的系统值与设备不报的写法：译出的 SPIR-V 声明的能力由编译入口核对（[编译接入](../../shaders/compile-hook/design.md)）。
- 裁剪与剔除距离：PanVK 只在 v10 且几何着色器开关 `RK_VK_GS` 打开时报 `shaderClipDistance` 与 `shaderCullDistance`。设备不报这两项时，顶点段写或像素段读 `SV_ClipDistance`、`SV_CullDistance` 的着色器译出的 SPIR-V 声明 `ClipDistance` 或 `CullDistance` 能力（Vulkan 规定这两项能力分别要求这两个特性 [参考: ext-src/vulkan-docs/xml/vk.xml:35125-35126]），编译入口拒绝并写出能力名，图形管线状态回 `E_NOTIMPL`。`RK_VK_GS=0` 时设备因此不满足 D3D 功能等级 11_0 对裁剪与剔除距离的要求。

每段程序只解析一次：资源的根参数覆盖由四个回调在转换时核对，按类别的个数由回调在映射成功时累计进结果。

## 变体键

键（`d3d12_gfx_shader_key.h`）是纯数据：阶段、拓扑类型是否为点、像素的两个输出选项（双源混合、光栅器采样数），以及输入与输出两张表。阶段取像素 0、顶点 1、几何 2；有几何段时另有一份几何键，记几何的输入与输出两组表，没有几何段时留空，摘要因此与有几何段的管线不同。网格管线的键阶段取网格 13、放大取 14：放大键记放大段的输入与输出，网格键另把图元输出组记在第三张表。每个表项取自 DDI 签名条目：系统值、寄存器、掩码、分量类型、最小精度，以及由寄存器与掩码计算的位置号与分量号（[阶段链接与插值](../linkage/design.md)）。表不交给翻译入口；两个输出选项随翻译入口的参数交给翻译库。整份键的摘要（FNV-1a 64 位）只写进图形管线状态的对象摘要，用于核对两份管线状态的输入输出是否同形；建成行的 `position table` 只写顶点与像素两份的条数与 `linked`/`unwritten`，几何键的条数只进对象摘要。顶点键的输入表供顶点输入翻译按寄存器取 Vulkan 顶点属性的位置号。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 图形翻译另起一个入口，内部与计算共用一份实现 | 计算路径的签名、选项、日志与结果不变 | 在 `d3d12_shader_dxil_translate` 里按种类分路 | 计算管线的单测与核心级回归必须不变 |
| 资源在回调里按阶段映射，不预先拒绝 | 映射规则计算与图形共用一份（按可见性过滤）；预扫描与映射各写一份判断，同一份资源要过两道相反的门 | 转换之前按 `scan_resources` 预先拒绝 | 资源到绑定的映射见[图形资源访问降低](../gfx-lowering/design.md) |
| 只装只回起始行的顶点输入回调，不装阶段输入输出回调 | 翻译库的缺省就是寄存器直连；参考实现对顶点到像素同样不装 | 由变体键查表给回调（写回的值与缺省相同，却要另读签名元数据，解析失败使合法管线失败） | vkd3d-proton 的 `vkd3d_shader_compile_dxil` 与网格阶段的 IO 映射；网格管线的每图元输入由阶段链接按寄存器与掩码单独标注 |
| 像素输出不装回调 | `SV_Target` 的位置号就是语义索引，翻译库直接定 | 装阶段输出回调 | 翻译库对 `Target` 不走回调 |
| 点大小不在翻译里写 | PanVK 在绘制点图元时补 1.0，后端只在应用写了大小才夹取 | 在 SPIR-V 或 NIR 里补 `gl_PointSize` | 开发板目标架构是 Valhall（`PAN_ARCH` 10） |
| 键只取 DDI 签名条目 | 不读代码就没有解析失败一类的拒绝；摘要只用于核对同形 | 键里保存语义名与插值方式 | [SDK: um/d3d12umddi.h:2078-2087] |

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 各阶段共用一个对象布局与一份校验 | 各阶段着色器的对象内容相同，只有程序头的种类与签名组数不同（外壳与域多补丁常量一组） | 各阶段各自的布局与校验 | WDK 头的建着色器入口原型相同 |
| 签名条目复制进对象 | 运行时给的签名数组在创建返回之后可能释放，链接阶段要用全部寄存器 | 保存 `IOSignatures.Standard` 的指针 | WDK 头对签名的说明：签名是各阶段寄存器的并集 |
| `pfnCalcPrivateShaderSize` 按程序头的种类回答 | 运行时在 `11_0` 上建设备时用它查 `vs_6_0` 程序的私有大小 | 只接受计算阶段 | 开发板实测的该入口参数与返回值 |
| 入口种类与程序头种类不符时拒绝 | 防止管线状态取得种类不对的代码 | 只按程序头建对象，入口种类忽略 | WDK 头的三个入口各对应一种阶段 |
| 程序头与签名条目的校验在私有大小与创建两处共用 | 两处的判断必须一致，否则创建会写出分配范围或漏判 | 两处各写一份判断 | `pfnCalcPrivateShaderSize` 与创建入口分开调用 |
| 拒绝先写原因再经回调报码 | 开发板测试串行进行，一轮日志必须写出对象与取值 | 只返回错误码 | 本项目的拒绝规则 |
| 顶点、几何与像素的建成行另写程序版本与项数 | 这三种对象的签名决定阶段链接，建成行是唯一的现场记录 | 与计算着色器同一行格式 | 开发板实测的 `in=0 out=1` |
| 计算着色器的建成行不变 | 计算路径的行为与改动之前相同 | 各阶段统一成一种行格式 | 计算管线的测试与回归判据 |
| 几何段与另外两种图形阶段共用对象、翻译与链接入口 | DDI 原型与参数结构相同，几何段的签名对位与顶点到像素同一规则；另建一套对象与入口会让三种图形阶段的校验分叉 | 为几何段另建对象与翻译入口 | WDK 头的建着色器入口原型与阶段链接的规则 |
