---
id: D9-DEV-FF
title: 固定功能
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderScan.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderTranslate.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NonLegacyMath.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderScan_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9NonLegacyMath_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable_test.cpp
---
# 固定功能

D3D9 的固定功能管线不由驱动实现：d3d9.dll 运行时把固定功能转换成着色器，驱动只翻译着色器。本模块负责识别这些转换出的着色器，写识别记录，并支持它们的变换与光照常量。

- 读者：改 D3D9 用户态驱动着色器路径的开发者；排查固定功能画面问题的维护者。

## 职责

- 负责：固定功能着色器识别结果的用法；识别记录的用户态日志；变换矩阵（`pfnSetTransform`、`pfnMultiplyTransform`）与光照常量（材质、灯光）向翻译与绘制路径的传递。
- 不负责：识别本身的判定与着色器字节码翻译，归[翻译出口](../../shaders/translate/README.md)（`D9-SHD-XLAT`）。

## 运行时怎样转换固定功能

d3d9.dll 内置固定功能转着色器的转换器，读注册值 `UseVSConverter`、`UsePSConverter`（两个值非 0 时强制打开转换器，反汇编里只见这一种用法）。依据是电脑上 x64 `d3d9.dll` 10.0.26100.9549 的反汇编；"非 0 时强制打开"是按读这两个值的代码读出的含义 [推断]。

接口档 0x4002 下运行时把固定功能转成着色器交给驱动，不把固定功能状态交给驱动。依据是电脑上的实测：在 x64 `d3d9.dll` 10.0.26100.9549 与用户态驱动之间截调用（改 `d3d9.dll` 导入表里的 `GetProcAddress`，包住 `OpenAdapter` 交回的函数表），驱动报的 `DriverVersion` 改成 0x4002、`D3DCAPS9` 换成本驱动 `D3D9FillCaps` 的值，运行探针 `-ff2`：

| 看到什么 | 说明 |
|---|---|
| 八相用了 8 个 `pfnCreateVertexShaderFunc`（vs_2_0）与 3 个 `pfnCreatePixelShader`（ps_2_0），每个着色器紧跟版本令牌的第一块注释都是 2 个令牌 `TEXT`、`$FF\0`（0x54584554、0x00464624） | 光照、雾、纹理坐标变换都在运行时生成的着色器里 |
| `pfnSetLight`、`pfnCreateLight`、`pfnSetMaterial`、`pfnSetTransform` 一次都没有被调用 | 灯、材质与变换矩阵由运行时折算成常量，经 `pfnSetVertexShaderConst` 交给驱动（每盏灯 7 个寄存器：环境、漫反射、镜面、方向、位置、衰减与 Falloff、cos(Theta/2)/cos(Phi/2)/Range） |
| 不改 `DriverVersion` 与能力（NVIDIA 驱动自己报 0x11000）时，交来的着色器逐字节相同 | 转换结果与接口档、驱动能力无关 |

开发板上的 `d3d9.dll`（10.0.26100.9444，ARM64X）没有这样截过调用。它交给本驱动的同样是带 `$FF` 注释的 vs_2_0 与 ps_2_0，其中两份与电脑上截下的着色器哈希相同（开发板实测，见下一节的"开发板实收的着色器"）。开发板实测 `-ff` 的四相固定功能三角形在缺省设置下画对，与"运行时代转"相符。

绘制时没有翻译好的 VS/PS 对不能据此判成"缺固定功能"：固定功能一旦被程序使用，运行时就会先建出带 `$FF` 注释的着色器，驱动的识别日志会写 `runtime fixed-function shader ($FF)`。没有这一行时缺的是程序自己的着色器绑定，处理见[翻译出口](../../shaders/translate/README.md)的"没有着色器对的绘制"。

## 识别与识别日志

识别判定在 `D3D9ShaderScan.h` 的 `IsRuntimeFixedFunctionComment`：紧跟版本令牌的连续注释块里，以 `TEXT`、`$FF` 两个四字符码开头的就是运行时代转的固定功能着色器。`D3D9ShaderTranslate.cpp` 的 `D3D9ShaderHasRuntimeFixedFunctionComment` 把对象字段拆成字节流后调它。

识别结果的去向有两处：

1. 翻译信息：顶点着色器翻译把识别结果置进 `nine_shader_info.runtime_fixed_function`。翻译器只在顶点着色器侧使用它：顶点着色器低于 3.0 且开雾时，用它决定是否直传第二路颜色当雾输出。
2. 识别日志：识别出 `$FF` 着色器时写一行关键行日志（`DebugPrintf`，缺省落盘）。行内含字面 `$FF`、着色器字节码的 FNV-1a 32 位哈希、版本与前 16 个令牌；同一着色器对象只写一次，重翻译不重写。判定与哈希在纯逻辑头 `D3D9ShaderScan.h`，单测覆盖。

