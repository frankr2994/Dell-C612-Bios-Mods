[Defines]
 PLATFORM_NAME = T5810Probe
 PLATFORM_GUID = 04467abf-f406-4184-9305-aa1233782b16
 PLATFORM_VERSION = 3.0
 DSC_SPECIFICATION = 0x0001001B
 OUTPUT_DIRECTORY = Build/T5810Probe/$(V4_BOARD)/$(V4_TEST)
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
 T5810ProbePkg/Probe.inf

[BuildOptions]
  MSFT:*_*_*_CC_FLAGS = /DC612_BOARD=$(V4_BOARD) /DV4_BOARD=$(V4_BOARD) /DV4_TEST=$(V4_TEST)
