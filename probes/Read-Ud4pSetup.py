"""Read only the UD4P Setup and IntelSetup runtime variables on Windows.

Run in an elevated console from the repo root. No AMI tool or driver needed.
The binary captures are private. They may contain machine-specific data.
"""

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


def capture():
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    enable_read_access(kernel, ct.WinDLL("advapi32", use_last_error=True))
    read = kernel.GetFirmwareEnvironmentVariableExW
    read.argtypes = [wt.LPCWSTR, wt.LPCWSTR, wt.LPVOID, wt.DWORD, ct.POINTER(wt.DWORD)]
    read.restype = wt.DWORD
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
    if sys.platform != "win32":
        sys.exit("This collector requires Windows.")
    try:
        capture()
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
