// Included only by the QEMU harness. The boot medium is USB throughout.
#include <NvmeOwner.h>
#include <Protocol/NvmExpressPassthru.h>
#include <Protocol/BlockIo.h>

STATIC EFI_HANDLE
LoadTestDriver (EFI_HANDLE Parent, EFI_FILE_PROTOCOL *Root, CHAR16 *Name)
{
  VOID *Buffer = NULL;
  UINTN Size;
  EFI_HANDLE Driver = NULL;
  EFI_STATUS Status = ReadEspFile (Root, Name, &Buffer, &Size);
  if (!EFI_ERROR (Status)) Status = gBS->LoadImage (FALSE, Parent, NULL, Buffer, Size, &Driver);
  if (Buffer) FreePool (Buffer);
  if (!EFI_ERROR (Status)) Status = gBS->StartImage (Driver, NULL, NULL);
  Check (!EFI_ERROR (Status), "driver_start", "Loaded and started EFI driver");
  return EFI_ERROR (Status) ? NULL : Driver;
}

STATIC VOID
CheckNamespace (EFI_HANDLE Parent, EFI_HANDLE Controller, EFI_HANDLE Agent, BOOLEAN Execute)
{
  EFI_NVM_EXPRESS_PASS_THRU_PROTOCOL *Pass;
  EFI_NVM_EXPRESS_COMMAND Command;
  EFI_NVM_EXPRESS_COMPLETION Completion;
  EFI_NVM_EXPRESS_PASS_THRU_COMMAND_PACKET Packet;
  EFI_OPEN_PROTOCOL_INFORMATION_ENTRY *Info = NULL;
  EFI_BLOCK_IO_PROTOCOL *Block;
  EFI_HANDLE Child = NULL, *Volumes = NULL;
  UINTN Count = 0, Children = 0;
  VOID *Data = AllocatePages (1);
  EFI_STATUS Status = gBS->HandleProtocol (Controller, &gEfiNvmExpressPassThruProtocolGuid, (VOID **)&Pass);
  Check (!EFI_ERROR (Status) && Data != NULL, "pass_thru", "Controller protocol");
  if (EFI_ERROR (Status) || !Data) return;
  ZeroMem (&Command, sizeof (Command));
  ZeroMem (&Completion, sizeof (Completion));
  ZeroMem (&Packet, sizeof (Packet));
  Command.Cdw0.Opcode = 6;
  Command.Flags = CDW10_VALID;
  Command.Cdw10 = 1;
  Packet.NvmeCmd = &Command;
  Packet.NvmeCompletion = &Completion;
  Packet.CommandTimeout = 50000000;
  Packet.TransferBuffer = Data;
  Packet.TransferLength = EFI_PAGE_SIZE;
  ZeroMem (Data, EFI_PAGE_SIZE);
  Status = Pass->PassThru (Pass, 0, &Packet, NULL);
  LogFmt ("Identify status=%r NN=%u\n", Status, ReadUnaligned32 ((UINT32 *)((UINT8 *)Data+516)));
  Check (!EFI_ERROR (Status) && *(UINT16 *)Data != 0 &&
         ReadUnaligned32 ((UINT32 *)((UINT8 *)Data + 516)) >= 1,
         "identify", "Identify Controller returns vendor and nonzero NN");
  Status = gBS->OpenProtocolInformation (Controller, &gEfiNvmExpressPassThruProtocolGuid, &Info, &Count);
  if (!EFI_ERROR (Status)) {
    for (UINTN I = 0; I < Count; ++I) {
      if (Info[I].Attributes & EFI_OPEN_PROTOCOL_BY_CHILD_CONTROLLER) {
        ++Children;
        if (Info[I].AgentHandle == Agent) Child = Info[I].ControllerHandle;
      }
    }
  }
  if (Info) FreePool (Info);
  Check (Children == 1 && Child, "one_child", "Exactly one namespace for winning agent");
  if (!Child) goto Done;
  Status = gBS->HandleProtocol (Child, &gEfiBlockIoProtocolGuid, (VOID **)&Block);
  if (!EFI_ERROR (Status)) Status = Block->ReadBlocks (Block, Block->Media->MediaId, 1, 512, Data);
  Check (!EFI_ERROR (Status) && CompareMem (Data, "EFI PART", 8) == 0,
         "read_gpt", "Block I/O LBA 1 contains GPT signature");
  if (Execute) {
    EFI_DEVICE_PATH_PROTOCOL *Base = DevicePathFromHandle (Child);
    VOID *Marker = NULL;
    BOOLEAN Ran = FALSE;
    Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid, NULL, &Count, &Volumes);
    if (!EFI_ERROR (Status) && Base) {
      UINTN Prefix = GetDevicePathSize (Base) - END_DEVICE_PATH_LENGTH;
      for (UINTN I = 0; I < Count; ++I) {
        EFI_HANDLE Payload;
        EFI_DEVICE_PATH_PROTOCOL *Vol = DevicePathFromHandle (Volumes[I]), *Path;
        if (!Vol || GetDevicePathSize (Vol) <= Prefix + END_DEVICE_PATH_LENGTH ||
            CompareMem (Base, Vol, Prefix) != 0) continue;
        Path = FileDevicePath (Volumes[I], L"\\EFI\\BOOT\\BOOTX64.EFI");
        if (!Path) continue;
        Status = gBS->LoadImage (FALSE, Parent, Path, NULL, 0, &Payload);
        FreePool (Path);
        if (!EFI_ERROR (Status)) Status = gBS->StartImage (Payload, NULL, NULL);
        Ran = (BOOLEAN)(!EFI_ERROR (Status) &&
              !EFI_ERROR (gBS->LocateProtocol (&mStubGuiRanGuid, NULL, &Marker)));
        break;
      }
    }
    if (Volumes) FreePool (Volumes);
    Check (Ran, "nvme_esp_boot", "StartImage executed payload from this namespace GPT ESP");
  }
