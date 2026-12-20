# OpenCLOn12 对驱动的要求

本文件写 OpenCLOn12 怎样使用 D3D12、它对驱动的要求与每项要求在本驱动上的现状，以及探针与脚本的设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，加载器的外部规则见 [platform.md](platform.md)。

## 概述

OpenCLOn12 是兼容包 `Microsoft.D3DMappingLayers` 里的 OpenCL 实现，把 OpenCL 调用翻译成 D3D12 的计算调用。它按 DXCore 的 `D3D12_CORE_COMPUTE` 属性列适配器 `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:138]`，以 `D3D_FEATURE_LEVEL_1_0_CORE` 建 D3D12 设备 `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\device.cpp:391]`，运行时装载 `DXIL.dll` 作为内核编译器 `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:295]`。

因此 OpenCLOn12 只用 D3D12 的核心级能力：计算队列、缓冲资源、根签名、描述符堆与 UAV。它不需要图形管线，也不需要交换链。

系统的 OpenCL 加载器按 AppX 包查找 `OpenCLOn12.dll`，与本项目原生的 OpenCL 平台并列列出。开发板上装了兼容包之后，OpenCL 程序可能同时看到两个平台。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| 以 `D3D_FEATURE_LEVEL_1_0_CORE` 建出 D3D12 设备 | `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\device.cpp:391]` | 驱动报的等级不低于核心级（不设 `RK_D3D12_LEVEL` 时按逐项判定报出最高等级（开发板上是 11_1）），可建 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |
| 适配器经 DXCore 枚举，并带 `D3D12_CORE_COMPUTE` 属性 | `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:138]` | DXCore 枚举出本 GPU 与 Microsoft Basic Render Driver（开发板实测）；本 GPU 的 `D3D12_CORE_COMPUTE` 属性是否报真未验证 | [适配器入口](../../loading/adapter/README.md)（`D12-LOAD-ADPT`） |
| 运行时能装载 `DXIL.dll` 作内核编译器 | `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp:295]` | 系统的 `C:\Windows\System32` 下没有 `dxil.dll`，用兼容包自带的一份（开发板实测） | 第三方：兼容包 |
| 计算队列、缓冲资源、根签名、描述符堆与 UAV | 同一参考的设备建立与内核派发路径 | 由 D3D12 前端提供 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[绑定与描述符](../../binding/README.md)（`D12-BIND`）、[内存与缓冲资源](../../memory/README.md)（`D12-MEM`） |
| 设备报 LUID 或 UUID，供调用方核对选中的是哪一个适配器 | `[参考: ext-src\ms-openclon12\OpenCLOn12\src\openclon12\platform.cpp]` 的适配器属性查询 | 以设备对 `cl_khr_device_uuid` 的回答为准；开发板上未验证 | 第三方：OpenCLOn12 |
| fp16 与 fp64：内核用到的类型要由设备支持 | 同设备的 D3D12 能力 | 本 GPU 没有 FP64；FP16 由 PanVK 报告，D3D12 一侧的回答未验证 | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`） |

## 探针的选择

- `clprobe -icd <路径>` 直连一份 ICD DLL，`-loader` 经系统的加载器枚举平台。`cl` 一项两种都运行：直连用来区分"包里的实现有问题"与"加载器没找到它"。
- `-platform <子串>` 只用名称含该子串的平台，`-device <子串>` 在选中的平台里只用名称含该子串的设备，子串按 ASCII 大小写不敏感比较。没有匹配时列出全部平台名或设备名，并写 `reason=no_match`。`-platform` 没有匹配判失败：平台不存在说明实现没有装上。`-device` 没有匹配时 `devices` 与其后各项记 `SKIP`、不计入失败：名字不存在说明这台机器上没有该设备，不是被测实现的失败。
- 名称子串不能区分同名的设备：开发板上本项目的虚拟显示器与本 GPU 同名。给了筛选项时，报 `cl_khr_device_uuid` 的设备另打一行 `luid`，`context` 一行写实际选中的设备下标；两项读数用来核对选中的是哪一个。
- `compat-pack.ps1` 的 `cl` 一项以 `-icd <兼容包>\<架构>\OpenCLOn12.dll -device <本适配器名称子串>` 运行一次，再以 `-loader -platform OpenCLOn12` 运行一次，两次都要 `vecadd PASS`。选中设备的 LUID 等于本 GPU 时 `luid_check=pass`；设备不报这一扩展时记 `luid_check=skip` 与原因，不算失败。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 用 `clprobe`，不新写程序 | `clprobe` 已有平台与设备枚举、向量加与读回 | 另写 OpenCLOn12 探针 | `clprobe` 的现有实现 |
| 加 `-platform` 与 `-device` 两个筛选项，缺省行为不变 | 兼容包装上之后平台数增加，要按名称选中 OpenCLOn12；不给选项时输出与之前逐字相同，现有判据不变 | 改为按序号选平台 | 开发板上可能多出一个 OpenCLOn12 平台 |
| 平台归属按实际选中的平台判 | 选了 `-platform` 时，只有名称匹配的平台才算 OpenCLOn12 | 按任意平台名判 | 加载器列出的顺序不固定 |
| 脚本用 `-icd` 与 `-loader` 各运行一次 | 直连排除加载器查找的问题，经加载器验证系统的实际选路 | 只经加载器运行 | OpenCL 加载器按 AppX 包查找 |

## 已知限制

- 开发板上尚未运行 `cl` 一项：OpenCLOn12 是否列出本适配器、向量加是否一致、LUID 是否可核对都未验证。
- 系统的 `C:\Windows\System32` 下没有 `dxil.dll`，OpenCLOn12 只能用兼容包自带的一份；兼容包卸载后内核编译不可用。
- OpenCLOn12 的设备不报 `cl_khr_device_uuid` 时，LUID 无法核对，`cl` 一项只能记 `luid_check=skip` 与原因。
