/* 设备替身：顶替 MPP 的 osal/driver 五个文件里 mpp_device.h 声明的接口，把 HAL
 * 写出的寄存器按作业捕获下来，供 -mpp-dump 与比较器读。
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 * 文档：VID-TEST-ORCL
 *
 * 电脑上没有 /dev/mpp_service，也没有厂商内核：本文件按 mpp_device.h 的接口与
 * osal/driver/mpp_service.c 的语义实现同一组命令。rofake_plat.c 里的同名函数是
 * 弱符号，链接器用这里的强符号。
 *
 * 每个设备句柄记客户端号与一份字粒度的寄存器镜像（带"本作业写过"的位图）。镜像
 * 的值跨作业保留，位图在每个作业的 CMD_SEND 之后清空：捕获只看本作业写过的字。
 *
 * 一次 CMD_SEND 可以带几个作业：MPP 在 JPEG 的四段分核里对每一段写一份寄存器，段与
 * 段之间发 MPP_DEV_DELIMIT，最后统一发一次 CMD_SEND（hal_jpege_vepu2_v2.c 的
 * multi_core_start）。DELIMIT 把此前写过的字、偏移表与读区间结成一个待送作业并清位
 * 图，其后的写属于下一份；CMD_SEND 把最后一份也结掉，再把各份按结成的次序各记一条
 * 捕获。每个待送作业另留一份结成时刻下的镜像，回填用它，不用被后一份覆盖过的
 * 镜像。没有 DELIMIT 的送出只有一份，捕获、回填与打印都与改动前相同。
 *
 * 读区间在用镜像回填之后，再按客户端的一张"偏移 → 值"表写各偏移：解码客户端写
 * 状态字，编码客户端写完成位、码流长度、QP 和与统计量（见 k_ro_dev_clients）。
 *
 * 每个拒绝在第一次出现时向标准错误写一行原因（对象、调用与取值），之后只返回
 * 失败。本程序以无线程模式驱动 MPP，这些计数不做原子操作。 */

/* MPP 的头会引入替身的 <unistd.h>；先关掉 UCRT 的非标准名别名（read → _read
 * 一类），替身声明的 read 才不会与它冲突。与 rofake_plat.c 同一做法。 */
#define _CRT_DECLARE_NONSTDC_NAMES 0

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mpp_device.h"
#include "mpp_platform.h"

#include "regoracle.h"
#include "regoracle_tables.h"

/* 寄存器镜像的容量：0x5000 字节，覆盖 VEPU580 的七段写（0x000 的 CTL 段到
 * 0x3000 的 OSD 段末尾）与状态段读（0x4000 起 sizeof(Vepu580Status)），即
 * VEPU580_DBG_OFFSET（0x5000）以下（mpp\hal\rkenc\common\vepu580_common.h 第
 * 13～22 行）；解码各客户端用到的范围也在这里面：VDPU381 到 0x458、AV1 的
 * VdpuAv1dRegSet 是 0x800 字节、VDPU121 的 M2vdVdpu2Reg 是 0x27C 字节、rkjpegd
 * 的 JpegRegSet 是 0xA8 字节。
 *
 * 一张表一种大小，不按客户端取上限：回填、捕获与越界判定都不分支（编码原则第
 * 9 条），解码客户端多看一段 0 的代价是每个句柄 20 KB。 */
#define RO_DEV_REG_BYTES 0x5000
#define RO_DEV_REG_WORDS (RO_DEV_REG_BYTES / 4)

/* 一个作业的偏移表与行缓冲表的条数：与 mpp_device.h 的 MPP_MAX_REG_TRANS_NUM
 * 同值，行缓冲按 vdpu34x_com.c 的十个 RCB 再留余量。 */
#define RO_DEV_MAX_OFFSETS 80
#define RO_DEV_MAX_RCBS    32

/* 一个作业里待回填的读区间条数：H.264 与 AV1 的 HAL 各只登记一段，本份的两个
 * HAL 也是各一段（整份寄存器结构）。 */
#define RO_DEV_MAX_READS   8

/* 一次送出最多几个作业：取 MPP 的 MAX_CORE_NUM（hal_jpege_vepu2_v2.c 的 MAX_CORE_NUM），
 * RK3588 的 JPEG 编码把一张大图分给四个核，一次送出四份寄存器。 */
#define RO_DEV_MAX_JOBS    4

/* 完成状态（内核判定表，见 docs/video/testing/reg-oracle/design.md 的"设备替身与捕获"）：VDPU121 的 HAL 整份
 * 读回寄存器结构，状态字是 sw55（寄存器 55，0x0DC）：bit0 dec_irq、bit4
 * dec_rdy_int 置起即完成，0x11；rkjpegd 的 HAL 整份读回 JpegRegSet，状态字是
 * reg1_int（寄存器 1，0x004）：dec_irq_raw（bit6）、dec_irq（bit8）、dec_rdy_sta
 * （bit9）置起即完成，0x340。两者的错误位都不置起。 */
#define RO_DEV_STA_OFF_VDPU2   0x0DCu
#define RO_DEV_STA_VDPU2       0x00000011u
#define RO_DEV_STA_OFF_JPEG    0x004u
#define RO_DEV_STA_JPEG        0x00000340u

/* 两个 HAL 整份写出的寄存器字数：M2vdVdpu2Reg 159 个、JpegRegSet 42 个；VDPU121
 * 单元可写表覆盖的寄存器 50～158 共 109 个（0x0C8～0x278，含内核自管的 0x0DC 与
 * 0x0E8）。 */
#define RO_DEV_VDPU2_REGS      159u
#define RO_DEV_JPEG_REGS       42u
/* VEPU121 的 JPEG 编码整份寄存器结构的字数：VEPU_JPEGE_VEPU2_NUM_REGS
 * （hal_jpege_vepu2_v2.c），184 个字、736 字节。 */
#define RO_DEV_JPEGE_REGS      184u
#define RO_DEV_VDPU2_TABLE     109u

/* 开发板实测的完成状态（见 platform.md 的依据）。RKVDEC 在 0x380，AV1 在 0x004
 * （AV1 的 HAL 从偏移 0 写整份寄存器结构，swreg1 的第 12 位是就绪位）。 */
#define RO_DEV_STA_VDPU38X  0x00000107u
#define RO_DEV_STA_AV1D     0x00001100u

/* H.264、HEVC 与 VP9 的中断状态段从寄存器 224 起（vdpu34x_com.h），也就是
 * 0x380；AV1 的 HAL 从偏移 0 读回整份结构，状态字是 swreg1，即 0x004。 */
#define RO_DEV_STA_OFF_VDPU34X (224u * 4u)
#define RO_DEV_STA_OFF_AV1D    4u

/* 编码客户端（RKVENC）的回填：
 *
 * 0x02C 是中断状态，开发板实测正常完成一帧时 0x00000001（bit0 enc_done_sta 置起、
 * 四个错误位全清）；0x4000 是码流长度，电脑上没有硬件，取 256，不超过任一段的码流
 * 缓冲（最小的 base_176x144 是 103,552 字节）；0x400C 是 QP 和，按本作业写过的
 * 0x300 与 0x310 现算；状态段其余统计字取 0 或核对开关给的取值。
 *
 * HAL 判完成只看 0x02C 的 enc_done_sta 与错误位，ret_task 只用 bs_lgth_l32、
 * qp_sum 与统计量（hal_h264e_vepu580.c 第 2293～2335、2447～2501 行）。 */
#define RO_DEV_ENC_STA_OFF     0x02Cu
#define RO_DEV_ENC_STA_VAL     0x00000001u
#define RO_DEV_ENC_BSLEN_OFF   0x4000u
#define RO_DEV_ENC_BSLEN       256u
#define RO_DEV_ENC_QPSUM_OFF   0x400Cu

/* QP 和取自本作业写过的两个寄存器：0x300 的 enc_stnd（bit0）与 pic_qp（[13:8]）、
 * 0x310 的 pic_wd8_m1（[10:0]）与 pic_hd8_m1（[26:16]）（vepu580_common.h 第
 * 334～371 行）。硬件的 0x400C 按 enc_stnd 换累加的粒度，本文件照它算：
 *
 * - enc_stnd 为 0（H.264）累加宏块：HAL 按 16 对齐填两个尺寸
 *   （hal_h264e_vepu580.c ），宏块数 =
 *   ((pic_wd8_m1 + 1) / 2) × ((pic_hd8_m1 + 1) / 2)。
 * - enc_stnd 为 1（HEVC）累加编码尺寸里的 8×8 块：HAL 按 8 对齐填两个尺寸
 *   （hal_h265e_vepu580.c 第 2788、2791 行），块数 = (pic_wd8_m1 + 1) ×
 *   (pic_hd8_m1 + 1)。HAL 算平均 QP 的除数是 CTU 数乘 64，与这个块数不是同一个数
 *   （的 mb64_num 与 mb8_num = mb64_num << 6，
 *   quality_real = qp_sum / mb8_num），两者只在宽高都是 64 的倍数时相同：
 *   hevc_176x144 是 9 个 CTU、除数为 576，而编码尺寸里的 8×8 块数是 396。本文件
 *   按硬件累加的粒度（8×8 块）算 0x400C。
 *
 * 口径只看本作业写过的 0x300：设备替身不知道段与格式，enc_stnd 就是 HAL 交给
 * 硬件、硬件据以决定累加粒度的位。 */
#define RO_DEV_ENC_PIC_OFF     0x300u
#define RO_DEV_ENC_RSL_OFF     0x310u

/* JPEG 编码客户端（VEPU121）的回填两项：
 *
 * 0x0D4（regs[53]）是硬件写出的码流位数。必须回填：MPP 的 multi_core_wait 取每一段
 * 读回的这个字除以 8 作段长，从该段的分段缓冲拷进输出缓冲（hal_jpege_vepu2_v2.c 第
 * 779～785 行），而写入时它是缓冲的余量（几兆字节），不回填就会按余量拷到缓冲之外。
 * 电脑上没有硬件，取 256 字节 × 8，不超过任一段的输出缓冲；核对开关可以换别的取值
 * （ro_dev_enc_fill_override 的 bs_len），用来证明它不进写表。
 *
 * 0x1B4（regs[109]）是中断与完成位。取本作业写入的值清去 bit6～0，再置 bit0（中断）
 * 与一个完成位：本作业 0x1AC 的 bit24（part_not_end，MPP 的 regs[107]）为 0 时报帧
 * 完成 bit1，为 1 时报片完成 bit2。位义见 docs/video/encode/jpeg/reference.md 的
 * "位域头"一节：bit0 状态、bit1 帧完成、bit2 片完成、bit4～6 三个错误位（0x70）。
 * 末段报帧完成、非末段报片完成在 JPEG 编码库里仍标为推断（design.md 的"要上板核对
 * 的推断"），开发板读数取回后改用读数。MPP 只取读回值的 val & 0x70（第 761、779、
 * 876 行），完成位取哪一个不进 MPP 的任何分支。 */
#define RO_DEV_JPEGE_BSLEN_OFF 0x0D4u
#define RO_DEV_JPEGE_PART_OFF  0x1ACu
#define RO_DEV_JPEGE_INT_OFF   0x1B4u

/* 回填表的一项：读区间里的偏移、这个字的来源与常量取值。来源是常量、编码的码流
 * 长度、编码的 QP 和（按本作业写过的寄存器算）、编码的统计量（核对开关给的取值）
 * 与 JPEG 编码的两项（码流长度与完成位）。这些来源都在一张表里，回填循环不按
 * 客户端分支（编码原则第 9 条）。 */
typedef enum RoDevFillKind {
    RO_DEV_FILL_CONST = 0,
    RO_DEV_FILL_BSLEN,
    RO_DEV_FILL_QP_SUM,
    RO_DEV_FILL_STAT,
    RO_DEV_FILL_JPEGE_BSLEN,
    RO_DEV_FILL_JPEGE_INT
} RoDevFillKind;

typedef struct RoDevFill {
    uint32_t      Offset;
    RoDevFillKind Kind;
    uint32_t      Value;
} RoDevFill;

/* 核对开关的分量：码流长度、统计量与 QP 和的偏差。正式运行不调
 * ro_dev_enc_fill_override 与 ro_dev_enc_qpsum_bias，三个取值保持缺省（256、0、0）。 */
static uint32_t g_ro_enc_bs_len = RO_DEV_ENC_BSLEN;
static uint32_t g_ro_enc_stat;
static uint32_t g_ro_enc_qp_sum_bias;

/* 各客户端的回填表。解码客户端的项是开发板实测或内核判定表给出的状态字；编码
 * 客户端的统计字取 Vepu580Status 里 HAL 与调优读的那一组（）：
 * SSE 低 16 位与字节数高 8 位、SSE 高 32 位、SAO 与 RDO 的位长、八个分块计数、
 * madp、madi、分块计数与按阈值分档的四个计数；它们不随作业写表改变，电脑上没有
 * 硬件时取 0，不凭空造与输入无关的统计。
 *
 * 两个分母计数（0x4124 st_bnum_cme、0x412C st_bnum_b16）也在表里：HAL 用它们
 * 除 madi 与 madp，换成非 0 的统计量时两个计数一起非 0，除法不会除到 0。 */
