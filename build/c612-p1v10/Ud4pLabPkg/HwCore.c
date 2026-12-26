#include "Ud4pLab.h"

#include <Pi/PiFirmwareVolume.h>
#include <Pi/PiFirmwareFile.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/MpService.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>

UINT64 gUd4pPrevGp = 0;

#pragma pack(1)
typedef struct {
  UINT16 OffLow;
  UINT16 Selector;
  UINT8  Ist;
  UINT8  Attr;
  UINT16 OffMid;
  UINT32 OffHigh;
  UINT32 Zero;
} IDT64_GATE;
#pragma pack()

STATIC IDT64_GATE mPrivIdt[256];

STATIC CONST UINT32 mSnapMsrs[UD4P_MSR_COUNT] = {
  0x017, 0x08B, 0x0CE, 0x0E2, 0x150, 0x194, 0x198, 0x199,
  0x1A0, 0x1AC, 0x1AD, 0x1AE, 0x1AF, 0x610, 0x61E, 0x620, 0x690
};

STATIC CONST UINT8 mOcmbList[UD4P_OCMB_COUNT][3] = {
  { 0x01, 0x00, 0x00 },
  { 0x01, 0x01, 0x00 },
  { 0x01, 0x02, 0x00 },
  { 0x01, 0x03, 0x00 },
  { 0x10, 0x00, 0x00 },
  { 0x10, 0x02, 0x00 },
  { 0x10, 0x03, 0x00 },
  { 0x12, 0x00, 0x00 },
  { 0x14, 0x00, 0x00 },
  { 0x1C, 0x00, 0x00 }
};

#if UD4P_FIXTURE
/* Deterministic in-RAM simulation of a Broadwell-EP 0x406F1 in OVMF/QEMU */
STATIC UINT32 mSimUcodeRev = 0U;
STATIC UINT64 mSim1AC      = 0ULL;
STATIC UINT64 mSim1AD      = 0x2020202021222424ULL;
STATIC UINT64 mSim1AE      = 0x2020202020202020ULL;
STATIC UINT64 mSim1AF      = 0x1F1F1F1F1F1F1F1FULL;
STATIC UINT64 mSim198      = 0x0000000000001F00ULL;
STATIC UINT64 mSim199      = 0x0000000000002400ULL;
STATIC UINT64 mSim620      = 0x0000000000001414ULL;
STATIC UINT64 mSimE2       = 0x0000000000000003ULL;
STATIC UINT64 mSim690      = 0x0000000080008000ULL;
#endif

STATIC
BOOLEAN
BeginPrivateGp (
  OUT IA32_DESCRIPTOR  *SavedIdtr,
  OUT BOOLEAN          *SavedIrq
  )
{
  IA32_DESCRIPTOR  NewIdtr;
  UINTN            Bytes;
  UINT16           Cs;
  UINT64           Handler;

  *SavedIrq = SaveAndDisableInterrupts ();
  AsmReadIdtr (SavedIdtr);
  if (SavedIdtr->Base == 0 || SavedIdtr->Limit < (14 * sizeof (IDT64_GATE) - 1)) {
    SetInterruptState (*SavedIrq);
    return FALSE;
  }

  Bytes = (UINTN)SavedIdtr->Limit + 1U;
  if (Bytes > sizeof (mPrivIdt)) {
    Bytes = sizeof (mPrivIdt);
  }
  ZeroMem (mPrivIdt, sizeof (mPrivIdt));
  CopyMem (mPrivIdt, (CONST VOID *)(UINTN)SavedIdtr->Base, Bytes);

  gUd4pPrevGp = (UINT64)mPrivIdt[13].OffLow |
                LShiftU64 ((UINT64)mPrivIdt[13].OffMid, 16) |
                LShiftU64 ((UINT64)mPrivIdt[13].OffHigh, 32);

  Cs      = AsmReadCs ();
  Handler = (UINT64)(UINTN)Ud4pTrapGp;
  mPrivIdt[13].OffLow   = (UINT16)(Handler & 0xFFFFU);
  mPrivIdt[13].Selector = Cs;
  mPrivIdt[13].Ist      = 0;
  mPrivIdt[13].Attr     = 0x8E;
  mPrivIdt[13].OffMid   = (UINT16)(RShiftU64 (Handler, 16) & 0xFFFFU);
  mPrivIdt[13].OffHigh  = (UINT32)RShiftU64 (Handler, 32);
  mPrivIdt[13].Zero     = 0;

  NewIdtr.Base  = (UINTN)mPrivIdt;
  NewIdtr.Limit = (UINT16)(Bytes - 1U);
  AsmWriteIdtr (&NewIdtr);
  return TRUE;
}

