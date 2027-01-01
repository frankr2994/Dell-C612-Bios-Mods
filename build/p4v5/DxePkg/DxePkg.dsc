[Defines]
  DEFINE TBU = 0
  DEFINE ACTIVE = 0
  DEFINE F2_HOOK                 = 0
  DEFINE MOCK_PROFILE            = 0
  PLATFORM_NAME                  = T5810DxeP4V5
  PLATFORM_GUID                  = 5810D4E0-C612-4A34-B401-202612190002
  PLATFORM_VERSION               = 4.2
  DSC_SPECIFICATION              = 0x0001001A
  OUTPUT_DIRECTORY               = Build/T5810DxeSetup35
  SUPPORTED_ARCHITECTURES        = X64
  BUILD_TARGETS                  = RELEASE
  SKUID_IDENTIFIER               = DEFAULT

[LibraryClasses]
  ReportStatusCodeLib|MdePkg/Library/BaseReportStatusCodeLibNull/BaseReportStatusCodeLibNull.inf
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  RegisterFilterLib|MdePkg/Library/RegisterFilterLibNull/RegisterFilterLibNull.inf
  StackCheckLib|MdePkg/Library/StackCheckLibNull/StackCheckLibNull.inf
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  UefiDriverEntryPoint|MdePkg/Library/UefiDriverEntryPoint/UefiDriverEntryPoint.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  T5810ConfigLib|ConfigLib/Lib/T5810ConfigLib.inf

[Components]
  ConfigLib/Lib/T5810ConfigLib.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_ALLOW_REAL_HW_APPLY=0 /DT5810_OVMF_MOCK_BUILD=1 /DT5810_TEST_PROFILE=$(MOCK_PROFILE) /DT5810_WITH_TBU=$(TBU)
!elseif $(ACTIVE) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=1 /DT5810_ALLOW_REAL_HW_APPLY=1 /DT5810_ALLOW_REAL_F2_HOOK=1 /DT5810_OVMF_MOCK_BUILD=0 /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!elseif $(F2_HOOK) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_ALLOW_REAL_HW_APPLY=0 /DT5810_ALLOW_REAL_F2_HOOK=1 /DT5810_OVMF_MOCK_BUILD=0 /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!endif
  }
  DxePkg/T5810ModInitDxe.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_ALLOW_REAL_HW_APPLY=0 /DT5810_OVMF_MOCK_BUILD=1 /DT5810_TEST_PROFILE=$(MOCK_PROFILE) /DT5810_WITH_TBU=$(TBU)
!elseif $(ACTIVE) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=1 /DT5810_ALLOW_REAL_HW_APPLY=1 /DT5810_ALLOW_REAL_F2_HOOK=1 /DT5810_OVMF_MOCK_BUILD=0 /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!elseif $(F2_HOOK) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_ALLOW_REAL_HW_APPLY=0 /DT5810_ALLOW_REAL_F2_HOOK=1 /DT5810_OVMF_MOCK_BUILD=0 /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DT5810_TEST_PROFILE=0 /DT5810_WITH_TBU=$(TBU)
!endif
  }
  NvmeUpstream/NvmExpressDxe.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) == 3
      MSFT:*_*_*_CC_FLAGS = /DT5810_NVME_TEST=1
!else
      MSFT:*_*_*_CC_FLAGS = /DT5810_NVME_TEST=0
!endif
  }
!if $(MOCK_PROFILE) == 3
  DxePkg/Harness/T5810DxeHarness.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_ALLOW_REAL_HW_APPLY=0 /DT5810_OVMF_MOCK_BUILD=1 /DT5810_TEST_PROFILE=$(MOCK_PROFILE) /DT5810_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DT5810_TEST_PROFILE=0
!endif
  }
  DxePkg/Harness/T5810StubGui.inf
!endif
