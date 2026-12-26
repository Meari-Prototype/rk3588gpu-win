# blit 交换链的外部规则

这里写 D3D 运行时、GDI 与内核一侧对 BitBlt 交换链的规则。本项目的做法见 [README.md](README.md) 与 [design.md](design.md)。

## D3D 运行时

呈现标志位、`pfnBlt` 的标志、旋转取值与函数表版本的规则，见 [D3D 运行时 › 呈现与交换链的 DDI 规则](../../../external/d3d-runtime/present-ddi.md)。11.1 接口给的是 DXGI 1.2 表，因此驱动同时取得 `pfnBlt` 与 `pfnBlt1`。

| 规则 | 内容 | 依据 |
|---|---|---|
| 窗口应用的帧走共享资源呈现路径 | 驱动不报"无重定向"之后，运行时改用共享资源呈现路径与 dwm 通信 | [推断] |
| Blt 类呈现变成内核呈现 | 运行时把 Blt 帧变成内核呈现，标志为 Blt、源矩形有效、呈现计数有效、重定向 blt，呈现历史记录的类型是重定向 blt | [推断] |
| 内核要为它取 DMA 缓冲 | 这种呈现让内核在应用的上下文上取 DMA 缓冲，并叫内核驱动把后备缓冲 blt 进窗口的重定向面 | [推断] |

## 内核与 GDI

| 规则 | 内容 | 依据 |
|---|---|---|
| 登记过的上下文采用 GPU 拷贝 | 普通上下文登记过拷贝模板时，内核在应用自己的队列上执行拷贝流，参数块与三条指令写进这次呈现的 DMA 缓冲 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub`、`driver/dispout_pblt.c` |
| 没登记的普通上下文 | Blt / 颜色填充回 `STATUS_NOT_SUPPORTED`，原因记为 `blt/fill on a non-null context` | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| 只有空上下文的 Blt 会被执行 | 空上下文（开机与 GDI 路径）的 Blt 由 CPU 在之后的空提交里完成 | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub`、[blit 与颜色填充类 Present](../../../display/present/blt-present/README.md) |
| 显示路径没开时 | Blt 类呈现一律回 `STATUS_NOT_SUPPORTED` | `driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |
| `pDXGIContext` 是什么 | 头文件只写作不透明值，原样交给交帧回调 | `[SDK: um/dxgiddi.h:91、:514]` |
| 1.0～1.3 表下的 `pDXGIContext` | 运行时填好的内核呈现结构 `D3DKMT_PRESENT` 的地址，`hWindow` 在偏移 8。板上 11.1 接口（1.2 表）下 dwm 收到 `0x000000FD70CFD0E8` 一类的地址，窗口应用按它取到窗口 | 开发板实测；1.3 表同一读法见 `[参考: virtio-win-mesa/src/gallium/frontends/d3d10umd/DxgiFns.cpp:332-334、:1013]` |
| 1.4 起的表下的 `pDXGIContext` | 运行时传序号，不是地址。板上 2.6 接口（1.6.1 表）下 dwm 依次收到 `1`、`2`、`3`；当地址读 `hWindow` 即访问冲突 | 开发板实测 |
| 用户态最低地址 | `0x10000`；小于它的非零值在任何表上都不是地址 | `[SDK: km/ntddk.h:6610]` |
| 内核核对拷贝尺寸 | 登记过拷贝模板的上下文上，源与目的矩形大小不同（要拉伸）或格式不接时，内核回 `STATUS_NOT_SUPPORTED`，日志 `disp.pblt: reject … stretch blt` | `driver/dispout_pblt.c` 的参数块计算、`driver/dispout_calc.c` 的 `RKG_DISP_PBLT_E_STRETCH` |
| 32 位 DIB 的行距 | 紧凑行距按 `((w*32+31)/32)*4` 算，与驱动的对齐行距不同 | `DxgiFns.cpp` 的 `PresentGdiBlt` |
| 32 位 DIB 的字节序 | `BI_RGB` 的 32 位内存序是蓝、绿、红、未用；只有 `B8G8R8A8` 族能直接用 | `DxgiFns.cpp` 的 `PresentGdiBlt` |
| 10 位源要先转换 | 32bpp `BI_RGB` 每通道 8 位。`R10G10B10A2` 的源必须先缩到 8 位，再按 B,G,R,X 排 | `UmdPolicy.h` 的 `Rgb10A2ToBgrx` |
| 负高度 | 位图高度取负值表示自上而下，与纹理的行序一致 | `DxgiFns.cpp` 的 `PresentGdiBlt` |
| `StretchDIBits` 的返回值 | 返回拷贝的行数；0 表示失败。`GDI_ERROR` 只对 JPEG / PNG 源出现 | `DxgiFns.cpp` 的 `PresentGdiBlt` |
| 适配器没有可翻的显示 | 板上适配器是 `WDDM render-only`（见 [D3D 运行时 › 呈现与交换链的 DDI 规则](../../../external/d3d-runtime/present-ddi.md)），帧要么经用户态读回，要么经 IDD 取走 | 开发板实测、`driver/ddi_disp.c` 的 `RkgDxgkPresentStub` |

- 窗口应用的 Blt 帧在板上带 `Flags=0x1`、`hDst=0`、源 `0x8 / 0xa0`，每帧一次，没有轮换（开发板实测）。这种帧在用户态满足 [design.md](design.md) 的"GPU 交帧的选路"六项条件时改为采用 GPU 交帧；其余帧仍回 `STATUS_NOT_SUPPORTED`，由用户态退 GDI 读回。
