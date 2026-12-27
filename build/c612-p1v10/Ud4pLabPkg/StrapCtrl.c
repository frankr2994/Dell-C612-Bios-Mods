#include "Ud4pLab.h"

#include <Protocol/CpuIo2.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>

/* Unmanaged lower-bank CMOS scratchpad indices (ports 0x70/0x71, 0x64..0x6F — outside CmosPei 0x40..0x52) */
#define CMOS_STRAP_HFS0      0x64U
#define CMOS_STRAP_BCLK0_LO  0x68U
#define CMOS_STRAP_BCLK0_HI  0x69U
#define CMOS_STRAP_ARM_LO    0x6AU
#define CMOS_STRAP_ARM_HI    0x6BU
#define CMOS_STRAP_STATUS    0x6CU
#define CMOS_STRAP_SHDW1     0x6DU
#define CMOS_STRAP_BCLK1_LO  0x6EU
#define CMOS_STRAP_BCLK1_HI  0x6FU

#define STRAP_ARM_MAGIC_LO   0x5AU
#define STRAP_ARM_MAGIC_HI   0xC5U
#define STRAP_ST_ARMED       0x55U
#define STRAP_ST_STAGE0_OK   0xA2U
#define STRAP_ST_STAGE1_OK   0xA3U

#define PM_TMR_HZ            3579545U
#define PM_TMR_10MS_TICKS    35795U
#define TARGET_BCLK_HZ       125000000U

#pragma pack(1)
typedef struct {
  UINT16  Major;
  UINT16  Minor;
  UINT16  Hotfix;
  UINT16  Build;
} ICC_VERSION;

typedef struct {
  UINT32  FrequencyMin;
  UINT32  FrequencyMax;
  UINT8   SscChangeAllowed;
  UINT8   SscUpAllowed;
  UINT8   SscCenterAllowed;
  UINT8   SscDownAllowed;
  UINT8   SscPercentMax;
  UINT8   Reserved0;
  UINT16  UsageMask;
  UINT8   SscHaltAllowed;
  UINT8   Reserved1[15];
} ICC_CLOCK_RANGES;

typedef struct {
  UINT32  Frequency;
  UINT32  SscMode;
  UINT8   SscPercent;
  UINT8   Reserved0[3];
  UINT32  DmiPegRatio;
} ICC_CLOCK_SETTINGS;
#pragma pack()

/* Intel ME 9.1 ICC_OVERCLOCKING_PROTOCOL (no This pointer) */
typedef VOID (EFIAPI *ICC_GET_INFO) (OUT ICC_VERSION *Version, OUT UINT8 *ClockCount, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_GET_CLOCK_ID) (IN UINT32 UsageBit, OUT UINT32 *ClockId, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_GET_CLOCK_RANGES) (IN UINT8 ClockId, OUT ICC_CLOCK_RANGES *Ranges, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_GET_CLOCK_SETTINGS) (IN UINT8 ClockId, OUT ICC_CLOCK_SETTINGS *Settings, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_SET_CLOCK_SETTINGS) (IN UINT8 ClockId, IN CONST ICC_CLOCK_SETTINGS *Settings, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_RESET_CLOCK_DEFAULT) (IN UINT8 ClockId, OUT UINT32 *Status);
typedef VOID (EFIAPI *ICC_SET_DEFAULT_BOOT) (OUT UINT32 *Status);

typedef struct {
  ICC_GET_INFO             GetInfo;
  ICC_GET_CLOCK_ID         GetClockId;
  ICC_GET_CLOCK_RANGES     GetClockRanges;
  ICC_GET_CLOCK_SETTINGS   GetCurrentClockSettings;
  ICC_SET_CLOCK_SETTINGS   SetCurrentClockSettings;
  ICC_GET_CLOCK_SETTINGS   GetBootClockSettings;
  ICC_SET_CLOCK_SETTINGS   SetBootClockSettings;
  ICC_GET_CLOCK_SETTINGS   GetDefaultClockSettings;
  ICC_RESET_CLOCK_DEFAULT  ResetClockToDefault;
  ICC_SET_DEFAULT_BOOT     SetDefaultBootClockSettings;
} UD4P_ICC_PROTOCOL;

/* Intel PCH WDT_PROTOCOL (no This pointer) */
typedef EFI_STATUS (EFIAPI *WDT_DXE_RELOAD) (IN UINT32 TimeoutSeconds);
typedef UINT8      (EFIAPI *WDT_DXE_U8) (VOID);
typedef VOID       (EFIAPI *WDT_DXE_VOID) (VOID);

