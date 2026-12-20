// rk3588gpu_ioctl.h：第 0 段诊断接口的 RK3588GPU_* 名字：驱动内部、test\hosttest.c 与 tools\gpudiag.ps1 共用。
// 文档：KMD-DIAG-DESC
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
/*
 * 布局的唯一定义在共享头 rk3588gpu_wddm.h：诊断段 Escape 0x800～0x814 的入参、出参结构 rkgpu_esc_* 与常量
 * RKGPU_ESC_*。本头对这些名字只写别名（typedef rkgpu_esc_x RK3588GPU_X; #define RK3588GPU_X RKGPU_ESC_X），改布局只改
 * 共享头。共享头的结构用定宽整数（uint32_t 等），与 ULONG 等宽，驱动按 RK3588GPU_* 访问与按 rkgpu_esc_* 访问是同一块内存。
 *
 * 本头自己定义的只有共享头没有的部分：
 *  - 设备接口 GUID、设备名与 IOCTL 码：第 0 段 KMDF 驱动包经 \\.\rk3588gpu 受理 IOCTL，gpudiag.ps1 对它用 IOCTL 传输
 *    （功能号与 Escape 码相同，见 rk3588gpu_wddm.h 的码表）。WDDM 驱动不创建这个设备。
 *  - POWER_ON/OFF、RESET、L2_POWER、FW_LOAD/START/STOP 的结构与常量：Escape 码表对这些码恒返返回 EOPNOTSUPP，共享头不放；
 *    结构仍是驱动内部上电、复位与固件启动函数的出参。
 *  - 只有上电路径用的标志 RK3588GPU_F_FORCE、RK3588GPU_F_SKIP_ACPI、RK3588GPU_F_USE_ACPI 与 VOP2 只读窗口的常量。
 *
 * 文本解析：tools\gpudiag.ps1 selftest -Header 逐项对照本头；别名跟到同目录 rk3588gpu_wddm.h 的定义再取字段与取值。
 * 末尾的 C_ASSERT 钉住 gpudiag.ps1 写死的大小与偏移（别名的大小与偏移同样在这里核对）。
 */
#pragma once

#include "rk3588gpu_wddm.h"

#define RK3588GPU_ABI_VERSION      1

/* {D4ABABD3-E6EF-4362-9265-84CBB69CD02A} */
DEFINE_GUID (GUID_DEVINTERFACE_RK3588GPU,
             0xd4ababd3, 0xe6ef, 0x4362, 0x92, 0x65, 0x84, 0xcb, 0xb6, 0x9c, 0xd0, 0x2a);

#define RK3588GPU_DEVICE_NAME      L"\\Device\\rk3588gpu"
#define RK3588GPU_DOS_NAME         L"\\DosDevices\\rk3588gpu"     /* 用户态：\\.\rk3588gpu */

#define RK3588GPU_IOCTL_TYPE       0x8588u      /* unsigned：0x8588 << 16 放不进 int（/W4 下报 C4245） */
#define RK3588GPU_CTL(Function)    CTL_CODE (RK3588GPU_IOCTL_TYPE, (Function), METHOD_BUFFERED, FILE_ANY_ACCESS)

