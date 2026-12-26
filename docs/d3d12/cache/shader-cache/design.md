# 着色器缓存回调的设计

上级：[着色器缓存回调](README.md)。本文件写着色器缓存的键、值、查与存、建管线状态时的接入点、失败处理与计数。外部规则见 [platform.md](platform.md)，入口与日志行见 [reference.md](reference.md)。

## 缓存从哪里来、由谁打开

- 存缓存的位置在 D3D12 运行时：内存缓存或磁盘缓存由运行时管理，驱动不建缓存文件，也不报告 `DriverManagedShaderCachePresent`。
- 驱动经扩展特性表报告并启用 `D3D12DDI_FEATURE_0021_SHADERCACHING`（特性号 4），版本表有两个版本：`D3D12DDI_FEATURE_VERSION_SHADERCACHE_0021_0`（1，单个值）与 `D3D12DDI_FEATURE_VERSION_SHADERCACHE_0118_0`（3，两份值、ABI 能力查询、未用回调）。`0114` 版（2）不报，理由见"设计选择"。
- 运行时启用版本 1 时经 `pfnSetExtendedFeatureCallbacks` 交来表类型 10 的 `D3D12DDI_SHADERCACHE_CALLBACKS_0021`，里面是取值、存值两个函数指针；启用版本 3 时交来同一表类型的 `D3D12DDI_SHADERCACHE_CALLBACKS_0118`，24 字节，另加未用回调 [SDK: um/d3d12umddi.h:4248-4270]、[SDK: um/d3d12umddi.h:21455-21469]。
- 设备对象保存启用标志与两张回调表：`shader_cache_callbacks`（版本 1）与 `shader_cache_callbacks_0118`（版本 3）。驱动复制函数指针，不保存运行时表的指针，因此不依赖那张表的生存期；查与存按 `ext_feature_version[4]` 记下的版本选一张。
- 运行时不交回调表时两个函数指针为空，查与存都不调回调、按未命中处理。

## ABI 能力查询

- 运行时经表类型 30 的函数表调 `pfnShaderCacheGetCaps`，查询一族驱动支持的 ABI 范围 [SDK: um/d3d12umddi.h:2525]。这张表只有一个入口，填表时与特性 4 的启用先后无关。
- 回答分两版结构：`0118` 版 288 字节，含 64 位的 ABI 最小与最大版本、编译器版本与应用配置版本；`0114` 版 264 字节，只有族名与 32 位的 ABI 范围。按运行时给的 `DataSize` 选一版填，两版都回答，只认识 `0114` 版的运行时也能读到族名与范围。
- ABI 版本取缓存值的头格式版本，最小与最大相等：驱动能读的只有当前格式，旧格式的值按版本拒绝。格式版本改动时 ABI 版本随之变化，预编译的产物随之失效，这正是 ABI 版本要表达的内容。
- 族名按 GPU 号的产品号查表，表里只有 `0xa867` 的 `Mali-G610`。别的产品号回答 `E_FAIL` 并写出 GPU 号与产品号，不猜族名。
- 编译器版本取 `d3d12_version.h` 的四段，应用配置版本恒为 0。三者与插件回答的值同源，插件与驱动因此对同一族给出同一组版本。

## 键

键是一段定长的字节串，总长 1884 字节，按固定次序拼七部分。每段按小端逐字节写出，宽度固定，因此同一组取值在任何主机与任何构建上拼出同一段字节。

| 段 | 偏移与宽度 | 取值来源 |
|---|---|---|
| ShaderCodeHash | 0，16 字节 | 建着色器参数 `D3D12DDIARG_CREATE_SHADER_0026.ShaderCodeHash` 的原值，随着色器对象保存 [SDK: um/d3d12umddi.h:5549-5550] |
| 字节码长度 | 16，8 字节 | 着色器对象里代码副本的字节数（DXIL 为整段代码，DXBC 为令牌流），按 64 位记 |
| 根签名布局的哈希 | 24，8 字节 | 根签名布局的六项摘要、每个根参数的全部绑定字段、每个描述符范围的六项与每个静态采样器的三项，混成一个 64 位 FNV-1a 值 |
| 图形阶段的变体键 | 32～1839 | `d3d12_gfx_shader_key.h` 的结构原样展开（阶段、点拓扑、双源混合、采样数、输入项数与输入表、输出项数与输出表），偏移 35 另记管线状态的填充模式、覆盖掩码加宽与深度范围测试两位。计算着色器没有这一项，阶段记 `0xFF`，其余为 0 |
| 编译器标识的构建串 | 1840，32 字节 | mesa 根 `meson.build` 的 `-DPACKAGE_VERSION`，内容为 `VERSION` 文件（本档为 `26.0.8`；不随驱动包的构建号变化），定长区尾部写 0 |
| dxil-spirv 版本 | 1872，12 字节 | 生成头 `d3d12_dxil_spirv_version.h` 的 `D3D12_DXIL_SPV_API_VERSION_*`（`d3d12/meson.build` 配置时从翻译库头 `dxil_spirv_c.h` 的三个 `DXIL_SPV_API_VERSION_*` 宏取出），主、次、修订各一个 32 位数 |

