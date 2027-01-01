// Read existing UEFI boot options. Only the virtual build can stage a new
// permutation or BootNext. No boot entry, path or executable is ever created.
#define MAX_BOOT_ROWS 96
typedef struct {
  UINT16 Number;
  CHAR8 Label[64];
} BOOT_ROW;
STATIC BOOT_ROW mBootRows[MAX_BOOT_ROWS];
STATIC UINT16 mOrder[MAX_BOOT_ROWS], mSavedOrder[MAX_BOOT_ROWS];
STATIC UINTN mBootCount, mBootIndex, mBootFirst;
STATIC UINT32 mSavedNext, mNext;
STATIC BOOLEAN mBootLoaded, mBootOpen;

STATIC BOOLEAN
BootChanges (VOID)
{
  return (BOOLEAN)(mBootLoaded && (mSavedNext != mNext ||
    CompareMem (mOrder, mSavedOrder, mBootCount * sizeof (UINT16)) != 0));
}

STATIC VOID
DiscardBoot (VOID)
{
  CopyMem (mOrder, mSavedOrder, sizeof (mOrder));
  mNext = mSavedNext;
}

STATIC EFI_STATUS
ReadBootState (UINT16 *Order, UINTN *Count, UINT32 *Next)
{
  EFI_GUID Guid = EFI_GLOBAL_VARIABLE;
  UINTN Bytes = MAX_BOOT_ROWS * sizeof (UINT16);
  UINT16 One;
  EFI_STATUS S = gRT->GetVariable (L"BootOrder", &Guid, NULL, &Bytes, Order);
  if (EFI_ERROR (S) || Bytes == 0 || Bytes % 2) return EFI_NOT_FOUND;
  *Count = Bytes/2;
  for (UINTN I = 0; I < *Count; I++)
    for (UINTN J = 0; J < I; J++) if (Order[I] == Order[J]) return EFI_INVALID_PARAMETER;
  Bytes = sizeof (One);
  S = gRT->GetVariable (L"BootNext", &Guid, NULL, &Bytes, &One);
  if (S == EFI_NOT_FOUND) *Next = MAX_UINT32;
  else if (EFI_ERROR (S) || Bytes != sizeof (One)) return EFI_INVALID_PARAMETER;
  else *Next = One;
  return EFI_SUCCESS;
}

STATIC VOID
OpenBoot (VOID)
{
  EFI_GUID Guid = EFI_GLOBAL_VARIABLE;
  STATIC UINT8 Data[4096];
  if (!BootChanges ()) {
    mBootLoaded = FALSE;
    if (EFI_ERROR (ReadBootState (mSavedOrder, &mBootCount, &mSavedNext))) {
      SetToast (COL_WARN_TX, "No readable UEFI BootOrder. Check the Dell boot list.");
      return;
    }
    for (UINTN I = 0; I < mBootCount; I++) {
      CHAR16 Key[12];
      UINTN Size = sizeof (Data);
      BOOT_ROW *Row = &mBootRows[I];
      Row->Number = mSavedOrder[I];
      Row->Label[0] = 0;
      UnicodeSPrint (Key, sizeof (Key), L"Boot%04X", (UINT32)Row->Number);
      if (!EFI_ERROR (gRT->GetVariable (Key, &Guid, NULL, &Size, Data)) && Size >= 8) {
        UINTN J;
        for (J = 0; J+1 < sizeof (Row->Label) && 8+J*2 <= Size; J++) {
          UINT16 C = ReadUnaligned16 ((UINT16 *)(Data+6+J*2));
          if (!C) break;
          Row->Label[J] = C >= 32 && C <= 126 ? (CHAR8)C : '?';
        }
        Row->Label[J] = 0;
      }
      if (!Row->Label[0]) AsciiStrCpyS (Row->Label, sizeof (Row->Label), "Description unavailable");
    }
    DiscardBoot ();
    mBootIndex = mBootFirst = 0;
    mBootLoaded = TRUE;
  }
  mBootOpen = TRUE;
  gNeedsRedraw = TRUE;
  LogEvent ("BOOT_MENU entries=%u\r\n", (UINT32)mBootCount);
}

