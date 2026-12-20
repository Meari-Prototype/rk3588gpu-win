# 回归与应用验证的设计

本文件写应用验证的设计：三份短片、AV1 网页片源与浏览器测试页的画布画什么、为什么符合防闪烁规则、怎样生成与核对；盖板项怎样不让浏览器的窗口出现在屏上；运行器用哪几类证据判断硬件是否解码或编码；以及设计选择。用法见 [reference.md](reference.md)，开发板步骤见 [testing.md](testing.md)。

## 测试内容

### 画面

三份短片与测试页的画布只画一种图样（`edge-av1web-*` 四项的片源另是一种，见下文"AV1 网页片源"），公式在 `mesa/tests/vdecprobe/vdecprobe_gen.h` 的 `VpgClipLuma`（背景是 `VpgClipBackground`，方块位置是 `VpgClipBlockX`）：

- 背景：静止的灰阶渐变，每帧相同。亮度 `v = 32 + x·160/(W-1) + y·48/(H-1)`（整数除法），左上角 32（深灰），右下角 240（浅灰）。
- 方块：边长 32 像素、亮度 235（浅灰）的方块，上边缘固定，每帧向右平移，走完行程回到左边缘。方块的左边缘是 `32 + (帧号 × 步长) % (W - 64)`。
- 颜色：没有颜色。短片的色度取中性值 128；画布用 `rgb(v,v,v)`。

| 用途 | 尺寸 | 方块上边缘 | 步长 | 帧率与时长 |
|---|---|---|---|---|
| 三份短片（H.264、HEVC、AV1） | 1280×720 | 96 | 每帧 8 像素 | 30 帧每秒，10 秒（300 帧） |
| 测试页的画布源（MSE 用的 VP9、AV1 录制内容） | 640×360 | 48 | 每帧 4 像素 | 30 帧每秒 |

图样只有尺寸、方块位置与步长三类参数，没有参数能改出别的画面。

### 符合防闪烁规则的理由

依据 `docs/testing/display-safety.md`：大面积明显的亮暗或颜色变化在任何 1 秒内不超过 3 次，边长超过 64 像素的区域都按大面积算。下列数字由单测 `vdecprobe_test` 的 `clip-pattern-720p`、`clip-pattern-360p` 两组逐帧计算：每组 300 帧再加循环回第 0 帧的一次，逐像素数相邻两帧亮度不同的点。

| 尺寸 | 平移时每帧变化的像素 | 回绕与循环时 | 任意 1 秒内超过 64×64 像素的变化 | 回绕周期 | 方块与背景的最小亮度差 |
|---|---|---|---|---|---|
| 1280×720 | 512（全帧的 0.06%） | 2048 | 0 次 | 152 帧（约 5.1 秒） | 35 |
| 640×360 | 256 | 2048 | 0 次 | 144 帧（4.8 秒） | 33 |

- 相邻两帧只有方块的旧位置与新位置不同。回绕时方块从右边缘跳回左边缘，变化的是两个 32×32 的区域，共 2048 像素，仍小于 64×64。
- 背景每帧相同，没有整屏换色、红色与条纹。
- 方块所在各行的背景都比方块暗至少 33 级，方块在任何位置都看得出。
- 单测另核 `VpgClipLuma` 与改写之前的短片公式在 4 个角、方块内外各点相同（第 0、151、152、299 帧），保证默认的 H.264 短片不变。

### 三份短片

由测试程序 `vdecvecgen` 的 `-mp4` 子命令在电脑上生成，经 Media Foundation 的 Sink Writer 写成 MP4。产物不入库。

```
mesa\tests\out\x64\vdecvecgen.exe -mp4 pattern-720p-h264.mp4
mesa\tests\out\x64\vdecvecgen.exe -mp4 pattern-720p-hevc.mp4 -codec hevc -verify
mesa\tests\out\x64\vdecvecgen.exe -mp4 pattern-720p-av1.mp4 -codec av1 -verify
```

| 文件名 | 编码 | 编码器 | 两次生成 |
|---|---|---|---|
| `pattern-720p-h264.mp4` | H.264 Main、Level 4，2 Mbit/s | 系统的 H.264 编码器（软件） | 只有 `mvhd`、`tkhd`、`mdhd` 里的创建与修改时间不同；大小与开头 4 KiB 相同 |
| `pattern-720p-hevc.mp4` | HEVC Main（8 位 4:2:0），目标 2 Mbit/s，样本项 `hvc1` | 电脑上的硬件编码 MFT（电脑实测：`NVIDIA HEVC Encoder MFT`） | 硬件编码器的输出可以不同；判据是 `-verify` |
| `pattern-720p-av1.mp4` | AV1 Main（8 位 4:2:0），目标 2 Mbit/s，样本项 `av01` | 电脑上的硬件编码 MFT（电脑实测：`NVIDIA AV1 Encoder MFT`） | 同上 |

