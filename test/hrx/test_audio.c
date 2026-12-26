// test_audio.c：hosttest_hrx 的用例之一，覆盖音频——音频的纯函数、驱动间消息、录音端点与包、输入音频驱动的
//   启动与收尾、_DSD 解析、电平、格式表与上下文清理回调（读仓库里的 hdmirxaud 的 INF 与源码）。
// 各组的说明见下面"单测组"一段。本文件单独编译，同 test/hosttest_hrx.c、其余 test/hrx/test_*.c 与 hdmirx、driver
//   下的 4 份源文件链接成 hosttest_hrx.exe（test/run-hrx.ps1）；节的先后由 hosttest_hrx.c 的 main 决定。
//   跨文件共用的类型、夹具与各节入口在 hosttest_hrx.h 声明；只在本文件用到的辅助保持 static。
// 文档：HRX-CAP
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// 单测组（原 test/hosttest_hrx.c 文件头的对应段落）：
// - HRX-CAP-AUD-SRC（音频的纯函数，hrx_calc.h）：采样率（HrxAudioFsFromAcr）——TMDS 用开发板实测的
//   CMU_TMDSQPCLK_FREQ 读数 37126（0x9106，148 504 000 Hz）与 18562（74 248 000 Hz，
//   audio/platform.md"接收控制器的音频"），N 与 CTS 按寄存器位构造（4096/148500、6272/165000、
//   6144/148500、6272/82500；另 CTS 为 0、N=24576 超出接受范围、原始值恰为 88200），
//   以及 1% 容差的上下边界（48 480 与 48 481、47 520 与 47 519、32 320 与 32 321 Hz）与两档之间的读数。
//   AUPLL 频率（HrxPllRateRk3588）——开发板实测的 AUPLL_CON0～CON2 = 0x00000106、0x00000082、
//   0xFFFF24DD（audio/platform.md，计算得 786 431 991 Hz），另负小数 k、s=0 与 p=0 三个分支，
//   以及 TRM 范围的边界（m 为 63 与 64、s 为 6 与 7、m 为 0 加负小数时返回 0 而不回绕）。
//   时钟计划（HrxAudClkPlan）——AUPLL 786 431 991 Hz 下三种采样率与 ±450 ppm 的分子分母、
//   CLKSEL_CON(139) 写值与实际频率、分子小于 4 且分母为奇数时的放大规则、输入为 0 时的全 0 输出；
//   写入前的判定（HrxAudClkPlanCheck）——AUPLL 范围的上下界、全 0 计划、分子为 0 与分子大于分母。
//   微调（HrxAudTune）——速度式 PI 的逐项算例（死区边界 ±16 与 ±17、首轮不加比例项、积分向零取整、
//   水位回落时比例项抵消、±1000 的上下限）、水位 0 保持、上溢与下溢位要求重设、采样率换档要求重设与
//   FsNow 为 0 不重设；另有闭环仿真：水位按"每 ppm 每轮漂 0.016～0.096 项"的对象模型变化，读数加
//   ±8 项起伏，信号源偏 −950～+950 ppm，4000 轮内水位离目标不超过 300 项，最后 800 轮的平均偏差在
//   ±24 项、平均微调量与信号源偏差相差不超过 60 ppm。FIFO 状态还没有开发板实测读数，增益与范围是
//   按对象模型设的值，接信号源上板后按读数再定。
// - HRX-CAP-AUD-IF（驱动间接口的消息布局，hrx_audio_if.h）：HRX_AUDIO_MSG 的大小 28 与七个字段的
//   偏移（Size 0、Version 4、Type 8、Generation 12、Valid 16、SampleRate 20、Channels 24）、版本 1、
//   两个类型、声道 2 与回调对象名。布局是采集驱动与输入音频驱动两个工程编译时共用的接口契约，
//   输入即两个工程按它编码与解码的取值（audio/design.md"HRX-CAP-AUD-IF"）；消息核对
//   （HrxAudioMsgCheck）另输入 Size 不足与版本不符的边界（Size 27 与 32、Version 0 与 2）。
//   接口还没有在开发板上运行过，没有开发板实测读数。
// - HRX-CAP-AUD-EP（录音端点的纯函数与桥引脚类别，hdmirxaud/aud_calc.h）：桥引脚类别初始化器
//   AUD_BRIDGE_PIN_CATEGORY_INIT 按 GUID 16 字节布局展开为 KSNODETYPE_DIGITAL_AUDIO_INTERFACE
//   （USB 外部终端 0x0602，首字节 0xE2、Data1 = 0xDFF21FE2），并与开发板实测误报为 "Microphone" 时的
//   KSNODETYPE_MICROPHONE（终端 0x0201，Data1 = 0xDFF21BE1）对照；帧字节数、包字节数、包帧数与
//   静音时钟周期（缓冲 19 200 字节、两包、16 位 2 声道 → 每包 9 600 字节、2 400 帧；48 kHz
//   → 周期 500 000（100 ns）、44.1 kHz → 544 217（向下取整）、32 kHz → 750 000）。包缓冲的几何、
//   DMA 环到包缓冲的复制、追账、静音时钟、格式表、INF 一致性，以及拔插与改分辨率期间插孔恒连接与
//   DMA/静音时钟连续切换在节 audio ep packets（输入见该节的函数头：开发板实测的三次建流请求 2 包 ×
//   1 280 / 1 764 / 1 920 字节、板载麦克风的 48 字节设备格式，以及拔插与改分辨率的四条状态消息）。
//   同一节核对 DMA 写位置的换算（`AudCalcDmaWritePos`）：偏移 12064 是开发板实测的起始写位置
//   （48000 Hz、2 包 × 1920 字节），环长 16384 与基址 0x0A3F0000 中前者取 `AUD_DMA_RING_BYTES`、
//   后者是设想值（开发板日志没有记录缓冲的物理地址）；另按评审场景核对"通道没在跑时读到 0"的
//   那一次被跳过、下一次按真实位置只交 512 字节。
// - 输入音频驱动的启动与收尾（hdmirxaud/aud_calc.h，节名 audio prepare）：资源核对
//   （AudCalcCheckResources）——开发板实测：ACPI\RKCP3009\0 收到的翻译后资源为内存 1 块
//   0xFDDF8000+0x1000、中断 1 个（驱动日志 "prepare: memory window is 0xFDDF8000+0x1000"，
//   个数核对已通过），期望合格；窗口常量与 HRXA 的 _CRS（Memory32Fixed 0xFDDF8000, 0x1000）
//   一致；另构造个数 0 与 2、基址 0xFDDF（截掉低 16 位的写法）、0xFDDF9000、4 GB 以上与长度
//   0x2000。收尾等端点工作项的时限 2000 ms，远小于 PnP 等待的 0x12C 秒。
// - 输入音频驱动的 _DSD 解析（hdmirxaud/aud_calc.h 的 AudCalcParseDsd，节名 audio dsd）：缓冲按
//   acpiioct.h 的 V1 布局构造。开发板实测：ACPI.sys 对 HRXA 的 rockchip,rx 交来 type 0、length 8 的
//   整数（驱动日志 "_DSD rockchip,rx is not an integer (type 0, length 8)"），HRXA 写的值为 21、
//   rockchip,dma 为 "DMA2"——这块缓冲（98 字节，rx 的值在偏移 86，长度与偏移按
//   ACPI_METHOD_ARGUMENT_LENGTH 由脚本算出）期望合格。另构造 4 字节整数 21（合格，94 字节）、
//   8 字节 0x100000015（超出 32 位，写出原值）、rx 的类型取 ACPI_METHOD_ARGUMENT_* 其余四个值
//   1～4 与整数长度 2（不是整数）、31/32/4 字节 0xFFFFFFFF（范围）、"DMA1" 与不带结尾 0 的
//   "DMA2" 与整数型的 dma、缺键、未知键与重复键、不带结尾 0 的键、裸字符串成员、头的签名与长度、
//   个数 3、UUID、属性包的类型与越界。
// - 输入音频驱动上下文清理回调的 IRQL 约定（hdmirxaud/aud_calc.h 的 AudCalcCleanupMayTearDown，节名
//   audio cleanup）：判据在 PASSIVE_LEVEL 为 1，APC 1、DISPATCH 2、CLOCK 13 与 255 为 0；另读
//   hdmirxaud\aud_driver.c 里 AudEvtContextCleanup 的函数体（注释清空后），核对两条收尾调用都在、
//   不再按 IRQL 分支跳过、约定由 NT_ASSERT 钉住，且那一行写在对数收尾之前。
#include "hosttest_hrx.h"

// =====================================================================================================================
// 音频的纯函数（HRX-CAP-AUD-SRC）：采样率、AUPLL 频率、时钟计划与微调
// =====================================================================================================================
// ACR 包体寄存器的构造：CTS 放进 PB3_0 的第 1～3 字节、N 放进 PB7_4 的第 0～2 字节，高位字节在前。
static uint32_t
AcrPb3_0 (uint32_t Cts)
{
  return (((Cts >> 16) & 0x0Fu) << 8) | (((Cts >> 8) & 0xFFu) << 16) | ((Cts & 0xFFu) << 24);
}

static uint32_t
AcrPb7_4 (uint32_t N)
{
  return ((N >> 16) & 0x0Fu) | (((N >> 8) & 0xFFu) << 8) | ((N & 0xFFu) << 16);
}

void
TestAudioFs (void)
{
  uint32_t raw;

  Section("audio fs");
  // 包体字节的拼法：开发板上读到的两组寄存器值（CTS 148500 与 165000、N 4096 与 6272）。
  Check(HrxAcrCts(0x14440200u) == 148500u && HrxAcrCts(0x88840200u) == 165000u &&
        HrxAcrN(0x00001000u) == 4096u && HrxAcrN(0x00801800u) == 6272u,
        "ACR fields: CTS from bytes 1-3 of PB3_0, N from bytes 0-2 of PB7_4, high byte first");
  Check(AcrPb3_0(148500u) == 0x14440200u && AcrPb7_4(6272u) == 0x00801800u,
        "test builders reproduce the board register values");
  // TMDS 时钟用开发板实测的 CMU_TMDSQPCLK_FREQ 读数（audio/platform.md"接收控制器的音频"）：
  // 37126（0x9106，148 504 000 Hz）与 18562（74 248 000 Hz）。原始采样率四舍五入到整 Hz。
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00001000u, &raw) == 32000u && raw == 32001u,
        "N=4096 CTS=148500 at TMDS 148504000 Hz -> raw 32001 (32000.86), accepted 32000");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x88840200u, 0x00801800u, &raw) == 44100u && raw == 44101u,
        "N=6272 CTS=165000 at TMDS 148504000 Hz -> raw 44101, accepted 44100");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00001800u, &raw) == 48000u && raw == 48001u,
        "N=6144 CTS=148500 at TMDS 148504000 Hz -> raw 48001, accepted 48000");
  raw = 0u;
  Check(HrxAudioFsFromAcr(18562u, 0x44420100u, 0x00801800u, &raw) == 44100u && raw == 44099u,
        "N=6272 CTS=82500 at TMDS 74248000 Hz -> raw 44099 (44098.81), accepted 44100");
  raw = 0xFFFFFFFFu;
  Check(HrxAudioFsFromAcr(37126u, 0x00000000u, 0x00801800u, &raw) == 0u && raw == 0u,
        "CTS = 0 -> 0 (invalid), raw 0");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x14440200u, 0x00006000u, &raw) == 0u && raw == 192005u,
        "N=24576 CTS=148500 -> raw 192005, out of the accepted rates -> 0");
  raw = 0u;
  Check(HrxAudioFsFromAcr(37126u, 0x77D20000u, 0x00001000u, &raw) == 0u && raw == 88200u,
        "raw 88200 (over the declared rates) -> 0");
  // 1% 容差的边界：TMDS 读数 1（4 kHz）、CTS 125，原始采样率 = N ÷ 4，正好落在整 Hz 上。
  raw = 0u;
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(48480u * 4u), &raw) == 48000u && raw == 48480u,
        "raw 48480 (+1.0%% of 48000) -> accepted 48000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(48481u * 4u), &raw) == 0u && raw == 48481u,
        "raw 48481 (just over +1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(47520u * 4u), &raw) == 48000u && raw == 47520u,
        "raw 47520 (-1.0%% of 48000) -> accepted 48000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(47519u * 4u), &raw) == 0u && raw == 47519u,
        "raw 47519 (just over -1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(32320u * 4u), &raw) == 32000u && raw == 32320u,
        "raw 32320 (+1.0%% of 32000) -> accepted 32000");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(32321u * 4u), &raw) == 0u && raw == 32321u,
        "raw 32321 (just over +1%%) -> 0");
  Check(HrxAudioFsFromAcr(1u, AcrPb3_0(125u), AcrPb7_4(46000u * 4u), &raw) == 0u && raw == 46000u,
        "raw 46000 (between 44.1 and 48 khz, 4.2%% from 48000) -> 0");
}

void
TestAudioPll (void)
{
  Section("audio pll");
  // AUPLL_CON0～CON2 的取值来自开发板实测（audio/platform.md"接收控制器的音频"）；
  // 负小数、s 与 p 的分支按寄存器位构造。
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0x000024DDu, 24000000ull) == 786431991ull,
        "AUPLL m=262 p=2 s=2 k=9437 -> 786431991 Hz (786432000 table row)");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0xFFFF24DDu, 24000000ull) == 786431991ull,
        "board reading Con2 = 0xFFFF24DD masks to k = 9437 -> 786431991 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000082u, 0x0000DB23u, 24000000ull) == 785568008ull,
        "k = 0xDB23 (bit15 set, negative fraction) -> 785568008 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000002u, 0x000024DDu, 24000000ull) == 3145727966ull,
        "s = 0 keeps the pre-shift rate -> 3145727966 Hz");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000000u, 0x000024DDu, 24000000ull) == 24000000ull,
        "p = 0 -> parent rate (mainline recalc behavior)");
  // TRM 的硬件范围（64 <= m <= 1023、0 <= s <= 6）之外的读数算不出频率，返回 0；
  // m = 0 加负小数的读数不得回绕成很大的频率（期望值由脚本按同一算式算出）。
  Check(HrxPllRateRk3588(0x00000040u, 0x00000082u, 0x00000000u, 24000000ull) == 192000000ull,
        "m = 64 (lowest in range) p=2 s=2 k=0 -> 192000000 Hz");
  Check(HrxPllRateRk3588(0x0000003Fu, 0x00000082u, 0x00000000u, 24000000ull) == 0ull,
        "m = 63 (below 64) -> 0");
  Check(HrxPllRateRk3588(0x00000000u, 0x00000082u, 0x0000DB23u, 24000000ull) == 0ull,
        "m = 0 with a negative fraction -> 0, no unsigned wrap");
  Check(HrxPllRateRk3588(0x00000106u, 0x000001C2u, 0x000024DDu, 24000000ull) == 0ull,
        "s = 7 (above 6) -> 0");
  Check(HrxPllRateRk3588(0x00000106u, 0x00000182u, 0x000024DDu, 24000000ull) == 49151999ull,
        "s = 6 (highest in range) -> 49151999 Hz");
}

