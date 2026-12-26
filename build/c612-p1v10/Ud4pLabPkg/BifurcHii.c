#include "Ud4pLab.h"
#include "BifurcData.h"

#include <Protocol/ComponentName2.h>
#include <Protocol/DevicePath.h>
#include <Protocol/HiiConfigAccess.h>
#include <Protocol/HiiConfigRouting.h>
#include <Protocol/HiiDatabase.h>
#include <Protocol/HiiString.h>
#include <Protocol/NvmExpressPassthru.h>
#include <Protocol/PciIo.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DevicePathLib.h>
#include <Library/HiiLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>

extern UINT8  UD4PModDxeStrings[];
extern UINT8  BifurcVfrBin[];

#define UD4P_BIFURC_VAR_NAME   L"Ud4pBifurcCfg"
#define UD4P_INTEL_SETUP_NAME  L"IntelSetup"

#define PCI_ADDR(Bus, Dev, Fun, Reg) \
  (EFI_PCI_ADDRESS ((Bus), (Dev), (Fun), (Reg)))

#pragma pack(1)
typedef struct {
  VENDOR_DEVICE_PATH        VendorDevicePath;
  EFI_DEVICE_PATH_PROTOCOL  End;
} UD4P_HII_VENDOR_DEVICE_PATH;
#pragma pack()

STATIC EFI_GUID  mBifurcFormSetGuid  = UD4P_BIFURC_FORMSET_GUID;
STATIC EFI_GUID  mBifurcVarStoreGuid = UD4P_BIFURC_VARSTORE_GUID;
STATIC EFI_GUID  mIntelSetupGuid     = UD4P_INTEL_SETUP_GUID;
STATIC EFI_GUID  mAmiTseSetupEnter   = UD4P_AMITSE_SETUP_ENTER_GUID;

STATIC UD4P_HII_VENDOR_DEVICE_PATH  mBifurcDevicePath = {
  {
    {
      HARDWARE_DEVICE_PATH,
      HW_VENDOR_DP,
      {
        (UINT8)(sizeof (VENDOR_DEVICE_PATH)),
        (UINT8)((sizeof (VENDOR_DEVICE_PATH)) >> 8)
      }
    },
    UD4P_BIFURC_FORMSET_GUID
  },
  {
    END_DEVICE_PATH_TYPE,
    END_ENTIRE_DEVICE_PATH_SUBTYPE,
    {
      (UINT8)(END_DEVICE_PATH_LENGTH),
      (UINT8)((END_DEVICE_PATH_LENGTH) >> 8)
    }
  }
};

STATIC EFI_HANDLE                     mBifurcDriverHandle = NULL;
STATIC EFI_HII_HANDLE                 mBifurcHiiHandle    = NULL;
STATIC EFI_HII_CONFIG_ROUTING_PROTOCOL *mConfigRouting    = NULL;
STATIC VOID                           *mPciEnumReg        = NULL;
STATIC VOID                           *mSetupEnterReg     = NULL;

/* Cached human-readable slot summary for both HII Setup, F9 Lab Menu, and USB reports */
STATIC UD4P_SLOT_SUMMARY              mSlotSummary;

STATIC
BOOLEAN
IsValidIou16 (
  IN UINT8  Val
  )
{
  return (BOOLEAN)(Val <= UD4P_IOU_X16 || Val == UD4P_IOU_AUTO);
}

STATIC
BOOLEAN
IsValidIou8 (
  IN UINT8  Val
  )
{
  return (BOOLEAN)(Val == UD4P_IOU2_X4X4 || Val == UD4P_IOU2_X8 || Val == UD4P_IOU_AUTO);
}

CONST CHAR8 *
Ud4pBifurcIou16Name (
  IN UINT8  Val
  )
{
  switch (Val) {
    case UD4P_IOU_X4X4X4X4: return "x4x4x4x4";
    case UD4P_IOU_X4X4X8:   return "x4x4x8";
    case UD4P_IOU_X8X4X4:   return "x8x4x4";
    case UD4P_IOU_X8X8:     return "x8x8";
    case UD4P_IOU_X16:      return "x16";
    case UD4P_IOU_AUTO:     return "Auto";
    default:                return "Unknown";
  }
}

CONST CHAR8 *
Ud4pBifurcIou8Name (
  IN UINT8  Val
  )
{
  switch (Val) {
    case UD4P_IOU2_X4X4: return "x4x4";
    case UD4P_IOU2_X8:   return "x8";
    case UD4P_IOU_AUTO:  return "Auto";
    default:             return "Unknown";
  }
}

