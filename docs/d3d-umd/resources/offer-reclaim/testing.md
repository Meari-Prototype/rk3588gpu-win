# 显存让出与收回的测试

本文件写让出与收回的单元测试与开发板验证。日志行与计数器见 [reference.md](reference.md)。

## 单元测试

四层单测都随 `mesa\build.ps1 -Arch x64 -Test` 运行，明细在 `mesa/build/x64/meson-logs/testlog.txt`。

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `D3D-RES-OFFER`（目标 `mesa:pan_wddm_xport_d3dddi`，`pan_wddm_xport_d3dddi_test.c`） | 传输层：优先级、收回结果、返回码折算、pending、新旧回调退路 | `pwsh -File mesa\build.ps1 -Arch x64 -Test` |
| `D3D-RES-OFFER`（目标 `mesa:pan_wddm_kmod_paging` 第 13 组，`pan_wddm_kmod_paging_test.c`） | BO 级：丢映射、重复让出、映射中让出、分页 fence、pending、丢弃、提交拒绝 | 同上 |
| `D3D-RES-OFFER`（目标 `mesa:pan_wddm_kmod_paging` 第 14 组，同一文件） | BO 缓存钩子：阈值解析、阈值以下与阈值 0 不让出、丢弃后 BO 仍可用、三态收回、pending 不释放、让出被拒后仍可用、真失败时 BO 被释放 | 同上 |
| `D3D-RES-OFFER`（目标 `mesa:pan_resource_offer`，`pan_resource_offer_test.c`） | 资源级：收集 BO、让出顺序、优先级越界、收回结果与有效标记、带模板与 AFBC-P 的资源 | 同上 |
| `D3D-RES-OFFER`（目标 `mesa:d3d10umd_dxgi_offer`，`DxgiOffer_test.cpp`） | DXGI 入口：优先级、板上原值、多个资源、一块被拒、句柄找不到、轮换过身份、收回的 `pDiscarded` 回填 | 同上 |

### 传输层

`pan_wddm_xport_d3dddi_test.c` 用一组假回调。

| 项 | 输入 | 期望 |
|---|---|---|
| 让出的优先级 | 0、1、2、3、4、5 | 0 与 5 返回 `0xC000000D` 且不调回调；1～4 调回调，句柄、优先级、`AllowDecommit` 都传到 |
| 收回的结果 | 0、1、2、3 | 0～2 原样回填；3 改成 `DISCARDED` |
| 分页 fence | 回调返回 0 与 `0x1234` | 0 覆盖入参脏值；非 0 原样回填 |
| `STATUS_PENDING` | `Reclaim3` 与 `Reclaim2` 返回 `E_PENDING`；板上对应值是 `0x00000103` | 传输返回 `0x00000103`；逐分配结果与 fence 仍有效。`Reclaim2` 的 BOOL 仍折成三态 |
| 无 fence 的旧回调返回 pending | `Reclaim1` 返回 `E_PENDING` | 返回 `STATUS_UNSUCCESSFUL`，fence 为 0；写缺少 `PagingFenceValue` 的原因 |
| 失败 | `D3DDDIERR_DEVICEREMOVED`、`E_INVALIDARG`、其它 | 分别返回 `0xC00002B6`、`0xC000000D`、`0xC0000001`；失败时 fence 出参是 0 |
| 新回调缺失 | `OfferAllocations2` 为 NULL；`ReclaimAllocations3` 为 NULL；再撤 `ReclaimAllocations2` | 逐级退到旧回调，二态 `pDiscarded` 折成三态，最早的回调 fence 出参为 0 |
| 回调全缺 | 三个都 NULL | 返回 `0xC0000002`，不调回调 |
| 参数 | `pResources` 非空、`HandleList` 为空、`pResults` 为空、`NumAllocations` 为 0 | 前三个返回 `0xC000000D`；0 个分配成功且不调回调 |
| 板上原值 | 板上让出映射中的分配返回 `0xC000000D`，收回返回 `fence=0` | 回调侧传入 `E_INVALIDARG`（折算后正是 `0xC000000D`）；fence 传入 0 时出参是 0 |

### BO 级

`pan_wddm_kmod_paging_test.c` 的第 13 组用真的 `pan_wddm_kmod.c` 与一组假回调。

