# 硬件呈现的参考

本文件写硬件路线的环境变量与日志行。

## 开关

| 名称 | 取值 | 缺省 | 生效时机 | 说明 |
|---|---|---|---|---|
| `MESA_VK_WSI_DEBUG` | 逗号分隔的调试串，`sw` 是其中一个 | 不设 | 建 WSI 时读一次 | `sw` 强制软件路线：设备级建立什么都不建，日志原因写 `MESA_VK_WSI_DEBUG=sw forces the software path`。取值为 `sw` 时 `wsi->sw` 为真，软件路线的栅栏等待由公共层完成，WSI 不再等第二次 |
| `MESA_VK_WSI_DEBUG=frames` | 同一个调试串里的一项，可与别的项并列（例如 `frames,copysync`） | 不设 | 同上 | 硬件路线每次 `Present1` 之后写一行帧记录；帧序核对的结果不是"正常"或"第一帧"时另写一行原因。见下文"帧记录与帧序" |
| `MESA_VK_WSI_DEBUG=copysync` | 同上 | 不设 | 同上 | 硬件路线每帧在 `CopyResource` 与 `End` 之后、`Present1` 之前等这次拷贝在 GPU 上完成。只用于诊断，不是修法。进程第一次生效时写一行 |

- `MESA_VK_WSI_DEBUG=sw` 的作用点是 `wsi->sw`：它的值是选项里的 `sw_device` 或调试串里的 `sw`。Vulkan 驱动传 `sw_device` 为假，因此强制软件路线只靠这个环境变量。
- `frames` 与 `copysync` 只在硬件路线（`chain->dxgi11` 非空）上检查；软件路线与 dozen 的 DXGI 路线不读它们。两项都可以不设，缺省时每帧路径与没有这两个开关时逐条相同。
- `copysync` 的等待加在每帧一次的 CPU 上，会拖慢呈现；它换来的读数只有"回退是否消失"一项。切片 `VK-WSI-HDR:stutter-diag` 的诊断步骤用完即去掉。

## 日志行

日志写在进程的标准错误。原因文字用英文：程序输出经 ssh 传回时中文会乱码。

### 选路与退回

格式：

```
wsi: <对象>: present path <d3d11|software>, reason: <原因文字>, step result 0x%08x, session <会话号> (this reason <次数> times)
```

| 字段 | 含义 |
|---|---|
| 对象 | `device`：第一次建链时的设备级选路；`swapchain`：硬件路线建链失败后的退回 |
| present path | `d3d11` 或 `software` |
| reason | 原因文字，取值见下表；`none` 表示每一步都通过 |
| step result | 失败那一步的返回码，按 32 位十六进制；会话 0 那一条记的是会话号 |
| session | 进程会话号 |
| this reason N times | 这条原因在本进程里累计出现的次数 |

板上的原文两例：硬件路线通过的一条，强制软件路线的一条。

```
wsi: device: present path d3d11, reason: none, step result 0x00000000, session 1 (this reason 1 times)
wsi: device: present path software, reason: MESA_VK_WSI_DEBUG=sw forces the software path, step result 0x00000000, session 1 (this reason 1 times)
```

依据：第一行见 （开发板实测），第二行见 （开发板实测）。两行都出现在 `vkCreateSwapchainKHR` 的位置，不在枚举物理设备的位置。

| 原因枚举 | 原因文字 |
|---|---|
| `WSI_WIN32_REASON_NONE` | `none` |
| `WSI_WIN32_REASON_FORCED_SOFTWARE` | `MESA_VK_WSI_DEBUG=sw forces the software path` |
| `WSI_WIN32_REASON_SESSION0` | `session 0 cannot present` |
| `WSI_WIN32_REASON_NO_DEVICE_LUID` | `the physical device does not report a device LUID` |
| `WSI_WIN32_REASON_NO_VULKAN_IMPORT` | `the Vulkan driver does not import D3D11 shared textures` |
| `WSI_WIN32_REASON_DXGI_FACTORY` | `DXGI factory creation or adapter lookup by LUID failed` |
| `WSI_WIN32_REASON_DCOMP` | `DirectComposition device creation failed` |
| `WSI_WIN32_REASON_D3D11_DEVICE` | `D3D11 device creation failed` |
| `WSI_WIN32_REASON_WARP` | `the adapter gave a WARP device` |
| `WSI_WIN32_REASON_COMPOSITION_SWAPCHAIN` | `CreateSwapChainForComposition failed` |
| `WSI_WIN32_REASON_DCOMP_TARGET` | `DirectComposition target or visual setup failed` |
| `WSI_WIN32_REASON_SHARED_TEXTURE` | `D3D11 shared texture creation failed` |
| `WSI_WIN32_REASON_SHARED_HANDLE` | `shared texture NT handle creation failed` |
| `WSI_WIN32_REASON_VULKAN_IMPORT` | `importing the NT handle into Vulkan failed` |

