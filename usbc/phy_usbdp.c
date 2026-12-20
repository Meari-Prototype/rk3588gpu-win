// phy_usbdp.c：组合 PHY0——映射、只读探测与接管固件状态，按插头方向与引脚分配切换通道（带 USB 保护的重新
// 初始化），DP 侧的上电、速率与摆幅，HPD 模拟位。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：DPA-TC-PHY
//
// 本文件的前一半对应设计文档的 DPA-TC-PHY-PROBE 一节：探测只读，不写任何寄存器，判定结果记进日志与诊断状态。
// 后一半是写入，见文件中部的说明。PHY 通道的用途、模式与方向的换算在 usbc/phy_calc.h（主机单测也用它）。
// 读前核对不能省：块在时钟关闭或复位中时读它的寄存器可能使总线停止响应，因此时钟门关、APB 复位中、PD_VO0
// 未上电时一律不读，并把原因与当时的读数写进日志。寄存器、位与前提见 docs/external/rk3588-usbdp-phy/README.md。
#include <ntddk.h>
#include <wdf.h>

#include "usbc.h"

// 除 _CRS 里的 PHY 本体之外要读的块。CRU 常开，PMU1 在 PMIC 侧，USBDPPHY GRF 与 USB GRF 未查到时钟门控，
// 固件与 Linux 都直接访问；只有 VO0 GRF 属于 PD_VO0，要先核对电源域与其时钟门。各映射一页。
#define USBC_PHY_CRU_ADDRESS       0xFD7C0000u
#define USBC_PHY_PMU1_ADDRESS      0xFD8D8000u
#define USBC_PHY_USBDP_GRF_ADDRESS 0xFD5C8000u
#define USBC_PHY_USB_GRF_ADDRESS   0xFD5AC000u
#define USBC_PHY_VO0_GRF_ADDRESS   0xFD5A6000u
#define USBC_PHY_FIXED_SIZE        0x1000u

// 相对各块基址的偏移。PHY 本体的偏移相对 _CRS 的基址，PMA 在 +0x8000。
#define USBC_PHY_OFF_GATE_CON02     0x0808u
#define USBC_PHY_OFF_GATE_CON72     0x0920u
#define USBC_PHY_OFF_GATE_CON55     0x08DCu
#define USBC_PHY_OFF_SOFTRST_CON02  0x0A08u
#define USBC_PHY_OFF_SOFTRST_CON72  0x0B20u
#define USBC_PHY_OFF_PMU1_STATUS    0x0290u
#define USBC_PHY_OFF_PMA            0x8000u
#define USBC_PHY_OFF_PMA_LANE_MUX   0x0288u
#define USBC_PHY_OFF_PMA_DP_LINK    0x028Cu
#define USBC_PHY_OFF_PMA_SSC_EN     0x02D0u
#define USBC_PHY_OFF_PMA_LCPLL      0x0350u
#define USBC_PHY_OFF_PMA_ROPLL      0x0354u
#define USBC_PHY_OFF_PMA_DP_RSTN    0x038Cu
#define USBC_PHY_OFF_PMA_CDR_LANE0  0x0B84u
#define USBC_PHY_OFF_PMA_CDR_LANE2  0x1B84u
#define USBC_PHY_OFF_USBDP_GRF      0x0004u
#define USBC_PHY_OFF_USB_GRF        0x001Cu
#define USBC_PHY_OFF_VO0_GRF        0x0000u

// _CRS 给的窗口至少要覆盖整个 PMA 寄存器区（+0x8000 起，长 0x20DC）：初始化序列写到 PMA 的 0x20D4。窗口短了
// 会访问未映射的页，因此映射之前先核对长度。
#define USBC_PHY_PMA_SIZE           0x20DCu
#define USBC_PHY_WINDOW_NEEDED      (USBC_PHY_OFF_PMA + USBC_PHY_PMA_SIZE)

// 读一个 32 位寄存器。这几个块都是 32 位寄存器口。
static uint32_t
UsbcPhyRead (PVOID Base, uint32_t Offset)
{
  return (uint32_t)READ_REGISTER_ULONG((PULONG)((PUCHAR)Base + Offset));
}

static PVOID
UsbcPhyMapFixed (USBC_DEVICE *Ctx, uint32_t Address, const char *Name)
{
  PHYSICAL_ADDRESS physical;
  PVOID base;

  physical.QuadPart = Address;
  base = MmMapIoSpace(physical, USBC_PHY_FIXED_SIZE, MmNonCached);
  if (base == NULL) {
    UsbcLog(Ctx, "W phy: map failed (block %s at 0x%08X)", Name, Address);
  }
  return base;
}

// 撤掉全部映射。释放硬件资源的路径与映射中途失败的路径都走这里。调用方须已持有 PhyLock：GPU 内核驱动经接口表
// 的调用不经过框架的电源管理，释放硬件资源时也可能正持 PhyLock 访问 PHY，不持锁撤映射会把它用着的地址撤掉。
void
UsbcPhyUnmap (USBC_DEVICE *Ctx)
{
  if (Ctx->PhyMap.Mem != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.Mem, Ctx->PhyLength);
    Ctx->PhyMap.Mem = NULL;
  }
  if (Ctx->PhyMap.Cru != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.Cru, USBC_PHY_FIXED_SIZE);
    Ctx->PhyMap.Cru = NULL;
  }
  if (Ctx->PhyMap.Pmu1 != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.Pmu1, USBC_PHY_FIXED_SIZE);
    Ctx->PhyMap.Pmu1 = NULL;
  }
  if (Ctx->PhyMap.UsbdpGrf != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.UsbdpGrf, USBC_PHY_FIXED_SIZE);
    Ctx->PhyMap.UsbdpGrf = NULL;
  }
  if (Ctx->PhyMap.UsbGrf != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.UsbGrf, USBC_PHY_FIXED_SIZE);
    Ctx->PhyMap.UsbGrf = NULL;
  }
  if (Ctx->PhyMap.Vo0Grf != NULL) {
    MmUnmapIoSpace(Ctx->PhyMap.Vo0Grf, USBC_PHY_FIXED_SIZE);
    Ctx->PhyMap.Vo0Grf = NULL;
  }
  Ctx->Phy.DpAllowed = 0;
  Ctx->PhyMapped = 0;
}

