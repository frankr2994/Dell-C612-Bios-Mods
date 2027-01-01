// Drop-downs apply exactly one selected value through the normal edit path.
STATIC T5810_RECT mPopup;
STATIC INT32 mChoiceTop, mDiffTop;
STATIC CONST CHAR8 *mCaption;
STATIC CONST T5810_FIELD_DESC *mChoiceDesc;
STATIC BOOLEAN mNumber, mOverwrite;
STATIC UINT32 mNumberValue;

STATIC BOOLEAN
OpenChoice (VOID)
{
  T5810_LIST_ITEM *Item;
  INT32 Current = 0;
  if (gSelIdx < 0 || (UINTN)gSelIdx >= gTabItemCount) return FALSE;
  Item = &gTabItems[gSelIdx];
  mChoiceDesc = NULL;
  mChoiceCount = 2;
  switch (Item->Kind) {
    case ITEM_KIND_REBAR_ENABLE:
      mCaption = "Re-Size BAR Support";
      Current = gModCfg.ActiveSettings.ReBarEnabled != 0;
      if (!Current && !gCaps.ReBarDeviceDetected) return FALSE;
      break;
    case ITEM_KIND_REBAR_SIZE:
      mCaption = "Re-Size BAR Size Limit";
      mChoiceCount = ARRAY_SIZE (mBarSizes);
      for (INT32 I = 0; I < mChoiceCount; I++) {
        if (mBarSizes[I] == gModCfg.ActiveSettings.ReBarTargetSizeCode) Current = I;
      }
      break;
    case ITEM_KIND_NVME:
      mCaption = "EDK2 NVMe Driver (UEFI Only)";
      Current = gModCfg.Edk2NvmeEnable != 0;
      break;
    case ITEM_KIND_TBU_V3:
      mCaption = "Turbo Boost Unlock (Xeon v3)";
      Current = gModCfg.ActiveSettings.TbuV3Enabled != 0;
      break;
    default: {
      T5810_FIELD_EVAL Eval;
      CONST T5810_FIELD_DESC *D = T5810GetFieldDesc (Item->FieldId);
      if (!D || FieldRequirement (D->Id)) return FALSE;
      ZeroMem (&Eval, sizeof (Eval));
      if (EFI_ERROR (T5810EvaluateField (&gSession, &gCaps, D->Id, &Eval)) || !Eval.Editable) return FALSE;
      mCaption = FieldLabel (D);
      if (!D->EnumOptions || D->EnumOptionCount < 2) {
        if (D->ScaleDen != 1 || D->ScaleNum != 1 || D->SafeMax > 65535U) return FALSE;
        mNumber = TRUE;
        mOverwrite = TRUE;
        mNumberValue = Eval.StagedValue;
        mChoiceDesc = D;
        gNeedsRedraw = TRUE;
        return TRUE;
      }
      if (D->Id == T5810_FID_OC_LOCK) {
        Current = Eval.StagedValue == 0;
        mCaption = "Overclocking Lock";
      } else {
        mChoiceDesc = D;
        mChoiceCount = (INT32)D->EnumOptionCount;
        for (INT32 I = 0; I < mChoiceCount; I++) {
          if (D->EnumOptions[I].Value == Eval.StagedValue) Current = I;
        }
      }
    }
  }
  mChoice = mInitialChoice = Current;
  mChoiceTop = 0;
  gNeedsRedraw = TRUE;
  LogEvent ("CHOICE open=%a count=%u\r\n", mCaption, (UINT32)mChoiceCount);
  return TRUE;
}

STATIC VOID
CloseChoice (BOOLEAN Apply)
{
  if (Apply && mChoice != mInitialChoice) {
    mApplyChoice = mChoice;
    EditSelectedItem (+1);
    mApplyChoice = -1;
  }
  mChoice = -1;
  gNeedsRedraw = TRUE;
}

STATIC VOID
ClassicBox (T5810_RECT R, CONST CHAR8 *Title)
{
  FbFillRect (&gFb, R.X+6, R.Y+6, R.W, R.H, 0x050303);
  FbFillRect (&gFb, R.X, R.Y, R.W, R.H, 0x090303);
  FbDrawRect (&gFb, R.X, R.Y, R.W, R.H, 0xCF231B);
  FbDrawRect (&gFb, R.X+3, R.Y+3, R.W-6, R.H-6, 0x752522);
  for (INT32 I = 0; I < 30; I++) {
    FbHLine (&gFb, R.X+4, R.Y+4+I, R.W-8, ((UINT32)(100-2*I)<<16) | 0x0404);
  }
  ClassicText (R.X+16, R.Y+9, R.X+R.W-14, Title, CLASSIC_GOLD);
}

