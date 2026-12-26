/** Only the BSP samples the package. No firmware calls or disk activity during a trial. */
#include "Test.h"

#if FIXTURE
enum { Accept, Ignore, WriteFault, ReadFault, Clears, Drift, RollbackFault,
       WrongTable, AlreadySet, ReadBeforeFault, PowerEvent, Locked, WrongRevision, NoCounter,
       Lower, Stock, Mismatch, MidFault, Reassert, LateClear, FirstClear,
       NoSmi, SmiWrap, SmiFault, SmiDuringRead, After60, WindowFault, RevZero };
STATIC UINT32 mCase, mReads, mWrites;
STATIC UINT32 mSmi, mSmiReads;
STATIC UINT64 mSelector;
STATIC BOOLEAN Change (BOOLEAN Set)
{
  ++mWrites;
  if ((Set && mCase == WriteFault) || (!Set && mCase == RollbackFault)) {
    return FALSE;
  }
  if (mCase != Ignore) {
    mSelector = Set ? BIT63 : 0;
  }
  return TRUE;
}
#else
#define Change SelectSafe
#endif

// GuardEnter must precede this function. At a window boundary use the
// timestamped selector read instead of creating a second untracked one.
STATIC BOOLEAN Capture (SAMPLE *S, CONST POINT *Point)
{
#if FIXTURE
  ++mReads;
  if ((mCase == ReadBeforeFault && mReads == 1) || (mCase == WindowFault && mReads == 5)) {
    S->Failed = 0x1AC;
    return FALSE;
  }
  S->Selector = Point != NULL ? Point->Selector : mSelector;
  S->Ad = (mCase == Lower || mCase == Stock) ? STOCK_AD : UPPER_AD;
  S->Ae = mCase == Lower ? LOWER_AE : (mCase == Stock ? STOCK_AE : UPPER_AE);
  if (mCase == WrongTable || (mCase == Drift && mReads >= 2)) {
    S->Ae ^= 1;
  }
  S->Af = STOCK_AF;
  S->Revision = mCase == WrongRevision ? 0x0B00003800000000ULL : (mCase == RevZero ? REVISION_REV0 : REVISION);
  S->Topology = 0x100020;
  S->Platform = BIT28 | 0x1A00;
  S->Flex = mCase == Locked ? BIT20 : 0;
  S->Misc = BIT16;
  S->Reasons = mCase == PowerEvent ? BIT2 : 0;
  S->Aperf = mReads * 62000000ULL;
  S->Mperf = mCase == NoCounter ? 0 : mReads * 52000000ULL;
  S->Tsc = mReads * 52000000ULL;
#else
#define READ(Index, Field) do { if (!ReadSafe ((Index), &S->Field)) { S->Failed = (Index); return FALSE; } } while (0)
  if (Point != NULL) {
    S->Selector = Point->Selector;
  } else {
    READ (0x1AC, Selector);
  }
  READ (0x1AD, Ad);
  READ (0x1AE, Ae);
  READ (0x1AF, Af);
  READ (0x198, Perf);
  READ (0x199, Request);
  READ (0x690, Reasons);
  READ (0x19C, Thermal);
  READ (0x610, Power);
  READ (0x035, Topology);
  READ (0x0CE, Platform);
  READ (0x194, Flex);
  READ (0x1A0, Misc);
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  READ (0x08B, Revision);
  READ (0x0E8, Aperf);
  READ (0x0E7, Mperf);
  S->Tsc = AsmReadTsc ();
#undef READ
#endif
  S->Valid = TRUE;
  return TRUE;
}

BOOLEAN Snapshot (SAMPLE *S)
{
  BOOLEAN Ok;
  ZeroMem (S, sizeof (*S));
  GuardEnter ();
  Ok = Capture (S, NULL);
  GuardLeave ();
  return Ok;
}

