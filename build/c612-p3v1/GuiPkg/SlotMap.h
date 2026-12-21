#ifndef SLOT_MAP_H_
#define SLOT_MAP_H_

#define SLOT_COUNT 6
#define MAX_INVENTORY 128

typedef struct {
  UINT8 Bus, Dev, Fn, Secondary, Last, Width, Gen;
  UINT16 Number, Vendor, Device;
  BOOLEAN LinkValid, Bridge, Nvme, Rebar, Sriov, Iio1;
  UINT8 Depth, RootDev, RootFn;
  CONST CHAR8 *Owner;
  UINT8 Slot;
} PCI_NODE;

typedef struct {
  UINT8 Functions, Width[4], Gen[4], Endpoints;
  UINT8 Usage, Bus;
  BOOLEAN Conflict, LinkUnknown, Live, Bridge;
} PHYSICAL_SLOT;

typedef struct {
  PCI_NODE Nodes[MAX_INVENTORY];
  UINTN Count;
  PHYSICAL_SLOT Slots[SLOT_COUNT];
  BOOLEAN Incomplete;
  BOOLEAN Fixture;
  BOOLEAN Q35Walk;
  CHAR8 Evidence[128];
  UINT32 FixtureChecks;
} SLOT_MAP;

VOID ScanSlots (SLOT_MAP *Map, CONST C612_HW_CAPS *Caps);
CONST CHAR8 *SlotState (CONST SLOT_MAP *Map, UINTN Id);
#endif