// 映射 PHY 本体与五个固定块，已映射时什么也不做。缺一块时撤掉已映射的，返回失败：只读探测宁可什么都不读，
// 也不在缺块时给出半份读数。窗口短于 PMA 最后一个寄存器时同样返回失败，一个寄存器也不读。
// 失败的原因与块各写一行，次数记在 USBC_STATE.PhyMapFailures。
// 进入 D0 与取 PHY 快照这两个入口可能同时到这里，因此全程持 PhyLock：映射只能做一次，第二次直接返回。
// 设备已释放硬件资源（DeviceState 不是 STARTED）时不映射：释放时在同一把锁内先置 STOPPED、再撤映射，之后
// 经接口表到来的调用不能把映射重新建起来。
NTSTATUS
UsbcPhyMap (USBC_DEVICE *Ctx)
{
  if (Ctx->PhyLength == 0) {
    // _CRS 里没有内存资源：资源分类已经失败，这里没有可映射的窗口。
    UsbcLog(Ctx, "W phy: probe skipped (no memory resource)");
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  if (Ctx->DeviceState != USBC_DEVICE_STARTED) {
    UsbcLog(Ctx, "W phy: map refused (device state %u, hardware released)", Ctx->DeviceState);
    WdfWaitLockRelease(Ctx->PhyLock);
    return STATUS_DEVICE_NOT_READY;
  }
  if (Ctx->PhyMapped != 0) {
    WdfWaitLockRelease(Ctx->PhyLock);
    return STATUS_SUCCESS;
  }

  if (Ctx->PhyLength < USBC_PHY_WINDOW_NEEDED) {
    // 窗口长度由固件下发的 _CRS 决定。短于 PMA 最后一个寄存器时按映射失败处理：不映射，一个寄存器也不读。
    Ctx->PhyMapFailures++;
    UsbcLog(Ctx, "W phy: window too short (len 0x%X, need 0x%X)", Ctx->PhyLength, USBC_PHY_WINDOW_NEEDED);
    WdfWaitLockRelease(Ctx->PhyLock);
    return STATUS_DEVICE_CONFIGURATION_ERROR;
  }

  if (Ctx->PhyMap.Mem == NULL) {
    Ctx->PhyMap.Mem = MmMapIoSpace(Ctx->PhyPhysical, Ctx->PhyLength, MmNonCached);
    if (Ctx->PhyMap.Mem == NULL) {
      Ctx->PhyMapFailures++;
      UsbcLog(Ctx, "W phy: map failed (block phy at 0x%08X, len 0x%X)",
              Ctx->PhyPhysical.LowPart, Ctx->PhyLength);
    }
  }
  if (Ctx->PhyMap.Cru == NULL) {
    Ctx->PhyMap.Cru = UsbcPhyMapFixed(Ctx, USBC_PHY_CRU_ADDRESS, "cru");
    if (Ctx->PhyMap.Cru == NULL) {
      Ctx->PhyMapFailures++;
    }
  }
  if (Ctx->PhyMap.Pmu1 == NULL) {
    Ctx->PhyMap.Pmu1 = UsbcPhyMapFixed(Ctx, USBC_PHY_PMU1_ADDRESS, "pmu1");
    if (Ctx->PhyMap.Pmu1 == NULL) {
      Ctx->PhyMapFailures++;
    }
  }
  if (Ctx->PhyMap.UsbdpGrf == NULL) {
    Ctx->PhyMap.UsbdpGrf = UsbcPhyMapFixed(Ctx, USBC_PHY_USBDP_GRF_ADDRESS, "usbdpphy-grf");
    if (Ctx->PhyMap.UsbdpGrf == NULL) {
      Ctx->PhyMapFailures++;
    }
  }
  if (Ctx->PhyMap.UsbGrf == NULL) {
    Ctx->PhyMap.UsbGrf = UsbcPhyMapFixed(Ctx, USBC_PHY_USB_GRF_ADDRESS, "usb-grf");
    if (Ctx->PhyMap.UsbGrf == NULL) {
      Ctx->PhyMapFailures++;
    }
  }
  if (Ctx->PhyMap.Vo0Grf == NULL) {
    Ctx->PhyMap.Vo0Grf = UsbcPhyMapFixed(Ctx, USBC_PHY_VO0_GRF_ADDRESS, "vo0-grf");
    if (Ctx->PhyMap.Vo0Grf == NULL) {
      Ctx->PhyMapFailures++;
    }
  }

  if (Ctx->PhyMap.Mem == NULL || Ctx->PhyMap.Cru == NULL || Ctx->PhyMap.Pmu1 == NULL ||
      Ctx->PhyMap.UsbdpGrf == NULL || Ctx->PhyMap.UsbGrf == NULL || Ctx->PhyMap.Vo0Grf == NULL) {
    UsbcPhyUnmap(Ctx);
    UsbcLog(Ctx, "W phy: probe skipped (blocks not mapped)");
    WdfWaitLockRelease(Ctx->PhyLock);
    return STATUS_INSUFFICIENT_RESOURCES;
  }

  Ctx->PhyMapped = 1;
  UsbcLog(Ctx, "I phy: mapped (phy 0x%08X len 0x%X, cru pmu1 usbdpphy-grf usb-grf vo0-grf)",
          Ctx->PhyPhysical.LowPart, Ctx->PhyLength);
  WdfWaitLockRelease(Ctx->PhyLock);
  return STATUS_SUCCESS;
}

// 读 17 个寄存器并解码。返回成功表示映射与解码都完成；无论成功与否，能读的块都已读。
NTSTATUS
UsbcPhyProbe (USBC_DEVICE *Ctx, USBC_PHY_SNAPSHOT *Snapshot)
{
  uint32_t pmaSkip;
  uint32_t vo0Skip;
  uint32_t index;
  uint32_t valid = 0;
  NTSTATUS status;

  RtlZeroMemory(Snapshot, sizeof(*Snapshot));
  Snapshot->Size = (uint32_t)sizeof(*Snapshot);
  Snapshot->Version = USBC_PHY_VERSION;

  status = UsbcPhyMap(Ctx);
  if (!NT_SUCCESS(status)) {
    // 映射没建立时没有解出方向。写 unknown 而不是留在 0（0 是"正插"），避免把没读到当成正插：诊断状态里的
    // "phy last:" 与日志给出的是 unknown，不是 normal。
    Snapshot->SkippedMask = USBC_PHY_SKIP_MAP;
    Snapshot->Decoded.Direction = USBC_PHY_FLIP_UNKNOWN;
    Ctx->PhyDirection = USBC_PHY_FLIP_UNKNOWN;
    Ctx->PhyProbes++;
    return status;
  }
  Snapshot->Mapped = 1;
  Ctx->PhyProbes++;

  // 读数全程持 PhyLock：重新初始化期间 PMA 的 APB 在复位中，探测不能插在中间读。
  WdfWaitLockAcquire(Ctx->PhyLock, NULL);

  // CRU 与 PMU1 没有时钟门控，先读它们，再决定后面两个块能不能读。
  Snapshot->Raw[USBC_PHY_RAW_GATE_CON02] = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON02);
  Snapshot->Raw[USBC_PHY_RAW_GATE_CON72] = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON72);
  Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON02] = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02);
  Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON72] = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON72);
  Snapshot->Raw[USBC_PHY_RAW_GATE_CON55] = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON55);
  Snapshot->Raw[USBC_PHY_RAW_PMU1_STATUS] = UsbcPhyRead(Ctx->PhyMap.Pmu1, USBC_PHY_OFF_PMU1_STATUS);
  valid |= (1u << USBC_PHY_RAW_GATE_CON02) | (1u << USBC_PHY_RAW_GATE_CON72) |
           (1u << USBC_PHY_RAW_SOFTRST_CON02) | (1u << USBC_PHY_RAW_SOFTRST_CON72) |
           (1u << USBC_PHY_RAW_GATE_CON55) | (1u << USBC_PHY_RAW_PMU1_STATUS);

  // PMA：两个时钟门都开、pma_apb 与 pcs_apb 都已放开时才读。不满足时一个都不读，原因与当时的两组读数写进日志。
  pmaSkip = UsbcPhyPmaSkipReason(Snapshot->Raw[USBC_PHY_RAW_GATE_CON02],
                                 Snapshot->Raw[USBC_PHY_RAW_GATE_CON72],
                                 Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON02],
                                 Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON72]);
  if (pmaSkip == 0) {
    Snapshot->Raw[USBC_PHY_RAW_PMA_LANE_MUX] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_LANE_MUX);
    Snapshot->Raw[USBC_PHY_RAW_PMA_DP_LINK] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_DP_LINK);
    Snapshot->Raw[USBC_PHY_RAW_PMA_SSC_EN] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_SSC_EN);
    Snapshot->Raw[USBC_PHY_RAW_PMA_LCPLL] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_LCPLL);
    Snapshot->Raw[USBC_PHY_RAW_PMA_ROPLL] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_ROPLL);
    Snapshot->Raw[USBC_PHY_RAW_PMA_DP_RSTN] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_DP_RSTN);
    Snapshot->Raw[USBC_PHY_RAW_PMA_CDR_LANE0] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_CDR_LANE0);
    Snapshot->Raw[USBC_PHY_RAW_PMA_CDR_LANE2] = UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + USBC_PHY_OFF_PMA_CDR_LANE2);
    valid |= (1u << USBC_PHY_RAW_PMA_LANE_MUX) | (1u << USBC_PHY_RAW_PMA_DP_LINK) |
             (1u << USBC_PHY_RAW_PMA_SSC_EN) | (1u << USBC_PHY_RAW_PMA_LCPLL) |
             (1u << USBC_PHY_RAW_PMA_ROPLL) | (1u << USBC_PHY_RAW_PMA_DP_RSTN) |
             (1u << USBC_PHY_RAW_PMA_CDR_LANE0) | (1u << USBC_PHY_RAW_PMA_CDR_LANE2);
  } else {
    Ctx->PhySkippedPma++;
    if ((pmaSkip & USBC_PHY_SKIP_PMA_GATE) != 0) {
      UsbcLog(Ctx, "W phy: pma not read (clock gate closed, gate_con02 0x%08X gate_con72 0x%08X)",
              Snapshot->Raw[USBC_PHY_RAW_GATE_CON02], Snapshot->Raw[USBC_PHY_RAW_GATE_CON72]);
    }
    if ((pmaSkip & USBC_PHY_SKIP_PMA_RESET) != 0) {
      UsbcLog(Ctx, "W phy: pma not read (apb reset asserted, softrst_con02 0x%08X softrst_con72 0x%08X)",
              Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON02], Snapshot->Raw[USBC_PHY_RAW_SOFTRST_CON72]);
    }
  }

  // USBDPPHY GRF 与 USB GRF：未查到时钟门控，固件与 Linux 都直接访问。读 +0x0004 与 +0x001C 两个字。
  Snapshot->Raw[USBC_PHY_RAW_USBDP_GRF] = UsbcPhyRead(Ctx->PhyMap.UsbdpGrf, USBC_PHY_OFF_USBDP_GRF);
  Snapshot->Raw[USBC_PHY_RAW_USB_GRF] = UsbcPhyRead(Ctx->PhyMap.UsbGrf, USBC_PHY_OFF_USB_GRF);
  valid |= (1u << USBC_PHY_RAW_USBDP_GRF) | (1u << USBC_PHY_RAW_USB_GRF);

  // VO0 GRF：PD_VO0 已上电、pclk_vo0grf 的门开时才读。不满足时原因与当时的读数写进日志。
  vo0Skip = UsbcPhyVo0SkipReason(Snapshot->Raw[USBC_PHY_RAW_PMU1_STATUS],
                                 Snapshot->Raw[USBC_PHY_RAW_GATE_CON55]);
  if (vo0Skip == 0) {
    Snapshot->Raw[USBC_PHY_RAW_VO0_GRF] = UsbcPhyRead(Ctx->PhyMap.Vo0Grf, USBC_PHY_OFF_VO0_GRF);
    valid |= (1u << USBC_PHY_RAW_VO0_GRF);
  } else {
    Ctx->PhySkippedVo0++;
    if ((vo0Skip & USBC_PHY_SKIP_VO0_POWER) != 0) {
      UsbcLog(Ctx, "W phy: vo0 grf not read (pd_vo0 off, pmu1 status 0x%08X)",
              Snapshot->Raw[USBC_PHY_RAW_PMU1_STATUS]);
    }
    if ((vo0Skip & USBC_PHY_SKIP_VO0_GATE) != 0) {
      UsbcLog(Ctx, "W phy: vo0 grf not read (pclk_vo0grf gate closed, gate_con55 0x%08X)",
              Snapshot->Raw[USBC_PHY_RAW_GATE_CON55]);
    }
  }

  Snapshot->ValidMask = valid;
  Snapshot->SkippedMask = pmaSkip | vo0Skip;
  for (index = 0; index < USBC_PHY_RAW_COUNT; index++) {
    if ((valid & (1u << index)) != 0) {
      Snapshot->ReadCount++;
    }
  }

  UsbcPhyDecode(valid, Snapshot->Raw, &Snapshot->Decoded, &Snapshot->DecodedMask);

  Ctx->PhyMode = Snapshot->Decoded.Mode;
  Ctx->PhyDirection = Snapshot->Decoded.Direction;
  Ctx->PhyDpLanes = Snapshot->Decoded.DpLanes;
  Ctx->PhyLcpllLocked = Snapshot->Decoded.LcpllLocked;
  Ctx->PhyRopllLocked = Snapshot->Decoded.RopllLocked;
  Ctx->PhySuperSpeedPort = Snapshot->Decoded.SuperSpeedPort;

  UsbcLog(Ctx, "I phy: probe (mode %s, %s, %u dp lanes, lcpll %s, ropll %s, superspeed %s)",
          UsbcPhyModeName(Snapshot->Decoded.Mode), UsbcPhyDirectionName(Snapshot->Decoded.Direction),
          Snapshot->Decoded.DpLanes, UsbcPhyLockName(Snapshot->Decoded.LcpllLocked),
          UsbcPhyLockName(Snapshot->Decoded.RopllLocked),
          UsbcPhySuperSpeedName(Snapshot->Decoded.SuperSpeedPort));

  if (Snapshot->Decoded.ReuseFirmware != 0) {
    Ctx->PhyReuseFirmware++;
    UsbcLog(Ctx, "I phy: firmware state reused (usbdp2, normal, lcpll locked)");
  } else {
    // 判定的三个依据写进日志：模式、方向、LCPLL。PMA 没读到时这三个都是 0，原因由上面的行给出。
    UsbcLog(Ctx, "W phy: firmware state not reused (mode %s, %s, lcpll %s)",
            UsbcPhyModeName(Snapshot->Decoded.Mode), UsbcPhyDirectionName(Snapshot->Decoded.Direction),
            UsbcPhyLockName(Snapshot->Decoded.LcpllLocked));
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return STATUS_SUCCESS;
}