typedef struct {
  WDT_DXE_RELOAD  ReloadAndStart;
  WDT_DXE_U8      CheckStatus;
  WDT_DXE_VOID    Disable;
  WDT_DXE_VOID    AllowKnownReset;
  WDT_DXE_U8      IsWdtRequired;
  WDT_DXE_U8      IsWdtEnabled;
} UD4P_WDT_PROTOCOL;

STATIC_ASSERT (sizeof (ICC_CLOCK_SETTINGS) == 16, "ICC_CLOCK_SETTINGS size");
STATIC_ASSERT (OFFSET_OF (UD4P_ICC_PROTOCOL, GetCurrentClockSettings) == 0x18, "ICC +0x18");
STATIC_ASSERT (OFFSET_OF (UD4P_ICC_PROTOCOL, GetBootClockSettings) == 0x28, "ICC +0x28");
STATIC_ASSERT (OFFSET_OF (UD4P_ICC_PROTOCOL, SetBootClockSettings) == 0x30, "ICC +0x30");
STATIC_ASSERT (OFFSET_OF (UD4P_ICC_PROTOCOL, ResetClockToDefault) == 0x40, "ICC +0x40");
STATIC_ASSERT (OFFSET_OF (UD4P_WDT_PROTOCOL, AllowKnownReset) == 0x18, "WDT +0x18");
STATIC_ASSERT (OFFSET_OF (UD4P_WDT_PROTOCOL, IsWdtEnabled) == 0x28, "WDT +0x28");

STATIC EFI_GUID mIccOverClockingGuid = {
  0x8E8CBC58, 0x834C, 0x41E3, { 0xB8, 0xCA, 0xF0, 0x0C, 0xCF, 0x5A, 0x71, 0x7C }
};
STATIC EFI_GUID mWdtProtocolGuid = {
  0xB42B8D12, 0x2ACB, 0x499A, { 0xA9, 0x20, 0xDD, 0x5B, 0xE6, 0xCF, 0x09, 0xB1 }
};
STATIC EFI_GUID mAmiSetupGuid = {
  0xEC87D643, 0xEBA4, 0x4BB5, { 0xA1, 0xE5, 0x3F, 0x3E, 0x36, 0xB2, 0x0D, 0xA9 }
};

STATIC
BOOLEAN
CmosExtRead (
  IN  EFI_CPU_IO2_PROTOCOL  *CpuIo2,
  IN  UINT8                 Idx,
  OUT UINT8                 *Val
  )
{
  EFI_TPL     OldTpl;
  EFI_STATUS  St1, St2;
  UINT8       LocalIdx;
  UINT8       Data = 0;
  UINT8       Park = 0x0DU;
  UINT8       Dummy = 0;

  if (CpuIo2 == NULL || Val == NULL || Idx < 0x64U || Idx > 0x6FU) {
    return FALSE;
  }
  LocalIdx = (UINT8)(Idx | 0x80U);
  OldTpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  St1 = CpuIo2->Io.Write (CpuIo2, EfiCpuIoWidthUint8, 0x70, 1, &LocalIdx);
  St2 = CpuIo2->Io.Read  (CpuIo2, EfiCpuIoWidthUint8, 0x71, 1, &Data);
  CpuIo2->Io.Write (CpuIo2, EfiCpuIoWidthUint8, 0x70, 1, &Park);
  CpuIo2->Io.Read  (CpuIo2, EfiCpuIoWidthUint8, 0x71, 1, &Dummy);
  gBS->RestoreTPL (OldTpl);
  if (EFI_ERROR (St1) || EFI_ERROR (St2)) {
    return FALSE;
  }
  *Val = Data;
  return TRUE;
}

STATIC
BOOLEAN
CmosExtWrite (
  IN EFI_CPU_IO2_PROTOCOL  *CpuIo2,
  IN UINT8                 Idx,
  IN UINT8                 Val
  )
{
  EFI_TPL     OldTpl;
  EFI_STATUS  St1, St2;
  UINT8       LocalIdx;
  UINT8       LocalVal = Val;
  UINT8       Park = 0x0DU;
  UINT8       Dummy = 0;

  if (CpuIo2 == NULL || Idx < 0x64U || Idx > 0x6FU) {
    return FALSE;
  }
  LocalIdx = (UINT8)(Idx | 0x80U);
  OldTpl = gBS->RaiseTPL (TPL_HIGH_LEVEL);
  St1 = CpuIo2->Io.Write (CpuIo2, EfiCpuIoWidthUint8, 0x70, 1, &LocalIdx);
  St2 = CpuIo2->Io.Write (CpuIo2, EfiCpuIoWidthUint8, 0x71, 1, &LocalVal);
  CpuIo2->Io.Write (CpuIo2, EfiCpuIoWidthUint8, 0x70, 1, &Park);
  CpuIo2->Io.Read  (CpuIo2, EfiCpuIoWidthUint8, 0x71, 1, &Dummy);
  gBS->RestoreTPL (OldTpl);
  return (BOOLEAN)(!EFI_ERROR (St1) && !EFI_ERROR (St2));
}

