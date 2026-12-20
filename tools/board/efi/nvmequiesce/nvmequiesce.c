// nvmequiesce.c：退出固件前让 NVMe 控制器静默的 UEFI 应用。
// 同一份源码按 RK5T_QUIESCE_MODE 编出两个文件：0 是 nvmeobserve.efi（只读），
// 1 是 nvmequiesce.efi（关闭控制器）。程序只经一次性启动项运行，不进启动顺序。
// 入口枚举控制器并登记 ExitBootServices 通知，再加载启动管理器；
// 通知函数只读寄存器或按规范关闭控制器，最后写一次固件变量。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：KMD-HIB-PLAT

#include "uefi.h"
#include "quiesce.h"

#ifndef RK5T_QUIESCE_MODE
#define RK5T_QUIESCE_MODE  0
#endif

static const UINT32 Rk5tMode =
    (RK5T_QUIESCE_MODE == 1) ? RK5T_MODE_QUIESCE : RK5T_MODE_OBSERVE;

// 协议 GUID 与变量 GUID。变量 GUID 为本程序自定义，供 Armbian 一侧按名字查找。
static EFI_GUID Rk5tPciIoGuid =
    {0x4CF5B200, 0x68B8, 0x4CA5, {0x9E, 0xEC, 0xB2, 0x3E, 0x3F, 0x50, 0x02, 0x9A}};