void
TestAudioPlan (void)
{
  // 源频率由开发板实测的 AUPLL 寄存器读数计算（真实输入，audio/platform.md）。
  const uint64_t aupll = HrxPllRateRk3588(0x00000106u, 0x00000082u, 0xFFFF24DDu, 24000000ull);
  HRX_AUD_CLK_PLAN p;
  uint32_t m;
  uint32_t n;

  Section("audio plan");
  Check(aupll == 786431991ull, "plan source is the board AUPLL reading 786431991 Hz");
  // 三种采样率与 ±450 ppm 的分子分母、CLKSEL_CON(139) 写值与实际频率（audio/design.md 的表）。
  HrxAudClkPlan(aupll, 6144000ull, &p);
  Check(p.Clksel138Write == 0x01FF0100u && p.Clksel140Write == 0x00010001u &&
        p.Clkgate61Write == 0x70000000u,
        "fixed writes: 138 = 0x01FF0100 (wen 0x01FF, mux AUPLL, div /1), 140 = 0x00010001 (wen 0x0001, frac), gate61 = 0x70000000 (wen 0x7000, ungate)");
  Check(p.Clksel139Write == 0x00010080u && p.ActualHz == 6143999ull,
        "48000 ppm 0: 1/128 -> 139 = 0x00010080, actual 6143999 Hz");
  HrxAudClkPlan(aupll, 6146765ull, &p);
  Check(p.Clksel139Write == 0x014AA4EDu && p.ActualHz == 6146764ull,
        "48000 ppm +450: 330/42221 -> 139 = 0x014AA4ED, actual 6146764 Hz");
  HrxAudClkPlan(aupll, 6141235ull, &p);
  Check(p.Clksel139Write == 0x01279391u && p.ActualHz == 6141235ull,
        "48000 ppm -450: 295/37777 -> 139 = 0x01279391, actual 6141235 Hz");
  HrxAudClkPlan(aupll, 5644800ull, &p);
  Check(p.Clksel139Write == 0x00935000u && p.ActualHz == 5644799ull,
        "44100 ppm 0: 147/20480 -> 139 = 0x00935000, actual 5644799 Hz");
  HrxAudClkPlan(aupll, 5647340ull, &p);
  Check(p.Clksel139Write == 0x0162C091u && p.ActualHz == 5647340ull,
        "44100 ppm +450: 354/49297 -> 139 = 0x0162C091, actual 5647340 Hz");
  HrxAudClkPlan(aupll, 5642260ull, &p);
  Check(p.Clksel139Write == 0x013FADAFu && p.ActualHz == 5642259ull,
        "44100 ppm -450: 319/44463 -> 139 = 0x013FADAF, actual 5642259 Hz");
  HrxAudClkPlan(aupll, 4096000ull, &p);
  Check(p.Clksel139Write == 0x000100C0u && p.ActualHz == 4095999ull,
        "32000 ppm 0: 1/192 -> 139 = 0x000100C0, actual 4095999 Hz");
  HrxAudClkPlan(aupll, 4097843ull, &p);
  Check(p.Clksel139Write == 0x00DCA4EDu && p.ActualHz == 4097843ull,
        "32000 ppm +450: 220/42221 -> 139 = 0x00DCA4ED, actual 4097843 Hz");
  HrxAudClkPlan(aupll, 4094157ull, &p);
  Check(p.Clksel139Write == 0x00513CC7u && p.ActualHz == 4094157ull,
        "32000 ppm -450: 81/15559 -> 139 = 0x00513CC7, actual 4094157 Hz");
  // 目标频率的取整式：标称 + round(标称 × |ppm| ÷ 10^6)（带符号）。
  Check(HrxAudTargetHz(6144000ull, 450) == 6146765ull && HrxAudTargetHz(6144000ull, -450) == 6141235ull,
        "target 48000: +450 -> 6146765, -450 -> 6141235");
  Check(HrxAudTargetHz(5644800ull, 450) == 5647340ull && HrxAudTargetHz(5644800ull, -450) == 5642260ull,
        "target 44100: +450 -> 5647340, -450 -> 5642260");
  Check(HrxAudTargetHz(4096000ull, 450) == 4097843ull && HrxAudTargetHz(4096000ull, -450) == 4094157ull,
        "target 32000: +450 -> 4097843, -450 -> 4094157");
  Check(HrxAudTargetHz(6144000ull, 0) == 6144000ull, "ppm 0 keeps the nominal rate");
  // 放大规则：分子小于 4 且分母为奇数时放大；分母为偶数与分子为 0 时不放大。
  m = 1u;
  n = 3u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 4u && n == 12u, "enlarge 1/3 (odd denominator) -> 4/12");
  m = 1u;
  n = 128u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 1u && n == 128u, "keep 1/128 (even denominator)");
  m = 0u;
  n = 5u;
  HrxAudFracEnlarge(&m, &n);
  Check(m == 0u && n == 5u, "keep 0/5 (zero numerator)");
  // AUPLL ÷ 3 的目标（设想输入）：逼近得 1/3，放大为 4/12，实际频率恰为目标。
  HrxAudClkPlan(aupll, 262143997ull, &p);
  Check(p.Clksel139Write == 0x0004000Cu && p.ActualHz == 262143997ull,
        "target 262143997 (AUPLL/3): 1/3 enlarged to 4/12 -> 139 = 0x0004000C, actual 262143997 Hz");
  // 输入为 0 时输出全 0（调用方不得写入）。
  HrxAudClkPlan(0ull, 6144000ull, &p);
  Check(p.Clksel138Write == 0u && p.Clksel139Write == 0u && p.Clksel140Write == 0u &&
        p.Clkgate61Write == 0u && p.ActualHz == 0ull,
        "zero AUPLL rate -> all-zero plan");
  HrxAudClkPlan(aupll, 0ull, &p);
  Check(p.ActualHz == 0ull && p.Clksel139Write == 0u, "zero target -> all-zero plan");
  // 写入前的计划判定（HrxAudClkPlanCheck）：判定次序为 AUPLL 范围、固定写值、分子分母。
  // 分子分母与实际频率由脚本按同一算式算出。
  HrxAudClkPlan(aupll, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_OK, "check: board AUPLL, 48000 Hz -> ok");
  HrxAudClkPlan(aupll, 0ull, &p);
  Check(HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FIXED, "check: all-zero plan (zero target) -> fixed writes");
  HrxAudClkPlan(0ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(0ull, &p) == HRX_AUD_PLAN_BAD_AUPLL, "check: AUPLL 0 -> AUPLL range");
  HrxAudClkPlan(24000000ull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x0020007Du && HrxAudClkPlanCheck(24000000ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: AUPLL 24000000 (p = 0 reading) -> AUPLL range, although 32/125 is a usable fraction");
  HrxAudClkPlan(37000000ull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x03001211u && HrxAudClkPlanCheck(37000000ull, &p) == HRX_AUD_PLAN_OK,
        "check: AUPLL 37000000 (lower bound) -> ok, 768/4625");
  HrxAudClkPlan(36999999ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(36999999ull, &p) == HRX_AUD_PLAN_BAD_AUPLL, "check: AUPLL 36999999 -> AUPLL range");
  HrxAudClkPlan(0xFFFFFFFFull, 6144000ull, &p);
  Check(p.Clksel139Write == 0x004FD7B9u && HrxAudClkPlanCheck(0xFFFFFFFFull, &p) == HRX_AUD_PLAN_OK,
        "check: AUPLL 4294967295 (upper bound) -> ok, 79/55225");
  HrxAudClkPlan(0x100000000ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(0x100000000ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: AUPLL 4294967296 (above the 32-bit cache) -> AUPLL range");
  HrxAudClkPlan(4611686018426955912ull, 6144000ull, &p);
  Check(HrxAudClkPlanCheck(4611686018426955912ull, &p) == HRX_AUD_PLAN_BAD_AUPLL,
        "check: the wrapped rate of the old m = 0 negative-fraction reading -> AUPLL range");
  HrxAudClkPlan(aupll, 1ull, &p);
  Check(p.Clksel139Write == 0x00000001u && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FRAC,
        "check: target 1 Hz -> numerator 0 -> fraction");
  HrxAudClkPlan(aupll, 1000000000ull, &p);
  Check(p.Clksel139Write == 0x39ED2D8Eu && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_BAD_FRAC,
        "check: target above AUPLL -> 14829/11662, numerator above denominator -> fraction");
  HrxAudClkPlan(aupll, aupll, &p);
  Check(p.Clksel139Write == 0x00040004u && HrxAudClkPlanCheck(aupll, &p) == HRX_AUD_PLAN_OK,
        "check: target equal to AUPLL -> 4/4 -> ok");
}

// 闭环仿真的一次运行：水位真值以千分之一项计，每轮按 G（千分之一项/ppm）×（信号源偏差 − 微调量）变化；
// 读数是真值四舍五入再加 ±Noise 项的伪随机起伏（至少 1，水位 0 另有含义）。返回 1 表示满足收敛条件。
static int
AudioTuneSim (int32_t G, int32_t Delta, int32_t Noise, int32_t *WorstOut, int32_t *MeanErrOut, int32_t *MeanPpmOut)
{
  HRX_AUD_TUNE t;
  int64_t      truth = (int64_t)HRX_AUD_FIFO_TARGET * 1000;
  uint32_t     pre = 0u;
  int32_t      ppm = 0;
  int32_t      worst = 0;
  int64_t      sumErr = 0;
  int64_t      sumPpm = 0;
  uint32_t     seed = 12345u;
  int32_t      k;

  for (k = 0; k < 4000; k++) {
    int64_t  read;
    int32_t  err;

    seed = seed * 1103515245u + 12345u;
    read = (truth + 500) / 1000 + (Noise != 0 ? (int32_t)((seed >> 16) % (uint32_t)(2 * Noise + 1)) - Noise : 0);
    if (read < 1) {
      read = 1;
    }
    HrxAudTune((uint32_t)read, pre, ppm, 48000u, 48000u, &t);
    if (t.Reset != 0u) {
      return 0;
    }
    ppm = t.Ppm;
    pre = t.Level;
    truth += (int64_t)G * (Delta - ppm);
    err = (int32_t)((truth - (int64_t)HRX_AUD_FIFO_TARGET * 1000) / 1000);
    if (err < 0) {
      err = -err;
    }
    if (err > worst) {
      worst = err;
    }
    if (k >= 3200) {
      sumErr += truth - (int64_t)HRX_AUD_FIFO_TARGET * 1000;
      sumPpm += ppm;
    }
  }
  *WorstOut = worst;
  *MeanErrOut = (int32_t)(sumErr / 800 / 1000);
  *MeanPpmOut = (int32_t)(sumPpm / 800);
  return worst < 300 && *MeanErrOut >= -24 && *MeanErrOut <= 24 && *MeanPpmOut - Delta >= -60 &&
         *MeanPpmOut - Delta <= 60;
}

void
TestAudioTune (void)
{
  static const int32_t kG[] = { 16, 24, 48, 96 };
  static const int32_t kDelta[] = { -950, -600, -300, -100, -20, 0, 20, 100, 300, 600, 950 };
  static const int32_t kNoise[] = { 0, 8, 16 };
  HRX_AUD_TUNE t;
  uint32_t     gi;
  uint32_t     di;
  uint32_t     ni;
  uint32_t     runs = 0u;
  uint32_t     bad = 0u;

  Section("audio tune");
  // 逐项算例：速度式 PI，新值 = 当前 + 偏差 ÷ 2（向零取整）+ 4 ×（本轮 − 上一轮），死区 ±16 内保持。
  HrxAudTune(512u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 0 && t.Level == 512u, "level 512 (at target) -> keep 0");
  HrxAudTune(528u, 520u, 37, 48000u, 48000u, &t);
  Check(t.Ppm == 37 && t.Level == 528u, "offset +16 (inside the dead band) -> keep the current 37 ppm");
  HrxAudTune(496u, 500u, -12, 48000u, 48000u, &t);
  Check(t.Ppm == -12, "offset -16 (inside the dead band) -> keep -12 ppm");
  HrxAudTune(529u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == 76 && t.Level == 529u, "offset +17, rose 17 -> 0 + 8 + 68 = 76 ppm");
  HrxAudTune(529u, 0u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == 8, "offset +17 on the first poll (previous level unknown) -> integral only, 8 ppm");
  HrxAudTune(495u, 512u, 0, 48000u, 48000u, &t);
  Check(t.Ppm == -76, "offset -17, fell 17 -> 0 - 8 - 68 = -76 ppm (the half rounds toward zero)");
  HrxAudTune(540u, 560u, 200, 48000u, 48000u, &t);
  Check(t.Ppm == 134, "offset +28 but falling 20 -> 200 + 14 - 80 = 134 ppm");
  HrxAudTune(900u, 700u, 900, 48000u, 48000u, &t);
  Check(t.Ppm == 1000, "far above and rising -> clamped to +1000 ppm");
  HrxAudTune(100u, 300u, -900, 48000u, 48000u, &t);
  Check(t.Ppm == -1000, "far below and falling -> clamped to -1000 ppm");
  // 水位为 0：没有样本，保持当前值；水位照记 0。
  HrxAudTune(0u, 512u, 55, 48000u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 55 && t.Level == 0u, "level 0 -> keep 55 ppm, level stored as 0");
  // 上溢与下溢：要求重设，水位清 0、微调量回 0。
  HrxAudTune(0x01000020u, 512u, 120, 48000u, 48000u, &t);
  Check(t.Reset == 1u && t.Ppm == 0 && t.Level == 0u, "overflow bit24 -> reset, level and ppm cleared");
  HrxAudTune(0x02000020u, 512u, -120, 48000u, 48000u, &t);
  Check(t.Reset == 1u && t.Ppm == 0 && t.Level == 0u, "underflow bit25 -> reset, level and ppm cleared");
  // 采样率：换档要求重设；同一档与 FsNow 为 0（求不出，由调用方关音频）不在这里重设。
  HrxAudTune(512u, 512u, 0, 48000u, 44100u, &t);
  Check(t.Reset == 1u && t.Level == 0u, "fs 44100 -> 48000 -> reset");
  HrxAudTune(512u, 512u, 0, 44100u, 44100u, &t);
  Check(t.Reset == 0u, "same fs -> no reset");
  HrxAudTune(512u, 512u, 30, 0u, 48000u, &t);
  Check(t.Reset == 0u && t.Ppm == 30, "fs unknown (0) -> no reset here, keep 30 ppm");

  // 闭环仿真：四种对象增益 × 十一种信号源偏差 × 三档读数起伏。
  for (gi = 0u; gi < sizeof(kG) / sizeof(kG[0]); gi++) {
    for (di = 0u; di < sizeof(kDelta) / sizeof(kDelta[0]); di++) {
      for (ni = 0u; ni < sizeof(kNoise) / sizeof(kNoise[0]); ni++) {
        int32_t worst = 0;
        int32_t meanErr = 0;
        int32_t meanPpm = 0;

        runs++;
        if (AudioTuneSim(kG[gi], kDelta[di], kNoise[ni], &worst, &meanErr, &meanPpm) == 0) {
          if (bad == 0u) {
            Check(0, "first miss: gain %d/1000, source %+d ppm, noise %d: worst %d, tail error %d, tail ppm %d",
                  kG[gi], kDelta[di], kNoise[ni], worst, meanErr, meanPpm);
          }
          bad++;
        }
      }
    }
  }
  Check(bad == 0u, "closed loop: %u runs converge (worst < 300, tail error within 24, tail ppm within 60 of the source)",
        runs);
}

// =====================================================================================================================
// 驱动间接口的消息布局与核对（HRX-CAP-AUD-IF）：采集驱动与输入音频驱动两个工程编译时共用
// hrx_audio_if.h，偏移逐项锁定
// =====================================================================================================================
void
TestAudioMsg (void)
{
  HRX_AUDIO_MSG m;

  Section("audio msg");
  Check(sizeof(HRX_AUDIO_MSG) == 28u,
        "HRX_AUDIO_MSG is 28 bytes (seven 32-bit fields)");
  Check(offsetof(HRX_AUDIO_MSG, Size) == 0u, "Size at 0");
  Check(offsetof(HRX_AUDIO_MSG, Version) == 4u, "Version at 4");
  Check(offsetof(HRX_AUDIO_MSG, Type) == 8u, "Type at 8");
  Check(offsetof(HRX_AUDIO_MSG, Generation) == 12u, "Generation at 12");
  Check(offsetof(HRX_AUDIO_MSG, Valid) == 16u, "Valid at 16");
  Check(offsetof(HRX_AUDIO_MSG, SampleRate) == 20u, "SampleRate at 20");
  Check(offsetof(HRX_AUDIO_MSG, Channels) == 24u, "Channels at 24");
  Check(HRX_AUDIO_MSG_VERSION == 1u && HRX_AUDIO_MSG_BYTES == 28u && HRX_AUDIO_MSG_CHANNELS == 2u,
        "message version 1, 28 bytes, 2 channels (audio/design.md HRX-CAP-AUD-IF)");
  Check(HRX_AUDIO_MSG_TYPE_STATUS == 1u && HRX_AUDIO_MSG_TYPE_QUERY == 2u,
        "type 1 = status from the capture driver, 2 = query from the input audio driver");
  Check(wcscmp(HRX_AUDIO_CALLBACK_NAME, L"\\Callback\\RkHdmiRxAudio") == 0,
        "the callback object name is \\Callback\\RkHdmiRxAudio");
  // 消息核对（HrxAudioMsgCheck）：两种驱动都先比 Size 与 Version 再读 Type。接口还没有在
  // 开发板上运行过，输入取边界与设想值：恰好 28 与未来版本按 Size 追加字段（32）时通过，
  // 差一字节（27）判短，版本 0 与 2 判不符。
  m.Size = 28u; m.Version = 1u; m.Type = 1u; m.Generation = 7u; m.Valid = 1u;
  m.SampleRate = 48000u; m.Channels = 2u;
  Check(HrxAudioMsgCheck(&m) == 0u, "size 28, version 1 -> ok");
  m.SampleRate = 0u; m.Valid = 0u;
  Check(HrxAudioMsgCheck(&m) == 0u, "an invalid-status message passes the same check");
  m.Size = 32u;
  Check(HrxAudioMsgCheck(&m) == 0u, "size 32 (a future version appending fields) -> ok, read by its size");
  m.Size = 27u;
  Check(HrxAudioMsgCheck(&m) == 1u, "size 27 (one byte short) -> too small");
  m.Size = 0u;
  Check(HrxAudioMsgCheck(&m) == 1u, "size 0 -> too small");
  m.Size = 28u; m.Version = 0u;
  Check(HrxAudioMsgCheck(&m) == 2u, "version 0 -> version mismatch");
  m.Version = 2u;
  Check(HrxAudioMsgCheck(&m) == 2u, "version 2 -> version mismatch");
  Check(HrxAudioMsgCheck(NULL) == 1u, "a NULL message is refused as too small");
}

// =====================================================================================================================
// 录音端点的纯函数与桥引脚类别（HRX-CAP-AUD-EP）：桥引脚类别 GUID、帧字节数、包字节数、包帧数、
// 静音时钟周期与 DMA 环几何。头 hdmirxaud/aud_calc.h 仅含标准整数类型，主机与本驱动编译同一份定义
// =====================================================================================================================
void
TestAudioEp (void)
{
  typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
  } AUD_GUID_LAYOUT;
  // KSNODETYPE_DIGITAL_AUDIO_INTERFACE ({DFF21FE2-F70F-11D0-B917-00A0C9223196}) 的 16 字节小端内存布局
  static const uint8_t kExpectedDigitalAudioIf[16] = {
    0xE2u, 0x1Fu, 0xF2u, 0xDFu, 0x0Fu, 0xF7u, 0xD0u, 0x11u,
    0xB9u, 0x17u, 0x00u, 0xA0u, 0xC9u, 0x22u, 0x31u, 0x96u
  };
  // 开发板实测：桥引脚使用 KSNODETYPE_MICROPHONE ({DFF21BE1-F70F-11D0-B917-00A0C9223196}，USB 终端 0x0201)
  // 时，MMDevices\Audio\Capture 将录音端点形态与描述上报为 "state 0x8 | Microphone | ROCK 5T HDMI Input"
  static const uint8_t kBoardMicrophoneGuid[16] = {
    0xE1u, 0x1Bu, 0xF2u, 0xDFu, 0x0Fu, 0xF7u, 0xD0u, 0x11u,
    0xB9u, 0x17u, 0x00u, 0xA0u, 0xC9u, 0x22u, 0x31u, 0x96u
  };
  const AUD_GUID_LAYOUT bridgeCat = AUD_BRIDGE_PIN_CATEGORY_INIT;

  Section("audio ep");
  // 桥引脚类别：单一来源 AUD_BRIDGE_PIN_CATEGORY_INIT 展开为 KSNODETYPE_DIGITAL_AUDIO_INTERFACE（终端 0x0602）
  Check(sizeof(bridgeCat) == 16u && memcmp(&bridgeCat, kExpectedDigitalAudioIf, 16u) == 0,
        "bridge pin category is KSNODETYPE_DIGITAL_AUDIO_INTERFACE {DFF21FE2-F70F-11D0-B917-00A0C9223196}");
  Check(bridgeCat.Data1 - AUD_USB_TERMINAL_BASE == 0x0602u && AUD_USB_TERMINAL_DIGITAL_AUDIO_IF == 0x0602u,
        "bridge pin USB terminal ID is 0x0602 (Digital Audio Interface)");
  Check(memcmp(&bridgeCat, kBoardMicrophoneGuid, 16u) != 0 && bridgeCat.Data1 != 0xDFF21BE1u,
        "bridge pin category is not KSNODETYPE_MICROPHONE (0xDFF21BE1, which reported Microphone on board)");
  // 帧字节数：16 位 2 声道 = 4
  Check(AudCalcBytesPerFrame(16u, 2u) == 4u, "16-bit stereo is 4 bytes per frame");
  Check(AudCalcBytesPerFrame(24u, 2u) == 6u, "24-bit stereo is 6 bytes per frame");
  // 包与帧（缓冲 19 200 字节、两包、16 位 2 声道）
  Check(AudCalcPacketBytes(19200u, 2u) == 9600u, "19200 bytes in 2 packets -> 9600 bytes per packet");
  Check(AudCalcPacketBytes(19200u, 0u) == 0u, "0 packets -> 0 (guarded)");
  Check(AudCalcPacketFrames(9600u, 4u) == 2400u, "9600 bytes at 4 bytes per frame -> 2400 frames");
  Check(AudCalcPacketFrames(9600u, 0u) == 0u, "0 bytes per frame -> 0 (guarded)");
  // 静音时钟周期（100 ns，向下取整）：48k → 500 000，44.1k → 544 217，32k → 750 000
  Check(AudCalcPeriodHns(9600u, 4u, 48000u) == 500000ull, "9600 bytes at 48000 Hz -> 500000 hns (50 ms)");
  Check(AudCalcPeriodHns(9600u, 4u, 44100u) == 544217ull, "9600 bytes at 44100 Hz -> 544217 hns (floor)");
  Check(AudCalcPeriodHns(9600u, 4u, 32000u) == 750000ull, "9600 bytes at 32000 Hz -> 750000 hns (75 ms)");
  Check(AudCalcPeriodHns(9600u, 4u, 0u) == 0ull, "sample rate 0 -> 0 (guarded)");
  Check(AudCalcPeriodHns(9600u, 0u, 48000u) == 0ull, "bytes per frame 0 -> 0 (guarded)");
}

// =====================================================================================================================
// 录音端点的包缓冲、DMA 环复制、追账、静音时钟、格式表、名称、INF 一致性与拔插模式切换
// （hdmirxaud/aud_calc.h 与 hdmirxaud/rk3588hdmirxaud.inf，节名 audio ep packets）。开发板实测输入：
// 引擎三次建流请求的包为 2 包 × 1280 / 1764 / 1920 字节（32 / 44.1 / 48 kHz 的 10 ms）；板载麦克风端点
// 的设备格式为 48 字节 WAVE_FORMAT_EXTENSIBLE、2 声道、48000 Hz、16 位；拔线 10 秒插回并切 1280x720 期间
// 收到的四条驱动间状态消息为代号 2..5（"valid 0, fs 0, channels 2" 与 "valid 1, fs 48000, channels 2" 交替）。
// =====================================================================================================================

// 流的第 x 个字节在模拟源上的取值（任意可辨认的序列）
static uint8_t
AudEpSrcByte (unsigned long long X)
{
  return (uint8_t)((X * 7u + 3u) ^ (X >> 8));
}

// 读入整个文件（以 0 结尾；调用方 free）。失败回 NULL。
static char *
AudEpReadFile (const char *Path, long *Size)
{
  FILE *f = fopen(Path, "rb");
  char *text;
  long  n;

  if (f == NULL) {
    return NULL;
  }
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  text = (n >= 0) ? (char *)malloc((size_t)n + 1u) : NULL;
  if (text != NULL && fread(text, 1, (size_t)n, f) != (size_t)n) {
    free(text);
    text = NULL;
  }
  fclose(f);
  if (text != NULL) {
    text[n] = '\0';
    *Size = n;
  }
  return text;
}

// INF 里 "Key = "value"" 一行的引号内取值（行首为 Key，其后可有空格）；找不到回 0。
static int
AudEpInfString (const char *Text, const char *Key, char *Out, size_t OutBytes)
{
  const char *p = Text;
  size_t      klen = strlen(Key);

  while ((p = strstr(p, Key)) != NULL) {
    if ((p == Text || p[-1] == '\n') && (p[klen] == ' ' || p[klen] == '=')) {
      const char *q = strchr(p, '"');
      const char *e = (q != NULL) ? strchr(q + 1, '"') : NULL;
      const char *nl = strchr(p, '\n');
      if (q != NULL && e != NULL && (nl == NULL || e < nl) && (size_t)(e - q - 1) < OutBytes) {
        memcpy(Out, q + 1, (size_t)(e - q - 1));
        Out[e - q - 1] = '\0';
        return 1;
      }
      return 0;
    }
    p += klen;
  }
  return 0;
}

void
TestAudioEpPackets (void)
{
  // 板载麦克风端点 PKEY_AudioEngine_DeviceFormat 的 48 字节（开发板实测的格式；VT_BLOB 头 + 40 字节）
  static const uint8_t kOem48k[48] = {
    0x41, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0xFE, 0xFF, 0x02, 0x00, 0x80, 0xBB, 0x00, 0x00,
    0x00, 0xEE, 0x02, 0x00, 0x04, 0x00, 0x10, 0x00, 0x16, 0x00, 0x10, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71
  };
  typedef struct {
    uint32_t Data1;
    uint16_t Data2;
    uint16_t Data3;
    uint8_t  Data4[8];
  } AUD_GUID_LAYOUT;
  const AUD_GUID_LAYOUT nameGuid = AUD_BRIDGE_PIN_NAME_INIT;
  const AUD_GUID_LAYOUT catGuid = AUD_BRIDGE_PIN_CATEGORY_INIT;
  static const unsigned int kRates[AUD_FORMAT_RATE_COUNT] = AUD_FORMAT_RATES_INIT;
  static uint8_t src[AUD_DMA_RING_BYTES];
  static uint8_t buf0[AUD_CALC_PAGE_BYTES];
  static uint8_t buf1[AUD_CALC_PAGE_BYTES];
  uint8_t            blob[AUD_OEM_FORMAT_BLOB_BYTES];
  char               text[64];
  AUD_PKT_GEOMETRY   g;
  AUD_RING_SEG       seg[AUD_RING_SEG_MAX];
  unsigned int       n, i, k;
  unsigned long long cp, cb, sk;

  Section("audio ep packets");

  // ---- 名称与类别 ----
  snprintf(text, sizeof(text), "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}", nameGuid.Data1,
           nameGuid.Data2, nameGuid.Data3, nameGuid.Data4[0], nameGuid.Data4[1], nameGuid.Data4[2],
           nameGuid.Data4[3], nameGuid.Data4[4], nameGuid.Data4[5], nameGuid.Data4[6], nameGuid.Data4[7]);
  Check(strcmp(text, AUD_BRIDGE_PIN_NAME_STRING) == 0, "bridge pin name GUID initializer matches its string %s (got %s)",
        AUD_BRIDGE_PIN_NAME_STRING, text);
  Check(sizeof(nameGuid) == 16u && memcmp(&nameGuid, &catGuid, 16u) != 0 && nameGuid.Data1 != 0xDFF21BE1u &&
        nameGuid.Data1 != 0xDFF21FE2u,
        "bridge pin name GUID differs from the category and from KSNODETYPE_MICROPHONE");
  Check(strcmp(AUD_CIRCUIT_NAME_ASCII, "HdmiIn1") == 0 && strcmp(AUD_CIRCUIT_NAME_ASCII, "HdmiIn0") != 0,
        "circuit name is HdmiIn1, not the HdmiIn0 whose endpoint stored the description Microphone");

  // ---- 格式表 ----
  Check(kRates[AUD_FORMAT_DEFAULT_RATE_INDEX] == 48000u && kRates[0] == 48000u && kRates[1] == 44100u &&
        kRates[2] == 32000u, "format table order is 48000, 44100, 32000 and the default is the first (48000)");
  Check(AudCalcFormatSupported(48000u, 16u, 2u) && AudCalcFormatSupported(44100u, 16u, 2u) &&
        AudCalcFormatSupported(32000u, 16u, 2u), "board input 48000 Hz 16-bit stereo and the two other rates are in the table");
  Check(!AudCalcFormatSupported(96000u, 16u, 2u) && !AudCalcFormatSupported(48000u, 24u, 2u) &&
        !AudCalcFormatSupported(48000u, 16u, 1u) && !AudCalcFormatSupported(0u, 0u, 0u),
        "96000 Hz, 24-bit, mono and the unspecified 0/0/0 are refused");

  // ---- PKEY_AudioEngine_OEMFormat ----
  AudCalcBuildOemFormatBlob(48000u, blob);
  Check(memcmp(blob, kOem48k, sizeof(kOem48k)) == 0,
        "OEM format blob for 48000 Hz equals the board's 48-byte WAVE_FORMAT_EXTENSIBLE 2ch 16-bit device format");
  AudCalcBuildOemFormatBlob(44100u, blob);
  Check(blob[12] == 0x44 && blob[13] == 0xAC && blob[16] == 0x10 && blob[17] == 0xB1 && blob[18] == 0x02,
        "OEM format blob for 44100 Hz: rate 0x0000AC44, bytes per second 176400 (0x0002B110)");

  // ---- INF 与源码一致（引用串、名称 GUID、OEMFormat 的 48 字节、纯 ASCII）----
  {
    char  root[512];
    char  path[600];
    char  val[128];
    char *inf;
    long  size = 0;
    long  j;
    int   ascii = 1;

    if (!HrxTestRepoRoot(root, sizeof(root))) {
      Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    } else {
      snprintf(path, sizeof(path), "%shdmirxaud\\rk3588hdmirxaud.inf", root);
      inf = AudEpReadFile(path, &size);
      Check(inf != NULL, "read %s", path);
      if (inf != NULL) {
        for (j = 0; j < size; j++) {
          if ((unsigned char)inf[j] > 0x7Fu) {
            ascii = 0;
          }
        }
        Check(ascii, "the INF is ASCII only");
        Check(AudEpInfString(inf, "KSNAME_HdmiIn", val, sizeof(val)) && strcmp(val, AUD_CIRCUIT_NAME_ASCII) == 0,
              "INF KSNAME_HdmiIn equals the circuit name %s", AUD_CIRCUIT_NAME_ASCII);
        Check(AudEpInfString(inf, "Aud.BridgePinNameGuid", val, sizeof(val)) &&
              strcmp(val, AUD_BRIDGE_PIN_NAME_STRING) == 0, "INF Aud.BridgePinNameGuid equals %s",
              AUD_BRIDGE_PIN_NAME_STRING);
        Check(AudEpInfString(inf, "Aud.EndpointName", val, sizeof(val)) && strcmp(val, "HDMI Input") == 0,
              "INF Aud.EndpointName is HDMI Input");
        Check(strstr(inf, "HKR,MediaCategories\\%Aud.BridgePinNameGuid%,Name,,%Aud.EndpointName%") != NULL,
              "INF registers the name under MediaCategories\\<bridge pin name GUID>");
        Check(AudEpInfString(inf, "PKEY_AudioEngine_OEMFormat", val, sizeof(val)) &&
              strcmp(val, "{E4870E26-3CC5-4CD2-BA46-CA0A9A70ED04},3") == 0,
              "INF PKEY_AudioEngine_OEMFormat is {E4870E26-3CC5-4CD2-BA46-CA0A9A70ED04},3");
        {
          const char *key = "HKR,EP\\0,%PKEY_AudioEngine_OEMFormat%,%REG_BINARY%,";
          const char *p = strstr(inf, key);
          unsigned int got[64];
          unsigned int cnt = 0;
          int          same = 1;

          if (p != NULL) {
            p += strlen(key);
            while (cnt < 64u && sscanf(p, "%2x", &got[cnt]) == 1) {
              cnt++;
              p += 2;
              if (*p != ',') {
                break;
              }
              p++;
            }
          }
          for (k = 0; k < cnt && k < 48u; k++) {
            if (got[k] != kOem48k[k]) {
              same = 0;
            }
          }
          AudCalcBuildOemFormatBlob(48000u, blob);
          Check(p != NULL && cnt == 48u && same && memcmp(blob, kOem48k, 48u) == 0,
                "INF EP\\0 OEMFormat line has the same 48 bytes as AudCalcBuildOemFormatBlob(48000) (got %u bytes)", cnt);
        }
        free(inf);
      }
    }
  }

  // ---- 包几何：开发板实测的三次请求（2 包 × 10 ms）与 50 ms 包 ----
  Check(AudCalcPacketAlloc(2u, 1280u, 4u, &g) == AUD_PKT_OK && g.PacketCount == 2u && g.PacketBytes == 1280u &&
        g.AllocBytes == 4096u && g.FirstOffset == 2816u, "32 kHz: 2 x 1280 -> 4096-byte buffers, packet 0 at 2816");
  Check(AudCalcPacketAlloc(2u, 1764u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 2332u,
        "44.1 kHz: 2 x 1764 -> 4096-byte buffers, packet 0 at 2332");
  Check(AudCalcPacketAlloc(2u, 1920u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 2176u,
        "48 kHz: 2 x 1920 -> 4096-byte buffers, packet 0 at 2176");
  Check(AudCalcPacketAlloc(2u, 9600u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 12288u && g.FirstOffset == 2688u,
        "2 x 9600 -> 12288-byte buffers, packet 0 at 2688");
  Check(AudCalcPacketAlloc(2u, 4096u, 4u, &g) == AUD_PKT_OK && g.AllocBytes == 4096u && g.FirstOffset == 0u,
        "2 x 4096 -> 4096-byte buffers, packet 0 at 0");
  // 一包（定时器驱动）：页首到页尾、偏移 0，包长取整到整页且整帧
  Check(AudCalcPacketAlloc(1u, 4096u, 4u, &g) == AUD_PKT_OK && g.PacketCount == 1u && g.PacketBytes == 4096u &&
        g.AllocBytes == 4096u && g.FirstOffset == 0u, "1 x 4096 -> one 4096-byte packet at offset 0");
  Check(AudCalcPacketAlloc(1u, 8192u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 8192u && g.FirstOffset == 0u,
        "1 x 8192 -> one 8192-byte packet");
  Check(AudCalcPacketAlloc(1u, 1920u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 4096u && g.AllocBytes == 4096u,
        "1 x 1920 (10 ms at 48 kHz) -> rounded up to one page (1024 frames)");
  Check(AudCalcPacketAlloc(1u, 1764u, 4u, &g) == AUD_PKT_OK && g.PacketBytes == 4096u,
        "1 x 1764 (10 ms at 44.1 kHz) -> rounded up to one page");
  Check(AudCalcPacketAlloc(1u, 1920u, 6u, &g) == AUD_PKT_OK && g.PacketBytes == 12288u && g.PacketBytes % 6u == 0u,
        "1 x 1920 at 6 bytes per frame -> 12288 (3 pages: a page multiple that ends on a frame)");
  Check(AudCalcPacketAlloc(1u, AUD_CALC_PACKET_MAX, 4u, &g) == AUD_PKT_OK && g.PacketBytes == AUD_CALC_PACKET_MAX,
        "1 x 8 MB (the limit, a page multiple) is accepted");
  // 拒绝：包数、帧长、大小、对齐
  Check(AudCalcPacketAlloc(0u, 1920u, 4u, &g) == AUD_PKT_BAD_COUNT && g.PacketCount == 0u, "packet count 0 -> bad count");
  Check(AudCalcPacketAlloc(3u, 1920u, 4u, &g) == AUD_PKT_BAD_COUNT, "packet count 3 -> bad count");
  Check(AudCalcPacketAlloc(2u, 1920u, 0u, &g) == AUD_PKT_BAD_FRAME, "0 bytes per frame -> bad frame");
  Check(AudCalcPacketAlloc(2u, 0u, 4u, &g) == AUD_PKT_BAD_SIZE, "packet size 0 -> bad size");
  Check(AudCalcPacketAlloc(2u, AUD_CALC_PACKET_MAX + 4u, 4u, &g) == AUD_PKT_BAD_SIZE, "packet above 8 MB -> bad size");
  Check(AudCalcPacketAlloc(1u, 8388600u, 12u, &g) == AUD_PKT_BAD_SIZE,
        "1 x 8388600 at 12 bytes per frame rounds up to 8392704 (683 x 12288), above 8 MB -> bad size");
  Check(AudCalcPacketAlloc(2u, 1921u, 4u, &g) == AUD_PKT_NOT_ALIGNED && g.AllocBytes == 0u, "1921 bytes -> not whole frames");

  // ---- DMA 写位置的差值 ----
  Check(AudCalcRingDelta(1024u, 512u, AUD_DMA_RING_BYTES) == 512u, "position 512 -> 1024 is 512 bytes");
  Check(AudCalcRingDelta(256u, 16128u, AUD_DMA_RING_BYTES) == 512u, "position 16128 -> 256 wraps to 512 bytes");
  Check(AudCalcRingDelta(700u, 700u, AUD_DMA_RING_BYTES) == 0u, "same position -> 0");
  Check(AudCalcRingDelta(AUD_DMA_RING_BYTES, 0u, AUD_DMA_RING_BYTES) == 0u && AudCalcRingDelta(0u, 0u, 0u) == 0u,
        "a position outside the ring or a 0-byte ring -> 0 (guarded)");
  Check(AUD_DMA_RING_BYTES % AUD_DMA_PERIOD_BYTES == 0u && AUD_DMA_PERIOD_BYTES % AUD_CALC_DMA_BURST_BYTES == 0u &&
        AUD_DMA_RING_BYTES % AUD_CALC_PAGE_BYTES == 0u, "dma ring 16384 / period 512 are 32-byte multiples, period divides ring");

  // ---- DMA 写位置：PL330 的目的地址换算成环内的偏移（AudCalcDmaWritePos）----
  // 基址 0x0A3F0000 是设想值（开发板日志没有记录缓冲的物理地址），环长取 AUD_DMA_RING_BYTES；
  // 偏移 12064 是开发板实测的起始写位置（48000 Hz、2 包 × 1920 字节，audio/testing.md）。
  // 等于环长是正常的环尾：永久循环回到开头重新装入 DAR 之前，目的地址正好是"基址 + 环长"。
  {
    const unsigned int base = 0x0A3F0000u;
    unsigned int       pos;

    pos = 0u;
    Check(AudCalcDmaWritePos(0x0A3F2F20u, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 12064u,
          "destination base + 12064 (board-measured start) -> offset 12064");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(base, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination equal to the base -> offset 0");
    pos = 0u;
    Check(AudCalcDmaWritePos(0x0A3F3FFFu, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 16383u,
          "destination one byte before the ring end -> offset 16383");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3F4000u, base, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination base + ring bytes (the ring end before DAR is reloaded) -> offset 0");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3F4001u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination one byte past the ring end -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x00000000u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination 0 (the channel is not running) -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0x0A3EFFFCu, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "destination 4 bytes below the base -> no position, pos untouched");
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(base, base, 0u, &pos) == 0 && pos == 0xDEADBEEFu,
          "a 0-byte ring -> no position, pos untouched");
    // 缓冲紧贴 4 GB：环尾的目的地址回绕成 0，按 2^32 取模后仍得到环长
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0u, 0xFFFFC000u, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 0u,
          "destination 0 with the buffer just below 4 GB (the ring end wraps) -> offset 0");
    pos = 0u;
    Check(AudCalcDmaWritePos(0xFFFFFF00u, 0xFFFFC000u, AUD_DMA_RING_BYTES, &pos) == 1 && pos == 16128u,
          "destination 0xFFFFFF00 with the buffer just below 4 GB -> offset 16128");
    // 评审场景：上一次位置 8192，一次周期通知读到的目的地址是 0（通道没在跑的那一瞬间）——这一次
    // 不报位置（回 0，周期通知跳过）；下一次读到真实位置 8704 时只交 512 字节。按起点"越出环就报 0
    // 并回 TRUE"的规则，这一次会算成 8192 字节、下一次 8704 字节，合计 16896 字节。
    pos = 0xDEADBEEFu;
    Check(AudCalcDmaWritePos(0u, base, AUD_DMA_RING_BYTES, &pos) == 0 && pos == 0xDEADBEEFu,
          "review case: destination 0 at last position 8192 -> this notification is skipped");
    Check(AudCalcRingDelta(8704u, 8192u, AUD_DMA_RING_BYTES) == 512u,
          "review case: the next real position 8704 after last 8192 hands over 512 bytes");
  }

  // ---- 44.1 kHz 两包：每 512 字节一次 DMA 周期，推进 40 个周期（跨过源环回绕），每个写满的包逐字节核对 ----
  {
    const unsigned int P = 1764u;
    const unsigned int start = 15000u;      // 源环上的起点（第一次 DMA 写位置），40 个周期内回绕一次
    unsigned long long mbytes = 0;
    unsigned int       last = start;
    unsigned int       verified = 0;
    unsigned int       bad = 0;
    unsigned int       segMax = 0;
    unsigned int       tick;
    unsigned long long next = 0;            // 下一个待核对的包号
    int                guard = 1;

    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));
    for (tick = 1; tick <= 40u; tick++) {
      unsigned int pos = (start + tick * AUD_DMA_PERIOD_BYTES) % AUD_DMA_RING_BYTES;
      unsigned int delta = AudCalcRingDelta(pos, last, AUD_DMA_RING_BYTES);
      unsigned long long x;
      // DMA 把流字节 [mbytes, mbytes + delta) 写到源环的 last 起
      for (x = 0; x < delta; x++) {
        src[(last + x) % AUD_DMA_RING_BYTES] = AudEpSrcByte(mbytes + x);
      }
      n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, AUD_DMA_RING_BYTES, last, delta, seg);
      segMax = (n > segMax) ? n : segMax;
      for (i = 0; i < n; i++) {
        uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
        memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
      }
      mbytes += delta;
      last = pos;
      // 新写满且包槽仍完整（下一包还没写进同一槽）的包：逐字节对照流字节
      while ((next + 1u) * P <= mbytes) {
        if (mbytes <= (next + 2u) * P) {
          const uint8_t *slot = ((next % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
          for (k = 0; k < P; k++) {
            if (slot[k] != AudEpSrcByte(next * P + k)) {
              bad++;
              break;
            }
          }
          verified++;
        }
        next++;
      }
    }
    for (k = 0; k < g.FirstOffset; k++) {
      if (buf0[k] != 0u) {
        guard = 0;
      }
    }
    for (k = P; k < sizeof(buf1); k++) {
      if (buf1[k] != 0u) {
        guard = 0;
      }
    }
    Check(mbytes == 40u * AUD_DMA_PERIOD_BYTES && verified >= 10u && bad == 0u,
          "44.1 kHz 2 x 1764: %u packets over 40 dma periods (source ring wraps) match the source byte for byte"
          " (%u mismatched)", verified, bad);
    Check(guard, "44.1 kHz: bytes outside the two packet windows stay zero (no write before packet 0 or after packet 1)");
    Check(segMax >= 2u && segMax <= AUD_RING_SEG_MAX, "a 512-byte period splits into at most %u segments (max seen %u)",
          AUD_RING_SEG_MAX, segMax);
  }

  // ---- 积压超过包缓冲容量：只写最新一圈，流偏移与源偏移同步跳过 ----
  {
    const unsigned int P = 1764u;
    const unsigned int total = 2u * P;
    const unsigned int copy = 5000u;
    const unsigned int srcOff = 16000u;
    unsigned long long streamOff = 1000u;
    unsigned int       sum = 0;
    unsigned int       bad = 0;
    unsigned int       x;

    for (x = 0; x < AUD_DMA_RING_BYTES; x++) {
      src[x] = (uint8_t)(x * 13u + 1u);
    }
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));
    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    n = AudCalcPacketRingPlan(P, 2u, streamOff, AUD_DMA_RING_BYTES, srcOff, copy, seg);
    for (i = 0; i < n; i++) {
      uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
      memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
      sum += seg[i].Bytes;
    }
    // 写入的是流字节 [streamOff + copy - total, streamOff + copy)，对应源偏移 srcOff + (copy - total) 起
    for (x = 0; x < total; x++) {
      unsigned long long s = streamOff + (copy - total) + x;
      unsigned int       slot = (unsigned int)((s / P) % 2u);
      unsigned int       off = (unsigned int)(s % P);
      uint8_t            have = (slot == 0u) ? buf0[g.FirstOffset + off] : buf1[off];
      if (have != src[(srcOff + (copy - total) + x) % AUD_DMA_RING_BYTES]) {
        bad++;
      }
    }
    Check(n >= 1u && n <= AUD_RING_SEG_MAX && sum == total && bad == 0u,
          "a 5000-byte backlog into 2 x 1764 writes only the newest 3528 bytes at the right slots (%u segments, %u bad)",
          n, bad);
    n = AudCalcPacketRingPlan(P, 2u, 0u, 1024u, 0u, 3000u, seg);
    for (i = 0, sum = 0; i < n; i++) {
      sum += seg[i].Bytes;
    }
    Check(n >= 1u && sum == 1024u && seg[0].SrcOffset == (3000u - 1024u) % 1024u,
          "a copy larger than the source ring is capped to the ring size (1024 bytes, source offset %u)",
          (n >= 1u) ? seg[0].SrcOffset : 0u);
  }

  // ---- 静音写零：只动目标包，不碰另一包 ----
  {
    memset(buf0, 0xAA, sizeof(buf0));
    memset(buf1, 0xAA, sizeof(buf1));
    (void)AudCalcPacketAlloc(2u, 1920u, 4u, &g);
    n = AudCalcPacketRingPlan(1920u, 2u, 0u, 0u, 12345u, 1920u, seg);
    for (i = 0; i < n; i++) {
      uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
      memset(dst, 0, seg[i].Bytes);
    }
    Check(n == 1u && seg[0].Slot == 0u && seg[0].SrcOffset == 0u && buf0[g.FirstOffset] == 0u &&
          buf0[g.FirstOffset + 1919u] == 0u && buf0[g.FirstOffset - 1u] == 0xAAu && buf1[0] == 0xAAu,
          "silence writes zeros into packet 0 only (source offset ignored without a source)");
  }

  // ---- 一包 4096 字节：跨包尾回绕 ----
  n = AudCalcPacketRingPlan(4096u, 1u, 3000u + 4096u * 5u, AUD_DMA_RING_BYTES, 100u, 2000u, seg);
  Check(n == 2u && seg[0].Slot == 0u && seg[0].SlotOffset == 3000u && seg[0].Bytes == 1096u && seg[0].SrcOffset == 100u &&
        seg[1].Slot == 0u && seg[1].SlotOffset == 0u && seg[1].Bytes == 904u && seg[1].SrcOffset == 1196u,
        "1 x 4096: 2000 bytes at stream offset 3000 (mod 4096) wrap into 1096 + 904 bytes");

  // ---- 参数不合格时不写 ----
  Check(AudCalcPacketRingPlan(0u, 2u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 0u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 3u, 0u, 0u, 0u, 100u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 2u, 0u, 0u, 0u, 0u, seg) == 0u &&
        AudCalcPacketRingPlan(1920u, 2u, 0u, AUD_DMA_RING_BYTES, AUD_DMA_RING_BYTES, 100u, seg) == 0u,
        "plan refuses packet size 0, packet count 0 or 3, 0 bytes and a source offset outside the ring");

  // ---- 追账 ----
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 4u && cp == 4u && cb == 4ull * 1764u,
        "2 packets, 5 packets + 100 bytes written, none notified -> keep 1, skip 4, resume at packet 4");
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(6ull * 1764u, 1764u, 2u, &cp, &cb);
  Check(sk == 4u && cp == 4u && cb == 4ull * 1764u,
        "2 packets, exactly 6 packets written, none notified -> keep 2, resume at packet 4");
  cp = 3; cb = 3ull * 1764u;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 1u && cp == 4u, "2 packets, notified up to 3, 5 packets + 100 bytes written -> skip 1");
  cp = 4; cb = 4ull * 1764u;
  sk = AudCalcCatchUpPackets(5ull * 1764u + 100u, 1764u, 2u, &cp, &cb);
  Check(sk == 0u && cp == 4u && cb == 4ull * 1764u, "only the newest packet is pending -> no change");
  cp = 0; cb = 0;
  sk = AudCalcCatchUpPackets(3ull * 4096u + 5u, 4096u, 1u, &cp, &cb);
  Check(sk == 2u && cp == 2u && cb == 2ull * 4096u, "1 packet: keep only the newest completed packet");
  cp = 0; cb = 0;
  Check(AudCalcCatchUpPackets(100000u, 0u, 2u, &cp, &cb) == 0u && AudCalcCatchUpPackets(100000u, 1764u, 0u, &cp, &cb) == 0u &&
        cp == 0u, "packet size 0 or packet count 0 -> no change (guarded)");

  // ---- 静音时钟 ----
  Check(AudCalcSilenceTimerMs(100000ull, 2u) == 5u, "2 packets of 10 ms -> 5 ms timer");
  Check(AudCalcSilenceTimerMs(30000ull, 2u) == 3u, "2 packets of 3 ms -> 3 ms timer");
  Check(AudCalcSilenceTimerMs(5000ull, 2u) == 1u && AudCalcSilenceTimerMs(0ull, 2u) == 1u,
        "packets shorter than 1 ms -> 1 ms (a 0 ms period would make a one-shot timer)");
  Check(AudCalcSilenceTimerMs(213333ull, 1u) == 5u, "1 packet (timer-driven) -> 5 ms");
  Check(AudCalcSilenceTargetBytes(777u, 123456u, 0u, 48000u, 4u) == 777u &&
        AudCalcSilenceTargetBytes(777u, 123456u, 24000000u, 0u, 4u) == 777u &&
        AudCalcSilenceTargetBytes(777u, 123456u, 24000000u, 48000u, 0u) == 777u,
        "QPC frequency, sample rate or frame size 0 -> the base (guarded)");
  Check(AudCalcSilenceTargetBytes(0u, 480ull * 24000000u, 24000000u, 48000u, 4u) == 480ull * 48000u * 4u,
        "480 s at 24 MHz QPC, 48 kHz -> 23040000 frames (92160000 bytes)");
  Check(AudCalcSilenceTargetBytes(400u, 480ull * 10000000u + 3333333u, 10000000u, 44100u, 4u) ==
        400u + (480ull * 44100u + 14699u) * 4u, "480.3333333 s at 10 MHz QPC, 44.1 kHz -> 21182699 frames after the base");
  Check(AudCalcSilenceTargetBytes(0u, 100000000000ull * 24000000u + 12000000u, 24000000u, 32000u, 4u) ==
        (100000000000ull * 32000u + 16000u) * 4u, "1e11 s of QPC at 24 MHz does not overflow (32 kHz)");
  Check(AudCalcSilenceTargetBytes(0u, 499u, 24000000u, 48000u, 4u) == 0u &&
        AudCalcSilenceTargetBytes(0u, 500u, 24000000u, 48000u, 4u) == 4u, "frames are whole: 499 ticks -> 0, 500 ticks -> 1 frame");

  // ---- 静音时钟的触发间隔与追账（开发板实测：48000 Hz、两包、每包 1920 字节）----
  // 每次触发按经过时间推进到目标位置，再追账并通知全部写满的包。缺省分辨率下 5 ms 的周期实际
  // 约 15.625 ms 才触发（每次约 1.56 包）：会跳包。高分辨率计时器至多晚约 1 ms、不提前，按每次
  // 6 ms 的最坏情形：每次推进不到一包，不跳包。
  {
    static const unsigned long long kTickHns[2] = { 156250ull, 60000ull };
    unsigned long long skippedTotal[2] = { 0ull, 0ull };
    unsigned long long mb, tick;
    unsigned int       t;

    Check(AudCalcPeriodHns(1920u, 4u, 48000u) == 100000ull &&
          AudCalcSilenceTimerMs(AudCalcPeriodHns(1920u, 4u, 48000u), 2u) == 5u,
          "board packet 1920 bytes at 48 kHz is 10 ms, the silence timer period is 5 ms");
    for (t = 0u; t < 2u; t++) {
      cp = 0; cb = 0;
      for (tick = 1ull; tick <= 400ull; tick++) {
        mb = AudCalcSilenceTargetBytes(0u, tick * kTickHns[t], 10000000ull, 48000u, 4u);
        skippedTotal[t] += AudCalcCatchUpPackets(mb, 1920u, 2u, &cp, &cb);
        while (mb - cb >= 1920u) {
          cb += 1920u;
          cp++;
        }
      }
    }
    Check(skippedTotal[0] != 0ull, "ticks every 15.625 ms (default resolution) skip packets (skipped %llu in 400 ticks)",
          skippedTotal[0]);
    Check(skippedTotal[1] == 0ull, "ticks every 6 ms (5 ms high resolution, 1 ms late) skip no packet (skipped %llu)",
          skippedTotal[1]);
  }

  // ---- 包的开始时刻（QPCPacketStart）----
  // 开发板实测的包：48000 Hz、1920 字节、每帧 4 字节 -> 包时长 100000 hns；QPC 24 MHz 下一包 240000 计数，
  // 10 MHz 下 100000 计数
  Check(AudCalcHnsToQpc(100000ull, 24000000ull) == 240000ull && AudCalcHnsToQpc(100000ull, 10000000ull) == 100000ull,
        "10 ms is 240000 ticks at 24 MHz and 100000 ticks at 10 MHz");
  Check(AudCalcHnsToQpc(3ull * 10000000ull + 1ull, 24000000ull) == 72000002ull,
        "3.0000001 s at 24 MHz -> 72000002 ticks (quotient and remainder apart)");
  Check(AudCalcPacketStartQpc(1000000ull, 0ull, 100000ull, 24000000ull, 1485000ull) == 1000000ull,
        "first packet of a batch starts at the previous notification time");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 24000000ull, 1485000ull) == 1240000ull,
        "second packet of a batch of 2 (48 kHz, 1920 bytes, 24 MHz) starts one packet later, not at the completion time");
  Check(AudCalcPacketStartQpc(1000000ull, 2ull, 100000ull, 24000000ull, 1485000ull) == 1480000ull,
        "after 1 skipped packet the second notified packet starts 2 packets later");
  Check(AudCalcPacketStartQpc(1000000ull, 3ull, 100000ull, 24000000ull, 1485000ull) == 1485000ull,
        "a start later than now is clamped to now");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 10000000ull, 1300000ull) == 1100000ull,
        "48 kHz 1920 bytes at 10 MHz QPC -> +100000 ticks");
  Check(AudCalcPacketStartQpc(1000000ull, 1ull, 0ull, 24000000ull, 1485000ull) == 1000000ull &&
        AudCalcPacketStartQpc(1000000ull, 1ull, 100000ull, 0ull, 1485000ull) == 1000000ull,
        "packet duration 0 or QPC frequency 0 -> the previous time (guarded)");
  Check(AudCalcPacketStartQpc(2000000ull, 0ull, 100000ull, 24000000ull, 1485000ull) == 1485000ull,
        "previous time later than now -> now");
  Check(AudCalcPacketStartQpc(1000000ull, ~0ull, 100000ull, 24000000ull, 1485000ull) == 1000000ull &&
        AudCalcPacketStartQpc(~0ull - 10ull, 1ull, 100000ull, 24000000ull, ~0ull) == ~0ull,
        "index x duration overflow -> the previous time; start overflow -> now (guarded)");

  // ---- 插孔恒连接、目标流模式与动态格式变化通知去重 ----
  // 设备刚启动尚未收到首条驱动间消息时（Valid = 0, SampleRate = 0），插孔存在状态已为 1（已连接）
  Check(AudCalcJackConnected() == 1u,
        "jack presence is always connected (1) while the audio device is running, including before the first status message");
  Check(AudCalcDesiredStreamMode(0u, 1u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_OFF &&
        AudCalcDesiredStreamMode(1u, 0u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_OFF,
        "stream not running or not prepared -> mode OFF");
  Check(AudCalcDesiredStreamMode(1u, 1u, 48000u, 0u, 0u) == AUD_STREAM_MODE_SILENCE &&
        AudCalcDesiredStreamMode(1u, 1u, 48000u, 1u, 44100u) == AUD_STREAM_MODE_SILENCE &&
        AudCalcDesiredStreamMode(1u, 1u, 48000u, 1u, 48000u) == AUD_STREAM_MODE_DMA,
        "running stream: valid=0 or mismatched fs -> SILENCE, valid=1 with matching fs -> DMA");
  {
    unsigned int rep = 0u;
    Check(AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 1u && rep == 44100u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 0u && rep == 44100u,
          "format mismatch 48000 vs 44100 notifies once and deduplicates repeated 44100");
    Check(AudCalcFormatChangeStep(1u, 1u, 48000u, 0u, 0u, &rep) == 0u && rep == 0u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 44100u, &rep) == 1u && rep == 44100u &&
          AudCalcFormatChangeStep(1u, 1u, 48000u, 1u, 48000u, &rep) == 0u && rep == 0u,
          "format mismatch state resets on invalid or matching rate and notifies again on the next mismatch");
  }

  // ---- 开发板实测拔插与改分辨率序列：插孔全程保持连接，DMA 与静音时钟平滑切换，位置与包计数单调连续 ----
  // 开发板实测输入：流格式 48000 Hz、16 位、2 声道（每帧 4 字节），2 包 × 1920 字节，DMA 环 16384 字节、
  // 周期 512 字节、起始写位置 12064，拔线时刻流累计位置为 18541280 字节；驱动间状态序列依次为初始锁定
  // （generation 1: "valid 1, fs 48000, channels 2"）及实测四条切换消息：
  //   generation 2: "valid 0, fs 0, channels 2"（拔线）
  //   generation 3: "valid 1, fs 48000, channels 2"（插回）
  //   generation 4: "valid 0, fs 0, channels 2"（切 1280x720 失锁）
  //   generation 5: "valid 1, fs 48000, channels 2"（切 1280x720 重新锁定）
  {
    static const HRX_AUDIO_MSG kBoardSeq[5] = {
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 1u, 1u, 48000u, 2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 2u, 0u, 0u,     2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 3u, 1u, 48000u, 2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 4u, 0u, 0u,     2u },
      { HRX_AUDIO_MSG_BYTES, HRX_AUDIO_MSG_VERSION, HRX_AUDIO_MSG_TYPE_STATUS, 5u, 1u, 48000u, 2u }
    };
    static const unsigned int kWantModes[5] = {
      AUD_STREAM_MODE_DMA,
      AUD_STREAM_MODE_SILENCE,
      AUD_STREAM_MODE_DMA,
      AUD_STREAM_MODE_SILENCE,
      AUD_STREAM_MODE_DMA
    };
    const unsigned int       P = 1920u;
    const unsigned long long qpcFreq = 24000000ull;
    const unsigned long long periodHns = AudCalcPeriodHns(P, 4u, 48000u);
    unsigned int             modes[5];
    unsigned int             msgOk = 1u;
    unsigned int             jackAllConnected = AudCalcJackConnected();
    unsigned int             fmtNotifies = 0u;
    unsigned int             repFs = 0u;
    unsigned int             monotonic = 1u;
    unsigned int             dmaBad = 0u;
    unsigned int             silNonZero = 0u;
    unsigned int             dmaChecked = 0u;
    unsigned int             silChecked = 0u;
    unsigned long long       skippedTotal = 0ull;
    // 从拔线点 18541280 字节前 16 个 DMA 周期（8192 字节）起算：阶段 0 结束时恰好到达开发板实测的 18541280 字节
    unsigned long long       mbytes = 18541280ull - 16ull * AUD_DMA_PERIOD_BYTES;
    unsigned long long       unplugBytes = 0ull;
    unsigned long long       nowQpc = 10000000ull;
    unsigned long long       prevQpc = nowQpc;
    unsigned int             step;

    cp = mbytes / P;
    cb = cp * P;
    (void)AudCalcPacketAlloc(2u, P, 4u, &g);
    memset(buf0, 0, sizeof(buf0));
    memset(buf1, 0, sizeof(buf1));

    for (step = 0u; step < 5u; step++) {
      const HRX_AUDIO_MSG *m = &kBoardSeq[step];
      unsigned int         tick;

      if (HrxAudioMsgCheck(m) != 0u) {
        msgOk = 0u;
      }
      if (AudCalcJackConnected() != 1u) {
        jackAllConnected = 0u;
      }
      fmtNotifies += AudCalcFormatChangeStep(1u, 1u, 48000u, m->Valid, m->SampleRate, &repFs);
      modes[step] = AudCalcDesiredStreamMode(1u, 1u, 48000u, m->Valid, m->SampleRate);

      if (modes[step] == AUD_STREAM_MODE_DMA) {
        unsigned long long dmaBase = mbytes;
        unsigned int       lastPos = 12064u;   // 开发板实测 DMA 起始写位置
        for (tick = 1u; tick <= 16u; tick++) {
          unsigned int       pos = (12064u + tick * AUD_DMA_PERIOD_BYTES) % AUD_DMA_RING_BYTES;
          unsigned int       delta = AudCalcRingDelta(pos, lastPos, AUD_DMA_RING_BYTES);
          unsigned long long prevMb = mbytes;
          unsigned long long prevCp = cp;
          unsigned long long x;

          for (x = 0ull; x < delta; x++) {
            src[(lastPos + x) % AUD_DMA_RING_BYTES] = AudEpSrcByte(mbytes + x);
          }
          n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, AUD_DMA_RING_BYTES, lastPos, delta, seg);
          for (i = 0u; i < n; i++) {
            uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
            memcpy(dst, src + seg[i].SrcOffset, seg[i].Bytes);
          }
          mbytes += delta;
          lastPos = pos;
          nowQpc += 64000ull;            // 约 2.67 ms 一次 DMA 周期通知
          sk = AudCalcCatchUpPackets(mbytes, P, 2u, &cp, &cb);
          skippedTotal += sk;
          while (mbytes - cb >= P) {
            unsigned long long pkt = cp;
            const uint8_t     *slot = ((pkt % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
            // 阶段切换处跨模式的半包前部来自上一阶段，仅对整包均在本 DMA 阶段写入的包逐字节比对源样本
            if (pkt * P >= dmaBase) {
              for (k = 0u; k < P; k++) {
                if (slot[k] != AudEpSrcByte(pkt * P + k)) {
                  dmaBad++;
                  break;
                }
              }
              dmaChecked++;
            }
            (void)AudCalcPacketStartQpc(prevQpc, 0ull, periodHns, qpcFreq, nowQpc);
            cb += P;
            cp++;
            prevQpc = nowQpc;
          }
          if (mbytes < prevMb || cp < prevCp) {
            monotonic = 0u;
          }
        }
        if (step == 0u) {
          unplugBytes = mbytes;
        }
      } else {
        unsigned long long silBase = mbytes;
        unsigned long long silStartQpc = nowQpc;
        // 5 ms 高分辨率计时器（24 MHz 下 120000 个计数）推进 40 次（200 ms = 38400 字节 = 20 包）
        for (tick = 1u; tick <= 40u; tick++) {
          unsigned long long prevMb = mbytes;
          unsigned long long prevCp = cp;
          unsigned long long target;

          nowQpc = silStartQpc + (unsigned long long)tick * 120000ull;
          target = AudCalcSilenceTargetBytes(silBase, nowQpc - silStartQpc, qpcFreq, 48000u, 4u);
          if (target > mbytes) {
            unsigned int delta = (unsigned int)(target - mbytes);
            n = AudCalcPacketRingPlan(g.PacketBytes, g.PacketCount, mbytes, 0u, 0u, delta, seg);
            for (i = 0u; i < n; i++) {
              uint8_t *dst = (seg[i].Slot == 0u) ? buf0 + g.FirstOffset + seg[i].SlotOffset : buf1 + seg[i].SlotOffset;
              memset(dst, 0, seg[i].Bytes);
            }
            mbytes += delta;
          }
          sk = AudCalcCatchUpPackets(mbytes, P, 2u, &cp, &cb);
          skippedTotal += sk;
          while (mbytes - cb >= P) {
            unsigned long long pkt = cp;
            const uint8_t     *slot = ((pkt % 2u) == 0u) ? buf0 + g.FirstOffset : buf1;
            if (pkt * P >= silBase) {
              for (k = 0u; k < P; k++) {
                if (slot[k] != 0u) {
                  silNonZero++;
                  break;
                }
              }
              silChecked++;
            }
            (void)AudCalcPacketStartQpc(prevQpc, 0ull, periodHns, qpcFreq, nowQpc);
            cb += P;
            cp++;
            prevQpc = nowQpc;
          }
          if (mbytes < prevMb || cp < prevCp) {
            monotonic = 0u;
          }
        }
      }
    }

    Check(msgOk == 1u && jackAllConnected == 1u && fmtNotifies == 0u,
          "board sequence gen 1..5: all 5 status messages pass check, jack stays connected (1), 0 format-change notifications");
    Check(memcmp(modes, kWantModes, sizeof(modes)) == 0,
          "board sequence gen 1..5 switches stream modes DMA -> SILENCE -> DMA -> SILENCE -> DMA (%u,%u,%u,%u,%u)",
          modes[0], modes[1], modes[2], modes[3], modes[4]);
    Check(unplugBytes == 18541280ull && monotonic == 1u && skippedTotal == 0ull && cb == cp * P && mbytes - cb < P,
          "board unplug at 18541280 bytes continues monotonically to %llu bytes (%llu packets, %llu skipped)",
          mbytes, cp, skippedTotal);
    Check(dmaChecked >= 6u && dmaBad == 0u && silChecked >= 36u && silNonZero == 0u,
          "DMA packets match source bytes (%u checked, %u bad) and silence packets are all zero (%u checked, %u nonzero)",
          dmaChecked, dmaBad, silChecked, silNonZero);
  }
}

