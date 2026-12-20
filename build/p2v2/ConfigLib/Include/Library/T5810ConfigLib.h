/** @file
  Public API for T5810ConfigLib:
    - Safety-gated IntelSetup / Setup NVRAM session (read, backup, stage, diff, commit, rollback)
    - Hardware-first gating & 6-state Requested-vs-Actual evaluator
    - Versioned CRC32-checked T5810ModConfig store, OC profiles & 2-failure Safe Mode watchdog

  Designed for direct linking by Phase 3 (T5810Gui.efi) and Phase 4 (T5810ModInitDxe).
**/

#ifndef T5810_CONFIG_LIB_H_
#define T5810_CONFIG_LIB_H_

#include <Uefi.h>
#include <T5810BuildFlags.h>
#include <T5810BoardProfile.h>
#include <T5810HwCaps.h>
#include <T5810ModConfig.h>

// Hard compile-time safety gate: real-hardware NVRAM writes remain DISABLED until
// physical T5810 probe capture, backups, and runtime policy validation exist.
#ifndef T5810_ALLOW_REAL_NVRAM_WRITE
#define T5810_ALLOW_REAL_NVRAM_WRITE  0
#endif

// Mock-only OVMF test switch (still requires runtime QEMU TCG hypervisor signature).
#ifndef T5810_OVMF_MOCK_BUILD
#define T5810_OVMF_MOCK_BUILD  0
#endif

extern EFI_GUID  gT5810SetupVarStoreGuid;
extern EFI_GUID  gT5810ModConfigGuid;

// Six-state Requested-vs-Actual evaluation model.
typedef enum {
  T5810_STATE_VERIFIED = 0,     // Requested == Committed == Live Hardware
  T5810_STATE_PENDING,          // Staged edit differs from committed NVRAM (or awaiting reboot)
  T5810_STATE_LOCKED,           // Locked by silicon fuse/MSR (e.g. MSR 0x194[20] or locked CPU) or pre-DXE gate
  T5810_STATE_MISMATCH,         // Committed NVRAM disagrees with observed live hardware state
  T5810_STATE_UNSUPPORTED,      // Capability absent on detected CPU/DIMM/PCIe hardware
  T5810_STATE_UNKNOWN           // Live hardware readback unavailable or field unverified
} T5810_FIELD_STATE;

typedef struct {
  T5810_FIELD_STATE  State;
  BOOLEAN            Editable;
  BOOLEAN            Hidden;
  BOOLEAN            UiGrayed;
  UINT32             StagedValue;
  UINT32             CommittedValue;
  UINT32             ActualValue;
  BOOLEAN            ActualValid;
  CONST CHAR8        *Reason;
} T5810_FIELD_EVAL;

typedef struct {
  T5810_FIELD_ID  FieldId;
  UINT32          OldValue;
  UINT32          NewValue;
} T5810_FIELD_DIFF;

typedef struct {
  BOOLEAN  Loaded;
  BOOLEAN  Dirty;
  BOOLEAN  CommittedOnce;
  UINT32   Attributes;
  UINTN    ExpectedSize;
  UINT8    *Original;
  UINT8    *Staged;
} T5810_STORE_BUFFER;

typedef struct {
  T5810_STORE_BUFFER  Stores[T5810_STORE_COUNT];
  UINT8               IntelOriginal[T5810_INTEL_SETUP_SIZE];
  UINT8               IntelStaged[T5810_INTEL_SETUP_SIZE];
  UINT8               SetupOriginal[T5810_SETUP_SIZE];
  UINT8               SetupStaged[T5810_SETUP_SIZE];
} T5810_STORE_SESSION;

// ---------------------------------------------------------------------------
// Safety Gate & Hardware Classification
// ---------------------------------------------------------------------------

BOOLEAN
EFIAPI
T5810CanWriteNvram (
  IN  CONST T5810_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  );

T5810_CPU_ARCHETYPE
EFIAPI
T5810ClassifyCpu (
  IN CONST T5810_HW_CAPS  *Caps
  );

CONST CHAR8 *
EFIAPI
T5810StateToString (
  IN T5810_FIELD_STATE  State
  );

CONST CHAR8 *
EFIAPI
T5810ArchetypeToString (
  IN T5810_CPU_ARCHETYPE  Arch
  );

CONST T5810_FIELD_DESC *
EFIAPI
T5810GetFieldDesc (
  IN T5810_FIELD_ID  FieldId
  );

// ---------------------------------------------------------------------------
// NVRAM Session: Read / Backup / Stage / Diff / Commit / Readback / Rollback
// ---------------------------------------------------------------------------

EFI_STATUS
EFIAPI
T5810StoreLoad (
  OUT T5810_STORE_SESSION  *Session
  );

EFI_STATUS
EFIAPI
T5810StoreGetField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  T5810_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  );

