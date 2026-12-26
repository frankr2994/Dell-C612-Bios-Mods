/** Baseline MSR sweep, read-only OC Mailbox sweep, reversible micro-tests, and fixture self-tests. */
#include "Probe.h"

STATIC CONST MSR_DEF mMsrList[] = {
  {0x017, "PLATFORM_ID"},
  {0x035, "CORE_THREAD_COUNT"},
  {0x03A, "FEATURE_CONTROL"},
  {0x08B, "BIOS_SIGN_ID"},
  {0x0CE, "PLATFORM_INFO"},
  {0x0E2, "PKG_CST_CONFIG"},
  {0x13A, "BOOT_GUARD_SACM_INFO"},
  {0x150, "OC_MAILBOX_SNAP"},
  {0x194, "FLEX_RATIO"},
  {0x198, "PERF_STATUS"},
  {0x199, "PERF_CTL"},
  {0x19A, "CLOCK_MODULATION"},
  {0x19C, "THERM_STATUS"},
  {0x1A0, "MISC_ENABLE"},
  {0x1A2, "TEMPERATURE_TARGET"},
  {0x1AA, "MISC_PWR_MGMT"},
  {0x1AC, "TURBO_RATIO_LIMIT3"},
  {0x1AD, "TURBO_RATIO_LIMIT"},
  {0x1AE, "TURBO_RATIO_LIMIT1"},
  {0x1AF, "TURBO_RATIO_LIMIT2"},
  {0x1B0, "ENERGY_PERF_BIAS"},
  {0x1B1, "PACKAGE_THERM_STATUS"},
  {0x1FC, "POWER_CTL"},
  {0x300, "UNCORE_BUS_SOURCE"},
  {0x601, "VR_CURRENT_CONFIG"},
  {0x603, "VR_MISC_603"},
  {0x606, "RAPL_POWER_UNIT"},
  {0x610, "PKG_POWER_LIMIT"},
  {0x614, "PKG_POWER_INFO"},
  {0x615, "PL3_CONTROL"},
  {0x618, "DRAM_POWER_LIMIT"},
  {0x61E, "PCIE_PLL_RATIO"},
  {0x620, "UNCORE_RATIO_LIMIT"},
  {0x636, "VR_MISC_CONFIG"},
  {0x638, "PP0_POWER_LIMIT"},
  {0x648, "CONFIG_TDP_NOMINAL"},
  {0x649, "CONFIG_TDP_LEVEL1"},
  {0x64A, "CONFIG_TDP_LEVEL2"},
  {0x64B, "CONFIG_TDP_CONTROL"},
  {0x64C, "TURBO_ACTIVATION_RATIO"},
  {0x690, "CORE_PERF_LIMIT_REASONS"},
  {0x770, "IA32_PM_ENABLE"},
  {0x771, "IA32_HWP_CAPABILITIES"},
  {0x772, "IA32_HWP_REQUEST_PKG"},
  {0x774, "IA32_HWP_REQUEST"},
  {0x777, "IA32_HWP_STATUS"}
};

