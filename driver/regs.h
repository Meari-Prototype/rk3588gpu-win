// regs.h：GPU（0xFB000000 起）寄存器绝对偏移与位定义、PMU1/CRU 寄存器偏移与写入值、板上期望值与超时。
// 文档：KMD-HW
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
//
// GPU 寄存器照 Linux panthor 的 panthor_gpu_regs.h / panthor_fw_regs.h / panthor_mmu_regs.h
// （GPL-2.0 or MIT，按 MIT 使用；Copyright 2026 ARM Limited. All rights reserved.）改写成**绝对偏移**
// （panthor master 用"组件基址 + 相对偏移"，这里不混用；各寄存器的表见 KMD-HW 的模块文档）。
// PMU/CRU 偏移与写法照 Linux pm-domains.c、clk-rk3588.c 与 TF-A rk3588 pmu.c / rk3588_clk.c。
#pragma once

// ---- MMIO 资源（_CRS；rk3588-base.dtsi gpu@fb000000） ------------------------------------------------------------
#define GPU_MMIO_PHYS                 0xFB000000ull
#define GPU_MMIO_SIZE                 0x00200000u
#define GPU_GSIV_JOB                  124u     // SPI 92
#define GPU_GSIV_MMU                  125u     // SPI 93
#define GPU_GSIV_GPU                  126u     // SPI 94

// ---- GPU 控制（GPU_CONTROL_BASE 0x0，panthor_gpu_regs.h） --------------------------------------------------------
#define GPU_ID                        0x000u
#define GPU_L2_FEATURES               0x004u
#define GPU_CORE_FEATURES             0x008u
#define GPU_TILER_FEATURES            0x00Cu
#define GPU_MEM_FEATURES              0x010u
#define GPU_MMU_FEATURES              0x014u
#define GPU_AS_PRESENT                0x018u
#define GPU_CSF_ID                    0x01Cu
#define GPU_INT_BASE                  0x020u
#define GPU_CMD                       0x030u
#define GPU_STATUS                    0x034u
#define GPU_FAULT_STATUS              0x03Cu
#define GPU_FAULT_ADDR                0x040u   // 64 位
#define GPU_FEATURES                  0x060u   // 64 位，arch 11 起才有，只记录
#define GPU_THREAD_MAX_THREADS        0x0A0u
#define GPU_TEXTURE_FEATURES0         0x0B0u
#define GPU_SHADER_PRESENT            0x100u   // 64 位
#define GPU_TILER_PRESENT             0x110u   // 64 位
#define GPU_L2_PRESENT                0x120u   // 64 位
#define GPU_SHADER_READY              0x140u   // 64 位
#define GPU_TILER_READY               0x150u
#define GPU_L2_READY                  0x160u   // 64 位
#define GPU_L2_PWRON                  0x1A0u   // 64 位，写 1 的位上电
#define GPU_L2_PWROFF                 0x1E0u   // 64 位，写 1 的位下电
#define GPU_SHADER_PWRTRANS           0x200u
#define GPU_L2_PWRTRANS               0x220u   // 64 位，位 = 正在转换
#define GPU_REVID                     0x280u
#define GPU_COHERENCY_FEATURES        0x300u
#define GPU_COHERENCY_PROTOCOL        0x304u
#define   GPU_COHERENCY_NONE          31u      // panthor_gpu.c panthor_gpu_coherency_init()：DT 无 dma-coherent

// GPU 中断位（panthor_gpu_regs.h GPU_IRQ_*）
#define GPU_IRQ_FAULT                 0x00000001u
#define GPU_IRQ_PROTM_FAULT           0x00000002u
#define GPU_IRQ_RESET_COMPLETED       0x00000100u
#define GPU_IRQ_POWER_CHANGED         0x00000200u
#define GPU_IRQ_CLEAN_CACHES_COMPLETED 0x00020000u
// panthor_gpu.c GPU_INTERRUPTS_MASK = FAULT | PROTM_FAULT | RESET_COMPLETED | CLEAN_CACHES_COMPLETED = 0x00020103
#define GPU_INTERRUPTS_MASK           (GPU_IRQ_FAULT | GPU_IRQ_PROTM_FAULT | GPU_IRQ_RESET_COMPLETED | \
                                       GPU_IRQ_CLEAN_CACHES_COMPLETED)
