/** @file
  T5810Gui.efi — Compact Native GOP Graphical Setup & Telemetry Dashboard
  for Dell Precision T5810 (C612 / BIOS A34).

  Links directly against build/p2v2/ConfigLib (T5810ConfigLib) with a separate active target.
**/

#include <Uefi.h>
#include <Guid/GlobalVariable.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/SimplePointer.h>
#include "GuiInternal.h"
#include "SlotMap.h"
#define ITEM_KIND_NVME 4U
STATIC SLOT_MAP mSlots;
STATIC UINTN mInventoryPage;
#if T5810_ALLOW_REAL_NVRAM_WRITE
#if T5810_OVMF_MOCK_BUILD || T5810_TEST_PROFILE
#error Active GUI requires production profile
#endif
#include "../RuntimeChecks.h"
#endif

// ---------------------------------------------------------------------------
// UI Tabs & Modal Definitions
// ---------------------------------------------------------------------------
typedef enum {
  TAB_DASHBOARD = 0,
  TAB_OC_POWER  = 1,
  TAB_MEMORY    = 2,
  TAB_PCIE      = 3,
  TAB_HW_FANS   = 4,
  TAB_RAW_HII   = 5,
  TAB_POWER     = 6,
  TAB_FIRMWARE  = 7,
  TAB_SAVE      = 8,
  TAB_COUNT     = 9
} T5810_TAB_ID;

typedef enum {
  MODAL_NONE     = 0,
  MODAL_SAVE_F10 = 1,
  MODAL_OC_F9    = 2,
  MODAL_FALLBACK = 3
} T5810_MODAL_ID;

// Synthetic ModConfig pseudo-field IDs on PCIe and OC tabs
#define ITEM_KIND_NVRAM          0U
#define ITEM_KIND_REBAR_ENABLE   1U
#define ITEM_KIND_REBAR_SIZE     2U
#define ITEM_KIND_TBU_V3         3U

typedef struct {
  UINT8           Kind;
  T5810_FIELD_ID  FieldId;
} T5810_LIST_ITEM;

// ---------------------------------------------------------------------------
// Static Application State (avoid large UEFI stack frames)
// ---------------------------------------------------------------------------
STATIC T5810_FB             gFb;
STATIC T5810_HW_CAPS        gCaps;
STATIC T5810_GUI_TELEMETRY  gTel;
STATIC T5810_STORE_SESSION  gSession;
STATIC T5810_MOD_CONFIG     gModCfg;
STATIC T5810_MOD_CONFIG     gModCfgOrig;
STATIC T5810_FIELD_DIFF     gDiffs[T5810_FID_COUNT];
STATIC T5810_LIST_ITEM      gTabItems[T5810_MAX_TAB_ITEMS];

STATIC BOOLEAN              gStoresLiveLoaded = FALSE;
STATIC BOOLEAN              gModCfgDirty      = FALSE;
STATIC BOOLEAN              gShowHidden       = FALSE;
STATIC BOOLEAN              gRunning          = TRUE;
STATIC BOOLEAN              gNeedsRedraw      = TRUE;

STATIC T5810_TAB_ID         gActiveTab        = TAB_DASHBOARD;
STATIC BOOLEAN mClassic, mDetails, mHome, mReturnHome;
STATIC INT32 mHomeIndex;
STATIC INT32 mChoice = -1, mInitialChoice, mChoiceCount;
STATIC INT32 mApplyChoice = -1;
STATIC INT32 mExplicitNumber = -1;
STATIC CONST UINT8 mBarSizes[] = { 0, 8, 9, 10, 11, 12, 13, 14, 15 };
STATIC T5810_MODAL_ID       gModal            = MODAL_NONE;
STATIC UINTN                gTabItemCount     = 0;
STATIC UINTN                gTabHiddenCount   = 0;
STATIC INT32                gSelIdx           = 0;
STATIC INT32                gScrollTop        = 0;
STATIC INT32                gHiiSel           = 0;
STATIC INT32                gHiiScroll        = 0;
STATIC INT32                gModalSel         = 0;
// F9 edits the DXE profile directly without enabling PEI OcInit.
STATIC UINTN mSetting;
STATIC CHAR8 mVoltageText[8];
STATIC BOOLEAN mVoltageInvalid;
STATIC CONST CHAR8 *mLabels[] = {
  "PL1 W", "PL2 W", "Ring min", "Ring max", "Core mV offset", "CLR mV offset",
  "Uncore mV offset", "VCCU mV offset", "Core mV override", "CLR mV override",
  "TBU v3 (0=Off,1=On)", "Core max OC ratio", "VR current (1/8A)", "SVID VCCIN mV"
};

STATIC
INT32
ProfileValue (T5810_OC_PROFILE *P, INT32 Delta)
{
  INT32 V;
#define EDIT(Index, Member, Cast, Min, Max) case Index: \
  V = (INT32)P->Member + Delta; \
  if (Delta != 0 && V >= Min && V <= Max) { P->Member = (Cast)V; } \
  return (INT32)P->Member
  switch (mSetting) {
    EDIT (0, Pl1Watts, UINT16, 0, 250);
    EDIT (1, Pl2Watts, UINT16, 0, 300);
    case 2:
      V = P->ClrMinRatio + Delta;
      if (V == 1 && Delta > 0) { V = 12; }
      if (V == 11 && Delta < 0) { V = 0; }
      if (V >= 0 && V <= 30) { P->ClrMinRatio = (UINT8)V; }
      return P->ClrMinRatio;
    EDIT (3, ClrMaxOcRatio, UINT8, 0, 42);
    EDIT (4, CoreOffsetMv, INT16, T5810_MIN_FIVR_OFFSET_MV, T5810_MAX_FIVR_OFFSET_MV);
    EDIT (5, ClrOffsetMv, INT16, T5810_MIN_FIVR_OFFSET_MV, T5810_MAX_FIVR_OFFSET_MV);
    EDIT (6, UncoreOffsetMv, INT16, T5810_MIN_FIVR_OFFSET_MV, T5810_MAX_FIVR_OFFSET_MV);
    EDIT (7, VccuOffsetMv, INT16, T5810_MIN_FIVR_OFFSET_MV, T5810_MAX_FIVR_OFFSET_MV);
    EDIT (8, CoreVoltOverrideMv, UINT16, 0, T5810_MAX_CORE_OVERRIDE_MV);
    EDIT (9, ClrVoltOverrideMv, UINT16, 0, T5810_MAX_CLR_OVERRIDE_MV);
    case 10:
      if (Delta != 0) { P->TbuV3Enabled = (Delta > 0) ? 1U : 0U; }
      return (INT32)P->TbuV3Enabled;
    case 11:
      V = (INT32)P->CoreMaxOcRatio + Delta;
      if (Delta > 0 && P->CoreMaxOcRatio == 0U) {
        V = (INT32)((gTel.MaxNonTurboRatio >= 12U) ? gTel.MaxNonTurboRatio : 12U);
      }
      if (Delta < 0 && V < 12) { V = 0; }
      if (Delta != 0 && V >= 0 && V <= 80) { P->CoreMaxOcRatio = (UINT8)V; }
      return (INT32)P->CoreMaxOcRatio;
    case 12:
      V = (INT32)P->CurrentLimitRaw + Delta;
      if (Delta != 0) {
        if (V < 0) { V = 0; }
        if (V > (INT32)T5810_MAX_CURRENT_RAW_XEON) { V = (INT32)T5810_MAX_CURRENT_RAW_XEON; }
        P->CurrentLimitRaw = (UINT16)V;
      }
      return (INT32)P->CurrentLimitRaw;
    EDIT (13, SvidVccinOverrideMv, UINT16, 0, T5810_MAX_FIVR_TARGET_MV);
  }
#undef EDIT
  return 0;
}

STATIC EFI_HANDLE           mAppImageHandle   = NULL;
STATIC INT32                gProfileSlotSel   = 0;

STATIC VOID
ProfileLine (CHAR8 *Buf, UINTN Size)
{
  INT32 Value = ProfileValue (&gModCfg.ActiveSettings, 0);
  if (mVoltageText[0]) {
    AsciiSPrint (Buf, Size, "%a     %a_     Enter stages    Esc cancels", mLabels[mSetting], mVoltageText);
  } else if ((mSetting == 8 || mSetting == 9 || mSetting == 11 || mSetting == 12 || mSetting == 13) && !Value) {
    AsciiSPrint (Buf, Size, "%a     Auto", mLabels[mSetting]);
  } else if (mSetting == 11) {
    AsciiSPrint (Buf, Size, "%a     %dx", mLabels[mSetting], Value);
  } else if (mSetting == 12) {
    AsciiSPrint (Buf, Size, "%a     %d.%03d A (0x%X)", mLabels[mSetting], Value / 8, ((Value % 8) * 1000) / 8, (UINT32)Value);
  } else {
    AsciiSPrint (Buf, Size, "%a     %d", mLabels[mSetting], Value);
  }
}

STATIC
BOOLEAN
IsLockedV3 (
  VOID
  )
{
  return (BOOLEAN)(T5810ClassifyCpu (&gCaps) == T5810_CPU_LOCKED_V3);
}

STATIC BOOLEAN
IsUnlockedCpu (VOID)
{
  T5810_CPU_ARCHETYPE  Arch = T5810ClassifyCpu (&gCaps);
  return (BOOLEAN)(Arch == T5810_CPU_UNLOCKED_V3 || Arch == T5810_CPU_UNLOCKED_V4);
}

STATIC UINTN
BenchCoreCount (VOID)
{
  if (gCaps.PackageCores >= 1U && gCaps.PackageCores <= 24U) {
    return (UINTN)gCaps.PackageCores;
  }
  return 6U;
}

STATIC
BOOLEAN
IsTbuCStateWarningActive (
  OUT BOOLEAN  *C3On OPTIONAL,
  OUT BOOLEAN  *C6On OPTIONAL
  )
{
  UINT32   C3Val = 0;
  UINT32   C6Val = 0;
  BOOLEAN  C3En;
  BOOLEAN  C6En;

  (VOID)T5810StoreGetField (&gSession, T5810_FID_CPU_C3_REPORT, &C3Val);
  (VOID)T5810StoreGetField (&gSession, T5810_FID_CPU_C6_REPORT, &C6Val);
  C3En = (BOOLEAN)(C3Val != 0U);
  C6En = (BOOLEAN)(C6Val != 0U);
  if (C3On != NULL) {
    *C3On = C3En;
  }
  if (C6On != NULL) {
    *C6On = C6En;
  }
  return (BOOLEAN)(IsLockedV3 () && gModCfg.ActiveSettings.TbuV3Enabled != 0U && (C3En || C6En));
}

STATIC
CONST CHAR8 *
GetV3TbuStatusStr (
  VOID
  )
{
  if (!gTel.MicrocodeRevValid) {
    return "Microcode Rev N/A";
  }
  if (gTel.MicrocodeRev == 0U) {
    return "Rev 0x0 Active";
  }
  if (gTel.MicrocodeRev == 0x43U) {
    return "Stock Microcode Loaded";
  }
  return "Microcode Loaded";
}

STATIC CHAR8                gToastMsg[128]    = "";
STATIC UINT32               gToastColor       = COL_TEXT;

// Input protocols & mouse state
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *gTextInEx    = NULL;
STATIC EFI_SIMPLE_POINTER_PROTOCOL        *gPointer     = NULL;
STATIC BOOLEAN                            gMouseVisible = FALSE;
STATIC BOOLEAN                            gMousePrevBtn = FALSE;
STATIC INT32                              gMouseX       = 640;
STATIC INT32                              gMouseY       = 360;

// Hit-test rectangles for mouse support
STATIC T5810_RECT  gTabRects[TAB_COUNT];
STATIC CONST T5810_TAB_ID mNav[] = {
  TAB_OC_POWER, TAB_DASHBOARD, TAB_FIRMWARE, TAB_PCIE, TAB_MEMORY, TAB_POWER, TAB_SAVE
};

STATIC UINTN
NavIndex (VOID)
{
  UINTN I;
  if (gActiveTab == TAB_HW_FANS) return 1;
  if (gActiveTab == TAB_RAW_HII) return 2;
  for (I = 0; I < ARRAY_SIZE (mNav); I++) {
    if (mNav[I] == gActiveTab) return I;
  }
  return 0;
}
STATIC T5810_RECT  gListAreaRect;
STATIC INT32       gListRowHeight = 24;
STATIC T5810_RECT  gModalBtnRects[4];
STATIC UINTN       gModalBtnCount = 0;

// Optional ESP event log for OVMF automated verification
STATIC EFI_FILE_PROTOCOL  *gLogFile = NULL;

// ---------------------------------------------------------------------------
// ESP Structured Event Log (Best-Effort, Non-Fatal)
// ---------------------------------------------------------------------------
STATIC
VOID
LogEvent (
  IN CONST CHAR8  *Fmt,
  ...
  )
{
  CHAR8    Buf[384];
  VA_LIST  Args;
  UINTN    Len;
  UINTN    Written;

  if (gLogFile == NULL) {
    return;
  }
  VA_START (Args, Fmt);
  Len = AsciiVSPrint (Buf, sizeof (Buf), Fmt, Args);
  VA_END (Args);
  if (Len > 0) {
    Written = Len;
    (VOID)gLogFile->Write (gLogFile, &Written, Buf);
    (VOID)gLogFile->Flush (gLogFile);
  }
}

STATIC
VOID
OpenEventLog (
  IN EFI_HANDLE  ImageHandle
  )
{
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;

  if (EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded)) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) ||
      EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
  {
    return;
  }

  (VOID)Root->Open (
                Root,
                &gLogFile,
                L"T5810Gui.log",
                EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
                0
                );
  Root->Close (Root);
}

STATIC
VOID
CloseEventLog (
  VOID
  )
{
  if (gLogFile != NULL) {
    (VOID)gLogFile->Flush (gLogFile);
    (VOID)gLogFile->Close (gLogFile);
    gLogFile = NULL;
  }
}

#if T5810_OVMF_MOCK_BUILD == 1
STATIC
BOOLEAN
CheckAndConsumeMockEspFlag (
  IN EFI_HANDLE    ImageHandle,
  IN CONST CHAR16  *FileName
  )
{
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;

  if (ImageHandle == NULL ||
      EFI_ERROR (gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded)) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) ||
      EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
  {
    return FALSE;
  }

  if (!EFI_ERROR (Root->Open (Root, &File, (CHAR16 *)FileName, EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0))) {
    (VOID)File->Delete (File);
    Root->Close (Root);
    return TRUE;
  }
  Root->Close (Root);
  return FALSE;
}

STATIC
VOID
DumpMockModConfig (
  IN CONST T5810_MOD_CONFIG  *Cfg
  )
{
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Fs;
  EFI_FILE_PROTOCOL                *Root;
  EFI_FILE_PROTOCOL                *File;
  UINTN                            Sz = sizeof (*Cfg);

  if (mAppImageHandle == NULL || Cfg == NULL ||
      EFI_ERROR (gBS->HandleProtocol (mAppImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded)) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs)) ||
      EFI_ERROR (Fs->OpenVolume (Fs, &Root)))
  {
    return;
  }

  if (!EFI_ERROR (Root->Open (Root, &File, L"MODCFG.BIN",
                              EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0)))
  {
    (VOID)File->SetPosition (File, 0);
    (VOID)File->Write (File, &Sz, (VOID *)Cfg);
    (VOID)File->Flush (File);
    (VOID)File->Close (File);
  }
  Root->Close (Root);
}
#endif

STATIC
VOID
SetToast (
  IN UINT32       Color,
  IN CONST CHAR8  *Fmt,
  ...
  )
{
  VA_LIST  Args;

  VA_START (Args, Fmt);
  AsciiVSPrint (gToastMsg, sizeof (gToastMsg), Fmt, Args);
  VA_END (Args);
  gToastColor  = Color;
  gNeedsRedraw = TRUE;
}

// ---------------------------------------------------------------------------
// Value Formatting & Status Badge Helpers
// ---------------------------------------------------------------------------
STATIC
VOID
GetStateColors (
  IN  T5810_FIELD_STATE  State,
  OUT UINT32             *Bg,
  OUT UINT32             *Bd,
  OUT UINT32             *Tx
  )
{
  switch (State) {
    case T5810_STATE_VERIFIED:
      *Bg = COL_VERIFIED_BG; *Bd = COL_VERIFIED_BD; *Tx = COL_VERIFIED_TX; break;
    case T5810_STATE_PENDING:
      *Bg = COL_PENDING_BG;  *Bd = COL_PENDING_BD;  *Tx = COL_PENDING_TX;  break;
    case T5810_STATE_LOCKED:
      *Bg = COL_LOCKED_BG;   *Bd = COL_LOCKED_BD;   *Tx = COL_LOCKED_TX;   break;
    case T5810_STATE_MISMATCH:
      *Bg = COL_MISMATCH_BG; *Bd = COL_MISMATCH_BD; *Tx = COL_MISMATCH_TX; break;
    case T5810_STATE_UNSUPPORTED:
      *Bg = COL_UNSUPP_BG;   *Bd = COL_UNSUPP_BD;   *Tx = COL_UNSUPP_TX;   break;
    default:
      *Bg = COL_UNKNOWN_BG;  *Bd = COL_UNKNOWN_BD;  *Tx = COL_UNKNOWN_TX;  break;
  }
}

STATIC
CONST CHAR8 *
ReBarSizeCodeToStr (
  IN UINT8  Code
  )
{
  switch (Code) {
    case 0:  return "Auto / Max";
    case 8:  return "256 MiB";
    case 9:  return "512 MiB";
    case 10: return "1 GiB";
    case 11: return "2 GiB";
    case 12: return "4 GiB";
    case 13: return "8 GiB";
    case 14: return "16 GiB";
    case 15: return "32 GiB";
    default: return "Custom";
  }
}

STATIC
CONST CHAR8 *
WatchdogReasonToStr (
  IN UINT8  Reason
  )
{
  switch (Reason) {
    case T5810_FAIL_NONE:                 return "None";
    case T5810_FAIL_BOOT_TIMEOUT_OR_HANG: return "2+ Consecutive Boot Failures";
    case T5810_FAIL_POLICY_REJECT:        return "Policy Rejection";
    case T5810_FAIL_USER_FORCED:          return "User Forced";
    case T5810_FAIL_CRC_RECOVERY:         return "CRC32 Recovery";
    default:                              return "Unknown";
  }
}

STATIC
CONST CHAR8 *
FallbackKeyToStr (
  IN UINT8  Key
  )
{
  switch (Key) {
    case T5810_FALLBACK_KEY_SHIFT_F2: return "Shift+F2 / F1";
    case T5810_FALLBACK_KEY_F10:      return "F10 / F1";
    case T5810_FALLBACK_KEY_F8:       return "F8 / F1";
    default:                          return "Shift+F2";
  }
}

STATIC
CONST CHAR8 *
FieldLabel (IN CONST T5810_FIELD_DESC *Desc)
{
  switch (Desc->Id) {
    case T5810_FID_SETUP_ABOVE_4G:      return "Above 4G Decoding";
    case T5810_FID_SETUP_ABOVE_4G_GATE: return "Dell Above 4G UI Gate (read only)";
    case T5810_FID_PCI_64BIT_ALLOC:     return "64-bit PCI Resource Allocation";
    case T5810_FID_MMIOH_BASE:          return "MMIO High Base";
    case T5810_FID_EXT_FAN_MODE: return "System Fan Control";
    case T5810_FID_EXT_FAN_LEVEL: return "Shared Fan Minimum (0-100)";
    case T5810_FID_EXT_SPEEDSTEP: return "Intel SpeedStep";
    case T5810_FID_EXT_IDLE: return "CPU C-States";
    case T5810_FID_EXT_C1E: return "Enhanced Halt (C1E)";
    case T5810_FID_EXT_PKG_LIMIT: return "Package C-State Limit";
    case T5810_FID_EXT_EPB: return "Energy Performance Bias";
    case T5810_FID_EXT_LINK: return "PCIe Link Speed (Dell Policy)";
    case T5810_FID_EXT_ASPM: return "PCIe ASPM (Dell Policy)";
    case T5810_FID_EXT_USB_BOOT: return "USB Boot Support";
    case T5810_FID_EXT_XHCI: return "USB 3.0 Controller";
    case T5810_FID_EXT_VT: return "Intel Virtualization Technology";
    case T5810_FID_EXT_NUMA: return "NUMA";
    case T5810_FID_EXT_BOOT_TYPE: return "Boot Mode";
    case T5810_FID_EXT_LEGACY_ROM: return "Legacy Option ROMs";
    case T5810_FID_EXT_FAST_BOOT: return "Fast Boot";
    case T5810_FID_EXT_POST_DELAY: return "POST Delay";
    case T5810_FID_EXT_NUMLOCK: return "Boot NumLock";
    default:                            return Desc->Prompt;
  }
}

STATIC
VOID
FormatFieldValue (
  IN  CONST T5810_FIELD_DESC  *Desc,
  IN  UINT32                  Val,
  OUT CHAR8                   *Buf,
  IN  UINTN                   BufSize
  )
{
  UINTN  Idx;

  if (Desc == NULL || Buf == NULL || BufSize == 0) {
    return;
  }

  if (Desc->Id == T5810_FID_EXT_FAN_LEVEL) {
    AsciiSPrint (Buf, BufSize, "%u", Val);
    return;
  }
  if (IsUnlockedCpu () && Desc->Id >= T5810_FID_XE_RATIO_LIMIT_01 &&
      (UINTN)(Desc->Id - T5810_FID_XE_RATIO_LIMIT_01) < BenchCoreCount ())
  {
    if (Val) AsciiSPrint (Buf, BufSize, "%ux", Val);
    else AsciiStrCpyS (Buf, BufSize, "Auto");
    return;
  }
  if (Desc->Id == T5810_FID_MMIOH_BASE && Val == 0U) {
    AsciiSPrint (Buf, BufSize, "3 TiB (A34 default)");
    return;
  }
  if (Desc->EnumOptions != NULL && Desc->EnumOptionCount > 0) {
    for (Idx = 0; Idx < Desc->EnumOptionCount; Idx++) {
      if (Desc->EnumOptions[Idx].Value == Val) {
        AsciiSPrint (Buf, BufSize, "%a", Desc->EnumOptions[Idx].Label);
        return;
      }
    }
  }

  if (Desc->ScaleDen == 8 && AsciiStrCmp (Desc->Unit, "A") == 0) {
    // 1/8 A step (CB0/CB1/CB2): decode exact Amps with 0.125 A fractional digit.
    UINT32  Whole = Val / 8U;
    UINT32  Frac  = ((Val % 8U) * 1000U) / 8U;
    if (Val == 0) {
      AsciiSPrint (Buf, BufSize, "Auto (0)");
    } else {
      AsciiSPrint (Buf, BufSize, "%u.%03u A", Whole, Frac);
    }
    return;
  }

  if (Desc->Unit != NULL && Desc->Unit[0] != '\0') {
    if (Val == 0 && (Desc->Category == T5810_CAT_CPU_OC || Desc->Category == T5810_CAT_POWER_CURRENT ||
                     Desc->Category == T5810_CAT_FIVR_VOLTAGE))
    {
      AsciiSPrint (Buf, BufSize, "0 (%a/Auto)", Desc->Unit);
    } else {
      AsciiSPrint (Buf, BufSize, "%u %a", Val, Desc->Unit);
    }
    return;
  }

  AsciiSPrint (Buf, BufSize, "%u (0x%X)", Val, Val);
}

