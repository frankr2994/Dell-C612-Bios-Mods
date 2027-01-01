/** @file
  OVMF-only automated verification harness for T5810ModInitDxe.efi.

  Installs synthetic AMI_POST_MANAGER_PROTOCOL, SimpleTextInputEx,
  EFI_S3_SAVE_STATE_PROTOCOL recorder, mock PCIe ExtCap 0x0015 GPU, and mock
  GUI PE32 provider, loads T5810ModInitDxe.efi via LoadImage/StartImage,
  executes the scenario selected by \SCENARIO.TXT on the ESP, and writes
  structured PASS/FAIL results to \T5810P4.log.
**/

#include <Uefi.h>
#include <Pi/PiFirmwareVolume.h>
#include <Pi/PiFirmwareFile.h>
#include <Protocol/FirmwareVolume2.h>
#include <Pi/PiS3BootScript.h>
#include <Guid/EventGroup.h>
#include <Guid/FileInfo.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/S3SaveState.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/SimpleTextInEx.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <T5810DxeInternal.h>

STATIC EFI_GUID  mAmiPostMgrGuid     = T5810_AMI_POST_MANAGER_PROTOCOL_GUID;
STATIC EFI_GUID  mDxeStatusGuid      = T5810_DXE_STATUS_PROTOCOL_GUID;
STATIC EFI_GUID  mMockPciExtCapGuid  = T5810_MOCK_PCI_EXTCAP_GUID;
STATIC EFI_GUID  mMockGuiProvGuid    = T5810_MOCK_GUI_PROVIDER_GUID;
STATIC EFI_GUID  mStubGuiRanGuid     = {
  0x5810C612, 0xA340, 0x4B2E, { 0x91, 0x58, 0x10, 0xD3, 0x11, 0xC6, 0x12, 0x12 }
};

// ---------------------------------------------------------------------------
// ESP Logging Buffer
// ---------------------------------------------------------------------------
#define LOG_BUF_CAP  32768U

STATIC CHAR8   mLogBuf[LOG_BUF_CAP];
STATIC UINTN   mLogLen    = 0;
STATIC UINT32  mPassCount = 0;
STATIC UINT32  mFailCount = 0;

STATIC
VOID
LogAppend (
  IN CONST CHAR8  *Text
  )
{
  UINTN  Len;

  if (Text == NULL) {
    return;
  }
  Len = AsciiStrLen (Text);
  if (mLogLen + Len >= LOG_BUF_CAP - 1U) {
    Len = (LOG_BUF_CAP - 1U) - mLogLen;
  }
  if (Len > 0U) {
    CopyMem (mLogBuf + mLogLen, Text, Len);
    mLogLen          += Len;
    mLogBuf[mLogLen]  = '\0';
  }
}

STATIC
VOID
EFIAPI
LogFmt (
  IN CONST CHAR8  *Fmt,
  ...
  )
{
  VA_LIST  Args;
  CHAR8    Line[256];

  VA_START (Args, Fmt);
  AsciiVSPrint (Line, sizeof (Line), Fmt, Args);
  VA_END (Args);
  LogAppend (Line);
  AsciiPrint ("%a", Line);
}

STATIC
VOID
Check (
  IN BOOLEAN      Cond,
  IN CONST CHAR8  *Name,
  IN CONST CHAR8  *Detail
  )
{
  if (Cond) {
    mPassCount++;
    LogFmt ("PASS | %-34a | %a\n", Name, Detail);
  } else {
    mFailCount++;
    LogFmt ("FAIL | %-34a | %a\n", Name, Detail);
  }
}

// ---------------------------------------------------------------------------
// Mock EFI_S3_SAVE_STATE_PROTOCOL Recorder
// ---------------------------------------------------------------------------
typedef struct {
  UINT32                TotalWrites;
  UINT32                InfoCount;
  UINT32                MemWriteCount;
  UINT64                MemWriteAddrs[8];
  UINT32                MemWriteVals[8];
  UINT32                PciWriteCount;
  UINT32                DispatchCount;
  UINT32                Dispatch2Count;
  EFI_PHYSICAL_ADDRESS  LastDispatchAddr;
  UINT64                LastPciAddr;
  UINT32                LastPciVal;
} MOCK_S3_RECORDER;

STATIC MOCK_S3_RECORDER            mS3Rec;
STATIC EFI_S3_SAVE_STATE_PROTOCOL  mMockS3Proto;

