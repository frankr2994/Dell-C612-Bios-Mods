import csv, pathlib
root = pathlib.Path(__file__).resolve().parent
rows = list(csv.DictReader((root.parent / 'phase0-A34-v01/IFR-questions.csv').open(encoding='utf-8-sig')))
with (root / 'ProbePkg/Fields.h').open('w') as f:
 for name, fields in [
  ('IntelSetup', '54 A0 A1 B1 8A 6A 6B 14B3 1271 14D5 1510 163A 14A4 14A5 1240 1242 14A1 1249 1256 124E 124C 124F 1251 1252 1253 1255 14D6 14D7 14D9 14DC 1644 1511 1512 1514 1517 1519 1559 1523 1557 109A 10D2 10E3 10E4 10E0 10D3 10D4 10D5 10D6 10D7 10D8 10DA 10DB 10DC 10DD 10DE 10DF 10E1 F71 F75 F69 F6D 534 52C 530 1193 1195 119B'),
  ('Setup', '70 2A 2B 2B9')
 ]:
  print('STATIC FIELD ' + name.replace('IntelSetup', 'Intel') + 'Fields[]={', file=f)
  offsets = [int(v, 16) for v in fields.split()]
  if name == 'IntelSetup':
   offsets += list(range(0x155a, 0x158a, 2))
  for o in offsets:
   candidates = [r for r in rows if r['Name'] == name and int(r['Offset'], 16) == o]
   r = candidates[0]
   assert int(r['Bits']) in (8, 16, 32)
   label = (r['QID'] + ' ' + r['Prompt']).encode('ascii', 'replace').decode().replace('"', '')
   print(' {0x%x,%d,"%s"},' % (o, int(r['Bits']) // 8, label), file=f)
  print('};', file=f)