// ---------------------------------------------------------------------------
// Tab Item Filtering via PolicyEval.c
// ---------------------------------------------------------------------------
STATIC
BOOLEAN
FieldBelongsToTab (
  IN CONST T5810_FIELD_DESC  *Desc,
  IN T5810_TAB_ID            Tab
  )
{
  if (Desc->Id >= T5810_FID_EXT_FAN_MODE) {
    if (Desc->Id <= T5810_FID_EXT_EPB) return Tab == TAB_POWER;
    if (Desc->Id <= T5810_FID_EXT_IR) return Tab == TAB_MEMORY;
    if (Desc->Id <= T5810_FID_EXT_ODD1) return Tab == TAB_PCIE;
    if (Desc->Id >= T5810_FID_EXT_CHANNEL_WAYS) return Tab == TAB_MEMORY;
    return Tab == TAB_FIRMWARE;
  }
  switch (Tab) {
    case TAB_OC_POWER:
      return (BOOLEAN)(Desc->Category == T5810_CAT_CPU_OC ||
                       Desc->Category == T5810_CAT_POWER_CURRENT ||
                       Desc->Category == T5810_CAT_FIVR_VOLTAGE);
    case TAB_POWER:
      return (BOOLEAN)(Desc->Category == T5810_CAT_POWER_CURRENT ||
                       Desc->Id == T5810_FID_CPU_C3_REPORT ||
                       Desc->Id == T5810_FID_CPU_C6_REPORT ||
                       Desc->Id == T5810_FID_ENERGY_EFFICIENT_TURBO);
    case TAB_MEMORY:
      return (BOOLEAN)(Desc->Category == T5810_CAT_MEMORY_ECC);
    case TAB_PCIE:
      return (BOOLEAN)(Desc->Category == T5810_CAT_PCIE_MMIO_REBAR);
    default:
      return FALSE;
  }
}

STATIC
VOID
RebuildTabItems (
  VOID
  )
{
  UINTN  Idx;

  gTabItemCount   = 0;
  gTabHiddenCount = 0;

  if (gActiveTab == TAB_OC_POWER && (IsLockedV3 () || gShowHidden)) {
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_TBU_V3;
    gTabItems[gTabItemCount].FieldId = T5810_FID_NONE;
    gTabItemCount++;
  }

  if (gActiveTab == TAB_PCIE) {
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_REBAR_ENABLE;
    gTabItems[gTabItemCount].FieldId = T5810_FID_NONE;
    gTabItemCount++;
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_REBAR_SIZE;
    gTabItems[gTabItemCount].FieldId = T5810_FID_NONE;
    gTabItemCount++;
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_NVME;
    gTabItems[gTabItemCount++].FieldId = T5810_FID_NONE;
  }

  for (Idx = 0; Idx < (UINTN)T5810_FID_COUNT && gTabItemCount < T5810_MAX_TAB_ITEMS; Idx++) {
    // Put native system policy before the reference-only per-port rows.
    UINTN At = Idx;
    if (gActiveTab == TAB_MEMORY && Idx < T5810_FID_EXT_CHANNEL_WAYS) {
      At = (Idx + T5810_FID_EXT_FAN_MODE) % T5810_FID_EXT_CHANNEL_WAYS;
    } else if (gActiveTab == TAB_POWER) {
      At = (Idx + T5810_FID_EXT_FAN_MODE) % T5810_FID_COUNT;
    } else if (gActiveTab == TAB_PCIE && Idx >= T5810_FID_PORT_1A_SPEED) {
      At = T5810_FID_PORT_1A_SPEED + (Idx - T5810_FID_PORT_1A_SPEED +
           T5810_FID_EXT_FAN_MODE - T5810_FID_PORT_1A_SPEED) % (T5810_FID_COUNT - T5810_FID_PORT_1A_SPEED);
    }
    CONST T5810_FIELD_DESC  *Desc = &gT5810BoardProfile[At];
    T5810_FIELD_EVAL        Eval;

    if (!FieldBelongsToTab (Desc, gActiveTab)) {
      continue;
    }
    // Hide active-core turbo ratio bins beyond the detected package core count.
    if (IsUnlockedCpu () && Desc->Id >= T5810_FID_XE_RATIO_LIMIT_01 &&
        Desc->Id <= T5810_FID_XE_RATIO_LIMIT_24 &&
        (UINTN)(Desc->Id - T5810_FID_XE_RATIO_LIMIT_01) >= BenchCoreCount ())
    {
      gTabHiddenCount++;
      continue;
    }

    ZeroMem (&Eval, sizeof (Eval));
    (VOID)T5810EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);

    if (Eval.Hidden && !gShowHidden) {
      gTabHiddenCount++;
      continue;
    }

    gTabItems[gTabItemCount].Kind    = ITEM_KIND_NVRAM;
    gTabItems[gTabItemCount].FieldId = Desc->Id;
    gTabItemCount++;
  }

  if (gTabItemCount == 0) {
    gSelIdx    = 0;
    gScrollTop = 0;
  } else if (gSelIdx >= (INT32)gTabItemCount) {
    gSelIdx = (INT32)gTabItemCount - 1;
  }
  if (gScrollTop > gSelIdx) {
    gScrollTop = gSelIdx;
  }
}

STATIC VOID SwitchTab (IN T5810_TAB_ID NewTab);
#include "BootMenu.h"

STATIC
UINTN
GetTotalPendingCount (
  VOID
  )
{
  UINTN  Count = T5810StoreComputeDiff (&gSession, gDiffs, T5810_FID_COUNT);
  if (BootChanges ()) Count++;
  if (gModCfgDirty) {
    Count++;
  }
  return Count;
}

STATIC
VOID
SwitchTab (
  IN T5810_TAB_ID  NewTab
  )
{
  if (NewTab >= TAB_COUNT) {
    return;
  }
  if (NewTab == TAB_SAVE) {
    gModal = MODAL_SAVE_F10;
    gModalSel = 0;
    gNeedsRedraw = TRUE;
    LogEvent ("NAV save review\r\n");
    return;
  }
  mDetails = (BOOLEAN)(NewTab == TAB_RAW_HII);
  mReturnHome = FALSE;
  mHome = (BOOLEAN)(mClassic && NewTab == TAB_OC_POWER);
  gToastMsg[0] = 0;
  gActiveTab = NewTab;
  gSelIdx    = 0;
  gScrollTop = 0;
  RebuildTabItems ();
  gNeedsRedraw = TRUE;
  LogEvent ("TAB id=%u items=%u hidden=%u\r\n", (UINT32)gActiveTab, (UINT32)gTabItemCount, (UINT32)gTabHiddenCount);
}

// ---------------------------------------------------------------------------
// Interactive Value Editing
// ---------------------------------------------------------------------------
// Only stage changes. F10 is the single review point for the three stores.
// The session owns its buffers, but Stores[] points back into the live session.
// Snapshot it for rollback only. Never edit a shallow copy.
STATIC CONST struct {
  T5810_FIELD_ID  Field;
  UINT32          Value;
} mReBarDefaults[] = {
  { T5810_FID_SETUP_ABOVE_4G,       1U },
  { T5810_FID_PCI_64BIT_ALLOC,      1U },
  { T5810_FID_SETUP_PCI_MMIO_SPACE, 2U }, // Dynamic
  { T5810_FID_MMIOH_BASE,           0U }, // A34 default (3 TiB)
  { T5810_FID_MMIOH_SIZE,           0U }  // 256 GiB
};

STATIC
BOOLEAN
StageReBarDefaults (
  VOID
  )
{
  STATIC T5810_STORE_SESSION  Before;
  CONST CHAR8                *Reason = NULL;
  UINTN                      I;

  if (!gStoresLiveLoaded) {
    SetToast (COL_MISMATCH_TX, "ReBAR unavailable without valid A34 settings.");
    return FALSE;
  }
  if (!gCaps.ReBarDeviceDetected || (gCaps.ReBarCapBits >> 4) == 0U) {
    SetToast (COL_MISMATCH_TX, "No device reports supported Resizable BAR sizes.");
    return FALSE;
  }
  CopyMem (&Before, &gSession, sizeof (Before));
  for (I = 0; I < ARRAY_SIZE (mReBarDefaults); I++) {
    if (EFI_ERROR (T5810StoreStageField (&gSession, &gCaps,
                     mReBarDefaults[I].Field, mReBarDefaults[I].Value, &Reason))) {
      CopyMem (&gSession, &Before, sizeof (Before));
      SetToast (COL_MISMATCH_TX, "ReBAR unchanged: %a", Reason ? Reason : "Setting unavailable");
      return FALSE;
    }
  }
  LogEvent ("REBAR preset staged\r\n");
  return TRUE;
}

// The aperture and allocation policy are editable. Never silently overwrite
// user tuning at save time. An invalid combination must be resolved first.
STATIC
BOOLEAN
ReBarReadyToSave (
  VOID
  )
{
  UINT32 Above;
  UINT32 Alloc;

  if (!gModCfg.ActiveSettings.ReBarEnabled) {
    return TRUE;
  }
  if (!gCaps.ReBarDeviceDetected || (gCaps.ReBarCapBits >> 4) == 0U ||
      EFI_ERROR (T5810StoreGetField (&gSession, T5810_FID_SETUP_ABOVE_4G, &Above)) ||
      EFI_ERROR (T5810StoreGetField (&gSession, T5810_FID_PCI_64BIT_ALLOC, &Alloc)) ||
      Above != 1U || Alloc != 1U) {
    SetToast (COL_MISMATCH_TX, "ReBAR needs a capable device, Above 4G and 64-bit allocation.");
    LogEvent ("REBAR dependency conflict\r\n");
    return FALSE;
  }
  return TRUE;
}

STATIC UINT32
Staged (T5810_FIELD_ID Id)
{
  UINT32 Value = MAX_UINT32;
  if (EFI_ERROR (T5810StoreGetField (&gSession, Id, &Value))) return MAX_UINT32;
  return Value;
}

#include "BenchRatios.h"

STATIC CONST CHAR8 *
FieldRequirement (T5810_FIELD_ID Id)
{
  if (IsUnlockedCpu () && Id >= T5810_FID_XE_RATIO_LIMIT_01 && Id <= T5810_FID_XE_RATIO_LIMIT_24)
    return "Use B for active-core limits or F9 Core max OC ratio for DXE OC.";
  switch (Id) {
    case T5810_FID_EXT_FAN_LEVEL:
      if (Staged (T5810_FID_EXT_FAN_MODE) != 0) return "Select Auto fan control first.";
      if (Staged (T5810_FID_SETUP_ABOVE_4G_GATE) != 1) return "A34 SetupPrep has disabled fan adjustment.";
      break;
    case T5810_FID_EXT_EPB:
      if (Staged (T5810_FID_EXT_EPB_MODE) != 0) return "Enable Energy Performance Tuning first.";
      break;
    case T5810_FID_EXT_IR:
      if (Staged (T5810_FID_EXT_VTD) != 1) return "Enable Intel VT-d first.";
      break;
    default: break;
  }
  return NULL;
}

