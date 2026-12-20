# 阶段链接与插值的接口

上级：[阶段链接与插值](README.md)。步骤与理由见 [design.md](design.md)。

三个入口 `d3d12_shader_link_gfx`、`d3d12_shader_link_gfx_with_geometry` 与 `d3d12_shader_link_gfx_stages`，声明在 mesa 的 `src/panfrost/d3d12/d3d12_shader_link.h`、实现在 `d3d12_shader_link.c`。它们不占设备核心表项，由图形管线状态在建立时调用。两段入口以空几何段转交三段入口，三段入口以空外壳与空域转交五段入口；带细分段的管线状态调五段入口。

## 入口

```c
const char *
d3d12_shader_link_gfx(const struct d3d12_shader_info *vertex,
                      const struct d3d12_shader_info *pixel,
                      bool point_topology,
                      struct d3d12_shader_link_result *out);
```

| 参数 | 含义 |
|---|---|
| `vertex` | 顶点着色器对象的内容，`kind` 须为 1。不可为空 |
| `pixel` | 像素着色器对象的内容，`kind` 须为 0；为空表示管线没有像素着色器 |
| `point_topology` | 拓扑类型是否为 `D3D12_PRIMITIVE_TOPOLOGY_TYPE_POINT`，写进两份键 |
| `out` | 结果。不可为空；为空时返回字面量 `"output=NULL"`，不写日志 |

着色器对象的内容由 `d3d12_shader_get_info` 交出。本模块只读其中的哈希、种类与两组签名条目的副本与项数，不读代码。

三段入口的签名在同一个头文件里：

```c
const char *
d3d12_shader_link_gfx_with_geometry(const struct d3d12_shader_info *vertex,
                                    const struct d3d12_shader_info *geometry,
                                    const struct d3d12_shader_info *pixel,
                                    bool point_topology,
                                    struct d3d12_shader_link_result *out);
```

`geometry` 为空表示管线没有几何段，`kind` 非空时须为 2；其余参数与返回同上。

五段入口收一份输入结构（顶点、外壳、域、几何、像素五份 `d3d12_shader_info`；外壳与域成对，几何与像素可空）与结果指针：

```c
struct d3d12_shader_link_gfx_stages_input {
   const struct d3d12_shader_info *vertex;
   const struct d3d12_shader_info *hull;
   const struct d3d12_shader_info *domain;
   const struct d3d12_shader_info *geometry;
   const struct d3d12_shader_info *pixel;
   bool point_topology;
};

const char *
d3d12_shader_link_gfx_stages(const struct d3d12_shader_link_gfx_stages_input *in,
                             struct d3d12_shader_link_result *out);
```

`hull` 与 `domain` 都为空表示管线没有细分段，结果与三段入口相同（`has_tessellation` 为假、补丁一侧的统计为 0）；非空时 `kind` 须为 3 与 4，只给一段或种类不符按参数错拒绝。外壳键与域键各带控制点输入、控制点输出与补丁常量三张表，结果另带 `has_tessellation` 与 `patch_location_offset`（外壳控制点输出签名里"寄存器 + 1"的最大值，没有控制点输出时为 0，与翻译库对外壳段取出的是同一个数）。细分侧的字段与返回码的原文见[外壳与域着色器](../../gs-tess-so/tessellation/reference.md)。

## 结果结构

```c
struct d3d12_shader_link_result {
   struct d3d12_gfx_shader_key vertex;
   struct d3d12_gfx_shader_key geometry;
   struct d3d12_gfx_shader_key pixel;
   bool has_pixel;
   bool has_geometry;
   unsigned linked_inputs;
   unsigned unwritten_inputs;
   unsigned linked_geometry_inputs;
   unsigned unwritten_geometry_inputs;
   char reason_text[D3D12_SHADER_LINK_REASON_MAX];
   const char *reason;
};
```

| 字段 | 含义 |
|---|---|
| `vertex` | 顶点键：阶段 1，输出表按顶点的输出签名逐项填，输入表留空（由输入布局一侧填） |
| `geometry` | 几何键：阶段 2，输入与输出两组表按几何的签名逐项填；没有几何段时留空 |
| `pixel` | 像素键：阶段 0，输入表按像素的输入签名逐项填，输出表留空 |
| `has_pixel` | 是否有像素着色器 |
| `has_geometry` | 是否有几何着色器 |
| `linked_inputs` | 与上一段输出对上的像素输入（用户语义）条数；有几何段时上一段是几何 |
| `unwritten_inputs` | 上一段输出里没有的像素输入（用户语义）条数，取值未定义 |
| `linked_geometry_inputs` | 与顶点输出对上的几何输入条数 |
| `unwritten_geometry_inputs` | 顶点输出里没有的几何输入条数，取值未定义 |
| `reason` | 成功为 NULL；失败指向 `reason_text` |