STATIC
EFI_STATUS
ReadIntelSetup (
  OUT UINT8   *Buf,
  OUT UINT32  *Attrs
  )
{
  UINTN       Size = UD4P_INTEL_SETUP_SIZE;
  UINT32      A = 0;
  EFI_STATUS  Status;

  Status = gRT->GetVariable (UD4P_INTEL_SETUP_NAME, &mIntelSetupGuid, &A, &Size, Buf);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if (Size != UD4P_INTEL_SETUP_SIZE || (A != 3U && A != 7U)) {
    return EFI_COMPROMISED_DATA;
  }
  if (Attrs != NULL) {
    *Attrs = A;
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Ud4pBifurcLoadCurrent (
  OUT UD4P_BIFURC_NVDATA  *OutCfg,
  OUT BOOLEAN             *IntelSetupOk
  )
{
  UINT8               *Raw;
  UINT32              Attrs = 0;
  EFI_STATUS          Status;
  UD4P_BIFURC_NVDATA  Local;
  UINTN               LocalSize = sizeof (Local);

  if (IntelSetupOk != NULL) {
    *IntelSetupOk = FALSE;
  }
  OutCfg->Iou1     = UD4P_IOU_AUTO;
  OutCfg->Iou0     = UD4P_IOU_AUTO;
  OutCfg->Iou2     = UD4P_IOU2_X4X4;
  OutCfg->Reserved = 0;

  Raw = AllocatePool (UD4P_INTEL_SETUP_SIZE);
  if (Raw != NULL) {
    Status = ReadIntelSetup (Raw, &Attrs);
    if (!EFI_ERROR (Status)) {
      OutCfg->Iou1 = IsValidIou16 (Raw[UD4P_OFF_IOU1_PCIE14]) ? Raw[UD4P_OFF_IOU1_PCIE14] : UD4P_IOU_AUTO;
      OutCfg->Iou0 = IsValidIou16 (Raw[UD4P_OFF_IOU0_PCIE2])  ? Raw[UD4P_OFF_IOU0_PCIE2]  : UD4P_IOU_AUTO;
      OutCfg->Iou2 = IsValidIou8  (Raw[UD4P_OFF_IOU2_PCIE3])  ? Raw[UD4P_OFF_IOU2_PCIE3]  : UD4P_IOU_AUTO;
      if (IntelSetupOk != NULL) {
        *IntelSetupOk = TRUE;
      }
      FreePool (Raw);
      return EFI_SUCCESS;
    }
    FreePool (Raw);
  }

  /* Fallback (e.g. OVMF QEMU without IntelSetup): read private Ud4pBifurcCfg NVRAM var */
  Status = gRT->GetVariable (UD4P_BIFURC_VAR_NAME, &mBifurcVarStoreGuid, NULL, &LocalSize, &Local);
  if (!EFI_ERROR (Status) && LocalSize == sizeof (Local)) {
    if (IsValidIou16 (Local.Iou1)) { OutCfg->Iou1 = Local.Iou1; }
    if (IsValidIou16 (Local.Iou0)) { OutCfg->Iou0 = Local.Iou0; }
    if (IsValidIou8  (Local.Iou2)) { OutCfg->Iou2 = Local.Iou2; }
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Ud4pBifurcSave (
  IN  CONST UD4P_BIFURC_NVDATA  *NewCfg,
  OUT BOOLEAN                   *IntelSetupUpdated
  )
{
  UD4P_BIFURC_NVDATA  San;
  UINT8               *Raw = NULL;
  UINT8               *Verify = NULL;
  UINT32              Attrs = 0, VerifyAttrs = 0;
  EFI_STATUS          Status, IntelStatus;

  if (IntelSetupUpdated != NULL) {
    *IntelSetupUpdated = FALSE;
  }

  if (!IsValidIou16 (NewCfg->Iou1) || !IsValidIou16 (NewCfg->Iou0) || !IsValidIou8 (NewCfg->Iou2)) {
    return EFI_INVALID_PARAMETER;
  }

  San.Iou1     = NewCfg->Iou1;
  San.Iou0     = NewCfg->Iou0;
  San.Iou2     = NewCfg->Iou2;
  San.Reserved = 0;

  Status = gRT->SetVariable (
                  UD4P_BIFURC_VAR_NAME,
                  &mBifurcVarStoreGuid,
                  EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                  sizeof (San),
                  &San
                  );

  Raw    = AllocatePool (UD4P_INTEL_SETUP_SIZE);
  Verify = AllocatePool (UD4P_INTEL_SETUP_SIZE);
  if (Raw == NULL || Verify == NULL) {
    if (Raw != NULL)    { FreePool (Raw); }
    if (Verify != NULL) { FreePool (Verify); }
    return EFI_OUT_OF_RESOURCES;
  }

  IntelStatus = ReadIntelSetup (Raw, &Attrs);
  if (!EFI_ERROR (IntelStatus)) {
    if (Raw[UD4P_OFF_IOU1_PCIE14] != San.Iou1 ||
        Raw[UD4P_OFF_IOU0_PCIE2]  != San.Iou0 ||
        Raw[UD4P_OFF_IOU2_PCIE3]  != San.Iou2) {
      Raw[UD4P_OFF_IOU1_PCIE14] = San.Iou1;
      Raw[UD4P_OFF_IOU0_PCIE2]  = San.Iou0;
      Raw[UD4P_OFF_IOU2_PCIE3]  = San.Iou2;

      IntelStatus = gRT->SetVariable (
                           UD4P_INTEL_SETUP_NAME,
                           &mIntelSetupGuid,
                           Attrs,
                           UD4P_INTEL_SETUP_SIZE,
                           Raw
                           );
      if (!EFI_ERROR (IntelStatus)) {
        IntelStatus = ReadIntelSetup (Verify, &VerifyAttrs);
        if (!EFI_ERROR (IntelStatus) &&
            VerifyAttrs == Attrs &&
            CompareMem (Raw, Verify, UD4P_INTEL_SETUP_SIZE) == 0) {
          if (IntelSetupUpdated != NULL) {
            *IntelSetupUpdated = TRUE;
          }
        } else {
          Status = EFI_DEVICE_ERROR;
        }
      } else {
        Status = IntelStatus;
      }
    } else if (IntelSetupUpdated != NULL) {
      *IntelSetupUpdated = TRUE;
    }
  }

  FreePool (Raw);
  FreePool (Verify);
  return Status;
}

/* ==================== Live PCIe Root Port & NVMe Hardware Scanner ==================== */

STATIC
CONST CHAR8 *
PciVendorName (
  IN UINT16  Vid
  )
{
  switch (Vid) {
    case 0x8086: return "Intel";
    case 0x10DE: return "NVIDIA";
    case 0x1002: return "AMD";
    case 0x1022: return "AMD";
    case 0x144D: return "Samsung";
    case 0x14A4: return "Lite-On";
    case 0x15B7: return "WD/SanDisk";
    case 0xC0A9: return "Micron/Crucial";
    case 0x1344: return "Micron";
    case 0x1987: return "Phison";
    case 0x1B4B: return "Marvell";
    case 0x1000: return "Broadcom/LSI";
    case 0x10B5: return "PLX/Broadcom";
    case 0x111D: return "IDT/Microsemi";
    case 0x15B3: return "Mellanox";
    case 0x10EC: return "Realtek";
    case 0x1B21: return "ASMedia";
    case 0x1C5C: return "SK hynix";
    case 0x1E0F: return "Kioxia";
    case 0x1179: return "Toshiba";
    case 0x2646: return "Kingston";
    case 0x1CC1: return "ADATA";
    case 0x1D97: return "Longsys";
    case 0x19E5: return "Huawei";
    case 0x1AF4: return "VirtIO";
    case 0x1B36: return "QEMU";
    default:     return NULL;
  }
}

STATIC
CONST CHAR8 *
PciClassShortName (
  IN UINT8  BaseClass,
  IN UINT8  SubClass,
  IN UINT8  ProgIf
  )
{
  if (BaseClass == 0x01) {
    if (SubClass == 0x08 && ProgIf == 0x02) { return "NVMe"; }
    if (SubClass == 0x06) { return "SATA"; }
    if (SubClass == 0x04) { return "RAID"; }
    if (SubClass == 0x07) { return "SAS"; }
    return "Storage";
  }
  if (BaseClass == 0x02) { return "NIC"; }
  if (BaseClass == 0x03) { return "GPU"; }
  if (BaseClass == 0x04) { return "Audio"; }
  if (BaseClass == 0x06 && SubClass == 0x04) { return "PCIe Switch"; }
  if (BaseClass == 0x0C && SubClass == 0x03) { return "USB"; }
  return "PCIe Dev";
}

STATIC
EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *
FindSegment0RootBridge (
  VOID
  )
{
  EFI_HANDLE                       *Handles = NULL;
  UINTN                            Count = 0, I;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb = NULL;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *First = NULL;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &Count, &Handles))) {
    return NULL;
  }
  for (I = 0; I < Count; I++) {
    if (!EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&Rb))) {
      if (First == NULL) {
        First = Rb;
      }
      if (Rb->SegmentNumber == 0U) {
        /* Verify bus 0 host bridge (00:00.0) responds on this root bridge */
        UINT16 Vid = 0xFFFF;
        if (!EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint16, PCI_ADDR (0, 0, 0, 0), 1, &Vid)) && Vid != 0xFFFF) {
          FreePool (Handles);
          return Rb;
        }
      }
    }
  }
  FreePool (Handles);
  return First;
}

