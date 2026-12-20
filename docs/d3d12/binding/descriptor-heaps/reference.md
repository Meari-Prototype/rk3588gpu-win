# 描述符堆的参考

上级：[描述符堆](README.md)。记录、句柄、分配布局与建立步骤见 [design.md](design.md)。

## 设备核心表项

descriptors 区在 `d3d12_descriptor_area.c` 里装上下面六项，另装拷贝两项（`d3d12_descriptor_copy.c`）与 CBV、SRV、UAV、RTV、DSV 五个视图入口和采样器入口（缓冲视图、纹理视图与采样器模块）。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 行为 |
|---|---|
| `pfnCalcPrivateDescriptorHeapSize` | 返回对象头加 N × 64 加 N × 16。参数不合法或放不进 `SIZE_T` 时返回 0，并写入原因 |
| `pfnCreateDescriptorHeap` | 在私有内存里建立堆。参数不合法时返回 `E_INVALIDARG`。放不进 `SIZE_T` 时返回 `E_OUTOFMEMORY`。内嵌堆失败时返回它的 `HRESULT` |
| `pfnDestroyDescriptorHeap` | 着色器可见堆先解除映射，再销毁内嵌堆。没有建出的对象不改变分配计数 |
| `pfnGetDescriptorSizeInBytes` | 类型 0～3 返回 64。其他类型返回 0，并写入原因 |
| `pfnGetCPUDescriptorHandleForHeapStart` | 返回第一条记录的地址。没有建出时返回 0 |
| `pfnGetGPUDescriptorHandleForHeapStart` | 返回 `(堆序号 << 32) | (0 × 64)`，即本堆序号的起点。CPU 侧堆返回 0，这不是拒绝 |

原型是 `_0001`：`D3D12DDIARG_CREATE_DESCRIPTOR_HEAP_0001`、`PFND3D12DDI_CALC_PRIVATE_DESCRIPTOR_HEAP_SIZE_0001`、`PFND3D12DDI_CREATE_DESCRIPTOR_HEAP_0001` [SDK: um/d3d12umddi.h:826-832]、[SDK: um/d3d12umddi.h:1921-1927]。

## 给其他模块的函数

函数在 `d3d12_descriptor_heap.h`。对象字段不对外。

| 函数 | 返回值 |
|---|---|
| `d3d12_descriptor_heap_is_created` | 建出之后为真 |
| `d3d12_descriptor_heap_type` | 堆的类型。没有建出时返回 `NUM_TYPES` |
| `d3d12_descriptor_heap_count` | 描述符个数。没有建出时返回 0 |
| `d3d12_descriptor_heap_shader_visible` | 带着色器可见标志时为真 |
| `d3d12_descriptor_heap_embedded` | 内嵌的内存堆。CPU 侧堆返回 `NULL` |
| `d3d12_descriptor_heap_from_cpu_handle` | 由 CPU 句柄与期望类型找到堆和下标。找不到时返回 `NULL`，不写日志 |
| `d3d12_descriptor_heap_gpu_index` | GPU 句柄的高 32 位等于本堆序号、低 32 位是 64 的整数倍、换出的下标小于个数时写出下标。句柄属于别的堆时高 32 位不同，因此这一处同时判定归属 |
| `d3d12_descriptor_write` | 写入 56 字节。失败时写原因并返回假 |
| `d3d12_descriptor_view_write` | 写入第 index 条的 16 字节视图参数。参数为空时写成空视图。失败时写原因并返回假 |
| `d3d12_descriptor_view_read` | 读出第 index 条的视图参数。堆没建出、下标越界或输出为空时返回假，输出写成空视图，不写日志 |
| `d3d12_descriptor_view_from_cpu_handle` | 由 CPU 句柄、期望类型找到堆、下标与视图参数。任一步不成立时返回 `NULL`，不写日志 |
| `d3d12_descriptor_heap_hw_cpu`、`_hw_gpu` | 硬件描述符数组的 CPU 指针与 GPU 地址 |
| `d3d12_descriptor_heap_second_cpu`、`_second_gpu` | 第二段的 CPU 指针与 GPU 地址。CBV/SRV/UAV 堆是辅助数组，采样器堆是保留区 |
| `d3d12_descriptor_heap_tail_cpu`、`_tail_gpu` | 尾部 SSBO 描述符。采样器堆与 CPU 侧堆返回 `NULL` 与 0 |

GPU 句柄的编码见 [design.md](design.md) 的"两种句柄"：高 32 位是建堆时向设备取的堆序号（从 1 起），低 32 位是下标乘 64；CPU 侧堆、RTV 与 DSV 没有序号，句柄为 0。内嵌堆的真实 GPU 地址不写进句柄，由 `d3d12_descriptor_heap_embedded` 与描述符集一侧取用。

`d3d12_descriptor_write` 的 `payload` 指向 56 字节。着色器可见堆把前 32 字节写到 GPU 的硬件描述符。CBV/SRV/UAV 堆再把辅助 24 字节和 8 个 0 写到辅助数组。函数不读 GPU 内存。

`d3d12_descriptor_view_write` 的第三项指向 16 字节的视图参数，为空时写成空视图。这一份只在 CPU 侧，不写 GPU 内存；布局见 [design.md](design.md#视图参数)。

## 日志行

着色器可见堆每次都写。CPU 侧堆在每台设备上第一块写一行，其后仅在 `RK_D3D12_VERBOSE` 打开时写。

| 触发 | 日志行 |
|---|---|
| 建立 | `pfnCreateDescriptorHeap: descriptor heap <地址> created: type <名>, <n> descriptors, flags 0x<x>, node mask 0x<x>, increment 64, cpu start 0x<x>, gpu start 0x<x>, descriptor sets <n>, embedded heap <地址>` |
| 销毁 | `pfnDestroyDescriptorHeap: descriptor heap <地址> destroyed` |
| 内嵌堆建立 | `pfnCreateHeapAndResource: heap <地址> created: ... hResource=<空>` |
| 求大小被拒 | `pfnCalcPrivateDescriptorHeapSize: descriptor heap: ... , return 0x........` |
| 建立被拒 | `pfnCreateDescriptorHeap: descriptor heap: ... , return 0x........` |
| 内嵌堆建立失败 | `pfnCreateDescriptorHeap: descriptor heap <地址> embedded heap create failed (HRESULT 0x........), type <名>, NumDescriptors=<n>` |
| 映射失败 | `pfnCreateDescriptorHeap: descriptor heap <地址> embedded heap <地址> map failed (HRESULT 0x........), the embedded heap is released` |
| 视图参数写入被拒 | `d3d12_descriptor_view_write: descriptor heap <地址> has not been created, index=<n>, ...` 或 `... index=<n> is outside count=<n>, the view parameters are not written` |

`descriptor sets` 是建成的外部描述符集个数。着色器可见的 CBV/SRV/UAV 堆是 2，采样器堆是 1，CPU 侧堆、RTV 与 DSV 是 0。拒绝的同一原因仅写第一次，之后计数。
