/** @file
  Pre-PciBus Resizable BAR (PCIe ExtCap 0x0015) scanner and resizer for
  T5810ModInitDxe.

  Gated strictly by:
    1. T5810DxeCanApplyHardware() == TRUE
    2. T5810ModConfig.ActiveSettings.ReBarEnabled == 1
    3. Setup +0x2A == 1 (Memory Map IO above 4GB enabled)
**/

#include <Uefi.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <T5810DxeInternal.h>

STATIC VOID  *mPciRbNotifyReg = NULL;

// Deferred S3 bus-number fixup record when a GPU was resized behind an
// unenumerated root port before PciBus::Start() assigned its permanent bus.
typedef struct {
  BOOLEAN  Pending;
  UINT8    BridgeBus;
  UINT8    BridgeDev;
  UINT8    BridgeFun;
  UINT8    Dev;
  UINT8    Fun;
  UINT32   VidDid;
  UINT16   CtrlRegOff;
  UINT32   CtrlValue;
} T5810_REBAR_DEFERRED_S3;

STATIC T5810_REBAR_DEFERRED_S3  mDeferredS3[T5810_MAX_MOCK_REBAR_DEVS];
STATIC UINT32                   mDeferredS3Count = 0U;

STATIC
VOID
CopyAsciiMsg (
  OUT CHAR8        *Dst,
  IN  UINTN        DstSize,
  IN  CONST CHAR8  *Src
  )
{
  UINTN  Len;

  if (Dst == NULL || DstSize == 0U) {
    return;
  }
  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }
  Len = AsciiStrLen (Src);
  if (Len >= DstSize) {
    Len = DstSize - 1U;
  }
  CopyMem (Dst, Src, Len);
  Dst[Len] = '\0';
}

STATIC
UINT64
PciRbAddr (
  IN UINT8   Bus,
  IN UINT8   Dev,
  IN UINT8   Fun,
  IN UINT16  Reg
  )
{
  if (Reg < 0x100U) {
    return EFI_PCI_ADDRESS (Bus, Dev, Fun, (UINT8)Reg);
  }
  return ((UINT64)Reg << 32) | EFI_PCI_ADDRESS (Bus, Dev, Fun, 0);
}

STATIC
BOOLEAN
ExtCapVisited (
  IN CONST UINT16  *Visited,
  IN UINTN         Count,
  IN UINT16        Offset
  )
{
  UINTN  Idx;

  for (Idx = 0; Idx < Count; Idx++) {
    if (Visited[Idx] == Offset) {
      return TRUE;
    }
  }
  return FALSE;
}

// Compute best supported PCIe ReBAR size code from Capability register bits [31:4].
// Size code k represents 2^(20 + k) bytes (0=1M, 8=256M, 10=1G, 14=16G, 15=32G).
STATIC
BOOLEAN
ComputeTargetBarSizeCode (
  IN  UINT32  CapReg,
  IN  UINT8   RequestedCode,
  OUT UINT8   *TargetCode
  )
{
  UINT32  SupportedMask;
  INT32   MaxLimit;
  INT32   Bit;

  if (TargetCode == NULL) {
    return FALSE;
  }

  SupportedMask = CapReg >> 4;
  if (SupportedMask == 0U) {
    return FALSE;
  }

  // Auto/Max (0) caps conservatively at code 15 (32 GiB); explicit target caps at RequestedCode.
  MaxLimit = (RequestedCode == 0U) ? 15 : (INT32)RequestedCode;
  if (MaxLimit > 27) {
    MaxLimit = 27;
  }

  for (Bit = MaxLimit; Bit >= 0; Bit--) {
    if ((SupportedMask & (1U << (UINT32)Bit)) != 0U) {
      *TargetCode = (UINT8)Bit;
      return TRUE;
    }
  }

  return FALSE;
}

STATIC
BOOLEAN
ReadAbove4GEnabled (
  IN CONST T5810_DXE_CTX  *Ctx
  )
{
  UINT32  Val;

  if (!Ctx->SetupStoreLoaded) {
    return FALSE;
  }

  Val = 0;
  if (EFI_ERROR (T5810StoreGetField (&Ctx->StoreSession, T5810_FID_SETUP_ABOVE_4G, &Val))) {
    return FALSE;
  }
  return (BOOLEAN)(Val != 0U);
}