CSF_C_ASSERT(GPU_INTERRUPTS_MASK == 0x00020103u);

// GPU_CMD（panthor_gpu_regs.h GPU_CMD_DEF / GPU_SOFT_RESET / GPU_HARD_RESET / GPU_FLUSH_CACHES）
#define GPU_CMD_DEF(type, payload)    ((type) | ((payload) << 8))
#define GPU_SOFT_RESET                GPU_CMD_DEF(1u, 1u)                 // 0x101
#define GPU_HARD_RESET                GPU_CMD_DEF(1u, 2u)                 // 0x201
#define GPU_CACHE_CLEAN               0x1u
#define GPU_CACHE_INV                 0x2u
#define GPU_FLUSH_CACHES(l2, lsc, oth) GPU_CMD_DEF(4u, ((l2) << 0) | ((lsc) << 4) | ((oth) << 8))
// panthor_mmu.c panthor_mmu_as_disable() 与 panthor_vm_unlock_region()：flush_caches(CLEAN|INV, CLEAN|INV, 0) = 0x00003304。
// 只清理并失效可写的 L2 与 LSC，不失效其它缓存（只读的 L1 缓存）。上游的理由：失效其它缓存会扰乱硬件的刷新消除逻辑，
// 且没有必要——TLB 失效已防止读到别的上下文的数据，只读缓存也不会把脏数据写回已还给系统的页
// [参考: ../ext-src/zink-fault-upstream-20261130/linux-b1bbfb6c0245.patch]
// [参考: ../ext-src/linux-mainline-panthor/drivers/gpu/drm/panthor/panthor_mmu.c:651、:1837]。
// 本驱动所有经 GPU_CMD 的清缓存（地址空间停用、改页表后解锁区域、组挂起、固件与复位路径）都用这一个值。
#define GPU_FLUSH_CLEAN_INV           GPU_FLUSH_CACHES(GPU_CACHE_CLEAN | GPU_CACHE_INV, GPU_CACHE_CLEAN | GPU_CACHE_INV, 0u)
CSF_C_ASSERT(GPU_SOFT_RESET == 0x101u);
CSF_C_ASSERT(GPU_HARD_RESET == 0x201u);
CSF_C_ASSERT(GPU_FLUSH_CLEAN_INV == 0x00003304u);

// ---- 三组中断寄存器（panthor_device.h：+0 RAWSTAT、+4 CLEAR、+8 MASK、+C STAT） --------------------------------
#define INT_RAWSTAT                   0x0u
#define INT_CLEAR                     0x4u
#define INT_MASK                      0x8u
#define INT_STAT                      0xCu
#define JOB_INT_BASE                  0x1000u  // panthor_fw_regs.h
#define MMU_INT_BASE                  0x2000u  // panthor_mmu_regs.h
#define JOB_INT_GLOBAL_IF             0x80000000u
#define JOB_INT_CSG_IF(n)             (1u << (n))   // panthor_fw_regs.h JOB_INT_CSG_IF(x)：CSG 槽 n 的中断
#define MMU_INT_FAULT_MASK            0x0000FFFFu   // panthor_mmu.c panthor_mmu_fault_mask()：低 16 位 = AS n 页错误
// MMU_INT 的第 16～31 位是 AS n 的命令完成（REQ_COMPLETE），不是故障，也不是总线错误
// （panthor_mmu.c panthor_mmu_fault_mask() 的原文注释 "Bits 16 to 31 mean REQ_COMPLETE."）。
// CSF GPU 的总线错误由 GPU_FAULTSTATUS 报告。驱动按 AS_STATUS 轮询等 AS 命令完成，不使用这些位。
#define MMU_INT_CMD_DONE(n)           (1u << ((n) + 16u))
#define MMU_INT_CMD_DONE_MASK         0xFFFF0000u
#define JOB_INT_ALL                   0xFFFFFFFFu   // panthor_fw.c panthor_fw_start()：panthor_job_irq_enable_events(~0)
CSF_C_ASSERT(MMU_INT_CMD_DONE(0) == 0x00010000u && MMU_INT_CMD_DONE(15) == 0x80000000u);
CSF_C_ASSERT((MMU_INT_CMD_DONE_MASK & MMU_INT_FAULT_MASK) == 0u && (MMU_INT_CMD_DONE_MASK | MMU_INT_FAULT_MASK) == 0xFFFFFFFFu);

