/** @file
  Pre-PciBus Resizable BAR (PCIe ExtCap 0x0015) scanner and resizer for
  C612ModInitDxe.

  Gated strictly by:
    1. C612DxeCanApplyHardware() == TRUE
    2. C612ModConfig.ActiveSettings.ReBarEnabled == 1
    3. Setup +0x2A == 1 (Memory Map IO above 4GB enabled)
**/

#include <Uefi.h>
#include <IndustryStandard/Acpi.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <C612DxeInternal.h>

STATIC VOID  *mPciRbNotifyReg = NULL;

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
  IN CONST C612_DXE_CTX  *Ctx
  )
{
  UINT32  Val;

  if (!Ctx->SetupStoreLoaded) {
    return FALSE;
  }

  Val = 0;
  if (EFI_ERROR (C612StoreGetField (&Ctx->StoreSession, C612_FID_SETUP_ABOVE_4G, &Val))) {
    return FALSE;
  }
  return (BOOLEAN)(Val != 0U);
}

// Read-only scan used during HwDetectCaps() so Caps->ReBarDeviceDetected is populated
// before C612ModConfigValidateProfile() runs.
VOID
C612ReBarProbeReadOnly (
  IN OUT C612_HW_CAPS  *Caps
  )
{
  EFI_STATUS  Status;

  if (Caps == NULL || gBS == NULL) {
    return;
  }

 #if C612_OVMF_MOCK_BUILD != 0
  {
    C612_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;

    MockPci = NULL;
    Status  = gBS->LocateProtocol (&gC612MockPciExtCapGuid, NULL, (VOID **)&MockPci);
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
          UINT16  CapOff;
          UINTN   Hops;

          VidDid = 0xFFFFFFFFU;
          Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, 0x00), 1, &VidDid);
          if (EFI_ERROR (Status) || (VidDid & 0xFFFFU) == 0xFFFFU) {
            continue;
          }

          CapOff = 0x100U;
          for (Hops = 0; Hops < 64U && CapOff >= 0x100U && CapOff <= 0xFF8U; Hops++) {
            UINT32  Hdr;
            UINT16  CapId;
            UINT16  NextOff;

            Hdr    = 0;
            Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, CapOff), 1, &Hdr);
            if (EFI_ERROR (Status) || Hdr == 0U || Hdr == 0xFFFFFFFFU) {
              break;
            }
            CapId   = (UINT16)(Hdr & 0xFFFFU);
            NextOff = (UINT16)((Hdr >> 20) & 0xFFCU);
            if (CapId == PCIE_EXTCAP_ID_REBAR) {
              UINT32  CapReg;

              CapReg = 0;
              PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, 0, (UINT16)(CapOff + 4U)), 1, &CapReg);
              Caps->ReBarDeviceDetected = TRUE;
              Caps->ReBarCapBits        = CapReg;
              gBS->FreePool (Handles);
              return;
            }
            if (NextOff == 0U || NextOff <= CapOff) {
              break;
            }
            CapOff = NextOff;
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
  IN OUT C612_DXE_CTX  *Ctx
  )
{
 #if C612_OVMF_MOCK_BUILD != 0
  EFI_STATUS                      Status;
  C612_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;
  UINT32                          Idx;
  UINT8                           TargetCode;
  UINT8                           ReqCode;

  MockPci = NULL;
  Status  = gBS->LocateProtocol (&gC612MockPciExtCapGuid, NULL, (VOID **)&MockPci);
  if (EFI_ERROR (Status) || MockPci == NULL || MockPci->DevCount == 0U) {
    Ctx->Status.ReBarState = C612_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No PCIe ExtCap 0x0015 device found");
    return;
  }

  ReqCode = Ctx->ModConfig.ActiveSettings.ReBarTargetSizeCode;
  for (Idx = 0; Idx < MockPci->DevCount && Idx < C612_MAX_MOCK_REBAR_DEVS; Idx++) {
    C612_MOCK_REBAR_DEV    *Dev = &MockPci->Devs[Idx];
    C612_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound];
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
      C612S3RecordPciWrite32 (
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
    Ctx->Status.ReBarState = C612_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Pre-PciBus ReBAR programmed & S3-recorded");
  } else {
    Ctx->Status.ReBarState = C612_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No BAR matched requested target size cap");
  }
 #else
  (VOID)Ctx;
 #endif
}