// Walk PCIe Extended Capabilities cleanly even when offsets are non-monotonic
// (PCIe spec allows out-of-order Next Pointer chains such as 0x100->0x250->0x160).
STATIC
BOOLEAN
FindExtCapOnDevice (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *PciRb,
  IN  UINT8                            Bus,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  UINT16                           TargetCapId,
  OUT UINT16                           *CapOffsetOut
  )
{
  UINT16  Visited[64];
  UINT16  CapOff;
  UINTN   Hops;

  if (PciRb == NULL || CapOffsetOut == NULL) {
    return FALSE;
  }

  CapOff = 0x100U;
  for (Hops = 0; Hops < 64U && CapOff >= 0x100U && CapOff <= 0xFF4U; Hops++) {
    UINT32  Hdr;
    UINT16  CapId;
    UINT16  NextOff;

    if (ExtCapVisited (Visited, Hops, CapOff)) {
      break;
    }
    Visited[Hops] = CapOff;

    Hdr = 0;
    if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, CapOff), 1, &Hdr)) ||
        Hdr == 0U || Hdr == 0xFFFFFFFFU)
    {
      break;
    }

    CapId   = (UINT16)(Hdr & 0xFFFFU);
    NextOff = (UINT16)((Hdr >> 20) & 0xFFCU);
    if (CapId == TargetCapId) {
      *CapOffsetOut = CapOff;
      return TRUE;
    }
    if (NextOff < 0x100U || NextOff > 0xFF4U) {
      break;
    }
    CapOff = NextOff;
  }

  return FALSE;
}

// Read-only scan used during HwDetectCaps() to populate ReBarDeviceDetected telemetry.
VOID
T5810ReBarProbeReadOnly (
  IN OUT T5810_HW_CAPS  *Caps
  )
{
  EFI_STATUS  Status;

  if (Caps == NULL || gBS == NULL) {
    return;
  }

 #if T5810_OVMF_MOCK_BUILD != 0
  {
    T5810_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;

    MockPci = NULL;
    Status  = gBS->LocateProtocol (&gT5810MockPciExtCapGuid, NULL, (VOID **)&MockPci);
    if (!EFI_ERROR (Status) && MockPci != NULL && MockPci->DevCount > 0U) {
      Caps->ReBarDeviceDetected = TRUE;
      Caps->ReBarCapBits        = MockPci->Devs[0].CapReg;
      return;
    }
  }
 #endif

  // Real PCIe Root Bridge Io read-only ExtCap 0x0015 probe.
  {
    UINTN                            HandleCount;
    EFI_HANDLE                       *Handles;
    UINTN                            Idx;
    EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *PciRb;

    HandleCount = 0;
    Handles     = NULL;
    Status      = gBS->LocateHandleBuffer (
                         ByProtocol,
                         &gEfiPciRootBridgeIoProtocolGuid,
                         NULL,
                         &HandleCount,
                         &Handles
                         );
    if (EFI_ERROR (Status) || Handles == NULL) {
      return;
    }

    for (Idx = 0; Idx < HandleCount; Idx++) {
      UINT16  Bus;

      PciRb  = NULL;
      Status = gBS->HandleProtocol (Handles[Idx], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&PciRb);
      if (EFI_ERROR (Status) || PciRb == NULL) {
        continue;
      }

      for (Bus = 0; Bus < 256U; Bus++) {
        UINT8  Dev;

        for (Dev = 0; Dev < 32U; Dev++) {
          UINT32  VidDid;
          UINT32  HdrTypeDword;
          UINT8   MaxFun;
          UINT8   Fun;

          VidDid = 0xFFFFFFFFU;
          Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, 0x00), 1, &VidDid);
          if (EFI_ERROR (Status) || (VidDid & 0xFFFFU) == 0xFFFFU) {
            continue;
          }

          HdrTypeDword = 0;
          PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, 0x0C), 1, &HdrTypeDword);
          MaxFun = (((HdrTypeDword >> 16) & 0x80U) != 0U) ? 8U : 1U;

          for (Fun = 0; Fun < MaxFun; Fun++) {
            UINT16  CapOff = 0;
            if (Fun != 0U) {
              VidDid = 0xFFFFFFFFU;
              if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, 0x00), 1, &VidDid)) ||
                  (VidDid & 0xFFFFU) == 0xFFFFU)
              {
                continue;
              }
            }
            if (FindExtCapOnDevice (PciRb, (UINT8)Bus, Dev, Fun, PCIE_EXTCAP_ID_REBAR, &CapOff)) {
              UINT32  CapReg = 0;
              PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, (UINT16)(CapOff + 4U)), 1, &CapReg);
              Caps->ReBarDeviceDetected = TRUE;
              Caps->ReBarCapBits        = CapReg;
              gBS->FreePool (Handles);
              return;
            }
          }
        }
      }
    }

    gBS->FreePool (Handles);
  }
}

