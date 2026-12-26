/** V4DeepSweep 1.0 — FAT32 USB logger, target identification, and tiered confirmation flow. */
#include "Probe.h"
#include <Library/DevicePathLib.h>
#include <Library/UefiLib.h>
#include <Protocol/BlockIo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/Smbios.h>
#include <Protocol/ShellParameters.h>
#include <PiDxe.h>
#include <Protocol/MpService.h>

STATIC EFI_FILE_PROTOCOL *mLog;
STATIC CHAR16 mName[16];
STATIC CHAR8 mBuffer[8192];
STATIC UINTN mUsed;
STATIC EFI_STATUS mResult;
STATIC BOOLEAN mDirectRun;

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
  UINTN Pages, Alignment;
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
    UnicodeSPrint (mName, sizeof (mName), L"V4D-%03u.TXT", (UINT32)Index);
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

STATIC CONST CHAR8 *SmbiosString (CONST EFI_SMBIOS_TABLE_HEADER *Record, UINT8 Index)
{
  CONST CHAR8 *Value = (CONST CHAR8 *)Record + Record->Length;
  UINTN Left = 4096, Size;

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

STATIC VOID IdentifyPlatform (SWEEP_CTX *Ctx)
{
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_HANDLE Handle = SMBIOS_HANDLE_PI_RESERVED;
  EFI_SMBIOS_TABLE_HEADER *Record;
  EFI_MP_SERVICES_PROTOCOL *Mp;
  UINTN Total = 0, Enabled = 0, Bsp = 0, I;
  UINT32 A = 0, B = 0, C = 0, D = 0, Max = 0;
  UINT32 Brand[13] = {0};
  CHAR8 *Model = (CHAR8 *)Brand;
  BOOLEAN BoardUd4p = FALSE, BiosF23c = FALSE;

  AsmCpuid (0, &Max, &B, &C, &D);
  Ctx->IsIntel = (BOOLEAN)(Max >= 6 && B == 0x756E6547U && D == 0x49656E69U && C == 0x6C65746EU);
  AsmCpuid (1, &A, &B, &C, &D);
  Ctx->Signature = A;
  Ctx->IsVirtual = (BOOLEAN)((C & BIT31) != 0);
  Ctx->IsGrantley = (BOOLEAN)(Ctx->IsIntel && !Ctx->IsVirtual && (D & BIT5) != 0 &&
                              (A == V4_SIGNATURE || A == V4_A0_SIG || A == V3_SIGNATURE || A == V3_A0_SIG));
  Line ("CPUID intel=%u sig=%08x virtual=%u msr=%u grantley=%u",
        Ctx->IsIntel, A, Ctx->IsVirtual, (D & BIT5) != 0, Ctx->IsGrantley);

  AsmCpuid (0x80000000, &Max, NULL, NULL, NULL);
  if (Max >= 0x80000004) {
    for (I = 0; I < 12; I += 4) {
      AsmCpuid (0x80000002 + (UINT32)(I / 4), &Brand[I], &Brand[I + 1], &Brand[I + 2], &Brand[I + 3]);
    }
    while (*Model == ' ') {
      ++Model;
    }
    Line ("CPU_BRAND %a", Model);
  }

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    for (I = 0; I < 4096; ++I) {
      EFI_STATUS St = Sm->GetNext (Sm, &Handle, NULL, &Record, NULL);
      CONST UINT8 *Bytes;
      if (St == EFI_NOT_FOUND || EFI_ERROR (St)) {
        break;
      }
      Bytes = (CONST UINT8 *)Record;
      if (Record->Type == 0 && Record->Length >= 9) {
        CONST CHAR8 *Ver = SmbiosString (Record, Bytes[5]);
        Line ("SMBIOS_BIOS vendor=%a version=%a", SmbiosString (Record, Bytes[4]), Ver);
        if (AsciiStrCmp (Ver, "F23c") == 0) {
          BiosF23c = TRUE;
        }
      } else if (Record->Type == 2 && Record->Length >= 7) {
        CONST CHAR8 *Prod = SmbiosString (Record, Bytes[5]);
        Line ("SMBIOS_BOARD mfg=%a product=%a", SmbiosString (Record, Bytes[4]), Prod);
        if (AsciiStrCmp (Prod, "X99-UD4P-CF") == 0) {
          BoardUd4p = TRUE;
        }
      }
    }
  }
  Ctx->IsUd4pF23c = (BOOLEAN)(BoardUd4p && BiosF23c);
  Ctx->IsUd4pV4 = (BOOLEAN)(Ctx->IsUd4pF23c && Ctx->IsGrantley && Ctx->Signature == V4_SIGNATURE);

  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) &&
      !EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) &&
      !EFI_ERROR (Mp->WhoAmI (Mp, &Bsp))) {
    Line ("MP total=%u enabled=%u bsp=%u ud4p_f23c=%u ud4p_v4=%u",
          (UINT32)Total, (UINT32)Enabled, (UINT32)Bsp, Ctx->IsUd4pF23c, Ctx->IsUd4pV4);
  }
  Checkpoint ();
}