// Match the entire 16-row configuration, not just the last ratio byte.
UINT32 Profile (UINT64 Ad, UINT64 Ae)
{
  if (Ad == STOCK_AD && Ae == LOWER_AE) {
    return 30;
  }
  if (Ad == STOCK_AD && Ae == STOCK_AE) {
    return 31;
  }
  if (Ad == UPPER_AD && Ae == UPPER_AE) {
    return 32;
  }
  return 0;
}

STATIC BOOLEAN Matches (CONST SAMPLE *S, UINT32 Expected)
{
  // Check live limit indications, not sticky historical events or generic turbo clipping.
  return (BOOLEAN)(S->Valid && Expected && Profile (S->Ad, S->Ae) == Expected && S->Af == STOCK_AF &&
    (S->Revision == REVISION || S->Revision == REVISION_REV0) && S->Topology == 0x100020 && (S->Platform & BIT28) &&
    (UINT8)(S->Platform >> 8) == 26 && S->Flex == 0 && !(S->Misc & BIT38) &&
    (S->Misc & BIT16) && !(S->Thermal & (BIT0 | BIT2 | BIT4 | BIT10 | BIT12)) &&
    !(S->Reasons & (BIT0 | BIT1 | BIT2 | BIT6 | BIT8)));
}

BOOLEAN Eligible (CONST SAMPLE *S, UINT32 Expected)
{
  return (BOOLEAN)(Matches (S, Expected) && S->Selector == 0);
}

// Nominal 20 ms on the captured 2.60 GHz invariant TSC. No unbounded timer waits.
STATIC BOOLEAN Delay (VOID)
{
#if !FIXTURE
  UINT64 Start = AsmReadTsc ();
  UINTN Count;
  for (Count = 0; Count < 8000000; ++Count) {
    if (AsmReadTsc () - Start >= 52000000ULL) {
      return TRUE;
    }
    CpuPause ();
  }
  return FALSE;
#else
  return TRUE;
#endif
}

STATIC UINT64 Ratio (CONST SAMPLE *A, CONST SAMPLE *B)
{
  UINT64 Ap = B->Aperf - A->Aperf;
  UINT64 Mp = B->Mperf - A->Mperf;
  UINT64 Ticks = B->Tsc - A->Tsc;
  if (!A->Valid || !B->Valid || Ticks < 50000000 || Ticks > 130000000 ||
      Mp < Ticks * 95 / 100 || Mp > Ticks * 105 / 100 || !Ap || Ap > 2 * Mp) {
    return 0;
  }
  return (Ap * 26000 + Mp / 2) / Mp;
}

BOOLEAN Baseline (SAMPLE *Start, SAMPLE *End, UINT32 Expected)
{
  return (BOOLEAN)(Snapshot (Start) && Delay () && Snapshot (End) && Eligible (Start, Expected) &&
                   Eligible (End, Expected) && Ratio (Start, End) != 0);
}

VOID LogSample (CONST CHAR8 *Phase, CONST SAMPLE *S, CONST SAMPLE *Previous)
{
  if (!S->Valid) {
    Line ("%a valid=0 failed_msr=%03x", Phase, S->Failed);
    return;
  }
  Line ("%a valid=1 1AC=%016lx 1AD=%016lx 1AE=%016lx 1AF=%016lx",
        Phase, S->Selector, S->Ad, S->Ae, S->Af);
  Line ("  035=%016lx 08B=%016lx 0CE=%016lx 194=%016lx 1A0=%016lx 610=%016lx",
        S->Topology, S->Revision, S->Platform, S->Flex, S->Misc, S->Power);
  Line ("  198=%016lx 199=%016lx 690=%016lx 19C=%016lx status_ratio=%u",
        S->Perf, S->Request, S->Reasons, S->Thermal, (UINT8)(S->Perf >> 8));
  Line ("  tsc=%lu aperf=%lu mperf=%lu", S->Tsc, S->Aperf, S->Mperf);
  if (Previous != NULL) {
    UINT64 R = Ratio (Previous, S);
    Line ("  window_valid=%u busy_ratio_x1000=%lu tsc_delta=%lu", R != 0, R, S->Tsc - Previous->Tsc);
  }
}

