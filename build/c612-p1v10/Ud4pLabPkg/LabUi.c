#include "Ud4pLab.h"

#include <Protocol/BlockIo.h>
#include <Protocol/SimpleFileSystem.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiRuntimeServicesTableLib.h>
#include <Library/UefiLib.h>

#define REPORT_BUF_BYTES  (64U * 1024U)

STATIC
UINT32
ComputeConfigCrc (
  IN CONST UD4P_LAB_CONFIG  *Cfg
  )
{
  UD4P_LAB_CONFIG  Tmp;
  UINT32           Crc = 0;

  CopyMem (&Tmp, Cfg, sizeof (Tmp));
  Tmp.Crc32 = 0;
  gBS->CalculateCrc32 (&Tmp, sizeof (Tmp), &Crc);
  return Crc;
}

VOID
Ud4pConfigSetDefaults (
  OUT UD4P_LAB_CONFIG  *Cfg
  )
{
  ZeroMem (Cfg, sizeof (*Cfg));
  Cfg->Magic            = UD4P_LAB_CFG_MAGIC;
  Cfg->Version          = UD4P_LAB_CFG_VERSION;
  Cfg->MicrocodeMode    = 1U;              /* SAFE DEFAULT: ON (late-load 0x0B000041) */
  Cfg->Rev0SelectorTest = 0U;              /* OFF */
  Cfg->Rev0UncoreTarget = 0U;              /* OFF */
  Cfg->E2AutoCstate     = UD4P_E2_AUTO_KEEP;
  Cfg->E2PkgLimit       = UD4P_E2_PKG_KEEP;
  Cfg->BannerSeconds    = 2U;
  Cfg->AutoExportUsb    = 0U;
  Cfg->BootAttemptCount = 0U;
  Cfg->SafeModeLatched  = 0U;
  Cfg->Crc32            = ComputeConfigCrc (Cfg);
}

EFI_STATUS
Ud4pConfigLoad (
  OUT UD4P_LAB_CONFIG  *Cfg,
  OUT BOOLEAN          *FromNvram
  )
{
  UD4P_LAB_CONFIG  Tmp;
  UINTN            Size = sizeof (Tmp);
  EFI_STATUS       Status;

  if (FromNvram != NULL) {
    *FromNvram = FALSE;
  }
  Ud4pConfigSetDefaults (Cfg);

  Status = gRT->GetVariable (UD4P_LAB_VAR_NAME, &gUd4pLabVarGuid, NULL, &Size, &Tmp);
  if (EFI_ERROR (Status) || Size != sizeof (Tmp)) {
    return Status;
  }
  if (Tmp.Magic != UD4P_LAB_CFG_MAGIC ||
      Tmp.Version != UD4P_LAB_CFG_VERSION ||
      Tmp.Crc32 != ComputeConfigCrc (&Tmp)) {
    return EFI_COMPROMISED_DATA;
  }

  /* Clamp enum fields defensively */
  if (Tmp.MicrocodeMode > 1U)    { Tmp.MicrocodeMode = 1U; }
  if (Tmp.Rev0SelectorTest > 1U) { Tmp.Rev0SelectorTest = 0U; }
  if (Tmp.E2AutoCstate > 2U)     { Tmp.E2AutoCstate = UD4P_E2_AUTO_KEEP; }
  if (Tmp.BannerSeconds > 10U)   { Tmp.BannerSeconds = 2U; }
  if (Tmp.AutoExportUsb > 1U)    { Tmp.AutoExportUsb = 0U; }

  CopyMem (Cfg, &Tmp, sizeof (Tmp));
  if (FromNvram != NULL) {
    *FromNvram = TRUE;
  }
  return EFI_SUCCESS;
}

EFI_STATUS
Ud4pConfigSave (
  IN OUT UD4P_LAB_CONFIG  *Cfg
  )
{
  Cfg->Magic   = UD4P_LAB_CFG_MAGIC;
  Cfg->Version = UD4P_LAB_CFG_VERSION;
  Cfg->Crc32   = ComputeConfigCrc (Cfg);
  return gRT->SetVariable (
                UD4P_LAB_VAR_NAME,
                &gUd4pLabVarGuid,
                EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS,
                sizeof (*Cfg),
                Cfg
                );
}

typedef struct {
  CHAR8  *Buf;
  UINTN  Cap;
  UINTN  Len;
} TEXT_OUT;

STATIC
VOID
EFIAPI
OutFmt (
  IN OUT TEXT_OUT     *Out,
  IN     CONST CHAR8  *Fmt,
  ...
  )
{
  VA_LIST  Args;
  UINTN    Written;

  if (Out->Len + 2U >= Out->Cap) {
    return;
  }
  VA_START (Args, Fmt);
  Written = AsciiVSPrint (Out->Buf + Out->Len, Out->Cap - Out->Len, Fmt, Args);
  VA_END (Args);
  Out->Len += Written;
}

