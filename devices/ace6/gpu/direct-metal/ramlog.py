"""Validate the PLQ110 console reservation and recover only this boot's exit log."""
from pathlib import Path
import re
import runpy
import subprocess

DECODER = (Path(__file__).resolve().parents[5] /
           'references/plq110-direct/tools/ace6/mac/local/ramoops_decode.py')


def check_console(adb):
    if adb('shell', 'getprop', 'ro.product.model').strip() != 'PLQ110':
        raise RuntimeError('RAM console diagnostics require PLQ110')
    layout = adb('shell', "su -c 'cd /sys/module/ramoops/parameters && "
                 "cat mem_address mem_size console_size && grep 880000000 /proc/iomem'")
    lines = layout.strip().splitlines()
    if (len(lines) < 4 or [int(value, 0) for value in lines[:3]] != [0x880000000, 0x240000, 0x40000]
            or not any(line.strip() == '880000000-88023ffff : reserved' for line in lines[3:])):
        raise RuntimeError('unexpected PLQ110 RAM console reservation')


def decode_exit(blob, folder):
    if not 8192 <= len(blob) <= 0x40000:
        raise ValueError(f'console size {len(blob)} outside PLQ110 limits')
    payload, meta = runpy.run_path(str(DECODER))['decode_blobs']([blob])
    tag = re.match(rb'ACE6-RAMLOG [0-9]+\n', payload)
    if meta['format'] != 'PLQ1LOG5' or not tag:
        raise ValueError('missing Direct Metal packet header')
    if not any(tag[0] in path.read_bytes() for path in folder.glob('runtime-log-*.txt')):
        raise ValueError('exit log does not match USB boot tag')
    return payload, meta


def collect(adb_path, serial, folder):
    # Keep the Android console out of host.txt and off the host filesystem.
    result = subprocess.run([adb_path, '-s', serial, 'exec-out',
                             "su -c 'if test -r /sys/fs/pstore/console-ramoops-0; then "
                             "cat /sys/fs/pstore/console-ramoops-0; fi'"],
                            timeout=10, capture_output=True, check=True)
    if not result.stdout:
        return 'PLQ110 console unavailable after reset'
    payload, meta = decode_exit(result.stdout, folder)
    (folder / 'ramoops-exit.txt').write_bytes(payload)
    return f"PLQ1LOG5 {len(payload)} bytes, {meta['frames_voted']} copies, FNV {meta['fnv1a_32']}"