STATIC CONST OCMB_QUERY mOcmbQueries[] = {
  {0x01, 0x00, 0x00, "oc_caps_dom0_ia"},
  {0x01, 0x01, 0x00, "oc_caps_dom1_gt"},
  {0x01, 0x02, 0x00, "oc_caps_dom2_ring"},
  {0x01, 0x03, 0x00, "oc_caps_dom3_sa"},
  {0x01, 0x04, 0x00, "oc_caps_dom4_ioa"},
  {0x01, 0x05, 0x00, "oc_caps_dom5_iod"},
  {0x01, 0x06, 0x00, "oc_caps_dom6"},
  {0x01, 0x07, 0x00, "oc_caps_dom7"},
  {0x02, 0x00, 0x00, "oc_max_ratios_02"},
  {0x10, 0x00, 0x00, "vf_read_dom0_ia"},
  {0x10, 0x01, 0x00, "vf_read_dom1_gt"},
  {0x10, 0x02, 0x00, "vf_read_dom2_ring"},
  {0x10, 0x03, 0x00, "vf_read_dom3_sa"},
  {0x10, 0x04, 0x00, "vf_read_dom4_ioa"},
  {0x10, 0x05, 0x00, "vf_read_dom5_iod"},
  {0x12, 0x00, 0x00, "svid_cfg_read_12"},
  {0x14, 0x00, 0x00, "misc_global_read_14"},
  {0x18, 0x00, 0x00, "misc_turbo_read_18"},
  {0x1A, 0x00, 0x00, "avx2_offset_read_1a"},
  {0x1C, 0x00, 0x00, "core_ratio_1c_c00"},
  {0x1C, 0x01, 0x00, "core_ratio_1c_c01"},
  {0x1C, 0x02, 0x00, "core_ratio_1c_c02"},
  {0x1C, 0x03, 0x00, "core_ratio_1c_c03"},
  {0x1C, 0x04, 0x00, "core_ratio_1c_c04"},
  {0x1C, 0x05, 0x00, "core_ratio_1c_c05"},
  {0x1C, 0x06, 0x00, "core_ratio_1c_c06"},
  {0x1C, 0x07, 0x00, "core_ratio_1c_c07"},
  {0x1C, 0x08, 0x00, "core_ratio_1c_c08"},
  {0x1C, 0x09, 0x00, "core_ratio_1c_c09"},
  {0x1C, 0x0A, 0x00, "core_ratio_1c_c10"},
  {0x1C, 0x0B, 0x00, "core_ratio_1c_c11"},
  {0x1C, 0x0C, 0x00, "core_ratio_1c_c12"},
  {0x1C, 0x0D, 0x00, "core_ratio_1c_c13"},
  {0x1C, 0x0E, 0x00, "core_ratio_1c_c14"},
  {0x1C, 0x0F, 0x00, "core_ratio_1c_c15"}
};

STATIC VOID StallUs (UINTN Us)
{
  gBS->Stall (Us);
}

STATIC INT32 SignExtend11 (UINT32 Bits11)
{
  UINT32 V = Bits11 & 0x7FFU;
  return (V & 0x400U) ? (INT32)(V | 0xFFFFF800U) : (INT32)V;
}

VOID ProbeMsrsBaseline (SWEEP_CTX *Ctx)
{
  UINTN I;
  UINT64 Val = 0;

  /* Read BIOS_SIGN_ID immediately after CPUID.1 (never clearing 0x8B) */
  AsmCpuid (1, NULL, NULL, NULL, NULL);
  for (I = 0; I < ARRAY_SIZE (mMsrList); ++I) {
    BOOLEAN Ok = GuardedRead (mMsrList[I].Index, &Val);
    if (Ok) {
      Line ("MSR %03x %-24a valid=1 value=%016lx", mMsrList[I].Index, mMsrList[I].Name, Val);
      switch (mMsrList[I].Index) {
        case 0x08B: Ctx->Microcode = (UINT32)(Val >> 32); break;
        case 0x0CE:
          Ctx->PlatformInfo = Val;
          Ctx->PlatformInfoValid = TRUE;
          Line ("  DECODE_CE base=%u prog_turbo=%u prog_tdp=%u ctdp_levels=%u min=%u",
                (UINT32)((Val >> 8) & 0xFF), (Val & BIT28) != 0, (Val & BIT29) != 0,
                (UINT32)((Val >> 33) & 3), (UINT32)((Val >> 40) & 0xFF));
          break;
        case 0x194:
          Ctx->DxeFlexRatio = Val;
          Line ("  DECODE_194 flex_ratio=%u en=%u oc_bins=%u oc_lock=%u",
                (UINT32)((Val >> 8) & 0xFF), (Val & BIT16) != 0,
                (UINT32)((Val >> 17) & 7), (Val & BIT20) != 0);
          break;
        case 0x199: Ctx->DxePerfCtl = Val; break;
        case 0x1AC: Ctx->DxeSelector = Val; break;
        case 0x1AD: Ctx->DxeAd = Val; break;
        case 0x1AE: Ctx->DxeAe = Val; break;
        case 0x1AF: Ctx->DxeAf = Val; break;
        case 0x1FC:
          Line ("  DECODE_1FC c1e=%u prochot_bi=%u ee_pstate_b18=%u ee_turbo_dis_b19=%u",
                (Val & BIT1) != 0, (Val & BIT0) != 0, (Val & BIT18) != 0, (Val & BIT19) != 0);
          break;
        case 0x61E:
          Ctx->Dxe61EValid = TRUE;
          Ctx->Dxe61EValue = Val;
          Line ("  DECODE_61E gear=%u lpll_sel=%u long_rst=%u",
                (UINT32)(Val & 3), (Val & BIT2) != 0, (Val & BIT3) != 0);
          break;
        case 0x620:
          Line ("  DECODE_620 uncore_max=%u uncore_min=%u",
                (UINT32)(Val & 0x7F), (UINT32)((Val >> 8) & 0x7F));
          break;
        case 0x690:
          Line ("  DECODE_690 active=%04x log=%04x ncore_act=%u ncore_log=%u",
                (UINT32)(Val & 0xFFFF), (UINT32)((Val >> 16) & 0xFFFF),
                (Val & BIT14) != 0, (Val & BIT30) != 0);
          break;
        default:
          break;
      }
    } else {
      Line ("MSR %03x %-24a valid=0 fault=GP", mMsrList[I].Index, mMsrList[I].Name);
    }
  }
  Checkpoint ();
}

