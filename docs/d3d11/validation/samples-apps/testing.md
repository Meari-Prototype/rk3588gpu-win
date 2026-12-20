# 实际程序的测试

D3D11 实际程序在开发板上的验证：程序清单、安装、运行方式、画面说明、判据与验证记录。程序分三类：DirectX SDK（June 2010）的 14 个 D3D11 示例、5 个 Unigine 基准、Edge 的 WebGPU 兼容模式。上板脚本 `tools/board/d11-apps.ps1` 按安装（`prepare`）、运行（`run`）、列表（`list`）三个命令组织这些程序，判定均写成纯函数。

`[参考: DXSDK_Jun10.exe 包内 <路径>]` 指下载件里的文件成员，行号与字符串按解出的包内文件核对（解出物放在临时目录，不随仓库保存）。下载件由测试者自备，放在 `tools-dl\d3d11-apps\` 与 `tools-dl\d3d9-apps\` 下，校验和见两份目录的 `SHA256SUMS`。

## 程序清单

名字是 `run` 与 `list` 用的标识。开发板是 ARM64；x86 与 x64 的程序都经系统的模拟层运行。全部程序的两份架构取值写在清单里。

| 名字 | 程序 | 架构 | 运行形态 | 要不要预约 | 时限 | 画面 |
|---|---|---|---|---|---|---|
| `dxut11-SimpleSample11` | DirectX SDK 示例 SimpleSample11 | x86、x64 | 渲染满 900 帧后自动退出 | 不要 | 300 秒 | 蓝色清屏色加 HUD 文字，不画 3D 物体；静止 |
| `dxut11-BasicHLSL11` | DirectX SDK 示例 BasicHLSL11 | x86、x64 | 同上 | 不要 | 600 秒 | 带纹理的模型；静止，用户不动鼠标时画面不变 |
| `dxut11-BasicCompute11` | DirectX SDK 示例 BasicCompute11 | x86、x64 | 控制台程序，自己退出 | 不要 | 120 秒 | 没有画面 |
| `dxut11-ComputeShaderSort11` | DirectX SDK 示例 ComputeShaderSort11 | x86、x64 | 控制台程序，自己退出 | 不要 | 600 秒 | 没有画面 |
| `dxut11-NBodyGravityCS11` | DirectX SDK 示例 NBodyGravityCS11 | x86、x64 | 渲染满 900 帧后自动退出 | 要 | 600 秒 | 10000 个粒子在重力下运动；每帧更新 |
| `dxut11-HDRToneMappingCS11` | DirectX SDK 示例 HDRToneMappingCS11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止的 HDR 场景与色调映射 |
| `dxut11-OIT11` | DirectX SDK 示例 OIT11 | x86、x64 | 同上 | 不要 | 600 秒 | 三个大的半透明四边形（红、绿、蓝）；静止 |
| `dxut11-SimpleBezier11` | DirectX SDK 示例 SimpleBezier11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止的 Bézier（Möbius 带）曲面 |
| `dxut11-SubD11` | DirectX SDK 示例 SubD11 | x86、x64 | 同上 | 要 | 600 秒 | 细分的模型与电影镜头动画 |
| `dxut11-PNTriangles11` | DirectX SDK 示例 PNTriangles11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止的 PN 三角网格（tiny 与 tiger） |
| `dxut11-DetailTessellation11` | DirectX SDK 示例 DetailTessellation11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止的位移表面；旋转镜头开关缺省关 |
| `dxut11-DynamicShaderLinkage11` | DirectX SDK 示例 DynamicShaderLinkage11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止的模型 |
| `dxut11-MultithreadedRendering11` | DirectX SDK 示例 MultithreadedRendering11 | x86、x64 | 同上 | 要 | 600 秒 | 三个物体缓慢运动；每帧更新 |
| `dxut11-CascadedShadowMaps11` | DirectX SDK 示例 CascadedShadowMaps11 | x86、x64 | 同上 | 不要 | 600 秒 | 静止场景与级联阴影 |
| `unigine-heaven` | Unigine Heaven 4.0 | x86 | 运行到时限结束进程 | 不要（`run` 仍要加 `-Reserved`） | 600 秒 | 开发板实测第 200 秒截图是城堡，约 1 帧每秒 |
| `unigine-valley` | Unigine Valley 1.0 | x86 | 同上 | 不要（`run` 仍要加 `-Reserved`） | 600 秒 | 开发板实测第 200 秒截图是草地，约 3 帧每秒 |
| `unigine-superposition` | Unigine Superposition 1.1 | x64 | 同上 | 不要（`run` 仍要加 `-Reserved`） | 600 秒 | 开发板实测第 200 秒截图是实验室，约 1.1 帧每秒；官方要求 2 GB 显存 |
| `unigine-tropics` | Unigine Tropics 1.3 | x86 | 同上 | 不要（`run` 仍要加 `-Reserved`） | 600 秒 | 开发板实测第 200 秒截图是海滩，约 9 帧每秒 |
| `unigine-sanctuary` | Unigine Sanctuary 2.3 | x86 | 同上 | 不要（`run` 仍要加 `-Reserved`） | 600 秒 | 未查明：引擎场景，含加载与镜头运动 |
| `edge-webgpu-compat` | Edge 打开 `webgpu-compat.html` | 任意 | 由 `r-edge-webgpu.sh` 起 Edge | 不要 | 150 秒 | 深灰底色上一帧静止的浅蓝三角形，不更新 |

- `prepare` 阶段另有只有安装步骤的两项：`dxsdk-samples`（解出示例、媒体与示例目录）与 `dxsdk-redist`（D3DX11 与 D3D 编译器的运行库），不在 `run` 与 `list` 的 `run` 项里；`list` 会打印它们。
- `unigine-tropics` 与 `unigine-sanctuary` 不在初始表里。两个 MSI 的 `launchers` 目录下有 `d3d11_windowed_1024x768.bat`，按该启动脚本的 `-video_app direct3d11` 加入清单；两项不单独预约，`run` 仍要加 `-Reserved`。D3D9 与 D3D11 的这两项只差 `-video_app`，`run` 可以直接使用 D3D9 实际程序装好的同一份（见"安装与准备"）。
- 时限全部未实测。D3D9 的同类读数是 900 帧在 x64 上 19～47 秒结束、x86 约 200 秒以上。D3D11 示例没有开发板读数，除 `SimpleSample11` 取 300 秒、`BasicCompute11` 取 120 秒外，其余取 600 秒。`ComputeShaderSort11` 取 600 秒：512×512 个元素的位排序在 GPU 上分多轮派发，CPU 侧也要排序。Unigine 取 600 秒（含世界加载）。Edge 取 150 秒（与 `r-edge.sh` 的硬超时相同）。每项的值写在 `d11-apps.ps1` 的 `Get-D3d11AppCatalog` 里，`list` 打印。

## 安装与准备

`prepare` 从 `C:\rock5t\apps\d3d11\` 下测试者复制上去的文件安装或解包，已装的跳过；每项输出一行 `PREP <名字> ok|skip|fail <原因>`。下载件按 `tools-dl\d3d11-apps\` 与 `tools-dl\d3d9-apps\` 的子目录名放：

```
C:\rock5t\apps\d3d11\
    dxsdk-jun10\DXSDK_Jun10.exe
    unigine-heaven\Unigine_Heaven-4.0.exe
    unigine-valley\Unigine_Valley-1.0.exe
    unigine-superposition\Unigine_Superposition-1.1.exe
    unigine-tropics\Unigine_Tropics-1.3.msi
    unigine-sanctuary\Unigine_Sanctuary-2.3.msi