- 编译器标识只取这两项。Windows 的 PE 文件没有 ELF build-id，`util/build_id.h` 的函数只在 `HAVE_BUILD_ID` 为 1 时存在，本档为 0；给出处的做法与 `panvk_cache_uuid.h` 的 `PANVK_WIN_BUILD_ID_SEED` 相同（该头也取版本串）[参考: mesa/src/util/build_id.h:29-33]、[参考: mesa/src/panfrost/vulkan/panvk_cache_uuid.h:61-66]。
- 变体键的内容由阶段链接与元素表填：顶点键的输入表按元素布局补上，像素键的双源混合取自混合状态的翻译结果、采样数取自 `SampleDesc.Count`（取 0 时按 1）。像素键必须在这两项定稿之后才拼；提前拼出的键把这两项恒写成 0，只改采样数或双源混合的另一份管线会错误命中。
- 填充模式（`checked.rasterizer.FillMode` 为 `D3D12DDI_FILL_MODE_WIREFRAME`）在偏移 35 记一位，图形的两段键都带。它在管线状态里是静态的，图形管线状态按它交给编译入口的 `wireframe` 一位：线框时顶点段多编一份多边形模式的软件变体（`panvk_d3d12_gfx_shader.c` 交 `state->wireframe` 给 `compile_shaders_polygon_mode`）。像素段本身不因填充模式改变，键仍带这一位：两段在同一次链接编译里编出，同一条图形条目的两段按同一组管线状态成对换用（管线库的比较也按整份键）。
- 内部设备启用 `geometryShader` 时，顶点段的软件变体在两种填充模式下都编（下一阶段是几何着色器这一种用途恒在），两份顶点段的字节相同；只启用 `fillModeNonSolid` 而没有启用 `geometryShader` 时，只有线框那条管线多编这份变体。两种情形下键都按填充模式分开：键不随设备报告变化，命中与否在每台设备上都只由同一条规则决定。
- 深度范围测试在偏移 35 记两位，图形的两段键都带：`0x40` 表示管线状态打开 `DepthBoundsTestEnable`、`DSVFormat` 不是 `UNKNOWN`，且光栅化没有被流输出的 `RasterizedStream=0` 丢弃，后端会给片元段编一份带序言的变体；`0x20` 表示上一位为真且深度写打开，序言读的是本片元写之前的已存深度，片元段因此去掉提前深度测试，二进制又不同。`0x20` 只在 `0x40` 置位时出现：没有序言时深度写不改变片元二进制。两位与填充模式、加宽同写一个字节，键长与各段偏移不变。
- 深度范围测试的两位必须一起进格式版本：起点上已有"开着深度范围测试编出、键里没有这一位"的条目，不加版本时新驱动的"不开深度范围测试"请求会命中它们，换回带序言的片元段。格式版本因此由 5 加到 6，运行时着色器缓存与编译器插件的旧条目按版本拒绝。

### 键覆盖哪些编译参数

`gfx_shader_compile`（`d3d12_shader_backend.h` 的后端表 shader 子表一项）的参数逐个核对过，下表是一项参数与它是否进键、理由。核对的是 PanVK 一侧的编译入口（`panvk_d3d12_gfx_shader.c`）与它调用的 `compile_shaders_polygon_mode`。

| 参数 | 进键 | 理由 |
|---|---|---|
| 顶点段的 SPIR-V、字节数、入口名 | 是 | 键的前两项取顶点着色器对象的 `ShaderCodeHash` 与代码字节数；入口名恒为翻译库写出的 `main`，不是变量 |
| 几何段的 SPIR-V、字节数、入口名 | — | 有几何段的管线状态不查、不存运行时着色器缓存（键按段拼）；管线库另存一块链接块，按条目换用各段，这几项在条目里是几何段的键与序列化字节，不在运行时缓存的键里 |
| 像素段的 SPIR-V、字节数、入口名 | 是 | 像素键的前两项取像素着色器对象的 `ShaderCodeHash` 与代码字节数 |
| `push_constant_size` | 是 | 它是根签名布局的 `push_constant_dwords` 乘以 4，已在根签名布局的哈希里；它只设每段的推送常量范围，不改变指令 |
| `topology_type` | 否 | 编译入口只按它做合法性检查（点、线、带、三角形列表到三角形扇之外拒绝）。点拓扑改变顶点的二进制，由变体键的 `point_topology` 一项按 `PrimitiveTopologyType` 记，不按 `topology_type` 记 |
| `render_target_formats`、`render_target_count` | 否 | 编译入口只按个数检查上限；格式不进 SPIR-V，也不进 Mali 二进制 |
| `sample_count` | 是 | 像素键的采样数一项；像素段的翻译用它回答 `GetRenderTargetSampleCount` 与 `GetSamplePosition`，改它 SPIR-V 也变 |
| `alpha_to_coverage_enable` | 否 | 编译入口把值填进状态子集，PanVK 的编译路径不读这一项；它只在绘制时进多重采样状态 |
| `wireframe` | 是 | 顶点段是否多编一份多边形模式的软件变体，见上一条；在没有启用 `geometryShader` 的设备上改变序列化字节 |
| `depth_bounds` | 是 | 为真时后端给片元段编一份带序言的变体，按动态的界限丢弃不通过的样本；键的偏移 35 记 `0x40`，图形的两段键都带 |
| `depth_write_enable` | 是（仅深度范围测试打开时） | 序言读的是写之前的已存深度；深度写打开时片元段去掉提前深度测试，二进制与写关闭的不同。键的偏移 35 记 `0x20`，只在 `0x40` 置位时出现 |

- 根签名布局的哈希覆盖决定翻译结果的字段，不覆盖驱动对象的私有内存大小。滤镜、寻址、LOD 与比较函数一类采样器状态不进哈希：翻译库只读采样器的描述符集合与绑定号，采样器状态写在根签名内嵌的第 3 套描述符集合里，不进 SPIR-V，也不进 Mali 二进制。
- 比对按整份 1884 字节做，不做部分比对：任何一段不同都不命中。键里放完整副本而不是只放摘要，理由见"设计选择"。

## 值

值 = 条目头 + PanVK 着色器的序列化字节。

条目头由 `d3d12_cache_rules.h` 的纯函数写与校验，总长 1904 字节：