/*                                                    代码         输入                       输出 */
#define IOCTL_RK3588GPU_GET_STATE   RK3588GPU_CTL (0x800)  /* 0x85882000  -                          RK3588GPU_STATE */
#define IOCTL_RK3588GPU_GET_LOG     RK3588GPU_CTL (0x801)  /* 0x85882004  RK3588GPU_LOG_IN           RK3588GPU_LOG_OUT + 文本 */
#define IOCTL_RK3588GPU_READ_REG    RK3588GPU_CTL (0x802)  /* 0x85882008  RK3588GPU_REG_READ_IN      ULONG[Count] */
#define IOCTL_RK3588GPU_WRITE_REG   RK3588GPU_CTL (0x803)  /* 0x8588200C  RK3588GPU_REG_WRITE_IN     RK3588GPU_REG_WRITE_OUT */
#define IOCTL_RK3588GPU_POWER_ON    RK3588GPU_CTL (0x804)  /* 0x85882010  RK3588GPU_POWER_IN         RK3588GPU_POWER_OUT */
#define IOCTL_RK3588GPU_POWER_OFF   RK3588GPU_CTL (0x805)  /* 0x85882014  RK3588GPU_POWER_IN         RK3588GPU_POWER_OUT */
#define IOCTL_RK3588GPU_RESET       RK3588GPU_CTL (0x806)  /* 0x85882018  RK3588GPU_RESET_IN         RK3588GPU_RESET_OUT */
#define IOCTL_RK3588GPU_L2_POWER    RK3588GPU_CTL (0x807)  /* 0x8588201C  RK3588GPU_L2_IN            RK3588GPU_L2_OUT */
#define IOCTL_RK3588GPU_IRQ_TEST    RK3588GPU_CTL (0x808)  /* 0x85882020  RK3588GPU_IRQ_TEST_IN      RK3588GPU_IRQ_TEST_OUT */
#define IOCTL_RK3588GPU_FW_LOAD     RK3588GPU_CTL (0x809)  /* 0x85882024  RK3588GPU_FW_LOAD_IN + image  RK3588GPU_FW_LOAD_OUT */
#define IOCTL_RK3588GPU_FW_START    RK3588GPU_CTL (0x80A)  /* 0x85882028  RK3588GPU_FW_START_IN      RK3588GPU_FW_START_OUT */
#define IOCTL_RK3588GPU_FW_STOP     RK3588GPU_CTL (0x80B)  /* 0x8588202C  RK3588GPU_FW_STOP_IN       RK3588GPU_FW_STOP_OUT */
#define IOCTL_RK3588GPU_FW_UNLOAD   RK3588GPU_CTL (0x80C)  /* 0x85882030  -                          RK3588GPU_RESULT */
#define IOCTL_RK3588GPU_PING        RK3588GPU_CTL (0x80D)  /* 0x85882034  RK3588GPU_PING_IN          RK3588GPU_PING_OUT */
#define IOCTL_RK3588GPU_AS_DUMP     RK3588GPU_CTL (0x80E)  /* 0x85882038  RK3588GPU_AS_DUMP_IN       RK3588GPU_AS_DUMP_OUT */
#define IOCTL_RK3588GPU_MCU_READ    RK3588GPU_CTL (0x80F)  /* 0x8588203C  RK3588GPU_MCU_READ_IN      字节 */
#define IOCTL_RK3588GPU_ACPI_EVAL   RK3588GPU_CTL (0x810)  /* 0x85882040  RK3588GPU_ACPI_EVAL_IN     RK3588GPU_ACPI_EVAL_OUT */
#define IOCTL_RK3588GPU_READ_PHYS   RK3588GPU_CTL (0x811)  /* 0x85882044  RK3588GPU_PHYS_READ_IN     ULONG[Count] */
#define IOCTL_RK3588GPU_WRITE_PHYS  RK3588GPU_CTL (0x812)  /* 0x85882048  RK3588GPU_PHYS_WRITE_IN    RK3588GPU_REG_WRITE_OUT */

/* ---------------------------------------------------------------------------------------------------------------- */
/* 共享头 rk3588gpu_wddm.h 的别名：常量                                                                      */

/* 驱动状态（RK3588GPU_STATE.HwState）。 */
#define RK3588GPU_HW_OFF          RKGPU_ESC_HW_OFF
#define RK3588GPU_HW_ON           RKGPU_ESC_HW_ON
#define RK3588GPU_HW_FW_LOADED    RKGPU_ESC_HW_FW_LOADED
#define RK3588GPU_HW_FW_RUNNING   RKGPU_ESC_HW_FW_RUNNING
#define RK3588GPU_HW_BROKEN       RKGPU_ESC_HW_BROKEN
#define RK3588GPU_HW_OFF_KEPT     RKGPU_ESC_HW_OFF_KEPT

/* 中断索引：_CRS 中 Interrupt 描述符的顺序。 */
#define RK3588GPU_IRQ_JOB         RKGPU_ESC_IRQ_JOB
#define RK3588GPU_IRQ_MMU         RKGPU_ESC_IRQ_MMU
#define RK3588GPU_IRQ_GPU         RKGPU_ESC_IRQ_GPU
#define RK3588GPU_IRQ_COUNT       RKGPU_ESC_IRQ_COUNT

