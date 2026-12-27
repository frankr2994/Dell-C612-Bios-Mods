#pragma once

#include <Uefi.h>
#include "PeiProbeHob.h"
#include "BifurcData.h"

#define UD4P_LAB_VAR_GUID \
  { 0x6D4F23F0, 0x994D, 0x4B10, { 0xA1, 0xC2, 0x20, 0x26, 0x12, 0x26, 0x00, 0x01 } }

#define UD4P_UCODE_406F1_FFS_GUID \
  { 0x5A4F6F10, 0xF23F, 0x4B41, { 0x9A, 0x01, 0x20, 0x26, 0x12, 0x26, 0x00, 0x41 } }

#define UD4P_LAB_VAR_NAME        L"Ud4pLabConfig"
#define UD4P_LAB_CFG_MAGIC       0x4C503455U  /* "U4PL" */
#define UD4P_LAB_CFG_VERSION     1U

/* Exact audited Gigabyte X99-UD4P F23f 0x406F1 rev 0x0B000041 microcode constants */
#define UD4P_UCODE_CPUID         0x000406F1U
#define UD4P_UCODE_REV           0x0B000041U
#define UD4P_UCODE_SIZE          0x00008C00U
#define UD4P_UCODE_CRC32         0xAF0F71BDU

#define UD4P_MSR_COUNT           17U
#define UD4P_OCMB_COUNT          10U

#define UD4P_E2_AUTO_KEEP        0U
#define UD4P_E2_AUTO_OFF         1U
#define UD4P_E2_AUTO_ON          2U

#define UD4P_E2_PKG_KEEP         0xFFU
#define UD4P_E2_PKG_C0C1         0U
#define UD4P_E2_PKG_C2           1U
#define UD4P_E2_PKG_C6           3U

#pragma pack(1)

typedef struct {
  UINT32 Magic;
  UINT32 Version;
  UINT32 Crc32;
  UINT8  MicrocodeMode;       /* 1 = ON (Late-Load 0x0B000041, SAFE DEFAULT), 0 = OFF (Rev-0 UEFI-only) */
  UINT8  Rev0SelectorTest;    /* 0 = OFF, 1 = ON */
  UINT8  Rev0UncoreTarget;    /* 0 = OFF, or 28/30/32/36 */
  UINT8  E2AutoCstate;        /* 0 = KEEP, 1 = OFF, 2 = ON */
  UINT8  E2PkgLimit;          /* 0xFF = KEEP, 0 = C0/C1, 1 = C2, 3 = C6 */
  UINT8  BannerSeconds;       /* 0, 2, or 5 */
  UINT8  AutoExportUsb;       /* 0 = OFF, 1 = ON */
  UINT8  BootAttemptCount;    /* 2-failure watchdog counter */
  UINT8  SafeModeLatched;     /* 1 if watchdog tripped on prior boot */
  UINT8  Reserved[7];
} UD4P_LAB_CONFIG;

typedef struct {
  UINT32 HeaderVersion;
  UINT32 UpdateRevision;
  UINT32 Date;
  UINT32 ProcessorSignature;
  UINT32 Checksum;
  UINT32 LoaderRevision;
  UINT32 ProcessorFlags;
  UINT32 DataSize;
  UINT32 TotalSize;
  UINT32 Reserved[3];
} UD4P_INTEL_UCODE_HDR;

#pragma pack()

typedef struct {
  UINT32 Msr;
  UINT8  Valid;
  UINT64 Value;
} UD4P_MSR_REC;

typedef struct {
  UINT8  Cmd;
  UINT8  Param1;
  UINT8  Param2;
  UINT8  Ok;
  UINT8  Status;
  UINT16 Polls;
  UINT32 Data;
  UINT64 Raw;
} UD4P_OCMB_REC;

typedef struct {
  BOOLEAN       Valid;
  UINT32        Cpuid1Eax;
  UINT32        Cpuid1Ecx;
  UINT8         PlatformId;
  UINT32        UcodeRev;
  UINT32        BusyRatioX1000;
  UINT64        Tsc;
  UD4P_MSR_REC  Msrs[UD4P_MSR_COUNT];
  UD4P_OCMB_REC Ocmb[UD4P_OCMB_COUNT];
} UD4P_DXE_SNAPSHOT;

typedef struct {
  BOOLEAN Ran;
  BOOLEAN WriteOk;
  BOOLEAN HeldAt0ms;
  BOOLEAN HeldAt50ms;
  UINT64  Before1AC;
  UINT64  After0ms1AC;
  UINT64  After50ms1AC;
  UINT64  PerfStatus198;
  UINT64  LimitReasons690;
  UINT32  BusyRatioX1000;
  BOOLEAN RestoredOk;
} UD4P_SEL_TEST;

