/** FAT32 logging adapted from c612-p1v2. Never replace a probe capture. */
#include "Test.h"
#include <Library/DevicePathLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/Smbios.h>
#include <Protocol/ShellParameters.h>
#include <Protocol/MpService.h>

STATIC EFI_FILE_PROTOCOL *mLog;
STATIC CHAR16 mName[16];
STATIC CHAR8 mBuffer[8192];
STATIC UINTN mUsed;
STATIC EFI_STATUS mResult;
STATIC BOOLEAN mDirectTrial;

STATIC VOID Drain (VOID)
{
  UINTN Written = mUsed;
  if (mUsed != 0 && !EFI_ERROR (mResult)) {
    mResult = mLog->Write (mLog, &Written, mBuffer);
    if (!EFI_ERROR (mResult) && Written != mUsed) {
      mResult = EFI_DEVICE_ERROR;
    }
  }
  mUsed = 0;
}

VOID Checkpoint (VOID)
{
  Drain ();
  if (!EFI_ERROR (mResult)) {
    mResult = mLog->Flush (mLog);
  }
}

VOID Line (CONST CHAR8 *Format, ...)
{
  CHAR8 Buffer[512];
  VA_LIST Args;
  UINTN Length;

  VA_START (Args, Format);
  Length = AsciiVSPrint (Buffer, sizeof (Buffer), Format, Args);
  VA_END (Args);
  if (Length >= sizeof (Buffer) - 1) {
    mResult = EFI_BAD_BUFFER_SIZE;
    return;
  }
  if (Length + 2 > sizeof (mBuffer) - mUsed) {
    Drain ();
  }
  if (EFI_ERROR (mResult)) {
    return;
  }
  CopyMem (mBuffer + mUsed, Buffer, Length);
  mUsed += Length;
  mBuffer[mUsed++] = '\r';
  mBuffer[mUsed++] = '\n';
}

STATIC BOOLEAN IsFat32 (IN EFI_BLOCK_IO_PROTOCOL *Block)
{
  UINT8 *Sector;
  UINTN Pages;
  UINTN Alignment;
  UINTN Bytes = Block->Media->BlockSize;
  BOOLEAN Fat32;

  if (Bytes < 512 || Bytes > 4096 || (Bytes & (Bytes - 1)) != 0) {
    return FALSE;
  }
  Pages = EFI_SIZE_TO_PAGES (Bytes);
  Alignment = Block->Media->IoAlign;
  Sector = AllocateAlignedPages (Pages, Alignment > EFI_PAGE_SIZE ? Alignment : EFI_PAGE_SIZE);
  if (Sector == NULL) {
    return FALSE;
  }
  Fat32 = (BOOLEAN)(!EFI_ERROR (Block->ReadBlocks (Block, Block->Media->MediaId, 0, Bytes, Sector)) &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 11)) == Bytes &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 17)) == 0 &&
                   ReadUnaligned16 ((CONST UINT16 *)(Sector + 22)) == 0 &&
                   ReadUnaligned32 ((CONST UINT32 *)(Sector + 36)) != 0 &&
                   Sector[510] == 0x55 && Sector[511] == 0xAA);
  FreeAlignedPages (Sector, Pages);
  return Fat32;
}

STATIC EFI_STATUS OpenUsbLog (IN EFI_HANDLE Image)
{
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_DEVICE_PATH_PROTOCOL *Path;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_FILE_PROTOCOL *Root;
  EFI_FILE_PROTOCOL *Existing;
  EFI_STATUS Status;
  BOOLEAN Usb = FALSE;
  UINTN Index;

  Status = gBS->HandleProtocol (Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status) || Loaded->DeviceHandle == NULL) {
    return EFI_UNSUPPORTED;
  }
  if (!EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiDevicePathProtocolGuid, (VOID **)&Path)) &&
      IsDevicePathValid (Path, 0)) {
    for (; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
      if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_USB_DP) {
        Usb = TRUE;
      }
    }
  }
  if (!Usb || EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiBlockIoProtocolGuid, (VOID **)&Block)) ||
      Block->Media == NULL || !Block->Media->MediaPresent || !Block->Media->RemovableMedia || Block->Media->ReadOnly ||
      !IsFat32 (Block) ||
      EFI_ERROR (gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs))) {
    return EFI_UNSUPPORTED;
  }
  Status = Fs->OpenVolume (Fs, &Root);
  if (EFI_ERROR (Status)) {
    return Status;
  }
  Status = EFI_VOLUME_FULL;
  for (Index = 0; Index < 1000; ++Index) {
    UnicodeSPrint (mName, sizeof (mName), L"V4T-%03u.TXT", (UINT32)Index);
    Status = Root->Open (Root, &Existing, mName, EFI_FILE_MODE_READ, 0);
    if (Status == EFI_NOT_FOUND) {
      Status = Root->Open (Root, &mLog, mName,
                           EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
      break;
    }
    if (EFI_ERROR (Status)) {
      break;
    }
    Existing->Close (Existing);
    Status = EFI_VOLUME_FULL;
  }
  Root->Close (Root);
  return Status;
}

