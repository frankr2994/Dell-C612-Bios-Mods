/** Read-opcode MSR 0x150 queries and synthetic unit tests (FIXTURE=1). */
#include "Probe.h"

STATIC CONST MAILBOX_QUERY mQueries[] = {
  {0x01, 0x00, 0x00, "oc_caps_ia_core"},
  {0x01, 0x01, 0x00, "oc_caps_gt"},
  {0x01, 0x02, 0x00, "oc_caps_ring"},
  {0x01, 0x03, 0x00, "oc_caps_sa"},
  {0x10, 0x00, 0x00, "read_vf_ia_core"},
  {0x10, 0x02, 0x00, "read_vf_ring"},
  {0x1C, 0x00, 0x00, "read_bdw_1c_p0"}
};

STATIC BOOLEAN GuardedRead (UINT32 Msr, UINT64 *Out)
{
  BOOLEAN Ok;
  *Out = 0;
  GuardEnter ();
  Ok = ReadSafe (Msr, Out);
  GuardLeave ();
  return Ok;
}

STATIC BOOLEAN GuardedMailboxWrite (UINT32 InterfaceLow24)
{
  BOOLEAN Ok;
  GuardEnter ();
  Ok = MailboxWriteReadCmdSafe (InterfaceLow24);
  GuardLeave ();
  return Ok;
}

VOID CaptureCpuState (CPU_STATE *State)
{
  ZeroMem (State, sizeof (*State));
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  if (GuardedRead (0x08B, &State->Microcode))    State->ValidMask |= BIT0;
  if (GuardedRead (0x0CE, &State->PlatformInfo)) State->ValidMask |= BIT1;
  if (GuardedRead (0x194, &State->FlexRatio))    State->ValidMask |= BIT2;
  if (GuardedRead (0x150, &State->MailboxSnap))  State->ValidMask |= BIT3;
  if (GuardedRead (0x198, &State->PerfStatus))   State->ValidMask |= BIT4;
  if (GuardedRead (0x199, &State->PerfCtl))      State->ValidMask |= BIT5;
  if (GuardedRead (0x1AC, &State->Selector))     State->ValidMask |= BIT6;
  if (GuardedRead (0x1AD, &State->Ad))           State->ValidMask |= BIT7;
  if (GuardedRead (0x1AE, &State->Ae))           State->ValidMask |= BIT8;
  if (GuardedRead (0x1AF, &State->Af))           State->ValidMask |= BIT9;
}

VOID LogCpuState (CONST CHAR8 *Tag, CONST CPU_STATE *State)
{
  Line ("%a valid=%03x ucode=%08x ce=%016lx flex=%016lx m150=%016lx",
        Tag, State->ValidMask, (UINT32)(State->Microcode >> 32),
        State->PlatformInfo, State->FlexRatio, State->MailboxSnap);
  Line ("%a_RATIO 198=%04x 199=%04x 1ac=%016lx 1ad=%016lx 1ae=%016lx 1af=%016lx",
        Tag, (UINT32)(State->PerfStatus & 0xFFFF), (UINT32)(State->PerfCtl & 0xFFFF),
        State->Selector, State->Ad, State->Ae, State->Af);
}

STATIC BOOLEAN QueryMailboxImpl (
  UINT8 Cmd, UINT8 Param1, UINT8 Param2,
  BOOLEAN (*ReadFn)(UINT32, UINT64 *),
  BOOLEAN (*WriteFn)(UINT32),
  VOID (*DelayFn)(UINTN),
  MAILBOX_RESULT *Out
)
{
  UINT64 Value = 0;
  UINT32 Interface = (UINT32)Cmd | ((UINT32)Param1 << 8) | ((UINT32)Param2 << 16);
  UINT32 Poll;

  ZeroMem (Out, sizeof (*Out));
  if (!ReadFn (0x150, &Value)) {
    return FALSE;
  }
  for (Poll = 0; Poll < MAILBOX_MAX_POLLS && (Value & BIT63) != 0; ++Poll) {
    DelayFn (10);
    if (!ReadFn (0x150, &Value)) {
      return FALSE;
    }
  }
  if ((Value & BIT63) != 0) {
    Out->PreBusy = TRUE;
    Out->Raw = Value;
    return FALSE;
  }
  if (!WriteFn (Interface)) {
    return FALSE;
  }
  Out->WriteOk = TRUE;
  for (Poll = 1; Poll <= MAILBOX_MAX_POLLS; ++Poll) {
    DelayFn (10);
    if (!ReadFn (0x150, &Value)) {
      Out->Polls = Poll;
      return FALSE;
    }
    if ((Value & BIT63) == 0) {
      Out->Polls = Poll;
      Out->ReadOk = TRUE;
      Out->Raw = Value;
      Out->Status = (UINT8)((Value >> 32) & 0xFF);
      Out->Data = (UINT32)(Value & 0xFFFFFFFFULL);
      return TRUE;
    }
  }
  Out->Polls = MAILBOX_MAX_POLLS;
  Out->TimedOut = TRUE;
  Out->Raw = Value;
  return FALSE;
}

STATIC VOID StallUs (UINTN Microseconds)
{
  gBS->Stall (Microseconds);
}

BOOLEAN QueryMailbox (UINT8 Cmd, UINT8 Param1, UINT8 Param2, MAILBOX_RESULT *Out)
{
  return QueryMailboxImpl (Cmd, Param1, Param2, GuardedRead, GuardedMailboxWrite, StallUs, Out);
}

