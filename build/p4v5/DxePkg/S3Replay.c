/** @file
  A34-verified S3 Boot Script replay recorder for T5810ModInitDxe.

  Static analysis (build/p4v1/phase4-static-notes.md) proved that Dell A34
  S3Resume.efi executes the boot script strictly in 32-bit IA32 protected mode,
  and its DISPATCH_2 (0x09) handler ignores Context and calls a 32-bit pointer.

  Therefore this module:
    - NEVER emits EFI_BOOT_SCRIPT_DISPATCH_2_OPCODE (0x09) or X64 callbacks.
    - Uses native EFI_BOOT_SCRIPT_INFORMATION_OPCODE (0x0A),
      EFI_BOOT_SCRIPT_MEM_WRITE_OPCODE (0x02), and
      EFI_BOOT_SCRIPT_PCI_CONFIG_WRITE_OPCODE (0x04) for MMIO/PCIe replay.
    - Packs queued CPU MSR replay records into a < 4 GiB EfiACPIMemoryNVS page
      containing a verified 37-byte 32-bit IA32 wrmsr loop, registered via
      EFI_BOOT_SCRIPT_DISPATCH_OPCODE (0x08).
    - Gracefully no-ops if EFI_S3_SAVE_STATE_PROTOCOL is absent.
**/

#include <Uefi.h>
#include <Pi/PiS3BootScript.h>
#include <Protocol/S3SaveState.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <T5810DxeInternal.h>

#define T5810_MAX_S3_MSRS  32U

#pragma pack(1)
typedef struct {
  UINT32  MsrIndex;
  UINT32  Lo32;
  UINT32  Hi32;
} T5810_IA32_MSR_RECORD;

typedef struct {
  UINT32                 Count;
  T5810_IA32_MSR_RECORD  Records[T5810_MAX_S3_MSRS];
} T5810_IA32_MSR_TABLE;
#pragma pack()

STATIC EFI_S3_SAVE_STATE_PROTOCOL  *mS3SaveState  = NULL;
STATIC T5810_IA32_MSR_TABLE        mPendingMsrs;
STATIC EFI_PHYSICAL_ADDRESS        mThunkPageAddr = 0ULL;
STATIC BOOLEAN                     mInfoRecorded  = FALSE;

// NASM-assembled & ndisasm-verified 61-byte 32-bit IA32 protected-mode wrmsr
// replay loop (cdecl, preserves all GP registers via pushad/popad, returns 0).
// Includes a bounded 1000-iteration RUN_BUSY (bit 63 / EDX bit 31) poll loop
// after every MSR 0x150 OC Mailbox write so consecutive FIVR writes do not collide:
//   00: 60                 pushad
//   01: BE T0 T1 T2 T3     mov esi, <TableAddr32>  (PageAddr + 0x80)
//   06: 8B 0E              mov ecx, [esi]          (Count)
//   08: 85 C9              test ecx, ecx
//   0A: 74 2D              jz .done (0x39)
//   0C: 83 C6 04           add esi, 4
// .loop (0x0F):
//   0F: 51                 push ecx
//   10: 8B 0E              mov ecx, [esi]          (MsrIndex)
//   12: 8B 46 04           mov eax, [esi+4]        (Lo32)
//   15: 8B 56 08           mov edx, [esi+8]        (Hi32)
//   18: 0F 30              wrmsr
//   1A: 81 F9 50 01 00 00  cmp ecx, 0x150          (OC Mailbox?)
//   20: 75 10              jnz .next (0x32)
//   22: BB E8 03 00 00     mov ebx, 1000           (bounded timeout)
// .poll150 (0x27):
//   27: F3 90              pause
//   29: 0F 32              rdmsr                   (ECX == 0x150)
//   2B: 85 D2              test edx, edx           (SF = EDX bit 31 = RUN_BUSY)
//   2D: 79 03              jns .next (0x32)
//   2F: 4B                 dec ebx
//   30: 75 F5              jnz .poll150 (0x27)
// .next (0x32):
//   32: 83 C6 0C           add esi, 12
//   35: 59                 pop ecx
//   36: 49                 dec ecx
//   37: 75 D6              jnz .loop (0x0F)
// .done (0x39):
//   39: 61                 popad
//   3A: 31 C0              xor eax, eax            (EFI_SUCCESS)
//   3C: C3                 ret
STATIC CONST UINT8  mIa32MsrReplayCode[61] = {
  0x60,
  0xBE, 0x00, 0x00, 0x00, 0x00,
  0x8B, 0x0E,
  0x85, 0xC9,
  0x74, 0x2D,
  0x83, 0xC6, 0x04,
  0x51,
  0x8B, 0x0E,
  0x8B, 0x46, 0x04,
  0x8B, 0x56, 0x08,
  0x0F, 0x30,
  0x81, 0xF9, 0x50, 0x01, 0x00, 0x00,
  0x75, 0x10,
  0xBB, 0xE8, 0x03, 0x00, 0x00,
  0xF3, 0x90,
  0x0F, 0x32,
  0x85, 0xD2,
  0x79, 0x03,
  0x4B,
  0x75, 0xF5,
  0x83, 0xC6, 0x0C,
  0x59,
  0x49,
  0x75, 0xD6,
  0x61,
  0x31, 0xC0,
  0xC3
};