STATIC
VOID
EditSelectedItem (
  IN INT32  Delta
  )
{
  T5810_LIST_ITEM         *Item;
  CONST T5810_FIELD_DESC  *Desc;
  T5810_FIELD_EVAL        Eval;
  CONST CHAR8             *Reason = NULL;
  EFI_STATUS              Status;

  if (gTabItemCount == 0 || gSelIdx < 0 || gSelIdx >= (INT32)gTabItemCount) {
    return;
  }
  Item = &gTabItems[gSelIdx];

  if (Item->Kind == ITEM_KIND_TBU_V3) {
    BOOLEAN  C3On = FALSE;
    BOOLEAN  C6On = FALSE;
    if (!IsLockedV3 ()) {
      gModCfg.ActiveSettings.TbuV3Enabled = 0U;
      SetToast (COL_MISMATCH_TX, "TBU v3 blocked: only supported on locked Haswell-EP v3 (0x306F2)");
      LogEvent ("EDIT_BLOCKED modcfg_tbu_v3=0 reason=unsupported_arch\r\n");
      return;
    }
    gModCfg.ActiveSettings.TbuV3Enabled = (gModCfg.ActiveSettings.TbuV3Enabled == 0U) ? 1U : 0U;
    gModCfgDirty                        = TRUE;
    gNeedsRedraw                        = TRUE;
    if (IsTbuCStateWarningActive (&C3On, &C6On)) {
      SetToast (COL_WARN_TX, "Staged TBU v3 = On (WARN: Disable C3/C6 Report for stable TBU!)");
      LogEvent ("EDIT modcfg_tbu_v3=%u c3=%u c6=%u cstate_warn=1\r\n",
                (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, (UINT32)C3On, (UINT32)C6On);
    } else {
      SetToast (COL_PENDING_TX, "Staged TBU v3 = %a",
                gModCfg.ActiveSettings.TbuV3Enabled ? "On (Rev 0x0 TBU)" : "Off (Stock 0x306F2 Late-Load)");
      LogEvent ("EDIT modcfg_tbu_v3=%u c3=%u c6=%u cstate_warn=0\r\n",
                (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, (UINT32)C3On, (UINT32)C6On);
    }
    return;
  }

  if (Item->Kind == ITEM_KIND_NVME) {
    gModCfg.Edk2NvmeEnable ^= 1;
    gModCfgDirty = TRUE;
    gNeedsRedraw = TRUE;
    LogEvent ("EDIT nvme=%u\r\n", gModCfg.Edk2NvmeEnable);
    SetToast (COL_PENDING_TX, "NVMe preference staged. Applies on the next healthy UEFI boot.");
    return;
  }

  if (Item->Kind == ITEM_KIND_REBAR_ENABLE) {
    if (gModCfg.ActiveSettings.ReBarEnabled) {
      gModCfg.ActiveSettings.ReBarEnabled = 0U;
      SetToast (COL_PENDING_TX, "ReBAR off. Shared PCI settings retained. F5 discards edits.");
    } else {
      if (!StageReBarDefaults ()) {
        return;
      }
      gModCfg.ActiveSettings.ReBarTargetSizeCode = 0U;
      gModCfg.ActiveSettings.ReBarEnabled = 1U;
      SetToast (COL_PENDING_TX, "ReBAR Auto, Above 4G, 64-bit, Dynamic MMIO, 3 TiB / 256 GiB. F10 reviews.");
    }
    gModCfgDirty = TRUE;
    gNeedsRedraw = TRUE;
    LogEvent ("EDIT modcfg_rebar=%u\r\n", (UINT32)gModCfg.ActiveSettings.ReBarEnabled);
    return;
  }

  if (Item->Kind == ITEM_KIND_REBAR_SIZE) {
    UINTN               Pos     = 0;
    UINTN               I;
    for (I = 0; I < ARRAY_SIZE (mBarSizes); I++) {
      if (mBarSizes[I] == gModCfg.ActiveSettings.ReBarTargetSizeCode) {
        Pos = I;
        break;
      }
    }
    Pos = (Delta >= 0) ? ((Pos + 1) % ARRAY_SIZE (mBarSizes)) : ((Pos + ARRAY_SIZE (mBarSizes) - 1) % ARRAY_SIZE (mBarSizes));
    if ((UINTN)mApplyChoice < ARRAY_SIZE (mBarSizes)) Pos = (UINTN)mApplyChoice;
    gModCfg.ActiveSettings.ReBarTargetSizeCode = mBarSizes[Pos];
    gModCfgDirty                               = TRUE;
    gNeedsRedraw                               = TRUE;
    SetToast (COL_PENDING_TX, "Staged ReBAR Target Size = %a", ReBarSizeCodeToStr (mBarSizes[Pos]));
    LogEvent ("EDIT modcfg_rebar_size=%u\r\n", (UINT32)mBarSizes[Pos]);
    return;
  }

  Desc = T5810GetFieldDesc (Item->FieldId);
  if (Desc == NULL) {
    return;
  }

  (VOID)T5810EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);
  if (!Eval.Editable) {
    SetToast (COL_WARN_TX, "Blocked: %a", Eval.Reason);
    LogEvent ("EDIT_BLOCKED fid=%u reason=%a\r\n", (UINT32)Desc->Id, Eval.Reason);
    return;
  }

  Reason = FieldRequirement (Desc->Id);
  if (Reason) {
    SetToast (COL_WARN_TX, "%a", Reason);
    LogEvent ("DEPENDENCY fid=%u blocked\r\n", (UINT32)Desc->Id);
    return;
  }
  if (Desc->Id == T5810_FID_OC_LOCK) {
    BOOLEAN  CurLock = TRUE;
    (VOID)T5810StoreGetOcLockEnabled (&gSession, &CurLock);
    Status = T5810StoreStageOcLockEnabled (&gSession, &gCaps, (BOOLEAN)!CurLock, &Reason);
    if (EFI_ERROR (Status)) {
      SetToast (COL_MISMATCH_TX, "Rejected: %a", Reason ? Reason : "Error");
    } else {
      SetToast (COL_PENDING_TX, "Staged C75 OC Lock = %a (raw=%u)", (!CurLock) ? "Lock Enabled" : "Lock Disabled", (!CurLock) ? 0U : 1U);
      LogEvent ("EDIT fid=%u c75_lock_enabled=%u\r\n", (UINT32)Desc->Id, (UINT32)(!CurLock));
    }
    gNeedsRedraw = TRUE;
    return;
  }

  UINT32  CurVal = Eval.StagedValue;
  UINT32  NewVal = CurVal;

  if (Desc->EnumOptions != NULL && Desc->EnumOptionCount > 0) {
    UINTN  Pos = 0;
    UINTN  I;
    for (I = 0; I < Desc->EnumOptionCount; I++) {
      if (Desc->EnumOptions[I].Value == CurVal) {
        Pos = I;
        break;
      }
    }
    Pos    = (Delta >= 0) ? ((Pos + 1) % Desc->EnumOptionCount) : ((Pos + Desc->EnumOptionCount - 1) % Desc->EnumOptionCount);
    if ((UINTN)mApplyChoice < Desc->EnumOptionCount) Pos = (UINTN)mApplyChoice;
    NewVal = Desc->EnumOptions[Pos].Value;
  } else {
    UINT32  Step = (Desc->IfrStep > 0) ? Desc->IfrStep : 1U;
    if (Desc->ScaleDen == 8) {
      Step = 8U; // Step 1.0 A at a time on 1/8 A current limits
    } else if (Desc->SafeMax - Desc->SafeMin > 200U) {
      Step = 5U;
    }
    if (Delta >= 0) {
      NewVal = (CurVal + Step <= Desc->SafeMax) ? (CurVal + Step) : Desc->SafeMax;
    } else {
      NewVal = (CurVal >= Desc->SafeMin + Step) ? (CurVal - Step) : Desc->SafeMin;
    }
  }

  if (mExplicitNumber >= 0) NewVal = (UINT32)mExplicitNumber;
  if ((Desc->Id == T5810_FID_OC_FEATURE && NewVal != 0) ||
      (Desc->Id >= T5810_FID_XE_RATIO_LIMIT_01 && Desc->Id <= T5810_FID_XE_RATIO_LIMIT_24 &&
       T5810ClassifyCpu (&gCaps) == T5810_CPU_LOCKED_V3)) {
    SetToast (COL_WARN_TX, "Keep PEI OcInit idle. Use F9 / DXE settings.");
    return;
  }
  Status = T5810StoreStageField (&gSession, &gCaps, Desc->Id, NewVal, &Reason);
  if (EFI_ERROR (Status)) {
    SetToast (COL_MISMATCH_TX, "Rejected: %a", Reason ? Reason : "Policy/clamp violation");
    LogEvent ("EDIT_REJECT fid=%u val=%u status=%r\r\n", (UINT32)Desc->Id, NewVal, Status);
  } else {
    CHAR8  ValStr[48];
    FormatFieldValue (Desc, NewVal, ValStr, sizeof (ValStr));
    SetToast (COL_PENDING_TX, "Staged %a = %a", FieldLabel (Desc), ValStr);
    LogEvent ("EDIT fid=%u old=%u new=%u\r\n", (UINT32)Desc->Id, Eval.CommittedValue, NewVal);
  }
  gNeedsRedraw = TRUE;
}

// ---------------------------------------------------------------------------
// Rendering: Top Bar, Safe Mode Banner, Tab Strip, Footer
// ---------------------------------------------------------------------------
STATIC
INT32
DrawChromeAndGetContentTop (
  VOID
  )
{
  INT32        W = (INT32)gFb.Width;
  INT32        Y = 0;
  CHAR8        Buf[160];
  INT32        Rx;
  UINTN        Pending;
  UINTN        I;
  STATIC CONST CHAR8 *TabLabels[] = {
    "M.I.T.", "System", "BIOS", "Peripherals", "Chipset", "Power", "Save & Exit"
  };
  EFI_TIME Clock;
  INT32 Line;
  CONST CHAR8 *Cpu = AsciiStrStr (gTel.CpuBrand, "E5-");

  // Metallic header, firmware clock and persistent pending/write status.
  for (Line = 0; Line < 38; Line++) {
    UINT32 Red = (Line < 28) ? (UINT32)(7 + Line) : (UINT32)(44 - Line);
    FbHLine (&gFb, 0, Line, W, (Red << 16) | 0x0304U);
  }
  FbDrawText (&gFb, 18, 10, "Blasted Bios", COL_TEXT, 158, TRUE);
  FbDrawText (&gFb, 168, 10, "A34", COL_ACCENT, 36, FALSE);
  Pending = GetTotalPendingCount ();
  AsciiSPrint (Buf, sizeof (Buf), "%a   |   %u pending",
               T5810_OVMF_MOCK_BUILD ? "OVMF MOCK" : "READ-ONLY", (UINT32)Pending);
  Rx = W - 380;
  FbDrawText (&gFb, 220, 10, Cpu ? Cpu : gTel.CpuBrand, COL_TEXT_DIM, Rx - 228, FALSE);
  FbDrawText (&gFb, Rx, 10, Buf, COL_WARN_TX, 202, FALSE);
  if (!EFI_ERROR (gRT->GetTime (&Clock, NULL))) {
    AsciiSPrint (Buf, sizeof (Buf), "%02u/%02u/%04u  %02u:%02u",
      (UINT32)Clock.Month, (UINT32)Clock.Day, (UINT32)Clock.Year,
      (UINT32)Clock.Hour, (UINT32)Clock.Minute);
    FbDrawText (&gFb, W - 156, 10, Buf, COL_TEXT, 152, FALSE);
  }
  FbHLine (&gFb, 0, 35, W, 0xAB1717);
  FbHLine (&gFb, W / 4, 35, W / 2, 0xFF8371);
  Y = 38;

  // Conditional Crimson Safe Mode Banner (28 px)
  if (gModCfg.Watchdog.SafeModeActive != 0) {
    FbFillRect (&gFb, 0, Y, W, 28, COL_SAFE_BG);
    FbHLine (&gFb, 0, Y + 27, W, COL_SAFE_BD);
    AsciiSPrint (
      Buf,
      sizeof (Buf),
      "SAFE MODE ACTIVE (%a, attempts=%u): Custom OC writes & F2 hook bypassed. Press [F9] to inspect or clear.",
      WatchdogReasonToStr (gModCfg.Watchdog.LastFailureReason),
      (UINT32)gModCfg.Watchdog.BootAttemptCount
      );
    FbDrawText (&gFb, 14, Y + 6, Buf, COL_SAFE_TX, W - 28, TRUE);
    Y += 28;
  }

  for (Line = 0; Line < 34; Line++) {
    FbHLine (&gFb, 0, Y + Line, W, (UINT32)(67 - Line) << 16 | 0x0306U);
  }
  ZeroMem (gTabRects, sizeof (gTabRects));
  for (I = 0; I < ARRAY_SIZE (mNav); I++) {
    INT32 Tw = (W - 28) / (INT32)ARRAY_SIZE (mNav);
    INT32 Tx = 14 + (INT32)I * Tw;
    BOOLEAN Active = I == NavIndex ();
    T5810_RECT *Rect = &gTabRects[mNav[I]];
    *Rect = (T5810_RECT){Tx, Y, Tw, 34};
    if (Active || (gMouseVisible && RectContains (*Rect, gMouseX, gMouseY))) {
      FbFillRect (&gFb, Tx + 2, Y, Tw - 4, 31, 0x530503);
    }
    FbDrawText (&gFb, Tx + Tw / 2 - (INT32)AsciiStrLen (TabLabels[I]) * 4,
                Y + 8, TabLabels[I], Active ? 0xFFDC16U : 0xFF9F31U, Tw - 4, Active);
    FbFillRect (&gFb, Tx + 4, Y + 29, Tw - 8, 4, Active ? 0xFF2911U : 0x740A07U);
    if (Active) FbHLine (&gFb, Tx + 8, Y + 30, Tw - 16, 0xFFFFBCU);
  }
  FbHLine (&gFb, 0, Y + 33, W, 0xBF110EU);
  Y += 34;

  // Footer Key-Hint Bar (28 px at bottom)
  {
    INT32  Fy = (INT32)gFb.Height - 28;
    FbFillRect (&gFb, 0, Fy, W, 28, COL_FOOTER);
    FbHLine (&gFb, 0, Fy, W, COL_BORDER);
    if (gToastMsg[0] != '\0') {
      FbDrawText (&gFb, 14, Fy + 6, gToastMsg, gToastColor, W / 2 - 24, FALSE);
      FbDrawText (&gFb, W / 2 + 8, Fy + 6, "[F5] Undo  [F6] Fans  [F8] Log  [F9] Profiles  [F10] Save  [F12] BMP", COL_TEXT_DIM, W / 2 - 20, FALSE);
    } else {
      FbDrawText (
        &gFb,
        14,
        Fy + 6,
        "[Enter] Edit   [F1] Fallback   [F5] Undo   [F6] Fans   [F7] BIOS   [F8] Report   [F9] Profiles   [F10] Save   [F12] Screenshot   [Esc] Exit",
        COL_TEXT_DIM,
        W - 28,
        FALSE
        );
    }
  }

  return Y;
}

STATIC
VOID
DrawCard (
  IN INT32        X,
  IN INT32        Y,
  IN INT32        W,
  IN INT32        H,
  IN CONST CHAR8  *Title
  )
{
  FbFillRect (&gFb, X, Y, W, H, COL_PANEL);
  FbFillRect (&gFb, X + 1, Y + 1, W - 2, 26, COL_PANEL_HEADER);
  FbDrawRect (&gFb, X, Y, W, H, COL_BORDER);
  FbHLine (&gFb, X + 1, Y + 27, W - 2, COL_BORDER);
  FbDrawText (&gFb, X + 10, Y + 6, Title, COL_TEXT, W - 20, TRUE);
}

STATIC
VOID
DrawKvRow (
  IN INT32        X,
  IN INT32        Y,
  IN INT32        LabelW,
  IN INT32        TotalW,
  IN CONST CHAR8  *Key,
  IN CONST CHAR8  *Val,
  IN UINT32       ValColor
  )
{
  FbDrawText (&gFb, X, Y, Key, COL_TEXT_DIM, LabelW - 6, FALSE);
  FbDrawText (&gFb, X + LabelW, Y, Val, ValColor, TotalW - LabelW, FALSE);
}

// ---------------------------------------------------------------------------
// Tab 0: Dashboard
// ---------------------------------------------------------------------------
STATIC
VOID
RenderDashboard (
  IN INT32  TopY,
  IN INT32  BotY
  )
{
  INT32  Pad   = 12;
  INT32  ColW  = ((INT32)gFb.Width - Pad * 3) / 2;
  INT32  TotH  = BotY - TopY - Pad * 3;
  INT32  TopH  = (TotH * 58) / 100;
  INT32  BotH  = TotH - TopH;
  INT32  X1    = Pad;
  INT32  X2    = Pad * 2 + ColW;
  INT32  Y1    = TopY + Pad;
  INT32  Y2    = Y1 + TopH + Pad;
  CHAR8  Buf[96];

  // --- Card 1: CPU, Ratios & Power Telemetry ---
  DrawCard (X1, Y1, ColW, TopH, "CPU, Ratios & MSR Power Telemetry (#GP-Guarded)");
  {
    INT32  Cy = Y1 + 36;
    INT32  Lw = 156;
    INT32  Tw = ColW - 24;

    DrawKvRow (X1 + 12, Cy, Lw, Tw, "Processor:", gTel.CpuBrand, COL_TEXT);
    Cy += 20;

    AsciiSPrint (Buf, sizeof (Buf), "CPUID 0x%06X | %u Cores | %a", gCaps.CpuSignature, (UINT32)gCaps.PackageCores, T5810ArchetypeToString (T5810ClassifyCpu (&gCaps)));
    DrawKvRow (X1 + 12, Cy, Lw, Tw, "Silicon / Class:", Buf, COL_TEXT);
    Cy += 20;

    if (gTel.MicrocodeRevValid) {
      if (IsLockedV3 ()) {
        AsciiSPrint (Buf, sizeof (Buf), "0x%08X | %a (Req: %a)",
                     gTel.MicrocodeRev,
                     GetV3TbuStatusStr (),
                     gModCfg.ActiveSettings.TbuV3Enabled ? "TBU On" : "Stock Off");
        DrawKvRow (X1 + 12, Cy, Lw, Tw, "MSR 0x8B / TBU:", Buf, (gTel.MicrocodeRev == 0U) ? COL_PENDING_TX : COL_VERIFIED_TX);
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "0x%08X (Stock Early Load)", gTel.MicrocodeRev);
        DrawKvRow (X1 + 12, Cy, Lw, Tw, "MSR 0x8B uCode:", Buf, COL_TEXT);
      }
    } else {
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "MSR 0x8B uCode:", "N/A", COL_TEXT_MUTED);
    }
    Cy += 20;

    if (gCaps.MsrPlatformInfoValid || gTel.MsrPerfStatusValid) {
      AsciiSPrint (Buf, sizeof (Buf), "Cur %ux | Base %ux | 1C Turbo %ux | Uncore %u-%ux",
                   gTel.CurCoreRatio, gTel.MaxNonTurboRatio, gTel.MaxTurbo1CRatio, gTel.UncoreMinRatio, gTel.UncoreMaxRatio);
    } else {
      AsciiSPrint (Buf, sizeof (Buf), "N/A (MSRs require native Dell T5810 A34)");
    }
    DrawKvRow (X1 + 12, Cy, Lw, Tw, "Live Ratios:", Buf, COL_TEXT);
    Cy += 20;

    if (gCaps.MsrFlexRatioValid) {
      BOOLEAN  Locked = (BOOLEAN)((gCaps.MsrFlexRatio & BIT20) != 0);
      UINT32   Bins   = (UINT32)((gCaps.MsrFlexRatio >> 17) & 7U);
      AsciiSPrint (Buf, sizeof (Buf), "OC_LOCK=%u (%a) | OC_BINS=%u", Locked ? 1U : 0U, Locked ? "Locked" : "Unlocked", Bins);
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "MSR 0x194 Flex:", Buf, Locked ? COL_PENDING_TX : COL_VERIFIED_TX);
    } else {
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "MSR 0x194 Flex:", "N/A", COL_TEXT_MUTED);
    }
    Cy += 20;

    if (gCaps.MsrPkgPowerLimitValid) {
      AsciiSPrint (Buf, sizeof (Buf), "PL1 %u W | PL2 %u W | Lock=%a", gTel.RaplPl1Watts, gTel.RaplPl2Watts, gTel.RaplLocked ? "YES" : "NO");
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "RAPL (MSR 0x610):", Buf, COL_TEXT);
    } else {
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "RAPL (MSR 0x610):", "N/A", COL_TEXT_MUTED);
    }
    Cy += 20;

    if (gTel.CoreTempValid || gTel.PkgTempValid) {
      AsciiSPrint (Buf, sizeof (Buf), "Core %u%cC | Pkg %u%cC | TjMax %u%cC",
                   gTel.CoreTempC, T5810_CH_DEGREE, gTel.PkgTempC, T5810_CH_DEGREE, gTel.TjMaxC, T5810_CH_DEGREE);
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "CPU Thermal MSR:", Buf, (gTel.PkgTempC >= 80) ? COL_MISMATCH_TX : COL_VERIFIED_TX);
    } else {
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "CPU Thermal MSR:", "N/A (MSR 0x1A2/0x19C/0x1B1)", COL_TEXT_MUTED);
    }
    Cy += 20;

    if (gTel.MsrPerfStatusValid) {
      AsciiSPrint (Buf, sizeof (Buf), "%u.%03u V (MSR 0x198) | OC Mbx 0x150: %a",
                   gTel.CoreVidMv / 1000U, gTel.CoreVidMv % 1000U,
                   gTel.MsrOcMailboxValid ? "Passive OK" : "GP_FAULT");
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "Core VID / 0x150:", Buf, COL_TEXT);
    } else {
      DrawKvRow (X1 + 12, Cy, Lw, Tw, "Core VID / 0x150:", "N/A (Passive Read-Only)", COL_TEXT_MUTED);
    }
    Cy += 22;

    AsciiSPrint (Buf, sizeof (Buf), "BIOS: %a %a | #GP Guard: %a",
                 gTel.BiosVendor[0] ? gTel.BiosVendor : "OVMF",
                 gTel.BiosVersion[0] ? gTel.BiosVersion : "N/A",
                 gTel.GpHandlerActive ? "Active" : "Inactive");
    FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_TEXT_DIM, Tw, FALSE);
  }

  // --- Card 2: Live T5810 EC Telemetry (PwsEc 94FBA9BC) ---
  DrawCard (X2, Y1, ColW, TopH, "T5810 EC Telemetry (DELL_PWS_EC_PROTOCOL 94FBA9BC)");
  {
    INT32  Cy = Y1 + 34;
    INT32  Tw = ColW - 24;
    UINTN  I;

    if (gTel.PwsEcPresent) {
      FbDrawBadge (&gFb, X2 + 12, Cy, "PwsEc LIVE", COL_VERIFIED_BG, COL_VERIFIED_BD, COL_VERIFIED_TX);
    } else if (gTel.TelemetryIsMock) {
      FbDrawBadge (&gFb, X2 + 12, Cy, "OVMF SYNTHETIC EC", COL_UNKNOWN_BG, COL_UNKNOWN_BD, COL_UNKNOWN_TX);
    } else {
      FbDrawBadge (&gFb, X2 + 12, Cy, "PwsEc ABSENT", COL_LOCKED_BG, COL_LOCKED_BD, COL_LOCKED_TX);
    }
    FbDrawText (&gFb, X2 + 174, Cy + 2, "0 EC Voltage Probes on T5810 SKU", COL_TEXT_DIM, Tw - 165, FALSE);
    Cy += 26;

    // Compact 2-column thermal readout (all 9 verified probes 0..8)
    FbDrawText (&gFb, X2 + 12, Cy, "Thermal Probes (0..8):", COL_ACCENT, Tw, TRUE);
    Cy += 18;
    for (I = 0; I < T5810_EC_TEMP_COUNT; I++) {
      INT32  Tx = X2 + 12 + (INT32)(I % 2) * (Tw / 2 + 4);
      INT32  Ty = Cy + (INT32)(I / 2) * 18;
      if (gTel.Temps[I].Valid) {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-14a %2d.%1d%cC",
                     (UINT32)gTel.Temps[I].EcIndex,
                     gTel.Temps[I].Name,
                     gTel.Temps[I].TempDeciC / 10,
                     (gTel.Temps[I].TempDeciC >= 0) ? (gTel.Temps[I].TempDeciC % 10) : ((-gTel.Temps[I].TempDeciC) % 10),
                     T5810_CH_DEGREE);
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-14a  N/A", (UINT32)gTel.Temps[I].EcIndex, gTel.Temps[I].Name);
      }
      FbDrawText (&gFb, Tx, Ty, Buf, gTel.Temps[I].Valid ? COL_TEXT : COL_TEXT_MUTED, Tw / 2 - 4, FALSE);
    }
    Cy += 5 * 18 + 6;

    // 5 verified non-contiguous fan tachometers (0, 2, 3, 4, 6)
    FbDrawText (&gFb, X2 + 12, Cy, "Fans (EC Idx 0, 2, 3, 4, 6):", COL_ACCENT, Tw, TRUE);
    Cy += 18;
    for (I = 0; I < T5810_EC_FAN_COUNT; I++) {
      INT32  Fx = X2 + 12 + (INT32)(I % 2) * (Tw / 2 + 4);
      INT32  Fy = Cy + (INT32)(I / 2) * 18;
      if (gTel.Fans[I].Valid) {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-15a %4u RPM",
                     (UINT32)gTel.Fans[I].EcIndex, gTel.Fans[I].Name, (UINT32)gTel.Fans[I].LiveRpm);
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-15a  N/A", (UINT32)gTel.Fans[I].EcIndex, gTel.Fans[I].Name);
      }
      FbDrawText (&gFb, Fx, Fy, Buf, gTel.Fans[I].Valid ? COL_VERIFIED_TX : COL_TEXT_MUTED, Tw / 2 - 4, FALSE);
    }
  }

  // --- Card 3: Memory & ECC Summary ---
  DrawCard (X1, Y2, ColW, BotH, "Memory & ECC Status (IMC MCMTR + SMBIOS 17)");
  {
    INT32  Cy = Y2 + 36;
    INT32  Lw = 156;
    INT32  Tw = ColW - 24;

    AsciiSPrint (Buf, sizeof (Buf), "%u DIMMs | %u GiB (%u MiB)",
                 (UINT32)gTel.DimmCount, gTel.TotalMemMiB / 1024U, gTel.TotalMemMiB);
    DrawKvRow (X1 + 12, Cy, Lw, Tw, "Installed RAM:", Buf, COL_TEXT);
    Cy += 20;

    AsciiSPrint (Buf, sizeof (Buf), "Capable=%a | Live MCMTR[2] ECC_EN=%a",
                 gCaps.EccCapable ? "YES" : "NO", gCaps.EccActive ? "ACTIVE" : "OFF/N/A");
    DrawKvRow (X1 + 12, Cy, Lw, Tw, "ECC Status:", Buf, gCaps.EccActive ? COL_VERIFIED_TX : COL_TEXT_DIM);
    Cy += 20;

    DrawKvRow (X1 + 12, Cy, Lw, Tw, "SPD XMP 2.0:", gCaps.Xmp20Detected ? "Detected (Page 1 0x0C 0x4A)" : "Not Detected", gCaps.Xmp20Detected ? COL_VERIFIED_TX : COL_TEXT_DIM);
    Cy += 20;

    DrawKvRow (
      X1 + 12, Cy, Lw, Tw,
      "Pre-DXE MRC Gate:",
      gCaps.PreDxeRecoveryVerified ? "Verified (Unlocked)" : "LOCKED (Safety Protected)",
      gCaps.PreDxeRecoveryVerified ? COL_VERIFIED_TX : COL_WARN_TX
      );
    Cy += 22;

    if (gTel.DimmCount > 0) {
      UINTN  Show = (gTel.DimmCount > 2) ? 2 : gTel.DimmCount;
      UINTN  I;
      for (I = 0; I < Show && Cy + 16 < Y2 + BotH - 6; I++) {
        AsciiSPrint (Buf, sizeof (Buf), "%-14a %u MiB  %u MT/s  %u/%u-bit",
                     gTel.Dimms[I].Locator, gTel.Dimms[I].SizeMiB,
                     (UINT32)gTel.Dimms[I].SpeedMHz,
                     (UINT32)gTel.Dimms[I].TotalWidth, (UINT32)gTel.Dimms[I].DataWidth);
        FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_TEXT_DIM, Tw, FALSE);
        Cy += 18;
      }
    }
  }

  // --- Card 4: PCIe / ReBAR & Watchdog Summary ---
  DrawCard (X2, Y2, ColW, BotH, "PCIe / ReBAR & OC Boot Watchdog");
  {
    INT32   Cy = Y2 + 36;
    INT32   Lw = 156;
    INT32   Tw = ColW - 24;
    UINT32  Above4G = 0, Gate70 = 0;

    (VOID)T5810StoreGetField (&gSession, T5810_FID_SETUP_ABOVE_4G, &Above4G);
    (VOID)T5810StoreGetField (&gSession, T5810_FID_SETUP_ABOVE_4G_GATE, &Gate70);

    AsciiSPrint (Buf, sizeof (Buf), "%u devices scanned | 64-bit Aperture: %a",
                 (UINT32)gTel.PciCount, gCaps.Mem64ApertureActive ? "ACTIVE" : "Inactive");
    DrawKvRow (X2 + 12, Cy, Lw, Tw, "PCIe / MMIOH:", Buf, COL_TEXT);
    Cy += 20;

    if (gCaps.ReBarDeviceDetected) {
      AsciiSPrint (Buf, sizeof (Buf), "Detected (Cap=0x%08X) | Target: %a",
                   gCaps.ReBarCapBits, ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode));
      DrawKvRow (X2 + 12, Cy, Lw, Tw, "ReBAR (0x0015):", Buf, COL_VERIFIED_TX);
    } else {
      DrawKvRow (X2 + 12, Cy, Lw, Tw, "ReBAR (0x0015):", "No ExtCap 0x0015 endpoint detected", COL_TEXT_DIM);
    }
    Cy += 20;

    AsciiSPrint (Buf, sizeof (Buf), "Setup +0x2A=%u | Gate +0x70=%u (%a)",
                 Above4G, Gate70, (Gate70 == 0) ? "Stock UI Grayed" : "UI Enabled");
    DrawKvRow (X2 + 12, Cy, Lw, Tw, "Above 4G Decode:", Buf, COL_TEXT);
    Cy += 20;

    AsciiSPrint (Buf, sizeof (Buf), "Attempts=%u/%u | SafeMode=%a | Boots=%u",
                 (UINT32)gModCfg.Watchdog.BootAttemptCount,
                 (UINT32)T5810_WATCHDOG_FAIL_THRESHOLD,
                 gModCfg.Watchdog.SafeModeActive ? "ACTIVE" : "Off",
                 gModCfg.Watchdog.TotalBoots);
    DrawKvRow (X2 + 12, Cy, Lw, Tw, "OC Watchdog:", Buf, gModCfg.Watchdog.SafeModeActive ? COL_SAFE_TX : COL_VERIFIED_TX);
    Cy += 20;

    AsciiSPrint (Buf, sizeof (Buf), "F2=%a | Fallback=%a | Store=%a",
                 gModCfg.F2HookEnabled ? "Armed(P4)" : "Off",
                 FallbackKeyToStr (gModCfg.FallbackSetupKey),
                 gStoresLiveLoaded ? "Loaded" : "Preview");
    DrawKvRow (X2 + 12, Cy, Lw, Tw, "Setup Routing:", Buf, COL_TEXT_DIM);
  }
}

