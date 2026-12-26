---
id: D9-TEST-PROBE
title: d3d9probe
paths:
  - mesa/tests/d3d9probe/d3d9probe.c
  - mesa/tests/build-tests.ps1
---
# d3d9probe

`d3d9probe` 是 D3D9 用户态驱动的功能探针：按模式获得 D3D9 对象、建 HAL 设备、渲染、读回像素、交帧，并在屏上取点判帧有没有上屏。首行输出 `d3d9probe <版本> mode=<模式>`，每项打印 `TEST <项> PASS|FAIL|SKIP`，末行打印 `RESULT pass=<n> fail=<n> exit=<码> mode=<default|9on12|warp|mpo|ropt|wpftier> adapters=<n>`。前置判据不通过时，依赖它的项记 SKIP，不计入 pass 与 fail。

## 职责

- 负责：不改驱动时记录 D3D9 运行时与本驱动的现状与判定——建设备、着色器与固定功能渲染、多灯光与雾、纹理采样、渲染状态、常量与实例化、查询（事件、遮挡、时间戳）、D3D9Ex 共享纹理的跨进程与 D3D11 双向打开、叠加能力与呈现时长的两侧对照、9_3 设备的上传与丢弃及其与 WARP 的对照、D3D9Ex 的单色卷积核与一位表面、全屏独占与换模式、设备移除后的返回码、读回、屏上取点、WPF 渲染层级。可见模式画什么与防闪烁登记见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。
- 不负责：回归中的调用与判定，归[回归与实际程序](../apps/README.md)（`D9-TEST-APPS`）；驱动侧行为的解释归各驱动模块（读回差异看[渲染与采样状态](../../device/state/README.md)与[D3D9 专有语义](../../shaders/semantics/README.md)，交帧失败看[窗口呈现](../../present/windowed/README.md)）。

## 获得 D3D9 对象的方式（互斥，一次只用一种）

| 方式 | 建对象要经的调用 | 说明 |
|---|---|---|
| 缺省 | `Direct3DCreate9Ex(D3D_SDK_VERSION)` | 经系统按适配器选的用户态驱动 |
| `-9on12` | 先 `D3D12CreateDevice`（功能等级 11_0），再 `Direct3DCreate9On12Ex` | 板上 D3D12 驱动未就位时，`D3D12CreateDevice` 的返回码就是记录项 |
| `-warp` | `IDXGIFactory4::EnumWarpAdapter` 建 D3D12 WARP 设备，再 `Direct3DCreate9On12Ex` | 不需要 GPU 厂商驱动，是电脑上验证探针自身逻辑的自检路 |
| `-wpftier` | 不建 D3D9 对象，经 Windows PowerShell 读 WPF 的渲染层级 | 判据只有 PowerShell 退出码与能否解析出层级；层级值（0/1/2）是记录项 |

- `-warp` 经 D3D9On12 而不让 D3D9 直接用 WARP 的原因：`d3d9.dll` 枚举适配器时不列软件适配器，程序又没有选适配器的接口；唯一入口是应用兼容性数据库的 `ForceWARP` 行为，探针不改系统兼容性设置。

## 选哪个 D3D9 适配器

取得 D3D9 对象后，探针先选一个适配器，各子命令都在它上面建设备、查询能力、取显示模式。选法：

| 模式 | 选法 | 输出行里的 `reason=` |
|---|---|---|
| 缺省 | 驱动名含 `rk3588gpu_umd` 的第一个适配器（本 GPU） | `driver-rk3588gpu_umd` |
| 缺省，没有本 GPU | 厂商号不是 0x1414（微软的软件适配器）的第一个适配器（电脑上的独立显卡） | `first-non-microsoft-vendor` |
| 缺省，都没有 | 0 号适配器 | `no-hardware-adapter-adapter-0` |
| 缺省，只有一个适配器 | 0 号适配器 | `only-adapter` |
| `-9on12`、`-warp` | 0 号适配器（D3D9On12 按 D3D12 设备交出） | `9on12` |

- 选中后打一行，例如 `  d3d9: using adapter[1] of 2 driver="rk3588gpu_umd.dll" desc="RK3588 Mali-G610 GPU (WDDM render-only)" vendor=0x50434b52 device=0x35303033 reason=driver-rk3588gpu_umd`。各子命令的 `<子命令>: N adapters, running on adapter K only` 与 `adapter[K]: CreateDeviceEx(…)` 行写的就是这个序号。
- 为什么不固定用 0 号：开发板上 D3D9 会把 Microsoft Basic Display 的输出列成 0 号适配器，标识是 `driver="d3d10warp.dll" desc="Microsoft Basic Render Driver" vendor=0x1414 device=0x008c`（开发板实测）。建在它上面的设备整个运行在 WARP 上：本驱动只被查询能力，不建设备，用户态日志里没有 `panfrost screen ok` 行，GPU 引擎复位后设备照样在。那样运行得到的读回、查询与共享结果都是 WARP 的。
- 缺省模式不加子命令时（逐个适配器打标识、能力与建设备）照旧试全部适配器。

## 测试子命令（`-fs`、`-mpo`、`-ropt` 除外，可与 `-warp`、`-9on12` 同用）

- `-mpo` 与 `-ropt` 要求被测侧是硬件适配器上的功能等级 9_3 设备，`-warp` 与 `-9on12` 下没有这样的设备，因此与这两个方式互斥，组合时按用法错误退出（64）。

