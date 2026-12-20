# flip 与合成交换链的测试

## 单元测试

| 测试 | 覆盖什么 |
|---|---|
| `d3d10umd_rotate_identity` | 身份轮换的纯逻辑，配一个按开发板实测行为写的运行时模型（句柄关联的分配随轮换前移，`Deallocate2` 销毁句柄当前关联的分配）：方向、列表外的槽不动、轮换后销毁句柄等于所在槽的句柄、没改成的槽按位回报（设置失败、空句柄、组外句柄不改）；开发板实测的离开独占全屏序列（全屏缓冲 `0x40000ec0`、`0x40000e40`，临时缓冲 `0x40001200`、`0x40001280`，录清除、不录清除、呈现后 Flush 三种，进全屏后 0～4 次呈现）录清除时应用缓冲的分配活着、每次销毁的恰是放掉的那块；对照：销毁前换回出生身份的旧做法在同一序列下录清除时分配已销毁；开发板实测的再进独占全屏序列（窗口缓冲 `0x40001540`、`0x400015c0`，进全屏的临时缓冲 `0x400016c0`、`0x40001780`，全屏下新建 `0x40001800`、`0x40001880`，离开全屏的临时缓冲 `0x40001940`，进全屏前 0～4 次呈现）离开全屏的拷贝提交时应用缓冲的分配活着、旧做法下已销毁，并核对出错地址 `0x129eb200` 是旧 AFBC 分配第一个落在新映射 `[0x12202000, +0x7e9000)` 之外的超级块起点、21 页无效记录是页表剩余项；拷贝式回退下的离开独占全屏序列（D / q / f，进全屏后 0～4 次身份轮换，离开全屏的两次轮换走拷贝式；模型让新槽复用刚回收的句柄）按运行时的前移改销毁句柄、槽销毁前忘掉本槽句柄之后，录清除时应用缓冲的分配活着、存活的槽从不持有已销毁的分配、没有 `Deallocate2` 打在已回收或已复用的句柄上、没有泄漏的分配、应用缓冲两块按句柄表销毁；对照：只改句柄不忘掉时有两次打在已复用的句柄上、两块分配泄漏，不改句柄时销毁临时缓冲就销毁了应用缓冲的分配；身份轮换时 RGA3 映射跟着分配走；dwm 三缓冲各种销毁次序与随机轮换混销毁时没有存活的槽持有已销毁的分配；视频格式身份随槽轮换 |
| `d3d10umd_video_resource_slot` | 视频格式资源槽与平面别名的引用成对管理，以及双缓冲 NV12 / YUY2 交换链连续轮换多次时输出视图解析出的亮度、色度与 `packed422` 别名每次跟随当前槽切换；销毁放掉槽当前持有的身份，零下溢 |
| `pan_wddm_kmod_bo_import` 第 9、10 组 | 改销毁句柄：自有导入（开发板实测的 `0x40000ec0`，句柄从建它的槽 `0x00000212D9A0E2A0` 改成临时缓冲的槽 `0x00000212D96C06A0`）读回新句柄、最后一次放按新句柄 `Deallocate2`；借来、自建、没有句柄的自有导入与空句柄不改，借来与空 BO 读回空。第 10 组忘掉句柄：拷贝式轮换后的两块（开发板实测 `0x40000ec0` 与 `0x40001200`、句柄 `0x00000212D9A0E2A0` 与 `0x00000212D96C06A0`）临时缓冲按应用缓冲的句柄销毁后忘掉临时缓冲的句柄，应用缓冲改为按句柄表销毁一次；已放掉的、别的句柄、空句柄与空设备不改 |
| `d3d10umd_video_processor_state` 的 `test_view_derived_refresh` | 视频视图缓存事务：身份相同不重建、任一平面变化时先建后放、空身份拒绝、创建失败不替换旧缓存 |
| `d3d10umd_umd_policy` 第 13 节 | 六条呈现路线的判定，含 Flip 帧与有目的的帧不读实验开关 |
| `d3d10umd_umd_policy` 第 15 节 | flip 模型缓冲的识别、合成路线与回退开关、交不出去时的交代，输入板上见过的缓冲标志组合 |
| `d3d10umd_umd_policy` 第 44 节 | 不透明上下文的共享面帧走 `shared_present_cb`：2.6 档 dwm 的 Present1 收到的 `1`、`2`、`3`（开发板实测）与 1.4 表（2.0 接口）的 `1`；旧档的两个地址 `0x000000FD70CFD0E8`、`0x000000DDE7CFCFE8`（开发板实测）与空值照旧落 GDI 读回、没窗口回 `S_OK`；1.0～1.6.1 表逐个输入地址样的值与 `3`；呈现标志 `0x0`、`0x1`、`0x2`、`0x3`、`0x10`、`0x40`、`0x12` 逐个输入，只有带 Flip 位的走 Flip 路线；有目的、软件档、合成交换链与回退开关不受影响；不带 `BIND_PRESENT` 的共享面同样交回调，不共享的非 BitBlt 缓冲没窗口回 `DXGI_DDI_ERR_UNSUPPORTED` |
| `d3d10umd_umd_policy` 第 45 节 | `pfnPresent1` 的入参核对 `CheckPresent1Args`：dwm 的 1 个面与 LogonUI 的 2 个面（开发板实测：`hDst=0`、`DirtyRects=0`、`Flags=0x1`、`FlipInterval=0`；日志没有记面句柄，取非零的代表值）核对通过，每个面都读到；面数 0、数组为空（面数写 0、1、2 与全 1）、第一个或第二个或第三个面句柄为空（写回下标）、脏矩形个数 1 与 4 带数组、个数 3 与全 1 不带数组、核对次序、不给读句柄函数时的结果、五个 `reason=` 的名字。每面日志的节奏 `Present1LogDue`：面数恒为 1 的 2048 次调用只写前 3 次与第 1024、2048 次；1 个面变成 2 个面的那一次写；面数每次交替时变化只写前 3 次；详细口径每 60 次；失败的名额单独计 |
| `d3d10umd_umd_policy` 第 46 节 | `pfnPresent1` 的面怎样交 `SubmitPresent1Surfaces`。替身运行时按开发板实测：同一次调用里第一次交帧回调成功，第二次返回 `0x80070057`。LogonUI 的 2 个面与 3 个面只交第 0 个，其余按数组次序只记录，返回 `S_OK`；dwm 的 1 个面连续 1000 次，每次交一次、从不记录；第 0 个面失败（`0x80070057`、`0x88760870`、`0x887b0002`）时返回该码、交出 0 个面，其余的面照样只记录；非零的成功码（`0x00000001`、`0x087a0001`）算交出并原样返回；面数 0 时两个回调都不调；不给记录函数时只计数；面数 8 与 100000 时也只交一次 |

