/** @file
  Versioned, CRC32-checked C612ModConfig NVRAM structure, OC profiles,
  hard voltage safety clamps, and 2-consecutive-failure Safe Mode watchdog.
**/

#ifndef C612_MOD_CONFIG_H_
#define C612_MOD_CONFIG_H_

#include <Uefi.h>
#include <C612BoardProfile.h>
#define C612_MOD_CONFIG_VERSION       0x0202U      // Phase 2 v2
#define C612_OC_PROFILE_COUNT         3U
#define C612_OC_PROFILE_NAME_LEN      24U
#define C612_WATCHDOG_FAIL_THRESHOLD  2U           // 2 consecutive failed boots -> Safe Mode on 3rd boot

// Hard safety clamps (cannot be bypassed by profiles or callers).
#define C612_MIN_FIVR_OFFSET_MV       (-150)
#define C612_MAX_FIVR_OFFSET_MV       (150)
#define C612_MAX_CORE_OVERRIDE_MV     1350U
#define C612_MAX_CLR_OVERRIDE_MV      1300U
#define C612_MAX_SVID_OVERRIDE_MV     1950U
#define C612_MIN_VCCIN_VID            358U         // ~1.79V (VRD12.5 5mV/step)
#define C612_MAX_VCCIN_VID            400U         // ~2.00V
#define C612_MAX_DDR_VOLTAGE_10MV     135U         // 1.35V
#define C612_MAX_PL1_WATTS            250U
#define C612_MAX_PL2_WATTS            300U
#define C612_MAX_CURRENT_RAW_XEON     0x07F8U      // 255.0A in 1/8A (blocks HEDT 0x0800 unlimited)

typedef enum {
  C612_FALLBACK_KEY_SHIFT_F2 = 0,
  C612_FALLBACK_KEY_F10      = 1,
  C612_FALLBACK_KEY_F8       = 2
} C612_FALLBACK_KEY;

typedef enum {
  C612_FAIL_NONE                  = 0,
  C612_FAIL_BOOT_TIMEOUT_OR_HANG  = 1,
  C612_FAIL_POLICY_REJECT         = 2,
  C612_FAIL_USER_FORCED           = 3,
  C612_FAIL_CRC_RECOVERY          = 4
} C612_WATCHDOG_REASON;

#pragma pack(1)

typedef struct {
  CHAR8   Name[C612_OC_PROFILE_NAME_LEN];
  UINT8   Valid;
  UINT8   ReBarEnabled;            // 0=Off, 1=On (requires Setup +0x2A = 1 + pre-PciBus DXE driver)
  UINT8   ReBarTargetSizeCode;     // 0=Auto/Max, else PCIe ReBAR size exponent code (1..15)
  UINT8   TbuV3Enabled;            // 1=Enable Haswell-EP v3 conditional TBU mode
  INT16   CoreOffsetMv;            // Signed mV, hard clamped [-150, +150]
  INT16   ClrOffsetMv;             // Signed mV, hard clamped [-150, +150]
  INT16   UncoreOffsetMv;          // Signed mV, hard clamped [-150, +150]
  INT16   VccuOffsetMv;            // Signed mV, hard clamped [-150, +150]
  UINT16  CoreVoltOverrideMv;      // 0=Adaptive, else <= 1350 mV
  UINT16  ClrVoltOverrideMv;       // 0=Adaptive, else <= 1300 mV
  UINT16  Pl1Watts;                // 0=Stock, else <= 250 W
  UINT16  Pl2Watts;                // 0=Stock, else <= 300 W
  UINT16  CurrentLimitRaw;         // 0=Stock, else 1/8 A step (<= 0x07F8 on Xeon)
  UINT8   CoreMaxOcRatio;          // 0=Auto, else <= 50
  UINT8   ClrMaxOcRatio;           // 0=Auto, else <= 42
  UINT8   ClrMinRatio;             // 0=Auto, else 12..30
  UINT8   Reserved[3];
} C612_OC_PROFILE;

typedef struct {
  UINT8   BootAttemptCount;        // Incremented before OC/hook apply; cleared on ReadyToBoot / Setup
  UINT8   SafeModeActive;          // 1 = bypass OC writes & custom F2 hook (triggered after 2 failures)
  UINT8   LastAttemptedProfile;    // 0..2 or 0xFF (active custom)
  UINT8   LastFailureReason;       // C612_WATCHDOG_REASON
  UINT32  TotalBoots;
  UINT32  TotalSafeModeTriggers;
} C612_OC_BOOT_WATCHDOG;

typedef struct {
  UINT32                  Magic;
  UINT16                  Version;
  UINT16                  StructSize;
  UINT32                  Crc32;
  UINT8                   ActiveProfileIndex;   // 0..2 or 0xFF (custom)
  UINT8                   F2HookEnabled;        // 1=custom GUI on F2, 0=stock Setup
  UINT8                   FallbackSetupKey;     // C612_FALLBACK_KEY
  UINT8                   Edk2NvmeEnable;  // UEFI only, opt in separately from OC profiles
  UINT8                   Reserved[4];
  C612_OC_PROFILE        ActiveSettings;
  C612_OC_PROFILE        Profiles[C612_OC_PROFILE_COUNT];
  C612_OC_BOOT_WATCHDOG  Watchdog;
} C612_MOD_CONFIG;

#pragma pack()

#endif // C612_MOD_CONFIG_H_