STATIC VOID
DrawBench (VOID)
{
  CHAR8        B[112];
  CONST CHAR8  *Problem = mBenchError ? mBenchError : BenchCheck (mBenchDraft);
  INT32        Cores    = (INT32)BenchCoreCount ();
  INT32        VisRows  = 6;
  INT32        R;

  ClassicBox ((T5810_RECT){112,122,800,526}, "Unlocked CPU      /      Active-core turbo ratios");
  ClassicText (138,175,888,gTel.TelemetryIsMock ?
               "Virtual trial only. The 100 MHz reference and CPU readings are simulated." :
               "Read-only inspection. Use F9 Core max OC ratio for watchdog-protected DXE OC.", CLASSIC_WHITE);
  ClassicText (138,222,411,"Active cores",CLASSIC_GREY);
  ClassicText (414,222,555,gTel.TelemetryIsMock ? "Simulated" : "Reported",CLASSIC_GREY);
  ClassicText (562,222,693,"Request",CLASSIC_GREY);
  ClassicText (700,222,886,"At 100 MHz",CLASSIC_GREY);
  FbHLine (&gFb,134,248,750,0x81231D);

  // Row 0 = Sync all cores (always visible); rows 1..Cores scroll if Cores > VisRows.
  {
    UINT32  Color = (mBenchRow == 0) ? CLASSIC_GOLD : CLASSIC_WHITE;
    if (mBenchRow == 0) FbFillRect (&gFb,130,257,762,28,0x680603);
    AsciiSPrint (B, sizeof (B), "Sync all %d cores", Cores);
    ClassicText (138,260,409,B,Color);
    ClassicText (414,260,886,"Adjust from the 1-core ratio",Color);
  }
  if (mBenchRow > 0) {
    if (mBenchRow - 1 < mBenchScroll) mBenchScroll = mBenchRow - 1;
    if (mBenchRow - 1 >= mBenchScroll + VisRows) mBenchScroll = mBenchRow - VisRows;
  }
  if (mBenchScroll > MAX (0, Cores - VisRows)) mBenchScroll = MAX (0, Cores - VisRows);

  for (INT32 Slot = 0; Slot < VisRows && (mBenchScroll + Slot) < Cores; Slot++) {
    INT32   Y     = 292 + Slot * 32;
    UINT32  Ratio;
    UINT32  Color;

    R     = mBenchScroll + Slot + 1;
    Color = (R == mBenchRow) ? CLASSIC_GOLD : CLASSIC_WHITE;
    if (R == mBenchRow) FbFillRect (&gFb,130,Y-3,762,28,0x680603);
    AsciiSPrint (B,sizeof (B),"%d active",R);
    ClassicText (138,Y,409,B,Color);
    AsciiSPrint (B,sizeof (B),"%ux",BenchReported ((UINTN)(R - 1)));
    ClassicText (414,Y,555,gCaps.MsrTurboRatioLimitValid ? B : "--",Color);
    Ratio = mBenchDraft[R - 1];
    AsciiSPrint (B,sizeof (B),"%ux",Ratio);
    ClassicText (562,Y,693,!gStoresLiveLoaded ? "--" : (Ratio ? B : "Auto"),Color);
    if (gStoresLiveLoaded && Ratio && Ratio <= 80U) {
      AsciiSPrint (B,sizeof (B),"%u MHz",Ratio*100U);
      ClassicText (700,Y,886,B,Color);
    }
  }
  FbHLine (&gFb,134,489,750,0x81231D);
  if (gTel.TelemetryIsMock) {
    ClassicText (138,506,888,"Up / Down   Select row      Left / Right   Adjust by 1x      R   Reset to Auto",CLASSIC_WHITE);
    ClassicText (138,538,888,"Enter   Stage table      Esc   Cancel      F10 then T   Try next VM session",CLASSIC_WHITE);
  } else {
    ClassicText (138,506,888,"Esc   Close      F8   Export settings to removable USB      F9   DXE OC Profile",CLASSIC_WHITE);
  }
  ClassicText (138,581,888,Problem ? Problem : (mBenchRow ?
               "Raising a ratio lifts lower values above it. Lowering it trims higher values below." :
               "Voltage, power limits, ring and base clock stay unchanged."),
               Problem ? 0xFF955D : CLASSIC_GREY);
}

