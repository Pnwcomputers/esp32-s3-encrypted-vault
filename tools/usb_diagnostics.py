"""Read USB-drive diagnostics without unlocking or changing stored data."""

import argparse
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import re
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from desktop.protocol import (CMD_GET_USB_DIAGNOSTICS, STATUS_MESSAGES, STATUS_OK,
                              Frame, FrameStreamDecoder, encode_frame)

# Explicitly allowlist reported values. Do not include LBA, serial-port names,
# arbitrary firmware text, frame bodies, file names, or credentials.
BOOLEAN_FIELDS = frozenset(('ready', 'ro', 'background', 'aligned'))
COUNTER_FIELDS = frozenset((
    'reads', 'writes', 'errors', 'error_bytes', 'max_ms', 'rd_kib', 'rd_ms',
    'wr_kib', 'wr_ms', 'commits', 'commit_kib', 'commit_ms', 'encrypt_ms',
    'journal_ms', 'apply_ms', 'last_commit_ms', 'max_commit_ms', 'waits',
    'wait_ms', 'cache_kib', 'cluster', 'fat_kib', 'segments',
    'ahead_kib', 'ahead_decrypted', 'ahead_hits',
    'heap_int', 'heap_int_max', 'heap_psram',
))
ERROR_STAGES = frozenset((
    'none', 'map_io', 'map_auth', 'data_io', 'data_auth', 'flush',
    'cache_full_flush', 'background_flush', 'cache_alloc', 'journal_too_large',
    # Why enabling or opening the drive was refused.
    'connect_usb_disabled', 'connect_locked', 'connect_creating', 'connect_flush_task',
    'connect_create_task', 'storage_not_mounted', 'storage_locked', 'storage_transfer_active',
    'open_state', 'open_alloc_state', 'open_alloc_stage', 'open_alloc_gcm',
    'open_alloc_journal_cache', 'open_journal_replay', 'open_root_missing', 'open_root_read',
    'open_root_auth', 'open_root_invalid', 'create_fat_info', 'create_too_small',
    'create_root_invalid', 'create_root_encrypt', 'create_root_save',
))
REQUIRED_FIELDS = frozenset(('ready', 'ro', 'reads', 'writes', 'errors'))
FIELD_NAME = re.compile(r'[a-z][a-z0-9_]{0,39}')
DECIMAL = re.compile(r'-?[0-9]{1,10}')
SAMPLE_SCHEMA = 'vault.usb_diagnostics.v1'


class DiagnosticError(Exception):
    """A sanitized, actionable error suitable for the operator terminal."""


def parse_diagnostics(payload):
    """Validate a CDC reply without copying arbitrary device text to outputs."""
    if not payload:
        raise DiagnosticError('Empty response. Verify the vault firmware and USB cable.')
    status = payload[0]
    if status != STATUS_OK:
        message = STATUS_MESSAGES.get(status, 'Unknown status')
        raise DiagnosticError(f'Device rejected diagnostics: {message} ({status}). '
                              'Verify the firmware supports USB diagnostics.')
    try:
        body = payload[1:].decode('ascii')
    except UnicodeDecodeError:
        raise DiagnosticError('Non-ASCII response. Verify the device firmware.') from None
    if not body.isprintable():
        raise DiagnosticError('Malformed response. Verify the device firmware.')

    fields = {}
    for item in body.split(' '):
        key, separator, value = item.partition('=')
        if not separator or not FIELD_NAME.fullmatch(key) or not value:
            raise DiagnosticError('Malformed diagnostic field. Verify the device firmware.')
        if key not in BOOLEAN_FIELDS | COUNTER_FIELDS | {'stage', 'error'}:
            continue
        if key in fields:
            raise DiagnosticError('Duplicate diagnostic field. Verify the device firmware.')
        if key == 'stage':
            fields[key] = value if value in ERROR_STAGES else 'unknown'
        elif key in BOOLEAN_FIELDS and value in ('0', '1'):
            fields[key] = value == '1'
        elif key not in BOOLEAN_FIELDS and DECIMAL.fullmatch(value):
            number = int(value)
            lower, upper = (-(2**31), 2**31 - 1) if key == 'error' else (0, 2**32 - 1)
            if not lower <= number <= upper:
                raise DiagnosticError('Out-of-range diagnostic value. Verify the device firmware.')
            fields[key] = number
        else:
            raise DiagnosticError('Invalid diagnostic value. Verify the device firmware.')
    if not REQUIRED_FIELDS <= fields.keys():
        raise DiagnosticError('Required counters are missing. Verify the device firmware.')
    return fields


