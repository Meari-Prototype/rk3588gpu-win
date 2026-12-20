---
id: D12-TEST-APPS
title: 应用与样例
paths:
  - tools/d12apps/build-d12-samples.ps1
  - tools/d12apps/pack-d12-samples.ps1
  - tools/board/d12-apps.ps1
  - tools/board/d12-godot/project.godot
  - mesa/tests/vkregprobe/build.ps1
  - tools/board/screen-grab.ps1
  - tools/lib/kernel-faults.ps1
  - tools/board/capture-check.ps1
  - tools/board/d9-apps.ps1
  - tools/board/d11-apps.ps1
  - tools/board/x8-run.ps1
---
# 应用与样例

DirectX-Graphics-Samples 的 16 个 D3D12 样例（含两个光线追踪样例）与本项目自己的两个 Godot 静态场景，在开发板的会话 1 里运行并按画面与日志判定。样例与场景的代码不归本模块，本文件写清单、构建、运行与判定；电脑上的单测、开发板判据与验证记录见 [testing.md](testing.md)。

- 代码位置：`tools/d12apps/build-d12-samples.ps1`（构建样例）、`tools/d12apps/pack-d12-samples.ps1`（生成驱动包时把两个光追样例拷进驱动包）、`tools/board/d12-apps.ps1`（板上运行器）、`tools/board/d12-godot/project.godot`、`main.tscn`、`main.gd`（Godot 静态场景）。

## 职责与边界

- 负责：样例与 Godot 场景的清单、构建产物布局、会话 1 的运行、按画面与日志判定。
- 不负责：样例与 Godot 的源码，属第三方；被测驱动的行为，归各功能模块；测试集的运行与比对，归[外部测试集](../suites/README.md)（`D12-TEST-SUITE`）。

## 清单

