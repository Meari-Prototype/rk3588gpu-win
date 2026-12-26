# 实际程序的测试

D3D9 实际程序在开发板上的验证：程序清单、安装、运行方式、画面说明、判据与验证记录。程序分四类：DirectX SDK（June 2010）编好的 32 个 DXUT 示例中选出的一组、Unigine 引擎的两个 D3D9 基准、真实游戏 TrackMania Nations Forever、WPF 应用 ILSpy。上板脚本 `tools/board/d9-apps.ps1` 按安装（prepare）、运行（run）、适配器查询（adapter）、列表（list）四个命令组织这些程序，判定均写成纯函数。回归三步与职责划分见[回归与实际程序](README.md)。

- 文档号：`D9-TEST-APPS`。

## 程序清单

名字是 `d9-apps.ps1` 的 `run` 与 `list` 用的标识。下载件在 `tools-dl\d3d9-apps\`，SHA256 校验和在同目录 `SHA256SUMS`。

| 名字 | 程序 | 架构 | 运行形态 | 要不要 `-Reserved` | 呈现下限 |
|---|---|---|---|---|---|
| `dxut-BasicHLSL` | DirectX SDK 示例 BasicHLSL | x86、x64 | 渲染满 900 帧后自动退出 | 不要 | 10 |
| `dxut-AntiAlias` | DirectX SDK 示例 AntiAlias | x86、x64 | 同上 | 不要 | 10 |
| `dxut-HDRPipeline` | DirectX SDK 示例 HDRPipeline | x86、x64 | 同上 | 不要 | 10 |
| `dxut-HDRLighting` | DirectX SDK 示例 HDRLighting | x86、x64 | 同上 | 不要 | 10 |
| `dxut-Instancing` | DirectX SDK 示例 Instancing | x86、x64 | 同上 | 不要 | 10 |
| `dxut-ShadowMap` | DirectX SDK 示例 ShadowMap | x86、x64 | 同上 | 不要 | 10 |
| `dxut-ParallaxOcclusionMapping` | DirectX SDK 示例 ParallaxOcclusionMapping | x86、x64 | 同上 | 不要 | 10 |
| `dxut-SkinnedMesh` | DirectX SDK 示例 SkinnedMesh | x86、x64 | 同上 | 不要 | 10 |
| `dxut-PostProcess` | DirectX SDK 示例 PostProcess | x86、x64 | 同上 | 不要 | 10 |
| `dxut-Text3D` | DirectX SDK 示例 Text3D | x86、x64 | 同上 | 不要 | 10 |
| `dxut-CustomUI` | DirectX SDK 示例 CustomUI | x86、x64 | 同上 | 不要 | 10 |
| `unigine-tropics` | Unigine Tropics 1.3 基准 | x86 | 运行 600 秒后结束进程 | 要加（`run` 拦截） | 10 |
| `unigine-sanctuary` | Unigine Sanctuary 2.3 基准 | x86 | 运行 600 秒后结束进程 | 要加（`run` 拦截） | 10 |
| `trackmania` | TrackMania Nations Forever | x86 | 运行 600 秒，期间按"TrackMania 的手工步骤"操作 | 要加（`run` 拦截） | 10 |
| `ilspy-arm64` | ILSpy（ARM64 二进制版） | ARM64 | 运行 60 秒后结束进程 | 不要 | 1 |
| `ilspy-x64` | ILSpy（自带运行时的 x64 版） | x64 | 运行 60 秒后结束进程 | 不要 | 1 |

- DXUT 示例的 x86 与 x64 用同一组，`run` 加 `-Arch x86` 或 `-Arch x64` 选架构；其余程序架构固定。开发板是 ARM64，x86 与 x64 的程序都经系统的模拟层运行。
- Unigine 两个基准与 TrackMania 仍由 `run` 拦截：不带 `-Reserved` 时拒绝运行，退出码非 0，输出写明程序名与防闪烁规则文档（`docs/testing/display-safety.md`）的位置。已确认这三个程序不会频闪，不必单独安排人在场。
- 呈现下限只对 until-kill 程序判（判据 3a）：达到算够，低于判 `few-presents`。DXUT 示例按自动退出判，不用这一列。两个 ILSpy 取 1 的原因见"画面说明"一节。
- 源码包里 `DXSDK\Samples\C++\Direct3D\Bin\x86\` 与 `x64\` 各有 32 个编好的示例 exe，两架构同名（下载件的解包统计）。选出的 11 个覆盖的功能面见"画面说明"一节。
- prepare 阶段另有三个只有安装步骤的名字：`dxsdk-samples`（解出示例与资源）、`dxsdk-redist`（D3DX9 运行库）、`dotnet10-runtime`（ARM64 版 ILSpy 的前置运行时），不在 `run` 与 `list` 里。
- 本文 `[参考: <下载件> 包内 <成员>]` 指下载件里的文件成员，行号与字符串按解出的包内文件核对（解出物放在临时目录，不随仓库保存）。这些行号是按示例源码里对应函数的内容定位的，没有逐行复核；行号对不上时以函数名与那一行的内容为准。

## 安装与准备

`prepare` 从 `C:\rock5t\apps\d3d9\` 下预先放好的文件安装或解包，已装的跳过；每项输出一行 `PREP <名字> ok|skip|fail <原因>`。下载件按 `tools-dl\d3d9-apps\` 的子目录名放：

```
C:\rock5t\apps\d3d9\
    dxsdk-jun10\DXSDK_Jun10.exe
    unigine-tropics\Unigine_Tropics-1.3.msi
    unigine-sanctuary\Unigine_Sanctuary-2.3.msi
    tmnf\tmnationsforever_setup.exe
    ilspy10\ILSpy_binaries_10.0.0.8330-arm64.zip
    ilspy10\ILSpy_selfcontained_10.0.0.8330-x64.zip
    dotnet10-desktop\windowsdesktop-runtime-10.0.14-win-arm64.exe