- `d3d10umd_rotate_identity`、`d3d10umd_video_resource_slot`、`pan_wddm_kmod_bo_import` 三个测试都注册在 `src/panfrost/lib/kmod/meson.build`，运行 `meson test` 或 `mesa\build.ps1 -Arch x64 -Test`。
- 运行时按句柄销毁分配、地址解映射与作业页错误要真运行时与内核，只能上板：D3D11 窗口交换链（`FLIP_DISCARD` 与 `FLIP_SEQUENTIAL`）进独占全屏、`ResizeBuffers`、离开全屏之后先录 `ClearRenderTargetView` 再 `Present1`（预期被运行时拒绝）、`ClearState`、`ResizeBuffers`；判据是内核日志没有 `unhandled page fault`、应用没有设备移除，驱动日志有一行 `RotateDestroyHandle:`、没有 `RotateDestroyHandle FAILED`。
- 再进独占全屏的序列同样只能上板：同一条交换链离开全屏并 `ResizeBuffers` 之后，再进独占全屏 → `ResizeBuffers` → 另一窗口取得前台 → `SetFullscreenState(TRUE)` → 离开全屏；判据是内核日志没有 `unhandled page fault`，应用没有 `0x887a0006`（设备移除）。
- 拷贝式回退的销毁句柄改写只有上述纯逻辑单测；普通纹理槽 RGA3 映射在轮换时丢弃没有单测（要 RGA3 与 gallium 上下文）。上板时看驱动日志有没有 `RotateDestroyHandle: copy rotation` 与 `DestroyResource … still has` 两行，有就按行里的槽与句柄核对。
- 按分配句柄表销毁随运行时资源建出的分配（忘掉句柄之后）只能上板核对：驱动日志出现 `pan_wddm_kmod: runtime resource handle … is released while allocation handle=0x…` 时，内核日志里同一分配句柄要有 `close` 与 `destroy` 两行（"freed in destroy"）、没有 `D3DKMTDestroyAllocation2 failed`，应用进程不崩溃、没有设备移除；进程退出时内核日志的 `destroy_process` 之前没有这块分配的残留。另核对原内核资源对象是否留到设备关闭：同一进程关设备时内核日志里有没有成批的 `close` / `destroy`、`destroy_process` 一行之前的分配计数（`freed … of … created`）是否与建出的块数对上；驱动日志在设备拆除时不应有 `device destroyed with <n> owned allocation(s)`。正常的身份轮换序列（离开、再进独占全屏）里这一行不应出现。
- 轮换测试只测身份纯逻辑，视频缓存事务另有上述纯逻辑用例；真实 gallium 视图重指、设备状态刷新与交换链行为仍由板上探针覆盖。
- 拷贝式回退与 DXGI `_Blt` 共用的拷法（`SubresourceCopyRouteFor`、`CopyClipRect`）由 `d3d10umd_umd_policy` 第 26 节覆盖；实际的拷贝要 gallium 上下文，只能上板。
- 路线测试输入的缓冲标志：`0x20002 / 0xa8`、`0x8 / 0xa0`、`0x2 / 0xa8`、`0x2 / 0x28`，以及缺 `BIND_PRESENT`、缺 `MISC_SHARED` 的反例。
- 交帧回调本身要运行时，只能上板：2.6 档下看 dwm 日志的 `path=shared_present_cb` 与 `PresentCb(comp) ok` 行，以及任务栏与窗口是否上屏。