// =====================================================================================================================
// 输入音频驱动的启动与收尾：_CRS 资源核对与收尾等待的时限（hdmirxaud/aud_calc.h）
// =====================================================================================================================
void
TestAudioPrepare (void)
{
  Section("audio prepare");
  // 窗口常量与 HRXA 的 _CRS 一致（acpi/gpu0-ssdt.asl：Memory32Fixed (ReadWrite, 0xFDDF8000, 0x00001000)）
  Check(AUD_I2S_BASE == 0xFDDF8000ull && AUD_I2S_LEN == 0x1000u,
        "the I2S7 window constant is 0xFDDF8000+0x1000 (the HRXA _CRS)");
  // 开发板实测：RKCP3009 收到内存 1 块 0xFDDF8000+0x1000、中断 1 个 -> 合格
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF8000ull, 0x1000u) == AUD_RES_OK,
        "board resources (memory 0xFDDF8000+0x1000, 1 interrupt) are qualified");
  // 个数先于窗口核对
  Check(AudCalcCheckResources(0u, 1u, 0ull, 0u) == AUD_RES_BAD_COUNT, "no memory descriptor -> bad count");
  Check(AudCalcCheckResources(2u, 1u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "2 memory descriptors -> bad count");
  Check(AudCalcCheckResources(1u, 0u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "no interrupt -> bad count");
  Check(AudCalcCheckResources(1u, 2u, 0xFDDF8000ull, 0x1000u) == AUD_RES_BAD_COUNT, "2 interrupts -> bad count");
  // 窗口不符
  Check(AudCalcCheckResources(1u, 1u, 0xFDDFull, 0x1000u) == AUD_RES_BAD_WINDOW,
        "base 0xFDDF (the low 16 bits cut off) -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF9000ull, 0x1000u) == AUD_RES_BAD_WINDOW, "base 0xFDDF9000 -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0x1FDDF8000ull, 0x1000u) == AUD_RES_BAD_WINDOW,
        "base 0x1FDDF8000 (above 4 GB, same low 32 bits) -> bad window");
  Check(AudCalcCheckResources(1u, 1u, 0xFDDF8000ull, 0x2000u) == AUD_RES_BAD_WINDOW, "length 0x2000 -> bad window");
  // 收尾等端点工作项的时限：2000 ms，远小于 PnP 等驱动回调的 0x12C 秒
  Check(AUD_EP_IDLE_WAIT_MS == 2000u && AUD_EP_IDLE_WAIT_MS < 0x12Cu * 1000u,
        "the endpoint work item wait in release hardware is 2000 ms, far below 0x12C s");
  // 日志收尾的两处时限与采集驱动的日志相同（aud_calc.h 的注释写明取值的出处）
  Check(AUD_LOG_DETACH_WAIT_MS == HRX_LOG_DETACH_WAIT_MS && AUD_LOG_FILE_MUTEX_WAIT_MS == HRX_LOG_FILE_MUTEX_WAIT_MS,
        "the input audio log waits equal the capture log waits (%u ms work item, %u ms file mutex)",
        AUD_LOG_DETACH_WAIT_MS, AUD_LOG_FILE_MUTEX_WAIT_MS);
  // 时限判定：起点 5000 ms、时限 2000 ms；跨过 32 位回绕的起点按无符号差计算
  Check(AudCalcWaitExpired(5000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(6999u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(7000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 1u &&
        AudCalcWaitExpired(9000u, 5000u, AUD_LOG_DETACH_WAIT_MS) == 1u,
        "wait from 5000 ms with a 2000 ms limit: 0 ms and 1999 ms not expired, 2000 ms and 4000 ms expired");
  Check(AudCalcWaitExpired(0x000005CFu, 0xFFFFFE00u, AUD_LOG_DETACH_WAIT_MS) == 0u &&
        AudCalcWaitExpired(0x000005D0u, 0xFFFFFE00u, AUD_LOG_DETACH_WAIT_MS) == 1u,
        "wait across the 32-bit wrap (since 0xFFFFFE00): 1999 ms not expired, 2000 ms expired");
}

// =====================================================================================================================
// 输入音频驱动的 _DSD 解析（hdmirxaud/aud_calc.h 的 AudCalcParseDsd）。缓冲按 acpiioct.h 的 V1 布局
// 构造：头 12 字节（'BoeA'、含头的总长、个数 2），参数 = Type 2 字节 + DataLength 2 字节 + 数据，
// 占 4 + max(4, DataLength) 字节，不足 4 字节的数据补 0；包的数据是成员参数的紧排。
// =====================================================================================================================

// 写一个参数，回它占的字节数
static unsigned int
DsdPutArg (unsigned char *P, unsigned int Type, const void *Data, unsigned int Len)
{
  unsigned int Slot = 4u + (Len > 4u ? Len : 4u);

  memset(P, 0, Slot);
  P[0] = (unsigned char)Type;
  P[1] = (unsigned char)(Type >> 8);
  P[2] = (unsigned char)Len;
  P[3] = (unsigned char)(Len >> 8);
  if (Len != 0u) {
    memcpy(P + 4, Data, Len);
  }
  return Slot;
}

// 写一个带结尾 0 的字符串参数
static unsigned int
DsdPutStr (unsigned char *P, const char *S)
{
  return DsdPutArg(P, 1u, S, (unsigned int)strlen(S) + 1u);
}

// 写一个参数，数据为 V 的小端前 Len 字节（Len <= 8；类型由 Type 给，可故意不是整数）
static unsigned int
DsdPutNum (unsigned char *P, unsigned int Type, unsigned long long V, unsigned int Len)
{
  unsigned char B[8];
  unsigned int  I;

  for (I = 0u; I < 8u; I++) {
    B[I] = (unsigned char)(V >> (8u * I));
  }
  return DsdPutArg(P, Type, B, Len);
}

// 写一个属性 Package { Key, 值 }；值已按参数格式写在 Val（ValBytes 字节）
static unsigned int
DsdPutProp (unsigned char *P, const char *Key, const unsigned char *Val, unsigned int ValBytes)
{
  unsigned char Tmp[160];
  unsigned int  N = DsdPutStr(Tmp, Key);

  memcpy(Tmp + N, Val, ValBytes);
  return DsdPutArg(P, 3u, Tmp, N + ValBytes);
}

// 整块 _DSD 输出缓冲：头 + UUID 缓冲 + 属性包（成员已写在 Props）；回总字节数（= 头的 Length）
static unsigned int
DsdBuild (unsigned char *Out, const unsigned char *Props, unsigned int PropsBytes)
{
  // daffd814-6eba-4d8c-8a91-bc9bbf4aa301 按 ToUUID 的字节序
  static const unsigned char Uuid[16] = { 0x14, 0xD8, 0xFF, 0xDA, 0xBA, 0x6E, 0x8C, 0x4D,
                                          0x8A, 0x91, 0xBC, 0x9B, 0xBF, 0x4A, 0xA3, 0x01 };
  unsigned int N = 12u;

  N += DsdPutArg(Out + N, 2u, Uuid, 16u);
  N += DsdPutArg(Out + N, 3u, Props, PropsBytes);
  Out[0] = 0x41; Out[1] = 0x65; Out[2] = 0x6F; Out[3] = 0x42;   // 'BoeA' 的小端字节
  Out[4] = (unsigned char)N; Out[5] = (unsigned char)(N >> 8); Out[6] = 0; Out[7] = 0;
  Out[8] = 2; Out[9] = 0; Out[10] = 0; Out[11] = 0;
  return N;
}

// HRXA 的 _DSD：rockchip,dma = 字符串 Dma（带结尾 0），rockchip,rx = 类型 RxType、长度 RxLen、取值 RxValue
static unsigned int
DsdHrxa (unsigned char *Out, const char *Dma, unsigned int RxType, unsigned int RxLen, unsigned long long RxValue)
{
  unsigned char Val[32];
  unsigned char Props[192];
  unsigned int  P = 0u;

  P += DsdPutProp(Props + P, "rockchip,dma", Val, DsdPutStr(Val, Dma));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, RxType, RxValue, RxLen));
  return DsdBuild(Out, Props, P);
}

void
TestAudioDsd (void)
{
  unsigned char  B[512];
  unsigned char  Val[32];
  unsigned char  Props[256];
  unsigned int   N;
  unsigned int   P;
  unsigned int   T;
  AUD_DSD_RESULT R;

  Section("audio dsd");
  Check(strcmp(AUD_DSD_DMA_NAME, "DMA2") == 0 && AUD_DSD_RX_REQUEST_MAX == 32u,
        "rockchip,dma must be \"DMA2\", rockchip,rx below 32 (PL330_MAX_PERI)");

  // 开发板实测：HRXA 的 _DSD（Package (2) { "rockchip,dma", "DMA2" }、Package (2) { "rockchip,rx", 21 }），
  // ACPI.sys 交来的 rockchip,rx 为 type 0, length 8。总长 98、rx 的值在偏移 86（脚本按
  // ACPI_METHOD_ARGUMENT_LENGTH 算出）
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  Check(N == 98u, "board _DSD buffer (8-byte integer 21, \"DMA2\") is 98 bytes (got %u)", N);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && strcmp(R.DmaName, "DMA2") == 0 && R.RxRequest == 21u &&
        R.RxBytes == 8u && R.HaveDma == 1u && R.HaveRx == 1u,
        "board _DSD buffer is accepted: dma \"%s\", rx %u from an %u-byte integer (why %u)",
        R.DmaName, R.RxRequest, R.RxBytes, R.Why);
  Check(AudCalcParseDsd(B, N + 16u, &R) == AUD_DSD_OK && R.RxRequest == 21u,
        "a buffer allocated larger than the header length is parsed up to the length");

  // 4 字节整数（V1 结构的 ACPI_METHOD_SET_ARGUMENT_INTEGER 写法）
  N = DsdHrxa(B, "DMA2", 0u, 4u, 21ull);
  Check(N == 94u && AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 21u && R.RxBytes == 4u,
        "4-byte integer 21 is accepted (buffer %u bytes, rx %u, %u bytes)", N, R.RxRequest, R.RxBytes);

  // 8 字节整数超出 32 位：写出原值拒绝
  N = DsdHrxa(B, "DMA2", 0u, 8u, 0x100000015ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_TOO_WIDE && R.Raw == 0x100000015ull && R.Offset == 86u &&
        R.Type == 0u && R.Length == 8u,
        "8-byte integer 0x100000015 -> too wide, raw 0x%llX at offset %u (type %u, length %u)",
        R.Raw, R.Offset, R.Type, R.Length);

  // 类型不符：ACPI_METHOD_ARGUMENT_* 的其余四个取值（STRING 1、BUFFER 2、PACKAGE 3、PACKAGE_EX 4）
  for (T = 1u; T <= 4u; T++) {
    N = DsdHrxa(B, "DMA2", T, 8u, 21ull);
    Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_NOT_INTEGER && R.Type == T && R.Length == 8u,
          "rockchip,rx of type %u (length 8) -> not an integer", T);
  }
  // 整数但长度不是 4 或 8
  N = DsdHrxa(B, "DMA2", 0u, 2u, 21ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_NOT_INTEGER && R.Type == 0u && R.Length == 2u,
        "rockchip,rx integer of length 2 -> not an integer");

  // 范围：31 收，32 与 0xFFFFFFFF 拒（4 字节的 0xFFFFFFFF 不超出 32 位，按范围拒）
  N = DsdHrxa(B, "DMA2", 0u, 8u, 31ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 31u, "rockchip,rx 31 is accepted");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 32ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_OUT_OF_RANGE && R.Raw == 32ull, "rockchip,rx 32 -> out of range");
  N = DsdHrxa(B, "DMA2", 0u, 4u, 0xFFFFFFFFull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_RX_OUT_OF_RANGE && R.Raw == 0xFFFFFFFFull,
        "4-byte rockchip,rx 0xFFFFFFFF -> out of range (fits 32 bits)");

  // rockchip,dma
  N = DsdHrxa(B, "DMA1", 0u, 8u, 21ull);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && strcmp(R.DmaName, "DMA1") == 0 && R.Length == 5u,
        "rockchip,dma \"DMA1\" -> refused, the value is kept for the log (\"%s\")", R.DmaName);
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutArg(Val, 1u, "DMA2", 4u));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && R.Length == 4u,
        "rockchip,dma \"DMA2\" without the terminating 0 (length 4) -> refused");
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutNum(Val, 0u, 2ull, 8u));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_DMA && R.Type == 0u && R.DmaName[0] == 0,
        "rockchip,dma as an integer -> refused (type 0, empty name)");

  // 键缺失、未知键、键的次序与重复
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_KEY_MISSING && R.HaveDma == 1u && R.HaveRx == 0u,
        "only rockchip,dma -> key missing (rockchip,rx)");
  P = DsdPutProp(Props, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_KEY_MISSING && R.HaveDma == 0u && R.HaveRx == 1u,
        "only rockchip,rx -> key missing (rockchip,dma)");
  P = DsdPutProp(Props, "rockchip,rx", Val, DsdPutNum(Val, 0u, 21ull, 8u));
  P += DsdPutProp(Props + P, "rockchip,tplg", Val, DsdPutStr(Val, "i2s-jack"));
  P += DsdPutProp(Props + P, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  P += DsdPutProp(Props + P, "rockchip,rx", Val, DsdPutNum(Val, 0u, 5ull, 8u));
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_OK && R.RxRequest == 21u,
        "rx before dma, an unknown key, and a repeated rx: accepted, the first rx (21) wins (got %u)", R.RxRequest);

  // 属性包成员的形状：键不带结尾 0；成员不是包
  P = DsdPutProp(Props, "rockchip,dma", Val, DsdPutStr(Val, "DMA2"));
  {
    unsigned char Tmp[64];
    unsigned int  K = DsdPutArg(Tmp, 1u, "rockchip,rx", 11u);
    K += DsdPutNum(Tmp + K, 0u, 21ull, 8u);
    P += DsdPutArg(Props + P, 3u, Tmp, K);
  }
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_ENTRY && R.Type == 1u && R.Length == 11u,
        "key \"rockchip,rx\" without the terminating 0 -> malformed entry (type %u, length %u)", R.Type, R.Length);
  P = DsdPutStr(Props, "rockchip,dma");
  N = DsdBuild(B, Props, P);
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_ENTRY && R.Offset == 36u && R.Type == 1u,
        "a bare string in the property package -> malformed entry at offset %u", R.Offset);

  // 头、个数、UUID 与属性包
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  Check(AudCalcParseDsd(B, 8u, &R) == AUD_DSD_BAD_HEADER, "an 8-byte buffer -> bad header");
  Check(AudCalcParseDsd(B, N - 1u, &R) == AUD_DSD_BAD_HEADER && R.Length == 98u,
        "header length 98 larger than the 97-byte buffer -> bad header");
  B[0] = 0x42;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_HEADER && R.Type == 0x426F6542u,
        "signature 0x426F6542 (not 'BoeA') -> bad header");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[8] = 3;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_COUNT && R.Length == 3u, "Count 3 -> bad count");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[16] ^= 0xFFu;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_UUID && R.Offset == 12u, "UUID byte changed -> bad UUID at offset 12");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[32] = 2;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_PACKAGE && R.Offset == 32u && R.Type == 2u,
        "second argument of type 2 (buffer) -> bad package at offset 32");
  N = DsdHrxa(B, "DMA2", 0u, 8u, 21ull);
  B[34] = 63;
  Check(AudCalcParseDsd(B, N, &R) == AUD_DSD_BAD_PACKAGE && R.Length == 63u,
        "package length 63 runs past the 98-byte buffer -> bad package");
}