#if !C612_OVMF_MOCK_BUILD
STATIC BOOLEAN
RootBusMap (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *Root, BOOLEAN Buses[256])
{
  UINT8 *Cursor;
  if (Root->SegmentNumber != 0 ||
      EFI_ERROR (Root->Configuration (Root, (VOID **)&Cursor)) || Cursor == NULL) return FALSE;
  for (UINTN Index = 0; Index < 64 && *Cursor == ACPI_ADDRESS_SPACE_DESCRIPTOR; ++Index) {
    CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *Window = (CONST EFI_ACPI_ADDRESS_SPACE_DESCRIPTOR *)Cursor;
    if (Window->Len != sizeof (*Window) - 3) return FALSE;
    if (Window->ResType == ACPI_ADDRESS_SPACE_TYPE_BUS && Window->AddrRangeMax <= 255) {
      for (UINTN Bus = (UINTN)Window->AddrRangeMin; Bus <= Window->AddrRangeMax; ++Bus) Buses[Bus] = TRUE;
    }
    Cursor += sizeof (*Window);
  }
  return TRUE;
}

STATIC
VOID
ScanAndResizeRealRootBridges (
  IN OUT C612_DXE_CTX  *Ctx
  )
{
  EFI_STATUS                       Status;
  UINTN                            HandleCount;
  EFI_HANDLE                       *Handles;
  UINTN                            Idx;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *PciRb;
  UINT8                            ReqCode;

  if (!C612DxeCanApplyHardware (&Ctx->Caps, NULL)) {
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
    BOOLEAN Buses[256];
    ZeroMem (Buses, sizeof (Buses));

    PciRb  = NULL;
    Status = gBS->HandleProtocol (Handles[Idx], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&PciRb);
    if (EFI_ERROR (Status) || PciRb == NULL || !RootBusMap (PciRb, Buses)) {
      continue;
    }

    for (Bus = 0; Bus < 256U; Bus++) {
      UINT8  Dev;
      if (!Buses[Bus]) continue;

      for (Dev = 0; Dev < 32U; Dev++) {
        for (UINT8 Fun = 0; Fun < 8; ++Fun) {
          UINT32  VidDid;
          UINT16  CapOff;
          UINTN   Hops;

          VidDid = 0xFFFFFFFFU;
          Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, 0x00), 1, &VidDid);
          if (EFI_ERROR (Status) || (VidDid & 0xFFFFU) == 0xFFFFU) {
            continue;
          }

          UINT32 Type;
          if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, 0x0C), 1, &Type)) ||
              (Type & 0x007F0000U) != 0) continue;
          CapOff = 0x100U;
          for (Hops = 0; Hops < 64U && CapOff >= 0x100U && CapOff <= 0xFF4U; Hops++) {
            UINT32  Hdr;
            UINT16  CapId;
            UINT16  NextOff;

            Hdr    = 0;
            Status = PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, CapOff), 1, &Hdr);
            if (EFI_ERROR (Status) || Hdr == 0U || Hdr == 0xFFFFFFFFU) {
              break;
            }
            CapId   = (UINT16)(Hdr & 0xFFFFU);
            NextOff = (UINT16)((Hdr >> 20) & 0xFFCU);

            if (CapId == PCIE_EXTCAP_ID_REBAR) {
              UINT32  Ctrl0;
              UINT8   NumBars;
              UINT8   BarSlot;

              Ctrl0 = 0;
              if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, (UINT16)(CapOff + 8U)), 1, &Ctrl0))) {
                break;
              }
              NumBars = (UINT8)((Ctrl0 >> 5) & 0x07U);
              if (NumBars == 0U || NumBars > 6U) {
                break;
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
                if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, CapRegOff), 1, &CapReg))) {
                  continue;
                }
                if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, CtrlRegOff), 1, &CtrlReg))) {
                  continue;
                }
                OldCode = (UINT8)((CtrlReg >> 8) & 0x1FU);

                if (Ctx->Status.ReBarDevicesFound < C612_MAX_MOCK_REBAR_DEVS) {
                  C612_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound];
                  Res->Bus          = (UINT8)Bus;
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
                if (EFI_ERROR (PciRb->Pci.Write (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, CtrlRegOff), 1, &NewCtrl))) {
                  continue;
                }
                Ctx->Status.HwWriteCount++;
                if (EFI_ERROR (PciRb->Pci.Read (PciRb, EfiPciWidthUint32, PciRbAddr ((UINT8)Bus, Dev, Fun, CtrlRegOff), 1, &RbCtrl))) {
                  continue;
                }

                if (((RbCtrl >> 8) & 0x1FU) == TargetCode) {
                  if (Ctx->Status.ReBarDevicesFound <= C612_MAX_MOCK_REBAR_DEVS) {
                    C612_REBAR_DEV_RESULT  *Res = &Ctx->Status.ReBarDevs[Ctx->Status.ReBarDevicesFound - 1U];
                    Res->NewSizeCode = TargetCode;
                    Res->Resized     = 1U;
                    Res->Verified    = 1U;
                  }
                  Ctx->Status.ReBarDevicesResized++;
                  C612S3RecordPciWrite32 (Ctx, (UINT8)Bus, Dev, Fun, CtrlRegOff, NewCtrl);
                }
              }
            }

            if (NextOff == 0U || NextOff <= CapOff) {
              break;
            }
            CapOff = NextOff;
          }
        }
      }
    }
  }

  gBS->FreePool (Handles);

  if (Ctx->Status.ReBarDevicesFound == 0U) {
    Ctx->Status.ReBarState = C612_STATE_UNSUPPORTED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "No PCIe ExtCap 0x0015 device found");
  } else if (Ctx->Status.ReBarDevicesResized > 0U) {
    Ctx->Status.ReBarState = C612_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Pre-PciBus ReBAR programmed & S3-recorded");
  } else {
    Ctx->Status.ReBarState = C612_STATE_MISMATCH;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "ReBAR write did not stick on readback");
  }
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
  C612Log ("ReBAR root-bridge protocol notification\r\n");
  C612LogOutcome ();
  C612PublishStatus (&gDxeCtx);
}
#endif