STATIC
BOOLEAN
PciRead8 (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            Bus,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  UINT8                            Reg,
  OUT UINT8                            *Val
  )
{
  *Val = 0xFF;
  return !EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint8, PCI_ADDR (Bus, Dev, Fun, Reg), 1, Val));
}

STATIC
BOOLEAN
PciRead16 (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            Bus,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  UINT8                            Reg,
  OUT UINT16                           *Val
  )
{
  *Val = 0xFFFF;
  return !EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint16, PCI_ADDR (Bus, Dev, Fun, Reg), 1, Val));
}

STATIC
BOOLEAN
PciRead32 (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            Bus,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  UINT8                            Reg,
  OUT UINT32                           *Val
  )
{
  *Val = 0xFFFFFFFFU;
  return !EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint32, PCI_ADDR (Bus, Dev, Fun, Reg), 1, Val));
}

STATIC
UINT8
FindPciCap (
  IN EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN UINT8                            Bus,
  IN UINT8                            Dev,
  IN UINT8                            Fun,
  IN UINT8                            TargetCapId
  )
{
  UINT16  StatusReg = 0;
  UINT8   Ptr = 0, CapId = 0, Next = 0;
  UINTN   Guard;

  if (!PciRead16 (Rb, Bus, Dev, Fun, 0x06, &StatusReg) || (StatusReg & 0x0010U) == 0U) {
    return 0;
  }
  if (!PciRead8 (Rb, Bus, Dev, Fun, 0x34, &Ptr)) {
    return 0;
  }
  Ptr &= 0xFCU;
  for (Guard = 0; Guard < 48U && Ptr >= 0x40U; Guard++) {
    if (!PciRead8 (Rb, Bus, Dev, Fun, Ptr, &CapId) || !PciRead8 (Rb, Bus, Dev, Fun, (UINT8)(Ptr + 1U), &Next)) {
      return 0;
    }
    if (CapId == TargetCapId) {
      return Ptr;
    }
    Ptr = (UINT8)(Next & 0xFCU);
  }
  return 0;
}

