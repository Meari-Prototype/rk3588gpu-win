# blit 交换链的测试

## 单元测试

| 测试 | 覆盖什么 |
|---|---|
| `d3d10umd_umd_policy` 第 13 节 | 基础路线：软件档、有目的、Flip 帧与其余帧 |
| `d3d10umd_umd_policy` 第 15 节 | flip 模型 / 合成交换链的路线与回退开关；GDI 读回也交不出去时怎么交代 |
| `d3d10umd_umd_policy` 第 22 节 | GPU 交帧的六项条件逐项、第一个不满足的原因、关闭开关三处的次序、拷贝程序未建好、dwm 的无窗口 Blt 帧（`Flags=0x1`、`src=0x2/0xa8`）与 Flip 帧（`Flags=0x2`）；板上应用窗口的 `0x8/0xa0` 源标志（开发板实测） |
| `d3d10umd_umd_policy` 第 44 节 | `pDXGIContext` 的形态：板上两档接口（`0x000b000f`/`0x0000000a`、`0x000b0027`/`0x00040000`）各判出 1.2、1.6.1 表；板上 1.2 表的地址 `0x000000FD70CFD0E8` 判为内核呈现结构，1.6.1 表的 `1`、`2`、`3` 判为不透明值，另有 0、`0xFFFF`、`0x10000` 与 1.3 / 1.4 表的边界（开发板实测）。窗口不明时：LogonUI 与 dwm 的共享面帧（`src=0x2/0xa8`、`Flags=0x1`）不选 GPU 交帧，改走 `shared_present_cb` 交 `pfnPresentCb`（用例细目见 [flip 与合成交换链的测试](../flip-swapchain/testing.md)），旧档的地址下照旧读回、落空时回 `S_OK`；BitBlt 模型帧（`0x8/0xa0`）跳过窗口与尺寸两项、选 GPU 交帧，格式、开关、拷贝程序三项照判；窗口已知时两项照判；Flip、有目的与合成帧不受影响 |
| `d3d10umd_umd_policy` 第 23 节 | GDI 读回的 `R10G10B10A2` 像素转换：全 0、全 1、各通道单独最大、A 的 0～3 四档、四舍五入的边界；`FormatTranslate` 未映射格式的日志文本（输入名字表里没有的格式 200） |
| `d3d10umd_umd_policy` 第 24 节 | GPU 交帧接 `R10G10B10A2`：格式族判定接的五种与不接的六种（含整数版 `R10G10B10A2_UINT`）；选路三情况；转换参照函数 `PresentConv10To8`（写在 `UmdPolicyPresent_test.cpp` 里） 对第 23 节全部边界值与 R 通道 0～1023 全扫，BGRA 序与 CPU 读回的 `Rgb10A2ToBgrx` 逐值相同 |
| `d3d10umd_umd_policy` 第 53 节 | 多重采样后备缓冲的选路：板上 4 倍多重采样的窗口后备缓冲（`samples=4`、`MiscFlags=0x8`、`BindFlags=0xa0`、184x161、`DXGI_FORMAT_R8G8B8A8_UNORM_SRGB`、没有 KMT 分配句柄、1.6.1 表的不透明上下文）选 `resolve_present_cb`；采样数 2、4、8、16 都选它，0 与 1 照旧选 `gpu_copy_present_cb`；格式、关闭开关、拷贝程序三项照判，源的修饰符不查；单采样现有的用例与"多采样又带分配句柄"的不可能组合逐项对照（开发板实测）。184x161 与 `DXGI_FORMAT_R8G8B8A8_UNORM_SRGB` 不进取路判定（选路纯函数只吃 `src_samples`、`src_has_allocation`、`format_ok` 等） |
| `d3d10umd_umd_policy` 第 56 节 | dwm 桌面复制交换链的帧（开发板实测 `MiscFlags=0x0`、`BindFlags=0xa8`、1.6.1 表的不透明上下文）：`B8G8R8A8` 的 AFBC 源选 `resolve_present_cb`、原因 `PRESENT_STAGE_AFBC`，线性时照旧 `gpu_copy_present_cb`；FP16 源选 `resolve_present_cb`、原因 `PRESENT_STAGE_FORMAT`，不查修饰符；换算不了的格式照旧按格式落 GDI 读回、不读开关；中转同样要关闭开关没关、拷贝程序就绪；`PresentStageFormatFor` 与 `PresentStageDxgiFormatFor` 的取值（FP16 → `R10G10B10A2_UNORM`、DXGI 24）与原因名。临时撤掉选路改动时这一节与第 22 节的 AFBC 一组共 19 项失败 |
| `d3d10umd_afbc_primary` 的 `test_copy_and_flip_rules` | 拷贝选路四种组合；GPU 交帧的源（线性放行、AFBC 拒绝）；直接翻转的格式族、行距与修饰符判定 |
| `d3d10umd_present_kit_nir` | 三个变体先过 `nir_validate_shader`，再核对各自读的 UBO 字（基础六字；转换变体另读偏移 32～48 的五个字），最后用板上 Mali-G610 的 `gpu_id`（`0xa8670005`，开发板实测）编译，核对机器码非空、推入字数（转换变体 52 字节）、不用栈与共享内存 |
| `d3d10umd_present_kit_cs` | 模板流（`pan_present_kit_cs.h`，与两个前端同源）按板上取值建三段（CSIF 96 个寄存器、参数指针 92:93；拷贝程序 `va=0x1ee000` 的排版推出的 `SPD_0`、`TSD_0`；组 64），逐条解码：结尾五条是 `RUN_COMPUTE`、等端点槽 2、`flush_id` 写 0、`FLUSH_CACHE2`、等槽 0；写寄存器的指令目的都在 92 以下；没有 `CALL`、`JUMP`；三段都是 144 字节、只差 `SPD_0` 与 `TSD_0`。去掉结尾写回时这一项失败（长度回到 120 字节） |
| `d3d10umd_present_kit_screen` | 认屏：厂商串是 `Arm` 时算 panfrost，`Mesa` 与其他不算 |
| `d3d10umd_present_hwq` | 打开硬件调度时交帧选哪个回调（`PresentHwq.h` 的 `SelectPresentHwqCallback`）：三条路都只看 DXGI 回调表，广播入口优先、单队列入口其次、都不可用时 `pfnPresentCb`；DXGI 表两项按接口门槛读，开发板实测的 `0x000b0027` 两项都读，`0x000b000f` 不读；没有硬件队列时回 `pfnPresentCb`。用例细目见[硬件队列的测试](../../../umd-common/kmod-win/hwq-native/testing.md) |

