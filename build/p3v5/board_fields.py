"""Extend the frozen A34 0x0202 GUI profile without changing the DXE wire format."""
import csv
import hashlib
from pathlib import Path
import shutil
import sys

HERE = Path(__file__).resolve().parent
BASE = HERE.parent / "p2v2"
sys.path.insert(0, str(BASE))
import gen_profile as profile

if not __debug__:
    raise RuntimeError("The A34 generator requires assertions")

# These are Dell value encodings. In particular, Gen3 is zero and Auto is 3.
profile.ENUM_TABLES.update({
    "FanPolicy": [(0, "Auto"), (2, "Low")],
    "Sleep": [(0, "Disabled"), (2, "S5 only"), (4, "S4 and S5")],
    "AfterLoss": [(0, "Power Off"), (1, "Power On"), (2, "Last Power State")],
    "WakeLan": [(0, "Disabled"), (5, "LAN Only"), (7, "LAN with PXE Boot")],
    "PkgIdle": [(0, "C0/C1"), (1, "C2"), (2, "C6 (non-retention)"), (3, "C6 (retention)")],
    "EpbMode": [(0, "Enabled"), (1, "Disabled")],
    "Bias": [(0, "Performance"), (7, "Balanced Performance"), (8, "Balanced Power"), (15, "Power")],
    "BootType": [(0, "Legacy"), (1, "UEFI")],
    "Fast": [(0, "Minimal"), (1, "Thorough"), (2, "Auto")],
    "Delay": [(0, "0 seconds"), (5, "5 seconds"), (10, "10 seconds")],
    "Nic": [(0, "Disabled"), (1, "Enabled"), (2, "Enabled with PXE")],
    "Sata": [(255, "Disabled"), (0, "ATA"), (1, "AHCI"), (2, "RAID On")],
    "Serial": [(0, "Disabled"), (2, "COM1"), (3, "COM2"), (4, "COM3"), (5, "COM4")],
    "DellSpeed": [(3, "Auto"), (1, "Gen1"), (2, "Gen2"), (0, "Gen3")],
    "DellAspm": [(4, "Auto"), (0, "Disabled"), (2, "L1 only")],
    "PowerTech": [(0, "Disabled"), (1, "Energy Efficient"), (2, "Custom")],
    "Training": [(2, "Auto"), (0, "Disabled"), (1, "Enabled")],
    "ChannelWays": [(0, "Auto")] + [(n, f"{n}-way") for n in (1, 2, 3, 4)],
    "RankWays": [(0, "Auto")] + [(n, f"{n}-way") for n in (1, 2, 4, 8)],
    "DdrRate": [(0, "Auto")] + [(i, f"{v} MT/s") for i, v in enumerate(
        (800, 1000, 1067, 1200, 1333, 1400, 1600, 1800, 1867, 2000, 2133, 2200,
         2400, 2600, 2667, 2800, 2933, 3000, 3200), 1)],
})

# ID, question, byte offset and option table. The pinned CSV supplies widths and bounds.
GROUPS = [
    ("POWER_CURRENT", "Setup", [
        ("FAN_MODE", 0x255, 0x18C, "FanPolicy"), ("FAN_LEVEL", 0x256, 0x3EE, None),
        ("SPEEDSTEP", 0x23B, 0x177), ("IDLE", 0x23C, 0x178),
        ("DEEP_SLEEP", 0x254, 0x27C, "Sleep"), ("WAKE_AC", 0x257, 0x185),
        ("AC_RECOVERY", 0x258, 0x186, "AfterLoss"), ("WAKE_USB", 0x259, 0x18D),
        ("WAKE_LAN", 0x25B, 0x18E, "WakeLan"),
    ]),
    ("POWER_CURRENT", "IntelSetup", [
        ("POWER_TECH", 0x2800, 0x11F4, "PowerTech"), ("C1E", 0xC93, 0x6D),
        ("PKG_LIMIT", 0xC90, 0x69, "PkgIdle"), ("EFFICIENT_P", 0xC71, 0x126D),
        ("EPB_MODE", 0xCA1, 0x1236, "EpbMode"), ("EPB", 0xCA2, 0x14A0, "Bias"),
    ]),
    ("CPU_OC", "Setup", [
        ("HT", 0x23F, 0x282), ("PREFETCH", 0x246, 0x28E), ("CACHELINE", 0x247, 0x28F),
        ("VT", 0x216, 0x27F), ("NUMA", 0x240, 0x17B),
    ]),
    ("CPU_OC", "IntelSetup", [("VTD", 0x2AA, 0x2E5), ("IR", 0x2AC, 0x2E6)]),
    ("PCIE_MMIO_REBAR", "Setup", [
        ("LINK", 0x207, 0x5F, "DellSpeed"), ("ASPM", 0x206, 0x5E, "DellAspm"),
        ("NIC", 0x288, 0x236, "Nic"), ("SATA", 0x292, 0x1B3, "Sata"),
        ("SMART", 0x299, 0x206), ("USB_BOOT", 0x28C, 0x208), ("USB_INT", 0x28D, 0x1FC),
        ("USB_FRONT", 0x28E, 0x209), ("XHCI", 0x28F, 0x20A), ("USB_REAR", 0x290, 0x20B),
        ("AUDIO", 0x2A4, 0x28C), ("SERIAL", 0x291, 0x1F6, "Serial"),
        ("PCI", 0x29A, 0x204), ("HDD0", 0x293, 0x21F), ("HDD1", 0x294, 0x220),
        ("HDD2", 0x295, 0x221), ("HDD3", 0x296, 0x222), ("ODD0", 0x297, 0x223),
        ("ODD1", 0x298, 0x224),
    ]),
    ("CPU_OC", "Setup", [
        ("BOOT_TYPE", 0x215, 0xDB, "BootType"), ("CSM", 0x2743, 0x54),
        ("LEGACY_ROM", 0x25E, 0x25C), ("FAST_BOOT", 0x2A7, 0x23E, "Fast"),
        ("POST_DELAY", 0x2A8, 0x23F, "Delay"), ("NUMLOCK", 0x2A5, 0x0),
    ]),
    ("MEMORY_ECC", "IntelSetup", [
        ("CHANNEL_WAYS", 0xBCE, 0x109C, "ChannelWays"), ("RANK_WAYS", 0xBCF, 0x109D, "RankWays"),
        ("PATROL", 0xBDC, 0x105E), ("DEMAND", 0xBDE, 0x1060), ("MEM_POWER", 0xBE3, 0x105B),
        ("RX_CTLE", 0xB9A, 0x1607, "Training"), ("IMODE", 0xB9C, 0x10CE, "Training"),
        ("EARLY_CMD", 0xB9D, 0x10CB, "Training"), ("EARLY_CTL", 0xB9E, 0x10CC, "Training"),
        ("CLOCK_TRAINING", 0xB9F, 0x10C7, "Training"), ("DUTY_TRAINING", 0xBA2, 0x10D0, "Training"),
    ]),
]


