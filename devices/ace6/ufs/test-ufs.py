#!/usr/bin/env python3
"""Build the actual PLQ110 command, GPT and BSD paths against a fake UFSHCI."""
from itertools import product
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import uuid
import zlib

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[2] / 'xnu26/files/ace6/ufs'
BLOCK = 4096


def chrp_bank(generation):
    bank = bytearray(2 * BLOCK)
    for start, signature, length, name in ((0, 0x5a, 32, b'nvram'), (32, 0x70, len(bank)-32, b'common')):
        struct.pack_into('<BBH12s', bank, start, signature, 0, length//16, name)
        total = sum(bank[start:start+16])
        bank[start+1] = (total-1) % 255 + 1
    struct.pack_into('<I', bank, 20, generation)
    bank[48:67] = b'ace6-nvram-test=ok\0'
    struct.pack_into('<I', bank, 16, zlib.adler32(bank[20:]))
    return bank


def fixture(count, case):
    # No device required. Synthetic 1 MiB disk with GPT copies and one test APFS header.
    data = bytearray(256 * BLOCK)
    table = bytearray(count * 128)
    apfs = uuid.UUID('7c3457ef-0000-11aa-aa11-00306543ecac').bytes_le
    for i, (name, start, end) in enumerate([
        ('userdata', 8, 31), ('darwin' if case != 'stock' else 'super', 32, 159),
        ('darwin' if case == 'duplicate' else 'tail', 150 if case == 'overlap' else 160, 247),
    ]):
        kind = apfs if name == 'darwin' and case != 'root_type' else b'test'
        struct.pack_into('<16s16sQQQ72s', table, i*128, kind, bytes([i + 1]), start, end, 0,
                         name.encode('utf-16le'))
    if case.startswith('probe'):
        nvram = uuid.UUID('7bf9472d-0d95-5e78-921b-9dcd5f9c61fa').bytes_le
        for i, name in enumerate(('darwin', 'darwin_var', 'darwin_nvram'), 1):
            start = 32 + (i-1)*64
            end = start + 63
            kind = apfs if i < 3 else nvram
            if i == 3:
                if case == 'probe_missing': name = 'other'
                if case == 'probe_duplicate': name = 'darwin_var'
                if case == 'probe_type': kind = apfs
                if case == 'probe_short': end -= 1
            struct.pack_into('<16s16sQQQ72s', table, i*128, kind, bytes([i+1]), start, end, 0,
                             name.encode('utf-16le'))
    if case.startswith('data'):
        nvram = uuid.UUID('7bf9472d-0d95-5e78-921b-9dcd5f9c61fa').bytes_le
        for i, (name, start, end, kind) in enumerate([
                ('darwin_var', 160, 223, nvram if case == 'data_type' else apfs),
                ('darwin_nvram', 224, 226 if case == 'data_nvram_short' else 247, nvram)], 2):
            struct.pack_into('<16s16sQQQ72s', table, i*128, kind, bytes([i+1]), start, end, 0,
                             name.encode('utf-16le'))
    backup = 251 if case in ('stock', 'root', 'backup') or case.startswith('probe') else 255 - count//32
    for current, other, entries in [(1, 255, 2), (255, 1, backup)]:
        header = bytearray(struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 65536, 92, 0, 0,
                                       current, other, 8, 247, b'test-disk', entries, count, 128, zlib.crc32(table)))
        if current == 255 and case in ('inside', 'outside', 'past'):
            struct.pack_into('<Q', header, 72, {'inside': 247, 'outside': 250, 'past': 255}[case])
        struct.pack_into('<I', header, 16, zlib.crc32(header))
        data[current*BLOCK:current*BLOCK+92] = header
        data[entries*BLOCK:entries*BLOCK+len(table)] = table
    struct.pack_into('<4sIQ', data, 32*BLOCK + 32, b'NXSB', BLOCK, 160 if case == 'oversize' else 96)
    mod = 0xffffffff
    a = b = 0
    for word, in struct.iter_unpack('<I', data[32*BLOCK+8:33*BLOCK]):
        a += word
        b += a
    low = mod - (a+b) % mod
    struct.pack_into('<II', data, 32*BLOCK, low, mod - (a+low) % mod)
    if case.startswith('data'):
        header = bytearray(BLOCK)
        struct.pack_into('<4sIQ', header, 32, b'NXSB', BLOCK, 63 if case == 'data_short' else 64)
        header[72:88] = bytes(range(16))
        a = b = 0
        for word, in struct.iter_unpack('<I', header[8:]):
            a += word
            b += a
        low = mod - (a+b) % mod
        struct.pack_into('<II', header, 0, low, mod - (a+low) % mod)
        if case == 'data_corrupt':
            header[7] ^= 1
        data[160*BLOCK:161*BLOCK] = header
    if case.startswith('data_nvram') and case != 'data_nvram_empty':
        gens = (0xfffffffe, 0) if case == 'data_nvram_wrap' else (10, 12)
        for i, gen in enumerate(gens):
            offset = (224 + 2*i) * BLOCK
            data[offset:offset+2*BLOCK] = chrp_bank(gen)
        if case == 'data_nvram_bad_adler':
            data[227*BLOCK+10] ^= 1
        if case == 'data_nvram_bad_header':
            data[226*BLOCK+1] ^= 1
    if case in ('header', 'entries', 'backup', 'apfs'):
        data[BLOCK*{'header': 1, 'entries': 2, 'backup': backup, 'apfs': 32}[case] + 7] ^= 1
    for i in range(33, 128):
        data[i*BLOCK:(i+1)*BLOCK] = bytes([i])*BLOCK
    return data