用户态日志行的样子（字段值随进程不同）：

```
d3d9ddi: runtime fixed-function shader ($FF): shader=0x25a3f1a2b30 hash=0x1a2b3c4d version=2.0 vs tokens=58 first16=0xfffe0200 0x0002fffe ...
```

探针 `-ff` 末尾的 `ff_umdlog` 行扫本进程自己的用户态日志里的 `$FF`，如实打印有没有与首行，同一行的 `umd_devices=` 是本进程在本驱动上建的设备数（探针的 `report_umd_ff_log`）。它是记录不是判据。`umd_devices=0` 时设备不在本驱动上，本驱动收不到着色器，`hits=0` 不说明运行时不代转。

### 开发板实收的着色器

开发板实测：三个架构的 `d3d9probe -ff`、`-ff2` 把设备建在本驱动上（`d3d9: using adapter[0] … driver="rk3588gpu_umd.dll"`，x86 为 `rk3588gpu_umd_x86.dll`），`-ff` 的 `ff_umdlog` 记 `hits=6 umd_devices=1`。三个架构收到的 `$FF` 着色器完全相同，版本都是 2.0：

| 探针 | 顶点着色器（哈希，令牌数） | 像素着色器（哈希，令牌数） |
|---|---|---|
| `-ff`（6 个） | `0x53c3fec3`，38；`0xaab58a25`，105；`0x1de6a45f`，67；`0x7a9badd9`，41 | `0x55f26264`，30；`0x6e3661e4`，57 |
| `-ff2`（11 个） | `0x07f4bcac`，146；`0x6b7340bf`，64；`0x73e557ca`，189；`0x7d87a203`，35；`0x908f9209`，102；`0x98874471`，138；`0x9f52f6c3`，51；`0xf2fc8eca`，325 | `0x26c9bba2`，40；`0x55f26264`，30；`0xbe2280bf`，31 |

- 漫反射直通 ps `0x55f26264` 两个探针都收到，两个探针合计 16 个不同的哈希。`-ff2` 的 8 个顶点着色器与 3 个像素着色器，与电脑上截调用时数到的个数相同。
- 电脑上截下的两份样本在开发板上收到同一哈希：聚光灯 vs_2_0 `0x73e557ca` 与漫反射直通 ps_2_0 `0x55f26264`，令牌数与前 16 个令牌也逐个相同。
- 日志行只写前 16 个令牌，没有整段字节码。16 份样本的前 16 个令牌按原文进了单测（见"测试"）。

`ff_umdlog` 记 `hits=0`、`umd_devices=0` 时，探针的设备建在 0 号适配器的 WARP 上，本驱动只被查询能力，日志里只有 `OpenAdapter` 行（开发板实测，验证记录见 [d3d9probe 的测试](../../testing/d3d9probe/testing.md)）。核对时先看探针的 `d3d9: using adapter` 行是不是本驱动，再看 `ff_umdlog` 的 `hits>=1` 与上表的哈希。板上要看驱动收到的每个调用时，进程设 `D3D10UMD_D3D9_TRACE=1`。

## 变换与光照常量

运行时代转的着色器按 D3D9 常量槽引用变换矩阵与光照常量，运行时经设备函数表的 `pfnSetVertexShaderConst`、`pfnSetPixelShaderConst` 把常量送进驱动的设备常量数组，翻译与绘制路径按同一套常量布局取用。开发板实测 `-ff` 的四相（固定功能三角形）读回正确，说明这条常量路径对转换出的着色器可用。

固定功能状态（灯光个数、材质取值、雾参数）如何影响运行时生成的着色器，属 d3d9.dll 的转换器行为，归[D3D 运行时](../../../external/d3d-runtime/README.md)（`EXT-D3RT`）。

## 运行时着色器依赖的"0 乘任何数得 0"

运行时生成的着色器按 D3D9 硬件的乘法规则写：0 乘任何数（含无穷）得 0。本 GPU 的 gallium 驱动不报 `legacy_math_rules`，乘法按 IEEE 规则，0 乘无穷得 NaN，`oD0` 饱和后 NaN 成 0（黑）。翻译器的对策是把可能出无穷的指令结果夹到 ±`FLT_MAX/2`（`D3D9NonLegacyMath.h` 的 `D3D9_NONLEGACY_CLAMP_MAX`）：

