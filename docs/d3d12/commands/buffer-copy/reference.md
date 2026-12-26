# 缓冲拷贝与立即写入的参考

上级：[缓冲拷贝与立即写入](README.md)。判定与录制规则见 [design.md](design.md)；两端缓冲的只读查询见[缓冲资源](../../memory/buffers/reference.md)；立即写入用的地址查找表见 [GPU 地址](../../memory/gpu-va/design.md)的"查找表"一节。

## 命令列表表的四项

实现都在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_copy.c`，声明在同目录 `d3d12_cmd_copy.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 11、13、51 与 56。四个入口都没有返回值：参数不合法写一行原因、跳过（立即写入逐参数跳过），录制中后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（[命令列表](../command-lists/reference.md)）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_recording_target`，后端失败的回报在同一个文件的 `d3d12_cmd_list_backend_failed`。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnResourceCopy`（下标 11） | 列表、目的与源的运行时资源句柄 | 按资源类型分派：两个缓冲按较小的 `Width` 经 `cmd_copy_buffer` 整段拷贝；两个纹理经 `cmd_copy_image` 每个平面、每个 mip 一个区域整拷；类型不配写原因跳过 |
| `pfnCopyBufferRegion`（_0003，下标 13） | 列表、目的与源的 `D3D12DDIARG_BUFFER_PLACEMENT`、字节数 | 区间按分配大小核对（两个 64 位比较），长度 0 什么也不录 |
| `pfnAtomicCopyBufferRegion`（_0003，下标 51） | 同上 | 与 `pfnCopyBufferRegion` 同型同一条路径，只写自己的入口名 |
| `pfnWriteBufferImmediate`（_0032，下标 56） | 列表、`Count`、`D3D12DDI_WRITEBUFFERIMMEDIATE_PARAMETER_0032` 数组、可选的 `D3D12DDI_WRITEBUFFERIMMEDIATE_MODE_0032` 数组 | 逐参数经查找表换算地址后写 4 字节；`MARKER_OUT` 先录一条全局屏障；`pModes` 为空按 `DEFAULT` |

- 立即写入的模式：`DEFAULT`=0、`MARKER_IN`=1、`MARKER_OUT`=2 [SDK: um/d3d12umddi.h:6170-6175]；`MARKER_IN` 与 `DEFAULT` 的录制没有差别，都按次序写。
- 拷贝两项的原子性没有单独的实现：对齐的 4、8 字节单次拷贝在 Mali 上按单个访问完成 [推断]（[design.md](design.md)的"原子拷贝"）。
- 表项的其余成员（派发、屏障、查询等）由各自的模块装表；本模块不改区表之外的项。

## 查找表一方的入口

声明在 `d3d12_va_map.h`，实现 `d3d12_va_map.c`；缓冲的登记与注销由资源模块（`d3d12_resource.c`）在建立与销毁时调用，查找由本模块的 `pfnWriteBufferImmediate` 调用。

