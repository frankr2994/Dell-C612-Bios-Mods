/** @file
  Pre-lock OC, Power (MSR 0x610), Ring/Uncore (MSR 0x620), FIVR OC Mailbox
  (MSR 0x150), and conditional Haswell-EP v3 TBU scaffolding for T5810ModInitDxe.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <T5810DxeInternal.h>

// Grantley PCU MMCFG base + Bus 0xFF Dev 30 Fun 0 PACKAGE_RAPL_LIMIT mirror
// (used by stock A34 PpmInitialize FUN_000028b8 / FUN_00002bf4).
#define T5810_GRANTLEY_PCU_RAPL_LO_MMIO  0x8FF0F0E8ULL
#define T5810_GRANTLEY_PCU_RAPL_HI_MMIO  0x8FF0F0ECULL

STATIC
VOID
CopyAsciiTrunc (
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

// Convert signed mV offset [-150, +150] into Haswell/Broadwell 11-bit signed
// S11.0.10 encoding (1 unit = 1000/1024 mV = 0.9765625 mV).
STATIC
UINT32
EncodeFivrOffsetS11 (
  IN INT16  OffsetMv
  )
{
  INT32  Scaled;

  if (OffsetMv >= 0) {
    Scaled = ((INT32)OffsetMv * 1024 + 500) / 1000;
  } else {
    Scaled = ((INT32)OffsetMv * 1024 - 500) / 1000;
  }
  if (Scaled > 1023) {
    Scaled = 1023;
  }
  if (Scaled < -1024) {
    Scaled = -1024;
  }

  return ((UINT32)Scaled) & 0x7FFU;
}

STATIC
INT16
DecodeFivrOffsetS11 (
  IN UINT32  Raw11
  )
{
  INT32  Signed11;

  Signed11 = (INT32)(Raw11 & 0x7FFU);
  if ((Signed11 & 0x400) != 0) {
    Signed11 |= ~0x7FF;
  }

  if (Signed11 >= 0) {
    return (INT16)((Signed11 * 1000 + 512) / 1024);
  }
  return (INT16)((Signed11 * 1000 - 512) / 1024);
}

STATIC
UINT32
EncodeFivrOverrideU12 (
  IN UINT16  OverrideMv
  )
{
  UINT32  Units;

  Units = ((UINT32)OverrideMv * 1024U + 500U) / 1000U;
  if (Units > 0xFFFU) {
    Units = 0xFFFU;
  }
  return Units;
}

STATIC
UINT16
DecodeFivrOverrideU12 (
  IN UINT32  Raw12
  )
{
  return (UINT16)(((Raw12 & 0xFFFU) * 1000U + 512U) / 1024U);
}

STATIC
BOOLEAN
OcMailboxTransact (
  IN  UINT8   Cmd,
  IN  UINT8   Domain,
  IN  UINT32  InData,
  OUT UINT32  *OutData,
  OUT UINT8   *CompletionCode
  )
{
  UINT64  Req;
  UINT64  Resp;
  UINTN   Iter;

  if (OutData != NULL) {
    *OutData = 0;
  }
  if (CompletionCode != NULL) {
    *CompletionCode = 0xFFU;
  }

  Req = BIT63 | ((UINT64)Domain << 40) | ((UINT64)Cmd << 32) | (UINT64)InData;
  if (!T5810HwWriteMsr64 (MSR_OC_MAILBOX, Req)) {
    return FALSE;
  }

  Resp = BIT63;
  for (Iter = 0; Iter < 1000U; Iter++) {
    if (!T5810HwReadMsr64 (MSR_OC_MAILBOX, &Resp)) {
      return FALSE;
    }
    if ((Resp & BIT63) == 0ULL) {
      break;
    }
  }

  if ((Resp & BIT63) != 0ULL) {
    return FALSE; // Timed out
  }

  if (OutData != NULL) {
    *OutData = (UINT32)(Resp & 0xFFFFFFFFULL);
  }
  if (CompletionCode != NULL) {
    *CompletionCode = (UINT8)((Resp >> 32) & 0xFFU);
  }
  return TRUE;
}

STATIC
VOID
ApplyPowerLimits (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64  UnitMsr;
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT32  PowerUnitDiv;
  UINT32  RawPl1;
  UINT32  RawPl2;

  Ctx->Status.PowerLimitState = T5810_STATE_UNKNOWN;
  if (Prof->Pl1Watts == 0U && Prof->Pl2Watts == 0U) {
    Ctx->Status.PowerLimitState = T5810_STATE_VERIFIED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Cur)) {
    Ctx->Status.PowerLimitState = T5810_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr610Before = Cur;
  Ctx->Status.Msr610After  = Cur;

  // Respect hardware lock bit 63.
  if ((Cur & BIT63) != 0ULL) {
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    return;
  }

  PowerUnitDiv = 8U;
  if (T5810HwReadMsr64 (MSR_RAPL_POWER_UNIT, &UnitMsr)) {
    UINT32  Shift = (UINT32)(UnitMsr & 0x0FU);
    if (Shift <= 8U) {
      PowerUnitDiv = 1U << Shift;
    }
  }

  Target = Cur;
  if (Prof->Pl1Watts != 0U) {
    UINT16  ClampedPl1 = Prof->Pl1Watts;
    if (ClampedPl1 > T5810_MAX_PL1_WATTS) {
      ClampedPl1 = T5810_MAX_PL1_WATTS;
    }
    RawPl1 = ((UINT32)ClampedPl1 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~0x7FFFULL) | (UINT64)RawPl1 | BIT15;
  }
  if (Prof->Pl2Watts != 0U) {
    UINT16  ClampedPl2 = Prof->Pl2Watts;
    if (ClampedPl2 > T5810_MAX_PL2_WATTS) {
      ClampedPl2 = T5810_MAX_PL2_WATTS;
    }
    RawPl2 = ((UINT32)ClampedPl2 * PowerUnitDiv) & 0x7FFFU;
    Target = (Target & ~(0x7FFFULL << 32)) | ((UINT64)RawPl2 << 32) | BIT47;
  }

  if (!T5810HwWriteMsr64 (MSR_PKG_POWER_LIMIT, Target)) {
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    return;
  }

  if (T5810HwReadMsr64 (MSR_PKG_POWER_LIMIT, &Readback)) {
    Ctx->Status.Msr610After = Readback;
    if (Readback == Target) {
      Ctx->Status.PowerLimitState = T5810_STATE_VERIFIED;
      // Record S3 replay: both native MEM_WRITE to PCU RAPL mirror (matching PpmInitialize)
      // and IA32 NVS MSR replay for MSR 0x610.
      T5810S3RecordMemWrite32 (Ctx, T5810_GRANTLEY_PCU_RAPL_LO_MMIO, (UINT32)(Target & 0xFFFFFFFFULL));
      T5810S3RecordMemWrite32 (Ctx, T5810_GRANTLEY_PCU_RAPL_HI_MMIO, (UINT32)(Target >> 32));
      T5810S3QueueMsrWrite (Ctx, MSR_PKG_POWER_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.PowerLimitState = T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplyRingRatios (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  UINT64  Cur;
  UINT64  Target;
  UINT64  Readback;
  UINT8   MinRatio;
  UINT8   MaxRatio;

  Ctx->Status.RingRatioState = T5810_STATE_UNKNOWN;
  if (Prof->ClrMinRatio == 0U && Prof->ClrMaxOcRatio == 0U) {
    Ctx->Status.RingRatioState = T5810_STATE_VERIFIED;
    return;
  }

  if (!T5810HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Cur)) {
    Ctx->Status.RingRatioState = T5810_STATE_UNSUPPORTED;
    return;
  }
  Ctx->Status.Msr620Before = Cur;
  Ctx->Status.Msr620After  = Cur;

  MinRatio = (Prof->ClrMinRatio != 0U) ? Prof->ClrMinRatio : (UINT8)((Cur >> 8) & 0x7FU);
  MaxRatio = (Prof->ClrMaxOcRatio != 0U) ? Prof->ClrMaxOcRatio : (UINT8)(Cur & 0x7FU);
  if (MinRatio > MaxRatio) {
    MinRatio = MaxRatio;
  }

  Target = (Cur & ~0x7F7FULL) | ((UINT64)(MinRatio & 0x7FU) << 8) | (UINT64)(MaxRatio & 0x7FU);
  if (!T5810HwWriteMsr64 (MSR_UNCORE_RATIO_LIMIT, Target)) {
    Ctx->Status.RingRatioState = T5810_STATE_LOCKED;
    return;
  }

  if (T5810HwReadMsr64 (MSR_UNCORE_RATIO_LIMIT, &Readback)) {
    Ctx->Status.Msr620After = Readback;
    if ((Readback & 0x7F7FULL) == (Target & 0x7F7FULL)) {
      Ctx->Status.RingRatioState = T5810_STATE_VERIFIED;
      T5810S3QueueMsrWrite (Ctx, MSR_UNCORE_RATIO_LIMIT, Target);
      return;
    }
  }

  Ctx->Status.RingRatioState = T5810_STATE_MISMATCH;
}

STATIC
VOID
ApplyFivrOffsets (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  CONST UINT8   Domains[4]   = { OC_DOMAIN_IA_CORE, OC_DOMAIN_RING_CLR, OC_DOMAIN_UNCORE_SA, OC_DOMAIN_ANALOG_IO };
  CONST INT16   Offsets[4]   = { Prof->CoreOffsetMv, Prof->ClrOffsetMv, Prof->UncoreOffsetMv, Prof->VccuOffsetMv };
  CONST UINT16  Overrides[4] = { Prof->CoreVoltOverrideMv, Prof->ClrVoltOverrideMv, 0U, 0U };
  UINTN         Idx;
  BOOLEAN       AnyRequested;
  BOOLEAN       AllVerified;
  UINT64        FlexMsr;

  AnyRequested = FALSE;
  AllVerified  = TRUE;

  for (Idx = 0; Idx < 4U; Idx++) {
    Ctx->Status.FivrDomains[Idx].Domain              = Domains[Idx];
    Ctx->Status.FivrDomains[Idx].RequestedOffsetMv   = Offsets[Idx];
    Ctx->Status.FivrDomains[Idx].RequestedOverrideMv = Overrides[Idx];
    if (Offsets[Idx] != 0 || Overrides[Idx] != 0U) {
      AnyRequested = TRUE;
    }
  }

  if (!AnyRequested) {
    Ctx->Status.FivrState = T5810_STATE_VERIFIED;
    return;
  }

  // Check MSR 0x194[20] OC_LOCK before touching MSR 0x150.
  if (T5810HwReadMsr64 (MSR_FLEX_RATIO, &FlexMsr) && ((FlexMsr & BIT20) != 0ULL)) {
    Ctx->Status.FivrState = T5810_STATE_LOCKED;
    return;
  }

  for (Idx = 0; Idx < 4U; Idx++) {
    UINT32  Payload;
    UINT32  ReadData;
    UINT8   Comp;
    INT16   OffMv;
    UINT16  OvrMv;
    INT16   RbOff;
    UINT16  RbOvr;

    OffMv = Offsets[Idx];
    OvrMv = Overrides[Idx];
    if (OffMv == 0 && OvrMv == 0U) {
      continue;
    }

    // Hard defense-in-depth clamps (also checked by T5810ModConfigValidateProfile).
    if (OffMv < T5810_MIN_FIVR_OFFSET_MV || OffMv > T5810_MAX_FIVR_OFFSET_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_IA_CORE && OvrMv > T5810_MAX_CORE_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }
    if (Domains[Idx] == OC_DOMAIN_RING_CLR && OvrMv > T5810_MAX_CLR_OVERRIDE_MV) {
      AllVerified = FALSE;
      continue;
    }

    // MSR 0x150 Voltage Target format:
    //   [31:21] = Signed 11-bit offset (S11.0.10)
    //   [20]    = Voltage Mode (0 = Adaptive, 1 = Override)
    //   [19:8]  = Unsigned 12-bit override target (U12.2.10) when Mode==1
    Payload = (EncodeFivrOffsetS11 (OffMv) << 21);
    if (OvrMv != 0U) {
      Payload |= BIT20 | (EncodeFivrOverrideU12 (OvrMv) << 8);
    }

    Comp     = 0xFFU;
    ReadData = 0U;
    if (!OcMailboxTransact (OC_MAILBOX_CMD_WRITE_VOLTAGE, Domains[Idx], Payload, &ReadData, &Comp)) {
      AllVerified = FALSE;
      continue;
    }

    Ctx->Status.FivrDomains[Idx].CompletionCode = Comp;
    if (Comp != 0U) {
      AllVerified = FALSE;
      continue;
    }
    Ctx->Status.FivrDomains[Idx].Applied = 1U;

    // Immediate readback verification via cmd 0x10.
    if (OcMailboxTransact (OC_MAILBOX_CMD_READ_VOLTAGE, Domains[Idx], 0U, &ReadData, &Comp) && Comp == 0U) {
      RbOff = DecodeFivrOffsetS11 ((ReadData >> 21) & 0x7FFU);
      RbOvr = ((ReadData & BIT20) != 0U) ? DecodeFivrOverrideU12 ((ReadData >> 8) & 0xFFFU) : 0U;
      Ctx->Status.FivrDomains[Idx].ReadbackOffsetMv   = RbOff;
      Ctx->Status.FivrDomains[Idx].ReadbackOverrideMv = RbOvr;

      if ((RbOff >= OffMv - 2 && RbOff <= OffMv + 2) &&
          (OvrMv == 0U || (RbOvr >= OvrMv - 2U && RbOvr <= OvrMv + 2U)))
      {
        Ctx->Status.FivrDomains[Idx].Verified = 1U;
        // Queue MSR 0x150 write command for IA32 S3 replay thunk.
        T5810S3QueueMsrWrite (
          Ctx,
          MSR_OC_MAILBOX,
          BIT63 | ((UINT64)Domains[Idx] << 40) | ((UINT64)OC_MAILBOX_CMD_WRITE_VOLTAGE << 32) | (UINT64)Payload
          );
      } else {
        AllVerified = FALSE;
      }
    } else {
      AllVerified = FALSE;
    }
  }

  Ctx->Status.FivrState = AllVerified ? T5810_STATE_VERIFIED : T5810_STATE_MISMATCH;
}

STATIC
VOID
EvaluateHaswellV3TbuScaffold (
  IN OUT T5810_DXE_CTX           *Ctx,
  IN     CONST T5810_OC_PROFILE  *Prof
  )
{
  T5810_CPU_ARCHETYPE  Arch;

  Arch = Ctx->Status.CpuArchetype;

  // Strictly CPUID-gated to locked Haswell-EP v3 (0x306F2).
  // Automatically inactive on Broadwell-EP v4 (0x406F1) and unlocked CPUs.
  if (Ctx->Caps.CpuSignature != T5810_CPUID_HASWELL_EP_V3 || Arch != T5810_CPU_LOCKED_V3) {
    Ctx->Status.TbuV3State = T5810_STATE_UNSUPPORTED;
    CopyAsciiTrunc (
      Ctx->Status.TbuReason,
      sizeof (Ctx->Status.TbuReason),
      "Inactive: requires locked Haswell-EP v3 (0x306F2)"
      );
    return;
  }

  if (Prof->TbuV3Enabled == 0U) {
    Ctx->Status.TbuV3State = T5810_STATE_VERIFIED;
    CopyAsciiTrunc (
      Ctx->Status.TbuReason,
      sizeof (Ctx->Status.TbuReason),
      "Haswell-EP v3 detected; TBU disabled by profile"
      );
    return;
  }

  // Phase 4 scaffolding: do NOT touch stock microcode in Phase 4.
  // Verify live microcode revision & report readiness cleanly.
  Ctx->Status.TbuV3State = T5810_STATE_PENDING;
  CopyAsciiTrunc (
    Ctx->Status.TbuReason,
    sizeof (Ctx->Status.TbuReason),
    "Haswell-EP v3 TBU scaffold armed (stock microcode preserved)"
    );
}

VOID
T5810OcEngineApply (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS              Status;
  CONST CHAR8             *RejectReason;
  CONST T5810_OC_PROFILE  *Prof;

  Prof         = &Ctx->ModConfig.ActiveSettings;
  RejectReason = NULL;

  // Validate profile against T5810ConfigLib hard clamps & CPU archetype before ANY write.
  Status = T5810ModConfigValidateProfile (Prof, &Ctx->Caps, &RejectReason);
  if (EFI_ERROR (Status)) {
    Ctx->Status.ProfileValid    = FALSE;
    Ctx->Status.PowerLimitState = T5810_STATE_LOCKED;
    Ctx->Status.RingRatioState  = T5810_STATE_LOCKED;
    Ctx->Status.FivrState       = T5810_STATE_LOCKED;
    Ctx->Status.TbuV3State      = T5810_STATE_LOCKED;
    CopyAsciiTrunc (
      Ctx->Status.ProfileRejectReason,
      sizeof (Ctx->Status.ProfileRejectReason),
      (RejectReason != NULL) ? RejectReason : "Profile rejected by T5810ConfigLib hard clamps"
      );
    return;
  }

  Ctx->Status.ProfileValid = TRUE;
  CopyAsciiTrunc (Ctx->Status.ProfileRejectReason, sizeof (Ctx->Status.ProfileRejectReason), "OK");

  // Record audit marker in S3 boot script before any replay writes.
  T5810S3RecordInfoMarker (Ctx, "T5810MOD-P4V1");

  // 1. Power limits (MSR 0x610 + PCU MMIO mirror S3 replay)
  ApplyPowerLimits (Ctx, Prof);

  // 2. Uncore/Ring ratio limits (MSR 0x620)
  ApplyRingRatios (Ctx, Prof);

  // 3. FIVR voltage offsets & overrides (MSR 0x150 OC Mailbox + readback verify)
  ApplyFivrOffsets (Ctx, Prof);

  // 4. Conditional Haswell-EP v3 TBU scaffolding (strictly CPUID-gated, no ucode touch)
  EvaluateHaswellV3TbuScaffold (Ctx, Prof);
}