// ---------------------------------------------------------------------------
// Right-Hand Inspector Pane (Tabs 1, 2, 3)
// ---------------------------------------------------------------------------
STATIC
VOID
RenderInspectorPane (
  IN INT32  X,
  IN INT32  Y,
  IN INT32  W,
  IN INT32  H
  )
{
  CHAR8                   Buf[128];
  INT32                   Cy = Y + 36;
  INT32                   Tw = W - 24;
  T5810_LIST_ITEM         *Item;
  CONST T5810_FIELD_DESC  *Desc;
  T5810_FIELD_EVAL        Eval;
  UINT32                  Bg, Bd, Tx;

  DrawCard (X, Y, W, H, "Control Inspector (Requested vs. Actual)");

  if (gTabItemCount == 0 || gSelIdx < 0 || gSelIdx >= (INT32)gTabItemCount) {
    FbDrawText (&gFb, X + 12, Cy, "No controls visible under current hardware policy.", COL_TEXT_DIM, Tw, FALSE);
    return;
  }

  Item = &gTabItems[gSelIdx];

  // Handle synthetic T5810ModConfig Haswell-EP v3 TBU row
  if (Item->Kind == ITEM_KIND_TBU_V3) {
    BOOLEAN  LockedV3 = IsLockedV3 ();
    BOOLEAN  C3On     = FALSE;
    BOOLEAN  C6On     = FALSE;
    BOOLEAN  CStateWarn = IsTbuCStateWarningActive (&C3On, &C6On);

    FbDrawText (&gFb, X + 12, Cy, "Turbo Boost Unlock (Xeon v3)", COL_TEXT, Tw, TRUE);
    Cy += 24;

    if (!LockedV3) {
      FbDrawBadge (&gFb, X + 12, Cy, "Unsupported", COL_UNSUPP_BG, COL_UNSUPP_BD, COL_UNSUPP_TX);
    } else if (gModCfg.ActiveSettings.TbuV3Enabled != gModCfgOrig.ActiveSettings.TbuV3Enabled) {
      FbDrawBadge (&gFb, X + 12, Cy, "Pending", COL_PENDING_BG, COL_PENDING_BD, COL_PENDING_TX);
    } else if (gTel.MicrocodeRevValid &&
               ((gModCfg.ActiveSettings.TbuV3Enabled != 0U && gTel.MicrocodeRev == 0U) ||
                (gModCfg.ActiveSettings.TbuV3Enabled == 0U && gTel.MicrocodeRev != 0U)))
    {
      FbDrawBadge (&gFb, X + 12, Cy, "Verified", COL_VERIFIED_BG, COL_VERIFIED_BD, COL_VERIFIED_TX);
    } else {
      FbDrawBadge (&gFb, X + 12, Cy, "Pending", COL_PENDING_BG, COL_PENDING_BD, COL_PENDING_TX);
    }
    Cy += 28;

    DrawKvRow (X + 12, Cy, 118, Tw, "Store:", "T5810ModConfig v0202 (CRC32)", COL_TEXT);
    Cy += 20;
    DrawKvRow (X + 12, Cy, 118, Tw, "Requested:",
               !LockedV3 ? "0 = Disabled (Locked v3 only)"
                         : (gModCfg.ActiveSettings.TbuV3Enabled ? "1 = On (Rev 0x0 TBU)" : "0 = Off (Stock 0x306F2 Late-Load)"),
               LockedV3 ? COL_TEXT : COL_TEXT_MUTED);
    Cy += 20;
    if (gTel.MicrocodeRevValid) {
      AsciiSPrint (Buf, sizeof (Buf), "0x%08X (%a)", gTel.MicrocodeRev, GetV3TbuStatusStr ());
      DrawKvRow (X + 12, Cy, 118, Tw, "MSR 0x8B Live:", Buf, (gTel.MicrocodeRev == 0U) ? COL_PENDING_TX : COL_VERIFIED_TX);
    } else {
      DrawKvRow (X + 12, Cy, 118, Tw, "MSR 0x8B Live:", "N/A", COL_TEXT_MUTED);
    }
    Cy += 20;
    AsciiSPrint (Buf, sizeof (Buf), "C3 Report=%u (+0x6A) | C6 Report=%u (+0x6B)", (UINT32)C3On, (UINT32)C6On);
    DrawKvRow (X + 12, Cy, 118, Tw, "C-States:", Buf, CStateWarn ? COL_WARN_TX : COL_TEXT_DIM);
    Cy += 24;

    if (CStateWarn) {
      FbFillRect (&gFb, X + 12, Cy, Tw, 52, COL_WARN_BG);
      FbDrawRect (&gFb, X + 12, Cy, Tw, 52, COL_WARN_BD);
      FbDrawTextWrapped (
        &gFb, X + 18, Cy + 4, Tw - 12, 3, 15,
        "STABILITY WARNING: TBU v3 is ON while IntelSetup C3/C6 Report is enabled. Stage 5C-WithTBU DXE requires C3=0 and C6=0 (blocks TBU & reloads stock 0x43 otherwise).",
        COL_WARN_TX
        );
      Cy += 58;
    }

    FbDrawTextWrapped (
      &gFb, X + 12, Cy, Tw, 8, 17,
      "Locked Haswell-EP v3 (0x306F2) only. Off (0): DXE late-loads stock 0x306F2 rev 0x43 across BSP+APs via MSR 0x79. On (1): keeps rev 0x0 and programs all-core turbo ratios (requires C75=1, PEI OcInit=0, C3/C6=0). Broadwell-EP v4 & unlocked CPUs stay disabled (0).",
      COL_TEXT_DIM
      );
    return;
  }

  if (Item->Kind == ITEM_KIND_NVME) {
    FbDrawText (&gFb, X+12, Cy, "EDK2 NVMe Driver", COL_TEXT, Tw, TRUE);
    Cy += 26;
    FbDrawBadge (&gFb, X+12, Cy, "UEFI ONLY   /   EXPERIMENTAL", COL_WARN_BG, COL_WARN_BD, COL_WARN_TX);
    Cy += 34;
    DrawKvRow (X+12, Cy, 118, Tw, "Requested", gModCfg.Edk2NvmeEnable ? "On" : "Off (default)", COL_TEXT);
    Cy += 22;
    DrawKvRow (X+12, Cy, 118, Tw, "Store", "T5810ModConfig v0202", COL_TEXT_DIM);
    Cy += 32;
    Cy += 18 * FbDrawTextWrapped (&gFb, X+12, Cy, Tw, 6, 18,
      "Dell Setup may omit drives owned by EDK2. Legacy/CSM INT 13h boot is unavailable for these drives.",
      COL_WARN_TX);
    Cy += 14;
    FbDrawTextWrapped (&gFb, X+12, Cy, Tw, 9, 18,
      "Requires UEFI Boot List with CSM and legacy ROMs off. Safe Mode or missing policy keeps the stock driver. "
      "Changing the request never transfers ownership during this boot. Press V to check each controller.", COL_TEXT_DIM);
    return;
  }

  // Handle synthetic T5810ModConfig ReBAR rows
  if (Item->Kind == ITEM_KIND_REBAR_ENABLE || Item->Kind == ITEM_KIND_REBAR_SIZE) {
    BOOLEAN  IsEn = (Item->Kind == ITEM_KIND_REBAR_ENABLE);
    FbDrawText (&gFb, X + 12, Cy, IsEn ? "Re-Size BAR Support" : "Re-Size BAR Size Limit", COL_TEXT, Tw, TRUE);
    Cy += 24;

    if (!gCaps.ReBarDeviceDetected) {
      FbDrawBadge (&gFb, X + 12, Cy, "Unsupported", COL_UNSUPP_BG, COL_UNSUPP_BD, COL_UNSUPP_TX);
    } else if (gModCfgDirty) {
      FbDrawBadge (&gFb, X + 12, Cy, "Pending", COL_PENDING_BG, COL_PENDING_BD, COL_PENDING_TX);
    } else {
      FbDrawBadge (&gFb, X + 12, Cy, "Saved", COL_VERIFIED_BG, COL_VERIFIED_BD, COL_VERIFIED_TX);
    }
    Cy += 28;

    DrawKvRow (X + 12, Cy, 118, Tw, "Store:", "T5810ModConfig (CRC32)", COL_TEXT);
    Cy += 20;
    DrawKvRow (X + 12, Cy, 118, Tw, "Current:",
               IsEn ? (gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled")
                    : ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode),
               COL_TEXT);
    Cy += 20;
    AsciiSPrint (Buf, sizeof (Buf), "ExtCap 0x0015 %a (Cap=0x%08X)", gCaps.ReBarDeviceDetected ? "Detected" : "Absent", gCaps.ReBarCapBits);
    DrawKvRow (X + 12, Cy, 118, Tw, "Hardware:", Buf, gCaps.ReBarDeviceDetected ? COL_VERIFIED_TX : COL_TEXT_MUTED);
    Cy += 26;

    FbDrawTextWrapped (
      &gFb, X + 12, Cy, Tw, 8, 18,
      "Enable to stage Above 4G, 64-bit allocation, Dynamic MMIO and a 256 GiB window at 3 TiB. Edit below. Auto selects the largest supported size up to 32 GiB. Off keeps shared settings. Verify after reboot.",
      COL_TEXT_DIM
      );
    return;
  }

  Desc = T5810GetFieldDesc (Item->FieldId);
  if (Desc == NULL) {
    return;
  }
  ZeroMem (&Eval, sizeof (Eval));
  (VOID)T5810EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);
  GetStateColors (Eval.State, &Bg, &Bd, &Tx);

  // Prompt title
  FbDrawText (&gFb, X + 12, Cy, FieldLabel (Desc), COL_TEXT, Tw, TRUE);
  Cy += 24;

  // Requested vs Actual Status Badge
  {
    INT32  Bx = X + 12;
    Bx += FbDrawBadge (&gFb, Bx, Cy, T5810StateToString (Eval.State), Bg, Bd, Tx) + 8;
    if (Eval.UiGrayed) {
      Bx += FbDrawBadge (&gFb, Bx, Cy, "UI GRAYED", COL_WARN_BG, COL_WARN_BD, COL_WARN_TX) + 8;
    }
    if ((Desc->Flags & T5810_FFLAG_PRE_DXE_MRC_RISK) != 0) {
      FbDrawBadge (&gFb, Bx, Cy, "PRE-DXE MRC", COL_SAFE_BG, COL_SAFE_BD, COL_SAFE_TX);
    }
  }
  Cy += 28;

  // Wrapped evaluation reason
  Cy += FbDrawTextWrapped (&gFb, X + 12, Cy, Tw, 3, 17, Eval.Reason, Tx) * 17 + 8;
  FbHLine (&gFb, X + 12, Cy, Tw, COL_BORDER);
  Cy += 10;

  // Exact VarStore, Offset, Bit Width, QID
  AsciiSPrint (Buf, sizeof (Buf), "%a +0x%04X (%u-bit, QID 0x%04X)",
               (Desc->Store == T5810_STORE_INTEL_SETUP) ? "IntelSetup" : "Setup",
               (UINT32)Desc->Offset, (UINT32)Desc->BitWidth, (UINT32)Desc->QuestionId);
  DrawKvRow (X + 12, Cy, 108, Tw, "Location:", Buf, COL_TEXT);
  Cy += 20;

  // Staged / Committed / Actual values
  {
    CHAR8  Dec[48];
    FormatFieldValue (Desc, Eval.StagedValue, Dec, sizeof (Dec));
    AsciiSPrint (Buf, sizeof (Buf), "%a [raw 0x%X]", Dec, Eval.StagedValue);
    DrawKvRow (X + 12, Cy, 108, Tw, "Staged:", Buf, (Eval.StagedValue != Eval.CommittedValue) ? COL_PENDING_TX : COL_TEXT);
    Cy += 20;

    FormatFieldValue (Desc, Eval.CommittedValue, Dec, sizeof (Dec));
    AsciiSPrint (Buf, sizeof (Buf), "%a [raw 0x%X]", Dec, Eval.CommittedValue);
    DrawKvRow (X + 12, Cy, 108, Tw, "Committed:", Buf, COL_TEXT_DIM);
    Cy += 20;

    if (Eval.ActualValid) {
      FormatFieldValue (Desc, Eval.ActualValue, Dec, sizeof (Dec));
      AsciiSPrint (Buf, sizeof (Buf), "%a [raw 0x%X]", Dec, Eval.ActualValue);
      DrawKvRow (X + 12, Cy, 108, Tw, "Live HW:", Buf, COL_VERIFIED_TX);
    } else {
      DrawKvRow (X + 12, Cy, 108, Tw, "Live HW:", "No direct readback MSR/reg", COL_TEXT_MUTED);
    }
    Cy += 20;
  }

  // IFR Bounds & Safety Clamps
  if (Desc->SafeMin == Desc->IfrMin && Desc->SafeMax == Desc->IfrMax)
    AsciiSPrint (Buf, sizeof (Buf), "IFR [%u..%u]", Desc->IfrMin, Desc->IfrMax);
  else
    AsciiSPrint (Buf, sizeof (Buf), "IFR [%u..%u] | Clamp [%u..%u]",
                 Desc->IfrMin, Desc->IfrMax, Desc->SafeMin, Desc->SafeMax);
  DrawKvRow (X + 12, Cy, 108, Tw, "Bounds:", Buf, COL_TEXT_DIM);
  Cy += 20;

  DrawKvRow (
    X + 12, Cy, 108, Tw,
    "HW Validate:",
    Desc->RequiresHardwareValidation ? "REQUIRED on physical T5810" : "Verified in A34 static analysis",
    Desc->RequiresHardwareValidation ? COL_WARN_TX : COL_VERIFIED_TX
    );
  Cy += 24;

  // Special polarity / dependency / Xeon / Pre-DXE callouts
  if ((Desc->Flags & T5810_FFLAG_INVERTED_POLARITY) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 38, COL_WARN_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 38, COL_WARN_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 2, 16, "INVERTED POLARITY (C75 +1271h): raw 0 = Lock Enabled (MSR 0x194[20]=1), raw 1 = Lock Disabled.", COL_WARN_TX);
    Cy += 44;
  }
  if ((Desc->Flags & T5810_FFLAG_PRE_DXE_MRC_RISK) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 48, COL_SAFE_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 48, COL_SAFE_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 3, 15, "PRE_DXE_MRC_RISK: Locked until CMOS/PEI recovery is verified. DXE watchdog cannot catch PEI MRC training hangs.", COL_SAFE_TX);
    Cy += 54;
  }
  if ((Desc->Flags & T5810_FFLAG_XEON_HEDT_GATING) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 36, COL_WARN_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 36, COL_WARN_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 2, 16, "XEON CLAMP: 1/8 A steps. Raw 0x0800 (HEDT unlimited ICC) is blocked on Xeon SKUs (max 0x07F8 = 255.0 A).", COL_WARN_TX);
    Cy += 42;
  }
  if (Desc->DepType == T5810_DEP_UI_GRAYED_WHEN_EQ && Desc->DepFieldId != T5810_FID_NONE) {
    CONST T5810_FIELD_DESC  *Dep = T5810GetFieldDesc (Desc->DepFieldId);
    AsciiSPrint (Buf, sizeof (Buf), "UI Dependency: Stock Setup grays this field when %a == %u.", Dep ? Dep->Prompt : "Gate", Desc->DepValue);
    Cy += FbDrawTextWrapped (&gFb, X + 12, Cy, Tw, 2, 16, Buf, COL_WARN_TX) * 16 + 6;
  }
  if ((Desc->Id == T5810_FID_CPU_C3_REPORT || Desc->Id == T5810_FID_CPU_C6_REPORT) &&
      IsTbuCStateWarningActive (NULL, NULL))
  {
    FbFillRect (&gFb, X + 12, Cy, Tw, 42, COL_WARN_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 42, COL_WARN_BD);
    FbDrawTextWrapped (
      &gFb, X + 18, Cy + 4, Tw - 12, 2, 16,
      "TBU WARNING: Disable both C3 Report (+0x6A) and C6 Report (+0x6B) when Haswell-EP v3 TBU is enabled.",
      COL_WARN_TX
      );
    Cy += 48;
  }

  // Notes
  if (Desc->Notes != NULL && Desc->Notes[0] != '\0' && Cy + 20 < Y + H) {
    INT32  MaxLines = (Y + H - Cy - 8) / 17;
    if (MaxLines > 0) {
      FbDrawText (&gFb, X + 12, Cy, "Notes:", COL_ACCENT, Tw, TRUE);
      Cy += 18;
      FbDrawTextWrapped (&gFb, X + 12, Cy, Tw, MaxLines - 1, 17, Desc->Notes, COL_TEXT_DIM);
    }
  }
}