// ---- 写入：方向、模式与 DP 侧 ---------------------------------------------------------------------------------------
// 以下对应设计文档的 DPA-TC-PHY-ORIEN、DPA-TC-PHY-MODE 与 DPA-TC-PHY-DP。只有本文件写 PHY0 的 PMA、
// USBDPPHY GRF、USB GRF 的 usb3otg0_cfg、VO0 GRF 里 PHY0 的一字与 PHY0 的五个复位；GRF 与 CRU 都按高 16 位
// 写使能的方式写，不做读改写，与 GPU 内核驱动对同一块的写入互不干扰。全部在 PASSIVE_LEVEL、持 PhyLock。

// 高 16 位写使能：写值 = (掩码 << 16) | 值。
#define USBC_PHY_WM16(Mask, Value)  ((((uint32_t)(Mask)) << 16) | ((uint32_t)(Value)))

// SOFTRST_CON02 里 PHY0 的四个复位。
#define USBC_PHY_SOFTRST02_ALL  (USBC_PHY_SOFTRST_INIT | USBC_PHY_SOFTRST_CMN | USBC_PHY_SOFTRST_LANE | \
                                 USBC_PHY_SOFTRST_PCS_APB)

// PMA 里每个 PHY 通道的驱动参数与发送时钟反相位，偏移相对 PMA 基址，通道 n 再加 0x800n。
#define USBC_PHY_OFF_PMA_TRSV_DRIVE    0x0810u
#define USBC_PHY_OFF_PMA_TRSV_TXCLK    0x0854u
#define USBC_PHY_PMA_TXCLK_INV         0x00000002u
#define USBC_PHY_PMA_ROPLL_SSC_EN      0x00000002u
#define USBC_PHY_PMA_LCPLL_AFC         0x00000040u
#define USBC_PHY_PMA_ROPLL_AFC         0x00000001u

