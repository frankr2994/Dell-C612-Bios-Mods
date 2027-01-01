/** @file
  Hardware probe, #GP-guarded MSR reader, PCIe/SMBIOS/HII enumerator,
  and DELL_PWS_EC_PROTOCOL read-only telemetry backend for T5810Gui.efi.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/Cpu.h>
#include <Protocol/Smbios.h>
#include <Protocol/PciIo.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/HiiDatabase.h>
#include <Protocol/HiiString.h>
#include <IndustryStandard/Pci.h>
#include "GuiInternal.h"

extern BOOLEAN EFIAPI T5810GuiReadMsrAsm (IN UINT32 Index, OUT UINT64 *Value);
extern VOID    EFIAPI T5810GuiGpHandler (VOID);

// Verified A34 EC / Telemetry protocol GUIDs (from build/p2v1/ec-telemetry-notes.md).
STATIC EFI_GUID  gDellEcIoProtocolGuid =
  { 0xA48E3FDC, 0xF716, 0x4F88, { 0xA2, 0x36, 0xCE, 0xF8, 0x40, 0x33, 0x58, 0xAA } };
STATIC EFI_GUID  gDellPwsEcProtocolGuid =
  { 0x94FBA9BC, 0x16A5, 0x45CA, { 0xAF, 0x89, 0x7F, 0x32, 0xFD, 0x30, 0xB6, 0x5E } };
STATIC EFI_GUID  gDellAdvSysMgmtConfigGuid =
  { 0xB773A3E7, 0x8A1E, 0x41FE, { 0x97, 0x6F, 0x8A, 0x99, 0x8F, 0xB0, 0x80, 0xBB } };

// Exact verified DELL_PWS_EC_PROTOCOL read-only method signatures (no This pointer):
//   +0x98: EFI_STATUS (EFIAPI *)(UINT8 Cat, UINT8 SensorIdx, UINT8 *HealthStatus)
//   +0xA0: EFI_STATUS (EFIAPI *)(UINT8 Cat, UINT8 SensorIdx, UINT16 *NominalVal)
//   +0xA8: EFI_STATUS (EFIAPI *)(UINT8 Cat, UINT8 SensorIdx, UINT16 *LiveVal)
//   +0xD0: EFI_STATUS (EFIAPI *)(UINT8 Cat, UINT8 SensorIdx, UINT16 *AltVal)
typedef EFI_STATUS (EFIAPI *PWS_EC_GET_U8_FN)(IN UINT8 Cat, IN UINT8 SensorIdx, OUT UINT8 *OutVal);
typedef EFI_STATUS (EFIAPI *PWS_EC_GET_U16_FN)(IN UINT8 Cat, IN UINT8 SensorIdx, OUT UINT16 *OutVal);

// Private temporary-IDT #GP guard (never conflicts with A34 CpuArchDxe and never calls CpuDeadLoop).
#pragma pack(1)
typedef struct {
  UINT16  OffsetLow;
  UINT16  Selector;
  UINT8   Ist;
  UINT8   Attributes;
  UINT16  OffsetMiddle;
  UINT32  OffsetHigh;
  UINT32  Reserved;
} T5810_GUI_IDT_GATE;
#pragma pack()

STATIC_ASSERT (sizeof (T5810_GUI_IDT_GATE) == 16, "X64 IDT gate must be 16 bytes");
STATIC_ASSERT (
  sizeof (IA32_DESCRIPTOR) == 10 &&
  OFFSET_OF (IA32_DESCRIPTOR, Limit) == 0 &&
  OFFSET_OF (IA32_DESCRIPTOR, Base) == 2,
  "IA32_DESCRIPTOR must match 10-byte LIDT operand"
  );

STATIC T5810_GUI_IDT_GATE  mGuiPrivateIdt[256];
UINTN                      gT5810GuiOriginalGp = 0;
IA32_DESCRIPTOR            gT5810GuiOriginalIdtr;
STATIC BOOLEAN             gGpHandlerInstalled = TRUE;

STATIC
VOID
InstallGuiGpGate (
  OUT T5810_GUI_IDT_GATE  *Gate,
  IN  UINT16              Selector,
  IN  UINTN               Handler
  )
{
  Gate->OffsetLow    = (UINT16)Handler;
  Gate->Selector     = Selector;
  Gate->Ist          = 0;
  Gate->Attributes   = 0x8E;
  Gate->OffsetMiddle = (UINT16)(Handler >> 16);
  Gate->OffsetHigh   = (UINT32)(Handler >> 32);
  Gate->Reserved     = 0;
}

STATIC
VOID
InstallGpHandler (
  VOID
  )
{
  gGpHandlerInstalled = TRUE;
}

VOID
TelemetryShutdown (
  VOID
  )
{
  // Private temporary IDT is restored immediately after every single RDMSR.
}

STATIC
BOOLEAN
SafeReadMsr64 (
  IN  UINT32  Index,
  OUT UINT64  *Value
  )
{
  IA32_DESCRIPTOR     Original;
  IA32_DESCRIPTOR     Current;
  T5810_GUI_IDT_GATE  *Gate;
  UINTN               CopySize;
  UINT16              CurrentCs;
  UINT64              OrigOffset;
  BOOLEAN             CanChain;
  BOOLEAN             Interrupts;
  BOOLEAN             Ok;
  UINT64              OutVal;

  if (Value == NULL) {
    return FALSE;
  }

  *Value     = 0;
  OutVal     = 0;
  Interrupts = SaveAndDisableInterrupts ();
  AsmReadIdtr (&Original);
  CurrentCs = AsmReadCs ();
  ZeroMem (mGuiPrivateIdt, sizeof (mGuiPrivateIdt));

  CopySize = 0;
  if (Original.Base != 0) {
    UINTN  OrigSize = (UINTN)Original.Limit + 1U;
    CopySize = MIN (OrigSize, sizeof (mGuiPrivateIdt));
    CopyMem (mGuiPrivateIdt, (CONST VOID *)(UINTN)Original.Base, CopySize);
  }

  Gate       = &mGuiPrivateIdt[13];
  OrigOffset = 0;
  CanChain   = FALSE;
  if (CopySize >= 14U * sizeof (*Gate)) {
    OrigOffset = ((UINT64)Gate->OffsetHigh << 32) |
                 ((UINT64)Gate->OffsetMiddle << 16) |
                 (UINT64)Gate->OffsetLow;
    CanChain = (BOOLEAN)((Gate->Attributes & 0x9EU) == 0x8EU &&
                         Gate->Selector == CurrentCs &&
                         OrigOffset != 0ULL &&
                         Gate->Reserved == 0U &&
                         (Gate->Ist & 0xF8U) == 0U);
  }

  gT5810GuiOriginalGp   = CanChain ? (UINTN)OrigOffset : 0U;
  gT5810GuiOriginalIdtr = Original;
  InstallGuiGpGate (Gate, CurrentCs, (UINTN)T5810GuiGpHandler);
  Current.Base  = (UINTN)mGuiPrivateIdt;
  Current.Limit = (UINT16)(MAX (CopySize, 14U * sizeof (*Gate)) - 1U);
  AsmWriteIdtr (&Current);

  Ok = T5810GuiReadMsrAsm (Index, &OutVal);

  AsmWriteIdtr (&Original);
  gT5810GuiOriginalGp = 0;
  SetInterruptState (Interrupts);

  *Value = Ok ? OutVal : 0ULL;
  return Ok;
}

STATIC
BOOLEAN
DetectQemuTcg (
  OUT BOOLEAN  *IsVirt
  )
{
  UINT32  RegB = 0;
  UINT32  RegC = 0;
  UINT32  RegD = 0;

  AsmCpuid (1, NULL, NULL, &RegC, NULL);
  *IsVirt = (BOOLEAN)((RegC & BIT31) != 0);
  if (!(*IsVirt)) {
    return FALSE;
  }
  AsmCpuid (0x40000000, NULL, &RegB, &RegC, &RegD);
  return (BOOLEAN)(RegB == 0x54474354U && RegC == 0x43544743U && RegD == 0x47435447U);
}

STATIC
VOID
CopyAsciiSafe (
  OUT CHAR8       *Dst,
  IN  UINTN       DstSize,
  IN  CONST CHAR8 *Src
  )
{
  UINTN  Len;

  if (Dst == NULL || DstSize == 0) {
    return;
  }
  if (Src == NULL) {
    Dst[0] = '\0';
    return;
  }
  while (*Src == ' ') {
    Src++;
  }
  Len = AsciiStrLen (Src);
  if (Len >= DstSize) {
    Len = DstSize - 1;
  }
  CopyMem (Dst, Src, Len);
  Dst[Len] = '\0';
}

STATIC
VOID
InitT5810SensorTemplates (
  OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  STATIC CONST CHAR8  *TempNames[T5810_EC_TEMP_COUNT] = {
    "CPU 1 - PECI",
    "True Ambient",
    "Memory Sensor 1",
    "Memory Sensor 2",
    "Hard Drive 1",
    "Hard Drive 2",
    "Hard Drive 3",
    "PCIe 2 Graphics",
    "PCIe 4 Graphics"
  };
  STATIC CONST CHAR8  *TempLocs[T5810_EC_TEMP_COUNT] = {
    "Processor", "System", "Memory", "Memory",
    "Drive Bay", "Drive Bay", "Drive Bay", "Add-in", "Add-in"
  };
  STATIC CONST CHAR8  *FanNames[T5810_EC_FAN_COUNT] = {
    "CPU Fan 1",
    "Memory Fan Right",
    "Memory Fan Left",
    "PCI Fan",
    "Hard Drive Fan"
  };
  STATIC CONST UINT8  FanEcIdx[T5810_EC_FAN_COUNT]    = { 0x00, 0x02, 0x03, 0x04, 0x06 };
  STATIC CONST UINT8  FanAssocTemp[T5810_EC_FAN_COUNT] = { 0, 3, 4, 8, 5 };
  UINTN               Idx;

  for (Idx = 0; Idx < T5810_EC_TEMP_COUNT; Idx++) {
    Tel->Temps[Idx].Name         = TempNames[Idx];
    Tel->Temps[Idx].Location     = TempLocs[Idx];
    Tel->Temps[Idx].EcIndex      = (UINT8)Idx;
    Tel->Temps[Idx].Valid        = FALSE;
    Tel->Temps[Idx].HealthStatus = 6;
  }
  for (Idx = 0; Idx < T5810_EC_FAN_COUNT; Idx++) {
    Tel->Fans[Idx].Name         = FanNames[Idx];
    Tel->Fans[Idx].EcIndex      = FanEcIdx[Idx];
    Tel->Fans[Idx].AssocTempIdx = FanAssocTemp[Idx];
    Tel->Fans[Idx].Valid        = FALSE;
    Tel->Fans[Idx].HealthStatus = 6;
  }
}

STATIC
CHAR8 *
SmbiosStr (
  IN EFI_SMBIOS_TABLE_HEADER  *Hdr,
  IN UINT8                    Id
  )
{
  CHAR8  *P = (CHAR8 *)Hdr + Hdr->Length;

  if (Id == 0) {
    return "";
  }
  while (*P != '\0' && --Id != 0) {
    P += AsciiStrLen (P) + 1;
  }
  return (*P != '\0') ? P : "";
}

STATIC
VOID
ProbeSmbios (
  IN OUT T5810_HW_CAPS        *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  EFI_SMBIOS_PROTOCOL      *Sm;
  EFI_SMBIOS_TABLE_HEADER  *Hdr;
  EFI_SMBIOS_HANDLE        Handle = 0xFFFE;
  BOOLEAN                  IsDell = FALSE;
  BOOLEAN                  IsA34  = FALSE;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    return;
  }

  while (!EFI_ERROR (Sm->GetNext (Sm, &Handle, NULL, &Hdr, NULL))) {
    UINT8  *B = (UINT8 *)Hdr;
    if (Hdr->Length < 8) {
      continue;
    }
    if (Hdr->Type == 0) {
      CopyAsciiSafe (Tel->BiosVendor, sizeof (Tel->BiosVendor), SmbiosStr (Hdr, B[4]));
      CopyAsciiSafe (Tel->BiosVersion, sizeof (Tel->BiosVersion), SmbiosStr (Hdr, B[5]));
      if (AsciiStrCmp (Tel->BiosVersion, "A34") == 0) {
        IsA34 = TRUE;
      }
    } else if (Hdr->Type == 1) {
      CONST CHAR8  *Vendor  = SmbiosStr (Hdr, B[4]);
      CONST CHAR8  *Product = SmbiosStr (Hdr, B[5]);
      CopyAsciiSafe (Tel->ProductName, sizeof (Tel->ProductName), Product);
      if (AsciiStrStr (Vendor, "Dell") != NULL && (AsciiStrCmp (Product, "Precision Tower 5810") == 0 || AsciiStrCmp (Product, "Precision T5810") == 0)) {
        IsDell = TRUE;
      }
    } else if (Hdr->Type == 17 && Hdr->Length >= 21 && Tel->DimmCount < T5810_MAX_DIMM_SLOTS) {
      UINT16  SizeRaw = ReadUnaligned16 ((UINT16 *)(B + 12));
      if (SizeRaw != 0 && SizeRaw != 0xFFFF) {
        T5810_DIMM_INFO  *D = &Tel->Dimms[Tel->DimmCount++];
        UINT32           MiB;
        if ((SizeRaw & 0x8000U) != 0) {
          MiB = (UINT32)(SizeRaw & 0x7FFFU) / 1024U;
        } else {
          MiB = (UINT32)SizeRaw;
        }
        CopyAsciiSafe (D->Locator, sizeof (D->Locator), SmbiosStr (Hdr, B[16]));
        D->SizeMiB    = MiB;
        D->TotalWidth = ReadUnaligned16 ((UINT16 *)(B + 8));
        D->DataWidth  = ReadUnaligned16 ((UINT16 *)(B + 10));
        D->SpeedMHz   = (Hdr->Length >= 23) ? ReadUnaligned16 ((UINT16 *)(B + 21)) : 0;
        Tel->TotalMemMiB += MiB;
        if (D->TotalWidth > D->DataWidth && D->DataWidth >= 64) {
          Caps->EccCapable = TRUE;
        }
      }
    }
  }

  Caps->IsNativeDellT5810A34 = (BOOLEAN)(IsDell && IsA34 && !Caps->IsVirtualized);
}

STATIC
BOOLEAN
PciRead32 (
  IN  EFI_PCI_IO_PROTOCOL  *Pci,
  IN  UINT32               Off,
  OUT UINT32               *Val
  )
{
  return (BOOLEAN)!EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, Off, 1, Val));
}

STATIC
BOOLEAN
RbRead32 (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT32                           Bus,
  IN  UINT32                           Dev,
  IN  UINT32                           Fn,
  IN  UINT32                           Reg,
  OUT UINT32                           *Val
  )
{
  UINT64  Addr = (Reg < 0x100U)
                   ? EFI_PCI_ADDRESS (Bus, Dev, Fn, Reg)
                   : (((UINT64)Reg << 32) | EFI_PCI_ADDRESS (Bus, Dev, Fn, 0));
  return (BOOLEAN)!EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint32, Addr, 1, Val));
}

STATIC
VOID
ProbePciAndUncore (
  IN OUT T5810_HW_CAPS        *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  EFI_HANDLE           *Handles = NULL;
  UINTN                Count    = 0;
  UINTN                Idx;
  EFI_PCI_IO_PROTOCOL  *Pci;

  if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles))) {
    for (Idx = 0; Idx < Count; Idx++) {
      UINTN    Seg, Bus, Dev, Fn;
      UINT32   H[16];
      UINT32   Cap, Link, Pos, J, Id, ClassCode, Hdr;
      BOOLEAN  IsPcie   = FALSE;
      BOOLEAN  HasReBar = FALSE;
      BOOLEAN  HasSriov = FALSE;
      UINT32   ReBarCap = 0;
      UINT32   ReBarCtl = 0;
      UINT8    LWidth   = 0;
      UINT8    LSpeed   = 0;

      if (EFI_ERROR (gBS->HandleProtocol (Handles[Idx], &gEfiPciIoProtocolGuid, (VOID **)&Pci)) ||
          EFI_ERROR (Pci->GetLocation (Pci, &Seg, &Bus, &Dev, &Fn)) ||
          EFI_ERROR (Pci->Pci.Read (Pci, EfiPciIoWidthUint32, 0, 16, H)))
      {
        continue;
      }

      ClassCode = H[2] >> 8;
      Hdr       = (H[3] >> 16) & 0x7FU;

      // Detect active 64-bit BARs above 4 GiB.
      if (Hdr == 0) {
        for (J = 0; J < 5; J++) {
          UINT32  BarLo = H[4 + J];
          if ((BarLo & 0x1U) == 0 && ((BarLo >> 1) & 0x3U) == 2U) {
            UINT32  BarHi = H[5 + J];
            if (BarHi != 0) {
              Caps->Mem64ApertureActive = TRUE;
            }
            J++;
          }
        }
      }

      if ((H[1] & BIT20) != 0 && Hdr <= 1) {
        Pos = H[13] & 0xFCU;
        for (J = 0; J < 48 && Pos >= 0x40 && Pos <= 0xFC; J++) {
          if (!PciRead32 (Pci, Pos, &Cap) || Cap == MAX_UINT32) {
            break;
          }
          if ((Cap & 0xFFU) == 0x10U) {
            IsPcie = TRUE;
            if (Pos <= 0xECU && PciRead32 (Pci, Pos + 0x10U, &Link)) {
              LWidth = (UINT8)((Link >> 20) & 0x3FU);
              LSpeed = (UINT8)((Link >> 16) & 0x0FU);
            }
            break;
          }
          Pos = (Cap >> 8) & 0xFCU;
        }
      }

      if (IsPcie) {
        Pos = 0x100U;
        for (J = 0; J < 256 && Pos >= 0x100U && Pos <= 0xFFCU; J++) {
          if (!PciRead32 (Pci, Pos, &Cap) || Cap == MAX_UINT32 || Cap == 0) {
            break;
          }
          Id = Cap & 0xFFFFU;
          if (Id == 0x0015U && Pos <= 0xFF4U) {
            HasReBar = TRUE;
            (VOID)PciRead32 (Pci, Pos + 4U, &ReBarCap);
            (VOID)PciRead32 (Pci, Pos + 8U, &ReBarCtl);
            Caps->ReBarDeviceDetected = TRUE;
            Caps->ReBarCapBits       |= ReBarCap;
          } else if (Id == 0x0010U) {
            HasSriov = TRUE;
          }
          Pos = (Cap >> 20) & 0xFFCU;
        }
      }

      // Record interesting PCI/PCIe devices (endpoints, bridges with link, display/storage/net).
      if (Tel->PciCount < T5810_MAX_PCI_DEVS &&
          (IsPcie || HasReBar || HasSriov || (ClassCode >> 16) == 0x03 ||
           (ClassCode >> 16) == 0x01 || (ClassCode >> 16) == 0x02 || (ClassCode >> 16) == 0x0C))
      {
        T5810_PCI_DEV_INFO  *D = &Tel->PciDevs[Tel->PciCount++];
        UINT8               BaseClass = (UINT8)(ClassCode >> 16);
        CONST CHAR8         *Desc;

        D->Segment   = (UINT16)Seg;
        D->Bus       = (UINT8)Bus;
        D->Dev       = (UINT8)Dev;
        D->Fn        = (UINT8)Fn;
        D->VendorId  = (UINT16)(H[0] & 0xFFFFU);
        D->DeviceId  = (UINT16)(H[0] >> 16);
        D->ClassCode = ClassCode;
        D->LinkWidth = LWidth;
        D->LinkSpeed = LSpeed;
        D->HasReBar  = HasReBar;
        D->ReBarCaps = ReBarCap;
        D->ReBarCtrl = ReBarCtl;
        D->HasSriov  = HasSriov;

        switch (BaseClass) {
          case 0x01: Desc = "Storage Ctrl"; break;
          case 0x02: Desc = "Network Ctrl"; break;
          case 0x03: Desc = "Display/GPU";  break;
          case 0x06: Desc = "PCIe Bridge";  break;
          case 0x0C: Desc = "USB/Serial";   break;
          default:   Desc = "PCIe Device";  break;
        }
        CopyAsciiSafe (D->Label, sizeof (D->Label), Desc);
      }
    }
    FreePool (Handles);
  }

  // Native T5810 A34 uncore PCU/IMC read-only probe.
  if (Caps->IsNativeDellT5810A34 &&
      (Caps->CpuSignature == T5810_CPUID_HASWELL_EP_V3 || Caps->CpuSignature == T5810_CPUID_BROADWELL_EP_V4))
  {
    EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb;
    UINT32                           DidHi = (Caps->CpuSignature == T5810_CPUID_HASWELL_EP_V3) ? 0x2FU : 0x6FU;
    if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &Count, &Handles))) {
      for (Idx = 0; Idx < Count; Idx++) {
        UINT32  Bus, Id, Off, Val;
        if (EFI_ERROR (gBS->HandleProtocol (Handles[Idx], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&Rb))) {
          continue;
        }
        for (Bus = 0; Bus < 256; Bus++) {
          if (!RbRead32 (Rb, Bus, 30, 3, 0, &Id) || (Id & 0xFFFFU) != 0x8086U || (Id >> 24) != DidHi) {
            continue;
          }
          for (Off = 0; Off < 5; Off++) {
            if (RbRead32 (Rb, Bus, 30, 3, 0x84U + Off * 4U, &Val) && Val != MAX_UINT32) {
              Caps->CapId[Off] = Val;
            }
          }
          if (RbRead32 (Rb, Bus, 19, 0, 0x7CU, &Val) && Val != MAX_UINT32) {
            Caps->ImcMcmtr = Val;
            Caps->EccActive = (BOOLEAN)(((Val >> 2) & 1U) != 0);
          }
          break;
        }
      }
      FreePool (Handles);
    }
  }
}

STATIC
VOID
ProbeNativeMsrs (
  IN OUT T5810_HW_CAPS        *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  UINT32  MaxLeaf = 0;
  UINT32  ThermEax = 0;
  BOOLEAN HasDts = FALSE;
  BOOLEAN HasPtm = FALSE;
  UINT64  Val;

  if (!Caps->IsNativeDellT5810A34 || Caps->IsVirtualized || !gGpHandlerInstalled) {
    return;
  }
  if (Caps->CpuSignature != T5810_CPUID_HASWELL_EP_V3 &&
      Caps->CpuSignature != T5810_CPUID_BROADWELL_EP_V4)
  {
    return;
  }

  AsmCpuid (0, &MaxLeaf, NULL, NULL, NULL);
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  if (SafeReadMsr64 (0x08BU, &Val)) {
    Tel->MicrocodeRevValid = TRUE;
    Tel->MicrocodeRev      = (UINT32)(Val >> 32);
  }
  if (MaxLeaf >= 6) {
    AsmCpuid (6, &ThermEax, NULL, NULL, NULL);
    HasDts = (BOOLEAN)((ThermEax & BIT0) != 0);
    HasPtm = (BOOLEAN)((ThermEax & BIT6) != 0);
  }

  if (SafeReadMsr64 (0x035U, &Val)) {
    UINT32  Cores = (UINT32)((Val >> 16) & 0xFFFFU);
    if (Cores >= 1U && Cores <= 64U) {
      Caps->PackageCores = (UINT8)Cores;
    }
  }
  if (SafeReadMsr64 (0x0CEU, &Val)) {
    Caps->MsrPlatformInfoValid = TRUE;
    Caps->MsrPlatformInfo      = Val;
    Tel->MaxNonTurboRatio      = (UINT32)((Val >> 8) & 0xFFU);
  }
  if (SafeReadMsr64 (0x194U, &Val)) {
    Caps->MsrFlexRatioValid = TRUE;
    Caps->MsrFlexRatio      = Val;
  }
  if (SafeReadMsr64 (0x198U, &Val)) {
    UINT32  VidRaw;
    Tel->MsrPerfStatusValid = TRUE;
    Tel->MsrPerfStatus      = Val;
    Tel->CurCoreRatio       = (UINT32)((Val >> 8) & 0xFFU);
    VidRaw                  = (UINT32)((Val >> 32) & 0xFFFFU);
    Tel->CoreVidMv          = (VidRaw * 1000U) / 8192U;
  }
  if (SafeReadMsr64 (0x150U, &Val)) {
    Tel->MsrOcMailboxValid = TRUE;
    Tel->MsrOcMailbox      = Val;
  }
  if (SafeReadMsr64 (0x1ADU, &Val)) {
    Caps->MsrTurboRatioLimitValid = TRUE;
    Caps->MsrTurboRatioLimit      = Val;
    Tel->MaxTurbo1CRatio          = (UINT32)(Val & 0xFFU);
  }
  if (SafeReadMsr64 (0x1AEU, &Val)) {
    Tel->MsrTurboRatioLimit1Valid = TRUE;
    Tel->MsrTurboRatioLimit1      = Val;
  }
  if (SafeReadMsr64 (0x1AFU, &Val)) {
    Tel->MsrTurboRatioLimit2Valid = TRUE;
    Tel->MsrTurboRatioLimit2      = Val;
  }
  if (SafeReadMsr64 (0x1A2U, &Val)) {
    Tel->MsrTempTargetValid = TRUE;
    Tel->TjMaxC             = (UINT32)((Val >> 16) & 0xFFU);
  }
  if (HasDts && Tel->MsrTempTargetValid && SafeReadMsr64 (0x19CU, &Val)) {
    if ((Val & BIT31) != 0) {
      UINT32  Delta = (UINT32)((Val >> 16) & 0x7FU);
      Tel->CoreTempValid = TRUE;
      Tel->CoreTempC     = (Tel->TjMaxC > Delta) ? (Tel->TjMaxC - Delta) : 0;
    }
  }
  if (HasPtm && Tel->MsrTempTargetValid && SafeReadMsr64 (0x1B1U, &Val)) {
    if ((Val & BIT31) != 0) {
      UINT32  Delta = (UINT32)((Val >> 16) & 0x7FU);
      Tel->PkgTempValid = TRUE;
      Tel->PkgTempC     = (Tel->TjMaxC > Delta) ? (Tel->TjMaxC - Delta) : 0;
    }
  }
  Tel->RaplPowerUnitShift = 3;
  if (SafeReadMsr64 (0x606U, &Val)) {
    Tel->RaplPowerUnitShift = (UINT32)(Val & 0x0FU);
  }
  if (SafeReadMsr64 (0x610U, &Val)) {
    UINT32  Div = (Tel->RaplPowerUnitShift < 16) ? (1U << Tel->RaplPowerUnitShift) : 8U;
    Caps->MsrPkgPowerLimitValid = TRUE;
    Caps->MsrPkgPowerLimit      = Val;
    Tel->RaplPl1Watts           = (UINT32)((Val & 0x7FFFU) / Div);
    Tel->RaplPl2Watts           = (UINT32)(((Val >> 32) & 0x7FFFU) / Div);
    Tel->RaplLocked             = (BOOLEAN)((Val & BIT63) != 0);
  }
  if (SafeReadMsr64 (0x620U, &Val)) {
    Caps->MsrUncoreRatioLimitValid = TRUE;
    Caps->MsrUncoreRatioLimit      = Val;
    Tel->UncoreMaxRatio            = (UINT32)(Val & 0x7FU);
    Tel->UncoreMinRatio            = (UINT32)((Val >> 8) & 0x7FU);
  }
}

STATIC
VOID
QueryLivePwsEc (
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  VOID               *Proto   = NULL;
  UINTN              *Vtable;
  PWS_EC_GET_U8_FN   GetHealth;
  PWS_EC_GET_U16_FN  GetNominal;
  PWS_EC_GET_U16_FN  GetReading;
  PWS_EC_GET_U16_FN  GetAlt;
  UINTN              Idx;

  Tel->DellEcIoPresent   = (BOOLEAN)!EFI_ERROR (gBS->LocateProtocol (&gDellEcIoProtocolGuid, NULL, &Proto));
  Tel->AdvSysMgmtPresent = (BOOLEAN)!EFI_ERROR (gBS->LocateProtocol (&gDellAdvSysMgmtConfigGuid, NULL, &Proto));

  Proto = NULL;
  if (EFI_ERROR (gBS->LocateProtocol (&gDellPwsEcProtocolGuid, NULL, &Proto)) || Proto == NULL) {
    Tel->PwsEcPresent = FALSE;
    return;
  }

  Tel->PwsEcPresent = TRUE;
  Vtable            = (UINTN *)Proto;
  GetHealth         = (PWS_EC_GET_U8_FN)Vtable[0x98 / sizeof (UINTN)];
  GetNominal        = (PWS_EC_GET_U16_FN)Vtable[0xA0 / sizeof (UINTN)];
  GetReading        = (PWS_EC_GET_U16_FN)Vtable[0xA8 / sizeof (UINTN)];
  GetAlt            = (PWS_EC_GET_U16_FN)Vtable[0xD0 / sizeof (UINTN)];

  if (GetReading == NULL) {
    return;
  }

  // Read-only EC 0xC9 Temperature queries (PwsEc Cat=2 -> wire EcCategory=3).
  for (Idx = 0; Idx < T5810_EC_TEMP_COUNT; Idx++) {
    UINT16  Raw    = 0;
    UINT8   Health = 6;
    if (GetHealth != NULL) {
      (VOID)GetHealth (2, Tel->Temps[Idx].EcIndex, &Health);
    }
    Tel->Temps[Idx].HealthStatus = Health;
    if (!EFI_ERROR (GetReading (2, Tel->Temps[Idx].EcIndex, &Raw)) &&
        Raw != 0U && Raw != 0x7FFFU && Raw != 0xFFFFU && Health != 6U)
    {
      Tel->Temps[Idx].Valid       = TRUE;
      Tel->Temps[Idx].RawReading  = Raw;
      Tel->Temps[Idx].IsSynthetic = FALSE;
      // Preserve 0.1 C if raw > 150 (SMBIOS Type 28 0.1 C scale), else scale whole deg C -> 0.1 C.
      Tel->Temps[Idx].TempDeciC   = (Raw > 150U) ? (INT32)Raw : ((INT32)Raw * 10);
    }
  }

  // Read-only EC 0xC9 Fan queries (PwsEc Cat=3 -> wire EcCategory=4, non-contiguous indices).
  for (Idx = 0; Idx < T5810_EC_FAN_COUNT; Idx++) {
    UINT16  Rpm    = 0;
    UINT16  Nom    = 0;
    UINT8   Health = 6;
    if (GetHealth != NULL) {
      (VOID)GetHealth (3, Tel->Fans[Idx].EcIndex, &Health);
    }
    Tel->Fans[Idx].HealthStatus = Health;
    if (GetNominal != NULL && !EFI_ERROR (GetNominal (3, Tel->Fans[Idx].EcIndex, &Nom)) && Nom != 0x7FFFU) {
      Tel->Fans[Idx].NominalRpm = Nom;
    }
    if (!EFI_ERROR (GetReading (3, Tel->Fans[Idx].EcIndex, &Rpm)) && Rpm != 0 && Rpm != 0x7FFFU && Rpm != 0xFFFFU) {
      Tel->Fans[Idx].Valid       = TRUE;
      Tel->Fans[Idx].LiveRpm     = Rpm;
      Tel->Fans[Idx].IsSynthetic = FALSE;
    } else if (GetAlt != NULL && !EFI_ERROR (GetAlt (3, Tel->Fans[Idx].EcIndex, &Rpm)) && Rpm != 0 && Rpm != 0x7FFFU) {
      Tel->Fans[Idx].Valid       = TRUE;
      Tel->Fans[Idx].LiveRpm     = Rpm;
      Tel->Fans[Idx].IsSynthetic = FALSE;
    }
  }
}

#if T5810_OVMF_MOCK_BUILD == 1
STATIC
VOID
ApplyOvmfMockFixture (
  IN OUT T5810_HW_CAPS        *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  STATIC CONST INT32   MockTemps[T5810_EC_TEMP_COUNT] = { 435, 250, 340, 355, 310, 320, 305, 480, 415 };
  STATIC CONST UINT16  MockFans[T5810_EC_FAN_COUNT]   = { 1420, 1180, 1160, 1340, 1050 };
  STATIC CONST UINT16  MockNom[T5810_EC_FAN_COUNT]    = { 1500, 1200, 1200, 1400, 1100 };
  UINTN                Idx;

  Tel->TelemetryIsMock = TRUE;
  CopyAsciiSafe (Tel->BiosVendor, sizeof (Tel->BiosVendor), "Dell Inc. (OVMF Mock)");
  CopyAsciiSafe (Tel->BiosVersion, sizeof (Tel->BiosVersion), "A34");
  CopyAsciiSafe (Tel->ProductName, sizeof (Tel->ProductName), "Precision Tower 5810");

  Caps->IsXeonSku                = TRUE;
  Caps->LiveHardwareValidated    = FALSE;
  // Only the disposable unlocked virtual fixture exercises MRC edits.
  // No recovery capability is asserted on the actual board.
  Caps->PreDxeRecoveryVerified = (BOOLEAN)(T5810_OVMF_MOCK_BUILD && T5810_TEST_PROFILE == 3);
  Caps->MsrFlexRatioValid        = TRUE;
  Caps->MsrPlatformInfoValid     = TRUE;
  Caps->MsrTurboRatioLimitValid  = TRUE;
  Caps->MsrPkgPowerLimitValid    = TRUE;
  Caps->MsrUncoreRatioLimitValid = TRUE;

#if T5810_TEST_PROFILE == 1
  // Locked Broadwell-EP v4: Xeon E5-2680 v4 (14C, locked, ECC, ReBAR GPU)
  CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), "Intel(R) Xeon(R) CPU E5-2680 v4 @ 2.40GHz");
  Caps->CpuSignature        = T5810_CPUID_BROADWELL_EP_V4;
  Caps->PackageCores        = 14;
  Caps->MsrFlexRatio        = BIT20; // OC_LOCK=1, OC_BINS=0
  Caps->MsrPlatformInfo     = (24ULL << 8) | (12ULL << 40);
  Caps->MsrTurboRatioLimit  = 0x1D1D1D1E1F202121ULL;
  Caps->MsrPkgPowerLimit    = (120ULL << 3) | BIT15 | ((144ULL << 3) << 32) | BIT47;
  Caps->MsrUncoreRatioLimit = (12ULL << 8) | 27ULL;
  Caps->EccCapable          = TRUE;
  Caps->EccActive           = TRUE;
  Caps->ImcMcmtr            = BIT2 | BIT14;
  Caps->Xmp20Detected       = FALSE;
  Caps->ReBarDeviceDetected = TRUE;
  Caps->ReBarCapBits        = 0x0003F000U; // Up to 16 GiB
  Caps->Mem64ApertureActive = TRUE;
  Tel->CurCoreRatio         = 29;
  Tel->MaxNonTurboRatio     = 24;
  Tel->MaxTurbo1CRatio      = 33;
  Tel->UncoreMinRatio       = 12;
  Tel->UncoreMaxRatio       = 27;
  Tel->CoreVidMv            = 985;
  Tel->TjMaxC               = 86;
  Tel->CoreTempC            = 42;
  Tel->PkgTempC             = 44;
  Tel->RaplPl1Watts         = 120;
  Tel->RaplPl2Watts         = 144;
  Tel->MicrocodeRevValid    = TRUE;
  Tel->MicrocodeRev         = 0x0B000038U;
#elif T5810_TEST_PROFILE == 2
  // Locked Haswell-EP v3: Xeon E5-2697 v3 (14C, conditional v3 TBU, ECC, no ReBAR GPU)
  CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), "Intel(R) Xeon(R) CPU E5-2697 v3 @ 2.60GHz");
  Caps->CpuSignature        = T5810_CPUID_HASWELL_EP_V3;
  Caps->PackageCores        = 14;
  Caps->MsrFlexRatio        = BIT20; // OC_LOCK=1, OC_BINS=0
  Caps->MsrPlatformInfo     = (26ULL << 8) | (12ULL << 40);
  Caps->MsrTurboRatioLimit  = 0x1F1F202122232424ULL;
  Caps->MsrPkgPowerLimit    = (145ULL << 3) | BIT15 | ((174ULL << 3) << 32) | BIT47;
  Caps->MsrUncoreRatioLimit = (12ULL << 8) | 30ULL;
  Caps->EccCapable          = TRUE;
  Caps->EccActive           = TRUE;
  Caps->ImcMcmtr            = BIT2 | BIT14;
  Caps->Xmp20Detected       = FALSE;
  Caps->ReBarDeviceDetected = FALSE;
  Caps->ReBarCapBits        = 0;
  Caps->Mem64ApertureActive = FALSE;
  Tel->CurCoreRatio         = 31;
  Tel->MaxNonTurboRatio     = 26;
  Tel->MaxTurbo1CRatio      = 36;
  Tel->UncoreMinRatio       = 12;
  Tel->UncoreMaxRatio       = 30;
  Tel->CoreVidMv            = 1042;
  Tel->TjMaxC               = 91;
  Tel->CoreTempC            = 46;
  Tel->PkgTempC             = 48;
  Tel->RaplPl1Watts         = 145;
  Tel->RaplPl2Watts         = 174;
  Tel->MicrocodeRevValid    = TRUE;
  Tel->MicrocodeRev         = 0x00000043U;
#else
#if T5810_TEST_PROFILE == 4
  // Synthetic ratio bytes for UI tests only. No guarded physical table yet.
  CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), "Intel(R) Xeon(R) CPU E5-1650 v3 @ 3.50GHz");
  Caps->PackageCores        = 6;
  Caps->MsrPlatformInfo     = (35ULL << 8) | (12ULL << 40) | BIT28 | BIT29;
  Caps->MsrTurboRatioLimit  = 0x0000242425252626ULL;
  Tel->CurCoreRatio         = 36;
#else
  CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), "Intel(R) Xeon(R) CPU E5-1680 v3 @ 3.20GHz");
  Caps->PackageCores        = 8;
  Caps->MsrPlatformInfo     = (32ULL << 8) | (12ULL << 40) | BIT28 | BIT29;
  Caps->MsrTurboRatioLimit  = 0x2626262626272828ULL;
  Tel->CurCoreRatio         = 38;
#endif
  Caps->CpuSignature        = T5810_CPUID_HASWELL_EP_V3;
  Caps->MsrFlexRatio        = (7ULL << 17);
  Caps->MsrPkgPowerLimit    = (140ULL << 3) | BIT15 | ((168ULL << 3) << 32) | BIT47;
  Caps->MsrUncoreRatioLimit = (12ULL << 8) | 32ULL;
  Caps->EccCapable          = TRUE;
  Caps->EccActive           = TRUE;
  Caps->ImcMcmtr            = BIT2 | BIT14;
  Caps->Xmp20Detected       = TRUE;
  Caps->ReBarDeviceDetected = TRUE;
  Caps->ReBarCapBits        = 0x0003F000U; // Up to 16 GiB
  Caps->Mem64ApertureActive = TRUE;
  Tel->MaxNonTurboRatio     = (UINT8)(Caps->MsrPlatformInfo >> 8);
  Tel->MaxTurbo1CRatio      = (UINT8)Caps->MsrTurboRatioLimit;
  Tel->UncoreMinRatio       = 12;
  Tel->UncoreMaxRatio       = 32;
  Tel->CoreVidMv            = 1125;
  Tel->TjMaxC               = 95;
  Tel->CoreTempC            = 45;
  Tel->PkgTempC             = 47;
  Tel->RaplPl1Watts         = 140;
  Tel->RaplPl2Watts         = 168;
  Tel->MicrocodeRevValid    = TRUE;
  Tel->MicrocodeRev         = 0x00000043U;
#endif

  Tel->MsrPerfStatusValid = TRUE;
  Tel->MsrOcMailboxValid  = TRUE;
  Tel->MsrOcMailbox       = 0x0000000000000000ULL;
  Tel->MsrTempTargetValid = TRUE;
  Tel->CoreTempValid      = TRUE;
  Tel->PkgTempValid       = TRUE;
  Tel->RaplPowerUnitShift = 3;
  Tel->RaplLocked         = FALSE;

  // Populate synthetic EC 9-temp / 5-fan channels for visual verification in OVMF.
  for (Idx = 0; Idx < T5810_EC_TEMP_COUNT; Idx++) {
    Tel->Temps[Idx].Valid        = TRUE;
    Tel->Temps[Idx].TempDeciC    = MockTemps[Idx] + ((T5810_TEST_PROFILE == 3 && Idx == 0) ? 25 : 0);
    Tel->Temps[Idx].RawReading   = (UINT16)Tel->Temps[Idx].TempDeciC;
    Tel->Temps[Idx].HealthStatus = 3; // OK
    Tel->Temps[Idx].IsSynthetic  = TRUE;
  }
  for (Idx = 0; Idx < T5810_EC_FAN_COUNT; Idx++) {
    Tel->Fans[Idx].Valid        = TRUE;
    Tel->Fans[Idx].LiveRpm      = (UINT16)(MockFans[Idx] + (T5810_TEST_PROFILE * 30));
    Tel->Fans[Idx].NominalRpm   = MockNom[Idx];
    Tel->Fans[Idx].HealthStatus = 3; // OK
    Tel->Fans[Idx].IsSynthetic  = TRUE;
  }

  // Synthetic 4x16 GiB ECC DDR4 DIMMs for Dashboard Memory card.
  Tel->DimmCount   = 4;
  Tel->TotalMemMiB = 65536;
  for (Idx = 0; Idx < 4; Idx++) {
    AsciiSPrint (Tel->Dimms[Idx].Locator, sizeof (Tel->Dimms[Idx].Locator), "DIMM%u (Ch %c)", (UINT32)(Idx + 1), (CHAR8)('A' + Idx));
    Tel->Dimms[Idx].SizeMiB    = 16384;
    Tel->Dimms[Idx].SpeedMHz   = (T5810_TEST_PROFILE == 1) ? 2400 : 2133;
    Tel->Dimms[Idx].TotalWidth = 72;
    Tel->Dimms[Idx].DataWidth  = 64;
  }

  // Prepend synthetic T5810 workstation GPU (with or without ReBAR) + NVMe SSD in PCIe table.
  if (Tel->PciCount + 2 <= T5810_MAX_PCI_DEVS) {
    CopyMem (&Tel->PciDevs[2], &Tel->PciDevs[0], Tel->PciCount * sizeof (T5810_PCI_DEV_INFO));
    ZeroMem (&Tel->PciDevs[0], 2 * sizeof (T5810_PCI_DEV_INFO));

    Tel->PciDevs[0].Bus       = 0x03;
    Tel->PciDevs[0].Dev       = 0x00;
    Tel->PciDevs[0].Fn        = 0x00;
    Tel->PciDevs[0].VendorId  = 0x10DE;
    Tel->PciDevs[0].DeviceId  = (T5810_TEST_PROFILE == 2) ? 0x1B80 : 0x2206;
    Tel->PciDevs[0].ClassCode = 0x030000;
    Tel->PciDevs[0].LinkWidth = 16;
    Tel->PciDevs[0].LinkSpeed = 3;
    Tel->PciDevs[0].HasReBar  = Caps->ReBarDeviceDetected;
    Tel->PciDevs[0].ReBarCaps = Caps->ReBarCapBits;
    Tel->PciDevs[0].ReBarCtrl = Caps->ReBarDeviceDetected ? 0x00000D00U : 0;
    Tel->PciDevs[0].HasSriov  = FALSE;
    CopyAsciiSafe (
      Tel->PciDevs[0].Label,
      sizeof (Tel->PciDevs[0].Label),
      Caps->ReBarDeviceDetected ? "Slot2 GPU (ReBAR 16G)" : "Slot2 GPU (Legacy)"
      );

    Tel->PciDevs[1].Bus       = 0x04;
    Tel->PciDevs[1].Dev       = 0x00;
    Tel->PciDevs[1].Fn        = 0x00;
    Tel->PciDevs[1].VendorId  = 0x8086;
    Tel->PciDevs[1].DeviceId  = 0x1572;
    Tel->PciDevs[1].ClassCode = 0x020000;
    Tel->PciDevs[1].LinkWidth = 8;
    Tel->PciDevs[1].LinkSpeed = 3;
    Tel->PciDevs[1].HasReBar  = FALSE;
    Tel->PciDevs[1].HasSriov  = TRUE;
    CopyAsciiSafe (Tel->PciDevs[1].Label, sizeof (Tel->PciDevs[1].Label), "Slot4 10GbE (SR-IOV)");

    Tel->PciCount += 2;
  }
}
#endif

VOID
TelemetryEnumerateHii (
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  EFI_HII_DATABASE_PROTOCOL   *HiiDb  = NULL;
  EFI_HII_STRING_PROTOCOL     *HiiStr = NULL;
  EFI_HII_HANDLE              *Handles = NULL;
  UINTN                       HandleBufSize = 0;
  UINTN                       HandleCount;
  UINTN                       Idx;
  EFI_STATUS                  Status;

  Tel->HiiCount = 0;
  Status        = gBS->LocateProtocol (&gEfiHiiDatabaseProtocolGuid, NULL, (VOID **)&HiiDb);
  if (EFI_ERROR (Status) || HiiDb == NULL) {
    return;
  }
  (VOID)gBS->LocateProtocol (&gEfiHiiStringProtocolGuid, NULL, (VOID **)&HiiStr);

  Status = HiiDb->ListPackageLists (HiiDb, EFI_HII_PACKAGE_TYPE_ALL, NULL, &HandleBufSize, NULL);
  if (Status != EFI_BUFFER_TOO_SMALL || HandleBufSize == 0) {
    return;
  }
  Handles = AllocateZeroPool (HandleBufSize);
  if (Handles == NULL) {
    return;
  }
  Status = HiiDb->ListPackageLists (HiiDb, EFI_HII_PACKAGE_TYPE_ALL, NULL, &HandleBufSize, Handles);
  if (EFI_ERROR (Status)) {
    FreePool (Handles);
    return;
  }

  HandleCount = HandleBufSize / sizeof (EFI_HII_HANDLE);
  for (Idx = 0; Idx < HandleCount && Tel->HiiCount < T5810_MAX_HII_FORMS; Idx++) {
    UINTN                        ExpSize = 0;
    EFI_HII_PACKAGE_LIST_HEADER  *PkgList = NULL;
    T5810_HII_FORMSET_INFO       *Out;
    UINT8                        *Cur;
    UINT8                        *End;
    EFI_STRING_ID                TitleId = 0;

    Status = HiiDb->ExportPackageLists (HiiDb, Handles[Idx], &ExpSize, NULL);
    if (Status != EFI_BUFFER_TOO_SMALL || ExpSize < sizeof (EFI_HII_PACKAGE_LIST_HEADER) || ExpSize > (2U << 20)) {
      continue;
    }
    PkgList = AllocatePool (ExpSize);
    if (PkgList == NULL) {
      continue;
    }
    Status = HiiDb->ExportPackageLists (HiiDb, Handles[Idx], &ExpSize, PkgList);
    if (EFI_ERROR (Status)) {
      FreePool (PkgList);
      continue;
    }

    Out = &Tel->HiiForms[Tel->HiiCount];
    ZeroMem (Out, sizeof (*Out));
    CopyMem (&Out->FormSetGuid, &PkgList->PackageListGuid, sizeof (EFI_GUID));
    Out->ByteSize = PkgList->PackageLength;

    Cur = (UINT8 *)(PkgList + 1);
    End = (UINT8 *)PkgList + PkgList->PackageLength;
    while (Cur + sizeof (EFI_HII_PACKAGE_HEADER) <= End) {
      EFI_HII_PACKAGE_HEADER  *PkgHdr = (EFI_HII_PACKAGE_HEADER *)Cur;
      if (PkgHdr->Type == EFI_HII_PACKAGE_END || PkgHdr->Length < sizeof (EFI_HII_PACKAGE_HEADER)) {
        break;
      }
      Out->PackageCount++;
      if (PkgHdr->Type == EFI_HII_PACKAGE_FORMS) {
        UINT8  *Ifr = Cur + sizeof (EFI_HII_PACKAGE_HEADER);
        UINT8  *IfrEnd = Cur + PkgHdr->Length;
        Out->HasForms = TRUE;
        if (IfrEnd > End) {
          IfrEnd = End;
        }
        // EFI_IFR_FORM_SET (opcode 0x0E): Header(2) + Guid(16) + FormSetTitle(2)
        if (Ifr + 20 <= IfrEnd && Ifr[0] == 0x0E) {
          CopyMem (&Out->FormSetGuid, Ifr + 2, sizeof (EFI_GUID));
          TitleId = ReadUnaligned16 ((UINT16 *)(Ifr + 18));
        }
      }
      Cur += PkgHdr->Length;
    }

    if (TitleId != 0 && HiiStr != NULL) {
      CHAR16  UniBuf[64];
      UINTN   UniSize = sizeof (UniBuf);
      ZeroMem (UniBuf, sizeof (UniBuf));
      if (!EFI_ERROR (HiiStr->GetString (HiiStr, "en-US", Handles[Idx], TitleId, UniBuf, &UniSize, NULL)) ||
          !EFI_ERROR (HiiStr->GetString (HiiStr, "eng", Handles[Idx], TitleId, UniBuf, &UniSize, NULL)))
      {
        UINTN  C;
        for (C = 0; C < 47 && UniBuf[C] != 0; C++) {
          Out->Title[C] = (UniBuf[C] >= 0x20 && UniBuf[C] <= 0x7E) ? (CHAR8)UniBuf[C] : '?';
        }
        Out->Title[C] = '\0';
      }
    }
    if (Out->Title[0] == '\0') {
      CopyAsciiSafe (Out->Title, sizeof (Out->Title), Out->HasForms ? "(FormSet - No EN Title)" : "(HII Resource Package)");
    }

    Tel->HiiCount++;
    FreePool (PkgList);
  }

  FreePool (Handles);
}

VOID
TelemetryInitAndProbe (
  OUT T5810_HW_CAPS        *Caps,
  OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  UINT32  MaxLeaf = 0;
  UINT32  RegA = 0, RegB = 0, RegC = 0, RegD = 0;
  UINT32  Core = 0, Logical = 0;
  UINT32  I;

  ZeroMem (Caps, sizeof (*Caps));
  ZeroMem (Tel, sizeof (*Tel));
  InitT5810SensorTemplates (Tel);

  InstallGpHandler ();
  Tel->GpHandlerActive = gGpHandlerInstalled;

  Caps->IsQemuTcgTestVm = DetectQemuTcg (&Caps->IsVirtualized);

  // CPUID brand, signature, core topology.
  AsmCpuid (0, &MaxLeaf, &RegB, &RegC, &RegD);
  AsmCpuid (1, &Caps->CpuSignature, &RegB, &RegC, &RegD);
  AsmCpuid (0x80000000U, &RegA, NULL, NULL, NULL);
  if (RegA >= 0x80000004U) {
    CHAR8  RawBrand[49];
    ZeroMem (RawBrand, sizeof (RawBrand));
    for (I = 0; I < 3; I++) {
      UINT32  W[4];
      AsmCpuid (0x80000002U + I, &W[0], &W[1], &W[2], &W[3]);
      CopyMem (RawBrand + I * 16, W, 16);
    }
    CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), RawBrand);
  } else {
    CopyAsciiSafe (Tel->CpuBrand, sizeof (Tel->CpuBrand), "Unknown x86_64 Processor");
  }
  if (MaxLeaf >= 11) {
    AsmCpuidEx (11, 0, NULL, &Core, NULL, NULL);
    AsmCpuidEx (11, 1, NULL, &Logical, NULL, NULL);
    Caps->PackageCores = (Core != 0) ? (UINT8)(Logical / Core) : 1;
  } else {
    Caps->PackageCores = 1;
  }
  Caps->IsXeonSku = (BOOLEAN)(AsciiStrStr (Tel->CpuBrand, "Xeon") != NULL);

  ProbeSmbios (Caps, Tel);
  ProbePciAndUncore (Caps, Tel);
  ProbeNativeMsrs (Caps, Tel);
  QueryLivePwsEc (Tel);
  TelemetryEnumerateHii (Tel);

#if T5810_OVMF_MOCK_BUILD == 1
  if (Caps->IsQemuTcgTestVm) {
    ApplyOvmfMockFixture (Caps, Tel);
  }
#endif
}

VOID
TelemetryRefreshLive (
  IN     CONST T5810_HW_CAPS  *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  )
{
  if (Caps == NULL || Tel == NULL) {
    return;
  }
  if (Caps->IsNativeDellT5810A34 && !Caps->IsVirtualized) {
    T5810_HW_CAPS  TmpCaps;
    CopyMem (&TmpCaps, Caps, sizeof (TmpCaps));
    ProbeNativeMsrs (&TmpCaps, Tel);
    QueryLivePwsEc (Tel);
  }
}

VOID
TelemetrySeedMockNvramIfNeeded (
  IN CONST T5810_HW_CAPS  *Caps
  )
{
#if T5810_OVMF_MOCK_BUILD == 1
  STATIC UINT8  IntelBuf[T5810_INTEL_SETUP_SIZE];
  STATIC UINT8  SetupBuf[T5810_SETUP_SIZE];
  UINT32        Attr = EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
  UINTN         Size;
  EFI_STATUS    Status;

  if (Caps == NULL || !T5810CanWriteNvram (Caps, NULL)) {
    return;
  }

  // Only seed IntelSetup if absent from OVMF guest pflash (preserves edits across reboots!).
  Size   = 0;
  Status = gRT->GetVariable (T5810_INTEL_SETUP_NAME, &gT5810SetupVarStoreGuid, NULL, &Size, NULL);
  if (Status == EFI_NOT_FOUND) {
    UINT16  Pl1, Pl2, Cb2;
    ZeroMem (IntelBuf, sizeof (IntelBuf));
    IntelBuf[T5810GetFieldDesc (T5810_FID_TURBO_MODE)->Offset]             = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_UFS)->Offset]                    = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_CPU_C3_REPORT)->Offset]          = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_CPU_C6_REPORT)->Offset]          = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_ENERGY_EFFICIENT_TURBO)->Offset] = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_ECC_SUPPORT)->Offset]            = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_PCI_64BIT_ALLOC)->Offset] = (T5810_TEST_PROFILE == 3) ? 0 : 1;
    if (T5810_TEST_PROFILE == 3) {
      IntelBuf[T5810GetFieldDesc (T5810_FID_MMIOH_BASE)->Offset] = 5;
      IntelBuf[T5810GetFieldDesc (T5810_FID_MMIOH_SIZE)->Offset] = 1;
    }
    IntelBuf[T5810GetFieldDesc (T5810_FID_TURBO_PWR_LIMIT_LOCK)->Offset]   = 0;
    IntelBuf[T5810GetFieldDesc (T5810_FID_OC_LOCK)->Offset]                = (T5810_TEST_PROFILE == 3 || T5810_TEST_PROFILE == 4) ? 1 : 0;
    IntelBuf[T5810GetFieldDesc (T5810_FID_OC_FEATURE)->Offset]             = (T5810_TEST_PROFILE == 3) ? 1 : 0;
    IntelBuf[T5810GetFieldDesc (T5810_FID_CORE_MAX_OC_RATIO)->Offset]      = (T5810_TEST_PROFILE == 3) ? 40 : 0;
    IntelBuf[T5810GetFieldDesc (T5810_FID_CLR_MAX_OC_RATIO)->Offset]       = (T5810_TEST_PROFILE == 3) ? 32 : 27;
    IntelBuf[T5810GetFieldDesc (T5810_FID_CLR_MIN_RATIO)->Offset]          = 12;
    IntelBuf[T5810GetFieldDesc (T5810_FID_PL1_OVERRIDE)->Offset]           = 1;
    IntelBuf[T5810GetFieldDesc (T5810_FID_PL2_ENABLE)->Offset]             = 1;

    Pl1 = (T5810_TEST_PROFILE == 1) ? 120 : ((T5810_TEST_PROFILE == 2) ? 145 : 140);
    Pl2 = (T5810_TEST_PROFILE == 1) ? 144 : ((T5810_TEST_PROFILE == 2) ? 174 : 168);
    Cb2 = 1664; // 208.0 A (1/8 A steps)
    CopyMem (IntelBuf + T5810GetFieldDesc (T5810_FID_PL1_WATTS)->Offset, &Pl1, 2);
    CopyMem (IntelBuf + T5810GetFieldDesc (T5810_FID_PL2_WATTS)->Offset, &Pl2, 2);
    CopyMem (IntelBuf + T5810GetFieldDesc (T5810_FID_CURRENT_LIMITATION)->Offset, &Cb2, 2);

    (VOID)gRT->SetVariable (T5810_INTEL_SETUP_NAME, &gT5810SetupVarStoreGuid, Attr, sizeof (IntelBuf), IntelBuf);
  }

  // Only seed Setup if absent from OVMF guest pflash.
  Size   = 0;
  Status = gRT->GetVariable (T5810_SETUP_NAME, &gT5810SetupVarStoreGuid, NULL, &Size, NULL);
  if (Status == EFI_NOT_FOUND) {
    ZeroMem (SetupBuf, sizeof (SetupBuf));
    SetupBuf[0x002A] = (T5810_TEST_PROFILE >= 2) ? 0 : 1; // Above 4G Decoding
    SetupBuf[0x0070] = (T5810_TEST_PROFILE == 2) ? 0 : 1; // Read-only SetupPrep UI gate (0x2AD)
    SetupBuf[0xDB] = 1;  // UEFI boot, CSM and legacy ROMs off
    SetupBuf[0x5F] = 3;
    SetupBuf[0x5E] = 4;
    SetupBuf[0x1B3] = 1;
    SetupBuf[0x177] = SetupBuf[0x178] = SetupBuf[0x282] = 1;
    SetupBuf[0x208] = SetupBuf[0x209] = SetupBuf[0x20A] = SetupBuf[0x20B] = 1;
    SetupBuf[0x002B] = 1;                                 // SR-IOV
    (VOID)gRT->SetVariable (T5810_SETUP_NAME, &gT5810SetupVarStoreGuid, Attr, sizeof (SetupBuf), SetupBuf);
  }

  // Only seed T5810ModConfig if absent (so watchdog counters & profile saves persist across boots).
  Size   = 0;
  Status = gRT->GetVariable (T5810_MOD_CONFIG_NAME, &gT5810ModConfigGuid, NULL, &Size, NULL);
  if (Status == EFI_NOT_FOUND) {
    T5810_MOD_CONFIG  Cfg;
    T5810_OC_PROFILE  P0;
    T5810_OC_PROFILE  P1;

    T5810ModConfigInitDefaults (&Cfg);
    ZeroMem (&P0, sizeof (P0));
    CopyAsciiSafe (P0.Name, sizeof (P0.Name), "Workstation ReBAR");
    P0.Valid               = 1;
    P0.ReBarEnabled        = Caps->ReBarDeviceDetected ? 1 : 0;
    P0.ReBarTargetSizeCode = Caps->ReBarDeviceDetected ? 14 : 0; // 16 GiB
    P0.Pl1Watts            = 160;
    P0.Pl2Watts            = 200;
    P0.CurrentLimitRaw     = 0x0680U; // 208.0 A
    (VOID)T5810ModConfigSaveProfile (&Cfg, 0, &P0, Caps, NULL);

    ZeroMem (&P1, sizeof (P1));
    if (T5810ClassifyCpu (Caps) == T5810_CPU_UNLOCKED_V3 && Caps->PackageCores == 8) {
      CopyAsciiSafe (P1.Name, sizeof (P1.Name), "E5-1680v3 4.0GHz OC");
      P1.Valid               = 1;
      P1.ReBarEnabled        = 1;
      P1.ReBarTargetSizeCode = 14;
      P1.CoreOffsetMv        = -35;
      P1.ClrOffsetMv         = -20;
      P1.Pl1Watts            = 185;
      P1.Pl2Watts            = 225;
      P1.CurrentLimitRaw     = 0x0700U; // 224.0 A
      P1.CoreMaxOcRatio      = 40;
      P1.ClrMaxOcRatio       = 34;
      P1.ClrMinRatio         = 14;
      (VOID)T5810ModConfigSaveProfile (&Cfg, 1, &P1, Caps, NULL);
    } else if (T5810ClassifyCpu (Caps) == T5810_CPU_LOCKED_V3) {
      CopyAsciiSafe (P1.Name, sizeof (P1.Name), "Haswell-EP v3 TBU");
      P1.Valid           = 1;
      P1.TbuV3Enabled    = 0;
      P1.CoreOffsetMv    = -50;
      P1.Pl1Watts        = 165;
      P1.Pl2Watts        = 205;
      P1.CurrentLimitRaw = 0x0680U;
      (VOID)T5810ModConfigSaveProfile (&Cfg, 1, &P1, Caps, NULL);
    } else if (T5810ClassifyCpu (Caps) == T5810_CPU_LOCKED_V4) {
      CopyAsciiSafe (P1.Name, sizeof (P1.Name), "Quiet 135W Eco");
      P1.Valid           = 1;
      P1.ReBarEnabled    = 1;
      P1.ReBarTargetSizeCode = 14;
      P1.Pl1Watts        = 135;
      P1.Pl2Watts        = 160;
      P1.CurrentLimitRaw = 0x0600U;
      (VOID)T5810ModConfigSaveProfile (&Cfg, 1, &P1, Caps, NULL);
    }

    (VOID)T5810ModConfigSave (&Cfg, Caps, NULL);
  }
#else
  (VOID)Caps;
#endif
}