STATIC
VOID
DumpDxeSnap (
  IN OUT TEXT_OUT                 *Out,
  IN     CONST CHAR8              *Tag,
  IN     CONST UD4P_DXE_SNAPSHOT  *S
  )
{
  UINTN  I;

  if (!S->Valid) {
    OutFmt (Out, "[%a] valid=0\r\n", Tag);
    return;
  }
  OutFmt (Out, "[%a] cpuid=%08X ecx=%08X pid=%u ucode=%08X busy_x1000=%u tsc=%016LX\r\n",
          Tag, S->Cpuid1Eax, S->Cpuid1Ecx, S->PlatformId, S->UcodeRev, S->BusyRatioX1000, S->Tsc);
  for (I = 0; I < UD4P_MSR_COUNT; I++) {
    OutFmt (Out, "  MSR %03X valid=%u val=%016LX\r\n",
            S->Msrs[I].Msr, S->Msrs[I].Valid, S->Msrs[I].Value);
  }
  for (I = 0; I < UD4P_OCMB_COUNT; I++) {
    CONST UD4P_OCMB_REC *R = &S->Ocmb[I];
    OutFmt (Out, "  OCMB cmd=%02X p1=%02X p2=%02X ok=%u st=%02X polls=%u data=%08X raw=%016LX\r\n",
            R->Cmd, R->Param1, R->Param2, R->Ok, R->Status, R->Polls, R->Data, R->Raw);
  }
}

STATIC
VOID
DumpPeiSnap (
  IN OUT TEXT_OUT               *Out,
  IN     CONST CHAR8            *Tag,
  IN     CONST V4_PEI_SNAPSHOT  *S
  )
{
  UINTN  I;

  if (!S->Valid) {
    OutFmt (Out, "[%a] valid=0\r\n", Tag);
    return;
  }
  OutFmt (Out, "[%a] stage=%u guard=%u gp_self=%u cpuid=%08X uncore_bus=%02X(src=%u) tsc=%016LX\r\n",
          Tag, S->Stage, S->GuardOk, S->GpSelfTestRecovered, S->Cpuid1Eax, S->UncoreBus, S->UncoreBusSource, S->Tsc);
  for (I = 0; I < V4_PEI_MSR_COUNT; I++) {
    OutFmt (Out, "  PEI_MSR %03X valid=%u val=%016LX\r\n",
            S->Msrs[I].Msr, S->Msrs[I].Valid, S->Msrs[I].Value);
  }
  OutFmt (Out, "  PCU 1E.0=%08X 1E.1=%08X BIOS_RESET_CPL=%08X MC_BIOS_REQ=%08X\r\n",
          S->Pcu1E0VidDid, S->Pcu1E1VidDid, S->Pcu1E1_94, S->Pcu1E1_98);
  OutFmt (Out, "  CAPID 0..6: %08X %08X %08X %08X %08X %08X %08X\r\n",
          S->Capid[0], S->Capid[1], S->Capid[2], S->Capid[3], S->Capid[4], S->Capid[5], S->Capid[6]);
  OutFmt (Out, "  VCU 1F.0=%08X IF=%08X DATA=%08X | UBOX 10.7=%08X SP0..3=%08X %08X %08X %08X\r\n",
          S->Vcu1F0VidDid, S->Vcu1F0_40, S->Vcu1F0_44, S->Ubox107VidDid,
          S->UboxScratch[0], S->UboxScratch[1], S->UboxScratch[2], S->UboxScratch[3]);
  OutFmt (Out, "  MEI=%08X HFS=%08X HGS=%08X SHDW1=%08X SHDW2=%08X | LPC=%08X PMCON1=%08X PMCON3=%08X\r\n",
          S->Mei00160VidDid, S->MeiHfs, S->MeiHgs, S->MeiShdw1, S->MeiShdw2,
          S->Lpc001F0VidDid, S->LpcGenPmcon1, S->LpcGenPmcon3);
  OutFmt (Out, "  PEI_MAILBOX ran=%u B2P_05(ok=%u st=%02X data=%08X) B2P_87(ok=%u st=%02X data=%08X)\r\n",
          S->MailboxRan, S->B2pReadMisc.Valid, S->B2pReadMisc.Status, S->B2pReadMisc.Data,
          S->B2pRead87.Valid, S->B2pRead87.Status, S->B2pRead87.Data);
  for (I = 0; I < V4_PEI_OCMB_COUNT; I++) {
    CONST V4_PEI_OCMB_ENTRY *E = &S->Ocmb[I];
    OutFmt (Out, "  PEI_OCMB cmd=%02X p1=%02X p2=%02X flg=%02X st=%02X polls=%u data=%08X raw=%016LX\r\n",
            E->Cmd, E->Param1, E->Param2, E->Flags, E->Status, E->Polls, E->Data, E->Raw);
  }
}

