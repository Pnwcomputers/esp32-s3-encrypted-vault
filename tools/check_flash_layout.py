#!/usr/bin/env python3
"""Check which flash layout a firmware build uses, and that the app fits its slot.

    python tools/check_flash_layout.py normal firmware/build
    python tools/check_flash_layout.py two-slot firmware/build-two-slot

Reads flash_args and the images it names, from a build folder or an unpacked CI
download. `normal` is the released layout: its partition table and addresses
must not change, because installed devices are updated at those addresses.
"""
import argparse
from pathlib import Path
import re
import struct
import sys

ENTRY = struct.Struct('<2sBBLL16sL')  # as in ESP-IDF's gen_esp32part.py
LAYOUTS = {
    'normal': dict(
        table=0x8000, app=0x10000,
        partitions={'nvs': (0x9000, 0x6000), 'phy_init': (0xf000, 0x1000), 'factory': (0x10000, 0x400000)}),
    'two-slot': dict(
        table=0x10000, app=0x20000,
        partitions={'nvs': (0x11000, 0x6000), 'nvs_keys': (0x17000, 0x1000), 'otadata': (0x18000, 0x2000),
                    'phy_init': (0x1a000, 0x1000), 'ota_0': (0x20000, 0x600000), 'ota_1': (0x620000, 0x600000)}),
}


def read_table(data):
    """Return {name: (offset, size)} and the sizes of all app partitions."""
    partitions, slots = {}, []
    for start in range(0, len(data) - ENTRY.size + 1, ENTRY.size):
        magic, kind, _, offset, size, name, _ = ENTRY.unpack_from(data, start)
        if magic != b'\xaa\x50':  # the checksum entry or the empty rest
            break
        partitions[name.rstrip(b'\0').decode()] = (offset, size)
        if kind == 0:
            slots.append(size)
    return partitions, slots


def check(layout, build):
    """Return a list of problems and the application's size and slot size."""
    wanted, problems = LAYOUTS[layout], []
    files = {name: int(offset, 16) for offset, name in
             re.findall(r'^(0x[0-9a-fA-F]+) (\S+)$', (build / 'flash_args').read_text(encoding='utf-8'), re.M)}
    offsets = {'bootloader/bootloader.bin': 0, 'partition_table/partition-table.bin': wanted['table'],
               'esp32_vault.bin': wanted['app']}
    if layout == 'two-slot':  # ESP-IDF adds a blank record of which slot to start
        offsets['ota_data_initial.bin'] = wanted['partitions']['otadata'][0]
    if files != offsets:
        problems.append(f'flash addresses are {shown(files)}, expected {shown(offsets)}')
    partitions, slots = read_table((build / 'partition_table/partition-table.bin').read_bytes())
    if partitions != wanted['partitions']:
        problems.append(f'partitions are {partitions}, expected {wanted["partitions"]}')
    app, slot = (build / 'esp32_vault.bin').stat().st_size, min(slots, default=0)
    if app > slot:
        problems.append(f'the application has {app:,} bytes, its smallest slot {slot:,}')
    if (build / 'bootloader/bootloader.bin').stat().st_size > wanted['table']:
        problems.append('the bootloader overlaps the partition table')
    return problems, app, slot


def shown(files):
    return ', '.join(f'{name} at {offset:#x}' for name, offset in sorted(files.items(), key=lambda item: item[1]))


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('layout', choices=LAYOUTS)
    parser.add_argument('build', type=Path, nargs='+', help='folder that holds flash_args')
    args = parser.parse_args(argv)
    failed = False
    for build in args.build:
        problems, app, slot = check(args.layout, build)
        for problem in problems:
            print(f'{build}: {problem}', file=sys.stderr)
        if not problems:
            print(f'{build}: {args.layout} layout, application uses {app:,} of {slot:,} bytes')
        failed |= bool(problems)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
