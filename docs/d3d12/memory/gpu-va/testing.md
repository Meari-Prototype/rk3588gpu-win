# GPU 地址的测试

本文件写地址取用（首窗与数据窗）、按给定地址取址与运行时预留范围的取整、裁剪、合并在电脑上的单测与上板时要核对的项。规则见 [design.md](design.md)，返回空的语义见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-BUF` 与 `D12-MEM-HEAP (object)` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测直接 `include` 纯函数头，不建设备、不建 VM；地址堆与请求范围由用例自备，地址堆取开发板实测的 `[0x102000000, 0x200000000)`。头文件不写日志，用例只核对返回值与输出的起点、终点。本模块与[缓冲资源](../buffers/README.md)共用 `D12-MEM-BUF` 一份用例。

## 单测的用例

`tests/d3d12_resource_rules_test.c` 的裁剪分组按下面的情形逐项核对。

| 情形 | 输入与核对的输出 |
|---|---|
| 整条在堆内 | `[0x110000000, 0x110100000)` 原样返回 |
| 跨堆起点 | 从 `0x101000000` 起 32 MiB，返回 `[0x102000000, 0x103000000)` |
| 跨堆终点 | 从 `0x1FF000000` 起 32 MiB，返回 `[0x1FF000000, 0x200000000)` |
| 覆盖整个堆 | 整窗 `[0x100000000, 0x200000000)`，返回整个地址堆 |
| 在堆外 | 从 `0x300000000` 起；贴住堆起点的 `[0x100000000, 0x102000000)`；贴住堆终点的 `0x200000000`。都返回空 |
| 长度 0 | 返回空，输出的起点与终点都是 0 |
| 末尾回绕 | 请求范围或地址堆的终点跨过 `2^64`，都返回空 |
| 堆尾一侧 | 第一次解除映射的 `0x1FF400000` 加 16 MiB 恰好到堆尾，原样返回；多一个字节裁到堆尾 |

同一文件的合并分组核对 `d3d12_resource_merge_reserved_ranges`（取整、裁剪与合并）：一条对齐的范围、不对齐的起点与大小、重叠、相邻、乱序、跨地址堆起点、跨地址堆终点、整条在堆外、长度为 0、终点回绕、覆盖整窗、重复范围各一例，另有 0 条输入；逐例核对输出条数、每条的起止与丢弃原因。

按给定地址取址的用例在另外三个文件，用例表见[抓帧与回放的驱动支持的测试](../../integration/capture-replay/testing.md)：`tests/d3d12_heap_test.c` 核对按给定地址建堆的判定（对齐、地址堆起点与终点、终点回绕）与经假后端按地址取址；`src/panfrost/vulkan/tests/panvk_va_replay_test.c` 核对主地址堆与预留池两本账（预留、从预留池取址、同一地址再取失败、跨过预留范围边界失败、预留范围之外从主地址堆取、按地址释放）；`tests/d3d12_device_test.c` 核对建设备时合并预留范围、逐条交给后端预留、建成行，以及有一条占不住时建设备失败（回 `E_INVALIDARG`、按相反次序拆掉已建成的步）。

`tests/d3d12_va_map_test.c`（`D12-MEM-GVA (va map)`）核对查找表：空表查不到；登记两个堆后首地址、中间与末 4 字节命中，缝隙与两端之外查不到；开发板实测的地址堆区间 `[0x102000000, 0x200000000)` 作一条大区间核对；开发板实测的堆（`0x1fffd0000`，131072 字节）里偏移 0 与 65536 两块放置位置的地址都命中堆的一条，偏移按堆算、长度是堆的大小；相邻的堆与隔开缝隙的堆各自命中，缝隙里的地址判一次即不命中；注销中间的堆不影响两侧；拆表时残留的条目写一行；保留缓冲（`0x100000000` 起 `0x30000` 字节）与紧接其后的堆：区间内与末字节命中保留缓冲、交出资源指针、偏移为差值，末字节加一命中堆、资源指针为空，区间前一字节不命中，注销后不命中；两个线程一个反复登记注销、一个反复查找，各 10,000 次后条目数归 0。`tests/d3d12_reserved_test.c` 的第 10 组核对保留缓冲经建拆入口登记与注销（区间是资源大小，销毁之后不命中，表回到用例前的条目数）。`tests/d3d12_resource_test.c` 另核对一个堆上 1000 块放置缓冲时表里只有 1 条。

`tests/d3d12_heap_test.c` 的 `ByteSize` 分组核对建堆前的容纳判定：`0xFE000000` 字节的堆恰好放得下，建出再拆掉；`0xFE000001` 字节取整后是 `0xFE010000`，比地址堆多 64 KiB，回 `E_OUTOFMEMORY`，写出堆大小、对齐与地址堆区间，核心层分配与后端导入都不调。假后端的地址堆取开发板实测的 `[0x102000000, 0x200000000)`。

### 两个地址堆的用例

假后端缺省是首窗口径（`address_stats` 报 `data_window_size` 为 0），读数与加数据窗之前相同；`d3d12_fake_backend_set_data_windows(true)` 打开数据窗口径：`data_window_size` 报 4 GiB、`data_window_max` 报 4，应用堆的自选导入从假数据窗 `[0x200000000, 0x300000000)` 自顶向下发地址、`heap` 写 `DATA`。`d3d12_fake_backend_set_address_used` 设两个堆的已用量，`d3d12_fake_backend_inject_import_ex_failure` 注入一次 `memory_import_ex` 失败（HRESULT、原因、账与统计）。

| 文件 | 用例 | 核对 |
|---|---|---|
| `tests/d3d12_heap_test.c` | `case_gva_default` | 缺省口径：运行时堆经 `memory_import_ex` 交 `app_data=1`，地址、记录名与建成行和改前相同，建成行末尾写 `GPU address heap=first` |
| 同上 | `case_gva_app_heap_data` | 数据窗口径：运行时堆交 `app_data=1`，地址在数据窗里，建成行写 `GPU address heap=data` |
| 同上 | `case_gva_internal_heaps` | 内嵌堆与驱动自建的普通堆（运行时堆句柄为空）交 `app_data=0`，地址在首窗里，数据窗口径下也是 |
| 同上 | `case_gva_create_at` | 按给定地址建的堆交 `app_data=0`、`address=create_at`；数据窗口径下首窗外的地址只判对齐与回绕，交给后端；首窗口径下照旧按"outside the device's GPU address heap"拒绝 |
| 同上 | `case_gva_fits` | 数据窗口径下 `0xFE010000` 字节（比首窗多 64 KiB）的应用堆建得出、地址在数据窗里；`0x100010000` 字节回 `E_OUTOFMEMORY`，那一行写 `checked against one data window of 0x0000000100000000 bytes; failure #1`；同样大的内部堆与首窗口径下的应用堆按首窗拒绝，写 `checked against the first-window GPU address heap of 0x00000000fe000000 bytes` |
| 同上 | `case_gva_failure_lines` | 按文明 6 那一刻的形状注入（首窗剩 `0x1E19A000`、最大空洞 24.4 MiB）：导入失败行原文逐字保留、级别 E，追加 `reason=va_heap heap=data+first` 与两个堆的水位；按给定地址导入失败写 `reason=va_at heap=pool`；导入失败、`pfnAllocateCb` 失败与放不下三类各连续失败 20 次只写 9 行（第 1～8 次与第 16 次） |
| 同上 | `case_gva_levels` | 首窗已用依次设到 50/75/90/95%，每档写一行 K、共 4 行，再建不多写；50% 那一行逐字核对 `first window used 0x818a3d50 of 0xfe000000 (50%) crossed 50%: peak 0x818a3d50, …`；首窗口径不写数据堆的行。数据窗口径下数据堆按 `data_window_max × data_window_size` 算容量，同样 4 行，不写首窗的行 |
| `tests/d3d12_heap_rules_test.c` | `case_app_range_levels_burst` | `d3d12_heap_fits_app_range`：数据窗口径下恰好一个窗放得下、多 64 KiB 放不下，按可用长度（4 GiB 减窗顶 64 KiB）判时 4 MiB 对齐的 `0xFFFF0000` 放得下、整 4 GiB 放不下（隔离段在窗顶，这个判定与 PanVK 取址一致，见 `test_data_window_big_alignment`）；首窗口径等于 `d3d12_heap_fits_address_range`；大小为 0、对齐不是 2 的幂回假。`d3d12_heap_va_level_bits` 的各档边界与 64 位边界（`0xF333333333333333` 判满 4 档、`0xF333333333333332` 判 3 档）。`d3d12_log_burst_wanted` 的 0、1～8、9、15、16、17、31、32、1024、1025、`0x80000000` |
| `tests/d3d12_device_test.c` | `case_reserve_merge` 的数据窗一段 | 数据窗口径下三条范围按整个地址空间合并成两条，原样交后端：`(0x110000000, 0x10000)` 与 `(0x300000000, 0x30000)`，写 `data-window mode` 那一行；首窗口径照旧裁到首窗、不写这一行 |
| `tests/d3d12_panvk_device_test.c` | `case_gva` | 真 PanVK 加假 kmod：`memory_import_ex` 的 `APP_DATA` 地址在首窗外、`INTERNAL` 在首窗里，放掉后两个堆的已用量回原值；`address_stats` 各字段，最大空洞只在要求时非 0；远窗 `0x2000000000` 里的预留范围 `address_reserve` 回真、`as.data` 多出这个窗，按给定地址导入成功、来源 `POOL`，放掉后再导入一次仍成功；盖住远窗顶部 64 KiB 隔离段的范围裁到隔离段之下、导入来源 `POOL`，这段占着时再按同一地址导入失败、失败说明写 `POOL`，整段落在隔离段里的范围回真、不进预留表，窗底那一段整段预留、导入来源 `POOL`；4 GiB 以下开不了窗的范围回真、不占地址 |
| `src/panfrost/vulkan/tests/panvk_va_budget_test.c` | `test_app_alloc_order` | `panvk_va_alloc_app` 先数据堆、`EXHAUSTED` 时 `0xF8800000` 字节退回首窗、两本都放不下返回 0；`panvk_va_free_app` 的分账 |
| 同上 | `test_data_windows_never_straddle` | 相邻两个数据窗 `0x200000000` 与 `0x300000000`：每窗可用 `PANVK_AS_DATA_WINDOW_USABLE`，整窗那一块取在窗起点 `0x200000000`；第 1 窗顶部那一段把两窗的空洞隔开，没有分配跨过两窗边界 |
| 同上 | `test_data_window_big_alignment` | 新开的空窗里 `0xFFF00000@2M`、`0xFFE00000@4M`、`0xFFFF0000@4M` 三种都取在窗起点，且在 `panvk_data_va_contains` 判定的同一窗里；紧挨着的第 2 窗里再取一次，地址等于第 2 窗起点，两块不跨界。扩窗回调只放行需要的窗数，取不到时直接回 0，不会扩到下一个窗而误判通过；按地址开的窗（`panvk_data_va_add_window`）同样从起点取到 `0xFFFF0000@4M`。隔离段放回窗底时三种都取不到 |
| 同上 | `test_stats_fill` | 首窗与数据堆的已用量、峰值每次都填，最大空洞只在要求时算 |
| 同上 | `test_multi_device_window_pool` | 两台设备共用只剩 1 个空窗的池：A 拿到窗；B 扩窗回 `EXHAUSTED`、退回自己的首窗；退避期内不调回调；A 拆掉后 B 扩窗成功；B 在首窗取的那段还回首窗 |
| `src/panfrost/vulkan/tests/panvk_va_replay_test.c` | `check_data_window_reserve` | 数据窗里的一段按地址预留，从数据堆挪进预留池；按给定地址从预留池取，自选的数据堆分配不落进这一段；释放先判预留范围、再判数据窗，其余回首窗 |
| `src/panfrost/lib/kmod/pan_wddm_kmod_va_resv_test.c` | `test_data_window_at`（21g、21h） | 按给定起点开数据窗：空窗开出、起点等于请求值；本池别的 VM 持有的窗回 `BUSY` 且不发起预留；池外占着回 `BUSY`；不对齐、低于 4 GiB、越过 512 GiB 回 `FAILED`；单 VM 数组满与窗口表满回 `EXHAUSTED` 且不预留；VM 销毁后可再开。多 VM 争窗时 B 回 `EXHAUSTED`、首窗映射照旧，A 销毁后 B 扩窗成功并复用空槽 |
| `tests/d3d12_panvk_api_test.c`、`.cpp` | `resolved` 检查 | `panvk_d3d12_internal_memory_import_ex` 与 `panvk_d3d12_internal_address_stats` 两个入口链接得到；C 版另核 `address_stats(NULL)` 回假 |