#if !FIXTURE
STATIC CONST CHAR8 *SmbiosString (CONST EFI_SMBIOS_TABLE_HEADER *Record, UINT8 Index)
{
  CONST CHAR8 *Value = (CONST CHAR8 *)Record + Record->Length;
  UINTN Left = 4096;
  UINTN Size;

  while (Index != 0 && Left > 0 && *Value != '\0') {
    Size = AsciiStrnLenS (Value, Left);
    if (Size == Left) {
      break;
    }
    if (--Index == 0) {
      return Size <= 96 ? Value : "";
    }
    Value += Size + 1;
    Left -= Size + 1;
  }
  return "";
}



STATIC BOOLEAN Target (VOID)
{
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  EFI_SMBIOS_TABLE_HEADER *Record;
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  EFI_STATUS Status;
  UINTN Total, Enabled, Bsp, I;
  UINT32 Threads = 0;
  UINT32 Bios = 0, Board = 0;
  UINT32 A, B, C, D, Max;
  UINT32 Brand[13] = {0};
  CHAR8 *Model = (CHAR8 *)Brand;
  CONST UINT8 *Bytes;

  AsmCpuid (0, &Max, &B, &C, &D);
  if (Max < 6 || B != 0x756E6547 || D != 0x49656E69 || C != 0x6C65746E) {
    return FALSE;
  }
  AsmCpuid (1, &A, NULL, &C, &D);
  Line ("CPUID signature=%08x virtual=%u", A, (C & BIT31) != 0);
  if (A != 0x406F1 || (C & BIT31) || !(D & BIT5)) {
    return FALSE;
  }
  AsmCpuid (6, NULL, NULL, &C, NULL);
  AsmCpuid (0x80000000, &Max, NULL, NULL, NULL);
  if (!(C & BIT0) || Max < 0x80000007) {
    return FALSE;
  }
  AsmCpuid (0x80000007, NULL, NULL, NULL, &D);
  if (!(D & BIT8)) {
    return FALSE;
  }
  for (I = 0; I < 12; I += 4) {
    AsmCpuid (0x80000002 + (UINT32)I / 4, &Brand[I], &Brand[I+1], &Brand[I+2], &Brand[I+3]);
  }
  while (*Model == ' ') {
    ++Model;
  }
  Line ("CPU %a", Model);
  if (AsciiStrCmp (Model, "Intel(R) Xeon(R) CPU E5-2697A v4 @ 2.60GHz") ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    return FALSE;
  }
  for (I = 0; I < 4096; ++I) {
    Status = Sm->GetNext (Sm, &Handle, NULL, &Record, NULL);
    if (Status == EFI_NOT_FOUND) {
      break;
    }
    if (EFI_ERROR (Status)) {
      return FALSE;
    }
    Bytes = (CONST UINT8 *)Record;
    if (Record->Type == 0) {
      if (Record->Length < 9 || AsciiStrCmp (SmbiosString (Record, Bytes[5]), "F23c")) {
        return FALSE;
      }
      ++Bios;
    } else if (Record->Type == 2) {
      if (Record->Length < 7 || AsciiStrCmp (SmbiosString (Record, Bytes[5]), "X99-UD4P-CF")) {
        return FALSE;
      }
      ++Board;
    }
  }
  if (I == 4096 || Board != 1 || Bios != 1 ||
      EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) || Total != 32 || Enabled != Total ||
      EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) || Bsp >= Total) {
    return FALSE;
  }
  for (I = 0; I < Total; ++I) {
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, I, &Info)) || !(Info.StatusFlag & PROCESSOR_ENABLED_BIT) ||
        ((Info.StatusFlag & PROCESSOR_AS_BSP_BIT) != 0) != (I == Bsp) ||
        Info.Location.Package != 0 || Info.Location.Core >= 16 || Info.Location.Thread >= 2) {
      return FALSE;
    }
    Threads |= 1U << (Info.Location.Core * 2 + Info.Location.Thread);
  }
  Line ("TARGET X99-UD4P-CF F23c BSP=%u topology=%08x", (UINT32)Bsp, Threads);
  return (BOOLEAN)(Threads == MAX_UINT32);
}

