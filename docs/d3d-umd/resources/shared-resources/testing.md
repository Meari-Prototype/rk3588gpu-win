# 跨进程共享资源的测试

本文件写共享资源的单元测试与开发板验证。日志与开关见 [reference.md](reference.md)。

## 单元测试

屏障的纯逻辑在电脑上单测。带设备的入口要 panfrost 上下文与运行时，由开发板测试验证。

- 组名：`D3D-RES-SHR`（文件 `src/gallium/frontends/d3d10umd/common/SharedSync_test.cpp`，目标 `d3d10umd_shared_sync_test`，suite `panfrost`，注册在 `src/panfrost/lib/kmod/meson.build`）。
- 命令：`pwsh -File mesa\build.ps1 -Arch x64 -Test`。明细在 `mesa/build/x64/meson-logs/testlog.txt`。
- 屏障本身（排信号包再 CPU 等）的单测在 kmod 的 `pan_wddm_kmod_paging_test.c` 第 11b 组，用假回调传输。

| 组 | 输入 | 期望 |
|---|---|---|
| 1 | 同步访问的等待时长加上 100 年的纳秒数 | 不回绕；`DONOTWAIT` 的 1 ms 小于它 |
| 2 | 硬件档、设备丢失、不同步、有跨进程共享资源四个布尔的全部 16 种组合 | 四项全成立才做屏障（`SharedSyncNeeded`） |
| 3 | 屏障的返回码 × 是否 `DONOTWAIT` | 只有 `DONOTWAIT` 且超时才报告"还在画"；其余失败放行 |
| 3b | 屏障的返回码 0、`-ENOSYS`、`-ETIMEDOUT`、`-ENODEV`、`-ENOMEM`、`-1` | 没到点（`-ETIMEDOUT`）与设备移除（`-ENODEV`）不放行访问，其余放行（`SharedSyncAccessAllowed`） |
| 4 | 七次调用：三次成功（0.1 ms、恰好 0.5 ms、1.6 ms）、超时、`-ENOSYS`、`-ENODEV`、`-1` | 挡住 2 次、超时 1、无路 1、其它错误 2，最长 1.6 ms |
| 5 | 六个点：相等、差 1、已过点、饱和值、从未提交 | 差值为 0 或实际差几个点（`PointsBehind`） |
| 6 | 视频格式资源的等待上限与 1000 ms 会话超时的关系 | 低于 1000 ms |
| 7 | 跨进程共享的判据（`SharedSyncCrossProcess`）。开发板实测：投屏宿主进程自建的 NV12 暂存资源（1920x1080、`BindFlags` 0x0、`MiscFlags` 0x0，KMT 分配、不是打开来的）与拷贝源（`BindFlags` 0x28、`MiscFlags` 0x0）；打开来的四帧（日志没写两组标志，按 0 与全 1 各输入一遍）。另有 `MISC_SHARED`、`MISC_SHARED_KEYEDMUTEX`、`BIND_PRESENT` 各一位与组合，三位之外全 1，设备分配的 16 种组合，两组标志逐位扫 32 位 | 暂存资源与拷贝源不是跨进程共享，`SharedSyncNeeded` 为假、不做屏障；打开来的、带三位之一的是；设备分配一律不是；逐位扫时只有那三位翻转结论 |
| 8 | 开发板实测的三行屏障读数原样回放（只在 Windows 上编）：第 1、1024、2048 次屏障，`value` 1、1024、2048，`ret=-138`，`point`/`completed` 为 9/5、875/871、1659/1655；2048 次 `-138` 累计 | 三次都差 4 个点；`value` 等于调用序号；`-138` 即 `-ETIMEDOUT`、`DONOTWAIT` 下判"还在画"；累计 `timeouts=2048`；按新判据这块暂存资源不做屏障 |
| 9a | 假 KMT 队列：每 0.5 ms 交一批、每批 2 ms（任何时刻 3～4 批在途），每 1 ms 轮询一次、共 200 次，按改前的纪律每次轮询排一个新包 | 200 次轮询排 200 个包、一次也不放行——活锁原样复现（这一组会随代码一起改掉，留着当对照） |
| 9b | 同一队列，按改后的纪律走 `NowaitPoll` / `NowaitIssued` / `NowaitReused` / `NowaitPassed` | 3 次轮询内放行（第一次排的包，在途 4 批约 2 ms 后到点）；包数 ≤ 4 且小于轮询次数；`submits` 等于包数、`reuses` ≥ 1、`passed` = 1、`pending` 为假 |
| 9c | 队列在 200 ms 内一直不到底（一批 100 ms） | 一次也不放行（这份资源确实还在被 GPU 用）；包数以 32 ms 的重排窗口为界（≤ 8，改前是 200）；`reuses` = 轮询次数 − 包数 |
| 10 | 两台设备各持一份 `NowaitBarrier`（`Device::nowait`，函数 `TestNowaitTwoDevicesIndependent`）：A 排包（提交点 100、完成点 96）→ B 排包（10、6）→ A 查询（完成点 97）→ B 查询（完成点 10）；对照组让两台共用一份（改前 8 槽表满或抢槽的样子）；另有地址复用（旧设备留下未到点的包后整块清零）与两份 `SyncStats` | 各一份时 A 判复用、B 判到点，各自的 `pending`、提交点与计数只随自己的调用变；共用一份时 A 按 B 的提交点误判到点、B 的 `pending` 被清掉（对照，留着说明为什么要每设备一份）；清零后按"没有未到点的包"排新包；两份累计互不影响 |

