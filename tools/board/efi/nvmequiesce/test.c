// 用主机模拟协议验证枚举诊断与关闭状态机，不访问硬件。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：KMD-HIB-PLAT

#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include "nvmequiesce.c"

static int gChecks = 0;
static int gFails = 0;

static void Check(int Cond, const char *Name) {
  gChecks += 1;
  if (Cond) { printf("ok   %s\n", Name); }
  else { gFails += 1; printf("FAIL %s\n", Name); }
}

// 构造一个含其它位、CAP.TO 为给定值的 CAP，作为真实形态的输入。
static UINT64 MakeCap(UINT32 To) {
  return ((UINT64)To << 24) | 0x00000000000F0003ULL;
}

typedef struct {
  UINT32 Cc;
  UINT32 Csts;
  UINT32 WriteCount;
  UINT32 WriteValues[8];
  UINT32 PollCount;
  UINT32 StallTotal;
  RK5T_QUIESCE_STATE State;
} SIM;

// 模拟一次运行：ShstMode 与 RdyMode 决定控制器对轮询的响应。
// ShstMode 0 首次返回 10b，1 始终不是 10b，2 返回规范保留的 11b。
// RdyMode 0 首次返回 RDY=0，1 始终 RDY=1。
static void RunSim(UINT32 Mode, UINT32 CapTo, UINT32 CcBefore, UINT32 CstsBefore,
                   UINT32 ShstMode, UINT32 RdyMode, SIM *Out) {
  RK5T_QUIESCE_STATE S;
  UINT32 Csts = CstsBefore;
  UINT32 Guard;
  UINT32 MaxSteps;

  Rk5tQuiesceInit(Mode, CapTo, CcBefore, &S);
  memset(Out, 0, sizeof(SIM));
  Out->Cc = CcBefore;
  Out->Csts = CstsBefore;
  Out->WriteCount = 0;
  Out->PollCount = 0;
  Out->StallTotal = 0;
  MaxSteps = S.ShnPollLimit + S.EnPollLimit + 8;

  for (Guard = 0; Guard < MaxSteps; Guard += 1) {
    RK5T_QUIESCE_ACTION A;
    Rk5tQuiesceAdvance(&S, Csts, &A);
    if (A.Op == RK5T_OP_DONE) { break; }
    if (A.Op == RK5T_OP_WRITE_CC) {
      if (Out->WriteCount < 8) { Out->WriteValues[Out->WriteCount] = A.WriteCc; }
      Out->WriteCount += 1;
      Out->Cc = A.WriteCc;
    } else {
      Out->PollCount += 1;
      Out->StallTotal += A.StallUs;
      if (A.PollSubject == RK5T_POLL_SHST) {
        if (ShstMode == 0) {
          Csts = (Csts & ~RK5T_CSTS_SHST_MASK) | RK5T_CSTS_SHST_10B;
        } else if (ShstMode == 1) {
          Csts = Csts & ~RK5T_CSTS_SHST_MASK;
        } else {
          Csts = (Csts & ~RK5T_CSTS_SHST_MASK) | 0x0000000CU;  // 保留值 11b
        }
      } else {
        if (RdyMode == 0) { Csts = Csts & ~RK5T_CSTS_RDY_MASK; }
        else { Csts = Csts | RK5T_CSTS_RDY_MASK; }
      }
    }
  }
  Out->Csts = Csts;
  Out->State = S;
}

// 正常关闭：核对两次写入的次序、写值与各步轮询。
static void TestNormalShutdown(void) {
  SIM S;
  UINT32 Cc0 = 0x00460001U;  // EN=1，SHN=00b，IOSQES 与 IOCQES 取常规值
  UINT32 W0, W1;
  RunSim(RK5T_MODE_QUIESCE, 1, Cc0, 0x00000001U, 0, 0, &S);
  W0 = (Cc0 & ~RK5T_CC_SHN_MASK) | RK5T_CC_SHN_01B;
  W1 = W0 & ~RK5T_CC_EN_MASK;
  Check(S.WriteCount == 2, "normal: two CC writes");
  Check(S.WriteValues[0] == W0, "normal: first write sets CC.SHN=01b");
  Check(S.WriteValues[1] == W1, "normal: second write clears CC.EN");
  Check((S.WriteValues[0] & RK5T_CC_EN_MASK) != 0,
        "normal: EN stays 1 on first write");
  Check((S.WriteValues[1] & RK5T_CC_SHN_MASK) == RK5T_CC_SHN_01B,
        "normal: SHN stays 01b on second write");
  Check(S.State.ShnResult == RK5T_RESULT_OK, "normal: SHN ok");
  Check(S.State.EnResult == RK5T_RESULT_OK, "normal: EN ok");
  Check(S.State.ShnPolls == 1 && S.State.EnPolls == 1, "normal: one poll each");
  Check(S.StallTotal == 2 * RK5T_STALL_US, "normal: stall total");
}