static const RoDevFill k_ro_fill_vdpu34x[] = {
    { RO_DEV_STA_OFF_VDPU34X, RO_DEV_FILL_CONST, RO_DEV_STA_VDPU38X },
};
static const RoDevFill k_ro_fill_av1d[] = {
    { RO_DEV_STA_OFF_AV1D, RO_DEV_FILL_CONST, RO_DEV_STA_AV1D },
};
static const RoDevFill k_ro_fill_vdpu2[] = {
    { RO_DEV_STA_OFF_VDPU2, RO_DEV_FILL_CONST, RO_DEV_STA_VDPU2 },
};
static const RoDevFill k_ro_fill_jpeg[] = {
    { RO_DEV_STA_OFF_JPEG, RO_DEV_FILL_CONST, RO_DEV_STA_JPEG },
};
static const RoDevFill k_ro_fill_rkvenc[] = {
    { RO_DEV_ENC_STA_OFF,   RO_DEV_FILL_CONST,  RO_DEV_ENC_STA_VAL },
    { RO_DEV_ENC_BSLEN_OFF, RO_DEV_FILL_BSLEN,  0u },
    { RO_DEV_ENC_QPSUM_OFF, RO_DEV_FILL_QP_SUM, 0u },
    { 0x4004u, RO_DEV_FILL_STAT, 0u },  /* st_sse_bsl：SSE 低 16 位与字节数高 8 位 */
    { 0x4008u, RO_DEV_FILL_STAT, 0u },  /* sse_h32 */
    { 0x4010u, RO_DEV_FILL_STAT, 0u },  /* st_sao：两个 SAO 计数 */
    { 0x4014u, RO_DEV_FILL_STAT, 0u },  /* rdo_head_bits */
    { 0x4018u, RO_DEV_FILL_STAT, 0u },  /* st_head_res_bl */
    { 0x401Cu, RO_DEV_FILL_STAT, 0u },  /* rdo_res_bits_h24 */
    { 0x4100u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_p64 */
    { 0x4104u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_p32 */
    { 0x4108u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_p16 */
    { 0x410Cu, RO_DEV_FILL_STAT, 0u },  /* st_pnum_p8 */
    { 0x4110u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_i32 */
    { 0x4114u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_i16 */
    { 0x4118u, RO_DEV_FILL_STAT, 0u },  /* st_pnum_i8 */
    { 0x411Cu, RO_DEV_FILL_STAT, 0u },  /* st_pnum_i4 */
    { 0x4120u, RO_DEV_FILL_STAT, 0u },  /* madp */
    { 0x4124u, RO_DEV_FILL_STAT, 0u },  /* st_bnum_cme */
    { 0x4128u, RO_DEV_FILL_STAT, 0u },  /* madi */
    { 0x412Cu, RO_DEV_FILL_STAT, 0u },  /* st_bnum_b16 */
    { 0x4130u, RO_DEV_FILL_STAT, 0u },  /* num_madi_max_b16 */
    { 0x4134u, RO_DEV_FILL_STAT, 0u },  /* md_sad_b16num0 */
    { 0x4138u, RO_DEV_FILL_STAT, 0u },  /* md_sad_b16num1 */
    { 0x413Cu, RO_DEV_FILL_STAT, 0u },  /* md_sad_b16num2 */
    { 0x4140u, RO_DEV_FILL_STAT, 0u },  /* md_sad_b16num3 */
    { 0x4144u, RO_DEV_FILL_STAT, 0u },  /* madi_b16num0 */
    { 0x4148u, RO_DEV_FILL_STAT, 0u },  /* madi_b16num1 */
    { 0x414Cu, RO_DEV_FILL_STAT, 0u },  /* madi_b16num2 */
    { 0x4150u, RO_DEV_FILL_STAT, 0u },  /* madi_b16num3 */
};

/* JPEG 编码客户端（VEPU121）的两项，理由见上面两条注释。两项都按本作业的镜像算，
 * 不取整个设备的当前镜像：四段写的是同一组偏移，镜像里只剩最后一段的值。 */
static const RoDevFill k_ro_fill_jpege[] = {
    { RO_DEV_JPEGE_BSLEN_OFF, RO_DEV_FILL_JPEGE_BSLEN, 0u },
    { RO_DEV_JPEGE_INT_OFF,   RO_DEV_FILL_JPEGE_INT,   0u },
};

typedef struct RoDevClient {
    int             Client;
    const RoDevFill *Fill;
    int             FillCount;
} RoDevClient;

#define RO_DEV_FILL_COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

/* 本程序接六个客户端：RKVDEC（H.264、HEVC、VP9）、AV1DEC、VDPU2（MPEG-1/2、
 * MPEG-4、VP8）、JPEG_DEC（JPEG）、RKVENC（VEPU580 的 H.264 与 HEVC）与
 * VEPU2_JPEG（VEPU121 的 JPEG 编码）。表里没有的客户端由 mpp_dev_init 拒绝：
 * VEPU2（18）在能力掩码里而没有设备后端，本阶段没有走它的路径。 */
static const RoDevClient k_ro_dev_clients[] = {
    { VPU_CLIENT_RKVDEC,      k_ro_fill_vdpu34x, RO_DEV_FILL_COUNT(k_ro_fill_vdpu34x) },
    { VPU_CLIENT_AV1DEC,      k_ro_fill_av1d,    RO_DEV_FILL_COUNT(k_ro_fill_av1d) },
    { VPU_CLIENT_VDPU2,       k_ro_fill_vdpu2,   RO_DEV_FILL_COUNT(k_ro_fill_vdpu2) },
    { VPU_CLIENT_JPEG_DEC,    k_ro_fill_jpeg,    RO_DEV_FILL_COUNT(k_ro_fill_jpeg) },
    { VPU_CLIENT_RKVENC,      k_ro_fill_rkvenc,  RO_DEV_FILL_COUNT(k_ro_fill_rkvenc) },
    { VPU_CLIENT_VEPU2_JPEG,  k_ro_fill_jpege,   RO_DEV_FILL_COUNT(k_ro_fill_jpege) },
};

static const RoDevClient *ro_dev_client(int type)
{
    int i;

    for (i = 0; i < (int)(sizeof(k_ro_dev_clients) / sizeof(k_ro_dev_clients[0])); i++) {
        if (k_ro_dev_clients[i].Client == type)
            return &k_ro_dev_clients[i];
    }
    return NULL;
}

typedef struct RoDevRead {
    void    *Reg;
    uint32_t Size;
    uint32_t Offset;
} RoDevRead;

/* 一个待送作业：在 DELIMIT 与 CMD_SEND 处结成的写表、偏移表、行缓冲表与读区间，
 * 外加这一刻的整份镜像。Mirror 由本结构独占（捕获的 Regs 只记本作业写过的字，
 * 回填要看整份镜像：HAL 整份读回自己的寄存器结构，没写过的字取自镜像）。
 * Job 里的各表在送出时交给捕获，之后置空；Mirror 留到回填与下一次送出之前。 */
typedef struct RoDevJob {
    RoJob        Job;
    uint32_t    *Mirror;
    RoDevRead    Reads[RO_DEV_MAX_READS];
    int          ReadCount;
} RoDevJob;

typedef struct RoDevCtx {
    int          Client;
    uint32_t     Mirror[RO_DEV_REG_WORDS];
    unsigned char Written[RO_DEV_REG_WORDS];
    RoJobOffset  Offsets[RO_DEV_MAX_OFFSETS];
    int          OffsetCount;
    RoJobRcb     Rcbs[RO_DEV_MAX_RCBS];
    int          RcbCount;
    RoDevRead    Reads[RO_DEV_MAX_READS];
    int          ReadCount;
    /* AV1 的 CDF 回填：送出时记下输入表（0x2B4）与输出表（0x2AC）的地址寄存器
     * 取值与缓冲内偏移，回填（POLL）时用。Av1CdfSent 记本作业有没有送出过：
     * 没有送出过的设备不回填，也不写原因。 */
    int          Av1CdfSent;
    int          Av1CdfHave;
    uint32_t     Av1CdfInFd;
    uint32_t     Av1CdfInOff;
    uint32_t     Av1CdfOutFd;
    uint32_t     Av1CdfOutOff;
    /* 编码作业送出时刻的两个快照：0x300 的 pic_qp 与 0x310 的宽高。位图在
     * CMD_SEND 之后就清空，QP 和要到 POLL 时才算，因此在这一刻记下。本作业没写
     * 的寄存器 Have 为 0，POLL 时 0x400C 留 0 并写一行原因。 */
    int          EncPicHave;
    uint32_t     EncPic;
    int          EncRslHave;
    uint32_t     EncRsl;
    /* 这一次送出的作业：DELIMIT 与 CMD_SEND 各结成一份，CmdSend 之后 Sent 为 1，
     * 每调用一次 POLL 按次序回填一份。 */
    RoDevJob     Jobs[RO_DEV_MAX_JOBS];
    int          JobCount;
    int          Sent;
    int          Polled;
} RoDevCtx;

/* ---- 捕获 -------------------------------------------------------------------------------------------------------- */

typedef struct RoCapture {
    RoJob *Jobs;
    int    Count;
    int    Capacity;
    int    Unit;      /* 当前段的单元号：表规格按它取 */
    int    Format;    /* 当前段的格式号 */
} RoCapture;

static RoCapture g_ro_capture;

void ro_capture_reset(int unit, int format)
{
    int i;

    for (i = 0; i < g_ro_capture.Count; i++) {
        RoJob *job = &g_ro_capture.Jobs[i];
        int t;

        free((void *)job->Regs);
        free((void *)job->Offsets);
        free((void *)job->Rcbs);
        for (t = 0; t < job->TableCount; t++)
            free((void *)job->Tables[t].Data);
        free((void *)job->Tables);
    }
    free(g_ro_capture.Jobs);
    g_ro_capture.Jobs = NULL;
    g_ro_capture.Count = 0;
    g_ro_capture.Capacity = 0;
    g_ro_capture.Unit = unit;
    g_ro_capture.Format = format;
}

int ro_capture_count(void)
{
    return g_ro_capture.Count;
}

const RoJob *ro_capture_job(int index)
{
    if (index < 0 || index >= g_ro_capture.Count)
        return NULL;
    return &g_ro_capture.Jobs[index];
}

static RoJob *ro_capture_append(void)
{
    RoJob *job;

    if (g_ro_capture.Count == g_ro_capture.Capacity) {
        int capacity = g_ro_capture.Capacity ? g_ro_capture.Capacity * 2 : 8;
        RoJob *jobs = realloc(g_ro_capture.Jobs, (size_t)capacity * sizeof(*jobs));

        if (!jobs)
            return NULL;
        g_ro_capture.Jobs = jobs;
        g_ro_capture.Capacity = capacity;
    }

    job = &g_ro_capture.Jobs[g_ro_capture.Count];
    memset(job, 0, sizeof(*job));
    g_ro_capture.Count++;
    return job;
}

/* ---- 原因行 ------------------------------------------------------------------------------------------------------ */

static int g_ro_dev_client_reported;
static int g_ro_dev_range_reported;
static int g_ro_dev_read_reported;
static int g_ro_dev_offset_reported;
static int g_ro_dev_rcb_reported;
static int g_ro_dev_status_reported;
static int g_ro_dev_alloc_reported;

static void ro_dev_note(int *flag, const char *fmt, ...)
{
    va_list args;

    if (*flag)
        return;
    *flag = 1;
    fputs("rofake_dev: ", stderr);
    va_start(args, fmt);
    vfprintf(stderr, fmt, args);
    va_end(args);
    fputc('\n', stderr);
}

/* 原因按内容去重：同一原因只写第一次，之后只计数。缺表与 CDF 回填的原因每次
 * 带不同的文件号、偏移与长度，按内容去重才不会把有用的行盖掉。 */
#define RO_DEV_MAX_REASONS 16

static char g_ro_dev_reasons[RO_DEV_MAX_REASONS][192];
static int  g_ro_dev_reason_count;

static void ro_dev_reason_once(const char *fmt, ...)
{
    char why[192];
    va_list args;
    int i;

    va_start(args, fmt);
    vsnprintf(why, sizeof(why), fmt, args);
    va_end(args);

    for (i = 0; i < g_ro_dev_reason_count; i++) {
        if (strcmp(g_ro_dev_reasons[i], why) == 0)
            return;
    }
    if (g_ro_dev_reason_count < RO_DEV_MAX_REASONS) {
        size_t n = strlen(why);

        if (n >= sizeof(g_ro_dev_reasons[0]))
            n = sizeof(g_ro_dev_reasons[0]) - 1;
        memcpy(g_ro_dev_reasons[g_ro_dev_reason_count], why, n);
        g_ro_dev_reasons[g_ro_dev_reason_count][n] = '\0';
        g_ro_dev_reason_count++;
    }
    fputs("rofake_dev: ", stderr);
    fputs(why, stderr);
    fputc('\n', stderr);
}

/* ---- 各命令 ------------------------------------------------------------------------------------------------------ */

static MPP_RET ro_dev_reg_wr(RoDevCtx *p, MppDevRegWrCfg *cfg)
{
    uint32_t first;
    uint32_t count;
    uint32_t i;

    if (!cfg || !cfg->reg || (cfg->offset & 3u) || (cfg->size & 3u)) {
        ro_dev_note(&g_ro_dev_range_reported,
                    "reg-wr: bad offset 0x%X or size %u", cfg ? cfg->offset : 0u,
                    cfg ? cfg->size : 0u);
        return MPP_ERR_VALUE;
    }

    first = cfg->offset / 4u;
    count = cfg->size / 4u;
    for (i = 0; i < count; i++) {
        uint32_t index = first + i;

        if (index >= RO_DEV_REG_WORDS) {
            ro_dev_note(&g_ro_dev_range_reported,
                        "reg-wr: offset 0x%X is beyond the %u byte mirror",
                        cfg->offset + i * 4u, RO_DEV_REG_BYTES);
            return MPP_OK;
        }
        p->Mirror[index] = ((const uint32_t *)cfg->reg)[i];
        p->Written[index] = 1;
    }
    return MPP_OK;
}

static MPP_RET ro_dev_reg_rd(RoDevCtx *p, MppDevRegRdCfg *cfg)
{
    if (!cfg || !cfg->reg || (cfg->offset & 3u) || (cfg->size & 3u)) {
        ro_dev_note(&g_ro_dev_read_reported, "reg-rd: bad offset 0x%X or size %u",
                    cfg ? cfg->offset : 0u, cfg ? cfg->size : 0u);
        return MPP_ERR_VALUE;
    }

    if (p->ReadCount >= RO_DEV_MAX_READS) {
        ro_dev_note(&g_ro_dev_read_reported, "reg-rd: more than %d read ranges in one job",
                    RO_DEV_MAX_READS);
        return MPP_NOK;
    }

    p->Reads[p->ReadCount].Reg = cfg->reg;
    p->Reads[p->ReadCount].Size = cfg->size;
    p->Reads[p->ReadCount].Offset = cfg->offset;
    p->ReadCount++;
    return MPP_OK;
}

/* REG_OFFSET 与 REG_OFFS 共用：同一条寄存器号再给一次时覆盖旧值，不另记一条，
 * 与 mpp_service.c 的 mpp_service_reg_offset 相同。 */
static MPP_RET ro_dev_add_offset(RoDevCtx *p, uint32_t reg_idx, uint32_t offset)
{
    int i;

    if (!offset)
        return MPP_OK;

    for (i = 0; i < p->OffsetCount; i++) {
        if (p->Offsets[i].RegIdx == reg_idx) {
            p->Offsets[i].Offset = offset;
            return MPP_OK;
        }
    }

    if (p->OffsetCount >= RO_DEV_MAX_OFFSETS) {
        ro_dev_note(&g_ro_dev_offset_reported, "reg-offset: more than %d entries in one job",
                    RO_DEV_MAX_OFFSETS);
        return MPP_NOK;
    }

    p->Offsets[p->OffsetCount].RegIdx = reg_idx;
    p->Offsets[p->OffsetCount].Offset = offset;
    p->OffsetCount++;
    return MPP_OK;
}

static MPP_RET ro_dev_reg_offset(RoDevCtx *p, MppDevRegOffsetCfg *cfg)
{
    if (!cfg) {
        ro_dev_note(&g_ro_dev_offset_reported, "reg-offset: no config");
        return MPP_ERR_NULL_PTR;
    }

    return ro_dev_add_offset(p, cfg->reg_idx, cfg->offset);
}

static MPP_RET ro_dev_reg_offs(RoDevCtx *p, MppDevRegOffCfgs *cfgs)
{
    int i;

    if (!cfgs) {
        ro_dev_note(&g_ro_dev_offset_reported, "reg-offs: no config");
        return MPP_ERR_NULL_PTR;
    }

    for (i = 0; i < cfgs->count; i++) {
        MPP_RET ret = ro_dev_add_offset(p, cfgs->cfgs[i].reg_idx, cfgs->cfgs[i].offset);

        if (ret)
            return ret;
    }
    return MPP_OK;
}

static MPP_RET ro_dev_rcb_info(RoDevCtx *p, MppDevRcbInfoCfg *cfg)
{
    if (!cfg) {
        ro_dev_note(&g_ro_dev_rcb_reported, "rcb-info: no config");
        return MPP_ERR_NULL_PTR;
    }

    if (p->RcbCount >= RO_DEV_MAX_RCBS) {
        ro_dev_note(&g_ro_dev_rcb_reported, "rcb-info: more than %d entries in one job",
                    RO_DEV_MAX_RCBS);
        return MPP_NOK;
    }

    p->Rcbs[p->RcbCount].RegIdx = cfg->reg_idx;
    p->Rcbs[p->RcbCount].Size = cfg->size;
    p->RcbCount++;
    return MPP_OK;
}

/* 本作业写过的某个字；没写过时返回 0。 */
static int ro_dev_reg_value(const RoDevCtx *p, uint32_t offset, uint32_t *value)
{
    uint32_t index = offset / 4u;

    if ((offset & 3u) || index >= RO_DEV_REG_WORDS || !p->Written[index])
        return 0;
    *value = p->Mirror[index];
    return 1;
}

/* 本作业记下的某个寄存器的缓冲内偏移；没记下时为 0。 */
static uint32_t ro_dev_buf_offset(const RoDevCtx *p, uint32_t offset)
{
    uint32_t reg_idx = offset / 4u;
    int i;

    for (i = 0; i < p->OffsetCount; i++) {
        if (p->Offsets[i].RegIdx == reg_idx)
            return p->Offsets[i].Offset;
    }
    return 0;
}

/* 按表规格取表：规格按当前段的单元与格式取，不按客户端取。
 *
 * 对每一项：寄存器本作业写过且非 0 时，以寄存器值为文件号在假分配器的表里查到
 * 内存与大小，加上本作业记下的缓冲内偏移（寄存器号 = 字节偏移 / 4，没有记下为
 * 0），拷出规格长度的字节。文件号查不到、或"偏移 + 长度"超出缓冲大小时，这张
 * 表记缺并记原因（文件号、偏移、长度、缓冲大小）。
 *
 * 寄存器没写过或写的是 0 的项不记表也不记缺：那一帧没有这张表，硬件不读它。
 * 返回 0 = 成功；-1 = 内存不够。 */
static int ro_dev_take_tables(RoDevCtx *p, RoJob *job)
{
    RoJobTable *tables;
    int capacity = 0;
    int count = 0;
    int i;

    for (i = 0; i < RO_TABLE_SPEC_COUNT; i++) {
        if (k_ro_table_specs[i].Unit == g_ro_capture.Unit &&
            k_ro_table_specs[i].Format == g_ro_capture.Format)
            capacity++;
    }
    if (!capacity)
        return 0;

    tables = calloc((size_t)capacity, sizeof(*tables));
    if (!tables) {
        ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for %d tables", capacity);
        return -1;
    }

    for (i = 0; i < RO_TABLE_SPEC_COUNT; i++) {
        const RoTableSpec *spec = &k_ro_table_specs[i];
        RoJobTable *tab;
        uint32_t value = 0;
        uint32_t offset;
        size_t size = 0;
        void *ptr;

        if (spec->Unit != g_ro_capture.Unit || spec->Format != g_ro_capture.Format)
            continue;

        /* 这一帧没有这张表：不记表也不记缺。 */
        if (!ro_dev_reg_value(p, spec->RegOffset, &value) || !value)
            continue;

        tab = &tables[count++];
        tab->Name = spec->Name;
        tab->RegOffset = spec->RegOffset;
        tab->Length = spec->Length;
        tab->Fd = (int)value;
        offset = ro_dev_buf_offset(p, spec->RegOffset);
        tab->Offset = offset;

        ptr = rofake_fd_ptr(tab->Fd, &size);
        if (!ptr) {
            tab->Missing = 1;
            snprintf(tab->Why, sizeof(tab->Why),
                     "fd %d is not in the fake allocator", tab->Fd);
            ro_dev_reason_once("table %s: %s", spec->Name, tab->Why);
            continue;
        }
        if ((uint64_t)offset + spec->Length > (uint64_t)size) {
            tab->Missing = 1;
            snprintf(tab->Why, sizeof(tab->Why),
                     "fd %d: offset 0x%X + %u bytes ends at %llu, past the %llu-byte buffer",
                     tab->Fd, (unsigned)offset, (unsigned)spec->Length,
                     (unsigned long long)((uint64_t)offset + spec->Length),
                     (unsigned long long)size);
            ro_dev_reason_once("table %s: %s", spec->Name, tab->Why);
            continue;
        }

        tab->Data = malloc(spec->Length);
        if (!tab->Data) {
            ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for the %s table",
                        spec->Name);
            free(tables);
            return -1;
        }
        memcpy((void *)tab->Data, (const uint8_t *)ptr + offset, spec->Length);
    }

    job->Tables = tables;
    job->TableCount = count;
    return 0;
}

/* AV1 的 CDF 回填：把输入表（0x2B4，规格长度）原样拷进输出表（0x2AC）。
 *
 * 理由见 docs/video/testing/reg-oracle/design.md 的"设备替身与捕获"：电脑上没有硬件，硬件不解码时不会更新
 * CDF，MPP 的解析器从输出表读回 CDF 存进参考槽（av1d_parser_update）；不拷时
 * 那个输出表全是 0，帧间帧的 CDF 两边必然不同。回填只改输出表的内容，不改任何
 * 寄存器。 */
static void ro_dev_av1_cdf_copy(RoDevCtx *p)
{
    const RoTableSpec *spec = NULL;
    size_t in_size = 0;
    size_t out_size = 0;
    void *in_ptr;
    void *out_ptr;
    int i;

    /* 本作业没有送出过：没有可回填的表，也不写原因。 */
    if (!p->Av1CdfSent)
        return;

    for (i = 0; i < RO_TABLE_SPEC_COUNT; i++) {
        if (k_ro_table_specs[i].Unit == RO_TBL_UNIT_VDPU981 &&
            k_ro_table_specs[i].Format == RO_TBL_FMT_AV1 &&
            k_ro_table_specs[i].RegOffset == 0x2B4u) {
            spec = &k_ro_table_specs[i];
            break;
        }
    }
    if (!spec)
        return;

    if (!p->Av1CdfHave) {
        ro_dev_reason_once("AV1 CDF: the input table 0x2B4 or the output table 0x2AC was not written");
        return;
    }

    in_ptr = rofake_fd_ptr((int)p->Av1CdfInFd, &in_size);
    out_ptr = rofake_fd_ptr((int)p->Av1CdfOutFd, &out_size);
    if (!in_ptr || !out_ptr) {
        ro_dev_reason_once("AV1 CDF: fd %u or fd %u is not in the fake allocator",
                           (unsigned)p->Av1CdfInFd, (unsigned)p->Av1CdfOutFd);
        return;
    }
    if ((uint64_t)p->Av1CdfInOff + spec->Length > (uint64_t)in_size) {
        ro_dev_reason_once("AV1 CDF: the input fd %u holds %llu bytes, offset 0x%X + %u bytes "
                           "is past it",
                           (unsigned)p->Av1CdfInFd, (unsigned long long)in_size,
                           (unsigned)p->Av1CdfInOff, (unsigned)spec->Length);
        return;
    }
    if ((uint64_t)p->Av1CdfOutOff + spec->Length > (uint64_t)out_size) {
        ro_dev_reason_once("AV1 CDF: the output fd %u holds %llu bytes, offset 0x%X + %u bytes "
                           "is past it",
                           (unsigned)p->Av1CdfOutFd, (unsigned long long)out_size,
                           (unsigned)p->Av1CdfOutOff, (unsigned)spec->Length);
        return;
    }
    if (in_ptr == out_ptr && p->Av1CdfInOff == p->Av1CdfOutOff)
        return;

    memcpy((uint8_t *)out_ptr + p->Av1CdfOutOff,
           (const uint8_t *)in_ptr + p->Av1CdfInOff, spec->Length);
}

/* 释放一个待送作业占的内存：镜像、还没交给捕获的各表与读区间。 */
static void ro_dev_free_job(RoDevJob *job)
{
    int t;

    free(job->Mirror);
    free((void *)job->Job.Regs);
    free((void *)job->Job.Offsets);
    free((void *)job->Job.Rcbs);
    for (t = 0; t < job->Job.TableCount; t++)
        free((void *)job->Job.Tables[t].Data);
    free((void *)job->Job.Tables);
    memset(job, 0, sizeof(*job));
}

/* 丢掉这一次送出里结成的全部作业，连同它们刻下的镜像。MPP 在送出之后先等结果再
 * 送下一帧，调用方没轮询就写下一份寄存器时丢弃，不写原因：这不是拒绝，捕获里已经
 * 有的记录也不受影响。 */
static void ro_dev_jobs_reset(RoDevCtx *p)
{
    int i;

    for (i = 0; i < RO_DEV_MAX_JOBS; i++)
        ro_dev_free_job(&p->Jobs[i]);
    p->JobCount = 0;
    p->Sent = 0;
    p->Polled = 0;
}

/* 把本作业结成一个待送作业：按位图取写过的字（附各字的缓冲大小）、偏移表、行缓冲
 * 表与读区间各一份快照，按表规格取表，并刻下这一刻的整份镜像供回填用。结成之后
 * 位图、两张小表与读区间清空，其后的写属于下一份。
 *
 * 上限取 RO_DEV_MAX_JOBS：越过时写一行原因（客户端、个数、上限）并返回失败。 */
static MPP_RET ro_dev_close_job(RoDevCtx *p)
{
    RoDevJob *job;
    RoJob *rec;
    int count = 0;
    int i;
    int n = 0;

    /* 上一次送出的作业还没有全部轮询就结成新作业：丢掉它们。 */
    if (p->Sent)
        ro_dev_jobs_reset(p);

    if (p->JobCount >= RO_DEV_MAX_JOBS) {
        ro_dev_reason_once("client %d: job %d in one send exceeds the limit of %d", p->Client,
                           p->JobCount + 1, RO_DEV_MAX_JOBS);
        return MPP_NOK;
    }

    job = &p->Jobs[p->JobCount];
    rec = &job->Job;

    job->Mirror = malloc(RO_DEV_REG_BYTES);
    if (!job->Mirror) {
        ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for the %u byte mirror",
                    (unsigned)RO_DEV_REG_BYTES);
        return MPP_NOK;
    }
    memcpy(job->Mirror, p->Mirror, RO_DEV_REG_BYTES);
    job->ReadCount = p->ReadCount;
    memcpy(job->Reads, p->Reads, sizeof(job->Reads));

    for (i = 0; i < RO_DEV_REG_WORDS; i++) {
        if (p->Written[i])
            count++;
    }

    rec->Client = p->Client;
    rec->RegCount = count;
    if (count) {
        RoJobReg *regs = calloc((size_t)count, sizeof(*regs));

        if (!regs) {
            ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for %d registers", count);
            ro_dev_free_job(job);
            return MPP_NOK;
        }
        for (i = 0; i < RO_DEV_REG_WORDS; i++) {
            uint32_t value;

            if (!p->Written[i])
                continue;
            value = p->Mirror[i];
            regs[n].Offset = (uint32_t)i * 4u;
            regs[n].Value = value;
            /* 地址寄存器写的是假分配器给的 fd；缓冲在作业结束后释放，
             * 所以大小要在这一刻查，打印时查不到。 */
            regs[n].Size = (uint64_t)rofake_fd_size((int)value);
            n++;
        }
        rec->Regs = regs;
    }

    rec->OffsetCount = p->OffsetCount;
    if (p->OffsetCount) {
        RoJobOffset *offsets = calloc((size_t)p->OffsetCount, sizeof(*offsets));

        if (!offsets) {
            ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for %d offsets",
                        p->OffsetCount);
            ro_dev_free_job(job);
            return MPP_NOK;
        }
        memcpy(offsets, p->Offsets, (size_t)p->OffsetCount * sizeof(*offsets));
        rec->Offsets = offsets;
    }

    rec->RcbCount = p->RcbCount;
    if (p->RcbCount) {
        RoJobRcb *rcbs = calloc((size_t)p->RcbCount, sizeof(*rcbs));

        if (!rcbs) {
            ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: no memory for %d rcb entries",
                        p->RcbCount);
            ro_dev_free_job(job);
            return MPP_NOK;
        }
        memcpy(rcbs, p->Rcbs, (size_t)p->RcbCount * sizeof(*rcbs));
        rec->Rcbs = rcbs;
    }

    /* 表在作业送出的时刻才完整：按当前段的单元与格式取规格，把表从 MPP 的缓冲
     * 里拷出来存进这个作业。 */
    if (ro_dev_take_tables(p, rec)) {
        ro_dev_free_job(job);
        return MPP_NOK;
    }

    /* 位图、两张小表与读区间只属于本作业：结成之后清空，下一次写从零记。 */
    memset(p->Written, 0, sizeof(p->Written));
    p->OffsetCount = 0;
    p->RcbCount = 0;
    p->ReadCount = 0;
    p->JobCount++;
    return MPP_OK;
}

/* 把这一次结成的各份按结成的次序各记一条捕获。各份的写表、偏移表与行缓冲表交给
 * 捕获，本结构里的指针置空；镜像与读区间留到回填。 */
static MPP_RET ro_dev_capture_flush(RoDevCtx *p)
{
    int i;

    for (i = 0; i < p->JobCount; i++) {
        RoJob *rec = ro_capture_append();

        if (!rec) {
            ro_dev_note(&g_ro_dev_alloc_reported, "cmd-send: the capture table could not grow");
            return MPP_NOK;
        }
        *rec = p->Jobs[i].Job;
        memset(&p->Jobs[i].Job, 0, sizeof(p->Jobs[i].Job));
    }
    return MPP_OK;
}

static MPP_RET ro_dev_cmd_send(RoDevCtx *p)
{
    /* 编码的 QP 和要到 POLL 时才算，而位图在结成作业之后清空：本作业写过的 0x300
     * 与 0x310 在这一刻记下。没写的清成 0，POLL 时按"缺"处理。 */
    if (p->Client == VPU_CLIENT_RKVENC) {
        p->EncPicHave = ro_dev_reg_value(p, RO_DEV_ENC_PIC_OFF, &p->EncPic);
        p->EncRslHave = ro_dev_reg_value(p, RO_DEV_ENC_RSL_OFF, &p->EncRsl);
        if (!p->EncPicHave)
            p->EncPic = 0u;
        if (!p->EncRslHave)
            p->EncRsl = 0u;
    }

    /* AV1 的 CDF 回填在 POLL 时做：先记下两个地址寄存器的取值与缓冲内偏移。 */
    if (p->Client == VPU_CLIENT_AV1DEC) {
        uint32_t in_value = 0;
        uint32_t out_value = 0;

        p->Av1CdfSent = 1;
        p->Av1CdfHave = ro_dev_reg_value(p, 0x2B4u, &in_value) &&
                        ro_dev_reg_value(p, 0x2ACu, &out_value);
        p->Av1CdfInFd = in_value;
        p->Av1CdfOutFd = out_value;
        p->Av1CdfInOff = ro_dev_buf_offset(p, 0x2B4u);
        p->Av1CdfOutOff = ro_dev_buf_offset(p, 0x2ACu);
    }

    /* 最后一份也结掉，再把这一次的各份记进捕获。之后 POLL 按同一次序回填。 */
    if (ro_dev_close_job(p))
        return MPP_NOK;
    if (ro_dev_capture_flush(p))
        return MPP_NOK;
    p->Sent = 1;
    p->Polled = 0;
    return MPP_OK;
}

/* 回填表一项的取值。QP 和按本作业送出的两个寄存器现算，粒度取 0x300 的
 * enc_stnd：为 0 时是 H.264 的宏块（两个尺寸以 8 像素为单位，16 像素一个宏块），
 * 为 1 时是 HEVC 的 8×8 块；QP 取 pic_qp。固定 QP、不开 AQ 时每个块的 QP 都是设定
 * 值，这个乘积就是硬件的真实结果：开发板实测 base_176x144 两帧的平均 QP 都是
 * 30.00；hevc_176x144 十帧按 CTU 数 × 64 作除数时是 17.88，即 26 × 396 / 576，
 * 按 396 作除数就是设定的 26。
 *
 * 两个寄存器有一个没写时留 0 并写一行原因（客户端、缺的偏移），之后同一条
 * 原因只计数：QP 和没有可推算的真值，造一个数会让 MPP 的码率控制收到假的平均
 * QP。 */
static uint32_t ro_dev_fill_value(const RoDevCtx *p, const uint32_t *mirror,
                                 const RoDevFill *fill)
{
    uint32_t wd8;
    uint32_t hd8;
    uint32_t mbs;
    uint32_t qp;
    uint32_t value;

    switch (fill->Kind) {
    case RO_DEV_FILL_BSLEN:
        return g_ro_enc_bs_len;
    case RO_DEV_FILL_STAT:
        return g_ro_enc_stat;
    case RO_DEV_FILL_JPEGE_BSLEN:
        return g_ro_enc_bs_len * 8u;
    case RO_DEV_FILL_JPEGE_INT:
        value = mirror[RO_DEV_JPEGE_INT_OFF / 4u] & ~0x7Fu;
        value |= 0x1u;
        if (mirror[RO_DEV_JPEGE_PART_OFF / 4u] & 0x01000000u)
            value |= 0x4u;   /* 这一份不是末段：片完成 */
        else
            value |= 0x2u;   /* 末段：帧完成 */
        return value;
    case RO_DEV_FILL_QP_SUM:
        if (!p->EncPicHave || !p->EncRslHave) {
            if (!p->EncPicHave && !p->EncRslHave)
                ro_dev_reason_once("client %d: QP sum (0x400C) left 0: registers 0x%X and 0x%X "
                                   "were not written by this job",
                                   p->Client, (unsigned)RO_DEV_ENC_PIC_OFF,
                                   (unsigned)RO_DEV_ENC_RSL_OFF);
            else
                ro_dev_reason_once("client %d: QP sum (0x400C) left 0: register 0x%X was not "
                                   "written by this job",
                                   p->Client,
                                   (unsigned)(p->EncPicHave ? RO_DEV_ENC_RSL_OFF :
                                                              RO_DEV_ENC_PIC_OFF));
            return 0u;
        }
        wd8 = p->EncRsl & 0x7FFu;
        hd8 = (p->EncRsl >> 16) & 0x7FFu;
        qp = (p->EncPic >> 8) & 0x3Fu;
        if (p->EncPic & 1u)
            return ((wd8 + 1u) * (hd8 + 1u)) * qp + g_ro_enc_qp_sum_bias;
        mbs = ((wd8 + 1u) / 2u) * ((hd8 + 1u) / 2u);
        return mbs * qp + g_ro_enc_qp_sum_bias;
    default:
        return fill->Value;
    }
}

/* 用一份镜像回填一段读区间，再按回填表写表里的各偏移。mirror 是该作业结成时刻的
 * 镜像（还没结成作业时用当前镜像）：AV1 的 HAL 从偏移 0 读回整份寄存器结构，只写
 * 状态字会把其余读回清成 0，改变 HAL 之后的行为。表外的字保持镜像值：硬件不写的
 * 字是 0，写过的是本作业的值。 */
static void ro_dev_fill_read(const uint32_t *mirror, RoDevRead *rd, const RoDevClient *cli,
                             const RoDevCtx *p)
{
    uint32_t *dst = (uint32_t *)rd->Reg;
    uint32_t first = rd->Offset / 4u;
    uint32_t words = rd->Size / 4u;
    uint32_t i;

    for (i = 0; i < words; i++) {
        uint32_t index = first + i;

        dst[i] = (index < RO_DEV_REG_WORDS) ? mirror[index] : 0u;
    }

    for (i = 0; i < (uint32_t)cli->FillCount; i++) {
        const RoDevFill *fill = &cli->Fill[i];

        if (fill->Offset < rd->Offset || fill->Offset + 4u > rd->Offset + rd->Size)
            continue;
        dst[(fill->Offset - rd->Offset) / 4u] = ro_dev_fill_value(p, mirror, fill);
    }
}

static MPP_RET ro_dev_cmd_poll(RoDevCtx *p)
{
    const RoDevClient *cli = ro_dev_client(p->Client);
    int i;

    if (!cli) {
        ro_dev_note(&g_ro_dev_status_reported,
                    "cmd-poll: no completion status for client %d on this host", p->Client);
        p->ReadCount = 0;
        return MPP_NOK;
    }

    /* 送出过的作业按同一次序每调用一次回填一份，回填用该作业结成时刻的镜像：
     * 四段写的是同一组偏移，当前镜像里只剩最后一段的值。份数用完还调用时返回失败。 */
    if (p->Sent) {
        if (p->Polled < p->JobCount) {
            RoDevJob *job = &p->Jobs[p->Polled];

            for (i = 0; i < job->ReadCount; i++)
                ro_dev_fill_read(job->Mirror, &job->Reads[i], cli, p);
            p->Polled++;
        } else if (!p->ReadCount) {
            ro_dev_reason_once("client %d: %d job(s) were sent, poll %d has no job left",
                               p->Client, p->JobCount, p->Polled + 1);
            return MPP_NOK;
        }
    }

    /* 还没结成作业的读区间：按当前镜像回填。MPP 的 HAL 都是送出之后才轮询，这一段
     * 只在"先登记读区间再轮询"的用法里用到。 */
    for (i = 0; i < p->ReadCount; i++)
        ro_dev_fill_read(p->Mirror, &p->Reads[i], cli, p);
    p->ReadCount = 0;

    /* AV1 的 CDF 回填在读区间与状态字之后：输出表的内容要赶在 HAL 把输出表交给
     * 解析器之前改好。 */
    if (p->Client == VPU_CLIENT_AV1DEC)
        ro_dev_av1_cdf_copy(p);

    return MPP_OK;
}

/* ---- mpp_device.h 的接口 ----------------------------------------------------------------------------------------- */

MPP_RET mpp_dev_init(MppDev *ctx, MppClientType type)
{
    RoDevCtx *p;

    if (!ctx) {
        ro_dev_note(&g_ro_dev_client_reported, "dev-init: no output pointer");
        return MPP_ERR_NULL_PTR;
    }
    *ctx = NULL;

    /* 第一道门槛与 MPP 自己的 mpp_dev_init 相同：客户端的位要在能力掩码里。 */
    if (!(mpp_get_vcodec_type() & (1u << (unsigned int)type))) {
        /* 原因按内容去重，由自测核对原因里的客户端号：同一客户端被拒多次时只
         * 写第一次，不同客户端各写一行。 */
        ro_dev_reason_once("dev-init: client %d is not in the vcodec mask 0x%08X",
                           (int)type, (unsigned int)mpp_get_vcodec_type());
        return MPP_ERR_VALUE;
    }

    /* 本程序接六个客户端：VDPU381（H.264、HEVC、VP9）、VDPU981（AV1）、VDPU121
     * （MPEG-1/2、MPEG-4、VP8）、rkjpegd（JPEG 解码）、RKVENC（VEPU580 的 H.264
     * 与 HEVC）与 VEPU121（JPEG 编码）；其余客户端写一行原因后返回失败。 */
    if (!ro_dev_client((int)type)) {
        ro_dev_reason_once("dev-init: no device backend for client %d on this host",
                           (int)type);
        return MPP_NOK;
    }

    p = calloc(1, sizeof(*p));
    if (!p) {
        ro_dev_note(&g_ro_dev_alloc_reported, "dev-init: no memory for the device context");
        return MPP_ERR_MALLOC;
    }
    p->Client = (int)type;
    *ctx = p;
    return MPP_OK;
}

MPP_RET mpp_dev_deinit(MppDev ctx)
{
    RoDevCtx *p = (RoDevCtx *)ctx;

    if (!p) {
        ro_dev_note(&g_ro_dev_client_reported, "dev-deinit: no device context");
        return MPP_ERR_NULL_PTR;
    }

    /* 还没轮询的作业占着镜像与读区间，一并释放。 */
    ro_dev_jobs_reset(p);
    free(p);
    return MPP_OK;
}

MPP_RET mpp_dev_ioctl(MppDev ctx, RK_S32 cmd, void *param)
{
    RoDevCtx *p = (RoDevCtx *)ctx;

    if (!p) {
        ro_dev_note(&g_ro_dev_client_reported, "dev-ioctl: command %d got no device context",
                    (int)cmd);
        return MPP_ERR_NULL_PTR;
    }

    switch (cmd) {
    case MPP_DEV_REG_WR:
        return ro_dev_reg_wr(p, (MppDevRegWrCfg *)param);
    case MPP_DEV_REG_RD:
        return ro_dev_reg_rd(p, (MppDevRegRdCfg *)param);
    case MPP_DEV_REG_OFFSET:
        return ro_dev_reg_offset(p, (MppDevRegOffsetCfg *)param);
    case MPP_DEV_REG_OFFS:
        return ro_dev_reg_offs(p, (MppDevRegOffCfgs *)param);
    case MPP_DEV_RCB_INFO:
        return ro_dev_rcb_info(p, (MppDevRcbInfoCfg *)param);
    case MPP_DEV_CMD_SEND:
        return ro_dev_cmd_send(p);
    case MPP_DEV_CMD_POLL:
        return ro_dev_cmd_poll(p);
    case MPP_DEV_DELIMIT:
        /* 作业边界：把此前写过的字、偏移表与读区间结成本次送出的一份，其后的写属于
         * 下一份。MPP 的设备层在这一条命令处把偏移表结进当前这一份寄存器
         * （mpp_service_delimit），内核按这个边界起作业。 */
        return ro_dev_close_job(p);
    case MPP_DEV_BATCH_ON:
    case MPP_DEV_BATCH_OFF:
    case MPP_DEV_SET_CB_CTX:
    case MPP_DEV_SET_INFO:
    case MPP_DEV_SET_ERR_REF_HACK:
    case MPP_DEV_SET_FLAG:
    case MPP_DEV_LOCK_MAP:
    case MPP_DEV_UNLOCK_MAP:
    case MPP_DEV_ATTACH_FD:
    case MPP_DEV_DETACH_FD:
        /* 批处理、回调、信息与缓冲映射在电脑上没有要做的事：捕获在结成作业时
         * 取快照，这些命令不改变写表。ATTACH_FD 的 iova 与 mpp_service 一样取
         * 缓冲的 fd（假分配器给的就是它）。 */
        if (cmd == MPP_DEV_ATTACH_FD && param) {
            MppDevBufMapNode *node = (MppDevBufMapNode *)param;

            node->iova = (RK_U32)node->buf_fd;
        }
        return MPP_OK;
    default:
        ro_dev_note(&g_ro_dev_client_reported, "dev-ioctl: command %d is not defined", (int)cmd);
        return MPP_OK;
    }
}

MPP_RET mpp_dev_set_reg_offset(MppDev dev, RK_S32 index, RK_U32 offset)
{
    MppDevRegOffsetCfg cfg;

    cfg.reg_idx = (RK_U32)index;
    cfg.offset = offset;

    return mpp_dev_ioctl(dev, MPP_DEV_REG_OFFSET, &cfg);
}

MPP_RET mpp_dev_multi_offset_init(MppDevRegOffCfgs **cfgs, RK_S32 size)
{
    RK_S32 cfg_size = (RK_S32)(sizeof(MppDevRegOffCfgs) + (size_t)size * sizeof(MppDevRegOffsetCfg));
    MppDevRegOffCfgs *p;

    if (!cfgs || size <= 0) {
        ro_dev_note(&g_ro_dev_offset_reported,
                    "multi-offset-init: bad output pointer or size %d", (int)size);
        return MPP_NOK;
    }

    p = (MppDevRegOffCfgs *)calloc(1, (size_t)cfg_size);
    if (p)
        p->size = size;
    *cfgs = p;
    return p ? MPP_OK : MPP_NOK;
}

MPP_RET mpp_dev_multi_offset_deinit(MppDevRegOffCfgs *cfgs)
{
    free(cfgs);
    return MPP_OK;
}

MPP_RET mpp_dev_multi_offset_reset(MppDevRegOffCfgs *cfgs)
{
    if (cfgs) {
        memset(cfgs->cfgs, 0, (size_t)cfgs->count * sizeof(cfgs->cfgs[0]));
        cfgs->count = 0;
    }
    return MPP_OK;
}

MPP_RET mpp_dev_multi_offset_update(MppDevRegOffCfgs *cfgs, RK_S32 index, RK_U32 offset)
{
    MppDevRegOffsetCfg *cfg;
    RK_S32 i;

    if (!cfgs) {
        ro_dev_note(&g_ro_dev_offset_reported, "multi-offset-update: no config table");
        return MPP_NOK;
    }

    if (cfgs->count >= cfgs->size) {
        ro_dev_note(&g_ro_dev_offset_reported,
                    "multi-offset-update: the %d entry table is full", (int)cfgs->size);
        return MPP_NOK;
    }

    cfg = cfgs->cfgs;
    for (i = 0; i < cfgs->count; i++, cfg++) {
        if (cfg->reg_idx == (RK_U32)index) {
            cfg->offset = offset;
            return MPP_OK;
        }
    }

    cfg->reg_idx = (RK_U32)index;
    cfg->offset = offset;
    cfgs->count++;
    return MPP_OK;
}

/* ---- 自测 -------------------------------------------------------------------------------------------------------- */

/* 编码作业回填的两个核对取值：码流长度（0x4000）与状态段里的统计量。只供
 * -mpp-dump -enc 的核对开关用，正式运行不调：它们的用途是证明这两个取值不进
 * 写表、以及找出随统计量变的寄存器。 */
void ro_dev_enc_fill_override(uint32_t bs_len, uint32_t stat)
{
    g_ro_enc_bs_len = bs_len;
    g_ro_enc_stat = stat;
}

/* 编码作业回填的 QP 和（0x400C）的偏差：回填时加上这个数，缺省 0。只供
 * -mpp-dump -enc 的核对开关用，正式运行不调：开了 ROI 以后硬件的 QP 和是各块
 * 调整后 QP 的和，而设备替身按"块数 × 帧 QP"算（硬件的真值只进 MPP 的码率统计，
 * 不进写表）；加上一个偏差，后一帧的写表若随前一帧的 QP 和变就能看出来。 */
void ro_dev_enc_qpsum_bias(uint32_t bias)
{
    g_ro_enc_qp_sum_bias = bias;
}

/* 单测用的真实字节。
 *
 * HEVC 的 SPS/PPS 表：取自解码探针的数据头
 * src/rockchip/vcodec/vcodec_hevc_vectors_data.h 的 k_dump_hevc_main_320x240_spspps
 * 第 0 帧。一格 112 字节，64 格内容相同，整块 7,168 字节的 CRC32 是 0x11A71F1B，
 * 与解码探针 -dump 的 priv 行相同。
 *
 * AV1 的 CDF 输入表：取自 src/rockchip/vcodec/vcodec_av1_vectors_data.h 的
 * k_dump_av1_1_b8_01_size_66x66_cdf_in 第 0 帧的前 64 字节，其余为 0；整块
 * 12,288 字节的 CRC32 是 0xEEA08FC8，全 0 的 12,288 字节是 0x8A258AEC。 */
static const uint8_t k_ro_test_spspps_cell[112] = {
    0x00,0x01,0x05,0x00,0x04,0x20,0x22,0xA7,0x37,0x03,0x00,0x04,0x00,0x00,0x02,0xFF,
    0x00,0x00,0x00,0x8C,0x00,0xB8,0x00,0x00,0x01,0x40,0x00,0x00,0xFC,0xFF,0xFF,0xFF,
    0x09,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x07,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
    0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0xC0,0xFF,0xFF,0xFF,0xFF,
};

static const uint8_t k_ro_test_cdf_head[64] = {
    0x44,0x35,0x5A,0x1C,0x48,0x09,0x98,0x49,0x71,0x32,0x84,0x10,0x16,0x4F,0x81,0x23,
    0x2B,0x10,0x58,0x59,0xA1,0x36,0x03,0x1B,0xCE,0x52,0x29,0x3E,0x3B,0x5B,0xCB,0x27,
    0x13,0x43,0x3F,0x2E,0x05,0x20,0xAE,0x17,0xF0,0x13,0x6B,0x0F,0x5F,0x0C,0x95,0x08,
    0x62,0x03,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,
};

/* 单测用的缓冲大小与偏移：HEVC 的 SPS/PPS 在信息缓冲的 0x7000 起，7,168 字节；
 * 缓冲取 36,864 字节，因此 0x7000 起的 12,416 字节（H.264 的长度）会越过缓冲
 * 末尾。 */
#define RO_TEST_BUF_SIZE  36864u
#define RO_TEST_BUF_OFF   0x7000u
#define RO_TEST_HEVC_LEN  7168u
#define RO_TEST_H264_LEN  12416u
#define RO_TEST_AV1_LEN   12288u

/* 写一个字（寄存器偏移与取值）。 */
static void ro_dev_write_word(MppDev dev, uint32_t offset, uint32_t value)
{
    MppDevRegWrCfg wr;

    wr.reg = &value;
    wr.size = sizeof(value);
    wr.offset = offset;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_WR, &wr);
}

