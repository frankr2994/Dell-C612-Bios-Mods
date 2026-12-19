[Defines]
 PLATFORM_NAME = T5810Offline
 PLATFORM_GUID = 7b81a6c0-1fea-4c7e-a173-2ee5f4f2eb08
 PLATFORM_VERSION = 1.0
 DSC_SPECIFICATION = 0x0001001B
 OUTPUT_DIRECTORY = Build/T5810Offline
 SUPPORTED_ARCHITECTURES = X64
 BUILD_TARGETS = RELEASE
 SKUID_IDENTIFIER = DEFAULT

!include MdePkg/MdeLibs.dsc.inc
[LibraryClasses]
 BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
 BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
 DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
 PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
 PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
 UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
 UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
 UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
 UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
 DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
 MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf

[Components]
 ProbePkg/Probe.inf

[BuildOptions]
!ifdef PROFILE
  MSFT:*_*_*_CC_FLAGS = /DPROFILE=$(PROFILE)
!endif