VOID
C612ReBarApplyPrePciBus (
  IN OUT C612_DXE_CTX  *Ctx
  )
{
  Ctx->Status.Above4GEnabled      = ReadAbove4GEnabled (Ctx);
  Ctx->Status.ReBarTargetSizeCode = Ctx->ModConfig.ActiveSettings.ReBarTargetSizeCode;

  if (Ctx->ModConfig.ActiveSettings.ReBarEnabled == 0U) {
    Ctx->Status.ReBarState = C612_STATE_VERIFIED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Disabled by C612ModConfig");
    return;
  }

  // Hard gate on Setup +0x2A (Above 4G Decode): stock PciRootBridge strips MEM64_DECODE when 0.
  if (!Ctx->Status.Above4GEnabled) {
    Ctx->Status.ReBarState = C612_STATE_LOCKED;
    CopyAsciiMsg (Ctx->Status.ReBarReason, sizeof (Ctx->Status.ReBarReason), "Blocked: Setup +0x2A (Above 4G) is Disabled");
    return;
  }

 #if C612_OVMF_MOCK_BUILD != 0
  {
    C612_MOCK_PCI_EXTCAP_PROTOCOL  *MockPci;

    MockPci = NULL;
    if (!EFI_ERROR (gBS->LocateProtocol (&gC612MockPciExtCapGuid, NULL, (VOID **)&MockPci)) &&
        MockPci != NULL)
    {
      ProcessMockReBarDevices (Ctx);
      return;
    }
    return;
  }
 #else

  // Real pre-PciBus pass + RootBridgeIo notify in case PciRootBridge dispatches after us.
  ScanAndResizeRealRootBridges (Ctx);
  if (Ctx->Status.ReBarDevicesFound == 0U && gBS != NULL) {
    EFI_EVENT  Evt;

    Evt = NULL;
    if (!EFI_ERROR (gBS->CreateEvent (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnPciRootBridgeIoInstalled, NULL, &Evt))) {
      gBS->RegisterProtocolNotify (&gEfiPciRootBridgeIoProtocolGuid, Evt, &mPciRbNotifyReg);
    }
  }
 #endif
}
