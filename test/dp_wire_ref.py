#!/usr/bin/env python3
# dp_wire_ref.py：DP 线路格式的参考模型——单测里视频格式映射、MSA 的 MISC、每 TU 字节数与初始阈值、VSC SDP 的
# 载荷与视频端口的 dclk 的期望值由它算出。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：DPA-OUT
#
# 每一段的算式与常数出处写在该段前面的注释里（路径以 ext-src 为根，ext-src 见 docs/external/ext-src.md）。常数写在脚本里，
# 不读那几份源码：本脚本要在没有 ext-src 的机器上照样给出同一份输出。
# 用法（工作树根目录）：
#   python -I test\dp_wire_ref.py
# 输出：每段一组行，与 test\hosttest_dp.c 的期望值逐字相同。
import math

# ---- 编码的四个取值 -------------------------------------------------------------------------------------------------
# 与 driver\dispout_calc.h 的 RKG_DISP_WIRE_* 相同的四个编号：RGB 0、4:2:2 1、4:4:4 2、4:2:0 3。
RGB, Y422, Y444, Y420 = "rgb", "y422", "y444", "y420"

print("== VSAMPLE mapping / per pixel bits (dw-dp.c:340-353, :390-399) ==")
# 映射号是主线驱动输出格式表里枚举 DW_DP_* 的序号：RGB 8 位是 1、10 位是 2，4:4:4 从 5 起，4:2:2 从 9 起，
# 4:2:0 从 13 起。每像素位数照同一张表的 bpp 列：RGB 与 4:4:4 每分量 n 位是 3n，4:2:2 是 2n，4:2:0 是 1.5n。
BPP = {(RGB, 8): 24, (RGB, 10): 30, (Y444, 8): 24, (Y444, 10): 30,
       (Y422, 8): 16, (Y422, 10): 20, (Y420, 8): 12, (Y420, 10): 15}
MAP = {(RGB, 8): 1, (RGB, 10): 2, (Y444, 8): 5, (Y444, 10): 6,
       (Y422, 8): 9, (Y422, 10): 10, (Y420, 8): 13, (Y420, 10): 14}
for (enc, bpc), mapping in MAP.items():
    # VSAMPLE_CTRL：bit22:21 是像素模式（四像素 = 2），bit20:16 是映射号。
    vs = (2 << 21) | (mapping << 16)
    print("%-5s %2d -> mapping %2d bpp %2d VsampleCtrl 0x%08X" % (enc, bpc, mapping, BPP[(enc, bpc)], vs))

print("== MSA MISC (drm_dp.h:44-83, dw-dp.c:1157-1205) ==")
# MISC0、MISC1 按 MISC1 << 8 | MISC0 编号：bit4、bit3 与 bit2:1 是颜色格式（4:4:4 为 2、4:2:2 为 1，都是 BT.709；
# RGB 与 4:2:0 取 0），bit7:5 是每分量位数（8 位 = 1、10 位 = 2），bit14 表示色度在 VSC SDP 里（落在 MISC1
# 的 bit6）。取法照主线的 dw_dp_video_set_msa。
MISC_COLOR = {RGB: 0x00, Y444: 0x1C, Y422: 0x1A, Y420: 0x00}
MISC_BPC = {8: 0x20, 10: 0x40}


def misc(enc, bpc, vsc):
    m = MISC_COLOR[enc] | MISC_BPC[bpc]
    if vsc:
        m |= 1 << 14
    return m


for enc, bpc, vsc in ((RGB, 8, 0), (RGB, 10, 0), (RGB, 10, 1), (Y444, 8, 0), (Y444, 10, 0), (Y422, 8, 0),
                      (Y422, 10, 0), (Y420, 8, 1), (Y420, 10, 1)):
    m = misc(enc, bpc, vsc)
    print("%-5s %2d vsc %d -> MISC0 0x%02X MISC1 0x%02X Msa2 0x%08X Msa3 0x%08X" %
          (enc, bpc, vsc, m & 0xFF, (m >> 8) & 0xFF, (m & 0xFF) << 24, ((m >> 8) & 0xFF) << 24))

