[Defines]
  DEFINE MOCK_PROFILE = 0
  PLATFORM_NAME                  = C612ConfigP2V2
  PLATFORM_GUID                  = 5810D202-C612-4A34-8B2E-202612190002
  PLATFORM_VERSION               = 2.1
  DSC_SPECIFICATION              = 0x0001001A
  OUTPUT_DIRECTORY               = Build/C612Config/$(C612_BOARD)
  SUPPORTED_ARCHITECTURES        = X64
  BUILD_TARGETS                  = RELEASE
  SKUID_IDENTIFIER               = DEFAULT

[LibraryClasses]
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
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  C612ConfigLib|ConfigLib/Lib/C612ConfigLib.inf

[Components]
  ConfigLib/Lib/C612ConfigLib.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DC612_OVMF_MOCK_BUILD=1 /DC612_TEST_PROFILE=$(MOCK_PROFILE)
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_TEST_PROFILE=0
!endif
  }

  ConfigLib/Test/C612ConfigTest.inf {
    <BuildOptions>
!if $(MOCK_PROFILE) != 0
      MSFT:*_*_*_CC_FLAGS = /DC612_OVMF_MOCK_BUILD=1 /DC612_TEST_PROFILE=$(MOCK_PROFILE)
!else
      MSFT:*_*_*_CC_FLAGS = /DC612_TEST_PROFILE=0
!endif
  }

[BuildOptions]
  MSFT:*_*_*_CC_FLAGS = /DC612_BOARD=$(C612_BOARD)
