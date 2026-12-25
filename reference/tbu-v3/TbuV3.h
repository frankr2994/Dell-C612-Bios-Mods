/** @file
  Board-agnostic Haswell-EP v3 (CPUID 0x306F2) Turbo Boost Unlock (TBU),
  OC Mailbox FIVR undervolt, and late microcode loader reference header.

  Compile-time safety gate: TBU_V3_ALLOW_HW_WRITE defaults to 0 (read-only).
**/

#ifndef TBU_V3_H_
#define TBU_V3_H_

#include <Uefi.h>

#ifndef TBU_V3_ALLOW_HW_WRITE
#define TBU_V3_ALLOW_HW_WRITE  0
#endif

//
// Target CPUID and Architectural / Haswell-EP MSRs
//
#define TBU_V3_CPUID_HASWELL_EP        0x000306F2U
#define TBU_V3_MAX_PACKAGES            4U

#define TBU_MSR_IA32_PLATFORM_ID       0x00000017U
#define TBU_MSR_IA32_BIOS_UPDT_TRIG    0x00000079U
#define TBU_MSR_IA32_BIOS_SIGN_ID      0x0000008BU
#define TBU_MSR_PLATFORM_INFO          0x000000CEU
#define TBU_MSR_OC_MAILBOX             0x00000150U
#define TBU_MSR_FLEX_RATIO             0x00000194U
#define TBU_MSR_TURBO_RATIO_LIMIT      0x000001ADU
#define TBU_MSR_TURBO_RATIO_LIMIT1     0x000001AEU
#define TBU_MSR_TURBO_RATIO_LIMIT2     0x000001AFU

//
// OC Mailbox constants (MSR 0x150)
//
#define TBU_OC_DOMAIN_CORE             0x00U
#define TBU_OC_DOMAIN_RING             0x02U
#define TBU_OC_DOMAIN_SA               0x03U

#define TBU_OC_CMD_GET_CAPS            0x01U
#define TBU_OC_CMD_READ_VF             0x10U
#define TBU_OC_CMD_WRITE_VF            0x11U
#define TBU_OC_MAILBOX_POLL_MAX        1000U

//
// Conservative safety bounds
//
#define TBU_V3_MIN_RATIO               10U
#define TBU_V3_MAX_RATIO               45U
#define TBU_V3_MAX_CORE_UNDERVOLT_MV   100   // Negative offset clamp: [-100, 0] mV
#define TBU_V3_MAX_RING_UNDERVOLT_MV   100   // Negative offset clamp: [-100, 0] mV
#define TBU_V3_MAX_SA_UNDERVOLT_MV     50    // Negative offset clamp: [-50, 0] mV

#pragma pack(1)
typedef struct {
  UINT32  HeaderVersion;     // Must be 1
  UINT32  UpdateRevision;    // e.g., 0x39 or 0x43
  UINT32  DateBcd;           // MMDDYYYY in BCD
  UINT32  ProcessorSignature;// 0x000306F2
  UINT32  Checksum;          // 32-bit additive sum over TotalSize == 0
  UINT32  LoaderRevision;    // Must be 1
  UINT32  ProcessorFlags;    // Platform ID bitmask
  UINT32  DataSize;          // TotalSize - 0x30
  UINT32  TotalSize;         // Aligned total blob size in bytes
  UINT32  Reserved[3];
} INTEL_MICROCODE_HEADER;
#pragma pack()

typedef struct {
  UINT8   MaxRatioCap;       // 0 = use factory 1-core turbo ratio; otherwise cap at this ratio
  INT16   CoreOffsetMv;      // Negative offset in mV (<= 0, clamped to -TBU_V3_MAX_CORE_UNDERVOLT_MV)
  INT16   RingOffsetMv;      // Negative offset in mV (<= 0, clamped to -TBU_V3_MAX_RING_UNDERVOLT_MV)
  INT16   SaOffsetMv;        // Negative offset in mV (<= 0, clamped to -TBU_V3_MAX_SA_UNDERVOLT_MV)
} TBU_V3_CONFIG;

typedef struct {
  BOOLEAN Valid;
  UINT32  PackageId;
  UINT32  CpuSignature;
  UINT8   PlatformId;
  UINT32  MicrocodeRev;
  BOOLEAN AllThreadsRevZero;
  UINT64  FlexRatioMsr;
  UINT64  PlatformInfoMsr;
  UINT64  TurboLimit[3];     // 0x1AD, 0x1AE, 0x1AF
  UINT8   FactoryOneCoreRatio;
  UINT8   ProgrammedRatio;
  BOOLEAN SemaphoreSet;
  BOOLEAN Applied;
} TBU_V3_PACKAGE_STATE;

typedef struct {
  UINTN                 LogicalCpuCount;
  UINTN                 PackageCount;
  TBU_V3_PACKAGE_STATE  Packages[TBU_V3_MAX_PACKAGES];
} TBU_V3_SYSTEM_STATE;

/**
  Inspect all enabled logical CPUs and physical packages read-only.
**/
EFI_STATUS
EFIAPI
TbuV3Inspect (
  OUT TBU_V3_SYSTEM_STATE  *State
  );

/**
  Validate preconditions and apply all-core TBU ratios (and optional FIVR
  undervolts) across every discovered Haswell-EP v3 package.
  Returns EFI_ACCESS_DENIED when TBU_V3_ALLOW_HW_WRITE == 0.
**/
EFI_STATUS
EFIAPI
TbuV3Apply (
  IN  CONST TBU_V3_CONFIG  *Config,
  OUT TBU_V3_SYSTEM_STATE  *State
  );

/**
  Validate an Intel 0x306F2 microcode blob header, platform mask, and checksum.
**/
EFI_STATUS
EFIAPI
TbuV3ValidateMicrocode (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize,
  IN  UINT8       PlatformId,
  OUT UINT32      *UpdateRevision  OPTIONAL
  );

/**
  Late-load a validated 0x306F2 microcode blob on all enabled logical CPUs
  via MSR 0x79. Returns EFI_ACCESS_DENIED when TBU_V3_ALLOW_HW_WRITE == 0.
**/
EFI_STATUS
EFIAPI
TbuV3LateLoadMicrocode (
  IN  CONST VOID  *Image,
  IN  UINTN       ImageSize
  );

#endif