/* 跑一次取表：设置捕获的单元与格式、记下地址寄存器的缓冲内偏移、写 0x284 并
 * 送出一个作业。返回这个作业。 */
static const RoJob *ro_dev_table_run(MppDev dev, int unit, int format, uint32_t table_offset,
                                     uint32_t reg_value)
{
    ro_capture_reset(unit, format);
    (void)mpp_dev_set_reg_offset(dev, 161u, table_offset);
    ro_dev_write_word(dev, 0x284u, reg_value);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_SEND, NULL);
    return ro_capture_job(0);
}

/* 编码客户端跑一次读回：先写 0x300 与 0x310，登记两段读（0x02C 的 4 字节与状态段
 * 头 16 个字），送出并取回。sta 收到 0x02C 的字，hdr 收到 0x4000 起的 16 个字，
 * 其中 hdr[3] 是 QP 和。 */
static void ro_dev_enc_read_back(MppDev dev, int format, uint32_t pic, uint32_t rsl,
                                 uint32_t *sta, uint32_t *hdr)
{
    MppDevRegRdCfg rd;
    int i;

    ro_capture_reset(3, format);
    ro_dev_write_word(dev, RO_DEV_ENC_PIC_OFF, pic);
    ro_dev_write_word(dev, RO_DEV_ENC_RSL_OFF, rsl);
    *sta = 0u;
    for (i = 0; i < 16; i++)
        hdr[i] = 0xFFFFFFFFu;
    rd.reg = sta;
    rd.size = sizeof(*sta);
    rd.offset = RO_DEV_ENC_STA_OFF;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_RD, &rd);
    rd.reg = hdr;
    rd.size = 16u * sizeof(*hdr);
    rd.offset = RO_DEV_ENC_BSLEN_OFF;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_RD, &rd);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_SEND, NULL);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_POLL, NULL);
}

