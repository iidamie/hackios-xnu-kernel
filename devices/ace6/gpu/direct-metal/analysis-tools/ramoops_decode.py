#!/usr/bin/env python3
"""Pull and majority-vote decode redundant PLQ1LOG4 packets from Android pstore/ramoops."""
import argparse
import os
from pathlib import Path
import random
import struct
import subprocess
import sys

MAGIC_V4 = b'PLQ1LOG4'
MAGIC_V5 = b'PLQ1LOG5'
FORMATS = (
    (MAGIC_V5, 8192),
    (MAGIC_V4, 2048),
)
HEADER_BYTES = 16
PSTORE_PATHS = (
    '/sys/fs/pstore/console-ramoops-0',
    '/sys/fs/pstore/pmsg-ramoops-0',
)


def fnv1a_32(data: bytes) -> int:
    h = 0x811c9dc5
    for b in data:
        h = ((h ^ b) * 0x01000193) & 0xffffffff
    return h


def _hamming_bytes(a: bytes, b: bytes) -> int:
    return sum((x ^ y).bit_count() for x, y in zip(a, b))


def _find_best_phase(blobs: list[bytes], magic: bytes, frame_bytes: int) -> tuple[int, int, int]:
    """Find phase p in 0..frame_bytes-1 where aligned frames best match magic."""
    best_phase = -1
    best_hits = 0
    best_dist = 1 << 30
    phase_hits = [0] * frame_bytes
    phase_dist = [0] * frame_bytes
    for blob in blobs:
        limit = len(blob) - frame_bytes + 1
        for pos in range(0, max(0, limit)):
            d = _hamming_bytes(blob[pos:pos + 8], magic)
            if d <= 12:
                ph = pos % frame_bytes
                phase_hits[ph] += 1
                phase_dist[ph] += d
    for ph in range(frame_bytes):
        hits = phase_hits[ph]
        if hits > best_hits or (hits == best_hits and hits > 0 and phase_dist[ph] < best_dist):
            best_hits = hits
            best_dist = phase_dist[ph]
            best_phase = ph
    return best_phase, best_hits, best_dist


def _decode_with_format(blobs: list[bytes], magic_want: bytes, frame_bytes: int) -> tuple[bytes, dict]:
    """Attempt majority-vote decode for one exact (magic, frame_bytes) layout."""
    max_payload = frame_bytes - HEADER_BYTES
    frames = []
    phases = []
    total_magic_hits = 0
    for blob in blobs:
        phase, magic_hits, _ = _find_best_phase([blob], magic_want, frame_bytes)
        if phase < 0 or magic_hits == 0:
            continue
        blob_frames = []
        for off in range(phase, len(blob) - frame_bytes + 1, frame_bytes):
            fr = blob[off:off + frame_bytes]
            if _hamming_bytes(fr[:8], magic_want) <= 16:
                blob_frames.append(fr)
        if blob_frames:
            phases.append(phase)
            total_magic_hits += magic_hits
            frames.extend(blob_frames)
    if not frames:
        raise ValueError(f'no aligned {magic_want!r} frames collected')

    ones_table = [
        [sum(1 for fr in frames if (fr[byte_idx] & (1 << bit)) != 0) for bit in range(8)]
        for byte_idx in range(frame_bytes)
    ]
    n_frames = len(frames)
    first_err = None
    for ratio in (0.50, 0.35, 0.30, 0.25, 0.40, 0.20, 0.45, 0.15, 0.60, 0.65, 0.70, 0.75):
        out = bytearray(frame_bytes)
        thresh = n_frames * ratio
        corrected_bits = 0
        for byte_idx in range(frame_bytes):
            val = 0
            row = ones_table[byte_idx]
            for bit in range(8):
                ones = row[bit]
                b = 1 if ones > thresh else 0
                if b:
                    val |= (1 << bit)
                corrected_bits += (n_frames - ones) if b else ones
            out[byte_idx] = val

        magic = bytes(out[:8])
        length, expected_fnv = struct.unpack_from('<II', out, 8)
        err = None
        if magic != magic_want:
            err = f'voted magic mismatch: {magic!r} != {magic_want!r}'
        elif length > max_payload:
            err = f'voted length out of range: {length} > {max_payload}'
        else:
            payload = bytes(out[HEADER_BYTES:HEADER_BYTES + length])
            actual_fnv = fnv1a_32(payload)
            if actual_fnv != expected_fnv:
                err = f'FNV-1a mismatch: got {actual_fnv:#010x}, expected {expected_fnv:#010x}'
            else:
                meta = {
                    'format': magic_want.decode('ascii'),
                    'frame_bytes': frame_bytes,
                    'phase': phases[0],
                    'phases': phases,
                    'blobs_used': len(phases),
                    'magic_hits': total_magic_hits,
                    'frames_voted': n_frames,
                    'vote_ratio': ratio,
                    'total_bit_flips_corrected': corrected_bits,
                    'payload_bytes': length,
                    'fnv1a_32': f'{actual_fnv:08x}',
                }
                return payload, meta
        if first_err is None:
            first_err = err
    raise ValueError(first_err or 'decode failed')