// 等待：全部复位之后 10 ms；LCPLL 锁定最长 100 ms，前 2 ms 每 200 µs 查一次，之后每 1 ms 查一次；
// ROPLL 锁定最长 1 ms；DP 上电之后 10 ms 才能发 AUX。
#define USBC_PHY_RESET_DELAY_MS        10u
#define USBC_PHY_LCPLL_TIMEOUT_MS      100u
#define USBC_PHY_ROPLL_POLLS           50u
#define USBC_PHY_ROPLL_STALL_US        20u
#define USBC_PHY_DP_POWER_DELAY_MS     10u

typedef struct _USBC_PHY_REG {
  uint16_t Offset;   // 相对 PMA 基址
  uint8_t  Value;
} USBC_PHY_REG;

// PMA 的初始化序列与 24 MHz 参考时钟的序列；本板的参考时钟是 24 MHz。取值是瑞芯微为这块 PHY 调定的硬件参数，
// 芯片手册不公开这批寄存器。来源：偏移与写入值逐项取自 Linux 主线 drivers/phy/rockchip/phy-rockchip-usbdp.c 的
// rk_udphy_init_sequence 与 rk_udphy_24m_refclk_cfg（权利人 Rockchip Electronics Co., Ltd.、Collabora Ltd.），
// 只取数值，不取代码。出处、许可与口径见 THIRD-PARTY-NOTICES.md 的"按硬件事实取用的寄存器数值"一节；写入步骤见
// docs/external/rk3588-usbdp-phy/README.md 的"初始化序列"一节。
static const USBC_PHY_REG UsbcPhyInitSequence[] = {
  { 0x0104, 0x44 }, { 0x0234, 0xE8 }, { 0x0248, 0x44 }, { 0x028C, 0x18 }, { 0x081C, 0xE5 }, { 0x0878, 0x00 },
  { 0x0994, 0x1C }, { 0x0AF0, 0x00 }, { 0x181C, 0xE5 }, { 0x1878, 0x00 }, { 0x1994, 0x1C }, { 0x1AF0, 0x00 },
  { 0x0428, 0x60 }, { 0x0D58, 0x33 }, { 0x1D58, 0x33 }, { 0x0990, 0x74 }, { 0x0D64, 0x17 }, { 0x08C8, 0x13 },
  { 0x1990, 0x74 }, { 0x1D64, 0x17 }, { 0x18C8, 0x13 }, { 0x0D90, 0x40 }, { 0x0DA8, 0x40 }, { 0x0DC0, 0x40 },
  { 0x0DD8, 0x40 }, { 0x1D90, 0x40 }, { 0x1DA8, 0x40 }, { 0x1DC0, 0x40 }, { 0x1DD8, 0x40 }, { 0x03C0, 0x30 },
  { 0x03C4, 0x06 }, { 0x0E10, 0x00 }, { 0x1E10, 0x00 }, { 0x043C, 0x0F }, { 0x0D2C, 0xFF }, { 0x1D2C, 0xFF },
  { 0x0D34, 0x0F }, { 0x1D34, 0x0F }, { 0x08FC, 0x2A }, { 0x0914, 0x28 }, { 0x0A30, 0x03 }, { 0x0E38, 0x03 },
  { 0x0ECC, 0x27 }, { 0x0ED0, 0x22 }, { 0x0ED4, 0x26 }, { 0x18FC, 0x2A }, { 0x1914, 0x28 }, { 0x1A30, 0x03 },
  { 0x1E38, 0x03 }, { 0x1ECC, 0x27 }, { 0x1ED0, 0x22 }, { 0x1ED4, 0x26 }, { 0x0048, 0x0F }, { 0x0060, 0x3C },
  { 0x0064, 0xF7 }, { 0x006C, 0x20 }, { 0x0070, 0x7D }, { 0x0074, 0x68 }, { 0x0AF4, 0x1A }, { 0x1AF4, 0x1A },
  { 0x0440, 0x3F }, { 0x10D4, 0x08 }, { 0x20D4, 0x08 }, { 0x0024, 0x6E }, { 0x09C0, 0x0A }, { 0x19C0, 0x0A },
};

static const USBC_PHY_REG UsbcPhyRefClock24M[] = {
  { 0x0090, 0x68 }, { 0x0094, 0x68 }, { 0x0128, 0x24 }, { 0x012C, 0x44 }, { 0x0130, 0x3F }, { 0x0134, 0x44 },
  { 0x015C, 0xA9 }, { 0x0160, 0x71 }, { 0x0164, 0x71 }, { 0x0168, 0xA9 }, { 0x0174, 0xA9 }, { 0x0178, 0x71 },
  { 0x017C, 0x71 }, { 0x0180, 0xA9 }, { 0x018C, 0x41 }, { 0x0190, 0x00 }, { 0x0194, 0x05 }, { 0x01AC, 0x2A },
  { 0x01B0, 0x17 }, { 0x01B4, 0x17 }, { 0x01B8, 0x2A }, { 0x01C8, 0x04 }, { 0x01CC, 0x08 }, { 0x01D0, 0x08 },
  { 0x01D4, 0x04 }, { 0x01D8, 0x20 }, { 0x01DC, 0x01 }, { 0x01E0, 0x09 }, { 0x01E4, 0x03 }, { 0x01F0, 0x29 },
  { 0x01F4, 0x02 }, { 0x01F8, 0x02 }, { 0x01FC, 0x29 }, { 0x0208, 0x2A }, { 0x020C, 0x17 }, { 0x0210, 0x17 },
  { 0x0214, 0x2A }, { 0x0224, 0x20 }, { 0x03F0, 0x0A }, { 0x03F4, 0x07 }, { 0x03F8, 0x07 }, { 0x03FC, 0x0C },
  { 0x0404, 0x12 }, { 0x0408, 0x1A }, { 0x040C, 0x1A }, { 0x0410, 0x3F }, { 0x0CE0, 0x68 }, { 0x0CE8, 0xD0 },
  { 0x0CF0, 0x87 }, { 0x0CF8, 0x70 }, { 0x0D00, 0x70 }, { 0x0D08, 0xA9 }, { 0x1CE0, 0x68 }, { 0x1CE8, 0xD0 },
  { 0x1CF0, 0x87 }, { 0x1CF8, 0x70 }, { 0x1D00, 0x70 }, { 0x1D08, 0xA9 }, { 0x0A3C, 0xD0 }, { 0x0A44, 0xD0 },
  { 0x0A48, 0x01 }, { 0x0A4C, 0x0D }, { 0x0A54, 0xE0 }, { 0x0A5C, 0xE0 }, { 0x0A64, 0xA8 }, { 0x1A3C, 0xD0 },
  { 0x1A44, 0xD0 }, { 0x1A48, 0x01 }, { 0x1A4C, 0x0D }, { 0x1A54, 0xE0 }, { 0x1A5C, 0xE0 }, { 0x1A64, 0xA8 },
  { 0x00D4, 0x30 },
};