def query_sample(port, decoder, request_id, *, monotonic=time.monotonic):
    """Send precisely one read-only diagnostics request; never retry automatically."""
    message = encode_frame(Frame(CMD_GET_USB_DIAGNOSTICS, request_id))
    if port.write(message) != len(message):
        raise DiagnosticError('Incomplete serial write. Reconnect the cable and close other serial tools.')
    deadline = monotonic() + 3.0
    while monotonic() < deadline:
        for frame in decoder.feed(port.read(4096)):
            if frame.command == CMD_GET_USB_DIAGNOSTICS and frame.request_id == request_id:
                return parse_diagnostics(frame.payload)
    raise DiagnosticError('No matching reply within 3 seconds. Verify the CDC port and firmware; '
                          'if a copy is active, let it finish before sampling again. No retry sent.')


def capture(port, seconds, interval, output_format, *, emit=print, monotonic=time.monotonic,
            sleep=time.sleep, utc_now=lambda: datetime.now(timezone.utc)):
    """Stream validated samples. Diagnostics and records use separate output streams."""
    started = monotonic()
    deadline = started + seconds
    decoder = FrameStreamDecoder()
    sample = 0
    while True:
        sample += 1
        fields = query_sample(port, decoder, sample, monotonic=monotonic)
        elapsed = max(0, round((monotonic() - started) * 1000))
        stamp = utc_now().isoformat(timespec='milliseconds')
        if output_format == 'jsonl':
            emit(json.dumps({'schema': SAMPLE_SCHEMA, 'timestamp_utc': stamp,
                             'sample': sample, 'elapsed_ms': elapsed, 'metrics': fields},
                            separators=(',', ':'), sort_keys=True))
        else:
            values = ' '.join(f'{key}={int(value) if isinstance(value, bool) else value}'
                              for key, value in fields.items())
            emit(f'{stamp} {values}')
        remaining = deadline - monotonic()
        if remaining <= interval:
            return
        sleep(interval)
        if monotonic() >= deadline:
            return


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', required=True, help='USB CDC serial port, for example COM14')
    parser.add_argument('--seconds', type=float, default=0,
                        help='How long to start requests for; default takes one sample')
    parser.add_argument('--interval', type=float, default=1.0,
                        help='Seconds between a reply and the next request (at least 0.25)')
    parser.add_argument('--format', choices=('text', 'jsonl'), default='text',
                        help='Human-readable text or versioned JSON Lines (stdout only)')
    args = parser.parse_args(argv)
    if not math.isfinite(args.seconds) or not 0 <= args.seconds <= 86400:
        parser.error('--seconds must be a finite value from 0 to 86400')
    if not math.isfinite(args.interval) or not 0.25 <= args.interval <= 86400:
        parser.error('--interval must be a finite value from 0.25 to 86400')
    try:
        import serial
    except ImportError:
        print('Diagnostic error: pySerial is unavailable. Install it with python -m pip install pyserial.',
              file=sys.stderr)
        return 1
    try:
        with serial.Serial(args.port, 115200, timeout=0.2, write_timeout=2) as port:
            capture(port, args.seconds, args.interval, args.format,
                    emit=lambda record: print(record, flush=True))
    except DiagnosticError as error:
        print(f'Diagnostic error: {error}', file=sys.stderr)
        return 1
    except serial.SerialException:
        print('Diagnostic error: Could not open or use the CDC serial port. Check the data cable, '
              'port permissions, and whether another application is using it.', file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print('Diagnostic capture interrupted. Any completed samples are partial evidence.',
              file=sys.stderr)
        return 130
    return 0


if __name__ == '__main__':
    sys.exit(main())