/* 操作停在哪一步（RK3588GPU_RESULT.Step）。 */
#define RK3588GPU_STEP_DONE        RKGPU_ESC_STEP_DONE
#define RK3588GPU_STEP_STATE       RKGPU_ESC_STEP_STATE
#define RK3588GPU_STEP_ACPI        RKGPU_ESC_STEP_ACPI
#define RK3588GPU_STEP_PRECHECK    RKGPU_ESC_STEP_PRECHECK
#define RK3588GPU_STEP_FIRST_READ  RKGPU_ESC_STEP_FIRST_READ
#define RK3588GPU_STEP_RESET       RKGPU_ESC_STEP_RESET
#define RK3588GPU_STEP_L2          RKGPU_ESC_STEP_L2
#define RK3588GPU_STEP_IRQ         RKGPU_ESC_STEP_IRQ
#define RK3588GPU_STEP_FW_PARSE    RKGPU_ESC_STEP_FW_PARSE
#define RK3588GPU_STEP_FW_ALLOC    RKGPU_ESC_STEP_FW_ALLOC
#define RK3588GPU_STEP_FW_MAP      RKGPU_ESC_STEP_FW_MAP
#define RK3588GPU_STEP_AS_ENABLE   RKGPU_ESC_STEP_AS_ENABLE
#define RK3588GPU_STEP_MCU_BOOT    RKGPU_ESC_STEP_MCU_BOOT
#define RK3588GPU_STEP_GLB_IFACE   RKGPU_ESC_STEP_GLB_IFACE
#define RK3588GPU_STEP_PING        RKGPU_ESC_STEP_PING
#define RK3588GPU_STEP_MCU_HALT    RKGPU_ESC_STEP_MCU_HALT

#define RK3588GPU_F_POLL           RKGPU_ESC_F_POLL

#define RK3588GPU_STATE_F_POOL       RKGPU_ESC_STATE_F_POOL
#define RK3588GPU_STATE_F_LIVELOG    RKGPU_ESC_STATE_F_LIVELOG
#define RK3588GPU_STATE_F_ACPI_ON    RKGPU_ESC_STATE_F_ACPI_ON
#define RK3588GPU_STATE_F_LEAKED     RKGPU_ESC_STATE_F_LEAKED
#define RK3588GPU_STATE_F_POOL_WC    RKGPU_ESC_STATE_F_POOL_WC
#define RK3588GPU_STATE_F_PWR_DRIVER RKGPU_ESC_STATE_F_PWR_DRIVER

#define RK3588GPU_REG_READ_MAX     RKGPU_ESC_REG_READ_MAX
#define RK3588GPU_WRITE_F_NO_READ  RKGPU_ESC_WRITE_F_NO_READ
#define RK3588GPU_AS_F_WALK        RKGPU_ESC_AS_F_WALK

#define RK3588GPU_ACPI_MAX_ARGS    RKGPU_ESC_ACPI_MAX_ARGS
#define RK3588GPU_ACPI_MAX_VALUES  RKGPU_ESC_ACPI_MAX_VALUES
#define RK3588GPU_ACPI_TYPE_NONE   RKGPU_ESC_ACPI_TYPE_NONE

#define RK3588GPU_PC_MODE_WARM     RKGPU_ESC_PC_MODE_WARM
#define RK3588GPU_PC_MODE_COLD     RKGPU_ESC_PC_MODE_COLD
#define RK3588GPU_PC_OFF_MS_MAX    RKGPU_ESC_PC_OFF_MS_MAX
#define RK3588GPU_PC_STEP_DONE     RKGPU_ESC_PC_STEP_DONE
#define RK3588GPU_PC_STEP_REFUSED  RKGPU_ESC_PC_STEP_REFUSED
#define RK3588GPU_PC_STEP_SUSPEND  RKGPU_ESC_PC_STEP_SUSPEND
#define RK3588GPU_PC_STEP_RESUME   RKGPU_ESC_PC_STEP_RESUME

#define RK3588GPU_DISP_RESUME_STEP_DONE     RKGPU_ESC_DISP_RESUME_STEP_DONE
#define RK3588GPU_DISP_RESUME_STEP_REFUSED  RKGPU_ESC_DISP_RESUME_STEP_REFUSED
#define RK3588GPU_DISP_RESUME_STEP_SIMULATE RKGPU_ESC_DISP_RESUME_STEP_SIMULATE
#define RK3588GPU_DISP_RESUME_STEP_POWERUP  RKGPU_ESC_DISP_RESUME_STEP_POWERUP

