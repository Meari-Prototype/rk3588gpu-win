---
id: VID-TEST-ORCL
title: 寄存器对照测试台
paths:
  - mesa:src/mesa/main/version.h
  - mesa/tests/regoracle/build-regoracle.ps1
  - mesa/tests/regoracle/mpp-sources.txt
  - mesa/tests/regoracle/mppwin/mppwin.c
  - mesa/tests/regoracle/mppwin/os_layer.c
  - mesa/tests/regoracle/rofake_plat.c
  - mesa/tests/regoracle/rofake_dev.c
  - mesa/tests/regoracle/regoracle_mpp.c
  - mesa/tests/regoracle/regoracle_streams.c
  - mesa/tests/regoracle/regoracle_cmp.c
  - mesa/tests/regoracle/regoracle_known.h
  - mesa/tests/regoracle/regoracle_layout.h
  - mesa/tests/regoracle/regoracle.c
  - mesa/tests/regoracle/regoracle.h
---
# 寄存器对照测试台

电脑上编 MPP 的解析器与 HAL，同一码流逐寄存器比较；MPP 不进仓库。

- 文档状态：已写平台事实、设计、接口与测试。

本目录写寄存器对照测试台。它在电脑上用本项目的工具链编译 MPP 的解码栈（MPP 的源文件不改、不打补丁），经假平台与设备替身让 MPP 自己解内置的 58 段码流，把 MPP 的 HAL 写出的寄存器与本项目寄存器库的写表逐帧逐寄存器比较；覆盖六个解码单元中的四个（VDPU381、VDPU981、VDPU121、rkjpegd）。同一套底座另编 MPP 的编码栈（MPI、码率控制、VEPU580 的 H.264 与 HEVC 两个 HAL、VEPU2 的 JPEG 编码 HAL），按编码探针各段的配置以固定 QP 或固定质量编同一份图样，比 VEPU580 与 VEPU121 的编码写表。MPP 的源文件只在编译时从 `ext-src/rockchip-mpp` 读，本仓库不存它的代码。

## 用途

- 给寄存器库的写表补上第二类期望值：不只靠参考脚本按公式算、也不只靠解码探针冻结的库输出，而是让 MPP 自己的解析器与 HAL 对同一码流计算写表。
- 覆盖 VEPU580 的 H.264 编码与 HEVC 编码写表：同一套假平台、设备替身与 MPI 驱动让 MPP 的编码栈按固定 QP 编编码探针的图样，把 MPP 的编码 HAL 写出的 H.264 的 1,341 个可写偏移与 HEVC 的 1,419 个可写偏移与本项目编码寄存器库的写表逐帧比较。
- 覆盖 VEPU580 的 ROI 段与两块 ROI 配置块：编码探针的 `-rdump` 按相对与绝对两种 QP 图各编两帧（1920×1080、帧 QP 30、相对 −6、绝对 22），把每帧写表的 `0x02C8`、`0x02CC`、`0x0300` 的 `roi_en`、`0x0390` 的 `roi_qp_en` 与八个区的 QP 上下限（`0x1030`～`0x103C`）逐寄存器比较，并把两块配置块（`roi_base`、`roi_qp`）逐字节比较。
- 覆盖 VEPU121 JPEG 编码的写表：MPP 的 JPEG 编码器与 VEPU2 的 JPEG 编码 HAL 按质量 90 编同一份 NV12 图样，把它的 184 个可写偏移与本项目 JPEG 编码寄存器库的写表逐帧比较。MPP 在 RK3588 上把大于 1280×720 的图分给四个核，四段的四个作业与小于这一尺寸的不分段作业各比一次。
- 除逐寄存器比较外，还逐字节比较每一帧的私有表（解码器写给硬件读的表），并比较地址寄存器在两边缓冲里的偏移：两边的缓冲划分不同，私有表与地址偏移正是布局差别最容易藏住的地方。
- 对照查出的差异按寄存器库的文档分成"有意不同"（已知差异表）、"取调用方的布局"（布局表）与"未解释"三类；未解释的差异要么是寄存器库的缺陷，要么是缺文档或两边输入不同，逐条查明后改库、改文档或改比较口径。
- 除内置的 58 段之外，另对磁盘上的一致性码流运行同一套比较：解码探针逐帧写表，对照台按容器（Annex B、IVF、WebM）读码流文件，按 `conf-oracle-list.txt` 的 75 份逐份汇总，末行 `CONF-ORACLE …`。码流只在 `ext-src` 下只读，本仓库不存。

## 边界