typedef struct {
  BOOLEAN Ran;
  UINT8   RequestedMax;
  UINT64  Before620;
  UINT64  AfterWrite620;
  UINT8   ObservedMax;
} UD4P_UNCORE_TEST;

typedef struct {
  BOOLEAN Ran;
  UINT32  ThreadsVisited;
  UINT32  ThreadsUpdated;
  UINT32  ThreadsLocked;
  UINT64  BeforeE2;
  UINT64  AfterE2;
} UD4P_E2_TEST;

typedef struct {
  BOOLEAN Attempted;
  BOOLEAN Succeeded;
  BOOLEAN PatchFound;
  BOOLEAN PatchVerified;
  UINT32  TotalThreads;
  UINT32  LoadedThreads;
  UINT32  FinalBspRev;
  CHAR8   StatusText[64];
} UD4P_UCODE_STATUS;

typedef struct {
  BOOLEAN  Valid;
  BOOLEAN  CpuIo2Ok;
  BOOLEAN  IccFound;
  BOOLEAN  WdtFound;
  BOOLEAN  WdtWasEnabled;
  BOOLEAN  WdtExpired;
  BOOLEAN  WdtDisarmedByDxe;
  BOOLEAN  LiveMeiPresent;
  BOOLEAN  SetupOk;
  UINT16   PmBase;
  UINT16   LiveBclkX10;
  UINT8    CmosRaw[12];
  UINT8    CmosArmLo;
  UINT8    CmosArmHi;
  UINT8    CmosStatus;
  UINT8    CmosShdw1;
  UINT32   CmosPostHfs;
  UINT16   CmosStage0BclkX10;
  UINT16   CmosStage1BclkX10;
  UINT32   LiveMeiHfs;
  UINT32   LiveMeiHgs;
  UINT32   LiveMeiShdw1;
  UINT32   IccUseMask;
  UINT32   IccUseSt;
  UINT32   CurFreqHz;
  UINT32   CurDmiRatio;
  UINT32   CurSt;
  UINT32   BootFreqHz;
  UINT32   BootDmiRatio;
  UINT32   BootSt;
  UINT32   DefFreqHz;
  UINT32   DefDmiRatio;
  UINT32   DefSt;
  UINT16   SetupCpuRatio;
  UINT16   SetupUncoreRatio;
  UINT16   SetupMemMult;
  UINT8    SetupTurboMode;
} UD4P_STRAP_TELEM;

typedef struct {
  BOOLEAN            GuardSelfTestOk;
  BOOLEAN            Is406F1;
  BOOLEAN            IsGrantley;
  BOOLEAN            ConfigFromNvram;
  BOOLEAN            SafeModeActive;
  BOOLEAN            HotkeyPressed;
  BOOLEAN            ReadyToBootHandled;
  BOOLEAN            PeiHobFound;
  BOOLEAN            PeiHobValid;
  V4_PEI_PROBE_HOB   PeiHob;

  UD4P_LAB_CONFIG    Config;
  UD4P_DXE_SNAPSHOT  SnapRev0;
  UD4P_DXE_SNAPSHOT  SnapPostUcode;
  UD4P_DXE_SNAPSHOT  SnapLive;

  UD4P_SEL_TEST      SelTest;
  UD4P_UNCORE_TEST   UncoreTest;
  UD4P_E2_TEST       E2Test;
  UD4P_UCODE_STATUS  Ucode;
  UD4P_STRAP_TELEM   Strap;

  CHAR8              LastUsbFile[32];
  CHAR8              LastMessage[96];
} UD4P_LAB_CTX;

extern UD4P_LAB_CTX  gUd4pCtx;
extern EFI_GUID      gUd4pLabVarGuid;
extern EFI_GUID      gUd4pUcodeFfsGuid;
extern EFI_GUID      gUd4pPeiHobGuid;

/* Assembly entry points (Guard.nasm) */
UINT64  EFIAPI Ud4pStamp (VOID);
BOOLEAN EFIAPI Ud4pReadMsrSafe (UINT32 Msr, UINT64 *Value);
BOOLEAN EFIAPI Ud4pMailboxReadCmdSafe (UINT32 InterfaceLow24);
BOOLEAN EFIAPI Ud4pWriteMsrSafe (UINT32 Msr, UINT64 Value);
VOID    EFIAPI Ud4pTrapGp (VOID);