| 字段 | 偏移 | 宽度 | 内容 |
|---|---|---|---|
| 魔数 | 0 | 4 | `0x314B3244`，字节依次为 `D`、`2`、`K`、`1` |
| 格式版本 | 4 | 4 | 当前为 6 |
| 键长 | 8 | 4 | 恒为 1884 |
| 键的完整副本 | 12 | 1884 | 拼键函数的输出 |
| 配对记录的种类 | 1896 | 4 | `D3D12_CACHE_PAIR_NONE`（0）、`D3D12_CACHE_PAIR_VERTEX_DYNAMIC`（1）或 `D3D12_CACHE_PAIR_VERTEX_FIXED`（2），见"两段的配对" |
| 配对记录的 noperspective 掩码 | 1900 | 4 | 种类为 `D3D12_CACHE_PAIR_VERTEX_FIXED` 时是顶点段编译时固化的掩码，其余种类写 0 |

- 格式版本为 6：第 1 版把根签名只压成一个摘要哈希，第 2 版起哈希覆盖根参数的全部绑定字段、每个描述符范围与静态采样器，哈希因此与第 1 版不同，第 3 版起图形的两段键带上填充模式，第 4 版起条目头带配对记录，第 6 版起图形的两段键带上深度范围测试与深度写两位；旧条目按版本拒绝。第 6 版必须加一：起点上已有"开着深度范围测试编出、键里没有这一位"的条目，不加版本时新驱动的"不开深度范围测试"请求会命中它们。
- 第 5 版的条目格式与第 4 版相同，改的是谁能写进来：编译器插件此前为带几何段、细分段、流输出或视图实例化的管线状态仍然存顶点段与像素段的条目，顶点段的键不记后面接着几何段或细分段，同一顶点段的"顶点加像素"管线状态会命中这类条目，取得与几何段一起编出的顶点段。插件不再存这类条目（条件与用户态驱动不查不存缓存的五项相同，都由 `d3d12_cache_pso_stages_cacheable` 判，见[离线编译插件](../compiler-plugin/design.md)的"不存段条目的管线状态"）；系统缓存里旧插件存下的条目按版本拒绝。管线库头的版本（`D3D12_CACHE_LIBRARY_VERSION`）当前为 5，与 `D3D12_CACHE_FORMAT_VERSION` 各自独立，取值与理由见[管线库的设计](../pipeline-library/design.md)的"序列化格式"。
- 条目头校验不核配对记录：记录只在图形两段都命中之后由配对判定读取，种类越界由配对判定报出。像素段、计算着色器与不记配对的写入方写种类 0、掩码 0。
- 序列化字节由 PanVK 一侧的 `panvk_d3d12_shader_serialize` 写出，前端经设备后端表的 `shader_serialize` 一项调用（真后端装桥里的薄包装 `d3d12_panvk_shader_serialize`，表项为空时按没有 PanVK 后端写原因行），与应用的 `vkGetShaderBinaryDataEXT` 同一条路径：运行时的头（`MesaVkShaderBin` 魔数、`driverID`、`shaderBinaryUUID`、版本、长度、SHA1，80 字节）之后是 PanVK 的阶段号、编译环境与各变体 [参考: mesa/src/vulkan/runtime/vk_shader.c:311-330、335-371]。
- 读回时由 `panvk_d3d12_shader_deserialize` 建出着色器对象，前端经设备后端表的 `shader_deserialize` 一项调用（真后端装薄包装 `d3d12_panvk_shader_deserialize`，同上），与应用的 `vkCreateShadersEXT` 的二进制一路相同；运行时的头、SHA1、长度与编译环境由运行时核对。驱动不自己定义序列化格式，也不重复核对运行时的头。
- 开发板实测（条目头为 1896 字节的第 3 版格式）：运行时建设备时的那份内部计算着色器的值是 4068 字节，其中 1896 字节是条目头、2172 字节是 PanVK 的序列化结果；按现行格式，同一份值是 1904 + 2172 = 4076 字节。
- 值的长度的上限是条目头加 16 MiB 的序列化字节。本驱动的 Mali 二进制在几 KB 量级，上限只用来挡住损坏或回绕的长度；数据来自进程外（另一台机器、旧驱动），长度可以是任意 64 位数。

## 0118 版的两份值

启用版本 3 时，一个键存两份值，格式与编译插件交给编译运行时缓存会话的完全相同：

| 值 | 内容 | 长度 |
|---|---|---|
| 目标代码（`D3D12DDI_SHADER_CACHE_VALUE_TYPE_OBJECT_CODE`） | PanVK 的序列化字节，不带条目头 | 序列化长度 |
| 编译器元数据（`D3D12DDI_SHADER_CACHE_VALUE_TYPE_METADATA`） | 条目头（1904 字节）加编译器版本 8 字节 | 1912 字节 |

- ABI 与编译器版本一类的信息放元数据，目标代码只放二进制 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:360]。同一份二进制配不同的编译器版本时，目标代码值的字节不变，比较不会因版本不同而失败。
- 编译器版本取 `d3d12_asd_compiler_version`，与 `pfnShaderCacheGetCaps` 回答的值同源。
- 查缓存时一次调用查询两份长度，再一次取两份值，`Flags` 为 `D3D12DDI_SHADER_CACHE_GET_VALUE_FLAG_NONE`，`hRTObject` 填建管线状态的运行时句柄与 `D3D12DDI_HT_PIPELINE_STATE`。命中判定按次序：
  1. 两份值的长度：元数据必须正好 1912 字节，目标代码非 0 且不超过上限。
  2. 元数据的条目头与键：魔数、格式版本、键长、键的完整副本逐字节相同。
  3. 元数据末尾的编译器版本等于本驱动当前的编译器版本。
  4. 目标代码反序列化成功。
