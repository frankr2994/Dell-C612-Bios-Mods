#include <Uefi.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/IoLib.h>
#include <Library/PrintLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Protocol/LoadedImage.h>
#include <Protocol/SimpleFileSystem.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/Smbios.h>
#include <Protocol/PciIo.h>
#include <Protocol/PciRootBridgeIo.h>
#include <Protocol/SmbusHc.h>
#include <Protocol/Cpu.h>
#include "Config.h"

extern UINT64 EFIAPI SafeReadMsr64Asm(IN UINT32 Index);
extern UINT8 gSafeRdmsrRip[];
extern UINT8 gSafeRdmsrResumeRip[];

STATIC EFI_GUID StoreGuid = {0xec87d643, 0xeba4, 0x4bb5, {0xa1, 0xe5, 0x3f, 0x3e, 0x36, 0xb2, 0x0d, 0xa9}};
STATIC EFI_FILE_PROTOCOL *Root, *Log;
STATIC BOOLEAN Failed, Board, Virtual;
STATIC UINT32 Sig, PackageCores;
STATIC CHAR8 *ProfileName = "physical / unmodified";

STATIC EFI_CPU_ARCH_PROTOCOL *gCpuArch = NULL;
STATIC BOOLEAN gGpHandlerInstalled = FALSE;
STATIC volatile BOOLEAN gMsrProbeActive = FALSE;
STATIC volatile BOOLEAN gMsrFaulted = FALSE;
STATIC volatile UINT32 gGpCatchCount = 0;

typedef struct {
  UINT32 Signature;
  UINT64 Flex;
  UINT8 Ecc, ReBar;
} MOCK_CAPS;

typedef struct {
  UINT32 Index;
  CONST CHAR8 *Name;
  UINT8 Flags;
} MSR_SPEC;

#define MSR_FLAG_ALWAYS    0x00
#define MSR_FLAG_DTS       0x01
#define MSR_FLAG_PTM       0x02
#define MSR_FLAG_OPTIONAL  0x04

STATIC VOID Line(CONST CHAR8 *Fmt, ...) {
  CHAR8 Buffer[512];
  VA_LIST Args;
  UINTN Count, Length;
  VA_START(Args, Fmt);
  Length = AsciiVSPrint(Buffer, sizeof(Buffer), Fmt, Args);
  VA_END(Args);
  Count = Length;
  if (EFI_ERROR(Log->Write(Log, &Count, Buffer)) || Count != Length) {
    Failed = TRUE;
  }
}

STATIC VOID EFIAPI GpFaultHandler(
  IN EFI_EXCEPTION_TYPE InterruptType,
  IN EFI_SYSTEM_CONTEXT SystemContext
  )
{
  (VOID)InterruptType;
  if (gMsrProbeActive &&
      SystemContext.SystemContextX64 != NULL &&
      SystemContext.SystemContextX64->Rip == (UINTN)gSafeRdmsrRip) {
    gMsrFaulted = TRUE;
    gGpCatchCount++;
    SystemContext.SystemContextX64->Rax = 0;
    SystemContext.SystemContextX64->Rdx = 0;
    SystemContext.SystemContextX64->Rip = (UINTN)gSafeRdmsrResumeRip;
    return;
  }
  CpuDeadLoop();
}

STATIC EFI_STATUS InstallGpHandler(VOID) {
  EFI_STATUS S;
  S = gBS->LocateProtocol(&gEfiCpuArchProtocolGuid, NULL, (VOID **)&gCpuArch);
  if (EFI_ERROR(S) || gCpuArch == NULL) {
    Line("GP handler locate EFI_CPU_ARCH_PROTOCOL failed: %r\r\n", S);
    return S;
  }
  S = gCpuArch->RegisterInterruptHandler(gCpuArch, EXCEPT_X64_GP_FAULT, GpFaultHandler);
  if (S == EFI_ALREADY_STARTED) {
    (VOID)gCpuArch->RegisterInterruptHandler(gCpuArch, EXCEPT_X64_GP_FAULT, NULL);
    S = gCpuArch->RegisterInterruptHandler(gCpuArch, EXCEPT_X64_GP_FAULT, GpFaultHandler);
  }
  if (!EFI_ERROR(S)) {
    gGpHandlerInstalled = TRUE;
  }
  Line("GP handler installed=%r rip=0x%lx resume=0x%lx\r\n",
       S, (UINT64)(UINTN)gSafeRdmsrRip, (UINT64)(UINTN)gSafeRdmsrResumeRip);
  return S;
}

STATIC VOID UninstallGpHandler(VOID) {
  if (gGpHandlerInstalled && gCpuArch != NULL) {
    (VOID)gCpuArch->RegisterInterruptHandler(gCpuArch, EXCEPT_X64_GP_FAULT, NULL);
    gGpHandlerInstalled = FALSE;
  }
}

STATIC BOOLEAN SafeReadMsr64(IN UINT32 Index, OUT UINT64 *Value) {
  UINT64 Result;
  if (!gGpHandlerInstalled || Value == NULL) {
    return FALSE;
  }
  gMsrFaulted = FALSE;
  gMsrProbeActive = TRUE;
  MemoryFence();
  Result = SafeReadMsr64Asm(Index);
  MemoryFence();
  gMsrProbeActive = FALSE;
  if (gMsrFaulted) {
    *Value = 0;
    return FALSE;
  }
  *Value = Result;
  return TRUE;
}