STATIC
UINTN
BuildReportText (
  IN  CONST UD4P_LAB_CTX  *Ctx,
  OUT CHAR8               *Buffer,
  IN  UINTN               Capacity
  )
{
  TEXT_OUT  Out;
  Out.Buf = Buffer;
  Out.Cap = Capacity;
  Out.Len = 0;

  OutFmt (&Out, "UD4P_F23F_FULLLAB version=1.0 fixture=%u\r\n", (UINT32)UD4P_FIXTURE);
  OutFmt (&Out, "HOST guard=%u is406f1=%u grantley=%u nvram_cfg=%u safemode=%u\r\n",
          Ctx->GuardSelfTestOk ? 1U : 0U, Ctx->Is406F1 ? 1U : 0U, Ctx->IsGrantley ? 1U : 0U,
          Ctx->ConfigFromNvram ? 1U : 0U, Ctx->SafeModeActive ? 1U : 0U);
  OutFmt (&Out, "CONFIG ucode_mode=%u rev0_sel=%u rev0_uncore=%u e2_auto=%u e2_pkg=%02X banner=%u auto_usb=%u attempts=%u\r\n",
          Ctx->Config.MicrocodeMode, Ctx->Config.Rev0SelectorTest, Ctx->Config.Rev0UncoreTarget,
          Ctx->Config.E2AutoCstate, Ctx->Config.E2PkgLimit, Ctx->Config.BannerSeconds,
          Ctx->Config.AutoExportUsb, Ctx->Config.BootAttemptCount);
  OutFmt (&Out, "PEI_HOB found=%u valid=%u magic=%08X ver=%u size=%u cksum=%08X\r\n",
          Ctx->PeiHobFound ? 1U : 0U, Ctx->PeiHobValid ? 1U : 0U,
          Ctx->PeiHob.Magic, Ctx->PeiHob.Version, Ctx->PeiHob.StructSize, Ctx->PeiHob.Checksum);

  if (Ctx->PeiHobValid) {
    DumpPeiSnap (&Out, "PEI_STAGE0_PRE_CPL1", &Ctx->PeiHob.Snapshots[0]);
    DumpPeiSnap (&Out, "PEI_STAGE1_POST_DRAM", &Ctx->PeiHob.Snapshots[1]);
  }

  DumpDxeSnap (&Out, "DXE_REV0", &Ctx->SnapRev0);

  OutFmt (&Out, "EXP_SELECTOR ran=%u wok=%u held0=%u held50=%u before=%016LX a0=%016LX a50=%016LX s198=%016LX s690=%016LX busy=%u rest=%u\r\n",
          Ctx->SelTest.Ran ? 1U : 0U, Ctx->SelTest.WriteOk ? 1U : 0U,
          Ctx->SelTest.HeldAt0ms ? 1U : 0U, Ctx->SelTest.HeldAt50ms ? 1U : 0U,
          Ctx->SelTest.Before1AC, Ctx->SelTest.After0ms1AC, Ctx->SelTest.After50ms1AC,
          Ctx->SelTest.PerfStatus198, Ctx->SelTest.LimitReasons690,
          Ctx->SelTest.BusyRatioX1000, Ctx->SelTest.RestoredOk ? 1U : 0U);
  OutFmt (&Out, "EXP_UNCORE ran=%u req=%u before=%016LX after=%016LX obs=%u\r\n",
          Ctx->UncoreTest.Ran ? 1U : 0U, Ctx->UncoreTest.RequestedMax,
          Ctx->UncoreTest.Before620, Ctx->UncoreTest.AfterWrite620, Ctx->UncoreTest.ObservedMax);
  OutFmt (&Out, "EXP_E2 ran=%u visited=%u updated=%u locked=%u before=%016LX after=%016LX\r\n",
          Ctx->E2Test.Ran ? 1U : 0U, Ctx->E2Test.ThreadsVisited, Ctx->E2Test.ThreadsUpdated,
          Ctx->E2Test.ThreadsLocked, Ctx->E2Test.BeforeE2, Ctx->E2Test.AfterE2);
  OutFmt (&Out, "UCODE attempted=%u ok=%u found=%u verified=%u loaded=%u/%u rev=%08X msg=%a\r\n",
          Ctx->Ucode.Attempted ? 1U : 0U, Ctx->Ucode.Succeeded ? 1U : 0U,
          Ctx->Ucode.PatchFound ? 1U : 0U, Ctx->Ucode.PatchVerified ? 1U : 0U,
          Ctx->Ucode.LoadedThreads, Ctx->Ucode.TotalThreads, Ctx->Ucode.FinalBspRev,
          Ctx->Ucode.StatusText);

  DumpDxeSnap (&Out, "DXE_POST_UCODE", &Ctx->SnapPostUcode);
  if (Ctx->SnapLive.Valid) {
    DumpDxeSnap (&Out, "DXE_LIVE", &Ctx->SnapLive);
  }
  {
    CONST UD4P_SLOT_SUMMARY *S = Ud4pBifurcGetSummary ();
    UINTN I;
    OutFmt (&Out, "PCIE_BIFURC %a\r\n", S->StatusText);
    for (I = 0; I < 4U; I++) {
      OutFmt (&Out, "  PCIE_1/4_3%c (00:03.%u): %a\r\n", (CHAR8)('A' + I), (UINT32)I, S->P3[I].Text);
    }
    for (I = 0; I < 4U; I++) {
      OutFmt (&Out, "  PCIE_2_2%c   (00:02.%u): %a\r\n", (CHAR8)('A' + I), (UINT32)I, S->P2[I].Text);
    }
    for (I = 0; I < 2U; I++) {
      OutFmt (&Out, "  PCIE_3_1%c   (00:01.%u): %a\r\n", (CHAR8)('A' + I), (UINT32)I, S->P1[I].Text);
    }
    OutFmt (&Out, "  PCH_OTHER           : %a\r\n", S->PchSummary);
  }
  {
    CONST UD4P_STRAP_TELEM *T = &Ctx->Strap;
    OutFmt (&Out, "STRAP_TELEM valid=%u cpuio2=%u pmbase=%04X live_bclk=%u.%u wdt_found=%u wdt_en=%u wdt_exp=%u wdt_disarm=%u\r\n",
            T->Valid ? 1U : 0U, T->CpuIo2Ok ? 1U : 0U, T->PmBase,
            T->LiveBclkX10 / 10U, T->LiveBclkX10 % 10U,
            T->WdtFound ? 1U : 0U, T->WdtWasEnabled ? 1U : 0U,
            T->WdtExpired ? 1U : 0U, T->WdtDisarmedByDxe ? 1U : 0U);
    OutFmt (&Out, "  STRAP_CMOS arm=%02X%02X st=%02X(%a) shdw1=%02X post_hfs=%08X st0_bclk=%u.%u st1_bclk=%u.%u raw=",
            T->CmosArmLo, T->CmosArmHi, T->CmosStatus, Ud4pStrapStatusName (T->CmosStatus),
            T->CmosShdw1, T->CmosPostHfs,
            T->CmosStage0BclkX10 / 10U, T->CmosStage0BclkX10 % 10U,
            T->CmosStage1BclkX10 / 10U, T->CmosStage1BclkX10 % 10U);
    OutFmt (&Out, "%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X%02X\r\n",
            T->CmosRaw[0], T->CmosRaw[1], T->CmosRaw[2], T->CmosRaw[3],
            T->CmosRaw[4], T->CmosRaw[5], T->CmosRaw[6], T->CmosRaw[7],
            T->CmosRaw[8], T->CmosRaw[9], T->CmosRaw[10], T->CmosRaw[11]);
    OutFmt (&Out, "  STRAP_MEI  present=%u hfs=%08X hgs=%08X shdw1=%08X\r\n",
            T->LiveMeiPresent ? 1U : 0U, T->LiveMeiHfs, T->LiveMeiHgs, T->LiveMeiShdw1);
    OutFmt (&Out, "  STRAP_ICC  found=%u mask=%08X ust=%08X cur=(st=%08X f=%u r=%u:%a) boot=(st=%08X f=%u r=%u:%a) def=(st=%08X f=%u r=%u:%a)\r\n",
            T->IccFound ? 1U : 0U, T->IccUseMask, T->IccUseSt,
            T->CurSt, T->CurFreqHz, T->CurDmiRatio, Ud4pDmiRatioName (T->CurDmiRatio),
            T->BootSt, T->BootFreqHz, T->BootDmiRatio, Ud4pDmiRatioName (T->BootDmiRatio),
            T->DefSt, T->DefFreqHz, T->DefDmiRatio, Ud4pDmiRatioName (T->DefDmiRatio));
    OutFmt (&Out, "  STRAP_SETUP ok=%u cpu_ratio=%u uncore_ratio=%u turbo=%u mem_mult=%04X\r\n",
            T->SetupOk ? 1U : 0U, T->SetupCpuRatio, T->SetupUncoreRatio, T->SetupTurboMode, T->SetupMemMult);
  }
  OutFmt (&Out, "END UD4P_F23F_FULLLAB status=Success\r\n");
  return Out.Len;
}

