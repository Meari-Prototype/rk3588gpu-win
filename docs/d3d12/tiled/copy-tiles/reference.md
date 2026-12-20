# 块拷贝的参考

上级：[块拷贝](README.md)。判定次序、线性布局与屏障见 [design.md](design.md)。

## 入口与函数

| 函数 | 文件 | 说明 |
|---|---|---|
| `d3d12_cmd_list_copy_tiles` | `d3d12_cmd_tile_copy.c` | 命令列表表下标 12（`PFND3D12DDI_COPYTILES`，`APIENTRY`），装表在 `d3d12_cmd_area.c` |
| `d3d12_cmd_tile_copy_prepare` | `d3d12_cmd_tile_copy.c` | 计划：标志、采样数、每块计划、线性缓冲区间。通过返回 1 并填计划；拒绝返回 0，`err` 写出字段、取值与原因。不写日志、不分配 |
| `d3d12_tile_copy_plan` | `d3d12_tile_rules.h` | 每块的子资源、像素盒、缓冲偏移、行距与有效字节数（纯函数） |
| `d3d12_tile_copy_flags_valid` | `d3d12_tile_rules.h` | 未知位与两个方向位同时置时拒绝 |

入口原型见 [SDK: um/d3d12umddi.h:1852-1873]。

## 结构

### struct d3d12_cmd_tile_copy_plan

| 字段 | 内容 |
|---|---|
| `to_resource` | 真：线性缓冲 → 保留资源；假：保留资源 → 线性缓冲（含两个方向位都不置） |
| `no_hazard` | 含 `NO_HAZARD`：省去拷贝之前的那次屏障 |
| `is_buffer` | 保留资源是缓冲 |
| `aspect` | 纹理一侧的 aspect：带深度模板标志取深度，其余取颜色 |
| `row_length`、`image_height` | 纹理一侧缓冲区域的行长与图像高度（纹素），等于块宽与块高；缓冲为 0 |
| `count`、`items` | 块数与每块的计划 |

### struct d3d12_tile_copy_item

| 字段 | 内容 |
|---|---|
| `resource_tile` | 资源块号 |
| `subresource` | 子资源（切片 × 级数 + mip 级） |
| `x`、`y`、`z`、`width`、`height`、`depth` | 像素盒，右下缘裁到 mip 尺寸；缓冲为字节起点与有效字节数 |
| `resource_byte_offset` | 缓冲：该块在资源里的起始字节 |
| `buffer_offset` | `BufferStartOffsetInBytes + 65536 × i` |
| `buffer_row_pitch` | 纹理：整块宽的字节数（含采样数）；缓冲：有效字节数 |
| `rows` | 有效块行数：非压缩等于像素高，BC 为 `ceil(高 ÷ 4)`，缓冲为 1 |
| `valid_bytes` | 本块在线性缓冲里触及的字节数 |

## 标志

| 枚举 | 取值 | 处理 |
|---|---|---|
| `D3D12DDI_TILE_COPY_FLAG_NO_HAZARD` | 0x1 | 省去拷贝之前的屏障 |
| `D3D12DDI_TILE_COPY_FLAG_LINEAR_BUFFER_TO_SWIZZLED_TILED_RESOURCE` | 0x2 | 线性缓冲 → 保留资源 |
| `D3D12DDI_TILE_COPY_FLAG_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER` | 0x4 | 保留资源 → 线性缓冲 |
| 其余位 | — | 拒绝 |

枚举定义见 [SDK: um/d3d12umddi.h:613-670]。

## 日志行

| 场合 | 行（开头部分） |
|---|---|
| 入参（第一次关键行，之后详细行） | `pfnCopyTiles: args: cmdlist=… resource=… coord=(x,y,z,sub=…) size=(tiles=…,box=…,WxHxD) buffer=… buffer_offset=… flags=0x…` |
| 资源一侧 | `pfnCopyTiles: command list …: hResource … is not a created resource, the copy is skipped`；`… is not a reserved (tiled) resource, the copy is skipped`；`reserved resource … has no backend <buffer\|image>, the copy is skipped` |
| 线性一侧 | `… hBuffer … is not a created resource …`；`… hBuffer … ResourceType=… is not a buffer …`；`… hBuffer … has no backend buffer …` |
| 区域指针为空 | `… pRegionStartCoord=… pRegionSize=…, a region pointer is NULL, the copy is skipped` |
| 块数过大 | `… NumTiles=… exceeds the resource tile count …, the copy is skipped` |
| 计划被拒 | `pfnCopyTiles: command list …: reserved resource … (ResourceType=… Format=… SampleDesc.Count=…), linear buffer … Width=…: coord=(…) size=(…) BufferStartOffsetInBytes=… Flags=0x…: <字段>=<值> <原因>, the copy is skipped` |
| 线性缓冲的对齐 | `… linear buffer … starts at offset=… in the heap buffer, not a multiple of the copy alignment=…, the copy is skipped` |
| 后端失败 | `… backend cmd_copy_<buffer_to_image\|image_to_buffer> returned HRESULT … (image …, buffer …, regions=…), the copy is not recorded`；`… backend cmd_copy_buffer returned HRESULT … (tile i of n: …), the rest of the copy is not recorded`；`… backend cmd_barrier returned HRESULT … for the transfer barrier <before\|after> the copy` |
| 完成（详细行） | `pfnCopyTiles: command list …: copied <n> tile(s) <buffer to resource\|resource to buffer>: …, no_hazard=<0\|1>` |

计划被拒时的原因串取自规则头，例如 `contains unknown tile copy flag bits`、`combines mutually exclusive copy direction flags`、`CopyTiles does not support multisampled tiled resources (…)`、`BufferStartOffsetInBytes must be a multiple of 65536`、`CopyTiles cannot access packed mip tiles`、`CopyTiles region reaches packed mip tiles`、`a tile of the copy ends beyond the linear buffer Width`。
