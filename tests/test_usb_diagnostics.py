"""Synthetic CDC stream checks; no port, device, or pySerial installation needed."""

from contextlib import redirect_stderr, redirect_stdout
from datetime import datetime, timezone
import io
import json
from pathlib import Path
import re
from types import SimpleNamespace
from unittest.mock import patch

from desktop.protocol import (CMD_GET_STATUS, CMD_GET_USB_DIAGNOSTICS, Frame,
                              FrameStreamDecoder, decode_frame, encode_frame)
from tools import usb_diagnostics as diag


ROOT = Path(__file__).resolve().parents[1]
METRICS = b'ready=1 ro=0 reads=8 writes=2 errors=0'
PAYLOAD = b'\x00' + METRICS


class Clock:
    def __init__(self):
        self.now = 0.0

    def __call__(self):
        return self.now

    def advance(self, interval):
        self.now += interval


class Port:
    def __init__(self, reads=(), *, tick=lambda _: None, short_write=False):
        self.chunks = list(reads)
        self.requests = []
        self.tick = tick
        self.short_write = short_write

    def __enter__(self):
        return self

    def __exit__(self, *_):
        return False

    def write(self, message):
        self.requests.append(decode_frame(message))
        return len(message) - self.short_write

    def read(self, _size):
        self.tick(0.1)
        return self.chunks.pop(0) if self.chunks else b''


def expect_error(action, message):
    try:
        action()
    except diag.DiagnosticError as error:
        assert message in str(error)
        assert 'do-not-leak' not in str(error)
    else:
        raise AssertionError('expected a DiagnosticError')


def response(id, payload=PAYLOAD, command=CMD_GET_USB_DIAGNOSTICS):
    return encode_frame(Frame(command, id, payload))


def test_field_order_types_and_redaction():
    raw = (b'\x00errors=0 writes=2 ready=1 ro=0 reads=8 error=-1 rd_ms=0 '
           b'error_lba=987654 stage=do-not-leak future=do-not-leak')
    fields = diag.parse_diagnostics(raw)
    assert fields == {'ready': True, 'ro': False, 'reads': 8, 'writes': 2,
                      'errors': 0, 'error': -1, 'rd_ms': 0, 'stage': 'unknown'}
    assert diag.parse_diagnostics(PAYLOAD + b' stage=map_io')['stage'] == 'map_io'


def firmware_field_names():
    source = (ROOT / 'firmware' / 'main' / 'vault_msc.c').read_text(encoding='utf-8')
    fmt = source.split('snprintf(out,size,', 1)[1].split('vault_drive_ready(),', 1)[0]
    return re.findall(r'([a-z][a-z0-9_]*)=%', fmt)


def test_protocol_page_lists_every_firmware_field():
    """docs/PROTOCOL.md names the fields the firmware sends, no more and no fewer."""
    page = (ROOT / 'docs' / 'PROTOCOL.md').read_text(encoding='utf-8')
    row = next(line for line in page.splitlines() if line.startswith('| `02 GET_USB_DIAGNOSTICS`'))
    listed = re.findall(r'`([a-z][a-z0-9_]*)`', row.split('|')[3])
    names = firmware_field_names()
    missing, extra = sorted(set(names) - set(listed)), sorted(set(listed) - set(names))
    assert not missing, f'docs/PROTOCOL.md does not list: {", ".join(missing)}'
    assert not extra, f'docs/PROTOCOL.md lists fields the firmware does not send: {", ".join(extra)}'


def test_every_firmware_field_is_kept_or_deliberately_dropped():
    """The firmware's diagnostics format string and the allowlist stay in step."""
    names = firmware_field_names()
    assert 'segments' in names and 'ahead_hits' in names
    known = diag.BOOLEAN_FIELDS | diag.COUNTER_FIELDS | {'stage', 'error'}
    dropped = {'error_lba'}  # a host LBA hints at file layout; never captured
    assert set(names) - known == dropped
    fields = diag.parse_diagnostics(PAYLOAD + b' ahead_kib=128 ahead_decrypted=900 ahead_hits=870')
    assert (fields['ahead_kib'], fields['ahead_decrypted'], fields['ahead_hits']) == (128, 900, 870)