STATIC VOID
HandleNumber (UINT16 Scan, CHAR16 Ch)
{
  gNeedsRedraw = TRUE;
  if (Scan == SCAN_ESC) {
    mNumber = FALSE;
  } else if (Ch == CHAR_CARRIAGE_RETURN) {
    if (mNumberValue < mChoiceDesc->SafeMin || mNumberValue > mChoiceDesc->SafeMax) {
      SetToast (COL_WARN_TX, "Number outside permitted range.");
      return;
    }
    mNumber = FALSE;
    mExplicitNumber = (INT32)mNumberValue;
    EditSelectedItem (+1);
    mExplicitNumber = -1;
  } else if (Ch == CHAR_BACKSPACE) {
    mNumberValue /= 10;
    mOverwrite = FALSE;
  } else if (Ch >= L'0' && Ch <= L'9') {
    UINT32 V = (mOverwrite ? 0 : mNumberValue*10) + Ch - L'0';
    if (V <= 99999U) mNumberValue = V;
    mOverwrite = FALSE;
  }
}

STATIC VOID
DrawNumber (VOID)
{
  CHAR8 B[96];
  ClassicBox ((T5810_RECT){275,310,474,136}, mCaption);
  AsciiSPrint (B, sizeof (B), "%u", mNumberValue);
  FbFillRect (&gFb,291,360,442,26,0x690804);
  ClassicText (300,363,723,B,CLASSIC_GOLD);
  AsciiSPrint (B, sizeof (B), "Range %u - %u    Enter to apply    Esc to cancel",
               mChoiceDesc->SafeMin, mChoiceDesc->SafeMax);
  ClassicText (300,402,730,B,CLASSIC_WHITE);
}

STATIC VOID
ClassicProfiles (VOID)
{
  STATIC CONST CHAR8 *Buttons[] = {"[L] Load", "[S] Save", "[R] Stock Safe", "[W] Clear Safe Mode"};
  CHAR8 B[120];
  ClassicBox ((T5810_RECT){120,124,784,520}, "Blasted Bios     /     Tuning Profiles");
  AsciiSPrint (B, sizeof (B), "Boot attempts   %u / %u       Safe Mode   %a      Recovery count   %u",
               (UINT32)gModCfg.Watchdog.BootAttemptCount, (UINT32)T5810_WATCHDOG_FAIL_THRESHOLD,
               gModCfg.Watchdog.SafeModeActive ? "On" : "Off", gModCfg.Watchdog.TotalSafeModeTriggers);
  ClassicText (148,173,884,B,CLASSIC_WHITE);
  ClassicText (148,201,884,WatchdogReasonToStr (gModCfg.Watchdog.LastFailureReason),CLASSIC_GREY);
  ProfileLine (B, sizeof (B));
  ClassicText (148,244,875,B,CLASSIC_GOLD);
  ClassicText (148,267,875,((mSetting >= 4 && mSetting <= 9) || mSetting == 13) ?
               "Type mV, then Enter. 0 clears the request. Tab selects the next field." :
               "V   Core voltage     Tab   Next field     Left/Right   Edit     Up/Down   Slot",CLASSIC_GREY);
  for (INT32 I = 0; I < T5810_OC_PROFILE_COUNT; I++) {
    INT32 Y = 311+46*I;
    T5810_OC_PROFILE *P = &gModCfg.Profiles[I];
    if (gProfileSlotSel == I) FbFillRect (&gFb,141,Y-4,730,32,0x680603);
    if (P->Valid) AsciiSPrint (B, sizeof (B), "Slot %d     %a     PL1 %u W     PL2 %u W     ReBAR %a     TBU %a",
      I+1,P->Name,(UINT32)P->Pl1Watts,(UINT32)P->Pl2Watts,P->ReBarEnabled ? "On" : "Off",P->TbuV3Enabled ? "On" : "Off");
    else AsciiSPrint (B, sizeof (B), "Slot %d     Empty",I+1);
    ClassicText (152,Y,870,B,gProfileSlotSel == I ? CLASSIC_GOLD : CLASSIC_WHITE);
  }
  ClassicText (148,464,875,"F3   Export active tuning to USB       F4   Stage latest USB revision for this slot",CLASSIC_WHITE);
  ClassicText (148,493,875,"USB includes PCIe, fan and power settings. Internal slots store CPU and ReBAR.",CLASSIC_GREY);
  if (IsTbuCStateWarningActive (NULL, NULL)) ClassicText (148,526,875,"TBU requires C3 and C6 reporting disabled.",0xFF9243);
  ClassicText (148,552,875,gToastMsg,gToastColor);
  for (INT32 I = 0; I < 4; I++) {
    INT32 X = 140 + I*185;
    gModalBtnRects[I] = (T5810_RECT){X,590,182,31};
    FbDrawRect (&gFb,X,590,182,31,0x9C160C);
    ClassicText (X+8,595,X+181,Buttons[I],CLASSIC_WHITE);
  }
  gModalBtnCount = 4;
}