// ---------------------------------------------------------------------------
// Settings Tabs (Tabs 1: OC & Power, 2: Memory & ECC, 3: PCIe & Storage)
// ---------------------------------------------------------------------------
STATIC
VOID
RenderSettingsTab (
  IN INT32  TopY,
  IN INT32  BotY
  )
{
  INT32  Pad    = 12;
  INT32  FullW  = (INT32)gFb.Width - Pad * 3;
  INT32  LeftW  = (FullW * 61) / 100;
  INT32  RightW = FullW - LeftW;
  INT32  LeftX  = Pad;
  INT32  RightX = Pad * 2 + LeftW;
  INT32  AreaY  = TopY + Pad;
  INT32  AreaH  = BotY - TopY - Pad * 2;
  INT32  ListY  = AreaY;
  INT32  ListH  = AreaH;
  CHAR8  Buf[128];

  if (gActiveTab == TAB_PCIE) {
    INT32 TblH = 170;
    INT32 Ry = AreaY + 32;
    UINTN Rows = 0;
    for (UINTN I = 0; I < mSlots.Count; I++) {
      if (!mSlots.Nodes[I].Bridge) Rows++;
    }
    if (mInventoryPage && (mInventoryPage-1)*6 >= Rows) mInventoryPage = 0;
    DrawCard (LeftX, AreaY, LeftW, TblH, mSlots.Fixture ?
              "Physical slots   /   OVMF fixture      [V] Devices & NVMe owners" :
              gCaps.IsVirtualized ? "PCI inventory   /   Q35      [V] Devices & NVMe owners" :
              "Physical slots   /   A34      [V] Devices & NVMe owners");
    FbDrawText (&gFb, LeftX+12, Ry, mInventoryPage ?
                "Slot    Endpoint   Link     NVMe owner       VID:DID     Capabilities" :
                "Slot  Root    State       Saved IFR   Detected links  (function / width / Gen)", COL_ACCENT, LeftW-24, FALSE);
    Ry += 20;
    if (!mInventoryPage) {
      STATIC CONST CHAR8 *Roots[] = {"01.0","02.0","1C.2","03.0","1C.4","1C.1"};
      STATIC CONST UINT16 Offsets[] = {0x534,0x52C,0,0x530,0,0};
      for (UINTN I = 0; I < SLOT_COUNT; I++) {
        PHYSICAL_SLOT *S = &mSlots.Slots[I];
        CHAR8 Saved[24], Links[64];
        AsciiStrCpyS (Saved, sizeof (Saved), Offsets[I] ? "Unknown" : "-");
        if (Offsets[I] && gStoresLiveLoaded) {
          UINTN Port = I == 0 ? 0 : (I == 1 ? 1 : 2);
          FormatFieldValue (T5810GetFieldDesc ((T5810_FIELD_ID)(T5810_FID_IIO_PORT1_BIFURC + Port)),
                            gSession.IntelOriginal[Offsets[I]], Saved, sizeof (Saved));
        }
        Links[0] = 0;
        for (UINTN F = 0; F < 4; ++F) {
          if (!(S->Functions & (1U << F))) continue;
          CHAR8 L[16];
          if (S->Width[F]) AsciiSPrint (L, sizeof (L), "%c:x%u/G%u ", 'A'+(UINT32)F, S->Width[F], S->Gen[F]);
          else AsciiSPrint (L, sizeof (L), "%c:-- ", 'A'+(UINT32)F);
          AsciiStrCatS (Links, sizeof (Links), L);
        }
        AsciiSPrint (Buf, sizeof (Buf), " %u    %a    %-10a  %-10a  %a%a",
                     (UINT32)I+1, Roots[I], SlotState (&mSlots,I+1), Saved,
                     Links[0] ? Links : "Unmapped", S->Conflict ? "! conflict" : (S->Bridge ? "switch" : ""));
        FbDrawText (&gFb, LeftX+12, Ry, Buf, S->Conflict ? COL_WARN_TX :
                    (S->Endpoints ? COL_VERIFIED_TX : COL_TEXT_DIM), LeftW-24, FALSE);
        Ry += 18;
      }
    } else {
      UINTN K = 0;
      for (UINTN I = 0; I < mSlots.Count; ++I) {
        PCI_NODE *N = &mSlots.Nodes[I];
        CHAR8 Slot[12], Device[16];
        if (N->Bridge || K++ < (mInventoryPage-1)*6) continue;
        if (K > mInventoryPage*6) break;
        if (N->Slot && !mSlots.Slots[N->Slot-1].Conflict) AsciiSPrint (Slot,sizeof (Slot),"%u",N->Slot);
        else AsciiStrCpyS (Slot, sizeof (Slot), "?");
        if (N->Vendor) AsciiSPrint (Device, sizeof (Device), "%04X:%04X", N->Vendor, N->Device);
        else AsciiStrCpyS (Device, sizeof (Device), "-");
        AsciiSPrint (Buf, sizeof (Buf), " %-6a %02X:%02X.%u    x%u G%u    %-16a %-11a %a %a", Slot,
                     N->Bus,N->Dev,N->Fn,N->Width,N->Gen,N->Nvme ? N->Owner : "-", Device,
                     N->Rebar ? "ReBAR" : "", N->Sriov ? "SR-IOV" : "");
        FbDrawText (&gFb, LeftX+12, Ry, Buf, N->Nvme ? COL_VERIFIED_TX : COL_TEXT_DIM, LeftW-24, FALSE);
        Ry += 18;
      }
    }
    ListY = AreaY + TblH + 10;
    ListH = AreaH - TblH - 10;
  }

  // Left Settings Card
  {
    CONST CHAR8  *CardTitle = "Power limits, current limits and CPU idle states";
    if (gActiveTab == TAB_OC_POWER) {
      CardTitle = "Overclocking, Turbo Ratios, Power Limits & FIVR Voltages";
    } else if (gActiveTab == TAB_MEMORY) {
      CardTitle = "Memory & ECC Controls (Pre-DXE MRC Protected)";
    } else if (gActiveTab == TAB_PCIE) {
      CardTitle = "PCIe & storage    /    Requested settings and port references";
    }
    DrawCard (LeftX, ListY, LeftW, ListH, CardTitle);
  }

  // Sub-header policy bar inside left card
  {
    INT32  SubY = ListY + 32;
    if (gActiveTab == TAB_MEMORY && !gCaps.PreDxeRecoveryVerified) {
      FbFillRect (&gFb, LeftX + 8, SubY, LeftW - 16, 22, COL_SAFE_BG);
      FbDrawRect (&gFb, LeftX + 8, SubY, LeftW - 16, 22, COL_SAFE_BD);
      FbDrawText (&gFb, LeftX + 14, SubY + 3, "PRE_DXE_MRC_RISK: Edits locked until CMOS/PEI recovery path is verified.", COL_SAFE_TX, LeftW - 28, FALSE);
    } else if (gActiveTab == TAB_PCIE) {
      FbDrawText (&gFb, LeftX+12, SubY+3,
        "Dell BifurcationData may replace saved splits. Port policies are read-only.", COL_WARN_TX, LeftW-24, FALSE);
    } else if (gActiveTab == TAB_OC_POWER && IsTbuCStateWarningActive (NULL, NULL)) {
      FbFillRect (&gFb, LeftX + 8, SubY, LeftW - 16, 22, COL_WARN_BG);
      FbDrawRect (&gFb, LeftX + 8, SubY, LeftW - 16, 22, COL_WARN_BD);
      FbDrawText (&gFb, LeftX + 14, SubY + 3, "WARNING: TBU v3 ON with C3/C6 Report enabled - disable C3 & C6 Report for TBU!", COL_WARN_TX, LeftW - 28, TRUE);
    } else {
      AsciiSPrint (
        Buf, sizeof (Buf),
        "Policy [%a]: %u visible, %u gated/hidden  |  [H] %a",
        T5810ArchetypeToString (T5810ClassifyCpu (&gCaps)),
        (UINT32)gTabItemCount,
        (UINT32)gTabHiddenCount,
        gShowHidden ? "Hide Gated" : "Show All"
        );
      FbDrawText (&gFb, LeftX + 12, SubY + 3, Buf, COL_TEXT_DIM, LeftW - 24, FALSE);
    }
  }

  // Scrollable control rows
  {
    INT32  RowsTop   = ListY + 60;
    INT32  RowsH     = ListH - 68;
    INT32  VisRows   = (RowsH > gListRowHeight) ? (RowsH / gListRowHeight) : 1;
    INT32  RowIdx;

    gListAreaRect.X = LeftX + 6;
    gListAreaRect.Y = RowsTop;
    gListAreaRect.W = LeftW - 12;
    gListAreaRect.H = VisRows * gListRowHeight;

    if (gSelIdx < gScrollTop) {
      gScrollTop = gSelIdx;
    }
    if (gSelIdx >= gScrollTop + VisRows) {
      gScrollTop = gSelIdx - VisRows + 1;
    }
    if (gScrollTop < 0) {
      gScrollTop = 0;
    }

    for (RowIdx = 0; RowIdx < VisRows && (gScrollTop + RowIdx) < (INT32)gTabItemCount; RowIdx++) {
      INT32                   Idx     = gScrollTop + RowIdx;
      INT32                   Ry      = RowsTop + RowIdx * gListRowHeight;
      BOOLEAN                 IsSel   = (Idx == gSelIdx);
      BOOLEAN                 IsHover = gMouseVisible && RectContains ((T5810_RECT){ LeftX + 6, Ry, LeftW - 12, gListRowHeight }, gMouseX, gMouseY);
      T5810_LIST_ITEM         *Item   = &gTabItems[Idx];
      UINT32                  RowBg   = IsSel ? COL_ROW_SEL : (IsHover ? COL_ROW_HOVER : ((RowIdx & 1) ? COL_PANEL_ALT : COL_PANEL));
      CHAR8                   ValStr[48];
      UINT32                  Bg, Bd, Tx;
      CONST CHAR8             *Label;
      CONST CHAR8             *BadgeTxt;
      UINT32                  LabelCol = COL_TEXT;

      FbFillRect (&gFb, LeftX + 6, Ry, LeftW - 12, gListRowHeight - 1, RowBg);
      if (IsSel) {
        INT32 Stripe;
        for (Stripe = 0; Stripe < gListRowHeight - 1; Stripe++) {
          INT32 Dx;
          for (Dx = 0; Dx < LeftW - 20; Dx += 8) {
            FbHLine (&gFb, LeftX + 6 + Dx + (Stripe / 2) % 8, Ry + Stripe, 3, 0x310302U);
          }
        }
        FbFillRect (&gFb, LeftX + 6, Ry, 3, gListRowHeight - 1, COL_ACCENT);
      }

      if (Item->Kind == ITEM_KIND_TBU_V3) {
        BOOLEAN  LockedV3 = IsLockedV3 ();
        Label = "Turbo Boost Unlock (Xeon v3)";
        if (!LockedV3) {
          AsciiSPrint (ValStr, sizeof (ValStr), "Disabled (0)");
          BadgeTxt = "Unsupported"; GetStateColors (T5810_STATE_UNSUPPORTED, &Bg, &Bd, &Tx);
          LabelCol = COL_TEXT_MUTED;
        } else {
          AsciiSPrint (ValStr, sizeof (ValStr), "%a",
                       gModCfg.ActiveSettings.TbuV3Enabled ? "On (Rev 0x0 TBU)" : "Off (Stock 0x306F2)");
          if (gModCfg.ActiveSettings.TbuV3Enabled != gModCfgOrig.ActiveSettings.TbuV3Enabled) {
            BadgeTxt = "Pending"; GetStateColors (T5810_STATE_PENDING, &Bg, &Bd, &Tx);
          } else if (gTel.MicrocodeRevValid &&
                     ((gModCfg.ActiveSettings.TbuV3Enabled != 0U && gTel.MicrocodeRev == 0U) ||
                      (gModCfg.ActiveSettings.TbuV3Enabled == 0U && gTel.MicrocodeRev != 0U)))
          {
            BadgeTxt = "Verified"; GetStateColors (T5810_STATE_VERIFIED, &Bg, &Bd, &Tx);
          } else {
            BadgeTxt = "Pending"; GetStateColors (T5810_STATE_PENDING, &Bg, &Bd, &Tx);
          }
        }
      } else if (Item->Kind == ITEM_KIND_NVME) {
        Label = "EDK2 NVMe Driver (UEFI only)";
        AsciiSPrint (ValStr, sizeof (ValStr), "%a", gModCfg.Edk2NvmeEnable ? "On" : "Off (default)");
        BadgeTxt = gModCfg.Edk2NvmeEnable != gModCfgOrig.Edk2NvmeEnable ? "Pending" : "Experimental";
        GetStateColors (T5810_STATE_PENDING, &Bg, &Bd, &Tx);
      } else if (Item->Kind == ITEM_KIND_REBAR_ENABLE || Item->Kind == ITEM_KIND_REBAR_SIZE) {
        BOOLEAN  IsEn = (Item->Kind == ITEM_KIND_REBAR_ENABLE);
        Label = IsEn ? "Re-Size BAR Support" : "Re-Size BAR Size Limit";
        AsciiSPrint (ValStr, sizeof (ValStr), "%a",
                     IsEn ? (gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled")
                          : ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode));
        if (!gCaps.ReBarDeviceDetected) {
          BadgeTxt = "Unsupported"; GetStateColors (T5810_STATE_UNSUPPORTED, &Bg, &Bd, &Tx);
          LabelCol = COL_TEXT_MUTED;
        } else if (gModCfgDirty) {
          BadgeTxt = "Pending"; GetStateColors (T5810_STATE_PENDING, &Bg, &Bd, &Tx);
        } else {
          BadgeTxt = "Saved"; GetStateColors (T5810_STATE_VERIFIED, &Bg, &Bd, &Tx);
        }
      } else {
        CONST T5810_FIELD_DESC  *Desc = T5810GetFieldDesc (Item->FieldId);
        T5810_FIELD_EVAL        Eval;
        ZeroMem (&Eval, sizeof (Eval));
        (VOID)T5810EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);

        Label = FieldLabel (Desc);
        FormatFieldValue (Desc, Eval.StagedValue, ValStr, sizeof (ValStr));
        BadgeTxt = T5810StateToString (Eval.State);
        GetStateColors (Eval.State, &Bg, &Bd, &Tx);
        if (!Eval.Editable || Eval.UiGrayed) {
          LabelCol = COL_TEXT_DIM;
        }
      }

      FbDrawText (&gFb, LeftX + 14, Ry + 4, Label, IsSel ? 0xFFDA14U : LabelCol, LeftW - 322, IsSel);
      FbDrawText (&gFb, LeftX + LeftW - 302, Ry + 4, ValStr, IsSel ? 0xFFDA14U : COL_TEXT_DIM, 184, IsSel);
      FbDrawBadge (&gFb, LeftX + LeftW - 112, Ry + 2, BadgeTxt, Bg, Bd, Tx);
    }

    // Minimal scroll indicator
    if ((INT32)gTabItemCount > VisRows) {
      INT32  TrackH = VisRows * gListRowHeight;
      INT32  ThumbH = (TrackH * VisRows) / (INT32)gTabItemCount;
      INT32  ThumbY;
      if (ThumbH < 20) {
        ThumbH = 20;
      }
      ThumbY = RowsTop + ((TrackH - ThumbH) * gScrollTop) / ((INT32)gTabItemCount - VisRows);
      FbFillRect (&gFb, LeftX + LeftW - 5, RowsTop, 3, TrackH, COL_PANEL_HEADER);
      FbFillRect (&gFb, LeftX + LeftW - 5, ThumbY, 3, ThumbH, COL_ACCENT);
    }
  }

  // Right-Hand Inspector Pane
  RenderInspectorPane (RightX, AreaY, RightW, AreaH);
}

// ---------------------------------------------------------------------------
// Tab 4: Hardware & Fans
// ---------------------------------------------------------------------------
STATIC
VOID
RenderHardwareFansTab (
  IN INT32  TopY,
  IN INT32  BotY
  )
{
  INT32  Pad   = 12;
  INT32  ColW  = ((INT32)gFb.Width - Pad * 3) / 2;
  INT32  AreaH = BotY - TopY - Pad * 2;
  INT32  X1    = Pad;
  INT32  X2    = Pad * 2 + ColW;
  INT32  Y1    = TopY + Pad;
  CHAR8  Buf[128];
  UINTN  I;

  // Left: 9-Sensor Thermal Table + CPU MSR Complements
  DrawCard (X1, Y1, ColW, AreaH, "Precision T5810 Thermal Probes (EC Category 0x03, 9 Channels)");
  {
    INT32  Cy = Y1 + 36;
    INT32  Tw = ColW - 24;

    FbDrawText (&gFb, X1 + 12, Cy, "EC  Sensor Name        Location     Reading    Health  Source", COL_ACCENT, Tw, FALSE);
    Cy += 20;
    FbHLine (&gFb, X1 + 12, Cy - 2, Tw, COL_BORDER);

    for (I = 0; I < T5810_EC_TEMP_COUNT; I++) {
      T5810_EC_TEMP_SENSOR  *T = &gTel.Temps[I];
      CHAR8                 ValStr[16];
      CONST CHAR8           *Hlth = (T->HealthStatus == 3) ? "OK" : ((T->HealthStatus == 6) ? "Absent" : "Warn");
      CONST CHAR8           *Src  = T->IsSynthetic ? "Mock" : (T->Valid ? "PwsEc" : "N/A");

      if (T->Valid) {
        AsciiSPrint (ValStr, sizeof (ValStr), "%2d.%1d%cC", T->TempDeciC / 10, (T->TempDeciC >= 0) ? (T->TempDeciC % 10) : ((-T->TempDeciC) % 10), T5810_CH_DEGREE);
      } else {
        AsciiSPrint (ValStr, sizeof (ValStr), "N/A");
      }

      if ((I & 1) != 0) {
        FbFillRect (&gFb, X1 + 8, Cy, ColW - 16, 22, COL_PANEL_ALT);
      }
      AsciiSPrint (Buf, sizeof (Buf), "%02u  %-18a %-12a %-10a %-7a %a",
                   (UINT32)T->EcIndex, T->Name, T->Location, ValStr, Hlth, Src);
      FbDrawText (&gFb, X1 + 12, Cy + 3, Buf, T->Valid ? COL_TEXT : COL_TEXT_MUTED, Tw, FALSE);
      Cy += 23;
    }

    Cy += 12;
    FbHLine (&gFb, X1 + 12, Cy, Tw, COL_BORDER);
    Cy += 12;
    FbDrawText (&gFb, X1 + 12, Cy, "CPU Architectural Thermal & Voltage MSRs (Read-Only):", COL_ACCENT, Tw, TRUE);
    Cy += 22;

    if (gTel.CoreTempValid || gTel.PkgTempValid) {
      AsciiSPrint (Buf, sizeof (Buf), "TjMax (0x1A2): %u%cC  |  Core (0x19C): %u%cC  |  Package (0x1B1): %u%cC",
                   gTel.TjMaxC, T5810_CH_DEGREE, gTel.CoreTempC, T5810_CH_DEGREE, gTel.PkgTempC, T5810_CH_DEGREE);
      FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_VERIFIED_TX, Tw, FALSE);
    } else {
      FbDrawText (&gFb, X1 + 12, Cy, "MSR 0x1A2 / 0x19C / 0x1B1: N/A outside native Dell T5810 A34", COL_TEXT_MUTED, Tw, FALSE);
    }
    Cy += 22;

    FbDrawTextWrapped (
      &gFb, X1 + 12, Cy, Tw, 3, 17,
      "Note: DellAdvSysMgmtConfigDxe confirms 0 EC Voltage/Current/PSU probes on the single-PSU T5810 SKU. Live EC 0xC9 temperature units (0.1 C vs 1 C) await physical T5810 verification.",
      COL_TEXT_DIM
      );
  }

  // Right Top: 5-Fan Tachometer Table
  {
    INT32  FanH = (AreaH * 48) / 100;
    INT32  BotCardY = Y1 + FanH + Pad;
    INT32  BotCardH = AreaH - FanH - Pad;
    INT32  Cy = Y1 + 36;
    INT32  Tw = ColW - 24;

    DrawCard (X2, Y1, ColW, FanH, "Cooling Fans (EC Category 0x04, Non-Contiguous Indices 0,2,3,4,6)");
    FbDrawText (&gFb, X2 + 12, Cy, "EC  Fan Channel        Assoc   Live RPM   Nominal   Health", COL_ACCENT, Tw, FALSE);
    Cy += 20;
    FbHLine (&gFb, X2 + 12, Cy - 2, Tw, COL_BORDER);

    for (I = 0; I < T5810_EC_FAN_COUNT; I++) {
      T5810_EC_FAN_SENSOR  *F = &gTel.Fans[I];
      CHAR8                LiveStr[16];
      CHAR8                NomStr[16];

      if (F->Valid) {
        AsciiSPrint (LiveStr, sizeof (LiveStr), "%4u RPM", (UINT32)F->LiveRpm);
        AsciiSPrint (NomStr, sizeof (NomStr), "%4u RPM", (UINT32)F->NominalRpm);
      } else {
        AsciiSPrint (LiveStr, sizeof (LiveStr), "N/A");
        AsciiSPrint (NomStr, sizeof (NomStr), "N/A");
      }
      if ((I & 1) != 0) {
        FbFillRect (&gFb, X2 + 8, Cy, ColW - 16, 22, COL_PANEL_ALT);
      }
      AsciiSPrint (Buf, sizeof (Buf), "%02u  %-18a T%u      %-10a %-9a %a",
                   (UINT32)F->EcIndex, F->Name, (UINT32)F->AssocTempIdx, LiveStr, NomStr,
                   (F->HealthStatus == 3) ? "OK" : "Absent");
      FbDrawText (&gFb, X2 + 12, Cy + 3, Buf, F->Valid ? COL_VERIFIED_TX : COL_TEXT_MUTED, Tw, FALSE);
      Cy += 23;
    }

    // Right Bottom: EC Protocol Availability & Future S3 Override Placeholder
    DrawCard (X2, BotCardY, ColW, BotCardH, "EC Protocol Status & Future S3 Fan Policy (Read-Only)");
    Cy = BotCardY + 36;
    DrawKvRow (X2 + 12, Cy, 190, Tw, "DellEcIo (A48E3FDC):", gTel.DellEcIoPresent ? "Installed (0x910/0x911 + SMM)" : "Not Present (OVMF/Non-A34)", gTel.DellEcIoPresent ? COL_VERIFIED_TX : COL_TEXT_DIM);
    Cy += 20;
    DrawKvRow (X2 + 12, Cy, 190, Tw, "PwsEc (94FBA9BC):", gTel.PwsEcPresent ? "Installed (EC Cmd 0xC9)" : (gTel.TelemetryIsMock ? "Mocked in OVMF" : "Not Present"), gTel.PwsEcPresent ? COL_VERIFIED_TX : COL_UNKNOWN_TX);
    Cy += 20;
    DrawKvRow (X2 + 12, Cy, 190, Tw, "AdvSysMgmt (B773A3E7):", gTel.AdvSysMgmtPresent ? "Installed (9T / 5F)" : "Using verified A34 map (9T / 5F)", COL_TEXT_DIM);
    Cy += 26;

    FbFillRect (&gFb, X2 + 12, Cy, Tw, BotCardH - (Cy - BotCardY) - 12, COL_PANEL_ALT);
    FbDrawRect (&gFb, X2 + 12, Cy, Tw, BotCardH - (Cy - BotCardY) - 12, COL_BORDER);
    FbDrawText (&gFb, X2 + 20, Cy + 8, "Future S3-Persistent Fan Curve Overrides (Read-Only Placeholder)", COL_WARN_TX, Tw - 16, TRUE);
    FbDrawTextWrapped (
      &gFb, X2 + 20, Cy + 28, Tw - 16, 4, 17,
      "Phase 3 strictly forbids issuing EC write commands (PwsEc +0x60/+0xC0/+0xC8/+0xE0/+0xE8 or DellEcIo Cmd 0x57). Custom fan floors and S3 resume persistence remain deferred until physical T5810 thermal logs are captured.",
      COL_TEXT_DIM
      );
  }
}

// ---------------------------------------------------------------------------
// Tab 5: Raw HII / Fallback
// ---------------------------------------------------------------------------
STATIC
VOID
RenderRawHiiTab (
  IN INT32  TopY,
  IN INT32  BotY
  )
{
  INT32  Pad    = 12;
  INT32  FullW  = (INT32)gFb.Width - Pad * 3;
  INT32  LeftW  = (FullW * 64) / 100;
  INT32  RightW = FullW - LeftW;
  INT32  LeftX  = Pad;
  INT32  RightX = Pad * 2 + LeftW;
  INT32  AreaY  = TopY + Pad;
  INT32  AreaH  = BotY - TopY - Pad * 2;
  CHAR8  Buf[128];

  // Left: Live HII Package / FormSet Enumerator
  AsciiSPrint (Buf, sizeof (Buf), "Live HII Database Enumerator (%u Package Lists Loaded)", (UINT32)gTel.HiiCount);
  DrawCard (LeftX, AreaY, LeftW, AreaH, Buf);
  {
    INT32  RowsTop = AreaY + 54;
    INT32  VisRows = (AreaH - 64) / 22;
    INT32  Row;

    FbDrawText (&gFb, LeftX + 12, AreaY + 34, "#   Type   Title / FormSet                 FormSet / PackageList GUID             Size", COL_ACCENT, LeftW - 24, FALSE);
    FbHLine (&gFb, LeftX + 12, AreaY + 51, LeftW - 24, COL_BORDER);

    if (gTel.HiiCount == 0) {
      FbDrawText (&gFb, LeftX + 12, RowsTop + 8, "EFI_HII_DATABASE_PROTOCOL returned 0 package lists.", COL_TEXT_DIM, LeftW - 24, FALSE);
    } else {
      if (gHiiSel >= (INT32)gTel.HiiCount) {
        gHiiSel = (INT32)gTel.HiiCount - 1;
      }
      if (gHiiSel < gHiiScroll) {
        gHiiScroll = gHiiSel;
      }
      if (gHiiSel >= gHiiScroll + VisRows) {
        gHiiScroll = gHiiSel - VisRows + 1;
      }

      for (Row = 0; Row < VisRows && (gHiiScroll + Row) < (INT32)gTel.HiiCount; Row++) {
        INT32                   Idx = gHiiScroll + Row;
        T5810_HII_FORMSET_INFO  *H  = &gTel.HiiForms[Idx];
        INT32                   Ry  = RowsTop + Row * 22;
        BOOLEAN                 Sel = (Idx == gHiiSel);

        FbFillRect (&gFb, LeftX + 6, Ry, LeftW - 12, 21, Sel ? COL_ROW_SEL : ((Row & 1) ? COL_PANEL_ALT : COL_PANEL));
        if (Sel) {
          FbFillRect (&gFb, LeftX + 6, Ry, 3, 21, COL_ACCENT);
        }
        AsciiSPrint (
          Buf, sizeof (Buf),
          "%02u  %-5a %-30a %08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X %5uB",
          (UINT32)(Idx + 1),
          H->HasForms ? "FORM" : "RSRC",
          H->Title,
          H->FormSetGuid.Data1, (UINT32)H->FormSetGuid.Data2, (UINT32)H->FormSetGuid.Data3,
          (UINT32)H->FormSetGuid.Data4[0], (UINT32)H->FormSetGuid.Data4[1],
          (UINT32)H->FormSetGuid.Data4[2], (UINT32)H->FormSetGuid.Data4[3],
          (UINT32)H->FormSetGuid.Data4[4], (UINT32)H->FormSetGuid.Data4[5],
          (UINT32)H->FormSetGuid.Data4[6], (UINT32)H->FormSetGuid.Data4[7],
          H->ByteSize
          );
        FbDrawText (&gFb, LeftX + 12, Ry + 3, Buf, H->HasForms ? COL_TEXT : COL_TEXT_DIM, LeftW - 22, Sel);
      }
    }
  }

  // Right: Stock Setup Fallback & F2 Routing Architecture
  DrawCard (RightX, AreaY, RightW, AreaH, "Stock Dell Setup Fallback & F2 Routing");
  {
    INT32  Cy = AreaY + 38;
    INT32  Tw = RightW - 24;

    DrawKvRow (RightX + 12, Cy, 128, Tw, "Fallback Key:", FallbackKeyToStr (gModCfg.FallbackSetupKey), COL_VERIFIED_TX);
    Cy += 22;
    DrawKvRow (RightX + 12, Cy, 128, Tw, "F2 Custom Hook:", gModCfg.F2HookEnabled ? "Configured (Phase 4)" : "Disabled (Stock F2)", COL_TEXT);
    Cy += 22;
    DrawKvRow (RightX + 12, Cy, 128, Tw, "Safe Mode:", gModCfg.Watchdog.SafeModeActive ? "ACTIVE (Bypassing F2 Hook)" : "Inactive", gModCfg.Watchdog.SafeModeActive ? COL_SAFE_TX : COL_VERIFIED_TX);
    Cy += 28;

    FbHLine (&gFb, RightX + 12, Cy, Tw, COL_BORDER);
    Cy += 14;
    FbDrawText (&gFb, RightX + 12, Cy, "Verified A34 POST Routing:", COL_ACCENT, Tw, TRUE);
    Cy += 22;
    Cy += FbDrawTextWrapped (
            &gFb, RightX + 12, Cy, Tw, 8, 18,
            "On BIOS A34, DellHotKeyHandlerDxe intercepts F2 (scan 0x0C) and invokes AMI_POST_MANAGER_PROTOCOL (8A91B1E1-...) to enter AMITSE stock Setup.\nPhase 4 T5810ModInitDxe wraps this protocol cleanly: F2 launches T5810Gui.efi while Shift+F2 / F1 (or Safe Mode after 2 failed boots) hands off directly to unmodified stock Dell Setup.",
            COL_TEXT_DIM
            ) * 18 + 16;

    FbFillRect (&gFb, RightX + 12, Cy, Tw, 34, COL_ACCENT_SOFT);
    FbDrawRect (&gFb, RightX + 12, Cy, Tw, 34, COL_ACCENT);
    FbDrawText (&gFb, RightX + 20, Cy + 9, "Press [F1] or [Shift+F2] for Fallback Preview", COL_TEXT, Tw - 16, TRUE);
  }
}

