gpu-win 的板上测试包：单元测试 exe、Vulkan 冒烟探针（vkmini/vkcompute/vkgfx）与视频编解码探针。
单元测试可单独运行；vkcompute/vkgfx 是离屏验证，不占屏幕。
Vulkan 验收由驱动包安装与 run-stage2-t4b.ps1 的 T4b-V 轮完成（装 ICD → 注册表 → vkmini ×3 →
vkcompute/vkgfx，判据按 -VulkanExpect）。
=====================================================

开发板：ROCK 5T，Windows 11 IoT Enterprise LTSC 26100 ARM64，pwsh 7。包里的 exe 都是 ARM64、只依赖系统 DLL（不用装 VC++ 运行库）。
设计与判别：见 docs/vulkan/README.md 与 docs/testing/board/graphics-probes/README.md 的探针表。

内容
  unit\src\...\*.exe     26 个 mesa 26.0.8 单元测试（ARM64，相对路径同 mesa\build\arm64），不碰 GPU、不要管理员
  mesa-unit-tests.json   单元测试清单（27 条：process_test 两组环境变量；3 条主机 Python 测试不在板上跑，列在 skipped）
  run-mesa-tests.ps1     执行单元测试（= tools\run-mesa-tests.ps1）
  vkmini.exe / .pdb      Vulkan 枚举（代替 vulkaninfo）：loader、instance、物理设备属性、驱动名、队列族、内存、扩展、limits
  vkcompute.exe / .pdb   离屏计算验证：dispatch（out = in*3+i）、fill+copy、重提交，逐项校验
  vkgfx.exe / .pdb       离屏图形管线验证：clear、三角形（gl_VertexIndex）、VBO+IBO+push 常量、深度测试、采样纹理、
                         重提交，逐像素校验（六项各自一行 TEST PASS/FAIL，最后一行 RESULT）
  build-info.txt         来源、工具链、每个 exe 的 dumpbin 结果
  SHA256SUMS             "<sha256>  <相对路径>"，不含它自己

0. 放置（电脑上，一次性）
     scp -r mesa\out\<本包目录名>  <开发板>:C:/rock5t/gpu/pkg/tests/
   核对：run-mesa-tests.ps1 每次启动时自动核对本包的 SHA256SUMS（-NoVerify 跳过）。

1. 单元测试（先跑；不需要 GPU、不需要 bringup、不需要管理员）
     pwsh -NoProfile -File C:\rock5t\gpu\pkg\tests\<本包>\run-mesa-tests.ps1
   结果：每个测试一行 PASS/FAIL/CRASH/TIMEOUT；最后 "RESULT: PASS"（退出码 0）。
   日志：C:\rock5t\gpu\logs\mesa-tests-<时间>\（summary.txt、summary.json、NN-<名字>.log）。
   只跑一部分：-Filter 'panfrost*'；放宽超时：-TimeoutScale 3。

2. Vulkan（驱动包的 vulkan\ 由 install-gpu 4b 装、验收走 run-stage2-t4b.ps1 的 T4b-V 轮（V1
   install-vulkan -VerifyOnly → V2 注册表 → V3 --load-icd → V4/V5 vkmini → V6 vkcompute →（gfx 档）
   V7 vkgfx，见 tools\README.md）。排查时用第 3 节的单独运行。