def charge_fixture(case):
    table = bytearray(BLOCK)
    name = 'oplusreserve1' if case != 'charge_missing' else 'other'
    kind = bytes.fromhex('f06050cc8160cc4ab5ae12ce5e5fd82a')
    if case == 'charge_wrong_type':
        kind = b'invalid-type-GPT'
    end = 1023 if case == 'charge_short' else 1535
    struct.pack_into('<16s16sQQQ72s', table, 0, kind, b'test-partitionID',
                     32, end, 0, name.encode('utf-16le'))
    pieces = []
    for current, other, entries in ((1, 2047, 2), (2047, 1, 2043)):
        header = bytearray(struct.pack('<8sIIIIQQQQ16sQIII', b'EFI PART', 65536, 92, 0, 0,
                                       current, other, 6, 2042, b'test-charge-disk',
                                       entries, 32, 128, zlib.crc32(table)))
        struct.pack_into('<I', header, 16, zlib.crc32(header))
        pieces.append(header.ljust(BLOCK, b'\0'))
    backup = bytearray(table)
    if case == 'charge_bad_backup':
        backup[0] ^= 1
    record = bytearray(BLOCK)
    struct.pack_into('<16sIII', record, 0x48a51f % BLOCK, b'cycle_cv_down', 200, 20, 120)
    return fixture(32, 'root') + pieces[0] + table + bytes(BLOCK) + backup + pieces[1] + record


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        binary = work/'test'
        subprocess.run([os.environ.get('CC', 'cc'), '-O1', '-std=gnu11', '-Wall', '-Werror',
                        '-fsanitize=address,undefined', '-fno-pie', '-no-pie',
                        '-fno-sanitize-recover=all', '-I', SOURCE, HERE/'mock-ufs.c', '-o', binary], check=True)
        n = 0
        layouts = ([], ['contiguous'], ['scatter'], ['wide'], ['wide-scatter'])
        for count, queue, layout in product((32, 128), ([], ['mutex']), layouts):
            for case in ('stock', 'scan', 'root', 'wake', 'entry', 'h8_ok', 'h8_no_entry', 'h8_bad_gpt',
                         'h8_bad_exit', 'h8_wrong_version', 'header', 'entries', 'backup', 'inside', 'outside', 'past',
                         'apfs', 'oversize', 'duplicate', 'root_type', 'stale', 'probe', 'probe_type', 'probe_duplicate',
                         'probe_short', 'probe_missing', 'probe_error', 'data', 'data_error', 'data_flush_error',
                         'data_off', 'data_uuid', 'data_type', 'data_gpt', 'data_start', 'data_count', 'data_short',
                         'data_corrupt', 'data_nosystem', 'data_busy', 'data_drain', 'data_bad_exit', 'data_grouped',
                         'data_nvram_empty', 'data_nvram_reopen', 'data_nvram_bad_adler', 'data_nvram_bad_header',
                         'data_nvram_wrap', 'data_nvram_short', 'data_nvram_read_error', 'data_nvram_tail_error',
                         'data_nvram_tail_flush_error', 'data_nvram_head_error', 'data_nvram_head_flush_error',
                         'overlap', 'badcap', 'timeout', 'invalidtag', 'residual', 'busy', 'off', 'conflict', 'wrongboard'):
                subprocess.run([binary, case, *queue, *layout], input=fixture(count, case), cwd=tmp, timeout=5, check=True)
                n += 1
        for count, layout, case in product((32, 128), (['wide'], ['wide-scatter']),
                                          ('data_async', 'data_async_fence', 'data_async_timeout', 'data_async_upl')):
            subprocess.run([binary, case, 'mutex', *layout], input=fixture(count, case), cwd=tmp, timeout=5, check=True)
            n += 1
        for mode, case in product(range(17), ('charge_ok', 'charge_badcap', 'charge_wrong_lun',
                                            'charge_bad_backup', 'charge_wrong_type',
                                            'charge_missing', 'charge_short')):
            subprocess.run([binary, case, 'mutex', 'wide', f'battery={mode}'], input=charge_fixture(case),
                           cwd=tmp, timeout=5, check=True)
            n += 1
        print(f'{n} simulated PLQ110 UFS tests passed')