// Refuse to overwrite existing evidence. A repeat run gets a new directory.
STATIC EFI_STATUS OpenRun(EFI_HANDLE Image) {
  EFI_LOADED_IMAGE_PROTOCOL *Loaded;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *Fs;
  EFI_FILE_PROTOCOL *Volume, *Dir, *Test;
  EFI_STATUS S;
  UINTN I, J;
  CHAR16 Name[32];
  CHAR16 *Files[] = {L"T5810Probe.log", L"IntelSetup.bin", L"Setup.bin"};
  S = gBS->HandleProtocol(Image, &gEfiLoadedImageProtocolGuid, (VOID **)&Loaded);
  if (EFI_ERROR(S)) return S;
  S = gBS->HandleProtocol(Loaded->DeviceHandle, &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Fs);
  if (EFI_ERROR(S)) return S;
  S = Fs->OpenVolume(Fs, &Volume);
  if (EFI_ERROR(S)) return S;
  Dir = Volume;
  for (I = 0; I < 1000; I++) {
    if (I) {
      UnicodeSPrint(Name, sizeof(Name), L"Probe%03u", (UINT32)I);
      S = Volume->Open(Volume, &Test, Name, EFI_FILE_MODE_READ, 0);
      if (!EFI_ERROR(S)) { Test->Close(Test); continue; }
      if (S != EFI_NOT_FOUND) break;
      S = Volume->Open(Volume, &Dir, Name, EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, EFI_FILE_DIRECTORY);
      if (EFI_ERROR(S)) break;
    }
    for (J = 0; J < 3; J++) {
      S = Dir->Open(Dir, &Test, Files[J], EFI_FILE_MODE_READ, 0);
      if (!EFI_ERROR(S)) { Test->Close(Test); break; }
      if (S != EFI_NOT_FOUND) break;
    }
    if (J == 3) {
      Root = Dir;
      if (I) { Print(L"Results in \\%s\r\n", Name); Volume->Close(Volume); }
      return Root->Open(Root, &Log, Files[0], EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
    }
    if (I) Dir->Close(Dir);
  }
  Volume->Close(Volume);
  return EFI_ACCESS_DENIED;
}

typedef struct { UINT16 Offset; UINT8 Width; CHAR8 *Label; } FIELD;
#include "Fields.h"

STATIC VOID Store(CHAR16 *Name, CHAR16 *Path, UINTN Expected, FIELD *Fields, UINTN N) {
  UINTN Size = 0, I, Len;
  UINT32 Attr = 0, V;
  EFI_STATUS S;
  EFI_FILE_PROTOCOL *F;
  UINT8 *Data;
  S = gRT->GetVariable(Name, &StoreGuid, &Attr, &Size, NULL);
  if (S != EFI_BUFFER_TOO_SMALL || Size == 0 || Size > 65536) {
    Line("%s %g %r bytes=%u backup skipped\r\n", Name, &StoreGuid, S, (UINT32)Size);
    if (S != EFI_NOT_FOUND) Failed = TRUE;
    return;
  }
  Data = AllocatePool(Size);
  if (!Data) { Failed = TRUE; return; }
  S = gRT->GetVariable(Name, &StoreGuid, &Attr, &Size, Data);
  Line("%s %g size=0x%x attr=0x%x read=%r writable=unknown\r\n", Name, &StoreGuid, (UINT32)Size, Attr, S);
  if (!EFI_ERROR(S)) {
    S = Root->Open(Root, &F, Path, EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
    if (!EFI_ERROR(S)) {
      Len = Size;
      S = F->Write(F, &Len, Data);
      if (Len != Size) S = EFI_DEVICE_ERROR;
      if (EFI_ERROR(F->Flush(F))) S = EFI_DEVICE_ERROR;
      F->Close(F);
    }
    Line("backup %s %r\r\n", Path, S);
    if (Size == Expected && Board) {
      for (I = 0; I < N; I++) {
        if (Fields[I].Offset + Fields[I].Width > Size || Fields[I].Width > 4) { Failed = TRUE; continue; }
        V = 0;
        CopyMem(&V, Data + Fields[I].Offset, Fields[I].Width);
        Line("  0x%04x [%u] 0x%x %a\r\n", Fields[I].Offset, Fields[I].Width * 8, V, Fields[I].Label);
      }
    } else {
      Line("A34 decode suppressed (identity, revision or size mismatch)\r\n");
    }
  }
  if (EFI_ERROR(S)) Failed = TRUE;
  FreePool(Data);
}

STATIC CHAR8 *Str(EFI_SMBIOS_TABLE_HEADER *H, UINT8 Id) {
  CHAR8 *P = (CHAR8 *)H + H->Length;
  if (!Id) return "";
  while (*P && --Id) P += AsciiStrLen(P) + 1;
  return *P ? P : "";
}

STATIC VOID SystemInfo(VOID) {
  EFI_SMBIOS_PROTOCOL *Sm;
  EFI_SMBIOS_TABLE_HEADER *H;
  EFI_SMBIOS_HANDLE Handle = 0xfffe;
  EFI_GRAPHICS_OUTPUT_PROTOCOL *G;
  EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *M;
  UINTN Size;
  UINT32 I;
  UINT8 *B;
  BOOLEAN A34 = FALSE, Dell = FALSE;
  if (!EFI_ERROR(gBS->LocateProtocol(&gEfiSmbiosProtocolGuid, NULL, (VOID **)&Sm))) {
    while (!EFI_ERROR(Sm->GetNext(Sm, &Handle, NULL, &H, NULL))) {
      B = (UINT8 *)H;
      if (H->Length < 8) continue;
      if (H->Type == 0) {
        Line("SMBIOS0 vendor=%a BIOS=%a\r\n", Str(H, B[4]), Str(H, B[5]));
        A34 = AsciiStrCmp(Str(H, B[5]), "A34") == 0;
      }
      if (H->Type == 1 || H->Type == 2) {
        Line("SMBIOS%u vendor=%a product=%a revision=%a\r\n", H->Type, Str(H, B[4]), Str(H, B[5]), Str(H, B[6]));
        if (H->Type == 1 && AsciiStrStr(Str(H, B[4]), "Dell") && AsciiStrStr(Str(H, B[5]), "5810")) Dell = TRUE;
      }
      if (H->Type == 17 && H->Length >= 21) {
        Line("SMBIOS17 %a sizeRaw=%x total/data=%u/%u type=%x detail=%x speed=%u part=%a\r\n",
             Str(H, B[16]), ReadUnaligned16((UINT16 *)(B + 12)), ReadUnaligned16((UINT16 *)(B + 8)), ReadUnaligned16((UINT16 *)(B + 10)),
             B[18], ReadUnaligned16((UINT16 *)(B + 19)), H->Length >= 23 ? ReadUnaligned16((UINT16 *)(B + 21)) : 0, H->Length >= 27 ? Str(H, B[26]) : "");
      }
      if ((H->Type == 26 || H->Type == 28) && H->Length >= 0x16) {
        Line("SMBIOS%u sensor=%a status/location=%x nominalRaw=%x (not live)\r\n",
             H->Type, Str(H, B[4]), B[5], ReadUnaligned16((UINT16 *)(B + 20)));
      }
      if (H->Type == 27 && H->Length >= 14) {
        Line("SMBIOS27 cooling device=%x nominalRaw=%x (not live)\r\n", B[6], ReadUnaligned16((UINT16 *)(B + 12)));
      }
    }
  } else {
    Line("SMBIOS protocol unavailable\r\n");
  }
  Board = Dell && A34;
  if (!EFI_ERROR(gBS->LocateProtocol(&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&G)) && G->Mode) {
    for (I = 0; I < G->Mode->MaxMode; I++) {
      if (!EFI_ERROR(G->QueryMode(G, I, &Size, &M))) {
        Line("GOP %u %ux%u format=%u active=%u\r\n", I, M->HorizontalResolution, M->VerticalResolution, M->PixelFormat, I == G->Mode->Mode);
        FreePool(M);
      }
    }
  } else {
    Line("GOP unavailable\r\n");
  }
}

STATIC VOID Cpu(VOID) {
  UINT32 A, B, C, D, Max, I, Model, Family, Core = 0, Logical = 0;
  UINT32 ThermEax = 0;
  CHAR8 Brand[49] = {0};
  // Audited Haswell-EP (0x306F2) & Broadwell-EP (0x406F1) MSR table.
  STATIC CONST MSR_SPEC Msrs[] = {
    {0x03a, "IA32_FEATURE_CONTROL",      MSR_FLAG_ALWAYS},
    {0x0ce, "MSR_PLATFORM_INFO",         MSR_FLAG_ALWAYS},
    {0x13a, "MSR_BOOT_GUARD_SACM_INFO",  MSR_FLAG_OPTIONAL},
    {0x150, "MSR_OC_MAILBOX",            MSR_FLAG_OPTIONAL},
    {0x194, "MSR_FLEX_RATIO",            MSR_FLAG_ALWAYS},
    {0x1a2, "MSR_TEMPERATURE_TARGET",    MSR_FLAG_ALWAYS},
    {0x19c, "IA32_THERM_STATUS",         MSR_FLAG_DTS},
    {0x1b1, "IA32_PACKAGE_THERM_STATUS", MSR_FLAG_PTM},
    {0x1ad, "MSR_TURBO_RATIO_LIMIT",     MSR_FLAG_ALWAYS},
    {0x1ae, "MSR_TURBO_RATIO_LIMIT1",    MSR_FLAG_OPTIONAL},
    {0x1af, "MSR_TURBO_RATIO_LIMIT2",    MSR_FLAG_OPTIONAL},
    {0x606, "MSR_RAPL_POWER_UNIT",       MSR_FLAG_ALWAYS},
    {0x610, "MSR_PKG_POWER_LIMIT",       MSR_FLAG_ALWAYS},
    {0x611, "MSR_PKG_ENERGY_STATUS",     MSR_FLAG_ALWAYS},
    {0x620, "MSR_UNCORE_RATIO_LIMIT",    MSR_FLAG_OPTIONAL},
  };
  UINT64 Value;
  BOOLEAN Intel, HasDts = FALSE, HasPtm = FALSE;
  UINT32 TjMax = 0, PwrUnitShift = 3;

  AsmCpuid(0, &Max, &B, &C, &D);
  Intel = (B == 0x756e6547 && D == 0x49656e69 && C == 0x6c65746e);
  AsmCpuid(1, &Sig, &B, &C, &D);
  Virtual = (C & BIT31) != 0;
  Family = (Sig >> 8) & 15;
  Model = ((Sig >> 12) & 0xf0) | ((Sig >> 4) & 15);
  AsmCpuid(0x80000000, &A, NULL, NULL, NULL);
  if (A >= 0x80000004) {
    for (I = 0; I < 3; I++) {
      UINT32 Words[4];
      AsmCpuid(0x80000002 + I, &Words[0], &Words[1], &Words[2], &Words[3]);
      CopyMem(Brand + I * 16, Words, 16);
    }
  }
  if (Max >= 6) {
    AsmCpuid(6, &ThermEax, NULL, NULL, NULL);
    HasDts = (ThermEax & BIT0) != 0;
    HasPtm = (ThermEax & BIT6) != 0;
  }
  if (Max >= 11) {
    AsmCpuidEx(11, 0, NULL, &Core, NULL, NULL);
    AsmCpuidEx(11, 1, NULL, &Logical, NULL, NULL);
  }
  PackageCores = Core ? (Logical / Core) : 0;
  Line("CPU %a signature=%x family=%u model=%x stepping=%u cores/package=%u (0 unknown) hypervisor=%u dts=%u ptm=%u\r\n",
       Brand, Sig, Family, Model, Sig & 15, PackageCores, Virtual, HasDts, HasPtm);
  Print(L"CPU %a  CPUID %x\r\n", Brand, Sig);

  if (!Board || Virtual || !Intel || Family != 6 || !(D & BIT5) || (Sig != 0x306f2 && Sig != 0x406f1)) {
    Line("MSRs skipped: require native Dell 5810 A34 and production EP signature\r\n");
    return;
  }
  if (!gGpHandlerInstalled) {
    Line("MSRs skipped: #GP recovery handler unavailable\r\n");
    return;
  }

  for (I = 0; I < ARRAY_SIZE(Msrs); I++) {
    if ((Msrs[I].Flags & MSR_FLAG_DTS) && !HasDts) {
      Line("MSR 0x%x (%a) skipped (CPUID.06H DTS=0)\r\n", Msrs[I].Index, Msrs[I].Name);
      continue;
    }
    if ((Msrs[I].Flags & MSR_FLAG_PTM) && !HasPtm) {
      Line("MSR 0x%x (%a) skipped (CPUID.06H PTM=0)\r\n", Msrs[I].Index, Msrs[I].Name);
      continue;
    }
    if (!SafeReadMsr64(Msrs[I].Index, &Value)) {
      Line("MSR 0x%x (%a) = GP_FAULT\r\n", Msrs[I].Index, Msrs[I].Name);
      continue;
    }
    Line("MSR 0x%x (%a) = 0x%016lx\r\n", Msrs[I].Index, Msrs[I].Name, Value);
    if (Msrs[I].Index == 0xce) {
      Line("  PlatformInfo maxNonTurbo=%u minRatio=%u progRatio=%u progTdp=%u\r\n",
           (UINT32)((Value >> 8) & 0xff), (UINT32)((Value >> 40) & 0xff),
           (UINT32)((Value >> 28) & 1), (UINT32)((Value >> 29) & 1));
    } else if (Msrs[I].Index == 0x194) {
      Line("  OC lock=%u fused bins=%u flexEn=%u flexRatio=%u\r\n",
           (UINT32)((Value >> 20) & 1), (UINT32)((Value >> 17) & 7),
           (UINT32)((Value >> 16) & 1), (UINT32)((Value >> 8) & 0xff));
    } else if (Msrs[I].Index == 0x150) {
      Line("  Mailbox snapshot only, no commands sent. Offsets unknown.\r\n");
    } else if (Msrs[I].Index == 0x1a2) {
      TjMax = (UINT32)((Value >> 16) & 0xff);
      Line("  TjMax=%u C\r\n", TjMax);
    } else if (Msrs[I].Index == 0x19c && TjMax) {
      UINT32 Delta = (UINT32)((Value >> 16) & 0x7f);
      Line("  CoreTemp valid=%u delta=%u temp=%u C\r\n",
           (UINT32)((Value >> 31) & 1), Delta, (TjMax > Delta) ? (TjMax - Delta) : 0);
    } else if (Msrs[I].Index == 0x1b1 && TjMax) {
      UINT32 Delta = (UINT32)((Value >> 16) & 0x7f);
      Line("  PkgTemp valid=%u delta=%u temp=%u C\r\n",
           (UINT32)((Value >> 31) & 1), Delta, (TjMax > Delta) ? (TjMax - Delta) : 0);
    } else if (Msrs[I].Index == 0x606) {
      PwrUnitShift = (UINT32)(Value & 0xf);
      Line("  RAPL powerShift=%u energyShift=%u timeShift=%u\r\n",
           PwrUnitShift, (UINT32)((Value >> 8) & 0x1f), (UINT32)((Value >> 16) & 0xf));
    } else if (Msrs[I].Index == 0x610) {
      UINT32 Pl1 = (UINT32)(Value & 0x7fff);
      UINT32 Pl2 = (UINT32)((Value >> 32) & 0x7fff);
      UINT32 Div = (PwrUnitShift < 16) ? (1U << PwrUnitShift) : 8U;
      Line("  RAPL PL1=%uW (en=%u clamp=%u) PL2=%uW (en=%u clamp=%u) lock=%u\r\n",
           Pl1 / Div, (UINT32)((Value >> 15) & 1), (UINT32)((Value >> 16) & 1),
           Pl2 / Div, (UINT32)((Value >> 47) & 1), (UINT32)((Value >> 48) & 1),
           (UINT32)((Value >> 63) & 1));
    } else if (Msrs[I].Index == 0x620) {
      Line("  Uncore ratio min=%u max=%u\r\n",
           (UINT32)((Value >> 8) & 0x7f), (UINT32)(Value & 0x7f));
    }
  }
}

STATIC BOOLEAN Read32(EFI_PCI_IO_PROTOCOL *P, UINT32 O, UINT32 *V) {
  return !EFI_ERROR(P->Pci.Read(P, EfiPciIoWidthUint32, O, 1, V));
}

STATIC BOOLEAN RbRead32(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *R, UINT32 Bus, UINT32 Dev, UINT32 Fn, UINT32 Reg, UINT32 *V) {
  UINT64 Addr;
  if (Reg < 0x100) {
    Addr = EFI_PCI_ADDRESS(Bus, Dev, Fn, Reg);
  } else {
    Addr = ((UINT64)Reg << 32) | EFI_PCI_ADDRESS(Bus, Dev, Fn, 0);
  }
  return !EFI_ERROR(R->Pci.Read(R, EfiPciWidthUint32, Addr, 1, V));
}

STATIC VOID DecodeImcRegisters(EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *R, UINT32 Bus, UINT32 Dev, UINT32 Fn) {
  UINT32 Off, V;
  if ((Dev == 19 || Dev == 22) && Fn == 0) {
    if (RbRead32(R, Bus, Dev, Fn, 0x7c, &V) && V != MAX_UINT32) {
      Line("  MCMTR=0x%08x close_pg=%u ecc_en=%u dir_en=%u ddr4_cand=%u\r\n",
           V, V & 1, (V >> 2) & 1, (V >> 3) & 1, (V >> 14) & 1);
    }
  }
  if ((Dev == 19 || Dev == 22) && Fn >= 2 && Fn <= 5) {
    for (Off = 0x80; Off <= 0x88; Off += 4) {
      if (RbRead32(R, Bus, Dev, Fn, Off, &V) && V != MAX_UINT32 && V != 0) {
        Line("  DIMMMTR_%u (0x%02x)=0x%08x pop=%u ranks=%u widthCode=%u ra=%u ca=%u\r\n",
             (Off - 0x80) / 4, Off, V, (V >> 14) & 1, 1U << ((V >> 12) & 3),
             (V >> 5) & 3, (V >> 2) & 7, V & 3);
      }
    }
  }
  if ((Dev == 20 || Dev == 21 || Dev == 23 || Dev == 24) && Fn <= 1) {
    Line("  IMC channel ext 0x200..0x23c raw dwords:\r\n");
    for (Off = 0x200; Off < 0x240; Off += 4) {
      if (!RbRead32(R, Bus, Dev, Fn, Off, &V) || V == MAX_UINT32) continue;
      Line("   %03x=%08x\r\n", Off, V);
      if (Off == 0x200 && V != 0) {
        // Intel HSW/BDW-EP TCDBP (0x200) candidate primary timing bitfields; verify against raw hex on live run.
        Line("   TCDBP_cand t_rp=%u t_rcd=%u t_cl=%u t_ras=%u t_cwl=%u\r\n",
             V & 0x1f, (V >> 5) & 0x1f, (V >> 10) & 0x1f, (V >> 15) & 0x7f, (V >> 22) & 0x1f);
      } else if (Off == 0x210 && V != 0) {
        // Intel HSW/BDW-EP TCRFP (0x210) documented fields.
        Line("   TCRFP t_cwl_adj=%u shift_odt_early=%u t_rwdr=%u t_odt_oe=%u t_cs_oe=%u\r\n",
             (V >> 8) & 7, (V >> 11) & 1, (V >> 12) & 0xf, (V >> 24) & 0xf, (V >> 28) & 0xf);
      }
    }
  }
}

// A root bridge may expose uncore functions that PciBus did not bind.
STATIC VOID Uncore(VOID) {
  EFI_HANDLE *Handles;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *R;
  UINTN N, I;
  UINT32 Bus, Dev, Fn, Off, V, Id, Count = 0;
  UINT32 DidHi;
  if (!Board || Virtual || (Sig != 0x306f2 && Sig != 0x406f1)) return;
  DidHi = (Sig == 0x306f2) ? 0x2fU : 0x6fU;
  if (EFI_ERROR(gBS->LocateHandleBuffer(ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &N, &Handles))) return;
  for (I = 0; I < N; I++) {
    if (EFI_ERROR(gBS->HandleProtocol(Handles[I], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&R))) continue;
    for (Bus = 0; Bus < 256; Bus++) {
      if (!RbRead32(R, Bus, 30, 3, 0, &Id) || (Id & 65535) != 0x8086 || (Id >> 24) != DidHi) continue;
      Count++;
      Line("Root IO segment=%u PCU candidate bus=%02x id=%08x\r\n", R->SegmentNumber, Bus, Id);
      for (Off = 0x84; Off <= 0x94; Off += 4) {
        if (RbRead32(R, Bus, 30, 3, Off, &V) && V != MAX_UINT32) {
          Line(" CAPID%u=%08x\r\n", (Off - 0x84) / 4, V);
        }
      }
      if (RbRead32(R, Bus, 30, 1, 0, &Id) && (Id & 65535) == 0x8086 && (Id >> 24) == DidHi) {
        if (RbRead32(R, Bus, 30, 1, 0x98, &V) && V != MAX_UINT32) {
          Line(" PCU1 MC_BIOS_REQ(0x98)=%08x\r\n", V);
        }
        if (RbRead32(R, Bus, 30, 1, 0x9c, &V) && V != MAX_UINT32) {
          Line(" PCU1 MC_BIOS_DATA(0x9c)=%08x\r\n", V);
        }
      }
      for (Dev = 19; Dev <= 24; Dev++) {
        for (Fn = 0; Fn < 8; Fn++) {
          if (!RbRead32(R, Bus, Dev, Fn, 0, &Id) || (Id & 65535) != 0x8086 || (Id >> 24) != DidHi) continue;
          Line(" IMC region %02x:%02x.%u id=%08x\r\n", Bus, Dev, Fn, Id);
          DecodeImcRegisters(R, Bus, Dev, Fn);
          for (Off = 0x40; Off < 0x100; Off += 4) {
            if (!RbRead32(R, Bus, Dev, Fn, Off, &V)) continue;
            Line(" %03x=%08x\r\n", Off, V);
          }
        }
      }
    }
  }
  Line("Uncore root bridge candidates=%u\r\n", Count);
  FreePool(Handles);
}

STATIC UINT8 SioRead(UINT8 Reg) {
  IoWrite8(0x2e, Reg);
  return IoRead8(0x2f);
}

STATIC VOID Monitor(VOID) {
  // Distinct GUIDs from DxeSioEmi (0x2a0), DellEcIoDxeDt/DxeHwm (0x448/0x1be8), DellThermInfoConfigDxe (entry).
  EFI_GUID Emi   = {0x3b63bcf5, 0x4b92, 0x4cf6, {0x8e, 0x52, 0x9c, 0x2b, 0x16, 0x88, 0x20, 0x26}};
  EFI_GUID EcIo  = {0xa48e3fdc, 0xf716, 0x4f88, {0xa2, 0x36, 0xce, 0xf8, 0x40, 0x33, 0x58, 0xaa}};
  EFI_GUID Therm = {0x4093da92, 0x61d2, 0x47ec, {0xa0, 0xca, 0x06, 0x40, 0x43, 0x3c, 0xed, 0xb0}};
  VOID *Protocol;
  EFI_STATUS E, H, T;
  EFI_HANDLE *Handles;
  EFI_PCI_ROOT_BRIDGE_IO_PROTOCOL *R;
  UINTN N, I;
  UINT32 LpcId, V, Off;
  BOOLEAN Ec910Decoded = FALSE;
  UINT8 DevId, DevRev, Ldn, Act, Hi, Lo;
  UINT16 EmiBase = 0, HostBase = 0;

  E = gBS->LocateProtocol(&Emi, NULL, &Protocol);
  H = gBS->LocateProtocol(&EcIo, NULL, &Protocol);
  T = gBS->LocateProtocol(&Therm, NULL, &Protocol);
  Line("A34 SCH5545 protocols: DxeSioEmi=%r DellEcIo=%r DellThermInfo=%r\r\n", E, H, T);

  if (!Board || Virtual) {
    Line("SCH5545 direct I/O probe skipped outside native Dell 5810 A34\r\n");
    return;
  }

  // Inspect PCH LPC (00:1F.0) I/O decode ranges for 0x2E/0x2F, 0x910, 0x0A00, EMI base.
  if (!EFI_ERROR(gBS->LocateHandleBuffer(ByProtocol, &gEfiPciRootBridgeIoProtocolGuid, NULL, &N, &Handles))) {
    for (I = 0; I < N; I++) {
      if (EFI_ERROR(gBS->HandleProtocol(Handles[I], &gEfiPciRootBridgeIoProtocolGuid, (VOID **)&R))) continue;
      if (R->SegmentNumber != 0) continue;
      if (RbRead32(R, 0, 31, 0, 0, &LpcId) && (LpcId & 0xffff) == 0x8086) {
        Line("PCH LPC 00:1f.0 id=%08x\r\n", LpcId);
        for (Off = 0x80; Off <= 0x90; Off += 4) {
          if (RbRead32(R, 0, 31, 0, Off, &V)) {
            Line(" LPC 0x%02x=%08x\r\n", Off, V);
            if (Off >= 0x84 && (V & 1)) {
              UINT32 Base = V & 0xfffc;
              UINT32 Mask = (V >> 16) & 0xfc;
              if (0x910 >= Base && 0x910 <= (Base | Mask | 3)) {
                Ec910Decoded = TRUE;
              }
            }
          }
        }
        break;
      }
    }
    FreePool(Handles);
  }

  // Enter SMSC SCH5545/ECE5048 configuration mode on 0x2E/0x2F (read-only enumeration).
  IoWrite8(0x2e, 0x55);
  DevId  = SioRead(0x20);
  DevRev = SioRead(0x21);
  if (DevId == 0xff && DevRev == 0xff) {
    IoWrite8(0x2e, 0xaa);
    Line("SCH5545 SIO 0x2E/0x2F absent (ID=0xff Rev=0xff)\r\n");
    return;
  }
  Line("SCH5545 SIO 0x2E/0x2F DevID=0x%02x Rev=0x%02x\r\n", DevId, DevRev);
  for (Ldn = 0; Ldn < 16; Ldn++) {
    IoWrite8(0x2e, 0x07);
    IoWrite8(0x2f, Ldn);
    Act = SioRead(0x30);
    Hi  = SioRead(0x60);
    Lo  = SioRead(0x61);
    if (Ldn == 0x0c) {
      UINT8 EmiHi  = SioRead(0x67);
      UINT8 EmiLo  = SioRead(0x66);
      UINT8 HostHi = SioRead(0x73);
      UINT8 HostLo = SioRead(0x72);
      EmiBase  = (UINT16)(((UINT16)EmiHi << 8) | EmiLo);
      HostBase = (UINT16)(((UINT16)HostHi << 8) | HostLo);
      Line("  LDN 0x0c act=0x%02x bar0=0x%04x emiBase(67:66)=0x%04x hostBase(73:72)=0x%04x\r\n",
           Act, ((UINT16)Hi << 8) | Lo, EmiBase, HostBase);
    } else if (Act != 0 && Act != 0xff) {
      UINT16 Bar0 = (UINT16)(((UINT16)Hi << 8) | Lo);
      UINT16 Bar1 = (UINT16)(((UINT16)SioRead(0x62) << 8) | SioRead(0x63));
      Line("  LDN 0x%02x act=0x%02x bar0=0x%04x bar1=0x%04x\r\n", Ldn, Act, Bar0, Bar1);
    }
  }
  IoWrite8(0x2e, 0xaa);

  // Passive read-only status checks (no EC write commands issued).
  if (EmiBase != 0 && EmiBase != 0xffff) {
    Line("SCH5545 EMI status(0x%04x)=0x%02x\r\n", EmiBase + 8, IoRead8((UINTN)(EmiBase + 8)));
  }
  if (Ec910Decoded || !EFI_ERROR(H)) {
    IoWrite8(0x910, 0x00);
    Line("Dell EC 0x910/0x911 decoded=%u cmdStatus(idx0)=0x%02x (passive, no EC commands issued)\r\n",
         Ec910Decoded, IoRead8(0x911));
  } else {
    Line("Dell EC 0x910/0x911 not decoded in LPC GEN_DEC\r\n");
  }
}

STATIC VOID Pci(VOID) {
  EFI_HANDLE *Handles;
  UINTN Count, I, Seg, Bus, Dev, Fn;
  EFI_PCI_IO_PROTOCOL *P;
  UINT32 H[16], V, Cap, Link, Pos, J, Id, Class, Hdr, Slot;
  BOOLEAN Pcie;
  if (EFI_ERROR(gBS->LocateHandleBuffer(ByProtocol, &gEfiPciIoProtocolGuid, NULL, &Count, &Handles))) {
    Line("PCI IO unavailable\r\n");
    return;
  }
  Line("PCI functions %u\r\n", (UINT32)Count);
  for (I = 0; I < Count; I++) {
    if (EFI_ERROR(gBS->HandleProtocol(Handles[I], &gEfiPciIoProtocolGuid, (VOID **)&P)) ||
        EFI_ERROR(P->GetLocation(P, &Seg, &Bus, &Dev, &Fn)) ||
        EFI_ERROR(P->Pci.Read(P, EfiPciIoWidthUint32, 0, 16, H))) continue;
    Id = H[0] >> 16; Class = H[2] >> 8; Hdr = (H[3] >> 16) & 127;
    Line("PCI %04x:%02x:%02x.%u vendor/device=%04x:%04x class=%06x\r\n",
         (UINT32)Seg, (UINT32)Bus, (UINT32)Dev, (UINT32)Fn, H[0] & 65535, Id, Class);
    if (Hdr == 1) Line(" bridge buses %u..%u\r\n", (H[6] >> 8) & 255, (H[6] >> 16) & 255);
    for (J = 0; J < (Hdr == 0 ? 6U : Hdr == 1 ? 2U : 0U); J++) {
      if (H[J + 4]) Line(" BAR%u raw=%08x\r\n", J, H[J + 4]);
    }
    if ((H[0] & 65535) == 0x8086 && (Id >> 8 == 0x2f || Id >> 8 == 0x6f)) {
      if (Dev == 30 && Fn == 3) {
        Line(" uncore PCU candidate bus=%02x\r\n", (UINT32)Bus);
        for (J = 0; J < 5; J++) {
          if (Read32(P, 0x84 + J * 4, &V) && V != MAX_UINT32) Line(" CAPID%u=%08x\r\n", J, V);
        }
      }
      if ((Dev == 19 || Dev == 22) && Fn == 0 && Read32(P, 0x7c, &V) && V != MAX_UINT32) {
        Line(" IMC candidate MCMTR=%08x ECC_EN=%u\r\n", V, (V >> 2) & 1);
      }
      if (Dev >= 19 && Dev <= 24) {
        Line(" raw IMC neighborhood\r\n");
        for (J = 0x40; J < 0x100; J += 4) if (Read32(P, J, &V)) Line(" %03x=%08x\r\n", J, V);
      }
    }
    if (!(H[1] & BIT20) || Hdr > 1) continue;
    Pos = H[13] & 0xfc; Pcie = FALSE;
    for (J = 0; J < 48 && Pos >= 0x40 && Pos <= 0xfc; J++) {
      if (!Read32(P, Pos, &Cap) || Cap == MAX_UINT32) break;
      if ((Cap & 255) == 0x10) {
        Pcie = TRUE;
        if (Pos <= 0xec && Read32(P, Pos + 0x10, &Link)) {
          Line(" PCIe type=%u negotiated x%u speed code=%u\r\n", (Cap >> 20) & 15, (Link >> 20) & 63, (Link >> 16) & 15);
          if ((Cap & BIT24) && Pos <= 0xe4 && Read32(P, Pos + 0x18, &Slot) && Read32(P, Pos + 0x14, &V)) {
            Line(" slot=%u presence=%u\r\n", V >> 19, (Slot >> 22) & 1);
          }
        }
        break;
      }
      Pos = (Cap >> 8) & 0xfc;
    }
    if (!Pcie) continue;
    Pos = 0x100;
    for (J = 0; J < 960 && Pos >= 0x100 && Pos <= 0xffc; J++) {
      if (!Read32(P, Pos, &Cap) || Cap == MAX_UINT32) { Line(" extended config unavailable\r\n"); break; }
      if (!Cap) break;
      Id = Cap & 65535;
      if (Id == 0x15 || Id == 0x10) Line(" %a extcap=%04x at %03x\r\n", Id == 0x15 ? "ReBAR" : "SR-IOV", Id, Pos);
      if (Id == 0x15 && Pos <= 0xff4 && Read32(P, Pos + 4, &V) && Read32(P, Pos + 8, &Link)) {
        Line(" first ReBAR capability=%08x control=%08x\r\n", V, Link);
      }
      Pos = (Cap >> 20) & 0xffc;
    }
  }
  FreePool(Handles);
}

STATIC EFI_STATUS SpdSelectPage(EFI_SMBUS_HC_PROTOCOL *Sm, UINT8 Page) {
  EFI_SMBUS_DEVICE_ADDRESS Spa;
  UINTN Len = 1;
  UINT8 Dummy = 0;
  // JEDEC EE1004: SPA0 = 0x36 (page 0), SPA1 = 0x37 (page 1).
  Spa.SmbusDeviceAddress = (Page == 0) ? 0x36 : 0x37;
  return Sm->Execute(Sm, Spa, 0, EfiSmbusWriteByte, FALSE, &Len, &Dummy);
}

STATIC VOID Spd(VOID) {
  EFI_SMBUS_HC_PROTOCOL *Sm;
  EFI_SMBUS_DEVICE_ADDRESS Address;
  UINTN I, N, J;
  UINT8 Page0[256], Page1[256];
  EFI_STATUS PageStatus;
  BOOLEAN PageSwitched = FALSE;

  if (!Board || Virtual || EFI_ERROR(gBS->LocateProtocol(&gEfiSmbusHcProtocolGuid, NULL, (VOID **)&Sm))) {
    Line("SPD unavailable or outside native A34 scope\r\n");
    return;
  }

  // Ensure Page 0 before probing DIMMs.
  PageStatus = SpdSelectPage(Sm, 0);
  Line("SPD SPA0(0x36) init=%r\r\n", PageStatus);

  for (I = 0x50; I < 0x58; I++) {
    Address.SmbusDeviceAddress = (UINT8)I;
    for (J = 0; J < sizeof(Page0); J++) {
      N = 1;
      if (EFI_ERROR(Sm->Execute(Sm, Address, J, EfiSmbusReadByte, FALSE, &N, &Page0[J])) || N != 1) break;
      if (J == 2 && Page0[2] != 0x0c) break;
    }
    if (J == sizeof(Page0)) {
      UINT16 TrasMtb = (UINT16)((((UINT16)(Page0[27] & 0x0f)) << 8) | Page0[28]);
      Line("SPD %02x DDR4 p0 module=0x%02x sdram=0x%02x bus=0x%02x eccExt=%u tCK=%u tAA=%u tRCD=%u tRP=%u tRAS=%u (MTB)\r\n",
           (UINT32)I, Page0[3], Page0[4], Page0[13], (Page0[13] >> 3) & 3,
           Page0[18], Page0[24], Page0[25], Page0[26], TrasMtb);
      for (J = 0; J < 128; J++) Line("%02x%a", Page0[J], (J % 16 == 15) ? "\r\n" : " ");

      // Attempt EE1004 SPA1 (0x37) page switch for Page 1 (bytes 256..511: mfg, part, XMP 2.0).
      PageStatus = SpdSelectPage(Sm, 1);
      if (!EFI_ERROR(PageStatus)) {
        PageSwitched = TRUE;
        for (J = 0; J < sizeof(Page1); J++) {
          N = 1;
          if (EFI_ERROR(Sm->Execute(Sm, Address, J, EfiSmbusReadByte, FALSE, &N, &Page1[J])) || N != 1) break;
        }
        if (J == sizeof(Page1)) {
          CHAR8 Part[21];
          BOOLEAN HasXmp = (Page1[0x80] == 0x0c && Page1[0x81] == 0x4a);
          for (N = 0; N < 20; N++) {
            UINT8 Ch = Page1[73 + N]; // SPD bytes 329..348
            Part[N] = (Ch >= 0x20 && Ch <= 0x7e) ? (CHAR8)Ch : ' ';
          }
          Part[20] = '\0';
          Line("SPD %02x p1 mfg=%02x%02x part='%a' xmp20=%u (hdr=%02x%02x)\r\n",
               (UINT32)I, Page1[64], Page1[65], Part, HasXmp, Page1[0x80], Page1[0x81]);
          if (HasXmp) {
            Line("SPD %02x XMP20 org=0x%02x rev=0x%02x p1_tCK=%u p1_tAA=%u p1_tRCD=%u p1_tRP=%u\r\n",
                 (UINT32)I, Page1[0x82], Page1[0x83], Page1[0x8c], Page1[0x90], Page1[0x91], Page1[0x92]);
          }
        } else {
          Line("SPD %02x p1 partial read (%u bytes)\r\n", (UINT32)I, (UINT32)J);
        }
        // Always restore Page 0 before moving to next DIMM!
        (VOID)SpdSelectPage(Sm, 0);
      } else {
        Line("SPD %02x SPA1(0x37) unsupported (%r); Page 1 skipped\r\n", (UINT32)I, PageStatus);
      }
    }
  }
  if (PageSwitched) {
    PageStatus = SpdSelectPage(Sm, 0);
    Line("SPD SPA0(0x36) restore=%r\r\n", PageStatus);
  }
}

#ifdef PROFILE
STATIC EFI_STATUS Synthetic(VOID) {
  UINT32 B, C, D;
  AsmCpuid(0x40000000, NULL, &B, &C, &D);
  if (!Virtual || B != 0x54474354 || C != 0x43544743 || D != 0x47435447) return EFI_UNSUPPORTED;

#if PROFILE == 4
  {
    UINT64 EferVal = 0, FaultVal = 0;
    BOOLEAN ValidOk, InvalidOk;
    UINT32 BeforeCount, AfterCount;
    ProfileName = "gp-fault recovery test";
    if (!gGpHandlerInstalled) {
      Line("GP_TEST FAIL: handler not installed\r\n");
      return EFI_UNSUPPORTED;
    }
    // 0xC0000080 (IA32_EFER) is valid and non-zero (LME|LMA = 0x500) in 64-bit long mode.
    ValidOk = SafeReadMsr64(0xc0000080, &EferVal);
    Line("GP_TEST valid MSR 0xc0000080 (IA32_EFER) ok=%u val=0x%016lx\r\n", ValidOk, EferVal);
    // 0x00000802 (IA32_X2APIC_APICID) raises #GP(0) in QEMU TCG (-cpu qemu64, x2APIC disabled).
    BeforeCount = gGpCatchCount;
    InvalidOk = SafeReadMsr64(0x00000802, &FaultVal);
    AfterCount = gGpCatchCount;
    Line("GP_TEST invalid MSR 0x802 ok=%u fault=%a catches=%u\r\n",
         InvalidOk, InvalidOk ? "UNEXPECTED_OK" : "GP_FAULT", AfterCount - BeforeCount);
    if (!ValidOk || (EferVal & 0x500) != 0x500 || InvalidOk || (AfterCount - BeforeCount) != 1) {
      return EFI_DEVICE_ERROR;
    }
    return EFI_SUCCESS;
  }
#else
  {
    STATIC CONST MOCK_CAPS Profiles[] = {
      {0x406f1, 0x100000, 1, 1},
      {0x306f2, 0x100000, 1, 0},
      {0x306f2, 0x0e0000, 1, 1}
    };
    CONST MOCK_CAPS *Caps = &Profiles[PROFILE - 1];
    STATIC UINT8 I[0x165e] = {0}, S[0x3f1] = {0};
    UINTN N = 0;
    EFI_STATUS Status;
    // Only a fresh TCG test VM may be seeded. Never overwrite a pre-existing store.
    if (gRT->GetVariable(L"IntelSetup", &StoreGuid, NULL, &N, NULL) != EFI_NOT_FOUND ||
        gRT->GetVariable(L"Setup", &StoreGuid, NULL, &N, NULL) != EFI_NOT_FOUND) return EFI_ALREADY_STARTED;
    ProfileName = PROFILE == 1 ? "locked E5-2696 v4" : PROFILE == 2 ? "locked E5-26xx v3" : "unlocked E5-16xx v3";
    Board = TRUE;
    // A34 C75 uses 0 for Enable lock, 1 for Disable lock.
    I[0x1271] = (UINT8)((Caps->Flex & BIT20) == 0);
    I[0x14b3] = PROFILE == 3;
    I[0x14a1] = 1;
    WriteUnaligned16((UINT16 *)(I + 0x1249), 800);
    WriteUnaligned16((UINT16 *)(I + 0x124c), 120);
    WriteUnaligned16((UINT16 *)(I + 0x1253), 145);
    I[0x109a] = Caps->Ecc;
    I[0x54]   = PROFILE != 2;
    S[0x70]   = PROFILE != 2;
    S[0x2a]   = PROFILE == 1;
    Line("MOCK %a signature=%x MSR 0x194=%x OC lock=%u bins=%u ECC_EN=%u ReBAR=%u\r\n",
         ProfileName, Caps->Signature, (UINT32)Caps->Flex, (UINT32)(Caps->Flex >> 20) & 1,
         (UINT32)(Caps->Flex >> 17) & 7, Caps->Ecc, Caps->ReBar);
    Status = gRT->SetVariable(L"IntelSetup", &StoreGuid, 7, sizeof(I), I);
    if (EFI_ERROR(Status)) return Status;
    return gRT->SetVariable(L"Setup", &StoreGuid, 7, sizeof(S), S);
  }
#endif
}
#endif

EFI_STATUS EFIAPI UefiMain(EFI_HANDLE Image, EFI_SYSTEM_TABLE *System) {
  EFI_STATUS Status;
  (VOID)System;
  Status = OpenRun(Image);
  if (EFI_ERROR(Status)) {
    Print(L"T5810Probe volume error %r\r\n", Status);
    return Status;
  }
  Line("T5810Probe v2 | host observations\r\n");
  (VOID)InstallGpHandler();
  SystemInfo();
  Cpu();
  Pci();
  Uncore();
  Spd();
  Monitor();
#ifdef PROFILE
  Status = Synthetic();
  if (EFI_ERROR(Status)) {
    Line("MOCK/TEST failed %r\r\n", Status);
    Failed = TRUE;
  }
#endif
  UninstallGpHandler();
  Print(L"T5810Probe v2 %a\r\n", ProfileName);
  if (!Failed) {
    Store(L"IntelSetup", L"IntelSetup.bin", 0x165e, IntelFields, ARRAY_SIZE(IntelFields));
    Store(L"Setup", L"Setup.bin", 0x3f1, SetupFields, ARRAY_SIZE(SetupFields));
  }
  Line("END T5810 status=%a\r\n", Failed ? "ERROR" : "OK");
  if (EFI_ERROR(Log->Flush(Log))) Failed = TRUE;
  Log->Close(Log);
  Root->Close(Root);
  Print(L"T5810Probe.log %s\r\n", Failed ? L"ERROR" : L"complete");
  gBS->Stall(5000000);
  return Failed ? EFI_DEVICE_ERROR : EFI_SUCCESS;
}
