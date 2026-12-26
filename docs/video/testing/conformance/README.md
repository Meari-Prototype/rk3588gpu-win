---
id: VID-TEST-CONF
title: 一致性码流测试
paths:
  - mesa/tests/vdecprobe/vdecprobe_conf.h
  - mesa/tests/vdecprobe/vdecprobe_conflegacy.h
  - mesa/tests/vdecprobe/vdecprobe_webm.h
  - mesa/tests/vdecprobe/vdecprobe_av1.h
  - mesa/tests/vdecprobe/vdecvecgen_vp9.h
  - mesa/tests/vdecprobe/vdecprobe_confrun.h
  - mesa/tests/vdecprobe/vdecprobe_d3d11_conf.h
  - mesa/tests/d3d12probe/d3d12probe_vconf.h
  - mesa/tests/d3d12probe/d3d12probe_vpure.h
  - mesa/tests/vdecprobe/vdecprobe_test.c
  - mesa/tests/vdecprobe/vdecprobe_test_conf_priv.h
  - mesa/tests/vdecprobe/vdecprobe_test_conf.c
  - mesa/tests/vdecprobe/vdecprobe_test_confseq.c
  - mesa/tests/vdecprobe/vdecprobe_test_confbuild.c
  - mesa/tests/vdecprobe/vdecprobe_test_legacy.c
  - mesa/tests/build-tests.ps1
---
# 一致性码流测试

按帧 MD5 对照的一致性码流运行器：把一段磁盘上的码流解成帧，按输出次序逐帧算 MD5，与逐帧清单或整段摘要对照。

本目录写一致性码流测试的公共层。它由三个函数头组成：`vdecprobe_conf.h` 定逐帧 MD5 的口径、期望的读入与对照、容器嗅探与段名；`vdecprobe_webm.h` 把 WebM 容器拆成所选轨道的帧；`vdecprobe_conflegacy.h` 把 MPEG-1/2 的基本流建成段、定它的输出次序，并把整段 I420 YUV 参照逐帧比出来。三个头都不访问设备、不建窗口，由解码探针与向量生成器包含，不单独编译。

各头的表与缓冲都在用时向堆申请，由本头的函数释放，调用方用完即调：

- `vdecprobe_conf.h`：只在 `VdcLoadFrameList` 读到非空逐帧清单时 `malloc` 一张表，由 `VdcFrameListFree` 释放。
- `vdecprobe_webm.h`：块表与帧表按需 `realloc`，由 `VdwWebmFree` 释放。
- `vdecprobe_conflegacy.h`：建段的图像、帧与子段表按需 `realloc`（`VclGrow`），由 `VclM2Free` 释放；参照的三个缓冲与文件句柄由 `VclRefOpen` 的 `malloc` 与 `fopen` 取得，`VclRefClose` 释放并关闭；整段摘要的缓冲由 `VclHashBegin` 的 `malloc` 取得，`VclHashFree` 释放。另在建段时用一个函数内的静态 `VLM2_PIC`（含 8192 项片表），不来自堆，也不由调用方释放。

解码本身、五条判据、各格式的语法解析与拒绝原因码归[解码探针](../vdecprobe/README.md)。

## 职责

- 逐帧 MD5：把一帧的亮度与色度按 I420 的 Y、U、V 三个平面送进 MD5，同一份字节同时送进整段上下文；三种输出布局（NV12、P010、RK 紧凑 10 位）换成同一个口径，8 位每样本 1 字节、10 位每样本 2 字节小端、值不左移。
- 对照：读逐帧清单与整段摘要，按输出次序逐帧比对，给出输出帧数、期望帧数、第一张错帧、这张帧的摘要在期望表里第一次出现的位置（次序线索），以及整段算得的摘要与是否相符。
- 容器嗅探与段名：按内容认出 IVF、WebM 与 Annex B；段名取文件名去掉扩展名。
- WebM 最小拆包：EBML 头、Segment、Tracks（轨道号、类型、CodecID）、Cluster 的 SimpleBlock；选 `V_VP9` 的轨道，按时间序给出帧。
- 旧格式（MPEG-1/2 与 MPEG-4 Part 2）：按起始码把基本流建成段（MPEG-1/2 的图像与帧，MPEG-4 的 VOP，各带子段），输出次序照 H.262 第 6.1.1.11 节；参照是整段 I420 YUV，判据是块和的容差，与内置向量的 MPEG 各组同一口径。

## 边界

- 解码、提交、栅栏与五条判据归[解码探针](../vdecprobe/README.md)。本模块只算摘要与判对照，不建视频上下文、不读写设备。
- MPEG-1/2 与 MPEG-4 Part 2 不逐样本对照：反变换只规定精度（ISO/IEC 13818-2 附录 A），逐样本判据会把合规的硬件判成失败，因此这两类格式只判块和的容差，理由见[设计](design.md)的「旧格式的参照与判据」。
- 码流的语法、按帧的切分与拒绝原因码归各格式的解析头与[解码寄存器库](../../decode-regs/README.md)；本模块只认容器，不改码流字节。
- 码流与参照的来源、许可与校验值写在各下载目录的 `SOURCE.md`、`SOURCE.txt`，本模块不写它们的副本。

