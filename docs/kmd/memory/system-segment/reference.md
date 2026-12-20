# 系统内存段的参考

## 接口

`DxgkDdiQueryAdapterInfo` 的 `DXGKQAITYPE_QUERYSEGMENT4`（类型 11）。

- 输入：`DXGK_QUERYSEGMENTIN4`，`PhysicalAdapterIndex` 必须为 0。
- 输出：`DXGK_QUERYSEGMENTOUT4`。首趟只写 `NbSegment`；第二趟写描述符与分页缓冲三项。
- 第二趟的槽数与步长是系统协议，见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。
- 第 1 个段各个描述符字段的取值与理由见 [design.md](design.md) 的"描述符取值"表。

| 输出字段 | 首趟 | 第二趟 |
|---|---|---|
| `NbSegment` | 要报的段数（恒 1） | 实际写出的条数 |
| `pSegmentDescriptor` | 不访问 | 描述符数组的起点 |
| `SegmentDescriptorStride` | 不访问 | 入参 0 时回填 `sizeof(DXGK_SEGMENTDESCRIPTOR4)` |
| `PagingBufferSegmentId` | 不写 | 0 |
| `PagingBufferSize` | 不写 | 4096 字节 |
| `PagingBufferPrivateDataSize` | 不写 | 65536 字节 |

分页缓冲三项的含义与生命周期见[GPU 页表与分页操作](../page-tables/README.md)。

## 日志行

前缀 `qai:`。每次查询先记一行总行，再按类型记细节行。

| 行 | 级别 | 含义 |
|---|---|---|
| `qai: type 11 (QUERYSEGMENT4) in N out M -> 0x00000000` | I | 每次查询的总行，N/M 是 dxgkrnl 给的字节数 |
| `qai:   QUERYSEGMENT4 first pass (NbSegment in 0, descriptors 0, stride in 0): NbSegment out K` | I | 首趟，K 恒为 1（只报光圈段） |
| `qai:   QUERYSEGMENT4 second pass (NbSegment in N, descriptors …): stride A -> B (descriptor 96 bytes), NbSegment out K, paging buffer segment 0 size 4096 private 65536` | I | 第二趟，记录步长、结构大小与最终条数 |
| `qai: segment 0 (aperture) flags 0x… keep 0x… (standby … hibernate … partial …)` | I | 第 1 条描述符的标志字与保留位；未就绪时为 `0x00080185`，就绪时为 `0x00080585`（带 `DirectFlip`） |
| `qai: segments: vop_mmu ready, one aperture segment base 0x… size 0x… commit limit 0x… direct flip 1 (the scanout segment is not reported)` | I | 就绪时的段描述总行：光圈基址、1 GiB 的段长与提交上限 |
| `W qai: QUERYSEGMENT4: vop_mmu reports ready but the page table is not built: …` | W | 就绪而页表不在（正常不会出现），按未就绪的段上报 |
| `W qai: segment 0 (aperture): vop_mmu is ready but the aperture base 0x… does not hold 1 GiB: …` | W | 光圈基址装不下 1 GiB（正常不会出现），按未就绪的取值上报 |
| `W qai: QUERYSEGMENT4 second pass: N descriptor slots for M segments; reporting K` | W | 入参槽位少于要报的段数 |
| `qai:   QUERYSEGMENT4: output buffer … too small for DXGK_QUERYSEGMENTOUT4 (N bytes)` | I | 输出缓冲不足，函数返回 `STATUS_BUFFER_TOO_SMALL` |
| `W ddi: QueryAdapterInfo -> 0xc000000d (type 11 QUERYSEGMENT4, …)` | W | 输入参数不合法 |

## 开发板取值

退役连续块之前的板上读数（`ScanSegMB` / `GpuDisplay` 开关控制第二个段、`NbSegment out 2`）已随退役失效，只作历史记录。退役后驱动只报光圈段一个：

| 场景 | 首趟 | 第二趟 |
|---|---|---|
| `vop_mmu` 未就绪 | `NbSegment out 1` | `stride 104 -> 104 (descriptor 96 bytes)`，段基址 0、长 256 MiB，`NbSegment out 1` |
| `vop_mmu` 就绪 | `NbSegment out 1` | 同上，段基址为光圈 IOVA、长 1 GiB，带 `DirectFlip`，`NbSegment out 1` |

## 开关与计数器

- 本模块没有自己的注册表开关，也不再有段数开关；段描述按 `vop_mmu` 就绪位取未就绪或就绪取值。
- 本模块没有自己的计数器。QAI 的调用次数记在诊断 Escape 的查询计数表里，类型 11 的槽位在 `gpudiag` 的输出中显示为 `qai[11]`。