- 测试注册在 `src/panfrost/lib/kmod/meson.build`，运行 `meson test` 或 `mesa\build.ps1 -Arch x64 -Test`。`d3d10umd_umd_policy` 同时进 `d3d10umd-common` 与 `d3d10umd-d3d11` 两个套件：第 53 节是 D3D11 与 DXGI 一侧的呈现选路，改这条路的改动跑 `meson test --suite d3d10umd-d3d11` 就能核到它。
- GDI 读回的像素转换是纯函数（第 23 节）；取窗口、映射与 `StretchDIBits` 要真设备，只能上板。

## 探针

| 组 | 判据 |
|---|---|
| `-window` 的 `window_create`、`swapchain`、`window_frames` | 建窗口与 BitBlt 模型交换链（`DISCARD`、2 缓冲），每帧 `Present` 返回成功 |
| `-dcomp` 的 `dcomp_hwnd_blt` | 窗口交换链 `DISCARD`，屏上逐像素核对 |
| `-oneframe` 的 `one_window`、`one_draw1..3`、`one_scr_in1..3`、`one_scr_bg1..3` | 只交一帧的 BitBlt 模型窗口：窗口、画面与取点同 `d3d9probe -tri`（256×256 置顶在 (64,64)，深灰底上依次绿、蓝、黄三角形，每幅只交一帧、保持约 1.1 秒）；每次 `Present` 后 300 ms、`DwmFlush` 三次，整屏取三角形中心 (128,145) 是本幅颜色、客户区角 (8,8) 是 64,64,64（±4） |

- `-window` 的最后一帧后保持窗口若干秒供截图，另用 GDI 读回取两点作参考，不计入判定。
- 打开硬件调度（驱动参数 `HwSch` = 2，重启 GPU 设备）后再运行一次 `-window 600 1`：判据同上，另核对每帧 `Present` 返回 `S_OK` 而不是 `0x087a0001`，用户态驱动日志的 `Present path blt:` 行是 `cb=dxgi.SubmitPresentToHwQueue`、`queue` 非 0。
- 判据看屏上像素，不看 GDI 读回的值。flip 模型不更新窗口的位图（开发板实测）。
- `-window` 每项连着交 120 帧，后一帧会把前一帧带上屏，测不出"只交一帧时落后一帧"；这种情况用 `-oneframe` 测。`-oneframe` 只配 `-warp`、`-luid`、`-t`，要交互桌面（会话 1）。
- 电脑上 `d3d11probe -oneframe -warp` 与 `-oneframe -luid 0:149d8`（NVIDIA RTX 4070 SUPER）都是 `RESULT pass=12 fail=0`，例：`one_screen[0]: 300 ms after Present, screen px in=(128,145)@(200,240) = 0,255,0 want ~0,255,0; corner=(8,8)@(80,103) = 64,64,64 want ~64,64,64 (tol 4)`。

