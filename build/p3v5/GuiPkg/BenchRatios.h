// Generic unlocked-CPU active-core turbo ratio editor (supports any unlocked
// Haswell-EP / Broadwell-EP core count up to 24 active cores; never hardcodes
// a specific CPU model or core count). This editor never writes an MSR.
#define BENCH_MAX_CORES 24U
STATIC BOOLEAN      mBenchOpen;
STATIC INT32        mBenchRow;
STATIC INT32        mBenchScroll;
STATIC UINT32       mBenchDraft[BENCH_MAX_CORES];
STATIC CONST CHAR8  *mBenchError;

STATIC T5810_FIELD_ID
BenchField (UINTN Index)
{
  return (T5810_FIELD_ID)(T5810_FID_XE_RATIO_LIMIT_01 + Index);
}

STATIC UINT32
BenchReported (UINTN Index)
{
  if (Index < 8U) {
    return (UINT8)(gCaps.MsrTurboRatioLimit >> (8U * Index));
  }
  if (Index < 16U) {
    return gTel.MsrTurboRatioLimit1Valid ? (UINT8)(gTel.MsrTurboRatioLimit1 >> (8U * (Index - 8U))) : 0U;
  }
  if (Index < 24U) {
    return gTel.MsrTurboRatioLimit2Valid ? (UINT8)(gTel.MsrTurboRatioLimit2 >> (8U * (Index - 16U))) : 0U;
  }
  return 0U;
}

STATIC UINT32
BenchMinRatio (VOID)
{
  return (gTel.MaxNonTurboRatio >= 12U) ? gTel.MaxNonTurboRatio : 12U;
}

STATIC UINT32
BenchMaxRatio (VOID)
{
  UINT32  OcBins = (UINT32)((gCaps.MsrFlexRatio >> 17) & 0x7U);
  UINT32  Stock1C = BenchReported (0);
  if (OcBins == 7U) {
    return 80U;
  }
  if (OcBins > 0U) {
    UINT32  Cap = Stock1C + OcBins;
    return (Cap > 80U) ? 80U : Cap;
  }
  return BenchMinRatio ();
}

STATIC BOOLEAN
BenchPending (VOID)
{
  UINT32  Old;
  if (!IsUnlockedCpu () || !gStoresLiveLoaded) return FALSE;
  for (UINTN I = 0; I < BENCH_MAX_CORES; I++) {
    if (EFI_ERROR (T5810StoreGetOriginalField (&gSession, BenchField (I), &Old)) ||
        Old != Staged (BenchField (I))) return TRUE;
  }
  return FALSE;
}

STATIC VOID
LogBench (CONST CHAR8 *Action)
{
  CHAR8  List[128];
  UINTN  Cores = BenchCoreCount ();
  UINTN  Pos   = 0;

  List[0] = '\0';
  for (UINTN I = 0; I < Cores && Pos + 6U < sizeof (List); I++) {
    Pos += AsciiSPrint (List + Pos, sizeof (List) - Pos, "%a%u", I ? "," : "", Staged (BenchField (I)));
  }
  LogEvent ("BENCH %a cores=%u ratios=%a pending=%u tbu=%u\r\n", Action,
            (UINT32)gCaps.PackageCores, List, (UINT32)BenchPending (),
            (UINT32)gModCfg.ActiveSettings.TbuV3Enabled);
}

STATIC CONST CHAR8 *
BenchBlock (CONST T5810_OC_PROFILE *Profile)
{
  UINTN   Cores = BenchCoreCount ();
  UINT32  MinR  = BenchMinRatio ();
  UINT32  MaxR  = BenchMaxRatio ();

  if (!T5810_OVMF_MOCK_BUILD || !gTel.TelemetryIsMock || !gCaps.IsQemuTcgTestVm ||
      !IsUnlockedCpu () || !gStoresLiveLoaded)
  {
    return "Read only here. Use F9 Core max OC ratio for watchdog-protected DXE OC.";
  }
  if (gModCfg.Watchdog.SafeModeActive) return "Safe Mode suspends benchmark trials.";
  if (!gCaps.MsrPlatformInfoValid || !(gCaps.MsrPlatformInfo & BIT28) ||
      gTel.MaxNonTurboRatio < 12U || !gCaps.MsrFlexRatioValid ||
      ((gCaps.MsrFlexRatio >> 17) & 7U) == 0U || (gCaps.MsrFlexRatio & BIT20) ||
      !gCaps.MsrTurboRatioLimitValid || !gTel.MicrocodeRevValid || !gTel.MicrocodeRev)
  {
    return "Missing or locked CPU ratio controls.";
  }
  if (Staged (T5810_FID_OC_LOCK) != 1 || Staged (T5810_FID_TURBO_MODE) != 1)
    return "Enable Turbo Mode and disable Overclocking Lock first.";
  if (Staged (T5810_FID_OC_FEATURE) || Staged (T5810_FID_CPU_FLEX_RATIO_OVERRIDE) ||
      Profile->TbuV3Enabled || Profile->CoreMaxOcRatio)
    return "Disable PEI OC, flex, TBU and other core ratio overrides.";
  for (UINTN I = 0; I < Cores; I++) {
    UINT32  Rep = BenchReported (I);
    if (Rep < MinR || Rep > MaxR || (I && Rep > BenchReported (I - 1))) {
      return "Invalid reference table.";
    }
  }
  return NULL;
}