static void
UsbcPhyWrite (PVOID Base, uint32_t Offset, uint32_t Value)
{
  WRITE_REGISTER_ULONG((PULONG)((PUCHAR)Base + Offset), Value);
}

static uint32_t
UsbcPhyPmaRead (USBC_DEVICE *Ctx, uint32_t Offset)
{
  return UsbcPhyRead(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + Offset);
}

static void
UsbcPhyPmaWrite (USBC_DEVICE *Ctx, uint32_t Offset, uint32_t Value)
{
  UsbcPhyWrite(Ctx->PhyMap.Mem, USBC_PHY_OFF_PMA + Offset, Value);
}

// PMA 没有写使能位，改一个字段要读改写。
static void
UsbcPhyPmaUpdate (USBC_DEVICE *Ctx, uint32_t Offset, uint32_t Mask, uint32_t Value)
{
  UsbcPhyPmaWrite(Ctx, Offset, (UsbcPhyPmaRead(Ctx, Offset) & ~Mask) | (Value & Mask));
}

static void
UsbcPhyDelayMs (uint32_t Milliseconds)
{
  LARGE_INTEGER interval;

  interval.QuadPart = -(LONGLONG)Milliseconds * 10000;
  (void)KeDelayExecutionThread(KernelMode, FALSE, &interval);
}

// PHY 的两个时钟门是否都开。门关着时不能访问 PMA；本驱动不开关这两个门，固件留着它们开。
static int
UsbcPhyClocksOn (USBC_DEVICE *Ctx, uint32_t *GateCon02, uint32_t *GateCon72)
{
  *GateCon02 = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON02);
  *GateCon72 = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON72);
  return (((*GateCon02 & USBC_PHY_GATE_CON02_CLK) == 0) && ((*GateCon72 & USBC_PHY_GATE_CON72_PCLK) == 0)) ? 1 : 0;
}

// VO0 GRF 能不能写：PD_VO0 已上电、pclk_vo0grf 的门开。
static int
UsbcPhyVo0Writable (USBC_DEVICE *Ctx, uint32_t *Pmu1Status, uint32_t *GateCon55)
{
  *Pmu1Status = UsbcPhyRead(Ctx->PhyMap.Pmu1, USBC_PHY_OFF_PMU1_STATUS);
  *GateCon55 = UsbcPhyRead(Ctx->PhyMap.Cru, USBC_PHY_OFF_GATE_CON55);
  return (UsbcPhyVo0SkipReason(*Pmu1Status, *GateCon55) == 0) ? 1 : 0;
}

// 置位 PHY0 的全部五个复位。
static void
UsbcPhyAssertResets (USBC_DEVICE *Ctx)
{
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02, USBC_PHY_WM16(USBC_PHY_SOFTRST02_ALL, USBC_PHY_SOFTRST02_ALL));
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON72, USBC_PHY_WM16(USBC_PHY_SOFTRST_PMA_APB, USBC_PHY_SOFTRST_PMA_APB));
}

static void
UsbcPhyFail (USBC_DEVICE *Ctx, uint32_t Step, uint32_t Value)
{
  Ctx->Phy.Failed = 1;
  Ctx->Phy.FailStep = Step;
  Ctx->Phy.FailValue = Value;
}

// 一次初始化：全部复位、上电、放开两个 APB 复位、写两张表、写通道用途、放开其余复位，含 USB 时等 LCPLL 锁定。
// LCPLL 不锁定返回 STATUS_IO_TIMEOUT，FailValue 里是 CMN_ANA_LCPLL_DONE 的读数。
static NTSTATUS
UsbcPhyInitOnce (USBC_DEVICE *Ctx, const USBC_PHY_LAYOUT *Layout)
{
  uint32_t hasUsb = UsbcPhyModeHasUsb(Layout->Mode);
  uint32_t index;
  uint32_t value = 0;
  LONGLONG deadline;
  uint32_t polls = 0;

  UsbcPhyAssertResets(Ctx);
  UsbcPhyDelayMs(USBC_PHY_RESET_DELAY_MS);

  // USB 的 LFPS 接收只在有通道分给 USB 时打开；PMA 上电。
  if (hasUsb != 0) {
    UsbcPhyWrite(Ctx->PhyMap.UsbdpGrf, USBC_PHY_OFF_USBDP_GRF,
                 USBC_PHY_WM16(USBC_PHY_USBDP_GRF_RX_LFPS, USBC_PHY_USBDP_GRF_RX_LFPS));
  }
  UsbcPhyWrite(Ctx->PhyMap.UsbdpGrf, USBC_PHY_OFF_USBDP_GRF,
               USBC_PHY_WM16(USBC_PHY_USBDP_GRF_LOW_PWRN, USBC_PHY_USBDP_GRF_LOW_PWRN));

  // 放开 pma_apb 与 pcs_apb 之后才能写 PMA。
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON72, USBC_PHY_WM16(USBC_PHY_SOFTRST_PMA_APB, 0));
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02, USBC_PHY_WM16(USBC_PHY_SOFTRST_PCS_APB, 0));

  for (index = 0; index < (uint32_t)(sizeof(UsbcPhyInitSequence) / sizeof(UsbcPhyInitSequence[0])); index++) {
    UsbcPhyPmaWrite(Ctx, UsbcPhyInitSequence[index].Offset, UsbcPhyInitSequence[index].Value);
  }
  for (index = 0; index < (uint32_t)(sizeof(UsbcPhyRefClock24M) / sizeof(UsbcPhyRefClock24M[0])); index++) {
    UsbcPhyPmaWrite(Ctx, UsbcPhyRefClock24M[index].Offset, UsbcPhyRefClock24M[index].Value);
  }

  // 通道用途；DP 的发送使能先全关，由 DP 上电打开。
  UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_LANE_MUX, USBC_PHY_PMA_LANE_MUX_MASK | USBC_PHY_PMA_DP_TX_MASK,
                   Layout->LaneMux << USBC_PHY_PMA_LANE_MUX_SHIFT);

  if (hasUsb != 0) {
    UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02, USBC_PHY_WM16(USBC_PHY_SOFTRST_INIT, 0));
  }
  // 两种模式都有通道分给 DP。
  UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_DP_RSTN, USBC_PHY_PMA_DP_INIT_RSTN, USBC_PHY_PMA_DP_INIT_RSTN);
  KeStallExecutionProcessor(1);
  if (hasUsb == 0) {
    return STATUS_SUCCESS;
  }
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02, USBC_PHY_WM16(USBC_PHY_SOFTRST_CMN, 0));
  UsbcPhyWrite(Ctx->PhyMap.Cru, USBC_PHY_OFF_SOFTRST_CON02, USBC_PHY_WM16(USBC_PHY_SOFTRST_LANE, 0));

  deadline = (LONGLONG)KeQueryInterruptTime() + (LONGLONG)USBC_PHY_LCPLL_TIMEOUT_MS * 10000;
  for (;;) {
    value = UsbcPhyPmaRead(Ctx, USBC_PHY_OFF_PMA_LCPLL);
    if ((value & (USBC_PHY_PMA_LCPLL_LOCK | USBC_PHY_PMA_LCPLL_AFC)) == (USBC_PHY_PMA_LCPLL_LOCK | USBC_PHY_PMA_LCPLL_AFC)) {
      break;
    }
    if ((LONGLONG)KeQueryInterruptTime() >= deadline) {
      Ctx->Phy.FailValue = value;
      return STATUS_IO_TIMEOUT;
    }
    if (polls < 10u) {
      KeStallExecutionProcessor(200);
    } else {
      UsbcPhyDelayMs(1);
    }
    polls++;
  }

  // USB 接收的 CDR：正插在 PHY 通道 0，反插在通道 2。只读一次并记下：没有接 USB3 设备时它不会锁定，
  // 不是故障，不为它等待。
  value = UsbcPhyPmaRead(Ctx, (Layout->Flip == USBC_PHY_FLIP_NORMAL) ? USBC_PHY_OFF_PMA_CDR_LANE0 : USBC_PHY_OFF_PMA_CDR_LANE2);
  Ctx->Phy.CdrLocked = ((value & USBC_PHY_PMA_CDR_DONE) != 0) ? 1u : 0u;
  return STATUS_SUCCESS;
}