VOID
T5810S3Init (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS  Status;

  ZeroMem (&mPendingMsrs, sizeof (mPendingMsrs));
  mS3SaveState   = NULL;
  mThunkPageAddr = 0ULL;
  mInfoRecorded  = FALSE;

  if (gBS == NULL) {
    return;
  }

  Status = gBS->LocateProtocol (
                  &gEfiS3SaveStateProtocolGuid,
                  NULL,
                  (VOID **)&mS3SaveState
                  );
  if (EFI_ERROR (Status) || mS3SaveState == NULL) {
    mS3SaveState                = NULL;
    Ctx->Status.S3.ProtocolFound = FALSE;
    return;
  }

  Ctx->Status.S3.ProtocolFound = TRUE;
}

VOID
T5810S3RecordInfoMarker (
  IN OUT T5810_DXE_CTX  *Ctx,
  IN     CONST CHAR8    *Tag
  )
{
  EFI_STATUS  Status;
  UINT32      Len;

  if (mS3SaveState == NULL || Tag == NULL || mInfoRecorded) {
    return;
  }

  Len    = (UINT32)(AsciiStrLen (Tag) + 1U);
  Status = mS3SaveState->Write (
                           mS3SaveState,
                           EFI_BOOT_SCRIPT_INFORMATION_OPCODE,
                           Len,
                           (EFI_PHYSICAL_ADDRESS)(UINTN)Tag
                           );
  if (!EFI_ERROR (Status)) {
    mInfoRecorded = TRUE;
    Ctx->Status.S3.InfoEntries++;
    Ctx->Status.S3.TotalEntries++;
  }
}

VOID
T5810S3RecordMemWrite32 (
  IN OUT T5810_DXE_CTX  *Ctx,
  IN     UINT64         Address,
  IN     UINT32         Value
  )
{
  EFI_STATUS  Status;
  UINT32      LocalVal;

  if (mS3SaveState == NULL) {
    return;
  }

  LocalVal = Value;
  Status   = mS3SaveState->Write (
                             mS3SaveState,
                             EFI_BOOT_SCRIPT_MEM_WRITE_OPCODE,
                             EfiBootScriptWidthUint32,
                             Address,
                             (UINTN)1,
                             &LocalVal
                             );
  if (!EFI_ERROR (Status)) {
    Ctx->Status.S3.MemWriteEntries++;
    Ctx->Status.S3.TotalEntries++;
  }
}

VOID
T5810S3RecordPciWrite32 (
  IN OUT T5810_DXE_CTX  *Ctx,
  IN     UINT8          Bus,
  IN     UINT8          Dev,
  IN     UINT8          Fun,
  IN     UINT16         Offset,
  IN     UINT32         Value
  )
{
  EFI_STATUS  Status;
  UINT64      PciAddr;
  UINT32      LocalVal;

  if (mS3SaveState == NULL) {
    return;
  }

  // Standard PI EFI_BOOT_SCRIPT_PCI_ADDRESS encoding (Bus[31:24], Dev[23:16], Fun[15:8], ExtReg[43:32] or Reg[7:0]).
  if (Offset < 0x100U) {
    PciAddr = ((UINT64)Bus << 24) | ((UINT64)Dev << 16) | ((UINT64)Fun << 8) | (UINT64)Offset;
  } else {
    PciAddr = ((UINT64)Offset << 32) | ((UINT64)Bus << 24) | ((UINT64)Dev << 16) | ((UINT64)Fun << 8);
  }

  LocalVal = Value;
  Status   = mS3SaveState->Write (
                             mS3SaveState,
                             EFI_BOOT_SCRIPT_PCI_CONFIG_WRITE_OPCODE,
                             EfiBootScriptWidthUint32,
                             PciAddr,
                             (UINTN)1,
                             &LocalVal
                             );
  if (!EFI_ERROR (Status)) {
    Ctx->Status.S3.PciWriteEntries++;
    Ctx->Status.S3.TotalEntries++;
  }
}