| 指令 | 夹法 | 为什么 |
|---|---|---|
| `rcp` | 夹到 ±`FLT_MAX/2` | 导入翻译器原有 |
| `rsq` | 上界 `FLT_MAX` | 导入翻译器原有 |
| `log` | 下界 `-FLT_MAX` | 导入翻译器原有 |
| `pow` | 上界 `FLT_MAX/2`（底数取绝对值，结果非负） | 聚光灯在 Theta == Phi、Falloff 大于 1 时 `pow` 溢出 |

聚光灯是一个实例。运行时的聚光灯着色器这样求聚光因子（截下的 vs_2_0 反汇编，常量 c111 是 cos(Theta/2)、cos(Phi/2)、Range）：

```
add r7.w, c111.x, -c111.y     ; cos(Theta/2) - cos(Phi/2)
rcp r7.w, r7.w
add r7.x, r9.y, -c111.y       ; rho - cos(Phi/2)
mul r7.w, r7.w, r7.x
pow r7.w, r7.w, c110.w        ; ^Falloff
slt r7.y, c111.x, r9.y
max r7.w, r7.w, r7.y          ; rho > cos(Theta/2) 时至少为 1
slt r7.z, c111.y, r9.y
mul r7.w, r7.w, r7.z          ; rho <= cos(Phi/2) 时为 0
```

Theta == Phi 时第二行是 `rcp(0)`。硬件按 0 乘规则算，锥内的分量乘出无穷后饱和成 1、颜色为 0 的分量仍是 0；按 IEEE 规则，颜色里为 0 的分量与环境项都成 NaN，整个颜色变黑，多光源时 NaN 加进其它灯的结果，也整个变黑。开发板上探针 `-ff2` 的聚光灯与多光源两相（Theta = Phi = 90°）在 WARP 上就是这样读回 0x00000000（开发板实测）。翻译器把 `rcp` 夹到界后，Falloff 为 1 时结果有限、颜色正确；Falloff 大于 1 时 `pow` 仍会溢出，因此 `pow` 也夹上界。单测按截下的着色器逐条复算这几种情况（见"测试"）。

钳位只在没有 `legacy_math_rules` 时做，它不能让所有乘法都满足 0 乘规则：两个夹过界的值再相乘仍会溢出成无穷。运行时着色器里出现这类乘积时，按上面的办法找出是哪条指令，再决定怎样夹。

## x86 点绘制的提交失败定位

固定功能点光源与后续雾、纹理坐标相可能共用“大点展开”几何着色器：运行时生成的 VS 输出点大小时，前端走 `D3D9CreatePointPositionGs`，不是逐相重新计算固定功能公式。排查这类“前一项正常、后续都剩背景色”的日志时，先看 `D3DKMT call failed`、`pan_wddm_fence_wait_from_gpu failed` 与 `panfrost_batch_submit failed` 是否早于读回，不能直接归因于聚光灯或雾数学。

前端的前 8 次大点提交各写一行 `point GS draw`，带设备、PS、拓扑、顶点数、点大小、精灵开关、VS 点大小标志、PS 颜色/纹理坐标掩码与顶点着色器来源（`vs=positiont|translated`、`vs_inputs`）；GS 创建失败另写 `point GS creation failed`。电脑上的 x86 软件屏复现可以加载本驱动并到达首次绘制，但读回会进入另一条 `private=0` 的打开路径，软件屏也不经 panfrost 的提交与 GPU 等待，不能替代板上验证。

开发板实测 x86 进程从多光源相起每次提交都失败，三行一组：`D3DKMT call failed: nt=0xC000000D`、`pan_wddm_fence_wait_from_gpu failed (ret=-1)`、`panfrost_batch_submit failed: -1`。失败的是 panfrost 提交前的 GPU 等待（等 VM 时间线与分页栅栏两个对象），不是光照与雾的数学；前一项正常、后面各项连不用光照的也只剩背景色，是因为之后的提交都失败了。回调传输把运行时回调的 `E_INVALIDARG` 折成 `0xC000000D`，传输自己在组句柄查不到上下文时也回这个值，kmod 那一行分不出两者。

### 原因：32 位运行时的收回回调交回未初始化的分页栅栏值

失败的 GPU 等待里，第 2 个对象是分页栅栏，等待值是 45547712（`0x02B700C0`），远大于栅栏当时的值 7068～7072；这个数与同一进程的堆地址同形。分页点由 kmod 按 Map、MakeResident 与收回（Reclaim）的出参 `PagingFenceValue` 取最大值记账，提交前并进 GPU 等待。`-ff2` 是唯一发生收回的子命令：panfrost 的 BO 缓存放入时让出、取出时收回，三个架构都是 `offered=5 … reclaimed=3`，其它子命令 `reclaimed=0`（开发板实测）。64 位进程收回后等待正常，x86 进程在第一次收回之后的每次等待都带同一个值。