/* ---------------------------------------------------------------------------------------------------------------- */
/* 共享头 rk3588gpu_wddm.h 的别名：结构（字段与含义见共享头）                                              */

typedef rkgpu_esc_result           RK3588GPU_RESULT;           /* 16 每个操作输出的第一个成员 */
typedef rkgpu_esc_irq_info         RK3588GPU_IRQ_INFO;         /* 48 */
typedef rkgpu_esc_state            RK3588GPU_STATE;            /* 328 0x800 GET_STATE */
typedef rkgpu_esc_log_in           RK3588GPU_LOG_IN;           /*  8 0x801 GET_LOG */
typedef rkgpu_esc_log_out          RK3588GPU_LOG_OUT;          /* 16 后跟文本 */
typedef rkgpu_esc_reg_read_in      RK3588GPU_REG_READ_IN;      /*  8 0x802 READ_REG */
typedef rkgpu_esc_reg_write_in     RK3588GPU_REG_WRITE_IN;     /* 16 0x803 WRITE_REG */
typedef rkgpu_esc_reg_write_out    RK3588GPU_REG_WRITE_OUT;    /*  8 WRITE_REG 与 WRITE_PHYS 共用 */
typedef rkgpu_esc_irq_test_in      RK3588GPU_IRQ_TEST_IN;      /*  8 0x808 IRQ_TEST */
typedef rkgpu_esc_irq_test_out     RK3588GPU_IRQ_TEST_OUT;     /* 32 */
typedef rkgpu_esc_ping_in          RK3588GPU_PING_IN;          /*  8 0x80D PING */
typedef rkgpu_esc_ping_out         RK3588GPU_PING_OUT;         /* 32 */
typedef rkgpu_esc_as_dump_in       RK3588GPU_AS_DUMP_IN;       /* 16 0x80E AS_DUMP */
typedef rkgpu_esc_as_dump_out      RK3588GPU_AS_DUMP_OUT;      /* 120 */
typedef rkgpu_esc_mcu_read_in      RK3588GPU_MCU_READ_IN;      /* 16 0x80F MCU_READ */
typedef rkgpu_esc_acpi_eval_in     RK3588GPU_ACPI_EVAL_IN;     /* 48 0x810 ACPI_EVAL */
typedef rkgpu_esc_acpi_eval_out    RK3588GPU_ACPI_EVAL_OUT;    /* 88 */
typedef rkgpu_esc_phys_read_in     RK3588GPU_PHYS_READ_IN;     /* 16 0x811 READ_PHYS */
typedef rkgpu_esc_phys_write_in    RK3588GPU_PHYS_WRITE_IN;    /* 16 0x812 WRITE_PHYS */
typedef rkgpu_esc_power_cycle_in   RK3588GPU_POWER_CYCLE_IN;   /*  8 0x813 POWER_CYCLE */
typedef rkgpu_esc_power_cycle_out  RK3588GPU_POWER_CYCLE_OUT;  /* 80 */
typedef rkgpu_esc_disp_resume_out  RK3588GPU_DISP_RESUME_OUT;  /* 96 0x814 DISP_RESUME */

/* ---------------------------------------------------------------------------------------------------------------- */
/* 只在本头的常量                                                                                                   */

/* 上电路径的标志（RK3588GPU_POWER_IN.Flags；RK3588GPU_F_POLL 见上） */
#define RK3588GPU_F_FORCE         0x00000002  /* POWER_ON：跳过 PMU/CRU 前置检查（可能把总线挂死） */
                                              /* （另外：GPU_ID 等 5 个特征值不符时只警告不失败；GPU_ID 为 0/全 1 仍失败） */
#define RK3588GPU_F_SKIP_ACPI     0x00000004  /* POWER_ON/OFF：不跑任何上电/下电序列（驱动侧 P1～P4 和 ACPI 都不做），
                                                 电源由人用 WRITE_PHYS / ACPI_EVAL 手动处理；POWER_ON 仍做前置检查和 P5 */
#define RK3588GPU_F_USE_ACPI      0x00000008  /* POWER_ON/OFF：改走 SSDT 方法（后备、对照用）：
                                                 上电 CKDV(5)=5 → CLKE=0 → PWON=0；下电 PWOF=0 → CLKD=0xD2 */

