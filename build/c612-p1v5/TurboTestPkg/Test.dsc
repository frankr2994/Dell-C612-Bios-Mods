[Defines]
 PLATFORM_NAME = V4TurboTest
 PLATFORM_GUID = 2687ed27-d857-49b6-9138-718facbb0748
 PLATFORM_VERSION = 1.0
 DSC_SPECIFICATION = 0x0001001B
 OUTPUT_DIRECTORY = Build/V4TurboTest/$(FIXTURE)
 SUPPORTED_ARCHITECTURES = X64
 BUILD_TARGETS = RELEASE
 SKUID_IDENTIFIER = DEFAULT

!include MdePkg/MdeLibs.dsc.inc
[LibraryClasses]
 BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
 BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
 DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
 IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
 PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
 PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
 UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
 UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
 UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
 UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
 DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
 MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
 RegisterFilterLib|MdePkg/Library/RegisterFilterLibNull/RegisterFilterLibNull.inf
 StackCheckLib|MdePkg/Library/StackCheckLibNull/StackCheckLibNull.inf

[Components]
 TurboTestPkg/Test.inf

[BuildOptions]
  MSFT:*_*_*_CC_FLAGS = /DFIXTURE=$(FIXTURE)
  MSFT:*_*_*_NASM_FLAGS = -DTEST_FIXTURE=$(FIXTURE)

