// ref_iommu.c：瑞芯微 IOMMU 第 2 版参照的包装。编译运行时从厂商内核 rockchip-iommu.c 抽取的寄存器宏、表项编码
//   （rk_mk_dte_v2、rk_mk_pte_v2）、反解（rk_dte_pt_address_v2）与 IOVA 两级下标（rk_iova_dte_index、
//   rk_iova_pte_index），经 ref_api.h 交给主程序与驱动的 RkgVidMmuEnt、RkgVidShad* 逐项比较。
// 文档：TST-HOST-KMD
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#include "linux_shim.h"

// rk_mk_pte_v2 的 prot 位：Linux include/linux/iommu.h 的 IOMMU_READ (1 << 0)、IOMMU_WRITE (1 << 1)、
//   IOMMU_PRIV (1 << 5)。本机 ext-src 的两份内核树（rockchip-kernel-6.1-mpp、linux-mainline-video）都没有收这个头，
//   按上述宏的定义写成数据；它们只决定 prot 的哪一位对应可读、可写，编出的表项位由抽取的 RK_PTE_PAGE_* 决定
#define IOMMU_READ   (1 << 0)
#define IOMMU_WRITE  (1 << 1)
#define IOMMU_PRIV   (1 << 5)

#pragma warning(push, 0)
#include "iommu_ref.h"
#pragma warning(pop)

void
RefIommuConsts (REF_IOMMU_CONSTS *C)
{
  memset(C, 0, sizeof(*C));
  C->DteAddr = RK_MMU_DTE_ADDR;
  C->Status = RK_MMU_STATUS;
  C->Command = RK_MMU_COMMAND;
  C->PageFaultAddr = RK_MMU_PAGE_FAULT_ADDR;
  C->ZapOneLine = RK_MMU_ZAP_ONE_LINE;
  C->IntRawstat = RK_MMU_INT_RAWSTAT;
  C->IntClear = RK_MMU_INT_CLEAR;
  C->IntMask = RK_MMU_INT_MASK;
  C->IntStatus = RK_MMU_INT_STATUS;
  C->AutoGating = RK_MMU_AUTO_GATING;
  C->CmdEnablePaging = RK_MMU_CMD_ENABLE_PAGING;
  C->CmdDisablePaging = RK_MMU_CMD_DISABLE_PAGING;
  C->CmdEnableStall = RK_MMU_CMD_ENABLE_STALL;
  C->CmdDisableStall = RK_MMU_CMD_DISABLE_STALL;
  C->CmdZapCache = RK_MMU_CMD_ZAP_CACHE;
  C->CmdPageFaultDone = RK_MMU_CMD_PAGE_FAULT_DONE;
  C->CmdForceReset = RK_MMU_CMD_FORCE_RESET;
  C->IrqPageFault = RK_MMU_IRQ_PAGE_FAULT;
  C->IrqBusError = RK_MMU_IRQ_BUS_ERROR;
  C->DteAddrMaskV2 = (uint32_t)RK_DTE_PT_ADDRESS_MASK_V2;
  // 厂商 rk_iommu_force_reset 写进 DTE_ADDR 的值：rk_ops->pt_address(DTE_ADDR_DUMMY)，rk_iommu_write 按 32 位写
  C->DummyWritten = (uint32_t)rk_dte_pt_address_v2(DTE_ADDR_DUMMY);
  C->PteValid = RK_PTE_PAGE_VALID;
  C->PteReadable = RK_PTE_PAGE_READABLE;
  C->PteWritable = RK_PTE_PAGE_WRITABLE;
}

uint32_t
RefRkMkDteV2 (uint64_t PtPa)
{
  return rk_mk_dte_v2((dma_addr_t)PtPa);
}

uint32_t
RefRkMkPteV2 (uint64_t Pa, uint32_t Read, uint32_t Write)
{
  int Prot = 0;

  if (Read != 0u) {
    Prot |= IOMMU_READ;
  }
  if (Write != 0u) {
    Prot |= IOMMU_WRITE;
  }
  return rk_mk_pte_v2((phys_addr_t)Pa, Prot);
}

uint64_t
RefRkDtePtAddressV2 (uint32_t Dte)
{
  return (uint64_t)rk_dte_pt_address_v2(Dte);
}

uint32_t
RefRkIovaDteIndex (uint32_t Iova)
{
  return rk_iova_dte_index((dma_addr_t)Iova);
}

uint32_t
RefRkIovaPteIndex (uint32_t Iova)
{
  return rk_iova_pte_index((dma_addr_t)Iova);
}