// 两步都一直不到目标：按上限结束，不多等、不漏步。
static void TestTimeout(void) {
  SIM S;
  RunSim(RK5T_MODE_QUIESCE, 2, 0x00460001U, 0x00000001U, 1, 1, &S);
  Check(S.State.ShnResult == RK5T_RESULT_TIMEOUT, "timeout: SHN timed out");
  Check(S.State.EnResult == RK5T_RESULT_TIMEOUT, "timeout: EN timed out");
  Check(S.State.ShnPolls == RK5T_SHN_POLL_LIMIT, "timeout: SHN polls at limit");
  Check(S.State.EnPolls == 2 * (RK5T_CAPTO_UNIT_US / RK5T_STALL_US),
        "timeout: EN polls at CAP.TO limit");
  Check(S.PollCount == S.State.ShnPolls + S.State.EnPolls,
        "timeout: no extra polls");
  Check(S.WriteCount == 2, "timeout: both writes still done");
  Check(S.StallTotal == S.PollCount * RK5T_STALL_US,
        "timeout: stall total at limit");
}

// CAP.TO 取 0、1、255 的等待上限。CAP.TO=0 表示未指定，按固件取 1×500 ms，
// 与 CAP.TO=1 的等待上限相同；255 是字段上限。三者都按原样输入，核对上限与轮询次数。
static void TestCapTo(void) {
  SIM S0, S1, S255;
  Check(Rk5tCapToFromCap(MakeCap(0)) == 0U, "CAP.TO=0 extracted");
  RunSim(RK5T_MODE_QUIESCE, 0, 0x00460001U, 0x00000001U, 1, 1, &S0);
  Check(S0.State.EnPollLimit == 50U, "CAP.TO=0: limit 50 polls");
  Check(S0.State.EnPolls == 50U, "CAP.TO=0: polls equal limit");
  Check(S0.State.EnResult == RK5T_RESULT_TIMEOUT,
        "CAP.TO=0: EN timed out at limit");
  Check(S0.WriteCount == 2, "CAP.TO=0: both writes still done");
  Check(S0.PollCount == S0.State.ShnPolls + S0.State.EnPolls,
        "CAP.TO=0: no extra polls");

  Check(Rk5tCapToFromCap(MakeCap(1)) == 1U, "CAP.TO=1 extracted");
  RunSim(RK5T_MODE_QUIESCE, 1, 0x00460001U, 0x00000001U, 1, 1, &S1);
  Check(S1.State.EnPollLimit == 50U, "CAP.TO=1: limit 50 polls");
  Check(S1.State.EnPolls == 50U, "CAP.TO=1: polls equal limit");
  Check(S0.State.EnPollLimit == 50U && S1.State.EnPollLimit == 50U &&
        S0.State.EnPollLimit == S1.State.EnPollLimit,
        "CAP.TO=0 and CAP.TO=1 share the same 50-poll limit");

  Check(Rk5tCapToFromCap(MakeCap(255)) == 255U, "CAP.TO=255 extracted");
  RunSim(RK5T_MODE_QUIESCE, 255, 0x00460001U, 0x00000001U, 1, 1, &S255);
  Check(S255.State.EnPollLimit == 12750U, "CAP.TO=255: limit 12750 polls");
  Check(S255.State.EnPolls == 12750U, "CAP.TO=255: polls equal limit");
}

