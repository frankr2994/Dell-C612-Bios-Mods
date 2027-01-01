/** @file
  Hardware capability detection, private-IDT #GP-safe MSR access, dynamic PCU
  RAPL MMIO resolution, compile+runtime hardware safety gate, and OVMF mock MSR
  shadow model for T5810ModInitDxe.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <T5810DxeInternal.h>

#if T5810_ALLOW_REAL_HW_APPLY
#include <Protocol/Smbios.h>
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
BOOLEAN
NativeBoard (VOID)
{
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_TABLE_HEADER *Hdr;
  EFI_SMBIOS_HANDLE Handle = 0xFFFE;
  BOOLEAN Board = FALSE;
  BOOLEAN Bios = FALSE;
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    return FALSE;
  }
  while (!EFI_ERROR (Sm->GetNext (Sm, &Handle, NULL, &Hdr, NULL))) {
    UINT8 *B = (UINT8 *)Hdr;
    if (Hdr->Length < 8) {
      continue;
    }
    if (Hdr->Type == 0) {
      Bios = (BOOLEAN)(AsciiStrCmp (SmbiosStr (Hdr, B[5]), "A34") == 0);
    } else if (Hdr->Type == 1) {
      CHAR8 *Product = SmbiosStr (Hdr, B[5]);
      Board = (BOOLEAN)(AsciiStrStr (SmbiosStr (Hdr, B[4]), "Dell") != NULL &&
        (AsciiStrCmp (Product, "Precision Tower 5810") == 0 || AsciiStrCmp (Product, "Precision T5810") == 0));
    }
  }
  return (BOOLEAN)(Board && Bios);
}
#endif

// ---------------------------------------------------------------------------
// Private Temporary-IDT #GP Guard (matches verified c612-p1v4 probe design)
// ---------------------------------------------------------------------------
#pragma pack(1)
typedef struct {
  UINT16  OffsetLow;
  UINT16  Selector;
  UINT8   Ist;
  UINT8   Attributes;
  UINT16  OffsetMiddle;
  UINT32  OffsetHigh;
  UINT32  Reserved;
} T5810_IDT_GATE;
#pragma pack()

STATIC_ASSERT (sizeof (T5810_IDT_GATE) == 16, "X64 IDT gate must be 16 bytes");
STATIC_ASSERT (
  sizeof (IA32_DESCRIPTOR) == 10 &&
  OFFSET_OF (IA32_DESCRIPTOR, Limit) == 0 &&
  OFFSET_OF (IA32_DESCRIPTOR, Base) == 2,
  "IA32_DESCRIPTOR must match 10-byte LIDT operand"
  );

// Static 4 KiB private IDT avoids stack pressure on firmware AP stacks.
// All callers (BSP and serialized StartupThisAP) execute strictly one CPU at a time.
STATIC T5810_IDT_GATE  mPrivateIdt[256];
UINTN                  gT5810OriginalGp = 0;
IA32_DESCRIPTOR        gT5810OriginalIdtr;

extern BOOLEAN EFIAPI T5810SafeReadMsrAsm (IN UINT32 Index, OUT UINT64 *Value);
extern BOOLEAN EFIAPI T5810SafeWriteMsrAsm (IN UINT32 Index, IN UINT64 Value);
extern VOID    EFIAPI T5810MsrGpHandler (VOID);

STATIC
VOID
InstallGpGate (
  OUT T5810_IDT_GATE  *Gate,
  IN  UINT16          Selector,
  IN  UINTN           Handler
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
BOOLEAN
ExecuteGuardedMsr (
  IN  BOOLEAN  IsWrite,
  IN  UINT32   MsrIndex,
  IN OUT UINT64 *Value
  )
{
  IA32_DESCRIPTOR  Original;
  IA32_DESCRIPTOR  Current;
  T5810_IDT_GATE   *Gate;
  UINTN            CopySize;
  UINT16           CurrentCs;
  UINT64           OrigOffset;
  BOOLEAN          CanChain;
  BOOLEAN          Interrupts;
  BOOLEAN          Ok;

  if (Value == NULL) {
    return FALSE;
  }

  Interrupts = SaveAndDisableInterrupts ();
  AsmReadIdtr (&Original);
  CurrentCs = AsmReadCs ();
  ZeroMem (mPrivateIdt, sizeof (mPrivateIdt));

  CopySize = 0;
  if (Original.Base != 0) {
    UINTN  OrigSize = (UINTN)Original.Limit + 1U;
    CopySize = MIN (OrigSize, sizeof (mPrivateIdt));
    CopyMem (mPrivateIdt, (CONST VOID *)(UINTN)Original.Base, CopySize);
  }

  Gate       = &mPrivateIdt[13];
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

  gT5810OriginalGp   = CanChain ? (UINTN)OrigOffset : 0U;
  gT5810OriginalIdtr = Original;
  InstallGpGate (Gate, CurrentCs, (UINTN)T5810MsrGpHandler);
  Current.Base  = (UINTN)mPrivateIdt;
  Current.Limit = (UINT16)(MAX (CopySize, 14U * sizeof (*Gate)) - 1U);
  AsmWriteIdtr (&Current);

  if (IsWrite) {
    Ok = T5810SafeWriteMsrAsm (MsrIndex, *Value);
  } else {
    UINT64  OutVal = 0;
    Ok = T5810SafeReadMsrAsm (MsrIndex, &OutVal);
    *Value = Ok ? OutVal : 0ULL;
  }

  AsmWriteIdtr (&Original);
  gT5810OriginalGp = 0;
  SetInterruptState (Interrupts);
  return Ok;
}

VOID
T5810ReleaseGpHandler (
  VOID
  )
{
  // Private temporary IDT is restored immediately after every single MSR op.
}

#if T5810_OVMF_MOCK_BUILD != 0
// Synthetic Haswell-EP / Broadwell-EP MSR & OC Mailbox state for OVMF mock builds.
STATIC BOOLEAN  mMockMsrInit         = FALSE;
STATIC UINT64   mMockMsr8B           = 0x0000003900000000ULL;
VOID ResetMockSignature (UINT32 Rev) { mMockMsr8B = (UINT64)Rev << 32; }
STATIC UINT64   mMockMsrCE           = 0x0000000030001A00ULL; // Base=26x, turbo ratio prog bit 28
STATIC UINT64   mMockMsr194          = 0x0000000000000000ULL;
STATIC UINT64   mMockMsr1AC          = 0x0000000000000000ULL;
STATIC UINT64   mMockMsr1AD          = 0x2020202022242628ULL;
STATIC UINT64   mMockMsr1AE          = 0x2020202020202020ULL;
STATIC UINT64   mMockMsr1AF          = 0x0000000000000000ULL;
STATIC UINT64   mMockMsr601          = 0x0010141400000460ULL; // VR_CURRENT_CONFIG: 140A (0x460), unlocked
STATIC UINT64   mMockMsr606          = 0x00000000000A0E03ULL; // PowerUnit = 1/8 W (bits 3:0 = 3)
STATIC UINT64   mMockMsr610          = 0x00008480000083C0ULL; // PL1=120W (0x3C0), PL2=144W (0x480), unlocked
STATIC UINT64   mMockMsr620          = 0x0000000000000C1EULL; // Min=12x, Max=30x
STATIC UINT32   mMockFivrData[8]     = { 0 };
STATIC UINT32   mMockSvidData        = 0x00000733U;           // ~1800 mV stock VCCIN, SVID enabled (bit 31 = 0)
STATIC UINT64   mMockMsr150Last      = 0;

STATIC
VOID
InitMockMsrs (
  VOID
  )
{
  if (mMockMsrInit) {
    return;
  }

  mMockMsrInit = TRUE;
  ZeroMem (mMockFivrData, sizeof (mMockFivrData));
  mMockMsr1AC  = 0ULL;
  mMockMsr1AF  = 0ULL;
  mMockMsr601  = 0x0010141400000460ULL;
  mMockSvidData = 0x00000733U;

 #if T5810_TEST_PROFILE == 1
  // Locked Broadwell-EP v4 (14C): OC_BINS=0, OC_LOCK=0
  mMockMsr8B  = 0x0B00003E00000000ULL;
  mMockMsrCE  = 0x0000000020001800ULL; // Base=24x
  mMockMsr194 = 0x0000000000000000ULL; // Locked silicon (OC_BINS=0)
  mMockMsr1AD = 0x1D1D1D1E1F202121ULL;
  mMockMsr1AE = 0x00001D1D1D1D1D1DULL;
  mMockMsr610 = 0x00008480000083C0ULL; // PL1=120W, PL2=144W, unlocked
  mMockMsr620 = 0x0000000000000C1BULL; // Min=12x, Max=27x
 #elif T5810_TEST_PROFILE == 2
  // Locked Haswell-EP v3 (12C): OC_BINS=0, OC_LOCK=0 (C75=1 unlocked for FIVR/TBU test)
  mMockMsr8B  = T5810_WITH_TBU == 1 ? 0 : 0x0000003900000000ULL;
  mMockMsrCE  = 0x0000000020001900ULL; // Base=25x
  mMockMsr194 = 0x0000000000000000ULL;
  mMockMsr1AD = 0x2020202022242628ULL;
  mMockMsr1AE = 0x2020202020202020ULL;
  mMockMsr610 = 0x00008480000083C0ULL;
  mMockMsr620 = 0x0000000000000C1EULL;
 #else
  // Generic Unlocked Haswell-EP v3 (6C): OC_BINS=7, OC_LOCK=0
  mMockMsr8B       = 0x0000004300000000ULL;
  mMockMsrCE       = 0x00000C0030002300ULL; // Min=12x, Base=35x, PRG_TURBO_RATIO=1 (bit 28), PRG_TDP=1 (bit 29)
  mMockMsr194      = 0x00000000000E0000ULL; // OC_BINS=7 (bits 19:17), OC_LOCK=0
  mMockMsr1AD      = 0x0000242425252626ULL; // 6 active cores: 38,38,37,37,36,36
  mMockMsr1AE      = 0x0000000000000000ULL;
  mMockMsr610      = 0x0000854000008460ULL; // PL1=140W (0x460), PL2=168W (0x540), unlocked
  mMockMsr620      = 0x0000000000000C23ULL; // Min=12x, Max=35x
  mMockFivrData[0] = 0x00000026U;           // Stock Core MaxOcRatio 38x in bits [7:0]
  mMockFivrData[2] = 0x00000023U;           // Stock Ring MaxOcRatio 35x in bits [7:0]
 #endif
}
#endif

STATIC
BOOLEAN
RealSafeReadMsr64 (
  IN  UINT32  MsrIndex,
  OUT UINT64  *Value
  )
{
  return ExecuteGuardedMsr (FALSE, MsrIndex, Value);
}

STATIC
BOOLEAN
RealSafeWriteMsr64 (
  IN UINT32  MsrIndex,
  IN UINT64  Value
  )
{
  UINT64  Local = Value;
  return ExecuteGuardedMsr (TRUE, MsrIndex, &Local);
}

STATIC
BOOLEAN
DetectQemuTcgHypervisor (
  OUT BOOLEAN  *IsVirtualized
  )
{
  UINT32  Eax;
  UINT32  Ebx;
  UINT32  Ecx;
  UINT32  Edx;
  CHAR8   Sig[13];

  Eax = 0;
  Ebx = 0;
  Ecx = 0;
  Edx = 0;
  AsmCpuid (1, &Eax, &Ebx, &Ecx, &Edx);
  if (IsVirtualized != NULL) {
    *IsVirtualized = (BOOLEAN)((Ecx & BIT31) != 0U);
  }
  if ((Ecx & BIT31) == 0U) {
    return FALSE;
  }

  AsmCpuid (0x40000000U, &Eax, &Ebx, &Ecx, &Edx);
  CopyMem (&Sig[0], &Ebx, 4);
  CopyMem (&Sig[4], &Ecx, 4);
  CopyMem (&Sig[8], &Edx, 4);
  Sig[12] = '\0';

  return (BOOLEAN)(AsciiStrCmp (Sig, "TCGTCGTCGTCG") == 0);
}

#if T5810_OVMF_MOCK_BUILD == 0
STATIC
BOOLEAN
FindAcpiMcfgBase (
  OUT UINT64  *MmcfgBase
  )
{
  STATIC CONST EFI_GUID  Acpi20Guid = {
    0x8868E871, 0xE4F1, 0x11D3, { 0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81 }
  };
  UINTN        Idx;
  CONST UINT8  *Rsdp;
  CONST UINT8  *Xsdt;
  UINT32       XsdtLen;
  UINTN        EntryCount;
  UINTN        EIdx;

  if (MmcfgBase == NULL || gST == NULL || gST->ConfigurationTable == NULL) {
    return FALSE;
  }

  Rsdp = NULL;
  for (Idx = 0; Idx < gST->NumberOfTableEntries; Idx++) {
    if (CompareGuid (&gST->ConfigurationTable[Idx].VendorGuid, &Acpi20Guid)) {
      Rsdp = (CONST UINT8 *)gST->ConfigurationTable[Idx].VendorTable;
      break;
    }
  }
  if (Rsdp == NULL || CompareMem (Rsdp, "RSD PTR ", 8) != 0 || Rsdp[15] < 2U) {
    return FALSE;
  }

  Xsdt = (CONST UINT8 *)(UINTN)ReadUnaligned64 ((CONST UINT64 *)(Rsdp + 24));
  if (Xsdt == NULL || CompareMem (Xsdt, "XSDT", 4) != 0) {
    return FALSE;
  }
  XsdtLen = ReadUnaligned32 ((CONST UINT32 *)(Xsdt + 4));
  if (XsdtLen < 36U || XsdtLen > 0x10000U) {
    return FALSE;
  }

  EntryCount = (XsdtLen - 36U) / 8U;
  for (EIdx = 0; EIdx < EntryCount; EIdx++) {
    CONST UINT8  *Tbl = (CONST UINT8 *)(UINTN)ReadUnaligned64 ((CONST UINT64 *)(Xsdt + 36U + EIdx * 8U));
    UINT32       TblLen;
    UINT64       Base;
    UINT16       Seg;

    if (Tbl == NULL || CompareMem (Tbl, "MCFG", 4) != 0) {
      continue;
    }
    TblLen = ReadUnaligned32 ((CONST UINT32 *)(Tbl + 4));
    if (TblLen < 60U) {
      continue;
    }
    Base = ReadUnaligned64 ((CONST UINT64 *)(Tbl + 44));
    Seg  = ReadUnaligned16 ((CONST UINT16 *)(Tbl + 52));
    if (Seg == 0U && Base >= SIZE_256MB && Base < 0x100000000ULL && (Base & 0x0FFFFFFFULL) == 0ULL) {
      *MmcfgBase = Base;
      return TRUE;
    }
  }

  return FALSE;
}
#endif

// Dynamically resolve Grantley PCU PACKAGE_RAPL_LIMIT MMIO mirror (e.g. 0xDFFF00E8 on A34).
// Never returns a bogus hardcoded address; returns FALSE if unresolved.
BOOLEAN
T5810ResolveRaplMirror (
  IN  CONST T5810_HW_CAPS  *Caps,
  OUT UINT64               *Address
  )
{
  if (Caps == NULL || Address == NULL) {
    return FALSE;
  }
  *Address = 0ULL;

 #if T5810_OVMF_MOCK_BUILD != 0
  if (!Caps->IsQemuTcgTestVm) {
    return FALSE;
  }
  // Real T5810 A34 PCU RAPL MMIO mirror (MMCFG 0xD0000000, Bus 0xFF, Dev 30, Fun 0, Reg 0xE8).
  *Address = 0xD0000000ULL + LShiftU64 (0xFFU, 20) + LShiftU64 (30U, 15) + 0xE8ULL;
  return TRUE;
 #else
  {
    // Primary: Dell A34 Grantley CpuCsrAccess protocol entry 0 (verified in PpmInitialize:0x28B8).
    typedef UINT64 (EFIAPI *GET_CSR_ADDRESS)(UINT8 Socket, UINT8 Channel, UINT32 Register, UINT8 *Width);
    STATIC CONST EFI_GUID  CsrGuid = {
      0x0067835F, 0x9A50, 0x433A, { 0x8C, 0xBB, 0x85, 0x20, 0x78, 0x19, 0x78, 0x14 }
    };
    GET_CSR_ADDRESS  *Csr;
    UINT64           Low;
    UINT64           High;
    UINT8            Width;
    UINT64           MmcfgBase;
    UINT64           BusNoMsr;

    if (!Caps->IsNativeDellT5810A34 || Caps->IsVirtualized) {
      return FALSE;
    }

    Csr = NULL;
    if (gBS != NULL && !EFI_ERROR (gBS->LocateProtocol ((EFI_GUID *)&CsrGuid, NULL, (VOID **)&Csr)) &&
        Csr != NULL && *Csr != NULL)
    {
      Width = 4;
      Low   = (*Csr)(0, 0, 0x0A0040E8U, &Width);
      if (Width == 4 && (Low & 0xFFFULL) == 0xE8ULL && Low >= SIZE_256MB && Low < 0x100000000ULL) {
        Width = 4;
        High  = (*Csr)(0, 0, 0x0A0040ECU, &Width);
        if (Width == 4 && High == Low + 4ULL) {
          *Address = Low;
          return TRUE;
        }
      }
    }

    // Fallback: ACPI MCFG base + MSR 0x300 (CPUBUSNO) Uncore bus + verified Intel PCU0 VID/DID.
    MmcfgBase = 0ULL;
    BusNoMsr  = 0ULL;
    if (FindAcpiMcfgBase (&MmcfgBase) && T5810HwReadMsr64 (MSR_UNCORE_BUS_NO, &BusNoMsr)) {
      UINT8   UncoreBus = (UINT8)((BusNoMsr >> 8) & 0xFFU);
      UINT64  Pcu0Base  = MmcfgBase + LShiftU64 ((UINT64)UncoreBus, 20) + LShiftU64 (30U, 15);
      UINT32  VidDid    = *(volatile UINT32 *)(UINTN)Pcu0Base;
      if ((VidDid & 0xFFFFU) == 0x8086U &&
          (((VidDid >> 16) == 0x2F98U) || ((VidDid >> 16) == 0x6F98U)))
      {
        *Address = Pcu0Base + 0xE8ULL;
        return TRUE;
      }
    }

    return FALSE;
  }
 #endif
}

BOOLEAN
T5810DxeCanApplyHardware (
  IN  CONST T5810_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  )
{
  if (Caps == NULL) {
    if (BlockReason != NULL) {
      *BlockReason = "Blocked: NULL hardware capability snapshot";
    }
    return FALSE;
  }

 #if T5810_ALLOW_REAL_HW_APPLY != 0
  if (T5810CanWriteNvram (Caps, NULL)) {
    if (BlockReason != NULL) {
      *BlockReason = "Allowed by native A34 runtime checks";
    }
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: platform not validated as physical T5810 A34";
  }
  return FALSE;
 #elif T5810_OVMF_MOCK_BUILD != 0
  if (Caps->IsQemuTcgTestVm) {
    if (BlockReason != NULL) {
      *BlockReason = "Allowed (OVMF QEMU TCG mock build)";
    }
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: OVMF mock build refused outside QEMU TCG VM";
  }
  return FALSE;
 #else
  if (BlockReason != NULL) {
    *BlockReason = "Blocked: T5810_ALLOW_REAL_HW_APPLY==0 (production safety gate)";
  }
  return FALSE;
 #endif
}

BOOLEAN
T5810HwReadMsr64 (
  IN  UINT32  MsrIndex,
  OUT UINT64  *Value
  )
{
  if (Value == NULL) {
    return FALSE;
  }

 #if T5810_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  switch (MsrIndex) {
    case MSR_CORE_THREAD_COUNT:
    {
      UINT64  Cores = (gDxeCtx.Caps.PackageCores != 0U) ? (UINT64)gDxeCtx.Caps.PackageCores : 6ULL;
      *Value = (Cores << 16) | (Cores * 2ULL);
      return TRUE;
    }
    case MSR_IA32_BIOS_SIGN_ID:
      *Value = mMockMsr8B;
      return TRUE;
    case MSR_PLATFORM_INFO:
      *Value = mMockMsrCE;
      return TRUE;
    case MSR_FLEX_RATIO:
      *Value = mMockMsr194;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT3:
      *Value = mMockMsr1AC;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT:
      *Value = mMockMsr1AD;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT1:
      *Value = mMockMsr1AE;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT2:
      *Value = mMockMsr1AF;
      return TRUE;
    case MSR_VR_CURRENT_CONFIG:
      *Value = mMockMsr601;
      return TRUE;
    case MSR_RAPL_POWER_UNIT:
      *Value = mMockMsr606;
      return TRUE;
    case MSR_PKG_POWER_LIMIT:
      *Value = mMockMsr610;
      return TRUE;
    case MSR_UNCORE_RATIO_LIMIT:
      *Value = mMockMsr620;
      return TRUE;
    case MSR_OC_MAILBOX:
      *Value = mMockMsr150Last;
      return TRUE;
    default:
      *Value = 0;
      return FALSE;
  }
 #else
  return RealSafeReadMsr64 (MsrIndex, Value);
 #endif
}

BOOLEAN
T5810HwWriteMsr64 (
  IN UINT32  MsrIndex,
  IN UINT64  Value
  )
{
  // Defense-in-depth: never execute any MSR write if safety gate is closed.
  if (!T5810DxeCanApplyHardware (&gDxeCtx.Caps, NULL)) {
    return FALSE;
  }

 #if T5810_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  gDxeCtx.Status.HwWriteCount++;
  switch (MsrIndex) {
#if T5810_WITH_TBU
    case 0x79:
      if (!Value || (Value & 15)) return FALSE;
      ResetMockSignature (ReadUnaligned32 ((UINT32 *)(UINTN)(Value - 0x2C)));
      return TRUE;
#endif
    case MSR_TURBO_RATIO_LIMIT3:
      mMockMsr1AC = Value;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT:
      mMockMsr1AD = Value;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT1:
      mMockMsr1AE = Value;
      return TRUE;
    case MSR_TURBO_RATIO_LIMIT2:
      mMockMsr1AF = Value;
      return TRUE;
    case MSR_VR_CURRENT_CONFIG:
      if ((mMockMsr601 & BIT31) != 0ULL) {
        return FALSE; // Hardware locked
      }
      mMockMsr601 = Value;
      return TRUE;
    case MSR_PKG_POWER_LIMIT:
      if ((mMockMsr610 & BIT63) != 0ULL) {
        return FALSE; // Hardware locked
      }
      mMockMsr610 = Value;
      return TRUE;
    case MSR_UNCORE_RATIO_LIMIT:
      mMockMsr620 = Value;
      return TRUE;
    case MSR_OC_MAILBOX:
    {
      UINT8   Cmd    = (UINT8)((Value >> 32) & 0xFFU);
      UINT8   Domain = (UINT8)((Value >> 40) & 0xFFU);
      UINT32  Data   = (UINT32)(Value & 0xFFFFFFFFU);

      if ((mMockMsr194 & BIT20) != 0ULL) {
        // OC_LOCK set -> mailbox returns completion error 0x01 (OC locked)
        mMockMsr150Last = ((UINT64)0x01ULL << 32);
        return TRUE;
      }
      if (Domain >= 8U) {
        mMockMsr150Last = ((UINT64)0x02ULL << 32); // Invalid domain
        return TRUE;
      }
      if (Cmd == 1 && Domain == 0) {
        mMockMsr150Last = 40;
        return TRUE;
      }
      if (Cmd == OC_MAILBOX_CMD_WRITE_VOLTAGE) {
        mMockFivrData[Domain] = Data;
        mMockMsr150Last       = (UINT64)Data; // Run/busy cleared, completion=0
        return TRUE;
      } else if (Cmd == OC_MAILBOX_CMD_READ_VOLTAGE) {
        mMockMsr150Last = (UINT64)mMockFivrData[Domain]; // Run/busy cleared, completion=0
        return TRUE;
      } else if (Cmd == OC_MAILBOX_CMD_WRITE_SVID && Domain == 0U) {
        mMockSvidData   = Data & (BIT31 | 0xFFFU);
        mMockMsr150Last = (UINT64)mMockSvidData;
        return TRUE;
      } else if (Cmd == OC_MAILBOX_CMD_READ_SVID && Domain == 0U) {
        mMockMsr150Last = (UINT64)mMockSvidData;
        return TRUE;
      }
      mMockMsr150Last = ((UINT64)0x03ULL << 32); // Unsupported command
      return TRUE;
    }
    default:
      return FALSE;
  }
 #else
  gDxeCtx.Status.HwWriteCount++;
  return RealSafeWriteMsr64 (MsrIndex, Value);
 #endif
}

VOID
T5810HwInitAndDetect (
  OUT T5810_HW_CAPS  *Caps,
  OUT UINT32         *MicrocodeRev
  )
{
  UINT32   Eax;
  UINT32   Ebx;
  UINT32   Ecx;
  UINT32   Edx;
  UINT64   Val;
  BOOLEAN  IsVirt;

  ZeroMem (Caps, sizeof (*Caps));
  if (MicrocodeRev != NULL) {
    *MicrocodeRev = 0;
  }

  IsVirt                = FALSE;
  Caps->IsQemuTcgTestVm = DetectQemuTcgHypervisor (&IsVirt);
  Caps->IsVirtualized   = IsVirt;

  Eax = 0;
  Ebx = 0;
  Ecx = 0;
  Edx = 0;
  AsmCpuid (1, &Eax, &Ebx, &Ecx, &Edx);
  Caps->CpuSignature = Eax;

 #if T5810_OVMF_MOCK_BUILD != 0
  InitMockMsrs ();
  Caps->IsXeonSku              = TRUE;
  Caps->IsNativeDellT5810A34   = FALSE;
  Caps->LiveHardwareValidated  = FALSE;
  Caps->PreDxeRecoveryVerified = FALSE;
  Caps->Mem64ApertureActive    = TRUE;
  #if T5810_TEST_PROFILE == 1
  Caps->CpuSignature = T5810_CPUID_BROADWELL_EP_V4;
  Caps->PackageCores = 14;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #elif T5810_TEST_PROFILE == 2
  Caps->CpuSignature = T5810_CPUID_HASWELL_EP_V3;
  Caps->PackageCores = 12;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #else
  Caps->CpuSignature = T5810_CPUID_HASWELL_EP_V3;
  Caps->PackageCores = 6;
  Caps->EccCapable   = TRUE;
  Caps->EccActive    = TRUE;
  #endif
 #else
  Caps->IsXeonSku              = TRUE;
  Caps->IsNativeDellT5810A34   = FALSE;
  Caps->LiveHardwareValidated  = FALSE;
  Caps->PreDxeRecoveryVerified = FALSE;
 #if T5810_ALLOW_REAL_HW_APPLY
  Caps->IsNativeDellT5810A34 = (BOOLEAN)(!IsVirt && NativeBoard ());
 #endif
  if (T5810HwReadMsr64 (MSR_CORE_THREAD_COUNT, &Val) &&
      ((Val >> 16) & 0xFFFFU) >= 1U && ((Val >> 16) & 0xFFFFU) <= 64U)
  {
    Caps->PackageCores = (UINT8)((Val >> 16) & 0xFFFFU);
  } else {
    Caps->PackageCores = (UINT8)((Ebx >> 16) & 0xFFU);
  }
 #endif

  if (T5810HwReadMsr64 (MSR_IA32_BIOS_SIGN_ID, &Val) && MicrocodeRev != NULL) {
    *MicrocodeRev = (UINT32)(Val >> 32);
  }
  if (T5810HwReadMsr64 (MSR_FLEX_RATIO, &Val)) {
    Caps->MsrFlexRatioValid = TRUE;
    Caps->MsrFlexRatio      = Val;
  }
  if (T5810HwReadMsr64 (MSR_PLATFORM_INFO, &Val)) {
    Caps->MsrPlatformInfoValid = TRUE;
    Caps->MsrPlatformInfo      = Val;
  }
  if (T5810HwReadMsr64 (MSR_TURBO_RATIO_LIMIT, &Val)) {
    Caps->MsrTurboRatioLimitValid = TRUE;
    Caps->MsrTurboRatioLimit      = Val;
  }
  if (T5810HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Val)) {
    Caps->MsrPkgPowerLimitValid = TRUE;
    Caps->MsrPkgPowerLimit      = Val;
  }
  if (T5810HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Val)) {
    Caps->MsrUncoreRatioLimitValid = TRUE;
    Caps->MsrUncoreRatioLimit      = Val;
  }

  // Read-only PCIe ExtCap 0x0015 probe for telemetry status.
  T5810ReBarProbeReadOnly (Caps);
}
