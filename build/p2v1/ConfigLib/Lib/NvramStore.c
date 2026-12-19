/** @file
  Safety-gated NVRAM store backend for Dell Precision T5810 A34.
  Supports validated read, pre-change backup snapshot, in-memory staging,
  diff enumeration, SetVariable commit with readback verification, and rollback.
**/

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/T5810ConfigLib.h>

STATIC CONST CHAR16 *mStoreNames[T5810_STORE_COUNT] = {
  T5810_INTEL_SETUP_NAME,
  T5810_SETUP_NAME
};

STATIC CONST UINTN mStoreExpectedSizes[T5810_STORE_COUNT] = {
  T5810_INTEL_SETUP_SIZE,
  T5810_SETUP_SIZE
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

BOOLEAN
EFIAPI
T5810CanWriteNvram (
  IN  CONST T5810_HW_CAPS  *Caps,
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

#if T5810_OVMF_MOCK_BUILD == 1
  if (Caps->IsVirtualized && Caps->IsQemuTcgTestVm && IsLiveQemuTcgHypervisor ()) {
    return TRUE;
  }
  if (BlockReason != NULL) {
    *BlockReason = "OVMF mock write blocked outside QEMU TCG guest";
  }
  return FALSE;
#elif T5810_ALLOW_REAL_NVRAM_WRITE == 1
  if (!Caps->IsNativeDellT5810A34 || Caps->IsVirtualized) {
    if (BlockReason != NULL) {
      *BlockReason = "Real NVRAM write requires native Dell Precision T5810 A34";
    }
    return FALSE;
  }
  if (!Caps->LiveHardwareValidated) {
    if (BlockReason != NULL) {
      *BlockReason = "Live hardware capture & NVRAM backup not yet validated";
    }
    return FALSE;
  }
  return TRUE;
#else
  if (BlockReason != NULL) {
    *BlockReason = "Hard safety gate: T5810_ALLOW_REAL_NVRAM_WRITE == 0 (Phase 2 offline read-only)";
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
T5810StoreLoad (
  OUT T5810_STORE_SESSION  *Session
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
  Session->Stores[T5810_STORE_INTEL_SETUP].Original     = Session->IntelOriginal;
  Session->Stores[T5810_STORE_INTEL_SETUP].Staged       = Session->IntelStaged;
  Session->Stores[T5810_STORE_INTEL_SETUP].ExpectedSize = T5810_INTEL_SETUP_SIZE;

  Session->Stores[T5810_STORE_SETUP].Original           = Session->SetupOriginal;
  Session->Stores[T5810_STORE_SETUP].Staged             = Session->SetupStaged;
  Session->Stores[T5810_STORE_SETUP].ExpectedSize       = T5810_SETUP_SIZE;

  for (Idx = 0; Idx < T5810_STORE_COUNT; Idx++) {
    Size   = 0;
    Attr   = 0;
    Status = gRT->GetVariable (
                    (CHAR16 *)mStoreNames[Idx],
                    &gT5810SetupVarStoreGuid,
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
                    &gT5810SetupVarStoreGuid,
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
T5810StoreGetField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  T5810_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  )
{
  CONST T5810_FIELD_DESC  *Desc;

  Desc = T5810GetFieldDesc (FieldId);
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
T5810StoreGetOriginalField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  T5810_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  )
{
  CONST T5810_FIELD_DESC  *Desc;

  Desc = T5810GetFieldDesc (FieldId);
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
T5810StoreStageField (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     T5810_FIELD_ID       FieldId,
  IN     UINT32               Value,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  )
{
  CONST T5810_FIELD_DESC  *Desc;
  T5810_STORE_BUFFER      *Store;
  EFI_STATUS              Status;

  if (RejectReason != NULL) {
    *RejectReason = NULL;
  }

  Desc = T5810GetFieldDesc (FieldId);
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
  if ((Desc->Flags & T5810_FFLAG_READONLY_UI_GATE) != 0) {
    if (RejectReason != NULL) {
      *RejectReason = "Read-only firmware UI gate (SetupPrep-managed)";
    }
    return EFI_ACCESS_DENIED;
  }

  // Pre-DXE memory training overrides remain locked behind a verified pre-DXE recovery path.
  if ((Desc->Flags & T5810_FFLAG_PRE_DXE_MRC_RISK) != 0) {
    if (Caps == NULL || !Caps->PreDxeRecoveryVerified) {
      if (RejectReason != NULL) {
        *RejectReason = "Memory/MRC override locked until pre-DXE recovery path is verified";
      }
      return EFI_ACCESS_DENIED;
    }
  }

  // Xeon vs HEDT CB2 (0x0800 = unlimited ICC) gating.
  if ((Desc->Flags & T5810_FFLAG_XEON_HEDT_GATING) != 0) {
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
    T5810_CPU_ARCHETYPE  Arch = T5810ClassifyCpu (Caps);
    if ((Desc->Flags & T5810_FFLAG_REQUIRES_UNLOCKED_CPU) != 0 &&
        Arch != T5810_CPU_UNLOCKED_V3 && Arch != T5810_CPU_UNLOCKED_V4)
    {
      if (RejectReason != NULL) {
        *RejectReason = "Control requires unlocked CPU (MSR 0x194 OC bins > 0)";
      }
      return EFI_UNSUPPORTED;
    }
    if ((Desc->Flags & T5810_FFLAG_V3_TBU_CONDITIONAL) != 0 &&
        Arch == T5810_CPU_LOCKED_V4)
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
T5810StoreGetOcLockEnabled (
  IN  CONST T5810_STORE_SESSION  *Session,
  OUT BOOLEAN                    *LockEnabled
  )
{
  EFI_STATUS  Status;
  UINT32      Raw;

  if (LockEnabled == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Raw    = 0;
  Status = T5810StoreGetField (Session, T5810_FID_OC_LOCK, &Raw);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  // A34 QID 0xC75 (IntelSetup +0x1271) INVERTED polarity: 0 = Lock Enabled, 1 = Lock Disabled.
  *LockEnabled = (BOOLEAN)(Raw == 0U);
  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
T5810StoreStageOcLockEnabled (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     BOOLEAN              LockEnabled,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  )
{
  // Encode inverted polarity explicitly: TRUE (Lock Enabled) -> 0, FALSE (Lock Disabled) -> 1.
  UINT32  RawValue = LockEnabled ? 0U : 1U;

  return T5810StoreStageField (Session, Caps, T5810_FID_OC_LOCK, RawValue, RejectReason);
}

UINTN
EFIAPI
T5810StoreComputeDiff (
  IN  CONST T5810_STORE_SESSION  *Session,
  OUT T5810_FIELD_DIFF           *Diffs,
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
  for (Idx = 0; Idx < (UINTN)T5810_FID_COUNT; Idx++) {
    CONST T5810_FIELD_DESC  *Desc = &gT5810BoardProfile[Idx];
    if (!Session->Stores[Desc->Store].Loaded) {
      continue;
    }
    OldVal = 0;
    NewVal = 0;
    if (EFI_ERROR (T5810StoreGetOriginalField (Session, Desc->Id, &OldVal)) ||
        EFI_ERROR (T5810StoreGetField (Session, Desc->Id, &NewVal)))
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
  STATIC UINT8  VerifyBuf[T5810_INTEL_SETUP_SIZE];
  UINTN         VerifySize;
  UINT32        VerifyAttr;

  if (ExpectedSize > sizeof (VerifyBuf)) {
    return EFI_BAD_BUFFER_SIZE;
  }

  Status = gRT->SetVariable (
                  (CHAR16 *)Name,
                  &gT5810SetupVarStoreGuid,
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
                  &gT5810SetupVarStoreGuid,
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
T5810StoreCommit (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  )
{
  UINTN       Idx;
  EFI_STATUS  Status;

  if (Session == NULL || gRT == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  if (!T5810CanWriteNvram (Caps, BlockReason)) {
    return EFI_WRITE_PROTECTED;
  }

  for (Idx = 0; Idx < T5810_STORE_COUNT; Idx++) {
    T5810_STORE_BUFFER  *Store = &Session->Stores[Idx];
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
T5810StoreRollback (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     BOOLEAN              RestoreNvramIfCommitted
  )
{
  UINTN       Idx;
  EFI_STATUS  Status;

  if (Session == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  for (Idx = 0; Idx < T5810_STORE_COUNT; Idx++) {
    T5810_STORE_BUFFER  *Store = &Session->Stores[Idx];
    if (!Store->Loaded) {
      continue;
    }
    CopyMem (Store->Staged, Store->Original, Store->ExpectedSize);
    Store->Dirty = FALSE;

    if (RestoreNvramIfCommitted && Store->CommittedOnce) {
      if (!T5810CanWriteNvram (Caps, NULL)) {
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
