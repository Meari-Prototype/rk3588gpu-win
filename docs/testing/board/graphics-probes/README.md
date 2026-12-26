---
id: TST-BRD-PROBE
title: 图形测试程序
paths:
  - mesa/tests/d3d11probe/build-x86.ps1
  - mesa/tests/vkmini/vkmini.c
  - mesa/tests/vkgfx/vkgfx.c
  - mesa/tests/wgltri/wgltri.c
  - mesa/tests/vkswap/vkswap.c
  - mesa/tests/d3d11probe/d3d11probe.c
  - mesa/tests/glprobe/gen_glprobe_reqs.py
  - mesa/tests/glprobe/glprobe_core.h
---
# 图形测试程序

本目录放直接走图形 API 的测试程序，不经过 `kmtprobe` 的内核接口。程序包括 `d3d11probe`、`capprobe`、`vkswap`、`vkinterop`、`d3d9probe`、`gammaprobe`、`opmprobe`、`fl11probe`、`d3d12probe`、`vkprofile`、`vkregprobe`，以及 `fmtprobe`、`vkgfx`、`vkcompute`、`vkmini`、`vkperf`、`wgltri`、`glprobe` 与 WebGL 页面。每个程序的测试项在本文按程序分节；其余模式用程序自己的 `-h` 查。`d3d12probe` 的子命令与输出行见[探针：能力与计算](../../../d3d12/testing/probe-compute/README.md)。

> 警告：运行任何会出可见窗口的模式之前，先在"可见模式的画面"一节查清它画什么。闪烁画面会诱发光敏性癫痫，这是 P0 安全规则；改画面的程序禁止写成频闪画面。规则全文见[测试画面的防闪烁规则](../../display-safety.md)。

## 构建

`vkmini`、`vkgfx`、`wgltri`、`d3d9probe`、`clprobe` 与 `fl11probe` 支持 ARM64、x64 和 32 位 x86，x86 档只编这六个程序；`d3d11probe` 的 x86 版另由 `mesa/tests/d3d11probe/build-x86.ps1` 构建，不表示其它测试程序支持 x86。`gammaprobe`、`opmprobe`、`d3d12probe` 与 `capprobe` 只编 ARM64 与 x64。

1. 在仓库根目录构建 x64 版：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64
   ```

2. 构建 32 位 x86 版：

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x86
   pwsh -NoProfile -File mesa\tests\d3d11probe\build-x86.ps1
   ```

   结果：x64 与标准 x86 程序生成在 `mesa\tests\out\x64\` 与 `mesa\tests\out\x86\`；独立脚本在 `mesa\tests\out\x86\` 生成 `d3d11probe.exe`。编译和链接都把警告视为错误。脚本用 `dumpbin` 核对对应 machine，并拒绝非系统 DLL 依赖。

   使用独立 Mesa 工作树时，给每条构建命令加 `-Src <源码树>`。缺省源码树是 `mesa\src\mesa-26.0.8`。

3. 把两种模拟架构加入测试包：

   ```
   pwsh -NoProfile -File mesa\tests\package-tests.ps1 -WithX64X86
   ```

   结果：`mesa\out\<时间>-tests\probe-x64\` 与 `probe-x86\` 各含三个程序的 exe 和 PDB。根目录及 `unit\` 的 ARM64 内容保持原布局。该命令仍要求原有 ARM64 单元测试和程序已经编好。

4. 依次运行用法检查：

   ```
   mesa\tests\out\x64\vkmini.exe --help
   mesa\tests\out\x64\vkgfx.exe --help
   mesa\tests\out\x64\wgltri.exe --help
   mesa\tests\out\x64\d3d9probe.exe -h
   ```

   结果：前三个命令只打印用法，退出码为 0，不访问 GPU，也不创建可见窗口（`vkmini.c`、`vkgfx.c`、`wgltri.c` 的用法分支）。`d3d9probe -h` 同样只打印用法、退出码 0。

x86 崩溃取证保留异常代码与地址。64 位专用栈展开不参与 x86 编译；参数校验失败仍用 `RtlCaptureStackBackTrace` 打印栈（`vkmini.c`、`vkgfx.c` 的 `crash_filter`）。

## 可见模式的画面

本节写每个会出可见窗口的模式现在画什么。所有模式都符合 P0 安全规则：背景不做快速的大面积变化，按帧区分只用边长不超过 64 像素的小标记，慢速渐变可以。闪烁画面已删除，没有参数或环境变量能打开。

`vkswap` 与 `d3d11probe` 的可见窗口从出现那一刻起就是深灰，直到第一帧画上，不出现白底。`vkswap`、`-window`、`-dcomp`、`-longwin` 用 404040；`-dflip`、`-hwfq`、`-vrr`、`-pdur`、`-mpo`、`-mpoyuv`、`-dswap`、`-hdr10` 与 `-wsicaps` 用更深的 1A1A1F（约 26,26,31），`-dflip`、`-hwfq`、`-vrr`、`-pdur`、`-mpo`、`-mpoyuv` 与 `-wsicaps` 的固定底色也是它，`-hdr10` 的首帧底色另为 PQ 编码的约 10 cd/m²，`-wsicaps` 段 E 的合成链另为 1E1E24（约 30,30,36）。

| 程序与模式 | 可见吗 | 画面 |
|---|---|---|
| `vkswap` 运行模式带 `-show` | 可见 | 窗口出现时就是深灰；固定深灰背景，一个 48×48 灰块左右平移 |
| `vkswap -twowin` | 可见 | 两个并排窗口（同尺寸、不重叠），各自由一条线程呈现自己的链：都是固定深灰背景加同一个 48×48 灰块，两个窗口的灰块位置同步、约 240 像素/秒平移；都先 cloak 再以深灰显示，出现后至少停留 1 秒，整轮不消失、不重开 |
| `vkswap` 探针模式、不带 `-show` 的运行模式 | 不可见 | 窗口一直隐藏 |
| `d3d11probe -window` | 可见 | 三个窗口依次出现，出现时是深灰，之后各自做一次慢速渐变：背景由绿变品红，左上四分之一的三角由品红变绿青 |
| `d3d11probe -window -winhang` | 可见 | 同 `-window`。挂死的那一帧画的颜色与普通一帧相同；GPU 停止响应期间第一个窗口停在最后交成的一帧，之后慢速渐变接着走；设备被移除时窗口一直停在最后一帧，保持后隐藏，flip 两个窗口不出现。不闪烁 |
| `d3d11probe -dcomp` | 可见 | 三个窗口依次出现，出现时是深灰，之后背景与左上 128×128 色块做同样的慢速渐变 |
| `d3d11probe -dflip` | 可见 | 盖住主显示器的无边框窗口，固定深灰底（约 26,26,31），一个 48×48 青绿方块按时间水平平移（约 8.5 s 后折返）；中段盖一个 320×200 深灰小窗 2 秒后撤掉；不做整屏换色 |
| `d3d11probe -hwfq` | 可见 | 盖住主显示器的无边框窗口，固定深灰底（约 26,26,31），一个 48×48 青绿方块按时间水平平移（约 8.5 s 后折返）；连续交帧约 6 秒后撤窗，不做整屏换色 |
| `d3d11probe -vrr` | 可见 | 与 `-dflip` 相同的盖满主显示器的无边框窗口与画面：固定深灰底（约 26,26,31），一个 48×48 青绿方块按时间水平平移（约 8.5 s 后折返）；按 49、52、55、58 帧每秒四档连续交帧，缺省每档 2 秒，不做整屏换色 |
| `d3d11probe -pdur` | 可见 | 与 `-dflip` 相同的盖满主显示器的无边框窗口与画面：固定深灰底（约 26,26,31），一个 48×48 青绿方块按时间水平平移（约 8.5 s 后折返）；以 24 帧每秒交帧，缺省 2 秒，不做整屏换色 |
| `d3d11probe -mpo` | 可见 | 指定显示器（缺省主显示器）正中的 960×540 无边框窗口，出现时就是深灰（约 26,26,31）；固定深灰底，一个 48×48 青绿方块先按时间水平平移（约 220 像素/秒，缺省 6 秒），随后停在窗口正中（`-hold` 秒，0 时只停一帧）。`-scaled` 时交换链与方块都减半，拉伸到屏上仍是约 48×48；不做整屏换色 |
| `d3d11probe -mpoyuv` | 可见 | 指定显示器（缺省主显示器）正中的无边框窗口，画面经 YUV 合成交换链（NV12 或 YUY2）交给桌面合成，出现时就是深灰（约 26,26,31）；固定深灰底，一个 48×48 青绿方块先按时间水平平移（约 220 像素/秒，缺省 6 秒），随后停在窗口正中（`-hold` 秒，0 时只停一帧）；`-scaled` 时交换链取窗口的一半、由 visual 的 2 倍缩放放大到整个窗口，交换链里仍是 48×48 的方块、屏上约 96×96；不做整屏换色 |
| `d3d11probe -dswap` | 可见 | 指定显示器（缺省主显示器）正中的 960×540 无边框窗口，画面经 DXGI 解码交换链（NV12 纹理数组）交给桌面合成，出现时就是深灰（约 26,26,31）；固定深灰底，一个 48×48 青绿方块每 500 ms 换到下一层的位置（第 k 层横坐标 64 + k×层距，纵坐标居中；层距缺省 192（`-scaled` 时 96），5 层以内不变，6 层起收窄以保证方块整个落在纹理内），层与层之间只差方块的位置；`-scaled` 时纹理取窗口的一半、`SetDestSize` 与 `SetTargetRect` 取整个窗口，由交换链拉伸，屏上方块仍是 48×48；不做整屏换色 |
| `d3d11probe -hdr10` | 可见 | 盖满指定显示器（缺省主显示器）的无边框窗口。固定深灰底（约 10 cd/m²）上一排四个 200×200 灰块，按 ST2084 编码约 100、200、400、600 cd/m²，整段静止。亮度高于普通桌面；不做整屏换色、不闪烁 |
| `d3d11probe -wsicaps` | 可见 | 无边框窗口（缺省 480×270，`-size` 可改）居中于主显示器，客户区固定深灰（约 26,26,31），从窗口出现到结束不变；段 D 另有一个盖满主显示器的同色窗口，进入与离开全屏各一次、中间及两段之间各停留不少于 3 秒；段 E 的合成链画面是 (30,30,36)。整段静止，不换色、不闪烁 |
| `d3d11probe -stereo -fullscreen` | 可见 | 盖住有立体模式的输出口的无边框窗口进直接全屏，左层深灰（0.15,0.15,0.15）、右层深青（0.10,0.25,0.25）两块静止纯色——裸眼看是一块暗色，快门眼镜下左眼见深灰、右眼见深青；呈现 120 帧（24 Hz 立体模式约 5 秒）全程不换色，退出全屏收尾。不带 `-fullscreen` 的 `-stereo` 只查询、不建窗口 |
| `d3d11probe -longwin` | 可见 | 256×256（`-winsize` 可改）置顶窗口在 (64,64)，出现时是深灰；固定深灰底（约 26,26,31），左上四分之一的视口里一个固定青绿三角。画面完全静止，不闪烁、不渐变、不按帧换色 |
| `d3d11probe -d2dtext` | 不可见 | 不建窗口，画进 512×512 离屏位图：黑底六条带，中英文灰度字、ClearType 字、电源字形、粗体字、斜体字各一条，最下一条是笑脸、点赞、红心三个彩色表情；文字为白色。`-swdll` 软件屏不画表情条带 |
| `d3d11probe` 其余模式、`fmtprobe`、`vkgfx`、`vkcompute`、`vkmini`、`vkinterop`、`vkperf` | 不可见 | 不建窗口，离屏渲染 |
| `d3d9probe -clear` | 可见 | 256×256 红色窗口（会话 1）。窗口类背景刷就是红，出现即是红；D3D9 `Clear` 清成同一红色并 `Present` 一次，保持约 2 秒后隐藏退出，期间没有别的变化 |
| `d3d9probe -tri` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后绿、蓝、黄、白四个三角形依次各画一幅（顶点在像素 (72,180)、(184,180)、(128,76)，位置不变只换色），每幅 `Present` 后保持约 1.1 秒再换下一幅，画完隐藏退出。每秒至多一次换幅，没有红色 |
| `d3d9probe -ff` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后固定功能（无着色器）的三角形依次各画一幅：绿（基础）、青（开平行光）、蓝（雾全开）、橙（两级纹理阶段相乘），顶点位置与 `-tri` 相同，每幅保持约 1.1 秒，画完隐藏退出。每秒至多一次换幅，没有红色 |
| `d3d9probe -ff2` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后八幅固定功能静止画面依次各一幅：绿三角形（方向光）、中央 64×64 纯绿方块（点光源）、中央 64×64 纯绿方块（聚光灯）、中央 64×64 纯白方块（方向红＋点绿＋聚光蓝三盏相加）、中央 64×64 纯绿方块（镜面）、蓝三角形（只开顶点雾）、蓝三角形（只开表雾）、品红三角形（纹理坐标变换），每幅保持约 1.1 秒，画完隐藏退出。每秒至多一次换幅；方块边长 64 像素，其余是中央小三角形，没有整屏换色、没有红色与其它颜色的交替 |
| `d3d9probe -states` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后十七幅静止画面依次各画一幅，前四相与多数扩展相的位置同 `-tri`（剔除相的三角形右移，双面模板相左右各一个三角形）：上半绿三角形（Alpha 测试保留区，Alpha 不足的下半显出深灰底）、右半绿三角形（用户裁剪面保留区，左半被裁）、中心 64×64 的四象限方块（点精灵，左上红、右上绿、左下蓝、右下品红，红块只有 32×32）、全绿三角形（sRGB 编码后的绿）、左绿右蓝的两个三角形（剔除：顺时针的红色三角被剔掉，露出先铺的蓝底）、绿色线框三角形（填充模式）、三个绿点（点填充）、绿三角形（深度偏移）、右半绿三角形（双面模板）、暗橙三角形（混合运算与独立 alpha）、暗红三角形（颜色写掩码）、绿三角形（多渲染目标）、黄三角形（采样边框色）、黄三角形（各向异性）、蓝三角形（mip 偏移）、暗绿三角形（sRGB 采样）、黄三角形（顶点纹理），每幅保持约 1.1 秒，画完隐藏退出。每秒至多一次换幅；除点精灵的 64×64 方块外都只画屏幕中央的小三角形，没有整屏换色 |
| `d3d9probe -tex` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后固定功能采样（无着色器）的静止画面依次各画一幅：红、绿、蓝三个采样三角形（DXT1/3/5 压缩纹理，顶点位置与 `-tri` 相同）、蓝底上的绿矩形加绿三角形（渲染到纹理的采样结果，盖满视口）、红三角形（立方体纹理）、品红三角形（体纹理）、深灰底上的黄色矩形（`StretchRect`，像素 (64,96)-(192,224)），每幅保持约 1.1 秒，画完隐藏退出。每秒至多一次换幅，没有整屏换色 |
| `d3d9probe -const` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；之后六幅静止画面依次各一幅：白三角形（整数常量 `rep` 循环）、左绿右红两个三角形（布尔常量分支）、左绿右黄两个三角形（流频率实例化）、青三角形（用户内存顶点）、黄三角形（多流）、黄三角形（索引的用户内存顶点），每幅保持约 1.1 秒，画完隐藏退出。每秒至多一次换幅，没有整屏换色 |
| `d3d9probe -query` | 可见 | 256×256 深灰（64,64,64）窗口（会话 1）。窗口类背景刷就是深灰，出现即是深灰；只有一幅静止画面：屏幕中央一个绿三角形（顶点与 `-tri` 相同），`Present` 后保持约 1.1 秒再读回、隐藏退出。期间没有换幅、没有整屏换色；视口外的第二个三角形（遮挡计数用的 0 计数相）只在视口外，屏上不可见 |
| `d3d9probe -share` | 不可见 | 建一个从不显示的焦点窗口（`CreateDeviceEx` 必须给焦点窗口），只在离屏共享纹理与 D3D11 纹理上画四象限图样并读回，不调 `Present` |
| `d3d9probe -fs` | 可见 | 全屏独占。窗口出现时就是中灰（128,128,128，类背景刷，显示前 DWM cloak），进全屏后同一时刻只有一种颜色：中灰，不做逐帧变化。显示模式切换 5 次：进全屏、换 1280×720、换回、最小化还原后的 `Reset`、退出；每次之间至少 3 秒，全程不超过 6 次。最小化后桌面露出至少 3 秒再还原；Gamma 一步整屏短暂轻微变暗 3 秒后还原。要预约后运行（运行前遮住或关闭显示器，并与可能看到屏幕的人约定时间） |
| `d3d9probe -removed` | 不可见 | 建一个从不显示的焦点窗口（`CreateDeviceEx` 必须给焦点窗口），不调交到可见窗口的 `Present`；等测试者从外部触发 GPU 引擎复位，只打印移除后各入口的返回码 |
| `d3d9probe` 其余模式 | 不可见 | 建一个从不显示的焦点窗口（`CreateDeviceEx` 必须给焦点窗口），不调 `Present`，不画任何东西 |
| `gammaprobe -ramp`、`gammaprobe -reset` | 可见 | 整屏颜色经 GDI 的 Gamma 斜坡改变：至少 3 秒从当前斜坡渐变到目标（系数不低于 0.70），保持至少 1 秒，再用至少 3 秒恢复恒等；每秒 10 步、每步 100 ms，只有一次渐变出和一次渐变回，不做频闪与红色交替；`-keep` 时停在目标色不动 |
| `gammaprobe -list`、`-dry-run` | 不可见 | 只读当前斜坡或打印计划，不改画面 |
| `wgltri` 全部模式 | 不可见 | 隐藏窗口 |
| `glprobe` 全部子命令 | 不可见 | 只建隐藏窗口（256×256），不调 `ShowWindow`、不调 `SwapBuffers`。`-caps` 只读版本、扩展与常量；`-tess`、`-fp64` 与 `-gl4` 画进 64×64 的帧缓冲对象再读回；`-dxi` 画进帧缓冲对象与离屏纹理，交换链只建不 `Present`；`-dxi9` 另建一个 64×64 的隐藏窗口给 D3D9Ex 设备，只画进离屏表面，从不交帧；`-glexport` 不画任何东西，只往 GL 缓冲与纹理里写数据，D3D 一侧只复制与读回，不建交换链；屏上不出现任何画面 |
| WebGL 页面 | 可见 | 64×64 画布放大到 256×256，脚本同步画完后静止；项名与判据见"不出画面的程序"一节的 WebGL 行 |

### vkswap 运行模式

- 窗口尺寸随模式不同：运行模式（不含 `-fse`）按 `-size` 建（缺省 256×256），`-show` 时才可见；`-fse` 的无边框窗口盖满目标显示器，客户区与显示器矩形相同；`-list` 与探针模式的窗口一直隐藏。
- 背景每帧都清成同一深灰，目标亮度 40 尼特；8 位 SDR 用显示值 0x40（404040），交换链是 SRGB 格式时清屏值先换算成线性值，显示出来仍是 404040（`vkswap.c` 的 `bg_clear_for`）。
- 10 位与 FP16 交换链同样画背景与灰块，取值按格式与色彩空间：`A2B10G10R10_UNORM_PACK32` 配 SDR 用显示值的 10 位码值（背景 257、灰块 578），配 `HDR10_ST2084_EXT` 用 ST2084 的码值（背景 429、灰块 497）；`R16G16B16A16_SFLOAT`（scRGB，1.0 为 80 尼特）用 0.5 与 1.0。
- 窗口类的背景刷和 GDI 自检画的也是 0x40 灰（`vkswap.c` 的 `show_window_dark`）。
- `-show` 时窗口从出现那一刻起就是深灰，之后背景不再变。做法：先 cloak 再显示，用背景刷擦成深灰，`DwmFlush` 之后再取消 cloak。
- 只设背景刷不够：窗口出现后客户区仍是白底，电脑上约 0.3 s，因此还要 cloak。
- 一个 48×48 的灰块在窗口半高处左右往返，亮度 80 尼特：8 位为 0x90（909090），10 位 SDR 为码值 578、HDR10 为 497，scRGB 为 1.0。位置按开始运行以来的时间算，约 240 像素/秒，与帧率无关（`vkswap.c` 的 `run_frames`）。
- 窗口宽或高小于 48 时，灰块边长缩到两者中较小的那个。
- 灰块的画法：帧 0 用 `vkCmdFillBuffer` 填一个设备内存缓冲，每帧用 `vkCmdCopyBufferToImage` 拷进交换链图像。启动时多三步：`vkCreateBuffer(marker)`、`vkAllocateMemory(marker)`、`vkBindBufferMemory(marker)`，之后输出一行 `marker: 48x48 …`，写出灰块取值与像素字节数。
- 灰块按像素填充：8 位 RGBA/BGRA 的像素 4 字节，灰色与通道顺序无关；10 位的像素 4 字节（`A2B10G10R10` 打包，A 取 3）；FP16 的像素 8 字节（四个半精度分量，4 字节填充值重复两次）。不认的格式只画背景，输出一行 `marker: off (swapchain format ...)`。
- `-fse` 的画面与运行模式相同；全屏切换之间停留不少于 3 秒，画面静止。
- `-pwait` 的第 5 项小测把第二条链建在另一个同样大小的窗口上。这个窗口从建立到销毁都不显示（不带 `WS_VISIBLE`、不调 `ShowWindow`），`-show` 时也一样，屏幕上没有变化；小测结束前核对它仍不可见，变为可见时写一行 `second chain: the second window became visible` 并计入失败。不能改成显示：第二条链只呈现 2 帧，显示的话窗口的出现、第一帧与消失三次整窗变化挤在约 0.1 s 内。`-pwait-present-only` 不建这个窗口。
- `-maint1` 的画面与运行模式相同：固定深灰背景加一个 48×48 的慢速平移灰块，背景 40 尼特、灰块 80 尼特；不建额外窗口。
- `-twowin` 开两个可见窗口，并排放在第一个窗口右边再隔 32 像素（放不下时放到它下面，不出工作区），客户区都是 `-size`、不重叠。两个窗口各有一条链（同一台设备），两条线程同时呈现；画面与运行模式相同：固定深灰背景加 48×48 灰块，两个窗口的灰块按同一段时间算位置、同步平移，没有按帧换色与整窗变化。第二个窗口与第一个同一做法先 cloak 再显示；两个窗口都留到整轮结束，`-frames` 小到不足 1 秒时补等到每个窗口显示满 1 秒再关（`-frames` 缺省 600，60 Hz 上约 10 秒）。
- 探针模式的 3 帧也清成同样的深灰，但窗口不显示，输出除版本行外与原来逐行相同；`-list` 只打印、不呈现，窗口一直隐藏。

电脑上的截图核对（NVIDIA，`-show -frames 1500 -size 640x360`，每 0.3 s 抓一次客户区，共 6 张）：

```
shot 0 at 389 ms: client 640x360 at screen (216,239)
  color 64,64,64 n=228060 bbox=(0,0)-(639,359) 640x360
  color 144,144,144 n=2304 bbox=(11,156)-(58,203) 48x48
```

- 背景六张都是 64,64,64。相邻两张只有灰块那一条在变，灰块约 0.32 s 移 80 像素。
- 同一次运行的 STATS 行：`STATS frames=1500 wall_ms=6258.589 fps=239.67 cpu_per_frame_ms=0.906 present_avg_ms=0.039 acquire_avg_ms=0.004 mode=FIFO size=640x360 d3d11=no dcomp=yes`，末行 `RESULT pass exit=0`。

电脑上窗口出现时刻的逐帧核对（NVIDIA，`-show -frames 120 -size 1280x720`）。方法：用 DXGI 桌面复制抓下 DWM 合成的每一帧，只统计窗口客户区的像素；窗口背后先铺一块静止的 181818 深色窗口作基线。

- 窗口在 62 ms 建好，处于 cloak 状态。客户区在 328 ms 一帧之内由 181818 变成 404040，没有过渡帧，也没有白帧。825 ms 起出现灰块。
- 全部 185 帧的白色像素占比都是 0，出现时刻前后没有漏帧。`RESULT pass exit=0`。

### d3d11probe -window

- 三个窗口依次出现：BitBlt 模型（`window_frames`）、`win_flip_seq`、`win_flip_disc`。窗口置顶，左上角在屏幕 (64,64)，客户区按 `-winsize`，缺省 256×256。
- 每帧整窗清屏，再在左上四分之一画三角。颜色随渐变位置 t 从 0 走到 1：背景 RGB(t, 1−t, 0.3)，由绿变品红；三角 RGB(1−t, t, 0.6)，由品红变绿青（`d3d11probe.c` 的 `run_window`）。
- 最后一帧背景 RGB(255,0,76)，三角 RGB(0,255,153)。三项的屏上取色判据就是这两个颜色。
- BitBlt 模型项（`window_frames`）也按屏上取色判，不只判 `Present` 成功：最后一帧交出、`DwmFlush` 之后，从整屏 DC 读左上 1/4 中心（三角色）与右下 1/4 中心（清屏色），期望色取最后一帧实际画的颜色（±4）。读的是屏幕上的像素，不是交换链缓冲。
- 保持窗口期间另经 `GetDC(hwnd)` 读同样的两点，打印成 `GDI px ... reference only`，不计 PASS。Blt 模型下它读的是驱动 GDI 重定向的位图；GPU 交帧路线下这张位图可能不再更新。
- 每帧 `Present(1,0)` 后睡 16 ms，约每秒 30 帧。缺省 120 帧，渐变约 4 秒走完，属于慢速渐变。
- 渐变每帧最多走满幅的 1/29。帧数少于 30 时只画渐变的最后一段，最后一帧颜色不变，判据照用。
- 每个窗口至少显示 1 秒。撤窗口时先隐藏，再释放交换链，窗口不会退回白底。
- 窗口从出现那一刻起就是深灰（404040），直到第一帧画上。做法：窗口类背景刷是深灰（`DKGRAY_BRUSH`），先 cloak 再显示，擦成深灰并 `DwmFlush` 之后再取消 cloak。
- "至少显示 1 秒"从取消 cloak 起算。两个窗口交接时最多三次变化：上一个窗口消失、深灰窗口出现、深灰变成第一帧。

### d3d11probe -dcomp

- 三个 256×256 窗口依次出现：`dcomp_composition`、`dcomp_hwnd_flip`、`dcomp_hwnd_blt`。位置同 `-window`。
- 每帧整窗清成底色，再把左上 128×128 拷成块色。底色 RGB(t, 1−t, B)，块色 RGB(1−t, t, 0.6)。B 三项分别是 0.25、0.45、0.65（`d3d11probe.c` 的 `run_dcomp_item`）。
- 最后一帧底色 (255,0,64)、(255,0,115)、(255,0,166)，块色 (0,255,153)。逐像素判据按这两个颜色。
- 缺省 30 帧，约 1 秒走完渐变。
- 渐变步长上限、每窗至少 1 秒、先隐藏再释放、窗口出现时就是深灰，都与 `-window` 相同。保持秒数给 0 时窗口也至少显示 1 秒。
- 先释放 DirectComposition 对象再关窗会让中间窗口退回白底一下。现在的顺序保证不出现。

电脑上窗口出现时刻的逐帧核对（WARP）。方法同 vkswap 一节：DXGI 桌面复制抓下每一帧，只统计窗口客户区，窗口背后铺静止的 181818 深色窗口。

- `-warp -window 30 2 -winsize 640x480`：三个窗口都在一帧之内由 181818 变成 404040，约 20～40 ms 后变成第一帧，背景 (0,255,76)、三角 (255,0,153)。全程没有白帧，出现时刻前后没有漏帧。`RESULT pass=7 fail=0 exit=0`。
- `-warp -dcomp`：三个窗口同样没有白帧，白色像素占比全程为 0。第三个窗口取消 cloak 时上一个窗口的淡出动画未结束，两者颜色渐变过渡。`RESULT pass=5 fail=0 exit=0`。

### glprobe

`glprobe` 是 OpenGL 4.x 的探针，每个子命令查一组能力，`-h` 列出全部子命令。它只建一个 256×256 的隐藏窗口，不调 `ShowWindow`，不调 `SwapBuffers`，屏幕上不出现任何画面。`-caps` 只读版本串、扩展串与常量；`-tess`、`-fp64`、`-gl4`、`-dxi` 与 `-dxi9` 只把图画进帧缓冲对象或离屏纹理（`-dxi9` 的 D3D 一侧画进离屏渲染目标），再读回判；`-dxi` 另建一个 64×64 的交换链，只建不 `Present`；`-dxi9` 另建一个 64×64 的隐藏窗口给 D3D9Ex 设备，从不交帧；`-glexport` 不画任何东西，只往 GL 缓冲与纹理里写数据，D3D 一侧只复制与读回。

`-caps` 判两件事：核心配置与兼容配置各建一次上下文（每个配置都从请求 4.6 向下试到 3.2，第一个建成的留下）；核心配置报的 `GL_VERSION` 必须等于按 mesa 的版本判定计算出的最高版本，兼容配置只要求上下文建成。

输出行：

| 行 | 内容 |
|---|---|
| `GLP-CAPS` | 配置（`core` 或 `compat`）、`GL_VERSION`、`GL_SHADING_LANGUAGE_VERSION`、`GL_RENDERER` 与请求的版本 |
| `GLP-GAP` | 一项缺口：版本、种类（`ext` 或 `const`）、扩展串名或 GL 常量名、实得值与要求值。没有缺口时不出现 |
| `GLP-NEXT` | 该配置满足的最高版本 `reached` 与第一个缺口的版本 `first_missing`，全部满足时后者为 `none` |

- 版本要求表由 `gen_glprobe_reqs.py` 从 mesa 的 `compute_version`（4.0～4.6 各级）与 `extensions_table.h` 生成，每级列出该级新增的条件；生成的文件不手工修改。
- 两个层级项按纹理边长换算后再比：`GL_MAX_CUBE_MAP_TEXTURE_SIZE` 与 `GL_MAX_3D_TEXTURE_SIZE` 的实得值是 `1 + floor(log2(边长))`，即 mip 层级数。
- 放在驱动包的 `vulkan\` 目录里运行时用本项目的 OpenGL 库（同目录的 `opengl32.dll` 与 `libgallium_wgl.dll`）；同目录没有它们时用系统 `opengl32` 找到的驱动。
- 退出码：0 全过，1 有判据项失败，2 窗口或像素格式失败，4 看门狗超时，10 `abort()`，64 用法错。

### glprobe -tess

验证细分着色器的四种细分与细分之后的补丁号。需要 OpenGL 4.0 与 `GL_ARB_tessellation_shader`；上下文低于 4.0 或没有该扩展时五个子测试都记 `SKIP`，原因 `no_tess`，退出码仍为 0。

```
mesa\tests\out\arm64\glprobe.exe -tess
```

- 只画进一个 64×64 的 `GL_RGBA8` 帧缓冲对象，窗口一直隐藏。补丁覆盖整个视口，细分求值着色器把 `gl_TessCoord` 映射成位置，片元颜色写 `(u, v, 0, 1)`，其中 u、v 是细分坐标。
- 帧缓冲对象里的图样：
  - `tess_quads_4`：四边形域、等间距、内外级别全为 4。整幅是一个细分四边形网格，像素 (x, y) 的颜色为 (x/64, y/64, 0)。
  - `tess_tri_3`、`tess_tri_4`：三角形域，级别分别为 3 与 4。整幅是占满左下三角的细分三角形网格，颜色同上。
  - `tess_iso_3x5`：等值线，外级别 (3, 5)。整幅是三条水平线、每条分 5 段，颜色随位置渐变。
  - `tess_primid`：一次画 4 个补丁，补丁 i 占第 i 个象限，片元着色器写 `gl_PrimitiveID * 60`。整幅是四个纯色方块：左下黑、右下 (60,0,0)、左上 (120,0,0)、右上 (180,0,0)。
- 判据：

  | 子测试 | 判据 |
  |---|---|
  | `tess_quads_4` | `GL_PRIMITIVES_GENERATED` 为 32 个图元；像素 (32,32) 的颜色为 (130,130,0)，每通道容差 ±3（像素中心 32.5/64 = 0.5078，换成 8 位是 129.5） |
  | `tess_tri_3` | 13 个图元 |
  | `tess_tri_4` | 24 个图元 |
  | `tess_iso_3x5` | 15 条线段 |
  | `tess_primid` | 四个象限中心 (16,16)、(48,16)、(16,48)、(48,48) 的红通道为 0、60、120、180，容差 ±1；绿、蓝通道为 0 |

- 图元数由 OpenGL 4.6 第 11.2.2 节的环形结构决定：三角形域与四边形域每向内一环少 2 段，等值线的线段数是线数乘每线的段数。这五组都用等间距与整数级别，因此计数固定。
- 输出行：每个子测试一行 `TEST <名> PASS|FAIL|SKIP [reason=…]`；其前一行 `GLP-TESS` 写实测与期望（图元数或读回像素）。失败原因有 `no_tess`、`query_failed`、`mismatch`、`program`、`missing_entry_point`、`no_framebuffer`。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`）：

  ```
  GLP-TESS name=tess_quads_4 primitives=32 expect=32
  GLP-TESS name=tess_quads_4 pixel=(32,32) rgba=129,129,0,255 expect=130,130,0 tol=3
  GLP-TESS name=tess_iso_3x5 primitives=15 expect=15
  GLP-TESS name=tess_primid patch=3 pixel=(48,48) rgba=180,0,0,255 expect_r=180 tol=1
  TEST tess_primid PASS
  RESULT pass=5 fail=0 exit=0
  ```

### glprobe -fp64

验证双精度：一部分是计算着色器的运算结果，另一部分是 64 位顶点属性。计算着色器一部分需要 OpenGL 4.3 与 `GL_ARB_compute_shader`，不满足时 `fp64_compute` 记 `SKIP`，原因 `no_compute`；顶点属性一部分需要 4.1 与 `GL_ARB_vertex_attrib_64bit`，不满足时 `fp64_vs_attrib` 记 `SKIP`，原因 `no_vertex_attrib_64bit`。两项各判各的，跳过不计入 pass 与 fail。

```
mesa\tests\out\arm64\glprobe.exe -fp64
```

- `fp64_compute` 不画任何东西。计算着色器读一个着色器存储缓冲里的 6 组 (a, b, c)，每组写 a+b、a-b、a*b、a/b、sqrt(|a|)、fma(a,b,c)、floor(a)、fract(a) 与 `floatBitsToUint(float(a))`，另写第 0 组的 a 加统一变量 1e-10、三个整数（`INT32_MAX`、`INT32_MIN`、16777217）转双精度。每组单独派发一次，读回后按 IEEE 754 位型比较。
- `fp64_vs_attrib` 画进一个 64×64 的 `GL_RGBA8` 帧缓冲对象：整幅黑底，一个 1 像素的白色点精灵在 (40,24)，(24,40) 保持黑色。位置由 `glVertexAttribLPointer` 以 `dvec2` 交出，属性值比像素中心多 1e-12，顶点着色器在双精度下减去这个偏移再转单精度。像素取中心而不是边界：点正好落在像素边界时，归属由实现的填充规则决定。
- 判据：

  | 运算 | 判法 |
  |---|---|
  | 加、减、乘、`floor`、`fract`、`float(a)`、整数转换、`a0 + 1e-10` | 与 IEEE 754 双精度的期望位型逐位相同 |
  | 除、平方根、`fma` | 逐位相同，或相对误差不超过 2^-40 |
  | 期望值是次正规数的一项 | 精确值或 0 都接受（规范允许把次正规数冲刷成 0） |
  | 第 1 组的 `a/b` | 必须是正无穷 |

- 相对误差门限 2^-40 的依据：规范只要求双精度至少与单精度一样好（OpenGL 4.6 第 7.12 节的精度下限是 2^-23），2^-40 远严于它，能认出"被降成单精度"（第 0 组的 `a0 + 1e-10` 在单精度下与 `a0` 相同）。
- 除、平方根与 `fma` 放过一点误差的依据：软件双精度的倒数与平方根走迭代逼近，不保证逐位相同（`nir_lower_double_ops.c`）。加减乘在 `float64.glsl` 里是按就近舍入写的，因此要求逐位相同。
- 输出行：每组一行 `FP64 group=<i> ms=<毫秒>`（派发加 `glFinish` 的耗时，只作性能参照，不判）、每个不符项一行 `GLP-FP64 group=<i> op=<名> expected=0x… got=0x…`、读回像素一行。末行 `RESULT pass=<n> fail=<n> exit=<n>`。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，硬件双精度，逐位相同）：

  ```
  FP64 group=0 ms=2.375
  FP64 group=5 ms=0.070
  TEST fp64_compute PASS
  GLP-FP64 name=fp64_vs_attrib pixel=(40,24) rgba=255,255,255,255 expect=white
  GLP-FP64 name=fp64_vs_attrib pixel=(24,40) rgba=0,0,0,255 expect=black
  TEST fp64_vs_attrib PASS
  RESULT pass=2 fail=0 exit=0
  ```

- 第 0 组的耗时含着色器的首次编译，其余各组是稳定的派发耗时。

- 开发板上的 zink 恒报 `doubles` 为真：Vulkan 没有 `shaderFloat64` 时，双精度运算换成 `float64.glsl` 的软件实现，因此 `GL_ARB_gpu_shader_fp64` 在 4.0 上就有；`fp64_compute` 仍要等 4.3 与 `GL_ARB_compute_shader`，`fp64_vs_attrib` 要等 4.1。

### glprobe -gl4

验证 OpenGL 4.0～4.6 每一级的两项代表功能，共 14 个子测试。上下文版本低于某一级时，该级的两个子测试记 `SKIP`，原因 `gl_<主><次>`（例如 `gl_41`），跳过不计入 pass 与 fail；判据要用的入口在上下文里取不到时该项记 `FAIL`，原因 `missing_entry_point`。

```
mesa\tests\out\arm64\glprobe.exe -gl4
```

- 除 `gl43_compute_ssbo` 只建存储缓冲、不建帧缓冲对象外，每个子测试各建一个 64×64 的 `GL_RGBA8` 帧缓冲对象、自己清屏、结束时删掉自己建的对象；前一项失败不影响后一项。只画进帧缓冲对象，窗口一直隐藏，屏上不出现任何画面。
- 判据：读回颜色的每通道容差 ±2，计数类逐值相同。
- 帧缓冲对象里的图样与判据：

| 子测试 | 级 | 帧缓冲对象里的图样 | 判据 |
|---|---|---|---|
| `gl40_cube_array` | 4.0 | 整幅按方向 (1,0,0) 采一个两层立方体数组纹理；第 1 层的 +X 面绿，同层另 5 面与第 0 层全黑 | 采样第 1 层为绿、第 0 层为黑，各读 (32,32) |
| `gl40_sample_shading` | 4.0 | 4 倍多重采样缓冲里按 `gl_SampleID` 把红通道写成 0、85、170、255，再解析到单采样纹理 | 中心红通道 128（四个采样的平均值 127.5）；`GL_MAX_SAMPLES` 小于 4 时 FAIL，原因 `no_4x_multisample` |
| `gl41_viewport_array` | 4.1 | 几何着色器把一个属性全由 `gl_VertexID` 算的三角形按 `gl_ViewportIndex` 发到四个视口，视口 i 覆盖第 i 个象限，红通道为 i × 60 | 四个象限中心的红通道 0、60、120、180 |
| `gl41_tex_limits` | 4.1 | 两个达到 4.1 下限的纹理：16384×4 的二维与 2048×2×2 的三维，最后一列与最后一层蓝，各用 `texelFetch` 取一次 | 两次都读回蓝，且没有 GL 错误；失败时打印实测的 `GL_MAX_TEXTURE_SIZE`、`GL_MAX_3D_TEXTURE_SIZE` 与错误码 |
| `gl42_image_store` | 4.2 | 片元着色器对 64×64 每个像素 `imageStore` 一次 (x, y, 0, 1)，同时对原子计数器加一 | 4096 个像素逐像素等于坐标编码；计数器为 4096 |
| `gl42_bptc` | 4.2 | 一块 4×4 的 BPTC 数据块（`GL_COMPRESSED_RGBA_BPTC_UNORM`，BC7 模式 6）整幅采样；数据块与期望值在 `glprobe_core.h`，位布局按 OpenGL 4.6 核心规范附录 D.2 指向的 Khronos Data Format Specification 1.1 中 "BPTC2 Compressed Texture Image Formats" 一章 | 没有 GL 错误；颜色 (254, 0, 128, 254) |
| `gl43_compute_ssbo` | 4.3 | 不画图：4 个工作组各 64 个调用，每个把 `gl_GlobalInvocationID.x` 原子加到存储缓冲 | 和为 32640（0～255 之和） |
| `gl43_texture_view` | 4.3 | 整幅采样一个 `GL_RGBA8` 纹理的 `GL_RGBA8UI` 视图，原数据每通道取 x×4、y×4、128、255 | 整幅逐字节等于原数据，另把视图本身整数读回逐字节相同 |
| `gl44_buffer_storage` | 4.4 | 用 `glBufferStorage` 建持久映射的顶点缓冲，映射后写入一个三角形，颜色 (0,200,100) | 中心 (32,32) 为 (0,200,100)，角落 (2,2) 为底色 |
| `gl44_clear_texture` | 4.4 | 不画图：`glClearTexImage` 把 64×64 清成 (10,20,30,40) | 整幅逐字节相同 |
| `gl45_cull_distance` | 4.5 | 左下象限一个绿三角形；右下象限同形状的蓝三角形把 `gl_CullDistance[0]` 写成 -1 | 左下为绿，右下为底色（蓝三角形被丢掉） |
| `gl45_dsa` | 4.5 | `glCreateTextures`、`glTextureStorage2D`、`glTextureSubImage2D` 建 64×64 纹理并整幅采样，每通道取 x×4、y×4、(x 异或 y)×4、255 | 整幅与原数据相同 |
| `gl46_indirect_count` | 4.6 | `glMultiDrawArraysIndirectCount`：命令缓冲 3 条、计数缓冲写 2，`gl_DrawID` 决定画到哪个象限与红通道，绿通道固定 128 | 左下红 0、右下红 60、两个上象限为底色 |
| `gl46_polygon_offset_clamp` | 4.6 | 带深度缓冲。第一幅整幅、窗口深度 0.5，打开多边形偏移并把偏移量钳到 0.25；第二幅画下半幅、深度 0.4；第三幅画上半幅、深度 0.8 | 下半幅是第二幅的颜色（0.4 < 0.75 通过），上半幅仍是第一幅的颜色（0.8 > 0.75 不通过） |

- `gl42_image_store`、`gl43_texture_view` 的图像与纹理视图要求不可变存储（`glTexStorage2D`）：用 `glTexImage2D` 建的纹理绑到 image unit 不报错，但 `imageStore` 不落地；`glTextureView` 对可变的原纹理报 `GL_INVALID_OPERATION`。
- `gl40_sample_shading` 的 4 倍多重采样渲染缓冲解析到单采样纹理用 `glBlitFramebuffer`。
- `gl41_viewport_array` 的视口号由几何着色器用 `flat` 变量交给片元着色器：`gl_ViewportIndex` 在片元着色器里要 GLSL 4.30，与 4.1 的上下文不符。
- `gl46_polygon_offset_clamp` 的偏移量取 `units` 为 1e9（深度斜率 0），远大于钳值 0.25。不钳时第一幅的窗口深度会到 1.0，上半幅的 0.8 就会通过，判据即失败。
- 输出行：每个子测试一行 `TEST <名> PASS|FAIL|SKIP [reason=…]`，其前有 `GLP-GL4` 诊断行（读回像素、计数、纹理上限、解码结果、GL 错误码）。失败原因有 `no_framebuffer`、`no_depth_framebuffer`、`no_multisample_framebuffer`、`no_4x_multisample`、`no_4_viewports`、`program`、`upload_failed`、`map_failed`、`missing_entry_point`、`mismatch`。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`，14 项全过）：

  ```
  GLP-GL4 version="4.6.0 NVIDIA 610.88" cases=14
  GLP-GL4 name=gl40_sample_shading pixel=(32,32) rgba=127,0,0,255 expect=128,0,0 tol=2
  GLP-GL4 name=gl42_bptc decoded_texel0=254,0,128,254
  GLP-GL4 name=gl42_bptc pixel=(32,32) rgba=254,0,128,254 expect=254,0,128,254 tol=2
  GLP-GL4 name=gl42_image_store counter=4096 expect=4096 image_mismatch=0
  GLP-GL4 name=gl46_polygon_offset_clamp depths a=0.50+clamp=0.75 b_pass=0.40 b_fail=0.80
  TEST gl46_polygon_offset_clamp PASS
  RESULT pass=14 fail=0 exit=0
  ```

### glprobe -dxi

验证 D3D11 与 D3D10 资源的互操作（`WGL_NV_DX_interop` 与 `WGL_NV_DX_interop2`）。扩展串里没有这两个名字时，先打印环境行 `GLP-DXENV`，再把十项全记 `SKIP`，原因 `no_extension`；扩展在而入口取不到时全记 `FAIL`，原因 `missing_entry_point`。扩展在但一处也开不成互操作设备时全记 `FAIL`，原因 `no_interop_device`。

```
mesa\tests\out\arm64\glprobe.exe -dxi
```

- 只建隐藏窗口；交换链只建不 `Present`。GL 一侧只画进帧缓冲对象与离屏纹理，屏幕上不出现任何画面。
- 除 `dxi_write_discard` 外，每个子测试做一次完整往返：D3D 写图样甲 → 锁定 → GL 读回逐像素比对甲 → GL 写图样乙 → 解锁 → D3D 读回逐像素比对乙。`dxi_write_discard` 不做 D3D → GL 的读回：D3D 写图样甲后锁定，GL 只清左半，解锁后 D3D 只比左半。二维类的图样是 64×64 的四色象限，按纹理的行序（第一行在上）上排为红、绿，下排为蓝、黄；乙是另外四种颜色。每通道容差 ±1。
- 一张纹理的行序在 D3D 的子资源与 GL 的帧缓冲坐标里相同：D3D 子资源的第一行、`glReadPixels` 的 `y=0` 与 `glGetTexImage` 的第一行都是同一行，比对时不需要翻转。
- 设备与 GL 在同一适配器上：先按本文"缺省选适配器"一节的公共规则挑（开发板上是 RK3588 的 GPU 适配器），再依次对每台适配器建设备并调 `wglDXOpenDeviceNV`，第一个返回非空的留下。别的适配器上的设备按规范返回 `ERROR_NOT_SUPPORTED`，因此这一步同时验证 LUID 对照。设备按 FL 11_1 → 11_0 → 10_1 → 10_0 逐个试。
- 子测试：

| 子测试 | 路线 | 图样与判据 |
|---|---|---|
| `dxi_tex_nthandle` | 零拷贝，NT 句柄 | `MISC_SHARED \| MISC_SHARED_NTHANDLE` 的 64×64 二维纹理注册为 `GL_TEXTURE_2D`，四色象限往返。注册被驱动拒绝时记 `SKIP`，原因 `register_failed` |
| `dxi_tex_kmt` | 零拷贝，全局句柄 | `MISC_SHARED` 的 64×64 二维纹理注册为 `GL_TEXTURE_2D`，四色象限往返 |
| `dxi_tex_plain` | 副本 | 不带共享标志的 64×64 二维纹理，四色象限往返 |
| `dxi_rb_backbuffer` | 副本 | 交换链后备缓冲的 `GetBuffer(0)` 注册为 `GL_RENDERBUFFER`；甲为四色象限，乙为纯绿 (0,192,32)，D3D 整张读回必须是绿 |
| `dxi_cube` | 副本 | 六个面各一个纯色（`MISC_TEXTURECUBE`，6 层），GL 按 +X、-X、+Y、-Y、+Z、-Z 六个方向各采一次中心像素；再把六面写成另外六个纯色，D3D 逐面读回 |
| `dxi_array` | 副本 | 四层二维数组，每层四色象限，GL 逐层读回、逐层写入，D3D 逐层读回 |
| `dxi_buffer` | 暂存 | 4096 字节缓冲：D3D 写逐字节图样甲，GL 经 `glGetBufferSubData` 读回比对；GL 用 `glBufferSubData` 写图样乙，D3D 读回比对 |
| `dxi_tex3d` | 暂存 | 16×16×4 三维纹理，逐纹素图样（红通道编 x、绿通道编 y、蓝通道编 z，两份互不相同）；GL 用 `glGetTexImage` 读、`glTexSubImage3D` 写 |
| `dxi_write_discard` | 副本 | 按 `READ_WRITE` 注册后经 `wglDXObjectAccessNV` 改成 `WGL_ACCESS_WRITE_DISCARD_NV`；锁定后 GL 只清左半，解锁后 D3D 读回左半，右半的内容按规范未定义、不判 |
| `dxi_d3d10` | 零拷贝，全局句柄 | `D3D10CreateDevice1` 的设备上带 `MISC_SHARED` 的 64×64 二维纹理（`D3D10CreateDevice1` 取的设备先打开多线程保护），四色象限往返 |

- 环境行 `GLP-DXENV` 的字段：

| 字段 | 内容 |
|---|---|
| `d3d11` | 固定写出的标记，与 `-dxi9` 的 `d3d9ex` 区分 |
| `device5` | 设备能否 `QueryInterface` 到 `ID3D11Device5`（共享栅栏的前提） |
| `mt_protected` | `ID3D11Multithread` 的多线程保护是否打开（规范要求应用打开） |
| `fence_shared_hr` | `ID3D11Device5::CreateFence(0, D3D11_FENCE_FLAG_SHARED)` 的 hr；没有 `device5` 时写 `none` |
| `fence_handle_hr` | `ID3D11Fence::CreateSharedHandle` 的 hr；没有栅栏时写 `none` |
| `misc_shared_kmt` | 带 `SHARED` 的二维纹理的全局句柄：`nonempty`、`empty` 或 `noresource`（资源建不成） |
| `misc_nthandle_hr` | 带 `SHARED \| SHARED_NTHANDLE` 的二维纹理的 `IDXGIResource1::CreateSharedHandle` 的 hr |
| `backbuffer fmt= bind= misc= usage=` | 交换链后备缓冲的描述；交换链建不成时 `fmt=none` |

- 输出行：`GLP-DXEXT`（两个扩展名在不在扩展串里）、每项一行 `GLP-DXI name=<子测试> path=<zero-copy|copy|staging>`、`GLP-DXI-ITEM`（适配器列表与选法理由、设备、开互操作设备的结果、每一步的值、首个坏像素）、`GLP-DXENV` 与 `GLP-DXENV-ITEM`（环境行取不到的项各一行，写明对象、字段与 hr）。
- 失败原因：`no_d3d11`、`no_context`、`no_extension`、`missing_entry_point`、`no_interop_device`、`no_adapter`、`no_framebuffer`、`create_texture`、`create_buffer`、`register`、`lock`、`unlock`、`object_access`、`framebuffer`、`gl_read`、`gl_write`、`d3d_fill`、`d3d_readback`、`mismatch_d3d_to_gl`、`mismatch_gl_to_d3d`、`create_d3d10_device`、`open_device`、`no_d3d10`、`no_swapchain`、`program`、`out_of_memory`。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`，九项 PASS、一项 SKIP）：

  ```
  GLP-DXENV d3d11 device5=1 mt_protected=0 fence_shared_hr=0x00000000 fence_handle_hr=0x00000000 misc_shared_kmt=nonempty misc_nthandle_hr=0x00000000 backbuffer fmt=28 bind=0x20 misc=0x0 usage=0
  GLP-DXI-ITEM register resource=… name=1 type=0x0de1 access=0x0001 failed gle=3221684334(unknown)
  TEST dxi_tex_nthandle SKIP reason=register_failed
  TEST dxi_cube PASS
  RESULT pass=9 fail=0 exit=0
  ```

- NVIDIA 的驱动不接受 `MISC_SHARED_NTHANDLE` 的资源做互操作（`wglDXRegisterObjectNV` 返回 FALSE，`GetLastError` 为 0xC007006E，即十进制 3221684334；低 16 位 0x006E 为 110，即 `ERROR_OPEN_FAILED`），因此电脑上 `dxi_tex_nthandle` 记 `SKIP`。程序的名字表按整个 `DWORD` 比对，0xC007006E 不在表中，因此输出行写 `unknown`。本项目的实现按规范接受 NT 句柄，开发板上该项的判据以开发板日志为准。

### glprobe -dxi9

验证 D3D9Ex 资源的互操作（`WGL_NV_DX_interop` 与 `WGL_NV_DX_interop2`）。扩展串里没有这两个名字时，先打印环境行 `GLP-DXENV`，再把五项全记 `SKIP`，原因 `no_extension`；扩展在而入口取不到时全记 `FAIL`，原因 `missing_entry_point`；扩展在但一处也开不成互操作设备时全记 `FAIL`，原因 `no_interop_device`。

```
mesa\tests\out\arm64\glprobe.exe -dxi9
```

- 只建隐藏窗口：GL 用 256×256 的那个，D3D9Ex 设备另用一个 64×64 的窗口（不带像素格式）。两个窗口都不 `ShowWindow`，不 `Present`，D3D9 设备建的 64×64 后备缓冲从不交帧，屏幕上不出现任何画面。
- 设备：`Direct3DCreate9Ex`，窗口模式，`D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE | D3DCREATE_MULTITHREADED`（扩展规范要求 D3D9Ex 设备打开多线程保护）。适配器按"缺省选适配器"一节的公共规则挑，其余按序号跟在后面；逐个建 D3D9Ex 设备并调 `wglDXOpenDeviceNV`，第一个返回非空的留下。D3D9 运行时只列有显示输出的适配器：渲染设备不在表里时每台打一行 `GLP-DXI9-ITEM open_device … result=failed gle=…`，五项按 `no_interop_device` 记 `FAIL`。
- 画面内容：D3D 一侧用四次 `ColorFill` 把 64×64 的渲染目标写成四色象限，图样甲按存储的行序与左右半是：第 0～31 行左半 `255,0,0`、右半 `0,255,0`；第 32～63 行左半 `0,0,255`、右半 `255,255,0`。GL 一侧读回后改成图样乙：第 0～31 行左半 `0,128,255`、右半 `255,0,255`；第 32～63 行左半 `255,255,255`、右半 `0,255,255`。D3D 再读回。只有离屏表面，没有可见窗口，也没有动画。
- 行序：D3D 的 `ColorFill` 矩形、`GetRenderTargetData` 的 `LockRect` 与 GL 的 `glReadPixels` 都按资源存储的第一行，比对时不翻转。
- 往返：D3D 写图样甲 → 锁定 → GL 读回逐像素比对 → GL 写图样乙 → 解锁 → 等 D3D 设备上的工作完成（事件查询）→ `GetRenderTargetData` 到系统内存表面读回逐像素比对。每通道容差 ±1。
- 子测试：

| 子测试 | 路线 | 图样与判据 |
|---|---|---|
| `dxi9_rt_shared` | 零拷贝，交句柄 | 带 `pSharedHandle` 的 64×64 渲染目标，`wglDXSetResourceShareHandleNV` 交句柄后注册为 `GL_RENDERBUFFER`，四色象限往返。注册被驱动拒绝时记 `SKIP`，原因 `register_failed` |
| `dxi9_tex_shared` | 零拷贝，交句柄 | 带 `pSharedHandle` 的 64×64 渲染目标纹理，交句柄后注册为 `GL_TEXTURE_2D`，四色象限往返。注册被驱动拒绝时记 `SKIP`，原因 `register_failed` |
| `dxi9_rt_plain` | 副本 | 不交句柄的 64×64 渲染目标，注册为 `GL_RENDERBUFFER`，四色象限往返 |
| `dxi9_vb` | 暂存 | `D3DUSAGE_DYNAMIC` 的 4096 字节顶点缓冲注册为 `GL_NONE`：D3D 用 `Lock` 写逐字节图样甲，GL 经 `glGetBufferSubData` 读回比对；GL 用 `glBufferSubData` 写图样乙，D3D 用 `Lock(D3DLOCK_READONLY)` 读回比对 |
| `dxi_errors` | 错误码 | 13 类（14 条 item 行），用 D3D9Ex 与 D3D11 各一台设备。每一条打印返回值与 `GetLastError`，与规范的期望逐条比较 |

- `dxi_errors` 的 13 类（`share_twice` 打 `share_twice_first`、`share_twice_second` 两条，共 14 条 item 行）：

| 项 | 期望 |
|---|---|
| `d3d9_device` | 非 Ex 的 `IDirect3DDevice9` 交 `wglDXOpenDeviceNV`：`NULL`、`ERROR_NOT_SUPPORTED` |
| `no_context` | 没有 current 的 GL 上下文时注册：`NULL`、`ERROR_INVALID_HANDLE` |
| `access3` | `access` 为 3：`NULL`、`ERROR_INVALID_DATA` |
| `texture3d` | `GL_TEXTURE_3D` 注册二维表面：`NULL`、`ERROR_INVALID_DATA` |
| `lock_twice` | 已锁的对象再锁：`FALSE`、`ERROR_BUSY` |
| `unlock_not_locked` | 未锁定的对象解锁：`FALSE`、`ERROR_NOT_LOCKED` |
| `unregister_while_locked` | 锁定中注销：`FALSE`、`ERROR_BUSY` |
| `access_while_locked` | 锁定中改访问方式：`FALSE`、`ERROR_BUSY` |
| `other_device` | 对象交给另一台互操作设备锁定：`FALSE`、`ERROR_INVALID_DATA` |
| `share_twice_first`、`share_twice_second` | 同一 D3D9 资源交两次句柄：第一次 `TRUE`，第二次 `FALSE`。规范没有为第二次定错误码，只判返回值 |
| `set_handle_d3d11` | D3D11 资源交句柄：`TRUE`（interop2：不是错误，没有作用） |
| `dynamic_texture` | D3D11 `USAGE_DYNAMIC` 的二维纹理注册：`NULL`、`ERROR_OPEN_FAILED`。interop2 要求 D3D11 资源的用法是 `USAGE_DEFAULT`，本包的判定同样拒绝可锁定的资源。D3D9 的 `D3DUSAGE_DYNAMIC` 纹理不属这一项：规范对 `IDirect3DTexture9` 只要求 `D3DPOOL_DEFAULT` |
| `multi_lock` | 一次锁三个对象、其中一个已锁：`FALSE`、`ERROR_BUSY`；另两个仍未锁定（各自再锁一次成功） |

- `multi_lock` 只验锁定侧的"一个也不锁"。解锁失败时"一个也不解"由判定头的锁状态单测覆盖。

- `GetLastError` 的判据按错误码名比较：取值本身是规范里的错误码时直接比较；系统组件把 HRESULT 交给 `SetLastError` 时高位不是 0（例如 `0xC007000D`），此时按低 16 位取名字再比较，输出行同时打印整个取值与该名字。
- 环境行 `GLP-DXENV` 的字段：

| 字段 | 内容 |
|---|---|
| `d3d9ex` | 固定写出的标记，与 `-dxi` 的 `d3d11` 区分 |
| `rt_shared_hr` | `CreateRenderTarget(..., pSharedHandle)` 的 hr；没有设备时 `none` |
| `rt_handle` | 同一渲染目标的共享句柄：`nonempty`、`empty` 或 `none`（没建成） |
| `tex_shared_hr` | `CreateTexture(..., D3DUSAGE_RENDERTARGET, pSharedHandle)` 的 hr |
| `stretch_from_tex` | `StretchRect` 从渲染目标纹理的第 0 级表面到同尺寸的渲染目标：`1` 成功、`0` 失败；没尝试时 `none` |

- 输出行：`GLP-DXEXT`（两个扩展名在不在扩展串里）、每项一行 `GLP-DXI9 name=<子测试> path=<zero-copy|copy|staging>`、`GLP-DXI9-ITEM`（适配器列表与选法理由、设备、开互操作设备的结果、每一步的值、首个坏像素、错误码组的每一条）、`GLP-DXENV` 与 `GLP-DXENV-ITEM`（环境行取不到的项各一行，写明对象、字段与 hr）。
- 错误码组的每一条一行 `GLP-DXI9-ITEM errors item=<项> call=<入口> result=<NULL|non-NULL|TRUE|FALSE> gle=0x…(<错误码名>) expect=… verdict=<ok|bad>`，末行 `GLP-DXI9-ITEM errors kinds=13 items=14 bad=<n> skipped=<n>`。做不成的项记 `skipped` 并打印原因，不计入 `bad`。
- 失败原因：`no_window`、`no_d3d9ex`、`no_context`、`no_extension`、`missing_entry_point`、`no_interop_device`、`no_framebuffer`、`create_render_target`、`create_texture`、`create_vertex_buffer`、`get_surface_level`、`share_handle`、`register`、`lock`、`unlock`、`framebuffer`、`gl_read`、`gl_write`、`d3d_fill`、`d3d_readback`、`mismatch_d3d_to_gl`、`mismatch_gl_to_d3d`、`gen_renderbuffer`、`error_code_mismatch`、`out_of_memory`。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，`4.6.0 NVIDIA 610.88`，四项 PASS，错误码组 FAIL）：

  ```
  GLP-DXENV d3d9ex rt_shared_hr=0x00000000 rt_handle=nonempty tex_shared_hr=0x00000000 stretch_from_tex=1
  TEST dxi9_rt_shared PASS
  TEST dxi9_tex_shared PASS
  TEST dxi9_rt_plain PASS
  TEST dxi9_vb PASS
  TEST dxi_errors FAIL reason=error_code_mismatch
  RESULT pass=4 fail=1 exit=1
  ```

- NVIDIA 的驱动在错误码组里与规范不同的六项（`dynamic_texture` 不在其中）：
  1. `d3d9_device`：非 Ex 的 `IDirect3DDevice9` 也能打开，返回非空（规范说 WDDM 上不能用）。
  2. `texture3d`：类型不对时返回 `ERROR_OPEN_FAILED`（规范是 `ERROR_INVALID_DATA`）。
  3. `lock_twice`：已锁的对象再锁返回 `ERROR_LOCK_FAILED`（规范是 `ERROR_BUSY`）。
  4. `unregister_while_locked`：锁定中注销返回 `TRUE` 并把对象销毁（规范是 `ERROR_BUSY`）。
  5. `unlock_not_locked`：返回 `FALSE` 但错误码是 `ERROR_LOCK_FAILED`（规范是 `ERROR_NOT_LOCKED`）。
  6. `multi_lock`：有一个已锁时返回 `ERROR_LOCK_FAILED`（规范是 `ERROR_BUSY`）；另两个对象仍未锁定这一步符合规范。
- `dynamic_texture` 验的是 D3D11 `USAGE_DYNAMIC` 的二维纹理，要求它被拒绝是 interop2 的明文规定。电脑上 NVIDIA 也返回 `ERROR_OPEN_FAILED`，该项 `verdict=ok`。
- 另两点实测：`wglDXSetResourceShareHandleNV` 第二次交句柄返回 `FALSE` 而 `GetLastError` 为 `ERROR_SUCCESS`（规范没有为这一项定错误码，程序只判返回值）；解锁之后要先等 D3D 设备上的工作完成（事件查询）再读回，动态缓冲的内容才可见。
- 探针按规范判。上述六项在开发板上应当全部符合规范，开发板日志以本项目的驱动为准。
- 开发板的整组通过条件：`-dxi` 的十项逐项 PASS（`dxi_tex_nthandle` 也必须是 PASS，`SKIP` 不算过）；`-dxi9` 的四项图形加 `dxi_errors` 共五项逐项 PASS，末行 `RESULT pass=5 fail=0 exit=0`。电脑上的 `RESULT pass=4 fail=1 exit=1` 只作参照，不作为开发板判据。

### glprobe -glexport

验证 OpenGL 对象的导出：`wglMesaGLInteropExportObject` 把 GL 对象交成一个 NT 句柄，并报出布局（修饰符、行距、缓冲的偏移与大小）。OpenCL 的 GL 共享走同一个入口。探针在同一进程里把句柄交给 D3D12 打开（二维纹理另交 D3D11），读回的内容与 GL 写进去的图样逐字节比对，证明句柄指向的内存与 GL 对象的内容相同。二维纹理报出的行距另由它与探针独立计算的线性行距相等来核（见子测试表下方第一条）。

```
mesa\tests\out\arm64\glprobe.exe -glexport
```

- 前提：本项目的 OpenGL 库（WGL 前端提供 `wglMesaGLInteropQueryDeviceInfo`、`wglMesaGLInteropExportObject`、`wglMesaGLInteropFlushObjects` 三个入口，经 `wglGetProcAddress` 取）与 D3D12 用户态驱动。在驱动包的 `vulkan\` 目录里运行。
- 不出画面：只建隐藏窗口，不调 `ShowWindow`、`SwapBuffers` 与 `Present`。GL 一侧只往缓冲与纹理里写数据，或经帧缓冲对象把纹理与渲染缓冲清成一种颜色（`glx_rb`、`glx_rebind_keep`），不画图元；D3D 一侧只复制与读回，不建交换链。
- 环境行 `GLX-INFO` 先于子测试打印：
  - 三个入口有一个取不到时写 `GLX-INFO entry=absent`（另写三个入口各自在不在），整组 `SKIP`，原因 `no_interop_entry`。系统 OpenGL 没有这些入口，电脑上的 NVIDIA 原生 GL 属于这种情形。
  - 三个入口都在时调 `wglMesaGLInteropQueryDeviceInfo`（结构第 4 版，`HDC` 与 `HGLRC` 取当前上下文的），写 `GLX-INFO entry=present rc=<返回码>(<名字>) version=<被调方支持的版本> vendor=0x<厂商号> device=0x<设备号> uuid=<设备 UUID 的 32 位十六进制>`。返回码不是 `SUCCESS` 时整组 `FAIL`，原因 `query_device_info`。返回码的名字取自 mesa `include/GL/mesa_glinterop.h` 的 `MESA_GLINTEROP_*`。
- D3D 一侧的环境：适配器按"缺省选适配器"一节的公共规则挑，没有候选时取序号 0；每个适配器一行 `GLX-D3D adapter[<序号>] … pick=<理由>`，用的那个标 `used=`。D3D12 设备按功能级 11_0 建，D3D11 设备按 11_1、11_0 建并取 `ID3D11Device1`，各一行 `GLX-D3D d3d12|d3d11`，失败时写出步骤与 hr。D3D12 建不成时子测试记 `SKIP`，原因 `no_d3d12`。`GLX-D3D gl_vendor=… dxgi_vendor=… vendor_match=` 一行对照 GL 与 DXGI 两侧的厂商号，只作诊断。
- 导出与同步：每个对象按 `access` 读写、级 0 导出，输入与输出结构都用第 2 版。导出前 `glFinish`；导出后照 OpenCL 一侧的做法调 `wglMesaGLInteropFlushObjects` 取 `GLsync`，在 CPU 上等它完成（`glClientWaitSync`），再交 D3D 读。每次导出一行 `GLX-EXPORT test=<子测试> target=0x<GL 目标> rc=<返回码>(<名字>) in_version= out_version= handle=<nonnull|null> internal_format= buf_offset= buf_size= size=<宽>x<高>x<深> stride= modifier=0x<16 位>`。
- D3D12 读回：`OpenSharedHandle` 按 `IUnknown` 打开句柄，交回什么对象由分配带的运行时私有数据决定（见 [Vulkan › 内存的 Win32 外部句柄 › 设计](../../../vulkan/device-memory/win32-external/design.md)"D3D12 怎样打开导出的分配"）：
  - 打开成 `ID3D12Heap`（整块内存，例如缓冲）：核 `GetDesc().SizeInBytes` 不小于要读的字节数，在偏移 0 放一个缓冲，`CopyBufferRegion` 到读回缓冲，按原始字节取出。一行 `GLX-D3D12 … opened_as=heap size= alignment= heap_type= flags=`。
  - 打开成 `ID3D12Resource`（专用于二维纹理的分配，含二维数组）：资源的级数必须为 1、`DepthOrArraySize` 必须等于子测试的层数，否则一行 `shape_mismatch` 判失败。按 `GetCopyableFootprints` 逐层取子资源（单级时子资源号就是层号），用 `CopyTextureRegion` 复制出来，再按导出报的行距逐行排回，第 L 层排到 L × 层距起。一行 `opened_as=resource dimension= width= height= depth= mips= …` 与一行 `footprint row_pitch= rows= row_bytes= subresources= total=`。任一层的行数与纹理高度不同或一行的字节数大于报出的行距时判失败。
  - 都排成"报出的行距 × 行数"、层与层相隔一个层距的线性字节，比对按报出的行距与层距取像素。层距（三维纹理是片距）由探针独立算，见子测试表下方第一条。两种读法能核的内容不同：
    - 打开成 `ID3D12Resource` 时，D3D 按分配上的资源描述读出内容，逐行排回与比对用的是同一个报出的行距与同一个层距。读回相符只证明内容相同，不证明报出的行距与真实布局相符；这一情形下行距由报出的 `stride` 与独立计算的线性行距相等来核，层距没有被核到。
    - 打开成 `ID3D12Heap` 时，读回的是原始字节。缓冲没有行距；纹理的分配被打开成堆时，比对按报出的行距与独立计算的片距从原始字节取像素，读回相符同时核了行距与片距。
  - 各种对象打开成什么，按上面那份设计文档的"导出"与"D3D12 怎样打开导出的分配"两节：PanVK 对专用于图像的导出先判"导出成资源"（二维、单平面、单采样、非稀疏、格式在族表里有带类型的 DXGI 格式、修饰符在可共享布局表内；判定入口不看层数），其余只写堆；运行时私有数据的资源块对二维纹理写内部标志 0（打开成资源），对其余写 0x2（打开成堆）。zink 导出的图像都是线性布局、专用分配，因此：

    | 子测试 | 对象 | 打开成 | 读法与能核的内容 |
    |---|---|---|---|
    | `glx_buf` | 缓冲 | 堆 | 原始字节 |
    | `glx_tex2d`、`glx_tex_npot`、`glx_rebind_keep`、`glx_twice` | 二维纹理 | 资源 | 子资源 0；行距靠与独立计算值相等来核 |
    | `glx_rb` | 渲染缓冲（zink 建成二维图像） | 资源 | 同上 |
    | `glx_array` | 二维数组（4 层） | 资源，`DepthOrArraySize` 4 | 逐层取子资源 0～3；行距同上，层距没有被核到 |
    | `glx_3d` | 三维纹理 | 堆（三维图像只写堆） | 原始字节，按行距与片距取像素，两者都被核到 |
    | `glx_formats` | 各格式的二维纹理 | 格式在族表里时为资源，否则为堆 | 随打开结果；只比首行 |

    探针不按表预设读法，而是按 `IUnknown` 打开后分两路，`opened_as=` 一行写出实际结果；与表不同时对照驱动日志里 PanVK 写的"export written as a heap only"原因行。
- 子测试：

| 子测试 | 对象与图样 | 判据 |
|---|---|---|
| `glx_buf` | 16384 字节的 GL 缓冲（`GL_ARRAY_BUFFER`），字节 i = `(i*7+3) & 0xff` | 导出返回 `SUCCESS`、句柄非空、`buf_offset` 0、`buf_size` 16384；D3D12 读回 16384 字节逐字节相同。`GLX-READ` 行打印前 8 字节、末字节与字节和，期望 `03 0a 11 18 1f 26 2d 34`、`fc`、2088960 |
| `glx_tex2d` | 64×64 `GL_RGBA8` 单级纹理（`GL_TEXTURE_MAX_LEVEL` 0、`NEAREST`），`glTexSubImage2D` 写像素 (x,y) = (x×4, y×4, 0x80, 0xff) | 导出返回 `SUCCESS`、句柄非空、`modifier` 为 `DRM_FORMAT_MOD_LINEAR`（0）、`stride` 256；D3D12 读回按报出的行距逐像素相同。同一句柄再按 D3D11 `OpenSharedResource1` 打开：描述 64×64、`DXGI_FORMAT_R8G8B8A8_UNORM`（28）、`MipLevels` 1、`ArraySize` 1；复制到 `STAGING` 纹理读回逐像素相同 |
| `glx_tex_npot` | 60×40 与 33×7 两个 `GL_RGBA8` 单级纹理，图样同 `glx_tex2d` | 依次导出：`modifier` 0，`stride` 依次为 256、192；读回逐像素相同。每个尺寸打印 (0,0) 与右下角两个像素 |
| `glx_rb` | 128×32 `GL_RGBA8` 渲染缓冲，挂在帧缓冲对象上清成 (0.25, 0.5, 0.75, 1.0) | 导出 `GL_RENDERBUFFER`：`stride` 512；读回每像素 `40 80 bf ff`，每通道允许差 1（0.5 × 255 = 127.5，换算成 8 位整数可取 127 或 128） |
| `glx_rebind_keep` | 64×64 `GL_RGBA8` 纹理挂在帧缓冲对象上清成红 | 导出后读回全红 `ff 00 00 ff`（导出时 zink 换成可导出的后备对象，内容要被复制过去；不符时原因 `content_not_copied`）。帧缓冲对象保持绑定、句柄不关，GL 再清成蓝，同步后用同一句柄读回全蓝 `00 00 ff ff`（导出之后 GL 的渲染要落在导出的内存上；不符时原因 `write_after_export_lost`） |
| `glx_twice` | 64×64 `GL_RGBA8` 纹理，图样同 `glx_tex2d`，导出两次 | 两次都成功、句柄都非空且不同（`GLX-TWICE … distinct=1`，相同时原因 `same_handle`）；第一个句柄与第二个句柄各读一次；关掉第一个之后用第二个再读一次；三次读回都逐像素相同 |
| `glx_array` | 4 层 64×64 `GL_RGBA8` 二维数组（单级），层 L 每像素 (L×0x40, 0x10, 0x20, 0xff) | 导出 `GL_TEXTURE_2D_ARRAY`：`stride` 256；读回 65536 字节，层 L 从 L × 16384 起逐像素相同。打印每层首像素：偏移 0、16384、32768、49152 依次为 `00 10 20 ff`、`40 10 20 ff`、`80 10 20 ff`、`c0 10 20 ff` |
| `glx_3d` | 16×16×8 `GL_RGBA8` 三维纹理（单级），片 z 每像素 (z×0x20, 0x30, 0x40, 0xff) | 导出 `GL_TEXTURE_3D`：`stride` 64；读回 8192 字节，片 z 从 z × 1024 起逐像素相同。打印片 0、1、7 的首像素：偏移 0、1024、7168 依次为 `00 30 40 ff`、`20 30 40 ff`、`e0 30 40 ff` |
| `glx_formats` | 格式组（见下文）：每个格式一个 16×16 单级纹理 | 每个格式一行 `GLX-FMT`。导出成功的核 `modifier` 0、`stride` 等于独立计算的线性行距，读回首行逐字节等于上传的字节。只在导出成功而布局或内容不符、或成功后读不出时记失败；导出失败记 `rejected`，GL 无法创建这种纹理记 `not_created`，两者都不算失败 |
| `glx_reject` | 4 采样的 64×64 `GL_RGBA8` `GL_TEXTURE_2D_MULTISAMPLE`；16×16 `GL_DEPTH_COMPONENT24` 纹理 | 多重采样纹理导出必须失败（`GLX-REJECT … object=multisample_4x … result=rejected`；成功时原因 `multisample_exported`），进程不崩溃。深度纹理只打印返回码；成功时打印行距，并读回首行打印前 8 个原始字节（深度的存储位宽由驱动选，没有可比的期望字节），读不出时记失败 |

- 期望行距按 PanVK 的线性布局算：行距 = 宽 × 每像素字节向上取整到 64 的倍数；片距 = 行距 × 高向上取整到 64 的倍数；单级时二维数组的层距 = 片距 × 深（为 1）向上取整到 64 的倍数，等于片距；三维纹理第 z 片从 z × 片距起（mesa `src/panfrost/lib/pan_mod.c` 的 `pan_mod_linear_init_slice_layout`）。行对齐取格式要求与 64 的较大者，非压缩、非 YUV 的格式在 v7 起的要求是 64（`src/panfrost/lib/pan_layout.h` 的 `pan_linear_or_tiled_row_align_req`）。探针独立算一份，不取驱动报的值作期望。各子测试的期望值：64×64 行距 256、60×40 行距 256、33×7 行距 192、128×32 行距 512、4 层 64×64 层距 16384（共 65536 字节）、16×16×8 片距 1024（共 8192 字节）。
- `glx_tex2d` 打印 5 个抽样像素（`GLX-READ … side=d3d12 pixel(x,y) offset= = …`）：(0,0) 偏移 0 为 `00 00 80 ff`，(63,0) 偏移 252 为 `fc 00 80 ff`，(0,63) 偏移 16128 为 `00 fc 80 ff`，(63,63) 偏移 16380 为 `fc fc 80 ff`，(17,42) 偏移 10820 为 `44 a8 80 ff`。
- D3D11 打不开二维纹理（`GLX-D3D11 … step=OpenSharedResource1 hr=…`，原因 `d3d11_open`）说明导出的分配没有有效的表面描述：导出的图像没有走专用分配，或分配没有写资源字段。
- 格式组取 OpenCL 运行时规范 `cl_khr_gl_sharing` 的"OpenGL Internal Formats and Corresponding OpenCL Internal Formats"表里全部带位宽的颜色格式，共 37 种 [参考: ext-src/opencl-docs/api/opencl_runtime_layer.asciidoc:3556-3614]：
  - `GL_RGBA8`、`GL_SRGB8_ALPHA8`；
  - `GL_RGBA8I`、`GL_RGBA16I`、`GL_RGBA32I`、`GL_RGBA8UI`、`GL_RGBA16UI`、`GL_RGBA32UI`；
  - `GL_RGBA8_SNORM`、`GL_RGBA16`、`GL_RGBA16_SNORM`、`GL_RGBA16F`、`GL_RGBA32F`；
  - `GL_R8`、`GL_R8_SNORM`、`GL_R16`、`GL_R16_SNORM`、`GL_R16F`、`GL_R32F`、`GL_R8I`、`GL_R16I`、`GL_R32I`、`GL_R8UI`、`GL_R16UI`、`GL_R32UI`；
  - `GL_RG8`、`GL_RG8_SNORM`、`GL_RG16`、`GL_RG16_SNORM`、`GL_RG16F`、`GL_RG32F`、`GL_RG8I`、`GL_RG16I`、`GL_RG32I`、`GL_RG8UI`、`GL_RG16UI`、`GL_RG32UI`。
  - 表里另有两行按"非带位宽格式 + 像素类型"写（`GL_RGBA` 与 `GL_BGRA` 配 `GL_UNSIGNED_INT_8_8_8_8_REV`），它们不是内部格式名：`GL_RGBA` 一行在 GL 里落到 `GL_RGBA8`，已在组内；`GL_BGRA` 不是核心配置的内部格式。表末的四种深度格式属于 `cl_khr_gl_depth_images`，不在本组；深度一项由 `glx_reject` 的 `GL_DEPTH_COMPONENT24` 打印读数。
  - 上传：每个格式按与它对应的像素格式与类型上传（例如 `GL_RGBA16F` 用 `GL_RGBA` 与 `GL_HALF_FLOAT`，整数格式用 `GL_*_INTEGER`），字节 i = 0x10 + (i×7+3) mod 0x30，都落在 0x10～0x3f。这样有符号整数与 SNORM 都是正数（SNORM 会把 -128 换成 -127），半精度与单精度都是规格化数（没有非规格化数、无穷与 NaN），每种类型都按字节原样存进纹理，读回的首行（16 × 每像素字节）逐字节比对。
  - 每个格式一行 `GLX-FMT <内部格式名> rc=<返回码>(<名字>) bpp=<每像素字节> stride=<报出的行距> want_stride=<独立算出的行距> result=<exported|rejected|not_created|失败原因>`，最后一行 `GLX-FMT-SUMMARY formats=37 exported= rejected= not_created= failed=`。本组的 `GLX-EXPORT`、`GLX-D3D12` 等诊断行以内部格式名作 `test=`。
  - 开发板上记为 `rejected` 的格式（PanVK 没有线性能力一类，zink 写 `no_linear_backing` 原因行）按开发板输出补进本节，作为导出不支持的格式表。
- 每个子测试结束时关闭导出得到的句柄（`CloseHandle`），删除 GL 对象（纹理、渲染缓冲与帧缓冲对象），失败路径同样关闭与删除。
- 失败时打印第一个不符处：缓冲写 `GLX-MISMATCH test= offset= want= got=`；`glx_tex2d` 写 `GLX-MISMATCH test= side=<d3d12|d3d11> pixel=(x,y) offset= want=<四个字节> got=<四个字节>`；其余纹理写 `GLX-MISMATCH test= side=d3d12 layer= pixel=(x,y) offset= want= got= tol=`；格式组写 `GLX-MISMATCH test=glx_formats format= row=0 offset= want= got=`；布局不符写 `GLX-CHECK` 一行（读到的值与期望）。
- 失败原因：`no_context`、`query_device_info`、`missing_entry_point`、`gl_setup`、`export_rc`、`null_handle`、`buffer_range`、`layout`、`flush_sync`、`d3d12_read`、`d3d12_mismatch`、`no_d3d11_device`、`d3d11_open`、`d3d11_desc`、`d3d11_staging`、`d3d11_map`、`d3d11_mismatch`、`out_of_memory`、`content_not_copied`、`write_after_export_lost`、`same_handle`、`format_mismatch`（格式组里有格式失败，逐格式的原因见 `GLX-FMT` 行）、`multisample_exported`。
- 崩溃时 `CRASH` 段的 `step` 写到导出、同步、D3D12 打开、放置缓冲、复制与 D3D11 打开这一级。
- 电脑参照（NVIDIA GeForce RTX 4070 SUPER，系统 OpenGL `4.6.0 NVIDIA 610.88`）：没有这三个入口，整组跳过：

  ```
  GLX-INFO entry=absent query=absent export=absent flush=absent
  TEST glx_buf SKIP reason=no_interop_entry
  TEST glx_tex2d SKIP reason=no_interop_entry
  TEST glx_tex_npot SKIP reason=no_interop_entry
  TEST glx_rb SKIP reason=no_interop_entry
  TEST glx_rebind_keep SKIP reason=no_interop_entry
  TEST glx_twice SKIP reason=no_interop_entry
  TEST glx_array SKIP reason=no_interop_entry
  TEST glx_3d SKIP reason=no_interop_entry
  TEST glx_formats SKIP reason=no_interop_entry
  TEST glx_reject SKIP reason=no_interop_entry
  RESULT pass=0 fail=0 exit=0
  ```

- 开发板的整组通过条件：`GLX-INFO` 的 `rc` 为 `0(SUCCESS)`；十项逐项 `PASS`（`SKIP` 不算过），末行 `RESULT pass=10 fail=0 exit=0`。`glx_reject` 的多重采样一行另在驱动日志里对照 zink 的拒绝行（原因名 `multisample`）。

### 不出画面的程序

- `wgltri` 建窗口但从不显示，蓝底红三角只画在隐藏窗口里（`wgltri.c` 的窗口创建）。电脑上逐帧抓屏核对：运行全程没有可见窗口，屏幕没有变化。
- `glprobe` 只建隐藏窗口，不调 `ShowWindow`、不调 `SwapBuffers`。`-caps` 只读 GL 的版本串、扩展串与常量；`-tess`、`-fp64` 与 `-gl4` 只画进 64×64 的帧缓冲对象再读回；`-dxi` 只画进帧缓冲对象与离屏纹理，交换链只建不 `Present`；`-dxi9` 只画进离屏渲染目标，D3D9Ex 设备用自己的隐藏窗口、从不交帧；`-glexport` 不画图元，只往 GL 缓冲与纹理里写数据、经帧缓冲对象清除纹理与渲染缓冲，D3D 一侧只复制与读回；屏上没有画面。详见本文"glprobe"一节。
- `vkgfx`、`vkcompute`、`vkmini`、`vkinterop`、`vkperf`、`fmtprobe` 不建窗口。
- `opmprobe` 不建窗口，也不调任何画面的 API，输出只进控制台，见本文"opmprobe"一节。
- `capprobe` 不建窗口，也不调任何绘制 API：它只截屏并按颜色判读，输出进控制台；`-dump` 只把一帧写成 PNG 文件。见本文"capprobe"一节。
- `d3d9probe` 缺省模式、`-9on12`、`-warp`、`-share`、`-removed` 与 `-wpftier` 没有任何可见画面；`-clear`、`-tri`、`-ff`、`-ff2`、`-states`、`-tex`、`-const`、`-query` 与 `-fs` 是它的可见模式，画面见"可见模式的画面"一节。
- `d3d11probe` 只有 `-window`、`-dcomp`、`-dflip`、`-hwfq`、`-vrr`、`-pdur`、`-mpo`、`-mpoyuv`、`-dswap`、`-hdr10`、`-oneframe`、`-longwin`、`-fsfront`、`-wsicaps` 与 `-stereo -fullscreen` 建窗口；不带 `-fullscreen` 的 `-stereo` 只查询、不建窗口。`-presentcaps` 的合成交换链不绑定窗口，`-d2dtext` 画到离屏位图。
- WebGL 页面 `points-test.html`、`tf-test.html` 的画布是 64×64，放大显示成 256×256；从本地路径打开（开发板上是 `file:///C:/rock5t/tmp/webgl/<页面>`），脚本同步运行完成全部判据，浏览器只合成一次，之后静止。`tf-test.html` 判 `tf_readback`（变换反馈的交错写与 `getBufferSubData` 读回，6 个顶点 ×（位置、颜色）相符、其后两个顶点槽仍是哨兵）、`tf_separate`（`SEPARATE_ATTRIBS` 写进两个缓冲、分别读回相符）、`tf_draw_now`（同一帧里把刚写的缓冲当顶点数据画出来，`readPixels` 查画布下半幅）、`tf_pingpong`（3 帧 × 4 步，每步读上一步的缓冲并画出）四项，全部通过时标题为 `TF PASS 4/4`。`points-test.html` 判 `point_size`：顶点着色器写 `gl_PointSize = 16` 的点读回红色像素 225～289 个（点大小没生效时约 1 个、点没画出时为 0 个），通过时标题为 `POINTS PASS`。两页的 `gl.getError()` 非零都记 FAIL。

## 缺省选适配器

`d3d11probe`、`fl11probe`、`fmtprobe`、`opmprobe` 与 `vkinterop` 缺省选适配器的规则是同一套，写在 `mesa/tests/common/adapterpick.h`。该头文件是纯函数：只吃适配器说明、厂商号、LUID、适配器类型位与类型查询的结果，不调任何系统接口。电脑单测在同目录的 `adapterpick_test.c`，由 `build-tests.ps1` 的 x64 档编完即运行，失败即构建失败。

规则按以下顺序执行：

1. 查适配器类型（`D3DKMT_ADAPTERTYPE`，`KMTQAITYPE_ADAPTERTYPE`）。`IndirectDisplayDevice` 为 1 的适配器（间接显示设备，即虚拟显示器那个）排除；`RenderSupported` 为 0 的适配器也排除。
2. 剩余的适配器里，挑说明含 `RK3588`（不区分大小写）且 `VendorId` 为 `0x50434b52` 的。
3. 符合第 2 步的多个时，取序号最小的一个，其余作为候选列出。

适配器类型查询失败时不排除该适配器，只打一行原因，随后仍按第 2、3 步挑选。

第 1 步的必要性：开发板上有两个适配器在 DXGI 里的说明、厂商号与设备号完全相同——GPU 内核驱动的一个（LUID `0x00000000:0x009a8a9d`）与间接显示驱动（虚拟显示器）的一个（LUID `0x00000000:0x00018537`）。只按说明挑选会选中虚拟显示器那个。

每个探针在适配器列表之后打印下列行（缩进四格）：

```
    SELECT adapter[0]: "RK3588 Mali-G610 GPU (WDDM render-only)" luid=0x00000000:0x009a8a9d type=0x0003 reason=render supported and RK3588
    EXCLUDE adapter[1]: "RK3588 Mali-G610 GPU (WDDM render-only)" luid=0x00000000:0x00018537 type=0x0042 reason=indirect display device
    EXCLUDE adapter[2]: "Microsoft Basic Render Driver" luid=0x00000000:0x0000ef4b type=0x0005 reason=not RK3588
```

- `SELECT` 行：选中的序号、说明、LUID、适配器类型位与原因。
- `EXCLUDE` 行：被排除的适配器与原因。原因取值有 `indirect display device`、`render not supported`、`not RK3588` 与 `vendor is not 0x50434b52`。
- `NOTE` 行：其余候选，以及类型查询失败的那一行（`adapter type query failed 0x…`）。
- 同一理由只写一次，后续只写计数（`reason=same as adapter[1] (2)`），并写明与哪个适配器同理由。

给了 `-luid` 时不走上述规则：选中的 LUID 就是点名的那个，显示器按同一比较判。给了 `-warp` 时照旧选 Microsoft Basic Render Driver。

本机没有可选的适配器时，各探针原有的退路不变：`d3d11probe -presentcaps` 与 `-d3d111` 退到第 0 个适配器并打 `NOTE`；`vkinterop` 退到第一个支持渲染、不是间接显示设备的非软件适配器并打 `NOTE: no RK3588 render adapter; using the first hardware adapter[n]`；`fl11probe` 与 `fmtprobe` 报 `no adapter selected` 并退出 2；`opmprobe` 把全部显示器视为别人的，判 `SKIP`。

`opmprobe` 把显示器对应到适配器：显示器的 GDI 设备名（`\\.\DISPLAYn`）经 `D3DKMTOpenAdapterFromGdiDisplayName` 得到所属适配器的 LUID。判"显示器属于本驱动"只比 LUID：这个 LUID 等于选中的 LUID 为 `ours=1`，不同为 `ours=0`。选中的 LUID 只有一处来源：缺省路径取上面选中的那个适配器的 LUID，给了 `-luid <hi>:<lo>` 时是点名的那个（点名时不计排除规则）。两种路径的差别只在选中的 LUID 从哪来，比较与理由都相同。每个显示器在 `OPM mon=` 行写出判据：

```
OPM mon=1 dev=\\.\DISPLAY14 adapter="RK3588 Mali-G610 GPU (WDDM render-only)" luid=0x00000000:0x009a8a9d ours=1 reason=luid 0x00000000:0x009a8a9d is the selected adapter vos=opm get=0x80070032 (unknown) outputs=0
```

- LUID 相同时 `reason=luid <显示器所属适配器的 LUID> is the selected adapter`。
- LUID 不同时写出两个 LUID：`reason=luid <显示器所属适配器的 LUID> is not the selected adapter <选中的 LUID>`。
- 显示器所属适配器的 LUID 查询失败时打状态码，并退回按说明含 `RK3588` 判定：`reason=monitor adapter luid query failed 0x…, name rule: RK3588 in adapter name`，说明不含 `RK3588` 时为 `…, name rule: no RK3588 in adapter name`。
- 显示器 LUID 已查到、未给 `-luid`、且没有选中的适配器时（本机适配器全部被排除，或 DXGI 工厂建不成）每个显示器判 `ours=0`、`reason=no adapter selected, so no monitor is ours`，探针判 `SKIP`。

## 接口与开关

| 名称 | 类别 | 取值与缺省值 | 生效时机 | 说明 |
|---|---|---|---|---|
| `ERR` / `ENV` / `SKIP <源>` | 日志行 | `case= obj= field= want= got=`（必填键值） | 每次失败、缺前提或跳过时写出 | 结构化错误、环境与跳过行，由 `Kind = 'errors'` 与 `probe-result` 解析 |
| `STAT <源>` | 日志行 | `<k>=<v> …` | 每次记录读数时写出 | 只记录统计与无出处基线读数，不作失败门槛 |
| `ERRSUM <源>` | 日志行 | `err=<n> env=<n> skip=<n> repeats=<n>` | 末行 `RESULT` 之前写出 | 汇总去重后的错误、环境、跳过与重复计数 |
| `DUMP <源> … begin` / `end` | 日志行 | 每段不超过 200 行 | 失败转储时写出 | 定位状态转储块，判据扫描错误行时自动跳过块内内容 |
| `RESULT` | 日志行 | `pass=<p> fail=<f> skip=<s> exit=<十进制>` | 程序退出前末行写出 | 统一计数末行；环境不可用时 `skip≥1` 并配 `ENV` 行 |
| `{obj=… field=… want=… got=…}` | 日志行 | 驱动 `E`/`W` 级行句末尾部，可选 `st=`、`ctx=` | 驱动报错或拒绝时写出 | 内核与用户态驱动日志保留原行首、句末加结构化尾部 |

### 错误行契约

探针、板上脚本与电脑侧程序在出错、缺前提或跳过时，按统一格式输出英文一行，键值以空格分隔；判据运行器的 `Kind = 'errors'` 与 `Kind = 'probe-result'` 直接解析这些行（判定规则见[即插即用判据的写法](../criteria.md)）：

```
ERR    <源> case=<用例> obj=<对象> field=<字段> want=<期望> got=<实际> [rc=<码>] [basis=<门槛出处>] [ctx="k=v,k=v"] [dump=<文件>]
ENV    <源> case=<用例> obj=<对象> field=<前提> want=<要求> got=<读数> [ctx=…]
SKIP   <源> case=<用例> obj=<对象> field=<能力> want=<要求> got=<读数> [ctx=…]
STAT   <源> <k>=<v> …
ERRSUM <源> err=<n> env=<n> skip=<n> repeats=<n>
DUMP   <源> case=<用例> begin
…（定位所需的状态，每段不超过 200 行）
DUMP   <源> end lines=<n>
RESULT pass=<p> fail=<f> skip=<s> exit=<十进制>
```

- `<源>` 写程序名（如 `d3d12probe`、`vdecprobe`、`hrx-check`、`gpudiag`、`castsim`、`capture-check`、`wasrec`）。
- 语义：`ERR` 表示被测项不通过（判 `FAIL`）；`ENV` 表示被测设备不在或运行前提不满足（判 `INVALID`）；`SKIP` 表示设备在但不支持该能力（已有的 `TEST <名> SKIP reason=…` 同样保留）；`STAT` 只记录读数。
- 值的写法：不含空格、双引号或 `=` 时直接写；含空格、双引号或 `=` 时加双引号，内部双引号写 `\"`（Windows 路径中的反斜杠原样保留）。不适用写 `-`，没找到写 `absent`。`basis=` 写门槛出处（规范条款、驱动常量名或实测基线）；没有出处的数值不当门槛，只进 `STAT`。
- `rc=` 的写法：HRESULT 与 NTSTATUS 写 `0x%08X(名字)`；VkResult 写 `VK_ERROR_DEVICE_LOST(-4)`；Win32 错误写 `win32:<n>`。
- 位置与去重：`ERR` 写在该项 `TEST … FAIL` 行之前，`TEST` 行带 `err=<本项 ERR 行数>` 与适配器号；同一 `(case, obj, field)` 只写第一次，之后只计数，`RESULT` 之前写 `ERRSUM`。
- 退出码与崩溃：环境不可用（如 `exit=2`）末行 `skip≥1` 并写 `ENV` 行；崩溃由异常过滤写十进制异常码与 `ERR … obj=process field=exception`。
- PowerShell 板上脚本与诊断脚本共用 `tools/lib/probe-err.ps1` 的 `Write-ProbeError`（配套 `New-ProbeErrorState`、`Format-ProbeErrorLine`、`Write-ProbeErrorSummary`）。

驱动日志（内核日志与用户态驱动日志）保留原有行首，在句末追加同一键值结构化尾部（`W` 级拒绝行同样加尾部；`D <模块>.dump` 只在该模块调试转储开关打开时写出）：

```
[秒.微秒] E <模块>: <英文一句> {obj=<对象> field=<字段> want=<期望> got=<实际> [st=0x<NTSTATUS>] [ctx="k=v,…"]}
[秒.微秒] D <模块>.dump <段名>: <十六进制>
```

### vkgfx --loop：持续提交负载

用途：回答“一段取样窗口里，这个进程到底在不在往 GPU 提交”。`vkgfx --loop <秒>` 不跑上面各项，只录一次测试 2 的命令缓冲，之后反复提交同一个命令缓冲并等 fence，直到时间用完；不读回、不逐像素核对，`RESULT` 的 `pass` 与 `fail` 都是 0。

```
mesa\tests\out\arm64\vkgfx.exe -s 2048 -t 20000 -q --loop 60 --loop-every 25     # 开发板
mesa\tests\out\x64\vkgfx.exe -d <设备序号> -s 256 --loop 2 --loop-every 50       # 电脑上自测
```

做法：核对是 CPU 上的活（`verify_image` 逐像素比 2048×2048），一次 `submit+wait` 14～18 ms、随后的核对几秒不做一次提交；取样窗口落在核对里时 GPU 一行活都不做，而“进程在、作业在跑”仍然成立。这一模式只提交，进度行带自己的累计提交数：

```
LOOP start seconds=60 every=25 s=2048 timeout_ms=20000
LOOP submits=25 elapsed_ms=372 per_s=67.20 last_ms=15.020
...
LOOP done submits=3900 elapsed_ms=60012 per_s=64.99 last_ms=14.880
```

- `submits` 是这次运行累计提交次数，单调增；`per_s` 是平均每秒提交数，`last_ms` 是最近一次 `submit+wait` 的耗时。每次提交的步骤时间行不打（几千行会淹没进度行）。
- 判据的用法：取样前后各读一次最后一行 `LOOP` 的 `submits`。涨了，说明窗口里一直在提交，这次读数才说明硬件计数器；不涨，说明提交被挡住（例如采样 Escape 持有 `Dev->ReqLock`、`CtlLock` 的时长盖住了整个窗口），那是负载被挡住，不是计数器坏了。用法见 [Mali 硬件性能计数器的测试](../../../kmd/diagnostics/hw-counters/testing.md)第 5～6 步。
- `--loop-every <n>` 是进度间隔（1～12000 次，缺省 10）；`-s` 只决定每次提交画多大，板上用 2048 让一次提交占满十几毫秒。
- 只跑这一项，所以与另加测试项的 `--pf`、`--texoff-mirror`、`--na` 同给按用法错误处理（退出码 64）；不给 `--loop` 时其它各项与输出一字不变。

## d3d11probe

`d3d11probe` 是 D3D11 的主探针。除下面各模式外，缺省套做设备创建、清屏读回、缓冲与绘制等基本项。

### 分步行

每一步开始时打一行 `[<毫秒> ms] <步骤名>`，这一步结束时在同一行后面接 ` ok <耗时> ms` 或失败原因。

- 这一行在步骤开始时就写出到标准输出（`d3d11probe.c` 的 `step_begin` 里的 `fflush`），输出重定向到文件时别的进程当即能读到。版本行为 `d3d11probe 1.51` 的版本起这样做。版本行不一定是输出的第一行：看门狗被自动抬高的模式（例如 `-dflip`）在它之前先打一行 `NOTE: -t ... too tight ...`。
- 用途：脚本等某一步的行出现，再在这一步的画面期间做事。`tools\board\capture-check.ps1` 的 `dflip` 场景等 `dflip: seg1 app window only`，`fsfront` 场景（`-fsfront -hold 12`）等 `fsfront: hold in fullscreen`，等到后才启动截屏。
- 更早的版本不主动写出：重定向到文件时 C 运行库按 4096 字节整块缓冲，全部输出不足一块的模式（`-dflip` 约 2.5 KB）要到进程退出才落盘，等这一行的脚本在程序退出之后才等到。电脑实测：这样的程序运行的 6.9 秒里输出文件长度一直是 0；写出之后，`dflip: seg1 app window only` 在启动后 0.86 秒可读。
- 步骤之内的其它行（读数、计数）仍在缓冲里，随后面的分步行或进程退出一起写出；脚本只按分步行判断进度。

### 崩溃转储

`d3d11probe` 捕获未处理异常时保留原有 `CRASH` 与 `RESULT ... exit=crash` 行，并在两行之间打印异常地址、模块名、模块内偏移和转储结果。目录不存在时程序逐级创建。文件名中的数字是十进制进程号（`d3d11probe.c` 的 `crash_filter`、`write_crash_dump`）。

```
CRASH: exception 0xc0000005 during step 'd3d111 (D3D11.1 interfaces)'
CRASH: address 0x71231234 location rk3588gpu_umd_x86.dll+0x1234
CRASH: dump written to C:\rock5t\tmp\dumps\d3d11probe-4440.dmp
RESULT pass=? fail=? exit=crash fl=? adapter="RK3588 Mali-G610 GPU (WDDM render-only)"
```

转储固定放在 `C:\rock5t\tmp\dumps\`，文件名为 `d3d11probe-<pid>.dmp`。`MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory` 保留线程栈与间接引用的内存，不写全进程内存 [SDK: minidumpapiset.h:1365-1395、:1472-1482]。

`-selftest-crash` 在 GPU 初始化前故意写空指针。它只验证崩溃取证，不进入缺省测试套，也不创建窗口。`-warp` 可与它同用，但不参与这次自测。

```
mesa\tests\out\x64\d3d11probe.exe -warp -selftest-crash
mesa\tests\out\x86\d3d11probe.exe -warp -selftest-crash
```

在电脑上按下列步骤用符号看栈：

1. 取回 `.dmp`，准备同一次构建的 DLL、PDB 与对应架构的 `d3d11probe.pdb`。D3D 用户态驱动的 PDB 通常在其 Mesa 构建目录的 `src\gallium\targets\d3d10umd\libgallium_d3d10.pdb`。不要用另一次构建的 PDB。

2. 把以下内容写入 `d3d11probe-dump.commands`。替换尖括号中的路径与模块名。`.exepath` 指向本地匹配映像，避免调试器只找开发板上的原路径。

   ```
   .exepath <用户态驱动 DLL 目录>;<探针 exe 目录>
   .sympath <用户态驱动 PDB 目录>;<探针 PDB 目录>
   .reload /f <崩溃输出中的模块文件名>
   .reload /f d3d11probe.exe
   .ecxr
   kv
   ln @$ip
   lm m <模块名，不带 .dll>
   q
   ```

3. 建立只含一行 `q` 的 `q.txt`，再读回核对两个文件：

   ```
   Get-Content -LiteralPath .\d3d11probe-dump.commands, .\q.txt
   ```

4. 在 Git Bash 中用 `kd -cf` 执行命令文件。`timeout` 限制运行时间，标准输入来自 `q.txt`，防止命令失败后停在交互模式。替换三个路径：

   ```
   timeout 60s "/c/Program Files (x86)/Windows Kits/10/Debuggers/x64/kd.exe" -z '<转储路径>' -cf '<命令文件路径>' < '<q.txt 的 Git Bash 路径>'
   ```

结果：`kv` 给出异常线程的调用栈，`ln @$ip` 给出异常指令前后的符号。模块显示 `private pdb symbols` 才说明 PDB 已匹配；否则先核对 DLL 与 PDB 是否同一次构建，再核对 `.exepath` 与 `.sympath`。

### -agedevict

用途：让同一个子进程既导入共享分配，又在本地段组中保持较高用量，供[设备显存管理的开发板判据](../../../umd-common/kmod-win/device-memory/testing.md#老化逐出的核对)核对按压力缩短宽限期后的老化逐出。全部离屏，不建窗口。

```
d3d11probe-arm64.exe -agedevict                         # 板上，自动选 RK3588
mesa\tests\out\x64\d3d11probe.exe -warp -agedevict -agedmib 256  # 电脑，只填 256 MiB
```

父进程在选中适配器上建 1536×1536 `B8G8R8A8_UNORM` 共享纹理 X（9437184 字节），用 `UpdateSubresource` 写四象限图样，等 GPU 完成后把可继承 NT 句柄交给子进程。X 带 `SHARED | SHARED_NTHANDLE`、`RENDER_TARGET | SHADER_RESOURCE`，不带 `SHARED_DISPLAYABLE`。子进程设备 A 打开并引用 X；填充另建同一适配器上的设备，每台至多 2 GiB，避开单个逻辑设备 4 GiB 的地址窗。预算按进程统计，因此填充设备的用量同样影响 A。

| 选项 | 取值与缺省值 |
|---|---|
| `-agedtarget <千分比>` | 750～950，缺省 850；只随 `-agedevict` |
| `-agedmib <MiB>` | 64～8192，缺省 6144；只随 `-agedevict`，向下取整到完整 64 MiB 块 |
| `-warp`、`-luid`、`-t` | 沿用选卡与看门狗参数；其它模式及其附属选项均互斥 |

填充块为 4096×4096 `R8G8B8A8_UNORM`（64 MiB），每块清屏、提交并等 GPU 完成后用 `IDXGIAdapter3::QueryVideoMemoryInfo` 查询本进程 `LOCAL` 的 `Budget` 与 `CurrentUsage` [SDK: shared/dxgi1_4.h:1296-1309、1473-1481]。达到目标、总量上限、剩余预算不足一块或建块失败时停止填充；建块失败写出设备号、块号、尺寸、格式、HRESULT 与预算读数。普通电脑与 WARP 同样执行这些步骤。

压力低于 0.750 时 `aged_pressure` 记 `SKIP reason=pressure_not_reached`，直接再次引用。达标后按两项字节读数用 `pan_wddm_resid_grace_ms` 同式计算宽限期，设备 A 每 250 ms 清自己的 64×64 目标并 `Flush`，不引用 X；等待宽限期 + 10 s（至多 70 s），然后把 X 拷进 staging，逐像素、逐字节比对四象限。填充资源保留到再次引用结束，先释放填充设备，再释放 A。看门狗至少为每填充块 250 ms + 70 s 等待 + 30 s 启动、读回与收尾。

| 输出行 | 内容与判定 |
|---|---|
| `aged child` | 子进程 PID、LUID、目标与总量上限；子进程输出逐行加 `    child: ` 前缀转出 |
| `aged ref` | 设备 A 首次引用完成的 UTC `hh:mm:ss.fff`，与 ETW `SystemTime` 对齐 |
| `aged fill` | 填充设备数、块数、字节数、预算、用量、三位小数压力；`fill stop` 另记提前停止的原因 |
| `aged wait` | `grace_expect_ms` 与实际计划等待的 `wait_ms`；`wait done` 记录结束时用量与压力 |
| `aged reread` | UTC、`match=0/1`、首个不符像素坐标与值；一致时坐标为 `-1` |
| `TEST aged_pressure` | 达到 0.750 且完成等待为 `PASS`，达不到为 `SKIP`；不判驱动内部是否逐出 |
| `TEST aged_import` | 导入、引用、再次读回一致才 `PASS`；失败带 `step`、HRESULT、对象参数与预算读数 |
| `RESULT` | 只计上述两个 TEST，SKIP 不计；电脑小填充预期 `pass=1 fail=0 exit=0` |

探针不能看见驱动内部的逐出。开发板必须同时核对 A 的驻留汇总行与 VidMm ETW，步骤见上述开发板判据；压力用未舍入的字节值判门槛。驱动的预算采样行、`TrimResidencySet` 行与驻留汇总行写在子进程的标准错误上，随子进程输出一起转出，带 `    child: MESA: info: pan_wddm_kmod:` 前缀，从探针输出中读取，不在 `d3d10umd-<pid>.log` 里。

### -offer

用途：在开发板的 RK3588 适配器上看 DXGI 的让出与收回在只报 D3D10.1 接口的用户态驱动上怎样处理，以及内容什么时候被丢弃。系统一侧的规则见 [D3D 运行时的"驱动没提供这组 DDI 时"](../../../external/d3d-runtime/README.md#驱动没提供这组-ddi-时)。

```
mesa\tests\out\arm64\d3d11probe.exe -offer                 # 板上：自动选 RK3588 适配器
mesa\tests\out\arm64\d3d11probe.exe -offer -pressure 384   # 加 384 MiB 压力
mesa\tests\out\x64\d3d11probe.exe -warp -offer             # 电脑上的完整驱动参照
```

- `-offer` 强制功能等级 10_1：板上的用户态驱动只报 D3D10.1 接口，板上与 `-warp` 参照运行同一等级。
- `-pressure <MiB>` 只随 `-offer`，范围 0～4096，缺省 0（不制造压力）。压力 = `ceil(MiB/16)` 张 16 MiB 渲染目标，逐张 `ClearRenderTargetView`，让运行时就地提交。
- `-offer` 与 `-share`、`-hang`、`-window`、`-donotwait`、`-d2dtext`、`-appsel`、`-fl101`、`-dcomp`、`-gs`、`-so`、`-query`、`-swdll`、`-umd`、`-x3`、`-fl10` 互斥；可以配 `-warp`、`-luid`、`-t`。
- 纹理都是 2048×2048 `B8G8R8A8_UNORM`（16 MiB），图样按坐标计算，读回时重算，不依赖另一张纹理。

电脑上的参照（`-warp -offer`，省略适配器枚举）：

```
    interfaces: IDXGIDevice2 hr=0x00000000, IDXGIDevice4 hr=0x00000000
    offer2_basic     offer=0x00000000 reclaim=0x00000000 discarded=FALSE result=n/a           readback=match
    offer1_basic     offer=0x00000000 reclaim=0x00000000 discarded=n/a   result=ok            readback=match
    offer2_mapped    offer=0x80070057 reclaim=n/a discarded=n/a result=n/a readback=n/a
TEST offer_ran      PASS
RESULT pass=3 fail=0 exit=0 fl=10_1 adapter="Microsoft Basic Render Driver"
```

| 行 | 调用 | 看什么 |
|---|---|---|
| `interfaces:` | `QueryInterface(IDXGIDevice2 / IDXGIDevice4)` | 哪个接口拿得到；无法获得时对应行打 `E_NOINTERFACE`，不崩 |
| `offer2_basic` | `IDXGIDevice2::OfferResources` + `ReclaimResources` | `discarded`：收回报 `pDiscarded` 是不是 `TRUE`。这一路没有三态结果，`result=n/a` |
| `offer1_basic` | `IDXGIDevice4::OfferResources1(flags=0)` + `ReclaimResources1` | `result`：`ok` / `discarded` / `not_committed`，即 `DXGI_RECLAIM_RESOURCE_RESULTS` |
| `offer1_decommit` | `OfferResources1(ALLOW_DECOMMIT)` | 允许解除提交时，收回会不会报 `not_committed` |
| `offer2_mapped` | 资源还在 `Map` 中就让出 | 反例；`offer=` 是记录的 HRESULT，预期 `E_INVALIDARG` 一类，不作判据 |
| `offer2_immutable` | `D3D11_USAGE_IMMUTABLE` 资源让出 | 反例；同上 |
| `offer2_pressure` | 先让出，再建压力块，最后收回 | 只有给 `-pressure` 才运行；`blocks=已建/计划`，`discarded` 说明压力有没有真的丢掉内容 |
| `TEST offer_ran` | — | 只说探针运行完成了，不表示板上支持让出与收回 |
| `RESULT` | — | `pass=` 只数 `adapter_select` / `device_created` / `offer_ran` 三项 |

列：

- `offer` / `reclaim`：两个调用的 `HRESULT`。`reclaim=n/a` = 让出没成功，没调收回。
- `discarded`：三态——`TRUE` / `FALSE` / `n/a`（这一路没有这个出参，或调用失败）。
- `result`：`DXGI_RECLAIM_RESOURCE_RESULTS` 的三态名；`n/a` 同上。
- `readback`：`match` / `mismatch` = 与旧内容逐字节比；`rewrite-ok` / `rewrite-mismatch` = 内容已丢弃，重写图样后再读回；`readback-failed` / `skipped` = 基础设施失败。`mismatch` 只记录，不判 FAIL。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 探针运行完成（`offer_ran` 计入 pass）。观察到的 HRESULT、`pDiscarded`、`result`、读回差异都不改变退出码 |
| 1 | 探针自己的基础设施有 FAIL（适配器选择、设备创建等） |
| 2 | 没选到适配器 |
| 3 | `CreateDXGIFactory1` 失败 |
| 4 | 看门狗超时 |
| 10 | `abort()` |
| 64 | 用法错（含 `-pressure` 不带 `-offer`、`-offer` 与别的模式同用、压力越界） |

板上要得到什么：

```
d3d11probe-arm64.exe -offer
d3d11probe-arm64.exe -offer -pressure 384
d3d11probe-arm64.exe -warp -offer
```

- 三条都要运行完成、末行 `RESULT ... exit=0`，不蓝屏、不触发超时恢复。
- `interfaces:` 说明运行时给不给 `IDXGIDevice2` / `IDXGIDevice4`。
- `offer2_basic` 的 `discarded` 与 `offer1_basic` 的 `result` 说明运行时有没有把让出变成内核调用、收回时内容丢没丢。
- 与 `-warp` 的参照对照：WARP 上 `offer2_mapped` / `offer2_immutable` 是 `0x80070057`，板上可能不同，照实记。
- `-offer -pressure 384` 的 `offer2_pressure` 行记 `blocks=n/n`、`discarded=`、`readback=`；压力下若内容没丢，`discarded=FALSE` 且 `readback=match` 也是结果。

### -presentcaps

用途：回答零拷贝的两条路能不能用：一条是 Vulkan 直接导入 DXGI 自己的交换链缓冲，另一条是 Presentation API 在本项目适配器上是否可用；同时量一次 1920×1080 `CopyResource` 的耗时。前两段只记录、不判失败；第三段读回不一致才判失败（`copy_readback`）。不要窗口，会话 0 可运行。

```
mesa\tests\out\arm64\d3d11probe.exe -presentcaps          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -presentcaps            # 电脑：没有 RK3588 时退到第 0 个适配器（打 NOTE）
mesa\tests\out\x64\d3d11probe.exe -presentcaps -warp      # 电脑上的完整驱动参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t`（与 `-offer` 的口径相同）。看门狗不足 60 s 自动抬高。
- 电脑上没有名字含 RK3588 的适配器时，退到枚举出的第 0 个适配器并输出一行 `NOTE:`。显式给了 `-luid` 时不退：不匹配就打 `NOTE: -luid ... matched no adapter` 并照 `-offer` 口径退出（exit 2）。

三段输出（一行一段）：

| 行 | 调用 | 看什么 |
|---|---|---|
| `comp_swapchain` | `IDXGIFactory2::CreateSwapChainForComposition`（`B8G8R8A8_UNORM`、2 缓冲、`FLIP_SEQUENTIAL`、1920×1080） | 后是 HRESULT。板上的用户态驱动按共享资源建后备缓冲（misc `0x20002`），电脑驱动不是 |
| `buf0_shared` | 对缓冲 0 调 `IDXGIResource::GetSharedHandle` 与 `IDXGIResource1::CreateSharedHandle` | 两个调用的 HRESULT 与 `handle=null/non-null`。回答 Vulkan 能否直接导入 DXGI 自己的交换链缓冲。交换链没建成时打 `n/a` 加原因 |
| `presentation` | 从 `dcomp.dll` 用 `GetProcAddress` 取 `CreatePresentationFactory`，对本设备调它取 `IPresentationFactory` | `supported=` 与 `indep_flip=` 是 `IsPresentationSupported()` 与 `IsPresentationSupportedWithIndependentFlip()` 的值。回答 Presentation API 是否可用。DLL 装不上、导出没有、调用失败时打原因（`gle=` 或 HRESULT），不崩 |
| `qai_dflip` | 按本设备适配器的 LUID 调 `D3DKMTOpenAdapterFromLuid`，再调 `D3DKMTQueryAdapterInfo`，类型 19（`KMTQAITYPE_DIRECTFLIP_SUPPORT`） | `QueryAdapterInfo(...)=` 后是 NTSTATUS，`Supported=` 是系统报的直接翻转支持。打开适配器失败时打 `D3DKMTOpenAdapterFromLuid=<码> Supported=n/a`。只记录 [SDK: shared/d3dkmthk.h:2037-2040、:2376] |
| `qai_iflip` | 同上，类型 28（`KMTQAITYPE_INDEPENDENTFLIP_SUPPORT`） | `Supported=` 是系统报的独立翻转支持。只记录 [SDK: shared/d3dkmthk.h:2084-2087、:2391] |
| `hwcomp` | 枚举本适配器的输出（最多 8 个），对每个输出取 `IDXGIOutput6` 调 `CheckHardwareCompositionSupport` | `outputs=` 是输出个数；每个输出一段 `o<n> CheckHardwareCompositionSupport=<hr> flags=0x<值>(fullscreen= windowed= cursor_stretched=)`。只渲染的适配器没有输出，打 `outputs=0 ... n/a (adapter has no outputs)`。只记录 |
| `copy1080p` | 1920×1080 `B8G8R8A8_UNORM` 两张 `DEFAULT` 纹理之间 `CopyResource` 20 次，每次"拷贝 + 事件查询等完成"计一次耗时；之后经 `STAGING` 读回逐像素比对。计时段把定时器分辨率收到 1 ms（`timeBeginPeriod(1)`，计完还原），轮询前约 2 ms 自旋，`avg`/`max` 不被 64 Hz 系统节拍量化 | `avg=`、`max=`（毫秒）与 `readback=`（`match` / `mismatch` / `readback-failed` / `skipped`）。某次拷贝失败时单独输出一行 `iter <n> failed hr=...`（5 s 等待超时打 `failed timeout`），`n=` 少于 20 时不比对 |
| `TEST presentcaps_ran` | — | 只说第三段运行完成（两张纹理、图样、20 次拷贝都完成），与 `offer_ran` 同口径；失败时退出码 1 |
| `TEST copy_readback` | — | 读回一致才 PASS；不一致时打首个坏像素 |

电脑参照（NVIDIA RTX 4070 SUPER 与 WARP，省略适配器枚举）：

```
    comp_swapchain CreateSwapChainForComposition=0x00000000 buffers=2 size=1920x1080 flip=FLIP_SEQUENTIAL
    buf0_shared   GetSharedHandle=0x80070057 handle=null CreateSharedHandle=0x80070057 handle=null
    presentation  dcomp.dll=loaded CreatePresentationFactory=0x00000000 supported=1 indep_flip=1
    qai_dflip     QueryAdapterInfo(type 19 DIRECTFLIP_SUPPORT)=0x00000000 Supported=1
    qai_iflip     QueryAdapterInfo(type 28 INDEPENDENTFLIP_SUPPORT)=0x00000000 Supported=0
    hwcomp        outputs=0 CheckHardwareCompositionSupport=n/a (adapter has no outputs)
    copy1080p     n=20/20 avg=0.071 ms max=0.610 ms readback=match
TEST presentcaps_ran PASS
TEST copy_readback  PASS
RESULT pass=4 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

- 电脑驱动对合成交换链缓冲 0 的两个共享句柄调用都返回 `0x80070057`（`E_INVALIDARG`）：电脑驱动建后备缓冲不标共享。板上驱动标了 `0x20002`，预期不同，照实记。
- WARP 的 `indep_flip=0`、NVIDIA 的 `indep_flip=1`：独立翻页的支持随适配器不同，两条都记录。
- 两台的 `RESULT pass=4 fail=0 exit=0`。`qai_dflip`、`qai_iflip`、`hwcomp` 三行都不进判据。
- 板上预期：新显示路径上类型 19 与类型 28 都应为 1（`RkgDispCalcDirectFlipCaps` 把 `FlipIndependent` 设为 `SupportDirectFlip`，显示开且 `vop_mmu` 就绪时两项都是 1）；直接翻转段低于门槛时，系统在适配器初始化里只清掉类型 19，类型 28 仍为 1，照实记。旧显示路径上本适配器没有输出，`hwcomp` 打 `outputs=0`。

### -window 的窗口尺寸与呈现计时

用途：量传统窗口程序（BitBlt 模型交换链）每帧 `Present` 在 CPU 上花多少时间，给以后"呈现不经 CPU"的改动作基线；窗口尺寸可调，可量 1920×1080 的读回耗时。`-window` 本身的三项（`window_frames`、`win_flip_seq`、`win_flip_disc`）用 `-h` 查；三项都在最后一帧之后从整屏 DC 取色，取不到或颜色不对判 FAIL。

```
mesa\tests\out\arm64\d3d11probe.exe -window 60 5                         # 板上：缺省 256x256
mesa\tests\out\arm64\d3d11probe.exe -window 60 5 -winsize 1920x1080      # 板上：1080p
mesa\tests\out\arm64\d3d11probe.exe -window 60 5 -10bit                  # 板上：10 位色深后备缓冲
mesa\tests\out\x64\d3d11probe.exe -window 30 2 -winsize 640x480 -warp    # 电脑参照
```

- `-winsize <宽>x<高>` 只随 `-window`，宽高各 16～8192，缺省 256x256。三项的窗口客户区、交换链缓冲与视口都按它算；屏上取色点仍是左上 1/4 与右下 1/4 的中心。
- `-10bit` 只随 `-window`：BitBlt 模型一项（`window_frames`）的交换链后备缓冲用 `R10G10B10A2_UNORM`，flip 两项仍用 `B8G8R8A8_UNORM`。画面、帧数、判据项与看门狗预算都不变；可与 `-winsize` 同用（`d3d11probe.c` 的 `run_window` 与参数解析）。
- `-10bit` 时 BitBlt 项屏上取点的期望值按 10 位缩 8 位的规则换算：v10 = round(v × 1023)，v8 = round(v10 × 255 ÷ 1023)。这与用户态驱动 CPU 读回的转换是同一条规则，GPU 拷贝与 CPU 读回两条路线的像素因此应逐个相同（`d3d11probe.c` 的 `win_expect8`；[blit 交换链的设计](../../../d3d-umd/present/blt-swapchain/design.md) 的"GDI 读回"一节）。容差仍 ±4。运行开头先输出一行 `10bit expect check`，逐通道核对换算函数：三角 (0,255,153)、背景 (255,0,77)；这一行不进判据。
- 窗口大于屏幕时系统缺省会把窗口压到屏幕大小。给了 `-winsize` 时程序放宽窗口的最大尺寸，客户区与交换链同尺寸。窗口左上角仍在 (64,64)，超出屏幕的部分看不见。
- 三项都在屏上取色。右下取色点落到屏幕外时取色失败，该项判 FAIL；1920×1080 的窗口在 1920×1080 的屏上两个点都在屏内。
- 给了 `-winsize` 时看门狗按面积加预算：每帧 100 ms 加 `宽×高/10000` ms（1920×1080 约 307 ms）。
- 画面、帧数少时的渐变步长与窗口的最短显示时间，见本文"可见模式的画面"一节的"d3d11probe -window"。

每项在自己的 `TEST` 行之前多一行 `present_cpu`：

```
    present_cpu   item=window_frames n=30/30 avg=0.820 ms max=3.383 ms size=640x480 client=640x480
```

| 字段 | 含义 |
|---|---|
| `item` | 哪一项：`window_frames`（BitBlt 模型）、`win_flip_seq`、`win_flip_disc` |
| `n` | 计到的 `Present` 次数 / 计划帧数。中途失败时前者较小 |
| `avg`、`max` | 本线程每次 `Present(1,0)` 调用的耗时（QPC 计时，不含帧间的 `Sleep(16)`）的均值与最大值，毫秒 |
| `size` | 请求的尺寸（`-winsize` 或缺省 256x256） |
| `client` | 窗口实际客户区。与 `size` 不同说明窗口被系统改了尺寸 |

- GDI 读回路线下，用户态驱动在 `Present` 里映射后备缓冲、重打包、调 `StretchDIBits`，都在调用线程上同步做，因此 `Present` 调用的耗时就是这一帧呈现的 CPU 代价。
- 计时只量 `Present` 调用本身。交帧给内核的路线下，GPU 上的拷贝不在这里面。
- 翻页模型两项没有读回，耗时只作对照。
- 这一行不进判据。

电脑参照（WARP，`-window 30 2 -winsize 640x480 -warp`，省略适配器枚举、逐帧行与其余步骤行）：

```
    present_cpu   item=window_frames n=30/30 avg=0.901 ms max=3.110 ms size=640x480 client=640x480
TEST window_frames  PASS
    present_cpu   item=win_flip_seq n=30/30 avg=0.185 ms max=0.555 ms size=640x480 client=640x480
TEST win_flip_seq   PASS
    present_cpu   item=win_flip_disc n=30/30 avg=0.207 ms max=0.530 ms size=640x480 client=640x480
TEST win_flip_disc  PASS
RESULT pass=7 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- 同一台电脑 `-window 10 1 -winsize 1920x1080 -warp`：屏幕是 1920×1080，`client=1920x1080`，7 项全过，`window_frames` 的 `avg=2.377 ms`。
- `-winsize 4000x2400` 时 `client=4000x2400`，三项因取色点在屏外判 FAIL。
- `-window 30 2 -winsize 1280x720 -warp` 的同一版程序也是 `RESULT pass=7 fail=0 exit=0`，`screen px tri(320,180) = 0,255,153; bg(960,540) = 255,0,76`。

电脑参照（WARP，`-warp -window 30 2 -10bit`，省略适配器枚举与逐帧行）：

```
    10bit expect check: tri -> 0,255,153 (want 0,255,153) bg -> 255,0,77 (want 255,0,77): ok
    [   90.105 ms] swapchain (R10G10B10A2, 2 buffers, DISCARD, BitBlt model) ok      0.856 ms
    present_cpu   item=window_frames n=30/30 avg=0.660 ms max=5.063 ms size=256x256 client=256x256
TEST window_frames  PASS
RESULT pass=7 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- 背景蓝通道的实测值：10 位后备缓冲的 BitBlt 项是 77，与换算后的期望值相同；同一进程的两个 flip 项（仍 8 位）与不带 `-10bit` 的运行都是 76。两条量化路线的差别正好被取点看出，都在容差 ±4 内。
- `-10bit` 不带 `-window` 时打 `ERROR: -10bit only means something with -window` 退出码 64，同 `-winsize` 的口径。

板上要得到什么：

- 缺省开关运行 `-window 60 5` 与 `-window 60 5 -winsize 1920x1080`：记下 `window_frames` 的 `present_cpu` 作为 GDI 读回的每帧 CPU 基线，`client` 应等于 `size`；`screen px` 两点与最后一帧颜色相符时 `window_frames` 才 PASS。
- 验 10 位色深后备缓冲时加 `-10bit` 再运行同样两条（256 与 1080p）。判据仍是 7 项与屏上取点，期望值已按 10 位缩 8 位换算。用户态驱动对这种后备缓冲选哪条呈现路线、原因串是什么，见 [blit 交换链的设计](../../../d3d-umd/present/blt-swapchain/design.md) 的"GPU 交帧的选路"一节。
- 同时看用户态驱动日志的路线名：GDI 读回路线是 `path=gdi_readback`，GPU 交帧路线是 `path=gpu_copy_present_cb`；再看翻页模型两项建缓冲时带不带 `pPrimaryDesc`。
- 打开用户态驱动的实验交帧开关再运行同样两次：内核日志的 `ddi: app-context blt` 行见 [blit 与颜色填充类 Present › 接口与日志](../../../display/present/blt-present/reference.md#普通上下文的拒绝详情)。

### -window 的挂死开关 -winhang

用途：硬件调度打开时，一个组被作业超时杀掉、队列里正好有这个窗口的呈现拷贝作业，之后桌面与窗口能否恢复。只在开发板上运行；不配 `-warp`（WARP 在 CPU 上执行着色器，挂死的 draw 不经过 GPU 的作业超时，参数核对直接拒绝）。

```
mesa\tests\out\arm64\d3d11probe.exe -window 600 1 -winhang 60
```

- `-winhang [N]` 只随 `-window`，N 缺省 60，要小于帧数。BitBlt 模型一项（`window_frames`）先按 `-window` 的做法交 N 帧；第 N+1 帧清屏、画三角之后，在同一视口再画一个三角形，用 `-hang` 的同一个像素着色器（循环上界取自常量缓冲，写 0xFFFFFFFF），输出色与本帧三角相同，接着 `Present`；之后按原节奏交帧到最后一帧（`d3d11probe.c` 的 `run_window`）。
- 挂死那一帧及其后每一帧都查 `GetDeviceRemovedReason`。设备被移除或 `Present` 失败时打一行 `win hang: stop at frame <n>: Present hr=…, GetDeviceRemovedReason=… (<名字>)`，停止交帧，窗口保持最后一帧（保持秒数照用），`window_frames`、`win_flip_seq`、`win_flip_disc` 记 SKIP。
- 挂死那一帧 `Present` 之后排一个 EVENT 查询。查询完成（这一帧的作业结束，执行完或被丢弃）或查到设备被移除时，打一行 `win hang: recovered at frame <n>: …`，写出自那一帧调 `Present` 起的毫秒数与其间最长的一次 `Present`。
- 其余各帧在恢复之前已经交完时（例如帧数接近 N，或 `Present` 不阻塞），最后一帧之后打一行 `win hang: all frames presented before recovery; …`，按 50 ms 继续查 EVENT 查询与 `GetDeviceRemovedReason`，期间继续处理窗口消息，最多查到自那一帧调 `Present` 起 10000 ms。查到时打一行 `win hang: recovered after the last frame: …`；查到设备被移除时同时打一行 `win hang: stop after the last frame: GetDeviceRemovedReason=… (<名字>)`，结局按 `removed` 记。
- 结束时打一行结果，写明结局、恢复耗时与挂死之后又交成了多少帧（下例的数字只示意格式）：

  ```
      win hang: recovered at frame 61: device removal seen 3120 ms after the hang frame's Present was called; longest Present since then 2980 ms
      win hang: stop at frame 61: Present hr=0x887a0005, GetDeviceRemovedReason=0x887a0006 (DXGI_ERROR_DEVICE_HUNG)
      win hang: device removed as expected after a hang; frames stop, the window keeps its last frame
      win_hang result: hang draw submitted at frame 61, 0 of 539 frames presented after it, GetDeviceRemovedReason=0x887a0006 (DXGI_ERROR_DEVICE_HUNG, removed), outcome=removed recover_ms=3120 max_present_ms=2980
  TEST win_hang       PASS
  ```

- 结果行的 `outcome` 有三种取值：
  - `removed`：设备被移除。说明系统把这次挂死上报给了应用，是 WDDM 超时恢复规定的结局，也是判据唯一认的结局。
  - `continued`：设备没有被移除，其余各帧都交成。挂死的 draw 有 16384 个像素、每个像素循环 2^32 次，不可能执行完，这一结局说明它被内核丢弃而没有上报给应用，也就是这次挂起没有被判出来。判 FAIL，最后一帧的屏上取点相符也不放过。
  - `stopped`：设备没有被移除，但 `Present` 失败、交帧中途停止。判 FAIL。
- `recover_ms` 是自挂死那一帧调 `Present` 起，到 EVENT 查询完成或查到设备被移除的毫秒数，最后一帧之后最多再等到 10000 ms；到时仍没有恢复时为 `none`。`max_present_ms` 是这段时间里最长的一次 `Present`。
- 判据项 `win_hang`：挂死的 draw 已提交，`recover_ms` 不超过 10000，并且结局必须是 `removed` 且移除原因是 `DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET`、`DXGI_ERROR_DEVICE_REMOVED` 之一。`continued` 说明挂起没被判出来，判 FAIL（最后一帧的屏上取点相符也不放过，取点只作诊断）；`stopped`、移除原因是别的值、`recover_ms` 为 `none` 或超过 10000 同样判 FAIL。`-hang` 的 `hang_removed` 也只认被移除一种结局，两个判据项的口径相同。
- 为什么只认 `removed`：WDDM 超时恢复规定挂死的设备被移除、应用收到 `DXGI_ERROR_DEVICE_HUNG`、`DXGI_ERROR_DEVICE_RESET` 或 `DXGI_ERROR_DEVICE_REMOVED`，这是系统对应用的约定。内核在作业超过 `JobTimeoutMs`（5 s）没有进展时只杀这个组，未完成作业带错退役、进度栅栏仍然写入（[故障检测](../../../kmd/recovery/fault-detection/design.md)）；硬件调度下内核只在固件 ping 超时时报引擎超时（[硬件队列提交](../../../kmd/hw-scheduling/hwq-submit/design.md)）。系统收到带错退役的进度栅栏后应当按 TDR 移除设备；读数不是 `removed`，就是本驱动这条恢复链没有把挂起送到系统，判 FAIL 并提交问题，附日志原文。
- 探针一直停住（例如 `Present` 不返回）时，看门狗结束进程，退出码 4，没有 `win_hang result:` 一行，判 FAIL。
- 看门狗在 `-window` 的预算上再加 `-hang` 的轮询上限（缺省 10 s）与 30 s：挂死那一帧的 `Present` 或下一帧可能等到系统判超时、复位之后才返回。
- 画面：与 `-window` 相同的 256×256 窗口与慢速渐变，挂死那一帧画的颜色与普通一帧相同。GPU 停止响应期间窗口停在最后交成的一帧；之后渐变从停下的位置接着走（渐变位置按帧号算，不按时间算，不会跳色）；设备被移除时窗口一直停在最后一帧，保持后隐藏。没有整窗换色，不闪烁。
- 板上要得到什么：硬件调度打开（`HwSch` = 2），会话 1 运行上面的命令，同时收内核日志。`win_hang result:` 一行的 `outcome=removed`，`TEST win_hang` 一行为 PASS；记下这一行的 `outcome`、`recover_ms` 与 `max_present_ms`。退出码 4 且没有 `win_hang result:` 行，即一直停住；此时内核日志里有没有 `progress fence … after the job failed` 与 TDR，决定是作业出错这一路没有写呈现拷贝的 monitored fence，还是系统没有复位，见 [硬件队列提交](../../../kmd/hw-scheduling/hwq-submit/testing.md)。

### -d3d111

用途：查 D3D11.1 一层的接口与入口在这台设备上的表现。先在现驱动（只报 D3D10.1 接口、功能等级 10_1）上运行一次记基线；用户态驱动改报 11.1 接口后（[D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)）用同一输出对照。不要窗口，会话 0 可运行。

```
mesa\tests\out\arm64\d3d11probe.exe -d3d111           # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -d3d111             # 电脑：没有 RK3588 时退到第 0 个适配器（打 NOTE）
mesa\tests\out\x64\d3d11probe.exe -d3d111 -warp       # 电脑上的完整驱动参照
```

- 自成一轮；配 `-warp`、`-luid`、`-t`（与 `-presentcaps` 的口径相同）；也配 `-swdll`。看门狗不足 60 s 自动抬高。
- 电脑上没有名字含 RK3588 的适配器时退到第 0 个适配器并输出一行 `NOTE:`；显式给了 `-luid` 时不退（同 `-presentcaps`）。
- 电脑上复现本驱动的 11.1 接口路径：`-swdll <x64 版 rk3588gpu_umd_x64.dll>` 加 `RK_D3D10_FAKE_SCREEN=pan10`，四项判据全部运行（软件屏渲染）。前置条件是软件档建第一个资源不再崩溃（`SetAllocationOwner` 把 softpipe 资源当 panfrost 资源解引用曾导致 0xc0000005，见 [D3D11.1 接口 › 上板记录](../../../d3d-umd/loading/d3d11-1/README.md)）；软件档建第一个资源崩溃时 `-swdll` 的缺省套与 `-d3d111` 都到不了判据。板上的 panfrost 路径仍只能上板验证。

四项判据：

| 行 | 调用 | 看什么 |
|---|---|---|
| `interfaces` | `QueryInterface` 取 `ID3D11Device1` / `ID3D11DeviceContext1` / `IDXGIDevice2` | 三个 HRESULT。这一层接口由 D3D11 / DXGI 运行时实现；判据 `d3d111_ifaces` 要求三个都成（10_1 设备上给不给由板上的基线回答） |
| `fs …` 六行 | `CheckFeatureSupport`：threading、doubles、10.x 硬件选项、11.1 选项、架构信息、最低精度 | 原样打印，不判。`d3d11_opts` 一行是 14 个 BOOL 位（`cb_offset` = 常量缓冲偏移、`discard` / `clearview` = 驱动看没看到这两个入口）；调用失败打 `hr=` 与 `n/a` |
| `clearview` | `ID3D11DeviceContext1::ClearView` 把 64×64 渲染目标清成 RGBA(60,15,240,255)，staging 读回逐像素比对 | 判据 `d3d111_clearview`：`readback=match` |
| `discard` | `DiscardResource`；丢弃后内容规格上"未定义"，先读回记 `after-content`（只记录），再清成第二种色读回 | 判据 `d3d111_discard`：设备没被搞挂（`removed=0x00000000`）且第二次 `readback=match` |
| `vs_cb1` | 64 槽 float4 常量缓冲按 `first=16 num=16` 用 `VSSetConstantBuffers1` 绑进 VS 的 b0；VS 读窗口第 0 个 float4（= 槽 16 的颜色，槽 0 是另一种色）画全屏三角；另 `VSGetConstantBuffers1` 读回绑定 | 判据 `d3d111_vs_cb1`：`readback=match` 且 `get1=ok`（同一缓冲、偏移读回一致）。缺 `d3dcompiler_47.dll` 时记 SKIP |

> 注意：`first` 与 `num` 都必须是 16 个常量（256 字节）的倍数，否则运行时把整个调用悄悄丢掉（MSDN 的规定；NVIDIA 与 WARP 实测：`first=4` 时绑定被丢、槽位保持空、`Get1` 回空缓冲）。这条粒度规则对驱动侧的 11.1 签名实现同样适用。

电脑参照（NVIDIA RTX 4070 SUPER 与 WARP，省略适配器枚举；两台都是 `RESULT pass=6 fail=0 exit=0 fl=11_1`）：

```
    interfaces   ID3D11Device1 hr=0x00000000, ID3D11DeviceContext1 hr=0x00000000, IDXGIDevice2 hr=0x00000000
    fs thread     hr=0x00000000 concurrent=1 commandlists=1
    fs d3d11_opts hr=0x00000000 om_logic_op=1 uav_fsc=1 discard=1 upd_copy_flags=1 clearview=1 cb_offset=1
    fs arch_info  hr=0x00000000 tile_based_deferred=0
    clearview     64x64 -> RGBA(60,15,240,255); readback=match
    discard       after-content preserved; reclear -> RGBA(16,224,80,255) readback=match removed=0x00000000
    vs_cb1        bind first=16 num=16 -> VS sees slot 16 RGBA(16,239,151,255); readback=match get1=ok (buf=same first=16 num=16)
```

- WARP 的差异：`commandlists=0`、`min_prec` 是 `0x00000003`（NVIDIA 是 `0x00000002`）。
- 两台电脑的 `arch_info` 都是 `tile_based_deferred=0`；Mali 是分块渲染器，板上预期 TRUE，照实记。

板上要得到什么（基线）：

- 四项判据运行完成、末行 `RESULT ... exit=0` 或 `exit=1`，不蓝屏、不触发超时恢复；FAIL 的项照实记基线。
- `d3d11_opts` 里 `discard=` / `clearview=` / `cb_offset=` / `upd_copy_flags=` 四位回答：只报 D3D10.1 DDI 的驱动看不到这几个入口，这几位预期为 0（未验证，照实记）；驱动改报 11.1 接口后再运行，预期翻成 1。
- `vs_cb1` 在基线上的结果回答：10.1 接口上运行时怎样实现偏移（模拟或拒绝）。
- 与 `-warp` 的差异逐项记进验证记录。

### -d2dtext

用途：查开始菜单"图标在、文字没有"的 D2D / DirectWrite 文字链；加粗体、斜体、彩色表情与 WARP 逐像素比对，覆盖壳层进程在 D3D11.1 接口下不出字、表情面板空白的判据。不建窗口，画进离屏位图，会话 0 可运行。

```
mesa\tests\out\arm64\d3d11probe.exe -d2dtext        # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -d2dtext -warp    # 电脑：WARP 自比（d2d_warpdiff 恒 0 差异）
# 电脑上对本驱动（软件屏）：
$env:RK_D3D10_FAKE_SCREEN = 'pan10'
mesa\tests\out\x64\d3d11probe.exe -d2dtext -swdll <mesa 生成驱动包目录>\x64\rk3588gpu_umd_x64.dll
```

14 项判据分三组：

| 组 | 项 | 看什么 |
|---|---|---|
| 设备与隔离项（主设备 / BGRA 设备） | `d2d_device`、`d2d_a8_upload`、`d2d_a8_sample`、`d2d_buf_load`、`d2d_blend`、`d2d_dualsrc`、`d2d_int_attr` | BGRA 设备建成；A8 上传与采样、R8_UINT 缓冲、预乘与双源混合、整数顶点属性各画一帧读回对值 |
| 真文字 / 图标 / 表情（DirectWrite） | `d2d_gray`、`d2d_clear`、`d2d_icon`、`d2d_bold`、`d2d_italic`、`d2d_emoji` | 中英文灰度与 ClearType、Segoe MDL2 电源字形、粗体（字重 700）、斜体、Segoe UI Emoji 三个彩色表情（带 `ENABLE_COLOR_FONT`）。前五项判文字区非背景像素数 ≥ 150 且空白条带干净；表情项另判彩色像素（分量差 > 30）≥ 100——字形链退化成单色剪影时彩色像素为 0 |
| WARP 比对 | `d2d_warpdiff` | 六条带合成画面（上述六条各占一条带）在本设备与 `D3D_DRIVER_TYPE_WARP` 的 BGRA 设备各画一遍，逐像素逐分量比对：分量差 > 2 的像素 ≤ 全图 1/400 才 PASS，超限打出差异外接框与前 8 个差异像素的两侧值 |

- D2D 在同一运行时、同一字体下渲染同一条命令流，两侧本应逐位相同；不出字、错色、错位都算差异。`-warp` 自比时恒 0 差异。
- 电脑上对本驱动（`-swdll` 加 `RK_D3D10_FAKE_SCREEN=pan10`）：文字五条带与 WARP 逐像素零差异（`bad px=0`）；`d2d_emoji` 记 SKIP——彩色字形着色器用 temp 数组间接寻址，softpipe 的 TGSI 解释器在 `tgsi_exec.c` 的断言上 abort，软件屏无法运行这一条，表情与全链比对留给板上的真 GPU。
- 画面（不可见模式）：所有内容画进 512×512 离屏位图——黑底上六条带：中英文灰度字、ClearType 字、电源字形图标、粗体字、斜体字、三个彩色表情（笑脸、点赞、红心），白字。

### -dflip

用途：核对系统的直接翻转与独立翻转是否作用到这个程序。窗口盖住整屏时，dwm 应把应用的后备缓冲直接翻到屏幕；盖上小窗口时回到 dwm 主表面，撤掉后再翻回。要交互桌面（会话 1）；会话 0 看不到画面，也没有直接翻转。

```
mesa\tests\out\arm64\d3d11probe.exe -dflip          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -dflip -warp      # 电脑上的完整驱动参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-swdll`、`-t`，与其它模式互斥。看门狗不足 30 s 自动抬高。
- 窗口：按主显示器的矩形开一个置顶的无边框窗口（`WS_POPUP`），位置与尺寸等于显示器矩形，板上是 1920×1080。建窗前设 per-monitor DPI 感知：Win10 1703+ 用 `SetProcessDpiAwarenessContext` 的 `PER_MONITOR_AWARE_V2`，旧系统退回 `SetProcessDPIAware`。窗口与交换链按主显示器的物理像素开，缩放不会改变尺寸；日志打 `dflip dpi per-monitor aware`（退回或失败时打 `system aware` / `n/a`）。窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰（`d3d11probe.c` 的 `run_dflip`）。
- 交换链：3 缓冲、`B8G8R8A8_UNORM`、单采样、`FLIP_DISCARD`、窗口化，尺寸等于窗口客户区、也就是主显示器的物理像素。
- 画面符合 P0 防闪烁规则：底色固定深灰 0.10,0.10,0.12（显示值约 26,26,31）。只画一个 48×48 的青绿方块（0.00,0.80,0.70，约 0,204,179），按时间水平平移（约 8.5 s 后折返），约 220 像素/秒，竖直居中。6 秒画面里看不到折返。每帧只有方块在动，不做整屏换色，不做条纹或棋盘格。
- 时间线：三段各约 2 秒。`-seconds S`（1～3600）把段 1 加长到 S 秒，段 2、段 3 不变，看门狗至少 30 s 加 S 秒；`capture-check.ps1` 的 `dflip` 场景用 `-seconds 12`。段 1 只有应用窗口；段 2 在正中盖一个 320×200 的深灰无边框小窗。段 2 结束后、段 3 开始前隐藏并销毁小窗（先 `SW_HIDE` 再 `DestroyWindow`），然后运行第 3 段。小窗无法创建来时段 2 判失败，不静默跳过。每帧 `Present(1,0)` 后睡约 16 ms，每段至少 1 秒、至少 1 帧。小窗出现时也是深灰，不出现白底。
- 清理：段 3 之前已隐藏并销毁小窗；结束时先隐藏应用窗口，最后释放交换链与 D3D 对象。应用窗口至少显示 1 秒。
- 合成方式：每次 `Present` 成功后取一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`，按段计数，每段结束打一行 `dflip seg<N> mode ...`，计数口径与 `-mpo` 相同。取不到 `IDXGISwapChainMedia` 时打一行 `dflip media IDXGISwapChainMedia unavailable, hr=...`，之后每帧记 `other`。只加输出行，不改画面与判据。

电脑上的原文（硬件适配器 NVIDIA GeForce RTX 4070 SUPER，`-dflip -luid <该适配器> -t 30000`，省略适配器枚举与步骤行）：

```
    dflip swapchain 1920x1080 buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1
    dflip media GetFrameStatisticsMedia failed, hr=0x887a000b; counting n/a
    dflip seg1 mode composed=0 overlay=66 none=0 failure=0 other=1
    dflip seg2 mode composed=0 overlay=67 none=0 failure=0 other=0
    dflip seg3 mode composed=0 overlay=67 none=0 failure=0 other=0
    dflip seg1 frames=67 seg2=67 seg3=67
TEST dflip          PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

- 这台电脑上三段都是 `overlay`：交换链绕过合成、由显示硬件直接扫描时，`CompositionMode` 返回 `DXGI_FRAME_PRESENTATION_MODE_OVERLAY`；段 2 的小窗没有使这块显卡退回合成。第一帧的 `0x887a000b`（`DXGI_ERROR_FRAME_STATISTICS_DISJOINT`）记 `other`，原因只打一次。

电脑上的原文（WARP，`-dflip -warp -t 30000`，省略适配器枚举与步骤行）：

```
    dflip dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    dflip window  borderless primary monitor 1920x1080 at (0,0)
    dflip swapchain 1920x1080 buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1
    dflip picture  background=0.10,0.10,0.12 block=48x48 color=0.00,0.80,0.70 speed=220 px/s
    dflip seg1 frames=66 seg2=66 seg3=67
TEST dflip          PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

| 行 | 看什么 |
|---|---|
| `dflip dpi` | DPI 感知的级别。`per-monitor aware` 时窗口与交换链是主显示器的物理像素；`n/a` 时缩放不是 100% 的机器上尺寸会被 DWM 放大 |
| `dflip window`、`dflip swapchain` | 窗口与交换链的实际尺寸、缓冲数、格式。尺寸应等于主显示器的物理矩形（板上 1920×1080） |
| `qai_dflip`、`qai_iflip` | 类型 19、28 的查询结果，写法与 `-presentcaps` 相同。只记录，不进判据；查不到时打 `n/a` |
| `hwcomp` | 每个输出的硬件合成标志，只记录。行尾的 ` ok … ms` 是所在步骤的耗时 |
| `dflip picture` | 实际用的底色、方块边长与颜色、速度 |
| `dflip seg<N> mode composed=… overlay=… none=… failure=… other=…` | 第 N 段每帧的合成方式计数：`composed` 经 dwm 合成，`overlay` 绕过合成、由显示硬件直接扫描（独立翻转或叠加平面），`failure` 是合成失败，`other` 是取不到统计的帧。截屏期间应用处在哪一种方式看这一行。只记录，不进判据 |
| `dflip seg1 frames=… seg2=… seg3=…` | 三段的帧数 |
| `TEST dflip` | 交换链与小窗都建成、三段各至少 1 帧、`Present` 没有失败才 PASS |

- 判据只看探针自己：交换链与小窗建成、三段各至少 1 帧、正常退出。类型 19、28 的值不改变结果。`Present` 失败或小窗无法创建来时，失败信息带段号、`hr=`（小窗还带 `gle=`）。
- 电脑上 `-dflip -warp` 必须 `RESULT pass=3 fail=0 exit=0`。WARP 上约每秒 32 帧，每段约 65 帧。

板上要得到什么：

- 三段运行完成、末行 `RESULT ... exit=0`，每段帧数大于 0，不蓝屏、不触发超时恢复。
- 三段各截一张 Linkr：底色是固定的深灰，青绿方块在三张里位置不同，其余像素不动。
- 类型 19 与 28 都应为 1。类型 28 为 1 之后，dwm 才会在段 1、3 直接翻应用缓冲，段 2 回到 dwm 主表面。
- 内核翻页分类计数里应出现翻到应用可显示分配的计数，`flip rejected` 为 0；盖小窗时回到 dwm 主表面，撤掉后再翻回。分类计数与截图的判读由测试者做。

### -hwfq

用途：核对硬件翻转队列的排队与回放。窗口盖住整屏时 dwm 可以把应用交换链提升为独立翻转，系统随后把带目标时刻的第 3 版翻页成批交给驱动；驱动在帧开始（场）中断里按目标时刻回放，显示间隔因此跟随提交的 `Present` 间隔。要交互桌面（会话 1）。

```
mesa\tests\out\arm64\d3d11probe.exe -hwfq          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -hwfq -warp      # 电脑上的完整驱动参照
mesa\tests\out\arm64\d3d11probe.exe -hwfq -cancel  # 板上：段 3 之后另跑呈现管理器的取消一段（1.57 起）
```

- 自成一轮；只配 `-warp`、`-luid`、`-t` 与它自己的 `-cancel`，与其它模式互斥。看门狗不足 30 s 自动抬高。
- 窗口与交换链照 `-dflip`：按主显示器的矩形开一个置顶的无边框窗口（`WS_POPUP`），建窗前设 per-monitor DPI 感知，窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰。交换链是 6 缓冲、`B8G8R8A8_UNORM`、单采样、`FLIP_DISCARD`、窗口化，尺寸等于显示器矩形；另把 `IDXGIDevice1::SetMaximumFrameLatency` 设为 6，连续提交的帧留在队列里等待显示。
- 画面符合 P0 防闪烁规则：底色固定深灰 0.10,0.10,0.12（显示值约 26,26,31），只画一个 48×48 的青绿方块（0.00,0.80,0.70，约 0,204,179），按时间水平平移，约 220 像素/秒，竖直居中。每帧只有方块在动，不做整屏换色、条纹或棋盘格。
- 时间线：段 1 连续 `Present(1,0)` 约 3 秒，段 2 连续 `Present(2,0)` 约 3 秒，两段之间不 `Sleep`；段 3 以 `Present(2,0)` 连续交 6 帧之后立即释放交换链并撤窗（1.56 起；1.55 及以前是 `Present(1,0)`）。释放时队列里还有未显示的帧，驱动与系统在这里取消它们。段 3 用间隔 2：系统按"上一笔开始显示的那次垂直同步 + 间隔 × 帧长 − 半帧"给目标时刻（hardware-flip-queue.md 的 Mapping Present intervals to TargetFlipTime），间隔 1 的目标落在下一次帧开始之前，驱动立即写入、不入队，释放时没有可取消的项（开发板实测 `32.0.1207.803`：段 1 入队 0 笔，段 2 的 96 帧入队 95 笔）。
- 帧统计：段 1、段 2 每帧之后取一次 `IDXGISwapChain::GetFrameStatistics`，按 `PresentCount` 与 `SyncRefreshCount` 的增量算每帧占的刷新次数；段末另打一次 `GetLastPresentCount`。段 3 不逐帧取统计，释放之前取一次 `GetLastPresentCount` 与 `GetFrameStatistics`，打一行 `hwfq seg 3 before release`。
- 呈现方式：三段每交成一帧另采一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`，运行结束打一行 `hwfq mode`，这些帧里系统合成、直接上叠加平面、接口取不到或调用失败（记 `n/a`）各多少帧由此直接可读。写法与口径同 `-mpo` 的 `mpo mode` 行：只记录、不进判据，失败原因只打第一次。采样不改变画面。
- 清理：段 3 结束时先放掉后备缓冲与视图的引用，再释放交换链，最后隐藏并销毁窗口。窗口类背景刷是深灰，释放期间不出现白底。
- `-cancel`（1.57 起，只随 `-hwfq`）：段 3 之后另跑一段，让系统主动取消已排进队列的翻页。按间隔交的帧，系统要等上一笔开始显示才算得出下一笔的目标时刻，撤窗时没显示的帧都在系统自己的队列里，取消 DDI 不会被调（开发板实测 `32.0.1207.1321`）。这一段改用 Presentation API：`dcomp.dll` 动态取 `CreatePresentationFactory`（同 `-presentcaps`），`IsPresentationSupported` 为 1 时建呈现管理器，呈现面经 `DCompositionCreateSurfaceHandle` 与 DirectComposition 挂到一个盖住主显示器的无边框窗口上，10 块 `SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE` 纹理（`B8G8R8A8_UNORM`）登记为呈现缓冲。缓冲带 `SHARED_DISPLAYABLE` 是 1.58 起：dwm 只对可显示的缓冲做独立翻转与叠加层，不带时整段合成，`CancelPresentsFrom` 在合成器里做完，取消到不了驱动（开发板实测 `30.0.1207.1901`：不带时独立翻转统计 0，带上 19，缓冲进了叠加层 1）。建缓冲之前查 `B8G8R8A8_UNORM` 的 `D3D11_FORMAT_SUPPORT2_DISPLAYABLE`，不报或查询失败时这一段 `SKIP`、不开窗口。段 3 的窗口撤下至少 1 秒后才开这个窗口；先按"尽快"交约 1 秒，再用 `SetTargetTime` 把 6 笔排到 400、450 … 650 ms 之后，150 ms 后 `CancelPresentsFrom` 从第一笔起全部取消，随后再交一笔、等 700 ms，最后读呈现状态统计（`PresentStatus` 与 `IndependentFlipFrame` 两种）。画面静止：每块缓冲都是同一深灰底加正中同一个 48×48 青绿方块，显示的帧与被取消的帧完全相同；窗口出现即深灰、至少显示 1 秒再撤，同 `-hwfq`。看门狗不足 45 s 自动抬高。

程序输出的格式（数字与 HRESULT 按实际运行填）：

```
    hwfq dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    hwfq window  borderless primary monitor 1920x1080 at (0,0)
    hwfq swapchain 1920x1080 buffers=6 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1 max frame latency 6
    hwfq picture  background=0.10,0.10,0.12 block=48x48 color=0.00,0.80,0.70 speed=220 px/s
    hwfq seg 1 last present count …
    hwfq seg 1 interval 1: presents …, stats …, spacing ok …/…, present failures 0
TEST hwfq_seg1      PASS
    hwfq seg 2 last present count …
    hwfq seg 2 interval 2: presents …, stats …, spacing ok …/…, present failures 0
TEST hwfq_seg2      PASS
    hwfq seg 3 interval 2: presents 6, present failures 0
    hwfq seg 3 before release: last present count …, last shown present count …, … frame(s) presented and not yet shown
TEST hwfq_exit      PASS
    hwfq mode composed=… overlay=… none=… failure=… n/a=…
```

| 行 | 看什么 |
|---|---|
| `hwfq dpi` | DPI 感知的级别。`per-monitor aware` 时窗口与交换链是主显示器的物理像素 |
| `hwfq window`、`hwfq swapchain` | 窗口与交换链的实际尺寸、缓冲数、格式与最大帧延迟 |
| `qai_dflip`、`qai_iflip`、`hwcomp` | 类型 19、28 的查询与每个输出的硬件合成标志，写法与 `-dflip` 相同，只记录 |
| `hwfq picture` | 实际用的底色、方块边长与颜色、速度 |
| `hwfq seg <n>` | 每段的帧数、取到统计的帧数、间隔相符的帧数与可判帧数、`Present` 失败次数；取统计失败的帧另计、不进判据 |
| `hwfq seg <n> last present count` | 系统记下的 `Present` 次数，只记录 |
| `hwfq seg 3 before release` | 释放交换链之前已交的帧数（`GetLastPresentCount`）、已显示的最后一帧（`GetFrameStatistics` 的 `PresentCount`）与两者之差，即释放时未显示、要由系统取消或等它显示完的帧数；取不到时写两个 HRESULT 与 `frames not yet shown unknown`。只记录 |
| `hwfq mode composed=… overlay=… none=… failure=… n/a=…` | 三段每一帧 `CompositionMode` 的计数：`COMPOSED` / `OVERLAY` / `NONE` / `COMPOSITION_FAILURE`；调用失败或没有这个接口记 `n/a`，失败原因只打第一次。交换链没建成时不打这一行。只记录，不进判据 |
| `TEST hwfq_seg1`、`TEST hwfq_seg2` | 至少 60 帧、`Present` 没有失败、有统计的帧里间隔相符的不少于 90% |
| `TEST hwfq_exit` | 段 3 的 6 帧都交成，交换链与窗口释放完成 |
| `TEST hwfq_setup` | 只在建窗口、交换链或方块纹理失败时出现，判失败 |
| `hwfq seg3 cancel presentation: supported <0\|1>, independent flip <0\|1>, buffers MiscFlags=0x00100802 (SHARED \| SHARED_NTHANDLE \| SHARED_DISPLAYABLE), displayable format support <0\|1>` | `-cancel`：`IsPresentationSupported` 与 `IsPresentationSupportedWithIndependentFlip` 的返回值、呈现缓冲的 `MiscFlags`（1.58 起），以及 `B8G8R8A8_UNORM` 是否报 `D3D11_FORMAT_SUPPORT2_DISPLAYABLE`（查询失败时写 `displayable format support n/a (CheckFeatureSupport hr=…)`），取到工厂时才打。只记录；格式支持为 0 或查询失败时这一段 `SKIP` |
| `hwfq seg3 cancel: warmup … presents, queued 6 presents (present ids <a>-<b>) due 400-650 ms later, CancelPresentsFrom(<a>) hr=…; last status of the queued ids: canceled …, skipped …, queued …, not reported …; independent flip statistics … (… of the queued ids), … statistics in all` | `-cancel`：排队几笔的编号、取消的返回值、这几笔最后报的 `PresentStatus`（`queued` 是没报过取消或跳过、照常显示了），以及独立翻转帧的统计条数（为 0 时这个面没走独立翻转，系统多半在合成里自己取消，驱动收不到取消）。只记录；取消有没有到达驱动看内核日志的取消行 |
| `TEST hwfq_seg3_cancel` | `-cancel`：排队、取消与取消后的一笔都做成时 PASS；接口取不到、`IsPresentationSupported` 为 0、`B8G8R8A8_UNORM` 不报可显示（`reason=B8G8R8A8_UNORM does not report D3D11_FORMAT_SUPPORT2_DISPLAYABLE`）或任一步失败时 `SKIP reason=<步骤> hr=<HRESULT>`，不判失败 |

- 间隔相符的判法：两次取样之间 `SyncRefreshCount` 的增量等于 `PresentCount` 的增量乘以 `Present` 的间隔。
- 90% 的门槛按窗口提升为独立翻转之前的几帧会不符而留余量；板上实测之后按实际值修正本节。
- 电脑上 `-hwfq -warp` 可以运行，但 WARP 上没有硬件翻转队列，间隔只反映 WARP 与桌面合成的节奏。

板上要得到什么：

- 三段运行完成、末行 `RESULT ... exit=0`，`TEST hwfq_seg1`、`TEST hwfq_seg2`、`TEST hwfq_exit` 都 PASS，`hwfq seg 3` 的帧数为 6。
- 段 1 与段 2 的间隔相符比例都在 90% 以上；段 2 的比例接近段 1 才说明间隔 2 按两次刷新显示。
- `hwfq mode` 的 `overlay` 大于 0 说明系统把这些帧直接放上了叠加平面；`overlay` 为 0 而 `composed` 接近帧数时，这批帧都由 dwm 合成，应用帧不会进驱动的硬件翻转队列，照实记读数。
- 驱动声明硬件翻转队列之后，内核日志里有声明行与每源每层的统计行；段 3 结束时没有超时恢复。
- 两组 Linkr 截图（段 1、段 2 各一张）：底色是固定的深灰，青绿方块位置不同，其余像素不动。

### -vrr

用途：核对带撕裂许可的直接翻转在可变刷新率显示器上的路径。窗口盖住整屏、交换链带 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`、每帧 `Present(0, DXGI_PRESENT_ALLOW_TEARING)` 时，翻页不必等垂直同步，驱动按帧开始（场）中断立即翻页；帧率高于或低于显示器刷新率时，面板跟随每一帧。要交互桌面（会话 1）。

```
mesa\tests\out\arm64\d3d11probe.exe -vrr          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -vrr -warp      # 电脑上的完整驱动参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t` 与它自己的 `-seconds`，与其它模式互斥。看门狗按四档的总时长自动抬高（至少 30 秒）。
- 窗口与交换链照 `-dflip`：按主显示器的矩形开一个置顶的无边框窗口（`WS_POPUP`），建窗前设 per-monitor DPI 感知，窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰。交换链是 3 缓冲、`B8G8R8A8_UNORM`、单采样、`FLIP_DISCARD`、窗口化，尺寸等于显示器矩形，另带 `DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING`。
- 画面符合 P0 防闪烁规则，与 `-dflip` 相同：底色固定深灰 0.10,0.10,0.12（显示值约 26,26,31），只画一个 48×48 的青绿方块（0.00,0.80,0.70，约 0,204,179），按时间水平平移，约 220 像素/秒，竖直居中。每帧只有方块在动，不做整屏换色、条纹或棋盘格。
- 时间线：帧率按 49、52、55、58 帧每秒四档轮换，每档 `-seconds` 秒（缺省 2 秒，四档共约 8 秒）。每帧按目标时刻对齐（剩余 2 ms 以上时 `Sleep(1)`，余下用 QPC 空转），因此提交节奏不随合成器改变。四档都在常见 Adaptive-Sync 范围 48～60 Hz 之内：低于显示器最低频率的帧率会被最长帧截断，不用作判据。
- 开始时先打印系统的撕裂许可（`IDXGIFactory5` 的 `DXGI_FEATURE_PRESENT_ALLOW_TEARING`），只记录；交换链无法创建时的原因由 `CreateSwapChain` 的 `hr` 给出。
- 每档每帧取一次 `IDXGISwapChain::GetFrameStatistics`，按 `PresentCount` 的增量与 `SyncQPCTime` 的间隔算中位数；统计不连续的帧不进样本。

程序输出的格式（数字与 HRESULT 按实际运行填）：

```
    vrr tearing supported=1 (IDXGIFactory5 DXGI_FEATURE_PRESENT_ALLOW_TEARING hr=0x00000000)
    vrr window  borderless primary monitor 1920x1080 at (0,0)
    vrr swapchain 1920x1080 buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1 tearing=1
    vrr picture  background=0.10,0.10,0.12 block=48x48 color=0.00,0.80,0.70 speed=220 px/s
    vrr band 49 fps for 2 s: presents …, stats …, present count step median …, sync qpc interval median … us, samples …, present failures 0
```

| 行 | 看什么 |
|---|---|
| `vrr tearing supported` | 系统有没有打开带撕裂许可的呈现。`n/a` 表示查不到 `IDXGIFactory5` |
| `vrr window`、`vrr swapchain` | 窗口与交换链的实际尺寸、缓冲数、格式；行尾 `tearing=1` 表示交换链带撕裂许可 |
| `vrr picture` | 实际用的底色、方块边长与颜色、速度 |
| `vrr band <fps> fps` | 这一档的提交帧数、取到统计的帧数、`PresentCount` 增量的中位数、`SyncQPCTime` 间隔的中位数、样本数与 `Present` 失败次数 |
| `TEST vrr_49`、`vrr_52`、`vrr_55`、`vrr_58` | 这一档至少 1 帧、`Present` 没有失败 |
| `TEST vrr_setup` | 只在建窗口、交换链或方块纹理失败时出现，判失败 |

- 判据只看 `Present` 有没有失败：本驱动还没有报可变刷新率的能力，面板是否跟随每一帧由板上的另一组判据（内核日志的翻页分类计数与 Linkr 截图）判。
- 帧统计的中位数只记录：`Present(0, …)` 不等垂直同步，样本跟着提交节奏走，反映的是提交间隔；面板实际显示的间隔看内核日志与截图。

板上要得到什么：

- 四档运行完成、末行 `RESULT ... exit=0`，`TEST vrr_49`、`vrr_52`、`vrr_55`、`vrr_58` 都 PASS。
- 四档的提交帧数分别约为 98、104、110、116（49、52、55、58 帧每秒乘 2 秒），`present failures 0`。
- 四张 Linkr 截图（每档一张）：底色是固定的深灰，青绿方块位置不同，其余像素不动。
- 打开可变刷新率之后，内核日志里带撕裂许可的翻页按帧开始（场）中断立即生效，没有超时恢复。

### -pdur

用途：核对呈现时长的查询与设置。用户态经 `IDXGISwapChainMedia` 查询系统对某一呈现时长给出的最近可达值，再把其中一个设为交换链的呈现时长；驱动据此把每一帧的扫描时长改成固定值（WDDM 1.3 的 48 Hz 自适应刷新用的就是这条路径）。要交互桌面（会话 1）。

```
mesa\tests\out\arm64\d3d11probe.exe -pdur          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -pdur -warp      # 电脑上的完整驱动参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t` 与它自己的 `-seconds`，与其它模式互斥。看门狗按提交秒数自动抬高（至少 30 秒）。
- 窗口、交换链与画面照 `-dflip`，交换链不带撕裂许可：3 缓冲、`B8G8R8A8_UNORM`、单采样、`FLIP_DISCARD`、窗口化，尺寸等于显示器矩形；底色固定深灰，一个 48×48 青绿方块按时间水平平移。
- 时间线：先取 `IDXGISwapChainMedia`，对 416667、417083、333333、200000 四个值各调一次 `CheckPresentDurationSupport`，打印 HRESULT 与两个最近值（100 ns）。第一个值的 `ClosestSmallerDuration` 非 0 时用它调 `SetPresentDuration`，以 24 帧每秒提交 `-seconds` 秒（缺省 2 秒），打印帧统计的间隔中位数，最后调 `SetPresentDuration(0)` 复位。
- 第一个值为 0 时不设，打印 `pdur set skipped`，`TEST pdur_present` 记 SKIP：现在的三个用户态驱动一律回 0/0。

程序输出的格式：

```
    pdur media QueryInterface(IDXGISwapChainMedia)=0x00000000
    pdur query duration 416667: hr=0x00000000 smaller … larger …
    pdur query duration 417083: hr=0x00000000 smaller … larger …
    pdur query duration 333333: hr=0x00000000 smaller … larger …
    pdur query duration 200000: hr=0x00000000 smaller … larger …
    pdur set duration …: hr=0x00000000
    pdur present 24 fps for 2 s: presents …, stats …, sync qpc interval median … us (want … us from smaller …, diff …%), samples …, present failures 0
    pdur reset duration 0: hr=0x00000000
```

| 行 | 看什么 |
|---|---|
| `pdur media` | `IDXGISwapChainMedia` 取到没有；取不到时后面两项分别判失败与跳过，并写出 HRESULT |
| `pdur query duration` | 四个时长各自的 HRESULT 与两个最近值。`smaller` 是可达集合里不大于该值的最大者，`larger` 是不小于它的最小者，单位 100 ns |
| `pdur set duration` | 设置呈现时长的 HRESULT 与实际设置的值 |
| `pdur present` | 24 帧每秒段的提交帧数、取到统计的帧数、`SyncQPCTime` 间隔的中位数、期望值（`smaller` 换成微秒）与相对差、样本数 |
| `pdur reset duration 0` | 复位成缺省刷新率的 HRESULT |
| `TEST pdur_query` | 四次查询都返回 `S_OK` |
| `TEST pdur_present` | 间隔中位数与设置的呈现时长相差不超过 2%；`smaller` 为 0 时 SKIP |
| `TEST pdur_setup` | 只在建窗口、交换链或方块纹理失败时出现，判失败 |

- 2% 的门槛按帧统计的时间戳取整与面板的时钟误差留余量；板上实测之后按实际值修正本节。

板上要得到什么：

- 四个 `pdur query` 行的 HRESULT 都是 `0x00000000`，`TEST pdur_query` PASS。
- 用户态驱动报出非 0 的 `smaller` 之后：`TEST pdur_present` PASS，`pdur present` 的中位数与期望值的相对差不超过 2%。
- 三张 Linkr 截图（查询之后、设置之后的 24 帧每秒段、结束前）：底色是固定的深灰，青绿方块位置不同，其余像素不动。
- 内核日志里有呈现时长按固定值生效的行，没有超时恢复。

### -mpo

用途：查系统的叠加平面链路。程序在指定显示器正中开一个不盖满屏的无边框窗口，用翻页模型交换链画一个小方块，让桌面窗口有机会被 dwm 提升到叠加平面（用户态驱动经 DXGI 1.2 表的三个叠加入口呈现 RGB 平面）。同时逐个输出记 `IDXGIOutput2::SupportsOverlays` 与 `IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)`，并每秒记一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`。

多平面叠加的接口在 WDDM 2.1、2.2，本驱动报 2.6，够用；用户态只做 RGB 平面，YUV 平面与 DXGI 1.4 起的叠加入口暂缓。系统会不会对本适配器查询叠加、会不会经 DXGI 1.2 表做叠加呈现，由本探针的上板结果回答。

```
mesa\tests\out\arm64\d3d11probe.exe -mpo                                   # 板上：缺省主显示器，960x540，移动 6 秒
mesa\tests\out\arm64\d3d11probe.exe -mpo -display 2 -seconds 6 -hold 20    # 板上：第 2 个显示器，静止 20 秒供截图
mesa\tests\out\arm64\d3d11probe.exe -mpo -scaled                           # 板上：交换链取窗口一半，拉伸上屏
mesa\tests\out\x64\d3d11probe.exe -mpo -warp -seconds 2 -hold 1            # 电脑上的自测
```

- 自成一轮，与其它模式互斥；配 `-warp`、`-luid`、`-t` 与它自己的参数。要交互桌面（会话 1）。看门狗不足 30 s 或不足段长加 30 s 时自动抬高。
- 建窗口之前设 per-monitor DPI 感知（Win10 1703+ 用 `SetProcessDpiAwarenessContext` 的 `PER_MONITOR_AWARE_V2`，旧系统退回 `SetProcessDPIAware`），窗口与交换链按显示器的物理像素算。
- 窗口：`WS_POPUP` 无边框置顶窗口，按 `-size` 开在选中显示器正中。窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰。请求尺寸大于显示器时压到显示器大小。
- 交换链：`CreateSwapChainForHwnd`，3 缓冲、`B8G8R8A8_UNORM`、单采样、`FLIP_DISCARD`、窗口化、`DXGI_SCALING_STRETCH`。`-scaled` 时缓冲只有窗口的一半，由 dwm 拉伸到窗口。
- 画面符合 P0 防闪烁规则：底色固定深灰 0.10,0.10,0.12（显示值约 26,26,31）。只画一个青绿方块（0.00,0.80,0.70，约 0,204,179）：移动段按时间水平平移，静止段停在窗口正中。平移速度按缓冲像素计，固定 220 像素/秒。`mpo picture` 行的 `speed=220 px/s` 就是这个缓冲速度（`d3d11probe.c` 的 `run_mpo`、`mpo_segment`）。不加 `-scaled` 时缓冲等于窗口，屏上速度也是约 220 像素/秒。加 `-scaled` 时缓冲只有窗口的一半，dwm 把画面放大一倍，屏上速度约 440 像素/秒。方块在交换链里 48×48；`-scaled` 时取 24×24，拉伸到屏上仍是约 48×48，不超过规则对标记的 64 像素上限。不做整屏换色、条纹或棋盘格。
- 时间线：移动段 `-seconds` 秒（缺省 6），静止段 `-hold` 秒（缺省 0）。两段都至少交 1 帧，因此 `-hold 0` 时方块仍在正中交一帧。每帧 `Present(1,0)` 后睡约 16 ms。结束后先隐藏窗口，再释放交换链与 D3D 对象。

| 选项 | 含义 |
|---|---|
| `-mpo` | 开这一步。与其它模式互斥 |
| `-display N` | 显示器序号，1～16，与程序打印的 `mpo monitor[n]` 一致；缺省主显示器。序号是 `EnumDisplayMonitors` 的枚举顺序，可能与 DXGI 输出的顺序不同；能力行按所选适配器的 DXGI 输出逐个打印。N 为 0 或大于 16 时打 `ERROR: -display takes 1..16`，按用法错退出，退出码 64。N 在 1～16 内但大于枚举到的显示器个数时判 FAIL，信息写显示器个数 |
| `-size WxH` | 窗口客户区与画面尺寸，宽高各 16～8192，缺省 960x540；大于选中显示器时压到显示器大小 |
| `-seconds S` | 移动段秒数，1～3600，缺省 6 |
| `-hold H` | 静止段秒数，0～3600，缺省 0（只交一帧） |
| `-scaled` | 交换链取窗口的一半大小，`DXGI_SCALING_STRETCH` |

| 行 | 看什么 |
|---|---|
| `mpo monitor[n]`、`mpo window` | 每个显示器的尺寸、位置与是否主屏；选中显示器的序号、窗口位置与交换链尺寸 |
| `mpo output[n]` | 每个 DXGI 输出一行能力，两个接口的返回值类型不同。`IDXGIOutput2::SupportsOverlays=` 是 `BOOL`，打 0 或 1。`IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)=` 是 `HRESULT`，打十六进制值，后面跟 `flags=`。`flags` 的 bit 0 是 `DIRECT`、bit 1 是 `SCALING`。接口取不到时打 `n/a`；`CheckOverlaySupport` 失败时照打 `HRESULT`，`flags` 打 `n/a`。适配器没有输出时输出一行 `mpo outputs 0 ... 两接口 n/a`。只记录，不进判据 |
| `mpo swapchain`、`mpo picture` | 缓冲尺寸、缓冲数、格式、交换效果、`buffer=window` 或 `buffer=half-window`；底色、方块尺寸（交换链里与屏上）、颜色、速度（缓冲像素每秒，`-scaled` 时屏上是它的两倍） |
| `mpo frames moving=… still=…` | 两段的帧数 |
| `mpo mode composed=… overlay=… none=… failure=… n/a=…` | 每秒一次 `CompositionMode` 的计数：`COMPOSED` / `OVERLAY` / `NONE` / `COMPOSITION_FAILURE`；调用失败或没有这个接口记 `n/a`，失败原因只打第一次。只记录，不进判据 |
| `TEST mpo` | 交换链建成、两段各至少 1 帧、`Present` 没有失败才 PASS |

电脑上的原文（NVIDIA RTX 4070 SUPER，`-mpo -luid 0:149d8 -seconds 1 -hold 0`，省略适配器枚举与部分步骤行）：

```
    mpo dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)
    mpo monitor[1] 1920x1080 at (0,0) primary=1
    mpo window 960x540 at (480,270) on monitor[1] swapchain 960x540
    mpo output[0] "\\.\DISPLAY1" 1920x1080 at (0,0) IDXGIOutput2::SupportsOverlays=0 IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)=0x00000000 flags=0x2
    mpo picture  background=0.10,0.10,0.12 block=48x48 screen=48x48 color=0.00,0.80,0.70 speed=220 px/s still=center
    mpo media GetFrameStatisticsMedia failed, hr=0x887a000b; counting n/a
    mpo frames moving=35 still=1
    mpo mode composed=0 overlay=0 none=0 failure=0 n/a=1
TEST mpo            PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

- `GetFrameStatisticsMedia` 可能返回 `0x887a000b`（`DXGI_ERROR_FRAME_STATISTICS_DISJOINT`，统计不连续），之后的采样可能成功。程序把失败的采样记 `n/a`，原因只打一次，不影响判据。
- WARP 适配器没有输出，能力行打 `mpo outputs 0 ... 两接口 n/a`；NVIDIA 的 `SupportsOverlays=0`、`flags=0x2` 是这台电脑的读数，照实记。

板上要得到什么：

- 第一段探查（`Mpo` = 2、`HwCursor` = 0）：对两个口各运行一次 `-mpo -display <序号> -seconds 6`。记下每个输出的 `SupportsOverlays` 与 `CheckOverlaySupport` 的 `flags`；内核日志里的 `GetMultiPlaneOverlayCaps` 与核对调用、核对请求的平面数与平面属性；用户态日志有没有叠加入口的调用。
- 第二段（`Mpo` = 1）：`-mpo -display <第一个口> -seconds 6 -hold 20`。判：
  - 末行 `RESULT ... exit=0`，`TEST mpo PASS`。
  - `mpo mode` 的 `overlay` 大于 0；为 0 时说明 dwm 没有走叠加平面，照实记 `composed` 与 `n/a` 的计数。
  - 静止段 Linkr 截图：窗口位置是深灰底，正中一个青绿方块，四周是桌面；探针结束后画面回到桌面。
- 第二个口同样运行一次 `-display <第二个口>`，判据相同。
- `-scaled` 再运行一次：方块在屏上仍是约 48×48，只是窗口内容整体被拉伸。

### -mpoyuv

用途：核对 YUV 叠加平面链路。程序在指定显示器正中开一个无边框窗口，把一条 YUV 合成交换链挂到 DirectComposition 的 visual 上，画固定深灰底加一个青绿方块，让 dwm 有机会把它提成 YUV 叠加平面。同时逐个输出记 `IDXGIOutput3::CheckOverlaySupport` 与 `IDXGIOutput4::CheckOverlayColorSpaceSupport` 对交换链格式与颜色空间的回答，记 `IDXGISwapChain3::SetColorSpace1` 的返回值，并每秒记一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`（只记录）。

```
mesa\tests\out\arm64\d3d11probe.exe -mpoyuv                                   # 板上：缺省主显示器，NV12，颜色空间 8
mesa\tests\out\arm64\d3d11probe.exe -mpoyuv -display 2 -fmt nv12 -cs 8 -seconds 6 -hold 20
mesa\tests\out\arm64\d3d11probe.exe -mpoyuv -display 2 -fmt yuy2 -cs 6 -seconds 3 -hold 10
mesa\tests\out\x64\d3d11probe.exe -mpoyuv -warp -seconds 2 -hold 1            # 电脑上的自测
```

- 自成一轮，与其它模式互斥；配 `-warp`、`-luid`、`-t` 与它自己的 `-display`、`-size`、`-seconds`、`-hold`、`-fmt`、`-cs`。要交互桌面（会话 1）。看门狗不足 30 s 或不足段长加 30 s 时自动抬高。
- 建窗口之前设 per-monitor DPI 感知，窗口与交换链按显示器的物理像素算。交换链的宽高向下取整为偶数（4:2:0 的采样要求；4:2:2 取整后同样合法），小于 16 时判 FAIL。
- 窗口：`WS_POPUP` 无边框置顶窗口，按 `-size` 开在选中显示器正中。窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰。请求尺寸大于显示器时压到显示器大小。
- 交换链：`IDXGIFactoryMedia::CreateSwapChainForCompositionSurfaceHandle`，格式 NV12 或 YUY2，2 缓冲，`DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO`、`FLIP_SEQUENTIAL`、`DXGI_SCALING_STRETCH`。surface handle 由 `DCompositionCreateSurfaceHandle` 建，经 `IDCompositionDevice::CreateSurfaceFromHandle` 包成 surface，同一个 DComp 设备把它设在窗口的根 visual 上。`dcomp.dll` 运行时动态取，导入表里没有它。加 `-scaled` 时交换链宽高取窗口的一半、再向下取整为偶数，NV12 的 BGRA 画布、YUY2 暂存纹理与视频处理器的两个视图都按交换链尺寸建，visual 上用 `IDCompositionVisual::SetTransform` 设 2 倍缩放矩阵（`D2D_MATRIX_3X2_F`，m11 与 m22 为 2），由 dwm 把画面放大到整个窗口。
- 颜色空间：交换链用 `IDXGISwapChain3::SetColorSpace1(-cs)`。NV12 的视频处理器输入取 `DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709`，输出取 `-cs`（`ID3D11VideoContext1`；取不到这个接口时退回旧的颜色空间结构：6 用 BT.601 限幅，7 用 BT.601 全幅，8 用 BT.709 限幅，其余按 BT.709 全幅）。`SetColorSpace1` 的返回值只记录，不进判据。
- 帧内容：NV12 先清一块 BGRA 画布并把方块拷进去，再用 `VideoProcessorBlt` 转到交换链缓冲，画布与缓冲尺寸相同。YUY2 由 CPU 按 `-cs` 的矩阵把底色与方块的 RGB 换成 YCbCr（只有 BT.601 限幅、BT.601 全幅、BT.709 限幅三张表），写进 YUY2 暂存纹理后 `CopySubresourceRegion` 进缓冲；其余颜色空间没有表，该项 SKIP 并写出原因。
- 画面符合 P0 防闪烁规则：底色固定深灰 0.10,0.10,0.12（显示值约 26,26,31），只有一个 48×48 青绿方块（0.00,0.80,0.70，约 0,204,179）。移动段按时间水平平移，速度固定 220 像素/秒；静止段停在窗口正中。不做整屏换色、条纹或棋盘格。`-scaled` 时方块在交换链里仍是 48×48（不超过规则对标记的 64 像素上限），经 2 倍缩放显示为屏上约 96×96 的同一个方块；平移速度按交换链像素计，屏上约 440 像素/秒。
- 时间线：移动段 `-seconds` 秒（缺省 6），静止段 `-hold` 秒（缺省 0，仍交一帧）。每帧 `Present(1,0)` 后睡约 16 ms。结束后先隐藏窗口，再释放交换链与 D3D 对象。

| 选项 | 含义 |
|---|---|
| `-mpoyuv` | 开这一步。与其它模式互斥 |
| `-display N` | 显示器序号，1～16，与程序打印的 `mpoyuv monitor[n]` 一致；缺省主显示器。范围外的处理与 `-mpo` 相同 |
| `-size WxH` | 窗口客户区与交换链尺寸，宽高各 16～8192，缺省 960x540；大于选中显示器时压到显示器大小，再向下取整为偶数 |
| `-seconds S` | 移动段秒数，1～3600，缺省 6 |
| `-hold H` | 静止段秒数，0～3600，缺省 0（只交一帧） |
| `-scaled` | 交换链取窗口的一半（向下取整为偶数），visual 上设 2 倍缩放变换，由 dwm 放大到整个窗口 |
| `-fmt nv12\|yuy2` | 交换链格式，缺省 nv12 |
| `-cs N` | 交换链与视频处理器输出的颜色空间，0～24，缺省 8（`YCBCR_STUDIO_G22_LEFT_P709`） |

| 行 | 看什么 |
|---|---|
| `mpoyuv monitor[n]`、`mpoyuv window` | 每个显示器的尺寸、位置与是否主屏；选中显示器的序号、窗口位置与交换链尺寸。`-scaled` 时交换链尺寸是窗口的一半，行尾加 `scaled=1` |
| `mpoyuv output[n]` | 每个 DXGI 输出一行：`CheckOverlaySupport(格式)` 与 `CheckOverlayColorSpaceSupport(格式, 颜色空间)` 各一个 `HRESULT` 与 `flags`。前者 `flags` 的 bit 0 是 `DIRECT`、bit 1 是 `SCALING`；后者 `flags` 的 bit 0 是 `PRESENT`。接口取不到时打 `n/a`；适配器没有输出时打一行 `mpoyuv outputs 0 ...`。只记录，不进判据 |
| `mpoyuv swapchain` | 缓冲尺寸、格式、缓冲数、交换效果、颜色空间、`SetColorSpace1` 的 `HRESULT`；`path=` 是 `video-processor`（NV12）或 `cpu-yuy2`（YUY2） |
| `mpoyuv video processor`、`mpoyuv ycbcr` | 视频处理器的输入与输出颜色空间、取到的接口；YUY2 一支打出底色与方块两种颜色的 YCbCr |
| `mpoyuv picture` | 底色、方块尺寸、颜色、速度、静止段的位置 |
| `mpoyuv frames moving=… still=…` | 两段的帧数 |
| `mpoyuv mode composed=… overlay=… none=… failure=… n/a=…` | 每秒一次 `CompositionMode` 的计数，口径与 `-mpo` 相同。只记录，不进判据 |
| `TEST mpoyuv` | 交换链建成、两段各至少 1 帧、`Present` 没有失败才 PASS；合成交换链或视频处理器建不成时 SKIP，行内带 `HRESULT` 与失败的调用名 |

电脑上的原文（WARP，`-mpoyuv -warp -seconds 2 -hold 1`，省略适配器枚举与部分步骤行）：

```
NOTE: -t 20000 ms too tight for -mpoyuv (2 s moving + 1 s still); watchdog raised to 33000 ms
    mode: -mpoyuv (primary monitor, window 960x540, NV12, color space 8, moving 2 s, still 1 s)
    mpoyuv monitor[1] 1920x1080 at (0,0) primary=1
    mpoyuv window 960x540 at (480,270) on monitor[1] swapchain 960x540
    mpoyuv outputs 0 (adapter has no outputs; CheckOverlaySupport=n/a CheckOverlayColorSpaceSupport=n/a)
    mpoyuv swapchain 960x540 buffers=2 format=NV12 sample=1 flip=FLIP_SEQUENTIAL yuv_video=1 colorspace=8 SetColorSpace1=0x80070057 path=video-processor
    mpoyuv frames moving=0 still=0
    mpoyuv mode composed=0 overlay=0 none=0 failure=0 n/a=0
TEST mpoyuv         SKIP hr=0x80004002 reason=CreateVideoProcessorEnumerator
RESULT pass=2 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- WARP 上没有可用的视频处理器，NV12 一支在 `CreateVideoProcessorEnumerator` 处 `SKIP`（`0x80004002`）；交换链、DComp visual 与 `SetColorSpace1` 的返回值仍照实打出。WARP 建 YUY2 合成交换链时 `CreateSwapChainForCompositionSurfaceHandle` 直接返回 `0x80070057`，同样 `SKIP`。这两条命令在电脑上判的是"探针能走多远"，真链路以板上为准。
- WARP 没有输出，能力行打 `mpoyuv outputs 0 ...` 两接口 `n/a`。

板上要得到什么：

- 第二个口：`-mpoyuv -display 2 -fmt nv12 -cs 8 -seconds 6 -hold 20`，末行 `RESULT ... exit=0`。`TEST mpoyuv PASS`；`mpoyuv output` 行的 `CheckOverlaySupport(NV12)` 的 `flags` 非 0，`CheckOverlayColorSpaceSupport(NV12, 8)` 的 `flags` 为 1；`overlay` 计数大于 0。
- 静止段 Linkr 截图：窗口位置是深灰底，正中一个青绿方块，四周是桌面；方块中心 8×8 的中位数在 (0,204,179) 每通道 ±8 以内，底色在 (26,26,31) ±8 以内。
- 放大：`-mpoyuv -display 2 -fmt nv12 -cs 8 -scaled -seconds 3 -hold 20`，`mpoyuv window` 行的交换链尺寸是窗口的一半并带 `scaled=1`，`TEST mpoyuv PASS`。静止段截图里方块居中、约 96×96、边缘没有错位或重影，底色与方块颜色与不带 `-scaled` 的截图一致。
- 第一个口：`-mpoyuv -display 1 -fmt nv12 -cs 8 -seconds 3 -hold 15`，再紧接着 `-mpo -display 1 -seconds 3 -hold 5`，两次都 `TEST` PASS；两次之后重启设备（`pnputil /restart-device`），起来后叠加窗口都关着。
- 其它颜色空间：`-fmt yuy2 -cs 6`、`-fmt nv12 -cs 7`、`-fmt nv12 -cs 9` 各运行一次。前两次截图里的方块颜色仍在 ±8 以内；`-cs 9` 时内核核对拒绝一次、之后只计数，探针的 `composed` 大于 0（dwm 合成），颜色仍正确。
- `overlay` 为 0 且内核日志没有 YUV 平面的核对行时：系统没有对这条 YUV 交换链提叠加平面。记下 `mpoyuv output` 与 ETW 的 dwm 事件原文，按系统规则查证后再改，不按现象逐次改。

### -dswap

用途：核对 DXGI 解码交换链。程序照浏览器建硬件解码视频的条件（NV12、`D3D11_BIND_DECODER`、不共享、纹理数组多于 1 层）建一份解码纹理数组，用它在指定显示器正中的无边框窗口里建一条解码交换链，并逐层交帧，让 dwm 有机会把窗口提成叠加平面。每层的画面只有方块的位置不同，交帧后打出每层方块在屏上的位置，供脚本比对截到的画面。

```
mesa\tests\out\arm64\d3d11probe.exe -dswap                                      # 板上：缺省主显示器，4 层，8 秒
mesa\tests\out\arm64\d3d11probe.exe -dswap -display 2 -slices 6 -seconds 12
mesa\tests\out\arm64\d3d11probe.exe -dswap -cs 6 -scaled -seconds 6
mesa\tests\out\x64\d3d11probe.exe -dswap -warp -seconds 2                       # 电脑上的自测：WARP 没有解码器，SKIP
```

- 自成一轮，与其它模式互斥；配 `-warp`、`-luid`、`-t` 与它自己的 `-display`、`-seconds`、`-slices`、`-cs`、`-scaled`。要交互桌面（会话 1）。看门狗不足 30 秒加秒数时自动抬高。
- 建窗口之前设 per-monitor DPI 感知。窗口是目标显示器正中的 960×540 无边框置顶窗口；窗口类背景刷是深灰 1A1A1F，先 cloak 再显示，窗口出现时就是深灰。
- 解码纹理：NV12、`ArraySize` 为 `-slices`、`Usage DEFAULT`、`BindFlags = D3D11_BIND_DECODER`、`MiscFlags = 0`，宽高 960×540（`-scaled` 时 480×270）。另建一份单层 NV12、`BIND_RENDER_TARGET` 的中间纹理作视频处理器的输出。
- 交换链：`IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle`，缓冲区就是上面那份数组，`DXGI_DECODE_SWAP_CHAIN_DESC.Flags = DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO`，`pRestrictToOutput = NULL`。surface handle 与 DirectComposition visual 的建法与 `-mpoyuv` 相同。`SetSourceRect(0,0,纹理宽,纹理高)`、`SetDestSize(960,540)`、`SetTargetRect(0,0,960,540)`、`SetColorSpace(标志)` 各打一行返回值，失败时同一行组后面写出画面后果。目标矩形是目的表面内的像素坐标 [SDK: ext-src\ms-sdk-api-capture-dswap\nf-dxgi1_3-idxgidecodeswapchain-settargetrect.md:56]，目的表面尺寸由 `SetDestSize` 定 [SDK: ext-src\ms-sdk-api-capture-dswap\nf-dxgi1_3-idxgidecodeswapchain-setdestsize.md:54-56]，两者都取屏上尺寸，交换链才把源矩形拉伸到窗口。
- 颜色空间：`-cs` 只取 6、7、8。6 用 `NOMINAL_RANGE`（BT.601 限幅），7 用 0（BT.601 全幅），8 用 `NOMINAL_RANGE | BT709`（BT.709 限幅，缺省）。同一取值也作视频处理器输出的颜色空间；取不到 `ID3D11VideoContext1` 时退回旧的颜色空间结构。
- 每层的画面：先把 BGRA 画布（与纹理同尺寸）清成深灰 0.10,0.10,0.12，把 48×48 的青绿方块 0.00,0.80,0.70 拷到第 k 层的位置（横坐标 64 + k×层距，纵坐标居中 246；层距缺省 192，缺省 4 层即用这个值，`-scaled` 时 96），由视频处理器转成 NV12，再 `CopySubresourceRegion` 进数组的第 k 层。`-scaled` 时方块 24×24、纵坐标 123，`SetDestSize` 与 `SetTargetRect` 把纹理拉伸到整个窗口，屏上仍是 48×48。6 层起按纹理宽收窄层距，保证每个方块整个落在纹理内（6 层为 168，8 层为 120；`-scaled` 时相应为 84 与 60），实际层距写在 `dswap picture` 行。
- 呈现：第 0 层在显示窗口之前先交一次，窗口出现时已经是深灰底加方块，不出现黑底或白底。之后每 500 ms 交下一层，层号依次循环，每次打一行 `dswap present`。每秒取一次叠加模式，末尾打 `dswap mode`。
- 画面符合 P0 防闪烁规则：底色固定深灰，只有方块的位置每 500 ms 变一次；方块边长 48 像素（`-scaled` 时交换链里 24、屏上 48）。不做整屏换色、条纹或棋盘格。

| 选项 | 含义 |
|---|---|
| `-dswap` | 开这一步。与其它模式互斥 |
| `-display N` | 显示器序号，1～16，与程序打印的 `dswap monitor[n]` 一致；缺省主显示器。范围外的处理与 `-mpo` 相同 |
| `-seconds S` | 呈现秒数，1～3600，缺省 8 |
| `-slices N` | 解码纹理数组的层数，2～8，缺省 4 |
| `-cs 6\|7\|8` | `SetColorSpace` 的 YCbCr 标志与视频处理器输出的颜色空间，缺省 8；其它取值报用法错 |
| `-scaled` | 纹理取窗口的一半（480×270），`SetDestSize` 与 `SetTargetRect` 仍取整个窗口（960×540），由交换链拉伸，屏上方块仍是 48×48 |

| 行 | 看什么 |
|---|---|
| `dswap monitor[n]`、`dswap window` | 每个显示器的尺寸、位置与是否主屏；选中显示器的序号、窗口位置与纹理尺寸。`-scaled` 时行尾加 `scaled=1` |
| `overlay_support output[n]` | 每个 DXGI 输出一行，行首没有 `dswap`：`IDXGIOutput3::CheckOverlaySupport(NV12)` 与 `IDXGIOutput4::CheckOverlayColorSpaceSupport(NV12, 颜色空间)` 各一个 `HRESULT` 与 `flags`。接口取不到时打 `n/a`；适配器没有输出时打一行 `dswap outputs 0 ...`。只记录，不进探针的判据。同一行有两个 `flags=`，脚本读叠加支持标志时连同调用名一起匹配，取紧跟在 `CheckOverlaySupport(NV12)=0x…` 后面的那一个；只匹配 `flags=0x…` 会取到行尾颜色空间一项的标志 |
| `dswap texture`、`dswap swapchain` | 解码纹理的尺寸、层数、格式与绑定标志；交换链的窗口尺寸、纹理尺寸、层数、标志与 `pRestrictToOutput` |
| `dswap set source=`、`set dest=`、`set target=`、`set colorspace=` | 四个设矩形与颜色空间调用的参数与返回值；失败时同一行组后面写出画面后果。不带 `-scaled` 时只记录，不进判据；`-scaled` 时任一调用失败即不判 PASS（拉伸没有生效，画面是 1:1，标记不在屏上坐标处） |
| `dswap slice k marker x=… y=… size=… hr=…` | 第 k 层方块在屏上的横纵坐标（窗口原点加纹理坐标乘以缩放比）与边长；`hr` 是这一层视频处理器转换的返回值。`capture-check.ps1` 用它比对截到的方块位置 |
| `dswap picture` | 底色、方块尺寸与颜色、层数、实际层距、换层间隔 |
| `dswap present n=… slice=… hr=…` | 每次交帧的序号、层号与返回值；第一次在 `dswap: first frame before showing` 段，行尾有 `(before showing the window)` |
| `dswap presents=… slices=…`、`dswap mode composed=… overlay=… none=… failure=… other=…` | 交成功的次数与层数；每秒一次叠加模式的计数，口径与 `-mpo` 相同。解码交换链只继承 `IUnknown`，取不到 `IDXGISwapChainMedia` 时每秒记一次 `other`。只记录，不进判据 |
| `TEST dswap` | 纹理与交换链建成、每次 `PresentBuffer` 回 `S_OK`、交成功的次数不少于 2 × 层数才 PASS；带 `-scaled` 时还要求上表四个设定调用都成功，否则 FAIL，`dswap reason=` 行写出 `scaled swapchain geometry`。解码纹理建不成（WARP 没有解码器）、`IDXGIFactoryMedia` 取不到、视频处理器或交换链建不成时 SKIP，行内带 `HRESULT` 与失败的调用名 |

电脑上的原文（WARP，`-dswap -warp -seconds 2`，省略适配器枚举与部分步骤行）：

```
NOTE: -t 20000 ms too tight for -dswap (2 s); watchdog raised to 32000 ms
    mode: -dswap (primary monitor, window 960x540, 4 slices, color space 8, 2 s, texture window size)
    dswap window 960x540 at (480,270) on monitor[1] texture 960x540
    dswap outputs 0 (adapter has no outputs; CheckOverlaySupport=n/a CheckOverlayColorSpaceSupport=n/a)
    dswap presents=0 slices=4
    dswap mode composed=0 overlay=0 none=0 failure=0 other=0
TEST dswap          SKIP hr=0x80070057 reason=CreateTexture2D (NV12 decoder array)
RESULT pass=2 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- WARP 没有解码器，NV12 的 `BIND_DECODER` 纹理建不成（`0x80070057`），这一项 SKIP，`reason` 写出失败的调用。
- WARP 没有输出，能力行打 `dswap outputs 0 ...` 两个接口 `n/a`。

电脑上的原文（NVIDIA，`-dswap -luid 0:1400c -seconds 5`，省略中间的交帧行）：

```
    dswap slice 0 marker x=544 y=516 size=48 hr=0x00000000
    dswap slice 1 marker x=736 y=516 size=48 hr=0x00000000
    dswap slice 2 marker x=928 y=516 size=48 hr=0x00000000
    dswap slice 3 marker x=1120 y=516 size=48 hr=0x00000000 ok      0.025 ms
    dswap picture background=0.10,0.10,0.12 block=48x48 color=0.00,0.80,0.70 slices=4 spacing=192 period=500 ms
    dswap present n=0 slice=0 hr=0x00000000 (before showing the window) ok     18.340 ms
    dswap media GetFrameStatisticsMedia failed, hr=0x887a000b; counting n/a
    dswap present n=1 slice=1 hr=0x00000000
    ...
    dswap presents=11 slices=4
    dswap mode composed=4 overlay=0 none=0 failure=0 other=1
TEST dswap          PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

- 方块横坐标是窗口原点 480 加层内坐标 64、256、448、640；纵坐标是窗口原点 270 加 246。
- 5 秒交了 11 帧（先交第 0 层，之后每 500 ms 一次），层号 0～3 循环。叠加模式的第一次采样返回 `0x887a000b`（`DXGI_ERROR_FRAME_STATISTICS_DISJOINT`），只记一次原因，之后计入 `composed`。

板上要得到什么：

- 合成路线：`-dswap`，末行 `RESULT ... fail=0 exit=0`、`TEST dswap PASS`；随后用 `capture-check.ps1 -Scene dswap -Method dda` 截一次，逐帧方块横坐标依次落在 `dswap slice k marker` 的 `x` 上（容差 ±4 像素）。
- 叠加路线：`dswap mode` 的 `overlay` 计数大于 0 时，窗口进了叠加平面；这时内核日志里这一平面带层偏移，`Addr` 在相邻两帧之间按层距变化。
- 放大：`-dswap -scaled -seconds 6`，`dswap window` 行的纹理尺寸是 480×270 并带 `scaled=1`，`dswap set source`、`set dest`、`set target`、`set colorspace` 四行 `hr` 全为 `0x00000000`，`TEST dswap PASS`，截图里方块在屏上仍是约 48×48。
- 层数：`-dswap -slices 6` 时 `dswap picture` 行的层距小于 192，六个方块都在窗口内，`TEST dswap PASS`。判据按交帧次数算，2 × 层数的帧至少需要层数 × 1 秒，给 `-seconds` 留出余量。

### -hdr10

用途：核对 HDR10 输出链路。程序在指定显示器上开一个盖满该显示器的无边框窗口，用 10 位翻页模型交换链画一幅静止的 PQ 灰阶画面；同时把交换链设成 HDR10 的 `RGB_FULL_G2084_NONE_P2020` 并交 HDR10 静态元数据。三个接口各打一行结果，回答系统与用户态驱动在这台设备上收不收这些调用。

```
mesa\tests\out\arm64\d3d11probe.exe -hdr10                              # 板上：缺省主显示器，静止 20 秒
mesa\tests\out\arm64\d3d11probe.exe -hdr10 -display 2 -hold 30          # 板上：第 2 个显示器，静止 30 秒
mesa\tests\out\x64\d3d11probe.exe -hdr10 -warp -hold 1                  # 电脑上的自测
```

- 自成一轮，与其它模式互斥；配 `-warp`、`-luid`、`-t` 与它自己的 `-display`、`-hold`。要交互桌面（会话 1）。看门狗不足 30 秒加 `-hold` 秒数时自动抬高。
- 建窗口之前设 per-monitor DPI 感知，窗口与交换链按显示器的物理像素算。
- 窗口：`WS_POPUP` 无边框置顶窗口，盖满第 N 个显示器；窗口类背景刷是深灰 26,26,31，先 cloak 再显示，窗口出现时就是深灰。
- 交换链：`CreateSwapChainForHwnd`，3 缓冲、`R10G10B10A2_UNORM`、单采样、`FLIP_DISCARD`、窗口化、`DXGI_SCALING_STRETCH`，尺寸等于显示器。
- 颜色空间与元数据：
  - `IDXGISwapChain3::CheckColorSpaceSupport(RGB_FULL_G2084_NONE_P2020)` [SDK: shared/dxgi1_4.h:121、shared/dxgicommon.h:41]。
  - `IDXGISwapChain3::SetColorSpace1(RGB_FULL_G2084_NONE_P2020)` [SDK: shared/dxgi1_4.h:127]。
  - `IDXGISwapChain4::SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, ...)`，元数据是 `DXGI_HDR_METADATA_HDR10` [SDK: shared/dxgi1_5.h:461-471、:498]：BT.2020 原色与 D65 白点（单位 0.00002）、最大母版亮度 600 cd/m²、MaxCLL 600、MaxFALL 400。
  - 接口取不到时该行打 `n/a`，不算失败。
- 画面（P0，`docs/testing/display-safety.md`）：整段静止。深灰底（约 10 cd/m²）上一排四个 200×200 灰块，按 ST2084（PQ）编码约 100、200、400、600 cd/m²。整段只交一种画面，不动、不换色；亮度高于普通桌面，不做整屏换色、不闪烁。
- 时间线：`-hold` 秒（缺省 20，0 时只交一帧），每帧 `Present(1,0)` 后睡约 16 ms。结束后先隐藏窗口，再释放交换链与 D3D 对象。

| 选项 | 含义 |
|---|---|
| `-hdr10` | 开这一步。与其它模式互斥 |
| `-display N` | 显示器序号，1～16，与程序打印的 `hdr10 monitor[n]` 一致；缺省主显示器。范围外的处理与 `-mpo` 相同 |
| `-hold H` | 静止画面秒数，0～3600，缺省 20 |

| 行 | 看什么 |
|---|---|
| `hdr10 monitor[n]`、`hdr10 window` | 每个显示器的尺寸、位置与是否主屏；选中显示器的序号、窗口位置与交换链尺寸 |
| `hdr10 colorspace CheckColorSpaceSupport(...)` | `HRESULT` 与 `support` 位。`support` 的 bit 0 是 `PRESENT`、bit 1 是 `OVERLAY_PRESENT`；调用失败时 `support=n/a`。只记录 |
| `hdr10 colorspace SetColorSpace1(...)` | `HRESULT`。只记录 |
| `hdr10 metadata SetHDRMetaData(...)` | `HRESULT`。只记录 |
| `hdr10 swapchain`、`hdr10 picture` | 缓冲尺寸、缓冲数、格式、交换效果、显示器号；底色亮度、方块尺寸与四个目标亮度、`-hold` 秒数 |
| `TEST hdr10` | 交换链建成、至少交一帧、`Present` 没有失败才 PASS |

电脑上的原文（WARP，`-hdr10 -warp -hold 1`，省略适配器枚举与部分步骤行）：

```
    hdr10 monitor[1] 1920x1080 at (0,0) primary=1
    hdr10 window 1920x1080 at (0,0) on monitor[1] covers the monitor ok      0.033 ms
    hdr10 colorspace CheckColorSpaceSupport(RGB_FULL_G2084_NONE_P2020)=0x00000000 support=0x1
    hdr10 colorspace SetColorSpace1(RGB_FULL_G2084_NONE_P2020)=0x00000000
    hdr10 metadata SetHDRMetaData(HDR10, max=600 cd/m2, MaxCLL=600, MaxFALL=400, primaries=BT.2020)=0x00000000
    hdr10 swapchain 1920x1080 buffers=3 format=R10G10B10A2_UNORM sample=1 flip=FLIP_DISCARD windowed=1 monitor=1
    hdr10 picture background=10 cd/m2 block=200x200 x4 nits=100,200,400,600 static=1 hold=1 s
    hdr10 frames=33
TEST hdr10          PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- NVIDIA RTX 4070 SUPER（`-luid`）的 `support=0x3`（`PRESENT` 与 `OVERLAY_PRESENT` 都支持），其余行与 WARP 相同。
- 电脑上的显示器不是 HDR 显示器时，`SetColorSpace1` 与 `SetHDRMetaData` 的返回值照实记；它们不进判据。

板上要得到什么：

- 对两个口各运行一次 `-hdr10 -display <序号> -hold 20`。判：
  - 末行 `RESULT ... exit=0`，`TEST hdr10 PASS`。
  - `CheckColorSpaceSupport` 的 `support` 至少 bit 0 为 1；`SetColorSpace1` 与 `SetHDRMetaData` 的 `HRESULT` 为 0。为 `n/a` 时记下哪个接口取不到。
  - Linkr 截图：整屏深灰底，一排四个灰块，亮度从左到右递增；探针结束后画面回到桌面。
- `-display` 给 0 或 17 时打 `ERROR: -display takes 1..16`，退出码 64；给 1～16 但大于枚举到的显示器个数时判 FAIL，信息写显示器个数。

### -wsicaps

用途：HDR 与 10 位交换链、呈现等待与独占全屏三组取证。程序按五段动作把 DXGI 一侧的返回值原样写出：共享纹理的三种格式与句柄、输出的 HDR 状态、合成交换链的色彩空间与帧统计、窗口交换链的全屏切换、DirectComposition 视觉与窗口链的从属关系。它不判返回值的对错，只判探针自己的基础设施是否完整——五段都执行到各自末尾才 `TEST wsicaps PASS`。换驱动包或换显示布置之后，用同一套动作复查这些事实。

```
mesa\tests\out\arm64\d3d11probe.exe -wsicaps -t 180000                        # 板上（会话 1），缺省 480x270 窗口
mesa\tests\out\arm64\d3d11probe.exe -wsicaps -size 640x360 -t 180000         # 改窗口尺寸
```

- 自成一轮，与其它模式互斥；配 `-warp`、`-luid`、`-t` 与它自己的 `-size`。要交互桌面（会话 1）。看门狗不足 180 秒自动抬高。电脑上不运行：它会开可见窗口，WARP 与开发板无关。
- 建窗口之前设 per-monitor DPI 感知。窗口是无边框置顶窗口，缺省 480×270、居中于主显示器；窗口类背景刷与所有画面都是深灰，先 cloak 再显示。
- 画面（P0，`docs/testing/display-safety.md`）：整段静止。客户区固定深灰 26,26,31，从窗口出现到结束不变；段 E 的合成链画面是 30,30,36，用于截图区分画面属于窗口链还是合成链。段 D 另开一个盖满主显示器的同色窗口，进入与离开全屏各一次，中间停留不少于 3 秒，两遍之间也间隔不少于 3 秒。不换色、不闪烁。
- 五段：
  - A（不开窗口）：`B8G8R8A8_UNORM`、`R10G10B10A2_UNORM`、`R16G16B16A16_FLOAT` 各建一张 256×256 的 `SHARED | SHARED_NTHANDLE`、`RENDER_TARGET | SHADER_RESOURCE` 纹理并取 NT 句柄；再逐个输出取 `IDXGIOutput6::GetDesc1`。
  - B：三种格式各建一条合成交换链（`FLIP_SEQUENTIAL`、2 缓冲、`ALPHA IGNORE`），经 DirectComposition 视觉绑到窗口。色彩空间 0、1、12 各调 `CheckColorSpaceSupport`、`SetColorSpace1` 与 `SetHDRMetaData`（BT.2020、最大母版亮度 600 cd/m²、MaxCLL 600、MaxFALL 400）；交 90 帧，逐帧取 `GetLastPresentCount` 与 `GetFrameStatistics`；停止呈现后 100 ms 与 `DwmFlush` 后各取一次统计；再最小化 30 帧、用第二个同色窗口完全盖住 30 帧。
  - C：对 B 的 8 位合成链调 `SetFullscreenState(TRUE, 主输出)`，并取 `GetFullscreenState` 与 `GetContainingOutput`；进得去就立刻退出。
  - D：盖满主显示器的窗口上建 `FLIP_DISCARD` 与 `FLIP_SEQUENTIAL` 两条窗口链（不带标志）。每遍：前台与键盘焦点、`MakeWindowAssociation`、30 帧、`SetFullscreenState(TRUE)` 与耗时、不调 `ResizeBuffers` 交一次、`ResizeBuffers`、90 帧、停留不少于 3 秒、退全屏、`ResizeBuffers`、30 帧。
  - E：小窗口上让合成链（30,30,36）与窗口链（26,26,31）交接。先绑合成链并交 30 帧；再叠一条窗口链并交 30 帧；`SetContent(NULL)` 加 `Commit` 之后画面换成窗口链；释放窗口链后立即再建一条，`ClearState` 加 `Flush` 之后再建一条；最后重新绑合成链并交 30 帧。每次切换停留不少于 2 秒。

| 选项 | 含义 |
|---|---|
| `-wsicaps` | 开这一步。与其它模式互斥 |
| `-size WxH` | 窗口客户区与合成链尺寸，16～8192，缺省 480×270（`-mpo` / `-mpoyuv` 的缺省是 960×540） |

| 行 | 看什么 |
|---|---|
| `wsicaps A texture <格式>` | `CreateTexture2D`、`QueryInterface(IDXGIResource1)`、`CreateSharedHandle` 的 `HRESULT` 与句柄是否取到 |
| `wsicaps A output[n]` | 设备名、桌面矩形、`bpc`（`BitsPerColor`）、`color_space`（`DXGI_COLOR_SPACE_TYPE`）、`max_luminance`（尼特）与 `GetDesc1` 的 `HRESULT` |
| `wsicaps B <格式> swapchain`、`DirectComposition bind` | 合成交换链与视觉绑定的 `HRESULT` |
| `wsicaps B <格式> color space <N> <名>` | `CheckColorSpaceSupport` 的 `HRESULT` 与 `support` 位、`SetColorSpace1`、`SetHDRMetaData` 的 `HRESULT`；接口取不到时写取接口的返回值，`support` 写 `n/a` |
| `wsicaps frame <n> ...` | 该帧 `GetFrameStatistics` 与 `GetLastPresentCount` 的 `HRESULT` 有变化时写一行，附最后一次呈现号 |
| `wsicaps B ... stats` | `frames`、`gfs_ok`、`first_ok_frame`（首次成功的帧号）、`disjoint`（`0x887a000b` 的次数）、`gfs_fail` 与第一个 / 最后一个失败的 `hr`、`last_present`、`diff_min` / `diff_max`（`PresentCount - GetLastPresentCount`）、`sync_refresh` 的首末值与 `advanced` |
| `wsicaps B ... stop +100 ms`、`stop +DwmFlush` | 停止呈现在 100 ms 与 `DwmFlush` 之后的 `present` 与 `last`，以及各自的 `HRESULT` |
| `wsicaps B ... minimized`、`covered` | 最小化、被完全遮挡时 30 帧的 `Present1` 返回码，以及 `present` / `last` 的前后值与 `advanced` |
| `wsicaps C ...` | `SetFullscreenState(TRUE)`、`GetFullscreenState`、`GetContainingOutput` 的 `HRESULT`（合成交换链按文档应被拒），以及万一进去之后的 `exited` |
| `wsicaps D ...` | 前台与键盘焦点、建链、`MakeWindowAssociation`、窗口段与全屏段的 `Present1` 与统计、`SetFullscreenState(TRUE)` 的 `HRESULT` 与耗时、`fullscreen`、不调 `ResizeBuffers` 的那次 `Present1`、两次 `ResizeBuffers`、退全屏与退全屏后的统计 |
| `wsicaps E ...` | 合成链绑定与首次 30 帧、三条窗口链每一轮的 `CreateSwapChainForHwnd`、`SetContent(NULL)` 与 `Commit`、重新绑定之后 30 帧的 `Present1` 与统计 |
| `wsicaps segments A=.. E=..`、`TEST wsicaps` | 各段是否执行到末尾；五段都为 1 才 PASS。某段因前提缺失没有执行时写 `FAILED` 与原因 |

- 一段内的失败只记 `HRESULT`，不打断后面的段；末行 `RESULT` 的 pass / fail 只反映 `TEST wsicaps` 一项（加选适配器）。

### -sharex

用途：回答运行时承诺的扩展共享组合在本驱动上能不能跨进程共享（[跨进程共享资源的测试](../../../d3d-umd/resources/shared-resources/testing.md)）。D3D11.1 运行时按驱动报的接口向应用承诺 `ExtendedResourceSharing`（见 [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)），承诺为 1 时应用会共享多 mip、多层、更多格式的二维纹理；本探针把每种组合各运行一遍"父进程建、写图样，子进程打开、读回、比对"，给扩展资源共享的实现当上板判据。不建窗口、不画任何东西（只拷贝），会话 0 可运行。

```
mesa\tests\out\arm64\d3d11probe.exe -sharex          # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -warp -sharex      # 电脑上的完整驱动参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t`，与其它模式互斥。看门狗不足 180 s 自动抬高（约 50 项、每项一个子进程）。
- 开头输出一行 `ExtendedResourceSharing=<0|1>`（`CheckFeatureSupport(D3D11_OPTIONS)`）；为 0 时扩展项记 SKIP。
- 每个判据项：父进程建 64x64 纹理、每个子资源经"同格式临时纹理 + `CopySubresourceRegion`"写不同的已知图样（按位拷贝；TYPELESS 用同族有类型格式做拷贝源与 staging），EVENT 查询等 GPU 完，父进程 staging 自校验，然后取句柄（旧式 `GetSharedHandle` 或可继承 NT 句柄 `CreateSharedHandle`）交子进程（内部参数 `-sharexchild`，同一 LUID 适配器自建设备）打开、整张 staging 读回、逐子资源比对。FAIL 行带 step（create / handle / open / stage / compare）、子资源号与 HRESULT 或首个坏像素。

| 项组 | 看什么 |
|---|---|
| `sharex_base` / `sharex_base_nt` | 保证组合（1 mip、1 层、RT+SRV、`DEFAULT`、`MISC_SHARED`），旧式句柄与 NT 句柄各一次，回归现有单 mip 共享 |
| `sharex_mips` / `sharex_array` / `sharex_mips_array` | 7 级 mip / 4 层 / 7 级 x 4 层（`ExtendedResourceSharing` 的扩展项） |
| `sharex_fmt_<格式>` | 扩展格式里非 YUV 的每一种（35 项），1 mip、1 层、无绑定 |
| `sharex_uav` | `BIND_UNORDERED_ACCESS \| BIND_SHADER_RESOURCE` |
| `sharex_genmips` | `MISC_GENERATE_MIPS`；创建方 `GenerateMips` 后 mips >= 1 级按父进程的 FNV-1a 内容哈希比对（sub 0 仍比图样） |
| `sharex_nobind` | 没有绑定标志 |
| `sharex_buffer` | 带 `MISC_SHARED` 的缓冲：只记建成、取句柄、打开的答复，`INFO` 不判（运行时收不收共享缓冲由它回答，结论进 [platform.md](../../../d3d-umd/resources/shared-resources/platform.md)） |
| `sharex_reject_*` | 深度模板 / 多重采样 / `RESOURCE_CLAMP` / 可映射用法 / `TEXTURECUBE` 五种"即使扩展共享为 1 也不能共享"的组合：建资源、取句柄、子进程打开整条链任意一步返回错误即 PASS，三个 HRESULT 都进 TEST 行 |

电脑参照（WARP，`-warp -sharex`，省略适配器枚举与 `child:` 行）：

```
ExtendedResourceSharing=1
TEST sharex_base      PASS
TEST sharex_mips      PASS
TEST sharex_fmt_r32g32b32a32_typeless PASS
TEST sharex_buffer INFO create=0x00000000 handle=0x00000000 open=0x00000000
TEST sharex_reject_ds FAIL step=create hr=0x00000000 handle=0x00000000 open=0x00000000 (shared end to end, no rejection)
TEST sharex_reject_clamp PASS
RESULT pass=46 fail=4 exit=1 fl=11_1 adapter="Microsoft Basic Render Driver"
```

- 四个 FAIL 是运行时的事实，不是探针的错：26100 的运行时对深度模板、多重采样、可映射用法、`TEXTURECUBE` 加 `MISC_SHARED` 在建资源、取旧式句柄、子进程打开三步都不返回错误（`RESOURCE_CLAMP` 例外，建资源即返回 `E_INVALIDARG`）。结论与对驱动的要求记在 [platform.md](../../../d3d-umd/resources/shared-resources/platform.md) 的运行时规则表。
- `sharex_buffer` 三步全 0：这台运行时收带 `SHARED` 的缓冲，同样记进 platform.md。

板上要得到什么：

- `ExtendedResourceSharing=1`（驱动报 D3D11.1 接口后的承诺）；除 `sharex_buffer`（INFO）与 `sharex_reject_*`（链路哪步返回错误都算过）外全部 PASS 才算扩展共享成立。
- 扩展共享实现合入前后各运行一次并对照：合入前扩展项预期 FAIL 在 `step=handle`（驱动退回设备分配、取不到句柄）；合入后扩展项应全 PASS，`sharex_reject_*` 应都在建资源一步返回 `E_INVALIDARG`。
- 板上 `sharex_buffer` 的答复与 WARP 参照对照，写进 [platform.md](../../../d3d-umd/resources/shared-resources/platform.md)；板上若证实运行时不收共享缓冲，OpenCL 由 D3D11 缓冲建对象一项据此不做。
- 用户态日志核对：扩展共享实现合入后 `sharex_mips` 一类应在 UMD 日志看到多 mip 的 `CreateSharedResource` 行；FAIL 项按 TEST 行的 step 对照 [reference.md](../../../d3d-umd/resources/shared-resources/reference.md) 的日志行。

### -displayable

用途：判内核驱动声明的可显示分配能力（`DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport`，dxgkrnl 在用户态能力查询类型 77 合成 `DisplayableSupported`，见[外部规则 › dxgkrnl 的可显示分配](../../../external/dxgkrnl/displayable.md)）。先查 `CheckFeatureSupport(D3D11_FEATURE_DISPLAYABLE)`，再对三种格式各建一张可显示共享纹理、交第二个设备按 NT 句柄打开并清色读回。不建窗口、不上屏，会话 0 可运行。

```
mesa\tests\out\arm64\d3d11probe.exe -displayable            # 板上：自动选 RK3588 适配器
mesa\tests\out\x64\d3d11probe.exe -warp -displayable        # 电脑上的 WARP 参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t`，与其它模式互斥。
- `disp_caps`：能力查询成功即 PASS，打印 `DisplayableTexture=<0|1> SharedResourceTier=<n>` 两项。为 0 时三种格式的项 SKIP（运行时声明该适配器扫不出可显示纹理，建资源不会成功）。
- 每个格式一项：64×64 单 mip、绑定 `RENDER_TARGET`、`MiscFlags = SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE` 的纹理在主设备上建，`IDXGIResource1::CreateSharedHandle` 出 NT 句柄，第二个设备（同一 LUID 适配器自建，FL 11_1→10_0）按 `ID3D11Device1::OpenSharedResource1` 打开、`ClearRenderTargetView` 成该格式专有的已知色、EVENT 等完后整张 staging 读回逐像素比对（容差 ±1 LSB）。FAIL 行带 step（create / handle / open_device / open / rtv / clear / wait / readback）与 HRESULT 或首个坏像素。

| 项 | 格式与期望色 | 看什么 |
|---|---|---|
| `disp_b8g8r8a8` | `B8G8R8A8_UNORM`，RGBA(0x20,0x40,0x80,0xFF) | 三种格式里只有这一种在内核能扫描（换算格式 21）：板上它的内核 `surf alloc` 行应是光圈段，用户态 `alloc2 Flags=0x1`、私有标志 0x21 |
| `disp_r16g16f` | `R16G16B16A16_FLOAT`，清 (0.25, 0.5, 0.75, 1.0)，按半精度逐通道比 | 换算格式不能扫描，用户态的分类把它按普通共享建（UMD 日志有 `displayable candidate built as plain shared` 一行：分配私有标志 0、`alloc2 Primary=1`），内核放普通共享的段 1、集合 0x1、报 `CpuVisible`。`Primary` 位不能缺——dxgkrnl 对带 `SharedDisplayable` 的建分配要求它，缺它建分配回 `0x80070057` 且不到内核驱动 |
| `disp_r10g10a2` | `R10G10B10A2_UNORM`，清 (0.25, 0.5, 0.75, 1.0)，按 10 位打包位逐通道比 | 同上 |

电脑上的原文（NVIDIA RTX 4070 SUPER，`-luid 0:140fe -displayable`；省略适配器枚举）：

```
DisplayableTexture=1 SharedResourceTier=3
TEST disp_caps      PASS
DISPLAYABLE b8g8r8a8 PASS step=readback hr=0x00000000 fl=11_1
TEST b8g8r8a8       PASS
DISPLAYABLE r16g16f PASS step=readback hr=0x00000000 fl=11_1
TEST r16g16f        PASS
DISPLAYABLE r10g10a2 PASS step=readback hr=0x00000000 fl=11_1
TEST r10g10a2       PASS
RESULT pass=6 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

WARP（`-warp -displayable`）声明 `DisplayableTexture=0`（电脑实测，本机 WARP 不支持可显示纹理），三种格式的项 SKIP：

```
DisplayableTexture=0 SharedResourceTier=3
TEST disp_caps      PASS
    DisplayableTexture=0: the three texture items SKIP (the runtime says the adapter cannot scan out displayable textures)
TEST b8g8r8a8       SKIP
TEST r16g16f        SKIP
TEST r10g10a2       SKIP
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

板上要得到什么：`DisplayableTexture=1`（内核驱动声明了能力、开关 `Displayable` 非 0 时），三种格式的项 PASS、读回一致；内核日志里 `disp_b8g8r8a8` 那张的 `surf alloc` 行是 `seg 2 sets r/w 2`，另两种是段 1。开关 `Displayable` 设 0 重启 GPU 设备后，`DisplayableTexture=0`、三种格式的项 SKIP（对照）。

曾出现过的失败样式（用户态驱动报可显示位之前，开发板实测）：`disp_r16g16f` 与 `disp_r10g10a2` 都是 `FAIL step=create hr=0x8007000e`（`E_OUTOFMEMORY`），UMD 日志没有这两种格式的建资源行、内核日志没有它们的建分配——请求在运行库的校验层被拒（判据是格式能力里的 `D3DWDDM3_0DDI_FORMAT_SUPPORT_DISPLAYABLE` 位，见[共享资源 › design.md](../../../d3d-umd/resources/shared-resources/design.md)的"格式能力报可显示位"一节）。复测时见到这种行说明 UMD 还是没有报位。

另一种失败样式（用户态已报告该格式的可显示位、但建法不置 `Primary` 位，开发板实测）：两种格式仍是 `FAIL step=create`，HRESULT 换成 `0x80070057`（`E_INVALIDARG`）。UMD 日志有这两种格式的 `CreateResource present/primary` 行与 `displayable candidate built as plain shared` 行，后一行里 `alloc2 Primary=0`，再跟两行 `pfnAllocateCb failed hr=0x80070057` 与 `alloc2 Flags=0x0 … priv flags 0x0`；内核日志里这两种格式没有任何建分配行——建分配在 dxgkrnl 的 `DXGDEVICE::OpenResourceObject` 被拒，没有回调到内核驱动（要求见[外部规则 › dxgkrnl 的可显示分配](../../../external/dxgkrnl/displayable.md)）。复测时见到这种行说明 UMD 的 `Primary` 位没置上。

第三种失败样式（`Primary` 位已置、但分配源号按原样写了运行库描述里的无效值，开发板实测）：三种格式全部 `FAIL step=create hr=0x8007000e`。UMD 日志里 `alloc2 Flags=0x1 VidPnSourceId=4294967295`、`pPrimaryDesc … VidPnSourceId=4294967295`（运行库的"适配器主源"查询给不出主源时的回答，板上两次会话分别返回过 0 与 4294967295），内核日志没有这三种格式的建分配行——建分配在 dxgkrnl 的 `DXGDEVICE::CreateAllocation` 预遍历被拒（带 `Primary` 的分配要求源号小于设备源数，见[外部规则 › dxgkrnl 的可显示分配](../../../external/dxgkrnl/displayable.md)）。修法后的用户态对这种描述多一行首次原因 `pPrimaryDesc VidPnSourceId=4294967295 is not a valid source id …`；复测时见到 `alloc2 VidPnSourceId=4294967295` 说明源号换算没生效。

### -stereo

用途：查系统与现包对立体显示（stereo 3D，帧封装）的开放情况——窗口化立体开关、各输出口的立体显示模式、两层纹理数组的跨进程共享；带 `-fullscreen` 时在有立体模式的输出口上试建直接全屏的立体交换链。全走 DXGI 公开接口：`IDXGIFactory2::IsWindowedStereoEnabled`、`IDXGIOutput1::GetDisplayModeList1`（带 `DXGI_ENUM_MODES_STEREO`）、`DXGI_SWAP_CHAIN_DESC1.Stereo` [SDK: shared/dxgi1_2.h:1232-1265、1687-1693]。不带 `-fullscreen` 时只查询、不开窗口，会话 0 可运行；带 `-fullscreen` 时要交互桌面（会话 1）。

```
mesa\tests\out\arm64\d3d11probe.exe -stereo                    # 板上：只查询
mesa\tests\out\arm64\d3d11probe.exe -stereo -fullscreen        # 板上：查询 + 全屏立体交换链一项
mesa\tests\out\x64\d3d11probe.exe -warp -stereo                # 电脑上的 WARP 参照
```

- 自成一轮；只配 `-warp`、`-luid`、`-t` 与它自己的 `-fullscreen`，与其它模式互斥。
- 判据口径与 `-wsicaps` 相同：PASS / FAIL 只反映探针自己的基础设施（工厂、窗口、视图、子进程管道）有没有执行完，被测调用的 HRESULT 一律是数据——系统拒绝立体也是回答，不是失败。没有任何输出口有立体模式时 `fullscreen` 一项打 `SKIP`（`reason=no_stereo_modes`）；有立体模式但 `CreateSwapChainForHwnd` 失败时也打 `SKIP`（`reason=create_failed`），不计 pass / fail。
- 四项各一行 `D11P-STEREO <名> …`；`modes` 一项在每个输出口后另有 `modes_disabled` 与 `kmt` 两行，只记录、不判，不计 pass / fail：

| 项 | 干什么 | 看什么 |
|---|---|---|
| `windowed_enabled` | 打 `IsWindowedStereoEnabled` 的值（系统级开关，0/1） | 板上事实记录；电脑参照一般为 0 |
| `modes` | 逐个输出口打 `GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO)` 的 HRESULT、条数、其中 `Stereo=TRUE` 的条数与前 8 条（`宽x高@分子/分母`，立体模式带 `+s`）；适配器没有输出口时打 `outputs=0`、这项按 SKIP 计（`reason=no_outputs`） | `stereo=` 非 0 说明该口列出的模式里有立体模式；帧封装一般是 1920x2205@24（1920×1080 加 45 行消隐）一类 |
| `modes_disabled` | 同一口加 `DXGI_ENUM_MODES_DISABLED_STEREO` 再取一次 `GetDisplayModeList1`，打 HRESULT、条数与 `stereo=` 条数 | 系统立体开关为 0 时 DXGI 只在带这一位时列出立体模式（依据为 dxgi 的反汇编，见[立体 3D 的平台事实](../../../display/topology/stereo/platform.md#系统开放立体模式的条件)的"DXGI：系统立体开关"一节）；`modes` 为 0 而这一行非 0，说明模式表里有立体模式、系统开关未开，判定见[立体 3D 的平台事实](../../../display/topology/stereo/platform.md#对开发板读数的判定) |
| `kmt` | 同一口按设备名经 `D3DKMTOpenAdapterFromGdiDisplayName` 取 VidPN 源号，打 `D3DKMTGetDisplayModeList` 的条数、`Flags.Stereo` 为 1 的条数与 `IDXGIOutput6::GetDesc1` 的 `ColorSpace`；行格式 `D11P-STEREO kmt output=<n> device="<名>" source=<源，打开适配器失败时为 -> open=0x<状态> list=0x<状态> count=<n> stereo=<n> colorspace=<值> hdr=<0\|1>` | dxgkrnl 一层的模式表：`stereo` 非 0 且 `hdr=0` 是驱动能保证的部分；`hdr=1`（色彩空间为 `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`）时 dxgkrnl 去掉立体模式，先关闭该显示器的 HDR 再取 |
| `array_share` | 建 64×64 两层数组纹理（B8G8R8A8、RT\|SRV、`MISC_SHARED\|SHARED_NTHANDLE`），`CreateSharedHandle` 取 NT 句柄，子进程（同一 LUID 自建 FL 11_1→10_0 设备）`OpenSharedResource1` 打开；建纹理、取句柄、打开三个 HRESULT 只记录 | 核 WDDM 1.2 要求的两层纹理数组跨进程共享现包能不能打开；电脑上 NVIDIA 与 WARP 的 `open` 都是 `0x00000000` |
| `fullscreen` | 只在带 `-fullscreen` 时运行：挑第一个有立体模式的输出口，建盖住它的无边框窗口（出现即是深灰），`CreateSwapChainForHwnd` 建直接全屏的立体交换链（`Stereo=TRUE`、2 缓冲、`FLIP_SEQUENTIAL`，尺寸、刷新率、扫描序与缩放照选中的立体模式，优先宽高等于该口桌面分辨率的一条），左层（层 0）清深灰 `(0.15,0.15,0.15)`、右层（层 1）清深青 `(0.10,0.25,0.25)`，呈现 120 帧（24 Hz 立体模式约 5 秒）不换色，`SetFullscreenState(FALSE)` 退出全屏后收尾 | `create` / `present` / `exit_fs` 三个 HRESULT 与 `frames` 帧数全记一行；无法创建交换链（系统未进入立体）也是要记录的回答 |

画面（只 `-fullscreen`）：两块静止的低对比纯色——左眼深灰、右眼深青，120 帧全程不换色、不闪烁（P0 防闪烁规则）。裸眼看是一块暗色；快门眼镜下两眼各见一色。全屏进出各一次。窗口类背景刷与左层深灰接近，窗口出现到进全屏之间不出现白底；收尾先隐藏窗口再释放交换链。

电脑上的原文（WARP，`-warp -stereo`，省略适配器枚举与步骤行；WARP 没有输出口，数组纹理的跨进程共享一项仍然执行）：

```
D11P-STEREO windowed_enabled value=0
TEST stereo_windowed PASS
D11P-STEREO modes outputs=0 (the selected adapter has no outputs) SKIP reason=no_outputs
TEST stereo_modes   SKIP
    child pid=33284 deadline=8000 ms exit=0x0
    child: STEREOCHILD open=0x00000000 step=open_shared_resource1 hr=0x00000000 fl=11_1
D11P-STEREO array_share create=0x00000000 handle=0x00000000 open=0x00000000
TEST stereo_array_share PASS
RESULT pass=4 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

电脑上的原文（NVIDIA RTX 4070 SUPER，`-luid 0:126c9 -stereo`；本机没有立体显示器，277 条模式里 `stereo=0`。`modes_disabled` 与 `kmt` 两行取自 1.48 版的另一次运行，适配器 LUID 随开机变为 `0:1400c`，其余各行与那次相同）：

```
D11P-STEREO windowed_enabled value=0
TEST stereo_windowed PASS
D11P-STEREO modes output=0 device="\\.\DISPLAY1" hr=0x00000000 count=277 stereo=0 first8=640x480@60/1,640x480@100/1,640x480@100/1,640x480@120/1,640x480@120/1,640x480@59940/1000,640x480@119880/1000,640x480@119880/1000
D11P-STEREO modes_disabled output=0 device="\\.\DISPLAY1" hr=0x00000000 count=277 stereo=0
D11P-STEREO kmt output=0 device="\\.\DISPLAY1" source=0 open=0x00000000 list=0x00000000 count=9792 stereo=0 colorspace=0 hdr=0
TEST stereo_modes   PASS
D11P-STEREO array_share create=0x00000000 handle=0x00000000 open=0x00000000
TEST stereo_array_share PASS
RESULT pass=5 fail=0 exit=0 fl=11_1 adapter="NVIDIA GeForce RTX 4070 SUPER"
```

板上要得到什么：四项 PASS（或 `fullscreen` 的 SKIP）；注入带 3D 的 EDID 后，驱动一侧看 HDMI 输出口的 `kmt` 行 `stereo` 非 0 且 `hdr=0`；`modes` 行 `stereo=` 非 0 还要求系统立体开关为 1，开关为 0 时 `modes` 为 0 而 `modes_disabled` 非 0，记"系统未开放立体"，不记驱动失败；`array_share` 的三个 HRESULT 是"开发板事实"要的回答。带 `-fullscreen` 且 `stereo=` 非 0 时，`fullscreen` 一行给出 `CreateSwapChainForHwnd` 与 `Present` 的返回值——板上第一次运行时系统多半还没有进入立体的路径，`create` 记下的错误码就是事实；画面静止约 5 秒后退出全屏。

### 长时窗口

用途：原地升级驱动时长时间开着一个静止的 D3D11 窗口。新包的用户态驱动接管后，旧设备会被移除；程序收到移除后释放全部对象，用同一适配器重建设备与交换链，继续画到给定秒数，用来证明升级后设备能恢复。要交互桌面（会话 1）。画面规则见[测试画面的防闪烁规则](../../display-safety.md)。

```
mesa\tests\out\arm64\d3d11probe.exe -longwin 120                     # 板上：运行 120 秒
mesa\tests\out\arm64\d3d11probe.exe -longwin 120 -winsize 640x480    # 板上：指定客户区尺寸
mesa\tests\out\x64\d3d11probe.exe -warp -longwin 5 -winsize 640x480  # 电脑参照
```

- 自成一轮，与其它模式互斥；只配 `-warp`、`-luid`、`-winsize`、`-t` 与通用的 `-fl10`。秒数取 1～86400，缺省不启动该模式（`d3d11probe.c` 的 `run_longwin`）。
- 窗口与画面同 `-window`：置顶窗口在 (64,64)，窗口类背景刷是深灰 404040，先 cloak 再显示，窗口出现时就是深灰；缺省客户区 256×256，`-winsize` 可改。交换链是 BitBlt 模型（`B8G8R8A8`、2 缓冲、`DISCARD`）。
- 画面完全静止：固定深灰底 0.10,0.10,0.12（显示值约 26,26,31），左上四分之一视口里一个固定青绿三角 0.00,0.80,0.70（约 0,204,179）。每帧清同一底色、画同一个三角、`Present(1,0)`，帧间睡约 16 ms 并泵消息；不渐变、不按帧换色，符合 P0 防闪烁规则。
- 设备移除与重建：`Present` 或常量缓冲的 `Map` 返回 `DXGI_ERROR_DEVICE_REMOVED` / `DXGI_ERROR_DEVICE_RESET`，或 `GetDeviceRemovedReason()` 报这两个值时，打印调用名、HRESULT 与原因，释放旧对象；每次重建都新建 DXGI 工厂并重新枚举适配器，按名称含 `RK3588` 且 `VendorId=0x50434b52` 识别本驱动，不沿用旧 LUID。按原特性级别重建设备、交换链与 kit，重画一帧后继续。每次失败写 `longwin rebuild N attempt K: <步骤> hr=...`，每 250 ms 重试，最多 15 s；画面与每秒心跳行不变（`longwin_rebuild`、`longwin_rebuild_attempt`）。
- 时间与看门狗：按 QPC 墙钟运行到指定秒数；最后一帧成功后才收尾。运行到指定秒数后最多再等 15 s 交出一帧，之后按最后一帧失败收尾（设备被反复移除时不会无法结束，也不会等看门狗杀掉）。看门狗不足 120 秒加秒数时自动抬高，120 秒不会被缺省 20 秒杀掉。
- 收尾同 `-window`：窗口至少显示 1 秒，先隐藏再释放交换链与 D3D 对象。

电脑上的原文（WARP，`-warp -longwin 5 -winsize 640x480`，省略适配器枚举与部分步骤行）：

```
NOTE: -t 20000 ms too tight for -longwin (5 s); watchdog raised to 125000 ms
TEST device_created PASS
    longwin window 640x480 at (64,64), picture background=0.10,0.10,0.12 triangle=0.00,0.80,0.70 in the top-left quarter, static, 5 s wall clock
    longwin removals=0 rebuilds=0 rebuild_failures=0 frames=161
    longwin last_frame=ok
TEST longwin        PASS
RESULT pass=3 fail=0 exit=0 fl=11_1 adapter="Microsoft Basic Render Driver"
```

| 行 | 看什么 |
|---|---|
| `longwin t=… s frames=…` | 每秒一行的心跳：已运行的秒数、成功交出的帧数、窗口尺寸、设备移除与重建计数 |
| `longwin removal N: <调用> hr=… GetDeviceRemovedReason=…` | 第 N 次设备移除：哪个调用返回、HRESULT 与设备移除原因 |
| `longwin rebuild N attempt K: <步骤> hr=...` | 一次重建尝试失败；每 250 ms 重试，最多 15 s，成功后另有 `longwin rebuild N ok`，最终仍失败时写 `longwin rebuild N failed` |
| `longwin removals=… rebuilds=… rebuild_failures=… frames=…` | 移除次数、重建成功次数、重建失败次数与成功交出的帧数 |
| `longwin last_frame=ok` / `failed` | 最后一帧是否成功交出 |
| `TEST longwin` | 重建都成功、最后一帧成功且至少交出过一帧才 PASS |

- 判据：`removals == rebuilds`、`rebuild_failures == 0`、最后一帧成功、`frames > 0`。没有设备移除时重建 0 次算通过；一帧都没交出去、重建失败或最后一帧失败都判失败。`RESULT` 只多这一项，其它模式的项数不变。
- 电脑上 `-warp -longwin 5` 没有设备移除，`removals=0 rebuilds=0`，`TEST longwin PASS`。

板上要得到什么：

- 原地升级期间运行 `-longwin 120`，输出里 `removals` 与 `rebuilds` 各至少 1，并且 `rebuild_failures=0`、`last_frame=ok`，末行 `RESULT ... fail=0 exit=0`。
- Linkr 截图：窗口在 (64,64)，深灰底，左上四分之一是青绿三角，其余四分之三是深灰底；升级前后画面不变，没有白底。

## capprobe

用途：截一块显示器并逐帧判读，核对截屏与录屏在直接翻转、独立翻转、多平面叠加与独占全屏下的画面。被截的画面由 `d3d11probe` 的可见模式产生；本程序在另一个进程里截屏，与会议软件、OBS 的用法相同。它不建窗口、不画任何东西，屏上的内容由被截的程序决定。

五种截法由 `-method` 选：

| 截法 | 做法 |
|---|---|
| `dda` | 桌面复制。设备建在拥有目标显示器输出的适配器上，`IDXGIOutput5::DuplicateOutput1` 的格式表只给 `DXGI_FORMAT_B8G8R8A8_UNORM`；取不到 `IDXGIOutput5` 时退 `IDXGIOutput1::DuplicateOutput`。每次 `AcquireNextFrame(-every)`，超时计一次 `timeouts`；`DXGI_ERROR_ACCESS_LOST` 时释放并重建一次，之后再次丢失即判失败。`LastPresentTime` 与 `AccumulatedFrames` 都为 0 的帧只有指针更新，桌面图像与上一帧相同，不进判读（计 `timeouts`）。 |
| `wgc` | Windows.Graphics.Capture。`RoInitialize(RO_INIT_MULTITHREADED)` 之后经激活工厂取 `IGraphicsCaptureItemInterop`，`CreateForMonitor` 建 item；设备经 `CreateDirect3D11DeviceFromDXGIDevice` 交给 `Direct3D11CaptureFramePool::CreateFreeThreaded`（`B8G8R8A8UIntNormalized`、2 帧）；`CreateCaptureSession`、`StartCapture` 之后每 `-every` 毫秒 `TryGetNextFrame` 一次，取到帧经 `IDirect3DDxgiInterfaceAccess::GetInterface` 取 `ID3D11Texture2D`。光标采集关闭，`IsBorderRequired` 也设为假，取不到这两个接口或设置失败只记录。系统只在桌面画面更新时产生新帧，桌面静止时这一支的帧数很少。 |
| `gdi` | `GetDC(NULL)` 加 `BitBlt` 到 32 位自上而下的 DIB 段，作对照。 |
| `rec` | 录屏。Windows.Graphics.Capture 的会话与 `wgc` 方式共用；每 `-every` 毫秒取一帧，按 BT.709 限幅换成 NV12，交给 Sink Writer 编成 H.264 写进 MP4，再用 Source Reader 读回解码后的帧核对首末两帧。见下文"`-method rec`：录屏"。 |
| `wb` | 画面回读。按 `-display` 的显示器找到活动路径的目标号（即端口号），经管理级 + Level 2 的 Escape 0xE10 让 VOP2 写回通道取一帧，分块读回后按 scene、motion 或 hdr10 判读。证明的是叠加之后、后处理之前的图层内容与叠加结果，不是线上的位深与信息帧。见下文"`-method wb`：画面回读"。 |

`-seconds` 从取第一帧之前起算，不含建设备与建截屏会话的时间。进入取帧之前打一行 `capprobe capture starts, setup took <毫秒> ms`，`CAPFRAME` 行的 `t_ms` 从这一行起算。开发板实测 `dda` 的建设备加建会话超过 1 秒。

`-every` 既是等帧的超时，也是两帧之间的间隔。桌面刷新快时 `dda` 取到帧后睡 `-every` 毫秒，不让判读占满 CPU。

判读区域用虚拟桌面坐标，帧的 (0,0) 是所选显示器的左上角。给出的区域先减去显示器原点，再裁到帧内；区域全在帧外时这一帧判 `other`，原因串是 `judge region lies outside the frame`。

判读规则与场景画面的颜色见 `cap_judge.h` 的文件头，摘要如下：

- 场景画面是 `d3d11probe` 的固定深灰底与一个 48×48 青绿方块，8 位取值 26,26,31 与 0,204,179。
- 底色像素：三通道与 26,26,31 各差不超过 4；方块像素：与 0,204,179 各差不超过 6；黑像素：三通道都不超过 4。容差按 YUV 路径往返后的误差取。
- `black`：黑像素占判读区域 99% 以上。
- `app`：底色像素占（区域减方块外接框）的 90% 以上，方块像素 1,152～3,456 个，外接框两边各在 40～56 像素之间。
- `stale`：底色像素不到区域的 10%，且不是 `black`。
- `other`：其余情形，含判读区域在帧外。
- 期望为桌面（`-expect none`）时只认 `black`，其余帧一律 `other`：桌面内容没有固定颜色，按颜色分类没有意义。
- 一次运行通过：判读帧不少于 `-minframes`、`black` 为 0、`app` 占判读帧的 95% 以上。`-expect none` 时只判前两条。

```
mesa\tests\out\arm64\capprobe.exe -method dda -seconds 5                 # 板上：主显示器，整个显示器，场景画面
mesa\tests\out\arm64\capprobe.exe -method wgc -display 2 -region 480,270,960,540
mesa\tests\out\arm64\capprobe.exe -method gdi -seconds 2 -expect none    # 桌面场景：只判帧数与黑帧
mesa\tests\out\arm64\capprobe.exe -method dda -seconds 3 -minframes 1    # 独占全屏只有一帧
mesa\tests\out\arm64\capprobe.exe -method dda -track vkswap -seconds 8 -every 50   # 跟踪 vkswap 的灰块
mesa\tests\out\x64\capprobe.exe -selftest                                 # 电脑：用合成缓冲核判读函数
```

| 选项 | 含义 |
|---|---|
| `-method dda\|wgc\|gdi\|rec\|wb` | 截法，必给 |
| `-display N` | 显示器序号，1～8，与程序打印的 `capprobe monitor[n]` 一致；缺省主显示器。`wb` 用它找活动路径，目标号即端口号 |
| `-seconds S` | 截取的秒数，1～3600，缺省 5；`rec` 缺省 10；`wb` 不用 |
| `-every MS` | 等帧超时与两帧之间的间隔，1～10000 毫秒，缺省 100；`rec` 缺省 16；`-track` 时只作等帧超时，取到帧之后不睡；`wb` 时是两次取帧之间的间隔 |
| `-region x,y,w,h` | 判读区域，虚拟桌面坐标；缺省整个显示器。`rec` 用它作为首末帧判读区域；`wb` 先减显示器原点、再按写回输出尺寸换算 |
| `-expect scene\|none\|motion\|hdr10` | `scene`（缺省）判场景画面，`none` 只判帧数与黑帧；`rec` 不接受；`motion` 与 `hdr10` 只对 `wb` |
| `-minframes N` | 通过所需的最少判读帧数，缺省 10；`-track` 时是认出灰块的最少帧数；`rec` 时是最少写入帧数；`wb` 不用 |
| `-dump <前缀>` | 每种结论的第一帧存成 `<前缀>-<结论>.png`（WIC 编码，整个帧，不裁判读区域）；`-track` 时的名字见下文；`wb` 存每一次取帧为 `<前缀>-<序号>.png`；`rec` 不接受 |
| `-luid <hi>:<lo>` | 用这个 LUID 的适配器（只对 `dda` 与 `wgc`）；该适配器没有所选显示器的输出时报错退出。`rec` 与 `wb` 不接受 |
| `-maxlost N` | 只对 `dda`（含 `-track`）：`DXGI_ERROR_ACCESS_LOST` 之后最多重建几次，0～8，缺省 8；0 表示第一次失效即停（`TEST` 行 `lost=1`）。用于只读诊断：开发板上 HDR 打开时每建一次桌面复制 dwm 就重建一次设备、两块屏各黑一次，连续重建会反复黑屏 |
| `-port P` | 只对 `wb`：直接指定端口号 0～1，不使用显示器的目标号；没有 `-display` 时按适配器描述选适配器 |
| `-count K` | 只对 `wb`：一次运行的取帧数，1～1000，缺省 1；`-expect motion` 至少 3 |
| `-center` | 只对 `wb`：方块中心与判读区域中心每轴不超过 2 像素（`scene` 与 `motion`） |
| `-track <类名>` | 只与 `-method dda` 同用：跟踪这个类名的窗口客户区里的灰块，判有没有回退 |
| `-wait S` | 等 `-track` 的窗口出现的秒数，1～120，缺省 20 |
| `-speed PX` | `-track` 判回退用的灰块速度（窗口像素/秒），1～10000，缺省 240（`vkswap.c` 的 `MARK_SPEED_PX_S`）；按显示器 DPI / 窗口 DPI 换成帧里的像素 |
| `-side PX` | `-track` 判回退用的灰块边长（窗口像素），8～1024，缺省 48（`vkswap.c` 的 `MARK_SIDE`）；按显示器 DPI / 窗口 DPI 换成帧里的像素 |
| `-encoder sw\|hw` | 只对 `rec`：`sw`（缺省）用系统软件 H.264 编码器，`hw` 要求本项目的 `Microsoft AVC DX12 Encoder HMFT` |
| `-input cpu\|gpu` | 只对 `rec`：`cpu`（缺省）把 NV12 系统内存样本交给 Sink Writer；`gpu` 把每帧拷进探针自己的纹理、按 RGB32 DXGI 表面缓冲写出（要与 `-manager d3d11` 同用；`-encoder sw` 时是 `sw-gpu`，`-encoder hw` 时是 `hw-gpu`） |
| `-manager none\|d3d12\|d3d11` | 只对 `rec`：`sw` 缺省 `none`，`hw` 缺省 `d3d12`，`-input gpu` 缺省 `d3d11`。`-input gpu` 配 `-manager none` 或 `d3d12` 是以 4 退出的用法错误 |
| `-save <文件>` | 只对 `rec`：MP4 的路径，缺省 `%TEMP%\capprobe-rec-<进程号>.mp4`，结束删除 |
| `-enum` | 只对 `rec`：列出系统按排序枚举到的硬件与软件 H.264 编码器，只记录 |
| `-apprec` | 只对 `rec`：读系统录制状态（`Windows.Media.AppRecording.AppRecordingManager`），只记录 |
| `-selftest` | 用合成缓冲核判读与汇总函数，不截屏 |

逐帧行与汇总行：

| 行 | 看什么 |
|---|---|
| `CAPFRAME method=… n=… t_ms=… verdict=… bg=… block=… black=…` | 一帧的结论、底色与黑像素占判读区域的百分数、方块外接框（帧内坐标；没有方块时 `block=none`）。`app` 帧每 10 帧打一行（第 1、11、21…帧），其余每帧都打。`other` 另带 `reason=` |
| `capprobe timing frames=… copy_to_staging_and_map_ms=… copy_out_ms=… judge_ms=…` | `dda` 与 `wgc` 读回各步的累计毫秒：把帧拷到 `STAGING` 纹理并映射、把映射整幅拷到普通内存、判读（含存 PNG）。在 `TEST` 行之前打印一行，`gdi` 不打印。判读不直接读映射返回的内存：先按行整块拷出再判读 |
| `TEST cap_<method> PASS\|FAIL\|SKIP frames=… app=… black=… stale=… other=… timeouts=… lost=… reason=…` | 一次运行的汇总。`timeouts` 是等不到新帧的次数（含桌面图像没有更新的帧），`lost` 是桌面复制会话失效的次数。失败时 `reason` 是 `too few frames`、`black frames present`、`app frames below 95%` 或接口错误。`SKIP` 的 `reason` 写出失败的调用、HRESULT 与判断 |
| `RESULT pass=… fail=… skip=… exit=…` | 末行。一次运行只有一项 |

| 退出码 | 含义 |
|---|---|
| 0 | 通过 |
| 1 | 判读失败 |
| 2 | 会话或接口不可用：没有交互桌面、`DuplicateOutput` 回 `E_ACCESSDENIED`、Windows.Graphics.Capture 不受支持、帧格式既不是 `B8G8R8A8_UNORM` 也不是 `R16G16B16A16_FLOAT`（`-track` 时） |
| 4 | 用法错误 |

适配器、输出与设备先各打一行：`capprobe adapter[n]` 写说明与 LUID，`capprobe output[n]` 写设备名、尺寸与桌面坐标，`capprobe D3D11CreateDevice fl=…` 写每次建设备的返回码。帧的格式不是 `DXGI_FORMAT_B8G8R8A8_UNORM` 时（HDR 桌面或运行时换过格式的表面）这一项 `SKIP`，`reason` 写出格式号。

电脑上的原文（1920×1080，`-seconds 5 -expect none`，省略适配器与逐帧行）：

```
CAPFRAME method=dda n=38 t_ms=4899 verdict=other bg=0.0 block=none black=0.0
TEST cap_dda PASS frames=38 app=0 black=0 stale=0 other=38 timeouts=1 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
```

```
CAPFRAME method=wgc n=36 t_ms=4934 verdict=other bg=0.0 block=none black=0.0
TEST cap_wgc PASS frames=36 app=0 black=0 stale=0 other=36 timeouts=1 lost=0 reason=none
RESULT pass=1 fail=0 skip=0 exit=0
```

- 从启动到第一帧约 0.6 秒（建设备、建会话与第一帧的读回），帧间隔约 `-every` 毫秒加一次读回与判读的时间。电脑负载高时帧数明显减少，`-seconds 2` 可能不足 10 帧（判 `FAIL reason=too few frames`）。
- 桌面静止时 Windows.Graphics.Capture 只在画面更新时出帧：电脑上 5 秒内得到的帧数随桌面变化而定，短时间可能一帧都没有（缺省 `-minframes 10` 会判 `FAIL reason=too few frames`）。板上的场景程序在动，帧数由画面更新决定；桌面场景的判据由 `capture-check.ps1` 按场景给 `-minframes`。
- 电脑上桌面不是场景画面，`-expect scene` 判 `other`，只用来确认接口可用；颜色判据以板上为准。
- `-selftest` 共 104 项：14 个判读用例（标准场景、底色的两个容许端点、超容差、全黑与临界、桌面色、两种越界方块、方块在区域外、区域裁剪与区域在帧外、宽行距）、5 个汇总用例、4 个帧信息用例、1 个桌面复制重建的预期错误用例（`dda-recreate-expected`）、9 个跟踪判回退用例与 14 个认灰块用例（见下文 `-track` 一节）、18 个录屏用例（BGRA→NV12 的四个颜色、首末帧对照的位移 0/2/3 像素、读回计数的相等与差 1、写入 9 帧、变换链与编码器列举行的格式、未知类别名、三种组合的用法校验），以及 39 个画面回读用例（区域换算的四种与两个 NULL 入参、逐行判定的通过/一条线/两条线、居中的通过与偏 3 像素、连拍的先动后停通过/一直不动/一直在动/回退/纵坐标末两帧变化/纵坐标偏 3 像素/一个 NULL 入参、HDR10 的四种与两个 NULL 入参、取帧几何的三种、原因码处置的十种与两个名字），末行 `RESULT pass=104 fail=0 skip=0 exit=0`。

板上要得到什么：

- 场景与截法的组合由 `capture-check.ps1` 运行；本程序单独运行时，末行 `RESULT pass=1 fail=0 skip=0 exit=0`、`TEST cap_<method> PASS`，且 `black=0`。
- 场景画面的判读区域按场景给：`mpo`、`mpoyuv`、`dswap` 用窗口所在的 960×540 区域，`dflip`、`fsfront` 与 `desktop` 用整个显示器。
- `fsfront` 的画面是整屏底色、没有方块，本程序用 `-expect none` 只判帧数与黑帧；`capture-check.ps1` 另读每帧 `CAPFRAME` 行的 `bg`，每一帧都不低于 90 才判通过，否则 `reason=scene colour below 90% in <m> of <n> frame(s) (lowest bg=<最低值>)`。90 取本程序判 `app` 帧的底色占比门槛。每一行 `CAPFRAME` 都算一帧，没有 `bg=` 或被截断的帧行按未达门槛计。
- `capture-check.ps1` 的内核日志增量只把 W、E 两级、以驱动报事件时的固定前缀开头的行计为页错误与超时恢复。判法在公共库 `tools\lib\kernel-faults.ps1`（与 `d9-apps.ps1`、`d11-apps.ps1`、`d12-apps.ps1`、`x8-run.ps1` 共用；板上放在脚本所在目录的 `lib\` 下），前缀逐条取自驱动的日志格式串，含 GPU、显示的 vop_mmu（`vopmmu: grp<n> fault: `、`vopmmu: page fault storm: `）与视频引擎各单元的页错误行，以及单引擎复位 `tdr: ResetEngine`；全表见[截屏与录屏的测试 › capture-check.ps1 的判读](../../../d3d-umd/present/screen-capture/testing.md#capture-check.ps1%20的判读)。换出钩子的说明行 `I pg ... evict hook: ... (an MMU fault on the reservation goes to the page-fault path) ...` 与 `W hwq: resume ...` 的计数行写到这些词，但不是事件，不算。
- 失败时给 `-dump`，第一种失败结论的 PNG 存在前缀所在目录，看底色、方块位置与黑帧；`reason` 指出的原因与同一时段的驱动日志、dwm 日志对照。
- 第二个口：`-display 2`，判读区域按第二个口的桌面坐标给。

### `-method rec`：录屏

用途：把取到的帧编成 H.264 写进 MP4，再用 Source Reader 读回解码后的帧核对，证明本驱动的录屏链路——Windows.Graphics.Capture 取帧、Media Foundation 编码、写 MP4、读回——可用。取帧的会话与 `wgc` 方式相同（帧池格式 `B8G8R8A8UIntNormalized`、2 帧），建立与关闭共用同一对函数。本方式不建窗口、不画任何东西：画面由被截的程序产生。

四种组合由 `-encoder`、`-input` 与 `-manager` 选：

| 组合 | 编码器 | 编码器拿到的输入 | 设备管理器 | 用途 |
|---|---|---|---|---|
| `sw-cpu`（`-encoder sw`，缺省） | 系统软件 H.264 编码器 | 系统内存的 NV12 样本 | 不给 | 基线：证明取帧、Sink Writer 与写文件本身可用 |
| `sw-gpu`（`-input gpu`） | 系统软件 H.264 编码器 | 探针自己的纹理池里的帧，包成 RGB32 的 DXGI 表面缓冲 | D3D11 | 走真实录屏程序常用的 GPU 转换路径，覆盖本驱动的 D3D11 视频处理（`VID-D11V-VP`）；失败时归它 |
| `hw`（`-encoder hw`） | 本项目的 `Microsoft AVC DX12 Encoder HMFT` | 系统内存的 NV12 样本 | D3D12 | 与 `hmftenc -sinkwriter -manager d3d12` 同一种接法；选中的编码器不是这个友好名时判 `FAIL`。开发板实测这一接法下 Sink Writer 不选它，只记录。成因已知、属平台行为：Sink Writer 向 D3D12 设备管理器取 `IDXGIDevice` 得到 `E_NOINTERFACE`，不按适配器枚举硬件 MFT，激活 `MFTEnumEx` 排序后的第一项，即系统的软件 H.264 编码器 `mfh264enc.dll`（本项目的 HMFT 没有优先级，排在它之后）；见 [硬件 MFT 的系统规则](../../../video/encode/hmft/platform.md)的"Sink Writer 加 D3D12 设备管理器：不选硬件 MFT"。要选中本项目的 HMFT 用 `hw-gpu` 的 D3D11 接法 |
| `hw-gpu`（`-encoder hw -input gpu`） | 本项目的 `Microsoft AVC DX12 Encoder HMFT` | 同 `sw-gpu` 的 RGB32 DXGI 表面，Sink Writer 插入的视频处理器换成 NV12 再交编码器 | D3D11 | 普通应用走 Sink Writer 硬件编码的接法（开发板实测选中本项目 HMFT），覆盖 HMFT 的 D3D11 输入路径；选中的编码器不是这个友好名时判 `FAIL` |

`sw-gpu` 的截屏设备在显示器所在适配器上按 `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` 建，另打开 `ID3D10Multithread` 的多线程保护；WGC 帧池与 Sink Writer 的设备管理器共用这一个设备。WGC 的帧纹理会被帧池复用，每帧先拷进探针自己的三张纹理轮换，再经 `MFCreateDXGISurfaceBuffer` 包成样本。`-input gpu` 只与 `-encoder sw`、`-manager d3d11` 同用，其他组合以退出码 4 结束并写明原因。

`sw-gpu` 的编码器在板上缺省开关下是系统软件编码器（本项目的 D3D12 视频编码缺省关）；装有硬件编码器的主机上 Sink Writer 可能选中硬件 MFT，读数与判读以上板结果为准。

流程：

1. `MFStartup`（`MFSTARTUP_FULL`）。
2. 建 Sink Writer：输出类型 H.264、显示器尺寸（宽高向下取偶数）、帧率 60/1、平均码率 2,000,000；输入类型 NV12、`MF_MT_DEFAULT_STRIDE` 为宽度（正值即自上而下），`sw-gpu` 的输入类型改为 RGB32、行距为宽度的四倍；`hw` 把 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 置 1 并交 D3D12 设备管理器；`hw-gpu` 同样置 1 而交 D3D11 设备管理器；`sw-gpu` 只交 D3D11 设备管理器，不开这个开关（它放行硬件 MFT，开着时开发板打开视频编码开关后 Sink Writer 会选本项目的 HMFT），选中的编码器带硬件 URL 时判 `FAIL reason=the sink writer picked a hardware encoder; -encoder sw wants the system software encoder`。`AddStream`、`SetInputMediaType`、`BeginWriting` 之后用 `IMFSinkWriterEx::GetTransformForStream` 取选中的编码器，并逐个序号打出变换链。
3. 每 `-every` 毫秒 `TryGetNextFrame` 一次：取到帧就拷到 `STAGING`、映射后整幅拷到普通内存的 BGRA（判读留首末帧用）；`sw-cpu` 与 `hw` 按 BT.709 限幅换成 NV12（`cap_rec.h` 的纯函数），`sw-gpu` 把帧拷进上面的纹理池并包成 DXGI 表面缓冲。样本时刻取这一帧的 `SystemRelativeTime` 减第一帧的时刻。
3a. `-enum` 在 setup 阶段列出硬件与软件两组 H.264 编码器；`-apprec` 读系统录制状态的两行。两组只记录，失败不改变汇总结论。
4. `Finalize` 之后释放 Sink Writer，用 `MFCreateSourceReaderFromURL`（`MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING` = 1、输出 RGB32）读完全部样本，留首末两帧，并把每一帧按 `cap_judge_frame` 判一次、计数。
5. 判读：读回样本数等于写入帧数、写入帧数不少于 `-minframes`；首帧与末帧各自与写出时的同一帧对照——两边都由 `cap_judge_frame` 判 `app`，方块外接框的 x、y 各不超过 2 像素，方块中心与两处底色的 8x8 中位数每通道不超过 8（容差出处见 `cap_rec.h` 的文件头）；读回的各帧里 `app` 不少于 95%、没有黑帧（`cap_rec_frames_verdict`）。判读区域取 `-region`，缺省整个显示器。

输出行：

| 行 | 看什么 |
|---|---|
| `REC file="<路径>"` | 这次写出的 MP4；缺省路径在结束删除 |
| `REC stage=<setup\|capture\|encoder-create\|write\|finalize\|readback\|judge> ok ms=<毫秒>` | 各阶段的耗时；`capture` 与 `write` 是取帧与写样本的累计值 |
| `REC stage=<环节> FAIL call=<调用> hr=0x<HRESULT>` | 失败停在哪一步。不是系统调用返回的失败（帧数不足、计数不符、对照不符、编码器不是本项目的 HMFT）沿用 `E_FAIL`；看门狗超时用 `HRESULT_FROM_WIN32(ERROR_TIMEOUT)` |
| `REC encoder="<友好名>" hardware_url=<值\|-> manager=<none\|d3d12\|d3d11>` | `BeginWriting` 之后选中的编码器。取不到的项写 `-`（与同一行的 `hardware_url=-` 同一约定，照 `hmftenc` 的 `U8`）；编码器的变换属性仓没有 `MFT_FRIENDLY_NAME_Attribute` 时友好名写 `-` |
| `REC transform[<i>] category=<类别名> name="<友好名>" hardware_url=<值\|->` | Sink Writer 为该流接上的变换链，逐个序号打到 `MF_E_INVALIDINDEX` 为止；三种组合都打。类别名有 `video-encoder`、`video-processor`、`video-effect` 等，认不出的写 `unknown` |
| `REC-ENUM hardware count=<n> hr=0x<值>`、`REC-ENUM hardware item=<i> name="<友好名>"` | `-enum` 时按 `MFT_ENUM_FLAG_HARDWARE \| MFT_ENUM_FLAG_SORTANDFILTER` 列出的 H.264 硬件编码器；软件一组用 `MFT_ENUM_FLAG_SYNCMFT \| MFT_ENUM_FLAG_ASYNCMFT \| MFT_ENUM_FLAG_SORTANDFILTER`，行名换 `software`。枚举失败时 `count=0` 并写出 `hr` |
| `REC-APPREC hr=0x<值> can_record=<0\|1> can_record_timespan=<0\|1>` | `-apprec` 时 `IAppRecordingStatus` 的 `CanRecord` 与 `CanRecordTimeSpan`。调用失败只写 `hr` 与调用名 |
| `REC-APPREC details is_any_app_broadcasting=<0\|1> … is_disabled_by_system=<0\|1>` | 同一状态的九个细项，属性名转小写下划线。idl 没有语义说明页，只记录、不解释含义 |
| `REC written=<n> readback=<n> first=<app\|…> last=<app\|…> dx=<n> dy=<n>` | 写入与读回的样本数、读回首末帧的结论、末帧与写出时同一帧的位移 |
| `REC color=<first\|last> written=<R,G,B> readback=<R,G,B> readback_verdict=<结论> readback_bg=<%> readback_black=<%>` | 首末两帧底色处（判读区域左上角内移 12 像素）8x8 中位数的写出值与读回值，读回帧的结论与底色、黑像素占比。只记录：读回约 `0,135,0` 是编码器读到全 0 的 NV12，固定偏差是色彩换算不符 |
| `REC frames judged=<n> app=<n> black=<n> stale=<n> other=<n> first_bad=<序号:结论\|-> last_bad=<…>` | 读回各帧的逐帧计数与第一、最后一帧不是 `app` 的序号 |
| `TEST cap_rec_<sw-cpu\|sw-gpu\|hw\|hw-gpu> PASS\|FAIL\|SKIP … reason=<…>` | 汇总行。`SKIP` 只用于接口或硬件不可用：Windows.Graphics.Capture 会话建不起来、Media Foundation 不可用、`hw` 与 `hw-gpu` 组合查不到硬件 H.264 编码器、`sw-gpu` 与 `hw-gpu` 的 D3D11 视频设备或设备管理器建不起来 |
| `RESULT pass=… fail=… skip=… exit=…` | 末行 |

- 每个阶段限 30 秒（`WriteSample`、`Finalize` 与 `ReadSample` 都没有超时参数，驱动或编码器不返回时主线程会一直等）。超时写该阶段的 `FAIL` 行与汇总行后结束进程，与 `hmftenc` 的看门狗同一做法。
- 退出码与其它方式相同：0 通过、1 判读失败、2 会话或接口不可用、4 用法错误。
- 电脑上的桌面不是场景画面，取到的帧判 `stale`，`judge` 阶段判 `FAIL`；颜色判据以板上为准。

### `-method wb`：画面回读

用途：用 VOP2 的写回通道取一帧叠加之后的画面，判图层内容与叠加结果（`DSP-SCAN-WB`）。写回看到的是叠加域、后处理之前的数据，输出只有 8 位：它证明不了线上的位深、抖动、输出转换与 HDMI 信息帧，这几项一律读寄存器判。本方式不建窗口、不画任何东西。

显示器到端口：`-display N` 取该显示器的 GDI 设备名（`MONITORINFOEXA.szDevice`），经 `QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS)` 的活动路径与 `DisplayConfigGetDeviceInfo(DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME)` 找到同名源；路径的适配器 LUID 用来打开适配器，目标号即端口号（[`driver/dispout_calc.h`](../../../../driver/dispout_calc.h) 第 19～20 行：目标号也是子设备 UID，0、1 是两个 HDMI 口）。`-port P` 直接指定端口，供电脑上的用法与排查。

流程：管理级 + Level 2 的 Escape 0xE10（另要 `Parameters\DiagPhysAccess` = 1，与 0x811 的只读窗口同一开关）。校准 x 缩放极性（已有结论时驱动直接回）→ 取帧（写回输出最多 1920×1080 ARGB888）→ 分块读出（每块不超过信封上限）→ 全部帧之后释放。入出参结构与原因码见 [`driver/rk3588gpu_wddm.h`](../../../../driver/rk3588gpu_wddm.h) §16i 与 [`driver/dispout_wb.h`](../../../../driver/dispout_wb.h)。驱动一侧的取帧次序、等帧开始的来源与尾段核对见[画面回读的设计](../../../display/scanout/writeback/design.md)。

判读（`-expect`）：

| 期望 | 规则 | 出处 |
|---|---|---|
| `scene` | `cap_judge_frame` 的底色、方块色、容差与 `app` 规则全部沿用；另加两条：方块外接框内逐行的方块色像素不少于该行宽度的 90%；`-center` 时方块中心与判读区域中心的 x、y 各不超过 2 像素 | 颜色、容差、90% 见 `cap_judge.h`；2 像素是 1/2 双线性取样与隔行丢行的位置余量 `[推断]` |
| `none` | 只判取帧与读出是否成功 | — |
| `motion` | 与 `-count K -every MS` 同用，连拍 K 帧，每帧按 `scene` 判。通过要求：存在相邻两帧方块 x 不同（移动段）；所有 x 变化沿同一方向（不回退）；最后两帧的 x、y 都相同（静止段）；`-center` 时最后一帧的 x、y 与区域中心各不超过 2 像素。速度只记录，不设门槛 | 同 `scene`；画面见 [`-mpoyuv`](#-mpoyuv) |
| `hdr10` | 灰阶 R=G=B 的五级：底与四块，期望 8 位值 = `hdr10_pq_code` 的 10 位码 × 255 / 1023（底 76.5、四块 129.6、147.6、166.5、177.5；10 位码 307、520、592、668、712），每通道容差 `CAP_BG_TOL` 4。底色像素占（区域减去四个外接框）的 90% 以上；四块各认出外接框，边长在 200 × 输出/桌面比例的 5/6～7/6、像素数在边长的平方的 0.5～1.5 倍；四块从左到右亮度递增 | 10 位码由 `d3d11probe.c` 的 `hdr10_pq_code` 对 10/100/200/400/600 cd/m² 取整（[`-hdr10`](#-hdr10)）；容差 4 见 `cap_judge.h`；90% 是 `CAP_APP_BG_FRAC`；边长的 5/6～7/6 与像素数的 0.5～1.5 倍是把 `cap_judge.h` 对 48 像素方块的门槛（40～56 边长、1152～3456 像素）按同一比例放大 |

区域换算：判读区域是虚拟桌面坐标，先减显示器原点，再按"写回输出尺寸 / 显示器桌面尺寸"两个比例换到写回坐标，起边向上取整、终边向下取整（向内收）。

输出行：

| 行 | 看什么 |
|---|---|
| `capprobe wb display <N> gdi=<名> luid=<高>:<低> target=<T> port=<P>` | 显示器到活动路径的换算结果；目标号即端口号。`-port` 直接指定时打 `capprobe wb port <P> direct=1 luid=…` |
| `capprobe wb calibrate port=<P> vp=<V> polarity=<vendor\|trm\|unknown> reason=<名>` | 校准结论。原因不是 `ok` 时按原因码判 `SKIP` 或 `FAIL` |
| `capprobe wb capture n=<i> port=<P> vp=<V> src=<W>x<H> out=<w>x<h> scale_x=<0\|1> ythrow=<0\|1> polarity=<vendor\|trm> fs_waited=<n> us=<n> wb_raw=0x<前>/0x<后> vp_raw=0x<前>/0x<后> tail_dirty=<n>` | 每次取帧的几何、极性、等到的帧开始次数、用时、系统中断 0 的写回三位与该口 `INT_RAW` 的后处理缓冲空位取帧前后的读值、尾段被写的字节数。拒绝时尾部另有 `reason=<驱动原因名>` |
| `capprobe wb map desktop=<W>x<H> out=<w>x<h> region=<x,y,w,h>` | 区域换算结果 |
| `capprobe wb frame n=<i> verdict=<…> block=<…> bg=<…> row_min=<0～1>` | 每帧的判读结论、方块外接框、底色占比与最低的一行方块色比例 |
| `capprobe wb hdr10 bg=<均值> levels=<a>,<b>,<c>,<d> boxes=<x,y,w,h>;…` | HDR10 的底色均值、四块的红通道均值与四个外接框 |
| `capprobe wb motion frames=<n> dir=<1\|-1\|0> stop_dx=<n> stop_dy=<n> speed=<像素/秒> center=<0\|1>` | 连拍的移动方向、最后两帧的横向与纵向位移（通过时都为 0）、记录的速度与是否判居中 |
| `TEST cap_wb PASS\|FAIL\|SKIP frames=<n> judged=<n> reason=<…>` | 汇总行 |
| `RESULT pass=… fail=… skip=… exit=…` | 末行。一次运行只有一项 |

原因码的处置：开关为 0、端口没点亮、适配器不在 D0、`vop_mmu` 没就绪、没有图层、没有显示上下文、极性没有校准结论、输出尺寸不可用、没有成功的取帧判 `SKIP`；等帧开始超时、写回 FIFO 满、尾段被写、两种极性都不是、取帧缓冲取不到、工具自身的用法错误判 `FAIL`。

```
mesa\tests\out\arm64\capprobe.exe -method wb -display 2 -expect hdr10 -count 3 -every 1000
mesa\tests\out\arm64\capprobe.exe -method wb -display 2 -expect motion -count 12 -every 1000 -center
mesa\tests\out\arm64\capprobe.exe -method wb -display 2 -region 480,270,960,540 -dump tmp\wb
mesa\tests\out\arm64\capprobe.exe -method wb -port 1 -expect none        # 排查：直接指定端口
```

板上要得到什么：

- 校准结论是 `vendor` 或 `trm`，`tail_dirty=0`；"两种都不是"时按失败处理，把两种读法的读数并列写进[画面回读的平台](../../../display/scanout/writeback/platform.md)。
- 每次 `capprobe wb capture` 行的 `vp_raw` 前后没有新置 `POST_BUF_EMPTY`（取帧没有拖住本口出图），`tail_dirty=0`，内核日志没有 `vop_mmu` 页错误。
- `hdr10` 的 `levels` 从左到右递增且贴近 129.6、147.6、166.5、177.5，`bg` 贴近 76.5；`motion` 的 `stop_dx=0`、`stop_dy=0` 且最后两帧居中。

### -track：逐帧跟踪 vkswap 的灰块

`-method dda -track <窗口类名>` 是第四种用法：按类名找 `vkswap` 的窗口，截它的客户区，逐帧找出灰块的横坐标，判有没有往回跳。用途是核对 HDR 的两种交换链有没有"较旧的一帧在较新的一帧之后显示"：灰块的位置按时间算、到端点折返，离开端点的反向位移只能来自较旧的一帧。切片 `VK-WSI-HDR:stutter` 与 `stutter-diag` 用它，命令是 `capprobe -method dda -track vkswap -wait 20 -seconds 8 -every 50`。

- `-track` 只与 `-method dda` 同用，也不能与 `-region`、`-expect`、`-display`、`-luid` 同用（判读区域与输出都从窗口取），组合不对以退出码 4 结束；`-wait`、`-speed`、`-side` 只在给了 `-track` 时可用。`-minframes`、`-seconds`、`-every`、`-dump` 照用。
- 找窗口：`EnumWindows` 找类名相同且可见的顶层窗口，`GetClientRect` 加 `ClientToScreen` 得客户区的虚拟桌面坐标；按客户区中心选输出（`MonitorFromPoint` 与 `DXGI_OUTPUT_DESC.DesktopCoordinates`）。`-wait` 秒内找不到窗口时判失败，`reason=window not found`。
- 窗口像素换成帧像素（`cap_track_scale_geom`）：capprobe 是 per-monitor DPI 感知的，客户区与帧都是物理像素；`vkswap` 不声明 DPI 感知，dwm 按"显示器 DPI / 窗口 DPI"拉伸它（`GetDpiForWindow` 与 shcore 的 `GetDpiForMonitor`，取不到时按 1 倍）。Pixio 4K 缩放 150% 时客户区 480x270 变 720x405，灰块 48 变 72、240 变 360 像素/秒、`R` = 648；不换算时每帧都判 `noblock`、`reason=width 71` 或 `72`。下文的 `side`、`speed` 与 `宽 - side` 都是换算之后的值。
- 取帧：`DuplicateOutput1` 的格式表给 `DXGI_FORMAT_R16G16B16A16_FLOAT` 与 `DXGI_FORMAT_B8G8R8A8_UNORM` 两项。桌面复制按调用方给的格式表交出当前的扫描输出格式，表里没有时挑一项转换 `[参考: ext-src\ms-sdk-api-capture-dswap\nf-dxgi1_5-idxgioutput5-duplicateoutput1.md]`，所以 HDR 桌面交出 FP16 还是 8 位都能判。每帧用 `CopySubresourceRegion` 只把客户区拷进同尺寸的 `STAGING` 纹理再映射，不拷整个 4K 帧；客户区必须整个落在所选输出里，否则判失败并写出两个矩形。
- 帧的时刻取 `LastPresentTime`（非 0 时；它是 `QueryPerformanceCounter` 的值 `[参考: ext-src\ms-sdk-api-capture-dswap\ns-dxgi1_2-dxgi_outdupl_frame_info.md]`），否则取 `AcquireNextFrame` 返回时的 `QueryPerformanceCounter`，都换算成微秒。`LastPresentTime` 与 `AccumulatedFrames` 都为 0 的帧照现有规则不进判读。
- 认灰块（`cap_track.h`）：取客户区中间的一段行（起点 `(h - side) / 2 + side / 4`，共 `side / 2` 行，`vkswap` 把灰块放在 `(h - side) / 2`）逐列求亮度和，8 位帧取 R+G+B，FP16 帧把三个半精度分量换成浮点相加（非数、无穷与负值按 0）。底色取列值的中位数、峰值取最大值；对比不足判 `noblock`：8 位帧"峰值减底色"小于 12（每通道容差 4 的三通道和），FP16 帧"峰值不到底色的 1.5 倍"（`vkswap` 的底色 40 尼特、灰块 80 尼特，比值 2，取 1 与 2 的中点）。阈值取底色与峰值的中点，高于阈值的列连成段：恰有一段且段宽在 `side - 8`～`side + 8` 时段的起点就是灰块的横坐标，否则 `noblock` 并写出 `no contrast`、`no run`、`several runs` 或 `width <段宽>`。
- 判回退：认不出灰块的帧计 `noblock` 并跳过；第一帧认出的只记位置；之后每一帧与上一个认出的帧比位移 `d`。`d = 0` 计 `stalls`（dwm 两次合成之间灰块没动），方向不变；还没有方向时第一个非零的 `d` 定方向；与方向同号正常；反号时若 `|edge - x_prev| <= speed * (t - t_prev) + 2` 是到端点折返，计 `turns` 并把方向取反，否则计 `backsteps`，`edge` 是方向所朝的端点（向右为 `宽 - side`，向左为 0）。折返点落在两次截图之间时，截到的最远一帧可能已经离开端点、超出这个余量：判回退时上一帧离端点不超过两倍余量的，若下一个非零位移仍是反向，就撤回这次回退、改计 `turns` 并把方向取反（那一帧的结论是 `turn`，逐帧行里前一帧仍是 `back`，汇总按撤回后的数）；下一个非零位移回到原方向时回退成立。没有这一条时，方向没翻过来，到下一次折返前的正常移动全被判成回退。限制：旧帧恰在端点附近（离端点不到一个采样间隔的行程）时，那一帧被当作折返，下一帧判为回退，计数仍是 1、时刻晚一帧；离端点不到两倍余量的旧帧之后紧跟一帧同样旧或更旧的帧时，会被当作折返。
- 通过：认出灰块的帧不少于 `-minframes`（缺省 10）且 `backsteps` 为 0。接口不可用时照现有规则 `SKIP`、退出码 2。
- 局限：桌面复制截到的是 dwm 为它单独合成的一帧 `[参考: docs/external/dwm/screen-capture.md:31]`，看不到 dwm 合成之后的环节（扫描输出、叠加平面）。因此三种截法都只能判到 dwm 合成这一步。
- `-dump` 在跟踪时存第一次回退的那一帧与它前一帧的客户区：`<前缀>-back.png` 与 `<前缀>-prev.png`（8 位帧经 WIC；FP16 帧写一行 `-dump: FP16 frames are not saved`，不存）。

| 行 | 看什么 |
|---|---|
| `capprobe track scale window dpi <> monitor dpi <> x<倍数>: side <> -> <> px, speed <> -> <> px/s, range <> px` | 窗口 DPI、显示器 DPI 与换算之后的边长、速度、行程 |
| `capprobe track window class=… hwnd=0x… client (l,t)-(r,b) size WxH output[n] '<设备名>'` | 找到的窗口、客户区在虚拟桌面上的位置与尺寸、选中的输出 |
| `capprobe track frame format <格式号> (<格式名>)` | 第一帧的格式。SDR 桌面是 `B8G8R8A8_UNORM`（87），HDR 桌面可能交出 `R16G16B16A16_FLOAT`（97） |
| `CAPTRACK n=… qpc_us=… x=<横坐标或 -> verdict=<ok\|stall\|turn\|back\|noblock> acc=… [prev_x=… prev_qpc_us=… [lag_ms=…]] [reason=…]` | 一帧的结论。`ok` 帧每 30 帧打一行（第 1、31、61…帧），其余每帧都打。`acc` 是这一帧的 `AccumulatedFrames`；`stall`、`turn`、`back` 带前一个认出帧的位置与时刻（对照 `vkswap -trace` 的 `FRAME` 行认出是第几帧）；`stall`、`back` 带内容时差 `lag_ms`；`noblock` 带 `reason=`，放在最后 |
| `capprobe track lag back=… back_lag_ms=<min>..<max>\|- stall=… stall_lag_ms=<min>..<max>\|- interval_avg_ms=… interval_max_ms=…` | 只记录，不参与判定，在 TEST 行之前。内容时差 `lag = (t - t_prev) - dir × (x - x_prev) / speed`：匀速约 0，`stall` 等于两帧间隔，回退是间隔加 `\|d\| / speed`。一帧超前两帧再回到原线时，取帧间隔 16.7 ms 记 `back`（6 像素），33.3 ms 记 `stall`，两者的 `lag` 都约 33 ms；取帧率掉到约 30 帧/秒时回退只表现为 `stall`，看这一行区分 |
| `TEST cap_track PASS\|FAIL\|SKIP frames=… valid=… noblock=… stalls=… turns=… backsteps=… max_back_px=… first_back_qpc_us=… format=… reason=…` | 一次运行的汇总。`frames` 是收到的帧数（含认不出灰块的），`valid` 是认出灰块的帧数，`max_back_px` 是最大的回退像素数，`first_back_qpc_us` 是第一次回退的时刻（没有时 `none`）。失败时 `reason` 是 `too few frames`、`no block in any frame`、`backsteps`、`window not found` 或接口错误 |
| `RESULT pass=… fail=… skip=… exit=…` | 末行。一次运行只有一项 |

`-selftest` 里与跟踪有关的 36 项（另有 8 项 `track-dpi*` 按开发板 150% 的几何造 720x405 的 FP16 帧：换算、不换算时段宽 72、换算后三处位置、8 秒序列与一处旧帧回退 12 像素；5 项内容时差：`track-lag-fn`，开发板 `20261207-1239` 的两组真实读数 `track-board-1239-*`（scRGB 回退 6 像素、HDR10 相隔 33.3 ms 的 stall，`lag` 都约 33 ms），"缓冲两帧之后的内容提前出现"在 60 Hz 取帧时判回退、30 Hz 取帧时只计 stall 的 `track-ring2-*`）：9 个判回退用例（理想 60 Hz 8 秒、一帧显示两帧与三帧之前的画面、端点附近的旧帧、两处旧帧、每 100 ms、70 ms、33.333 ms 一帧、每 10 帧有一帧认不出）与 14 个认灰块用例（8 位底色 64 灰块 144 与 FP16 底色 0.5 灰块 1.0 各三处位置、8 位对比 11 与 12、FP16 比值 1.49 与 1.50、两段、段宽 39 与 57、非数与负值）。期望值按同一套规则算出：`R = 480 - 48 = 432`，位置按 `vkswap.c` 的 `mark_x` 生成。

## vkswap

用途：不经 zink 直接走 Mesa 的 Win32 WSI，把建交换链与呈现的每一步 VkResult 打出来；运行模式运行 N 帧（固定深灰背景加一个平移的小灰块），给出软件呈现的帧率与 CPU 基线。另有五组参数核对 HDR 与 10 位交换链、呈现标识与等待、全屏独占、交换链维护扩展与 `FIFO_LATEST_READY` 呈现模式。

```
mesa\tests\out\arm64\vkswap.exe                            # 探针模式：隐藏窗口、3 帧
mesa\tests\out\arm64\vkswap.exe -show -frames 600          # 会话 1：可见窗口运行 600 帧，出统计
mesa\tests\out\arm64\vkswap.exe -show -frames 600 -size 1920x1080
mesa\tests\out\x64\vkswap.exe -show -frames 120 -size 640x360 -mode mailbox
mesa\tests\out\arm64\vkswap.exe -list                      # 列表模式：格式、扩展与全屏独占能力，隐藏窗口
mesa\tests\out\arm64\vkswap.exe -show -frames 600 -fmt rgb10 -cs hdr10 -hdrmeta
mesa\tests\out\arm64\vkswap.exe -show -frames 900 -size 480x270 -fmt fp16 -cs scrgb -images 3 -trace
mesa\tests\out\arm64\vkswap.exe -show -frames 600 -pwait 2
mesa\tests\out\arm64\vkswap.exe -fse acquire -frames 120
mesa\tests\out\arm64\vkswap.exe -show -maint1 -frames 300 -size 480x270
mesa\tests\out\arm64\vkswap.exe -show -mode latest -pwait 2 -frames 600 -size 480x270
mesa\tests\out\arm64\vkswap.exe -list -monitor 1             # 列出全部显示器，窗口放到 1 号显示器，打印它的 DXGI 读数
mesa\tests\out\arm64\vkswap.exe -show -fmt rgb10 -cs hdr10 -hdrmeta -monitor \\.\DISPLAY10
```

模式与路径：

- 探针模式（不带 `-show`、`-frames`、`-size`、`-mode` 与下面新增的参数）：隐藏 256×256 窗口，GDI StretchBlt 自检加 3 帧逐步打 VkResult。
- 运行模式（带 `-show`、`-frames`、`-size`、`-mode`、`-fmt`、`-cs`、`-hdrmeta`、`-images`、`-trace` 中的任一项）：窗口按 `-size` 建（缺省 256×256），`-show` 才可见；运行 `-frames` 帧，画面见本文"可见模式的画面"一节的"vkswap 运行模式"；结束输出一行 STATS。
- 列表模式（`-list`）：隐藏窗口，打印表面格式与色彩空间、四个呈现扩展（`VK_KHR_present_id`、`present_wait`、`present_id2`、`present_wait2`）、`VK_EXT_hdr_metadata`、`VK_EXT_full_screen_exclusive` 与 `VkSurfaceCapabilitiesFullScreenExclusiveEXT`，不呈现。呈现模式列表里形如 `1000361000 (?)` 的一行就是 `VK_PRESENT_MODE_FIFO_LATEST_READY_KHR`：列表按 1.5 的原样印 `?`，旧板上证据可以按行对照。为看到 HDR10 与 scRGB 两行，程序在给出 `-list`、`-fmt`、`-cs` 时启用实例扩展 `VK_EXT_swapchain_colorspace`；`-list` 与全屏独占能力查询同时启用 `VK_KHR_get_surface_capabilities2`。
- `-pwait`、`-maint1` 与 `-fse` 各自一条路径，见下文；末行是 `RESULT pwait …`、`RESULT maint1 …` 或 `RESULT fse …`。
- 会话 1 运行 `-show` 时，Linkr 截图应是深灰（404040）窗口，半高处有一个 48×48 的灰块（909090）。隔一段时间再截一张，只有灰块的位置变了。

| 选项 | 含义 |
|---|---|
| `-t <ms>` | 看门狗，超时硬退出（码 5），缺省 20000。运行模式没给 `-t` 时按 `30000 + 200×帧数` 放宽 |
| `-show` | 显示窗口。会话 1 用；会话 0 里 GDI 自检与呈现会失败（[D3D 运行时的会话要求](../../../external/d3d-runtime/README.md)） |
| `-frames N` | 帧数，1～1000000，缺省 3；`-pwait` 与 `-pwait-present-only` 缺省 600，`-fse` 与 `-maint1` 缺省 300 |
| `-size WxH` | 窗口客户区与交换链尺寸，1～8192，缺省 256x256 |
| `-mode <m>` | 请求 FIFO / MAILBOX / IMMEDIATE / LATEST。表面不支持时退回 FIFO，写一行原因；LATEST 还需要设备扩展 `VK_KHR_present_mode_fifo_latest_ready` 与特性，缺时同样退回 FIFO；Mesa 软件路径只报 FIFO |
| `-images N` | 建链的 `minImageCount`，2～8；实际取 `max(N, caps.minImageCount)`，再按 `maxImageCount` 截 |
| `-trace` | 运行模式每帧写一行 `FRAME`；带 `-show` 时第一帧之前另写 `client:` 与 `marker path:` 两行 |
| `-list` | 只打印格式、呈现扩展与全屏独占能力，不呈现；末行 `RESULT list formats=… modes=… failures=… exit=…` |
| `-fmt <f>` | 请求的交换链格式：`bgra8`、`rgb10`、`fp16` |
| `-cs <c>` | 请求的色彩空间：`srgb`（缺省）、`hdr10`、`scrgb`。表面不报告这一组合时打印两项取值并以退出码 4 结束 |
| `-hdrmeta` | 每 30 帧设一次相同的 HDR 元数据（BT.2020、600 尼特） |
| `-pwait 1\|2` | 每帧带呈现标识，呈现后等这一帧；另运行五项小测。一代用 `VK_KHR_present_id`/`present_wait`，二代用 `present_id2`/`present_wait2` |
| `-pwait-present-only` | 只带标识不等待，核对限速。不给 `-pwait` 时按一代标识 |
| `-maint1` | 交换链维护扩展的探针：兼容组、缩放能力、逐帧换模式、呈现栅栏与释放图像，见下文"交换链维护扩展"。与 `-pwait`、`-pwait-present-only`、`-fse`、`-list` 互斥 |
| `-selftest` | 只能单独给出：运行纯函数自测（维护扩展两代名字的选择），不加载 `vulkan-1.dll`、不开窗口，电脑上用 x64 构建运行；每组一行 `TEST selftest_maint1_<n> PASS\|FAIL`，末行 `RESULT pass=… fail=… skip=0 exit=…` |
| `-fse <m>` | `acquire` 走完取得、呈现、放掉、丢失判定与再取得；`release` 核到放掉与呈现返回 `MODE_LOST` 为止；`off` 不进独占，只呈现 |
| `-monitor <序号\|名字>` | 选窗口所在的显示器。序号按 `EnumDisplayMonitors` 的次序从 0 起；名字是设备名（例如 `\\.\DISPLAY10`），不分大小写。见下文"选显示器" |

### 选显示器

- `-monitor` 在建窗口之前列出全部显示器，每块一行：`monitor[<序号>] '<设备名>' rect (…)-(…) work (…)-(…)`，主显示器带 ` primary`，选中的一块带 ` <- -monitor`。
- 窗口左上角放在所选显示器工作区的左上角再各偏 64 像素；窗口尺寸与画面不变。与 `-fse` 同用时，窗口盖满所选显示器，不再盖满主显示器。
- 选不到时打印一行 `-monitor <参数>: no such monitor (<n> monitors; …)`，以退出码 64 结束，不在别的显示器上开窗口。
- 给出 `-list` 或 `-monitor` 时，另打印窗口所在的显示器（`MonitorFromWindow`）一行 `window monitor: '<设备名>' rect (…)-(…); window rect (…)-(…)`，以及该显示器的 DXGI 读数一行 `window monitor DXGI: adapter <a> output <o> '<设备名>' desktop (…)-(…): ColorSpace <n>, BitsPerColor <n>, MaxLuminance <尼特>`（`IDXGIOutput6::GetDesc1`）。读不到时这一行写出失败的一步与返回码。
- 用途：多显示器时把 HDR 与 10 位交换链的运行放到指定的显示器上，并对照该显示器在 DXGI 里报的色彩空间与位深。

### 统计行

运行模式在拆除前输出一行 STATS，一行写完、字段名固定，回归脚本按字段解析：

```
STATS frames=120 wall_ms=489.473 fps=245.16 cpu_per_frame_ms=0.781 present_avg_ms=0.044 present_max_ms=0.166 acquire_avg_ms=0.005 acquire_max_ms=0.013 mode=FIFO size=640x360 d3d11=no dcomp=yes
```

| 字段 | 含义 |
|---|---|
| `frames` | 运行的帧数 |
| `wall_ms`、`fps` | 帧循环墙钟耗时与帧率 = 帧数 ÷ 墙钟秒 |
| `cpu_per_frame_ms` | `GetProcessTimes` 的用户态加内核态时间差 ÷ 帧数 |
| `present_avg_ms`、`present_max_ms` | 单次 `vkQueuePresentKHR` 耗时的均值与最大值 |
| `acquire_avg_ms`、`acquire_max_ms` | 单次 `vkAcquireNextImageKHR` 耗时的均值与最大值 |
| `mode`、`size` | 实际呈现模式与交换链尺寸 |
| `d3d11`、`dcomp` | 进程里是否已加载 `d3d11.dll`、`dcomp.dll`（`GetModuleHandleW`，只查不加载）。硬件呈现落地后，Vulkan 程序进程里应为 yes |

`-pwait` 路径在单用时不写这一行；与显式 `-mode` 组合（例如 `-mode latest -pwait 2`、`-mode fifo -pwait 2` 的对照）时，在 PWAIT 行之后另写一行子集 `STATS frames=… wall_ms=… fps=… mode=<实际模式> size=… d3d11=… dcomp=…`，供判据核对实际模式与两条呈现组件，四个耗时字段因该路径不单独计时而不写。

帧循环每 30 帧另输出一行心跳（acquire 与 present 到当前为止的均值与最大值），长时间运行时日志不空转。

### -trace 与 -images

- `-trace` 在运行模式每帧写一行 `FRAME <帧号> img <图像序号> x <灰块横坐标> qpc_us <微秒>`。`qpc_us` 是录这一帧时的 `QueryPerformanceCounter` 绝对微秒，与 WSI 的 `wsi: frame` 行、`capprobe -track` 的 `qpc_us` 同一时基，可逐帧对照。`-pwait` 与 `-fse` 的帧循环也写这一行，帧号从 1 起。
- 带 `-show` 的运行模式在第一帧之前写两行：`client: screen (l,t)-(r,b) size <w>x<h>` 与 `marker path: side <s> range <w - s> speed 240 px/s`。后一行给 `capprobe -track` 对照：`side` 与 `range` 是它判回退的依据。
- `-images N`（2～8）把建链的 `minImageCount` 取 `max(N, caps.minImageCount)`，再按 `maxImageCount` 截；`minImageCount <n>, format …` 一行照常写出实际请求的值。合成交换链的缓冲数是 `MAX2(minImageCount, 2)`（[硬件呈现的设计](../../../vulkan/wsi/hw-present/design.md) 的 `VK-WSI-HWP-COMP`），请求 3 张即 3 个缓冲，用来对照回退的幅度是否随缓冲数变化。
- `-images` 与 `-trace` 不改变画面；`-trace` 只多写标准输出，`-images` 只改建链的 `minImageCount`。

### HDR 与 10 位交换链

- 背景与灰块按亮度定：背景 40 尼特、灰块 80 尼特。8 位 SDR 用显示值 0x40 与 0x90，与原画面相同。
- `bgra8` 兼指 `B8G8R8A8_SRGB` 与 `B8G8R8A8_UNORM`，取表面列表里先出现的一个；`rgb10` 只指 `A2B10G10R10_UNORM_PACK32`，`fp16` 只指 `R16G16B16A16_SFLOAT`。
- `A2B10G10R10_UNORM_PACK32` 的 SDR 用显示值的 10 位码值 257 与 578；同一格式配 `HDR10_ST2084_EXT` 时用 ST2084 的码值 429 与 497（40 与 80 尼特）。
- `R16G16B16A16_SFLOAT` 配 `EXTENDED_SRGB_LINEAR_EXT`（scRGB，1.0 为 80 尼特）用 0.5 与 1.0。
- 10 位与 FP16 的灰块按像素填充，不只写 8 位灰块：10 位一个像素 4 字节（`A2B10G10R10` 打包，A 取 3），FP16 一个像素 4 个半精度共 8 字节，4 字节填充值重复两次。
- 灰块像素源建成时打一行 `marker: …`，写出格式对应的灰块取值与像素字节数。
- `-hdrmeta` 在帧 0 与每 30 帧调一次 `vkSetHdrMetadataEXT`，运行模式、`-pwait` 与 `-fse` 的帧循环都设；元数据固定：BT.2020 的主色与 D65 白点（色度按 1/50000）、最大母带亮度 600 尼特、`MinMasteringLuminance` 0、`MaxCLL` 600、`MaxFALL` 400。
- 只在 `-cs hdr10` 的链上驱动会转交元数据；其它格式上元数据存而不交。

### 呈现标识与等待

- `-pwait 1` 启用一代的两项扩展，`-pwait 2` 启用二代的两项；建设备时同时打开 `presentId`/`presentWait` 或 `presentId2`/`presentWait2` 特性。扩展或入口缺失时写一行原因并以退出码 6 或 4 结束。
- `-pwait 2` 另有三项要求，都来自规范的有效用法：
  1. 启用实例扩展 `VK_KHR_get_surface_capabilities2`（二代的两项设备扩展依赖它）；实例不报这项扩展时以退出码 3 结束。
  2. 建设备之前用 `vkGetPhysicalDeviceSurfaceCapabilities2KHR` 查表面，打印一行 `pwait2 surface: … presentId2Supported <0|1>, presentWait2Supported <0|1>`。任一项为 0 时以退出码 6 结束，不在缺少建链标志的链上继续运行。小测 5 的第二个表面同样查一次，打印 `second chain pwait2 surface: …`；任一项为 0 时写一行 `second chain: skipped (…)`、计入失败并跳过小测 5。两项能力按表面要求：`VUID-VkPresentInfoKHR-presentId2Supported-10822` 与 `VUID-vkWaitForPresent2KHR-None-10815` `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:7708]`、`[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:8526]`。
  3. 主链与小测的第二条链按同一份建链参数建（第二条链只换表面、尺寸与变换），`flags` 为 `VK_SWAPCHAIN_CREATE_PRESENT_ID_2_BIT_KHR | VK_SWAPCHAIN_CREATE_PRESENT_WAIT_2_BIT_KHR`，建链后打印一行 `swapchain flags 0x… (PRESENT_ID_2 | PRESENT_WAIT_2)`。不带这两个标志时驱动不跟踪这条链的完成，每次等待都等满上限 3 s 才返回 `VK_TIMEOUT`。
- 一代没有建链标志，`-pwait 1` 的链 `flags` 为 0。
- 每帧在 `VkPresentInfoKHR` 的 `pNext` 里带 `VkPresentIdKHR` 或 `VkPresentId2KHR`，呈现之后等这一帧。标识从 1 起递增。
- 每 30 帧一行心跳，末行 `PWAIT wait gen=… frames=… avg_ms=… max_ms=… timeouts=… stalls=…`：等待用时的均值与最大值、`VK_TIMEOUT` 次数、用时达到 2 s 的停滞次数。
- 五项小测各打一行 `check <名字> <VkResult> <用时> (expect …) PASS|FAIL`：
  1. 未呈现的标识以 100 ms 超时，返回 `VK_TIMEOUT`，用时在 90～200 ms 内；
  2. 已完成的标识立即返回，用时不超过 50 ms：呈现标识 2、3、4，先按 3 s 上限等 4 呈现，再计等 2 的用时；
  3. 对已完成的标识用 0 超时，同样立即返回；
  4. 标识跳号：呈现标识 6（跳过 5），先按 3 s 上限等 6 呈现，再等 5 须立即成功，等从未给出的 7 超时。先等 6 的原因：刚入列 6 就等 5，等的是 6 的呈现，用时是呈现引擎的延迟（电脑上 NVIDIA 不显示的窗口实测 13～126 ms），与"跳过的标识算已完成"无关。先等的一次只在失败时写一行 `check presented-id … FAIL`；
  5. 两条链交替：在主窗口右侧另建一个同样大小的窗口与表面，按主链的建链参数（同样的格式、尺寸、呈现模式与建链标志）建第二条链，标识 7～10 在两条链上交替呈现并各等一次，小测结束即销毁这个窗口。规范规定一个原生窗口同一时刻只能关联一条未退役的交换链 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:5680]`，同一窗口上再建一条链是无效用法（电脑上 NVIDIA 回 `VK_ERROR_NATIVE_WINDOW_IN_USE_KHR`）。规范只限制关联，不要求窗口可见：第二个窗口一直不显示，屏幕上没有变化。
- `-pwait-present-only` 只带标识不等待，末行 `PWAIT present-only gen=… frames=… wall_ms=… refresh_hz=… cycles=… required=…`。`cycles` 是总用时折算的刷新周期数，要求不少于帧数减 5（600 帧即 595 个周期）。刷新率取窗口所在显示器的显示模式，取不到时按 60 Hz 并写一行。
- 末行 `RESULT pwait gen=… frames=… failures=… exit=…`，有小测不通过时退出码 4。

### FIFO_LATEST_READY 呈现模式

- `-mode latest` 选 `VK_PRESENT_MODE_FIFO_LATEST_READY_KHR`。建设备时启用设备扩展 `VK_KHR_present_mode_fifo_latest_ready` 与特性 `presentModeFifoLatestReady`。
- 规范的定义：每个垂直消隐期把队首起连续已就绪的请求全部出队，只显示最后一个，其余丢弃，不撕裂 `[参考: ext-src/vulkan-docs/chapters/VK_KHR_surface/wsi.adoc:4472]`。帧率不由规范规定，探针只把 `fps` 作为读数记录，不设门槛。
- 表面不列这一模式、设备不报扩展或特性为假时退回 FIFO，写一行 `note: requested present mode fifo_latest_ready …`，不改变退出码。表面列了它而设备缺扩展的驱动上这一行仍会写，因为缺一不可。
- 与 `-pwait` 组合时，链用这一模式；`run_pwait` 在 PWAIT 行之后另写一行子集 STATS，见本文"统计行"。

### 交换链维护扩展

- `-maint1` 一条路径，画面与运行模式相同。实例启用 `VK_KHR_get_surface_capabilities2` 与表面维护扩展，设备启用交换链维护扩展与特性 `swapchainMaintenance1`。维护扩展有 KHR 与 EXT 两代名字，结构与取值相同；早于 Vulkan 1.4.321 的加载器（开发板实测：1.3.300.0）不把 KHR 一代的实例扩展列给应用。探针在实例侧启用列出的每一代（`VK_KHR_surface_maintenance1`、`VK_EXT_surface_maintenance1`），设备侧先取 `VK_KHR_swapchain_maintenance1`，实例没有 KHR 一代或设备没列出时取 `VK_EXT_swapchain_maintenance1`，`vkReleaseSwapchainImagesKHR` 或 `vkReleaseSwapchainImagesEXT` 与设备扩展同一代（mesa 对别名入口按各自的扩展判定是否启用，代不对时取到 NULL）。输出 `maint1: loader instance version <版本> (<VkResult>); VK_KHR_surface_maintenance1 listed|not listed, VK_EXT_surface_maintenance1 listed|not listed` 与 `MAINT1 ext device=<设备扩展> release=<入口名>` 两行。实例侧两代都没列出、设备侧没有同一代的扩展或特性为假时写一行 `maint1: unsupported (…)`，末行 `RESULT maint1 frames=0 failures=0 skip=unsupported missing=<缺项> exit=0`（两代都缺时 `<缺项>` 写两个名字，逗号相隔），不退出其余步骤。选法的纯函数由 `vkswap -selftest` 核对。
- 链固定以 FIFO 为底，给 `-mode` 也不改这条链的呈现模式；与 `-pwait`、`-pwait-present-only`、`-fse`、`-list` 互斥（同时给出时打印 `ERROR` 并以退出码 64 结束）。
- 建链前对 FIFO 查兼容组与缩放能力，各写一行 `MAINT1` 与一行 `TEST`：
  - `MAINT1 compat mode=fifo count=<n> modes=<名,…>`：模式名用小写（`fifo`、`immediate`、`mailbox`、`fifo_latest_ready` 等）。`TEST maint1_compat` 要求查询成功、组内至少一项且含 FIFO。
  - `MAINT1 scaling supported=0x… gravity_x=0x… gravity_y=0x…`：`TEST maint1_scaling` 要求这三项的位都只在 `VK_PRESENT_SCALING_{ONE_TO_ONE,ASPECT_RATIO_STRETCH,STRETCH}_BIT_KHR` 与 `VK_PRESENT_GRAVITY_{MIN,MAX,CENTERED}_BIT_KHR` 的集合内，判法照 CTS 的 `scalingQueryTest`。
- 兼容组多于一个模式时，建链带 `VkSwapchainPresentModesCreateInfoKHR`（列出整组，`presentMode` 须在组内），之后每帧在 `VkPresentInfoKHR` 的 `pNext` 里带 `VkSwapchainPresentModeInfoKHR`，按组内次序轮换，`mode_switches` 记实际换模式的次数。组内只有一个模式时不带这两个结构。`TEST maint1_modes`：组内一个模式时要求 0 次换模式，多于一个时要求至少 1 次。
- 每帧在 `pNext` 里带 `VkSwapchainPresentFenceInfoKHR`；交下一帧之前等上一帧的栅栏，上限 `PWAIT_WAIT_TIMEOUT_NS`（3 s）。超时计 `fence_timeouts`，不复用那道栅栏，帧循环就此结束。`TEST maint1_present` 要求帧数到齐且 `fence_timeouts=0`。
- 释放：取一张图像、不呈现，用与设备扩展同一代的 `vkReleaseSwapchainImages` 入口还回；随后连续取 `imageCount - minImageCount + 1` 张（一张链上能同时持有的图像数上限，取法与 CTS 的 `maxAllowedAcquires` 相同），全部要在 3 s 内取到。`TEST maint1_release` 要求释放成功且取回的张数到齐。
- 另写一行读数 `MAINT1 frames=<n> fence_timeouts=<n> mode_switches=<n>` 与一行子集 `STATS frames=… wall_ms=… fps=… mode=FIFO size=… d3d11=… dcomp=…`（这条路径不单独给 acquire 与 present 计时，四个耗时字段不写），末行 `RESULT maint1 frames=<n> failures=<k> exit=<码>`；任一 `TEST` 不通过时退出码 4。各步与 CTS `vktWsiMaintenance1Tests.cpp` 的 `present_fence`、`release_images`、`present_modes` 三组次序一致。

### 独占全屏

- `-fse acquire|release|off` 把窗口建成盖满目标显示器（缺省主显示器）的无边框窗口，客户区与显示器矩形相同；画面与运行模式相同（固定深灰背景加一个 48×48 的慢速平移灰块），窗口出现时已是深灰。
- 交换链带 `VkSurfaceFullScreenExclusiveInfoEXT`（`APPLICATION_CONTROLLED`）与 `VkSurfaceFullScreenExclusiveWin32InfoEXT`（目标 `hmonitor`），尺寸必须与显示器一致。
- 取得之前把窗口提到前台并取键盘焦点，打印 `GetForegroundWindow` 与 `GetFocus` 是否为本窗口。两项都要为真，否则驱动拒绝进入独占。
- 每步一行：`fse acquire`、`fse exclusive: N/N frames presented`、`fse release`、`fse present after release`（要求返回 `VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT`）、`fse acquire again`、`fse exclusive again`。每次打印该步的 VkResult 与耗时。
- 全屏切换之间在同一状态停留不少于 3 s：进入全屏后呈现期间已超过 3 s 时不再补，离开全屏后补足 3 s 再重新取得，销毁之前在全屏再停留 3 s。进入与退出全屏各一次，画面静止，符合防闪烁规则。
- 末行 `RESULT fse mode=… frames=… failures=… exit=…`。

退出码与探针模式相同：0 全过；2 无 `vulkan-1.dll`；3 实例失败；4 Vulkan 调用失败；5 看门狗；6 无设备、无能呈现的队列族或缺 `VK_KHR_swapchain`；8 窗口失败；10 `abort()`；64 用法错。`-fmt` 与 `-cs` 的组合不在表面列表里时以 4 结束；`-list` 与 `-pwait`、`-pwait-present-only`、`-fse`、`-maint1` 同时给出，或 `-pwait`、`-pwait-present-only`、`-fse`、`-maint1` 中两者同时给出时打印一行 `ERROR` 并写出一组取值的 `pwait=`、`pwait_present_only=`、`fse=`、`maint1=`，以 64 结束。`-maint1` 缺扩展或特性时以 0 结束并在 `RESULT` 写 `skip=unsupported`。

## vkinterop

用途：核对 D3D11 与 Vulkan 用的是同一张纹理的同一份显存，两端读到的像素一致。Vulkan 画面经 D3D11 合成交换链上屏的路线（做法 B）靠的就是这一条通道：每张 Vulkan 交换链图像是一张 D3D11 共享纹理。

程序不带窗口，会话 0 可运行。它做两个方向：

1. D3D11 建一张 256×256 `B8G8R8A8_UNORM` 共享纹理，写图样 A，取 NT 句柄。
2. Vulkan 按 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT` 导入这张纹理，拷进主机缓冲，逐像素与图样 A 比。结果记在判据 `d3d11_to_vk`。
3. Vulkan 往同一张导入的图像写图样 B，D3D11 拷进 staging 纹理读回，逐像素与图样 B 比。结果记在判据 `vk_to_d3d11`。

两个方向用不同的图样。读回的是上一次留下的内容时，两个方向都不会通过。

```
mesa\tests\out\arm64\vkinterop.exe                # 板上：自动选支持渲染的 RK3588 适配器
mesa\tests\out\arm64\vkinterop.exe -linear         # 只按行主序导入（本项目驱动的做法）
mesa\tests\out\arm64\vkinterop.exe -ext d3d11      # 板上：D3D11 扩展互操作与 D3DKMT 事实记录
mesa\tests\out\x64\vkinterop.exe                   # 电脑：NVIDIA 上两个方向自测
mesa\tests\out\x64\vkinterop.exe -ext d3d11        # 电脑：NVIDIA 上运行 d3d11 扩展互操作组
mesa\tests\out\x64\vkinterop.exe -warp             # 电脑：D3D11 建在 WARP 上，只看 D3D11 侧
```

| 选项 | 含义 |
|---|---|
| `-warp` | D3D11 建在 WARP（Microsoft Basic Render Driver）上。WARP 没有对应的 Vulkan 设备，Vulkan 侧按适配器 LUID 匹配失败后退到第 0 个设备并打 `NOTE:`；这一路只说明 D3D11 侧与导入被拒时的返回码，不是通过判据 |
| `-linear` | 图像只按行主序（`VK_IMAGE_TILING_LINEAR`）导入，行距取 `vkGetImageSubresourceLayout` |
| `-optimal` | 图像只按驱动自选布局（`VK_IMAGE_TILING_OPTIMAL`）导入 |
| `-ext <组>` | 运行扩展互操作组：`d3d11`、`d3d12`、`vk`，或 `all`（依次执行 `d3d11`、`d3d12`、`vk` 三组）。全部离屏执行，不创建窗口，不绘制任何画面 |
| `-t <ms>` | 看门狗，超时硬退出（码 5），缺省 60000 |

选适配器按本文"缺省选适配器"一节的公共规则（代码在 `mesa/tests/vkinterop/vkinterop_adapter.h`）：开发板上虚拟显示器的适配器说明、厂商号与 GPU 相同，且在 DXGI 里排在前面，按"第一个非软件适配器"选会选中它，D3D 设备与 Vulkan 物理设备的 LUID 就对不上。基本两向核对与 `-ext` 各组共用这一个选法；`SELECT`、`EXCLUDE`、`NOTE` 行在基本核对里缩进四格，在 `-ext` 各组里以 `VKI-EXT <组> init ` 开头。Vulkan 侧再按选中适配器的 LUID 选物理设备，匹配不到时退到第 0 个设备并打 `NOTE`（`-ext` 各组是 `VKI-EXT <组> init note=luid_mismatch_fallback_pd0`）；板上出现这一行说明两侧不在同一块 GPU 上，后续判据不可信。

不给 `-linear`、`-optimal` 时先按行主序导入；两个方向有不一致就换驱动自选布局重运行一遍，并输出一行 `NOTE: tiling=linear did not pass; retrying with tiling=optimal`。选中的布局写在末行 `RESULT` 的 `tiling=`。

电脑上的原文（NVIDIA RTX 4070 SUPER 与 Vulkan 1.4.325，省略适配器枚举与逐条扩展）：

```
TEST d3d11_shared   PASS
TEST vk_device      PASS
    d3d11_to_vk: first bad px(4,0) got 16,25,58,255 want 23,51,93,255
 FAILED
NOTE: tiling=linear did not pass; retrying with tiling=optimal
    256x256 pixels match pattern A (tiling=optimal)
    256x256 pixels match pattern B (tiling=optimal)
TEST vk_import      PASS
TEST d3d11_to_vk    PASS
TEST vk_to_d3d11    PASS
RESULT pass=5 fail=0 exit=0 adapter="NVIDIA GeForce RTX 4070 SUPER" vk="NVIDIA GeForce RTX 4070 SUPER" vkapi=1.4.325 tiling=optimal
```

判据项：

| 项 | 看什么 |
|---|---|
| `d3d11_shared` | 选到适配器、建出 D3D11 设备、建出共享纹理、`IDXGIResource1::CreateSharedHandle` 给出 NT 句柄。纹理先按 `MISC_SHARED_NTHANDLE\|MISC_SHARED_KEYEDMUTEX` 建，无法创建时退到 `MISC_SHARED\|MISC_SHARED_NTHANDLE` 并写明返回码；实际用的组合打在这一步的 `misc=` 后面 |
| `vk_device` | `vulkan-1.dll` 载入、实例建出、选中设备、设备带 `VK_KHR_external_memory` 与 `VK_KHR_external_memory_win32`。设备缺这两个扩展时打原因并结束 Vulkan 侧（本项目驱动的导入由 Vulkan 驱动补） |
| `vk_import` | 格式可用性查询、`vkGetMemoryWin32HandlePropertiesKHR`、`vkCreateImage`、导入内存并绑定都成功；行主序时还要求 `rowPitch` 不小于 `宽×4`。任一步失败打印返回码与当时的布局名，后面的判据记 FAIL |
| `d3d11_to_vk` | D3D11 写的图样 A 经 Vulkan 读回逐像素一致 |
| `vk_to_d3d11` | Vulkan 写的图样 B 经 D3D11 读回逐像素一致 |

`RESULT` 行：`pass=`、`fail=`（上面五项）、`exit=`、`adapter=` 是 D3D11 适配器名、`vk=` 是 Vulkan 设备名、`vkapi=` 是该设备的 Vulkan 版本、`tiling=` 是最后用的布局（`linear` / `optimal` / `none`）。

### 显存布局：D3D11 共享纹理不一定是行主序

D3D11 共享纹理在显存里的排布由 D3D 驱动决定。程序按行主序导入时，NVIDIA 驱动把显存当行距 `宽×4` 的像素行读，读回的内容对不上：坐标图样的实测结果是每 4 行 × 4 列一块 64 字节的平铺布局（`logical row 0 col0..7 at byte: 0 4 8 12 64 68 72 76`，`logical row 1 … 16 20 24 28 80 84 88 92`）。同一张纹理按驱动自选布局导入后，两个方向都一致。

驱动自选布局下，方向一先把图像从 `VK_IMAGE_LAYOUT_UNDEFINED` 转到 `GENERAL` 再读 D3D11 写的内容（`vkinterop.c` 的 `vk_import`、`vk_read_image`）。规范允许驱动丢弃 `UNDEFINED` 的旧内容。因此方向一能否读到，取决于驱动在转布局时是否保留导入纹理的原内容。电脑上的 NVIDIA 驱动保留；本项目的驱动是否保留未验证。行主序那一路用 `VK_IMAGE_LAYOUT_PREINITIALIZED`，不受这条限制。

因此：

- 电脑上的 NVIDIA 驱动要按驱动自选布局（`VK_IMAGE_TILING_OPTIMAL`）导入，行距查询对它不适用，`vkGetImageSubresourceLayout` 的 `rowPitch` 作废。
- 本项目的路线里，显存由本项目的 D3D 用户态驱动与 GPU 内核驱动分配，Vulkan 驱动按导入的行距建线性图像（[Vulkan 设备与内存 › 显存与地址映射](../../../vulkan/device-memory/memory/README.md)）。板上按行主序导入即可，`RESULT` 行的 `tiling=linear` 是预期值。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 五项判据全过 |
| 1 | 有判据 FAIL（`RESULT` 行里的 `fail=` 大于 0） |
| 5 | 看门狗超时 |
| 10 | `abort()` |
| 64 | 用法错（未知参数、`-t` 越界） |
| 异常码 | 崩溃：末行 `RESULT pass=? fail=? exit=crash`，并把异常码与当时的步骤打到 stderr |

板上要得到什么：

```
vkinterop.exe                  # 缺省：先线性，必要时再试驱动自选布局
vkinterop.exe -linear          # 只要线性：这是本项目驱动应走的一路
```

- 两条都要运行完成、末行 `RESULT ... exit=0`，两个方向都 `match pattern`。
- 若要出结果必须靠 `-optimal`（末行 `tiling=optimal`），说明这块板上的 D3D 共享纹理不是行主序：记下 `vkGetImageSubresourceLayout` 的 `rowPitch` 与首个坏像素的坐标，据此判断 WSI 该按哪种布局建图像。
- 电脑上的 `-warp` 看 D3D11 侧与导入被拒时的返回码：WARP 的纹理在 NVIDIA 上被 `vkGetMemoryWin32HandlePropertiesKHR` 拒（`VK_ERROR_INITIALIZATION_FAILED`），判据 FAIL，属预期。

### 扩展互操作组（-ext d3d11）

`-ext` 各组全部在离屏缓冲与共享纹理上执行内存导入、复制、同步与读回比对，不创建窗口，不在屏幕上绘制任何内容，会话 0 可运行。明细行以 `VKI-EXT <组> test=<名>` 开头，每个子测试输出一行 `TEST <名> PASS|FAIL|SKIP`，全部组执行完毕后输出末行 `RESULT pass=<n> fail=<n> exit=<n> adapter="<D3D 适配器>" vk="<Vulkan 设备>" vkapi=<x.y.z>`。`-ext all` 依次执行 `d3d11`、`d3d12`、`vk` 三组。

`d3d11` 组按适配器 LUID 同时建立 D3D11 设备、Vulkan 设备与探针自身的 D3DKMT 设备（D3DKMT 入口在运行时从 `gdi32.dll` 按名解析，不链接 `gdi32.lib`），依次执行以下步骤：

1. `kmt_import`：D3D11 创建 256×256 `B8G8R8A8_UNORM` 纹理，标志为 `D3D11_RESOURCE_MISC_SHARED`（不包含 `NTHANDLE`），经 `IDXGIResource::GetSharedHandle` 取得全局句柄。探针先经 `D3DKMTQueryResourceInfo` 与 `D3DKMTOpenResource2` 读取并输出 `NumAllocations` 与资源级、分配级两级私有数据长度及头部字段；随后 Vulkan 按 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_KMT_BIT` 专用分配导入，执行 D3D11 至 Vulkan 与 Vulkan 至 D3D11 双向复制及逐像素比对。
2. 格式与多级 mip 核对（`fmt_r8g8b8a8_unorm` 等 12 项）：对 11 种 64×64 单级格式（颜色格式绑定 `SHADER_RESOURCE | RENDER_TARGET`，深度格式仅绑定 `DEPTH_STENCIL`）与 1 张 256×256 7 级 mip 的 `R8G8B8A8_UNORM` 纹理各创建一张 `SHARED | SHARED_NTHANDLE` 共享纹理，经 `IDXGIResource1::CreateSharedHandle` 取得 NT 句柄。探针输出 D3D11 创建与取句柄的 `HRESULT`，经 `D3DKMTQueryResourceInfoFromNtHandle` 与 `D3DKMTOpenResourceFromNtHandle` 读取并输出 `RKG_SURF_PRIV` 各字段与 `RKG_ALLOC_PRIV2.Size`；随后写入确定性图样，按 `VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT` 导入 Vulkan 并复制至主机缓冲逐字节比对全部 mip 级。
3. `optimal_import`：创建与 `kmt_import` 相同的 256×256 `B8G8R8A8_UNORM` 全局共享纹理，固定按 `VK_IMAGE_TILING_OPTIMAL` 与专用分配导入 Vulkan，执行双向复制与逐像素比对。
4. `keyed_mutex_nt` 与 `keyed_mutex_kmt`：分别创建 `SHARED_KEYEDMUTEX | SHARED_NTHANDLE`（NT 句柄）与 `SHARED_KEYEDMUTEX`（全局 KMT 句柄）的 256×256 `B8G8R8A8_UNORM` 纹理。D3D11 调用 `AcquireSync(0, 5000)`、写入图样 A、调用 `ReleaseSync(1)`；Vulkan 单次提交包含 `VkWin32KeyedMutexAcquireReleaseInfoKHR`（获取键 1、超时 5000 ms，释放键 2），在同一次提交中读出图样 A 并写入图样 B；D3D11 再调用 `AcquireSync(2, 5000)` 读回核对图样 B，最后调用 `ReleaseSync(0)` 归还键 0。
5. `km_fact`：使用第 4 步已归还至键 0 的 NT 共享纹理句柄，在探针自建的 D3DKMT 设备上调用 `D3DKMTOpenResourceFromNtHandle`，输出 `hKeyedMutex` 与 `hSyncObject`；依次调用 `D3DKMTAcquireKeyedMutex2`（键 0、超时 1000 ms，读取 `FenceValue`）、`D3DKMTSignalSynchronizationObjectFromCpu`（向 `hSyncObject` 发送 `FenceValue + 1`）、`D3DKMTReleaseKeyedMutex2`（释放至键 1、栅栏值 `FenceValue + 1`），再由 D3D11 调用 `AcquireSync(1, 1000)` 并输出各步返回码，用于确认键控互斥关联的同步对象是否接受 CPU 侧监视栅栏信号。
6. `km_fact2`：另建一张 `SHARED_KEYEDMUTEX | SHARED_NTHANDLE` 的 256×256 `B8G8R8A8_UNORM` 纹理，D3D11 先 `AcquireSync(0)`、`Flush`、`ReleaseSync(0)`，再由探针的 D3DKMT 设备打开，依次记录三组读数：对 `hSyncObject` 调用 `D3DKMTWaitForSynchronizationObjectFromCpu`（取回 `FenceValue`、不设异步事件）看同步对象是否接受 CPU 侧等待；`D3DKMTReleaseKeyedMutex2` 不带私有数据释放到键 1 后 D3D11 `AcquireSync(1, 1000)`；以及带 256、64、16、4 字节私有数据缓冲取得（取第一个返回 `0` 的长度）、原样交回同一缓冲释放后的 D3D11 `AcquireSync(1, 1000)`。释放值一律取取得时的 `FenceValue`，不发送 `FenceValue + 1`。一行 `test=km_fact2` 输出以上全部返回码、`v2_priv_size` 与前 64 字节私有数据。
7. `km_kmt_fact`：建一张 KMT 键控互斥纹理、一张不带键控互斥的 KMT 纹理与一张 NT 键控互斥纹理，经 `D3DKMTQueryResourceInfo`／`D3DKMTQueryResourceInfoFromNtHandle` 与 `D3DKMTOpenResource2`／`D3DKMTOpenResourceFromNtHandle` 读出三者的运行时私有数据（各一行 4 字节一组），再对两张 KMT 纹理的差异双字逐个试 `D3DKMTOpenKeyedMutex2` 与 `D3DKMTOpenSynchronizationObject`，输出偏移、值与两个返回码，成功的随即销毁。
8. `keyed_mutex_timeout`：D3D11 `AcquireSync(0)` 后不释放，Vulkan 以 `VkWin32KeyedMutexAcquireReleaseInfoKHR`（取键 0、超时 100 ms、不释放）提交一个空命令缓冲，记录 `vk_submit` 与 `elapsed_ms`；随后 D3D11 `ReleaseSync(0)` 并 `AcquireSync(0, 1000)` 记录 `d3d_reacq`，再 `ReleaseSync(0)`。`vk_submit=VK_TIMEOUT` 且 `d3d_reacq=0x00000000` 判 `PASS`，说明超时收尾没有占住互斥。

`keyed_mutex_timeout` 执行过之后，探针不再销毁 D3D11 与 Vulkan 设备：电脑上的驱动在这类取得超时的提交之后，销毁设备与上下文会一直阻塞，D3D11 与 Vulkan 的对象改由进程结束回收。这一子项的读数与判定不受影响。

`fmt_d16_unorm` 与 `fmt_d32_float` 各自使用独立的 D3D11 设备和立即上下文，子测试结束后立即释放。其它子测试使用组内共用设备；每项结束后调用 `GetDeviceRemovedReason`，如果不是 `S_OK`，输出 `VKI-EXT d3d11 device_removed after=<子测试名> reason=0x…`，释放并重建共用设备后继续。这样，运行时拒绝共享深度纹理导致的设备移除不会阻断后续格式、多级 mip、键控互斥与 `km_fact` 系列的取数。D3D11 拒绝创建纹理仍按原顺序判 `SKIP reason=d3d11_create_rejected`。

子测试判定表：

| 子测试 | 覆盖内容 | 判定规则 |
|---|---|---|
| `kmt_import` | 256×256 `B8G8R8A8_UNORM` 全局句柄（`D3D11_TEXTURE_KMT_BIT`）导入与双向读写 | 导入成功且两个方向全部像素一致判 `PASS`，否则判 `FAIL` |
| `fmt_r8g8b8a8_unorm`、`fmt_r8g8b8a8_srgb`、`fmt_r8g8b8a8_typeless`（按 `VK_FORMAT_R8G8B8A8_UINT` 导入）、`fmt_b8g8r8a8_srgb`、`fmt_r10g10b10a2_unorm`、`fmt_r16g16b16a16_float`、`fmt_r32g32b32a32_float`、`fmt_r16_uint`、`fmt_r8_unorm`、`fmt_d16_unorm`、`fmt_d32_float`、`fmt_r8g8b8a8_mips7` | 11 种 64×64 格式与 1 张 256×256 7 级 mip 的 NT 句柄导入及私有数据记录 | D3D11 拒绝创建共享纹理或拒绝生成 NT 句柄时输出 `HRESULT` 并判 `SKIP`；Vulkan 拒绝 `vkCreateImage` 或 `vkAllocateMemory` 等步骤时输出返回码并判 `FAIL`；导入成功且全部子资源字节比对一致判 `PASS` |
| `optimal_import` | 256×256 `B8G8R8A8_UNORM` 全局句柄按 `VK_IMAGE_TILING_OPTIMAL` 专用分配导入与双向读写 | 导入成功且两个方向全部像素一致判 `PASS`，否则判 `FAIL` |
| `keyed_mutex_nt`、`keyed_mutex_kmt` | NT 句柄与全局 KMT 句柄经 `VK_KHR_win32_keyed_mutex` 按键 0→1→2 双向交接 | Vulkan 设备未报告 `VK_KHR_win32_keyed_mutex` 时判 `SKIP`（`reason=no_extension`）；扩展存在时双向比对均一致判 `PASS`，否则判 `FAIL` |
| `km_fact` | D3DKMT 打开键控互斥资源、读取 `FenceValue`、CPU 信号 `hSyncObject` 与 D3D11 `AcquireSync(1)` | 事实记录项，输出全部句柄与返回码后计入 `PASS` |
| `km_fact2` | D3DKMT 打开另一张键控互斥纹理，CPU 等待 `hSyncObject`、不带私有数据释放后的 D3D11 `AcquireSync(1)`、带私有数据取得与释放后的 D3D11 `AcquireSync(1)` | 事实记录项，输出全部返回码、私有数据长度与内容后计入 `PASS`；建纹理或共享句柄失败时输出 `setup_missing` 后计入 `PASS` |
| `km_kmt_fact` | 三张纹理（KMT 键控互斥、KMT 普通、NT 键控互斥）的运行时私有数据，与差异双字的 `D3DKMTOpenKeyedMutex2`／`D3DKMTOpenSynchronizationObject` 返回码 | 事实记录项，输出私有数据与各候选偏移的返回码后计入 `PASS` |
| `keyed_mutex_timeout` | D3D11 持住键 0 时 Vulkan 以 100 ms 超时取得同一键，之后 D3D11 重新取得原键 | Vulkan 设备未报告 `VK_KHR_win32_keyed_mutex` 时判 `SKIP`（`reason=no_extension`）；`vk_submit=VK_TIMEOUT` 且 `d3d_reacq=0x00000000` 判 `PASS`，否则判 `FAIL` |

### 扩展互操作组（-ext d3d12）

```
mesa\tests\out\arm64\vkinterop.exe -ext d3d12
mesa\tests\out\x64\vkinterop.exe -ext d3d12
```

`d3d12` 组按适配器 LUID 建立 D3D12 与 Vulkan 设备，只创建堆、缓冲、纹理、命令列表与同步对象，不创建窗口，不绘制任何内容。D3D12 运行时经 `LoadLibraryA("d3d12.dll")` 与 `GetProcAddress("D3D12CreateDevice")` 加载，D3DKMT 入口仍从 `gdi32.dll` 动态解析；程序不新增 `d3d12.lib` 或 `gdi32.lib` 链接依赖。

| 子测试 | 步骤 | 判定规则 |
|---|---|---|
| `d3d12_heap` | 创建 256 KiB `DEFAULT` 共享堆，在偏移 0 放置缓冲并上传确定性图样；Vulkan 按 `D3D12_HEAP_BIT` 导入同一 NT 句柄，在偏移 0 绑定等长缓冲并复制到主机 | Vulkan 导入、绑定、复制均成功且 256 KiB 逐字节一致判 `PASS` |
| `d3d12_tex` | 分别创建 256×256 `R8G8B8A8_UNORM` 的 `ALLOW_RENDER_TARGET` 与 `ALLOW_UNORDERED_ACCESS` 共享纹理，按 `GetCopyableFootprints` 上传图样；Vulkan 按 `D3D12_RESOURCE_BIT`、`OPTIMAL` 与专用分配导入并读回。D3DKMT 明细输出资源级私有数据长度；长度足够时另输出描述块 `desc_version`、`desc_flags`、`desc_modifier` | 两张纹理均导入成功且全部像素一致判 `PASS`；任一方向失败判 `FAIL` |
| `d3d12_fence` | 正向将 D3D12 共享栅栏按 `D3D12_FENCE_BIT` 导入 Vulkan 时间线信号量；反向将 Vulkan 导出的时间线信号量交给 D3D12 `OpenSharedHandle` 打开为 `ID3D12Fence`。两个方向均核对 D3D12 信号 3、Vulkan 等 3，Vulkan CPU 信号 5、D3D12 读完成值，Vulkan 队列信号 7、D3D12 等 7 | 两个方向的三步都完成判 `PASS`；缺外部信号量或时间线能力判 `SKIP reason=no_extension` |
| `vk_export_to_d3d12` | Vulkan 创建并导出 256 KiB 设备本地 `OPAQUE_WIN32` 内存，写入图样；D3D12 打开共享句柄、查询 `ID3D12Heap`，在偏移 0 放置缓冲并读回。打开前经 D3DKMT 核对资源级私有数据含 `D12S` 描述块，缺少该描述块的其它厂商内存明确记失败，不进入不兼容的打开路径 | 描述块合格、D3D12 打开放置成功且读回逐字节一致判 `PASS`，否则判 `FAIL` |
| `fence_kmt_fact` | 对 D3D12 栅栏 NT 句柄依次调用 `D3DKMTOpenSyncObjectFromNtHandle2`，分别令 `Flags.NoGPUAccess=1` 与 `=0`，输出返回码和 `hSyncObject`；成功打开的同步对象立即销毁 | 事实记录项，计入 `PASS`；两种打开结果只记录，不要求都成功。前置对象或入口缺失时输出 `setup_missing`，不能把这种情况当作已取得打开事实 |

### 扩展互操作组（-ext vk）

```
mesa\tests\out\arm64\vkinterop.exe -ext vk
mesa\tests\out\x64\vkinterop.exe -ext vk
```

`vk` 组由父进程导出对象，启动同一程序的内部子进程 `-vkchild <子测试名> <句柄或父进程号>` 导入并核对。该参数只供父进程使用，不与 `-ext` 组合。NT 句柄通过 `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` 只继承指定句柄；KMT 全局句柄只传数值，不由任何一侧调用 `CloseHandle`。父进程在子进程退出前保持内存、同步对象和导出句柄有效，子进程退出码折回父进程的 `TEST PASS|FAIL`。子进程等待上限为 15 秒，超时会被终止并判失败。全部操作离屏，不创建窗口，不绘制任何内容。

| 子测试 | 父子进程协议 | 判定规则 |
|---|---|---|
| `vk_mem_nt` | 父进程导出可继承的 `OPAQUE_WIN32` NT 句柄并写入 256 KiB 图样；子进程继承同一句柄值、导入并读回 | 子进程导入成功且逐字节一致，退出码 0，父项判 `PASS` |
| `vk_mem_kmt` | 父进程导出 `OPAQUE_WIN32_KMT` 全局句柄并写入图样；子进程按数值导入并读回，两侧均不关闭该 KMT 句柄 | 子进程导入成功且逐字节一致，退出码 0，父项判 `PASS` |
| `vk_mem_name` | 父进程以 `Local\vkinterop-<父进程号>` 导出 `OPAQUE_WIN32` 内存；内部参数的数值携带父进程号，子进程据此重建名字并按名字导入 | 子进程导入成功且逐字节一致，退出码 0，父项判 `PASS` |
| `vk_timeline` | 父进程导出时间线信号量并提交 GPU 信号 4；子进程导入后等 4，再 CPU 信号 6；父进程等 6。实例按 Vulkan 1.1 建，`vkWaitSemaphores` 与 `vkSignalSemaphore` 作为 1.2 核心入口取不到，探针改取 `VK_KHR_timeline_semaphore` 的 KHR 别名 | 子进程退出码 0 且父进程等 6 成功判 `PASS`；缺外部信号量或时间线能力判 `SKIP reason=no_extension` |
| `vk_fence` | 父进程导出 `VkFence` 并以空提交发信号；子进程导入后调用 `vkWaitForFences` 与 `vkResetFences` 再退出；父进程随后查询状态 | 子进程退出码 0 且父进程读到 `VK_NOT_READY` 判 `PASS`；缺外部栅栏扩展判 `SKIP reason=no_extension` |

内存句柄属性查询失败时，探针会记录返回码并继续尝试实际导入；最终判定以导入、绑定、复制与读回结果为准。电脑驱动不支持某项句柄类型时可以出现 `FAIL`，但每组必须正常结束并输出 `RESULT ... exit=0` 或 `RESULT ... exit=1`，不能崩溃或挂死。`-ext all` 用于串联检查三组之间的资源释放与结果汇总。

驱动里的断言失败（`assert`）在两个架构上的表现不同：ARM64 的 Mesa 动态链接系统的 `ucrtbase.dll`，与探针共用同一份 C 运行库，探针的 `SIGABRT` 处理函数能写出 `ABORT: abort() during step '…'` 与 `RESULT ... exit=10`；x64 的 Mesa 静态链接 C 运行库，断言调用的是 Mesa 自己那份运行库的 `abort()`，以 `__fastfail` 结束进程，探针收不到信号，进程退出码为 `0xC0000409`（`-1073740791`），没有 `RESULT` 行，断言原文也不输出。x64 出现这个退出码时，按 ARM64 同一项的 `Assertion failed` 行查原因。

## d3d9probe

用途：记录 D3D9 运行时（`d3d9.dll`）在本机适配器上的现状——装哪个用户态驱动、`GetDeviceCaps(HAL)` 与 `CreateDeviceEx(HAL)` 返回什么码、进程里装了哪些图形模块；`-clear` 判"清成红色、呈现、读回一致"；`-tri` 用三组着色器版本画三角形并读回，`-ff` 用固定功能画三角形并读回，同时记运行时给没给带 `$FF` 注释的着色器，`-states` 画十七相状态画面并读回；`-tex` 用固定功能采样画 DXT1/3/5、渲染到纹理、立方体与体纹理、`StretchRect` 各一幅静止画面并读回；`-ff2` 画多灯光、镜面、顶点雾与表雾、纹理坐标变换八相；`-const` 画整数常量循环、布尔常量分支、流频率实例化、用户内存顶点与多流六相；`-query` 查事件完成、已知三角形的遮挡计数、时间戳递增与频率；`-share` 查 D3D9Ex 共享纹理跨进程与 D3D11 双向打开；`-fs` 查全屏独占、换 1280×720 再换回、最小化还原后 `Reset` 与重建、Gamma 设与还原；`-removed` 记设备移除后各入口的返回码；`-wpftier` 记 WPF 的渲染层级。程序只调运行时的公开 API，不改驱动，不改注册表；`-clear`、`-tri`、`-ff`、`-ff2`、`-states`、`-tex`、`-const`、`-query` 与 `-fs` 出可见画面，`-fs` 是全屏独占、要预约后运行。

```
mesa\tests\out\arm64\d3d9probe.exe                # 板上：缺省模式，Direct3DCreate9Ex
mesa\tests\out\arm64\d3d9probe.exe -9on12         # 板上：经 D3D9On12 拿 D3D9
mesa\tests\out\arm64\d3d9probe.exe -wpftier       # 板上：记 WPF 渲染层级，不建 D3D9 对象
mesa\tests\out\arm64\d3d9probe.exe -clear         # 板上：会话 1 红色窗口，读回比对
mesa\tests\out\arm64\d3d9probe.exe -tri           # 板上：会话 1 三组着色器三角形，读回比对
mesa\tests\out\arm64\d3d9probe.exe -ff            # 板上：会话 1 四相固定功能三角形，读回比对
mesa\tests\out\arm64\d3d9probe.exe -ff2           # 板上：会话 1 八相多灯光、镜面、雾与纹理变换，读回比对
mesa\tests\out\arm64\d3d9probe.exe -states        # 板上：会话 1 十七相状态画面，读回比对
mesa\tests\out\arm64\d3d9probe.exe -tex           # 板上：会话 1 七相纹理采样画面，读回比对
mesa\tests\out\arm64\d3d9probe.exe -const         # 板上：会话 1 六相常量、实例化、用户内存顶点与多流，读回比对
mesa\tests\out\arm64\d3d9probe.exe -query         # 板上：会话 1 事件、遮挡计数、时间戳与频率，读回比对
mesa\tests\out\arm64\d3d9probe.exe -share         # 板上：D3D9Ex 共享纹理跨进程与 D3D11 双向打开（无可见画面）
mesa\tests\out\arm64\d3d9probe.exe -removed       # 板上：等外部触发 GPU 复位，记移除后各入口的返回码（无可见画面）
mesa\tests\out\arm64\d3d9probe.exe -fs            # 板上（须预约）：全屏独占端到端，画面见"可见模式的画面"
mesa\tests\out\x64\d3d9probe.exe -warp            # 电脑：D3D12 设备建在 WARP 上，自检程序自身
mesa\tests\out\x64\d3d9probe.exe -warp -clear     # 电脑：-clear 的自检模式，不出 GPU 依赖
mesa\tests\out\x64\d3d9probe.exe -warp -tri       # 电脑：-tri 的自检模式，不出 GPU 依赖
mesa\tests\out\x64\d3d9probe.exe -warp -ff        # 电脑：-ff 的自检模式，不出 GPU 依赖
mesa\tests\out\x64\d3d9probe.exe -warp -states    # 电脑：-states 的自检模式，不出 GPU 依赖
mesa\tests\out\x64\d3d9probe.exe -warp -query     # 电脑：-query 的自检模式（q_ts_freq 在 D3D9On12 上 SKIP）
mesa\tests\out\x86\d3d9probe.exe -warp            # 电脑：32 位版同查
```

| 选项 | 含义 |
|---|---|
| 缺省 | `Direct3DCreate9Ex`，逐个适配器打 `GetAdapterIdentifier`（驱动名、厂商号）、`GetDeviceCaps(HAL)` 与 `CreateDeviceEx(HAL)` 的返回码 |
| `-9on12` | 先 `D3D12CreateDevice`（缺省适配器），再 `Direct3DCreate9On12Ex`。板上未有 D3D12 用户态驱动，`d3d12_device` 的返回码就是要记录的现状 |
| `-warp` | 同 `-9on12`，但 D3D12 设备建在 Microsoft Basic Render Driver（`IDXGIFactory4::EnumWarpAdapter`）上，不需要任何 GPU 厂商驱动，是电脑上运行通过探针自身逻辑的自检模式。与 `-9on12` 互斥 |
| `-clear` | 会话 1 的 256×256 可见窗口 `Clear` 成红色、`Present`、`GetRenderTargetData` 读回逐像素比对。可与 `-9on12`/`-warp` 同用。与 `-tri`、`-ff`、`-ff2`、`-states`、`-tex`、`-const` 互斥（七者驱动同一个可见窗口） |
| `-tri` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），三组着色器各画一次同一位置的三角形：vs_1_1/ps_1_4 绿、vs_2_0/ps_2_0 蓝、vs_3_0/ps_3_0 黄；每组 `Present` 后保持约 1.1 秒，`GetRenderTargetData` 读回三角形内外各一点比对。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-ff` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），不给任何着色器，固定功能画同一位置的三角形四幅，每幅只开被测的一项：基础绿（光照关，阶段 0 取顶点色）、开白色平行光青、雾全开蓝、两级纹理阶段相乘橙；每幅 `Present` 后保持约 1.1 秒并读回两点，末尾输出一行 `ff_umdlog:`。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-ff2` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），固定功能八相：方向光三角形、点光源与聚光灯的中央 64×64 点精灵、三盏灯相加的白方块、镜面绿方块、顶点雾与表雾各一幅蓝三角形、纹理坐标变换（3 倍缩放）的品红三角形；每幅 `Present` 后保持约 1.1 秒并读回内外两点，开头输出一行 `ff2:` 记录能力。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-states` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），画十七相静止画面，每幅只开被测的一项：Alpha 测试、用户裁剪面、点精灵、sRGB 写入，再加剔除、线框填充、点填充、深度偏移、双面模板、混合运算与独立 alpha、颜色写掩码、多渲染目标、采样寻址与边框色、各向异性、mip 偏移、sRGB 采样与顶点纹理；前四相与多数扩展相用固定功能，多渲染目标相用 ps_2_0、顶点纹理相用 vs_3_0。每幅 `Present` 后保持约 1.1 秒并读回各相比对点。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-tex` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），不给任何着色器，固定功能采样画七相静止画面：DXT1 红、DXT3 绿、DXT5 蓝三个采样三角形，渲染到纹理再采样（蓝底绿矩形），立方体纹理红，体纹理品红，`StretchRect` 黄矩形；每幅 `Present` 后保持约 1.1 秒并读回内外各一点，开头打两行 `tx:` 信息。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-const` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），六相：vs_3_0 整数常量 `rep` 循环（白三角）、ps_3_0 布尔常量分支（左绿右红两个三角）、流频率实例化（`SetStreamSourceFreq` 加 `DrawIndexedPrimitive` 画 2 个实例，左绿右黄）、用户内存顶点（`DrawPrimitiveUP`，青三角）、多流（stream 0 位置加 stream 1 颜色，黄三角）、索引的用户内存顶点（`DrawIndexedPrimitiveUP`，黄三角）；每幅 `Present` 后保持约 1.1 秒并读回两点，开头输出一行 `const:` 记录版本与流上限。可与 `-9on12`/`-warp` 同用，与其它可见模式互斥 |
| `-query` | 会话 1 的 256×256 可见窗口，固定深灰底（64,64,64），只有一幅绿色三角形画面（顶点与 `-tri` 相同），`Present` 后保持约 1.1 秒再读回、隐藏退出。同一帧上发六个查询：`EVENT`、两个 `OCCLUSION`（标准三角形与视口外三角形）、两个 `TIMESTAMP`、`TIMESTAMPFREQ`；前五个的取值与返回码逐个打印，`TIMESTAMPFREQ` 取不到合理频率时打记录行并 SKIP。可与 `-9on12`/`-warp` 同用，与其它模式互斥 |
| `-share` | 不出可见画面（隐藏焦点窗口）。D3D9Ex 建 64×64 A8R8G8B8 共享纹理（`D3DUSAGE_RENDERTARGET`、`D3DPOOL_DEFAULT`），`Clear` 填四象限后 `GetRenderTargetData` 自读回；起本 exe 的子进程（内部参数 `-sharechild <句柄>`）按共享句柄打开读回；D3D11（`LoadLibraryA("d3d11.dll")` 动态取）打开 D3D9Ex 纹理读回，以及反向打开 D3D11 的 `MISC_SHARED` 纹理（绑定 `RENDER_TARGET \| SHADER_RESOURCE`）读回；另建一张只绑 `RENDER_TARGET` 的 D3D11 共享纹理交 D3D9Ex 打开：D3D11 设备查到 `DisplayableTexture=1`（不在 `-9on12`/`-warp` 下）时计入 pass/fail（判据 `sh_rt_only`），否则只打一行 `share: record` 记录，不判。逐像素比对，容差 ±1。`-9on12`/`-warp` 下 D3D11 两项打记录行并 SKIP（D3D9On12 的共享句柄不是 D3DKMT 旧式句柄）。可与 `-9on12`/`-warp` 同用，与其它模式互斥 |
| `-wpftier` | 经 Windows PowerShell 读 WPF 的 `RenderCapability.Tier`（PresentationCore），打 `tier_raw`（原始值十六进制）与 `tier`（高 16 位，0/1/2）。不建 D3D9 对象，与其它模式互斥。层级本身是要记录的事实，不判对错 |
| `-fs` | 全屏独占端到端。按当前桌面模式（16 位桌面时找同尺寸的 `X8R8G8B8` 模式）建 `WS_POPUP` 全屏窗口与 HAL 设备：清成中灰、`Present`、保持 3 秒后读回中心与 (8,8)；`Reset` 到 1280×720、读回，再 `Reset` 回原模式、读回；最小化再还原模拟失去焦点，还原后 `Reset` 并重建、读回；Gamma 设一次 0.90、读回核对，再还原并核对；释放设备后核对桌面模式回到进入前的宽高与格式。显示模式切换 5 次、每次间隔至少 3 秒（上限 6 次），全屏期间同一时刻只有一种颜色：中灰；Gamma 一步整屏短暂轻微变暗 3 秒后还原。要预约后运行；电脑上只运行 `-h`，不进全屏。与其它模式（含 `-9on12`/`-warp`）互斥 |
| `-removed` | 不出可见画面（隐藏焦点窗口，不向可见窗口 `Present`）。建 HAL 设备后在 `-rmwait` 窗口里每 200 ms 查一次 `CheckDeviceState`；从外部触发 GPU 引擎复位后，逐个调用 `CheckDeviceState`、`TestCooperativeLevel`、`BeginScene`、`Clear`、`SetRenderState`、`CreateTexture`、`GetRenderTarget`、`Present`、`Reset`，判每个返回码是不是设备已走一类（`D3DERR_DEVICEREMOVED` 0x88760870、`D3DERR_DEVICELOST` 0x88760868、`D3DERR_DEVICENOTRESET` 0x88760869、`D3DERR_DEVICEHUNG` 0x88760874、`D3DERR_DRIVERINTERNALERROR` 0x88760827），进程不崩不挂；`EndScene` 照记不判。窗口内没有移除时两项 SKIP（`-warp`/`-9on12` 触发不了移除）。可与 `-9on12`/`-warp` 同用，与其它模式互斥 |
| `-rmwait <ms>` | `-removed` 等设备移除的窗口，5000～600000，缺省 30000 |
| `-t <ms>` | 看门狗，超时硬退出（码 4），缺省 20000（`-states`/`-fs` 为 120000，`-share` 为 60000，`-removed` 为 `-rmwait` 加 30000） |

- 判据：`runtime`（取得 `IDirect3D9Ex`）、`adapter_enum`（适配器数 ≥ 1）、`adapter_ident`、`caps_hal`、`create_hal`（三项取全部适配器的与）；`-9on12` 与 `-warp` 多 `d3d12_device`（D3D12 设备建成），`-warp` 再多 `warp_adapter`（枚举到软件适配器）。前置判据不通过时依赖项打 SKIP，不计 pass 也不计 fail。
- `-clear` 不打 `create_hal`，建设备由它自己的三项判：`clear_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功；交换效果用 `D3DSWAPEFFECT_COPY`，`Present` 之后后备缓冲内容保留，读回才有定义）、`clear_present`（`BeginScene`/`Clear`/`EndScene`/`Present` 都成功，四个返回码逐个打印）、`clear_red`（`GetRenderTargetData` 拷到系统内存表面逐像素比对，失败打首个坏像素坐标与取值；X8R8G8B8/A8R8G8B8 之外的格式打原因不比对）。`Present` 后保持约 2 秒再读回，Linkr 截图在这 2 秒里做。
- `-tri` 同样不打 `create_hal`，判据九项：`tri_tokens`（手写 ps_1_4 字节码的令牌流逐字段核对）、`tri_decl`（顶点声明加六份着色器对象都建成，逐个打印返回码）、`tri_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功，交换效果同为 `D3DSWAPEFFECT_COPY`）、`tri_draw1..3`（每组的 `BeginScene`/`Clear`/`SetVertexDeclaration`/`SetVertexShader`/`SetPixelShader`/`SetRenderState(CULLMODE)`/`DrawPrimitiveUP`/`EndScene`/`Present` 都成功，九个返回码逐个打印）、`tri_read1..3`（读回内一点 (128,145) 等于本组颜色、外一点 (24,40) 等于深灰底；失败打两组取值）。每组 `Present` 后保持约 1.1 秒再读回，Linkr 截图在保持段里做。
- `-tri` 的三角形与读回点（固定取值，失败时对账用）：顶点在像素 (72,180)、(184,180)、(128,76) 的中心，按 256×256 视口换算成 NDC；读回点内 (128,145)、外 (24,40)，离每条边至少 34 像素，半像素级的光栅化约定差影响不到。三组期望值：vs_1_1/ps_1_4 内点 0x0000FF00（绿）、vs_2_0/ps_2_0 内点 0x000000FF（蓝）、vs_3_0/ps_3_0 内点 0x00FFFF00（黄），外点一律 0x00404040。
- `-tri` 的着色器：五份用 Windows SDK 10.0.26100 的 `fxc` 预编译成数组嵌在源码里，编译命令在 `d3d9probe.c` 的数组注上。ps_1_4 没有可用的机器编译器：`fxc` 10.0.26100 返回 X3539（ps_1_x 已移除），本机 `d3dcompiler_40/41/42/47` 的 `D3DCompile` 都返回 `E_NOTIMPL`（0x80004001），因此按 D3D9 令牌格式手写（`def c0, 0, 1, 0, 1; mov r0, c0`）。
- 手写 ps_1_4 的令牌表（`tri_tokens` 每次照此核对）[SDK: shared/d3d9types.h:815-1041、1127-1210]：

  | 令牌 | 值 | 含义 |
  |---|---|---|
  | 0 | `0xFFFF0104` | 版本：高 16 位 0xFFFF 是像素着色器，8-15 位大版本 1，0-7 位小版本 4 |
  | 1 | `0x00000051` | DEF 指令（SM1 指令令牌不写长度，SM2 起长度在 24-27 位） |
  | 2 | `0xA00F0000` | 目的 c0：31 位置 1（参数令牌标记），寄存器 0，类型 CONST（28-30 位 = 2），写掩码全开 |
  | 3～6 | `0x00000000`、`0x3F800000`、`0x00000000`、`0x3F800000` | def 的四个浮点：绿 (0, 1, 0, 1) |
  | 7 | `0x00000001` | MOV 指令 |
  | 8 | `0x800F0000` | 目的 r0：31 位置 1，寄存器 0，类型 TEMP（0）；ps_1_4 的输出寄存器就是 r0 |
  | 9 | `0xA0E40000` | 源 c0：类型 CONST，swizzle 0xE4（不改写），无修饰 |
  | 10 | `0x0000FFFF` | END |

  手写时最容易漏的是参数令牌的 31 位：这一位为 0 时，D3D9 把它当指令令牌解析（0x000F0000 被读成 NOP 指令），`CreatePixelShader` 返回 `D3DERR_INVALIDCALL`（0x8876086C），`D3DDisassemble` 打出的 mov 没有目的操作数。

- `-ff` 同样不打 `create_hal`，判据十一项：`ff_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功，交换效果同为 `D3DSWAPEFFECT_COPY`）、`ff_texobj`（两级纹理阶段的两张 4×4 A8R8G8B8 单色纹理建成，SYSTEMMEM 锁内存填色后 `UpdateTexture` 拷进 DEFAULT 纹理；每步返回码打在一行。不走 MANAGED——D3D9On12 建 MANAGED 纹理失败）、`ff_state`（剔除关、雾参数、一盏白色平行光、FVF `XYZ|NORMAL|DIFFUSE|TEX1`、单位世界/观察/投影矩阵，11 个返回码逐个打印）、`ff_draw1..4`（每相的 `BeginScene`/`Clear`/`SetRenderState(LIGHTING)`/`LightEnable`/`SetRenderState(FOGENABLE)`/阶段 0 颜色运算与参数/阶段 1 颜色运算/`SetTexture`×2/`DrawPrimitiveUP`/`EndScene`/`Present` 都成功，13 个返回码逐个打印）、`ff_read1..4`（读回内一点等于本相期望色、外一点等于深灰底；失败打两组取值）。每幅 `Present` 后保持约 1.1 秒再读回，Linkr 截图在保持段里做。
- `-ff` 的四相与期望值（固定取值，失败时对账用）：顶点与读回点同 `-tri`；顶点全在 z=0.5 平面。基础相顶点色绿，阶段 0 `SELECTARG1(DIFFUSE)`，期望内点 0x0000FF00；光照相顶点色青，平行光 `Direction=(0,0,1)`、法线 `(0,0,-1)`，N·L=1，漫反射源是顶点色（D3DMCS_COLOR1，D3D9 缺省），环境项为 0、高光关，期望内点 0x00FFFF00；雾相线性雾 start=0.4、end=0.49，顶点深度 ≥ end，雾因子夹到 0，读回纯雾色蓝 0x000000FF（按视图深度或欧氏距离取都全雾，与运行时的深度取法无关）；纹理相顶点色白，阶段 0 `MODULATE(TEXTURE, DIFFUSE)`、阶段 1 `MODULATE(TEXTURE, CURRENT)`，tex0=(255,128,0)、tex1=(255,255,0)，乘积橙 0x00FF8000，乘数都是 0/128/255，8 位量化不引入舍入差。外点一律 0x00404040（深灰）。
- `-ff` 的四相各只开被测的一项，互不叠加：雾全开时读回只能是雾色，叠加会让纹理相读不出自己的结果。
- `-ff` 末尾输出一行 `ff_umdlog:`：扫本进程自己的 UMD 日志（`C:\rock5t\tmp\d3d10umd-<pid>.log`，UMD 是进程内 DLL）里的 `$FF`，打命中条数与首条原文；文件不在时照实打 `not found`。运行时把固定功能转成带 `$FF` 注释的着色器时，只有收方（用户态驱动）看得到字节码，探针只能经这份日志判它；这一行是记录不是判据。
- `-ff2` 同样不打 `create_hal`，判据十九项：`ff2_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功，交换效果同为 `D3DSWAPEFFECT_COPY`）、`ff2_texobj`（纹理坐标变换相的 2×2 四色 A8R8G8B8 纹理建成，SYSTEMMEM 锁内存填色后 `UpdateTexture` 拷进 DEFAULT 纹理；不走 MANAGED，同 `-ff`）、`ff2_state`（剔除关、光照关、雾关、镜面关、点缩放关、单位世界/观察/投影矩阵与材质源设置，失败打步名与返回码）、`ff2_draw1..8`（每相的 `BeginScene`/`Clear`/`SetMaterial`/灯光/雾/绘制/`EndScene`/`Present` 都成功，失败打步名与返回码）、`ff2_read1..8`（读回内点等于本相期望色、外点 (24,40) 等于深灰底；点光源、聚光灯、三盏灯相加（`multi`）与镜面相的内点是中央 (128,128)，三角形相的内点是 (128,145)）。每幅 `Present` 后保持约 1.1 秒再读回，Linkr 截图在保持段里做。
- `-ff2` 的八相与期望值（固定取值，失败时对账用）：`dir` 方向光 `Direction=(0,0,1)`、顶点法线 (0,0,-1)，N·L=1，读回绿 0x0000FF00；`point` 点光源在原点、点精灵顶点在 (0,0,0.5)、`Attenuation0=1`、`Range=10`，衰减恒 1，读回绿；`spot` 聚光灯在原点、方向 (0,0,1)、内/外锥 90°（半角 45°），顶点在轴上，聚光因子 1，读回绿；`multi` 方向红、点绿、聚光蓝三盏同开，三者 N·L 与衰减都是 1，漫反射相加读回白 0x00FFFFFF；`specular` 方向灯漫反射 0、镜面绿，材质镜面白、Power=8、镜面材质源是材质，顶点在 (0,0,0.5)、眼睛在原点，N·H=1，读回绿（镜面不生效读黑）；`vfog` 只开顶点雾（`FOGVERTEXMODE=LINEAR`、表雾关），线性 start=0.4、end=0.49，顶点 z=0.5 ≥ end，雾因子夹到 0，读回雾色蓝 0x000000FF；`tfog` 只开表雾（顶点雾关），参数同上，读回蓝；`texgen` UV (0.25,0.25) 经 `D3DTS_TEXTURE0` 3 倍缩放与 `D3DTTFF_COUNT2` 变成 (0.75,0.75)，2×2 纹理最近采样读回右下角品红 0x00FF00FF（变换不生效时读左上角红）。
- 点光源与聚光灯的 `Range` 必须非零：`Range=0` 时运行时按零范围处理，点/聚光灯贡献为 0（电脑 NVIDIA HAL 与 WARP 两路实测，读回黑）。平移矩阵在 2 分量纹理坐标上不生效，因此纹理变换相用缩放矩阵。
- `-const` 同样不打 `create_hal`，判据十七项：`cn_window`（可见窗口与 `CreateDeviceEx(HAL)` 成功）、`cn_shaders`（四份 vs_3_0 与一份 ps_3_0 着色器建成）、`cn_decl`（四份顶点声明建成）、`cn_buffers`（位置、实例、颜色三个顶点缓冲与索引缓冲建成并填好）、`cn_state`（公共状态）、`cn_draw1..6`（每相的 `BeginScene`/`Clear`/常量/声明/绘制/`EndScene`/`Present` 都成功，失败打步名与返回码）、`cn_read1..6`（读回两点等于本相期望值；分支相与实例化相读左右两个三角形中心 (64,145)/(192,145)，其余读 (128,145) 与 (24,40)）。每幅 `Present` 后保持约 1.1 秒再读回。
- `-const` 的六相与期望值（固定取值，失败时对账用）：`loop` vs_3_0 用 `rep i0` 循环 4 次、每次加 c0=(0.25,0.25,0.25,0)，i0 经 `SetVertexShaderConstantI` 设为 4，读回白 0x00FFFFFF（整数常量没送到或循环不执行读回黑）；`branch` ps_3_0 用 `if b0`，同一帧先设 b0=FALSE 画左三角（绿）、再设 b0=TRUE 画右三角（红），读回左绿右红（布尔常量没送到时两处都绿）；`instanced` stream 0 位置、stream 1 实例数据（x 偏移与颜色），`SetStreamSourceFreq(0, INDEXEDDATA|2)`、`SetStreamSourceFreq(1, INSTANCEDATA|1)` 后 `DrawIndexedPrimitive` 画 2 个实例，左实例绿、右实例黄（实例数丢失时两实例重叠或只画一个）；`up` `DrawPrimitiveUP` 画三角，颜色来自 c0 青 0x0000FFFF；`multistream` stream 0 位置、stream 1 颜色，`DrawPrimitive` 读回黄 0x00FFFF00；`upindexed` `DrawIndexedPrimitiveUP` 的位置与颜色都在 stream 0 的用户内存（步距 28 字节），读回黄。D3D9 的 UP 系列只支持单流（SDK 文档写明声明引用 stream 1 无效），因此这一相不绑第二流；多流由 `multistream` 相单独测。
- `-const` 的着色器是预编译字节码：四份 vs_3_0 用 Windows SDK 10.0.26100 的 `fxc` 编译，布尔分支的 ps_3_0 手写（`fxc` 把 HLSL 的 `bool` 落在 c 寄存器，不进 b 寄存器；这份字节码用 `D3DXAssembleShader` 汇编 `if b0` 后抄来）。
- `-query` 判据八项：`q_window`、`q_queries`（七个查询都建成，`GetDataSize` 分别是 4/4/8/8）、`q_event`（`Present` 之后 `GetData(NULL,0,D3DGETDATA_FLUSH)` 在 5 秒内返回 `S_OK`）、`q_occl`（标准三角形遮挡计数 5824±291）、`q_occl_zero`（视口外三角形的计数恰为 0）、`q_ts_inc`（第二个时间戳大于第一个）、`q_ts_freq`（频率在 1e3～1e12；查询不完成判 FAIL，取不到合理频率只在 `-9on12`/`-warp` 下打记录行并 SKIP）、`q_read`（读回内点绿、外点深灰底）。标准三角形的顶点与 `-tri` 相同，面积 5824 像素；像素中心采样与边规则让计数略少，电脑上 NVIDIA 原生 D3D9 与 D3D9On12 都实测 5768，因此容差取 ±5%。
- `-share` 判据：`sh_window`、`sh_create`（64×64 `A8R8G8B8`、`D3DUSAGE_RENDERTARGET`、`D3DPOOL_DEFAULT` 的共享纹理建成并取得非零共享句柄）、`sh_self`、`sh_child`、`sh_d3d11`、`sh_d3d9` 六项恒判；第七项 `sh_rt_only` 只在 D3D11 设备查到 `DisplayableTexture=1` 且不在 `-9on12`/`-warp` 下时判（`DisplayableSupported` 为 0 时的判法与该能力声明前相同：只记一行、不判）。四象限图样为左上黑、右上品红、左下青、右下蓝（内存序 B,G,R,A），容差 ±1。共享句柄是旧式全局句柄，不能 `CloseHandle`。`-9on12`/`-warp` 下 `sh_d3d11` 与 `sh_d3d9` 只在返回 `0x80070057` 时打返回码并 SKIP，其它失败仍判 FAIL。
- `-share` 的 `sh_d3d9` 用的 D3D11 纹理绑定 `RENDER_TARGET | SHADER_RESOURCE`：D3D11 运行时只在绑定恰为这一组合、或内核驱动声明了 `DisplayableSupported` 时，才把 D3D9 运行时要核对的宽、高与格式写进运行时私有数据（原因见[共享资源与显存让出](../../../d3d9/resources/shared-offer/README.md)的"D3D11 运行时什么时候写宽、高与格式"一节）。只绑 `RENDER_TARGET` 的纹理另记一行：

  ```
  share: record d3d11 bind=0x20 D3D9 open step=<create|handle|open> hr=<HRESULT> runtime[0..5]=<6 个双字> (<counted|not counted>; …)
  ```

  `step` 是走到的最后一步：建纹理、取共享句柄、D3D9 打开。`runtime[0..5]` 是运行时私有数据的前 6 个双字，第 3～6 个是宽、高、DXGI 格式与数组长；读不出运行时私有数据时为 `n/a`。第 3～6 个为 0 时，D3D9 运行时在调驱动之前回 `0x80070057`。行尾括号：D3D11 设备查到 `DisplayableTexture=1` 且不在 `-9on12`/`-warp` 下时打 `counted`，这一行跟着一行 `TEST sh_rt_only`；否则打 `not counted`、不判（与该能力声明前相同）。电脑上 NVIDIA 声明了该能力，这一行 `hr=0x00000000` 且计判 PASS（电脑实测）；声明前的板上记录是只绑 `RENDER_TARGET` 的纹理第 3～6 个双字为 0、D3D9 打开回 `0x80070057`（开发板实测，三个架构相同；声明能力后未上板复测）。
- `-fs` 同样不打 `create_hal`，判据十一项：`fs_window`（`WS_POPUP` 全屏窗口建成且 `CreateDeviceEx(HAL, fullscreen)` 成功；开头打 `GetAdapterDisplayMode`、`1280x720_listed`、`CheckDeviceType` 三行记录）、`fs_present`（第一帧的 `BeginScene`/`Clear`/`EndScene`/`Present` 返回码）、`fs_read1`（第一帧读回中心与 (8,8) 都是中灰 0x808080，尺寸等于进入时的桌面模式）、`fs_mode720`（`Reset` 到 1280×720 成功）、`fs_read2`（1280×720 的 `Present`、尺寸与读回）、`fs_modeback`（`Reset` 回原模式成功）、`fs_read3`（原模式的 `Present`、尺寸与读回）、`fs_reset`（最小化还原后 `TestCooperativeLevel` 到 `S_OK` 或 `D3DERR_DEVICENOTRESET`，`Reset` 成功；`fs: minimized TestCooperativeLevel=… lost=…` 一行记录失去焦点时观察到的返回码，不是判据）、`fs_rebuild`（重建后的 `Present`、尺寸与读回）、`fs_gamma`（`GetGammaRamp` 读回与设进去的 0.90 斜坡、还原后的原斜坡的最大差都不超过 512）、`fs_exit`（释放设备后 `GetAdapterDisplayMode` 回到进入前的宽高与格式）。
- `-fs` 的中灰是 0x808080（128,128,128）。`GetGammaRamp`/`SetGammaRamp` 没有返回码，Gamma 判据只能按读回的斜坡取值；还原用的是进入全屏时读到的原斜坡，不假定它是恒等表。
- `-removed` 判据四项：`rm_window`、`rm_alive`、`rm_removed`（在 `-rmwait` 窗口内等到 `CheckDeviceState` 返回 `D3DERR_DEVICEREMOVED`，打等到的毫秒数）、`rm_calls`（只判两项：`CheckDeviceState` 必须回设备已走一类；`ColorFill` 之后新发一次事件查询、带 `D3DGETDATA_FLUSH` 的 `GetData` 必须失败，但不必是设备已走一类——运行时认出移除后不再把查询送进驱动、按查询族自己返回失败码，整卡复位实测回 `D3DERR_INVALIDCALL`（`0x8876086c`），回 `S_OK`/`S_FALSE` 判 FAIL；判定项不满足时打印调用名与返回码，其余调用照记不判）。`EndScene` 的返回码照记但不参与判定。`-warp`/`-9on12` 触发不了移除，窗口到点后 `rm_removed` 与 `rm_calls` SKIP。
- `-states` 同样不打 `create_hal`，判据三十八项：`st_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功，交换效果同为 `D3DSWAPEFFECT_COPY`）、`st_texobj`（点精灵与边框色相的 2×2 四色纹理建成，SYSTEMMEM 锁内存填色后 `UpdateTexture` 拷进 DEFAULT，每步返回码打在一行；不走 MANAGED，同 `-ff`）、`st_extobj`（扩展相共用资源：D24S8 深度模板，不支持时退 D16；4×4 黄与 137 单色纹理、256×256 三级 mip 纹理（0/1/2 级红/绿/蓝）；多渲染目标的第 2 个渲染目标（与后备缓冲同格式）、ps_2_0、vs_3_0 与顶点声明；每项返回码输出一行）、`st_state`（剔除关、单位世界/观察/投影矩阵，4 个返回码逐个打印）、`st_draw1..17`（每相的 `BeginScene`/`Clear`/状态/绘制/`EndScene`/`Present` 都成功；前四相逐个打印返回码，扩展相输出一行 `ok` 或失败的步名与返回码）、`st_read1..17`（该相读回点全部等于期望值，失败打各点取值；多渲染目标相另读第 1 个渲染目标的中心点）。每幅 `Present` 后保持约 1.1 秒再读回，Linkr 截图在保持段里做。十七相各约 1.1 秒，没给 `-t` 时 `-states` 的缺省看门狗是 120 秒。
- `-states` 的四相与期望值（固定取值，失败时对账用）：三角形顶点位置同 `-tri`；alpha、clip 与 srgb 相是未变换顶点（`XYZ|DIFFUSE`）加单位矩阵，point 相是变换顶点（`XYZRHW|DIFFUSE|TEX1`）。alpha 相顶点 Alpha 顶点 255、底边 0（RGB 全绿），阶段 0 `SELECTARG1(DIFFUSE)` 把顶点 Alpha 直通进 Alpha 测试（`GREATEREQUAL`、`ALPHAREF`=128）：内点 (128,100) 插值 Alpha 196 保留、读回 0x0000FF00，内点 (128,170) 插值 Alpha 24.5 被拒、读回底色；两点都在三角形内，离 Alpha 边界 y=128.3 各 28 与 42 像素。clip 相裁剪面 (1,0,0,0)，D3D9 保留点积 ≥ 0 的一侧，单位变换下点积就是 NDC x：内点 (160,165) x=+0.254 读回绿，内点 (96,165) x=−0.246 被裁读回底色。point 相 `POINTSIZE`=64（XYZRHW 顶点按屏幕像素、不做深度缩放，点占像素 [96,160) 见方），`POINTSPRITEENABLE` 让纹理坐标横跨整点生成 (0,0)→(1,1)，最近采样下 (112,112)/(144,112)/(112,144)/(144,144) 四点各取一个纹素，期望红 0x00FF0000、绿 0x0000FF00、蓝 0x000000FF、品红 0x00FF00FF；点尺寸不生效则四点全为底色，坐标生成不生效则四点同色。srgb 相顶点绿通道线性 64/255，`SRGBWRITEENABLE` 写回时按 D3D9 规范曲线 1.055·x^(1/2.4)−0.055 编码，0.25098 映射到 137.21，取整与截断都落 137：内点 (128,145) 读回 0x00008900，外点 (24,40) 读回底色（`Clear` 不经这条转换）。各相把四个状态开关（`ALPHATESTENABLE`、`CLIPPLANEENABLE`、`POINTSPRITEENABLE`、`SRGBWRITEENABLE`）都显式设全、只开被测项，`LIGHTING` 一律关（D3D9 缺省开光照，FVF 没有法线时几何全黑），互不叠加。
- `-states` 的扩展十三相与期望值（固定取值，失败时对账用）：`cull` 在 `CULL_CW` 下画屏幕逆时针的标准三角形（绿，内点 0x0000FF00）与先铺蓝底、屏幕上顺时针的右移三角形（红，被剔掉后右点读蓝 0x000000FF）；`fill` 用 `D3DFILL_WIREFRAME` 画标准三角形，内点读底色、底边横线过 (128,180) 读绿；`pointfill` 用 `D3DFILL_POINT` 只画三个顶点，内点读底色、(128,76) 读绿；`depthbias` 先画红三角（z=0.5，写深度）再以 `DEPTHBIAS=-0.25`（归一化深度单位）画同位置绿三角，深度 `LESS` 下绿盖过红；`stencil2` 在 `TWOSIDEDSTENCILMODE` 下让 CW 面 `INVERT`、CCW 面 `KEEP`，第一遍不写颜色，第二遍用 `EQUAL 0xFF` 重画两个三角形，右半点绿、左半点底色；`blend` 先画底色 (60,80,0) 的三角形，再以 `BLENDOP=SUBTRACT`、`SRCBLEND=DESTBLEND=ONE` 叠 (200,150,0)，读回 (140,70,0)，同时开 `SEPARATEALPHABLENDENABLE`（alpha 因子 `ONE/ZERO`，被错用到 RGB 时结果会变）；`writemask` 在 `COLORWRITEENABLE=RED` 下画 (128,255,255) 三角，红通道 128、绿蓝留底色 64，读回 (128,64,64)；`mrt` 用 ps_2_0 同时写 oC0 绿、oC1 蓝，后备缓冲内点读绿、第 1 个渲染目标内点读蓝；`border` 设 `ADDRESSU/V=BORDER`、边框色黄、三顶点 UV (1.5,1.5)，读回黄；`aniso` 设 `MINFILTER=ANISOTROPIC`、`MAXANISOTROPY` 取能力上限（上限 16），4×4 黄纹理缩小采样读回黄；`mipbias` 用 256×256 三级纹理（红/绿/蓝）加 `MIPMAPLODBIAS=+3`，自然 LOD 约 1.2，读回 2 级蓝（偏移不生效时读 1 级绿）；`srgbread` 在 `SRGBTEXTURE=1` 下采样 137，线性化后写回 64，读回 0x00004000；`vertextex` 用 vs_3_0 从 `D3DVERTEXTEXTURESAMPLER0` 以 `texldl` 取 (0.5,0.5) 的黄纹素输出到 oD0，读回黄。
- `-states` 的超大深度偏移相 `biasmax`（`st_read20`，排在双源混合相之前）：同 `depthbias`，偏移取 `DEPTHBIAS=-1000`，D3D9On12 换算成 D3D12 的 `DepthBias=INT_MIN`；红之前先在右侧画一个蓝三角作对照。期望 (128,145) 读回绿 0x0000FF00、(192,145) 读回蓝 0x000000FF、(24,40) 是底色（偏移后的深度钳制到 `MinDepth=0`）。双源混合相是 `st_read21`。
- `-states` 开头输出一行 `st:` 信息（记录不是判据）：`GetDeviceCaps(HAL)` 的 `max_user_clip_planes`、`max_point_size`、`max_aniso`、`num_rt`、`D3DSTENCILCAPS_TWOSIDED` 读出的 `stencil2`、`VertexTextureFilterCaps` 读出的 `vertex_tex`，加 `CheckDeviceFormat(X8R8G8B8, D3DUSAGE_QUERY_SRGBWRITE)` 的返回码。D3D9 没有 sRGB 写入的总能力位，格式支持只能这样查。
- `-tex` 同样不打 `create_hal`，判据二十项：`tx_window`（可见窗口建成且 `CreateDeviceEx(HAL)` 成功，交换效果同为 `D3DSWAPEFFECT_COPY`）、`tx_texobj`（三张 4×4 的 DXT1/3/5 压缩纹理建成，SYSTEMMEM 锁内存填一个压缩块后 `UpdateTexture` 拷进 DEFAULT，每张的返回码输出一行；不走 MANAGED，同 `-ff`）、`tx_rtexobj`（256×256 的 `D3DUSAGE_RENDERTARGET` 纹理与它的 0 级表面建成）、`tx_cvtexobj`（六面同红的 4×4 立方体纹理逐面填色后 `UpdateTexture` 拷进 DEFAULT，加 4×4×4 的体纹理按 RowPitch/SlicePitch 填色后拷进 DEFAULT，返回码输出一行）、`tx_strobj`（`StretchRect` 的源纹理按后备缓冲格式建并拷进 DEFAULT，加 0 级表面；后备缓冲先经 `GetRenderTarget` 取到，rtt 相的返回目标与 stretch 相的目的地都是它）、`tx_state`（剔除关、光照关、单位世界/观察/投影矩阵、阶段 0 寻址 `WRAP` 与最近过滤，9 个返回码逐个打印）、`tx_draw1..7` 与 `tx_read1..7`（七相各一幅静止画面，每幅 `BeginScene`/`Clear`/阶段 0 状态七项/`SetFVF` 加 `SetTexture`/绘制或 `StretchRect`/`EndScene`/`Present` 都成功，返回码逐个打印；读回内一点等于本相期望色、外点等于期望底色，失败打两组取值）。每幅 `Present` 后保持约 1.1 秒再读回，Linkr 截图在保持段里做。
- `-tex` 的七相与期望值（固定取值，失败时对账用）：三角形与读回点同 `-tri`（顶点像素 (72,180)、(184,180)、(128,76)，内点 (128,145)、外点 (24,40)），顶点 UV (0,0)/(1,0)/(0,1)，内点的纹理坐标是重心权 (0.332,0.337)；顶点漫反射一律白（MODULATE 下纹理色直通），光照一律关（同 `-states`）。dxt1/dxt3/dxt5 相各绑一张 4×4 的 DXT1/DXT3/DXT5 压缩纹理——4×4 恰好一个压缩块，填纯色：颜色 0 项写红 565 `0xF800`/绿 `0x07E0`/蓝 `0x001F`，其余项 0、索引全 0（全部纹素取颜色 0 项）；DXT3 的 Alpha 半字节全 `0xF`、DXT5 的 a0=255 且索引 0，都是按位扩展的精确 255，无量化差。期望内点红 `0x00FF0000`、绿 `0x0000FF00`、蓝 `0x000000FF`。rtt 相先在 RENDERTARGET 纹理上 Clear 全蓝、Clear 绿矩形 (96,96)-(192,192)、把标准三角形画进去（顶点色绿，阶段直通），再换回后备缓冲绑上它、画盖满视口的大三角形（NDC (-1,-1)/(3,-1)/(-1,3)，UV = 像素/256）采样：内点 UV (0.502,0.568) 落在绿矩形读回绿，外点 UV (0.096,0.158) 落在蓝底读回蓝 `0x000000FF`（与后备缓冲的深灰底不同色，采样真的取到了这张纹理）。cube 相六面同红的立方体纹理，FVF 纹理坐标取 3 个分量（`D3DFVF_TEXCOORDSIZE3`），三顶点同 (0,0,1)：方向 +z 选 +Z 面、面内坐标 (0,0)，内点读回红。vol 相 4×4×4 各体素同品红的体纹理，三顶点同 (0.5,0.5,0.5)，内点读回品红 `0x00FF00FF`。stretch 相不绑纹理不画三角形，把 4×4 单色黄纹理（按后备缓冲格式建，避免格式转换）的 0 级表面 `StretchRect` 拉伸到后备缓冲矩形 (64,96)-(192,224)：内点 (128,145) 在矩形内读回黄 `0x00FFFF00`，外点 (24,40) 在外读回深灰底。
- `-tex` 开头打两行 `tx:` 信息（记录不是判据）：`GetDeviceCaps(HAL)` 的 `TextureCaps` 立方体/体纹理能力位，加 DXT1/3/5 与立方体、体纹理格式（A8R8G8B8）的 `CheckDeviceFormat` 返回码。
- `-wpftier` 的判据 `wpftier`：PowerShell 退出码 0 且解析出层级值；失败打 PowerShell 的退出码，装配集或属性取不到时打原因。
- 末行 `RESULT pass=<p> fail=<f> exit=<码> mode=<default|9on12|warp|wpftier> adapters=<n>`。退出码：0 = 全对；1 = 判据有 FAIL；4 = 看门狗超时；10 = `abort()`；64 = 用法错误（含 `-wpftier` 与其它模式同用、各可见模式同用、`-fs` 与 `-9on12`/`-warp` 同用）；0xC0000005 等 = 崩溃（CRASH 段）。
- 开头一行 `session=<n>`：`-clear`、`-tri`、`-ff`、`-ff2`、`-states`、`-tex`、`-const`、`-fs` 与 `-removed` 要会话 1（可见桌面），运行之前先核对。
- `-wpftier` 之外的模式输出末尾打进程模块列表：匹配 `rk3588gpu_umd`、`d3d10warp`、`d3d9on12` 三个名字，命中逐个打全路径，末行汇总 `modules: rk3588gpu_umd=<loaded|absent> d3d10warp=… d3d9on12=…`。
- `-warp` 为什么经 D3D9On12：dxgkrnl 给软件适配器（厂商号 0x1414、设备号 0x008c）的 DX9 用户态驱动名确实是 `d3d10warp.dll`（它也导出 D3D9 的 `OpenAdapter`），但 `d3d9.dll` 枚举适配器时不列软件适配器（电脑上实测 `Direct3DCreate9Ex` 只列硬件适配器），D3D9 API 又没有选适配器的入口。因此电脑上的 WARP 路走 D3D9On12 + D3D12 WARP，一样不依赖 GPU 厂商驱动。不装兼容性设置就到不了这条路；`ForceWARP` 只对装了该兼容性设置的程序生效。

### 输出

电脑上的原文（NVIDIA RTX 4070 SUPER，`mesa\tests\out\x64\d3d9probe.exe`；只留判定要用的行）：

```
TEST runtime       PASS hr=0x00000000
TEST adapter_enum  PASS
TEST adapter_ident PASS
TEST caps_hal      PASS
TEST create_hal    PASS
modules: rk3588gpu_umd=absent d3d10warp=absent d3d9on12=absent
RESULT pass=5 fail=0 exit=0 mode=default adapters=1
```

`-warp` 比缺省多 `d3d12_device` 与 `warp_adapter` 两项，模块列表里 `d3d10warp=loaded`：

```
TEST warp_adapter  PASS hr=0x00000000
TEST d3d12_device  PASS hr=0x00000000
TEST runtime       PASS hr=0x00000000
TEST adapter_enum  PASS
TEST adapter_ident PASS
TEST caps_hal      PASS
TEST create_hal    PASS
modules: rk3588gpu_umd=absent d3d10warp=loaded d3d9on12=absent
RESULT pass=7 fail=0 exit=0 mode=warp adapters=1
```

`-9on12` 比 `-warp` 少 `warp_adapter` 一项，电脑上 6 项全对，模块列表里 `d3d9on12=loaded`。

`-warp -clear`（红色窗口保持约 2 秒后读回；`format=0x00000016` 是 `D3DFMT_X8R8G8B8`，跟着桌面格式）：

```
TEST clear_window  PASS hr=0x00000000
  clear: BeginScene/Clear/EndScene/Present hr=0x00000000/0x00000000/0x00000000/0x00000000 color=0x00ff0000
TEST clear_present PASS hr=0x00000000
  clear_red: 256x256 format=0x00000016 match=yes
TEST clear_red     PASS
RESULT pass=9 fail=0 exit=0 mode=warp adapters=1
```

`-wpftier`（不建 D3D9 对象，因此没有 `runtime` 等项，`mode=wpftier`）：

```
  wpftier: powershell exit=0 tier_raw=0x00020000 tier=2
TEST wpftier      PASS
RESULT pass=1 fail=0 exit=0 mode=wpftier adapters=0
```

`-warp -tri`（深灰窗口出现后绿、蓝、黄三个三角形各保持约 1.1 秒；`format=0x00000016` 同 `-clear`）：

```
TEST tri_tokens    PASS
TEST tri_window    PASS hr=0x00000000
TEST tri_decl      PASS
TEST tri_draw1     PASS hr=0x00000000
  tri_read[0]: in=(128,145) got=0x0000ff00 want=0x0000ff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST tri_read1     PASS
TEST tri_draw3     PASS hr=0x00000000
  tri_read[2]: in=(128,145) got=0x00ffff00 want=0x00ffff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST tri_read3     PASS
RESULT pass=13 fail=0 exit=0 mode=warp adapters=1
```

`-warp -ff`（深灰窗口出现后绿、青、蓝、橙四个固定功能三角形各保持约 1.1 秒；`ff_umdlog` 在电脑上如实打 `not found`——这条路没有本项目的用户态驱动）：

```
TEST ff_window     PASS hr=0x00000000
TEST ff_texobj     PASS
TEST ff_state      PASS
TEST ff_draw1      PASS hr=0x00000000
  ff_read[0] base: in=(128,145) got=0x0000ff00 want=0x0000ff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST ff_read1      PASS
TEST ff_draw4      PASS hr=0x00000000
  ff_read[3] tex: in=(128,145) got=0x00ff8000 want=0x00ff8000 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST ff_read4      PASS
ff_umdlog: C:\rock5t\tmp\d3d10umd-48996.log not found (no rk3588 UMD file log in this process)
RESULT pass=15 fail=0 exit=0 mode=warp adapters=1
```

`-warp -states`（十七幅；开头的 `st:` 信息行在电脑上打 `srgb_write(X8R8G8B8) hr=0x8876086c (unsupported)`——D3D9On12 不接受 `D3DUSAGE_QUERY_SRGBWRITE` 的格式查询，但下面 srgb 相的读回证明 `SRGBWRITEENABLE` 仍然生效，因此这行只记录不判定）：

```
  st: GetDeviceCaps(HAL) hr=0x00000000 max_user_clip_planes=8 max_point_size=8192.0 srgb_write(X8R8G8B8) hr=0x8876086c (unsupported)
TEST st_window     PASS hr=0x00000000
TEST st_texobj     PASS
TEST st_state      PASS
  st_read[0] alpha: (128,100) got=0x0000ff00 want=0x0000ff00 (128,170) got=0x00404040 want=0x00404040 match=yes
TEST st_read1      PASS
  st_read[3] srgb: (128,145) got=0x00008900 want=0x00008900 (24,40) got=0x00404040 want=0x00404040 match=yes
TEST st_read4      PASS
RESULT pass=42 fail=0 exit=0 mode=warp adapters=1
```

`-warp -tex`（七幅；DXT1/3/5 的纯色块按位扩展是精确 255/0，读回无量化差；rtt 相的采样三角形盖满视口，外点读回的是纹理的蓝底而不是后备缓冲的深灰底；开头的两行 `tx:` 信息在电脑上能力位全 1、五项格式查询全 `0x00000000`）：

```
TEST tx_window     PASS hr=0x00000000
TEST tx_texobj     PASS
TEST tx_rtexobj    PASS
TEST tx_cvtexobj   PASS
TEST tx_strobj     PASS
TEST tx_state      PASS
  tx_read[0] dxt1: in=(128,145) got=0x00ff0000 want=0x00ff0000 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST tx_read1      PASS
  tx_read[6] stretch: in=(128,145) got=0x00ffff00 want=0x00ffff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
TEST tx_read7      PASS
RESULT pass=24 fail=0 exit=0 mode=warp adapters=1
```

`-warp -query`（深灰窗口里一个绿三角形保持约 1.1 秒，随后读回；`q_ts_freq` 在 D3D9On12 上 SKIP，其余全过）：

```
  q_event: GetData(NULL,0,flush) complete after 0 ms hr=0x00000000; GetData(dw,4,0) hr=0x00000000 dw=0x1
  q_occl: count=5768 want=5824 tol=291 delta=-56 after 0 ms hr=0x00000000 ok
  q_occl_zero: count=0 want=0 after 0 ms hr=0x00000000
  q_ts_freq: SKIP under -9on12/-warp
  q_ts_inc: ts1=179344055751959142 ts2=179344055751960678 delta=1536 ticks after 0 ms hr=0x00000000
  q_read: in=(128,145) got=0x0000ff00 want=0x0000ff00 out=(24,40) got=0x00404040 want=0x00404040 match=yes
RESULT pass=11 fail=0 exit=0 mode=warp adapters=1
```

`-warp -share`（不出可见画面）。D3D9 设备真在 D3D9On12 上时，D3D11 两项打返回码后 SKIP，`RESULT pass=8`：

```
  share: CreateTexture(shared) 64x64 A8R8G8B8 RENDERTARGET DEFAULT hr=0x00000000 tex=… handle=0xc0001d02
  share: self readback match
  share: child pid=12680 deadline=50000 ms exit=0x0
    child: SHARECHILD match=yes
  share: cross-process open of the D3D9Ex texture match
  share: D3D11 OpenSharedResource(0xc0001d02) hr=0x80070057 tex=0000000000000000
  share: SKIP sh_d3d11 reason=d3d9on12-shared-handle-not-d3dkmt hr=0x80070057
RESULT pass=8 fail=0 exit=0 mode=warp adapters=1
```

D3D9 设备落在电脑的 NVIDIA 上时（D3D9On12 没有接管），D3D11 两项仍然判定，`RESULT pass=10`。`kmt d3d11-created` 一行的第 3～6 个双字是宽 64、高 64、格式 0x57 与数组长 1，描述里的绑定是 0x28；只绑 `RENDER_TARGET` 的记录行在 NVIDIA 上也打得开：

```
  share: kmt d3d11-created runtime[104 B]: 00000068 00000004 00000040 00000040 00000057 00000001 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000003 00000040 00000040 00000001 00000001 00000057 00000001 00000000 00000000 00000028 00000000 00000002
  share: D3D9 CreateTexture(open d3d11 handle 0x40004282) hr=0x00000000 tex=…
  share: D3D9 read of the D3D11 shared texture match
  share: record d3d11 bind=0x20 D3D9 open step=open hr=0x00000000 runtime[0..5]=00000068 00000004 00000040 00000040 00000057 00000001 (not counted; RENDER_TARGET-only textures need the kernel driver to declare DisplayableSupported)
TEST sh_d3d9       PASS
RESULT pass=10 fail=0 exit=0 mode=warp adapters=1
```

`-warp` 下 `sh_rt_only` 恒不判（上面的样例是 `-warp` 路）；缺省模式（D3D9 与 D3D11 都在本机 NVIDIA 上）时 `DisplayableTexture=1`，`sh_rt_only` 计判：

```
  share: D3D9 read of the D3D11 shared texture match
  share: record d3d11 bind=0x20 D3D9 open step=open hr=0x00000000 runtime[0..5]=00000068 00000004 00000040 00000040 00000057 00000001 (counted; the D3D11 device reports DisplayableTexture=1)
TEST sh_rt_only    PASS
TEST sh_d3d9       PASS
RESULT pass=9 fail=0 exit=0 mode=default adapters=1
```

`-warp -removed`（不出可见画面；等满 30000 ms 没有移除，两项 SKIP）：

```
  removed: baseline CheckDeviceState=0x00000000 TestCooperativeLevel=0x00000000 (want S_OK before the reset)
  removed: waiting up to 30000 ms for device removal; trigger the GPU engine reset now
  removed: CheckDeviceState=0x00000000 after 29844 ms (want D3DERR_DEVICEREMOVED=0x88760870)
  removed: SKIP rm_removed reason=no-device-removal-within-30000-ms (the PC WARP/-9on12 path has no removal trigger)
RESULT pass=6 fail=0 exit=0 mode=warp adapters=1
```

`-fs` 在电脑上不运行，只运行 `-h`（帮助里写明全屏画什么、切换次数与间隔）。

### 板上要得到什么

- 第一轮（现行驱动包，不改驱动）：三个架构各运行一次缺省模式、`-9on12` 与 `-wpftier`，记下 `CreateDeviceEx(HAL)` 的返回码、`modules:` 一行原文、WPF 渲染层级、板上有没有 `System32\d3d9on12.dll`。缺省模式预期 `caps_hal` 与 `create_hal` FAIL、`modules:` 里 `rk3588gpu_umd=loaded`——UMD 被装进进程但取不到 `OpenAdapter`，运行时返回 `E_FAIL`（现状与依据见 [D3D9 › 多架构与转发](../../../d3d9/loading/README.md#多架构与转发)，未在板上核过）。
- 用户态驱动能让 D3D9 取到 HAL 设备后，判据是 `-clear`：三个架构在会话 1 都建成 HAL 设备，用户态日志有 `Interface=9` 与接受的 `Version`，`clear_red` 读回全红，Linkr 截到红色窗口；`modules:` 里 `rk3588gpu_umd=loaded`。
- `-tri`、`-ff` 与 `-states` 只记结果与日志。三组 `tri_read` 的结果按着色器版本归类（1.x、2.x、3.x 各一组），失败组写明内点与外点的取值。`-ff` 的四相 `ff_read` 与 `ff_umdlog:` 一行照同样口径记：四相读回判固定功能的三角形、光照、雾与两级纹理阶段在这块板上画得对不对；`ff_umdlog:` 与用户态日志原文判运行时给没给带 `$FF` 注释的着色器；若 `hits=0`，把用户态日志原文一并收回。`-states` 的四相 `st_read` 照同样口径记，失败相把各点取值与开头的 `st:` 信息行一并收回，判是能力没报、状态没接还是画错。
- `-tex` 只记结果与日志。七相 `tx_read` 按类别归类记：dxt1/dxt3/dxt5 三相判压缩纹理的资源路径与采样，rtt 相判渲染目标纹理，cube 相判立方体纹理，vol 相判体纹理，stretch 相判 `StretchRect`。失败相把各点取值与开头的两行 `tx:` 信息一并收回，判是资源路径还是采样路径的问题。
- `-query` 与 `-share` 三个架构都判 `RESULT … fail=0`。`-query` 带回 `q_occl` 的计数、两个时间戳与 `q_ts_freq` 的频率原值（本驱动预期 1e9），失败项把返回码与取值带回；`-share` 带回共享句柄原值、子进程的 `SHARECHILD` 行与四路的 `CreateTexture`/`OpenSharedResource`/`GetSharedHandle` 返回码，失败路把首个坏像素带回；`kmt d3d11-created` 的运行时私有数据一行第 3～6 个双字应为宽、高、格式与数组长；`share: record` 一行照原文带回——内核驱动声明 `DisplayableSupported` 后这一项计判（`TEST sh_rt_only`，板上应 PASS），带回该行与 TEST 行。
- `-removed` 判 `RESULT … fail=0`：先起探针（它会打 `removed: waiting up to …`），再按 [GPU 内核驱动的故障与恢复](../../../kmd/README.md) 里的引擎复位方法触发一次复位。带回 `removed:` 开头的各调用返回码原值，确认进程不崩、退出码 0；之后新开进程运行一次缺省模式，`create_hal` 应重新通过。
- `-fs` 要预约（运行前遮住或关闭显示器，并与可能看到屏幕的人约定时间），之后再运行 ARM64 版：判 `RESULT … fail=0`，`fs_*` 十一项全过；只用 Linkr 截图判画面——全屏期间只有一种中灰、没有别的画面；带回 `fs:` 开头的记录行，结束后两个口回到原模式、桌面正常。

## gammaprobe

用途：用 GDI 的 `GetDeviceGammaRamp` / `SetDeviceGammaRamp` 慢速改、慢速恢复每个显示器的 Gamma 斜坡，给颜色与 Gamma 的上板判据用。程序不开窗口，不改注册表。`-list` 只读斜坡，`-dry-run` 只打印计划，两者都不改画面；只有 `-ramp` 与 `-reset` 改整屏颜色，画什么、多快见"可见模式的画面"一节。规则见[测试画面的防闪烁规则](../../display-safety.md)。

```
mesa\tests\out\arm64\gammaprobe.exe -list
mesa\tests\out\arm64\gammaprobe.exe -ramp -display 1 -blue 0.85 -seconds 4 -hold 20
mesa\tests\out\arm64\gammaprobe.exe -ramp -display 1 -blue 0.85 -seconds 4 -hold 20 -keep
mesa\tests\out\arm64\gammaprobe.exe -reset
mesa\tests\out\x64\gammaprobe.exe -ramp -display 1 -blue 0.85 -seconds 4 -hold 2 -dry-run
```

| 选项 | 含义 |
|---|---|
| `-list` | 列出桌面上的显示器（序号、`\\.\DISPLAYn`、是否主屏），打印每通道第 0、128、255 项、`identity=` 与相对恒等的最大偏差 `maxdev=`。只调 `GetDeviceGammaRamp` |
| `-ramp` | 必须同时给 `-display N`、`-blue F`、`-seconds S`、`-hold H`；`-red F`、`-green F` 可选，缺省 1.00。从当前斜坡渐变到"恒等 × 系数"，保持后渐变回恒等 |
| `-reset` | 每个显示器从当前斜坡用 3 秒渐变回恒等，然后读回核对 |
| `-dry-run` | 只随 `-ramp`：打印 `PLAN` 与每一步的系数，不调 `SetDeviceGammaRamp` |
| `-keep` | 只随 `-ramp`：渐变到目标后退出、不恢复，并打印 `run gammaprobe -reset to restore` |
| `-display N` | 显示器序号，从 1 起，取 `-list` 打印的序号 |
| `-red/-green/-blue F` | 目标系数 = 恒等 × F。只许 0.70～1.00 |
| `-seconds S` | 单程渐变秒数，下限 3。步数 = S × 10，每步间隔 100 ms |
| `-hold H` | 到目标后保持的秒数，下限 1 |
| `-h` | 用法（英文），退出码 0 |

参数越界时程序拒绝运行，不夹值。原因打在 `ERROR:` 行，退出码 64。`-blue 0.5` 与 `-seconds 1` 都按这条拒绝。

防闪烁的做法：每步 100 ms、每秒 10 步；一次渐变出、一次渐变回，不来回交替；系数不低于 0.70，整屏变化幅度有限。每步系数变化是总变化的 1/(10×S)，S 最小为 3 时是 1/30，小于要求的 1/29。Ctrl-C 与关闭控制台只置标志：主循环放弃保持，从当前斜坡用 S 秒恢复恒等再退出。关闭控制台时处理线程等主循环恢复完才返回，免得系统提前终止进程。

`-list`（电脑上，一台 1920×1080 显示器）：

```
gammaprobe 1.0
DISPLAY 1 \\.\DISPLAY1 primary=yes
  ramp r[0]=0 r[128]=32896 r[255]=65535 g[0]=0 g[128]=32896 g[255]=65535 b[0]=0 b[128]=32896 b[255]=65535 identity=yes maxdev=0
TEST gamma_list PASS
RESULT pass=1 fail=0 exit=0 mode=list
```

`-dry-run`（同上，`-ramp -display 1 -blue 0.85 -seconds 4 -hold 2 -dry-run`，省略中间行）：

```
CURRENT display=1 name=\\.\DISPLAY1 identity=yes maxdev=0
PLAN display=1 steps=40 interval_ms=100 seconds=4 hold=2 keep=no dcoef_r=0.00000 dcoef_g=0.00000 dcoef_b=0.00375 limit=0.00517
STEP 1/40 r=1.000 g=1.000 b=0.996 dry-run
...
RESULT pass=0 fail=0 exit=0 mode=dry-run
```

| 行 | 含义 |
|---|---|
| `CURRENT` | 目标显示器与它的当前斜坡：`identity=` 是否恒等，`maxdev=` 相对恒等的最大偏差（16 位值，容差 512） |
| `PLAN` | 计划：步数、步间隔、单程秒数、保持秒数、`-keep`、每通道每步系数变化 `dcoef_*`、允许上限 `limit` = 总变化 ÷ 29 |
| `STEP n/N` | 第 n 步的系数（r、g、b 各一个）。实际运行时每 10 步输出一行，行尾 `ok`；`-dry-run` 每一步一行，行尾 `dry-run` |
| `RESTORE readback` | 恢复后重读斜坡：`identity=` 与 `maxdev=`，`tol=` 是容差 |
| `TEST` | `gamma_list`、`gamma_ramp_up`、`gamma_hold`、`gamma_restore` |
| `RESULT` | `pass=`、`fail=`、`exit=` 与 `mode=list|ramp|reset|dry-run` |

实际运行的 `-ramp` 末尾是这些行，格式固定：

```
TEST gamma_ramp_up PASS
HOLD 20 s
TEST gamma_hold PASS
RESTORE readback identity=yes maxdev=0 tol=512
TEST gamma_restore PASS
RESULT pass=3 fail=0 exit=0 mode=ramp
```

`SetDeviceGammaRamp` 失败时打 `ERROR: SetDeviceGammaRamp(display N) failed gle=<码> step=<n>/<N> r=… g=… b=… maxdev=<偏差>`，这一项判 FAIL，退出码 1。系统对偏离恒等过多的斜坡可能拒绝，具体界限未确认；程序不改注册表 `GdiIcmGammaRange`。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 判据全过（`-list`、`-dry-run` 也算过） |
| 1 | 有判据 FAIL（读不到斜坡、设置失败、恢复后读回不恒等） |
| 2 | 桌面上没有显示器，或无法创建显示 DC |
| 64 | 用法错或参数越界（系数不在 0.70～1.00、`-seconds` < 3、`-hold` < 1、`-dry-run` 不带 `-ramp` 等） |

板上要得到什么：

- 会话 1 运行 `-list`：Linkr 与 Pixio 各一行，`identity=yes`、`maxdev` 为 0 或个位数。
- 第一个口运行 `-ramp -display <序号> -blue 0.85 -seconds 4 -hold 20`：保持期间 Linkr 截图主色约 (128,128,109)，渐变前与结束后约 (128,128,128)；内核日志有目标 0、类型 2 的 `SetTargetGamma` 行，末行 `RESULT ... fail=0`。
- 第二个口运行同样的命令：保持期间 `gpudiag disp` 的 `color` 行显示端口 1 的 `DSP_CTRL` bit28 = 1、`LUT_PORT_SEL` `[13:12]` = 1；结束后 bit28 = 0。
- `-keep` 之后画面停在目标色，程序打印 `run gammaprobe -reset to restore`；运行 `-reset` 后回到原色，`TEST gamma_restore PASS`。
- 若某台显示器拒绝设置，原样记下 `ERROR: SetDeviceGammaRamp(...)` 行的 `gle=` 与 `maxdev=`。
- 电脑上只运行 `-list` 与 `-dry-run`：不在开发电脑上改 Gamma。

## opmprobe

用途：回答"应用在本驱动上做 OPM 初始化会得到哪个错误码"。程序枚举桌面上的显示器，找出每台的适配器说明（`EnumDisplayDevicesW` 的 `DeviceString`），对 OPM 与 COPP 两种语义各调一次 `OPMGetVideoOutputsFromHMONITOR`，再对每个输出只调 `StartInitialization` 记证书长度，不调 `FinishInitialization`。程序不开窗口、不访问注册表、不画任何东西，输出只进控制台；会话 0 里没有桌面显示器，程序输出一行 `no monitors (run in session 1)` 后退出。显示器所属适配器的 LUID 等于选中的 LUID 时算"本驱动"，判据见本文"缺省选适配器"一节。

```
mesa\tests\out\arm64\opmprobe.exe          # 开发板：会话 1
mesa\tests\out\x64\opmprobe.exe            # 电脑
```

- 判据是 `TEST opm_not_initialized`：本驱动的显示器上没有一个输出初始化成功为 PASS；有成功为 FAIL，说明有一层给 OPM 放了行；没有本驱动的显示器为 SKIP，电脑上通常如此。
- 每行输出（`get=`、`start=`、`certlen=`）的含义、错误码名字表、板上怎么判与验证记录，见 [OPM 探针的测试](../../../display/protected/opm/testing.md)。

## fl11probe

D3D11 功能等级 11 探针的公共框架：被测设备与 WARP 参照设备各运行同一负载，读回比对。被测设备三选一：缺省选 Description 含 `RK3588` 的适配器；`-warp` 选 Microsoft Basic Render Driver；`-luid <hex>` 按适配器 LUID；`-swdll <dll>` 建在软件档的指定 UMD 上（进程没设 `RK_D3D10_SW` 时自动设 1）。`-fl 11_0|11_1` 只请求这一档（缺省 11_0）。参数、公共函数与判据项的完整清单见[探针公共框架与 WARP 比对](../../../d3d11/validation/probe-framework/README.md)。

每项一行 `TEST <名> PASS|FAIL|SKIP <细节>`，SKIP 不算对也不算错、写明缺什么；末行 `RESULT pass=<n> fail=<n> skip=<n> exit=<n> fl=<得到的等级> ref=WARP adapter="<被测适配器描述>"`。

### uav_typed 的逐变体结果

`-uav` 的 `uav_typed` 有九个变体：五个只写格式（`R32_FLOAT`、`R32_UINT`、`R32_SINT`、`R8G8B8A8_UNORM`、`R16G16B16A16_FLOAT`）、三种 R32 的读改写与一个 `R8G8B8A8_UINT` 的读改写（四个字节都写回；只写第一个分量的旧实现会在这一项失败）。每个变体单独判定。一个变体失败时，后面的变体仍然运行。

- 每个变体输出一行 `<变体名> PASS` 或 `<变体名> FAIL <原因>`，缩进 4 格，位于 `TEST uav_typed` 行之前。
- 失败的变体另输出前 4 个像素，每个像素一行，按内存顺序列出三组字节：`got`（被测设备读回的字节）、`want`（期望值）、`ref`（WARP 参照设备读回的字节）。
- 有变体失败时，`TEST uav_typed FAIL` 的细节写失败个数与失败的变体名。`RESULT` 行里 `uav_typed` 只计一项。

电脑上 `-swdll` 的一段输出：

```
    write R8G8B8A8_UNORM       FAIL dut vs ref byte 0: got 0xb1 want 0x0b (tol 1)
      px0 got b1 b0 30 3d want 0b 1d 47 ff ref 0b 1d 47 ff
TEST uav_typed          FAIL 2 of 9 variants failed: write R8G8B8A8_UNORM, write R16G16B16A16_FLOAT
```

读像素字节的方法：

- 当 `got` 的 4 个字节是一个 32 位浮点数的位样时，写入按单通道的 `R32_FLOAT` 换算，没有按视图格式换算。上例的 `b1 b0 30 3d` 是 11/255（0.043137）。
- 当 `got` 只有第一个通道与 `want` 相同、其余通道是 0 时，写入只送出了一个分量。

限制：`R8G8B8A8_UNORM` 与 `R16G16B16A16_FLOAT` 两个变体在软件屏与开发板上都失败。这两个着色器把可读写纹理声明成 `RWTexture2D<float4>`。着色器翻译按返回类型把图像格式定为单通道的 `R32_FLOAT`，软件屏与开发板都按这个格式写入。原因与证据见[可读写资源的绑定 › 测试](../../../d3d11/uav/binding/README.md#测试)。

退出码：

| 码 | 含义 |
|---|---|
| 0 | 全过 |
| 1 | 有 FAIL |
| 2 | 没选到适配器 |
| 3 | DXGI 工厂建不成 |
| 4 | 看门狗超时（`-t`，缺省 60000 ms，`-swdll` 自动抬到 120000） |
| 64 | 用法错误 |

电脑上要得到什么：

```
mesa\tests\out\x64\fl11probe.exe -warp
```

结果 `RESULT pass=5 fail=0 skip=0 exit=0 fl=11_0 ref=WARP adapter="Microsoft Basic Render Driver"`，五项是 compare_selfcheck、device_created、smoke_buffer、smoke_clear、smoke_draw；`-fl 11_1` 与 x86 版同过。

板上要得到什么：

- 给探针进程设 `RK_UMD_ALLOW=fl11probe.exe` 后运行缺省五项，判 `fail=0`、`fl=11_0`。进程门现行是缺省放行＋拒绝名单（`UmdPolicy.h` 的 `EvaluateDeny`），`tools/build.ps1` 生成的 `rk_umd_deny.txt` 只有注释头，不拦任何进程；保留这一设置，使同一命令行在旧驱动包上仍能放行。
- 功能等级 11_0 由进程环境变量 `RK_UMD_FL11=1` 打开，不影响 dwm 与其它进程。开关打开后日志有两行：

  ```
  GetCaps: fl11 switch: on -> report FL 11_0 in 3DPIPELINESUPPORT (env RK_UMD_FL11=1)
  CreateDevice: FL11 switch on -> device pipeline level 11_0 (2, Flags=0x00000004, env RK_UMD_FL11=1)
  ```

  从关变开的那一次第一行行尾带 ` [changed]`。不设开关时这两行都不出现。
- `-cs` 与 `-uav` 两个模式也要在板上运行：给探针进程设 `RK_UMD_FL11=1` 与 `RK_UMD_ALLOW=fl11probe.exe`，各自判末行 `RESULT … fail=0 … fl=11_0`。x64 与 x86 版由包里 `probe-x64\` 与 `probe-x86\` 提供，各运行一次。回归里的这一步判据见[回归的 D3D11 功能等级 11 判据](../regression/testing.md)。

- 验证记录（驱动包版本与两段探针输出原文）见[验证记录](testing.md#验证记录)。

## vkgfx 的 noattach-layers-256

用途：回答"没有附件、开 256 层的渲染通道在平铺器堆用满之后，每层是否仍然画全、设备是否丢失"。它随 `vkgfx` 每次运行，排在其余各项之后，不用另给开关。

```
mesa\tests\out\arm64\vkgfx.exe                                # 开发板
mesa\tests\out\x64\vkgfx.exe -d <设备序号> --validate         # 电脑
```

画面：没有图像，不建窗口，结果只在存储缓冲里。

做法：动态渲染通道 `VkRenderingInfo.layerCount` 为 256、0 个附件、渲染区域 16384×16384；`vkCmdDraw(6, 256)`，顶点段写 `gl_Layer = gl_InstanceIndex`，片元段对本层的计数原子加一，期望每层 256。本项单独建一台逻辑设备，设备丢失只记本项 `FAIL`。用例的细节与能力要求见[图形的测试](../../../vulkan/commands/graphics/testing.md)的"`vkgfx` 的 `noattach-layers-256`"。

输出一行：

```
TEST noattach-layers-256 PASS  (256 layers x 256 px, area 16384x16384, layers_hit=256/256, submit+wait <毫秒> ms)
TEST noattach-layers-256 FAIL  (mismatch_layers=<n> first_bad_layer=<层> count=<计数> expect=256 min=<n> max=<n> layers_hit=<n>/256, submit+wait <毫秒> ms)
TEST noattach-layers-256 SKIP  (needs <缺的能力>)
```

调用失败时 `FAIL` 一行写出调用、`VkResult` 与步骤名。

板上要得到什么：`PASS`，`layers_hit=256/256`；运行期间内核日志没有 `unhandled page fault` 与 `CS_FATAL`。不通过时的读法见[图形的测试](../../../vulkan/commands/graphics/testing.md)的判据表。

## vkgfx 的 texoff-mirror

用途：回答"带常量偏移的采样在某种寻址方式下，硬件实际取到哪个纹素"。`vkgfx` 给了 `--texoff-mirror` 时，在原有各项之后多运行这一项，多打一行 `TEST texoff-mirror`；不给时不运行，`RESULT` 的计数与原来相同。

```
mesa\tests\out\arm64\vkgfx.exe --texoff-mirror          # 开发板
mesa\tests\out\x64\vkgfx.exe -d <设备序号> --texoff-mirror --validate   # 电脑
```

画面：一帧离屏渲染，不建窗口，渲染后静止判定。画的内容是 64×64 画布左上角 40×48 像素的一张结果表，其余是清屏色。

做法：

- 纹理 4×1，格式 `R8G8B8A8_UNORM`，纹素 i 的颜色是 `(16 + 32·i, 255, 0, 255)`；采样器 `NEAREST`。读回像素的红色分量换回纹素下标。
- 列 c（0～39）对应纹素坐标 k = c − 16，采样坐标是 (k + 0.5) ÷ 4，即纹理宽度的 −4 倍到 +6 倍。
- 行 16·m + r 对应寻址方式 m（0 `MIRRORED_REPEAT`、1 `REPEAT`、2 `CLAMP_TO_EDGE`）与偏移 r − 8（−8～7）。
- 片元着色器 `frag_texoff` 用 `textureLodOffset`，LOD 恒为 0，偏移是特化常量：每个偏移一条管线，共 16 条。Vulkan 只允许 gather 使用运行时取值的偏移，本项不使用。
- 期望按规范算：偏移加在整数纹素坐标上，再按寻址方式回卷，即 `wrap(k + off)`。
- `-s` 小于 48 时结果表放不下，打 `TEST texoff-mirror SKIP`。`--texoff-mirror` 与 `--tex-inset` 同时给按用法错误处理。

输出（行首两个空格的是明细）：

```
  texoff-mirror table off=-8: 0123321001233210012332100123321001233210
  ...
  texoff-mirror mirrored_repeat: 0 of 640 wrong (|off| < 4: 0 of 280, |off| >= 4: 0 of 360)
  texoff-mirror repeat: 0 of 640 wrong (|off| < 4: 0 of 280, |off| >= 4: 0 of 360)
  texoff-mirror clamp_to_edge: 0 of 640 wrong (|off| < 4: 0 of 280, |off| >= 4: 0 of 360)
  texoff-mirror model 'spec mirror(k+off)': 0 of 640 differ
  ...
TEST texoff-mirror PASS  (64x64, 1920 of 4096 px judged, submit+wait 0.414 ms)
```

- `table off=<偏移>` 共 16 行，是 `MIRRORED_REPEAT` 下的整张表：每个字符是一个纹素坐标取到的纹素下标，`?` 表示读回的不是纹素的颜色。
- 每种寻址方式一行不符的格数，按偏移的绝对值是否小于纹理宽度 4 分成两栏。不符的格另打前 8 处：`texoff-mirror <寻址方式> off=<偏移> k=<纹素坐标> got=<取到> want=<期望>`。
- `model` 共 7 行：`MIRRORED_REPEAT` 的表与 7 个候选算式各差多少格。第一个是规范；其余是"先把坐标镜像折回纹理内、再加偏移"之后分别按镜像、重复、钳位处理越界的三种，以及偏移没有生效、偏移反向、按 `REPEAT` 回卷。差 0 格的那个算式就是被测设备的取法。

电脑上要得到什么：NVIDIA 与 Intel 两台设备上三种寻址方式都是 `0 of 640 wrong`，`model 'spec mirror(k+off)'` 差 0 格，其余六个算式差 240～480 格，`TEST texoff-mirror PASS`。

板上要得到什么：

- `repeat` 与 `clamp_to_edge` 两行 `0 of 640 wrong`。不为 0 时问题不限于镜像重复，先查偏移的传递。
- `mirrored_repeat` 一行预计有不符，原因见[图形的测试 › 已知问题](../../../vulkan/commands/graphics/testing.md#已知问题)。不符只出现在 `|off| >= 4` 一栏时，与一致性测试豁免表写的条件相同。
- 取回 16 行 `table` 与 7 行 `model`：它们说明硬件把偏移加在回卷的哪一步。

## vkgeom 的 tess-instances-big

用途：回答“一次绘制的实例数超过 65535 时，细分链的每个实例有没有画出来”。它是 `vkgeom -tess` 的最后一项，随细分组运行，不用另给开关。

```
mesa\tests\out\arm64\vkgeom.exe -tess                    # 开发板
mesa\tests\out\x64\vkgeom.exe -tess -d <设备序号> --validate   # 电脑
```

画面：离屏渲染一帧 64×64 的图像，读回后逐像素比对，不建窗口、不上屏。

做法照一致性测试 `dEQP-VK.tessellation.misc_draw.tess_factor_barrier_bug`：一次绘制 524288 个实例，每实例一个 4 控制点的四边形补丁；每 64 个实例里的最后 8 个细分级别是 1，其余是 0；画出来的 65536 个补丁按序号排成 256×256 格，铺满画面。与用例的三处不同（画布大小、每格的偏移、外壳段没有 `barrier()`）与理由见[细分模拟的测试](../../../vulkan/gs-tess-so/tessellation/testing.md)的“判据的取法”。

输出一行：

```
TEST tess-instances-big PASS  (64x64, submit+wait <毫秒> ms)
TEST tess-instances-big FAIL  (<n> pixel(s) wrong, submit+wait <毫秒> ms)
```

读法：

| 结果 | 含义 |
|---|---|
| `PASS` | 整幅都是补丁颜色，524288 个实例里该画的 65536 个都画在自己那一格 |
| `FAIL`，4096 个像素全错 | 一个图元都没有：外壳段读到的实例号不对，或整笔绘制被丢弃。先看标准错误里有没有 `skipped:` 行，再按[细分模拟的排障](../../../vulkan/gs-tess-so/tessellation/troubleshooting.md)第 12 节查 |
| `FAIL`，错的是连续的若干行 | 某一段实例没有执行。画面一行 64 个像素是 1024 格，对应 8192 个实例；一次派发 65535 个实例约是 8 行。加 `-v` 打整幅判定图看缺的是哪几行 |

板上要得到什么：这一行的结果；不通过时加 `-v` 的判定图，以及设 `RK_VK_TESS_DIAG=1` 时标准错误里的 `panvk: sw vs diag:` 与 `panvk: tess diag:` 两行。

## vkgeom 的 xfb-vs-nopos

用途：回答"只有顶点着色器、只写流输出、不写位置的绘制有没有把值写进流输出缓冲"。它是 `vkgeom -xfb` 的最后一项，随变换反馈组运行，不用另给开关。

```
mesa\tests\out\arm64\vkgeom.exe -xfb                    # 开发板
mesa\tests\out\x64\vkgeom.exe -xfb -d <设备序号> --validate   # 电脑
```

画面：不画图元，不建窗口、不上屏；只读回流输出缓冲。

做法照一致性测试 `dEQP-VK.transform_feedback.fuzz.2_level_array.vec4.vertex`：点列表画 1 个顶点，管线没有片元着色器，顶点着色器只写一个 64 字节的输出块。流输出缓冲预先整块填 `0xCD`。

输出一行，失败时前面多一行结论：

```
TEST xfb-vs-nopos       PASS  (64x64, submit+wait <毫秒> ms)
    xfb-vs-nopos: NOT WRITTEN: all 64 bytes still hold the 0xCD fill, the draw captured nothing
    xfb-vs-nopos: WRITTEN AS ZERO: all 64 bytes are 0, the capture ran but the vertex outputs did not reach it
    xfb-vs-nopos: WRONG VALUES: <n> of 16 components differ (<n> bytes are 0, <n> bytes still hold the 0xCD fill)
```

读法：

| 结果 | 含义 |
|---|---|
| `PASS` | 64 字节是 16 个期望值，其后没有多写，查询报写入 1、需要 1 |
| `NOT WRITTEN` | 这次绘制没有执行捕获：绘制被跳过或丢弃，或 rast 段没有发 |
| `WRITTEN AS ZERO` | 捕获执行了，写进去的是 0：顶点着色器的输出没有送到写流输出的一段 |
| `WRONG VALUES` | 其余情形，随后逐个分量打印读到的值与期望值 |
| `SKIP` | 设备没有 `VK_KHR_maintenance5`：点列表的管线里顶点着色器不写点大小，只在这项特性打开时合法 |

板上要得到什么：这一行的结果；不通过时设 `RK_VK_TESS_DIAG=1` 与 `RK_GS_XFB_TRACE=1` 再运行一次，取标准错误里的 `panvk: draw on command buffer`、`panvk: xfb diag:` 与 `panvk: xfb trace` 各行，读法见[变换反馈的设计](../../../vulkan/gs-tess-so/transform-feedback/design.md#流输出的写记录)。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：验证记录。
