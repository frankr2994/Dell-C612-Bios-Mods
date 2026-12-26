"""Read the UD4P Setup and IntelSetup runtime variables on Windows.

Run in an elevated console from the repo root. No AMI tool or driver needed.
The binary captures are private. They may contain machine-specific data.
Use --rebar-status for a separate, print-only query of three driver variables.
"""

import argparse
import ctypes as ct
from ctypes import wintypes as wt
from datetime import datetime
from pathlib import Path
import sys

GUID = "{EC87D643-EBA4-4BB5-A1E5-3F3E36B20DA9}"
STORES = {"Setup": 0x4EC, "IntelSetup": 0x17CD}


class Luid(ct.Structure):
    _fields_ = [("low", wt.DWORD), ("high", wt.LONG)]


class TokenPrivileges(ct.Structure):
    _fields_ = [("count", wt.DWORD), ("luid", Luid), ("attributes", wt.DWORD)]


def enable_read_access(kernel, security):
    """Enable SeSystemEnvironmentPrivilege in this short-lived process only."""
    kernel.GetCurrentProcess.restype = wt.HANDLE
    kernel.CloseHandle.argtypes = [wt.HANDLE]
    security.OpenProcessToken.argtypes = [wt.HANDLE, wt.DWORD, ct.POINTER(wt.HANDLE)]
    security.LookupPrivilegeValueW.argtypes = [wt.LPCWSTR, wt.LPCWSTR, ct.POINTER(Luid)]
    security.AdjustTokenPrivileges.argtypes = [
        wt.HANDLE, wt.BOOL, ct.POINTER(TokenPrivileges), wt.DWORD, wt.LPVOID, wt.LPVOID
    ]
    token = wt.HANDLE()
    if not security.OpenProcessToken(kernel.GetCurrentProcess(), 0x20, ct.byref(token)):
        raise ct.WinError(ct.get_last_error())
    try:
        privileges = TokenPrivileges(1, Luid(), 2)  # SE_PRIVILEGE_ENABLED
        if not security.LookupPrivilegeValueW(None, "SeSystemEnvironmentPrivilege",
                                             ct.byref(privileges.luid)):
            raise ct.WinError(ct.get_last_error())
        ct.set_last_error(0)
        if not security.AdjustTokenPrivileges(token, False, ct.byref(privileges),
                                              0, None, None) or ct.get_last_error():
            raise ct.WinError(ct.get_last_error())
    finally:
        kernel.CloseHandle(token)


def firmware_reader():
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    enable_read_access(kernel, ct.WinDLL("advapi32", use_last_error=True))
    read = kernel.GetFirmwareEnvironmentVariableExW
    read.argtypes = [wt.LPCWSTR, wt.LPCWSTR, wt.LPVOID, wt.DWORD, ct.POINTER(wt.DWORD)]
    read.restype = wt.DWORD
    return read


def describe_rebar(name, raw):
    """Decode only the public fields of the two driver versions in F23f."""
    if name == "ReBarState" and len(raw) == 1:
        return f"maximum selector {raw[0]}"
    if name == "NvStrapsReBarStatus" and len(raw) == 8:
        return f"status {int.from_bytes(raw[:4], 'little')}, error {raw[4]}, site {raw[5]}"
    if name == "NvStrapsReBar" and len(raw) >= 14:
        # v0.4 serializes three counted arrays after an 11-byte header.
        pos = 11
        selectors = raw[pos]
        for maximum, width in ((8, 10), (8, 24), (10, 7)):
            if pos >= len(raw) or raw[pos] > maximum:
                return "unrecognized layout"
            pos += 1 + raw[pos] * width
        if pos == len(raw):
            return (f"PCI selector {raw[0]}, global mode {raw[1] & 3}, "
                    f"GPU selectors {selectors} (v0.4 layout)")
    return "unrecognized layout"


def rebar_status():
    """Report only selectors and driver status. Omit device addresses and topology."""
    read = firmware_reader()
    nv_guid = "{E3EE4A27-E2A2-4435-BBA3-184CCAD935A8}"
    for name, guid in (
        ("ReBarState", "{A3C5B77A-C88F-4A93-BF1C-4A92A32C65CE}"),
        ("NvStrapsReBar", nv_guid),
        ("NvStrapsReBarStatus", nv_guid),
    ):
        buf = ct.create_string_buffer(4096)
        attrs = wt.DWORD()
        length = read(name, guid, buf, len(buf), ct.byref(attrs))
        if not length:
            error = ct.get_last_error()
            if error == 203:  # ERROR_ENVVAR_NOT_FOUND
                print(f"{name} absent at runtime")
                continue
            raise OSError(f"{name} read failed. {ct.WinError(error)}")
        summary = describe_rebar(name, buf.raw[:length])
        print(f"{name} {length} bytes, attributes {attrs.value:#x}, {summary}")


def capture():
    read = firmware_reader()
    stores = {}
    for name, size in STORES.items():
        buf = ct.create_string_buffer(65536)
        attrs = wt.DWORD()
        length = read(name, GUID, buf, len(buf), ct.byref(attrs))
        if not length:
            raise OSError(f"{name} read failed. {ct.WinError(ct.get_last_error())}")
        if length != size:
            raise ValueError(f"{name} has {length:#x} bytes, expected {size:#x}")
        stores[name] = buf.raw[:length]
        print(f"{name} {length:#x} bytes, attributes {attrs.value:#x}")

    dest = Path("BiosFiles") / ("UD4P-NVRAM-" + datetime.now().strftime("%Y%m%d-%H%M%S"))
    dest.mkdir(parents=True, exist_ok=False)
    for name, data in stores.items():
        with (dest / (name + ".bin")).open("xb") as out:
            out.write(data)
    print(f"Private capture saved under {dest}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rebar-status", action="store_true",
                        help="only print the two ReBAR drivers' runtime state, save no dump")
    args = parser.parse_args()
    if sys.platform != "win32":
        sys.exit("This collector requires Windows.")
    try:
        if args.rebar_status:
            rebar_status()
        else:
            capture()
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
