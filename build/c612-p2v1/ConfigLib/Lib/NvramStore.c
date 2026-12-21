/** @file
  Safety-gated NVRAM store backend for Dell Precision C612 A34.
  Supports validated read, pre-change backup snapshot, in-memory staging,
  diff enumeration, SetVariable commit with readback verification, and rollback.
**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/C612ConfigLib.h>

STATIC CONST CHAR16 *mStoreNames[C612_STORE_COUNT] = {
  C612_INTEL_SETUP_NAME,
  C612_SETUP_NAME
};

STATIC CONST UINTN mStoreExpectedSizes[C612_STORE_COUNT] = {
  C612_INTEL_SETUP_SIZE,
  C612_SETUP_SIZE
};

STATIC
BOOLEAN
IsLiveQemuTcgHypervisor (
  VOID
  )
{
  UINT32  RegB;
  UINT32  RegC;
  UINT32  RegD;

  RegB = 0;
  RegC = 0;
  RegD = 0;
  AsmCpuid (1, NULL, NULL, &RegC, NULL);
  if ((RegC & BIT31) == 0) {
    return FALSE;
  }
  AsmCpuid (0x40000000, NULL, &RegB, &RegC, &RegD);
  // "TCGTCGTCGTCG"
  return (BOOLEAN)(RegB == 0x54474354U && RegC == 0x43544743U && RegD == 0x47435447U);
}

BOOLEAN EFIAPI C612CanReadConfig (VOID)
{
#if C612_OVMF_MOCK_BUILD
  if (IsLiveQemuTcgHypervisor ()) {
    return TRUE;
  }
#endif
  return C612NativeBoard ();
}

BOOLEAN
EFIAPI
C612CanWriteNvram (
  IN  CONST C612_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  )
{
  if (BlockReason != NULL) {
    *BlockReason = NULL;
  }

  if (Caps == NULL) {
    if (BlockReason != NULL) {
      *BlockReason = "NULL hardware capability context";
    }
    return FALSE;
  }

#if C612_OVMF_MOCK_BUILD == 1
  if (Caps->IsVirtualized && Caps->IsQemuTcgTestVm && IsLiveQemuTcgHypervisor ()) {
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "OVMF mock write blocked outside QEMU TCG guest";
  }
  return FALSE;
#else
  if (BlockReason != NULL) {
    *BlockReason = "Hard safety gate: C612_ALLOW_REAL_NVRAM_WRITE == 0 (Phase 2 offline read-only)";
  }
  return FALSE;
#endif
}

STATIC
EFI_STATUS
ReadRawFromBuffer (
  IN  CONST UINT8  *Buf,
  IN  UINTN        BufSize,
  IN  UINT16       Offset,
  IN  UINT8        ByteWidth,
  OUT UINT32       *Value
  )
{
  UINT32  Tmp;

  if (Buf == NULL || Value == NULL || ByteWidth == 0 || ByteWidth > 4) {
    return EFI_INVALID_PARAMETER;
  }
  if ((UINTN)Offset + (UINTN)ByteWidth > BufSize) {
    return EFI_BAD_BUFFER_SIZE;
  }

  Tmp = 0;
  CopyMem (&Tmp, Buf + Offset, ByteWidth);
  *Value = Tmp;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
WriteRawToBuffer (
  IN OUT UINT8   *Buf,
  IN     UINTN   BufSize,
  IN     UINT16  Offset,
  IN     UINT8   ByteWidth,
  IN     UINT32  Value
  )
{
  if (Buf == NULL || ByteWidth == 0 || ByteWidth > 4) {
    return EFI_INVALID_PARAMETER;
  }
  if ((UINTN)Offset + (UINTN)ByteWidth > BufSize) {
    return EFI_BAD_BUFFER_SIZE;
  }

  CopyMem (Buf + Offset, &Value, ByteWidth);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612StoreLoad (
  OUT C612_STORE_SESSION  *Session
  )
{
  UINTN       Idx;
  EFI_STATUS  Status;
  UINTN       Size;
  UINT32      Attr;

  if (Session == NULL || gRT == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (Session, sizeof (*Session));
  if (!C612CanReadConfig ()) {
    return EFI_UNSUPPORTED;
  }
  Session->Stores[C612_STORE_INTEL_SETUP].Original     = Session->IntelOriginal;
  Session->Stores[C612_STORE_INTEL_SETUP].Staged       = Session->IntelStaged;
  Session->Stores[C612_STORE_INTEL_SETUP].ExpectedSize = C612_INTEL_SETUP_SIZE;

  Session->Stores[C612_STORE_SETUP].Original           = Session->SetupOriginal;
  Session->Stores[C612_STORE_SETUP].Staged             = Session->SetupStaged;
  Session->Stores[C612_STORE_SETUP].ExpectedSize       = C612_SETUP_SIZE;

  for (Idx = 0; Idx < C612_STORE_COUNT; Idx++) {
    Size   = 0;
    Attr   = 0;
    Status = gRT->GetVariable (
                    (CHAR16 *)mStoreNames[Idx],
                    &gC612SetupVarStoreGuid,
                    &Attr,
                    &Size,
                    NULL
                    );
    if (Status != EFI_BUFFER_TOO_SMALL) {
      return (Status == EFI_SUCCESS) ? EFI_DEVICE_ERROR : Status;
    }
    if (Size != mStoreExpectedSizes[Idx]) {
      return EFI_BAD_BUFFER_SIZE;
    }

    Status = gRT->GetVariable (
                    (CHAR16 *)mStoreNames[Idx],
                    &gC612SetupVarStoreGuid,
                    &Attr,
                    &Size,
                    Session->Stores[Idx].Original
                    );
    if (EFI_ERROR (Status)) {
      return Status;
    }
    if (Size != mStoreExpectedSizes[Idx]) {
      return EFI_BAD_BUFFER_SIZE;
    }

    CopyMem (
      Session->Stores[Idx].Staged,
      Session->Stores[Idx].Original,
      mStoreExpectedSizes[Idx]
      );
    Session->Stores[Idx].Attributes = Attr;
    Session->Stores[Idx].Loaded     = TRUE;
    Session->Stores[Idx].Dirty      = FALSE;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612StoreGetField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  C612_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  )
{
  CONST C612_FIELD_DESC  *Desc;

  Desc = C612GetFieldDesc (FieldId);
  if (Session == NULL || Desc == NULL || Value == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (!Session->Stores[Desc->Store].Loaded) {
    return EFI_NOT_READY;
  }

  return ReadRawFromBuffer (
           Session->Stores[Desc->Store].Staged,
           Session->Stores[Desc->Store].ExpectedSize,
           Desc->Offset,
           Desc->ByteWidth,
           Value
           );
}

EFI_STATUS
EFIAPI
C612StoreGetOriginalField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  C612_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  )
{
  CONST C612_FIELD_DESC  *Desc;

  Desc = C612GetFieldDesc (FieldId);
  if (Session == NULL || Desc == NULL || Value == NULL) {
    return EFI_INVALID_PARAMETER;
  }
  if (!Session->Stores[Desc->Store].Loaded) {
    return EFI_NOT_READY;
  }

  return ReadRawFromBuffer (
           Session->Stores[Desc->Store].Original,
           Session->Stores[Desc->Store].ExpectedSize,
           Desc->Offset,
           Desc->ByteWidth,
           Value
           );
}

EFI_STATUS
EFIAPI
C612StoreStageField (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     C612_FIELD_ID       FieldId,
  IN     UINT32               Value,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  )
{
  CONST C612_FIELD_DESC  *Desc;
  C612_STORE_BUFFER      *Store;
  EFI_STATUS              Status;

  if (RejectReason != NULL) {
    *RejectReason = NULL;
  }

  Desc = C612GetFieldDesc (FieldId);
  if (Session == NULL || Desc == NULL) {
    if (RejectReason != NULL) {
      *RejectReason = "Invalid session or field ID";
    }
    return EFI_INVALID_PARAMETER;
  }

  Store = &Session->Stores[Desc->Store];
  if (!Store->Loaded) {
    if (RejectReason != NULL) {
      *RejectReason = "VarStore not loaded";
    }
    return EFI_NOT_READY;
  }

  // Never mutate firmware-populated UI gates (e.g., Setup +0x70 QID 0x2AD).
  if ((Desc->Flags & C612_FFLAG_READONLY_UI_GATE) != 0) {
    if (RejectReason != NULL) {
      *RejectReason = "Read-only firmware reference";
    }
    return EFI_ACCESS_DENIED;
  }

  // Pre-DXE memory training overrides remain locked behind a verified pre-DXE recovery path.
  if ((Desc->Flags & C612_FFLAG_PRE_DXE_MRC_RISK) != 0) {
    if (Caps == NULL || !Caps->PreDxeRecoveryVerified) {
      if (RejectReason != NULL) {
        *RejectReason = "Memory/MRC override locked until pre-DXE recovery path is verified";
      }
      return EFI_ACCESS_DENIED;
    }
  }

  // Xeon vs HEDT CB2 (0x0800 = unlimited ICC) gating.
  if ((Desc->Flags & C612_FFLAG_XEON_HEDT_GATING) != 0) {
    if (Caps != NULL && Caps->IsXeonSku && Value >= 0x0800U) {
      if (RejectReason != NULL) {
        *RejectReason = "CB2 0x0800 (unlimited ICC) is HEDT-only; blocked on Xeon";
      }
      return EFI_UNSUPPORTED;
    }
  }

  // IFR architectural bounds check.
  if (Value < Desc->IfrMin || Value > Desc->IfrMax) {
    if (RejectReason != NULL) {
      *RejectReason = "Value outside A34 IFR Min..Max bounds";
    }
    return EFI_INVALID_PARAMETER;
  }

  // Hard safety clamp check (voltages, power, ratios, current).
  if (Value < Desc->SafeMin || Value > Desc->SafeMax) {
    if (RejectReason != NULL) {
      *RejectReason = "Value rejected by hard safety clamp (SafeMin..SafeMax)";
    }
    return EFI_INVALID_PARAMETER;
  }

  // CPU archetype gating check if hardware caps are supplied.
  if (Caps != NULL) {
    C612_CPU_ARCHETYPE  Arch = C612ClassifyCpu (Caps);
    if ((Desc->Flags & C612_FFLAG_REQUIRES_UNLOCKED_CPU) != 0 &&
        Arch != C612_CPU_UNLOCKED_V3 && Arch != C612_CPU_UNLOCKED_V4)
    {
      if (RejectReason != NULL) {
        *RejectReason = "Control requires unlocked CPU (MSR 0x194 OC bins > 0)";
      }
      return EFI_UNSUPPORTED;
    }
    if ((Desc->Flags & C612_FFLAG_V3_TBU_CONDITIONAL) != 0 &&
        Arch == C612_CPU_LOCKED_V4)
    {
      if (RejectReason != NULL) {
        *RejectReason = "Control locked/unsupported on locked Broadwell-EP v4";
      }
      return EFI_UNSUPPORTED;
    }
  }

  Status = WriteRawToBuffer (
             Store->Staged,
             Store->ExpectedSize,
             Desc->Offset,
             Desc->ByteWidth,
             Value
             );
  if (!EFI_ERROR (Status)) {
    Store->Dirty = (BOOLEAN)(CompareMem (Store->Original, Store->Staged, Store->ExpectedSize) != 0);
  }
  return Status;
}

EFI_STATUS
EFIAPI
C612StoreGetOcLockEnabled (
  IN  CONST C612_STORE_SESSION  *Session,
  OUT BOOLEAN                    *LockEnabled
  )
{
  EFI_STATUS  Status;
  UINT32      Raw;

  if (LockEnabled == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Raw    = 0;
  Status = C612StoreGetField (Session, C612_FID_OC_LOCK, &Raw);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // A34 QID 0xC75 (IntelSetup +0x1271) INVERTED polarity: 0 = Lock Enabled, 1 = Lock Disabled.
  *LockEnabled = (BOOLEAN)(Raw == 0U);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612StoreStageOcLockEnabled (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     BOOLEAN              LockEnabled,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  )
{
  // Encode inverted polarity explicitly: TRUE (Lock Enabled) -> 0, FALSE (Lock Disabled) -> 1.
  UINT32  RawValue = LockEnabled ? 0U : 1U;

  return C612StoreStageField (Session, Caps, C612_FID_OC_LOCK, RawValue, RejectReason);
}

UINTN
EFIAPI
C612StoreComputeDiff (
  IN  CONST C612_STORE_SESSION  *Session,
  OUT C612_FIELD_DIFF           *Diffs,
  IN  UINTN                      MaxDiffs
  )
{
  UINTN   Idx;
  UINTN   Count;
  UINT32  OldVal;
  UINT32  NewVal;

  if (Session == NULL) {
    return 0;
  }

  Count = 0;
  for (Idx = 0; Idx < (UINTN)C612_FID_COUNT; Idx++) {
    CONST C612_FIELD_DESC  *Desc = &gC612BoardProfile[Idx];
    if (!Session->Stores[Desc->Store].Loaded) {
      continue;
    }
    OldVal = 0;
    NewVal = 0;
    if (EFI_ERROR (C612StoreGetOriginalField (Session, Desc->Id, &OldVal)) ||
        EFI_ERROR (C612StoreGetField (Session, Desc->Id, &NewVal)))
    {
      continue;
    }
    if (OldVal != NewVal) {
      if (Diffs != NULL && Count < MaxDiffs) {
        Diffs[Count].FieldId  = Desc->Id;
        Diffs[Count].OldValue = OldVal;
        Diffs[Count].NewValue = NewVal;
      }
      Count++;
    }
  }

  return Count;
}

STATIC
EFI_STATUS
WriteAndVerifyStore (
  IN CONST CHAR16  *Name,
  IN UINT32        Attributes,
  IN CONST UINT8   *ExpectedData,
  IN UINTN         ExpectedSize
  )
{
  EFI_STATUS    Status;
  STATIC UINT8  VerifyBuf[C612_INTEL_SETUP_SIZE];
  UINTN         VerifySize;
  UINT32        VerifyAttr;

  if (ExpectedSize > sizeof (VerifyBuf)) {
    return EFI_BAD_BUFFER_SIZE;
  }

  Status = gRT->SetVariable (
                  (CHAR16 *)Name,
                  &gC612SetupVarStoreGuid,
                  Attributes,
                  ExpectedSize,
                  (VOID *)ExpectedData
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }

  VerifySize = ExpectedSize;
  VerifyAttr = 0;
  ZeroMem (VerifyBuf, ExpectedSize);
  Status = gRT->GetVariable (
                  (CHAR16 *)Name,
                  &gC612SetupVarStoreGuid,
                  &VerifyAttr,
                  &VerifySize,
                  VerifyBuf
                  );
  if (EFI_ERROR (Status)) {
    return Status;
  }
  if (VerifySize != ExpectedSize || CompareMem (VerifyBuf, ExpectedData, ExpectedSize) != 0) {
    return EFI_DEVICE_ERROR;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612StoreCommit (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  )
{
  UINTN       Idx;
  EFI_STATUS  Status;

  if (Session == NULL || gRT == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (!C612CanWriteNvram (Caps, BlockReason)) {
    return EFI_WRITE_PROTECTED;
  }

  for (Idx = 0; Idx < C612_STORE_COUNT; Idx++) {
    C612_STORE_BUFFER  *Store = &Session->Stores[Idx];
    if (!Store->Loaded || !Store->Dirty) {
      continue;
    }
    Status = WriteAndVerifyStore (
               mStoreNames[Idx],
               Store->Attributes,
               Store->Staged,
               Store->ExpectedSize
               );
    if (EFI_ERROR (Status)) {
      return Status;
    }
    Store->CommittedOnce = TRUE;
    Store->Dirty         = FALSE;
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
C612StoreRollback (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     BOOLEAN              RestoreNvramIfCommitted
  )
{
  UINTN       Idx;
  EFI_STATUS  Status;

  if (Session == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  for (Idx = 0; Idx < C612_STORE_COUNT; Idx++) {
    C612_STORE_BUFFER  *Store = &Session->Stores[Idx];
    if (!Store->Loaded) {
      continue;
    }
    CopyMem (Store->Staged, Store->Original, Store->ExpectedSize);
    Store->Dirty = FALSE;

    if (RestoreNvramIfCommitted && Store->CommittedOnce) {
      if (!C612CanWriteNvram (Caps, NULL)) {
        return EFI_WRITE_PROTECTED;
      }
      Status = WriteAndVerifyStore (
                 mStoreNames[Idx],
                 Store->Attributes,
                 Store->Original,
                 Store->ExpectedSize
                 );
      if (EFI_ERROR (Status)) {
        return Status;
      }
      Store->CommittedOnce = FALSE;
    }
  }

  return EFI_SUCCESS;
}