STATIC UINT32 SetupProfile (VOID)
{
  EFI_GUID SetupGuid = {0xEC87D643,0xEBA4,0x4BB5,{0xA1,0xE5,0x3F,0x3E,0x36,0xB2,0x0D,0xA9}};
  STATIC UINT8 Data[0x4EC];
  UINTN Size = sizeof (Data), I;
  UINT16 Actual;
  UINT64 Table[2] = {0, 0};
  if (gRT->GetVariable (L"Setup", &SetupGuid, NULL, &Size, Data) != EFI_SUCCESS || Size != sizeof (Data) ||
      Data[0x54] != 2 || Data[0xCA] != 0 || ReadUnaligned16 ((UINT16 *)&Data[0x34]) != 0 ||
      ReadUnaligned32 ((UINT32 *)&Data[0x3A]) != 0x7D2) {
    return FALSE;
  }
  for (I = 0; I < 16; ++I) {
    Actual = ReadUnaligned16 ((UINT16 *)&Data[0x55 + I * 2]);
    if (Actual > 0xFF) {
      Line ("SETUP invalid row=%u ratio=%u", (UINT32)I+1, Actual);
      return 0;
    }
    Table[I/8] |= (UINT64)Actual << (8 * (I%8));
  }
  return Profile (Table[0], Table[1]);
}

#endif

STATIC BOOLEAN Confirm (VOID)
{
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = gST->ConIn;
  EFI_INPUT_KEY Key;
  EFI_STATUS Status;
  UINTN I, Pos = 0;
  CONST CHAR16 *Code = L"TEST";
  if (In == NULL || gST->ConOut == NULL || EFI_ERROR (In->Reset (In, FALSE))) {
    return FALSE;
  }
  if (!Print (L"Inspection complete. Press Enter or wait 30 seconds to save and exit.\r\n"
              L"Optional MSR 1AC bit 63 test. A hang may require a cold power cycle.\r\n"
              L"Type TEST in uppercase to start immediately. No Enter needed.\r\n")) {
    return FALSE;
  }
  for (I = 0; I < 3000; ++I) {
    Status = In->ReadKeyStroke (In, &Key);
    if (Status == EFI_NOT_READY) {
      if (EFI_ERROR (gBS->Stall (10000))) {
        break;
      }
      continue;
    }
    if (Status != EFI_SUCCESS || Key.ScanCode != SCAN_NULL || Key.UnicodeChar != Code[Pos]) {
      return FALSE;
    }
    Print (L"%c", Key.UnicodeChar);
    if (!Code[++Pos]) {
      Print (L"\r\n");
      return TRUE;
    }
  }
  return FALSE;
}