// 带 USB 保护的重新初始化。调用方持 PhyLock，映射已建立。
//   1. 关 USB3 OTG0 的 SuperSpeed 口：PHY 被复位而控制器仍在 SuperSpeed 工作时，控制器会看到链路异常。
//   2. 初始化；LCPLL 第一次不锁定时重做一次（之前的软件用过 USB 时第一次可能锁不上）。
//   3. 成功且目标模式含 USB 时打开 SuperSpeed 口。
// 失败时五个复位留在置位状态，模式记为未初始化，SuperSpeed 口保持关闭，USB2 不受影响。
static NTSTATUS
UsbcPhyReinit (USBC_DEVICE *Ctx, uint32_t Mode, uint32_t Flip)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  USBC_PHY_LAYOUT layout;
  uint32_t gate02 = 0;
  uint32_t gate72 = 0;
  uint32_t attempt;
  NTSTATUS status = STATUS_UNSUCCESSFUL;

  if (UsbcPhyLayout(Mode, Flip, &layout) == 0) {
    UsbcLog(Ctx, "E phy: reinit rejected (mode %u, flip %u)", Mode, Flip);
    return STATUS_INVALID_PARAMETER;
  }
  phy->Flip = Flip;
  if (UsbcPhyClocksOn(Ctx, &gate02, &gate72) == 0) {
    UsbcPhyFail(Ctx, USBC_PHY_STEP_CLOCK, gate02);
    phy->ReinitFailures++;
    UsbcLog(Ctx, "E phy: reinit skipped (clock gate closed, gate_con02 0x%08X gate_con72 0x%08X)", gate02, gate72);
    return STATUS_DEVICE_NOT_READY;
  }

  UsbcPhyWrite(Ctx->PhyMap.UsbGrf, USBC_PHY_OFF_USB_GRF,
               USBC_PHY_WM16(USBC_PHY_USB_GRF_CFG_MASK, USBC_PHY_USB_GRF_CFG_CLOSED));
  phy->U3Disabled = 1;
  KeStallExecutionProcessor(10);

  phy->Mode = USBC_PHY_MODE_NONE;
  phy->DpAllowed = 0;
  phy->DpPowered = 0;
  phy->RateIndex = USBC_PHY_RATE_INVALID;
  phy->ActiveLanes = 0;
  for (attempt = 0; attempt < 2u; attempt++) {
    status = UsbcPhyInitOnce(Ctx, &layout);
    if (NT_SUCCESS(status)) {
      break;
    }
    if (attempt == 0) {
      phy->ReinitRetries++;
    }
  }
  if (!NT_SUCCESS(status)) {
    UsbcPhyAssertResets(Ctx);
    UsbcPhyFail(Ctx, USBC_PHY_STEP_LCPLL, phy->FailValue);
    phy->ReinitFailures++;
    UsbcLog(Ctx, "E phy: reinit failed (target %s %s, lcpll not locked twice, lcpll_done 0x%08X)",
            UsbcPhyModeName(Mode), UsbcPhyDirectionName(Flip), phy->FailValue);
    return status;
  }

  if (UsbcPhyModeHasUsb(Mode) != 0) {
    UsbcPhyWrite(Ctx->PhyMap.UsbGrf, USBC_PHY_OFF_USB_GRF,
                 USBC_PHY_WM16(USBC_PHY_USB_GRF_CFG_MASK, USBC_PHY_USB_GRF_CFG_OPEN));
    phy->U3Disabled = 0;
  }
  phy->Mode = Mode;
  phy->Layout = layout;
  phy->Failed = 0;
  phy->FailStep = USBC_PHY_STEP_NONE;
  phy->FailValue = 0;
  phy->Reinits++;
  UsbcLog(Ctx, "I phy: reinit ok (%s, %s)", UsbcPhyModeName(Mode), UsbcPhyDirectionName(Flip));
  return STATUS_SUCCESS;
}

// 映射并取 PhyLock。映射没有建立时返回失败，不持锁。UsbcPhyMap 返回之后、取到锁之前，释放硬件资源的路径可能
// 已撤掉映射，因此取到锁之后再看一次。
static NTSTATUS
UsbcPhyEnter (USBC_DEVICE *Ctx)
{
  NTSTATUS status = UsbcPhyMap(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  if (Ctx->PhyMapped == 0) {
    UsbcLog(Ctx, "W phy: access refused (mapping removed, device state %u)", Ctx->DeviceState);
    WdfWaitLockRelease(Ctx->PhyLock);
    return STATUS_DEVICE_NOT_READY;
  }
  return STATUS_SUCCESS;
}

// 进入 D0 的探测之后接管 PHY 的现状：读数是"USB3 加 DP 2 通道、方向明确、LCPLL 锁定"时沿用，不重新初始化
// （固件按正插初始化；驱动重新进入 D0 时可能是自己上一次设的反插）。其余情况记为未初始化，第一次设方向时
// 完整初始化。DP 侧一律记为下电。
void
UsbcPhyAdopt (USBC_DEVICE *Ctx, const USBC_PHY_SNAPSHOT *Snapshot)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  const USBC_PHY_DECODED *decoded = &Snapshot->Decoded;

  WdfWaitLockAcquire(Ctx->PhyLock, NULL);
  phy->Mode = USBC_PHY_MODE_NONE;
  phy->Flip = USBC_PHY_FLIP_NORMAL;
  phy->DpAllowed = 0;
  phy->DpPowered = 0;
  phy->RateIndex = USBC_PHY_RATE_INVALID;
  phy->ActiveLanes = 0;
  if (Snapshot->Mapped != 0 && (Snapshot->DecodedMask & USBC_PHY_DECODE_PMA) != 0 &&
      decoded->Mode == USBC_PHY_MODE_USBDP2 && decoded->Direction != USBC_PHY_FLIP_UNKNOWN &&
      decoded->LcpllLocked != 0 &&
      UsbcPhyLayout(USBC_PHY_MODE_USBDP2, decoded->Direction, &phy->Layout) != 0) {
    phy->Mode = USBC_PHY_MODE_USBDP2;
    phy->Flip = decoded->Direction;
    phy->U3Disabled = (decoded->SuperSpeedPort == USBC_PHY_SS_OPEN) ? 0u : 1u;
  }
  WdfWaitLockRelease(Ctx->PhyLock);
}