VOID
T5810S3QueueMsrWrite (
  IN OUT T5810_DXE_CTX  *Ctx,
  IN     UINT32         MsrIndex,
  IN     UINT64         Value
  )
{
  UINT32  Idx;

  (VOID)Ctx;
  if (mPendingMsrs.Count >= T5810_MAX_S3_MSRS) {
    return;
  }

  Idx                             = mPendingMsrs.Count++;
  mPendingMsrs.Records[Idx].MsrIndex = MsrIndex;
  mPendingMsrs.Records[Idx].Lo32     = (UINT32)(Value & 0xFFFFFFFFULL);
  mPendingMsrs.Records[Idx].Hi32     = (UINT32)(Value >> 32);
}

VOID
T5810S3ResetMsrQueue (
  VOID
  )
{
  ZeroMem (&mPendingMsrs, sizeof (mPendingMsrs));
}

VOID
T5810S3FinalizeMsrThunk (
  IN OUT T5810_DXE_CTX  *Ctx
  )
{
  EFI_STATUS            Status;
  EFI_PHYSICAL_ADDRESS  PageAddr;
  UINT8                 *NvsBuf;
  UINT32                TableAddr32;
  BOOLEAN               AlreadyRegistered;

  if (mS3SaveState == NULL || mPendingMsrs.Count == 0U || gBS == NULL) {
    return;
  }

  AlreadyRegistered = (BOOLEAN)(mThunkPageAddr != 0ULL);
  if (AlreadyRegistered) {
    PageAddr = mThunkPageAddr;
  } else {
    // Allocate 1 page of EfiACPIMemoryNVS strictly below 4 GiB for IA32 S3Resume.efi.
    PageAddr = 0xFFFFFFFFULL;
    Status   = gBS->AllocatePages (
                      AllocateMaxAddress,
                      EfiACPIMemoryNVS,
                      1,
                      &PageAddr
                      );
    if (EFI_ERROR (Status) || PageAddr == 0ULL || PageAddr >= 0x100000000ULL) {
      return;
    }
  }

  NvsBuf = (UINT8 *)(UINTN)PageAddr;
  ZeroMem (NvsBuf, EFI_PAGE_SIZE);

#if T5810_WITH_TBU
  if (Ctx->Status.CpuArchetype == T5810_CPU_LOCKED_V3) {
    extern UINT8 ReplayStart[], ReplayEnd[];
    UINTN Length = (UINTN)ReplayEnd - (UINTN)ReplayStart;
    if (Length > 0xFC || Length < 6) return;
    CopyMem (NvsBuf, ReplayStart, Length);
    TableAddr32 = (UINT32)(PageAddr + 0x100);
    CopyMem (NvsBuf + 2, &TableAddr32, 4);
    CopyMem (NvsBuf + 0xFC, &Ctx->Status.MicrocodeRev, 4);
    CopyMem (NvsBuf + 0x100, &mPendingMsrs, sizeof (mPendingMsrs));
  } else
#endif
  {
    // Copy 61-byte IA32 code at +0x00 and patch TableAddr32 (+0x80) at offset +0x02.
    CopyMem (NvsBuf, mIa32MsrReplayCode, sizeof (mIa32MsrReplayCode));
    TableAddr32 = (UINT32)(PageAddr + 0x80ULL);
    CopyMem (NvsBuf + 2, &TableAddr32, sizeof (UINT32));

    // Copy MSR replay table at +0x80.
    CopyMem (NvsBuf + 0x80, &mPendingMsrs, sizeof (mPendingMsrs));
  }

  if (AlreadyRegistered) {
    Ctx->Status.S3.Ia32MsrRecordCount = mPendingMsrs.Count;
    return;
  }

  // Register via EFI_BOOT_SCRIPT_DISPATCH_OPCODE (0x08) — NEVER DISPATCH_2 (0x09).
  Status = mS3SaveState->Write (
                           mS3SaveState,
                           EFI_BOOT_SCRIPT_DISPATCH_OPCODE,
                           PageAddr
                           );
  if (!EFI_ERROR (Status)) {
    mThunkPageAddr                    = PageAddr;
    Ctx->Status.S3.Ia32DispatchEntries++;
    Ctx->Status.S3.TotalEntries++;
    Ctx->Status.S3.Ia32ThunkAddress   = PageAddr;
    Ctx->Status.S3.Ia32MsrRecordCount = mPendingMsrs.Count;
  }
}
