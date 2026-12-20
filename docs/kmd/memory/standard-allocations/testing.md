# 标准分配的测试

## 主机单测

- `test\run-core.ps1` 的 `std alloc` 一节编 `driver/stdalloc.h`（与 `alloc.c` 同一份），末行 `SELFTEST-CORE: PASS`。输入与期望：
  - 开发板实测的跨适配器堆 `type 4 65536x1 fmt 0 gdi type 7`：受理，行距 65536，大小 65536，私有标志 `F_UNCACHED`；`RkgStdIsCrossAdapter` 与 `RkgStdIsCrossAdapterHeap` 都为真。子类型 8 同样受理。
  - 跨适配器堆高 2、高 0：`STATUS_INVALID_PARAMETER`，字段 `pCreateGdiSurfaceData->Height`；宽 65537、宽 0：字段 `pCreateGdiSurfaceData->Width`。
  - 带格式的跨适配器表面：1366×768 与 1366×766 的 A8R8G8B8 都是行距 5504、大小 4227072；100×3 的 R5G6B5 行距 256、大小 1024；格式不认（NV12）回字段 `Format`。
  - 开发板实测的影子表面 `type 2 1920x1080 fmt 21`：行距 7680，大小 8294400（4 KiB 取整后 `0x7e9000`，与板上建成的大小相同）。GDI 子类型 1 的 1920×1080 与 1366×768（行距 5632）与改动前相同。
  - GDI 子类型 0～8 各输入一遍堆的描述：只有 7、8 受理，5 回 `STATUS_NOT_SUPPORTED`，其余按普通表面的宽上限拒绝。类型 0～6 各输入一遍：1～4 受理，0、5、6 回 `STATUS_NOT_SUPPORTED`。
  - 建分配时的核对 `RkgStdPrivCheck`：开发板实测的跨适配器堆与影子表面（行距 7680、大小 `0x7e9000`）按驱动写出的数据通过；设想的伪造各拒绝并给出字段：4096 字节的分配声明成 3840×2160 的共享主表面（`Priv2.Size`）、堆不带 `F_UNCACHED`（`Priv2.Base.Flags`）、行距与重算值不同（`Pitch`）、高 2 的堆与不认的格式（与查询相同的字段）；同一描述配上重算的大小 33177600 通过。
  - 期望值的算式：普通表面行距 = `⌈宽 × 每像素字节 / 256⌉ × 256`；跨适配器表面行距 = `⌈宽 × 每像素字节 / 128⌉ × 128`，大小 = 行距 × `⌈高 / 4⌉ × 4`；跨适配器堆行距 = 大小 = 宽。
- `test\run-kshim.ps1 -Only test_kmd_mem` 的 `std-alloc-priv-size` 用例经 `RkgDxgkGetStandardAllocationDriverData` 走两趟调用，末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。输入是上面两个开发板实测描述（影子表面 `type 2 1920x1080 fmt 21`、跨适配器堆 `type 4 65536x1 fmt 0 gdi type 7`），缓冲按给定字节数分配，越界写由 ASan 报出：
  - 第一趟（缓冲为空）：`STATUS_SUCCESS`，`AllocationPrivateDriverDataSize` 为 88 B。
  - 第二趟缓冲 87 B：`STATUS_INVALID_PARAMETER`；缓冲仍全是 `0xA5`，`Pitch` 仍为 0，出参大小仍为 87；日志写出 `rejected (data query)` 与 `AllocationPrivateDriverDataSize = 87`。
  - 同一描述缓冲 88 B：`STATUS_SUCCESS`，`Pitch` 为 7680。
  - 跨适配器堆缓冲非空、大小 0：`STATUS_INVALID_PARAMETER`，出参大小仍为 0，标记之后没有新的拒绝行（同一原因只写第一次）；大小 88 B：`STATUS_SUCCESS`，`Pitch` 为 65536。
  - 缓冲 96 B：`STATUS_SUCCESS`，出参大小为 88，第 88～95 字节仍是 `0xA5`。
- `CreateAllocation` 的标志改报直接操作 WDK 的 DDI 结构，由驱动工程编译覆盖，由开发板判据验证。

## 开发板判据

1. 两次调用的日志成对出现：第一次 `buffer 0000000000000000`、`alloc priv 88`；第二次带非空缓冲，`alloc priv 88`。
2. 随后出现标准分配的创建行：

   ```
   I std alloc %p (#%ld) created: type %u %ux%u fmt %u pitch %u size %llx seg %u cpu-visible (resource)
   ```

   行尾应带 `(resource)`，说明 `CreateAllocation` 的 `Flags.Resource = 1`。
3. 若 dxgkrnl 需要描述，`ddi: DescribeAllocation … (standard): %ux%u fmt %u` 应回 0。
4. 全程没有 `W ddi: GetStandardAllocationDriverData -> 0xc00000bb`，没有 TDR。
5. 类型 4 的 `EXISTINGSYSMEM` 预期回 `0xc00000bb`，这是设计行为。
6. 跨适配器堆（`d3d12probe -hang -dry` 的 `open_existing_heap` 一步，或运行时的自动面包屑缓冲）：`GetStandardAllocationDriverData … type 4 65536x1 fmt 0 gdi type 7 -> 0x00000000` 成对出现，第二行 `pitch 65536`；随后 `std alloc … created: type 4 65536x1 fmt 0 pitch 65536 size 10000 seg 1` 与 `std alloc …: cross-adapter gdi type 7 heap … flags2 5 (cpuvis 1 cached 1 permanent-sysmem 0) priv flags 4 (gpu uncached) set 1`。没有这一行而 `open_existing_heap` 仍回 `0x80070057` 时，失败在建分配之前，读 `std alloc query … rejected` 行；有这一行仍失败时，失败在建分配之后，判读见 [DRED 的测试](../../../d3d12/integration/dred/testing.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-12 | 0.0.1012.0150 | 类型 2 影子表面：`GetStandardAllocationDriverData` 成功，`pitch 7680`、`alloc priv 88`；建 / 开 / 关 / 毁 11 次平衡 |
| 2026-10-14 | 0.0.1014.1455 | dwm 的 1920×1080 影子表面：`GetStandardAllocationDriverData` 成对成功（16 次调用、8 对），`std alloc … type 2 … pitch 7680 size 7e9000 seg 1 cpu-visible (resource)` 共 14 个 |
| 2026-12-03 | 30.0.1203.1212 | 跨适配器堆（第 6 步，`d3d12probe -hang -dry`）满足：`GetStandardAllocationDriverData … type 4 65536x1 fmt 0 gdi type 7 -> 0x00000000` 16 行，第二趟 `pitch 65536 alloc priv 88`；`std alloc … created: type 4 65536x1 fmt 0 pitch 65536 size 10000 seg 1 cpu-visible (resource)` 8 个，各跟一行 `cross-adapter gdi type 7 heap … flags2 5 (cpuvis 1 cached 1 permanent-sysmem 0) priv flags 4 (gpu uncached) set 1`；两个适配器的 `open_existing_heap` 都是 `hr=0x00000000`，探针末行 `RESULT pass=18 fail=0 exit=0`；没有 `rejected (data query)` 行与页错误。同一包上重启 GPU 设备四次，日志没有类型 2 的行：本配置重启 GPU 设备不建影子表面 |

- 开发板上观察到类型 2 与受理后的类型 4 子类型 7（跨适配器堆）。类型 1、3 没有开发板证据，未验证。
- 类型 1 的光圈段放置依赖显示开启与 `vop_mmu` 就绪，判据见[分配与共享](../allocations/testing.md)和[光圈段](../scanout-segment/README.md)。