原因未知（枚举越界）时写 `unknown`，且不参与计数。

### 每帧呈现路径的问题

格式：

```
wsi: present: <原因文字>, result 0x%08x (this reason <次数> times)
```

| 原因文字 | 出现条件 |
|---|---|
| `the D3D11 event query for a swapchain image did not complete` | 建事件查询失败，或查询返回失败 |
| `GetBuffer on the composition swapchain failed` | 取后备缓冲失败 |
| `Present1 failed` | `Present1` 返回其它失败；设备移除与显存不足另有返回码，不写这一行 |

等交换链图像上一次的拷贝完成时另有三种行，格式：

```
wsi: present: D3D11 copy of swapchain <链地址> image <序号> after <毫秒> ms: <处理>; GetData 0x%08x, GetDeviceRemovedReason 0x%08x (this reason <次数> times)
```

| 处理 | 出现条件 | 结果 |
|---|---|---|
| `still pending, waiting until it completes or the device is removed` | 已等待满 2 s，设备未移除 | 继续等，不改变结果；每次等待最多写一行 |
| `not complete at the acquire timeout, returning VK_TIMEOUT or VK_NOT_READY and keeping the image idle` | 取图像时到了应用给的截止时刻 | 取图像返回 `VK_TIMEOUT`，`timeout` 为 0 时返回 `VK_NOT_READY`；图像放回空闲 |
| `the D3D11 device is removed, returning VK_ERROR_DEVICE_LOST` | `GetDeviceRemovedReason` 返回失败值，或 `GetData` 返回设备移除类错误 | 返回 `VK_ERROR_DEVICE_LOST`，并记进链的状态 |

`GetDeviceRemovedReason` 只在 `GetData` 没有返回 `S_OK` 时查询；设备未移除时是 `0x00000000`。

窗口改尺寸另有一行，格式：

```
wsi: present: the window client area is %ux%u, the swapchain is %ux%u, returning VK_SUBOPTIMAL_KHR (this reason <次数> times)
```

### 帧记录与帧序

两个诊断开关各有一组行，都只在设了 `MESA_VK_WSI_DEBUG` 时出现。

`frames` 每一帧写一行：

```
wsi: frame <帧号> image <图像序号> backbuffer <后备缓冲序号>/<缓冲数> copy_wait_us <微秒> present_us <微秒> present1 0x%08x last_present_count <次数> stats <PresentCount>,<PresentRefreshCount>,<SyncRefreshCount> qpc_us <微秒>
```

| 字段 | 含义 |
|---|---|
| 帧号 | 这条链从 1 起数的第几次呈现 |
| 图像序号 | 这一帧的 Vulkan 交换链图像序号 |
| 后备缓冲序号 / 缓冲数 | 拷贝之前 `GetCurrentBackBufferIndex` 的值；分母是 `DXGI_SWAP_CHAIN_DESC1.BufferCount`，即合成交换链的缓冲数（`MAX2(minImageCount, 2)`） |
| `copy_wait_us` | 这张图像上一次在取图像时等拷贝完成的微秒数；没有等过是 0 |
| `present_us` | `Present1` 这一次调用的微秒数，不含转交元数据 |
| `present1` | `Present1` 的返回值，按 32 位十六进制。`0x087a0001` 是遮挡状态，算成功 |
| `last_present_count` | `GetLastPresentCount`，即 `Present`/`Present1` 被调用过的次数 |
| `stats` | `GetFrameStatistics` 的 `PresentCount`、`PresentRefreshCount`、`SyncRefreshCount` |
| `qpc_us` | 这一帧写日志时的 `QueryPerformanceCounter`，换算成微秒。与 `vkswap -trace` 的 `qpc_us`、`capprobe -track` 的 `qpc_us` 是同一个时钟，三处的行按时刻对齐 |