- 任何一步不符都按未命中处理、计进 `lookup_failures`、写一行原因，并调一次未用回调 `pfnShaderCacheUnusedValueCb`，`Flags` 为 `D3D12DDI_SHADER_CACHE_UNUSED_VALUE_FLAG_NONE`。没有这个键时也调未用回调：值取回了但没有用上，告诉运行时这份值可以释放。
- 四步都通过（命中）而建管线状态随后没有换用这份值时，同样调一次未用回调，`hRTObject`、键与 `Flags` 与查缓存时相同。没有换用的情形与"建管线状态时的接入点"一节把命中移到 `misses` 的情形相同：图形两段配对不过或没能判定（两段各一次）、配对通过而取不到摘要（有像素段时两次，只有顶点段时一次）、只命中一段（命中的那一段一次，未命中的那一段已在查缓存时调过），计算管线取不到摘要（一次）。调用在建管线状态的判定处，经 `d3d12_shader_cache_note_value_unused`：两段的键与运行时句柄在这一层齐全。查验失败的值不算命中，不经这里，因此每份值只调一次。版本 1 的回调表没有这一项，不调。
- 未用回调的返回值只进日志：失败时写一行原因（`hr`、设备与键长，同一原因只写第一次），不影响按未命中编译，不计数。
- 未用回调的时机与参数按回调名推断 [推断]：正式头只有原型、回调表与只含 `NONE` 的标志枚举，没有注释；DDI 说明页与规格里没有这一回调的说明（查过的资料见 [platform.md](platform.md) 的"两个缓存回调的约定"）。命中后放弃也调，是因为它与查验失败一样是"取回了但没有用上"；这是按名字与上一条的现有语义推出的，不是 DDI 的规定。
- 存缓存时一次回调交两份值，其余路径与版本 1 相同：调用线程准备序列化、写条目头与元数据，经后台线程执行回调。`DXGI_ERROR_ALREADY_EXISTS` 仍按条目已存在计进 `stores`。
- 准备阶段没有元数据时按存失败处理，不落到版本 1 的回调上：启用 3 的运行时只认两份值的表，缺一份的条目在取值侧读不回来。
- 回调表三项不齐（含未用回调为空）时按缓存不可用处理，写一行原因，查与存都跳过，与版本 1 缺回调的处置相同。

## 查缓存

`d3d12_shader_cache_lookup` 按 DDI 的 SAL 标注与 D3D11 前端的同类实现取两次。启用版本 1（`0021`）时一个键一份值，次序如下；启用版本 3（`0118`）时一次查询两份长度、再一次取两份值，命中判定见上文"0118 版的两份值"：

1. 第一次传空缓冲、`*pValueLen` 为 0，回调只写所需字节数。
2. 分配这个长度的缓冲，第二次传缓冲；`*pValueLen` 入参是容量、出参是实际长度。

每一步的判定：

| 情形 | 处理 | 计数 |
|---|---|---|
| 设备、键或出参为空 | 写一行原因，不调回调，回未命中 | 不计数 |
| 未启用或没有取值回调 | 不调回调，回未命中 | `disabled` |
| 第一次回调回 `DXGI_ERROR_NOT_FOUND`（没有这个键） | 普通的未命中，不写原因行，不取第二次 | `misses` |
| 第一次回调回其余失败码 | 写一行原因（返回值、设备、键长），回未命中 | `lookup_failures` |
| 第一次回调成功而长度为 0 | 普通的未命中，不写原因行，回未命中 | `misses` |
| 长度超过上限 | 写一行原因（长度、上限），回未命中 | `lookup_failures` |
| 分配值缓冲失败 | 写一行原因（长度），回未命中 | `lookup_failures` |
| 第二次回调回 `DXGI_ERROR_NOT_FOUND` | 与第一次同一条规则：普通的未命中，不写原因行 | `misses` |
| 第二次回调回其余失败码 | 写一行原因（返回值、第一次取到的长度），回未命中 | `lookup_failures` |
| 两次长度不同 | 写一行原因（两次的长度与容量），回未命中 | `lookup_failures` |
| 条目头校验不过 | 写一行原因（第一处不符的字段名），回未命中 | `lookup_failures` |
| 值恰好是 1904 字节的头、后面没有序列化字节 | 写一行原因（头长与载荷 0），回未命中 | `lookup_failures` |
| 反序列化失败（含本档没有 PanVK 一侧） | 写一行原因（序列化字节数、`VkResult`），回未命中 | `lookup_failures` |
| 全部通过 | 着色器对象交给调用方，回命中 | `hits` |

- 上表里算失败的九类是：参数为空、第一次回调失败（`DXGI_ERROR_NOT_FOUND` 除外）、长度超过上限、分配值缓冲失败、第二次回调失败（`DXGI_ERROR_NOT_FOUND` 除外）、两次长度不同、条目头校验不过、值只有头、反序列化失败。这九类各写一行原因，同一原因只写第一次，之后只计数（`d3d12_log_once`）；普通的未命中（没有这个键，或运行时回 `DXGI_ERROR_NOT_FOUND`）不是失败，不写原因行，避免首次运行写满日志。
- 条目头校验按固定次序核魔数、格式版本、键长、键的完整副本，返回第一处不符的原因码；13 个原因码与英文写法见 [reference.md](reference.md)。校验之前先按长度核每一段放得下，损坏的长度不会让读越界。
- 取值回调收到的 `pKey` 是整份 1884 字节的键，`pPrecomputedHash` 取键的前 16 字节（就是 `ShaderCodeHash`）。查找由运行时按 `pKey` 判，摘要只作辅助。
- 建着色器时还没有运行时管线状态句柄，DDI 的 `hRTPSO` 按空值传；运行时按键查找，句柄只作标识。
- 详细档（`RK_D3D12_VERBOSE=1`）下每次查询写一行 `d3d12_shader_cache_lookup: stage <阶段号> key digest <16 位十六进制>`：阶段号是键偏移 32 的字节（0 像素、1 顶点、255 计算），摘要是整份 1884 字节的 64 位 FNV-1a 值。命中与未命中行只写键的前 8 字节，同一份着色器配不同根签名时看起来相同；这一行与存入侧的同名行配对，用来判断查询与存入是不是同一个键。

## 存缓存

