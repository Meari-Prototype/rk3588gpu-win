# 设备创建的流程与设计

上级：[设备创建与功能等级](README.md)。

## 概述

`Adapter` 只存运行时的身份与两个开关的答案，屏不在这里建。每个 `Device` 自己建一块 panfrost 屏、一个 gallium 上下文与一个 CSO 上下文，并在同一个对象上持有设备回调表副本、运行时句柄与函数表。功能等级与回退开关的判定集中成纯函数，系统侧读值的代码在 `X3Smoke.cpp`。

## D3D-LOAD-DEV-ADP 适配器打开与 DDI 上报

### 触发条件

当运行时装载驱动 DLL 后调 `OpenAdapter10` 或 `OpenAdapter10_2` 时。

### 流程

1. 两个入口都先过拒绝名单门，在名单里返回 `E_FAIL`（`Adapter.cpp` 的 `OpenAdapter10`、`OpenAdapter10_2`）。
2. 读回退开关，把答案记在适配器的 `fl101` 上（`Adapter.cpp` 的 `OpenAdapterCommon`；`State.h` 的 `Adapter`）。
3. `OpenAdapter10` 按 `Interface` 判收不收；`OpenAdapter10_2` 按 MSDN 忽略 `Interface`，只填 1.1 表里的两个函数（`GetSupportedVersions`、`GetCaps`）。
4. 适配器只存运行时的身份：适配器句柄、适配器回调表副本、`fl101`。屏不在这里建。
5. `GetSupportedVersions` 先看调用方给的槽位够不够，不够返回 `E_OUTOFMEMORY`，够就返回条数与版本值。
6. `GetCaps` 先把出参清零，处理 `D3D11DDICAPS_3DPIPELINESUPPORT`（类型 130）与 11.1 新增的能力类型，其余类型返回全 0 与 `S_OK`。
7. 最后一个适配器关闭时注销分配日志（`Adapter.cpp` 的 `CloseAdapter`）。

## D3D-LOAD-DEV-CRE 建设备与建屏

### 触发条件

当运行时在已打开的适配器上调 `CalcPrivateDeviceSize` 与 `CreateDevice` 时。

### 流程

1. `CalcPrivateDeviceSize` 返回 `sizeof(Device)`。
2. `CreateDevice` 按 `Interface` 判收不收：10.1 的 3 项只在本适配器报过 10.1 时收；11.0 / 11.1 的 3 项另要 D3D11.1 开关开着（见 [D3D11.1 接口](../d3d11-1/README.md)）；WDDM 1.3 一项还要接口档开关 `RK_UMD_DDI` 的上限不低于 `13`（见 [WDDM 1.3 接口表](../../../d3d11/optional/ddi-1-3/README.md)）；WDDM 2.0 / 2.1 / 2.2 / 2.6 各一项还要上限分别不低于 `20` / `21` / `22` / `26`，且核心层回调带 `pfnSetErrorCb`（见 [WDDM 2.x 接口表](../../../d3d11/optional/ddi-2-x/README.md)）。
3. 驱动先初始化设备锁，再置 `Device::fl101`，拷一份设备回调表，建屏（`Device.cpp` 的 `CreateDevice`）。之后建屏失败、整套功能等级核对不过或无法创建 gallium 上下文时，`CreateDevice` 返回失败；设备没有建成，运行时不调 `DestroyDevice`，因此这几个失败出口先拆已建的屏、删除设备锁，再返回。
4. 驱动建 gallium 上下文、CSO 上下文与一对空着色器。CSO 上下文或任一空着色器建不出时回 `E_OUTOFMEMORY`（与 gallium 上下文失败同一码，MSDN 列它为 `CreateDevice` 的合法返回值），原因行写是哪一项失败与两者的取值；空着色器这一条在绑上去之前判，按建的逆序拆到锁：已建的空着色器经 `pipe->delete_vs_state` / `pipe->delete_fs_state`，再 `cso_destroy_context`、`pipe->destroy`、拆屏、`pDevice->lock.Fini()`。
5. 驱动建一块 4 KiB 全零顶点缓冲，把未绑的顶点缓冲槽都指向它。
6. 驱动记下屏的能力与运行时回调，填 D3D10 函数表；10.1 设备再换掉签名不同的 5 项、补 2 项；11.x 设备填 11.1 表；WDDM 1.3 设备先按 11.1 填前 155 项，再覆盖两个换签名的槽并补 9 个新槽（`DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm1_3`）。
7. 驱动填 DXGI 基表。运行时给的是 1.1 表时多填 `pfnResolveSharedResource`；11.x 接口按 [D3D11.1 接口的设计](../d3d11-1/design.md)填到 1.2 或 1.3。
8. 硬件屏返回 `S_OK`，软件屏返回 `DXGI_STATUS_NO_REDIRECTION`。
9. 运行时建第一个状态对象或资源。10.1 设备在这里记一行"运行时认下了"。
10. `DestroyDevice` 按反序拆：先冲一次（设备未丢失时），再解流输出目标；销毁 CSO 上下文（它清掉屏报的每个阶段的采样器、采样视图、着色器缓冲、着色器图像与常量缓冲）；再解空着色器、帧缓冲、顶点缓冲；屏不报的几何、外壳与域阶段由本驱动按 CSO 的同一条件补清采样视图与常量缓冲（运行时在这些阶段绑的对象仍交给了 pipe，`pipe->destroy` 不放它们的引用）；然后销毁 pipe，最后拆屏。