// 设插头方向：切到该方向的缺省映射（USB3 加 DP 2 通道）。已经是这个映射时不动硬件。
NTSTATUS
UsbcPhySetOrientation (USBC_DEVICE *Ctx, uint32_t Flip)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  // 方向通知属于新的 Type-C 连接阶段；上一段 DP 配置不允许借这次映射继续操作。
  phy->DpAllowed = 0;
  if (phy->Mode != USBC_PHY_MODE_USBDP2 || phy->Flip != Flip) {
    status = UsbcPhyReinit(Ctx, USBC_PHY_MODE_USBDP2, Flip);
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return status;
}

// 按引脚分配切模式，方向不变。切到 DP 4 通道失败时按同一方向回到 USB3 加 DP 2 通道，使 USB 保持可用；
// 返回值仍是失败，DP 记为失败。
NTSTATUS
UsbcPhySetMode (USBC_DEVICE *Ctx, uint32_t Mode)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  NTSTATUS status = UsbcPhyEnter(Ctx);
  uint32_t failStep;
  uint32_t failValue;

  if (!NT_SUCCESS(status)) {
    return status;
  }
  // 换引脚分配先收回许可；配置完成的状态置位之后，UsbcAltDpConfigured 再放行。
  phy->DpAllowed = 0;
  if (phy->Mode != Mode) {
    status = UsbcPhyReinit(Ctx, Mode, phy->Flip);
    if (!NT_SUCCESS(status) && Mode == USBC_PHY_MODE_DP4) {
      failStep = phy->FailStep;
      failValue = phy->FailValue;
      if (NT_SUCCESS(UsbcPhyReinit(Ctx, USBC_PHY_MODE_USBDP2, phy->Flip))) {
        UsbcLog(Ctx, "W phy: back to usbdp2 after the switch to dp4 failed, usb3 stays available");
      }
      // 回退成功会清掉失败记录；这次切换是失败的，记录要留给 GPU 内核驱动看。
      UsbcPhyFail(Ctx, failStep, failValue);
    }
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return status;
}

// DP 下电（调用方持 PhyLock，模式不为未初始化，时钟门开）。
static void
UsbcPhyDpDisableLocked (USBC_DEVICE *Ctx)
{
  UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_LANE_MUX, USBC_PHY_PMA_DP_TX_MASK, 0);
  UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_DP_RSTN, USBC_PHY_PMA_DP_CMN_RSTN, 0);
  Ctx->Phy.DpPowered = 0;
  Ctx->Phy.RateIndex = USBC_PHY_RATE_INVALID;
  Ctx->Phy.ActiveLanes = 0;
}

// 接口表 DP 操作的许可由 altmode.c 按 PhyLock→StateLock 复核设置或收回；phy_usbdp.c 不提供无条件放行入口。
// 退出 DP 模式：从 DP 4 通道回到 USB3 加 DP 2 通道（重新初始化并打开 SuperSpeed 口）；本来就是 2 通道时只关
// DP 侧。许可在同一把 PhyLock 内收回：此后取到 PhyLock 的接口表调用一律拒绝，不会夹在状态快照与清理之间。
NTSTATUS
UsbcPhyLeaveDp (USBC_DEVICE *Ctx)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  uint32_t gate02 = 0;
  uint32_t gate72 = 0;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  phy->DpAllowed = 0;
  if (phy->Mode == USBC_PHY_MODE_DP4) {
    status = UsbcPhyReinit(Ctx, USBC_PHY_MODE_USBDP2, phy->Flip);
  } else if (phy->Mode == USBC_PHY_MODE_USBDP2 && phy->DpPowered != 0 &&
             UsbcPhyClocksOn(Ctx, &gate02, &gate72) != 0) {
    UsbcPhyDpDisableLocked(Ctx);
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return status;
}

// 写 HPD 模拟位。VO0 GRF 不可写（PD_VO0 断电或门关）时只记下电平，在下一次 DP 上电时写入。
void
UsbcPhySetHpd (USBC_DEVICE *Ctx, uint32_t HpdHigh)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  uint32_t pmu1 = 0;
  uint32_t gate55 = 0;

  if (!NT_SUCCESS(UsbcPhyEnter(Ctx))) {
    phy->HpdHigh = (HpdHigh != 0) ? 1u : 0u;
    phy->VoGrfPending = 1;
    return;
  }
  phy->HpdHigh = (HpdHigh != 0) ? 1u : 0u;
  if (UsbcPhyVo0Writable(Ctx, &pmu1, &gate55) != 0) {
    UsbcPhyWrite(Ctx->PhyMap.Vo0Grf, USBC_PHY_OFF_VO0_GRF, UsbcPhyVoGrfHpdValue(phy->HpdHigh));
    phy->VoGrfPending = 0;
  } else {
    phy->VoGrfPending = 1;
  }
  WdfWaitLockRelease(Ctx->PhyLock);
}

// DP 上电：打开承载 DP 的 PHY 通道，写 VO0 GRF 的通道选择、AUX 极性与 HPD 模拟位，等 10 ms（上电后立即发
// AUX 会出错）。PD_VO0 与 pclk_vo0grf 由 GPU 内核驱动在调用之前打开，这里只核对。
NTSTATUS
UsbcPhyDpPowerOn (USBC_DEVICE *Ctx)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  uint32_t gate02 = 0;
  uint32_t gate72 = 0;
  uint32_t pmu1 = 0;
  uint32_t gate55 = 0;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (UsbcPhyDpCallAllowed(phy->DpAllowed) == 0) {
    UsbcLog(Ctx, "W phy: dp power-on refused (dp not configured, allowed %u, mode %s, powered %u, lanes %u)",
            phy->DpAllowed, UsbcPhyModeName(phy->Mode), phy->DpPowered, phy->ActiveLanes);
    status = STATUS_DEVICE_NOT_READY;
  } else if (phy->Mode == USBC_PHY_MODE_NONE) {
    UsbcLog(Ctx, "E phy: dp power-on rejected (phy not initialized)");
    status = STATUS_DEVICE_NOT_READY;
  } else if (UsbcPhyClocksOn(Ctx, &gate02, &gate72) == 0) {
    UsbcPhyFail(Ctx, USBC_PHY_STEP_CLOCK, gate02);
    UsbcLog(Ctx, "E phy: dp power-on rejected (clock gate closed, gate_con02 0x%08X gate_con72 0x%08X)",
            gate02, gate72);
    status = STATUS_DEVICE_NOT_READY;
  } else if (UsbcPhyVo0Writable(Ctx, &pmu1, &gate55) == 0) {
    UsbcPhyFail(Ctx, USBC_PHY_STEP_VO0, pmu1);
    UsbcLog(Ctx, "E phy: dp power-on rejected (vo0 grf not writable, pmu1 status 0x%08X gate_con55 0x%08X)",
            pmu1, gate55);
    status = STATUS_DEVICE_NOT_READY;
  } else {
    UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_LANE_MUX, USBC_PHY_PMA_DP_TX_MASK,
                     UsbcPhyDpEnableBits(&phy->Layout, phy->Layout.DpLanes));
    UsbcPhyWrite(Ctx->PhyMap.Vo0Grf, USBC_PHY_OFF_VO0_GRF, UsbcPhyVoGrfValue(&phy->Layout, phy->HpdHigh));
    phy->VoGrfPending = 0;
    phy->DpPowered = 1;
  }
  WdfWaitLockRelease(Ctx->PhyLock);

  if (NT_SUCCESS(status)) {
    UsbcPhyDelayMs(USBC_PHY_DP_POWER_DELAY_MS);
  }
  return status;
}