def voltage_fields():
    # Both consumers use the actual Setup field bounds. Keep dependencies,
    # CPU eligibility and the pre-DXE memory recovery gate intact.
    seen = set()
    for field in profile.CURATED_FIELDS:
        if "T5810_FFLAG_VOLTAGE_CLAMPED" not in field["flags"]:
            continue
        field["flags"].remove("T5810_FFLAG_VOLTAGE_CLAMPED")
        field["safe_range"] = None
        seen.add(field["qid"])
        field["note"] = {
            0xD33: "Core offset magnitude. Sign at +14DBh.",
            0xD35: "VCCU offset magnitude. Sign at +1646h.",
            0xD3D: "Ring offset magnitude. Sign at +1516h.",
            0xD3F: "Uncore offset magnitude. Sign at +151Bh.",
            0xD41: "VCCIO DAC index. Hardware calibration unverified.",
            0xD43: "SVID VCCin override. Zero selects Auto.",
            0xD44: "VCCin VID in 5 mV steps.",
            0xBBE: "DDR4 VDDQ in 10 mV steps. Zero selects Auto.",
        }.get(field["qid"], "Zero selects Auto.") + " A34 field range only. Verify on hardware."
    assert seen == {0xD31, 0xD32, 0xD33, 0xD35, 0xD3B, 0xD3C, 0xD3D, 0xD3F, 0xD41, 0xD43, 0xD44, 0xBBE}