- 改动前的对照：同一份 `SharedSync_test.cpp` 在加 `NowaitBarrier` 之前跑第 9 组，末行是 `d3d10umd_shared_sync_test: FAIL (1 checks failed)`，失败点是 `main` 里那组占位断言；改后 `d3d10umd_shared_sync_test: PASS (0 checks failed)`。
- 第 10 组的反证：把 10a 的两份状态改成共用一份（`NowaitBarrier &dev_b = dev_a;`，即改前表满或抢槽时的样子）再跑，末行是 `d3d10umd_shared_sync_test: FAIL (7 checks failed)`，失败点全在 10a（B 排包后 A 的包被改写、A 按 B 的提交点判到点等）；还原后 `PASS (0 checks failed)`。
- 同进程共享分配句柄的引用与归属（`SharedDesc.h` 的 `OwnHandles`、`OwnOfOpen`、`OwnReleaseOf`）在 `SharedDesc_test.cpp` 的"同进程共享分配句柄"一组：开发板实测的两个句柄（创建方 0x80000540、打开方 0x40001a80）分别走空表、创建方登记、创建方 + 打开自己建（创建方先销毁 → `OWN_RELEASE_DISOWN`，打开来的那份 → `OWN_RELEASE_BORROWED`）、反向次序（打开方先销毁 → 创建方仍 `OWN_RELEASE_OWNED`）、跨进程只打开来、句柄 0、多放的引用、表满 32 槽共 8 条，单测目标 `d3d10umd_shared_desc_test`（同 suite）。改动前那一组编不过（`error: unknown type name 'OwnHandles'`），改后 `d3d10umd_shared_desc_test: PASS (0 checks failed)`。判据接在 `Resource.cpp` 的建 / 开 / 毁三处之后，真正的交接用假 KMT 回调在 kmod 的单测里验：`pan_wddm_kmod_bo_import_test.c` 第 11 组（目标 `pan_wddm_kmod_bo_import_test`，suite `panfrost+kmod`，`#include "pan_wddm_xport_d3dddi.c"` 的假回调表 + `libpankmod_lib` 的真实现，`pfnDeallocate2Cb` 记 `hResource` 与句柄表），两个次序都用开发板实测的句柄（创建方 0x80000540、打开方 0x40001a80）：
  - 11a 创建方先销毁：自有导入 + 本进程打开同一句柄（引用 2）→ 创建方放引用后不销毁 → `pan_wddm_kmod_dev_forget_rt_resource` 回 1 且 BO 的销毁句柄清空（交还归属）→ 最后一次放 `Deallocate2` 次数不变（只 `Unlock2`）；
  - 11b 打开方先销毁：打开的那份先放，创建方仍是最后一次放，`Deallocate2` 恰好一次且 `hResource` = 创建方的 `hRTResource`。
  改动前 11a 的末行是 `pan_wddm_kmod_bo_import_test: FAIL (1 checks failed)`、`FAIL 479: fake.dealloc_calls == dealloc_before`（创建方那个句柄被回收后仍按句柄表发了一次 `Deallocate2`）；改后 `pan_wddm_kmod_bo_import_test: PASS (0 checks failed)`。

