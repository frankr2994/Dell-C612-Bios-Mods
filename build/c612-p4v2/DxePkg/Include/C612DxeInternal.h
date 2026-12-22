/** @file
  Shared definitions, protocol GUIDs, runtime status struct, and internal APIs
  for C612ModInitDxe (Offline Phase 4 v2).
**/

#ifndef C612_DXE_INTERNAL_H_
#define C612_DXE_INTERNAL_H_

#include <Uefi.h>
#include <C612BootLog.h>
#include <Protocol/S3SaveState.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Library/C612ConfigLib.h>
#include <C612DxeGuids.h>

// Hard compile-time hardware-apply gate:
// Only an explicit offline active target enables native write paths.
#ifndef C612_ALLOW_REAL_HW_APPLY
#define C612_ALLOW_REAL_HW_APPLY  0
#endif

#if defined(C612_ALLOW_REAL_F2_HOOK) && C612_ALLOW_REAL_F2_HOOK
#error "Native F2 is locked in this phase"
#endif
#ifndef C612_ALLOW_REAL_F2_HOOK
#define C612_ALLOW_REAL_F2_HOOK  0
#endif

#if C612_ALLOW_REAL_NVRAM_WRITE || C612_ALLOW_REAL_HW_APPLY
#if C612_ALLOW_REAL_NVRAM_WRITE != 1 || C612_ALLOW_REAL_HW_APPLY != 1 || C612_ALLOW_REAL_F2_HOOK != 1
#error Active target requires all three gates
#endif
#endif
#if C612_ALLOW_REAL_F2_HOOK && (C612_OVMF_MOCK_BUILD || C612_TEST_PROFILE)
#error Native F2 target must be production profile zero
#endif

#ifndef C612_WITH_TBU
#define C612_WITH_TBU 0
#endif
#if C612_WITH_TBU && (C612_BOARD == 7810 || !C612_OVMF_MOCK_BUILD)
#error "WithTBU is available only to T5810 OVMF fixtures in this phase"
#endif
#define C612_UCODE_306F2_FFS_GUID {0x5810C306,0xC612,0x4A34,{0xB4,0x04,0x20,0x26,0x12,0x19,0x00,0x04}}

#define C612_GUI_ONLY (C612_ALLOW_REAL_F2_HOOK && !C612_ALLOW_REAL_HW_APPLY)

// Verified stock Dell A34 AMI_POST_MANAGER_PROTOCOL GUID (Phase 1 addendum):
// Bds step 53 calls vtable[0] (AMITSE MainSetupLoop).
#define C612_AMI_POST_MANAGER_PROTOCOL_GUID \
  { 0x8A91B1E1, 0x56C7, 0x4ADC, { 0xAB, 0xEB, 0x1C, 0x2C, 0xA1, 0x72, 0x9E, 0xFF } }

// Dedicated production FFS File GUID for embedded C612Gui.efi lookup via FV2::ReadSection
// (matches build/p3v1/GuiPkg/C612Gui.inf FILE_GUID = 5810D303-C612-4A34-8B2E-202612190003).
#define C612_GUI_FFS_FILE_GUID C612_GUI_FILE_GUID

// Live RAM status protocol published by C612ModInitDxe (zero NVRAM writes in real mode).
#define C612_DXE_STATUS_PROTOCOL_GUID \
  { C612_DXE_NAMESPACE, 0xA340, 0x4B2E, { 0x91, 0x58, 0x10, 0xD3, 0x11, 0xC6, 0x12, 0x04 } }

// Volatile runtime variable name (written only when NVRAM writes are permitted in mock/validated builds).
#define C612_DXE_STATUS_VAR_NAME  L"C612DxeStatus"
#define C612_DXE_STATUS_MAGIC     0x34504435U  // '5DP4'
#define C612_DXE_STATUS_VERSION   0x0401U

// Optional OVMF test-only mock protocols (consumed ONLY when C612_OVMF_MOCK_BUILD != 0).
#define C612_MOCK_PCI_EXTCAP_GUID \
  { C612_DXE_NAMESPACE, 0xA340, 0x4B2E, { 0x91, 0x58, 0x10, 0xD3, 0x11, 0xC6, 0x12, 0x10 } }

#define C612_MOCK_GUI_PROVIDER_GUID \
  { C612_DXE_NAMESPACE, 0xA340, 0x4B2E, { 0x91, 0x58, 0x10, 0xD3, 0x11, 0xC6, 0x12, 0x11 } }