## 拷贝程序怎么测

拷贝程序由手写的计算着色器、两个描述符与三段 CSF 模板流组成，只在 panfrost 档编。测的是"编得出来、模板流建得起来、六项条件选得对、关闭开关退回、软件档不建、不改变别的路径"六件事。

| 测什么 | 命令 | 判据 |
|---|---|---|
| 三个架构编过（arm64 缺省、x64、x86） | `pwsh -NoProfile -File mesa\x4-panfrost.ps1 -D3d10umd [-Arch x64 \| -Arch x86] -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\<目录>` | 退出码 0，日志里 `FAILED 行：共 0` |
| 软件档不建拷贝程序 | `pwsh -NoProfile -File mesa\build.ps1 -D3d10umd -Arch x64` | 构建目录里没有 `PresentKit.cpp.obj`；DLL 组成与没有这个模块时相同 |
| 单元测试不受影响 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` | `Ok:` 不少于 39，`Fail: 0`；其中 `d3d10umd_umd_policy` 一节覆盖六项选路条件、第一个原因与关闭开关三处 |
| 关闭开关退回 | 放 `C:\rock5t\rk_umd_bltgpu_off.txt` 后重开程序 | 日志 `bltgpu switch: off`；`Present` 行 `path=gdi_readback`，没有 `path=gpu_copy_present_cb`；没有新的 `present kit:` 建与登记行 |
| 编不出来就停 | 同上三个架构 | NIR 或 panfrost 编译报错是硬失败：设计依赖这套编译链，不能改成别的做法 |
| 电脑上复现建与退回 | 见下面"电脑上复现建与退回" | 日志按顺序出现 `screen vendor … is not panfrost` 与 `has no copy program` 两行 |
| 建成功时的日志 | 板上有 panfrost 屏的设备 | 日志出现一行 `present kit: ready gpu_id=0x… va=0x… variants=3 group=64 words=8 push=…/…/…w regs=…/…/… code=…/…/… B template=0x…+…/0x…+…/0x…+… B`，其中 `group=64`、`words=8` 两项说明工作组大小与参数块字数不是 0；三段模板流各不超过 512 字节。行里各字段的含义见 [reference.md](reference.md) 的"拷贝程序：参数块与描述符"一节 |
| 登记成功 | 板上有 panfrost 屏的设备 | 跟着出现一行 `present kit: registered with context=… device=… template=…/… swap=…/… conv=…/… group=64 src_fmt=21`，见 [reference.md](reference.md) 的"登记的日志行"一节 |

- 电脑上运行不到"建成功"那一步：软屏不是 panfrost，panfrost 屏要真设备。这一行日志的判据属于上板（[推断]）。
- 单元测试只覆盖拷贝程序的 NIR、模板流与认屏；建、上载与登记要 panfrost 屏与设备回调，只能在编与上板上核对（[推断]）。
- 软件档那一条的判据来自 meson 的条件：只有 panfrost 与 panthor-win 同时打开才编 `PresentKit.cpp`。核对办法是在软件档的构建目录里找不到 `PresentKit.cpp.obj`。
- 建不成的另外几种情形（架构不是 v10、屏没给 NIR 选项、模板流建不成、编译失败、分配失败）要 panfrost 屏，只能在板上遇到。判据是日志出现对应的一行，且之后没有 `present kit: ready` 行，逐行见 [troubleshooting.md](troubleshooting.md)（[推断]）。
- 上载的字节对不对没法在这台电脑上核对。可核对的只有建好那行日志的 `va`、`code=%u/%u/%u B`、`words=8`、`push=…/…/…w` 与 `template=…/…/…`，以及窗口画面正确（[推断]）。

### 电脑上复现建与退回

拷贝程序要 panfrost 屏才建得出来，电脑上没有。设一个复现钩子，让建设备时主动走一次建与登记，就能在电脑上看到建失败与退回这两行。

1. 设环境变量 `RK_D3D10_FAKE_SCREEN`，值为 `pan10`。这个钩子让格式问答按 Mali-G610 的表回答，同时触发一次拷贝程序的建与登记（`Device.cpp`）。
2. 用 x64 版驱动运行探针，把路径换成自己构建目录里的 DLL。

   ```
   $env:RK_D3D10_FAKE_SCREEN = 'pan10'
   d3d11probe -swdll <x64 的 rk3588gpu_umd_x64.dll>
   ```

3. 打开用户态驱动日志，找 `present kit:` 开头的行。

结果：按顺序出现下面两行，第一行写原因，第二行写整进程退回。

- `present kit: screen vendor Mesa is not panfrost; the present path keeps GDI readback`
- `present kit: device=0x… has no copy program (reason above); every present of this process keeps gdi_readback`

> 注意：不要加 `-window`。`-swdll` 只能配默认套件、`-d2dtext`、`-fl101`、`-gs`、`-so`；带别的套件选项时探针报 `ERROR: -swdll only goes with the default suite, …` 并以退出码 64 结束，驱动日志里没有任何 `present kit:` 行。这一版探针还会在 `clear + staging readback` 这一步崩（访问违例，退出码 `0xC0000005`）。那两行在 `CreateDevice` 时就写了，因此崩之前已经落盘。

- 不设这个变量时，电脑上的日志里没有任何 `present kit:` 行。
- 电脑上发不出 Escape：软屏无法创建拷贝程序，走不到登记那一步。因此 `registered` 与 `register FAILED` 两类行只能在板上看到。
- 这两行的意思与其余失败行见 [reference.md](reference.md) 的"登记的日志行"与"不建拷贝程序时的日志"两节。

## 开发板判据：10 位源走转换模板

在控制台会话里运行 `d3d11probe -window 300 1 -10bit`：BitBlt 模型一项的后备缓冲是 `R10G10B10A2_UNORM`，交 300 帧；目的是 8 位的重定向表面，内核按两个格式选转换模板。判据：

1. 探针末行 `RESULT pass=<n> fail=0 exit=0`，`window_frames` 通过（屏上取点按 10 位缩 8 位的规则换算，容差 ±4）。
2. 探针进程的用户态驱动日志有 `present kit: ready … variants=3 …` 与第 2 版登记行 `present kit: registered with context=… version=2 … conv=<地址>/<长度> …`，长度不为 0；BitBlt 模型的 `Present` 行是 `path=gpu_copy_present_cb`。
3. 内核日志有 `disp.pblt: copy #<N> ok … (10-bit conversion) …`，没有 `disp.pblt: reject` 行，没有 E 级行、页错误与超时恢复。

