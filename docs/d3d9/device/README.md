---
id: D9-DEV
title: 设备与状态
paths: []
---
# 设备与状态

上级：[D3D9 用户态驱动](../README.md)。

本中模块管 D3D9 设备对象的一生：建设备时把运行时回调接到本项目的建屏幕与上下文路径、填好设备函数表；设备存续期间，渲染与采样状态、固定功能着色器的识别与常量经函数表进入设备。

## 下级模块怎样配合

- [设备创建与函数表](create/README.md)（`D9-DEV-CREAT`）：`pfnCreateDevice` 按五步建设备——版本门槛、收运行时回调前缀副本、建每设备一块 panfrost 屏、建 gallium 上下文、按处置表填满 140 项设备函数表。设备对象在这一步建出并填默认状态。
- [渲染与采样状态](state/README.md)（`D9-DEV-STATE`）：函数表里的状态入口。取值存进设备对象，绘制时转成混合、光栅化、深度模板三个 gallium 状态对象，只有裁剪矩形是设置时直调；映射见该模块。
- [固定功能](fixed-function/README.md)（`D9-DEV-FF`）：识别 d3d9.dll 运行时转换出的固定功能着色器，接变换与光照常量。识别判定在[翻译出口](../shaders/translate/README.md)（`D9-SHD-XLAT`）已实现，识别结果的用法见该模块。

共用的数据：设备对象 `D3D9Device`（`D3D9Private.h`）。建设备模块建出：运行时句柄（`hRTDevice`、`hRTAdapter`）、运行时回调表副本、适配器与设备回调、panfrost 屏指针与拆屏 cookie、gallium 上下文 `pipe`；渲染状态数组、纹理阶段状态数组、变换矩阵、视口、深度范围、材质与灯光表在建设备时填默认值，状态模块读写。

共用的规则：

- 未实现桩：设备函数表里处置为"未实现桩"的成员，第一次被调输出一行成员名（`WARNING: d3d9ddi: unsupported <成员名> -> E_NOTIMPL`），之后同一成员只计数，恒返回 `E_NOTIMPL`。判定在 `D3D9FuncTable.h` 的 `NotImplHit`，生成与填表在 `D3D9State.cpp`。
- 结构布局：D3D9 侧的头按编译档 WDDM1_3（`D3D_UMD_INTERFACE_VERSION_WDDM1_3`）编译，设备函数表按该档布局可见 140 个成员 [SDK: um/d3dumddi.h:3240-3397]。
- 屏与上下文：每设备一块屏，与 D3D10/11 前端同一条建屏路径（target 层的 `d3d10_create_device_screen` / `d3d10_destroy_device_screen`）；回调传输（`pan_wddm_xport_d3dddi.c`）用建设备收进来的回调前缀副本访问内核。

## pipe 访问锁与两条线程

d3d9.dll 把绘制与状态设置编进命令缓冲、由自己的工作线程执行；应用线程同时可以进 Lock/Unlock、释放着色器与呈现。两条线程共用设备对象里的同一个 gallium 上下文 `pipe`，panfrost 侧对它不做同步：绑定状态（`ctx->prog[]`、`rasterizer`、`blend`、`depth_stencil`、`vertex`）、ralloc 上下文与描述符池都不是线程安全的。