产物与工作位置里每项一个子目录，目录名就是下表的名字；两项 Godot 例外，共用一个 `godot\` 子目录（见"板上运行"的布局）。`预约` 一列是"画面含持续运动"的项：运行这类程序要有测试者在场，并以 Linkr 截图判读，运行器不加 `-Reserved` 时拒绝运行。

| 名字 | 种类 | 画面 | 预约 |
|---|---|---|---|
| `hello-window` | 样例 | 静止。整窗是 0.0/0.2/0.4 的清屏色（0,51,102），不画任何东西，没有任何变化 | 否 |
| `hello-triangle` | 样例 | 静止。清屏色上一个红、绿、蓝三个尖角的三角，约窗口宽度的四分之一，无动画 | 否 |
| `hello-texture` | 样例 | 静止。三角上贴一张程序生成的 256×256 黑白棋盘，不移动、不滚动 | 否 |
| `hello-constbuffers` | 样例 | 运动。同一个红、绿、蓝三角在清屏色上水平滑动，约 8 秒扫过一屏 | 是 |
| `hello-bundles` | 样例 | 静止。与 `hello-triangle` 相同的三角，改由 Bundle 录制，画面不变 | 否 |
| `hello-framebuffering` | 样例 | 静止。同一三角，由三个 frame resource 轮流画，画面不变 | 否 |
| `bundles` | 样例 | 静止。`occcity` 模型与固定相机，清屏色背景；只有窗口标题里的帧率文字每 500 帧变一次 | 否 |
| `dynamic-indexing` | 样例 | 静止。`occcity` 模型与固定相机，每个实例按序号从描述符堆里取纹理，无动画 | 否 |
| `execute-indirect` | 样例 | 运动。1024 个小三角（窗口宽度的 2% 到 7%），颜色各自不同；每个按自己的速度向右漂移，越过右边界回到左侧；计算着色器只保留落在窗口中半部的，屏上同时可见数百个 | 是 |
| `multithreading` | 样例 | 运动。`SquidRoom` 室内场景分三条竖带，各由不同线程记录命令；三盏顶灯缓慢摆动，黑底 | 是 |
| `nbody-gravity` | 样例 | 运动。计算着色器每帧积分 10000 个粒子，几何着色器把它画成点，深蓝（0,0,26）底；密度缓慢变化 | 是 |
| `predication-queries` | 样例 | 运动。近处四边形（约窗口宽的一半、高的六成，左缘红、右缘黄、中间渐变，65% 不透明）在静止的白色远处四边形（约宽的 1/4）上横移，5 秒绕回一次；近处无条件绘制，远处由上一帧的遮挡查询决定，约每 2.5 秒整块显隐一次 | 是 |
| `small-resources` | 样例 | 静止。一个红、绿、蓝三角，顶点缓冲由小尺寸的放置资源拼出，画面不变 | 否 |
| `fullscreen` | 样例 | 近静止。letterbox 的 1280×720 场景里一根 20×720 的白竖条，每帧横移 0.0001 单位，20 秒只走屏宽不到 2%；后处理是原样拷贝 | 否 |
| `dxr-hello-world` | 样例 | 静止。屏幕空间一个光线追踪的三角形（约占窗口宽的七成、高的七成，顶点朝上），按重心坐标着色红、绿、蓝，视口内是黑底；视口外四周各 10% 是红到绿的渐变；没有动画，没有颜色交替 | 否 |
| `dxr-simple-lighting` | 样例 | 近静止。0.0/0.2/0.4 背景上一个白色立方体，环境光加一盏红光照明；红光的照射方向 8 秒绕一圈，相机 24 秒绕一圈。两处运动都慢而连续，红色只落在立方体的面上，没有大面积的亮暗变化，也没有颜色交替 | 否 |
| `godot-fwd` | Godot | 静止。纯黑底上三个 90×90 像素的色块：红在左、绿在中、白在右；场景脚本在第 120 帧判定后自己退出 | 否 |
| `godot-mobile` | Godot | 同 `godot-fwd`，只差渲染器（`mobile`） | 否 |

- 样例运行 20 秒后由运行器发 `WM_CLOSE` 关窗。Godot 两项不等 20 秒、不截屏、不发关窗：场景脚本自己在第 120 帧退出，`-Seconds` 是它的超时秒数（缺省 60）。
- 画面都不含整屏高对比条纹或棋盘格的滚动，也没有红色与其他颜色的交替。移动的图元最大是 `predication-queries` 的近处四边形，约占窗口宽的一半、高的六成，每帧移动 0.01（屏宽的 0.5%），5 秒绕回一次，移动缓慢。画面里的变化覆盖近处四边形经过的那片区域（约半窗宽、六成高），约每 2.5 秒切换一次，少于每秒 3 次，符合测试画面不闪烁的规则。

## 构建

### 前提

| 项 | 要求 |
|---|---|
| 样例源码副本 | `tools-dl\d3d12-samples\src`，含 `Samples\Desktop\` 下的各样例工程 |
| 模型文件 | `occcity.bin` 放在 `Samples\Desktop\D3D12Bundles\src\` 与 `D3D12DynamicIndexing\src\`，`SquidRoom.bin` 放在 `D3D12Multithreading\src\`。缺时该项记 `SKIP missing asset <文件>`，不中断整轮 |
| DirectX-Headers | `ext-src\ms-directx-headers\repo\include`（只读），`d3dx12.h` 取其中的 `directx\` |
| 工具链 | VS 2022 BuildTools 的 clang-cl、lld-link、dumpbin 与 `dxc.exe`；`vcvarsall` 的 `x64` 或 `x64_arm64` 档 |
| PIX 包 | NuGet `WinPixEventRuntime` 的解压目录（缺省 `ext-src\winpixeventruntime\repo`），要 `Include\WinPixEventRuntime\pix3.h` 与两个架构的导入库。缺时 8 个用到 PIX 的样例记 `SKIP missing pix3.h` 并计数 |

### 命令

```
pwsh -NoProfile -File tools\d12apps\build-d12-samples.ps1 -Arch x64
```

```
pwsh -NoProfile -File tools\d12apps\build-d12-samples.ps1 -Arch arm64
```

结果：末行 `BUILD-D12-SAMPLES: OK arch=<arch> built=16 skipped=0 pkg=<目录>`。失败时按 `build-d12-samples.ps1: <原因>` 打一行，退出码 1。

| 选项 | 作用 |
|---|---|
| `-Src` | 样例源码副本，只读。缺省 `tools-dl\d3d12-samples\src` |
| `-Headers` | DirectX-Headers 的 `include` 目录，只读 |
| `-Arch` | `x64` 或 `arm64`。缺省 `x64` |
| `-BuildDir` | 构建目录。缺省 `<源码副本上一级>\build-<arch>` |
| `-PkgDir` | 产物目录。缺省 `<源码副本上一级>\pkg-<arch>` |
| `-SrcCommit` | 样例副本没有 `.git` 时写进 `SOURCE.txt` 的上游提交号 |
| `-PixInclude` | `pix3.h` 所在目录；不给时取上面那份 PIX 包 |
| `-PixLib` | `WinPixEventRuntime.lib` 的路径；同一目录的 DLL 会拷进需要 PIX 的样例目录 |

构建做的事：

1. 导入 `vcvarsall`，取 clang-cl、lld-link、dumpbin 与 `dxc.exe`。
2. 按各样例的 `.vcxproj` 读源文件与 Release 配置的编译选项（`/W3`、`/O2`、`NDEBUG`、`/MT` 加混合 CRT），不开 `/W4`、`/WX`：样例是第三方源码，其自身的字段初始化顺序一类警告与本项目无关。
3. 着色器按 `.vcxproj` 的 CustomBuild 命令行用 `dxc.exe` 编，命令原文从工程里读，入口与目标模型不另写一份。本批样例的着色器全是 SM6，`fxc.exe` 不认 `-T*_6_*`。
4. 两个光追样例在编译前，往构建副本里该样例的源文件补一项 `m_descriptorsAllocated(0)`（见下文“与上游不同之处”）。
5. 编译与链接；核对 PE 机器类型，并核对导出表里没有改名后的两个名字（见下一段）。
6. 把 exe、运行时读的 `.cso` 与模型 `.bin`、按架构的 `d3dcompiler_47.dll` 拷进 `<PkgDir>` 下以样例名命名的子目录；8 个用到 PIX 的样例另拷 `WinPixEventRuntime.dll`。

用系统运行时，不用 Agility SDK。样例导出 `D3D12SDKVersion = 618` 与 `D3D12SDKPath = ".\D3D12\"`，带这两个导出时系统的 `d3d12.dll` 会去 exe 旁的 `D3D12\` 装载 Agility SDK 的运行时。构建加 `/DD3D12SDKVersion=D3D12SDKVersion_inbox` 与 `/DD3D12SDKPath=D3D12SDKPath_inbox` 把两个导出改名（不改样例源码），因此系统运行时就找不到它们、走系统自带的 D3D12。

