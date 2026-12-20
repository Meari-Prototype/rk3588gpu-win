# 应用验证的外部规则：浏览器与开发板上的应用

本文件写应用验证依赖的外部行为：开发板上有哪些应用，浏览器怎样选解码器与编码器，WebRTC 统计、`MediaRecorder`、MSE 与 `file:///` 页面的规则，以及测试用到的浏览器命令行开关。测试页本身见 [design.md](design.md)"测试页"一节。

- 文档号：`VID-TEST-APPS`。
- Chromium 的依据是同一版本的源码文件，放在 `ext-src\chromium-media-apps\` 与 `ext-src\chromium-mf-encode\`（来源与版本见各目录的 `SOURCE.md`）。开发板上的 Chrome 与 Edge 版本与这一版本不一定相同，引用的行为第一次上板时核实。
- Edge 与 Chromium 用同一份媒体代码 [推断]。
- 本机查不到原文的写 `[推断]`。

## 开发板上的应用

开发板实测（只读清单，系统 Windows 11 IoT 企业版 LTSC，版本 10.0.26100）：

| 应用 | 读数 | 对应用验证的含义 |
|---|---|---|
| Edge | `C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe`，157.0.4341.60，PE 机器类型 `0xAA64`（ARM64） | 测试页与短片的主要浏览器 |
| Chrome | `C:\Program Files\Google\Chrome\Application\chrome.exe`，155.0.8059.85，`0xAA64` | 同上 |
| Windows Media Player（旧版） | 功能 `Media.WindowsMediaPlayer~~~~0.0.12.0` 为 `Installed`；只有 `C:\Program Files (x86)\Windows Media Player\wmplayer.exe`，`C:\Program Files\Windows Media Player\` 下没有 | 可放 H.264 的 MP4，经系统的解码 MFT |
| 系统的 H.264 解码器、视频处理器 | `C:\Windows\System32\msmpeg2vdec.dll`、`msvproc.dll` 存在 | Media Foundation 播放 H.264 的路径 |
| 截图工具 | 只有 `C:\Windows\System32\SnippingTool.exe`；商店版截图工具（`Microsoft.ScreenSketch`）没有装 | 没有带录屏的商店版 |
| 商店应用 | 清单所列的商店包一个都没有：没有 HEVC 视频扩展（`HEVCVideoExtension`）、没有媒体播放器与电影和电视（`Microsoft.ZuneMusic`、`Microsoft.ZuneVideo`）、没有 `Microsoft.ScreenSketch` | Edge 的 HEVC 走 MFT 时没有解码器可用 |
| Xbox Game Bar | 机器级策略 `GameDVR\AllowGameDVR` = 0、`AllowAutoGameMode` = 0 | 不做 Game Bar 录屏 |
| 相机 | `ROCK 5T HDMI Input`，状态 OK | HDMI 输入的相机类设备，应用验证不用 |
| 应用主题 | 运行清单的账号 `AppsUseLightTheme` = 1（浅色） | 浏览器第一帧可能是白底，启动时带 `--force-dark-mode` |

应用验证的清单按这些读数定（[testing.md](testing.md)"应用验证"）：

- 浏览器路径用上表 Edge 与 Chrome 两行；`C:\Program Files\Microsoft\Edge\` 与 `C:\Program Files (x86)\Google\Chrome\` 下没有浏览器。
- Windows Media Player 用 `C:\Program Files (x86)\Windows Media Player\wmplayer.exe`。它第一次启动时的设置向导是否已完成，清单读不出；运行器在启动播放器之前把机器策略"不显示首次使用对话框" `HKLM\SOFTWARE\Policies\Microsoft\WindowsMediaPlayer\GroupPrivacyAcceptance`（64 位与 32 位两个视图）与控制台用户的 `HKU\<SID>\Software\Microsoft\MediaPlayer\Preferences\AcceptedPrivacyStatement` 写成 `REG_DWORD 1`，结束后按原值恢复。策略名与两个值名本机没有原文（`WindowsMediaPlayer.admx` 与播放器的说明都没有下载）[推断]；是否真的跳过了向导不靠这几个值判，由会话 1 的窗口清单判：`wmplayer` 的 `WMPlayerApp` 类窗口出现、没有对话框类 `#32770` 也没有 `setup_wm` 进程的窗口为就绪 [推断]：两个类名与向导由 `setup_wm` 显示都没有在开发板上核实，第一次运行时按 `wmp-windows.txt` 核实。向导挡住播放时计数不增加，界面不就绪时这一项记 `info`。播放器的窗口框架、媒体库视图（浅色界面 [推断]）与放完短片之后停在哪个视图都没有查清，运行器缺省让它在盖板下运行，带 `-NoCover`（电脑侧截图）时按不符合画面规则处理，不在任何组里。
- 没有商店应用：清单不含"电影和电视"与媒体播放器；`edge-play-hevc` 只记读数。