// ---------------------------------------------------------------------------
// Modals: F10 Save/Diff, F9 OC Profiles/Watchdog, F1 Fallback Preview
// ---------------------------------------------------------------------------
STATIC
VOID
RenderModal (
  VOID
  )
{
  INT32  W  = (INT32)gFb.Width;
  INT32  H  = (INT32)gFb.Height;
  INT32  Mw = (W > 940) ? 860 : (W - 48);
  INT32  Mh = (H > 620) ? 460 : (H - 80);
  INT32  Mx = (W - Mw) / 2;
  INT32  My = (H - Mh) / 2;
  CHAR8  Buf[128];

  FbDimOverlay (&gFb);
  FbFillRect (&gFb, Mx, My, Mw, Mh, COL_PANEL);
  FbDrawRect (&gFb, Mx, My, Mw, Mh, COL_ACCENT);
  FbFillRect (&gFb, Mx + 1, My + 1, Mw - 2, 30, COL_PANEL_HEADER);
  FbHLine (&gFb, Mx + 1, My + 31, Mw - 2, COL_BORDER);
  gModalBtnCount = 0;

  if (gModal == MODAL_SAVE_F10) {
    UINTN        DiffCount = T5810StoreComputeDiff (&gSession, gDiffs, T5810_FID_COUNT);
    CONST CHAR8  *BlockReason = NULL;
    BOOLEAN      CanWrite = T5810CanWriteNvram (&gCaps, &BlockReason);
    INT32        Cy = My + 42;
    UINTN        I;

    FbDrawText (&gFb, Mx + 14, My + 8, "Save & Exit - Staged Configuration Diff Review [F10]", COL_TEXT, Mw - 28, TRUE);

    if (!CanWrite) {
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 34, COL_WARN_BG);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 34, COL_WARN_BD);
      AsciiSPrint (Buf, sizeof (Buf), "WRITE-PROTECTED: %a", BlockReason ? BlockReason : "Blocked by safety gate");
      FbDrawText (&gFb, Mx + 22, Cy + 9, Buf, COL_WARN_TX, Mw - 44, TRUE);
      Cy += 44;
    } else {
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 28, COL_VERIFIED_BG);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 28, COL_VERIFIED_BD);
      FbDrawText (&gFb, Mx + 22, Cy + 6, T5810_OVMF_MOCK_BUILD ? "OVMF mock writes to guest pflash." : "ACTIVE WithTBU - Commit writes real firmware variables.", COL_VERIFIED_TX, Mw - 44, FALSE);
      Cy += 38;
    }

    if (IsTbuCStateWarningActive (NULL, NULL)) {
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 24, COL_WARN_BG);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 24, COL_WARN_BD);
      FbDrawText (&gFb, Mx + 22, Cy + 4, "WARNING: TBU v3 ON while C3/C6 Report enabled - DXE will block TBU & reload 0x43!", COL_WARN_TX, Mw - 44, TRUE);
      Cy += 30;
    }

    FbDrawText (&gFb, Mx + 14, Cy, "Control                        Store + Offset        Old -> New", COL_ACCENT, Mw - 28, FALSE);
    Cy += 20;
    FbHLine (&gFb, Mx + 14, Cy - 2, Mw - 28, COL_BORDER);

    if (DiffCount == 0 && !gModCfgDirty) {
      FbDrawText (&gFb, Mx + 14, Cy + 8, "No staged changes pending.", COL_TEXT_DIM, Mw - 28, FALSE);
    } else {
      UINTN  MaxShow = (UINTN)((My + Mh - 70 - Cy) / 20);
      for (I = 0; I < DiffCount && I < MaxShow; I++) {
        CONST T5810_FIELD_DESC  *Desc = T5810GetFieldDesc (gDiffs[I].FieldId);
        CHAR8                   OldS[32], NewS[32];
        FormatFieldValue (Desc, gDiffs[I].OldValue, OldS, sizeof (OldS));
        FormatFieldValue (Desc, gDiffs[I].NewValue, NewS, sizeof (NewS));
        AsciiSPrint (Buf, sizeof (Buf), "%-30a %-10a +0x%04X   %a -> %a",
                     FieldLabel (Desc),
                     (Desc->Store == T5810_STORE_INTEL_SETUP) ? "IntelSetup" : "Setup",
                     (UINT32)Desc->Offset, OldS, NewS);
        FbDrawText (&gFb, Mx + 14, Cy, Buf, COL_PENDING_TX, Mw - 28, FALSE);
        Cy += 20;
      }
      if (gModCfgDirty && Cy + 20 < My + Mh - 64) {
        T5810_OC_PROFILE *Profile = &gModCfg.ActiveSettings;
        AsciiSPrint (Buf, sizeof (Buf), "%-30a %-18a  ReBAR=%u Size=%a TBUv3=%u NVMe=%u",
                     "T5810ModConfig Active", "ModConfig CRC32",
                     (UINT32)gModCfg.ActiveSettings.ReBarEnabled,
                     ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode),
                     (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, (UINT32)gModCfg.Edk2NvmeEnable);
        FbDrawText (&gFb, Mx + 14, Cy, Buf, COL_PENDING_TX, Mw - 28, FALSE);
        if (Cy + 40 < My + Mh - 64) {
          AsciiSPrint (Buf, sizeof (Buf), "DXE PL %u/%uW  Imax %uA  Core/Ring %ux/%ux  VCCIN %umV  Ovr %u/%u  Off %d/%d/%d/%d",
                       (UINT32)Profile->Pl1Watts, (UINT32)Profile->Pl2Watts,
                       (UINT32)(Profile->CurrentLimitRaw / 8U),
                       (UINT32)Profile->CoreMaxOcRatio, (UINT32)Profile->ClrMaxOcRatio,
                       (UINT32)Profile->SvidVccinOverrideMv,
                       (UINT32)Profile->CoreVoltOverrideMv, (UINT32)Profile->ClrVoltOverrideMv,
                       (INT32)Profile->CoreOffsetMv, (INT32)Profile->ClrOffsetMv,
                       (INT32)Profile->UncoreOffsetMv, (INT32)Profile->VccuOffsetMv);
          FbDrawText (&gFb, Mx + 14, Cy + 20, Buf, COL_PENDING_TX, Mw - 28, FALSE);
        }
      }
    }

    // Modal action buttons
    {
      STATIC CONST CHAR8  *Btns[4] = { "[C] Commit & Verify", "[D] Discard All", "[X] Exit GUI", "[ESC] Cancel" };
      INT32               Bx = Mx + 16;
      INT32               By = My + Mh - 46;
      for (I = 0; I < 4; I++) {
        INT32    Bw  = (INT32)AsciiStrLen (Btns[I]) * 8 + 20;
        BOOLEAN  Sel = ((INT32)I == gModalSel);
        gModalBtnRects[I] = (T5810_RECT){ Bx, By, Bw, 30 };
        FbFillRect (&gFb, Bx, By, Bw, 30, Sel ? COL_ACCENT_SOFT : COL_PANEL_HEADER);
        FbDrawRect (&gFb, Bx, By, Bw, 30, Sel ? COL_ACCENT : COL_BORDER);
        FbDrawText (&gFb, Bx + 10, By + 7, Btns[I], COL_TEXT, Bw - 16, Sel);
        Bx += Bw + 12;
      }
      gModalBtnCount = 4;
    }
  } else if (gModal == MODAL_OC_F9) {
    INT32  Cy = My + 42;
    UINTN  I;

    FbDrawText (&gFb, Mx + 14, My + 8, "OC Profiles & 2-Failure Safe Mode Watchdog [F9]", COL_TEXT, Mw - 28, TRUE);

    // Watchdog Status Box
    {
      UINT32  Wbg = gModCfg.Watchdog.SafeModeActive ? COL_SAFE_BG : COL_PANEL_ALT;
      UINT32  Wbd = gModCfg.Watchdog.SafeModeActive ? COL_SAFE_BD : COL_BORDER;
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 66, Wbg);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 66, Wbd);

      AsciiSPrint (Buf, sizeof (Buf), "Watchdog: BootAttemptCount=%u/%u  |  SafeModeActive=%u (%a)",
                   (UINT32)gModCfg.Watchdog.BootAttemptCount,
                   (UINT32)T5810_WATCHDOG_FAIL_THRESHOLD,
                   (UINT32)gModCfg.Watchdog.SafeModeActive,
                   gModCfg.Watchdog.SafeModeActive ? "ACTIVE - OC BYPASSED" : "Normal");
      FbDrawText (&gFb, Mx + 22, Cy + 8, Buf, gModCfg.Watchdog.SafeModeActive ? COL_SAFE_TX : COL_VERIFIED_TX, Mw - 44, TRUE);

      AsciiSPrint (Buf, sizeof (Buf), "TotalBoots=%u  |  SafeModeTriggers=%u  |  LastReason=%a",
                   gModCfg.Watchdog.TotalBoots,
                   gModCfg.Watchdog.TotalSafeModeTriggers,
                   WatchdogReasonToStr (gModCfg.Watchdog.LastFailureReason));
      FbDrawText (&gFb, Mx + 22, Cy + 28, Buf, COL_TEXT, Mw - 44, FALSE);

      AsciiSPrint (Buf, sizeof (Buf), "Active: %a | TBUv3=%u | uCode=0x%X (%a) | CRC 0x%08X",
                   gModCfg.ActiveSettings.Name,
                   (UINT32)gModCfg.ActiveSettings.TbuV3Enabled,
                   gTel.MicrocodeRev,
                   IsLockedV3 () ? GetV3TbuStatusStr () : "Stock",
                   gModCfg.Crc32);
      FbDrawText (&gFb, Mx + 22, Cy + 46, Buf, COL_TEXT_DIM, Mw - 44, FALSE);
      Cy += 74;
    }

    if (IsTbuCStateWarningActive (NULL, NULL)) {
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 22, COL_WARN_BG);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 22, COL_WARN_BD);
      FbDrawText (&gFb, Mx + 22, Cy + 3, "WARNING: TBU v3 ON while C3/C6 Report enabled - disable C3/C6 for TBU!", COL_WARN_TX, Mw - 44, TRUE);
      Cy += 26;
    }

    // 3 OC Profile Slots
    ProfileLine (Buf, sizeof (Buf));
    AsciiStrCatS (Buf, sizeof (Buf), "    Tab   Next    V   Core mV");
    FbDrawText (&gFb, Mx + 14, Cy, Buf, COL_ACCENT, Mw - 28, TRUE);
    Cy += 20;
    for (I = 0; I < T5810_OC_PROFILE_COUNT; I++) {
      T5810_OC_PROFILE  *P   = &gModCfg.Profiles[I];
      BOOLEAN           Sel  = ((INT32)I == gProfileSlotSel);
      FbFillRect (&gFb, Mx + 14, Cy, Mw - 28, 52, Sel ? COL_ROW_SEL : COL_PANEL_ALT);
      FbDrawRect (&gFb, Mx + 14, Cy, Mw - 28, 52, Sel ? COL_ACCENT : COL_BORDER);

      AsciiSPrint (Buf, sizeof (Buf), "Slot %u: %-24a [%a]",
                   (UINT32)(I + 1), P->Name, P->Valid ? "VALID" : "EMPTY");
      FbDrawText (&gFb, Mx + 24, Cy + 6, Buf, Sel ? COL_TEXT : COL_TEXT_DIM, Mw - 48, Sel);

      if (P->Valid) {
        AsciiSPrint (
          Buf, sizeof (Buf),
          "ReBAR=%a(%a)  TBUv3=%u  PL1/2=%u/%uW  CoreOff=%dmV  Core/CLR Max=%ux/%ux",
          P->ReBarEnabled ? "On" : "Off",
          ReBarSizeCodeToStr (P->ReBarTargetSizeCode),
          (UINT32)P->TbuV3Enabled,
          (UINT32)P->Pl1Watts, (UINT32)P->Pl2Watts,
          (INT32)P->CoreOffsetMv,
          (UINT32)P->CoreMaxOcRatio, (UINT32)P->ClrMaxOcRatio
          );
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "Empty slot - press [S] to save current active settings here.");
      }
      FbDrawText (&gFb, Mx + 24, Cy + 28, Buf, COL_TEXT_DIM, Mw - 48, FALSE);
      Cy += 58;
    }

    // Buttons
    {
      STATIC CONST CHAR8  *Btns[4] = { "[L] Load Slot", "[S] Save Slot", "[R] Reset Safe", "[W] Clear SafeMode" };
      INT32               Bx = Mx + 14;
      INT32               By = My + Mh - 46;
      for (I = 0; I < 4; I++) {
        INT32  Bw = (INT32)AsciiStrLen (Btns[I]) * 8 + 18;
        gModalBtnRects[I] = (T5810_RECT){ Bx, By, Bw, 30 };
        FbFillRect (&gFb, Bx, By, Bw, 30, (I == 3 && gModCfg.Watchdog.SafeModeActive) ? COL_SAFE_BG : COL_PANEL_HEADER);
        FbDrawRect (&gFb, Bx, By, Bw, 30, (I == 3 && gModCfg.Watchdog.SafeModeActive) ? COL_SAFE_BD : COL_BORDER);
        FbDrawText (&gFb, Bx + 9, By + 7, Btns[I], COL_TEXT, Bw - 14, (I == 3 && gModCfg.Watchdog.SafeModeActive));
        Bx += Bw + 10;
      }
      gModalBtnCount = 4;
    }
  } else if (gModal == MODAL_FALLBACK) {
    INT32  Cy = My + 46;
    FbDrawText (&gFb, Mx + 14, My + 8, "Stock Dell AMITSE Setup Fallback Preview [F1 / Shift+F2]", COL_TEXT, Mw - 28, TRUE);
    FbDrawTextWrapped (
      &gFb, Mx + 18, Cy, Mw - 36, 12, 20,
      "Stage 5C WithTBU - stock Setup recovery\n\n"
      "When the DXE hook is active:\n"
      " - Pressing [F2] during POST launches T5810Gui.efi.\n"
      " - Pressing [Shift+F2] or [F1] bypasses the custom hook and enters unmodified stock Dell AMITSE Setup via AMI_POST_MANAGER_PROTOCOL (8A91B1E1-...).\n"
      " - Triggering 2 consecutive failed boots activates Safe Mode, which automatically bypasses all OC writes AND the custom F2 hook so stock Dell Setup is always reachable.\n\n"
      "Press [ESC] or [Enter] to return to T5810Gui.",
      COL_TEXT
      );
  }
  // Show last action/status toast inside modal above buttons when present
  if (gToastMsg[0] != '\0' && gModal != MODAL_FALLBACK) {
    FbDrawText (&gFb, Mx + 16, My + Mh - 68, gToastMsg, gToastColor, Mw - 32, FALSE);
  }
}

// ---------------------------------------------------------------------------
// Full Frame Render
// ---------------------------------------------------------------------------
STATIC
VOID
RenderFirmware (INT32 Top, INT32 Bottom)
{
  INT32 W = (INT32)gFb.Width - 24;
  INT32 Half = (W - 12) / 2;
  INT32 Y = Top + 12;
  INT32 X = 24;
  INT32 Right = X + Half + 12;
  INT32 H = (Bottom - Top - 36) * 55 / 100;
  INT32 Step = (H - 42) / 7;
  INT32 Row = Y + 37;
  CHAR8 B[100];
  UINTN I;
  UINTN Size = 1;
  UINT8 Secure = 0;
  EFI_GUID Global = EFI_GLOBAL_VARIABLE;
  EFI_STATUS Status;
  CONST CHAR8 *State;
  DrawCard (12, Y, Half, H, "System firmware    /    Current boot");
  DrawCard (Half + 24, Y, Half, H, "Dell A34 reference    /    Factory versions");
  AsciiSPrint (B, sizeof (B), "%a %a", gTel.BiosVendor, gTel.BiosVersion);
  DrawKvRow (X, Row, 152, Half - 24, "SMBIOS", B, COL_TEXT);
  AsciiSPrint (B, sizeof (B), "0x%08X", gTel.MicrocodeRev);
  DrawKvRow (X, Row + Step, 152, Half - 24, "CPU microcode", gTel.MicrocodeRevValid ? B : "Unavailable", COL_TEXT);
  Status = gRT->GetVariable (L"SecureBoot", &Global, NULL, &Size, &Secure);
  State = EFI_ERROR (Status) || Size != 1 || Secure > 1 ? "Unavailable" : (Secure ? "Enabled" : "Disabled");
  DrawKvRow (X, Row + Step * 2, 152, Half - 24, "Secure Boot", State, COL_TEXT);
  if (gStoresLiveLoaded) {
    AsciiSPrint (B, sizeof (B), "UEFI %u   CSM %u   Legacy ROM %u",
      (UINT32)gSession.SetupOriginal[0xDB], (UINT32)gSession.SetupOriginal[0x54],
      (UINT32)gSession.SetupOriginal[0x25C]);
  }
  DrawKvRow (X, Row + Step * 3, 152, Half - 24, "A34 boot policy", gStoresLiveLoaded ? B : "Unavailable", COL_TEXT);
  DrawKvRow (X, Row + Step * 4, 152, Half - 24, "NVMe preference",
             (gModCfg.Edk2NvmeEnable ? "EDK2 requested" : "Dell default"), COL_TEXT);
  DrawKvRow (X, Row + Step * 5, 152, Half - 24, "Setup build", "3.5   /   schema 0x0202", COL_TEXT);
  DrawKvRow (X, Row + Step * 6, 152, Half - 24, "Firmware forms", "[6] Inspect HII packages", COL_ACCENT);
  DrawKvRow (Right, Row, 176, Half - 24, "Intel ME", "9.1.45.3000", COL_TEXT);
  DrawKvRow (Right, Row + Step, 176, Half - 24, "Intel RSTe SATA", "4.6.0.1018", COL_TEXT);
  DrawKvRow (Right, Row + Step * 2, 176, Half - 24, "Intel LAN UNDI", "6.1.17", COL_TEXT);
  DrawKvRow (Right, Row + Step * 3, 176, Half - 24, "Legacy PXE", "1.5.50", COL_TEXT);
  DrawKvRow (Right, Row + Step * 4, 176, Half - 24, "Embedded controller", "A.13 (PFS)", COL_TEXT);
  DrawKvRow (Right, Row + Step * 5, 176, Half - 24, "Xeon v3 / 306F2", "0x00000043", COL_TEXT);
  DrawKvRow (Right, Row + Step * 6, 176, Half - 24, "Xeon v4 / 406F1", "0x0B000038", COL_TEXT);

  Y += H + 12;
  DrawCard (12, Y, W, Bottom - Y - 12, "Display adapters    /    PCIe Resizable BAR");
  AsciiSPrint (B, sizeof (B), "Requested   %a      Size limit   %a      [4] Edit in Peripherals",
    gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled",
    ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode));
  FbDrawText (&gFb, X, Y + 36, B, COL_ACCENT, W - 24, FALSE);
  FbDrawText (&gFb, X, Y + 62, "Address         Vendor : Device      Link           First BAR control       Advertised sizes", COL_TEXT_DIM, W - 24, FALSE);
  Row = Y + 86;
  for (I = 0; I < gTel.PciCount && Row + 22 < Bottom - 42; I++) {
    T5810_PCI_DEV_INFO *D = &gTel.PciDevs[I];
    UINT32 Code = (D->ReBarCtrl >> 8) & 0x1FU;
    CHAR8 Bar[32];
    CHAR8 Sizes[96];
    UINT32 K;
    if ((D->ClassCode >> 16) != 3U) continue;
    AsciiSPrint (Bar, sizeof (Bar), "%a", D->HasReBar ? "Unreadable" : "No capability");
    Sizes[0] = 0;
    if (D->HasReBar) {
      if (((D->ReBarCaps >> 4) & (1U << Code)) != 0U) {
        AsciiSPrint (Bar, sizeof (Bar), "BAR%u %u MiB", D->ReBarCtrl & 7U, 1U << Code);
      }
      for (K = 0; K < 28; K++) {
        UINTN Used = AsciiStrLen (Sizes);
        if ((D->ReBarCaps & (16U << K)) && Used + 12 < sizeof (Sizes)) {
          AsciiSPrint (Sizes + Used, sizeof (Sizes) - Used, K >= 10 ? "%uG " : "%uM ",
                       K >= 10 ? 1U << (K - 10) : 1U << K);
        }
      }
    }
    AsciiSPrint (B, sizeof (B), "%02X:%02X.%u         %04X : %04X          Gen%u x%-2u       %-22a  %a",
      (UINT32)D->Bus, (UINT32)D->Dev, (UINT32)D->Fn, (UINT32)D->VendorId, (UINT32)D->DeviceId,
      (UINT32)D->LinkSpeed, (UINT32)D->LinkWidth, Bar, Sizes);
    FbDrawText (&gFb, X, Row, B, COL_TEXT, W - 24, FALSE);
    Row += 23;
  }
  if (Row == Y + 86) FbDrawText (&gFb, X, Row, "No display adapter in the PCI snapshot.", COL_TEXT_DIM, W - 24, FALSE);
  FbDrawText (&gFb, X, Bottom - 39, "Control values describe the boot snapshot. Check OS resource assignment separately.", COL_TEXT_DIM, W - 24, FALSE);
}