STATIC
VOID
EndPrivateGp (
  IN CONST IA32_DESCRIPTOR  *SavedIdtr,
  IN BOOLEAN                SavedIrq
  )
{
  AsmWriteIdtr (SavedIdtr);
  SetInterruptState (SavedIrq);
}

BOOLEAN
Ud4pHwReadMsr (
  IN  UINT32  Msr,
  OUT UINT64  *Value
  )
{
  IA32_DESCRIPTOR  OldIdtr;
  BOOLEAN          Irq;
  BOOLEAN          Ok;

  if (Value == NULL) {
    return FALSE;
  }
  *Value = 0;

#if UD4P_FIXTURE
  if (Msr == 0x83F) {
    /* Fall through to real #GP self-test in QEMU! */
  } else {
    switch (Msr) {
      case 0x017: *Value = 0ULL; return TRUE;
      case 0x08B: *Value = LShiftU64 ((UINT64)mSimUcodeRev, 32); return TRUE;
      case 0x0CE: *Value = 0x20080C3BF2811A00ULL; return TRUE;
      case 0x0E2: *Value = mSimE2; return TRUE;
      case 0x150: *Value = 0x000002000000021CULL; return TRUE;
      case 0x194: *Value = 0ULL; return TRUE;
      case 0x198: *Value = mSim198; return TRUE;
      case 0x199: *Value = mSim199; return TRUE;
      case 0x1A0: *Value = 0x0000000000810089ULL; return TRUE;
      case 0x1AC: *Value = mSim1AC; return TRUE;
      case 0x1AD: *Value = mSim1AD; return TRUE;
      case 0x1AE: *Value = mSim1AE; return TRUE;
      case 0x1AF: *Value = mSim1AF; return TRUE;
      case 0x610: *Value = 0x005FFFD0005EEA82ULL; return TRUE;
      case 0x61E: return FALSE;
      case 0x620: *Value = mSim620; return TRUE;
      case 0x690: *Value = mSim690; return TRUE;
      default: break;
    }
  }
#endif

  if (!BeginPrivateGp (&OldIdtr, &Irq)) {
    return FALSE;
  }
  Ok = Ud4pReadMsrSafe (Msr, Value);
  EndPrivateGp (&OldIdtr, Irq);
  return Ok;
}

BOOLEAN
Ud4pHwWriteMsr (
  IN UINT32  Msr,
  IN UINT64  Value
  )
{
#if UD4P_FIXTURE
  switch (Msr) {
    case 0x08B:
      return (Value == 0);
    case 0x079:
      if ((Value & 0xFU) != 0 || Value == 0) {
        return FALSE;
      }
      mSimUcodeRev = UD4P_UCODE_REV;
      return TRUE;
    case 0x0E2:
      if ((mSimE2 & BIT15) != 0) {
        return FALSE;
      }
      mSimE2 = Value;
      return TRUE;
    case 0x199:
      mSim199 = Value;
      return TRUE;
    case 0x1AC:
      mSim1AC = Value;
      return TRUE;
    case 0x1AD:
      mSim1AD = Value;
      return TRUE;
    case 0x1AE:
      mSim1AE = Value;
      return TRUE;
    case 0x620: {
      UINT8 MaxReq = (UINT8)(Value & 0x7FU);
      UINT8 MinReq = (UINT8)((Value >> 8) & 0x7FU);
      if (MaxReq > 28U) {
        MaxReq = 28U;
      }
      mSim620 = ((UINT64)MinReq << 8) | (UINT64)MaxReq;
      return TRUE;
    }
    default:
      return FALSE;
  }
#else
  IA32_DESCRIPTOR  OldIdtr;
  BOOLEAN          Irq;
  BOOLEAN          Ok;

  if (!BeginPrivateGp (&OldIdtr, &Irq)) {
    return FALSE;
  }
  Ok = Ud4pWriteMsrSafe (Msr, Value);
  EndPrivateGp (&OldIdtr, Irq);
  return Ok;
#endif
}

