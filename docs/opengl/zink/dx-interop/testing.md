# D3D 互操作的测试

本文件写判定头的单测、`glprobe -dxi` 与 `-dxi9` 的判定，以及验证记录。测试程序不开可见窗口，屏幕上不出现画面。

## 单元测试

判定头 `stw_dxinterop_rules.h` 只依赖标准头与 D3D 的常量，因此可以单独编成主机程序。入口所在文件包含 `d3d11.h` 等 SDK 头，单测不编这些文件。

构建与运行（`<mesa 源码树>` 是 mesa 源码根；x64 构建目录要打开测试目标）：

```
pwsh -NoProfile -File mesa\build.ps1 -Gl -Arch x64 -Src <mesa 源码树> -BuildDir <构建目录> -Target "stw_dxinterop_rules_test"
& "<构建目录>\src\gallium\frontends\wgl\stw_dxinterop_rules_test.exe"
```

- 每组打印一行 `stw_dxinterop_rules_test: test <组名> checks=<n>`，末行 `stw_dxinterop_rules_test: PASS (0 checks failed)`，退出码 0。
- 失败时打印首个不成立的检查与源文件行，末行 `FAIL (<n> checks failed)`，退出码 1。

| 组 | 检查数 | 覆盖什么 |
|---|---|---|
| `row_count` | 4 | 两张 `wgl.objtypes` 表的行数与总行数 |
| `table_rows` | 135 | 逐行核对两表的每个格子：GL 类型、D3D 资源类型、表号 |
| `all_pairs` | 165 | 候选 GL 类型与全部资源类型的笛卡尔积，只有表里的组合成立 |
| `spec_example` | 3 | 规范示例中 `GL_TEXTURE_2D_MULTISAMPLE` 配 D3D9 表面被拒 |
| `gl_type_names` | 20 | 日志里的 GL 类型名；表外类型返回空 |
| `dx_kind_api` | 29 | 每种资源类型属于哪个 D3D 版本；未知维度不属于任何版本 |
| `access` | 14 | 三个访问方式取值与 3、`0xFFFFFFFF` 等表外取值 |
| `error_names` | 10 | 错误码名，表外码为 `unknown` |
| `dxgi_formats` | 5089 | `DXGI_FORMAT` 到 `pipe_format` 的整张表，含 TYPELESS 族与深度族 |
| `d3d9_formats` | 15 | `D3DFORMAT` 到 `pipe_format` 的换算 |
| `classify` | 152 | 判定次序：每个拒绝项单独构造一份描述，核对原因与错误码 |
| `copy_plan` | 52 | 副本描述：D3D11 双标志、D3D10 单标志、D3D9 渲染目标、立方体、压缩格式、能力位 |
| `copy_direction` | 9 | 三个访问方式在两个方向上的复制与否 |
| `staging_plan` | 58 | 暂存描述：缓冲、一维、三维、D3D9 可锁定与否、两份暂存资源的 CPU 访问位 |
| `route_names` | 72 | 路线、句柄与原因的名字 |
| `sync_path` | 7 | 共享栅栏与事件查询的选路，两个条件的所有组合 |
| `point_next` | 11 | 点值递增、`UINT64_MAX` 附近拒绝、初值 |
| `lock_group` | 36 | 锁与解锁的整组状态：有效、同设备、已锁、未锁、空组、状态到错误码 |
| `api_pick` | 7 | 设备版本的判定次序：D3D10 设备两个接口都回答时判成 D3D10，D3D11 设备只回答 `ID3D11Device` |
| `name_rules` | 29 | GL 名字的三种状态、两个档的注册处置、注销时是否解除，以及状态名与原因名 |
| `import_bind` | 9 | 导入 pipe 资源的绑定：D3D9 按 `Usage` 与资源种类换算（渲染目标表面与纹理、深度模板、普通立方体与体积纹理、动态顶点缓冲），D3D11 与 D3D10 原样用 `BindFlags` |