| 项 | 输入 | 期望 |
|---|---|---|
| 带映射让出 | 先 `mmap` 一块 BO 再让出 | 顺序是 `Unlock2` 到让出；让出回调里看到的 `Unlock2` 次数是 1（顺序写反就过不了）；句柄、`NumAllocations=1`、优先级 `LOW`、`AllowDecommit` 为 0 都传到 |
| 重复让出 | 连着让出两次 | 第二次不再调内核，仍返回成功 |
| 让出中又被映射 | 让出后 `mmap` | 先收回、再 `Lock2`；收回返回 fence 0 时 `paging_pending` 不变 |
| 分页 fence 非 0 | 收回返回 `0x23` | `paging_pending` 变成 `0x23`，`pan_wddm_kmod_vm_paging_point` 查得到 |
| 分页 fence 比现值小 | 现值 `0x23` 时收回返回 `0x10` | 不倒退，仍是 `0x23` |
| pending 与板上分配大小 | 241664 字节返回 `OK`，7925760 字节返回 `DISCARDED`；两次都返回 `E_PENDING`，fence 分别为 `0x34`、`0x35` | 分别返回内容完好与丢弃；fence 进 `paging_pending`，提交前的 `pan_wddm_fence_wait_from_gpu` 收到对应点；`reclaim_pending` 增加 2 |
| pending 后再次收回 | 第一次返回 `E_PENDING`，随后把假回调改成 `E_INVALIDARG`（板上第二个返回值是 `0xC000000D`） | 第二次不再调回调；BO 不再保持 offered，引用它的提交正常发出 |
| 收回结果 | 收回返回 `D3DDDI_RECLAIM_RESULT_DISCARDED` 与 `_NOT_COMMITTED`（1、2） | 入口分别原样返回 `PAN_WDDM_KMOD_RECLAIM_DISCARDED`、`_NOT_COMMITTED` |
| 没让出就收回 | 收回一块没让出的 BO | 返回 `OK`，不再调内核 |
| 板上原值 | 让出返回 `E_INVALIDARG`（折算 `0xC000000D`） | 返回失败、按没让出处理：`offered` 不变，之后的收回不再调内核；映射已丢，再用 CPU 要重新 `mmap` |
| 已让出的 BO 进批次 | 让出后打读写点再提交 | 提交返回 -1，`SubmitCommand` 没被调到；收回后同一提交正常发出 |

### 资源级

`pan_resource_offer_test.c` 里 BO 级入口全是假的，测的是 `pan_resource.h` 的纯逻辑。

| 项 | 输入 | 期望 |
|---|---|---|
| 收集 BO | 只有主 BO；带 `separate_stencil` 与两边各自的 `shadow_image`；带 AFBC-P 两个 BO；`shadow_image` 与主 BO 是同一块 | 六个槽位各就各位；同一个 BO 只收一次 |
| 让出顺序 | 带 CPU 映射的单 BO，优先级 1（开发板实测） | 事件次序是提交批次、清映射、让出；让出时 BO 已没有 CPU 映射 |
| 优先级 | 1、2、3、4；0 与 5 | 1～4 原样传到 BO 级；0 与 5 整单拒绝，三个回调都没调 |
| 让出被拒 | 假入口返回 `false` | 资源侧记下一块没让出，槽位是 `main` |
| 收回结果 | `OK`、`DISCARDED`、`NOT_COMMITTED`、收回失败 | `OK` 不动标记；后三种清掉三项标记并报丢弃；失败记下第一块失败的 BO 与槽位 |
| 多块混合 | 一块 `OK`、一块 `DISCARDED` | 整个资源报丢弃，三项标记全清 |
| 带模板丢弃 | 带 `separate_stencil` 的资源收回返回 `DISCARDED` | 主资源与模板的有效标记都清 |
| 没有 BO | 资源没有 BO | 不调收回，报内容完好 |

### DXGI 入口

`DxgiOffer_test.cpp` 里资源级入口全是假的，测入口这一层的个数、次序与 `pDiscarded` 的回填。

| 项 | 输入 | 期望 |
|---|---|---|
| 优先级 | 0、1、2、3、4、5 | 1～4 收；0 与 5 拒 |
| 板上的请求 | `Resources=1`、`Priority=1` | 一块资源、一块 BO 让出一次，优先级 1 传到资源级 |
| 多个资源 | 三个资源，BO 块数 1、3、2（带模板与 `shadow_image`、带 AFBC-P） | 三个都让出，`bos=6`，次序与请求一致 |
| 一块被拒 | 第二个资源的让出返回 `false` | `offered=1`、`refused=1`，其余照让，`bos` 仍算上它的 BO |
| 句柄找不到 | 四个句柄里两个解析不到 | `unresolved=2`，第一个下标是 0，一个都不让出（让出回调一次也不调） |
| 轮换过身份 | 同一句柄连让两次，第一次让出之后换成另一块资源 | 两次各调一次，第二次落在新身份上 |
| 没有资源 | `Resources=0` | 不解析、不调入口，各项计数为 0 |
| 收回不给 `pDiscarded` | 两个资源，一个报丢弃 | 两个都收回，一项都不写 |
| 收回给 `pDiscarded` | 一个完好、一个丢弃 | 写 `0` 与 `1`，`discarded=1` |
| 收回时句柄找不到 | 一个句柄解析不到 | 那一项写 `0`，个数进 `unresolved` |
| 收回的板上原值 | 让出之后收回，内容完好 | `discarded=0`，那一项写 `0` |

### BO 缓存钩子

`pan_wddm_kmod_paging_test.c` 的第 14 组测 `pan_kmod_bo_make_evictable` 与 `pan_kmod_bo_make_unevictable`。