3. 单独运行（排查用）
     vkmini.exe [-v] [-q]            退出码 0 有设备 / 1 无设备 / 2 loader 加载失败 / 3 vkCreateInstance 失败 / 4 其它 Vulkan 错误
     vkmini.exe --load-icd C:\rock5t\gpu\vulkan\vulkan_panfrost.dll    不经 loader 加载 ICD：Win32 错误码、导出、接口协商
     $env:VK_LOADER_DEBUG='driver'; .\vkmini.exe          loader 找 ICD 的过程（stderr）
     $env:PANVK_DEBUG='startup'; .\vkmini.exe             PanVK 的设备探测（stderr 的 "MESA: info:" 行）
     vkcompute.exe [-d <序号>] [-n 4096] [-t 10000] [-c] [-v] [-q] [-x]      -c 优先 HOST_CACHED 内存类型
                                     退出码 0 全过 / 1 校验不符 / 2 loader / 3 instance / 4 Vulkan 错误（含 DEVICE_LOST）
                                     / 5 TIMEOUT / 6 没有合适设备；-x 故意改坏一个读回值（应 FAIL、退出码 1）
     vkgfx.exe [-d <序号>] [-s 64] [-t 10000] [-v] [-q] [-x]                -s 画布边长（16..2048、8 的倍数）
                                     六项：clear / triangle / vbo+ibo+push / depth / texture / resubmit，全部
                                     Vulkan 1.0/1.1 核心（VkRenderPass + VkFramebuffer，离屏 R8G8B8A8）；退出码同
                                     vkcompute；-x 翻转 clear 读回的一个像素（应 FAIL、退出码 1）
     vkvdec.exe [-caps] [-sync] [-h264] [-h265] [-vp9] [-av1] [-p010] [-bad] [-multi] [-all] [-any]
                                     Vulkan 视频解码探针（离屏、无窗口、屏幕上不绘制任何内容，退出码 0 全过 /
                                     1 有 FAIL）。-caps 列视频扩展、带 VIDEO_DECODE 的队列族与四种格式的能力
                                     和视频格式；-sync 跑时间线 "先等后信"、二值信号量在图形与视频队列之间
                                     各 100 轮、vkQueueWaitIdle / vkDeviceWaitIdle、空提交、事件与查询状态
                                     （正常帧 COMPLETE、截断码流 ERROR）；-h264 用 vdecprobe 的内置向量解码
                                     四段，每帧读回算 CRC32 与向量摘要比对。-h265/-vp9/-av1 用各自的向量解码
                                     （含 Main 10 / profile 2 / 10 位与胶片颗粒段）；-p010 只跑三种格式的
                                     10 位段，按 G10X6 两平面格式读回；-bad 查截断、片偏移越界与缺参考的
                                     查询状态和设备存活；-multi 两个会话交替提交；-all 依次跑以上各组。
                                     每项一行 TEST，末行 RESULT pass/fail/skip。缺省按适配器名选 Mali/RK3588；
                                     -any 选枚举到的第一台设备（电脑上用）。
     vkvenc.exe [-caps] [-params] [-h264] [-hevc] [-rc] [-bad] [-sync] [-all] [-selftest] [-any] [-out <目录>]
                                     Vulkan 视频编码探针（离屏、无窗口、屏幕上不绘制任何内容，退出码 0 全过 /
                                     1 有 FAIL）。-caps 列编码扩展、带 VIDEO_ENCODE 的队列族与两种编码格式的
                                     能力、视频格式与质量级别；-params 按
                                     FFmpeg 的缺省填法建 H.264 参数对象（POC 类型 0 与 2 两组），取回参数集
                                     码流并解析 SPS/PPS，比较覆盖表与 hasStd*Overrides；-h264 以 CQP 26 编
                                     640x480 与 1920x1080 各 60 帧（IDR 周期 30）、一组隔帧非参考、一组
                                     maxDpbSlots 0 的全 IDR（会话内存）与一组每槽单层 DPB，每帧用反馈查询
                                     取偏移与字节数并从码流缓冲读回片，与取回的参数集拼成 <名>.h264，源画面
                                     写 <名>.nv12；-hevc 跑六组（其中一组是 1366x768 覆盖：应用
                                     1366x768 的 SPS 被改成 pic 1368x768、右侧裁剪 1）＋两组固定计划
                                     （hevc-ref-c 三帧全 COMPLETE、hevc-ref-f 四帧
                                     第 4 帧 ERROR，核解码端 DPB 的两项，不写文件）＝八组，取回的
                                     VPS、SPS、PPS 按序拼在片之前写 <名>.hevc；-rc 以 1920x1080、30/1、
                                     GOP 30 跑四组：CBR 4 Mbit/s 的 H.264 与 H.265 各 270 帧、VBR 平均 4
                                     峰值 6 Mbit/s 的 H.264 60 帧、H.264 改码率一组（CBR 4 Mbit/s 270 帧，
                                     第 270 帧用 CONTROL 改到 2 Mbit/s 再编 270 帧）；按反馈字节数算实际
                                     码率并打印误差，CBR 每段整段判 ±10%（改码率组两段各按自己的目标判，
                                     另打印每段第一个 GOP 的码率，只记录），VBR 判逐帧瞬时码率的最大值
                                     不超过峰值的 1.1 倍；-bad 三项：dstBufferRange 4096 的 1080p
                                     IDR（期望 INSUFFICIENT_BITSTREAM_BUFFER_RANGE）、陈旧参考与非 IDR 的
                                     I（期望 ERROR），每项之后再编一帧 IDR 判 COMPLETE；-sync 把码流缓冲建在
                                     非主机可见内存，先由 3D 队列填 0xFF，3D 队列写输入 → 编码队列编码（二值
                                     信号量）→ 3D 队列把码流拷进主机可见缓冲（时间线信号量，先提交等待、后
                                     信号），同一帧另编一份直接写进主机可见的码流缓冲，两份逐字节比较，100 帧；
                                     -selftest 只跑纯数据自检（片前的四字节起始码、大载荷的部分复制、3 字节
                                     PPS 的 more_rbsp_data、H.264 与 H.265 的 level 换算表、H.265 的
                                     VPS/SPS/PPS 与片头解析），不打开 Vulkan，电脑上可跑；与其它组同给
                                     时只跑自检；-all 依次跑 -caps、-params、-h264、-hevc、-rc、-bad、-sync。
                                     缺省按适配器名选 Mali/RK3588；-any 选枚举到的第一台设备（电脑上用）。
                                     本驱动以外的设备：扩展与带 VIDEO_ENCODE 的队列族的存在性照实判
                                     PASS/SKIP，编码能力、视频格式、质量级别、参数集与各编码组只打印、
                                     记 SKIP。
   vkmini/vkcompute/vkgfx 会把驱动与 loader 的 WARN/ERROR 打成 "VK_DEBUG ..." 行（VK_EXT_debug_utils；-q 关掉）；崩溃时 stderr 有
   "CRASH: exception 0x... during step '...'" 与 "模块+偏移" 调用栈（用同目录的 .pdb 或 mesa\build\arm64 里的 PDB 还原）。
   UCRT 参数校验失败（例如把 W1 fd 交给 _dup/_close）时 stderr 有 "INVALID_PARAMETER during step '...'"
   与 "模块+偏移" 栈，退出码 11（--test-invalid-param 自测）；退出码 0xC0000409 而没有 CRASH/INVALID_PARAMETER 段 =
   fail-fast（/GS、abort 上报或没接住的参数校验）。
   注意：ssh 里直接跑，不要把输出重定向到文件（板上安全软件对逐次写文件很慢）。

4. 上板前 PC 自测（validation layer）：pwsh -File mesa\tests\build-tests.ps1 -Arch x64 -Validate
   编完 x64 依次跑 vkmini/vkcompute/vkgfx --validate（后两个带 -t 10000）：vkCreateInstance 启用 VK_LAYER_KHRONOS_validation
   （要 Vulkan SDK，缺层退出 3 不报假 PASS），消息按 severity 计数，末尾 "VALIDATION errors=N warnings=M perf=K"，
   errors>0 退出 7；任一不过脚本退出 1，输出存 out\x64\validate-<程序>.txt。改了测试程序先在 PC 跑过这个再上板（漏绑 vkCmdBindIndexBuffer 一类问题在 PC 可能被掩盖，上板才暴露）。
   板上没有 SDK：-Arch arm64 -Validate 报错退出。
