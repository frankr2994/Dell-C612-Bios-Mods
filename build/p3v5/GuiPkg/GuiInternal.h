/** @file
  Internal types, palette, telemetry, and UI state definitions for T5810Gui.efi.
**/

#ifndef T5810_GUI_INTERNAL_H_
#define T5810_GUI_INTERNAL_H_

#include <Uefi.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/SimpleTextInEx.h>
#include <Protocol/SimplePointer.h>
#include <Library/T5810ConfigLib.h>

// ---------------------------------------------------------------------------
// Dark Precision Workstation Color Palette (0x00RRGGBB)
// ---------------------------------------------------------------------------
#define COL_BG             0x070405U
#define COL_TOPBAR         0x200305U
#define COL_TABBAR         0x360306U
#define COL_PANEL          0x080808U
#define COL_PANEL_HEADER   0x2C1010U
#define COL_PANEL_ALT      0x130D0DU
#define COL_ROW_SEL        0x650A08U
#define COL_ROW_HOVER      0x331414U
#define COL_BORDER         0x602626U
#define COL_BORDER_FOCUS   0xFF9A17U
#define COL_ACCENT         0xFF9A17U
#define COL_ACCENT_SOFT    0x650904U
#define COL_TEXT           0xF8F7F7U
#define COL_TEXT_DIM       0xC9BBBBU
#define COL_TEXT_MUTED     0x968D8DU
#define COL_FOOTER         0x230305U

// Status badge colors (background / border / text)
#define COL_VERIFIED_BG    0x064E3BU
#define COL_VERIFIED_BD    0x10B981U
#define COL_VERIFIED_TX    0xA7F3D0U

#define COL_PENDING_BG     0x4A2506U
#define COL_PENDING_BD     0xF59E0BU
#define COL_PENDING_TX     0xFDE68AU

#define COL_LOCKED_BG      0x253041U
#define COL_LOCKED_BD      0x968D8DU
#define COL_LOCKED_TX      0xCBD5E1U

#define COL_MISMATCH_BG    0x5A1216U
#define COL_MISMATCH_BD    0xEF4444U
#define COL_MISMATCH_TX    0xFECACAU

#define COL_UNSUPP_BG      0x1E2330U
#define COL_UNSUPP_BD      0x475569U
#define COL_UNSUPP_TX      0xC9BBBBU

#define COL_UNKNOWN_BG     0x0E324CU
#define COL_UNKNOWN_BD     0x38BDF8U
#define COL_UNKNOWN_TX     0xBAE6FDU

// Safe Mode & Warning Banners
#define COL_SAFE_BG        0x6B1218U
#define COL_SAFE_BD        0xEF4444U
#define COL_SAFE_TX        0xFEF2F2U
#define COL_WARN_BG        0x452A08U
#define COL_WARN_BD        0xF59E0BU
#define COL_WARN_TX        0xFEF3C7U

// Extra UI glyph codes rendered by Font8x16.h
#define T5810_CH_DEGREE    0x80U
#define T5810_CH_RARROW    0x81U
#define T5810_CH_LARROW    0x82U
#define T5810_CH_UARROW    0x83U
#define T5810_CH_DARROW    0x84U
#define T5810_CH_CHECK     0x85U
#define T5810_CH_LOCK      0x86U
#define T5810_CH_BULLET    0x87U

// ---------------------------------------------------------------------------
// Telemetry & Hardware Inventory Limits
// ---------------------------------------------------------------------------
#define T5810_EC_TEMP_COUNT    9U
#define T5810_EC_FAN_COUNT     5U
#define T5810_MAX_PCI_DEVS     24U
#define T5810_MAX_DIMM_SLOTS   8U
#define T5810_MAX_HII_FORMS    48U
#define T5810_MAX_TAB_ITEMS    128U

typedef struct {
  CONST CHAR8  *Name;
  CONST CHAR8  *Location;
  UINT8        EcIndex;
  BOOLEAN      Valid;
  UINT16       RawReading;     // Raw 16-bit value from PwsEc +0xA8 (subcmd 0x05)
  INT32        TempDeciC;      // Decoded temperature in 0.1 C (e.g., 425 = 42.5 C)
  UINT8        HealthStatus;   // SMBIOS status 1..6 (3=OK, 6=Non-recoverable/absent)
  BOOLEAN      IsSynthetic;
} T5810_EC_TEMP_SENSOR;