// 只读模式没有任何写入。按规范与头文件，模式 2 与 0xFFFFFFFF 是
// 未指定的取值，CC.SHN 的 11b 是保留取值，均作为输入核对。
static void TestReadOnly(void) {
  SIM A, B, C, D;
  RunSim(RK5T_MODE_OBSERVE, 1, 0x00460001U, 0x00000001U, 0, 0, &A);
  Check(A.WriteCount == 0, "observe: no CC writes");
  Check(A.PollCount == 0, "observe: no polls");
  Check(A.State.ShnResult == RK5T_RESULT_NONE, "observe: SHN result none");
  Check(A.State.EnResult == RK5T_RESULT_NONE, "observe: EN result none");

  RunSim(2U, 1, 0x00460001U, 0x00000001U, 0, 0, &B);
  Check(B.WriteCount == 0, "unspecified mode 2: no writes");
  RunSim(0xFFFFFFFFU, 1, 0x00460001U, 0x00000001U, 0, 0, &C);
  Check(C.WriteCount == 0, "unspecified mode 0xFFFFFFFF: no writes");

  RunSim(RK5T_MODE_QUIESCE, 1, 0x0046C001U, 0x00000001U, 0, 0, &D);
  Check((D.WriteValues[0] & RK5T_CC_SHN_MASK) == RK5T_CC_SHN_01B,
        "reserved CC.SHN=11b: first write is 01b");
}

// 按头文件，CSTS.SHST 的 11b 是保留取值，不得当作 10b 的关闭完成。
static void TestReservedShst(void) {
  SIM S;
  RunSim(RK5T_MODE_QUIESCE, 1, 0x00460001U, 0x00000001U, 2, 1, &S);
  Check(S.State.ShnResult == RK5T_RESULT_TIMEOUT,
        "reserved SHST=11b: not treated as complete");
  Check(S.State.ShnPolls == RK5T_SHN_POLL_LIMIT,
        "reserved SHST=11b: polls reach limit");
}

// 结果结构的长度与字段偏移固定，供 Armbian 一侧按固定布局解析。
static void TestResultLayout(void) {
  RK5T_QUIESCE_RESULT R;
  memset(&R, 0, sizeof(R));
  Check(sizeof(RK5T_CONTROLLER_RECORD) == 72U, "record size is 72");
  Check(RK5T_VERSION == 2U, "result version is 2");
  Check(sizeof(RK5T_PCI_IO_RECORD) == 48U, "PCI record size is 48");
  Check(sizeof(RK5T_QUIESCE_RESULT) == 584U, "result size is 584");
  Check(offsetof(RK5T_QUIESCE_RESULT, Version) == 0U, "result Version offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, Mode) == 4U, "result Mode offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, ControllerCount) == 8U,
        "result count offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, PciIoRecordCount) == 12U,
        "result PCI record count offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, PciIoHandleCount) == 16U,
        "result PCI handle count offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, LocateHandleStatus) == 24U,
        "result locate status offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, PciReadStatus) == 32U,
        "result read status offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, PciReadIndex) == 40U,
        "result read index offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, ExitBootServicesSeen) == 48U,
        "result exit notification offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, Reserved) == 52U,
        "result reserved offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, PciIoRecords) == 56U,
        "result PCI records offset");
  Check(offsetof(RK5T_QUIESCE_RESULT, Controllers) == 440U,
        "result controllers offset");
  Check((UINT8 *)&R.PciIoRecords[7] - (UINT8 *)&R == 392,
        "result eighth PCI record offset");
  Check((UINT8 *)&R.Controllers[1] - (UINT8 *)&R == 512,
        "result second controller offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, Segment) == 0U, "PCI Segment offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, Bus) == 4U, "PCI Bus offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, Device) == 8U, "PCI Device offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, Function) == 12U, "PCI Function offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, ClassCode) == 16U, "PCI class offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, Reserved) == 19U, "PCI reserved offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, HandleProtocolStatus) == 24U,
        "PCI protocol status offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, GetLocationStatus) == 32U,
        "PCI location status offset");
  Check(offsetof(RK5T_PCI_IO_RECORD, PciReadStatus) == 40U,
        "PCI read status offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, Segment) == 0U, "record Segment offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, Bus) == 4U, "record Bus offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, Device) == 8U, "record Device offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, Function) == 12U,
        "record Function offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, Cap) == 16U, "record Cap offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, IntmsBefore) == 24U,
        "record IntmsBefore offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, CcBefore) == 28U,
        "record CcBefore offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, CstsBefore) == 32U,
        "record CstsBefore offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, IntmsAfter) == 36U,
        "record IntmsAfter offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, CcAfter) == 40U,
        "record CcAfter offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, CstsAfter) == 44U,
        "record CstsAfter offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, CapTo) == 48U, "record CapTo offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, ShnResult) == 52U,
        "record ShnResult offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, ShnPolls) == 56U,
        "record ShnPolls offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, EnResult) == 60U,
        "record EnResult offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, EnPolls) == 64U,
        "record EnPolls offset");
  Check(offsetof(RK5T_CONTROLLER_RECORD, IoStatusLow) == 68U,
        "record IoStatusLow offset");

  R.PciIoHandleCount = 0x100000001ULL;
  R.LocateHandleStatus = RK5T_EFIERR(14);
  R.PciIoRecords[0].ClassCode[0] = 0x02;
  R.PciIoRecords[0].ClassCode[1] = 0x08;
  R.PciIoRecords[0].ClassCode[2] = 0x01;
  R.PciIoRecords[0].PciReadStatus = RK5T_EFIERR(7);
  Check(((UINT8 *)&R)[16] == 1 && ((UINT8 *)&R)[20] == 1,
        "handle count preserves 64 bits in little endian");
  Check(((UINT8 *)&R)[24] == 14 && ((UINT8 *)&R)[31] == 0x80,
        "locate status preserves EFI error bit");
  Check(memcmp((UINT8 *)&R + 72, "\x02\x08\x01", 3) == 0,
        "PCI class serialized in config-space order");
  Check(((UINT8 *)&R)[96] == 7 && ((UINT8 *)&R)[103] == 0x80,
        "PCI read status preserves EFI error bit");
}