### 子对象入口

视频函数表不占 `CreateDevice` 的函数表槽：运行时在 `D3D10DDIARG_CREATEDEVICE` 里给一个 `ppfnRetrieveSubObject` 指针槽，驱动建设备时把子对象入口的地址写进这个槽，运行时之后按子对象号经它取各版视频函数表（表与入口的行为见[函数表与子对象入口的设计](../../../video/d3d11-video/caps/design.md)）。

- 条件：panfrost 屏（`screen_cookie` 非空）且 `Interface` 不低于 `D3D11_1_DDI_INTERFACE_VERSION`。10.x 与 11.0 接口、软件屏都不写这个槽——运行时维持"驱动不支持 D3D11 视频"的现状，软件屏行为一字不变。
- 动作：先建 `VideoDevice`（只记适配器、屏与本次的 pipe 上下文，不建视频上下文；视频上下文在第一次建解码器时才经 kmod 传输表建），建成才写 `*ppfnRetrieveSubObject = VideoRetrieveSubObject` 并记一行（接口值、号集 2/3/5/6/7）。
- `VideoDevice` 建不起（内存不够）时不写槽，运行时看到无视频接口；原因行由 `CreateVideoDevice` 写，设备仍然建成。
- 拆：`DestroyDevice` 在冲 3D 与拆 pipe 之前释放 `VideoDevice`（后续的视频对象收尾挂在同一处，先于 pipe 销毁）。
- 判据行：每个子对象号第一次被要时，入口写一行 `video: RetrieveSubObject id=<n> table=<版本> entries=<项数>`；dwm 等进程的日志里出现这一行即证明运行时走的是本驱动的视频接口。

### 并发与加锁