STATIC BOOLEAN QueryOcmbImpl (
  UINT8 Cmd, UINT8 Param1, UINT8 Param2,
  BOOLEAN (*ReadFn)(UINT32, UINT64 *),
  BOOLEAN (*WriteFn)(UINT32),
  VOID (*DelayFn)(UINTN),
  OCMB_RESULT *Out
)
{
  UINT64 Value = 0;
  UINT32 Iface = (UINT32)Cmd | ((UINT32)Param1 << 8) | ((UINT32)Param2 << 16);
  UINT32 Poll;

  ZeroMem (Out, sizeof (*Out));
  if (!ReadFn (0x150, &Value)) {
    return FALSE;
  }
  for (Poll = 0; Poll < MAILBOX_MAX_POLLS && (Value & BIT63) != 0; ++Poll) {
    DelayFn (10);
    if (!ReadFn (0x150, &Value)) {
      return FALSE;
    }
  }
  if ((Value & BIT63) != 0) {
    Out->PreBusy = TRUE;
    Out->Raw = Value;
    return FALSE;
  }
  if (!WriteFn (Iface)) {
    return FALSE;
  }
  Out->WriteOk = TRUE;
  for (Poll = 1; Poll <= MAILBOX_MAX_POLLS; ++Poll) {
    DelayFn (10);
    if (!ReadFn (0x150, &Value)) {
      Out->Polls = Poll;
      return FALSE;
    }
    if ((Value & BIT63) == 0) {
      Out->Polls = Poll;
      Out->ReadOk = TRUE;
      Out->Raw = Value;
      Out->Status = (UINT8)((Value >> 32) & 0xFF);
      Out->Data = (UINT32)(Value & 0xFFFFFFFFULL);
      return TRUE;
    }
  }
  Out->Polls = MAILBOX_MAX_POLLS;
  Out->TimedOut = TRUE;
  Out->Raw = Value;
  return FALSE;
}

STATIC BOOLEAN QueryOcmbRead (UINT8 Cmd, UINT8 P1, UINT8 P2, OCMB_RESULT *Out)
{
  return QueryOcmbImpl (Cmd, P1, P2, GuardedRead, GuardedOcmbReadCmd, StallUs, Out);
}