| 子命令 | 做什么 | 判据 |
|---|---|---|
| `-clear` | 会话 1 建 256×256 可见窗口，Clear 成全红，读回中心点，再 Present | `clear_window`、`clear_present` 判各步返回码；`clear_red` 判读回值逐像素全红（`0x00ff0000`） |
| `-tri` | 四组着色器各画一次同一位置的三角形：vs_1_1/ps_1_4（绿）、vs_2_0/ps_2_0（蓝）、vs_3_0/ps_3_0（黄），以及经四个 varying 配对的 vs_3_0/ps_3_0（白，见下文"SM3 varying 配对"） | `tri_tokens`、`tri_decl`、`tri_window`；`tri_scr_in1～4`、`tri_scr_bg1～4` 判屏上两点；`tri_read1～4` 判读回的内外两点 |
| `-ff` | 固定功能四相：基础、光照、雾、两级纹理阶段 | `ff_read1～4`，另有 `ff_umdlog` 记录本进程用户态日志里的 `$FF` 行数与本驱动建的设备数 `umd_devices`（不判定） |
| `-ff2` | 固定功能八相：方向光、点光源、聚光灯、三盏灯相加、镜面、顶点雾、表雾、纹理坐标变换（缩放矩阵） | `ff2_read1～8` 判各相读回值（失败打内点与外点取值）；开头一行 `ff2:` 记能力（最大灯数、雾与纹理变换能力位） |
| `-tex` | 纹理七相：DXT1/3/5、渲染到纹理、立方体、体纹理、`StretchRect` | `tx_read1～7`；开头两行 `tx:` 记录纹理能力位与格式查询返回码（不判定） |
| `-states` | 渲染状态二十一相：Alpha 测试、用户裁剪面、点精灵、sRGB 写入、剔除、线框填充、点填充、深度偏移、双面模板、混合运算与独立 alpha、颜色写掩码、多渲染目标、采样寻址与边框色、各向异性、mip 偏移、sRGB 采样、顶点纹理、坐标环绕（`WRAP0`）、W 缓冲取值（`ZENABLE=D3DZB_USEW`）、超大深度偏移（`DEPTHBIAS=-1000`）、双源混合（`D3DBLEND_SRCCOLOR2`） | `st_read1～21` 判各相读回值（每相一行 `st_read[<相号>] <相名>:`，逐点打坐标、读回值与期望值）；多渲染目标相另读第 1 个渲染目标；`st_draw18～20` 要求整条调用链（含 `Present`）的返回码恰为 0；双源混合相在能力位没有 `D3DPBLENDCAPS_SRCCOLOR2` 时记 SKIP |
| `-const` | 着色器常量与绘制入口六相：整数常量 `rep` 循环（vs_3_0）、布尔常量分支（ps_3_0 `if b0`）、流频率实例化（2 个实例）、用户内存顶点（`DrawPrimitiveUP`）、多流（两路流）、索引的用户内存顶点（`DrawIndexedPrimitiveUP`） | `cn_read1～6` 判各相读回值；`cn_shaders`、`cn_decl`、`cn_buffers`、`cn_state` 判着色器、顶点声明、顶点缓冲与公共状态 |
| `-query` | 查询六项：同一帧上发事件、两个遮挡计数（标准三角形与视口外三角形）、两个时间戳、时间戳频率 | `q_queries` 判六个查询都建成且结果布局字节数对；`q_event` 判事件在 5 秒内完成；`q_occl` 判遮挡计数在 5824±291 内；`q_occl_zero` 判视口外三角形计数为 0；`q_ts_inc` 判第二个时间戳的取值大于第一个；`q_ts_freq` 判频率在 1e3～1e12：查询不完成判 FAIL，取不到合理频率只在 `-9on12`/`-warp` 下记 SKIP；`q_read` 判画面读回 |
| `-share` | D3D9Ex 共享纹理：自建共享纹理与自读回、子进程按句柄打开读回、D3D11 打开 D3D9Ex 纹理读回、D3D9Ex 打开 D3D11 纹理读回、D3D9Ex 打开 D3D11On12 建的（即 D3D12 驱动写描述块的）纹理读回；另五项 FP16 与 sRGB：D3D11On12 与 D3D11 各建 `R16G16B16A16_FLOAT`、`R8G8B8A8_UNORM_SRGB` 共享纹理交 D3D9Ex 打开（sRGB 那一项另做 sRGB 采样与写出两步），D3D9Ex 自建的共享 `A16B16G16R16F` 交 D3D11 打开 | `sh_window`、`sh_create`、`sh_self`、`sh_child`、`sh_d3d11`、`sh_d3d9`、`sh_d3d12`、`sh_d12_f16`、`sh_d12_srgb`、`sh_d11_f16`、`sh_d11_srgb`、`sh_d9_f16` 各判一路（`sh_d3d11`、`sh_d3d9`、`sh_d3d12` 找不到与 D3D9 同一块 GPU 的 DXGI 适配器时记 SKIP；在 `-9on12`/`-warp` 下、返回 `0x80070057` 时也记 SKIP；`sh_d3d12` 另在建不出 D3D12 设备或 D3D11On12 设备时记 SKIP；五项新项另在 D3D9 一侧 `CheckDeviceFormat` 不收该格式作渲染目标纹理时记 SKIP `reason=d3d9-format-not-supported`；其它失败仍判 FAIL） |
| `-mpo` | 功能等级 9_3 与 11_x 两个 D3D11 设备的叠加能力、叠加格式核对与呈现时长逐项对照；另建一个 `D3DSWAPEFFECT_FLIPEX` 的 D3D9Ex 设备 | `mpo_level`（两个设备都建成）、`mpo_support`、`mpo_check`、`mpo_pdur`（三项都以两侧答案相同为通过；任一侧设备没建成或取不到交换链媒体接口时记 SKIP）、`mpo_d9ex`（建设备返回码为 0） |
| `-ropt` | 功能等级 9_3 的 D3D11 设备的 `UpdateSubresource`（整面与带框的纹理、带框的缓冲）与 `DiscardResource`，参照侧是同等级的 WARP 设备；另在 D3D9Ex 设备上记录单色卷积核与一位格式的返回码 | `ropt_update_full`、`ropt_update_box`、`ropt_update_buf`、`ropt_discard`（四项都要求两侧与期望值一致；被测侧无法创建 9_3 设备时记 SKIP）、`ropt_conv`（只记录，计入 pass） |
| `-fsgame` | 用 TrackMania 的建设备参数（`A8R8G8B8` 后备缓冲、自动 `D24S8`、`BackBufferCount` 1、`DISCARD`）建设备，`Reset` 到全屏后按游戏主循环连续呈现 10 秒：每帧 `TestCooperativeLevel`，为 `D3D_OK` 才 `BeginScene` / `Clear`（目标、深度、模板）/ `EndScene` / `Present`，呈现后对事件查询 `Issue(END)` 并带 `D3DGETDATA_FLUSH` 轮询到完成（至多 1 秒）；另记录 `GetAvailableTextureMem`、`GetAdapterIdentifier`、`CheckDeviceType`、`CheckDepthStencilMatch` | `fr_window`、`fr_create`（按游戏的参数建设备）、`fr_reset`（`Reset` 到全屏）、`fr_present`、`fr_rect`（客户区尺寸）、`fr_coop`（`TestCooperativeLevel` 全程 `D3D_OK`）、`fr_loop`（10 秒里呈现成功帧数不少于 30、每帧 `Present` 都是 `D3D_OK`、事件查询不超时）。上面四项查询与建设备参数的原值只打印，不判 |
| `-fs` | 全屏独占端到端：按当前桌面模式进全屏（建设备交一份与 pp 一致的 `D3DDISPLAYMODEEX`，运行时对全屏必查，见[全屏独占与换模式](../../present/fullscreen/README.md)）、清成中灰、Present、读回；经 `ResetEx` 换到 1280×720 再换回；最小化再还原模拟失去焦点，然后 `ResetEx` 与重建；Gamma 设一次 0.90 再还原 | `fs_window`（全屏窗口与 `CreateDeviceEx(HAL, fullscreen)` 成功）、`fs_present`、`fs_read1`（全屏第一帧的清除、Present 与两点读回）、`fs_mode720`、`fs_read2`（1280×720 的 `ResetEx`、Present、尺寸与读回）、`fs_modeback`、`fs_read3`、`fs_reset`（还原后 `TestCooperativeLevel` 到可重建状态、`ResetEx` 成功）、`fs_rebuild`（重建后的 Present 与读回）、`fs_gamma`（设 0.90 后读回、还原后读回都在容差内）、`fs_exit`（释放设备后桌面模式回到进入前的取值） |
| `-removed` | 设备移除后各入口的返回码：隐藏焦点窗口建 HAL 设备、64×64 离屏渲染目标、事件查询与同尺寸的系统内存离屏表面；等待窗口里每次轮询先对离屏渲染目标 `ColorFill`、对事件查询 `Issue(D3DISSUE_END)` 后带 `D3DGETDATA_FLUSH` 轮询 `GetData` 到完成，再查 `CheckDeviceState`；复位从外部触发，任一调用首次回设备已走一类时结束等待并打印先报出的调用，之后逐个调用设备入口、打印全部返回码 | `rm_window`（隐藏窗口与 `CreateDeviceEx(HAL)` 成功）、`rm_alive`（移除前 `CheckDeviceState`/`TestCooperativeLevel` 为 `S_OK`）、`rm_removed`（等到移除后 `CheckDeviceState` 回设备已走一类；仅离屏操作报移除而 `CheckDeviceState` 仍 `S_OK` 时判 FAIL 并打印两个值）、`rm_calls`（只判两项：`CheckDeviceState` 必须回设备已走一类；`ColorFill` 之后新发一次事件查询、带 `D3DGETDATA_FLUSH` 的 `GetData` 必须失败——运行时认出移除后不再把查询送进驱动、按查询族自己返回失败码，整卡复位实测回 `D3DERR_INVALIDCALL`（`0x8876086c`），回 `S_OK`/`S_FALSE` 才判 FAIL；判定项不满足时打印调用名与返回码，其余调用照记不判） |
| `-usermem` | 以程序内存为存储的 D3D9Ex 资源（`pSharedHandle` 传内存指针、`D3DPOOL_SYSTEMMEM`、单层、行距等于宽度乘 4）：隐藏焦点窗口建 HAL 设备，两张 37×5 `A8R8G8B8` 离屏平面表面与一张同尺寸纹理。宽取奇数 37，行距 148 字节，驱动若用自己的对齐行距会错位；末行之后留 64 个守卫字节，读回写过界时能查出 | `um_window`（隐藏窗口与设备）；`um_create`（两张用户内存平面表面与一张默认池渲染目标建成）；`um_surface`（写源内存，`UpdateSurface` 进渲染目标，`GetRenderTargetData` 读回到第二张表面，`LockRect(READONLY)`/`UnlockRect` 作同步点后按程序行距逐像素比对，守卫字节不变）；`um_live`（不经 Lock 直接改写源内存后再拷一次：驱动必须读程序内存，不能用建资源时的副本）；`um_lock`（`LockRect` 读到的是程序内存的内容，经 Lock 写入的值落在程序内存里）；`um_texture`（用户内存纹理 `UpdateTexture` 进默认池渲染目标纹理，同样读回比对）。`usermem:` 行记 `LockRect` 交回的指针是不是程序内存（`application-memory` 或 `other`，不判定） |
| `-pointclip` | 隐藏焦点窗口建 HAL 设备，固定功能把两个 32 像素的点精灵（`POINTSIZE=32`、`POINTSPRITEENABLE=1`）画进 256×256 `A8R8G8B8` 离屏渲染目标，`GetRenderTargetData` 读回固定点比对；两相：`noclip` 不设裁剪面，`clip` 设 `CLIPPLANEENABLE=1`、平面 (1,0,0,0)，NDC x<0 的点应被裁掉。点的裁剪距离由点位置几何着色器透传（见[D3D9 专有语义](../../shaders/semantics/README.md)） | `pc_window`（隐藏窗口与设备）；`pc_create`（渲染目标与设备状态建成）；`pc_noclip`、`pc_clip`（两相读点与期望逐点比对）。每相另打一行 `pointclip: <相> draw/readback hr=… (last step …)` 记录步骤与返回码 |