## 怎样运行一组

三个脚本在 `tools\vconf\`，依次运行：生成运行清单、逐段运行、对照预期清单归类。路径按仓库的实际位置改。

```
pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -OutDir <输出目录>
pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode scan -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteDir <输出目录> -WorkDir <工作目录>
pwsh -NoProfile -File tools\vconf\compare-vconf.ps1 -Results <工作目录>\results.tsv
```

- 第一条命令读上游套件定义与本机的码流目录，写运行清单 `suite.tsv`；`-PackTo <目录>` 换成把码流与清单拷成一个套件包，供开发板使用。
- 第二条命令按清单每段起一个进程，结论追加到 `<工作目录>\results.tsv`；中断后原样再运行，已有结果的段跳过。开发板上的解码方式把 `-Mode` 换成 `decode`、`-Exe` 换成开发板上的程序。
- 同一份清单也可以经系统的 D3D11 视频接口解码：`-Mode d3d11`，`-Exe` 仍是 `vdecprobe.exe`，每段命令多一项 `-via d3d11`（帧循环与后端见[设计](design.md)的「后端与共用的帧循环」）。开发板上缺省用本驱动的适配器；电脑上核对探针本身时用 `-ExtraArgs` 指定别的显卡，各项原样附在每段命令的末尾：

  ```
  pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d11 -Exe mesa\tests\out\x64\vdecprobe.exe -SuiteFile <输出目录>\suite.tsv -Root ext-src -WorkDir <工作目录> -ExtraArgs '-anyadapter'
  ```

  `-anyadapter` 用系统缺省的硬件适配器；换另一块显卡时给 `-ExtraArgs '-anyadapter','-Luid','<高>:<低>'`，LUID 取 `vdecprobe.exe -d3d11caps -anyadapter` 输出里 `adapter[<n>]:` 一行的 `luid=`（每次开机可能变化）。
- 经 D3D12 视频接口解码：`-Mode d3d12`，`-Exe` 换成 `d3d12probe.exe`，每段命令多一项 `-via d3d12`（后端见[设计](design.md)的「D3D12 后端」）。开发板上缺省用第一个本驱动的适配器，不必设环境变量（D3D12 用户态驱动缺省打开）；电脑上用别的显卡时给 `-ExtraArgs '-Luid','<高>:<低>'`，LUID 取 `d3d12probe.exe -caps` 输出里 `D12P-ADAPTER` 一行的 `luid=`：

  ```
  pwsh -NoProfile -File tools\vconf\run-vconf.ps1 -Mode d3d12 -Exe mesa\tests\out\x64\d3d12probe.exe -SuiteFile <输出目录>\suite.tsv -Root ext-src -WorkDir <工作目录> -ExtraArgs '-Luid','<高>:<低>'
  ```

  别的显卡上宽或高小于 196 的子段不建对象、记 `unsupported`（该段在一块显卡上建小尺寸的解码器堆时设备被移除）。
- 第三条命令对照入库的预期清单 `vconf-expect.txt` 归类，末行 `COMPARE-VCONF: OK` 或写出意外结果的个数。
- 参数、`suite.tsv`、`results.tsv` 与 `vconf-expect.txt` 的列与行形见[接口](reference.md)的「套件清单」「运行脚本」「预期清单与比对」三节；取法与理由、与寄存器对照测试台的分工见[设计](design.md)的「运行脚本与预期清单」一节。
- 只取一组时给 `-Names <名单文件>`（每行 `<套件>/<段名>`，`#` 起到行尾是注释），或给 `-Suite <套件名>` 点名。仓库里有四份这样的名单：`tools\vconf\vconf-argon-subset.txt` 是 Argon profile 0 里扫描为 `ok` 的 127 段，供认证阶段整组运行；`tools\vconf\vconf-smoke-argon.txt` 是开发板短判据的十五段，判据见[测试](testing.md)的「开发板短判据（Argon）」；`tools\vconf\vconf-smoke-legacy.txt` 是旧格式与 JPEG 的开发板短判据十九段，判据见[测试](testing.md)的「开发板短判据（旧格式与 JPEG）」；`tools\vconf\vconf-smoke-via.txt` 是经后端解码的补充名单八段，与 `vconf-smoke.txt` 一起以 `decode` 与 `d3d11`、`decode` 与 `d3d12` 各运行一遍，判据见[测试](testing.md)的「开发板短判据（D3D11 后端）」与「开发板短判据（D3D12 后端）」。四条命令只差名单与套件包的目录：

  ```
  pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-argon-subset.txt -PackTo <输出目录>\vconf-argon-subset
  pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-argon.txt -PackTo <输出目录>\vconf-smoke-argon
  pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-legacy.txt -PackTo <输出目录>\vconf-smoke-legacy
  pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -Names tools\vconf\vconf-smoke-via.txt -PackTo <输出目录>\vconf-via
  ```