- 不给 `-codec` 时用系统的 H.264 编码器，输出与成功行都与 `-codec` 出现之前相同；开发板判据与文档把这份短片当作基准。
- `-codec hevc` 与 `-codec av1` 在建 Sink Writer 的属性里设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 为 1：系统没有这两种软件编码器，而 Sink Writer 缺省不用硬件编码器（见 `docs/video/encode/hmft/platform.md`"其它系统使用者"）。Sink Writer 按枚举次序选编码器，成功行的 `encoder=` 写出选中的编码器的友好名（`MFT_FRIENDLY_NAME_Attribute`），取不到时写 `unknown`（系统的 H.264 编码器取不到）。
- 电脑写不出 AV1 的 MP4（没有 AV1 编码器，或 MP4 写出器不收 AV1）时，`AddStream` 或 `SetInputMediaType` 失败，程序打印 `HRESULT` 并以退出码 3 结束，表示"电脑不支持"；H.264 与 HEVC 写不出时退出码是 1。
- 系统 Media Foundation 的 VP9 只有解码器，没有写 VP9 到 MP4 的路，VP9 的内容只由测试页录制。

### `-verify`

写完后用 Source Reader 读回同一个文件：设 `MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS` 与 `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING` 为 1，输出 NV12。核对两项：

1. 帧数是 300。
2. 第 0、150、299 帧的亮度与图样逐宏块比：每个 16×16 宏块的平均绝对差（差的和除以 256，向下取整）不超过 8，口径同探针向量的核对（`VpgVecLumaDiff`）。帧号按解码器输出的次序数，即显示次序。

结果一行：`vdecvecgen: -verify <文件>: <n> frame(s), mb diff max <a> (limit 8) on frames 0/150/299: PASS|FAIL`；失败时前面另有一行写出哪一帧、几个宏块超限、第一个与最差的宏块号。系统没有这种编码的解码器时写 `… SKIP no decoder (hr 0x…)`，退出码 0：电脑缺解码器不说明短片有错。没有装 HEVC 视频扩展与 AV1 视频扩展的电脑上，HEVC 与 AV1 两份都是 `SKIP`（电脑实测 `hr 0xc00d5212`，即 `MF_E_TOPO_CODEC_NOT_FOUND`）；H.264 一份电脑实测 `mb diff max 1`。

### AV1 网页片源

`edge-av1web-*` 四项（AV1 解码寄存器库的开发板切片 `VID-REG-AV1:edge-av1web`）放的四段合成片源，由 `tools/board/vid-av1web.py` 用本机 FFmpeg 的 libaom-av1 生成。四段的编码参数、帧数与选取理由见 [AV1 的测试](../../decode-regs/av1/testing.md)"浏览器播放（Edge）"一节；本节写画面与核对。

画面由 lavfi 的 `geq` 按公式逐像素生成，只有亮度，色度取中性值（8 位 128，10 位 512），没有颜色。下式是 8 位刻度，10 位各值乘 4（W、H 是宽高，n 是帧号，0～299）：

- 背景：`40 + 20·(1 - cos(2π·(x/W + n/300))) + 16·y/H`，取值 40～96 的深灰。余弦渐变每帧向左平移 W/300 像素，300 帧走完一个周期，末帧接回首帧时没有跳变；每个像素每帧的变化不到 0.5 级。
- 标记：48×48、亮度 180 的灰色方块。中心横坐标 `W/2 + 300·(2·tri(n/150) - 1)`、纵坐标 `H/2 + 100·(2·tri(n/75) - 1)`，`tri(u) = 1 - |mod(u, 2) - 1|`：水平每帧 4 像素、垂直每帧约 2.7 像素往返，周期 300 帧与 150 帧，同样首尾相接。
- 胶片颗粒（两段）：libaom 的颗粒表把亮度的 scaling 处处取 32、`scaling_shift` 取 9，颗粒模板限在 -128～127，噪声不超过 128·32/512 = 8 级；色度的 scaling 取 16。自回归 lag 1、系数取小正值，块边重叠开。噪声的均值接近 0，帧均值不随颗粒变化。

核对（生成脚本每次运行都做，用 libdav1d 解出全部 300 帧的样本值，不做范围换算）：

| 片源 | 相邻两帧差超过 24 级（10 位 96 级）的像素，最多 | 标记外框 | 颗粒的最大幅度（样本值） | 帧均值（8 位刻度） | 相邻两帧均值之差，最大 |
|---|---|---|---|---|---|
| `av1web-720p-8bit.mp4` | 738 | 48×48 | 0 | 66.7～66.9 | 0.040 |
| `av1web-1080p-8bit-grain.mp4` | 690 | 48×48 | 8 | 66.5～66.9 | 0.241 |
| `av1web-720p-10bit-grain.mp4` | 738 | 48×48 | 32（8 位刻度 8） | 68.0～68.4 | 0.252 |
| `av1web-1080p-10bit.mp4` | 690 | 48×48 | 0 | 67.9～68.1 | 0.076 |