STATIC
BOOLEAN
TryReadNvmeModelByBdf (
  IN  UINT8   TargetBus,
  IN  UINT8   TargetDev,
  IN  UINT8   TargetFun,
  OUT CHAR8   *ModelOut,
  IN  UINTN   ModelCap
  )
{
  EFI_HANDLE                          *Handles = NULL;
  UINTN                               Count = 0, I;
  EFI_PCI_IO_PROTOCOL                 *PciIo = NULL;
  EFI_NVM_EXPRESS_PASS_THRU_PROTOCOL  *PassThru = NULL;
  UINTN                               Seg, Bus, Dev, Fun;
  EFI_PHYSICAL_ADDRESS                PageAddr = 0;
  EFI_NVM_EXPRESS_PASS_THRU_COMMAND_PACKET  Packet;
  EFI_NVM_EXPRESS_COMMAND             Cmd;
  EFI_NVM_EXPRESS_COMPLETION          Comp;
  EFI_STATUS                          Status;
  UINT8                               *Data;
  UINTN                               Len, OutIdx;
  BOOLEAN                             Ok = FALSE;

  if (ModelCap < 4U) {
    return FALSE;
  }
  ModelOut[0] = '\0';

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiNvmExpressPassThruProtocolGuid, NULL, &Count, &Handles))) {
    return FALSE;
  }

  for (I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiPciIoProtocolGuid, (VOID **)&PciIo))) {
      continue;
    }
    if (EFI_ERROR (PciIo->GetLocation (PciIo, &Seg, &Bus, &Dev, &Fun))) {
      continue;
    }
    if (Seg != 0U || Bus != TargetBus || Dev != TargetDev || Fun != TargetFun) {
      continue;
    }
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiNvmExpressPassThruProtocolGuid, (VOID **)&PassThru))) {
      continue;
    }
    /* Allocate 4 KiB page-aligned buffer for Admin Identify Controller (CNS=1, read-only) */
    Status = gBS->AllocatePages (AllocateAnyPages, EfiBootServicesData, 1, &PageAddr);
    if (EFI_ERROR (Status)) {
      break;
    }
    Data = (UINT8 *)(UINTN)PageAddr;
    ZeroMem (Data, 4096);
    ZeroMem (&Packet, sizeof (Packet));
    ZeroMem (&Cmd, sizeof (Cmd));
    ZeroMem (&Comp, sizeof (Comp));

    Cmd.Cdw0.Opcode       = 0x06U; /* NVME_ADMIN_IDENTIFY_CMD */
    Cmd.Flags             = CDW10_VALID;
    Cmd.Nsid              = 0U;
    Cmd.Cdw10             = 1U;    /* CNS = 1: Identify Controller */

    Packet.CommandTimeout = 20000000ULL; /* 2 seconds in 100ns units */
    Packet.TransferBuffer = Data;
    Packet.TransferLength = 4096U;
    Packet.QueueType      = NVME_ADMIN_QUEUE;
    Packet.NvmeCmd        = &Cmd;
    Packet.NvmeCompletion = &Comp;

    Status = PassThru->PassThru (PassThru, 0U, &Packet, NULL);
    if (!EFI_ERROR (Status)) {
      /* NVMe Identify Controller bytes [24..63] = 40-byte ASCII Model Number */
      Len = 40U;
      while (Len > 0U && (Data[24U + Len - 1U] == ' ' || Data[24U + Len - 1U] == '\0')) {
        Len--;
      }
      OutIdx = 0U;
      for (UINTN K = 0U; K < Len && OutIdx + 1U < ModelCap; K++) {
        UINT8 Ch = Data[24U + K];
        if (Ch >= 0x20U && Ch <= 0x7EU) {
          ModelOut[OutIdx++] = (CHAR8)Ch;
        }
      }
      ModelOut[OutIdx] = '\0';
      if (OutIdx >= 3U) {
        Ok = TRUE;
      }
    }
    gBS->FreePages (PageAddr, 1);
    break;
  }

  FreePool (Handles);
  return Ok;
}

STATIC
BOOLEAN
TryReadControllerNameByBdf (
  IN  UINT8   TargetBus,
  IN  UINT8   TargetDev,
  IN  UINT8   TargetFun,
  OUT CHAR8   *NameOut,
  IN  UINTN   NameCap
  )
{
  EFI_HANDLE                           *PciHandles = NULL;
  UINTN                                PciCount = 0, I, J;
  EFI_HANDLE                           TargetHandle = NULL;
  EFI_PCI_IO_PROTOCOL                  *PciIo = NULL;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY  *OpenInfo = NULL;
  UINTN                                OpenCount = 0;
  EFI_COMPONENT_NAME2_PROTOCOL         *Cn2 = NULL;
  UINTN                                Seg, Bus, Dev, Fun;
  CHAR16                               *CtrlName = NULL;
  BOOLEAN                              Ok = FALSE;

  if (NameCap < 4U) {
    return FALSE;
  }
  NameOut[0] = '\0';

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &PciCount, &PciHandles))) {
    return FALSE;
  }
  for (I = 0; I < PciCount; I++) {
    if (!EFI_ERROR (gBS->HandleProtocol (PciHandles[I], &gEfiPciIoProtocolGuid, (VOID **)&PciIo)) &&
        !EFI_ERROR (PciIo->GetLocation (PciIo, &Seg, &Bus, &Dev, &Fun)) &&
        Seg == 0U && Bus == TargetBus && Dev == TargetDev && Fun == TargetFun) {
      TargetHandle = PciHandles[I];
      break;
    }
  }
  FreePool (PciHandles);
  if (TargetHandle == NULL) {
    return FALSE;
  }

  /* Query ONLY the actual UEFI driver(s) managing TargetHandle via BY_DRIVER */
  if (EFI_ERROR (gBS->OpenProtocolInformation (TargetHandle, &gEfiPciIoProtocolGuid, &OpenInfo, &OpenCount))) {
    return FALSE;
  }
  for (J = 0; J < OpenCount; J++) {
    if ((OpenInfo[J].Attributes & EFI_OPEN_PROTOCOL_BY_DRIVER) == 0U || OpenInfo[J].AgentHandle == NULL) {
      continue;
    }
    if (EFI_ERROR (gBS->HandleProtocol (OpenInfo[J].AgentHandle, &gEfiComponentName2ProtocolGuid, (VOID **)&Cn2)) ||
        Cn2->GetControllerName == NULL) {
      continue;
    }
    CtrlName = NULL;
    if (EFI_ERROR (Cn2->GetControllerName (Cn2, TargetHandle, NULL, "en", &CtrlName))) {
      if (EFI_ERROR (Cn2->GetControllerName (Cn2, TargetHandle, NULL, "en-US", &CtrlName))) {
        continue;
      }
    }
    if (CtrlName != NULL && CtrlName[0] != L'\0') {
      UINTN OutIdx = 0U;
      for (UINTN K = 0U; CtrlName[K] != L'\0' && OutIdx + 1U < NameCap; K++) {
        if (CtrlName[K] >= 0x20U && CtrlName[K] <= 0x7EU) {
          NameOut[OutIdx++] = (CHAR8)CtrlName[K];
        }
      }
      while (OutIdx > 0U && NameOut[OutIdx - 1U] == ' ') {
        OutIdx--;
      }
      NameOut[OutIdx] = '\0';
      if (OutIdx >= 4U && AsciiStrStr (NameOut, "PCI Device") == NULL) {
        Ok = TRUE;
        break;
      }
    }
  }
  FreePool (OpenInfo);
  return Ok;
}

