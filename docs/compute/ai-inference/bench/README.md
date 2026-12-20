---
id: CMP-AI-BENCH
title: 板上基准与对照
paths:
  - mesa/tests/vkperf/vkperf.c
  - mesa/tests/tools/spv2h.py
  - mesa/tests/vkperf/build-linux.sh
  - mesa/tests/build-tests.ps1
---
# 板上基准与对照

用 vkperf 在开发板的 Windows 与 Armbian 上量 GPU 的算力、带宽、派发与提交开销，并对照两个系统的读数；另写着色器转储与电脑上的重放怎样取、怎样判读。

## 职责

- 负责：vkperf 对 GPU 原始能力的测量与子组运算的结果核对，两个系统的读数对照。
- 负责：着色器转储（`PAN_NIR_DUMP_DIR`）、转储工具 `panvk_spv_to_pnir` 与重放工具 `pan_nir_replay` 的用法与判读。
- 不负责：Vulkan 驱动的编译问题与修复，归计算性能修复（`CMP-AI-PERF`）。

## 组成

| 微模块 | 文档号 | 职责 | 代码 |
|---|---|---|---|
| vkperf 的设备与对象 | `CMP-AI-BENCH-VDEV` | 加载 Vulkan 加载器、选设备、读子组与特性、建管线与缓冲 | `mesa/tests/vkperf/vkperf.c` 的 `load_vulkan`、`init_device`、`init_objects`、`print_memory_types`、`cleanup` |
| vkperf 的命令、计时与开销 | `CMP-AI-BENCH-VTIME` | 用 GPU 时间戳计时、把次数校准到目标时间、量空派发与空提交的开销 | `vkperf.c` 的 `cmd_begin`、`cmd_submit`、`scale_count`、`test_dispatch`、`test_submit`、`main`，着色器 `empty.comp` |
| vkperf 的算力与带宽 | `CMP-AI-BENCH-VCALC` | 测量 FP32、FP16、8 位点积的算力与读写拷贝带宽，把读带宽按读取宽度与工作组大小拆开 | `vkperf.c` 的 `test_compute`、`test_bandwidth`、`test_probe`、`run_bw_once`，着色器 `fma32.comp`、`fma16.comp`、`dot8.comp`、`read.comp`、`read32.comp`、`read16.comp`、`write.comp` |
| vkperf 的子组核对与归约计时 | `CMP-AI-BENCH-VSG` | 逐个核对子组运算的结果，测量一次 `subgroupAdd` 归约的耗时 | `vkperf.c` 的 `verify_subgroup`、`test_subgroup`，着色器 `subgroup.comp` |

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/vkperf/vkperf.c` | GPU 原始能力测量（1305 行） |
| `mesa/tests/vkperf/*.comp` | 9 个计算着色器源码，用 glslc 编成 SPIR-V，再由 `mesa/tests/tools/spv2h.py` 生成 `*_spv.h` |
| `mesa/tests/vkperf/build-linux.sh` | 在 Armbian 上编译 vkperf 的脚本 |
| `mesa/tests/build-tests.ps1` | Windows 上编译测试程序的脚本，vkperf 与其余测试程序一起编 |

## 排障

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `Searching for ICD drivers named C:` 加上被截断的路径，应用找不到指定的驱动（例如 `llama-bench` 改用 CPU 后端） | ICD 清单是 JSON，`library_path` 里的反斜杠写成单个反斜杠时，加载器把 `\r` 一类当成转义 | 用 `VK_LOADER_DEBUG=driver` 重新运行，看标准错误里的驱动名 | 反斜杠写成 `\\`（开发板实测） |
| 设了 `VK_DRIVER_FILES` 仍加载到已安装的驱动 | SSH 会话是 High 完整性，Vulkan 加载器在 High 完整性下忽略该变量 | 看 `VK_LOADER_DEBUG=driver` 输出里加载的 DLL 路径 | 复制当前令牌并降到 Medium 完整性，再用它启动程序，见 [testing.md](testing.md) 的"在开发板上用指定的 Vulkan 驱动运行" |
| `bash: $'\r': command not found` | `.sh` 文件是 CRLF 换行。若工作区开启了 `core.autocrlf`，检出的 `.sh` 副本可能是 CRLF | 比对文件里是否有 `\r` | 将脚本转为 LF 换行；vkperf 目录另有 `.gitattributes` 给本目录的 `*.sh` 定了 LF |
| `vkperf -t` 只执行到第一个测试 | cmd 把逗号当成参数分隔符 | 看输出的 `tests` 一项 | 测试列表用加号分隔，例如 `-t probe+subgroup` |
| 不传入特化数据时读带宽测量出 3.5 TB/s | 只写 `local_size_x_id`、不写 `local_size_x` 时，glslang 把那个特化常量的缺省值编成 1；`vkperf.c` 按 `LOCAL_SIZE=256` 算派发组数，于是只派了应派线程的 1/256、只读整块缓冲的 1/256，带宽仍按整块算才量出 3.5 TB/s（驱动按规范用缺省值，不是驱动的错） | 比对 `INFO: pipeline <名> (local size <n>)` 行与着色器里写的工作组大小 | 四个 `.comp` 同时写静态缺省值与 id（256/256/256/64）；`vkperf` 另仍显式传入特化常量（两条路给出同一个工作组大小），见 `mesa/tests/vkperf/vkperf.c` 的 `init_objects` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[Vulkan 命令执行](../../../vulkan/commands/README.md)（`VK-CMD`）、[rusticl Windows 移植](../../rusticl-win/README.md)（`CMP-RCL`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [design.md](design.md)：vkperf 的计时与校准、各微模块的工作原理与设计选择。
- [reference.md](reference.md)：vkperf 的选项与 `RESULT` 行、测速用的环境变量、着色器转储的格式、转储工具与重放工具的输出与拒绝原因。
- [testing.md](testing.md)：vkperf 的运行步骤与结果、两个系统的对照、着色器转储与重放的步骤、单测与验证记录。