/* 捕获里某个作业写过的某个字；没写过时返回 0。 */
static int ro_dev_job_reg(const RoJob *job, uint32_t offset, uint32_t *value)
{
    int i;

    for (i = 0; i < job->RegCount; i++) {
        if (job->Regs[i].Offset == offset) {
            *value = job->Regs[i].Value;
            return 1;
        }
    }
    return 0;
}

/* 一张表是不是"缺"，且原因串里有这几段文字。 */
static int ro_dev_why_has(const RoJobTable *tab, const char *const *parts, int count)
{
    int i;

    if (!tab || !tab->Missing || !tab->Why[0])
        return 0;
    for (i = 0; i < count; i++) {
        if (strstr(tab->Why, parts[i]) == NULL)
            return 0;
    }
    return 1;
}

/* 原因登记里有没有含这段文字的一行：拒绝与缺寄存器的原因写到标准错误之后不再
 * 可读，登记里留一份供自测核对。 */
static int ro_dev_reason_has(const char *part)
{
    int i;

    for (i = 0; i < g_ro_dev_reason_count; i++) {
        if (strstr(g_ro_dev_reasons[i], part))
            return 1;
    }
    return 0;
}

/* 自测按 mpp_device.h 的接口直接调用，不经过 MPP 的解码。覆盖七条：写入与覆盖、
 * 偏移表、RKVDEC 的读回与完成状态回填、AV1 的完成状态回填、VDPU121 的完成状态
 * 回填、rkjpegd 的完成状态回填、能力掩码外的客户端；另加六条：按表规格取表与
 * AV1 的 CDF 回填；编码客户端十条：接进客户端表、七段写落进镜像、读回按回填表、
 * H.264 的 QP 和（合成的 1080 尺寸与 `base_176x144` 的真实帧）、HEVC 的 QP 和
 * （编码探针三个段的真实尺寸）、缺一个寄存器时留 0、解码客户端的状态字不变；
 * 编码 ROI 的三条：表规格的四项、按 0x2C8 取一块 65,280 字节的 roi_base（不写
 * 0x2CC 时没有 roi_qp，写 0 时既不记表也不记缺）、QP 和的偏差。 */
