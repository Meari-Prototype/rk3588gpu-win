# 紧密放置对齐的排障

本文件按现象列出本模块在开发板上出现过的故障、原因与处理。探针各项的输入与期望见 [testing.md](testing.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| `mem_tight_tex` 为 `FAIL`，原因 `item=plain want align=4096 got align=65536 size=65536`：不带紧密标志的 64×64 `R8G8B8A8_UNORM` 纹理期望 4096，驱动回答 65536 | 探针期望不符合规范，驱动回答正确。`plain` 一项的 `Alignment` 为 0，规范规定此时运行时对非多重采样纹理取 64 KiB；4 KiB 是应用显式填 `Alignment = 4096` 时的小资源特例 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:172-178] | 探针把 `plain` 的期望改为 65536，另加 `small` 一项（不带标志、`Alignment = 4096`，期望 4096）作"紧密不比不紧密差"的对照 |
| `mem_tight_tex` 的 `tight_rt` 一行为 `size=18446744073709551615 align=65536`，该项仍判通过 | `size` 为 `UINT64_MAX` 表示查询失败，探针只判对齐，误判通过；纹理描述的布局为 `ROW_MAJOR`，规范的小资源规则只对 `UNKNOWN` 布局成立 [参考: ext-src/ms-sdk-api-d3d12/sdk-api-src/content/d3d12/ns-d3d12-d3d12_resource_desc.md:173-175] | 探针的纹理描述改用 `D3D12_TEXTURE_LAYOUT_UNKNOWN`；每项另判 `size` 不为 `UINT64_MAX`，查询失败一律判失败 |