STATIC EFI_STATUS
CheckBootSource (VOID)
{
  UINT16 Order[MAX_BOOT_ROWS];
  UINT32 Next;
  UINTN Count;
  if (!BootChanges ()) return EFI_SUCCESS;
  if (EFI_ERROR (ReadBootState (Order, &Count, &Next)) || Count != mBootCount ||
      Next != mSavedNext || CompareMem (Order,mSavedOrder,Count*2)) return EFI_MEDIA_CHANGED;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
CommitBoot (VOID)
{
  if (!BootChanges ()) return EFI_SUCCESS;
#if T5810_OVMF_MOCK_BUILD
  EFI_GUID Guid = EFI_GLOBAL_VARIABLE;
  UINT32 Attr = EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS;
  UINT16 Value = (UINT16)mNext;
  UINT16 Readback[MAX_BOOT_ROWS];
  UINT32 Next;
  UINTN Count;
  EFI_STATUS S;
  if (!T5810CanWriteNvram (&gCaps, NULL)) return EFI_WRITE_PROTECTED;
  if (CompareMem (mOrder, mSavedOrder, mBootCount*2) != 0) {
    S = gRT->SetVariable (L"BootOrder", &Guid, Attr, mBootCount*2, mOrder);
    if (EFI_ERROR (S)) return S;
    CopyMem (mSavedOrder, mOrder, mBootCount*2);
  }
  if (mNext != mSavedNext) {
    S = gRT->SetVariable (L"BootNext", &Guid, Attr,
        mNext == MAX_UINT32 ? 0 : sizeof (Value), mNext == MAX_UINT32 ? NULL : &Value);
    if (EFI_ERROR (S)) return S;
  }
  if (EFI_ERROR (ReadBootState (Readback,&Count,&Next)) || Count != mBootCount ||
      CompareMem (Readback,mOrder,Count*2) || Next != mNext) {
    mBootLoaded = FALSE;
    return EFI_DEVICE_ERROR;
  }
  mSavedNext = mNext;
  LogEvent ("BOOT_MENU verified=1\r\n");
  return EFI_SUCCESS;
#else
  return EFI_WRITE_PROTECTED;
#endif
}

STATIC VOID
BootKey (UINT16 Scan, CHAR16 Ch)
{
  (VOID)Ch;
  gNeedsRedraw = TRUE;
  if (Scan == SCAN_ESC || Scan == SCAN_F11 || Scan == SCAN_F10) {
    mBootOpen = FALSE;
    if (Scan == SCAN_F10) SwitchTab (TAB_SAVE);
    return;
  }
  if (Scan == SCAN_UP && mBootIndex) mBootIndex--;
  else if (Scan == SCAN_DOWN && mBootIndex+1 < mBootCount) mBootIndex++;
#if T5810_OVMF_MOCK_BUILD
  else if (Ch == CHAR_CARRIAGE_RETURN) {
    mNext = mNext == mOrder[mBootIndex] ? MAX_UINT32 : mOrder[mBootIndex];
    LogEvent ("BOOT_MENU next=%u\r\n", mNext);
  } else if (Scan == SCAN_F5) {
    DiscardBoot ();
    LogEvent ("BOOT_MENU reset\r\n");
  } else {
    UINTN At = mBootIndex;
    if ((Ch == L'+' || Ch == L'=') && At) At--;
    else if (Ch == L'-' && At+1 < mBootCount) At++;
    if (At != mBootIndex) {
      UINT16 N = mOrder[At];
      mOrder[At] = mOrder[mBootIndex];
      mOrder[mBootIndex] = N;
      mBootIndex = At;
      LogEvent ("BOOT_MENU moved=%u\r\n", (UINT32)At);
    }
  }
#endif
}