STATIC
VOID
FormatDownstreamDevice (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            SecBus,
  IN  UINT8                            SubBus,
  OUT CHAR8                            *OutBuf,
  IN  UINTN                            OutCap
  )
{
  UINT16       Vid = 0xFFFF, Did = 0xFFFF;
  UINT8        BaseCls = 0, SubCls = 0, ProgIf = 0;
  CHAR8        DevName[44];
  CONST CHAR8  *VenName;
  CONST CHAR8  *ClsName;

  if (!PciRead16 (Rb, SecBus, 0, 0, 0x00, &Vid) || Vid == 0xFFFF ||
      !PciRead16 (Rb, SecBus, 0, 0, 0x02, &Did)) {
    AsciiSPrint (OutBuf, OutCap, "Link up (no endpoint on bus %02X)", SecBus);
    return;
  }
  PciRead8 (Rb, SecBus, 0, 0, 0x0B, &BaseCls);
  PciRead8 (Rb, SecBus, 0, 0, 0x0A, &SubCls);
  PciRead8 (Rb, SecBus, 0, 0, 0x09, &ProgIf);

  /* 1. NVMe: try exact Identify Controller model string first */
  if (BaseCls == 0x01U && SubCls == 0x08U &&
      TryReadNvmeModelByBdf (SecBus, 0, 0, DevName, sizeof (DevName))) {
    AsciiSPrint (OutBuf, OutCap, "%a [NVMe %04X:%04X]", DevName, Vid, Did);
    return;
  }

  /* 2. PCIe Switch / Bridge: count downstream endpoints across SecBus+1..SubBus */
  if (BaseCls == 0x06U && SubCls == 0x04U && SubBus > SecBus) {
    UINTN  EpCount = 0;
    UINTN  NvmeCount = 0;
    UINT16 B, D;
    for (B = (UINT16)(SecBus + 1U); B <= (UINT16)SubBus && B <= 0xFEU; B++) {
      for (D = 0; D < 32U; D++) {
        UINT16 EVid = 0xFFFF;
        UINT8  EC = 0, ESC = 0;
        if (PciRead16 (Rb, (UINT8)B, (UINT8)D, 0, 0x00, &EVid) && EVid != 0xFFFF) {
          PciRead8 (Rb, (UINT8)B, (UINT8)D, 0, 0x0B, &EC);
          PciRead8 (Rb, (UINT8)B, (UINT8)D, 0, 0x0A, &ESC);
          if (!(EC == 0x06U && ESC == 0x04U)) {
            EpCount++;
            if (EC == 0x01U && ESC == 0x08U) {
              NvmeCount++;
            }
          }
        }
      }
    }
    VenName = PciVendorName (Vid);
    if (VenName != NULL) {
      AsciiSPrint (OutBuf, OutCap, "%a Switch (%04X:%04X) [%u dev, %u NVMe]",
                   VenName, Vid, Did, (UINT32)EpCount, (UINT32)NvmeCount);
    } else {
      AsciiSPrint (OutBuf, OutCap, "PCIe Switch (%04X:%04X) [%u dev, %u NVMe]",
                   Vid, Did, (UINT32)EpCount, (UINT32)NvmeCount);
    }
    return;
  }

  /* 3. Try UEFI ComponentName2 controller name (works for Intel U.2 OpROM, NICs, HBAs, GPUs) */
  if (TryReadControllerNameByBdf (SecBus, 0, 0, DevName, sizeof (DevName))) {
    AsciiSPrint (OutBuf, OutCap, "%a (%04X:%04X)", DevName, Vid, Did);
    return;
  }

  /* 4. Fallback: Vendor + PCI Class + VID:DID */
  VenName = PciVendorName (Vid);
  ClsName = PciClassShortName (BaseCls, SubCls, ProgIf);
  if (VenName != NULL) {
    AsciiSPrint (OutBuf, OutCap, "%a %a (%04X:%04X)", VenName, ClsName, Vid, Did);
  } else {
    AsciiSPrint (OutBuf, OutCap, "%a (%04X:%04X)", ClsName, Vid, Did);
  }
}

STATIC
VOID
ScanOneRootPort (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  CONST CHAR8                      *ParentPortLabel,
  IN  UINT8                            ParentMaxWidth,
  OUT UD4P_PORT_INFO                   *Info
  )
{
  UINT16  Vid = 0xFFFF, Did = 0xFFFF;
  UINT8   BaseCls = 0, SubCls = 0;
  UINT8   CapOff, SecBus = 0, SubBus = 0;
  UINT32  LinkCap = 0;
  UINT16  LinkSts = 0;
  CHAR8   DevDesc[64];

  ZeroMem (Info, sizeof (*Info));
  Info->Dev = Dev;
  Info->Fun = Fun;

  if (Rb == NULL || !PciRead16 (Rb, 0, Dev, Fun, 0x00, &Vid) || Vid == 0xFFFF) {
    Info->Present = FALSE;
    if (Fun == 0U) {
      AsciiSPrint (Info->Text, sizeof (Info->Text), "Not present / disabled");
    } else if (ParentMaxWidth > 0U) {
      AsciiSPrint (Info->Text, sizeof (Info->Text), "Not split (merged into %a x%u)",
                   ParentPortLabel, (UINT32)ParentMaxWidth);
    } else {
      AsciiSPrint (Info->Text, sizeof (Info->Text), "Not split / hidden");
    }
    return;
  }

  PciRead8 (Rb, 0, Dev, Fun, 0x0B, &BaseCls);
  PciRead8 (Rb, 0, Dev, Fun, 0x0A, &SubCls);
  if (BaseCls != 0x06U || SubCls != 0x04U) {
    Info->Present = FALSE;
    AsciiSPrint (Info->Text, sizeof (Info->Text), "Non-bridge device (%04X, cls %02X/%02X)",
                 Vid, (UINT32)BaseCls, (UINT32)SubCls);
    return;
  }

  PciRead16 (Rb, 0, Dev, Fun, 0x02, &Did);
  PciRead8  (Rb, 0, Dev, Fun, 0x19, &SecBus);
  PciRead8  (Rb, 0, Dev, Fun, 0x1A, &SubBus);

  Info->Present = TRUE;
  Info->RpVid   = Vid;
  Info->RpDid   = Did;
  Info->SecBus  = SecBus;
  Info->SubBus  = SubBus;

  CapOff = FindPciCap (Rb, 0, Dev, Fun, 0x10U);
  if (CapOff != 0U) {
    PciRead32 (Rb, 0, Dev, Fun, (UINT8)(CapOff + 0x0CU), &LinkCap);
    PciRead16 (Rb, 0, Dev, Fun, (UINT8)(CapOff + 0x12U), &LinkSts);
    Info->MaxWidth = (UINT8)((LinkCap >> 4) & 0x3FU);
    Info->CurWidth = (UINT8)((LinkSts >> 4) & 0x3FU);
    Info->CurSpeed = (UINT8)(LinkSts & 0x0FU);
    Info->LinkUp   = (BOOLEAN)(Info->CurWidth > 0U && ((LinkSts & (1U << 13)) != 0U || SecBus != 0U));
  }

  /* Verify downstream presence if SecBus is assigned */
  if (SecBus != 0U && SecBus != 0xFFU) {
    UINT16 EpVid = 0xFFFF;
    if (PciRead16 (Rb, SecBus, 0, 0, 0x00, &EpVid) && EpVid != 0xFFFF) {
      Info->EndpointPresent = TRUE;
      FormatDownstreamDevice (Rb, SecBus, SubBus, DevDesc, sizeof (DevDesc));
      if (Info->CurWidth > 0U && Info->CurSpeed > 0U) {
        AsciiSPrint (Info->Text, sizeof (Info->Text), "x%u Gen%u | %a",
                     (UINT32)Info->CurWidth, (UINT32)Info->CurSpeed, DevDesc);
      } else {
        AsciiSPrint (Info->Text, sizeof (Info->Text), "Bus %02X | %a",
                     (UINT32)SecBus, DevDesc);
      }
      return;
    }
  }

  if (Info->MaxWidth > 0U) {
    AsciiSPrint (Info->Text, sizeof (Info->Text), "Empty / No Link (port ready x%u)",
                 (UINT32)Info->MaxWidth);
  } else {
    AsciiSPrint (Info->Text, sizeof (Info->Text), "Empty / No Link");
  }
}