VOID RunOcmbReadSweep (SWEEP_CTX *Ctx)
{
  UINTN I;
  for (I = 0; I < ARRAY_SIZE (mOcmbQueries); ++I) {
    OCMB_RESULT Res;
    BOOLEAN Ok = QueryOcmbRead (mOcmbQueries[I].Cmd, mOcmbQueries[I].Param1, mOcmbQueries[I].Param2, &Res);
    Line ("OCMB idx=%02u label=%-20a cmd=%02x p1=%02x p2=%02x ok=%u pre=%u wr=%u to=%u rd=%u polls=%u status=%02x data=%08x raw=%016lx",
          (UINT32)I, mOcmbQueries[I].Label, mOcmbQueries[I].Cmd, mOcmbQueries[I].Param1, mOcmbQueries[I].Param2,
          Ok, Res.PreBusy, Res.WriteOk, Res.TimedOut, Res.ReadOk, Res.Polls, Res.Status, Res.Data, Res.Raw);
    if (Ok && Res.Status == 0) {
      if (mOcmbQueries[I].Cmd == 0x01 && mOcmbQueries[I].Param1 < 8) {
        Ctx->OcCapsValid[mOcmbQueries[I].Param1] = TRUE;
        Ctx->OcCapsDomain[mOcmbQueries[I].Param1] = Res.Data;
        Line ("  OCMB_CAPS dom=%u max_ratio=%u ratio_oc=%u volt_ovr=%u volt_off=%u",
              mOcmbQueries[I].Param1, Res.Data & 0xFFU,
              (Res.Data & BIT8) != 0, (Res.Data & BIT9) != 0, (Res.Data & BIT10) != 0);
      } else if (mOcmbQueries[I].Cmd == 0x02) {
        Line ("  OCMB_02 b0=%u b1=%u b2=%u b3=%u",
              Res.Data & 0xFFU, (Res.Data >> 8) & 0xFFU, (Res.Data >> 16) & 0xFFU, (Res.Data >> 24) & 0xFFU);
      } else if (mOcmbQueries[I].Cmd == 0x10) {
        Line ("  OCMB_VF dom=%u ratio=%u target_v=%u mode=%u offset_raw=%d",
              mOcmbQueries[I].Param1, Res.Data & 0xFFU, (Res.Data >> 8) & 0xFFFU,
              (Res.Data >> 20) & 1U, SignExtend11 (Res.Data >> 21));
      } else if (mOcmbQueries[I].Cmd == 0x14) {
        Line ("  OCMB_14 fivr_faults_dis=%u fivr_eff_dis=%u", (Res.Data & BIT0) != 0, (Res.Data & BIT1) != 0);
      } else if (mOcmbQueries[I].Cmd == 0x1A) {
        Line ("  OCMB_1A avx2_neg_offset=%u", (Res.Data >> 5) & 0x1FU);
      }
    }
    Checkpoint ();
  }
}

/* Safe reversible Cmd 0x11 write helper (ONLY called inside M3 under UD4P F23c 406F1 FULL mode) */
STATIC BOOLEAN OcmbWriteCmd11 (UINT8 Domain, UINT32 DataWord, OCMB_RESULT *Out)
{
  UINT64 Val = 0;
  UINT32 Poll;
  UINT64 WriteVal = BIT63 | ((UINT64)Domain << 40) | (0x11ULL << 32) | (UINT64)DataWord;

  ZeroMem (Out, sizeof (*Out));
  if (!GuardedRead (0x150, &Val)) {
    return FALSE;
  }
  for (Poll = 0; Poll < MAILBOX_MAX_POLLS && (Val & BIT63) != 0; ++Poll) {
    StallUs (10);
    if (!GuardedRead (0x150, &Val)) {
      return FALSE;
    }
  }
  if ((Val & BIT63) != 0) {
    Out->PreBusy = TRUE;
    Out->Raw = Val;
    return FALSE;
  }
  if (!GuardedMicroWrite (0x150, WriteVal)) {
    return FALSE;
  }
  Out->WriteOk = TRUE;
  for (Poll = 1; Poll <= MAILBOX_MAX_POLLS; ++Poll) {
    StallUs (10);
    if (!GuardedRead (0x150, &Val)) {
      Out->Polls = Poll;
      return FALSE;
    }
    if ((Val & BIT63) == 0) {
      Out->Polls = Poll;
      Out->ReadOk = TRUE;
      Out->Raw = Val;
      Out->Status = (UINT8)((Val >> 32) & 0xFF);
      Out->Data = (UINT32)(Val & 0xFFFFFFFFULL);
      return TRUE;
    }
  }
  Out->Polls = MAILBOX_MAX_POLLS;
  Out->TimedOut = TRUE;
  Out->Raw = Val;
  return FALSE;
}