`d3dx12.h` 取 DirectX-Headers 的 `include\directx`。样例写的是 `#include "include/d3dx12/d3dx12.h"`（NuGet 包的布局），样例树里没有这份文件；构建目录生成一个同名的转发头，内容只有 `#include <directx/d3dx12.h>`，`-I` 把 `<Headers>\directx` 排在最前，使样例的 `<d3d12.h>` 与 `d3dx12.h` 是同一版。编译另加 `-Wno-address-of-temporary` 与 `-Wno-reorder-ctor`：样例里取了临时对象的地址，并保留了字段初始化次序与声明次序不同的写法。

与上游不同之处只有一处：两个光追样例的构造函数都不初始化成员 `m_descriptorsAllocated`（上游只在设备丢失后的 `ReleaseDeviceDependentResources` 里把它置 0）。样例对象是 `WinMain` 的局部变量，第一次运行时这个成员是栈上的残留值；`AllocateDescriptor` 在传入的下标不小于堆的描述符数时取它当下标，得到的 CPU 句柄落在堆外，往着色器可见的堆写第一个视图时访问违例。构建脚本在编这两个样例之前，按原文精确匹配初始化列表的 `m_raytracingOutputResourceUAVDescriptorHeapIndex(UINT_MAX)` 一项，在它后面插入 `m_descriptorsAllocated(0)`，缩进与行尾照原处取；每个文件恰好命中一处才改，已有这一项时不再改，其余情况写下文件、命中数与原因后停止构建。补或跳过各写一行 `init <文件> <动作>: <原因>`，补过的样例记在 `SOURCE.txt` 的 `local changes` 一行。

插入按字节做：脚本用 `ReadAllBytes` 读源文件、只在锚点之后接上所补内容的字节（逗号、行尾、缩进与那一项）、再用 `WriteAllBytes` 写回，读、改、写都不做编码转换。因此除插入的这一行外，构建副本与上游逐字节相同；上游文件里的非 UTF-8 字节（两份源文件的注释里各有一个 cp1252 的 `0x92`，“doesn’t” 的撇号）与 BOM 都照原样留着，不会被换成 U+FFFD。`fc`、`cmp` 或 PowerShell 逐字节比较可以直接核这一条。

构建脚本会改写 `-Src` 里的这两个源文件，因此 `-Src` 只用于构建副本，不指向上游原件的解压目录。

### 产物