Done:
  FreePages (Data, 1);
}

STATIC UINT32 Faults;
STATIC EFI_LOCATE_PROTOCOL OriginalLocate;
STATIC UINTN ResetLookups;

// Guest-only fault injection. All unrelated protocols pass through unchanged.
STATIC EFI_STATUS EFIAPI
HideReset (EFI_GUID *Guid, VOID *Registration, VOID **Interface)
{
  if (CompareGuid (Guid, &gEfiResetNotificationProtocolGuid)) {
    ++ResetLookups;
    *Interface = NULL;
    return EFI_NOT_FOUND;
  }
  return OriginalLocate (Guid, Registration, Interface);
}
STATIC VOID
TestNvme (EFI_HANDLE Parent, EFI_FILE_PROTOCOL *Root, CONST CHAR8 *Scenario)
{
  EFI_GUID PolicyId = C612_NVME_POLICY_GUID, FaultId = C612_NVME_FAULT_GUID;
  EFI_GUID Project = C612_NVME_FILE_GUID;
  EFI_GUID Ovmf = {0x5BE3BDF4,0x53CF,0x46A3,{0xA6,0xA9,0x73,0xC3,0x4A,0x6E,0x5E,0xE3}};
  C612_NVME_POLICY_PROTOCOL *Policy = NULL;
  C612_MOD_CONFIG Config;
  EFI_HANDLE Candidate, *Handles = NULL;
  EFI_DRIVER_BINDING_PROTOCOL *Binding;
  EFI_STATUS Status;
  UINTN Count, Seen = 0;
  BOOLEAN Negative = FALSE;
#define IS_CASE(S) (AsciiStrCmp (Scenario, "nvme-" S) == 0)
  BOOLEAN Missing = IS_CASE ("missing") || IS_CASE ("invalid") || IS_CASE ("cross-board");
  BOOLEAN Rollback = IS_CASE ("rollback");
  UINT8 Expected = IS_CASE ("native") ? NvmeNoPlatform :
                   IS_CASE ("ioerror") ? NvmeWatchdogError :
                   IS_CASE ("disabled") || IS_CASE ("production") ? NvmeDisabled :
                   IS_CASE ("crc") || IS_CASE ("version") ? NvmeBadConfig :
                   IS_CASE ("prior") || IS_CASE ("boot3") || IS_CASE ("latched") ? NvmeSafeMode :
                   IS_CASE ("legacy") || IS_CASE ("csm") || IS_CASE ("rom") ? NvmeLegacyOrUnknown : NvmeAllowed;
  BOOLEAN Want = (BOOLEAN)(!Missing && !Rollback && Expected == NvmeAllowed);
  SeedSetupStores (1);
  if (!IS_CASE ("boot2") && !IS_CASE ("boot3")) {
    C612ModConfigInitDefaults (&Config);
    Config.Edk2NvmeEnable = Expected == NvmeDisabled ? 0 : 1;
    if (IS_CASE ("prior")) Config.Watchdog.BootAttemptCount = 2;
    if (IS_CASE ("latched")) Config.Watchdog.SafeModeActive = 1;
    if (IS_CASE ("version")) Config.Version = 0x201;
    WriteModConfigRaw (&Config);
    if (IS_CASE ("crc")) {
      Config.Crc32 ^= 1;
      gRT->SetVariable (C612_MOD_CONFIG_NAME, &gC612ModConfigGuid, 7, sizeof (Config), &Config);
    }
  }
  if (IS_CASE ("legacy") || IS_CASE ("csm") || IS_CASE ("rom")) {
    UINT8 Setup[C612_SETUP_SIZE];
    ZeroMem (Setup, sizeof (Setup));
    Setup[0xDB] = (UINT8)!IS_CASE ("legacy");
    Setup[0x54] = (UINT8)IS_CASE ("csm");
    Setup[0x25C] = (UINT8)IS_CASE ("rom");
    gRT->SetVariable (L"Setup", &gC612SetupVarStoreGuid, 7, sizeof (Setup), Setup);
  }
  if (IS_CASE ("ioerror")) {
    mSavedSet = gRT->SetVariable;
    gRT->SetVariable = CountVariable;
  }
  if (!Missing) LoadTestDriver (Parent, Root, L"\\C612ModInitDxe.efi");
  if (IS_CASE ("ioerror")) gRT->SetVariable = mSavedSet;
  Status = gBS->LocateProtocol (&PolicyId, NULL, (VOID **)&Policy);
  if (Policy) LogFmt ("NVME reason=%u allow=%u safe=%u\n", Policy->Reason, Policy->AllowEdk2Nvme, Policy->SafeMode);
  Check (Missing ? Status == EFI_NOT_FOUND :
         (!EFI_ERROR (Status) && Policy && Policy->Reason == Expected &&
          Policy->AllowEdk2Nvme == (Expected == NvmeAllowed)), "latched_policy", Scenario);
  if (IS_CASE ("boot1") || IS_CASE ("boot2") || IS_CASE ("boot3")) {
    Status = C612ModConfigLoad (&Config, NULL);
    Check (!EFI_ERROR (Status) && Config.Watchdog.BootAttemptCount == (IS_CASE ("boot1") ? 1 : 2) &&
           Config.Watchdog.SafeModeActive == IS_CASE ("boot3"), "boot_count", Scenario);
  }
  if (IS_CASE ("invalid")) {
    STATIC C612_NVME_POLICY_PROTOCOL Malformed;
    EFI_HANDLE H = NULL;
    Malformed.AllowEdk2Nvme = 1;
    Malformed.Reason = NvmeAllowed;
    Check (!EFI_ERROR (gBS->InstallProtocolInterface (&H, &PolicyId, EFI_NATIVE_INTERFACE, &Malformed)),
           "invalid_policy_installed", Scenario);
  }
  if (IS_CASE ("cross-board")) {
    STATIC C612_NVME_POLICY_PROTOCOL PeerPolicy;
    EFI_GUID Peer = C612_PEER_NVME_POLICY_GUID;
    EFI_HANDLE H = NULL;
    PeerPolicy.Magic = C612_NVME_MAGIC;
    PeerPolicy.Size = sizeof (PeerPolicy);
    PeerPolicy.Revision = 1;
    PeerPolicy.Reason = NvmeAllowed;
    PeerPolicy.AllowEdk2Nvme = 1;
    Check (!EFI_ERROR (gBS->InstallProtocolInterface (&H, &Peer, EFI_NATIVE_INTERFACE, &PeerPolicy)),
           "foreign_policy_installed", Scenario);
  }
  Candidate = LoadTestDriver (Parent, Root, L"\\Candidate.efi");
  if (!Candidate) return;
  Status = gBS->HandleProtocol (Candidate, &gEfiDriverBindingProtocolGuid, (VOID **)&Binding);
  Check (!EFI_ERROR (Status) && Binding->Version == (IS_CASE ("production") ? 0x10U : 0x11U), "version", "OVMF arbitration driver");
  if (EFI_ERROR (Status)) return;
  if (Rollback) {
    EFI_HANDLE Hook = NULL;
    gBS->InstallProtocolInterface (&Hook, &FaultId, EFI_NATIVE_INTERFACE, &Faults);
  }
  Status = gBS->LocateHandleBuffer (ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles);
  if (EFI_ERROR (Status)) { Check (FALSE, "pci_handles", Scenario); return; }
  for (UINTN I = 0; I < Count; ++I) {
    EFI_HANDLE H = Handles[I], Agent;
    EFI_GUID File;
    EFI_PCI_IO_PROTOCOL *Io;
    UINT32 Class;
    CONST CHAR8 *Name;
    if (EFI_ERROR (gBS->HandleProtocol (H, &gEfiPciIoProtocolGuid, (VOID **)&Io)) ||
        EFI_ERROR (Io->Pci.Read (Io, EfiPciIoWidthUint32, 8, 1, &Class))) continue;
    if ((Class >> 8) != 0x010802) {
      if (!Negative && Binding->Supported (Binding, H, NULL) == EFI_UNSUPPORTED) Negative = TRUE;
      continue;
    }
    // Detach only the scratch NVMe controller, never the USB harness.
    gBS->DisconnectController (H, NULL, NULL);
    Name = NvmeOwner (H, &Agent, &File);
    Check (!AsciiStrCmp (Name, "Unbound"), "unbound", "No pre-existing NVMe owner");
    Status = Binding->Supported (Binding, H, NULL);
    Check (Want || Rollback ? Status == EFI_SUCCESS : Status == EFI_UNSUPPORTED, "supported", Scenario);
    if (!Want && !Rollback) {
      Status = Binding->Start (Binding, H, NULL);
      Check (Status == EFI_UNSUPPORTED && !AsciiStrCmp (NvmeOwner (H, &Agent, &File), "Unbound"),
             "start_denied_before_binding", Scenario);
    }
    if (Rollback) {
      VOID *Pass;
      Status = Binding->Start (Binding, H, NULL);
      Check (Status == EFI_DEVICE_ERROR && Faults &&
             !AsciiStrCmp (NvmeOwner (H, &Agent, &File), "Unbound") &&
             EFI_ERROR (gBS->HandleProtocol (H, &gEfiNvmExpressPassThruProtocolGuid, &Pass)),
             "rollback", "Injected failure after publication released bus and pass thru");
    }
    if (IS_CASE ("noreset")) {
      OriginalLocate = gBS->LocateProtocol;
      gBS->LocateProtocol = HideReset;
    }
    Status = gBS->ConnectController (H, NULL, NULL, TRUE);
    if (IS_CASE ("noreset")) {
      gBS->LocateProtocol = OriginalLocate;
      Check (ResetLookups > 0, "missing_reset_notification", "Optional protocol absent during Start");
    }
    Name = NvmeOwner (H, &Agent, &File);
    LogFmt ("NVME owner=%a file=%g connect=%r\n", Name, &File, Status);
    Check (!EFI_ERROR (Status) && CompareGuid (&File, Want ? &Project : &Ovmf) &&
           (Want ? Agent == Candidate : Agent != Candidate), "by_driver", Scenario);
    CheckNamespace (Parent, H, Agent, (BOOLEAN)(Seen == 0));
    ++Seen;
  }
  FreePool (Handles);
  Check (Negative, "non_nvme", "Unsupported PCI device rejected");
  Check (Seen == (IS_CASE ("multi") ? 2U : 1U), "controllers", Scenario);
#undef IS_CASE
}
