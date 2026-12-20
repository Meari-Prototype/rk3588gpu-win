# DXIL 容器的测试

上级：[DXIL 容器](README.md)。

本文先写单测使用的计算与图形着色器，再写程序头单测。每一项语料是 DXIL 程序，不是 DXBC 容器。

DXIL 程序：从程序头开始的着色器代码。运行时把这一段传入驱动。

DXBC 容器：`dxc` 写出的容器。前 32 字节是头：4 字节 `DXBC`、16 字节摘要、2 字节主版本、2 字节次版本、4 字节总大小、4 字节部分数。其后每个部分一个 4 字节偏移。部分的前 8 字节是 4 字节 FourCC 与 4 字节数据大小。

名为 `DXIL` 的部分装着 DXIL 程序。程序头 24 字节：4 字节程序版本、4 字节以双字计的长度、4 字节 `DXIL`、4 字节 DXIL 版本、4 字节位码偏移、4 字节位码大小。位码偏移从第 8 字节的位码头起算。位码以 `BC` `C0` `DE` 开头。

计算着色器的程序版本是 `0x00050060`（计算 6.0），图形语料的顶点着色器是 `0x00010060`（顶点 6.0）、像素着色器是 `0x00000060`（像素 6.0）。名字以 `sm6_` 开头的计算着色器按 6.2、6.4、6.5、6.6 编译，程序版本的低 16 位是 `0x0062`～`0x0066` 中对应的一档。`d3d12_shader_code_read_info`（`d3d12_pipeline_trace.h`）按上面的布局读取容器与程序头。

## 来历

语料表的份数（现 144 份）等于语料头的 `D3D12_DXIL_CORPUS_COUNT`。6.6 的动态资源语料是四份 `sm66_heap_*`，6.9 的三份是 `sm69_*`。

语料的 HLSL 在 mesa 源码树 `src/panfrost/d3d12/tests/dxil/`。`dxc -T <剖面> -E main -Fo` 把每一份编成 DXBC 容器。各份按自己的剖面编（6.0～6.9），6.2 起带原生 16 位的语料另加 `-enable-16bit-types`。脚本取出 `DXIL` 部分，再按程序头里的双字长度截取。入口名是 `main`（同一份源文件多个入口的几组按条目名取入口）；排在最后的 `cs_entry_cs` 与 `cs_empty` 同形、入口函数名是 `cs`（884 字节），单测用它核对 DXIL 入口名与 SPIR-V 入口名 `main` 不同时的透传与查找。

当常量缓冲或只读结构化缓冲的加载结果没有写入 UAV 时，`dxc` 不在程序里保留该项资源。因此计算着色器把结果写入 `register(u0, space0)` 的原始 UAV。

根描述符与描述符表的差别在根签名，不在程序里。下表的个数是程序里保留的资源。计算语料没有原始 SRV 与类型化 SRV；仅 `cs_static_sample` 有纹理 SRV 与采样器。