## 开发板上的检查

普通程序建设备时运行时不交下预留范围（开发板实测建设备那一行的预留条数是 0），预留入口不被调用。`d3d12probe -mem` 的 `mem_gva` 只核地址非 0、按对齐与互不重叠，不再要求落在首窗里。

切片 `D12-MEM-GVA:gva`（本目录的 `board-checks.psd1`，arm64 与 x64 各跑一次 `d3d12probe -gva`，探针源码 `mesa/tests/d3d12probe/d3d12probe_gva.h`）：

| 子测试 | 做法 | 通过的条件 |
|---|---|---|
| `gva_high` | 按 512 MiB 一块建默认堆（`ALLOW_ONLY_BUFFERS \| CREATE_NOT_RESIDENT \| CREATE_NOT_ZEROED`）到 11 块共 5.5 GiB（超过首窗的 4064 MiB），第一块就被拒时改按 256 MiB 不带 `CREATE_NOT_RESIDENT` 建到 5 GiB；每块在偏移 0 放一个整堆的缓冲取地址。再把地址最高的一块 `MakeResident`，上传堆拷进其中的缓冲 A，计算着色器（`hlsl/gva_root_copy.hlsl`）经根 SRV 读 A、经根 UAV 写 B，拷回逐双字比对 | 全部建成、拷贝与计算读回都对，且至少一块的地址不小于 `0x200000000` |
| `gva_frag` | 文明 6 的失败形态：按 1、2、3、5、8、13、21、24 MiB 循环建默认堆到 3.9 GiB 或第一次失败，拆掉偶数号造出不大于 24 MiB 的空洞，再建一块 `0x7E30000` 字节（126.19 MiB）的上传堆并放一个缓冲取地址；三轮，每轮全部拆完 | 三轮的上传堆都建成 |