EFI_STATUS
Ud4pExportUsbReport (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_HANDLE                       *Handles = NULL;
  UINTN                            Count = 0, I, Seq, Bytes;
  EFI_SIMPLE_FILE_SYSTEM_PROTOCOL  *Sfs;
  EFI_BLOCK_IO_PROTOCOL            *Blk;
  EFI_FILE_PROTOCOL                *Root = NULL, *File = NULL;
  CHAR16                           FileName[32];
  CHAR8                            *ReportBuf;
  EFI_STATUS                       Status = EFI_NOT_FOUND;

  ReportBuf = AllocateZeroPool (REPORT_BUF_BYTES);
  if (ReportBuf == NULL) {
    return EFI_OUT_OF_RESOURCES;
  }
  Bytes = BuildReportText (Ctx, ReportBuf, REPORT_BUF_BYTES);

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiSimpleFileSystemProtocolGuid,
                                          NULL, &Count, &Handles))) {
    FreePool (ReportBuf);
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "No FAT filesystem found");
    return EFI_NOT_FOUND;
  }

  for (I = 0; I < Count; I++) {
    /* Only write to writable REMOVABLE media (USB sticks) — never internal drives! */
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&Blk)) ||
        Blk->Media == NULL || !Blk->Media->MediaPresent ||
        !Blk->Media->RemovableMedia || Blk->Media->ReadOnly) {
      continue;
    }
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiSimpleFileSystemProtocolGuid, (VOID **)&Sfs)) ||
        EFI_ERROR (Sfs->OpenVolume (Sfs, &Root))) {
      continue;
    }

    for (Seq = 0; Seq < 1000U; Seq++) {
      UnicodeSPrint (FileName, sizeof (FileName), L"UD4PLAB-%03u.TXT", (UINT32)Seq);
      if (EFI_ERROR (Root->Open (Root, &File, FileName, EFI_FILE_MODE_READ, 0))) {
        Status = Root->Open (Root, &File, FileName,
                             EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE | EFI_FILE_MODE_CREATE, 0);
        if (!EFI_ERROR (Status)) {
          UINTN ToWrite = Bytes;
          Status = File->Write (File, &ToWrite, ReportBuf);
          File->Flush (File);
          File->Close (File);
          if (!EFI_ERROR (Status) && ToWrite == Bytes) {
            AsciiSPrint (Ctx->LastUsbFile, sizeof (Ctx->LastUsbFile), "UD4PLAB-%03u.TXT", (UINT32)Seq);
            AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                         "Exported %a (%u bytes) to USB", Ctx->LastUsbFile, (UINT32)Bytes);
          }
        }
        break;
      }
      File->Close (File);
      File = NULL;
    }

    Root->Close (Root);
    Root = NULL;
    if (!EFI_ERROR (Status)) {
      break;
    }
  }

  FreePool (Handles);
  FreePool (ReportBuf);
  if (EFI_ERROR (Status)) {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                 "USB export failed (%r) - plug in FAT32 USB", Status);
  }
  return Status;
}