- 本模块的判法不只依赖 `Resource::shared`：只返回 KMT 分配与否的 `SharedSyncCrossProcess` 运行第 7、8 组会失败 68 项（暂存资源的判据与 `SharedSyncNeeded` 各 1 项、拷贝源 1 项、三位之外全 1 一项、两组标志逐位扫描 61 项、第 8 组三行读数的“不做屏障”3 项）。视频格式资源的 `shared` 恒为真，只看它会对这些资源一律判“要做屏障”。

另有两组，用同一命令、同一 suite 运行：

- 共享路线的形状判定（`UmdPolicy.h` 的 `SharedAllocShapeOk`，`UmdPolicyResource_test.cpp` 中共享路线的形状判定一节）：三组组合逐项输入（保证可共享的 1 mip、1 层；ERS=1 的多 mip、多层与 7x4 组合、上限 15/2048 取满；不能共享的多重采样 2/4/8/16），gallium target 全表 0..8 扫描一遍（只有 2D 与 2D 数组过），mip / 层数的 0 与越界，板上 dwm 的共享面 1920x1080（1 mip、1 层）必须仍走共享路线。
- kmod 私有数据核对的两种口径（`pan_wddm_kmod_share_open_test` 第 13、14 组）：NT 导入档照旧拒 7 mip 与 4 层（Vulkan、OpenCL 的路，拒绝后关掉这次打开）；D3D 打开档对同批输入放行，上限恰好取满收、越界拒，板上 dwm 的 1 mip、1 层原样仍收，魔数、版本、采样数、行距非 64 B 倍数、非线性、长度不足逐项拒。

另有一组，用同一命令、同一 suite 运行：

- 共享纹理的打开方目标还原（`UmdPolicy.h` 的 `SharedOpenShapeOf`，`UmdPolicyResource_test.cpp` 中共享纹理的打开方目标还原一节）：四组合（1 层 / 4 层 × 1 mip / 7 mip）逐个输入，逐项核目标、层数与 mip 级数，并与创建方的口径对照（层数 > 1 → `PIPE_TEXTURE_2D_ARRAY`）；单 mip、单层的三个值为 `PIPE_TEXTURE_2D`、层数 1、末级序号（`last_level`）0；层数 0、mip 0 与上限（2048 层 / 15 级）也输入。板上输入为 64x64、格式 R8G8B8A8_UNORM 的四个组合（`sharex_base` / `sharex_mips` / `sharex_array` / `sharex_mips_array`）。

共享与主表面分配的分类（`UmdPolicy.h` 的 `SharedAllocPlanFor`，`UmdPolicyResource_test.cpp` 第 16 节），同一命令、同一 suite 运行：

- 开发板实测的四类资源原样输入：应用的翻页交换链缓冲（`B8G8R8A8_UNORM`、`MiscFlags` 0x20002、主表面描述 `Flags` 0x1、源号 0）得私有标志 0x21、置 `Primary`、源号 0；源号 0xFFFFFFFF 改填 0 并记下改过；dwm 的交换链缓冲（0x0、没有描述）普通共享、不置 `Primary`；dwm 的主表面（0x20000、带描述）`F_SCANOUT` 并置 `Primary`；`R16G16B16A16_FLOAT` 与 `R10G10B10A2_UNORM` 的可显示纹理普通共享、置 `Primary`、回 `NO_SCANOUT`，10 位按 AFBC 建时进显示类。
- 合成交换链的缓冲（可显示位、没有描述）进显示类、不置 `Primary`；带描述、不带可显示位的共享缓冲（接口低于 2.0）按 rosumd 置 `Primary`；间接呈现不置；SDK 头的未定取值（描述 `Flags` 全 1、格式 0、`MiscFlags` 全 1）逐个输入。
- 六个能扫描的 32 位 RGB 格式进显示类；`NV12`、`YUY2`、`R10G10B10A2`、`R16G16B16A16`、`R32G32B32A32_UINT` 与 0（未定取值）按普通共享建并回 `NO_SCANOUT`；不共享的主表面不看格式。
- `DisplayableFormatOk`：报可显示位的四种 RGB（`B8G8R8A8`、`R8G8B8A8`、`R16G16B16A16`、`R10G10B10A2`，开发板实测后两种缺这一位时运行库按 `E_OUTOFMEMORY` 拒建）；`B8G8R8X8`、三个 `_SRGB`、`NV12`、`YUY2`、`P010`、0（未定）与 0xffffffff（未指定）都不报。

