/** @file
  C612Gui.efi — Compact Native GOP Graphical Setup & Telemetry Dashboard
  for Dell Precision C612 (C612 / BIOS A34).

  Links directly against build/p2v2/ConfigLib (C612ConfigLib) with a separate active target.
**/

#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SerialIo.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/SimplePointer.h>
#include "GuiInternal.h"
#include "SlotMap.h"
#include "UsbExport.h"
#define ITEM_KIND_NVME 4U
STATIC SLOT_MAP mSlots;
STATIC UINTN mInventoryPage;
#if C612_ALLOW_REAL_NVRAM_WRITE
#if C612_OVMF_MOCK_BUILD || C612_TEST_PROFILE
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
  TAB_COUNT     = 6
} C612_TAB_ID;

typedef enum {
  MODAL_NONE     = 0,
  MODAL_SAVE_F10 = 1,
  MODAL_OC_F9    = 2,
  MODAL_FALLBACK = 3,
  MODAL_FLIGHT_LOG,
  MODAL_USB_PICK,
  MODAL_USB_RESULT
} C612_MODAL_ID;

// Synthetic ModConfig pseudo-field IDs on PCIe and OC tabs
#define ITEM_KIND_NVRAM          0U
#define ITEM_KIND_REBAR_ENABLE   1U
#define ITEM_KIND_REBAR_SIZE     2U
#define ITEM_KIND_TBU_V3         3U

typedef struct {
  UINT8           Kind;
  C612_FIELD_ID  FieldId;
} C612_LIST_ITEM;

// ---------------------------------------------------------------------------
// Static Application State (avoid large UEFI stack frames)
// ---------------------------------------------------------------------------
STATIC C612_FB             gFb;
STATIC C612_HW_CAPS        gCaps;
STATIC C612_GUI_TELEMETRY  gTel;
STATIC C612_STORE_SESSION  gSession;
STATIC C612_MOD_CONFIG     gModCfg;
STATIC C612_MOD_CONFIG     gModCfgOrig;
STATIC C612_FIELD_DIFF     gDiffs[C612_FID_COUNT];
STATIC C612_LIST_ITEM      gTabItems[C612_MAX_TAB_ITEMS];

STATIC BOOLEAN              gStoresLiveLoaded = FALSE;
STATIC BOOLEAN              gModCfgDirty      = FALSE;
STATIC BOOLEAN              gShowHidden       = FALSE;
STATIC BOOLEAN              gRunning          = TRUE;
STATIC BOOLEAN              gNeedsRedraw      = TRUE;

STATIC C612_TAB_ID         gActiveTab        = TAB_DASHBOARD;
STATIC C612_MODAL_ID       gModal            = MODAL_NONE;
STATIC UINTN                gTabItemCount     = 0;
STATIC UINTN                gTabHiddenCount   = 0;
STATIC INT32                gSelIdx           = 0;
STATIC INT32                gScrollTop        = 0;
STATIC INT32                gHiiSel           = 0;
STATIC INT32                gHiiScroll        = 0;
STATIC INT32                gModalSel         = 0;
// F9 edits the DXE profile directly without enabling PEI OcInit.
STATIC UINTN mSetting;
STATIC CONST CHAR8 *mLabels[] = {
  "PL1 W", "PL2 W", "Ring min", "Ring max", "Core mV offset", "CLR mV offset",
  "Uncore mV offset", "VCCU mV offset", "Core mV override", "CLR mV override",
  "TBU v3 (0=Off,1=On)"
};

STATIC
INT32
ProfileValue (C612_OC_PROFILE *P, INT32 Delta)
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
    EDIT (4, CoreOffsetMv, INT16, -150, 150);
    EDIT (5, ClrOffsetMv, INT16, -150, 150);
    EDIT (6, UncoreOffsetMv, INT16, -150, 150);
    EDIT (7, VccuOffsetMv, INT16, -150, 150);
    EDIT (8, CoreVoltOverrideMv, UINT16, 0, 1350);
    EDIT (9, ClrVoltOverrideMv, UINT16, 0, 1300);
    case 10:
      if (Delta != 0) { P->TbuV3Enabled = (Delta > 0) ? 1U : 0U; }
      return (INT32)P->TbuV3Enabled;
  }
#undef EDIT
  return 0;
}

STATIC EFI_HANDLE           mAppImageHandle   = NULL;
STATIC INT32                gProfileSlotSel   = 0;

STATIC
BOOLEAN
IsLockedV3 (
  VOID
  )
{
  return (BOOLEAN)(C612_BOARD_WITH_TBU && C612ClassifyCpu (&gCaps) == C612_CPU_LOCKED_V3);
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

  (VOID)C612StoreGetField (&gSession, C612_FID_CPU_C3_REPORT, &C3Val);
  (VOID)C612StoreGetField (&gSession, C612_FID_CPU_C6_REPORT, &C6Val);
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
STATIC C612_RECT  gTabRects[TAB_COUNT];
STATIC C612_RECT  gListAreaRect;
STATIC INT32       gListRowHeight = 24;
STATIC C612_RECT  gModalBtnRects[8];
STATIC UINTN       gModalBtnCount = 0;

// Optional ESP event log for OVMF automated verification
STATIC EFI_FILE_PROTOCOL  *gLogFile = NULL;
STATIC EFI_SERIAL_IO_PROTOCOL *mTestSerial;
STATIC C612_BOOT_LOG mFlightLog;
STATIC EFI_STATUS mFlightStatus;
STATIC UINTN mFlightTop, mFlightRows, mFlightPage;
STATIC C612_USB_VOLUME mUsbVolumes[8];
STATIC UINTN mUsbCount, mCaptureNumber;
STATIC EFI_STATUS mExportStatus;

STATIC CONST CHAR8 *mRebootOptions[] = {
  "Save & Cold-Reboot -> Custom Setup",
  "Save & Warm-Reboot -> Custom Setup",
  "Reboot -> Stock Dell Setup",
  "Save & Reboot Normally",
  "Discard & Exit"
};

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

  if (gLogFile == NULL && mTestSerial == NULL) {
    return;
  }
  VA_START (Args, Fmt);
  Len = AsciiVSPrint (Buf, sizeof (Buf), Fmt, Args);
  VA_END (Args);
  if (Len > 0) {
    Written = Len;
    if (gLogFile != NULL) {
      (VOID)gLogFile->Write (gLogFile, &Written, Buf);
      (VOID)gLogFile->Flush (gLogFile);
    } else {
      (VOID)mTestSerial->Write (mTestSerial, &Written, Buf);
    }
  }
}

#if C612_OVMF_MOCK_BUILD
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
                L"C612Gui.log",
                EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE,
                0
                );
  Root->Close (Root);
}
#endif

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

#if C612_OVMF_MOCK_BUILD == 1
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
  IN CONST C612_MOD_CONFIG  *Cfg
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
  IN  C612_FIELD_STATE  State,
  OUT UINT32             *Bg,
  OUT UINT32             *Bd,
  OUT UINT32             *Tx
  )
{
  switch (State) {
    case C612_STATE_VERIFIED:
      *Bg = COL_VERIFIED_BG; *Bd = COL_VERIFIED_BD; *Tx = COL_VERIFIED_TX; break;
    case C612_STATE_PENDING:
      *Bg = COL_PENDING_BG;  *Bd = COL_PENDING_BD;  *Tx = COL_PENDING_TX;  break;
    case C612_STATE_LOCKED:
      *Bg = COL_LOCKED_BG;   *Bd = COL_LOCKED_BD;   *Tx = COL_LOCKED_TX;   break;
    case C612_STATE_MISMATCH:
      *Bg = COL_MISMATCH_BG; *Bd = COL_MISMATCH_BD; *Tx = COL_MISMATCH_TX; break;
    case C612_STATE_UNSUPPORTED:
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
    case C612_FAIL_NONE:                 return "None";
    case C612_FAIL_BOOT_TIMEOUT_OR_HANG: return "2+ Consecutive Boot Failures";
    case C612_FAIL_POLICY_REJECT:        return "Policy Rejection";
    case C612_FAIL_USER_FORCED:          return "User Forced";
    case C612_FAIL_CRC_RECOVERY:         return "CRC32 Recovery";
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
    case C612_FALLBACK_KEY_SHIFT_F2: return "Shift+F2 / F1";
    case C612_FALLBACK_KEY_F10:      return "F10 / F1";
    case C612_FALLBACK_KEY_F8:       return "F8 / F1";
    default:                          return "Shift+F2";
  }
}