STATIC
CONST CHAR8 *
E2AutoLabel (
  IN UINT8  Val
  )
{
  switch (Val) {
    case UD4P_E2_AUTO_OFF: return "FORCE OFF (bit16=0)";
    case UD4P_E2_AUTO_ON:  return "FORCE ON  (bit16=1)";
    default:               return "KEEP BIOS";
  }
}

STATIC
CONST CHAR8 *
E2PkgLabel (
  IN UINT8  Val
  )
{
  switch (Val) {
    case UD4P_E2_PKG_C0C1: return "C0/C1 (0, BDF8-safe)";
    case UD4P_E2_PKG_C2:   return "C2 (1)";
    case UD4P_E2_PKG_C6:   return "C6 (3)";
    default:               return "KEEP BIOS";
  }
}

STATIC
VOID
RenderMenu (
  IN CONST UD4P_LAB_CTX  *Ctx,
  IN BOOLEAN             Dirty
  )
{
  CONST UD4P_DXE_SNAPSHOT  *Cur = Ctx->SnapLive.Valid ? &Ctx->SnapLive :
                                  (Ctx->SnapPostUcode.Valid ? &Ctx->SnapPostUcode : &Ctx->SnapRev0);
  CONST UD4P_MSR_REC       *R1AC = Ud4pFindMsr (Cur, 0x1AC);
  CONST UD4P_MSR_REC       *R1AD = Ud4pFindMsr (Cur, 0x1AD);
  CONST UD4P_MSR_REC       *R1AE = Ud4pFindMsr (Cur, 0x1AE);
  CONST UD4P_MSR_REC       *R198 = Ud4pFindMsr (Cur, 0x198);
  CONST UD4P_MSR_REC       *R620 = Ud4pFindMsr (Cur, 0x620);
  CONST UD4P_MSR_REC       *RE2  = Ud4pFindMsr (Cur, 0x0E2);
  CONST UD4P_MSR_REC       *R690 = Ud4pFindMsr (Cur, 0x690);
  CONST V4_PEI_MSR_ENTRY   *P61E = Ctx->PeiHobValid ? Ud4pFindPeiMsr (&Ctx->PeiHob.Snapshots[0], 0x61E) : NULL;
  CONST V4_PEI_MSR_ENTRY   *P8B  = Ctx->PeiHobValid ? Ud4pFindPeiMsr (&Ctx->PeiHob.Snapshots[0], 0x08B) : NULL;

  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  gST->ConOut->ClearScreen (gST->ConOut);

  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_YELLOW, EFI_BLUE));
  Print (L" === GA-X99-UD4P F23f FullLab Control & Telemetry Menu (v1.0) ===               \r\n");
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));

  Print (L" CPUID: 0x%08X  Live uCode: 0x%08X  Guard: %a  SafeMode: %a\r\n",
         Cur->Cpuid1Eax, Cur->UcodeRev,
         Ctx->GuardSelfTestOk ? "OK" : "FAIL",
         Ctx->SafeModeActive ? "ACTIVE" : "OFF");
  Print (L" uCode Engine: %a\r\n", Ctx->Ucode.StatusText);

  if (Ctx->PeiHobValid) {
    Print (L" PEI Pre-CPL1: uCode=%08X  0x61E=(valid=%u val=%016LX)  CPL=%08X  CAPID5=%08X\r\n",
           P8B ? (UINT32)RShiftU64 (P8B->Value, 32) : 0U,
           P61E ? P61E->Valid : 0U, P61E ? P61E->Value : 0ULL,
           Ctx->PeiHob.Snapshots[0].Pcu1E1_94, Ctx->PeiHob.Snapshots[0].Capid[5]);
  } else {
    Print (L" PEI Pre-CPL1: V4PeiProbe HOB %a\r\n", Ctx->PeiHobFound ? "INVALID CHECKSUM" : "not present");
  }

  Print (L" Live MSRs   : 198=%04LX (%ux)  Busy=%u.%03ux  620=%04LX (Min=%u Max=%u)  E2=%05LX\r\n",
         R198 ? (R198->Value & 0xFFFFULL) : 0ULL,
         R198 ? (UINT32)((R198->Value >> 8) & 0xFFU) : 0U,
         Cur->BusyRatioX1000 / 1000U, Cur->BusyRatioX1000 % 1000U,
         R620 ? (R620->Value & 0xFFFFULL) : 0ULL,
         R620 ? (UINT32)((R620->Value >> 8) & 0x7FU) : 0U,
         R620 ? (UINT32)(R620->Value & 0x7FU) : 0U,
         RE2  ? (RE2->Value & 0xFFFFFULL) : 0ULL);
  Print (L" Ratio Table : 1AC=%016LX  1AD=%016LX  1AE=%016LX\r\n",
         R1AC ? R1AC->Value : 0ULL, R1AD ? R1AD->Value : 0ULL, R1AE ? R1AE->Value : 0ULL);
  Print (L" Limit / OCMB: 690=%08LX  OCMB[01,d0]=(st=%02X d=%08X)  [10,d0]=(st=%02X d=%08X)  [1C]=(st=%02X d=%08X)\r\n",
         R690 ? (R690->Value & 0xFFFFFFFFULL) : 0ULL,
         Cur->Ocmb[0].Status, Cur->Ocmb[0].Data,
         Cur->Ocmb[4].Status, Cur->Ocmb[4].Data,
         Cur->Ocmb[9].Status, Cur->Ocmb[9].Data);

  if (Ctx->SnapRev0.Valid && Ctx->SnapPostUcode.Valid) {
    Print (L" Rev0->Post  : uCode %08X->%08X  Busy %u->%u  OCMB01 st %02X->%02X  620 %04LX->%04LX\r\n",
           Ctx->SnapRev0.UcodeRev, Ctx->SnapPostUcode.UcodeRev,
           Ctx->SnapRev0.BusyRatioX1000, Ctx->SnapPostUcode.BusyRatioX1000,
           Ctx->SnapRev0.Ocmb[0].Status, Ctx->SnapPostUcode.Ocmb[0].Status,
           Ud4pFindMsr (&Ctx->SnapRev0, 0x620)->Value & 0xFFFFULL,
           Ud4pFindMsr (&Ctx->SnapPostUcode, 0x620)->Value & 0xFFFFULL);
  }
  {
    CONST UD4P_SLOT_SUMMARY *S = Ud4pBifurcGetSummary ();
    CONST UD4P_STRAP_TELEM  *T = &Ctx->Strap;
    Print (L" PCIe Bifurc : %a\r\n", S->StatusText);
    if (T->IccFound && T->IccUseSt == 0U && T->IccUseMask == 2U) {
      Print (L" BCLK / ICC  : Live=%u.%u MHz | Cur=%u.%02u(%a) Boot=%u.%02u(%a) | WDT exp=%u\r\n",
             T->LiveBclkX10 / 10U, T->LiveBclkX10 % 10U,
             T->CurFreqHz / 1000000U, (T->CurFreqHz / 10000U) % 100U, Ud4pDmiRatioName (T->CurDmiRatio),
             T->BootFreqHz / 1000000U, (T->BootFreqHz / 10000U) % 100U, Ud4pDmiRatioName (T->BootDmiRatio),
             T->WdtExpired ? 1U : 0U);
    } else {
      Print (L" BCLK / ICC  : Live=%u.%u MHz (PM=%04X) | ICC=%a | WDT exp=%u\r\n",
             T->LiveBclkX10 / 10U, T->LiveBclkX10 % 10U, T->PmBase,
             T->IccFound ? "no-clk1" : "N/A", T->WdtExpired ? 1U : 0U);
    }
    Print (L" Strap CMOS  : st=%02X(%a) arm=%02X%02X | St0=%u.%u St1=%u.%u MHz | HFS=%08X sh=%02X\r\n",
           T->CmosStatus, Ud4pStrapStatusName (T->CmosStatus), T->CmosArmLo, T->CmosArmHi,
           T->CmosStage0BclkX10 / 10U, T->CmosStage0BclkX10 % 10U,
           T->CmosStage1BclkX10 / 10U, T->CmosStage1BclkX10 % 10U,
           T->CmosPostHfs, T->CmosShdw1);
  }

  Print (L" -------------------------------------------------------------------------------\r\n");
  Print (L" Persistent Controls (saved to NVRAM on [S], applied on next boot):%a\r\n",
         Dirty ? "  *UNSAVED*" : "");
  Print (L"  [1] Microcode Late-Load : %a\r\n",
         Ctx->Config.MicrocodeMode ? "ON  (Load 0x0B000041 - Safe OS Default)"
                                   : "OFF (Stay Rev 0 - UEFI Diagnostic ONLY!)");
  Print (L"  [2] Rev-0 0x1AC[63] Test: %a\r\n", Ctx->Config.Rev0SelectorTest ? "ON" : "OFF");
  Print (L"  [3] Rev-0 Uncore Target : %u (0=OFF)\r\n", Ctx->Config.Rev0UncoreTarget);
  Print (L"  [4] MSR 0xE2 AutoCstate : %a\r\n", E2AutoLabel (Ctx->Config.E2AutoCstate));
  Print (L"  [5] MSR 0xE2 Pkg C-Limit: %a\r\n", E2PkgLabel (Ctx->Config.E2PkgLimit));
  Print (L"  [6] POST Banner Wait    : %u sec\r\n", Ctx->Config.BannerSeconds);
  Print (L"  [7] Auto-Export USB Log : %a\r\n", Ctx->Config.AutoExportUsb ? "ON" : "OFF");
  Print (L" -------------------------------------------------------------------------------\r\n");
  Print (L" Actions: [L] Load 0x0B000041 NOW   [T] Run Live Tests   [E] Export USB Report\r\n");
  Print (L"          [S] Save to NVRAM         [D] Safe Defaults    [R] Warm Reboot\r\n");
  Print (L"          [K] One-Shot 125MHz (5:4) [X] Clear Strap/ICC  [Enter/Esc] Continue\r\n");
  if (Ctx->LastMessage[0] != '\0') {
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGREEN, EFI_BLACK));
    Print (L" Status : %a\r\n", Ctx->LastMessage);
    gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  }
}