#if !UD4P_FIXTURE
STATIC
BOOLEAN
HwMailboxReadCmd (
  IN UINT32  Low24
  )
{
  IA32_DESCRIPTOR  OldIdtr;
  BOOLEAN          Irq;
  BOOLEAN          Ok;

  if (!BeginPrivateGp (&OldIdtr, &Irq)) {
    return FALSE;
  }
  Ok = Ud4pMailboxReadCmdSafe (Low24);
  EndPrivateGp (&OldIdtr, Irq);
  return Ok;
}
#endif

BOOLEAN
Ud4pHwInitGuardSelfTest (
  VOID
  )
{
  UINT64  Dummy = 0xDEADBEEFULL;
  /* MSR 0x83F is guaranteed invalid on x86; a clean #GP recovery returns FALSE without halting. */
  return (BOOLEAN)(!Ud4pHwReadMsr (0x83F, &Dummy));
}

BOOLEAN
Ud4pHwReadUcodeRev (
  OUT UINT32  *Rev
  )
{
#if !UD4P_FIXTURE
  UINT64  Sign = 0;
#endif

  if (Rev == NULL) {
    return FALSE;
  }
  *Rev = 0;

#if UD4P_FIXTURE
  *Rev = mSimUcodeRev;
  return TRUE;
#else
  if (!Ud4pHwWriteMsr (0x08B, 0)) {
    return FALSE;
  }
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  if (!Ud4pHwReadMsr (0x08B, &Sign)) {
    return FALSE;
  }
  *Rev = (UINT32)RShiftU64 (Sign, 32);
  return TRUE;
#endif
}

STATIC
UINT32
MeasureBusyRatioX1000 (
  IN UINT8  BaseRatio
  )
{
  UINT64  A0, M0, A1, M1, T0, T1, dA, dM;
  volatile UINT64 Acc = 0x123456789ABCDEF0ULL;
  UINTN   I;

#if UD4P_FIXTURE
  (VOID)BaseRatio;
  (VOID)A0; (VOID)M0; (VOID)A1; (VOID)M1; (VOID)T0; (VOID)T1; (VOID)dA; (VOID)dM; (VOID)Acc; (VOID)I;
  return (mSimUcodeRev == 0 && (mSim1AC & BIT63) != 0) ? 31000U : 31000U;
#else
  if (BaseRatio == 0) {
    return 0;
  }
  if (!Ud4pHwReadMsr (0xE8, &A0) || !Ud4pHwReadMsr (0xE7, &M0)) {
    return 0;
  }
  T0 = Ud4pStamp ();
  /* ~15-25 ms tight scalar busy loop (bounded iterations) */
  for (I = 0; I < 600000U; I++) {
    Acc = Acc * 6364136223846793005ULL + 1442695040888963407ULL;
    Acc ^= Acc >> 27;
    if ((I & 0x3FFFU) == 0) {
      T1 = Ud4pStamp ();
      if (T1 > T0 && (T1 - T0) > 45000000ULL) {
        break;
      }
    }
  }
  if (!Ud4pHwReadMsr (0xE8, &A1) || !Ud4pHwReadMsr (0xE7, &M1)) {
    return 0;
  }
  if (A1 <= A0 || M1 <= M0) {
    return 0;
  }
  dA = A1 - A0;
  dM = M1 - M0;
  return (UINT32)DivU64x64Remainder (MultU64x32 (dA, (UINT32)BaseRatio * 1000U), dM, NULL);
#endif
}