STATIC
VOID
ProcessMockReBarDevices (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
 #if T5810_OVMF_MOCK_BUILD != 0
  EFI_STATUS                      Status;
  T5810_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;
  UINT32                          Idx;
  UINT8                           TargetCode;
  UINT8                           ReqCode;

  MockPci = NULL;
  Status  = gBS->LocateProtocol (&gT5810MockPciExtCapGuid, NULL, (VOID **)&MockPci);
  if (EFI_ERROR (Status) || MockPci == NULL || MockPci->DevCount == 0U) {
    Ctx->Status.ReBarState = T5810_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No PCIe ExtCap 0x0015 device found");
    return;
  }

  ReqCode = Ctx->ModConfig.ActiveSettings.ReBarTargetSizeCode;
  for (Idx = 0; Idx < MockPci->DevCount && Idx < T5810_MAX_MOCK_REBAR_DEVS; Idx++) {
    T5810_MOCK_REBAR_DEV    *Dev = &MockPci->Devs[Idx];
    T5810_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound];
    UINT8                   OldCode;
    UINT32                  NewCtrl;

    Ctx->Status.ReBarDevicesFound++;
    OldCode           = (UINT8)((Dev->CtrlReg >> 8) & 0x1FU);
    Res->Bus          = Dev->Bus;
    Res->Dev          = Dev->Dev;
    Res->Fun          = Dev->Fun;
    Res->BarIndex     = (UINT8)(Dev->CtrlReg & 0x07U);
    Res->VendorId     = Dev->VendorId;
    Res->DeviceId     = Dev->DeviceId;
    Res->ExtCapOffset = Dev->ExtCapOffset;
    Res->OldSizeCode  = OldCode;
    Res->NewSizeCode  = OldCode;
    Res->CapBits      = Dev->CapReg;

    if (!ComputeTargetBarSizeCode (Dev->CapReg, ReqCode, &TargetCode)) {
      continue;
    }

    NewCtrl              = (Dev->CtrlReg & ~(0x1FU << 8)) | ((UINT32)(TargetCode & 0x1FU) << 8);
    Dev->CtrlReg         = NewCtrl;
    Dev->CurrentSizeCode = TargetCode;
    Dev->WriteCount++;
    Ctx->Status.HwWriteCount++;

    // Immediate readback check + S3 PCI_CONFIG_WRITE replay.
    if (((Dev->CtrlReg >> 8) & 0x1FU) == TargetCode) {
      Res->NewSizeCode = TargetCode;
      Res->Resized     = 1U;
      Res->Verified    = 1U;
      Ctx->Status.ReBarDevicesResized++;
      T5810S3RecordPciWrite32 (
        Ctx,
        Dev->Bus,
        Dev->Dev,
        Dev->Fun,
        (UINT16)(Dev->ExtCapOffset + 8U),
        NewCtrl
        );
    }
  }

  if (Ctx->Status.ReBarDevicesResized > 0U) {
    Ctx->Status.ReBarState = T5810_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Pre-PciBus ReBAR programmed & S3-recorded");
  } else {
    Ctx->Status.ReBarState = T5810_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No BAR matched requested target size cap");
  }
 #else
  (VOID)Ctx;
 #endif
}