VOID RunMailboxQueries (VOID)
{
  UINTN I;
  for (I = 0; I < ARRAY_SIZE (mQueries); ++I) {
    MAILBOX_RESULT Res;
    BOOLEAN Ok = QueryMailbox (mQueries[I].Cmd, mQueries[I].Param1, mQueries[I].Param2, &Res);
    Line ("QUERY index=%u label=%a cmd=%02x p1=%02x p2=%02x ok=%u pre_busy=%u write_ok=%u timeout=%u read_ok=%u polls=%u status=%02x data=%08x raw=%016lx",
          (UINT32)I, mQueries[I].Label, mQueries[I].Cmd, mQueries[I].Param1, mQueries[I].Param2,
          Ok, Res.PreBusy, Res.WriteOk, Res.TimedOut, Res.ReadOk, Res.Polls,
          Res.Status, Res.Data, Res.Raw);
    Checkpoint ();
  }
}

#if FIXTURE
typedef struct {
  UINTN ReadIdx;
  UINTN ReadCount;
  UINT64 Reads[32];
  BOOLEAN ReadFaultAt[32];
  BOOLEAN WriteResult;
  UINT32 LastInterface;
} MOCK_BOX;

STATIC MOCK_BOX mMock;

STATIC BOOLEAN MockRead (UINT32 Msr, UINT64 *Out)
{
  UINTN Idx = mMock.ReadIdx++;
  if (Msr != 0x150 || Idx >= mMock.ReadCount || mMock.ReadFaultAt[Idx]) {
    *Out = 0;
    return FALSE;
  }
  *Out = mMock.Reads[Idx];
  return TRUE;
}

STATIC BOOLEAN MockWrite (UINT32 Interface)
{
  mMock.LastInterface = Interface;
  return mMock.WriteResult;
}

STATIC VOID MockDelay (UINTN Microseconds)
{
  (VOID)Microseconds;
}

STATIC BOOLEAN Check (CONST CHAR8 *Name, BOOLEAN Cond)
{
  Line ("TEST name=%a pass=%u", Name, Cond ? 1 : 0);
  return Cond;
}

BOOLEAN SelfTests (VOID)
{
  UINT64 Dummy = 0x12345678ULL;
  MAILBOX_RESULT Res;
  BOOLEAN All = TRUE;
  UINTN I;

  // 1. Verify #GP guard recovers from unsupported x2APIC MSR read and fixture write fault.
  All &= Check ("guard_init", GuardInit ());
  All &= Check ("guard_rdmsr_gp", !GuardedRead (0x83F, &Dummy));
  All &= Check ("guard_write_gp_01", !GuardedMailboxWrite (0x000001));
  All &= Check ("guard_write_gp_10", !GuardedMailboxWrite (0x000010));
  All &= Check ("guard_write_gp_1c", !GuardedMailboxWrite (0x00001C));
  // 2. Verify disallowed write opcodes 0x11 and 0x1D are rejected before the site.
  All &= Check ("reject_write_11", !GuardedMailboxWrite (0x000011));
  All &= Check ("reject_write_1d", !GuardedMailboxWrite (0x00001D));
  All &= Check ("reject_write_ff", !GuardedMailboxWrite (0x0000FF));
  Line ("GUARD recovered=1");

  // 3. Normal success after 2 polls (status=0x00, data=0x0000021C).
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = 3;
  mMock.Reads[0] = 0x000002000000021CULL;
  mMock.Reads[1] = BIT63 | 0x0000020100000000ULL;
  mMock.Reads[2] = 0x000002000000021CULL;
  All &= Check ("sim_ok", QueryMailboxImpl (0x01, 0x02, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.WriteOk && Res.ReadOk && !Res.TimedOut && Res.Polls == 2 &&
                Res.Status == 0x00 && Res.Data == 0x0000021C && mMock.LastInterface == 0x000201);

  // 4. Mailbox error status 0x02 (INVALID_DOMAIN / CMD_UNSUPPORTED).
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = 2;
  mMock.Reads[0] = 0x0000000000000000ULL;
  mMock.Reads[1] = 0x0000000200000000ULL;
  All &= Check ("sim_err02", QueryMailboxImpl (0x1C, 0x00, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.WriteOk && Res.ReadOk && Res.Polls == 1 && Res.Status == 0x02 && Res.Data == 0);

  // 5. Timeout when RUN_BUSY never clears.
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = MAILBOX_MAX_POLLS + 1;
  mMock.Reads[0] = 0;
  for (I = 1; I <= MAILBOX_MAX_POLLS; ++I) {
    mMock.Reads[I] = BIT63;
  }
  All &= Check ("sim_timeout", !QueryMailboxImpl (0x10, 0x00, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.WriteOk && Res.TimedOut && !Res.ReadOk && Res.Polls == MAILBOX_MAX_POLLS);

  // 6. Pre-busy rejection (skips write if mailbox already stuck busy).
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = MAILBOX_MAX_POLLS + 1;
  for (I = 0; I <= MAILBOX_MAX_POLLS; ++I) {
    mMock.Reads[I] = BIT63;
  }
  All &= Check ("sim_prebusy", !QueryMailboxImpl (0x01, 0x00, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.PreBusy && !Res.WriteOk);

  // 7. Write fault handling.
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = FALSE;
  mMock.ReadCount = 1;
  mMock.Reads[0] = 0;
  All &= Check ("sim_write_fault", !QueryMailboxImpl (0x01, 0x00, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                !Res.WriteOk && !Res.PreBusy);

  return All;
}
#endif