- `-states` 的线框相：三角形左右两个顶点与标准三角形相同，底边在 y=180.0（标准三角形是 180.5）。D3D9 的像素中心在整数屏幕坐标上，180.5 正好是 180 行与 181 行的分界，线压在分界上亮哪一行由实现的线光栅化规则定；底边放在 180.0，线穿过 180 行的像素中心，判据点 (128,180) 在任何规则下都在线上。读回之后另打一行记录（不是判据）`st_diag[5] fill: column x=128 y=176..184: 176=0x… … 184=0x…`，用来分清线没画、画偏一行还是只差取样点；电脑上 WARP 与 NVIDIA 只有 180 行是绿 0x00ff00（电脑实测）。
- `-states` 的二十一相各一幅 256×256 静止画面，每幅保持约 1.1 秒。前四相与剔除、线框/点填充、深度偏移、双面模板、混合、写掩码、边框色、各向异性、mip 偏移、sRGB 采样、W 缓冲取值用固定功能；多渲染目标相与双源混合相用 ps_2_0，顶点纹理相用 vs_3_0，坐标环绕相固定功能与 vs_2_0/ps_2_0 各画一个三角形。每相只开被测的一项，扩展相进场先把共享状态复位。画面都是深灰底上屏幕中央的小三角形或几个点（点精灵的 64×64 方块、坐标环绕相上下两个各 128×80 的小三角形除外），没有整屏换色。深度模板无法创建 D24S8 而退到 D16 时，双面模板相要求 D24S8，记 SKIP；深度偏移相要深度缓冲与 `D3DPRASTERCAPS_DEPTHBIAS`，W 缓冲取值相要深度缓冲与 `D3DPRASTERCAPS_WBUFFER`，能力位没报时打一行 `st: SKIP st_read<n> reason=no-D3DPRASTERCAPS_<名> raster_caps=0x…` 并记 SKIP。深度偏移相的 `DEPTHBIAS` 取 -0.25：这个渲染状态的单位是归一化深度，取值要在 [-1,1] 内，D3D9On12 按深度格式乘 2^24 或 2^16 换成 D3D12 的整数偏移，越界值换算后没有定义。
- `-states` 最后四相的画面、取值与期望：

  | 相（判据） | 画什么 | 期望读回 | 不生效时的读回 |
  |---|---|---|---|
  | `wrap`（`st_read18`） | 4×1 纹理四列依次红、绿、蓝、黄，最近采样，`ADDRESSU=WRAP`，`WRAP0=D3DWRAPCOORD_0`。两个三角形的左边在 x=64、右顶点在 x=192，左边两个顶点 u=0.8，右顶点 u=0.2：上面一个（y 40～120）用已变换顶点（`XYZRHW`）加固定功能，下面一个（y 136～216）用 vs_2_0/ps_2_0。画面是上下两个左黄右红的小三角形 | 环绕让 u 走最短路径，从 0.8 经 1.0 到 1.2：(96,80) 与 (96,176) 处 u=0.9，读回黄 `0xffff00`；(160,80) 与 (160,176) 处 u=1.1，寻址回绕到 0.1，读回红 `0xff0000` | u 从 0.8 降到 0.2：左点 u=0.65 读回蓝 `0x0000ff`，右点 u=0.35 读回绿 `0x00ff00`（电脑实测） |
  | `usew`（`st_read19`） | `ZENABLE=D3DZB_USEW`、`ZFUNC=LESS`、写深度。已变换顶点在标准三角形的位置先画近的红三角（z=0.25、rhw=1），再画远的绿三角（z=0.75、rhw=0.25）。画面是一个红三角形 | (128,145) 读回红 `0xff0000`，(24,40) 是底色 `0x404040`。Z 与 W 的远近次序相同。只在设备报 `D3DPRASTERCAPS_WBUFFER` 时运行（D3D9 只在设备报告这个能力位时允许 `D3DZB_USEW`）；D3D9On12 不报，记 SKIP | `USEW` 被当成关深度测试时，后画的绿盖住红，读回 `0x00ff00`（电脑实测） |
  | `biasmax`（`st_read20`） | 同深度偏移相（`ZFUNC=LESS`，先画 z=0.5 的红三角写深度，再在同一位置画带偏移的绿三角），偏移取 `DEPTHBIAS=-1000`；红之前先在右侧画一个不带偏移的蓝三角作对照。画面是中央一个绿三角形与右侧一个蓝三角形 | D3D9On12 把 -1000 换算成 D3D12 的 `DepthBias=INT_MIN`；按 D3D11 功能规范 15.10 与 17.10 偏移后钳制到 `MinDepth=0`，(128,145) 读回绿 `0x00ff00`，(192,145) 读回蓝 `0x0000ff`，(24,40) 是底色 `0x404040`（电脑上 NVIDIA 的 D3D9 驱动、经 D3D9On12 的 NVIDIA D3D12 驱动与 WARP 三种方式实测都是这一结果）。没报 `D3DPRASTERCAPS_DEPTHBIAS` 时记 SKIP | 偏移没有生效时读回红；红也不在、蓝在时是红的片元被丢掉；三点都是底色时这一相的绘制结果整个没有写出 |
  | `dualsrc`（`st_read21`） | 先用固定功能铺中灰 (128,128,128) 的标准三角形，再用 ps_2_0（`oC0` = (40,80,0)/255，`oC1` = (0.25,0.5,1.0)）以 `SRCBLEND=ONE`、`DESTBLEND=SRCCOLOR2`、`BLENDOP=ADD` 在同一位置画一次，第 1 个渲染目标不绑。画面是一个灰绿三角形 | 结果 = `oC0` + 底色 × `oC1` = (40 + 128×0.25, 80 + 128×0.5, 0 + 128×1.0) = (72,144,128)，(128,145) 读回 `0x489080` | 因子被当成 `ZERO` 时读回 `0x285000`，被当成 `ONE` 时读回 `0xa8d080` |

  - `st_draw18～21` 要求返回码恰为 0 的原因：D3D9 的 `SetRenderState` 不把驱动入口的失败交回应用，运行时记下后在下一次 `Present` 报出；这几相设的取值在驱动里失败时，表现为这一相的 `Present` 返回失败码。
  - 双源混合相只在 `GetDeviceCaps` 的 `SrcBlendCaps` 与 `DestBlendCaps` 都有 `D3DPBLENDCAPS_SRCCOLOR2`（`0x00004000`）时运行；没有时打一行 `st: SKIP st_read21 reason=no-D3DPBLENDCAPS_SRCCOLOR2 src_blend_caps=0x… dest_blend_caps=0x…`，`st_draw21`、`st_read21` 记 SKIP。`-9on12` 下这一相的 `Present` 回 `E_INVALIDARG`（0x80070057）时，打一行 `st: SKIP st_draw21 reason=d3d9on12-dual-source-rejected-by-d3d12-runtime hr=0x80070057 …`，`st_draw21`、`st_read21` 记 `SKIP reason=d3d9on12-dual-source-rejected-by-d3d12-runtime`：D3D9On12 把 0 号渲染目标的混合设置抄给 1～7 号，D3D12 运行时不许 0 号以上的渲染目标在开混合时用 SRC1 系列因子，建管线状态在进驱动之前被拒（规则与依据见 [D3D11On12 与 D3D9On12 的设计](../../../d3d12/system-layers/on12/design.md)）。开头的 `st: caps raster_depthbias=… raster_wbuffer=… src_blend_caps=… dest_blend_caps=… srccolor2=…` 行记这几个能力位。
  - 双源混合的期望值按 D3D9Ex 对 `D3DBLEND_SRCCOLOR2` 的定义（因子取像素着色器第 1 个输出颜色）计算，没有电脑上的对照：电脑的 NVIDIA 驱动不报这个能力位，忽略能力位强行绘制时读回 `0x285000`（因子按 `ZERO` 处理，电脑实测）。坐标环绕与 W 缓冲取值两相的期望值与 NVIDIA 原生 D3D9 的读回一致。
  - 双源混合相排在最后：`-9on12` 下它的管线状态被拒之后，D3D9On12 在同一设备上之后的绘制都不再出结果（电脑上经 D3D9On12 的 NVIDIA D3D12 驱动实测：排在它之后的相三个读回点都是底色）。
  - 坐标环绕相结束时把 `WRAP0` 恢复为 0。