STATIC
VOID
ResizeReBarOnFunction (
  IN OUT T5810_DXE_CTX                   *Ctx,
  IN     EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *PciRb,
  IN     UINT8                           Bus,
  IN     UINT8                           Dev,
  IN     UINT8                           Fun,
  IN     UINT32                          VidDid,
  IN     UINT8                           ReqCode,
  IN     BOOLEAN                         DeferS3,
  IN     UINT8                           BridgeBus,
  IN     UINT8                           BridgeDev,
  IN     UINT8                           BridgeFun
  )
{
  UINT16  CapOff = 0;
  UINT32  Ctrl0  = 0;
  UINT8   NumBars;
  UINT8   BarSlot;

  if (!FindExtCapOnDevice (PciRb, Bus, Dev, Fun, PCIE_EXTCAP_ID_REBAR, &CapOff)) {
    return;
  }
  if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, (UINT16)(CapOff + 8U)), 1, &Ctrl0))) {
    return;
  }

  NumBars = (UINT8)((Ctrl0 >> 5) & 0x07U);
  if (NumBars == 0U || NumBars > 6U) {
    return;
  }

  for (BarSlot = 0; BarSlot < NumBars; BarSlot++) {
    UINT16  CapRegOff  = (UINT16)(CapOff + 4U + (UINT16)BarSlot * 8U);
    UINT16  CtrlRegOff = (UINT16)(CapOff + 8U + (UINT16)BarSlot * 8U);
    UINT32  CapReg     = 0;
    UINT32  CtrlReg    = 0;
    UINT32  NewCtrl;
    UINT32  RbCtrl     = 0;
    UINT8   TargetCode = 0;
    UINT8   OldCode;

    if (CtrlRegOff > 0xFFCU) {
      break;
    }
    if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, CapRegOff), 1, &CapReg))) {
      continue;
    }
    if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, CtrlRegOff), 1, &CtrlReg))) {
      continue;
    }
    OldCode = (UINT8)((CtrlReg >> 8) & 0x1FU);

    Ctx->Caps.ReBarDeviceDetected = TRUE;
    Ctx->Caps.ReBarCapBits       |= CapReg;

    if (Ctx->Status.ReBarDevicesFound < T5810_MAX_MOCK_REBAR_DEVS) {
      T5810_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound];
      Res->Bus          = Bus;
      Res->Dev          = Dev;
      Res->Fun          = Fun;
      Res->BarIndex     = (UINT8)(CtrlReg & 0x07U);
      Res->VendorId     = (UINT16)(VidDid & 0xFFFFU);
      Res->DeviceId     = (UINT16)(VidDid >> 16);
      Res->ExtCapOffset = CapOff;
      Res->OldSizeCode  = OldCode;
      Res->NewSizeCode  = OldCode;
      Res->CapBits      = CapReg;
    }
    Ctx->Status.ReBarDevicesFound++;

    if (!ComputeTargetBarSizeCode (CapReg, ReqCode, &TargetCode)) {
      continue;
    }

    NewCtrl = (CtrlReg & ~(0x1FU << 8)) | ((UINT32)(TargetCode & 0x1FU) << 8);
    if (EFI_ERROR (PciRb->Pci.Write (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, CtrlRegOff), 1, &NewCtrl))) {
      continue;
    }
    Ctx->Status.HwWriteCount++;
    if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Bus, Dev, Fun, CtrlRegOff), 1, &RbCtrl))) {
      continue;
    }

    if (((RbCtrl >> 8) & 0x1FU) == TargetCode) {
      if (Ctx->Status.ReBarDevicesFound <= T5810_MAX_MOCK_REBAR_DEVS) {
        T5810_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound - 1U];
        Res->NewSizeCode = TargetCode;
        Res->Resized     = 1U;
        Res->Verified    = 1U;
      }
      Ctx->Status.ReBarDevicesResized++;
      if (DeferS3) {
        if (mDeferredS3Count < T5810_MAX_MOCK_REBAR_DEVS) {
          T5810_REBAR_DEFERRED_S3  *D = &mDeferredS3[mDeferredS3Count++];
          D->Pending    = TRUE;
          D->BridgeBus  = BridgeBus;
          D->BridgeDev  = BridgeDev;
          D->BridgeFun  = BridgeFun;
          D->Dev        = Dev;
          D->Fun        = Fun;
          D->VidDid     = VidDid;
          D->CtrlRegOff = CtrlRegOff;
          D->CtrlValue  = NewCtrl;
        }
      } else {
        T5810S3RecordPciWrite32 (Ctx, Bus, Dev, Fun, CtrlRegOff, NewCtrl);
      }
    }
  }
}

