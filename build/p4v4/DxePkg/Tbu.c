/** Offline A34 Haswell-EP experiment. No microcode is embedded in this driver. */
#include <T5810DxeInternal.h>
#if T5810_WITH_TBU
#include <Pi/PiFirmwareVolume.h>
#include <Protocol/FirmwareVolume2.h>
#include <Protocol/MpService.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Pi/PiFirmwareFile.h>
#include <Library/UefiBootServicesTableLib.h>

#if T5810_OVMF_MOCK_BUILD
VOID ResetMockSignature (UINT32 Rev);
#endif
#define PATCH_BYTES 0x8800U
#define PATCH_REV   0x43U
STATIC EFI_GUID mPatchFile = T5810_UCODE_306F2_FFS_GUID;

// Constrain the lookup to a raw section and one audited A34 update.
STATIC UINT8 *
GetSectionFromAnyFv (EFI_GUID *Guid)
{
  EFI_HANDLE *Handles;
  UINTN N, I, Size;
  EFI_FIRMWARE_VOLUME2_PROTOCOL *Fv;
  VOID *Data;
  UINT32 Auth, Crc;
  UINT32 *H;
  UINT8 *Copy = NULL;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiFirmwareVolume2ProtocolGuid,
                                         NULL, &N, &Handles))) return NULL;
  for (I = 0; I < N; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiFirmwareVolume2ProtocolGuid,
                                        (VOID **)&Fv)) || !Fv->ReadSection) continue;
    Data = NULL;
    Size = 0;
    Auth = 0;
    if (EFI_ERROR (Fv->ReadSection (Fv, Guid, EFI_SECTION_RAW, 0, &Data, &Size, &Auth))) continue;
    H = Data;
    if (H != NULL && !(Auth & EFI_AUTH_STATUS_TEST_FAILED) && Size == PATCH_BYTES &&
        H[0] == 1 && H[1] == PATCH_REV && H[3] == 0x306F2 && H[5] == 1 &&
        H[6] == 0x6F && H[7] == Size - 0x30 && H[8] == Size &&
        CalculateSum32 (H, Size) == 0 &&
        !EFI_ERROR (gBS->CalculateCrc32 (H, Size, &Crc)) && Crc == 0x72998099U) {
      Copy = AllocatePages (EFI_SIZE_TO_PAGES (Size));
      if (Copy != NULL) CopyMem (Copy, H, Size);
    }
    if (Data) FreePool (Data);
    break;
  }
  FreePool (Handles);
  return Copy;
}

typedef struct {
  UINT8 *Payload;
  UINT32 Rev;
  BOOLEAN Passed;
  BOOLEAN Wrote;
} UPDATE;

STATIC BOOLEAN
ReadRevision (UINT32 *Rev)
{
#if T5810_OVMF_MOCK_BUILD
  UINT64 Value;
  if (!T5810HwReadMsr64 (0x8B, &Value)) return FALSE;
  *Rev = (UINT32)(Value >> 32);
  return TRUE;
#else
  UINT64 Sign, Platform;
  UINT32 Signature;
  if (!T5810HwWriteMsr64 (0x8B, 0)) return FALSE;
  AsmCpuid (1, &Signature, NULL, NULL, NULL);
  if (Signature != 0x306F2 || !T5810HwReadMsr64 (0x17, &Platform) ||
      !(0x6FU & (1U << ((Platform >> 50) & 7))) ||
      !T5810HwReadMsr64 (0x8B, &Sign)) return FALSE;
  *Rev = (UINT32)(Sign >> 32);
  return TRUE;
#endif
}

STATIC VOID EFIAPI
VisitCpu (VOID *Arg)
{
  UPDATE *U = Arg;
  if (!ReadRevision (&U->Rev)) return;
  if (U->Payload == NULL) {
    U->Passed = (BOOLEAN)(U->Rev == 0);
    return;
  }
  if (U->Rev < PATCH_REV) {
    if ((UINTN)U->Payload & 15) return;
#if T5810_OVMF_MOCK_BUILD
    if (ReadUnaligned32 ((UINT32 *)(U->Payload - 0x24)) != 0x306F2) return;
#endif
    if (!T5810HwWriteMsr64 (0x79, (UINTN)U->Payload)) return;
    U->Wrote = TRUE;
    if (!ReadRevision (&U->Rev) || U->Rev != PATCH_REV) return;
  }
  U->Passed = TRUE;
}

