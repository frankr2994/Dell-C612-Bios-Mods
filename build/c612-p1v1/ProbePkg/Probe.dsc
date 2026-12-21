[Defines]
 PLATFORM_NAME = C612Probe
 PLATFORM_GUID = 4c9b2e10-8a7d-4e52-b614-9f31d20e7a12
 PLATFORM_VERSION = 2.0
 DSC_SPECIFICATION = 0x0001001B
 OUTPUT_DIRECTORY = Build/C612Probe/$(C612_BOARD)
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
 C612ConfigLib|ConfigLib/Lib/C612ConfigLib.inf

[Components]
 ProbePkg/Probe.inf

[BuildOptions]
  MSFT:*_*_*_CC_FLAGS = /DC612_BOARD=$(C612_BOARD)