`d3d12_shader_cache_store` 拆成调用线程准备（`d3d12_shader_cache_prepare`）与运行存值回调（`d3d12_shader_cache_commit`）两段，并通过[后台处理](../../loading/background/README.md)（`D12-LOAD-BGP`）模块的 `d3d12_bgp_submit` 把存值回调卸载到运行时后台工作线程。启用版本 3 时准备阶段多写一份元数据，提交阶段一次回调交两份值；下面按版本 1 的单个值写：

1. **调用线程准备**：检验参数、启用状态与回调用指针后，在调用线程完成 PanVK 序列化、检查 `16 MiB` 载荷上限、分配条目值缓冲、写入 `1904` 字节 `D2K1` 条目头并保留键与哈希，随后先调用 `d3d12_shader_cache_touch_state(dev)` 在设备状态表占槽，再调 `d3d12_bgp_submit`（其 `clone` 回调深拷贝工作项与值字节块）。
2. **后台排队执行（`D3D12_BGP_QUEUED`）**：`d3d12_bgp_submit` 成功入队后递增 `deferred_stores`、释放调用线程局部缓冲即刻返回成功；后续由运行时后台线程调用 `d3d12_shader_cache_commit(dev, item, true)` 调 `pfnShaderCacheStoreValueCb` 并递增 `stores` 或 `store_failures`（若运行时取消工作项，由 `drop` 释放拷贝而不影响已编译管线）。
3. **同步内联回退（`D3D12_BGP_RUN_INLINE`）**：受 `RK_D3D12_BGP=0` 回退开关关闭、回调为空、模式为 `DISABLE_BACKGROUND_WORK` / `DISABLE_ALL_PROFILING`、控制块或拷贝分配失败、入队失败或排队期即刻取消时，直接在当前调用线程调 `d3d12_shader_cache_commit(dev, &item, false)` 完成同步存盘并释放局部缓冲。

| 情形 | 处理 | 计数 |
|---|---|---|
| 设备、键或着色器为空 | 写一行原因，不调回调，返回失败 | 不计数 |
| 未启用或没有存值回调 | 不调回调，返回失败 | `disabled` |
| 序列化失败（含本档没有 PanVK 一侧） | 在调用线程写一行带 `, inline, ` 的原因（`VkResult`、字节数），返回失败 | `store_failures` |
| 序列化字节超过 16 MiB | 在调用线程写一行带 `, inline, ` 的原因（字节数与上限），返回失败 | `store_failures` |
| 分配值缓冲失败 | 在调用线程写一行带 `, inline, ` 的原因（总长、头长与载荷），返回失败 | `store_failures` |
| 写条目头失败 | 在调用线程写一行带 `, inline, ` 的原因（头长与总长），返回失败 | `store_failures` |
| 经 `d3d12_bgp_submit` 排队到后台线程 | 调用线程返回成功；后续由后台线程执行存值回调并计 `stores` 或 `store_failures` | `deferred_stores`（随后台完成再计 `stores` 或 `store_failures`） |
| 存值回调回 `DXGI_ERROR_ALREADY_EXISTS`（同键的条目已在缓存里） | 条目已存在，本次的值不写入，不写原因行，返回成功 | `stores` |
| 存值回调回其余失败码 | 后台路径写带 `, on the background thread, ` 与原因键 `"store value failed (background)"`；内联路径写带 `, inline, ` 与原因键 `"store value failed (inline)"` | `store_failures` |
| 全部通过 | 返回成功 | `stores` |

- 存失败只写一行原因，不影响调用方使用刚编出的着色器，也不影响管线状态的建成。原因行按 `", inline, "` 与 `", on the background thread, "` 两种后缀区分执行线程，并以两个独立原因键传给 `d3d12_log_once`，避免一次调用线程失败屏蔽后续后台线程失败原因的输出（反之亦然）。
- 回退开关 `RK_D3D12_BGP=0` 由[后台处理](../../loading/background/design.md)在设备建立时读取一次；打开后所有 `d3d12_shader_cache_store` 不向运行时后台队列投递，全部退回调用线程同步执行（`deferred_stores` 为 `0`）。
- 只在未命中之后才存：计算路径全部校验通过之后存一份；图形路径两段都未命中时各存一份，只命中一段时两段都重编、两段都再存一次（命中的那一段按键已存在，回调回 `DXGI_ERROR_ALREADY_EXISTS`，按条目已存在计）。从管线库取得着色器时不存。
- `DXGI_ERROR_ALREADY_EXISTS` 的依据是应用接口 `StoreValue` 的说明："同键的条目已存在时返回它" [参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:141]。它表示缓存里已经有这个键的条目，不是存入失败，因此计进 `stores`、不写原因行。
- 详细档下每次存入（在调用 `pfnShaderCacheStoreValueCb` 之前）写一行 `d3d12_shader_cache_store: stage <阶段号> key digest <16 位十六进制>`，与查询侧的同名行配对比对（见"查缓存"一节）。

## 建管线状态时的接入点

两条建管线路径各有一个接入点，都在翻译之前、着色器对象校验之后：

| 路径 | 位置 | 命中 | 未命中 |
|---|---|---|---|
| 计算（`pfnCreatePipelineState` 的计算分支，`d3d12_pipeline.c`） | 读出程序之后、翻译之前拼键并查缓存 | 用反序列化交回的着色器，跳过翻译与编译，摘要由后端表 `shader_cache_info` 取回 | 照原路径翻译、判上限、编译；编译结果里的工作组与共享内存判过上限之后存缓存 |
| 图形（`d3d12_pipeline_gfx.c`） | 混合、光栅化与深度模板三种状态翻译完成之后、顶点输入与两段翻译之前拼两段的键并各查一次 | 两段都命中、配对判定相容才用；摘要由后端表 `gfx_shader_cache_info` 取回 | 两段各译一份、一次链接编译；判过上限之后按两段各存一份，顶点段的条目头带配对记录 |

