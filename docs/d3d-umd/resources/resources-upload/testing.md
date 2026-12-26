# 资源与上传的测试

本文件写资源与上传的单元测试、开发板测试与验证记录。日志行与开关见 [reference.md](reference.md)。

## 单元测试

映射失败上报、拷贝路线判定与区域几何都是纯函数，在电脑上单测。

- 组名：`D3D-RES-UPLD`（文件 `src/gallium/frontends/d3d10umd/common/UmdPolicyPresent_test.cpp`（与 `UmdPolicy_test.cpp` 同组），目标 `d3d10umd_umd_policy`，suite `d3d10umd`，注册在 `src/gallium/frontends/d3d10umd/hosttest/meson.build`）。
- 命令：`pwsh -File mesa\build.ps1 -Arch x64 -Test`。明细在 `mesa/build/x64/meson-logs/testlog.txt`。

| 组 | 输入 | 期望 |
|---|---|---|
| 14 | 调用方三种 × 是否 `DONOTWAIT` × 查之前已丢 × 查之后已丢 | 本次刚丢时谁都不再报；`ResourceMap` 此前已丢、返回设备移除；没丢时 `DONOTWAIT` 返回"还在画"、否则返回 `E_FAIL`；`UpdateSubresource` 只记日志；初始数据此前已丢返回设备移除、没丢返回 `E_OUTOFMEMORY`（建资源失败） |
| 17 | 板上实际建过的资源原样：合成交换链后备缓冲 256x256 `B8G8R8A8_UNORM` 与 Edge 的 929x1004 整级区域；`copy_region` 探针的 4x4 拷进 8x8 的 (2,1) | 区域在源级内、目标放得下、非空（开发板实测） |
| 17 | 区域几何：子资源号拆级与层（多级、2D 数组）、源盒裁剪（负起点、越界、空盒、z 层号边界）、目标偏移（贴边、出界） | 拆分与 `%`、`/` 同结果；越界、放不下与空区域分别给出 |
| 26 | CPU 映射不了的分配与 DXGI Blt 的子资源拷贝：私有标志判法（`AllocPrivCpuInvisible`：`F_SCANOUT` 单独、与 0x21 同时、都没有、无关位四组与四个建法分类）；拷法 `SubresourceCopyRouteFor`（同格式与否、两边采样数 0/1/2/4/8/16、拉伸）；矩形 `CopyClipRect`（全零、子矩形、越界、空矩形与 Edge 的 929x1004 整幅） | 带 `F_SCANOUT` 或 `F_NO_CPU_VISIBLE` 判映射不了，普通共享（0x20）与普通资源（0x0）映射得了；同格式同采样数不拉伸原样拷，格式不同或拉伸走 blit，源多采样目的单采样解析，其余采样组合拒绝；矩形全零为整幅，越界截到边界 |
| 26 | 板上原样：应用翻页缓冲 256x256 `B8G8R8A8_UNORM`、私有标志 0x21 拷进 STAGING；dwm 那次 1x1 STAGING 读 64x64 普通纹理 | 前者回读回分流；反方向返回上传；后者两边可见，不分流 |

同一文件其余组测放行名单、日志口径与呈现路线，不属本模块。

## 开发板测试

工具：`d3d11probe.exe`，用法见[图形测试程序](../../../testing/board/graphics-probes/README.md)。

| 项 | 所用路线 | 判据 |
|---|---|---|
| `upload_sample`（缺省套） | `UpdateSubresource` 写 4x4 纹理，采样后画到屏幕，再读回 | 16 个像素逐个对上 |
| `copy_region`（缺省套） | `CopySubresourceRegion` 把 4x4 图案拷进 8x8 底色纹理的 (2,1) | 拷入区对上图案，区外对上底色 |
| `staging_upload`（缺省套） | staging 写图案，拷到 DEFAULT，再拷到另一张 staging 读回 | 逐像素对上 |
| `donotwait`（`-donotwait`） | 画重活后拷到 staging，带 `DO_NOT_WAIT` 映射 | 首次返回 `S_OK` 或"还在画"，轮询到成功且读对；不带标志的映射要等到并读对 |
| `fs_front`（`-fsfront`） | 主显示器上的无边框窗口 + BitBlt 模型交换链（1 缓冲、`DISCARD`、`B8G8R8A8_UNORM`），进独占全屏，后备缓冲清成静止深灰（26,26,31）；先把这个交换链的后备缓冲（`MiscFlags=0x8`、`BindFlags=0xa0`）`CopyResource` 进带 CPU 读写权限的 STAGING 纹理，再交一帧，然后按六种变体读前缓冲（见下表），最后建一条 `FLIP_DISCARD` 交换链试进全屏 | `TEST fs_front PASS`，且 `readback=` 写出采用的那条路径；中心与四角像素对上清屏色（容差 4）；用户态日志里有以后备缓冲为源、目的是 `STAGING` 的拷贝一行（`CopyEntry`），没有 `D3DKMTLock2` 失败行；失败时 `TEST` 行带每种变体的 `hr`、全屏状态、三个输出对象的指针、两边 LUID 与目的面描述 |

