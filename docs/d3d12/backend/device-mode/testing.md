# 内部设备的测试

本文件写内部设备在电脑上的检查与验证记录。内部实例与逻辑设备怎样建、物理设备的接入点在哪、两条路径怎样分叉、六步的建拆次序见 [design.md](design.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -File mesa\build.ps1 -Arch x64 -Test -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>`，或只运行一条：`meson test -C <构建目录> D12-PVK-DEV` | `结果 PASS`、`Fail: 0`、退出码 0 |
| ARM64 实体 | `pwsh -File mesa\build.ps1 -Arch arm64 -D3d12 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`dumpbin /exports` 只列出 `OpenAdapter12` |
| Vulkan 驱动不变 | `pwsh -File mesa\build.ps1 -Arch arm64 -Src <mesa 工作树> -BuildDir <不带 -D3d12 的构建目录>`，再对 `vulkan_panfrost.dll` 运行 `dumpbin /exports` | 退出码 0；导出名称、序号、序号基与条数与改动前相同 |
| 改动的编译单元 0 警告 | 用 `ninja -C <构建目录> -t commands` 取该目标的原命令，末尾加 `/WX` 另编一遍 | 每个编译单元退出码 0、`warning:` 行数 0 |
| 32 位句柄换算 | 还没有 x86 的 D3D12 构建目录时：取 x64 档里 `d3d12_memory_panvk.c`、`d3d12_draw_panvk.c` 等后端文件的命令，把 `--target=x86_64-pc-windows-msvc` 换成 `--target=i686-pc-windows-msvc`，去掉 `/Fo`、`/Fd`，末尾加 `/Zs`，在 `vcvarsall x64_x86` 加 WDK 头的环境里运行 | 退出码 0；没有 `-Wint-conversion` 的错误与警告 |

- 构建档本身是 `warning_level=1`、`werror=False`，构建日志里没有 warning 不等于 0 警告，因此查改动过的单元要按最后一行做。
- 起点就有的两处头文件警告在 `/WX` 下会变成错误：`vk_android.h` 里未被使用的 `static` 函数 `vk_android_rp_attachment_has_external_format`（`-Wunused-function`，`panvk_physical_device.c` 等包含它的单元），以及 `panvk_cmd_draw.h` 里没有消息的 `_Static_assert`（`-Wc23-extensions`，包含它的单元）。查本次改动有没有引入警告时，在同一条命令上加 `-Wno-unused-function -Wno-c23-extensions` 再编一遍：只降这两条，其余警告照旧按错误处理。
- 构建目录开了 `rusticl` 的 ARM64 档，`mesa\build.ps1` 的 PATH 里没有 `rustc` 时编译失败（`CreateProcess failed`）。运行之前把 `%USERPROFILE%\.cargo\bin` 加进 PATH。

## 单测覆盖什么

`D12-PVK-DEV`（`src/panfrost/d3d12/tests/d3d12_panvk_device_test.c`，只在 x64 主机运行）用真的 PanVK 与真的 kmod 设备（传输用两张假表：前几条只实现 `escape`；建成物理设备与逻辑设备的一条换成全表，含 Escape、分配的建拆、Lock2 与 Unlock2、分页队列、地址预留与映射、驻留，其余入口留 NULL。分配器记录每一次 free），覆盖：

- 内部实例不经加载器可以创建来、能销毁；建出来的实例挂着 PanVK 的适配器枚举钩子，而用例从不调用它。
- 预设 kmod 设备：物理设备直接采用交进来的那一个。判据是分配器收到该设备的 free——按 LUID 另建的路径会覆盖 `device->kmod.dev`，那个指针就永远到不了分配器。同期核对该设备只被查过 4 次 `DEV_QUERY`（建设备时的四次 Escape），物理设备的初始化没有再用它向内核查其它东西。
- 预设设备建成物理设备之后再建逻辑设备，核对四项：`ldev->kmod.dev` 仍是预设的指针、`ldev->kmod.dev_owned` 为假、Escape 次数不增、各队列族的 `queue_count` 之和为 0（按 0 个队列一次建成）。拆逻辑设备时该设备不被销毁（`watched_frees` 为 0），最后拆物理设备时恰好销毁一次（`watched_frees` 为 1）。
- 预设之后建不成：假应答全 0，`props.gpu_id` 为 0，物理设备在查 GPU 型号处停下并返回 `VK_ERROR_INCOMPATIBLE_DRIVER`。这一条证明 `create_kmod_dev` 已经采用预设设备并返回成功，失败发生在它之后。
- 不预设：与改动前相同，仍按 LUID 建。PC 上没有本驱动的适配器时返回 `VK_ERROR_INCOMPATIBLE_DRIVER`、`kmod.dev` 仍为 NULL，且预设用的那个设备没有被访问。LUID 取开发板实测值 `0x00000000004455BA`。这一条只用于核对 Vulkan 驱动那一档与改动前等价，D3D12 前端不可用：它的每一次内核调用都要走运行时给的回调，无法经 D3DKMT 按 LUID 打开适配器。
- 两条路径的日志：预设时只有 `using the caller-supplied WDDM kmod device`，不预设时才出现 `D3DKMTOpenAdapterFromLuid failed` 与 `cannot create WDDM kmod device for adapter`。按这两组行判断上板日志里走的是哪条路。
- 启用特性：交集函数逐项核对——报告全为真时一百零六项全启用、全为假时全不启用、逐项仅留一项为真时交集恰好仅含那一项（第 9 项是双源混合的 `dualSrcBlend`）、名单之外的特性（`smoothLines`、`robustBufferAccess2`）报告为真也不启用，参数为空拒绝；用例的名单项数与 `panvk_d3d12.h`（子头 `panvk_d3d12_api_device.h`）的 `PANVK_D3D12_ENABLED_FEATURE_COUNT` 相同；假 kmod 设备（开发板实测应答）建出的内部逻辑设备，`enabled_features` 的一百零六项与物理设备的报告一致，`dualSrcBlend`、`depthClamp`、`depthClipEnable`、`independentBlend`、`logicOp`、`wideLines`、`rectangularLines`、`bresenhamLines`、`maintenance8`、`maintenance9`、二十三项着色器特性（第 21～38 项与第 89～93 项）、查询三项、几何与多视口的九项（`geometryShader`、`shaderTessellationAndGeometryPointSize`、`multiViewport`、`shaderOutputViewportIndex`、`shaderOutputLayer`、`tessellationShader`、`extendedDynamicState2PatchControlPoints`、`transformFeedback`、`geometryStreams`）、光线追踪的三项（`accelerationStructure`、`rayQuery`、`descriptorBindingAccelerationStructureUpdateAfterBind`）启用（PanVK 报告为真），第 47～65 项描述符、地址与内存模型特性和第 66～74 项描述符布局特性也全部为真，第 83～88 项（`depthBiasClamp`、`multiview`、`dynamicRendering`、`maintenance5`、`extendedDynamicState`、`extendedDynamicState2`）同样为真，`extendedDynamicState2LogicOp` 与 `smoothLines` 为假，`fillModeNonSolid` 与报告一致，二十三个扩展中除 `VK_EXT_shader_image_atomic_int64` 与 `VK_EXT_shader_viewport_index_layer` 外的二十一个逐个核对已启用（含 `VK_KHR_maintenance5`、`VK_KHR_maintenance9`、`VK_EXT_extended_dynamic_state`、`VK_KHR_compute_shader_derivatives`、`VK_KHR_shader_maximal_reconvergence`、`VK_KHR_shader_quad_control`、`VK_EXT_shader_long_vector`、`VK_KHR_fragment_shader_barycentric`、`VK_KHR_acceleration_structure`、`VK_KHR_deferred_host_operations`、`VK_KHR_ray_query` 与 `VK_KHR_ray_tracing_maintenance1`），`VK_EXT_shader_image_atomic_int64` 由着色器能力的图像 64 位原子为真核对，且 `EXT_shader_viewport_index_layer` 的启用状态等于 `shaderOutputViewportIndex && shaderOutputLayer`；建成行逐项列出一百零六项，新增的 `computeDerivativeGroupLinear`、`computeDerivativeGroupQuads`、`shaderQuadControl`、`shaderMaximalReconvergence`、`shaderStorageImageMultisample`、`maintenance9`、`longVector`、`fragmentShaderBarycentric`、`accelerationStructure`、`rayQuery` 与 `descriptorBindingAccelerationStructureUpdateAfterBind` 都是 `=1`，名单之外的特性没有启用。
- robustness2 的特性随扩展启用：第一台逻辑设备的扩展名单有 `VK_KHR_robustness2` 而没有 `VK_EXT_robustness2`，`nullDescriptor` 启用。随后把物理设备对 `VK_KHR_robustness2` 的报告暂时改为不报告，再建第二台：设备照建，名单里没有这个扩展，`nullDescriptor` 不启用并写出 `feature nullDescriptor is not reported` 一行，其余各项与第一台相同；拆第二台同样不销毁共享的 kmod 设备。
- 着色器能力：`panvk_d3d12_internal_shader_caps` 对空设备或空输出返回假并写一行原因；在内部逻辑设备上第 21～38 项中除图像 64 位原子外的十七项与启用特性逐项相同，最小与最大子组大小都是 16，子组阶段含计算与片元，计算导数两项、四元组控制、最大重汇合、多重采样存储图像、`shader_draw_parameters`、`maintenance9`、`fragment_shader_barycentric` 与图像 64 位原子为真（PanVK 在架构 9 及以上报告 `VK_EXT_shader_image_atomic_int64`，内部设备随扩展启用），`long_vector` 为真、`max_vector_components` 为 1024（PanVK 报告 `VK_EXT_shader_long_vector`、`longVector` 与 1024，内部设备启用扩展与 `longVector`）；物理设备不报告长向量时另建一台，设备建成，扩展与 `longVector` 都不启用，其余启用项与第一台相同，着色器能力为假与 4，判定停在 6.8、条件名 `longVector`；其中 `maintenance9` 取自 PanVK 报告与假 kmod 设备 v10 实测，开发板未复测；返回的值换成判定输入后与按架构号的表值逐字段相等。
- 图形能力：`panvk_d3d12_internal_gfx_caps` 对空设备或空输出回假；在内部逻辑设备上各项与启用特性一致（几何段与多视口的四项、变换反馈的两项取启用特性，`max_viewports` 在多视口启用时取物理设备的 `maxViewports`、未启用时为 1），顶点输入四项与物理设备的属性一致（v10 上绑定数与属性数都是 32），变换反馈的九项与物理设备的 `VkPhysicalDeviceTransformFeedbackPropertiesEXT` 相同，`transformFeedback` 未启用时这十一项全为 0。裁剪与剔除距离的编译差分（`can_discard` 随启用特性开关）在 `D12-GSH-COMP`，见[图形阶段编译](../../gfx-shaders/stage-compile/testing.md)。
- `out_adopted`：预设设备被采用之后才失败时它为真，分配器收到该设备的 free；参数为空时它为假，预设设备没有被访问，管理权仍在调用方。
- 队列：在内部逻辑设备上建拆 PanVK 队列、提交空批，以及经真的后端表建拆一条队列。假 kmod 记下上下文建拆各一次、提交点从 1 起；设备对象没有 D3D12 传输上下文，区段在这里是空操作，区段本身的行为由传输的单测核对。

- 后端适配层的公共头（`d3d12_panvk_backend.h`）：绘制用例（`tests/d3d12_draw_panvk_cases.c`）先清空日志的去重登记表，再在缺逻辑设备的设备对象上把 `memory_unmap`、`memory_reclaim`、`cmd_dispatch_indirect` 各调两次，六次都回 `E_FAIL`，`cannot use the internal PanVK device` 行恰好三行（每个入口各写第一次）；33 个顶点缓冲经真后端表绑定时回 `E_FAIL`（超出 32 个槽，不交给 PanVK）。渲染目标与深度模板的换算按 vkd3d-proton 的两张格式表逐项核对，见[格式的测试](../../textures/formats/testing.md)。纹理用例核对 `d3d12_panvk_vk_format` 对 `B8G8R8X8` 族的换算，见[格式的测试](../../textures/formats/testing.md)。绘制用例的 `istat_desc_convert_cases` 逐字段核对补丁描述的换算 `d3d12_panvk_istat_desc`，换算两次，见[间接执行的状态参数的测试](../../cmd-12x/indirect-state/testing.md)。

设备模块一侧的次序用假后端表核对，见 `src/panfrost/d3d12/tests/d3d12_fake_backend.c`：

- `D12-LOAD-DEV`：建立次序是 kmod 设备、内部实例、内部物理设备、内部逻辑设备、每条保留地址范围一次预留、零顶点缓冲、内部绑定布局；kmod 设备交进物理设备之后 `kmod_device` 置空；两条范围按原值交给地址分配器；拆除次序与建立相反；后端表为空时 `pfnCreateDevice` 返回 `E_FAIL` 并写一行原因。
- 六步各注入一次失败：假后端按用例指定的那一步返回 `E_OUTOFMEMORY`、`E_FAIL`、`E_INVALIDARG` 或 `DXGI_ERROR_DEVICE_REMOVED`。核对 `pfnCreateDevice` 返回同一个码；失败行写出步号（共 7 步）、步名、返回码与此前建成的步名；五条逆操作按相反次序执行完毕（零顶点缓冲的逆操作在逻辑设备那一条里）；保留地址范围一条也没有交下去，副本已释放；五个对象指针与传输上下文全部清空；五类未释放计数归零；存活设备数不变。
- 预留窗口盖住零顶点缓冲的地址：假后端的地址分配器把已被零顶点缓冲占住的窗口算作不空闲，运行时要求留空的窗口正好盖住那条缓冲的首选地址时，`pfnCreateDevice` 仍返回 `S_OK`，零顶点缓冲取到窗口之外的地址——次序反过来就会在预留那一步失败（占不住回 `E_INVALIDARG`）。
- GPU 参数一行：假后端给开发板实测的取值——`gpu_id` `0xa8670005`、`shader_present` `0x50005`（核 0、2、16、18 四个计算核心）、`GPU_MEM_FEATURES` `0x301` 即 L2 4 切片、GPU 地址 48 位——核对建成行里四个字段齐全。
- 五类未释放计数：假后端给三步各记一类对象（kmod 设备一个上下文、内部物理设备一个同步对象、内部逻辑设备一个分配），逆操作各减一笔；内部实例与内部绑定布局不记，着色器与管线状态两类还没有调用方。正常销毁后五个数归零；用例另加两个分配、一个着色器与三个管线状态再销毁，核对销毁行写出 `allocations=2, contexts=0, sync objects=0, shaders=1, pipeline states=3`，即这一行报的是真实计数而不是常量。
- `D12-LOAD-ADPT` 与 `D12-TEST-UNIT`：这两条也建设备（前者按运行时的调用次序走全程，后者在同一适配器上建拆 50 次），同样装假后端表，判据不变。
- 逻辑设备在预设的 kmod 设备上可以创建来：假应答带上 GPU 参数、传输用全表时，物理设备建成，随后建成逻辑设备并核对沿用同一个 kmod 设备。预留成不成，只在开发板上看。

## 开发板上的检查

1. 驱动日志里内部设备建成行的启用特性一段，着色器所需的二十三项（第 21～38 项与第 89～93 项）与 `maintenance9`、`fragmentShaderBarycentric`、查询三项、几何与多视口五项、细分的 `tessellationShader` 与 `extendedDynamicState2PatchControlPoints`、变换反馈的 `transformFeedback` 与 `geometryStreams`，以及第 47～65 项和第 66～74 项（逐项名单见 [design.md](design.md)）都是 `=1`。设备扩展清单同时含 `VK_KHR_robustness2`、`VK_KHR_maintenance9`、`VK_EXT_mutable_descriptor_type`、`VK_EXT_conditional_rendering`、`VK_EXT_extended_dynamic_state2`、`VK_EXT_transform_feedback`、`VK_EXT_shader_viewport_index_layer`、`VK_KHR_compute_shader_derivatives`、`VK_KHR_shader_maximal_reconvergence`、`VK_KHR_shader_quad_control`、`VK_EXT_shader_image_atomic_int64` 与 `VK_KHR_fragment_shader_barycentric`，整行没有截断标记。
2. 同一段涉及的这六十五项都没有 `panvk_d3d12: feature <名> is not reported by the physical device (false, or its extension is not reported), not enabled; the internal logical device is built without it` 一行：假 kmod 与开发板都是 v10，物理设备应报告全部新增项。
3. `d3d12probe.exe -gts`（`RK_D3D12_LEVEL=11_0`）末行 `RESULT pass=32 fail=0 exit=0`：两个适配器合计（探针的 `RESULT` 行把各适配器累计一次），硬件适配器十八项全过（原四项加本包十四项细分），WARP 上十四项过，`gts_tess_lines`、`gts_tess_spacing`、`gts_tess_cull` 与 `gts_tess_stats` 四项按 WARP 平台缺陷 SKIP 不计入（探针文档的平台缺陷条目）；两个适配器的 `gts_vp_vs` 都通过；`-compute`、`-sm6`、`-gsh` 与同一功能等级下的 `-draw` 失败数都为 0。上述运行的驱动日志没有含 `shader compile rejected` 与 `OpCapability` 的行。
4. 建设备之后有一行 `pfnCreateDevice: shader model 6.9 (no condition unmet)`，没有“与适配器回答不同”的原因行。
5. 内部设备建成行的设备扩展清单含 `VK_EXT_shader_long_vector`，启用特性一段有 `longVector=1`，末项是 `fragmentShaderBarycentric=1`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-12-12 | —（未上板） | 零顶点缓冲拆成单独一步（`internal zero vertex buffer`，排在预留地址范围之后），步表由六项变七项：`pfnCreateDevice` 仍在逻辑设备之后预留，零顶点缓冲与四套内部绑定布局都排在预留之后，取到的地址不再落进运行时要求留空的窗口；逻辑设备那一步的逆操作按 present kit → 零顶点缓冲 → 逻辑设备的次序拆，两步拆开之后建立的反序不变。`D12-LOAD-DEV` 的次序期望改成七步，新增"预留窗口盖住零顶点缓冲地址时建设备仍成功"一条；`d3d12_device_test` PASS（0 checks failed），`d3d12_cmd_draw_test` 与 `d3d12_compile_device_test` 同时 PASS；改动的四个编译单元隔离编译 0 警告。上板时核对建成行的 `reserve ranges: <条数> requested, ... <条数> reserved` 与零顶点缓冲那一步不再出现在预留之前（失败行按 `step <步号> of 7`）。 |
| 2026-11-22 |  | 内部设备的启用特性名单扩为 77 项、扩展清单扩为 8 项（新增 `VK_EXT_conditional_rendering`）：电脑上单测通过；设备建成行与扩展清单未上板核对。 |
| 2026-11-19 | 30.0.1119.2309 | 通过（启用名单扩为 73 项）：两个适配器的内部逻辑设备建成行（探针的标准输出）里 73 项都是 `=1`，设备扩展含 `VK_EXT_mutable_descriptor_type` 与 `VK_EXT_shader_viewport_index_layer`，整行约 2500 字符，没有截断标记 |
| 2026-11-09 | —（未上板） | 加入反射与上限之后，设备对象不改：管线状态只存 PanVK 不透明指针与根签名摘要，销毁先交回后端再减存活管线状态数，拆设备后五类计数归零。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。ARM64 的 `-D3d12` 档构建退出码 0，导出仍只有 `OpenAdapter12`；改动的编译单元另编 0 警告。 |
| 2026-11-09 | —（未上板） | 辅助数组的三个翻译库选项接上之后，设备对象不改。`cs_counter` 与 `cs_table_typed` 各编出 256 字节 Mali 二进制。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,353,088 字节（此前 19,352,064，增大 1,024），仍只导出 `OpenAdapter12`。 |
| 2026-11-09 | —（未上板） | 四个重映射回调接上映射规则之后，设备对象不改。语料里根 UAV、根 CBV、根常量、表里的结构化、原始、类型化与无界范围各一份都编出非空 Mali 二进制；`cs_wave` 配根 UAV 后编出 5,248 字节、工作组 8×8×1；`cs_empty` 仍 0 字节。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,352,064 字节（此前 19,346,432，增大 5,632），仍只导出 `OpenAdapter12`。 |
| 2026-11-09 | —（未上板） | 资源映射写成纯函数头之后，本模块的文件不改。x64 单测 151 条、`Ok: 150`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 27 条，新增 `D12-DXIL-LOWER (bindings)` 一条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 大小不变（19,346,432 字节），仍只导出 `OpenAdapter12`。改动的编译单元按原命令加 `/WX` 另编，退出码 0、`warning:` 0 行。 |
| 2026-11-09 | —（未上板） | 计算管线状态建成之后，设备对象新增存活管线状态计数，`pfnDestroyDevice` 的未释放行末尾追加 `pipeline states`；拆设备后五类计数归零。x64 单测 150 条、`Ok: 149`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 26 条，新增 `D12-DXIL-CPSO (pipeline state)` 一条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,346,432 字节（此前 17,614,336，增大 1,732,096）：管线状态的创建调用翻译入口，链接器把翻译库拉进 DLL。仍只导出 `OpenAdapter12`。改动的编译单元按原命令加 `/WX` 另编，退出码 0、`warning:` 0 行。 |
| 2026-11-09 | —（未上板） | 后端表加入着色器四项（建内部绑定布局、拆内部绑定布局、编译计算着色器、销毁着色器对象），`pfnCreateDevice` 在内部逻辑设备之后加第五步建三套内部绑定布局，`pfnDestroyDevice` 最先收回；第五步失败按相反次序收尾，失败行写出步号、步名与返回码；未释放行末尾追加 `shaders` 与 `pipeline states` 两项，旧前缀判据照旧能匹配。假后端补四项、记调用次序与参数，建布局与编译可注入失败；`D12-LOAD-DEV` 覆盖正常次序、五步各注入一次失败与五类计数归零。x64 单测 148 条、`Ok: 147`、`Fail: 0`、`Skipped: 1`，退出码 0。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,613,824 字节，仍只导出 `OpenAdapter12`。改动的编译单元按原命令加 `/WX` 另编，退出码 0、`warning:` 0 行。 |
| 2026-11-09 | —（未上板） | 着色器对象的三个表项落地：`pfnCalcPrivateShaderSize` 只校验程序头、`pfnCreateComputeShader` 把整段代码复制进私有内存并记根签名句柄、`Flags`、哈希与程序版本，拒绝经 `pfnSetErrorCb` 回 `E_INVALIDARG` 或 `E_NOTIMPL`；pipelines 区改由 `d3d12_pipeline_area.c` 填三项。x64 单测 149 条、`Ok: 148`、`Fail: 0`、`Skipped: 1`，退出码 0；`d3d12` 套件 25 条，新增 `D12-DXIL-CPSO` 一条。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 17,614,336 字节（此前 17,613,824，增大 512），仍只导出 `OpenAdapter12`。五个改动的单元按原命令加 `/WX` 另编：两个架构各退出码 0、`warning:` 0 行。 |
| 2026-11-06 | —（未上板） | x64 单测 `Ok: 127`、`Fail: 0`、`Skipped: 1`、退出码 0；新增的 `D12-PVK-DEV` 一条，起点 126 条。单测输出里预设路径只有 `using the caller-supplied WDDM kmod device (adapter 00000000004455ba)` 一行，不预设路径才出现 `D3DKMTOpenAdapterFromLuid failed (nt=0xC000000D)` 与 `cannot create WDDM kmod device for adapter 00000000004455ba` 两行。 |
| 2026-11-06 | —（未上板） | ARM64 的 `-D3d12` 档构建退出码 0；`rk3588gpu_umd12.dll` 仍为 81,920 字节，导出只有 `OpenAdapter12`。改动的编译单元另编一遍：x64 档三个（两个源文件与一个单测）、ARM64 的 `-D3d12` 档两个、ARM64 主档一个，退出码 0、0 警告。 |
| 2026-11-06 | —（未上板） | x64 单测 `Ok: 127`、`Fail: 0`、`Skipped: 1`、退出码 0，条数与起点相同；`D12-PVK-DEV` 新增 `out_adopted` 的判据，`D12-LOAD-DEV` 新增建立与拆除次序、地址预留与无后端表三组判据。 |
| 2026-11-06 | —（未上板） | ARM64 的 `-D3d12` 档构建退出码 0；`rk3588gpu_umd12.dll` 由 81,920 字节增至 17,466,880 字节：设备模块的后端表引用 PanVK 的函数，链接器因此把 `libpanvk` 与它的依赖拉进 DLL；此前这一份没有任何引用，整份被丢弃。导出仍只有 `OpenAdapter12`。改动的编译单元另编一遍：x64 档 11 个单元（9 个文件，`d3d12_fake_backend.c` 因三处 include 路径编三次）、ARM64 的 `-D3d12` 档四个，退出码 0、0 警告。 |
| 2026-11-06 | —（未上板） | 不带 `-D3d12` 的 ARM64 档（`mesa\build\b-arm64`）编一次：退出码 0，这一档不编本模块的文件；`vulkan_panfrost.dll` 的导出名称、序号、序号基与条数与改动前逐行相同；`.rdata` 新增一个 56 字节的格式串，该节 raw 越过 `0x200` 的下一档，由 `0x9F7E00` 变为 `0x9F8000`；文件大小由 17,843,200 字节增至 17,843,712 字节（多 512 字节）。三个导出的 RVA 各移 `0x28`：1 号由 `0x11CD0` 移到 `0x11CF8`。 |
| 2026-11-06 | —（未上板） | x64 单测 `Ok: 127`、`Fail: 0`、`Skipped: 1`、退出码 0，条数与起点相同；`D12-LOAD-DEV` 新增四步各注入失败、GPU 参数一行与三类未释放计数三组判据。ARM64 的 `-D3d12` 档构建退出码 0；`rk3588gpu_umd12.dll` 由 17,466,880 字节增至 17,468,416 字节，导出仍只有 `OpenAdapter12`。改动的编译单元另编一遍：x64 档 7 个单元（5 个文件，`d3d12_fake_backend.c` 因三处 include 路径编三次）、ARM64 的 `-D3d12` 档三个，退出码 0、0 警告。不带 `-D3d12` 的 ARM64 档（`mesa\build\b-arm64`）编一次：退出码 0，这一档不编本模块的文件，`vulkan_panfrost.dll` 仍是 17,843,712 字节，三个导出的 RVA 与上一版相同（1 号仍是 `0x11CF8`）。 |
| 2026-11-06 | —（未上板） | GPU 参数一行改用开发板实测的取值：`gpu_id` `0xa8670005`、`shader_present` `0x50005`、L2 4 切片与 48 位地址，假后端与 `D12-LOAD-DEV` 的判据同步改。x64 单测 `Ok: 127`、`Fail: 0`、`Skipped: 1`、退出码 0。ARM64 的 `-D3d12` 档构建退出码 0；`rk3588gpu_umd12.dll` 仍为 17,468,416 字节，导出只有 `OpenAdapter12`。改动的编译单元另编一遍：x64 档 7 个单元（5 个文件，`d3d12_fake_backend.c` 因三处 include 路径编三次）、ARM64 的 `-D3d12` 档三个，退出码 0、0 警告。不带 `-D3d12` 的 ARM64 档（`mesa\build\b-arm64`）编一次：退出码 0，`vulkan_panfrost.dll` 仍是 17,843,712 字节，三个导出的 RVA 不变（1 号仍是 `0x11CF8`）。 |
| 2026-11-08 | —（未上板） | 预设 kmod 设备上建出内部逻辑设备的三项判据（`ldev->kmod.dev` 仍是预设指针、`kmod.dev_owned` 为假、Escape 次数不增）与拆除计数（拆逻辑设备 0 次、拆物理设备 1 次）加入 `D12-PVK-DEV`；x64 单测 144 条、`Ok: 143`、`Fail: 0`、`Skipped: 1`，退出码 0。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12`；不带 `-D3d12` 的 ARM64 档构建退出码 0，`vulkan_panfrost.dll` 17,473,536 字节、三条 `vk_icd*` 导出与基线相同（比基线大 512 字节）。改动的编译单元按原命令加 `/WX` 另编：x64 十二个单元、ARM64 的 `-D3d12` 档一个，退出码 0、`warning:` 0 行。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |

- 比较各节 raw 大小用 `dumpbin /headers`，不用 `dumpbin /exports`：后者的 Summary 一栏把各节 raw 大小按 `0x1000` 向上取整，`.text` 实际为 `0x6D6200`，Summary 显示 `6D7000`，不能用来比较 raw 大小。
