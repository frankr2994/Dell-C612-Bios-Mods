/** @file
  Hardware capability snapshot shared across T5810Probe, T5810ConfigLib,
  Phase 3 GUI, and Phase 4 T5810ModInitDxe.
**/

#ifndef T5810_HW_CAPS_H_
#define T5810_HW_CAPS_H_

#include <Uefi.h>

#define T5810_CPUID_HASWELL_EP_V3   0x000306F2U
#define T5810_CPUID_BROADWELL_EP_V4 0x000406F1U

typedef enum {
  T5810_CPU_UNKNOWN = 0,
  T5810_CPU_LOCKED_V4,
  T5810_CPU_LOCKED_V3,
  T5810_CPU_UNLOCKED_V3,
  T5810_CPU_UNLOCKED_V4
} T5810_CPU_ARCHETYPE;

typedef struct {
  // Platform / environment identity
  BOOLEAN  IsNativeDellT5810A34;
  BOOLEAN  IsVirtualized;
  BOOLEAN  IsQemuTcgTestVm;
  BOOLEAN  LiveHardwareValidated;    // FALSE until physical T5810 capture & backup exist
  BOOLEAN  PreDxeRecoveryVerified;   // FALSE until CMOS/NVRAM recovery or PEI guard is verified

  // CPU identity & architectural MSRs (matching build/p1v2 T5810Probe.efi)
  UINT32   CpuSignature;
  UINT8    PackageCores;
  BOOLEAN  IsXeonSku;                // TRUE for Xeon E5-16xx/26xx (gates CB2 0x0800 HEDT unlimited)
  BOOLEAN  MsrFlexRatioValid;
  UINT64   MsrFlexRatio;             // MSR 0x194: bit 20 = OC_LOCK, bits 19:17 = OC_BINS
  BOOLEAN  MsrPlatformInfoValid;
  UINT64   MsrPlatformInfo;          // MSR 0xCE
  BOOLEAN  MsrTurboRatioLimitValid;
  UINT64   MsrTurboRatioLimit;       // MSR 0x1AD
  BOOLEAN  MsrPkgPowerLimitValid;
  UINT64   MsrPkgPowerLimit;         // MSR 0x610
  BOOLEAN  MsrUncoreRatioLimitValid;
  UINT64   MsrUncoreRatioLimit;      // MSR 0x620

  // Uncore / IMC / SPD capabilities
  UINT32   CapId[5];                 // PCU Bus:30.3 CAPID0..CAPID4 (0x84..0x94)
  UINT32   ImcMcmtr;                 // IMC MCMTR (0x7C), bit 2 = ECC_EN
  BOOLEAN  EccCapable;               // CAPID + SPD ECC extension
  BOOLEAN  EccActive;                // Live IMC MCMTR bit 2
  BOOLEAN  Xmp20Detected;            // DDR4 SPD Page 1 header 0x0C 0x4A

  // PCIe / 64-bit MMIO / ReBAR capabilities
  BOOLEAN  ReBarDeviceDetected;      // PCIe ExtCap 0x0015 detected on any endpoint
  UINT32   ReBarCapBits;             // Supported BAR size bitmask (ExtCap +0x04)
  BOOLEAN  Mem64ApertureActive;      // Live 64-bit MMIO aperture observed in root bridge/ACPI
} T5810_HW_CAPS;

#endif // T5810_HW_CAPS_H_