- 符合防闪烁规则（`docs/testing/display-safety.md`）的理由：相邻两帧之间明显变化的只有方块的新旧位置，最多 738 个像素，小于 64×64 = 4,096，任何 1 秒内大面积变化 0 次；24 级的口径取颗粒上限 8 级的两倍再加 8 级，颗粒不计入。背景是慢速平移的渐变，没有整屏换色、红色、条纹与棋盘格。标记外框按亮度不低于 140 级的像素量（背景最亮 96 级加颗粒 8 级、标记 180 级减颗粒 8 级，两边不重叠），每帧都是 48×48。
- 帧数：`trace_headers` 数出的显示帧与 `ffprobe -count_frames`、libdav1d 解出的帧都是 300，时长 10.000 秒；序列头的 `seq_profile`、位深、`film_grain_params_present` 与 tile 列数与设计相同；不符时脚本末行 `AV1WEB FAIL`、退出码 1，不打包。
- 清单 `av1web-manifest.txt`：每段一行 `CLIP <文件> … shown=<显示帧> coded=<要解码的帧> …` 与一行 `P0 <文件> …`（上表的读数）。运行器从 `CLIP` 行取两个帧数作片源项的期望值。

## 测试页

四张网页放在 `mesa/tests/vidapps/`，在开发板的浏览器里从 `file:///` 打开，参数写在查询串里。页面结束时用 `console.log` 写一行结果，浏览器带 `--enable-logging --v=1 --log-file=<目录>\chrome_debug.log` 时这一行进日志文件，运行器取最后一行 `VIDAPP RESULT`。浏览器的外部规则见 [platform.md](platform.md)。

| 文件 | 用途 |
|---|---|
| `vid-common.js` | 四张页面共用：画布图样、帧号换算、结果行、候选格式与编码的选择、`getStats` 的取值。也能被 Node `require`，纯逻辑由 `vid-selftest.js` 测 |
| `vid-play.html` | 本地播放：同目录的短片 |
| `vid-mse.html` | MSE 播放：页面把画布录成 WebM，再经 `MediaSource` 播放 |
| `vid-rtc.html` | WebRTC 回环：画布经同页两个 `RTCPeerConnection` 编码、解码 |
| `vid-rec.html` | 录制：`MediaRecorder` 录画布或整屏 |
| `vid-selftest.js` | 电脑上的自测：`node mesa\tests\vidapps\vid-selftest.js`，末行 `VIDAPP SELFTEST PASS (<n> checks)` |

### 页面的画面

所有页面的结构相同：深灰页面（`#202020`，`<meta name="color-scheme" content="dark">`），左上角一行 12 像素的灰色状态文字（`#808080`，每秒只改其中的数字，不变色），下面是画布与视频。页面没有动画的 CSS、没有过渡、不弹 `alert`。画布只画"测试内容"一节的图样，视频只放这一图样的短片或录制内容。

| 页面 | 画面 | 持续时间 |
|---|---|---|
| `vid-play.html` | 一个 640×360 的视频（1280×720 的短片缩小显示），循环播放；到时暂停在当前帧 | 开始播放后 `secs` 秒（缺省 20） |
| `vid-mse.html` | 左上角 320×180 的画布（640×360 图样缩小显示，每帧右移 4 像素）录 `secs` 秒后停在最后一帧；其下居中一个 640×360 的视频，播放录下的内容到结束，停在最后一帧 | 录与放各约 `secs` 秒（缺省 10） |
| `vid-rtc.html` | 左边 640×360 的画布（1280×720 图样缩小显示，每帧右移 8 像素），右边 640×360 的视频显示回环收到的同一图样；到时画布停在当前帧，连接不关闭 | `secs` 秒（缺省 20） |
| `vid-rec.html` | 一个 640×360 的画布（1280×720 图样缩小显示），一直绘制；`src=screen` 时浏览器另显示自己的"正在共享屏幕"提示条 | `secs` 秒（缺省 10）；`src=screen` 另等一次按键 |

画布的绘制（`vid-common.js` 的 `vidDrawFrame`）：第一次把整幅渐变计算到内存里的 `ImageData` 并整幅画上，之后每帧只从这块位图重画方块旧位置的背景，再画新位置的方块。帧号按 `requestAnimationFrame` 的时间戳换算成 30 帧每秒（`vidFrameAt`），不按刷新次数，高刷新率的显示器上方块不会变快；动画帧被浏览器推迟时方块跳过几步，变化仍只是两个 32×32 区域。页面载入时同步画第 0 帧，画布第一次显示时已是图样。

### 符合防闪烁规则的理由

依据 `docs/testing/display-safety.md` 的判定标准：