STATIC
VOID
ReadKeyBlocking (
  OUT EFI_INPUT_KEY  *Key
  )
{
  UINTN  Idx;
  while (TRUE) {
    gBS->WaitForEvent (1, &gST->ConIn->WaitForKey, &Idx);
    if (!EFI_ERROR (gST->ConIn->ReadKeyStroke (gST->ConIn, Key))) {
      return;
    }
  }
}

BOOLEAN
Ud4pPromptRev0SafetyGate (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  UINT32         Rev = 0;
  EFI_INPUT_KEY  Key;

  if (!Ctx->Is406F1) {
    return TRUE;
  }
  Ud4pHwReadUcodeRev (&Rev);
  if (Rev != 0U) {
    return TRUE;
  }

  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_WHITE, EFI_RED));
  Print (L"\r\n [!] WARNING: 0x406F1 CPU IS AT MICROCODE REV 0 (MSR 0x8B == 0) [!]\r\n");
  Print (L"     Do NOT boot Windows/Linux at rev 0. Intended for UEFI USB probes only.\r\n");
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_YELLOW, EFI_BLACK));
  Print (L"     [L] Load 0x0B000041 NOW (safe)  |  [C] Continue at Rev 0  |  [M] Lab Menu\r\n");
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));

  while (TRUE) {
    ReadKeyBlocking (&Key);
    if (Key.UnicodeChar == L'l' || Key.UnicodeChar == L'L') {
      Ud4pHwLoadMicrocodeAllThreads (Ctx);
      Ud4pHwCaptureSnapshot (&Ctx->SnapPostUcode, Ctx->IsGrantley);
      Print (L"     -> %a\r\n", Ctx->Ucode.StatusText);
      return TRUE;
    }
    if (Key.UnicodeChar == L'c' || Key.UnicodeChar == L'C') {
      return TRUE;
    }
    if (Key.UnicodeChar == L'm' || Key.UnicodeChar == L'M') {
      return FALSE;
    }
  }
}