STATIC
EFI_STATUS
EFIAPI
MockS3Write (
  IN CONST EFI_S3_SAVE_STATE_PROTOCOL  *This,
  IN       UINTN                       OpCode,
  ...
  )
{
  VA_LIST  Args;

  (VOID)This;
  mS3Rec.TotalWrites++;
  VA_START (Args, OpCode);

  switch (OpCode) {
    case EFI_BOOT_SCRIPT_INFORMATION_OPCODE:
      mS3Rec.InfoCount++;
      break;
    case EFI_BOOT_SCRIPT_MEM_WRITE_OPCODE:
    {
      UINTN   Width;
      UINT64  Addr;
      UINTN   Count;
      UINT32  *ValPtr;

      Width  = VA_ARG (Args, UINTN);
      Addr   = VA_ARG (Args, UINT64);
      Count  = VA_ARG (Args, UINTN);
      ValPtr = VA_ARG (Args, UINT32 *);
      (VOID)Width;
      (VOID)Count;
      if (mS3Rec.MemWriteCount < 8U) {
        mS3Rec.MemWriteAddrs[mS3Rec.MemWriteCount] = Addr;
        mS3Rec.MemWriteVals[mS3Rec.MemWriteCount]  = (ValPtr != NULL) ? *ValPtr : 0U;
      }
      mS3Rec.MemWriteCount++;
      break;
    }
    case EFI_BOOT_SCRIPT_PCI_CONFIG_WRITE_OPCODE:
    {
      UINTN   Width;
      UINT64  Addr;
      UINTN   Count;
      UINT32  *ValPtr;

      Width  = VA_ARG (Args, UINTN);
      Addr   = VA_ARG (Args, UINT64);
      Count  = VA_ARG (Args, UINTN);
      ValPtr = VA_ARG (Args, UINT32 *);
      (VOID)Width;
      (VOID)Count;
      mS3Rec.PciWriteCount++;
      mS3Rec.LastPciAddr = Addr;
      mS3Rec.LastPciVal  = (ValPtr != NULL) ? *ValPtr : 0U;
      break;
    }
    case EFI_BOOT_SCRIPT_DISPATCH_OPCODE:
      mS3Rec.DispatchCount++;
      mS3Rec.LastDispatchAddr = VA_ARG (Args, EFI_PHYSICAL_ADDRESS);
      break;
    case EFI_BOOT_SCRIPT_DISPATCH_2_OPCODE:
      mS3Rec.Dispatch2Count++;
      break;
    default:
      break;
  }

  VA_END (Args);
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockS3Insert (
  IN CONST EFI_S3_SAVE_STATE_PROTOCOL  *This,
  IN       BOOLEAN                     BeforeOrAfter,
  IN OUT   EFI_S3_BOOT_SCRIPT_POSITION *Position OPTIONAL,
  IN       UINTN                       OpCode,
  ...
  )
{
  (VOID)This;
  (VOID)BeforeOrAfter;
  (VOID)Position;
  (VOID)OpCode;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockS3Label (
  IN CONST EFI_S3_SAVE_STATE_PROTOCOL  *This,
  IN       BOOLEAN                     BeforeOrAfter,
  IN       BOOLEAN                     CreateIfNotFound,
  IN OUT   EFI_S3_BOOT_SCRIPT_POSITION *Position OPTIONAL,
  IN CONST CHAR8                       *Label
  )
{
  (VOID)This;
  (VOID)BeforeOrAfter;
  (VOID)CreateIfNotFound;
  (VOID)Position;
  (VOID)Label;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockS3Compare (
  IN CONST EFI_S3_SAVE_STATE_PROTOCOL  *This,
  IN       EFI_S3_BOOT_SCRIPT_POSITION Position1,
  IN       EFI_S3_BOOT_SCRIPT_POSITION Position2,
  OUT      UINTN                       *RelativePosition
  )
{
  (VOID)This;
  (VOID)Position1;
  (VOID)Position2;
  if (RelativePosition != NULL) {
    *RelativePosition = 0;
  }
  return EFI_SUCCESS;
}

STATIC
VOID
InstallMockS3SaveState (
  VOID
  )
{
  EFI_HANDLE                  Handle;
  EFI_S3_SAVE_STATE_PROTOCOL  *Existing;

  ZeroMem (&mS3Rec, sizeof (mS3Rec));
  mMockS3Proto.Write   = MockS3Write;
  mMockS3Proto.Insert  = MockS3Insert;
  mMockS3Proto.Label   = MockS3Label;
  mMockS3Proto.Compare = MockS3Compare;

  Existing = NULL;
  if (!EFI_ERROR (gBS->LocateProtocol (&gEfiS3SaveStateProtocolGuid, NULL, (VOID **)&Existing)) && Existing != NULL) {
    // Wrap existing OVMF protocol table in place so LocateProtocol hits our recorder.
    Existing->Write = MockS3Write;
    return;
  }

  Handle = NULL;
  gBS->InstallProtocolInterface (
         &Handle,
         &gEfiS3SaveStateProtocolGuid,
         EFI_NATIVE_INTERFACE,
         &mMockS3Proto
         );
}

// ---------------------------------------------------------------------------
// Mock AMI_POST_MANAGER_PROTOCOL + Mock SimpleTextInputEx Key Queue
// ---------------------------------------------------------------------------
#define MAX_QUEUED_KEYS  8U

STATIC EFI_KEY_DATA                       mKeyQueue[MAX_QUEUED_KEYS];
STATIC UINTN                              mKeyHead            = 0;
STATIC UINTN                              mKeyCount           = 0;
STATIC BOOLEAN                            mStubAmiTseEntered  = FALSE;
STATIC UINT32                             mStubAmiTseCount    = 0;
STATIC EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  mMockConInEx;
STATIC EFI_HANDLE                         mMockConInHandle    = NULL;
STATIC EFI_HANDLE                         mSavedConInHandle   = NULL;
STATIC T5810_AMI_POST_MANAGER_PROTOCOL    mMockPostMgr;

STATIC
VOID
QueueKey (
  IN UINT16  ScanCode,
  IN CHAR16  UnicodeChar,
  IN UINT32  ShiftState
  )
{
  if (mKeyCount >= MAX_QUEUED_KEYS) {
    return;
  }
  ZeroMem (&mKeyQueue[mKeyCount], sizeof (EFI_KEY_DATA));
  mKeyQueue[mKeyCount].Key.ScanCode           = ScanCode;
  mKeyQueue[mKeyCount].Key.UnicodeChar        = UnicodeChar;
  mKeyQueue[mKeyCount].KeyState.KeyShiftState = ShiftState;
  mKeyCount++;
}

STATIC
VOID
ResetKeyQueue (
  VOID
  )
{
  mKeyHead           = 0;
  mKeyCount          = 0;
  mStubAmiTseEntered = FALSE;
}

STATIC
EFI_STATUS
EFIAPI
MockConInReset (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN BOOLEAN                            ExtendedVerification
  )
{
  (VOID)This;
  (VOID)ExtendedVerification;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockConInReadKeyStrokeEx (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  OUT EFI_KEY_DATA                       *KeyData
  )
{
  (VOID)This;
  if (KeyData == NULL || mKeyHead >= mKeyCount) {
    return EFI_NOT_READY;
  }
  CopyMem (KeyData, &mKeyQueue[mKeyHead], sizeof (EFI_KEY_DATA));
  mKeyHead++;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockConInSetState (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN EFI_KEY_TOGGLE_STATE               *KeyToggleState
  )
{
  (VOID)This;
  (VOID)KeyToggleState;
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockConInRegisterKeyNotify (
  IN  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN  EFI_KEY_DATA                       *KeyData,
  IN  EFI_KEY_NOTIFY_FUNCTION            KeyNotificationFunction,
  OUT VOID                               **NotifyHandle
  )
{
  (VOID)This;
  (VOID)KeyData;
  (VOID)KeyNotificationFunction;
  if (NotifyHandle != NULL) {
    *NotifyHandle = NULL;
  }
  return EFI_SUCCESS;
}

STATIC
EFI_STATUS
EFIAPI
MockConInUnregisterKeyNotify (
  IN EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *This,
  IN VOID                               *NotificationHandle
  )
{
  (VOID)This;
  (VOID)NotificationHandle;
  return EFI_SUCCESS;
}

// Synthetic AMITSE MainSetupLoop (vtable[0]):
// Polls ConsoleInHandle's SimpleTextInputEx->ReadKeyStrokeEx and enters stock
// AMITSE Setup whenever plain SCAN_F2 (0x0C, no shift modifiers) is returned.
STATIC
EFI_STATUS
EFIAPI
StubAmiTseMainLoop (
  VOID
  )
{
  EFI_STATUS                         Status;
  EFI_SIMPLE_TEXT_INPUT_EX_PROTOCOL  *ConInEx;
  EFI_KEY_DATA                       Kd;
  UINTN                              Poll;

  ConInEx = NULL;
  Status  = gBS->HandleProtocol (
                   gST->ConsoleInHandle,
                   &gEfiSimpleTextInputExProtocolGuid,
                   (VOID **)&ConInEx
                   );
  if (EFI_ERROR (Status) || ConInEx == NULL) {
    return Status;
  }

  for (Poll = 0; Poll < 4U; Poll++) {
    ZeroMem (&Kd, sizeof (Kd));
    Status = ConInEx->ReadKeyStrokeEx (ConInEx, &Kd);
    if (EFI_ERROR (Status)) {
      break;
    }
    if (Kd.Key.ScanCode == SCAN_F2 && Kd.Key.UnicodeChar == 0) {
      UINT32  Mods = Kd.KeyState.KeyShiftState &
                     (EFI_LEFT_SHIFT_PRESSED | EFI_RIGHT_SHIFT_PRESSED |
                      EFI_LEFT_CONTROL_PRESSED | EFI_RIGHT_CONTROL_PRESSED |
                      EFI_LEFT_ALT_PRESSED | EFI_RIGHT_ALT_PRESSED);
      if ((Kd.KeyState.KeyShiftState & EFI_SHIFT_STATE_VALID) == 0U || Mods == 0U) {
        mStubAmiTseEntered = TRUE;
        mStubAmiTseCount++;
        break;
      }
    }
  }

  return EFI_SUCCESS;
}

STATIC
VOID
InstallMockAmiPostAndConIn (
  VOID
  )
{
  EFI_HANDLE  PostHandle;

  ZeroMem (&mMockConInEx, sizeof (mMockConInEx));
  mMockConInEx.Reset               = MockConInReset;
  mMockConInEx.ReadKeyStrokeEx     = MockConInReadKeyStrokeEx;
  mMockConInEx.SetState            = MockConInSetState;
  mMockConInEx.RegisterKeyNotify   = MockConInRegisterKeyNotify;
  mMockConInEx.UnregisterKeyNotify = MockConInUnregisterKeyNotify;

  mMockConInHandle = NULL;
  gBS->InstallProtocolInterface (
         &mMockConInHandle,
         &gEfiSimpleTextInputExProtocolGuid,
         EFI_NATIVE_INTERFACE,
         &mMockConInEx
         );
  mSavedConInHandle    = gST->ConsoleInHandle;
  gST->ConsoleInHandle = mMockConInHandle;

  ZeroMem (&mMockPostMgr, sizeof (mMockPostMgr));
  mMockPostMgr.MainSetupLoop = StubAmiTseMainLoop;

  PostHandle = NULL;
  gBS->InstallProtocolInterface (
         &PostHandle,
         &mAmiPostMgrGuid,
         EFI_NATIVE_INTERFACE,
         &mMockPostMgr
         );
}

// ---------------------------------------------------------------------------
// Mock PCIe ExtCap 0x0015 Device & Mock GUI Provider
// ---------------------------------------------------------------------------
STATIC T5810_MOCK_PCI_EXTCAP_PROTOCOL    mMockPci;
STATIC T5810_MOCK_GUI_PROVIDER_PROTOCOL  mMockGuiProv;

STATIC
VOID
InstallMockReBarGpu (
  VOID
  )
{
  EFI_HANDLE  Handle;

  ZeroMem (&mMockPci, sizeof (mMockPci));
  mMockPci.DevCount                = 1U;
  mMockPci.Devs[0].Bus             = 0x03;
  mMockPci.Devs[0].Dev             = 0x00;
  mMockPci.Devs[0].Fun             = 0x00;
  mMockPci.Devs[0].BarIndex        = 0x00;
  mMockPci.Devs[0].VendorId        = 0x10DE; // Synthetic GPU with ExtCap 0x0015
  mMockPci.Devs[0].DeviceId        = 0x2684;
  mMockPci.Devs[0].ExtCapOffset    = 0x0250;
  mMockPci.Devs[0].NumBars         = 1U;
  mMockPci.Devs[0].CurrentSizeCode = 8U;     // Initial BAR = 256 MiB (code 8)
  // Supported sizes: 256M (8), 512M (9), 1G (10), 2G (11), 4G (12), 8G (13), 16G (14)
  // Bits [31:4] => bit (4 + code) => bits 12..18 = 0x0007F000
  mMockPci.Devs[0].CapReg          = 0x0007F000U;
  // CtrlReg: BAR0 (0), NumBars=1 (1<<5 = 0x20), CurrentSize=8 (8<<8 = 0x0800)
  mMockPci.Devs[0].CtrlReg         = 0x00000820U;
  mMockPci.Devs[0].WriteCount      = 0U;

  Handle = NULL;
  gBS->InstallProtocolInterface (
         &Handle,
         &mMockPciExtCapGuid,
         EFI_NATIVE_INTERFACE,
         &mMockPci
         );
}

// ---------------------------------------------------------------------------
// ESP File Helpers
// ---------------------------------------------------------------------------
STATIC
EFI_STATUS
OpenEspRoot (
  IN  EFI_HANDLE          ImageHandle,
  OUT EFI_FILE_PROTOCOL   **RootOut
  )
{
  EFI_STATUS                       Status;
  EFI_LOADED_IMAGE_PROTOCOL        *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Sfs;

  Loaded = NULL;
  Status = gBS->HandleProtocol (ImageHandle, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR (Status) || Loaded == NULL) {
    return Status;
  }

  Sfs    = NULL;
  Status = gBS->HandleProtocol (Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Sfs);
  if (EFI_ERROR (Status) || Sfs == NULL) {
    return Status;
  }

  return Sfs->OpenVolume (Sfs, RootOut);
}

STATIC
EFI_STATUS
ReadEspFile (
  IN  EFI_FILE_PROTOCOL  *Root,
  IN  CHAR16             *Path,
  OUT VOID               **BufOut,
  OUT UINTN              *SizeOut
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  UINT8              InfoBuf[256];
  UINTN              InfoSz;
  EFI_FILE_INFO      *Info;
  VOID               *Buf;
  UINTN              FileSz;

  *BufOut  = NULL;
  *SizeOut = 0;

  File   = NULL;
  Status = Root->Open (Root, &File, Path, EFI_FILE_MODE_READ, 0);
  if (EFI_ERROR (Status) || File == NULL) {
    return Status;
  }

  InfoSz = sizeof (InfoBuf);
  Status = File->GetInfo (File, &gEfiFileInfoGuid, &InfoSz, InfoBuf);
  if (EFI_ERROR (Status)) {
    File->Close (File);
    return Status;
  }

  Info   = (EFI_FILE_INFO *)InfoBuf;
  FileSz = (UINTN)Info->FileSize;
  Buf    = AllocateZeroPool (FileSz + 1U);
  if (Buf == NULL) {
    File->Close (File);
    return EFI_OUT_OF_RESOURCES;
  }

  Status = File->Read (File, &FileSz, Buf);
  File->Close (File);
  if (EFI_ERROR (Status)) {
    FreePool (Buf);
    return Status;
  }

  *BufOut  = Buf;
  *SizeOut = FileSz;
  return EFI_SUCCESS;
}

STATIC
VOID
WriteEspLog (
  IN EFI_FILE_PROTOCOL  *Root
  )
{
  EFI_STATUS         Status;
  EFI_FILE_PROTOCOL  *File;
  UINTN              Len;

  if (Root == NULL) {
    return;
  }

  File   = NULL;
  Status = Root->Open (
                   Root,
                   &File,
                   L"\\T5810P4.log",
                   EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE,
                   0
                   );
  if (EFI_ERROR (Status) || File == NULL) {
    return;
  }

  Len = mLogLen;
  File->Write (File, &Len, mLogBuf);
  File->Flush (File);
  File->Close (File);
}

// ---------------------------------------------------------------------------
// NVRAM Seeding Helpers (for OVMF mock scenarios only)
// ---------------------------------------------------------------------------
STATIC BOOLEAN mC6;
STATIC
VOID
SeedSetupStores (
  IN UINT8  Above4GVal
  )
{
  UINT8  *IntelBuf;
  UINT8  *SetupBuf;

  IntelBuf = AllocateZeroPool (T5810_INTEL_SETUP_SIZE);
  SetupBuf = AllocateZeroPool (T5810_SETUP_SIZE);
  if (IntelBuf == NULL || SetupBuf == NULL) {
    return;
  }

  IntelBuf[0x6B] = mC6;
  IntelBuf[0x54]   = 1U;           // PCI 64-Bit Resource Allocation = Enabled
  IntelBuf[0x1271] = 1U;           // C75 inverted: 1 = Overclocking Lock Disabled
  SetupBuf[0xDB] = 1;
  SetupBuf[0x2A]   = Above4GVal;   // Above 4G Decode
  SetupBuf[0x70]   = 1U;           // UI gate enabled

  gRT->SetVariable (
         L"IntelSetup",
         &gT5810SetupVarStoreGuid,
         EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         T5810_INTEL_SETUP_SIZE,
         IntelBuf
         );
  gRT->SetVariable (
         L"Setup",
         &gT5810SetupVarStoreGuid,
         EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         T5810_SETUP_SIZE,
         SetupBuf
         );

  FreePool (IntelBuf);
  FreePool (SetupBuf);
}

STATIC
VOID
WriteModConfigRaw (
  IN OUT T5810_MOD_CONFIG  *Cfg
  )
{
  Cfg->Crc32 = T5810ModConfigComputeCrc32 (Cfg);
  gRT->SetVariable (
         T5810_MOD_CONFIG_NAME,
         &gT5810ModConfigGuid,
         EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
         sizeof (T5810_MOD_CONFIG),
         Cfg
         );
}

STATIC
VOID
EFIAPI
DummyNotify (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  (VOID)Event;
  (VOID)Context;
}

STATIC
VOID
SignalEndOfDxeEvent (
  VOID
  )
{
  STATIC CONST EFI_GUID  EndOfDxeGuid = {
    0x02CE967A, 0xDD7E, 0x4FFC, { 0x9E, 0xE7, 0x81, 0x0C, 0xF0, 0x47, 0x08, 0x80 }
  };
  EFI_EVENT  Evt;

  Evt = NULL;
  if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyNotify, NULL, &EndOfDxeGuid, &Evt))) {
    gBS->SignalEvent (Evt);
    gBS->CloseEvent (Evt);
  }
}

STATIC
VOID
SignalReadyToBootEvent (
  VOID
  )
{
  EFI_EVENT  Evt;

  Evt = NULL;
  if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DummyNotify, NULL, &gEfiEventReadyToBootGuid, &Evt))) {
    gBS->SignalEvent (Evt);
    gBS->CloseEvent (Evt);
  }
}