#if T5810_OVMF_MOCK_BUILD == 0
// When PciBus::Start() has not yet assigned downstream bus numbers to Bus 0
// PCIe Root Ports (SecondaryBus == 0), safely assign a temporary unused bus
// number to probe and resize downstream ExtCap 0x0015 endpoints, then restore
// the bridge bus register immediately so PciBus enumerates normally with the
// resized BAR size. S3 PCI_CONFIG_WRITE is recorded at EndOfDxe with the
// permanent bus number assigned by PciBus.
STATIC
VOID
ProbeUnenumeratedRootPorts (
  IN OUT T5810_DXE_CTX                   *Ctx,
  IN     EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *PciRb,
  IN     UINT8                           ReqCode
  )
{
  UINT8  TempBus = 0;
  UINT8  Cand;
  UINT8  Dev;

  // Pick a scratch bus in 0x60..0x7E that currently has no device at Dev 0 Fun 0.
  for (Cand = 0x7EU; Cand >= 0x60U; Cand--) {
    UINT32  Probe = 0xFFFFFFFFU;
    if (!EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (Cand, 0, 0, 0x00), 1, &Probe)) &&
        (Probe & 0xFFFFU) == 0xFFFFU)
    {
      TempBus = Cand;
      break;
    }
  }
  if (TempBus == 0U) {
    return;
  }

  for (Dev = 0; Dev < 32U; Dev++) {
    UINT32  VidDid = 0xFFFFFFFFU;
    UINT32  HdrDword = 0;
    UINT8   MaxFun;
    UINT8   Fun;

    if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, 0, 0x00), 1, &VidDid)) ||
        (VidDid & 0xFFFFU) == 0xFFFFU)
    {
      continue;
    }
    PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, 0, 0x0C), 1, &HdrDword);
    MaxFun = (((HdrDword >> 16) & 0x80U) != 0U) ? 8U : 1U;

    for (Fun = 0; Fun < MaxFun; Fun++) {
      UINT32  FnHdr = 0;
      UINT32  BusReg = 0;
      UINT32  TempBusReg;
      UINT32  EpVidDid = 0xFFFFFFFFU;
      UINT32  EpHdr = 0;
      UINT8   EpMaxFun;
      UINT8   EpFun;

      if (Fun != 0U) {
        UINT32  FnVid = 0xFFFFFFFFU;
        if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, Fun, 0x00), 1, &FnVid)) ||
            (FnVid & 0xFFFFU) == 0xFFFFU)
        {
          continue;
        }
      }

      if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, Fun, 0x0C), 1, &FnHdr)) ||
          (((FnHdr >> 16) & 0x7FU) != 1U))
      {
        continue; // Not a Type 1 PCI-to-PCI bridge
      }
      if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, Fun, 0x18), 1, &BusReg)) ||
          ((BusReg >> 8) & 0xFFU) != 0U)
      {
        continue; // Already enumerated (already scanned above)
      }

      TempBusReg = (BusReg & 0xFF000000U) | ((UINT32)TempBus << 16) | ((UINT32)TempBus << 8) | 0U;
      if (EFI_ERROR (PciRb->Pci.Write (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, Fun, 0x18), 1, &TempBusReg))) {
        continue;
      }

      if (!EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (TempBus, 0, 0, 0x00), 1, &EpVidDid)) &&
          (EpVidDid & 0xFFFFU) != 0xFFFFU)
      {
        PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (TempBus, 0, 0, 0x0C), 1, &EpHdr);
        EpMaxFun = (((EpHdr >> 16) & 0x80U) != 0U) ? 8U : 1U;
        for (EpFun = 0; EpFun < EpMaxFun; EpFun++) {
          UINT32  CurEpVid = EpVidDid;
          if (EpFun != 0U) {
            CurEpVid = 0xFFFFFFFFU;
            if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (TempBus, 0, EpFun, 0x00), 1, &CurEpVid)) ||
                (CurEpVid & 0xFFFFU) == 0xFFFFU)
            {
              continue;
            }
          }
          ResizeReBarOnFunction (Ctx, PciRb, TempBus, 0, EpFun, CurEpVid, ReqCode, TRUE, 0, Dev, Fun);
        }
      }

      // Always restore original bridge bus register before PciBus runs.
      PciRb->Pci.Write (PciRb, EfiPciWidthUint32, PciRbAddr (0, Dev, Fun, 0x18), 1, &BusReg);
    }
  }
}
#endif