键里的一项（`struct d3d12_gfx_shader_io`，`d3d12_gfx_shader_key.h`）：`system_value`、`reg`、`mask`、`register_component_type`、`min_precision` 取 DDI 条目原值，`location` 与 `component` 按下一节算。

## 对照 DDI

| DDI 条目字段 [SDK: um/d3d12umddi.h:2078-2087] | 键字段 | 规则 |
|---|---|---|
| `SystemValue` | `system_value` | 原值（`D3D10_SB_NAME`） |
| `Register` | `reg`；用户语义的 `location` | 原值；用户语义的位置号等于寄存器号 |
| `Mask` | `mask`；用户语义的 `component` | 低 4 位；分量号是最低置位 |
| `RegisterComponentType` | `register_component_type` | 原值 |
| `MinPrecision` | `min_precision` | 原值 |
| `Stream` | — | 不记（只用于几何着色器的输出） |

`SystemValue` 非 0 或 `Register` 为 `0xffffffff` 的项由翻译库发内建变量，`location` 与 `component` 记 0，也不计入两项计数。

## 返回码

| 条件 | 返回 | 图形管线状态返回 |
|---|---|---|
| `out` 为空 | 字面量 `"output=NULL"` | 调用方参数错，不出现 |
| 顶点着色器为空 | 原因 | `E_INVALIDARG` |
| 顶点着色器的 `kind` 不是 1 | 原因 | `E_INVALIDARG` |
| 几何着色器的 `kind` 不是 2（给定时） | 原因 | `E_INVALIDARG` |
| 像素着色器的 `kind` 不是 0（给定时） | 原因 | `E_INVALIDARG` |
| 顶点输出条目数超过 32 | 原因 | `E_INVALIDARG` |
| 几何输入或几何输出的条目数超过 32 | 原因 | `E_INVALIDARG` |
| 像素输入条目数超过 32 | 原因 | `E_INVALIDARG` |

成功返回 NULL。

## 日志行

拒绝时写一行错误行，同一类原因只在第一次写出全文，此后只计数：

```
d3d12_shader_link: graphics shader link rejected: <原因>
```

原因的原文：

```
graphics shader link: vertex output signature has 33 entries, which exceeds 32 (vs hash <32 位十六进制>, gs hash <32 位十六进制>, ps hash <32 位十六进制>)
graphics shader link: geometry input signature has 33 entries, which exceeds 32 (vs hash <...>, gs hash <...>, ps hash <...>)
graphics shader link: pixel input signature has 33 entries, which exceeds 32 (vs hash <...>, gs hash <...>, ps hash <...>)
graphics shader link: hVertexShader=NULL
graphics shader link: vertex shader kind=5 is not vertex (1)
graphics shader link: geometry shader kind=5 is not geometry (2)
graphics shader link: pixel shader kind=1 is not pixel (0)
```

未写的消费者输入写一行关键行，同一原因只写第一次：

```
d3d12_shader_link: pixel input <输入序号> at register <寄存器> mask 0x<掩码> has no vertex output (vertex hash <...>, pixel hash <...>); its value is undefined by the D3D rule, the driver does not fill it
d3d12_shader_link: geometry input <输入序号> at register <寄存器> mask 0x<掩码> has no vertex output (vertex hash <...>, geometry hash <...>); its value is undefined by the D3D rule, the driver does not fill it
d3d12_shader_link: pixel input <输入序号> at register <寄存器> mask 0x<掩码> has no geometry output (geometry hash <...>, pixel hash <...>); its value is undefined by the D3D rule, the driver does not fill it
```

图形管线状态的建成行里写顶点与像素两份键的条数与像素输入的链接计数：`position table vs in=<n> out=<n> ps in=<n> out=<n> linked=<n> unwritten=<n>`。几何键的输入输出条数与几何输入一侧的两项只进摘要，不写建成行。
