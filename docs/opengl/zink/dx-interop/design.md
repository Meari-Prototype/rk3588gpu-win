# D3D 互操作的设计

本文件写 D3D 互操作设备怎样核对、资源怎样分到三条路线、两侧怎样同步、对 zink 做了哪两处改动，以及已知限制与设计选择。职责与代码位置见 [README.md](README.md)。

## 一次注册的完整流程

1. 核对调用：当前线程有 GL 上下文、互操作设备句柄认得、资源指针非空、GL 名字非 0、GL 类型在对应表里、访问方式是三个取值之一。
2. 取 D3D 资源的描述：D3D11 与 D3D10 按二维、一维、三维、缓冲的次序 `QueryInterface`；D3D9Ex 按表面、纹理、立方体纹理、体积纹理、顶点缓冲、索引缓冲的次序。
3. 判定路线：`stw_dxinterop_classify` 按固定次序给出拒绝原因或路线，见[三条路的判定次序](#三条路的判定次序)。
4. 按路线准备资源：零拷贝取原资源的句柄，副本建副本并取副本的句柄，暂存在 GL 名字上建 GL 自己的存储。
5. 导入：零拷贝与副本路线经 zink 的内存对象接口把句柄导入成 pipe 资源。
6. 绑定：按 GL 类型绑到纹理名、渲染缓冲名或缓冲名。纹理按 `st_cb_eglimage.c` 的做法设为不变存储，渲染缓冲按 `st_egl_image_target_renderbuffer_storage` 的做法建表面，缓冲按 `bufferobj.c` 的存储路径记下资源与字节数。
7. 记账：对象挂到设备的链表上，对 D3D 资源 `AddRef`，写一行注册日志。

任何一步失败都不留下半个对象：绑定时失败只回退本函数已绑定的面；导入失败时放掉内存对象与副本。

## 设备与适配器的核对

- `wglDXOpenDeviceNV` 对 `ID3D10Device`、`ID3D11Device`、`IDirect3DDevice9Ex` 各 `QueryInterface` 一次，按这个次序取第一个回答成功的（`stw_dxinterop_rules.h` 的 `stw_dxinterop_api_pick`）。三者的资源类型不同，设备所属的 D3D 版本决定后面按哪套描述结构取资源、走哪条同步路线。
- `ID3D10Device` 排在 `ID3D11Device` 之前：D3D10 与 D3D10.1 设备由 D3D11 运行时实现，对两个接口都回答成功；D3D11 设备对 `ID3D10Device` 回答 `E_NOINTERFACE`（`0x80004002`）。两者均为电脑上实测（硬件设备与 WARP 相同）。先认 `ID3D11Device` 时，D3D10 设备被当成 D3D11 设备，锁定时走 D3D11 的共享栅栏，`ID3D11DeviceContext4::Signal` 返回 `0x887A0001`（`DXGI_ERROR_INVALID_CALL`）。
- 只得到 `IDirect3DDevice9` 时返回 `ERROR_NOT_SUPPORTED`。WDDM 上可共享的 D3D9 资源必须由 D3D9Ex 设备创建，非 Ex 设备上的资源无法按全局句柄打开。
- 适配器 LUID 取自设备本身，不取自应用给的适配器：D3D11 与 D3D10 先 `QueryInterface` 到 `IDXGIDevice`，再 `GetAdapter`、`GetDesc`；D3D9Ex 从创建设备时的适配器序号经 `IDirect3D9Ex::GetAdapterLUID` 取。
- GL 屏的 LUID 由 `pipe_screen::get_device_luid` 交出。两个 LUID 逐字节相同时接受，不同或 GL 屏不报 LUID 时返回 `ERROR_NOT_SUPPORTED`。当设备在另一块适配器上时，GL 一侧的 Vulkan 设备看不到那块适配器的资源，导入也无法成功，因此在入口就拒绝。
- 设备与对象都是本前端分配的结构：设备的魔数是 `'DXID'`，对象的魔数是 `'DXIO'`。对象句柄就是 `stw_dxinterop_object` 的指针，结构头之后追加路线的字段；两者地址相同，转换不改变指针值。无效指针按规范属未定义行为，前端只按魔数与链表核对，不做额外防护。

## 三条路的判定次序

判定由 `stw_dxinterop_rules.h` 的纯函数完成，次序固定。同一份资源在不同版本里因此总落在同一条路线上，日志里的 `path=` 与探针打印的期望路线可以逐项对照。

次序的理由：先拒绝不合要求的资源，后面的路线不为不合规的输入建资源；零拷贝不复制，放在副本之前；副本只需一次 GPU 复制，放在暂存之前；暂存要在 CPU 上移动整份资源，放在最后。判定由前到后取第一项成立的。

### 第 1 步：拒绝不合要求的资源

| 判定项 | 拒绝时的错误码 |
|---|---|
| 访问方式不是 `WGL_ACCESS_READ_ONLY_NV`、`WGL_ACCESS_READ_WRITE_NV`、`WGL_ACCESS_WRITE_DISCARD_NV` 之一 | `ERROR_INVALID_DATA` |
| GL 类型与资源类型不在 `wgl.objtypes` 的同一行上 | `ERROR_INVALID_DATA` |
| 资源不是这台设备所属的 D3D 版本建的 | `ERROR_INVALID_DATA` |
| GL 目标与级数、层数、立方体位不一致（例如带 mip 的纹理注册为渲染缓冲） | `ERROR_INVALID_DATA` |
| 资源的维度取不到（`D3D11_RESOURCE_DIMENSION_UNKNOWN`） | `ERROR_OPEN_FAILED` |
| 格式没有对应的 `pipe_format` | `ERROR_OPEN_FAILED` |
| 采样数大于 1 | `ERROR_OPEN_FAILED` |
| D3D11 或 D3D10 的 `Usage` 不是 `D3D11_USAGE_DEFAULT` | `ERROR_OPEN_FAILED` |
| D3D9 的 `Pool` 不是 `D3DPOOL_DEFAULT` | `ERROR_OPEN_FAILED` |
| D3D9 的表面、纹理或立方体纹理可锁定 | `ERROR_OPEN_FAILED` |
| 三条路线都不适用 | `ERROR_OPEN_FAILED` |

- 类型对应表逐行照规范的两张 `wgl.objtypes` 表：`WGL_NV_DX_interop` 的 9 行，`WGL_NV_DX_interop2` 追加的 18 行。
- 格式表照 D3D 用户态驱动的 `FormatTranslate` 抄写，同一个 `DXGI_FORMAT` 落同一个 `pipe_format`；TYPELESS 族按有类型视图处理。判定头不能包含 mesa 的 util 头，格式值按 `enum pipe_format` 的原值写在头里，入口所在文件用 `static_assert` 逐个对齐，抄错时正式构建失败。
- 采样数在判定阶段就拒绝：副本路线整份复制，多重采样的资源要先解析才能复制，因此整族拒绝。
- D3D9 的可锁定一项：规范只对 `IDirect3DSurface9` 写这一项，纹理与立方体纹理的各个面按表面看，同样判。体积纹理与缓冲没有这一项，暂存路线反而要求它们锁得住，由暂存计划另判。

### 第 2 步：零拷贝

- D3D11 与 D3D10 的二维纹理带 `SHARED_NTHANDLE` 时取 NT 句柄：`IDXGIResource1::CreateSharedHandle`，访问权限给读与写。
- 带 `SHARED` 时取全局句柄：`IDXGIResource::GetSharedHandle`。D3D10 的头里没有 `SHARED_NTHANDLE`，D3D10 的共享纹理只用这一支。
- D3D9Ex 的全局句柄只能在建资源时经 `pSharedHandle` 取得。应用先用 `wglDXSetResourceShareHandleNV` 把资源与句柄交给前端，共享句柄表以 `QueryInterface(IID_IUnknown)` 得到的规范指针为键，因此同一资源换一个接口指针交来也能查到。
- 句柄交给 zink 时按 `winsys_handle.h` 的类型区分：NT 句柄是 `WINSYS_HANDLE_TYPE_D3D11_TEXTURE`，全局句柄是 `WINSYS_HANDLE_TYPE_D3D11_TEXTURE_KMT`。zink 导入前向驱动查 `VK_EXTERNAL_MEMORY_FEATURE_IMPORTABLE_BIT`，不可导入时写原因返回。
- 所有权：NT 句柄由前端取，导入方复制自己的一份后关掉前端这一份；全局句柄是 32 位值，不持引用，不能 `CloseHandle`，也不能 `DuplicateHandle`。
- 带共享标志的资源导入失败时不退回副本或暂存：这条路线本来就该成功，失败说明驱动或格式有缺口，退回会把缺口藏起来。拒绝行走 `ERROR_OPEN_FAILED`，并指向驱动的 `zink: cannot import ...` 行。

### 第 3 步：副本

- 副本建在同一台 D3D 设备上，描述与原资源相同：宽高、格式、级数、层数、采样数 1。D3D11 的副本带 `SHARED | SHARED_NTHANDLE` 取 NT 句柄；D3D10 只带 `SHARED` 取全局句柄；D3D9Ex 的副本在建资源时把 `pSharedHandle` 交给 `CreateRenderTarget` 或 `CreateTexture`。
- 绑定只留 `SHADER_RESOURCE`，格式能作渲染目标时加 `RENDER_TARGET`。压缩格式、三通道 32 位、A8、R1、共享指数与两通道打包格式只留采样绑定。
- 立方体纹理的副本不带 `TEXTURECUBE`，按 `6 × 层数` 的二维数组建；复制时对每级每层用 `CopySubresourceRegion` 各复制一次。这样副本的每个面都能按普通二维资源导入，GL 一侧再按立方体目标绑定。
- 其余 D3D11 与 D3D10 的二维纹理用 `CopyResource` 整份复制，因为两侧描述完全相同。
- D3D9Ex 的副本是渲染目标表面或渲染目标纹理，逐级用 `StretchRect(D3DTEXF_NONE)` 复制。表面组合在注册阶段按允许表判过，不等到锁定。
- 副本按零拷贝路线导入并绑到应用的名字：GL 只看到副本，原资源由应用在解锁期间使用，锁定期间的内容由副本承载。
- 复制方向按访问方式：锁定时除 `WRITE_DISCARD` 外先把原资源复制到副本；解锁时除 `READ_ONLY` 外把副本复制回原资源。

### 第 4 步：暂存

- 适用对象：D3D11 与 D3D10 的缓冲、一维纹理、三维纹理，以及 D3D9Ex 的顶点缓冲、索引缓冲与体积纹理。这些资源没有可交的共享句柄，副本也无从建起。
- 注册时在 GL 名字上建 GL 自己的存储：纹理按 D3D 的格式、尺寸、级数与层数建，缓冲按字节建，绑定标志覆盖应用可能绑的各个目标。名字上已有的存储不能换，已有不变存储的名字拒绝。
- D3D11 与 D3D10 另建两份 `USAGE_STAGING` 资源，读一份、写一份，首次用到时建，之后按对象复用。锁定时把原资源 `CopyResource` 到读暂存，`Map` 读出后写进 GL 存储；解锁时等 GL 完成，读回 GL 存储，写进写暂存，再 `CopyResource` 回原资源。
- D3D9Ex 没有暂存资源，直接 `Lock` 或 `LockBox` 原资源。注册阶段已判过它锁得住；锁不住的资源在注册时拒绝，日志写出建资源时的 `Usage` 与 `Pool`。
- 暂存路线的每次锁定与解锁都在 CPU 上移动整份资源，自己等 GL 完成，不依赖同步路线选的是栅栏还是事件查询。代价见[已知限制](#已知限制)。

### 被否决的做法：只收可共享资源

OpenCL 的 D3D11 共享只收按共享标志建的资源，其余对象一律拒绝。D3D 互操作没有采用这一做法：D3D 程序多数按普通资源建纹理与缓冲，只收共享资源会让大部分程序看到一个"扩展在、注册全失败"的接口。规范也没有要求资源必须带共享标志，`wgl.objtypes` 与 `wgl.restrictions` 只限定类型、用法与池。因此这里按资源形状选路线，副本与暂存两条路线专门补上不可共享的资源。

## GL 名字的处置

注册时把资源接到应用给的 GL 名字上，注销时从名字上解下。名字有三种状态，由 `stw_dxinterop_rules.h` 的 `stw_dxinterop_name_state_of` 判定：

| 状态 | 怎样认出 | 注册时 | 注销时 |
|---|---|---|---|
| 不存在 | 名字表里查不到 | 核心档拒绝（`ERROR_INVALID_DATA`，原因 `the name was not generated by glGen*`）；兼容档新建对象 | 不动 |
| 占位 | 查到的条目 `Name` 与键不同 | 新建对象，写回名字表 | 不动 |
| 真对象 | 查到的条目 `Name` 等于键 | 用这个对象 | 对象的存储仍是本次注册接上的资源时才解除 |

- 占位对象的来历：`glGenBuffers` 与 `glGenRenderbuffers` 只在名字表里放一个所有名字共用的静态占位对象（`bufferobj.c` 的 `DummyBufferObject`、`fbobject.c` 的 `DummyRenderbuffer`），名字第一次绑定时才换成真对象。占位对象是清零的静态结构，`Name` 为 0；真对象的 `Name` 等于它在名字表里的键，`bufferobj.c` 的 `delete_buffers` 按同一条不变式断言。`glGenTextures` 直接建真对象，纹理名没有占位状态。
- 处置照 GL 自己第一次绑定名字的规则（`bufferobj.c` 的 `handle_bind_buffer_gen`、`fbobject.c` 的 `bind_renderbuffer`、`texobj.c` 的 `_mesa_lookup_or_create_texture`）：
  - 缓冲：占位对象交给 `_mesa_handle_bind_buffer_gen` 换成真对象。
  - 渲染缓冲：持名字表的锁查找，占位或不存在（兼容档）时按 `allocate_renderbuffer_locked` 的做法建对象（`_mesa_init_renderbuffer`）并写回名字表，再按 `st_egl_image_target_renderbuffer_storage` 的做法接表面。换存储之前先 `FLUSH_VERTICES`，与 `glEGLImageTargetRenderbufferStorageOES` 相同。
  - 纹理：名字与目标先判，拒绝时写出原因，不在应用的上下文里留下 GL 错误；之后交 `_mesa_lookup_or_create_texture`。
- 不能往占位对象里写字段：它被所有未绑定的名字共用，写进去的格式与表面对名字表里的其他占位名字同样可见；名字表里也仍是占位对象，`glFramebufferRenderbuffer` 按"名字没有对象"报 `GL_INVALID_OPERATION`（`non-existent renderbuffer`）。
- 名字上已有存储时拒绝（原因 `the name already has storage`）：纹理是不变存储，缓冲是已有数据存储或不变存储。渲染缓冲没有不变存储的概念，已有存储按 `glEGLImageTargetRenderbufferStorageOES` 的做法换掉。
- 注销只解除本次注册接上的存储：纹理的 `pt`、渲染缓冲的 `texture`、缓冲的 `buffer` 仍是对象记下的资源时才解除（`stw_dxinterop_name_unbind`）。应用可以在注销之前删除名字，名字随后可能被 `glGen*` 重新发出、接上别的存储；这时解除会清掉另一个对象的内容。
- 拒绝行写出 GL 类型、名字、档（`profile=core` 或 `compat`）与原因。
- 缓冲接上资源后标为不变存储，`StorageFlags` 给 `GL_DYNAMIC_STORAGE_BIT | GL_MAP_READ_BIT | GL_MAP_WRITE_BIT`：`bufferobj.c` 对不变存储的缓冲，`glBufferSubData` 要求 `GL_DYNAMIC_STORAGE_BIT`，`glMapBufferRange` 的读写要求对应的映射位。三位都给时应用经 GL 读写缓冲的方式与可变存储相同，只有 `glBufferData` 换存储被拒。

## 导入资源的绑定

- 导入的 pipe 资源的 `bind` 按 D3D 资源的用途给（`stw_dxinterop_rules.h` 的 `stw_dxinterop_import_bind_flags`）：D3D11 与 D3D10 原样取 `BindFlags`；D3D9 的描述没有 `BindFlags`，按 `Usage` 换算，`D3DUSAGE_RENDERTARGET` 给渲染目标，`D3DUSAGE_DEPTHSTENCIL` 给深度模板，纹理、立方体纹理与体积纹理另给采样。
- 再按 GL 目标补用途（`stw_dxinterop_rules.h` 的 `stw_dxinterop_gl_bind_flags`）：注册为 GL 纹理的一律加采样，D3D9 的渲染目标表面注册为 `GL_TEXTURE_2D` 或 `GL_TEXTURE_RECTANGLE` 时得到渲染目标加采样，与副本路线的副本相同；注册为渲染缓冲的一律加渲染目标；缓冲不补，什么用途都没有时给采样。
- 渲染目标位必须给对：GL 把纹理挂到帧缓冲对象上时，`st_atom_framebuffer.c` 的 `st_update_framebuffer_state` 断言颜色附件的资源带 `PIPE_BIND_RENDER_TARGET`（`assert(!framebuffer.cbufs[i].texture || framebuffer.cbufs[i].texture->bind & PIPE_BIND_RENDER_TARGET)`），构建打开断言时进程中止。

## 两条同步路线

每台互操作设备在第一次锁定时选定一条路线，此后不再改变；选定时写一行 `device ... sync path ...`。选路由两个条件决定：D3D 一侧建成了可共享的栅栏，GL 一侧把它导入成时间线信号量。缺任一条就退到事件查询。

### 共享栅栏

- 前提：D3D11 设备能 `QueryInterface` 到 `ID3D11Device5`，立即上下文能到 `ID3D11DeviceContext4`，`CreateFence(0, D3D11_FENCE_FLAG_SHARED)` 与 `CreateSharedHandle` 成功。
- GL 一侧要求屏报 `timeline_semaphore_import`：zink 建屏时按 `D3D12_FENCE_BIT` 与时间线信号量类型查过一次可导入性，把结果写进屏能力。
- 一个栅栏，两侧交替推点，点值单调增加。锁定时 D3D 立即上下文 `Signal(点 v)` 再 `Flush`，GL 在队列里等 `v`；解锁时 GL 在队列末尾推点 `v'`（`fence_server_signal` 返回前同步提交），D3D 立即上下文 `Wait(v')` 再 `Flush`。两侧都在 GPU 上等，不阻塞 CPU。
- 点值不回绕：最后一个可用的点是 `UINT64_MAX - 1`，再取点就按失败拒绝。`UINT64_MAX` 是设备丢失时栅栏的完成值，不能用作等待或信号的点。
- 解锁方向 D3D 的 `Wait` 失败时，GL 的点已经推上去，对象仍算锁定；应用可以再解锁一次，下一次的点更大，顺序不变。

### 事件查询

- 其余设备只有这一条路：取不到 `ID3D11Device5` 的 D3D11 设备、D3D10 设备（D3D10 没有 `Device5` 接口），以及 D3D9Ex。
- 锁定时 D3D 一侧 `Flush`，插一个事件查询，CPU 轮询 `GetData` 到完成，此后 GL 才开始写。D3D11 用 `D3D11_QUERY_EVENT`，D3D10 用 `D3D10_QUERY_EVENT`，D3D9Ex 用 `D3DQUERYTYPE_EVENT`。
- 解锁时 GL 一侧 flush 并在 CPU 上等 pipe 栅栏完成，此后 D3D 才接着用。
- 轮询上限 5000 ms。超时按 `ERROR_LOCK_FAILED` 拒绝并写原因：设备丢失或命令停住时不能让调用方无限等下去。
- 这条路排空的是整条 D3D 上下文，每次锁定与解锁各阻塞 CPU 一次，因此只作后备。

## 在应用的 D3D 设备上排的调用

### 调用清单

| 用途 | 调用 |
|---|---|
| 同步 | `ID3D11DeviceContext4::Signal`、`Wait`、`Flush`；事件查询的 `End`、`GetData`；D3D9Ex 的 `Issue`、`GetData` |
| 复制（副本路线） | `CopyResource`、`CopySubresourceRegion`、`StretchRect` |
| 移动（暂存路线） | `CopyResource`、`Map`、`Unmap`；D3D9Ex 的 `Lock`、`LockBox`、`Unlock` |

这些调用都不改管线绑定，应用已绑定的渲染目标、着色器与顶点缓冲在锁定与解锁之后保持原样。

- D3D9Ex 的 `StretchRect` 不能在 `BeginScene` 与 `EndScene` 之间调用。锁定入口检测不到场景状态，因此规范要求应用在锁定之前结束对资源的使用，应用自己负责。
- 复制排在同步的外侧：锁定先复制再推栅栏点，解锁先等栅栏点再复制。这样 D3D 取得资源时内容已就位，GL 写的副本在交出之前已复制回去。
- 暂存路线的 CPU 移动在锁定方向的同步之前、解锁方向的同步之后各做一次，自己等 GL 完成。

### 多线程保护

- 调立即上下文与设备前后 `ID3D11Multithread::Enter` 与 `Leave`（D3D10 用 `ID3D10Multithread`），成对调用。设备没有这一接口时两个调用没有作用，代码路径只有一条。
- 设备没有打开保护时仍然执行，选路时写一行警告。规范要求应用打开，前端无法替应用打开。
- D3D9Ex 没有多线程接口，保护由创建设备时的 `D3DCREATE_MULTITHREADED` 决定。取创建设备的参数发现没有这一位时写一行警告。
- 进程级的表由一把只在查表与建表时持有的临界区保护，持锁期间不跨越 D3D 或 GL 的阻塞调用。同步、副本、暂存三条路线各有一份按设备的状态与临界区，同一设备的两次调用串行，持锁范围互不重叠。

## zink 一侧的改动

zink 原本不认 D3D11 纹理的共享句柄，也不认 D3D 的栅栏。本项目加了两处，两处都只在 `_WIN32` 下生效。另有一处改动在 `zink_fence_server_sync`，在 `_WIN32` 之外也编译：点值非 0 的等待不再按上下文去重，二值信号量的调用方一律传 0，行为不变。除 `zink_fence_server_sync` 外，其他编译路径与 `winsys_handle` 的结构布局与上游逐字节相同。

### 两种 D3D11 纹理句柄

- `winsys_handle.h` 加两个只在 `_WIN32` 下定义的类型：`WINSYS_HANDLE_TYPE_D3D11_TEXTURE`（NT 句柄）与 `WINSYS_HANDLE_TYPE_D3D11_TEXTURE_KMT`（全局共享句柄）。
- `zink_resource.c` 把这两种类型映射到 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT` 与 `_D3D11_TEXTURE_KMT_BIT`，一律带专用分配；导入前用 `vkGetPhysicalDeviceImageFormatProperties2` 查可导入性，不可导入时写出格式、尺寸、级数、层数、句柄类型与 `externalMemoryFeatures`。
- 导入的图像不带 `VK_IMAGE_CREATE_MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED_BIT_EXT`。PanVK 为这个标志按每种采样数另建一张多采样图像，放在同一块内存里、排在单采样图像之后，图像的内存要求因此变大；导入的内存是 D3D 资源原有的分配，放不下这些图像。PanVK 建这些图像时还沿用导入的句柄类型，而 D3D 纹理只收单采样，建图被拒（`vkCreateImage external memory rejected: ... field samples is 0x4`）。上游 zink 对带修饰符的导入图像（DMA-BUF）同样不加这个标志。后果：导入的纹理不能用 `GL_EXT_multisampled_render_to_texture` 的方式按多重采样渲染，与上游对 DMA-BUF 导入图像的限制相同。
- 缓冲没有对应的句柄类型，写原因拒绝。
- 所有权：NT 句柄有两份副本。内存对象在 `zink_memobj_create_from_handle` 时复制一份，到内存对象销毁时才关闭；`allocate_bo` 导入时另复制一份，导入完成后立即关闭。全局句柄原值保存，既不复制也不关闭。这一条与 Vulkan 的规定一致：Win32 句柄导入不转移所有权，全局句柄不转移所有权也不能关闭。

### 时间线栅栏

- `zink_fence.c` 的类型表加 `PIPE_FD_TYPE_TIMELINE_SEMAPHORE_D3D12`，对应 `VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_D3D12_FENCE_BIT`；建信号量时只给这一类型链 `VkSemaphoreTypeCreateInfo{TIMELINE, 0}`，二值信号量的创建参数不变。
- 时间线信号量的等待按点值进本批的等待表，不再按上下文去重：同一信号量在一批里可以等多个点值。二值信号量的调用方一律传 0，仍按原来的分支处理。这一处改动在 `_WIN32` 之外也编译，二值信号量的行为不变。
- `zink_screen.c` 建屏时按时间线信号量类型查一次 `D3D12_FENCE_BIT` 的可导入性，写一行日志，把结果放进屏能力 `timeline_semaphore_import`。D3D11 与 D3D12 的栅栏在内核里是同一种监视栅栏，Vulkan 只有这一种句柄类型。

## 资源生命周期

- 注册成功时：对象 `AddRef` 一次 D3D 资源；副本路线另持原资源与副本的引用；暂存路线持原资源的引用与两份暂存资源；导入的 pipe 资源与内存对象由对象持有；GL 名字另各持一份绑定引用。
- 注销时按固定次序释放：从设备的链表摘下对象；有当前上下文、且名字上仍是本次注册接上的存储时解除 GL 名字上的绑定（纹理回到没有存储的状态，渲染缓冲清空表面，缓冲清空存储，见 [GL 名字的处置](#gl-名字的处置)）；放掉 pipe 资源与内存对象；放掉副本（副本的引用在导入的资源放掉之后才放）；放掉暂存状态；`Release` D3D 资源；释放对象结构。GL 名字本身由应用删除。
- 注销时对象已锁定按规范返回 `ERROR_BUSY`，一个资源也不动。
- 没有当前上下文时注销：解不了 GL 名字上的绑定，前端仍放掉资源并写一行警告。规范不定义这种调用。
- 关设备时还有已注册对象的，按规范属未定义行为；前端逐个注销并写一行警告，对象都注销之后再放同步、副本与暂存状态，最后 `Release` 设备并汇总被抑制的日志计数。

## 已知限制

| 项 | 内容 | 依据 |
|---|---|---|
| 暂存路线在 CPU 上移动 | 每次锁定与解锁各移动整份资源，代价随资源大小线性增长；首次采用这条路时日志写出字节数 | `stw_dxinterop_staging.c` 的 `stw_dxinterop_staging_to_gl` 与 `stw_dxinterop_staging_from_gl` |
| D3D9 的 `StretchRect` 组合限制 | 副本只收渲染目标表面与渲染目标纹理，压缩格式不接受，源是纹理表面时要求 `D3DDEVCAPS2_CAN_STRETCHRECT_FROM_TEXTURES`；其余组合在注册时拒绝 | `[网页: https://learn.microsoft.com/windows/win32/api/d3d9/nf-d3d9-idirect3ddevice9-stretchrect]`；`stw_dxinterop_rules.h` 的 `stw_dxinterop_copy_plan_make` |
| 多重采样与深度模板没有副本 | 采样数大于 1 的资源在判定阶段拒绝；深度模板在副本路线整族拒绝；零拷贝的深度模板依赖驱动导入，D3D 用户态驱动不共享深度模板，导入会失败并写原因 | 规范 `wgl.restrictions`；[共享资源](../../../d3d-umd/resources/shared-resources/design.md) |
| `GL_TEXTURE_2D_MULTISAMPLE` 不在对应表 | 规范示例把 D3D9 的彩色与深度表面注册为 `GL_TEXTURE_2D_MULTISAMPLE`，但 `wgl.objtypes` 表里没有这一行，按 `ERROR_INVALID_DATA` 拒绝；规范自己也建议渲染目标注册为渲染缓冲 | `[参考: ext-src\khr-gl-wgl-dx-interop\WGL_NV_DX_interop.txt:213-231、456-459、522-539]` |
| D3D9 立方体纹理没有副本路线 | 立方体的副本要按六个面各建一个表面才能逐级复制，本版本不做；应用须自己交共享句柄，否则拒绝 | `stw_dxinterop_rules.h` 的 `stw_dxinterop_pick_route` |
| 带 mip 的共享副本依赖驱动接受 | D3D11 的副本同时带 `SHARED` 与 `SHARED_NTHANDLE`。`D3D11_RESOURCE_MISC_SHARED` 的说明只允许不带 mip 的二维纹理，带 mip 的组合取决于驱动；电脑上 NVIDIA 只带 `SHARED_NTHANDLE` 时建纹理返回 `0x80070057`，本项目 D3D 用户态驱动的共享路径也要求带 `SHARED` | `[SDK: um/d3d11.h:1257]`；`stw_dxinterop_rules.h` 的 `stw_dxinterop_copy_plan_make` |
| D3D9Ex 在会话 0 不可用 | 会话 0 里 `Direct3DCreate9Ex` 返回 `0x8876086A`（`D3DERR_NOTAVAILABLE`），D3D9 互操作整组无法运行；探针须在交互式控制台会话运行 | 开发板实测 |

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 设备按 D3D10、D3D11、D3D9Ex 次序识别，只收 D3D9Ex | D3D10 设备对 `ID3D11Device` 也回答成功，D3D11 设备不回答 `ID3D10Device`（电脑上实测），先认 D3D10 才分得开；WDDM 上可共享的 D3D9 资源必须由 D3D9Ex 设备创建 | 先认 `ID3D11Device`；收 `IDirect3DDevice9` 并自行转换 | 电脑上实测；`[参考: ext-src\khr-gl-wgl-dx-interop\WGL_NV_DX_interop.txt:109-124]` |
| 缓冲名与渲染缓冲名先查名字表，占位对象换成新建的真对象 | 与 GL 第一次绑定名字的规则相同；占位对象被所有未绑定的名字共用，不能写入 | 直接把资源写进查到的对象 | `bufferobj.c` 的 `handle_bind_buffer_gen`；`fbobject.c` 的 `bind_renderbuffer` 与 `allocate_renderbuffer_locked` |
| 注销只解除本次注册接上的存储 | 名字可能已被删除并重新发出，解除会清掉另一个对象的内容 | 注销时按名字一律解除 | 无参考 |
| 按适配器 LUID 核对设备与 GL 屏 | GL 屏只在它所属的适配器上创建资源，别的适配器上的资源导入不到 GL | 只按设备指针判断是不是同一台 | `pipe_screen::get_device_luid`；`[推断]` 别的适配器上的资源无法导入 |
| 三条路线的判定次序固定 | 同一份资源总落同一条路线，日志与探针可以逐项对照；次序改变会让版本之间行为漂移 | 按资源是否带共享标志直接决定收或不收 | 无参考 |
| 零拷贝失败不退回副本 | 带共享标志的资源导入失败说明驱动有缺口，退回会把缺口藏起来 | 导入失败时改走副本 | 无参考 |
| 副本建在同一台 D3D 设备上 | 只有同一设备上的两个资源能直接复制，副本也能按零拷贝导入 | 在 GL 一侧按 CPU 复制一份 | `[网页: https://learn.microsoft.com/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-copyresource]` |
| 立方体副本按 `6 × 层数` 的二维数组建 | 副本不带 `TEXTURECUBE`，每个面都能按二维资源导入；逐子资源复制只在立方体上需要 | 每面各建一个表面再分别复制 | 无参考 |
| 缓冲、一维与三维纹理走暂存 | 这些资源没有可交的共享句柄，也没有可整份复制的二维描述 | 拒绝这些资源 | `wgl.objtypes` 与 `wgl.restrictions` 两张表 |
| 同步优先共享栅栏，其余退事件查询 | 栅栏让两侧都在 GPU 上等，CPU 不阻塞；事件查询排空整条上下文，只作后备 | 一律用事件查询 | [D3D11 互操作](../../../compute/opencl-features/d3d11-sharing/design.md#acquire%20与%20release%20的同步) 的同一做法 |
| 点值单调增加、不回绕 | 点值是时间线信号量的比较基准，回绕会让等待立即满足，两侧失去同步 | 到顶后从 0 重来 | `[网页: https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-semaphores-timeline]` |
| 对象句柄用结构指针加魔数 | 不需要额外的整数句柄表，注销与查表都是常数时间；魔数用来认出别的设备或已注销的对象 | 进程级整数句柄表 | `[参考: ext-src\khr-gl-wgl-dx-interop\WGL_NV_DX_interop.txt:199-201]` |
| 调应用的立即上下文前后 Enter 与 Leave | 应用可能在别的线程上同时用这台设备，规范也要求设备打开多线程保护 | 另建一台自己的 D3D 设备 | `[参考: ext-src\khr-gl-wgl-dx-interop\WGL_NV_DX_interop2.txt:77-89]` |
| 同一原因只写第一次拒绝行，每条路线只写第一次注册行 | 开发板测试串行进行，日志不能被同一条重复行占满 | 每次调用都写 | 无参考 |
| 暂存路线的 GL 存储由 GL 驱动建 | 资源与 GL 名字的生命周期一致，绑定方式与零拷贝路线在绑定处没有区别 | 让应用自己建存储 | `st_cb_eglimage.c` 的 `st_bind_egl_image` |
