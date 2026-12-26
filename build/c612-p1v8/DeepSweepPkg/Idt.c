/** BSP-only, non-reentrant private IDT for #GP-guarded MSR operations. */
#include "Probe.h"

typedef struct {
  UINT16 Low, Selector;
  UINT8 Ist, Attributes;
  UINT16 Middle;
  UINT32 High, Reserved;
} GATE;

STATIC GATE mIdt[256];
STATIC IA32_DESCRIPTOR mPrivate, mOriginal;
STATIC BOOLEAN mInterrupts;
UINTN PreviousGp;
VOID EFIAPI TrapGp (VOID);

BOOLEAN GuardInit (VOID)
{
  GATE *Gp = &mIdt[13];
  UINTN Handler = (UINTN)TrapGp;
  UINTN Bytes;
  AsmReadIdtr (&mOriginal);
  Bytes = (UINTN)mOriginal.Limit + 1;
  if (!mOriginal.Base || Bytes < 14 * sizeof (GATE) || Bytes > sizeof (mIdt)) {
    return FALSE;
  }
  CopyMem (mIdt, (VOID *)mOriginal.Base, Bytes);
  if ((Gp->Attributes & 0x9E) != 0x8E || Gp->Selector != AsmReadCs ()) {
    return FALSE;
  }
  PreviousGp = ((UINTN)Gp->High << 32) | ((UINTN)Gp->Middle << 16) | Gp->Low;
  Gp->Low = (UINT16)Handler;
  Gp->Middle = (UINT16)(Handler >> 16);
  Gp->High = (UINT32)(Handler >> 32);
  mPrivate.Base = (UINTN)mIdt;
  mPrivate.Limit = mOriginal.Limit;
  return (BOOLEAN)(PreviousGp != 0);
}

VOID GuardEnter (VOID)
{
  mInterrupts = SaveAndDisableInterrupts ();
  AsmWriteIdtr (&mPrivate);
}

VOID GuardLeave (VOID)
{
  AsmWriteIdtr (&mOriginal);
  SetInterruptState (mInterrupts);
}

BOOLEAN GuardedRead (UINT32 Msr, UINT64 *Out)
{
  BOOLEAN Ok;
  *Out = 0;
  GuardEnter ();
  Ok = ReadSafe (Msr, Out);
  GuardLeave ();
  return Ok;
}

BOOLEAN GuardedOcmbReadCmd (UINT32 InterfaceLow24)
{
  BOOLEAN Ok;
  GuardEnter ();
  Ok = MailboxReadCmdSafe (InterfaceLow24);
  GuardLeave ();
  return Ok;
}

BOOLEAN GuardedMicroWrite (UINT32 Msr, UINT64 Value)
{
  BOOLEAN Ok;
  GuardEnter ();
  Ok = MicroTestWriteSafe (Msr, Value);
  GuardLeave ();
  return Ok;
}
