# 硬件资源表接入的参考

上级：[硬件资源表接入](README.md)。字段与理由见 [design.md](design.md)。

声明在 `src/panfrost/vulkan/panvk_d3d12.h`（子头 `panvk_d3d12_api_bind.h`）的绑定一节，实现在 `src/panfrost/vulkan/panvk_d3d12_bind.c`。路径相对 mesa 源码树的根目录。

## 入口

| 接口 | 调用条件 | 返回 | 所有权 |
|---|---|---|---|
| `panvk_d3d12_internal_heap_set_create` | 逻辑设备已建好；布局与输出非空；GPU 地址与 CPU 映射非 0 且按 32 字节对齐；个数从 1 到布局的 `desc_count`；布局的 `dyn_buf_count` 为 0 | 成功 `VK_SUCCESS` 并交出集合；参数不合法 `VK_ERROR_INITIALIZATION_FAILED`，不写输出；主机内存不足 `VK_ERROR_OUT_OF_HOST_MEMORY`，不写输出 | 成功后集合归调用方。GPU 地址与映射仍归调用方 |
| `panvk_d3d12_internal_heap_set_destroy` | 设备或集合为空时什么也不做。集合的 `pool` 必须为空 | 无。`pool` 非空时写原因并且不释放 | 释放集合对象，放下对布局的那一次引用。不释放 GPU 地址与映射 |
| `panvk_d3d12_internal_heap_set_query` | 集合与输出非空。只供单测 | 读到字段时为真；参数为空时为假 | 不改所有权 |
| `panvk_d3d12_internal_cmd_bind_heap_sets` | 逻辑设备已建好；命令缓冲非空；`sets` 非空；阶段为 `VK_SHADER_STAGE_COMPUTE_BIT` 或 `VK_SHADER_STAGE_ALL_GRAPHICS`；非空集合的布局 `dyn_buf_count` 为 0 | 已调用分发表时 `VK_SUCCESS`；参数、阶段或动态缓冲不合规，或 `CmdBindDescriptorSets2KHR` 为空时 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权。命令缓冲按阶段把集合指针存进计算或图形描述符状态 |
| `panvk_d3d12_internal_cmd_push_root` | 逻辑设备已建好；命令缓冲非空；阶段为计算或全部图形；`size` 不超过 256 且是 4 的倍数；`size` 非 0 时 `data` 非空 | `size` 为 0 或已调用分发表时 `VK_SUCCESS`；参数、阶段或 `size` 不合规，或 `CmdPushConstants2KHR` 为空时 `VK_ERROR_INITIALIZATION_FAILED` | 不改所有权。`data` 只在调用期间读取 |
| `panvk_d3d12_internal_cmd_compute_bindings_for_test` | 逻辑设备已建好；命令缓冲与 `out_sets` 非空；`push_bytes` 不超过 256，非 0 时 `out_push` 非空。只供单测 | 架构为 v10 且参数齐全时为真；否则为假 | 不改所有权 |
| `panvk_d3d12_internal_cmd_gfx_bindings_for_test` | 与计算读回入口相同。只供单测 | 与计算读回入口相同；读到的是图形描述符状态，推常量区与计算读回入口同一块 | 不改所有权 |

- 建、拆、绑定与推常量都在拆逻辑设备之前完成。拆集合早于拆布局，也早于解除映射。
- 七个入口都不加锁。同一个集合的建、用、拆由调用方串行化。
- `VkResult` 原样返回。折算成 `HRESULT` 是调用方的事，规则见[内部接口](../../backend/internal-api/design.md)的“返回码”。

## 取值

| 参数 | 取值 |
|---|---|
| 阶段 | 只收 `VK_SHADER_STAGE_COMPUTE_BIT` 或 `VK_SHADER_STAGE_ALL_GRAPHICS` |
| 对齐 | GPU 地址与 CPU 映射都按 32 字节对齐，且非 0 |
| 个数 | 1 到布局的 `desc_count`。第 0 套上限 1,000,000，第 1 套 4080，第 2 套 1 |
| 绑定 | `firstSet` 0，四套，`layout` 为 `VK_NULL_HANDLE`，动态偏移个数 0 |
| 空套 | `sets` 的某一项可以是 `VK_NULL_HANDLE`；第 3 套是当前根签名的静态采样器集合，根签名没有静态采样器时为空 |
| 推常量 | 偏移 0；`size` 为 0 到 256，并且是 4 的倍数；`size` 为 0 时不调用分发表 |
| 脏范围 | `dirty_min` 为 `SIZE_MAX`，`dirty_max` 为 0 |
| `pool` | 空。查询结果里 `pool_is_null` 为真 |

## 查询结果

