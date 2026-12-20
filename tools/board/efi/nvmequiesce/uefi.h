// uefi.h：本程序用到的 UEFI 类型、协议与服务定义。
// 字段顺序按固件源码树 MdePkg 的对应头文件核对；只保留本程序使用的部分。
// 本程序不依赖 EDK2 头文件与 C 运行库，因此这里自行定义定宽整数与调用约定。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：KMD-HIB-PLAT

#ifndef RK5T_UEFI_H
#define RK5T_UEFI_H

// AArch64 与 x64 上指针与 UINTN 均为 64 位；本程序只按这两个字长编译。
typedef unsigned char       UINT8;
typedef unsigned short      UINT16;
typedef unsigned int        UINT32;
typedef unsigned long long  UINT64;
typedef signed int          INT32;
typedef unsigned long long  UINTN;
typedef char                CHAR8;
typedef UINT16              CHAR16;
typedef void                VOID;
typedef UINT8               BOOLEAN;

#ifndef NULL
#define NULL  ((VOID *)0)
#endif

// ARM64 上 MSVC 与 GCC 的默认调用约定都符合 UEFI 使用的 AAPCS64。
#define EFIAPI

// 状态码：最高位为 1 表示错误，低位是错误号。
typedef UINTN  EFI_STATUS;
#define RK5T_MAX_BIT     0x8000000000000000ULL
#define RK5T_EFIERR(n)   ((EFI_STATUS)(RK5T_MAX_BIT | (UINT64)(n)))
#define EFI_SUCCESS             ((EFI_STATUS)0)
#define EFI_INVALID_PARAMETER   RK5T_EFIERR(2)
#define EFI_OUT_OF_RESOURCES    RK5T_EFIERR(9)

typedef VOID   *EFI_HANDLE;
typedef VOID   *EFI_EVENT;
typedef UINTN   EFI_TPL;

// GUID：16 字节，字段顺序与固件源码树的 GUID 一致。
typedef struct {
  UINT32  Data1;
  UINT16  Data2;
  UINT16  Data3;
  UINT8   Data4[8];
} EFI_GUID;

// 各服务表的公共表头：24 字节。
typedef struct {
  UINT64  Signature;
  UINT32  Revision;
  UINT32  HeaderSize;
  UINT32  CRC32;
  UINT32  Reserved;
} EFI_TABLE_HEADER;

// 设备路径节点：4 字节头，按 1 字节对齐。
typedef struct {
  UINT8  Type;
  UINT8  SubType;
  UINT8  Length[2];
} EFI_DEVICE_PATH_PROTOCOL;

#define RK5T_DP_TYPE_MEDIA        0x04
#define RK5T_DP_TYPE_END          0x7F
#define RK5T_DP_SUBTYPE_FILEPATH  0x04
#define RK5T_DP_SUBTYPE_END_ALL   0xFF

// 控制台输出协议：只保留前两个函数指针，OutputString 位于偏移 8。
// 其余字段本程序不访问，不在此声明。
typedef struct {
  VOID      *Reset;
  EFI_STATUS (EFIAPI *OutputString)(VOID *This, CHAR16 *String);
} EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL;

struct EFI_SYSTEM_TABLE;
typedef struct EFI_SYSTEM_TABLE EFI_SYSTEM_TABLE;

// Loaded Image 协议：只保留到 FilePath 的五个字段，偏移与固件源码树一致。
typedef struct {
  UINT32                     Revision;
  EFI_HANDLE                 ParentHandle;
  EFI_SYSTEM_TABLE          *SystemTable;
  EFI_HANDLE                 DeviceHandle;
  EFI_DEVICE_PATH_PROTOCOL  *FilePath;
} EFI_LOADED_IMAGE_PROTOCOL;

// PCI I/O 协议：宽度枚举、访问结构与主体字段顺序按固件源码树的 PciIo.h。
typedef enum {
  EfiPciIoWidthUint8 = 0,
  EfiPciIoWidthUint16,
  EfiPciIoWidthUint32,
  EfiPciIoWidthUint64,
  EfiPciIoWidthMaximum
} EFI_PCI_IO_PROTOCOL_WIDTH;

typedef struct EFI_PCI_IO_PROTOCOL EFI_PCI_IO_PROTOCOL;

