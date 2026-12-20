# 采样器的测试

本文件写采样器在电脑上的单测：采样器写进 CPU 侧堆与着色器可见堆、描述符拷贝、表外取值与失败、静态采样器的边框色。取值与规则见 [design.md](design.md)。

开发板上的实收参数：`-gsh` 探针的表内点采样采样器（探针给 `MaxAnisotropy=1`）在 `pfnCreateSampler` 收到 `MaxAnisotropy=0`，静态点采样器给 `MaxAnisotropy=0`；两处的日志原文都是 `MaxAnisotropy=0 is not in 1..16`（拒绝原因是不论过滤都核 1～16）。这两条按原样进单测（点过滤与线性过滤带 0）。`-tex` 探针的根签名带两个静态采样器：第一个是各向异性过滤、三种寻址重复、`MaxAnisotropy=16`、`ComparisonFunc=0`，日志原文是 `static sampler[0] (register 0 space 0) rejected: ComparisonFunc=0 is not a comparison function`（拒绝原因是不论过滤都核 1～8）；第二个是比较过滤 `COMPARISON_MIN_MAG_LINEAR_MIP_POINT`、三种寻址夹到边框色、`LESS_EQUAL`。这两条与 `-tex` 写进堆的表内采样器按原样进单测：12 种过滤中不带比较的 10 种带 0、两种比较过滤带 `LESS`，另有三线性过滤配五种寻址、各向异性 16 与浮点边框色共 7 条带 0。规则层与编码的逐取值覆盖在 `D12-TEX-SAMP (rules)` 与三个 `D12-TEX-SAMP (encode v10|v12|v13)` 单测里：过滤的 40 个枚举值与位域上拼得出的表外值（按位域解码、记 `FILTER`）、寻址 0～6（0 与 6 按重复）、比较函数 0～9 与 0xFFFFFFFF（40 个过滤各输入一遍，动态与静态各一遍；比较过滤带 1～8 以外的取值按从不）、各向异性 0/1/2/16/17/20/0xFFFFFFFF（非各向异性的 32 个过滤与各向异性的 8 个过滤各输入一遍；各向异性过滤带 0 关掉各向异性，大于 16 钳到 16）、LOD 偏置的 -16、15.99、NaN 与正负无穷（钳到 [-16.0, 15.99]）、标志 0～3 与表外位、五个静态边框色与表外值（按透明黑）、`fixups` 七个位的字段名与原因短语。入口的用例用一条完整的合法描述与逐项改坏的同一位置，不重复规则层的全部取值。建设备时使用的核心层回调版本 `0x0062`、接口版本 `0x000C0050`、DDI 版本 `0x006E0000` 与 GPU 号 `0xa8670005`（得到 v10）是开发板实测。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-TEX-SAMP (entry)` 为 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |

生产代码的 `d3d12_sampler.c` 与 `d3d12_descriptor_area.c` 在 x64 与 ARM64 两个架构各编一次；`tests/d3d12_sampler_test.c`、`d3d12_buffer_view_test.c`、`d3d12_descriptor_heap_test.c` 只在 x64 构建编译。五份单元在编译命令上加 `/WX` 另编一次，均 0 警告。`rk3588gpu_umd12.dll` 仍然仅导出 `OpenAdapter12`。Vulkan 主档（`vulkan_panfrost.dll`）不因本模块改动：采样器编码只在按架构的库与前端里，`libpanvk` 的源文件与 `src/panfrost/vulkan/meson.build` 未改。

## 单测的用例

`tests/d3d12_sampler_test.c` 经 `d3d12_ddi_area_descriptors` 装好设备核心表，用假后端与假运行时的核心层分配回调建设备，并建出采样器堆（CPU 侧与着色器可见各一块）。用例与 [design.md](design.md)的"入口"逐条对应。

| 分组 | 覆盖的内容 |
|---|---|
| 两种堆的记录 | 一条各向异性、三种寻址不同、带比较函数与浮点边框色的采样器，写进 CPU 侧采样器堆与着色器可见采样器堆。记录的 0～31 字节与 `pack_sampler` 按 v10 编出的 32 字节逐字节相同，32～55 字节为 0，56～63 字节是所属堆的地址；着色器可见堆的 GPU 硬件描述符数组与 CPU 记录的前 32 字节相同，保留数组为 0。第二条用比较过滤（`COMPARISON_MIN_MAG_LINEAR_MIP_POINT`、`GREATER`），编码结果的比较函数是翻转后的方向 |
| 相邻记录 | 写第三条记录之后前两条的 CPU 记录与 GPU 数组都不变 |
| 描述符拷贝 | 着色器可见堆里把第 0 条拷到第 1 条：CPU 记录的 0～55 字节相同、56～63 字节是同一堆的地址，GPU 一侧的第 1 个 32 字节与 CPU 副本相同；源记录不变 |
| 目的堆不符 | 目的句柄在 RTV 堆与 DSV 堆里各一次：记录先填哨兵值，拒绝之后逐字节不变（既不写采样器记录，也不写空记录），各写一行 `is not in a SAMPLER heap` |
| 表外取值 | 同一位置先写一条有效记录，再逐项给表外取值：过滤 `0x3f`（位域拼得出但不在枚举里）、`AddressU=0`、比较过滤带 `ComparisonFunc=9`、`Flags=0x8`。每次记录都仍然写入，与规则换算后再打包的 32 字节相同，GPU 一侧同步，原因行写出字段、原值与所用的缺省值；`Flags=0x10` 再来一次时同一字段不再写整行。各向异性过滤带 `MaxAnisotropy=17` 钳到 16（字段存 15），不写原因 |
| 失败 | 描述包装为空、`pSamplerDesc` 为空：写成空记录（CPU 56 字节与 GPU 32 字节都是 0），各写一行原因 |
| 开发板实测的输入 | 表内采样器：点过滤与线性过滤带 `MaxAnisotropy=0`，记录非空、与规则换算后再打包的 32 字节相同、不写拒绝行，`LOD algorithm` 为 Isotropic（0）、`Maximum anisotropy` 字段为 0；各向异性过滤带 16 时 `LOD algorithm` 为 Anisotropic（3）、字段为 15；各向异性过滤带 0 时关掉各向异性，与点过滤相同；点过滤带 17 时不读这一项，记录按原样写入。静态采样器：开发板实测的点过滤带 0、线性过滤带 0 编成非空的 32 字节、各向异性关，各向异性过滤带 16 时各向异性开 |
| 比较函数随过滤 | 表内采样器：`-tex` 的点过滤、三线性过滤与各向异性 16 带 `ComparisonFunc=0` 写进记录，不写拒绝行；不带比较的各向异性过滤带 9 同样写进记录；比较过滤带 0 写进记录，比较函数按从不并写一行原因。比较过滤（`COMPARISON_ANISOTROPIC`）带 9 归"表外取值"一组。静态采样器：`-tex` 根签名的两个静态采样器编成非空的 32 字节，日志里没有 `ComparisonFunc=0`。根签名的单测（`D12-BIND-RSIG`）里第一个静态采样器换成开发板实测的一个，根签名建成；换成比较过滤（`COMPARISON_MIN_MAG_MIP_LINEAR`）带 9、边框色 5 或各向异性 17 时根签名同样建成，前两种各写一行原因 |
| 设备与目的句柄为空 | 设备句柄为空、目的句柄为 0 各一次：不写记录，写原因；设备没有按架构函数表时写空记录并写原因 |
| 静态采样器边框色 | 五个枚举值各编一次：32 字节与规则换算后再打包的结果相同，第 4～7 字（字节 16～31）是边框色的 R、G、B、A，浮点按 32 位表示（`0x3f800000` 是 1.0）、整数按原值；`uint_border_color` 与枚举对应。表外值 5 按透明黑编码（与边框色 0 编出的 32 字节相同），写一行原因（寄存器 2、空间 1、`BorderColor=5`） |
| 静态采样器的失败 | 输出为空、描述为空、设备为空各一次：回 false，输出（非空时）全零，各写一行原因 |
| 建拆 | 每块描述符堆拆掉之后核心层分配配平；拆设备之后写 `unreleased after teardown: allocations=0, contexts=0, sync objects=0, shaders=0, pipeline states=0`，存活设备数为 0 |

采样器堆的 GPU 一侧由描述符堆模块映射，写入经同一条 `d3d12_descriptor_write`：CPU 侧记录与 GPU 一侧的对照即"写入函数同步写两份"的检查。采样器的 16 字节视图参数不使用，用例不核对它；描述符堆与拷贝的行为见[描述符堆的测试](../../binding/descriptor-heaps/testing.md)。