STATIC
BOOLEAN
PciRead32Rb (
  IN  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb,
  IN  UINT8                            Bus,
  IN  UINT8                            Dev,
  IN  UINT8                            Fun,
  IN  UINT8                            Reg,
  OUT UINT32                           *Val
  )
{
  UINT32  Tmp = MAX_UINT32;

  if (Rb == NULL || Val == NULL) {
    return FALSE;
  }
  if (EFI_ERROR (Rb->Pci.Read (Rb, EfiPciWidthUint32, EFI_PCI_ADDRESS (Bus, Dev, Fun, Reg), 1, &Tmp))) {
    return FALSE;
  }
  *Val = Tmp;
  return TRUE;
}

STATIC
UINT16
MeasureDxeBclkX10 (
  IN EFI_CPU_IO2_PROTOCOL  *CpuIo2,
  IN UINT16                PmBase,
  IN UINT8                 NomRatio
  )
{
  UINT32  PmStart = 0, PmNow = 0, DeltaPm = 0, Polls;
  UINT64  TscStart, TscEnd, DeltaTsc, Num, Den, Res;

#if UD4P_FIXTURE
  if (NomRatio == 0) {
    NomRatio = 26U;
  }
#endif
  if (CpuIo2 == NULL || PmBase == 0 || PmBase == 0xFF80U || NomRatio == 0) {
    return 0;
  }

  if (EFI_ERROR (CpuIo2->Io.Read (CpuIo2, EfiCpuIoWidthUint32, (UINT64)PmBase + 8U, 1, &PmStart))) {
    return 0;
  }
  PmStart &= 0x00FFFFFFU;
  PmNow = PmStart;
  for (Polls = 0; Polls < 50000U; ++Polls) {
    if (EFI_ERROR (CpuIo2->Io.Read (CpuIo2, EfiCpuIoWidthUint32, (UINT64)PmBase + 8U, 1, &PmNow))) {
      return 0;
    }
    PmNow &= 0x00FFFFFFU;
    if (PmNow != PmStart) {
      break;
    }
    CpuPause ();
  }
  if (PmNow == PmStart) {
    return 0;
  }

  PmStart  = PmNow;
  TscStart = Ud4pStamp ();
  for (Polls = 0; Polls < 5000000U; ++Polls) {
    if (EFI_ERROR (CpuIo2->Io.Read (CpuIo2, EfiCpuIoWidthUint32, (UINT64)PmBase + 8U, 1, &PmNow))) {
      return 0;
    }
    PmNow &= 0x00FFFFFFU;
    DeltaPm = (PmNow - PmStart) & 0x00FFFFFFU;
    if (DeltaPm >= PM_TMR_10MS_TICKS) {
      break;
    }
    CpuPause ();
  }
  TscEnd = Ud4pStamp ();
  if (DeltaPm < 1000U || TscEnd <= TscStart) {
    return 0;
  }
  DeltaTsc = TscEnd - TscStart;
  Num = MultU64x32 (DeltaTsc, PM_TMR_HZ);
  Den = MultU64x32 ((UINT64)DeltaPm, (UINT32)NomRatio * 100000U);
  if (Den == 0) {
    return 0;
  }
  Res = DivU64x64Remainder (Num + RShiftU64 (Den, 1), Den, NULL);
  if (Res > 65535ULL) {
    Res = 65535ULL;
  }
  return (UINT16)Res;
}

CONST CHAR8 *
Ud4pStrapStatusName (
  IN UINT8  St
  )
{
  switch (St) {
    case 0x00U: return "Idle";
    case 0x55U: return "Armed";
    case 0xA0U: return "PeiSkip";
    case 0xA1U: return "RampResetSent";
    case 0xA2U: return "Boot2_Stage0";
    case 0xA3U: return "Boot2_Stage1_OK";
    default:    return "Unknown";
  }
}