- `-ff2` 的八相各一幅静止画面，每幅保持约 1.1 秒：方向光三角形、点光源与聚光灯的中央 64×64 点精灵、三盏灯相加的白色方块、镜面绿色方块、顶点雾与表雾各一幅蓝色三角形、纹理坐标变换的品红色三角形。点光源与聚光灯用 `Range=10`、`Attenuation0=1`，顶点距离 0.5，衰减恒 1；灯与被测项每相复位，互不叠加。
- `-const` 的六相各一幅静止画面，每幅保持约 1.1 秒：白三角形（整数常量循环）、左绿右红两个三角形（布尔常量分支）、左绿右黄两个三角形（流频率实例化）、青三角形（用户内存顶点）、黄三角形（多流）、黄三角形（索引的用户内存顶点）。D3D9 的 `DrawPrimitiveUP`/`DrawIndexedPrimitiveUP` 只支持单流（SDK 文档写明声明引用 stream 1 无效），因此索引用户内存相把位置与颜色都放在 stream 0；多流由另外一相用两路顶点缓冲测。
- `-query` 画一幅静止画面：深灰底上一个绿三角形（与 `-tri` 第一幅同位置），保持约 1.1 秒。同一帧上按提交次序发六个查询，遮挡相画的三角形顶点与 `-tri` 相同，面积 5824 像素。像素中心采样与边规则让实际计数略少：电脑上 NVIDIA 原生 D3D9 与 D3D9On12 的 WARP 都实测 5768，因此容差取 ±5%（±291）。视口外的第二个三角形必须计 0，用来发现"恒回固定值"的仿真实现。三个架构都能运行，缺省看门狗 20 秒。
- `-share` 不出可见画面：隐藏焦点窗口上建 D3D9Ex 设备，64×64 A8R8G8B8 的 `D3DUSAGE_RENDERTARGET`、`D3DPOOL_DEFAULT` 共享纹理用 `Clear` 填成四象限（左上黑、右上品红、左下青、右下蓝），`GetRenderTargetData` 自读回逐像素比对（±1 容差）；再起本 exe 的子进程（内部参数 `-sharechild <句柄>`）按共享句柄打开同一张纹理读回。D3D11 侧经 `LoadLibraryA("d3d11.dll")` 动态取 `D3D11CreateDevice`（探针链接行不变），选与 D3D9 设备同一块 GPU 的 DXGI 适配器：先按 D3D9 适配器标识的厂商号与设备号找，对不上再按描述串找。`-9on12`、`-warp` 也这样找：D3D9 设备真在 WARP 上时标识是 `Microsoft Basic Render Driver`（0x1414/0x008c），DXGI 的枚举里有同一个适配器；电脑上 D3D9On12 没接管、设备落在独立显卡上时，D3D11 跟着落在同一块显卡上。不按 D3D9 适配器的 LUID 找：开发板上 D3D9 适配器的 LUID 可以是显示专用适配器的，DXGI 把它报成 Microsoft Basic Render Driver，按 LUID 找会让 D3D11 一侧落到 WARP 上（开发板实测 `luid=00000000:0000bc3a`）。都找不到时打 `share: SKIP sh_d3d11 reason=no-dxgi-adapter-for-the-d3d9-gpu (…)`，`sh_d3d9` 同样记 SKIP。每个 DXGI 适配器打一行 LUID、厂商号、设备号与描述，选中的打 `share: d3d11 adapter="…" match=vendor+device|description`。D3D11 设备建好后，用 `OpenSharedResource` 打开 D3D9Ex 的纹理读回；反向建 `MISC_SHARED` 的 `B8G8R8A8` 纹理、画同样图样、`Flush` 加事件查询等 GPU 完成后取 `GetSharedHandle`，交给 D3D9Ex `CreateTexture` 打开读回。共享句柄是旧式全局句柄，不是内核句柄，不能 `CloseHandle`。没给 `-t` 时缺省看门狗 60 秒（要等子进程）。
- `-share` 的第三路 `sh_d3d12`：在同一块 GPU 上建 D3D12 设备与一条直接队列（适配器按上面的选法找），经 `LoadLibraryA("d3d11.dll")` 取到的 `D3D11On12CreateDevice`（带 `D3D11_CREATE_DEVICE_BGRA_SUPPORT`）建 D3D11On12 设备；D3D12 用户态驱动要 `RK_D3D12=1` 才装载，板上的切片在步骤的 `Env` 里给。经它建 64×64 `B8G8R8A8_UNORM`、`RENDER_TARGET | SHADER_RESOURCE`、`D3D11_RESOURCE_MISC_SHARED`、`DEFAULT` 的纹理，用与 `sh_d3d9` 同一段代码画四象限、等 GPU 完成，`IDXGIResource::GetSharedHandle` 取旧式句柄，交给 `D3D9Ex::CreateTexture`（`A8R8G8B8`、`D3DUSAGE_RENDERTARGET`、`D3DPOOL_DEFAULT`）打开后 `GetRenderTargetData` 逐像素比对。这一路验的是 D3D9 驱动按共享描述块打开 D3D12 用户态驱动建的资源：这张纹理在资源级私有数据里带 56 字节头部加 152 字节的 D3D12 描述块，D3D9 运行时只核对私有数据的前 56 字节，描述块由驱动自己读。四种 SKIP 原因：找不到同一块 GPU 的 DXGI 适配器（`reason=no-dxgi-adapter-for-the-d3d9-gpu (…)`）、建不出 D3D12 设备（`reason=no-d3d12-device hr=0x…`）、取不到或建不成 D3D11On12 设备（`reason=no-d3d11on12 hr=0x…`）、`-9on12`/`-warp` 下打开回 `0x80070057`（`reason=d3d9on12-shared-handle-not-d3dkmt`）；其余失败判 FAIL，写到 `why` 的是哪一步与返回码（`share: d3d12 device stack for sh_d3d12 failed: …`、`share: D3D9 read of the D3D12 shared texture mismatch …`）。x86 进程用不上只注册 ARM64X 的 D3D12 用户态驱动，这一路在 x86 上预期就是 `no-d3d12-device`。这一路不出画面：设备建在隐藏焦点窗口上，纹理与读回表面都是离屏的。
- `-share` 的第四路至第八路是 FP16 与 sRGB 五项，做法与判定：
  - 两种像素格式各有一份描述：DXGI 值（建纹理用）、D3D9 打开时给的格式、每像素字节数与四个象限的像素字节。`R16G16B16A16_FLOAT`（DXGI 10）对 `D3DFMT_A16B16G16R16F`（113），每像素 8 字节，象限是四组 half 原值，右下象限的 R 是 2.0（half `0x4000`），读回逐字节相同就说明没有按 UNORM 量化；`R8G8B8A8_UNORM_SRGB`（DXGI 29）对 `D3DFMT_A8B8G8R8`（32），每像素 4 字节，象限与 `sh_quad` 同一组颜色、按内存序 R,G,B,A 写。图样按字节原样写进纹理、原样读回比对（容差 0），不经 `Clear` 与着色器：驱动的换算一旦参与，逐字节相同才说明跨 API 的两侧读的是同一块内存。
  - `sh_d12_f16`、`sh_d11_f16`：`D3D11On12` / `D3D11` 建 64×64 `R16G16B16A16_FLOAT`、`RENDER_TARGET | SHADER_RESOURCE`、`MISC_SHARED`、`DEFAULT` 的纹理，32×32 同格式纯色纹理逐个 `CopySubresourceRegion` 填四象限，等 GPU 完成，取旧式句柄，打 `share: kmt d3d12-f16-created` / `d3d11-f16-created` 记录行，交 `D3D9Ex::CreateTexture`（`A16B16G16R16F`）打开后 `GetRenderTargetData` 到同格式 `SYSTEMMEM` 表面逐字节比对。
  - `sh_d12_srgb`、`sh_d11_srgb`：同上，格式换成 `R8G8B8A8_UNORM_SRGB`，打开格式 `A8B8G8R8`，kmt 标签 `d3d12-srgb-created` / `d3d11-srgb-created`。`sh_d12_srgb` 在原样读回之后再做两步，各打一行，三步都过才 PASS：
    - 采样：建一张非共享 64×64 `A8R8G8B8` 渲染目标，`SetTexture(0, 打开的纹理)`、`D3DSAMP_SRGBTEXTURE = TRUE`、MIN/MAG 点采样、MIP 无，`COLOROP`/`ALPHAOP` 取 `SELECTARG1`、`ARG1 = TEXTURE`，`D3DFVF_XYZRHW | D3DFVF_TEX1` 画满整张（顶点 -0.5～63.5，纹理坐标 0～1），读回按 D3D11 功能规范 3.2.3.7 的容差区间比对（内存序 B,G,R,A，alpha 为 255），跳过 x 或 y 在 30～33 的像素（象限交界两侧各 2 像素）。行 `share: sh_d12_srgb srgb-read match` 或 `mismatch first_bad=(x,y) got=… want=R[lo,hi] G[lo,hi] B[lo,hi] A=…`。
    - 写出：`SetRenderTarget(0, 打开纹理的第 0 级)`、`D3DRS_SRGBWRITEENABLE = TRUE`，`D3DFVF_XYZRHW | D3DFVF_DIFFUSE` 画满整张，漫反射 `0xFF4080C0`，`COLOROP`/`ALPHAOP` 取 `SELECTARG1`、`ARG1 = DIFFUSE`，读回比 3.2.3.8 的换算结果（内存序 R,G,B,A 是 137、188、225、255，区间宽 0）。行 `share: sh_d12_srgb srgb-write match` 或 `mismatch …`。不用 `Clear` 填：本驱动的清除色按 `SRGBWRITEENABLE` 自己换算（见[块传送](../../resources/blt/README.md)），与绘制不是同一条路。
    - 两步都先把共享状态复位（`D3DRS_CULLMODE = D3DCULL_NONE`、`ALPHABLENDENABLE = FALSE`、`ZENABLE = FALSE` 等），视口按 64×64 渲染目标给（设备的后备缓冲比它小），画在 `BeginScene`/`EndScene` 之间；做完把渲染目标换回后备缓冲、`SetTexture(0, NULL)`、两个 sRGB 状态复位为 `FALSE`。
  - `sh_d9_f16`：先建一张非共享的 64×64 `A16B16G16R16F` 渲染目标并随即释放，打一行 `share: nonshared A16B16G16R16F render target hr=0x…`（不判；它的作用是让驱动写出非共享 FP16 渲染目标的 `CreateResource shape` 行，板上核对它仍是屏建）；再用 `D3D9Ex::CreateTexture` 建共享的 `A16B16G16R16F` 纹理，打 `share: kmt d3d9-f16-created`，用 `CreateOffscreenPlainSurface`（`SYSTEMMEM`）+ `LockRect` 按象限写 half 原值、`UpdateSurface` 拷进纹理第 0 级（原样拷贝，不经 `Clear` 的浮点换算），发一个事件查询等拷贝做完（两个 API 之间没有隐式同步，不等会读到旧内容），交 D3D11 `OpenSharedResource` 打开、拷到同格式 `STAGING` 读回逐字节比。
  - SKIP 与失败：五项开头都用 `IDirect3D9Ex::CheckDeviceFormat(适配器, HAL, D3DFMT_X8R8G8B8, D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, 格式)` 查，不过时仍打开一次并打 `share: record <项> d3d9-format-not-supported fmt=… check hr=… open hr=…`，之后记 `SKIP reason=d3d9-format-not-supported fmt=<n> hr=…`。`sh_d12_srgb` 另查 `D3DUSAGE_QUERY_SRGBREAD` 与 `D3DUSAGE_QUERY_SRGBWRITE`（`D3DRTYPE_TEXTURE`、`A8B8G8R8`），不过时对应的子判打 `skipped reason=d3d9-format-not-supported` 并按 FAIL 计：本驱动的能力表报这两位，板上缺它就是问题。找不到同一块 GPU 的 DXGI 适配器、建不出 D3D12 设备或 D3D11On12 设备时按第三路同一口径记 SKIP；`-9on12`/`-warp` 下打开回 `0x80070057` 时记 `SKIP reason=d3d9on12-shared-handle-not-d3dkmt`。
  - 两条记录行（不判）：同一台 D3D11On12 设备再建 `B8G8R8A8_UNORM_SRGB`（91）与 `B8G8R8X8_UNORM_SRGB`（93）两张共享纹理，交 D3D9 以 `A8R8G8B8`、`X8R8G8B8` 打开，各打一行 `share: record sh_d12_srgb dxgi=<91|93> open hr=0x… (the D3D9 runtime passes only DXGI 10, 24, 28, 29, 87, 88)`。D3D9 运行时只放行这六种句柄，91、93 在调驱动之前就被拒；这两行记录运行时回什么。
  - 画面：五项都离屏（隐藏焦点窗口上的设备，渲染目标与读回表面都不显示），不 `Present`。