STATIC
VOID
TrimAscii (
  IN OUT CHAR8  *Str
  )
{
  UINTN  Len;

  Len = AsciiStrLen (Str);
  while (Len > 0U && (Str[Len - 1U] == '\r' || Str[Len - 1U] == '\n' || Str[Len - 1U] == ' ' || Str[Len - 1U] == '\t')) {
    Str[Len - 1U] = '\0';
    Len--;
  }
}

// Stage 5B: the production driver must use FV2, never the mock GUI protocol.
STATIC EFI_FIRMWARE_VOLUME2_PROTOCOL  mVolume;
STATIC EFI_GUID mUcodeGuid = T5810_UCODE_306F2_FFS_GUID;
STATIC EFI_GUID mGuiGuid = T5810_GUI_FFS_FILE_GUID;
STATIC VOID *mProductionGui;
STATIC UINTN mProductionSize;
STATIC UINTN mReads, mVariableCalls;
STATIC EFI_SET_VARIABLE mSavedSet;
STATIC UINTN mFailure;
STATIC EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *mRootBridge;
STATIC EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_IO_MEM mSavedPci;
STATIC UINTN mPciCalls;

STATIC EFI_STATUS EFIAPI
CountPci (EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *This, EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL_WIDTH Width,
          UINT64 Address, UINTN Count, VOID *Buffer)
{
  mPciCalls++;
  return EFI_WRITE_PROTECTED;
}

STATIC EFI_STATUS EFIAPI
CountVariable (CHAR16 *Name, EFI_GUID *Guid, UINT32 Attr, UINTN Size, VOID *Data)
{
  mVariableCalls++;
  return EFI_WRITE_PROTECTED;
}