NTSTATUS
UsbcPhyDpPowerOff (USBC_DEVICE *Ctx)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  uint32_t gate02 = 0;
  uint32_t gate72 = 0;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (phy->Mode != USBC_PHY_MODE_NONE && UsbcPhyClocksOn(Ctx, &gate02, &gate72) != 0) {
    UsbcPhyDpDisableLocked(Ctx);
  } else {
    phy->DpPowered = 0;
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return STATUS_SUCCESS;
}

// 设链路速率并等 ROPLL 锁定。
NTSTATUS
UsbcPhyDpSetRate (USBC_DEVICE *Ctx, uint32_t LinkRateMbps, uint32_t Lanes, uint32_t Ssc)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  uint32_t rateIndex = UsbcPhyRateIndex(LinkRateMbps);
  uint32_t value = 0;
  uint32_t polls;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (UsbcPhyDpCallAllowed(phy->DpAllowed) == 0) {
    UsbcLog(Ctx, "W phy: dp set-rate refused (dp not configured, allowed %u, mode %s, powered %u, lanes %u)",
            phy->DpAllowed, UsbcPhyModeName(phy->Mode), phy->DpPowered, phy->ActiveLanes);
    status = STATUS_DEVICE_NOT_READY;
  } else if (phy->Mode == USBC_PHY_MODE_NONE || phy->DpPowered == 0) {
    UsbcLog(Ctx, "E phy: dp set-rate rejected (dp side not powered)");
    status = STATUS_DEVICE_NOT_READY;
  } else if (rateIndex == USBC_PHY_RATE_INVALID || UsbcPhyLanesValid(Lanes, phy->Layout.DpLanes) == 0) {
    UsbcLog(Ctx, "E phy: dp set-rate rejected (rate %u Mbps, lanes %u, dp lanes available %u)",
            LinkRateMbps, Lanes, phy->Layout.DpLanes);
    status = STATUS_INVALID_PARAMETER;
  } else {
    UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_DP_RSTN, USBC_PHY_PMA_DP_CMN_RSTN, 0);
    UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_DP_LINK, USBC_PHY_PMA_DP_RATE_MASK, rateIndex << USBC_PHY_PMA_DP_RATE_SHIFT);
    UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_SSC_EN, USBC_PHY_PMA_ROPLL_SSC_EN, (Ssc != 0) ? USBC_PHY_PMA_ROPLL_SSC_EN : 0);
    UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_DP_RSTN, USBC_PHY_PMA_DP_CMN_RSTN, USBC_PHY_PMA_DP_CMN_RSTN);
    status = STATUS_IO_TIMEOUT;
    for (polls = 0; polls < USBC_PHY_ROPLL_POLLS; polls++) {
      value = UsbcPhyPmaRead(Ctx, USBC_PHY_OFF_PMA_ROPLL);
      if ((value & (USBC_PHY_PMA_ROPLL_LOCK | USBC_PHY_PMA_ROPLL_AFC)) == (USBC_PHY_PMA_ROPLL_LOCK | USBC_PHY_PMA_ROPLL_AFC)) {
        status = STATUS_SUCCESS;
        break;
      }
      KeStallExecutionProcessor(USBC_PHY_ROPLL_STALL_US);
    }
    if (NT_SUCCESS(status)) {
      phy->RateIndex = rateIndex;
      phy->ActiveLanes = Lanes;
    } else {
      UsbcPhyFail(Ctx, USBC_PHY_STEP_ROPLL, value);
      UsbcLog(Ctx, "E phy: dp set-rate failed (rate %u Mbps, ropll not locked, ropll_done 0x%08X)",
              LinkRateMbps, value);
    }
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return status;
}

// 设每个 DP 通道的摆幅与预加重。速率档取最近一次 UsbcPhyDpSetRate 设的。
NTSTATUS
UsbcPhyDpSetVoltages (USBC_DEVICE *Ctx, uint32_t Lanes, const UCHAR *Swing, const UCHAR *PreEmphasis)
{
  USBC_PHY_STATE *phy = &Ctx->Phy;
  const USBC_PHY_DRIVE *drive;
  uint32_t index;
  uint32_t lane;
  uint32_t offset;
  NTSTATUS status = UsbcPhyEnter(Ctx);

  if (!NT_SUCCESS(status)) {
    return status;
  }
  if (UsbcPhyDpCallAllowed(phy->DpAllowed) == 0) {
    UsbcLog(Ctx, "W phy: dp set-voltages refused (dp not configured, allowed %u, mode %s, powered %u, lanes %u)",
            phy->DpAllowed, UsbcPhyModeName(phy->Mode), phy->DpPowered, phy->ActiveLanes);
    status = STATUS_DEVICE_NOT_READY;
  } else if (phy->Mode == USBC_PHY_MODE_NONE || phy->DpPowered == 0 || phy->RateIndex == USBC_PHY_RATE_INVALID) {
    UsbcLog(Ctx, "E phy: dp set-voltages rejected (dp side not powered or no rate set)");
    status = STATUS_DEVICE_NOT_READY;
  } else if (UsbcPhyLanesValid(Lanes, phy->Layout.DpLanes) == 0) {
    UsbcLog(Ctx, "E phy: dp set-voltages rejected (lanes %u, dp lanes available %u)", Lanes, phy->Layout.DpLanes);
    status = STATUS_INVALID_PARAMETER;
  } else {
    for (index = 0; index < Lanes; index++) {
      if (UsbcPhyVoltageValid(Swing[index], PreEmphasis[index]) == 0) {
        UsbcLog(Ctx, "E phy: dp set-voltages rejected (lane %u swing %u pre-emphasis %u)",
                index, Swing[index], PreEmphasis[index]);
        status = STATUS_INVALID_PARAMETER;
        break;
      }
    }
  }
  if (NT_SUCCESS(status)) {
    for (index = 0; index < Lanes; index++) {
      lane = phy->Layout.DpLaneSel[index];
      offset = 0x800u * lane;
      drive = UsbcPhyDrive(phy->RateIndex, Swing[index], PreEmphasis[index]);
      UsbcPhyPmaUpdate(Ctx, USBC_PHY_OFF_PMA_TRSV_TXCLK + offset, USBC_PHY_PMA_TXCLK_INV,
                       (UsbcPhyTxClockInvert(phy->RateIndex, (phy->Layout.LaneMux >> lane) & 1u) != 0)
                           ? USBC_PHY_PMA_TXCLK_INV : 0);
      UsbcPhyPmaWrite(Ctx, USBC_PHY_OFF_PMA_TRSV_DRIVE + offset + 0x0u, drive->Reg[0]);
      UsbcPhyPmaWrite(Ctx, USBC_PHY_OFF_PMA_TRSV_DRIVE + offset + 0x4u, drive->Reg[1]);
      UsbcPhyPmaWrite(Ctx, USBC_PHY_OFF_PMA_TRSV_DRIVE + offset + 0x8u, drive->Reg[2]);
      UsbcPhyPmaWrite(Ctx, USBC_PHY_OFF_PMA_TRSV_DRIVE + offset + 0xCu, drive->Reg[3]);
    }
  }
  WdfWaitLockRelease(Ctx->PhyLock);
  return status;
}
