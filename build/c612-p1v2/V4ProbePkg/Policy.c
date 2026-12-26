/** Capture only clock, CPU, memory ratio and power policy fields of known layouts. */
#include "Probe.h"

STATIC EFI_GUID mSetup = {0xEC87D643,0xEBA4,0x4BB5,{0xA1,0xE5,0x3F,0x3E,0x36,0xB2,0x0D,0xA9}};

STATIC BOOLEAN Variable (CHAR16 *Name, EFI_GUID *Guid, VOID *Data, UINTN Expected)
{
  UINTN Length = Expected;
  UINT32 Attributes = 0;
  EFI_STATUS Status = gRT->GetVariable (Name, Guid, &Attributes, &Length, Data);
  if (EFI_ERROR (Status) && Status != EFI_BUFFER_TOO_SMALL) {
    Line ("VAR %s status=%r", Name, Status);
    return FALSE;
  }
  Line ("VAR %s size=%x expected=%x attributes=%08x valid=%u", Name, (UINT32)Length, (UINT32)Expected,
        Attributes, Status == EFI_SUCCESS && Length == Expected);
  return (BOOLEAN)(Status == EFI_SUCCESS && Length == Expected);
}

STATIC UINT16 Word (CONST UINT8 *Bytes, UINTN Offset)
{
  return ReadUnaligned16 ((CONST UINT16 *)(Bytes + Offset));
}

STATIC VOID Bytes (CONST CHAR8 *Name, CONST UINT8 *Data, UINT32 Start, UINT32 Size)
{
  CHAR8 Text[16 * 3 + 1];
  UINT32 Index, Length, Used;
  while (Size > 0) {
    Length = MIN (Size, 16);
    Used = 0;
    for (Index = 0; Index < Length; ++Index) {
      Used += (UINT32)AsciiSPrint (Text + Used, sizeof (Text) - Used, "%02x ", Data[Start + Index]);
    }
    Line ("  %a[%04x] %a", Name, Start, Text);
    Size -= Length;
    Start += Length;
  }
}

#if V4_BOARD == 99
STATIC VOID ClockVariables (VOID)
{
  EFI_GUID Shadow = {0x6B9CFDF4,0xFCD2,0x4EA2,{0xD7,0x96,0x7F,0xD0,0x6C,0x91,0xF4,0x91}};
  EFI_GUID Me = {0x4B681DB5,0xDE3A,0x46EA,{0x8E,0x0C,0xA2,0xF7,0xEA,0xE1,0xC4,0xB8}};
  EFI_GUID Preboot = {0x35C6CCB8,0xE380,0x41EF,{0x5B,0xA7,0x92,0x85,0x0D,0x9A,0x5A,0x0A}};
  EFI_GUID Cache = {0x64192DCA,0xD034,0x49D2,{0xA6,0xDE,0x65,0xA8,0x29,0xEB,0x4C,0x74}};
  UINT8 Proc[16], Hsw[17], Icc[30];
  UINT32 Data[6];
  UINT32 Value;

  if (Variable (L"ProcMitAttrib", &mSetup, Proc, sizeof (Proc))) {
    Line ("MIT bclk_visible=%u gear_visible=%u", Proc[7], Proc[8]);
    Bytes ("ProcMitAttrib", Proc, 0, sizeof (Proc));
  }
  if (Variable (L"HswMitAttrib", &mSetup, Hsw, sizeof (Hsw))) {
    Bytes ("HswMitAttrib", Hsw, 0, sizeof (Hsw));
  }
  if (Variable (L"IccData", &Cache, Icc, sizeof (Icc))) {
    Line ("ICC saved_divider=%u", Icc[9]);
    Bytes ("IccData", Icc, 0, sizeof (Icc));
  }
  if (Variable (L"PREBOOT CLOCK DATA", &Preboot, Data, sizeof (Data))) {
    Line ("PREBOOT HostClk=%u GearRatio=%u raw=%08x,%08x,%08x,%08x,%08x,%08x",
          Data[0], Data[4], Data[0], Data[1], Data[2], Data[3], Data[4], Data[5]);
  }
  if (Variable (L"ME VAR SHADOW", &Shadow, &Value, sizeof (Value))) {
    Line ("ME VAR SHADOW=%08x", Value);
  }
  if (Variable (L"ME VARIABLE", &Me, &Value, sizeof (Value))) {
    Line ("ME VARIABLE=%08x", Value);
  }
}
#endif