- 计算路径的键在读到程序之后拼：`ShaderCodeHash` 与字节码长度取自着色器对象，根签名哈希按全量布局算，变体键为空。
- 图形路径的两段键各用自己的 `ShaderCodeHash`、字节码长度与变体键，根签名哈希两段共用。两段键在全部管线级输出选项定稿之后一起拼：双源混合与采样数由混合状态与 `SampleDesc` 定下，填充模式在光栅化描述里就是静态的，深度范围测试与深度写要等流输出的 RasterizedStream 丢弃与深度模板状态的翻译结果；提前拼出的键会把这些项恒写成 0，只改其中一项的另一份管线会错误命中。
- 命中时对象的摘要必须从读回的着色器取回：反序列化会读回序列化时写进着色器的编译摘要，命中路径据此补回工作组、共享内存、二进制字节数、两段二进制与共享内存、有没有片元段、写点大小、写内存的各位与片元段的五项。取不回摘要时这个条目不能用，交回后端、按未命中重新编译，并写未命中行；查询时已计的命中经 `d3d12_shader_cache_note_hits_discarded` 移到 `misses`（计算路径一次，图形路径有像素段时两次、只有顶点段时一次），不计 `pair_mismatches`。
- 图形两段必须成对换用：两段的二进制是在同一次调用里链接编出的，只命中一段时不能混用。只命中一段时把命中的那份交回后端，两段重新翻译与编译，并写一行"只有某一段命中"的原因；命中的那一段在查询时已计的一次命中经 `d3d12_shader_cache_note_hits_discarded` 移到 `misses`，不计 `pair_mismatches`（两段没有一起命中，配对无从判定）。
- 编译器标识在这一层填：构建串与 dxil-spirv 版本取本档的编译期取值。构建串是 mesa 的 `VERSION`（本档 `26.0.8`），不随驱动包的构建号变化；翻译库升级时 dxil-spirv 版本变，旧条目才不命中。只换驱动包的构建号时键不变，旧条目是否还在由运行时的隐式缓存决定：它按驱动版本把缓存分开存放（`D3D12_SHADER_CACHE_FLAG_DRIVER_VERSIONED`）[参考: ext-src/DirectX-Specs/d3d/ShaderCache.md:121]。
- 根签名布局的哈希算不出来（分配失败）时，键仍按哈希 0 拼出并存进管线状态对象（只供同一进程内比对），但这一份不查缓存、不存缓存，并写一行原因。
- 未启用缓存时既不查也不存，也不写命中与未命中行；编译路径与接入缓存之前逐条相同。
- 命中的判定按启用的版本分两条：版本 1 核条目头与键；版本 3 另核元数据末尾的编译器版本，见"0118 版的两份值"。两条路径的命中与未命中行相同，摘要行的写法也相同。
- 有几何段、有外壳与域段、带流输出、带视图实例化、深度范围测试补出的空片元段，或带网格（含放大段）的图形管线状态不进运行时着色器缓存，管线库按段存与换用（视图实例化按份）：各段照常一起译与编，第一次遇到时写一行原因，几何段一例是 `graphics pipeline state <管线状态>: geometry stage present (geometry shader hash <几何散列>): the shader cache is not used (the pipeline library stores these stages by entry), the vertex, geometry and pixel stages are translated and compiled together`，其余各类同形（同一原因只写一次）。

## 两段的配对

图形两段各按自己的键存取。顶点键里只有顶点段的签名表，像素键里只有像素段的签名表；两个管线状态用同一个顶点着色器配不同的像素着色器时，顶点键相同。因此两段都命中时，命中的顶点段可能是与另一个像素段一起编出的。两段都命中之后、取摘要之前，`pipeline_gfx_cache_pair_ok` 判这两段能否配成一对。

判据取自 Valhall（CSF）两段交换 varying 的方式：

- 顶点段按寄存器原样写 varying：`bi_emit_store_vary` 在 arch 9 起的 IDVS 路径上用 `STORE` 写 varying 段，字节数是分量个数乘源的位宽，槽偏移是 16 字节乘槽号，不经属性描述符换算 [参考: mesa/src/panfrost/compiler/bifrost/bifrost_compile.c 的 `bi_emit_store_vary`]。
- 像素段按自己的格式读：`LD_VAR_BUF` 的源格式取 mediump 时 32 位、否则取读出值的位宽；属性描述符的格式取像素段的 `info.varyings.input` [参考: mesa/src/panfrost/vulkan/csf/panvk_vX_cmd_draw.c 的 `emit_varying_descs`]。
- 两段都用到的一般槽（`VAR0`～`VAR31`）分量位宽必须相等；分量个数不比，只写不读或多写的分量不影响读出。
- PanVK 的 `link_shaders` 中"顶点段的格式为准"一步只在 arch 9 之前（JM）存在，CSF 不做这一步，因此缓存一侧自己判。
- noperspective：PanVK 只在像素段记 `info.varyings.noperspective`。两段一起编时先编像素段，`nir_inline_sysval` 把像素段的掩码固化进顶点段，顶点段按掩码给 noperspective 的 varying 乘 w。两段的掩码不同时插值结果错误。实测同一个顶点着色器配缺省像素段与配 noperspective 像素段编出的二进制不同（384 字节与 512 字节）。

配对记录写在顶点段的条目头里（偏移 1896 与 1900，见"值"）：

| 种类 | 何时写 | 判定时 |
|---|---|---|
| `D3D12_CACHE_PAIR_NONE`（0） | 像素段与计算着色器。本驱动与编译器插件写的顶点段条目都不取这个种类；不记配对的写入方（`d3d12_cache_header_write`、`d3d12_cache_metadata_write`）写出的顶点段条目才是 0 | 无从核对掩码：写一行原因，只判位宽 |
| `D3D12_CACHE_PAIR_VERTEX_DYNAMIC`（1） | 顶点段，编译时没有片元段，掩码没有固化 | 掩码在绘制时取像素段的，只判位宽 |
| `D3D12_CACHE_PAIR_VERTEX_FIXED`（2） | 顶点段，与片元段一起编出；掩码取自片元段 | 先比掩码，再判位宽 |

