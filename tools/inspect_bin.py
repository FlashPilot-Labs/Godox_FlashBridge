"""Offline G3 file inspection. Never opens USB and never writes a file."""
import argparse
import hashlib
import json
from pathlib import Path

MARKER = bytes.fromhex('aa 55 66 99 77 88 22 33')


def inspect(data):
    if not data:
        raise ValueError('Empty file')
    model = None
    body = data
    if data.endswith(MARKER):
        if len(data) <= 26:
            raise ValueError('Truncated trailer')
        length = int.from_bytes(data[-10:-8], 'little')
        if not 0 < length < len(data) - 26:
            raise ValueError('Model text length out of range')
        end = len(data) - length - 26
        body = data[:end]
        if hashlib.md5(body).digest() != data[end:end+16]:
            raise ValueError('Body checksum mismatch')
        model = data[end+16:-10].split(b'\0',1)[0].decode('ascii','replace')
    # Static planning only. Never infer the protocol variant from the file alone.
    blocks = (len(body) + 1023) // 1024
    checks = []
    for offset in range(0, len(body), 1024):
        block = body[offset:offset+1024].ljust(1024, b'\xff')
        checks.append(sum(block))
    return dict(bytes=len(data), sha256=hashlib.sha256(data).hexdigest(),
                model_hint=model, body_bytes=len(body), blocks=blocks,
                pad_bytes=1024*blocks-len(body), data_reports=16*blocks,
                first_sum=checks[0], last_sum=checks[-1])


if __name__ == '__main__':
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('bin', type=Path)
    args = cli.parse_args()
    print(json.dumps(inspect(args.bin.read_bytes()), indent=2))