- `-fsfront` 的输入：独占全屏（`SetFullscreenState(TRUE)`）；目的面按变体不同（见下表），主变体是 `D3D11_USAGE_STAGING`、`CPU_ACCESS_READ | CPU_ACCESS_WRITE` 的 `B8G8R8A8_UNORM` 全屏纹理。运行库要求目的面带 CPU 写权限（`DXGI_MSG_IDXGIOutput1_GetDisplaySurfaceData1_NeedCPUAccessWrite`）；只给 `CPU_ACCESS_READ` 时它在运行库内回 `DXGI_ERROR_INVALID_CALL`，读回到不了驱动。
- 前缓冲的读回变体，每种打一行 `fsfront variant <名字>: hr=… dst … points=…`：

| 变体 | 入口 | 目的面 |
|---|---|---|
| `gdsd-staging-bgra` | `IDXGIOutput::GetDisplaySurfaceData` | `STAGING`、`B8G8R8A8_UNORM`、CPU 读写 |
| `gdsd-staging-mode` | `IDXGIOutput::GetDisplaySurfaceData` | `STAGING`、输出当前模式的格式（`GetDisplayModeList` 取）、CPU 读写 |
| `gdsd1-staging-bgra` | `IDXGIOutput1::GetDisplaySurfaceData1` | `STAGING`、`B8G8R8A8_UNORM`、CPU 读写 |
| `gdsd1-default-bgra` | `IDXGIOutput1::GetDisplaySurfaceData1` | `DEFAULT`、`B8G8R8A8_UNORM`，读回后 `CopyResource` 到 `STAGING` |
| `gdsd1-default-mode` | `IDXGIOutput1::GetDisplaySurfaceData1` | `DEFAULT`、输出当前模式的格式，读回后 `CopyResource` 到 `STAGING` |
| `gdsd-containing-bgra` | `IDXGIOutput::GetDisplaySurfaceData`，改用交换链的包含输出 | `STAGING`、`B8G8R8A8_UNORM`、CPU 读写 |
| `flip-discard-fullscreen` | 新建 `FLIP_DISCARD` 交换链（2 缓冲）进全屏后读 | `STAGING`、`B8G8R8A8_UNORM`、CPU 读写 |

- 只有格式是 `B8G8R8A8_UNORM` 的变体按字节比对五点（`points=n/5`）；其余格式只记 `hr`（`points=n/a`）。判据取第一个 `hr` 成功且五点全对的变体，`TEST` 行写出它的名字；`flip-discard-fullscreen` 的 `hr` 是进全屏之后读前缓冲的返回值，`SetFullscreenState(TRUE)` 本身成功（同一行里的 `fullscreen=1` 只在它成功之后才写），读前缓冲因运行库对翻转模型的限制返回 `0x887A0001`。
- 本板能到达驱动的读回是交换链的后备缓冲到 `STAGING` 的拷贝（`readback=displayable-buffer-staging`），在 `Present` 之前做：`DISCARD` 交换链交帧之后后备缓冲的内容未定义。前缓冲的变体全都到不了驱动时用它判 `PASS`。探针的输出行写作 `displayable-buffer`，但驱动日志里这次拷贝的源是后备缓冲：`CreateSharedResource` 的分配 `0x400009c0`，对应 `CreateResource` 的 `MiscFlags=0x8`、`BindFlags=0xa0`，不是 0x21 的可显示缓冲（开发板实测）。
- 开发板实测（30.0.1110.1336）：独占全屏时运行库经本驱动建的是共享可显示缓冲（`MiscFlags=0x20002`，分配私有标志 `F_DISPLAYABLE | F_NO_CPU_VISIBLE`，即 0x21），不是带 `F_SCANOUT`（0x8）的主表面。探针当时的目的面只带 `CPU_ACCESS_READ`，`IDXGIOutput::GetDisplaySurfaceData` 在运行库里返回 `DXGI_ERROR_INVALID_CALL`（`0x887A0001`），驱动日志里没有拷贝入口行、`CopyStage totals … gpu_readback=0`：读回没有到达本驱动。交换链的后备缓冲是另一份资源（`MiscFlags=0x8`、`BindFlags=0xa0`，按普通共享建、私有标志 0、CPU 可见），探针的读回拷的是它。
- 运行库的入口：同格式、同尺寸的直拷按 WDK 文档调 `ResourceCopyRegion`，不是 `pfnBlt`；`pfnBlt` / `pfnBlt1` 只用于转换、拉伸与多重采样解析。`ResourceCopyRegion` 只调驱动的 `resource_copy_region`，CPU 映射不了的 0x21 显示面与 `F_SCANOUT` 主表面由驱动经暂存资源处理；探针的读回拷的是后备缓冲（普通共享、CPU 可见）。
- 运行库对前缓冲读回的拒绝条件：输出必须处于独占全屏，目的面的要求见 `IDXGIOutput1::GetDisplaySurfaceData1` 的文档与 SDK 的 `um/DXGIMessages.h`。目的面尺寸与格式不必等于输出当前模式：两条读回自己会拉伸、缩小与转格式。
- `-fsfront` 的画面：整屏静止纯色，窗口类背景刷与清屏色同色，从窗口出现到退出全屏不变色、不移动（P0 防闪烁规则，见 [显示安全](../../../testing/display-safety.md)）。带 `-hold H` 时交第一帧之后在独占全屏里保持 H 秒，每 100 ms 清成同一底色再交一帧（分步行 `fsfront: hold in fullscreen`，结束时写 `fsfront hold <H> s: presents=<n> failed=<n> first_failure_hr=<hr>`），画面仍不变；保持段供截屏判据使用，见[截屏与录屏的测试](../../present/screen-capture/testing.md)。