static EFI_GUID Rk5tLoadedImageGuid =
    {0x5B1B31A1, 0x9562, 0x11D2, {0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static EFI_GUID Rk5tDevicePathGuid =
    {0x09576E91, 0x6D3F, 0x11D2, {0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B}};
static EFI_GUID Rk5tExitBootServicesGuid =
    {0x27ABF055, 0xB1B8, 0x4C26, {0x80, 0x48, 0x74, 0x8F, 0x37, 0xBA, 0xA2, 0xDF}};
static EFI_GUID Rk5tVariableGuid =
    {0x2B1A5F0E, 0x6D3A, 0x4E77, {0x9C, 0x41, 0x72, 0x0B, 0x55, 0x8E, 0x31, 0xD0}};

static CHAR16 Rk5tVariableName[] = {
  (CHAR16)'R', (CHAR16)'k', (CHAR16)'5', (CHAR16)'t', (CHAR16)'N',
  (CHAR16)'v', (CHAR16)'m', (CHAR16)'e', (CHAR16)'Q', (CHAR16)'u',
  (CHAR16)'i', (CHAR16)'e', (CHAR16)'s', (CHAR16)'c', (CHAR16)'e',
  (CHAR16)0
};

// 全局状态：通知函数在 ExitBootServices 时运行，不分配内存，只使用静态存储。
static EFI_SYSTEM_TABLE    *Rk5tSystemTable;
static EFI_PCI_IO_PROTOCOL *Rk5tPciIo[RK5T_MAX_CONTROLLERS];
static UINT32  Rk5tSegment[RK5T_MAX_CONTROLLERS];
static UINT32  Rk5tBus[RK5T_MAX_CONTROLLERS];
static UINT32  Rk5tDevice[RK5T_MAX_CONTROLLERS];
static UINT32  Rk5tFunction[RK5T_MAX_CONTROLLERS];
static UINT32  Rk5tControllerCount;
static RK5T_QUIESCE_RESULT Rk5tResult;
static volatile UINT8 Rk5tNotified;
static UINT64  Rk5tPathStorage[128];  // 1024 字节，按 8 字节对齐存放设备路径

// 字符与内存操作自行实现，不依赖 C 运行库。
static VOID Rk5tZeroMem(VOID *Dst, UINTN Bytes) {
  UINT8 *P = (UINT8 *)Dst;
  while (Bytes != 0) { *P = 0; P += 1; Bytes -= 1; }
}

static UINTN Rk5tAsciiLen(const CHAR8 *S) {
  UINTN N = 0;
  while (S[N] != 0) { N += 1; }
  return N;
}

// 按字节写 UTF-16，避免设备路径缓冲区出现未对齐的 16 位写入。
static VOID Rk5tAsciiToUtf16(UINT8 *Dst, const CHAR8 *Src) {
  while (*Src != 0) {
    Dst[0] = (UINT8)*Src;
    Dst[1] = 0;
    Src += 1;
    Dst += 2;
  }
  Dst[0] = 0;
  Dst[1] = 0;
}

// 控制台输出一行英文：步骤、取值与状态码，供维护者判读失败原因。
// 状态码以 16 位十六进制写出，可直接对应 UEFI 错误码。
static VOID Rk5tConsole(EFI_SYSTEM_TABLE *ST, const CHAR8 *Step,
                        UINT32 Value, EFI_STATUS Status) {
  CHAR16 Buf[256];
  UINTN I = 0;
  const CHAR8 *P;
  UINT32 K;
  UINT8 Nibble;

  P = "Rk5tNvmeQuiesce: ";
  while (*P != 0 && I < 200) { Buf[I] = (CHAR16)(UINT8)*P; P += 1; I += 1; }
  P = Step;
  while (*P != 0 && I < 200) { Buf[I] = (CHAR16)(UINT8)*P; P += 1; I += 1; }
  P = " value=0x";
  while (*P != 0 && I < 200) { Buf[I] = (CHAR16)(UINT8)*P; P += 1; I += 1; }
  for (K = 0; K < 8; K += 1) {
    Nibble = (UINT8)((Value >> ((7 - K) * 4)) & 0xFU);
    Buf[I] = (CHAR16)((Nibble < 10) ? ('0' + Nibble) : ('A' + Nibble - 10));
    I += 1;
  }
  P = " status=0x";
  while (*P != 0 && I < 200) { Buf[I] = (CHAR16)(UINT8)*P; P += 1; I += 1; }
  for (K = 0; K < 16; K += 1) {
    Nibble = (UINT8)((Status >> ((15 - K) * 4)) & 0xFU);
    Buf[I] = (CHAR16)((Nibble < 10) ? ('0' + Nibble) : ('A' + Nibble - 10));
    I += 1;
  }
  Buf[I] = (CHAR16)'\r'; I += 1;
  Buf[I] = (CHAR16)'\n'; I += 1;
  Buf[I] = 0;

  if (ST->ConOut != NULL && ST->ConOut->OutputString != NULL) {
    ST->ConOut->OutputString(ST->ConOut, Buf);
  }
}

static EFI_STATUS Rk5tWriteResult(EFI_SYSTEM_TABLE *ST) {
  Rk5tResult.ControllerCount = Rk5tControllerCount;
  return ST->RuntimeServices->SetVariable(
      Rk5tVariableName, &Rk5tVariableGuid,
      EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
          EFI_VARIABLE_RUNTIME_ACCESS,
      sizeof(Rk5tResult), &Rk5tResult);
}

// 入口失败时不会收到退出固件通知，因此返回前也须保存诊断。
static EFI_STATUS Rk5tFail(EFI_SYSTEM_TABLE *ST, const CHAR8 *Step,
                           UINT32 Value, EFI_STATUS Status) {
  EFI_STATUS VariableStatus;
  Rk5tConsole(ST, Step, Value, Status);
  VariableStatus = Rk5tWriteResult(ST);
  if (VariableStatus != EFI_SUCCESS) {
    Rk5tConsole(ST, "SetVariable diagnostics", sizeof(Rk5tResult), VariableStatus);
  }
  ST->BootServices->Stall(10 * 1000 * 1000);
  return Status;
}

static EFI_STATUS Rk5tReadReg32(EFI_PCI_IO_PROTOCOL *PciIo, UINT64 Offset,
                                UINT32 *Value) {
  return PciIo->Mem.Read(PciIo, EfiPciIoWidthUint32, 0, Offset, 1, Value);
}

static EFI_STATUS Rk5tWriteReg32(EFI_PCI_IO_PROTOCOL *PciIo, UINT64 Offset,
                                 UINT32 Value) {
  UINT32 V = Value;
  return PciIo->Mem.Write(PciIo, EfiPciIoWidthUint32, 0, Offset, 1, &V);
}

static EFI_STATUS Rk5tReadReg64(EFI_PCI_IO_PROTOCOL *PciIo, UINT64 Offset,
                                UINT64 *Value) {
  return PciIo->Mem.Read(PciIo, EfiPciIoWidthUint64, 0, Offset, 1, Value);
}

// 取本程序所在设备的设备路径，追加指向 bootmgfw.efi 的文件路径节点与结束节点。
// 设备路径存放在静态缓冲区，不分配内存。
static EFI_STATUS Rk5tBuildBootPath(EFI_SYSTEM_TABLE *ST, EFI_HANDLE DeviceHandle,
                                    EFI_DEVICE_PATH_PROTOCOL **OutPath) {
  EFI_DEVICE_PATH_PROTOCOL *DevPath = NULL;
  EFI_DEVICE_PATH_PROTOCOL *Node;
  EFI_DEVICE_PATH_PROTOCOL *FilePath;
  EFI_DEVICE_PATH_PROTOCOL *End;
  UINT8 *Dst = (UINT8 *)Rk5tPathStorage;
  UINTN PrefixLen = 0;
  UINTN NodeLen;
  UINTN PathChars;
  UINTN I;
  EFI_STATUS Status;
  const CHAR8 *Ascii = "\\EFI\\Microsoft\\Boot\\bootmgfw.efi";

  Status = ST->BootServices->HandleProtocol(
      DeviceHandle, &Rk5tDevicePathGuid, (VOID **)&DevPath);
  if (Status != EFI_SUCCESS) { return Status; }

  Node = DevPath;
  while (Node->Type != RK5T_DP_TYPE_END) {
    NodeLen = (UINTN)Node->Length[0] | ((UINTN)Node->Length[1] << 8);
    if (NodeLen < 4) { return EFI_INVALID_PARAMETER; }
    PrefixLen += NodeLen;
    Node = (EFI_DEVICE_PATH_PROTOCOL *)((UINT8 *)Node + NodeLen);
  }

  PathChars = Rk5tAsciiLen(Ascii);
  NodeLen = 4 + (PathChars + 1) * 2;
  if (PrefixLen + NodeLen + 4 > sizeof(Rk5tPathStorage)) {
    return EFI_OUT_OF_RESOURCES;
  }
  for (I = 0; I < PrefixLen; I += 1) { Dst[I] = ((UINT8 *)DevPath)[I]; }

  FilePath = (EFI_DEVICE_PATH_PROTOCOL *)(Dst + PrefixLen);
  FilePath->Type = RK5T_DP_TYPE_MEDIA;
  FilePath->SubType = RK5T_DP_SUBTYPE_FILEPATH;
  FilePath->Length[0] = (UINT8)(NodeLen & 0xFFU);
  FilePath->Length[1] = (UINT8)((NodeLen >> 8) & 0xFFU);
  Rk5tAsciiToUtf16(Dst + PrefixLen + 4, Ascii);

  End = (EFI_DEVICE_PATH_PROTOCOL *)(Dst + PrefixLen + NodeLen);
  End->Type = RK5T_DP_TYPE_END;
  End->SubType = RK5T_DP_SUBTYPE_END_ALL;
  End->Length[0] = 4;
  End->Length[1] = 0;

  *OutPath = (EFI_DEVICE_PATH_PROTOCOL *)Dst;
  return EFI_SUCCESS;
}

// 在 ExitBootServices 通知里处理一个控制器。
// 只经 PciIo->Mem.Read/Write 与 gBS->Stall 访问硬件，不分配内存。
static VOID Rk5tQuiesceOne(UINT32 Index, RK5T_CONTROLLER_RECORD *R) {
  EFI_PCI_IO_PROTOCOL *PciIo = Rk5tPciIo[Index];
  EFI_SYSTEM_TABLE *ST = Rk5tSystemTable;
  UINT64 Cap = 0;
  UINT32 IntmsBefore = 0, CcBefore = 0, CstsBefore = 0;
  UINT32 IntmsAfter = 0, CcAfter = 0, CstsAfter = 0;
  UINT32 CstsObserved;
  UINT32 CapTo;
  UINT32 IoFailed = 0;
  UINT32 Guard;
  UINT32 MaxSteps;
  EFI_STATUS Status;
  RK5T_QUIESCE_STATE S;
  RK5T_QUIESCE_ACTION A;

  R->Segment = Rk5tSegment[Index];
  R->Bus = Rk5tBus[Index];
  R->Device = Rk5tDevice[Index];
  R->Function = Rk5tFunction[Index];

  Status = Rk5tReadReg64(PciIo, 0x00, &Cap);
  if (Status == EFI_SUCCESS) { Status = Rk5tReadReg32(PciIo, 0x0C, &IntmsBefore); }
  if (Status == EFI_SUCCESS) { Status = Rk5tReadReg32(PciIo, 0x14, &CcBefore); }
  if (Status == EFI_SUCCESS) { Status = Rk5tReadReg32(PciIo, 0x1C, &CstsBefore); }
  R->Cap = Cap;
  R->IntmsBefore = IntmsBefore;
  R->CcBefore = CcBefore;
  R->CstsBefore = CstsBefore;
  CapTo = Rk5tCapToFromCap(Cap);
  R->CapTo = CapTo;

  if (Status != EFI_SUCCESS) {
    R->IoStatusLow = (UINT32)Status;
    R->ShnResult = RK5T_RESULT_IO_ERROR;
    R->EnResult = RK5T_RESULT_IO_ERROR;
    return;
  }

  Rk5tQuiesceInit(Rk5tMode, CapTo, CcBefore, &S);
  CstsObserved = CstsBefore;
  MaxSteps = S.ShnPollLimit + S.EnPollLimit + 8;
  for (Guard = 0; Guard < MaxSteps; Guard += 1) {
    Rk5tQuiesceAdvance(&S, CstsObserved, &A);
    if (A.Op == RK5T_OP_DONE) { break; }
    if (A.Op == RK5T_OP_WRITE_CC) {
      Status = Rk5tWriteReg32(PciIo, 0x14, A.WriteCc);
      if (Status != EFI_SUCCESS) {
        R->IoStatusLow = (UINT32)Status;
        if (S.Phase == RK5T_PHASE_SHN_FIRST) {
          R->ShnResult = RK5T_RESULT_IO_ERROR;
        } else {
          R->EnResult = RK5T_RESULT_IO_ERROR;
        }
        IoFailed = 1;
        break;
      }
    } else {
      ST->BootServices->Stall(A.StallUs);
      Status = Rk5tReadReg32(PciIo, 0x1C, &CstsObserved);
      if (Status != EFI_SUCCESS) {
        R->IoStatusLow = (UINT32)Status;
        if (A.PollSubject == RK5T_POLL_SHST) {
          R->ShnResult = RK5T_RESULT_IO_ERROR;
        } else {
          R->EnResult = RK5T_RESULT_IO_ERROR;
        }
        IoFailed = 1;
        break;
      }
    }
  }

  if (IoFailed == 0) {
    R->ShnResult = S.ShnResult;
    R->EnResult = S.EnResult;
  }
  R->ShnPolls = S.ShnPolls;
  R->EnPolls = S.EnPolls;

  // 关闭后再读一次寄存器，记录控制器最终状态。
  Status = Rk5tReadReg32(PciIo, 0x0C, &IntmsAfter);
  if (Status == EFI_SUCCESS) { R->IntmsAfter = IntmsAfter; }
  else { R->IoStatusLow = (UINT32)Status; }
  Status = Rk5tReadReg32(PciIo, 0x14, &CcAfter);
  if (Status == EFI_SUCCESS) { R->CcAfter = CcAfter; }
  else { R->IoStatusLow = (UINT32)Status; }
  Status = Rk5tReadReg32(PciIo, 0x1C, &CstsAfter);
  if (Status == EFI_SUCCESS) { R->CstsAfter = CstsAfter; }
  else { R->IoStatusLow = (UINT32)Status; }
}

// ExitBootServices 事件组通知。入口按标志返回，保证多次触发时只执行一次。
static VOID EFIAPI Rk5tOnExitBootServices(EFI_EVENT Event, VOID *Context) {
  EFI_SYSTEM_TABLE *ST = Rk5tSystemTable;
  UINT32 Index;
  (VOID)Event;
  (VOID)Context;

  if (Rk5tNotified != 0) { return; }
  Rk5tNotified = 1;
  Rk5tResult.ExitBootServicesSeen = 1;

  for (Index = 0; Index < Rk5tControllerCount; Index += 1) {
    Rk5tQuiesceOne(Index, &Rk5tResult.Controllers[Index]);
  }

  Rk5tWriteResult(ST);
}

EFI_STATUS EFIAPI efi_main(EFI_HANDLE ImageHandle, EFI_SYSTEM_TABLE *ST) {
  EFI_HANDLE *Handles = NULL;
  UINTN HandleCount = 0;
  UINTN Index;
  UINT32 Skipped = 0;
  EFI_EVENT Event = NULL;
  EFI_LOADED_IMAGE_PROTOCOL *LoadedImage = NULL;
  EFI_DEVICE_PATH_PROTOCOL *BootPath = NULL;
  EFI_HANDLE BootImage = NULL;
  UINTN ExitDataSize = 0;
  CHAR16 *ExitData = NULL;
  EFI_STATUS Status;

  Rk5tSystemTable = ST;
  Rk5tControllerCount = 0;
  Rk5tNotified = 0;
  Rk5tZeroMem(&Rk5tResult, sizeof(Rk5tResult));
  Rk5tResult.Version = RK5T_VERSION;
  Rk5tResult.Mode = Rk5tMode;
  Rk5tResult.LocateHandleStatus = RK5T_STATUS_NOT_ATTEMPTED;
  Rk5tResult.PciReadStatus = RK5T_STATUS_NOT_ATTEMPTED;
  for (Index = 0; Index < RK5T_MAX_PCI_RECORDS; Index += 1) {
    Rk5tResult.PciIoRecords[Index].HandleProtocolStatus = RK5T_STATUS_NOT_ATTEMPTED;
    Rk5tResult.PciIoRecords[Index].GetLocationStatus = RK5T_STATUS_NOT_ATTEMPTED;
    Rk5tResult.PciIoRecords[Index].PciReadStatus = RK5T_STATUS_NOT_ATTEMPTED;
  }

  Status = ST->BootServices->LocateHandleBuffer(
      ByProtocol, &Rk5tPciIoGuid, NULL, &HandleCount, &Handles);
  Rk5tResult.LocateHandleStatus = Status;
  if (Status != EFI_SUCCESS) {
    return Rk5tFail(ST, "LocateHandleBuffer PciIo", 0, Status);
  }
  Rk5tResult.PciIoHandleCount = HandleCount;

  for (Index = 0; Index < HandleCount; Index += 1) {
    EFI_PCI_IO_PROTOCOL *PciIo = NULL;
    RK5T_PCI_IO_RECORD *Record = NULL;
    UINT8 ClassCode[3] = {0, 0, 0};
    UINTN Seg = 0, Bus = 0, Dev = 0, Fun = 0;
    EFI_STATUS LocationStatus = EFI_SUCCESS;
    UINT32 IsNvme;

    if (Index < RK5T_MAX_PCI_RECORDS) {
      Record = &Rk5tResult.PciIoRecords[Index];
      Rk5tResult.PciIoRecordCount += 1;
    }
    Status = ST->BootServices->HandleProtocol(
        Handles[Index], &Rk5tPciIoGuid, (VOID **)&PciIo);
    if (Record != NULL) { Record->HandleProtocolStatus = Status; }
    if (Status != EFI_SUCCESS) {
      return Rk5tFail(ST, "HandleProtocol PciIo", (UINT32)Index, Status);
    }

    Status = PciIo->Pci.Read(PciIo, EfiPciIoWidthUint8, 0x09, 3, ClassCode);
    Rk5tResult.PciReadStatus = Status;
    Rk5tResult.PciReadIndex = Index;
    IsNvme = (Status == EFI_SUCCESS) && Rk5tIsNvmeClass(ClassCode);
    if (Record != NULL) {
      Record->PciReadStatus = Status;
      Record->ClassCode[0] = ClassCode[0];
      Record->ClassCode[1] = ClassCode[1];
      Record->ClassCode[2] = ClassCode[2];
    }
    if (Record != NULL || IsNvme) {
      LocationStatus = PciIo->GetLocation(PciIo, &Seg, &Bus, &Dev, &Fun);
      if (Record != NULL) {
        Record->GetLocationStatus = LocationStatus;
        if (LocationStatus == EFI_SUCCESS) {
          Record->Segment = (UINT32)Seg;
          Record->Bus = (UINT32)Bus;
          Record->Device = (UINT32)Dev;
          Record->Function = (UINT32)Fun;
        }
      }
    }
    if (Status != EFI_SUCCESS) {
      return Rk5tFail(ST, "Pci.Read class code", (UINT32)Index, Status);
    }
    if (LocationStatus != EFI_SUCCESS) {
      return Rk5tFail(ST, "GetLocation", (UINT32)Index, LocationStatus);
    }

    if (IsNvme) {
      if (Rk5tControllerCount < RK5T_MAX_CONTROLLERS) {
        Rk5tPciIo[Rk5tControllerCount] = PciIo;
        Rk5tSegment[Rk5tControllerCount] = (UINT32)Seg;
        Rk5tBus[Rk5tControllerCount] = (UINT32)Bus;
        Rk5tDevice[Rk5tControllerCount] = (UINT32)Dev;
        Rk5tFunction[Rk5tControllerCount] = (UINT32)Fun;
        Rk5tControllerCount += 1;
      } else {
        Skipped += 1;
      }
    }
  }

  if (Skipped != 0) {
    // 多于两个控制器：写一行说明后跳过，结果结构只保留前两个。
    Rk5tConsole(ST, "NVMe controllers skipped (limit 2)", Skipped, EFI_SUCCESS);
  }

  // 登记 ExitBootServices 事件组通知。
  Status = ST->BootServices->CreateEventEx(
      EVT_NOTIFY_SIGNAL, TPL_NOTIFY, Rk5tOnExitBootServices, NULL,
      &Rk5tExitBootServicesGuid, &Event);
  if (Status != EFI_SUCCESS) {
    return Rk5tFail(ST, "CreateEventEx ExitBootServices", 0, Status);
  }

  // 取本程序所在设备，拼启动管理器的设备路径，加载并启动。
  Status = ST->BootServices->HandleProtocol(
      ImageHandle, &Rk5tLoadedImageGuid, (VOID **)&LoadedImage);
  if (Status != EFI_SUCCESS) {
    return Rk5tFail(ST, "HandleProtocol LoadedImage", 0, Status);
  }

  Status = Rk5tBuildBootPath(ST, LoadedImage->DeviceHandle, &BootPath);
  if (Status != EFI_SUCCESS) {
    return Rk5tFail(ST, "build bootmgfw device path", 0, Status);
  }

  Status = ST->BootServices->LoadImage(
      0, ImageHandle, BootPath, NULL, 0, &BootImage);
  if (Status != EFI_SUCCESS) {
    return Rk5tFail(ST, "LoadImage bootmgfw", 0, Status);
  }

  Status = ST->BootServices->StartImage(BootImage, &ExitDataSize, &ExitData);
  // StartImage 正常交出控制权；返回即按失败处理。
  return Rk5tFail(ST, "StartImage bootmgfw returned", (UINT32)ExitDataSize, Status);
}