| 项 | 输入 | 期望 |
|---|---|---|
| 阈值解析 | 环境变量没设、`1MiB`、空串、`0x200000`、`2097152`、`-1`、`0100000` | 没设、带单位、空串、`-1` 都返回缺省值 1048576；十六进制与十进制照收；`0100000` 返回 100000（十进制，不是八进制 32768） |
| 阈值以下不让出 | 4 KiB 的 BO 调 `make_evictable` | 让出回调次数不变；`offer_skipped` 加一；随后 `make_unevictable` 返回 `true` 且不调内核 |
| 阈值 0 不让出 | 环境变量设 0，4 MiB 的 BO 调 `make_evictable` | 让出回调次数不变；`offer_skipped` 加一 |
| 缺省阈值让出 | 环境变量撤掉，同样的 4 MiB BO | 让出回调次数加一，句柄是本 BO，优先级 `LOW`；`offered` 加一 |
| 收回报丢弃时 BO 仍可用 | 收回返回 `DISCARDED` | `make_unevictable` 返回 `true`；`discarded` 加一；随后 `mmap` 重新 `Lock2` 且不再经过收回；同一 BO 进批次提交返回 0、`SubmitCommand` 被调到 |
| 收回返回未提交 | 收回返回 `NOT_COMMITTED`（三态里的第三个值；`OK` 与 `DISCARDED` 在上一行与下一行）`[SDK: shared/d3dukmdt.h 的 D3DDDI_RECLAIM_RESULT]` | `make_unevictable` 返回 `true`；`discarded` 加一 |
| 收回结果 `OK` | 收回返回 0 | `make_unevictable` 返回 `true`；`reclaimed` 加一 |
| 缓存收回返回 pending | 收回返回 `E_PENDING`、结果 `OK`、fence `0x36` | `make_unevictable` 返回 `true`；BO 不释放；`reclaimed` 与 `reclaim_pending` 各加一，`reclaim_failed` 不变 |
| 让出被拒时 BO 仍可用 | 让出返回 `E_INVALIDARG`（折算 `0xC000000D`，板上带映射让出的原值） | 让出回调被调到一次；`offer_failed` 加一；随后 `make_unevictable` 返回 `true` 且不调内核 |
| 真收回失败时 BO 被释放 | 收回返回 `E_INVALIDARG`（折算 `0xC000000D`，板上重复收回的原值） | `make_unevictable` 返回 `false`；`reclaim_failed` 加一；照调用方放掉最后一份引用后 `Deallocate2` 被调到（分配已销毁） |

## 开发板测试

1. 运行 `d3d11probe -offer`。

   结果：`offer2_basic`、`offer1_basic`、`offer1_decommit` 都是 `offer=0x00000000 reclaim=0x00000000 … readback=match`；用户态日志每次一行 `OfferResources #<n>: Priority=1 offered=1 refused=0 unresolved=0 bos=1 Resources=1`，收回 `discarded=0`。

2. 运行 `d3d11probe -offer -pressure 384`。

   结果：24 块都 `readback=match`，没有页错误与超时恢复。VidMm 在这个压力下没有丢弃，WARP 也一样，因此"压力下至少丢弃一块"不作判据。

3. 运行回归 `-Session1`，判 V13 的让出日志行。

   结果：78 步 0 失败。

4. 收回返回 `STATUS_PENDING` 的场景：日志要有这一行的首次记录与设备销毁时的 `reclaim_pending` 计数，且没有 `stays offered`、`submit refused`、`panfrost_batch_submit failed`。开始菜单、快速设置、表情面板、资源管理器与 dwm 都要执行这一条。这一场景的开发板结果未验证：`STATUS_PENDING` 的按已受理处理只在单测里传入过板上的原值。

判读要点：

- 设备销毁时的 `offer stats … offered=` 只数 BO 缓存的钩子，应用让出不计入，不能拿它判应用级让出。`reclaim_pending=` 例外：它在 BO 级入口计数，包含应用的资源级收回。
- 让出的分配仍记为已让出时被 `panfrost_bo_free` 释放，要看用户态日志有没有 `D3DKMTDestroyAllocation2 failed` 行。销毁一个已让出的分配时 VidMm 怎样收尾未验证。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1023.206 | 不带标志的 BO 级让出成功；带 `Lock2` 映射的分配让出返回 `0xC000000D`，解除映射后成功；收回返回 `fence=0` |
| 2026-10-26 | 0.0.1026.2020 | `d3d11probe -offer` 的三项都是让出与收回成功、读回一致；`-offer -pressure 384` 的 24 块都读回一致，没有页错误与超时恢复；回归 `-Session1` 78 步 0 失败 |
| 2026-10-27 | — | 收回返回 `STATUS_PENDING`（`0x00000103`）发生在 241664 字节（内容完好）与 7925760 字节（已丢弃）两块分配上，分页 fence 分别是 `0x34`、`0x35`；重复收回返回 `0xC000000D` |