```

| 项 | 做法 | 跳过条件 |
|---|---|---|
| `dxsdk-samples` | 板上有 7-Zip 时，从 `DXSDK_Jun10.exe` 解出 `Samples\C++\Direct3D11\Bin\`、`Samples\Media\`、`Redist\` 与 14 个示例的目录 `Samples\C++\Direct3D11\<示例>\`，移到 `C:\rock5t\apps\d3d11\dxsdk\`（`Bin\x86`、`Bin\x64`、`Media`、`Redist`，示例目录为 `dxsdk\<示例>\`），再把示例共用的 `AdaptiveTessellation.hlsl` 拷进两个示例目录，并把 `DetailTessellation11` 要的五张底图拷进 `dxsdk\Media\Textures\`（见本表下的说明）；其余已就位、只缺共用文件时只解这一个文件。没有 7-Zip 时失败，由测试者在电脑上解出后按同一布局复制上去。下载件不在 `<AppsDir>\dxsdk-jun10\` 时，使用 D3D9 已在板上的 `C:\rock5t\apps\d3d9\dxsdk-jun10\DXSDK_Jun10.exe` | `dxsdk\Bin\x86`、`Bin\x64`、`Media`、`Redist`、14 个示例目录与两份共用文件都在 |
| `dxsdk-redist` | 先检查 `System32` 与 `SysWOW64` 的 `d3dx11_43.dll`、`d3dx9_43.dll` 与 `d3dcompiler_43.dll`，缺时运行 `dxsdk\Redist\DXSETUP.exe /silent`。再把 x86 示例的 VC++ 2010 运行库（`msvcr100.dll`、`msvcp100.dll`）放进 `dxsdk\Bin\x86\`：先从 `SysWOW64` 拷，没有时用 7-Zip 从 `DXSDK_Jun10.exe` 取出（见本表下的说明）。两份运行库仍缺时本项判 `fail`，原因写缺的文件名 | 三个 D3DX 与编译器运行库在 `System32` 与 `SysWOW64` 都在，且 `Bin\x86` 有两份 VC++ 2010 运行库 |
| `unigine-heaven` | `Unigine_Heaven-4.0.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART /DIR="C:\rock5t\apps\d3d11\install\unigine-heaven"` | 主程序 `bin\Heaven.exe` 已在任一候选位置（见本表下的说明） |
| `unigine-valley` | 同上，装到 `install\unigine-valley` | 主程序 `bin\Valley.exe` 已在任一候选位置 |
| `unigine-superposition` | 同上，装到 `install\unigine-superposition` | 主程序 `bin\superposition.exe` 已在任一候选位置 |
| `unigine-tropics` | `msiexec /i <msi> INSTALLDIR=C:\rock5t\apps\d3d11\install\unigine-tropics /qn /norestart`，不等待 `msiexec` 自己退出：主程序到位且目标目录的文件数连续 5 次（约 10 秒）不变时结束 `alredist.exe` 与 `msiexec` 并停止 `msiserver`；到 900 秒仍未稳定也这样结束 | 主程序 `Tropics.exe` 已在任一候选位置，含 D3D9 实际程序装好的一份 |
| `unigine-sanctuary` | 同上，装到 `install\unigine-sanctuary` | 主程序 `Sanctuary.exe` 已在任一候选位置，含 D3D9 实际程序装好的一份 |

- 示例共用文件：`PNTriangles11.hlsl` 与 `DetailTessellation11.hlsl` 都 `#include "AdaptiveTessellation.hlsl"`，而 `DXSDK_Jun10.exe` 包内这个文件只有 `DecalTessellation11\` 下的一份（安装程序装到各示例目录时复制）。当按示例目录解出时，两个示例都缺它：fxc 报 `X1507: failed to open source file: 'AdaptiveTessellation.hlsl'`，开发板实测 PNTriangles11 以 DXUT 退出码 8 结束，DetailTessellation11 以空的着色器字节码继续执行而崩溃（`0xC0000005`）。`D3DX11CompileFromFile` 的 include 参数是 NULL，按主 `.hlsl` 所在目录解析 `#include`，因此 `prepare` 把它拷进两个示例目录。
- DetailTessellation11 的五张底图：建设备时按 `DetailTessellation11.cpp` 的纹理表载入 `Textures\rocks.jpg`、`stones.bmp`、`wall.jpg`、`wood.jpg`、`concrete.bmp`，失败即让设备建成回调返回失败。`DXSDK_Jun10.exe` 包内这五个文件只在 `ParallaxOcclusionMapping\Media\` 下，安装程序按内嵌安装器 cab 里 `manifest.csv` 的复制行把它们装到 `Samples\Media\Textures\`；7-Zip 解包没有这一步，示例以 DXUT 退出码 8 结束（设备建成回调失败）。因此 `prepare` 把这五个文件解出并拷进 `dxsdk\Media\Textures\`。
- x86 示例的 VC++ 2010 运行库：14 个 x86 示例都导入 `MSVCR100.dll`，ComputeShaderSort11 另导入 `MSVCP100.dll`（按包内 `Bin\x86\*.exe` 的导入表核对）。开发板的 `SysWOW64` 没有这两份时，14 个 x86 示例都在加载阶段以 `0xC0000135`（`STATUS_DLL_NOT_FOUND`）退出，用户态驱动日志里没有它们的段落。下载件里的取法（只解包，不运行安装包）：`DXSDK_Jun10.exe` 是带两个内嵌 cab 的 PE，7-Zip 缺省只打开大的那个（`DXSDK\` 下的 SDK 本体，没有运行库）；用 `7z l -t# -slt` 列出内嵌 cab，按大小从小到大试，小的 `3.cab`（86207903 字节）放安装器文件，其中有 `vc10redist_x86.exe`（VC++ 2010 Redistributable 10.0.30319.1，自解压 cab）；它里面的 `vc_red.cab` 带 `F_CENTRAL_msvcr100_x86` 与 `F_CENTRAL_msvcp100_x86`，改名即是两个 DLL。成员名与大小按电脑上的同一份下载件用 7-Zip 列出核对。
- Inno Setup 的三个安装包：三个开关是 Inno Setup 的常规静默参数 [网页: https://jrsoftware.org/ishelp/topic_setupcmdline.htm]。目录布局、主程序与启动参数取自安装包 `setup-0` 段的文件表与快捷方式表、`setup-1` 段里的启动器文件（Inno Setup 6.0.0 与 5.5.7 的 LZMA 数据，只读解出）：
  - Heaven 与 Valley：缺省目录是 Program Files 下的 `Unigine\Heaven Benchmark 4.0` 与 `Unigine\Valley Benchmark 1.0`；桌面快捷方式指向安装根下的 `heaven.bat` 与 `valley.bat`（内容是启动 `browser_x86.exe` 启动器）。引擎是 `bin\Heaven.exe` 与 `bin\Valley.exe`（x86）。
  - Superposition：缺省目录是 `Unigine\Superposition Benchmark`；桌面快捷方式指向 `bin\launcher.exe`（Qt 启动器）。顶层的 `Superposition.exe` 不是引擎：开发板实测它 16 秒后以退出码 0 结束，用户态驱动日志里没有它的段落。引擎是 `bin\superposition.exe`（x64）。
- Unigine 主程序按以下顺序查找，取第一个存在的：
  1. `prepare` 指定的目录 `<AppsDir>\install\<名字>\` 下的主程序。
  2. 公共桌面与各用户桌面上安装程序建的快捷方式指向的安装根（目标在 `bin` 目录里时取上两级，否则取上一级）。
  3. Program Files 与 Program Files (x86) 下的缺省目录（32 位安装程序在 64 位系统上装到后者）。
  4. Tropics 与 Sanctuary 另查 D3D9 实际程序的安装 `C:\rock5t\apps\d3d9\install\<名字>\`。同一个 MSI 产品已经装过时，再次 `msiexec /i` 只进入维护模式，不往新的 `INSTALLDIR` 装文件：开发板实测 D3D11 的 Tropics 安装 900 秒后被看门狗结束，目标目录里没有 `Tropics.exe`。因此已由 D3D9 装好时 `prepare` 直接 `skip`。
- 装完仍找不到主程序时，`prepare` 判 `fail`，原因列出查过的位置与目标目录顶层的文件。
- 两个 MSI 的安装与看门狗做法照 [D3D9 实际程序的安装](../../../d3d9/testing/apps/testing.md)：两个安装包会带出 `alredist.exe`，它在没有界面的会话里不退出。
- D3DX 与 D3D 编译器的运行库应当已由 D3D9 的 `dxsdk-redist` 装过 [推断]。`run` 运行 DXUT11 示例与控制台示例之前先检查运行库（`d3dx11_43.dll`、`d3dx9_43.dll`、`d3dcompiler_43.dll` 在对应架构的系统目录；`msvcr100.dll`、`msvcp100.dll` 在 exe 目录或系统目录），缺时不运行，结论写 `fail` 并写出缺失的文件名（见"判据"）。
- 示例的 `.hlsl`、`.fx` 与随包媒体在 `Samples\C++\Direct3D11\<示例>\` 与 `Samples\Media\` 下，`dxsdk-samples` 把 14 个示例目录解到 `dxsdk\<示例>\`。只解 `Bin` 与 `Media` 时示例找不到自己的着色器文件，与 D3D9 的同类读数相同。

## 运行方式

### DirectX SDK 的 D3D11 示例

每个 DXUT11 示例的命令行模板（`d11-apps.ps1` 生成）：

```
<dxsdk>\Bin\<架构>\<示例>.exe -windowed -forcevsync:0 -width:640 -height:480 -quitafterframe:900 -noerrormsgboxes -adapter:<n> -forcefeaturelevel:D3D_FEATURE_LEVEL_11_0
```

参数由 DXUT11 的 `DXUTParseCommandLine` 解析：入口用 `CommandLineToArgvW` 拆开后逐个处理 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:778]。各参数的含义与出处：

| 参数 | 作用 | 出处 |
|---|---|---|
| `-windowed` | 窗口模式 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:841-845] |
| `-forcevsync:0` | 关垂直同步 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:883-891] |
| `-width:640`、`-height:480` | 窗口宽高 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:893-911] |
| `-quitafterframe:900` | 渲染满 900 帧后自动退出 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:946-954] |
| `-noerrormsgboxes` | 出错不弹对话框，只写调试输出 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:956-960] |
| `-adapter:<n>` | 指定 DXGI 适配器序号 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:831-839] |
| `-forcefeaturelevel:D3D_FEATURE_LEVEL_11_0` | 要求 D3D11 的 11_0 档 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:798-814] |

- 带值的参数必须写成冒号形式（`-width:640`），不能写成空格分隔：参数名匹配函数只接受参数名后紧跟冒号或串尾 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:999-1013]，取值函数只读冒号后面的内容。
- 不认识的参数只输出一条调试文本，不弹对话框 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:981-989]。
- `-forcehal` 是 D3D9 的参数（把设备类型设为 `D3DDEVTYPE_HAL`），D3D11 的设备设置没有这一项，命令行里不使用 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:863-867、2553-2555]。
- 适配器序号：DXGI 的 `EnumAdapters1` 不列出 WARP，开发板上的 0 号是本项目的适配器（渲染专用的 Mali-G610）。脚本缺省传 `-adapter:0`，`run` 的结论按用户态驱动日志检查打开的是本项目的适配器，不依赖序号；`-Adapter <n>` 给 0 以上时照用。
- 自动退出：`-quitafterframe:900` 渲染满 900 帧后 DXUT11 自动退出进程。到时被结束判失败（见"判据"第 3 条）。

### 两个控制台示例

`BasicCompute11` 与 `ComputeShaderSort11` 没有窗口，直接运行不带参数：

- `BasicCompute11`：`int main` 建硬件设备、算 1024 个元素的加法，把结果读回并与 CPU 结果比较，打印 `succeeded` 或 `failure`。结果不对时仍返回 0，判定要看输出里的 `failure` 行（`BasicCompute11.cpp` 的 `main`）。
- `ComputeShaderSort11`：`int __cdecl wmain()` 建硬件设备，对 512×512 个元素做位排序，再在 CPU 上排序并比较，打印 `Comparison Succeeded` 或 `Comparison FAILED`。结果不对时仍返回 0，判定要看 `Comparison FAILED` 行。硬件设备建不成时弹一个询问是否改用参考设备的对话框（`ComputeShaderSort11.cpp` 的 `wmain`），没有错误对话框参数；`run` 的 CPU 看门狗在 30 秒内检出并结束进程，判 `stalled`。
- 两个程序运行时，`run` 与其他程序一样缺省设 `RK_UMD_FL11=1`（见"环境变量"），并照老习惯设 `RK_UMD_ALLOW=<主程序名>`；后者现在不起作用：D3D 用户态驱动缺省放行所有进程，只拒绝[拒绝名单](../../../d3d-umd/README.md)里的进程。

### Unigine 基准

- 两个 MSI（Tropics、Sanctuary）：启动参数取自安装包的 `launchers\d3d11_windowed_1024x768.bat`，工作目录是安装根（`-data_path ./`）：

  ```
  Tropics.exe -video_app direct3d11 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script tropics/unigine.cpp -extern_define RELEASE
  Sanctuary.exe -video_app direct3d11 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script sanctuary/unigine.cpp
  ```

  出处：Tropics 的窗口启动脚本 [参考: Unigine_Tropics-1.3.msi 包内 launchers/d3d11_windowed_1024x768.bat]；Sanctuary 的窗口启动脚本 [参考: Unigine_Sanctuary-2.3.msi 包内 launchers/d3d11_windowed_1024x768.bat]。两项的差异照原样保留。
- 三个 Inno Setup 安装包（Heaven、Valley、Superposition）：工作目录是引擎主程序所在的 `bin` 目录（`-data_path` 相对它）。

  ```
  Heaven.exe -project_name Heaven -data_path ../ -engine_config ../data/heaven_4.0.cfg -system_script heaven/unigine.cpp -sound_app openal -extern_define RELEASE -video_app direct3d11 -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768
  Valley.exe -project_name Valley -data_path ../ -engine_config ../data/valley_1.0.cfg -system_script valley/unigine.cpp -sound_app openal -extern_define RELEASE -video_app direct3d11 -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768
  superposition.exe -project_name Superposition -console_command "world_load superposition/superposition" -video_app direct3d11 -video_mode -1 -video_width 1024 -video_height 768 -video_fullscreen 0 -sound 0 -shaders_quality 0 -textures_quality 0 -dof 0 -motion_blur 0
  ```

  出处：Heaven 与 Valley 的参数照 `data\launcher\launcher.xml` 引的界面脚本里的 `SimpleCommandLine` 与 `SimpleExternDefine` 写，不加载 `GPUMonitor` 插件（它读显卡厂商的监控接口），窗口参数与 Tropics 相同；Superposition 的参数照 `bin\superposition_cli.exe` 拼命令行的格式串写，画质取最低档。主程序的查找顺序见"安装与准备"。
- 五项都没有自动退出的参数，按"运行到时限结束进程"处理。`AutoExit` 是 `unknown`：到时被结束判失败，原因里写出时限是估算值；提前以非 0 退出也判失败。查到自动退出参数后改为 `yes`，判据第 3 条按"自动退出、退出码 0"执行。
- 程序自报的呈现失败行（例如 D3D9 读数的 `D3D9AppWindow::do_swap(): can't present device 0x...`）本清单没有配置。开发板实测 Unigine 五项的 D3D11 读数中用户态失败行为 0。第 200 秒截图上 Heaven 是城堡，Valley 是草地，Superposition 是实验室，Tropics 是海滩。`unigine-tropics` 的 D3D11 模式运行通过。`app-out.txt` 中出现同类失败行时，加进清单的 `OutputFailPattern`。

### Edge 的 WebGPU 兼容模式

- 页面 `mesa/tests/webgl/webgpu-compat.html` 请求一次兼容模式的适配器，画一帧静止的三角形，然后写一行：

  ```
  WEBGPU-COMPAT RESULT pass|fail adapter=<vendor/architecture/device/description> mode=<compatibility|core> triangle=center(r,g,b) reason=<原因>
  ```

- 请求写法：`navigator.gpu.requestAdapter({ featureLevel: 'compatibility' })`。这是 Chrome 146 起的写法 [网页: https://developer.chrome.com/blog/new-in-webgpu-146]；`featureLevel` 为 `compatibility` 时，页面在支持 core 的设备上仍可获得 core 适配器，页面用适配器有没有 `core-features-and-limits` 记下 `mode`。`mode=compatibility` 表示实际获得的是兼容模式适配器。早期草案的 `compatibilityMode: true` 只作为 `featureLevel` 请求返回 null 时的回退，`mode` 里写明。
- 页面先画到 64×64 的离屏纹理并读回中心像素，确认三角形落到了画面上；再画同一帧到 canvas，供 Linkr 截图。只提交一次，页面随后不更新。画面是深灰底色上的浅蓝三角形，符合[测试画面的防闪烁规则](../../../testing/display-safety.md)，不要预约。
- `tools/board/r-edge-webgpu.sh` 照 `tools/board/r-edge.sh` 的做法：把页面复制到 `C:\rock5t\apps\d3d11\webgpu-compat.html`，经 `x8-run1` 在会话 1 起 Edge，打开 `file:///C:/rock5t/apps/d3d11/webgpu-compat.html`，约 35 秒后 Linkr 拍一张截图；结果行先从 `x8-run1` 收集的进程输出取，取不到再从 `--log-file` 指定的 `chrome_debug.log` 取。Edge 版本低于 146 时兼容模式尚未提供，脚本把 `pass` 改记 `info` 并写出 `edge=<版本号>`。

## 环境变量

`run` 给程序进程设两个变量，写在会话 1 的 cmd 行上：

| 变量 | 取值 | 作用 |
|---|---|---|
| `RK_UMD_FL11` | `1` | 功能等级的测试开关：用户态驱动照报到 11_1，预核与整套核对只写日志；等级行的来源写 `env RK_UMD_FL11=1 (test switch)`。开关说明见[功能等级上报](../../feature-level/reporting/README.md#档位缺省关闭开关与测试开关) |
| `RK_UMD_ALLOW` | 主程序文件名 | 已不起作用：D3D 用户态驱动缺省放行所有进程，只拒绝 `RK_UMD_DENY` 与 DLL 同目录的 `rk_umd_deny.txt` 里的进程（见 [D3D 用户态驱动](../../../d3d-umd/README.md)）。`run` 仍设它是历史遗留 |

- 加 `-NoFl11Env` 时不设 `RK_UMD_FL11`。用于按缺省档运行：缺省最高档是 11_1，等级行写运行时实际选择的档，来源写 `default`。判据第 2 条仍然检查。
- 加 `-Trace` 时另设 `RK_UMD_VERBOSE=1`，收详细日志。详细日志拖慢程序，缺省不设，时限按不开日志的读数定。
- 变量之间不留空格：cmd 把 `&` 前的空格计入取值，`set RK_UMD_FL11=1 & set ...` 取到的是 `1 `，驱动按非 `1` 处理（D3D9 实测）。

## 可见画面

[测试画面的防闪烁规则](../../../testing/display-safety.md)（P0）适用于本模块运行的全部程序与网页：任意 1 秒内大面积的亮暗或颜色变化不超过 3 次，不做红色与其他颜色的交替，不做高对比条纹或棋盘格的滚动。

| 程序 | 画面说明 | 依据 | 判断 |
|---|---|---|---|
| `dxut11-SimpleSample11` | 蓝色清屏色，HUD 与示例 UI 的文字；不画 3D 物体 | `OnD3D11FrameRender` 里只有清屏与 HUD，`// Render objects here...` 之后没有绘制调用 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/SimpleSample11/SimpleSample11.cpp:330-386] | 静止，不要预约 |
| `dxut11-BasicHLSL11` | 一个带纹理的模型；HUD 文字 | `OnFrameMove` 只按用户输入移动镜头，`OnD3D11FrameRender` 只用镜头矩阵与光照方向、不读时间参数 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/BasicHLSL11/BasicHLSL11.cpp:208-212、:499-571] | 静止，不要预约 |
| `dxut11-BasicCompute11` | 没有窗口 | 控制台程序，`int main` 只用 `printf` 输出 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/BasicCompute11/BasicCompute11.cpp:80-182] | 没有画面 |
| `dxut11-ComputeShaderSort11` | 没有窗口 | 控制台程序，`int __cdecl wmain()` 只用 `printf` 输出；只有硬件设备建不成时才弹参考设备对话框 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/ComputeShaderSort11/ComputeShaderSort11.cpp:363-446] | 没有画面 |
| `dxut11-NBodyGravityCS11` | 黑底上 10000 个粒子，按重力场运动 | `OnFrameMove` 每帧对 `MAX_PARTICLES` 个粒子派发计算着色器 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/NBodyGravityCS11/NBodyGravityCS11.cpp:57、:380-412] | 持续运动，要预约 |
| `dxut11-HDRToneMappingCS11` | HDR 场景、天空盒与色调映射 | `OnFrameMove` 只处理镜头；`OnD3D11FrameRender` 不读时间参数（只把 `fElapsedTime` 传给设置对话框与 HUD） [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/HDRToneMappingCS11/HDRToneMappingCS11.cpp:339-343、:1518-1526、:1685-1690] | 静止，不要预约 |
| `dxut11-OIT11` | 三个大的半透明四边形，红、绿、蓝三种颜色按深度合成 | `CScene::OnD3D11CreateDevice` 填 12 个顶点、三组顶点色，`CScene::D3D11Render` 每帧画三次；`OnFrameMove` 只处理镜头 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/OIT11/Scene.cpp:34-100、:121-152；OIT11/main.cpp:181-185] | 静止，不要预约 |
| `dxut11-SimpleBezier11` | 一张 Bézier 曲面构成的 Möbius 带 | 控制点表 `g_MobiusStrip` 驱动同一个静止曲面；`OnFrameMove` 只处理镜头 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/SimpleBezier11/SimpleBezier11.cpp:211-215、:452-458、:573；MobiusStrip.h:18] | 静止，不要预约 |
| `dxut11-SubD11` | 细分的模型与电影镜头 | `OnFrameMove` 按帧时间更新 `SubDMesh`，电影模式下按 `g_iMovieCurrentFrame` 更新模型与镜头 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/SubD11/SubD11.cpp:392-418] | 持续运动，要预约 |
| `dxut11-PNTriangles11` | tiny 与 tiger 两个 PN 三角网格 | `OnFrameMove` 只处理镜头与光源镜头；模型矩阵固定 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/PNTriangles11/PNTriangles11.cpp:368-373] | 静止，不要预约 |
| `dxut11-DetailTessellation11` | 位移与细节曲面细分的表面 | `g_bAnimatedCamera` 缺省 `FALSE`，只有命令行给 `animatedcamera` 或 UI 勾选 Rotating Camera 时才按时间转动镜头；脚本不给该参数 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/DetailTessellation11/DetailTessellation11.cpp:181、:401-403、:1452-1465] | 静止，不要预约 |
| `dxut11-DynamicShaderLinkage11` | 一个带材质与纹理的模型 | `OnFrameMove` 只处理镜头；材质由 UI 选择 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/DynamicShaderLinkage11/DynamicShaderLinkage11.cpp:289-293] | 静止，不要预约 |
| `dxut11-MultithreadedRendering11` | 三盏顶灯缓慢摆动，多线程渲染 | `OnFrameMove` 用累计时间与 `sinf`/`cosf` 更新三盏灯的方向 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/MultithreadedRendering11/MultithreadedRendering11.cpp:482-507] | 持续运动，要预约 |
| `dxut11-CascadedShadowMaps11` | 静止场景与级联阴影 | `OnFrameMove` 只处理镜头；场景与光源固定 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D11/CascadedShadowMaps11/CascadedShadowMaps11.cpp:388-393] | 静止，不要预约 |
| `unigine-heaven`、`unigine-valley`、`unigine-superposition` | 引擎场景；开发板实测第 200 秒截图：Heaven 是城堡，Valley 是草地，Superposition 是实验室 | 画面取自开发板实测截图；测试者确认不会频闪 | 不要预约：测试者确认不会频闪；`run` 仍要加 `-Reserved` |
| `unigine-tropics`、`unigine-sanctuary` | 引擎场景；开发板实测第 200 秒截图：Tropics 是海滩；Sanctuary 的画面没有单独的记录 | Tropics 的画面取自开发板实测截图，Sanctuary 没有单独的记录；测试者确认不会频闪 | 不要预约：测试者确认不会频闪；`run` 仍要加 `-Reserved` |
| `edge-webgpu-compat` | 深灰底色上的浅蓝三角形，一帧后不再更新 | `mesa/tests/webgl/webgpu-compat.html` 只提交一次绘制，没有动画循环 | 静止，不要预约 |