STATIC
VOID
ScanPchOtherPorts (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  OUT CHAR8                            *OutBuf,
  IN  UINTN                            OutCap
  )
{
  UINT8  F;
  UINTN  Found = 0;
  CHAR8  DevDesc[64];

  OutBuf[0] = '\0';
  if (Rb == NULL) {
    AsciiSPrint (OutBuf, OutCap, "No PCI root bridge");
    return;
  }

  /* Scan PCH PCIe root ports 00:1C.0..7 (plus QEMU Q35 root ports 00:1C.x / 00:01..00:05 if non-Intel) */
  for (F = 0; F < 8U; F++) {
    UINT16 Vid = 0xFFFF, EpVid = 0xFFFF;
    UINT8  SecBus = 0, SubBus = 0, BaseCls = 0, SubCls = 0;
    if (!PciRead16 (Rb, 0, 0x1C, F, 0x00, &Vid) || Vid == 0xFFFF) {
      continue;
    }
    PciRead8 (Rb, 0, 0x1C, F, 0x0B, &BaseCls);
    PciRead8 (Rb, 0, 0x1C, F, 0x0A, &SubCls);
    if (BaseCls != 0x06U || SubCls != 0x04U) {
      continue;
    }
    PciRead8 (Rb, 0, 0x1C, F, 0x19, &SecBus);
    PciRead8 (Rb, 0, 0x1C, F, 0x1A, &SubBus);
    if (SecBus == 0U || SecBus == 0xFFU) {
      continue;
    }
    if (PciRead16 (Rb, SecBus, 0, 0, 0x00, &EpVid) && EpVid != 0xFFFF) {
      FormatDownstreamDevice (Rb, SecBus, SubBus, DevDesc, sizeof (DevDesc));
      if (Found == 0U) {
        AsciiSPrint (OutBuf, OutCap, "1C.%u: %a", (UINT32)F, DevDesc);
      } else {
        UINTN CurLen = AsciiStrLen (OutBuf);
        if (CurLen + 8U < OutCap) {
          AsciiSPrint (OutBuf + CurLen, OutCap - CurLen, "; 1C.%u: %a", (UINT32)F, DevDesc);
        }
      }
      Found++;
    }
  }

  /* Also note any direct bus-0 NVMe controller (e.g. QEMU -device nvme on pcie.0) */
  for (UINT8 D = 4U; D < 31U; D++) {
    UINT16 Vid = 0xFFFF;
    UINT8  BaseCls = 0, SubCls = 0;
    if (D == 0x1CU) {
      continue;
    }
    if (!PciRead16 (Rb, 0, D, 0, 0x00, &Vid) || Vid == 0xFFFF) {
      continue;
    }
    PciRead8 (Rb, 0, D, 0, 0x0B, &BaseCls);
    PciRead8 (Rb, 0, D, 0, 0x0A, &SubCls);
    if (BaseCls == 0x01U && SubCls == 0x08U) {
      CHAR8 Model[44];
      if (!TryReadNvmeModelByBdf (0, D, 0, Model, sizeof (Model))) {
        AsciiSPrint (Model, sizeof (Model), "NVMe(%04X)", Vid);
      }
      if (Found == 0U) {
        AsciiSPrint (OutBuf, OutCap, "00:%02X.0: %a", (UINT32)D, Model);
      } else {
        UINTN CurLen = AsciiStrLen (OutBuf);
        if (CurLen + 8U < OutCap) {
          AsciiSPrint (OutBuf + CurLen, OutCap - CurLen, "; 00:%02X.0: %a", (UINT32)D, Model);
        }
      }
      Found++;
    }
  }

  if (Found == 0U) {
    AsciiSPrint (OutBuf, OutCap, "No active PCH PCIe/M.2 endpoints");
  }
}