#define TICKS_PER_US 2600ULL
STATIC_ASSERT (WINDOWS * WINDOW_US == DURATION_US, "incomplete final window");
STATIC_ASSERT (WINDOW_US % INTERVAL_US == 0, "window boundary needs a selector sample");
STATIC_ASSERT (POINTS == 4007 && WINDOWS == 50, "one-second schedule");

STATIC UINT32 TargetUs (UINTN Index)
{
  STATIC CONST UINT32 Early[] = {0, 1, 5, 10, 25, 50, 100};
  STATIC_ASSERT (ARRAY_SIZE (Early) == EARLY_POINTS, "early trace length");
  if (Index < ARRAY_SIZE (Early)) {
    return Early[Index];
  }
  return ((UINT32)Index - EARLY_POINTS + 1) * INTERVAL_US;
}

// Intel SDM Vol. 4 tables 2-20 and 2-38. Optional, thread-scoped, read only.
// Stop trying on the first fault. An unavailable counter is not a zero count.
STATIC BOOLEAN ReadSmi (UINT32 *Count)
{
#if FIXTURE
  ++mSmiReads;
  if (mCase == NoSmi || (mCase == SmiFault && mSmiReads == 75)) {
    return FALSE;
  }
  *Count = mSmi;
#else
  UINT64 Raw;
  if (!ReadSafe (0x34, &Raw)) {
    return FALSE;
  }
  *Count = (UINT32)Raw;
#endif
  return TRUE;
}

// Absolute deadlines from the first fenced timestamp following WRMSR.
// Keep the normal IDT and original interrupt state during each wait.
STATIC BOOLEAN WaitUntil (UINT64 Origin, UINT32 Us)
{
  UINTN N;
  UINT64 Deadline = Us * TICKS_PER_US;
  for (N = 0; N < 8000000; ++N) {
    if (AsmReadTsc () - Origin >= Deadline) {
      return TRUE;
    }
    CpuPause ();
  }
  return FALSE;
}