- 标"要预约"的程序在运行前按[测试画面的防闪烁规则 › 运行规则](../../../testing/display-safety.md#运行规则)单独预约确认（程序、画面内容、持续时间），避免人员直视闪烁画面，只以截图判读。
- `dxut11-BasicCompute11` 与 `dxut11-ComputeShaderSort11` 确认没有窗口，写"没有画面"；两者不进入预约名单。
- 其余 DXUT11 示例在源码里能证明画面没有随时间变化的输入，标"不要预约"。鼠标或键盘操作会改画面，运行期间不操作。
- `unigine-heaven`、`unigine-valley`、`unigine-superposition`、`unigine-tropics` 与 `unigine-sanctuary` 由测试者确认不会频闪，标"不要预约"。`d11-apps.ps1` 的程序表仍把这五项列为要预约，因此 `run` 仍要加 `-Reserved`。

## 判据

每个程序按 `run` 的输出判，末行 `APP <名字> RESULT pass|fail|info <原因>`：

1. 用户态驱动日志有本进程的 D3D11 适配器打开行：`OpenAdapter10: ` 或 `OpenAdapter10_2: ` 的 `Interface=` 行，且同名前缀有 `ACCEPT` 行。只经 D3D9 的 `OpenAdapter: ` 打开时判失败，原因写"没走 D3D11 入口"。
2. 等级行是 11_0 或 11_1。每次 `CreateDevice` 都写等级行，缺省档的实际行例如 `CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)`。缺省 `run` 设 `RK_UMD_FL11=1`，来源写 `env RK_UMD_FL11=1 (test switch)`。没有等级行、或档是 10_1/10_0 判失败。
3. 退出：全部程序都必须自己退出且退出码 0；到时被结束、CPU 时间连续 30 秒不前进被结束、退出码非 0 都判失败。退出码非 0 时，原因里在退出码后用括号写含义（见本节下的退出码表）。`AutoExit` 为 `unknown` 的 Unigine 五项没有查到自动退出参数，到时被结束同样判失败，原因里写出时限是估算值；提前以 0 退出算通过，以非 0 退出判失败。查到自动退出参数后改为 `yes`。时限的取值依据与估算值见"程序清单"一节的注记。
4. 应用程序事件日志 1000、1001 没有本进程的记录。1000（Application Error）按事件属性写成一行：程序名、出错模块与版本、异常码、出错偏移，属性够 12 个时加模块路径。不用消息文本的原因：消息按系统语言本地化，经 ssh 传回的中文成为问号（开发板实测 `????????: DetailTessellation11.exe`），而且消息前两行没有出错模块与偏移。属性的顺序按 Windows 的 Application Error 事件模板 [推断]；属性不足 8 个时与 1001 一样取消息的前两行。
5. 内核日志没有超时恢复与页错误行，判法是公共库 `tools\lib\kernel-faults.ps1` 的 `Select-KernelFaultLines`（前缀全表见[截屏与录屏的测试 › capture-check.ps1 的判读](../../../d3d-umd/present/screen-capture/testing.md#capture-check.ps1%20的判读)；板上把它放在 `d11-apps.ps1` 所在目录的 `lib\` 下）。停止设备时的计数行 `I diag: stop device: ddi counts: ... ResetFromTimeout=1 ...` 不计入：它是从启动设备起的累计次数，不是本段里发生的事件；段内真有超时恢复时驱动另写 `tdr: ResetFromTimeout: ...` 行。
6. Linkr 截图由测试者判读，脚本不判。
7. 内核日志没有被拒绝的呈现：段内有 `ddi: Present #<n> ... -> 0x<非零>` 行时判失败，原因写出条数与首行。有 `ddi: Present` 行而没有 `disp.pblt: copy #<n> ok` 行时只在原因末尾写一句说明，不判失败：两行都按约 256 帧采样，短程序可能一行都没有。这一条与退出码、画面分开判，原因：程序对呈现失败可以不判，退出码仍是 0。

另有一条：控制台程序自报的失败行判失败。`BasicCompute11` 的输出出现 `failure` 行、`ComputeShaderSort11` 出现 `Comparison FAILED` 行时，即使退出码是 0 也判失败（源码里这两个程序在结果不对时仍返回 0）。

退出码的含义（`Get-ExitCodeNote`）：

| 退出码 | 含义 | 适用 |
|---|---|---|
| 2～9、11 | DXUT 按错误种类给的退出码：2 没有 Direct3D、3 没有兼容设备、4 找不到媒体文件、5 退出时引用计数不为 0、6 建设备失败、7 重置设备失败、8 设备建成回调（各示例的 `OnD3D11CreateDevice`）返回失败，多半是建着色器或资源失败、9 交换链改尺寸回调失败、11 设备被移除 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT11/Core/DXUT.cpp:4439-4463] | 仅 DXUT11 示例；控制台示例自己定退出码，不按这张表解释 |
| `0xC0000135` | `STATUS_DLL_NOT_FOUND`：缺导入的 DLL，进程没有到达驱动 | 全部程序 |
| `0xC0000005` | 访问违例 | 全部程序 |
| `0xC0000409` | 栈缓冲区溢出或快速失败 | 全部程序 |

- `run` 的判定结论只有 `pass` 与 `fail`。`info` 只用于例外情况：程序不归 `run` 起（Edge）、会话 1 无登录用户、程序文件未安装，以及按例外情况记录下来的（例如 Superposition 的显存放不下、Edge 的版本或模式不满足）。驱动或证据本身有问题时仍判 `fail`，不会降成 `info`。
- 证据不足时判 `fail` 并写出缺哪一项：没有 `Interface=` 行、没有 `ACCEPT` 行、没有等级行、没有运行时接受行、没有 `panfrost screen ok` 行、`CreateDevice: REJECT`、程序输出失败行。
- 每条原因都写出对象与取值：日志行的原文前缀、等级、退出码、行数、错误码、秒数。同一原因不重复打印。

## 脚本

`tools/board/d11-apps.ps1` 的三个命令（用法详见脚本头注释）：

- `prepare [名字]`：按"安装与准备"一节的表执行，可只运行一项。
- `run <名字> [-Arch x86|x64] [-Adapter <n>] [-Trace] [-NoFl11Env] [-TimeoutSec <n>] [-Reserved]`：脚本程序表中 `Reserve = $true` 的程序只在加 `-Reserved` 时运行；不加时 `run` 写三行拒绝说明（程序名、画面表与防闪烁规则文档的位置、放行写法）并以退出码 1 结束，不启动程序。`-Reserved` 是脚本的门：五个 Unigine 程序在脚本中仍是 `Reserve = $true`，测试者确认不会频闪，不单独预约，`run` 直接加 `-Reserved`。三个持续运动的 DXUT11 示例按"可见画面"一节约好时间之后才加 `-Reserved`。在会话 1 经一次性计划任务运行（做法与 `tools/run-stage2-t4b.ps1` 的会话 1 步骤相同：Principal 是当前控制台登录用户、`LogonType Interactive`，cmd 行上先 `set` 环境变量再启动程序，退出码经延迟展开写进输出文件）。到时限结束进程（先 `Stop-ScheduledTask`，仍在时 `Stop-Process`）；DXUT11 与控制台示例另有 CPU 看门狗：进程的 CPU 时间连续 30 秒不前进即结束进程。Unigine 不判 `stalled`。
- `list`：打印程序名、架构、脚本的 `reserve` 列、时限、`AutoExit` 与画面摘要。`reserve` 列取自 `Reserve`，表示 `run` 要不要加 `-Reserved`；五个 Unigine 程序打印 `reserve yes`，对应程序清单中的"不要（`run` 仍要加 `-Reserved`）"。

`run` 收集的证据（全文存 `C:\rock5t\tmp\d3d11apps\<名字>-<时刻>\`）：

| 证据 | 来源 |
|---|---|
| 退出码、结束方式（到时被结束；DXUT11 与控制台示例另有 CPU 时间连续 30 秒不前进被结束） | 程序输出文件里的 `APP_EXIT_<n>` 行与脚本的结束记录 |
| 程序输出 | cmd 把程序 stdout/stderr 重定向到 `app-out.txt`，末尾追加 `APP_EXIT_<n>`；脚本按行流式读（`Read-AppOutput`），只留行数、首尾各若干行、退出码与失败行的行数 |
| 用户态驱动日志里本进程的段落 | `C:\rock5t\tmp\d3d10umd-<pid>.log`（按段落头的进程名与起始 tick 取，整份复制进输出目录）；重点行是适配器打开行、`Interface=` 行、等级行与运行时接受行 |
| 崩溃事件 | 应用程序事件日志 1000（Application Error）与 1001（Windows Error Reporting），按进程名过滤 |
| 内核日志错误行 | `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` 运行期间新增的段落（按字节偏移取，运行期间轮转时把 `.log.1` 的尾部与新文件拼起来），摘超时恢复与页错误行 |

内核日志的轮转按以下判据识别，任一命中即视为运行期间轮转了：

- 运行后的文件比运行前短：轮转把旧文件改名成 `.log.1`，新文件重新开始写。
- 运行前后文件开头的至多 256 字节不同：驱动只在末尾追加，轮转后新文件以新的轮转记号开头。
- 运行前日志为空、运行后文件以轮转记号 `--- rk3588gpu: log rotated, previous ` 开头：此时 `.log.1` 就是本次运行的前半段，整份取用。

文件第一行是轮转记号、但那是本次运行之前的轮转留下的（日志跨开机追加，记号一直留在第一行）时，运行前后开头相同且运行后更长，不判轮转，按普通追加取运行前长度之后的新增行。当只看第一行是不是记号时，整份文件都会被当成本次运行的段落：开发板实测一次 SimpleSample11 的段落取了 484962 行（按偏移只有 18426 行），其中包含运行前重启 GPU 设备时写的计数行，x64、x86 各 6 个示例因此误判 `fail`。

判定与准备规则写成函数，判定部分只吃文本：`Get-D3d11AppVerdict`（主判定）、`Read-AppOutput`（按行流式读程序输出，取行数、首尾若干行、退出码与失败行的行数和第一个错误码）、`Get-UmdSectionLines`（取本进程日志段落）、`Get-D3d11PipelineLevel`（取等级行）、`Get-AppCrashEventLines`（取崩溃事件行）、`Select-KernelFaultLines`（在公共库 `tools\lib\kernel-faults.ps1` 里，取内核错误行）、`Get-KernelLogSegment`（按字节偏移取运行期间的内核日志，轮转时拼接）、`Get-StallDecision`（CPU 时间连续多少秒不前进判停止响应）、`Get-D3d11AppCatalog`（程序清单数据）、`Get-DxsdkSampleDirs`（要解出的示例目录）、`Get-Dxsdk11MovePairs`（解出物到目标布局的移动对）、`Get-D11PrepSourcePath`（下载件的位置）、`Get-RunCmdString`（会话 1 的 cmd 行）、`Get-Dxut11AppArgs` 与 `Get-D3d11AppArgs`（按程序给运行参数）、`Copy-DxsdkX86Runtime`（把 x86 运行库拷进 `Bin\x86`）、`Get-MsiWatchDecision`（MSI 安装何时结束）、`Get-ReservationDecision`（要预约的程序是否放行）、`Get-ExitCodeNote`（退出码的含义）、`Format-AppCrashEvent`（崩溃事件的一行摘要）、`Get-Vc10RuntimeSpec` 与 `Get-HiddenCabOrder`（从 `DXSDK_Jun10.exe` 取 VC++ 2010 运行库的成员名与 cab 顺序）、`Get-DxutRuntimeMissing`（示例缺的运行库）、`Get-DxsdkSharedFileCopies`（示例共用文件的拷贝对）、`Get-UnigineExeCandidates` 与 `Get-ShortcutAppRoot`（Unigine 主程序的候选位置）。

离线校验用 AST 取出这些纯函数，按本文记录的日志行格式构造输入，覆盖通过、崩溃、超时、挂住、没走 D3D11 入口、等级不是 11_0/11_1、建设备失败、控制台程序的输出失败与 Unigine 的到时判失败形态，另加清单、参数、解包移动对、cmd 行、日志段落、内核日志轮转、MSI 看门狗、预约拦截、退出码注记、崩溃事件摘要、运行库检查与 Unigine 主程序的候选位置。开发板原文的回放：内核日志开头的轮转记号行、`ddi counts` 计数行、`APP_EXIT_8`、1000 号事件的属性、`7z l -t# -slt` 的列表。输入里的开发板实测行取自本文与 [D3D9 实际程序](../../../d3d9/testing/apps/testing.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 未上板 | — | 单测 123 条全过；`list` 打印 20 项；开发板验证未执行，判据在开发板上执行 |
| 2026-11-08 | 30.0.1108.623 | x64 的 5 个示例建成设备、出画面；x86 全部 `adapter not opened through the D3D11 entry`，原因是开发板缺 VC++ 2010 运行库；Unigine 的准备步骤失败。不通过 |
| 2026-11-08 | —（未上板） | 脚本改为从 `DXSDK_Jun10.exe` 取 VC++ 2010 运行库、补 `AdaptiveTessellation.hlsl`、修正内核日志轮转与计数行的误判、加 `-Reserved`、按安装包查明 Unigine 三项的主程序与参数后，单测 164 条全过 |
| 2026-11-08 | 30.0.1108.1025 | 14 个示例 × x64、x86：12 个示例两个架构都 `RESULT pass`，内核日志 E 行 0。SubD11 两个架构崩溃，出错模块 `rk3588gpu_umd_x64.dll`（x86 为 `rk3588gpu_umd_x86.dll`），异常码 `c0000409`；DetailTessellation11 两个架构 `exit=8 (DXUT: the device-created callback failed, usually a shader or resource creation)`。Unigine 五项未判读 |
| 2026-11-08 | 30.0.1108.1257 | 14 个示例 × x64、x86 共 28 次全部 `RESULT pass`，含 SubD11 与 DetailTessellation11；内核 E 行 0、被拒的 Present 0。黑窗修复生效 |
| 2026-11-08 | 30.0.1108.1257 | Unigine 五项都用满时限被结束（无自动退出参数），用户态失败行 0、内核 E 行 0、超时恢复与页错误 0、被拒的 Present 0；第 200 秒截图都是完整 3D 场景，按截图判通过 |
| 2026-11-08 | 30.0.1108.1702 | 通过。`unigine-tropics` 的 D3D11 模式运行 251 秒，第 60、120、200 秒截图上沙滩没有同心纹，船与棕榈树的阴影都在；内核 E 行 0，超时恢复与页错误 0。同一包上三个架构 `fl11probe -lod` 都是 `RESULT pass=5 fail=0 skip=0`（`depth_bias` 含 Tropics 用的 125 与 2.437707） |
| 2026-11-10 | 30.0.1110.148 | Edge 157.0.4341.42 的 WebGPU 兼容模式不通过：`WEBGPU-COMPAT RESULT fail adapter=none … reason=requestAdapter returned null`，Edge 日志两次 `No available adapters.`；GPU 进程正常（合成用的 D3D11 设备建成）。开启 `--enable-unsafe-webgpu` 与 `--use-webgpu-adapter=d3d11` 的用例未运行 |
| 2026-11-10 | 30.0.1110.316 | 不通过。Edge 157.0.4341.42 加 `--enable-unsafe-webgpu` 时只取到 `google/swiftshader` 适配器（三角形画出）；再加 `--use-webgpu-adapter=d3d11` 时，D3D11 适配器在 `ID3D11Device::CreateBuffer` 失败 |
| 2026-11-10 | 30.0.1110.1336 | 不通过。Edge 157.0.4341.42，参数 `--enable-unsafe-webgpu --use-webgpu-adapter=d3d11 --disable-gpu-sandbox`；GPU 进程的用户态驱动日志 `CreateResource11 #1: mappable default resource rejected: Usage=0 BindFlags=0x100 MiscFlags=0x20 MapFlags=0x3 dim=1 samples=1 …: MiscFlags cannot be used with CPU access on a default buffer`；页面 `WEBGPU-COMPAT RESULT fail adapter=none …` |
| 2026-11-10 | 30.0.1110.1831 | 通过。Edge 157.0.4341.42，参数 `--enable-unsafe-webgpu --use-webgpu-adapter=d3d11 --disable-gpu-sandbox`；页面 `WEBGPU-COMPAT RESULT pass adapter=none mode=core (featureLevel=compatibility) triangle=center(89,166,255)`；GPU 进程日志 `mappable default resource rejected` 0 行；内核日志 E 0。同一包上 `fl11probe -opt -only opt_map_buf -fl 11_1` 三个架构都是 `RESULT pass=3 fail=0 skip=0`。不带参数的缺省启动在本包上未运行 |
