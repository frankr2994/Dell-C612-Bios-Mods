"""Audit the exact Stage 5A publication boundary without printing owner data."""
import re
import subprocess
import sys

from spec import BOARDS, HERE, ROOT, require

PKG = HERE.relative_to(ROOT).as_posix()
PACKAGE_FILES = (
    ".gitattributes", "README.md", "HARDWARE-BRINGUP.md", "T7810-NoTBU-Verification.md",
    "SHA256SUMS.txt", "spec.py", "assemble.py", "verify.py", "test_verify.py", "privacy.py",
)
SHARED = {".gitignore", "AGENTS.md", "handoff.md"}
IGNORE = ("out/probe.txt", "work/raw.report.txt", "probe.bin", "probe.rom", "probe.fd",
          "probe.ffs", "probe.fv", "probe.efi")
IDENTIFIER = re.compile(
    rb"\b[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}\b|"
    rb"\b(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}\b|"
    rb"\b(?:[Ss]ervice[ -]?[Tt]ag|[Aa]sset[ -]?[Tt]ag)\s*[:=]\s*[A-Z0-9]{5,15}\b"
)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def names(blob):
    return {value for value in blob.decode("utf-8").split("\0") if value}


def local_markers():
    # Compare observable values without exporting them. Keep parsing local.
    markers = set()
    for board in BOARDS.values():
        path = ROOT / board.spi
        if not path.is_file():
            continue
        raw = path.read_bytes()
        mac = raw[0x11000:0x11006]
        if len(mac) == 6 and mac not in (bytes(6), b"\xff"*6):
            markers.update((mac.hex().encode(), mac.hex("-").encode(), mac.hex(":").encode()))
        for value in re.findall(rb"\b[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}\b", raw[0x800000:0x8B0000]):
            markers.add(value.lower())
    return markers


def check():
    package = {f"{PKG}/{path}" for path in PACKAGE_FILES}
    allowed = package | SHARED
    staged = names(git("diff", "--cached", "--name-only", "-z"))
    require(staged <= allowed, "Unexpected staged paths")
    visible = names(git("ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", PKG))
    require(visible == package, "Unexpected or missing publishable package files")
    require(not git("ls-files", "-z", "--", "Dell", f"{PKG}/out", f"{PKG}/work",
                    "docs/firmware/ec-fan-control-audit.md"), "Private path tracked")
    for item in IGNORE:
        subprocess.run(["git", "check-ignore", "-q", "--", f"{PKG}/{item}"], cwd=ROOT, check=True)
    markers = local_markers()
    for name in sorted(package | staged):
        raw = git("show", ":" + name) if name in staged else (ROOT / name).read_bytes()
        raw.decode("utf-8")
        require(b"\0" not in raw and not IDENTIFIER.search(raw) and
                all(token not in raw.lower() for token in markers), "Private content pattern: " + name)
        if name in package:
            require(b"\r" not in raw, "Expected LF text: " + name)
    subprocess.run(["git", "diff", "--cached", "--check"], cwd=ROOT, check=True)
    print(f"PASS publication audit ({len(staged)} staged paths). Private images/artifacts excluded.")


if __name__ == "__main__":
    try:
        check()
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