全部 21 组合计 5926 条检查。

单测的输入取真实值：

- 开发板 `GLP-DXENV` 的字段：`device5=1`、`mt_protected=0`、两个栅栏 `hr` 为 0、`misc_shared_kmt=nonempty`、`misc_nthandle_hr=0`、后备缓冲 `fmt=none`。
- 电脑上实测的后备缓冲描述：`fmt=28`（`DXGI_FORMAT_R8G8B8A8_UNORM`）、`bind=0x20`（`D3D11_BIND_RENDER_TARGET`）、`misc=0x0`、`usage=0`。
- D3D 用户态驱动共享资源的实测形状与标志，见[共享资源的平台事实](../../../d3d-umd/resources/shared-resources/platform.md)。
- 电脑上实测的设备接口回答：D3D11 设备对 `ID3D10Device` 回 `0x80004002`，D3D10 与 D3D10.1 设备对 `ID3D10Device`、`ID3D11Device` 都回 0（硬件设备与 WARP 相同）。
- 电脑上 `-dxi9` 实测的 D3D9 资源：`CreateRenderTarget` 的表面与 `CreateTexture(D3DUSAGE_RENDERTARGET)` 的纹理 `Usage=0x1`，动态顶点缓冲 `Usage=0x200`。
- 开发板实测的 GL 名字：`glGenRenderbuffers` 发出名字 1，名字表里是占位对象（`Name` 为 0）。
- 尚无实测的枚举取值各输入一遍：`DXGI_FORMAT_UNKNOWN`、`D3DFMT_UNKNOWN`、`D3D11_RESOURCE_DIMENSION_UNKNOWN`。

## 探针 -dxi

`glprobe -dxi` 覆盖 D3D11 与 D3D10、三条路线与十个子测试。每个子测试做一次往返：D3D 写图样甲，锁定，GL 读回逐像素比对，GL 写图样乙，解锁，D3D 读回比对。`dxi_write_discard` 只写左半，不做 D3D 到 GL 的读回。

| 子测试 | 资源 | 期望路线与句柄 |
|---|---|---|
| `dxi_tex_nthandle` | 带 `SHARED | SHARED_NTHANDLE` 的二维纹理 | `zero-copy`，`handle=nt` |
| `dxi_tex_kmt` | 带 `SHARED` 的二维纹理 | `zero-copy`，`handle=kmt` |
| `dxi_tex_plain` | 不带共享标志的二维纹理 | `copy` |
| `dxi_rb_backbuffer` | 交换链后备缓冲注册为渲染缓冲 | `copy` |
| `dxi_cube` | 立方体纹理，六个面各一个纯色 | `copy`，`faces=6` |
| `dxi_array` | 四层二维数组 | `copy`，`layers=4` |
| `dxi_buffer` | 4096 字节缓冲 | `staging`，`bytes=4096` |
| `dxi_tex3d` | 16×16×4 三维纹理 | `staging`，`size=16x16x4` |
| `dxi_write_discard` | 带 `WRITE_DISCARD` 的二维纹理 | `copy`，`access=write_discard` |
| `dxi_d3d10` | D3D10 设备的共享二维纹理 | `zero-copy`，`handle=kmt`，`device=d3d10` |

判定与前提：

- 环境行 `GLP-DXENV` 与扩展检查先打印。`GLP-DXEXT` 的任一值为 0 时整组按 `SKIP reason=no_extension` 记，不计 pass 与 fail。
- 每个子测试打印 `path=` 与可选的 `handle=`、`faces=`、`layers=`、`bytes=`、`size=`、`access=`、`device=`，再打印往返明细，最后打印 `TEST` 行。
- `dxi_rb_backbuffer` 需要交换链。交换链建不成时记 `FAIL reason=no_swapchain`；会话 0 建交换链返回 `0x887A0022`（`DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`），因此这一项在交互式会话运行。
- 图样是 64×64 的四色象限，立方体六个面各一个纯色，缓冲与三维纹理逐处编码；两份图样任意两个象限的颜色都不同，路线走错或没写进去都会落在比对里。读回容差每通道 1，采样过滤器取 `NEAREST`。
- 画面：只建隐藏窗口，只画进帧缓冲对象或离屏纹理；交换链只建不 `Present`，屏幕上不出现任何画面。