## 探针

| 组 | 判据 |
|---|---|
| `-rotate` 的 `rot_rtv` | 持久 RTV 在六次身份轮换后都写当前后备缓冲；每帧清第 k 色并在 `Present(0, 0)` 前读中心四像素 |
| `-rotate` 的 `rot_uav` | 持久 UAV 的同样六帧判据；建链不支持 `DXGI_USAGE_UNORDERED_ACCESS` 时记录带 HRESULT 的 `SKIP` |
| `-rotate` 的 `rot_vp_out` | 持久 VP 输出视图把第 k 帧 NV12 画到交换链与普通 BGRA 参照纹理，两边中心四像素逐字节相同 |
| `-dcomp` 的 `dcomp_composition` | `CreateSwapChainForComposition` 加 DirectComposition 视觉，屏上逐像素核对 |
| `-dcomp` 的 `dcomp_hwnd_flip` | 窗口交换链 `FLIP_SEQUENTIAL`，屏上逐像素核对 |
| `-dcomp` 的 `dcomp_hwnd_blt` | 窗口交换链 `DISCARD`，屏上逐像素核对 |
| `-window` 的 `win_flip_seq`、`win_flip_disc` | 每帧 `Present` 返回成功，最后一帧按 dwm 合成后的屏幕像素核对三角与底色 |

- `-rotate` 三项各建一条 64×64、`B8G8R8A8_UNORM`、双缓冲、`FLIP_SEQUENTIAL` 的合成交换链，不开窗口、不接 DirectComposition 视觉。每项只在建链后取一次 `GetBuffer(0)`、建一次视图，六帧都复用；每帧在 Present 前用暂存纹理读 `(31,31)`、`(32,31)`、`(31,32)`、`(32,32)`。VP 输入是 64×64 NV12，第 k 帧 Y 为 `16 + 32*k`、U/V 为 128；判据是与同一 VP 画出的 BGRA 参照比较，不手算 YUV 转换。会话 0 无法创建合成交换链时打印带 HRESULT 的 `SKIP`。
- 改前红基线：`rot_rtv` 应通过，`rot_vp_out` 应从第 2 帧起与参照不同。改后 ARM64 三项通过，允许 `rot_uav` 按上述建链能力规则 `SKIP`，汇总必须 `fail=0`。Chrome 播放图样短片时另查每次轮换的详细统计行与大于 0 的视频视图重建计数。
- `-dcomp` 三项各自另开一个 256×256 置顶窗口，`dcomp_composition` 走的就是 Edge 缺省那条路。
- 探针在自建的 BGRA 设备上运行，不经过应用的设备。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.2321 | `-dcomp` 三项通过，`RESULT pass=5 fail=0 fl=10_1`；`-window` 七项通过，其中两项是 flip 模型；dwm 的帧走 Flip 路线、Edge 走合成路线，没有 `PresentCb(comp) FAILED`、`PresentCompose`、`PresentMiss` |
| 2026-10-16 | 0.0.1016.2321 | 放上 `rk_umd_nocomp.txt` 后 `dcomp_composition` 失败、另两项通过（`pass=4 fail=1`），日志是 `path=gdi_readback` 加 `PresentMiss … -> S_OK`；删掉文件后回到 `pass=5`，说明开关改的是路线 |
| 2026-11-25 | 30.0.1125.1350 | 单屏（只有 Linkr 一条路径活动）下满足：`wsicaps -seg D`、`-seg S`、`-seg Dq`、`-seg Dn` 都 `RESULT done`，`0x887a0005` 0 次，`D` 的 `win frame 0 Present1 hr=0x00000000`，被运行时拒绝的 `Present1` 仍为 `0x887a0001`；内核日志页错误行 0；`device removed reason=0x00000000`。回归 `vkcompute` exit=0，内核日志 E 行 0、故障 0。复制模式下的一遍未运行（要切拓扑，待预约） |

- 第二行说明开关确实改的是路线，不是别的东西。