STATIC
VOID
ScanAndResizeRealRootBridges (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS                       Status;
  UINTN                            HandleCount;
  EFI_HANDLE                       *Handles;
  UINTN                            Idx;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *PciRb;
  UINT8                            ReqCode;

  if (!T5810DxeCanApplyHardware (&Ctx->Caps, NULL)) {
    return;
  }

  HandleCount = 0;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (
                       ByProtocol,
                       &gEfiPciRootBridgeIoProtocolGuid,
                       NULL,
                       &HandleCount,
                       &Handles
                       );
  if (EFI_ERROR (Status) || Handles == NULL) {
    return;
  }

  ReqCode = Ctx->ModConfig.ActiveSettings.ReBarTargetSizeCode;

  for (Idx = 0; Idx < HandleCount; Idx++) {
    UINT16  Bus;

    PciRb  = NULL;
    Status = gBS->HandleProtocol (Handles[Idx], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&PciRb);
    if (EFI_ERROR (Status) || PciRb == NULL) {
      continue;
    }

    for (Bus = 0; Bus < 256U; Bus++) {
      UINT8  Dev;

      for (Dev = 0; Dev < 32U; Dev++) {
        UINT32  VidDid;
        UINT32  HdrTypeDword;
        UINT8   MaxFun;
        UINT8   Fun;

        VidDid = 0xFFFFFFFFU;
        Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, 0x00), 1, &VidDid);
        if (EFI_ERROR (Status) || (VidDid & 0xFFFFU) == 0xFFFFU) {
          continue;
        }

        HdrTypeDword = 0;
        PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, 0x0C), 1, &HdrTypeDword);
        MaxFun = (((HdrTypeDword >> 16) & 0x80U) != 0U) ? 8U : 1U;

        for (Fun = 0; Fun < MaxFun; Fun++) {
          UINT32  FnVid = VidDid;
          if (Fun != 0U) {
            FnVid = 0xFFFFFFFFU;
            if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, 0x00), 1, &FnVid)) ||
                (FnVid & 0xFFFFU) == 0xFFFFU)
            {
              continue;
            }
          }
          ResizeReBarOnFunction (Ctx, PciRb, (UINT8)Bus, Dev, Fun, FnVid, ReqCode, FALSE, 0, 0, 0);
        }
      }
    }

   #if T5810_OVMF_MOCK_BUILD == 0
    if (Ctx->Status.ReBarDevicesFound == 0U) {
      ProbeUnenumeratedRootPorts (Ctx, PciRb, ReqCode);
    }
   #endif
  }

  gBS->FreePool (Handles);

  if (Ctx->Status.ReBarDevicesFound == 0U) {
    Ctx->Status.ReBarState = T5810_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No PCIe ExtCap 0x0015 device found");
  } else if (Ctx->Status.ReBarDevicesResized > 0U) {
    Ctx->Status.ReBarState = T5810_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Pre-PciBus ReBAR programmed & S3-recorded");
  } else {
    Ctx->Status.ReBarState = T5810_STATE_MISMATCH;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "ReBAR write did not stick on readback");
  }
}