带共享标志的不可共享组合（`UmdPolicy.h` 的 `SharedRejectFor` 与 `SharedRejectDdiError`，`UmdPolicyResource_test.cpp` 第 28 节），同一命令、同一 suite 运行：

- 开发板实测的输入原样输入：`vkinterop -ext d3d11` 的 `fmt_d16_unorm`，`MiscFlags=0x2`、`BindFlags=0x40`、`Usage=0`、`SampleDesc.Count=1`、`Format=55`（`D16_UNORM`）。判为深度模板一类，交出的错误码是 `0x8007000E`（`E_OUTOFMEMORY`），不是 `0x80070057`（`E_INVALIDARG`）也不是 `0x887B0002`（`DXGI_DDI_ERR_UNSUPPORTED`）。
- 多重采样（`SampleDesc.Count=4`）与 `DYNAMIC` 用法（`Usage=2`）各一例，交出同一个码；七类拒绝逐类核对都是这个码，两个入口因此一致。不拒时回 0；同一组字段不带共享标志时不拒。
- `Resource.cpp` 用 `static_assert` 核对 `UmdPolicy.h` 的常量与 `winerror.h` 的 `E_OUTOFMEMORY`、`DXGI_DDI_ERR_UNSUPPORTED` 相等；两个入口都经 `SharedRejectCheck` 交这个码，由三份 UMD 的构建把关。

`panfrost_wddm_shared_linear_layout` 与 `panfrost_resource_from_handle` 的模板路线要 panfrost 屏，PC 不单测，由三份 UMD 的构建（0 警告）与开发板上运行的 `-sharex_mips / _array / _mips_array` 把关；布局本体（`pan_image_layout_init` 的线性隐式路线）的上游单测在 `src/panfrost/lib/tests/test-layout.cpp`（`panfrost_tests` 目标）。

AFBC 的纯逻辑（建与打开用的头 `AfbcPrimary.h`，开关判定在 `UmdPolicy.h`；目标 `d3d10umd_afbc_primary`，注册在 `src/panfrost/lib/kmod/meson.build`）同一命令、同一 suite 运行：

- 开关的四种组合（环境变量恰好 `1`、文件存在、两者、都没有），只有前三种开。
- `SampleCountFor`：0（未指定）归一成 1，1、2、4、8 与 `0xFFFFFFFF` 原样。
- 可扫描格式：六个 32 位 RGB 在 `afbc` 真假两侧都可扫描；`R10G10B10A2_UNORM` 只在 `afbc` 为真时可扫描；0～130 逐个输入，`0xFFFFFFFF` 不可扫描。
- 打开核对（`OpenCheckFor`）：七组算例的 WSI 行距与总长（1920×1080 的 7 680 / 8 486 400 等），长度正好与按 4 KiB 取整通过，少 1 拒；行距少 64、多 64 拒；线性、SPLIT、TILED、32×8、无效值五种修饰符拒。
- 建与打开本身要 panfrost 屏与运行时，PC 不单测；由三份 UMD 的构建（0 警告）与开发板上的 AFBC 桌面判据把关（见 [AFBC 主表面](../../present/afbc-primary/README.md)）。

## 开发板测试

工具：`d3d11probe.exe`，用法见[图形测试程序](../../../testing/board/graphics-probes/README.md)。

| 项 | 所用路线 | 判据 |
|---|---|---|
| `-share` 的 `share_legacy` | 父进程建 64×64 B8G8R8A8 共享纹理并画四象限图样，`GetSharedHandle` 取旧式句柄，经命令行交给子进程 | 子进程打开、逐象限比对，`TEST share_legacy PASS` |
| `-share` 的 `share_nt` | 同一张纹理加 `SHARED_NTHANDLE`，`CreateSharedHandle` 取可继承的 NT 句柄，子进程继承后 `OpenSharedResource1` | 同上，`TEST share_nt PASS` |
| `-share-loops 1000` | 子进程反复打开 / 关闭同一个共享纹理 1000 次，只在最后一次比对内容 | 1000 次全过，不 abort，`RESULT pass=4 fail=0` |