// Called and returned with the private IDT active, even on a timing or read fault.
STATIC BOOLEAN TraceSelector (TRIAL *T, UINT32 Expected)
{
  UINTN I;
  BOOLEAN Cleared = FALSE;
  BOOLEAN Monitor = T->SmiAvailable;
  for (I = 0; I < POINTS; ++I) {
    UINT32 Us = TargetUs (I);
    POINT *P = &T->Trace[I];
    if (I != 0) {
      BOOLEAN Reached;
      GuardLeave ();
      Reached = WaitUntil (T->WriteEnd, Us);
      GuardEnter ();
      if (!Reached) {
        T->Outcome = "timer_failed";
        return FALSE;
      }
    }
#if FIXTURE
    if ((mCase == SmiWrap && Us == 31250) || (mCase == After60 && Us == 85000)) {
      ++mSmi;
    }
#endif
    if (!I) {
      P->SmiBefore = T->SmiInitial;
    } else if (Monitor) {
      Monitor = ReadSmi (&P->SmiBefore);
    }
    P->Begin = Stamp ();
#if FIXTURE
    if (mCase == SmiDuringRead && Us == 31250) {
      ++mSmi;
    }
    if (((mCase == Clears || mCase == Reassert) && I == 4) ||
        ((mCase == SmiWrap || mCase == SmiDuringRead || mCase == SmiFault) && Us == 31250) ||
        (mCase == After60 && Us == 85000) ||
        (mCase == LateClear && I == POINTS-1) || (mCase == FirstClear && I == 1)) {
      mSelector = 0;
    }
    if (mCase == Reassert && I == 6) {
      mSelector = BIT63;
    }
    P->Valid = (BOOLEAN)(mCase != ReadFault && !(mCase == MidFault && I == 5));
    P->Selector = mSelector;
#else
    P->Valid = ReadSafe (0x1AC, &P->Selector);
#endif
    P->End = Stamp ();
    T->Count = I + 1;
    if (Monitor && P->Valid) {
      Monitor = ReadSmi (&P->SmiAfter);
      P->SmiValid = Monitor;
    }
    if (!P->Valid) {
      T->Outcome = I == 0 ? "readback_gp" : "sample_gp";
      return FALSE;
    }
    if (P->Begin < (I ? T->Trace[I-1].End : T->WriteEnd) || P->End < P->Begin ||
        P->End - T->WriteEnd > (Us + 30000) * TICKS_PER_US) {
      T->Outcome = "timer_invalid";
      return FALSE;
    }
    if (P->Selector != 0 && P->Selector != BIT63) {
      T->Outcome = "unexpected_state";
      return FALSE;
    }
    if (P->Selector == 0 && !Cleared) {
      T->Outcome = I ? "selector_changed" : "clear_immediately";
      Cleared = TRUE;
    } else if (P->Selector && Cleared) {
      T->Outcome = "reasserted";
      return FALSE;
    }
    if (Us && Us % WINDOW_US == 0) {
      UINTN Window = Us / WINDOW_US - 1;
      SAMPLE *Last = &T->During[Window];
      T->WindowCount = Window + 1;
      if (!Capture (Last, P)) {
        T->Outcome = "sample_gp";
        return FALSE;
      }
      if (!Matches (Last, Expected) || !Ratio (Window ? &T->During[Window-1] : &T->Before, Last)) {
        T->Outcome = "sample_invalid";
        return FALSE;
      }
    }
  }
  return TRUE;
}

// Relative ticks preserve the actual timing even when a target was missed.
VOID LogTrace (CONST TRIAL *T)
{
  UINTN I, FirstClear = POINTS;
  UINT64 MaxLate = 0, MaxGap = 0;
  UINT32 LateIntervals = 0;
  Line ("TIMING ticks_per_us=2600 write_start=%lu write_end=%lu samples=%u windows=%u",
        T->WriteStart, T->WriteEnd, (UINT32)T->Count, (UINT32)T->WindowCount);
  Line ("SCHEDULE duration_us=%u interval_us=%u targets=%u window_us=%u",
        DURATION_US, INTERVAL_US, POINTS, WINDOW_US);
  Line ("SMI scope=BSP msr=034 initial_valid=%u initial=%u", T->SmiAvailable, T->SmiInitial);
  for (I = 0; I < T->Count; ++I) {
    CONST POINT *P = &T->Trace[I];
    UINT64 Due = T->WriteEnd + TargetUs (I) * TICKS_PER_US;
    if (P->Begin > Due) {
      UINT64 Late = P->Begin - Due;
      MaxLate = MAX (MaxLate, Late);
      if (Late >= INTERVAL_US * TICKS_PER_US) {
        ++LateIntervals;
      }
    }
    if (I && P->Begin >= T->Trace[I-1].Begin) {
      MaxGap = MAX (MaxGap, P->Begin - T->Trace[I-1].Begin);
    }
    Line ("TRACE target_us=%u begin_ticks=%lu end_ticks=%lu valid=%u 1AC=%016lx "
          "smi_valid=%u smi_before=%u smi_after=%u",
          TargetUs (I), P->Begin - T->WriteEnd, P->End - T->WriteEnd, P->Valid, P->Selector,
          P->SmiValid, P->SmiBefore, P->SmiAfter);
    if (P->Valid && !P->Selector && FirstClear == POINTS) {
      FirstClear = I;
    }
  }
  Line ("CADENCE max_gap_ticks=%lu max_late_ticks=%lu late_by_250us_or_more=%u",
        MaxGap, MaxLate, LateIntervals);
  if (T->Count && T->Trace[T->Count-1].SmiValid) {
    Line ("SMI_TRACE valid=1 delta=%u", (UINT32)(T->Trace[T->Count-1].SmiAfter - T->SmiInitial));
  } else {
    Line ("SMI_TRACE valid=0");
  }
  if (!T->WriteOk || !T->Count || !T->Trace[0].Valid) {
    Line ("TRANSITION unavailable");
  } else if (FirstClear == 0) {
    Line ("TRANSITION first_read_clear=1");
  } else if (FirstClear == POINTS) {
    Line ("TRANSITION no_clear_sampled=1");
  } else {
    // Conservative bounds encompass both reads and uncertainty in write time.
    CONST POINT *A = &T->Trace[FirstClear-1];
    CONST POINT *B = &T->Trace[FirstClear];
    Line ("TRANSITION last_set_index=%u first_clear_index=%u lower_ticks=%lu upper_ticks=%lu",
          (UINT32)FirstClear-1, (UINT32)FirstClear,
          A->Begin - T->WriteEnd, B->End - T->WriteStart);
    if (A->SmiValid && B->SmiValid) {
      Line ("SMI_TRANSITION valid=1 outer_delta=%u inner_delta=%u",
            (UINT32)(B->SmiAfter - A->SmiBefore), (UINT32)(B->SmiBefore - A->SmiAfter));
    } else {
      Line ("SMI_TRANSITION valid=0");
    }
  }
}