STATIC
VOID
PromptOneShotStrap125 (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_INPUT_KEY           Key;
  CONST UD4P_STRAP_TELEM  *T;

  Ud4pStrapRefresh (Ctx);
  T = &Ctx->Strap;

  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_YELLOW, EFI_BLACK));
  Print (L"\r\n === ONE-SHOT 125.00 MHz (5:4) PCH ICC STRAP TEST ===\r\n");
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
  Print (L"  1. Stages ICC Clock 1 = 125.00 MHz / 5:4 (100 MHz PCH-DMI) via ME.\r\n");
  Print (L"  2. Arms 16-bit CMOS flag (0x6A/0x6B = 5A/C5) and Cold Resets.\r\n");
  Print (L"  3. Pre-DRAM PEI clears CMOS flag FIRST, sends H_GS=0x60000001 (NO 0x61E),\r\n");
  Print (L"     records post-HFS, and Cold Resets into Boot #2 with a 45s WDT safety net.\r\n");
  Print (L"  4. Boot #2 records Stage0 & Stage1 PM-timer BCLKs in CMOS 0x68/0x6E.\r\n");
  if (T->SetupOk) {
    Print (L"  Current Setup Ratios: CPU=%u (0=Auto)  Uncore=%u  Turbo=%u  Mem=0x%04X\r\n",
           T->SetupCpuRatio, T->SetupUncoreRatio, T->SetupTurboMode, T->SetupMemMult);
    if (T->SetupMemMult == 0U || T->SetupMemMult > 0x0640U || T->SetupCpuRatio == 0U || T->SetupCpuRatio > 24U) {
      gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTRED, EFI_BLACK));
      Print (L"  [Tip] For max stability at 125 MHz, lower Mem <= 16.00 (2000) & CPU <= 20 in M.I.T.\r\n");
      gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));
    }
  }
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_YELLOW, EFI_BLACK));
  Print (L"  Press [Y] to arm & execute One-Shot 125 MHz Test, or any other key to cancel: ");
  gST->ConOut->SetAttribute (gST->ConOut, EFI_TEXT_ATTR (EFI_LIGHTGRAY, EFI_BLACK));

  ReadKeyBlocking (&Key);
  if (Key.UnicodeChar == L'y' || Key.UnicodeChar == L'Y') {
    Ud4pStrapTriggerOneShot125 (Ctx);
  } else {
    AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "One-Shot 125 MHz test cancelled");
  }
}