STATIC
VOID
QueryOcMailbox (
  IN  UINT8          Cmd,
  IN  UINT8          Param1,
  IN  UINT8          Param2,
  OUT UD4P_OCMB_REC  *Rec
  )
{
  UINT64  Val = 0;
  UINT32  Low24;
  UINT16  Poll;

  ZeroMem (Rec, sizeof (*Rec));
  Rec->Cmd    = Cmd;
  Rec->Param1 = Param1;
  Rec->Param2 = Param2;

#if UD4P_FIXTURE
  Rec->Ok     = 1;
  Rec->Polls  = 1;
  Rec->Status = (mSimUcodeRev == 0) ? 0x02U : 0x02U;
  Rec->Data   = (Cmd == 0x01 && Param1 == 0) ? 0x0000021CU : 0U;
  Rec->Raw    = LShiftU64 ((UINT64)Rec->Status, 32) | (UINT64)Rec->Data;
  (VOID)Val; (VOID)Low24; (VOID)Poll;
  return;
#else
  if (!Ud4pHwReadMsr (0x150, &Val) || (Val & BIT63) != 0) {
    Rec->Status = 0xFF;
    return;
  }
  Low24 = (UINT32)Cmd | ((UINT32)Param1 << 8) | ((UINT32)Param2 << 16);
  if (!HwMailboxReadCmd (Low24)) {
    Rec->Status = 0xFE;
    return;
  }
  for (Poll = 1; Poll <= 1000U; Poll++) {
    if (!Ud4pHwReadMsr (0x150, &Val)) {
      Rec->Status = 0xFD;
      return;
    }
    if ((Val & BIT63) == 0) {
      Rec->Ok     = 1;
      Rec->Polls  = Poll;
      Rec->Raw    = Val;
      Rec->Data   = (UINT32)(Val & 0xFFFFFFFFULL);
      Rec->Status = (UINT8)(RShiftU64 (Val, 32) & 0xFFU);
      return;
    }
    CpuPause ();
  }
  Rec->Polls  = 1000U;
  Rec->Status = 0xFC;
#endif
}

VOID
Ud4pHwCaptureSnapshot (
  OUT UD4P_DXE_SNAPSHOT  *Snap,
  IN  BOOLEAN            RunMailbox
  )
{
  UINT32  Eax = 0, Ecx = 0;
  UINT64  Plat = 0, Ce = 0;
  UINT8   BaseRatio = 26;
  UINTN   I;

  ZeroMem (Snap, sizeof (*Snap));
  AsmCpuid (1, &Eax, NULL, &Ecx, NULL);
#if UD4P_FIXTURE
  Snap->Cpuid1Eax = UD4P_UCODE_CPUID;
  Snap->Cpuid1Ecx = Ecx;
#else
  Snap->Cpuid1Eax = Eax;
  Snap->Cpuid1Ecx = Ecx;
#endif
  Snap->Tsc = Ud4pStamp ();

  if (Ud4pHwReadMsr (0x017, &Plat)) {
    Snap->PlatformId = (UINT8)(RShiftU64 (Plat, 50) & 0x7U);
  }
  Ud4pHwReadUcodeRev (&Snap->UcodeRev);

  for (I = 0; I < UD4P_MSR_COUNT; I++) {
    Snap->Msrs[I].Msr = mSnapMsrs[I];
    Snap->Msrs[I].Valid = Ud4pHwReadMsr (mSnapMsrs[I], &Snap->Msrs[I].Value) ? 1U : 0U;
    if (mSnapMsrs[I] == 0x0CE && Snap->Msrs[I].Valid) {
      Ce = Snap->Msrs[I].Value;
      BaseRatio = (UINT8)((Ce >> 8) & 0xFFU);
    }
  }

  if (RunMailbox) {
    for (I = 0; I < UD4P_OCMB_COUNT; I++) {
      QueryOcMailbox (mOcmbList[I][0], mOcmbList[I][1], mOcmbList[I][2], &Snap->Ocmb[I]);
    }
  }

  Snap->BusyRatioX1000 = MeasureBusyRatioX1000 (BaseRatio);
  Snap->Valid = TRUE;
}

