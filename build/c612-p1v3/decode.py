"""Validate a private T5810 v3 capture, hash each file and decode saved A34 fields."""
import argparse
import csv
import hashlib
from pathlib import Path
import re
import zlib

HERE = Path(__file__).resolve().parent
INDEX = HERE.parent / 'phase0-A34-v01/IFR-questions.csv'
REQUIRED = {'Setup.bin': 0x3F1, 'IntelSetup.bin': 0x165E}
SIZES = {**REQUIRED, 'BifurcationData.bin': 0xA2A, 'ModConfig.bin': 240}


def questions():
    raw = INDEX.read_bytes().replace(b'\r\n', b'\n')
    if hashlib.sha256(raw).hexdigest() != 'd9a47f168297eb5aa2f3670e65d52d1747ad2921d5513cff1244890f487854dd':
        # Some checkouts use CRLF in the committed CSV.
        if hashlib.sha256(raw.replace(b'\n', b'\r\n')).hexdigest() != 'd9a47f168297eb5aa2f3670e65d52d1747ad2921d5513cff1244890f487854dd':
            raise ValueError('A34 IFR index changed')
    with INDEX.open(encoding='utf-8-sig', newline='') as stream:
        return list(csv.DictReader(stream))


def verify(folder, fixture=False):
    folder = Path(folder)
    report = (folder / 'T5810Probe.log').read_bytes()
    log = report.decode('ascii')
    first = f'T5810PROBE version=3 board=t5810 fixture={int(fixture)}'
    last = 'END T5810 status=' + ('TEST' if fixture else 'OK')
    if not log.startswith(first + '\r\n') or not log.endswith(last + '\r\n'):
        raise ValueError('Wrong application, fixture or incomplete capture')
    if not fixture and ('GATE native=1 layout=1' not in log or 'IDENTITY model=1 bios=1 supported_cpu=1' not in log):
        raise ValueError('Physical identity check failed')
    mp = re.search(r'MP topology=1 total=\d+ enabled=(\d+) sampled=(\d+) guarded=(\d+) packages=1', log)
    if not mp or len(set(mp.groups())) != 1 or not int(mp[1]):
        raise ValueError('Incomplete logical CPU coverage')
    if len(re.findall(r'^CPU index=\d+ bsp=.* guard=1 ', log, re.M)) != int(mp[1]):
        raise ValueError('Missing CPU samples')
    files = {'T5810Probe.log': report}
    for name, size, crc in re.findall(r'^BACKUP (\w+\.bin) bytes=(\d+) crc32=([a-fA-F0-9]{8}) verified=1\r?$', log, re.M):
        if name in files or SIZES.get(name) != int(size):
            raise ValueError(f'Unexpected backup metadata for {name}')
        data = (folder / name).read_bytes()
        if len(data) != int(size) or zlib.crc32(data) != int(crc, 16):
            raise ValueError(f'{name} has the wrong length or CRC32')
        files[name] = data
    if not REQUIRED.keys() <= files.keys() or any((folder / f).exists() != (f in files) for f in SIZES):
        raise ValueError('Missing or unverified backup')
    return log, files


def decode(log, files):
    aux = {(n, int(off)): int(b, 16) for n, off, b in
           re.findall(r'^FIELD (\w+) offset=(\d+) byte=([a-fA-F0-9]{2})\r?$', log, re.M)}
    for q in questions():
        store = q['Name']
        offset = int(q['Offset'], 0)
        width = int(q['Bits']) // 8
        size = int(q['StoreBytes'], 0)
        if width not in (1, 2, 4, 8) or offset < 0 or offset + width > size:
            raise ValueError(f'Invalid A34 index entry {q["QID"]}')
        if store + '.bin' in REQUIRED:
            data = files[store + '.bin']
            if len(data) != size:
                raise ValueError('Unexpected setup length')
            value = data[offset:offset+width]
        elif all((store, i) in aux for i in range(offset, offset + width)):
            value = bytes(aux[store, i] for i in range(offset, offset + width))
        else:
            value = None
        prompt = q['Prompt']
        if prompt.lstrip().startswith(('=', '+', '-', '@')):
            prompt = "'" + prompt
        yield [store, q['Module'], q['QID'], prompt, q['Offset'], q['Bits'],
               'unavailable' if value is None else f'0x{int.from_bytes(value,"little"):0{width*2}X}']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path)
    args = parser.parse_args()
    log, files = verify(args.folder)
    rows = list(decode(log, files))
    for name, data in files.items():
        print(hashlib.sha256(data).hexdigest(), name)
    output = args.folder / 'Settings.csv'
    with output.open('x', encoding='utf-8-sig', newline='') as f:
        writer = csv.writer(f)
        writer.writerow(['Store', 'Module', 'Question', 'Prompt', 'Offset', 'Bits', 'Saved raw value'])
        writer.writerows(rows)
    print(f'{sum(row[-1] != "unavailable" for row in rows)}/{len(rows)} saved fields readable. See {output}')
    print('A stored value does not establish visibility, writability or effective hardware state.')


if __name__ == '__main__':
    main()