- JPEG 的两个套件没有上游套件定义，按名单文件 `tools\vconf\vconf-jpeg.txt` 取（一行 `<套件><TAB><相对 ext-src 的路径>`，`#` 起到行尾是注释，段名取文件名去掉扩展名）。名单与生成套件包的命令见[测试](testing.md)的「电脑扫描读数」与[接口](reference.md)的「套件清单」。

- AV1 的 `.obu` 有两种封装（附录 B 与第 5.2 节的低开销格式），扩展名相同，探针不猜：封装写在来源表的 `Obu` 列，生成清单时原样写进 `suite.tsv` 的 `obu` 列，运行脚本再按这一列给探针 `-obu`。单独运行探针时同样要写，例如 `vdecprobe.exe -scan -av1 -file <码流> -obu annexb`；两个取值与用法见[接口](reference.md)的「`-scan` 的用法」与「来源表 `vconf-sources.psd1`」。

## 代码位置

| 内容 | 位置 |
|---|---|
| 公共层：摘要与对照、容器嗅探、段名 | `mesa/tests/vdecprobe/vdecprobe_conf.h` |
| MPEG-1/2 文件码流的建段、输出次序、整段 YUV 参照的逐帧比较 | `mesa/tests/vdecprobe/vdecprobe_conflegacy.h` |
| WebM 最小拆包 | `mesa/tests/vdecprobe/vdecprobe_webm.h` |
| IVF 任意 fourcc 的文件头与帧表 | `mesa/tests/vdecprobe/vdecprobe_av1.h` 的 `VpaIvfParseFourCc`、`VpaIvfParseFramesFourCc` |
| 生成器的接线（读文件、调拆包、打印摘要行） | `mesa/tests/vdecprobe/vdecvecgen_vp9.h` 的 `Vp9LoadWebm` |
| 经后端解码的共用帧循环（建段到 `CONF` 行） | `mesa/tests/vdecprobe/vdecprobe_confrun.h` |
| D3D11 后端与 `-via d3d11` 的入口 | `mesa/tests/vdecprobe/vdecprobe_d3d11_conf.h` |
| D3D12 后端与 `-via d3d12` 的入口 | `mesa/tests/d3d12probe/d3d12probe_vconf.h`；profile 映射、小尺寸护栏与读回交帧的纯逻辑在 `d3d12probe_vpure.h` |
| 单元测试 | 骨架 `mesa/tests/vdecprobe/vdecprobe_test.c` 调 `VdtRunConf`/`VdtRunConfSeq`/`VdtRunConfBuild`/`VdtRunLegacy`；`conf-*` 一组在 `vdecprobe_test_conf.c`、`vdecprobe_test_confseq.c`、`vdecprobe_test_confbuild.c`（共用头 `vdecprobe_test_conf_priv.h`），旧格式组在 `vdecprobe_test_legacy.c` |
| 构建 | `mesa/tests/build-tests.ps1` 的程序表；两个头由 `vdecprobe_test` 与 `vdecvecgen_vp9.h` 包含 |

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `vdecprobe_test` 的 `conf-*` 一组 | 逐帧 MD5 的口径与三种布局、对照规则、容器嗅探、WebM 拆包、旧格式建段与输出次序 | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vdecprobe,vdecprobe_test,vdecvecgen -Src mesa\src\mesa-26.0.8`，构建脚本编完即运行 |
| L2 | `tools\vconf\` 三脚本 | 清单生成、逐段运行与预期清单归类 | `pwsh -NoProfile -File tools\vconf\new-vconf-suite.ps1 -ExtSrc ext-src -OutDir <输出目录>`，再运行 `run-vconf.ps1` 与 `compare-vconf.ps1` |
| L3 | `VID-TEST-CONF:parse-fix`、`argon-smoke`、`legacy-smoke`、`d3d11-smoke`、`d3d12-smoke`、`rerun` | 开发板短判据；`rerun` 判运行脚本原样再运行一次不重跑、不改结果文件 | `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VID-TEST-CONF:parse-fix` |

## 本目录的文件

| 文件 | 内容 |
|---|---|
| [design.md](design.md) | 公共层由哪几部分组成、逐帧 MD5 的口径与三种布局的换算、对照规则、容器嗅探与段名、WebM 拆包认的元素、旧格式的参照与判据、MPEG-1/2 与 MPEG-4 Part 2 的分帧与输出次序、JPEG 文件、运行脚本与预期清单的取法、设计选择 |
| [reference.md](reference.md) | 公共层的结构、函数与原因码；三种布局的字节排法；逐帧清单与官方整段 MD5 的行形；WebM 元素 ID 表；`-mpeg1 -file`、`-mpeg2 -file` 与 `-mpeg4 -file` 的用法；来源表的键与两种新布局、`suite.tsv` 的 `ref` 列 |
| [testing.md](testing.md) | 单元测试的用例、输入与期望值（含旧格式的参照比较、MPEG-1/2 与 MPEG-4 Part 2 的文件建段），构建与运行方法 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[视频引擎与调度](../../engine/README.md)（`VID-ENG`）
被依赖：无
<!-- docs-tree:deps:end -->