VOID
Ud4pRunInteractiveMenu (
  IN OUT UD4P_LAB_CTX  *Ctx
  )
{
  EFI_INPUT_KEY  Key;
  BOOLEAN        Dirty = FALSE;
  EFI_STATUS     Status;

  if (gST == NULL || gST->ConOut == NULL || gST->ConIn == NULL) {
    return;
  }

  Ud4pStrapRefresh (Ctx);

  while (TRUE) {
    RenderMenu (Ctx, Dirty);
    ReadKeyBlocking (&Key);

    if (Key.UnicodeChar == L'1') {
      Ctx->Config.MicrocodeMode = Ctx->Config.MicrocodeMode ? 0U : 1U;
      Dirty = TRUE;
      AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                   "Toggled Microcode Late-Load -> %a (press S to save)",
                   Ctx->Config.MicrocodeMode ? "ON" : "OFF");
    } else if (Key.UnicodeChar == L'2') {
      Ctx->Config.Rev0SelectorTest = Ctx->Config.Rev0SelectorTest ? 0U : 1U;
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'3') {
      static CONST UINT8 Targets[] = { 0, 28, 30, 32, 36 };
      UINTN I;
      for (I = 0; I < 5; I++) {
        if (Ctx->Config.Rev0UncoreTarget == Targets[I]) {
          Ctx->Config.Rev0UncoreTarget = Targets[(I + 1) % 5];
          break;
        }
      }
      if (I == 5) {
        Ctx->Config.Rev0UncoreTarget = 0;
      }
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'4') {
      Ctx->Config.E2AutoCstate = (UINT8)((Ctx->Config.E2AutoCstate + 1U) % 3U);
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'5') {
      if (Ctx->Config.E2PkgLimit == UD4P_E2_PKG_KEEP)      { Ctx->Config.E2PkgLimit = UD4P_E2_PKG_C0C1; }
      else if (Ctx->Config.E2PkgLimit == UD4P_E2_PKG_C0C1) { Ctx->Config.E2PkgLimit = UD4P_E2_PKG_C2; }
      else if (Ctx->Config.E2PkgLimit == UD4P_E2_PKG_C2)   { Ctx->Config.E2PkgLimit = UD4P_E2_PKG_C6; }
      else                                                 { Ctx->Config.E2PkgLimit = UD4P_E2_PKG_KEEP; }
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'6') {
      if (Ctx->Config.BannerSeconds == 2U)      { Ctx->Config.BannerSeconds = 5U; }
      else if (Ctx->Config.BannerSeconds == 5U) { Ctx->Config.BannerSeconds = 0U; }
      else                                      { Ctx->Config.BannerSeconds = 2U; }
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'7') {
      Ctx->Config.AutoExportUsb = Ctx->Config.AutoExportUsb ? 0U : 1U;
      Dirty = TRUE;
    } else if (Key.UnicodeChar == L'l' || Key.UnicodeChar == L'L') {
      Ud4pHwLoadMicrocodeAllThreads (Ctx);
      Ud4pHwCaptureSnapshot (&Ctx->SnapPostUcode, Ctx->IsGrantley);
      Ud4pHwCaptureSnapshot (&Ctx->SnapLive, Ctx->IsGrantley);
      AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Live uCode: %a", Ctx->Ucode.StatusText);
    } else if (Key.UnicodeChar == L't' || Key.UnicodeChar == L'T') {
      Ud4pStrapRefresh (Ctx);
      if (Ctx->IsGrantley) {
        Ud4pHwRunSelectorTest (&Ctx->SelTest);
        Ud4pHwRunUncoreTest (32U, TRUE, &Ctx->UncoreTest);
        Ud4pHwCaptureSnapshot (&Ctx->SnapLive, TRUE);
        AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage),
                     "Live test: 1AC held0=%u held50=%u busy=%u | 620 req=32 obs=%u",
                     Ctx->SelTest.HeldAt0ms ? 1U : 0U, Ctx->SelTest.HeldAt50ms ? 1U : 0U,
                     Ctx->SelTest.BusyRatioX1000, Ctx->UncoreTest.ObservedMax);
      } else {
        Ud4pHwCaptureSnapshot (&Ctx->SnapLive, FALSE);
        AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Non-Grantley CPU: read-only snapshot refreshed");
      }
    } else if (Key.UnicodeChar == L'k' || Key.UnicodeChar == L'K') {
      PromptOneShotStrap125 (Ctx);
    } else if (Key.UnicodeChar == L'x' || Key.UnicodeChar == L'X') {
      Ud4pStrapClearAndRestore (Ctx);
    } else if (Key.UnicodeChar == L'e' || Key.UnicodeChar == L'E') {
      Ud4pExportUsbReport (Ctx);
    } else if (Key.UnicodeChar == L'd' || Key.UnicodeChar == L'D') {
      Ud4pConfigSetDefaults (&Ctx->Config);
      Dirty = TRUE;
      AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Safe defaults loaded (press S to save)");
    } else if (Key.UnicodeChar == L's' || Key.UnicodeChar == L'S') {
      Ctx->Config.BootAttemptCount = 0;
      Ctx->Config.SafeModeLatched  = 0;
      Status = Ud4pConfigSave (&Ctx->Config);
      if (!EFI_ERROR (Status)) {
        Dirty = FALSE;
        Ctx->ConfigFromNvram = TRUE;
        AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "Saved Ud4pLabConfig to NVRAM (CRC OK)");
      } else {
        AsciiSPrint (Ctx->LastMessage, sizeof (Ctx->LastMessage), "NVRAM save failed: %r", Status);
      }
    } else if (Key.UnicodeChar == L'r' || Key.UnicodeChar == L'R') {
      gRT->ResetSystem (EfiResetWarm, EFI_SUCCESS, 0, NULL);
    } else if (Key.ScanCode == SCAN_ESC || Key.UnicodeChar == CHAR_CARRIAGE_RETURN) {
      if (Ud4pPromptRev0SafetyGate (Ctx)) {
        gST->ConOut->ClearScreen (gST->ConOut);
        return;
      }
    }
  }
}
