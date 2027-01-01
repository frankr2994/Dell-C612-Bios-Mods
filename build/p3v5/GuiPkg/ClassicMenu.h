// Classic setup pages share the existing A34 session and edit policy.
#include "ClassicDraw.h"

STATIC CONST INT32 mHomeY[] = {195, 217, 283, 327, 371, 415, 437};

STATIC VOID
ClassicHome (VOID)
{
  CHAR8 A[48], B[48];
  UINT32 Ratio = 0;
  UINT32 Speed = gTel.DimmCount ? gTel.Dimms[0].SpeedMHz : 0;
  BOOLEAN Found = !EFI_ERROR (T5810StoreGetField (&gSession, T5810_FID_CPU_CORE_RATIO, &Ratio));
  // Only show the nominal 100 MHz reference in the simulated CPU fixture.
  ClassicRow (151, "CPU Base Clock", "Auto", NULL, FALSE, TRUE, FALSE);
  ClassicRow (173, "Host/PCIe Clock Frequency", gTel.TelemetryIsMock ? "100.00MHz" : "Auto", NULL, FALSE, TRUE, FALSE);
  ClassicRow (195, "Advanced Frequency Settings", NULL, NULL, mHomeIndex == 0, FALSE, TRUE);
  ClassicRow (217, "Advanced Voltage Settings", NULL, NULL, mHomeIndex == 1, FALSE, TRUE);
  if (gTel.UncoreMaxRatio) {
    AsciiSPrint (A, sizeof (A), "%u", gTel.UncoreMaxRatio);
    ClassicRow (239, "Uncore Ratio", A, NULL, FALSE, TRUE, FALSE);
  }
  if (Found && Ratio) AsciiSPrint (A, sizeof (A), "%u", Ratio);
  else AsciiStrCpyS (A, sizeof (A), "Auto");
  AsciiSPrint (B, sizeof (B), "%u", gTel.MaxNonTurboRatio);
  if (IsUnlockedCpu ()) {
    CHAR8  Tag[24];
    AsciiSPrint (Tag, sizeof (Tag), "%u-Core Unlocked", (UINT32)BenchCoreCount ());
    ClassicRow (283, "Active-Core Turbo Ratios  [B]", BenchPending () ? "Staged" : "Inspect",
                Tag, mHomeIndex == 2, FALSE, TRUE);
  } else {
    ClassicRow (283, "CPU Clock Ratio", A, gTel.MaxNonTurboRatio ? B : NULL, mHomeIndex == 2, FALSE, FALSE);
  }
  if (gTel.TelemetryIsMock && gTel.CurCoreRatio) {
    AsciiSPrint (A, sizeof (A), "%u.%u0GHz", gTel.CurCoreRatio / 10, gTel.CurCoreRatio % 10);
    AsciiSPrint (B, sizeof (B), "%u.%u0GHz", gTel.MaxNonTurboRatio / 10, gTel.MaxNonTurboRatio % 10);
    ClassicRow (305, "CPU Frequency", A, B, FALSE, TRUE, FALSE);
  } else {
    AsciiSPrint (A, sizeof (A), "%ux", gTel.CurCoreRatio);
    ClassicRow (305, "Current CPU Ratio", gTel.CurCoreRatio ? A : "Unavailable", NULL, FALSE, TRUE, FALSE);
  }
  ClassicRow (327, "Advanced CPU Core Settings", NULL, NULL, mHomeIndex == 3, FALSE, TRUE);
  ClassicRow (371, "Advanced Memory Settings", NULL, NULL, mHomeIndex == 4, FALSE, TRUE);
  AsciiSPrint (A, sizeof (A), "%uMHz", Speed);
  ClassicRow (393, "Memory Frequency", Speed ? A : "Unavailable", NULL, FALSE, TRUE, FALSE);
  ClassicRow (415, "Advanced Power Settings", NULL, NULL, mHomeIndex == 5, FALSE, TRUE);
  ClassicRow (437, "PC Health Status", NULL, NULL, mHomeIndex == 6, FALSE, TRUE);
}