- 画布与视频里每帧变化的只有方块的新旧位置，至多两个 32×32 区域（2048 像素），小于 64×64，任何 1 秒内大面积变化 0 次。缩小显示只会让变化区域更小。数字见"测试内容"一节，`vid-selftest.js` 用同一口径逐像素重算一遍，并把 `vidDrawFrame` 实际画出的像素与 `vdecprobe_gen.h` 的公式逐点比。
- 一张页面的大面积变化只有：窗口出现与页面第一次画上；视频第一帧画上（`vid-play`、`vid-mse`、`vid-rtc` 各一次）。这几次相隔至少数百毫秒到数秒，与运行器的窗口出现、关闭合计，每秒不超过 3 次。浏览器新窗口在页面提交之前的第一帧是否已是深色，还没有在开发板上核实 [推断]：`--force-dark-mode` 只管浏览器自己的界面（见 [platform.md](platform.md)"命令行开关"）。核实之前，运行测试页的各步按不符合画面规则处理，核实方法见 [testing.md](testing.md)"应用验证"的开发板步骤。
- 视频元素在第一帧之前是透明的，露出的是同色的页面背景；页面结束时不清空视频、不关闭回环连接，免得视频区变空。
- 出错时画面不变：异常只写 `VIDAPP ERROR <原因>` 与结果行的 `error=`。
- 没有颜色：画布用 `rgb(v,v,v)`，方块 `rgb(235,235,235)`；没有红色、条纹与棋盘格，任何参数都改不出别的图样。

### 参数与结果行

结果行的格式：`VIDAPP RESULT kind=<play|mse|rtc|rec> <键>=<值> …`，一行；值里的空白换成 `_`，缺的值写 `na`，没有错误时 `error=na`。另有 `VIDAPP INFO <说明>` 与 `VIDAPP ERROR <原因>` 两种行。

| 页面 | 参数 | 结果行的键 |
|---|---|---|
| `vid-play.html` | `src`：同目录的文件名，只收字母、数字与 `._-`；`secs`：缺省 20；`codec`：`MediaCapabilities` 的编码串（例如 `avc1.4d401f`），可选 | `kind=play src= secs= frames= dropped= w= h= error= powerefficient=` |
| `vid-mse.html` | `codec`：`vp9` 或 `av1`，缺省 `vp9`；`secs`：录与放各多少秒，缺省 10 | `kind=mse codec= mime= chunks= bytes= frames= dropped= error=` |
| `vid-rtc.html` | `codec`：`h264`、`hevc`、`vp9`、`av1`，缺省 `h264`；`secs`：缺省 20；`stats`：`gum` 时先取一路音频 | `kind=rtc codec= encimpl= encpe= framesencoded= decimpl= decpe= framesdecoded= w= h= error=` |
| `vid-rec.html` | `src`：`canvas` 或 `screen`，缺省 `canvas`；`mime`：录制格式，缺省按候选表取第一个支持的；`secs`：缺省 10 | `kind=rec src= mime= chunks= bytes= error=` |

各页的做法：