typedef EFI_STATUS (EFIAPI *EFI_PCI_IO_PROTOCOL_IO_MEM)(
  EFI_PCI_IO_PROTOCOL        *This,
  EFI_PCI_IO_PROTOCOL_WIDTH   Width,
  UINT8                       BarIndex,
  UINT64                      Offset,
  UINTN                       Count,
  VOID                       *Buffer
  );

typedef EFI_STATUS (EFIAPI *EFI_PCI_IO_PROTOCOL_CONFIG)(
  EFI_PCI_IO_PROTOCOL        *This,
  EFI_PCI_IO_PROTOCOL_WIDTH   Width,
  UINT32                      Offset,
  UINTN                       Count,
  VOID                       *Buffer
  );

typedef EFI_STATUS (EFIAPI *EFI_PCI_IO_PROTOCOL_GET_LOCATION)(
  EFI_PCI_IO_PROTOCOL  *This,
  UINTN                *SegmentNumber,
  UINTN                *BusNumber,
  UINTN                *DeviceNumber,
  UINTN                *FunctionNumber
  );

typedef struct {
  EFI_PCI_IO_PROTOCOL_IO_MEM  Read;
  EFI_PCI_IO_PROTOCOL_IO_MEM  Write;
} EFI_PCI_IO_PROTOCOL_ACCESS;

typedef struct {
  EFI_PCI_IO_PROTOCOL_CONFIG  Read;
  EFI_PCI_IO_PROTOCOL_CONFIG  Write;
} EFI_PCI_IO_PROTOCOL_CONFIG_ACCESS;

// 主体字段顺序固定：PollMem、PollIo、Mem、Io、Pci、六个 DMA 服务、GetLocation、
// 三个属性服务，最后是两个 ROM 字段。未调用的函数用 VOID* 占位，保证偏移不变。
struct EFI_PCI_IO_PROTOCOL {
  VOID                              *PollMem;
  VOID                              *PollIo;
  EFI_PCI_IO_PROTOCOL_ACCESS         Mem;
  EFI_PCI_IO_PROTOCOL_ACCESS         Io;
  EFI_PCI_IO_PROTOCOL_CONFIG_ACCESS  Pci;
  VOID                              *CopyMem;
  VOID                              *Map;
  VOID                              *Unmap;
  VOID                              *AllocateBuffer;
  VOID                              *FreeBuffer;
  VOID                              *Flush;
  EFI_PCI_IO_PROTOCOL_GET_LOCATION   GetLocation;
  VOID                              *Attributes;
  VOID                              *GetBarAttributes;
  VOID                              *SetBarAttributes;
  UINT64                             RomSize;
  VOID                              *RomImage;
};

// 本程序调用的启动服务与运行时服务签名。
typedef EFI_STATUS (EFIAPI *EFI_HANDLE_PROTOCOL)(
  EFI_HANDLE Handle, EFI_GUID *Protocol, VOID **Interface
  );

typedef VOID (EFIAPI *EFI_EVENT_NOTIFY)(EFI_EVENT Event, VOID *Context);

typedef EFI_STATUS (EFIAPI *EFI_CREATE_EVENT_EX)(
  UINT32 Type, EFI_TPL NotifyTpl, EFI_EVENT_NOTIFY NotifyFunction,
  const VOID *NotifyContext, const EFI_GUID *EventGroup, EFI_EVENT *Event
  );

typedef EFI_STATUS (EFIAPI *EFI_IMAGE_LOAD)(
  BOOLEAN BootPolicy, EFI_HANDLE ParentImageHandle,
  EFI_DEVICE_PATH_PROTOCOL *DevicePath, VOID *SourceBuffer,
  UINTN SourceSize, EFI_HANDLE *ImageHandle
  );

typedef EFI_STATUS (EFIAPI *EFI_IMAGE_START)(
  EFI_HANDLE ImageHandle, UINTN *ExitDataSize, CHAR16 **ExitData
  );

typedef EFI_STATUS (EFIAPI *EFI_STALL)(UINTN Microseconds);

typedef enum {
  AllHandles,
  ByRegisterNotify,
  ByProtocol
} EFI_LOCATE_SEARCH_TYPE;

typedef EFI_STATUS (EFIAPI *EFI_LOCATE_HANDLE_BUFFER)(
  EFI_LOCATE_SEARCH_TYPE SearchType, EFI_GUID *Protocol, VOID *SearchKey,
  UINTN *NoHandles, EFI_HANDLE **Buffer
  );

