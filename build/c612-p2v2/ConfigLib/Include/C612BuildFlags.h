/** @file
  Production safety defaults for C612ConfigLib.
  Real-hardware NVRAM writes remain DISABLED until live C612 hardware
  validation, backups, and recovery testing are complete.
**/

#ifndef C612_BUILD_FLAGS_H_
#define C612_BUILD_FLAGS_H_

#if (defined(C612_ALLOW_REAL_NVRAM_WRITE) && C612_ALLOW_REAL_NVRAM_WRITE) || \
    (defined(C612_ALLOW_REAL_HW_APPLY) && C612_ALLOW_REAL_HW_APPLY)
#error "Native writes and hardware apply are locked in this phase"
#endif
#define C612_ALLOW_REAL_NVRAM_WRITE  0
#define C612_ALLOW_REAL_HW_APPLY     0
#ifndef C612_OVMF_MOCK_BUILD
#define C612_OVMF_MOCK_BUILD         0
#endif
#ifndef C612_TEST_PROFILE
#define C612_TEST_PROFILE            0
#endif

#endif // C612_BUILD_FLAGS_H_
