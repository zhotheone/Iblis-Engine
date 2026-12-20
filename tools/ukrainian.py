"""Build a standalone editor from the player's three extracted English TBLs."""
import argparse
import json
import re
import struct
from pathlib import Path


def table(path, base):
    data = path.read_bytes()
    count, buckets = struct.unpack_from('<HI', data, 2)
    for i in range(count):
        bucket, = struct.unpack_from('<H', data, 21 + i * 2)
        active, row, _, key, text, size = struct.unpack_from(
            '<BHIIIH', data, 21 + count * 2 + bucket * 17)
        if not (bucket < buckets and active and row == i and key < text
                and size and text + size <= len(data) and data[text + size - 1] == 0):
            raise ValueError(f'Invalid {path} row {i}')
        yield [f'@{base+i}', data[key:text-1].decode(), data[text:text+size-1].decode(), path.name]


def engine_strings(root):
    client = root / 'x64/tree/Source/D2Client'
    labels = {}
    for filename in ('Unknown_004A6460.cpp', 'UI/inv.cpp', 'UI/text.cpp'):
        source = (client / filename).read_text(encoding='latin1')
        labels.update(re.findall(r'(?<!L)"(\w+)", L"([^"\\]+)"', source))
        arrays = dict(re.findall(r'const (\w+(?:Keys|Text|Names))\[\d+\] = \{([^}]+)\}', source))
        for name, values in arrays.items():
            if name.endswith('Keys'):
                title = name[:-4].replace('asz', 'a')
                defaults = arrays.get(title+'Text', arrays.get(title+'Names', ''))
                labels.update(zip(re.findall(r'"(\w+)"', values), re.findall(r'L"([^"]+)"', defaults), strict=True))
    labels.update(ChronicleEligibilityNotice='Eligible for Chronicle', ChronicleFilterSelect='All',
                  ChronicleItemFoundPrefix='Chronicle Item Discovered', HideRule='Hide', ShowRule='Show',
                  On='ON', Off='OFF')
    for key, text in sorted(labels.items()):
        yield [key, key, text, 'Iblis']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tables', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    rows = []
    for base, name in enumerate(('string', 'patchstring', 'expansionstring')):
        rows.extend(table(args.tables / (name+'.tbl'), base*10000))
    rows = [row for row in rows if row[2].strip()]
    rows.extend(engine_strings(Path(__file__).resolve().parents[1]))
    assert len(rows) == len({r[0] for r in rows})
    template = Path(__file__).with_suffix('.html').read_text()
    payload = json.dumps(rows, ensure_ascii=False).replace('<', r'\u003c')
    args.output.write_text(template.replace('/*TABLES*/[]', payload), encoding='utf-8')
    print(f'{len(rows)} strings in {args.output}')


if __name__ == '__main__':
    main()