// =====================================================================================================================
// 输入电平的统计与判读（hdmirxaud/aud_calc.h 的 AudCalcLevelScan、AudCalcLevelWindowDue、AudCalcLevelWindowMs、
// AudCalcLevelVerdict 与短时接收自检的常量，节名 audio level）。输入：
//   - 开发板实测：信号源 1920x1080p60，采集驱动读到 valid yes、48000 Hz；wasrec 录到的每一秒 frames 48000、
//     peak -inf dBFS（全零）。按原样输入 1 秒 48000 帧 × 2 声道全 0（192 000 字节），并按录音流的 DMA 周期
//     512 字节分 375 次统计（第 375 次窗口满）；
//   - 边界（设想值）：-32768、32767、1、-1 各一个样本；不足一帧的尾巴；
//   - 设想值：100 帧，左声道 (i mod 10) × 1000 − 5000、右声道 0（非零 90 个、峰值 5000）。
// 期望值由取值直接数出，写在各条 Check 的说明里。
// =====================================================================================================================
void
TestAudioLevel (void)
{
  static int16_t Pcm[48000u * 2u];          // 1 秒 48 kHz 立体声 16 位（开发板实测的全零秒）
  int16_t        B[8];
  unsigned int   Nz;
  unsigned int   Pk;
  unsigned int   Sm;
  unsigned int   I;
  unsigned long long Win;
  int            DueAt;

  Section("audio level");

  // 报告的布局：内核一侧以 C_ASSERT 核对同一个值（aud_stream.c），这里锁住本模块填写的字段
  Check(sizeof(HRX_AUDIO_LEVEL_MSG) == HRX_AUDIO_LEVEL_BYTES && HRX_AUDIO_LEVEL_BYTES == 48u,
        "HRX_AUDIO_LEVEL_MSG is 48 bytes (twelve 32-bit fields)");
  Check(HRX_AUDIO_MSG_TYPE_LEVEL == 3u && HRX_AUDIO_LEVEL_SRC_STREAM == 1u && HRX_AUDIO_LEVEL_SRC_PROBE == 2u,
        "level report type 3, source 1 = stream, 2 = probe");

  // 开发板实测：48000 Hz 的全零一秒
  memset(Pcm, 0, sizeof(Pcm));
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(Pcm, (unsigned int)sizeof(Pcm), &Nz, &Pk, &Sm);
  Check(Nz == 0u && Pk == 0u && Sm == 96000u,
        "board: 1 s at 48000 Hz, 48000 frames x 2 channels all zero -> nonzero 0, peak 0, samples 96000 (got %u, %u, %u)",
        Nz, Pk, Sm);
  Check(AudCalcLevelVerdict(1u, 0u, Sm, Nz, Nz) == AUD_LEVEL_RX_SILENT,
        "board: stream with the ring all zero -> digital silence from the receiver");
  // 同一秒按 DMA 周期 512 字节分次统计：第 375 次（192000 字节）窗口满，之前不满
  Nz = 0u; Pk = 0u; Sm = 0u; Win = 0ull; DueAt = -1;
  for (I = 0u; I < 375u; I++) {
    AudCalcLevelScan((const unsigned char *)Pcm + I * 512u, 512u, &Nz, &Pk, &Sm);
    Win += 512u;
    if (DueAt < 0 && AudCalcLevelWindowDue(Win, 48000u, 4u)) {
      DueAt = (int)I + 1;
    }
  }
  Check(DueAt == 375 && Sm == 96000u && Nz == 0u && AudCalcLevelWindowMs(Win, 48000u, 4u) == 1000u,
        "board: 512-byte DMA periods at 48000 Hz settle on period 375 (got %d), 96000 samples, 1000 ms", DueAt);
  Check(AudCalcLevelWindowDue(191996ull, 48000u, 4u) == 0u && AudCalcLevelWindowDue(192000ull, 48000u, 4u) == 1u,
        "48000 Hz window: 191996 bytes not yet, 192000 bytes due");

  // 边界：-32768 记 32768；32767；1；-1 的绝对值 1
  memset(B, 0, sizeof(B));
  B[0] = (int16_t)-32768;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 32768u && Sm == 2u, "sample -32768 -> nonzero 1, peak 32768 (got %u, %u)", Nz, Pk);
  B[0] = 0; B[1] = 32767;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 32767u, "sample 32767 (right channel) -> nonzero 1, peak 32767 (got %u, %u)", Nz, Pk);
  B[0] = 1; B[1] = 0;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 1u && Pk == 1u, "sample 1 -> nonzero 1, peak 1");
  B[0] = -1; B[1] = 1;
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 4u, &Nz, &Pk, &Sm);
  Check(Nz == 2u && Pk == 1u, "samples -1 and 1 -> nonzero 2, peak 1");
  // 累加：峰值保留较大者，计数与样本数相加；不足一帧的尾巴（6 字节 = 1 帧 + 2 字节）不计
  B[0] = (int16_t)-32768; B[1] = 0; B[2] = 5; B[3] = 0;
  Nz = 3u; Pk = 100u; Sm = 10u;
  AudCalcLevelScan(B, 6u, &Nz, &Pk, &Sm);
  Check(Nz == 4u && Pk == 32768u && Sm == 12u,
        "accumulate: 6 bytes count 1 frame (the 2-byte tail is ignored), nonzero 3+1, peak max(100, 32768), samples 10+2");
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(B, 0u, &Nz, &Pk, &Sm);
  Check(Nz == 0u && Pk == 0u && Sm == 0u, "0 bytes -> nothing counted");

  // 设想值：100 帧的一段，左声道 (i mod 10) x 1000 - 5000，右声道 0
  for (I = 0u; I < 100u; I++) {
    Pcm[2u * I] = (int16_t)((int)(I % 10u) * 1000 - 5000);
    Pcm[2u * I + 1u] = 0;
  }
  Nz = 0u; Pk = 0u; Sm = 0u;
  AudCalcLevelScan(Pcm, 400u, &Nz, &Pk, &Sm);
  Check(Nz == 90u && Pk == 5000u && Sm == 200u,
        "100 frames, left (i mod 10) x 1000 - 5000, right 0 -> nonzero 90, peak 5000, samples 200 (got %u, %u, %u)",
        Nz, Pk, Sm);

  // 窗口：44100 Hz 176400 字节为 1000 ms，少 4 字节为 999 ms（向下取整）；32000 Hz 128000 字节满；
  // 采样率或帧长为 0 不结算、0 ms
  Check(AudCalcLevelWindowDue(176400ull, 44100u, 4u) == 1u && AudCalcLevelWindowMs(176400ull, 44100u, 4u) == 1000u,
        "44100 Hz: 176400 bytes is due, 1000 ms");
  Check(AudCalcLevelWindowDue(176396ull, 44100u, 4u) == 0u && AudCalcLevelWindowMs(176396ull, 44100u, 4u) == 999u,
        "44100 Hz: 176396 bytes not due, 999 ms (floor)");
  Check(AudCalcLevelWindowDue(128000ull, 32000u, 4u) == 1u && AudCalcLevelWindowMs(128000ull, 32000u, 4u) == 1000u,
        "32000 Hz: 128000 bytes is due, 1000 ms");
  Check(AudCalcLevelWindowDue(192000ull, 0u, 4u) == 0u && AudCalcLevelWindowDue(192000ull, 48000u, 0u) == 0u &&
        AudCalcLevelWindowMs(192000ull, 0u, 4u) == 0u, "rate 0 or frame size 0 -> never due, 0 ms (guarded)");
  Check(AudCalcLevelWindowMs(192000ull * 5000000ull, 48000u, 4u) == 0xFFFFFFFFu,
        "5e6 s of bytes -> ms capped at 0xFFFFFFFF");

  // 判读：录音流的四种与自检
  Check(AudCalcLevelVerdict(1u, 1u, 0u, 0u, 0u) == AUD_LEVEL_SILENCE_CLOCK &&
        AudCalcLevelVerdict(1u, 1u, 96000u, 5u, 5u) == AUD_LEVEL_SILENCE_CLOCK,
        "silence clock -> silence clock whatever the counters say");
  Check(AudCalcLevelVerdict(1u, 0u, 96000u, 90u, 0u) == AUD_LEVEL_DRIVER_ZEROED,
        "stream: ring nonzero 90, packets nonzero 0 -> the driver zeroed the data");
  Check(AudCalcLevelVerdict(1u, 0u, 96000u, 90u, 90u) == AUD_LEVEL_SOUND, "stream: ring and packets nonzero -> sound");
  Check(AudCalcLevelVerdict(1u, 0u, 0u, 0u, 0u) == AUD_LEVEL_NO_SAMPLES, "0 samples -> no samples");
  Check(AudCalcLevelVerdict(0u, 0u, 9600u, 90u, 0u) == AUD_LEVEL_SOUND,
        "probe: ring nonzero (packets are not counted) -> sound");
  Check(AudCalcLevelVerdict(0u, 0u, 9600u, 0u, 0u) == AUD_LEVEL_RX_SILENT, "probe: ring all zero -> receiver silence");
  Check(AUD_LEVEL_NONE != AUD_LEVEL_SILENCE_CLOCK && AUD_LEVEL_NONE != AUD_LEVEL_SOUND,
        "the 'no verdict yet' value differs from every verdict, so a new stream's first report is always logged");

  // 短时接收自检的缓冲：周期 32 字节的倍数且整除缓冲（pl330dma 的要求）；装得下 48 kHz 的 300 ms
  // （开始接收的 50 ms + 统计 100 ms，再留同样长的线程晚到）
  Check(AUD_PROBE_PERIOD_BYTES % 32u == 0u && AUD_PROBE_BUFFER_BYTES % AUD_PROBE_PERIOD_BYTES == 0u,
        "probe period %u bytes is a multiple of 32 and divides the %u-byte buffer", AUD_PROBE_PERIOD_BYTES,
        AUD_PROBE_BUFFER_BYTES);
  Check(AUD_PROBE_BUFFER_BYTES >= 48000u * 4u * 300u / 1000u && AUD_PROBE_RUN_MS == 100u,
        "probe buffer holds 300 ms at 48000 Hz stereo 16-bit (57600 bytes), run 100 ms");
}