- 内核的逐帧行只在开机以来第 1～8 帧与每第 256 帧写，交 300 帧才保证取到一行，不必先重启 GPU 设备。
- flip 两项仍是 8 位，不走拷贝程序。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-PRES-BLT[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。`DxgiFns.cpp` 与 `driver/dispout_pblt.c` 是几个呈现模块共用的文件，这里只列拷贝程序与 10 位转换经过的文件。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/present_kit/pan_present_kit.c`、`mesa:src/panfrost/present_kit/pan_present_kit_nir.h`、`mesa:src/panfrost/present_kit/pan_present_kit_cs.h`、`mesa:src/gallium/frontends/d3d10umd/common/PresentKit.cpp`、`gpu-win:driver/dispout_pblt.c` | — |
| `rgb10-conv` | 切片 | `D3D-PRES-BLT:rgb10-conv` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.2321 | 缺省路线：`path=gdi_readback`、`gdi readback+blt ok` 每帧 0.4～1.8 ms，`-window` 七项全过；`-dcomp` 的 `dcomp_hwnd_blt` 通过 |
| 2026-10-25 | 0.0.1025.2001 | 不通过：GPU 交帧路线一次没走到。`bltgpu switch: ON`，但 `present kit: screen vendor Arm is not panfrost; the present path keeps GDI readback`，拷贝程序没建，帧全部 `path=gdi_readback`。原因是认屏检查拿 `get_device_vendor()` 比 `"panfrost"`，panfrost 返回 `"Arm"`。关闭开关生效；屏幕取点 `RESULT pass=7 fail=0`；1080p `window_frames avg=57.401 ms` |
| 2026-10-26 | 0.0.1026.945 | 不通过：认屏改对后第一次建拷贝程序，NIR 校验报 6 处 `load_ubo` 的 `range=0`，进程 `abort()`，`RESULT pass=? fail=? exit=10`。放关闭文件后 `bltgpu switch: off`、`path=gdi_readback`、`RESULT pass=7 fail=0` |
| 2026-10-26 | 0.0.1026.1235 | 不通过：拷贝程序建成并登记（`template=0x1a3980+120/0x1a3a00+120 B`），帧走 `path=gpu_copy_present_cb`；但 GPU 执行内核写的命令流时 `CS_FATAL ... exception 0x4a data 0x0 info 0x800000010050`（调用栈溢出），256 窗口升级成整卡 TDR，1080p 该应用的组被杀、三次取点全黑，`RESULT pass=4 fail=3`。放关闭文件后 `path=gdi_readback`、`RESULT pass=7 fail=0` |
| 2026-10-26 | 0.0.1026.1455 | 通过（新显示路径）：256 与 1080p 各 120 帧都走 `path=gpu_copy_present_cb`，内核每帧一次 `(present blt)` 提交，没有 `CS_FATAL`、TDR，三次屏幕取点 `ok`，都是 `RESULT pass=7 fail=0`。1080p `window_frames avg=13.235 ms`；放关闭文件后 `path=gdi_readback`、`avg=55.016 ms`。回归第一次通过。Godot 兼容模式的 `R10G10B10A2` 后备缓冲仍不选 GPU 交帧，走 CPU 读回，19～20 帧/秒 |
| 2026-10-27 | 0.0.1027.2148 | `-oneframe` `RESULT pass=8 fail=4`：第 1 幅取到 `0,0,0`，第 2、3 幅取到上一幅的颜色。只交一帧时屏上落后一帧 |
| 2026-10-27 | 0.0.1027.2235 | 通过：模板流结尾补写回 GPU 缓存（120 → 144 字节）之后，`-oneframe` `pass=12 fail=0`、`-window` `pass=7 fail=0`；D3D9 三个架构 `-tri` 17/17，WPF 窗口第 16 秒显示正确；回归 0 失败 |
| 2026-10-27 | 0.0.1027.2307 | 通过：日志 `template=0x18d700+144`，`-oneframe` `pass=12 fail=0`、`-window` `pass=7 fail=0`；回归 0 失败 |
| 2026-11-14 | 30.0.1114.907、30.0.1114.1043 | 不设 `HwSch`：`d3d11probe -window 600 1` 7 项全过。驱动参数 `HwSch` = 2（打开硬件调度）：`window_frames` 失败，屏幕取色仍是窗口初始的深灰 `64,64,64`，帧没有上屏；flip 模型两项通过。打开时 600 次 `Present` 都返回 `0x087a0001`（`DXGI_STATUS_OCCLUDED`），不打开时都是 `0x00000000`；内核日志有拷贝程序登记成功的一行，没有一帧 Blt 类 `Present`。 |
| 2026-11-14 | 30.0.1114.1221 | `HwSch` = 2 不通过，原因在内核驱动：Blt 路走 DXGI 回调表的硬件队列呈现回调，第一帧到了内核（`disp.pblt: copy #1 ok`、`Present #1 (blt/fill gpu copy) … STATUS_SUCCESS (copy runs on the app queue)`）；这份 DMA 交给应用的硬件队列时被内核驱动拒绝，进度栅栏不到，探针卡在第一次 `Present`，213 s 后超时。不设 `HwSch` 一项没有测成（GPU 设备在前一项之后停在 `Stopped`） |
| 2026-11-14 | 30.0.1114.2152 | 通过：打开硬件调度时 Blt 路改用 DXGI 回调表里带 `pDXGIContext` 的硬件队列呈现回调之后，`HwSch` = 2 下 `d3d11probe -window 600 1`（ARM64）`RESULT pass=7 fail=0 exit=0`，日志 `Present path blt: … cb=dxgi.SubmitPresentToHwQueue (hardware queue callback selected)`，`disp.pblt: copy` 10 行；页错误、超时恢复与作业超时 0。删去 `HwSch` 后同一程序同样 7 项全过 |
| 未运行 | — | 多重采样的解析路线没有上板：4 倍多重采样的窗口程序（`dxut11-DetailTessellation11` 的 x64、x86）应走 `path=resolve_present_cb`，用户态日志没有 `PresentMiss`，程序输出没有 `csf_cleanup_context: ctx fence wait failed`。主机单测覆盖选路与两条路线的对照 |