VOID
Ud4pHwRunSelectorTest (
  OUT UD4P_SEL_TEST  *Res
  )
{
  UINT64  Orig1AC = 0, Orig199 = 0, Orig1AD = 0, Ce = 0;
  UINT8   OneCore = 36, BaseRatio = 26;
  UINT64  Cur = 0;

  ZeroMem (Res, sizeof (*Res));
  Res->Ran = TRUE;
  if (!Ud4pHwReadMsr (0x1AC, &Orig1AC) || !Ud4pHwReadMsr (0x199, &Orig199)) {
    return;
  }
  Res->Before1AC = Orig1AC;
  if (Ud4pHwReadMsr (0x1AD, &Orig1AD) && (Orig1AD & 0xFFU) >= 12U) {
    OneCore = (UINT8)(Orig1AD & 0xFFU);
  }
  if (Ud4pHwReadMsr (0x0CE, &Ce) && ((Ce >> 8) & 0xFFU) != 0) {
    BaseRatio = (UINT8)((Ce >> 8) & 0xFFU);
  }

  Ud4pHwWriteMsr (0x199, LShiftU64 ((UINT64)OneCore, 8));
  Res->WriteOk = Ud4pHwWriteMsr (0x1AC, Orig1AC | BIT63);
  if (Res->WriteOk) {
    if (Ud4pHwReadMsr (0x1AC, &Res->After0ms1AC)) {
      Res->HeldAt0ms = (BOOLEAN)((Res->After0ms1AC & BIT63) != 0);
    }
    Res->BusyRatioX1000 = MeasureBusyRatioX1000 (BaseRatio);
    gBS->Stall (50000);
    if (Ud4pHwReadMsr (0x1AC, &Res->After50ms1AC)) {
      Res->HeldAt50ms = (BOOLEAN)((Res->After50ms1AC & BIT63) != 0);
    }
    Ud4pHwReadMsr (0x198, &Res->PerfStatus198);
    Ud4pHwReadMsr (0x690, &Res->LimitReasons690);
  }

  /* Restore original selector and BSP request */
  Ud4pHwWriteMsr (0x1AC, Orig1AC);
  Ud4pHwWriteMsr (0x199, Orig199);
  if (Ud4pHwReadMsr (0x1AC, &Cur) && Cur == Orig1AC) {
    Res->RestoredOk = TRUE;
  }
}

VOID
Ud4pHwRunUncoreTest (
  IN  UINT8             TargetMax,
  IN  BOOLEAN           RestoreAfter,
  OUT UD4P_UNCORE_TEST  *Res
  )
{
  UINT64  Orig = 0, NewVal;
  UINT8   MinRatio;

  ZeroMem (Res, sizeof (*Res));
  if (TargetMax < 12U || TargetMax > 40U) {
    return;
  }
  Res->Ran = TRUE;
  Res->RequestedMax = TargetMax;
  if (!Ud4pHwReadMsr (0x620, &Orig)) {
    return;
  }
  Res->Before620 = Orig;
  MinRatio = (UINT8)((Orig >> 8) & 0x7FU);
  if (MinRatio == 0 || MinRatio > TargetMax) {
    MinRatio = 12U;
  }
  NewVal = (Orig & ~0x7F7FULL) | ((UINT64)MinRatio << 8) | (UINT64)(TargetMax & 0x7FU);
  if (Ud4pHwWriteMsr (0x620, NewVal)) {
    Ud4pHwReadMsr (0x620, &Res->AfterWrite620);
    Res->ObservedMax = (UINT8)(Res->AfterWrite620 & 0x7FU);
  }
  if (RestoreAfter) {
    Ud4pHwWriteMsr (0x620, Orig);
  }
}

typedef struct {
  UINT8   AutoMode;
  UINT8   PkgLimit;
  BOOLEAN Updated;
  BOOLEAN Locked;
  UINT64  Before;
  UINT64  After;
} E2_JOB;