STATIC VOID
OpenHomeItem (VOID)
{
  STATIC CONST T5810_TAB_ID Tabs[] = {
    TAB_OC_POWER, TAB_OC_POWER, TAB_OC_POWER, TAB_OC_POWER, TAB_MEMORY, TAB_POWER, TAB_HW_FANS
  };
  T5810_FIELD_ID Start = mHomeIndex == 1 ? T5810_FID_CORE_VOLT_MODE :
                         mHomeIndex == 2 ? T5810_FID_CPU_CORE_RATIO :
                         mHomeIndex == 3 && !IsLockedV3 () ? T5810_FID_TURBO_MODE : T5810_FID_NONE;
  if (mHomeIndex == 1 && IsUnlockedCpu ()) {
    mSetting = 8;
    gModal = MODAL_OC_F9;
    gNeedsRedraw = TRUE;
    return;
  }
  if (mHomeIndex == 2 && IsUnlockedCpu ()) {
    OpenBench ();
    return;
  }
  SwitchTab (Tabs[mHomeIndex]);
  mHome = FALSE;
  mReturnHome = TRUE;
  if (Start != T5810_FID_NONE) {
    for (UINTN I = 0; I < gTabItemCount; I++) {
      if (gTabItems[I].Kind == ITEM_KIND_NVRAM && gTabItems[I].FieldId == Start) {
        gSelIdx = (INT32)I;
        gScrollTop = MAX (0, gSelIdx-2);
        return;
      }
    }
    SetToast (COL_WARN_TX, "This processor does not expose the selected control.");
  }
}

STATIC VOID
ClassicSettings (VOID)
{
  INT32 Top = gActiveTab == TAB_FIRMWARE ? 261 : 151;
  INT32 Rows = gActiveTab == TAB_FIRMWARE ? 6 : 23;
  gListRowHeight = 22;
  if (gSelIdx < gScrollTop) gScrollTop = gSelIdx;
  if (gSelIdx >= gScrollTop + Rows) gScrollTop = gSelIdx - Rows + 1;
  gScrollTop = MIN (gScrollTop, MAX (0, (INT32)gTabItemCount - Rows));
  gListAreaRect = (T5810_RECT){56,Top,876,Rows*22};
  for (INT32 R = 0; R < Rows && R + gScrollTop < (INT32)gTabItemCount; R++) {
    INT32 Idx = R + gScrollTop;
    T5810_LIST_ITEM *Item = &gTabItems[Idx];
    CONST CHAR8 *Name;
    CONST CHAR8 *Value;
    CHAR8 B[64], Extra[48];
    BOOLEAN Dim = FALSE;
    Extra[0] = 0;
    if (Item->Kind == ITEM_KIND_REBAR_ENABLE || Item->Kind == ITEM_KIND_REBAR_SIZE) {
      BOOLEAN Enable = Item->Kind == ITEM_KIND_REBAR_ENABLE;
      Name = Enable ? "Re-Size BAR Support" : "Re-Size BAR Size Limit";
      Value = Enable ? (gModCfg.ActiveSettings.ReBarEnabled ? "Enabled" : "Disabled") :
              ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode);
      Dim = !gCaps.ReBarDeviceDetected;
    } else if (Item->Kind == ITEM_KIND_NVME) {
      Name = "EDK2 NVMe Driver (UEFI Only)";
      Value = gModCfg.Edk2NvmeEnable ? "Enabled" : "Disabled";
    } else if (Item->Kind == ITEM_KIND_TBU_V3) {
      Name = "Turbo Boost Unlock (Xeon v3)";
      Value = gModCfg.ActiveSettings.TbuV3Enabled ? "Enabled" : "Disabled";
      Dim = !IsLockedV3 ();
    } else {
      CONST T5810_FIELD_DESC *D = T5810GetFieldDesc (Item->FieldId);
      T5810_FIELD_EVAL Eval;
      ZeroMem (&Eval, sizeof (Eval));
      (VOID)T5810EvaluateField (&gSession, &gCaps, D->Id, &Eval);
      Name = FieldLabel (D);
      Dim = (BOOLEAN)(!Eval.Editable || Eval.UiGrayed || FieldRequirement (D->Id) != NULL);
      FormatFieldValue (D, Eval.StagedValue, B, sizeof (B));
      Value = B;
      if (D->Id == T5810_FID_OC_LOCK) {
        Name = "Overclocking Lock";
        Value = Eval.StagedValue == 0 ? "Enabled" : "Disabled";
      }
      if (D->Id >= T5810_FID_IIO_PORT1_BIFURC && D->Id <= T5810_FID_IIO_PORT3_BIFURC) {
        STATIC CONST CHAR8 *Names[] = {"PCIe Slot 1 Bifurcation", "PCIe Slot 2 Bifurcation", "PCIe Slot 4 Bifurcation"};
        UINTN Port = D->Id - T5810_FID_IIO_PORT1_BIFURC;
        UINTN Slot = Port == 2 ? 4 : Port+1;
        Name = Names[Port];
        PHYSICAL_SLOT *S = &mSlots.Slots[Slot-1];
        Extra[0] = 0;
        for (UINTN F = 0; F < 4; F++) {
          if ((S->Functions & (1U << F)) && S->Width[F]) {
            CHAR8 Link[12];
            AsciiSPrint (Link, sizeof (Link), "%ax%u/G%u", Extra[0] ? " " : "", (UINT32)S->Width[F], (UINT32)S->Gen[F]);
            AsciiStrCatS (Extra, sizeof (Extra), Link);
          }
        }
        if (!Extra[0]) AsciiSPrint (Extra, sizeof (Extra), "%a", SlotState (&mSlots, Slot));
      } else if (Eval.StagedValue != Eval.CommittedValue && AsciiStrLen (Value) < 11 && D->Id != T5810_FID_OC_LOCK) {
        FormatFieldValue (D, Eval.CommittedValue, Extra, sizeof (Extra));
      }
    }
    ClassicRow (Top+R*22, Name, Value, Extra, gSelIdx == Idx, Dim, FALSE);
  }
  if (gTabItemCount > (UINTN)Rows) {
    INT32 Thumb = 506*Rows/(INT32)gTabItemCount;
    FbFillRect (&gFb, 944, 151 + 506*gScrollTop/(INT32)gTabItemCount, 5, Thumb, 0x663431);
  }
}