STATIC RUN_LEVEL PromptConfirm (BOOLEAN AllowFull)
{
  EFI_SIMPLE_TEXT_INPUT_PROTOCOL *In = gST->ConIn;
  EFI_INPUT_KEY Key;
  EFI_STATUS Status;
  UINTN I, Pos = 0;
  CHAR16 Buf[5] = {0};

  if (In == NULL || gST->ConOut == NULL || EFI_ERROR (In->Reset (In, FALSE))) {
    return RUN_INSPECT;
  }
  Print (L"Read-only baseline + PEI HOB + SMBus captured. Press Enter or wait 30s to exit.\r\n");
  Print (L"Type TEST (uppercase) for read-only mailboxes (MSR 0x150, B2P 0x05/87, VCU).\r\n");
  if (AllowFull) {
    Print (L"Type FULL (uppercase) for mailboxes + reversible micro-tests (M1 1AC, M2 1AE, M3 -10mV).\r\n");
  }
  Print (L"No Enter needed.\r\n");

  for (I = 0; I < 3000; ++I) {
    Status = In->ReadKeyStroke (In, &Key);
    if (Status == EFI_NOT_READY) {
      if (EFI_ERROR (gBS->Stall (10000))) {
        break;
      }
      continue;
    }
    if (Status != EFI_SUCCESS || Key.ScanCode != SCAN_NULL) {
      return RUN_INSPECT;
    }
    Buf[Pos] = Key.UnicodeChar;
    Buf[Pos + 1] = 0;
    if (StrnCmp (Buf, L"TEST", Pos + 1) != 0 && (!AllowFull || StrnCmp (Buf, L"FULL", Pos + 1) != 0)) {
      return RUN_INSPECT;
    }
    Print (L"%c", Key.UnicodeChar);
    if (++Pos == 4) {
      Print (L"\r\n");
      if (StrCmp (Buf, L"TEST") == 0) {
        return RUN_MAILBOXES;
      }
      if (AllowFull && StrCmp (Buf, L"FULL") == 0) {
        return RUN_FULL;
      }
      return RUN_INSPECT;
    }
  }
  return RUN_INSPECT;
}

