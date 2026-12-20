#!/usr/bin/env python3
"""Deterministic generator for T5810BoardProfile.h from A34 IFR-questions.csv.

Reads ONLY the tracked A34 IFR table (build/phase0-A34-v01/IFR-questions.csv)
and asserts exact matches for every curated (Store, Offset, QuestionId) entry.
Zero hardcoded offsets, widths, or IFR bounds are emitted without matching the CSV.
"""

from __future__ import annotations

import csv
import hashlib
from pathlib import Path
from typing import Any

HERE = Path(__file__).resolve().parent
CSV_PATH = HERE.parent / "phase0-A34-v01" / "IFR-questions.csv"
OUT_PATH = HERE / "ConfigLib" / "Include" / "T5810BoardProfile.h"

EXPECTED_GUID = "EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9"
STORE_SPECS = {
    "IntelSetup": ("T5810_STORE_INTEL_SETUP", 0x165E, 0x1),
    "Setup": ("T5810_STORE_SETUP", 0x03F1, 0x2),
}

# Verified enum tables from A34 IFR option definitions (Phase 0 / Phase 1).
ENUM_TABLES: dict[str, list[tuple[int, str]]] = {
    "DisableEnable": [(0, "Disabled"), (1, "Enabled")],
    "OcLockInverted": [(0, "Lock Enabled (Default)"), (1, "Lock Disabled")],
    "AutoManual": [(0, "Auto"), (1, "Manual")],
    "VoltMode": [(0, "Adaptive"), (1, "Override")],
    "OffsetSign": [(0, "+ (Positive)"), (1, "- (Negative)")],
    "ConfigTdpLevel": [(0, "Nominal"), (1, "Level 1"), (2, "Level 2")],
    "EccSupport": [(0, "Disable"), (1, "Enable"), (2, "Auto")],
    "DimmProfile": [(0, "Default"), (1, "Manual"), (2, "XMP Profile 1"), (3, "XMP Profile 2")],
    "CmdTiming": [(0, "Auto"), (1, "1N"), (2, "2N"), (3, "3N")],
    "MmiohBase": [
        (0, "56T (A34 default -> 3T)"),
        (1, "48T"),
        (2, "24T"),
        (3, "16T"),
        (4, "12T"),
        (5, "4T"),
        (6, "2T"),
        (7, "1T"),
    ],
    "MmiohSize": [(0, "256G"), (1, "128G"), (2, "512G"), (3, "1024G")],
    "PciMmioSpace": [(0, "Small"), (1, "Large"), (2, "Dynamic")],
    "CpuSpeed": [(0, "Auto"), (1, "Gen1"), (2, "Gen2"), (3, "Gen3")],
    "PchSpeed": [(0, "Auto"), (1, "Gen1"), (2, "Gen2")],
    "CpuAspm": [(0, "Off"), (2, "L1"), (7, "Auto")],
    "PchAspm": [(0, "Off"), (3, "L0s+L1")],
    "PortBool": [(0, "Off"), (1, "On")],
    "BifurcationX8": [(0, "x4x4"), (1, "x8"), (255, "Auto")],
    "BifurcationX16": [(0, "x4x4x4x4"), (1, "x4x4x8"), (2, "x8x4x4"), (3, "x8x8"), (4, "x16"), (255, "Auto")],
}


def f(
    fid: str,
    store: str,
    offset: int,
    qid: int,
    category: str,
    flags: list[str] | None = None,
    dep: tuple[str, str, int] | None = None,
    safe_range: tuple[int, int] | None = None,
    unit: str = "",
    scale: tuple[int, int] = (1, 1),
    enum_name: str | None = None,
    note: str = "",
) -> dict[str, Any]:
    return {
        "fid": fid,
        "store": store,
        "offset": offset,
        "qid": qid,
        "category": category,
        "flags": flags or [],
        "dep": dep,
        "safe_range": safe_range,
        "unit": unit,
        "scale": scale,
        "enum_name": enum_name,
        "note": note,
    }