| 名字 | 工作组 | 结构化 SRV | 纹理 SRV | 原始 UAV | 结构化 UAV | 类型化 UAV | 常量缓冲 | 采样器 | 无界资源 | 有计数器的 UAV | WaveOps | Int64Ops |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| `cs_empty` | 1×1×1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_entry_cs` | 1×1×1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_root_uav_raw` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_root_cbv` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 |
| `cs_root_constants` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 |
| `cs_table_structured` | 1×1×1 | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_table_raw` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_table_typed` | 1×1×1 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_table_unbounded` | 1×1×1 | 1 | 0 | 1 | 0 | 0 | 0 | 0 | 1 | 0 | 0 | 0 |
| `cs_counter` | 1×1×1 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 1 | 0 | 0 |
| `cs_limits` | 1024×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `cs_wave` | 8×8×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 1 | 0 |
| `cs_int64` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 |
| `cs_static_sample` | 1×1×1 | 0 | 1 | 1 | 0 | 0 | 0 | 1 | 0 | 0 | 0 | 0 |
| `sm6_wave_match` | 8×8×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_wave_multiprefix` | 8×8×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_fp16` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_dot4add` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_int64_atomic` | 1×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_wavesize16` | 16×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| `sm6_wavesize32` | 32×1×1 | 0 | 0 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 |

名字以 `sm6_` 开头的七份按着色器模型 6.2～6.6 编译，各项使用的指令与剖面写在语料头开头的注释里。

图形语料按用途分为五组。种类：顶点着色器为 1，像素着色器为 0。工作组三维都是 0。

| 组 | 名字 | 内容 |
|---|---|---|
| 顶点着色器与资源 | `gfx_vs_position`、`gfx_vs_cbv`、`gfx_vs_uav` | 没有输入，仅输出 `SV_Position`（4 个分量），与开发板实测的内部着色器同形。`gfx_vs_cbv` 另读常量缓冲 `b0`；`gfx_vs_uav` 另写原始 UAV `u0` 并做一次原子加 |
| 像素着色器与资源 | `gfx_ps_constant`、`gfx_ps_cbv`、`gfx_ps_srv`、`gfx_ps_uav`、`gfx_ps_sampler` | 没有输入，仅输出 `SV_Target0`。后四份依次读常量缓冲 `b0`、纹理 SRV `t0`、类型化 UAV `u0`、纹理 SRV `t0` 与采样器 `s0` |
| 采样指令 | `gfx_ps_samplelevel`、`gfx_ps_samplebias`、`gfx_ps_samplegrad` | 纹理 SRV `t0` 与采样器 `s0`，依次使用 `SampleLevel`、`SampleBias`、`SampleGrad` |
| 阶段链接与插值 | `gfx_vs_interp_two`、`gfx_ps_read_one`、`gfx_ps_read_three`、`gfx_vs_clip`、`gfx_vs_interp_modes`、`gfx_ps_interp_modes`、`gfx_ps_clip` | 插值量的个数与读取方式、`SV_ClipDistance` 与 `SV_CullDistance`、五种插值方式，逐份说明见语料头开头的注释 |
| 像素系统值 | `gfx_ps_coverage`、`gfx_ps_depth`、`gfx_ps_depth_ge`、`gfx_ps_depth_le`、`gfx_ps_coverage_in`、`gfx_ps_sampleindex`、`gfx_ps_stencilref`、`gfx_ps_earlydepth`、`gfx_ps_dualsrc`、`gfx_ps_discard`、`gfx_ps_rtai`、`gfx_ps_vai` | 每份使用一项像素系统值或一种像素着色器的形状。`gfx_ps_rtai` 与 `gfx_ps_vai` 的输入是 `SV_RenderTargetArrayIndex` 与 `SV_ViewportArrayIndex`，翻译时拒绝 |

图形语料的寄存器号都是 0（`b0`、`t0`、`u0`、`s0`）。图形阶段的翻译与拒绝规则见[图形阶段编译](../../gfx-shaders/stage-compile/README.md)。

- `cs_root_cbv` 的常量缓冲是 1 个 `uint`。`cs_root_constants` 的常量缓冲是 4 个 `uint`。
- `cs_limits` 另有 8192 个 `uint` 的 `groupshared`，共 32768 字节。
- `cs_wave` 使用 `WaveActiveSum`、`WavePrefixSum`、`WaveReadLaneAt`、`QuadReadAcrossX`。
- `cs_int64` 对 `uint64_t` 做加、乘与移位。操作数来自原始 UAV，编译时不折成常量。
- `needs_wave_ops` 为 1 时，配对的设备要报告能力查询 1004 的 `WaveOps`（波操作）。
- `needs_int64_ops` 为 1 时，配对的设备要报告能力查询 1004 的 `Int64Ops`（64 位整数运算）。

## 寄存器

| 名字 | b | t | u | 空间 | 配对 |
|---|---|---|---|---|---|
| `cs_empty` | 无 | 无 | 无 | 无 | 空根签名 |
| `cs_entry_cs` | 无 | 无 | 无 | 无 | 空根签名（入口函数名 `cs`） |
| `cs_root_uav_raw` | 无 | 无 | 原始 UAV | 0 | 根 UAV |
| `cs_root_cbv` | 常量缓冲 | 无 | 原始 UAV | 0 | 根 CBV |
| `cs_root_constants` | 常量缓冲 | 无 | 原始 UAV | 0 | 4 个双字的根常量 |
| `cs_table_structured` | 无 | 结构化 SRV | 原始 UAV | 0 | 描述符表 |
| `cs_table_raw` | 无 | 无 | 原始 UAV | 0 | 描述符表 |
| `cs_table_typed` | 无 | 无 | 类型化 UAV | 0 | 描述符表 |
| `cs_table_unbounded` | 无 | 无界结构化 SRV | 原始 UAV | t 为 1，u 为 0 | 描述符表 |
| `cs_counter` | 无 | 无 | 结构化 UAV | 0 | 该 UAV 包含计数器 |
| `cs_limits` | 无 | 无 | 原始 UAV | 0 | 1024×1×1 与 32768 字节 groupshared |
| `cs_wave` | 无 | 无 | 原始 UAV | 0 | 需要 WaveOps |
| `cs_int64` | 无 | 无 | 原始 UAV | 0 | 需要 Int64Ops |
| `cs_static_sample` | 无 | 纹理 SRV | 原始 UAV | 0 | SRV 按描述符表使用，采样器 `s0` 按静态采样器使用 |

名字以 `sm6_` 开头的七份仅使用 `register(u0, space0)` 的原始 UAV，不在上表中。寄存器号都是 0：`b0`、`t0`、`u0`、`s0`。名字以 `cs_root_` 开头的三份按根参数配对。名字以 `cs_table_` 开头的四份按描述符表配对。

## 重新生成

脚本 `gen_dxil_corpus.py` 与 HLSL 在同一目录。手工运行，不进入构建。生成的头文件是 `src/panfrost/d3d12/tests/d3d12_dxil_corpus.h`。

1. 确认 `dxc.exe` 能编译 `cs_6_0`。
2. 在 mesa 源码树运行下面的命令。

```
python -I src\panfrost\d3d12\tests\dxil\gen_dxil_corpus.py --dxc <dxc.exe> --out src\panfrost\d3d12\tests\d3d12_dxil_corpus.h
```

3. 确认标准输出的第一行是 `corpus ok: 144 entries`，进程退出码是 0。

`cs_6_9` 的三份语料只能由 Vulkan SDK 1.4.363.0 的 dxc `1.9.0.5512` 生成，命令另加 `--dxc69 <dxc.exe>`；其余条目仍由 Windows SDK 10.0.26100.0 的 dxc `1.8.2502.11` 生成。缺 `--dxc69` 时脚本跳过 `cs_6_9` 条目、保留头文件里已有的同名条目并打印跳过条数，已有条目的字节不变。规则见[着色器模型 6.9](../../sm6/sm69/design.md)。

脚本再用 `dxc -dumpbin` 核对工作组、资源个数、四条波操作与 64 位加、乘、移位。核对失败时退出码不是 0。标准错误写出着色器名、字段与取值。

`d3d12_dxil_corpus` 的每一项包含名字、种类（0 像素、1 顶点、5 计算）、程序字节、工作组、上表的资源个数、`needs_wave_ops` 与 `needs_int64_ops`。数组下标与 `d3d12_dxil_corpus_id` 相同。

## 程序头

单测名 `D12-DXIL-CONT`，可执行文件 `d3d12_dxil_program_test`，套件 `d3d12`。它随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时，该用例的输出含：

```
cs_empty: kind=5 model=6.0 dxil=0x100 bitcode=864 hash_ok=1
corpus: 144 programs accepted
limits: cs_limits 1024x1x1, 32768 shared bytes accepted
limits: 13 cases, boundaries at 1024/64 threads and 32768 bytes
d3d12_dxil_program_test: PASS (0 checks failed)
```

被测函数是 `d3d12_dxil_program_read`。输入是程序字节、可读字节数、入口类型与 16 字节哈希。

| 用例 | 输入 | 核对 |
|---|---|---|
| 语料 | 语料的 144 份程序（含四份 `sm66_heap_*` 与三份 `sm69_*`），按各自的字节数整段传入。入口类型取语料表记下的种类：计算 5、顶点 1、像素 0 | 全部接受。类型等于语料表的种类，着色器模型等于程序版本低 16 位的主次版本且在 6.0～6.9 之内，位码以 `BC` `C0` `DE` 开头，程序字节数与头里的双字长度一致 |
| cs_empty | 语料里的空函数，888 字节。哈希取开发板实测的 16 字节，从 `0x29` 到 `0xf0` | 程序版本 `0x00050060`，222 个双字，DXIL 版本 `0x100`，位码偏移 16，位码 864 字节。哈希与传入的 16 字节相同 |
| cs_empty 少 1 字节 | 可读字节数为 887 | 拒绝。原因含程序长度超出可读范围 |
| 类型 | 程序版本高 16 位取 0、1、2、3、4、5、13、14、`0xFFF0`、`0xFFFF`。低 16 位为 `0x0060`。入口为 5 | 只有 5 接受。其余拒绝，原因写出类型与入口 |
| 入口 | 像素程序配像素入口；计算程序配像素入口 | 前者接受。后者拒绝 |
| 着色器模型 | 类型为 5。低 16 位取 `0x0051`、`0x0060`、`0x0061`、`0x0065`、`0x0066`、`0x0068`、`0x0069`、`0x006a`，以及位 8 置 1 的 `0x0160` | `0x0060`、`0x0061`、`0x0065`、`0x0066`、`0x0068`、`0x0069` 接受，`model_major` 与 `model_minor` 等于低 16 位的位 7 至 4 与位 3 至 0，调用方的缓冲不变。其余拒绝，原因含 `is outside 6.0 to 6.9` |
| DXIL 版本 | 其余字段合法，版本取 `0x101` | 接受，结果中的版本为 `0x101` |
| 6.9 的程序头 | `sm69_isspecial_f16` 的语料；同一份程序把低 16 位改成 `0x006a`（6.10） | 前者接受，`model_major` 6、`model_minor` 9、`dxil_version` 为 `0x109`；后者拒绝，原因含 `6.9` |
| 可读字节数 | 一份合法计算程序，可读字节数取 0、7、8、24，以及比程序短 1 | 拒绝。0、7、8 为头不可读；24 与短 1 为长度超出可读范围 |
| 程序长度 | 头能读完。以双字计的长度使程序为 0 字节或 8 字节 | 拒绝。长度小于 24 字节的程序头 |
| 长度 24 | 程序为 24 字节，位码声明为 4 字节 | 拒绝。位码超出程序 |
| 位码偏移 | 程序 40 字节，偏移 20，位码 16 字节 | 拒绝。位码超出程序 |
| 魔数 | 末字节为 `0xDF`。合法值是 `0xDE`。另有一份位码长度为 0 | 拒绝。原因写出 `first4`；长度为 0 时 `first4` 为 `absent` |
| 容器有 `DXIL` 部分 | 合成的计算程序，以及 cs_empty，各作为容器的唯一 `DXIL` 部分 | 接受。位码指针落在该部分的数据里，字节与原程序相同 |
| 容器没有 `DXIL` 部分 | 唯一部分的 FourCC 为 `SHEX`，装主版本 6 的令牌流 | 拒绝。原因写出主版本不在 4、5 之内 |
| 容器没有 `DXIL` 部分且有合法令牌流 | 唯一部分的 FourCC 为 `SHEX`，装版本 `0x00050050`、8 个双字的令牌流 | 接受。`bytecode` 为 DXBC，令牌流落在部分数据里 |
| 容器长度 | 总大小比可读字节多 1 | 拒绝 |
| 令牌流 | 前 8 字节是版本 `0x00050051` 与长度，没有 `DXIL` | 接受（交给 [DXBC 容器与签名](../../gfx-shaders/dxbc-container/README.md)的读法）。`bytecode` 为 DXBC、种类 5、模型 5.1、令牌流 32 字节、哈希按原样写入结果 |
| 空指针 | `pShaderCode` 为空；哈希指针为空 | 两种都拒绝。代码为空时仍复制哈希。哈希指针为空时 16 字节保持 0 |
| 上限 | 工作组 (1,1,1)、(1024,1,1)、(1,1,64)、(32,32,1)；共享内存 32768 与 32772。另 (1025,1,1)、(1,1025,1)、(1,1,65)、(32,32,2)、(1024,1024,64) | 前三类接受，(1025,1,1)、(1,1025,1)、(1,1,65)、(32,32,2)、(1024,1024,64) 拒绝；共享内存 32768 接受、32772 拒绝。原因写出越限的那一项的取值与上限 |
| 上限与语料 | 语料 `cs_limits` 的 1024×1×1，共享内存 8192 个 `uint` 共 32768 字节 | 接受，`threads` 为 1024、`shared_bytes` 为 32768 |

拒绝时，哈希指针非空则 16 字节仍写入结果。

## 资源个数

资源的覆盖与个数由翻译时的重映射回调得出，不另做反射。`d3d12_shader_dxil_test`（单测名 `D12-DXIL-NIR`，套件 `d3d12`）核对翻译结果里的个数，与 [DXIL 转 NIR](../dxil-to-nir/testing.md) 同一次运行。通过时输出含：

```
resource counts: 14 programs with resources, counts match the corpus table
resource counts: 5 graphics programs counted by stage
resource counts: cs_root_uav_raw with the empty root signature rejected, counts 0
```

| 用例 | 输入 | 核对 |
|---|---|---|
| 名字不以 `sm6` 开头的计算语料 16 份（名字以 `cs_` 开头的 15 份与 `fp16_cs_packed`） | 每份配同一张根签名：一张描述符表含 `space0` 的 SRV、UAV、CBV 各 4 个寄存器与 `space1` 的无界 SRV，另有一个覆盖 `s0` 的静态采样器 | 翻译成功；`srv` 等于结构化 SRV 与纹理 SRV 之和，`uav` 等于原始、结构化与类型化 UAV 之和，`cbv`、`sampler` 与 `uav_counter` 与语料表一致。其中 14 份有资源。名字以 `sm6_` 开头的七份由着色器模型 6.x 的用例带设备能力翻译并核对个数 |
| 带资源的图形语料 5 份 | `gfx_vs_cbv`、`gfx_ps_cbv`、`gfx_ps_srv`、`gfx_ps_uav`、`gfx_ps_sampler`，配两张可见性为全部阶段的描述符表，覆盖 `t`、`u`、`s`、`b` 的 0～3 号寄存器 | 按各自的阶段翻译成功，`srv`、`uav`、`cbv`、`sampler` 与该份的资源一致 |
| `cs_empty`、`cs_entry_cs` | 同上 | 四项计数都是 0 |
| 没有覆盖的资源 | `cs_root_uav_raw` 配开发板实测的空根签名 | 拒绝，原因含 `class=UAV`、`kind=11 (RAW_BUFFER)`、`space=0, register=0`、`no root parameter covers it`；计数全部清零 |
| 空指针 | 结果指针为空；程序指针为空 | 分别回字面量 `output=NULL`、`program=NULL` |

## 术语

| 术语 | 含义 |
|---|---|
| DXIL 程序 | 从程序头开始的着色器代码。运行时把它传入驱动 |
| DXBC 容器 | `dxc` 写出的容器。其中 `DXIL` 部分的数据是 DXIL 程序 |
| 工作组 | HLSL `numthreads` 的三个维度 |