`d3d12_cache_pair_check` 的判定次序：

1. 记录或接口为空：`D3D12_CACHE_PAIR_NO_INPUT`。
2. 种类大于 2：`D3D12_CACHE_PAIR_BAD_RECORD`。
3. 没有片元段：相容。
4. 种类为 `D3D12_CACHE_PAIR_VERTEX_FIXED` 且记录的掩码不等于像素段的掩码：`D3D12_CACHE_PAIR_NOPERSPECTIVE`。
5. 从 `VAR0` 起逐槽比两段都用到的槽的位宽，第一个不等的槽：`D3D12_CACHE_PAIR_SLOT_WIDTH`（带槽号与两边的位宽）。
6. 其余：`D3D12_CACHE_PAIR_OK`。

- 接口经后端表 `gfx_shader_pair_interface` 取：顶点段取硬件变体的 `info.varyings.output`，像素段取 `info.varyings.input` 与 `noperspective`，位宽按 `util_format_get_component_bits` 算。`pan_shader_info` 编译前清零、序列化时整份写出，读回的表与编译时相同；按 `PAN_MAX_VARYINGS` 扫全表，跳过格式为 `PIPE_FORMAT_NONE` 的项。
- 只判硬件变体，不另判软件变体：几何链内部的光栅段按 `hw->info.varyings.output` 的槽写 varying，与硬件变体用同一张表。
- `pan_nir_collect_varyings` 用 `PAN_MEDIUMP_VARY_32BIT`：仍带 mediump 标记的顶点段输出按 32 位写、按 32 位记；顶点段与片元段在同一批里编译时两段约定的 mediump 槽改按 16 位写、记成 16 位（见[着色器模型 6.x 编译缺口的设计](../../../umd-common/shader-compiler/sm6-gaps/design.md)的"顶点输出的 16 位 varying"）。两种情形下记下的格式都等于写出的位宽。
- 不相容（`NOPERSPECTIVE` 或 `SLOT_WIDTH`）时写一行原因，两段放掉、按未命中一起译与编，`d3d12_shader_cache_note_hits_discarded` 把两段已计的命中移到 `misses`，`pair_mismatches` 加一。
- 没能判定时同样写一行原因、按未命中一起译与编，两段已计的命中同样移到 `misses`，但不计 `pair_mismatches`：取不到接口（后端表缺这一项或返回失败）、`NO_INPUT`（入参为空）与 `BAD_RECORD`（记录的种类越界，条目损坏或出自别的格式）都不是两段不配。
- 配对相容而取不到摘要（后端表缺 `gfx_shader_cache_info` 或它返回失败）时，两段同样放掉、按未命中一起译与编，命中在判定处移到 `misses` 一次，不计 `pair_mismatches`。配对不过的一对在配对判定里已移过，不再取摘要，因此每条路只移一次。汇总行的 `hits` 因此只含真正换用的段。
- 重编之后两段仍然存入。运行时对同键条目回 `DXGI_ERROR_ALREADY_EXISTS` 时旧条目不被覆盖，同一组合以后每次建管线状态都重编一次；判定只防止错配，不保证命中。
- 存入时取不到接口则两段都不存：没有接口就写不出可信的配对记录。
- 管线库不核配对：库的一条图形条目总是同一个管线状态的两段，换用时要求两段的键都与本管线的相同（见[管线库](../pipeline-library/design.md)），不会出现两段来自不同编译的情形；配对记录因此不进库条目，库头版本不随它变化。
- 编译器插件存下的顶点条目带同样的配对记录：插件经编译设备按与 `pfnCreatePipelineState` 同一条路径建管线状态（顶点段与片元段在同一次链接编译里编出），存值时由 `d3d12_pipeline_gfx_get_vertex_pair_record` 取记录。这个函数与存缓存时取记录用同一个内部函数，有片元段时种类 2、掩码取片元段的，没有时种类 1、掩码 0。插件条目因此与驱动自己存下的条目按同一条规则判配对。

## 命中与未命中的日志

| 行 | 时机 |
|---|---|
| `shader cache hit: stage compute key <键前 8 字节的十六进制>` | 计算路径命中且摘要取返回成功之后 |
| `shader cache miss: stage compute key <…>` | 计算路径未命中，或摘要取不回 |
| `shader cache hit: stage vertex key <…>`、`shader cache hit: stage pixel key <…>` | 图形路径两段都命中且摘要取返回成功之后 |
| `shader cache miss: stage vertex key <…>`、`shader cache miss: stage pixel key <…>` | 图形路径各段的查询结果 |

以上逐阶段的命中行按阶段与结果各一个键（`shader cache:` 加 `vertex hit`、`vertex miss`、`pixel hit`、`pixel miss`、`compute hit`、`compute miss`）：本进程每个键前 8 次写关键行，之后详细开关打开时写详细行（级别 `V`，文字不变），关闭时只计数；累计到 16、32、64……次时写一行计数行 `shader cache:<键> x<次数> so far, …`，汇总里的 `shader cache:<键> x<次数>` 给总次数（`d3d12_log_first_n`，见[日志的参考](../../loading/logging/reference.md)）。命中与未命中的总数另见缓存汇总行。原因：游戏一局查几百次缓存，文明 6 一局图形路径的命中行 489 行。

- 计算路径的建成行在命中时改写为带 `, shader cache hit` 或 `, pipeline library hit` 后缀的一行，并且不写资源计数的四项：命中时没有翻译，这四项取不回，不从别处凑数。
- 图形路径同形，两段都命中时建成行带同样的后缀。

## 计数与设备销毁时的汇总