STATIC VOID
ClassicSystem (VOID)
{
  CHAR8 B[80];
  ClassicRow (151, "System Model", gTel.ProductName, NULL, FALSE, FALSE, FALSE);
  ClassicRow (173, "BIOS Version", gTel.BiosVersion, NULL, FALSE, FALSE, FALSE);
  ClassicRow (195, "Processor", gTel.CpuBrand, NULL, FALSE, FALSE, FALSE);
  AsciiSPrint (B, sizeof (B), "%u", gCaps.PackageCores);
  ClassicRow (217, "Processor Cores", B, NULL, FALSE, FALSE, FALSE);
  AsciiSPrint (B, sizeof (B), "%u MB", gTel.TotalMemMiB);
  ClassicRow (261, "Total Memory", B, NULL, FALSE, FALSE, FALSE);
  for (UINTN I = 0; I < gTel.DimmCount && I < 8; I++) {
    T5810_DIMM_INFO *D = &gTel.Dimms[I];
    AsciiSPrint (B, sizeof (B), "%u MB     %uMHz", D->SizeMiB, (UINT32)D->SpeedMHz);
    ClassicRow (283+(INT32)I*22, D->Locator, B, NULL, FALSE, TRUE, FALSE);
  }
  ClassicRow (481, "PC Health Status", "F6", NULL, FALSE, FALSE, TRUE);
  ClassicRow (503, "System Diagnostics", "F2", NULL, FALSE, FALSE, TRUE);
}

