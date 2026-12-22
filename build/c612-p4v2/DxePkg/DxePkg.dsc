[Defines]
  DEFINE TBU = 0
  DEFINE ACTIVE = 0
  DEFINE F2_HOOK                 = 0
  DEFINE MOCK_PROFILE            = 0
  PLATFORM_NAME                  = C612DxeP4V5
  PLATFORM_GUID                  = 5810D4E0-C612-4A34-B401-202612190002
  PLATFORM_VERSION               = 4.2
  DSC_SPECIFICATION              = 0x0001001A
  OUTPUT_DIRECTORY               = Build/C612Dxe/$(C612_BOARD)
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
  C612ConfigLib|ConfigLib/Lib/C612ConfigLib.inf

[BuildOptions]
  MSFT:*_*_*_CC_FLAGS = /DC612_BOARD=$(C612_BOARD)

[Components]
  ConfigLib/Lib/C612ConfigLib.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DC612_OVMF_MOCK_BUILD=1 /DC612_TEST_PROFILE=$(MOCK_PROFILE) /DC612_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_TEST_PROFILE=0
!endif
  }
  DxePkg/C612ModInitDxe$(C612_BOARD).inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DC612_OVMF_MOCK_BUILD=1 /DC612_TEST_PROFILE=$(MOCK_PROFILE) /DC612_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_TEST_PROFILE=0
!endif
  }
  NvmeUpstream/$(C612_BOARD)/NvmExpressDxe.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) == 3
      MSFT:*_*_*_CC_FLAGS = /DC612_NVME_TEST=1
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_NVME_TEST=0
!endif
  }
!if $(MOCK_PROFILE) == 3
  DxePkg/Harness/C612DxeHarness.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DC612_OVMF_MOCK_BUILD=1 /DC612_TEST_PROFILE=$(MOCK_PROFILE) /DC612_WITH_TBU=$(TBU)
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_TEST_PROFILE=0
!endif
  }
  DxePkg/Harness/C612StubGui.inf
!endif