static void TestClassCode(void) {
  static const UINT8 Cases[][3] = {
    {0x02, 0x08, 0x01}, {0x01, 0x08, 0x02},
    {0x01, 0x08, 0x01}, {0x00, 0x08, 0x01},
    {0x02, 0x06, 0x01}, {0x02, 0x08, 0x02},
    {0x00, 0x00, 0x00}, {0xFF, 0xFF, 0xFF}
  };
  UINT32 I;
  for (I = 0; I < sizeof(Cases) / sizeof(Cases[0]); I += 1) {
    Check(Rk5tIsNvmeClass(Cases[I]) == ((I == 0) ? 1U : 0U),
          "class: only 02 08 01 matches, including reversed/undefined inputs");
  }
  Check(EfiPciIoWidthUint8 == 0 && ByProtocol == 2, "UEFI enumeration constants");
  Check(sizeof(EFI_GUID) == 16 && sizeof(UINTN) == 8, "UEFI GUID and UINTN sizes");
  Check(offsetof(EFI_PCI_IO_PROTOCOL, Pci) == 48, "UEFI Pci.Read offset");
  Check(offsetof(EFI_PCI_IO_PROTOCOL, GetLocation) == 112, "UEFI GetLocation offset");
  Check(offsetof(EFI_BOOT_SERVICES, LocateHandleBuffer) == 312,
        "UEFI LocateHandleBuffer offset");
}

typedef struct {
  EFI_PCI_IO_PROTOCOL Pci;
  UINT8 ClassCode[3];
  EFI_STATUS ReadStatus;
  EFI_STATUS LocationStatus;
  EFI_STATUS ProtocolStatus;
  UINTN Index;
} MOCK_PCI;

static MOCK_PCI gPci[10];
static EFI_HANDLE gHandles[10];
static UINTN gHandleCount;
static EFI_STATUS gLocateStatus;
static RK5T_QUIESCE_RESULT gSaved;
static UINT32 gVariableWrites;
static UINT32 gRegisterReads;
static UINT32 gRegisterWrites;
static UINT32 gConfigReads;
static UINT32 gDelayCalls;
static const EFI_GUID gExpectedPciGuid =
    {0x4CF5B200, 0x68B8, 0x4CA5, {0x9E, 0xEC, 0xB2, 0x3E, 0x3F, 0x50, 0x02, 0x9A}};

