# D3D 互操作的接口与日志

本文件逐项写 8 个入口的返回值与错误码、拒绝日志的格式、探针 `-dxi` 与 `-dxi9` 的输出行。原理与判定次序见 [design.md](design.md)。

## 入口

8 个入口都经 `wglGetProcAddress` 取得，不在 DLL 的导出表里。访问方式取三个值：

| 常量 | 值 | 含义 |
|---|---|---|
| `WGL_ACCESS_READ_ONLY_NV` | `0x0000` | GL 只读；解锁时不复制回原资源 |
| `WGL_ACCESS_READ_WRITE_NV` | `0x0001` | GL 读写；两个方向都复制 |
| `WGL_ACCESS_WRITE_DISCARD_NV` | `0x0002` | 原内容可丢弃；锁定时不复制到副本或暂存 |

规范未定义的调用（`NULL` 指针、无效设备或对象句柄）由前端按各入口的表格拒绝，并写一行原因；无效指针仍不做额外防护。

### wglDXOpenDeviceNV

```
HANDLE wglDXOpenDeviceNV(void *dxDevice);
```

- 成功返回互操作设备句柄；句柄是本前端分配的结构指针，只能交给本组入口。
- 设备按 `ID3D10Device`、`ID3D11Device`、`IDirect3DDevice9Ex` 的次序识别：D3D10 设备对 `ID3D11Device` 也回答成功，D3D11 设备不回答 `ID3D10Device`。
- 设备的适配器 LUID 与 GL 屏的 LUID 必须相同。

| 结果 | 条件 |
|---|---|
| `NULL`，`ERROR_INVALID_HANDLE` | `dxDevice` 为 `NULL` |
| `NULL`，`ERROR_NOT_SUPPORTED` | 设备的类型不是三种之一；只有 `IDirect3DDevice9`；GL 屏不报 LUID；LUID 不同 |
| `NULL`，`ERROR_OPEN_FAILED` | 取设备的适配器 LUID 失败（`GetAdapter`、`GetDesc`、`GetCreationParameters`、`GetAdapterLUID` 之一失败） |
| `NULL`，`ERROR_NOT_ENOUGH_MEMORY` | 分配设备结构失败 |

### wglDXCloseDeviceNV

```
BOOL wglDXCloseDeviceNV(HANDLE hDevice);
```

- 成功返回 `TRUE`。还有已注册对象时逐个注销并写一行警告；规范没有定义这种调用的结果。
- `hDevice` 不是已登记的互操作设备时返回 `FALSE`，`GetLastError` 为 `ERROR_INVALID_DATA`。

### wglDXSetResourceShareHandleNV

```
BOOL wglDXSetResourceShareHandleNV(void *dxResource, HANDLE shareHandle);
```

- D3D9Ex 的资源用它交出建资源时取得的全局共享句柄。同一资源只能交一次，注册之前交。
- D3D10 与 D3D11 的资源不需要交句柄：调用返回 `TRUE`，没有作用，句柄的取值不影响结果。
- 共享句柄表是进程级的，以资源的规范 `IUnknown` 指针为键；表项在进程内不会随注销删除，因此同一资源第二次交句柄按重复拒绝。

| 结果 | 条件 |
|---|---|
| `FALSE`，`ERROR_INVALID_HANDLE` | `dxResource` 为 `NULL` |
| `FALSE`，`ERROR_INVALID_PARAMETER` | D3D9 资源的 `shareHandle` 为 `NULL` |
| `FALSE`，`ERROR_INVALID_DATA` | `QueryInterface(IID_IUnknown)` 失败；同一资源第二次交句柄；资源已经注册成 GL 对象 |
| `FALSE`，`ERROR_NOT_ENOUGH_MEMORY` | 分配表项失败 |

### wglDXRegisterObjectNV

```
HANDLE wglDXRegisterObjectNV(HANDLE hDevice, void *dxResource,
                            GLuint name, GLenum type, GLenum access);
```