- 本程序不改寄存器库与解码探针：两者都被只读引用，差异在输出里列出，修正在寄存器库或比较口径里另做。
- ROI 只比固定 QP、1920×1080、QP 调整（不含强制帧内与运动矢量），矩形只有两种（与 64 对齐的 P 与只与 16对齐的 Q），绝对 QP 为 0 的块、码率控制开着的 ROI 与别的尺寸都不比。
- 编码一侧只比固定 QP 与固定质量（JPEG 的 90）：H.264 比编码探针七段中的六段、HEVC 比六段中的五段，`intra_352x288` 与 `hevc_intra_352x288` 不比（MPP 把帧内帧恒定为 IDR 帧，两段里的非 IDR 帧内帧没有对应的作业）；JPEG 编码只比 NV12、不旋转的两种写法（四段与不分段），`jpege_single_1920x1080` 那一份不分段的 1920×1080 不比（MPP 在 RK3588 上把大于 1280×720 的图一律分成四段，没有对应的 MPP 作业）；码率控制（CBR、VBR）不比。
- 不上板、不进驱动包、不进测试包。本程序只在电脑上运行，只编 x64。
- 不在 `ext-src` 下写任何文件：MPP 的源码只作编译输入，产物写在 `mesa/tests/out/regoracle-x64/`。

## 代码位置

| 内容 | 位置 |
|---|---|
| 构建脚本：参数、MPP 提交核对、`version.h`、编译、PE 核对与构建记录 | `mesa/tests/regoracle/build-regoracle.ps1` |
| MPP 的编译输入清单（按目录分组，由人维护） | `mesa/tests/regoracle/mpp-sources.txt` |
| POSIX 替身头：与 Linux 头同名，只有声明、类型与常量 | `mesa/tests/regoracle/mppwin/` |
| POSIX 接口、文件与 Linux 系统调用的失败桩、线程与时钟 | `mesa/tests/regoracle/mppwin/mppwin.c` |
| MPP 的 OS 层：内存、环境变量与日志 | `mesa/tests/regoracle/mppwin/os_layer.c` |
| 假平台、运行时、假分配器、环形缓冲与编码、后处理的桩 | `mesa/tests/regoracle/rofake_plat.c` |
| 设备替身与捕获：寄存器镜像、写表快照、完成状态回填 | `mesa/tests/regoracle/rofake_dev.c` |
| MPI 无线程驱动：按段运行 MPP、取包与 EOS | `mesa/tests/regoracle/regoracle_mpp.c` |
| 段表与分包：解码 58 段与编码二十段（H.264 九段、HEVC 八段、JPEG 三段，其中 ROI 四段） | `mesa/tests/regoracle/regoracle_streams.c` |
| 比较器：读入 `-dump`、对齐、分类、逐段汇总 | `mesa/tests/regoracle/regoracle_cmp.c` |
| 已知差异表：单元、格式、偏移、掩码、附加条件、标识、理由与出处 | `mesa/tests/regoracle/regoracle_known.h` |
| 布局表：取调用方布局的字段、核对规则、标识、理由与出处 | `mesa/tests/regoracle/regoracle_layout.h` |
| 入口、参数与 `-selftest` | `mesa/tests/regoracle/regoracle.c`、`mesa/tests/regoracle/regoracle.h` |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `regoracle -selftest` | 242 项自测：段表、比较口径、已知差异与布局表 | `pwsh -NoProfile -File mesa\tests\regoracle\build-regoracle.ps1 -Mpp ext-src\rockchip-mpp`，再运行 `mesa\tests\out\regoracle-x64\regoracle.exe -selftest` |
| L2 | `-ours` 与清单运行 | 内置 58 段与磁盘码流的逐寄存器比较，未解释差异为 0 | `mesa\tests\out\regoracle-x64\regoracle.exe -ours <dump-mem>`、`run-conf-oracle.ps1` |

本程序只在电脑上运行，不上板、没有切片。

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [platform.md](platform.md) | MPP 的外部事实：设备接口、芯片识别、HAL 与解析器的登记、Windows 上的 OS 层、分配器、构建时写的 `version.h`、`_WIN32` 分支与在 clang-cl 下编译的结论 |
| [design.md](design.md) | 程序结构、翻译单元的划分、POSIX 替身与 OS 层、假平台与设备替身、MPI 驱动、段表、比较口径与布局字段、已知差异与设计选择 |
| [reference.md](reference.md) | 构建脚本的参数与产物、`regoracle.exe` 的用法与各行形、已知差异表与布局表的格式、段表与退出码 |
| [testing.md](testing.md) | 自测命令、自测检查项、当前读数与各项命中、未解释差异的判读 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->
