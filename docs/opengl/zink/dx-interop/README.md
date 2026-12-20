---
id: GL-ZINK-DXI
title: D3D 互操作
paths:
  - mesa:src/gallium/frontends/wgl/stw_ext_dxinterop.c
  - mesa:src/gallium/frontends/wgl/stw_ext_dxinterop.h
  - mesa:src/gallium/frontends/wgl/stw_dxinterop_rules.h
  - mesa:src/gallium/frontends/wgl/stw_dxinterop_sync.c
  - mesa:src/gallium/frontends/wgl/stw_dxinterop_copy.c
  - mesa:src/gallium/frontends/wgl/stw_dxinterop_staging.c
  - mesa:src/gallium/frontends/wgl/tests/stw_dxinterop_rules_test.c
  - mesa:src/gallium/drivers/zink/zink_resource.c
  - mesa:src/gallium/drivers/zink/zink_fence.c
  - mesa:src/gallium/drivers/zink/zink_screen.c
  - mesa/tests/glprobe/glprobe_dxi.h
  - mesa/tests/glprobe/glprobe_dxi9.h
---
# D3D 互操作

OpenGL 直接使用 D3D9 与 D3D10、D3D11 的资源：把纹理、渲染目标与缓冲注册成 GL 对象，在 GL 与 D3D 之间交接读写。

## 职责