- 开 / 关循环验的是借来 BO 的地址回收：运行时关打开侧句柄时回收那段地址，驱动不自己释放。
- `DONOTWAIT` 的复用在投屏宿主上验：消费端每帧带 `DONOTWAIT` 映射跨进程共享的帧，日志里出现 `SharedSync nowait reuse … pending packet reached … -> access allowed, no new packet`（`passed` 计数在涨），而 `SharedSync #n …  | n=… reused=… passed=…` 的 `n`（排包次数）远小于轮询次数、`reused` 占绝大多数；判据是 `passed` ≥ 1 且 `n` 与轮询次数不成正比（改前每个轮询一个包）。切片沿用[系统投屏组件 › 测试](../../../display/miracast/inbox-stack/testing.md)的 `frames`（读 `C:\rock5t\tmp\d3d10umd-<pid>.log`），只看 `SharedSync` 行里的这三个累计值，不新增步骤。
- 同一进程打开自己建的共享资源，板上看点三处：用户态日志里 `DestroyResource … released as DISOWN … an opened alias is still alive` 至少出现一次（说明运行时真的回过同一个分配句柄）、kmod 日志 `pan_wddm_kmod: allocation handle=0x… was created and opened by this process … ownership is given up` 与 `pan_wddm: allocation handle=0x… is imported as owned and opened by this process` 各出现一次；`driver/` 侧 `Diag.AllocBadHandle` 与内核日志 `alloc … destroyed twice (ignored)` 在开 / 关循环（`-share-loops 1000`）里保持 0。三条都不出，说明这条限制在本机没有复现路径。
- 回归里 `-share` 同时做屏障：probe 日志应有 `SharedSync` 行，`timeouts=0`。开发板实测：有 `SharedSync` 行，`timeouts=0`。同步访问的屏障不设上限之后，停设备时等待应在约 0.1 s 内返回（设备移除），见开发板判据。
- 本进程自建的资源不做屏障：系统投屏时投屏宿主进程（加载 `miradisp.dll` 的 `WUDFHost.exe`）每帧把帧拷进自建的 NV12 暂存资源、再带 `DONOTWAIT` 映射。判据是它的用户态驱动日志里 `SharedSync` 行的 `timeouts` 为 0、`CopyEntry` 的序号在 60 s 里变大，由[系统投屏组件 › 测试](../../../display/miracast/inbox-stack/testing.md)的 `frames` 切片判；日志里应有 `SharedSync skip` 行，写暂存资源的分配句柄与 `MiscFlags=0x0 BindFlags=0x0`。

### -sharex：扩展资源共享的组合判据

`d3d11probe -sharex`（不建窗口；只配 `-warp` / `-luid` / `-t`）：开头打一行 `ExtendedResourceSharing=<0|1>`（`CheckFeatureSupport` 的 D3D11 选项），为 0 时扩展项记 SKIP。每项 64x64、每个子资源写不同的已知图样（同格式临时纹理加 `CopySubresourceRegion`，按位拷贝，格式语义不影响内容），父进程 staging 自校验后取句柄交子进程（内部参数 `-sharexchild`）打开、整张 staging 读回、逐子资源比对；失败行带 step（create / handle / open / stage / compare）、子资源号与 HRESULT 或首个坏像素。

| 项组 | 内容 | 判据 |
|---|---|---|
| `sharex_base` / `sharex_base_nt` | 保证组合（1 mip、1 层、RT+SRV、DEFAULT），旧式句柄与 NT 句柄各一次 | 子进程读回逐子资源相同，PASS |
| `sharex_mips` / `sharex_array` / `sharex_mips_array` | 7 级 mip / 4 层 / 7 级 x 4 层，R8G8B8A8_UNORM | 同上 |
| `sharex_fmt_<格式>` | 扩展格式里非 YUV 的每一种（35 项），1 mip、1 层、无绑定；TYPELESS 用同族有类型格式做拷贝源与 staging | 同上 |
| `sharex_uav` | `BIND_UNORDERED_ACCESS \| BIND_SHADER_RESOURCE` | 同上 |
| `sharex_genmips` | `MISC_GENERATE_MIPS`；创建方 `GenerateMips` 后，mips >= 1 级按父进程的 FNV-1a 内容哈希比对（sub 0 仍比图样） | 同上 |
| `sharex_nobind` | 没有绑定标志 | 同上 |
| `sharex_buffer` | 带 `MISC_SHARED` 的缓冲 | 只记建成、取句柄、打开的答复，INFO 不判 |
| `sharex_reject_*` | 深度模板 / 多重采样 / `RESOURCE_CLAMP` / 可映射用法 / `TEXTURECUBE` 五种不可共享组合 | 建资源、取句柄、子进程打开整条链任意一步回错即 PASS，三个 HRESULT 都进 TEST 行 |