STATIC
VOID
SetHiiAsciiString (
  IN EFI_STRING_ID  StringId,
  IN CONST CHAR8    *AsciiText
  )
{
  CHAR16  Wide[128];

  if (mBifurcHiiHandle == NULL || AsciiText == NULL) {
    return;
  }
  UnicodeSPrintAsciiFormat (Wide, sizeof (Wide), "%a", AsciiText);
  HiiSetString (mBifurcHiiHandle, StringId, Wide, NULL);
}

VOID
Ud4pBifurcRefreshStrings (
  VOID
  )
{
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb;
  UD4P_BIFURC_NVDATA               Cfg;
  BOOLEAN                          IntelOk = FALSE;

  Ud4pBifurcLoadCurrent (&Cfg, &IntelOk);
  Rb = FindSegment0RootBridge ();

  /* IOU1 (PCIE_1 / PCIE_4): 00:03.0..3 */
  ScanOneRootPort (Rb, 0x03, 0, "Port 3A", 0, &mSlotSummary.P3[0]);
  ScanOneRootPort (Rb, 0x03, 1, "Port 3A", mSlotSummary.P3[0].MaxWidth, &mSlotSummary.P3[1]);
  ScanOneRootPort (Rb, 0x03, 2, "Port 3A", mSlotSummary.P3[0].MaxWidth, &mSlotSummary.P3[2]);
  ScanOneRootPort (Rb, 0x03, 3, "Port 3A", mSlotSummary.P3[0].MaxWidth, &mSlotSummary.P3[3]);

  /* IOU0 (PCIE_2): 00:02.0..3 */
  ScanOneRootPort (Rb, 0x02, 0, "Port 2A", 0, &mSlotSummary.P2[0]);
  ScanOneRootPort (Rb, 0x02, 1, "Port 2A", mSlotSummary.P2[0].MaxWidth, &mSlotSummary.P2[1]);
  ScanOneRootPort (Rb, 0x02, 2, "Port 2A", mSlotSummary.P2[0].MaxWidth, &mSlotSummary.P2[2]);
  ScanOneRootPort (Rb, 0x02, 3, "Port 2A", mSlotSummary.P2[0].MaxWidth, &mSlotSummary.P2[3]);

  /* IOU2 (PCIE_3): 00:01.0..1 */
  ScanOneRootPort (Rb, 0x01, 0, "Port 1A", 0, &mSlotSummary.P1[0]);
  ScanOneRootPort (Rb, 0x01, 1, "Port 1A", mSlotSummary.P1[0].MaxWidth, &mSlotSummary.P1[1]);

  /* PCH / other PCIe endpoints */
  ScanPchOtherPorts (Rb, mSlotSummary.PchSummary, sizeof (mSlotSummary.PchSummary));

  mSlotSummary.IntelSetupOk = IntelOk;
  mSlotSummary.Iou1         = Cfg.Iou1;
  mSlotSummary.Iou0         = Cfg.Iou0;
  mSlotSummary.Iou2         = Cfg.Iou2;
  mSlotSummary.Scanned      = TRUE;

  AsciiSPrint (
    mSlotSummary.StatusText,
    sizeof (mSlotSummary.StatusText),
    "%a | PCIE_1/4=%a PCIE_2=%a PCIE_3=%a",
    IntelOk ? "IntelSetup OK" : "Local NVRAM (no IntelSetup)",
    Ud4pBifurcIou16Name (Cfg.Iou1),
    Ud4pBifurcIou16Name (Cfg.Iou0),
    Ud4pBifurcIou8Name  (Cfg.Iou2)
    );

  if (mBifurcHiiHandle != NULL) {
    SetHiiAsciiString (STRING_TOKEN (STR_VAL_STATUS), mSlotSummary.StatusText);
    SetHiiAsciiString (STRING_TOKEN (STR_P3A_VAL),    mSlotSummary.P3[0].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P3B_VAL),    mSlotSummary.P3[1].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P3C_VAL),    mSlotSummary.P3[2].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P3D_VAL),    mSlotSummary.P3[3].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P2A_VAL),    mSlotSummary.P2[0].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P2B_VAL),    mSlotSummary.P2[1].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P2C_VAL),    mSlotSummary.P2[2].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P2D_VAL),    mSlotSummary.P2[3].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P1A_VAL),    mSlotSummary.P1[0].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_P1B_VAL),    mSlotSummary.P1[1].Text);
    SetHiiAsciiString (STRING_TOKEN (STR_PCH_VAL),    mSlotSummary.PchSummary);
  }
}

CONST UD4P_SLOT_SUMMARY *
Ud4pBifurcGetSummary (
  VOID
  )
{
  if (!mSlotSummary.Scanned) {
    Ud4pBifurcRefreshStrings ();
  }
  return &mSlotSummary;
}

/* ==================== EFI_HII_CONFIG_ACCESS_PROTOCOL ==================== */