STATIC
VOID
FormatFieldValue (
  IN  CONST C612_FIELD_DESC  *Desc,
  IN  UINT32                  Val,
  OUT CHAR8                   *Buf,
  IN  UINTN                   BufSize
  )
{
  UINTN  Idx;

  if (Desc == NULL || Buf == NULL || BufSize == 0) {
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
    if (Val == 0 && (Desc->Category == C612_CAT_CPU_OC || Desc->Category == C612_CAT_POWER_CURRENT ||
                     Desc->Category == C612_CAT_FIVR_VOLTAGE))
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
  IN CONST C612_FIELD_DESC  *Desc,
  IN C612_TAB_ID            Tab
  )
{
  switch (Tab) {
    case TAB_OC_POWER:
      return (BOOLEAN)(Desc->Category == C612_CAT_CPU_OC ||
                       Desc->Category == C612_CAT_POWER_CURRENT ||
                       Desc->Category == C612_CAT_FIVR_VOLTAGE);
    case TAB_MEMORY:
      return (BOOLEAN)(Desc->Category == C612_CAT_MEMORY_ECC);
    case TAB_PCIE:
      return (BOOLEAN)(Desc->Category == C612_CAT_PCIE_MMIO_REBAR);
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
  C612_CPU_ARCHETYPE Arch = C612ClassifyCpu (&gCaps);

  gTabItemCount   = 0;
  gTabHiddenCount = 0;

  if (gActiveTab == TAB_OC_POWER && (!C612_BOARD_WITH_TBU || IsLockedV3 () || gShowHidden)) {
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_TBU_V3;
    gTabItems[gTabItemCount].FieldId = C612_FID_NONE;
    gTabItemCount++;
  }

  if (gActiveTab == TAB_PCIE) {
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_REBAR_ENABLE;
    gTabItems[gTabItemCount].FieldId = C612_FID_NONE;
    gTabItemCount++;
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_NVME;
    gTabItems[gTabItemCount++].FieldId = C612_FID_NONE;
    gTabItems[gTabItemCount].Kind    = ITEM_KIND_REBAR_SIZE;
    gTabItems[gTabItemCount].FieldId = C612_FID_NONE;
    gTabItemCount++;
  }

  for (Idx = 0; Idx < (UINTN)C612_FID_COUNT && gTabItemCount < C612_MAX_TAB_ITEMS; Idx++) {
    CONST C612_FIELD_DESC  *Desc = &gC612BoardProfile[Idx];
    C612_FIELD_EVAL        Eval;

    if (!FieldBelongsToTab (Desc, gActiveTab)) {
      continue;
    }

    ZeroMem (&Eval, sizeof (Eval));
    (VOID)C612EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);
    // Preserve the archetype's visibility even if a live package lock takes
    // precedence over the evaluator's normal Unsupported/Hidden result.
    if ((Arch == C612_CPU_LOCKED_V4 &&
         (Desc->Flags & (C612_FFLAG_REQUIRES_UNLOCKED_CPU | C612_FFLAG_V3_TBU_CONDITIONAL))) ||
        (Arch == C612_CPU_LOCKED_V3 && (Desc->Flags & C612_FFLAG_REQUIRES_UNLOCKED_CPU))) {
      Eval.Hidden = TRUE;
    }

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

STATIC
UINTN
GetTotalPendingCount (
  VOID
  )
{
  UINTN  Count = C612StoreComputeDiff (&gSession, gDiffs, C612_FID_COUNT);
  if (gModCfgDirty) {
    Count++;
  }
  return Count;
}

STATIC
VOID
SwitchTab (
  IN C612_TAB_ID  NewTab
  )
{
  if (NewTab >= TAB_COUNT) {
    return;
  }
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
STATIC
VOID
EditSelectedItem (
  IN INT32  Delta
  )
{
  C612_LIST_ITEM         *Item;
  CONST C612_FIELD_DESC  *Desc;
  C612_FIELD_EVAL        Eval;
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
      SetToast (COL_MISMATCH_TX, C612_BOARD_WITH_TBU ? "TBU requires locked Haswell-EP v3" :
                "T7810 NoTBU: stock early microcode retained");
      LogEvent ("EDIT_BLOCKED modcfg_tbu_v3=0 reason=%a\r\n", C612_BOARD_WITH_TBU ? "unsupported_arch" : "notbu_board");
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
    if (!gCaps.ReBarDeviceDetected) {
      SetToast (COL_MISMATCH_TX, "ReBAR blocked: no PCIe ExtCap 0x0015 device detected");
      return;
    }
    gModCfg.ActiveSettings.ReBarEnabled = (gModCfg.ActiveSettings.ReBarEnabled == 0) ? 1 : 0;
    gModCfgDirty                        = TRUE;
    gNeedsRedraw                        = TRUE;
    SetToast (COL_PENDING_TX, "Staged C612ModConfig ReBAR = %a", gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled");
    LogEvent ("EDIT modcfg_rebar=%u\r\n", (UINT32)gModCfg.ActiveSettings.ReBarEnabled);
    return;
  }

  if (Item->Kind == ITEM_KIND_REBAR_SIZE) {
    STATIC CONST UINT8  Sizes[] = { 0, 8, 9, 10, 11, 12, 13, 14, 15 };
    UINTN               Pos     = 0;
    UINTN               I;
    for (I = 0; I < ARRAY_SIZE (Sizes); I++) {
      if (Sizes[I] == gModCfg.ActiveSettings.ReBarTargetSizeCode) {
        Pos = I;
        break;
      }
    }
    Pos = (Delta >= 0) ? ((Pos + 1) % ARRAY_SIZE (Sizes)) : ((Pos + ARRAY_SIZE (Sizes) - 1) % ARRAY_SIZE (Sizes));
    gModCfg.ActiveSettings.ReBarTargetSizeCode = Sizes[Pos];
    gModCfgDirty                               = TRUE;
    gNeedsRedraw                               = TRUE;
    SetToast (COL_PENDING_TX, "Staged ReBAR Target Size = %a", ReBarSizeCodeToStr (Sizes[Pos]));
    LogEvent ("EDIT modcfg_rebar_size=%u\r\n", (UINT32)Sizes[Pos]);
    return;
  }

  Desc = C612GetFieldDesc (Item->FieldId);
  if (Desc == NULL) {
    return;
  }

  (VOID)C612EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);
  if (!Eval.Editable) {
    SetToast (COL_WARN_TX, "Blocked: %a", Eval.Reason);
    LogEvent ("EDIT_BLOCKED fid=%u reason=%a\r\n", (UINT32)Desc->Id, Eval.Reason);
    return;
  }

  if (Desc->Id == C612_FID_OC_LOCK) {
    BOOLEAN  CurLock = TRUE;
    (VOID)C612StoreGetOcLockEnabled (&gSession, &CurLock);
    Status = C612StoreStageOcLockEnabled (&gSession, &gCaps, (BOOLEAN)!CurLock, &Reason);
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

  if ((Desc->Id == C612_FID_OC_FEATURE && NewVal != 0) ||
      (Desc->Id >= C612_FID_XE_RATIO_LIMIT_01 && Desc->Id <= C612_FID_XE_RATIO_LIMIT_24 &&
       C612ClassifyCpu (&gCaps) == C612_CPU_LOCKED_V3)) {
    SetToast (COL_WARN_TX, "Keep PEI OcInit idle. Use F9 / DXE settings.");
    return;
  }
  Status = C612StoreStageField (&gSession, &gCaps, Desc->Id, NewVal, &Reason);
  if (EFI_ERROR (Status)) {
    SetToast (COL_MISMATCH_TX, "Rejected: %a", Reason ? Reason : "Policy/clamp violation");
    LogEvent ("EDIT_REJECT fid=%u val=%u status=%r\r\n", (UINT32)Desc->Id, NewVal, Status);
  } else {
    CHAR8  ValStr[48];
    FormatFieldValue (Desc, NewVal, ValStr, sizeof (ValStr));
    SetToast (COL_PENDING_TX, "Staged %a = %a", Desc->Prompt, ValStr);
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
  STATIC CONST CHAR8  *TabLabels[TAB_COUNT] = {
    "1 Dashboard",
    "2 OC & Power",
    "3 Memory & ECC",
    "4 PCIe & Storage",
    "5 Hardware & Fans",
    "6 Raw HII / Fallback"
  };

  // Top Status Bar (38 px)
  FbFillRect (&gFb, 0, 0, W, 38, COL_TOPBAR);
  FbHLine (&gFb, 0, 37, W, COL_BORDER);

  FbDrawText (&gFb, 14, 11, "C612 A34 Custom UEFI", COL_TEXT, 200, TRUE);

  // Archetype badge
  {
    C612_CPU_ARCHETYPE  Arch = C612ClassifyCpu (&gCaps);
    UINT32               Bg = COL_ACCENT_SOFT, Bd = COL_ACCENT, Tx = COL_TEXT;
    if (Arch == C612_CPU_UNLOCKED_V3 || Arch == C612_CPU_UNLOCKED_V4) {
      Bg = COL_VERIFIED_BG; Bd = COL_VERIFIED_BD; Tx = COL_VERIFIED_TX;
    } else if (Arch == C612_CPU_LOCKED_V3) {
      Bg = COL_PENDING_BG; Bd = COL_PENDING_BD; Tx = COL_PENDING_TX;
    }
    INT32  Bx = 204;
    Bx += FbDrawBadge (&gFb, Bx, 9, C612ArchetypeToString (Arch), Bg, Bd, Tx) + 8;

    // Short CPU model (strip "Intel(R) Xeon(R) CPU " prefix if present)
    CONST CHAR8  *CpuShort = gTel.CpuBrand;
    CONST CHAR8  *XeonPtr  = AsciiStrStr (gTel.CpuBrand, "E5-");
    if (XeonPtr != NULL) {
      CpuShort = XeonPtr;
    }
    FbDrawText (&gFb, Bx, 11, CpuShort, COL_TEXT_DIM, W - Bx - 420, FALSE);
  }

  // Right-aligned status pills in Top Bar
  Rx = W - 12;

  // GOP resolution
  AsciiSPrint (Buf, sizeof (Buf), "%ux%u", gFb.Width, gFb.Height);
  Rx -= ((INT32)AsciiStrLen (Buf) * 8 + 12);
  FbDrawBadge (&gFb, Rx, 9, Buf, COL_PANEL, COL_BORDER, COL_TEXT_DIM);
  Rx -= 6;

  // Write safety mode pill
  if (C612CanWriteNvram (&gCaps, NULL)) {
    Rx -= (9 * 8 + 12);
    FbDrawBadge (&gFb, Rx, 9, C612_OVMF_MOCK_BUILD ? "OVMF MOCK" : "ACTIVE NV", COL_UNKNOWN_BG, COL_UNKNOWN_BD, COL_UNKNOWN_TX);
  } else {
    Rx -= (9 * 8 + 12);
    FbDrawBadge (&gFb, Rx, 9, "READ-ONLY", COL_WARN_BG, COL_WARN_BD, COL_WARN_TX);
  }
  Rx -= 6;

  // Pending changes pill
  Pending = GetTotalPendingCount ();
  AsciiSPrint (Buf, sizeof (Buf), "Pending:%u", (UINT32)Pending);
  Rx -= ((INT32)AsciiStrLen (Buf) * 8 + 12);
  if (Pending > 0) {
    FbDrawBadge (&gFb, Rx, 9, Buf, COL_PENDING_BG, COL_PENDING_BD, COL_PENDING_TX);
  } else {
    FbDrawBadge (&gFb, Rx, 9, Buf, COL_PANEL, COL_BORDER, COL_TEXT_DIM);
  }
  Rx -= 6;

  // Active OC Profile pill
  AsciiSPrint (Buf, sizeof (Buf), "Prof:%a", gModCfg.ActiveSettings.Name);
  if (AsciiStrLen (Buf) > 22) {
    Buf[22] = '\0';
  }
  Rx -= ((INT32)AsciiStrLen (Buf) * 8 + 12);
  FbDrawBadge (&gFb, Rx, 9, Buf, COL_PANEL_ALT, COL_BORDER, COL_TEXT);
  Rx -= 6;

  // Safe Mode pill if active
  if (gModCfg.Watchdog.SafeModeActive != 0) {
    Rx -= (9 * 8 + 12);
    FbDrawBadge (&gFb, Rx, 9, "SAFE MODE", COL_SAFE_BG, COL_SAFE_BD, COL_SAFE_TX);
  }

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

  // Tab Navigation Bar (34 px)
  FbFillRect (&gFb, 0, Y, W, 34, COL_TABBAR);
  FbHLine (&gFb, 0, Y + 33, W, COL_BORDER);

  {
    INT32  TabX = 12;
    for (I = 0; I < TAB_COUNT; I++) {
      INT32    Tw     = (INT32)AsciiStrLen (TabLabels[I]) * 8 + 20;
      BOOLEAN  Active = ((C612_TAB_ID)I == gActiveTab);
      BOOLEAN  Hover  = gMouseVisible && RectContains ((C612_RECT){ TabX, Y + 4, Tw, 29 }, gMouseX, gMouseY);

      gTabRects[I].X = TabX;
      gTabRects[I].Y = Y + 4;
      gTabRects[I].W = Tw;
      gTabRects[I].H = 29;

      if (Active) {
        FbFillRect (&gFb, TabX, Y + 4, Tw, 29, COL_PANEL);
        FbDrawRect (&gFb, TabX, Y + 4, Tw, 29, COL_BORDER);
        FbFillRect (&gFb, TabX + 1, Y + 4, Tw - 2, 2, COL_ACCENT);
        FbHLine (&gFb, TabX + 1, Y + 32, Tw - 2, COL_PANEL);
        FbDrawText (&gFb, TabX + 10, Y + 11, TabLabels[I], COL_TEXT, Tw - 16, TRUE);
      } else {
        if (Hover) {
          FbFillRect (&gFb, TabX, Y + 6, Tw, 26, COL_ROW_HOVER);
        }
        FbDrawText (&gFb, TabX + 10, Y + 11, TabLabels[I], Hover ? COL_TEXT : COL_TEXT_DIM, Tw - 16, FALSE);
      }
      TabX += Tw + 6;
    }
  }

  Y += 34;

  // Footer Key-Hint Bar (28 px at bottom)
  {
    INT32  Fy = (INT32)gFb.Height - 28;
    FbFillRect (&gFb, 0, Fy, W, 28, COL_FOOTER);
    FbHLine (&gFb, 0, Fy, W, COL_BORDER);
    if (gToastMsg[0] != '\0') {
      FbDrawText (&gFb, 14, Fy + 6, gToastMsg, gToastColor, W / 2 - 24, FALSE);
      FbDrawText (&gFb, W / 2 + 8, Fy + 6, "[F7] Flight Log  [F8] USB Export  [F9] Profiles  [F10] Reboot/Exit", COL_TEXT_DIM, W / 2 - 20, FALSE);
    } else {
      FbDrawText (
        &gFb,
        14,
        Fy + 6,
        "[Left/Right/Tab] Tabs  [Up/Down] Select  [Enter/+/-] Edit  [F7] Flight Log  [F8] USB Export  [F9] Profiles  [F10] Reboot/Exit",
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

    AsciiSPrint (Buf, sizeof (Buf), "CPUID 0x%06X | %u Cores | %a", gCaps.CpuSignature, (UINT32)gCaps.PackageCores, C612ArchetypeToString (C612ClassifyCpu (&gCaps)));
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
      AsciiSPrint (Buf, sizeof (Buf), "N/A (MSRs require native Dell C612 A34)");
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
                   gTel.CoreTempC, C612_CH_DEGREE, gTel.PkgTempC, C612_CH_DEGREE, gTel.TjMaxC, C612_CH_DEGREE);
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

  // --- Card 2: Live C612 EC Telemetry (PwsEc 94FBA9BC) ---
  DrawCard (X2, Y1, ColW, TopH, "C612 EC Telemetry (DELL_PWS_EC_PROTOCOL 94FBA9BC)");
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
    FbDrawText (&gFb, X2 + 174, Cy + 2, "0 EC Voltage Probes on C612 SKU", COL_TEXT_DIM, Tw - 165, FALSE);
    Cy += 26;

    // Compact 2-column thermal readout (all 9 verified probes 0..8)
    FbDrawText (&gFb, X2 + 12, Cy, "Thermal Probes (0..8):", COL_ACCENT, Tw, TRUE);
    Cy += 18;
    for (I = 0; I < C612_EC_TEMP_COUNT; I++) {
      INT32  Tx = X2 + 12 + (INT32)(I % 2) * (Tw / 2 + 4);
      INT32  Ty = Cy + (INT32)(I / 2) * 18;
      if (gTel.Temps[I].Valid) {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-14a %2d.%1d%cC",
                     (UINT32)gTel.Temps[I].EcIndex,
                     gTel.Temps[I].Name,
                     gTel.Temps[I].TempDeciC / 10,
                     (gTel.Temps[I].TempDeciC >= 0) ? (gTel.Temps[I].TempDeciC % 10) : ((-gTel.Temps[I].TempDeciC) % 10),
                     C612_CH_DEGREE);
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "[%u] %-14a  N/A", (UINT32)gTel.Temps[I].EcIndex, gTel.Temps[I].Name);
      }
      FbDrawText (&gFb, Tx, Ty, Buf, gTel.Temps[I].Valid ? COL_TEXT : COL_TEXT_MUTED, Tw / 2 - 4, FALSE);
    }
    Cy += 5 * 18 + 6;

    // 5 verified non-contiguous fan tachometers (0, 2, 3, 4, 6)
    FbDrawText (&gFb, X2 + 12, Cy, "Fans (EC Idx 0, 2, 3, 4, 6):", COL_ACCENT, Tw, TRUE);
    Cy += 18;
    for (I = 0; I < C612_EC_FAN_COUNT; I++) {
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

    (VOID)C612StoreGetField (&gSession, C612_FID_SETUP_ABOVE_4G, &Above4G);
    (VOID)C612StoreGetField (&gSession, C612_FID_SETUP_ABOVE_4G_GATE, &Gate70);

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
                 (UINT32)C612_WATCHDOG_FAIL_THRESHOLD,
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
  C612_LIST_ITEM         *Item;
  CONST C612_FIELD_DESC  *Desc;
  C612_FIELD_EVAL        Eval;
  UINT32                  Bg, Bd, Tx;

  DrawCard (X, Y, W, H, "Control Inspector (Requested vs. Actual)");

  if (gTabItemCount == 0 || gSelIdx < 0 || gSelIdx >= (INT32)gTabItemCount) {
    FbDrawText (&gFb, X + 12, Cy, "No controls visible under current hardware policy.", COL_TEXT_DIM, Tw, FALSE);
    return;
  }

  Item = &gTabItems[gSelIdx];

  // Handle synthetic C612ModConfig Haswell-EP v3 TBU row
  if (Item->Kind == ITEM_KIND_TBU_V3) {
    BOOLEAN  LockedV3 = IsLockedV3 ();
    BOOLEAN  C3On     = FALSE;
    BOOLEAN  C6On     = FALSE;
    BOOLEAN  CStateWarn = IsTbuCStateWarningActive (&C3On, &C6On);

    FbDrawText (&gFb, X + 12, Cy, "C612ModConfig: Haswell-EP v3 TBU Mode", COL_TEXT, Tw, TRUE);
    Cy += 24;

    if (!C612_BOARD_WITH_TBU) {
      FbDrawBadge (&gFb, X + 12, Cy, "NoTBU", COL_UNSUPP_BG, COL_UNSUPP_BD, COL_UNSUPP_TX);
      FbDrawTextWrapped (&gFb, X + 12, Cy + 30, Tw, 4, 17,
                         "T7810 retains stock early microcode. TBU requires verified dual-socket S3 and AP restore.",
                         COL_TEXT_DIM);
      return;
    }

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

    DrawKvRow (X + 12, Cy, 118, Tw, "Store:", "C612ModConfig v0202 (CRC32)", COL_TEXT);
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
    DrawKvRow (X+12, Cy, 118, Tw, "Store", "C612ModConfig v0202", COL_TEXT_DIM);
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

  // Handle synthetic C612ModConfig ReBAR rows
  if (Item->Kind == ITEM_KIND_REBAR_ENABLE || Item->Kind == ITEM_KIND_REBAR_SIZE) {
    BOOLEAN  IsEn = (Item->Kind == ITEM_KIND_REBAR_ENABLE);
    FbDrawText (&gFb, X + 12, Cy, IsEn ? "C612ModConfig: ReBAR Enable" : "C612ModConfig: ReBAR Target Size", COL_TEXT, Tw, TRUE);
    Cy += 24;

    if (!gCaps.ReBarDeviceDetected) {
      FbDrawBadge (&gFb, X + 12, Cy, "Unsupported", COL_UNSUPP_BG, COL_UNSUPP_BD, COL_UNSUPP_TX);
    } else if (gModCfgDirty) {
      FbDrawBadge (&gFb, X + 12, Cy, "Pending", COL_PENDING_BG, COL_PENDING_BD, COL_PENDING_TX);
    } else {
      FbDrawBadge (&gFb, X + 12, Cy, "Verified", COL_VERIFIED_BG, COL_VERIFIED_BD, COL_VERIFIED_TX);
    }
    Cy += 28;

    DrawKvRow (X + 12, Cy, 118, Tw, "Store:", "C612ModConfig (CRC32)", COL_TEXT);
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
      "Phase 4 pre-PciBus DXE driver (Dell DXE FV, dispatches before PciBus & EndOfDxe) reads this field alongside Setup +0x2A=1 to negotiate GPU BAR sizing cleanly.",
      COL_TEXT_DIM
      );
    return;
  }

  Desc = C612GetFieldDesc (Item->FieldId);
  if (Desc == NULL) {
    return;
  }
  ZeroMem (&Eval, sizeof (Eval));
  (VOID)C612EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);
  GetStateColors (Eval.State, &Bg, &Bd, &Tx);

  // Prompt title
  FbDrawText (&gFb, X + 12, Cy, Desc->Prompt, COL_TEXT, Tw, TRUE);
  Cy += 24;

  // Requested vs Actual Status Badge
  {
    INT32  Bx = X + 12;
    Bx += FbDrawBadge (&gFb, Bx, Cy, C612StateToString (Eval.State), Bg, Bd, Tx) + 8;
    if (Eval.UiGrayed) {
      Bx += FbDrawBadge (&gFb, Bx, Cy, "UI GRAYED", COL_WARN_BG, COL_WARN_BD, COL_WARN_TX) + 8;
    }
    if ((Desc->Flags & C612_FFLAG_PRE_DXE_MRC_RISK) != 0) {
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
               (Desc->Store == C612_STORE_INTEL_SETUP) ? "IntelSetup" : "Setup",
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
  AsciiSPrint (Buf, sizeof (Buf), "IFR [%u..%u] | Clamp [%u..%u]",
               Desc->IfrMin, Desc->IfrMax, Desc->SafeMin, Desc->SafeMax);
  DrawKvRow (X + 12, Cy, 108, Tw, "Bounds:", Buf, COL_TEXT_DIM);
  Cy += 20;

  DrawKvRow (
    X + 12, Cy, 108, Tw,
    "HW Validate:",
    Desc->RequiresHardwareValidation ? "REQUIRED on physical C612" : "Verified in A34 static analysis",
    Desc->RequiresHardwareValidation ? COL_WARN_TX : COL_VERIFIED_TX
    );
  Cy += 24;

  // Special polarity / dependency / Xeon / Pre-DXE callouts
  if ((Desc->Flags & C612_FFLAG_INVERTED_POLARITY) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 38, COL_WARN_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 38, COL_WARN_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 2, 16, "INVERTED POLARITY (C75 +1271h): raw 0 = Lock Enabled (MSR 0x194[20]=1), raw 1 = Lock Disabled.", COL_WARN_TX);
    Cy += 44;
  }
  if ((Desc->Flags & C612_FFLAG_PRE_DXE_MRC_RISK) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 48, COL_SAFE_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 48, COL_SAFE_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 3, 15, "PRE_DXE_MRC_RISK: Locked until CMOS/PEI recovery is verified. DXE watchdog cannot catch PEI MRC training hangs.", COL_SAFE_TX);
    Cy += 54;
  }
  if ((Desc->Flags & C612_FFLAG_XEON_HEDT_GATING) != 0) {
    FbFillRect (&gFb, X + 12, Cy, Tw, 36, COL_WARN_BG);
    FbDrawRect (&gFb, X + 12, Cy, Tw, 36, COL_WARN_BD);
    FbDrawTextWrapped (&gFb, X + 18, Cy + 4, Tw - 12, 2, 16, "XEON CLAMP: 1/8 A steps. Raw 0x0800 (HEDT unlimited ICC) is blocked on Xeon SKUs (max 0x07F8 = 255.0 A).", COL_WARN_TX);
    Cy += 42;
  }
  if (Desc->DepType == C612_DEP_UI_GRAYED_WHEN_EQ && Desc->DepFieldId != C612_FID_NONE) {
    CONST C612_FIELD_DESC  *Dep = C612GetFieldDesc (Desc->DepFieldId);
    AsciiSPrint (Buf, sizeof (Buf), "UI Dependency: Stock Setup grays this field when %a == %u.", Dep ? Dep->Prompt : "Gate", Desc->DepValue);
    Cy += FbDrawTextWrapped (&gFb, X + 12, Cy, Tw, 2, 16, Buf, COL_WARN_TX) * 16 + 6;
  }
  if ((Desc->Id == C612_FID_CPU_C3_REPORT || Desc->Id == C612_FID_CPU_C6_REPORT) &&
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
    INT32 TblH = C612_BOARD == 7810 ? 266 : 170;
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
      for (UINTN I = 0; I < SLOT_COUNT; I++) {
        PHYSICAL_SLOT *S = &mSlots.Slots[I];
        CHAR8 Saved[24], Links[64];
        UINT16 Offset = gC612Slots[I].IfrOffset;
        AsciiStrCpyS (Saved, sizeof (Saved), Offset ? "Unknown" : "-");
        if (Offset && gStoresLiveLoaded) {
          UINTN Port = I == 0 ? 0 : (I == 1 ? 1 : 2);
          FormatFieldValue (C612GetFieldDesc ((C612_FIELD_ID)(C612_FID_IIO_PORT1_BIFURC + Port)),
                            gSession.IntelOriginal[Offset], Saved, sizeof (Saved));
        }
        Links[0] = 0;
        for (UINTN F = 0; F < 4; ++F) {
          if (!(S->Functions & (1U << F))) continue;
          CHAR8 L[16];
          if (S->Width[F]) AsciiSPrint (L, sizeof (L), "%c:x%u/G%u ", 'A'+(UINT32)F, S->Width[F], S->Gen[F]);
          else AsciiSPrint (L, sizeof (L), "%c:-- ", 'A'+(UINT32)F);
          AsciiStrCatS (Links, sizeof (Links), L);
        }
        AsciiSPrint (Buf, sizeof (Buf), " %u    %02X.%u    %-10a  %-10a  %a%a",
                     (UINT32)I+1, gC612Slots[I].Device, gC612Slots[I].Function, SlotState (&mSlots,I+1), Saved,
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
        else AsciiStrCpyS (Slot, sizeof (Slot), N->Iio1 ? "IIO 1" : "?");
        if (N->Vendor) AsciiSPrint (Device, sizeof (Device), "%04X:%04X", N->Vendor, N->Device);
        else AsciiStrCpyS (Device, sizeof (Device), "-");
        AsciiSPrint (Buf, sizeof (Buf), " %-6a %02X:%02X.%u    x%u G%u    %-16a %-11a %a %a", Slot,
                     N->Bus,N->Dev,N->Fn,N->Width,N->Gen,N->Nvme ? N->Owner : "-", Device,
                     N->Rebar ? "ReBAR" : "", N->Sriov ? "SR-IOV" : "");
        FbDrawText (&gFb, LeftX+12, Ry, Buf, N->Nvme ? COL_VERIFIED_TX : COL_TEXT_DIM, LeftW-24, FALSE);
        Ry += 18;
      }
    }
#if C612_BOARD == 7810
    Ry = AreaY + 169;
    FbDrawText (&gFb, LeftX+12, Ry, "IIO 1 (Socket 1) Internal Topology", COL_ACCENT, LeftW-24, TRUE);
    Ry += 19;
    if (!gTel.Packages[1].Present) {
      FbDrawText (&gFb, LeftX+12, Ry, "Socket 1 absent", COL_TEXT_MUTED, LeftW-24, FALSE);
    } else {
      STATIC CONST C612_FIELD_ID Fields[] = {C612_FID_IIO1_IOU2, C612_FID_IIO1_IOU0, C612_FID_IIO1_IOU1};
      CHAR8 Split[3][16];
      UINTN Shown = 0;
      for (UINTN I = 0; I < ARRAY_SIZE (Fields); ++I) {
        CONST C612_FIELD_DESC *Desc = C612GetFieldDesc (Fields[I]);
        AsciiStrCpyS (Split[I], sizeof (Split[I]), "N/A");
        if (gStoresLiveLoaded) FormatFieldValue (Desc, gSession.IntelOriginal[Desc->Offset], Split[I], sizeof (Split[I]));
      }
      AsciiSPrint (Buf, sizeof (Buf), "Saved IFR: IOU2 %a  IOU0 %a  IOU1 %a", Split[0], Split[1], Split[2]);
      FbDrawText (&gFb, LeftX+12, Ry, Buf, COL_TEXT, LeftW-24, FALSE);
      for (UINTN I = 0; I < mSlots.Count && Shown < 2; ++I) {
        CONST PCI_NODE *N = &mSlots.Nodes[I];
        if (!N->Iio1) continue;
        AsciiSPrint (Buf, sizeof (Buf), "%a %02X:%02X.%u  x%u G%u", N->Bridge ? "Bridge" : "Endpoint",
                     N->Bus, N->Dev, N->Fn, N->Width, N->Gen);
        FbDrawText (&gFb, LeftX+12, Ry+17*(INT32)(++Shown), Buf, COL_TEXT, LeftW-24, FALSE);
      }
      if (!Shown) FbDrawText (&gFb, LeftX+12, Ry+17, "No IIO 1 link detected", COL_TEXT_MUTED, LeftW-24, FALSE);
    }
#endif
    ListY = AreaY + TblH + 10;
    ListH = AreaH - TblH - 10;
  }

  // Left Settings Card
  {
    CONST CHAR8  *CardTitle = "Settings";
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
        C612ArchetypeToString (C612ClassifyCpu (&gCaps)),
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
      BOOLEAN                 IsHover = gMouseVisible && RectContains ((C612_RECT){ LeftX + 6, Ry, LeftW - 12, gListRowHeight }, gMouseX, gMouseY);
      C612_LIST_ITEM         *Item   = &gTabItems[Idx];
      UINT32                  RowBg   = IsSel ? COL_ROW_SEL : (IsHover ? COL_ROW_HOVER : ((RowIdx & 1) ? COL_PANEL_ALT : COL_PANEL));
      CHAR8                   ValStr[48];
      UINT32                  Bg, Bd, Tx;
      CONST CHAR8             *Label;
      CONST CHAR8             *BadgeTxt;
      UINT32                  LabelCol = COL_TEXT;

      FbFillRect (&gFb, LeftX + 6, Ry, LeftW - 12, gListRowHeight - 1, RowBg);
      if (IsSel) {
        FbFillRect (&gFb, LeftX + 6, Ry, 3, gListRowHeight - 1, COL_ACCENT);
      }

      if (Item->Kind == ITEM_KIND_TBU_V3) {
        BOOLEAN  LockedV3 = IsLockedV3 ();
        Label = "C612ModConfig: Haswell-EP v3 TBU Mode";
        if (!LockedV3) {
          AsciiSPrint (ValStr, sizeof (ValStr), "Disabled (0)");
          BadgeTxt = "Unsupported"; GetStateColors (C612_STATE_UNSUPPORTED, &Bg, &Bd, &Tx);
          LabelCol = COL_TEXT_MUTED;
        } else {
          AsciiSPrint (ValStr, sizeof (ValStr), "%a",
                       gModCfg.ActiveSettings.TbuV3Enabled ? "On (Rev 0x0 TBU)" : "Off (Stock 0x306F2)");
          if (gModCfg.ActiveSettings.TbuV3Enabled != gModCfgOrig.ActiveSettings.TbuV3Enabled) {
            BadgeTxt = "Pending"; GetStateColors (C612_STATE_PENDING, &Bg, &Bd, &Tx);
          } else if (gTel.MicrocodeRevValid &&
                     ((gModCfg.ActiveSettings.TbuV3Enabled != 0U && gTel.MicrocodeRev == 0U) ||
                      (gModCfg.ActiveSettings.TbuV3Enabled == 0U && gTel.MicrocodeRev != 0U)))
          {
            BadgeTxt = "Verified"; GetStateColors (C612_STATE_VERIFIED, &Bg, &Bd, &Tx);
          } else {
            BadgeTxt = "Pending"; GetStateColors (C612_STATE_PENDING, &Bg, &Bd, &Tx);
          }
        }
      } else if (Item->Kind == ITEM_KIND_NVME) {
        Label = "EDK2 NVMe Driver (UEFI only)";
        AsciiSPrint (ValStr, sizeof (ValStr), "%a", gModCfg.Edk2NvmeEnable ? "On" : "Off (default)");
        BadgeTxt = gModCfg.Edk2NvmeEnable != gModCfgOrig.Edk2NvmeEnable ? "Pending" : "Experimental";
        GetStateColors (C612_STATE_PENDING, &Bg, &Bd, &Tx);
      } else if (Item->Kind == ITEM_KIND_REBAR_ENABLE || Item->Kind == ITEM_KIND_REBAR_SIZE) {
        BOOLEAN  IsEn = (Item->Kind == ITEM_KIND_REBAR_ENABLE);
        Label = IsEn ? "C612ModConfig: ReBAR Pre-PciBus Enable" : "C612ModConfig: ReBAR Target BAR Size";
        AsciiSPrint (ValStr, sizeof (ValStr), "%a",
                     IsEn ? (gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled")
                          : ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode));
        if (!gCaps.ReBarDeviceDetected) {
          BadgeTxt = "Unsupported"; GetStateColors (C612_STATE_UNSUPPORTED, &Bg, &Bd, &Tx);
          LabelCol = COL_TEXT_MUTED;
        } else if (gModCfgDirty) {
          BadgeTxt = "Pending"; GetStateColors (C612_STATE_PENDING, &Bg, &Bd, &Tx);
        } else {
          BadgeTxt = "Verified"; GetStateColors (C612_STATE_VERIFIED, &Bg, &Bd, &Tx);
        }
      } else {
        CONST C612_FIELD_DESC  *Desc = C612GetFieldDesc (Item->FieldId);
        C612_FIELD_EVAL        Eval;
        ZeroMem (&Eval, sizeof (Eval));
        (VOID)C612EvaluateField (&gSession, &gCaps, Desc->Id, &Eval);

        Label = Desc->Prompt;
        FormatFieldValue (Desc, Eval.StagedValue, ValStr, sizeof (ValStr));
        BadgeTxt = C612StateToString (Eval.State);
        GetStateColors (Eval.State, &Bg, &Bd, &Tx);
        if (!Eval.Editable || Eval.UiGrayed) {
          LabelCol = COL_TEXT_DIM;
        }
      }

      FbDrawText (&gFb, LeftX + 14, Ry + 4, Label, LabelCol, LeftW - 322, IsSel);
      FbDrawText (&gFb, LeftX + LeftW - 302, Ry + 4, ValStr, IsSel ? COL_TEXT : COL_TEXT_DIM, 184, IsSel);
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
  DrawCard (X1, Y1, ColW, AreaH, "Thermal Probes (EC Category 0x03)");
  {
    INT32  Cy = Y1 + 36;
    INT32  Tw = ColW - 24;

    FbDrawText (&gFb, X1 + 12, Cy, "EC  Sensor Name        Location     Reading    Health  Source", COL_ACCENT, Tw, FALSE);
    Cy += 20;
    FbHLine (&gFb, X1 + 12, Cy - 2, Tw, COL_BORDER);

    for (I = 0; I < C612_EC_TEMP_COUNT; I++) {
      C612_EC_TEMP_SENSOR  *T = &gTel.Temps[I];
      CHAR8                 ValStr[16];
      CONST CHAR8           *Hlth = (T->HealthStatus == 3) ? "OK" : ((T->HealthStatus == 6) ? "Absent" : "Warn");
      CONST CHAR8           *Src  = T->IsSynthetic ? "Mock" : (T->Valid ? "PwsEc" : "N/A");

      if (T->Valid) {
        AsciiSPrint (ValStr, sizeof (ValStr), "%2d.%1d%cC", T->TempDeciC / 10, (T->TempDeciC >= 0) ? (T->TempDeciC % 10) : ((-T->TempDeciC) % 10), C612_CH_DEGREE);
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
                   gTel.TjMaxC, C612_CH_DEGREE, gTel.CoreTempC, C612_CH_DEGREE, gTel.PkgTempC, C612_CH_DEGREE);
      FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_VERIFIED_TX, Tw, FALSE);
    } else {
      FbDrawText (&gFb, X1 + 12, Cy, "MSR 0x1A2 / 0x19C / 0x1B1: N/A outside native Dell C612 A34", COL_TEXT_MUTED, Tw, FALSE);
    }
    Cy += 22;

    for (I = 0; I < C612_BOARD_MAX_PACKAGES; ++I) {
      CHAR8 Revision[16], Oc[10], Power[10], Ring[16], Fivr[10];
      if (!gTel.Packages[I].Present) {
        AsciiSPrint (Buf, sizeof (Buf), "Socket %u  Absent", (UINT32)I);
        FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_TEXT_MUTED, Tw, FALSE);
        Cy += 20;
        continue;
      }
      AsciiSPrint (Revision, sizeof (Revision), gTel.Packages[I].RevisionValid ? "%08X" : "N/A", gTel.Packages[I].Revision);
      AsciiSPrint (Ring, sizeof (Ring), gTel.Packages[I].RingValid ? "%u-%ux" : "N/A",
                   (UINT32)((gTel.Packages[I].Ring >> 8) & 127), (UINT32)(gTel.Packages[I].Ring & 127));
      AsciiStrCpyS (Oc, sizeof (Oc), !gTel.Packages[I].FlexValid ? "N/A" : (gTel.Packages[I].Flex & BIT20) ? "Locked" : "Open");
      AsciiStrCpyS (Power, sizeof (Power), !gTel.Packages[I].PowerValid ? "N/A" : (gTel.Packages[I].Power & BIT63) ? "Locked" : "Open");
      AsciiStrCpyS (Fivr, sizeof (Fivr), !gTel.Packages[I].MailboxValid ? "N/A" : (gTel.Packages[I].Mailbox & BIT63) ? "Busy" : "Idle");
      AsciiSPrint (Buf, sizeof (Buf), "Socket %u  CPUID %08X  uCode %a", (UINT32)I, gTel.Packages[I].Signature, Revision);
      FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_ACCENT, Tw, FALSE);
      Cy += 16;
      AsciiSPrint (Buf, sizeof (Buf), "OC %a  Power %a  Ring %a  FIVR mailbox %a", Oc, Power, Ring, Fivr);
      FbDrawText (&gFb, X1 + 12, Cy, Buf, COL_TEXT, Tw, FALSE);
      Cy += 18;
    }
  }

  // Right Top: 5-Fan Tachometer Table
  {
    INT32  FanH = (AreaH * 48) / 100;
    INT32  BotCardY = Y1 + FanH + Pad;
    INT32  BotCardH = AreaH - FanH - Pad;
    INT32  Cy = Y1 + 36;
    INT32  Tw = ColW - 24;

    DrawCard (X2, Y1, ColW, FanH, "Cooling Fans (EC Category 0x04)");
    FbDrawText (&gFb, X2 + 12, Cy, "EC  Fan Channel        Live RPM   Nominal   Health", COL_ACCENT, Tw, FALSE);
    Cy += 20;
    FbHLine (&gFb, X2 + 12, Cy - 2, Tw, COL_BORDER);

    for (I = 0; I < C612_EC_FAN_COUNT; I++) {
      C612_EC_FAN_SENSOR  *F = &gTel.Fans[I];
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
      AsciiSPrint (Buf, sizeof (Buf), "%02u  %-18a %-10a %-9a %a",
                   (UINT32)F->EcIndex, F->Name, LiveStr, NomStr,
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
    DrawKvRow (X2 + 12, Cy, 190, Tw, "AdvSysMgmt (B773A3E7):", gTel.AdvSysMgmtPresent ? "Installed" : "Using selected board inventory", COL_TEXT_DIM);
    Cy += 26;

    FbFillRect (&gFb, X2 + 12, Cy, Tw, BotCardH - (Cy - BotCardY) - 12, COL_PANEL_ALT);
    FbDrawRect (&gFb, X2 + 12, Cy, Tw, BotCardH - (Cy - BotCardY) - 12, COL_BORDER);
    FbDrawText (&gFb, X2 + 20, Cy + 8, "Future S3-Persistent Fan Curve Overrides (Read-Only Placeholder)", COL_WARN_TX, Tw - 16, TRUE);
    FbDrawTextWrapped (
      &gFb, X2 + 20, Cy + 28, Tw - 16, 4, 17,
      "Phase 3 strictly forbids issuing EC write commands (PwsEc +0x60/+0xC0/+0xC8/+0xE0/+0xE8 or DellEcIo Cmd 0x57). Custom fan floors and S3 resume persistence remain deferred until physical C612 thermal logs are captured.",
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
        C612_HII_FORMSET_INFO  *H  = &gTel.HiiForms[Idx];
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
            "On BIOS A34, DellHotKeyHandlerDxe intercepts F2 (scan 0x0C) and invokes AMI_POST_MANAGER_PROTOCOL (8A91B1E1-...) to enter AMITSE stock Setup.\nPhase 4 C612ModInitDxe wraps this protocol cleanly: F2 launches C612Gui.efi while Shift+F2 / F1 (or Safe Mode after 2 failed boots) hands off directly to unmodified stock Dell Setup.",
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

  if (gModal == MODAL_FLIGHT_LOG) {
    UINTN Pos = 0;
    UINTN Row = 0;
    UINTN Columns = MIN ((UINTN)((Mw - 28) / 8), sizeof (Buf) - 1);
    INT32 Y = My + 76;
    FbDrawText (&gFb, Mx + 14, My + 8, "Boot Flight Log [F7]", COL_TEXT, Mw - 28, TRUE);
    if (EFI_ERROR (mFlightStatus)) {
      AsciiSPrint (Buf, sizeof (Buf), "%a: Flight log unavailable (%r)", C612_BOARD_NAME, mFlightStatus);
      FbDrawText (&gFb, Mx + 14, My + 46, Buf, COL_WARN_TX, Mw - 28, FALSE);
      return;
    }
    AsciiSPrint (Buf, sizeof (Buf), "Board %a   Sockets %u   BootAttemptCount %u   SafeModeActive %u",
                 C612_BOARD_NAME, mFlightLog.Sockets, mFlightLog.Attempts, mFlightLog.SafeMode);
    FbDrawText (&gFb, Mx + 14, My + 40, Buf, COL_ACCENT, Mw - 28, FALSE);
    AsciiSPrint (Buf, sizeof (Buf), "Seen: %a%a%a%a%a",
                 mFlightLog.Milestones & C612_LOG_ENTRY ? "Entry  " : "",
                 mFlightLog.Milestones & C612_LOG_REBAR ? "ReBAR  " : "",
                 mFlightLog.Milestones & C612_LOG_END_DXE ? "EndOfDxe  " : "",
                 mFlightLog.Milestones & C612_LOG_AMI ? "AMI POST  " : "",
                 mFlightLog.Truncated ? "(log full)" : "");
    FbDrawText (&gFb, Mx + 14, My + 57, Buf, COL_TEXT_DIM, Mw - 28, FALSE);
    mFlightPage = MAX (1, (Mh - 112) / 16);
    while (Pos < mFlightLog.Length) {
      UINTN Start = Pos;
      UINTN Size;
      while (Pos < mFlightLog.Length && Pos - Start < Columns &&
             mFlightLog.Text[Pos] != '\r' && mFlightLog.Text[Pos] != '\n') ++Pos;
      Size = Pos - Start;
      if (Row >= mFlightTop && Row - mFlightTop < mFlightPage) {
        for (UINTN I = 0; I < Size; ++I) {
          CHAR8 Ch = mFlightLog.Text[Start + I];
          Buf[I] = Ch >= ' ' && Ch <= '~' ? Ch : '?';
        }
        Buf[Size] = '\0';
        FbDrawText (&gFb, Mx + 14, Y, Buf, COL_TEXT, Mw - 28, FALSE);
        Y += 16;
      }
      if (Pos < mFlightLog.Length && mFlightLog.Text[Pos] == '\r') ++Pos;
      if (Pos < mFlightLog.Length && mFlightLog.Text[Pos] == '\n') ++Pos;
      ++Row;
    }
    mFlightRows = Row;
    AsciiSPrint (Buf, sizeof (Buf), "Line %u/%u    Arrows / Page Up / Page Down    Esc closes",
                 (UINT32)MIN (mFlightTop + 1, Row), (UINT32)Row);
    FbDrawText (&gFb, Mx + 14, My + Mh - 25, Buf, COL_TEXT_DIM, Mw - 28, FALSE);
  } else if (gModal == MODAL_USB_PICK || gModal == MODAL_USB_RESULT) {
    FbDrawText (&gFb, Mx + 14, My + 8, "FAT32 USB Diagnostic Snapshot [F8]", COL_TEXT, Mw - 28, TRUE);
    if (gModal == MODAL_USB_PICK) {
      FbDrawText (&gFb, Mx + 14, My + 42, "Select a removable USB volume. Up/Down and Enter, or click.", COL_TEXT, Mw - 28, FALSE);
      for (UINTN I = 0; I < mUsbCount; ++I) {
        INT32 By = My + 68 + (INT32)I * 30;
        BOOLEAN Sel = (BOOLEAN)(I == (UINTN)gModalSel);
        gModalBtnRects[I] = (C612_RECT){ Mx + 14, By, Mw - 28, 26 };
        FbFillRect (&gFb, Mx + 14, By, Mw - 28, 26, Sel ? COL_ACCENT_SOFT : COL_PANEL_HEADER);
        AsciiSPrint (Buf, sizeof (Buf), "%u. %a", (UINT32)I + 1, mUsbVolumes[I].Label);
        FbDrawText (&gFb, Mx + 24, By + 5, Buf, COL_TEXT, Mw - 44, Sel);
      }
      gModalBtnCount = mUsbCount;
    } else {
      if (!EFI_ERROR (mExportStatus)) {
        AsciiSPrint (Buf, sizeof (Buf), "Saved to \\C612-LOGS\\T%u\\CAP_%04u", C612_BOARD, (UINT32)mCaptureNumber);
      } else if (mCaptureNumber != 0) {
        AsciiSPrint (Buf, sizeof (Buf), "CAP_%04u is incomplete (%r).", (UINT32)mCaptureNumber, mExportStatus);
      } else if (mExportStatus == EFI_NOT_FOUND) {
        AsciiStrCpyS (Buf, sizeof (Buf), "No writable removable FAT32 USB volume found.");
      } else {
        AsciiSPrint (Buf, sizeof (Buf), "Could not open a new USB capture (%r).", mExportStatus);
      }
      FbDrawText (&gFb, Mx + 14, My + 48, Buf, EFI_ERROR (mExportStatus) ? COL_WARN_TX : COL_VERIFIED_TX, Mw - 28, TRUE);
      if (!EFI_ERROR (mExportStatus) || mCaptureNumber) {
        FbDrawText (&gFb, Mx + 14, My + 75, "Keep the capture private. It includes raw firmware variables.", COL_TEXT_DIM, Mw - 28, FALSE);
      }
      FbDrawText (&gFb, Mx + 14, My + 103, "Esc closes   F8 exports again", COL_TEXT_DIM, Mw - 28, FALSE);
    }
  } else if (gModal == MODAL_SAVE_F10) {
    BOOLEAN Writable = C612CanWriteNvram (&gCaps, NULL);
    INT32 Y = My + 100;
    FbDrawText (&gFb, Mx + 14, My + 8, "Reboot or Exit Setup [F10]", COL_TEXT, Mw - 28, TRUE);
    FbDrawText (&gFb, Mx + 14, My + 42, Writable ?
                "The requested Setup target is used on the next boot only." :
                "WRITE-PROTECTED: Save and Setup re-entry are unavailable.",
                Writable ? COL_TEXT : COL_WARN_TX, Mw - 28, FALSE);
    AsciiSPrint (Buf, sizeof (Buf), "Pending changes: %u. %a", (UINT32)GetTotalPendingCount (),
                 Writable ? "Actions marked Save commit them before reboot." : "Cold/warm reset discards unsaved changes.");
    FbDrawText (&gFb, Mx + 14, My + 63, Buf, COL_TEXT_DIM, Mw - 28, FALSE);
    for (UINTN I = 0; I < ARRAY_SIZE (mRebootOptions); ++I) {
      BOOLEAN Sel = (BOOLEAN)(I == (UINTN)gModalSel);
      CONST CHAR8 *Label = mRebootOptions[I];
      if (!Writable) {
        if (I == 0) Label = "Cold Reset (normal boot)";
        if (I == 1 || I == 3) Label = "Warm Reset (normal boot)";
        if (I == 2) Label = "Stock Dell Setup (write-protected)";
      }
      gModalBtnRects[I] = (C612_RECT){ Mx + 14, Y, Mw - 28, 30 };
      FbFillRect (&gFb, Mx + 14, Y, Mw - 28, 30, Sel ? COL_ACCENT_SOFT : COL_PANEL_HEADER);
      FbDrawText (&gFb, Mx + 24, Y + 7, Label, !Writable && I == 2 ? COL_TEXT_DIM : COL_TEXT, Mw - 44, Sel);
      Y += 36;
    }
    gModalBtnCount = ARRAY_SIZE (mRebootOptions);
    FbDrawText (&gFb, Mx + 14, Y + 8,
                "Up/Down and Enter   F8 USB Export   Esc Cancel   C Commit   D Discard changes",
                COL_TEXT_DIM, Mw - 28, FALSE);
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
                   (UINT32)C612_WATCHDOG_FAIL_THRESHOLD,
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
    AsciiSPrint (Buf, sizeof (Buf), "DXE [Tab] %a = %d [Left/Right]   Slots [Up/Down]",
                 mLabels[mSetting], ProfileValue (&gModCfg.ActiveSettings, 0));
    FbDrawText (&gFb, Mx + 14, Cy, Buf, COL_ACCENT, Mw - 28, TRUE);
    Cy += 20;
    for (I = 0; I < C612_OC_PROFILE_COUNT; I++) {
      C612_OC_PROFILE  *P   = &gModCfg.Profiles[I];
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
        gModalBtnRects[I] = (C612_RECT){ Bx, By, Bw, 30 };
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
      " - Pressing [F2] during POST launches C612Gui.efi.\n"
      " - Pressing [Shift+F2] or [F1] bypasses the custom hook and enters unmodified stock Dell AMITSE Setup via AMI_POST_MANAGER_PROTOCOL (8A91B1E1-...).\n"
      " - Triggering 2 consecutive failed boots activates Safe Mode, which automatically bypasses all OC writes AND the custom F2 hook so stock Dell Setup is always reachable.\n\n"
      "Press [ESC] or [Enter] to return to C612Gui.",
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
RenderFrame (
  VOID
  )
{
  INT32  TopY;
  INT32  BotY = (INT32)gFb.Height - 28;

  FbClear (&gFb, COL_BG);
  TopY = DrawChromeAndGetContentTop ();

  switch (gActiveTab) {
    case TAB_DASHBOARD:
      RenderDashboard (TopY, BotY);
      break;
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

  if (gModal != MODAL_NONE) {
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
BOOLEAN
DoCommitAction (
  VOID
  )
{
  CONST CHAR8  *Reason = NULL;
  EFI_STATUS   S1;
  EFI_STATUS   S2 = EFI_SUCCESS;

  if (gModCfgDirty && EFI_ERROR (C612ModConfigValidateProfile (&gModCfg.ActiveSettings, &gCaps, &Reason))) {
    SetToast (COL_MISMATCH_TX, "Invalid DXE profile: %a", Reason);
    return FALSE;
  }
  S1 = C612StoreCommit (&gSession, &gCaps, &Reason);
  if (EFI_ERROR (S1)) {
    SetToast (COL_MISMATCH_TX, "Commit BLOCKED (%r): %a", S1, Reason ? Reason : "Write protected");
    LogEvent ("COMMIT status=%r reason=%a\r\n", S1, Reason ? Reason : "blocked");
    return FALSE;
  }

  if (gModCfgDirty) {
    if (!IsLockedV3 ()) {
      gModCfg.ActiveSettings.TbuV3Enabled = 0U;
    }
    S2 = C612ModConfigSave (&gModCfg, &gCaps, &Reason);
    if (EFI_ERROR (S2)) {
      SetToast (COL_MISMATCH_TX, "ModConfig Save BLOCKED (%r): %a", S2, Reason ? Reason : "Error");
      LogEvent ("COMMIT_MODCFG status=%r\r\n", S2);
      return FALSE;
    }
#if C612_OVMF_MOCK_BUILD == 1
    DumpMockModConfig (&gModCfg);
#endif
    LogEvent ("COMMIT_MODCFG status=EFI_SUCCESS tbu=%u crc=0x%08X\r\n",
              (UINT32)gModCfg.ActiveSettings.TbuV3Enabled, gModCfg.Crc32);
    CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));
    gModCfgDirty = FALSE;
  }

  // Reload fresh snapshots from NVRAM so committed == original matches verified pflash!
  if (!EFI_ERROR (C612StoreLoad (&gSession))) {
    gStoresLiveLoaded = TRUE;
  }
  SetToast (COL_VERIFIED_TX, "Firmware variables committed and verified.");
  LogEvent ("COMMIT status=EFI_SUCCESS verified=1\r\n");
  gModal       = MODAL_NONE;
  gNeedsRedraw = TRUE;
  return TRUE;
}

STATIC
VOID
DoDiscardAction (
  VOID
  )
{
  (VOID)C612StoreRollback (&gSession, &gCaps, FALSE);
  CopyMem (&gModCfg, &gModCfgOrig, sizeof (gModCfg));
  gModCfgDirty = FALSE;
  SetToast (COL_TEXT, "All staged changes discarded.");
  LogEvent ("DISCARD ok\r\n");
  gModal       = MODAL_NONE;
  gNeedsRedraw = TRUE;
}

STATIC VOID ExportSelected (VOID)
{
  mExportStatus = C612ExportUsb (&mUsbVolumes[gModalSel], &gCaps, &gTel, &mSlots,
                                 &gSession, &gModCfgOrig, &gModCfg, &mCaptureNumber);
  gModal = MODAL_USB_RESULT;
  gNeedsRedraw = TRUE;
  LogEvent ("USB snapshot status=%r capture=%u\r\n", mExportStatus, (UINT32)mCaptureNumber);
}

STATIC VOID OpenUsbExport (VOID)
{
  mUsbCount = C612FindUsbVolumes (mUsbVolumes, ARRAY_SIZE (mUsbVolumes));
  mCaptureNumber = 0;
  mExportStatus = EFI_NOT_FOUND;
  gModalSel = 0;
  gNeedsRedraw = TRUE;
  gModal = mUsbCount > 1 ? MODAL_USB_PICK : MODAL_USB_RESULT;
  if (mUsbCount == 1) ExportSelected ();
  if (mUsbCount == 0) LogEvent ("USB snapshot no writable removable FAT32 volume\r\n");
}

STATIC VOID RebootAction (UINTN Action)
{
  EFI_STATUS Status;
  C612_BOOT_TARGET Target;
  BOOLEAN Writable = C612CanWriteNvram (&gCaps, NULL);

  if (Action == 4) {
    DoDiscardAction ();
    gRunning = FALSE;
    return;
  }
  if (!Writable && Action == 2) {
    SetToast (COL_WARN_TX, "Stock Setup re-entry is write-protected.");
    return;
  }
  if (Writable) {
    if (Action != 2 && GetTotalPendingCount () != 0 && !DoCommitAction ()) return;
    Target = Action < 2 ? C612BootCustomGui : (Action == 2 ? C612BootStockSetup : C612BootNormal);
    Status = C612WriteNextBoot (Target, &gCaps);
    if (EFI_ERROR (Status)) {
      SetToast (COL_WARN_TX, "Reboot cancelled: NextBoot write failed (%r)", Status);
      LogEvent ("NEXT_BOOT write target=%u status=%r\r\n", Target, Status);
      gModal = MODAL_NONE;
      gNeedsRedraw = TRUE;
      return;
    }
  }
  LogEvent ("RESET type=%a write_protected=%u action=%u\r\n", Action == 0 ? "cold" : "warm",
            !Writable, (UINT32)Action);
  gRT->ResetSystem (Action == 0 ? EfiResetCold : EfiResetWarm, EFI_SUCCESS, 0, NULL);
  SetToast (COL_WARN_TX, "Firmware returned from ResetSystem.");
  gModal = MODAL_NONE;
  gNeedsRedraw = TRUE;
}

STATIC VOID MoveAction (UINTN Count, BOOLEAN Previous)
{
  gModalSel = (gModalSel + (INT32)(Previous ? Count - 1 : 1)) % (INT32)Count;
  gNeedsRedraw = TRUE;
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

  if (Scan == SCAN_F8 && (gModal == MODAL_SAVE_F10 || gModal == MODAL_USB_RESULT ||
                          gModal == MODAL_FLIGHT_LOG)) {
    OpenUsbExport ();
    return;
  }
  if (gModal == MODAL_FLIGHT_LOG) {
    UINTN MaxTop = mFlightRows > mFlightPage ? mFlightRows - mFlightPage : 0;
    if (Scan == SCAN_DOWN) mFlightTop = MIN (MaxTop, mFlightTop + 1);
    if (Scan == SCAN_UP && mFlightTop != 0) --mFlightTop;
    if (Scan == SCAN_PAGE_DOWN) mFlightTop = MIN (MaxTop, mFlightTop + mFlightPage);
    if (Scan == SCAN_PAGE_UP) mFlightTop = mFlightTop > mFlightPage ? mFlightTop - mFlightPage : 0;
    gNeedsRedraw = TRUE;
    return;
  }
  if (gModal == MODAL_USB_PICK) {
    if (Scan == SCAN_UP || Scan == SCAN_DOWN || Ch == CHAR_TAB) MoveAction (mUsbCount, Scan == SCAN_UP);
    if (Ch == CHAR_CARRIAGE_RETURN) ExportSelected ();
    return;
  }
  if (gModal == MODAL_USB_RESULT) {
    if (Ch == CHAR_CARRIAGE_RETURN) {
      gModal = MODAL_NONE;
      gNeedsRedraw = TRUE;
    }
    return;
  }
  if (gModal == MODAL_SAVE_F10) {
    if (Scan == SCAN_LEFT || Scan == SCAN_RIGHT || Scan == SCAN_UP || Scan == SCAN_DOWN || Ch == CHAR_TAB) {
      MoveAction (ARRAY_SIZE (mRebootOptions), Scan == SCAN_UP || Scan == SCAN_LEFT);
    } else if (Ch == L'c' || Ch == L'C') {
      (VOID)DoCommitAction ();
    } else if (Ch == L'd' || Ch == L'D') {
      DoDiscardAction ();
    } else if (Ch == L'x' || Ch == L'X') {
      RebootAction (4);
    } else if (Ch == CHAR_CARRIAGE_RETURN) {
      RebootAction ((UINTN)gModalSel);
    }
    return;
  }

  if (gModal == MODAL_OC_F9) {
    if (Ch == CHAR_TAB) {
      mSetting = (mSetting + 1) % ARRAY_SIZE (mLabels);
      gNeedsRedraw = TRUE;
    } else if (Scan == SCAN_LEFT || Scan == SCAN_RIGHT) {
      C612_OC_PROFILE Trial = gModCfg.ActiveSettings;
      BOOLEAN Shift = (BOOLEAN)((Kd->KeyState.KeyShiftState & EFI_SHIFT_STATE_VALID) != 0 &&
        (Kd->KeyState.KeyShiftState & (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED)) != 0);
      INT32 Step = (Shift && (mSetting < 2 || (mSetting > 3 && mSetting < 10))) ? 10 : 1;
      INT32 Value;
      if (mSetting == 10 && !IsLockedV3 ()) {
        gModCfg.ActiveSettings.TbuV3Enabled = 0U;
        SetToast (COL_WARN_TX, "TBU v3 is only supported on locked Haswell-EP v3 (0x306F2)");
        LogEvent ("DXE_BLOCKED edit=10 reason=unsupported_arch tbu=0\r\n");
        gNeedsRedraw = TRUE;
        return;
      }
      Value = ProfileValue (&Trial, Scan == SCAN_LEFT ? -Step : Step);
      if (!EFI_ERROR (C612ModConfigValidateProfile (&Trial, &gCaps, &Reason))) {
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
      gProfileSlotSel = (gProfileSlotSel + (INT32)C612_OC_PROFILE_COUNT - 1) % (INT32)C612_OC_PROFILE_COUNT;
      gNeedsRedraw    = TRUE;
    } else if (Scan == SCAN_DOWN) {
      gProfileSlotSel = (gProfileSlotSel + 1) % (INT32)C612_OC_PROFILE_COUNT;
      gNeedsRedraw    = TRUE;
    } else if (Ch == L'l' || Ch == L'L') {
      Status = C612ModConfigLoadProfile (&gModCfg, (UINT8)gProfileSlotSel, &gCaps, &Reason);
      if (EFI_ERROR (Status)) {
        SetToast (COL_MISMATCH_TX, "Load Slot %d rejected: %a", gProfileSlotSel + 1, Reason ? Reason : "Invalid");
        LogEvent ("PROFILE_LOAD slot=%d status=%r\r\n", gProfileSlotSel, Status);
      } else {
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
      Status = C612ModConfigSaveProfile (&gModCfg, (UINT8)gProfileSlotSel, &gModCfg.ActiveSettings, &gCaps, &Reason);
      if (EFI_ERROR (Status)) {
        SetToast (COL_MISMATCH_TX, "Save Slot %d rejected: %a", gProfileSlotSel + 1, Reason ? Reason : "Invalid");
      } else {
        Status = C612ModConfigSave (&gModCfg, &gCaps, &Reason);
        if (EFI_ERROR (Status)) {
          SetToast (COL_WARN_TX, "Slot updated in RAM; NVRAM blocked: %a", Reason ? Reason : "Write protected");
        } else {
#if C612_OVMF_MOCK_BUILD == 1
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
      C612ModConfigResetToSafe (&gModCfg);
      gModCfgDirty = TRUE;
      SetToast (COL_TEXT, "Active settings reset to Stock Safe.");
      LogEvent ("PROFILE_RESET_SAFE ok\r\n");
      gNeedsRedraw = TRUE;
    } else if (Ch == L'w' || Ch == L'W') {
      Status = C612WatchdogClearSafeMode (&gModCfg, &gCaps);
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

  if (gModal != MODAL_NONE) {
    HandleModalKey (Kd);
    return;
  }

  // Global hotkeys
  if (Scan == SCAN_F7) {
    mFlightTop = 0;
    mFlightStatus = C612ReadBootLog (&mFlightLog);
    gModal = MODAL_FLIGHT_LOG;
    gNeedsRedraw = TRUE;
    LogEvent ("F7 flight viewer status=%r\r\n", mFlightStatus);
    return;
  }
  if (Scan == SCAN_F8) {
    OpenUsbExport ();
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
    gModal       = MODAL_OC_F9;
    gNeedsRedraw = TRUE;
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

  // Direct tab shortcuts 1..6
  if (Ch >= L'1' && Ch <= L'6') {
    SwitchTab ((C612_TAB_ID)(Ch - L'1'));
    return;
  }

  // Tab switching via Left / Right / Tab
  if (Scan == SCAN_RIGHT || (Ch == CHAR_TAB && !Shift)) {
    SwitchTab ((C612_TAB_ID)((gActiveTab + 1) % TAB_COUNT));
    return;
  }
  if (Scan == SCAN_LEFT || (Ch == CHAR_TAB && Shift)) {
    SwitchTab ((C612_TAB_ID)((gActiveTab + TAB_COUNT - 1) % TAB_COUNT));
    return;
  }

  // List navigation & editing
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

  if (gActiveTab == TAB_OC_POWER || gActiveTab == TAB_MEMORY || gActiveTab == TAB_PCIE) {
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
      EditSelectedItem (+1);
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

  if (gModal != MODAL_NONE) {
    for (I = 0; I < gModalBtnCount; I++) {
      if (RectContains (gModalBtnRects[I], X, Y)) {
        EFI_KEY_DATA  Fake;
        ZeroMem (&Fake, sizeof (Fake));
        if (gModal == MODAL_SAVE_F10) {
          RebootAction (I);
          return;
        }
        if (gModal == MODAL_USB_PICK) {
          gModalSel = (INT32)I;
          ExportSelected ();
          return;
        }
        if (gModal == MODAL_OC_F9) {
          Fake.Key.UnicodeChar = (I == 0) ? L'L' : ((I == 1) ? L'S' : ((I == 2) ? L'R' : L'W'));
        }
        HandleModalKey (&Fake);
        return;
      }
    }
    return;
  }

  for (I = 0; I < TAB_COUNT; I++) {
    if (RectContains (gTabRects[I], X, Y)) {
      SwitchTab ((C612_TAB_ID)I);
      return;
    }
  }

  if ((gActiveTab == TAB_OC_POWER || gActiveTab == TAB_MEMORY || gActiveTab == TAB_PCIE) &&
      RectContains (gListAreaRect, X, Y))
  {
    INT32  ClickedRow = gScrollTop + ((Y - gListAreaRect.Y) / gListRowHeight);
    if (ClickedRow >= 0 && ClickedRow < (INT32)gTabItemCount) {
      if (ClickedRow == gSelIdx) {
        EditSelectedItem (+1);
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
  if (gCaps.IsQemuTcgTestVm) {
#if C612_OVMF_MOCK_BUILD
    OpenEventLog (ImageHandle);
#else
    (VOID)gBS->LocateProtocol (&gEfiSerialIoProtocolGuid, NULL, (VOID **)&mTestSerial);
#endif
  }
  ScanSlots (&mSlots, &gCaps);
  for (UINTN I = 0; !mSlots.Fixture && I < mSlots.Count; I++) {
    PCI_NODE *N = &mSlots.Nodes[I];
    for (UINTN J = 0; J < gTel.PciCount; J++) {
      C612_PCI_DEV_INFO *D = &gTel.PciDevs[J];
      if (!D->Segment && D->Bus == N->Bus && D->Dev == N->Dev && D->Fn == N->Fn) {
        N->Rebar = D->HasReBar;
        N->Sriov = D->HasSriov;
      }
    }
  }

  // Seed mock NVRAM only in OVMF mock builds (never touches real hardware).
  TelemetrySeedMockNvramIfNeeded (&gCaps);

  // Load IntelSetup & Setup VarStores.
  Status = C612StoreLoad (&gSession);
  if (!EFI_ERROR (Status)) {
    gStoresLiveLoaded = TRUE;
  } else {
    // Non-A34 firmware (e.g., production real build booted in stock OVMF):
    // initialize safe read-only in-memory display buffers; writes remain hard-blocked.
    ZeroMem (&gSession, sizeof (gSession));
    gSession.Stores[C612_STORE_INTEL_SETUP].Original     = gSession.IntelOriginal;
    gSession.Stores[C612_STORE_INTEL_SETUP].Staged       = gSession.IntelStaged;
    gSession.Stores[C612_STORE_INTEL_SETUP].ExpectedSize = C612_INTEL_SETUP_SIZE;
    gSession.Stores[C612_STORE_INTEL_SETUP].Loaded       = TRUE;
    gSession.Stores[C612_STORE_SETUP].Original           = gSession.SetupOriginal;
    gSession.Stores[C612_STORE_SETUP].Staged             = gSession.SetupStaged;
    gSession.Stores[C612_STORE_SETUP].ExpectedSize       = C612_SETUP_SIZE;
    gSession.Stores[C612_STORE_SETUP].Loaded             = TRUE;
    gStoresLiveLoaded                                     = FALSE;
    SetToast (COL_WARN_TX, "Read-Only Preview: A34 IntelSetup/Setup absent on this firmware.");
  }

#if C612_ALLOW_REAL_NVRAM_WRITE
  gCaps.LiveHardwareValidated = (BOOLEAN)(gStoresLiveLoaded && NativeSnapshotValid (&gCaps, &gSession));
#endif
  // Load C612ModConfig (profiles + watchdog).
  if (EFI_ERROR (C612ModConfigLoad (&gModCfg, &ModRecovered))) {
    gCaps.LiveHardwareValidated = FALSE;
  }
  if (!IsLockedV3 ()) {
    gModCfg.ActiveSettings.TbuV3Enabled = 0U;
  }

#if C612_OVMF_MOCK_BUILD == 1
  if (IsLockedV3 () && CheckAndConsumeMockEspFlag (ImageHandle, L"REV0.TXT")) {
    gTel.MicrocodeRevValid = TRUE;
    gTel.MicrocodeRev      = 0U;
  }
  // Optional OVMF automated test trigger: simulate 2 consecutive failed boots -> 3rd boot Safe Mode.
  if (CheckAndConsumeMockEspFlag (ImageHandle, L"SIMFAIL.TXT")) {
    BOOLEAN  Apply1 = FALSE, Apply2 = FALSE, Apply3 = FALSE;
    (VOID)C612WatchdogBeginBoot (&gModCfg, &gCaps, &Apply1);
    (VOID)C612WatchdogBeginBoot (&gModCfg, &gCaps, &Apply2);
    (VOID)C612WatchdogBeginBoot (&gModCfg, &gCaps, &Apply3);
    LogEvent ("WATCHDOG_SIM apply1=%u apply2=%u apply3=%u safemode=%u attempts=%u\r\n",
              (UINT32)Apply1, (UINT32)Apply2, (UINT32)Apply3,
              (UINT32)gModCfg.Watchdog.SafeModeActive,
              (UINT32)gModCfg.Watchdog.BootAttemptCount);
  }
#endif

  CopyMem (&gModCfgOrig, &gModCfg, sizeof (gModCfg));

  LogEvent (
    "START C612GUI gop=%ux%u arch=%a mock=%u canWrite=%u storesLive=%u safemode=%u hii=%u pci=%u ucode=0x%X tbu=%u tbuState=%a cstateWarn=%u\r\n",
    gFb.Width,
    gFb.Height,
    C612ArchetypeToString (C612ClassifyCpu (&gCaps)),
    (UINT32)C612_OVMF_MOCK_BUILD,
    (UINT32)C612CanWriteNvram (&gCaps, NULL),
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
  {
    UINTN Internal = 0;
    CONST CHAR8 *Peer = C612_BOARD == 7810 ? "Dell Precision Tower 5810" : "Dell Precision Tower 7810";
    for (UINTN I = 0; I < mSlots.Count; ++I) {
      if (mSlots.Nodes[I].Iio1 && !mSlots.Nodes[I].Slot) ++Internal;
    }
    LogEvent ("BOARD %a native=%u peer=%u packages=%u external=%u internal=%u tbu_available=%u\r\n",
              C612_BOARD_NAME, gCaps.IsNativeDellC612A34,
              C612MatchBoard (C612_BOARD_VENDOR, Peer, "A34", &gC612SetupVarStoreGuid, C612_SETUP_SIZE, C612_INTEL_SETUP_SIZE),
              (UINT32)gCaps.PackageCount, C612_SLOT_COUNT, (UINT32)Internal, C612_BOARD_WITH_TBU);
    for (UINTN I = 0; I < C612_EC_TEMP_COUNT; ++I) {
      LogEvent ("EC TEMP row=%u channel=%u valid=%u\r\n", (UINT32)I, gTel.Temps[I].EcIndex, gTel.Temps[I].Valid);
    }
    for (UINTN I = 0; I < C612_EC_FAN_COUNT; ++I) {
      LogEvent ("EC FAN row=%u channel=%u valid=%u\r\n", (UINT32)I, gTel.Fans[I].EcIndex, gTel.Fans[I].Valid);
    }
  }
  LogEvent ("TOPOLOGY checks=%u q35=%u nvme=%u\r\n",
            mSlots.FixtureChecks, mSlots.Q35Walk, gModCfg.Edk2NvmeEnable);
  // Initial render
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
    if ((TickCounter % 75U) == 0U && gModal == MODAL_NONE &&
        (gActiveTab == TAB_DASHBOARD || gActiveTab == TAB_HW_FANS))
    {
      TelemetryRefreshLive (&gCaps, &gTel);
      gNeedsRedraw = TRUE;
    }
  }

  LogEvent ("END C612GUI status=OK\r\n");
  CloseEventLog ();
  TelemetryShutdown ();
  FbFree (&gFb);
  return EFI_SUCCESS;
}