#include "ClassicMenu.h"
#include "ClassicDialogs.h"
#include "PreviewRecovery.h"

STATIC
VOID
RenderFrame (
  VOID
  )
{
  INT32  TopY;
  INT32  BotY = (INT32)gFb.Height - 28;

  if (mClassic && !mDetails) {
    ClassicPage ();
  } else {
    FbClear (&gFb, COL_BG);
    TopY = DrawChromeAndGetContentTop ();

    switch (gActiveTab) {
      case TAB_DASHBOARD:
        RenderDashboard (TopY, BotY);
        break;
      case TAB_FIRMWARE:
        RenderFirmware (TopY, BotY);
        break;
      case TAB_POWER:
      case TAB_OC_POWER:
      case TAB_MEMORY:
      case TAB_PCIE:
        RenderSettingsTab (TopY, BotY);
        break;
      case TAB_HW_FANS:
        RenderHardwareFansTab (TopY, BotY);
        break;
      case TAB_RAW_HII:
        RenderRawHiiTab (TopY, BotY);
        break;
      default:
        break;
    }

  }

  if (mChoice >= 0) DrawChoice ();
  if (mBootOpen) DrawBootMenu ();
  if (mNumber) DrawNumber ();
  if (mBenchOpen) DrawBench ();
  if (gModal == MODAL_SAVE_F10 && mClassic && !mDetails) {
    ClassicSave ();
  } else if (gModal == MODAL_OC_F9 && mClassic && !mDetails) {
    ClassicProfiles ();
  } else if (gModal != MODAL_NONE) {
    RenderModal ();
  }

  if (gMouseVisible) {
    FbDrawCursor (&gFb, gMouseX, gMouseY);
  }

  FbPresent (&gFb);
  gNeedsRedraw = FALSE;
}

// ---------------------------------------------------------------------------
// Modal & Global Actions
// ---------------------------------------------------------------------------
STATIC
VOID
DoCommitAction (
  VOID
  )
{
  CONST CHAR8  *Reason = NULL;
  EFI_STATUS   S1;
  EFI_STATUS   S2 = EFI_SUCCESS;

  if (BenchPending ()) {
    SetToast (COL_WARN_TX, "Benchmark ratios are temporary. T queues one VM session. F5 discards edits.");
    LogEvent ("BENCH persistent save blocked\r\n");
    return;
  }
  if (gModCfg.ActiveSettings.ReBarEnabled &&
      (Staged (T5810_FID_EXT_BOOT_TYPE) != 1 || Staged (T5810_FID_EXT_CSM) != 0 ||
       Staged (T5810_FID_EXT_LEGACY_ROM) != 0)) {
    SetToast (COL_WARN_TX, "ReBAR requires UEFI. Disable CSM and Legacy Option ROMs under BIOS.");
    LogEvent ("REBAR boot conflict\r\n");
    return;
  }
  if (!ReBarReadyToSave ()) {
    return;
  }
  if (gModCfgDirty && EFI_ERROR (T5810ModConfigValidateProfile (&gModCfg.ActiveSettings, &gCaps, &Reason))) {
    SetToast (COL_MISMATCH_TX, "Invalid DXE profile: %a", Reason);
    return;
  }
  if (EFI_ERROR (CheckBootSource ())) {
    SetToast (COL_WARN_TX, "Boot list changed. Discard and open F11 again.");
    return;
  }
#if T5810_OVMF_MOCK_BUILD
  if ((gModCfgDirty || T5810StoreComputeDiff (&gSession, NULL, 0)) &&
      EFI_ERROR (SnapshotPreview (FALSE))) {
    SetToast (COL_WARN_TX, "Unable to record previous settings. Nothing saved.");
    return;
  }
#endif
  S1 = T5810StoreCommit (&gSession, &gCaps, &Reason);
  if (EFI_ERROR (S1)) {
    SetToast (COL_MISMATCH_TX, "Commit BLOCKED (%r): %a", S1, Reason ? Reason : "Write protected");
    LogEvent ("COMMIT status=%r reason=%a\r\n", S1, Reason ? Reason : "blocked");
    return;
  }

  if (gModCfgDirty) {
    if (!IsLockedV3 ()) {
      gModCfg.ActiveSettings.TbuV3Enabled = 0U;
    }
    S2 = T5810ModConfigSave (&gModCfg, &gCaps, &Reason);
    if (EFI_ERROR (S2)) {
      SetToast (COL_MISMATCH_TX, "ModConfig Save BLOCKED (%r): %a", S2, Reason ? Reason : "Error");
      LogEvent ("COMMIT_MODCFG status=%r\r\n", S2);
      return;
    }
#if T5810_OVMF_MOCK_BUILD == 1
    DumpMockModConfig (&gModCfg);
#endif
    LogEvent ("COMMIT_MODCFG status=EFI_SUCCESS tbu=%u crc=0x%08X\r\n",
              (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, gModCfg.Crc32);
    CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));
    gModCfgDirty = FALSE;
  }

  // Reload fresh snapshots from NVRAM so committed == original matches verified pflash!
  if (!EFI_ERROR (T5810StoreLoad (&gSession))) {
    gStoresLiveLoaded = TRUE;
  }
  if (EFI_ERROR (CommitBoot ())) {
    SetToast (COL_WARN_TX, "Other changes saved. Boot priority could not be verified.");
    return;
  }
  SetToast (COL_VERIFIED_TX, "Firmware variables committed and verified.");
  LogEvent ("COMMIT status=EFI_SUCCESS verified=1\r\n");
  gModal       = MODAL_NONE;
  gNeedsRedraw = TRUE;
}

STATIC
VOID
DoDiscardAction (
  VOID
  )
{
  (VOID)T5810StoreRollback (&gSession, &gCaps, FALSE);
  DiscardBoot ();
  CopyMem (&gModCfg, &gModCfgOrig, sizeof (gModCfg));
  gModCfgDirty = FALSE;
  SetToast (COL_TEXT, "All staged changes discarded.");
  LogEvent ("DISCARD ok\r\n");
  gModal       = MODAL_NONE;
  gNeedsRedraw = TRUE;
}

STATIC
VOID
VoltageKey (UINT16 Scan, CHAR16 Ch)
{
  UINTN Len = AsciiStrLen (mVoltageText);
  gNeedsRedraw = TRUE;
  if (Scan == SCAN_ESC) {
    mVoltageText[0] = 0;
    mVoltageInvalid = FALSE;
    gToastMsg[0] = 0;
  } else if (mVoltageInvalid) {
    SetToast (COL_WARN_TX, "Enter whole millivolts. Esc cancels the invalid edit.");
  } else if (Ch == CHAR_BACKSPACE && Len) {
    mVoltageText[Len-1] = 0;
    gToastMsg[0] = 0;
  } else if ((Ch >= L'0' && Ch <= L'9') || (!Len && Ch == L'-')) {
    if (Len + 1 >= sizeof (mVoltageText)) {
      mVoltageInvalid = TRUE;
      SetToast (COL_WARN_TX, "Too many digits. Esc cancels the edit.");
      return;
    }
    mVoltageText[Len] = (CHAR8)Ch;
    mVoltageText[Len+1] = 0;
    gToastMsg[0] = 0;
  } else if (Ch == CHAR_CARRIAGE_RETURN && Len) {
    T5810_OC_PROFILE Trial = gModCfg.ActiveSettings;
    CONST CHAR8 *Reason = NULL;
    BOOLEAN Negative = (BOOLEAN)(mVoltageText[0] == '-');
    INT32 Requested = 0;
    if (Negative && Len == 1) return;
    for (UINTN I = Negative; I < Len; ++I) Requested = Requested*10 + mVoltageText[I] - '0';
    if (Negative) Requested = -Requested;
    INT32 Current = ProfileValue (&Trial, 0);
    if (ProfileValue (&Trial, Requested - Current) != Requested ||
        EFI_ERROR (T5810ModConfigValidateProfile (&Trial, &gCaps, &Reason))) {
      SetToast (COL_WARN_TX, "%a", Reason ? Reason : "Value cannot be encoded. Use Backspace or Esc.");
      LogEvent ("VOLTAGE rejected field=%u value=%d\r\n", (UINT32)mSetting, Requested);
      return;
    }
    mVoltageText[0] = 0;
    if (Requested == Current) {
      gToastMsg[0] = 0;
      return;
    }
    AsciiStrCpyS (Trial.Name, sizeof (Trial.Name), "Custom DXE");
    gModCfg.ActiveProfileIndex = 0xFFU;
    gModCfg.ActiveSettings = Trial;
    gModCfgDirty = TRUE;
    SetToast (COL_PENDING_TX, "Staged %a = %d. Review with F10.", mLabels[mSetting], Requested);
    LogEvent ("VOLTAGE staged field=%u value=%d\r\n", (UINT32)mSetting, Requested);
  } else if (Ch >= L' ') {
    mVoltageInvalid = TRUE;
    SetToast (COL_WARN_TX, "Enter whole millivolts. Esc cancels the invalid edit.");
  }
}

STATIC
VOID
HandleModalKey (
  IN CONST EFI_KEY_DATA  *Kd
  )
{
  CHAR16  Ch   = Kd->Key.UnicodeChar;
  UINT16  Scan = Kd->Key.ScanCode;
  CONST CHAR8  *Reason = NULL;
  EFI_STATUS   Status;

  if (Scan == SCAN_ESC) {
    gModal       = MODAL_NONE;
    gNeedsRedraw = TRUE;
    LogEvent ("MODAL close\r\n");
    return;
  }

  if (gModal == MODAL_FALLBACK) {
    if (Ch == CHAR_CARRIAGE_RETURN || Ch == L' ') {
      gModal       = MODAL_NONE;
      gNeedsRedraw = TRUE;
    }
    return;
  }

  if (gModal == MODAL_SAVE_F10) {
#if T5810_OVMF_MOCK_BUILD
    if (Ch == L't' || Ch == L'T' || (BenchPending () && Ch == CHAR_CARRIAGE_RETURN && gModalSel == 0)) {
      if (BenchPending () && !BenchReady (&gModCfg.ActiveSettings)) return;
      if (BootChanges () || !ReBarReadyToSave () ||
          EFI_ERROR (T5810ModConfigValidateProfile (&gModCfg.ActiveSettings,&gCaps,NULL))) {
        SetToast (COL_WARN_TX, "Check profile and ReBAR. Boot priority edits cannot be trialed.");
      } else if (EFI_ERROR (SnapshotPreview (TRUE))) {
        SetToast (COL_WARN_TX, "Could not schedule the virtual trial.");
      } else {
        DoDiscardAction ();
        SetToast (COL_PENDING_TX, "Trial queued for the next preview launch only.");
      }
      gNeedsRedraw = TRUE;
      return;
    }
    if (Ch == L'k' || Ch == L'K') {
      Status = RecallPreview (FALSE);
      if (EFI_ERROR (Status)) SetToast (COL_WARN_TX, "No compatible prior settings (%r).",Status);
      else SetToast (COL_PENDING_TX, "Previous tuning staged. Boot priority stays separate.");
      gNeedsRedraw = TRUE;
      return;
    }
#endif
    if (Scan == SCAN_LEFT) {
      gModalSel    = (gModalSel + 3) % 4;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_RIGHT || Ch == CHAR_TAB) {
      gModalSel    = (gModalSel + 1) % 4;
      gNeedsRedraw = TRUE;
    } else if (Ch == L'c' || Ch == L'C' || (Ch == CHAR_CARRIAGE_RETURN && gModalSel == 0)) {
      DoCommitAction ();
    } else if (Ch == L'r' || Ch == L'R') {
      if (GetTotalPendingCount () > 0U && T5810CanWriteNvram (&gCaps, NULL)) {
        DoCommitAction ();
        if (gModal == MODAL_SAVE_F10) {
          return;
        }
      }
      LogEvent ("REBOOT warm\r\n");
      if (gRT != NULL) {
        gRT->ResetSystem (EfiResetWarm, EFI_SUCCESS, 0, NULL);
      }
    } else if (Ch == L'd' || Ch == L'D' || (Ch == CHAR_CARRIAGE_RETURN && gModalSel == 1)) {
      DoDiscardAction ();
    } else if (Ch == L'x' || Ch == L'X' || (Ch == CHAR_CARRIAGE_RETURN && gModalSel == 2)) {
      gRunning = FALSE;
    } else if (Ch == CHAR_CARRIAGE_RETURN && gModalSel == 3) {
      gModal       = MODAL_NONE;
      gNeedsRedraw = TRUE;
    }
    return;
  }

  if (gModal == MODAL_OC_F9) {
    if (Ch == L'v' || Ch == L'V') {
      mSetting = 8;
      gNeedsRedraw = TRUE;
    } else if (Ch == CHAR_TAB) {
      mSetting = (mSetting + 1) % ARRAY_SIZE (mLabels);
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_LEFT || Scan == SCAN_RIGHT) {
      T5810_OC_PROFILE Trial = gModCfg.ActiveSettings;
      BOOLEAN Shift = (BOOLEAN)((Kd->KeyState.KeyShiftState & EFI_SHIFT_STATE_VALID) != 0 &&
        (Kd->KeyState.KeyShiftState & (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED)) != 0);
      INT32 Step = (mSetting == 12) ? (Shift ? 80 : 8) :
                   ((Shift && (mSetting < 2 || (mSetting > 3 && mSetting < 10) || mSetting == 13)) ? 10 : 1);
      INT32 Value;
      if (mSetting == 10 && !IsLockedV3 ()) {
        gModCfg.ActiveSettings.TbuV3Enabled = 0U;
        SetToast (COL_WARN_TX, "TBU v3 is only supported on locked Haswell-EP v3 (0x306F2)");
        LogEvent ("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0\r\n");
        gNeedsRedraw = TRUE;
        return;
      }
      Value = ProfileValue (&Trial, Scan == SCAN_LEFT ? -Step : Step);
      if (!EFI_ERROR (T5810ModConfigValidateProfile (&Trial, &gCaps, &Reason))) {
        BOOLEAN  C3On = FALSE;
        BOOLEAN  C6On = FALSE;
        AsciiStrCpyS (Trial.Name, sizeof (Trial.Name), "Custom DXE");
        gModCfg.ActiveProfileIndex = 0xFFU;
        gModCfg.ActiveSettings = Trial;
        gModCfgDirty = TRUE;
        if (mSetting == 10 && IsTbuCStateWarningActive (&C3On, &C6On)) {
          SetToast (COL_WARN_TX, "WARN: TBU v3 ON with C3=%u/C6=%u enabled - disable both!", (UINT32)C3On, (UINT32)C6On);
          LogEvent ("DXE edit=%u value=%d tbu=%u cstate_warn=1\r\n", (UINT32)mSetting, Value, (UINT32)Trial.TbuV3Enabled);
        } else {
          LogEvent ("DXE edit=%u value=%d tbu=%u cstate_warn=0\r\n", (UINT32)mSetting, Value, (UINT32)Trial.TbuV3Enabled);
        }
      } else {
        SetToast (COL_WARN_TX, "%a", Reason);
      }
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_UP) {
      gProfileSlotSel = (gProfileSlotSel + (INT32)T5810_OC_PROFILE_COUNT - 1) % (INT32)T5810_OC_PROFILE_COUNT;
      gNeedsRedraw    = TRUE;
    } else if (Scan == SCAN_DOWN) {
      gProfileSlotSel = (gProfileSlotSel + 1) % (INT32)T5810_OC_PROFILE_COUNT;
      gNeedsRedraw    = TRUE;
    } else if (Ch == L'l' || Ch == L'L') {
      T5810_MOD_CONFIG Previous;
      CopyMem (&Previous, &gModCfg, sizeof (Previous));
      Status = T5810ModConfigLoadProfile (&gModCfg, (UINT8)gProfileSlotSel, &gCaps, &Reason);
      if (EFI_ERROR (Status)) {
        SetToast (COL_MISMATCH_TX, "Load Slot %d rejected: %a", gProfileSlotSel + 1, Reason ? Reason : "Invalid");
        LogEvent ("PROFILE_LOAD slot=%d status=%r\r\n", gProfileSlotSel, Status);
      } else {
        if (gModCfg.ActiveSettings.ReBarEnabled && !Previous.ActiveSettings.ReBarEnabled &&
            !StageReBarDefaults ()) {
          CopyMem (&gModCfg, &Previous, sizeof (Previous));
          return;
        }
        if (!IsLockedV3 ()) {
          gModCfg.ActiveSettings.TbuV3Enabled = 0U;
        }
        gModCfgDirty = TRUE;
        SetToast (COL_VERIFIED_TX, "Loaded Profile Slot %d (%a, TBUv3=%u)",
                  gProfileSlotSel + 1, gModCfg.ActiveSettings.Name, (UINT32)gModCfg.ActiveSettings.TbuV3Enabled);
        LogEvent ("PROFILE_LOAD slot=%d status=EFI_SUCCESS name=%a tbu=%u\r\n",
                  gProfileSlotSel, gModCfg.ActiveSettings.Name, (UINT32)gModCfg.ActiveSettings.TbuV3Enabled);
      }
      gNeedsRedraw = TRUE;
    } else if (Ch == L's' || Ch == L'S') {
      if (!IsLockedV3 ()) {
        gModCfg.ActiveSettings.TbuV3Enabled = 0U;
      }
      if (gModCfg.ActiveSettings.ReBarEnabled != gModCfgOrig.ActiveSettings.ReBarEnabled ||
          gModCfg.ActiveSettings.ReBarTargetSizeCode != gModCfgOrig.ActiveSettings.ReBarTargetSizeCode ||
          !ReBarReadyToSave ()) {
        SetToast (COL_WARN_TX, "Review ReBAR changes with F10 before saving a profile.");
        return;
      }
      Status = T5810ModConfigSaveProfile (&gModCfg, (UINT8)gProfileSlotSel, &gModCfg.ActiveSettings, &gCaps, &Reason);
      if (EFI_ERROR (Status)) {
        SetToast (COL_MISMATCH_TX, "Save Slot %d rejected: %a", gProfileSlotSel + 1, Reason ? Reason : "Invalid");
      } else {
        Status = T5810ModConfigSave (&gModCfg, &gCaps, &Reason);
        if (EFI_ERROR (Status)) {
          SetToast (COL_WARN_TX, "Slot updated in RAM; NVRAM blocked: %a", Reason ? Reason : "Write protected");
        } else {
#if T5810_OVMF_MOCK_BUILD == 1
          DumpMockModConfig (&gModCfg);
#endif
          CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));
          gModCfgDirty = FALSE;
          SetToast (COL_VERIFIED_TX, "Saved & verified Profile Slot %d (TBUv3=%u)",
                    gProfileSlotSel + 1, (UINT32)gModCfg.ActiveSettings.TbuV3Enabled);
        }
        LogEvent ("PROFILE_SAVE slot=%d status=%r tbu=%u crc=0x%08X\r\n",
                  gProfileSlotSel, Status, (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, gModCfg.Crc32);
      }
      gNeedsRedraw = TRUE;
    } else if (Ch == L'r' || Ch == L'R') {
      T5810ModConfigResetToSafe (&gModCfg);
      gModCfgDirty = TRUE;
      SetToast (COL_TEXT, "Active settings reset to Stock Safe.");
      LogEvent ("PROFILE_RESET_SAFE ok\r\n");
      gNeedsRedraw = TRUE;
    } else if (Ch == L'w' || Ch == L'W') {
      if (gModCfgDirty) {
        SetToast (COL_WARN_TX, "Save or discard pending settings before clearing Safe Mode.");
        return;
      }
      Status = T5810WatchdogClearSafeMode (&gModCfg, &gCaps);
      if (EFI_ERROR (Status)) {
        SetToast (COL_WARN_TX, "Clear SafeMode blocked (%r): read-only build", Status);
      } else {
        CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));
        SetToast (COL_VERIFIED_TX, "Safe Mode cleared & persisted (BootAttemptCount=0).");
      }
      LogEvent ("WATCHDOG_CLEAR status=%r safemode=%u\r\n", Status, (UINT32)gModCfg.Watchdog.SafeModeActive);
      gNeedsRedraw = TRUE;
    }
  }
}

#include "UsbCapture.h"
#include "UsbProfiles.h"