CONST CHAR8 *
Ud4pDmiRatioName (
  IN UINT32  Ratio
  )
{
  switch (Ratio) {
    case 0U: return "5:5";
    case 1U: return "5:4";
    case 2U: return "5:3";
    case 3U: return "5:2";
    default: return "???";
  }
}

VOID
Ud4pStrapRefresh (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_CPU_IO2_PROTOCOL             *CpuIo2 = NULL;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL  *Rb = NULL;
  UD4P_WDT_PROTOCOL                *Wdt = NULL;
  UD4P_ICC_PROTOCOL                *Icc = NULL;
  UD4P_STRAP_TELEM                 *T = &Ctx->Strap;
  UINT8                            Raw[12];
  UINT32                           Reg32 = 0, MeiVid = 0;
  UINT64                           MsrCe = 0;
  UINT8                            NomRatio = 0;
  UINTN                            I;

  ZeroMem (T, sizeof (*T));
  T->CurSt  = MAX_UINT32;
  T->BootSt = MAX_UINT32;
  T->DefSt  = MAX_UINT32;
  T->IccUseSt = MAX_UINT32;

  /* 1. Read lower-bank CMOS 0x64..0x6F via CpuIo2 */
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiCpuIo2ProtocolGuid, NULL, (VOID **)&CpuIo2)) && CpuIo2 != NULL) {
    BOOLEAN AllOk = TRUE;
    for (I = 0; I < 12U; I++) {
      Raw[I] = 0;
      if (!CmosExtRead (CpuIo2, (UINT8)(0x64U + I), &Raw[I])) {
        AllOk = FALSE;
      }
    }
    T->CpuIo2Ok = AllOk;
    CopyMem (T->CmosRaw, Raw, 12U);
    T->CmosPostHfs = (UINT32)Raw[0] | ((UINT32)Raw[1] << 8) | ((UINT32)Raw[2] << 16) | ((UINT32)Raw[3] << 24);
    T->CmosStage0BclkX10 = (UINT16)((UINT16)Raw[4] | ((UINT16)Raw[5] << 8));
    T->CmosArmLo   = Raw[6];
    T->CmosArmHi   = Raw[7];
    T->CmosStatus  = Raw[8];
    T->CmosShdw1   = Raw[9];
    T->CmosStage1BclkX10 = (UINT16)((UINT16)Raw[10] | ((UINT16)Raw[11] << 8));
  }

  /* 2. Read PCH PMBASE (00:1F.0 + 0x40) & live MEI (00:16.0) via PciRootBridgeIo */
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiPciRootBridgeIoProtocolGuid, NULL, (VOID **)&Rb)) && Rb != NULL) {
    if (PciRead32Rb (Rb, 0, 31, 0, 0x40, &Reg32) && Reg32 != MAX_UINT32) {
      T->PmBase = (UINT16)(Reg32 & 0xFF80U);
    }
    if (PciRead32Rb (Rb, 0, 22, 0, 0x00, &MeiVid) && (MeiVid & 0xFFFFU) == 0x8086U) {
      T->LiveMeiPresent = TRUE;
      PciRead32Rb (Rb, 0, 22, 0, 0x40, &T->LiveMeiHfs);
      PciRead32Rb (Rb, 0, 22, 0, 0x4C, &T->LiveMeiHgs);
      PciRead32Rb (Rb, 0, 22, 0, 0x60, &T->LiveMeiShdw1);
    }
  }

  /* 3. Measure live DXE BCLK via PM1_TMR */
  if (Ud4pHwReadMsr (0x0CE, &MsrCe)) {
    NomRatio = (UINT8)((MsrCe >> 8) & 0xFFU);
  }
  T->LiveBclkX10 = MeasureDxeBclkX10 (CpuIo2, T->PmBase, NomRatio);

  /* 4. Check WDT_PROTOCOL (and disarm our 45-sec Boot#2 safety WDT once DXE is alive!) */
  if (!EFI_ERROR (gBS->LocateProtocol (&mWdtProtocolGuid, NULL, (VOID **)&Wdt)) && Wdt != NULL) {
    T->WdtFound      = TRUE;
    T->WdtExpired    = (BOOLEAN)(Wdt->CheckStatus () != 0);
    T->WdtWasEnabled = (BOOLEAN)(Wdt->IsWdtEnabled () != 0);
    if (T->WdtWasEnabled && (T->CmosStatus == STRAP_ST_STAGE0_OK || T->CmosStatus == STRAP_ST_STAGE1_OK)) {
      Wdt->Disable ();
      T->WdtDisarmedByDxe = TRUE;
    }
  }

  /* 5. Query ICC_OVERCLOCKING_PROTOCOL (Clock 1 Current / Boot / Default) */
  if (!EFI_ERROR (gBS->LocateProtocol (&mIccOverClockingGuid, NULL, (VOID **)&Icc)) && Icc != NULL) {
    T->IccFound = TRUE;
    Icc->GetClockId (0U, &T->IccUseMask, &T->IccUseSt);
    if (T->IccUseSt == 0U && T->IccUseMask == 2U) {
      ICC_CLOCK_SETTINGS  Cur, Boot, Def;
      ZeroMem (&Cur, sizeof (Cur));
      ZeroMem (&Boot, sizeof (Boot));
      ZeroMem (&Def, sizeof (Def));
      Icc->GetCurrentClockSettings (1U, &Cur, &T->CurSt);
      Icc->GetBootClockSettings    (1U, &Boot, &T->BootSt);
      Icc->GetDefaultClockSettings (1U, &Def, &T->DefSt);
      T->CurFreqHz    = Cur.Frequency;
      T->CurDmiRatio  = Cur.DmiPegRatio;
      T->BootFreqHz   = Boot.Frequency;
      T->BootDmiRatio = Boot.DmiPegRatio;
      T->DefFreqHz    = Def.Frequency;
      T->DefDmiRatio  = Def.DmiPegRatio;
    }
  }

  /* 6. Read-only snapshot of AMI Setup ratios (0x4EC bytes) */
  {
    UINT8  *Buf = AllocatePool (0x4ECU);
    if (Buf != NULL) {
      UINTN  Sz = 0x4ECU;
      if (!EFI_ERROR (gRT->GetVariable (L"Setup", &mAmiSetupGuid, NULL, &Sz, Buf)) && Sz == 0x4ECU) {
        T->SetupOk          = TRUE;
        T->SetupCpuRatio    = (UINT16)((UINT16)Buf[0x34] | ((UINT16)Buf[0x35] << 8));
        T->SetupTurboMode   = Buf[0x54];
        T->SetupUncoreRatio = (UINT16)((UINT16)Buf[0x8D] | ((UINT16)Buf[0x8E] << 8));
        T->SetupMemMult     = (UINT16)((UINT16)Buf[0xFC] | ((UINT16)Buf[0xFD] << 8));
      }
      FreePool (Buf);
    }
  }

  T->Valid = TRUE;
}