def test_malformed_data_stays_out_of_errors():
    for data, fragment in [
        (b'', 'Empty response'),
        (b'\x06do-not-leak', 'Busy (6)'),
        (PAYLOAD + b' note=\xff', 'Non-ASCII'),
        (PAYLOAD + b' note=\x1b', 'Malformed response'),
        (PAYLOAD + b' ready=1', 'Duplicate'),
        (PAYLOAD.replace(b'ro=0', b'ro=2'), 'Invalid'),
        (PAYLOAD + b' rd_ms=4294967296', 'Out-of-range'),
        (PAYLOAD + b' rd_ms=-1', 'Out-of-range'),
        (PAYLOAD + b' error=-2147483649', 'Out-of-range'),
        (b'\x00ready=1 ro=1', 'Required counters'),
        (PAYLOAD + b' do-not-leak', 'Malformed diagnostic field'),
    ]:
        expect_error(lambda: diag.parse_diagnostics(data), fragment)


def test_partial_stale_unrelated_and_corrupt_frames():
    corrupt = bytearray(response(7))
    corrupt[-1] ^= 1
    matching = response(7)
    port = Port((b'device chatter' + response(6) + response(7, command=CMD_GET_STATUS)
                 + corrupt + matching[:12], matching[12:]))
    assert diag.query_sample(port, FrameStreamDecoder(), 7)['reads'] == 8
    assert port.requests == [Frame(CMD_GET_USB_DIAGNOSTICS, 7)]


def test_missing_reply_and_partial_write_do_not_retry():
    clock = Clock()
    port = Port(tick=clock.advance)
    expect_error(lambda: diag.query_sample(port, FrameStreamDecoder(), 1, monotonic=clock),
                 'No matching reply')
    assert len(port.requests) == 1
    port = Port(short_write=True)
    expect_error(lambda: diag.query_sample(port, FrameStreamDecoder(), 2), 'Incomplete serial write')
    assert len(port.requests) == 1


def test_jsonl_capture_and_interval():
    clock = Clock()
    port = Port((response(1), response(2), response(3)), tick=clock.advance)
    rows = []
    diag.capture(port, 2.5, 1.0, 'jsonl', emit=rows.append, monotonic=clock,
                 sleep=clock.advance, utc_now=lambda: datetime(2026, 12, 7, tzinfo=timezone.utc))
    data = [json.loads(row) for row in rows]
    assert [row['sample'] for row in data] == [1, 2, 3]
    assert [row['elapsed_ms'] for row in data] == [100, 1200, 2300]
    assert all(row['schema'] == diag.SAMPLE_SCHEMA and row['metrics']['ready'] is True
               and row['timestamp_utc'] == '2026-12-07T00:00:00.000+00:00' for row in data)


def test_cli_keeps_partial_capture_and_stderr_separate():
    class SerialException(OSError):
        pass

    clock = Clock()
    port = Port((response(1), response(2, b'\x06do-not-leak')), tick=clock.advance)
    serial_stub = SimpleNamespace(Serial=lambda *_, **__: port, SerialException=SerialException)
    capture = diag.capture

    def fake_capture(*args, **kwargs):
        capture(*args, **kwargs, monotonic=clock, sleep=clock.advance)

    stdout, stderr = io.StringIO(), io.StringIO()
    with patch.dict('sys.modules', serial=serial_stub), patch.object(diag, 'capture', fake_capture), \
            redirect_stdout(stdout), redirect_stderr(stderr):
        assert diag.main(['--port', 'COM99', '--seconds', '5', '--format', 'jsonl']) == 1
    assert json.loads(stdout.getvalue())['sample'] == 1
    assert 'Busy (6)' in stderr.getvalue()
    assert 'do-not-leak' not in stdout.getvalue() + stderr.getvalue()
    assert 'COM99' not in stdout.getvalue() + stderr.getvalue()


def test_cli_rejects_nonfinite_or_unsafe_timing():
    for option, value in [
        ('--seconds', 'nan'), ('--seconds', 'inf'), ('--seconds', '-1'),
        ('--interval', 'nan'), ('--interval', '0'),
    ]:
        with redirect_stderr(io.StringIO()) as error:
            try:
                diag.main(['--port', 'COM99', option, value])
            except SystemExit as exc:
                assert exc.code == 2
            else:
                raise AssertionError('accepted invalid timing')
        assert option in error.getvalue()