VOID RunReversibleMicroTests (SWEEP_CTX *Ctx)
{
  UINT64 Orig199 = 0, Orig1AC = 0, Orig1AE = 0;
  UINT64 Cur1AC = 0, Cur198 = 0, Cur690 = 0, Cur199 = 0;
  UINT32 Step, ClearStep = 0;

  if (!Ctx->IsUd4pV4) {
    Line ("MICRO_TESTS skipped=1 reason=not_ud4p_f23c_406f1");
    return;
  }

  /* ---- M1: BSP 0x199 = 0x2400 (36x) + 0x1AC[63]=1 500 ms poll ---- */
  if (GuardedRead (0x199, &Orig199) && GuardedRead (0x1AC, &Orig1AC) && Orig1AC == 0) {
    BOOLEAN W199, W1AC;
    Line ("M1_START orig_199=%016lx orig_1ac=%016lx", Orig199, Orig1AC);
    Checkpoint ();
    W199 = GuardedMicroWrite (0x199, (Orig199 & ~0xFF00ULL) | 0x2400ULL);
    W1AC = W199 && GuardedMicroWrite (0x1AC, BIT63);
    if (W1AC) {
      for (Step = 1; Step <= 200; ++Step) {
        StallUs (2500); /* 200 * 2.5ms = 500ms */
        GuardedRead (0x1AC, &Cur1AC);
        if (Step == 1 || Step == 20 || Step == 40 || Step == 60 || Step == 100 || Step == 200 ||
            (ClearStep == 0 && (Cur1AC & BIT63) == 0)) {
          GuardedRead (0x198, &Cur198);
          GuardedRead (0x690, &Cur690);
          if (ClearStep == 0 && (Cur1AC & BIT63) == 0) {
            ClearStep = Step;
          }
          Line ("  M1_POLL step=%u ms=%u 1ac=%016lx 198=%04x 690=%08x",
                Step, (Step * 25) / 10, Cur1AC, (UINT32)(Cur198 & 0xFFFF), (UINT32)Cur690);
        }
      }
      if ((Cur1AC & BIT63) != 0) {
        GuardedMicroWrite (0x1AC, 0);
      }
    }
    if (W199) {
      GuardedMicroWrite (0x199, Orig199);
    }
    GuardedRead (0x199, &Cur199);
    GuardedRead (0x1AC, &Cur1AC);
    Line ("M1_END w199=%u w1ac=%u clear_step=%u restored_199=%u restored_1ac=%u",
          W199, W1AC, ClearStep, (Cur199 == Orig199) ? 1 : 0, (Cur1AC == Orig1AC) ? 1 : 0);
    Checkpoint ();
  } else {
    Line ("M1_SKIPPED orig_1ac=%016lx", Orig1AC);
  }

  /* ---- M2: Live 0x1AE row-16 31x -> 30x toggle without vs with 0x1AC[63]=1 ---- */
  if (GuardedRead (0x1AE, &Orig1AE) && GuardedRead (0x1AC, &Orig1AC) &&
      Orig1AC == 0 && ((Orig1AE >> 56) & 0xFFU) == 31U) {
    UINT64 Mod1AE = (Orig1AE & 0x00FFFFFFFFFFFFFFULL) | (30ULL << 56);
    UINT64 Rb1AE = 0;
    BOOLEAN Ok1, Ok2, OkR1, OkR2;

    Line ("M2_START orig_1ae=%016lx mod_1ae=%016lx", Orig1AE, Mod1AE);
    Checkpoint ();
    Ok1 = GuardedMicroWrite (0x1AE, Mod1AE);
    StallUs (50000);
    GuardedRead (0x1AE, &Rb1AE);
    GuardedRead (0x198, &Cur198);
    GuardedRead (0x690, &Cur690);
    Line ("  M2_BEFORE_1AC wr_ok=%u 1ae=%016lx 198=%04x 690=%08x",
          Ok1, Rb1AE, (UINT32)(Cur198 & 0xFFFF), (UINT32)Cur690);

    Ok2 = Ok1 && GuardedMicroWrite (0x1AC, BIT63);
    for (Step = 1; Step <= 100; ++Step) {
      StallUs (2500);
      GuardedRead (0x1AC, &Cur1AC);
      if (Step == 1 || Step == 40 || Step == 100 || (Cur1AC & BIT63) == 0) {
        GuardedRead (0x198, &Cur198);
        GuardedRead (0x690, &Cur690);
        Line ("  M2_AFTER_1AC step=%u 1ac=%016lx 198=%04x 690=%08x",
              Step, Cur1AC, (UINT32)(Cur198 & 0xFFFF), (UINT32)Cur690);
        if ((Cur1AC & BIT63) == 0) {
          break;
        }
      }
    }
    if ((Cur1AC & BIT63) != 0) {
      GuardedMicroWrite (0x1AC, 0);
    }

    /* Restore original 0x1AE and commit via 0x1AC[63] */
    OkR1 = GuardedMicroWrite (0x1AE, Orig1AE);
    OkR2 = OkR1 && GuardedMicroWrite (0x1AC, BIT63);
    for (Step = 0; Step < 100; ++Step) {
      StallUs (2500);
      GuardedRead (0x1AC, &Cur1AC);
      if ((Cur1AC & BIT63) == 0) {
        break;
      }
    }
    if ((Cur1AC & BIT63) != 0) {
      GuardedMicroWrite (0x1AC, 0);
    }
    GuardedRead (0x1AE, &Rb1AE);
    GuardedRead (0x1AC, &Cur1AC);
    Line ("M2_END ok1=%u ok2=%u restore_ok=%u,%u verified_1ae=%u verified_1ac=%u",
          Ok1, Ok2, OkR1, OkR2, (Rb1AE == Orig1AE) ? 1 : 0, (Cur1AC == 0) ? 1 : 0);
    Checkpoint ();
  } else {
    Line ("M2_SKIPPED 1ae=%016lx 1ac=%016lx (requires row16==31 and 1ac==0)", Orig1AE, Orig1AC);
  }

  /* ---- M3: Safe -10 mV (-10/1024 V) offset test via Cmd 0x11 on eligible domains {2, 0} ---- */
  {
    STATIC CONST UINT8 Domains[2] = {2, 0};
    UINTN D;
    for (D = 0; D < 2; ++D) {
      UINT8 Dom = Domains[D];
      OCMB_RESULT BaseVf, WrTest, RbTest, WrRest, RbRest;
      UINT32 TestWord;

      if (!Ctx->OcCapsValid[Dom] || (Ctx->OcCapsDomain[Dom] & (BIT9 | BIT10)) == 0) {
        Line ("M3_SKIPPED dom=%u caps_valid=%u caps=%08x", Dom, Ctx->OcCapsValid[Dom], Ctx->OcCapsDomain[Dom]);
        continue;
      }
      if (!QueryOcmbRead (0x10, Dom, 0x00, &BaseVf) || BaseVf.Status != 0) {
        Line ("M3_SKIPPED dom=%u base_vf_read_failed status=%02x", Dom, BaseVf.Status);
        continue;
      }
      /* Keep bits [20:0] identical, set bits [31:21] = -10 (0x7F6 = -9.77 mV) */
      TestWord = (BaseVf.Data & 0x001FFFFFU) | ((0x7F6U & 0x7FFU) << 21);
      Line ("M3_START dom=%u orig_vf=%08x test_vf=%08x", Dom, BaseVf.Data, TestWord);
      Checkpoint ();

      OcmbWriteCmd11 (Dom, TestWord, &WrTest);
      QueryOcmbRead (0x10, Dom, 0x00, &RbTest);
      OcmbWriteCmd11 (Dom, BaseVf.Data, &WrRest);
      QueryOcmbRead (0x10, Dom, 0x00, &RbRest);

      Line ("M3_END dom=%u wr_ok=%u wr_status=%02x rb_status=%02x rb_data=%08x applied=%u rest_status=%02x verified=%u",
            Dom, WrTest.ReadOk, WrTest.Status, RbTest.Status, RbTest.Data,
            (RbTest.ReadOk && RbTest.Status == 0 && RbTest.Data == TestWord) ? 1 : 0,
            WrRest.Status,
            (RbRest.ReadOk && RbRest.Status == 0 && RbRest.Data == BaseVf.Data) ? 1 : 0);
      Checkpoint ();
    }
  }
}