STATIC
VOID
HandleKey (
  IN CONST EFI_KEY_DATA  *Kd
  )
{
  CHAR16   Ch     = Kd->Key.UnicodeChar;
  UINT16   Scan   = Kd->Key.ScanCode;
  BOOLEAN  Shift  = (BOOLEAN)((Kd->KeyState.KeyShiftState & EFI_SHIFT_STATE_VALID) != 0 &&
                              (Kd->KeyState.KeyShiftState & (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED)) != 0);

  if (Scan == SCAN_F12 || Scan == SCAN_F8) {
    SaveCapture ((BOOLEAN)(Scan == SCAN_F12));
    gNeedsRedraw = TRUE;
    return;
  }
  if (mBootOpen) {
    BootKey (Scan, Ch);
    return;
  }
  if (mBenchOpen) {
    BenchKey (Scan, Ch);
    return;
  }
  if (mNumber) {
    HandleNumber (Scan, Ch);
    return;
  }
  if (mChoice >= 0) {
    if (Scan == SCAN_UP || Scan == SCAN_DOWN) {
      mChoice = (mChoice + (Scan == SCAN_UP ? mChoiceCount-1 : 1)) % mChoiceCount;
    } else if (Scan == SCAN_ESC) CloseChoice (FALSE);
    else if (Ch == CHAR_CARRIAGE_RETURN || Ch == L' ') CloseChoice (TRUE);
    gNeedsRedraw = TRUE;
    return;
  }
  if (gModal != MODAL_NONE) {
    if (gModal == MODAL_OC_F9 && ((mSetting >= 4 && mSetting <= 9) || mSetting == 13) &&
        (mVoltageText[0] || (Ch >= L'0' && Ch <= L'9') || Ch == L'-')) {
      VoltageKey (Scan, Ch);
      return;
    }
    if (gModal == MODAL_OC_F9 && (Scan == SCAN_F3 || Scan == SCAN_F4)) {
      TransferProfile ((BOOLEAN)(Scan == SCAN_F3));
      gNeedsRedraw = TRUE;
      return;
    }
    if (gModal == MODAL_SAVE_F10 && mClassic && !mDetails &&
        (Scan == SCAN_PAGE_UP || Scan == SCAN_PAGE_DOWN)) {
      mDiffTop += Scan == SCAN_PAGE_UP ? -9 : 9;
      gNeedsRedraw = TRUE;
      return;
    }
    HandleModalKey (Kd);
    return;
  }

  mDiffTop = 0;
  if ((Ch == L'b' || Ch == L'B') && mClassic && IsUnlockedCpu ()) {
    OpenBench ();
    return;
  }
  if (mClassic) {
    if (Scan == SCAN_F2 && !Shift && gActiveTab != TAB_RAW_HII) {
      mDetails = !mDetails;
      gNeedsRedraw = TRUE;
      return;
    }
    if (Scan == SCAN_ESC && mDetails) {
      if (gActiveTab == TAB_RAW_HII) SwitchTab (TAB_FIRMWARE);
      mDetails = FALSE;
      gNeedsRedraw = TRUE;
      return;
    }
    if (Scan == SCAN_ESC && mReturnHome) {
      SwitchTab (TAB_OC_POWER);
      return;
    }
    if (mHome && !mDetails) {
      if (Scan == SCAN_DOWN || Scan == SCAN_UP) {
        mHomeIndex = (mHomeIndex + (Scan == SCAN_DOWN ? 1 : 6)) % 7;
        gNeedsRedraw = TRUE;
        return;
      }
      if (Ch == CHAR_CARRIAGE_RETURN || Ch == L' ') {
        OpenHomeItem ();
        return;
      }
    }
    if (gActiveTab == TAB_PCIE && (Ch == L'v' || Ch == L'V')) mDetails = TRUE;
  }
  // Global hotkeys
  if (Scan == SCAN_F11 && mClassic) {
    OpenBoot ();
    return;
  }
  if (Scan == SCAN_F10) {
    gModal       = MODAL_SAVE_F10;
    gModalSel    = 0;
    gNeedsRedraw = TRUE;
    LogEvent ("MODAL open=F10 pending=%u\r\n", (UINT32)GetTotalPendingCount ());
    return;
  }
  if (Scan == SCAN_F9) {
    mSetting        = 0;
    mVoltageText[0] = 0;
    mVoltageInvalid = FALSE;
    gModal          = MODAL_OC_F9;
    gNeedsRedraw    = TRUE;
    LogEvent ("MODAL open=F9 safemode=%u attempts=%u\r\n",
              (UINT32)gModCfg.Watchdog.SafeModeActive,
              (UINT32)gModCfg.Watchdog.BootAttemptCount);
    return;
  }
  if (Scan == SCAN_F5) {
    DoDiscardAction ();
    return;
  }
  if (Scan == SCAN_F1 || (Scan == SCAN_F2 && Shift)) {
    gModal       = MODAL_FALLBACK;
    gNeedsRedraw = TRUE;
    LogEvent ("MODAL open=FALLBACK\r\n");
    return;
  }
  if (Scan == SCAN_ESC) {
    if (GetTotalPendingCount () > 0) {
      gModal       = MODAL_SAVE_F10;
      gModalSel    = 0;
      gNeedsRedraw = TRUE;
    } else {
      gRunning = FALSE;
    }
    return;
  }

  if (Scan == SCAN_F6) { SwitchTab (TAB_HW_FANS); return; }
  if (Scan == SCAN_F7) { SwitchTab (TAB_FIRMWARE); return; }
  if (Ch == L'7') { SwitchTab (TAB_POWER); return; }
  if (Ch == L'8') { SwitchTab (TAB_FIRMWARE); return; }
  if (Ch == L'9') { SwitchTab (TAB_SAVE); return; }
  // Keep the legacy shortcuts for bench scripts.
  if (Ch >= L'1' && Ch <= L'6') {
    SwitchTab ((T5810_TAB_ID)(Ch - L'1'));
    if (mHome) {
      mHome = FALSE;
      mReturnHome = TRUE;
    }
    return;
  }

  // Tab switching via Left / Right / Tab
  if (Scan == SCAN_RIGHT || (Ch == CHAR_TAB && !Shift)) {
    SwitchTab (mNav[(NavIndex () + 1) % ARRAY_SIZE (mNav)]);
    return;
  }
  if (Scan == SCAN_LEFT || (Ch == CHAR_TAB && Shift)) {
    SwitchTab (mNav[(NavIndex () + ARRAY_SIZE (mNav) - 1) % ARRAY_SIZE (mNav)]);
    return;
  }

  if (mClassic && !mDetails && gActiveTab == TAB_HW_FANS && Ch == CHAR_CARRIAGE_RETURN) {
    SwitchTab (TAB_POWER);
    return;
  }
  // List navigation & editing
  // The M.I.T. directory has its own cursor. Never dispatch list edits to
  // an invisible item in the underlying OC page.
  if (mHome && !mDetails) return;
  if (gActiveTab == TAB_RAW_HII) {
    if (Scan == SCAN_UP && gHiiSel > 0) {
      gHiiSel--;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_DOWN && gHiiSel + 1 < (INT32)gTel.HiiCount) {
      gHiiSel++;
      gNeedsRedraw = TRUE;
    }
    return;
  }

  if (gActiveTab == TAB_OC_POWER || gActiveTab == TAB_POWER || gActiveTab == TAB_MEMORY || gActiveTab == TAB_PCIE ||
      (gActiveTab == TAB_FIRMWARE && mClassic && !mDetails)) {
    if (gActiveTab == TAB_PCIE && (Ch == L'v' || Ch == L'V')) {
      ++mInventoryPage;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_UP && gSelIdx > 0) {
      gSelIdx--;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_DOWN && gSelIdx + 1 < (INT32)gTabItemCount) {
      gSelIdx++;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_PAGE_UP) {
      gSelIdx = (gSelIdx > 8) ? (gSelIdx - 8) : 0;
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_PAGE_DOWN && gTabItemCount > 0) {
      gSelIdx = (gSelIdx + 8 < (INT32)gTabItemCount) ? (gSelIdx + 8) : ((INT32)gTabItemCount - 1);
      gNeedsRedraw = TRUE;
    } else if (Ch == CHAR_CARRIAGE_RETURN || Ch == L' ' || Ch == L'+' || Ch == L'=') {
      if (!(mClassic && !mDetails && Ch == CHAR_CARRIAGE_RETURN && OpenChoice ())) EditSelectedItem (+1);
    } else if (Ch == L'-' || Ch == L'_') {
      EditSelectedItem (-1);
    } else if (Ch == L'h' || Ch == L'H') {
      gShowHidden = (BOOLEAN)!gShowHidden;
      RebuildTabItems ();
      gNeedsRedraw = TRUE;
    }
  }
}

STATIC
VOID
HandleMouseClick (
  IN INT32  X,
  IN INT32  Y
  )
{
  UINTN  I;

  if (mBootOpen || mNumber || mBenchOpen || mVoltageText[0]) return;
  if (mChoice >= 0) {
    INT32 Offset = Y - (mPopup.Y+40);
    if (RectContains (mPopup, X, Y) && Offset >= 0 && Offset/23 < MIN (14,mChoiceCount)) {
      mChoice = mChoiceTop + Offset/23;
      CloseChoice (TRUE);
    } else CloseChoice (FALSE);
    return;
  }
  if (gModal != MODAL_NONE) {
    for (I = 0; I < gModalBtnCount; I++) {
      if (RectContains (gModalBtnRects[I], X, Y)) {
        EFI_KEY_DATA  Fake;
        ZeroMem (&Fake, sizeof (Fake));
        if (gModal == MODAL_SAVE_F10) {
          Fake.Key.UnicodeChar = (I == 0) ? (BenchPending () ? L'T' : L'C') : ((I == 1) ? L'D' : ((I == 2) ? L'X' : 0));
          Fake.Key.ScanCode    = (I == 3) ? SCAN_ESC : SCAN_NULL;
        } else if (gModal == MODAL_OC_F9) {
          Fake.Key.UnicodeChar = (I == 0) ? L'L' : ((I == 1) ? L'S' : ((I == 2) ? L'R' : L'W'));
        }
        HandleModalKey (&Fake);
        return;
      }
    }
    return;
  }

  if (mClassic && !mDetails) {
    if (gActiveTab == TAB_HW_FANS && Y >= 502 && Y < 524) {
      SwitchTab (TAB_POWER);
      return;
    }
    if (gActiveTab == TAB_DASHBOARD && Y >= 481 && Y < 525) {
      if (Y < 503) SwitchTab (TAB_HW_FANS);
      else { mDetails = TRUE; gNeedsRedraw = TRUE; }
      return;
    }
    if (gActiveTab == TAB_FIRMWARE && Y >= 415 && Y < 459) {
      if (Y < 437) { mDetails = TRUE; gNeedsRedraw = TRUE; }
      else SwitchTab (TAB_RAW_HII);
      return;
    }
    if (gActiveTab == TAB_FIRMWARE && Y >= 459 && Y < 481) {
      OpenBoot ();
      return;
    }
    if (X >= 93 && X < 194 && Y >= 692 && Y <= 732) {
      EFI_KEY_DATA Back;
      ZeroMem (&Back, sizeof (Back));
      Back.Key.ScanCode = SCAN_ESC;
      HandleKey (&Back);
      return;
    }
    if (mHome && X >= 54 && X <= 743) {
      for (I = 0; I < ARRAY_SIZE (mHomeY); I++) {
        if (Y >= mHomeY[I] && Y < mHomeY[I]+22) {
          mHomeIndex = (INT32)I;
          OpenHomeItem ();
          return;
        }
      }
    }
  }
  for (I = 0; I < TAB_COUNT; I++) {
    if (RectContains (gTabRects[I], X, Y)) {
      SwitchTab ((T5810_TAB_ID)I);
      return;
    }
  }

  if ((gActiveTab == TAB_OC_POWER || gActiveTab == TAB_POWER || gActiveTab == TAB_MEMORY || gActiveTab == TAB_PCIE ||
      (gActiveTab == TAB_FIRMWARE && mClassic && !mDetails)) &&
      RectContains (gListAreaRect, X, Y))
  {
    INT32  ClickedRow = gScrollTop + ((Y - gListAreaRect.Y) / gListRowHeight);
    if (ClickedRow >= 0 && ClickedRow < (INT32)gTabItemCount) {
      if (ClickedRow == gSelIdx) {
        if (!(mClassic && !mDetails && OpenChoice ())) EditSelectedItem (+1);
      } else {
        gSelIdx      = ClickedRow;
        gNeedsRedraw = TRUE;
      }
    }
  }
}

STATIC
VOID
PollPointer (
  VOID
  )
{
  EFI_SIMPLE_POINTER_STATE  St;
  INT32                     Dx;
  INT32                     Dy;

  if (gPointer == NULL) {
    return;
  }
  while (!EFI_ERROR (gPointer->GetState (gPointer, &St))) {
    Dx = St.RelativeMovementX / 2;
    Dy = St.RelativeMovementY / 2;
    if (Dx == 0 && St.RelativeMovementX != 0) {
      Dx = (St.RelativeMovementX > 0) ? 1 : -1;
    }
    if (Dy == 0 && St.RelativeMovementY != 0) {
      Dy = (St.RelativeMovementY > 0) ? 1 : -1;
    }
    if (Dx != 0 || Dy != 0) {
      gMouseVisible = TRUE;
      gMouseX      += Dx;
      gMouseY      += Dy;
      if (gMouseX < 0) {
        gMouseX = 0;
      }
      if (gMouseY < 0) {
        gMouseY = 0;
      }
      if (gMouseX >= (INT32)gFb.Width - 2) {
        gMouseX = (INT32)gFb.Width - 2;
      }
      if (gMouseY >= (INT32)gFb.Height - 2) {
        gMouseY = (INT32)gFb.Height - 2;
      }
      gNeedsRedraw = TRUE;
    }
    if (St.LeftButton && !gMousePrevBtn) {
      gMouseVisible = TRUE;
      HandleMouseClick (gMouseX, gMouseY);
    }
    gMousePrevBtn = St.LeftButton;
  }
}

STATIC
BOOLEAN
PollKeyboard (
  OUT EFI_KEY_DATA  *Kd
  )
{
  ZeroMem (Kd, sizeof (*Kd));
  if (gTextInEx != NULL) {
    if (!EFI_ERROR (gTextInEx->ReadKeyStrokeEx (gTextInEx, Kd))) {
      return TRUE;
    }
    return FALSE;
  }
  if (gST->ConIn != NULL && !EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, &Kd->Key))) {
    return TRUE;
  }
  return FALSE;
}

// ---------------------------------------------------------------------------
// Entry Point
// ---------------------------------------------------------------------------
EFI_STATUS
EFIAPI
UefiMain (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  BOOLEAN     ModRecovered = FALSE;
  UINTN       TickCounter  = 0;

  (VOID)SystemTable;
  mAppImageHandle = ImageHandle;
  OpenEventLog (ImageHandle);

  Status = FbInit (&gFb);
  if (EFI_ERROR (Status)) {
    LogEvent ("ERROR FbInit failed: %r\r\n", Status);
    CloseEventLog ();
    return Status;
  }

  gMouseX = (INT32)(gFb.Width / 2);
  gMouseY = (INT32)(gFb.Height / 2);

  // Locate dual input protocols (TextInputEx primary + optional SimplePointer).
  (VOID)gBS->HandleProtocol (gST->ConsoleInHandle, &gEfiSimpleTextInputExProtocolGuid, (VOID **)&gTextInEx);
  if (gTextInEx == NULL) {
    (VOID)gBS->LocateProtocol (&gEfiSimpleTextInputExProtocolGuid, NULL, (VOID **)&gTextInEx);
  }
  (VOID)gBS->LocateProtocol (&gEfiSimplePointerProtocolGuid, NULL, (VOID **)&gPointer);
  if (gPointer != NULL) {
    (VOID)gPointer->Reset (gPointer, FALSE);
  }

  // Probe hardware, MSRs (#GP-guarded), PCIe, SMBIOS, EC, and HII Database.
  TelemetryInitAndProbe (&gCaps, &gTel);
  ScanSlots (&mSlots, &gCaps);
  for (UINTN I = 0; !mSlots.Fixture && I < mSlots.Count; I++) {
    PCI_NODE *N = &mSlots.Nodes[I];
    for (UINTN J = 0; J < gTel.PciCount; J++) {
      T5810_PCI_DEV_INFO *D = &gTel.PciDevs[J];
      if (!D->Segment && D->Bus == N->Bus && D->Dev == N->Dev && D->Fn == N->Fn) {
        N->Rebar = D->HasReBar;
        N->Sriov = D->HasSriov;
      }
    }
  }

  // Seed mock NVRAM only in OVMF mock builds (never touches real hardware).
  TelemetrySeedMockNvramIfNeeded (&gCaps);

  // Load IntelSetup & Setup VarStores.
  Status = T5810StoreLoad (&gSession);
  if (!EFI_ERROR (Status)) {
    gStoresLiveLoaded = TRUE;
  } else {
    // Non-A34 firmware (e.g., production real build booted in stock OVMF):
    // initialize safe read-only in-memory display buffers; writes remain hard-blocked.
    ZeroMem (&gSession, sizeof (gSession));
    gSession.Stores[T5810_STORE_INTEL_SETUP].Original     = gSession.IntelOriginal;
    gSession.Stores[T5810_STORE_INTEL_SETUP].Staged       = gSession.IntelStaged;
    gSession.Stores[T5810_STORE_INTEL_SETUP].ExpectedSize = T5810_INTEL_SETUP_SIZE;
    gSession.Stores[T5810_STORE_INTEL_SETUP].Loaded       = TRUE;
    gSession.Stores[T5810_STORE_SETUP].Original           = gSession.SetupOriginal;
    gSession.Stores[T5810_STORE_SETUP].Staged             = gSession.SetupStaged;
    gSession.Stores[T5810_STORE_SETUP].ExpectedSize       = T5810_SETUP_SIZE;
    gSession.Stores[T5810_STORE_SETUP].Loaded             = TRUE;
    gStoresLiveLoaded                                     = FALSE;
    SetToast (COL_WARN_TX, "Read-Only Preview: A34 IntelSetup/Setup absent on this firmware.");
  }

#if T5810_ALLOW_REAL_NVRAM_WRITE
  gCaps.LiveHardwareValidated = (BOOLEAN)(gStoresLiveLoaded && NativeSnapshotValid (&gCaps, &gSession));
#endif
  // Load T5810ModConfig (profiles + watchdog).
  if (EFI_ERROR (T5810ModConfigLoad (&gModCfg, &ModRecovered))) {
    gCaps.LiveHardwareValidated = FALSE;
  }
  if (!IsLockedV3 ()) {
    gModCfg.ActiveSettings.TbuV3Enabled = 0U;
  }

#if T5810_OVMF_MOCK_BUILD == 1
  if (IsLockedV3 () && CheckAndConsumeMockEspFlag (ImageHandle, L"REV0.TXT")) {
    gTel.MicrocodeRevValid = TRUE;
    gTel.MicrocodeRev      = 0U;
  }
  // Optional OVMF automated test trigger: simulate 2 consecutive failed boots -> 3rd boot Safe Mode.
  if (CheckAndConsumeMockEspFlag (ImageHandle, L"SIMFAIL.TXT")) {
    BOOLEAN  Apply1 = FALSE, Apply2 = FALSE, Apply3 = FALSE;
    (VOID)T5810WatchdogBeginBoot (&gModCfg, &gCaps, &Apply1);
    (VOID)T5810WatchdogBeginBoot (&gModCfg, &gCaps, &Apply2);
    (VOID)T5810WatchdogBeginBoot (&gModCfg, &gCaps, &Apply3);
    LogEvent ("WATCHDOG_SIM apply1=%u apply2=%u apply3=%u safemode=%u attempts=%u\r\n",
              (UINT32)Apply1, (UINT32)Apply2, (UINT32)Apply3,
              (UINT32)gModCfg.Watchdog.SafeModeActive,
              (UINT32)gModCfg.Watchdog.BootAttemptCount);
  }
#endif

  CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));

  LogEvent (
    "START T5810GUI gop=%ux%u arch=%a mock=%u canWrite=%u storesLive=%u safemode=%u hii=%u pci=%u ucode=0x%X tbu=%u tbuState=%a cstateWarn=%u\r\n",
    gFb.Width,
    gFb.Height,
    T5810ArchetypeToString (T5810ClassifyCpu (&gCaps)),
    (UINT32)T5810_OVMF_MOCK_BUILD,
    (UINT32)T5810CanWriteNvram (&gCaps, NULL),
    (UINT32)gStoresLiveLoaded,
    (UINT32)gModCfg.Watchdog.SafeModeActive,
    (UINT32)gTel.HiiCount,
    (UINT32)gTel.PciCount,
    gTel.MicrocodeRev,
    (UINT32)gModCfg.ActiveSettings.TbuV3Enabled,
    GetV3TbuStatusStr (),
    (UINT32)IsTbuCStateWarningActive (NULL, NULL)
    );

  LogEvent ("LIVE %a\r\n", mSlots.Evidence);
  LogEvent ("TOPOLOGY checks=%u q35=%u nvme=%u\r\n",
            mSlots.FixtureChecks, mSlots.Q35Walk, gModCfg.Edk2NvmeEnable);
#if T5810_OVMF_MOCK_BUILD
  {
    UINTN I;
    UINT32 Values[ARRAY_SIZE (mReBarDefaults)];
    for (I = 0; I < ARRAY_SIZE (mReBarDefaults); I++) {
      Values[I] = MAX_UINT32;
      (VOID)T5810StoreGetField (&gSession, mReBarDefaults[I].Field, &Values[I]);
    }
    LogEvent ("REBAR stores above=%u alloc=%u space=%u base=%u size=%u\r\n",
              Values[0], Values[1], Values[2], Values[3], Values[4]);
  }
#endif
  mClassic = (BOOLEAN)(gFb.Width == 1024 && gFb.Height == 768);
  if (mClassic) SwitchTab (TAB_OC_POWER);
#if T5810_OVMF_MOCK_BUILD
  Status = RecallPreview (TRUE);
  if (!EFI_ERROR (Status)) SetToast (COL_PENDING_TX, BenchPending () ?
    "One-session ratio preview. B inspects the table. F5 restores the baseline." :
    "One-session preview. F10 saves it. F5 restores the baseline.");
  else if (Status != EFI_NOT_FOUND) SetToast (COL_WARN_TX, "Skipped the pending preview trial (%r).",Status);
  LogEvent ("EXTENDED fan=%u link=%u rate=%u\r\n",Staged (T5810_FID_EXT_FAN_LEVEL),
            Staged (T5810_FID_EXT_LINK),Staged (T5810_FID_MEMORY_FREQUENCY));
#endif
  // Initial render
  if (IsUnlockedCpu ()) LogBench ("start");
  RebuildTabItems ();
  RenderFrame ();

  // Main interactive event loop
  while (gRunning) {
    EFI_KEY_DATA  Kd;

    if (PollKeyboard (&Kd)) {
      HandleKey (&Kd);
    }
    PollPointer ();

    if (gNeedsRedraw) {
      RenderFrame ();
    }

    gBS->Stall (20000); // 20 ms cooperative poll slice
    TickCounter++;
    if (TickCounter % 1500U == 0U) gNeedsRedraw = TRUE;
    if ((TickCounter % 75U) == 0U && gModal == MODAL_NONE &&
        (gActiveTab == TAB_DASHBOARD || gActiveTab == TAB_HW_FANS))
    {
      TelemetryRefreshLive (&gCaps, &gTel);
      gNeedsRedraw = TRUE;
    }
  }

  LogEvent ("END T5810GUI status=OK\r\n");
  CloseEventLog ();
  TelemetryShutdown ();
  FbFree (&gFb);
  return EFI_SUCCESS;
}
