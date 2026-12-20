# 从已有内存建堆的测试

本文件写打开判定的单测与三种内存来源在开发板上的检查。路径见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`D12-SHR-RES (create)` 一行的 `OK`；`d3d12_shared_test` 的用例逐个不变 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测在 `tests/d3d12_shared_rules_test.c` 里，与共享堆的打开用例同一个程序（`D12-SHR-RES (create)`）。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 跨适配器堆的打开计划 | `case_open_xa_heap`：合格的 88 字节私有数据打开为 `xa_heap`，内存池 L0、`WRITE_BACK`、只放缓冲；资源描述为带 `CROSS_ADAPTER` 的线性缓冲；不合格的进程内标准分配与纹理形状按各自字段拒绝 |
| 131072 字节的来源 | `case_open_xa_heap_131072`：用开发板实测的私有数据与分配句柄输入一次，核对打开计划与资源描述；资源级私有数据为 0 字节时同样打开；带 `NO_CPU_VISIBLE` 时按 `RKG_ALLOC_PRIV2.Flags` 拒绝 |

`case_open_xa_heap_131072` 的期望：

| 项 | 取值 |
|---|---|
| 打开计划 | `xa_heap` 为真，`from_desc` 为假，`has_resource` 为真 |
| 堆 | `byte_size=131072`、`alignment=65536`、`memory_pool=L0`、`cpu_page_property=WRITE_BACK`、`flags=BUFFERS`（0x4） |
| 资源 | `type=BUFFER`、`width=131072`、`height=1`、`depth_or_array_size=1`、`mip_levels=1`、`format=0`、`layout=ROW_MAJOR`、`flags=CROSS_ADAPTER` |
| 图像的足迹 | `image_size=131072`，路线为显式线性 |
| 拒绝 | 带 `NO_CPU_VISIBLE` 时字段为 `RKG_ALLOC_PRIV2.Flags`，原因含 CPU visible，返回 `E_OUTOFMEMORY` |

## 真实输入

- 内核标准分配取开发板实测：GDI 表面、子类型 7、宽 131072、高 1、格式 0；分配私有数据 88 字节，前 48 字节的 `RKG_ALLOC_PRIV2.Size` 为 131072、`Alignment` 为 0、私有标志为 0x4（GPU 不经缓存）。
- 分配句柄取开发板实测 `0x800010c0`；资源级私有数据为 0 字节。
- 打开入口只接受 `E_OUTOFMEMORY` 一种错误码，单测核对每个拒绝都返回它。
- 子类型 8（有格式的跨适配器纹理）由内核受理，用户态按格式非 0 拒绝；`d3d12_shared_test` 里的纹理打开用例覆盖这一路。

## 开发板上的检查

运行 `d3d12probe -mem`，三个子测试按下面的读数列判定：

1. `open_hr=0x00000000`，`desc_type=4`、`desc_cpu=3`（写合并来源为 2）、`desc_pool=1`、`desc_flags=0x421`、`desc_size=131072`。
2. `place0_hr=0`、`place1_hr=0`；`place_noxa_hr=0x80070057`（只记录）。
3. `gpu_read_fnv0=0x22389dc5`、`gpu_read_fnv1=0x0b789dc5`、`gpu_write_fnv0=0x83d09dc5`、`gpu_write_fnv1=0x41f29dc5`，两个 `mismatch=0`。
4. 内核日志里这段有 `gdi type 7` 行、`Cached=1`、私有标志 4（GPU 不经缓存）；没有 `-> 0xc000000d`。
5. `map_same`：两种 `VirtualAlloc` 来源为 1，匿名文件映射为 0。

核心级设备上运行时在调用驱动之前拒绝 `GPU_UPLOAD`，不影响这三项；拷贝由探针在计算队列上执行。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | — | 开发板，两个架构，11_0：`mem_existing_wb`、`mem_existing_wc`、`mem_existing_map` 全部 PASS；描述与上表相同，GPU 读与 GPU 写两个方向的 `mismatch=0`，`map_same` 依次 1、1、0 |
| 2026-11-28 | — | 开发板，两个架构，缺省核心级：三种来源的打开、描述与放置都成功（`open_hr=0`、`place0_hr=0`、`place1_hr=0`、`desc_flags=0x421`）；GPU 拷贝一步返回 `0x80070057`、两个 `mismatch=131072`，当轮不通过（拷贝在 3D 队列上执行，核心级设备不收 3D 队列） |
| 2026-11-28 | — | 开发板，内核日志：`gdi type 7` 每次运行 6～14 行，`flags2 5`（`cpuvis 1 cached 1 permanent-sysmem 0`）、私有标志 4；没有 `-> 0xc000000d`，没有 fault 或 TDR |
| 2026-11-28 | — | 开发板，用户态驱动日志：打开前求大小的行 `resource private data valid size=0; allocation private data size=88`；打开后 `covers the whole heap: size=131072`；`pfnMakeResident` 第一次调用 `NumObjects=0`（0 个分配），之后有一次交下 1 个对象 |
| 2026-11-28 | — | 电脑，`D12-SHR-RES (create)`：0 失败；131072 字节来源的打开计划与资源描述逐项符合上表；`d3d12_shared_test` 全过 |
| 2026-11-28 | — | 电脑，WARP 的 `-mem`：三项 PASS，描述与开发板相同（写合并来源 `desc_cpu=2`），`map_same` 依次 1、1、0 |
| 2026-11-29 | 30.0.1129.20 | 开发板，两个架构，缺省核心级：`-mem` 30/0；`mem_existing_wb`、`mem_existing_wc`、`mem_existing_map` PASS，`open_hr=0`、`place0_hr=0`、`place1_hr=0`、`desc_flags=0x421` |
