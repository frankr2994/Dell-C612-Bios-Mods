// OVMF only. Feed the same Type 9 decoder and bridge resolver as native scans.
STATIC PCI_NODE *
FixtureRoot (SLOT_MAP *M, UINT8 D, UINT8 F, UINT8 Sec, UINT8 Last, UINT8 Width)
{
  PCI_NODE *N = &M->Nodes[M->Count++];
  N->Bridge = TRUE;
  N->Dev = D;
  N->Fn = F;
  N->Secondary = Sec;
  N->Last = Last;
  N->LinkValid = TRUE;
  N->Gen = 3;
  N->Width = Width;
  return N;
}

STATIC PCI_NODE *
FixtureEndpoint (SLOT_MAP *M, UINT8 Bus, UINT8 Device, CONST CHAR8 *Owner)
{
  PCI_NODE *N = &M->Nodes[M->Count++];
  N->Bus = Bus;
  N->Dev = Device;
  N->Width = 4;
  N->Gen = 3;
  N->Nvme = (BOOLEAN)(Owner != NULL);
  N->Owner = Owner;
  return N;
}

STATIC VOID
FixtureRecord (SLOT_MAP *M, UINT8 Slot, UINT8 Bus, UINT8 Usage)
{
  UINT8 Data[17];
  ZeroMem (Data, sizeof (Data));
  Data[0] = 9;
  Data[1] = sizeof (Data);
  Data[7] = Usage;
  Data[9] = Slot;
  Data[15] = Bus;
  Data[16] = Slot == 6 ? 16 : 0;
  RecordType9 (M, Data);
}

STATIC VOID
RunSlotFixtures (SLOT_MAP *M, BOOLEAN SecondSocket)
{
  STATIC CONST UINT8 Splits[][4] = {
    {4,4,4,4}, {8,0,4,4}, {4,4,8,0}, {8,0,8,0}, {16,0,0,0}
  };
  STATIC CONST UINT8 Masks[] = {15,13,7,5,1};
  UINT32 Checks = 0;
  for (UINT8 Mode = 0; Mode < 5; Mode++) {
    ZeroMem (M, sizeof (*M));
    UINT8 Bus = (UINT8)(20 + Mode * 9);
    FixtureRecord (M, 2, Bus, 4);
    for (UINT8 F = 0; F < 4; F++) {
      if (!Splits[Mode][F]) continue;
      FixtureRoot (M, 2, F, Bus+F, Bus+F, Splits[Mode][F]);
      FixtureEndpoint (M, Bus+F, 0, "EDK2");
    }
    Resolve (M);
    if (M->Slots[1].Functions == Masks[Mode] &&
        !CompareMem (M->Slots[1].Width, Splits[Mode], 4) &&
        M->Slots[1].Endpoints == M->Count/2 && !M->Slots[1].Conflict) ++Checks;
  }
  ZeroMem (M, sizeof (*M));
  FixtureRecord (M, 1, 0x40, 4);
  FixtureRoot (M, 1, 0, 0x40, 0x40, 8);
  FixtureEndpoint (M, 0x40, 0, NULL);
  FixtureRoot (M, 2, 0, 7, 7, 4)->Number = 4;
  FixtureRecord (M, 2, 7, 4);
  FixtureEndpoint (M, 7, 0, NULL);
  Resolve (M);
  if (M->Slots[0].Width[0] == 8 && M->Slots[0].Endpoints == 1) ++Checks;
  if (!AsciiStrCmp (SlotState (M, 2), "Unknown") && M->Slots[1].Conflict) ++Checks;
  if (!AsciiStrCmp (SlotState (M, 5), "Unknown")) ++Checks;

  ZeroMem (M, sizeof (*M));
  M->Fixture = TRUE;
  FixtureRoot (M, 1, 0, 1, 1, 0);
  FixtureRoot (M, 1, 1, 2, 2, 4)->Number = 11;
  FixtureRecord (M, 1, 1, 3);
  FixtureEndpoint (M, 2, 0, "Stock AMI");
  FixtureRecord (M, 2, 3, 4);
  for (UINT8 F = 0; F < 4; ++F) {
    FixtureRoot (M, 2, F, 3+F, 3+F, 4);
    FixtureEndpoint (M, 3+F, 0, "EDK2 C612");
  }
  FixtureRoot (M, 28, 2, 7, 7, 0);
  FixtureRecord (M, 3, 7, 3);
  FixtureRoot (M, 3, 0, 8, 11, 8);
  FixtureRoot (M, 3, 2, 12, 12, 8);
  FixtureRecord (M, 4, 8, 4);
  FixtureRoot (M, 0, 0, 9, 11, 8)->Bus = 8;
  FixtureRoot (M, 1, 0, 10, 10, 4)->Bus = 9;
  FixtureEndpoint (M, 10, 0, NULL);
  FixtureEndpoint (M, 12, 0, NULL);
  FixtureRecord (M, 5, 13, 2);
  if (SecondSocket) {
    PCI_NODE *Root = FixtureRoot (M, 2, 0, 0x81, 0x81, 8);
    Root->Bus = 0x80;
    Root->Iio1 = TRUE;
    FixtureEndpoint (M, 0x81, 0, NULL)->Iio1 = TRUE;
  }
  FixtureRecord (M, 6, 15, 4);
  FixtureRoot (M, 28, 1, 14, 15, 1);
  FixtureRoot (M, 0, 0, 15, 15, 0)->Bus = 14;
  FixtureEndpoint (M, 15, 1, NULL);
  FixtureEndpoint (M, 15, 2, NULL);
  Resolve (M);
  if (M->Slots[0].Functions == 3 && !AsciiStrCmp (SlotState (M, 1), "Populated")) ++Checks;
  if (M->Slots[1].Endpoints == 4) ++Checks;
  if (!AsciiStrCmp (SlotState (M, 3), "Empty")) ++Checks;
  if (M->Slots[3].Bridge && M->Slots[3].Endpoints == 2 && M->Slots[3].Functions == 5) ++Checks;
  if (!AsciiStrCmp (SlotState (M, 5), "Unknown")) ++Checks;
  if (M->Slots[5].Endpoints == 1 && M->Nodes[M->Count-1].Slot == 6 && !M->Nodes[M->Count-2].Slot) ++Checks;
  M->FixtureChecks = Checks;
}
