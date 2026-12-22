"""Verify the diagnostics publication boundary and source/EFI manifests."""
import argparse
import hashlib
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
PACKAGES = tuple(f"build/c612-p{phase}v2" for phase in (2, 3, 4))
SHARED = {".gitignore", "AGENTS.md", "handoff.md"}
TEXT = {".c", ".cmd", ".dec", ".dsc", ".h", ".in", ".inf", ".md", ".nasm", ".py"}
IDENTIFIER = re.compile(
    rb"\b[A-Z0-9]{5}(?:-[A-Z0-9]{5}){4}\b|"
    rb"\b(?:[0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}\b|"
    rb"\b(?:[Ss]ervice[ -]?[Tt]ag|[Aa]sset[ -]?[Tt]ag)\s*[:=]\s*[A-Z0-9]{5,15}\b"
)


def git(*args):
    return subprocess.check_output(["git", *args], cwd=ROOT)


def paths(raw):
    return set(raw.decode("utf-8").rstrip("\0").split("\0")) - {""}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def text_file(name, data):
    data.decode("utf-8")
    require(not re.search(rb"[\x00-\x08\x0b\x0c\x0e-\x1f]", data), f"Binary content in {name}")
    require(b"\r" not in data and data.endswith(b"\n"), f"Expected LF text in {name}")
    require(not IDENTIFIER.search(data), f"Private identifier pattern in {name}")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def check(create, local, check_staged):
    staged = paths(git("diff", "--cached", "--name-only", "-z"))
    allowed = set(SHARED)
    for package in PACKAGES:
        prefix = package + "/"
        root = ROOT / package
        source = {p.removeprefix(prefix) for p in paths(
            git("ls-files", "-z", "--cached", "--others", "--exclude-standard", "--", package)
        )} - {"SHA256SUMS.txt"}
        payloads = {p.relative_to(root).as_posix() for p in root.glob("bin/**/*.efi")}
        for name in source:
            require(name == ".gitattributes" or Path(name).suffix in TEXT, f"Unexpected source file {package}/{name}")
            text_file(prefix + name, (root / name).read_bytes())
        manifest = root / "SHA256SUMS.txt"
        if create:
            require(payloads, f"Missing local EFI payloads in {package}")
            rows = [f"{digest((root / p).read_bytes())}  {p}\n" for p in sorted(source | payloads)]
            manifest.write_text("".join(rows), encoding="utf-8", newline="\n")
        text_file(prefix + manifest.name, manifest.read_bytes())
        listed = {}
        for row in manifest.read_text().splitlines():
            match = re.fullmatch(r"([0-9a-f]{64})  ([a-zA-Z0-9_./-]+)", row)
            require(match, f"Invalid manifest line in {package}")
            sha, name = match.groups()
            require(name not in listed and not name.startswith("/") and ".." not in name.split("/"),
                    f"Invalid manifest path in {package}")
            listed[name] = sha
        binaries = set(listed) - source
        require(source <= set(listed) and binaries and
                all(p.startswith("bin/") and p.lower().endswith(".efi") for p in binaries),
                f"Manifest content mismatch in {package}")
        if local or create:
            require(binaries == payloads, f"Local EFI list mismatch in {package}")
        for name in sorted(source | (binaries if local or create else set())):
            require(digest((root / name).read_bytes()) == listed[name], f"Hash mismatch for {package}/{name}")
        allowed |= {prefix + p for p in source | {manifest.name}}
        for probe in ("bin/check.efi", "runs/check.fd", "compile-check.txt", "probe.efi", "probe.log", "test.png"):
            subprocess.run(["git", "check-ignore", "-q", "--", prefix + probe], cwd=ROOT, check=True)
    for probe in ("build/c612-p4v2/NvmeUpstream/t7810/NvmExpress.c",
                  "C612-LOGS/T7810/CAP_0001/01-flight-log.txt"):
        subprocess.run(["git", "check-ignore", "-q", "--", probe], cwd=ROOT, check=True)

    require(staged <= allowed, "Unexpected staged path")
    require(paths(git("diff", "f035cc8", "--name-only", "-z")) <= allowed, "Baseline path changed outside scope")
    require(not git("ls-files", "--", "Dell", "build/c612-p5v2", "docs/firmware/ec-fan-control-audit.md"),
            "Private or out-of-scope path tracked")
    if check_staged:
        require(staged == allowed, "Stage exactly the diagnostics publication set")
        for name in sorted(staged):
            data = git("show", ":" + name)
            text_file(name, data)
            require(data == (ROOT / name).read_bytes(), f"Staged content differs from verified source for {name}")
        subprocess.run(["git", "diff", "--cached", "--check"], cwd=ROOT, check=True)
    print(f"PASS diagnostics publication audit ({len(staged)} staged source paths)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--write-manifests", action="store_true")
    parser.add_argument("--local-efi", action="store_true")
    parser.add_argument("--staged", action="store_true")
    args = parser.parse_args()
    try:
        check(args.write_manifests, args.local_efi, args.staged)
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        raise SystemExit(str(exc))
