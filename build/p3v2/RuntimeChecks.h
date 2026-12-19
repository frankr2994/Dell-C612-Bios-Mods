// Offline 5C native runtime eligibility only. Cannot establish lab validation.
#ifndef T5810_RUNTIME_CHECKS_H
#define T5810_RUNTIME_CHECKS_H
STATIC
BOOLEAN
NativeSnapshotValid (CONST T5810_HW_CAPS *Caps, CONST T5810_STORE_SESSION *Session)
{
  UINTN I;
  if (!Caps->IsNativeDellT5810A34 || Caps->IsVirtualized ||
      (Caps->CpuSignature != T5810_CPUID_HASWELL_EP_V3 && Caps->CpuSignature != T5810_CPUID_BROADWELL_EP_V4) ||
      !Caps->MsrFlexRatioValid || !Caps->MsrPkgPowerLimitValid) {
    return FALSE;
  }
  // T5810StoreLoad verifies exact lengths on both the query and fetch.
  for (I = 0; I < T5810_STORE_COUNT; I++) {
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