typedef EFI_STATUS (EFIAPI *EFI_SET_VARIABLE)(
  CHAR16 *VariableName, EFI_GUID *VendorGuid, UINT32 Attributes,
  UINTN DataSize, VOID *Data
  );

// 启动服务表：字段顺序按固件源码树的 UefiSpec.h，未调用的字段用 VOID* 占位。
typedef struct {
  EFI_TABLE_HEADER            Hdr;
  VOID                       *RaiseTPL;
  VOID                       *RestoreTPL;
  VOID                       *AllocatePages;
  VOID                       *FreePages;
  VOID                       *GetMemoryMap;
  VOID                       *AllocatePool;
  VOID                       *FreePool;
  VOID                       *CreateEvent;
  VOID                       *SetTimer;
  VOID                       *WaitForEvent;
  VOID                       *SignalEvent;
  VOID                       *CloseEvent;
  VOID                       *CheckEvent;
  VOID                       *InstallProtocolInterface;
  VOID                       *ReinstallProtocolInterface;
  VOID                       *UninstallProtocolInterface;
  EFI_HANDLE_PROTOCOL         HandleProtocol;
  VOID                       *Reserved;
  VOID                       *RegisterProtocolNotify;
  VOID                       *LocateHandle;
  VOID                       *LocateDevicePath;
  VOID                       *InstallConfigurationTable;
  EFI_IMAGE_LOAD              LoadImage;
  EFI_IMAGE_START             StartImage;
  VOID                       *Exit;
  VOID                       *UnloadImage;
  VOID                       *ExitBootServices;
  VOID                       *GetNextMonotonicCount;
  EFI_STALL                   Stall;
  VOID                       *SetWatchdogTimer;
  VOID                       *ConnectController;
  VOID                       *DisconnectController;
  VOID                       *OpenProtocol;
  VOID                       *CloseProtocol;
  VOID                       *OpenProtocolInformation;
  VOID                       *ProtocolsPerHandle;
  EFI_LOCATE_HANDLE_BUFFER    LocateHandleBuffer;
  VOID                       *LocateProtocol;
  VOID                       *InstallMultipleProtocolInterfaces;
  VOID                       *UninstallMultipleProtocolInterfaces;
  VOID                       *CalculateCrc32;
  VOID                       *CopyMem;
  VOID                       *SetMem;
  EFI_CREATE_EVENT_EX         CreateEventEx;
} EFI_BOOT_SERVICES;

// 运行时服务表：SetVariable 位于偏移 88，其余字段用 VOID* 占位。
typedef struct {
  EFI_TABLE_HEADER   Hdr;
  VOID              *GetTime;
  VOID              *SetTime;
  VOID              *GetWakeupTime;
  VOID              *SetWakeupTime;
  VOID              *SetVirtualAddressMap;
  VOID              *ConvertPointer;
  VOID              *GetVariable;
  VOID              *GetNextVariableName;
  EFI_SET_VARIABLE   SetVariable;
  VOID              *GetNextHighMonotonicCount;
  VOID              *ResetSystem;
  VOID              *UpdateCapsule;
  VOID              *QueryCapsuleCapabilities;
  VOID              *QueryVariableInfo;
} EFI_RUNTIME_SERVICES;

// 系统表：字段顺序按固件源码树的 UefiSpec.h。
struct EFI_SYSTEM_TABLE {
  EFI_TABLE_HEADER                   Hdr;
  CHAR16                            *FirmwareVendor;
  UINT32                            FirmwareRevision;
  EFI_HANDLE                        ConsoleInHandle;
  VOID                             *ConIn;
  EFI_HANDLE                        ConsoleOutHandle;
  EFI_SIMPLE_TEXT_OUTPUT_PROTOCOL   *ConOut;
  EFI_HANDLE                        StandardErrorHandle;
  VOID                             *StdErr;
  EFI_RUNTIME_SERVICES             *RuntimeServices;
  EFI_BOOT_SERVICES                *BootServices;
  UINTN                             NumberOfTableEntries;
  VOID                             *ConfigurationTable;
};

#define EVT_NOTIFY_SIGNAL                 0x00000200U
#define TPL_NOTIFY                        16U
#define EFI_VARIABLE_NON_VOLATILE        0x00000001U
#define EFI_VARIABLE_BOOTSERVICE_ACCESS  0x00000002U
#define EFI_VARIABLE_RUNTIME_ACCESS      0x00000004U

#endif