包 30.0.1107.944 的十一项驱动内访问违例（`c0000005`）就落在这里：全部是绘制途中读这些绑定状态或 ralloc 结点。最直接的证据是 `panfrost_emit_const_buf`：函数开头读 `ctx->prog[stage]` 并判空，又一次调用之后在 `shader = ctx->prog[stage]` 一句从同一位置重读，第二次读到无效值——同一线程不可能在两次读之间改变它。逐项落点见[实际程序](../testing/apps/testing.md#包-3001107944-的十一项-c0000005)。

u_blitter 的保存槽同样按上下文只有一份。u_blitter：gallium 的辅助模块，panfrost 用它以一次内部绘制完成清除与缩放拷贝。panfrost 的 `clear_render_target`、`clear_depth_stencil` 与 `blit` 在一次 pipe 调用里依次做五步：保存当前绑定、入口检查、绑定自己的状态、绘制矩形、按保存值恢复并把保存槽重置为占位值。当两条线程的这一过程交叠时，后进来的一方刚保存完，先进来的一方就恢复并重置了保存槽，后者的入口检查随即失败。开发板实测（Unigine Tropics，x86）：断言行 `Assertion failed: ctx->base.saved_vs != INVALID_PTR, file ../../src/mesa-b/src/gallium/auxiliary/util/u_blitter.c, line 574`，栈为 `D3D9Clear` → `D3D9ClearColorPipe` → `panfrost_clear_render_target` → `util_blitter_clear_render_target` → `blitter_check_saved_vertex_states`，线程起点在 `d3d9.dll`。断言关闭的构建不会中止，而是把占位值当作着色器绑回去。

`D3D9Device::pipe_lock` 是设备级可重入锁（Windows `CRITICAL_SECTION`，同一线程可重复进入），建设备时初始化、拆设备的最后一步删除。规则：凡调用 pipe 的入口都整段进锁（守卫 `D3D9PipeLockGuard`，在 `D3D9Private.h`）。

| 入口 | 进锁的原因 |
|---|---|
| `D3D9DrawDiffuse`（四个 Draw 入口共用的实现） | 整次绘制会翻译着色器、绑定并解绑三个状态对象与两个着色器、发描述符并提交 |
| `Lock` / `Unlock`（`LockAsync` / `UnlockAsync` 经它们） | 映射 / 释放 transfer，unmap 会进 pipe，读回后写回还会调 `resource_copy_region` |
| `CreateResource` / `OpenResource` / `DestroyResource`（`CreateResource2` 经 `CreateResource`） | 建删资源分 ralloc 与 BO，销毁前 flush |
| `Present` / `Present1` | 读回主表面（transfer map/unmap）并判呈现路径 |
| `DeleteShader`、`CreateVertexShaderFunc` / `CreatePixelShader` | 删 / 建翻译出的 CSO（顶点着色器的变体槽也在这里收），对着色器重翻时先解绑再删 |
| `GenerateMipSubLevels` | `util_gen_mipmap` 经 u_blitter 绑定并恢复一批状态 |
| `Clear`、`ColorFill`、`DepthFill` | 经 `clear_render_target` / `clear_depth_stencil`，即 u_blitter 的内部绘制 |
| `Blt`、`TexBlt`（`TexBlt1` 经 `TexBlt`） | 缩放、换格式与深度拷贝经 `pipe->blit`，即 u_blitter 的内部绘制 |
| `VolBlt`、`BufBlt`（`VolBlt1`、`BufBlt1` 经它们） | 体纹理上传与 `resource_copy_region` |
| `CaptureToSysMem` | 读回进 pipe |
| `Flush`、`Flush1`、`ResolveSharedResource` | flush 进 pipe |
| `SetScissorRect` | 设置时直接调 `set_scissor_states`；u_blitter 的内部绘制会保存并恢复这一项 |
| `CreateQuery`、`DestroyQuery`、`IssueQuery`、`GetQueryData` | 建删、开始结束与取结果都进 pipe，取结果会交掉写查询缓冲的批次。d3d9.dll 的批处理操作码里只有 `LH_BATCH_ISSUEQUERY`，建删与取结果由应用线程直接调用 [推断] |
| `OfferResources`、`ReclaimResources` | 让出经 pipe 交掉写这块资源的批次；收回改写资源的有效标记，绘制线程同时按它决定是否预载 |

- 不进锁的入口有三类。第一类是只写设备字段、不调 pipe 的状态设置入口（`SetRenderState`、`SetTexture`、`Set*Shader*` 等）。第二类是入口门：只读一个整卡复位状态标记。第三类是 `DestroyDevice`：它最后删除这把锁，运行时此时不再调用别的入口。
- 入口之间的嵌套调用（`LockAsync` 调 `Lock`、`CreateResource2` 调 `CreateResource`、`TexBlt1` 调 `TexBlt`）靠同一线程可重入，不会自锁。
- 锁内可能等 GPU 栅栏（`Unlock` 的 unmap、`DestroyResource` 的 flush、`Present`，以及 `Blt`、拷贝与 `Present` 读解码表面时在 3D 上下文上等这块表面的视频栅栏；解码表面的 `Lock` 另在 CPU 上等同一个值）。这些等的是已经提交的作业（视频栅栏的值在解码提交成功之后才记到表面上），GPU 不需要另一条线程再提交即可前进，因此不会与另一条线程的入口形成循环等待 [推断]。
- 开关 `RK_UMD_THREADLOG=1`：每次 pipe 入口换线程写一行 `d3d9ddi: pipe entry <入口> runs on thread <tid>`（同一线程连续调用不写）。板上用它确认哪些入口在应用线程；用这把锁之后仍以 `c0000005` 收场时，先看崩溃前最后一行换线程日志，再按新偏移重解。
- 单测 `d3d10umd_d3d9_pipe_lock`（`D3D9PipeLock_test.cpp`，注册在 `src/gallium/frontends/d3d10umd/meson.build`，x64 主机档运行）：被测的是真实的 D3D9 入口（经 `D3D9FillDeviceFuncs` 取函数表）与真实的 u_blitter（断言开着），pipe 是替身。两条线程用事件排定交叠：一条线程进入第一次内部绘制后等待，另一条线程在保存完绑定、入口检查之前发出信号。入口不进锁时，测试复现开发板上的同一断言文本与行号；进锁时两次内部绘制不交叠。资源形态按 Tropics 的 `CreateResource shape` 行输入（开发板实测）。

## DDI 返回失败时运行时怎样处理

d3d9.dll 把一批设备入口编进命令缓冲，由工作线程执行；任何一个入口返回失败码，运行时把该返回码记进设备的错误字段。运行时内部有一个等批函数：等这一批执行完，再把字段里的失败码交回并清 0。应用线程上下一个调用它的入口因此先等这一批完成，再把失败码交回应用；这个入口本身不再做它对应的驱动操作，`Present` 更不会调 `pfnPresent` / `pfnPresent1`。依据是电脑上 x64 `d3d9.dll` 10.0.26100.9549 的反汇编：

| 环节 | 反汇编所见 | 行为 |
|---|---|---|
| 工作线程记错误 | 判失败码，再按失败码取 `LH_BATCH_*` 名字写调试串 `User-mode driver failed a DDI call with opcode=%s in worker thread` | 日志与设备错误字段 |
| 错误字段 | 把失败码写进设备对象的错误字段 | 记下失败入口的 HRESULT |
| 同一批的后续入口 | 读错误字段，为负时跳到批处理的出口 | 失败之后这一批剩下的入口不再执行 |
| 等批并返回失败码 | 等批函数循环等这一批执行完，再读错误字段；非负时回 0，负数时把该字段清 0 并回非 0 | 调这个函数的应用线程入口把失败码交回应用；交回点随后清 0 |
| Present 的门 | `Present` 先调等批函数；回 0 时直接把 `S_OK` 交回应用。回非 0 时才读错误字段，负数时清零并原样返回该值 | 只有字段非负时才走到调 `pfnPresent1` 的分支 |
| Present 之外的同类入口 | 另有三个函数同样先调等批函数、再读对象里同一位置的错误字段 | [推断] 这些入口也会把同一失败码交回应用；对象归属与清零点没有逐处确认 |

等批函数是这个机制的关键：它自己不产生失败码，只把工作线程记下的字段按上面的规则交回并清 0。调用它的入口不止 `Present`：Present 之外还有几个入口采用同一形状（表中最后一行）。因此工作线程早先记下的失败码会在下一个调这个函数的应用线程入口上出现，不一定是 `Present`；日志只记录到达驱动的调用，应用层收到失败码的那一次没有记录。

对本驱动的要求：会被每帧调用的入口不能用"返回失败"报告不支持，否则整个设备的呈现被一个一直出现的失败挡住。本前端按"记一次原因 + 跳过这一笔 + 回 `S_OK`"处理这类情形（绘制见[翻译出口](../shaders/translate/README.md)的"没有着色器对的绘制"，Rename 见后面的"TrackMania 第一帧后退出"与"Rename"两节）。参数无效（`E_INVALIDARG`）与设备丢失/移除（`D3DDDIERR_DEVICEREMOVED`）不是"不支持"，仍按失败返回。

开发板实测（Tropics 60 秒逐步跟踪）：驱动收到 217 次 `DrawIndexedPrimitive`、0 次 `Present`、0 次 `Present1`、0 次 `Rename`；每笔绘制都因没有着色器对返回 `E_NOTIMPL`，程序的每次 `Present` 都收到 `0x80004001`（`E_NOTIMPL`）。600 秒的关键行日志里另有 1 次 `Rename` 的同类失败。

开发板实测（TrackMania 两次运行）：两次都在建全屏主表面之前有一行 `unsupported Rename -> E_NOTIMPL`；之后只有一次到达驱动的 `Present1`，`hr=0x00000000`；游戏在第一帧之后销毁设备并以退出码 0 退出，程序输出没有游戏自己的错误行。逐项对照、结论与上板判据见下一节。

卷纹理位块传输（`D3D9VolBlt`）有两条路径：`D3D9UploadVolumeTextureData` 把 CPU 数据传入带 pipe 资源的目标，`D3D9CopyVolumePipe` 在带 pipe 资源的两个资源之间拷贝。两条都要求至少一端有 pipe 资源；两端都是纯 CPU 资源时返回 `E_NOTIMPL`，写 `unsupported volume blit without pipe copy dst=… src=…`。Unigine 初始化时的体纹理是格式 26（`D3DFMT_A4R4G4B4`）。该格式映射到 `PIPE_FORMAT_B4G4R4A4_UNORM`（能力表按它报纹理与渲染目标），建资源时建 pipe 资源，这次 `VolBlt` 经 pipe 拷贝完成。会走到 `E_NOTIMPL` 的只有格式没有 pipe 映射的纯 CPU 资源；这类资源建立时另有一行 `unsupported CPU-only resource for unsupported format=…`。

### 失败码的记录行

应用收到失败码的那一次不经过驱动，入口里还有约 30 处参数核对直接返回 `E_INVALIDARG` 而不写原因。只靠各入口自己的原因行时，驱动日志里"没有失败行"不能说明驱动没有把失败码交给运行时。因此，设备函数表里每个有实现、返回 HRESULT 的入口外面恒套一层失败码包装（`D3D9DdiResult.h`，由 `D3D9State.cpp` 的 `D3D9FillDeviceFuncs` 填表时装上）。入口返回失败码（HRESULT 为负）时，包装写一行关键行：

```
DDI <入口名> returned hr=0x<返回码> owner=d3d9-ddi reason=entry-failed (failure #<n> of this entry; lines at failure 1, 2, 4, 8, ...; the runtime hands this code to the application at a later call)
```

- 计数按入口分开，多线程下用原子加。每个入口的第 1、2、4、8……次失败各写一行，其余只计数。
- 成功码不计，`S_FALSE` 这类正值也不计。
- 未实现桩不装包装：桩自己第一次被调时写 `unsupported <成员名> -> E_NOTIMPL`，之后只计数。返回 `void` 的入口没有失败码交给运行时，也不装。
- 包装缺省就装，不用开关。`RK_UMD_HEAPCHECK=1` 打开时，它套在堆校验包装外面。
- 这一行只写入口名与返回码，不写被拒的字段。字段与取值仍以各入口自己的原因行为准；没有原因行的参数核对，按入口名回到 `D3D9*.cpp` 里该入口的核对段判读。
- 板上判读：没有 `reason=entry-failed` 行，说明这一段时间里驱动没有把失败码交给运行时。不带这层包装的构建上，没有失败行不能作此结论。
- 单测在 `D3D9HeapCheck_test.cpp`：包装本身（成功码与 `S_FALSE` 不报，5 次 `E_INVALIDARG` 报 3 行，钩子为空时只计数），以及经真实填表的 `SetRenderState(State=7, Value=1, 设备句柄为空)` 在堆校验关与开两种情况下各报一行、返回码原样交回。

## TrackMania 第一帧后退出

开发板实测（`d9-apps.ps1 run trackmania -Trace`，两次运行的结论行相同）：驱动日志 495 行，第一帧前后各调用的读数如下。游戏在第一帧之后销毁设备、以退出码 0 退出，程序输出没有游戏自己的错误行。

### 与探针 `-fsreset` 的逐项对照

| 项 | TrackMania（加 `-Trace` 的运行） | `d3d9probe -fsreset`（x86） | 结论 |
|---|---|---|---|
| 运行时接口 | 先按 `Interface=7` 建一个设备，查 `GetCaps type=11`（`D3DDDICAPS_GETD3D7CAPS`）回 `E_NOTIMPL`，随即销毁；再按 `Interface=9` 建设备 | 只按 `Interface=9` 建一个设备 | 前一个设备是探测，不参与呈现；游戏随后正常建第二个设备并呈现一帧，这次失败不是退出的那一项 [推断]。驱动对类型 11 按 `D3DHAL_D3DEXTENDEDCAPS`（116 字节）从 `D3DCAPS9` 投影回答，见[能力与格式表](../loading/caps/README.md) |
| `GetDeviceCaps`（API 层） | 驱动日志只记 DDI `GetCaps`，API 层未见记录 | `GetDeviceCaps hr=0x00000000`，`Caps=0x00020000`、`Caps2=0xe0020000`、`DevCaps=0x001baff0`（探针输出） | 探针 API 的读取正常；TrackMania 一侧没有 API 层记录，只能与下一行的 DDI 应答对照。两处都是 `D3DCAPS9.DevCaps`：DDI 的 `dev` 由 `D3DDDICAPS_GETD3D9CAPS` 分支返回的 `D3DCAPS9` 取该字段（`D3D9Adapter.cpp` 的 `GetCaps` 与 `D3D9FillCaps`），探针打印的是 `GetDeviceCaps` 填进 `caps` 的 `caps.DevCaps`（`d3d9probe.c`）。TrackMania 的 `0x061bbff0` 与探针的 `0x001baff0` 数值不同，差异来源没有逐项查明 [推断] |
| `GetCaps` 的 D3D9 能力 | `caps=0x00020000 caps2=0xe0020000 dev=0x061bbff0 dev2=0x00000041 vs=0xfffe0300 ps=0xffff0300` | 同值 | 能力应答一致 |
| 格式、查询、Gamma | `FORMATCOUNT 43`、`QUERYCOUNT 5`、`QUERYDATA 20 B`、`GAMMA caps=0x1`、`FORMATDATA ms=0x89` | 同值 | 一致 |
| 查询的创建与完成 | 建 `EVENT`、`OCCLUSION`、`TIMESTAMP`、`TIMESTAMPDISJOINT`、`TIMESTAMPFREQ` 各一次；`TIMESTAMPFREQ` 回 1 GHz；第一帧后建 `EVENT` 查询，`GetQueryData complete=1` | 不建查询 | 到驱动的查询调用都成功，没有失败码 |
| 全屏主表面 | 2 份 1920×1080，`flags=0x00018881`、`primary=1`、`format=21`、`vidpn=0`；两份都 `scanout=1`，第一份有 `carries the Primary allocation bit` | 2 份同尺寸、同标志、`primary=1`、`format=22`、`vidpn=1`；同样 `scanout=1` 与 `Primary allocation` | 主表面形态一致；`VidPnSourceId` 与像素格式来自应用选的全屏模式，不是驱动给的失败 [推断] |
| 第一帧 | `Clear color=0xff000000`，16×16 目标 `Clear color=0xffffffff`，`Present1 flags=0x00000001 dst=0`，`hr=0x00000000` | 清中灰一帧，`Present1` 同标志、同目的，`hr=0` | 都到达驱动并成功 |
| 第一帧之前返回失败的入口 | `Rename` `E_NOTIMPL`（建全屏主表面之前） | 无（探针不调 `Rename`） | 唯一不同的一项 |
| 第一帧之后 | `CreateQuery EVENT`、`IssueQuery`、`GetQueryData complete=1`、四次 `Unlock`、`DestroyDevice`、退出码 0 | `GetDeviceCaps` 回 `0x00000000`，`TestCooperativeLevel` 10 秒内一直是 `0x00000000`，窗口与客户区都是 1920×1080 | 探针没有失败项，设备能继续运行；游戏在第一帧之后拆除，那个失败码已在第一帧之前交回 [推断] |

### 结论

工作线程把 `Rename` 的 `E_NOTIMPL` 记进设备错误字段（上一节）。这个失败码没有留到那一次 `Present1`：Present 的第一步调用等批函数读字段，字段非负才回 0、才走到 `pfnPresent1`，那一帧成功说明字段在这之前已经被某个入口交回并清 0。交回点在 `Rename` 与第一帧之间，[推断] 最可能是紧随其后的 `GetQueryData(OCCLUSION)`、两次 `Flush1`，或第一次提交绘制状态的那一批；日志只记录到达驱动的调用，应用层收到失败码的那一次没有记录，**交回点未查明**。设备在第一次 `Present` 之前唯一返回失败的入口是 `Rename`，游戏在第一次 `Present1` 之后紧接着销毁设备并以退出码 0 退出，因此把据以退出的那一项归到这次 `Rename` [推断]；不能排除游戏的网络检查与建档步骤自行退出（见[实际程序的测试](../testing/apps/testing.md)），`app-out` 没有游戏自己的输出，日志无法区分。

`Rename` 恒回 `S_OK`（见下一节），这条链因此断开：设备在第一次 `Present` 之前没有返回失败的入口，错误字段保持 0，第一帧的 `Present1` 与之后的查询、解锁都不会收到延后的失败码。主机能核对的部分在 `D3D9Lock_test.cpp` 第 7 组：按运行时的规则显式核对错误字段为 0、下一帧 `Present` 能到驱动，三条 `Rename` 计划都通过；返回 `E_NOTIMPL`（开发板实测的失败码 `0x80004001`）作为对照会被挡下。**游戏本身是否继续运行只能在开发板上判定**：驱动日志能证明没有失败码交给运行时，不能证明游戏不再自行退出。

第一帧前另有两处与固定功能有关的读数，驱动的处理是：类型 11 的能力查询按 D3D7 扩展能力回答（见上表第一行）；运行时的 `$FF` 像素着色器配已变换顶点、没有顶点着色器的那一笔绘制由前端生成顶点阶段，不跳过（见[渲染与采样状态](state/README.md#已变换顶点（POSITIONT）)）。开发板实测：日志有生成顶点着色器的一行，`$FF` 绘制的跳过行为 0；游戏仍只呈现 1 帧，在启动后 20～25 秒内以退出码 0 退出，驱动日志没有失败行。这几次运行的构建只按原因写限频行，没有"这个入口交回了失败码"的汇总行，所以没有失败行不能排除参数核对交出过 `E_INVALIDARG`。设备销毁时的那一行 `d3d9 exit trace:` 补上了这一项：它写这两个文件里各入口交回的失败码个数与最近一次失败的入口，`failures=0` 就说明这些入口一个失败码都没交过。

按这一行的两项读数往下推，驱动一侧能排除的到此为止：

- `failures=0` 且日志里没有 `reason=entry-failed` 行：第一帧之后驱动没有把任何失败码交给运行时。失败码包装覆盖了 140 项函数表里 139 个有实现、返回 HRESULT 的入口（含绘制、状态、建资源），所以"第一帧之后某个调用失败"这一条不成立。
- 行首 `state=ok`：运行时没有把设备置成丢失或移除，驱动也没有用状态门挡过入口，应用看到的 `TestCooperativeLevel` 只可能是 `S_OK`。`CheckDeviceState` 一类"设备还在吗"的答案因此不构成退出原因。
- 剩下的只有应用自己读到的东西：建设备时那一次 `GetCaps` 的应答（与探针 `-fsreset` 逐项相同，见上表；`DevCaps` 里 0x06000000 两位是未定义的位，运行时按自己的表清掉后再交给应用，两处读数因此不同）与第一帧的画面本身。这两项在主机上判不了，要开发板读数。
- 这两项都进 run 输出：`d9-apps.ps1` 的 `Select-UmdExcerptLines` 把驱动写的那一行 `GetCaps D3D9 caps=… caps2=… dev=… dev2=… vs=… ps=…` 单独留在输出的 `umd:` 段里（它出现在 `CreateDevice` 之前，原先被前 12 行设备行挤掉），`run -SnapAtSec <秒>` 另用包根的 `capprobe.exe` 把那一帧的画面截成 PNG 存进输出目录并在输出里写一行 `snap:`（判定见 `capprobe` 的 `TEST cap_<截法>`）。据这两项判：caps 的六个数与探针的差异是运行时清位造成的还是驱动回答本身就不同，画面是黑帧、商标画面还是主菜单。
- 上板要取的两项：第 15 秒那次窗口采样里还有没有游戏窗口（前台是不是系统提示），以及本进程到内核的呈现次数。切片 `D9-DEV-CREAT:trackmania` 把这两项判成 PASS/FAIL，并把驱动日志、窗口列表、引擎日志、对话框与截帧的行一起记进输出。游戏自己的"网络检验"对话框由 `run` 的自动确认过掉（见[实际程序的测试](../testing/apps/testing.md)），过了它才是本节的"第一帧之后退出"。

### 上板判据

切片 `D9-DEV-CREAT:trackmania`（`create/board-checks.psd1`）跑的就是下面这条命令，只把时限收到 30 秒：
判两件事——第 15 秒那次窗口采样里还有游戏窗口（`window15`）、本进程到内核的呈现次数大于 1（`presents`）。
驱动日志与窗口列表只记录，供下表逐条判读。手工运行时用：

```
pwsh -NoProfile -File tools\board\d9-apps.ps1 run trackmania -Reserved -Trace -TimeoutSec 240 -WinListAtSec 5,10,15
```

- 呈现次数不少于 10（`D3D9Present count final #` 不小于 10），日志里没有 `unsupported Rename -> E_NOTIMPL`。
- 每次 `Present1` 的 `hr` 都是 `0x00000000`，且第一帧后仍有 `Present1` 到达驱动。
- Linkr 截图看到主菜单画面。
- 仍在第一帧后退出时，按下列次序判读：
  1. 查 `d3d9 exit trace:` 行（设备销毁时紧跟 `D3D9Present count final #` 写的一行）。行首是销毁时刻的设备状态 `state=ok|lost|removed`（`D3D9Lost.h` 的 `DeviceStateName`）：`state=ok` 说明运行时没有把设备置成丢失或移除，之后的入口也没有被状态门挡过，应用看到的 `TestCooperativeLevel` 不可能不是 `S_OK`；`state=lost|removed` 时驱动自己挡过入口，按 `device lost`／`device removed` 行里的 `source=` 查。其后是销毁设备之前那几个入口与交回运行时的返回码：`failures=0` 说明这一段时间里驱动没有把任何失败码交给运行时，程序是照自己的判断退出的，与驱动返回码无关；`failures` 非 0 时行里带 `last failure: <入口> hr=0x… at step <k>`，按那个入口查（`Present`、`Present1`、`Rename`、`Lock`、`Unlock`、`LockAsync`、`UnlockAsync`、`GetPitch`、`Flush1` 与 `D3D9Query.cpp` 的 `CreateQuery`、`IssueQuery`、`GetQueryData` 都在其中）。行由 `D3D9Resource.cpp` 的 `D3D9ExitStep` 记、`D3D9PresentCountFinal` 写出，判定是 `D3D9Lock.h` 的 `ExitTraceFormatWithState`，单测 `D3D9Lock_test.cpp` 第 10 组（含四个状态取值）。这一行连同 `D3D9Present count final #` 由 `d9-apps.ps1` 的 `Select-UmdExcerptLines` 摘进 run 输出，不必再打开输出目录里的用户态日志全文。
  2. 查日志里的 `reason=entry-failed` 行。有这一行时，驱动在该入口交出了失败码，按入口名查原因。
  3. 第 1、2 条都没有失败时，原因不在驱动交出的失败码上。查 run 输出的 `winlist` 行：第 5、10、15 秒的前台窗口是不是系统提示（防火墙询问、`TmForever Network check` 等，见[实际程序的测试](../testing/apps/testing.md)）。
  4. 查 `proc watch` 行的退出时刻与 1001 事件行的 `wer event=` 与 `p1=`～`p4=`，确认进程是自行退出还是被系统结束。
- `d3d9 exit trace:` 里的入口是这两处：`D3D9Resource.cpp` 的 `D3D9ExitStep`（`Present`、`Present1`、`Rename`、`Lock`、`Unlock`、`LockAsync`、`UnlockAsync`、`GetPitch`、`Flush1`）与 `D3D9Query.cpp` 的 `D3D9QueryExitStep`（`CreateQuery`、`IssueQuery`、`GetQueryData`，`S_FALSE` 也照记）。
- 只留最近 6 个入口：`last:` 后面最多 6 项（`EXIT_TRACE_ENTRIES`），更早的只计入 `steps=`；`last failure:` 那一项不受 6 项限制，记的是整段里最近一次返回负 HRESULT 的入口。

## Rename

`pfnRename` 是 `D3DDDI_DEVICEFUNCS` 基础段的末项 [SDK: um/d3dumddi.h:3340]，`D3D9FuncTable.h` 第 99 项。入参 `D3DDDIARG_RENAME` 有 `hResource`、`SubResourceIndex`、`hCookie`（`LockAsync` 返回的改名分配句柄）、`GpuVirtualAddress` [SDK: um/d3dumddi.h:661-669]。

运行时的用法 [网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_rename]：

- 程序对资源做带 `Discard` 的锁、驱动在 `pfnLockAsync` 里返回了 `hCookie` 之后，运行时用 `Rename` 通知驱动"从这一刻起，该资源/子资源的所有绘制改用 `hCookie` 指的分配"。
- 每次成功且带 `Discard` 的 `LockAsync` 之后至多一次；多处理器机器上从工作线程调用（不是应用线程）。
- 返回 `S_OK` 表示已切换；文档只列 `E_OUTOFMEMORY` 为失败码。

运行时把它编成命令缓冲的 `LH_BATCH_RENAME` 操作码：x64 `d3d9.dll` 10.0.26100.9549 的操作码名字表里它是第 49 项，工作线程经设备函数表的 `pfnRename` 调出（[推断] 同一版本 ARM64X 版未逐条核对）。

本前端的实现：`D3D9LockAsync`（`D3D9Resource.cpp`）不做真正的改名——映射当前分配、`hCookie` 恒置 NULL。因此 `Rename` 没有可切换的分配：`D3D9Rename` 收到通知后核对资源在不在句柄表、`hCookie` 是不是本前端发过的，异常形态各写一次原因（`reason=resource-not-in-handle-table` / `reason=cookie-not-issued`，动作 `keep-current-allocation`），**恒回 `S_OK`**。`device` 或 `data` 为空时单独记一次 `reason=missing-argument`，回 `E_INVALIDARG`；参数无效不算"不支持"，仍按失败返回，见上一节"对本驱动的要求"。返回失败会被运行时记成设备错误并从 `Present` 交回应用（见上一节）。判定是 `D3D9Lock.h` 的 `PlanRename`，单测在 `D3D9Lock_test.cpp` 第 6 组；`RenameHrFor` 只是把 `D3D9Rename` 的返回码抽成纯函数供第 7 组核对，运行时行为由 `D3D9Rename` 完成，恒回 `S_OK`；回归单测与 TrackMania 对照见上一节的开发板实测与结论。TrackMania 也调用 `Rename`，它的读数与 `Rename` 是否影响它退出见上一节的开发板实测与结论。

[固定功能](fixed-function/README.md)一节说的"运行时代转固定功能"不受影响：Rename 与固定功能无关，它只处理 `LockAsync` 的改名分配。

边界：

| 不管什么 | 归谁 |
|---|---|
| 资源建毁、Lock、位块传输 | [资源与传输](../resources/README.md)（`D9-RES`） |
| 着色器字节码翻译与常量上传 | [着色器翻译](../shaders/README.md)（`D9-SHD`） |
| 呈现、全屏与设备丢失 | [呈现与全屏](../present/README.md)（`D9-PRES`） |
| 适配器级打开与能力查询 | [加载与适配器](../loading/README.md)（`D9-LOAD`） |
| 屏的建拆实现与回调传输 | [用户态公共层 › kmod Windows 后端](../../umd-common/kmod-win/README.md)（`UMC-KMOD`） |

## 依赖与被依赖

- 依赖：[加载与适配器](../loading/README.md)（`D9-LOAD`）——设备函数表由 `OpenAdapter` 填的适配器函数表进入，建设备发生在打开适配器之后；建屏幕路径与回调传输归 `UMC-KMOD`。
- 被依赖：[资源与传输](../resources/README.md)（`D9-RES`）与[着色器翻译](../shaders/README.md)（`D9-SHD`）的入口都是本模块填进函数表的成员；[呈现与全屏](../present/README.md)（`D9-PRES`）使用设备对象。

## 本目录的文件

只有本文件；下级模块见下面的目录。

## 下级模块

<!-- docs-tree:begin -->
- [设备创建与函数表](create/README.md)（`D9-DEV-CREAT`）：建设备时接本项目的屏幕与内核回调；函数表无空项，未实现项计数。
- [渲染与采样状态](state/README.md)（`D9-DEV-STATE`）：渲染、采样、纹理阶段状态与视口裁剪转成 gallium 状态对象。
- [固定功能](fixed-function/README.md)（`D9-DEV-FF`）：识别运行时代转的固定功能着色器；传递变换与光照所用的常量。
<!-- docs-tree:end -->

## 术语

| 术语 | 定义 |
|---|---|
| 设备函数表 | `D3DDDI_DEVICEFUNCS`：运行时建设备后调用的驱动入口集合 |
| 处置表 | 函数表每个成员记一行"有实现"或"未实现桩"的清单（`D3D9FuncTable.h` 的 `D3D9_DEVICE_FUNCS`） |
| 回调前缀 | 运行时设备回调表开头连续的一段函数指针，回调传输按它访问内核 |
| cookie | 建屏入口提供的标记，区分 panfrost 屏与软件屏，拆屏时传入拆屏入口 |

其余术语见[上级文档](../README.md#术语)。
