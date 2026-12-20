# 几何着色器的接口

上级：[几何着色器](README.md)。步骤与理由见 [design.md](design.md)。

## 建拆入口

几何着色器对象与顶点、像素、计算三种对象共用同一份实现，声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader.h`。

| 设备核心表项 | 实现 | 接受的程序头种类 |
|---|---|---|
| `pfnCalcPrivateShaderSize` | `d3d12_shader_calc_private_size` | 像素 0、顶点 1、几何 2、计算 5 |
| `pfnCreateGeometryShader` | `d3d12_shader_create_geometry` | 几何 2 |
| `pfnCreateGeometryShaderWithStreamOutput` | `d3d12_shader_create_stream_output`（归[流输出](../stream-output/reference.md)） | 顶点 1、几何 2、域 4 |
| `pfnDestroyShader` | `d3d12_shader_destroy` | 四种种类 |

几何入口的参数结构、私有内存布局、签名条目与其余建着色器入口相同（见[图形阶段编译的接口](../../gfx-shaders/stage-compile/reference.md)）。入口种类与程序头种类不符时，原因串写出两个种类与程序版本，返回 `E_INVALIDARG`；`LibraryReference.hLibrary` 非空时返回 `E_NOTIMPL`。

建成行：

```
pfnCreateGeometryShader: shader <地址> created: gs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>
```

程序版本写成 `gs_6_0`，括号里是程序头第 1 个双字；哈希是参数结构里的 `ShaderCodeHash`。DXBC 程序的建成行在程序版本后另有 ` bytecode=DXBC`。

## 图形翻译入口

`d3d12_shader_dxil_translate_gfx`（声明在 `d3d12_shader_dxil.h`）接受的程序头种类是像素（0）、顶点（1）与几何（2）；外壳（3）与域（4）由同一入口接受（归[外壳与域着色器](../tessellation/reference.md)），网格（13）与放大（14）也由同一入口接受（归[网格与放大着色器](../../advanced/mesh-shaders/reference.md)），其余种类被拒绝，结果的 `unsupported` 置真。原因串原文：

```
graphics shader: stage kind=<种类> is not built by this segment (pixel 0, vertex 1, geometry 2, hull 3, domain 4, mesh 13 and amplification 14)
```

结果结构的 `stage` 是程序头高 16 位的种类，几何程序的取值是 2。其余字段与返回码见[图形阶段编译的接口](../../gfx-shaders/stage-compile/reference.md)。

## 阶段链接

声明在 `src/panfrost/d3d12/d3d12_shader_link.h`，实现在 `d3d12_shader_link.c`：

```c
const char *
d3d12_shader_link_gfx_with_geometry(const struct d3d12_shader_info *vertex,
                                    const struct d3d12_shader_info *geometry,
                                    const struct d3d12_shader_info *pixel,
                                    bool point_topology,
                                    struct d3d12_shader_link_result *out);
```

| 参数 | 含义 |
|---|---|
| `vertex` | 顶点着色器对象的内容，`kind` 须为 1。不可为空 |
| `geometry` | 几何着色器对象的内容，`kind` 须为 2；为空表示管线没有几何段 |
| `pixel` | 像素着色器对象的内容，`kind` 须为 0；为空表示管线没有像素段 |
| `point_topology` | 拓扑类型是否为 `D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT`，写进各份键 |
| `out` | 结果。不可为空；为空时返回字面量 `"output=NULL"`，不写日志 |

结果结构里与几何段有关的字段：

| 字段 | 含义 |
|---|---|
| `geometry` | 几何键：阶段 2，输入表按几何的输入签名逐项填，输出表按输出签名逐项填 |
| `has_geometry` | 是否有几何段。为假时几何键的两表为空 |
| `linked_geometry_inputs` | 与顶点输出对上的几何输入（用户语义）条数 |
| `unwritten_geometry_inputs` | 顶点输出里没有的几何输入条数，取值未定义 |
| `linked_inputs`、`unwritten_inputs` | 像素输入一侧的两项。有几何段时上一段是几何，没有几何段时上一段是顶点 |

`d3d12_shader_link_gfx` 的函数签名不变，仍交出顶点与像素两份键；结果结构新增 `geometry`、`has_geometry`、`linked_geometry_inputs`、`unwritten_geometry_inputs` 四项，没有几何段时 `has_geometry` 为假、几何键为空键、几何输入两项为 0。它内部以空几何段转交 `d3d12_shader_link_gfx_with_geometry`，几何段为空时两份函数的两份键逐项相同。

返回码：

| 条件 | 返回 | 图形管线状态返回 |
|---|---|---|
| `out` 为空 | 字面量 `"output=NULL"` | 调用方参数错，不出现 |
| 顶点着色器为空，或 `kind` 不是 1 | 原因 | `E_INVALIDARG` |
| 几何着色器非空而 `kind` 不是 2 | 原因 | `E_INVALIDARG` |
| 像素着色器非空而 `kind` 不是 0 | 原因 | `E_INVALIDARG` |
| 顶点输出、几何输入、几何输出或像素输入的条目数超过 32 | 原因 | `E_INVALIDARG` |

拒绝时写一行，同一类原因只在第一次写出全文：

```
d3d12_shader_link: graphics shader link rejected: graphics shader link: geometry shader kind=<种类> is not geometry (2)
```

几何输入没有顶点输出时写一行关键行，同一项只写第一次：

```
d3d12_shader_link: geometry input <序号> at register <寄存器> mask 0x<掩码> has no vertex output (vertex hash <...>, geometry hash <...>); its value is undefined by the D3D rule, the driver does not fill it
```

## 后端表

`src/panfrost/d3d12/d3d12_panvk_backend.h` 的三项带几何段：

```c
HRESULT d3d12_panvk_gfx_shader_compile(struct d3d12_device *dev,
                                       const void *vertex_spirv,
                                       size_t vertex_spirv_size,
                                       const char *vertex_entry_point,
                                       const void *geometry_spirv,
                                       size_t geometry_spirv_size,
                                       const char *geometry_entry_point,
                                       const void *fragment_spirv,
                                       size_t fragment_spirv_size,
                                       const char *fragment_entry_point,
                                       /* 其余参数：推常量、拓扑、渲染目标格式与个数、
                                          采样数、alpha 转覆盖、线框 */
                                       void **out_vertex_shader,
                                       void **out_geometry_shader,
                                       void **out_fragment_shader,
                                       struct d3d12_device_gfx_shader_info *out_info);