浏览器直接打开 H.264 短片（`file:///` 打开 MP4，不经测试页；短片 300 帧）的开发板实测，`VideoDecodeH264` 临时写 1：

| 浏览器与配置 | `video_jobs` 的 `done` | 用户态驱动日志（浏览器进程） |
|---|---|---|
| Edge，缺省（GPU 沙箱开） | +300，`fail`、`timeout` 增量 0 | 只有 `video: VideoProcessorBlt` 一类视频处理行，没有 `video: caps summary` 与 `video: EndFrame` |
| Edge，`--disable-gpu-sandbox` | +300 | `video: caps summary … reported=[H.264;VP9 Profile 0;VP9 Profile 2] …` 与 `video: EndFrame decoder slot=0 frame=1 …`；没有 `video: CreateVideoDecoder` |
| Chrome，缺省 | +300 | 同 Edge 缺省 |

- 三种配置都用本驱动的硬件解码放完了整段短片。
- `chrome_debug.log`（`--enable-logging --v=1`）里没有解码器名：`kVideoDecoderName`、`D3D11VideoDecoder`、`D3DVideoDecoder`、`VDAVideoDecoder`、`FFmpegVideoDecoder` 都没有，只有 `DecoderStatus::0` 一类错误行。解码器名要从开发者工具协议取。
- 页面的 `console.log` 在日志里写成 `[<pid>:<tid>:<MMDD/HHMMSS.mmm>:INFO:CONSOLE:<行号>] "<消息>", source: <页面地址> (<行号>)`，运行器从这种行里取结果行。
- 收用户态驱动日志时同一时段 `dwm.exe` 也在写；按日志段头 `process <路径>` 只取浏览器的段落。

## 会话 1 与计划任务

浏览器与播放器的窗口要出现在控制台用户的桌面（会话 1）上，Linkr 才拍得到；运行器自身经 ssh 在会话 0 运行。

| 要点 | 结论 | 依据 |
|---|---|---|
| 会话 0 不能显示界面 | 服务与系统进程在会话 0，应用在之后编号更大的会话；会话 0 里建的界面用户看不到 | [参考: ext-src\ms-docs-taskschd-session\session-zero-guidelines-for-umdf-drivers.md:11-13] |
| 交互登录类型 | 计划任务的登录类型为交互令牌时，用户必须已登录，任务只在用户现有的交互会话里运行 | "InteractiveToken: User must already be logged on. The task will be run only in an existing interactive session." [参考: ext-src\ms-docs-taskschd-session\taskschedulerschema-logontype-principaltype-element.md:52] |
| PowerShell 的写法 | `New-ScheduledTaskPrincipal -LogonType Interactive` | [参考: ext-src\ms-docs-taskschd-session\New-ScheduledTaskPrincipal.md:135-154] |
| 控制台用户 | 取 `Win32_ComputerSystem.UserName`；为空时没有人登录在控制台，这一项记 `info` | 开发板实测形如 `<电脑名>\<用户名>` |

运行器的做法：

