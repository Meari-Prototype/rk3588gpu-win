# 写监视堆的设计

本文件写 `ALLOW_WRITE_WATCH` 堆在运行时与驱动之间的分工、哪些组合能建、`GetWriteWatch` 的实测结果，以及手动写入跟踪与 `ComputeOnlyWriteWatch` 的归属。堆标志、DDI 参数与探针字段见 [reference.md](reference.md)。

## 概述

`D3D12_HEAP_FLAG_ALLOW_WRITE_WATCH`（0x200）表示堆支持 `MEM_WRITE_WATCH`：系统记录这块已提交内存里被写过的页。该标志不能与 `D3D12_HEAP_TYPE_DEFAULT` 或 `D3D12_CPU_PAGE_PROPERTY_UNKNOWN` 组合 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ne-d3d12-d3d12_heap_flags.md:86-88]。写监视要求 CPU 写入落在带 `MEM_WRITE_WATCH` 的虚拟地址上，驱动经 `pfnMapHeap` 交回的映射本身做不到这一点。

DDI 的堆标志只有 `NON_RT_DS_TEXTURES`、`BUFFERS`、`COHERENT_SYSTEMWIDE`、`PRIMARY`、`RT_DS_TEXTURES` 等几位，没有写监视位 [SDK: um/d3d12umddi.h:316-323]。因此写监视在运行时一侧做成，驱动不需要另建路径。

## 运行时的实际路径

开发板实测（11_0 与缺省核心级相同；当时驱动缺省报核心级）：

- 用户态驱动在 `pfnCreateHeapAndResource` 收到的堆描述与普通 CPU 可见堆相同：`MemoryPool=0`（L0）、`CPUPageProperty=1` 或 `2`（写合并或写回）、`Flags=0x2e`。`0x2e` 是 `NON_RT_DS_TEXTURES | BUFFERS | COHERENT_SYSTEMWIDE | RT_DS_TEXTURES`，其中没有写监视位。
- 驱动按普通堆建出、放置缓冲、映射，`pfnMapHeap` 交回的地址上 `GetWriteWatch` 返回 0，并报告写入的三页。
- 系统只记录按 `MEM_WRITE_WATCH` 提交的内存；驱动没有调用过这类提交，因此写监视的后备由运行时一侧安排，驱动映射落在同一批页面上 [推断]。具体是运行时自己提交，还是经核心层按写监视分配系统内存，没有文档。vkd3d-proton 的软件实现用 `MEM_WRITE_WATCH` 的 `VirtualAlloc` 提供后备 [参考: ext-src\vkd3d-proton\libs\vkd3d\memory.c:1275-1330]。
- 驱动一侧不改：写监视堆与非写监视的 CPU 可见堆经过同一条建堆、放置与映射路径，分配私有数据与内存对象属性逐项相同。

## 哪些堆能建

开发板实测（两个架构相同）：

| 堆 | 标志 | 11_0 | 缺省核心级 |
|---|---|---|---|
| `default` | `ALLOW_ONLY_BUFFERS \| ALLOW_WRITE_WATCH`（0x2c0） | 返回 `0x80070057`，用户态驱动日志没有入口行 | 同左 |
| `upload` | 0x2c0 | 建成，`GetWriteWatch` 三页 | 建成，三页 |
| `readback` | 0x2c0 | 建成，三页 | 建成，三页 |
| `custom`、写合并、L0 | 0x2c0 | 建成，三页 | 建成，三页 |
| `custom`、写回、L0 | 0x2c0 | 建成，三页 | 建成，三页 |
| `gpu_upload` | 0x2c0 | 建成，三页 | 返回 `0x80070057`，`judged=0` |

- `default` 的拒绝由规范决定 [参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\ne-d3d12-d3d12_heap_flags.md:86-88]；运行时在调用驱动之前拒绝，驱动日志里没有这个堆的入口行。
- 核心级的 `gpu_upload` 拒绝与 GPU 上传堆本身的拒绝是同一条：运行时在调用驱动之前拒绝 `D3D12_HEAP_TYPE_GPU_UPLOAD`（[GPU 上传堆](../gpu-upload/design.md)的"核心级设备上的拒绝"）。四个 CPU 可见的堆在两个等级都能建，写监视文档不按等级分写。
- 无法创建的种类在探针上只打印返回值、不参与判定：返回值不反映驱动。

