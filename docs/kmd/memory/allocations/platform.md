# 分配与共享依赖的系统行为

本文件只留本模块自己的取值与做法。段、分配与页表的系统规则见 [dxgkrnl 的分页、段与 GPU 地址](../../../external/dxgkrnl/paging-segments.md)。标准分配特有的规则见[标准分配的系统行为](../standard-allocations/README.md#系统行为)。

## 分配句柄的取回

WDDM 2.0 及以上取回分配句柄，要用 `DxgkCbAcquireHandleData` 与 `DxgkCbReleaseHandleData`，成对、同一个 `Type`；`DxgkCbGetHandleData` 回 `NULL`。规则见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。

- 本驱动的接口级别由构建参数决定，缺省 WDDM 3.0，因此不能用 `DxgkCbGetHandleData`。

## CreateAllocation 与 OpenAllocation 的顺序

系统的顺序固定，驱动返回成功不代表 VidMm 接受。规则见 [paging-segments.md 的"建分配的四个步骤"](../../../external/dxgkrnl/paging-segments.md#分配)。

- Create 型 Open 期间，句柄表项已带可查位，可以查到。

## 段集合与首选段

段集合的位号按已报的段算，超出段数的位会被拒。规则见 [paging-segments.md 的"段"一节](../../../external/dxgkrnl/paging-segments.md#段)。

- 本驱动只报光圈段 1，段集合位是 `0x1`；全部可上屏的分配都用 `0x1`。
- `PreferredSegment.SegmentId0` 用段号本身，从 1 起。
- 驱逐集合填 0。

## VidMm 对分配标志的校验

光圈段的 `CpuVisible`、`PermanentSysMem` 与共享位的组合、`CreateShared` 的伴随标志都由系统校验，见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。本驱动报的固定值见[设计选择](design.md#设计选择)。

- 段 1 报 `Aperture`、`CpuVisible`，不报在光圈段上无效的 `PopulatedFromSystemMemory`；`vop_mmu` 就绪时另报 `DirectFlip`。
- 3.0 起，报 `CpuVisible` 而段集合里没有光圈段、又不带系统内部 `Primary` 位的分配被拒，文字是 `CPUVisible allocations must include an aperture segment in the supported segment set`。驱动对 `F_SCANOUT` 的主表面（dwm 的输出交换链带 `ManagedPrimary` 位，不在豁免范围）改报 `CpuVisible = 0`。CDD 的标准主表面带 `Primary` 位，不受这条规则影响。

## DescribeAllocation 的调用

Present 路径调 Describe 三次，第三次失败一律回 `0xC000000D`，失败就到不了 `DxgkDdiPresent`。规则见 [paging-segments.md 的"分配"一节](../../../external/dxgkrnl/paging-segments.md#分配)。

- 本驱动只描述标准分配（`StdType` 非 0）与带共享表面描述的分配。
- 系统的 `DXGDEVICE::SetDisplayMode` 自己另调一次描述：调之前把参数里的 `Flags` 置 1（`CheckDisplayMode`）、`Rotation` 置 `0xFFFFFFFF`，宽高格式清零。拿回的值做三项检查：刷新率分母与当前模式比、`Rotation` 与显示模式的旋转比、宽高与显示模式比。任一项不过就记一条诊断事件并回 `0xC01E0005`，模式设置失败。
- `Rotation` 回 `-1`（`0xFFFFFFFF`）时第二项整体跳过。本驱动回 -1：主表面在内存里从不旋转，描述分配时也无法取得这次请求的角度。理由见[屏幕旋转的设计](../../../display/topology/rotation/design.md#DescribeAllocation%20的旋转)。
- 宽高那一项核的是显示模式信息里的宽高，等于该源 VidPn 源模式的 `PrimSurfSize`；系统用它建共享主表面，驱动自报值只用来核。旋转与主表面的关系见 [dxgkrnl 的旋转模式设置](../../../external/dxgkrnl/rotation.md)。

## 驻留通知

`NOTIFY_RESIDENCY` 只要求驱动更新簿记，没有硬件动作，见 [paging-segments.md 的"页表项与更新"一节](../../../external/dxgkrnl/paging-segments.md#页表项与更新)。

- 分页代码把 `PhysicalAddress.SegmentId` 与 `SegmentOffset` 都传给本模块：`ResSeg` 取段号，`ResAddr` 取段内地址 [SDK: shared/d3dkmddi.h:4754-4763]。