#if !FIXTURE
STATIC EFI_STATUS Execute (EFI_HANDLE Image)
{
  EFI_SHELL_PARAMETERS_PROTOCOL *Shell;
  BOOLEAN Direct;
  RUN_LEVEL Requested = RUN_INSPECT;
  RUN_LEVEL Confirmed = RUN_INSPECT;
  SWEEP_CTX Ctx;

  ZeroMem (&Ctx, sizeof (Ctx));
  Direct = EFI_ERROR (gBS->HandleProtocol (Image, &gEfiShellParametersProtocolGuid, (VOID **)&Shell));
  if (!Direct && Shell->Argc > 1) {
    if (Shell->Argc == 2 && Shell->Argv != NULL && Shell->Argv[1] != NULL &&
        StrCmp (Shell->Argv[1], L"--mailboxes") == 0) {
      Requested = RUN_MAILBOXES;
    } else if (Shell->Argc == 2 && Shell->Argv != NULL && Shell->Argv[1] != NULL &&
               StrCmp (Shell->Argv[1], L"--active") == 0) {
      Requested = RUN_FULL;
    } else {
      Print (L"Usage: V4DeepSweep.efi [--mailboxes | --active]\r\n");
      return EFI_INVALID_PARAMETER;
    }
  }
  Line ("MODE direct=%u requested=%u", Direct, (UINT32)Requested);

  IdentifyPlatform (&Ctx);
  if (!Ctx.IsGrantley || !GuardInit ()) {
    Line ("STOP non_grantley_or_guard_failed grantley=%u", Ctx.IsGrantley);
    Print (L"Unsupported CPU or IDT guard failed. No writes.\r\n");
    return EFI_UNSUPPORTED;
  }

  /* Phase A: 100% Read-Only Baseline (MSR + PCI + PEI/F23c HOBs + SMBus + PM Clock) */
  ProbeMsrsBaseline (&Ctx);
  ProbePlatformReadOnly (&Ctx);
  ProbeHandoffHobs (&Ctx);
  ProbeSmbusReadOnly (&Ctx);
  MeasurePmClock (&Ctx);
  if (EFI_ERROR (mResult)) {
    return mResult;
  }

  Print (L"CPU %08x | ucode %08x | 61E=%a | %s\r\n",
         Ctx.Signature, Ctx.Microcode, Ctx.Dxe61EValid ? "READ" : "GP", mName);

  if (Direct) {
    Confirmed = PromptConfirm (Ctx.IsUd4pV4);
  } else if (Requested != RUN_INSPECT) {
    Confirmed = PromptConfirm ((BOOLEAN)(Requested == RUN_FULL && Ctx.IsUd4pV4));
    if (Confirmed > Requested) {
      Confirmed = Requested;
    }
  }

  if (Confirmed == RUN_INSPECT) {
    Line ("NO_ACTIVE_PROBES requested=%u", (UINT32)Requested);
    Print (L"Read-only baseline saved. No mailbox or MSR writes.\r\n");
    return Requested != RUN_INSPECT ? EFI_ABORTED : EFI_SUCCESS;
  }

  if (!GuardInit ()) {
    return EFI_DEVICE_ERROR;
  }
  Line ("CONFIRMED level=%u (%a)", (UINT32)Confirmed, Confirmed == RUN_FULL ? "FULL" : "TEST");
  Checkpoint ();

  /* Phase B: Read-Only Mailboxes (MSR 0x150 read opcodes, B2P 0x05/0x87, VCU Open/Close) */
  RunOcmbReadSweep (&Ctx);
  RunB2pReadSweep (&Ctx);
  RunVcuReadSweep (&Ctx);

  /* Phase C: Optional Reversible Micro-Tests (UD4P F23c 406F1 FULL only) */
  if (Confirmed == RUN_FULL && Ctx.IsUd4pV4) {
    RunReversibleMicroTests (&Ctx);
  }

  mDirectRun = Direct;
  Print (L"V4DeepSweep active queries complete.\r\n");
  return EFI_SUCCESS;
}
#endif

EFI_STATUS EFIAPI UefiMain (EFI_HANDLE Image, EFI_SYSTEM_TABLE *SystemTable)
{
  EFI_STATUS Status, Close;
  EFI_TIME Time;

  Print (L"V4DeepSweep 1.0 | Broadwell-EP / Grantley Deep Recon & 3-Mailbox Suite\r\n");
  Status = OpenUsbLog (Image);
  if (EFI_ERROR (Status)) {
    Print (L"Writable removable FAT32 USB required. (%r)\r\n", Status);
    return Status;
  }
  Line ("V4DEEPSWEEP version=1.0 fixture=%u file=%s", FIXTURE, mName);
  if (!EFI_ERROR (gRT->GetTime (&Time, NULL))) {
    Line ("RTC %04u-%02u-%02uT%02u:%02u:%02u", Time.Year, Time.Month, Time.Day, Time.Hour, Time.Minute, Time.Second);
  }

#if FIXTURE
  {
    UINT32 B = 0, C = 0, D = 0;
    SWEEP_CTX Ctx;
    ZeroMem (&Ctx, sizeof (Ctx));
    AsmCpuid (0x40000000, NULL, &B, &C, &D);
    if (B == 0x54474354U && C == 0x43544743U && D == 0x47435447U && RunSelfTests ()) {
      ProbeHandoffHobs (&Ctx);
      Line ("INPUT level=%u", (UINT32)PromptConfirm (TRUE));
      Status = EFI_SUCCESS;
    } else {
      Status = EFI_ABORTED;
    }
  }
#else
  Status = Execute (Image);
#endif

  Line ("END V4DEEPSWEEP status=%r", Status);
  Checkpoint ();
  Close = mLog->Close (mLog);
  if (EFI_ERROR (mResult) || EFI_ERROR (Close)) {
    Print (L"Log incomplete. Write %r close %r.\r\n", mResult, Close);
    Status = EFI_DEVICE_ERROR;
  } else {
    Print (L"Saved %s on launching USB.\r\n", mName);
  }
  if (mDirectRun) {
    Print (L"Sweep complete. Returning to firmware in 15 seconds.\r\n");
    gBS->Stall (15000000);
  }
  return Status;
}
