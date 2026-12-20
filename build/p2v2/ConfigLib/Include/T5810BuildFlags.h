/** @file
  Production safety defaults for T5810ConfigLib.
  Real-hardware NVRAM writes remain DISABLED until live T5810 hardware
  validation, backups, and recovery testing are complete.
**/

#ifndef T5810_BUILD_FLAGS_H_
#define T5810_BUILD_FLAGS_H_

#define T5810_ALLOW_REAL_NVRAM_WRITE  0
#define T5810_OVMF_MOCK_BUILD         0
#define T5810_TEST_PROFILE            0

#endif // T5810_BUILD_FLAGS_H_