- 成功返回互操作对象句柄，并把资源绑到 `name` 上。`glGenBuffers` 与 `glGenRenderbuffers` 发出、还没有绑定过的名字照 GL 第一次绑定的规则新建对象；核心档里没有发出过的名字拒绝；纹理已是不变存储、缓冲已有存储、纹理名已绑到别的目标时拒绝。规则见 [design.md](design.md#GL%20名字的处置)。
- 资源按零拷贝、副本、暂存三条路线处理，判定次序见 [design.md](design.md#三条路的判定次序)。

| 结果 | 条件 |
|---|---|
| `NULL`，`ERROR_INVALID_HANDLE` | 当前线程没有 GL 上下文 |
| `NULL`，`ERROR_INVALID_DATA` | 设备句柄无法识别；资源指针为 `NULL`；`name` 为 0；GL 类型不在对应表里；访问方式不是三个取值之一 |
| `NULL`，`ERROR_INVALID_DATA` | 资源类型与 GL 类型不在对应表的同一行；资源不是这台设备的 D3D 版本建的；GL 目标与级数、层数或立方体位不一致 |
| `NULL`，`ERROR_INVALID_DATA` | GL 名字接不上资源：核心档里名字没有经 `glGen*` 发出；名字上已有存储；纹理名已绑到别的目标；资源格式没有 GL 格式；纹理某个面的图像建不成；新建 GL 对象时内存不足 |
| `NULL`，`ERROR_OPEN_FAILED` | 取资源描述的 D3D 调用失败；资源维度未知；格式没有 `pipe_format`；采样数大于 1；D3D11 或 D3D10 的用法不是 `D3D11_USAGE_DEFAULT`；D3D9 的池不是 `D3DPOOL_DEFAULT`；D3D9 的表面、纹理或立方体纹理可锁定；三条路线都不适用；取句柄失败；副本建不成；D3D9 的能力位缺失或 `StretchRect` 组合不在允许表里；暂存资源锁不住；暂存资源或 GL 存储建不成；导入成 pipe 资源失败 |
| `NULL`，`ERROR_NOT_ENOUGH_MEMORY` | 分配对象结构失败 |

- 拒绝日志给出拒绝的第一项原因、资源的种类与描述，末尾是错误码名。示例：

  ```
  MESA: warning: wgl dx interop: wglDXRegisterObjectNV failed: device=D3D11 resource=000001F4A2C33B40 kind=ID3D11Texture2D 64x64x1 fmt=28 mip=1 array=1 samples=4 bind=0x28 misc=0x0 usage=0 pool=0 type=GL_TEXTURE_2D access=WGL_ACCESS_READ_WRITE_NV (multisampled resources cannot be shared) -> ERROR_OPEN_FAILED
  ```

### wglDXUnregisterObjectNV

```
BOOL wglDXUnregisterObjectNV(HANDLE hDevice, HANDLE hObject);
```

- 成功返回 `TRUE`：名字上仍是本次注册接上的存储时解除绑定（名字已删除或已换成别的存储时不动），放掉资源、内存对象与副本或暂存状态，D3D 资源的引用减一。GL 名字本身由应用删除。
- 对象已锁定时返回 `FALSE`，`GetLastError` 为 `ERROR_BUSY`，资源不变。
- 设备或对象句柄无法识别、对象属于另一台互操作设备时返回 `FALSE`，`GetLastError` 为 `ERROR_INVALID_DATA`。
- 没有当前 GL 上下文时仍放掉资源，GL 名字上的绑定留着，写一行警告。

### wglDXObjectAccessNV

```
BOOL wglDXObjectAccessNV(HANDLE hObject, GLenum access);
```

- 成功返回 `TRUE`，只影响之后的锁定。对象锁定时返回 `FALSE`，`GetLastError` 为 `ERROR_BUSY`。
- 对象句柄无法识别或访问方式不是三个取值之一时返回 `FALSE`，`GetLastError` 为 `ERROR_INVALID_DATA`。

### wglDXLockObjectsNV

```
BOOL wglDXLockObjectsNV(HANDLE hDevice, GLint count, HANDLE *hObjects);
```

- 成功返回 `TRUE`，整组对象进入锁定状态，副本路线与暂存路线已把 D3D 的内容交给 GL。
- 失败时一个对象也不锁。设备句柄有效且 `count` 小于等于 0 时直接返回 `TRUE`（规范未定义这一取值）。

| 结果 | 条件 |
|---|---|
| `FALSE`，`ERROR_INVALID_DATA` | 设备句柄无法识别；`hObjects` 为 `NULL`；某个句柄不是已注册的对象；某个对象属于另一台互操作设备 |
| `FALSE`，`ERROR_INVALID_HANDLE` | 当前线程没有 GL 上下文 |
| `FALSE`，`ERROR_BUSY` | 某个对象已锁定 |
| `FALSE`，`ERROR_LOCK_FAILED` | 复制、暂存移动或同步失败；事件查询 5000 ms 内没有完成；共享栅栏的点值用尽；栅栏的 `Signal` 失败；同步状态建不成 |
| `FALSE`，`ERROR_NOT_ENOUGH_MEMORY` | 分配状态数组失败 |

### wglDXUnlockObjectsNV

```
BOOL wglDXUnlockObjectsNV(HANDLE hDevice, GLint count, HANDLE *hObjects);
```

- 成功返回 `TRUE`，整组对象退出锁定状态，副本路线已把副本复制回原资源，暂存路线已把 GL 的内容写回原资源。
- 失败时一个对象也不解锁。解锁方向的复制或移动失败时对象仍算锁定，应用可以再解锁一次。

| 结果 | 条件 |
|---|---|
| `FALSE`，`ERROR_INVALID_DATA` | 设备句柄无法识别；`hObjects` 为 `NULL`；某个句柄不是已注册的对象；某个对象属于另一台互操作设备 |
| `FALSE`，`ERROR_INVALID_HANDLE` | 当前线程没有 GL 上下文 |
| `FALSE`，`ERROR_NOT_LOCKED` | 某个对象未锁定 |
| `FALSE`，`ERROR_LOCK_FAILED` | 复制、暂存移动或同步失败；共享栅栏的 `Wait` 失败；GL 栅栏等待失败；点值用尽；同步状态建不成 |
| `FALSE`，`ERROR_NOT_ENOUGH_MEMORY` | 分配状态数组失败 |

## 日志行

mesa 在每行前加级别与标记，形如 `MESA: info: wgl dx interop: <正文>`。级别有 `info` 与 `warning` 两种。下列格式中的尖括号是取值。

成功路径的行：

| 时机 | 格式 |
|---|---|
| 打开设备 | `wglDXOpenDeviceNV: <hDevice> api=<D3D11\|D3D10\|D3D9Ex> luid=<高>:<低> screen=<屏名>` |
| 每条路线第一次注册 | `register <资源种类> <宽>x<高>x<深或层> fmt=<格式值> -> <GL 类型> name=<名> path=<zero-copy\|copy\|staging> handle=<nt\|kmt\|none>` |
| 每台设备选定同步路线 | `device <hDevice> api=<api> sync path <shared fence\|event query> (<原因或条件>)` |
| 每个方向第一次锁定或解锁 | `lock: device=<hDevice> api=<api> count=<n> path=<路线> point=<点值>`，事件查询路线省略 `point=`；`unlock:` 的格式相同 |
| 每台设备第一次走暂存路线 | `device <hDevice> path=staging resource=<资源> <宽>x<高>x<深或层> fmt=<格式值> mip=<级数> array=<层数> bytes=<字节数>: every lock and unlock moves the resource between the GL storage and the D3D resource through CPU staging memory` |
| 关设备 | `wglDXCloseDeviceNV: <hDevice> closed` |

关设备与注销的警告：

| 情形 | 格式 |
|---|---|
| 关设备时还有对象 | `wglDXCloseDeviceNV: <hDevice> still owns registered objects, unregistering them` |
| 没有当前上下文时注销 | `wglDXUnregisterObjectNV: device=<api> object=<对象> name=<名> (no GL context is current; the GL binding is left as it is and the resource is released)` |

### 拒绝行

每个返回 `FALSE` 或 `NULL` 的分支写一行，形如 `<入口> failed: <对象与字段>=<取值> (<规则>) -> <错误码名>`。同一原因只写第一次，此后只计数。常用的几种：

| 入口 | 格式 |
|---|---|
| `wglDXOpenDeviceNV` | `wglDXOpenDeviceNV failed: dxDevice=<指针> is a IDirect3DDevice9 but not a IDirect3DDevice9Ex (hr=0x<hr>; WDDM requires a D3D9Ex device) -> ERROR_NOT_SUPPORTED` |
| `wglDXOpenDeviceNV` | `wglDXOpenDeviceNV failed: api=<api> device=<指针> LUID=<高>:<低> differs from the GL screen LUID=<高>:<低> (the adapter is not accessible to the GL) -> ERROR_NOT_SUPPORTED` |
| `wglDXSetResourceShareHandleNV` | `wglDXSetResourceShareHandleNV failed: dxResource=<指针> handle=<句柄> (a share handle was already set for this resource; the call is allowed only once per resource) -> ERROR_INVALID_DATA` |
| `wglDXRegisterObjectNV` | `wglDXRegisterObjectNV failed: device=<api> resource=<指针> kind=<种类> <宽>x<高>x<层> fmt=<格式值> mip=<级数> array=<层数> samples=<采样数> bind=0x<绑定> misc=0x<杂项> usage=<用法> pool=<池> type=<GL 类型> access=<访问方式> (<规则>) -> <错误码名>` |
| `wglDXRegisterObjectNV` | `wglDXRegisterObjectNV failed: device=<api> resource=<指针> path=copy type=<GL 类型> (<说明>) -> <错误码名>`，暂存路线把 `path=copy` 换成 `path=staging` |
| `wglDXRegisterObjectNV` | `wglDXRegisterObjectNV failed: device=<api> resource=<指针> type=<GL 类型> name=<名> state=<名字原有的状态> profile=<core\|compat> (the GL name cannot take the resource: <原因>) -> ERROR_INVALID_DATA`；状态是 `missing`（名字表里没有）、`generated, no object yet`（`glGen*` 保留了名字、对象还没有建）、`object`（名字上已有真对象）之一；每种原因各写第一次；原因是 `the name was not generated by glGen* (core profile)`、`the name already has storage`、`the texture name is bound to another target`、`the resource format has no GL format`、`a texture image cannot be created`、`out of memory while creating the GL object` 之一 |
| `wglDXLockObjectsNV`、`wglDXUnlockObjectsNV` | `<入口> failed: device=<api> count=<n> objects[<序号>]=<对象> name=<名> type=<GL 类型> access=<访问方式> (<规则>) -> <错误码名>`；句柄无法识别时这一行不含 `name=` 等字段 |
| 一组对象的同步失败 | `<入口> failed: device=<api> count=<n> objects[0]=<对象> (<带取值的说明>) -> <错误码名>` |

每条路线只写第一次注册行；同一原因被抑制的次数在关设备时汇总，格式为：

```
<原因名>: <n> more time(s) suppressed (only the first line was written)
GL name (<原因>): <n> more time(s) suppressed (only the first line was written)
path=<路线>: <n> more registration(s) not logged
```

### zink 一侧的日志

| 时机 | 格式 |
|---|---|
| 建屏时查 D3D 栅栏能否按时间线信号量导入 | `zink: D3D fence import as timeline semaphore is <on\|off>: <importable 或原因> (handle type D3D12_FENCE_BIT, externalSemaphoreFeatures 0x<取值>)` |
| 导入 D3D11 纹理时驱动没有该格式的查询结果 | `zink: cannot import <D3D11 texture NT handle\|D3D11 texture KMT handle>: <宽>x<高>x<深> <VkFormat>, <级数> mip levels, <层数> layers, tiling <n>: the driver has no image format for it (VkResult <结果>), so externalMemoryFeatures is not reported` |
| 驱动不把图像报为可导入 | `zink: cannot import <D3D11 texture NT handle\|D3D11 texture KMT handle>: <宽>x<高>x<深> <VkFormat>, <级数> mip levels, <层数> layers, tiling <n>, externalMemoryFeatures 0x<取值> (importable <0\|1>, dedicatedOnly <0\|1>, exportable <0\|1>): the driver does not report the image as importable for this handle type` |

另有设备缺 `KHR_dedicated_allocation`、句柄复制失败与建图像失败的拒绝行，格式同样是 `zink: cannot import ...` 或 `ZINK: ...` 开头，写明失败的调用与返回码。

## 探针输出行

### GLP-DXEXT

```
GLP-DXEXT wgl_nv_dx_interop=<0|1> wgl_nv_dx_interop2=<0|1>
```

两个值都取自 `wglGetExtensionsStringARB`。任一为 0 时整组子测试按 `SKIP reason=no_extension` 记。

### GLP-DXENV

`-dxi` 的环境行按 D3D11 一侧取：

```
GLP-DXENV d3d11 device5=<0|1> mt_protected=<0|1> fence_shared_hr=<none|0x…> fence_handle_hr=<none|0x…> misc_shared_kmt=<nonempty|empty|noresource> misc_nthandle_hr=<none|0x…> backbuffer fmt=<格式值|none> bind=0x<绑定> misc=0x<杂项> usage=<用法>
```

| 字段 | 含义 |
|---|---|
| `device5` | 设备能否 `QueryInterface` 到 `ID3D11Device5`，共享栅栏的前提 |
| `mt_protected` | `ID3D11Multithread::GetMultithreadProtected` 的取值 |
| `fence_shared_hr` | `CreateFence(0, D3D11_FENCE_FLAG_SHARED)` 的 `hr` |
| `fence_handle_hr` | `ID3D11Fence::CreateSharedHandle` 的 `hr` |
| `misc_shared_kmt` | 带 `SHARED` 的二维纹理能否取到全局句柄 |
| `misc_nthandle_hr` | 带 `SHARED | SHARED_NTHANDLE` 的二维纹理的 `CreateSharedHandle` 的 `hr` |
| `backbuffer` | 交换链后备缓冲的描述；会话 0 建不成交换链时为 `fmt=none` |

取不到的每一项另有一行 `GLP-DXENV-ITEM`，写出对象、字段与原因，例如：

```
GLP-DXENV-ITEM name=device5 field=IID_ID3D11Device5 hr=0x80004002
GLP-DXENV-ITEM name=fence_shared field=CreateFence flags=0x1 hr=0x80070005
GLP-DXENV-ITEM name=d3d11_device luid=0x00000000:0x0022637e
```

`-dxi9` 的环境行按 D3D9Ex 一侧取：

```
GLP-DXENV d3d9ex rt_shared_hr=<none|0x…> rt_handle=<nonempty|empty|none> tex_shared_hr=<none|0x…> stretch_from_tex=<0|1|none>
```

| 字段 | 含义 |
|---|---|
| `rt_shared_hr` | `CreateRenderTarget(..., pSharedHandle)` 的 `hr` |
| `rt_handle` | 同一渲染目标的共享句柄是否非空 |
| `tex_shared_hr` | `CreateTexture(..., D3DUSAGE_RENDERTARGET, pSharedHandle)` 的 `hr` |
| `stretch_from_tex` | 从渲染目标纹理的第 0 级表面到同尺寸渲染目标的 `StretchRect` 是否成功 |

明细行为 `GLP-DXENV-ITEM name=d3d9ex_device adapter=<序号> luid=<高>:<低> desc="<适配器名>" driver="<驱动 DLL>"`。

### GLP-DXI 与 GLP-DXI9

每个子测试先写一行说明期望路线，再写若干明细行，最后一行是判定：

```
GLP-DXI name=<子测试> path=<zero-copy|copy|staging> [handle=<nt|kmt>] [faces=6] [layers=<n>] [bytes=<n>] [size=<w>x<h>x<d>] [access=write_discard] [device=d3d10]
GLP-DXI9 name=<子测试> path=<路线> [handle=kmt] [type=<GL 类型>] [bytes=<n>] [usage=DYNAMIC]
GLP-DXI-ITEM name=<子测试> <往返方向>=ok <比对量>
GLP-DXI9-ITEM name=<子测试> <往返方向>=ok <比对量>
TEST <子测试> PASS
TEST <子测试> FAIL reason=<原因>
TEST <子测试> SKIP reason=<原因>
```

- 往返方向的名称有 `d3d_to_gl` 与 `gl_to_d3d`；比对量按资源给：`pixels=`、`layers=`、`faces=`、`bytes=`、`texels=`。立方体的明细行逐面写 `face=`、`dir=`、`rgba=` 与 `expect=`。
- 子测试的前置条件不满足时记 `FAIL`，原因取自失败点；整组无法开始时逐行记 `SKIP`，例如 `GLP-DXI9 reason=no_d3d9ex detail=Direct3DCreate9Ex hr=0x8876086a`。常见原因有 `no_extension`、`no_d3d9ex`、`no_interop_device`、`no_swapchain`、`no_window`、`no_context`、`register_failed`。
- `-dxi9` 的错误码组先写 `GLP-DXI9 name=dxi_errors kinds=13`，每项一行 `GLP-DXI9-ITEM errors item=<名> call=<入口> result=<返回值> gle=0x<码>(<码名>) [expect=<期望>] [verdict=<ok|bad>]`，汇总行 `kinds=13 items=14 bad=<n> skipped=<n>`。
- 整组的末行是 `RESULT pass=<n> fail=<n> exit=<n>`。退出码：0 通过，1 有子测试失败，2 窗口或 WGL 失败，4 看门狗超时，10 `abort()`，64 用法错误。