STATIC
VOID
EFIAPI
ApplyE2Worker (
  IN OUT VOID  *Arg
  )
{
  E2_JOB  *Job = (E2_JOB *)Arg;
  UINT64  Val = 0, Target;

  Job->Updated = FALSE;
  Job->Locked  = FALSE;
  if (!Ud4pHwReadMsr (0x0E2, &Val)) {
    return;
  }
  Job->Before = Val;
  Job->After  = Val;
  if ((Val & BIT15) != 0) {
    Job->Locked = TRUE;
    return;
  }
  Target = Val;
  if (Job->AutoMode == UD4P_E2_AUTO_OFF) {
    Target &= ~BIT16;
  } else if (Job->AutoMode == UD4P_E2_AUTO_ON) {
    Target |= BIT16;
  }
  if (Job->PkgLimit != UD4P_E2_PKG_KEEP) {
    Target = (Target & ~0x7ULL) | (UINT64)(Job->PkgLimit & 0x7U);
  }
  if (Target == Val) {
    Job->Updated = TRUE;
    return;
  }
  if (Ud4pHwWriteMsr (0x0E2, Target) && Ud4pHwReadMsr (0x0E2, &Job->After)) {
    Job->Updated = TRUE;
  }
}

VOID
Ud4pHwApplyE2Policy (
  IN  UINT8         AutoMode,
  IN  UINT8         PkgLimit,
  OUT UD4P_E2_TEST  *Res
  )
{
  EFI_MP_SERVICES_PROTOCOL   *Mp = NULL;
  EFI_PROCESSOR_INFORMATION  Info;
  UINTN                      Total = 1, Enabled = 1, Bsp = 0, I, Cpu;
  E2_JOB                     Job;

  ZeroMem (Res, sizeof (*Res));
  if (AutoMode == UD4P_E2_AUTO_KEEP && PkgLimit == UD4P_E2_PKG_KEEP) {
    return;
  }
  Res->Ran = TRUE;

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp))) {
    ZeroMem (&Job, sizeof (Job));
    Job.AutoMode = AutoMode;
    Job.PkgLimit = PkgLimit;
    ApplyE2Worker (&Job);
    Res->ThreadsVisited = 1;
    Res->ThreadsUpdated = Job.Updated ? 1 : 0;
    Res->ThreadsLocked  = Job.Locked ? 1 : 0;
    Res->BeforeE2       = Job.Before;
    Res->AfterE2        = Job.After;
    return;
  }

  for (I = 0; I < Total; I++) {
    Cpu = (I == 0) ? Bsp : ((I <= Bsp) ? (I - 1) : I);
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
        (Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0) {
      continue;
    }
    ZeroMem (&Job, sizeof (Job));
    Job.AutoMode = AutoMode;
    Job.PkgLimit = PkgLimit;
    if (Cpu == Bsp) {
      ApplyE2Worker (&Job);
    } else {
      if (EFI_ERROR (Mp->StartupThisAP (Mp, ApplyE2Worker, Cpu, NULL, 1000000, &Job, NULL))) {
        continue;
      }
    }
    if (Res->ThreadsVisited == 0) {
      Res->BeforeE2 = Job.Before;
      Res->AfterE2  = Job.After;
    }
    Res->ThreadsVisited++;
    if (Job.Updated) {
      Res->ThreadsUpdated++;
    }
    if (Job.Locked) {
      Res->ThreadsLocked++;
    }
  }
}