STATIC
EFI_STATUS
EFIAPI
Ud4pBifurcExtractConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Request,
  OUT EFI_STRING                            *Progress,
  OUT EFI_STRING                            *Results
  )
{
  UD4P_BIFURC_NVDATA  NvData;
  BOOLEAN             IntelOk = FALSE;
  EFI_STRING          ConfigRequest;
  EFI_STRING          ConfigRequestHdr = NULL;
  BOOLEAN             AllocatedRequest = FALSE;
  UINTN               Size;
  EFI_STATUS          Status;

  (VOID)This;
  if (Progress == NULL || Results == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  *Progress = Request;
  *Results  = NULL;

  if (mConfigRouting == NULL) {
    gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&mConfigRouting);
    if (mConfigRouting == NULL) {
      return EFI_NOT_READY;
    }
  }

  if (Request != NULL && !HiiIsConfigHdrMatch (Request, &mBifurcVarStoreGuid, UD4P_BIFURC_VAR_NAME)) {
    return EFI_NOT_FOUND;
  }

  /* Refresh live PCIe slot detections every time BIOS Setup reads our form! */
  Ud4pBifurcRefreshStrings ();
  Ud4pBifurcLoadCurrent (&NvData, &IntelOk);

  ConfigRequest = Request;
  if (Request == NULL || StrStr (Request, L"OFFSET") == NULL) {
    ConfigRequestHdr = HiiConstructConfigHdr (&mBifurcVarStoreGuid, UD4P_BIFURC_VAR_NAME, mBifurcDriverHandle);
    if (ConfigRequestHdr == NULL) {
      return EFI_OUT_OF_RESOURCES;
    }
    Size = (StrLen (ConfigRequestHdr) + 32U + 1U) * sizeof (CHAR16);
    ConfigRequest = AllocateZeroPool (Size);
    if (ConfigRequest == NULL) {
      FreePool (ConfigRequestHdr);
      return EFI_OUT_OF_RESOURCES;
    }
    AllocatedRequest = TRUE;
    UnicodeSPrint (ConfigRequest, Size, L"%s&OFFSET=0&WIDTH=%016LX", ConfigRequestHdr, (UINT64)sizeof (NvData));
    FreePool (ConfigRequestHdr);
  }

  Status = mConfigRouting->BlockToConfig (
                             mConfigRouting,
                             ConfigRequest,
                             (UINT8 *)&NvData,
                             sizeof (NvData),
                             Results,
                             Progress
                             );

  if (AllocatedRequest) {
    FreePool (ConfigRequest);
    if (Request == NULL) {
      *Progress = NULL;
    } else if (StrStr (Request, L"OFFSET") == NULL) {
      *Progress = Request + StrLen (Request);
    }
  }
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
Ud4pBifurcRouteConfig (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  CONST EFI_STRING                      Configuration,
  OUT EFI_STRING                            *Progress
  )
{
  UD4P_BIFURC_NVDATA  NvData;
  BOOLEAN             IntelOk = FALSE, IntelSaved = FALSE;
  UINTN               BufSize;
  EFI_STATUS          Status;

  (VOID)This;
  if (Configuration == NULL || Progress == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  *Progress = Configuration;

  if (mConfigRouting == NULL) {
    gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&mConfigRouting);
    if (mConfigRouting == NULL) {
      return EFI_NOT_READY;
    }
  }

  if (!HiiIsConfigHdrMatch (Configuration, &mBifurcVarStoreGuid, UD4P_BIFURC_VAR_NAME)) {
    return EFI_NOT_FOUND;
  }

  Ud4pBifurcLoadCurrent (&NvData, &IntelOk);
  BufSize = sizeof (NvData);
  Status = mConfigRouting->ConfigToBlock (
                             mConfigRouting,
                             Configuration,
                             (UINT8 *)&NvData,
                             &BufSize,
                             Progress
                             );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  Status = Ud4pBifurcSave (&NvData, &IntelSaved);
  Ud4pBifurcRefreshStrings ();
  return Status;
}

STATIC
EFI_STATUS
EFIAPI
Ud4pBifurcCallback (
  IN  CONST EFI_HII_CONFIG_ACCESS_PROTOCOL  *This,
  IN  EFI_BROWSER_ACTION                    Action,
  IN  EFI_QUESTION_ID                       QuestionId,
  IN  UINT8                                 Type,
  IN  EFI_IFR_TYPE_VALUE                    *Value,
  OUT EFI_BROWSER_ACTION_REQUEST            *ActionRequest
  )
{
  (VOID)This;
  (VOID)QuestionId;
  (VOID)Type;
  (VOID)Value;

  if (ActionRequest != NULL) {
    *ActionRequest = EFI_BROWSER_ACTION_REQUEST_NONE;
  }
  if (Action == EFI_BROWSER_ACTION_FORM_OPEN) {
    Ud4pBifurcRefreshStrings ();
    return EFI_SUCCESS;
  }
  if (Action == EFI_BROWSER_ACTION_RETRIEVE ||
      Action == EFI_BROWSER_ACTION_CHANGING ||
      Action == EFI_BROWSER_ACTION_CHANGED) {
    return EFI_SUCCESS;
  }
  return EFI_UNSUPPORTED;
}

STATIC EFI_HII_CONFIG_ACCESS_PROTOCOL  mBifurcConfigAccess = {
  Ud4pBifurcExtractConfig,
  Ud4pBifurcRouteConfig,
  Ud4pBifurcCallback
};

STATIC
VOID
EFIAPI
OnRefreshEvent (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;
  Ud4pBifurcRefreshStrings ();
}

EFI_STATUS
Ud4pBifurcInitHii (
  VOID
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Evt;

  ZeroMem (&mSlotSummary, sizeof (mSlotSummary));
  gBS->LocateProtocol (&gEfiHiiConfigRoutingProtocolGuid, NULL, (VOID **)&mConfigRouting);

  Status = gBS->InstallMultipleProtocolInterfaces (
                  &mBifurcDriverHandle,
                  &gEfiDevicePathProtocolGuid,
                  &mBifurcDevicePath,
                  &gEfiHiiConfigAccessProtocolGuid,
                  &mBifurcConfigAccess,
                  NULL
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  mBifurcHiiHandle = HiiAddPackages (
                       &mBifurcFormSetGuid,
                       mBifurcDriverHandle,
                       UD4PModDxeStrings,
                       BifurcVfrBin,
                       NULL
                       );
  if (mBifurcHiiHandle == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }

  /* Initial scan (may be early pre-ConnectAll; refreshes again on PCI enum + Setup Enter + ExtractConfig) */
  Ud4pBifurcRefreshStrings ();

  /* Refresh right after PCI enumeration completes */
  Evt = EfiCreateProtocolNotifyEvent (
          &gEfiPciEnumerationCompleteProtocolGuid,
          TPL_CALLBACK,
          OnRefreshEvent,
          NULL,
          &mPciEnumReg
          );
  (VOID)Evt;

  /* Refresh right when user enters Gigabyte/AMITSE BIOS Setup (after BDS ConnectAll binds NVMe drivers!) */
  Evt = EfiCreateProtocolNotifyEvent (
          &mAmiTseSetupEnter,
          TPL_CALLBACK,
          OnRefreshEvent,
          NULL,
          &mSetupEnterReg
          );
  (VOID)Evt;

  return EFI_SUCCESS;
}