| 入口 | 返回值 | 说明 |
|---|---|---|
| `d3d12_va_map_register(map, address, size, buffer)` | 无 | 登记区间 `[address, address + size)`；同一起始已有条目或条目内存不足写一行原因、不登记 |
| `d3d12_va_map_unregister(map, address)` | 无 | 按起始地址注销；没有这一条写一行原因 |
| `d3d12_va_map_lookup(map, address, out_buffer, out_offset, out_size)` | 命中真、未命中假 | floor 区间加末尾判定；命中交出后端缓冲、偏移与分配大小 |
| `d3d12_va_map_entry_count(map)` | 条目数 | 只读，供单测核对登记与注销配平 |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 拷贝或整段拷贝成功（详细开关） | `<入口名>: command list <地址>: copied size=<字节数>: dst <缓冲> offset=<偏移>, src <缓冲> offset=<偏移>`；`pfnResourceCopy` 没有 offset 两项 |
| 立即写入成功（详细开关） | `pfnWriteBufferImmediate: command list <地址>: pParams[<下标>] mode=<模式> written: buffer <缓冲> offset=<偏移> value=0x<数值>` |
| `MARKER_OUT` 的屏障（详细开关） | `pfnWriteBufferImmediate: command list <地址>: MARKER_OUT barrier recorded before pParams[<下标>]` |
| 长度 0、`Count` 0（详细开关） | `<入口名>: ... length 0 / count 0, nothing recorded` |
| 状态不是录制态 | `<入口名>: command list <地址> is created/closed, the call is rejected`；同一原因只写第一次 |
| 资源句柄为空、对象没有建出 | `<入口名>: command list <地址>: Dst/Src resource handle is NULL / resource <地址> is not a created buffer or texture, the copy is skipped` |
| 拷贝区间的一端不是缓冲 | `<入口名>: command list <地址>: Dst/Src resource <地址> type=<值> is not a buffer, the copy is skipped`；没有后端缓冲时 `... Dst/Src buffer <地址> has no backend buffer, the copy is skipped` |
| `ResourceCopy` 类型不配 | `pfnResourceCopy: command list <地址>: Dst resource <地址> type=<值> and Src resource <地址> type=<值> are not both buffers or both textures, the copy is skipped` |
| `ResourceCopy` 两个纹理不同形 | `pfnResourceCopy: command list <地址>: Dst texture <地址> (type=<值> mips=<n> layers=<n> planes=<n> samples=<n>) and Src texture <地址> (...) differ in shape, the copy is skipped` |
| `ResourceCopy` 两个纹理块字节数不同 | `pfnResourceCopy: command list <地址>: Dst texture <地址> format=<值> (<n> bytes per block) and Src texture <地址> format=<值> (<n> bytes per block) have different block sizes, the copy is skipped` |
| `ResourceCopy` 深度或模板平面与颜色不相容 | `pfnResourceCopy: command list <地址>: plane <n>: Dst texture <地址> format=<值> aspects=0x<位> and Src texture <地址> format=<值> aspects=0x<位>, maintenance8=<0/1>: depth or stencil to color needs maintenance8 and a format pair from the Vulkan formats-compatible-zs-color list, the copy is skipped` |
| `ResourceCopy` 纹理没有后端图像、区域数组分配失败 | `pfnResourceCopy: command list <地址>: Dst texture <地址> image=<地址> or Src texture <地址> image=<地址> has no backend image, the copy is skipped` / `cannot allocate <n> copy region(s), the copy is skipped` |
| `ResourceCopy` 纹理拷贝成功（详细开关） | `pfnResourceCopy: command list <地址>: copied <n> texture region(s): src image <地址>, dst image <地址>, mips=<n> layers=<n> planes=<n>` |
| 区间越界或回绕 | `<入口名>: command list <地址>: Dst/Src offset=<偏移> plus length=<长度> exceeds the resource size=<大小>, the copy is skipped` |
| 立即写入的模式、对齐、地址不在缓冲内 | `pfnWriteBufferImmediate: command list <地址>: pParams[<下标>] mode=<值> is not one of D3D12DDI_WRITEBUFFERIMMEDIATE_MODE (0..2) / Dst=0x<地址> is not 4-byte aligned / Dst=0x<地址> is not inside any created buffer, the parameter is skipped`；同一原因只写第一次 |
| 查找表的登记失败 | `d3d12_va_map_register: out of memory for the entry of address 0x<地址> size=<十进制> (buffer <句柄>), the range is not registered`；同一原因只写第一次。区间重叠与起始地址相同时仍然登记，注销按登记交回的条目进行，没有别的失败行 |
| 拆设备时表里有残留条目 | `d3d12_va_map_destroy: <条数> address range(s) were not unregistered ...` |
| 后端缺失或失败 | `<入口名>: ... no command copy backend / no command copy image backend / no command barrier backend / no command update backend / backend cmd_copy_buffer / cmd_copy_image / cmd_barrier / cmd_update_buffer returned HRESULT 0x<值> ...`；同一原因只写第一次；PanVK 一侧的原因行见[命令缓冲接入的参考](../cmdbuf-hook/reference.md) |

## 电脑上的检查

单测 `D12-CMD-BCOPY`（`mesa` 的 `src/panfrost/d3d12/tests/d3d12_cmd_copy_test.c`，假后端与假运行时）与 `D12-MEM-GVA (va map)`（`tests/d3d12_va_map_test.c`，直接对表登记与注销）：覆盖的用例见 [testing.md](testing.md)。上板时要核对的项见[命令缓冲接入的测试](../cmdbuf-hook/testing.md)的"开发板上的检查"。