/* Locate and cryptographically/structurally validate the dedicated DXE 0x406F1 RAW FFS */
STATIC
UINT8 *
LoadAndVerifyUcodeFromFv (
  IN  UINT8               PlatformId,
  OUT UD4P_UCODE_STATUS   *St
  )
{
  EFI_HANDLE                     *Handles = NULL;
  UINTN                          Count = 0, I, Size;
  EFI_FIRMWARE_VOLUME2_PROTOCOL  *Fv;
  VOID                           *Data;
  UINT32                         Auth = 0, Crc = 0;
  CONST UD4P_INTEL_UCODE_HDR     *Hdr;
  UINT8                          *Aligned = NULL;

#if UD4P_FIXTURE
  (VOID)PlatformId; (VOID)Handles; (VOID)Count; (VOID)I; (VOID)Size;
  (VOID)Fv; (VOID)Data; (VOID)Auth; (VOID)Crc; (VOID)Hdr;
  St->PatchFound    = TRUE;
  St->PatchVerified = TRUE;
  Aligned = AllocatePages (EFI_SIZE_TO_PAGES (UD4P_UCODE_SIZE));
  if (Aligned != NULL) {
    ZeroMem (Aligned, UD4P_UCODE_SIZE);
  }
  return Aligned;
#else
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid,
                                          NULL, &Count, &Handles))) {
    AsciiSPrint (St->StatusText, sizeof (St->StatusText), "FV2 protocol unavailable");
    return NULL;
  }

  for (I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiFirmwareVolume2ProtocolGuid, (VOID **)&Fv)) ||
        Fv->ReadSection == NULL) {
      continue;
    }
    Data = NULL;
    Size = 0;
    Auth = 0;
    if (EFI_ERROR (Fv->ReadSection (Fv, &gUd4pUcodeFfsGuid, EFI_SECTION_RAW, 0, &Data, &Size, &Auth))) {
      continue;
    }
    St->PatchFound = TRUE;
    Hdr = (CONST UD4P_INTEL_UCODE_HDR *)Data;
    if (Data != NULL &&
        (Auth & EFI_AUTH_STATUS_TEST_FAILED) == 0 &&
        Size == UD4P_UCODE_SIZE &&
        Hdr->HeaderVersion == 1U &&
        Hdr->LoaderRevision == 1U &&
        Hdr->ProcessorSignature == UD4P_UCODE_CPUID &&
        Hdr->UpdateRevision == UD4P_UCODE_REV &&
        Hdr->TotalSize == UD4P_UCODE_SIZE &&
        Hdr->DataSize == (UD4P_UCODE_SIZE - sizeof (UD4P_INTEL_UCODE_HDR)) &&
        (Hdr->ProcessorFlags & (1U << (PlatformId & 7U))) != 0 &&
        CalculateSum32 ((CONST UINT32 *)Data, Size) == 0 &&
        !EFI_ERROR (gBS->CalculateCrc32 (Data, Size, &Crc)) &&
        Crc == UD4P_UCODE_CRC32) {
      St->PatchVerified = TRUE;
      Aligned = AllocatePages (EFI_SIZE_TO_PAGES (Size));
      if (Aligned != NULL) {
        CopyMem (Aligned, Data, Size);
      }
    } else {
      AsciiSPrint (St->StatusText, sizeof (St->StatusText),
                   "uCode verify failed (sz=%u crc=%08X)", (UINT32)Size, Crc);
    }
    if (Data != NULL) {
      FreePool (Data);
    }
    break;
  }
  FreePool (Handles);
  if (!St->PatchFound) {
    AsciiSPrint (St->StatusText, sizeof (St->StatusText), "uCode FFS 5A4F6F10 not found");
  }
  return Aligned;
#endif
}

typedef struct {
  CONST UINT8  *Payload;
  UINT32       Rev;
  BOOLEAN      Passed;
} UCODE_JOB;

STATIC
VOID
EFIAPI
LoadUcodeWorker (
  IN OUT VOID  *Arg
  )
{
  UCODE_JOB  *Job = (UCODE_JOB *)Arg;
  UINT32     Rev = 0;

  Job->Passed = FALSE;
  if (!Ud4pHwReadUcodeRev (&Rev)) {
    return;
  }
  if (Rev < UD4P_UCODE_REV) {
    if (((UINTN)Job->Payload & 0xFU) != 0) {
      return;
    }
    if (!Ud4pHwWriteMsr (0x079, (UINT64)(UINTN)Job->Payload)) {
      return;
    }
    if (!Ud4pHwReadUcodeRev (&Rev)) {
      return;
    }
  }
  Job->Rev    = Rev;
  Job->Passed = (BOOLEAN)(Rev >= UD4P_UCODE_REV);
}

