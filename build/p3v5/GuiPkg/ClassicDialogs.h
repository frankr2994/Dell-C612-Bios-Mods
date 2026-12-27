// Drop-downs apply exactly one selected value through the normal edit path.
STATIC T5810_RECT mPopup;
STATIC INT32 mChoiceTop, mDiffTop;
STATIC CONST CHAR8 *mCaption;
STATIC CONST T5810_FIELD_DESC *mChoiceDesc;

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
      if (!D || !D->EnumOptions || D->EnumOptionCount < 2) return FALSE;
      ZeroMem (&Eval, sizeof (Eval));
      if (EFI_ERROR (T5810EvaluateField (&gSession, &gCaps, D->Id, &Eval)) || !Eval.Editable) return FALSE;
      mCaption = FieldLabel (D);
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
ClassicSave (VOID)
{
  STATIC CONST CHAR8 *Buttons[] = {"Save Changes", "Discard", "Exit Setup", "Cancel"};
  T5810_RECT Box = {126, 165, 772, 428};
  INT32 Count = (INT32)T5810StoreComputeDiff (&gSession, gDiffs, T5810_FID_COUNT);
  CHAR8 Buf[110];
  ClassicBox (Box, "Save & Exit");
  ClassicText (150,209,880,T5810_OVMF_MOCK_BUILD ?
    "Changes apply only to the virtual machine." : "Read-only preview. Firmware writes are disabled.", CLASSIC_WHITE);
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
  if (Count == 0 && !gModCfgDirty) ClassicText (150,244,880,"No changes pending",CLASSIC_GREY);
  if (Count > 9) {
    AsciiSPrint (Buf, sizeof (Buf), "%u-%u of %u    PgUp / PgDn", mDiffTop+1, mDiffTop+9, Count);
    ClassicText (150,454,880,Buf,CLASSIC_GREY);
  }
  if (gModCfgDirty) {
    AsciiSPrint (Buf, sizeof (Buf), "Profile changes    ReBAR %a    Limit %a    TBU %a    NVMe %a",
                 gModCfg.ActiveSettings.ReBarEnabled ? "On" : "Off",
                 ReBarSizeCodeToStr (gModCfg.ActiveSettings.ReBarTargetSizeCode),
                 gModCfg.ActiveSettings.TbuV3Enabled ? "On" : "Off",
                 gModCfg.Edk2NvmeEnable ? "EDK2" : "Stock");
    ClassicText (150,477,880,Buf,CLASSIC_WHITE);
  }
  ClassicText (150,511,880,gToastMsg,gToastColor);
  gModalBtnCount = 4;
  for (INT32 I = 0; I < 4; I++) {
    INT32 X = 149+I*185;
    gModalBtnRects[I] = (T5810_RECT){X,550,173,28};
    FbFillRect (&gFb,X,550,173,28,I == gModalSel ? 0x800A06 : 0x2D0303);
    FbDrawRect (&gFb,X,550,173,28,I == gModalSel ? 0xF23916 : 0x740909);
    ClassicText (X+16,554,X+170,Buttons[I],I == gModalSel ? CLASSIC_GOLD : CLASSIC_WHITE);
  }
}