- principal 是控制台用户、`-LogonType Interactive`，不存密码；任务是一次性的，`finally` 里先 `Stop-ScheduledTask` 再 `Unregister-ScheduledTask`。`ExecutionTimeLimit` 是运行秒数加 120 秒。
- 动作直接是程序本身（`New-ScheduledTaskAction -Execute <程序> -Argument <参数>`），不经 `cmd.exe`：经 `cmd.exe` 时控制台用户的桌面上会多出一个控制台窗口（开发板实测截图：浏览器右侧有一个白色标题栏、黑色客户区的窗口），而本运行器的结论取自 `--log-file` 与 CDP，不需要重定向与退出码。页面地址加引号，程序按 Windows 命令行规则把它作为一个参数。
- 开始前注销上一次运行被中断时留下的 `rock5t-vidapps-*` 计划任务：电脑侧的 ssh 超时结束运行器时，运行器的 `finally` 可能不运行 [推断]。
- 页面、短片、浏览器的用户数据目录与输出目录都在 `C:\rock5t\` 下：运行器账号的 `%TEMP%` 控制台用户读不进（开发板实测：会话 1 的程序输出只有一行 `Access is denied`，退出码 5）。
- 不用 `powershell.exe -WindowStyle Hidden` 作动作：安全软件可能拦截隐藏执行的 PowerShell，导致脚本不运行。
- Edge 的启动增强与后台运行已用策略关闭，结束窗口即结束进程。运行器在每项开始前与结束后都结束全部 `msedge`、`chrome`、`wmplayer` 进程：开发板上没有别的使用者。

## 解码路径与解码器名

- 程序放视频时走哪条路（Chrome 用 `D3D11VideoDecoder` 直接调 D3D11 视频接口；Edge 的 HEVC 经 MFT、要商店的 HEVC 扩展）见 [视频总览](../../README.md)"现状：程序放视频时走哪条路"，本文件不复述。
- 媒体日志的属性 `kVideoDecoderName` 记录播放器所选的解码器 [参考: ext-src\chromium-media-apps\media_log_properties.h:71]；类型 `kD3D11` 对应的名字是 `"D3D11VideoDecoder"` [参考: ext-src\chromium-media-apps\decoder.cc:48-49]。
- 同一提交里 D3D11 与 D3D12 两种解码器合在 `media/gpu/windows/d3d_video_decoder.cc` 一个文件里 [参考: ext-src\chromium-media-apps\SOURCE.md]。
- WebRTC 的解码器在第一帧带色彩空间、且与配置里的不同时，用新配置重新初始化（`ReinitializeSync`），失败时写 `ReinitializeSync failed` 并换软件解码 [参考: ext-src\chromium-media-apps\rtc_video_decoder_adapter.cc:747-762]、[参考: ext-src\chromium-media-apps\rtc_video_decoder_adapter.cc:916-933]。Chrome 重新初始化成功；Edge 158 失败，`D3DVideoDecoder::Initialize`（`d3d_video_decoder.cc`）回 `DecoderStatus::202`（`kUnsupportedConfig`，配置为 H.264、640×480、BT709），三项 Edge WebRTC（带沙箱、关沙箱、只撤掉签名策略）都是 `FFmpeg (fallback from: ExternalDecoder (D3D11VideoDecoder))`（开发板实测）。原因在 Edge 自己的解码器外壳 `EdgeD3D11VdaHybridVideoDecoderWrapper`（上游没有）：本机 Edge 158.0.4370.61（x64）`msedge.dll` 的反汇编里，它的 `Initialize` 除 HEVC 外每次都写 `Use D3DVideoDecoder`、新建一个 `D3DVideoDecoder`，并把外壳自己保存的支持配置表移交（移走后清空）给新建的解码器；第二次初始化时新解码器的配置表为空，`D3DVideoDecoder::Initialize` 找不到匹配的配置，H.264 又是内置软件解码器的编码，于是回 `kUnsupportedConfig`（上游的同一判断 [参考: ext-src\chromium-media-apps\d3d_video_decoder.cc:325-353]）。与本驱动和沙箱无关；同一外壳下 MSE 改配置时的重新初始化同样受影响 [推断]。
- `edge://gpu` 与 `chrome://gpu` 的"Video Decode: Hardware accelerated"不能证明某个视频用了硬件解码：驱动报出解码 profile 之前这一行已显示为硬件加速。硬件是否解码以内核的作业计数增量为准。

