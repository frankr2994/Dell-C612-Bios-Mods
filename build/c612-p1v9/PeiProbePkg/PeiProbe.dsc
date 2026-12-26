[Defines]
 PLATFORM_NAME = V4PeiProbe
 PLATFORM_GUID = 4f8a21d0-7b39-4e65-a012-9c3f841d6e52
 PLATFORM_VERSION = 1.0
 DSC_SPECIFICATION = 0x0001001B
 OUTPUT_DIRECTORY = Build/V4PeiProbe/$(FIXTURE)
 SUPPORTED_ARCHITECTURES = IA32
 BUILD_TARGETS = RELEASE
 SKUID_IDENTIFIER = DEFAULT

!include MdePkg/MdeLibs.dsc.inc
[LibraryClasses]
 BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
 BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
 DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
 IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
 PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
 PeimEntryPoint|MdePkg/Library/PeimEntryPoint/PeimEntryPoint.inf
 RegisterFilterLib|MdePkg/Library/RegisterFilterLibNull/RegisterFilterLibNull.inf
 StackCheckLib|MdePkg/Library/StackCheckLibNull/StackCheckLibNull.inf

[Components]
 PeiProbePkg/PeiProbe.inf

[BuildOptions]
  MSFT:*_*_IA32_CC_FLAGS = /DFIXTURE=$(FIXTURE)
  MSFT:*_*_IA32_NASM_FLAGS = -DTEST_FIXTURE=$(FIXTURE)
