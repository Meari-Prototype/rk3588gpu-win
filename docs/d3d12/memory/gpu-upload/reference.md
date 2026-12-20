# GPU 上传堆的参考

上级：[GPU 上传堆](README.md)。换算与分工见 [design.md](design.md)。

## 能力 1080

| 项 | 取值 |
|---|---|
| 能力类型 | `D3D12DDICAPS_TYPE_OPTIONS_0098`（1080） |
| 结构 | `D3D12DDI_OPTIONS_DATA_0098`，4 字节，一个 `BOOL` [SDK: um/d3d12umddi.h:11906-11909] |
| 字段 | `L1MemoryFullyCpuAccessible`，本驱动回答 `TRUE` |
| 接受的 `DataSize` | 4；开发板实测运行时以 4 查询 |
| 其他 `DataSize` | 返回 `E_INVALIDARG`（0x80070057），不写 `pData` |
| 与驱动等级的关系 | 无：NULL、core、generic 与 11_0 回答相同 |
| 与开发者模式的关系 | 无：驱动不读注册表，开发者模式由运行时核对 |

这一位是运行时判断当前设备能不能建 GPU 上传堆的依据，集成显卡上恒为真 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:98-105]。回答只写结构的 4 个字节，`DataSize` 更大时其余字节保持调用方的原值。

## 日志行

能力查询只写摘要，第一个字节的含义由回复函数写出：

```
pfnGetCaps: Type=1080 DataSize=4 answer=L1MemoryFullyCpuAccessible=TRUE
```

`DataSize` 不是 4 时，入口写拒绝行，包含类型、`DataSize`、`pData` 是否为空与接受的 `DataSize`：

```
pfnGetCaps: invalid argument: Type=1080 DataSize=8 pData=valid (accepted DataSize=4), return E_INVALIDARG (0x80070057)
```

带详细日志开关时另有一行 `pfnGetCaps: Type=1080 DataSize=4 pData=valid, ret=0x00000000 answer="L1MemoryFullyCpuAccessible=TRUE"`。

## 堆的建堆行

GPU 上传堆的建堆入参行与其他 CPU 可见堆同形，字段为 `ByteSize`、`Alignment`、`MemoryPool`、`CPUPageProperty`、`Flags`、`CreationNodeMask` 与 `VisibleNodeMask`（[堆](../heaps/reference.md)的"日志行"）。开发板实测（11_0）：

```
pfnCreateHeapAndResource: args: heap desc <地址> ByteSize=65536 Alignment=65536 MemoryPool=0 CPUPageProperty=1 Flags=0x2e CreationNodeMask=1 VisibleNodeMask=1
```

`MemoryPool=0` 是 DDI 的 L0，`CPUPageProperty=1` 是 DDI 的写合并；API 侧对应的取值是 `MemoryPoolPreference=1`（`L0`）与 `CPUPageProperty=2`（`WRITE_COMBINE`）。

## 探针的行

`d3d12probe -mem` 的 `mem_heap_caps` 每台设备一行，其中与本模块有关的字段：

| 字段 | 含义 |
|---|---|
| `arch1_hr`、`uma`、`ccuma` | `D3D12_FEATURE_ARCHITECTURE1` 的返回值、`UMA` 与 `CacheCoherentUMA`；探针据此计算 GPU 上传堆的期望属性 |
| `o16_hr`、`gpu_upload` | `D3D12_FEATURE_D3D12_OPTIONS16` 的返回值与 `GPUUploadHeapSupported` |

`mem_gpu_upload` 每台设备一行：

| 字段 | 含义 |
|---|---|
| `props_cpu`、`props_pool` | `GetCustomHeapProperties(0, GPU_UPLOAD)` 返回的 API 取值 |
| `expect_cpu`、`expect_pool` | 按 `ARCHITECTURE1` 换算的期望值 |
| `supported` | 运行时 `GPUUploadHeapSupported` 的取值 |
| `create_hr` | 64 KiB GPU 上传缓冲的建出结果 |
| `cpu_to_gpu_fnv`、`gpu_to_cpu_fnv`、`mismatch` | CPU 写、GPU 读与 GPU 写、CPU 读两个方向的 FNV-1a 与不一致字节数 |
| `shared_hr` | 带 `SHARED` 的同类堆的返回值，只记录 |

开发板实测（11_0、两个架构相同）：`props_cpu=2 props_pool=1 expect_cpu=2 expect_pool=1 supported=1 create_hr=0x00000000 cpu_to_gpu_fnv=0x37929dc5 gpu_to_cpu_fnv=0x83d09dc5 mismatch=0 shared_hr=0x80070057`。

## 接受的取值

| 项 | 取值 |
|---|---|
| 1080 的 `DataSize` | 4 |
| 1080 的 `pData` | 非空，4 字节可写 |
| GPU 上传堆的堆类型（API） | `D3D12_HEAP_TYPE_GPU_UPLOAD`（5）[参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:30-36] |
| 堆的 CPU 页属性与内存池（API） | `_UNKNOWN`，由运行时换算 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:39] |
| 堆的 DDI 参数 | `MemoryPool=0`、`CPUPageProperty=1`（本平台，开发板实测） |

本模块没有开关，也不读环境变量。