static EFI_STATUS EFIAPI MockLocate(EFI_LOCATE_SEARCH_TYPE SearchType,
    EFI_GUID *Protocol, VOID *SearchKey, UINTN *Count, EFI_HANDLE **Handles) {
  Check(SearchType == ByProtocol && SearchKey == NULL &&
        memcmp(Protocol, &gExpectedPciGuid, sizeof(*Protocol)) == 0,
        "enumeration: search type and firmware PCI GUID");
  if (gLocateStatus == EFI_SUCCESS) {
    *Count = gHandleCount;
    *Handles = gHandles;
  }
  return gLocateStatus;
}

static EFI_STATUS EFIAPI MockHandle(EFI_HANDLE Handle, EFI_GUID *Protocol,
                                     VOID **Interface) {
  MOCK_PCI *P = (MOCK_PCI *)Handle;
  Check(memcmp(Protocol, &gExpectedPciGuid, sizeof(*Protocol)) == 0,
        "enumeration: HandleProtocol uses firmware PCI GUID");
  if (P->ProtocolStatus == EFI_SUCCESS) { *Interface = &P->Pci; }
  return P->ProtocolStatus;
}

static EFI_STATUS EFIAPI MockConfig(EFI_PCI_IO_PROTOCOL *This,
    EFI_PCI_IO_PROTOCOL_WIDTH Width, UINT32 Offset, UINTN Count, VOID *Buffer) {
  MOCK_PCI *P = (MOCK_PCI *)This;
  gConfigReads += 1;
  Check(Width == EfiPciIoWidthUint8 && Offset == 0x09 && Count == 3,
        "enumeration: byte read at 0x09, count 3");
  if (P->ReadStatus == EFI_SUCCESS) { memcpy(Buffer, P->ClassCode, 3); }
  return P->ReadStatus;
}

static EFI_STATUS EFIAPI MockLocation(EFI_PCI_IO_PROTOCOL *This,
    UINTN *Segment, UINTN *Bus, UINTN *Device, UINTN *Function) {
  MOCK_PCI *P = (MOCK_PCI *)This;
  *Segment = 1;
  *Bus = P->Index + 2;
  *Device = 3;
  *Function = 4;
  return P->LocationStatus;
}