/* READ_PHYS 的第三个只读窗口：VOP2 主窗前 RK3588GPU_PHYS_VOP2_BYTES 字节，基址 0xFDD90000（板上 _CRS 的实际映射）。
 * 这个窗口经显示上下文已有的 VOP2 映射读，不另映射；显示没起来（GpuDisplay 与 Vop2Irq 都是 0、Start 失败、或映射长度
 * 不够）时返返回 STATUS_DEVICE_NOT_READY 并写原因。WRITE_PHYS 不接受这个窗口：落在这个窗口的写回 STATUS_ACCESS_DENIED。 */
#define RK3588GPU_PHYS_VOP2_BASE   0xFDD90000ull
#define RK3588GPU_PHYS_VOP2_BYTES  0x2000u

/* ---------------------------------------------------------------------------------------------------------------- */
/* POWER_ON / POWER_OFF                                                                                             */
/* Escape 码表把 POWER_ON/POWER_OFF 与 RESET、L2、FW_* 一起拦掉，恒返返回 EOPNOTSUPP；上电由 StartDevice/D0 bringup 直接   */
/* 走驱动侧序列（GpuOpPowerOn，Flags=0），下面的结构是这些内部函数的入参与出参。                                    */
/* POWER_ON：HwState OFF -> ON。缺省 = 驱动侧 P0 快照 → P1 CLKSEL_CON158 ×3 → P2 GATE_CON66 开门 →  */
/*   P3 PMU 上电 → P4 撤总线空闲 → 前置检查 → P5 读 GPU_ID 等 5 个特征寄存器全对；任一步失败按前置检查的次序退回。   */
/*   F_USE_ACPI 改走 CKDV/CLKE/PWON；F_SKIP_ACPI 不跑序列。结束时三组 INT_CLEAR = ~0、INT_MASK = 0。   */
/* POWER_OFF：任意状态 -> OFF。先按需 HALT/停 MCU、清缓存、AS0 置 UNMAPPED、L2 下电，再反向下电（同上电所走路径）。  */
/*   任一停机步骤失败 -> BROKEN（内存故意不释放、不再访问 GPU 寄存器、不下电）。BROKEN 态下 POWER_OFF       */
/*   只做下电序列（不访问 GPU 寄存器），HwState 保持 BROKEN。                                                         */

typedef struct _RK3588GPU_POWER_IN {
  ULONG    Flags;         /*  0 RK3588GPU_F_SKIP_ACPI, RK3588GPU_F_FORCE, RK3588GPU_F_USE_ACPI */
  ULONG    Reserved;      /*  4 0 */
} RK3588GPU_POWER_IN;     /*  8 */

#define RK3588GPU_ACPI_NOT_CALLED  0xFFFFFFFFFFFFFFFFULL

typedef struct _RK3588GPU_POWER_OUT {
  RK3588GPU_RESULT Result;   /*  0 */
  ULONG64  AcpiResult[4];    /* 16 每个方法按调用顺序返回的 Integer，未调用则为 RK3588GPU_ACPI_NOT_CALLED
                                   （缺省的驱动侧路径全部是 NOT_CALLED）。
                                   POWER_ON + F_USE_ACPI：[0] CKDV(5) [1] CLKE [2] PWON [3] 失败回退时的 PWOF；
                                   POWER_OFF + F_USE_ACPI（或上电走的是 ACPI）：[0] PWOF [1] CLKD */
  ULONG    PmuRepairBefore;  /* 48 操作前的 PMU1 + 0x290 */
  ULONG    PmuRepairAfter;   /* 52 操作后的 ... */
  ULONG    PmuIdleBefore;    /* 56 操作前的 PMU1 + 0x120 */
  ULONG    PmuIdleAfter;     /* 60 操作后的 ... */
  ULONG    GpuId;            /* 64 GPU_ID（POWER_ON；未读则为 0） */
  ULONG    GpuStatus;        /* 68 GPU_STATUS（POWER_ON） */
  ULONG    L2Features;       /* 72 GPU_L2_FEATURES（POWER_ON） */
  ULONG    MmuFeatures;      /* 76 GPU_MMU_FEATURES（POWER_ON） */
  ULONG    AsPresent;        /* 80 GPU_AS_PRESENT（POWER_ON） */
  ULONG    CsfId;            /* 84 GPU_CSF_ID（POWER_ON） */
  ULONG64  ShaderPresent;    /* 88 SHADER_PRESENT（POWER_ON） */
} RK3588GPU_POWER_OUT;       /* 96 */