typedef struct {
  CONST CHAR8  *Name;
  UINT8        EcIndex;        // Non-contiguous on T5810: 0, 2, 3, 4, 6
  UINT8        AssocTempIdx;
  BOOLEAN      Valid;
  UINT16       LiveRpm;        // PwsEc +0xA8 (subcmd 0x02) or +0xD0 (subcmd 0x05)
  UINT16       NominalRpm;     // PwsEc +0xA0 (subcmd 0x01)
  UINT8        HealthStatus;
  BOOLEAN      IsSynthetic;
} T5810_EC_FAN_SENSOR;

typedef struct {
  UINT16   Segment;
  UINT8    Bus;
  UINT8    Dev;
  UINT8    Fn;
  UINT16   VendorId;
  UINT16   DeviceId;
  UINT32   ClassCode;
  UINT8    LinkWidth;
  UINT8    LinkSpeed;
  BOOLEAN  HasReBar;
  UINT32   ReBarCaps;
  UINT32   ReBarCtrl;
  BOOLEAN  HasSriov;
  CHAR8    Label[32];
} T5810_PCI_DEV_INFO;

typedef struct {
  CHAR8   Locator[24];
  UINT32  SizeMiB;
  UINT16  SpeedMHz;
  UINT16  TotalWidth;
  UINT16  DataWidth;
} T5810_DIMM_INFO;

typedef struct {
  EFI_GUID  FormSetGuid;
  CHAR8     Title[48];
  UINT32    PackageCount;
  UINT32    ByteSize;
  BOOLEAN   HasForms;
} T5810_HII_FORMSET_INFO;

typedef struct {
  // System & CPU strings
  CHAR8    CpuBrand[52];
  CHAR8    BiosVendor[32];
  CHAR8    BiosVersion[16];
  CHAR8    ProductName[40];

  // #GP-guarded live MSR telemetry
  BOOLEAN  GpHandlerActive;
  BOOLEAN  MicrocodeRevValid;
  UINT32   MicrocodeRev;        // MSR 0x8B[63:32] (IA32_BIOS_SIGN_ID)
  BOOLEAN  MsrPerfStatusValid;
  UINT64   MsrPerfStatus;       // MSR 0x198: bits 15:8 curr ratio, bits 47:32 core VID
  BOOLEAN  MsrOcMailboxValid;
  UINT64   MsrOcMailbox;        // MSR 0x150 passive readback only
  BOOLEAN  MsrTurboRatioLimit1Valid;
  UINT64   MsrTurboRatioLimit1; // MSR 0x1AE (9C..16C turbo limits)
  BOOLEAN  MsrTurboRatioLimit2Valid;
  UINT64   MsrTurboRatioLimit2; // MSR 0x1AF (17C..24C turbo limits)
  BOOLEAN  MsrTempTargetValid;
  UINT32   TjMaxC;              // MSR 0x1A2[23:16]
  BOOLEAN  CoreTempValid;
  UINT32   CoreTempC;           // TjMax - MSR 0x19C[22:16]
  BOOLEAN  PkgTempValid;
  UINT32   PkgTempC;            // TjMax - MSR 0x1B1[22:16]
  UINT32   RaplPowerUnitShift;  // MSR 0x606[3:0] (default 3 -> 1/8 W)
  UINT32   RaplPl1Watts;
  UINT32   RaplPl2Watts;
  BOOLEAN  RaplLocked;
  UINT32   CurCoreRatio;
  UINT32   MaxNonTurboRatio;
  UINT32   MaxTurbo1CRatio;
  UINT32   UncoreMinRatio;
  UINT32   UncoreMaxRatio;
  UINT32   CoreVidMv;           // Decoded from MSR 0x198[47:32] (~VID / 8.192 mV)

  // EC protocol availability & live/synthetic T5810 channels
  BOOLEAN  DellEcIoPresent;
  BOOLEAN  PwsEcPresent;
  BOOLEAN  AdvSysMgmtPresent;
  BOOLEAN  TelemetryIsMock;
  T5810_EC_TEMP_SENSOR  Temps[T5810_EC_TEMP_COUNT];
  T5810_EC_FAN_SENSOR   Fans[T5810_EC_FAN_COUNT];

  // Memory & SMBIOS Type 17
  UINTN            DimmCount;
  UINT32           TotalMemMiB;
  T5810_DIMM_INFO  Dimms[T5810_MAX_DIMM_SLOTS];

  // PCIe endpoints / ReBAR / SR-IOV
  UINTN               PciCount;
  T5810_PCI_DEV_INFO  PciDevs[T5810_MAX_PCI_DEVS];

  // Raw HII FormSets
  UINTN                   HiiCount;
  T5810_HII_FORMSET_INFO  HiiForms[T5810_MAX_HII_FORMS];
} T5810_GUI_TELEMETRY;