/* HwCore.c */
BOOLEAN Ud4pHwInitGuardSelfTest (VOID);
BOOLEAN Ud4pHwReadMsr (UINT32 Msr, UINT64 *Value);
BOOLEAN Ud4pHwWriteMsr (UINT32 Msr, UINT64 Value);
BOOLEAN Ud4pHwReadUcodeRev (UINT32 *Rev);
VOID    Ud4pHwCaptureSnapshot (OUT UD4P_DXE_SNAPSHOT *Snap, IN BOOLEAN RunMailbox);
VOID    Ud4pHwRunSelectorTest (OUT UD4P_SEL_TEST *Res);
VOID    Ud4pHwRunUncoreTest (IN UINT8 TargetMax, IN BOOLEAN RestoreAfter, OUT UD4P_UNCORE_TEST *Res);
VOID    Ud4pHwApplyE2Policy (IN UINT8 AutoMode, IN UINT8 PkgLimit, OUT UD4P_E2_TEST *Res);
VOID    Ud4pHwLoadMicrocodeAllThreads (IN OUT UD4P_LAB_CTX *Ctx);
CONST UD4P_MSR_REC *Ud4pFindMsr (IN CONST UD4P_DXE_SNAPSHOT *Snap, IN UINT32 Msr);
CONST V4_PEI_MSR_ENTRY *Ud4pFindPeiMsr (IN CONST V4_PEI_SNAPSHOT *Snap, IN UINT32 Msr);

typedef struct {
  UINT8   Dev;
  UINT8   Fun;
  BOOLEAN Present;
  BOOLEAN LinkUp;
  BOOLEAN EndpointPresent;
  UINT16  RpVid;
  UINT16  RpDid;
  UINT8   SecBus;
  UINT8   SubBus;
  UINT8   MaxWidth;
  UINT8   CurWidth;
  UINT8   CurSpeed;
  CHAR8   Text[96];
} UD4P_PORT_INFO;

typedef struct {
  BOOLEAN        Scanned;
  BOOLEAN        IntelSetupOk;
  UINT8          Iou1;
  UINT8          Iou0;
  UINT8          Iou2;
  CHAR8          StatusText[112];
  UD4P_PORT_INFO P3[4];
  UD4P_PORT_INFO P2[4];
  UD4P_PORT_INFO P1[2];
  CHAR8          PchSummary[112];
} UD4P_SLOT_SUMMARY;

/* StrapCtrl.c */
VOID         Ud4pStrapRefresh (IN OUT UD4P_LAB_CTX *Ctx);
EFI_STATUS   Ud4pStrapTriggerOneShot125 (IN OUT UD4P_LAB_CTX *Ctx);
EFI_STATUS   Ud4pStrapClearAndRestore (IN OUT UD4P_LAB_CTX *Ctx);
CONST CHAR8 *Ud4pStrapStatusName (IN UINT8 St);
CONST CHAR8 *Ud4pDmiRatioName (IN UINT32 Ratio);

/* LabUi.c */
VOID       Ud4pConfigSetDefaults (OUT UD4P_LAB_CONFIG *Cfg);
EFI_STATUS Ud4pConfigLoad (OUT UD4P_LAB_CONFIG *Cfg, OUT BOOLEAN *FromNvram);
EFI_STATUS Ud4pConfigSave (IN OUT UD4P_LAB_CONFIG *Cfg);
EFI_STATUS Ud4pExportUsbReport (IN OUT UD4P_LAB_CTX *Ctx);
VOID       Ud4pRunInteractiveMenu (IN OUT UD4P_LAB_CTX *Ctx);
BOOLEAN    Ud4pPromptRev0SafetyGate (IN OUT UD4P_LAB_CTX *Ctx);

/* BifurcHii.c */
EFI_STATUS               Ud4pBifurcInitHii (VOID);
VOID                     Ud4pBifurcRefreshStrings (VOID);
CONST UD4P_SLOT_SUMMARY *Ud4pBifurcGetSummary (VOID);
EFI_STATUS               Ud4pBifurcLoadCurrent (OUT UD4P_BIFURC_NVDATA *OutCfg, OUT BOOLEAN *IntelSetupOk);
EFI_STATUS               Ud4pBifurcSave (IN CONST UD4P_BIFURC_NVDATA *NewCfg, OUT BOOLEAN *IntelSetupUpdated);
CONST CHAR8             *Ud4pBifurcIou16Name (IN UINT8 Val);
CONST CHAR8             *Ud4pBifurcIou8Name (IN UINT8 Val);