VOID RunTrial (TRIAL *T, UINT32 Expected)
{
  ZeroMem (T, sizeof (*T));
  T->Outcome = "preflight_changed";
  GuardEnter ();
  if (!Capture (&T->Before, NULL) || !Eligible (&T->Before, Expected)) {
    GuardLeave ();
    return;
  }
  T->Attempt = TRUE;
  T->Outcome = "held";
  T->SmiAvailable = ReadSmi (&T->SmiInitial);
  T->WriteStart = Stamp ();
  T->WriteOk = Change (TRUE);
  T->WriteEnd = Stamp ();
  if (!T->WriteOk) {
    T->Outcome = "write_gp";
  } else {
    TraceSelector (T, Expected);
  }

  // Single cleanup path after every attempt, including exceptions and early exits.
  // Recheck even if the immediate read found a clear selector.
  {
    SAMPLE Check;
    ZeroMem (&Check, sizeof (Check));
    if (!Capture (&Check, NULL) || Check.Selector != T->Before.Selector) {
      T->RestoreAttempt = TRUE;
      T->RestoreOk = Change (FALSE);
    }
  }
  Capture (&T->Final, NULL);
  GuardLeave ();
  T->Verified = (BOOLEAN)(T->Final.Valid && T->Final.Selector == T->Before.Selector &&
    T->Final.Ad == T->Before.Ad && T->Final.Ae == T->Before.Ae && T->Final.Af == T->Before.Af);
}

