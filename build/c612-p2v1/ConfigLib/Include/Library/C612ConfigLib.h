/** @file
  Public API for C612ConfigLib:
    - Safety-gated IntelSetup / Setup NVRAM session (read, backup, stage, diff, commit, rollback)
    - Hardware-first gating & 6-state Requested-vs-Actual evaluator
    - Versioned CRC32-checked C612ModConfig store, OC profiles & 2-failure Safe Mode watchdog

  Designed for direct linking by Phase 3 (C612Gui.efi) and Phase 4 (C612ModInitDxe).
**/

#ifndef C612_CONFIG_LIB_H_
#define C612_CONFIG_LIB_H_

#include <Uefi.h>
#include <Protocol/Smbios.h>
#include <C612BuildFlags.h>
#include <C612BoardProfile.h>
#include <C612HwCaps.h>
#include <C612ModConfig.h>

// Hard compile-time safety gate: real-hardware NVRAM writes remain DISABLED until
// physical C612 probe capture, backups, and runtime policy validation exist.
#ifndef C612_ALLOW_REAL_NVRAM_WRITE
#define C612_ALLOW_REAL_NVRAM_WRITE  0
#endif

// Mock-only OVMF test switch (still requires runtime QEMU TCG hypervisor signature).
#ifndef C612_OVMF_MOCK_BUILD
#define C612_OVMF_MOCK_BUILD  0
#endif

extern EFI_GUID  gC612SetupVarStoreGuid;
extern EFI_GUID  gC612ModConfigGuid;

BOOLEAN EFIAPI C612MatchBoard (
  IN CONST CHAR8 *Vendor,
  IN CONST CHAR8 *Product,
  IN CONST CHAR8 *Bios,
  IN CONST EFI_GUID *StoreGuid,
  IN UINTN SetupBytes,
  IN UINTN IntelSetupBytes
  );
CONST CHAR8 * EFIAPI C612SmbiosString (IN CONST EFI_SMBIOS_TABLE_HEADER *Record, IN UINT8 Index);
BOOLEAN EFIAPI C612NativeBoard (VOID);
BOOLEAN EFIAPI C612CanReadConfig (VOID);

VOID EFIAPI C612EvaluatePackages (
  IN CONST C612_HW_CAPS *Caps,
  OUT C612_PACKAGE_POLICY *Policy
  );

// Six-state Requested-vs-Actual evaluation model.
typedef enum {
  C612_STATE_VERIFIED = 0,     // Requested == Committed == Live Hardware
  C612_STATE_PENDING,          // Staged edit differs from committed NVRAM (or awaiting reboot)
  C612_STATE_LOCKED,           // Locked by silicon fuse/MSR (e.g. MSR 0x194[20] or locked CPU) or pre-DXE gate
  C612_STATE_MISMATCH,         // Committed NVRAM disagrees with observed live hardware state
  C612_STATE_UNSUPPORTED,      // Capability absent on detected CPU/DIMM/PCIe hardware
  C612_STATE_UNKNOWN           // Live hardware readback unavailable or field unverified
} C612_FIELD_STATE;

typedef struct {
  C612_FIELD_STATE  State;
  BOOLEAN            Editable;
  BOOLEAN            Hidden;
  BOOLEAN            UiGrayed;
  UINT32             StagedValue;
  UINT32             CommittedValue;
  UINT32             ActualValue;
  BOOLEAN            ActualValid;
  CONST CHAR8        *Reason;
} C612_FIELD_EVAL;

typedef struct {
  C612_FIELD_ID  FieldId;
  UINT32          OldValue;
  UINT32          NewValue;
} C612_FIELD_DIFF;

typedef struct {
  BOOLEAN  Loaded;
  BOOLEAN  Dirty;
  BOOLEAN  CommittedOnce;
  UINT32   Attributes;
  UINTN    ExpectedSize;
  UINT8    *Original;
  UINT8    *Staged;
} C612_STORE_BUFFER;

typedef struct {
  C612_STORE_BUFFER  Stores[C612_STORE_COUNT];
  UINT8               IntelOriginal[C612_INTEL_SETUP_SIZE];
  UINT8               IntelStaged[C612_INTEL_SETUP_SIZE];
  UINT8               SetupOriginal[C612_SETUP_SIZE];
  UINT8               SetupStaged[C612_SETUP_SIZE];
} C612_STORE_SESSION;

// ---------------------------------------------------------------------------
// Safety Gate & Hardware Classification
// ---------------------------------------------------------------------------

BOOLEAN
EFIAPI
C612CanWriteNvram (
  IN  CONST C612_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  );

C612_CPU_ARCHETYPE
EFIAPI
C612ClassifyCpu (
  IN CONST C612_HW_CAPS  *Caps
  );

CONST CHAR8 *
EFIAPI
C612StateToString (
  IN C612_FIELD_STATE  State
  );

CONST CHAR8 *
EFIAPI
C612ArchetypeToString (
  IN C612_CPU_ARCHETYPE  Arch
  );