- 负责：`WGL_NV_DX_interop` 与 `WGL_NV_DX_interop2` 的 8 个 `wglDX*NV` 入口。
- 负责：把 D3D 资源按零拷贝、副本、暂存三条路线交给 GL，并在注销时解除绑定。
- 负责：锁定与解锁时两侧的同步，以及在应用的 D3D 设备上排复制与等待的调用。
- 不负责：D3D 资源的创建与共享标志，归应用；D3D 用户态驱动对共享资源的形状限制归[共享资源](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）。
- 不负责：句柄在 Vulkan 一侧的导入细节，由 zink 的内存对象路径完成；本项目对 zink 的两处改动见[设计 › zink 一侧的改动](design.md#zink%20一侧的改动)。
- 不负责：窗口与交换链的呈现，归[窗口显示](../window/README.md)（`GL-ZINK-WIN`）。

## 扩展与入口

- 扩展串报出 `WGL_NV_DX_interop` 与 `WGL_NV_DX_interop2` 两个名字，由 `wglGetExtensionsStringARB` 交出。
- 8 个入口经 `wglGetProcAddress` 取得：opengl32 转给 ICD 的 `DrvGetProcAddress`，即 WGL 前端的入口表。它们不在 DLL 的导出表里。
- 设备只接受 `ID3D11Device`、`ID3D10Device` 与 `IDirect3DDevice9Ex`。只得到 `IDirect3DDevice9` 时拒绝：WDDM 上被共享的 D3D9 资源必须由 D3D9Ex 设备创建。
- 规范要求 D3D10 与 D3D11 设备打开多线程保护。应用没有打开时仍然执行，并写一行警告，见[设计 › 多线程保护](design.md#多线程保护)。

## 设备匹配

| 步 | 做什么 |
|---|---|
| 1 | 按 `ID3D10Device`、`ID3D11Device`、`IDirect3DDevice9Ex` 的次序 `QueryInterface`，得到设备的 D3D 版本；D3D10 设备对 `ID3D11Device` 也回答成功，因此先认 `ID3D10Device` |
| 2 | 取设备的适配器 LUID：D3D11 与 D3D10 经 `IDXGIDevice::GetAdapter` 与 `DXGI_ADAPTER_DESC.AdapterLuid`，D3D9Ex 依次经 `IDirect3DDevice9::GetCreationParameters`、`GetDirect3D`、`IDirect3D9Ex::GetAdapterLUID` |
| 3 | 取 GL 屏的 LUID，即 `pipe_screen::get_device_luid` 写出的值 |
| 4 | 两个 LUID 的 8 字节逐字节相同时接受；不同时返回 `ERROR_NOT_SUPPORTED` |

- GL 屏不报 LUID 时同样返回 `ERROR_NOT_SUPPORTED`：无法确认资源在 GL 用得到的适配器上。
- 互操作设备与互操作对象都是前端分配的结构，入口返回的句柄就是结构指针；结构头放魔数，用来认出别的设备的对象。无效指针按规范属未定义行为，不做额外防护。

## 三条路线

| D3D 资源 | 路线 | 交给 GL 的句柄 |
|---|---|---|
| D3D11 或 D3D10 的二维纹理，`MiscFlags` 带 `SHARED_NTHANDLE` | 零拷贝 | NT 句柄，前端取，导入后关闭自己那一份 |
| D3D11 或 D3D10 的二维纹理，`MiscFlags` 带 `SHARED` | 零拷贝 | 全局句柄，不持引用、不能关闭 |
| D3D9Ex 的表面、纹理、立方体纹理，应用交过共享句柄 | 零拷贝 | 全局句柄，由应用在建设备资源时取得 |
| 其余 D3D11 与 D3D10 的二维纹理，含立方体、二维数组与交换链后备缓冲 | 副本 | 副本的 NT 或全局句柄 |
| D3D9Ex 的渲染目标表面与渲染目标纹理，没有交共享句柄 | 副本 | 副本的全局句柄 |
| D3D11、D3D10 的缓冲、一维与三维纹理；D3D9Ex 的顶点缓冲、索引缓冲与体积纹理 | 暂存 | 不用句柄，GL 用自己的存储 |
| 资源类型与 GL 类型不在对应表里，或资源的用法、池、采样数不合要求 | 拒绝 | — |

- 路线在注册时判定一次，同一资源始终落在同一条路线上；判定次序与理由见[设计 › 三条路的判定次序](design.md#三条路的判定次序)。
- 零拷贝路线导入失败时不退回别条路线：带共享标志的资源导入失败说明驱动有缺口，退回会掩盖它。拒绝行写出格式、尺寸与句柄类型。
- 副本路线在同一台 D3D 设备上建同描述的副本，GL 只看副本；锁定与解锁时在两侧各复制一次。
- 暂存路线在 GL 名字上建 GL 自己的存储，锁定与解锁时经 D3D 暂存资源在 CPU 上移动整份资源。

## 锁定与解锁

- GL 要读写资源，先锁定；D3D 要继续使用资源，先解锁。资源未锁定时经 GL 访问，或锁定期间经 D3D 访问，按规范属未定义行为。
- `WGL_ACCESS_READ_ONLY_NV` 表示 GL 只读，解锁时不复制回原资源；`WGL_ACCESS_READ_WRITE_NV` 表示 GL 读写，两个方向都复制；`WGL_ACCESS_WRITE_DISCARD_NV` 表示原内容可以丢弃，锁定时不复制到副本或暂存。
- 一次调用锁定或解锁一组对象。规范要求"全部成功或全部不变"：先核整组的状态，再排一次同步，成功之后才改对象的状态。失败时一个对象也不改变状态。
- 同步按设备选一条路线：能建共享栅栏并把它导入成时间线信号量时走共享栅栏，其余设备走事件查询。两条路线的做法、代价与选路条件见[设计 › 两条同步路线](design.md#两条同步路线)。
- 每个方向的第一次锁定与解锁写一行日志，见[参考 › 日志行](reference.md#日志行)。

## 日志

日志前缀是 `wgl dx interop`。同一路线的第一次注册写一行：

```
register ID3D11Texture2D 64x64x1 fmt=28 -> GL_TEXTURE_2D name=1 path=copy handle=nt
```

拒绝行写出对象、字段与取值，末尾是 `GetLastError` 的码名。同一原因只写第一次，此后只计数，关设备时汇总。格式见[参考 › 拒绝行](reference.md#拒绝行)。

## 代码位置

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/wgl/stw_ext_dxinterop.c` | 8 个入口；设备与对象表、共享句柄表；注册、注销、改访问方式、锁定与解锁的流程；绑定 GL 名字 |
| `src/gallium/frontends/wgl/stw_ext_dxinterop.h` | 互操作设备与对象的结构、魔数、失败原因枚举与进程级锁 |
| `src/gallium/frontends/wgl/stw_dxinterop_rules.h` | 判定用的纯函数：类型对应表、格式表、路线、副本与暂存描述、同步选路、点值、锁状态、错误码 |
| `src/gallium/frontends/wgl/stw_dxinterop_sync.c` | 共享栅栏与事件查询两条同步路线；多线程保护的 Enter 与 Leave |
| `src/gallium/frontends/wgl/stw_dxinterop_copy.c` | 副本路线：建副本、取句柄、两个方向的复制 |
| `src/gallium/frontends/wgl/stw_dxinterop_staging.c` | 暂存路线：两份暂存资源、CPU 移动、GL 存储的读写 |
| `src/gallium/frontends/wgl/tests/stw_dxinterop_rules_test.c` | 判定头的主机单测 |
| `src/gallium/drivers/zink/zink_resource.c`、`zink_fence.c`、`zink_screen.c` | 两种 D3D11 纹理句柄的导入与时间线栅栏的导入；只在 `_WIN32` 下生效 |
| `mesa/tests/glprobe/glprobe_dxi.h`、`glprobe_dxi9.h` | 探针的 `-dxi` 与 `-dxi9` 子命令 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 窗口显示与应用验证](../../../vulkan/wsi/README.md)（`VK-WSI`）
被依赖：[OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）
<!-- docs-tree:deps:end -->

## 依赖的原因

- 依赖 [zink 转换](../translation/README.md)（`GL-ZINK-XLAT`）：零拷贝与副本路线的资源经 zink 的内存对象接口导入成 Vulkan 图像，再绑到 GL 名字；暂存路线的 GL 存储也由这条路径创建。
- 依赖 [Vulkan 驱动](../../../vulkan/README.md)（`VK`）：导入的图像与信号量由它创建，复制与同步的 GPU 工作由它执行；D3D 纹理的 NT 句柄、全局句柄与 D3D 栅栏的可导入性由它的 PanVK 后端报告。
- 依赖 [D3D 用户态驱动](../../../d3d-umd/resources/shared-resources/README.md)（`D3D-RES-SHR`）：副本路线建的同描述共享纹理要走它的共享分配路径，形状与 `MiscFlags` 由它校验。
- 被 [OpenGL 加载方式](../../loading/README.md)（`GL-LOAD`）依赖：加载方式决定进程里用哪一份 OpenGL 库，互操作入口由这份库提供。

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：设备核对、三条路的判定次序、GL 名字的处置、两条同步路线、对 zink 的改动、资源生命周期、已知限制与设计选择。
- [reference.md](reference.md)：8 个入口、错误码与触发条件、日志行、探针输出行。
- [testing.md](testing.md)：判定头的单测、`-dxi` 与 `-dxi9` 的判定、验证记录。
- [troubleshooting.md](troubleshooting.md)：故障现象、原因与处理。
