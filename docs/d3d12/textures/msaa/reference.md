# 多重采样资源的参考

上级：[多重采样资源](README.md)。规则见 [design.md](design.md)。mesa 的路径相对 `src/panfrost/d3d12/`。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `d3d12_texture_rules_sample_desc_valid(desc, sample_counts, err)` | `d3d12_texture.c`、单测 | 入：纹理描述、资源格式的采样数掩码、拒绝信息（可为空）。返回 1 或 0 | 采样数与质量档的校验。收下回 1；拒绝回 0 并写出第一个不合格的字段、原值、原因与 `E_INVALIDARG` |
| `d3d12_texture_rules_sample_style(quality)` | `d3d12_texture.c`、单测 | 入：`SampleDesc.Quality`。返回 `D3D12_TEXTURE_SAMPLE_STYLE_STANDARD` 或 `_CENTERED` | 质量档归样式；其余质量档按标准样式回答 |
| `d3d12_texture_sample_desc_check(dev, desc, err)` | 建立入口、分配信息查询（本文件内） | 入：设备、纹理描述、拒绝信息。返回 1 或 0 | 采样数大于 1 时经后端表的 `format_features` 取采样数掩码再调上一项；单采样直接调上一项 |

- 两个纯函数不分配内存、不写日志、不加锁。
- `d3d12_texture_sample_desc_check` 在每个采样数大于 1 的描述上查询一次后端。后端表没有 `format_features` 或查询失败时按拒绝写原因，返回 `E_FAIL` 或后端的 HRESULT。

## 常量

| 常量 | 值 | 含义 |
|---|---|---|
| `D3D12_TEXTURE_SAMPLE_COUNT_1`、`_2`、`_4`、`_8`、`_16` | `0x1`、`0x2`、`0x4`、`0x8`、`0x10` | 采样数掩码的位，位值就是采样数 |
| `D3D12_TEXTURE_SAMPLE_COUNT_MAX` | 16 | 采样数的上限，大于它的取值拒绝 |
| `D3D12_TEXTURE_SAMPLE_QUALITY_DEFAULT` | 0 | 缺省质量档，按标准样式 |
| `D3D12_TEXTURE_SAMPLE_QUALITY_STANDARD` | `0xFFFFFFFF` | 标准样式的质量档 [SDK: um/d3d10umddi.h:1789] |
| `D3D12_TEXTURE_SAMPLE_QUALITY_CENTERED` | `0xFFFFFFFE` | 中心样式的质量档 [SDK: um/d3d10umddi.h:1790] |
| `D3D12_TEXTURE_SAMPLE_STYLE_STANDARD`、`_CENTERED` | 0、1 | 纹理对象记下的采样样式 |

对齐常量 `D3D12_LAYOUT_ALIGNMENT_DEFAULT`（65536）、`D3D12_LAYOUT_ALIGNMENT_MSAA`（4194304）与门槛 `D3D12_LAYOUT_MSAA_SMALL_MIP0_MAX`（4 MiB）在 [纹理布局](../layouts/reference.md)的常量表。

## 纹理对象的字段

| 字段 | 来源 | 说明 |
|---|---|---|
| `sample_count` | 描述 | `SampleDesc.Count` 的原值 |
| `sample_quality` | 描述 | `SampleDesc.Quality` 的原值 |
| `sample_style` | `d3d12_texture_rules_sample_style` | 标准或中心，渲染通道按它设采样位置 |

## 调用次序

1. `d3d12_texture_rules_desc_valid`：描述逐项校验（不核 `SampleDesc`）。
2. `d3d12_texture_sample_desc_check`：采样数与质量档；采样数大于 1 时先取格式的采样数掩码。
3. 布局类别、建图像参数、后端查询、放置校验、建图像（[纹理资源](../texture-resources/design.md)的"建立"）。

分配信息查询的次序是 1、2，再按布局类别查询后端。

## 日志行

| 时机 | 行 |
|---|---|
| 建立入口拒绝 | `pfnCreateHeapAndResource: texture desc rejected: ResourceType=<类型>, <字段>=<原值> (<原因>), return 0x<HRESULT>` |
| 分配信息查询拒绝 | `pfnCheckResourceAllocationInfo: texture desc rejected: ResourceType=<类型>, <字段>=<原值> (<原因>), ResourceDataSize is written as UINT64_MAX (0xffffffffffffffff)` |
| 掩码无法取得 | 上两行的字段为 `SampleDesc.Count`，原因 `cannot be checked: this build has no format features backend` 或 `cannot be checked: the format features query failed` |

- 拒绝行写对象、字段与取值；同一原因只写第一次，之后计数。
- 建成行的 `samples <采样数>` 一项由[纹理资源](../texture-resources/reference.md)的"日志行"定义，本模块不新增日志行。