// ---- MCU（MCU_CONTROL_BASE 0x700，panthor_fw_regs.h） ------------------------------------------------------------
#define MCU_CONTROL                   0x700u
#define   MCU_CONTROL_DISABLE         0u
#define   MCU_CONTROL_ENABLE          1u
#define   MCU_CONTROL_AUTO            2u
#define MCU_STATUS                    0x704u
#define   MCU_STATUS_DISABLED         0u
#define   MCU_STATUS_ENABLED          1u
#define   MCU_STATUS_HALT             2u
#define   MCU_STATUS_FATAL            3u

// ---- CSF 其它 ----------------------------------------------------------------------------------------------------
#define CSF_GPU_LATEST_FLUSH_ID       0x10000u
#define CSF_DOORBELL(n)               (0x80000u + (n) * 0x10000u)        // panthor_fw_regs.h CSF_DOORBELL(i)
#define CSF_GLB_DOORBELL_ID           0u

// ---- 地址空间 AS n（MMU_AS_BASE 0x2400 + n * 0x40，panthor_mmu_regs.h） -------------------------------------------
#define MMU_AS(n)                     (0x2400u + (n) * 0x40u)
#define AS_TRANSTAB(n)                (MMU_AS(n) + 0x00u)  // 64 位
#define AS_MEMATTR(n)                 (MMU_AS(n) + 0x08u)  // 64 位
#define AS_LOCKADDR(n)                (MMU_AS(n) + 0x10u)  // 64 位
#define AS_COMMAND(n)                 (MMU_AS(n) + 0x18u)
#define   AS_COMMAND_NOP              0u
#define   AS_COMMAND_UPDATE           1u
#define AS_FAULTSTATUS(n)             (MMU_AS(n) + 0x1Cu)
#define AS_FAULTADDRESS(n)            (MMU_AS(n) + 0x20u)  // 64 位
#define AS_STATUS(n)                  (MMU_AS(n) + 0x28u)
#define   AS_STATUS_AS_ACTIVE         0x1u
#define AS_TRANSCFG(n)                (MMU_AS(n) + 0x30u)  // 64 位
#define AS_FAULTEXTRA(n)              (MMU_AS(n) + 0x38u)  // 64 位
#define GPU_AS_COUNT                  8u                   // AS_PRESENT = 0xFF
CSF_C_ASSERT(AS_TRANSTAB(0) == 0x2400u && AS_COMMAND(0) == 0x2418u && AS_STATUS(0) == 0x2428u && AS_TRANSCFG(0) == 0x2430u);

// ---- 开发板期望值（开发板实测；上电与 IRQ_TEST 的判据） ------------------------------------------------------------------
#define GPU_EXPECT_ID                 0xA8670005u   // Mali-G610 r0p0 status 5，arch 10.8
#define GPU_EXPECT_L2_FEATURES        0x07120306u
#define GPU_EXPECT_MEM_FEATURES       0x00000301u
#define GPU_EXPECT_AS_PRESENT         0x000000FFu
#define GPU_EXPECT_SHADER_PRESENT     0x0000000000050005ull

// ---- 超时（来源：panthor 函数，单位注明） ------------------------------------------------------------------------
#define GPU_TIMEOUT_RESET_MS          100u     // panthor_gpu.c panthor_gpu_soft_reset()：msecs_to_jiffies(100)
#define GPU_TIMEOUT_FLUSH_MS          100u     // panthor_gpu.c panthor_gpu_flush_caches()：msecs_to_jiffies(100)
#define GPU_TIMEOUT_L2_US             20000u   // panthor_gpu.c panthor_gpu_l2_power_on()/_off()：20000 us
#define GPU_TIMEOUT_AS_US             100000u  // panthor_mmu.c wait_ready()：100000 us，每 10 us
#define GPU_TIMEOUT_MCU_BOOT_MS       1000u    // panthor_fw.c panthor_fw_start()：msecs_to_jiffies(1000)
#define GPU_TIMEOUT_MCU_HALT_US       1000000u // panthor_fw.c MCU_HALT_TIMEOUT_US（1 s）
#define GPU_TIMEOUT_MCU_DISABLE_MS    100u     // panthor_fw.c panthor_fw_stop()：100000 us
#define GPU_TIMEOUT_PING_MS           100u     // panthor_fw.c panthor_fw_ping_work()：glb_wait_acks(..., 100)
#define GPU_TIMEOUT_CFG_ACK_MS        100u     // 等 CFG 请求被 ack 的超时
#define GPU_TIMEOUT_IRQ_TEST_MS       500u     // kbase IRQ_TEST_TIMEOUT