VOID ReadPolicy (PROBE *Probe)
{
  UINT8 *Setup = Probe->Setup;
  UINT8 *Intel = Probe->Intel;
  UINT32 Row;
  UINT32 Icc;
  UINT32 Cstate;
  UINT32 Xe;
  BOOLEAN SetupValid = Variable (L"Setup", &mSetup, Setup, SETUP_BYTES);
  BOOLEAN IntelValid = Variable (L"IntelSetup", &mSetup, Intel, INTEL_BYTES);

  Probe->Layout = (BOOLEAN)(SetupValid && IntelValid &&
                    ((Probe->ModelMatch && Probe->BiosMatch && !Probe->Virtual) || (V4_TEST && Probe->Tcg)));
  if (!Probe->Layout) {
    Line ("POLICY skipped, board/BIOS, virtualization or store layout mismatch");
    return;
  }
#if V4_BOARD == 99
  Icc = 0x12EB;
  Cstate = 0x6C;
  Xe = 0x16C6;
  // Gigabyte Setup requests and the IntelSetup reporting bytes are distinct.
  Line ("IDLE_SETUP xmp_FB=%u c3_AB=%u c6_AC=%u eist_AE=%u",
        Setup[0xFB], Setup[0xAB], Setup[0xAC], Setup[0xAE]);
  Line ("IDLE_INTEL monitor_7D=%u form_160E=%u hwpm_177E=%u autonomous_177F=%u",
        Intel[0x7D], Intel[0x160E], Intel[0x177E], Intel[0x177F]);
  Line ("POLICY F23c turbo=%u cpu_ratio=%u uncore=%u memory_code=%04x power=%u current=%u "
        "turbo3=%u active_cores=%u ht=%u per_core=%u", Setup[0x54], Word (Setup, 0x34),
        Word (Setup, 0x8D), Word (Setup, 0xFC), Word (Setup, 0x92), Word (Setup, 0x94),
        Setup[0xA6], Setup[0xA8], Setup[0xA9], Setup[0xCA]);
  Line ("MIT cpu_bclk=%08x host_pcie=%08x gear=%08x host_clock=%08x",
        ReadUnaligned32 ((UINT32 *)(Setup + 0x3A)), ReadUnaligned32 ((UINT32 *)(Setup + 0x3E)),
        ReadUnaligned32 ((UINT32 *)(Setup + 0x42)), ReadUnaligned32 ((UINT32 *)(Setup + 0x4A)));
  Line ("INTEL turbo=%u flex_override=%u core_ratio=%u xe=%u oc_lock_raw=%u power_lock=%u "
        "efficient_turbo=%u PCIE_3=%u", Intel[0xB4], Intel[0xA4], Intel[0xA3], Intel[0x13DB],
        Intel[0x13DC], Intel[0x13BF], Intel[0x13A9], Intel[0x539]);
  Bytes ("Setup", Setup, 0x34, 0x21);
  Bytes ("Setup", Setup, 0x85, 0x45);
  ClockVariables ();
#else
  Icc = 0x1185;
  Cstate = 0x69;
  Xe = 0x155A;
  Line ("POLICY A34 dell_turbo=%u intel_turbo=%u flex_override=%u core_ratio=%u xe=%u "
        "oc_lock_raw=%u power_lock=%u efficient_turbo=%u oc_feature=%u core_max_oc=%u",
        Setup[0x179], Intel[0xB1], Intel[0xA1], Intel[0xA0], Intel[0x1270], Intel[0x1271],
        Intel[0x1256], Intel[0x1240], Intel[0x14B3], Intel[0x14D5]);
  Bytes ("IntelSetup", Intel, 0x1240, 0x32);
  Bytes ("IntelSetup", Intel, 0x14B3, 0x2C);
#endif
  Line ("CSTATE package_limit=%u C3_report=%u C6_report=%u",
        Intel[Cstate], Intel[Cstate+1], Intel[Cstate+2]);
  Line ("ICC override=%u watchdog=%u profile=%u pll_shutdown=%u freq1=%u freq2=%u "
        "spread1=%u spread2=%u divider=%u gate_block=%u gate_row=%u locks=%u gate_edit=%u image=%u",
        Intel[Icc], Intel[Icc+1], Intel[Icc+4], Intel[Icc+7], Word (Intel, Icc+14), Word (Intel, Icc+16),
        Intel[Icc+19], Intel[Icc+20], Intel[Icc+22], Intel[Icc+25], Intel[Icc+34], Intel[Icc+36],
        Intel[Icc+38], Intel[Icc+40]);
  Bytes ("IntelSetup", Intel, Icc, 41);
  for (Row = 0; Row < RATIO_ROWS; ++Row) {
#if V4_BOARD == 99
    Line ("RATIO count=%u Setup[%04x]=%04x IntelSetup[%04x]=%04x per_core[%u]=%04x",
          Row+1, 0x55 + 2*Row, Word (Setup, 0x55 + 2*Row), Xe + 2*Row, Word (Intel, Xe + 2*Row),
          Row+1, Word (Setup, 0xCB + 2*Row));
#else
    Line ("RATIO count=%u IntelSetup[%04x]=%04x", Row+1, Xe + 2*Row, Word (Intel, Xe + 2*Row));
#endif
  }
}