CURATED_FIELDS: list[dict[str, Any]] = [
    # -------------------------------------------------------------------------
    # Category 1: CPU, Ratios & OC
    # -------------------------------------------------------------------------
    f(
        "T5810_FID_OC_FEATURE", "IntelSetup", 0x14B3, 0xD24, "T5810_CAT_CPU_OC",
        flags=["T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        enum_name="DisableEnable",
        note="Master PEI OcInit gate (IntelSetup +14B3h); read in OcInit before MSR 0x150.",
    ),
    f(
        "T5810_FID_OC_LOCK", "IntelSetup", 0x1271, 0xC75, "T5810_CAT_CPU_OC",
        flags=["T5810_FFLAG_INVERTED_POLARITY", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        enum_name="OcLockInverted",
        note="INVERTED POLARITY: 0=Lock Enabled (sets MSR 0x194[20]), 1=Lock Disabled.",
    ),
    f(
        "T5810_FID_CPU_FLEX_RATIO_OVERRIDE", "IntelSetup", 0x00A1, 0xBEB, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="Enables CPU Flex Ratio override in MSR 0x194.",
    ),
    f(
        "T5810_FID_CPU_CORE_RATIO", "IntelSetup", 0x00A0, 0xBEC, "T5810_CAT_CPU_OC",
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_CPU_FLEX_RATIO_OVERRIDE", 1),
        safe_range=(12, 45),
        unit="x100MHz",
        note="Non-turbo/flex CPU core ratio target.",
    ),
    f(
        "T5810_FID_TURBO_MODE", "IntelSetup", 0x00B1, 0xC6C, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="Intel Turbo Boost Technology enable.",
    ),
    f(
        "T5810_FID_CORE_MAX_OC_RATIO", "IntelSetup", 0x14D5, 0xD2F, "T5810_CAT_CPU_OC",
        flags=["T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 50),
        unit="x100MHz",
        note="Unlocked CPU Core Max OC Ratio (0=Auto).",
    ),
    f(
        "T5810_FID_CLR_MAX_OC_RATIO", "IntelSetup", 0x1510, 0xD38, "T5810_CAT_CPU_OC",
        flags=["T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 42),
        unit="x100MHz",
        note="CLR/Ring Max OC Ratio (0=Auto).",
    ),
    f(
        "T5810_FID_CLR_MIN_RATIO", "IntelSetup", 0x163A, 0xD39, "T5810_CAT_CPU_OC",
        flags=["T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(12, 30),
        unit="x100MHz",
        note="CLR/Ring minimum ratio.",
    ),
    f(
        "T5810_FID_UFS", "IntelSetup", 0x008A, 0xC59, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="Uncore Frequency Scaling enable (QID 0xC59).",
    ),
    f(
        "T5810_FID_CPU_C3_REPORT", "IntelSetup", 0x006A, 0xC91, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="ACPI C3 state reporting.",
    ),
    f(
        "T5810_FID_CPU_C6_REPORT", "IntelSetup", 0x006B, 0xC92, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="ACPI C6 state reporting.",
    ),
    f(
        "T5810_FID_ENERGY_EFFICIENT_TURBO", "IntelSetup", 0x1240, 0xCAF, "T5810_CAT_CPU_OC",
        enum_name="DisableEnable",
        note="Energy Efficient Turbo bias control.",
    ),
    *[
        f(
            f"T5810_FID_XE_RATIO_LIMIT_{idx:02d}",
            "IntelSetup",
            0x155A + (idx - 1) * 2,
            0xC76 + (idx - 1),
            "T5810_CAT_CPU_OC",
            flags=["T5810_FFLAG_V3_TBU_CONDITIONAL"],
            safe_range=(0, 50),
            unit="x100MHz",
            note=f"{idx}-Core XE Turbo Ratio Limit (16-bit, 0=Auto/stock; gated by unlocked CPU or v3 TBU).",
        )
        for idx in range(1, 25)
    ],
    # -------------------------------------------------------------------------
    # Category 2: Power & Current Limits
    # -------------------------------------------------------------------------
    f(
        "T5810_FID_TURBO_PWR_LIMIT_LOCK", "IntelSetup", 0x1256, 0xD1C, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Locks MSR 0x610 bit 63 when enabled.",
    ),
    f(
        "T5810_FID_PL1_OVERRIDE", "IntelSetup", 0x124E, 0xD1D, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Enables manual Long Duration Power Limit (PL1) override.",
    ),
    f(
        "T5810_FID_PL1_WATTS", "IntelSetup", 0x124C, 0xD1E, "T5810_CAT_POWER_CURRENT",
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_PL1_OVERRIDE", 1),
        safe_range=(0, 250),
        unit="W",
        note="Long Duration Power Limit (PL1) in Watts; verify VRM headroom above 160W.",
    ),
    f(
        "T5810_FID_PL1_TIME_WINDOW", "IntelSetup", 0x124F, 0xD1F, "T5810_CAT_POWER_CURRENT",
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_PL1_OVERRIDE", 1),
        safe_range=(0, 56),
        unit="s",
        note="Long Duration Time Window (Tau, seconds).",
    ),
    f(
        "T5810_FID_PL1_CLAMP", "IntelSetup", 0x1251, 0xD20, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Package Power Limit 1 clamping.",
    ),
    f(
        "T5810_FID_PL2_ENABLE", "IntelSetup", 0x1252, 0xD21, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Enables Short Duration Power Limit (PL2).",
    ),
    f(
        "T5810_FID_PL2_WATTS", "IntelSetup", 0x1253, 0xD22, "T5810_CAT_POWER_CURRENT",
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_PL2_ENABLE", 1),
        safe_range=(0, 300),
        unit="W",
        note="Short Duration Power Limit (PL2) in Watts; verify VRM headroom.",
    ),
    f(
        "T5810_FID_PL2_CLAMP", "IntelSetup", 0x1255, 0xD23, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Package Power Limit 2 clamping.",
    ),
    f(
        "T5810_FID_CONFIG_TDP", "IntelSetup", 0x14A4, 0xC5B, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="Configurable TDP enable.",
    ),
    f(
        "T5810_FID_CONFIG_TDP_LEVEL", "IntelSetup", 0x14A5, 0xC5C, "T5810_CAT_POWER_CURRENT",
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_CONFIG_TDP", 1),
        enum_name="ConfigTdpLevel",
        note="Configurable TDP level selector (0=Nominal, 1=Level 1, 2=Level 2).",
    ),
    f(
        "T5810_FID_PP0_CURRENT_OVRD", "IntelSetup", 0x1242, 0xCB0, "T5810_CAT_POWER_CURRENT",
        enum_name="AutoManual",
        note="CB0: PP0 Current_Cfg_Ctl Ovrd (0=Auto, 1=Manual).",
    ),
    f(
        "T5810_FID_CURRENT_CONFIG", "IntelSetup", 0x14A1, 0xCB1, "T5810_CAT_POWER_CURRENT",
        enum_name="DisableEnable",
        note="CB1: Current Config enable; CB1=0 suppresses CB2 (feeds PlatformCpuPolicy +6 bit 5).",
    ),
    f(
        "T5810_FID_CURRENT_LIMITATION", "IntelSetup", 0x1249, 0xCB2, "T5810_CAT_POWER_CURRENT",
        flags=["T5810_FFLAG_XEON_HEDT_GATING"],
        dep=("T5810_DEP_REQUIRES_NEQ", "T5810_FID_CURRENT_CONFIG", 0),
        safe_range=(0, 0x07F8),
        unit="A",
        scale=(1, 8),
        note="CB2: 1/8 A step (default 1664 = 208A). 0x0800=unlimited is HEDT-only; DO NOT assume Xeon supports 0x0800.",
    ),
    # -------------------------------------------------------------------------
    # Category 3: FIVR Voltages (all marked unverified encoding/ranges + clamped)
    # -------------------------------------------------------------------------
    f(
        "T5810_FID_CORE_VOLT_MODE", "IntelSetup", 0x14D6, 0xD30, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        enum_name="VoltMode",
        note="Unverified on T5810 hardware: 0=Adaptive, 1=Override.",
    ),
    f(
        "T5810_FID_CORE_VOLT_OVERRIDE", "IntelSetup", 0x14D7, 0xD31, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_CORE_VOLT_MODE", 1),
        safe_range=(0, 1350),
        unit="mV",
        note="Unverified encoding/range until hardware/PEI confirmation. Hard clamp <=1350mV.",
    ),
    f(
        "T5810_FID_CORE_EXTRA_TURBO_VOLT", "IntelSetup", 0x14DC, 0xD32, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 150),
        unit="mV",
        note="Unverified encoding/range until hardware/PEI confirmation. Hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_CORE_VOLT_OFFSET", "IntelSetup", 0x14D9, 0xD33, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        dep=("T5810_DEP_PREFIX_PAIR", "T5810_FID_CORE_VOLT_OFFSET_PREFIX", 0),
        safe_range=(0, 150),
        unit="mV",
        note="Unverified encoding/range until hardware/PEI confirmation. Magnitude paired with +14DBh sign; hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_CORE_VOLT_OFFSET_PREFIX", "IntelSetup", 0x14DB, 0xD34, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        enum_name="OffsetSign",
        note="Core Voltage Offset sign: 0='+', 1='-'. Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_VCCU_VOLT_OFFSET", "IntelSetup", 0x1644, 0xD35, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        dep=("T5810_DEP_PREFIX_PAIR", "T5810_FID_VCCU_VOLT_OFFSET_PREFIX", 0),
        safe_range=(0, 150),
        unit="mV",
        note="VCCU Voltage Offset magnitude paired with +1646h sign; unverified encoding, hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_VCCU_VOLT_OFFSET_PREFIX", "IntelSetup", 0x1646, 0xD36, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        enum_name="OffsetSign",
        note="VCCU Voltage Offset sign: 0='+', 1='-'. Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_AVX2_NEGATIVE_OFFSET", "IntelSetup", 0x1649, 0xD37, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 16),
        unit="bins",
        note="AVX2 negative ratio offset (0..32 IFR, safe clamp 0..16).",
    ),
    f(
        "T5810_FID_CLR_VOLT_MODE", "IntelSetup", 0x1511, 0xD3A, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        enum_name="VoltMode",
        note="CLR/Ring Voltage Mode: 0=Adaptive, 1=Override. Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_CLR_VOLT_OVERRIDE", "IntelSetup", 0x1512, 0xD3B, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_CLR_VOLT_MODE", 1),
        safe_range=(0, 1300),
        unit="mV",
        note="CLR/Ring Voltage Override; unverified encoding, hard clamp <=1300mV.",
    ),
    f(
        "T5810_FID_CLR_EXTRA_TURBO_VOLT", "IntelSetup", 0x1517, 0xD3C, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 150),
        unit="mV",
        note="CLR/Ring Extra Turbo Voltage; unverified encoding, hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_CLR_VOLT_OFFSET", "IntelSetup", 0x1514, 0xD3D, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        dep=("T5810_DEP_PREFIX_PAIR", "T5810_FID_CLR_VOLT_OFFSET_PREFIX", 0),
        safe_range=(0, 150),
        unit="mV",
        note="CLR/Ring Voltage Offset magnitude paired with +1516h sign; unverified encoding, hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_CLR_VOLT_OFFSET_PREFIX", "IntelSetup", 0x1516, 0xD3E, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        enum_name="OffsetSign",
        note="CLR/Ring Voltage Offset sign: 0='+', 1='-'. Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_UNCORE_VOLT_OFFSET", "IntelSetup", 0x1519, 0xD3F, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        dep=("T5810_DEP_PREFIX_PAIR", "T5810_FID_UNCORE_VOLT_OFFSET_PREFIX", 0),
        safe_range=(0, 150),
        unit="mV",
        note="Uncore/System Agent Voltage Offset magnitude paired with +151Bh sign; unverified encoding, hard clamp <=150mV.",
    ),
    f(
        "T5810_FID_UNCORE_VOLT_OFFSET_PREFIX", "IntelSetup", 0x151B, 0xD40, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_V3_TBU_CONDITIONAL"],
        enum_name="OffsetSign",
        note="Uncore Voltage Offset sign: 0='+', 1='-'. Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_VCCIO_VOLT_CONTROL", "IntelSetup", 0x1559, 0xD41, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(0, 20),
        unit="idx",
        note="VccIo discrete DAC index (0=1.059V .. 20=1.267V safe cap; IFR max 63). Unverified on T5810 hardware.",
    ),
    f(
        "T5810_FID_SVID_SUPPORT", "IntelSetup", 0x1522, 0xD42, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        enum_name="DisableEnable",
        note="SVID Support (MSR 0x150 cmd 0x13 per IFR help); unverified on T5810 VRM.",
    ),
    f(
        "T5810_FID_SVID_VOLT_OVERRIDE", "IntelSetup", 0x1523, 0xD43, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_SVID_SUPPORT", 1),
        safe_range=(0, 1950),
        unit="mV",
        note="SVID VCCin Override (0=Auto, safe clamp <=1950mV; IFR max 2500mV). Unverified on T5810 VRM.",
    ),
    f(
        "T5810_FID_CPU_VCCIN_LEVEL", "IntelSetup", 0x1557, 0xD44, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_VOLTAGE_CLAMPED", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        dep=("T5810_DEP_REQUIRES_EQ", "T5810_FID_OC_FEATURE", 1),
        safe_range=(358, 400),
        unit="5mV-VID",
        scale=(5, 1),
        note="VRD12.5 VID for VCCin (default 359 ~1.80V; safe clamp 358..400). Unverified on T5810 VRM.",
    ),
    f(
        "T5810_FID_FIVR_FAULTS", "IntelSetup", 0x1525, 0xD45, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        enum_name="DisableEnable",
        note="FIVR OVP/OCP fault protection (keep Enabled=1 for safety).",
    ),
    f(
        "T5810_FID_FIVR_EFFICIENCY_MGMT", "IntelSetup", 0x1526, 0xD46, "T5810_CAT_FIVR_VOLTAGE",
        flags=["T5810_FFLAG_UNVERIFIED_ENCODING", "T5810_FFLAG_REQUIRES_UNLOCKED_CPU"],
        enum_name="DisableEnable",
        note="FIVR efficiency management.",
    ),
    # -------------------------------------------------------------------------
    # Category 4: Memory & ECC (all tagged PRE_DXE_MRC_RISK!)
    # -------------------------------------------------------------------------
    f(
        "T5810_FID_ECC_SUPPORT", "IntelSetup", 0x109A, 0xB47, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK", "T5810_FFLAG_ECC_CAP_GATED"],
        enum_name="EccSupport",
        note="DDR4 ECC Support (0=Disable, 1=Enable, 2=Auto). Gated by live CAPID/SPD/MCMTR.",
    ),
    f(
        "T5810_FID_DIMM_PROFILE", "IntelSetup", 0x10D2, 0x10B7, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK", "T5810_FFLAG_XMP_CAP_GATED"],
        enum_name="DimmProfile",
        note="DIMM/XMP profile selector (QID 0x10B7 covers 0..3). Gated by live SPD XMP 2.0.",
    ),
    f(
        "T5810_FID_MEMORY_FREQUENCY", "IntelSetup", 0x10E3, 0xBBD, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        note="Memory frequency target code (0=Auto; requires pre-DXE recovery gate).",
    ),
    f(
        "T5810_FID_MEMORY_VOLTAGE", "IntelSetup", 0x10E4, 0xBBE, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK", "T5810_FFLAG_VOLTAGE_CLAMPED"],
        safe_range=(0, 135),
        unit="10mV",
        scale=(10, 1),
        note="DDR4 VDDQ in 10mV steps (0=Auto, 120=1.20V, safe clamp <=135 = 1.35V).",
    ),
    f(
        "T5810_FID_COMMAND_TIMING", "IntelSetup", 0x10E0, 0xBBF, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        enum_name="CmdTiming",
        note="Command Rate (0=Auto, 1=1N, 2=2N, 3=3N).",
    ),
    f(
        "T5810_FID_MEM_TCL", "IntelSetup", 0x10D3, 0xBC1, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="CAS Latency (tCL); 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRP", "IntelSetup", 0x10D4, 0xBC2, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRP; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRCD", "IntelSetup", 0x10D5, 0xBC3, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRCD; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRAS", "IntelSetup", 0x10D6, 0xBC4, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRAS; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TWR", "IntelSetup", 0x10D7, 0xBC5, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tWR; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRFC", "IntelSetup", 0x10D8, 0xBC6, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRFC (16-bit); 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRRD", "IntelSetup", 0x10DA, 0xBC7, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRRD; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRTP", "IntelSetup", 0x10DB, 0xBC8, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRTP; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TWTR", "IntelSetup", 0x10DC, 0xBC9, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tWTR; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TFAW", "IntelSetup", 0x10DD, 0xBCA, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tFAW; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TCWL", "IntelSetup", 0x10DE, 0xBCC, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tCWL; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_TRC", "IntelSetup", 0x10DF, 0xBCB, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK"],
        unit="tCK",
        note="tRC; 0=Auto.",
    ),
    f(
        "T5810_FID_MEM_REFRESH_RATE", "IntelSetup", 0x10E1, 0xBC0, "T5810_CAT_MEMORY_ECC",
        flags=["T5810_FFLAG_PRE_DXE_MRC_RISK", "T5810_FFLAG_UNVERIFIED_ENCODING"],
        unit="ns",
        note="Refresh Rate (16-bit, 0=Auto, else ns per IFR help; direct tREFI encoding unverified).",
    ),
    # -------------------------------------------------------------------------
    # Category 5: PCIe, 64-bit MMIO & ReBAR
    # -------------------------------------------------------------------------
    f(
        "T5810_FID_SETUP_ABOVE_4G", "Setup", 0x002A, 0x29C, "T5810_CAT_PCIE_MMIO_REBAR",
        flags=["T5810_FFLAG_REBAR_MMIO_RELATED"],
        dep=("T5810_DEP_UI_GRAYED_WHEN_EQ", "T5810_FID_SETUP_ABOVE_4G_GATE", 0),
        enum_name="DisableEnable",
        note="Primary PciRootBridge MEM64 gate (0 strips MEM64_DECODE; 1 enables uncapped 64-bit GCD allocation). UI grayed when Setup +0x70 == 0.",
    ),
    f(
        "T5810_FID_SETUP_ABOVE_4G_GATE", "Setup", 0x0070, 0x2AD, "T5810_CAT_PCIE_MMIO_REBAR",
        flags=["T5810_FFLAG_READONLY_UI_GATE", "T5810_FFLAG_REBAR_MMIO_RELATED"],
        note="SetupPrep runtime UI gate for QID 0x29C (+0x2A). NOT a user preference or hardware fuse; do not mutate blindly.",
    ),
    f(
        "T5810_FID_SETUP_SRIOV", "Setup", 0x002B, 0x0040, "T5810_CAT_PCIE_MMIO_REBAR",
        enum_name="DisableEnable",
        note="PCIe SR-IOV Support (consumed by PciRootBridge and stock PciBus ExtCap 0x0010).",
    ),
    f(
        "T5810_FID_SETUP_PCI_MMIO_SPACE", "Setup", 0x02B9, 0x29B, "T5810_CAT_PCIE_MMIO_REBAR",
        enum_name="PciMmioSpace",
        note="PCI MMIO Space Size (0=Small, 1=Large, 2=Dynamic).",
    ),
    f(
        "T5810_FID_PCI_64BIT_ALLOC", "IntelSetup", 0x0054, 0x0010, "T5810_CAT_PCIE_MMIO_REBAR",
        flags=["T5810_FFLAG_REBAR_MMIO_RELATED"],
        enum_name="DisableEnable",
        note="IntelSetup PCI 64-Bit Resource Allocation (defaults to 1 in A34).",
    ),
    f(
        "T5810_FID_MMIOH_BASE", "IntelSetup", 0x0F71, 0x1AC, "T5810_CAT_PCIE_MMIO_REBAR",
        flags=["T5810_FFLAG_REBAR_MMIO_RELATED"],
        enum_name="MmiohBase",
        note="UncoreInitPeim MMIOHBase (32-bit enum; A34 default 0 -> 3 TiB / 0x300 in 4GiB units).",
    ),
    f(
        "T5810_FID_MMIOH_SIZE", "IntelSetup", 0x0F75, 0x1AD, "T5810_CAT_PCIE_MMIO_REBAR",
        flags=["T5810_FFLAG_REBAR_MMIO_RELATED"],
        enum_name="MmiohSize",
        note="UncoreInitPeim MMIO High Size (32-bit enum: 0=256G, 1=128G, 2=512G, 3=1024G).",
    ),
    f(
        "T5810_FID_MMIOL_BASE", "IntelSetup", 0x0F69, 0x10C1, "T5810_CAT_PCIE_MMIO_REBAR",
        note="MMIO Low Base (32-bit enum; IFR options unlabelled).",
    ),
    f(
        "T5810_FID_MMIOL_SIZE", "IntelSetup", 0x0F6D, 0x10C2, "T5810_CAT_PCIE_MMIO_REBAR",
        note="MMIO Low Size (32-bit enum; IFR options unlabelled).",
    ),
    f(
        "T5810_FID_IIO_PORT1_BIFURC", "IntelSetup", 0x0534, 0x253, "T5810_CAT_PCIE_MMIO_REBAR",
        enum_name="BifurcationX8",
        note="Slot 1 / 00:01.0-1. Dell BifurcationData can replace this request with [0,1]. Verify detected links.",
    ),
    f(
        "T5810_FID_IIO_PORT2_BIFURC", "IntelSetup", 0x052C, 0x254, "T5810_CAT_PCIE_MMIO_REBAR",
        enum_name="BifurcationX16",
        note="Slot 2 / 00:02.0-3. Dell BifurcationData substitutes [0,4]. Code 1 IFR x4x4x8 vs table x8x4x4. Code 2 reverses these. Verify lane order.",
    ),
    f(
        "T5810_FID_IIO_PORT3_BIFURC", "IntelSetup", 0x0530, 0x255, "T5810_CAT_PCIE_MMIO_REBAR",
        enum_name="BifurcationX16",
        note="Slot 4 / 00:03.0-3. Dell BifurcationData substitutes [0,4]. Code 1 IFR x4x4x8 vs table x8x4x4. Code 2 reverses these. Verify lane order.",
    ),
]


PCIE = "T5810_CAT_PCIE_MMIO_REBAR"
CURATED_FIELDS.append(f("T5810_FID_ACS", "IntelSetup", 0x161F, 0x2AB, PCIE,
                        enum_name="PortBool", note="Global ACS in VT-d. Does not guarantee isolation on every port."))
LABELS = {0x534: "Slot 1 / IOU2 requested split", 0x52C: "Slot 2 / IOU0 requested split",
          0x530: "Slot 4 / IOU1 requested split", 0x161F: "Global ACS Control"}
# Explicit socket-zero speed QIDs. Skip the DMI row. Verify all offsets against CSV below.
for index, (port, speed) in enumerate(zip(
        "1A 1B 2A 2B 2C 2D 3A 3B 3C 3D".split(),
        (0x320, 0x34E, 0x37C, 0x3AA, 0x3D8, 0x406, 0x434, 0x46F, 0x49D, 0x4CB)), 1):
    for key, base, delta, enum in (("Speed", 0x808, 0, "CpuSpeed"), ("ASPM", 0x574, 7, "CpuAspm"),
                                   ("HotPlug", 0x3F6, -2, "PortBool"), ("ACPI", 0xA9C, 22, "PortBool")):
        slot = "124"[int(port[0])-1]
        LABELS[base+index] = f"Slot {slot} / {port} {key} (RO)"
        CURATED_FIELDS.append(f(f"T5810_FID_PORT_{port}_{key.upper()}", "IntelSetup", base+index,
                                speed+delta, PCIE, flags=["T5810_FFLAG_READONLY_UI_GATE"], enum_name=enum,
                                note="Reference only. Dell Setup +0x5E/+0x5F overrides CPU ASPM/speed with different Auto codes. Verify on hardware."))
for slot, rp, qids in ((3, 3, (0x12B, 0x11F, 0x12A)), (5, 5, (0x157, 0x14B, 0x156)),
                       (6, 2, (0x115, 0x109, 0x114))):
    for qid, (key, base, enum) in zip(qids, (("Speed", 0x22B, "PchSpeed"), ("ASPM", 0x1C3, "PchAspm"),
                                            ("HotPlug", 0x223, "PortBool"))):
        LABELS[base+rp] = f"Slot {slot} / RP0{rp} {key} (RO)"
        CURATED_FIELDS.append(f(f"T5810_FID_RP{rp}_{key.upper()}", "IntelSetup", base+rp, qid, PCIE,
                                flags=["T5810_FFLAG_READONLY_UI_GATE"], enum_name=enum,
                                note="PCH uplink reference only. Setup +0x5E/+0x5F effects and hot plug require bench verification."))


def c_escape(text: str) -> str:
    clean = text.encode("ascii", "replace").decode("ascii")
    return clean.replace("\\", "\\\\").replace('"', '\\"')


def parse_hex_opt(val: str, default: int) -> int:
    s = (val or "").strip()
    return int(s, 16) if s else default


def main() -> None:
    raw_csv = CSV_PATH.read_bytes()
    csv_sha256 = hashlib.sha256(raw_csv).hexdigest()
    rows = list(csv.DictReader(CSV_PATH.open(encoding="utf-8-sig")))

    # Index CSV deterministically by (StoreName, Offset, QuestionId).
    index: dict[tuple[str, int, int], dict[str, str]] = {}
    for row in rows:
        store = row["Name"]
        if store not in STORE_SPECS:
            continue
        key = (store, int(row["Offset"], 16), int(row["QID"], 16))
        if key not in index:
            index[key] = row

    resolved = []
    seen_fids = set()
    seen_store_off = set()
    for spec in CURATED_FIELDS:
        fid = spec["fid"]
        assert fid not in seen_fids, f"Duplicate FID {fid}"
        seen_fids.add(fid)

        store = spec["store"]
        store_enum, exp_bytes, exp_varstore_id = STORE_SPECS[store]
        key = (store, spec["offset"], spec["qid"])
        assert key in index, f"IFR entry not found in CSV for {fid}: {store} +0x{spec['offset']:X} QID=0x{spec['qid']:X}"
        row = index[key]

        # Enforce exact store scope & GUID invariants from CSV.
        assert row["GUID"].upper() == EXPECTED_GUID, f"GUID mismatch for {fid}: {row['GUID']}"
        assert int(row["StoreBytes"], 16) == exp_bytes, f"StoreBytes mismatch for {fid}: {row['StoreBytes']}"
        assert int(row["StoreID"], 16) == exp_varstore_id, f"StoreID mismatch for {fid}: {row['StoreID']}"

        # Prevent accidental duplicate coverage of the same (store, offset).
        so_key = (store, spec["offset"])
        assert so_key not in seen_store_off, f"Duplicate (store, offset) for {fid}: {so_key}"
        seen_store_off.add(so_key)

        bits = int(row["Bits"])
        assert bits in (8, 16, 32), f"Unsupported bit width {bits} for {fid}"
        byte_width = bits // 8
        assert spec["offset"] + byte_width <= exp_bytes, f"Field out of store bounds for {fid}"

        op_str = row["Op"].strip()
        if op_str == "OneOf":
            op_enum = "T5810_IFR_OP_ONE_OF"
        elif op_str == "Numeric":
            op_enum = "T5810_IFR_OP_NUMERIC"
        elif op_str == "CheckBox":
            op_enum = "T5810_IFR_OP_CHECKBOX"
        else:
            raise AssertionError(f"Unexpected Op {op_str!r} for {fid}")

        if op_str == "CheckBox":
            ifr_min = parse_hex_opt(row["Min"], 0)
            ifr_max = parse_hex_opt(row["Max"], 1)
            ifr_step = parse_hex_opt(row["Step"], 1)
        else:
            ifr_min = parse_hex_opt(row["Min"], 0)
            ifr_max = parse_hex_opt(row["Max"], (1 << bits) - 1)
            ifr_step = parse_hex_opt(row["Step"], 0)

        if spec["safe_range"] is not None:
            safe_min, safe_max = spec["safe_range"]
            assert safe_min >= ifr_min and safe_max <= ifr_max, (
                f"Safe range [{safe_min}, {safe_max}] exceeds IFR bounds [{ifr_min}, {ifr_max}] for {fid}"
            )
        else:
            safe_min, safe_max = ifr_min, ifr_max

        prompt = row["Prompt"].strip() or f"Unnamed_QID_0x{spec['qid']:X}"
        resolved.append({
            **spec,
            "store_enum": store_enum,
            "varstore_id": exp_varstore_id,
            "op_enum": op_enum,
            "bits": bits,
            "byte_width": byte_width,
            "ifr_min": ifr_min,
            "ifr_max": ifr_max,
            "ifr_step": ifr_step,
            "safe_min": safe_min,
            "safe_max": safe_max,
            "prompt": LABELS.get(spec["offset"], prompt) if store == "IntelSetup" else prompt,
        })

    # Verify dependency targets refer to valid FIDs.
    for item in resolved:
        if item["dep"] is not None:
            _, dep_fid, _ = item["dep"]
            assert dep_fid in seen_fids, f"Unknown dependency target {dep_fid} in {item['fid']}"

    OUT_PATH.parent.mkdir(parents=True, exist_ok=True)
    lines: list[str] = []
    lines.append("/** @file")
    lines.append("  AUTO-GENERATED by build/p2v2/gen_profile.py — DO NOT HAND-EDIT.")
    lines.append("")
    lines.append("  Source: build/phase0-A34-v01/IFR-questions.csv")
    lines.append(f"  Source SHA-256: {csv_sha256}")
    lines.append(f"  Curated Controls: {len(resolved)} fields across IntelSetup (0x165E B) and Setup (0x03F1 B)")
    lines.append("**/")
    lines.append("")
    lines.append("#ifndef T5810_BOARD_PROFILE_H_")
    lines.append("#define T5810_BOARD_PROFILE_H_")
    lines.append("")
    lines.append("#include <Uefi.h>")
    lines.append("")
    lines.append("// Dell Precision T5810 A34 principal Setup VarStore constants.")
    lines.append("#define T5810_SETUP_VARSTORE_GUID_INIT \\")
    lines.append("  { 0xEC87D643, 0xEBA4, 0x4BB5, { 0xA1, 0xE5, 0x3F, 0x3E, 0x36, 0xB2, 0x0D, 0xA9 } }")
    lines.append("")
    lines.append("#define T5810_INTEL_SETUP_NAME         L\"IntelSetup\"")
    lines.append("#define T5810_INTEL_SETUP_SIZE         0x165EU  // 5726 bytes (Platform VarStoreId 0x1)")
    lines.append("#define T5810_INTEL_SETUP_VARSTORE_ID  0x0001U")
    lines.append("")
    lines.append("#define T5810_SETUP_NAME               L\"Setup\"")
    lines.append("#define T5810_SETUP_SIZE               0x03F1U  // 1009 bytes (SetupPrep VarStoreId 0x2)")
    lines.append("#define T5810_SETUP_VARSTORE_ID        0x0002U")
    lines.append("")
    lines.append("typedef enum {")
    lines.append("  T5810_STORE_INTEL_SETUP = 0,")
    lines.append("  T5810_STORE_SETUP       = 1,")
    lines.append("  T5810_STORE_COUNT       = 2")
    lines.append("} T5810_STORE_ID;")
    lines.append("")
    lines.append("typedef enum {")
    lines.append("  T5810_CAT_CPU_OC = 0,")
    lines.append("  T5810_CAT_POWER_CURRENT,")
    lines.append("  T5810_CAT_FIVR_VOLTAGE,")
    lines.append("  T5810_CAT_MEMORY_ECC,")
    lines.append("  T5810_CAT_PCIE_MMIO_REBAR,")
    lines.append("  T5810_CAT_COUNT")
    lines.append("} T5810_CATEGORY;")
    lines.append("")
    lines.append("typedef enum {")
    lines.append("  T5810_IFR_OP_ONE_OF = 0,")
    lines.append("  T5810_IFR_OP_NUMERIC,")
    lines.append("  T5810_IFR_OP_CHECKBOX")
    lines.append("} T5810_IFR_OP;")
    lines.append("")
    lines.append("typedef enum {")
    lines.append("  T5810_DEP_NONE = 0,")
    lines.append("  T5810_DEP_REQUIRES_EQ,")
    lines.append("  T5810_DEP_REQUIRES_NEQ,")
    lines.append("  T5810_DEP_UI_GRAYED_WHEN_EQ,")
    lines.append("  T5810_DEP_PREFIX_PAIR")
    lines.append("} T5810_DEP_TYPE;")
    lines.append("")
    lines.append("// Field policy and safety flags.")
    lines.append("#define T5810_FFLAG_NONE                   0x00000000U")
    lines.append("#define T5810_FFLAG_INVERTED_POLARITY      0x00000001U  // C75 (+1271h): 0=Lock On, 1=Lock Off")
    lines.append("#define T5810_FFLAG_UNVERIFIED_ENCODING    0x00000002U  // Requires hardware/PEI confirmation")
    lines.append("#define T5810_FFLAG_VOLTAGE_CLAMPED        0x00000004U  // Enforce SafeMin..SafeMax hard clamp")
    lines.append("#define T5810_FFLAG_PRE_DXE_MRC_RISK       0x00000008U  // Locked behind pre-DXE recovery gate")
    lines.append("#define T5810_FFLAG_XEON_HEDT_GATING       0x00000010U  // CB2 0x0800 unlimited is HEDT-only")
    lines.append("#define T5810_FFLAG_REQUIRES_UNLOCKED_CPU  0x00000020U  // Requires unlocked CPU / OC bins > 0")
    lines.append("#define T5810_FFLAG_V3_TBU_CONDITIONAL     0x00000040U  // Allowed on unlocked CPU or Haswell-EP v3")
    lines.append("#define T5810_FFLAG_ECC_CAP_GATED          0x00000080U  // Gated by live CAPID/SPD ECC support")
    lines.append("#define T5810_FFLAG_XMP_CAP_GATED          0x00000100U  // Gated by live SPD XMP 2.0 support")
    lines.append("#define T5810_FFLAG_REBAR_MMIO_RELATED     0x00000200U  // Part of 64-bit MMIO / ReBAR chain")
    lines.append("#define T5810_FFLAG_READONLY_UI_GATE       0x00000400U  // Firmware-populated UI gate (do not mutate)")
    lines.append("")
    lines.append("typedef enum {")
    for idx, item in enumerate(resolved):
        lines.append(f"  {item['fid']} = {idx},")
    lines.append(f"  T5810_FID_COUNT = {len(resolved)},")
    lines.append("  T5810_FID_NONE  = 0xFFFF")
    lines.append("} T5810_FIELD_ID;")
    lines.append("")
    lines.append("typedef struct {")
    lines.append("  UINT32       Value;")
    lines.append("  CONST CHAR8  *Label;")
    lines.append("} T5810_ENUM_OPTION;")
    lines.append("")
    lines.append("typedef struct {")
    lines.append("  T5810_FIELD_ID           Id;")
    lines.append("  T5810_STORE_ID           Store;")
    lines.append("  UINT16                   VarStoreId;")
    lines.append("  T5810_CATEGORY           Category;")
    lines.append("  T5810_IFR_OP             Op;")
    lines.append("  UINT16                   QuestionId;")
    lines.append("  UINT16                   Offset;")
    lines.append("  UINT8                    BitWidth;")
    lines.append("  UINT8                    ByteWidth;")
    lines.append("  UINT32                   IfrMin;")
    lines.append("  UINT32                   IfrMax;")
    lines.append("  UINT32                   IfrStep;")
    lines.append("  UINT32                   SafeMin;")
    lines.append("  UINT32                   SafeMax;")
    lines.append("  UINT32                   Flags;")
    lines.append("  BOOLEAN                  RequiresHardwareValidation;")
    lines.append("  T5810_DEP_TYPE           DepType;")
    lines.append("  T5810_FIELD_ID           DepFieldId;")
    lines.append("  UINT32                   DepValue;")
    lines.append("  UINT8                    ScaleNum;")
    lines.append("  UINT8                    ScaleDen;")
    lines.append("  CONST CHAR8              *Unit;")
    lines.append("  CONST CHAR8              *Prompt;")
    lines.append("  CONST CHAR8              *Notes;")
    lines.append("  CONST T5810_ENUM_OPTION  *EnumOptions;")
    lines.append("  UINT8                    EnumOptionCount;")
    lines.append("} T5810_FIELD_DESC;")
    lines.append("")

    lines.append("extern CONST T5810_FIELD_DESC  gT5810BoardProfile[T5810_FID_COUNT];")
    lines.append("")
    lines.append("#ifdef T5810_BOARD_PROFILE_DEFINE_TABLES")
    lines.append("")
    for ename, opts in ENUM_TABLES.items():
        lines.append(f"STATIC CONST T5810_ENUM_OPTION  gT5810Enum_{ename}[] = {{")
        for val, lbl in opts:
            lines.append(f'  {{ {val}U, "{c_escape(lbl)}" }},')
        lines.append("};")
        lines.append("")

    lines.append("CONST T5810_FIELD_DESC  gT5810BoardProfile[T5810_FID_COUNT] = {")
    for item in resolved:
        flags_expr = " | ".join(item["flags"]) if item["flags"] else "T5810_FFLAG_NONE"
        if item["dep"] is not None:
            dep_type, dep_fid, dep_val = item["dep"]
        else:
            dep_type, dep_fid, dep_val = "T5810_DEP_NONE", "T5810_FID_NONE", 0
        if item["enum_name"] is not None:
            e_ptr = f"gT5810Enum_{item['enum_name']}"
            e_cnt = len(ENUM_TABLES[item["enum_name"]])
        else:
            e_ptr = "NULL"
            e_cnt = 0
        s_num, s_den = item["scale"]
        lines.append("  {")
        lines.append(f"    {item['fid']}, {item['store_enum']}, 0x{item['varstore_id']:04X}U, {item['category']}, {item['op_enum']},")
        lines.append(
            f"    0x{item['qid']:04X}U, 0x{item['offset']:04X}U, {item['bits']}U, {item['byte_width']}U, "
            f"0x{item['ifr_min']:X}U, 0x{item['ifr_max']:X}U, 0x{item['ifr_step']:X}U, "
            f"0x{item['safe_min']:X}U, 0x{item['safe_max']:X}U,"
        )
        lines.append(f"    {flags_expr}, TRUE,")
        lines.append(f"    {dep_type}, {dep_fid}, {dep_val}U, {s_num}U, {s_den}U, \"{c_escape(item['unit'])}\",")
        lines.append(f"    \"{c_escape(item['prompt'])}\",")
        lines.append(f"    \"{c_escape(item['note'])}\",")
        lines.append(f"    {e_ptr}, {e_cnt}U")
        lines.append("  },")
    lines.append("};")
    lines.append("")
    lines.append("#endif // T5810_BOARD_PROFILE_DEFINE_TABLES")
    lines.append("")
    lines.append("#endif // T5810_BOARD_PROFILE_H_")
    lines.append("")

    OUT_PATH.write_text("\n".join(lines), encoding="utf-8", newline="\n")
    print(f"Generated {OUT_PATH} ({len(resolved)} controls, CSV sha256={csv_sha256[:16]}...)")


if __name__ == "__main__":
    main()