/* ---------------------------------------------------------------------------------------------------------------- */
/* RESET：Escape 码表恒返返回 EOPNOTSUPP。下面是驱动内部复位函数的行为。                                               */
/* GPU_CMD 软复位（1）或硬复位（2），等 GPU_IRQ_RESET_COMPLETED。要求 HwState 为 ON（MCU 未运行）；              */
/* 结束后 HwState 保持 ON（复位会丢掉 AS0 和 MCU，所以 FW_LOADED 退回 ON）。                                 */
/* （也接受 FW_LOADED：先清 GPU 缓存再复位，成功后释放段内存返回 ON；复位超时则保持原状态，不自动硬复位） */
/* 注意：硬复位（GPU_CMD=0x201）当前没有执行路径；CRU 硬复位是 hw.c 的 GpuCruHardReset，TDR ④ 失败时才用。     */

#define RK3588GPU_RESET_SOFT  1
#define RK3588GPU_RESET_HARD  2

typedef struct _RK3588GPU_RESET_IN {
  ULONG    Type;          /*  0 RK3588GPU_RESET_* */
  ULONG    Flags;         /*  4 RK3588GPU_F_POLL */
  ULONG    TimeoutMs;     /*  8 0 = 默认 100（panthor_gpu.c panthor_gpu_soft_reset） */
  ULONG    Reserved;      /* 12 0 */
} RK3588GPU_RESET_IN;     /* 16 */

typedef struct _RK3588GPU_RESET_OUT {
  RK3588GPU_RESULT Result; /*  0 */
  ULONG    ByIrq;         /* 16 1 = ISR 看到完成，0 = 只靠轮询 INT_RAWSTAT */
  ULONG    GpuRawStat;    /* 20 结束时的 GPU_INT_RAWSTAT */
  ULONG    GpuStatus;     /* 24 结束时的 GPU_STATUS */
  ULONG    Reserved;      /* 28 */
} RK3588GPU_RESET_OUT;    /* 32 */

/* ---------------------------------------------------------------------------------------------------------------- */
/* L2_POWER：对所有存在的 L2 切片做 L2_PWRON / L2_PWROFF，等 L2_PWRTRANS == 0 和 L2_READY。要求 HwState 为 ON。 */

typedef struct _RK3588GPU_L2_IN {
  ULONG    On;            /*  0 1 = 上电，0 = 下电 */
  ULONG    Flags;         /*  4 保留，0 */
  ULONG    TimeoutMs;     /*  8 0 = 默认 20 */
  ULONG    Reserved;      /* 12 0 */
} RK3588GPU_L2_IN;        /* 16 */

typedef struct _RK3588GPU_L2_OUT {
  RK3588GPU_RESULT Result; /*  0 */
  ULONG64  L2Present;     /* 16 L2_PRESENT */
  ULONG64  L2Ready;       /* 24 结束时的 L2_READY */
  ULONG64  L2PwrTrans;    /* 32 结束时的 L2_PWRTRANS */
  ULONG64  ShaderReady;   /* 40 结束时的 SHADER_READY */
} RK3588GPU_L2_OUT;       /* 48 */

/* ---------------------------------------------------------------------------------------------------------------- */
/* FW_LOAD：输入 = RK3588GPU_FW_LOAD_IN 后跟 Size 字节的 mali_csffw.bin。要求 HwState 为 ON。               */
/* 按 panthor_fw.c panthor_fw_load() 的方式解析镜像，把每一节拷进池，建 MCU 页表，     */
/* 并在其上使能 AS0。HwState -> FW_LOADED。                                                            */

#define RK3588GPU_FW_MAX_SIZE      0x00400000  /* 4 MB */
#define RK3588GPU_FW_MAX_SECTIONS  16

typedef struct _RK3588GPU_FW_LOAD_IN {
  ULONG    Size;          /*  0 本头之后镜像的字节数（输入长度 = 16 + Size） */
  ULONG    Flags;         /*  4 保留，0 */
  ULONG64  Reserved;      /*  8 0 */
} RK3588GPU_FW_LOAD_IN;   /* 16 */