def decode_blobs(blobs: list[bytes]) -> tuple[bytes, dict]:
    """Decode redundant PLQ1LOG5 (8 KiB) or PLQ1LOG4 (2 KiB) frames across one or more pstore blobs."""
    errors = []
    for magic, frame_bytes in FORMATS:
        try:
            return _decode_with_format(blobs, magic, frame_bytes)
        except ValueError as exc:
            errors.append(f'{magic.decode("ascii")}: {exc}')
    raise ValueError('; '.join(errors))


def pull_pstore(out_dir: Path) -> list[Path]:
    """Pull console-ramoops-0 and pmsg-ramoops-0 via adb su into out_dir."""
    out_dir.mkdir(parents=True, exist_ok=True)
    saved = []
    for remote in PSTORE_PATHS:
        name = Path(remote).name
        cmd = ['adb', 'exec-out', 'su', '-c', f'cat {remote} 2>/dev/null']
        res = subprocess.run(cmd, capture_output=True)
        if res.returncode == 0 and res.stdout:
            dst = out_dir / (name + '.bin')
            dst.write_bytes(res.stdout)
            dst.chmod(0o600)
            saved.append(dst)
    return saved


def selftest() -> None:
    rng = random.Random(20261205)
    sample = (
        b'PLQ110 UFS VSC CFG1=00000001 CFG2=00000002 SYS1=00000003 MCQ=00000000 CCAP=00000004\n'
        b'PLQ110 UFS LINK PG0=1/00/00000011 H8X=0/ff/00000000/0000010f PG1=0/ff/00000000\n'
        b'PLQ110 UFS RO VERIFIED (16384 MiB)\n'
    )
    for magic, frame_bytes, copies, flip_rate in (
        (MAGIC_V4, 2048, 106, 0.10),
        (MAGIC_V5, 8192, 26, 0.05),
    ):
        text = sample * (40 if magic == MAGIC_V5 else 1)
        frame = bytearray(frame_bytes)
        frame[:8] = magic
        struct.pack_into('<II', frame, 8, len(text), fnv1a_32(text))
        frame[HEADER_BYTES:HEADER_BYTES + len(text)] = text

        noisy = bytearray(b'\x00' * 13)
        for _ in range(copies):
            cp = bytearray(frame)
            for i in range(frame_bytes):
                for bit in range(8):
                    if rng.random() < flip_rate:
                        cp[i] ^= (1 << bit)
            noisy.extend(cp)
        decoded, meta = decode_blobs([bytes(noisy)])
        assert decoded == text, f'selftest mismatch for {magic!r}: {decoded[:64]!r}'
        print(
            f'selftest {meta["format"]} OK: frames={meta["frames_voted"]}, '
            f'corrected_bits={meta["total_bit_flips_corrected"]}, fnv={meta["fnv1a_32"]}'
        )


def main() -> int:
    os.umask(0o077)
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('files', nargs='*', type=Path, help='Local ramoops binary dumps to decode')
    ap.add_argument('--pull-adb', type=Path, help='Pull /sys/fs/pstore/* into this directory and decode')
    ap.add_argument('--out', type=Path, help='Optional output file for decoded UTF-8 text')
    ap.add_argument('--selftest', action='store_true', help='Run 10%% bit-flip redundancy self-test')
    args = ap.parse_args()

    if args.selftest:
        selftest()
        return 0

    paths = list(args.files)
    if args.pull_adb is not None:
        paths.extend(pull_pstore(args.pull_adb))
    if not paths:
        ap.error('specify input files, --pull-adb DIR, or --selftest')

    blobs = [p.read_bytes() for p in paths if p.is_file() and p.stat().st_size > 0]
    if not blobs:
        raise SystemExit('no non-empty pstore blobs found')

    payload, meta = decode_blobs(blobs)
    text = payload.decode('utf-8', errors='replace')
    if args.out is not None:
        args.out.write_text(text)
        args.out.chmod(0o600)
    print('META:', meta)
    print(text, end='' if text.endswith('\n') else '\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