- `-share` 的内核侧记录行（不是判据）：D3D9 自建共享纹理之后、D3D9 打开 D3D11 纹理与 D3D12 建的纹理之前，各在 D3D9 适配器上另建一个 D3DKMT 设备，对共享句柄做一次 `D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource`，打出 `share: kmt <d3d9-created|d3d11-created|d3d12-created> handle=… query nt=… runtime=<运行时私有数据字节数> total=<分配私有数据合计> resource=<资源级私有数据字节数> allocations=<分配数>`、`open nt=… allocation0 private=…`，再按 DWORD 打运行时私有数据（前 32 个）与资源级私有数据（前 16 个），随即关掉。D3D9 运行时打开别的 API 建的共享资源时，在内核打开之后按运行时私有数据核对字段，不合格就不调驱动、回 `0x80070057`；核对的字段与电脑上的对照行见[共享资源与显存让出](../../resources/shared-offer/README.md)。D3DKMT 函数从 `gdi32.dll` 动态取，取不到打 `skipped reason=gdi32-d3dkmt-export-missing`。
- `-share` 在 `-9on12`/`-warp` 下：D3D9On12 的共享句柄不是 D3DKMT 旧式句柄 [推断]，D3D11 两个方向都打不开（电脑上实测 `0x80070057`）。这两项只在返回 `0x80070057` 时输出 SKIP 记录行后记 SKIP，不算 FAIL；其它失败仍然判 FAIL。缺省路径（板上本驱动）仍然判 PASS/FAIL。`sh_d3d12` 同一口径：打开那一步回 `0x80070057` 时记 SKIP。