- 电脑上的参照（WARP，d3d11probe 1.32，`-warp -sharex`）：`ExtendedResourceSharing=1`，`RESULT pass=46 fail=4`。四个 FAIL 全是 `sharex_reject_ds / _msaa / _usage / _cube`：26100 的运行时对这四种在建资源、取旧式句柄、子进程打开三步都不回错（`create=0x0 handle=0x0 open=0x0`），照实记进 [platform.md](platform.md)；`sharex_reject_clamp` 在建资源一步回 `E_INVALIDARG`。`sharex_buffer` 三步全 0——这台运行时收带 `SHARED` 的缓冲。同一台电脑上 `-share` 与缺省套分别是 `RESULT pass=4 fail=0` 与 `pass=8 fail=0`。
- 开发板上的判据：扩展项全部 PASS，多 mip、多层、各格式、UAV 与无绑定的纹理都经共享分配建成。`sharex_reject_*` 五项都 PASS，且都在建资源一步失败（驱动交 `E_OUTOFMEMORY`，`UmdPolicy.h` 的 `SharedRejectFor` 与 `SharedRejectDdiError`）；其后的各项仍然运行，没有一项的 `create_hr` 是 `0x887a0005`（`DXGI_ERROR_DEVICE_REMOVED`）。设备功能等级低于 11_0 时 `sharex_uav` 记 SKIP；`sharex_buffer` 记 INFO（见下一节）。扩展项 FAIL 在 `step=handle` 时，驱动把该资源退回了设备分配，没有取得共享句柄。

### -sharex 的数组项、UAV 项与缓冲项

1. **打开方还原的资源类型**：创建方按 `ArraySize` 取目标（二维且层数 > 1 → `PIPE_TEXTURE_2D_ARRAY`），打开方按同一个 `ArraySize` 还原同一个目标（`UmdPolicy.h` 的 `SharedOpenShapeOf`，`UmdPolicyResource_test.cpp` 中共享纹理的打开方目标还原一节）。两边目标必须一致：当打开方的目标与创建方不同时，`ResourceCopy` 的 `assert(dst_resource->target == src_resource->target)` 触发，子进程 abort（开发板实测：打开方固定取 `PIPE_TEXTURE_2D` 时，ARM64 与 x64 的两个数组项都有这一断言并 FAIL）。单层时还原为 `PIPE_TEXTURE_2D`，布局路线不变。开发板实测：ARM64 与 x64 的 `sharex_array`、`sharex_mips_array` 都是 PASS。
2. **`sharex_uav`（设备功能等级低于 11_0）**：D3D11 不许 11_0 以下的二维纹理带 `BIND_UNORDERED_ACCESS`，运行时在调驱动之前就回 `E_INVALIDARG`（开发板实测：ARM64 与 x64 都是 `step=create hr=0x80070057`）。电脑上运行 `d3d11probe -warp -sharex -sharexfl 10_1`，以 10_1 建 WARP 设备，得到同一答复：

   ```
   (FL 10_1) FL 10_1 -> hr=0x00000000
   ExtendedResourceSharing=1
   TEST sharex_uav       SKIP device feature level is 10_1: CreateTexture2D with BIND_UNORDERED_ACCESS returns 0x80070057 (D3D11 forbids it below feature level 11_0)
   RESULT pass=45 fail=4 exit=1 fl=10_1 adapter="Microsoft Basic Render Driver"
   ```

   探针在这一档把该项记 SKIP 并写明原因，原因里带这次实建资源的真实答复；驱动不改。`-sharexfl <fl>` 指定 `-sharex` 的设备功能等级：10_0 / 10_1 / 11_0 / 11_1，WARP 缺省报 11_1。同一台电脑上不加这一参数时是 `RESULT pass=46 fail=4 exit=1 fl=11_1`，与上一节电脑上的参照相同。