电脑上的反汇编（`dxgkrnl.sys` 与 `dxgmms2.sys` 10.0.26100.9711、`d3d9.dll` 10.0.26100.9549 的 x64 与 SysWOW64 两份，x64 用公开符号，SysWOW64 按导入表追到调用点）给出三步：

| 环节 | 行为 |
|---|---|
| VidMm `VIDMM_GLOBAL::ReclaimOneAllocation` | 只在为仍有驻留引用的分配排了换入命令、状态为 `STATUS_PENDING`（0x103）时写 `PagingFenceValue` 出参；其余情形不写 |
| dxgkrnl `DxgkReclaimAllocations2` | 先把调用方的整个 `D3DKMT_RECLAIMALLOCATIONS2`（0x28 字节）拷进内核，成功后把其中的 `PagingFenceValue` 原样拷回。没有被 VidMm 写过时，拷回的就是调用方传入的值 |
| `d3d9.dll` 的 `ReclaimAllocations2Cb` / `ReclaimAllocations3Cb`（同一个函数） | 把回调参数转成自己栈上的 `D3DKMT_RECLAIMALLOCATIONS2` 再调内核，返回后把其中的栅栏值写回回调参数。64 位版本调用前把这个字段清 0；32 位版本不清，返回 `S_OK` 时交回的是栈上的残留值。状态换算 `NTStatusToHResult` 把 `STATUS_PENDING` 折成 `E_PENDING`、0 折成 `S_OK` |

因此栅栏值只在回调返回 `E_PENDING` 时有效 `[SDK: shared/d3dkmthk.h:4782-4801；um/d3dumddi.h:3744-3753、:4070-4080]`。本驱动的回调传输在 `S_OK` 时也采用这个值，x86 上就把残留值记成了分页点。参数结构的 32 位布局没有错：32 位 `d3d9.dll` 写回参数 +0x18 与 +0x1C，与 `D3DDDICB_RECLAIMALLOCATIONS3` 的 32 位布局（`PagingFenceValue` 在偏移 24、总长 32）一致；64 位布局在偏移 32、总长 40。进程里多建一个分页队列（呈现拷贝程序的）与这个问题无关。

修正：前端把运行时回调表副本里的两个收回回调（槽号 48 与 52）也换成包装。包装先调运行时原函数；返回值不是 `E_PENDING` 时把 `PagingFenceValue` 清 0 再交给回调传输，`E_PENDING` 时原样保留。判定是 `D3D9FuncTable.h` 的 `ReclaimFenceAfterCallback`。64 位运行时在 `S_OK` 时本来就交回 0，修正对它不改变任何值。同一槽位遇到不同的原函数时包装不装（写一次 `runtime callback probe skipped … reason=different-runtime-function`），这时修正也不生效。

### 诊断包装与日志

前端建屏前把运行时回调表副本里六个回调换成包装（`D3D9Adapter.cpp` 的 `D3D9WrapRuntimeCallbacks`）：GPU 等待、GPU 信号、建分页队列、提交与两个收回回调。前四个只写诊断，收回回调的包装按上一节修正栅栏值。包装先调运行时原函数，再按结果写行：

| 行首 | 何时写 | 内容 |
|---|---|---|
| `d3d9ddi: runtime callback CreatePagingQueue #n` | 前 4 次与每次失败 | HRESULT、`hPagingQueue`、`hSyncObject`（分页栅栏句柄）、栅栏的 CPU 映射、参数结构大小与偏移 |
| `d3d9ddi: runtime callback WaitForSynchronizationObjectFromGpu failed #n` | 前 4 次失败，之后每 256 次一行 | HRESULT、`hRTDevice`、`hContext`、对象数、每个对象的句柄与等待值；对象是分页栅栏时标 `paging-fence` 并写它的当前值；参数结构在本进程的大小、各字段偏移与位数 |
| `… WaitForSynchronizationObjectFromGpu ok #n` | 带两个以上对象的前 3 次成功 | 同上，作对照 |
| `… SignalSynchronizationObjectFromGpu failed #n` | 同 GPU 等待 | 同上 |
| `d3d9ddi: runtime callback SubmitCommand failed #n` | 前 4 次失败，之后每 256 次一行 | HRESULT 与参数地址 |
| `d3d9ddi: runtime callback ReclaimAllocations2\|ReclaimAllocations3 fence reset #n` | 把非 0 的栅栏值清 0 时，前 4 次，之后每 256 次一行 | HRESULT、`hRTDevice`、分页队列、分配数、第一个分配句柄、原值（十进制与十六进制）、参数结构大小、栅栏偏移与位数 |
| `… ReclaimAllocations2\|ReclaimAllocations3 pending #n` | 返回 `E_PENDING` 的前 2 次 | 分页队列、分配数、第一个分配句柄与保留的栅栏值，作对照 |

