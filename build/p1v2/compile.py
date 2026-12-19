import os, sys, subprocess, shutil
from pathlib import Path

here = Path(__file__).resolve().parent
os.chdir(here)
subprocess.run([sys.executable, 'fields.py'], check=True)
config = Path('ProbePkg/Config.h')
real = '// Production probe v2. Synthetic mode excluded.\n'
modes = ['real', 'v4', 'v3', 'unlocked', 'gp']
try:
    for mode in sys.argv[1:] or modes:
        number = modes.index(mode)
        config.write_text(('#define PROFILE %d\n' % number) if number else real)
        log = Path('compile-' + mode + '.txt')
        with log.open('wb') as f:
            subprocess.run(['cmd.exe', '/c', 'build.cmd'], stdout=f, stderr=subprocess.STDOUT, check=True)
        assert '- Done -' in log.read_text(errors='ignore')
        exe = Path('../../toolchain/edk2/Build/T5810OfflineV2/RELEASE_VS2022/X64/T5810Probe.efi')
        dst = Path('bin') / mode / 'EFI/BOOT/BOOTX64.EFI'
        dst.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(exe, dst)
        if not number:
            shutil.copyfile(exe, 'T5810Probe.efi')
        print(mode, exe.stat().st_size, flush=True)
finally:
    config.write_text(real)