STATIC VOID
DrawChoice (VOID)
{
  INT32 Rows = MIN (mChoiceCount, 14);
  INT32 Height = 50 + 23*Rows;
  mPopup = (T5810_RECT){311,(768-Height)/2,402,Height};
  if (mChoice < mChoiceTop) mChoiceTop = mChoice;
  if (mChoice >= mChoiceTop+Rows) mChoiceTop = mChoice-Rows+1;
  ClassicBox (mPopup, mCaption);
  for (INT32 I = 0; I < Rows; I++) {
    INT32 K = mChoiceTop+I;
    INT32 Y = mPopup.Y+40+23*I;
    CONST CHAR8 *Value = mChoiceDesc ? mChoiceDesc->EnumOptions[K].Label :
      (gTabItems[gSelIdx].Kind == ITEM_KIND_REBAR_SIZE ?
       ReBarSizeCodeToStr (mBarSizes[K]) : (K ? "Enabled" : "Disabled"));
    if (K == mChoice) FbFillRect (&gFb, 321,Y,382,22,0x7C0803);
    ClassicText (334,Y-1,696,Value,K == mChoice ? CLASSIC_GOLD : CLASSIC_WHITE);
  }
}

STATIC VOID
DrawBootMenu (VOID)
{
  INT32 X = ((INT32)gFb.Width - 746) / 2;
  INT32 Y = ((INT32)gFb.Height - 484) / 2;
  CHAR8 B[96];
  ClassicBox ((T5810_RECT){X,Y,746,484}, "UEFI Boot Priorities");
  if (mBootIndex < mBootFirst) mBootFirst = mBootIndex;
  if (mBootIndex >= mBootFirst + 14) mBootFirst = mBootIndex - 13;
  for (UINTN I = mBootFirst; I < mBootCount && I < mBootFirst+14; I++) {
    INT32 At = Y + 60 + 25*(INT32)(I-mBootFirst);
    CONST CHAR8 *Name = "";
    for (UINTN J = 0; J < mBootCount; J++) {
      if (mBootRows[J].Number == mOrder[I]) Name = mBootRows[J].Label;
    }
    if (I == mBootIndex) FbFillRect (&gFb,X+17,At-2,712,23,0x6B0804);
    AsciiSPrint (B,sizeof (B),"%02u     Boot%04X     %a",(UINT32)I+1,(UINT32)mOrder[I],Name);
    ClassicText (X+24,At,X+598,B,I == mBootIndex ? CLASSIC_GOLD : CLASSIC_WHITE);
    if (mOrder[I] == mNext) ClassicText (X+605,At,X+727,"Next boot",CLASSIC_GOLD);
  }
  ClassicText (X+23,Y+415,X+728,T5810_OVMF_MOCK_BUILD ?
               "+/-   Move     Enter   Toggle next boot     F5   Undo order     F10   Review" :
               "Read-only boot inventory",CLASSIC_GREY);
  ClassicText (X+23,Y+448,X+728,"Esc   Back",CLASSIC_WHITE);
}