## 编码器的选择

- Chromium 怎样枚举、选用硬件编码 MFT（每个适配器一次 `MFTEnum2`、按枚举次序逐个激活、厂商号长度不是 8 时归为其它厂商、同一适配器时把 D3D11 设备管理器交给 MFT）见 [硬件 MFT 的系统规则](../../encode/hmft/platform.md)"Chromium 与 Edge 的选择条件"一节，本文件不复述。
- 硬件编码器的实现名写成 `MediaFoundationVideoEncodeAccelerator (<友好名>)`，友好名是所选 MFT 的名字 [参考: ext-src\chromium-mf-encode\media_foundation_video_encode_accelerator_win.cc:604-606]。测试页原样写出，判定由运行器做。
- 浏览器把 D3D11 设备管理器交给 MFT，本驱动的 MFT 在这种情形要经 D3D11 与 D3D12 的共享资源，浏览器的硬件编码要等这一项完成（见 [硬件 MFT 的系统规则](../../encode/hmft/platform.md)）。
- Windows 上编码器工厂先试浏览器自己的 D3D12 编码器、后试 Media Foundation，前一个建不成、不报该 profile 或初始化当场失败时才试后一个 [参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:219-250]、[参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:298-330]。能建 D3D12 设备时 Edge 158 选 D3D12 H.264 编码器，它要求驱动报长期参考帧，在本驱动上初始化失败，WebRTC 退回 OpenH264（已知限制，见[硬件 MFT 的已知限制](../../encode/hmft/README.md#已知限制)）。要判本驱动的 MFT 时关掉特性 `D3D12VideoEncodeAccelerator`（见"命令行开关"）。

## WebRTC 统计

| 要点 | 结论 | 依据 |
|---|---|---|
| 四个与硬件相关的字段 | `outbound-rtp` 的 `encoderImplementation`、`powerEfficientEncoder`，`inbound-rtp` 的 `decoderImplementation`、`powerEfficientDecoder`；每个都写着"MUST NOT exist unless exposing hardware is allowed"，且音频没有 | [参考: ext-src\w3c-webrtc-stats\webrtc-stats.html:1676-1716] [参考: ext-src\w3c-webrtc-stats\webrtc-stats.html:2440-2467] |
| 暴露的条件 | "check if hardware exposure is allowed"：上下文的采集状态（context capturing state）为真时允许，否则不允许；目的是防止被动指纹 | [参考: ext-src\w3c-webrtc-stats\webrtc-stats.html:354-379] |
| 测试页怎样满足条件 | `vid-rtc.html?stats=gum` 先 `getUserMedia({audio:true})` 取一路音频，使页面处于采集状态。画布的 `captureStream` 不算采集。"context capturing state"的定义在 W3C Media Capture 规范里，本机没有原文 | [推断] |
| `powerEfficient*` 的含义 | "SHOULD reflect if the configuration results in hardware acceleration"，浏览器可另加考虑 | [参考: ext-src\w3c-webrtc-stats\webrtc-stats.html:2454-2467] |
| 编码器实现名 | WebRTC 的编码器先写 `"ExternalEncoder"`，初始化后改为底层编码器报的名字（硬件编码时即上一节的 `MediaFoundationVideoEncodeAccelerator (<友好名>)`） | [参考: ext-src\chromium-media-apps\rtc_video_encoder.cc:2597] [参考: ext-src\chromium-media-apps\rtc_video_encoder.cc:3103] |
| 解码器实现名 | WebRTC 走媒体解码器时写成 `ExternalDecoder (<解码器名>)`，例如 `ExternalDecoder (D3D11VideoDecoder)`；初始化完成之前是 `ExternalDecoder (Unknown)` | [参考: ext-src\chromium-media-apps\rtc_video_decoder_adapter.cc:614] [参考: ext-src\chromium-media-apps\rtc_video_decoder_adapter.cc:673-675] |
| 回环的写法 | 同页两个 `RTCPeerConnection`，`pc1` 加画布的轨道，`createOffer`、`setLocalDescription`、对端 `setRemoteDescription`、`createAnswer`，候选地址直接交给对端 | [参考: ext-src\webrtc-samples\canvas-pc-main.js:40-143] [参考: ext-src\webrtc-samples\pc1-main.js:88-192] |
| 指定编码 | `RTCRtpTransceiver.setCodecPreferences` 按传入的次序决定协商时的优先次序；`RTCRtpSender.getCapabilities('video').codecs` 给出浏览器支持的编码表，`mimeType` 形如 `video/H264`、`video/H265`、`video/VP9`、`video/AV1`。两个示例都没有用到，本机没有 WebRTC 规范原文 | [推断] |

## `MediaRecorder`

| 要点 | 结论 | 依据 |
|---|---|---|
| 硬件还是软件编码 | `CanUseAcceleratedEncoder` 在 GPU 报的编码 profile 里找与所录编码相同、分辨率与帧率在范围内的第一项，找到时用硬件编码器；同一编码有软件编码器时，另要求宽高不小于硬件编码的最小分辨率 | [参考: ext-src\chromium-media-apps\video_track_recorder.cc:735-794] |
| 硬件最小分辨率 | 常量 `kVEAEncoderMinResolutionWidth`、`kVEAEncoderMinResolutionHeight` 定义在另一个文件，本机没有；测试页录 1280×720 与 640×360 | 未查到（在 `video_track_recorder.cc` 搜这两个名字，只有引用） |
| 软件编码器 | H.264 只有启用 OpenH264 时有软件编码器；VP8、VP9 总有；AV1 在编译带 libaom 时有。没有软件编码器又用不了硬件编码器时，报 "Can't use VEA, but must be able to use VEA" 并以 `kEncoderUnsupportedConfig` 失败 | [参考: ext-src\chromium-media-apps\video_track_recorder.cc:251-298] |
| 实际选用 | 初始化时 `can_use_vea` 还要求有 GPU 工厂（`GetGpuFactories()`），不满足时用软件编码器 | [参考: ext-src\chromium-media-apps\video_track_recorder.cc:980-1004] |
| 各编码可用的容器 | 硬件编码器优先表里 H.264 对应 Matroska 与 MP4，VP9 对应 Matroska、WebM、MP4，AV1 对应 WebM、Matroska、MP4 | [参考: ext-src\chromium-media-apps\video_track_recorder.cc:100-140] |
| `isTypeSupported` 对哪些格式串返回真 | 本机没有 `MediaRecorder` 的格式判断代码；测试页按候选表逐个试，`vid-mse` 的 AV1 同时试 `av01` 与 `av1` 两种写法 | [推断] |

- 对测试页的含义：`vid-mse.html` 录 VP9、AV1 只为得到播放用的内容，编码器是硬件还是软件不影响判定；`vid-rec.html` 录 H.264，开发板上没有 OpenH264 时只能用硬件编码器，录不成时写 `error=`。

## MSE 与 `file:///` 页面

- `MediaSource.isTypeSupported` 与 `addSourceBuffer` 收哪些格式串，本机没有原文。测试页先用录制器报的 `mimeType`，不收时再试完整编码串 `video/webm; codecs="vp09.00.10.08"`、`video/webm; codecs="av01.0.04M.08"` [推断]。
- `MediaRecorder` 写出的 WebM 没有时长；全部追加后调用 `endOfStream`，播放到缓冲末尾时触发 `ended` [推断]。
- `file:///` 打开的页面里用 `fetch` 或 `XMLHttpRequest` 读同目录的本地文件被浏览器禁止 [推断]；MSE 一页的数据因此来自页面自己的录制。`<script src>` 与 `<video src>` 引用同目录的文件可以载入 [推断]。
- 结果行经 `console.log` 进 `--log-file` 指定的日志文件；`tools/board/r-edge-webgpu.sh` 用同样的做法从开发板的 `chrome_debug.log` 取结果行。

## 自动播放与屏幕录制

- 自动播放：命令行给了 `--autoplay-policy` 时用它的值；否则启用特性 `kUnifiedAutoplay` 时为 `document-user-activation-required`，非安卓平台缺省为 `no-user-gesture-required` [参考: ext-src\chromium-media-apps\media_switches.cc:1769-1785]。静音的视频不受用户激活的限制 [推断]；测试页的视频一律 `muted`。
- `getDisplayMedia` 要页面有用户激活 [推断]；`vid-rec.html?src=screen` 因此在按键事件里调用它。按键由运行器经 CDP 在页面目标上发，不需要人在场：先发 `Emulation.setFocusEmulationEnabled`（"Enables or disables simulating a focused and active page"，浏览器窗口在盖板下面，不一定是前台窗口）[参考: ext-src\devtools-protocol\browser_protocol.json:11433-11443]，再发 `Input.dispatchKeyEvent` 的 `keyDown` 与 `keyUp`（"Dispatches a key event to the page"，`key` 为空格、`code` 为 `Space`、`windowsVirtualKeyCode` 为 32）[参考: ext-src\devtools-protocol\browser_protocol.json:14310-14372]。经 CDP 发的按键算不算用户激活，协议没有写 [推断]；不算时 `getDisplayMedia` 被拒，页面写 `error=` 一行。不用 `Runtime.evaluate` 的 `userGesture`：`Runtime` 域在 `js_protocol.json`，本机没有，也不在页面里执行脚本。
- `--auto-select-screen-capture-source` 在请求桌面采集时自动选中任意一块屏幕，不看屏幕的名字；源码注释写明只用于测试 [参考: ext-src\chromium-media-apps\chrome_switches.h:134-145]。按名字选的 `--auto-select-desktop-capture-source=<名字>` 不用：名字随界面语言变化，注释的例子 `"Entire screen"` 只在英文界面里匹配 [参考: ext-src\chromium-media-apps\chrome_switches.h:125-132]，开发板的 Edge 与系统是中文界面。`--auto-accept-this-tab-capture` 只自动接受采集当前标签页的请求，不选屏幕 [参考: ext-src\chromium-media-apps\chrome_switches.h:749-752]。两条自动选屏的注释写的都是扩展请求桌面采集的情形；对网页的 `getDisplayMedia` 是否同样生效、Edge 是否认这个开关，本机查不到 [推断]。选择框出现时它在盖板下面、不出现在屏上，`getDisplayMedia` 不返回，页面 30 秒后写 `error=timeout_after_40s`；开发板切片按这一行与 `KEY-SENT` 的应答判读，不看截图。
- 录屏一项不给 `--use-fake-device-for-media-stream`，也不给 `--use-fake-ui-for-media-stream`：后者按定义也作用于屏幕与标签页采集，源码注释建议改用不作用于屏幕采集的 `--auto-accept-camera-and-microphone-capture` [参考: ext-src\chromium-media-apps\content_switches.cc:739-743]。
- 共享屏幕时浏览器显示自己的"正在共享"提示条，这是浏览器的画面，测试页不画它。

## 命令行开关

| 开关 | 作用 | 依据 |
|---|---|---|
| `--force-dark-mode` | 让浏览器界面用深色 | [参考: ext-src\chromium-media-apps\ui_base_switches.h:60-61] |
| `--enable-logging` | 强制写日志（发行版缺省不写） | [参考: ext-src\chromium-media-apps\content_switches.cc:350-352] |
| `--log-file=<路径>` | 改日志文件名，不改记哪些事件 | [参考: ext-src\chromium-media-apps\content_switches.cc:502-504] |
| `--v=1` | 日志的详细级别 | 定义不在已下载的文件里 [推断] |
| `--autoplay-policy=<策略>` | 自动播放策略；取值 `no-user-gesture-required`、`user-gesture-required`、`document-user-activation-required` | [参考: ext-src\chromium-media-apps\media_switches.cc:40-61] |
| `--use-fake-device-for-media-stream` | 用假设备代替真实的摄像头与麦克风；录屏以外的 WebRTC 与录制项给 | [参考: ext-src\chromium-media-apps\media_switches.cc:230-233] |
| `--auto-accept-camera-and-microphone-capture` | 跳过摄像头与麦克风的授权提示；与 `--use-fake-ui-for-media-stream` 几乎相同，只是不作用于屏幕采集。WebRTC 与录制各项都给 | [参考: ext-src\chromium-media-apps\content_switches.cc:28-34] |
| `--auto-select-screen-capture-source` | 见上一节；只有 `edge-rec-screen` 给 | [参考: ext-src\chromium-media-apps\chrome_switches.h:134-145] |
| `--remote-debugging-port=<端口>` | 在指定端口开 HTTP 远程调试 | [参考: ext-src\chromium-media-apps\content_switches.cc:587-588] |
| `--disable-gpu-sandbox` | 关闭 GPU 进程的沙箱 | [参考: ext-src\chromium-media-apps\switches.cc:18-19] |
| `--disable-features=D3D12VideoEncodeAccelerator` | 关掉浏览器自己的 D3D12 编码器（特性缺省打开），编码器工厂只剩 Media Foundation；关 GPU 沙箱的两项 WebRTC H.264 给。本机 Edge 158 的 `msedge.dll` 里有这个特性名 | [参考: ext-src\chromium-media-apps\media_switches.cc:1580-1583]、[参考: ext-src\chromium-media-select\gpu_video_encode_accelerator_factory.cc:139-148] |
| `--allow-file-access-from-files` | `file:///` 页面可以用 `XMLHttpRequest` 读本地文件；MSE 放短片的四项给，`vid-mse.html` 读同目录的 WebM 短片。以前 MSE 四项给的 `--disable-features=ResolutionBasedDecoderPriority` 已去掉：`DecoderSelector` 只对不支持配置变化的流按分辨率排序（门槛高度 360），MSE 的流支持配置变化、不排序，排序函数也不读这一特性；开发板上带这一开关，页面录的内容仍选 `VpxVideoDecoder`、`Dav1dVideoDecoder`（驱动包 30.0.1207.653） | [参考: ext-src\chromium-media-select\decoder_selector.cc:59-73]、[参考: ext-src\chromium-media-select\decoder_selector.cc:370-377] |
| `--allow-third-party-modules` | 只撤掉沙箱进程"只装载微软签名的映像"这一项缓解策略，沙箱其余部分保留；`edge-rtc-h264-3p` 给 | [参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:501-510] |
| `--user-data-dir=<目录>`、`--no-first-run`、`--no-default-browser-check` | 独立的配置目录；不显示首次运行与默认浏览器检查 | [参考: ext-src\chromium-media-apps\chrome_switches.h:510] [参考: ext-src\chromium-media-apps\chrome_switches.h:531] [参考: ext-src\chromium-media-apps\chrome_switches.h:779] |
| `--disable-backgrounding-occluded-windows` | 被遮住的窗口不转入后台渲染（源码注释写明为测试而设）；盖板项给 | [参考: ext-src\chromium-media-apps\content_switches.cc:90-93] |
| `--disable-background-media-suspend` | 不立即挂起后台页面里的媒体；盖板项给 | [参考: ext-src\chromium-media-apps\media_switches.cc:148-150] |
| `--window-position=<x>,<y>`、`--window-size=<宽>,<高>` | 第一个窗口的位置与大小；盖板项给 `0,0` 与 `1280,800`，窗口开在主屏上、盖板下面 | [参考: ext-src\chromium-media-apps\chrome_switches.h:828-832] |

- 开发板上启用沙箱的浏览器 GPU 进程不写 D3D 用户态驱动的日志。要取解码器创建的日志行时另加 `--disable-gpu-sandbox`；判定硬件是否使用仍以缺省配置为准。
- `--force-dark-mode` 只管浏览器自己的界面；网页内容的深色由页面自己的背景与 `color-scheme` 保证。新窗口在页面提交之前的第一帧是否已是深色，还没有核实；核实用 `tools/board/r-vid-apps.sh firstframe`（[testing.md](testing.md)"应用验证"的开发板步骤），核实之前带 `-NoCover` 运行测试页的各步按不符合画面规则处理。运行器缺省不依赖这项核实：每一项都开在本项目画的深灰盖板下面，窗口不出现在屏上（[design.md](design.md)"盖板"）。