def voltage_profile(dest):
    # Adapt only the private copy of ConfigLib. Preserve p2v2 and the 240-byte ABI.
    header = dest / "Include/T5810ModConfig.h"
    source = dest / "Lib/ModConfig.c"
    text = header.read_text(encoding="utf-8")
    first = text.index("// Hard safety clamps")
    last = text.index("#define T5810_MAX_PL1_WATTS", first)
    text = text[:first] + (HERE / "FivrEncoding.h").read_text(encoding="utf-8") + "\n" + text[last:]
    text = text.replace("hard voltage safety clamps", "voltage encoding checks")
    text = text.replace("Signed mV, hard clamped [-150, +150]", "Signed mV, S11.0.10")
    for limit in ("1350", "1300"):
        text = text.replace("0=Adaptive, else <= " + limit + " mV", "0=Adaptive, else U12.2.10 target in mV")
    for old, new in [
        ("UINT8   CoreMaxOcRatio;          // 0=Auto, else <= 50",
         "UINT8   CoreMaxOcRatio;          // 0=Auto, else <= 80"),
        ("UINT8   Reserved[3];",
         "UINT16  SvidVccinOverrideMv;     // 0=Auto, else U12.2.10 target in mV\n  UINT8   Reserved[1];"),
    ]:
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    header.write_text(text, encoding="utf-8", newline="\n")
    text = source.read_text(encoding="utf-8")
    for old, new in [
        ("hard voltage/power/current clamp enforcement", "voltage encoding and power/current validation"),
        ("Hard signed FIVR offset clamps: [-150 mV, +150 mV].", "Check signed offset encoding before narrowing."),
        ("exceeds hard safety clamp (-150..+150 mV)", "cannot be encoded in 11 signed bits"),
        ("exceeds hard safety clamp (1350 mV)", "cannot be encoded in 12 bits"),
        ("exceeds hard safety clamp (1300 mV)", "cannot be encoded in 12 bits"),
        (
            '  if (Profile->ClrVoltOverrideMv > T5810_MAX_CLR_OVERRIDE_MV) {\n'
            '    if (RejectReason != NULL) {\n'
            '      *RejectReason = "CLR/Ring voltage override cannot be encoded in 12 bits";\n'
            '    }\n'
            '    return EFI_INVALID_PARAMETER;\n'
            '  }',
            '  if (Profile->ClrVoltOverrideMv > T5810_MAX_CLR_OVERRIDE_MV) {\n'
            '    if (RejectReason != NULL) {\n'
            '      *RejectReason = "CLR/Ring voltage override cannot be encoded in 12 bits";\n'
            '    }\n'
            '    return EFI_INVALID_PARAMETER;\n'
            '  }\n\n'
            '  if (Profile->SvidVccinOverrideMv > T5810_MAX_FIVR_TARGET_MV) {\n'
            '    if (RejectReason != NULL) {\n'
            '      *RejectReason = "SVID VCCIN override cannot be encoded in 12 bits";\n'
            '    }\n'
            '    return EFI_INVALID_PARAMETER;\n'
            '  }',
        ),
        ("if (Profile->CoreMaxOcRatio > 50U || Profile->ClrMaxOcRatio > 42U)",
         "if (Profile->CoreMaxOcRatio > 80U || Profile->ClrMaxOcRatio > 42U)"),
        (
            "Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U ||\n"
            "          Profile->CoreOffsetMv != 0 || Profile->ClrOffsetMv != 0)",
            "Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U ||\n"
            "          Profile->SvidVccinOverrideMv != 0U ||\n"
            "          Profile->CoreOffsetMv != 0 || Profile->ClrOffsetMv != 0)",
        ),
        (
            "Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U)",
            "Profile->CoreVoltOverrideMv != 0U || Profile->ClrVoltOverrideMv != 0U ||\n"
            "          Profile->SvidVccinOverrideMv != 0U)",
        ),
        (
            '    if (Profile->ReBarEnabled != 0U && !Caps->ReBarDeviceDetected) {\n'
            '      if (RejectReason != NULL) {\n'
            '        *RejectReason = "ReBAR requested but no PCIe ExtCap 0x0015 device detected";\n'
            '      }\n'
            '      return EFI_UNSUPPORTED;\n'
            '    }',
            '    // ReBAR hardware presence is evaluated independently by ReBarHook.c and GUI save\n'
            '    // checks so pre-enumeration absence never blocks CPU overclocking.',
        ),
    ]:
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    source.write_text(text, encoding="utf-8", newline="\n")


def generate():
    data = profile.CSV_PATH.read_bytes().replace(b"\r\n", b"\n")
    pin = "d9a47f168297eb5aa2f3670e65d52d1747ad2921d5513cff1244890f487854dd"
    assert any(hashlib.sha256(raw).hexdigest() == pin for raw in (data, data.replace(b"\n", b"\r\n")))
    rows = list(csv.DictReader(data.decode("utf-8-sig").splitlines()))
    assert len(profile.CURATED_FIELDS) == 150
    voltage_fields()
    rate, = [f for f in profile.CURATED_FIELDS if f["fid"] == "T5810_FID_MEMORY_FREQUENCY"]
    assert rate["qid"] == 0xBBD and rate["offset"] == 0x10E3
    rate["enum_name"] = "DdrRate"
    for category, store, fields in GROUPS:
        for key, qid, off, *options in fields:
            enum = options[0] if options else "DisableEnable"
            r, = [r for r in rows if r["Name"] == store and int(r["QID"], 16) == qid and int(r["Offset"], 16) == off]
            assert int(r["Bits"]) == 8, key
            if enum:
                lo, hi = int(r["Min"] or "0", 0), int(r["Max"] or "1", 0)
                assert all(lo <= v <= hi for v, _ in profile.ENUM_TABLES[enum]), key
            flags = ["T5810_FFLAG_PRE_DXE_MRC_RISK"] if category == "MEMORY_ECC" else []
            profile.CURATED_FIELDS.append(profile.f("T5810_FID_EXT_" + key, store, off, qid,
                "T5810_CAT_" + category, flags=flags, enum_name=enum,
                note="A34 setting. Verify effective policy after reboot."))
    dest = HERE / "generated/ConfigLib"
    shutil.copytree(BASE / "ConfigLib", dest, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("Test", "T5810BoardProfile.h"))
    voltage_profile(dest)
    profile.OUT_PATH = dest / "Include/T5810BoardProfile.h"
    profile.main()


if __name__ == "__main__":
    generate()