CONST C612_FIELD_DESC *
EFIAPI
C612GetFieldDesc (
  IN C612_FIELD_ID  FieldId
  );

// ---------------------------------------------------------------------------
// NVRAM Session: Read / Backup / Stage / Diff / Commit / Readback / Rollback
// ---------------------------------------------------------------------------

EFI_STATUS
EFIAPI
C612StoreLoad (
  OUT C612_STORE_SESSION  *Session
  );

EFI_STATUS
EFIAPI
C612StoreGetField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  C612_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  );

EFI_STATUS
EFIAPI
C612StoreGetOriginalField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  C612_FIELD_ID             FieldId,
  OUT UINT32                     *Value
  );

EFI_STATUS
EFIAPI
C612StoreStageField (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     C612_FIELD_ID       FieldId,
  IN     UINT32               Value,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

// Explicit inverted-polarity helpers for IntelSetup +0x1271 (QID 0xC75):
//   LockEnabled == TRUE  -> raw NVRAM value 0 ("Enable" lock)
//   LockEnabled == FALSE -> raw NVRAM value 1 ("Disable" lock)
EFI_STATUS
EFIAPI
C612StoreGetOcLockEnabled (
  IN  CONST C612_STORE_SESSION  *Session,
  OUT BOOLEAN                    *LockEnabled
  );

EFI_STATUS
EFIAPI
C612StoreStageOcLockEnabled (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     BOOLEAN              LockEnabled,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

UINTN
EFIAPI
C612StoreComputeDiff (
  IN  CONST C612_STORE_SESSION  *Session,
  OUT C612_FIELD_DIFF           *Diffs,
  IN  UINTN                      MaxDiffs
  );

EFI_STATUS
EFIAPI
C612StoreCommit (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  );

EFI_STATUS
EFIAPI
C612StoreRollback (
  IN OUT C612_STORE_SESSION  *Session,
  IN     CONST C612_HW_CAPS  *Caps,
  IN     BOOLEAN              RestoreNvramIfCommitted
  );

// ---------------------------------------------------------------------------
// Hardware-First Gating & Requested-vs-Actual Evaluator
// ---------------------------------------------------------------------------

EFI_STATUS
EFIAPI
C612EvaluateField (
  IN  CONST C612_STORE_SESSION  *Session,
  IN  CONST C612_HW_CAPS        *Caps,
  IN  C612_FIELD_ID             FieldId,
  OUT C612_FIELD_EVAL           *Eval
  );

// ---------------------------------------------------------------------------
// C612ModConfig Store, OC Profiles & 2-Failure Safe Mode Watchdog
// ---------------------------------------------------------------------------

VOID
EFIAPI
C612ModConfigInitDefaults (
  OUT C612_MOD_CONFIG  *Cfg
  );

UINT32
EFIAPI
C612ModConfigComputeCrc32 (
  IN CONST C612_MOD_CONFIG  *Cfg
  );

BOOLEAN
EFIAPI
C612ModConfigValidate (
  IN CONST C612_MOD_CONFIG  *Cfg
  );

EFI_STATUS
EFIAPI
C612ModConfigValidateProfile (
  IN  CONST C612_OC_PROFILE  *Profile,
  IN  CONST C612_HW_CAPS     *Caps,
  OUT CONST CHAR8             **RejectReason OPTIONAL
  );

EFI_STATUS
EFIAPI
C612ModConfigLoad (
  OUT C612_MOD_CONFIG  *Cfg,
  OUT BOOLEAN           *RecoveredFromDefault OPTIONAL
  );

EFI_STATUS
EFIAPI
C612ModConfigSave (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **BlockReason OPTIONAL
  );

EFI_STATUS
EFIAPI
C612ModConfigSaveProfile (
  IN OUT C612_MOD_CONFIG        *Cfg,
  IN     UINT8                   SlotIndex,
  IN     CONST C612_OC_PROFILE  *Profile,
  IN     CONST C612_HW_CAPS     *Caps,
  OUT    CONST CHAR8             **RejectReason OPTIONAL
  );

EFI_STATUS
EFIAPI
C612ModConfigLoadProfile (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     UINT8                SlotIndex,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    CONST CHAR8          **RejectReason OPTIONAL
  );

VOID
EFIAPI
C612ModConfigResetToSafe (
  IN OUT C612_MOD_CONFIG  *Cfg
  );

EFI_STATUS
EFIAPI
C612WatchdogBeginBoot (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps,
  OUT    BOOLEAN              *ApplyCustomActions
  );

EFI_STATUS
EFIAPI
C612WatchdogMarkBootSuccess (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps
  );

EFI_STATUS
EFIAPI
C612WatchdogClearSafeMode (
  IN OUT C612_MOD_CONFIG     *Cfg,
  IN     CONST C612_HW_CAPS  *Caps
  );

#endif // C612_CONFIG_LIB_H_