// =====================================================================================================================
// 格式列表跟随输入（hdmirxaud/aud_calc.h 的 AudCalcFormatListTarget、AudCalcFormatListInitial、AudCalcRateIndex、
// AudCalcFormatInList，节名 audio format list）。输入：
//   - 开发板实测：设备启动时的列表（三种、缺省 48000）收到 valid 1、fs 48000；拔插与改分辨率的状态序列
//     generation 1 valid 1 fs 48000 → 2 valid 0 fs 0 → 3 valid 1 fs 48000 → 4 valid 0 fs 0 → 5 valid 1 fs 48000
//     （testing.md 的 audio ep packets 一节同一序列）；
//   - 设想值：44100、32000 与表外的 96000、0；缺省不在掩码里的异常记录。
// =====================================================================================================================
void
TestAudioFormatList (void)
{
  // 开发板实测的拔插序列，每行是一条状态消息的（Valid, SampleRate）
  static const unsigned int kSeq[5][2] = { { 1u, 48000u }, { 0u, 0u }, { 1u, 48000u }, { 0u, 0u }, { 1u, 48000u } };
  AUD_FORMAT_LIST Cur;
  AUD_FORMAT_LIST Tgt;
  unsigned int    Changes;
  unsigned int    I;

  Section("audio format list");

  Check(AudCalcRateIndex(48000u) == 0u && AudCalcRateIndex(44100u) == 1u && AudCalcRateIndex(32000u) == 2u,
        "rate index follows the table order 48000, 44100, 32000");
  Check(AudCalcRateIndex(96000u) == AUD_FORMAT_RATE_COUNT && AudCalcRateIndex(0u) == AUD_FORMAT_RATE_COUNT,
        "96000 and 0 are not in the table");
  AudCalcFormatListInitial(&Cur);
  Check(Cur.Mask == 0x7u && Cur.DefaultRate == 48000u && AUD_FORMAT_MASK_ALL == 0x7u,
        "device start: all three rates, default 48000");

  // 开发板实测：启动时的列表收到 valid 1、fs 48000 -> 只有 48000、缺省 48000
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "board: valid 1, fs 48000 on the start list -> change to 48000 only, default 48000 (mask 0x%X)", Tgt.Mask);
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x1u,
        "the same status again -> no change");
  Check(AudCalcFormatListTarget(0u, 0u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "board: valid 0, fs 0 (cable out) -> the list stays 48000 only");
  // 开发板实测的拔插序列：从启动时的列表起，五条状态只改一次
  AudCalcFormatListInitial(&Cur);
  Changes = 0u;
  for (I = 0u; I < 5u; I++) {
    Changes += AudCalcFormatListTarget(kSeq[I][0], kSeq[I][1], &Cur, &Tgt);
    Cur = Tgt;
  }
  Check(Changes == 1u && Cur.Mask == 0x1u && Cur.DefaultRate == 48000u,
        "board: generations 1..5 (valid 1/0/1/0/1 at 48000) change the list once, end 48000 only (changes %u)",
        Changes);

  // 设想值：换到 44100、32000；表外与 0 不动
  Check(AudCalcFormatListTarget(1u, 44100u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x2u && Tgt.DefaultRate == 44100u,
        "valid 1, fs 44100 on the 48000-only list -> 44100 only, default 44100");
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 32000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x4u && Tgt.DefaultRate == 32000u,
        "valid 1, fs 32000 -> 32000 only, default 32000");
  Cur = Tgt;
  Check(AudCalcFormatListTarget(1u, 96000u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x4u && Tgt.DefaultRate == 32000u,
        "valid 1, fs 96000 (not in the table) -> the list stays");
  Check(AudCalcFormatListTarget(1u, 0u, &Cur, &Tgt) == 0u && Tgt.Mask == 0x4u, "valid 1, fs 0 -> the list stays");
  Cur.Mask = 0x1u; Cur.DefaultRate = 44100u;
  Check(AudCalcFormatListTarget(1u, 48000u, &Cur, &Tgt) == 1u && Tgt.Mask == 0x1u && Tgt.DefaultRate == 48000u,
        "mask already 48000 only but default 44100 -> change (the default is part of the target)");

  // 引脚格式核对：只接受当前列表里的 PCM 2 声道 16 位
  Check(AudCalcFormatInList(0x1u, 48000u, 16u, 2u) == 1 && AudCalcFormatInList(0x1u, 44100u, 16u, 2u) == 0,
        "list 48000 only: 48000 accepted, 44100 refused");
  Check(AudCalcFormatInList(0x1u, 48000u, 24u, 2u) == 0 && AudCalcFormatInList(0x1u, 48000u, 16u, 1u) == 0,
        "list 48000 only: 24-bit or mono refused");
  Check(AudCalcFormatInList(0x7u, 32000u, 16u, 2u) == 1 && AudCalcFormatInList(0x7u, 96000u, 16u, 2u) == 0 &&
        AudCalcFormatInList(0x0u, 48000u, 16u, 2u) == 0 && AudCalcFormatInList(0x7u, 0u, 0u, 0u) == 0,
        "start list: 32000 accepted; 96000, an empty list and the unspecified 0/0/0 refused");
}

// =====================================================================================================================
// 上下文清理回调的 IRQL 约定（hdmirxaud/aud_calc.h 的 AudCalcCleanupMayTearDown，节名 audio cleanup）：
//   这个回调登记为设备对象的 EvtCleanupCallback，只在 PnP 移除与驱动卸载两条 PASSIVE 路径上被框架调用，
//   因此它在 PASSIVE 上做日志收尾、不按 IRQL 分支（设计见 docs/hdmi-rx/capture/audio/design.md 的"输入音频
//   驱动"一节与 hdmirxaud/aud_driver.c 的 AudEvtContextCleanup）。
//   输入两类：
//   - 判据：PASSIVE_LEVEL（0）、APC_LEVEL（1）、DISPATCH_LEVEL（2）、CLOCK_LEVEL（13）与 255；
//   - 源码：hdmirxaud\aud_driver.c 里的 AudEvtContextCleanup 函数体（注释与预处理行清空之后），核对它不再
//     按 IRQL 分支跳过收尾，并且两条收尾调用都在。
// =====================================================================================================================
void
TestAudioCleanup (void)
{
  char      *text;
  char      *body;
  char      *end;
  char      *open;
  char      *p;
  long       size = 0;
  int        depth;
  int        skipped;
  char       root[512];
  char       path[600];
  size_t     i;

  Section("audio cleanup");

  // 判据：只有 PASSIVE 允许做收尾（等待 + 文件 I/O）；APC、DISPATCH、CLOCK 与中断级都不允许
  Check(AUD_CLEANUP_IRQL_PASSIVE == 0u && AUD_CLEANUP_IRQL_DISPATCH == 2u,
        "the predicate names the same levels as wdm.h (PASSIVE_LEVEL 0, DISPATCH_LEVEL 2)");
  Check(AudCalcCleanupMayTearDown(AUD_CLEANUP_IRQL_PASSIVE) == 1u,
        "PASSIVE_LEVEL lets the cleanup run the log teardown");
  Check(AudCalcCleanupMayTearDown(1u) == 0u && AudCalcCleanupMayTearDown(AUD_CLEANUP_IRQL_DISPATCH) == 0u &&
        AudCalcCleanupMayTearDown(13u) == 0u && AudCalcCleanupMayTearDown(255u) == 0u,
        "APC_LEVEL 1, DISPATCH_LEVEL 2, CLOCK_LEVEL 13 and 255 do not (the assertion fires instead of a silent skip)");

  // 源码：由仓库根（HrxTestRepoRoot）读 hdmirxaud\aud_driver.c
  if (!HrxTestRepoRoot(root, sizeof(root))) {
    Check(0, "cannot derive the repository root from __FILE__ (%s); compile with an absolute path", __FILE__);
    return;
  }
  snprintf(path, sizeof(path), "%shdmirxaud\\aud_driver.c", root);
  text = AudEpReadFile(path, &size);
  Check(text != NULL && size > 0, "%s is readable (%ld bytes)", path, size);
  if (text == NULL) {
    return;
  }
  HrxScanBlankComments(text);                 /* 注释与预处理行清空：只看代码 */

  // 函数体：取文件里最后一次出现的签名（前向声明在前、定义在后），之后的第一个 { 就是函数体
  body = NULL;
  for (p = strstr(text, "AudEvtContextCleanup(WDFOBJECT Device)"); p != NULL;
       p = strstr(p + 1, "AudEvtContextCleanup(WDFOBJECT Device)")) {
    body = p;
  }
  open = (body != NULL) ? strchr(body, '{') : NULL;
  Check(body != NULL && open != NULL && (open - body) < 64,
        "AudEvtContextCleanup(WDFOBJECT Device) is in the file");
  if (body == NULL || open == NULL) {
    free(text);
    return;
  }
  depth = 0;
  end = NULL;
  for (p = open; *p != '\0'; p++) {
    if (*p == '{') {
      depth++;
    } else if (*p == '}') {
      depth--;
      if (depth == 0) {
        end = p;
        break;
      }
    }
  }
  Check(end != NULL && (size_t)(end - open) > 40u, "its body is a balanced block (%ld bytes)",
        (long)((end != NULL) ? (end - open) : 0L));
  if (end == NULL) {
    free(text);
    return;
  }
  *end = '\0';
  body = open;

  // 两条收尾都在（日志收尾要等工作项出队并做文件 I/O，之后停文件 I/O）
  Check(strstr(body, "AudLogDetachDevice()") != NULL && strstr(body, "AudLogStopFile(0)") != NULL,
        "the body calls AudLogDetachDevice() and AudLogStopFile(0) unconditionally");
  // 不再按 IRQL 分支跳过收尾：旧写法是 "if (KeGetCurrentIrql() == PASSIVE_LEVEL) { ... }"
  Check(strstr(body, "KeGetCurrentIrql() ==") == NULL,
        "no 'KeGetCurrentIrql() == ...' gate that would skip the teardown on another IRQL");
  // 约定由断言钉住：判据函数与读数的写法都在
  skipped = (strstr(body, "NT_ASSERT(AudCalcCleanupMayTearDown") != NULL) ? 1 : 0;
  Check(skipped == 1, "the PASSIVE-only convention is pinned by NT_ASSERT(AudCalcCleanupMayTearDown(...))");
  // 收尾之前先写一行（judged by the ring/file split: the line has to be written before the file is closed）
  p = strstr(body, "AudLogLine(");
  Check(p != NULL && p < strstr(body, "AudLogDetachDevice()"),
        "the line about this last-resort teardown is written before the log is detached (otherwise it never reaches the file)");

  // 三个计数器各出现一次，确认上面的判据落在这个函数体上而不是同一个文件里的别处
  for (i = 0u, skipped = 0; (p = strstr(body, "AudLogDetachDevice()")) != NULL; i++) {
    if (i > 8u) {
      break;
    }
    skipped++;
    body = p + 1;
  }
  Check(skipped == 1, "AudLogDetachDevice() appears exactly once in the body (%d)", skipped);

  free(text);
}