#if !FIXTURE
STATIC EFI_STATUS Execute (EFI_HANDLE Image)
{
  EFI_SHELL_PARAMETERS_PROTOCOL *Shell;
  BOOLEAN Direct, Armed = FALSE, Ready;
  UINT32 Expected;
  STATIC SAMPLE Start, End, Post, PostEnd;
  STATIC TRIAL T;
  UINTN I;
  CHAR8 Name[16];
  Direct = EFI_ERROR (gBS->HandleProtocol (Image, &gEfiShellParametersProtocolGuid, (VOID **)&Shell));
  if (!Direct && Shell->Argc > 1) {
    if (Shell->Argc != 2 || Shell->Argv == NULL || Shell->Argv[1] == NULL ||
        StrCmp (Shell->Argv[1], L"--test-selector")) {
      Print (L"Usage: V4TurboTest.efi [--test-selector]\r\n");
      return EFI_INVALID_PARAMETER;
    }
    Armed = TRUE;
  }
  Line ("MODE %a", Direct ? "usb" : (Armed ? "requested" : "inspect"));
  if (!Target () || !GuardInit ()) {
    Line ("STOP identity/topology/guard mismatch");
    Print (L"Unsupported CPU, board, firmware, topology or guard. No writes.\r\n");
    return EFI_UNSUPPORTED;
  }
  Expected = SetupProfile ();
  Ready = Baseline (&Start, &End, Expected);
  LogSample ("BASE_START", &Start, NULL);
  LogSample ("BASE_END", &End, &Start);
  Line ("GATE setup=%u ready=%u profile=%u live=%u", Expected != 0, Ready, Expected,
        Profile (End.Ad, End.Ae));
  Checkpoint ();
  if (EFI_ERROR (mResult)) {
    return mResult;
  }
  Print (L"16-core profile %ux | ucode %08x | %a | %s\r\n", Expected, (UINT32)(End.Revision >> 32), Ready ? "READY" : "BLOCKED", mName);
  if ((!Direct && !Armed) || !Ready || !Confirm ()) {
    Line ("NO_WRITE ready=%u requested=%u", Ready, Armed);
    Print (L"No MSR writes.\r\n");
    return Armed ? EFI_ABORTED : EFI_SUCCESS;
  }
  Line ("CONFIRMED TEST 1AC[63] only. Missing END means state unknown.");
  Checkpoint ();
  if (EFI_ERROR (mResult) || !GuardInit ()) {
    return EFI_DEVICE_ERROR;
  }
  RunTrial (&T, Expected);
  mDirectTrial = (BOOLEAN)(Direct && T.Attempt);
  LogSample ("BEFORE", &T.Before, NULL);
  if (!T.Attempt) {
    Line ("NO_WRITE preflight changed");
    Print (L"State changed. No MSR writes.\r\n");
    return EFI_ABORTED;
  }
  LogTrace (&T);
  for (I = 0; I < T.WindowCount; ++I) {
    AsciiSPrint (Name, sizeof (Name), "WINDOW%u", (UINT32)I + 1);
    LogSample (Name, &T.During[I], I ? &T.During[I-1] : &T.Before);
  }
  LogSample ("FINAL", &T.Final, NULL);
  Line ("RESULT outcome=%a write_ok=%u restore_attempt=%u restore_ok=%u verified=%u",
        T.Outcome, T.WriteOk, T.RestoreAttempt, T.RestoreOk, T.Verified);
  if (T.Verified) {
    Baseline (&Post, &PostEnd, Expected);
    LogSample ("POST_START", &Post, NULL);
    LogSample ("POST_END", &PostEnd, &Post);
    T.Verified = (BOOLEAN)(Eligible (&Post, Expected) && Eligible (&PostEnd, Expected));
  }
  Line ("RESTORATION verified=%u", T.Verified);
  Print (L"Selector result: %a.\r\n", T.Outcome);
  if (!T.Verified || (T.RestoreAttempt && !T.RestoreOk)) {
    Print (L"WARNING: Recovery uncertain. Power off fully before booting an OS.\r\n");
    return EFI_DEVICE_ERROR;
  }
  Print (L"Original selector and ratio registers verified.\r\n");
  return (AsciiStrCmp (T.Outcome, "held") == 0 || AsciiStrCmp (T.Outcome, "clear_immediately") == 0 ||
          AsciiStrCmp (T.Outcome, "selector_changed") == 0) ? EFI_SUCCESS : EFI_DEVICE_ERROR;
}
#endif

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status, Close;
  EFI_TIME Time;
  Print (L"V4TurboTest 1.5 | UD4P F23c | 1 second | 250 us selector and SMI timing\r\n");
  Status = OpenUsbLog (Image);
  if (EFI_ERROR (Status)) {
    Print (L"Writable removable FAT32 USB required. No MSR writes. (%r)\r\n", Status);
    return Status;
  }
  Line ("V4TURBOTEST version=1.5 fixture=%u file=%s", FIXTURE, mName);
  if (!EFI_ERROR (gRT->GetTime (&Time, NULL))) {
    Line ("RTC %04u-%02u-%02uT%02u:%02u:%02u", Time.Year, Time.Month, Time.Day, Time.Hour, Time.Minute, Time.Second);
  }
#if FIXTURE
  {
    UINT32 B, C, D;
    AsmCpuid (0x40000000, NULL, &B, &C, &D);
    Status = (B == 0x54474354 && C == 0x43544743 && D == 0x47435447 && SelfTests ()) ?
      EFI_SUCCESS : EFI_ABORTED;
    if (!EFI_ERROR (Status)) {
      Line ("INPUT confirmed=%u", Confirm ());
    }
  }
#else
  Status = Execute (Image);
#endif
  Line ("END V4TURBOTEST status=%r", Status);
  Checkpoint ();
  Close = mLog->Close (mLog);
  if (EFI_ERROR (mResult) || EFI_ERROR (Close)) {
    Print (L"Log incomplete. Write %r close %r.\r\n", mResult, Close);
    Status = EFI_DEVICE_ERROR;
  } else {
    Print (L"Saved %s on the launching USB.\r\n", mName);
  }
  if (mDirectTrial) {
    Print (L"Trial finished. Power off now. Returning to firmware in 30 seconds.\r\n");
    gBS->Stall (30000000);
  }
  return Status;
}
