# 分配与共享的测试

## 主机单测

`RkgSurfValidate`、`RkgSurfDxgiToD3dddi` 与 `RkgSurfAfbcSize` 是纯逻辑，编进 `test/hosttest_core.c` 的 KMD-MEM-ALLOC 组；段选择纯函数 `RkgDispCalcAllocSegPlan` 编进 KMD-MEM-ALLOC 组。

```
pwsh -NoProfile -File test\run-core.ps1
```

- 覆盖 14 个认得的 DXGI 格式到 `D3DDDIFORMAT` 的映射，以及表外格式回 0。
- 覆盖共享表面的合格样例、魔数、版本、`Flags`、`Reserved`、宽高边界、mip、数组、多重采样、线性、格式、行距、分配大小与 4 GiB 边界；线性原有用例一条不删。
- AFBC 用例：算例表七组尺寸逐值核对 `RkgSurfAfbcSize` 的行距、头长、数据区偏移与总长；七种 AFBC 格式、线性与 AFBC 修饰符、带 `SPLIT`/`CBR`/`TILED`/32×8 的变体与 `DRM_FORMAT_MOD_INVALID`、格式 0（`UNKNOWN`）、行距正好 / 少 64 / 多 64、分配长度正好 / 少 1 / 按 4 KiB 取整。KMD-MEM-ALLOC 另覆盖格式 × 布局（0、1、2、`0xFFFFFFFF`）的选段分档，含 10 位（31）只在 AFBC 时可扫描、8 位三种格式两种布局都可扫描。输入取 SDK 的"未定 / 未指定"一类真实枚举值（格式 0 `UNKNOWN`、`DRM_FORMAT_MOD_INVALID`、布局 0 / 1 / 2 / `0xFFFFFFFF`）。

同一份主机测试还有三组纯逻辑：

- H18 回放归属进程的记账规则（建、开、关、销毁分别记到哪个进程）。
- KMD-MEM-ALLOC 回放段选择：普通分配、测试分配、主表面、可显示候选、可显示修正档与显示开关的组合；另按布局覆盖 8 位三种格式与 10 位（31）的可扫描判定。
- KMD-MEM-ALLOC 另覆盖分配上报表：测试分配、主表面、私有标志 `F_SCANOUT`、可显示候选与修正档、显示开关、`Flags.Resource`、布局的 256 种组合 × 4 种换算格式（0、21、31、不认识的 99）× 6 档编译级别（27、29、30、31、32、不认识的 0），七项与改动前 `alloc.c` 的算法逐项相同；再按表逐行核标准主表面（私有标志 0）、3.0 与 2.9 档的 `F_SCANOUT` 主表面、可显示分配 `0x20` 与 `0x21`、测试分配与普通设备分配，含"段集合含光圈段"一位。
- KMD-MEM-ALLOC 回放初始优先级：入参是主表面、可显示候选与格式能不能扫描，两档的数值是 `0x78000000` 与 `0xA0000000`。
- H41 回放 3.0 起主表面报不报 `CpuVisible` 的判定。

## 开发板判据

1. 建分配成功：日志出现 `alloc … created`，`bad_handle` 不增长。
2. 打开成功：同一分配出现 `open … (create)`，`opened` 与 `created` 同量级。
3. 拆除平衡：停止日志的 `alloc counts` 行里 `created == destroyed == freed`、`opened == closed`。
4. 共享表面被描述：出现 `surf alloc … created`，随后 `DescribeAllocation … (shared surface)` 回 0；失败行数为 0。
5. 驻留：用 `F_SCANOUT_TEST` 的分配时，`resident_on` 与 `resident_off` 随换入换出增长；`residency_foreign` 应为 0。
6. 光圈段的放置与驻留映射由[光圈段与 vop_mmu 映射](../scanout-segment/README.md)的测试覆盖。页表侧对分配属性的使用由[GPU 页表与分页操作](../page-tables/README.md)的测试覆盖。
7. 初始优先级：开 50 秒 ETW 会话，中间结束一次 dwm，统计 `KMD should set a non-zero initial priority for allocations.`，应为 0 条。系统只在分配创建时优先级为 0 才记这条事件，采集做法见 [dxgkrnl 的诊断与性能数据](../../../external/dxgkrnl/other.md#诊断与性能数据)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-09 | 0.0.1009.2240 | `CreateAllocation` 72/72 成功，创建行 `sets r/w 1 e 0`；分配对象的建 / 毁 / 放计数平衡，打开 / 关闭计数平衡；结束 dwm 时 dxgkrnl 逐个 close → destroy → freed |
| 2026-10-13 | 0.0.1012.2358 | `kmtprobe alloc` PASS；`kmtsmoke -Share` 平衡 `created=3 destroyed=3 freed=3`、`opened=4 closed=4` |
| 2026-10-14 | 0.0.1014.1455 | 共享表面：`surf alloc` 6 次，`DescribeAllocation` 成功 16 次、失败 0；dwm `PresentCb ok` 到 #240 |
| 2026-10-21 | 0.0.1021.2323 | 新路径：描述分配 17 行（标准分配 3、共享表面 14）都回 `refresh 60/1`；50 秒 ETW 里没有"刷新率分母为 0"的诊断事件；dwm 设显示模式不再失败 |
| 2026-11-25 | 30.0.1125.1200 | 打开已有系统内存堆满足：两个架构 `d3d12probe -hang -dry` 两个适配器都是 `step=open_existing_heap … hr=0x00000000 bytes=65536`，`RESULT pass=18 fail=0`；内核日志该步没有 `0xc000000d`，建分配行为 `cross-adapter gdi type 7 heap (existing system memory, format UNKNOWN): flags2 5 (cpuvis 1 cached 1 permanent-sysmem 0) priv flags 4 (gpu uncached)` |

- 上表只记与分配簿记、共享表面描述有关的结论。同一个驱动包的其他验证见各模块的 `testing.md`。