- 二十一相各约 1.1 秒（整个子命令约 26 秒），没给 `-t` 时 `-states` 的缺省看门狗是 120 秒；`-ff2` 与 `-const` 的相保持合计约 9 秒与 7 秒（8 相、6 相各乘 1.1 秒），缺省仍是 20 秒；`-query` 约 2 秒，`-share` 约 3 秒。
- `-fs` 的画面：全屏独占，同一时刻只有一种颜色：中灰（128,128,128）；窗口出现时就是中灰（窗口类背景刷，显示前 DWM cloak），没有白底。显示模式切换 5 次：进全屏、经 `ResetEx` 换 1280×720、换回、最小化还原后的 `ResetEx`、退出；每次之间至少 3 秒，全程不超过 6 次。最小化后桌面露出 3 秒以上再还原；Gamma 一步整屏短暂轻微变暗 3 秒后还原。全屏期间不做逐帧变化，没有第二种颜色。电脑上只运行 `-h`，不进全屏；与 `-9on12`/`-warp` 互斥，板上要有人在场时运行。
- `-fsgame` 的画面：全屏独占，10 秒里每帧清成同一个中灰（128,128,128），没有逐帧变化、没有第二种颜色；帧间隔约 33 ms。它用游戏的参数建设备，画面内容与游戏无关。
- `-fs` 的等间隔与画面限制是 P0 规则的一部分（[测试画面的防闪烁规则](../../../testing/display-safety.md)），不要改短保持时间或加入每帧变化。
- `-removed` 不出可见画面：隐藏焦点窗口，不向可见窗口 `Present`。等待窗口由 `-rmwait <ms>` 给（5000～600000，缺省 30000）；先起探针，再从外部触发一次 GPU 引擎复位。等待期间每次轮询（约 200 ms 一次）先提交一次需要 GPU 执行并等待完成的离屏操作，再查 `CheckDeviceState`，每次轮询输出一行各返回码：对 64×64 A8R8G8B8 离屏渲染目标（`D3DUSAGE_RENDERTARGET`、`D3DPOOL_DEFAULT`）直接 `ColorFill`（不动设备的渲染目标绑定），对事件查询 `Issue(D3DISSUE_END)` 后带 `D3DGETDATA_FLUSH` 轮询 `GetData` 到完成（单次上限 5 秒）。任一调用首次返回设备已走一类时结束等待，输出先报出的调用与其后的 `CheckDeviceState`。离屏渲染目标、事件查询或系统内存表面创建失败时输出一行 `ERROR`（对象与返回码），等待退化为只查 `CheckDeviceState`，`rm_calls` 因缺少判定项判 FAIL。窗口内没有等到移除时 `rm_removed` 与 `rm_calls` 记 SKIP——电脑的 `-warp`/`-9on12` 触发不了移除。
- `-removed` 判定用的"设备已走"一类返回码：`D3DERR_DEVICEREMOVED`（0x88760870）、`D3DERR_DEVICELOST`（0x88760868）、`D3DERR_DEVICENOTRESET`（0x88760869）、`D3DERR_DEVICEHUNG`（0x88760874）、`D3DERR_DRIVERINTERNALERROR`（0x88760827）。`D3DDDIERR_DEVICEREMOVED` 与 `D3DERR_DEVICEREMOVED` 数值相同（`_FACD3DDDI` 与 `_FACD3D` 都取 0x876），驱动侧回这个码时应用看到的就是 0x88760870。
- `-removed` 等到移除后逐个调用设备入口，只判两项：`CheckDeviceState` 必须回设备已走一类（D3D9Ex 的设备状态查询，返回值含 `D3DERR_DEVICEHUNG` 与 `D3DERR_DEVICEREMOVED`）；`ColorFill` 之后新发一次事件查询、带 `D3DGETDATA_FLUSH` 的 `GetData` 必须失败，但不必是设备已走一类——运行时认出移除后不再把查询送进驱动、按查询族自己返回失败码，整卡复位实测回 `D3DERR_INVALIDCALL`（`0x8876086c`），驱动先知道时门回 `D3DDDIERR_DEVICEREMOVED`、运行时折成同值的应用码（`FLUSH` 把运行时缓冲的命令送到驱动，设备丢失时它返回错误码，表示查询永远不会回 `S_OK`；回 `S_OK`/`S_FALSE` 才判 FAIL）。其余调用只打印返回码：`TestCooperativeLevel` 在 D3D9Ex 恒回 `S_OK`；`BeginScene`、`EndScene`、`Clear`、`ColorFill` 的文档只列 `D3DERR_INVALIDCALL`，设备已走后渲染类调用由运行时缓冲并返回成功码；`Present` 在隐藏窗口上可能先回 `S_PRESENT_OCCLUDED`；`GetRenderTargetData` 的文档只写"允许失败"；`Reset` 在挂起状态是恢复手段。各调用的返回码与依据见[设备丢失与移除](../../present/device-lost/README.md)的"设备已走后应用侧各调用的返回码"。
- 整卡复位后应用侧从哪些调用得知设备已走：`CheckDeviceState` 报 `D3DERR_DEVICEHUNG` 或 `D3DERR_DEVICEREMOVED`，带 `D3DGETDATA_FLUSH` 的 `GetData` 必须失败（整卡复位实测回 `D3DERR_INVALIDCALL`，运行时自己返回，调用不进驱动）。`CheckDeviceState` 与 `TestCooperativeLevel` 由运行时处理、不产生 DDI 回调：运行时可以早于驱动的任何入口失败认出移除——认知来自运行时自己的内核调用（查询完成等待一类），不经本驱动的入口 [推断]；等待期间没有任何会到达驱动的调用时，`CheckDeviceState` 一直返回 `S_OK`（系统运行时内部记录移除的做法未查到文档依据 [推断]）。开发板实测：探针等待期无提交，`CheckDeviceState` 60 秒保持 `S_OK`，同一时刻 dwm 等进程的驱动日志有 `unlock2 returned STATUS_DEVICE_REMOVED (0xC00002B6)`；`-removed` 板上实测拆除前没有任何入口失败行，驱动第一次见到 `STATUS_DEVICE_REMOVED` 是在拆除的 `unlock2` 上（`removed device destroyed: first STATUS_DEVICE_REMOVED from unlock2`）。因此 `-removed` 的等待期间每次轮询先提交一次离屏操作，让运行时自己的内核调用有机会先见到移除，再查 `CheckDeviceState`。
- 没给 `-t` 时 `-fs` 的缺省看门狗是 120 秒，`-removed` 是 `-rmwait` 加 30 秒。