VOID
Ud4pHwLoadMicrocodeAllThreads (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_MP_SERVICES_PROTOCOL   *Mp = NULL;
  EFI_PROCESSOR_INFORMATION  Info;
  UINTN                      Total = 1, Enabled = 1, Bsp = 0, I, Cpu;
  UINT8                      *Aligned;
  UCODE_JOB                  Job;
  UINT32                     Passed = 0;
  UINT32                     Visited = 0;

  ZeroMem (&Ctx->Ucode, sizeof (Ctx->Ucode));
  Ctx->Ucode.Attempted = TRUE;

  if (!Ctx->Is406F1) {
    AsciiSPrint (Ctx->Ucode.StatusText, sizeof (Ctx->Ucode.StatusText), "Skipped: CPU is not 0x406F1");
    return;
  }

  Aligned = LoadAndVerifyUcodeFromFv (Ctx->SnapRev0.PlatformId, &Ctx->Ucode);
  if (Aligned == NULL) {
    return;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp))) {
    ZeroMem (&Job, sizeof (Job));
    Job.Payload = Aligned + sizeof (UD4P_INTEL_UCODE_HDR);
    LoadUcodeWorker (&Job);
    Visited = 1;
    Passed  = Job.Passed ? 1 : 0;
    Ctx->Ucode.FinalBspRev = Job.Rev;
  } else {
    for (I = 0; I < Total; I++) {
      Cpu = (I == 0) ? Bsp : ((I <= Bsp) ? (I - 1) : I);
      if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
          (Info.StatusFlag & PROCESSOR_ENABLED_BIT) == 0) {
        continue;
      }
      ZeroMem (&Job, sizeof (Job));
      Job.Payload = Aligned + sizeof (UD4P_INTEL_UCODE_HDR);
      if (Cpu == Bsp) {
        LoadUcodeWorker (&Job);
        Ctx->Ucode.FinalBspRev = Job.Rev;
      } else {
        if (EFI_ERROR (Mp->StartupThisAP (Mp, LoadUcodeWorker, Cpu, NULL, 1000000, &Job, NULL))) {
          Visited++;
          continue;
        }
      }
      Visited++;
      if (Job.Passed) {
        Passed++;
      }
    }
  }

  FreePages (Aligned, EFI_SIZE_TO_PAGES (UD4P_UCODE_SIZE));
  Ctx->Ucode.TotalThreads  = Visited;
  Ctx->Ucode.LoadedThreads = Passed;
  Ctx->Ucode.Succeeded     = (BOOLEAN)(Visited > 0 && Passed == Visited);
  if (Ctx->Ucode.Succeeded) {
    AsciiSPrint (Ctx->Ucode.StatusText, sizeof (Ctx->Ucode.StatusText),
                 "Loaded 0x%08X (%u/%u LPs)", Ctx->Ucode.FinalBspRev, Passed, Visited);
  } else {
    AsciiSPrint (Ctx->Ucode.StatusText, sizeof (Ctx->Ucode.StatusText),
                 "Partial/Fail 0x%08X (%u/%u LPs)", Ctx->Ucode.FinalBspRev, Passed, Visited);
  }
}

CONST UD4P_MSR_REC *
Ud4pFindMsr (
  IN CONST UD4P_DXE_SNAPSHOT  *Snap,
  IN UINT32                   Msr
  )
{
  UINTN  I;
  for (I = 0; I < UD4P_MSR_COUNT; I++) {
    if (Snap->Msrs[I].Msr == Msr) {
      return &Snap->Msrs[I];
    }
  }
  return NULL;
}

CONST V4_PEI_MSR_ENTRY *
Ud4pFindPeiMsr (
  IN CONST V4_PEI_SNAPSHOT  *Snap,
  IN UINT32                 Msr
  )
{
  UINTN  I;
  for (I = 0; I < V4_PEI_MSR_COUNT; I++) {
    if (Snap->Msrs[I].Msr == Msr) {
      return &Snap->Msrs[I];
    }
  }
  return NULL;
}