- `vid-play.html`：`<video muted autoplay loop>` 打开 `src`。收到 `playing` 事件后计时 `secs` 秒，取 `getVideoPlaybackQuality()` 的 `totalVideoFrames`、`droppedVideoFrames` 与 `videoWidth`、`videoHeight`；给了 `codec` 时另查 `navigator.mediaCapabilities.decodingInfo`（1280×720、30 帧每秒、2 Mbit/s），`powerefficient=` 写 `true`、`false` 或 `unsupported`。`secs + 15` 秒仍没有开始播放时写 `error=not_playing_after_<n>s`；视频元素报错时写 `error=media_error_<code>`。
- `vid-mse.html`：画布的 2D 上下文按不透明（`alpha:false`）建，按 640×360 的图样绘制，`captureStream(30)`。录制器的编码器基类不编 alpha，收到带 alpha 的帧时去掉 alpha [参考: ext-src\chromium-media-apps\video_track_recorder.cc:494-498] [参考: ext-src\chromium-media-apps\video_track_recorder.cc:667-669]，`MediaRecorderEncoderWrapper` 是否改写本机查不到 [推断]，页面因此直接录不透明的画布，录出的内容不带 alpha。录制的做法只用于只记读数的 `edge-mse-vp9-rec`；期望 `hw` 的四项给 `src=<WebM 短片>`，页面用 `XMLHttpRequest` 读同目录的短片（浏览器带 `--allow-file-access-from-files`，[platform.md](platform.md)"命令行开关"），整段作为一块追加，读不到时写 `error=load_failed_<文件>`，编码串用 `vp09.00.31.08`、`av01.0.08M.08`；`MediaRecorder` 按候选表取第一个 `isTypeSupported` 的格式（`vp9`：`video/webm;codecs=vp9`；`av1`：`video/webm;codecs=av01`、`video/webm;codecs=av1`），每 500 ms 一块，录 `secs` 秒。录完建 `MediaSource`，`addSourceBuffer` 的格式按次序取录制器报的 `mimeType`、所选候选格式、完整编码串（`vp09.00.10.08`、`av01.0.04M.08`）中第一个 `MediaSource.isTypeSupported` 的；依次 `appendBuffer` 后 `endOfStream`，播放到 `ended`，取播放质量。没有支持的录制格式时写 `error=recorder_unsupported_<codec>`。
- `vid-rtc.html`：照 webrtc/samples 的 `pc1` 与 `canvas-pc` 示例，同页 `pc1` 发、`pc2` 收，候选地址直接交给对端。`setCodecPreferences` 用 `vidOrderCodecs` 排好的编码表（所选编码的各项在前，其余按原次序）；浏览器的编码表里没有所选编码时写 `error=codec_not_offered_<codec>`。每秒取两端的 `getStats`，`vidStatsSummary` 取视频 `outbound-rtp` 的 `encoderImplementation`、`powerEfficientEncoder`、`framesEncoded`、`frameWidth`、`frameHeight` 与视频 `inbound-rtp` 的 `decoderImplementation`、`powerEfficientDecoder`、`framesDecoded`。`stats=gum` 时先 `getUserMedia({audio:true})`，音轨不加进连接、不播放；取不到时写 `VIDAPP INFO` 并继续。
- `vid-rec.html`：录制格式缺省按候选表 `video/mp4;codecs=avc1.42E01F`、`video/webm;codecs=h264` 取第一个支持的；每 1000 ms 一块，只数块数与字节数，不保存。`src=screen` 时先写 `VIDAPP INFO waiting for a key press`，收到按键后在按键事件里调用 `getDisplayMedia({video:true})`，录完停掉屏幕源。按键由运行器经 CDP 发（见下文"取证的分层"），不需要人在场。

每张页面另有一个总时限（`vid-play` 为 `secs + 15` 秒，`vid-mse` 为 `3·secs + 20` 秒，`vid-rtc` 为 `secs + 30` 秒，`vid-rec` 为 `secs + 30` 秒），到时仍没有写结果行时写 `error=timeout_after_<n>s`，保证运行器总能取到一行。

### 自测

`node mesa\tests\vidapps\vid-selftest.js` 不画屏，只测 `vid-common.js` 的纯逻辑：

- 图样：两套参数下 23 个点的亮度与 `VpgClipLuma` 的整数公式相同（四角、方块内外、第 0、7、9、151、152、299 帧）；两种尺寸的回绕帧号。
- 防闪烁统计：两套参数各 300 帧加循环一次，逐像素数变化，与"测试内容"一节的数相同（512 与 256、2048、0 次、152 与 144 帧、35 与 33）。
- `vidDrawFrame`：用假的 2D 上下文把 `putImageData`、`fillRect` 落进亮度数组，第 0、1、2、151、152、160、299 帧画完后全幅与 `vidPixel` 逐点相同，第一次之后每次的绘制区域边长不超过 64，填充色是灰色。
- `vidFrameAt`、`vidPickMime`（第一个支持、都不支持回 `null`、表的次序优先）、`vidOrderCodecs`（H.264 两项排前、HEVC 不在表里回 `null`）、`vidStatsSummary`（字段齐全、缺 `encoderImplementation`、没有视频 `inbound-rtp`）、`vidResultLine`、`vidParams`、`vidErrText`。

## 盖板

浏览器新窗口在页面提交之前的第一帧是否深色，还没有在开发板上核实（见上一节"符合防闪烁规则的理由"）；驱动出错使 GPU 进程重启时浏览器窗口画什么，也没有查过。Media Player 的窗口框架与媒体库视图同样没有查清。运行器因此缺省让每一项都在盖板下运行（`run` 不给 `-NoCover` 时对每一项调用 `Use-VidAppCover`；清单里 `Cover` 为真的 `edge-av1web-*` 带 `-NoCover` 也在盖板下），不依赖这几点：整项期间主屏上盖着一块本项目画的静止深灰窗口，浏览器或播放器的窗口开在它下面，任何时刻都不出现在屏上。`-NoCover` 只给电脑侧为 Linkr 截图而运行的 `r-vid-apps.sh`，那时先遮住显示器与 Linkr 预览窗口，只用采集卡截图判读。