void d3d12_panvk_gfx_shader_destroy(struct d3d12_device *dev,
                                    void *vertex_shader, void *geometry_shader,
                                    void *fragment_shader);
HRESULT d3d12_panvk_cmd_bind_gfx_shaders(struct d3d12_device *dev, void *cmdbuf,
                                         void *vertex_shader,
                                         void *geometry_shader,
                                         void *fragment_shader);
```

- 没有几何段时几何码流、大小与入口名三项都传空，交回的几何句柄为空。
- 编译成功时给出的各段各交出一个 PanVK 着色器对象，缺席的几何段或片元段交回空句柄；销毁入口按顺序收回片元、几何、顶点三段。
- 绘制绑定把管线状态对象记下的几何句柄交给 `cmd_bind_gfx_shaders`。
- `d3d12_device_gfx_shader_info` 的字段是顶点与片元段的二进制与共享内存字节数（没有几何段字段）、是否有片元段、顶点段是否写点大小、写内存三位与片元段五项；几何段的程序版本与哈希记在管线状态对象的摘要里。

## 返回码与原因

| 情形 | 返回 |
|---|---|
| 几何段存在而图形能力 `geometry_shader` 为假 | `E_NOTIMPL` |
| 几何段存在而 PanVK 一侧未启用 `geometryShader` | 编译入口返回 `VK_ERROR_FEATURE_NOT_PRESENT`，管线状态按编译失败返回 `E_FAIL` |
| PanVK 的编译或链接失败 | 编译入口原样交出 `VkResult`，管线状态按后端返回码返回 `E_OUTOFMEMORY` 或 `E_FAIL` |
| 管线状态建成后交回各段失败（后端没有 `gfx_shader_destroy`） | 写一行原因，GPU 内存留在设备上，不改变返回码 |

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `pfnCreateGeometryShader: shader <地址> created: gs_6_0 (0x<程序版本>), <字节数> bytes, in=<项数> out=<项数>, hash <32 位十六进制>` | 几何着色器对象建成 | 每次成功创建一行 |
| `pfnCreateGeometryShader: shader <地址> rejected: <原因>, hRootSignature=<句柄>, pShaderCode=<指针>, Flags=0x<值>, readable=<字节数>, E_INVALIDARG (0x80070057) reported to the runtime` | 程序头、入口种类或签名条目被拒绝 | 每类原因第一次 |
| `pfnCreatePipelineState: graphics pipeline state <地址> rejected: hGeometryShader=<句柄> (geometry shader hash <32 位十六进制>) is set but the internal device reports geometryShader=FALSE in gfx_caps, E_NOTIMPL (0x80004001) returned to the runtime; nothing is translated` | 有几何段而内部设备没有启用 `geometryShader` | 第一次 |
| `panvk_d3d12: graphics shader compile rejected: the geometry stage entry_point "<名>" is given, device->vk.enabled_features.geometryShader is 0 (the physical device reported geometryShader=<0 或 1> and the internal device enabled it <yes 或 no>), PanVK is not called` | 同上，PanVK 一侧在译成 NIR 之前拒绝 | 第一次 |
| `panvk_d3d12: graphics shader link failed: vertex entry_point "<名>", geometry entry_point "<名 或 (none)>", fragment entry_point "<名 或 (none)>", compiler returned <值>` | 两段以上的编译或链接失败 | 第一次 |
| `panvk_d3d12: graphics shader compile failed: vertex stage, entry_point "<名>", compiler returned <值>` | 只有顶点段时编译失败 | 第一次 |
| `pfnCreatePipelineState: graphics compile failed: the shader compiler returned 0x<码>, pipeline state <地址>, vertex hash <哈希>, geometry hash <哈希 或 (none)>, pixel hash <哈希 或 (none)>, SPIR-V <顶点>+<几何>+<片元> bytes, push <双字数> dwords, compile <微秒> us, return <E_OUTOFMEMORY 或 E_FAIL> (0x<码>)` | 图形编译失败 | 每类返回码第一次 |

建成行的几何段：

```
… <顶点程序> <字节数> bytes, <像素程序> <字节数> bytes 或 no pixel shader>, gs=<32 位十六进制或 none>, position table …
```

`gs=` 写几何着色器对象的 `ShaderCodeHash`，与拒绝行里的 `geometry shader hash` 是同一份；没有几何段时写 `none`。