```

| 项 | 做法 | 跳过条件 |
|---|---|---|
| `dxsdk-samples` | 板上有 7-Zip 时，从 `DXSDK_Jun10.exe` 解出 `Samples\C++\Direct3D\Bin\`、`Samples\Media\`、`Redist\`、`Samples\C++\Direct3D\HDRCubeMap\room.x`（单个文件，ShadowMap 缺的共享素材，缘由见下）与 11 个示例的目录 `Samples\C++\Direct3D\<示例>\`，移到 `C:\rock5t\apps\d3d9\dxsdk\`（`Bin\x86`、`Bin\x64`、`Media`（含 `Media\room.x`）、`Redist`，示例目录为 `dxsdk\<示例>\`）；没有 7-Zip 时失败，要在电脑上解出后按同一布局复制上去 | `dxsdk\Bin\x86`、`Bin\x64`、`Media`（含 `Media\room.x`）与 11 个示例目录都在 |
| `dxsdk-redist` | 先把 `SysWOW64\msvcr100.dll`、`SysWOW64\msvcp100.dll` 拷到 `dxsdk\Bin\x86\`（x86 示例的运行库，下载件里没有；源缺失时只注记），再运行 `dxsdk\Redist\DXSETUP.exe /silent`（DXSETUP 二进制含 `/silent` 开关字符串 [参考: DXSDK_Jun10.exe 包内 Redist/DXSETUP.exe]） | `System32\d3dx9_43.dll`（ARM64 上是 ARM64X 映像，原生与 x64 共用）与 `SysWOW64\d3dx9_43.dll`（x86 份）都在 |
| `unigine-tropics` | `msiexec /i <msi> INSTALLDIR=C:\rock5t\apps\d3d9\install\unigine-tropics /qn /norestart`，不等待 `msiexec` 自己退出：主程序到位且目标目录的文件数连续 5 次（约 10 秒）不变时结束 `alredist.exe` 与 `msiexec` 并停止 `msiserver`；到 900 秒仍未稳定也这样结束。退出码 0 与 3010 都算装好 | 安装目录里已有 `Tropics.exe` |
| `unigine-sanctuary` | 同上，装到 `install\unigine-sanctuary` | 安装目录里已有 `Sanctuary.exe` |
| `tmnf` | `tmnationsforever_setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART`，装完在已知路径找 `TmForever.exe`（`C:\Program Files (x86)\TmNationsForever\` 等三处）；找不到时记 fail 并说明 | 已知路径里已有 `TmForever.exe` |
| `ilspy-arm64` | `Expand-Archive` 解到 `install\ilspy-arm64\` | 目标已有 `ILSpy.exe` |
| `ilspy-x64` | 同上，解到 `install\ilspy-x64\` | 目标已有 `ILSpy.exe` |
| `dotnet10-runtime` | `windowsdesktop-runtime-10.0.14-win-arm64.exe /install /quiet /norestart`（退出码 0、3010、1638 都算成功） | `dotnet --list-runtimes` 已列出 `Microsoft.WindowsDesktop.App 10.x` |

前置 DLL 与示例文件：

- D3DX9 运行库（DXUT 示例要的 `d3dx9_43.dll`）由 `dxsdk-redist` 一项装。Unigine 的安装包自带 `d3dx9_42.dll` 与 `msvcr90.dll`，不依赖 DXSETUP。
- VC++ 2010 运行库（DXUT 示例链接的 `MSVCR100.dll` 与 `MSVCP100.dll`）不在下载件里。`dxsdk-redist` 每次把 `SysWOW64` 里的 x86 两份拷到 `dxsdk\Bin\x86\`（板上 x86 示例缺这两份，开发板实测），源缺失时在该行的原因里注记；`System32` 的 x64 份仍只注记。
- 示例的 `.fx` 在 `Samples\C++\Direct3D\<示例>\` 下，`dxsdk-samples` 把 11 个示例目录解到 `dxsdk\<示例>\`。只解 `Bin`、`Media`、`Redist` 时示例以退出码 4（找不到媒体文件）退出（开发板实测）。
- `ShadowMap` 缺的一件共享素材是 `room.x`：它的 14 个对象网格写在 shadowmap.cpp 的 `g_aszMeshFile` 表里，加载在建设备回调 OnCreateDevice 的网格循环里（[参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D/ShadowMap/shadowmap.cpp:23-41、514-522]），首项 `room.x` 在下载件里不在 ShadowMap 目录（那里只有 `ring.x`、`spotlight.x` 与 `.fx`），也不在 `Samples\Media` 的任何一层——`Media` 根没有散文件（下载件的解包统计：`Samples\Media\` 下 42 个子目录、0 个根级文件），`room.x` 只在 `Samples\C++\Direct3D\HDRCubeMap\`（兄弟示例目录）与 `Samples\Media\ChairScene\` 下。DXUT 的媒体查找（次序见"运行方式"）到不了这两处：典型目录只查 exe 目录及其上两级与 exe 同名目录，逐级向上只查原路径与 `media\` 前缀 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:219-303]。因此 `dxsdk-samples` 把 `HDRCubeMap\room.x` 解出移到 `dxsdk\Media\room.x`：从 exe 目录 `dxsdk\Bin\<架构>\` 逐级向上的 `media\room.x` 在 `dxsdk\Media` 命中；它内嵌的纹理路径 `misc\env2.bmp`、`misc\ground2.bmp`、`misc\seafloor.bmp`（room.x 的 Material 节）按 mesh 所在目录解析（`CDXUTXFileMesh::CreateMaterials` 先试 mesh 所在目录 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmesh.cpp:2179-2187]），落进已解出的 `Media\misc\`。其余 10 个示例引用的媒体逐项与解出清单核对过：各自目录内的（`AntiAlias` 的 `checker.tga` 等五个文件、`PostProcess` 的 `alley_skybox.x` 与 `PP_*.fx`、`HDRPipeline` 的 `Shader Code\`、`ParallaxOcclusionMapping` 的 `Media\`）与共享 `Media` 子目录里的（`tiny\`、`misc\`、`UI\`、`dwarf\`、`Light Probes\`）都能被上面的查找命中，没有第二个缺口。按裸名找不到的纹理不拦运行：网格仍然加载、只是没有纹理（`CreateMaterials` 跳过 [参考: 同上 SDKmesh.cpp:2188-2190]，`SkinnedMesh` 的 `Tiny_skin.dds` 就是这样，tiny.x 内嵌的是裸名，`Media\Tiny\` 里的它在逐级向上与 `media\` 前缀里都够不到）。

## 运行方式

### DirectX SDK 示例（DXUT）

每个示例的命令行模板（`d9-apps.ps1` 生成）：

```
<dxsdk>\Bin\<架构>\<示例>.exe -windowed -forcehal -forcevsync:0 -width:640 -height:480 -quitafterframe:900 -noerrormsgboxes -adapter:<n>
```

命令行由 DXUT 框架解析：入口 `DXUTParseCommandLine` 用 `CommandLineToArgvW` 拆开后逐个处理 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:837]。各参数的含义与出处：

| 参数 | 作用 | 出处 |
|---|---|---|
| `-windowed` | 窗口模式 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:877] |
| `-fullscreen` | 全屏模式（不用） | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:893] |
| `-forcehal` | 强制 HAL 设备（不用软件设备） | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:899] |
| `-forcevsync:<n>` | 垂直同步开关 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:935] |
| `-width:<n>` `-height:<n>` | 窗口宽高 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:945] |
| `-quitafterframe:<n>` | 渲染满 n 帧后自动退出 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:998] |
| `-noerrormsgboxes` | 出错不弹对话框，只写调试输出 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:1008] |
| `-adapter:<n>` | 指定 D3D9 适配器序号 | [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:867] |

- 带值的参数必须写成冒号形式（`-width:640`），不能写成空格分隔（`-width 640`）：参数名匹配函数只接受参数名后紧跟冒号或串尾 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:1051]，取值函数只读冒号后面的内容 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:1073]。
- 不认识的参数只输出一条调试文本，不弹对话框 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:1040]。构建出的 exe 内含这套参数串（对 `Bin\x86\EmptyProject.exe` 的字符串检查），命令行解析在全部 32 个示例里可用。
- 适配器序号：脚本不给 `-Adapter` 时先在会话 1 里查询 D3D9 的适配器标识（`IDirect3D9::GetAdapterIdentifier`），再按[d3d9probe](../d3d9probe/README.md) 的 `pick_adapter` 规则选：驱动名含 `rk3588gpu_umd` 的第一个，没有时取厂商号不是 `0x1414`（微软的软件适配器）的第一个，都没有才用 0 号。查询要在运行示例的会话 1 里做：ssh 所在的会话 0 里 D3D9 运行时返回 `D3DERR_NOTAVAILABLE`（`0x8876086a`，开发板实测 `d3d9probe` 在会话 0 输出 `session=0` 与 `TEST runtime FAIL hr=0x8876086a`），在会话 0 里查不到任何适配器。因此 `run` 先经一次性计划任务在会话 1 里运行本脚本的 `adapter` 命令（Principal 与运行示例的相同），读它输出的 `adapter <序号> reason=<原因> adapters=<清单>` 行取序号，查询的全文存进输出目录的 `adapter-s1.txt`；查询没有输出这一行时回退 0 号，原因写 `session1-query-failed`，并把查询输出里的错误行（查询任务注册或运行出错时写的，此时 adapter-s1.txt 未必存在）原样打进 run 输出。适配器在清单里的次序随每次查询的 `adapters=` 行记录：d3d9probe 记录过 0 号是 `d3d10warp.dll`（厂商 `0x1414`）、1 号是本驱动 `rk3588gpu_umd.dll`（厂商 `0x50434b52`）[参考: docs/d3d9/testing/d3d9probe/README.md:35-36]；开发板实测：DXUT 示例以 `-adapter:0` 运行时，各示例的用户态驱动日志里都有本驱动的 `OpenAdapter: ACCEPT` 行与 `panfrost screen ok` 行。两组取值说明适配器的次序会变，选序号不写死，按当次查询到的驱动名选。另有调试运行 `-adapter:1` 退出码 6（没有建成 HAL 设备），同一次 `-adapter:0` 退出码 4 且 UMD 日志有 `panfrost screen ok`（开发板实测）。`-Adapter <n>` 给 0 以上时照用，不查询。
- 自动退出：`-quitafterframe:900` 渲染满 900 帧后 DXUT 自动退出进程；关垂直同步后，x64 示例的 900 帧在 19～47 秒之间结束（`Text3D` x64 19 秒、`AntiAlias` x64 47 秒，开发板实测）。x86 示例经系统的模拟层运行，同一示例的提交速率只有 x64 的约 1/12（`Text3D`：x64 869 行、x86 74 行内核日志每秒，开发板实测），900 帧要 200 秒以上。因此多数示例的时限取 300 秒（`HDRLighting`、`HDRPipeline` 见下表的 600 秒）：x64 组按已测的 19～47 秒留余量，x86 组按同一示例的 12 倍提交速率推出 200 秒以上。这条推算只对 `Text3D` 实测过（同一示例两个架构都有读数），其余示例没有成对的读数。`HDRLighting` 两个架构、`HDRPipeline` x86、`SkinnedMesh` x64、`PostProcess` x86、`Text3D` x86、`CustomUI` x64 在 120 秒内都没渲染满 900 帧（开发板实测），到时被结束判失败。时限逐项写在 `d9-apps.ps1` 的程序清单里（`list` 打印它），取值与依据：

| 程序 | 时限 | 依据 |
|---|---|---|
| 9 个 DXUT 示例（`HDRLighting`、`HDRPipeline` 除外） | 300 秒 | x64 上 900 帧在 19～47 秒结束；x86 组按同一示例的 12 倍提交速率推出 200 秒以上（`Text3D` 两个架构成对实测，见上一条）。x86 组每个示例按约 230 秒计，9 个约 35 分钟；示例自动退出就提前结束，只有在示例确实慢时才用满 |
| `HDRLighting`、`HDRPipeline` | 600 秒 | 900 帧实测（开发板，不开逐调用日志）：`HDRLighting` x64 210 秒、x86 211 秒；`HDRPipeline` x64 264 秒、x86 283 秒。600 秒是实测最大值的约 2 倍 |
| `unigine-tropics`、`unigine-sanctuary` | 600 秒 | 到时限结束进程，含世界加载；查不到自动退出参数。180 秒时两张截图（启动后约 90 秒与 140 秒）都是全黑，分不清世界没加载完还是没画出来，没有实测的加载时间可依（开发板实测）。按整行参数运行时，Sanctuary 在 600 秒内画出 3D 场景，约 14 帧每秒（开发板实测）；Tropics 的加载时间没有读数 |
| `trackmania` | 600 秒 | 时限内要完成手工建档与进赛道的操作。取证运行（`-Trace`、`-WinListAtSec`）用 `-TimeoutSec 240`：游戏在启动后 20～25 秒内以退出码 0 退出、只呈现 1 帧（开发板实测），240 秒覆盖退出与窗口采样 |
| `ilspy-arm64`、`ilspy-x64` | 60 秒 | 界面静止，60 秒足够看到程序集树 |

- 时限按程序取值，不共用一个数：DXUT 示例的问题在渲染 900 帧的速率上，其余程序的问题是"运行到时限"，两者的取值理由不同。`-TimeoutSec <n>` 仍可临时覆盖单个程序。
- `HDRLighting` 与 `HDRPipeline` 一帧里同一个顶点着色器按顶点声明在 `POSITIONT` 与 `POSITION` 两种翻译键之间交替 11 次。前端为每个顶点着色器保留四个翻译变体，交替时不重建 CSO，见[翻译出口](../../shaders/translate/design.md)的"顶点着色器的变体槽"；panfrost 每建一次顶点着色器 CSO 就编主变体与给几何着色器用的软件变体两份程序，`software variant … compiled` 一行的编号即新建顶点着色器 CSO 的个数。这一行写在程序的标准输出里（`MESA: info:`），不在用户态驱动日志里；开发板实测打开计时运行 `HDRLighting` 约 35 秒，编号到 `#1472`。这些新建的主要来源不是四槽之外的重翻，而是后勤绘制每笔生成的 POSITIONT 辅助顶点着色器；现在按状态键缓存在设备上（见[翻译出口](../../shaders/translate/design.md)的"POSITIONT 辅助顶点着色器的缓存"），同一组键再次出现时命中、不再生成。两个示例仍慢，900 帧用时见上表（同板 `BasicHLSL` 为 34 秒）。帧时间按批次增长：开发板实测每帧约 33 个批次，相邻两次提交相隔约 7.8 ms，提交到 GPU 完成约 0.3 ms，两次提交之间内核没有活动、进程 CPU 时间约 94% 是用户态；有 23 次绘制的批次与只有 1 次绘制的批次相隔一样长。批次自己的各段（取批、建批、提交、等待、回收）合计约 0.5 ms，换帧缓冲那一次的 6.3～7.3 ms 落在两次帧缓冲绑定之间，即前端与运行时的工作，其中着色器 CSO 的建立与编译是候选；用"绘制计时"一节的 `front_us` 与 `cso_us` 确认某一版构建上的分配。判据是 x64 与 x86 的 900 帧各不超过 120 秒。
- `HDRPipeline` 启动时与 `HDRLighting` 运行中，用户态日志曾有 `DDI UnlockAsync returned hr=0x80070057 … reason=entry-failed`（`HDRPipeline` 8～15 次，`HDRLighting` 4～7 次，开发板实测）；原因是同一子资源的嵌套 notify-only 锁只记了一层，第二次解锁找不到活动映射，见[Lock 与上传的设计](../../resources/lock/design.md#待完成的-notifyonly-子资源)。现在每次锁入队一层、每次解锁取走一层，最后一层才上传；判据是这两个示例不再写这一行。示例仍运行满 900 帧、退出码 0。
- 时限按不开逐调用日志的读数定。逐调用日志缺省不开（加 `-Trace` 才设上，见"脚本"一节）：同一个 AntiAlias、同一组参数，打开日志时 300 秒未运行完被结束，关闭时两个架构 57 秒退出（开发板实测）。打开日志的运行用于采集逐调用日志，其用时与结论不和时限表的取值比较。
- 真慢还是挂住，先看运行期间内核日志里有没有提交在走。开发板实测的 7 个到时运行里 6 个有提交：`HDRLighting` x64 122181 行／131 秒、x86 116403 行／128 秒，`SkinnedMesh` x64 7684 行／129 秒，`PostProcess` x86 11707 行／129 秒，`CustomUI` x64 22757 行／130 秒，`Text3D` x86 9500 行／129 秒——这些是"在画、只是没满 900 帧"的正向证据。第 7 个 `HDRPipeline` x86 取到 0 行，原因在读数不可用而不是没有提交：内核日志写满 64 MiB 会轮转成 `.log.1`（开发板实测：一次运行的起点是第 532701 行，其后的运行起点是第 43029 行），运行窗口跨过轮转时段落被清零。
- 按行号截段在轮转后取到 0 行：运行后的文件是新文件，行数少于运行前的起点。`unigine-sanctuary` 那次起点是第 280178 行、结论是 `kmd: segment 0 lines`，就是这一形态（开发板实测）。`run` 按字节偏移取段落（`Get-KernelLogSegment`）：运行前的文件长度作起点，只有运行期间真的轮转了才按轮转拼接——判据是运行后的文件比运行前短，或运行前后文件开头的字节不同（各取至多 256 字节比较），两条有一条才算；判为轮转时把 `rk3588gpu-kernel.log.1` 的尾部（本次运行在轮转前写的行）与新文件拼起来，`.log.1` 对不上运行前的日志（运行期间轮转两次）时写明前半段取不到。文件第一行是轮转记号但那是一次更早的轮转留下的（日志跨开机追加：一次轮转出的记号此后一直留在文件第一行，开发板实测）时，运行前后开头相同且运行后更长，按普通追加取运行前长度之后的新增行。轮转窗口里的行数仍要按拼接后的段落读，不能只看新文件。
- 判轮转的教训：包 30.0.1107.1908 上判轮转只看文件开头是不是记号，文件开头的记号是上一次开机的一次轮转留下的，其后五项读数把它当成运行期间的轮转，段落取了整份文件（24 万～37 万行），其中 5 行超时恢复行来自上一次开机，三项因此误判 `fail`；另按字节偏移截同一段时 E 行为 0（开发板实测）。按上面的判据改写后，旧记号不再算运行期间的轮转。进程是否在时限内自己退出分不开真慢与挂住（两者都不会自己退出），它只能排除"程序根本没在画"。
- `ShadowMap` 的四处设备接受条件：示例的设备接受回调逐条查 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/Direct3D/ShadowMap/shadowmap.cpp:362-389]——后缓冲格式的像素着色器后混合查询（`D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING` 配 `D3DRTYPE_TEXTURE`）、像素着色器 2.0 以上（本驱动报 3.0）、`D3DFMT_R32F` 立方体纹理能当渲染目标、`D3DFMT_A8R8G8B8` 立方体纹理能当渲染目标。四条全过才有可用设备；一条不过时 `DXUTFindValidDeviceSettings` 回 `DXUTERR_NOCOMPATIBLEDEVICES`，示例以退出码 3 退出、不建任何设备、驱动日志里没有 `panfrost screen ok` 行 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:2010-2015、5166-5169]。后两条由格式表回答，裁剪规则见[能力与格式表](../../loading/caps/README.md)。上面的两处包内文件行号按函数内容定位，没有逐行复核（见本文开头的说明）。
- 示例从哪里找 `Media`：入口 `DXUTFindDXSDKMediaFileCch` [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:219]。次序是：在一组典型目录（当前目录、上级两级、exe 目录及其上两级、exe 目录上两级下的 exe 同名目录）找文件原名 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:303]；同样的目录里再找 `media\<文件名>` [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:264]；这两轮典型目录查找各自在末尾检查 `DXUTSetMediaSearchPath` 设置的附加目录 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:362-369]；之后才从当前目录与 exe 目录逐级向上找文件原名与 `media\<文件名>` [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Optional/SDKmisc.cpp:289]。板上的布局 `dxsdk\Bin\<架构>\` 加 `dxsdk\Media\` 下，从 exe 目录逐级向上的 `media\<文件名>` 查找在第三级命中 `dxsdk\Media\<文件名>`（路径大小写不敏感）。示例自己目录里的文件走典型目录的 exe 同名目录一步（`%EXE_DIR%\..\..\<exe 名>\<文件名>` 与再加 `media\` 的形态，`AntiAlias` 自己的 `Media\` 子目录靠后者命中）。
- 编好的示例还需要 `d3dx9_43.dll`、`MSVCR100.dll` 与 `MSVCP100.dll`（对 `Bin\x86\BasicHLSL.exe` 的导入表检查），见"安装与准备"。

### 绘制计时

`RK_UMD_D3D9_TIMING=1` 打开 D3D9 前端的绘制计时（缺省关闭）。用 `run` 的 `-Env` 设：

```
pwsh -NoProfile -File tools\board\d9-apps.ps1 run dxut-HDRLighting -Arch x64 -Env RK_UMD_D3D9_TIMING=1 -TimeoutSec 30
```

每次绘制写一行，每次 `pipe->flush` 写一行，都在本进程的用户态驱动日志段落里：

```
d3d9 timing: draw fb=<宽>x<高> fb_us=<n> prep_us=<n> draw_us=<n>
d3d9 timing: flush label=<标签> flags=<标志> us=<n>
```

- `fb_us`：从 `D3D9DrawDiffuse` 入口到 `set_framebuffer_state` 返回的微秒数。它含本前端在绑定之前的全部工作（着色器状态更新与重翻、常量、顶点元素、顶点缓冲与上传）与绑定本体，不只是绑定。
- `prep_us`：其余绘制准备（状态键与状态对象、常量、采样器与视图、顶点元素与顶点缓冲、绑定）的微秒数。
- `draw_us`：`draw_vbo` 的微秒数；panfrost 的建批、发描述符与提交都在里面。
- `flush` 行的 `us`：这次 `pipe->flush` 的微秒数（交帧前 flush、`Flush1` 等）。

同一个开关还写新建着色器对象的关键行：每建一个 CSO 写一行，前 64 次都写、之后每 256 次写一次（限频计数跨阶段共用）。行里带阶段、对象、触发原因与新旧两个键，上板按 `reason` 分类计数：

```
d3d9 shader new #<序号>: stage=<VS|PS|GS> object=<指针> reason=<原因> key=<新键> old_key=<旧键或 none>
```

- `reason`：`vs-create`（建顶点着色器时的首次翻译）、`vs-key-change`（绘制前顶点着色器键变化且四槽未命中）、`ps-create`、`ps-key-change`（绘制前像素着色器键变化且四槽未命中）、`aux-cache-miss`（POSITIONT 辅助顶点着色器未命中设备上的 32 槽缓存）、`point-gs`（点精灵的几何着色器）。
- `key` / `old_key`：顶点着色器是翻译键（十六进制）；像素着色器是 `主键/alpha 键/采样类型覆盖/覆盖掩码/fetch4` 五个字段；辅助顶点着色器是缓存键的 32 位哈希（`old_key` 是被轮转覆盖那一槽的哈希，空槽时为 `none`）。

同一个开关也打开 panfrost 的批次计时：每提交一个批次写一行（`MESA: info:` 前缀），把一段时间分成下面各段。一行一个批次，一帧约 33 行，与绘制计时按同一批运行对照。

```
panfrost timing: batch seq=<批号> fb=<宽>x<高> draws=<绘制数> top=<最大段> front_us=<n> setfb_us=<n> cso_us=<n> cso_vs=<n> cso_fs=<n> lookup_us=<n> init_us=<n> pool_us=<n> csf_init_us=<n> submit_us=<n> wait_us=<n> cleanup_us=<n> bo_new=<n> bo_hit=<n> bo_bytes=<n> bo_us=<n> bo_map_us=<n> bo_wait_us=<n>
```

- `front_us`：上一次 `set_framebuffer_state` 到这一次之间的微秒数，即前端在两次绑定之间做的工作（上一次绘制的收尾、运行时自己的每绘制工作、本次绘制的着色器状态更新、常量、顶点元素、顶点缓冲与上传）。`fb_us` 去掉 `setfb_us` 与 `draw_us` 之后的部分都在这里。
- `setfb_us`：`set_framebuffer_state` 本体的微秒数（复制帧缓冲状态、解绑当前批、片元变体重选）。
- `cso_us` / `cso_vs` / `cso_fs`：`front_us` 里建立着色器 CSO（含编译）的微秒数与按阶段分的个数（顶点、像素）。前端重翻着色器或新建辅助着色器都会建新 CSO，这一段随之变大。点精灵的几何着色器走 `create_gs_state`，与改动前一样不计入。
- `lookup_us`：取批的微秒数（查批次表、选槽），不含被挤出去那一批的提交。
- `init_us`：建批中除下面两段以外的部分（帧缓冲尺寸与层数、登记渲染目标）。
- `pool_us`：批池与不可见池初始化的微秒数，含其中的缓冲对象。
- `csf_init_us`：命令流池、命令流缓冲与帧缓冲描述符的微秒数。
- `submit_us`：提交的微秒数（命令流收尾、GPU 等、入队、挂点），不含 `wait_us`。
- `wait_us`：提交后 CPU 等本批栅栏的微秒数。
- `cleanup_us`：回收的微秒数（解引用缓冲对象、释放池、清批次槽）。
- `bo_new` / `bo_hit` / `bo_bytes`：建批期间新建与缓存命中的缓冲对象个数、新建的字节数。只统计建批期间的批池、不可见池与命令流块池，资源与着色器的分配不计入。
- `bo_us`：其中缓冲对象分配与映射的微秒数；`bo_map_us` 是 CPU 映射（WDDM 后端为 Lock2），`bo_wait_us` 是取缓存时查栅栏的微秒数。
- `top`：上面九段里耗时最长的一段的名字（`front`、`setfb`、`lookup`、`init`、`pool`、`csf_init`、`submit`、`wait`、`cleanup`），并列时取这个次序里靠前的一段，全为 0 时写 `none`。

判读：`prep_us` 远小于 `draw_us` 时，时间在 panfrost 的绘制与批次路径；`prep_us` 与 `draw_us` 同量级或更大时，时间在前端的绘制准备。批次切换的固定开销看 `top`：`top=front` 时时间在两次绑定之间（前端与运行时），其中 `cso_us` 接近 `front_us` 说明主要是着色器 CSO 的建立与编译，`cso_vs` 与 `cso_fs` 再看新建的是顶点还是像素；`top` 是 `pool`、`submit`、`wait`、`cleanup` 之一时，时间在对应的批次段。新建着色器对象的关键行按 `reason` 分类计数，与 `cso_vs`/`cso_fs` 对账。开关打开后日志本身会改变帧时间，只用于定位，不与不开日志的耗时比较。计时行按绘制与批次写，一帧约 100 行与 33 行；运行 10～30 秒即可。

三组行合起来每秒约写 45 KB（一行绘制约 60 字节、一行批次约 260 字节、一行新建着色器对象约 150 字节，按 x64 HDRLighting 每秒约 140 笔计），缺省 1 MB 的关键行上限约够 20 秒；要更长的段落用详细档（`RK_UMD_VERBOSE=1`，上限 64 MB）。

### Unigine 两个基准

安装：`msiexec /i <msi> INSTALLDIR=<目标目录> /qn /norestart`。`INSTALLDIR` 是两个 MSI 目录表里的公开安装目录属性，主程序与随附的 `d3dx9_42.dll`、`msvcr90.dll` 都装在它根下 [参考: Unigine_Tropics-1.3.msi 文件表（用 7-Zip 解开查看）]。

两个 MSI 会带出 OpenAL 安装器 `alredist.exe`。它在没有界面的会话里不退出，`msiexec` 一直不结束，后面的安装报 `1618`（另一个安装正在进行，开发板实测）。因此 `prepare` 不等待 `msiexec` 自己退出，而是每 2 秒看一次主程序与目标目录的文件数：主程序到位且文件数连续 5 次（约 10 秒）不变时，结束 `alredist.exe` 与本次 `msiexec`，并停止 `msiserver` 服务；到 900 秒仍未稳定也这样结束。主程序到位就算装好，`msiexec` 的退出码只在它自己退出时看。

启动参数取自安装包里的启动脚本（窗口 1024×768、D3D9 渲染），工作目录是安装根（`-data_path ./`）：

```
Tropics.exe -video_app direct3d9 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script tropics/unigine.cpp -extern_define RELEASE
Sanctuary.exe -video_app direct3d9 -sound_app openal -video_fullscreen 0 -video_mode -1 -video_width 1024 -video_height 768 -data_path ./ -engine_config data/unigine.cfg -system_script sanctuary/unigine.cpp
```

- 出处：Tropics 的窗口启动脚本 [参考: Unigine_Tropics-1.3.msi 包内 launchers/d3d9_windowed_1024x768.bat]；Sanctuary 的窗口启动脚本 [参考: Unigine_Sanctuary-2.3.msi 包内 launchers/d3d9_windowed_1024x768.bat]。`-video_mode -1` 与宽高一起指定自定义窗口尺寸；Tropics 的参数多一项 `-extern_define RELEASE`，两份脚本的差异照原样保留。
- 实际用的渲染接口：引擎不给 `-video_app` 时按安装目录的 `data/unigine.cfg` 决定，两个安装包的缺省值是 `video_app=direct3d10` [参考: Unigine_Tropics-1.3.msi 包内 data/unigine.cfg 的 `video_app` 一项]，于是走 D3D10/11 用户态驱动：开发板实测本进程段落是 `CreateDevice: Interface=0x000b000f`、`CreateDevice: D3D11.1 DDI device (FL 10_1)` 与 `panfrost screen ok`，没有 D3D9 的 `OpenAdapter: ACCEPT Interface=9` 行；同一进程还建了 Vulkan 实例（`RKVKTRACE ... create-instance-in`）。`d9-apps.ps1` 运行这两个基准时因此按上面启动脚本的整行参数运行（清单的 `Args` 项，`Get-D3d9AppArgs` 取用）；run 输出的 `cmd:` 行里看得到整行参数，驱动日志的本进程段落随之出现 D3D9 的 `OpenAdapter:` 行。
- 只给 `-video_app direct3d9` 一项不够：引擎在安装根找 `unigine.cfg`，开发板实测输出 `Xml::load(): can't open "C:/rock5t/apps/d3d9/install/unigine-tropics/unigine.cfg" file`，随后按 `clear video settings` 的缺省窗口（1280×720）运行，不加载基准的系统脚本与世界，窗口里只有引擎标志与光标两笔绘制。`-data_path ./`、`-engine_config data/unigine.cfg` 与 `-system_script <基准>/unigine.cpp` 三项让引擎找到配置并加载基准；按整行参数运行时 Sanctuary 画出 3D 场景，约 14 帧每秒（开发板实测）。
- 自动退出：两个基准随附的引擎脚本 `core.ung` 是编译后的字节码，解出的文件里查不到自动退出的参数。系统脚本的关屏段按 `#ifdef RELEASE && !BENCHMARK && !PHORONIX` 区分 [参考: Unigine_Tropics-1.3.msi 包内 data/demos/tropics.zip 的 tropics/unigine.cpp:61]，说明引擎认识 BENCHMARK 与 PHORONIX 两个外部定义，但开了定义后是否自动运行完基准并退出，无法从解出的文件确认。因此两个基准按"运行 N 秒后结束进程"处理：脚本到时限（缺省 600 秒，含世界加载）经计划任务结束进程。180 秒时窗口在启动后约 90 秒与 140 秒两张截图里都是全黑，分不清世界没加载完还是没画出来（开发板实测），因此加长到 600 秒；结论行按呈现次数与程序自报的呈现失败判（见"判据"第 3a、3b 条）。
- 程序自报的呈现失败：30.0.1107.1147 上两个基准从第一帧起每帧写一行 `D3D9AppWindow::do_swap(): can't present device 0x80004001`（Tropics 720,039 行、Sanctuary 691,579 行，开发板实测），而用户态驱动没有收到一次 `Present`，窗口没有画面。脚本给两个基准配置呈现失败行正则（清单的 `PresentFailPattern`），输出命中时判失败并写出行数与第一个错误码（见"判据"第 3b 条）。程序输出全文有 42,488,946 字节、720,118 行（Tropics，开发板实测），按行流式读，不整体载入内存。