| 时刻 | 运行器做什么 | 屏上的变化 |
|---|---|---|
| 前提满足、第一次 `gpudiag state` 之后 | 一次性交互计划任务在会话 1 运行 `paint-screen.ps1 -Screen primary -Color 202020 -Seconds <RunSec+180> -ReadyFile <AppsDir>\cover-ready-<项>-<HHmmss>.txt` | 盖板脚本的控制台窗口出现（深色背景，几行屏幕列表）；随后全屏深灰（202020）置顶窗口出现，第一次显示就是深灰（句柄建好即 cloak，画完第一帧再取消） |
| 等 `ReadyFile` | 盖板取消 cloak 之后再 `DwmFlush` 一次，屏上已是盖板时才写这个文件；运行器最多等 30 秒，打印 `COVER-SHOWN <项> <HH:mm:ss>` | 无 |
| 盖板已在屏上 | 照常注册并启动程序的计划任务，浏览器另带四个开关（见下文）；`wmp-play-h264` 先写跳过向导的注册表值、开窗口清单（又一个 pwsh 计划任务） | 程序在盖板下面，屏上不变；`wmp-play-h264` 的窗口清单有一个控制台窗口（深色、没有文字），它不是置顶窗口，按最坏情形算它出现在盖板上面 |
| 结果行之后（`wmp-play-h264` 到 25 秒） | 结束程序的计划任务与全部 `msedge`、`chrome`、`wmplayer`、`setup_wm` 进程；窗口清单写完后结束它的任务；1 秒后结束并注销盖板的计划任务，打印 `COVER-REMOVED <项> <HH:mm:ss>` | 窗口清单的控制台窗口先消失；盖板与它的控制台窗口一起消失，回到桌面 |

- 等不到 `ReadyFile`（盖板脚本没有运行、参数不认、计划任务提早结束）时撤去盖板的计划任务、不启动程序，判 `fail`，原因写 `cover not shown: …`。驱动包里旧版的 `paint-screen.ps1` 不认 `-ReadyFile` 时就是这种情形；运行器先找 `AppsDir` 下的副本（`av1web.zip` 带着当前版本），再找驱动包目录。
- 盖板的时限（`RunSec` 加 180 秒）长于程序计划任务的时限（`RunSec` 加 120 秒）与窗口清单的时限（`RunSec` 加 90 秒）：运行器被中断、没能撤盖板时，程序先于盖板结束；下一次运行开头注销留下的 `rock5t-vidapps-*` 计划任务时一并结束盖板。
- 浏览器的四个开关：`--disable-backgrounding-occluded-windows`（被遮住的窗口不转入后台渲染 [参考: ext-src\chromium-media-apps\content_switches.cc:90-93]）、`--disable-background-media-suspend`（不挂起后台页面的媒体 [参考: ext-src\chromium-media-apps\media_switches.cc:148-150]）、`--window-position=0,0` 与 `--window-size=1280,800`（窗口开在主屏左上角，与盖板同一块屏 [参考: ext-src\chromium-media-apps\chrome_switches.h:828-832]）。被遮住的窗口不加前两个开关时会按后台页面节流，视频可能暂停或不出帧，判定读到的帧数与作业数不说明解码路径 [推断]。被遮住时自动进入画中画的特性缺省关闭 [参考: ext-src\chromium-media-apps\media_switches.cc:398-401]，测试页也不注册画中画。
- 防闪烁规则（`docs/testing/display-safety.md`）：每项的大面积变化只有控制台窗口出现、盖板出现、盖板与控制台窗口一起消失三次，前两次相隔盖板脚本载入 Windows Forms 的时间，最后一次在至少十几秒之后；`wmp-play-h264` 另有窗口清单的控制台窗口出现与消失各一次，出现在盖板之后（运行器先等盖板写出已在屏上的文件），消失在撤盖板之前 1 秒以上，按最坏情形它也在盖板上面，任意 1 秒内仍不超过 3 次；相邻两项之间桌面停 3 秒以上。盖板是"允许的画面"里的静止纯色（`paint-screen.ps1 -Color`），控制台窗口与回归一步在会话 1 起的控制台窗口相同。
- Linkr 截图在盖板项里拍到的是盖板，只作记录；画面内容不在判定里。

## 取证的分层

浏览器在控制台用户的会话 1 里运行，运行器经 ssh 在会话 0 运行。证据分五层，前两层决定结论，后三层补充原因或只证画面：