#if FIXTURE
BOOLEAN SelfTests (VOID)
{
  STATIC CONST struct {
    CONST CHAR8 *Name, *Outcome;
    UINT32 Writes;
    BOOLEAN Verified;
  } Cases[] = {
    {"accepted", "held", 2, TRUE}, {"ignored", "clear_immediately", 1, TRUE},
    {"write_fault", "write_gp", 1, TRUE}, {"read_fault", "readback_gp", 2, TRUE},
    {"cleared", "selector_changed", 1, TRUE}, {"drift", "sample_invalid", 2, FALSE},
    {"restore_fault", "held", 2, FALSE}, {"table", "preflight_changed", 0, FALSE},
    {"selected", "preflight_changed", 0, FALSE}, {"pre_read", "preflight_changed", 0, FALSE},
    {"power", "preflight_changed", 0, FALSE}, {"lock", "preflight_changed", 0, FALSE},
    {"revision", "preflight_changed", 0, FALSE}, {"counter", "sample_invalid", 2, TRUE},
    {"lower", "held", 2, TRUE}, {"stock", "held", 2, TRUE},
    {"mismatch", "preflight_changed", 0, FALSE}, {"middle_gp", "sample_gp", 2, TRUE},
    {"reassert", "reasserted", 2, TRUE}, {"late_clear", "selector_changed", 1, TRUE},
    {"first_clear", "selector_changed", 1, TRUE}, {"no_smi", "held", 2, TRUE},
    {"wrap", "selector_changed", 1, TRUE}, {"lost_smi", "selector_changed", 1, TRUE},
    {"in_read", "selector_changed", 1, TRUE}, {"after_60", "selector_changed", 1, TRUE},
    {"window_fault", "sample_gp", 2, TRUE}, {"rev_zero", "held", 2, TRUE}
  };
  STATIC TRIAL T;
  BOOLEAN Ok, Passed;
  UINT64 Dummy = 0;
  if (!GuardInit ()) {
    return FALSE;
  }
  GuardEnter ();
  Ok = (BOOLEAN)(!ReadSafe (0x802, &Dummy) && !SelectSafe (TRUE) && ReadSafe (0x10, &Dummy));
  GuardLeave ();
  Line ("GUARD recovered=%u", Ok);
  for (mCase = 0; mCase < ARRAY_SIZE (Cases); ++mCase) {
    mSelector = mCase == AlreadySet ? BIT63 : 0;
    mSmi = mCase == SmiWrap ? MAX_UINT32 : 7;
    mSmiReads = 0;
    mReads = mWrites = 0;
    RunTrial (&T, mCase == Lower ? 30 : (mCase == Stock || mCase == Mismatch ? 31 : 32));
    Passed = (BOOLEAN)(AsciiStrCmp (Cases[mCase].Outcome, T.Outcome) == 0 &&
      mWrites == Cases[mCase].Writes && T.Verified == Cases[mCase].Verified);
    if (mCase == Accept) {
      LogSample ("MOCK", &T.During[2], &T.During[1]);
      Passed &= (BOOLEAN)(Ratio (&T.During[1], &T.During[2]) == 31000);
    }
    if (mCase == NoSmi) {
      Passed &= (BOOLEAN)(mSmiReads == 1 && !T.SmiAvailable && T.Count == POINTS &&
                           !T.Trace[POINTS-1].SmiValid && T.WindowCount == WINDOWS);
    }
    if (mCase == WindowFault) {
      Passed &= (BOOLEAN)(T.WindowCount == 4 && T.During[3].Failed == 0x1AC);
    }
    if (mCase == Clears || mCase == FirstClear || mCase == LateClear ||
        mCase == SmiWrap || mCase == SmiDuringRead || mCase == SmiFault || mCase == After60) {
      UINTN Index = mCase == Clears ? 4 : (mCase == FirstClear ? 1 : POINTS-1);
      if (mCase == SmiWrap || mCase == SmiDuringRead || mCase == SmiFault) {
        Index = EARLY_POINTS - 1 + 31250 / INTERVAL_US;
      } else if (mCase == After60) {
        Index = EARLY_POINTS - 1 + 85000 / INTERVAL_US;
      }
      if (mCase == SmiFault) {
        Passed &= (BOOLEAN)(mSmiReads == 75 && !T.Trace[Index].SmiValid);
      }
      Passed &= (BOOLEAN)(T.Count == POINTS && T.WindowCount == WINDOWS &&
                          T.Trace[Index-1].Selector == BIT63 && T.Trace[Index].Selector == 0);
      LogTrace (&T);
    }
    Line ("CASE %a result=%a writes=%u verified=%u pass=%u", Cases[mCase].Name, T.Outcome, mWrites, T.Verified, Passed);
    Ok &= Passed;
  }
  return Ok;
}
#endif