EFI_STATUS
Ud4pStrapClearAndRestore (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_CPU_IO2_PROTOCOL  *CpuIo2 = NULL;
  UD4P_ICC_PROTOCOL     *Icc = NULL;
  UINTN                 I;
  UINT32                IccSt = 0;
  BOOLEAN               IccReset = FALSE;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiCpuIo2ProtocolGuid, NULL, (VOID **)&CpuIo2)) || CpuIo2 == NULL) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Clear failed: CpuIo2 protocol unavailable");
    return EFI_NOT_FOUND;
  }

  for (I = 0x64U; I <= 0x6FU; I++) {
    CmosExtWrite (CpuIo2, (UINT8)I, 0x00U);
  }

#if !UD4P_FIXTURE
  if (!EFI_ERROR (gBS->LocateProtocol (&mIccOverClockingGuid, NULL, (VOID **)&Icc)) && Icc != NULL) {
    UINT32 Mask = 0, UseSt = MAX_UINT32;
    Icc->GetClockId (0U, &Mask, &UseSt);
    if (UseSt == 0U && Mask == 2U) {
      Icc->ResetClockToDefault (1U, &IccSt);
      IccReset = TRUE;
    }
  }
#else
  (VOID)Icc;
#endif

  Ud4pStrapRefresh (Ctx);
  if (IccReset) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                 "Cleared CMOS 0x64..0x6F & ICC ResetClockToDefault(1) st=%08X", IccSt);
  } else {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                 "Cleared Strap CMOS 0x64..0x6F (arm=0000 st=00)");
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Ud4pStrapTriggerOneShot125 (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_CPU_IO2_PROTOCOL  *CpuIo2 = NULL;
  UD4P_ICC_PROTOCOL     *Icc = NULL;
  UD4P_WDT_PROTOCOL     *Wdt = NULL;
  UINT8                 RbLo = 0, RbHi = 0;
  UINTN                 I;

  Ud4pStrapRefresh (Ctx);

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiCpuIo2ProtocolGuid, NULL, (VOID **)&CpuIo2)) || CpuIo2 == NULL) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Aborted: CpuIo2 protocol unavailable");
    return EFI_NOT_FOUND;
  }