// ---------------------------------------------------------------------------
// Double-Buffered GOP Framebuffer
// ---------------------------------------------------------------------------
typedef struct {
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  EFI_GRAPHICS_OUTPUT_BLT_PIXEL  *BackBuf;
  UINT32                         Width;
  UINT32                         Height;
  UINT32                         ModeIndex;
  UINT32                         OrigModeIndex;
  BOOLEAN                        ModeChanged;
} T5810_FB;

typedef struct {
  INT32  X;
  INT32  Y;
  INT32  W;
  INT32  H;
} T5810_RECT;

// ---------------------------------------------------------------------------
// GopDraw.c
// ---------------------------------------------------------------------------
EFI_STATUS
FbInit (
  OUT T5810_FB  *Fb
  );

VOID
FbFree (
  IN OUT T5810_FB  *Fb
  );

VOID
FbPresent (
  IN CONST T5810_FB  *Fb
  );

VOID
FbClear (
  IN T5810_FB  *Fb,
  IN UINT32    Rgb
  );

VOID
FbFillRect (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN INT32     H,
  IN UINT32    Rgb
  );

VOID
FbDrawRect (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN INT32     H,
  IN UINT32    Rgb
  );

VOID
FbHLine (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     W,
  IN UINT32    Rgb
  );

VOID
FbVLine (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y,
  IN INT32     H,
  IN UINT32    Rgb
  );

VOID
FbDimOverlay (
  IN T5810_FB  *Fb
  );

VOID
FbDrawText (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN CONST CHAR8  *Text,
  IN UINT32       Rgb,
  IN INT32        MaxWidthPx,
  IN BOOLEAN      Bold
  );

INT32
FbDrawTextWrapped (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN INT32        MaxWidthPx,
  IN INT32        MaxLines,
  IN INT32        LineStepPx,
  IN CONST CHAR8  *Text,
  IN UINT32       Rgb
  );

INT32
FbDrawBadge (
  IN T5810_FB     *Fb,
  IN INT32        X,
  IN INT32        Y,
  IN CONST CHAR8  *Label,
  IN UINT32       BgRgb,
  IN UINT32       BdRgb,
  IN UINT32       TxRgb
  );

VOID
FbDrawCursor (
  IN T5810_FB  *Fb,
  IN INT32     X,
  IN INT32     Y
  );

BOOLEAN
RectContains (
  IN T5810_RECT  R,
  IN INT32       X,
  IN INT32       Y
  );

// ---------------------------------------------------------------------------
// Telemetry.c
// ---------------------------------------------------------------------------
VOID
TelemetryInitAndProbe (
  OUT T5810_HW_CAPS        *Caps,
  OUT T5810_GUI_TELEMETRY  *Tel
  );

VOID
TelemetryRefreshLive (
  IN     CONST T5810_HW_CAPS  *Caps,
  IN OUT T5810_GUI_TELEMETRY  *Tel
  );

VOID
TelemetryShutdown (
  VOID
  );

VOID
TelemetrySeedMockNvramIfNeeded (
  IN CONST T5810_HW_CAPS  *Caps
  );

VOID
TelemetryEnumerateHii (
  IN OUT T5810_GUI_TELEMETRY  *Tel
  );

#endif // T5810_GUI_INTERNAL_H_