读不到的字段写 `-`。900 帧约 100 KB，只在诊断时打开。

帧序核对按下列次序取第一个成立的结果；结果不是"正常"或"第一帧"时另写一行：

```
wsi: frame order: swapchain <链地址> frame <帧号>: <原因文字> (previous backbuffer <b0>, this backbuffer <b1> of <n>; previous present count <c0>, this <c1>; previous stats present count <s0>, this <s1>) (this reason <k> times)
```

| 序号 | 条件 | 原因文字 | 这一行写不写 |
|---|---|---|---|
| 1 | 没有上一帧 | `first frame` | 不写 |
| 2 | 上一帧的 `Present1` 失败，或两帧的缓冲数不同（`ResizeBuffers` 之后） | `no judgement after a failed Present1 or a buffer count change` | 写，按次数 |
| 3 | 这一帧的后备缓冲序号不是上一帧加一对缓冲数取模 | `the back buffer index is not the previous one plus one` | 写，按次数 |
| 4 | 两帧都取到 `GetLastPresentCount`，而这一帧不是上一帧加一 | `GetLastPresentCount is not the previous one plus one` | 写，按次数 |
| 5 | 两帧都取到帧统计，而这一帧的 `PresentCount` 小于上一帧 | `the frame statistics PresentCount went backwards` | 写，按次数 |
| 6 | 其余 | `normal` | 不写 |

- "按次数"与本节其余原因行相同：同一判定值第一次、第 10 次与 100 的倍数次写，其余只累加计数。
- 判定次序的理由：上一帧 `Present1` 失败时后备缓冲没有前移，先判"重新开始"可以免得每帧都报跳号；后两项只在前面的都正常时才看。
- 第 3 行的依据是"flip 模型每次呈现之后后备缓冲序号前移一个"。本机取得的 DXGI 文档只写到 `GetCurrentBackBufferIndex` 返回当前后备缓冲的序号，没有这一句：`[参考: ext-src/ms-vk-hdr-refs/nf-dxgi1_4-idxgiswapchain3-getcurrentbackbufferindex.md:54-62]` 只有"返回当前后备缓冲的序号"，`[参考: ext-src/ms-dxgi-swapchain/dxgi-flip-model.md:51]` 只写到运行时轮换成为前台的那一张缓冲的句柄。因此这一项出现时先核读数，再断定是 WSI 自己的次序错。

`copysync` 生效时进程第一次写一行：

```
wsi: MESA_VK_WSI_DEBUG=copysync: every frame waits for its D3D11 copy to finish before Present1 (diagnostic; adds one CPU wait per frame)
```

### 每帧路径上另三个模块的行

硬件路线的每帧路径还会写出三组行，细节在各自的参考里：

| 行 | 格式的开头 | 见 |
|---|---|---|
| HDR 元数据没有转交或转交失败 | `wsi: present: HDR metadata for swapchain …` | [HDR 与 10 位交换链的参考](../hdr/reference.md) |
| 呈现等待的停滞、限速放行、多余置位与取置位失败 | `wsi: present: swapchain <链地址> present wait: …` | [呈现标识与等待的参考](../present-wait/reference.md) |
| 全屏独占的选链、取得、放掉、丢失、接管与销毁 | `wsi: swapchain <链地址> full screen exclusive: …` | [全屏独占的参考](../fullscreen-exclusive/reference.md) |

### 原因计数

- 同一原因只写第一次；第 10 次与 100 的倍数次再写一行，并附带累计次数，其余只累加计数。
- 计数是进程级的一份，按原因分，不按对象分。选路的计数、每帧路径的计数与等拷贝的计数各自独立。
- 每个调用点有自己的键：同一段文字出现在两个出口时（例如"这段链没有取得独占"在放掉与呈现前判定各出现一次），两个出口各计各的次数，一个出口写过不会挡掉另一个。
- 上表三组行也按原因分键，键的数量与文字见各自的参考。
- 计数没有清零的地方，随进程退出消失。
