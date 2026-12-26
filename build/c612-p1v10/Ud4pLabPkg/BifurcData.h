#ifndef UD4P_BIFURC_DATA_H_
#define UD4P_BIFURC_DATA_H_

/* FormSet GUID for native BIOS Setup -> Peripherals -> PCIe Slot Bifurcation & Status */
#define UD4P_BIFURC_FORMSET_GUID \
  { 0x6D4F23F0, 0xB1F0, 0x4A10, { 0x9B, 0x01, 0x20, 0x26, 0x12, 0x26, 0x00, 0x02 } }

/* Buffer VarStore GUID (private HII storage routed cleanly to IntelSetup on F10 Save) */
#define UD4P_BIFURC_VARSTORE_GUID \
  { 0x6D4F23F0, 0xB1F0, 0x4A10, { 0x9B, 0x01, 0x20, 0x26, 0x12, 0x26, 0x00, 0x03 } }

/* Stock GA-X99-UD4P IntelSetup GUID & verified offsets */
#define UD4P_INTEL_SETUP_GUID \
  { 0xEC87D643, 0xEBA4, 0x4BB5, { 0xA1, 0xE5, 0x3F, 0x3E, 0x36, 0xB2, 0x0D, 0xA9 } }

/* AMI TSE Setup Enter notification protocol/event GUID (used by Gigabyte HddSecurityErase) */
#define UD4P_AMITSE_SETUP_ENTER_GUID \
  { 0x71202EEE, 0x5F53, 0x40D9, { 0xAB, 0x3D, 0x9E, 0x0C, 0x26, 0xD9, 0x66, 0x57 } }

#define UD4P_BIFURC_VARSTORE_ID    0x1000
#define UD4P_BIFURC_FORM_ID        0x0001

#define UD4P_QID_IOU1_PCIE14       0x2001
#define UD4P_QID_IOU0_PCIE2        0x2002
#define UD4P_QID_IOU2_PCIE3        0x2003

#define UD4P_INTEL_SETUP_SIZE      0x17CD
#define UD4P_OFF_IOU0_PCIE2        0x0531
#define UD4P_OFF_IOU1_PCIE14       0x0535
#define UD4P_OFF_IOU2_PCIE3        0x0539

/* Intel IIO bifurcation encodings (identical across F22, F23c, F23f) */
#define UD4P_IOU_X4X4X4X4          0x00
#define UD4P_IOU_X4X4X8            0x01
#define UD4P_IOU_X8X4X4            0x02
#define UD4P_IOU_X8X8              0x03
#define UD4P_IOU_X16               0x04

#define UD4P_IOU2_X4X4             0x00
#define UD4P_IOU2_X8               0x01
#define UD4P_IOU_AUTO              0xFF

#pragma pack(1)
typedef struct {
  UINT8  Iou1;      /* PCIE_1 (x16) / PCIE_4 (x8 shared) -> IntelSetup[0x0535] */
  UINT8  Iou0;      /* PCIE_2 (x16)                      -> IntelSetup[0x0531] */
  UINT8  Iou2;      /* PCIE_3 (x8)                       -> IntelSetup[0x0539] */
  UINT8  Reserved;
} UD4P_BIFURC_NVDATA;
#pragma pack()

#endif