## 探针 -dxi9

`glprobe -dxi9` 覆盖 D3D9Ex 的零拷贝、副本与暂存路线，第五项是错误码组。

| 子测试 | 资源 | 期望路线 |
|---|---|---|
| `dxi9_rt_shared` | 带 `pSharedHandle` 的渲染目标，交句柄后注册为 `GL_RENDERBUFFER` | `zero-copy`，`handle=kmt` |
| `dxi9_tex_shared` | 带 `pSharedHandle` 的渲染目标纹理，注册为 `GL_TEXTURE_2D` | `zero-copy`，`handle=kmt` |
| `dxi9_rt_plain` | 不交句柄的渲染目标 | `copy` |
| `dxi9_vb` | `D3DUSAGE_DYNAMIC` 的顶点缓冲，注册为 `GL_NONE` | `staging` |
| `dxi_errors` | D3D9Ex 与 D3D11 各一台设备 | 13 类、14 条检查，逐项打印返回值与 `GetLastError` |

- 图形子测试的往返用 `GetRenderTargetData` 到系统内存表面读回；顶点缓冲用 `Lock` 读写 4096 字节的逐字节图样。
- `dxi_errors` 覆盖：只得到 `IDirect3DDevice9` 时打开设备、没有当前上下文时注册、访问方式为 3、`GL_TEXTURE_3D` 注册二维纹理、同一对象锁两次、未锁定解锁、锁定中注销、锁定中改访问方式、对象交给另一台设备锁定、同一 D3D9 资源交两次句柄、D3D11 资源交句柄、`USAGE_DYNAMIC` 纹理注册、一次锁多个对象且其中一个已锁。
- 会话 0 里 `Direct3DCreate9Ex` 返回 `0x8876086A`（`D3DERR_NOTAVAILABLE`），整组按 `SKIP reason=no_d3d9ex` 记（`GLP-DXI9 reason=no_d3d9ex` 行写出 `hr`）。`-dxi9` 必须在交互式控制台会话运行。
- 电脑上的 NVIDIA 驱动有六项错误码与规范不符：接受非 Ex 设备；`GL_TEXTURE_3D` 注册二维纹理返回 `ERROR_OPEN_FAILED`；锁定已锁对象返回 `ERROR_LOCK_FAILED`；锁定中注销返回 `TRUE` 并销毁对象；未锁定解锁返回 `ERROR_LOCK_FAILED`；一次锁多个对象且其中一个已锁返回 `ERROR_LOCK_FAILED`。探针按规范严格判，电脑上的 `pass=4 fail=1` 只作参照，不改记为 `SKIP`。

## 在电脑上用本前端运行探针

电脑上有 Vulkan 驱动时，可以用本前端的 x64 构建在电脑上运行 `-dxi` 与 `-dxi9`，不必上板：

- 把 x64 构建目录里的 `src\gallium\targets\libgl-gdi\opengl32.dll` 与 `src\gallium\targets\wgl\libgallium_wgl.dll` 复制到 `glprobe.exe` 所在的目录，设 `GALLIUM_DRIVER=zink`，在会话 1 运行。
- 构建打开断言（`debugoptimized`），断言失败时 CRT 弹出模态对话框，进程停在那里。运行时把探针放在一个新建的隐藏桌面上（`CreateDesktop` 后以 `STARTUPINFO.lpDesktop` 指定），父进程先 `SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX)`，并限时结束进程，对话框不出现在屏幕上。
- 这一做法验证的是本前端与 zink，D3D 一侧是电脑上的 D3D 驱动；开发板上的 D3D 用户态驱动与 PanVK 仍以开发板判据为准。