### TrackMania Nations Forever

安装：`tmnationsforever_setup.exe /VERYSILENT /SUPPRESSMSGBOXES /NORESTART`。安装器是 Inno Setup（下载件二进制内的标识字符串），三个开关是 Inno Setup 的常规静默参数 [网页: https://jrsoftware.org/ishelp/topic_setupcmdline.htm]，与 winget 清单记载的开关值相同。安装目录由安装器内定，脚本不做全盘搜索，按三处已知路径找主程序：`C:\Program Files (x86)\TmNationsForever\TmForever.exe`（开发板实测的实际位置）、`C:\Program Files (x86)\TMM\TrackMania Nations Forever\TmForever.exe`、`C:\Program Files (x86)\TrackMania Nations Forever\TmForever.exe` [推断]；找不到时 `PREP tmnf fail` 写明原因。

首次启动要建立玩家档案，只能经 Linkr 键盘操作。手工步骤（在 `run trackmania` 的 600 秒窗口内完成）：

1. 运行 `run trackmania` 时加 `-Reserved`。已确认不会频闪，不必单独安排人在场。
2. 首次启动出现档案建立界面时，创建玩家档案（选创建、输入名字、确认）；具体按键次序上板时现场确认。
3. 进主菜单，看一段回放或进第一条赛道，确认 3D 画面正常渲染。
4. 显示设置里选窗口模式的位置：上板时现场确认。
5. 画面判读只用 Linkr 截图；进程由脚本到时限结束，或按 Esc 退出。

首次启动时有四个系统提示，要在建档之前逐个处理（开发板实测，包 30.0.1107.353）：

| 提示 | 处理 |
|---|---|
| Windows 防火墙询问（是否允许 `TmForever.exe` 访问网络） | 允许访问；不允许时游戏的网络检查可能失败 |
| `ms-gamingoverlay` 链接打不开（系统没有 Xbox Game Bar 时的提示） | 点掉对话框，不影响游戏 |
| `TmForever Network check` | 不要按 Cancel：按它游戏直接退出（开发板实测）；等检查结束或按其余按钮继续 |
| 缺 DirectPlay | 可以不装：装与不装的现象相同（开发板实测） |

`TmForever Network check` 是游戏自己的模态对话框（顶层窗口类 `#32770`、标题 `TmForever 网络检验`，开发板实测），
点 Cancel 游戏直接退出，等下去也不会自己过去：包 30.26.1213.2117 的一次运行里，前台 38 秒一直是它、呈现 0 次。
`run` 因此缺省自动确认表里的对话框（表见 `Get-D3d9AppDialogs`）：同一个 cmd 行里另起一个 `dismiss` 进程，
按窗口类与标题认那个框，先用 UI Automation 找到按钮调 `InvokePattern`，UIA 取不到时退回给类名 `Button` 的子窗口发
`BM_CLICK`——两种都不按坐标点；只点确定/重试/继续一类的按钮，取消/关闭一律不点（规则见 `Select-DialogButton`）。
每点一次写一行 `dismiss:` 进 `dismiss.txt` 并摘进 run 输出，结论行的方括号里记 `dialogs <n>`。`-NoAutoConfirm` 关掉这一路。

四个提示都关掉后才是档案建立界面。提示占着前台时游戏可能停在第一帧，`run` 的结论行据此判 `few-presents` 或 `early-exit`（见"判据"第 3a 条），不以结论行判通过。前台是不是被提示占着，加 `-WinListAtSec 5,10,15` 由脚本在这几秒列出前台窗口与各窗口的类名、标题判读，不依赖截图：窗口与提示可能开在 Linkr 截不到的另一台显示器上（开发板实测）。

切片 `D9-DEV-CREAT:trackmania`（`docs/d3d9/device/create/board-checks.psd1`）把这条命令的时限收到 30 秒，判两件事：第 15 秒那次采样里还有游戏窗口、本进程到内核的呈现次数大于 1；驱动日志（含设备销毁时写的 `d3d9 exit trace:`，行首是设备状态、建设备时 `GetCaps` 的应答）与窗口列表、对话框与截帧的行只记录。逐条判读次序见[设备与状态](../../device/README.md#上板判据)。

第一帧的画面本身留一份：`run` 加 `-SnapAtSec <秒>`（`-SnapMethod dda|gdi|wgc`，缺省 `dda`）时另起一个 `snap` 进程，
到那一秒用包根的 `capprobe.exe` 截一帧（`-seconds 1 -expect none -dump <输出目录>\snap-<秒>`），PNG 落在输出目录
（文件名带 capprobe 的判定），capprobe 的 `TEST cap_<截法>` 行与 PNG 路径写成一行 `snap:` 摘进 run 输出，
结论行的方括号里记 `snap <截法>=<判定>`。截不到时（capprobe 缺席、桌面复制不可用）写明原因，不判失败。

### ILSpy（WPF 应用）

- ARM64 版：先装 .NET 10 桌面运行时，再运行主程序，命令依次是 `windowsdesktop-runtime-10.0.14-win-arm64.exe /install /quiet /norestart` 与 `<apps>\install\ilspy-arm64\ILSpy.exe`。`/install /quiet /norestart` 是 .NET 安装器的标准静默开关（退出码 0 成功、3010 要重启）[网页: https://learn.microsoft.com/en-us/dotnet/core/install/windows?tabs=net60]。ARM64 版不带运行时（zip 里没有 coreclr.dll），`ILSpy.runtimeconfig.json` 要求 `Microsoft.WindowsDesktop.App` 10.0 [参考: ILSpy_binaries_10.0.0.8330-arm64.zip 包内 ILSpy.runtimeconfig.json]。
- x64 版自带运行时（zip 里有 coreclr.dll、hostfxr.dll、wpfgfx_cor3.dll），直接运行 `<apps>\install\ilspy-x64\ILSpy.exe`。
- 两个版本都没有自动退出参数，按"运行 60 秒后结束进程"处理。
- ILSpy 是 WPF 应用，经 D3D9Ex 渲染；判据以用户态驱动日志里本进程建成 D3D9Ex 设备为准，见"判据"。

## 脚本

`tools/board/d9-apps.ps1` 的四个命令（用法详见脚本头注释）：

- `prepare [名字]`：按"安装与准备"一节的表执行，可只运行一项。
- `run <名字> [-Arch x86|x64] [-Adapter <n>] [-Trace] [-TimeoutSec <n>] [-Env NAME=VALUE] [-Reserved] [-DumpAtSec <n>] [-WinListAtSec <秒,秒,…>]`：在会话 1 经一次性计划任务运行（做法与 `tools/run-stage2-t4b.ps1` 的会话 1 步骤相同：Principal 是当前控制台登录用户、LogonType Interactive，cmd 行上先 `set` 环境变量再启动程序，退出码经延迟展开写进输出文件）。被拦截的程序不带 `-Reserved` 时拒绝运行：任何准备都不做，退出码非 0，输出写明程序名、`docs/testing/display-safety.md` 的位置与放行开关（拦截规则是纯函数 `Get-ReservationDecision`，见"程序清单"一节）。计划任务的 cmd 行设 `RK_UMD_ALLOW=<主程序名>`（旧驱动包的放行变量，现行进程门是缺省放行加拒绝名单）；加 `-Trace` 时再设 `RK_UMD_VERBOSE=1`（详细日志，开关说明见[设备创建与函数表](../../device/create/README.md)）与 `D3D10UMD_D3D9_TRACE=1`（D3D9 关键行），缺省不设——逐调用日志把 x86 示例拖慢到时限内无法运行完（时限依据见"运行方式"一节）。`set` 之间不留空格：cmd 把 `&` 前的空格计入取值，`set RK_UMD_VERBOSE=1 & set ...` 取到的是 `1 `，驱动日志显示 `trace=0 verbose=0`（开发板实测）。`-Adapter` 不给时先经一次性计划任务在会话 1 里运行脚本的 `adapter` 命令（Principal 相同），读它输出的行选序号，规则见"运行方式"一节。到时限结束进程（先 Stop-ScheduledTask，仍在时 Stop-Process）；DXUT 示例运行期间另设 CPU 看门狗：进程的 CPU 时间连续 30 秒不前进即结束进程，不等到时限，结束进程之前先把该进程的完整用户态转储写进本次输出目录（`Write-StallDump`，见"判据"一节；until-kill 程序不判 stalled，挂住仍靠时限暴露）。运行参数按程序给（`Get-D3d9AppArgs`）：DXUT 示例是 `-windowed` 那一组，两个 Unigine 基准是安装包 D3D9 窗口启动脚本的整行参数，其余程序不带参数；时限取清单里这个程序的值。程序输出（`app-out.txt`）按行流式读（`Read-AppOutput`）：只保留行数、首尾各若干行、退出码与呈现失败行的计数，整个文件不载入内存；几十万行、几十 MB 的输出（Tropics 42,488,946 字节、720,118 行，开发板实测）也在 30 秒内读完并给出结论行。清单的 `PresentFailPattern` 给每个程序配置程序自报的呈现失败行正则，两个 Unigine 基准配置 `D3D9AppWindow::do_swap\(\): can't present device 0x[0-9a-fA-F]+`；输出命中时结论行写出行数与第一个错误码并判失败（见"判据"第 3b 条）。until-kill 程序的结论行按判据 3a 写出呈现次数（`Get-D3d9PresentCount` 取用户态驱动日志里的计数行），0 次或低于程序清单的呈现下限判失败，时限前自己退出也判失败。
- `-Env NAME=VALUE`（可重复）在运行程序的同一个 cmd 行里设环境变量：每个片段由 `Get-RunEnvSetArgs` 生成 `set "<NAME>=<VALUE>"`，`Get-RunCmdArgs` 把它们拼在 `RK_UMD_ALLOW` 之前。变量名只允许字母、数字与 `_`。值里出现 cmd 的特殊字符 `&`、`|`、`<`、`>`、`^`、`%`、`"`、`!` 或换行、回车时，脚本抛出错误并在注册计划任务之前退出，不运行示例——这些字符会被 cmd 解释（命令分隔、管道、重定向、转义、变量展开、`/v:on` 的延迟展开、引号截断），不会原样传给程序；报错行带原始参数与判据，形如 `run -Env 'NAME=x&y': the value contains a cmd metacharacter (& | < > ^ % " ! or a line break); refusing to run: cmd would parse it instead of passing it to the program`。值里的空格、`=`、分号、逗号原样保留（引号形式不改写它们）。run 输出的 `=== <名字> (<架构>)` 行写出本次的 `env=<片段清单>`。
- `-DumpAtSec <n>`（缺省 0，不写）：找到被测进程后，运行到第 n 秒给它写一次完整用户态转储，文件名 `<进程名>-<pid>-at<n>s.dmp`，写在本次输出目录，不结束进程，时限与判定不变。用途是在程序正常运行中取一份完整内存（D3D9 运行时内部的错误记录、设备对象与程序自己的状态），供事后离线解析。写成功时 run 输出 `timed dump: full user-mode dump written to <路径> at <秒> s (process keeps running)`；写失败或进程已退出时输出 `timed dump: not written (<原因>); continuing`。判定是纯函数 `Get-TimedDumpDecision`，写转储与挂住转储共用 `Write-StallDump`。`=== <名字>` 行写出 `dump_at=<n>s` 或 `dump_at=off`。
- 引擎日志：每次 run 结束后，把程序目录与其 `data` 子目录下运行期间写过的 `*.html`、`*.log` 复制进输出目录，文件名前加 `engine-`，run 输出每份一行 `engine log: copied <路径> (<字节> bytes)`；没有时写一行 `engine log: no *.html or *.log written under <目录> or its data directory during the run`。原因：程序被结束时标准输出的缓冲没有写出，`app-out.txt` 里只剩驱动的 MESA 行（开发板实测），引擎自己写的日志文件是另一份来源。
- `-WinListAtSec <秒,秒,…>`（缺省空，不列）：在运行程序的同一个 cmd 行里先以 `start /b` 启动本脚本的 `winlist` 命令（采样进程用同一个控制台，不开新窗口，不抢被测程序的前台），到运行开始后的这几秒各列一次会话 1 的可见顶层窗口。用途是查程序退出前前台被哪个窗口占着（系统提示、防火墙询问一类）。
  - 取值：逗号或空白分隔的整数秒，每个不小于 1、小于本次时限，去重后升序，至多 20 个。非法取值时在任何准备之前报错退出、不运行程序，报错行形如 `-WinListAtSec '5,x': 'x' is not a whole number of seconds; refusing to run`（判定是纯函数 `ConvertTo-WinListSeconds`）。从 ssh 以 `pwsh -File` 调用时 `5,10,15` 整个是一个字符串，因此参数按字符串收、在脚本里拆。
  - 每次采样写一个采样头 `winlist sample +<实际秒数>s (asked <秒>s) at <时刻>: <n> visible top-level window(s); foreground <前台窗口>`，其后按 Z 序（最上层在前）每个窗口一行：窗口句柄、进程号与进程名、矩形与尺寸、标志（`fg` 前台、`topmost`、`minimized`、`cloaked` 即 dwm 不显示、`owner=<所有者句柄>`）、类名与标题（至多 120 个字符）。窗口标题与类名的非 ASCII 字符写成 `\uXXXX`（`ConvertTo-AsciiText`）：经 ssh 传回的中文会变成问号。
  - 全文写进输出目录的 `winlist.txt`，采样进程每次采样后立即追加，最后写 `winlist done: <n> sample(s)`，出错写 `winlist error: <原因>`。run 输出只摘采样头、没有 `cloaked` 标志且尺寸非零的窗口行与结束行（`Select-WinListOutputLines`）：Windows 11 上有一批可见但被 dwm 隐藏的系统界面宿主窗口，全部打出会淹没屏上真正的窗口；省掉的行数写一行 `winlist: <n> cloaked or zero-size window line(s) not shown here; all lines are in winlist.txt`。没有结束行时补一行 `winlist: the sampler wrote no 'winlist done' line; the samples above are partial or missing`。
  - 程序早于最后一个采样点退出时，采样进程仍按点采完；run 等到结束行出现，或到最后一个采样点之后 30 秒为止（pwsh 启动与编译窗口枚举代码在开发板上要几秒），再摘进输出。`=== <名字>` 行写出 `winlist=<秒数清单>`。
  - 窗口列表只在交互会话里有意义：ssh 所在的会话 0 没有用户桌面上的窗口。
- 进程的启动与退出时刻：找到被测进程后立即持有它的句柄，结束后写一行 `proc watch: <进程名> pid <pid> started at <时刻> (+<秒> s), exited at <时刻> (+<秒> s)`（秒数相对运行开始）；进程仍在时写 `still running after the task ended`。脚本每隔几秒查找一次进程（开发板实测进程启动后 9 秒才被找到），按任务结束计的秒数比进程实际退出晚，`early-exit` 的秒数因此按句柄上的退出时刻计；取不到时退回脚本的计时。
- `winlist`：run 内部用，按 `-WinListAtSec`、`-WinListT0`（run 的计时起点，UTC 刻度）到点列窗口，写进 `-WinListOut`。不单独使用。
- `adapter`：查询本会话 D3D9 的适配器标识，输出一行 `adapter <序号> reason=<原因> adapters=<清单>`。由 `run` 经一次性计划任务放进会话 1 执行并读取；ssh 所在的会话 0 里 D3D9 查不到适配器（"运行方式"一节的依据），不要在会话 0 里运行它来选序号。
- `list`：打印程序名、架构、要不要 `-Reserved` 与时限，与本文"程序清单"一致。

`run` 收集的证据（全文存 `C:\rock5t\tmp\d3d9apps\<名字>-<时刻>\`）：

| 证据 | 来源 |
|---|---|
| 退出码、结束方式（到时被结束；DXUT 示例另有 CPU 时间连续 30 秒不前进被结束，结束前写完整用户态转储到输出目录） | 程序输出文件里的 `APP_EXIT_<n>` 行与脚本的结束记录 |
| 程序输出 | cmd 把程序 stdout/stderr 重定向到 `app-out.txt`，末尾追加 `APP_EXIT_<n>`；脚本按行流式读（`Read-AppOutput`），只留行数、首尾各若干行、退出码与呈现失败行的行数和第一个错误码，全文不载入内存 |
| 适配器序号的查询输出 | `adapter-s1.txt`（会话 1 里 `adapter` 命令的输出全文；查询任务注册或运行出错时文件可能不存在，错误行打进 run 输出） |
| 用户态驱动日志里本进程的段落 | `C:\rock5t\tmp\d3d10umd-<pid>.log`（按段落头的进程名与起始 tick 取，整份复制进输出目录）；重点行是适配器打开行、建设备行与呈现计数行 `D3D9Present count` |
| 崩溃事件 | 应用程序事件日志 1000（Application Error）与 1001（Windows Error Reporting）。每个事件写一行 `id=<事件号> time=<时刻> [wer event=<事件名> p1=… p2=… p3=… p4=…; ]<消息前两行>`（`Format-AppEventLine`）：1001 另写 WER 的事件名与 P1～P4，取自事件数据下标 2 与下标 5～8 的项（下标从 0 起）；消息至多 300 个字符，非 ASCII 字符写成 `\uXXXX`。本地化的消息经 ssh 只剩问号（开发板实测 `????? ,?? 0 ????: LiveKernelEvent`），事件数据是语言无关的取值；`LiveKernelEvent` 的 P1 是停止码，`APPCRASH` 的 P1 是程序名。判定按行首 `id=1000` / `id=1001` 与行内的进程名认崩溃事件：`LiveKernelEvent` 的行里没有程序名，不算程序崩溃 |
| 进程的启动与退出时刻 | run 输出的 `proc watch:` 行（句柄上的时刻） |
| 定时转储 | `-DumpAtSec` 给出时，输出目录的 `<进程名>-<pid>-at<n>s.dmp` |
| 引擎日志 | 程序目录与 `data` 子目录下运行期间写过的 `*.html`、`*.log`，复制为 `engine-<原名>` |
| 窗口列表 | `-WinListAtSec` 给出时，输出目录的 `winlist.txt`；run 输出摘屏上可见的窗口行 |
| 内核日志错误行 | `C:\rock5t\gpu\logs\rk3588gpu-kernel.log` 运行期间新增的段落（按字节偏移取，运行期间真的轮转时把 `.log.1` 的尾部与新文件拼起来，判据见"运行方式"一节），摘超时恢复与页错误行 |

判定与准备规则写成函数，判定部分只吃文本（`Read-AppOutput` 只按行读程序输出文件，不载入全文）：`Get-D3d9AppVerdict`（主判定，呈现下限与挂住转储路径按参数传入）、`Read-AppOutput`（按行流式读程序输出，取行数、首尾若干行、退出码与呈现失败行的行数和第一个错误码）、`Get-UmdSectionLines`（取本进程日志段落）、`Get-D3d9PresentCount`（取本进程的呈现次数）、`Select-UmdExcerptLines`（摘进 run 输出的用户态驱动日志行：适配器放行、建屏、建拆设备在前，设备销毁时写的呈现计数最终值、`d3d9 exit trace:` 与 `reason=entry-failed` 接在后，前一批已留的行不重复）、`Get-KernelLogSegment`（按字节偏移取运行期间的内核日志，只有运行期间真的轮转了才按轮转拼接 `.log.1` 的尾部与新文件，判据见"运行方式"一节）、`Get-AppCrashEventLines`（取崩溃事件行）、`Select-KernelFaultLines`（在公共库 `tools\lib\kernel-faults.ps1` 里，取超时恢复与页错误的事件行，规则见判据 5）、`Get-StallDecision`（进程 CPU 时间连续多少秒不前进判停止响应；看门狗只对 DXUT 示例运行）、`Write-StallDump`（挂住进程结束前的完整用户态转储，`MiniDumpWriteDump` 的 `MiniDumpWithFullMemory`）、`Get-D3d9AppCatalog`（程序清单数据，含要不要 `-Reserved`、呈现下限）、`Get-ReservationDecision`（被拦截的程序不带 `-Reserved` 的拦截，拒绝行写明程序名与防闪烁规则文档的位置）、`Get-DxsdkSampleDirs`（要解出的示例目录）、`Get-DxsdkMovePairs`（解出物到目标布局的移动对）、`Get-RunCmdArgs`（会话 1 的 cmd 行）、`Get-RunEnvSetArgs`（校验 `-Env` 的 NAME=VALUE 并生成 cmd 的 set 片段）、`Get-D3d9AppArgs`（按程序给运行参数）、`Select-D3d9AdapterIndex`（按驱动名选适配器序号）、`Get-SessionAdapterPick`（解析 `adapter` 命令输出的行，并带回查询输出里的其他行）、`Get-MsiWatchDecision`（Unigine 安装何时结束）、`Get-TmnfKnownPaths`（TrackMania 的已知安装路径）、`Copy-DxsdkX86Runtime`（把 x86 运行库拷进 `Bin\x86`）、`Get-TimedDumpDecision`（`-DumpAtSec` 何时写定时转储）、`ConvertTo-WinListSeconds`（`-WinListAtSec` 的解析与校验）、`Get-WinListStartCmd`（cmd 行里启动窗口采样进程的 `start /b` 片段）、`Format-WinListSample`（一次窗口快照的输出行）、`Select-WinListOutputLines`（`winlist.txt` 里摘进 run 输出的行）、`ConvertTo-AsciiText`（非 ASCII 字符写成 `\uXXXX`）、`Format-AppEventLine`（事件行，1001 另写 WER 的事件名与 P1～P4）、`Get-D3d9AppDialogs`（程序自己弹的对话框表：类名、标题正则、偏好与禁止的按钮名）、`Select-DialogButton`（一个对话框里该点哪个按钮）、`Get-DismissStartCmd` 与 `Get-SnapStartCmd`（cmd 行里启动确认进程与截帧进程的 `start /b` 片段）、`Select-DialogOutputLines`（`dismiss.txt` 与 `snap.txt` 里摘进 run 输出的行）。离线单测用 AST 取出这些纯函数，按本文与[d3d9probe](../d3d9probe/README.md)记录的日志行格式构造输入，覆盖通过、崩溃、超时、挂住（stalled，只对 DXUT 示例，含结论行带出转储路径）、没打开本项目适配器、建设备失败六种形态，以及上面每个准备与运行规则；until-kill 的呈现次数与提前退出用开发板实测的两份 TrackMania 控制台输出作输入，呈现下限的用例取 ILSpy 的板上读数（呈现 5 次，下限 1 判通过；下限 10 仍判 `few-presents`）；预约拦截的用例覆盖拒绝（拒绝行含程序名与 `docs/testing/display-safety.md`）、带 `-Reserved` 放行与不要预约的程序不拦；挂住转储只测写失败分支（返回原因、不抛异常，结束流程不变）；内核日志段的用例含以轮转记号开头、运行期间没有轮转的输入（记号是一次更早的轮转留下的，按普通追加取新增行）与运行前日志为空的两种轮转形态；程序输出的流式读取用开发板的 headtail 原文与用例里按同样格式生成的 70 万行输入，后者的读取与判定须在 30 秒以内。`run -Env` 的用例覆盖合法多组（片段拼进同一个 cmd 行）、值里的空格与 `=` 保留、以及八种 cmd 特殊字符与三种非法变量名的拒绝（报错行与判据）。定时转储的用例覆盖开关为 0、没找到进程、未到点、已写过四种不写的情形与到点写一次；窗口采样的用例覆盖秒数的合法与非法取值（非整数、负数、小于 1、不早于时限、多于 20 个）、`start /b` 片段在 cmd 行里的位置、快照行的标志与 `\uXXXX` 转义、摘录时省略隐藏与零尺寸的窗口行；用户态日志摘录（`Select-UmdExcerptLines`）的用例覆盖两批各自的上限、已留的行不重复、建设备时 `GetCaps` 的应答单独留一行、适配器前缀只认 D3D9 与认任意入口两种，另在电脑上按 run 的 cmd 行真启动一次采样进程（结束行与两个采样头都要写出，程序的退出码仍要写出），并对本机桌面枚举一次窗口；事件行的用例覆盖 `LiveKernelEvent` 不算程序崩溃、`APPCRASH` 仍算、1000 号事件保持两行消息的旧格式、数据项不足的 1001 不写 WER 部分。

## 崩溃与断言的判读

崩溃事件（1000 号）的三段读法：故障模块、异常码、模块内偏移。偏移到函数的解析用符号目录的 DLL（板上 `rk3588gpu_umd_<架构>.dll` 与 `sym\<架构>\libgallium_d3d10.dll` 逐字节相同，偏移直接通用）：`kd -z <dll> -y <符号目录>` 打开后 `ln <模块名>+<偏移>` 取最近符号、`u` 取指令上下文；符号只用本机文件与缓存，不联网下载。`c0000409` 落在本 DLL 内的 `x1abort_sigabrt`（SIGABRT 钩子收尾的 `__fastfail`，[参考: src/gallium/frontends/d3d10umd/Debug.cpp] 的 `x1abort_report`）时说明 assert 或 abort 已经执行过，现场在 X1 日志里。

包 30.0.1106.2320 一次干净运行的七个崩溃落点解析结果（偏移为开发板实测，取自崩溃事件）：

| 程序（架构） | 异常码 | 偏移 | 函数与指令 | 指向 |
|---|---|---|---|---|
| `HDRPipeline`（x86） | `c0000005` | `0x2f134` | `D3D9FillStreamVertexBuffer`（内联在 `D3D9DrawDiffuse`）里 `cmp [ebx+1Ch],0`：`D3D9CastResource` 之后读资源的 `pipe_resource` 字段 | `device->streams[].vertex_buffer` 句柄指向已失效的内存 |
| `SkinnedMesh`（x86） | `c0000005` | `0x41a287` | `panfrost_update_state_3d` 内联的 `panfrost_emit_depth_stencil` 里 `movzx eax,[esi+30Eh]` | `ctx->prog[MESA_SHADER_FRAGMENT]` 或 `ctx->depth_stencil` 指向已失效的内存 |
| `PostProcess`（x86） | `c0000005` | `0x3b6c68` | `panfrost_set_batch_masks_blend` 里 `test byte ptr [esi+ecx*8+0A4h],4`：`ctx->blend` 经 `batch->ctx` 取得后读 `blend->info[i]` | `ctx->blend` 指向已失效的内存 |
| `Instancing`（x64） | `c0000005` | `0x4513ce` | `panfrost_compatible_batch_state` 里内联的 `u_tristate_set` 前 `mov eax,[rax]`：读 `ctx->rasterizer->base` 的首双字 | `ctx->rasterizer` 指向已失效的内存 |
| `PostProcess`（x64） | `c0000005` | `0xe2336` | `ralloc_free` 里 `mov [rdx+18h],r8`：沿坏掉的兄弟指针摘链 | ralloc 上下文的头被越界写或重复释放破坏 |
| `ParallaxOcclusionMapping`（x64） | `c0000409` | `0x99be2` | `x1abort_sigabrt+0x32`（SIGABRT 钩子收尾） | assert / abort 已执行过，WER 另记 `BEX64` |
| `dwm.exe`（arm64） | `c0000409` | `0x7adc8` | `x1abort_sigabrt+0x3c`（同上） | 同上，桌面合成进程里的 assert / abort |

四个 `c0000005` 读的都是"绑定状态或资源"的指针，值已不是有效对象：同一类损坏在四个结构（`D3D9Device` 的流绑定、panfrost 的混合、光栅、深度模板与像素着色器绑定、ralloc 头）各落一次。写坏堆的代码（`c0000374` 各项的元凶）尚未定位；后续用 `RK_UMD_HEAPCHECK=1` 定位，见[包 30.0.1107.944 的三项 `c0000374`](#包-3001107944-的三项-c0000374)。

断言与挂住的机制：本 DLL 按 `debugoptimized` 构建、`NDEBUG` 未定义，assert 全部活跃；SIGABRT 钩子把 abort 转成 `x1abort_sigabrt` 的报告加 `__fastfail`（`0xc0000409`）。无控制台的进程（GUI 子系统的 DXSDK 示例与 `dwm.exe`）在缺省 error mode 下 assert 弹 `MessageBox`，黑屏上没人点：进程 CPU 时间冻结，看门狗判成挂住（stalled）并杀掉（`exit=-1`），`Instancing` x86、`SkinnedMesh` x64、`CustomUI` x86 三个示例就是这个形态，弹窗文本拍到的是 `ctx->base.saved_vs != INVALID_PTR`（u_blitter.c 的 `blitter_check_saved_vertex_states`）。钩子安装后 `_set_error_mode(_OUT_TO_STDERR)` 一律设置（Debug.cpp）：assert 文本改走 stderr（脚本采集的进程收进应用输出，其余经重定向进 X1 日志），进程随后以崩溃收场并留下 48 帧模块 / 偏移栈——此后这类项不再"判不出"。

断言文本落 X1 的判据（没有可见 stderr 的进程）：release `ucrtbase` 没有 `_CrtSetReportHook2` 一类可用的报告回调（不在导出表），assert 的表达式 / 文件 / 行号只经 `_wassert` 写 stderr。装钩子时 `Debug.cpp` 把本 DLL 导入表里的 `_wassert` 换成 `x1wassert_logged`：断言发生时先按需写一行 `=== d3d10umd assert: expr '<表达式>' file '<文件>' line <行号>`，再调用原来的 `_wassert`（文本照旧按 error mode 写 stderr，随后 abort、SIGABRT 钩子写 ABORT 段）。三种去处：stderr 已重定向进 X1 日志（点名放行的无 stderr 进程）时不另写，文本由原函数落进日志；stderr 是控制台（`FILE_TYPE_CHAR`）或管道（`FILE_TYPE_PIPE`，probe 经 ssh）时不另写，行为与改动前相同；没有 stderr（`GetStdHandle` 为空或 `FILE_TYPE_UNKNOWN`）以及 stderr 被脚本的 `2>&1` 重定向成普通文件（`FILE_TYPE_DISK`，按通配放行的 GUI 示例）时另写一行，位置在 ABORT 段之前。每次断言只写一行，ABORT 段不再重复表达式；只换本 DLL 的导入表项，别的模块（`d3d9.dll`、应用）的 `_wassert` 不受影响。导入表里找不到该项（静态链接的 CRT）时不换，钩子安装行写 `assert text -> X1 NOT captured (_wassert import not found)`。

`blitter_check_saved_vertex_states` 断言一族的机制：u_blitter 在内部绘制之前检查四个着色器阶段的保存槽。一次内部绘制的保存窗口里另一次内部绘制做完恢复时，保存槽被重置成占位值，前者的入口检查就断在这条检查的第一条；断言关闭时恢复把占位值写回驱动绑定，驱动侧的 `ctx->uncompiled[]`、`ctx->blend`、`ctx->rasterizer`、`ctx->depth_stencil` 也随之是占位值。交叠不是同一线程里的嵌套：panfrost 的四个 `util_blitter_*` 入口都先做 `panfrost_blitter_save`（`pan_blit.c`、`pan_context.c`、`pan_resource.c`），D3D 前端资源一律 LINEAR（`pan_legalize_format` 对线性资源直接返回），不走换格式拷贝。交叠来自两条线程各进一次内部绘制：d3d9.dll 的工作线程与应用线程同时调用 `Clear`、`ColorFill`、`Blt` 一类入口。开发板实测 Unigine Tropics（x86）的栈是 `D3D9Clear` → `panfrost_clear_render_target` → `util_blitter_clear_render_target` → `blitter_check_saved_vertex_states`，线程起点在 `d3d9.dll`。处理是凡调用 pipe 的入口都进设备的 `pipe_lock`，见[设备与状态](../../device/README.md#pipe%20访问锁与两条线程)；`pan_blit_save_test.c` 的交叠条目按 u_blitter 自身的行为断言交叠的后果，`D3D9PipeLock_test.cpp` 以真实的 D3D9 入口核对加锁后两次内部绘制不交叠。`dwm.exe` 的 `0xc0000409` 与示例的挂住 / `BEX64` 同属断言一族。`ParallaxOcclusionMapping` 的 `c0000409` **不属于**这一族：本节下面按当时的栈解出它是 `tgsi_to_nir` 的 NIR 校验拒绝，不是 u_blitter 的保存槽。

### 包 30.0.1107.944 的四项 `c0000409`

四项的崩溃点都落在 `x1abort_sigabrt`（SIGABRT 钩子收尾），驱动内的帧用 `sym\<架构>\libgallium_d3d10.dll` 与 `.pdb` 解（`kd -z <dll> -y <目录>`，偏移取自崩溃事件）：

| 程序（架构） | 驱动内偏移 | 调用链（内 → 外） | 断言 / abort 的位置 |
|---|---|---|---|
| `BasicHLSL`（x64）、`Text3D`（x64） | `0xc1ca2`、`0xe849`、`0xe313`、`0xeaaa` | `u_upload_data_ref` → `D3D9CaptureWorkerBufferUpload` → `D3D9Unlock` → `D3D9UnlockAsync` | `u_inlines.h` 的 `assert(count != 1)`（`pipe_reference_described` 的 "src had to be referenced"），在 `u_upload_data_ref` 里 `pipe_resource_reference(outbuf, pres)` 那一句 |
| `ParallaxOcclusionMapping`（x64） | `0xdb7eb`、`0xdb1fa`、`0xa6120`、`0xa3e9c`、`0x257ce7`、`0x140ae`、`0x14842` | `dump_errors` → `nir_validate_shader` → `ttn_compile_init` → `tgsi_to_nir` → `panfrost_create_shader_state` → `nine_create_shader_with_so_and_destroy` → `nine_translate_shader` | `nir_validate.c` 的 `dump_errors` 末尾 `abort()`，`when` 是 "TTN: after parsing TGSI and creating the NIR shader" |
| `ParallaxOcclusionMapping`（x86） | `0xcb019`、`0xcaaa2`、`0x98a20`、`0x96811`、`0x22be20`、`0x12e81`、`0x1360f`、`0x562c` | 与 x64 同一链（x86 符号同样解到 `dump_errors`、`nir_validate_shader`、`ttn_compile_init`、`tgsi_to_nir`） | 同上 |

- 上传进程序列（`BasicHLSL`、`Text3D`）：`u_upload_data_ref` 成功返回后要把上传缓冲再引用一次，而 `pres`（`upload->buffer`）的引用计数已经是 0，说明它在两次调用之间被释放过。单线程不会出现：本前端只有 Unlock 的快照路径调 `u_upload_data_ref`，别的调用点只把 `pipe->stream_uploader` 的缓冲借出去。运行时把绘制交给自己的工作线程（见[设备与状态](../../device/README.md#ddi-返回失败时运行时怎样处理)），应用线程同时进 Unlock，两边共用 `pipe->stream_uploader`：一边重新分配、把旧缓冲交给 `releasebuf` 释放，另一边还会把同一旧指针当成本次分配结果。修法是快照改用设备自己的上传管理器（`D3D9Device::worker_upload`，分配之间持 `worker_upload_lock`），与绘制的 `stream_uploader` 分开，见[Lock 与上传](../../resources/lock/README.md)。
- `BasicHLSL` x64 的 ABORT 段之前有 `Unlock worker upload failed … size=393216 -> E_OUTOFMEMORY`，是同一条上传管理器竞态里另一次失败（`u_upload_alloc` 看到不一致的 `upload->buffer` / `buffer_size`）；这不是内存不足的独立证据。
- `ParallaxOcclusionMapping` 两个架构是同一个根因：Nine 翻译出的 TGSI 交给 `tgsi_to_nir` 后 NIR 校验报错，`dump_errors` 把校验说明写 stderr 后 `abort()`。校验说明只走 stderr，GUI 进程的 stderr 不可用，这一版没有取到；这两项未改。已排除：不是 u_blitter 的保存槽一族（栈上没有 `util_blitter_*`）；不是并发（同一份 TGSI 每次都失败 [推断]）；不是 `NDEBUG` 关掉校验（本 DLL 按 `debugoptimized` 构建）。

### 包 30.0.1107.944 的十一项 `c0000005`

十一项都是驱动内的访问违例（模块与偏移取自崩溃事件）。用 `sym\<架构>\libgallium_d3d10.dll` 与 `.pdb` 解（`kd -z <dll> -y <目录>`）：`.srcpath` 指向本仓库的 `src/gallium/drivers/panfrost`、`.lines` 之后 `u` 与 `lsa` 会带出源码行。

| 程序（架构） | 偏移 | 函数（驱动内最近符号） | 读 / 写的对象 |
|---|---|---|---|
| `HDRLighting`（x86）、`ShadowMap`（x86） | `0x41a507` | `panfrost_emit_depth_stencil`（内联进 `panfrost_update_state_3d`） | `ctx->prog[MESA_SHADER_FRAGMENT]->info` |
| `SkinnedMesh`（x86） | `0x41adfe` | `panfrost_update_shader_state+0x2e` | `ctx->prog[st]->info` |
| `Instancing`（x86） | `0x41c37b` | `panfrost_emit_texture_descriptors+0x25b`（`panfrost_emit_null_texture` 内联） | 写描述符数组 `out[i]`；`alloc_count` 取同函数先读的 `ctx->prog[stage]->info.texture_count` |
| `HDRLighting`（x64） | `0x44fc6a` | `panfrost_emit_const_buf+0xa6a` | `ctx->prog[stage]->info.ubo_count`（同一次调用里的第二次读） |
| `ShadowMap`（x64） | `0x5adf2f` | `csf_emit_shader_regs_res+0x38f` | `ctx->vertex->num_elements` |
| `SkinnedMesh`（x64） | `0x44ecdb` | `panfrost_update_shader_state+0x4b` | `ctx->prog[st]->info` |
| `Instancing`（x64） | `0x45168e` | `panfrost_compatible_batch_state+0xbe` | `ctx->rasterizer->base.line_smooth` |
| `CustomUI`（x64） | `0x3e406c` | `panfrost_set_batch_masks_blend+0x2c` | `ctx->blend->info[i]` |
| `PostProcess`（x86，开逐调用日志那次运行） | `0x41d4dd` | `panfrost_compatible_batch_state+0xad` | `ctx->rasterizer->base.sprite_coord_mode` |
| `AntiAlias`（x86） | `0xd1620` | `unsafe_free+0x10` | ralloc 释放路径，子链表结点指针 |
| `PostProcess`（x86） | `0xd15e1` | `ralloc_free+0x51` | ralloc 释放路径，兄弟结点指针 |

- 落点读的都是本次绘制内刚绑好的状态（`ctx->prog[]`、`rasterizer`、`blend`、`vertex`）或 ralloc 结点，没有一处读资源 / 纹理指针。`PostProcess` x86 关日志与开日志两次运行的落点不同（`ralloc_free` 与 `compatible_batch_state`），`AntiAlias` 开日志运行满 300 秒不崩，两次运行之间的差别是线程先后与耗时。
- 本包包含"删 CSO 前先解绑"（`panfrost_delete_shader_state` 会清掉仍指向被删 CSO 的 `ctx->prog[]`），同样的源码行仍然命中，说明问题不在"删了还绑着的 CSO"这条单线程路径。
- 根因：`d3d9.dll` 把一批设备入口交自己的工作线程执行（绘制在这里进来），应用线程同时可以进 Lock/Unlock、释放着色器与呈现（线程模型见[设备与状态](../../device/README.md#pipe-访问锁与两条线程)）。两条线程共用同一个 `pipe_context`，panfrost 的绑定状态、ralloc 上下文与描述符池都不做同步，一条线程重绑 / 解绑 / 释放时另一条线程正在按这些字段发描述符。
- 直接证据在 `HDRLighting` x64 的落点：`panfrost_emit_const_buf` 的函数入口读 `ctx->prog[stage]` 并判空（偏移 `0x44f23c`），又有一次调用之后从同一位置重读（偏移 `0x44fc5e`），第二次读到无效值。单个线程不可能在两次读之间改变它，说明另一条线程在这一段里改绑或删掉了着色器 [推断]。
- 修法：设备级可重入锁 `D3D9Device::pipe_lock`（`CRITICAL_SECTION`，`D3D9Private.h`），凡调用 pipe 的入口都整段进锁（绘制、Lock/Unlock、资源建删、呈现、着色器建删、清除与位块传输、flush、查询、让出与收回、`SetScissorRect` 等）。只写设备字段、不调 pipe 的状态设置入口不进锁。入口清单、重入与不受锁保护的入口见[设备与状态](../../device/README.md#pipe%20访问锁与两条线程)。
- 后续要取的读数：`RK_UMD_THREADLOG=1` 运行十一项，X1 日志里 `d3d9ddi: pipe entry <入口> runs on thread <tid>` 每换一次线程写一行，确认哪些入口在应用线程；十一项是否还以 `c0000005` 收场。仍有崩溃时按当时的偏移重解，并写出崩溃前最后一次换线程的入口。

### 包 30.0.1107.944 的三项 `c0000374`

三项的模块与偏移（取自崩溃事件）：`BasicHLSL` x86（pid 5416）与 `CustomUI` x86（pid 9928）落在 `ntdll.dll` 10.0.26100.9444 的 `00189160`，`AntiAlias` x64（pid 4184）落在 `ntdll.dll` 10.0.26100.9457 的 `250578`，与此前落点相同。三项的用户态日志都停在 `DestroyDevice #1` 之后，没有驱动内的崩溃栈：崩溃点是系统发现块头被改的地方，写坏堆的调用不在栈上。

- 已排除：不是"释放仍绑着的着色器 CSO"那条证据链（`c0000005` 十一项，见上一节）；六项堆损坏的崩溃码是 `c0000374`、故障模块是 `ntdll.dll`，与那条链的落点和码都不同。
- 定位工具是开关 `RK_UMD_HEAPCHECK=1`，机制与行的字段见[设备创建与函数表](../../device/create/README.md#进程堆校验rk_umd_heapcheck1)。代码未改：读数里没有能指名写坏堆调用的证据，按"查不到根因不猜着改"处理。

后续在板上取：

- 三项各运行一次：`d9-apps.ps1 run dxut-BasicHLSL -Arch x86 -Env RK_UMD_HEAPCHECK=1`、`d9-apps.ps1 run dxut-CustomUI -Arch x86 -Env RK_UMD_HEAPCHECK=1`、`d9-apps.ps1 run dxut-AntiAlias -Arch x64 -Env RK_UMD_HEAPCHECK=1`。
- 读本进程 X1 日志里第一条 `=== d3d10umd heapcheck: FAILED …` 行：`ddi` 与 `call#` 是本次调用，`last passed` 是上一次通过的检查。出口失败（`(exit)`）时写坏堆的就是这次 DDI；入口失败（`(entry)`）时这次只是第一次读到坏堆，元凶是 `last passed` 那一项之后的调用。行之后是 `Debug.cpp` 的 X1 ABORT 段与栈，可再按本节的 `sym\` 方法解。
- 进程到时限时记录日志里 `call#` 的最大值（执行到第几次 DDI 调用），并保留该进程的 X1 日志与 `app-out.txt`。
- 开关打开后每次 DDI 调用两次 `HeapValidate`，x86 示例会明显变慢，这条运行不用时限表判通过与否；开销没有在板上量过。

包 30.0.1107.944 的后续读数（`ParallaxOcclusionMapping` 两项）：

- 用 `d9-apps.ps1 run dxut-ParallaxOcclusionMapping -Arch <架构> -Env RK_UMD_VERBOSE=1` 运行：`D3D9NineShader.c` 在详细开关打开时把每份翻译出的 TGSI 逐行写进 X1 日志（`d3d9ddi: translated TGSI …`）。获得这份 TGSI 后，在本机用同一份 `tgsi_to_nir` 重新运行，就能读出 NIR 校验说明，再按说明改 Nine 的输出。
- 若仍以 `c0000409` 收场：X1 日志 ABORT 段之前的 `=== d3d10umd assert: expr …` 行（`Debug.cpp` 的断言钩子）给出表达式与文件行号，栈按本节的 `sym\` 方法再解一次。

### 包 30.0.1107.944 的 GPU 作业停住（`engine 1` 超时恢复）

`HDRPipeline` 两个架构退出码 0、没有崩溃事件，内核日志各四次 `ResetFromTimeout: engine 1, HwState FW_RUNNING, fence submitted N completed N-1`（x64 为 `197667`、`198675`、`199895`、`200674`；x86 在 `4506.9`～`4522.2` 秒，间隔 4～6 秒，stage 4 恢复、无硬复位）。每次 `pre-reset group ... culprit` 都是应用自己的 WDDM 组（AS5），每次只差最后一个提交，前一个提交已完成。

- 停住的那批作业按逐调用日志对出来：开日志那次运行里最后一次 `DrawPrimitive2` 是 `primitive=5 first_offset=384 count=2`，视口与渲染目标都是 **1×1**，即 HDR 管线的平均亮度最底层下采样（4 个顶点的小四边形）。随后进程进入设备丢失恢复（adapter `GetCaps`、`CreateDevice #2`），第一个 DDI 调用才报 `D3DDDIERR_DEVICEREMOVED`。x64 保留窗口里能对上的两条停住提交（`fence submitted 197667`、`199895`）都是 `stream ...+736`；另两条的提交行落在窗口外。
- 停住的不是大负载：同一帧里主场景 `DrawIndexedPrimitive`（19490 个三角形）与 243→81→27→9→3 各级下采样都完成过（KMD 的 completed 栅栏逐条推进），停在 1×1 那一批上。这排除了"作业太长 / 着色器死循环 / 顶点数据写坏"：1×1 目标只有 1 个片元。
- KMD 同一段的原文：`sched: CSG N group G suspend not acked ... waiting asynchronously` → `sched: CSG N suspend request failed (group G, 0xc00000b5 ...)` → `preempt: request M: a mid-packet suspend failed ... engine faulted, no DMA_PREEMPTED, waiting for the TDR`。其中 x86 第一条先 `mid_suspend #1315` 挂起成功、`resubmission ... resumes where it was suspended`，之后第二次抢占不再确认。`sched counts` 的 `pagefault 0`，没有 `CS_FATAL`，`ddi: submit` 的 `rejected 0`；`paging_while_inflight` 在第一条之后变成 1。`sched: stall kick ... no progress ... firmware re-evaluates SYNC_WAIT` 说明这一组在等同步，重写门铃寄存器也没有推进。
- 判读：用户态这侧没有停住的证据——进程继续进 DDI，`pipe_lock` 没有阻塞（同线程重入，日志里没有锁等待行），也没有一条 `panfrost: submit failure`。按 [KMD 抢占排错](../../../kmd/scheduling/preemption/troubleshooting.md) 的口径，"前一条没有 pending fatal error 的 `suspend request failed`"是固件没有确认挂起，处理是排复位；UMD 无法从这一侧让固件确认。
- 已排除：页错误 / MMU（`pagefault 0`、无 fault 行）；提交被拒或命令流畸形（`rejected 0`、无 `CS_FATAL`）；绘制状态 / 资源失效（同一路径在前一帧完成，停住点是 1×1 绘制）；D3D9 前端上传管理器（`Unlock worker upload failed ... E_OUTOFMEMORY` 出现在设备移除之后，是 BO 缓存等忙超时 / 设备已挂的后果）；设备级 `pipe_lock`（停住期间进程仍在进 DDI，日志里没有锁等待）。

后续在板上取（这一版在 `pan_csf.c` 加了开关）：

- `d9-apps.ps1 run dxut-HDRPipeline -Arch <架构> -Env RK_UMD_BATCHLOG=1`：每个 GPU 批次一行 `panfrost: batch group <组号> cs <字节> B draws <n> compute <n> fb <w>x<h> range [...] rt0 <w>x<h> vm wait <点> paging wait <点> (paging current <值>)`。按"组号 + CS 字节数"把它与 KMD 的 `sched: fence ... stream X+size` 对上，即可确认停住批次的帧缓冲尺寸、绘制数与两个 GPU 等待点。
- 若停住批次的 `paging wait` 大于 `paging current` 且一直不变，把该值与同时刻 KMD 的 `ddi: paging fence` 序列一起交给 KMD 侧（KMD 的 `sched: fence … (push #n)` 前 32 次之后、`ddi: paging fence` 首次之后都只每 1024 次写一行，反常的分页包照常每次写，见 [内核日志](../../../kmd/diagnostics/kernel-log/reference.md)的“限频的行”：要逐批对上时取前 32 次以内的批次，或交行尾的累计数 `#n`）；若 `vm wait` 正是本批要发的信号点，则是同队列 / 跨队列同步点的死等。
- `driver/` 不在本文的改动范围内：这一段复位属于 KMD 的 mid-packet 挂起与固件确认，证据与建议交 KMD 侧，要求板上在 `suspend not acked` 时转储该 CS 的 `CSG_STATUS_UPDATE`（blocked reason、scoreboard）与两个同步对象的值。

`ShadowMap` 的退出码 4 是示例找不到媒体文件，不是驱动问题：退出码 4 是 DXUT 的 `DXUTERR_MEDIANOTFOUND`（"Could not find required media."）[参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/C++/DXUT/Core/DXUT.cpp:5173-5174]。板上实测设备已建成（用户态驱动日志有 `panfrost screen ok`）之后以 4 退出：OnCreateDevice 按 `g_aszMeshFile` 表加载第一个对象 `room.x` 时 `DXUTFindDXSDKMediaFileCch` 失败，OnCreateDevice 网格循环里的 `V_RETURN` 原样返回这个错误，DXUT 把它判成退出码 4；`ShadowMap.fx`、`ring.x`、`spotlight.x` 在 ShadowMap 目录里，经典型目录的 exe 同名目录一步命中，不会先失败。`room.x` 在下载件里的位置与补法见"安装与准备"；只解 `Bin`、`Media`、`Redist` 时同样是退出码 4（开发板实测），因为那时连示例目录也没有，`.fx` 先一步找不到。解出清单属于 `d9-apps.ps1` 的准备规则。

后续要取的读数：

- `C:\rock5t\tmp\d3d10umd-<pid>.log` 里本进程段落的 X1 ABORT 段全文与它前面的 `=== d3d10umd assert: expr …` 行：后者只对没有可见 stderr 的进程写（判据见"断言与挂住的机制"），SIGABRT 钩子在 `__fastfail` 之前写入消息与 48 帧模块 / 偏移栈，两者合起来能定位断言位置与调用链。
- 判成挂住（stalled）的进程：把弹窗点掉（或对第二台显示器截图）后进程继续，脚本再判一次，看弹窗之外是否还有挂住。
- 想预先验证钩子链路时：`RK_UMD_TESTABORT=2` 走一次真 assert（文本去处与收尾方式见 Debug.cpp 的说明）。

## 画面说明

按[测试画面的防闪烁规则](../../../testing/display-safety.md)核对。DXUT 示例的画面说明取自随包的示例说明 [参考: DXSDK_Jun10.exe 包内 DXSDK/Samples/SampleBrowser/sampleinfo.xml]（每条示例的功能与画面以它为准）；运行时 DXUT 还会在窗口角落输出统计文字（帧率等，每秒更新几次），属于小区域文字变化。查不清的画面按不符合规则处理，运行前要安排人在场。Unigine 两个基准与 TrackMania 的部分画面细节查不清，已确认这三个程序不会频闪，表中写"符合"，不必单独安排人在场。

| 程序 | 画什么 | 依据 | 是否符合 |
|---|---|---|---|
| `dxut-BasicHLSL` | 深色背景上一个用 HLSL 效果渲染的网格（旋转的人物模型），匀速旋转 | 示例说明：用效果接口的简单 HLSL 示例 | 符合：连续旋转，无整屏亮暗交替 |
| `dxut-AntiAlias` | 一面格子墙与几何体，展示多重采样与质心采样的效果，界面切档时静止 | 示例说明：多重采样各技术对场景渲染的影响、质心采样 | 符合：静止场景，采样档位切换经界面操作（无人值守时不切换） |
| `dxut-HDRPipeline` | HDR 管线各中间阶段的分屏展示（场景、亮度图、辉光等），画面连续变化 | 示例说明：展示 HDR 渲染管线各中间步骤，可调参数 | 符合：连续渲染，无频闪设计 |
| `dxut-HDRLighting` | 浮点纹理的高动态范围光照场景（太阳、天空与物体），亮度连续过渡 | 示例说明：浮点纹理的高动态范围光照 | 符合：亮度变化是场景渲染的连续过程 |
| `dxut-Instancing` | 大量同一模型的实例（多个同步动画的小人物），数量可调 | 示例说明：DirectX 9.0c 的实例化特性及替代做法 | 符合：连续动画 |
| `dxut-ShadowMap` | 旋转物体与它投在地面的实时阴影贴图 | 示例说明：从光源渲染浮点深度图再投影比较 | 符合：连续旋转 |
| `dxut-ParallaxOcclusionMapping` | 一面有高度场的墙面，光源移动，逐像素视线步进产生视差 | 示例说明：视差遮挡映射的逐像素光线追踪 | 符合：光源连续移动 |
| `dxut-SkinnedMesh` | 蒙皮网格角色的骨骼动画（行走的人物模型） | 示例说明：用 D3DX 加载并显示蒙皮网格 | 符合：连续动画 |
| `dxut-PostProcess` | 一个场景加上像素着色器图像处理效果（模糊、边缘检测等按界面选择） | 示例说明：实时图像处理效果 | 符合：效果切换经界面操作，无频闪设计 |
| `dxut-Text3D` | 3D 场景中的 2D 文本与 3D 文本（统计信息与立体文字） | 示例说明：在 3D 场景里画 2D 与 3D 文本 | 符合：文字内容变化限于小区域 |
| `dxut-CustomUI` | 框架界面控件（按钮、滑块、复选框）叠在 3D 背景上，无人值守时静止 | 示例说明：框架的界面控件展示 | 符合：静止画面 |
| `unigine-tropics` | 热带海岛场景：海面、棕榈树、飞鸟与螃蟹动画，相机沿预设路径飞行 | 启动脚本与随包场景数据（`tropics/` 目录的相机路径文件）；系统脚本设加载图 [参考: Unigine_Tropics-1.3.msi 包内 data/demos/tropics.zip 的 tropics/unigine.cpp:45-49] | 符合：已确认不会频闪，不必单独安排人在场 |
| `unigine-tropics` 的片头与场景切换 | 加载画面是静态图（系统脚本在进世界前渲染 splash 图 [参考: Unigine_Tropics-1.3.msi 包内 data/demos/tropics.zip 的 tropics/unigine.cpp:45-49]）；进世界后相机路径之间是否硬切无法从解出的文件确认（引擎脚本 core.ung 是编译后的字节码） | 同上 | 符合：已确认不会频闪，不必单独安排人在场 |
| `unigine-sanctuary` | 室内神殿场景与天使雕像，窗户透光，相机沿路径飞行 | 启动脚本与随包场景数据 [参考: Unigine_Sanctuary-2.3.msi 包内 data/demos/sanctuary.zip 的 sanctuary/unigine.cpp:53] | 符合：已确认不会频闪，不必单独安排人在场 |
| `unigine-sanctuary` 的片头与场景切换 | 加载画面同为静态 splash 图；相机路径之间的切换方式同上无法确认 | 同上 | 符合：已确认不会频闪，不必单独安排人在场 |
| `trackmania` | 赛车游戏画面：主菜单背景是 3D 场景，赛道内是高速运动画面 | 开发板截图：130 秒内 10 张都是游戏画面，没有全黑帧 | 符合：已确认不会频闪，不必单独安排人在场 |
| `trackmania` 的片头与场景切换 | 片头动画（厂商标志与标题）、菜单与赛道之间的加载与切换：查不清 | 同上 | 符合：已确认不会频闪，不必单独安排人在场 |
| `ilspy-arm64`、`ilspy-x64` | WPF 界面：程序集树、反编译代码文本与工具栏，静止（随包二进制，无动画设计） | 随包文件清单与 `ILSpy.runtimeconfig.json` | 符合：静止界面 |

- ILSpy 的画面以 Linkr 截图判定（判据 6）：它是 WPF 程序，按事件重绘，界面静止时不交帧，呈现次数下限取 1（判据 3a；开发板实测一次 60 秒的运行只有 5 次呈现，设备建成、无崩溃、内核干净，旧判据按呈现次数误判 `few-presents`）。画面是否画出程序集树、反编译代码文本与工具栏，以截图为准。

## 判据

每个程序按 `run` 的输出判（末行 `APP <名字> RESULT pass|fail|info <原因>`）：

1. 打开的是本项目的适配器：用户态驱动日志里本进程段落有适配器打开行 `OpenAdapter: ACCEPT Interface=<n> Version=0x<接受的档> DriverVersion=0x<本次的档>`（行格式见[入口与接口版本](../../loading/open-adapter/README.md)，开发板实测的取值记录见[d3d9probe](../d3d9probe/testing.md)的验证记录）。只有 `OpenAdapter: REFUSE process <进程名> (deny: <来源>)` 拒绝行或整个段落缺席时判失败。三个适配器打开入口的接受行只有前缀不同：D3D9 是 `OpenAdapter: `，D3D10/11 是 `OpenAdapter10: ` 与 `OpenAdapter10_2: `，后两个后面跟 `process <进程名> (default) #<n>`。程序清单的 `AdapterEntry` 决定这一条认哪一种：两个 Unigine 基准取 `any`（两种都认，防引擎在加载期先枚举一次 D3D10/11）；其余程序取 `d3d9`，只认 D3D9 那一行——D3D9 程序若只经 D3D10/11 入口打开适配器，判定写成 `the adapter was opened through the D3D10/11 entry, so the program did not use D3D9`（原因里带那一行原文），仍然判失败。
2. 建成 HAL 设备（D3D9Ex 或 D3D9）：日志有 `panfrost screen ok` 行（建设备的建屏一步，见[设备创建与函数表](../../device/create/README.md)）；`panfrost screen failed`、`CreateDevice: REJECT`、`CreateDevice: device alloc failed`、`CreateDevice: d3d10_create_device_screen failed`、`CreateDevice: context_create failed` 任一行出现都判失败。
3. 运行到自动退出或时限：DXUT 示例按 `-quitafterframe` 自动退出（到时限被结束、退出码非 0 判失败）；其余程序到时限被结束即算达到，时限前自己退出判失败（原因写 `early-exit`，退出码 0 也一样：TrackMania 呈现 1 帧后 26 秒以退出码 0 结束，开发板实测）。CPU 看门狗只对 DXUT 示例另设一条：进程的 CPU 时间连续 30 秒不前进说明进程停止响应（断言弹窗等待用户输入，期间进程不消耗 CPU），脚本结束进程并判失败；结束进程之前先把该进程的完整用户态转储（`MiniDumpWriteDump` 的 `MiniDumpWithFullMemory`，`Write-StallDump`）写进本次输出目录，结论行写出转储路径；写转储失败时写出原因后仍然结束进程。结论行的原因以 `stalled` 开头，与到时限被结束的 `killed at the time limit` 分开。依据：`dxut-BasicHLSL` x86 开堆检查时一次判为 `stalled`，驱动日志停在第 768 帧附近、没有堆校验失败行与断言，进程被结束前没有留下转储，各线程停在哪里无法知道（开发板实测）。提示：until-kill 程序不判 stalled，挂住仍靠时限暴露——挂住的 until-kill 程序表现为到时限被结束，画面是否在画由判据 3a 的呈现次数与判据 6 的 Linkr 截图判读。
3a. 呈现次数（只对 until-kill 程序）：结论行的摘要写出本进程调用呈现回调的次数（`presents <n>`，取用户态驱动日志里 `D3D9Present count #<n>` 与 `D3D9Present count final #<n>` 的最大值）。计数在 `pfnPresentCb` 返回后无条件累加，回调返回失败码的帧也计入；没有走到回调的帧（路径判定拒绝：没有 `pfnPresentCb`、没有源分配、MSAA 源未解析、没有运行时上下文）不计入。0 次判失败，原因写 `no-present` 并写明进程活到了时限；低于程序清单的呈现下限（"程序清单"一节的呈现下限列，`d9-apps.ps1` 程序表的 `MinPresents`）判失败，原因写 `few-presents` 与次数。下限多数程序取 10；两个 ILSpy 取 1——WPF 程序按事件重绘，界面静止时不交帧（依据见"画面说明"一节）。依据：两个 Unigine 基准与 TrackMania 都出现过设备建成、窗口全黑而结论行仍写 `pass`（开发板实测）。驱动在每次调用 `pfnPresentCb` 后累加，前 10 次各写一行、之后每 256 次一行，设备销毁时再写一行最终值；进程被结束时只有最后一个整 256 的下界。
3b. 程序自报的呈现失败：程序清单给每个程序配置呈现失败行正则（`PresentFailPattern`，缺省空表示不判），两个 Unigine 基准配置 `D3D9AppWindow::do_swap\(\): can't present device 0x[0-9a-fA-F]+`。程序输出里命中这个正则的行数大于 0 时判失败，原因写 `present-fail: <n> line(s) ... first error code <第一个 0x... 错误码>`，摘要写 `program present-fail lines <n>`；设备建成、运行到时限、呈现次数够都不能盖过这一条。依据：30.0.1107.1147 上两个基准从第一帧起每帧写这一行（Tropics 720,039 行、Sanctuary 691,579 行，开发板实测），用户态驱动一次 `Present` 都没收到，窗口没有画面。程序输出按行流式读（`Read-AppOutput`），只保留行数与首尾若干行，几十万行的输出也在 30 秒内给出结论行。
4. 没有崩溃事件：应用程序事件日志 1000、1001 里没有本进程的记录。
5. 内核日志没有超时恢复与页错误行。判法是公共库 `tools\lib\kernel-faults.ps1` 的 `Select-KernelFaultLines`（与 `capture-check.ps1`、`d11-apps.ps1`、`d12-apps.ps1`、`x8-run.ps1` 共用；板上把它放在 `d9-apps.ps1` 所在目录的 `lib\` 下）：只认 W 与 E 两级、消息以驱动报这两类事件时的固定前缀开头的行。超时恢复包括系统的超时检测与恢复（`tdr: ResetFromTimeout`、`tdr: RestartFromTimeout`、单引擎复位 `tdr: ResetEngine` 与 `sched: pre-reset`）、硬件调度一路 `ResetHwEngine` 里驱动自行复位引擎的行与视频作业超时后驱动复位视频引擎的行；页错误包括 GPU（`pagefault: `、`coldlost: DMA_PAGE_FAULTED`、`vm: unhandled page fault`、`mmu: AS<n> fault `（只认 E 级）、`fw: AS0 page fault` 等）、显示的 vop_mmu 与视频引擎各单元的页错误行。前缀全表见[截屏与录屏的测试 › capture-check.ps1 的判读](../../../d3d-umd/present/screen-capture/testing.md#capture-check.ps1%20的判读)。其余行即使写到 `ResetFromTimeout`、`MMU fault`、`page fault` 也不算：I 级与 D 级的说明行（例如换出钩子的说明行 `I pg ... evict hook: ... (an MMU fault on the reservation goes to the page-fault path) ...`，开发板实测 TrackMania 一次运行的段里有一行）、W 级的说明行（换出钩子在有在途作业时的同一句、调度器 `W sched: group ... raises an MMU fault ...`）、累计计数行（`I sched counts`、`I diag: stop device: ddi counts`）。`I sched counts` 的 `pagefault`、`tdr_flushed` 在段内首末两行之间增加而段内没有对应事件行时，补记一行写明增量。
6. Linkr 截图是程序的画面而不是黑屏或错乱色块，由人在场判读；脚本不判这一条。

判定行的摘要 `OpenAdapter ACCEPT x<n>` 数的是命中的接受行数：`AdapterEntry` 取 `any` 的程序把 D3D9 与 D3D10/11 两种行一起数，取 `d3d9` 的程序只数 D3D9 那一行。until-kill 程序的摘要另有 `presents <n>`（判据 3a 的呈现次数），DXUT 示例没有这一项；配置了 `PresentFailPattern` 的程序（两个 Unigine 基准）另有 `program present-fail lines <n>`（判据 3b 的行数）。

WPF 应用（`ilspy-*`）另有一条：渲染层级的读法 `d3d9probe -wpftier` 只读它自己进程的层级，不适用于别的进程，因此以用户态驱动日志里本进程建成 D3D9Ex 设备为准（上面第 1、2 条的证据；`panfrost screen ok` 对 D3D9Ex 设备同样输出）。

失败时要取的输出（`run` 已把全文存进输出目录，报障时附上）：

- 用户态驱动日志里本进程段落的全文：重点是 `OpenAdapter` 各行、`CreateDevice` 各行与 `panfrost screen` 行。
- 有崩溃事件时：事件的完整消息（故障模块名与异常码），用于定位是驱动、运行时还是程序的问题。
- 内核日志的 E 行段落；需要定位内核问题时按[GPU 内核驱动](../../../kmd/README.md)的转储方法另取转储。

## 验证记录

| 日期 | 驱动包 | 程序 | 结论 |
|---|---|---|---|
| 2026-11-07 | 30.0.1107.353 | `trackmania` | 不通过：运行 5 轮。切到全屏 1920×1080 后只呈现一帧，之后不再调用驱动，窗口停在 640×480 的白色；前台被系统提示占着时，游戏在 26 秒内以退出码 0 退出。没有崩溃事件，内核日志没有错误。脚本的结论行仍写 `RESULT pass`，要以 Linkr 截图为准。 |
| 2026-11-07 | 30.0.1106.2320 | `unigine-tropics`、`unigine-sanctuary` | 不通过：时限 180 秒，两轮都到时被结束。窗口 `Unigine engine http://unigine.com/` 在启动后约 90 秒与 140 秒两张截图里都是全黑，分不清世界没加载完还是没画出来。`unigine-tropics` 的内核日志段落 108276 行，`unigine-sanctuary` 是 0 行（运行期间轮转，见"运行方式"一节）；两轮都没有崩溃事件与内核错误。时限因此改为 600 秒，结论行按呈现次数判。 |
| 2026-11-07 | 30.0.1107.1147 | `unigine-tropics`、`unigine-sanctuary` | 不通过：时限 600 秒，两个程序从第一帧起每帧报 `can't present device 0x80004001`，Tropics 720,039 次、Sanctuary 691,579 次。逐调用跟踪的 60 秒里，用户态驱动收到 217 次绘制与 218 次 `Flush1`，没有收到 `Present`；第一笔绘制报"没有翻译好的着色器对"。600 秒的两轮在程序停止后超过 13 分钟仍没有结论行；60 秒那一轮结论行为 `no-present`。开发板接着两台显示器，窗口开在第二台上，Linkr 截图只有桌面。没有崩溃事件与内核错误。 |
| 2026-11-07 | 30.0.1107.1147 | `trackmania` | 不通过：结论行 `few-presents`（1 帧）与 `early-exit`（退出码 0，26 秒），与上一个包前台被系统提示占着的那一轮相同。窗口与系统提示开在第二台显示器上，Linkr 截图只有桌面，看不到是哪个提示。 |
| 2026-11-07 | 30.0.1107.1908 | DXUT 示例（开 `RK_UMD_THREADLOG`、`RK_UMD_HEAPCHECK`、`RK_UMD_BATCHLOG` 各组） | 视差遮蔽 x64 以外各项通过。视差遮蔽 x64 两次崩溃：一个 `ps_3_0` 像素着色器第二次翻译时断言 `nir_num_components_valid(num_components)`（`nir.h` 第 142 行）；x86 同一着色器正常。BasicHLSL x86 开堆检查时一次在约 768 帧后进程 CPU 时间 30 秒不变被结束，没有堆校验失败行，再运行一次通过。 |
| 2026-11-07 | 30.0.1107.1908 | `unigine-tropics`、`unigine-sanctuary` | 不通过：时限 600 秒，呈现 79,104 与 82,432 次，程序不再报呈现失败；扩展模式、窗口在 Linkr 主屏上，截图窗口全黑。每笔绘制都报"没有翻译好的着色器对"（`vs`、`ps`、声明都为空）；逐调用跟踪 60 秒里驱动收到 642 次绘制，没有收到任何 `SetVertexShaderFunc`、`SetPixelShader`、`SetVertexShaderDecl`。 |
| 2026-11-07 | 30.0.1107.1908 | `trackmania` | 不通过：`few-presents`（1 帧）与 `early-exit`（退出码 0，20 秒）。驱动日志不再有 `Rename` 的未实现行；第一帧前一笔固定功能顶点处理的绘制（`vs` 为空、像素着色器为运行时的 `$FF`）被跳过，`GetCaps` 类型 11 回未实现。第 60 秒截图已是桌面。 |
| 2026-11-07 | 30.0.1107.1908 | `ilspy-arm64`、`ilspy-x64` | 不通过：结论行 `few-presents`（5 次，界面静止时不重绘）；截图只有标题、菜单与工具栏，主区域空白，没有程序集树。驱动拒绝用户内存表面（`CreateResource2` 的 `Flags2 = 0x2`），另有三个资源没有分配。 |
| 2026-11-08 | 30.0.1108.452 | `dxut-Text3D`（x64）、`trackmania`（不带 `-Reserved`）、`ilspy-arm64`、`ilspy-x64` | 通过：Text3D x64 `RESULT pass`；`run trackmania` 不带 `-Reserved` 时被拒绝运行；ILSpy 按呈现下限 1 判定，没有判 `few-presents`。 |
| 2026-11-08 | 30.0.1108.452 | `dxut-ParallaxOcclusionMapping`（x64、x86） | 通过：两个架构都 `RESULT pass`。 |
| 2026-11-08 | 30.0.1108.452 | `unigine-tropics`、`unigine-sanctuary` | 不通过：只带 `-video_app direct3d9` 一个参数，各 600 秒，呈现 79,872 与 79,616 次，没有错误。驱动按最后创建的一组着色器绘制（日志 `fallback=last-created-bindings`），截图只有左下角的引擎标志（底色为不透明的绿）与光标处的绿块，没有 3D 场景。 |
| 2026-11-08 | 30.0.1108.452 | `trackmania` | 不通过：20 秒退出，只呈现 1 帧。这一版不含为运行时 `$FF` 像素着色器生成顶点阶段的处理。 |
| 2026-11-08 | 30.0.1108.543 | `ilspy-arm64`、`ilspy-x64` | 通过：收下用户内存表面后，两个架构的主区域都有程序集树与 About 页。 |
| 2026-11-08 | 30.0.1108.543 | `trackmania` | 不作结论：日志有生成 POSITIONT 顶点着色器的一行，`$FF` 绘制的跳过行为 0；仍在 25 秒退出、只呈现 1 帧。运行期间遇到多平面叠加路径的超时恢复。 |
| 2026-11-08 | 30.0.1108.649 | `unigine-sanctuary` | 通过：按启动脚本的整行参数运行，`RESULT pass`，呈现 3,584 次，截图是 3D 场景（约 14 帧每秒）。 |
| 2026-11-08 | 30.0.1108.649 | `unigine-tropics`（x86） | 不通过：崩溃于 u_blitter 的断言 `ctx->base.saved_vs != INVALID_PTR`（`u_blitter.c` 第 574 行）。原因是运行时工作线程里的 `Clear` 与另一条线程的内部绘制交叠，同一 blitter 的保存槽被对方重置。 |
| 2026-11-08 | 30.0.1108.649 | `trackmania` | 不通过：`few-presents`（1 帧），启动后 24 秒以退出码 0 自行退出；驱动日志没有失败行。这一版没有失败码的记录行。 |
| 2026-11-08 | 30.0.1108.1025 | `unigine-tropics`（x86）、`unigine-sanctuary` | 通过：Tropics 运行 300 秒，`presents 3072`，没有崩溃，截图是 3D 海滩场景（约 9 帧每秒）；Sanctuary `presents 3840`，没有崩溃。脚本报的 `kernel fault lines 63`、`303` 是累计计数行的误计，内核 E 行 0、超时恢复 0。 |
| 2026-11-08 | 30.0.1108.1958 | `trackmania`（130 秒时限） | 旧显示路径退役前的板上读数：通过：`APP trackmania RESULT pass OpenAdapter ACCEPT x9, panfrost screen ok x2, presents 6912, crash events 0, kernel fault lines 0`；第 20～110 秒的 10 张 Linkr 截图都是游戏画面，没有全黑帧；内核段 `visible 0` 0 行、`scanseg: fill op` 日志 0 行、E 行 0；游戏的用户态日志 `device removed` 0 行。 |
| 2026-11-09 | 30.0.1109.350 | 完整回归（DXUT 11 个示例两个架构、ILSpy 两个架构、Unigine Tropics、Unigine Sanctuary、TrackMania） | 通过：全部 `RESULT pass`；Tropics 6912 帧、Sanctuary 9216 帧、TrackMania 16384 帧；崩溃事件 0，内核 E 0、超时恢复与页错误 0。 |
| 2026-11-10 | 30.0.1110.1336 | `dxut-HDRLighting`、`dxut-HDRPipeline`（x64、x86） | 不通过（帧率）：四次都 `RESULT pass`、运行满 900 帧自动退出，没有崩溃事件，内核日志 E 0；`software variant … compiled` 0 行。900 帧用时 `HDRLighting` x64 210 秒、x86 211 秒，`HDRPipeline` x64 264 秒、x86 283 秒，判据是不超过 120 秒。`UnlockAsync returned hr=0x80070057` 在 `HDRPipeline` 各 4 行（8～15 次）、`HDRLighting` 各 3 行。 |
| 2026-11-10 | 30.0.1110.1831 | `dxut-HDRLighting`、`dxut-HDRPipeline`（x64、x86） | 不通过（帧率）：四次都 `RESULT pass`、900 帧自动退出，没有崩溃事件，内核日志 E 0。900 帧用时 `HDRLighting` x64 219 秒、x86 209 秒，`HDRPipeline` x64 272 秒、x86 275 秒。`UnlockAsync returned` 四次都是 0 行。打开 `RK_UMD_D3D9_TIMING=1` 运行 x64 `HDRLighting` 40 秒：5,646 次绘制里 `fb_us` 合计 19.88 秒；换到另一个帧缓冲的那次绑定每次约 7 ms，与帧缓冲大小无关（1x1 与 160x120 相近），同一个 640x480 帧缓冲上接着画的不超过 1 ms；`draw_us` 合计 2.25 秒，`prep_us` 0.15 秒。 |
| 2026-11-10 | 30.0.1110.2202 | `dxut-HDRLighting`（x64，打开计时） | 定位：运行约 35 秒，换帧缓冲那一次绘制 578 次，`fb_us` 中位数 7,709 us。批次计时行写在程序的标准输出里（`MESA: info:`），取回 2,460 行：`top=front` 2,305 行，平均 `front_us` 6,816 us，其中建着色器对象 `cso_us` 5,122 us；`cso` 合计 1,649 个、`cso_us` 合计 11.9 秒（`front_us` 合计 15.7 秒）；取批、建批池、提交、等待、回收各段都不超过 0.4 ms，`bo_new` 0。同一输出里 `vertex shader #1472: software variant … compiled`，即约 35 秒新建约 1,472 个顶点着色器对象。每批固定开销是新建并编译着色器对象（每个约 7.7 ms），四槽变体缓存没有拦住。关开关的 900 帧没有重测（渲染路径未改）；`d3d9probe -tex` 22 项、`-states` 40 项三个架构全过，内核日志 E 0 |
| 2026-11-11 | 30.0.1111.35 | `dxut-HDRLighting`（x64，打开计时） | 通过：运行 30 秒，新建着色器对象的关键行 `d3d9 shader new` 49 行（`ps-create` 21、`ps-key-change` 15、`aux-cache-miss` 10、`vs-create` 2、`vs-key-change` 1）；批次计时行 3,380 行，`cso_vs` 合计 15、`cso_fs` 合计 39（整段，含启动；上一版 2,460 批 1,649 个）；换帧缓冲 873 次，`fb_us` 中位数 58 us、p90 99 us。`d3d9probe -tex` 22 项、`-states` 40 项三个架构全过，内核日志 E 0 |
| 2026-11-11 | 30.0.1111.35 | `dxut-HDRLighting`、`dxut-HDRPipeline`（x64、x86） | 通过：四次都 `RESULT pass`、900 帧自动退出，退出码 0，内核日志 E 0。900 帧用时 `HDRLighting` x64 39 秒、x86 38 秒，`HDRPipeline` x64 43 秒、x86 41 秒，判据是不超过 120 秒 |
| 2026-11-11 | 30.0.1111.109 | 完整回归（探针三个架构各 14 组、移除设备、DXUT 12 个示例两个架构、ILSpy 两个架构、Unigine Tropics、Unigine Sanctuary、TrackMania） | 通过：探针都是 `fail=0`，`skipped-present 0`，TDR 0；移除设备 `pass=6`；程序都是 `RESULT pass`、`crash events 0`。内核日志只在 x64 `-ff2` 一段有 2 行 E，是第二台显示器掉线（第二个口 HPD 变低）。Tropics `presents 5120`、Sanctuary `presents 6656`、TrackMania `presents 11776`，比此前一次完整回归（6,912、9,216、16,384）少约 17～28%；新开机后跑满时长照样，原因未查明 |