- `copy_region`、`staging_upload` 与 `donotwait` 的拷贝都只调驱动的 `resource_copy_region`，日志有 `CopyEntry` 行。
- `donotwait` 的"忙"是否出现只打印，不进判据：拷贝排在上下文上，映射时可能还在画。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.2321 | `donotwait` 过。首次映射返回 `S_OK`，等了 9.1 ms，轮询 1 次；阻塞映射读对 |
| 2026-10-23 | 0.0.1023.206 | 缺省套里 `upload_sample`、`copy_region`、`staging_upload` 三项过 |
| 2026-10-24 | 0.0.1024.805 | 旧路径上 dwm 的拷贝经 GPU：`cpucopy switch: off …: qualified copies take the GPU (pipe->blit)`，`CopyDecision #1: ResourceCopyRegion: first ok -> gpu_blit: … 1920x1080x1 DXGI_FORMAT_B8G8R8A8_UNORM`。桌面正常。`-presentcaps` 的 1080p `CopyResource` 20 次，平均 1.129 ms、最大 5.950 ms，读回一致 |
| 2026-10-28 | 0.0.1028.242 | 虚拟显示器设备启用时，dwm 跨适配器读回翻页窗口的应用缓冲改经 GPU 中转：`CopyStage #1: ResourceCopyRegion: first gpu_readback`，源 `cpu_invisible=1`，`CopyStage totals … gpu_readback=113`，没有 `D3DKMTLock2` 失败；`d3d11probe -window` 的两个翻页窗口屏上取点通过，7/7。设备停用时同样 7/7 |
| 2026-11-10 | 30.0.1110.1336 | `fs_front` 不通过（ARM64、x86）：进全屏与 `Present` 成功，`GetDisplaySurfaceData failed, hr=0x887a0001`；探针进程的用户态日志里全屏缓冲是 `CreateSharedResource … displayable surface, flags 0x21`，`CopyStage totals … gpu_readback=0`，没有 `D3DKMTLock2` 失败行。原因是目的面只带 `CPU_ACCESS_READ`，运行库在调用驱动前回 `DXGI_ERROR_INVALID_CALL`；探针已改为 `CPU_ACCESS_READ \|
| 2026-11-10 | 30.0.1110.1831 | `fs_front` 不通过（ARM64、x86）：目的面已是 `STAGING`、`CPU_ACCESS_READ \|
| 2026-11-10 | 30.0.1110.2202 | `fs_front` 五点通过（ARM64、x86）：前缓冲六种变体与 `flip-discard-fullscreen` 都是 `hr=0x887a0001`；`TEST fs_front PASS 1920x1080 readback=displayable-buffer-staging center=0x1a1a1f corners=4/4`。读回那次拷贝的源是交换链后备缓冲（`MiscFlags=0x8`、`BindFlags=0xa0`，按普通共享建、私有标志 0、CPU 可见），分流记 `CopyDecision #1: ResourceCopy: first staging -> cpu_copy`，`CopyStage totals … gpu_readback=0`，没有 `Lock2` 失败行：CPU 拷贝本来就对，判据改看五点像素。panfrost 的 `read-back map trace` 记 `alloc=0x400009c0`，`Lock2` 成功。缺省套 `pass=8`、`-d3d111` `pass=6`，内核日志 E 0 |
| 2026-11-11 | 30.0.1111.35 | `fs_front` 通过（ARM64、x86），按现行判据：`TEST fs_front PASS 1920x1080 readback=displayable-buffer-staging center=0x1a1a1f corners=4/4`；读回那次拷贝 `CopyDecision #1: ResourceCopy: first staging -> cpu_copy`，`CopyStage totals … gpu_readback=0 gpu_upload=0 gpu_direct=0 refused=0`，没有 `Lock2` 失败行；内核日志 E 0。这一版只改了文档，缺省套与 `-d3d111` 没有重跑 |

- dwm 那一轮的用户态驱动日志没有留存；验证记录里 `cpucopy switch` 与 `CopyDecision` 两行的原文来自当时的开发板记录，按原样保留。
- `-presentcaps` 的两张纹理都是 2D、同格式、单采样、`DEFAULT`，满足 GPU 拷贝的条件。它经 GPU 是推断：探针的用户态驱动日志没有存档 `[推断]`。
- 板上未核的两项：缺省套 `copy_region` 经 GPU（验证记录里那一轮没有缺省套的记录）；回退开关打开时改经 CPU。这两项的判据仍是第 17 组单测。
- 映射失败上报只在设备移除时出现，板上没有留下这一行日志。该路径的判据是第 14 组单测。
