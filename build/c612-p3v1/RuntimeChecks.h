// Offline 5C native runtime eligibility only. Cannot establish lab validation.
#ifndef C612_RUNTIME_CHECKS_H
#define C612_RUNTIME_CHECKS_H
STATIC
BOOLEAN
NativeSnapshotValid (CONST C612_HW_CAPS *Caps, CONST C612_STORE_SESSION *Session)
{
  UINTN I;
  if (!Caps->IsNativeDellC612A34 || Caps->IsVirtualized ||
      (Caps->CpuSignature != C612_CPUID_HASWELL_EP_V3 && Caps->CpuSignature != C612_CPUID_BROADWELL_EP_V4) ||
      !Caps->MsrFlexRatioValid || !Caps->MsrPkgPowerLimitValid) {
    return FALSE;
  }
  // C612StoreLoad verifies exact lengths on both the query and fetch.
  for (I = 0; I < C612_STORE_COUNT; I++) {
    UINT32 Attr = Session->Stores[I].Attributes;
    if (!Session->Stores[I].Loaded ||
        (Attr != (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS) &&
         Attr != (EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS | EFI_VARIABLE_RUNTIME_ACCESS))) {
      return FALSE;
    }
  }
  return TRUE;
}
#endif
