[Defines]
  DEFINE ACTIVE = 0
  DEFINE MOCK_PROFILE            = 0
  PLATFORM_NAME                  = T5810GuiP3V3
  PLATFORM_GUID                  = 5810D302-C612-4A34-8B2E-202612190002
  PLATFORM_VERSION               = 3.3
  DSC_SPECIFICATION              = 0x0001001A
  OUTPUT_DIRECTORY               = Build/T5810GuiP3V3_$(MOCK_PROFILE)_$(ACTIVE)
  SUPPORTED_ARCHITECTURES        = X64
  BUILD_TARGETS                  = RELEASE
  SKUID_IDENTIFIER               = DEFAULT

[LibraryClasses]
  BaseLib|MdePkg/Library/BaseLib/BaseLib.inf
  BaseMemoryLib|MdePkg/Library/BaseMemoryLib/BaseMemoryLib.inf
  DebugLib|MdePkg/Library/BaseDebugLibNull/BaseDebugLibNull.inf
  DevicePathLib|MdePkg/Library/UefiDevicePathLib/UefiDevicePathLib.inf
  IoLib|MdePkg/Library/BaseIoLibIntrinsic/BaseIoLibIntrinsic.inf
  MemoryAllocationLib|MdePkg/Library/UefiMemoryAllocationLib/UefiMemoryAllocationLib.inf
  PcdLib|MdePkg/Library/BasePcdLibNull/BasePcdLibNull.inf
  PrintLib|MdePkg/Library/BasePrintLib/BasePrintLib.inf
  RegisterFilterLib|MdePkg/Library/RegisterFilterLibNull/RegisterFilterLibNull.inf
  StackCheckLib|MdePkg/Library/StackCheckLibNull/StackCheckLibNull.inf
  UefiApplicationEntryPoint|MdePkg/Library/UefiApplicationEntryPoint/UefiApplicationEntryPoint.inf
  UefiBootServicesTableLib|MdePkg/Library/UefiBootServicesTableLib/UefiBootServicesTableLib.inf
  UefiLib|MdePkg/Library/UefiLib/UefiLib.inf
  UefiRuntimeServicesTableLib|MdePkg/Library/UefiRuntimeServicesTableLib/UefiRuntimeServicesTableLib.inf
  T5810ConfigLib|ConfigLib/Lib/T5810ConfigLib.inf

[BuildOptions]
  # Production real build (MOCK_PROFILE == 0) inherits build/p2v1/ConfigLib/Include/T5810BuildFlags.h verbatim:
  #   T5810_ALLOW_REAL_NVRAM_WRITE == 0, T5810_OVMF_MOCK_BUILD == 0, T5810_TEST_PROFILE == 0
  # OVMF mock builds (MOCK_PROFILE == 1..3) override the guard macro cleanly without modifying build/p2v1/.
!if $(ACTIVE) == 1
  MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=1 /DT5810_OVMF_MOCK_BUILD=0 /DT5810_TEST_PROFILE=$(MOCK_PROFILE)
!elseif $(MOCK_PROFILE) != 0
  MSFT:*_*_*_CC_FLAGS = /DT5810_BUILD_FLAGS_H_ /DT5810_ALLOW_REAL_NVRAM_WRITE=0 /DT5810_OVMF_MOCK_BUILD=1 /DT5810_TEST_PROFILE=$(MOCK_PROFILE)
!endif

[Components]
  ConfigLib/Lib/T5810ConfigLib.inf
  GuiPkg/T5810Gui.inf