- 两项每建一块堆之前查 `GlobalMemoryStatusEx`：可用物理内存低于 2 GiB，或可用提交低于"这块堆加 2 GiB"时停下，写 `stopped=low_memory` 与 `TEST <名> SKIP … reason=low_memory`，判据判 SKIP 而不判失败；两项都停下时 `RESULT` 那一条也判 SKIP。
- 32 位进程整组 SKIP（`reason=wow32`），切片只跑 arm64 与 x64；`-warp` 时地址只记录、不判。
- 内核日志不得有 E 行、页错误与超时恢复（`klog-clean`）：高地址上的映射与根描述符都对。
- 判据另取三条 info：每块堆的地址与窗数（`D12P-GVA … test=gva_high …`）、各阶段的可用内存，以及用户态驱动日志里建成行的 `GPU address heap=data`。
- 改前的驱动在 `gva_high` 第 8 块（约 4 GiB）处 `first_fail_hr=0x8007000e`（首窗用尽）；`gva_frag` 第 1 轮的大堆可能回 `0x8007000e`，但不一定：旧包首窗 4064 MiB 减 3.9 GiB 约 180 MiB，扣掉内部对象后仍可能留得下 126 MiB 的连续空洞。新驱动上 `gva_frag` 的小堆约 3882 MiB 全落在同一个数据窗（包 30.26.1226.941 板上是第 2 个窗，小堆从 `0x30d5f0000` 起，大堆在 `0x3057c0000`），大堆放进同一窗没用过的约 214 MiB 里，本项核的是"大堆建得出"，没有考验碎片里的取址。电脑上 `d3d12probe -gva -warp` 用 WARP 跑通两项（0.84 秒），只证明探针本身的逻辑。

运行时交下预留范围与非 0 的 `CreateAtVirtualAddress` 的路径由 `d3d12probe -tools` 的 `tools_recreate`、`tools_recreate_heap` 两项子测试经 Agility 运行时走到，期望的读数是：回放端的设备建成行写 `reserve ranges: 1 requested, 1 after merging, 1 reserved`，堆与缓冲在记录端的地址上建出（`same=1`）。步骤与判据见[抓帧与回放的驱动支持的测试](../../integration/capture-replay/testing.md)。预留范围有一部分在地址堆之外时，日志里有 `clipped to` 或 `dropped` 的一行；整条预留不成时 PanVK 一侧有 `cannot reserve GPU address range` 的一行，D3D12 前端有 `the backend could not reserve …` 与 `… failed, return E_INVALIDARG (0x80070057)` 两行，随后建设备失败、不应有建成行。