## 判读

- 先看 `GLP-DXEXT`：两个值都为 1 才有意义的判定。
- 再逐项核对 `path=` 与上表的期望路线是否相同。不同时先看注册日志的拒绝行：路线由资源描述决定，描述不同说明探针建的资源与期望不符。
- 驱动日志里每项注册有 `register ... path=... handle=...` 行；每台设备有 `device ... sync path ...` 行。D3D11 应选 `shared fence`，D3D9Ex 应选 `event query`。
- 锁定后 GL 读到旧内容时，先看同步路线与点值：`lock: ... point=` 与 `unlock: ... point=` 应单调增加，解锁方向的点大于锁定方向的点；副本路线再看复制方向。
- 注册返回 `ERROR_OPEN_FAILED` 时，看同一时刻的拒绝行字段与驱动的 `zink: cannot import ...` 行：前者说明判定项，后者说明驱动不接受这个格式、尺寸或句柄类型。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-27 | 电脑，NVIDIA 610.88，系统 OpenGL | `-dxi` 末行 `RESULT pass=9 fail=0 exit=0`；`dxi_tex_nthandle` 记 `SKIP reason=register_failed`，`GetLastError` 为 `0xC007006E`（`ERROR_OPEN_FAILED`），NVIDIA 拒绝这条互操作；其余九项 PASS |
| 2026-11-27 | 电脑，NVIDIA 610.88，系统 OpenGL | `-dxi9` 末行 `RESULT pass=4 fail=1 exit=1`；四个图形子测试 PASS，`dxi_errors` 有六项与规范不符，见上一节 |
| 2026-11-27 | `30.0.1126.2211`，不含本功能 | 开发板会话 0：`-dxi` 十项 `SKIP reason=no_extension`；`-dxi9` 五项 `SKIP reason=no_d3d9ex`（`Direct3DCreate9Ex hr=0x8876086A`） |
| 2026-11-27 | `30.0.1127.1827` | 开发板交互式控制台会话：两个架构的 `-dxi`、`-dxi9` 都在第一项注册时访问违例（`dxi_tex_nthandle`、`dxi9_rt_shared`）。转储的栈为 `wglDXRegisterObjectNV` → zink `create_image` → `panvk_CreateImage` → `create_ms_images`：zink 给导入的图像加了 `MULTISAMPLED_RENDER_TO_SINGLE_SAMPLED`，PanVK 另建的 4 采样图像被自己的 D3D 纹理单采样规则拒绝，随后读空指针。zink 已改为导入的图像不带这个标志 |
| 2026-11-28 | 电脑，本前端的 x64 构建（zink，NVIDIA GeForce RTX 4070 SUPER 的 Vulkan 驱动），会话 1，隐藏桌面 | `-dxi` 末行 `RESULT pass=10 fail=0 exit=0`，`dxi_d3d10` 的打开设备行为 `api=D3D10`；`-dxi9` 末行 `RESULT pass=5 fail=0 exit=0`，`dxi_errors` 14 条检查全部 `verdict=ok`。只改了名字处置、还没有改导入绑定与缓冲存储标志的构建上，`-dxi9` 在 `dxi9_tex_shared` 处断言失败（`st_atom_framebuffer.c` 的 `st_update_framebuffer_state` 里的断言 `assert(!framebuffer.cbufs[i].texture \|\| framebuffer.cbufs[i].texture->bind & PIPE_BIND_RENDER_TARGET)`），`-dxi` 的 `dxi_buffer` 记 `FAIL reason=gl_write` |
| 2026-11-29 | 30.0.1129.20 | 开发板会话 1，两个架构：`-dxi` `RESULT pass=10 fail=0`、`-dxi9` `RESULT pass=5 fail=0`，没有 `ABORT`；D3D11 一侧 `sync path shared fence`，D3D9Ex 一侧 `sync path event query` |
