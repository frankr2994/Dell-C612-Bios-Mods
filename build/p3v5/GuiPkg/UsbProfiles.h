// Portable tuning profiles. No raw NVRAM, boot media, credentials or machine IDs.
STATIC CONST T5810_FIELD_ID mPortableFields[] = {
  T5810_FID_SETUP_ABOVE_4G, T5810_FID_PCI_64BIT_ALLOC,
  T5810_FID_SETUP_PCI_MMIO_SPACE, T5810_FID_MMIOH_BASE, T5810_FID_MMIOH_SIZE,
  T5810_FID_IIO_PORT1_BIFURC, T5810_FID_IIO_PORT2_BIFURC, T5810_FID_IIO_PORT3_BIFURC,
  T5810_FID_EXT_LINK, T5810_FID_EXT_ASPM, T5810_FID_EXT_FAN_MODE, T5810_FID_EXT_FAN_LEVEL,
  T5810_FID_EXT_SPEEDSTEP, T5810_FID_EXT_IDLE, T5810_FID_EXT_C1E, T5810_FID_EXT_PKG_LIMIT,
  T5810_FID_EXT_EPB_MODE, T5810_FID_EXT_EPB, T5810_FID_EXT_EFFICIENT_P,
  T5810_FID_CPU_C3_REPORT, T5810_FID_CPU_C6_REPORT
};

#pragma pack(1)
typedef struct {
  UINT32 Magic, Version, Signature, Archetype, Cores, Slot;
  T5810_OC_PROFILE Profile;
  UINT32 Values[ARRAY_SIZE (mPortableFields)];
  UINT32 Checksum;
} BLASTED_PROFILE;
#pragma pack()