STATIC CONST CHAR8 *
BenchCheck (CONST UINT32 *Ratios)
{
  UINTN   Cores = BenchCoreCount ();
  UINT32  MinR  = BenchMinRatio ();
  UINT32  MaxR  = BenchMaxRatio ();

  for (UINTN I = 0; I < Cores; I++) {
    if (!Ratios[0] && !Ratios[I]) continue;
    if (Ratios[I] < MinR || Ratios[I] > MaxR || !Ratios[0])
      return "Use Auto for the entire table, or enter all active-core ratios.";
    if (I && Ratios[I] > Ratios[I - 1])
      return "A higher active core count cannot request a higher ratio.";
  }
  return NULL;
}

STATIC BOOLEAN
BenchReady (CONST T5810_OC_PROFILE *Profile)
{
  UINT32       Values[BENCH_MAX_CORES];
  UINT32       Old;
  UINTN        Cores  = BenchCoreCount ();
  CONST CHAR8  *Reason = BenchBlock (Profile);

  ZeroMem (Values, sizeof (Values));
  for (UINTN I = 0; I < Cores; I++) Values[I] = Staged (BenchField (I));
  if (!Reason) Reason = BenchCheck (Values);
  for (UINTN I = Cores; I < BENCH_MAX_CORES && !Reason; I++) {
    if (EFI_ERROR (T5810StoreGetOriginalField (&gSession, BenchField (I), &Old)) ||
        Staged (BenchField (I)) != Old)
    {
      Reason = "Requested ratio exceeds detected active core count.";
    }
  }
  if (!Reason) return TRUE;
  LogEvent ("BENCH trial blocked %a\r\n", Reason);
  SetToast (COL_WARN_TX, "%a", Reason);
  return FALSE;
}

STATIC VOID
OpenBench (VOID)
{
  UINTN  Cores = BenchCoreCount ();
  ZeroMem (mBenchDraft, sizeof (mBenchDraft));
  for (UINTN I = 0; I < Cores; I++) mBenchDraft[I] = Staged (BenchField (I));
  mBenchRow    = 0;
  mBenchScroll = 0;
  mBenchError  = BenchBlock (&gModCfg.ActiveSettings);
  mBenchOpen   = TRUE;
  gNeedsRedraw = TRUE;
  LogBench ("open");
}

STATIC VOID
BenchKey (UINT16 Scan, CHAR16 Ch)
{
  STATIC T5810_STORE_SESSION  Before;
  UINTN   Cores = BenchCoreCount ();
  UINTN   Index = mBenchRow ? (UINTN)mBenchRow - 1 : 0;
  UINT32  MinR  = BenchMinRatio ();
  UINT32  MaxR  = BenchMaxRatio ();

  gNeedsRedraw = TRUE;
  if (Scan == SCAN_ESC) {
    mBenchOpen = FALSE;
    return;
  }
  mBenchError = BenchBlock (&gModCfg.ActiveSettings);
  if (mBenchError) {
    LogEvent ("BENCH edit blocked %a\r\n", mBenchError);
    return;
  }
  if (Scan == SCAN_DOWN || Scan == SCAN_UP) {
    mBenchRow = (mBenchRow + (Scan == SCAN_DOWN ? 1 : (INT32)Cores)) % (INT32)(Cores + 1U);
  } else if (Ch == L'r' || Ch == L'R') {
    ZeroMem (mBenchDraft, sizeof (mBenchDraft));
  } else if (Scan == SCAN_LEFT || Scan == SCAN_RIGHT || Ch == L'-' || Ch == L'+' || Ch == L'=') {
    INT32  Step  = (Scan == SCAN_LEFT || Ch == L'-') ? -1 : 1;
    INT32  Value = (INT32)(mBenchDraft[Index] ? mBenchDraft[Index] : BenchReported (Index)) + Step;
    if (Value < (INT32)MinR || Value > (INT32)MaxR) {
      mBenchError = "Outside the supported unlocked ratio range.";
      return;
    }
    // The edited row wins. Keep monotonic order 1C >= 2C >= ... >= NC,
    // using the reported value for any Auto row.
    UINT32  Target = (UINT32)Value;
    for (UINTN I = 0; I < Cores; I++) {
      UINT32  Prior = mBenchDraft[I] ? mBenchDraft[I] : BenchReported (I);
      if (!mBenchRow || I == Index) mBenchDraft[I] = Target;
      else if (I < Index) mBenchDraft[I] = MAX (Prior, Target);
      else mBenchDraft[I] = MIN (Prior, Target);
    }
  } else if (Ch == CHAR_CARRIAGE_RETURN) {
    mBenchError = BenchCheck (mBenchDraft);
    if (mBenchError) {
      LogEvent ("BENCH invalid table\r\n");
      return;
    }
    CopyMem (&Before, &gSession, sizeof (Before));
    for (UINTN I = 0; I < Cores; I++) {
      if (EFI_ERROR (T5810StoreStageField (&gSession, &gCaps, BenchField (I), mBenchDraft[I], NULL))) {
        CopyMem (&gSession, &Before, sizeof (Before));
        mBenchError = "Unable to stage the table. All previous edits preserved.";
        return;
      }
    }
    mBenchOpen = FALSE;
    LogBench ("stage");
    SetToast (COL_PENDING_TX, BenchPending () ?
              "Ratio table staged. F10 then T queues one VM session." : "Ratio requests cleared.");
  }
}