// Architectural MSR indices
#define MSR_IA32_BIOS_SIGN_ID       0x0000008BU
#define MSR_PLATFORM_INFO           0x000000CEU
#define MSR_OC_MAILBOX              0x00000150U
#define MSR_FLEX_RATIO              0x00000194U
#define MSR_TURBO_RATIO_LIMIT       0x000001ADU
#define MSR_TURBO_RATIO_LIMIT1      0x000001AEU
#define MSR_RAPL_POWER_UNIT         0x00000606U
#define MSR_PKG_POWER_LIMIT         0x00000610U
#define MSR_UNCORE_RATIO_LIMIT      0x00000620U

// MSR 0x150 OC Mailbox commands & domains (Haswell-EP / Broadwell-EP)
#define OC_MAILBOX_CMD_READ_VOLTAGE   0x10U
#define OC_MAILBOX_CMD_WRITE_VOLTAGE  0x11U
#define OC_DOMAIN_IA_CORE             0U
#define OC_DOMAIN_RING_CLR            2U
#define OC_DOMAIN_UNCORE_SA           3U
#define OC_DOMAIN_ANALOG_IO           4U

// PCIe Extended Capability IDs
#define PCIE_EXTCAP_ID_REBAR          0x0015U
#define PCIE_EXTCAP_ID_SRIOV          0x0010U

// Minimal AMI_POST_MANAGER_PROTOCOL prefix (vtable[0] = MainSetupLoop)
typedef
EFI_STATUS
(EFIAPI *C612_AMI_POST_MAIN_LOOP)(
  VOID
  );

typedef struct {
  C612_AMI_POST_MAIN_LOOP  MainSetupLoop;
  VOID                      *Reserved[7];
} C612_AMI_POST_MANAGER_PROTOCOL;

// OVMF mock PCIe ExtCap 0x0015 device table (test-harness only)
#define C612_MAX_MOCK_REBAR_DEVS  4U

typedef struct {
  UINT8   Bus;
  UINT8   Dev;
  UINT8   Fun;
  UINT8   BarIndex;
  UINT16  VendorId;
  UINT16  DeviceId;
  UINT16  ExtCapOffset;
  UINT8   NumBars;
  UINT8   CurrentSizeCode;
  UINT32  CapReg;       // ExtCap + 0x04 (supported sizes bitmask in bits 31:4)
  UINT32  CtrlReg;      // ExtCap + 0x08 (current size in bits 12:8, num_bars in 7:5, bar_idx in 2:0)
  UINT32  WriteCount;
} C612_MOCK_REBAR_DEV;

typedef struct {
  UINT32                DevCount;
  C612_MOCK_REBAR_DEV  Devs[C612_MAX_MOCK_REBAR_DEVS];
} C612_MOCK_PCI_EXTCAP_PROTOCOL;

// OVMF mock GUI PE32 provider protocol (simulates FV2::ReadSection for C612Gui.efi)
typedef struct {
  BOOLEAN  SimulateMissing;
  VOID     *PeBuffer;
  UINTN    PeSize;
  UINT32   LookupCount;
} C612_MOCK_GUI_PROVIDER_PROTOCOL;

// FIVR domain telemetry record
typedef struct {
  UINT8   Domain;
  UINT8   Applied;
  UINT8   Verified;
  UINT8   CompletionCode;
  INT16   RequestedOffsetMv;
  INT16   ReadbackOffsetMv;
  UINT16  RequestedOverrideMv;
  UINT16  ReadbackOverrideMv;
} C612_FIVR_DOMAIN_RESULT;

// ReBAR device result record
typedef struct {
  UINT8   Bus;
  UINT8   Dev;
  UINT8   Fun;
  UINT8   BarIndex;
  UINT16  VendorId;
  UINT16  DeviceId;
  UINT16  ExtCapOffset;
  UINT8   OldSizeCode;
  UINT8   NewSizeCode;
  UINT8   Resized;
  UINT8   Verified;
  UINT32  CapBits;
} C612_REBAR_DEV_RESULT;

// S3 Boot Script replay summary
typedef struct {
  BOOLEAN               ProtocolFound;
  UINT32                TotalEntries;
  UINT32                InfoEntries;
  UINT32                MemWriteEntries;
  UINT32                PciWriteEntries;
  UINT32                Ia32DispatchEntries;
  UINT32                Dispatch2Entries;    // MUST stay 0 on A34 (S3Resume ignores Context & is IA32)
  EFI_PHYSICAL_ADDRESS  Ia32ThunkAddress;    // Must be < 4 GiB when non-zero
  UINT32                Ia32MsrRecordCount;
  BOOLEAN               Ia32SuppressedMultiPackage;
} C612_S3_REPLAY_STATUS;