int rofake_dev_selftest(RoTestReport *report)
{
    MppDev dev = NULL;
    MppDev av1 = NULL;
    MppDev vdpu2 = NULL;
    MppDev jpeg = NULL;
    MppDev enc = NULL;
    MppDev jpege = NULL;
    MppDev bad = NULL;
    MppDevRegWrCfg wr;
    MppDevRegRdCfg rd;
    uint32_t words[3] = { 0x11111111u, 0x22222222u, 0x33333333u };
    uint32_t one = 0xAAAAAAAAu;
    uint32_t mirror = 0x5A5A5A5Au;
    uint32_t av1_mirror = 0x12345678u;
    uint32_t irq[4] = { 0, 0, 0, 0 };
    uint32_t av1_irq[4] = { 0, 0, 0, 0 };
    const RoJob *job;
    int i;
    int pass;

    ro_capture_reset(-1, -1);

    if (mpp_dev_init(&dev, VPU_CLIENT_RKVDEC) != MPP_OK || !dev) {
        ro_check(report, "dev-reg-write", 0, "mpp_dev_init failed for VPU_CLIENT_RKVDEC");
        ro_check(report, "dev-reg-offset", 0, "mpp_dev_init failed for VPU_CLIENT_RKVDEC");
        ro_check(report, "dev-status-fill", 0, "mpp_dev_init failed for VPU_CLIENT_RKVDEC");
        ro_check(report, "dev-status-fill-av1", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVDEC, so the AV1 device was not tried");
        ro_check(report, "dev-status-fill-vdpu2", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVDEC, so the VDPU2 device was not tried");
        ro_check(report, "dev-status-fill-jpeg", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVDEC, so the JPEG device was not tried");
        ro_check(report, "dev-client-mask", 0, "mpp_dev_init failed for VPU_CLIENT_RKVDEC");
        return 0;
    }

    /* 写 0x020 起三个字，再用一个字覆盖 0x024，然后送出作业。 */
    wr.reg = words;
    wr.size = sizeof(words);
    wr.offset = 0x020u;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_WR, &wr);
    wr.reg = &one;
    wr.size = sizeof(one);
    wr.offset = 0x024u;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_WR, &wr);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_SEND, NULL);

    job = ro_capture_job(0);
    pass = (job && job->RegCount == 3);
    if (pass) {
        static const uint32_t want_off[3] = { 0x020u, 0x024u, 0x028u };
        static const uint32_t want_val[3] = { 0x11111111u, 0xAAAAAAAAu, 0x33333333u };

        for (i = 0; i < 3; i++) {
            if (job->Regs[i].Offset != want_off[i] || job->Regs[i].Value != want_val[i])
                pass = 0;
        }
    }
    ro_check(report, "dev-reg-write", pass,
             "the job did not hold 0x020, 0x024, 0x028 with the later 0x024 value");

    /* 偏移表：寄存器号 139 的字节偏移是 0x22C。 */
    (void)mpp_dev_set_reg_offset(dev, 139, 0x2C000u);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_SEND, NULL);
    job = ro_capture_job(1);
    pass = (job && job->RegCount == 0 && job->OffsetCount == 1 &&
            job->Offsets[0].RegIdx == 139u && job->Offsets[0].Offset == 0x2C000u);
    ro_check(report, "dev-reg-offset", pass, "the job did not map register 139 to 0x2C000");

    /* 读回 0x380 起四个字：第一个字是完成状态，其余取自镜像。 */
    wr.reg = &mirror;
    wr.size = sizeof(mirror);
    wr.offset = 0x384u;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_WR, &wr);
    rd.reg = irq;
    rd.size = sizeof(irq);
    rd.offset = 0x380u;
    (void)mpp_dev_ioctl(dev, MPP_DEV_REG_RD, &rd);
    (void)mpp_dev_ioctl(dev, MPP_DEV_CMD_POLL, NULL);
    ro_check(report, "dev-status-fill",
             irq[0] == 0x00000107u && irq[1] == mirror && irq[2] == 0u && irq[3] == 0u,
             "the read range did not get 0x00000107 and the mirrored values");

    /* AV1 设备：从偏移 0 读回，状态字在 0x004（swreg1 的 bit12 与 bit8）。 */
    if (mpp_dev_init(&av1, VPU_CLIENT_AV1DEC) != MPP_OK || !av1) {
        ro_check(report, "dev-status-fill-av1", 0,
                 "mpp_dev_init failed for VPU_CLIENT_AV1DEC");
    } else {
        wr.reg = &av1_mirror;
        wr.size = sizeof(av1_mirror);
        wr.offset = 0x00Cu;
        (void)mpp_dev_ioctl(av1, MPP_DEV_REG_WR, &wr);
        rd.reg = av1_irq;
        rd.size = sizeof(av1_irq);
        rd.offset = 0x004u;
        (void)mpp_dev_ioctl(av1, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(av1, MPP_DEV_CMD_POLL, NULL);
        ro_check(report, "dev-status-fill-av1",
                 av1_irq[0] == 0x00001100u && av1_irq[1] == 0u && av1_irq[2] == av1_mirror &&
                 av1_irq[3] == 0u,
                 "the AV1 read range did not get 0x00001100 and the mirrored values");
        (void)mpp_dev_deinit(av1);
    }

    /* VDPU121 设备：写单元 4 的寄存器范围 0x0C8～0x278 的 109 个字，整份读回
     * M2vdVdpu2Reg 的 159 个字；状态字 sw55（0x0DC）为 0x11，其余读回等于写入值，
     * 未写的前后两段（0x000～0x0C4 的后处理器寄存器与结构之后的字）为 0。 */
    if (mpp_dev_init(&vdpu2, VPU_CLIENT_VDPU2) != MPP_OK || !vdpu2) {
        ro_check(report, "dev-status-fill-vdpu2", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VDPU2");
    } else {
        uint32_t table[RO_DEV_VDPU2_TABLE];
        uint32_t back[RO_DEV_VDPU2_REGS];
        uint32_t first = 0x0C8u / 4u;
        uint32_t sta = RO_DEV_STA_OFF_VDPU2 / 4u;

        for (i = 0; i < (int)RO_DEV_VDPU2_TABLE; i++)
            table[i] = 0x0C800000u + (uint32_t)i;
        wr.reg = table;
        wr.size = sizeof(table);
        wr.offset = 0x0C8u;
        (void)mpp_dev_ioctl(vdpu2, MPP_DEV_REG_WR, &wr);
        rd.reg = back;
        rd.size = sizeof(back);
        rd.offset = 0u;
        (void)mpp_dev_ioctl(vdpu2, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(vdpu2, MPP_DEV_CMD_POLL, NULL);

        pass = 1;
        for (i = 0; i < (int)RO_DEV_VDPU2_REGS; i++) {
            uint32_t want = 0u;

            if ((uint32_t)i >= first)
                want = table[(uint32_t)i - first];
            if ((uint32_t)i == sta)
                want = RO_DEV_STA_VDPU2;
            if (back[i] != want)
                pass = 0;
        }
        ro_check(report, "dev-status-fill-vdpu2", pass,
                 "the read back of M2vdVdpu2Reg did not get 0x00000011 at 0x0DC and the "
                 "written values elsewhere");
        (void)mpp_dev_deinit(vdpu2);
    }

    /* rkjpegd 设备：整份写、整份读回 JpegRegSet 的 42 个字；状态字 reg1_int
     * （0x004）为 0x340，其余读回等于写入值。 */
    if (mpp_dev_init(&jpeg, VPU_CLIENT_JPEG_DEC) != MPP_OK || !jpeg) {
        ro_check(report, "dev-status-fill-jpeg", 0,
                 "mpp_dev_init failed for VPU_CLIENT_JPEG_DEC");
    } else {
        uint32_t table[RO_DEV_JPEG_REGS];
        uint32_t back[RO_DEV_JPEG_REGS];

        for (i = 0; i < (int)RO_DEV_JPEG_REGS; i++)
            table[i] = 0x00440000u + (uint32_t)i;
        wr.reg = table;
        wr.size = sizeof(table);
        wr.offset = 0u;
        (void)mpp_dev_ioctl(jpeg, MPP_DEV_REG_WR, &wr);
        rd.reg = back;
        rd.size = sizeof(back);
        rd.offset = 0u;
        (void)mpp_dev_ioctl(jpeg, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(jpeg, MPP_DEV_CMD_POLL, NULL);

        pass = (back[0] == table[0] && back[RO_DEV_STA_OFF_JPEG / 4u] == RO_DEV_STA_JPEG);
        for (i = 2; i < (int)RO_DEV_JPEG_REGS; i++) {
            if (back[i] != table[i])
                pass = 0;
        }
        ro_check(report, "dev-status-fill-jpeg", pass,
                 "the read back of JpegRegSet did not get 0x00000340 at 0x004 and the "
                 "written values elsewhere");
        (void)mpp_dev_deinit(jpeg);
    }

    /* 能力掩码外的客户端（VPU_CLIENT_VDPU1 的位不在 0x000D321A 里）。 */
    ro_check(report, "dev-client-mask",
             mpp_dev_init(&bad, VPU_CLIENT_VDPU1) == MPP_ERR_VALUE && !bad,
             "a client outside the vcodec mask did not fail with MPP_ERR_VALUE");

    /* ---- 编码客户端（RKVENC）：七段写落进镜像、读回按回填表 ---- */

    if (mpp_dev_init(&enc, VPU_CLIENT_RKVENC) != MPP_OK || !enc) {
        ro_check(report, "dev-enc-init", 0, "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-write-segments", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-status-fill", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-1080", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-missing", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-hevc", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-hevc-1080", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-hevc-4k", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        ro_check(report, "dev-enc-qp-sum-avc-unchanged", 0,
                 "mpp_dev_init failed for VPU_CLIENT_RKVENC");
    } else {
        uint32_t enc_sta[1] = { 0u };
        uint32_t enc_hdr[16];
        MppDev refused = NULL;
        int range_before;
        int no_backend;
        int no_mask;

        /* 编码客户端接进来以后，两个客户端照旧被拒绝：VEPU2（18）在能力掩码里
         * 而没有设备后端，VDPU1_PP（2）不在能力掩码里。两条原因里各写客户端号。 */
        no_backend = mpp_dev_init(&refused, VPU_CLIENT_VEPU2) == MPP_NOK && !refused;
        no_mask = mpp_dev_init(&refused, VPU_CLIENT_VDPU1_PP) == MPP_ERR_VALUE && !refused;
        ro_check(report, "dev-enc-init",
                 no_backend && no_mask && ro_dev_reason_has("client 18") &&
                 ro_dev_reason_has("client 2 is not in the vcodec mask"),
                 "client 18 or client 2 was not refused with its client number in the reason");

        /* 七段写的首字与单元 3 可写表的最后一个偏移 0x347C 都落进镜像；0x347C 的
         * 取值是设想值，只证明镜像覆盖到段尾。越界写一次会置起原因标记，这里
         * 核对这四次写没有使它改变。 */
        range_before = g_ro_dev_range_reported;
        ro_capture_reset(3, 0x100);
        ro_dev_write_word(enc, RO_DEV_ENC_PIC_OFF, 0x00001E00u);
        ro_dev_write_word(enc, RO_DEV_ENC_RSL_OFF, 0x00110015u);
        ro_dev_write_word(enc, 0x3050u, 0u);
        ro_dev_write_word(enc, 0x347Cu, 0x12345678u);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_SEND, NULL);
        job = ro_capture_job(0);
        pass = (job && job->RegCount == 4 && g_ro_dev_range_reported == range_before);
        if (pass) {
            static const uint32_t want_off[4] = { 0x300u, 0x310u, 0x3050u, 0x347Cu };
            static const uint32_t want_val[4] = { 0x00001E00u, 0x00110015u, 0x00000000u,
                                                  0x12345678u };

            for (i = 0; i < 4; i++) {
                if (job->Regs[i].Offset != want_off[i] ||
                    job->Regs[i].Value != want_val[i])
                    pass = 0;
            }
        }
        ro_check(report, "dev-enc-write-segments", pass,
                 "the encoder job did not hold 0x300, 0x310, 0x3050 and 0x347C, or a write "
                 "went past the mirror");

        /* 读回 0x02C 与状态段的头 0x40 字节：完成位 1、码流长度 256、QP 和 0xB9A
         * （99 个宏块 × QP 30，开发板实测平均 QP 30.00），其余为 0。 */
        ro_capture_reset(3, 0x100);
        for (i = 0; i < 16; i++)
            enc_hdr[i] = 0xFFFFFFFFu;
        ro_dev_write_word(enc, RO_DEV_ENC_PIC_OFF, 0x00001E00u);
        ro_dev_write_word(enc, RO_DEV_ENC_RSL_OFF, 0x00110015u);
        rd.reg = enc_sta;
        rd.size = sizeof(enc_sta);
        rd.offset = RO_DEV_ENC_STA_OFF;
        (void)mpp_dev_ioctl(enc, MPP_DEV_REG_RD, &rd);
        rd.reg = enc_hdr;
        rd.size = sizeof(enc_hdr);
        rd.offset = RO_DEV_ENC_BSLEN_OFF;
        (void)mpp_dev_ioctl(enc, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_SEND, NULL);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_POLL, NULL);

        pass = (enc_sta[0] == RO_DEV_ENC_STA_VAL && enc_hdr[0] == RO_DEV_ENC_BSLEN &&
                enc_hdr[1] == 0u && enc_hdr[2] == 0u && enc_hdr[3] == 0x00000B9Au);
        for (i = 8; i < 16; i++) {
            if (enc_hdr[i] != 0u)
                pass = 0;
        }
        ro_check(report, "dev-enc-status-fill", pass,
                 "the encoder read range did not get 0x00000001 at 0x02C, 0x00000100 at "
                 "0x4000, 0x00000B9A at 0x400C and 0 elsewhere");

        /* high_1920x1080 的取值：0x300 的 pic_qp 26、0x310 的 0x008700EF（239 与
         * 135），8,160 个宏块 × 26 = 0x33CC0。 */
        ro_capture_reset(3, 0x100);
        for (i = 0; i < 16; i++)
            enc_hdr[i] = 0xFFFFFFFFu;
        ro_dev_write_word(enc, RO_DEV_ENC_PIC_OFF, 0x00001A00u);
        ro_dev_write_word(enc, RO_DEV_ENC_RSL_OFF, 0x008700EFu);
        rd.reg = enc_hdr;
        rd.size = sizeof(enc_hdr);
        rd.offset = RO_DEV_ENC_BSLEN_OFF;
        (void)mpp_dev_ioctl(enc, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_SEND, NULL);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_POLL, NULL);
        ro_check(report, "dev-enc-qp-sum-1080", enc_hdr[3] == 0x00033CC0u,
                 "the QP sum was not 0x00033CC0 for 8,160 macroblocks at QP 26");

        /* 本作业没写 0x310：QP 和留 0，原因写客户端与缺的偏移。 */
        ro_capture_reset(3, 0x100);
        for (i = 0; i < 16; i++)
            enc_hdr[i] = 0xFFFFFFFFu;
        ro_dev_write_word(enc, RO_DEV_ENC_PIC_OFF, 0x00001E00u);
        rd.reg = enc_hdr;
        rd.size = sizeof(enc_hdr);
        rd.offset = RO_DEV_ENC_BSLEN_OFF;
        (void)mpp_dev_ioctl(enc, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_SEND, NULL);
        (void)mpp_dev_ioctl(enc, MPP_DEV_CMD_POLL, NULL);
        ro_check(report, "dev-enc-qp-sum-missing",
                 enc_hdr[3] == 0u && ro_dev_reason_has("0x310"),
                 "the QP sum without 0x310 was not 0, or no reason named 0x310");

        /* HEVC 的读回：0x300 的 enc_stnd 为 1，QP 和按编码尺寸里的 8×8 块数算。
         * hevc_176x144 第 0 帧的真实取值（vencprobe -dump -regs）：0x310 的 21 与 17
         * 即 22 × 18 = 396 块，396 × QP 26 = 10,296（0x2838）；完成位与码流长度与
         * H.264 是同一寄存器的同一取值。 */
        ro_dev_enc_read_back(enc, 0x101, 0x00201A15u, 0x00110015u, enc_sta, enc_hdr);
        ro_check(report, "dev-enc-qp-sum-hevc",
                 enc_hdr[3] == 0x00002838u && enc_sta[0] == RO_DEV_ENC_STA_VAL &&
                 enc_hdr[0] == RO_DEV_ENC_BSLEN,
                 "an HEVC job did not get 0x00002838 at 0x400C for 396 8x8 blocks at QP 26, "
                 "or 0x02C and 0x4000 did not get 0x00000001 and 0x00000100");

        /* hevc_1920x1080 第 0 帧：0x310 的 239 与 134 即 240 × 135 = 32,400 块，
         * 32,400 × QP 30 = 972,000（0xED4E0）。高的差一（134 而非 H.264 的 135）
         * 是因为 HEVC 的 HAL 按 8 对齐填这个尺寸。 */
        ro_dev_enc_read_back(enc, 0x101, 0x00481E15u, 0x008600EFu, enc_sta, enc_hdr);
        ro_check(report, "dev-enc-qp-sum-hevc-1080", enc_hdr[3] == 0x000ED4E0u,
                 "the HEVC QP sum was not 0x000ED4E0 for 32,400 8x8 blocks at QP 30");

        /* hevc_4096x2304 第 0 帧：0x310 的 511 与 287 即 512 × 288 = 147,456 块，
         * 147,456 × QP 30 = 4,423,680（0x438000）。 */
        ro_dev_enc_read_back(enc, 0x101, 0x00601E15u, 0x011F01FFu, enc_sta, enc_hdr);
        ro_check(report, "dev-enc-qp-sum-hevc-4k", enc_hdr[3] == 0x00438000u,
                 "the HEVC QP sum was not 0x00438000 for 147,456 8x8 blocks at QP 30");

        /* base_176x144 第 0 帧的 H.264 真实取值：低字节 0x14，enc_stnd（bit0）为 0，
         * 仍是 11 × 9 = 99 个宏块 × QP 30 = 2,970（0xB9A），与改动前逐位相同。 */
        ro_dev_enc_read_back(enc, 0x100, 0x00001E14u, 0x00110015u, enc_sta, enc_hdr);
        ro_check(report, "dev-enc-qp-sum-avc-unchanged", enc_hdr[3] == 0x00000B9Au,
                 "the H.264 QP sum of a real base_176x144 frame was not 0x00000B9A");

        (void)mpp_dev_deinit(enc);
    }

    /* ---- JPEG 编码客户端（VEPU121）：接进客户端表、DELIMIT 处切分作业、两项回填 ---- */

    if (mpp_dev_init(&jpege, VPU_CLIENT_VEPU2_JPEG) != MPP_OK || !jpege) {
        ro_check(report, "dev-jpege-init", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
        ro_check(report, "dev-jpege-single", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
        ro_check(report, "dev-jpege-delimit-4", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
        ro_check(report, "dev-jpege-delimit-poll", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
        ro_check(report, "dev-jpege-delimit-offsets", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
        ro_check(report, "dev-jpege-bslen-override", 0,
                 "mpp_dev_init failed for VPU_CLIENT_VEPU2_JPEG");
    } else {
        /* 四段分核的真实取值（vencprobe -jdump 的读数）：非末段的 0x1AC 带 bit24
         * （part_not_end），末段不带。 */
        static const uint32_t part_reg[4] = { 0x0100FFD0u, 0x0100FFD1u, 0x0100FFD2u,
                                              0x0000FFD3u };
        uint32_t parts_back[4][RO_DEV_JPEGE_REGS];
        uint32_t single_back[RO_DEV_JPEGE_REGS];
        MppDev refused = NULL;
        int no_backend;

        /* 19 在能力掩码里，接进客户端表；18（VEPU2）照旧被拒绝，原因里带客户端号。 */
        no_backend = mpp_dev_init(&refused, VPU_CLIENT_VEPU2) == MPP_NOK && !refused;
        ro_check(report, "dev-jpege-init", no_backend && ro_dev_reason_has("client 18"),
                 "client 18 was not refused as a client without a device backend, or its "
                 "reason did not name the client number");

        /* 一份寄存器：single 第 0 段的真实取值与探针的段容量。整份读回 736 字节（184
         * 个字），0x0D4 换成码流长度 256 × 8、0x1B4 换成中断位与帧完成位，其余保持
         * 写入值。 */
        ro_capture_reset(6, 0x402);
        ro_dev_write_word(jpege, 0x19Cu, 0x04407860u);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_PART_OFF, 0x0000FFD0u);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_INT_OFF, 0x00001400u);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_BSLEN_OFF, 0x003FFD90u);
        rd.reg = single_back;
        rd.size = sizeof(single_back);
        rd.offset = 0u;
        (void)mpp_dev_ioctl(jpege, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_SEND, NULL);
        (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_POLL, NULL);

        job = ro_capture_job(0);
        pass = (job && job->RegCount == 4 && ro_capture_count() == 1);
        if (pass) {
            static const uint32_t want_off[4] = { 0x0D4u, 0x19Cu, 0x1ACu, 0x1B4u };
            static const uint32_t want_val[4] = { 0x003FFD90u, 0x04407860u, 0x0000FFD0u,
                                                  0x00001400u };

            for (i = 0; i < 4; i++) {
                if (job->Regs[i].Offset != want_off[i] || job->Regs[i].Value != want_val[i])
                    pass = 0;
            }
        }
        ro_check(report, "dev-jpege-single",
                 pass && single_back[RO_DEV_JPEGE_BSLEN_OFF / 4u] == 0x00000800u &&
                 single_back[RO_DEV_JPEGE_INT_OFF / 4u] == 0x00001403u &&
                 single_back[0x19Cu / 4u] == 0x04407860u,
                 "the single send did not capture the four written words, or the read back "
                 "was not 0x00000800 at 0x0D4 and 0x00001403 at 0x1B4");

        /* 四份寄存器依次写，前三份之后各 DELIMIT，最后一次 CMD_SEND：四份变成四个
         * 作业，每份各登记一段整份读回。 */
        ro_capture_reset(6, 0x402);
        for (i = 0; i < 4; i++) {
            ro_dev_write_word(jpege, 0x19Cu, 0x01107860u);
            ro_dev_write_word(jpege, RO_DEV_JPEGE_PART_OFF, part_reg[i]);
            ro_dev_write_word(jpege, RO_DEV_JPEGE_INT_OFF,
                              (i < 3) ? 0x00011400u : 0x00001400u);
            ro_dev_write_word(jpege, RO_DEV_JPEGE_BSLEN_OFF, 0x00200000u);
            rd.reg = parts_back[i];
            rd.size = sizeof(parts_back[i]);
            rd.offset = 0u;
            (void)mpp_dev_ioctl(jpege, MPP_DEV_REG_RD, &rd);
            if (i < 3)
                (void)mpp_dev_ioctl(jpege, MPP_DEV_DELIMIT, NULL);
        }
        (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_SEND, NULL);

        pass = (ro_capture_count() == 4);
        for (i = 0; i < 4 && pass; i++) {
            uint32_t value = 0;

            job = ro_capture_job(i);
            if (!job || job->RegCount != 4 ||
                !ro_dev_job_reg(job, RO_DEV_JPEGE_PART_OFF, &value) || value != part_reg[i])
                pass = 0;
        }
        ro_check(report, "dev-jpege-delimit-4", pass,
                 "the four delimited register sets did not become four jobs, or job k did not "
                 "hold its own 0x1AC");

        /* 每一段各回填一次，用自己那一份结成时刻的镜像：用当前镜像回填会让前三段读到
         * 末段的值。第五次轮询没有作业可回填，返回失败并在原因里写作业数。 */
        pass = 1;
        for (i = 0; i < 4; i++) {
            (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_POLL, NULL);
            if (parts_back[i][RO_DEV_JPEGE_PART_OFF / 4u] != part_reg[i] ||
                parts_back[i][RO_DEV_JPEGE_BSLEN_OFF / 4u] != 0x00000800u ||
                parts_back[i][RO_DEV_JPEGE_INT_OFF / 4u] !=
                    ((i < 3) ? 0x00011405u : 0x00001403u))
                pass = 0;
        }
        if (mpp_dev_ioctl(jpege, MPP_DEV_CMD_POLL, NULL) != MPP_NOK ||
            !ro_dev_reason_has("4 job(s) were sent"))
            pass = 0;
        ro_check(report, "dev-jpege-delimit-poll", pass,
                 "a part did not read back its own 0x1AC, 0x00000800 at 0x0D4 or 0x00011405 "
                 "and 0x00001403 at 0x1B4, or the fifth poll did not fail with the job count "
                 "in the reason");

        /* 偏移表按作业分开：两份各给寄存器 48 一个偏移（设想值），第二份不带上第一份的
         * 条目。 */
        ro_capture_reset(6, 0x402);
        pass = 0;
        {
            MppDevRegOffCfgs *cfgs = NULL;

            if (mpp_dev_multi_offset_init(&cfgs, 3) == MPP_OK && cfgs) {
                pass = 1;
                (void)mpp_dev_multi_offset_update(cfgs, 48, 0x1000u);
                if (mpp_dev_ioctl(jpege, MPP_DEV_REG_OFFS, cfgs))
                    pass = 0;
                if (mpp_dev_ioctl(jpege, MPP_DEV_DELIMIT, NULL))
                    pass = 0;
                (void)mpp_dev_multi_offset_reset(cfgs);
                (void)mpp_dev_multi_offset_update(cfgs, 48, 0x2000u);
                if (mpp_dev_ioctl(jpege, MPP_DEV_REG_OFFS, cfgs))
                    pass = 0;
                (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_SEND, NULL);
                (void)mpp_dev_multi_offset_deinit(cfgs);
            }
            if (pass) {
                job = ro_capture_job(0);
                pass = (ro_capture_count() == 2 && job && job->OffsetCount == 1 &&
                        job->Offsets[0].RegIdx == 48u && job->Offsets[0].Offset == 0x1000u);
                job = ro_capture_job(1);
                pass = pass && job && job->OffsetCount == 1 &&
                       job->Offsets[0].RegIdx == 48u && job->Offsets[0].Offset == 0x2000u;
            }
        }
        ro_check(report, "dev-jpege-delimit-offsets", pass,
                 "the two delimited register sets of one send did not keep their own offset "
                 "for register 48");

        /* 核对开关换码流长度：0x0D4 = 4,096 × 8 = 0x00008000。做完恢复缺省。 */
        ro_dev_enc_fill_override(4096u, 0u);
        ro_capture_reset(6, 0x402);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_PART_OFF, 0x0000FFD0u);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_INT_OFF, 0x00001400u);
        ro_dev_write_word(jpege, RO_DEV_JPEGE_BSLEN_OFF, 0x003FFD90u);
        rd.reg = single_back;
        rd.size = sizeof(single_back);
        rd.offset = 0u;
        (void)mpp_dev_ioctl(jpege, MPP_DEV_REG_RD, &rd);
        (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_SEND, NULL);
        (void)mpp_dev_ioctl(jpege, MPP_DEV_CMD_POLL, NULL);
        ro_dev_enc_fill_override(RO_DEV_ENC_BSLEN, 0u);
        ro_check(report, "dev-jpege-bslen-override",
                 single_back[RO_DEV_JPEGE_BSLEN_OFF / 4u] == 0x00008000u,
                 "the code stream length of 4,096 bytes did not read back as 0x00008000 at "
                 "0x0D4");

        (void)mpp_dev_deinit(jpege);
    }

    /* 解码客户端的状态字不变（dev-status-fill、dev-status-fill-av1 的输入）：
     * RKVDEC 的 0x380 是 0x00000107，AV1 的 0x004 是 0x00001100。 */
    {
        MppDev dec = NULL;
        MppDev av1d = NULL;
        uint32_t dec_back[2] = { 0u, 0u };
        uint32_t av1_back[4] = { 0u, 0u, 0u, 0u };

        pass = 1;
        if (mpp_dev_init(&dec, VPU_CLIENT_RKVDEC) != MPP_OK || !dec) {
            pass = 0;
        } else {
            ro_dev_write_word(dec, 0x384u, mirror);
            rd.reg = dec_back;
            rd.size = sizeof(dec_back);
            rd.offset = 0x380u;
            (void)mpp_dev_ioctl(dec, MPP_DEV_REG_RD, &rd);
            (void)mpp_dev_ioctl(dec, MPP_DEV_CMD_POLL, NULL);
            if (dec_back[0] != RO_DEV_STA_VDPU38X || dec_back[1] != mirror)
                pass = 0;
            (void)mpp_dev_deinit(dec);
        }
        if (mpp_dev_init(&av1d, VPU_CLIENT_AV1DEC) != MPP_OK || !av1d) {
            pass = 0;
        } else {
            ro_dev_write_word(av1d, 0x00Cu, av1_mirror);
            rd.reg = av1_back;
            rd.size = sizeof(av1_back);
            rd.offset = 0x004u;
            (void)mpp_dev_ioctl(av1d, MPP_DEV_REG_RD, &rd);
            (void)mpp_dev_ioctl(av1d, MPP_DEV_CMD_POLL, NULL);
            if (av1_back[0] != RO_DEV_STA_AV1D || av1_back[1] != 0u ||
                av1_back[2] != av1_mirror || av1_back[3] != 0u)
                pass = 0;
            (void)mpp_dev_deinit(av1d);
        }
        ro_check(report, "dev-enc-dec-unchanged", pass,
                 "the RKVDEC 0x380 or AV1 0x004 read back did not keep the decoder status "
                 "words");
    }

    /* ---- 取表与 AV1 的 CDF 回填 ---- */

    /* 假分配器的一块缓冲：HEVC 的 SPS/PPS 图案放在 0x7000 起，64 格共 7,168
     * 字节。缓冲 36,864 字节，0x7000 起的 12,416 字节会越过末尾。 */
    {
        void *buf = NULL;
        int fd;
        int i;

        fd = rofake_fd_alloc(RO_TEST_BUF_SIZE, &buf);
        if (fd < 0 || !buf) {
            ro_check(report, "dev-table-capture", 0,
                     "the fake allocator had no buffer left for the table test");
            ro_check(report, "dev-table-format-switch", 0,
                     "the fake allocator had no buffer left for the table test");
            ro_check(report, "dev-table-past-end", 0,
                     "the fake allocator had no buffer left for the table test");
            ro_check(report, "dev-table-unknown-fd", 0,
                     "the fake allocator had no buffer left for the table test");
            ro_check(report, "dev-table-zero", 0,
                     "the fake allocator had no buffer left for the table test");
        } else {
            const char *want_switch[] = { "fd", "0x7000", "12416", "36864" };
            const char *want_past[] = { "0x7800", "7168", "37888", "36864" };
            const char *want_unknown[] = { "12288", "not in the fake allocator" };
            const RoJob *job;

            for (i = 0; i < 64; i++)
                memcpy((unsigned char *)buf + RO_TEST_BUF_OFF + (unsigned)i * 112u,
                       k_ro_test_spspps_cell, 112u);

            /* HEVC：表取到，寄存器与偏移与规格一致，内容是那 64 格真实字节。 */
            job = ro_dev_table_run(dev, 1, 0, RO_TEST_BUF_OFF, (uint32_t)fd);
            pass = job && job->TableCount == 1;
            if (pass) {
                const RoJobTable *tab = &job->Tables[0];

                pass = strcmp(tab->Name, "spspps") == 0 && tab->RegOffset == 0x284u &&
                       tab->Offset == RO_TEST_BUF_OFF && tab->Length == RO_TEST_HEVC_LEN &&
                       !tab->Missing && tab->Data &&
                       ro_crc32(tab->Data, tab->Length) == 0x11A71F1Bu;
            }
            ro_check(report, "dev-table-capture", pass,
                     "the job did not hold the HEVC spspps table at 0x7000 with CRC32 0x11A71F1B");

            /* 同一个客户端的另一种格式：H.264 的长度 12,416 字节越过缓冲末尾，
             * 这张表记缺，原因写文件号、偏移、长度与缓冲大小。 */
            job = ro_dev_table_run(dev, 1, 1, RO_TEST_BUF_OFF, (uint32_t)fd);
            pass = job && job->TableCount == 1 &&
                   ro_dev_why_has(&job->Tables[0], want_switch,
                                  (int)(sizeof(want_switch) / sizeof(want_switch[0])));
            ro_check(report, "dev-table-format-switch", pass,
                     "the H.264 spspps table did not go missing with fd, 0x7000, 12416 and 36864 "
                     "in the reason");

            /* 偏移改到 0x7800：0x7800 + 7,168 = 37,888，越过 36,864 字节的缓冲。 */
            job = ro_dev_table_run(dev, 1, 0, 0x7800u, (uint32_t)fd);
            pass = job && job->TableCount == 1 &&
                   ro_dev_why_has(&job->Tables[0], want_past,
                                  (int)(sizeof(want_past) / sizeof(want_past[0])));
            ro_check(report, "dev-table-past-end", pass,
                     "the HEVC spspps table at 0x7800 did not go missing with 0x7800, 7168, 37888 "
                     "and 36864 in the reason");

            /* 寄存器写的不是假分配器的文件号：查不到内存，记缺。 */
            job = ro_dev_table_run(dev, 1, 0, RO_TEST_BUF_OFF, 0x00003000u);
            pass = job && job->TableCount == 1 &&
                   ro_dev_why_has(&job->Tables[0], want_unknown,
                                  (int)(sizeof(want_unknown) / sizeof(want_unknown[0])));
            ro_check(report, "dev-table-unknown-fd", pass,
                     "the spspps table with file descriptor 12288 did not go missing with 12288 "
                     "and \"not in the fake allocator\" in the reason");

            /* 寄存器写 0：这一帧没有这张表，既不记表也不记缺。 */
            job = ro_dev_table_run(dev, 1, 0, RO_TEST_BUF_OFF, 0u);
            pass = job && job->TableCount == 0;
            ro_check(report, "dev-table-zero", pass,
                     "the job with register 0x284 equal to 0 held a table or a missing table");

            rofake_fd_free(fd, buf);
        }
    }

    /* AV1 的 CDF 回填：输入缓冲 12,288 字节（前 64 字节是真实字节，其余为 0）、
     * 输出缓冲 12,288 字节（全 0）。0x2B4 指向输入、0x2AC 指向输出。回填发生在
     * POLL：回填前输出缓冲全 0，回填后等于输入缓冲；捕获里的 cdf 表也是输入
     * 缓冲的内容。 */
    {
        MppDev av1cdf = NULL;
        void *in_buf = NULL;
        void *out_buf = NULL;
        int in_fd;
        int out_fd;
        const RoJob *job;
        uint32_t crc_before = 0;
        uint32_t crc_after = 0;

        in_fd = rofake_fd_alloc(RO_TEST_AV1_LEN, &in_buf);
        out_fd = rofake_fd_alloc(RO_TEST_AV1_LEN, &out_buf);
        if (in_fd < 0 || out_fd < 0 || !in_buf || !out_buf) {
            ro_check(report, "dev-av1-cdf-copy", 0,
                     "the fake allocator had no buffer left for the CDF test");
        } else if (mpp_dev_init(&av1cdf, VPU_CLIENT_AV1DEC) != MPP_OK || !av1cdf) {
            ro_check(report, "dev-av1-cdf-copy", 0,
                     "mpp_dev_init failed for VPU_CLIENT_AV1DEC");
        } else {
            memcpy(in_buf, k_ro_test_cdf_head, sizeof(k_ro_test_cdf_head));

            ro_capture_reset(2, 17);
            ro_dev_write_word(av1cdf, 0x2B4u, (uint32_t)in_fd);
            ro_dev_write_word(av1cdf, 0x2ACu, (uint32_t)out_fd);
            (void)mpp_dev_ioctl(av1cdf, MPP_DEV_CMD_SEND, NULL);
            job = ro_capture_job(0);
            crc_before = ro_crc32(out_buf, RO_TEST_AV1_LEN);
            (void)mpp_dev_ioctl(av1cdf, MPP_DEV_CMD_POLL, NULL);
            crc_after = ro_crc32(out_buf, RO_TEST_AV1_LEN);

            pass = crc_before == 0x8A258AECu && crc_after == 0xEEA08FC8u &&
                   job && job->TableCount == 1 &&
                   strcmp(job->Tables[0].Name, "cdf") == 0 && job->Tables[0].Data &&
                   ro_crc32(job->Tables[0].Data, job->Tables[0].Length) == 0xEEA08FC8u;
            ro_check(report, "dev-av1-cdf-copy", pass,
                     "the AV1 CDF output table was not filled with the input table at POLL");

            (void)mpp_dev_deinit(av1cdf);
            rofake_fd_free(in_fd, in_buf);
            rofake_fd_free(out_fd, out_buf);
        }
    }

    /* ---- 编码作业的 ROI 配置块（单元 3）与 QP 和的偏差 ---- */

    /* 表规格的四项：单元 3 的格式 0x100 与 0x101 各有 roi_base（0x2C8）与 roi_qp
     * （0x2CC），长度都是 1920×1080 的常量。左边的长度是宏块（H.264，120 × 68）
     * 与 CTU（HEVC，30 × 17）的行距与行数乘每项字节数（8 与 2、64 与 256），取自
     * src/rockchip/venc/venc_roi.c 的 venc_roi_size 与 utils/mpp_enc_roi_utils.c
     * 的 mpp_enc_roi_init（design.md 的"表规格"）。 */
    {
        static const struct {
            int             Format;
            uint32_t        RegOffset;
            const char     *Name;
            uint32_t        Length;
        } want[4] = {
            { 0x100, 0x2C8u, "roi_base", 120u * 68u * 8u },
            { 0x100, 0x2CCu, "roi_qp",   120u * 68u * 2u },
            { 0x101, 0x2C8u, "roi_base", 30u * 17u * 64u },
            { 0x101, 0x2CCu, "roi_qp",   30u * 17u * 256u },
        };
        int unit3 = 0;

        pass = 1;
        for (i = 0; i < RO_TABLE_SPEC_COUNT; i++) {
            const RoTableSpec *spec = &k_ro_table_specs[i];
            int found = 0;
            int w;

            if (spec->Unit != RO_TBL_UNIT_VEPU580)
                continue;
            unit3++;
            for (w = 0; w < 4; w++) {
                if (spec->Format != want[w].Format || spec->RegOffset != want[w].RegOffset)
                    continue;
                found = 1;
                if (!spec->Name || strcmp(spec->Name, want[w].Name) != 0 ||
                    spec->Length != want[w].Length || spec->OurLength != want[w].Length ||
                    spec->MppLength != want[w].Length || !spec->Source || !spec->Source[0])
                    pass = 0;
            }
            if (!found)
                pass = 0;
        }
        if (unit3 != 4)
            pass = 0;
        ro_check(report, "tables-spec-enc-roi", pass,
                 "unit 3 does not hold exactly roi_base (0x2C8) and roi_qp (0x2CC) for formats "
                 "0x100 and 0x101 with 65,280 and 16,320, 32,640 and 130,560 bytes");
    }

    {
        MppDev encreg = NULL;
        void *base_buf = NULL;

        if (mpp_dev_init(&encreg, VPU_CLIENT_RKVENC) != MPP_OK || !encreg) {
            ro_check(report, "dev-enc-table-capture", 0,
                     "mpp_dev_init failed for VPU_CLIENT_RKVENC");
            ro_check(report, "dev-enc-table-absent", 0,
                     "mpp_dev_init failed for VPU_CLIENT_RKVENC");
            ro_check(report, "dev-enc-qpsum-bias", 0,
                     "mpp_dev_init failed for VPU_CLIENT_RKVENC");
        } else {
            /* 一块 65,280 字节的缓冲（H.264 的 roi_base 规格长度），前 16 字节写
             * 0x01～0x10 的设想值：ROI 配置块的内容由 MPP 的 ROI 工具库生成，
             * 这里只证明设备替身按 0x2C8 的文件号与规格长度把字节取出来。 */
            int base_fd = rofake_fd_alloc(120u * 68u * 8u, &base_buf);

            if (base_fd < 0 || !base_buf) {
                ro_check(report, "dev-enc-table-capture", 0,
                         "the fake allocator had no buffer left for the ROI table test");
                ro_check(report, "dev-enc-table-absent", 0,
                         "the fake allocator had no buffer left for the ROI table test");
            } else {
                static const uint8_t head[16] = {
                    0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,
                    0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,
                };
                static const uint32_t pic_roi = 0x00001E16u;   /* 帧 QP 30，bit1 置起 */
                static const uint32_t rsl = 0x008700EFu;       /* 1920×1080 的真实取值 */

                memcpy(base_buf, head, sizeof(head));

                /* 0x2C8 写文件号、0x2CC 不写：捕获里只有一张 roi_base。 */
                ro_capture_reset(3, 0x100);
                ro_dev_write_word(encreg, 0x2C8u, (uint32_t)base_fd);
                ro_dev_write_word(encreg, RO_DEV_ENC_PIC_OFF, pic_roi);
                ro_dev_write_word(encreg, RO_DEV_ENC_RSL_OFF, rsl);
                (void)mpp_dev_ioctl(encreg, MPP_DEV_CMD_SEND, NULL);
                job = ro_capture_job(0);
                pass = job && job->TableCount == 1;
                if (pass) {
                    const RoJobTable *tab = &job->Tables[0];

                    pass = strcmp(tab->Name, "roi_base") == 0 && tab->RegOffset == 0x2C8u &&
                           tab->Fd == base_fd && tab->Offset == 0u &&
                           tab->Length == 120u * 68u * 8u && !tab->Missing && tab->Data &&
                           memcmp(tab->Data, head, sizeof(head)) == 0;
                }
                pass = pass && !ro_dev_reason_has("roi_base");
                ro_check(report, "dev-enc-table-capture", pass,
                         "the encoder job did not hold a 65,280-byte roi_base table of the "
                         "buffer at 0x2C8, or it also held a roi_qp table");

                /* 0x2C8 写 0（不开 ROI 的编码段）：这一帧没有这张表，不记表也不记缺。 */
                ro_capture_reset(3, 0x100);
                ro_dev_write_word(encreg, 0x2C8u, 0u);
                ro_dev_write_word(encreg, RO_DEV_ENC_PIC_OFF, pic_roi);
                ro_dev_write_word(encreg, RO_DEV_ENC_RSL_OFF, rsl);
                (void)mpp_dev_ioctl(encreg, MPP_DEV_CMD_SEND, NULL);
                job = ro_capture_job(0);
                ro_check(report, "dev-enc-table-absent",
                         job && job->TableCount == 0 && !ro_dev_reason_has("roi_base"),
                         "the job with 0x2C8 equal to 0 held a table, or a reason named "
                         "roi_base");

                rofake_fd_free(base_fd, base_buf);
            }

            /* QP 和的偏差：base_176x144 第 0 帧的真实取值（99 个宏块 × QP 30 =
             * 2,970 = 0xB9A）加 1,000 得 3,970 = 0xF82；恢复缺省后再读回 0xB9A。
             * 两个读数取的是同一个作业的两个寄存器，偏差不进写表。 */
            {
                uint32_t sta[1] = { 0u };
                uint32_t hdr[16];
                uint32_t with_bias = 0u;
                uint32_t without_bias = 0u;

                ro_dev_enc_qpsum_bias(1000u);
                ro_dev_enc_read_back(encreg, 0x100, 0x00001E14u, 0x00110015u, sta, hdr);
                with_bias = hdr[3];
                ro_dev_enc_qpsum_bias(0u);
                ro_dev_enc_read_back(encreg, 0x100, 0x00001E14u, 0x00110015u, sta, hdr);
                without_bias = hdr[3];

                ro_check(report, "dev-enc-qpsum-bias",
                         with_bias == 0x00000F82u && without_bias == 0x00000B9Au,
                         "the QP sum with a bias of 1,000 was not 0x00000F82, or it was not "
                         "0x00000B9A after the bias was set back to 0");
            }

            (void)mpp_dev_deinit(encreg);
        }
    }

    (void)mpp_dev_deinit(dev);
    ro_capture_reset(-1, -1);
    return 0;
}