STATIC EFI_STATUS
StagePortable (BLASTED_PROFILE *P)
{
  STATIC T5810_STORE_SESSION Before;
  CONST CHAR8 *Reason = NULL;
  T5810_OC_PROFILE *Oc = &P->Profile;
  T5810_OC_PROFILE Prior = gModCfg.ActiveSettings;
  UINT32 Check;
  if (EFI_ERROR (gBS->CalculateCrc32 (P, OFFSET_OF (BLASTED_PROFILE, Checksum), &Check)) ||
      P->Checksum != Check || P->Magic != SIGNATURE_32 ('B','5','8','1') || P->Version != 1 ||
      P->Signature != gCaps.CpuSignature || P->Archetype != (UINT32)T5810ClassifyCpu (&gCaps) ||
      P->Cores != gCaps.PackageCores || P->Slot != (UINT32)gProfileSlotSel ||
      Oc->ReBarEnabled > 1 || Oc->TbuV3Enabled > 1 || Oc->Valid != 1 ||
      (Oc->TbuV3Enabled && !IsLockedV3 ()) ||
      (Oc->ReBarTargetSizeCode && Oc->ReBarTargetSizeCode < 8)) return EFI_INVALID_PARAMETER;
  ZeroMem (Oc->Name, sizeof (Oc->Name));
  AsciiStrCpyS (Oc->Name, sizeof (Oc->Name), "USB profile");
  ZeroMem (Oc->Reserved, sizeof (Oc->Reserved));
  if (EFI_ERROR (T5810ModConfigValidateProfile (Oc, &gCaps, &Reason))) return EFI_UNSUPPORTED;

  CopyMem (&Before, &gSession, sizeof (Before));
  for (UINTN I = 0; I < ARRAY_SIZE (mPortableFields); I++) {
    T5810_FIELD_ID Id = mPortableFields[I];
    CONST T5810_FIELD_DESC *D = T5810GetFieldDesc (Id);
    T5810_FIELD_EVAL Eval;
    UINT32 V = P->Values[I];
    BOOLEAN Valid = D->EnumOptionCount == 0;
    if (Staged (Id) == V) continue;
    for (UINTN J = 0; J < D->EnumOptionCount; J++) {
      if (D->EnumOptions[J].Value == V) Valid = TRUE;
    }
    if (!Valid || EFI_ERROR (T5810EvaluateField (&gSession, &gCaps, Id, &Eval)) ||
        !Eval.Editable || FieldRequirement (Id) ||
        EFI_ERROR (T5810StoreStageField (&gSession, &gCaps, Id, V, &Reason))) {
      CopyMem (&gSession, &Before, sizeof (Before));
      return EFI_ACCESS_DENIED;
    }
  }
  gModCfg.ActiveSettings = *Oc;
  if (!ReBarReadyToSave ()) {
    gModCfg.ActiveSettings = Prior;
    CopyMem (&gSession, &Before, sizeof (Before));
    return EFI_UNSUPPORTED;
  }
  gModCfg.ActiveProfileIndex = 0xFF;
  gModCfgDirty = TRUE;
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
ProfileFile (EFI_FILE_PROTOCOL *Root, BOOLEAN Export, CHAR16 *Name, UINTN NameSize)
{
  EFI_STATUS Status;
  EFI_FILE_PROTOCOL *File;
  BLASTED_PROFILE P;
  UINTN Bytes = sizeof (P);
  UINT32 Number;
  if (!gStoresLiveLoaded) return EFI_NOT_READY;
  // Allocate a fresh revision. For import, find the highest revision of the selected slot.
  for (Number = 0; Number < 100; Number++) {
    UnicodeSPrint (Name, NameSize, L"BB%u-%02u.CFG", (UINT32)gProfileSlotSel+1,
                   Export ? Number : 99U-Number);
    Status = Root->Open (Root, &File, Name, EFI_FILE_MODE_READ, 0);
    if (Status == EFI_NOT_FOUND) {
      if (Export) break;
      continue;
    }
    if (EFI_ERROR (Status)) return Status;
    if (!Export) {
      UINT8 Trailing;
      Status = File->Read (File, &Bytes, &P);
      if (!EFI_ERROR (Status) && Bytes == sizeof (P)) {
        Bytes = 1;
        Status = File->Read (File, &Bytes, &Trailing);
        if (!EFI_ERROR (Status)) Status = Bytes ? EFI_BAD_BUFFER_SIZE : StagePortable (&P);
      } else Status = EFI_BAD_BUFFER_SIZE;
      File->Close (File);
      return Status;
    }
    File->Close (File);
  }
  if (Number == 100) return Export ? EFI_VOLUME_FULL : EFI_NOT_FOUND;
  ZeroMem (&P, sizeof (P));
  P.Magic = SIGNATURE_32 ('B','5','8','1');
  P.Version = 1;
  P.Signature = gCaps.CpuSignature;
  P.Archetype = (UINT32)T5810ClassifyCpu (&gCaps);
  P.Cores = gCaps.PackageCores;
  P.Slot = (UINT32)gProfileSlotSel;
  P.Profile = gModCfg.ActiveSettings;
  P.Profile.Valid = 1;
  ZeroMem (P.Profile.Name, sizeof (P.Profile.Name));
  ZeroMem (P.Profile.Reserved, sizeof (P.Profile.Reserved));
  for (UINTN I = 0; I < ARRAY_SIZE (mPortableFields); I++) {
    if (EFI_ERROR (T5810StoreGetField (&gSession, mPortableFields[I], &P.Values[I]))) return EFI_NOT_READY;
  }
  Status = gBS->CalculateCrc32 (&P, OFFSET_OF (BLASTED_PROFILE, Checksum), &P.Checksum);
  if (EFI_ERROR (Status)) return Status;
  Status = Root->Open (Root, &File, Name, EFI_FILE_MODE_CREATE | EFI_FILE_MODE_READ | EFI_FILE_MODE_WRITE, 0);
  if (EFI_ERROR (Status)) return Status;
  Status = WriteCapture (File, &P, sizeof (P));
  if (!EFI_ERROR (Status)) Status = File->Flush (File);
  if (EFI_ERROR (Status)) File->Delete (File);
  else Status = File->Close (File);
  return Status;
}

STATIC VOID
TransferProfile (BOOLEAN Export)
{
  EFI_FILE_PROTOCOL *Root;
  CHAR16 Name[20];
  EFI_STATUS Status = CaptureRoot (&Root);
  if (EFI_ERROR (Status)) {
    SetToast (COL_WARN_TX, "Connect one removable FAT32 USB drive.");
    return;
  }
  Status = ProfileFile (Root, Export, Name, sizeof (Name));
  Root->Close (Root);
  LogEvent ("PROFILE_USB export=%u slot=%d status=%r pl1=%u\r\n", (UINT32)Export,
            gProfileSlotSel+1, Status, (UINT32)gModCfg.ActiveSettings.Pl1Watts);
  if (EFI_ERROR (Status)) SetToast (COL_WARN_TX, "USB profile rejected (%r). Settings unchanged.", Status);
  else if (Export) SetToast (COL_VERIFIED_TX, "Exported active tuning to %s", Name);
  else SetToast (COL_PENDING_TX, "Staged %s. Review with F10 or discard with F5.", Name);
}