typedef struct _RK3588GPU_FW_SECTION {
  ULONG    Flags;         /*  0 镜像中的 CSF_FW_BINARY_IFACE_ENTRY_* */
  ULONG    McuVaStart;    /*  4 va.start */
  ULONG    McuVaEnd;      /*  8 va.end */
  ULONG    DataSize;      /* 12 data.end - data.start（拷贝的字节数；其余为零） */
  ULONG64  Phys;          /* 16 该节第一页的物理地址（0 = 未加载） */
  ULONG    Loaded;        /* 24 1 = 已分配并映射；0 = 跳过（例如 protected-mode 段） */
  ULONG    Reserved;      /* 28 */
} RK3588GPU_FW_SECTION;   /* 32 */

typedef struct _RK3588GPU_FW_LOAD_OUT {
  RK3588GPU_RESULT Result;  /*   0 */
  ULONG    VersionMajor;    /*  16 镜像头 major */
  ULONG    VersionMinor;    /*  20 镜像头 minor */
  ULONG    VersionHash;     /*  24 镜像头 version_hash */
  ULONG    SectionCount;    /*  28 Section[] 中已用的条目数 */
  ULONG64  PtRootPhys;      /*  32 AS0 页表根 */
  ULONG    PoolUsed;        /*  40 加载后池中已用的字节数 */
  ULONG    Reserved;        /*  44 */
  CHAR     BuildInfo[64];   /*  48 "git_sha: " 之后的 build info 元数据（以 NUL 结尾，可为空） */
  RK3588GPU_FW_SECTION Section[RK3588GPU_FW_MAX_SECTIONS]; /* 112 */
} RK3588GPU_FW_LOAD_OUT;    /* 624 */

/* ---------------------------------------------------------------------------------------------------------------- */
/* FW_START：MCU_CONTROL = AUTO，等 JOB_INT_GLOBAL_IF，读全局接口。FW_LOADED -> FW_RUNNING。    */
/*   （再做全局初始化并等 CFG 请求被 ack；version 必须是 0x01050000；L2 没开就先开；MCU 跑过一次后再启动会先清    */
/*    GPU 缓存并把各段重新拷一遍——"慢复位"。任何一步失败都把 MCU 停下返回 FW_LOADED，停不下 -> BROKEN）  */
/* FW_STOP：GLB_HALT -> MCU_STATUS HALT（1 s）-> MCU_CONTROL = DISABLE -> MCU_STATUS_DISABLED（TimeoutMs）。          */
/*   FW_RUNNING -> FW_LOADED；任何一步超时 -> BROKEN。                                                  */
/* FW_UNLOAD：清 GPU 缓存 -> AS0 置 UNMAPPED -> GPU 软复位 -> 释放各段和页表。FW_LOADED -> ON。  */
/*   任何一步超时 -> BROKEN。                                                                                       */

typedef struct _RK3588GPU_FW_START_IN {
  ULONG    Flags;         /*  0 RK3588GPU_F_POLL */
  ULONG    TimeoutMs;     /*  4 0 = 默认 1000（panthor_fw.c panthor_fw_start） */
} RK3588GPU_FW_START_IN;  /*  8 */

typedef struct _RK3588GPU_FW_START_OUT {
  RK3588GPU_RESULT Result; /*  0 */
  ULONG    McuStatus;     /* 16 结束时的 MCU_STATUS */
  ULONG    ByIrq;         /* 20 1 = ISR 看到启动，0 = 只靠轮询 */
  ULONG    JobRawStat;    /* 24 结束时的 JOB_INT_RAWSTAT */
  ULONG    GlbVersion;    /* 28 struct panthor_fw_global_control_iface 的 version */
  ULONG    GlbFeatures;   /* 32 features */
  ULONG    GlbInputVa;    /* 36 input_va */
  ULONG    GlbOutputVa;   /* 40 output_va */
  ULONG    GroupNum;      /* 44 group_num */
  ULONG    GroupStride;   /* 48 group_stride */
  ULONG    PerfcntSize;   /* 52 perfcnt_size */
  ULONG    InstrFeatures; /* 56 instr_features */
  ULONG    Reserved;      /* 60 */
} RK3588GPU_FW_START_OUT; /* 64 */

typedef struct _RK3588GPU_FW_STOP_IN {
  ULONG    Flags;         /*  0 保留，0 */
  ULONG    TimeoutMs;     /*  4 0 = 默认 100（panthor_fw.c panthor_fw_stop） */
} RK3588GPU_FW_STOP_IN;   /*  8 */