// =================================================================================================================
// PMU1（Linux 叫 PMU，TF-A 叫 PMU2；0xFD8D8000，常开域；rk3588-base.dtsi power-management@fd8d8000，reg 长 0x400）
// GPU 域：pm-domains.c DOMAIN_RK3588("gpu", 0x0, BIT(0), 0, 0x0, 0, BIT(1), 0x0, BIT(0), BIT(0), ...)，偏移见 rk3588_pmu
#define PMU1_PHYS                     0xFD8D8000ull
#define PMU1_WINDOW                   0x400u   // READ_PHYS/WRITE_PHYS 窗口
#define PMU1_MAP_SIZE                 0x1000u
#define PMU_BUS_IDLE_SFTCON0          0x10Cu   // req_offset：bit0 = 1 请求 GPU 总线空闲；高 16 位写使能
#define PMU_BUS_IDLE_ACK0             0x118u   // ack_offset：bit0
#define PMU_BUS_IDLE_ST0              0x120u   // idle_offset：bit0 = 1 已空闲
#define PMU_PWR_GATE_SFTCON0          0x14Cu   // pwr_offset：bit0 1 = 断电，0 = 上电；高 16 位写使能
#define PMU_PWR_GATE_ST0              0x180u   // bit0 = 1 断电（Linux 不用它判 GPU，只记日志）
#define PMU_BISR_STATUS4              0x290u   // repair_status_offset：GPU 用 bit1 判上电完成
#define   PMU_GPU_BIT                 0x1u
#define   PMU_GPU_REPAIR_BIT          0x2u
// 写值（直写，不读改写：高 16 位是写使能，只改 GPU 那一位）
#define PMU_IDLE_REQUEST              0x00010001u
#define PMU_IDLE_RELEASE              0x00010000u
#define PMU_PWR_OFF                   0x00010001u
#define PMU_PWR_ON                    0x00010000u
// pm-domains.c：rockchip_pmu_set_idle_request / rockchip_do_pmu_set_power_domain 用
// readx_poll_timeout_atomic(..., 0, 10000) → 10 ms；每 1 us 读一次
#define PMU_TIMEOUT_US                10000u

