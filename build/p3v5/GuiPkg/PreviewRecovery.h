// OVMF-only. The next session sees a pending edit set, never a change to PEI.
#if T5810_OVMF_MOCK_BUILD
typedef struct {
  UINT32 Magic, Version, Cpu, Arch, Cores, Nvme;
  T5810_OC_PROFILE Tuning;
  UINT32 Values[T5810_FID_COUNT];
  UINT32 Crc;
} PREVIEW_STATE;

STATIC EFI_GUID mPreviewGuid = { 0x1d2c5810,0xee37,0x4054,{0xb8,0xb2,0x45,0x42,0xaa,0x62,0xd4,0x11} };

STATIC EFI_STATUS
SnapshotPreview (BOOLEAN Trial)
{
  PREVIEW_STATE P, Verify;
  EFI_STATUS S;
  UINTN Len = sizeof (Verify);
  CHAR16 *Key = Trial ? L"BlastedTrial" : L"BlastedPrevious";
  if (!gStoresLiveLoaded || !T5810CanWriteNvram (&gCaps,NULL)) return EFI_WRITE_PROTECTED;
  ZeroMem (&P,sizeof (P));
  P.Magic = SIGNATURE_32 ('B','B','V','M');
  P.Version = 1;
  P.Cpu = gCaps.CpuSignature;
  P.Arch = (UINT32)T5810ClassifyCpu (&gCaps);
  P.Cores = gCaps.PackageCores;
  P.Tuning = Trial ? gModCfg.ActiveSettings : gModCfgOrig.ActiveSettings;
  P.Nvme = Trial ? gModCfg.Edk2NvmeEnable : gModCfgOrig.Edk2NvmeEnable;
  for (UINTN I = 0; I < T5810_FID_COUNT; I++) {
    S = Trial ? T5810StoreGetField (&gSession, (T5810_FIELD_ID)I, &P.Values[I])
              : T5810StoreGetOriginalField (&gSession, (T5810_FIELD_ID)I, &P.Values[I]);
    if (EFI_ERROR (S)) return S;
  }
  S = gBS->CalculateCrc32 (&P,OFFSET_OF (PREVIEW_STATE,Crc),&P.Crc);
  if (EFI_ERROR (S)) return S;
  S = gRT->SetVariable (Key, &mPreviewGuid, EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS,
                        sizeof (P), &P);
  if (EFI_ERROR (S)) return S;
  S = gRT->GetVariable (Key,&mPreviewGuid,NULL,&Len,&Verify);
  if (EFI_ERROR (S) || Len != sizeof (P) || CompareMem (&Verify,&P,Len)) return EFI_DEVICE_ERROR;
  LogEvent ("SNAPSHOT saved trial=%u\r\n",(UINT32)Trial);
  return EFI_SUCCESS;
}

STATIC EFI_STATUS
RecallPreview (BOOLEAN Trial)
{
  STATIC T5810_STORE_SESSION Before;
  PREVIEW_STATE P;
  UINTN Len = sizeof (P);
  UINT32 Crc;
  EFI_STATUS S;
  CHAR16 *Key = Trial ? L"BlastedTrial" : L"BlastedPrevious";
  if (!gStoresLiveLoaded || !T5810CanWriteNvram (&gCaps,NULL)) return EFI_WRITE_PROTECTED;
  S = gRT->GetVariable (Key,&mPreviewGuid,NULL,&Len,&P);
  if (EFI_ERROR (S)) return S;
  if (Trial) {
    S = gRT->SetVariable (Key,&mPreviewGuid,0,0,NULL);
    if (EFI_ERROR (S) || gModCfg.Watchdog.SafeModeActive) return EFI_ABORTED;
  }
  if (Len != sizeof (P) || P.Magic != SIGNATURE_32 ('B','B','V','M') || P.Version != 1 ||
      P.Cpu != gCaps.CpuSignature || P.Arch != (UINT32)T5810ClassifyCpu (&gCaps) ||
      P.Cores != gCaps.PackageCores || P.Nvme > 1 ||
      EFI_ERROR (gBS->CalculateCrc32 (&P,OFFSET_OF (PREVIEW_STATE,Crc),&Crc)) || P.Crc != Crc ||
      P.Tuning.Name[sizeof (P.Tuning.Name)-1] != 0 ||
      EFI_ERROR (T5810ModConfigValidateProfile (&P.Tuning,&gCaps,NULL))) return EFI_INVALID_PARAMETER;
  CopyMem (&Before,&gSession,sizeof (Before));
  for (UINTN I = 0; I < T5810_FID_COUNT; I++) {
    T5810_FIELD_ID Id = (T5810_FIELD_ID)I;
    CONST T5810_FIELD_DESC *D = T5810GetFieldDesc (Id);
    T5810_FIELD_EVAL Eval;
    UINT32 V = P.Values[I];
    BOOLEAN Found = D->EnumOptionCount == 0;
    if (Staged (Id) == V) continue;
    for (UINTN J = 0; J < D->EnumOptionCount; J++) {
      if (D->EnumOptions[J].Value == V) Found = TRUE;
    }
    if (!Found || (Id == T5810_FID_OC_FEATURE && V != 0) ||
        EFI_ERROR (T5810EvaluateField (&gSession,&gCaps,Id,&Eval)) || !Eval.Editable ||
        EFI_ERROR (T5810StoreStageField (&gSession,&gCaps,Id,V,NULL))) {
      CopyMem (&gSession,&Before,sizeof (Before));
      return EFI_ACCESS_DENIED;
    }
  }
  if (BenchPending () && (!Trial || !BenchReady (&P.Tuning))) {
    CopyMem (&gSession,&Before,sizeof (Before));
    return EFI_ACCESS_DENIED;
  }
  gModCfg.ActiveSettings = P.Tuning;
  gModCfg.ActiveProfileIndex = 0xFF;
  gModCfg.Edk2NvmeEnable = (UINT8)P.Nvme;
  gModCfgDirty = TRUE;
  LogEvent ("SNAPSHOT staged trial=%u fan=%u\r\n",(UINT32)Trial,Staged (T5810_FID_EXT_FAN_LEVEL));
  return EFI_SUCCESS;
}
#endif