| 层 | 证据 | 取法 | 证明什么 | 在判定里的作用 |
|---|---|---|---|---|
| 1 | 内核的作业计数增量 | 启动程序之前与结束进程之后各一次 `gpudiag state`，按段相减 | 本驱动的硬件解码或编码确实完成了这么多作业，以及有没有失败、超时、复位与故障 | 主证据：计数增量不低于页面帧数的 0.9 倍、故障类增量为 0 |
| 2 | 页面的结果行 | 页面 `console.log` 一行 `VIDAPP RESULT …`；运行器从 `--log-file` 指定的 `chrome_debug.log` 取最后一行，取不到时从 CDP 收到的控制台消息取 | 页面确实播放或编码了这么多帧、没有报错 | 帧数门槛与 `error=na`；没有结果行的 `hw` 项判失败 |
| 3 | 浏览器报的解码器名与视频能力（CDP） | 浏览器带 `--remote-debugging-port`；运行器在会话 0 连 `127.0.0.1` 的端口，在页面目标上收 `Media` 域的事件，在浏览器目标上调一次 `SystemInfo.getInfo` | 播放器选了哪个解码器；浏览器认为 GPU 能解、能编哪些 profile | 播放类 `hw` 项的解码器名是软件解码器时判失败；取不到时结论不变，原因写取不到的理由 |
| 4 | 用户态驱动日志 | `C:\rock5t\tmp\d3d10umd-<pid>.log` 里本项浏览器进程的段落 | 本驱动报出了 H.264 profile，并收到了解码帧 | 只有 `edge-play-h264-nosb` 一项核：启用 GPU 沙箱的浏览器进程不写这份日志 |
| 5 | Linkr 截图 | 电脑侧脚本在一项开始后 +12 秒与 +20 秒各拍一张 | 窗口出现、画面是渐变上的方块、两张里方块位置不同 | 不进脚本的判定，由运行者看图 |

- 计数不按进程区分：开发板上没有别的视频使用者，运行器在每项开始前与结束后结束全部 `msedge`、`chrome`、`wmplayer` 进程，两次取样之间的增量只来自本项。
- `edge://gpu` 与 `chrome://gpu` 的静态行不作证据（[platform.md](platform.md)"解码路径与解码器名"）。
- 层 3 只读：运行器发 `Media.enable`、`Runtime.enable` 与 `SystemInfo.getInfo` 三条只读命令；另外只有 `edge-rec-screen` 的页面写出等按键的一行之后，在页面目标上发 `Emulation.setFocusEmulationEnabled` 与 `Input.dispatchKeyEvent` 的空格键按下、抬起三条，代替在场的人按键（[platform.md](platform.md)"自动播放与屏幕录制"）。不用 `Runtime.evaluate`，不在页面里执行脚本。

### 开发者工具协议的取法

| 要点 | 结论 | 依据 |
|---|---|---|
| 跨会话连接 | 会话 1 的浏览器带 `--remote-debugging-port=9222` 时，会话 0 经 `http://127.0.0.1:9222/json/version` 与 `/json/list` 连得上；Edge 与 Chrome 都在浏览器启动后约 20 秒的第一次轮询就连上 | 开发板实测：`/json/version` 的 `"Browser": "Edg/157.0.4341.60"`、`"Browser": "Chrome/155.0.8059.85"`，有 `webSocketDebuggerUrl`（`ws://127.0.0.1:9222/devtools/browser/<uuid>`） |
| 页面目标 | `/json/list` 里除了页面还有扩展的后台页（`background_page`）、`service_worker` 与 Chrome 的 `browser_ui`；运行器只取 `type` 为 `page`、`url` 含本项页面文件名的一项 | 开发板实测：Edge 的列表有 7 个扩展目标与 1 个页面，Chrome 的列表有 `Omnibox Popup` 两个 `browser_ui` |
| `Media` 域 | 实验性的域；`Media.enable` 启用；事件 `playerCreated`、`playerPropertiesChanged`（属性是名字与值两个字符串）、`playerEventsAdded`、`playerMessagesLogged`、`playerErrorsRaised` | [参考: ext-src\devtools-protocol\browser_protocol.json:15493] [参考: ext-src\devtools-protocol\browser_protocol.json:15529-15544] [参考: ext-src\devtools-protocol\browser_protocol.json:15628-15715] |
| 解码器名 | 媒体日志属性 `kVideoDecoderName` 记播放器所选的解码器，`kIsPlatformVideoDecoder` 记是否平台（硬件）解码器；名字串来自 `GetDecoderName`：`D3D11VideoDecoder`、`VDAVideoDecoder`、`FFmpegVideoDecoder`、`VpxVideoDecoder`、`Dav1dVideoDecoder` 等 | [参考: ext-src\chromium-media-apps\media_log_properties.h:68-75] [参考: ext-src\chromium-media-apps\decoder.cc:26-63] |
| 属性在 CDP 里的名字与值的写法 | 属性名写成 `kVideoDecoderName`，值是解码器名；值若带一层 JSON 引号，运行器去掉 | [推断]（开发板上还没有取过 `Media` 事件） |
| 启用前已有的播放器 | 运行器连上时页面可能已经建好播放器；`playerCreated` 的说明写"新的客户端加入时收到现有播放器的列表"，已设的属性是否补发，协议没有写 | [参考: ext-src\devtools-protocol\browser_protocol.json:15696-15704]；属性补发 [推断] |
| 视频能力 | `SystemInfo.getInfo` 返回 `gpu.videoDecoding`（`profile`、`maxResolution`、`minResolution`）与 `gpu.videoEncoding`（`profile`、`maxResolution`、`maxFramerateNumerator`、`maxFramerateDenominator`） | [参考: ext-src\devtools-protocol\browser_protocol.json:28631-28745] [参考: ext-src\devtools-protocol\browser_protocol.json:28774] |
| 控制台消息 | `Runtime.enable` 之后，页面的 `console.log` 以 `Runtime.consoleAPICalled` 事件送出，字符串参数在 `args[].value`；`Runtime` 域的定义在 `js_protocol.json`，本机没有 | [推断] |
| 命令与应答 | 每条命令带递增的 `id`，应答带同一个 `id`，事件没有 `id` | [推断]（与 `browser_protocol.json` 的命令、事件之分一致） |
| WebSocket 的来源检查 | .NET 的 `ClientWebSocket` 缺省不发 `Origin` 头，不受浏览器对来源的限制 | [推断] |