- 每一相的 `*_draw` 判该相的 Present 返回码；Present 失败时该相失败，同一相的读回仍单独判定。
- 可见窗口 256×256，每相保持约 1.1 秒，每秒至多一次换幅；缺省、`-9on12`、`-warp`、`-wpftier`、`-share`、`-mpo`、`-ropt`、`-removed`、`-usermem`、`-pointclip` 不显示窗口；`-fs` 是全屏独占（画面见上）。
- 所有建设备尝试之后打印一行 `modules:`，列出进程里命中的 `rk3588gpu_umd*`、`d3d10warp`、`d3d9on12` 及其全路径；板上据此看本驱动的 DLL 有没有被装进进程。DLL 装进来不等于设备建在本驱动上：运行时查询能力也要装它，设备建在哪看 `d3d9: using adapter` 行与 `ff_umdlog` 行的 `umd_devices=`。
- `-ff` 的 `ff_umdlog` 行只数本进程那一段日志（同 pid 复用时文件里有更早进程的段落）：`hits=` 是 `$FF` 识别行数，`umd_devices=` 是本驱动建设备时写的 `panfrost screen ok` 行数。`umd_devices=0` 时运行时没把着色器交给本驱动，`hits=0` 不说明运行时不代转固定功能（运行时的做法见[固定功能](../../device/fixed-function/README.md)）。
- 退出码：0 全过；1 有 FAIL；4 超时（`-t` 看门狗）；10 `abort()`；64 用法错误；崩溃时输出原始码。
- `RESULT` 行打完立即冲刷标准输出。输出重定向到文件或管道时是全缓冲（4096 字节一块）；电脑上设备建在 NVIDIA 驱动上时，多数子命令在进程退出阶段不把留在缓冲里的内容写出，退出码仍是 0：没有这次冲刷时 `-states`、`-tex` 的输出停在第 4096 字节，`-ff2`、`-const` 没有任何输出，`-clear` 的输出完整（电脑实测；退出阶段不写出的原因未查明）。

## `-mpo` 的子测试

用途：核对功能等级 9_3 的 D3D11 设备与 11_x 的 D3D11 设备对同一块 GPU 回答的叠加能力、叠加格式与呈现时长是否相同。9_x 设备经 10Level9 层落到 D3D9 驱动接口（dwm 只在 DDI 不高于 9.3 的硬件上调 D3D9 的 `CheckDirectFlipSupport`），11_x 设备走 D3D11 一侧的同名入口；两边不同，说明两侧的换算或能力答复分叉了。

- 两个设备都建在 D3D9 选中适配器对应的 DXGI 适配器上：按厂商号与设备号找，对不上再按描述串找（与 `-share` 的选法相同，不按 LUID 找的理由见上文 `-share`）。被测侧只请求功能等级 9_3，对照侧按 11_1、11_0、10_1 依次尝试；两个设备都带 `D3D11_CREATE_DEVICE_BGRA_SUPPORT`（合成交换链按 `B8G8R8A8` 建）。两个设备都建出来才算 `mpo_level` 通过；任一侧无法创建时打印两侧的返回码与得到的等级，后面三项记 SKIP。
- `mpo_support`：两个设备各取所在适配器的第一个输出，查询 `IDXGIOutput2::SupportsOverlays`（这一入口直接回布尔值，没有返回码），两边相同时通过。
- `mpo_check`：两个设备各取第一个输出的 `IDXGIOutput3`，对 `B8G8R8A8_UNORM`、`R8G8B8A8_UNORM`、`B8G8R8X8_UNORM`、`NV12` 各调一次 `CheckOverlaySupport`，相关设备参数设成各自的设备；四种格式的返回码与标志位两边都相同时通过。
- `mpo_pdur`：两边各建一个 64×64、两缓冲、`B8G8R8A8_UNORM` 的合成交换链（`CreateSwapChainForComposition`），取 `IDXGISwapChainMedia`，以 166667、83333 与 0 微秒三个请求值调 `CheckPresentDurationSupport`；三个请求值的返回码与两个最接近值两边都相同时通过。交换链只建对象、从不 Present；一侧取不到交换链或媒体接口时记 SKIP，并打印走到哪一步与返回码。
- `mpo_d9ex`：另取一个 `IDirect3D9Ex`，在隐藏焦点窗口上以 `D3DSWAPEFFECT_FLIPEX`、窗口模式建 HAL 设备，查一次 `GetDeviceCaps` 后销毁；建设备的返回码为 0 时通过。这一项看 D3D9Ex 设备在不交帧时的建毁，与两个 D3D11 设备无关。
- 画面：不显示窗口、不交帧，屏上不出现本程序画的任何内容（`CreateDeviceEx` 要的焦点窗口从不 `ShowWindow`）。
- 输出行以 `D9P-MPO adapter=<适配器序号> test=<项>` 开头，逐项打印两侧的返回码与取值；末行 `RESULT` 的 `mode=mpo`。设备序号与上文各子命令的 `adapter[<序号>]` 是同一个。适配器与设备建设失败时原因写在行内（`no_dxgi_adapter`、`no-output`、`no-IDXGIOutput2`、`no_swapchain_media` 等）。

## `-ropt` 的子测试

用途：核对功能等级 9_3 的 D3D11 设备上 `UpdateSubresource` 与 `DiscardResource` 的结果，参照侧是同等级的 WARP 设备。9_x 设备经 10Level9 层把这两个调用落到 D3D9 驱动接口的 `UpdateSubresourceUP` 与 `Discard`；另一部分在 D3D9Ex 设备上记录单色卷积核与一位格式的返回码。

- 被测侧是硬件适配器上只请求 9_3 的 D3D11 设备，DXGI 适配器按 D3D9 适配器的厂商号与设备号找、对不上再按描述串找（与 `-mpo`、`-share` 同一选法）。参照侧是 `D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, …)` 建的 9_3 设备，不需要 GPU 厂商驱动。被测侧无法创建时四项记 `SKIP reason=no_9_3_device`；参照侧无法创建时记 `SKIP reason=no_warp_9_3_device`。
- `ropt_update_full`：64×64 `B8G8R8A8_UNORM` 默认池纹理，`UpdateSubresource` 整面写入行距 256、每像素 R=x、G=y、B=x^y、A=0xff（内存字节序 B、G、R、A），源数据 16384 字节；拷到 STAGING 纹理后 `Map` 读回，逐字节与图样比对。
- `ropt_update_box`：同一纹理先整面写 0，再以框 (8,4)-(40,20) 写入 32×16 图样，行距仍是 256。源数据只有 3968 字节会被读到（256×15 + 128：最后一行只用 32 像素的 128 字节），打印的 `src_bytes` 就是它。读回要求框内是图样、框外全 0。
- `ropt_update_buf`：4096 字节默认顶点缓冲先整段写 0，再以框 `[1024, 3072)` 写入 2048 字节图样（每字节 `(i×37+11) & 0xff`）；拷到 STAGING 缓冲后 `Map` 读回，核对区间内是图样、区间外全 0。
- `ropt_discard`：64×64 `B8G8R8A8_UNORM` 渲染目标先清成绿，`ID3D11DeviceContext1::DiscardResource`，再清成蓝，读回必须全蓝。判据是 `GetDeviceRemovedReason` 为 0 且读回全蓝；丢弃之后、再清之前的内容规格上未定义，不判。运行时取不到 `ID3D11DeviceContext1` 时判 FAIL，返回码写在行内 `context1=` 之后。
- `ropt_conv`（只记录，计入 pass）：在 D3D9Ex 的隐藏焦点窗口上按 `D3DSWAPEFFECT_DISCARD` 建 HAL 设备，打印 `D3DCAPS9.TextureFilterCaps` 是否含 `D3DPTFILTERCAPS_CONVOLUTIONMONO`（0x00040000）、`CheckDeviceFormat(…, D3DRTYPE_TEXTURE, D3DFMT_A1)` 的返回码（用法位取 0）、`SetConvolutionMonoKernel(1,1,NULL,NULL)` 与 `(7,7,NULL,NULL)` 的返回码、`CreateTexture(64, 64, 1, 0, D3DFMT_A1, D3DPOOL_DEFAULT)` 的返回码。一位纹理建成时，另建一个带 `D3DUSAGE_TEXTAPI` 的 A1 源纹理、取两张表面、建两个 `D3DUSAGE_TEXTAPI` 顶点缓冲，调一次 `ComposeRects`（一个矩形、`D3DCOMPOSERECTS_COPY`）并打印返回码；任一步创建失败时在行末写 `reason=`，`compose` 一栏写 `not-run` 或失败步骤的返回码，一位纹理创建失败时写 `SKIP-NOTE reason=a1_not_creatable`。最后调 `TestCooperativeLevel` 并打印返回码，用来看前面的失败有没有留成设备错误；探针不交帧，不调 `Present`。
- 画面：不显示窗口、不交帧，屏上不出现本程序画的任何内容（`CreateDeviceEx` 要的焦点窗口从不 `ShowWindow`，纹理与缓冲都是离屏资源）。
- 输出行以 `D9P-ROPT adapter=<适配器序号> test=<项>` 开头，逐项打印两侧的返回码与读回结论（`readback=match|mismatch`，不一致时附首个坏像素）；末行 `RESULT` 的 `mode=ropt`。设备与适配器建设失败时原因写在行内（`no_dxgi_adapter`、`no_9_3_device`、`no_warp_9_3_device`、`d3d11-export-missing` 等）。