static EFI_STATUS EFIAPI MockReadReg(EFI_PCI_IO_PROTOCOL *This,
    EFI_PCI_IO_PROTOCOL_WIDTH Width, UINT8 Bar, UINT64 Offset,
    UINTN Count, VOID *Buffer) {
  (VOID)This;
  gRegisterReads += 1;
  Check(Bar == 0 && Count == 1, "observe: single BAR0 read");
  if (Offset == 0 && Width == EfiPciIoWidthUint64) {
    *(UINT64 *)Buffer = MakeCap(1);
  } else {
    Check(Width == EfiPciIoWidthUint32, "observe: register width");
    *(UINT32 *)Buffer = (Offset == 0x14) ? 0x00460001U : 1U;
  }
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockWriteReg(EFI_PCI_IO_PROTOCOL *This,
    EFI_PCI_IO_PROTOCOL_WIDTH Width, UINT8 Bar, UINT64 Offset,
    UINTN Count, VOID *Buffer) {
  (VOID)This; (VOID)Width; (VOID)Bar; (VOID)Offset; (VOID)Count; (VOID)Buffer;
  gRegisterWrites += 1;
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockCreateEvent(UINT32 Type, EFI_TPL Tpl,
    EFI_EVENT_NOTIFY Notify, const VOID *Context, const EFI_GUID *Guid,
    EFI_EVENT *Event) {
  (VOID)Guid; (VOID)Event;
  Check(Type == EVT_NOTIFY_SIGNAL && Tpl == TPL_NOTIFY &&
        Notify == Rk5tOnExitBootServices && Context == NULL,
        "enumeration: exit notification registration");
  // 在事件注册边界结束入口测试，不加载启动管理器。
  return EFI_OUT_OF_RESOURCES;
}

static EFI_STATUS EFIAPI MockSetVariable(CHAR16 *Name, EFI_GUID *Guid,
    UINT32 Attributes, UINTN Size, VOID *Data) {
  (VOID)Name; (VOID)Guid;
  Check(Attributes == 7 && Size == 584, "variable: attributes 7, length 584");
  memcpy(&gSaved, Data, sizeof(gSaved));
  gVariableWrites += 1;
  return EFI_SUCCESS;
}

static EFI_STATUS EFIAPI MockStall(UINTN Microseconds) {
  Check(Microseconds == 10000000, "failure: wait 10 seconds through mock");
  gDelayCalls += 1;
  return EFI_SUCCESS;
}

static EFI_BOOT_SERVICES gBoot;
static EFI_RUNTIME_SERVICES gRuntime;
static EFI_SYSTEM_TABLE gSystem;

static void SetupEnumeration(UINTN Count) {
  UINTN I;
  memset(gPci, 0, sizeof(gPci));
  memset(&gSaved, 0, sizeof(gSaved));
  memset(&gBoot, 0, sizeof(gBoot));
  memset(&gRuntime, 0, sizeof(gRuntime));
  memset(&gSystem, 0, sizeof(gSystem));
  gHandleCount = Count;
  gLocateStatus = EFI_SUCCESS;
  gVariableWrites = gRegisterReads = gRegisterWrites = gConfigReads = gDelayCalls = 0;
  for (I = 0; I < 10; I += 1) {
    gPci[I].Index = I;
    gPci[I].Pci.Pci.Read = MockConfig;
    gPci[I].Pci.GetLocation = MockLocation;
    gPci[I].Pci.Mem.Read = MockReadReg;
    gPci[I].Pci.Mem.Write = MockWriteReg;
    gHandles[I] = &gPci[I];
  }
  gBoot.LocateHandleBuffer = MockLocate;
  gBoot.HandleProtocol = MockHandle;
  gBoot.CreateEventEx = MockCreateEvent;
  gBoot.Stall = MockStall;
  gRuntime.SetVariable = MockSetVariable;
  gSystem.BootServices = &gBoot;
  gSystem.RuntimeServices = &gRuntime;
}

static void TestEnumeration(void) {
  SetupEnumeration(2);
  memcpy(gPci[0].ClassCode, "\x01\x08\x02", 3);
  memcpy(gPci[1].ClassCode, "\x02\x08\x01", 3);
  Check(efi_main(NULL, &gSystem) == EFI_OUT_OF_RESOURCES, "probe: stop at event boundary");
  Check(gSaved.Version == 2 && gSaved.PciIoHandleCount == 2 &&
        gSaved.PciIoRecordCount == 2 && gSaved.ControllerCount == 1,
        "probe: reversed class rejected, NVMe selected");
  Check(gSaved.PciIoRecords[0].ClassCode[0] == 1 &&
        gSaved.PciIoRecords[1].ClassCode[0] == 2,
        "probe: non-NVMe and NVMe class bytes retained");
  Check(gSaved.PciIoRecords[1].Segment == 1 && gSaved.PciIoRecords[1].Bus == 3 &&
        gSaved.PciIoRecords[1].Device == 3 && gSaved.PciIoRecords[1].Function == 4,
        "probe: complete PCI location retained");
  Check(gSaved.LocateHandleStatus == 0 && gSaved.PciReadStatus == 0 &&
        gSaved.PciIoRecords[1].HandleProtocolStatus == 0 &&
        gSaved.PciIoRecords[1].GetLocationStatus == 0 &&
        gSaved.PciIoRecords[1].PciReadStatus == 0,
        "probe: successful statuses retained");
  Check(gSaved.ExitBootServicesSeen == 0 && gRegisterReads == 0 && gDelayCalls == 1,
        "probe: early diagnostic is not a register snapshot");
  Rk5tOnExitBootServices(NULL, NULL);
  Check(gSaved.ExitBootServicesSeen == 1 && gSaved.Mode == RK5T_MODE_OBSERVE &&
        gSaved.Controllers[0].Bus == 3 && gSaved.Controllers[0].CcBefore == 0x00460001U,
        "observe callback: selected controller sampled");
  Check(gSaved.PciIoRecordCount == 2 && gSaved.PciIoRecords[0].ClassCode[2] == 2,
        "observe callback: enumeration diagnostics preserved");
  Check(gRegisterReads == 7 && gRegisterWrites == 0 && gVariableWrites == 2,
        "observe callback: read only and one variable write");
  Rk5tOnExitBootServices(NULL, NULL);
  Check(gVariableWrites == 2 && gRegisterReads == 7, "observe callback: repeated event ignored");

  SetupEnumeration(10);
  memcpy(gPci[7].ClassCode, "\x02\x08\x01", 3);
  memcpy(gPci[8].ClassCode, "\x02\x08\x01", 3);
  memcpy(gPci[9].ClassCode, "\x02\x08\x01", 3);
  (VOID)efi_main(NULL, &gSystem);
  Check(gSaved.PciIoHandleCount == 10 && gSaved.PciIoRecordCount == 8 &&
        gSaved.ControllerCount == 2 && gConfigReads == 10 && gSaved.PciReadIndex == 9,
        "probe: all handles scanned, diagnostics limited to 8, controllers to 2");
  Check(gSaved.PciIoRecords[7].Bus == 9 && Rk5tPciIo[1] == &gPci[8].Pci,
        "probe: eighth record retained and later NVMe selected");

  SetupEnumeration(0);
  gLocateStatus = RK5T_EFIERR(14);
  Check(efi_main(NULL, &gSystem) == gLocateStatus && gVariableWrites == 1 &&
        gSaved.LocateHandleStatus == gLocateStatus && gSaved.PciIoHandleCount == 0 &&
        gSaved.PciIoRecordCount == 0 && gSaved.PciReadStatus == RK5T_STATUS_NOT_ATTEMPTED,
        "probe: EFI_NOT_FOUND persisted without pretending config was read");

  SetupEnumeration(1);
  gPci[0].ReadStatus = RK5T_EFIERR(7);
  Check(efi_main(NULL, &gSystem) == gPci[0].ReadStatus && gVariableWrites == 1 &&
        gSaved.PciReadStatus == gPci[0].ReadStatus &&
        gSaved.PciIoRecords[0].PciReadStatus == gPci[0].ReadStatus &&
        gSaved.PciIoRecords[0].Bus == 2 && gSaved.ControllerCount == 0,
        "probe: config failure and location persisted");

  SetupEnumeration(10);
  gPci[9].ReadStatus = RK5T_EFIERR(7);
  (VOID)efi_main(NULL, &gSystem);
  Check(gSaved.PciIoRecordCount == 8 && gSaved.PciReadStatus == RK5T_EFIERR(7) &&
        gSaved.PciReadIndex == 9 && gSaved.ControllerCount == 0,
        "probe: config failure beyond diagnostic limit retained");

  SetupEnumeration(1);
  gPci[0].ProtocolStatus = RK5T_EFIERR(3);
  (VOID)efi_main(NULL, &gSystem);
  Check(gSaved.PciIoRecords[0].HandleProtocolStatus == RK5T_EFIERR(3) &&
        gSaved.PciIoRecords[0].GetLocationStatus == RK5T_STATUS_NOT_ATTEMPTED &&
        gSaved.PciIoRecords[0].PciReadStatus == RK5T_STATUS_NOT_ATTEMPTED && gConfigReads == 0,
        "probe: HandleProtocol failure does not look like zero class");

  SetupEnumeration(1);
  gPci[0].LocationStatus = RK5T_EFIERR(7);
  memcpy(gPci[0].ClassCode, "\x02\x08\x01", 3);
  (VOID)efi_main(NULL, &gSystem);
  Check(gSaved.PciIoRecords[0].GetLocationStatus == RK5T_EFIERR(7) &&
        gSaved.PciIoRecords[0].Bus == 0 && gSaved.PciIoRecords[0].ClassCode[0] == 2 &&
        gSaved.ControllerCount == 0, "probe: location failure keeps class but invalidates BDF");

  SetupEnumeration(0);
  (VOID)efi_main(NULL, &gSystem);
  Check(gSaved.LocateHandleStatus == 0 && gSaved.PciIoHandleCount == 0 &&
        gSaved.PciIoRecordCount == 0 && gSaved.PciReadStatus == RK5T_STATUS_NOT_ATTEMPTED,
        "probe: successful empty enumeration remains distinguishable");
}

int main(void) {
  TestClassCode();
  TestEnumeration();
  TestNormalShutdown();
  TestTimeout();
  TestCapTo();
  TestReadOnly();
  TestReservedShst();
  TestResultLayout();
  printf("%d checks, %d FAIL\n", gChecks, gFails);
  return (gFails == 0) ? 0 : 1;
}