## 设计选择

| 选择 | 取舍 | 理由 |
|---|---|---|
| H.264 与 HEVC 用 `vdecvecgen` 在电脑上写 MP4；AV1 另有电脑上经硬件编码 MFT 写的 MP4；VP9 与 AV1 再由测试页在开发板上把画布录成 WebM，经 MSE 播放 | VP9 只有页面一路；电脑写不出 AV1 时 AV1 也只有页面一路 | 内容由本项目生成、画面已知，不下载第三方工具；MSE 是网页视频用的播放路径 |
| 所有画面只用一种图样：静止渐变上平移一个 32×32 方块 | 画面单调，不覆盖运动复杂的内容 | 防闪烁规则（`docs/testing/display-safety.md`）；硬件解码是否进行由作业计数判定，不靠画面内容 |
| 不给 `-codec` 时逐字节不变 | `-codec h264` 与缺省的编码相同，只多成功行的两个字段 | 现有判据与文档把这份 H.264 短片当作基准 |
| 应用验证不进回归一步，由 `r-vid-apps.sh` 单独运行 | 视频模块结束时要另做一次，与回归一步同一天 | 浏览器有可见窗口，要会话 1 与 Linkr；回归一步没有画面 |
| 硬件用没用以内核作业计数为主证据，页面结果行为辅 | 计数不分进程，运行器要在每项前后结束全部浏览器与播放器进程 | 计数由驱动记录，不依赖浏览器的报告；`edge://gpu` 的静态行在驱动报出 profile 之前已显示为硬件加速 |
| 解码器名与视频能力经 CDP 取，Linkr 只拍画面 | 本机没有 `Runtime` 域的协议原文，`Media` 事件还没有在开发板上取过，取不到时只写原因、不改结论 | 机器采集，不靠人读屏；Linkr 没有鼠标，点不了 `chrome://media-internals` 的播放器；`chrome_debug.log` 里没有解码器名（开发板实测） |
| 缺省配置（开 GPU 沙箱）判定；另设一项 `--disable-gpu-sandbox` 只为取用户态驱动日志 | 多一项约 25 秒 | 缺省配置是用户的真实情形；启用沙箱的 GPU 进程不写日志 |
| VP9 与 AV1 的网页内容由测试页在开发板上录制再经 MSE 播放 | `MediaRecorder` 不支持某种格式时该项只记读数 | 不下载第三方工具；MSE 是视频网站用的播放路径 |
| 系统录屏只做浏览器的屏幕录制（`edge-rec-screen`，记 `info`），不做截图工具录屏与 Game Bar | 不覆盖系统自带的录屏程序 | 开发板没有商店版截图工具与 Game Bar（[platform.md](platform.md)"开发板上的应用"）；截图工具录屏要鼠标选区域 |
| 每一项缺省整项在盖板下运行（`edge-av1web-*` 总在盖板下） | Linkr 截图里看不到页面、视频与播放器；浏览器按被遮住的窗口运行，要另加两个开关；为截图运行时要给 `-NoCover` 并遮住显示器与 Linkr 预览窗口 | 浏览器新窗口的第一帧、Media Player 的窗口与 GPU 进程重启时的窗口画面都没有核实；盖板是本项目画的静止画面，屏上不出现未核实的内容，判定本来就不看屏，开发板切片不需要预约与遮挡 Linkr 画面 |
| 片源项只放一遍，页面帧数与作业数判相等，期望值取片源清单 | 换了 FFmpeg 或 libaom 的版本，要解码的帧数可能变，清单随片源一起重写 | 期望值的出处是片源本身的码流头，不估门槛；隐藏帧与 `show_existing_frame` 都在片源里，相等才说明每一帧都走了硬件且只走一次 |
| AV1 网页片源用本机 FFmpeg 的 libaom-av1 生成，不用 SVT-AV1 | 生成 1080p 一段约 25 秒 | libaom 的颗粒表能直接给定颗粒参数，噪声幅度有上限；SVT-AV1 的颗粒按去噪估计，合成画面上估不出确定的颗粒 [推断] |