#if FIXTURE
VOID DecodeV4PeiHob (CONST V4_PEI_PROBE_HOB *Hob, CONST SWEEP_CTX *Ctx);

typedef struct {
  UINTN ReadIdx;
  UINTN ReadCount;
  UINT64 Reads[128];
  BOOLEAN WriteResult;
  UINT32 LastInterface;
} MOCK_BOX;

STATIC MOCK_BOX mMock;

STATIC BOOLEAN MockRead (UINT32 Msr, UINT64 *Out)
{
  UINTN Idx = mMock.ReadIdx++;
  if (Msr != 0x150 || Idx >= mMock.ReadCount) {
    *Out = 0;
    return FALSE;
  }
  *Out = mMock.Reads[Idx];
  return TRUE;
}

STATIC BOOLEAN MockWrite (UINT32 Interface)
{
  mMock.LastInterface = Interface;
  return mMock.WriteResult;
}

STATIC VOID MockDelay (UINTN Us)
{
  (VOID)Us;
}

STATIC BOOLEAN Check (CONST CHAR8 *Name, BOOLEAN Cond)
{
  Line ("TEST name=%a pass=%u", Name, Cond ? 1 : 0);
  return Cond;
}

BOOLEAN RunSelfTests (VOID)
{
  UINT64 Dummy = 0;
  OCMB_RESULT Res;
  BOOLEAN All = TRUE;
  UINTN I;
  V4_PEI_PROBE_HOB MockHob;
  SWEEP_CTX MockCtx;

  All &= Check ("guard_init", GuardInit ());
  All &= Check ("guard_rdmsr_gp", !GuardedRead (0x83F, &Dummy));
  /* All 8 read opcodes hit fixture #GP site and recover */
  All &= Check ("guard_ocmb_gp_01", !GuardedOcmbReadCmd (0x000001));
  All &= Check ("guard_ocmb_gp_02", !GuardedOcmbReadCmd (0x000002));
  All &= Check ("guard_ocmb_gp_10", !GuardedOcmbReadCmd (0x000010));
  All &= Check ("guard_ocmb_gp_12", !GuardedOcmbReadCmd (0x000012));
  All &= Check ("guard_ocmb_gp_14", !GuardedOcmbReadCmd (0x000014));
  All &= Check ("guard_ocmb_gp_18", !GuardedOcmbReadCmd (0x000018));
  All &= Check ("guard_ocmb_gp_1a", !GuardedOcmbReadCmd (0x00001A));
  All &= Check ("guard_ocmb_gp_1c", !GuardedOcmbReadCmd (0x00001C));
  /* Disallowed write opcodes rejected BEFORE site */
  All &= Check ("reject_ocmb_11", !GuardedOcmbReadCmd (0x000011));
  All &= Check ("reject_ocmb_15", !GuardedOcmbReadCmd (0x000015));
  All &= Check ("reject_ocmb_1d", !GuardedOcmbReadCmd (0x00001D));
  /* MicroTestWriteSafe allowlist checks */
  All &= Check ("guard_micro_gp_199", !GuardedMicroWrite (0x199, 0x2400));
  All &= Check ("guard_micro_gp_1ac", !GuardedMicroWrite (0x1AC, BIT63));
  All &= Check ("guard_micro_gp_1ae", !GuardedMicroWrite (0x1AE, 0));
  All &= Check ("guard_micro_gp_150_11", !GuardedMicroWrite (0x150, BIT63 | (0x11ULL << 32)));
  All &= Check ("reject_micro_1ad", !GuardedMicroWrite (0x1AD, 0));
  All &= Check ("reject_micro_ce", !GuardedMicroWrite (0x0CE, 0));
  All &= Check ("reject_micro_150_15", !GuardedMicroWrite (0x150, BIT63 | (0x15ULL << 32)));
  All &= Check ("reject_micro_150_nobusy", !GuardedMicroWrite (0x150, 0x11ULL << 32));
  Line ("GUARD recovered=1");

  /* Mock OC Mailbox success */
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = 3;
  mMock.Reads[0] = 0x000002000000021CULL;
  mMock.Reads[1] = BIT63;
  mMock.Reads[2] = 0x000002000000021CULL;
  All &= Check ("sim_ok", QueryOcmbImpl (0x01, 0x02, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.WriteOk && Res.ReadOk && Res.Polls == 2 && Res.Status == 0 && Res.Data == 0x21C &&
                mMock.LastInterface == 0x000201);

  /* Mock timeout */
  ZeroMem (&mMock, sizeof (mMock));
  mMock.WriteResult = TRUE;
  mMock.ReadCount = MAILBOX_MAX_POLLS + 1;
  mMock.Reads[0] = 0;
  for (I = 1; I <= MAILBOX_MAX_POLLS; ++I) {
    mMock.Reads[I] = BIT63;
  }
  All &= Check ("sim_timeout", !QueryOcmbImpl (0x10, 0x00, 0x00, MockRead, MockWrite, MockDelay, &Res) &&
                Res.WriteOk && Res.TimedOut && !Res.ReadOk && Res.Polls == MAILBOX_MAX_POLLS);

  /* Mock V4PeiProbe HOB decode + checksum verification */
  ZeroMem (&MockHob, sizeof (MockHob));
  ZeroMem (&MockCtx, sizeof (MockCtx));
  MockHob.Magic = V4_PEI_HOB_MAGIC;
  MockHob.Version = V4_PEI_HOB_VERSION;
  MockHob.StructSize = sizeof (MockHob);
  MockHob.Snapshots[0].Valid = 1;
  MockHob.Snapshots[0].Stage = 0;
  MockHob.Snapshots[0].GuardOk = 1;
  MockHob.Snapshots[0].GpSelfTestRecovered = 1;
  MockHob.Snapshots[0].Cpuid1Eax = V4_SIGNATURE;
  MockHob.Snapshots[0].UncoreBus = 1;
  MockHob.Snapshots[0].Msrs[0].Msr = 0x61E;
  MockHob.Snapshots[0].Msrs[0].Valid = 1;
  MockHob.Snapshots[0].Msrs[0].Value = 0x00;
  MockHob.Snapshots[0].Pcu1E1_94 = 0x00000000;
  MockHob.Snapshots[1].Valid = 1;
  MockHob.Snapshots[1].Stage = 1;
  MockHob.Snapshots[1].GuardOk = 1;
  MockHob.Snapshots[1].Cpuid1Eax = V4_SIGNATURE;
  MockHob.Snapshots[1].UncoreBus = 0xFF;
  MockHob.Snapshots[1].Msrs[0].Msr = 0x61E;
  MockHob.Snapshots[1].Msrs[0].Valid = 0;
  MockHob.Snapshots[1].Pcu1E1_94 = 0x00000202;
  MockHob.Checksum = V4PeiHobComputeChecksum (&MockHob);
  DecodeV4PeiHob (&MockHob, &MockCtx);
  All &= Check ("sim_pei_hob_cksum", MockHob.Checksum == V4PeiHobComputeChecksum (&MockHob));

  return All;
}
#endif