// Serialized BSP then AP visits. No concurrent access to the driver's GP guard.
STATIC BOOLEAN
VisitAll (T5810_DXE_CTX *Ctx, UINT8 *Patch)
{
  EFI_MP_SERVICES_PROTOCOL *Mp;
  EFI_PROCESSOR_INFORMATION Info;
  UINTN Total, Enabled, Bsp, I, Cpu, Writes = 0, Passed = 0;
  UPDATE Job;
#if T5810_OVMF_MOCK_BUILD
  UINT32 Initial = Ctx->Status.MicrocodeRev;
#endif
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiMpServiceProtocolGuid, NULL, (VOID **)&Mp)) ||
      EFI_ERROR (Mp->GetNumberOfProcessors (Mp, &Total, &Enabled)) ||
      !Total || Enabled != Total || EFI_ERROR (Mp->WhoAmI (Mp, &Bsp)) || Bsp >= Total) return FALSE;
  for (I = 0; I < Total; I++) {
    Cpu = I == 0 ? Bsp : (I <= Bsp ? I - 1 : I);
    if (EFI_ERROR (Mp->GetProcessorInfo (Mp, Cpu, &Info)) ||
        !(Info.StatusFlag & PROCESSOR_ENABLED_BIT)) continue;
    ZeroMem (&Job, sizeof (Job));
    if (Patch) Job.Payload = Patch + 0x30;
#if T5810_OVMF_MOCK_BUILD
    ResetMockSignature (Initial);
#endif
    if (Cpu == Bsp) VisitCpu (&Job);
    else if (EFI_ERROR (Mp->StartupThisAP (Mp, VisitCpu, Cpu, NULL, 1000000, &Job, NULL))) continue;
    if (Job.Wrote) Writes++;
    if (Job.Passed) Passed++;
    if (Cpu == Bsp) Ctx->Status.MicrocodeRev = Job.Rev;
  }
  AsciiSPrint (Ctx->Status.TbuReason, sizeof (Ctx->Status.TbuReason),
               "CPU %u/%u MSR79 %u", (UINT32)Passed, (UINT32)Total, (UINT32)Writes);
  return Passed == Total;
}

STATIC BOOLEAN
ProgramRatios (T5810_DXE_CTX *Ctx)
{
  UINT64 Old[3], Target[3], Value;
  UINT32 Caps;
  UINT8 Code, Ratio;
  UINTN I;
  if (!Ctx->Status.S3.ProtocolFound || !T5810HwReadMsr64 (MSR_FLEX_RATIO, &Value) ||
      (Value & (BIT20 | BIT19 | BIT18 | BIT17)) ||
      !OcMailboxTransact (1, 0, 0, &Caps, &Code) || Code) return FALSE;
  for (I = 0; I < 3; I++) {
    if (!T5810HwReadMsr64 ((UINT32)(0x1AD + I), &Old[I])) return FALSE;
  }
  Ratio = (UINT8)Old[0];
  if (Ratio < 10 || Ratio > 45 || Ratio > (UINT8)Caps || (Old[2] & BIT63)) return FALSE;
  Target[0] = Target[1] = 0x0101010101010101ULL * Ratio;
  Target[2] = (Old[2] & ~0xFFFFULL) | (Target[0] & 0xFFFF) | BIT63;
  for (I = 0; I < 3; I++) {
    if (!T5810HwWriteMsr64 ((UINT32)(0x1AD + I), Target[I]) ||
        !T5810HwReadMsr64 ((UINT32)(0x1AD + I), &Value) || Value != Target[I]) {
      // Best effort only. Never record partial programming for S3.
      for (I = 0; I < 3; I++) T5810HwWriteMsr64 ((UINT32)(0x1AD + I), Old[I]);
      return FALSE;
    }
  }
  T5810S3QueueMsrWrite (Ctx, MSR_OC_MAILBOX, BIT63 | LShiftU64 (1, 32));
  for (I = 0; I < 3; I++) T5810S3QueueMsrWrite (Ctx, (UINT32)(0x1AD + I), Target[I]);
  Ctx->TurboRatio = Ratio;
  Ctx->TurboActive = TRUE;
  Ctx->Status.TbuV3State = T5810_STATE_VERIFIED;
  return TRUE;
}

BOOLEAN
TbuPrepare (T5810_DXE_CTX *Ctx, BOOLEAN AllowTurbo)
{
  UINT8 *Patch;
  BOOLEAN Ok;
  CONST UINT8 *Setup = Ctx->StoreSession.IntelOriginal;
  T5810_OC_PROFILE *Profile = &Ctx->ModConfig.ActiveSettings;

  Ctx->Status.TbuV3State = T5810_STATE_UNSUPPORTED;
  if (Ctx->Caps.CpuSignature != 0x306F2 || !Ctx->Caps.MsrFlexRatioValid ||
      Ctx->Status.CpuArchetype != T5810_CPU_LOCKED_V3) return TRUE;
  Ctx->Status.TbuV3State = T5810_STATE_LOCKED;
  if (AllowTurbo && !Ctx->ModConfig.Watchdog.SafeModeActive &&
      Profile->TbuV3Enabled == 1 && Ctx->SetupStoreLoaded &&
      Setup[0x1271] == 1 && !Setup[0x14B3] && !Setup[0x6A] && !Setup[0x6B] &&
      !EFI_ERROR (T5810ModConfigValidateProfile (Profile, &Ctx->Caps, NULL))) {
    if (!VisitAll (Ctx, NULL)) return FALSE;
    if (ProgramRatios (Ctx)) return TRUE;
  }
  Patch = GetSectionFromAnyFv (&mPatchFile);
  if (!Patch) {
    AsciiStrCpyS (Ctx->Status.TbuReason, sizeof (Ctx->Status.TbuReason), "Stock update missing or invalid");
    return FALSE;
  }
  Ok = VisitAll (Ctx, Patch);
  FreePages (Patch, EFI_SIZE_TO_PAGES (PATCH_BYTES));
  return (BOOLEAN)(Ok && !Profile->TbuV3Enabled);
}
#endif