## GetWriteWatch 的实测

探针对建成的每种堆做同一组检查：

1. 在偏移 0 放一个 64 KiB 缓冲，`Map` 得到 CPU 指针。
2. `ResetWriteWatch` 复位，在第 0、5、15 页各写一个字节。
3. `GetWriteWatch` 返回 0，`count=3`、`gran=4096`、`offsets=0x0,0x5000,0xf000`。
4. 再次 `ResetWriteWatch` 后查询，`count=0`。
5. 写入种子 0x5A 的 64 KiB 图样，复制到回读缓冲比对，`data_fnv=0x83d09dc5`（11_0）。

页的粒度是系统页 4096 字节，报告的三个偏移正好是写过的三页。复位之后计数归 0，说明写监视的后备把复位也落实到了系统的写监视状态。

## 手动写入跟踪

`D3D12_HEAP_FLAG_TOOLS_USE_MANUAL_WRITE_TRACKING`（0x2000）只在 `ManualWriteTrackingResourceSupported`（`D3D12_FEATURE_D3D12_OPTIONS17`）为真时可用。运行时缺省报假，由 PIX 一类工具改写；为假时使用这个标志被当作错误 [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:194-205]。

- 开发板实测：`manual_track=0`，64 KiB 上传堆带 `ALLOW_ONLY_BUFFERS | TOOLS_USE_MANUAL_WRITE_TRACKING`（0x20c0）返回 `0x80070057`，用户态驱动日志没有入口行。
- 这一项驱动不参与：DDI 没有对应位，运行时按自己的能力回答决定收不收。能力为真时的建堆参数未测量；DDI 没有对应位，驱动按普通堆处理 [推断]。

## ComputeOnlyWriteWatchSupported

`D3D12_FEATURE_D3D12_OPTIONS20` 的 `ComputeOnlyWriteWatchSupported` 没有对应的 DDI 能力，DDI 头文件里搜不到写监视一项 [推断]；由运行时自己回答。

- 开发板实测（当时驱动缺省报核心级）：缺省核心级与 11_0 都报 1，两档相同。它决定核心级设备上放不放写监视堆；这一位为真时核心级设备上的四种 CPU 可见堆都能建成。
- 驱动不读这一位，也不按它改变建堆行为。

## 纹理与保留资源

- 写监视堆上的纹理布局与 `WriteToSubresource` 归[纹理与格式](../../textures/README.md)（`D12-TEX`）；本模块只覆盖缓冲。
- 保留（平铺）资源归[平铺与保留资源](../../tiled/README.md)（`D12-TILE`）。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 驱动不认写监视标志，按普通 CPU 可见堆建 | DDI 没有这一位；运行时一侧的后备已经带写监视，驱动只映射同一批页面 | 驱动自己用 `MEM_WRITE_WATCH` 提交内存（映射入口无法获得运行时的后备） | [SDK: um/d3d12umddi.h:316-323]；开发板实测 |
| 不按驱动等级分写 | 四种 CPU 可见堆在两个等级都建成，`co_write_watch` 两档都是 1 | 按核心级与 11_0 写两套规则（没有实测差异） | 开发板实测 |
| 无法创建的种类只记录、不判 | 运行时拒绝的规则没有文档，返回值不反映驱动 | 把运行时的拒绝视为驱动失败 | 开发板实测 |
| 手动写入跟踪交给运行时 | `OPTIONS17` 由运行时回答，标志的接受与否在调用驱动之前决定 | 驱动按未知标志位收下 0x2000（DDI 里没有这一位，收下会掩盖运行时的错误） | [参考: ext-src\DirectX-Specs\d3d\D3D12GPUUploadHeaps.md:205] |