typedef struct {
  UINTN Representative;
  UINT32 Id;
  UINT64 RaplAddress;
  UINT64 PowerBefore, RingBefore, PowerAfter;
  UINT32 FivrBefore[4];
  BOOLEAN Present, PowerChanged, RingChanged;
  UINT8 FivrPrepared;
} C612_OC_PACKAGE;

typedef enum { MockPackagesNormal, MockPackageLocked, MockPackageFails, MockPackageMixed } C612_MOCK_PACKAGE_CASE;

// Live DXE driver status exported via C612_DXE_STATUS_PROTOCOL (and volatile var when writable)
typedef struct {
  UINT32                    Magic;
  UINT16                    Version;
  UINT16                    StructSize;

  // Safety & Watchdog state
  BOOLEAN                   RealHwApplyAllowed;
  BOOLEAN                   CanApplyHardware;
  BOOLEAN                   ApplyCustomActions;
  BOOLEAN                   SafeModeBypassed;
  BOOLEAN                   ReadyToBootRegistered;
  BOOLEAN                   ReadyToBootCleared;
  UINT8                     BootAttemptCount;
  UINT8                     SafeModeActive;
  CHAR8                     GateReason[96];

  // Hardware & Policy validation
  C612_CPU_ARCHETYPE       CpuArchetype;
  UINT32                    CpuSignature;
  UINT32                    MicrocodeRev;
  BOOLEAN                   ProfileValid;
  CHAR8                     ProfileRejectReason[96];
  UINT32                    HwWriteCount;       // Total MSR/PCI writes performed (MUST be 0 in real mode)
  UINT32                    NvramWriteCount;    // Total NVRAM writes performed (MUST be 0 in real mode)

  // OC / Power / Ring / FIVR / TBU results
  C612_FIELD_STATE         PowerLimitState;
  UINT64                    Msr610Before;
  UINT64                    Msr610After;
  C612_FIELD_STATE         RingRatioState;
  UINT64                    Msr620Before;
  UINT64                    Msr620After;
  C612_FIELD_STATE         FivrState;
  C612_FIVR_DOMAIN_RESULT  FivrDomains[4];     // Core, Ring, Uncore/SA, IO
  C612_FIELD_STATE         TbuV3State;
  CHAR8                     TbuReason[64];

  // ReBAR results
  C612_FIELD_STATE         ReBarState;
  BOOLEAN                   Above4GEnabled;
  UINT8                     ReBarTargetSizeCode;
  UINT32                    ReBarDevicesFound;
  UINT32                    ReBarDevicesResized;
  C612_REBAR_DEV_RESULT    ReBarDevs[C612_MAX_MOCK_REBAR_DEVS];
  CHAR8                     ReBarReason[96];

  // F2 Hotkey Hook results
  BOOLEAN                   HotkeyHookRegistered;
  BOOLEAN                   HotkeyHookInstalled;
  UINT32                    F2InterceptCount;
  UINT32                    CustomGuiLaunchCount;
  UINT32                    FallbackStockCount;
  UINT32                    FailSafeFallbackCount;
  CHAR8                     HotkeyReason[96];

  // S3 Replay summary
  C612_S3_REPLAY_STATUS    S3;
  UINTN                     PackageCount;
  BOOLEAN                   PackageRollbackVerified;
} C612_DXE_STATUS;

// Global driver context shared across modules
typedef struct {
  EFI_HANDLE           ImageHandle;
  C612_HW_CAPS        Caps;
  C612_STORE_SESSION  StoreSession;
  C612_MOD_CONFIG     ModConfig;
  C612_DXE_STATUS     Status;
  BOOLEAN              SetupStoreLoaded;
  BOOLEAN              AllowNextBoot;
  BOOLEAN              TurboActive;
  UINT8                TurboRatio;
  C612_OC_PACKAGE      Packages[2];
  C612_MOCK_PACKAGE_CASE PackageCase;
} C612_DXE_CTX;