typedef struct _RK3588GPU_FW_STOP_OUT {
  RK3588GPU_RESULT Result; /*  0 */
  ULONG    McuStatus;     /* 16 结束时的 MCU_STATUS（0 = 已禁用） */
  ULONG    Reserved;      /* 20 */
} RK3588GPU_FW_STOP_OUT;  /* 24 */

/* ---------------------------------------------------------------------------------------------------------------- */

C_ASSERT (sizeof (RK3588GPU_RESULT) == 16);
C_ASSERT (sizeof (RK3588GPU_IRQ_INFO) == 48);
C_ASSERT (FIELD_OFFSET (RK3588GPU_STATE, HwState) == 40);
C_ASSERT (FIELD_OFFSET (RK3588GPU_STATE, Irq) == 80);
C_ASSERT (FIELD_OFFSET (RK3588GPU_STATE, PoolCpuVa) == 224);
C_ASSERT (FIELD_OFFSET (RK3588GPU_STATE, LogTotal) == 288);
C_ASSERT (sizeof (RK3588GPU_STATE) == 328);
C_ASSERT (sizeof (RK3588GPU_LOG_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_LOG_OUT) == 16);
C_ASSERT (sizeof (RK3588GPU_REG_READ_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_REG_WRITE_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_REG_WRITE_OUT) == 8);
C_ASSERT (sizeof (RK3588GPU_POWER_IN) == 8);
C_ASSERT (FIELD_OFFSET (RK3588GPU_POWER_OUT, GpuId) == 64);
C_ASSERT (sizeof (RK3588GPU_POWER_OUT) == 96);
C_ASSERT (sizeof (RK3588GPU_RESET_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_RESET_OUT) == 32);
C_ASSERT (sizeof (RK3588GPU_L2_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_L2_OUT) == 48);
C_ASSERT (sizeof (RK3588GPU_IRQ_TEST_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_IRQ_TEST_OUT) == 32);
C_ASSERT (sizeof (RK3588GPU_FW_LOAD_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_FW_SECTION) == 32);
C_ASSERT (FIELD_OFFSET (RK3588GPU_FW_LOAD_OUT, BuildInfo) == 48);
C_ASSERT (FIELD_OFFSET (RK3588GPU_FW_LOAD_OUT, Section) == 112);
C_ASSERT (sizeof (RK3588GPU_FW_LOAD_OUT) == 624);
C_ASSERT (sizeof (RK3588GPU_FW_START_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_FW_START_OUT) == 64);
C_ASSERT (sizeof (RK3588GPU_FW_STOP_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_FW_STOP_OUT) == 24);
C_ASSERT (sizeof (RK3588GPU_PING_IN) == 8);
C_ASSERT (sizeof (RK3588GPU_PING_OUT) == 32);
C_ASSERT (sizeof (RK3588GPU_AS_DUMP_IN) == 16);
C_ASSERT (FIELD_OFFSET (RK3588GPU_AS_DUMP_OUT, WalkPte) == 72);
C_ASSERT (sizeof (RK3588GPU_AS_DUMP_OUT) == 120);
C_ASSERT (sizeof (RK3588GPU_MCU_READ_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_ACPI_EVAL_IN) == 48);
C_ASSERT (sizeof (RK3588GPU_ACPI_EVAL_OUT) == 88);
C_ASSERT (sizeof (RK3588GPU_PHYS_READ_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_PHYS_WRITE_IN) == 16);
C_ASSERT (sizeof (RK3588GPU_POWER_CYCLE_IN) == 8);
C_ASSERT (FIELD_OFFSET (RK3588GPU_POWER_CYCLE_OUT, SuspendUs) == 16);
C_ASSERT (FIELD_OFFSET (RK3588GPU_POWER_CYCLE_OUT, HwStateAfterSuspend) == 64);
C_ASSERT (sizeof (RK3588GPU_POWER_CYCLE_OUT) == 80);
C_ASSERT (sizeof (RK3588GPU_DISP_RESUME_OUT) == 96);
C_ASSERT (FIELD_OFFSET (RK3588GPU_DISP_RESUME_OUT, ClassBefore) == 48);
C_ASSERT (FIELD_OFFSET (RK3588GPU_DISP_RESUME_OUT, PrepareStatus) == 88);