STATIC VOID
ClassicFirmware (VOID)
{
  CHAR8 B[80];
  UINT8 Secure = 0;
  EFI_GUID Global = EFI_GLOBAL_VARIABLE;
  UINTN Size = 1;
  EFI_STATUS Status = gRT->GetVariable (L"SecureBoot", &Global, NULL, &Size, &Secure);
  ClassicRow (151, "BIOS Version", gTel.BiosVersion, NULL, FALSE, FALSE, FALSE);
  AsciiSPrint (B, sizeof (B), "0x%08X", gTel.MicrocodeRev);
  ClassicRow (173, "CPU Microcode Revision", gTel.MicrocodeRevValid ? B : "Unavailable", NULL, FALSE, TRUE, FALSE);
  ClassicRow (217, "Secure Boot", EFI_ERROR (Status) || Size != 1 || Secure > 1 ? "Unavailable" :
              (Secure ? "Enabled" : "Disabled"), NULL, FALSE, TRUE, FALSE);
  ClassicSettings ();
  ClassicRow (415, "Firmware Versions and PCIe Resources", "F2", NULL, FALSE, FALSE, TRUE);
  ClassicRow (437, "Setup Form Browser", "6", NULL, FALSE, FALSE, TRUE);
  ClassicRow (459, "Boot Priorities and One-Time Boot", "F11", NULL, FALSE, FALSE, TRUE);
}

STATIC VOID
ClassicFans (VOID)
{
  CHAR8 B[64];
  ClassicRow (502, "System Fan Control", "Enter", NULL, TRUE, FALSE, TRUE);
  for (INT32 I = 0; I < T5810_EC_TEMP_COUNT; I++) {
    T5810_EC_TEMP_SENSOR *S = &gTel.Temps[I];
    AsciiSPrint (B, sizeof (B), "%d.%d C", S->TempDeciC / 10, ABS (S->TempDeciC % 10));
    ClassicRow (151+22*I, S->Name, S->Valid ? B : "N/A", NULL, FALSE, !S->Valid, FALSE);
  }
  for (INT32 I = 0; I < T5810_EC_FAN_COUNT; I++) {
    T5810_EC_FAN_SENSOR *F = &gTel.Fans[I];
    AsciiSPrint (B, sizeof (B), "%u RPM", (UINT32)F->LiveRpm);
    ClassicRow (371+22*I, F->Name, F->Valid ? B : "N/A", NULL, FALSE, !F->Valid, FALSE);
  }
}

STATIC VOID
ClassicPage (VOID)
{
  ClassicFrame (gModal == MODAL_SAVE_F10 ? 6 : NavIndex ());
  ZeroMem (&gListAreaRect, sizeof (gListAreaRect));
  if (mHome) ClassicHome ();
  else if (gActiveTab == TAB_DASHBOARD) ClassicSystem ();
  else if (gActiveTab == TAB_FIRMWARE) ClassicFirmware ();
  else if (gActiveTab == TAB_HW_FANS) ClassicFans ();
  else ClassicSettings ();
  if (gModCfg.Watchdog.SafeModeActive) {
    ClassicText (72, 657, 925, "SAFE MODE    Custom settings suspended. Press F9 to review.", 0xFF7450);
  } else if (gActiveTab == TAB_OC_POWER && IsUnlockedCpu ()) {
    ClassicText (72,657,928,"B   Active-core turbo ratios     /     F9   DXE OC, ratio, power & voltage profiles",CLASSIC_GREY);
  } else if (gActiveTab == TAB_MEMORY) {
    ClassicText (72,657,928,gCaps.PreDxeRecoveryVerified ?
      "Virtual timing preview only. No physical memory training is performed." :
      "Memory training settings remain locked pending recovery verification.",CLASSIC_GREY);
  } else if (gActiveTab == TAB_PCIE) {
    ClassicText (72,657,928,"V   Slot details and NVMe    /    Right column shows detected links or saved values.",CLASSIC_GREY);
  }
  if (gToastMsg[0] && gModal == MODAL_NONE) ClassicText (72, 678, 924, gToastMsg, gToastColor);
  ClassicText (686, 706, 934, T5810_OVMF_MOCK_BUILD ? "T5810    /    OVMF Preview" : "T5810    /    Read Only", 0x9D9090);
}
