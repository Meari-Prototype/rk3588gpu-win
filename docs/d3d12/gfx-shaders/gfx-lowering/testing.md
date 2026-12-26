# 图形资源访问降低的测试

上级：[图形资源访问降低与绑定层级 2](README.md)。步骤与理由见 [design.md](design.md)，接口见 [reference.md](reference.md)。

本模块的规则分两个套件，都是 `d3d12`：

| 单测名 | 可执行文件 | 被测代码 |
|---|---|---|
| `D12-GSH-LOWER` | `d3d12_dxil_bindings_test` | 映射规则：可见性匹配、纹理与采样器进堆、静态采样器进第 3 套、拒绝与原因（`d3d12_dxil_bindings.h`） |
| `D12-LOAD-CAPS` | `d3d12_caps_test` | 1006 的资源绑定层级与摘要串、未启用 `nullDescriptor` 时的原因行（`d3d12_caps_options.c`、`d3d12_caps.c`） |

两个套件随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时两个可执行文件各有一行 `PASS (0 checks failed)`，退出码非 0 表示失败。条数不比开工基线少。

## 设备与输入

映射规则的用例不建设备：`d3d12_dxil_bindings_map` 是纯函数，用例就地构造根签名与一项资源的输入，逐项核对输出的绑定与原因串。日志经 `d3d12_log_set_sink` 换成收集钩子，不写真实日志文件。

能力回答的用例就地构造查询结构，把日志接到同一个收集钩子；`d3d12_caps_set_test_internal_flags` 换掉推断用的 `nullDescriptor`（0 或 1），取负数恢复驱动自己的回答。用例是单线程的，钩子只存两个整数、不加锁。

## 输入与核对

### 映射规则

| 输入 | 核对 |
|---|---|
| 七个图形阶段各配可见性 0～8 | 计算阶段按 `ALL` 恒真；其余阶段只匹配 `ALL` 或本阶段对应的根参数与静态采样器 |
| 同一空间与寄存器在两个阶段各有一个根参数 | 各阶段命中自己的那一个 |
| 纹理九维（含多重采样与数组） | 只经描述符表进第 0 套 0 号绑定的堆，`descriptor_type` 留 `IDENTITY`，不填偏移与计数器绑定 |
| 表内采样器 | 进第 1 套 0 号绑定的堆，`root_constant_index` 与 `heap_root_offset` 按同一公式 |
| 静态采样器与描述符表的 `SAMPLER` 范围覆盖同一空间与寄存器 | 静态采样器先匹配、进第 3 套、绑定号是它在根签名里的序号 |
| 静态采样器序号 0、1、2031 | 绑定号等于序号，第 3 套的绑定 i 在集合内存的第 i × 32 字节处 |
| 反馈纹理（`FEEDBACK_TEXTURE_2D` 与 `FEEDBACK_TEXTURE_2D_ARRAY`） | 与同寄存器 UAV 纹理同一条描述符表路径：第 0 套 0 号绑定的堆、`IDENTITY`、不填辅助数组；`d3d12_dxil_bindings_test` 覆盖绑定，两份语料 `ps_feedback` 与 `cs_feedback_level` 编出的 NIR 是 `R64_UINT` 图像与 64 位原子，Mali 反汇编是 `LEA_TEX` 加 `ATOM_RETURN.i64` |
| 纹理命中根描述符、可见性不符无覆盖 | 各回一条写出对象、字段与取值的原因 |

### 绑定层级 2

| 输入 | 核对 |
|---|---|
| 1006 的十七版结构（28、32、36、40、44、52、60、64、68、72、92、100、104、108、116、120、124 字节），含开发板实测的 `DataSize=124` 与 `DataSize=28` | `ResourceBindingTier=2`、`ResourceHeapTier=2`；回答行的摘要串写 `ResourceBindingTier=2 ResourceHeapTier=2`；超出 `DataSize` 的字节不动 |
| 含 `CopyQueueTimestampQueriesSupported` 字段的版本 | 该字段按驱动等级回答，与绑定层级的两项互不干扰 |
| `d3d12_caps_set_test_internal_flags(0, -1)`：内部设备未启用 `nullDescriptor` | `ResourceBindingTier=1`；写一行原因，写出对象、字段、取值与"留空项读不到 0"；连续查询两次，原因只写第一次，此后只计数 |
| 恢复缺省回答（`d3d12_caps_set_test_internal_flags(-1, -1)`） | `ResourceBindingTier=2`，不再写那一行原因 |
| 1006 的一个不是任何一版的大小 | 回 `E_INVALIDARG`，不写 `pData` |

1006 的十七版大小逐版输入；`CopyQueueTimestampQueriesSupported` 的驱动等级取核心级、普通级与 `11_0` 三档逐档核对。没有开发板实收值的字段按 SDK 头的每一版结构与"未定"一类的取值逐个输入，见[能力回答的测试](../../loading/caps/testing.md)的"单值类"与"开发板上查询序列"。

## 真实输入的出处

- 1006 的 `DataSize=124` 是开发板实测的查询大小（十七版中最大的一版），`DataSize=28` 是 `_0003` 版；两次都按原样输入，逐字段核对回答内容。
- 根签名的开发板实测输入是运行时建设备时给的内部空签名（1.2 版、0 个参数、0 个静态采样器、`Flags=0`、`NodeMask=1`），见[根签名的测试](../../binding/root-signature/testing.md)。
- 映射函数的资源输入按 SDK 头的枚举构造：可见性 0～8、纹理的九种类别、四类双源与采样数取值；开发板上还没有带资源的图形着色器被调到，取值按 DDI 与翻译库的行为核对。

## 对照 DDI

用例按 WDK 头的枚举取值输入：根参数与静态采样器的 `ShaderVisibility` 0～7 与表外的 8、`D3D12DDI_RESOURCE_BINDING_TIER_1` 与 `_2`、1006 十七版结构的大小、1082 的三个堆上限。映射输出的每个字段逐项核对，含未填的字段保持为 0。

## 改动的编译单元 0 警告

构建档本身不开 `/WX`，构建日志里没有 `warning:` 不等于 0 警告。`/WX` 另编受环境限制未做：另编命令无法获得 `INCLUDE`（vcvarsall 的环境由 `mesa\build.ps1` 在自己的进程里建立，另编命令无法获得；自行拼一份 `INCLUDE` 会让 clang-cl 丢掉它自动探测的 SDK 与 CRT 路径，报 `windows.h` 找不到）。下表的结论因此来自构建日志，x64 与 ARM64 各一次完整构建：

| 单元 | 架构 | 结果 |
|---|---|---|
| `src/panfrost/d3d12/d3d12_caps.c` | x64、ARM64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |
| `tests/d3d12_caps_test.c` | x64 | 构建日志 0 行 `warning:`；`/WX` 另编未做 |

带 `<d3d12umddi.h>` 的单元要在 `INCLUDE` 里有 WDK 的两个目录（`um` 与 `shared`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 电脑上的 D3D12 单测：两个套件全过；1006 的启用与未启用两态、十七版结构、原因行只写第一次都通过 |
| —（未上板） | — | 核心级回归：计算语料的十二份编译用例全过，映射规则对计算阶段的回答不变 |
| —（未上板） | — | 开发板：运行时对 1006 与 1082 的查询序列按既有日志核对；层级 2 的留空描述符行为尚未在开发板上出现 |