STATIC EFI_STATUS EFIAPI
ReadGui (CONST EFI_FIRMWARE_VOLUME2_PROTOCOL *This, CONST EFI_GUID *Name,
         EFI_SECTION_TYPE Type, UINTN Instance, VOID **Buffer, UINTN *Size, UINT32 *Auth)
{
  VOID *Source;
  if (CompareGuid (Name, &mUcodeGuid) && Type == EFI_SECTION_RAW && !Instance &&
      Buffer && !*Buffer && Size && Auth && mProductionGui && mProductionSize == 0x8800) {
    mReads++;
    *Auth = 0;
    *Size = mProductionSize;
    *Buffer = AllocateCopyPool (*Size, mProductionGui);
    return *Buffer ? EFI_SUCCESS : EFI_OUT_OF_RESOURCES;
  }
  if (!CompareGuid (Name, &mGuiGuid) || Type != EFI_SECTION_PE32 || Instance != 0 ||
      Buffer == NULL || *Buffer != NULL || Size == NULL || Auth == NULL) {
    return EFI_NOT_FOUND;
  }
  mReads++;
  if (mFailure == 1) {
    return EFI_NOT_FOUND;
  }
  Source = mFailure == 3 ? mMockGuiProv.PeBuffer : mProductionGui;
  *Size = mFailure == 3 ? mMockGuiProv.PeSize : mProductionSize;
  if (Source == NULL || *Size == 0) {
    return EFI_NOT_FOUND;
  }
  *Buffer = AllocateCopyPool (*Size, Source);
  if (*Buffer == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  if (mFailure == 2) {
    ZeroMem (*Buffer, *Size); // exercise actual LoadImage error
  }
  *Auth = 0;
  return EFI_SUCCESS;
}

STATIC VOID
SendKey (UINT16 Scan, UINT32 Modifiers)
{
  ResetKeyQueue ();
  QueueKey (Scan, 0, EFI_SHIFT_STATE_VALID | Modifiers);
  // The actual production GUI exits on Escape after its first GOP render.
  QueueKey (SCAN_ESC, 0, EFI_SHIFT_STATE_VALID);
  mMockPostMgr.MainSetupLoop ();
}

STATIC VOID
StageChecks (T5810_DXE_STATUS *Stat, BOOLEAN Safe)
{
  UINTN Size;
  T5810_MOD_CONFIG Copy;
  EFI_HANDLE Marker = NULL;
  STATIC UINT32 Flag = 1;
  EFI_STATUS Result;

  Check (!Stat->RealHwApplyAllowed && !Stat->CanApplyHardware && !Stat->ApplyCustomActions,
         "5b_apply_locked", "Production apply disabled");
  Check (Stat->HotkeyHookRegistered == !Safe && !Stat->HotkeyHookInstalled,
         "5b_notify", "Late AMI protocol registration follows Safe Mode");
  InstallMockAmiPostAndConIn ();
  if (Safe) {
    Check (Stat->SafeModeActive && Stat->SafeModeBypassed && Stat->BootAttemptCount == 1 &&
           !Stat->HotkeyHookInstalled && mMockPostMgr.MainSetupLoop == StubAmiTseMainLoop,
           "5b_safe", "CRC-valid latched Safe Mode keeps stock handler");
    SendKey (SCAN_F2, 0);
    Check (mStubAmiTseEntered && mReads == 0, "5b_safe_stock", "Safe Mode routes F2 to stock");
  } else {
    Check (Stat->HotkeyHookInstalled && mMockPostMgr.MainSetupLoop != StubAmiTseMainLoop,
           "5b_hook", "AMI protocol notify installed hook");
    SendKey (SCAN_F2, 0);
    Check (mReads == 1 && mMockGuiProv.LookupCount == 0, "5b_guid",
           "FV2 PE32 instance 0 for 5810D303-C612-4A34-8B2E-202612190003");
    Check (Stat->CustomGuiLaunchCount == 1 && !mStubAmiTseEntered && mKeyHead == 2,
           "5b_gui", "Production GUI launched, consumed Escape and returned");
    SendKey (SCAN_F2, EFI_LEFT_SHIFT_PRESSED);
    Check (mStubAmiTseEntered && mReads == 1, "5b_shift", "Shift+F2 entered stock");
    SendKey (SCAN_F1, 0);
    Check (mStubAmiTseEntered && mReads == 1, "5b_f1", "F1 entered stock");
    mFailure = 1;
    SendKey (SCAN_F2, 0);
    Check (mStubAmiTseEntered && mReads == 2 && Stat->FailSafeFallbackCount == 1 &&
           AsciiStrStr (Stat->HotkeyReason, "not found") != NULL,
           "5b_missing", "Missing FV section entered stock");
    mFailure = 2;
    SendKey (SCAN_F2, 0);
    Check (mStubAmiTseEntered && mReads == 3 && Stat->FailSafeFallbackCount == 2 &&
           AsciiStrStr (Stat->HotkeyReason, "LoadImage failed") != NULL,
           "5b_load", "Invalid image entered stock");
    // Seed the marker to request an EFI_ABORTED return from the error-only stub.
    gBS->InstallProtocolInterface (&Marker, &mStubGuiRanGuid, EFI_NATIVE_INTERFACE, &Flag);
    mFailure = 3;
    SendKey (SCAN_F2, 0);
    Check (mStubAmiTseEntered && mReads == 4 && Stat->FailSafeFallbackCount == 3 &&
           AsciiStrStr (Stat->HotkeyReason, "StartImage error") != NULL,
           "5b_start", "StartImage failure entered stock");
    Check (mMockConInEx.ReadKeyStrokeEx == MockConInReadKeyStrokeEx,
           "5b_restore", "Console callback restored");
  }
  Check (!Stat->ReadyToBootRegistered && !Stat->ReadyToBootCleared,
         "5b_watchdog", "No watchdog notification or clear");
  Check (Stat->PowerLimitState == T5810_STATE_LOCKED && Stat->RingRatioState == T5810_STATE_LOCKED &&
         Stat->FivrState == T5810_STATE_LOCKED && Stat->TbuV3State == T5810_STATE_LOCKED &&
         Stat->ReBarState == T5810_STATE_LOCKED, "5b_states", "All hardware engines locked");
  Check (Stat->HwWriteCount == 0 && mPciCalls == 0 && mMockPci.Devs[0].WriteCount == 0,
         "5b_msr_pci", "No MSR or PCI apply writes");
  Check (mS3Rec.TotalWrites == 0 && Stat->S3.TotalEntries == 0,
         "5b_s3", "Zero S3 writes");
  Check (Stat->NvramWriteCount == 0 && mVariableCalls == 0,
         "5b_variables", "Zero SetVariable attempts across DXE and GUI");
  Size = sizeof (Copy);
  Result = gRT->GetVariable (T5810_MOD_CONFIG_NAME, &gT5810ModConfigGuid, NULL, &Size, &Copy);
  Check (Safe ? (!EFI_ERROR (Result) && Size == sizeof (Copy) && T5810ModConfigValidate (&Copy) &&
                 Copy.Watchdog.SafeModeActive && Copy.Watchdog.BootAttemptCount == 1)
              : Result == EFI_NOT_FOUND,
         "5b_config", "Config and watchdog remain unchanged");
  Size = 0;
  Check (gRT->GetVariable (T5810_DXE_STATUS_VAR_NAME, &gT5810ModConfigGuid, NULL, &Size, NULL)
         == EFI_NOT_FOUND, "5b_ram", "No volatile status variable");
}

// MSVC can lower aggregate initialization to a CRT call in this test image.
void *memset (void *Buffer, int Value, size_t Bytes);
#pragma function(memset)
void *memset (void *Buffer, int Value, size_t Bytes)
{
  return SetMem (Buffer, Bytes, (UINT8)Value);
}

#include <Protocol/ResetNotification.h>
#include "NvmeTests.h"

EFI_STATUS
EFIAPI
T5810DxeHarnessEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS        Status;
  EFI_FILE_PROTOCOL *Root;
  VOID              *ScenBuf;
  UINTN             ScenSz;
  CHAR8             Scenario[64];
  BOOLEAN           Stage, Safe;
  VOID              *DxeBuf;
  UINTN             DxeSz;
  VOID              *GuiBuf;
  UINTN             GuiSz;
  EFI_HANDLE        DxeImgHandle;
  T5810_DXE_STATUS  *DxeStat;
  T5810_MOD_CONFIG  Cfg;

  (VOID)SystemTable;

  Root = NULL;
  Status = OpenEspRoot (ImageHandle, &Root);
  if (EFI_ERROR (Status) || Root == NULL) {
    AsciiPrint ("ERROR: Failed to open ESP root: %r\n", Status);
    return Status;
  }

  ScenBuf = NULL;
  ScenSz  = 0;
  AsciiStrCpyS (Scenario, sizeof (Scenario), "real");
  if (!EFI_ERROR (ReadEspFile (Root, L"\\SCENARIO.TXT", &ScenBuf, &ScenSz)) && ScenBuf != NULL) {
    UINTN  CopyLen = (ScenSz < sizeof (Scenario) - 1U) ? ScenSz : (sizeof (Scenario) - 1U);
    CopyMem (Scenario, ScenBuf, CopyLen);
    Scenario[CopyLen] = '\0';
    TrimAscii (Scenario);
    FreePool (ScenBuf);
  }

  LogFmt ("START T5810P4 scenario=%a\n", Scenario);

  // Install synthetic S3 recorder + AMI_POST_MANAGER_PROTOCOL + mock SimpleTextInputEx before driver dispatch.
  InstallMockS3SaveState ();
  Safe = (BOOLEAN)(AsciiStrCmp (Scenario, "stage5b-safe") == 0);
  Stage = (BOOLEAN)(Safe || AsciiStrCmp (Scenario, "stage5b-real") == 0);
  if (!Stage) {
    InstallMockAmiPostAndConIn ();
  }

  if (!AsciiStrnCmp (Scenario, "nvme-", 5)) {
    TestNvme (ImageHandle, Root, Scenario);
    goto Finish;
  }

  // Load StubGui PE32 if present on ESP and install mock provider for F2 tests.
  GuiBuf = NULL;
  GuiSz  = 0;
  if (!EFI_ERROR (ReadEspFile (Root, L"\\T5810StubGui.efi", &GuiBuf, &GuiSz)) && GuiBuf != NULL) {
    EFI_HANDLE  ProvHandle = NULL;
    ZeroMem (&mMockGuiProv, sizeof (mMockGuiProv));
    mMockGuiProv.PeBuffer        = GuiBuf;
    mMockGuiProv.PeSize          = GuiSz;
    mMockGuiProv.SimulateMissing = (BOOLEAN)(AsciiStrCmp (Scenario, "f2-missing-gui") == 0);
    gBS->InstallProtocolInterface (
           &ProvHandle,
           &mMockGuiProvGuid,
           EFI_NATIVE_INTERFACE,
           &mMockGuiProv
           );
  }

  if (AsciiStrnCmp (Scenario, "v3-tbu-", 7) == 0 || AsciiStrStr (Scenario, "-untouched")) {
    EFI_HANDLE Handle = NULL;
    mC6 = (BOOLEAN)(AsciiStrCmp (Scenario, "v3-tbu-c6") == 0);
    SeedSetupStores (1);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.TbuV3Enabled = (UINT8)(AsciiStrCmp (Scenario, "v3-tbu-off") &&
                                            AsciiStrCmp (Scenario, "v3-tbu-corrupt"));
    Cfg.Watchdog.SafeModeActive = (UINT8)(AsciiStrCmp (Scenario, "v3-tbu-safemode") == 0);
    if (AsciiStrCmp (Scenario, "v3-tbu-on") == 0) {
      Cfg.ActiveSettings.CoreOffsetMv = -60;
      Cfg.ActiveSettings.ClrOffsetMv = -40;
      Cfg.ActiveSettings.Pl1Watts = 160;
      Cfg.ActiveSettings.Pl2Watts = 200;
      Cfg.ActiveSettings.ClrMinRatio = 14;
    }
    WriteModConfigRaw (&Cfg);
    Status = ReadEspFile (Root, L"\\UCODE.BIN", &mProductionGui, &mProductionSize);
    Check (!EFI_ERROR (Status) && mProductionSize == 0x8800, "ucode_input", "A34 raw update");
    mVolume.ReadSection = ReadGui;
    Status = gBS->InstallProtocolInterface (&Handle, &gEfiFirmwareVolume2ProtocolGuid,
                                           EFI_NATIVE_INTERFACE, &mVolume);
    Check (!EFI_ERROR (Status), "ucode_provider", "FV2 available");
  }
  // Scenario-specific pre-dispatch environment seeding.
  if (AsciiStrCmp (Scenario, "real") == 0) {
    // Do NOT seed NVRAM; verify production driver performs zero NVRAM/HW writes.
  } else if (AsciiStrCmp (Scenario, "v4") == 0) {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.Pl1Watts    = 150U;
    Cfg.ActiveSettings.Pl2Watts    = 180U;
    Cfg.ActiveSettings.ClrMinRatio = 14U;
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "v4-clamp") == 0) {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.CoreOffsetMv = -50;
    Cfg.ActiveSettings.TbuV3Enabled = 1U;
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "v3") == 0) {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.Pl1Watts       = 160U;
    Cfg.ActiveSettings.Pl2Watts       = 200U;
    Cfg.ActiveSettings.CoreOffsetMv   = -60;
    Cfg.ActiveSettings.ClrOffsetMv    = -40;
    Cfg.ActiveSettings.UncoreOffsetMv = -30;
    Cfg.ActiveSettings.TbuV3Enabled   = 1U;
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "unlocked") == 0) {
    InstallMockReBarGpu ();
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.Pl1Watts            = 200U;
    Cfg.ActiveSettings.Pl2Watts            = 240U;
    Cfg.ActiveSettings.CurrentLimitRaw     = 0x0780U; // 240.0 A (MSR 0x601)
    Cfg.ActiveSettings.CoreMaxOcRatio      = 44U;     // 4.4 GHz across all active cores
    Cfg.ActiveSettings.ClrMinRatio         = 16U;
    Cfg.ActiveSettings.ClrMaxOcRatio       = 36U;
    Cfg.ActiveSettings.SvidVccinOverrideMv = 1900U;   // 1.900 V VCCIN (MSR 0x150 Cmd 0x13)
    Cfg.ActiveSettings.CoreVoltOverrideMv  = 1450U;
    Cfg.ActiveSettings.ClrVoltOverrideMv   = 1301U;
    Cfg.ActiveSettings.ClrOffsetMv         = -200;
    Cfg.ActiveSettings.UncoreOffsetMv      = -1000;
    Cfg.ActiveSettings.VccuOffsetMv        = 999;
    Cfg.ActiveSettings.ReBarEnabled        = 1U;
    Cfg.ActiveSettings.ReBarTargetSizeCode = 0U; // Auto/Max -> 16G (code 14)
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "unlocked-clamp") == 0) {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.CoreOffsetMv = -1001; // Cannot fit in the signed mailbox field.
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "rebar-locked") == 0) {
    InstallMockReBarGpu ();
    SeedSetupStores (0U); // Setup +0x2A = 0 (Above 4G disabled!)
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.ReBarEnabled        = 1U;
    Cfg.ActiveSettings.ReBarTargetSizeCode = 12U; // 4 GiB
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "rebar-cap4g") == 0) {
    InstallMockReBarGpu ();
    SeedSetupStores (1U); // Setup +0x2A = 1
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.ReBarEnabled        = 1U;
    Cfg.ActiveSettings.ReBarTargetSizeCode = 12U; // 4 GiB cap on 16 GiB GPU
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "rebar-auto") == 0) {
    InstallMockReBarGpu ();
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.ReBarEnabled        = 1U;
    Cfg.ActiveSettings.ReBarTargetSizeCode = 0U; // Auto/Max -> 16 GiB (code 14)
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "f2-gui") == 0 ||
             AsciiStrCmp (Scenario, "f2-fallback") == 0 ||
             AsciiStrCmp (Scenario, "f2-missing-gui") == 0)
  {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.F2HookEnabled    = 1U;
    Cfg.FallbackSetupKey = (UINT8)T5810_FALLBACK_KEY_SHIFT_F2;
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "safemode-fail1") == 0) {
    InstallMockReBarGpu ();
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.F2HookEnabled               = 1U;
    Cfg.ActiveSettings.Pl1Watts     = 190U;
    Cfg.ActiveSettings.CoreOffsetMv = -40;
    Cfg.ActiveSettings.ReBarEnabled = 1U;
    WriteModConfigRaw (&Cfg);
  } else if (AsciiStrCmp (Scenario, "safemode-fail2") == 0 ||
             AsciiStrCmp (Scenario, "safemode-boot3") == 0)
  {
    // Do NOT overwrite T5810ModConfig: preserve guest pflash watchdog counter across reboots!
    InstallMockReBarGpu ();
  }

  if (Stage) {
    EFI_HANDLE Handle = NULL;
    InstallMockReBarGpu ();
    if (Safe) {
      T5810ModConfigInitDefaults (&Cfg);
      Cfg.Watchdog.SafeModeActive = 1;
      Cfg.Watchdog.BootAttemptCount = 1;
      WriteModConfigRaw (&Cfg);
    }
    Status = ReadEspFile (Root, L"\\T5810Gui.efi", &mProductionGui, &mProductionSize);
    Check (!EFI_ERROR (Status) && mProductionSize == 114688U, "5b_pe", "Production GUI on ESP");
    mVolume.ReadSection = ReadGui;
    Status = gBS->InstallProtocolInterface (&Handle, &gEfiFirmwareVolume2ProtocolGuid,
                                           EFI_NATIVE_INTERFACE, &mVolume);
    Check (!EFI_ERROR (Status), "5b_fv", "FV2 test provider installed");
    {
      EFI_HANDLE *Handles = NULL;
      UINTN Bridges = 0;
      Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL,
                                        &Bridges, &Handles);
      if (!EFI_ERROR (Status) && Bridges == 1) {
        gBS->HandleProtocol (Handles[0], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&mRootBridge);
      }
      if (Handles != NULL) {
        FreePool (Handles);
      }
      Check (mRootBridge != NULL, "5b_pci_monitor", "Single Q35 root bridge located");
      if (mRootBridge != NULL) {
        mSavedPci = mRootBridge->Pci.Write;
        mRootBridge->Pci.Write = CountPci;
      }
    }
    mSavedSet = gRT->SetVariable;
    gRT->SetVariable = CountVariable;
  }

  if (AsciiStrCmp (Scenario, "watchdog-denied") == 0) {
    SeedSetupStores (1U);
    T5810ModConfigInitDefaults (&Cfg);
    Cfg.ActiveSettings.Pl1Watts = 180;
    WriteModConfigRaw (&Cfg);
    mSavedSet = gRT->SetVariable;
    gRT->SetVariable = CountVariable;
  }

  // Load & dispatch T5810ModInitDxe.efi from ESP via real gBS->LoadImage + gBS->StartImage.
  DxeBuf = NULL;
  DxeSz  = 0;
  Status = ReadEspFile (Root, L"\\T5810ModInitDxe.efi", &DxeBuf, &DxeSz);
  Check (!EFI_ERROR (Status) && DxeBuf != NULL, "load_dxe_file", "Read \\T5810ModInitDxe.efi from ESP");

  DxeImgHandle = NULL;
  if (!EFI_ERROR (Status) && DxeBuf != NULL) {
    Status = gBS->LoadImage (FALSE, ImageHandle, NULL, DxeBuf, DxeSz, &DxeImgHandle);
    Check (!EFI_ERROR (Status) && DxeImgHandle != NULL, "dxe_load_image", "gBS->LoadImage(T5810ModInitDxe.efi)");
    if (!EFI_ERROR (Status)) {
      Status = gBS->StartImage (DxeImgHandle, NULL, NULL);
      Check (!EFI_ERROR (Status), "dxe_start_image", "gBS->StartImage returned EFI_SUCCESS");
    }
  }

  DxeStat = NULL;
  Status  = gBS->LocateProtocol (&mDxeStatusGuid, NULL, (VOID **)&DxeStat);
  Check (!EFI_ERROR (Status) && DxeStat != NULL && DxeStat->Magic == T5810_DXE_STATUS_MAGIC,
         "dxe_status_protocol", "Located T5810_DXE_STATUS_PROTOCOL");

  if (DxeStat != NULL) {
    LogFmt ("INFO | arch=%a sig=0x%08x canApply=%u applyCustom=%u hwW=%u nvW=%u safe=%u att=%u\n",
            T5810ArchetypeToString (DxeStat->CpuArchetype),
            DxeStat->CpuSignature,
            DxeStat->CanApplyHardware,
            DxeStat->ApplyCustomActions,
            DxeStat->HwWriteCount,
            DxeStat->NvramWriteCount,
            DxeStat->SafeModeActive,
            DxeStat->BootAttemptCount);
    LogFmt ("INFO | gate=%a | pl=%a ring=%a fivr=%a tbu=%a rebar=%a\n",
            DxeStat->GateReason,
            T5810StateToString (DxeStat->PowerLimitState),
            T5810StateToString (DxeStat->RingRatioState),
            T5810StateToString (DxeStat->FivrState),
            T5810StateToString (DxeStat->TbuV3State),
            T5810StateToString (DxeStat->ReBarState));
    LogFmt ("INFO | s3 total=%u info=%u mem=%u pci=%u ia32disp=%u disp2=%u thunk=0x%lx msrs=%u\n",
            DxeStat->S3.TotalEntries,
            DxeStat->S3.InfoEntries,
            DxeStat->S3.MemWriteEntries,
            DxeStat->S3.PciWriteEntries,
            DxeStat->S3.Ia32DispatchEntries,
            DxeStat->S3.Dispatch2Entries,
            (UINT64)DxeStat->S3.Ia32ThunkAddress,
            DxeStat->S3.Ia32MsrRecordCount);

    if (AsciiStrCmp (Scenario, "watchdog-denied") == 0) {
      gRT->SetVariable = mSavedSet;
      Check (mVariableCalls > 0 && DxeStat->CanApplyHardware && !DxeStat->ApplyCustomActions,
             "wd_save_denied", "Watchdog persistence failed closed");
      Check (!DxeStat->HwWriteCount && !mS3Rec.TotalWrites && mMockPostMgr.MainSetupLoop == StubAmiTseMainLoop,
             "wd_denied_stock", "No hardware, S3 or hook after watchdog write error");
    }
    // Scenario-specific assertions
    if (Stage) {
      StageChecks (DxeStat, Safe);
    } else if (AsciiStrStr (Scenario, "-untouched")) {
      Check (!mReads && !DxeStat->HwWriteCount && DxeStat->MicrocodeRev != 0,
             "excluded_cpu", "No patch lookup or MSR modification");
    } else if (!AsciiStrnCmp (Scenario, "v3-tbu-", 7)) {
      Check (DxeStat->CpuArchetype == T5810_CPU_LOCKED_V3, "locked_cpu", "Haswell EP only");
      LogFmt ("INFO | %a\n", DxeStat->TbuReason);
      if (!AsciiStrCmp (Scenario, "v3-tbu-on")) {
        UINT32 *Table = (UINT32 *)(UINTN)(DxeStat->S3.Ia32ThunkAddress + 0x100);
        Check (!mReads && !DxeStat->MicrocodeRev && DxeStat->TbuV3State == T5810_STATE_VERIFIED &&
               !AsciiStrCmp (DxeStat->TbuReason, "CPU 4/4 MSR79 0"), "turbo", "All CPUs rev zero");
        Check (DxeStat->FivrState == T5810_STATE_VERIFIED && DxeStat->PowerLimitState == T5810_STATE_VERIFIED &&
               DxeStat->RingRatioState == T5810_STATE_VERIFIED, "tbu_profile", "Power ring and FIVR");
        Check (DxeStat->S3.Ia32ThunkAddress && DxeStat->S3.Ia32MsrRecordCount == 10 &&
               Table[0] == 10 && Table[1] == 0x150 && !Table[2] && Table[3] == 0x80000001 &&
               Table[4] == 0x1AD && Table[5] == 0x28282828 && Table[7] == 0x1AE &&
               Table[10] == 0x1AF && Table[12] == BIT31 &&
               Table[13] == 0x610 && Table[16] == 0x620 &&
               Table[19] == 0x150 && Table[20] == ((1987U << 21) | 40U) && Table[21] == 0x80000011 &&
               Table[22] == 0x150 && !Table[23] && Table[24] == 0x80000010 &&
               Table[25] == 0x150 && Table[26] == (2007U << 21) && Table[27] == 0x80000211 &&
               Table[28] == 0x150 && !Table[29] && Table[30] == 0x80000210,
               "turbo_s3", "IA32 ratio, limits and voltage command order");
      } else if (!AsciiStrCmp (Scenario, "v3-tbu-patched")) {
        Check (!mReads && DxeStat->MicrocodeRev && DxeStat->TbuV3State == T5810_STATE_LOCKED &&
               !DxeStat->HwWriteCount, "rev_lock", "Nonzero patch blocks turbo");
      } else if (!AsciiStrCmp (Scenario, "v3-tbu-corrupt")) {
        Check (mReads == 1 && !DxeStat->HwWriteCount && !DxeStat->ApplyCustomActions,
               "bad_patch", "Reject corrupt raw section");
      } else {
        Check (mReads == 1 && DxeStat->MicrocodeRev == 0x43 &&
               !AsciiStrCmp (DxeStat->TbuReason, "CPU 4/4 MSR79 4") &&
               DxeStat->HwWriteCount == 4, "late_load", "FV GUID, BSP plus three AP triggers");
        Check (DxeStat->TbuV3State == T5810_STATE_LOCKED, "tbu_locked", "No unlock");
        if (!AsciiStrCmp (Scenario, "v3-tbu-safemode")) {
          Check (DxeStat->SafeModeBypassed && !DxeStat->ApplyCustomActions && !mS3Rec.TotalWrites,
                 "safe_stock", "Safe Mode restores patch only");
        }
      }
    } else if (!AsciiStrCmp (Scenario, "stage5c-notbu") || !AsciiStrCmp (Scenario, "stage5c-withtbu")) {
      T5810_HW_CAPS Caps;
      T5810_OC_PROFILE P;
      ZeroMem (&Caps, sizeof (Caps));
      Caps.CpuSignature = T5810_CPUID_HASWELL_EP_V3;
      Caps.IsXeonSku = TRUE;
      Caps.MsrFlexRatioValid = TRUE;
      Caps.MsrFlexRatio = BIT17;
      T5810ModConfigInitDefaults (&Cfg);
      P = Cfg.ActiveSettings;
      Check (DxeStat->RealHwApplyAllowed && !DxeStat->CanApplyHardware,
             "5c_native", "Native gates compiled, wrong platform denied");
      Check (!DxeStat->HwWriteCount && !DxeStat->NvramWriteCount && !mS3Rec.TotalWrites,
             "5c_vm", "Native EFI did not apply on Q35");
      P.CoreOffsetMv = T5810_MIN_FIVR_OFFSET_MV;
      P.ClrOffsetMv = T5810_MAX_FIVR_OFFSET_MV;
      P.CoreVoltOverrideMv = T5810_MAX_CORE_OVERRIDE_MV;
      P.ClrVoltOverrideMv = T5810_MAX_CLR_OVERRIDE_MV;
      P.Pl1Watts = 250;
      P.Pl2Watts = 300;
      P.CurrentLimitRaw = T5810_MAX_CURRENT_RAW_XEON;
      Check (!EFI_ERROR (T5810ModConfigValidateProfile (&P, &Caps, NULL)),
             "5c_bounds", "Exact clamp boundaries accepted");
#define REJECT(Field, Bad) { T5810_OC_PROFILE Copy = P; Copy.Field = Bad;   Check (EFI_ERROR (T5810ModConfigValidateProfile (&Copy, &Caps, NULL)), "reject_" #Field, "Out of bounds"); }
      REJECT (CoreOffsetMv, -1001);
      REJECT (ClrOffsetMv, 1000);
      REJECT (UncoreOffsetMv, -1001);
      REJECT (VccuOffsetMv, 1000);
      REJECT (CoreVoltOverrideMv, 4000);
      REJECT (ClrVoltOverrideMv, 4000);
      REJECT (Pl1Watts, 251);
      REJECT (Pl2Watts, 301);
      REJECT (CurrentLimitRaw, 0x800);
      REJECT (CoreMaxOcRatio, 81);
      REJECT (ClrMaxOcRatio, 43);
      REJECT (SvidVccinOverrideMv, 4000);
#undef REJECT
    } else if (AsciiStrCmp (Scenario, "real") == 0) {
      UINTN             VarSz = sizeof (T5810_DXE_STATUS);
      T5810_DXE_STATUS  TmpStat;
      EFI_STATUS        VarSt;

      Check (!DxeStat->RealHwApplyAllowed, "real_compile_gate", "T5810_ALLOW_REAL_HW_APPLY == 0");
      Check (!DxeStat->CanApplyHardware, "real_runtime_gate", "CanApplyHardware == FALSE");
      Check (!DxeStat->ApplyCustomActions, "real_no_apply", "ApplyCustomActions == FALSE");
      Check (DxeStat->HwWriteCount == 0U, "real_zero_hw_writes", "HwWriteCount == 0");
      Check (DxeStat->NvramWriteCount == 0U, "real_zero_nvram_writes", "NvramWriteCount == 0");
      Check (mS3Rec.TotalWrites == 0U, "real_zero_s3_writes", "Mock S3 recorder received 0 writes");
      Check (mMockPostMgr.MainSetupLoop == StubAmiTseMainLoop, "real_f2_unhooked", "AMI_POST_MANAGER_PROTOCOL untouched");
      VarSt = gRT->GetVariable (T5810_DXE_STATUS_VAR_NAME, &gT5810ModConfigGuid, NULL, &VarSz, &TmpStat);
      Check (VarSt == EFI_NOT_FOUND, "real_no_volatile_var", "Zero UEFI variable writes performed");
    } else if (AsciiStrCmp (Scenario, "v4") == 0) {
      Check (DxeStat->CpuArchetype == T5810_CPU_LOCKED_V4, "v4_archetype", "Detected locked-v4 (0x406F1)");
      Check (DxeStat->ProfileValid, "v4_profile_valid", "Valid locked-v4 power/ring profile accepted");
      Check (DxeStat->PowerLimitState == T5810_STATE_VERIFIED, "v4_pl_verified", "MSR 0x610 PL1=150W PL2=180W verified");
      Check (DxeStat->RingRatioState == T5810_STATE_VERIFIED, "v4_ring_verified", "MSR 0x620 Min=14x verified");
      Check (DxeStat->TbuV3State == T5810_STATE_UNSUPPORTED, "v4_tbu_gated_off", "Haswell v3 TBU inactive on Broadwell v4");
      Check (mS3Rec.InfoCount == 1U && mS3Rec.MemWriteCount == 2U, "v4_s3_info_mem", "S3 INFO + 2x PCU MEM_WRITE recorded");
      Check (mS3Rec.MemWriteAddrs[0] == 0xDFFF00E8ULL && mS3Rec.MemWriteAddrs[1] == 0xDFFF00ECULL &&
             DxeStat->RaplMirrorAddr == 0xDFFF00E8ULL,
             "v4_s3_rapl_mmio_addr", "S3 PCU RAPL MMIO targets real A34 0xDFFF00E8/EC (not 0x8FF0F0E8)");
      Check (mS3Rec.DispatchCount == 1U && mS3Rec.Dispatch2Count == 0U, "v4_s3_ia32_only", "IA32 DISPATCH(0x08)=1, DISPATCH_2(0x09)=0");
      Check (DxeStat->S3.Ia32ThunkAddress > 0ULL && DxeStat->S3.Ia32ThunkAddress < 0x100000000ULL,
             "v4_s3_thunk_below_4g", "IA32 NVS replay thunk allocated < 4 GiB");
      SignalReadyToBootEvent ();
      Check (DxeStat->ReadyToBootCleared && DxeStat->BootAttemptCount == 0U,
             "v4_ready_to_boot_clear", "ReadyToBoot cleared BootAttemptCount=0");
    } else if (AsciiStrCmp (Scenario, "v4-clamp") == 0) {
      Check (!DxeStat->ProfileValid, "v4_clamp_rejected", "FIVR/TBU rejected on locked-v4");
      Check (DxeStat->HwWriteCount == 0U, "v4_clamp_zero_hw", "Zero MSR/PCI writes after reject");
      Check (DxeStat->FivrState == T5810_STATE_LOCKED, "v4_clamp_fivr_locked", "FIVR state LOCKED");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "v3") == 0) {
      Check (DxeStat->CpuArchetype == T5810_CPU_LOCKED_V3, "v3_archetype", "Detected locked-v3 (0x306F2)");
      Check (DxeStat->ProfileValid, "v3_profile_valid", "Valid locked-v3 FIVR accepted");
      Check (DxeStat->PowerLimitState == T5810_STATE_VERIFIED, "v3_pl_verified", "MSR 0x610 PL1=160W PL2=200W verified");
      Check (DxeStat->FivrState == T5810_STATE_VERIFIED, "v3_fivr_verified", "MSR 0x150 Core/Ring/SA offsets verified");
      Check (DxeStat->FivrDomains[0].Verified == 1U && DxeStat->FivrDomains[1].Verified == 1U &&
             DxeStat->FivrDomains[2].Verified == 1U,
             "v3_fivr_readback", "Core=-60mV Ring=-40mV SA=-30mV readback matched");
      Check (DxeStat->TbuV3State == T5810_STATE_UNSUPPORTED, "v3_notbu", "Legacy TBU request ignored");
      Check (mS3Rec.DispatchCount == 1U && mS3Rec.Dispatch2Count == 0U && DxeStat->S3.Ia32MsrRecordCount == 4U,
             "v3_s3_msr_records", "S3 IA32 thunk queued 4 MSRs (0x610 + 3x 0x150), DISPATCH_2=0");
      {
        CONST UINT8  *Thunk = (CONST UINT8 *)(UINTN)DxeStat->S3.Ia32ThunkAddress;
        BOOLEAN      HasPoll150 = (BOOLEAN)(
          Thunk != NULL &&
          Thunk[0x00] == 0x60U && Thunk[0x39] == 0x61U && Thunk[0x3C] == 0xC3U &&
          Thunk[0x1A] == 0x81U && Thunk[0x1B] == 0xF9U && Thunk[0x1C] == 0x50U && Thunk[0x1D] == 0x01U &&
          Thunk[0x29] == 0x0FU && Thunk[0x2A] == 0x32U && Thunk[0x2B] == 0x85U && Thunk[0x2C] == 0xD2U
          );
        Check (HasPoll150, "v3_s3_thunk_poll150", "IA32 NVS thunk preserves regs (pushad/popad/ret) + polls MSR 0x150 RUN_BUSY");
      }
      SignalReadyToBootEvent ();
      Check (DxeStat->ReadyToBootCleared && DxeStat->BootAttemptCount == 0U,
             "v3_ready_to_boot_clear", "ReadyToBoot cleared BootAttemptCount=0");
    } else if (AsciiStrCmp (Scenario, "unlocked") == 0) {
      Check (DxeStat->CpuArchetype == T5810_CPU_UNLOCKED_V3, "unl_archetype", "Detected unlocked-v3 (OC_BINS=7)");
      Check (DxeStat->ProfileValid, "unl_profile_valid", "Full unlocked OC+FIVR+ReBAR profile accepted");
      Check (DxeStat->PowerLimitState == T5810_STATE_VERIFIED, "unl_pl_verified", "MSR 0x610 PL1=200W PL2=240W verified");
      Check (mS3Rec.MemWriteAddrs[0] == 0xDFFF00E8ULL && mS3Rec.MemWriteAddrs[1] == 0xDFFF00ECULL &&
             DxeStat->RaplMirrorAddr == 0xDFFF00E8ULL,
             "unl_s3_rapl_mmio_addr", "S3 PCU RAPL MMIO targets 0xDFFF00E8/EC (not 0x8FF0F0E8)");
      Check (DxeStat->CoreRatioState == T5810_STATE_VERIFIED &&
             DxeStat->Msr1ADAfter == 0x00002C2C2C2C2C2CULL,
             "unl_core_ratios_verified", "Generic unlocked MSR 0x1AD programmed 44x across all 6 active cores");
      Check (DxeStat->CurrentLimitState == T5810_STATE_VERIFIED &&
             (DxeStat->Msr601After & 0x1FFFULL) == 0x0780ULL &&
             (DxeStat->Msr601After >> 32) == 0x00101414ULL,
             "unl_current_limit_verified", "MSR 0x601 VR_CURRENT_CONFIG set to 240.0A preserving upper bits");
      Check (DxeStat->RingRatioState == T5810_STATE_VERIFIED, "unl_ring_verified", "MSR 0x620 Min=16x Max=36x verified");
      Check (DxeStat->SvidVccinState == T5810_STATE_VERIFIED &&
             DxeStat->SvidVccinReadbackMv >= 1898U && DxeStat->SvidVccinReadbackMv <= 1902U,
             "unl_svid_vccin_verified", "MSR 0x150 Cmd 0x13/0x12 SVID VCCIN 1900mV verified");
      Check (DxeStat->FivrState == T5810_STATE_VERIFIED &&
             DxeStat->FivrDomains[0].Verified == 1U && DxeStat->FivrDomains[3].Verified == 1U &&
             DxeStat->FivrDomains[0].ReadbackOverrideMv == 1450U &&
             DxeStat->FivrDomains[0].ReadbackRatio == 44U &&
             DxeStat->FivrDomains[1].ReadbackOverrideMv == 1301U &&
             DxeStat->FivrDomains[1].ReadbackOffsetMv == -200 &&
             DxeStat->FivrDomains[1].ReadbackRatio == 36U &&
             DxeStat->FivrDomains[2].ReadbackOffsetMv == -1000 &&
             DxeStat->FivrDomains[2].ReadbackRatio == 0U &&
             DxeStat->FivrDomains[3].ReadbackOffsetMv == 999 &&
             DxeStat->FivrDomains[3].ReadbackRatio == 0U,
             "unl_fivr_4dom_verified", "4-domain FIVR voltages + Core(44x)/Ring(36x) ratio bits verified");
      {
        T5810_OC_PROFILE Test;
        T5810_HW_CAPS    NoRebarCaps;
        ZeroMem (&Test, sizeof (Test));
        ZeroMem (&NoRebarCaps, sizeof (NoRebarCaps));
        NoRebarCaps.CpuSignature        = T5810_CPUID_HASWELL_EP_V3;
        NoRebarCaps.IsXeonSku           = TRUE;
        NoRebarCaps.MsrFlexRatioValid   = TRUE;
        NoRebarCaps.MsrFlexRatio        = (7ULL << 17);
        NoRebarCaps.ReBarDeviceDetected = FALSE;
        Test.CoreMaxOcRatio             = 44U;
        Test.ReBarEnabled               = 1U;
        Check (!EFI_ERROR (T5810ModConfigValidateProfile (&Test, &NoRebarCaps, NULL)),
               "rebar_decoupled_from_oc", "Pre-enumeration ReBAR absence does not reject CPU OC");
        ZeroMem (&Test, sizeof (Test));
        Test.CoreVoltOverrideMv = 3999;
        Check (!EFI_ERROR (T5810ModConfigValidateProfile (&Test, NULL, NULL)), "target_fit", "Largest whole mV field round-trips");
        Test.CoreVoltOverrideMv = 4000;
        Check (EFI_ERROR (T5810ModConfigValidateProfile (&Test, NULL, NULL)), "target_overflow", "Reject target overflow");
        Test.CoreVoltOverrideMv = 0;
        Test.SvidVccinOverrideMv = 4000;
        Check (EFI_ERROR (T5810ModConfigValidateProfile (&Test, NULL, NULL)), "vccin_overflow", "Reject SVID VCCIN overflow");
        Test.SvidVccinOverrideMv = 0;
        Test.ClrOffsetMv = 1000;
        Check (EFI_ERROR (T5810ModConfigValidateProfile (&Test, NULL, NULL)), "offset_overflow", "Reject offset sign wrap");
      }
      Check (DxeStat->TbuV3State == T5810_STATE_UNSUPPORTED, "unl_tbu_inactive", "Locked-v3 TBU inactive on unlocked CPU");
      Check (DxeStat->ReBarState == T5810_STATE_VERIFIED && DxeStat->ReBarDevs[0].NewSizeCode == 14U,
             "unl_rebar_16g", "Pre-PciBus ReBAR Auto resized GPU BAR 8->14 (16 GiB)");
      Check (mS3Rec.MemWriteCount == 2U && mS3Rec.PciWriteCount == 1U &&
             mS3Rec.DispatchCount == 1U && mS3Rec.Dispatch2Count == 0U &&
             DxeStat->S3.Ia32MsrRecordCount == 10U,
             "unl_s3_complete", "S3 recorded MEM(2) + PCI(1) + IA32_DISPATCH(1) with 10 MSRs, DISPATCH_2(0)");
      SignalEndOfDxeEvent ();
      Check (DxeStat->EndOfDxeRegistered && DxeStat->EndOfDxeReapplied &&
             mS3Rec.DispatchCount == 1U && mS3Rec.MemWriteCount == 2U &&
             DxeStat->S3.Ia32MsrRecordCount == 10U,
             "unl_end_of_dxe_reapply", "EndOfDxe re-applied cleanly and refreshed S3 thunk in-place without dupes");
      SignalReadyToBootEvent ();
      Check (DxeStat->ReadyToBootCleared && DxeStat->BootAttemptCount == 0U,
             "unl_ready_to_boot_clear", "ReadyToBoot cleared BootAttemptCount=0");
    } else if (AsciiStrCmp (Scenario, "unlocked-clamp") == 0) {
      Check (!DxeStat->ProfileValid, "unl_clamp_rejected", "Reject unencodable offset before writes");
      Check (DxeStat->HwWriteCount == 0U, "unl_clamp_zero_hw", "Zero MSR/PCI writes performed");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "rebar-locked") == 0) {
      Check (!DxeStat->Above4GEnabled, "rebar_above4g_off", "Setup +0x2A == 0 detected");
      Check (DxeStat->ReBarState == T5810_STATE_LOCKED, "rebar_blocked_no_4g", "ReBAR blocked when Setup +0x2A == 0");
      Check (mMockPci.Devs[0].WriteCount == 0U && mMockPci.Devs[0].CurrentSizeCode == 8U,
             "rebar_zero_pci_writes", "Mock GPU ExtCap 0x0015 untouched (still 256M)");
      Check (mS3Rec.PciWriteCount == 0U, "rebar_no_s3_pci", "Zero S3 PCI writes recorded");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "rebar-cap4g") == 0) {
      Check (DxeStat->Above4GEnabled, "rebar_cap4g_above4g", "Setup +0x2A == 1 detected");
      Check (DxeStat->ReBarState == T5810_STATE_VERIFIED, "rebar_cap4g_verified", "ReBAR verified");
      Check (DxeStat->ReBarDevs[0].OldSizeCode == 8U && DxeStat->ReBarDevs[0].NewSizeCode == 12U,
             "rebar_cap4g_size", "GPU BAR capped accurately 8(256M)->12(4G) on 16G GPU");
      Check (mMockPci.Devs[0].WriteCount == 1U && mS3Rec.PciWriteCount == 1U,
             "rebar_cap4g_s3", "1 PCI write + 1 S3 PCI_CONFIG_WRITE recorded");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "rebar-auto") == 0) {
      Check (DxeStat->ReBarState == T5810_STATE_VERIFIED && DxeStat->ReBarDevs[0].NewSizeCode == 14U,
             "rebar_auto_16g", "Auto/Max resized GPU BAR 8(256M)->14(16G)");
      Check (mS3Rec.PciWriteCount == 1U, "rebar_auto_s3", "S3 PCI_CONFIG_WRITE recorded for 16G");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "f2-gui") == 0) {
      VOID          *Marker = NULL;
      EFI_KEY_DATA  EarlyKd;
      EFI_STATUS    EarlySt;

      Check (DxeStat->HotkeyHookInstalled, "f2_hook_installed", "AMI_POST_MANAGER_PROTOCOL vtable[0] hooked");
      Check (mMockConInEx.ReadKeyStrokeEx != MockConInReadKeyStrokeEx,
             "f2_early_conin_hooked", "ConInEx->ReadKeyStrokeEx hooked early before MainSetupLoop");
      // Verify early-POST timer poll intercepts plain F2 before MainSetupLoop is entered.
      ResetKeyQueue ();
      QueueKey (SCAN_F2, 0, EFI_SHIFT_STATE_VALID);
      ZeroMem (&EarlyKd, sizeof (EarlyKd));
      EarlySt = mMockConInEx.ReadKeyStrokeEx (&mMockConInEx, &EarlyKd);
      Check (EarlySt == EFI_NOT_READY && DxeStat->F2InterceptCount == 1U && DxeStat->CustomGuiLaunchCount == 1U,
             "f2_early_post_launch", "Early POST ConInEx poll intercepted F2 and launched GUI");
      // Clear StubGui's one-shot marker protocol so the second launch tests MainSetupLoop entry
      // rather than triggering StubGui's Stage 5B EFI_ABORTED fixture.
      {
        EFI_HANDLE  *MHandles = NULL;
        UINTN       MCount    = 0;
        if (!EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &mStubGuiRanGuid, NULL, &MCount, &MHandles)) &&
            MHandles != NULL)
        {
          UINTN  Mi;
          for (Mi = 0; Mi < MCount; Mi++) {
            VOID  *MProto = NULL;
            if (!EFI_ERROR (gBS->HandleProtocol (MHandles[Mi], &mStubGuiRanGuid, &MProto))) {
              gBS->UninstallProtocolInterface (MHandles[Mi], &mStubGuiRanGuid, MProto);
            }
          }
          FreePool (MHandles);
        }
      }
      // Verify MainSetupLoop entry also intercepts plain F2 and restores ConInEx on exit.
      ResetKeyQueue ();
      QueueKey (SCAN_F2, 0, EFI_SHIFT_STATE_VALID);
      mMockPostMgr.MainSetupLoop ();
      Check (DxeStat->F2InterceptCount == 2U, "f2_intercepted", "Plain F2 intercepted inside MainSetupLoop");
      Check (DxeStat->CustomGuiLaunchCount == 2U, "f2_gui_launched", "T5810StubGui launched via LoadImage+StartImage");
      Check (!EFI_ERROR (gBS->LocateProtocol (&mStubGuiRanGuid, NULL, &Marker)),
             "f2_stub_gui_executed", "T5810StubGui ran and installed marker protocol");
      Check (!mStubAmiTseEntered, "f2_not_double_entered", "Plain F2 consumed; stock AMITSE not entered");
      Check (mMockConInEx.ReadKeyStrokeEx == MockConInReadKeyStrokeEx,
             "f2_conin_restored", "ConInEx->ReadKeyStrokeEx cleanly restored after MainSetupLoop exit");
      Check (DxeStat->ReadyToBootCleared && DxeStat->BootAttemptCount == 0U,
             "f2_cleared_watchdog", "Clean Setup launch cleared watchdog BootAttemptCount=0");
    } else if (AsciiStrCmp (Scenario, "f2-fallback") == 0) {
      Check (DxeStat->HotkeyHookInstalled, "fb_hook_installed", "AMI_POST_MANAGER_PROTOCOL hooked");
      // Test Shift+F2
      ResetKeyQueue ();
      QueueKey (SCAN_F2, 0, EFI_SHIFT_STATE_VALID | EFI_LEFT_SHIFT_PRESSED);
      mMockPostMgr.MainSetupLoop ();
      Check (mStubAmiTseEntered && DxeStat->FallbackStockCount == 1U,
             "fb_shift_f2_stock", "Shift+F2 stripped shift and entered stock AMITSE");
      // Test universal F1
      ResetKeyQueue ();
      QueueKey (SCAN_F1, 0, EFI_SHIFT_STATE_VALID);
      mMockPostMgr.MainSetupLoop ();
      Check (mStubAmiTseEntered && DxeStat->FallbackStockCount == 2U,
             "fb_f1_stock", "F1 routed directly to stock AMITSE");
      Check (DxeStat->CustomGuiLaunchCount == 0U, "fb_zero_gui_launch", "Custom GUI not launched on fallback keys");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "f2-missing-gui") == 0) {
      Check (DxeStat->HotkeyHookInstalled, "miss_hook_installed", "AMI_POST_MANAGER_PROTOCOL hooked");
      ResetKeyQueue ();
      QueueKey (SCAN_F2, 0, EFI_SHIFT_STATE_VALID);
      mMockPostMgr.MainSetupLoop ();
      Check (DxeStat->F2InterceptCount == 1U && DxeStat->CustomGuiLaunchCount == 0U,
             "miss_gui_detected", "Missing GUI handled without error");
      Check (DxeStat->FailSafeFallbackCount == 1U && mStubAmiTseEntered,
             "miss_failsafe_amitse", "Plain F2 automatically fell through to stock AMITSE");
      SignalReadyToBootEvent ();
    } else if (AsciiStrCmp (Scenario, "safemode-fail1") == 0) {
      // Do NOT signal ReadyToBoot: simulate Boot 1 crash/hang!
      Check (DxeStat->ApplyCustomActions && DxeStat->BootAttemptCount == 1U && DxeStat->SafeModeActive == 0U,
             "sm_boot1_attempt1", "Boot 1 applied OC and left BootAttemptCount=1 (no ReadyToBoot)");
    } else if (AsciiStrCmp (Scenario, "safemode-fail2") == 0) {
      // Do NOT signal ReadyToBoot: simulate Boot 2 crash/hang!
      Check (DxeStat->ApplyCustomActions && DxeStat->BootAttemptCount == 2U && DxeStat->SafeModeActive == 0U,
             "sm_boot2_attempt2", "Boot 2 persisted pflash and left BootAttemptCount=2 (no ReadyToBoot)");
    } else if (AsciiStrCmp (Scenario, "safemode-boot3") == 0) {
      Check (DxeStat->SafeModeActive == 1U && DxeStat->SafeModeBypassed && !DxeStat->ApplyCustomActions,
             "sm_boot3_latched", "Boot 3 latched SafeModeActive=1 after 2 consecutive failures");
      Check (DxeStat->HwWriteCount == 0U, "sm_boot3_zero_hw", "Zero OC/FIVR/ReBAR hardware writes in Safe Mode");
      Check (mMockPci.Devs[0].WriteCount == 0U, "sm_boot3_rebar_skipped", "ReBAR completely bypassed in Safe Mode");
      Check (mS3Rec.TotalWrites == 0U, "sm_boot3_s3_skipped", "S3 replay completely bypassed in Safe Mode");
      Check (!DxeStat->HotkeyHookInstalled && mMockPostMgr.MainSetupLoop == StubAmiTseMainLoop,
             "sm_boot3_f2_bypassed", "AMI_POST_MANAGER_PROTOCOL NOT hooked in Safe Mode");
      ResetKeyQueue ();
      QueueKey (SCAN_F2, 0, EFI_SHIFT_STATE_VALID);
      mMockPostMgr.MainSetupLoop ();
      Check (mStubAmiTseEntered, "sm_boot3_stock_f2", "Plain F2 routed straight to stock AMITSE Setup");
    }
  }

  if (Stage) {
    gRT->SetVariable = mSavedSet;
    if (mRootBridge != NULL) {
      mRootBridge->Pci.Write = mSavedPci;
    }
  }
Finish:
  gST->ConsoleInHandle = mSavedConInHandle;

  LogFmt ("END T5810P4 scenario=%a pass=%u fail=%u status=%a\n",
          Scenario,
          mPassCount,
          mFailCount,
          (mFailCount == 0U) ? "OK" : "FAIL");
  WriteEspLog (Root);
  Root->Close (Root);

  // Shut down QEMU cleanly so automated OVMF runs exit promptly.
  gRT->ResetSystem (EfiResetShutdown, EFI_SUCCESS, 0, NULL);
  return EFI_SUCCESS;
}