## SM3 varying 配对（`-tri` 第 4 组）

用途：核对 vs_3_0 的输出与 ps_3_0 的输入按"用途、下标"配对，且下标落在 32 及以上或与保留槽重叠的 varying 换到紧凑槽之后两侧仍然对上。D3D9 只按用途与下标配对，寄存器号不参与 [SDK: shared/d3d9types.h:712-728 的 D3DDECLUSAGE]。

- 顶点着色器写四个常量：`TANGENT1` = (1,0,0,0)、`BINORMAL1` = (0,1,0,0)、`DEPTH1` = (0,0,1,0)、`TEXCOORD8` = (0,0,0,1)，声明次序是 `dcl_texcoord8 o1`、`dcl_depth1 o2`、`dcl_binormal1 o3`、`dcl_tangent1 o4`。
- 像素着色器的声明次序是 `dcl_tangent1 v0`、`dcl_binormal1 v1`、`dcl_depth1 v2`、`dcl_texcoord8 v3`。它算 s = 四项之和、m = saturate(2 × (t.x, b.y, d.z, c.w) − s)，输出 (m.xyz × m.w, 1)。
- 四项全部配对正确时读回白（`0x00ffffff`）；任意两项互换、某项读到 0 或读到全 1 时至少一个通道为 0。全部取值是 0 与 1，插值与 8 位量化都没有误差，读回按精确值比。
- 本驱动的前端按 nine 的式子把 `TANGENT1`、`BINORMAL1`、`DEPTH1` 换成 GENERIC 32、33、35，`TEXCOORD8` 换成 GENERIC 8（与 COLOR1 的保留槽重叠），四项都要经换槽表进 0～31（规则见 [着色器翻译](../../shaders/translate/README.md)）。
- 两份字节码由 Windows SDK 10.0.26100 的 `fxc` 生成，HLSL 源与命令写在 `d3d9probe.c` 的 `g_tri_vs30_vary` 前的注释里。
- 画面：深灰窗口里第 4 幅是同一位置的白三角形，保持约 1.1 秒；前三幅与原来相同，每秒至多一次换幅，不闪烁。

## 屏上取点判据

`Present` 返回成功与 `GetRenderTargetData` 读回正确，都不能说明帧上了屏：读回读的是后备缓冲，内核拒收呈现时运行时照样返回成功。`-tri` 因此另在屏上取点，做法与 `d3d11probe -window` 相同：

1. 每组 `Present` 之后保持约 300 ms，正常处理窗口消息。
2. 调三次 `DwmFlush`，等 DWM 把这一帧合成到屏上。
3. 用整屏 DC（`GetDC(NULL)`）的 `GetPixel` 取两点：三角形中心，客户区 (128,145)；窗口角，客户区左上角内 (8,8)。
4. 三角形中心应是本组颜色（绿 0,255,0、蓝 0,0,255、黄 255,255,0），记 `tri_scr_in<组>`；窗口角应是深灰底 64,64,64，记 `tri_scr_bg<组>`。每个通道容差 ±4。
5. 保持剩下的约 800 ms，再做读回。

- 输出行形如 `tri_screen[0]: 300 ms after Present, screen px in=(128,145)@(200,240) = 0,255,0 want ~0,255,0; corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 4)`。取不到像素时写 `CLR_INVALID`，两项判失败。
- 窗口置顶并固定在屏幕 (64,64)。计划任务启动的进程无法获得前台，普通窗口会被控制台盖住，取到的就不是本窗口的像素。
- 不读窗口自己的 DC：交上来的帧不一定在窗口的 GDI 位图里。
- 窗口角那一点与窗口类的底色画刷同色，单独看分不出帧有没有上屏；三角形中心那一点才能分出，没上屏时那里是底色。WPF 窗口没上屏时整窗是黑的，窗口角那一点也能判出来。
- `-clear` 不加屏上取点：窗口类的底色就是清除色红，屏上分不出。
- 第一帧之前先判桌面合成在不在（2.17 起）：窗口显示之后、`CreateDeviceEx` 之前，每 50 ms 泵一次消息、`DwmFlush` 三次，再取窗口角 (8,8)，对上类画刷的深灰 64,64,64（±4）即停，最多等 1 秒。打一行 `tri_screen_pre: corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 4, 2 tries in 113 ms, before the first Present) live=1`，对不上写 `live=0`。这一行不是 TEST 项，不改变 `RESULT`；开发板判据 `D12-LAYR-ON12:d9on12-groups` 拿 `live=1` 作 `-tri` 的前提，`live=0` 时判 INVALID：DWM 没在合成时屏上取点全黑，不是本驱动的呈现回归（例如手动整卡慢复位留下 dwm 的死组，dwm 交的帧全被作废，直到下次重启 GPU 设备）。只有 `-tri` 打这一行。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/d3d9probe/d3d9probe.c` | 探针全部源码（约 12,000 行）：获得对象的四种方式、选适配器（`pick_adapter`）、测试子命令（含 `-query` 的六项查询、`-share` 的十二路共享（其中五项是 FP16 与 sRGB）、`-mpo` 的叠加与呈现时长对照、`-ropt` 的上传与丢弃及卷积核记录、`-fs` 的全屏端到端、`-removed` 的设备移除返回码、`-pointclip` 的点精灵裁剪两相）、`-states` 的二十一相（`run_states`；各相的读回点表 `g_st_phases`，最后三相的着色器 `g_st_vs_wrap`、`g_st_ps_wrap`、`g_st_ps_dual`，逐纹素建纹理的 `st_make_texels`）、`-ff2` 的八相、`-const` 的六相、`-share` 的子进程模式、屏上取点、模块列举 |
| `mesa/tests/build-tests.ps1` | 三个架构（ARM64、x64、x86）的构建；x86 档只编包括本探针在内的少数几个程序 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D9-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [testing.md](testing.md)：电脑自检、开发板测试判据与验证记录。