`struct panvk_d3d12_heap_set_info` 给单测读字段，前端不靠它访问集合。

| 字段 | 含义 |
|---|---|
| `gpu_address` | `descs.dev` |
| `host_address` | `descs.host` |
| `desc_count` | 描述符个数 |
| `layout` | 建立时传入的布局句柄 |
| `pool_is_null` | `pool` 是否为空 |
| `dirty_min`、`dirty_max` | 脏范围 |

资源表项用 `panvk_resource_table_entry_calc` 从 GPU 地址和个数计算：描述符大小取 32。个数与地址都非 0 时，表项地址等于 GPU 地址，字节数等于个数乘 32。

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `panvk_d3d12: heap set create rejected: device is <NULL 或 valid>, layout is <NULL 或 valid>, out is <NULL 或 valid>; the call needs non-null objects` | 建集合的对象为空 | 只写第一次 |
| `panvk_d3d12: heap set create rejected: gpu_address 0x<十六进制> is not a non-zero multiple of 32` | GPU 地址为 0 或未按 32 字节对齐 | 只写第一次 |
| `panvk_d3d12: heap set create rejected: host_address <指针> is not a non-zero multiple of 32` | CPU 映射为空或未按 32 字节对齐 | 只写第一次 |
| `panvk_d3d12: heap set create rejected: desc_count <个数>, layout desc_count <上限>; count must be 1..layout desc_count` | 个数为 0 或超过布局上限 | 只写第一次 |
| `panvk_d3d12: heap set create rejected: layout <指针> dyn_buf_count <个数>; an external set does not fill dyn_bufs` | 布局含动态缓冲 | 只写第一次 |
| `panvk_d3d12: heap set create failed: host allocation of <字节数> bytes returned NULL` | 集合对象分配失败 | 只写第一次 |
| `panvk_d3d12: heap set destroy rejected: set <指针> pool <指针>; only a set with a null pool is freed here` | 集合来自描述符池，不在这里释放 | 只写第一次 |
| `panvk_d3d12: bind heap sets rejected: device is <NULL 或 valid>, command buffer is <NULL 或 valid>, sets is <NULL 或 valid>` | 绑定的对象为空 | 只写第一次 |
| `panvk_d3d12: bind heap sets rejected: stage flags 0x<十六进制>; only VK_SHADER_STAGE_COMPUTE_BIT (0x20) or VK_SHADER_STAGE_ALL_GRAPHICS (0x1f) is accepted` | 绑定的阶段不是计算或全部图形之一 | 只写第一次 |
| `panvk_d3d12: bind heap sets rejected: set <下标> <指针> layout dyn_buf_count <个数>; dynamic offsets are not passed` | 要绑定的集合带动态缓冲 | 只写第一次 |
| `panvk_d3d12: bind heap sets rejected: CmdBindDescriptorSets2KHR on device <指针> is NULL` | 分发表里的绑定入口为空 | 只写第一次 |
| `panvk_d3d12: push root rejected: device is <NULL 或 valid>, command buffer is <NULL 或 valid>, data is <NULL 或 valid>, size <字节数>` | 推常量的对象为空，或字节数非 0 而数据为空 | 只写第一次 |
| `panvk_d3d12: push root rejected: stage flags 0x<十六进制>; only VK_SHADER_STAGE_COMPUTE_BIT (0x20) or VK_SHADER_STAGE_ALL_GRAPHICS (0x1f) is accepted` | 推常量的阶段不是计算或全部图形之一 | 只写第一次 |
| `panvk_d3d12: push root rejected: size <字节数>; size must be a multiple of 4 and at most 256` | 推常量超过 256 字节或不是 4 的倍数 | 只写第一次 |
| `panvk_d3d12: push root rejected: CmdPushConstants2KHR on device <指针> is NULL` | 分发表里的推常量入口为空 | 只写第一次 |
| `panvk_d3d12: heap set query rejected: set is <NULL 或 valid>, out is <NULL 或 valid>` | 查询的参数为空 | 只写第一次 |
| `panvk_d3d12: command buffer binding readback rejected: device is <NULL 或 valid>, physical device is <NULL 或 valid>, command buffer is <NULL 或 valid>, out_sets is <NULL 或 valid>, out_push is <NULL 或 valid>, push_bytes <字节数>` | 读回命令缓冲的参数不合法 | 只写第一次 |
| `panvk_d3d12: command buffer binding readback rejected: gpu_id 0x<十六进制> is arch <架构号>; this file reads the v10 command buffer` | 运行中的架构不是 v10 | 只写第一次 |

- 每一行都以 `panvk_d3d12:` 开头。
- 同一原因只写第一次，之后只计数。