#if !UD4P_FIXTURE
  if (!Ctx->IsGrantley) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Aborted: non-Grantley CPU");
    return EFI_UNSUPPORTED;
  }
  if (EFI_ERROR (gBS->LocateProtocol (&mIccOverClockingGuid, NULL, (VOID **)&Icc)) || Icc == NULL) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Aborted: ICC_OVERCLOCKING_PROTOCOL not found");
    return EFI_NOT_FOUND;
  }
  if (Ctx->Strap.IccUseSt != 0U || Ctx->Strap.IccUseMask != 2U) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                 "Aborted: ICC Clock 1 unavailable (mask=%08X st=%08X)",
                 Ctx->Strap.IccUseMask, Ctx->Strap.IccUseSt);
    return EFI_DEVICE_ERROR;
  }
  {
    ICC_CLOCK_SETTINGS  Req, Rb;
    UINT32              ReqSt = MAX_UINT32, RbSt = MAX_UINT32;

    ZeroMem (&Req, sizeof (Req));
    ZeroMem (&Rb, sizeof (Rb));
    Req.Frequency   = TARGET_BCLK_HZ;
    Req.SscMode     = 4U;
    Req.SscPercent  = 0U;
    Req.DmiPegRatio = 1U;  /* 5:4 (125 MHz CPU / 100 MHz PCH-DMI) */

    Icc->SetBootClockSettings (1U, &Req, &ReqSt);
    Icc->GetBootClockSettings (1U, &Rb, &RbSt);
    if (ReqSt != 0U || RbSt != 0U || Rb.Frequency != TARGET_BCLK_HZ || Rb.DmiPegRatio != 1U) {
      AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                   "ICC stage failed (req=%08X rb=%08X f=%u r=%u) - CMOS NOT armed",
                   ReqSt, RbSt, Rb.Frequency, Rb.DmiPegRatio);
      return EFI_DEVICE_ERROR;
    }
  }
#else
  (VOID)Icc;
#endif

  /* Clear prior breadcrumbs, set state=0x55, then arm 16-bit one-shot magic 0x5A / 0xC5 */
  for (I = 0x64U; I <= 0x6FU; I++) {
    CmosExtWrite (CpuIo2, (UINT8)I, 0x00U);
  }
  CmosExtWrite (CpuIo2, CMOS_STRAP_STATUS, STRAP_ST_ARMED);
  CmosExtWrite (CpuIo2, CMOS_STRAP_ARM_LO, STRAP_ARM_MAGIC_LO);
  CmosExtWrite (CpuIo2, CMOS_STRAP_ARM_HI, STRAP_ARM_MAGIC_HI);

  if (!CmosExtRead (CpuIo2, CMOS_STRAP_ARM_LO, &RbLo) ||
      !CmosExtRead (CpuIo2, CMOS_STRAP_ARM_HI, &RbHi) ||
      RbLo != STRAP_ARM_MAGIC_LO || RbHi != STRAP_ARM_MAGIC_HI) {
    CmosExtWrite (CpuIo2, CMOS_STRAP_ARM_LO, 0x00U);
    CmosExtWrite (CpuIo2, CMOS_STRAP_ARM_HI, 0x00U);
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "CMOS arm readback failed - reset cancelled");
    return EFI_DEVICE_ERROR;
  }

#if UD4P_FIXTURE
  (VOID)Wdt;
  Ud4pStrapRefresh (Ctx);
  AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
               "Fixture: One-shot 125MHz CMOS armed (arm=%02X%02X st=%02X, reset skipped)",
               RbLo, RbHi, Ctx->Strap.CmosStatus);
  return EFI_SUCCESS;
#else
  if (!EFI_ERROR (gBS->LocateProtocol (&mWdtProtocolGuid, NULL, (VOID **)&Wdt)) && Wdt != NULL) {
    Wdt->AllowKnownReset ();
  }
  Print (L"\r\n [OK] ICC 125.00 MHz (5:4) staged & CMOS one-shot armed (0x5A/0xC5).\r\n");
  Print (L"      Issuing Cold Reset -> PEI Stage 0 will disarm & issue H_GS=0x60000001...\r\n");
  gBS->Stall (500000);
  gRT->ResetSystem (EfiResetCold, EFI_SUCCESS, 0, NULL);
  AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "ResetSystem(Cold) returned unexpectedly");
  return EFI_DEVICE_ERROR;
#endif
}