3. **`sharex_buffer`**：板上 `create` 与 `handle` 两步都是 `0x00000000`（建缓冲与导出共享句柄都成功），`open=0x80004005` 是探针的占位值——跨进程打开那一步没有发生：该项前后没有 `child pid=` 行（`spawn_child` 成功时必打那一行），子进程没有启动（开发板实测：ARM64 与 x64 都是这一结果）。本驱动侧的答复与失败位置见 [platform.md](platform.md)。本驱动不实现缓冲共享。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-13 | 0.0.1012.2358（wddm） | `share_legacy` 与 `share_nt` 都过，各开 / 关 1000 次；`RESULT pass=4 fail=0` |
| 2026-10-15 | 0.0.1014.1455 | IDD 宿主 840 次屏障里 748 次被挡，常见等待 1.3～1.6 ms，`timeouts=0`；同帧号读回与送帧内容一致 |
| 2026-10-31 | 0.0.1031.213 | `-sharex` 在 ARM64 与 x64 上都是 `RESULT pass=47 fail=3 fl=10_1`：两个数组项的子进程在拷贝时断言，`sharex_uav` 在建资源一步回 `0x80070057`；`-share` 与 `-share -share-loops 1000` 都是 `pass=4 fail=0` |
| 2026-10-31 | 0.0.1031.815 | `-sharex` 在 ARM64 与 x64 上都是 `RESULT pass=49 fail=0 exit=0 fl=10_1`；`sharex_uav` 记 SKIP 并写明 10_1 不许带 UAV 绑定；`sharex_buffer` 记 INFO，探针诊断行为 `shared handle=0x0 spawn rc=-1`，用户态驱动日志为 `shared buffer has no cross-process open path in this driver … -> device alloc`；`-share` 与 `-share -share-loops 1000` 都是 `pass=4 fail=0` |
| 2026-11-03 | 0.0.1103.8 | 会话 1 `-displayable`：`b8g8r8a8` 读回通过；`r16g16f`、`r10g10a2` 仍在建资源一步回 `0x8007000e`。运行库已按格式能力的可显示位放行，用户态驱动按普通共享建分配，`pfnAllocateCb` 回 `0x80070057`（分配不带 `Primary`、主表面描述仍在且为 `NO_SCANOUT`），内核驱动没有收到这两次建分配 |
| 2026-11-03 | 0.0.1103.751 | 通过：会话 1 `d3d11probe -displayable` 两次运行，三种格式（`b8g8r8a8`、`r16g16f`、`r10g10a2`）都是 `PASS step=readback`；用户态驱动日志为 `pPrimaryDesc VidPnSourceId=4294967295 is not a valid source id, allocation VidPnSourceId set to 0`、`alloc2 … VidPnSourceId=0`；内核日志有 fmt 87、10、24 的 `surf alloc … created` 行 |
| 2026-12-05 | 30.0.1205.1712（`PostComp` = 1） | 未通过：系统投屏只出第一帧。投屏宿主进程映射自建的 NV12 暂存资源（1920x1080、`BindFlags` 0x0、`MiscFlags` 0x0）时做了屏障，第 1、1024、2048 次分别等值 1、1024、2048，全部 `ret=-138`（`timeouts=2048`），每次都差 4 个点；`CopyEntry` 停在 #3。原因是屏障按 `Resource::shared` 判而视频格式资源恒为真，已改为按实际的共享属性判，待 `frames` 切片复测 |
| 2026-12-08 | 30.0.1208.1452 | 映射自建暂存资源不再在共享同步栅栏上等从不发出的值之后，模拟投屏宿主的切片 `DSP-MIRA-STACK:bypass` 通过：`castsim` 10 秒 `TEST map PASS … verdict=ok tries=38 ok=21 busy=17 … timeouts=0`，`TEST convert PASS … converted=37`，`TEST encode PASS … frames=16`。真实投屏的有人值守切片 `DSP-MIRA-STACK:frames` 还没有运行 |