参数结构按 SDK 布局（`D3DDDICB_WAITFORSYNCHRONIZATIONOBJECTFROMGPU` 尾部是 64 字节、按 8 字节对齐的联合）：64 位进程总长 88、值数组指针在偏移 24；32 位进程总长 80、在偏移 16。`D3DDDICB_CREATEPAGINGQUEUE` 64 位 32 字节、32 位 20 字节。`D3DDDICB_RECLAIMALLOCATIONS2/3` 64 位 40 字节、栅栏在偏移 32；32 位 32 字节、在偏移 24。前端用镜像结构按当前位数 `static_assert`（`D3D9FuncTable.h`）。

读法：kmod 报告了 `D3DKMT call failed` 而用户态日志没有 `… failed` 包装行，失败来自回调传输自己的防御返回（组句柄查不到上下文），要查 kmod 的回调传输；有包装行，按行里的对象与等待值对照分页栅栏的当前值、x64/ARM64 进程的 `ok` 行。等待的对象、等待值与上下文都由 kmod 与 panfrost 的提交路径生成，D3D9 前端只经包装原样转交；唯一的例外是收回回调的栅栏值，按上一节修正。x86 进程出现 `fence reset` 行而没有 `WaitForSynchronizationObjectFromGpu failed` 行，说明残留值已被清掉、提交正常。

D3D10/11 前端经同一个回调传输收回，栅栏值同样在 `S_OK` 时被采用；32 位 D3D11 运行时（DXGI 提供的收回回调）是否清这个字段没有核对。

## 测试

| 测什么 | 在哪 | 怎么运行 |
|---|---|---|
| `$FF` 注释识别、版本解析、首个不支持的操作码、字节码哈希；电脑上截下的两份运行时实发着色器（聚光灯 vs_2_0、漫反射直通 ps_2_0）；开发板实收的 16 个 `$FF` 着色器按日志原文的前 16 个令牌核类型、版本与 `$FF` 识别，两份电脑样本的整段哈希、令牌数与前 16 个令牌对照板上收到的同一着色器 | `src/gallium/frontends/d3d10umd/d3d9/D3D9ShaderScan_test.cpp` | mesa 单测（x64 主机档），登记在 `src/panfrost/lib/kmod/meson.build` |
| 翻译器的 `rcp`、`pow` 钳位；按运行时聚光灯着色器逐条复算探针 `-ff2` 的聚光灯（期望 0x0000ff00）与多光源（期望 0x00ffffff）两相、Falloff 2 的锥内与锥外，与 D3D9 光照公式比对；IEEE 规则复算得到 NaN、读回 0x00000000 | `src/gallium/frontends/d3d10umd/d3d9/D3D9NonLegacyMath_test.cpp` | 同上 |
| 运行时回调诊断包装的槽号（GPU 等待 33、GPU 信号 34、建分页队列 35、提交 45，锚点 `pfnLogUMDMarkerCb` 28）与两个参数结构镜像的 x64 偏移、32 位总长 | `src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable_test.cpp` 第 6 组 | 同上 |
| 收回回调的槽号（48、52）、参数结构镜像的 x64 偏移与 32 位总长和栅栏偏移；栅栏值修正：开发板实测的 `S_OK` 带 45547712 清 0，`E_PENDING` 原样保留，失败码清 0 | 同上，第 7 组 | 同上 |

## 依赖的原因

- [翻译出口](../../shaders/translate/README.md)（`D9-SHD-XLAT`）：识别出的固定功能着色器要经翻译输出 TGSI 才能绘制；翻译出口不能出结果时，本模块无法上板验证。
- [设备创建与函数表](../create/README.md)（`D9-DEV-CREAT`）：着色器与变换入口是设备函数表的成员。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与适配器](../../loading/README.md)（`D9-LOAD`）
被依赖：[资源与传输](../../resources/README.md)（`D9-RES`）、[着色器翻译](../../shaders/README.md)（`D9-SHD`）
<!-- docs-tree:deps:end -->