VOID
T5810ReBarFinalizeS3AtEndOfDxe (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS                       Status;
  UINTN                            HandleCount;
  EFI_HANDLE                       *Handles;
  UINTN                            Idx;
  UINT32                           DIdx;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *PciRb;

  if (mDeferredS3Count == 0U || gBS == NULL) {
    return;
  }

  HandleCount = 0;
  Handles     = NULL;
  Status      = gBS->LocateHandleBuffer (
                       ByProtocol,
                       &gEfiPciRootBridgeIoProtocolGuid,
                       NULL,
                       &HandleCount,
                       &Handles
                       );
  if (EFI_ERROR (Status) || Handles == NULL) {
    return;
  }

  for (Idx = 0; Idx < HandleCount; Idx++) {
    PciRb = NULL;
    if (EFI_ERROR (gBS->HandleProtocol (Handles[Idx], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&PciRb)) || PciRb == NULL) {
      continue;
    }
    for (DIdx = 0; DIdx < mDeferredS3Count; DIdx++) {
      T5810_REBAR_DEFERRED_S3  *D = &mDeferredS3[DIdx];
      UINT32                   BusReg = 0;
      UINT8                    FinalBus;
      UINT32                   CheckVid = 0xFFFFFFFFU;

      if (!D->Pending) {
        continue;
      }
      if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (D->BridgeBus, D->BridgeDev, D->BridgeFun, 0x18), 1, &BusReg))) {
        continue;
      }
      FinalBus = (UINT8)((BusReg >> 8) & 0xFFU);
      if (FinalBus == 0U) {
        continue;
      }
      if (!EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr (FinalBus, D->Dev, D->Fun, 0x00), 1, &CheckVid)) &&
          CheckVid == D->VidDid)
      {
        T5810S3RecordPciWrite32 (Ctx, FinalBus, D->Dev, D->Fun, D->CtrlRegOff, D->CtrlValue);
        D->Pending = FALSE;
      }
    }
  }

  gBS->FreePool (Handles);
}

STATIC
VOID
EFIAPI
OnPciRootBridgeIoInstalled (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;

  if (!gDxeCtx.Status.ApplyCustomActions || !gDxeCtx.Status.CanApplyHardware) {
    return;
  }
  if (gDxeCtx.Status.ReBarDevicesResized > 0U) {
    return;
  }
  ScanAndResizeRealRootBridges (&gDxeCtx);
  T5810PublishStatus (&gDxeCtx);
}

VOID
T5810ReBarApplyPrePciBus (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  Ctx->Status.Above4GEnabled      = ReadAbove4GEnabled (Ctx);
  Ctx->Status.ReBarTargetSizeCode = Ctx->ModConfig.ActiveSettings.ReBarTargetSizeCode;

  if (Ctx->ModConfig.ActiveSettings.ReBarEnabled == 0U) {
    Ctx->Status.ReBarState = T5810_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Disabled by T5810ModConfig");
    return;
  }

  // Hard gate on Setup +0x2A (Above 4G Decode): stock PciRootBridge strips MEM64_DECODE when 0.
  if (!Ctx->Status.Above4GEnabled) {
    Ctx->Status.ReBarState = T5810_STATE_LOCKED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Blocked: Setup +0x2A (Above 4G) is Disabled");
    return;
  }

 #if T5810_OVMF_MOCK_BUILD != 0
  {
    T5810_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;

    MockPci = NULL;
    if (!EFI_ERROR (gBS->LocateProtocol (&gT5810MockPciExtCapGuid, NULL, (VOID **)&MockPci)) &&
        MockPci != NULL)
    {
      ProcessMockReBarDevices (Ctx);
      return;
    }
  }
 #endif

  // Real pre-PciBus pass + RootBridgeIo notify in case PciRootBridge dispatches after us.
  ScanAndResizeRealRootBridges (Ctx);
  if (Ctx->Status.ReBarDevicesFound == 0U && gBS != NULL) {
    EFI_EVENT  Evt;

    Evt = NULL;
    if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnPciRootBridgeIoInstalled, NULL, &Evt))) {
      gBS->RegisterProtocolNotify (&gEfiPciRootBridgeIoProtocolGuid, Evt, &mPciRbNotifyReg);
    }
  }
}