extern C612_DXE_CTX  gDxeCtx;
VOID C612LogInit (VOID);
VOID C612Log (CONST CHAR8 *Format, ...);
VOID C612LogCheckpoint (UINT8 Milestone);
VOID C612LogCpu (CONST CHAR8 *Phase, BOOLEAN IncludePci);
VOID C612LogOutcome (VOID);
#if C612_WITH_TBU
BOOLEAN TbuPrepare (C612_DXE_CTX *Ctx, BOOLEAN AllowTurbo);
BOOLEAN OcMailboxTransact (UINT8 Cmd, UINT8 Domain, UINT32 Data, UINT32 *Out, UINT8 *Code);
#endif
extern EFI_GUID       gC612AmiPostManagerProtocolGuid;
extern EFI_GUID       gC612GuiFfsFileGuid;
extern EFI_GUID       gC612DxeStatusProtocolGuid;
extern EFI_GUID       gC612MockPciExtCapGuid;
extern EFI_GUID       gC612MockGuiProviderGuid;

// ---------------------------------------------------------------------------
// HwOps.c — Safety gate, #GP-safe MSRs, CPUID detection & HAL
// ---------------------------------------------------------------------------

BOOLEAN
C612DxeCanApplyHardware (
  IN  CONST C612_HW_CAPS  *Caps,
  OUT CONST CHAR8          **BlockReason OPTIONAL
  );

VOID
C612ReleaseGpHandler (VOID);

VOID
C612HwInitAndDetect (
  OUT C612_HW_CAPS  *Caps,
  OUT UINT32         *MicrocodeRev
  );

BOOLEAN
C612HwReadMsr64 (
  IN  UINT32  MsrIndex,
  OUT UINT64  *Value
  );

BOOLEAN
C612HwWriteMsr64 (
  IN  UINT32  MsrIndex,
  IN  UINT64  Value
  );

// ---------------------------------------------------------------------------
// S3Replay.c — A34-verified S3 Boot Script replay (MEM/PCI/INFO + IA32 NVS)
// ---------------------------------------------------------------------------

VOID
C612S3Init (
  IN OUT C612_DXE_CTX  *Ctx
  );

VOID
C612S3RecordInfoMarker (
  IN OUT C612_DXE_CTX  *Ctx,
  IN     CONST CHAR8    *Tag
  );

VOID
C612S3RecordMemWrite32 (
  IN OUT C612_DXE_CTX  *Ctx,
  IN     UINT64         Address,
  IN     UINT32         Value
  );

VOID
C612S3RecordPciWrite32 (
  IN OUT C612_DXE_CTX  *Ctx,
  IN     UINT8          Bus,
  IN     UINT8          Dev,
  IN     UINT8          Fun,
  IN     UINT16         Offset,
  IN     UINT32         Value
  );

VOID
C612S3QueueMsrWrite (
  IN OUT C612_DXE_CTX  *Ctx,
  IN     UINT32         MsrIndex,
  IN     UINT64         Value
  );

VOID
C612S3FinalizeMsrThunk (
  IN OUT C612_DXE_CTX  *Ctx
  );

// ---------------------------------------------------------------------------
// OcEngine.c — Pre-lock Power, Ring, FIVR & Haswell-EP v3 TBU engine
// ---------------------------------------------------------------------------

VOID
C612OcEngineApply (
  IN OUT C612_DXE_CTX  *Ctx
  );
BOOLEAN C612OcPreflight (C612_DXE_CTX *Ctx);
VOID C612S3DiscardMsrs (VOID);
#if C612_OVMF_MOCK_BUILD
VOID C612MockSelectPackage (UINTN Slot);
#endif

// ---------------------------------------------------------------------------
// ReBarHook.c — Pre-PciBus ExtCap 0x0015 Resizable BAR engine
// ---------------------------------------------------------------------------

VOID
C612ReBarProbeReadOnly (
  IN OUT C612_HW_CAPS  *Caps
  );

VOID
C612ReBarApplyPrePciBus (
  IN OUT C612_DXE_CTX  *Ctx
  );

// ---------------------------------------------------------------------------
// HotkeyHook.c — Zero-patch AMI_POST_MANAGER_PROTOCOL + SimpleTextInputEx hook
// ---------------------------------------------------------------------------

VOID
C612HotkeyHookInit (
  IN OUT C612_DXE_CTX  *Ctx
  );

// ---------------------------------------------------------------------------
// ModInitMain.c — Watchdog boot-success notification helper
// ---------------------------------------------------------------------------

VOID
C612NotifyBootHealthy (
  IN OUT C612_DXE_CTX  *Ctx
  );

VOID
C612PublishStatus (
  IN OUT C612_DXE_CTX  *Ctx
  );

#endif // C612_DXE_INTERNAL_H_