EFI_STATUS
EFIAPI
T5810StoreGetOriginalField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  T5810_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  );

EFI_STATUS
EFIAPI
T5810StoreStageField (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     T5810_FIELD_ID       FieldId,
  IN     UINT32               Value,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

// Explicit inverted-polarity helpers for IntelSetup +0x1271 (QID 0xC75):
//   LockEnabled == TRUE  -> raw NVRAM value 0 ("Enable" lock)
//   LockEnabled == FALSE -> raw NVRAM value 1 ("Disable" lock)
EFI_STATUS
EFIAPI
T5810StoreGetOcLockEnabled (
  IN  CONST T5810_STORE_SESSION  *Session,
  OUT BOOLEAN                    *LockEnabled
  );

EFI_STATUS
EFIAPI
T5810StoreStageOcLockEnabled (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     BOOLEAN              LockEnabled,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

UINTN
EFIAPI
T5810StoreComputeDiff (
  IN  CONST T5810_STORE_SESSION  *Session,
  OUT T5810_FIELD_DIFF           *Diffs,
  IN  UINTN                      MaxDiffs
  );

EFI_STATUS
EFIAPI
T5810StoreCommit (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  );

EFI_STATUS
EFIAPI
T5810StoreRollback (
  IN OUT T5810_STORE_SESSION  *Session,
  IN     CONST T5810_HW_CAPS  *Caps,
  IN     BOOLEAN              RestoreNvramIfCommitted
  );

// ---------------------------------------------------------------------------
// Hardware-First Gating & Requested-vs-Actual Evaluator
// ---------------------------------------------------------------------------

EFI_STATUS
EFIAPI
T5810EvaluateField (
  IN  CONST T5810_STORE_SESSION  *Session,
  IN  CONST T5810_HW_CAPS        *Caps,
  IN  T5810_FIELD_ID             FieldId,
  OUT T5810_FIELD_EVAL           *Eval
  );

// ---------------------------------------------------------------------------
// T5810ModConfig Store, OC Profiles & 2-Failure Safe Mode Watchdog
// ---------------------------------------------------------------------------

VOID
EFIAPI
T5810ModConfigInitDefaults (
  OUT T5810_MOD_CONFIG  *Cfg
  );

UINT32
EFIAPI
T5810ModConfigComputeCrc32 (
  IN CONST T5810_MOD_CONFIG  *Cfg
  );

BOOLEAN
EFIAPI
T5810ModConfigValidate (
  IN CONST T5810_MOD_CONFIG  *Cfg
  );

EFI_STATUS
EFIAPI
T5810ModConfigValidateProfile (
  IN  CONST T5810_OC_PROFILE  *Profile,
  IN  CONST T5810_HW_CAPS     *Caps,
  OUT CONST CHAR8             **RejectReason OPTIONAL
  );

EFI_STATUS
EFIAPI
T5810ModConfigLoad (
  OUT T5810_MOD_CONFIG  *Cfg,
  OUT BOOLEAN           *RecoveredFromDefault OPTIONAL
  );

EFI_STATUS
EFIAPI
T5810ModConfigSave (
  IN OUT T5810_MOD_CONFIG     *Cfg,
  IN     CONST T5810_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  );

EFI_STATUS
EFIAPI
T5810ModConfigSaveProfile (
  IN OUT T5810_MOD_CONFIG        *Cfg,
  IN     UINT8                   SlotIndex,
  IN     CONST T5810_OC_PROFILE  *Profile,
  IN     CONST T5810_HW_CAPS     *Caps,
  OUT    CONST CHAR8             **RejectReason OPTIONAL
  );

EFI_STATUS
EFIAPI
T5810ModConfigLoadProfile (
  IN OUT T5810_MOD_CONFIG     *Cfg,
  IN     UINT8                SlotIndex,
  IN     CONST T5810_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

VOID
EFIAPI
T5810ModConfigResetToSafe (
  IN OUT T5810_MOD_CONFIG  *Cfg
  );

EFI_STATUS
EFIAPI
T5810WatchdogBeginBoot (
  IN OUT T5810_MOD_CONFIG     *Cfg,
  IN     CONST T5810_HW_CAPS  *Caps,
  OUT    BOOLEAN              *ApplyCustomActions
  );

EFI_STATUS
EFIAPI
T5810WatchdogMarkBootSuccess (
  IN OUT T5810_MOD_CONFIG     *Cfg,
  IN     CONST T5810_HW_CAPS  *Caps
  );

EFI_STATUS
EFIAPI
T5810WatchdogClearSafeMode (
  IN OUT T5810_MOD_CONFIG     *Cfg,
  IN     CONST T5810_HW_CAPS  *Caps
  );

#endif // T5810_CONFIG_LIB_H_