`<PkgDir>\<名字>\` 里是 exe、运行时读的 `.cso` 与模型 `.bin`、按架构的 `d3dcompiler_47.dll`；需要 PIX 的样例另有 `WinPixEventRuntime.dll`。`<PkgDir>` 根上是 `SOURCE.txt`（上游 URL、提交号、`d3dx12` 与 PIX 包的版本、构建脚本的路径与提交号）与上游的 `LICENSE`。

- 产物目录里不放 `d3d12.dll`、`d3d12core.dll`、`dxgi.dll`：同目录的那份会按 DLL 搜索次序顶替系统运行时，测的就不是"系统运行时 + 本驱动"。构建脚本、`prepare` 与 `run` 都核对这一条。
- 不编 9 个样例：`HelloGenericPrograms`、`HelloMeshNodes`、`HelloPartialGraphicsPrograms`、`HelloTightAlignment`、`HelloVADecode`、`HelloVAEncode`、`HelloVAResourceInterop`、`HelloWorkGraphs` 与 `WorkGraphsSandbox`。它们要的工作图、网格节点与视频加速接口只有 Agility SDK 才有，归 Agility SDK 一路。
- 样例是 MIT 许可；`LICENSE` 与 `SOURCE.txt` 随产物走。

### 两个光追样例随驱动包上板

`tools\build.ps1` 生成驱动包时运行 `tools\d12apps\pack-d12-samples.ps1`，把 `dxr-hello-world` 与 `dxr-simple-lighting` 两个目录连同 `SOURCE.txt`、`LICENSE` 拷进 `<包根>\d12-samples\`。切片 `D12-TEST-APPS:dxr` 的 `prepare` 带 `-PkgDir <包根>\d12-samples`，开发板上运行的就是生成驱动包那一刻电脑上的构建。其余 14 个样例与 Godot 运行时仍按下文"布局"一节放在开发板上。

- 来源：缺省取工作区的 `tools-dl\d3d12-samples\pkg-arm64`（`build-d12-samples.ps1 -Arch arm64` 的缺省产物目录），`-From` 可另指。
- 拷之前核对：`SOURCE.txt` 与 `LICENSE` 在，`SOURCE.txt` 的 `arch` 一行是 `arm64`；每项的目录在，里面恰好一个 exe，并有 `d3dcompiler_47.dll`。`-Out` 已存在且不空时不覆盖。
- 输出：每项一行 `PACK <名字> ok <exe 名> sha256 <小写哈希>`；一行 `PACK SOURCE.txt built <构建时刻>; local changes <原文>`；末行 `PACK-D12-SAMPLES: OK samples=2 out=<目录>`。缺件时末行 `PACK-D12-SAMPLES: FAIL <原因>`，退出码 1，不建目录。
- `build.ps1` 把全部输出写进 `logs\build\<时刻>\pack-d12-samples.txt`；样例缺件时生成驱动包停在 `FAILED: board scripts not packaged (missing)` 一行，列出 `d12-samples\` 与 FAIL 原因。
- 这两个样例只有补过 `m_descriptorsAllocated(0)` 的构建才测得到驱动（见上文"与上游不同之处"）。是否补过由开发板上的 `prepare` 按 `SOURCE.txt` 的 `local changes` 一行判断，生成驱动包的脚本只核对文件是否齐全。

核对开发板上运行的是哪一次构建：

1. 生成驱动包的日志 `logs\build\<时刻>\pack-d12-samples.txt` 的 `PACK dxr-hello-world ok … sha256 <哈希>` 两行，是电脑上那次构建的 exe 哈希。
2. 切片证据 `prepare-hello.txt`、`prepare-lighting.txt` 的 `PREP <名字> ok … <exe 名> sha256 <哈希>; SOURCE.txt records m_descriptorsAllocated(0)` 一行，是开发板上拷到工作位置的那份。两边的哈希应相同。
3. 驱动包里的 `SHA256SUMS` 有 `d12-samples\<名字>\<exe 名>` 一行，哈希与上面两处相同。

## 板上运行

### 布局

- 产物目录拷到开发板，例如 `C:\rock5t\apps\d3d12\pkg-arm64\`：每项一个子目录，根上是 `SOURCE.txt` 与 `LICENSE`。这一份由人手拷上去，生成驱动包与上板安装都不更新它；两个光追样例的切片不取这里，取驱动包的 `<包根>\d12-samples\`（见"两个光追样例随驱动包上板"）。
- `prepare` 把每项拷到工作位置 `C:\rock5t\apps\d3d12\<名字>\`，根上的两份文件也拷到工作位置。
- Godot 两项共用一个目录：运行时按 `<PkgDir>\godot\` 放（`Godot_v4.7.2-stable_windows_arm64.exe` 与它自带的文件），工程三个文件从运行器旁的 `d12-godot\` 取；`prepare` 把两者一起放到 `<AppsDir>\godot\`。
- 每次 `run` 的证据在 `C:\rock5t\tmp\d3d12apps\<名字>-<时刻>\`。

### 三个命令

```
pwsh -NoProfile -File <包>\d12-apps.ps1 list
```

```
pwsh -NoProfile -File <包>\d12-apps.ps1 prepare
```

```
pwsh -NoProfile -File <包>\d12-apps.ps1 run hello-triangle
```

- `list` 打印清单：名字、种类、架构、要不要预约、运行秒数、exe、缺的文件与画面说明。Godot 两项另打印命令行与横幅里的渲染器名。
- `prepare [名字]` 每项一行 `PREP <名字> ok|skip|fail <原因>`；有 `fail` 时退出码 1。逐项核对：exe 在、运行时读的 `.cso` 与模型 `.bin` 在、`d3dcompiler_47.dll` 在、没有三份顶替运行时的 DLL。包里没有这一项时记 `skip`。Godot 两项在包里有 `<PkgDir>\godot\` 时拷到 `<AppsDir>\godot\` 并核对工程三个文件，否则记 `skip`。
  - 两个光追样例另核对 `<PkgDir>\SOURCE.txt` 的 `local changes` 一行写着 `m_descriptorsAllocated(0) added to the constructor of <名字表> in the build copy`，且名字表里有本项。`SOURCE.txt` 不在、没有这一行、写的是 `none` 或名字表里没有本项时记 `fail`，原因写出那一行的原文与重新构建的办法，不拷。
  - `ok` 行写 exe 的 SHA256：`PREP <名字> ok copied to <目录> (… checked; <exe 名> sha256 <哈希>)`，两个光追样例另带 `; SOURCE.txt records m_descriptorsAllocated(0)`。
- `run <名字>` 在会话 1 运行一个程序并判定，末行 `APP <名字> RESULT pass|fail|info <原因>`。样例另输出一行帧时间读数 `APP <名字> FRAMES samples=<n> fps_median=<x.xx> fps_min=<x.xx> fps_max=<x.xx> frame_ms_median=<x.xx> warmup_s=5`：会话 1 每秒读一次窗口标题里的帧率，前 5 秒不计（建状态与首帧在这段里），帧时间 = 1000 / 帧率；样本少于 10 个时写 `APP <名字> FRAMES samples=<n> insufficient`。这一行只是读数，不改变 `RESULT` 的判定。程序不存在或缺运行时文件时记 `info` 并提示先运行 `prepare`；没有控制台用户时也记 `info`。

### 参数

| 参数 | 作用 |
|---|---|
| `-AppsDir` | 工作位置，缺省 `C:\rock5t\apps\d3d12` |
| `-PkgDir` | 产物目录，缺省 `C:\rock5t\apps\d3d12\pkg-arm64`。切片 `D12-TEST-APPS:dxr` 给 `<包根>\d12-samples` |
| `-OutDir` | 证据输出目录，缺省 `C:\rock5t\tmp\d3d12apps` |
| `-KernelLog` | 内核日志，缺省 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` |
| `-UmdLogDir` | 用户态日志目录，缺省 `C:\rock5t\tmp` |
| `-GrabScript` | 截屏脚本，缺省运行器旁的 `screen-grab.ps1` |
| `-Seconds` | 覆盖清单里的运行秒数；Godot 两项是超时秒数 |
| `-CloseWaitSec` | 关窗后等退出的秒数，缺省 10 |
| `-Trace` | 子进程另设 `RK_D3D12_VERBOSE=1` |
| `-Env <名字>=<值>` | 可重复；另设进会话 1 的环境变量，名字必须以 `RK_` 开头（否则以退出码 64 拒绝），每一项另记一行 `S1_ENV` 作证据 |
| `-Reserved` | 放行清单里要预约的程序 |
| `-DriversRoot` | 驱动包的根目录，缺省 `C:\rock5t\drivers\rk3588gpu` |
| `-ProbePath` | `d3d12probe.exe` 的路径。不给时依次找正在用的驱动包目录 `<DriversRoot>\<GPU 设备的 DriverVersion>\d3d12probe.exe`（探针随包放在包根，安装时不复制到别处，`C:\rock5t\gpu\` 下没有它）与运行器所在目录（运行器同样在包根）；都没有时写出找过的位置，不给 `--gpu-index`。给了 `-GpuIndex` 时不运行探针 |
| `-GpuIndex` | 给定交给 Godot 的 `--gpu-index`，原样使用，不按 LUID 求。缺省 -1，表示不给定：按 LUID 在会话 1 求序号，求不出时不给 `--gpu-index`（见"Godot"一节） |
| `-ExpectDevice` | 横幅里的设备名，缺省 `RK3588 GPU` |

改运行架构时把 `-PkgDir` 与 `-AppsDir` 各指一份：`-PkgDir ...\pkg-x64 -AppsDir C:\rock5t\apps\d3d12-x64`。

### 会话 1 的做法

样例要交互桌面（建窗口、截屏、关窗），因此 `run` 以一次性交互计划任务在会话 1 运行同一份脚本的 `-Session1Job` 模式，任务文件是 json。会话 0 一侧先等任务进入 Running（最多 45 秒），再等输出文件写出 `S1_END`；总时限是 `Seconds + CloseWaitSec + 150` 秒，到时先结束计划任务，再按进程名结束程序。

会话 1 一侧按次序做：设环境变量（`RK_D3D12=1`，盖掉环境里可能留着的 `RK_D3D12=0`；加 `-Trace` 时另设 `RK_D3D12_VERBOSE=1`）、记截屏用的显示器、截启动前的桌面主色、起程序并记进程号、等 `Seconds` 秒（期间看 CPU 时间）、截关窗前一刻的画面、向主窗口发 `WM_CLOSE`、等 10 秒、取退出码。每完成一步往输出文件追加一行 `S1_` 开头的行。

子进程的环境变量只设在会话 1 的进程里（计划任务不继承会话 0 的环境）；运行器不建、不删开关文件。要拿进程号是因为用户态日志的文件名带它：`C:\rock5t\tmp\d3d12umd-<进程号>.log`。

截屏用 `screen-grab.ps1` 的主色算法：取整屏出现最多的颜色与它的占比，另算 24 像素邻域的平均色。

### 预约

清单里 `预约` 为是的程序（`hello-constbuffers`、`execute-indirect`、`multithreading`、`nbody-gravity`、`predication-queries`）画面持续运动。运行器不加 `-Reserved` 时打印拒绝行（写明程序名、画面说明的位置与放行开关）并以退出码 1 结束，不做任何准备。运行这类程序前按开发板操作规则择时（画面持续运动，受画面安全规则约束），以 Linkr 截图判读画面。

## 判定

### 样例

一次 `run` 的判据，全部满足才算通过：

| 项 | 判据 |
|---|---|
| 正常关闭 | 运行满 `Seconds` 秒后发 `WM_CLOSE`，10 秒内退出且退出码 `0x00000000` |
| D3D12 开关 | 本进程的用户态日志有放行行 `OpenAdapter12: ACCEPT process <进程> (d3d12 on: <来源>)`，没有拒绝行 `OpenAdapter12: REFUSE …` |
| 设备 | 用户态日志没有设备移除的行（`removed: first seen at`、`was removed (first at`） |
| 崩溃 | 运行窗口内应用程序事件日志没有本进程的 1000（Application Error）或 1001 事件 |
| 内核 | 运行期间的内核日志段落没有新的超时恢复与页错误行，也没有 `E` 行 |
| 画面 | 关窗前一刻的截屏主色不是纯黑，也不是启动前的桌面主色。只有主色占比不小于 0.95 时才算整屏：窗口没画东西时整屏是黑或整屏是桌面，画了东西时主色的占比到不了 0.95（最小的样例三角约占窗口的 6%） |

判失败并写出原因的情形：程序在 `Seconds` 之前自己退出（写实测秒数与退出码）；关窗后 10 秒不退出；CPU 时间连续 30 秒不前进（断言弹窗一类等输入的情形）；找不到主窗口，`WM_CLOSE` 没发出；截屏失败。原因按"崩溃事件 → D3D12 开关 → 设备移除 → 内核故障 → 内核 `E` 行 → 关闭与退出 → 画面"的次序写，末尾附一段实测摘要（运行秒数、关窗后几秒退出、退出码、日志行数、主色）。

D3D12 开关一项的判法（与 Godot 相同，行格式见[开关与放行的日志行](../../loading/policy/reference.md)）：

| 用户态日志里的 `OpenAdapter12` 行 | 判为 | 原因 |
|---|---|---|
| `ACCEPT … (d3d12 on: default)`；旧驱动写 `(d3d12 on: env)`、`(d3d12 on: file)` | 打开 | — |
| `REFUSE … (d3d12 off: <来源>)`、`REFUSE … (deny: <来源>)`、旧驱动的 `REFUSE … (d3d12 off)`、读不出进程名的 `REFUSE` 行 | 没打开 | `d3d12 not enabled for the process: the UMD log has an OpenAdapter12 REFUSE line (<那一行>)` |
| 放行行与拒绝行都有 | 没打开 | 同上：至少有一次 `OpenAdapter12` 没有用本驱动 |
| 两种行都没有，进程没有崩溃事件 | 没打开 | `d3d12 not enabled for the process: no 'd3d12 on: <source>' line in the UMD log` |
| 两种行都没有，进程有崩溃事件 | 不断定 | `no OpenAdapter12 ACCEPT line in the UMD log before the crash`：进程可能在打开适配器之前就崩溃了 |

D3D12 缺省打开，`RK_D3D12` 只有取值恰好是 `0` 时关闭。运行器仍给子进程设 `RK_D3D12=1`，作用是盖掉会话 1 环境里可能留着的 `RK_D3D12=0`；开关文件关闭时日志写拒绝行，判定照实判失败。

崩溃事件一项写在原因的第一条。有本进程的 1000（Application Error）事件时取它，按事件属性写出错模块与版本、异常码与偏移：`crashed in <模块> <版本>, exception code <异常码>, fault offset <偏移> (Application Error event 1000 at <时刻>)`，偏移可按该模块的 PDB 对到函数与源码行。只有 1001（Windows 错误报告）事件，或 1000 事件取不到属性、按消息文本写时，原样写那一行的前 300 个字符：`crash event in the Application log: <那一行>`。

- 内核日志按字节偏移取运行期间新写的一段；运行期间轮转时把 `rk3588gpu-kernel.log.1` 的尾部与新文件拼起来，并写出轮转与前半段是否取到。
  - 驱动在日志长到 64 MiB 时把它改名为 `rk3588gpu-kernel.log.1`，新文件的第一行是轮转记号 `--- rk3588gpu: log rotated, previous <n> bytes are in rk3588gpu-kernel.log.1`（`<n>` 是改名前的字节数）。
  - 判为运行期间轮转的条件（任一命中）：运行后的文件比运行前短；运行前后文件开头至多 256 字节不同；运行前没有日志（文件不存在或为空），而运行后的文件以轮转记号开头。
  - 运行前文件的第一行已经是一次更早轮转留下的记号、运行期间只追加时，开头相同，不判轮转。
  - 运行前没有日志时，`.log.1` 整份是本次运行的前半段；运行前有日志时，从运行前最后一个换行之后取 `.log.1` 的尾部。`.log.1` 与运行前的日志对不上（运行期间轮转了两次）时，写出前半段没有取到。
- 超时恢复与页错误行按公共库 `tools\lib\kernel-faults.ps1` 判，与 `capture-check.ps1`、`d9-apps.ps1`、`d11-apps.ps1`、`x8-run.ps1` 共用，前缀全表见[截屏与录屏的测试 › capture-check.ps1 的判读](../../../d3d-umd/present/screen-capture/testing.md#capture-check.ps1%20的判读)。驱动包里它在 `<包根>\lib\kernel-faults.ps1`，运行器按 `<运行器目录>\lib\` 找，找不到时停下并写出找过的两处。内核 `E` 行一项不再列已按事件计过的行。
- 内核日志的 `sched counts` 行里 `pagefault` 或 `tdr_flushed` 在段内增加了、却没有对应的事件行时，补一条写明计数从多少增到多少的行，同样判失败。

### Godot

命令行由运行器拼：

```
--rendering-driver d3d12 --rendering-method <forward_plus|mobile> --verbose --path "<AppsDir>\godot" --resolution 640x360 --position 100,100 [--gpu-index <n>] --quit-after 300 --log-file "<证据目录>\godot.log"
```

- Godot 的适配器表与编号 [参考: ext-src\godot-d3d12-driver\repo\drivers\d3d12\rendering_context_driver_d3d12.cpp:155-190、358-375]：
  - `_initialize_devices` 从 0 起反复调用 `create_adapter(i)`，取到 `DXGI_ERROR_NOT_FOUND` 为止，第 `i` 个适配器就是表里的 `#i`。
  - `create_adapter` 在工厂有 `IDXGIFactory6` 时调用 `EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE)`，没有时调用 `EnumAdapters1(i)`。
  - 不跳过软件适配器：带 `DXGI_ADAPTER_FLAG_SOFTWARE` 的适配器（WARP）照样进表，类型记 `CPU`。
- 不给 `--gpu-index` 时，Godot 按设备类型打分挑适配器：独立显卡 5、集成显卡 4、虚拟 3、`CPU` 2，分数相同取序号小的 [参考: ext-src\godot-d3d12-driver\repo\servers\rendering\rendering_device.cpp:102-116、8335-8362]。给出的序号超出表的范围时，Godot 同样改为自己挑。
- 交给 Godot 的 `--gpu-index` 按以下次序取：
  1. 给了 `-GpuIndex <n>`（`n` 不小于 0）时原样使用，不运行探针。
  2. 否则由 `d3d12probe.exe -caps` 求本 GPU 的 LUID，规则与测试集 `-Adapter auto` 相同。会话 1 一侧在启动 Godot 之前，用与 `create_adapter` 相同的调用列出各序号的 LUID；本 GPU 的 LUID 在这张表里的位置就是序号。
  3. 找不到探针、探针求不出 LUID，或会话 1 里求不出序号时，不给 `--gpu-index`，由 Godot 自己挑。这时判定不核对序号，只核对横幅里的设备名。
- 序号不取探针的 `D12P-ADAPTER a<k>` 次序，也不取固定的数。探针用 `EnumAdapters1`，经 ssh 运行时在会话 0；Godot 用 `EnumAdapterByGpuPreference`，在会话 1。开发板实测：
  - 探针在会话 0 的次序是虚拟显示器、本 GPU、WARP，按它得到的序号 1 交给 Godot，选到的是 `Microsoft Basic Render Driver`。
  - Godot 在会话 1 的表是 `#0` 本 GPU、`#1` `Microsoft Basic Render Driver`、`#2` 与本 GPU 同名的另一个适配器。按 LUID 求出的序号是 0。
- 输出：
  - 运行前一行 `gpu: index=<n> via=param …`、`gpu: index=pending via=luid luid=<LUID> …` 或 `gpu: index=auto via=auto …`。这一行不写探针的次序。
  - 运行后一行 `gpu: session 1 index=<n> via=<gpu_preference|adapters1> luid=… list=<各序号的 LUID>`；求不出时写 `index not resolved (<原因>)`。
  - 再一行 `gpu: used --gpu-index <n>` 或 `gpu: used no --gpu-index`，是实际交给 Godot 的参数。
  - `devices: #0: … | #1: …` 是 Godot 自己打印的适配器表，`banner: …` 是设备横幅行。
- `--quit-after 300` 作为最后的处理：场景脚本没走到第 120 帧时，Godot 到 300 帧自己退出，那一次没有 `RESULT` 行，判定按失败记。
- 证据是 Godot 的标准输出、标准错误与 `--log-file` 三份输出，加本进程的用户态日志。

判据，全部满足才算通过：

| 项 | 判据 |
|---|---|
| 退出码 | `0x00000000` |
| 场景结论 | 有 `RKD12-GODOT RESULT pass` 一行 |
| 设备横幅 | 有一行 `<API> <版本> - <渲染器> - Using Device #<n>: <厂商> - <设备名>`，`<API>` 是 `D3D12`，`<版本>` 形如 `12_0`，`<渲染器>` 与清单一致（`Forward+` 或 `Forward Mobile`），`<设备名>` 是 `RK3588 GPU`；给了 `--gpu-index <n>` 时 `#<n>` 与它相同 |
| D3D12 开关 | 用户态日志有放行行 `(d3d12 on: <来源>)`，没有拒绝行 `OpenAdapter12: REFUSE …`；判法与样例一节的表相同 |

- 超时被结束时判失败，原因写 `timed out after <n>s`：到时限先结束计划任务，再按进程名结束程序。
- 横幅是 `Vulkan` 时判失败，原因写 `fell back to Vulkan`：这时画面可能照样对，但测的已经不是本驱动的 D3D12 后端。工程设置关掉向 Vulkan、D3D12 与 OpenGL 的回退，正常情况下 Godot 不会换后端。
- 没有横幅行，而 Godot 自己写出了缺的前提（`D3D12CreateDevice failed …`、`No support for …`、`CheckFeatureSupport failed …`）时记 `info prerequisite missing: <那一行>`：这是驱动能力不够，不算运行器或场景的失败。不设 `RK_D3D12_LEVEL` 时驱动按逐项判定报出它能达到的最高等级（开发板上是 `11_1`），`RK_D3D12_LEVEL` 只作上限；Godot 请求 `11_0`，只有上限设在 `11_0` 以下、或缺少 Godot 另要的能力（例如着色器模型）时才记这一条。运行器不设 `RK_D3D12_LEVEL`。
- 没有横幅行、也没有缺前提行时判失败（`no device banner line`）。
- 横幅的设备名不是 `RK3588 GPU` 时判失败，原因写 `the banner device is '<设备名>'`。这时测的不是本 GPU，场景自己打印 `RKD12-GODOT RESULT pass` 也不算通过。
- 没有给 `--gpu-index`，而 Godot 的适配器表里有两项以上叫 `RK3588 GPU` 时，其余各项都符合也只记 `info cannot tell whether Godot used this GPU`：同名的适配器分不出哪一个是本 GPU。
- 调用方（上板脚本）只按末行 `APP <名字> RESULT pass` 判通过；末行是 `RESULT fail` 或 `RESULT info` 时不得判通过。`gpu:`、`banner:`、`devices:` 各行只是证据。

## Godot 静态场景

工程在 `tools/board/d12-godot/`，三个文件：`project.godot`（工程设置）、`main.tscn`（场景）、`main.gd`（自检脚本）。工程里不放 `D3D12Core.dll`，走系统运行时。

- 视口 640×360，窗口不可缩放；运行时 `--resolution 640x360`、`--position 100,100`。
- 正交相机 `size = 4`、`keep_aspect = KEEP_HEIGHT`，位于 (0,0,10) 看向 -Z：视口高度对应 4 个世界单位，每世界单位 90 像素。
- 三个 1×1×1 的 `BoxMesh`，中心在 x = -1.5、0、1.5，z = 0；材质无光照，颜色红 (1,0,0)、绿 (0,1,0)、白 (1,1,1)。屏上三个方块各占 90×90 像素。
- 环境背景纯黑，色调映射 Linear、曝光 1，关辉光与雾；多重采样、去色带、屏幕空间抗锯齿与 TAA 都关：颜色要在取样点上正好是 0 或 255。
- 画面完全静止，没有动画与相机运动，任意两次取样得到同一张图。

取样点共 22 个，每通道容差 2：

| 色块 | 屏上范围 | 取样点 | 期望 |
|---|---|---|---|
| 红 | x [140,230)，y [135,225) | (185,180)、(150,145)、(219,145)、(150,214)、(219,214) | 255,0,0 |
| 绿 | x [275,365)，y [135,225) | (320,180)、(285,145)、(354,145)、(285,214)、(354,214) | 0,255,0 |
| 白 | x [410,500)，y [135,225) | (455,180)、(420,145)、(489,145)、(420,214)、(489,214) | 255,255,255 |
| 背景 | — | (20,20)、(619,20)、(20,339)、(619,339)、(320,60)、(320,300)、(252,180) | 0,0,0 |

- 每块取中心与四个内角，内角离边缘 10 像素，避开边缘的抗锯齿与取整；背景取四角、色块上方与下方，以及红块与绿块之间的空隙 (252,180)。
- 第 120 帧取一次视口图像，先核对尺寸是 640×360，再逐点比较。每点打印一行 `RKD12-GODOT px <x>,<y> got <r>,<g>,<b> want <r>,<g>,<b>`；全部符合时打印 `RKD12-GODOT RESULT pass` 并以退出码 0 结束，否则打印 `RKD12-GODOT RESULT fail <第一个不符的点>` 并以退出码 1 结束。
- 视口纹理在帧画完之后才可读，因此取图之前等 `RenderingServer.frame_post_draw`。

## 运行环境

- 开发板：管理员 pwsh 7、ARM64 的样例产物与 x64 一份（可选）、会话 1 有控制台用户登录、`screen-grab.ps1` 与运行器放在一起。驱动包的包根同时带运行器与 `screen-grab.ps1`，从包根运行时不必给 `-GrabScript`。
- Godot 两项另要 ARM64 的 Godot 运行时放在 `<PkgDir>\godot\`。
- 运行前驱动包已安装，且 D3D12 可以打开；运行器只给子进程设环境变量。

## 本目录的文件

- `README.md`：本文件。
- `testing.md`：电脑上的单测、开发板判据与验证记录。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->
