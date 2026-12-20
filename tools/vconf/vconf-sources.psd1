# vconf-sources.psd1：一致性码流的来源表，供 new-vconf-suite.ps1 生成运行清单。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
#
# 每个套件一项，十一项字段（Obu、SrcPrefix、Ext、YuvRef 可以缺省）：
#   Suite      套件名，等于上游套件定义顶层的 name；名单型套件（Layout 为 list）没有上游定义，按名单文件的写入。
#   Json       上游套件定义，相对 <ExtSrc>\fluster\test_suites\；
#              Layout 为 list 时是名单文件，相对本脚本目录（可以给绝对路径），格式见下。
#   Group      探针的格式组参数，取值 -h264、-hevc、-vp9、-av1、-mpeg2、-mpeg4、-vp8、-jpeg 之一。
#   Root       码流目录，相对 <ExtSrc>。可以是数组：Layout 为 iso 时按次序找（同名文件在两个 Root 下都命中记 ambiguous）。
#              Layout 为 list 时不用这一项。
#   Layout     码流的存放方式：tree 是每个测试项一个包目录、码流在包目录下的任一层；
#              flat 是全部码流平铺在 Root 下；path 是码流就在 <Root>\<input_file>，即上游的包内路径；
#              iso 是按上游 source 的 URL 找解出的件（见下）；list 是按名单文件一行一个文件。
#   SrcPrefix  上游 source 的 URL 前缀，Layout 为 iso 时要用：URL 去掉这个前缀之后就是解出目录里的相对路径。
#   Ext        打包时的扩展名（.m2v、.m4v），Layout 为 iso 时要用：包里的码流按 <段名><Ext> 命名。
#   YuvRef     参照 YUV 的目录，相对 <ExtSrc>：参照是 <YuvRef>\<段名>.yuv。没有参照的套件写空或省略。
#   Obu        给探针的 -obu 取值：annexb 是附录 B（长度前缀的时间单元与帧单元），section5 是低开销格式，
#              空表示不给 -obu（IVF 与 Matroska 按文件头认）。可以缺省，缺省按空处理。
#   FrameMd5   有没有逐帧清单（码流文件后加 .md5）。为真时清单取 <码流路径>.md5，不在时运行清单的 md5 列留空。
#   WholeMd5   给不给探针 -md5all，取值取上游的 result。三个 Argon 合规套件与原有的六个套件为真；
#              Argon 的错误套件为假：上游的 result 是空串，有意不比整段摘要。
#              AV1 的整段 MD5 口径已在开发板上核对：两段 8 位码流（av1-1-b8-01-size-226x226、
#              av1-1-b8-02-allintra）在开发板上算得的整段 MD5 与上游的 result 相同。
#
# 码流文件名取上游 input_file 的最后一段：tree 布局在 <Root>\<Suite>\ 下递归找同名文件（不分大小写），
# 必须恰好一个；flat 布局直接取 <Root>\<文件名>；path 布局直接取 <Root>\<input_file> 那一个文件；
# iso 布局按 source 找（.gz 是解出的那一个文件，.zip 与 .tgz 是解出的包目录下 input_file 末段的唯一文件）。
# 找不到记 missing，多于一个记 ambiguous，两种都写进运行清单并在末行计数。
# 码流的完整性由各码流目录的 MANIFEST.tsv 负责，本表不写校验值。
@{
  Suites = @(
    @{ Suite = 'JVT-AVC_V1';          Json = 'h.264\JVT-AVC_V1.json';           Group = '-h264'; Root = 'jvt-conformance-full\extracted'; Layout = 'tree'; Obu = '';        FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'JVT-FR-EXT';          Json = 'h.264\JVT-FR-EXT.json';           Group = '-h264'; Root = 'jvt-conformance-full\extracted'; Layout = 'tree'; Obu = '';        FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'JCT-VC-HEVC_V1';      Json = 'h.265\JCT-VC-HEVC_V1.json';       Group = '-hevc'; Root = 'jctvc-conformance\extracted';   Layout = 'tree'; Obu = '';        FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'VP9-TEST-VECTORS';    Json = 'vp9\VP9-TEST-VECTORS.json';       Group = '-vp9';  Root = 'libvpx-vp9-full';                Layout = 'flat'; Obu = '';        FrameMd5 = $true;  WholeMd5 = $true }
    @{ Suite = 'VP9-TEST-VECTORS-HIGH'; Json = 'vp9\VP9-TEST-VECTORS-HIGH.json'; Group = '-vp9'; Root = 'libvpx-vp9-full';                Layout = 'flat'; Obu = '';        FrameMd5 = $true;  WholeMd5 = $true }
    @{ Suite = 'AV1-TEST-VECTORS';    Json = 'av1\AV1-TEST-VECTORS.json';       Group = '-av1';  Root = 'aom-av1-full';                   Layout = 'flat'; Obu = '';        FrameMd5 = $true;  WholeMd5 = $true }
    # Argon 的四个套件：码流是 .obu，附录 B 与低开销格式的扩展名相同，封装由 Obu 给出。
    # 段名在 CORE 与 NON-ANNEX-B 之间重复（test27 两边都有、内容不同），结果与预期清单都以 <Suite>/<name> 为键。
    @{ Suite = 'AV1-ARGON-PROFILE0-CORE-ANNEX-B';   Json = 'av1\AV1-ARGON-PROFILE0-CORE-ANNEX-B.json';   Group = '-av1'; Root = 'argon-av1-streams\extracted'; Layout = 'path'; Obu = 'annexb';   FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'AV1-ARGON-PROFILE0-NON-ANNEX-B';    Json = 'av1\AV1-ARGON-PROFILE0-NON-ANNEX-B.json';    Group = '-av1'; Root = 'argon-av1-streams\extracted'; Layout = 'path'; Obu = 'section5'; FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'AV1-ARGON-PROFILE0-STRESS-ANNEX-B'; Json = 'av1\AV1-ARGON-PROFILE0-STRESS-ANNEX-B.json'; Group = '-av1'; Root = 'argon-av1-streams\extracted'; Layout = 'path'; Obu = 'annexb';   FrameMd5 = $false; WholeMd5 = $true }
    @{ Suite = 'AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B'; Json = 'av1\AV1-ARGON-PROFILE0-ERROR-NON-ANNEX-B.json'; Group = '-av1'; Root = 'argon-av1-streams\extracted'; Layout = 'path'; Obu = 'section5'; FrameMd5 = $false; WholeMd5 = $false }
    # 旧格式与 JPEG 的六个套件。
    # MPEG-1/2 与 MPEG-4 Part 2 按上游 source 的 URL 找解出的件：URL 去掉 SrcPrefix 之后就是解出目录里的相对路径。
    # 参照是 FFmpeg 解出的整段 I420 YUV，探针的 -yuvref 用它；MPEG-1/2 套件里有六段 MPEG-1 语法，格式组仍是 -mpeg2。
    # 但 MPEG-4 的 AdvancedSimpleProfile 是例外：参照改用 14496-5 的参考软件（Amd 5、Microsoft v2.5）解出的整段 I420，
    # 因为开发板在场 direct 上与参考软件一致（块和之差最多 6、24 块相同）、与 FFmpeg 差 2899 块；做法与读数见
    # conformance/testing.md 的「场 direct 的参照」。SimpleProfile 不换：nok_720p 参考软件解不出，另两段是 unsupported。
    # MPEG-2 套件的码流分散在两个目录（38 段在 iso-13818-4-video、5 段长版在 iso-13818-4-video-long），Root 是数组。
    # 套件里码流文件名重复（三段 bit_stream、两段 conf4.bit），段名不重，包里按 <段名><Ext> 命名。
    @{ Suite = 'MPEG2_VIDEO-MAIN';    Json = 'mpeg2v\MPEG2_VIDEO-MAIN.json';    Group = '-mpeg2'; Root = @('iso-13818-4-video\extracted', 'iso-13818-4-video-long\extracted'); Layout = 'iso'; SrcPrefix = 'https://standards.iso.org/ittf/PubliclyAvailableStandards/ISO_IEC_13818-4_2004_Conformance_Testing/'; Ext = '.m2v'; YuvRef = 'vconf-legacy-ffref\MPEG2_VIDEO-MAIN';            FrameMd5 = $false; WholeMd5 = $false }
    @{ Suite = 'MPEG4_VIDEO-SimpleProfile'; Json = 'mpeg4v\MPEG4_VIDEO-SimpleProfile.json'; Group = '-mpeg4'; Root = 'iso-14496-4-video\extracted'; Layout = 'iso'; SrcPrefix = 'https://standards.iso.org/ittf/PubliclyAvailableStandards/'; Ext = '.m4v'; YuvRef = 'vconf-legacy-ffref\MPEG4_VIDEO-SimpleProfile'; FrameMd5 = $false; WholeMd5 = $false }
    @{ Suite = 'MPEG4_VIDEO-AdvancedSimpleProfile'; Json = 'mpeg4v\MPEG4_VIDEO-AdvancedSimpleProfile.json'; Group = '-mpeg4'; Root = 'iso-14496-4-video\extracted'; Layout = 'iso'; SrcPrefix = 'https://standards.iso.org/ittf/PubliclyAvailableStandards/'; Ext = '.m4v'; YuvRef = 'vconf-legacy-isoref\MPEG4_VIDEO-AdvancedSimpleProfile'; FrameMd5 = $false; WholeMd5 = $false }
    # VP8：码流与逐帧清单平铺在一处，整段摘要取上游的 result（每帧的 MD5 与整段摘要都已在开发板上核对过口径）。
    @{ Suite = 'VP8-TEST-VECTORS';    Json = 'vp8\VP8-TEST-VECTORS.json';       Group = '-vp8';  Root = 'vp8-test-vectors';               Layout = 'flat'; Obu = '';        FrameMd5 = $true;  WholeMd5 = $true }
    # JPEG 的两个套件没有上游定义：名单文件 vconf-jpeg.txt 一行 <套件><TAB><相对 ExtSrc 的路径>，段名取文件名去掉扩展名。
    # 参照是开发板上 WIC 解同一文件，不在本机，因此 YuvRef、md5、md5all 三列为空，结论只来自探针。
    @{ Suite = 'JPEG-T83';            Json = 'vconf-jpeg.txt';                 Group = '-jpeg';  Layout = 'list';                                            FrameMd5 = $false; WholeMd5 = $false }
    @{ Suite = 'JPEG-LOCAL';          Json = 'vconf-jpeg.txt';                 Group = '-jpeg';  Layout = 'list';                                            FrameMd5 = $false; WholeMd5 = $false }
  )
}