- 适配器计数用互锁加减。`OpenAdapter` 与 `CloseAdapter` 可能来自不同线程（`Adapter.cpp` 的 `OpenAdapterCommon`、`CloseAdapter`）。
- `Adapter::fl101` 在打开适配器时写一次，之后只读，不加锁。
- 回退开关注册表一路的结果（`Adapter::fl100_registry`、`fl100_registry_why`、`fl100_reread_done`）存在适配器上，不是进程级的值：几个线程同时打开不同的适配器时互不覆盖。打开适配器时写入，`GetSupportedVersions` 在打开时收到 `D3DDDIERR_INVALIDHANDLE` 时重读一次（每个适配器一次）。D3D11 运行时把内核的 `STATUS_OBJECT_NAME_NOT_FOUND`（值不存在）与 `STATUS_INVALID_HANDLE` 等失败都换成这个码，打开期间分不出是哪一种，日志写 `not read`；重读仍是它时写 `not set`，见[半虚拟化 D3D › 为什么读两次](../../../virtualization/umd-guest/d3d/design.md#为什么读两次)。开关链（`X3Smoke.h` 的 `d3d10umd_fl101_enabled`、`d3d10umd_d3d11_enabled`、`d3d10umd_fl11_enabled`、`d3d10umd_flcheck_precheck_highest`）经参数收这个结果。
- 识别半虚拟化适配器用的三个 gdi32 导出（`Adapter.cpp` 的 `AdapterPvKmtResolve`）由 `InitOnceExecuteOnce` 每进程取一次；后到的线程等第一个线程取完，再读同一份结果。
- 半虚拟化的结果（`d3d10umd_adapter_pv`）是这个 Windows 实例的属性，仍按进程记一个值，读写都用互锁操作。
- 进程内退路用一个进程级标志，用互锁置位（`X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected`）。
- 设备本身不加锁。运行时会不会在同一设备上并发调用，未查到；驱动按不并发来写（`[推断]`）。

## D3D-LOAD-DEV-FL 功能等级与回退开关

### 触发条件

当 `OpenAdapter` 读开关、`GetCaps` 回答类型 130、`CreateDevice` 接收接口时。

### 流程

1. 四处回退开关（环境变量 `RK_UMD_FL100`、适配器键的 `REG_DWORD`、固定路径文件、DLL 同目录文件）任一命中就只上报 10.0；次序是环境变量、适配器键、旧文件、DLL。
2. `SupportedDDIVersions` 按回退开关、D3D11.1 开关与接口档算版本表：回退时 3 项，D3D11.1 关闭时 6 项，接口档关闭（`111` 或两处关闭文件命中）时 7 项，缺省 26 时报 12 项。
3. `PipelineSupportCaps` 按回退开关与报告的最高档算类型 130 的值：回退时 0，最高档 10_x 时 `0x3`，11_0 时 `0x7`，11_1 时 `0xf`。最高档是 min(11_1, 两个关闭开关的上限, 预核结论)，判定是 `FlLimitCheck.h` 的 `ModeFor` 与 `HighestReportedFor`。
4. 两个关闭开关各三处、测试开关一处（见[功能等级上报](../../../d3d11/feature-level/reporting/README.md#档位缺省关闭开关与测试开关)）。这些开关、D3D11.1 接口开关、接口档、预核与屏种类在打开适配器时由 `Adapter.cpp` 的 `AdapterDecideLevels` 读一次，结论存进适配器（`GetSupportedVersions` 重读注册表之后再算一次）；`GetSupportedVersions`、`GetCaps` 与 `CreateDevice` 都只读这份结论。改环境变量或建删开关文件后重开适配器生效。`CreateDevice` 把屏种类与接口档记进设备（`Device::screen_kind`、`Device::ddi_limit`）；是不是 panfrost 屏看 `screen_cookie`，pan10 仿真看 `screen_kind`。
5. 运行时拒过一次 10.1 设备后，`d3d10umd_fl101_note_rejected` 置进程级标志，本进程后续打开适配器只报 10.0。
6. 回退开关只在打开适配器时读一次；已在用适配器的进程要重开才生效。

## 数据结构与归属

| 对象 | 存什么 | 归谁释放 | 代码 |
|---|---|---|---|
| `Adapter` | 适配器句柄、适配器回调表副本、`fl101` | `CloseAdapter` 直接释放 | `Adapter.cpp` 的 `CloseAdapter`；`State.h` 的 `Adapter` |
| `Device` | 屏与 cookie、pipe、CSO、空着色器、全零顶点缓冲、设备回调表副本、运行时句柄、`fl101`、`created_objects` | `DestroyDevice` | `State.h` 的 `Device` |
| `VideoDevice`（`Device::video`） | 适配器、屏与 pipe 上下文的指针；panfrost 屏且接口 11.1 及以上才有，软件屏恒为 NULL | `DestroyDevice` 调 `DestroyVideoDevice` | `Video.h`、`VideoFuncs.cpp` |
| panfrost 屏的 cookie | 回调传输上下文、driconf 的选项描述与缓存 | `d3d10_panfrost_destroy_device_screen` | `d3d10_panfrost.c` |

- cookie 非空表示 panfrost 屏，为空表示软件屏。前端只透传，按 cookie 选拆屏路径（`d3d10_gdi.c` 的 `d3d10_destroy_device_screen`）。
- 屏的拆解顺序固定：屏（内含 kmod 设备的销毁）→ 回调传输上下文 → driconf 两份 → cookie。回调传输上下文必须晚于 kmod 设备释放。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 每个 D3D 设备一个 panfrost 屏 | 同进程多设备各建各的，设备销毁不影响别的设备 | 打开适配器时建一个屏共用 | 维护者决定 |
| 缺省报 10_0～11_1，按预核与关闭开关降档 | 缺口补齐后让应用用到 11_1；预核不过时自动降档，两个关闭开关留作恢复 | 只报 10_1（第一段）；无条件报 11_1 | `UmdPolicy.h` 的 `SupportedDDIVersions`、`FlLevelCapFor`；`FlLimitCheck.h` 的 `HighestReportedFor` |
| 缺省模式下整套核对不过就拒建设备 | 有缺口时让运行时看到失败而不是建出功能不全的设备；测试开关兜住测试路径 | 缺省模式也照建，只写日志 | `FlLimitCheck.h` 的 `BuildVerdictFor`；`Device.cpp` 的 `CreateDevice` |
| 开关分环境变量、固定路径文件、DLL 同目录文件三处 | dwm 由 winlogon 启动，无法获得调用方设的环境变量 | 只认环境变量 | `X3Smoke.cpp` 的 `x3_fl100_switch`、`d3d10umd_fllevel_cap` |
| 回退开关每次打开适配器读一次 | 换开关后重开进程或重启设备就生效 | 进程内缓存到第一次 | `X3Smoke.cpp` 的 `d3d10umd_fl101_enabled` |
| 运行时拒过一次 10.1 设备后，本进程只报 10.0 | dwm 会关掉适配器重开，第二次落到 10.0，不再崩溃循环 | 每次重开都再试 10.1 | `X3Smoke.cpp` 的 `d3d10umd_fl101_note_rejected` |
| panfrost 建屏失败不回落软件屏 | 要能看见 KMD 级失败，回落会把失败藏起来 | 建屏失败就用 softpipe | `d3d10_gdi.c` 的 `d3d10_create_device_screen` |
| 回调表一律存副本 | 运行时的表活多久文档没写 | 存运行时给的指针 | `Adapter.cpp` 的 `OpenAdapterCommon`；`Device.cpp` 的 `CreateDevice` |
| 未绑的顶点缓冲槽指向全零缓冲 | panfrost 不报 `user_vertex_buffers`，会把 user 指针当资源解引用 | 上游的静态 user 指针 | `Device.cpp` 的 `CreateDevice` |