每台设备记 9 项计数：`lookups`（咨询过运行时的查询次数）、`hits`、`misses`、`stores`、`lookup_failures`、`store_failures`、`disabled`、`deferred_stores`（通过 `d3d12_bgp_submit` 成功提交给运行时后台处理队列的存入次数）与 `pair_mismatches`（图形两段都命中、配对判定不相容而重编的管线状态个数；这些段的命中已移到 `misses`；没能判定的不计）。

- `hits` 只计真正换用的着色器：查询命中之后没有换用的（配对不过、没能判定、取不到摘要、只命中一段），已计的命中都移到 `misses`；启用版本 3 时这些值另各调一次未用回调（见"0118 版的两份值"），未用回调不计数。

- 设备计数表容量为 8 项，按设备指针索引；查找、插槽、驱逐快照与销毁清理由模块级 `SRWLOCK`（`d3d12_shader_cache_lock`）保护，9 项计数字段与测试存活块计数均采用 `util/u_atomic.h` 原语读写，确保管线创建线程查询、后台工作线程存盘计入 `stores`/`store_failures` 与设备销毁互不竞争；表满驱逐时先在锁外输出最早一项的汇总行再重用槽位。
- 在 `d3d12_shader_cache_store` 调用 `d3d12_bgp_submit` 之前先调 `d3d12_shader_cache_touch_state` 预占槽位，保证后台线程即便先于提交函数返回执行完毕也能找到设备记录。
- `pfnDestroyDevice` 在"未释放计数"行之后先调 `d3d12_bgp_finish(dev)`，再调 `d3d12_shader_cache_finish`：这台设备有过任一缓存活动（含 `deferred_stores != 0`）时写一行
  `shader cache summary: device <地址> lookups=<n> hits=<n> misses=<n> stores=<n> lookup failures=<n> store failures=<n> disabled=<n> deferred stores=<n> pair mismatches=<n>`，随后释放/清空该槽位计数。
- 没有任何缓存活动的设备不写汇总行，因此不污染现有用例的日志。

## 设计选择

| 选择 | 理由 |
|---|---|
| 不建磁盘上的缓存文件 | 缓存的位置、容量与淘汰由运行时定；驱动另建一份会出现两份缓存与两套失效规则，且 `DriverManagedShaderCachePresent` 必须保持假 |
| 头里放键的完整副本 | 运行时给的 `ShaderCodeHash` 只覆盖着色器代码，不同根签名或不同变体可能得到同一哈希；键的完整副本让驱动按整份键判，不依赖运行时的查找是否精确 |
| 编译器标识只取版本串与翻译库版本 | Windows 的 PE 文件没有 ELF build-id；版本串取 mesa 的 `VERSION`，翻译库版本随 dxil-spirv 变化。驱动包的构建号不在其中：换构建号时键不变，缓存的失效由运行时的隐式缓存按驱动版本分开存放决定 |
| 一个条目一个阶段 | 图形两段在同一次调用里链接编出，不能单独使用；一条管线状态存两条值，两段各自按键取用，只命中一段时两段都重编 |
| 两段都命中后判配对，不把像素段的签名表并进顶点键 | 并进键会让同一个顶点着色器配不同像素着色器时永远不命中；判配对只在两段确实不相容时重编。记录放在条目头而不放进键，键的长度与已有的拼法不变 |
| 配对记录与判定放在 `d3d12_cache_rules.h` | 与条目头的写与读是同一组纯函数，单测不需要后端即可覆盖每个分支 |
| 失败一律按未命中 | 应用不因缓存失败而建不成管线；D3D11 前端已经采用同一做法。没有这个键时运行时回 `DXGI_ERROR_NOT_FOUND`（`0x887A0002`），按普通未命中计进 `misses`；其余失败也按未命中处理、只写一行原因 |
| 同一原因只写第一次，且双路径分开去重 | 应用会建大量管线，逐次写全文会让日志被重复行占满；同步内联失败与后台工作线程失败各自使用独立原因键（`"store value failed (inline)"` 与 `"store value failed (background)"`）并写出执行线程后缀，避免互相屏蔽首次诊断；汇总行给出总数 |
| 存入异步排队而序列化留在调用线程 | 管线对象编译输出只在创建期间持有，纯内存序列化与 `D2K1` 加头不访问磁盘或外部缓存锁；把真正阻塞的 `pfnShaderCacheStoreValueCb` 经自包含副本交由[后台处理](../../loading/background/design.md)（`D12-LOAD-BGP`）排队到运行时线程池，可在不影响管线对象生命周期的前提下移除建管线阻塞；遇禁用或开关 `RK_D3D12_BGP=0` 时在调用线程同步内联执行 |
| 值的长度上限取 16 MiB | 数据来自进程外，长度可以是任意 64 位数；本驱动的 Mali 二进制只有几 KB |
| 状态表用 `SRWLOCK`、计数用原子操作 | 查缓存在调用线程执行，存值回调可由运行时后台工作线程异步执行；用 `SRWLOCK` 保护状态表并配合 `u_atomic` 计数，在保证跨线程安全的同时避免长路径持锁 |
| 报 `0021` 与 `0118` 两版，不报 `0114` | `0118` 的回调表（24 字节）与函数表（表类型 30，一个入口）取代了 `0114` 的两张；`0114` 另有的两个回调本驱动不用。运行时在两版都认识时取报出的最高版，因此报 `0118` 就够；报 `0114` 只会多一条要维护的路径 | [SDK: um/d3d12umddi.h:21410-21475]（`0114` 与 `0118` 两节） |
| 版本一类的信息放元数据，目标代码只放二进制 | 规范明确要求不把编译器版本一类数据写入与二进制同一个值，否则两份相同的二进制因版本不同而比较失败 [参考: ext-src/DirectX-Specs/d3d/ShaderCompilerPlugin.md:360]。拆成两份值后，插件与用户态驱动交给缓存的字节完全相同 | 同上；`d3d12_cache_metadata_write` |