STATIC VOID
ClassicSave (VOID)
{
  STATIC CONST CHAR8 *Buttons[] = {"Save Changes", "Discard", "Exit Setup", "Cancel"};
  T5810_RECT Box = {126, 165, 772, 428};
  INT32 Count = (INT32)T5810StoreComputeDiff (&gSession, gDiffs, T5810_FID_COUNT);
  CHAR8 Buf[110];
  ClassicBox (Box, "Save & Exit");
  ClassicText (150,209,880,BenchPending () ?
    "Benchmark ratios    [T] Try one VM session only    /    Persistent save disabled" : T5810_OVMF_MOCK_BUILD ?
    "VM only    [T] Try next session    [K] Recall previous    [R] Save & Reboot" :
    (T5810CanWriteNvram (&gCaps, NULL) ?
     "[C] Save Changes    [R] Save & Reboot    [X] Exit Setup" :
     "Read-only preview. Firmware writes are disabled.    [R] Reboot"), CLASSIC_WHITE);
  mDiffTop = MAX (0, MIN (mDiffTop, Count-9));
  for (INT32 I = mDiffTop; I < MIN (Count, mDiffTop+9); I++) {
    CONST T5810_FIELD_DESC *D = T5810GetFieldDesc (gDiffs[I].FieldId);
    CHAR8 Old[48], New[48];
    INT32 Y = 244+(I-mDiffTop)*23;
    FormatFieldValue (D, gDiffs[I].OldValue, Old, sizeof (Old));
    FormatFieldValue (D, gDiffs[I].NewValue, New, sizeof (New));
    ClassicText (150,Y,529,FieldLabel (D),CLASSIC_WHITE);
    ClassicText (532,Y,680,Old,CLASSIC_GREY);
    ClassicText (689,Y,880,New,CLASSIC_GOLD);
  }
  if (Count == 0 && !gModCfgDirty && !BootChanges ()) ClassicText (150,244,880,"No changes pending",CLASSIC_GREY);
  if (BootChanges ()) {
    AsciiSPrint (Buf,sizeof (Buf),"First Boot%04X    Next %a",(UINT32)mOrder[0],
                 mNext == MAX_UINT32 ? "automatic" : "override");
    ClassicText (489,454,880,Buf,CLASSIC_GOLD);
  }
  if (Count > 9) {
    AsciiSPrint (Buf, sizeof (Buf), "%u-%u of %u    PgUp / PgDn", mDiffTop+1, mDiffTop+9, Count);
    ClassicText (150,454,880,Buf,CLASSIC_GREY);
  }
  if (gModCfgDirty) {
    CONST T5810_OC_PROFILE *P = &gModCfg.ActiveSettings;
    AsciiSPrint (Buf, sizeof (Buf), "Profile changes    ReBAR %a    Limit %a    TBU %a    NVMe %a",
                 gModCfg.ActiveSettings.ReBarEnabled ? "On" : "Off",
                 ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode),
                 gModCfg.ActiveSettings.TbuV3Enabled ? "On" : "Off",
                 gModCfg.Edk2NvmeEnable ? "EDK2" : "Stock");
    ClassicText (150,477,880,Buf,CLASSIC_WHITE);
    AsciiSPrint (Buf, sizeof (Buf), "CoreMax %ux  Imax %u.%uA  VCCIN %u mV  Core/Ring %u/%u mV  Off %d/%d/%d/%d",
                 (UINT32)P->CoreMaxOcRatio, (UINT32)(P->CurrentLimitRaw / 8U),
                 (UINT32)(((P->CurrentLimitRaw % 8U) * 10U) / 8U),
                 (UINT32)P->SvidVccinOverrideMv,
                 (UINT32)P->CoreVoltOverrideMv, (UINT32)P->ClrVoltOverrideMv,
                 (INT32)P->CoreOffsetMv, (INT32)P->ClrOffsetMv,
                 (INT32)P->UncoreOffsetMv, (INT32)P->VccuOffsetMv);
    ClassicText (150,500,880,Buf,CLASSIC_GOLD);
  }
  ClassicText (150,523,880,gToastMsg,gToastColor);
  gModalBtnCount = 4;
  for (INT32 I = 0; I < 4; I++) {
    INT32 X = 149+I*185;
    gModalBtnRects[I] = (T5810_RECT){X,550,173,28};
    FbFillRect (&gFb,X,550,173,28,I == gModalSel ? 0x800A06 : 0x2D0303);
    FbDrawRect (&gFb,X,550,173,28,I == gModalSel ? 0xF23916 : 0x740909);
    ClassicText (X+16,554,X+170,(I == 0 && BenchPending ()) ? "Try once [T]" : Buttons[I],
                 I == gModalSel ? CLASSIC_GOLD : CLASSIC_WHITE);
  }
}