// =================================================================================================================
// CRU（0xFD7C0000，常开域；rk3588-base.dtsi clock-controller@fd7c0000；READ/WRITE_PHYS 只开放前 4 KB）
#define CRU_PHYS                      0xFD7C0000ull
#define CRU_WINDOW                    0x1000u
#define CRU_MAP_SIZE                  0x1000u
#define CRU_CPLL_CON0                 0x1A0u   // RK3588_PLL_CON(104)（clk-rk3588.c:666-668）；[9:0] m
#define CRU_CPLL_CON1                 0x1A4u   // [5:0] p，[8:6] s，bit13 掉电
#define CRU_CPLL_CON2                 0x1A8u   // [15:0] k（小数）
#define CRU_GPLL_CON0                 0x1C0u
#define CRU_GPLL_CON1                 0x1C4u
#define CRU_MODE_CON0                 0x280u   // RK3588_MODE_CON0；[9:8] CPLL 模式（1 = PLL），[3:2] GPLL 模式
#define CRU_CLKSEL_CON158             0x578u   // [4:0] clk_gpu_src 分频 ÷(n+1)，[7:5] 源（0 GPLL、1 CPLL），bit14 1 = PVTPLL 路径
#define CRU_CLKSEL_CON159             0x57Cu   // [4:0] clk_gpu_stacks 分频（读出来记日志，不改）
#define CRU_CLKSEL_CON160             0x580u
#define CRU_CLKSEL_CON161             0x584u
#define CRU_GATE_CON16                0x840u   // bit11 pclk_mailbox0（ASL SCMI 门铃寄存器要它，第 0 段不用 SCMI）
#define CRU_GATE_CON66                0x908u   // bit1 clk_gpu_src，bit4 clk_gpu，bit6 coregroup，bit7 stacks（1 = 门关）
#define CRU_GATE_CON67                0x90Cu   // bit2 PCLK_GPU_GRF，bit3 CLK_GPU_PVTPLL
#define CRU_SOFTRST_CON66             0xB08u
#define CRU_SOFTRST_CON67             0xB0Cu
// hiword 写法（高 16 位写使能），三笔写与 BL31 clk_gpu_set_rate() 相同（TF-A rk3588_clk.c:990-998）：
// 分频、选源、最后切普通路径。分频与源按 gpuclk.h 的表（GpuClockMHz），分频与选源的先后见 gpuclk.h GpuClkDivFirst
#define CRU_SEL158_DIV(d)             (0x001F0000u | ((d) & 0x1Fu))         // [4:0] 分频 ÷(d+1)
#define CRU_SEL158_MUX(m)             (0x00E00000u | (((m) & 7u) << 5))     // [7:5] 源
#define CRU_SEL158_NORMAL_PATH        0x40000000u   // bit14 = 0
#define CRU_SEL158_CHECK_MASK         0x000040FFu   // 读回 & 0x40FF == CRU_SEL158_WANT(源, 分频)（bit14 = 0）
#define CRU_SEL158_WANT(m, d)         ((((m) & 7u) << 5) | ((d) & 0x1Fu))
#define CRU_SEL158_CHECK_WANT         0x00000005u   // ACPI CKDV(5) 路径（acpi.c）：GPLL/6 = 198 MHz
CSF_C_ASSERT(CRU_SEL158_DIV(5) == 0x001F0005u && CRU_SEL158_MUX(0) == 0x00E00000u && CRU_SEL158_MUX(1) == 0x00E00020u);
CSF_C_ASSERT(CRU_SEL158_WANT(0, 5) == CRU_SEL158_CHECK_WANT);
// P2：clk-rk3588.c GFLAGS = HIWORD_MASK | SET_TO_DISABLE；开 bit1/4/6/7 = 0x00D20000，关 = 0x00D200D2
#define CRU_GATE66_GPU_BITS           0x000000D2u
#define CRU_GATE66_OPEN               0x00D20000u
#define CRU_GATE66_CLOSE              0x00D200D2u
#define CRU_GATE66_CHECK_MASK         0x00007FDAu   // bit1/3/4/6/7/8..14 全 0 = 全开（bit2 两种状态都是 1，不看）
#define CRU_GATE66_STRAY_MASK         0x00007F08u   // bit3、bit8..14：Linux 不管、开发板实测为 0；若是 1 就单独打开
#define CRU_GATE67_CHECK_MASK         0x0000000Cu   // bit2/3 = 0
// 频率估算：bit14 = 0 时 [1188, 1500, 786, 850, 702][mux] / (div + 1) MHz（PLL 频率取自开发板 clk_summary）

// =================================================================================================================
// TSADC（0xFEC00000，常开域；驱动只读 GPU 通道，不写任何 TSADC 寄存器）
// 固件开机时已启动自动采样（docs/kmd/power/thermal/platform.md 的"固件对 TSADC 的设置"），驱动只核对两项再读 DATA(5)。
// Linux drivers/thermal/rockchip_thermal.c：AUTO_CON 0x04、AUTO_SRC_CON 0x0C、DATA(n) 0x2C + 4n，低 9 位有效。
#define TSADC_PHYS                    0xFEC00000ull
#define TSADC_MAP_SIZE                0x1000u
#define TSADC_AUTO_CON                0x004u   // bit0 = 1 自动采样已开启
#define TSADC_AUTO_SRC_CON            0x00Cu   // bit n = 1 通道 n 参与自动采样
#define TSADC_DATA_BASE               0x02Cu
#define TSADC_GPU_CHAN                5u       // GPU 通道（rk3588-base.dtsi:3186-3189）
#define TSADC_GPU_DATA                (TSADC_DATA_BASE + 4u * TSADC_GPU_CHAN)   // 0x40
#define TSADC_AUTO_ON                 0x0001u                       // AUTO_CON bit0
#define TSADC_AUTO_SRC_GPU            (1u << TSADC_GPU_CHAN)        // AUTO_SRC_CON bit5
#define TSADC_DATA_MASK               0x01FFu                       // 码值低 9 位有效
CSF_C_ASSERT(TSADC_GPU_DATA == 0x40u && TSADC_AUTO_SRC_GPU == 0x20u);
