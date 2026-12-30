"""The released flash layout stays as it is, and the two-slot one is told apart."""
from contextlib import redirect_stderr, redirect_stdout
import io
from pathlib import Path
import re
from tempfile import TemporaryDirectory

from tools import check_flash_layout as tool

FIRMWARE = Path(__file__).resolve().parents[1] / 'firmware'
APP, DATA = 0, 1


def number(text):
    return int(text[:-1]) << 20 if text.endswith('M') else int(text, 0)


def partitions(csv, table):
    """[(name, type, offset, size)], with empty offsets filled in like ESP-IDF does."""
    rows, free = [], table + 0x1000
    for line in (FIRMWARE / csv).read_text(encoding='utf-8').splitlines():
        if not line or line.startswith('#'):
            continue
        name, kind, _, offset, size = [field.strip() for field in line.split(',')][:5]
        align = 0x10000 if kind == 'app' else 0x1000
        offset = number(offset) if offset else -(-free // align) * align
        rows.append((name, APP if kind == 'app' else DATA, offset, number(size)))
        free = offset + number(size)
    return rows


def make_build(folder, csv, table, app_size=1700000):
    rows = partitions(csv, table)
    app = next(offset for _, kind, offset, _ in rows if kind == APP)
    images = {'bootloader/bootloader.bin': (0, b'boot'), 'esp32_vault.bin': (app, bytes(app_size)),
              'partition_table/partition-table.bin': (table, b''.join(
                  tool.ENTRY.pack(b'\xaa\x50', kind, 0, offset, size, name.encode(), 0)
                  for name, kind, offset, size in rows) + b'\xeb\xeb' + b'\xff' * 100)}
    for name, _, offset, _ in rows:
        if name == 'otadata':
            images['ota_data_initial.bin'] = (offset, b'\xff' * 0x2000)
    for name, (_, data) in images.items():
        (folder / name).parent.mkdir(parents=True, exist_ok=True)
        (folder / name).write_bytes(data)
    (folder / 'flash_args').write_text('--flash_mode dio --flash_freq 80m --flash_size 16MB\n' + ''.join(
        f'{offset:#x} {name}\n' for name, (offset, _) in images.items()))


def run(layout, folder):
    out = io.StringIO()
    with redirect_stdout(out), redirect_stderr(out):
        return tool.main([layout, str(folder)]), out.getvalue()


NORMAL, TWO_SLOT = ('partitions.csv', 0x8000), ('partitions.production.proposed.csv', 0x10000)


def test_each_layout_passes_only_as_itself():
    for layout, right, wrong in (('normal', NORMAL, TWO_SLOT), ('two-slot', TWO_SLOT, NORMAL)):
        with TemporaryDirectory() as temp:
            make_build(Path(temp), *right)
            code, text = run(layout, temp)
            assert code == 0 and '1,700,000 of' in text, text
        with TemporaryDirectory() as temp:
            make_build(Path(temp), *wrong)
            code, text = run(layout, temp)
            assert code == 1 and 'flash addresses are' in text and 'partitions are' in text, text


def test_an_application_too_big_for_its_slot_is_refused():
    for layout, source, slot in (('normal', NORMAL, 4 << 20), ('two-slot', TWO_SLOT, 6 << 20)):
        for size, code in ((slot, 0), (slot + 1, 1)):
            with TemporaryDirectory() as temp:
                make_build(Path(temp), *source, app_size=size)
                assert run(layout, temp)[0] == code


def test_only_the_two_slot_file_changes_the_layout():
    """The boards' own defaults keep the released partition table and offset."""
    def settings(name):
        text = (FIRMWARE / name).read_text(encoding='utf-8')
        return dict(re.findall(r'^(CONFIG_PARTITION_TABLE_\w+)=(.+)$', text, re.M))

    assert settings('sdkconfig.defaults') == {'CONFIG_PARTITION_TABLE_CUSTOM': 'y',
                                              'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME': '"partitions.csv"'}
    assert settings('sdkconfig.defaults.tdongle_s3') == {}
    assert settings('sdkconfig.defaults.two_slot') == {
        'CONFIG_PARTITION_TABLE_CUSTOM_FILENAME': f'"{TWO_SLOT[0]}"', 'CONFIG_PARTITION_TABLE_OFFSET': f'{TWO_SLOT[1]:#x}'}
