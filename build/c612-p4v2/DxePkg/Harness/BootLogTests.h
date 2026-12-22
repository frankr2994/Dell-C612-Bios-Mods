STATIC C612_HW_CAPS mNextCaps;
STATIC C612_BOOT_LOG mFlight, mMirror;

STATIC VOID ArmNextBoot (CONST CHAR8 *Scenario)
{
  C612_MOD_CONFIG Cfg;
  C612_BOOT_TARGET Target;

  mNextCaps.IsVirtualized = TRUE;
  mNextCaps.IsQemuTcgTestVm = TRUE;
  if (AsciiStrStr (Scenario, "-repeat") || AsciiStrStr (Scenario, "-stock") ||
      AsciiStrStr (Scenario, "-normal")) {
    Check (!EFI_ERROR (C612ReadNextBoot (&Target)) &&
           Target == (AsciiStrStr (Scenario, "-repeat") ? C612BootCustomGui :
                      AsciiStrStr (Scenario, "-stock") ? C612BootStockSetup : C612BootNormal),
           "next_boot_pflash_target", "Request carried across reset using the prior pflash");
    return;
  }
  SeedSetupStores (1);
  C612ModConfigInitDefaults (&Cfg);
  Cfg.F2HookEnabled = 0;
  Cfg.ActiveSettings.Pl1Watts = 175;
  Cfg.Watchdog.BootAttemptCount = AsciiStrStr (Scenario, "-safe") ? 2 : 0;
  WriteModConfigRaw (&Cfg);
  Check (!EFI_ERROR (C612WriteNextBoot (C612BootCustomGui, &mNextCaps)),
         "next_boot_arm", "Saved distinct next-boot variable");
}

STATIC VOID VerifyNextBoot (CONST CHAR8 *Scenario, CONST C612_DXE_STATUS *Dxe)
{
  BOOLEAN Safe = AsciiStrStr (Scenario, "-safe") != NULL;
  BOOLEAN Stock = AsciiStrStr (Scenario, "-stock") != NULL;
  BOOLEAN Normal = AsciiStrStr (Scenario, "-normal") != NULL;
  BOOLEAN Custom = !(Safe || Stock || Normal);
  C612_BOOT_TARGET Target;
  C612_MOD_CONFIG After;
  VOID *Marker = NULL;

  (VOID)EfiEventGroupSignal (&gEfiEndOfDxeEventGroupGuid);
  ResetKeyQueue ();
  mMockPostMgr.MainSetupLoop ();
  Check (!EFI_ERROR (C612ReadNextBoot (&Target)) && Target == C612BootNormal,
         "next_boot_consumed", "Request is normal after AMI handoff");
  Check (Dxe->F2InterceptCount == 0, "next_boot_no_input", "No physical F2 consumed");
  Check (Dxe->CustomGuiLaunchCount == (UINT32)Custom && mStubAmiTseEntered == Stock,
         "next_boot_route", "Custom stub, stock AMITSE or normal boot");
  Check (Dxe->SafeModeActive == Safe && (!Safe || Dxe->SafeModeBypassed),
         "next_boot_safe_override", "Safe Mode overrides pending custom entry");
  if (Custom) {
    Check (!EFI_ERROR (gBS->LocateProtocol (&mStubGuiRanGuid, NULL, &Marker)) &&
           (UINTN)Marker == 0x54475549U,
           "next_boot_clear_before_child", "Child observed a Normal target during StartImage");
    Check (!EFI_ERROR (C612ModConfigLoad (&After, NULL)) && After.Watchdog.BootAttemptCount == 0 &&
           !After.Watchdog.SafeModeActive && After.ActiveSettings.Pl1Watts == 175 &&
           !After.Edk2NvmeEnable && !After.F2HookEnabled,
           "next_boot_watchdog_healthy", "Clean Setup clears attempt count and preserves user config");
  }
  Check (!EFI_ERROR (C612ReadBootLog (&mFlight)) &&
         (Normal || (AsciiStrStr (mFlight.Text, "MainSetupLoop handoff") &&
                     AsciiStrStr (mFlight.Text, "consumed=1"))) &&
         (!Safe || AsciiStrStr (mFlight.Text, "custom bypass: Safe Mode")) &&
         (!Stock || AsciiStrStr (mFlight.Text, "stock plain F2 delivered")),
         "next_boot_flight_log", "Handoff and routing observed in the log");
  if (AsciiStrStr (Scenario, "-first") || AsciiStrStr (Scenario, "-repeat")) {
    Target = AsciiStrStr (Scenario, "-first") ? C612BootCustomGui : C612BootStockSetup;
    Check (!EFI_ERROR (C612WriteNextBoot (Target, &mNextCaps)),
           "next_boot_rearm", "Second setup reboot uses only C612NextBoot");
  }
}

STATIC VOID VerifyFlightLog (CONST CHAR8 *Scenario)
{
  UINT32 Attributes = 0;
  UINTN Size = sizeof (mMirror);
  EFI_STATUS Status = C612ReadBootLog (&mFlight);
  BOOLEAN Real = AsciiStrCmp (Scenario, "real") == 0;
  BOOLEAN Two = AsciiStrnCmp (Scenario, "dual-", 5) == 0 || AsciiStrnCmp (Scenario, "next2-", 6) == 0;

  Check (!EFI_ERROR (Status) && mFlight.Sockets == (Two ? 2 : 1) &&
         !mFlight.Truncated && mFlight.Length && (mFlight.Milestones & C612_LOG_ENTRY),
         "flight_header", "Live protocol with board, topology and milestones");
  Check (!EFI_ERROR (Status) && AsciiStrStr (mFlight.Text, "Protocols PciBusBinding=") &&
         AsciiStrStr (mFlight.Text, "MSR 13A") && AsciiStrStr (mFlight.Text, "NVMe policy verdict=") &&
         AsciiStrStr (mFlight.Text, "ReBAR Above4G=") && AsciiStrStr (mFlight.Text, "S3 protocol=") &&
         (!Two || AsciiStrStr (mFlight.Text, "PACKAGE 1")),
         "flight_milestones", "Entry, guarded MSR, ReBAR, S3 and NVMe policy records");
  if (!AsciiStrCmp (Scenario, "dual-healthy")) {
    Check (AsciiStrStr (mFlight.Text, "MEM_WRITE=4 PCI_CONFIG_WRITE=2 IA32=0") &&
           AsciiStrStr (mFlight.Text, "IA32_2S_suppressed=1"),
           "flight_dual_replay", "Log records both PCU mirrors and suppressed IA32");
  }
  if (!AsciiStrnCmp (Scenario, "next", 4)) {
    Check ((mFlight.Milestones & C612_LOG_END_DXE) && AsciiStrStr (mFlight.Text, "EndOfDxe event signaled"),
           "flight_end_dxe", "EndOfDxe checkpoint observed");
  }
  Status = gRT->GetVariable (C612_BOOT_LOG_VAR_NAME, &gC612BootLogGuid, &Attributes, &Size, &mMirror);
  Check (Real ? Status == EFI_NOT_FOUND :
         (!EFI_ERROR (Status) && Size == sizeof (mMirror) && Attributes == C612_LOG_ATTRIBUTES &&
          CompareMem (&mFlight, &mMirror, sizeof (mFlight)) == 0),
         "flight_mirror", "Volatile mirror in write-enabled guests, live-only in real build");
}
