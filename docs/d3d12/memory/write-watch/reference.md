# 写监视堆的参考

上级：[写监视堆](README.md)。运行时的路径与实测见 [design.md](design.md)。

## 堆标志

| 标志 | API 取值 | 含义 |
|---|---|---|
| `D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH` | 0x200 | 堆支持 `MEM_WRITE_WATCH`，系统记录写过的页；不能与 `DEFAULT` 或 `CPU_PAGE_PROPERTY_UNKNOWN` 组合 |
| `D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS` | 0xc0 | 只放缓冲 |
| `D3D12_HEAP_FLAG_TOOLS_USE_MANUAL_WRITE_TRACKING` | 0x2000 | 由工具改写、供手动写入跟踪使用；能力为假时使用即错误 |
| 写监视堆的组合 | 0x2c0 | `ALLOW_ONLY_BUFFERS \| ALLOW_WRITE_WATCH` |
| 手动写入跟踪的组合 | 0x20c0 | `ALLOW_ONLY_BUFFERS \| TOOLS_USE_MANUAL_WRITE_TRACKING` |

依据见 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ne-d3d12-d3d12_heap_flags.md:86-88]、[参考: ext-src\ms-directx-headers-tight\d3d12.h:3436]。

## DDI 的堆标志

| 位 | 值 | 名称 |
|---|---|---|
| 0x2 | 2 | `D3D12DDI_HEAP_FLAG_NON_RT_DS_TEXTURES` |
| 0x4 | 4 | `D3D12DDI_HEAP_FLAG_BUFFERS` |
| 0x8 | 8 | `D3D12DDI_HEAP_FLAG_COHERENT_SYSTEMWIDE` |
| 0x10 | 16 | `D3D12DDI_HEAP_FLAG_PRIMARY` |
| 0x20 | 32 | `D3D12DDI_HEAP_FLAG_RT_DS_TEXTURES` |
| 0x40 | 64 | `D3D12DDI_HEAP_FLAG_0041_DENY_L0_DEMOTION` |
| 0x80 | 128 | `D3D12DDI_HEAP_FLAG_0115_IMPLICIT` |

来源 [SDK: um/d3d12umddi.h:316-323]。这七位里没有写监视位，也没有手动写入跟踪位。

## DDI 上看到的参数

开发板实测（11_0 与缺省核心级相同；当时驱动缺省报核心级）：64 KiB 的写监视堆在 `pfnCreateHeapAndResource` 的入参行是：

```
ByteSize=65536 Alignment=65536 MemoryPool=0 CPUPageProperty=1 Flags=0x2e CreationNodeMask=1 VisibleNodeMask=1
```

回读堆与写回的自定义堆的 `CPUPageProperty=2`。`Flags=0x2e` 是 `NON_RT_DS_TEXTURES | BUFFERS | COHERENT_SYSTEMWIDE | RT_DS_TEXTURES`，与普通 CPU 可见堆的取值相同。API 的 0x2c0 在 DDI 上不出现。

## 能力查询

| 能力 | 字段 | 开发板实测 | 与 DDI 的关系 |
|---|---|---|---|
| `D3D12_FEATURE_D3D12_OPTIONS16` | `GPUUploadHeapSupported` | 两个等级都是 1 | 由能力 1080 决定（[GPU 上传堆](../gpu-upload/design.md)） |
| `D3D12_FEATURE_D3D12_OPTIONS17` | `ManualWriteTrackingResourceSupported` | 0 | DDI 里没有对应能力 [推断] |
| `D3D12_FEATURE_D3D12_OPTIONS20` | `ComputeOnlyWriteWatchSupported` | 两个等级都是 1 | DDI 里没有对应能力 [推断] |

`OPTIONS17` 缺省为假、由工具改写 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:194-205]。`OPTIONS20` 的回答由运行时给出。

## 探针的行

`d3d12probe -mem` 的 `mem_write_watch` 每种堆一行：

| 字段 | 含义 |
|---|---|
| `heap`、`flags` | 堆的种类与 API 标志（0x2c0） |
| `create_hr`、`place_hr`、`map_hr` | 建堆、放置缓冲、映射的返回值 |
| `ww_ret`、`ww_err` | `GetWriteWatch` 的返回值；非 0 时为 `GetLastError()` |
| `count`、`gran`、`offsets` | 报告的页数、粒度与相对映射起点的偏移 |
| `reset_count` | 复位后再次查询的页数 |
| `data_fnv` | 数据核对得到的 FNV-1a |
| `judged` | 1 表示参与判定；无法创建的非默认堆为 0，只记录 |

`mem_manual_track` 一行：

| 字段 | 含义 |
|---|---|
| `manual_track` | `ManualWriteTrackingResourceSupported` 的取值 |
| `flags` | API 标志（0x20c0） |
| `create_hr` | 建堆的返回值 |
| `judged` | 能力为假（0）时为 1，期望建堆失败；能力为真或查询失败时为 0，只记录 |

开发板实测：`11_0` 下建成的五种堆每行 `ww_ret=0 ww_err=0 count=3 gran=4096 offsets=0x0,0x5000,0xf000 reset_count=0`；核心级设备上建成四种，`gpu_upload` 由运行时返回 `0x80070057`；`default` 的 `create_hr=0x80070057`；`mem_manual_track` 的 `manual_track=0 flags=0x20c0 create_hr=0x80070057 judged=1`。

## 日志行

- 驱动对写监视堆没有专有日志：建堆行与普通 CPU 可见堆相同（[堆](../heaps/reference.md)的"日志行"）。
- 运行时在调用驱动之前拒绝的组合（`default` 与手动写入跟踪）在用户态驱动日志里没有对应的入口行；这就是"拒绝发生在驱动之前"的判据。
- 建成的堆的映射行与普通堆相同：`pfnMapHeap: heap <地址> hAllocation=0x… -> CPU pointer … (map count 1), size=65536, CPUPageProperty=…`。

## 返回码

| 情形 | 返回值 |
|---|---|
| `default` 带写监视标志 | `0x80070057`，运行时拒绝 |
| `upload`、`readback`、`custom`（写合并或写回）带写监视标志 | `S_OK` |
| `gpu_upload` 带写监视标志，11_0 | `S_OK` |
| `gpu_upload` 带写监视标志，核心级 | `0x80070057`，运行时拒绝 |
| 能力为假时带手动写入跟踪标志 | `0x80070057`，运行时拒绝 |
| `GetWriteWatch` 成功 | 0，页数、粒度与偏移见上一节 |

本模块没有开关，也不读环境变量。