print("== TU / VIDEO_CONFIG5 / HBLANK (dw-dp.c:1299-1381, quad pixel) ==")
# 每 TU 平均字节数 = 像素时钟 × 每像素位数 ÷ 8 × 64 ÷（速率 ÷ 1000 × 通道数），取整数部分与一位小数；初始阈值
# t1 × t2 × t3 ÷ 10^6，t1 按位深与编码取（四像素模式），t2 =（速率 ÷ 4）× 1000 ÷ 像素时钟（4:2:0 除以像素时钟
# 的一半），t3 = 平均字节数（有小数时加 1）；不大于 16 或平均字节数小于 10 时取 40。行消隐的链路符号数 =
# 行消隐 ×（速率 ÷ 4）÷ 像素时钟。


def t1_of(enc, bpc, lanes):
    if bpc == 8:
        return (1000 // 2) * lanes if enc == Y422 else (3000 // 16) * lanes
    if bpc == 10:
        return (2000 // 5) * lanes if enc == Y422 else (4000 // 15) * lanes
    raise ValueError(bpc)


def tu(clock, hblank, enc, bpc, lanes, rate):
    peak = clock * BPP[(enc, bpc)] // 8
    link = (rate // 1000) * lanes
    ts = peak * 64 // link
    avg = ts // 1000
    frac = ts // 100 - avg * 10
    t1 = t1_of(enc, bpc, lanes)
    t2 = (rate // 4) * 1000 // (clock // 2 if enc == Y420 else clock)
    t3 = avg + 1 if frac else avg
    th = t1 * t2 * t3 // (1000 * 1000)
    if th <= 16 or avg < 10:
        th = 40
    # VIDEO_CONFIG5：bit22:21 初始阈值的高 2 位、bit19:16 每 TU 字节数的小数、bit13:7 初始阈值的低 7 位、
    # bit6:0 每 TU 字节数的整数部分。
    cfg5 = (((th >> 6) & 3) << 21) | ((frac & 0xF) << 16) | ((th & 0x7F) << 7) | (avg & 0x7F)
    # VIDEO_HBLANK_INTERVAL：bit16 使能、bit15:0 行消隐的链路符号数。
    hbi = 0x10000 | ((hblank * (rate // 4) // clock) & 0xFFFF)
    ok = peak <= lanes * rate
    return avg, frac, th, cfg5, hbi, ok, peak


# 三条时序：1080p60 的 CEA 时序（行消隐 88 + 44 + 148 = 280）、4K60 的 CEA 时序（176 + 88 + 296 = 560）、
# 4K60 的 CVT 缩减消隐时序（48 + 32 + 80 = 160）。
T1080 = (148500, 88 + 44 + 148)
T4K = (594000, 176 + 88 + 296)
T4KRB = (533250, 48 + 32 + 80)
RATES = {"RBR": 162000, "HBR": 270000, "HBR2": 540000, "HBR3": 810000}
for name, (clk, hb), enc, bpc, lanes, r in (
        ("1080p60", T1080, RGB, 8, 4, "HBR2"),
        ("1080p60", T1080, RGB, 10, 4, "HBR2"),
        ("1080p60", T1080, Y444, 10, 4, "HBR2"),
        ("1080p60", T1080, Y422, 8, 4, "HBR2"),
        ("1080p60", T1080, Y422, 10, 2, "HBR"),
        ("4K60 CEA", T4K, Y420, 8, 2, "HBR2"),
        ("4K60 CEA", T4K, Y420, 10, 4, "HBR2"),
        ("4K60 RB", T4KRB, RGB, 10, 4, "HBR3")):
    avg, frac, th, cfg5, hbi, ok, peak = tu(clk, hb, enc, bpc, lanes, RATES[r])
    print("%-8s %-4s %2d %dx%-4s peak %7d fits %d avg %2d.%d thr %3d Config5 0x%08X Hblank 0x%08X" %
          (name, enc, bpc, lanes, r, peak, ok, avg, frac, th, cfg5, hbi))

print("== VSC SDP (drm_dp_helper.c:3609-3670), bank 1 ==")
# 头 00 07 05 13（HB1 0x07 是 VSC SDP、修订号 5、长度 0x13）；载荷只用三个字节：DB16 = 像素编码的高 4 位 |
# 色度的低 4 位，DB17 = 每分量位数的 bit3:0 | 动态范围的 bit7（CTA 为 0x80），DB18 = 内容类型。DB16 落在第 5 个
# 字的最低字节。
VSC_PIXFMT = {RGB: 0x0, Y444: 0x1, Y422: 0x2, Y420: 0x3}
VSC_COLORIMETRY = {"default": 0x0, "bt709": 0x1, "bt2020_rgb": 0x6, "bt2020_ycc": 0x7}
VSC_BPC = {8: 0x1, 10: 0x2}


def vsc(enc, colorimetry, bpc, cta):
    db = [0] * 32
    db[16] = ((VSC_PIXFMT[enc] & 0xF) << 4) | (VSC_COLORIMETRY[colorimetry] & 0xF)
    db[17] = VSC_BPC[bpc] | (0x80 if cta else 0)
    words = [0x00 | (0x07 << 8) | (0x05 << 16) | (0x13 << 24)]
    for i in range(8):
        words.append(db[4 * i] | db[4 * i + 1] << 8 | db[4 * i + 2] << 16 | db[4 * i + 3] << 24)
    return words


for name, enc, cm, bpc, cta in (
        ("YUV420 8 BT709 CTA", Y420, "bt709", 8, 1),
        ("YUV420 10 BT2020_YCC CTA", Y420, "bt2020_ycc", 10, 1),
        ("RGB 10 BT2020_RGB VESA", RGB, "bt2020_rgb", 10, 0),
        ("RGB 8 DEFAULT VESA", RGB, "default", 8, 0),
        ("YUV444 8 BT709 CTA", Y444, "bt709", 8, 1),
        ("YUV422 10 BT2020_YCC CTA", Y422, "bt2020_ycc", 10, 1)):
    w = vsc(enc, cm, bpc, cta)
    print("%-24s header 0x%08X word5(+0x14) 0x%08X others 0" % (name, w[0], w[5]))

print("== VP0 clock per encoding (rockchip_vop2_reg.c:1546-1556, :1608-1653) ==")
# dclk_out = 像素时钟 ÷ 4（4:2:0 时 ÷ 8）；dclk 取 dclk_out 的 4、2、1 倍中不超过 600 MHz 的最大者；core 分频 =
# dclk ÷（像素时钟 ÷ 4），输出分频 = dclk ÷ dclk_out，两者都按 log2 写进 DSP_CLK_CTRL。
DCLK_MAX_HZ = 600000000


def vp0(clock, enc):
    v = clock * 1000                      # 与参考一样按 Hz 算
    out = v >> 3 if enc == Y420 else v >> 2
    for k in (4, 2, 1):
        if out * k <= DCLK_MAX_HZ:
            dclk = out * k
            break
    else:
        return None
    core = dclk // (v >> 2)
    outdiv = dclk // out
    return dclk, int(math.log2(core)), int(math.log2(outdiv))


for clk, enc in ((148500, RGB), (148500, Y422), (148500, Y420), (594000, RGB), (594000, Y420),
                 (601000, RGB), (1188000, Y420), (1188000, RGB), (2500000, RGB)):
    r = vp0(clk, enc)
    if r is None:
        print("pixel %7d %-4s -> dclk out of range" % (clk, enc))
    else:
        print("pixel %7d %-4s -> V0PLL/dclk %9d Hz core_div log2 %d out_div log2 %d" % (clk, enc, r[0], r[1], r[2]))

print("== DP wire format bits (dw-dp.c:1755-1797 rules) ==")
# 目标 2 报给系统的线路格式位：八种格式按输出格式表的次序（RGB 10、RGB 8、4:4:4 10、4:4:4 8、4:2:2 10、4:2:2 8、
# 4:2:0 10、4:2:0 8）逐条判，六项条件：位深不超过上限（DeepColor 为 0 时 8，否则 EDID 1.4 的数字输入位深，未定义
# 时 8）、编码在显示器的编码集合里（RGB 恒在，4:4:4 与 4:2:2 取 EDID 1.4 特性字节或 CTA 头，4:2:0 取 Y420CMDB
# 或 Y420VDB）、4:2:0 另要对端支持 VSC 色度扩展（VscOk）且 SetTimings 非 0、只支持 4:2:0 的模式不报其它编码、
# 每像素位数（上面 VSAMPLE 一段的 BPP：24/30/24/30/20/16/15/12）算出的带宽不超过通道数 × 速率、视频端口给得出 dclk（见上面 VP0 clock 一段）。
# 返回值的位排法：每个编码占 6 位，从低到高 RGB [7:2]、4:4:4 [13:8]、4:2:2 [19:14]、4:2:0 [25:20]；
# 8 位是 0x02、10 位是 0x04。开关 WireFormat 的 1、2、3 只留所选的一组，那一组一位也没有时仍报 RGB 一组。
SHIFT = {RGB: 2, Y444: 8, Y422: 14, Y420: 20}
BIT = {8: 0x02, 10: 0x04}
ORDER = ((RGB, 10), (RGB, 8), (Y444, 10), (Y444, 8), (Y422, 10), (Y422, 8), (Y420, 10), (Y420, 8))


def wire(clock, lanes, rate, edid_bpc, deep, c444, c422, cmdb, vdb, vsc_ok, settimings, sw=0):
    maxbpc = 8 if deep == 0 else (edid_bpc if edid_bpc else 8)
    out = 0
    for enc, bpc in ORDER:
        if settimings == 0 and not (enc == RGB and bpc == 8):
            continue
        if bpc > maxbpc:
            continue
        if enc == Y444 and not c444:
            continue
        if enc == Y422 and not c422:
            continue
        if enc == Y420 and not (cmdb or vdb):
            continue
        if enc == Y420 and not vsc_ok:
            continue
        if enc != Y420 and vdb:
            continue
        if clock * BPP[(enc, bpc)] // 8 > lanes * rate:
            continue
        if vp0(clock, enc) is None:
            continue
        out |= BIT[bpc] << SHIFT[enc]
    if sw in (1, 2, 3):
        pick = {1: Y444, 2: Y422, 3: Y420}[sw]
        sel = out & (0x3F << SHIFT[pick])
        out = sel if sel else (out & (0x3F << SHIFT[RGB]))
    return out


CASES = (
    ("W1 1080p60 4xHBR2 bpc10 deep1 444 422 vsc", (148500, 4, 540000, 10, 1, 1, 1, 0, 0, 1, 1)),
    ("W2 same, DeepColor 0", (148500, 4, 540000, 10, 0, 1, 1, 0, 0, 1, 1)),
    ("W3 same, EDID bpc undefined (0)", (148500, 4, 540000, 0, 1, 1, 1, 0, 0, 1, 1)),
    ("W4 4K60 VIC97 cmdb 2xHBR2 vsc", (594000, 2, 540000, 10, 1, 1, 1, 1, 0, 1, 1)),
    ("W4b same, vsc 0", (594000, 2, 540000, 10, 1, 1, 1, 1, 0, 0, 1)),
    ("W4c same, SetTimings 0", (594000, 2, 540000, 10, 1, 1, 1, 1, 0, 1, 0)),
    ("W5 4K60 VIC97 cmdb 4xHBR2 vsc", (594000, 4, 540000, 10, 1, 1, 1, 1, 0, 1, 1)),
    ("W6 4K60 420-only (vdb) 4xHBR2 vsc", (594000, 4, 540000, 10, 1, 1, 1, 0, 1, 1, 1)),
    ("W7 4K120 1188000 cmdb 4xHBR3 vsc", (1188000, 4, 810000, 10, 1, 1, 1, 1, 0, 1, 1)),
    ("W8 1080p60 RGB only EDID 1.3 (no 444/422) bpc 8", (148500, 4, 540000, 8, 1, 0, 0, 0, 0, 0, 1)),
)
for name, args in CASES:
    print("%-48s -> 0x%08X" % (name, wire(*args)))
for sw in (1, 2, 3):
    print("W5 with WireFormat %d -> 0x%08X" % (sw, wire(594000, 4, 540000, 10, 1, 1, 1, 1, 0, 1, 1, sw)))
print("W1 with WireFormat 3 (no 420) -> 0x%08X" % wire(148500, 4, 540000, 10, 1, 1, 1, 0, 0, 1, 1, 3))

print("== VP0 DSP_CTRL per encoding (dw_dp-rockchip.c:32-68, rockchip_drm_vop2.c:314-371, :1820-1856) ==")
# 目标 2 的 DSP_CTRL 整字：以开发板实测的 VP0 现值 0x8000000F（`0xC00 DSP_CTRL = 0x8000000F`，bit31 是待机）
# 为底，只改这几处：
#   OUT_MODE [3:0]：4:2:2 是 S888_DUMMY 12（0xC）、4:2:0 是 YUV420 14（0xE）、4:4:4 与 RGB 是 AAAA 15（0xF）；
#   R2Y bit15：YCbCr 置 1、RGB 清 0；
#   RB 交换 bit9 与 RG 交换 bit10：只给 4:4:4（主线对 YUV8_1X24/YUV10_1X30 且 OUT_MODE 是 AAAA 时置 RB，RK3588 两位都置）；
#   pre_dither_down_en bit16：只给 RGB 8 位（厂商内核 vop2_dither_setup 的规则，与 HDMI 相同）；
#   dither_down_en bit17、dither_down_sel [19:18]、dither_down_mode bit20：ALLERGO、关（0）；
#   待机 bit31：点亮时清 0。
# 其余位与现值相同：现值里没有别的位（0x8000000F 只有 bit31 与 OUT_MODE）。
DSP_CTRL_KEEP = 0x8000000F
OUT_MODE = {RGB: 0xF, Y444: 0xF, Y422: 0xC, Y420: 0xE}
DSP_OWN = (1 << 31) | 0x001F0000 | 0x00008000 | 0x00000400 | 0x00000200 | 0x00000080 | 0x00000040 | 0x00000020 | 0xF


def dsp_ctrl(enc, bpc, standby=0):
    own = OUT_MODE[enc] & 0xF
    if enc != RGB:
        own |= 0x8000                     # R2Y
    if enc == Y444:
        own |= 0x200 | 0x400              # RB_SWAP | RG_SWAP
    if enc == RGB and bpc == 8:
        own |= 0x10000                    # pre_dither_down_en
    if standby:
        own |= 1 << 31
    return (DSP_CTRL_KEEP & ~DSP_OWN) | own


for enc in (RGB, Y444, Y422, Y420):
    for bpc in (8, 10):
        print("%-4s %2d bit -> dsp_ctrl 0x%08X" % (enc, bpc, dsp_ctrl(enc, bpc)))
print("rgb 8 bit in standby -> dsp_ctrl 0x%08X" % dsp_ctrl(RGB, 8, 1))

print("== VP0 DSP_CLK_CTRL per encoding (rockchip_vop2_reg.c:1608-1653) ==")
# DSP_CLK_CTRL：[1:0] core 分频、[3:2] out 分频，值都是 log2（上面 VP0 clock 一段算的两个分频）。
for clk, enc in ((148500, RGB), (148500, Y420), (594000, Y420)):
    dclk, core, outdiv = vp0(clk, enc)
    print("pixel %7d %-4s -> dclk %9d Hz core log2 %d out log2 %d clk_ctrl 0x%08X" %
          (clk, enc, dclk, core, outdiv, core | (outdiv << 2)))

print("== I2C-over-AUX plan (drm_dp_helper.c:2148-2230; 16-byte split, zero-length stop) ==")
# 一次 I2C 请求排成的 AUX 请求序列，单测 test\hosttest_dp.c 的 DPA-OUT-AUXI 组按此逐笔核对。
# 次序照 Linux 的 drm_dp_i2c_xfer [参考: ext-src/linux-dp-helper-sdp/drivers/gpu/drm/display/drm_dp_helper.c:2148-2230]：
# 每一笔带"事务未结束"（MOT），最后一笔零长度、不带 MOT。本驱动与 Linux 的差别是不发起始的空地址包，收尾仍单独
# 发一笔零长度的结束请求；写段（偏移字节加数据）与读段都按 16 字节拆分（RKG_DP_AUX_MAX_BYTES），偏移字节高位在前。
def plan(addr8, eddc, seg, word_off, off_size, offset, wr, rd):
    a7 = addr8 >> 1
    steps = []
    if eddc:
        # 段指针与字偏移是两个从机地址上的两笔写：段指针在 0x30，数据在 a7。段 0 时没有段指针那一笔。
        if seg:
            steps.append(("I2C_WRITE|MOT", 0x30, 1, "segment pointer %d" % seg))
        steps.append(("I2C_WRITE|MOT", a7, 1, "word offset 0x%02X" % word_off))
    else:
        # 偏移字节与要写的数据合成同一段，首笔的前 off_size 字节是偏移。
        prefix = " ".join("%02X" % ((offset >> (8 * (off_size - 1 - i))) & 0xFF) for i in range(off_size))
        n = off_size + wr
        first = True
        while n > 0:
            c = min(16, n)
            note = ("offset %s + %d data byte(s)" % (prefix, c - off_size)) if first else ("%d data byte(s)" % c)
            steps.append(("I2C_WRITE|MOT", a7, c, note))
            n -= c
            first = False
    off = 0
    while off < rd:
        c = min(16, rd - off)
        steps.append(("I2C_READ|MOT", a7, c, "buffer offset %d" % off))
        off += c
    steps.append(("I2C_READ" if rd else "I2C_WRITE", a7, 0, "stop"))
    return steps


# EDID 的地址 0xA0、段 0 与 1、各读 128 字节；MCCS 的 0x6E、偏移长 1、偏移 0x51、写 5 读 11。步数依次是 11、10、3。
for title, args in (("EDID seg 1 off 0x80 read 128", (0xA0, 1, 1, 0x80, 0, 0, 0, 128)),
                    ("EDID seg 0 off 0 read 128", (0xA0, 1, 0, 0x00, 0, 0, 0, 128)),
                    ("MCCS 0x6E write 5 then read 11, offset size 1 offset 0x51", (0x6E, 0, 0, 0, 1, 0x51, 5, 11))):
    steps = plan(*args)
    print(title, "->", len(steps), "steps")
    for index, (request, address, size, note) in enumerate(steps, 1):
        print("  %2d %-14s addr7 0x%02X len %2d %s" % (index, request, address, size, note))

print("== HDR static metadata SDP (BSP dw-dp.c:2387-2442, bank 2) ==")
# 输入是 RkgDispHdmiQpDrmFrame 造的 30 字节 DRM 信息帧：头 4 字节（类型 0x87、版本、长度、校验和）之后是 26 字节
# 载荷。SDP 的头是 00 87 1D 4C（HB0 0、HB1 0x87、HB2 0x1D、HB3 0x13 << 2），DB0 取帧的第 1 字节（版本）、
# DB1 取第 2 字节（长度）、DB2～DB27 取帧的第 4～29 字节，其余载荷字节 0。九个字按小端拼，每字取 4 个字节。


def hdr_sdp(frame):
    db = [0] * 32
    db[0] = frame[1]
    db[1] = frame[2]
    db[2:28] = frame[4:30]
    words = [0x4C1D8700]
    for i in range(8):
        words.append(db[4 * i] | (db[4 * i + 1] << 8) | (db[4 * i + 2] << 16) | (db[4 * i + 3] << 24))
    return words


# 两份输入：缺省帧（EOTF 2、其余 0，校验和 0x5C）与载荷 0x10～0x29 的帧（核对 DB2～DB27 的落位；
# 校验和不进 SDP，写 0）。
for name, frame in (("default (eotf 2, all 0)", [0x87, 0x01, 0x1A, 0x5C, 0x02] + [0] * 25),
                    ("payload 0x10..0x29", [0x87, 0x01, 0x1A, 0x00] + [0x10 + k for k in range(26)])):
    words = hdr_sdp(frame)
    print(name)
    for index, word in enumerate(words):
        print("  word %d = 0x%08X" % (index, word))
